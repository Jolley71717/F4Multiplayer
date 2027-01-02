#pragma once

#include "Protocol.h"

#include "game/GearWire.h"
#include "game/SavedIds.h"
#include "game/StorageAccessPage.h"
#include "game/StorageView.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Shared storage in the engine (the host's bSharedStorage; the rules are StorageView.h and the server's StorageBook.h):
// a home's or a settlement's container has one true copy, the host's game's.
//
// - The host's game lists each storage container near its player that isn't a workbench (a scan every few seconds),
//   once since the session began or its world last loaded, which claims it for the session. A friend's take its
//   container held less of than the server knew goes back as a shortfall (LootSync), and the container is listed again.
// - A friend's game, as its container menu shows a container the host's game keeps: the shared things its copy held
//   (ammo, aid, junk: LootScope's) are set aside, out of reach, the server is asked for the true copy, and its contents
//   come into the copy. Their takes and puts go out as any loot (WorldSync), checked by the server. As the menu closes
//   (or before a save or a load, or as the session ends) the session's things leave the copy and what was set aside
//   comes back. A move the server refused is undone: a take given back, a put returned (OwnGear's kStorageUndo, the
//   one change made to our player, only ever through StorageView::Client).
// - A load or a rejoin: once its catch-up has come, our game settles (OnCaughtUp): the server undoes in the true copy
//   our moves there that the loaded world lacks, and our moves it never numbered go late. Our player keeps what the
//   save has. A save keeps our moves still unanswered and those its world lacks in its co-save record (SaveRecord),
//   and which of our takes' shortfalls it gave back.
//
// StorageView::Client holds the rules; this is its engine. The engine's own inventory changes made here are kept out of
// WorldSync's watch (Applying). Main thread only, but for Applying and the menu entry points, which post to it.
namespace LootSync
{
	struct Corrected;
}

namespace Storage
{
	// ---- the session (Session.cpp) ------------------------------------------------------------------------

	// The rules say whether the session keeps storage (Protocol::SessionRules::KeepsStorage), whether friends are shown it too, and
	// whether weapons and armor are in it (StorageGate::GearHalf).
	void OnWelcome(const Protocol::SessionRules& a_rules, bool a_hosting, std::uint64_t a_session);
	// The host turned shared storage on or off as the session runs (kSessionRules). The containers open or close to friends. When the
	// session keeps storage only from here on, our side first goes as at a rejoin (OnDisconnected's storage part, then OnWelcome
	// in the same session), and the server sends the owner table and the catch-up after it. Whether they opened or closed here:
	// not when it is as it was, nor out of a session.
	bool OnRuleChanged(const Protocol::SessionRules& a_rules);
	void OnDisconnected();
	void OnOwners(const Protocol::StorageOwners& a_owners);
	// The workbenches a keeper's supply lines link to one they keep (SupplyLines.h): viewed with it at our builds there.
	void OnBenchLinks(const Protocol::BenchLinks& a_links);
	void OnContents(const Protocol::StorageListing& a_contents);
	// What the session had put into our own copy before it was kept: never ours for the pile (StashWorld::Mirrored::AtLeast).
	void OnEarlier(const Protocol::StorageListing& a_earlier);
	void OnRefused(const Protocol::StorageRefusal& a_refusal);
	// The world state the server just sent answers our requests up to a_caughtUp.asked: our moves at a friend's storage are
	// settled once it answers our latest (StorageView::Side::CaughtUp).
	void OnCaughtUp(const Protocol::StorageCaughtUp& a_caughtUp);

	// ---- the one pile (PileStash.h, StashWorld.h; StorageView::Client, "the one pile") ----
	void OnMarks(const Protocol::PileMarks& a_marks);
	void OnTotals(const Protocol::PileTotals& a_totals);  // after the world state it follows
	void Corrected(const LootSync::Corrected& a_told);     // what became of a correction OnTotals asked for: the log's
	void OnStashRefused(const Protocol::StashRefusal& a_refusal);
	void OnAccess(const Protocol::StorageAccessRight& a_right);  // whether our player may use a container (StorageGuard.h)

