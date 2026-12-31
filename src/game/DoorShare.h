#pragma once

#include "Protocol.h"
#include "game/ScriptNames.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <vector>

// Which open and lock states a game shares, and which of the session's it takes. Only a plain door's open
// state is shared, whoever opens it: a player, an NPC our game runs, or a script that opens or unlocks a door that
// has no script of its own (every loaded one is read, below). What a script or the game moves is left to them: an
// elevator (its doors, its car, the call panel), a vault's gear door (ScriptDoors shares the stage that opens it), a
// load elevator, a door that opens by itself. Forcing those open in a friend's game opened the elevator onto an empty
// shaft, as its car was elsewhere (Vault 81, 2026-10-14). Nor is a load door's open state (SharesOpen): each player
// goes through their own. Locks are shared on everything that has one. Kept free of
// the game so the rules can be tested.
namespace DoorShare
{
	using RefState = Protocol::RefState;

	// DOOR record flags (TESObjectDOOR::flags).
	inline constexpr std::uint8_t DOOR_AUTOMATIC = 0x02;  // opens and closes by itself as someone comes near

	// A script on a door that doesn't make its open state a script's (docs/script-doors-survey.md, "Doors with a script
	// on them"). A friend's door is opened through the engine's open state, as a plain door's is: that raises no
	// OnActivate (nor a lock change), so what these scripts do when someone activates the door happens in the game of
	// whoever did, and only there. None of them opens or closes the door itself, or answers OnOpen or OnClose. Only the
	// lair's blocks its activation, and the engine's open state (BGSOpenCloseForm::SetOpenState, +305A90 ID 2192798) is
	// no activation.
	struct QuietScript
	{
		std::string_view script;
		std::string_view why;
		// One already open as a game first reads it is said too, not only one that opens while it is read. A door only a
		// robot opens stayed shut for the others when it was open in one player's save from before it was shared.
		bool saysOpen = false;
	};
	inline constexpr std::array QUIET_SCRIPTS{
		QuietScript{ "ChainedDoor", "a door chained shut from one side (53 doors): activating it only says it is chained; the chain, an activator, unlocks it, and the lock is shared" },
		QuietScript{ "DefaultRefOnActivate", "sets a quest stage when the door is activated (Parsons State, the Memory Den, Libertalia, Covenant, Nuka-World): the stage stays the activator's game's, or QuestSync's" },
		QuietScript{ "DefaultRefEnableLinkedRefOnActivate", "enables or disables its linked reference when activated (College Square, Faneuil Hall, Wilson Atomatoys): in the activator's game only" },
		QuietScript{ "DefaultActivateLinkOnUnlock", "activates its linked reference when unlocked (Boston Public Library): on the lock, which is shared already" },
		QuietScript{ "MS10CellDoorScript", "sets Trinity Tower's stages when the cell is unlocked: on the lock, which is shared already" },
		QuietScript{ "DefaultMusicActivateScript", "plays music when activated" },
		QuietScript{ "PlaySoundOnActivate", "plays a sound when activated" },
		QuietScript{ "DefaultBlockFollowerActivation", "keeps companions from being sent to it (on load)" },
		QuietScript{ "DLC01:DLC01Lair_SecurityDoorScript", "the three security doors behind the entrance of the Mechanist's lair: blocks its activation and has the player comment on it; the lair's stage 200 opens them, set by a trigger only a robot with the quest's part sets off, and nothing shuts them", true },
	};

	// Doors with only such scripts that are still not shared: the story's (docs/script-doors-survey.md, NEVER).
	struct FileForm
	{
		std::string_view file;
		std::uint32_t    id;  // in that file, no load-order byte
		std::string_view what;
	};
	inline constexpr std::array NEVER{
		FileForm{ "Fallout4.esm", 0x0009D568, "Mass Fusion's security area door (DN084: the Brotherhood's and the Institute's story)" },
	};

