#include "game/Drop3D.h"

#include "MainThread.h"

#include <array>
#include <format>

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
		constexpr std::uint32_t LOG_MOST = 300;

		// a_root's nodes, depth first, into a_entry (at most its capacity). Main thread: the engine changes the tree only there
		// or in its jobs, which do not run while a frame of ours does.
		template <std::size_t N>
		void Walk(RE::NiAVObject* a_root, Drop3DJournal::Entry<N>& a_entry)
		{
			std::array<RE::NiAVObject*, 64> stack{};
			std::size_t                     depth = 0;
			stack[depth++] = a_root;
			while (depth > 0) {
				const auto object = stack[--depth];
				if (a_entry.count >= N) {
					a_entry.capped = true;
					return;
				}
				a_entry.nodes[a_entry.count++] = reinterpret_cast<std::uintptr_t>(object);
				const auto node = object->IsNode();
				if (!node) {
					continue;
				}
				for (const auto& child : node->children) {  // the array runs to its capacity: empty slots are null
					if (!child) {
						continue;
					}
					if (depth >= stack.size()) {
						a_entry.capped = true;
						continue;
					}
					stack[depth++] = child.get();
				}
			}
		}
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
		auto& logged = a_what == Drop3DJournal::What::kFrame ? loggedOthers : loggedStandIns;
		if (logged < LOG_MOST) {
			++logged;
			const auto cell = a_ref->GetParentCell();
			REX::INFO("Drop3D: {} {:08X} of player {} {} on {}: root={:X} parent={:X} nodes={}{} cell={:08X}{}{}", Drop3DJournal::Name(a_what), entry.formId, a_player,
				a_what == Drop3DJournal::What::kRebuild ? "asked to build its 3D again" : "disabled", main ? "the main thread" : "ANOTHER THREAD (root only)",
				reinterpret_cast<std::uintptr_t>(root), entry.parent, entry.count, entry.capped ? "+" : "", cell ? cell->GetFormID() : 0,
				a_sinceRebuild ? std::format(", a rebuild asked {} ms before", std::chrono::duration_cast<std::chrono::milliseconds>(*a_sinceRebuild).count()) : std::string{},
				logged == LOG_MOST ? " (the last such line of its kind this session; net status counts the rest)" : "");
		}
	}

	const Journal& ForCrash()
	{
		return journal;
	}

	std::string Describe()
	{
		return std::format("drop3d: noted={} offMain={}", noted, offMain);
	}
}
