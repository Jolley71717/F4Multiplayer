#pragma once

#include "Protocol.h"
#include "game/BaseScriptRules.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

// Using what someone built, across games: a friend's E on the host's switch, the host's on a friend's built door. The
// game-free half (WorkshopBuiltUse.cpp runs it against the engine, and tests/BuiltUseTests.cpp against stand-ins).
//
// A built piece is a reference its builder's game made at runtime. Every other game holds a copy of it (WorkshopSync),
// which is a plain reference with the workshop's "interaction blocked" keyword. That keyword keeps workshop mode from
// picking it, but not E: the game's activation test (TESObjectREFR::IsActivationBlocked, 1.11.240 +514430, ID 2201146)
// reads only the default object ActivationBlockedKeywordObject's keyword and the BlockActivation flag. So a friend's E
// on a copy runs the copy's own activation in the friend's game, and nothing reached the builder's game, where the grid
// that powers the lights is. That is why only the builder could use a switch.
//
// The game decides the rest from the press. A switch is an activator (or a furniture) whose base has the keyword of the
// default object ActivatorIsSwitch (WorkshopSwitchActivatorKeyword in Fallout4.esm), the game's own test
// (+45B320, ID 2198378). Its on and off is its open state (BGSOpenCloseForm, the reference's extra flag bit 4). Open is
// off, as the grid reads it (+38D300, ID 2195063, a switch "breaks" power when its state is open), and the activation
// handler of every open-close form (+304B40, ID 2192791) toggles that flag and, for a workshop item, sends
// TESOpenCloseEvent (+52DA30, ID 2201671). The workshop's sink of that event (+37CE00, ID 2194871) queues the grid's
// recompute (+C4C280, ID 2229304) for a switch, and the grid turns lights, turrets and powered doors on or off. Setting
// the open state from outside (BGSOpenCloseForm::SetOpenState, +305A90, ID 2192798) plays the animation and sets the
// flag but sends no event, so it never moves a grid. A copy is on no grid, so it may be set so.
//
// So the inputs travel, and each game's engine derives the rest:
//
// - A press on a copy is sent by the piece's key (Protocol::Activation with its builder) to the builder's game, which
//   presses its own piece (Replay). A plain press is pressed by the presser's stand-in, as WorldSync does a world
//   button, so scripts acting on whoever pressed it act on the friend, never on the builder's player.
// - A piece with a state (Use::kState: a switch, a generator, a built door) carries the state the press left the copy
//   in. The builder's game makes its piece so through the game's own handler, and only if it isn't so already, so a
//   press made on a copy that was behind never flips the real one the wrong way.
// - The builder's game reports the open state of each of its pieces that has one (Reporter, kReportBuiltStates), and
//   every other game sets its copy so (Mirror). A copy our player pressed is left as the press made it for a moment
//   (PRESS_HOLD), for the builder's answer to arrive. After that it shows what the builder's game says, so a press the
//   builder's game refused is undone here too. A joiner is sent them all, as the power report is (OnPlayerJoined).
// - Power follows from the grid: the builder's game reports what its pieces' grid powers (WorkshopPower) as before.
namespace BuiltUse
{
	using Clock = std::chrono::steady_clock;
	using namespace std::chrono_literals;

	// ---- What a piece is, from the game's data -------------------------------------------------------

	// The base form's kind, as far as this cares.
	enum class Form : std::uint8_t
	{
		kOther,      // a static, a moveable static, a misc item: nothing to use
		kActivator,  // ACTI
		kDoor,       // DOOR
		kFurniture,  // FURN
		kTerminal,   // TERM
		kContainer,  // CONT
		kLight,      // LIGH
		kFlora,      // FLOR
		kActor,      // NPC_ (a turret, an armor rack's mannequin)
	};