	// What the game knows of a reference that has an open state.
	struct Facts
	{
		bool          door = false;       // its base is a door, not an activator, a container or a light
		std::uint8_t  doorFlags = 0;      // the door's record flags
		std::uint32_t scripts = 0;        // the scripts bound to it (from its base, or of its own; a plain ObjectReference object is no script)
		std::uint32_t quietScripts = 0;   // ... of them, ones on QUIET_SCRIPTS
		bool          listedOut = false;  // it is in NEVER
		bool          loadDoor = false;   // it leads to another cell (it has a teleport): an interior's door, a Vault's, a workshop's
		bool          lock = false;       // it has a lock, locked or not
	};

	// Whether a script's name is on QUIET_SCRIPTS.
	constexpr bool IsQuiet(std::string_view a_script)
	{
		return ScriptNames::Find(QUIET_SCRIPTS, a_script).has_value();
	}

	// Whether a door with this script is said when it is found open (QuietScript::saysOpen).
	constexpr bool SaysOpen(std::string_view a_script)
	{
		for (const auto& quiet : QUIET_SCRIPTS) {
			if (quiet.saysOpen && ScriptNames::Same(quiet.script, a_script)) {
				return true;
			}
		}
		return false;
	}

	// Whether a reference is a plain door: a door, not an automatic one, with no script on it but the quiet ones, and not
	// the story's. Its open state is shared unless it is a load door (SharesOpen, below), its lock always.
	constexpr bool Plain(const Facts& a_facts)
	{
		return a_facts.door && (a_facts.doorFlags & DOOR_AUTOMATIC) == 0 && a_facts.scripts == a_facts.quietScripts && !a_facts.listedOut;
	}

	// Whether every loaded copy of it is read (the poll, below), not only one the player used: a plain door, for its open
	// state and its lock. A plain load door is read for its lock, so a quest stage or a trigger that unlocks the way
	// into a building (the Boston Public Library's load doors) reaches a friend as a plain door's lock does; one with no
	// lock has nothing to read.
	constexpr bool Polled(const Facts& a_facts)
	{
		return Plain(a_facts) && (!a_facts.loadDoor || a_facts.lock);
	}

	// Whether a reference's open state is a player's to share: a plain door's that leads to no other cell. An
	// activator's open state is always a script's (an elevator, its car, a gear door, a two-state switch: the security
	// gates among those, run by the game's standard two-state script, are shared through that script instead,
	// SharedGates); so is a door's with a script on it other than the quiet ones, and an automatic door's is the game's.
	// A load door's is its user's going through: activated, it swings open as they leave for the other cell and shuts
	// behind them. Shared, a friend's copy of the door played the same opening (and later the shutting) in the friend's
	// game, and the game takes no activation of a door while it moves: the friend's "Enter" was greyed out until it had
	// run, so players went through one at a time, seconds apart (five players: half a minute at a door). Not shared, any
	// number of players go through it at once, each in their own game; and a friend's word on it (a world state that
	// still holds one, from a game before this) is not applied, as this game reads no open state of it to change.
	constexpr bool SharesOpen(const Facts& a_facts)
	{
		return Plain(a_facts) && !a_facts.loadDoor;
	}

	// An NPC opening a door, as our game sees it (TESActivateEvent names the NPC). An NPC another game runs is a copy
	// here, its AI off: it walks through its owner's doors without opening ours, and in a friend's game ours walk through
	// theirs, shut. So a door an NPC our game runs opens is watched as one our player opened, and its state goes to the
	// others. Their copy of the NPC opens no doors, so nothing there fights it; an NPC their game runs that uses the same
	// door reports it the same way, the latest word standing, as with two players. Only plain doors (SharesOpen; never an
	// automatic one, which each game opens for whoever comes near) and no load door (the NPC goes through it to another
	// cell: nothing to see). Only near our player: a friend takes a live report of a door only from a player near it.
	struct NpcOpen
	{
		bool  runsHere = false;    // our game runs the NPC (NpcSync), and it isn't a friend's stand-in nor our player
		bool  sharesOpen = false;  // the door's open state is shared (SharesOpen)
		bool  loadDoor = false;    // it leads to another cell
		float playerDistance = 0;  // from our player to the door
	};

	// A friend refuses a live report from a player further than 1500 from the thing (WorldSync's ACTIVATION_REACH); a
	// little less allows for where the friend last saw us.
	inline constexpr float REPORT_REACH = 1200.0f;
	inline constexpr float NPC_REACH = REPORT_REACH;