	// The menu's page of who may use the container our player opened last, if it is theirs to say; and their word on it. The server
	// decides, and the page shows what it says (OnAccess). Main thread.
	[[nodiscard]] std::optional<StorageAccessPage::Page> AccessPage();
	bool                                                 SetAccess(const Protocol::SetStorageAccess& a_set);  // false: not in a session
	void OnGoodbye(const Protocol::Goodbye& a_goodbye);
	void OnWorldOrigin(const Protocol::WorldOrigin& a_origin);  // what the host's world was made from
	// Our player wants to leave: their share of the host's containers is handed back first. True when they may go at once; else
	// once MayGo says so (its time limit is in it, and a link that fails ends the wait).
	[[nodiscard]] bool Leave();
	[[nodiscard]] bool MayGo();
	// Every frame in the world while we are in no session: what waited for a container goes in as it loads.
	void IdleFrame();
	// Our character's ID, each time it is looked at once the character has its name (CharacterBinding::Character).
	void PlayedAs(std::uint32_t a_character);
	// The co-save's record of our world for the pile, apart from the session's (StashWorld::Record).
	[[nodiscard]] std::vector<std::uint8_t> SaveWorldRecord();
	void LoadWorldRecord(std::uint32_t a_version, std::span<const std::uint8_t> a_bytes, const std::function<std::optional<std::uint32_t>(std::uint32_t)>& a_resolve);

	// A packet we were to send that the session's numbering couldn't carry (FormTranslate dropped it): a move of ours at a
	// friend's storage among them is undone, as it never went.
	void Unsent(std::span<const std::uint8_t> a_packet);

	// Weapons and armor in the one pile (StorageGate::GearHalf): whether this game's half is on, and whether those put into a container
	// of it go in (otherwise they are gifts).
	[[nodiscard]] bool GearOn();
	[[nodiscard]] bool GearOpen();
	// The host's container has a weapon or armor there is no number for, so it isn't listed: said once for each.
	void GearUncounted(std::uint32_t a_container);

	// The numbers weapons and armor have in our game, for its messages (Session) and for what counts them. The main thread.
	[[nodiscard]] GearWire::Wire& Gear();
	// Main thread: our player or our game moved a weapon or armor there and nobody can say which one. The host's game lists the container
	// again, a friend's asks for its contents if it shows them.
	void                       GearUnknown(std::uint32_t a_container);
	// Main thread: another player's change of weapons or armor in our copy of a friend's storage, which our menu shows, and how many of
	// a kind there are the session's (StorageView::Client).
	void                       ShowGear(const Protocol::ContainerChange& a_change);
	[[nodiscard]] std::int64_t GearShown(std::uint32_t a_container, std::uint32_t a_item);
	// ... and what the session does with them at the host's own (LootSync::World).
	[[nodiscard]] bool                        KeepsPile();
	void                                      TooManyKinds(std::uint32_t a_container);
	[[nodiscard]] std::optional<std::int64_t> GearHere(std::uint32_t a_container, std::uint32_t a_item);
	[[nodiscard]] bool                        CanMake(std::uint32_t a_item);
	std::int64_t                              PutGear(const Protocol::ContainerChange& a_change);
	std::int64_t                              TakeGear(const Protocol::ContainerChange& a_change, bool a_toPlayer);
	// One of our messages has a weapon or armor there is no number for, and doesn't go: said once for each container.
	void GearUnsent(std::span<const std::uint8_t> a_packet);

	// Before a save or a load, between WorldSync::FlushLoot (the player's last moves) and sending what WorldSync queued:
	// no save keeps the session's things in a friend's copy. Then a load's world is a save's (OnGameLoaded).
	void BeforeSaveOrLoad();
	void OnGameLoaded();

	// The co-save's record (main.cpp): our moves at a friend's storage still unanswered as the save was made, and those
	// numbered that its world lacked (the true copy undid them).
	// (StorageRecord.h: its version and bytes; no bytes: nothing to keep)
	struct SavedRecord
	{
		std::uint32_t             version = 0;
		std::vector<std::uint8_t> bytes;
	};
	// The weapons and armor of all shared storage's records, in one of their own (GearRecord.h). JoinGear: every record of the save is
	// read, and before anything asks what it had.
	[[nodiscard]] std::vector<std::uint8_t> SaveGear();
	void                                    LoadGear(std::uint32_t a_version, std::span<const std::uint8_t> a_bytes, const SavedIds::ToOurs& a_toOurs);
	void                                    JoinGear();
	[[nodiscard]] SavedRecord SaveRecord();
	void                      LoadRecord(std::uint32_t a_version, std::span<const std::uint8_t> a_bytes, const SavedIds::ToOurs& a_toOurs);
	void                      RevertRecord();

	// Every frame while welcomed: unanswered moves time out, and the host's game lists what it has loaded.
	void Frame();

