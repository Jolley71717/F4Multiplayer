#include "game/GraphProbe.h"

#include "game/GraphProbeRules.h"

#include <array>
#include <atomic>
#include <chrono>
#include <format>
#include <fstream>
#include <mutex>
#include <vector>

extern "C" __declspec(dllimport) unsigned long __stdcall GetCurrentThreadId();

namespace GraphProbe
{
	namespace
	{
		using GraphProbeRules::VarType;

		// Slot 1 of both vtables a watched actor's class has for them (GraphProbe.h).
		constexpr std::size_t NOTIFY_INDEX = 1;  // IAnimationGraphManagerHolder::NotifyAnimationGraphImpl
		constexpr std::size_t SINK_INDEX = 1;    // BSTEventSink<BSAnimationGraphEvent>::ProcessEvent
		constexpr std::size_t MAX_VTABLES = 4;   // a class each: Actor, Character, PlayerCharacter, and one spare
		constexpr std::size_t MAX_ROWS = 200'000;

		using NotifyFn = bool (*)(RE::IAnimationGraphManagerHolder*, const RE::BSFixedString&);
		using SinkFn = RE::BSEventNotifyControl (*)(RE::BSTEventSink<RE::BSAnimationGraphEvent>*, const RE::BSAnimationGraphEvent&, RE::BSTEventSource<RE::BSAnimationGraphEvent>*);

		// A patched vtable and what its slot held: written before the slot is patched, read by the hook (any thread).
		struct Patch
		{
			std::atomic<std::uintptr_t> vtable{ 0 };
			std::atomic<std::uintptr_t> original{ 0 };
		};
		std::array<Patch, MAX_VTABLES> notifyPatches;
		std::array<Patch, MAX_VTABLES> sinkPatches;

		// What the hooks tell a watched actor by: its holder and its sink, as addresses (never followed by a hook).
		struct Slot
		{
			std::atomic<std::uintptr_t> holder{ 0 };
			std::atomic<std::uintptr_t> sink{ 0 };
		};
		std::array<Slot, MAX_WATCHED> slots;
		std::atomic<bool>          running{ false };
		std::atomic<unsigned long> mainThread{ 0 };

		enum class Kind : std::uint8_t
		{
			kSent,  // an event sent to its graph (taken: whether the graph took it)
			kOut,   // an event its graph sent out to it (value: the payload)
			kVar,   // a variable that changed (value: what it reads, "-" when the graph lacks it)
			kMark,  // the rig's own
		};

		struct Row
		{
			std::chrono::steady_clock::time_point at;
			std::uint8_t                          slot = 0;
			Kind                                  kind = Kind::kSent;
			std::int8_t                           taken = -1;
			bool                                  main = false;
			char                                  name[56]{};
			char                                  value[40]{};
		};

		// The rows, under rowLock alone (no engine call is made while it is held; GraphProbe.h).
		std::mutex                            rowLock;
		std::vector<Row>                      rows;
		std::uint64_t                         dropped = 0;
		std::chrono::steady_clock::time_point startedAt{};

		// Main thread only: what each slot watches, and its variables as last read.
		struct VarRead
		{
			bool  read = false;
			bool  has = false;
			float value = 0.0f;
		};
		struct Watch
		{
			std::uint32_t        formId = 0;
			std::string          label;
			std::vector<VarRead> vars;
		};
		std::array<Watch, MAX_WATCHED> watches;
		std::size_t                    watchCount = 0;

		// The row's index, or SIZE_MAX when there is no room (counted).
		std::size_t Push(std::size_t a_slot, Kind a_kind, std::string_view a_name, std::string_view a_value, std::int8_t a_taken)
		{
			Row row;
			row.at = std::chrono::steady_clock::now();
			row.slot = static_cast<std::uint8_t>(a_slot);
			row.kind = a_kind;
			row.taken = a_taken;
			row.main = GetCurrentThreadId() == mainThread.load(std::memory_order_relaxed);
			GraphProbeRules::CopyField(row.name, a_name);
			GraphProbeRules::CopyField(row.value, a_value);
			std::scoped_lock l{ rowLock };
			if (rows.size() >= MAX_ROWS) {
				++dropped;
				return SIZE_MAX;
			}
			rows.push_back(row);
			return rows.size() - 1;
		}

		void SetTaken(std::size_t a_index, bool a_taken)
		{
			if (a_index == SIZE_MAX) {
				return;
			}
			std::scoped_lock l{ rowLock };
			if (a_index < rows.size()) {
				rows[a_index].taken = a_taken ? 1 : 0;
			}
		}