	// How long a door an NPC opened is watched: it walks through, and the door closes behind it in moments.
	inline constexpr auto NPC_WATCH = std::chrono::seconds(30);

	constexpr bool WatchesNpcOpen(const NpcOpen& a_open)
	{
		return a_open.runsHere && a_open.sharesOpen && !a_open.loadDoor && a_open.playerDistance <= NPC_REACH;
	}

	// Every loaded plain door (Polled: its open state if a player's, SharesOpen, and its lock) is read this often as well, whoever or whatever
	// changes it: a quest stage that unlocks the way (Fraternal Post 115's doors, the Boston Public Library's load
	// doors), a trigger that unlocks a door as the player walks in, a script that shuts one behind them, an NPC's use
	// no event named. Before, only a door the player had used (or a terminal they had used linked to) was watched, so
	// a plain door a script opened or unlocked reached a friend only once the player touched it. An activator's open
	// state is still its script's (an elevator; a shared gate is read through its script), a quest's stage still
	// ScriptDoors'. The first read of a door is where it stands (the save's, or the session's) and is not reported:
	// reporting every door the player walks past would fill the session's world state with the save's doors. A change
	// from it is, once our player is near enough for a friend to take our word for it (REPORT_REACH); read while far,
	// it is kept and reported when we come near, if it still stands.
	inline constexpr auto POLL_INTERVAL = std::chrono::milliseconds(500);

	// How many loaded doors the poll reads in one frame: a sweep of them all is spread over as many frames as it takes
	// (a busy exterior has a few hundred, a big modded cell may have more), so no frame pays for every door at once.
	// At 60 frames a second up to 960 doors are still read every POLL_INTERVAL; past that a sweep takes longer.
	inline constexpr std::size_t POLL_PER_FRAME = 32;

	// A door is first read this long after it loaded, and after our player came out of the loading screen: its scripts
	// are bound by then, and what its cell's scripts do to it as it loads (a lock set on load: on a heavily modded game
	// a cell's OnLoad or OnCellAttach runs many seconds behind, and the loading screen itself is time scripts get no
	// frames in) is where it stands in this game, not news. A lock a script sets after that is a change, and is shared.
	inline constexpr auto LOAD_SETTLE = std::chrono::seconds(10);

	// Whether a door loaded at a_loadedAt is to be read at a_now, a_inWorldSince being when our player last came into
	// the world without a break (the end of a loading screen): the later of the two starts the wait.
	constexpr bool Settled(std::chrono::steady_clock::time_point a_loadedAt, std::chrono::steady_clock::time_point a_inWorldSince, std::chrono::steady_clock::time_point a_now)
	{
		const auto since = a_loadedAt > a_inWorldSince ? a_loadedAt : a_inWorldSince;
		return a_now - since >= LOAD_SETTLE;
	}

	// The game's load event (TESObjectLoadedEvent) names few of the doors a cell loads: on the rig (2026-10-27) three
	// of the nineteen doors near the player in Corvega's plant, and none in Sanctuary or Goodneighbor on coming back.
	// So the loaded doors are found as well by a walk of the loaded cells' reference lists (the interior, or the
	// attached cells of the grid and the worldspace's persistent cell, where the load doors are), FIND_PER_FRAME
	// references a frame; a door with its 3D up found that way is polled as one the event named. A pass over every
	// cell is followed by FIND_REST before the next: an interior of 8000 references takes about half a second a pass, a
	// 5x5 grid of exterior cells about as long and the Commonwealth's persistent references a second or two more, so a
	// door in a cell that attaches later is on the poll's list within a few seconds, and read LOAD_SETTLE after.
	inline constexpr std::size_t FIND_PER_FRAME = 256;
	inline constexpr auto        FIND_REST = std::chrono::seconds(1);