	// Main thread: we are about to move our player far away: the view of what the quick list shows ends.
	void Travelling();

	// ---- the container menu (any thread: posted to the main thread) ------------------------------------------

	void OnMenuShown(RE::ObjectRefHandle a_container);
	void OnMenuClosed();

	// ---- the host's workbench (any thread: posted to the main thread) ---------------------------------------
	//
	// A settlement's workbench the host owns is listed like any storage, so it has one true copy too, the host's. Workshop
	// mode and the crafting menus (chemistry, cooking, weapons, armor, power armor, robots) read it straight, not through a
	// container menu: Workshop::RefillSharedWorkshopContainer (1.11.240: 2194977) copies the workbench, the benches its
	// supply lines reach and the player into a container of its own as workshop mode starts and after every build or scrap,
	// and a crafting menu's gather (WorkbenchMenuBase::UpdateOptimizedAutoBuildInv, 2224955) does the same for its recipes. A
	// build or a craft takes its components out of the real workbench (Workshop::RemoveItemFromWorkshopContainers, 2195117:
	// the workbench first, then the supply benches, then the player), and a scrap or a leftover puts into it, all as
	// ordinary inventory changes there. So a friend's game opens a view of the host's workbench as its workshop mode or its
	// crafting menu does (what its copy held of the shared things set aside, the true copy shown in their place), fills the
	// engine's own container again whenever what its copy shows changes, and reports the engine's takes and puts at it as
	// moves (WorldSync); the host's game reports its own (a build, a scrap, the day's production) as the keeper's. Nothing is
	// linked, placed or given to a script: only the workbench's inventory changes, as it does in vanilla.

	// Workshop mode started or ended at a_workshop (Workshop::WorkshopModeEvent).
	void OnWorkshopMode(std::uint32_t a_workshop, bool a_start);
	// A crafting menu (a WorkbenchMenuBase) opened or closed: the workbench it reads is found once it is open.
	void OnWorkbenchMenu(bool a_opening);
	// Watches workshop mode (at game data, with WorldSync's other sinks), and the scripts' AddItem and RemoveItem (Scripted).
	void Install();

	// Whether a_container is a settlement's workbench shared storage keeps for the session (LootScope's sharedBench).
	// Main thread.
	[[nodiscard]] bool SharedBench(std::uint32_t a_container);
	// The same, from any thread (WorldSync's ContainerWatcher): workbenches the owner table names or our game listed.
	[[nodiscard]] bool WatchesBench(std::uint32_t a_container);
	// Whether our game keeps the true copies (the host's, with the rule on). Any thread.
	[[nodiscard]] bool KeepsTrueCopies();
	// Whether this thread is running a script's AddItem or RemoveItem (the game's own Papyrus functors, hooked).
	[[nodiscard]] bool Scripted();
	// A change our own game's scripts (or a container emptied into it) made to a workbench another game keeps: never the
	// session's (StorageView::Client::Local). Any thread: handled on the main thread, before the view's next change.
	void LocalChange(std::uint32_t a_container, std::uint32_t a_item, std::int32_t a_count);
	// Our workshop mode placed a_piece at a_bench (WorkshopSync, the main thread). True when a_bench is a friend's workbench
	// we view, so the engine's takes for the piece may yet be refused: the caller holds back what it would tell the session
	// of the piece until WorkshopSync::BuildSettled (it stands) or WorkshopSync::TakeBackBuild (it couldn't be paid for:
	// StorageView::Client::BuildPlaced) is called for it, within StorageView::BUILD_SETTLE_WITHIN.
	[[nodiscard]] bool BuildPlaced(std::uint32_t a_piece, std::uint32_t a_bench);
	// Our own engine is about to scrap or store a piece in workshop mode (WorkshopSync's ScrapAcceptHook and StoreAcceptHook,
	// the engine's own way; the main thread): a piece placed in the same moment is not judged (StorageView::Client::OwnScrap).
	void OwnScrap();
	// The engine used up a_count of our player's own a_item, with no reference to show for it (WorldSync's
	// ContainerWatcher, any thread). Noted only in workshop mode at a friend's workbench we view: maybe a build's, for what
	// the workbenches lacked, and returned if that build is taken back.
	// The event names no cause, so this relies on its guards: the watcher leaves out Storage's and Gifts' own changes
	// (Applying) and any removal that names a reference (a drop); only workshop mode at a friend's workbench we view
	// notes one (buildsFromBench); and only what falls within StorageView::BUILD_PAIR_WITHIN of a placed piece that is then
	// taken back is ever returned. Another system's removal from our player inside that window (none is known to run in
	// workshop mode) would be returned with the build.
	void PlayerUsed(std::uint32_t a_item, std::int32_t a_count);
	// A friend's change for a workbench shared storage watches (WatchesBench): made here, as one of our own changes (never
	// reported), and the menus reading it are filled again; true if it was one. Any other container's is WorldSync's to make.
	// Main thread.
	[[nodiscard]] bool ApplyAtBench(const Protocol::ContainerChange& a_change);
	// Our player's inventory changed to undo a move of theirs the session never numbered (a container a player built:
	// LootSync's BuiltRefused, which alone makes such a change besides StorageView), as one of Storage's own changes (never
	// reported): given back (> 0) or taken back (< 0, no more than they have). What moved. Main thread.
	std::int64_t UndoOnPlayer(const StorageView::PlayerChange& a_change);
	// A change our own game made to a workbench outside any menu (a repair a friend asked for, paid from it:
	// WorkshopSync): the menus reading it are filled again. WorldSync reports the change itself, as any of the engine's
	// there. Main thread.
	void BenchChanged(std::uint32_t a_container);
	// Whether the dev channel's `storage trace` logs each change at a watched workbench.
	[[nodiscard]] bool Tracing();

