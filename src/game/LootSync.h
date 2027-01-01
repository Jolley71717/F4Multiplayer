#pragma once

#include "Protocol.h"
#include "game/BuiltHolders.h"
#include "game/ContainerLedger.h"
#include "game/LootScope.h"
#include "game/StorageView.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <deque>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

// Loot between one player's game and the session, as WorldSync runs it: which of the player's own item
// moves are reported, and how other players' container changes go into our world (in session order,
// each container's in its order, waiting while a container isn't loaded or an NPC still lives here).
// Kept free of the game so it can be tested against a real server; WorldSync reads the engine for it
// (World), and the tests make a world up.
namespace LootSync
{
	using Clock = ContainerLedger::Clock;

	// An item the player moved between their inventory and a container or an NPC, or one somebody else in our game took
	// from there (taker).
	struct Move
	{
		std::uint32_t holder = 0;
		std::uint32_t item = 0;   // base form
		std::int32_t  count = 0;  // < 0: taken from the holder
		std::uint32_t taker = 0;  // 0: our player's move; else who has it now (only our companion's take is the session's: World::OurCompanion)
		bool          others = false;  // the taker is an NPC and nobody's companion, at storage our game keeps (Report sets it)
	};

	// A change at a workbench shared storage keeps that is no move of our player's (WorldSync's OnBenchChanged): a_count into it
	// (> 0) or out of it, to a_to (0: to nobody, a build's components). In the game that keeps the true copy, what somebody took
	// has its taker, as a take from a chest has. In a friend's game it is a move at the copy they view, whoever made it.
	constexpr Move BenchMove(std::uint32_t a_bench, std::uint32_t a_item, std::int32_t a_count, std::uint32_t a_to, bool a_keepsTrueCopies)
	{
		return { a_bench, a_item, a_count, a_keepsTrueCopies && a_count < 0 ? a_to : 0, false };
	}

	// One stack a holder has, as the game reads it.
	struct Stack
	{
		std::uint32_t item = 0;  // base form
		std::int32_t  count = 0;
		bool          questAlias = false;  // it fills a quest alias
	};

	// What became of a correction of the shared pile's count in the host's game (Loot::Correct).
	struct Corrected
	{
		enum class What
		{
			kIn,       // tried in our world: before and after say what it did
			kLeftOut,  // the holder or the item isn't shared here (scope): never tried again
			kWaits     // the holder can't be changed yet: tried again as the other waiting changes are
		};

		What                      what = What::kIn;
		Protocol::ContainerChange change;
		std::int64_t              before = 0;        // how many the holder held, and holds now
		std::int64_t              after = 0;
		bool                      reachable = true;  // World::Loaded or FromAfar
		bool                      stocked = true;    // World::Stocked, before it was tried
		LootScope::Scope          scope = LootScope::Scope::kShared;

		// All of it is in our world (a take of more than there was is not).
		[[nodiscard]] bool Whole() const { return what == What::kIn && after - before == change.count; }
	};

	// What the game says about the references and forms involved, and how a change goes into it.
	class World
	{
	public:
		virtual ~World() = default;

		// What the holder has now (for an emptied holder: Protocol::CONTAINER_EMPTIED). Nothing, by default.
		virtual std::vector<Stack> Stacks(std::uint32_t) { return {}; }
		// The game has made the holder's inventory (a container rolls its leveled loot as it first loads): an emptied
		// holder waits until then, or its first load would fill it after all.
		virtual bool               Stocked(std::uint32_t) { return true; }

		// The holder can be changed now: we are in the world (out of the opening) and its reference is here.
		virtual bool                   Loaded(std::uint32_t a_holder) = 0;
		// The holder can be changed now though it isn't loaded (Loaded): a settlement's workbench shared storage keeps
		// (Storage::WatchesBench), whose inventory the engine itself changes from afar (a build's supply lines, a settlement's
		// production), and so does Storage. We are in the world, and its reference is here. None, by default.
		virtual bool                   FromAfar(std::uint32_t) { return false; }
		// The holder can take item work now: an actor (a corpse, a living NPC) is one only once the engine has it ready and
		// quiet (ItemWork.h), as every change to its inventory queues engine work that reads its 3D; anything else always is. A
		// change to a holder that isn't waits like one that isn't loaded, and goes in on a later try. Always, by default.
		virtual bool                   ReadyForItems(std::uint32_t) { return true; }
		// A change went into the holder (Apply): the next waits its quiet time (ItemWork::QUIET). Nothing, by default.
		virtual void                   ItemWorked(std::uint32_t) {}
		virtual LootScope::HolderFacts Holder(std::uint32_t a_holder) = 0;
		// The item's own facts (questAlias is the holder's: see QuestAlias).
		virtual LootScope::ItemFacts   Item(std::uint32_t a_item) = 0;
		// Weapons and armor in shared storage: how many of each class a_holder has that the session may have, by inner number
		// (GearWire.h), without the copies that stand for gifts. Empty with gear off. None: it can't be told now, or there is no
		// number for one of them.
		virtual std::optional<std::map<std::uint32_t, std::int64_t>> Gear(std::uint32_t) { return std::map<std::uint32_t, std::int64_t>{}; }
		// The holder's stack of the item fills a quest alias.
		virtual bool                   QuestAlias(std::uint32_t a_holder, std::uint32_t a_item) = 0;
		// Puts another player's change into the world, there and then (a take takes what is there): what is read after it (the
		// holder's counts, the next change to it in the same batch, a copy deleted and what is left in it moved) finds it in.
		// The game's (InventoryNow) does what the console's removeitem and additem do; the console's own ran queued, a moment
		// later, and every read in between missed it.
		virtual void                   Apply(const Protocol::ContainerChange& a_change) = 0;
		// Takes the session's share out of one of our copies (a_change.count < 0), there and then: one that goes (CopyGoing), or
		// one brought to show less (Show: the piece emptied by its scrap). Right after, the copy may be deleted and what is left
		// in it moved into our player's pockets or the copy kept of its piece (InventoryStacks::MoveAll). Apply, by default (the
		// game's Apply is there and then too; its TakeOutNow skips the workbench step, a copy is never one).
		virtual void                   TakeOutNow(const Protocol::ContainerChange& a_change) { Apply(a_change); }

		// ... of weapons or armor into our copy of a friend's storage, which our menu shows (StorageView::Client::ShowGear).
		virtual void                   ShowGear(const Protocol::ContainerChange& a_change) { Apply(a_change); }
		// How many of a kind of them there are the session's (StorageView::Client::Showing): the copy may hold some of our own.
		virtual std::int64_t           GearShown(std::uint32_t, std::uint32_t) { return 0; }

		// ... in our own containers, the host's: whether we are the host, whose world the pile is in.
		virtual bool                         KeepsPile() { return false; }
		// That container holds more kinds than a listing has room for, weapons or armor among them: it isn't listed.
		virtual void                         TooManyKinds(std::uint32_t) {}
		// How many of a kind there are, without the copies that stand for gifts. None: it can't be told now.
		virtual std::optional<std::int64_t>  GearHere(std::uint32_t, std::uint32_t) { return std::nullopt; }
		// Whether our game can make one of that kind (it may lack the mod it is from).
		virtual bool                         CanMake(std::uint32_t) { return true; }
		// Puts them in, or takes that very kind out (into our player's inventory, the pieces themselves: a_toPlayer). How many.
		virtual std::int64_t                 PutGear(const Protocol::ContainerChange&) { return 0; }
		virtual std::int64_t                 TakeGear(const Protocol::ContainerChange&, bool /* a_toPlayer */) { return 0; }

		// Shared storage (StorageView.h): who keeps the holder's true copy. Nobody, by default (no rule).
		virtual StorageView::Keeper           Keeper(std::uint32_t) { return StorageView::Keeper::kNone; }
		// While our menu is open on our copy of a friend's storage: the first numbered change its contents lack.
		virtual std::optional<std::uint32_t> ViewFrom(std::uint32_t) { return std::nullopt; }
		// Our move at a friend's storage is to go to the server (it may come back refused). False: it can't be followed
		// now (too many unanswered), so it isn't sent, and the world has undone it.
		virtual bool                         Reporting(const Protocol::ContainerChange&) { return true; }
		// How many of a take of ours there are our player's own, which lay in our copy among the session's.
		virtual std::int32_t                 OwnTaken(const Protocol::ContainerChange&) { return 0; }
		// One of our own moves at a friend's storage came back numbered, in session order (live, or in a catch-up).
		// a_lacking: our world doesn't have it (the save we loaded is from before it). Our moves there numbered before it
		// was kept (KeptSince) don't come: they were ordinary loot, and its claim took our puts back out of the host's copy.
		virtual void                         OwnStorage(const Protocol::IndexedContainerChange&, bool) {}
		// Another player's take found our copy of a friend's storage, which our menu shows, holding fewer than taken.
		virtual void                         CopyShort(std::uint32_t) {}
		// Our own player put something into storage our game keeps, reported now.
		virtual void                         OwnPut(std::uint32_t) {}
		// Somebody who is neither our player nor their companion took something out of storage our game keeps. It isn't reported.
		virtual void                         OthersTook(std::uint32_t) {}
		// A friend's numbered take (a_index) our storage held a_missing fewer of than taken.
		virtual void                         Short(std::uint32_t, const Protocol::ContainerChange&, std::int32_t) {}
		// The first change numbered while a friend's storage was kept: our takes before it were ordinary loot, never undone.
		virtual std::uint32_t                KeptSince(std::uint32_t) { return 0; }
		// While our menu shows a friend's storage: an item that stays our own there for the view (a quest alias holds a stack
		// of it in our copy: StorageView::Side::Open).
		virtual bool                         Aliased(std::uint32_t, std::uint32_t) { return false; }

		// The one pile (PileStash.h): a change by nobody goes into our world now. True when it was our own stash's or share's and is
		// done with; else it is put in as anybody's.
		virtual bool                         PileChange(const Protocol::IndexedContainerChange&) { return false; }
		// A move went into our own copy of a container nobody keeps (or a take did, at one our game keeps): our player's (a_ours) or
		// another's (StashWorld::Mirrored). Storage or not: a place that is the host's storage may be ordinary loot in our world, as its
		// settlement isn't our player's, and what the session put there is in the host's copy too.
		virtual void                         CopyMoved(const Protocol::ContainerChange&, bool) {}
		// How many of an item at our own copy of storage the session put there and nobody took since, by those moves
		// (StashWorld::Mirrored::Now). None: not counted, and Loot goes by its own count, which a load clears.
		virtual std::optional<std::int64_t>  PutThere(std::uint32_t, std::uint32_t) { return std::nullopt; }
		// The host's game: whether a change at a container of ours takes a share out of the one pile. Ours is the true copy for it
		// even with the rule off, as the shares are handed out then too.
		virtual bool                         PileBack(std::uint32_t) { return false; }
		// The host's game: whether that take is our own player's share, handed back to them as they may no longer use a friend's
		// container. No move of theirs: it goes out of the container here, and what it held of it into their inventory.
		virtual bool                         OwnShare(std::uint32_t) { return false; }
		// Whether our player's inventory can be changed now (ChangePlayer). Always, by default.
		virtual bool                         PlayerHere() { return true; }
		// The session's log goes on from a_next: what our world has from there on is none of it (Ledger::OnChunk).
		virtual void                         Rewound(std::uint32_t) {}
		// The host's game: what became of a correction (Loot::Correct), as it is tried or first has to wait. For the log.
		virtual void                         Corrected(const LootSync::Corrected&) {}
		// The host's game: our player has used this container of ours (Protocol::StorageListing::kHostUsed).
		virtual bool                         UsedByUs(std::uint32_t) { return false; }

		// Containers players built (BuiltHolders.h). The piece a reference our game made at runtime is: our own built
		// container (its key's builder 0, its ref the reference), or our copy of someone else's (that piece's key); none for
		// anything else. None, by default.
		virtual std::optional<BuiltHolders::Key> BuiltKeyOf(std::uint32_t) { return std::nullopt; }
		// Our copy of someone else's piece, while it is here (in a cell of ours, in memory): its reference ID, 0 when none.
		virtual std::uint32_t                    CopyOf(const BuiltHolders::Key&) { return 0; }
		// A friend's change at a piece of ours that was scrapped before it came, made at the workbench its contents went to
		// (Loot::Scrapped): a_change names the workbench, and the session is told of it as a move of ours there. Apply, by default.
		virtual void                             AtScrapBench(const Protocol::ContainerChange& a_change) { Apply(a_change); }
		// Our player's own inventory, to undo a move of theirs at one of those that the session never numbered (BuiltRefused):
		// a_count of the item given back to them (> 0) or taken back (< 0: no more than they have). What moved. Nothing, by
		// default.
		virtual std::int64_t                     ChangePlayer(const StorageView::PlayerChange&) { return 0; }
		// A friend's change numbered before our player's own move of the same item at an ordinary container went in first
		// (ContainerLedger::FriendBeforeOurs): a_wanted of the item into our player's inventory (< 0: out of it, the friend
		// took it first), a_moved of it moved (ChangePlayer). Nothing, by default.
		virtual void                             Reordered(const Protocol::ContainerChange&, std::int64_t /*a_wanted*/, std::int64_t /*a_moved*/) {}