	// What the poll and the walk may spend of one frame together, about (doorPollUs). Counted in doors and references
	// alone, a frame with a slow sweep and a full walk chunk took 1042 us on the rig's VM (2026-10-27). So the poll looks
	// at the clock every POLL_CHECK_EVERY doors and stops once POLL_BUDGET is spent, the rest of its sweep read the next
	// frame; the walk then waits for the next frame too, or reads half its chunk once half the budget is gone. The
	// budget is not exact: a door read or a walk chunk under way is finished. A walk that waited a frame reads FIND_MIN
	// the next even if the poll spent the budget again, so a cell whose poll takes the whole budget every frame still
	// has its doors found, only more slowly (seconds a pass, not a fraction of one). Doors are read a little later on a
	// busy cell, no more (LOAD_SETTLE is ten seconds anyway).
	inline constexpr auto        POLL_BUDGET = std::chrono::microseconds(300);
	inline constexpr std::size_t POLL_CHECK_EVERY = 4;
	inline constexpr std::size_t FIND_MIN = 32;

	class Budget
	{
	public:
		using Clock = std::chrono::steady_clock;

		explicit Budget(Clock::time_point a_start, Clock::duration a_budget = POLL_BUDGET) :
			start(a_start), budget(a_budget)
		{}

		// Whether the budget is spent by a_now.
		[[nodiscard]] bool Spent(Clock::time_point a_now) const { return a_now - start >= budget; }

		// The poll of one frame: up to POLL_PER_FRAME of a_left doors, a_poll() reading the next, the clock (a_clock())
		// looked at before every POLL_CHECK_EVERY-th door and the poll stopped once the budget is spent. Never before
		// the first: a frame always reads a few. Returns how many it read.
		template <class ClockFn, class PollFn>
		std::size_t Poll(std::size_t a_left, ClockFn&& a_clock, PollFn&& a_poll) const
		{
			const std::size_t most = (std::min)(a_left, POLL_PER_FRAME);
			std::size_t       n = 0;
			for (; n < most; ++n) {
				if (n > 0 && n % POLL_CHECK_EVERY == 0 && Spent(a_clock())) {
					break;
				}
				a_poll();
			}
			return n;
		}

		// How many references the walk may read this frame at a_now, after the poll: FIND_PER_FRAME with half the
		// budget left or more, half that with less, none once it is spent, unless the walk waited the frame before
		// (a_waitedLast): FIND_MIN then.
		[[nodiscard]] std::size_t WalkCap(Clock::time_point a_now, bool a_waitedLast) const
		{
			if (Spent(a_now)) {
				return a_waitedLast ? FIND_MIN : 0;
			}
			return a_now - start >= budget / 2 ? FIND_PER_FRAME / 2 : FIND_PER_FRAME;
		}

	private:
		Clock::time_point start;
		Clock::duration   budget;
	};

	// Where the walk stands: which of the pass's cells, and which of its references, is read next. Kept free of the
	// game: the game gives the cells as a pass begins, and each cell's reference count as it reads it. A cell may gain
	// or lose references between frames (one read twice or missed in a pass is found by the next).
	class Walk
	{
	public:
		using Clock = std::chrono::steady_clock;

		// Whether a pass may begin: none is under way, and the last ended FIND_REST ago (or none has).
		[[nodiscard]] bool Due(Clock::time_point a_now) const { return cells.empty() && a_now >= restUntil; }

		// Begins a pass over the cells given, in that order. None: nothing to walk, and the rest begins.
		void Begin(std::vector<std::uint32_t> a_cells, Clock::time_point a_now)
		{
			cells = std::move(a_cells);
			at = 0;
			next = 0;
			if (cells.empty()) {
				restUntil = a_now + FIND_REST;
			}
		}

		// The cell read next (0 when no pass is under way), and the first of its references to read.
		[[nodiscard]] std::uint32_t Cell() const { return at < cells.size() ? cells[at] : 0; }
		[[nodiscard]] std::size_t   From() const { return next; }

		// How many of the cell's a_total references are read this frame, from From(): up to a_cap (FIND_PER_FRAME, or
		// what the frame's Budget leaves: Budget::WalkCap).
		[[nodiscard]] std::size_t Chunk(std::size_t a_total, std::size_t a_cap = FIND_PER_FRAME) const { return next < a_total ? (std::min)(a_total - next, a_cap) : 0; }