		std::uintptr_t VtableOf(const void* a_object)
		{
			return *reinterpret_cast<const std::uintptr_t*>(a_object);
		}

		std::uintptr_t OriginalOf(const std::array<Patch, MAX_VTABLES>& a_patches, const void* a_object)
		{
			const auto vtable = VtableOf(a_object);
			for (const auto& patch : a_patches) {
				if (patch.vtable.load(std::memory_order_acquire) == vtable) {
					return patch.original.load(std::memory_order_acquire);
				}
			}
			// Not a vtable we patched (cannot be: only those call the hook), so the first one's: every class's slot was the
			// same function when it was read (HookSlot checks).
			return a_patches[0].original.load(std::memory_order_acquire);
		}

		// The watched slot a_address is the holder (a_sink false) or sink of, or -1.
		int SlotOf(std::uintptr_t a_address, bool a_sink)
		{
			for (std::size_t i = 0; i < slots.size(); ++i) {
				const auto at = a_sink ? slots[i].sink.load(std::memory_order_relaxed) : slots[i].holder.load(std::memory_order_relaxed);
				if (at != 0 && at == a_address) {
					return static_cast<int>(i);
				}
			}
			return -1;
		}

		bool NotifyHook(RE::IAnimationGraphManagerHolder* a_this, const RE::BSFixedString& a_event)
		{
			const auto original = reinterpret_cast<NotifyFn>(OriginalOf(notifyPatches, a_this));
			if (!running.load(std::memory_order_relaxed)) {
				return original(a_this, a_event);
			}
			const int slot = SlotOf(reinterpret_cast<std::uintptr_t>(a_this), false);
			if (slot < 0) {
				return original(a_this, a_event);
			}
			// The row first, so what the graph sends out as it takes the event comes after it.
			const auto index = Push(static_cast<std::size_t>(slot), Kind::kSent, a_event.c_str() ? a_event.c_str() : "", "", -1);
			const bool taken = original(a_this, a_event);
			SetTaken(index, taken);
			return taken;
		}

		RE::BSEventNotifyControl SinkHook(RE::BSTEventSink<RE::BSAnimationGraphEvent>* a_this, const RE::BSAnimationGraphEvent& a_event, RE::BSTEventSource<RE::BSAnimationGraphEvent>* a_source)
		{
			const auto original = reinterpret_cast<SinkFn>(OriginalOf(sinkPatches, a_this));
			if (running.load(std::memory_order_relaxed)) {
				if (const int slot = SlotOf(reinterpret_cast<std::uintptr_t>(a_this), true); slot >= 0) {
					const char* tag = a_event.tag.c_str();
					const char* payload = a_event.payload.c_str();
					Push(static_cast<std::size_t>(slot), Kind::kOut, tag ? tag : "", payload ? payload : "", -1);
				}
			}
			return original(a_this, a_event, a_source);
		}

		// a_object's class's vtable slot a_index goes through a_hook (once a class). False when there is no room, or its slot
		// holds another function than the classes patched before did (another plugin's patch): not patched then.
		bool HookSlot(std::array<Patch, MAX_VTABLES>& a_patches, const void* a_object, std::size_t a_index, std::uintptr_t a_hook, std::string_view a_what)
		{
			const auto vtable = VtableOf(a_object);
			for (const auto& patch : a_patches) {
				if (patch.vtable.load(std::memory_order_acquire) == vtable) {
					return true;
				}
			}
			const auto slot = vtable + sizeof(void*) * a_index;
			const auto original = *reinterpret_cast<const std::uintptr_t*>(slot);
			if (original == a_hook) {
				return true;
			}
			const auto first = a_patches[0].original.load(std::memory_order_acquire);
			if (first != 0 && first != original) {
				REX::WARN("GraphProbe: the {} slot of vtable {:X} holds {:X}, not {:X} as the others did; not watched", a_what, vtable, original, first);
				return false;
			}
			for (auto& patch : a_patches) {
				if (patch.vtable.load(std::memory_order_acquire) == 0) {
					patch.original.store(original, std::memory_order_release);
					patch.vtable.store(vtable, std::memory_order_release);
					REL::WriteSafeData(slot, a_hook);
					const auto base = reinterpret_cast<std::uintptr_t>(REX::W32::GetModuleHandleW(nullptr));
					REX::INFO("GraphProbe: hooked the {} slot of vtable +{:X} (was +{:X})", a_what, vtable - base, original - base);
					return true;
				}
			}
			REX::WARN("GraphProbe: no room to hook the {} slot of another vtable ({:X})", a_what, vtable);
			return false;
		}