		// Every player loots on their own (the session's rule, the host's bPerPlayerLoot: WorldSync has it from the welcome,
		// the same in every game of the session, never from our own ini; SessionRule): at a holder that is each player's own
		// under it (PerPlayerHolder: anything no game keeps for the session and no player built) nothing is reported or
		// applied, takes, puts and emptyings alike, so what a player puts there can't be had twice. Shared storage and the
		// containers players built sync as before: players put things there for each other. Off, by default.
		virtual bool                         PerPlayerLoot() { return false; }
		// Whether a Move's taker is our player's companion, run by our game (CompanionRules::TakesForUs). None, by default.
		virtual bool                         OurCompanion(std::uint32_t) { return false; }
		// Whether that is an NPC, no player and nobody's companion: what it takes of friends' shares is put back (kReportOthersTook).
		// Never for a container: a move from one to another (a script's, a supply line's day of food) loses nothing.
		virtual bool                         IsNpc(std::uint32_t) { return false; }
	};

	// With the session's per-player loot on (World::PerPlayerLoot), whether a_holder is each player's own: the one judge both
	// ends use (Loot's Report for our player's moves, TryApply for friends' changes), so it reads only what every game of
	// the session knows alike. A holder stays the session's when another game keeps it (shared storage: the server's owner
	// table names it, so Keeper says so in every game, kUs in the keeper's and kFriend in the rest) or a player built it
	// (a_built: BuiltHolders, the session's name for the piece). Anything else is each player's own: a chest, a corpse, and
	// a home's or a settlement's container while shared storage doesn't keep it. Nothing a game reads of its own save
	// decides it (IsStorage's owner, a settlement claimed, LootScope's facts at all): those differ between the games of a
	// session (the shared workshop never gives a friend the host's settlements, a home is bought in one save only), and
	// judged by them one game would send a put the other leaves out (lost) or keep a take the other applies (had twice).
	// With the rule off nothing is read.
	inline bool PerPlayerHolder(World& a_world, std::uint32_t a_holder, bool a_built)
	{
		return a_world.PerPlayerLoot() && !a_built && a_world.Keeper(a_holder) == StorageView::Keeper::kNone;
	}

	// The session's per-player loot rule as our game holds it (WorldSync's World::PerPlayerLoot): the last welcome's, the
	// host's bPerPlayerLoot. Kept through a load and a moment disconnected (a move made then belongs to the session we are
	// still in, and is judged by its rule), and let go as our game leaves the session (Session's SwitchServer: we left, we
	// stopped hosting, or we join another host): a move made while loading into the next session, before its welcome, is not
	// judged by the old session's rule. Any thread.
	class SessionRule
	{
	public:
		void               OnWelcome(bool a_perPlayerLoot) { perPlayerLoot = a_perPlayerLoot; }
		void               OnSessionLeft() { perPlayerLoot = false; }
		[[nodiscard]] bool PerPlayerLoot() const { return perPlayerLoot; }

	private:
		std::atomic<bool> perPlayerLoot{ false };
	};

	// What a holder holds of what the session shares (LootScope's: ammo, aid, junk, and no stack a quest alias holds), item
	// by item.
	inline std::map<std::uint32_t, std::int64_t> SharedIn(World& a_world, std::uint32_t a_holder)
	{
		std::map<std::uint32_t, std::int64_t> out;
		const auto                            holder = a_world.Holder(a_holder);
		for (const auto& stack : a_world.Stacks(a_holder)) {
			auto item = a_world.Item(stack.item);
			item.questAlias = stack.questAlias;
			if (LootScope::Of(holder, item, LootScope::Direction::kTake) == LootScope::Scope::kShared) {
				out[stack.item] += stack.count;
			}
		}
		return out;
	}

	// The items the session would share that a holder holds a stack of filling a quest alias (StorageView::Side::Open).
	inline std::set<std::uint32_t> Aliased(World& a_world, std::uint32_t a_holder)
	{
		std::set<std::uint32_t> out;
		const auto              holder = a_world.Holder(a_holder);
		for (const auto& stack : a_world.Stacks(a_holder)) {
			if (stack.questAlias && LootScope::Of(holder, a_world.Item(stack.item), LootScope::Direction::kTake) == LootScope::Scope::kShared) {
				out.insert(stack.item);
			}
		}
		return out;
	}

	// A change that waits to go into our world. Kept in the save (not aliveFor or alive).
	struct Pending
	{
		std::uint32_t             index = 0;
		Protocol::ContainerChange change;
		Clock::duration           aliveFor{};     // time in the world spent waiting for a living NPC to die
		bool                      alive = false;  // a living NPC holds it up (the last try found one, or one ahead of it did)
		bool                      ownShare = false;  // our player's share handed back (World::OwnShare). In the save too: ShareRecord
		bool                      apart = false;     // weapons or armor our game can't put in (yet): what comes after it doesn't wait (TryGear)
		bool                      done = false;      // goes at the end of the round
	};

	class Loot
	{
	public:
		// A change for a living NPC waits for it to die here (its kill may be on its way). One that never dies
		// (a companion's trade a joiner reported anyway) isn't kept for ever: after this long in the world.
		static constexpr Clock::duration NOT_YET_DEAD_LIMIT = std::chrono::minutes{ 10 };
		// Changes waiting, at most. Past it one waiting for a living NPC makes room; with none, the new change
		// is let go.
		static constexpr std::size_t MAX_PENDING = 4096;
		// Our moves at copies of built containers kept with what their booking did, until numbered or refused (BuiltRefused).
		static constexpr std::size_t MAX_BUILT_FLIGHTS = 4096;

		struct Counts
		{
			std::array<std::uint32_t, LootScope::SCOPES> keptSent{};     // the player's moves kept in this game, by scope
			std::array<std::uint32_t, LootScope::SCOPES> keptApplied{};  // other players' changes left out here, by scope
			std::uint32_t sent = 0;            // the player's moves reported (their companion's takes too)
			std::uint32_t companionSent = 0;   // ...of those, their companion's takes
			std::uint32_t pendingDropped = 0;  // waiting changes given up (a living NPC that never died, or no room)
			std::uint32_t pendingFull = 0;     // of those, for want of room
			std::uint32_t gearApart = 0;       // friends' puts of weapons and armor that couldn't go into our container (yet)
			std::uint32_t pileShort = 0;       // items our containers lacked of what the session's counts took out (Correct)
			std::uint32_t emptiedSent = 0;     // holders the player took the last shared stack from (CONTAINER_EMPTIED)
			std::uint32_t emptiedApplied = 0;  // other players' emptied holders emptied here
			std::uint32_t emptiedStacks = 0;   // stacks those took out of our world
			std::uint32_t emptiedKept = 0;     // items those left: the session put them in and nobody took them out since
			std::uint32_t emptiedOwn = 0;      // stacks those left: our copy's own (no friend took that item from the holder)
			std::uint32_t storageKept = 0;     // the player's moves at storage another game keeps, made with no view of it (their copy's own)
			std::uint32_t storageSkipped = 0;  // other players' changes to storage another game keeps, not shown here (no view of it)
			std::uint32_t stashKept = 0;       // items friends' takes at our player's own storage left there: more than the session put (TryApply)
			std::uint32_t storageOverflow = 0; // the player's moves at a friend's storage undone unsent (too many unanswered)
			std::uint32_t openApplied = 0;     // waiting changes that went in as our player opened their holder (Opened)
			std::uint32_t fromAfar = 0;        // changes that went in at a workbench shared storage keeps, not loaded here (FromAfar)
			std::uint32_t notReady = 0;        // tries put off because the holder, an actor, was not ready for item work (ReadyForItems)
			std::uint32_t machineSent = 0;     // sums of what scripts moved in containers our player built, told (ReportMachines)
			std::uint32_t machineShort = 0;    // ...items the session had in those that they didn't hold (Overtold)
			std::uint32_t builtContents = 0;   // what the session has in a piece, taken as it was told (Contents)
			std::uint32_t builtSent = 0;       // the player's moves at a container a player built (BuiltHolders), reported
			std::uint32_t builtApplied = 0;    // other players' changes at someone else's built container, put in our book of it
			std::uint32_t builtShown = 0;      // stacks moved in our copies of those to show the book (a change, or a menu opened)
			std::uint32_t builtOurs = 0;       // other players' changes at a container our player built, put in
			std::uint32_t builtGone = 0;       // ...left out: no such piece of ours now (scrapped since)
			std::uint32_t builtLate = 0;       // ...made at the workbench the scrapped piece's contents went to (AtBench)
			std::uint32_t builtElsewhere = 0;  // changes at a piece of another of our characters' worlds (nothing here)
			std::uint32_t builtRescued = 0;    // stacks taken out of a copy as it went, as its builder's piece has them
			std::uint32_t builtUnknown = 0;    // copies that went with what in them was our player's not known: nothing given
			std::uint32_t builtRefused = 0;    // the player's moves at those the session didn't number (refused, or unsent): undone
			std::uint32_t builtRefusedOld = 0; // ...answered for a move not made in the world we have now (a load since): left
			std::uint32_t builtStale = 0;      // other players' changes at a piece of ours numbered before its emptying: left out
			std::uint32_t builtCaughtUp = 0;   // copies brought to the book as they were found behind it (ShowCopies: made again)
			std::uint32_t othersTook = 0;      // NPCs' takes at storage our game keeps, told
			std::uint32_t reordered = 0;       // friends' changes put in before our own moves of the item there (FriendBeforeOurs)
			std::uint32_t tookFirst = 0;       // ...that took back out of our player's inventory what their take had first
			std::uint32_t tookFirstItems = 0;  // ...the items those moved out (less what a friend's put filled again)
			std::uint32_t tookFromPut = 0;     // ...items our player no longer had, put back in the container since: taken out of it
			std::uint32_t tookFromPutShort = 0;  // ...of those, items a friend's take numbered before ours had taken out already
		};

		// ---- the player's own moves --------------------------------------------------------------------

		// The player's moves since the last frame (or, before a save or a load, the frame that didn't come):
		// those that are the session's, encoded to go to the server in order. A holder the player took the
		// session's things from and that has none of them left goes out emptied after them (CONTAINER_EMPTIED):
		// each game rolls a chest's and an NPC's leveled loot on its own, so taking the same items can leave a friend's
		// copy holding more of them than ours did (TryEmpty says what a friend's copy gives up).
		std::vector<std::vector<std::uint8_t>> Report(std::span<const Move> a_moves, World& a_world)
		{
			// Takes our game made to put a reordered take right (TryApply: what our player put back of an item they had only
			// through a take a friend's came before), in the order the receiver has them: they go first.
			std::vector<std::vector<std::uint8_t>> packets;
			for (const auto& change : std::exchange(corrections, {})) {
				packets.push_back(Protocol::Encode(change, Protocol::MessageType::kReportContainer));
				++counts.sent;
			}
			// Somebody else's takes: our companion's are the session's, in their place among the player's. Any other NPC's stay ours,
			// and storage our game keeps is told as it is now: the session would count what they took as there still. There an NPC's
			// take is told as one too, in its place, so the session puts back what was friends'.
			if (std::ranges::any_of(a_moves, [](const Move& a_move) { return a_move.taker != 0; })) {
				std::vector<Move> ours;
				for (const auto& move : a_moves) {
					if (move.taker == 0 || (move.count < 0 && a_world.OurCompanion(move.taker))) {
						ours.push_back(move);
					} else if (a_world.Keeper(move.holder) == StorageView::Keeper::kUs) {
						a_world.OthersTook(move.holder);
						if (move.count < 0 && a_world.IsNpc(move.taker)) {
							ours.push_back(move);
							ours.back().others = true;
						}
					}
				}
				std::ranges::move(ReportMoves(ours, a_world), std::back_inserter(packets));
				return packets;
			}
			std::ranges::move(ReportMoves(a_moves, a_world), std::back_inserter(packets));
			return packets;
		}

