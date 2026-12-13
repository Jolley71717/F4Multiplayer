#include "game/Drop3D.h"

#include "MainThread.h"
#include "trace/Mark.h"

#include <array>
#include <format>
#include <algorithm>
#include <utility>
#include <vector>

namespace Drop3D
{
	namespace
	{
		Journal journal;
		std::uint32_t noted = 0;
		std::uint32_t offMain = 0;
		// Lines a session, each kind its own (a session's many lights and frame copies never use up the stand-ins' lines); the
		// rest only counted.
		std::uint32_t loggedStandIns = 0;  // stand-ins disabled or rebuilt
		std::uint32_t loggedOthers = 0;    // frame copies and lights
		std::uint32_t rebuildsNotRun = 0;   // stand-ins disabled with the very tree they had when asked to rebuild it
		std::uint32_t rebuiltSameRoot = 0;  // ... with all of it new but the root at the old address
		constexpr std::uint32_t LOG_MOST = 300;

		// The engine trace names a held root by the low 32 bits of its address: hold and release pair on it, and the hold
		// carries the reference's form ID as its extra.
		std::uint32_t RootTag(const RE::NiAVObject* a_root) { return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(a_root)); }

		// Roots held through the engine's next task drain (Hold), with the frame of ours each was held in.
		std::vector<std::pair<RE::NiPointer<RE::NiAVObject>, std::uint64_t>> held;
		std::uint64_t frames = 0;
		std::uint32_t heldEver = 0;
		std::uint32_t heldMost = 0;