		RE::IAnimationGraphManagerHolder* HolderOf(RE::Actor* a_actor)
		{
			return static_cast<RE::IAnimationGraphManagerHolder*>(a_actor);
		}

		RE::BSTEventSink<RE::BSAnimationGraphEvent>* SinkOf(RE::Actor* a_actor)
		{
			return static_cast<RE::BSTEventSink<RE::BSAnimationGraphEvent>*>(a_actor);
		}

		// a_name's value on a_actor's graph, by its type; false when the graph lacks it.
		bool Read(RE::Actor* a_actor, const RE::BSFixedString& a_name, VarType a_type, float& a_out)
		{
			const auto holder = static_cast<const RE::IAnimationGraphManagerHolder*>(a_actor);
			switch (a_type) {
			case VarType::kFloat:
				return holder->GetGraphVariableImplFloat(a_name, a_out);
			case VarType::kInt:
				{
					std::int32_t i = 0;
					if (!holder->GetGraphVariableImplInt(a_name, i)) {
						return false;
					}
					a_out = static_cast<float>(i);
					return true;
				}
			case VarType::kBool:
				{
					bool b = false;
					if (!holder->GetGraphVariableImplBool(a_name, b)) {
						return false;
					}
					a_out = b ? 1.0f : 0.0f;
					return true;
				}
			}
			return false;
		}

		const std::vector<RE::BSFixedString>& VarNames()
		{
			static const std::vector<RE::BSFixedString> names = [] {
				std::vector<RE::BSFixedString> out;
				for (const auto& var : GraphProbeRules::VARS) {
					out.emplace_back(var.name);
				}
				return out;
			}();
			return names;
		}

		RE::Actor* ActorOf(const Watch& a_watch)
		{
			const auto actor = a_watch.formId != 0 ? RE::TESForm::GetFormByID<RE::Actor>(a_watch.formId) : nullptr;
			return actor && actor->Get3D() ? actor : nullptr;
		}

		double MsOf(std::chrono::steady_clock::time_point a_at)
		{
			return std::chrono::duration<double, std::milli>(a_at - startedAt).count();
		}

		std::string_view KindName(Kind a_kind)
		{
			switch (a_kind) {
			case Kind::kSent:
				return "sent";
			case Kind::kOut:
				return "out";
			case Kind::kVar:
				return "var";
			case Kind::kMark:
				return "mark";
			}
			return "?";
		}
	}