		// How many references this frame's a_budget leaves the walk at a_now (Budget::WalkCap), kept: none this frame
		// gives FIND_MIN the next.
		[[nodiscard]] std::size_t Allowed(const Budget& a_budget, Clock::time_point a_now)
		{
			const auto cap = a_budget.WalkCap(a_now, waited);
			waited = cap == 0;
			return cap;
		}

		// Records a read of a_read of the cell's a_total references. Done with the cell, the next is up; done with them
		// all, the pass ends and the rest begins.
		void Read(std::size_t a_read, std::size_t a_total, Clock::time_point a_now)
		{
			next += a_read;
			if (next >= a_total) {
				Skip(a_now);
			}
		}

		// Done with the cell (it is gone, or detached): the next is up.
		void Skip(Clock::time_point a_now)
		{
			++at;
			next = 0;
			if (at >= cells.size()) {
				cells.clear();
				at = 0;
				++passes;
				restUntil = a_now + FIND_REST;
			}
		}

		[[nodiscard]] std::uint32_t Passes() const { return passes; }

	private:
		std::vector<std::uint32_t> cells;  // the pass's, as it began
		std::size_t                at = 0, next = 0;
		std::uint32_t              passes = 0;
		Clock::time_point          restUntil{};
		bool                       waited = false;  // the budget left the walk nothing last frame (Allowed)
	};

	// How often one reference is reported at most: REPORT_BURST at once, then one every REPORT_EVERY. A door a script
	// flips over and over (every frame, or each game's script undoing what the other's did) would otherwise be reported
	// each time it is read, and the server drops a player's events past 500 a second, all kinds together (kills and
	// container changes among them). A change that may not go yet is held, and its latest state goes when it may.
	inline constexpr std::uint32_t REPORT_BURST = 8;
	inline constexpr auto          REPORT_EVERY = std::chrono::seconds(2);

	class Pace
	{
	public:
		using Clock = std::chrono::steady_clock;

		[[nodiscard]] bool May(Clock::time_point a_now) const { return due <= a_now + (REPORT_BURST - 1) * REPORT_EVERY; }

		void Spend(Clock::time_point a_now) { due = (std::max)(due, a_now) + REPORT_EVERY; }

	private:
		Clock::time_point due{};  // when every report spent would have come back
	};

	// One look at a watched reference, as WorldSync's watcher sees it.
	struct Watch
	{
		bool quiet = false;    // on watch because it is loaded (the poll), not because the player used it
		bool seen = false;     // a state of it has been sent, or taken as its baseline
		bool changed = false;  // what it reads now differs from that
		bool near = false;     // our player is within reach of it (REPORT_REACH; a gate's is SharedGates')
		bool pending = false;  // the session's state of it waits to be applied here: what it reads now is the old one
		bool paced = false;    // reported REPORT_BURST times lately (Pace): a change waits its turn
		bool locked = false;   // it reads locked
		bool used = false;     // the player used it since its state was last sent or taken as the poll's baseline: it goes once, unchanged or not, as a used door's first read did before the poll
	};

	enum class Look
	{
		kNothing,   // nothing new, or nothing to say yet
		kBaseline,  // a polled door's first read, or a press on a lock that stays locked: kept as where it stands, not reported
		kHold,      // changed, but we are too far for a friend to take it: kept for when we are near
		kSend,      // report it
	};

	// The player tried a lock that stays locked (or it is locked as we first read it): no news to anyone. A used thing goes
	// once unchanged so that a friend's differing lock is put right, and only an unlocked one does that: told as locked, it
	// locked the door again for a friend it was open for (Vault 118's front desk, the rig, 2026-12-27). A lock put on while
	// we watch is a change, and goes.
	constexpr bool StaysLocked(const Watch& a_watch)
	{
		return a_watch.locked && (!a_watch.seen || (a_watch.used && !a_watch.changed));
	}

	constexpr Look OnLook(const Watch& a_watch)
	{
		if (a_watch.pending) {
			return Look::kNothing;
		}
		if (a_watch.quiet && !a_watch.seen) {
			return Look::kBaseline;
		}
		if (StaysLocked(a_watch)) {
			return Look::kBaseline;
		}
		if (!a_watch.changed && !a_watch.used) {
			return Look::kNothing;
		}
		return a_watch.near && !a_watch.paced ? Look::kSend : Look::kHold;
	}