	private:
		std::vector<std::vector<std::uint8_t>> ReportMoves(std::span<const Move> a_moves, World& a_world)
		{
			std::vector<std::vector<std::uint8_t>> packets;
			std::vector<std::uint32_t>             takenFrom;
			Restocked(a_moves, a_world);
			for (const auto& move : a_moves) {
				if (move.others) {
					const Protocol::OthersTook took{ move.holder, move.item, -move.count };
					if (LootScope::Of(a_world.Holder(move.holder), a_world.Item(move.item), LootScope::Direction::kTake) == LootScope::Scope::kShared) {
						packets.push_back(Protocol::Encode(took));
						++counts.othersTook;
					}
					continue;
				}
				const auto direction = move.count < 0 ? LootScope::Direction::kTake : LootScope::Direction::kPut;
				// A reference our game made at runtime is shared only as a container a player built: ours, or our copy of
				// someone else's (BuiltHolders). Anything else our game made no other game has.
				std::optional<BuiltHolders::Key> built;
				if (Protocol::IsBuiltHolderRef(move.holder)) {
					built = a_world.BuiltKeyOf(move.holder);
					if (!built || liveId == 0) {
						continue;
					}
				}
				// Storage another game keeps, with our menu not open on it (StorageView: our copy's own things then), or an item
				// whose stack there fills a quest alias (our copy's own: it never leaves it as a view ends): the player's own.
				const auto keeper = a_world.Keeper(move.holder);
				// (A companion never takes from a view: its take there is our copy's own too.)
				if (keeper == StorageView::Keeper::kFriend && (move.taker != 0 || !a_world.ViewFrom(move.holder) || a_world.QuestAlias(move.holder, move.item) ||
						a_world.Aliased(move.holder, move.item))) {
					++counts.storageKept;
					if (move.count < 0 && !a_world.ViewFrom(move.holder)) {
						a_world.CopyMoved({ move.holder, move.item, move.count }, true);  // (a put is their own, and no other game's)
					}
					continue;
				}
				// Per-player loot: our move at a holder each player has their own of stays in our game, and the holder is never
				// told emptied for it (takenFrom). Judged as a friend's game judges its change (PerPlayerHolder), before
				// anything our game alone says of the holder.
				if (PerPlayerHolder(a_world, move.holder, built.has_value())) {
					++counts.keptSent[static_cast<std::size_t>(LootScope::Scope::kPerPlayer)];
					continue;
				}
				// Here a living NPC is pickpocketing or a companion's trade: never the session's.
				const auto holder = a_world.Holder(move.holder);
				const auto scope = LootScope::Of(holder, a_world.Item(move.item), direction);
				if (scope != LootScope::Scope::kShared) {
					++counts.keptSent[static_cast<std::size_t>(scope)];
					// A weapon, a key or a note taken from a chest or corpse that holds nothing else the session shares leaves it
					// bare too (its own take isn't reported): a friend's copy may still hold more of what was taken from it before
					// (TryEmpty). Once told, not again for each gun taken after (told: until something shared is put back in it).
					if (direction == LootScope::Direction::kTake && (scope == LootScope::Scope::kPersonal || scope == LootScope::Scope::kWeaponArmor) &&
						LootScope::Of(holder, { .kind = LootScope::Item::kMisc }, direction) == LootScope::Scope::kShared && !toldBare.contains(move.holder) &&
						std::ranges::find(takenFrom, move.holder) == takenFrom.end()) {
						takenFrom.push_back(move.holder);
					}
					continue;
				}
				if (built) {
					// Named as the session names the piece (BuiltHolders::ToWire). Our book of a copy's piece has our move
					// at once, as our copy does: a copy is shown the book, and must not lose what our player just put in
					// (booked only as its echo came, a change of a friend's shown first would take it out again). The move is
					// made in our world already either way, so one the session doesn't number has to be undone there anyway:
					// the server answers it refused, and BuiltRefused undoes the move and its booking (kept until its echo).
					const auto change = BuiltHolders::ToWire(*built, liveId, move.item, move.count);
					if (!change || !Protocol::IsValid(*change)) {
						continue;
					}
					receiver.Reported(*change);
					packets.push_back(Protocol::Encode(*change, Protocol::MessageType::kReportContainer));
					++counts.sent;
					++counts.builtSent;
					if (built->builder == 0) {
						Told(*change);
					} else {
						const auto moved = book.Own(BuiltHolders::KeyOf(*change), move.holder, move.item, move.count, CountOf(move.holder, move.item, a_world));
						if (builtFlights.size() >= MAX_BUILT_FLIGHTS) {
							builtFlights.pop_front();  // (its refusal, if one comes, finds nothing to undo in our book)
						}
						builtFlights.push_back({ *change, moved });
					}
					continue;
				}
				Protocol::ContainerChange change{ move.holder, move.item, move.count };
				if (keeper == StorageView::Keeper::kFriend) {
					// Told, the true copy would refuse what it never had, and our player would lose their own.
					if (const auto own = a_world.OwnTaken(change); own > 0) {
						++counts.storageKept;
						a_world.CopyMoved({ change.container, change.item, -own }, true);
						change.count += own;
						if (change.count == 0) {
							continue;
						}
					}
				}
				// At a friend's storage it is checked by the server against the true copy, and may come back refused; one our
				// game can't follow now is undone there instead of sent.
				if (keeper == StorageView::Keeper::kFriend && !a_world.Reporting(change)) {
					++counts.storageOverflow;
					continue;
				}
				// A companion's take is none of our player's: put after a friend's, nothing of it comes out of their inventory
				// (the companion keeps it: a rare double, never a loss).
				receiver.Reported(change, move.taker == 0);
				packets.push_back(Protocol::Encode(change, Protocol::MessageType::kReportContainer));
				++counts.sent;
				counts.companionSent += move.taker != 0 ? 1 : 0;
				if (keeper == StorageView::Keeper::kFriend) {
					continue;
				}
				if (keeper == StorageView::Keeper::kUs && direction == LootScope::Direction::kPut) {
					a_world.OwnPut(move.holder);
				}
				Track(change, CountOf(move.holder, move.item, a_world) - move.count);  // ours is made: what it held before
				// (At storage our game keeps, only what leaves it: given back later, it is ordinary loot again.)
				if (holder.kind == LootScope::Holder::kContainer && (move.count < 0 || (live != 0 && keeper == StorageView::Keeper::kNone))) {
					a_world.CopyMoved(change, true);
				}
				toldBare.erase(move.holder);  // it holds something shared again (a put), or is about to be asked
				if (direction == LootScope::Direction::kTake && std::ranges::find(takenFrom, move.holder) == takenFrom.end()) {
					takenFrom.push_back(move.holder);
				}
			}
			for (const auto holder : takenFrom) {
				// A container that keeps what is put in it (a home's, a settlement's) may hold a friend's stash in their copy:
				// only the takes go out, and take what was taken. So may storage one game keeps for everyone.
				if (!LootScope::Rolled(a_world.Holder(holder)) || a_world.Keeper(holder) != StorageView::Keeper::kNone || HoldsShared(holder, a_world)) {
					continue;
				}
				const Protocol::ContainerChange change{ holder, Protocol::CONTAINER_EMPTIED, -1 };
				receiver.Reported(change);
				packets.push_back(Protocol::Encode(change, Protocol::MessageType::kReportContainer));
				++counts.emptiedSent;
				sessionPut.erase(holder);  // ours holds nothing shared
				auto& told = toldBare[holder];
				told.clear();
				for (const auto& stack : a_world.Stacks(holder)) {
					told[stack.item] += stack.count;
				}
			}
			return packets;
		}

	public:
		// Whether what our machines moved can go now: in a session, and with no world state on its way (what it says of our
		// pieces is held against what they hold: Overtold).
		[[nodiscard]] bool TellsMachines() const { return live != 0 && liveId != 0 && !receiver.Numbers().Asking(); }

		// What scripts moved in containers our player built, summed (MachineShare::ScriptedMoves), encoded to go to the server
		// in order. It is never numbered (Protocol::MachineMoves): the server moves on what it has in the piece and tells every
		// friend's game what that is now. Only what the session shares at all goes (a gun a machine made stays ours). A put
		// says no more than the piece holds now: what our player or a friend took of it since is told already, and a book that
		// gave a friend something the piece doesn't have would let it be had twice.
		std::vector<std::vector<std::uint8_t>> ReportMachines(std::span<const Move> a_moves, World& a_world)
		{
			std::vector<std::vector<std::uint8_t>> packets;
			Protocol::MachineMoves                 out;
			const auto                             send = [&] {
				if (!out.moves.empty()) {
					packets.push_back(Protocol::Encode(out));
					out.moves.clear();
				}
			};
			for (const auto& move : a_moves) {
				if (live == 0 || liveId == 0 || !Protocol::IsBuiltHolderRef(move.holder)) {
					continue;
				}
				const auto key = a_world.BuiltKeyOf(move.holder);
				if (!key || key->builder != 0) {
					continue;  // gone since, or a copy: its builder's game runs it
				}
				auto count = move.count;
				if (LootScope::Of(a_world.Holder(move.holder), a_world.Item(move.item), count < 0 ? LootScope::Direction::kTake : LootScope::Direction::kPut) != LootScope::Scope::kShared) {
					continue;
				}
				if (count > 0) {
					count = static_cast<std::int32_t>((std::min<std::int64_t>)(count, CountOf(move.holder, move.item, a_world)));
				}
				const Protocol::ContainerChange change{ move.holder, move.item, count, liveId };
				if (!Protocol::IsValid(change)) {
					continue;
				}
				Told(change);
				out.moves.push_back({ move.holder, move.item, count });
				++counts.machineSent;
				if (out.moves.size() == Protocol::MAX_MACHINE_MOVES) {
					send();
				}
			}
			send();
			return packets;
		}

		// ---- which session our world is in -------------------------------------------------------------

		// The server welcomed us into a_session.
		void OnWelcome(std::uint64_t a_session, std::uint32_t a_localId)
		{
			live = a_session;
			toldBare.clear();
			waitingContents.clear();  // (the world state to come says it all)
			ourPieces.clear();
			liveId = a_localId;
			if (receiver.OnWelcome(a_session, a_localId)) {
				pending.clear();  // a different session: none of its changes are in our world yet
				sessionPut.clear();
				friendTook.clear();
				book.NewSession();  // (what our copies show stays: it is still the old session's loot in them)
				builtFlights.clear();
				ourPieces.clear();
				ownEmptied.clear();
				scrappedTo.clear();
				corrections.clear();
			}
		}

		// What to put in Hello: everything our world lacks.
		Protocol::WorldRequest Hello(Clock::time_point a_now)
		{
			asked = 1;
			receiver.OnHello();
			return receiver.Request(a_now);
		}

		// A container change of ours goes to the server (Session::SendOut).
		void Sent(const Protocol::ContainerChange& a_change) { receiver.Sent(a_change); }

		// Everything we reported so far has gone to the server, what was kept while the link was down with it. A move at our
		// own piece that hasn't was let go on the way, and the session never has it: it comes off what we took the session to
		// have there (TakeContents, Told).
		void AllSent()
		{
			for (const auto& change : receiver.AllSent()) {
				if (const auto it = ourPieces.find(change.container); it != ourPieces.end() && it->second.contains(change.item)) {
					Told({ change.container, change.item, -change.count, change.builder });
				}
			}
		}

		// A save's record was read, before the game says the save has loaded (a_session 0: it has none).
		// a_book: what the save's world had of the containers others built (BuiltHolders::Book), as of a_next.
		void LoadRecord(std::uint64_t a_session, std::uint32_t a_next, std::vector<Pending> a_pending, BuiltHolders::Book a_book = {})
		{
			toldBare.clear();  // the world is the save's: a chest looted bare since may hold its things again
			sessionPut.clear();
			friendTook.clear();
			corrections.clear();  // made in the world before the load
			receiver.Load(a_session, a_next);
			pending = std::move(a_pending);
			book = std::move(a_book);
			ourPieces.clear();
			waitingContents.clear();
			builtFlights.clear();  // our moves on their way were made in the world before: the save's has none of them
			scrappedTo.clear();    // our scraps were too
			// In session order, whatever order the record holds them in: a container's changes go in in that order.
			std::ranges::stable_sort(pending, {}, &Pending::index);
			MarkShares();
		}

		// The waiting changes that are our player's share handed back, for the save beside them (ShareRecord), and those of a save
		// that is loaded: its two records come in any order, and with none it is an empty list.
		// Weapons and armor not among them: they have a record of their own (GearRecord.h).
		[[nodiscard]] std::vector<std::uint32_t> SharesWaiting() const
		{
			std::vector<std::uint32_t> out;
			for (const auto& entry : pending) {
				if (entry.ownShare && !Protocol::IsGearNumber(entry.change.item)) {
					out.push_back(entry.index);
				}
			}
			return out;
		}

		// The weapons and armor of the same save that wait, after LoadRecord: a_session is the one their changes are of.
		void AddWaiting(std::uint64_t a_session, const std::vector<Pending>& a_waiting)
		{
			if (a_waiting.empty() || a_session != receiver.Point().sessionId) {
				return;
			}
			pending.insert(pending.end(), a_waiting.begin(), a_waiting.end());
			std::ranges::stable_sort(pending, {}, &Pending::index);
		}

		void LoadShares(std::vector<std::uint32_t> a_waiting)
		{
			loadedShares = std::move(a_waiting);
			MarkShares();
		}

		// The save has loaded while we are in session a_session: a save from no session (made alone, or
		// another character's) or another one takes ours from its first change, so the saves made from it
		// on carry a record. Returns the request for what our world lacks, to send now.
		Protocol::WorldRequest AfterLoad(std::uint64_t a_session, std::uint32_t a_localId, Clock::time_point a_now)
		{
			toldBare.clear();
			sessionPut.clear();
			friendTook.clear();
			if (receiver.Adopt(a_session, a_localId)) {
				pending.clear();
				book.NewSession();
				ownEmptied.clear();
			}
			++asked;
			return receiver.Request(a_now, Protocol::WorldRequest::kLoad);
		}

		// A request Due made that was never sent (the game held it back): no world state will answer it.
		void Unasked()
		{
			if (asked > 0) {
				--asked;
			}
		}

		// The same, in the session we were last welcomed into (SessionSteps::OnGameLoaded, once the game has
		// left the session if the save isn't its world): nothing while we aren't in one.
		std::optional<Protocol::WorldRequest> AfterLoad(Clock::time_point a_now)
		{
			if (live == 0) {
				return std::nullopt;
			}
			return AfterLoad(live, liveId, a_now);
		}

		// The connection is gone. Our world's record stays: a reconnect carries on from it.
		void OnDisconnected() { live = 0; }

		// ---- other players' changes --------------------------------------------------------------------

		void Live(const Protocol::IndexedContainerChange& a_change, Clock::time_point a_now, World& a_world)
		{
			Emptied(a_change);  // (it may wait in the ledger behind a gap, and the changes before it go in first)
			receiver.Live(NotAnEcho(a_change, a_world), a_now, [&](const Protocol::IndexedContainerChange& a_ready) { ApplyInOrder(a_ready, a_world); }, OwnOf(a_world));
			TakeHeld(receiver.Numbers().Next(), a_world);
		}

