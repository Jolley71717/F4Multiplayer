#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <string_view>
#include <unordered_map>

// A logged look at the actors of a few quests whose actors went missing for one player, so the next player's log says
// what became of them: GitHub #865, Ada and her caravan's robots gone from the campsite where Automatron's Mechanical
// Menace starts (0.29.6), the dead caravan hands there. Each second, while a watched quest runs, each of its reference
// aliases is read (and a few references the quest's story puts there besides, which no alias holds), and judged: fine,
// not loaded, empty, deleted, disabled, or with no 3D while its cell is loaded. A change that holds for STEADY looks is
// logged with what our own mod last did to it (OurActs) and who runs it in a session. A watched quest's running and
// stage are logged as they change, with our own last act on it. A line per change, never per frame: SLOT_LINES per
// alias and MINUTE_LINES a minute in all. The table is the rule; the game's side is QuestWatch.cpp. Kept free of the
// game so it can be tested (tests/QuestWatchTests.cpp).
namespace QuestWatch
{
	using Clock = std::chrono::steady_clock;

	// A reference the quest's story puts on the scene that no alias of it holds (or that its alias may let go of).
	struct Extra
	{
		std::uint32_t    id = 0;  // in its file (the row's)
		std::string_view label;
	};

	inline constexpr std::size_t EXTRAS = 6;

	// A watched quest, by its file and its form ID in that file.
	struct Watched
	{
		std::string_view              file;
		std::uint32_t                 quest = 0;
		std::string_view              edid;
		std::array<Extra, EXTRAS>     extras{};
	};

	// The quests watched. Read from DLCRobot.esm (tools/questscan.cs' GearScan.Quests): DLC01MQ01 (Mechanical Menace)
	// holds Ada in its alias 77; its stage 2100 starts DLC01MQ01Caravan, whose aliases hold Ada (0), Porter (1), Hurtz (2)
	// and the Mechanist's bots (3) and whose stage 10 enables Ada and the caravan's enable marker, the parent of Porter,
	// Hurtz, Turing and the dead hands (tools/rig/repro/automatron-caravan.sh). The references are watched beside
	// DLC01MQ01's aliases, so they are read whether or not the caravan's quest ever ran; the dead hand is the control (the
	// report has the dead humans there).
	inline constexpr std::array WATCHED{
		Watched{ "DLCRobot.esm", 0x000806, "DLC01MQ01",
			{ Extra{ 0x00FF12, "Ada" }, Extra{ 0x00FF83, "Porter" }, Extra{ 0x00FF0F, "Hurtz" }, Extra{ 0x00FF0B, "Turing" }, Extra{ 0x00FF09, "a dead caravan hand" } } },
		Watched{ "DLCRobot.esm", 0x00FF87, "DLC01MQ01Caravan", {} },
	};

	// What an alias's or a reference's actor is, as read.
	enum class State : std::uint8_t
	{
		kFine,      // there, on, with its 3D
		kAway,      // there and on, its cell not loaded: nothing to judge
		kEmpty,     // the alias holds nothing (or the reference isn't there)
		kDeleted,
		kDisabled,
		kNo3D,      // on, its cell loaded, no 3D
	};

	constexpr std::string_view Name(State a_state)
	{
		switch (a_state) {
		case State::kFine:
			return "fine";
		case State::kAway:
			return "not loaded";
		case State::kEmpty:
			return "empty";
		case State::kDeleted:
			return "deleted";
		case State::kDisabled:
			return "disabled";
		case State::kNo3D:
			return "no 3D in a loaded cell";
		}
		return "?";
	}

	// Gone from the player's sight where the story wants it.
	constexpr bool Missing(State a_state)
	{
		return a_state == State::kEmpty || a_state == State::kDeleted || a_state == State::kDisabled || a_state == State::kNo3D;
	}

	struct Facts
	{
		bool filled = false;        // the alias holds a reference (an extra: it is there)
		bool deleted = false;
		bool disabled = false;
		bool has3D = false;
		bool cellAttached = false;  // its cell is loaded (attached) in our game
	};

	constexpr State Judge(const Facts& a_facts)
	{
		if (!a_facts.filled) {
			return State::kEmpty;
		}
		if (a_facts.deleted) {
			return State::kDeleted;
		}
		if (a_facts.disabled) {
			return State::kDisabled;
		}
		if (a_facts.has3D) {
			return State::kFine;
		}
		return a_facts.cellAttached ? State::kNo3D : State::kAway;
	}