		template <std::size_t N>
		void Walk(RE::NiAVObject* a_root, Drop3DJournal::Entry<N>& a_entry)
		{
			bool capped = false;
			a_entry.count = static_cast<std::uint16_t>(Nodes(a_root, a_entry.nodes, capped));
			a_entry.capped = capped;
		}
	}

	std::size_t Nodes(RE::NiAVObject* a_root, std::span<std::uintptr_t> a_out, bool& a_capped)
	{
		a_capped = false;
		std::size_t count = 0;
		if (!a_root) {
			return 0;
		}
		std::array<RE::NiAVObject*, 64> stack{};
		std::size_t                     depth = 0;
		stack[depth++] = a_root;
		while (depth > 0) {
			const auto object = stack[--depth];
			if (count >= a_out.size()) {
				a_capped = true;
				return count;
			}
			a_out[count++] = reinterpret_cast<std::uintptr_t>(object);
			const auto node = object->IsNode();
			if (!node) {
				continue;
			}
			for (const auto& child : node->children) {  // the array runs to its capacity: empty slots are null
				if (!child) {
					continue;
				}
				if (depth >= stack.size()) {
					a_capped = true;
					continue;
				}
				stack[depth++] = child.get();
			}
		}
		return count;
	}

	void Hold(RE::TESObjectREFR* a_ref)
	{
		const auto root = a_ref && MainThread::IsMain() ? a_ref->Get3D() : nullptr;
		if (!root) {
			return;
		}
		// Held already (Note after Hold, or two teardowns in one frame): its hold starts again from this frame.
		if (const auto it = std::ranges::find_if(held, [&](const auto& a_held) { return a_held.first.get() == root; }); it != held.end()) {
			it->second = frames;
			Trace::Mark(Trace::MarkId::kDrop3DHold, RootTag(root), a_ref->GetFormID());
			return;
		}
		held.emplace_back(RE::NiPointer<RE::NiAVObject>(root), frames);
		++heldEver;
		heldMost = (std::max)(heldMost, static_cast<std::uint32_t>(held.size()));
		Trace::Mark(Trace::MarkId::kDrop3DHold, RootTag(root), a_ref->GetFormID());
	}

	void Frame()
	{
		++frames;
		std::erase_if(held, [](const auto& a_held) {
			if (a_held.second + HOLD_FRAMES > frames) {
				return false;
			}
			Trace::Mark(Trace::MarkId::kDrop3DRelease, RootTag(a_held.first.get()));
			return true;
		});
	}

	void Note(Drop3DJournal::What a_what, RE::TESObjectREFR* a_ref, std::uint32_t a_player, std::optional<std::chrono::steady_clock::duration> a_sinceRebuild)
	{
		if (!a_ref) {
			return;
		}
		const bool main = MainThread::IsMain();
		if (!main) {
			++offMain;  // the flush before a save or load, on the load's thread when the main thread is late (RunBeforeSaveOrLoad)
		}
		++noted;
		Hold(a_ref);
		const auto root = a_ref->Get3D();
		auto&      entry = journal.Begin();
		entry.atMs = Drop3DJournal::NowMs();
		entry.formId = a_ref->GetFormID();
		entry.player = a_player;
		entry.what = a_what;
		entry.mainThread = main;
		entry.parent = root && main ? reinterpret_cast<std::uintptr_t>(root->parent) : 0;
		if (root && main) {
			Walk(root, entry);
		} else if (root) {
			// Off the main thread (the late flush before a save or load) the tree is not walked: the engine's jobs may be changing
			// it. The root alone, read from the reference (nor its parent).
			entry.nodes[entry.count++] = reinterpret_cast<std::uintptr_t>(root);
			entry.capped = true;
		}
		journal.Commit();
		// A stand-in asked to rebuild its 3D, disabled: did the rebuild run? Its tree now against the one it had as it was asked
		// (the journal's), node by node. The root's address alone cannot tell: the allocator may give a rebuilt root the old one.
		std::string sinceRebuilt;
		if (a_what == Drop3DJournal::What::kStandIn && main && entry.count > 0) {
			if (const auto asked = journal.FindRef(entry.formId, Drop3DJournal::What::kRebuild, 1); asked && journal.At(*asked).mainThread) {
				const auto& then = journal.At(*asked);
				const auto  shared = Drop3DJournal::SharedNodes(then, entry);
				const bool  sameRoot = then.count > 0 && then.nodes[0] == entry.nodes[0];
				std::string_view verdict = "partly built again";
				if (shared == entry.count) {
					++rebuildsNotRun;
					verdict = "the same tree: the rebuild did not run";
				} else if (shared == 1 && sameRoot) {  // the root alone
					++rebuiltSameRoot;
					verdict = "all of it built again, at the same root address";
				} else if (shared == 0) {
					verdict = "all of it built again";
				}
				sinceRebuilt = std::format("; against its rebuild {} ms before, {} of its {} nodes the same: {}", entry.atMs - then.atMs, shared, entry.count, verdict);
			}
		}
		auto& logged = a_what == Drop3DJournal::What::kFrame ? loggedOthers : loggedStandIns;
		if (logged < LOG_MOST) {
			++logged;
			const auto cell = a_ref->GetParentCell();
			REX::INFO("Drop3D: {} {:08X} of player {} {} on {}: root={:X} parent={:X} nodes={}{} cell={:08X}{}{}{}", Drop3DJournal::Name(a_what), entry.formId, a_player,
				a_what == Drop3DJournal::What::kRebuild ? "asked to build its 3D again" : "disabled", main ? "the main thread" : "ANOTHER THREAD (root only)",
				reinterpret_cast<std::uintptr_t>(root), entry.parent, entry.count, entry.capped ? "+" : "", cell ? cell->GetFormID() : 0,
				a_sinceRebuild ? std::format(", a rebuild asked {} ms before", std::chrono::duration_cast<std::chrono::milliseconds>(*a_sinceRebuild).count()) : std::string{},
				sinceRebuilt, logged == LOG_MOST ? " (the last such line of its kind this session; net status counts the rest)" : "");
		}
	}

	const Journal& ForCrash()
	{
		return journal;
	}

	std::string Describe()
	{
		return std::format("drop3d: noted={} offMain={} rebuildsNotRun={} rebuiltSameRoot={} held={} heldEver={} heldMost={}", noted, offMain, rebuildsNotRun, rebuiltSameRoot,
			held.size(), heldEver, heldMost);
	}
}
