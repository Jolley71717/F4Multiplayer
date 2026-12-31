#include "game/WorkshopParts.h"

#include "game/OpenMenus.h"
#include "game/Papyrus.h"
#include "game/SaveGuard.h"
#include "game/WorkshopResources.h"
#include "game/WorkshopSync.h"

// WorkshopSync's part for what pieces count for in a settlement (food, water, power, beds, defense): ours told to our friends, and
// theirs on our workbenches.
// What it shares with the rest is in WorkshopParts.h.
namespace WorkshopSync
{
	namespace Parts
	{
		// ---- Resources: what pieces count for in a settlement, across games (ResourceMirror.h) ------------

		ResourceMirror::Reporter resources;      // our pieces that count for something
		ResourceMirror::Tally    theirResources;  // what friends' games say theirs count for
		ResourceMirror::Applier  onBenches;       // what of theirs is on our workbenches
		Clock::time_point        nextResourceTrack{};
		Clock::time_point        nextResourceApply{};
		std::uint32_t            mainMenusSeen = 0;      // OpenMenus::MainMenus at the last frame
		std::uint32_t            benchMenusSeen = 0;     // OpenMenus::MainMenus at the last look for our workbenches (SeeMainMenu)
		std::uint32_t            resourcesSent = 0;      // entries sent
		std::uint32_t            resourcesReceived = 0;  // entries received
		std::uint32_t            resourceChanges = 0;    // values changed on our workbenches
		std::uint32_t            resourcesHushed = 0;    // values taken off our workbenches for saves
		std::uint32_t            resourcesLeftover = 0;  // values a loaded save held of an earlier session's, taken off
		std::int64_t             resourcePollUsMax = 0;
		// What each save holds of friends' pieces on our workbenches (nothing, unless its hush failed or never ran): its co-save
		// record, written on the save's thread (ResourceSaveRecord). And what a loaded save's record said, taken off our
		// workbenches once the load is over (OnGameLoaded).
		std::mutex                 resourceRecordLock;
		ResourceMirror::SaveRecord resourceRecord;   // under resourceRecordLock
		BenchValues                resourcesLoaded;  // under resourceRecordLock

		// What is on our workbenches now, for a save whose hush doesn't run (ResourceMirror::SaveRecord).
		void NoteResourcesOn()
		{
			std::scoped_lock l{ resourceRecordLock };
			resourceRecord.Live(onBenches.On());
		}

		// A piece of ours a friend's game may have a copy of, and whose worth in its settlement it is told: one we built (made
		// at runtime), standing, one of a workbench's workshop items, and no copy (the settlers, workshop items too, count
		// for none of the values sent).
		bool OwnResourcePiece(RE::TESObjectREFR& a_ref)
		{
			return Protocol::IsRuntimeRef(a_ref.GetFormID()) && !a_ref.IsDisabled() && !a_ref.IsDeleted() && !IsCopy(&a_ref) && BenchOf(a_ref);
		}

		// Our pieces that count for anything, from the workshop items of each workbench seen.
		void TrackOwnResources()
		{
			for (const auto benchId : powerBenches) {
				const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(benchId);
				const auto children = bench && bench->extraList ? bench->extraList->GetByType<RE::ExtraLinkedRefChildren>() : nullptr;
				if (!children) {
					continue;
				}
				std::vector<std::uint32_t> ids;
				for (const auto& child : children->linkedChildren) {
					const auto ref = child.REFR.get();
					if (ref && child.keyword && child.keyword->GetFormID() == WORKSHOP_ITEM_KEYWORD && Protocol::IsRuntimeRef(ref->GetFormID()) &&
						!resources.Tracks(ref->GetFormID())) {
						ids.push_back(ref->GetFormID());
					}
				}
				for (const auto id : ids) {
					if (const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(id) };
						ref && OwnResourcePiece(*ref) && WorkshopResources::CountsForAnything(*ref)) {
						resources.Track(id);
					}
				}
			}
		}