	// What the game's data says of a piece.
	struct Facts
	{
		Form form = Form::kOther;
		bool isSwitch = false;   // the game's own switch test (+45B320): an ACTI or FURN with the ActivatorIsSwitch keyword
		bool blocked = false;    // its activation is blocked (+514430): the ActivationBlockedKeywordObject keyword, or BlockActivation
		bool workbench = false;  // a workbench (any form): its use is shared by the shared workshop and storage
		// A press may act on whoever pressed it, or the data can't tell. So it is when its base has a water type (the
		// engine's activator press, +45B600, ID 2198384, has the water act on the presser, a drink), or carries a script that
		// isn't one of BaseScriptRules::WORLD_ONLY (a drink, an item, a message or a menu for the presser). The engine's press
		// does nothing else to the presser, as its activate sound, the open-close handler (+304B40) and the radio toggle act
		// on the piece.
		bool forPresser = false;
	};

	// Facts::forPresser from an activator's data: whether its base has a water type, and the names of the scripts it
	// carries (none for a base with no scripts).
	template <class Names>
	[[nodiscard]] constexpr bool ForPresser(bool a_water, const Names& a_scripts)
	{
		return a_water || BaseScriptRules::MayActOnPresser(a_scripts);
	}

	// How a press on a copy is shared.
	enum class Use : std::uint8_t
	{
		kNone,       // nothing to use (activation blocked, a light, a static): never sent
		kPress,      // a bell, a speaker, a radio: its effect is on the world, pressed again in the builder's game by the presser's stand-in
		kState,      // a switch, a generator, a built door: its open state set in the builder's game, and mirrored
		kOwn,        // a seat, a bed, a terminal, a drink: each player's own use in their own game, nothing sent
		kElsewhere,  // a container, a workbench, a turret, a crop: shared by its own system, nothing sent from here
	};

	[[nodiscard]] constexpr Use UseOf(const Facts& a_facts)
	{
		if (a_facts.workbench) {
			return Use::kElsewhere;
		}
		switch (a_facts.form) {
		case Form::kContainer:
		case Form::kActor:
		case Form::kFlora:
			return Use::kElsewhere;
		case Form::kFurniture:
		case Form::kTerminal:
			return Use::kOwn;
		case Form::kDoor:
			return a_facts.blocked ? Use::kNone : Use::kState;
		case Form::kActivator:
			if (a_facts.blocked) {
				return Use::kNone;
			}
			if (a_facts.isSwitch) {
				return Use::kState;
			}
			// A presser's effect is each player's own. The copy's press already gave it to them in their own game, and
			// a stand-in pressing the real piece would be given it again, or shown a menu, in the builder's.
			return a_facts.forPresser ? Use::kOwn : Use::kPress;
		case Form::kLight:
		case Form::kOther:
			break;
		}
		return Use::kNone;
	}

	// Whether the builder's game reports the piece's open state: every switch (a furniture one, such as the Vault-Tec
	// power bike, too: riding it is each player's own, what it powers is the builder's) and every built door, blocked or
	// not (a script may block it and open it itself).
	[[nodiscard]] constexpr bool ReportsState(const Facts& a_facts)
	{
		return a_facts.isSwitch || a_facts.form == Form::kDoor;
	}

	[[nodiscard]] constexpr const char* NameOf(Use a_use)
	{
		switch (a_use) {
		case Use::kNone:
			return "none";
		case Use::kPress:
			return "press";
		case Use::kState:
			return "state";
		case Use::kOwn:
			return "own";
		case Use::kElsewhere:
			return "elsewhere";
		}
		return "?";
	}

	// ---- The open state ------------------------------------------------------------------------------

	// The engine's open state (BGSOpenCloseForm::OPEN_STATE: 0 none, 1 open, 2 opening, 3 closed, 4 closing) as where
	// the piece ends up: opening is open, closing is closed. None for a form with no open state.
	[[nodiscard]] constexpr std::optional<bool> IsOpen(std::uint32_t a_engineState)
	{
		switch (a_engineState) {
		case 1:
		case 2:
			return true;
		case 3:
		case 4:
			return false;
		default:
			return std::nullopt;
		}
	}