	// Our player changed or used the door (reported now, or held for when we are near): our word of it is newer than a
	// friend's report of it refused before, which isn't offered again (Refused::Settled). Offered again, it would be
	// taken over ours here while the session has ours.
	constexpr bool OursSupersedes(Look a_look)
	{
		return a_look == Look::kSend || a_look == Look::kHold;
	}

	// An entry with a change not yet sent outlives the door's 3D (its cell unloaded, a reset): its last-sent state is still
	// the old baseline, so when the door is back the change reads as one and goes when we are near, or reads as gone
	// back and clears. Forgotten, the door's unlocked state would be taken as a fresh baseline and never reported.
	constexpr bool KeptWhenGone(bool a_held)
	{
		return a_held;
	}

	// What our watcher takes as already said of a reference once a friend's state of it is taken (OfferRefState), so
	// it isn't sent back: their word where they said something, ours (what we last said, or what it reads) where they
	// didn't, and no open state where we read none (a door with a script on it in our game, from a plugin the friend
	// hasn't). Taken whole, a state that leaves the open state out read as a change here and was sent back with ours,
	// which read as a change in theirs, and so on, back and forth, for as long as both games watched the door.
	constexpr RefState Heard(RefState a_heard, const RefState& a_ours, bool a_readsOpen)
	{
		if (a_heard.open == RefState::kUnknown && a_ours.refId == a_heard.refId) {
			a_heard.open = a_ours.open;
		}
		if (a_heard.locked == RefState::kUnknown && a_ours.refId == a_heard.refId) {
			a_heard.locked = a_ours.locked;
		}
		if (!a_readsOpen) {
			a_heard.open = RefState::kUnknown;
		}
		return a_heard;
	}

	// A friend's word that a lock is locked, while ours is unlocked and the session hasn't heard so yet (a script unlocked it
	// with our player far from it, OnLook's kHold; or the poll hasn't come round): theirs is the older, and isn't taken. Ours
	// goes once we are near. a_said: what the session last heard of it from us, or we took; a_ours: what it reads now.
	constexpr bool KeepsOurUnlock(const RefState& a_said, const RefState& a_ours, const RefState& a_told)
	{
		return a_told.locked == RefState::kYes && a_ours.locked == RefState::kNo && a_said.refId == a_told.refId && a_said.locked == RefState::kYes;
	}

	// The part of a reference's state that is shared: the lock always, the open state if it is a player's.
	constexpr RefState Shared(RefState a_state, bool a_sharesOpen)
	{
		if (!a_sharesOpen) {
			a_state.open = RefState::kUnknown;
		}
		return a_state;
	}

	// Whether a state says anything to share or apply.
	constexpr bool Says(const RefState& a_state)
	{
		return a_state.open != RefState::kUnknown || a_state.locked != RefState::kUnknown;
	}

	// The highest lock level a player can pick (REFR_LOCK::baseLevel: Novice 0 to Master 75, a leveled lock's own up to
	// 100). Above it are the levels no pick opens: a key's, a terminal's, barred, chained, inaccessible.
	inline constexpr std::uint8_t MAX_PICKABLE_LEVEL = 100;

	// Whether another player's word that a lock is locked is taken here (live or in a catch-up): only for a lock our player
	// can still open, by a pick (a_level, REFR_LOCK::baseLevel) or with its key in their pockets (a_haveKey). A lock no pick
	// opens, locked from another game while we lack its key, could shut our player out of their own way on (a door a quest
	// needs) for good: our own scripts lock what our story locks. An unlock is always taken.
	constexpr bool TakesFriendsLock(std::uint8_t a_level, bool a_haveKey)
	{
		return a_haveKey || a_level <= MAX_PICKABLE_LEVEL;
	}

	// What a report says beside the state (RefState::Mark): that the lock was on just before, by what we last read or told of it.
	constexpr std::uint8_t MarkOf(const RefState& a_before, const RefState& a_now)
	{
		return a_before.refId == a_now.refId && a_before.locked == RefState::kYes && a_now.locked == RefState::kNo ? RefState::kWasLocked : RefState::kPlain;
	}

