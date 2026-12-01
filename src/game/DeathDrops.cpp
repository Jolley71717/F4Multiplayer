#include "game/DeathDrops.h"

#include "game/DeathDropRules.h"
#include "game/Equipment.h"
#include "MainThread.h"

#include <cstring>
#include <format>
#include <mutex>
#include <optional>
#include <unordered_set>
#include <vector>

namespace DeathDrops
{
	namespace
	{
		using Clock = DeathDropRules::Clock;

		constexpr std::size_t MAX_INBOX = 256;
		constexpr std::size_t LOGGED = 64;  // bodies whose put-backs are logged one by one; the counters go on after

		std::mutex                 inboxLock;
		std::vector<std::uint32_t> inbox;  // deaths heard (either event), off the main thread

		DeathDropRules::Book            book;
		std::unordered_set<std::uint32_t> logged;
		std::unordered_set<std::uint32_t> picked;  // dropped items picked up once: never twice (a pickup the engine finishes late would add a second)
		std::uint32_t                   putBack = 0, failed = 0;

		// Each death's two events (the fall's start, then its end), for any actor but our player: a friend's copies and
		// stand-ins too (WorldSync's sink leaves puppets out; their drops are the same problem). Only the ID is taken here.
		class DeathSink :
			public RE::BSTEventSink<RE::TESDeathEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::TESDeathEvent& a_event, RE::BSTEventSource<RE::TESDeathEvent>*) override
			{
				const auto ref = a_event.actorDying.get();
				if (!ref || ref->IsPlayerRef() || !ref->As<RE::Actor>()) {
					return RE::BSEventNotifyControl::kContinue;
				}
				std::scoped_lock l{ inboxLock };
				if (inbox.size() < MAX_INBOX) {
					inbox.push_back(ref->GetFormID());
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		DeathSink sink;

		// The engine's list of what an actor dropped (ExtraDroppedItemList, extra data 0x39), 1.11.240: after BSExtraData's 0x18
		// bytes a BSSimpleList<ObjectRefHandle>, its head node in place (the handle at +0x18, the next node at +0x20) and each
		// further node {handle at +0, next at +8} (read from its constructor +2A8500 and destructor +2BC760, which releases each
		// node's handle). Read only; at most MAX_LISTED entries.
		std::vector<RE::ObjectRefHandle> DroppedBy(RE::Actor* a_actor)
		{
			std::vector<RE::ObjectRefHandle> out;
			const auto extra = a_actor->extraList ? a_actor->extraList->GetByType(RE::EXTRA_DATA_TYPE::kDroppedItemList) : nullptr;
			if (!extra) {
				return out;
			}
			const auto take = [&](const void* a_handle) {
				std::uint32_t raw = 0;
				std::memcpy(&raw, a_handle, sizeof(raw));
				if (raw != 0) {
					RE::ObjectRefHandle handle;
					static_assert(sizeof(handle) == sizeof(raw));
					std::memcpy(&handle, &raw, sizeof(raw));
					out.push_back(handle);
				}
			};
			const auto base = reinterpret_cast<const std::byte*>(extra);
			take(base + 0x18);
			const std::byte* node = nullptr;
			std::memcpy(&node, base + 0x20, sizeof(node));
			while (node && out.size() < DeathDropRules::MAX_LISTED) {
				take(node);
				std::memcpy(&node, node + 0x8, sizeof(node));
			}
			return out;
		}

		// A stack's count in the world (ExtraCount, extra data 0x24: its count, 16 bits at +0x18, as ExtraDataList::SetCount
		// +27B530 writes it). None: 1.
		std::int32_t CountOf(RE::TESObjectREFR* a_ref)
		{
			const auto extra = a_ref->extraList ? a_ref->extraList->GetByType(RE::EXTRA_DATA_TYPE::kCount) : nullptr;
			std::int16_t count = 1;
			if (extra) {
				std::memcpy(&count, reinterpret_cast<const std::byte*>(extra) + 0x18, sizeof(count));
			}
			return DeathDropRules::CountOf(count);
		}

		DeathDropRules::Item FactsOf(RE::TESObjectREFR* a_body, RE::TESObjectREFR* a_ref)
		{
			DeathDropRules::Item item;
			if (!a_ref) {
				return item;
			}
			using F = RE::ENUM_FORM_ID;
			const auto base = a_ref->GetObjectReference();
			item.there = true;
			item.madeAtRuntime = (a_ref->GetFormID() >> 24) == 0xFF;
			item.inWorld = a_ref->GetParentCell() != nullptr;
			item.deleted = a_ref->IsDeleted();
			item.disabled = a_ref->IsDisabled();
			item.questItem = a_ref->extraList && a_ref->extraList->HasType(RE::EXTRA_DATA_TYPE::kAliasInstanceArray);
			item.carriable = base && base->Is(F::kWEAP, F::kARMO, F::kAMMO, F::kMISC, F::kALCH, F::kBOOK, F::kNOTE, F::kKEYM, F::kINGR);
			item.distance = a_ref->data.location.GetDistance(a_body->data.location);
			return item;
		}

		const char* Name(DeathDropRules::Verdict a_verdict)
		{
			switch (a_verdict) {
			case DeathDropRules::Verdict::kBack:
				return "back";
			case DeathDropRules::Verdict::kGone:
				return "gone";
			default:
				return "left";
			}
		}

		// One watched body: each loose drop of its own picked up into it again.
		void Sweep(std::uint32_t a_id)
		{
			const auto actor = RE::TESForm::GetFormByID<RE::Actor>(a_id);
			if (!actor || actor->IsDeleted()) {
				return;
			}
			const auto drops = DroppedBy(actor);
			if (drops.empty()) {
				return;
			}
			bool ready = false, asked = false;
			for (const auto& handle : drops) {
				const auto ref = handle.get();
				const auto facts = FactsOf(actor, ref.get());
				const auto verdict = DeathDropRules::Judge(facts);
				if (verdict != DeathDropRules::Verdict::kBack || picked.contains(ref->GetFormID())) {
					continue;  // taken already (a player's pickup), a quest's, a plugin's, far off, or tried once: as it is
				}
				if (!asked) {
					asked = true;
					// As every item change the session makes to an actor (ItemWork.h): its 3D loaded and settled, its cell attached.
					ready = Equipment::ReadyForItems(actor, "DeathDrops put-back");
				}
				if (!ready) {
					return;  // the next sweep tries again
				}
				const auto base = ref->GetObjectReference();
				const auto count = CountOf(ref.get());
				const auto itemId = ref->GetFormID();
				if (picked.size() >= 4096) {
					picked.clear();
				}
				picked.insert(itemId);
				actor->PickUpObject(ref.get(), count, false);
				Equipment::ItemWorkDone(actor);
				const bool stillThere = ref->GetParentCell() != nullptr && !ref->IsDeleted() && !ref->IsDisabled();
				if (stillThere) {
					++failed;
				} else {
					++putBack;
				}
				if (logged.size() < LOGGED || logged.contains(a_id)) {
					logged.insert(a_id);
					REX::INFO("DeathDrops: {:08X} dropped {:08X} (base {:08X} x{}) as it died; {}", a_id, itemId, base ? base->GetFormID() : 0, count,
						stillThere ? "the pickup left it lying (not tried again)" : "put back into the body, as in every game");
				}
				return;  // one item a sweep: the next waits for this one's item work to settle (ItemWork.h)
			}
		}

	}

	void Install()
	{
		if (const auto source = RE::TESDeathEvent::GetEventSource()) {
			source->RegisterSink(&sink);
			REX::INFO("DeathDrops: watching deaths (a body's own drops go back into it in a session)");
		} else {
			REX::ERROR("DeathDrops: death event source unavailable");
		}
	}

	void Frame(bool a_session)
	{
		MainThread::Assert("DeathDrops::Frame");
		std::vector<std::uint32_t> heard;
		{
			std::scoped_lock l{ inboxLock };
			heard.swap(inbox);
		}
		if (!a_session) {
			book.Clear();
			return;
		}
		const auto now = Clock::now();
		for (const auto id : heard) {
			book.Add(id, now);
		}
		if (book.Size() == 0) {
			return;
		}
		for (const auto id : book.Due(now)) {
			Sweep(id);
		}
	}

	void Reset()
	{
		book.Clear();
		std::scoped_lock l{ inboxLock };
		inbox.clear();
	}

	std::string Describe()
	{
		return std::format("deathDrops={} deathDropsFailed={} deathDropsWatched={}", putBack, failed, book.Size());
	}

	std::string DescribeBody(std::uint32_t a_refId)
	{
		const auto actor = RE::TESForm::GetFormByID<RE::Actor>(a_refId);
		if (!actor) {
			return "error: not an actor";
		}
		const auto drops = DroppedBy(actor);
		std::string out = std::format("{:08X} dead={} watched={} dropped={}", a_refId, actor->IsDead(false), book.Watches(a_refId), drops.size());
		for (const auto& handle : drops) {
			const auto ref = handle.get();
			const auto facts = FactsOf(actor, ref.get());
			const auto base = ref ? ref->GetObjectReference() : nullptr;
			out += std::format("; {:08X} base={:08X} inWorld={} runtime={} quest={} dist={:.0f} -> {}", ref ? ref->GetFormID() : 0, base ? base->GetFormID() : 0, facts.inWorld,
				facts.madeAtRuntime, facts.questItem, facts.distance, Name(DeathDropRules::Judge(facts)));
		}
		return out;
	}
}