	// How often the watched quests are read.
	inline constexpr auto SCAN_EVERY = std::chrono::seconds{ 1 };
	// Looks a new reading must hold before it is logged: an actor just switched on has no 3D for a frame or two, and a
	// HavokGuard reset is off for a moment.
	inline constexpr int STEADY = 2;
	// Lines one alias (or the quest's own) may log until the next load: its last says it goes quiet.
	inline constexpr int SLOT_LINES = 12;
	// Lines a minute, all slots together; a change held back by it is logged when there is room again (if it still holds).
	inline constexpr std::size_t MINUTE_LINES = 30;

	// What a slot read: an actor's State and its reference, or a quest's running and stage.
	struct Reading
	{
		std::uint32_t a = 0;
		std::uint32_t b = 0;

		constexpr bool operator==(const Reading&) const = default;
	};

	constexpr Reading ReadingOf(State a_state, std::uint32_t a_ref)
	{
		return { static_cast<std::uint32_t>(a_state), a_ref };
	}

	constexpr Reading QuestReading(bool a_running, std::uint32_t a_stage)
	{
		return { a_running ? 1u : 0u, a_stage };
	}

	// A slot's key: the quest (its form ID in our game) and the alias's ID, an extra's index past EXTRA_SLOT, or QUEST_SLOT.
	inline constexpr std::uint32_t EXTRA_SLOT = 0x10000;
	inline constexpr std::uint32_t QUEST_SLOT = 0xFFFFFFFF;

	constexpr std::uint64_t KeyOf(std::uint32_t a_quest, std::uint32_t a_slot)
	{
		return (static_cast<std::uint64_t>(a_quest) << 32) | a_slot;
	}

	enum class Say : std::uint8_t
	{
		kNothing,
		kLog,
		kLogLast,  // logged, and the slot's last until the next load
	};

	class Book
	{
	public:
		// One look at a slot. kLog (or kLogLast) when its reading changed from the one logged last and held for STEADY looks,
		// with room in the minute's lines and the slot's.
		Say Look(std::uint64_t a_key, const Reading& a_reading, Clock::time_point a_now)
		{
			auto& slot = slots[a_key];
			if (slot.logged && *slot.logged == a_reading) {
				slot.seenFor = 0;
				return Say::kNothing;
			}
			if (slot.seenFor > 0 && slot.seen == a_reading) {
				++slot.seenFor;
			} else {
				slot.seen = a_reading;
				slot.seenFor = 1;
			}
			if (slot.seenFor < STEADY || slot.lines >= SLOT_LINES) {
				return Say::kNothing;
			}
			while (!recent.empty() && a_now - recent.front() >= std::chrono::minutes{ 1 }) {
				recent.pop_front();
			}
			if (recent.size() >= MINUTE_LINES) {
				++heldBack;
				return Say::kNothing;  // looked at again next time, while it still holds
			}
			recent.push_back(a_now);
			slot.logged = a_reading;
			slot.seenFor = 0;
			++logged;
			return ++slot.lines >= SLOT_LINES ? Say::kLogLast : Say::kLog;
		}

		// A load or a new game: every slot logs afresh.
		void Forget()
		{
			slots.clear();
		}

		[[nodiscard]] std::size_t Slots() const { return slots.size(); }
		[[nodiscard]] std::uint32_t Logged() const { return logged; }
		[[nodiscard]] std::uint32_t HeldBack() const { return heldBack; }

	private:
		struct Slot
		{
			std::optional<Reading> logged;  // the reading logged last (none yet)
			Reading                seen{};   // the reading of the last looks, held seenFor looks
			int                    seenFor = 0;
			int                    lines = 0;
		};

		std::unordered_map<std::uint64_t, Slot> slots;
		std::deque<Clock::time_point>          recent;  // the lines of the last minute
		std::uint32_t                           logged = 0;
		std::uint32_t                           heldBack = 0;
	};

	// The game's side (QuestWatch.cpp), main thread. Once a frame: every SCAN_EVERY in the world, the watched quests that
	// run are read and their changes logged. In a session or out of one.
	void Frame();

	// After a load or a new game: every slot logs afresh (what the loaded world has is news).
	void OnGameLoaded();
}