		// One WorldState's container changes. Returns how many numbers the server's log lost (see
		// ContainerLedger::Ledger::OnChunk).
		std::uint32_t CatchUp(std::uint32_t a_firstIndex, const std::vector<Protocol::IndexedContainerChange>& a_changes, Clock::time_point a_now, World& a_world)
		{
			// The emptyings of our own built pieces first: the changes before one, in this chunk, are of the piece that went.
			for (const auto& change : a_changes) {
				Emptied(change);
			}
			std::vector<Protocol::IndexedContainerChange> changes;
			changes.reserve(a_changes.size());
			for (const auto& change : a_changes) {
				changes.push_back(NotAnEcho(change, a_world));
			}
			const auto lost = receiver.CatchUp(a_firstIndex, changes, a_now, [&](const Protocol::IndexedContainerChange& a_ready) { ApplyInOrder(a_ready, a_world); }, OwnOf(a_world));
			if (lost) {
				// Changes from the lost part of the server's log that still wait for their container go too:
				// the server gives their numbers to new changes. (A reply that rewinds has no changes, so
				// none of these came in it.) So do its emptyings of our pieces.
				std::erase_if(pending, [&](const Pending& a_pending) { return a_pending.index >= a_firstIndex && a_pending.index != Protocol::NO_CHANGE; });
				std::erase_if(ownEmptied, [&](const auto& a_entry) { return a_entry.second >= a_firstIndex; });
				waitingContents.clear();
				a_world.Rewound(a_firstIndex);
			}
			TakeHeld(receiver.Numbers().Next(), a_world);
			return lost;
		}

		// Tries the waiting changes again (every a_elapsed while in the world). Changes to one container
		// stay in order: the first that can't go in holds back the rest of its container's. Time an NPC
		// lives here counts for all its changes, so the wait for one that never dies ends for all of them
		// together.
		void Retry(World& a_world, Clock::duration a_elapsed)
		{
			DropStale();
			std::unordered_set<std::uint32_t> blocked, alive;
			Round([&](Pending& a_pending) {
				const auto container = a_pending.change.container;
				if (!a_pending.apart && blocked.contains(container)) {
					if (alive.contains(container)) {
						a_pending.alive = true;
						a_pending.aliveFor += a_elapsed;
					}
					return false;
				}
				switch (TryHeld(a_pending, a_world)) {
				case Applied::kDone:
					return true;
				case Applied::kNotYetDead:
					a_pending.alive = true;
					a_pending.aliveFor += a_elapsed;
					alive.insert(container);
					if (a_pending.aliveFor >= NOT_YET_DEAD_LIMIT) {
						++counts.keptApplied[static_cast<std::size_t>(LootScope::Scope::kNotYetDead)];
						++counts.pendingDropped;
						return true;  // it never died here: what waits behind it goes on
					}
					break;
				case Applied::kApart:
					a_pending.apart = true;
					KeepLeft(a_pending);
					return false;
				case Applied::kNotLoaded:
					KeepLeft(a_pending);
					if (a_pending.apart) {
						return false;
					}
					break;
				}
				blocked.insert(container);
				return false;
			});
		}

		// A request to send now when a gap has stayed open with nothing arriving (see Ledger::Due).
		// Tries again what waits for a_container alone (WorldSync tries a container as it loads, and the rest
		// a few at a time: see RetrySchedule), in order, until one can't go in. Time spent waiting for a living
		// NPC is counted by Retry(World&, elapsed), not here. Returns how many went in (or were left out for
		// good by the rule).
		std::size_t Retry(std::uint32_t a_container, World& a_world, bool a_menuOpen = false)
		{
			DropStale();
			std::size_t applied = 0;
			bool        blocked = false;
			bool        alive = false;
			Round([&](Pending& a_pending) {
				if (a_pending.change.container != a_container) {
					return false;
				}
				if (blocked && !a_pending.apart) {
					a_pending.alive = a_pending.alive || alive;
					return false;
				}
				switch (TryHeld(a_pending, a_world, a_menuOpen)) {
				case Applied::kDone:
					++applied;
					return true;
				case Applied::kNotYetDead:
					a_pending.alive = alive = true;
					break;
				case Applied::kApart:
					a_pending.apart = true;
					KeepLeft(a_pending);
					return false;
				case Applied::kNotLoaded:
					KeepLeft(a_pending);
					if (a_pending.apart) {
						return false;
					}
					break;
				}
				blocked = true;
				return false;
			});
			return applied;
		}

		// Our player opened a_container's menu: what waits for it is tried now, as when it loads. A chest of a place our game
		// held without its inventory makes its roll as it is opened, and the takes and the emptying waiting for that roll
		// would otherwise wait for the slow sweep (up to its interval) while the menu showed the whole roll. Each goes in
		// once: what goes in leaves the queue, so the sweep and a later open find nothing more. Returns how many went in.
		std::size_t Opened(std::uint32_t a_container, World& a_world)
		{
			// Our copy of a piece someone else built shows the book as its menu opens (changes that came while it wasn't here).
			if (Protocol::IsBuiltHolderRef(a_container)) {
				if (const auto key = a_world.BuiltKeyOf(a_container); key && key->builder != 0) {
					Show(*key, a_container, a_world);
				}
			}
			const auto applied = Retry(a_container, a_world, true);
			counts.openApplied += static_cast<std::uint32_t>(applied);
			return applied;
		}

		// Every container something waits for, once each.
		[[nodiscard]] std::vector<std::uint32_t> Containers() const
		{
			std::vector<std::uint32_t> containers;
			containers.reserve(pending.size());
			for (const auto& entry : pending) {
				containers.push_back(entry.change.container);
			}
			std::ranges::sort(containers);
			containers.erase(std::unique(containers.begin(), containers.end()), containers.end());
			return containers;
		}

		// Whether something waits for a living NPC (its wait runs out: see NOT_YET_DEAD_LIMIT).
		[[nodiscard]] bool WaitsForTheLiving() const { return std::ranges::any_of(pending, &Pending::alive); }

		// A gap asked for long enough is skipped instead, what waited behind it going into a_world (see
		// Ledger::Skip). Neither while we aren't in a session: nobody would answer, and the hello that
		// reconnects asks for everything our world lacks.
		std::optional<Protocol::WorldRequest> Due(Clock::time_point a_now, World& a_world)
		{
			if (live == 0 || !receiver.Due(a_now, [&](const Protocol::IndexedContainerChange& a_ready) { ApplyInOrder(a_ready, a_world); }, OwnOf(a_world))) {
				return std::nullopt;
			}
			++asked;
			return receiver.Request(a_now, Protocol::WorldRequest::kGap);
		}

		// ---- shared storage (StorageView) ------------------------------------------------------------

		// What our storage container holds of what the session shares, for the server's book (the host's game lists it, and
		// so claims it): its shared stacks, with the changes still waiting to go into it, as of the first numbered change our
		// world lacks (the server counts the friends' changes from there in). Nothing while our world still waits for an
		// answer from the server (a hello's, a load's, a gap's), nor for a container whose inventory the game hasn't made
		// (it would list as empty): listed once it has come. Nor for one whose weapons and armor can't all be said (World::Gear): a
		// kind left out reads as taken by the host, and what is missing can come off a friend's share.
		std::optional<Protocol::StorageListing> Listing(std::uint32_t a_container, World& a_world)
		{
			if (receiver.Numbers().Asking() || !a_world.Stocked(a_container)) {
				return std::nullopt;
			}
			const auto holder = a_world.Holder(a_container);
			const auto shared = [&](std::uint32_t a_item, bool a_questAlias, LootScope::Direction a_direction) {
				auto item = a_world.Item(a_item);
				item.questAlias = a_questAlias;
				return LootScope::Of(holder, item, a_direction) == LootScope::Scope::kShared;
			};
			std::map<std::uint32_t, std::int64_t> held;
			for (const auto& stack : a_world.Stacks(a_container)) {
				if (stack.count > 0 && shared(stack.item, stack.questAlias, LootScope::Direction::kTake)) {
					held[stack.item] += stack.count;
				}
			}
			const auto gear = a_world.Gear(a_container);
			if (!gear) {
				return std::nullopt;
			}
			for (const auto& [item, count] : *gear) {
				if (shared(item, false, LootScope::Direction::kTake)) {
					held[item] += count;
				}
			}
			for (const auto& entry : pending) {
				const auto& change = entry.change;
				if (change.container == a_container && change.item != Protocol::CONTAINER_EMPTIED &&
					(Protocol::IsGearNumber(change.item) || shared(change.item, false, change.count < 0 ? LootScope::Direction::kTake : LootScope::Direction::kPut))) {
					held[change.item] += change.count;
				}
			}
			Protocol::StorageListing listing{ a_container, receiver.Numbers().Next(), {}, a_world.UsedByUs(a_container) ? Protocol::StorageListing::kHostUsed : std::uint8_t{ 0 } };
			std::erase_if(held, [](const auto& a_entry) { return a_entry.second <= 0; });
			if (held.size() > Protocol::MAX_STORAGE_STACKS && std::ranges::any_of(held, [](const auto& a_entry) { return Protocol::IsGearNumber(a_entry.first); })) {
				// One left out reads as taken, and may be the friend's gun that is one of a kind: the container stays as it was last told.
				a_world.TooManyKinds(a_container);
				return std::nullopt;
			}
			for (const auto& [item, count] : held) {
				if (listing.stacks.size() < Protocol::MAX_STORAGE_STACKS) {
					listing.stacks.push_back({ item, static_cast<std::int32_t>((std::min<std::int64_t>)(count, Protocol::MAX_ITEM_COUNT)) });
				}
			}
			return listing;
		}

		// The host's game: what the session's counts say our containers lack of the pile's changes, or have too much
		// (StorageView::Client::OnTotals). It goes in as a change by nobody, after what waits there already.
		void Correct(const Protocol::ContainerChange& a_change, World& a_world) { ApplyInOrder({ Protocol::NO_CHANGE, 0, a_change }, a_world); }

		// The host's game: how far the numbered changes are in our world (Protocol::PileDone). A take that waits for its container
		// to load is told apart: what waits elsewhere holds nothing up.
		[[nodiscard]] Protocol::PileDone PileDone(World& a_world) const
		{
			Protocol::PileDone done{ receiver.Numbers().Next(), {} };
			for (const auto& entry : pending) {
				if (entry.change.count < 0 && entry.change.builder == 0 && entry.index < done.before &&
					(a_world.PileBack(entry.index) || a_world.Keeper(entry.change.container) == StorageView::Keeper::kUs)) {
					done.waiting.push_back(entry.index);
				}
			}
			std::ranges::sort(done.waiting);
			const auto same = std::ranges::unique(done.waiting);
			done.waiting.erase(same.begin(), same.end());
			return done;
		}

		// Our own changes as the ledger lets them through, in order: those at a friend's storage go to a_world (OwnStorage).
		// One at a built holder is numbered: its booking stays (BuiltRefused undoes no more), and so do those of the moves
		// before it, which the server answered by then (or never will: past its refusals' budget).
		ContainerLedger::Receiver::Own OwnOf(World& a_world)
		{
			return [this, &a_world](const Protocol::IndexedContainerChange& a_change, bool a_lacking) {
				TakeHeld(a_change.index, a_world);
				if (Protocol::IsBuiltHolder(a_change.change)) {
					if (const auto it = std::ranges::find(builtFlights, a_change.change, &BuiltFlight::change); it != builtFlights.end()) {
						builtFlights.erase(builtFlights.begin(), std::next(it));
					}
					return;
				}
				if (a_change.change.item != Protocol::CONTAINER_EMPTIED && a_world.Keeper(a_change.change.container) == StorageView::Keeper::kFriend &&
					a_change.index >= a_world.KeptSince(a_change.change.container)) {
					a_world.OwnStorage(a_change, a_lacking);
				}
			};
		}

		// ---- containers players built (BuiltHolders) -------------------------------------------------

		// Our copies of the pieces others built, each brought to the book where it shows other than it. A copy WorkshopSync
		// made again holds none of the book until shown it: after a rejoin or the host's game started again (the session's
		// changes at its piece are in our book already, and come no more), a save loaded and then a join, its cell loaded
		// again. One that wasn't here as a change came lacks that change. Both are shown at the piece's next change (ToCopy)
		// or as the copy's menu opens (Opened), but may see neither for as long as nobody touches the piece. Run every little
		// while in the world (WorldSync), and only in a session: out of one our copies keep what they show, to come out as
		// they go (CopyGoing). Returns how many copies were brought on.
		std::size_t ShowCopies(World& a_world)
		{
			if (live == 0 || liveId == 0) {
				return 0;
			}
			std::size_t brought = 0;
			for (const auto& key : book.Keys()) {
				if (const auto local = a_world.CopyOf(key); local != 0 && book.Behind(key, local)) {
					Show(key, local, a_world);
					++brought;
				}
			}
			counts.builtCaughtUp += static_cast<std::uint32_t>(brought);
			return brought;
		}

		struct Going
		{
			std::size_t taken = 0;     // stacks of the session's loot taken out of the copy
			bool        known = true;  // false: what in it is our player's can't be known (BuiltHolders::Book::Unsure): none is
		};