	// What a press on a copy asks of the builder's game: a press, or the state the press left the copy in (none to send:
	// a use not shared from here, or a piece with a state whose state can't be read).
	[[nodiscard]] constexpr std::optional<Protocol::BuiltWant> WantOf(Use a_use, std::optional<bool> a_copyOpenAfter)
	{
		switch (a_use) {
		case Use::kPress:
			return Protocol::BuiltWant::kPress;
		case Use::kState:
			if (!a_copyOpenAfter) {
				return std::nullopt;
			}
			return *a_copyOpenAfter ? Protocol::BuiltWant::kOpen : Protocol::BuiltWant::kClosed;
		default:
			return std::nullopt;
		}
	}

	// ---- The builder's side: a friend's press on one of our pieces ---------------------------------------

	enum class Replay : std::uint8_t
	{
		kPress,    // pressed by the friend's stand-in (ActivateRef: the base's Activate and the scripts' OnActivate)
		kToggle,   // its state toggled through the game's open-close handler (+304B40): the grid follows
		kAlready,  // it stands as asked already: nothing
		kRefuse,   // not a piece a friend's press may use, or a want that doesn't fit it
	};

	// What our game does with a friend's press on our piece: a_use is our piece's (UseOf), a_open its state now.
	[[nodiscard]] constexpr Replay Decide(Use a_use, Protocol::BuiltWant a_want, std::optional<bool> a_open)
	{
		if (a_want == Protocol::BuiltWant::kPart) {
			return Replay::kRefuse;  // about a part of the piece, not the piece (WorkshopSync's ApplyPartPress)
		}
		switch (a_use) {
		case Use::kPress:
			return a_want == Protocol::BuiltWant::kPress ? Replay::kPress : Replay::kRefuse;
		case Use::kState:
			if (a_want == Protocol::BuiltWant::kPress || !a_open) {
				return Replay::kRefuse;  // a state piece is set, never toggled blind; one with no state can't be set
			}
			return *a_open == (a_want == Protocol::BuiltWant::kOpen) ? Replay::kAlready : Replay::kToggle;
		default:
			return Replay::kRefuse;
		}
	}

	// ---- A built workshop radio --------------------------------------------------------------------------

	// The settlement's bookkeeping script keeps a workshop radio's on and off itself (Base/WorkshopObjectScript.psc,
	// OnActivate). When the player presses a piece whose base has its WorkshopParent's WorkshopRadioObject keyword (the
	// recruitment beacon, a switch), it flips RADIO_ON and has WorkshopParent.UpdateRadioObject(self)
	// (Base/WorkshopParentScript.psc) start the station if RADIO_ON and the piece is powered, else stop it. It does so only
	// for the player (akActionRef == Game.GetPlayer()). A friend's press is pressed again by their stand-in or the game's
	// handler, which toggles the switch and leaves RADIO_ON as it was, so the builder's next press, the bookkeeping's
	// later updates and the save would read it wrong. So after a friend's press on one, the builder's game sets
	// RADIO_ON as the player's press would have (RadioOnAfter) and runs UpdateRadioObject itself.
	inline constexpr std::string_view RADIO_SCRIPT = "WorkshopObjectScript";
	inline constexpr std::string_view RADIO_ON = "bRadioOn";
	inline constexpr std::string_view RADIO_PARENT = "WorkshopParent";
	inline constexpr std::string_view RADIO_KEYWORD = "WorkshopRadioObject";
	inline constexpr std::string_view RADIO_UPDATE = "UpdateRadioObject";

	// RADIO_ON after a friend's press on our radio, a_now its value before, or none when the press changed nothing. A
	// radio that is a switch was made as a_want asks (Replay::kToggle). The player's own presses flip the switch and RADIO_ON
	// together from the piece's start (closed, and RADIO_ON true), so the radio is on exactly when the switch is closed
	// (on). A radio that isn't a switch (a mod's) was pressed by the stand-in (Replay::kPress), and RADIO_ON flips, as
	// the player's press flips it.
	[[nodiscard]] constexpr std::optional<bool> RadioOnAfter(Replay a_replay, Protocol::BuiltWant a_want, bool a_now)
	{
		if (a_replay == Replay::kPress) {
			return !a_now;
		}
		if (a_replay != Replay::kToggle) {
			return std::nullopt;
		}
		switch (a_want) {
		case Protocol::BuiltWant::kOpen:
			return false;
		case Protocol::BuiltWant::kClosed:
			return true;
		case Protocol::BuiltWant::kPress:
		case Protocol::BuiltWant::kPart:
			break;
		}
		return std::nullopt;
	}