	// What the session last said of each reference, as far as this game knows: what it reported itself
	// and what it took from the others. A world state repeats every door the session knows each time it
	// is sent, which is more than once: a game that misses a container change asks again every minute and
	// gets the whole world state each time. Taken again each time, a door an NPC or a script had since
	// closed was forced back open, an elevator's doors with it, once a minute (140 changes in an evening
	// of play). A live report from another player is always news; a world state only where it differs
	// from what we know. Cleared when a save loads: its doors are as the save had them, and the next
	// world state is applied in full.
	class Book
	{
	public:
		// We reported this state.
		void Sent(const RefState& a_state) { known[a_state.refId] = a_state; }

		// Whether a state from the server should be applied: always for a live report (one that names
		// its reporter), and for a world state when it isn't what we know already. Either way it is what
		// the session says now.
		bool Take(const RefState& a_state)
		{
			auto [it, added] = known.try_emplace(a_state.refId, a_state);
			const bool news = a_state.playerId != 0 || added || !it->second.SameState(a_state);
			it->second = a_state;
			return news;
		}

		void Clear() { known.clear(); }

		[[nodiscard]] std::size_t Size() const { return known.size(); }

		// What the session last said of a reference (or we told it), if anything.
		[[nodiscard]] std::optional<RefState> Known(std::uint32_t a_refId) const
		{
			const auto it = known.find(a_refId);
			return it != known.end() ? std::optional{ it->second } : std::nullopt;
		}

	private:
		std::unordered_map<std::uint32_t, RefState> known;
	};

	// A friend's live report of a door refused as it came: their stand-in wasn't near it (WorldSync::OfferRefState). The
	// server kept it and told everyone, so nothing would ever bring it again but a world state (a gap's answer, a rejoin,
	// a load): the door stayed shut here while open in the session. A stand-in is unplaced or behind right after a welcome
	// and after its player's loading screen, which is when a player coming in through a load door opens the first door.
	// So the latest refused report of each door is kept and offered again every RETRY, until it is taken (their stand-in
	// came near), a later state of that door is taken (a world state, or another player's), or KEEP has passed since the
	// first refusal (a report from across the map stays refused).
	class Refused
	{
	public:
		using Clock = std::chrono::steady_clock;
		static constexpr auto        RETRY = std::chrono::milliseconds(500);
		static constexpr auto        KEEP = std::chrono::seconds(60);
		static constexpr std::size_t MAX_KEPT = 256;

		// a_state was refused now. A door already kept keeps its first refusal's time: a report refused again as it is
		// offered again doesn't wait longer.
		void Keep(const RefState& a_state, Clock::time_point a_now)
		{
			if (const auto it = kept.find(a_state.refId); it != kept.end()) {
				it->second.state = a_state;
				return;
			}
			if (kept.size() >= MAX_KEPT) {
				return;
			}
			kept.emplace(a_state.refId, Entry{ a_state, a_now });
		}

		// A state of this door was taken: what was kept of it is older.
		void Settled(std::uint32_t a_refId) { kept.erase(a_refId); }

		// The reports to offer again now (each then taken, or refused and kept again), those past KEEP dropped.
		std::vector<RefState> Due(Clock::time_point a_now)
		{
			if (kept.empty() || a_now < nextTry) {
				return {};
			}
			nextTry = a_now + RETRY;
			std::vector<RefState> due;
			for (auto it = kept.begin(); it != kept.end();) {
				if (a_now - it->second.since >= KEEP) {
					++expired;
					it = kept.erase(it);
					continue;
				}
				due.push_back(it->second.state);
				++it;
			}
			return due;
		}

		void Clear()
		{
			kept.clear();
			nextTry = {};
		}

		[[nodiscard]] std::size_t Size() const { return kept.size(); }
		[[nodiscard]] std::uint32_t Expired() const { return expired; }

	private:
		struct Entry
		{
			RefState          state;
			Clock::time_point since;
		};

		std::unordered_map<std::uint32_t, Entry> kept;
		Clock::time_point                        nextTry{};
		std::uint32_t                            expired = 0;
	};
}