		// Our copy a_local of someone else's piece goes (WorkshopSync removes it, any way it does): what it shows of the book
		// comes out of it first, so that only our player's own things in it go to their pockets: the rest is in the piece, in
		// its builder's game (or the piece's scrap put it into their workbench). Kept by the copy and in the save's record, so
		// it is known after a load, out of a session and after the piece's emptying too. When it can't be known, nothing in
		// the copy is our player's (known false): a lost item of theirs is better than the session's loot had twice.
		Going CopyGoing(std::uint32_t a_local, World& a_world)
		{
			auto  share = book.Going(a_local);
			Going out{ 0, share.known };
			for (const auto& [item, count] : share.items) {
				const auto have = CountOf(a_local, item, a_world);
				if (const auto take = (std::min)(have, count); take > 0) {
					a_world.TakeOutNow({ a_local, item, -static_cast<std::int32_t>((std::min<std::int64_t>)(take, Protocol::MAX_ITEM_COUNT)) });
					++out.taken;
				}
			}
			counts.builtRescued += static_cast<std::uint32_t>(out.taken);
			counts.builtUnknown += out.known ? 0 : 1;
			return out;
		}

		// The save's record didn't read: what the save's copies hold of the session's loot can't be known.
		void BuiltUnsure() { book.MarkUnsure(); }

		// What the session has in a piece machines moved things in (Protocol::BuiltContents), whatever our book had. It counts
		// the changes numbered before its asOf: with one of those still on its way to us it waits for it (TakeHeld).
		void Contents(const Protocol::BuiltContents& a_contents, World& a_world)
		{
			if (live == 0 || liveId == 0) {
				return;
			}
			if (a_contents.asOf > receiver.Numbers().Next()) {
				if (waitingContents.size() < MAX_PENDING) {
					waitingContents.push_back(a_contents);
				}
				return;
			}
			TakeHeld(receiver.Numbers().Next(), a_world);
			TakeContents(a_contents, a_world);
		}

		// What the session has in pieces of our own that they don't hold: the save we loaded is from before a machine's put, or
		// takes of ours never reached the server (a lost connection, a server that ended before it saved). A friend could take
		// it from their copy and our piece would have nothing to give up for it, so the difference is told as moved out
		// (ReportMachines). Each piece the world state named (Contents) is judged once, when it is here and nothing waits for it.
		// a_first(ref): what our machines moved there and isn't told yet goes first.
		template <class First>
		std::vector<Move> Overtold(World& a_world, First a_first)
		{
			std::vector<Move> out;
			if (!TellsMachines() || receiver.AnyUnsent()) {
				return out;  // (a report on hold may turn out never to go: AllSent, at the end of the frame)
			}
			std::erase_if(ourPieces, [&](const auto& a_entry) {
				const auto& [ref, items] = a_entry;
				const auto key = a_world.BuiltKeyOf(ref);
				if (!key || key->builder != 0) {
					return false;  // not here (or gone: its emptying comes)
				}
				if (!Reachable(ref, a_world) || std::ranges::any_of(pending, [&](const Pending& a_pending) { return a_pending.change.container == ref; })) {
					return false;
				}
				a_first(ref);
				for (const auto& [item, count] : items) {
					if (const auto over = count - CountOf(ref, item, a_world); over > 0) {
						out.push_back({ ref, item, -static_cast<std::int32_t>((std::min<std::int64_t>)(over, Protocol::MAX_ITEM_COUNT)) });
						counts.machineShort += static_cast<std::uint32_t>(over);
					}
				}
				return true;
			});
			return out;
		}

		// A move of ours at a container a player built that the session never numbered: the server refused it (no such
		// piece kept, or past a budget, a share or the session's table: Protocol::StorageRefusal), or it couldn't be sent
		// (Session::SendOut: the session's numbering has no ID for its item). Our world made it already, and our book of a
		// copy's piece booked it (Report): both are undone, so neither the session's loot nor our player's own is had twice
		// or lost. At our own piece what was taken goes back in (what our player still has of it) and what was put in comes
		// back out; at a copy our book is as it was without it, the copy is shown that (now, or when it is next here), and our
		// player gives back the session's share of what they took or gets back what they put in. Nothing for a move not
		// made in the world we have now (a load since: that world never had it). True when it was undone.
		bool BuiltRefused(const Protocol::ContainerChange& a_change, World& a_world)
		{
			if (!Protocol::IsValid(a_change) || !Protocol::IsBuiltHolder(a_change) || a_change.item == Protocol::CONTAINER_EMPTIED) {
				return false;
			}
			std::optional<BuiltHolders::Book::Moved> booked;
			if (const auto it = std::ranges::find(builtFlights, a_change, &BuiltFlight::change); it != builtFlights.end()) {
				booked = it->moved;
				builtFlights.erase(it);
			}
			if (!receiver.Unreport(a_change)) {
				++counts.builtRefusedOld;
				return false;
			}
			++counts.builtRefused;
			switch (BuiltHolders::WhoseIs(a_change, liveId)) {
			case BuiltHolders::Whose::kOurs:
				Told({ a_change.container, a_change.item, -a_change.count, a_change.builder });
				UndoOwnBuilt(a_change, a_world);
				break;
			case BuiltHolders::Whose::kCopy: {
				const auto key = BuiltHolders::KeyOf(a_change);
				if (booked) {
					book.Apply(key, a_change.item, -booked->book);  // (nothing once the piece was emptied since: Forget)
					a_world.ChangePlayer(StorageView::PlayerChange{ a_change.item, booked->shown });
				}
				if (const auto local = a_world.CopyOf(key); local != 0) {
					Show(key, local, a_world);
				}
				break;
			}
			default:
				break;
			}
			return true;
		}

		// Our player's (or a friend's request's) scrap or store of a piece of ours put what it held into a_bench. A friend's move
		// at it that the session numbered before it heard of the scrap goes there too, as if it had come in time (AtBench).
		void Scrapped(std::uint32_t a_piece, std::uint32_t a_bench)
		{
			if (Protocol::IsBuiltHolderRef(a_piece) && a_bench != 0) {
				scrappedTo[a_piece] = { a_bench, EmptiedAt(a_piece) };
			}
		}

		[[nodiscard]] const BuiltHolders::Book& Built() const { return book; }

		// ---- what is known ---------------------------------------------------------------------------

		// For the save's record: which session, the first change our world lacks, and what waits.
		[[nodiscard]] Protocol::WorldRequest              Point() const { return receiver.Point(); }
		[[nodiscard]] const std::vector<Pending>&         Waiting() const { return pending; }
		[[nodiscard]] const ContainerLedger::Receiver&    Numbers() const { return receiver; }
		[[nodiscard]] const Counts&                       Stats() const { return counts; }
		[[nodiscard]] bool                                Ours(std::uint32_t a_playerId) const { return receiver.Ours(a_playerId); }
		// A move of ours the server refused without numbering it: forgotten. True when our world has it (it was made in this world).
		bool                                              Unreport(const Protocol::ContainerChange& a_change) { return receiver.Unreport(a_change); }
		// How many world states we asked for on this connection: the hello's, and each request since (a load's, a gap's).
		// The server counts the same, and says which one each world state answers (Protocol::StorageCaughtUp).
		[[nodiscard]] std::uint32_t                       Asked() const { return asked; }

		[[nodiscard]] std::uint32_t KeptSent(LootScope::Scope a_scope) const { return counts.keptSent[static_cast<std::size_t>(a_scope)]; }
		[[nodiscard]] std::uint32_t KeptApplied(LootScope::Scope a_scope) const { return counts.keptApplied[static_cast<std::size_t>(a_scope)]; }

	private:
		enum class Applied
		{
			kDone,        // in our world, or never will be
			kNotLoaded,   // try again when the container is here (what is `left` of it, if that isn't 0)
			kNotYetDead,  // a living NPC here: try again once it has died
			kApart,       // weapons or armor of which `left` can't go in (yet): they wait, and nothing waits for them
		};

		// Another player's change, judged by the same rule the sender's game used (a joiner's build from
		// before the rule, or a changed one, may report what isn't the session's).
		// Whether the holder still has a stack the session shares (taking it would be reported).
		bool HoldsShared(std::uint32_t a_holder, World& a_world)
		{
			const auto holder = a_world.Holder(a_holder);
			return std::ranges::any_of(a_world.Stacks(a_holder), [&](const Stack& a_stack) {
				auto item = a_world.Item(a_stack.item);
				item.questAlias = a_stack.questAlias;
				return a_stack.count > 0 && LootScope::Of(holder, item, LootScope::Direction::kTake) == LootScope::Scope::kShared;
			});
		}

		// Another player emptied a holder of what the session shares. Their takes went in before this, as many of each item
		// as they took; ours gives up the rest of each item a friend took from it (our roll had more of that than theirs: the
		// holder is bare of it in their game now), and nothing else. What no friend took from it is our copy's own and stays:
		// what our game's roll put there that theirs didn't, an item only a mod of ours adds, what our player put in where
		// the session didn't see it (alone, before a join). Taking every item thus leaves a friend's copy as taking all but one
		// does, but for those leftovers. Weapons, armor, keys, notes, quest items stay, as they would for a take of each, and
		// so does what the session put in and nobody has taken since (a friend's put the sender hadn't seen yet: the server
		// may order it first, and the sender's copy gets it after). A container that keeps things (a home's, a settlement's)
		// is left alone: our copy may hold our player's stash, which the friend never saw.
		Applied TryEmpty(const Protocol::ContainerChange& a_change, World& a_world)
		{
			if (!a_world.Stocked(a_change.container)) {
				return Applied::kNotLoaded;
			}
			const auto holder = a_world.Holder(a_change.container);
			// The holder as a whole, by an item that is always the session's when its holder is (junk).
			const auto scope = LootScope::Of(holder, { .kind = LootScope::Item::kMisc }, LootScope::Direction::kTake);
			if (scope == LootScope::Scope::kNotYetDead) {
				return Applied::kNotYetDead;
			}
			if (scope != LootScope::Scope::kShared || !LootScope::Rolled(holder)) {
				++counts.keptApplied[static_cast<std::size_t>(scope != LootScope::Scope::kShared ? scope : LootScope::Scope::kPerPlayer)];
				return Applied::kDone;
			}
			const auto put = sessionPut.find(a_change.container);
			const auto took = friendTook.find(a_change.container);
			for (const auto& stack : a_world.Stacks(a_change.container)) {
				auto item = a_world.Item(stack.item);
				item.questAlias = stack.questAlias;
				if (stack.count <= 0 || LootScope::Of(holder, item, LootScope::Direction::kTake) != LootScope::Scope::kShared) {
					continue;
				}
				std::int64_t kept = 0;
				if (put != sessionPut.end()) {
					const auto it = put->second.find(stack.item);
					kept = it != put->second.end() ? (std::min<std::int64_t>)(it->second, stack.count) : 0;
				}
				if (kept > 0) {
					counts.emptiedKept += static_cast<std::uint32_t>(kept);
				}
				if (stack.count <= kept) {
					continue;
				}
				if (took == friendTook.end() || !took->second.contains(stack.item)) {
					++counts.emptiedOwn;  // no friend took it from here: their copy never had it
					continue;
				}
				a_world.Apply({ a_change.container, stack.item, -static_cast<std::int32_t>(stack.count - kept) });
				++counts.emptiedStacks;
			}
			a_world.ItemWorked(a_change.container);
			// What friends take after this is told afresh (the holder's loot may respawn, and the next emptying is of that).
			if (took != friendTook.end()) {
				friendTook.erase(took);
			}
			++counts.emptiedApplied;
			return Applied::kDone;
		}

		// What the session put into a holder and hasn't taken out since, each item's count (another player's change put
		// in here, or our player's own reported): an emptying leaves it. a_before: how many of the item the holder had
		// before the change. A take is taken from the holder's own roll first: only what it took beyond that was a put of
		// the session's (a friend taking their copy's roll while another's put races the marker leaves the put kept).
		void Track(const Protocol::ContainerChange& a_change, std::int64_t a_before)
		{
			if (a_change.item == Protocol::CONTAINER_EMPTIED || a_change.count == 0) {
				return;
			}
			if (a_change.count > 0) {
				sessionPut[a_change.container][a_change.item] += a_change.count;
				return;
			}
			const auto holder = sessionPut.find(a_change.container);
			if (holder == sessionPut.end()) {
				return;
			}
			if (const auto it = holder->second.find(a_change.item); it != holder->second.end()) {
				const auto roll = (std::max)(std::int64_t{ 0 }, a_before - it->second);
				const auto fromPut = (std::max)(std::int64_t{ 0 }, -std::int64_t{ a_change.count } - roll);
				if ((it->second -= fromPut) <= 0) {
					holder->second.erase(it);
				}
			}
			if (holder->second.empty()) {
				sessionPut.erase(holder);
			}
		}

		// What the session put into a_holder of a_item and nobody took out since (Track).
		std::int64_t SessionPutOf(std::uint32_t a_holder, std::uint32_t a_item) const
		{
			const auto holder = sessionPut.find(a_holder);
			if (holder == sessionPut.end()) {
				return 0;
			}
			const auto it = holder->second.find(a_item);
			return it != holder->second.end() ? (std::max)(std::int64_t{ 0 }, it->second) : 0;
		}

		// A take (a_change, count below 0) made of what the session put there alone (a friend's at our stash: TryApply).
		void TakeFromPut(const Protocol::ContainerChange& a_change)
		{
			const auto holder = sessionPut.find(a_change.container);
			if (holder == sessionPut.end()) {
				return;
			}
			if (const auto it = holder->second.find(a_change.item); it != holder->second.end() && (it->second += a_change.count) <= 0) {
				holder->second.erase(it);
			}
			if (holder->second.empty()) {
				sessionPut.erase(holder);
			}
		}