	// ---- The builder's side: our pieces' states, reported --------------------------------------------

	inline constexpr auto        POLL = 500ms;        // how often our pieces are looked at
	inline constexpr auto        SNAPSHOT = 30s;      // all of them sent again this often (a lost or late joiner catches up)
	inline constexpr std::size_t MAX_TRACKED = 4096;  // pieces of ours with a state (a big settlement has a few dozen)

	using Entry = Protocol::BuiltState;

	// Our pieces with a state, and what was last sent for each.
	class Reporter
	{
	public:
		// False if it isn't one a friend's game could have a copy of (not made at runtime), or too many are tracked.
		bool Track(std::uint32_t a_ref)
		{
			if (!Protocol::IsRuntimeRef(a_ref) || (tracked.size() >= MAX_TRACKED && !tracked.contains(a_ref))) {
				return false;
			}
			tracked.try_emplace(a_ref);
			return true;
		}

		// The next poll sends every piece's state (someone joined, a save was loaded).
		void SendAll() { all = true; }

		// The next poll sends this piece's state even if it didn't change (a friend pressed their copy: whatever came of
		// it here, their copy is told how ours stands).
		void Resend(std::uint32_t a_ref)
		{
			if (const auto it = tracked.find(a_ref); it != tracked.end()) {
				it->second.reset();
			}
		}

		// What to send now: the pieces whose state changed since it was last sent, or all of them (SendAll, and every
		// SNAPSHOT). The Engine gives:
		//
		//   std::optional<bool> Open(std::uint32_t ref)   none if it's no piece of ours with a state now (forgotten)
		template <class Engine>
		std::vector<Entry> Poll(Engine& a_engine, Clock::time_point a_now)
		{
			std::vector<Entry> out;
			if (a_now < nextPoll) {
				return out;
			}
			nextPoll = a_now + POLL;
			const bool full = all || a_now >= nextSnapshot;
			if (full) {
				all = false;
				nextSnapshot = a_now + SNAPSHOT;
			}
			for (auto it = tracked.begin(); it != tracked.end();) {
				const auto open = a_engine.Open(it->first);
				if (!open) {
					it = tracked.erase(it);
					continue;
				}
				if (full || it->second != open) {
					out.push_back({ it->first, *open });
					it->second = open;
				}
				++it;
			}
			return out;
		}

		[[nodiscard]] std::size_t Size() const { return tracked.size(); }
		[[nodiscard]] bool        Tracks(std::uint32_t a_ref) const { return tracked.contains(a_ref); }

		void Clear()
		{
			tracked.clear();
			all = true;
			nextPoll = {};
			nextSnapshot = {};
		}

	private:
		std::map<std::uint32_t, std::optional<bool>> tracked;  // the state last sent (none: not sent yet)
		bool                                         all = true;
		Clock::time_point                            nextPoll{};
		Clock::time_point                            nextSnapshot{};
	};

	// The entries in packets of at most a_max.
	[[nodiscard]] inline std::vector<std::vector<Entry>> Chunks(const std::vector<Entry>& a_entries, std::size_t a_max = Protocol::MAX_BUILT_STATE_ENTRIES)
	{
		std::vector<std::vector<Entry>> chunks;
		for (std::size_t i = 0; i < a_entries.size(); i += a_max) {
			chunks.emplace_back(a_entries.begin() + static_cast<std::ptrdiff_t>(i), a_entries.begin() + static_cast<std::ptrdiff_t>((std::min)(i + a_max, a_entries.size())));
		}
		return chunks;
	}

	// ---- A friend's side: their pieces' copies set as their game has them ----------------------------

