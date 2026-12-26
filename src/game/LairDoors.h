#pragma once

#include "Protocol.h"
#include "game/ScriptNames.h"

#include <chrono>
#include <cstdint>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <utility>

// The Mechanist's lair doors (Automatron), which only a player's robot opens, shared with everyone in the session.
//
// The lair's 84 doors are moved by their door controls, activators run by DLC01_MechanistDoorControlScript. A robot with
// the quest's M-SAT part scans the control in a scene of DLC01MasterQuest, the scene calls the control's script, and the
// script goes green and opens its doors. All of that ran only in the game of the player whose robot it was. The lair's
// quest (DLC01Lair) is each game's own with sQuests = story, a press by a friend's stand-in does nothing (the script
// answers only the player and an actor with the part), and the doors were left out of SharedGates, as a door set from
// outside would disagree with its control. So every player needed a robot of their own, or stood before a shut door.
//
// What is shared is the control, not its doors: that it is open. The friend's game asks its own control to go green, so
// its lights, its doors, their collision and the stages it sets all come from the game's own script, and the control and
// its doors agree. It travels as a reference's state (Protocol::RefState, no new message, the server's table and a
// joiner's world state as a door's). A game of an older build reads no open state of a control and ignores it.
//
// Only the opening is said, never the shutting (as BlockerShare's walls). The lair shuts every control as its player
// steps into the boss room and opens them all at the end. Shut from another game, that would lock a friend who is still
// on the way out of the fight. So a control that shuts is said to nobody, and the session keeps it as open. A game whose
// own lair shut its controls and never got to its end opens them when the story says the lockdown is over
// (EndedElsewhere).
//
// Each lair door system has two controls. The first in the link chain runs the script for both, the second only passes on
// what happens to it and never leaves its first state. Only the first is read, told by the link to the second that the
// script holds while its cell is loaded.
//
// Kept free of the game so the rules can be tested (tests/LairDoorsTests.cpp).
namespace LairDoors
{
	using Clock = std::chrono::steady_clock;

	// The control's base (every lair control is one, a mod's too if it places the game's own) and the script on it.
	inline constexpr std::string_view PLUGIN = "DLCRobot.esm";
	inline constexpr std::uint32_t    CONTROL_BASE = 0x003E05;  // DLC01MechDoorControl01
	inline constexpr std::string_view SCRIPT = "DLC01:DLC01_MechanistDoorControlScript";

	// The lair's own quest, and the story quest it moves on.
	inline constexpr std::uint32_t LAIR_QUEST = 0x0008BB;   // DLC01Lair
	inline constexpr std::uint32_t STORY_QUEST = 0x0010F5;  // DLC01MQ05, Restoring Order
	inline constexpr std::uint16_t LAIR_ENTERED = 101;      // set by the entrance's control once its doors are open
	inline constexpr std::uint16_t LAIR_SEALED = 1050;      // the player is in the boss room: every control goes red
	inline constexpr std::uint16_t LAIR_POWER_OUT = 1300;   // the power fails: every control goes dark
	inline constexpr std::uint16_t LAIR_RELEASED = 2000;    // the lockdown ends: every control goes green
	inline constexpr std::uint16_t STORY_RELEASED = 1000;   // set by the lair's 2000

	// What a control's script says of it.
	enum class State
	{
		kUnread,  // no script to read, or not the control that runs the doors, or its cell's load hasn't reached it
		kMoving,  // on its way to another state: it takes no other until it is there
		kShut,    // red, or dark
		kTrying,  // blinking: asked to open, it tries every second until nobody fights near it
		kOpen,    // green, its doors open
	};

	// a_state: the script's state. a_runsDoors: it holds the link to the second control.
	constexpr State StateOf(std::string_view a_state, bool a_runsDoors)
	{
		if (!a_runsDoors) {
			return State::kUnread;
		}
		if (ScriptNames::Same(a_state, "GreenOn")) {
			return State::kOpen;
		}
		if (ScriptNames::Same(a_state, "RedBlinking")) {
			return State::kTrying;
		}
		if (ScriptNames::Same(a_state, "RedOn") || ScriptNames::Same(a_state, "RedOff")) {
			return State::kShut;
		}
		return State::kMoving;
	}

	// How far from a control its opener may stand. The lair is one cell with its controls up to 7400 units apart, and a
	// player whose robot opened one may have gone on by the time the friend's game hears it.
	inline constexpr float REACH = 16384.0f;
	inline constexpr float REPORT_REACH = 15000.0f;  // a little less, for where the friend last saw us