		static std::int64_t CountOf(std::uint32_t a_holder, std::uint32_t a_item, World& a_world)
		{
			if (Protocol::IsGearNumber(a_item)) {
				return a_world.GearHere(a_holder, a_item).value_or(0);  // (for the log and our own moves: a friend's change asks itself, TryGear)
			}
			std::int64_t count = 0;
			for (const auto& stack : a_world.Stacks(a_holder)) {
				if (stack.item == a_item) {
					count += stack.count;
				}
			}
			return count;
		}

		// A holder told bare follows our player's moves (what ours holds should be what it held then, give or take
		// them). One that holds more than that, or gave more of something than that, had its loot respawned (a cell
		// reset) and is told again when it is taken bare.
		void Restocked(std::span<const Move> a_moves, World& a_world)
		{
			std::vector<std::uint32_t> touched;
			for (const auto& move : a_moves) {
				const auto told = toldBare.find(move.holder);
				if (told == toldBare.end() || move.others) {
					continue;
				}
				told->second[move.item] += move.count;
				if (std::ranges::find(touched, move.holder) == touched.end()) {
					touched.push_back(move.holder);
				}
			}
			for (const auto holder : touched) {
				const auto& told = toldBare.at(holder);
				const auto  more = std::ranges::any_of(told, [](const auto& a_item) { return a_item.second < 0; }) ||
				                   std::ranges::any_of(a_world.Stacks(holder), [&](const Stack& a_stack) {
					const auto it = told.find(a_stack.item);
					return a_stack.count > (it != told.end() ? it->second : 0);
				});
				if (more) {
					toldBare.erase(holder);
				}
			}
		}

		// Storage another game keeps (StorageView): a change goes into our copy only while our menu shows it, from the first
		// change its contents lack; never later (our copy holds our player's own things between views). True when the change
		// is left out.
		bool SkipStorage(std::uint32_t a_index, const Protocol::ContainerChange& a_change, World& a_world)
		{
			if (a_world.Keeper(a_change.container) != StorageView::Keeper::kFriend) {
				return false;
			}
			const auto from = a_world.ViewFrom(a_change.container);
			if (from && a_index >= *from && *from != StorageView::NOT_YET && a_change.item != Protocol::CONTAINER_EMPTIED && Reachable(a_change.container, a_world) &&
				!a_world.Aliased(a_change.container, a_change.item)) {
				return false;
			}
			++counts.storageSkipped;
			return true;
		}

		// The holder can be changed now: loaded, or a workbench shared storage keeps, which the engine changes wherever it is.
		// A friend's take at a host's linked workbench far from both players waited for the host to come near (it never
		// loads for a supply line), while the server's book had it taken: the host's game could use it once more, and the
		// host's own moves there went on from a pile the book no longer had (up to the first rig test of the supply lines).
		static bool Reachable(std::uint32_t a_holder, World& a_world) { return a_world.Loaded(a_holder) || a_world.FromAfar(a_holder); }

		// a_menuOpen: our player has the holder's menu open, which the engine draws from its inventory as it is: what a friend took
		// goes in now, ready for item work or not (waiting would show it, and let it be taken twice).
		Applied TryApply(std::uint32_t a_index, const Protocol::ContainerChange& a_change, World& a_world, bool a_menuOpen = false, bool a_built = false)
		{
			if (Protocol::IsBuiltHolder(a_change)) {
				return TryOwnBuilt(a_index, a_change, a_world, a_menuOpen);
			}
			if (SkipStorage(a_index, a_change, a_world)) {
				return Applied::kDone;
			}
			if (!Reachable(a_change.container, a_world)) {
				return Applied::kNotLoaded;
			}
			if (!a_menuOpen && !a_world.ReadyForItems(a_change.container)) {
				++counts.notReady;
				return Applied::kNotLoaded;
			}
			// Per-player loot: a friend's move or emptying at a holder each player has their own of is left out here, done
			// (its number counts as had, so nothing is asked for again). Not held: a later session without the rule doesn't
			// bring back what was left out meanwhile. Judged only once the holder is here and ready, as everything below (the
			// owner table that says who keeps it may still be on its way while we load), and by what every game knows alike
			// (PerPlayerHolder). With the rule off nothing is read for it.
			const bool ownShare = !a_built && a_change.count < 0 && a_index != Protocol::NO_CHANGE && (heldShare || a_world.OwnShare(a_index));
			const bool back = ownShare || (!a_built && (a_change.count < 0 || a_index == Protocol::NO_CHANGE) && a_world.PileBack(a_index));
			if (!back && PerPlayerHolder(a_world, a_change.container, a_built)) {
				++counts.keptApplied[static_cast<std::size_t>(LootScope::Scope::kPerPlayer)];
				return Applied::kDone;
			}
			if (ownShare && !a_world.PlayerHere()) {
				return Applied::kNotLoaded;  // out of the container only as it goes into their inventory
			}
			const auto keeper = back ? StorageView::Keeper::kUs : a_world.Keeper(a_change.container);
			if (a_change.item == Protocol::CONTAINER_EMPTIED) {
				if (keeper != StorageView::Keeper::kNone) {
					++counts.storageSkipped;  // one game's storage is never emptied by another's word
					return Applied::kDone;
				}
				return TryEmpty(a_change, a_world);
			}
			const auto direction = a_change.count < 0 ? LootScope::Direction::kTake : LootScope::Direction::kPut;
			if (!a_built && keeper == StorageView::Keeper::kUs && direction == LootScope::Direction::kTake && !a_world.Stocked(a_change.container)) {
				// Our storage's inventory isn't made yet: it would count as empty, and the take as short. It waits.
				return Applied::kNotLoaded;
			}
			if (!a_built && Protocol::IsGearNumber(a_change.item) && keeper != StorageView::Keeper::kFriend) {
				return TryGear(a_index, a_change, keeper, ownShare, a_world);
			}
			auto       item = a_world.Item(a_change.item);
			// Everyone takes their own quest item (and doesn't get a copy of one someone else put in).
			item.questAlias = direction == LootScope::Direction::kTake && LootScope::IsInventory(item.kind) && a_world.QuestAlias(a_change.container, a_change.item);
			const auto holder = a_world.Holder(a_change.container);
			const auto scope = LootScope::Of(holder, item, direction);
			if (scope == LootScope::Scope::kNotYetDead) {
				return Applied::kNotYetDead;
			}
			if (scope != LootScope::Scope::kShared) {
				++counts.keptApplied[static_cast<std::size_t>(scope)];
				// A friend's take from our storage that our game doesn't share (another build's rule, or another mod's form):
				// the server counted it taken, our container keeps it, so the taker gives it back.
				if (keeper == StorageView::Keeper::kUs && direction == LootScope::Direction::kTake && a_index != Protocol::NO_CHANGE) {
					a_world.Short(a_index, a_change, -a_change.count);
				}
				return Applied::kDone;
			}
			if (!a_built && keeper == StorageView::Keeper::kNone && !a_world.Stocked(a_change.container)) {
				// Our game holds the holder in a cell but hasn't made its inventory yet (a chest of a place we have not loaded,
				// kept in memory, or one whose place is still loading): removeitem would find nothing to take now, and the roll
				// the game makes as the place loads would still hold what the friend took. It waits for that, as the emptying
				// after it does (TryEmpty), and goes in, in order, once the inventory is there. So does a put: additem would make
				// the inventory ahead of the roll, and the takes and the emptying behind it would then go into that, not the roll.
				return Applied::kNotLoaded;
			}
			const bool viewedGear = keeper == StorageView::Keeper::kFriend && Protocol::IsGearNumber(a_change.item);
			const auto before = viewedGear ? a_world.GearShown(a_change.container, a_change.item) : CountOf(a_change.container, a_change.item, a_world);
			// Our player moved the same item there in the same moment (our moves not yet back numbered: the session numbers them
			// after this change): it goes in as the session orders it (ContainerLedger::FriendBeforeOurs), so the copies agree
			// and nobody keeps what the other has too. Two players who take the last one at once: the first numbered has it.
			auto         change = a_change;
			std::int64_t correction = 0;
			// A friend's take from what is our player's storage here (a home's or a settlement's container, LootScope::IsStorage)
			// that no game keeps for the session takes no more than the session put there and nobody took since (World::PutThere): the
			// rest is our player's own stash, which no other game's copy holds, so a take of it is their copy's own things (their
			// stash, if the container is theirs too) or a modified game's. Ours stays.
			const bool stash = !a_built && keeper == StorageView::Keeper::kNone && direction == LootScope::Direction::kTake && holder.storage;
			if (stash) {
				const auto put = a_world.PutThere(a_change.container, a_change.item).value_or(SessionPutOf(a_change.container, a_change.item));
				if (const auto want = -static_cast<std::int64_t>(a_change.count); want > put) {
					counts.stashKept += static_cast<std::uint32_t>((std::min)(want - put, std::int64_t{ 1 } << 30));
					change.count = static_cast<std::int32_t>(-put);
				}
			}
			if (keeper == StorageView::Keeper::kNone) {
				if (const auto ahead = receiver.Ahead(a_change.container, a_change.item); !ahead.empty()) {
					const auto order = ContainerLedger::FriendBeforeOurs(before, change.count, ahead);
					const auto lo = (std::min)(std::int64_t{ 0 }, static_cast<std::int64_t>(change.count));
					const auto hi = (std::max)(std::int64_t{ 0 }, static_cast<std::int64_t>(change.count));
					change.count = static_cast<std::int32_t>(std::clamp(order.copy - before, lo, hi));
					std::int64_t was = 0, now = 0;
					for (std::size_t k = 0; k < ahead.size(); ++k) {
						if (ahead[k].player) {
							was += ahead[k].back;
							now += order.backs[k];
						} else if (order.backs[k] > ahead[k].back) {
							// A take of ours that put a reordered take right, short now too: a friend took the item it was for. Or our
							// companion's, who keeps what they have.
							counts.tookFromPutShort += static_cast<std::uint32_t>(order.backs[k] - ahead[k].back);
						}
					}
					receiver.SetBacks(a_change.container, a_change.item, order.backs);
					++counts.reordered;
					if (now != was) {
						const auto moved = a_world.ChangePlayer(StorageView::PlayerChange{ a_change.item, was - now });
						if (now > was) {
							++counts.tookFirst;
						}
						counts.tookFirstItems = static_cast<std::uint32_t>((std::max)(std::int64_t{ 0 }, static_cast<std::int64_t>(counts.tookFirstItems) - moved));
						a_world.Reordered(a_change, was - now, moved);
						// What our player no longer had of it: put back in this container since (a put of ours ahead), it is
						// taken out of it again, here and, reported as a take of ours (nothing of it to our player), in every
						// game. (Used or put elsewhere meanwhile, it can't be had back.)
						if (const auto missing = (now - was) + moved; now > was && missing > 0) {
							std::int64_t puts = 0;
							for (const auto& move : ahead) {
								puts += move.player ? (std::max)(std::int32_t{ 0 }, move.count) : 0;
							}
							correction = (std::min)({ missing, puts, order.copy });
						}
					}
				}
			}
			if (keeper == StorageView::Keeper::kUs && direction == LootScope::Direction::kTake && before < -static_cast<std::int64_t>(a_change.count)) {
				// Our storage is the true copy: a friend took more than it holds (our world was reloaded since we listed it).
				// What it had goes; the rest the taker gives back.
				const auto missing = static_cast<std::int32_t>(-static_cast<std::int64_t>(a_change.count) - before);
				if (a_index != Protocol::NO_CHANGE) {
					a_world.Short(a_index, a_change, missing);
				} else {
					counts.pileShort += static_cast<std::uint32_t>(missing);  // (nobody's take: the listing after it says what there is)
				}
			}
			std::int64_t waits = 0;
			if (ownShare) {
				// To the player first: what doesn't get there stays in the container, and waits.
				const auto held = (std::min)(before, -static_cast<std::int64_t>(change.count));
				const auto got = held > 0 ? std::clamp(a_world.ChangePlayer(StorageView::PlayerChange{ change.item, held }), std::int64_t{ 0 }, held) : 0;
				change.count = -static_cast<std::int32_t>(got);
				waits = held - got;
			}
			if (keeper == StorageView::Keeper::kNone) {
				if (stash) {
					TakeFromPut(change);  // all of it from what the session put (above)
				} else {
					Track(change, before);
				}
				// Their copy held it: an emptying after takes ours too. Only for a holder an emptying acts on (Rolled: an
				// emptying of storage is left out, and would never clear the record).
				if (direction == LootScope::Direction::kTake && LootScope::Rolled(holder)) {
					friendTook[a_change.container].insert(a_change.item);
				}
			}
			if (!a_built && holder.kind == LootScope::Holder::kContainer && (keeper == StorageView::Keeper::kNone || (keeper == StorageView::Keeper::kUs && change.count < 0))) {
				a_world.CopyMoved(change, replaysOurs);
			}
			if (!a_world.Loaded(a_change.container)) {
				++counts.fromAfar;
			}
			if (change.count != 0) {
				if (viewedGear) {
					a_world.ShowGear(change);
				} else {
					a_world.Apply(change);
				}
				a_world.ItemWorked(a_change.container);
			}
			if (keeper == StorageView::Keeper::kFriend && before < -static_cast<std::int64_t>(change.count)) {
				// Our own take, not answered yet, emptied the copy first: what comes next would go in on top of a count too high.
				a_world.CopyShort(a_change.container);
			}
			if (correction > 0) {
				// Ours from here: the receiver has it ahead now (a friend's change of the item later in this batch is put before
				// it too), and Report sends it ahead of any move our player makes after this.
				const Protocol::ContainerChange fix{ a_change.container, a_change.item, -static_cast<std::int32_t>(correction) };
				const auto                      had = CountOf(fix.container, fix.item, a_world);
				a_world.Apply(fix);
				receiver.Reported(fix, false);
				Track(fix, had);
				if (!a_built && holder.kind == LootScope::Holder::kContainer) {
					a_world.CopyMoved(fix, true);
				}
				corrections.push_back(fix);
				counts.tookFromPut += static_cast<std::uint32_t>(correction);
			}
			left = -static_cast<std::int32_t>(waits);
			return waits == 0 ? Applied::kDone : Applied::kNotLoaded;
		}