	using Key = std::pair<std::uint32_t, std::uint32_t>;  // (builder, their reference ID): a copy's key in WorkshopSync

	inline constexpr std::size_t  MAX_MIRRORED = 8192;
	inline constexpr auto         REFRESH = 250ms;    // how often the copies are looked at
	inline constexpr auto         PRESS_HOLD = 3s;    // a copy our player pressed is left so this long, for the builder's answer
	inline constexpr std::uint8_t MAX_SETS = 4;       // sets of one want that didn't hold before the copy is let be

	// What each builder's game says of its pieces, set on the copies that don't show it.
	class Mirror
	{
	public:
		// False if it's a piece not seen before and too many are kept.
		bool Set(std::uint32_t a_builder, const Entry& a_entry)
		{
			const Key  key{ a_builder, a_entry.refId };
			const auto it = wants.find(key);
			if (it == wants.end()) {
				if (wants.size() >= MAX_MIRRORED) {
					++dropped;
					return false;
				}
				wants.emplace(key, Want{ a_entry.open });
				return true;
			}
			if (it->second.open != a_entry.open) {
				it->second.open = a_entry.open;
				it->second.sets = 0;
			}
			// A copy our player just pressed stays held: this may be a report sent before the builder's game had the press.
			return true;
		}

		// Our player pressed the copy: it is left as the press made it for PRESS_HOLD, the builder's answer's time. After
		// that it is set as the builder's game says (the press refused there is undone here).
		void Pressed(const Key& a_key, Clock::time_point a_now)
		{
			if (const auto it = wants.find(a_key); it != wants.end()) {
				it->second.heldUntil = a_now + PRESS_HOLD;
				it->second.sets = 0;
			}
		}

		void Forget(const Key& a_key) { wants.erase(a_key); }

		// Every copy is looked at afresh (a save was loaded: the copies are new references).
		void Invalidate()
		{
			for (auto& [key, want] : wants) {
				want.sets = 0;
				want.heldUntil = {};
			}
			nextRefresh = {};
		}

		void Clear()
		{
			wants.clear();
			nextRefresh = {};
		}

		// Sets the copies that don't stand as their builder's game says; how many it set. The Engine gives:
		//
		//   std::optional<bool> Open(const Key&)            the copy's state now; none while there's no copy here with
		//                                                   its 3D in the scene (waited for, no set spent)
		//   bool                SetOpen(const Key&, bool)   false if the game didn't take it
		//
		// A copy set MAX_SETS times for one want that still doesn't show it (its own script sets it back) is let be until
		// the want changes, the copy is pressed or a save is loaded.
		template <class Engine>
		std::size_t Refresh(Engine& a_engine, Clock::time_point a_now)
		{
			if (a_now < nextRefresh) {
				return 0;
			}
			nextRefresh = a_now + REFRESH;
			std::size_t set = 0;
			for (auto& [key, want] : wants) {
				if (a_now < want.heldUntil || want.sets >= MAX_SETS) {
					continue;
				}
				const auto open = a_engine.Open(key);
				if (!open || *open == want.open) {
					continue;
				}
				++want.sets;
				if (a_engine.SetOpen(key, want.open)) {
					++set;
				}
			}
			setTotal += set;
			return set;
		}

		[[nodiscard]] std::optional<bool> WantOf(const Key& a_key) const
		{
			const auto it = wants.find(a_key);
			return it != wants.end() ? std::optional{ it->second.open } : std::nullopt;
		}
		[[nodiscard]] std::size_t   Size() const { return wants.size(); }
		[[nodiscard]] std::uint64_t SetTotal() const { return setTotal; }
		[[nodiscard]] std::uint64_t Dropped() const { return dropped; }

	private:
		struct Want
		{
			bool              open = false;
			std::uint8_t      sets = 0;
			Clock::time_point heldUntil{};
		};

		std::map<Key, Want> wants;
		Clock::time_point   nextRefresh{};
		std::uint64_t       setTotal = 0;
		std::uint64_t       dropped = 0;
	};
}