	// Where our game's two quests stand.
	struct Quests
	{
		bool lairRuns = false;
		bool lairEntered = false;    // LAIR_ENTERED done
		bool lairSealed = false;     // LAIR_SEALED or LAIR_POWER_OUT done
		bool lairReleased = false;   // LAIR_RELEASED done
		bool storyStarted = false;   // DLC01MQ05 runs, or has a stage done
		bool storyReleased = false;  // STORY_RELEASED done, by our lair's end or a friend's
	};

	// Our player is in the boss fight, its doors sealed by our own lair.
	constexpr bool Sealed(const Quests& a_quests)
	{
		return a_quests.lairSealed && !a_quests.lairReleased && !a_quests.storyReleased;
	}

	// The lockdown has ended in a friend's game and the story says so here, while our own lair sealed us in and never got
	// to its end. Every control of ours is to open, as our lair's end would have had it.
	constexpr bool EndedElsewhere(const Quests& a_quests)
	{
		return a_quests.lairSealed && !a_quests.lairReleased && a_quests.storyReleased;
	}

	enum class Step
	{
		kDone,  // it is open here
		kWait,  // not now, asked again later
		kOpen,  // ask the control to go green
	};

	enum class Why
	{
		kNone,
		kNotReady,  // not loaded long enough, or not to be read
		kMoving,
		kSealed,    // our own boss fight has the doors shut
		kStory,     // it would set stages of a story our game hasn't begun
		kAsked,     // asked a moment ago
	};

	struct Ruling
	{
		Step step;
		Why  why = Why::kNone;

		constexpr bool operator==(const Ruling&) const = default;
	};

	// How long a control is given to go green before it is asked again. Its scan, its beeps and its doors take about six.
	inline constexpr auto ASK_AGAIN = std::chrono::seconds(15);

	// What to do here with a control that is open in a friend's game. a_settled: loaded, and our player in the world, long
	// enough for its own load to have run (SharedGates::Settled). a_setsStages: going green sets quest stages (the
	// entrance's alone does). Set on a quest that doesn't run, a stage would start it there.
	constexpr Ruling Decide(State a_state, bool a_settled, bool a_setsStages, const Quests& a_quests, std::optional<Clock::time_point> a_askedAt, Clock::time_point a_now)
	{
		if (!a_settled || a_state == State::kUnread) {
			return { Step::kWait, Why::kNotReady };
		}
		if (a_state == State::kOpen) {
			return { Step::kDone };
		}
		if (a_state == State::kMoving) {
			return { Step::kWait, Why::kMoving };
		}
		if (Sealed(a_quests)) {
			return { Step::kWait, Why::kSealed };
		}
		if (a_setsStages && !a_quests.lairEntered && !(a_quests.lairRuns && a_quests.storyStarted)) {
			return { Step::kWait, Why::kStory };
		}
		if (a_askedAt && a_now - *a_askedAt < ASK_AGAIN) {
			return { Step::kWait, Why::kAsked };
		}
		return { Step::kOpen };
	}

	// What has been said of each control, and asked of ours.
	class Book
	{
	public:
		// One look at a control of ours: whether its being open is to be said. It is once a session, also if it was open as
		// we first saw it (a save from before this was shared, or a session joined later). a_pending: a friend's word that
		// it is open waits to be applied here, so its opening is theirs.
		[[nodiscard]] bool News(std::uint32_t a_ref, State a_state, bool a_pending)
		{
			return a_state == State::kOpen && !a_pending && !entries[a_ref].told;
		}

		// The session has it as open now, from us or from a friend whose word we took.
		void Told(std::uint32_t a_ref) { entries[a_ref] = { .told = true }; }

		void Asked(std::uint32_t a_ref, Clock::time_point a_now) { entries[a_ref].askedAt = a_now; }

		[[nodiscard]] std::optional<Clock::time_point> AskedAt(std::uint32_t a_ref) const
		{
			const auto it = entries.find(a_ref);
			return it != entries.end() ? it->second.askedAt : std::nullopt;
		}

		// Whether this is a new reason to wait, worth a line in the log.
		bool NewWait(std::uint32_t a_ref, Why a_why)
		{
			return std::exchange(entries[a_ref].why, a_why) != a_why;
		}

		// A session begins, or begins again after a lost link: what was said before may never have reached its server.
		void OnWelcome()
		{
			for (auto& [ref, entry] : entries) {
				entry.told = false;
			}
		}

		void Clear() { entries.clear(); }

	private:
		struct Entry
		{
			bool                             told = false;
			std::optional<Clock::time_point> askedAt;
			Why                              why = Why::kNone;
		};
		std::unordered_map<std::uint32_t, Entry> entries;
	};
}