	std::string Start(const std::vector<Who>& a_who)
	{
		running.store(false, std::memory_order_relaxed);
		for (auto& slot : slots) {
			slot.holder.store(0, std::memory_order_relaxed);
			slot.sink.store(0, std::memory_order_relaxed);
		}
		mainThread.store(GetCurrentThreadId(), std::memory_order_relaxed);
		{
			std::scoped_lock l{ rowLock };
			rows.clear();
			rows.reserve(16'384);
			dropped = 0;
			startedAt = std::chrono::steady_clock::now();
		}
		watchCount = 0;
		std::string out;
		for (const auto& who : a_who) {
			if (!who.actor || watchCount >= MAX_WATCHED) {
				continue;
			}
			const auto holder = HolderOf(who.actor);
			const auto sink = SinkOf(who.actor);
			const bool notifies = HookSlot(notifyPatches, holder, NOTIFY_INDEX, reinterpret_cast<std::uintptr_t>(&NotifyHook), "graph notify");
			const bool sinks = HookSlot(sinkPatches, sink, SINK_INDEX, reinterpret_cast<std::uintptr_t>(&SinkHook), "graph event sink");
			auto& watch = watches[watchCount];
			watch.formId = who.actor->GetFormID();
			watch.label = who.label;
			watch.vars.assign(GraphProbeRules::VARS.size(), VarRead{});
			slots[watchCount].holder.store(notifies ? reinterpret_cast<std::uintptr_t>(holder) : 0, std::memory_order_relaxed);
			slots[watchCount].sink.store(sinks ? reinterpret_cast<std::uintptr_t>(sink) : 0, std::memory_order_relaxed);
			out += std::format("{}{}={:08X}{}{}", out.empty() ? "" : " ", who.label, watch.formId, notifies ? "" : " (no events in)", sinks ? "" : " (no events out)");
			++watchCount;
		}
		if (watchCount == 0) {
			return "error: nothing to watch";
		}
		running.store(true, std::memory_order_release);
		REX::INFO("GraphProbe: watching {}", out);
		return "watching " + out;
	}

	std::string Stop(const std::filesystem::path& a_path)
	{
		running.store(false, std::memory_order_release);
		std::vector<Row> taken;
		std::uint64_t    lost = 0;
		{
			std::scoped_lock l{ rowLock };
			taken.swap(rows);
			lost = dropped;
		}
		if (a_path.empty()) {
			return "error: no documents folder";
		}
		std::ofstream file{ a_path, std::ios::trunc };
		file << "ms,who,kind,name,value,taken,thread\n";
		for (const auto& row : taken) {
			const auto& who = row.kind == Kind::kMark ? std::string{ "-" } : (row.slot < watchCount ? watches[row.slot].label : std::string{ "?" });
			file << std::format("{:.3f},{},{},{},{},{},{}\n", MsOf(row.at), who, KindName(row.kind), std::string_view{ row.name }, std::string_view{ row.value }, static_cast<int>(row.taken), row.main ? "main" : "job");
		}
		return std::format("{} rows ({} not kept: full) -> {}", taken.size(), lost, a_path.string());
	}

	std::string Mark(std::string_view a_text)
	{
		if (!running.load(std::memory_order_relaxed)) {
			return "error: not running (legsprobe start)";
		}
		Push(0, Kind::kMark, a_text, "", -1);
		return std::format("mark {}", a_text);
	}

	void Frame()
	{
		if (!running.load(std::memory_order_relaxed)) {
			return;
		}
		const auto& names = VarNames();
		for (std::size_t s = 0; s < watchCount; ++s) {
			auto&      watch = watches[s];
			const auto actor = ActorOf(watch);
			if (!actor) {
				continue;
			}
			for (std::size_t v = 0; v < GraphProbeRules::VARS.size(); ++v) {
				const auto& var = GraphProbeRules::VARS[v];
				auto&       last = watch.vars[v];
				float       value = 0.0f;
				const bool  has = Read(actor, names[v], var.type, value);
				if (GraphProbeRules::Changed(!last.read, last.has, has, last.value, value, var.type, var.step)) {
					Push(s, Kind::kVar, var.name, GraphProbeRules::ValueText(has, value, var.type), -1);
					last.value = value;
				}
				last.read = true;
				last.has = has;
			}
		}
	}

	std::string Status()
	{
		std::size_t   count = 0;
		std::uint64_t lost = 0;
		{
			std::scoped_lock l{ rowLock };
			count = rows.size();
			lost = dropped;
		}
		std::string who;
		for (std::size_t s = 0; s < watchCount; ++s) {
			who += std::format("{}{}={:08X}", who.empty() ? "" : " ", watches[s].label, watches[s].formId);
		}
		return std::format("legsprobe {} rows={} notKept={} watching {}", running.load(std::memory_order_relaxed) ? "on" : "off", count, lost, who.empty() ? "none" : who);
	}

	std::string Variables(const std::vector<std::string>& a_extra)
	{
		if (watchCount == 0) {
			return "error: nothing watched (legsprobe start)";
		}
		std::vector<std::string> names;
		std::vector<VarType>     types;
		for (const auto& var : GraphProbeRules::VARS) {
			names.emplace_back(var.name);
			types.push_back(var.type);
		}
		for (const auto& extra : a_extra) {
			names.push_back(extra);
			types.push_back(GraphProbeRules::TypeOf(extra));
		}
		std::vector<std::vector<bool>> has;
		std::string                    out;
		for (std::size_t s = 0; s < watchCount; ++s) {
			const auto actor = ActorOf(watches[s]);
			if (!actor) {
				out += std::format("{}{}: not loaded", out.empty() ? "" : "; ", watches[s].label);
				continue;
			}
			std::vector<bool> graph;
			std::string       lacks;
			for (std::size_t v = 0; v < names.size(); ++v) {
				float      value = 0.0f;
				const bool present = Read(actor, RE::BSFixedString{ names[v].c_str() }, types[v], value);
				graph.push_back(present);
				if (!present) {
					lacks += std::format("{}{}", lacks.empty() ? "" : " ", names[v]);
				}
			}
			has.push_back(std::move(graph));
			out += std::format("{}{} lacks [{}]", out.empty() ? "" : "; ", watches[s].label, lacks);
		}
		std::string differs;
		for (const auto v : GraphProbeRules::Differs(has)) {
			differs += std::format("{}{}", differs.empty() ? "" : " ", names[v]);
		}
		out += std::format("; differ [{}]", differs);
		REX::INFO("GraphProbe: variables: {}", out);
		return out;
	}
}