		struct ResourceReporterEngine
		{
			ResourceMirror::Look Look(std::uint32_t a_id)
			{
				const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_id) };
				if (!ref) {
					return { ResourceMirror::Look::State::kAway, {} };  // its cell unloaded with it: it counts as it did
				}
				if (!OwnResourcePiece(*ref)) {
					return {};  // scrapped, stored, or the ID is another thing's now
				}
				return { ResourceMirror::Look::State::kHere, WorkshopResources::Counts(*ref) };
			}
		};

		void SendResources(Clock::time_point a_now)
		{
			const auto             start = Clock::now();
			ResourceReporterEngine engine;
			const auto             entries = resources.Poll(engine, a_now);
			resourcePollUsMax = (std::max)(resourcePollUsMax, std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start).count());
			// The queue's packets go reliably; one the full queue refuses goes again at the next poll (Reporter::Unsent), so a
			// gone piece's one word that it counts for nothing is never lost.
			for (const auto& chunk : ResourceMirror::Chunks(entries)) {
				std::scoped_lock l{ outLock };
				if (outgoing.Push({ Protocol::Encode(Protocol::ResourceStates{ 0, chunk }, Protocol::MessageType::kReportWorkshopResources), 0 })) {
					resourcesSent += static_cast<std::uint32_t>(chunk.size());
				} else {
					resources.Unsent(chunk);
				}
			}
		}

		// Where each friend's piece counts here: the workbench our copy of it was reported at, if we have a copy (none: it
		// isn't placed yet, one of our own pieces stands at its spot, or another friend's copy stands for it).
		struct TallyEngine
		{
			std::uint32_t BenchOf(const ResourceMirror::Key& a_key)
			{
				const auto it = copies.find(a_key);
				if (it == copies.end() || it->second.id == 0) {
					return 0;
				}
				std::scoped_lock l{ copyIdsLock };
				return copyBenches.Of(it->second.id);
			}
		};

		// The main menu, for what of friends' is on our workbenches (Applier::MainMenu): looked at before anything is put on,
		// taken off for a save or a load, or taken off as the session ends, so none of those works on the world before's
		// workbenches as if they were this world's. One opened and closed since the last look is seen by its count.
		void SeeMainMenu()
		{
			const bool  open = OpenMenus::MainMenuOpen();
			const auto  menus = OpenMenus::MainMenus();
			const bool  since = std::exchange(benchMenusSeen, menus) != menus;
			const auto  benchesBefore = onBenches.On().size();
			BenchEngine benches;
			const auto  off = onBenches.MainMenu(benches, open, since);
			if (benchesBefore > 0 && onBenches.On().empty()) {
				REX::INFO("WorkshopSync: the main menu: friends' pieces' worth on {} workbenches of the world before forgotten; {} values still on them taken off", benchesBefore, off);
				NoteResourcesOn();
			}
		}

		// The host's settlement figures as last heard (WorkshopNumbers.h; a friend's game). Locked: the workshop bar's hooks
		// read them on whatever thread fills the bar.
		std::mutex             numbersLock;
		WorkshopNumbers::Heard numbersHeard;        // under numbersLock
		std::size_t            numbersLeftOut = 0;  // workbenches the last Apply left out of the mirror: the host's figures show there (under numbersLock)

		std::map<std::uint32_t, ResourceMirror::Values> friendsWorth;  // what friends' pieces count for at each workbench, as last applied (FriendsWorth)

		// The artillery of friends' pieces on each workbench, as the Minutemen's "Old Guns" last looked at it.
		std::map<std::uint32_t, float> artillerySeen;

		// Min03Script reads the Castle's artillery only when a workshop event tells it to look (HandleWorkshopEvent), and a
		// number we put on a workbench sends none. So it is told to look when that number has changed and is on.
		void NoteArtillery(const std::map<std::uint32_t, ResourceMirror::Values>& a_totals)
		{
			constexpr std::uint32_t MIN03 = 0x000AA778;  // "Old Guns"
			constexpr std::uint16_t QUEST_RUNNING = 0x0001;
			const auto              guns = [](const std::map<std::uint32_t, ResourceMirror::Values>& a_values, std::uint32_t a_bench) {
				const auto it = a_values.find(a_bench);
				return it != a_values.end() ? it->second[ResourceMirror::kArtillery] : 0.0f;
			};
			std::set<std::uint32_t> benches;
			for (const auto& [bench, values] : a_totals) {
				benches.insert(bench);
			}
			for (const auto& [bench, seen] : artillerySeen) {
				benches.insert(bench);
			}
			bool changed = false;
			for (const auto bench : benches) {
				const auto now = guns(a_totals, bench);
				const auto it = artillerySeen.find(bench);
				if ((it != artillerySeen.end() ? it->second : 0.0f) == now || guns(onBenches.On(), bench) != now) {
					continue;  // as it was, or not on (a save under way)
				}
				artillerySeen[bench] = now;
				changed = true;
			}
			if (!changed) {
				return;
			}
			const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(MIN03);
			if (quest && (quest->data.flags & QUEST_RUNNING) != 0) {
				const bool asked = Papyrus::CallMethod(quest, "Min03Script", "HandleWorkshopEvent", false);
				REX::INFO("WorkshopSync: friends' artillery on our workbenches changed: Old Guns {}", asked ? "looks at it again" : "could not be asked to look again");
			}
		}

		void PutResourcesOn(Clock::time_point a_now)
		{
			nextResourceApply = a_now + ResourceMirror::APPLY_EVERY;
			SeeMainMenu();
			TallyEngine tally;
			BenchEngine benches;
			// A settlement whose figures the host's game tells is the host's: no worth of copies goes on our workbench there, and
			// what was on it comes off (WorkshopNumbers::WithoutHosts).
			auto totals = theirResources.Totals(tally);
			{
				std::scoped_lock n{ numbersLock };
				numbersLeftOut = WorkshopNumbers::WithoutHosts(totals, numbersHeard);
			}
			friendsWorth = totals;
			if (const auto changed = onBenches.Apply(benches, totals, a_now); changed > 0) {
				resourceChanges += static_cast<std::uint32_t>(changed);
				NoteResourcesOn();
			}
			NoteArtillery(totals);
		}

		// Our world is gone: what our tracked pieces counted for at friends' is sent as nothing, and those of the next world
		// are found again (Reporter::WorldGone).
		void ForgetOwnPieces(std::string_view a_why)
		{
			if (const auto gone = resources.WorldGone(); gone > 0) {
				REX::INFO("WorkshopSync: {}: {} of our pieces counting in friends' settlements were the world before's; sent as counting for nothing", a_why, gone);
			}
		}

		void ResourceFrame(Clock::time_point a_now)
		{
			// The main menu: the world played until it opened is gone, whatever comes next, and a coc from it sends no message
			// (no load, no new game). While it is open, no piece of ours is looked for (the old world's may still be in memory);
			// one opened and closed between two frames is seen by its count.
			const bool atMainMenu = OpenMenus::MainMenuOpen();
			if (const auto menus = OpenMenus::MainMenus(); atMainMenu || menus != mainMenusSeen) {
				mainMenusSeen = menus;
				ForgetOwnPieces("the main menu");
			}
			if (!atMainMenu && a_now >= nextResourceTrack) {
				nextResourceTrack = a_now + WorkshopPower::AUDIT_EVERY;
				TrackOwnResources();
			}
			SendResources(a_now);
			if (a_now >= nextResourceApply) {
				PutResourcesOn(a_now);
			}
		}

		// The new world's clear of what we put on the old one's workbenches (Applier::ForgetWorld), and what a loaded save's
		// record says it held taken off (OnGameLoaded says which, and why).
		void ClearResourcesForNewWorld(bool a_newGame)
		{
			artillerySeen.clear();
			BenchEngine benches;
			const auto  unreached = onBenches.On().size();
			if (const auto off = onBenches.ForgetWorld(benches, a_newGame); off > 0) {
				REX::WARN("WorkshopSync: the new game's workbenches still held {} values of friends' pieces; taken off", off);
			} else if (!a_newGame && unreached > 0) {
				REX::WARN("WorkshopSync: {} workbenches of the world before couldn't be reached before the load; forgotten", unreached);
			}
			BenchValues leftover;
			{
				std::scoped_lock l{ resourceRecordLock };
				leftover.swap(resourcesLoaded);
			}
			if (a_newGame) {
				leftover.clear();  // a new game has no save: a record read for an earlier load is no record of its
			}
			if (const auto off = ResourceMirror::TakeOffRecord(benches, leftover); !leftover.empty()) {
				resourcesLeftover += static_cast<std::uint32_t>(off);
				REX::WARN("WorkshopSync: the save held friends' pieces' worth on {} workbenches; {} values taken off (only what each still holds)", leftover.size(), off);
			}
			NoteResourcesOn();
		}

		// Friends' pieces off our workbenches (the session ended).
		void TakeResourcesOff(std::string_view a_why)
		{
			SeeMainMenu();  // a session ended at the main menu: only what the workbenches still hold comes off
			BenchEngine benches;
			if (const auto off = onBenches.TakeAllOff(benches); off > 0) {
				REX::INFO("WorkshopSync: {}: {} values of friends' pieces taken off our workbenches", a_why, off);
			}
			NoteResourcesOn();
		}
	}
}