		// Weapons or armor at a container of ours, the host's: the server's book has it so, and a gun is one of a kind to whoever put
		// it in. So one that can't go in is never left out: it waits, and is told with what the container holds (Listing), and a take
		// of that kind has it. A take takes none but that kind.
		Applied TryGear(std::uint32_t a_index, const Protocol::ContainerChange& a_change, StorageView::Keeper a_keeper, bool a_ownShare, World& a_world)
		{
			const bool put = a_change.count > 0;
			if (a_keeper != StorageView::Keeper::kUs) {
				if (!a_world.KeepsPile()) {
					++counts.storageSkipped;  // the host's, and none of ours to have
					return Applied::kDone;
				}
				left = put ? a_change.count : 0;
				return put ? Applied::kApart : Applied::kNotLoaded;  // (which containers we keep isn't known yet)
			}
			const auto want = (std::abs)(static_cast<std::int64_t>(a_change.count));
			const bool shared = LootScope::Of(a_world.Holder(a_change.container), a_world.Item(a_change.item), put ? LootScope::Direction::kPut : LootScope::Direction::kTake) ==
			                    LootScope::Scope::kShared;
			if (put) {
				const auto made = shared && a_world.CanMake(a_change.item) ? std::clamp(a_world.PutGear(a_change), std::int64_t{ 0 }, want) : 0;
				if (made > 0) {
					Worked(a_change.container, a_world);
				}
				left = static_cast<std::int32_t>(want - made);
				return left == 0 ? Applied::kDone : Applied::kApart;
			}
			const auto here = shared ? a_world.GearHere(a_change.container, a_change.item) : std::optional{ std::int64_t{ 0 } };
			if (!here) {
				return Applied::kNotLoaded;  // not none: the taker would be told to give it back, and it would be in the book no more
			}
			const auto   held = std::clamp(*here, std::int64_t{ 0 }, want);
			std::int64_t took = 0;
			if (held > 0) {
				took = std::clamp(a_world.TakeGear({ a_change.container, a_change.item, -static_cast<std::int32_t>(held) }, a_ownShare), std::int64_t{ 0 }, held);
			}
			if (took > 0) {
				a_world.CopyMoved({ a_change.container, a_change.item, -static_cast<std::int32_t>(took) }, replaysOurs);
				Worked(a_change.container, a_world);
			}
			auto missing = static_cast<std::int32_t>(want - held);
			for (auto& entry : pending) {
				if (missing > 0 && !a_ownShare && entry.apart && !entry.done && entry.change.container == a_change.container && entry.change.item == a_change.item) {
					const auto some = (std::min)(missing, entry.change.count);  // one that never went in here
					entry.change.count -= some;
					entry.done = entry.change.count == 0;
					missing -= some;
				}
			}
			if (missing > 0) {
				if (a_index != Protocol::NO_CHANGE) {
					a_world.Short(a_index, a_change, missing);
				} else {
					counts.pileShort += static_cast<std::uint32_t>(missing);
				}
			}
			left = -static_cast<std::int32_t>(held - took);  // it is there, and didn't come out: it waits
			return held == took ? Applied::kDone : Applied::kNotLoaded;
		}

		void Worked(std::uint32_t a_container, World& a_world)
		{
			if (!a_world.Loaded(a_container)) {
				++counts.fromAfar;
			}
			a_world.ItemWorked(a_container);
		}

		// Everything that waits, in order: a_try says whether it is done with. What is done goes at the end, as a take may end a put
		// that waits too (TryGear).
		template <class Try>
		void Round(Try&& a_try)
		{
			for (std::size_t i = 0; i < pending.size(); ++i) {
				if (!pending[i].done) {
					pending[i].done = a_try(pending[i]);
				}
			}
			DropDone();
		}

		void DropDone()
		{
			std::erase_if(pending, [](const Pending& a_pending) { return a_pending.done; });
		}

		// What is left of one that waits on, when a part of it is done.
		void KeepLeft(Pending& a_pending) const
		{
			if (left != 0) {
				a_pending.change.count = left;
			}
		}

		// Another player's change at a container our player built: put into the piece itself, as at a plugin's container
		// (waiting while its cell isn't loaded), once it is still a container of ours we built (none: it was scrapped since,
		// and its ID may name something else now). A built container has no roll of loot to wait for (Stocked). Nothing
		// numbered before the piece's emptying (Emptied): its ID may be a new piece's of ours by now, which holds none of it.
		Applied TryOwnBuilt(std::uint32_t a_index, const Protocol::ContainerChange& a_change, World& a_world, bool a_menuOpen)
		{
			if (BuiltHolders::WhoseIs(a_change, liveId) != BuiltHolders::Whose::kOurs) {
				return liveId == 0 ? Applied::kNotLoaded : Applied::kDone;  // (a copy's never waits: ToCopy)
			}
			// The server's word that the piece left the session's building (scrapped, or lost): ours went with our own scrap,
			// or our world lacks it. Taken before anything is asked of the piece: the changes waiting behind it at its ID go.
			if (a_change.item == Protocol::CONTAINER_EMPTIED) {
				Emptied({ a_index, 0, a_change });
				return Applied::kDone;
			}
			const auto key = a_world.BuiltKeyOf(a_change.container);
			const bool stale = Stale(a_index, a_change);
			if (const auto bench = ScrapBenchOf(a_change.container, stale, key && key->builder == 0); bench != 0) {
				return AtBench(bench, a_change, a_world);
			}
			if (stale) {
				++counts.builtStale;
				return Applied::kDone;
			}
			if (!Reachable(a_change.container, a_world)) {
				return Applied::kNotLoaded;
			}
			if (!key || key->builder != 0) {
				++counts.builtGone;
				return Applied::kDone;
			}
			auto plain = a_change;
			plain.builder = 0;
			const auto applied = TryApply(a_index, plain, a_world, a_menuOpen, true);
			counts.builtOurs += applied == Applied::kDone ? 1 : 0;
			return applied;
		}

		// The workbench a friend's change at a piece of ours is made at instead, our scrap having put there what the piece held;
		// 0: none. a_stale: the change is numbered before the piece's emptying. a_stands: a piece of ours stands under its ID now.
		// Before the emptying is heard, a change at a piece that is gone is the scrapped one's. After it, a change that isn't
		// stale is a new piece's, never the old one's. Nothing is known of a scrap from before a load: the world is another.
		[[nodiscard]] std::uint32_t ScrapBenchOf(std::uint32_t a_piece, bool a_stale, bool a_stands) const
		{
			const auto it = scrappedTo.find(a_piece);
			if (it == scrappedTo.end()) {
				return 0;
			}
			return a_stale || (!a_stands && it->second.emptied == EmptiedAt(a_piece)) ? it->second.bench : 0;
		}

		// A friend's change that came after our scrap of the piece: their game made it already, and the session numbered it, so
		// nobody gives it back. A put goes where the scrap put the rest, or it would be lost; a take comes out of there, or what
		// they took would be had twice. It waits while the workbench can't be changed.
		Applied AtBench(std::uint32_t a_bench, const Protocol::ContainerChange& a_change, World& a_world)
		{
			if (!Reachable(a_bench, a_world)) {
				return Applied::kNotLoaded;
			}
			const auto direction = a_change.count < 0 ? LootScope::Direction::kTake : LootScope::Direction::kPut;
			// Judged as at the piece, a container: a workbench is no holder of loot to the rule.
			if (const auto scope = LootScope::Of({ .kind = LootScope::Holder::kContainer }, a_world.Item(a_change.item), direction); scope != LootScope::Scope::kShared) {
				++counts.keptApplied[static_cast<std::size_t>(scope)];
				return Applied::kDone;
			}
			const auto count = a_change.count < 0 ? -(std::min)(CountOf(a_bench, a_change.item, a_world), -std::int64_t{ a_change.count }) : std::int64_t{ a_change.count };
			if (count != 0) {
				a_world.AtScrapBench({ a_bench, a_change.item, static_cast<std::int32_t>(count) });
				++counts.builtLate;
			}
			return Applied::kDone;
		}

		// Our copy of a_key's piece (a_local) brought to show the book.
		void Show(const BuiltHolders::Key& a_key, std::uint32_t a_local, World& a_world)
		{
			bool moved = false;
			for (const auto& [item, delta] : book.Show(a_key, a_local, SharedIn(a_world, a_local))) {
				const auto count = static_cast<std::int32_t>(std::clamp<std::int64_t>(delta, -Protocol::MAX_ITEM_COUNT, Protocol::MAX_ITEM_COUNT));
				// What the copy gives up comes out there and then (TakeOutNow): the book takes it as gone from the copy at once,
				// and the copy may go right after (the host's scrap: its piece emptied, then our copy deleted, what is left in it
				// to our pockets). Out by the console, it was still in the copy then, and came to us as ours. What it gets comes
				// in there and then too (Apply), ahead of a take behind it: a take of what had not come in yet took nothing.
				if (count < 0) {
					a_world.TakeOutNow({ a_local, item, count });
				} else {
					a_world.Apply({ a_local, item, count });
				}
				++counts.builtShown;
				moved = true;
			}
			if (moved) {
				a_world.ItemWorked(a_local);
			}
		}

		// Another player's change at a container someone else built (or at one of another world of ours): it goes into our
		// book of the piece, never waiting, and into our copy if one is here. True when it was such a change.
		bool ToCopy(const Protocol::ContainerChange& a_change, World& a_world)
		{
			switch (BuiltHolders::WhoseIs(a_change, liveId)) {
			case BuiltHolders::Whose::kElsewhere:
				++counts.builtElsewhere;
				return true;
			case BuiltHolders::Whose::kCopy:
				break;
			default:
				return false;
			}
			const auto key = BuiltHolders::KeyOf(a_change);
			const auto local = a_world.CopyOf(key);
			if (local != 0) {
				Show(key, local, a_world);  // first what it lacks from before (it came while the copy wasn't here)
			}
			if (a_change.item == Protocol::CONTAINER_EMPTIED) {
				book.Forget(key);
				// Our moves at it still on their way were booked into what is forgotten now: a refusal of one undoes no booking.
				for (auto& flight : builtFlights) {
					if (BuiltHolders::KeyOf(flight.change) == key) {
						flight.moved.book = 0;
					}
				}
			} else {
				book.Apply(key, a_change.item, a_change.count);
			}
			if (local != 0) {
				Show(key, local, a_world);
			}
			++counts.builtApplied;
			return true;
		}

		// Our player's share handed back (World::OwnShare) carries their ID: as one by nobody it is put into our world like any other
		// share, also when a move of theirs just like it is still on its way.
		static Protocol::IndexedContainerChange NotAnEcho(Protocol::IndexedContainerChange a_change, World& a_world)
		{
			if (a_change.playerId != 0 && a_world.OwnShare(a_change.index)) {
				a_change.playerId = 0;
			}
			return a_change;
		}

		// What we were told of our own piece (Contents), a change at it since.
		void Told(const Protocol::ContainerChange& a_change)
		{
			if (const auto it = ourPieces.find(a_change.container); it != ourPieces.end() && a_change.item != Protocol::CONTAINER_EMPTIED) {
				auto& count = it->second[a_change.item];
				count = (std::max)(std::int64_t{ 0 }, count + a_change.count);
			}
		}

		// The contents that waited for the changes before a_next, which are all in now.
		void TakeHeld(std::uint32_t a_next, World& a_world)
		{
			while (!waitingContents.empty() && waitingContents.front().asOf <= a_next) {
				const auto contents = std::move(waitingContents.front());
				waitingContents.pop_front();
				TakeContents(contents, a_world);
			}
		}

		void TakeContents(const Protocol::BuiltContents& a_contents, World& a_world)
		{
			const Protocol::ContainerChange piece{ a_contents.refId, 0, 0, a_contents.builder };
			const auto                      whose = BuiltHolders::WhoseIs(piece, liveId);
			if (whose == BuiltHolders::Whose::kOurs) {
				// Our piece is what it is. Kept to be held against it (Overtold), with our moves there the server
				// hadn't read by then.
				if (a_contents.whole) {
					ourPieces[a_contents.refId].clear();
				}
				const auto it = ourPieces.find(a_contents.refId);
				if (it == ourPieces.end()) {
					return;
				}
				const auto moves = receiver.UnheardAt(a_contents.refId, a_contents.heard);
				for (const auto& stack : a_contents.items) {
					it->second[stack.item] = stack.count;
					for (const auto& move : moves) {
						if (move.item == stack.item) {
							Told(move);
						}
					}
				}
				return;
			}
			if (whose != BuiltHolders::Whose::kCopy) {
				return;
			}
			const auto key = BuiltHolders::KeyOf(piece);
			if (a_contents.whole) {
				book.Forget(key);
			}
			for (const auto& stack : a_contents.items) {
				book.Set(key, stack.item, stack.count);
			}
			// Our moves there still on their way are after it: our copy has them, so the book does, and undoing one that is
			// refused undoes what it does now.
			for (auto& flight : builtFlights) {
				if (BuiltHolders::KeyOf(flight.change) == key &&
					(a_contents.whole || std::ranges::contains(a_contents.items, flight.change.item, &Protocol::StorageStack::item))) {
					flight.moved.book = book.Apply(key, flight.change.item, flight.change.count);
				}
			}
			if (const auto local = a_world.CopyOf(key); local != 0) {
				Show(key, local, a_world);
			}
			++counts.builtContents;
		}