	// ---- WorldSync's loot ------------------------------------------------------------------------------------

	[[nodiscard]] StorageView::Keeper           KeeperOf(std::uint32_t a_container);
	[[nodiscard]] std::optional<std::uint32_t> ViewFrom(std::uint32_t a_container);
	[[nodiscard]] std::uint32_t                 KeptSince(std::uint32_t a_container);
	[[nodiscard]] bool                          Aliased(std::uint32_t a_container, std::uint32_t a_item);
	[[nodiscard]] bool                          Reporting(const Protocol::ContainerChange& a_change);
	[[nodiscard]] std::int32_t                  OwnTaken(const Protocol::ContainerChange& a_change);
	void                                        OwnStorage(const Protocol::IndexedContainerChange& a_change, bool a_lacking);
	// Another player's take found our copy, while it shows a friend's container, holding fewer (Client::CopyShort).
	void CopyShort(std::uint32_t a_container);
	// Our own player put something into a container our game keeps, reported now: it is listed again a while after (Side::OwnPut).
	void OwnPut(std::uint32_t a_container);
	// Somebody else took something out of a container our game keeps (an NPC; not our player's companion, whose takes are reported): it
	// is listed again at the next scan.
	void OthersTook(std::uint32_t a_container);
	void                                        Short(std::uint32_t a_index, const Protocol::ContainerChange& a_change, std::int32_t a_missing);

	// LootSync::World's part of the one pile.
	[[nodiscard]] bool PileChange(const Protocol::IndexedContainerChange& a_change);
	[[nodiscard]] bool PileBack(std::uint32_t a_index);
	[[nodiscard]] bool OwnShare(std::uint32_t a_index);
	[[nodiscard]] bool PlayerHere();
	void               Rewound(std::uint32_t a_next);
	void               CopyMoved(const Protocol::ContainerChange& a_change, bool a_ours);
	[[nodiscard]] std::int64_t PutThere(std::uint32_t a_container, std::uint32_t a_item);
	// Whether anybody but the session ever changed what our own copy of a container holds; the session is about to change it; our
	// player moved something in or out of it. Main thread.
	[[nodiscard]] bool UsedByPlayer(std::uint32_t a_container);
	void               SessionChanges(std::uint32_t a_container);
	void               PlayerMoved(std::uint32_t a_container);

	// Whether this thread is making one of Storage's own inventory changes (WorldSync's ContainerWatcher leaves them out).
	[[nodiscard]] bool Applying();

	// For `net status`.
	[[nodiscard]] std::string Describe();

	// The dev channel's `storage` (docs/DEV-CHANNEL.md): status; owners; `view <ref>` / `close` (what the menu's show and
	// close do, without the menu); `take <ref> <item> <count>` / `put <ref> <item> <count>` (a transfer between our player
	// and the container, as the menu makes one); `count <ref> <item>`; `bench [item]` (the workbench our workshop mode or
	// crafting menu reads, and an item's count in each list); `related on|off|auto` (whether our world counts as the host's save's); `build <item> <count>` (a build's take, in workshop mode).
	[[nodiscard]] std::string Command(std::string_view a_args);
}