		void ApplyInOrder(const Protocol::IndexedContainerChange& a_change, World& a_world)
		{
			const bool numbered = a_change.index != Protocol::NO_CHANGE;
			if (numbered) {
				TakeHeld(a_change.index, a_world);
			}
			const auto& change = a_change.change;
			if ((numbered && a_change.playerId == 0 && a_world.PileChange(a_change)) || change.count == 0) {
				return;
			}
			if (Protocol::IsBuiltHolder(change) && BuiltHolders::WhoseIs(change, liveId) == BuiltHolders::Whose::kOurs) {
				Told(change);
			}
			if (ToCopy(change, a_world)) {
				return;
			}
			// A piece of ours left the session's building: what waits for its ID from before goes (Emptied), and that is all.
			if (Protocol::IsBuiltHolder(change) && change.item == Protocol::CONTAINER_EMPTIED && BuiltHolders::WhoseIs(change, liveId) == BuiltHolders::Whose::kOurs) {
				Emptied(a_change);
				DropStale();
				return;
			}
			if (SkipStorage(a_change.index, change, a_world)) {
				return;  // never held: it goes into our copy only while we view it
			}
			const bool  ownShare = numbered && a_world.OwnShare(a_change.index);
			const auto  first = std::ranges::find_if(pending, [&](const Pending& a_pending) { return a_pending.change.container == change.container && !a_pending.apart; });
			if (first != pending.end()) {
				Hold({ .index = a_change.index, .change = change, .alive = first->alive, .ownShare = ownShare });  // waits for the same NPC
				TellWaits(a_change.index, change, a_world);
				return;
			}
			// (One of our own our world lacks. That is forgotten of one that has to wait: it counts as another's then, and at most stays
			// out of the pile.)
			replaysOurs = numbered && liveId != 0 && a_change.playerId == liveId;
			const auto applied = TryTold(a_change.index, change, a_world);
			replaysOurs = false;
			DropDone();
			switch (applied) {
			case Applied::kDone:
				return;
			case Applied::kApart:
				++counts.gearApart;
				Hold({ .index = a_change.index, .change = { change.container, change.item, left }, .apart = true });
				TellWaits(a_change.index, change, a_world);
				return;
			case Applied::kNotLoaded:
				Hold({ .index = a_change.index, .change = { change.container, change.item, left != 0 ? left : change.count, change.builder }, .ownShare = ownShare });
				TellWaits(a_change.index, change, a_world);
				return;
			case Applied::kNotYetDead:
				Hold({ .index = a_change.index, .change = change, .alive = true, .ownShare = ownShare });
				TellWaits(a_change.index, change, a_world);
				return;
			}
		}

		// One that waited: whose share it is may be known from our save alone.
		Applied TryHeld(const Pending& a_pending, World& a_world, bool a_menuOpen = false)
		{
			heldShare = a_pending.ownShare;
			const auto applied = TryTold(a_pending.index, a_pending.change, a_world, a_menuOpen);
			heldShare = false;
			return applied;
		}

		void MarkShares()
		{
			for (auto& entry : pending) {
				entry.ownShare = entry.ownShare || (entry.index != Protocol::NO_CHANGE && std::ranges::find(loadedShares, entry.index) != loadedShares.end());
			}
		}

		// TryApply, and for a correction (Correct: the only change without a number) our world is told what became of it. The
		// stash's count has it as done from the moment it is asked for (PileStash::In), so one that doesn't go in is never asked
		// for again: the log has to say so.
		Applied TryTold(std::uint32_t a_index, const Protocol::ContainerChange& a_change, World& a_world, bool a_menuOpen = false)
		{
			left = 0;
			if (a_index != Protocol::NO_CHANGE) {
				return TryApply(a_index, a_change, a_world, a_menuOpen);
			}
			LootSync::Corrected told{ .change = a_change, .before = CountOf(a_change.container, a_change.item, a_world), .stocked = a_world.Stocked(a_change.container) };
			const auto          kept = counts.keptApplied;
			const auto          applied = TryApply(a_index, a_change, a_world, a_menuOpen);
			if (applied != Applied::kDone) {
				return applied;  // (it waits: told once, as it is held)
			}
			told.after = CountOf(a_change.container, a_change.item, a_world);
			for (std::size_t scope = 0; scope < kept.size(); ++scope) {
				if (counts.keptApplied[scope] != kept[scope]) {
					told.what = LootSync::Corrected::What::kLeftOut;
					told.scope = static_cast<LootScope::Scope>(scope);
				}
			}
			a_world.Corrected(told);
			return applied;
		}

		void TellWaits(std::uint32_t a_index, const Protocol::ContainerChange& a_change, World& a_world)
		{
			if (a_index == Protocol::NO_CHANGE) {
				const auto held = CountOf(a_change.container, a_change.item, a_world);
				a_world.Corrected({ .what = LootSync::Corrected::What::kWaits,
					.change = a_change,
					.before = held,
					.after = held,
					.reachable = Reachable(a_change.container, a_world),
					.stocked = a_world.Stocked(a_change.container) });
			}
		}

		void Hold(const Pending& a_change)
		{
			if (pending.size() >= MAX_PENDING) {
				++counts.pendingDropped;
				++counts.pendingFull;
				// What waits for a living NPC is the likeliest never to go in (one a joiner's game reported
				// anyway, maybe many): it makes room before an ordinary change for a container not loaded is lost.
				const auto alive = std::ranges::find_if(pending, &Pending::alive);
				if (alive == pending.end()) {
					return;
				}
				++counts.keptApplied[static_cast<std::size_t>(LootScope::Scope::kNotYetDead)];
				pending.erase(alive);
			}
			pending.push_back(a_change);
		}

		// ---- our own built pieces' emptyings, our refused moves at built pieces -------------------------------------

		// The server numbered the emptying of a piece of ours (it left the session's building: our scrap, or our world lacking
		// it, as after a crash or an older save loaded). Every change at its ID numbered before it is the old piece's: our game
		// may have given the ID to a new piece since, which holds none of it. Noted as the emptying arrives (Live, CatchUp:
		// before the changes ahead of it in the ledger or the chunk go in), whatever waits.
		void Emptied(const Protocol::IndexedContainerChange& a_change)
		{
			const auto& change = a_change.change;
			if (!Protocol::IsBuiltHolder(change) || change.item != Protocol::CONTAINER_EMPTIED || BuiltHolders::WhoseIs(change, liveId) != BuiltHolders::Whose::kOurs) {
				return;
			}
			ourPieces.erase(change.container);
			auto& at = ownEmptied.try_emplace(change.container, a_change.index).first->second;
			at = (std::max)(at, a_change.index);
		}

		// A change at a piece of ours numbered before (or as) its latest emptying (Emptied).
		[[nodiscard]] bool Stale(std::uint32_t a_index, const Protocol::ContainerChange& a_change) const
		{
			const auto it = ownEmptied.find(a_change.container);
			return it != ownEmptied.end() && a_index <= it->second;
		}

		// The number of the latest emptying of a piece of ours heard; none: Protocol::NO_CHANGE.
		[[nodiscard]] std::uint32_t EmptiedAt(std::uint32_t a_piece) const
		{
			const auto it = ownEmptied.find(a_piece);
			return it != ownEmptied.end() ? it->second : Protocol::NO_CHANGE;
		}

		// What waits at a piece of ours from before its emptying goes, the emptying too (a save's record, or one held while our
		// player id wasn't known yet, may hold them).
		void DropStale()
		{
			const auto ours = [&](const Pending& a_pending) {
				return Protocol::IsBuiltHolder(a_pending.change) && BuiltHolders::WhoseIs(a_pending.change, liveId) == BuiltHolders::Whose::kOurs;
			};
			for (const auto& waiting : pending) {
				if (ours(waiting)) {
					Emptied({ waiting.index, 0, waiting.change });
				}
			}
			if (ownEmptied.empty()) {
				return;
			}
			counts.builtStale += static_cast<std::uint32_t>(std::erase_if(pending, [&](const Pending& a_pending) {
				return ours(a_pending) && Stale(a_pending.index, a_pending.change) &&
				       (a_pending.change.item == Protocol::CONTAINER_EMPTIED || !scrappedTo.contains(a_pending.change.container));  // (AtBench has those)
			}));
		}

		// Our move a_change at our own piece the session never numbered (BuiltRefused): what it took goes back in (what our
		// player still has of it), what it put in comes back out to them, while it is still that piece of ours. Its scrap
		// since put what it held into our workbench, and that stays ours. Our piece not here (its cell went in the moment):
		// our player's side now, the piece's when it is here again (held as a change of ours at it, in order after what waits).
		void UndoOwnBuilt(const Protocol::ContainerChange& a_change, World& a_world)
		{
			const auto key = a_world.BuiltKeyOf(a_change.container);
			if (!key || key->builder != 0) {
				return;  // gone (or our copy of someone's at the ID ours had): what it held is in our workbench, ours
			}
			const auto here = Reachable(a_change.container, a_world);
			std::int64_t back = 0;  // into the piece (< 0: out of it)
			if (a_change.count < 0) {
				back = -a_world.ChangePlayer(StorageView::PlayerChange{ a_change.item, a_change.count });
			} else if (here) {
				back = -(std::min)(CountOf(a_change.container, a_change.item, a_world), std::int64_t{ a_change.count });
				a_world.ChangePlayer(StorageView::PlayerChange{ a_change.item, -back });
			} else {
				back = -a_change.count;
				a_world.ChangePlayer(StorageView::PlayerChange{ a_change.item, a_change.count });
			}
			if (back == 0) {
				return;
			}
			const Protocol::ContainerChange undo{ a_change.container, a_change.item, static_cast<std::int32_t>(std::clamp<std::int64_t>(back, -Protocol::MAX_ITEM_COUNT, Protocol::MAX_ITEM_COUNT)),
				a_change.builder };
			if (here && std::ranges::none_of(pending, [&](const Pending& a_pending) { return a_pending.change.container == a_change.container; })) {
				a_world.Apply({ undo.container, undo.item, undo.count });
				a_world.ItemWorked(undo.container);
				return;
			}
			Hold({ receiver.Numbers().Next(), undo });
		}

		ContainerLedger::Receiver receiver;
		std::vector<Protocol::ContainerChange> corrections;  // takes our game made to put a reordered take right, sent by the next Report (TryApply)
		std::uint64_t             live = 0;    // the session we are welcomed into (0: none, or the connection went)
		std::uint32_t             liveId = 0;  // our player ID in it
		std::uint32_t             asked = 0;   // world states asked for on this connection (the hello first): see Asked
		std::vector<std::uint32_t> loadedShares;   // the loaded save's (LoadShares)
		bool                      heldShare = false;  // TryHeld: the one tried is our player's share
		std::int32_t              left = 0;           // how many of the last one tried (Applied); 0: all of it
		std::vector<Pending>      pending;
		// Holders reported emptied (CONTAINER_EMPTIED) and not stocked with anything shared since: what ours held then, each
		// item's count, moved on by our player's moves since (see Restocked).
		std::unordered_map<std::uint32_t, std::unordered_map<std::uint32_t, std::int64_t>> toldBare;
		// What the session put into each holder and nobody took out since (see Track).
		std::unordered_map<std::uint32_t, std::unordered_map<std::uint32_t, std::int64_t>> sessionPut;
		bool replaysOurs = false;  // the change TryApply puts in is one of our own the session tells us again (ApplyInOrder)
		// The items other players took from each holder since it was last emptied here (see TryEmpty): an emptying takes
		// the rest of these from our copy, and leaves the rest of its roll.
		std::unordered_map<std::uint32_t, std::unordered_set<std::uint32_t>> friendTook;
		// What the session put into each container someone else built, and what our copy of each shows (BuiltHolders).
		BuiltHolders::Book        book;
		// Our moves at copies of those on their way (reported, not yet numbered), with what booking them did: a refusal undoes
		// it (BuiltRefused). Oldest first.
		struct BuiltFlight
		{
			Protocol::ContainerChange  change;
			BuiltHolders::Book::Moved moved;
		};
		std::deque<BuiltFlight> builtFlights;
		// What the session has in our own pieces, by ID, as a world state said and moved on since (Contents, Overtold).
		std::map<std::uint32_t, std::map<std::uint32_t, std::int64_t>> ourPieces;
		// Contents told as of changes we still lack, in order (TakeHeld).
		std::deque<Protocol::BuiltContents> waitingContents;
		// The pieces of ours whose emptying the session numbered, by ID: the latest emptying's number (Emptied).
		std::unordered_map<std::uint32_t, std::uint32_t> ownEmptied;
		// The pieces of ours scrapped or stored in this world, by ID: the workbench that got what each held, and the emptying
		// heard for the ID by then (Scrapped, ScrapBenchOf).
		struct ScrapBench
		{
			std::uint32_t bench = 0;
			std::uint32_t emptied = Protocol::NO_CHANGE;
		};
		std::unordered_map<std::uint32_t, ScrapBench> scrappedTo;
		Counts                    counts;
	};
}
