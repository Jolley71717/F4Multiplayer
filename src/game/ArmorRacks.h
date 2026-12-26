#pragma once

#include <chrono>
#include <cstdint>
#include <unordered_map>

// An armor rack (the Contraptions add-on's two, or a mod's mannequin): an actor workshop mode builds, told by the keyword the
// engine's own workshop code knows such actors by. A friend's game stands an empty copy of it. What is on the rack is worn
// gear, and must never be there twice, so the copy holds nothing and nobody gets into it: its base's script, which opens the
// inventory at a press even where activation is blocked, is not started on it, a press sends that script nothing, and
// activation is blocked besides. The script also holds the rack still, which a copy then needs from us (Holds).
// No game code, so it can be tested (tests/ArmorRacksTests.cpp).
namespace ArmorRacks
{
	using Clock = std::chrono::steady_clock;

	// The engine's default object that names the keyword. Without it, or with none in it (the add-on isn't there), nothing is
	// a rack, and racks stay unshared.
	inline constexpr const char* KEYWORD_OBJECT = "WorkshopArmorRackKeyword_DO";

	// What a base's own record and race say of it.
	struct Marks
	{
		bool turret = false;
		bool robot = false;
		bool rack = false;
	};

	enum class Asked : std::uint8_t
	{
		kPieces,   // anything workshop mode builds of an actor
		kTurrets,  // a turret alone: handed over, moved, stored and scrapped as any piece. A robot or a rack stays its builder's own.
		kRacks,
	};

	[[nodiscard]] constexpr bool Says(const Marks& a_marks, Asked a_asked)
	{
		switch (a_asked) {
		case Asked::kPieces:
			return a_marks.turret || a_marks.robot || a_marks.rack;
		case Asked::kTurrets:
			return a_marks.turret;
		case Asked::kRacks:
			return a_marks.rack && !a_marks.turret && !a_marks.robot;
		}
		return false;
	}

	// Whether nobody gets into it here, whatever way was found: a press isn't sent to its scripts, and an item menu opened on
	// it all the same moves nothing in or out. Our copy of a friend's rack; our own opens as ever.
	[[nodiscard]] constexpr bool Shut(bool a_copy, bool a_rack) { return a_copy && a_rack; }

	// Our copies of racks, held still and shut each time one comes into the world: a reference made again with its cell is a new
	// one, which only its ID and its record's flags tie to the last.
	class Holds
	{
	public:
		static constexpr auto AGAIN = std::chrono::seconds(2);  // the calls run on the VM's threads, some frames later
		static constexpr int  TRIES = 15;

		struct Now
		{
			std::uint32_t handle = 0;
			bool          drawn = false;  // it has its 3D: the calls need the actor in the world
			bool          shut = false;   // its activation reads as blocked
		};

		// Whether to hold it (again) now.
		[[nodiscard]] bool Due(std::uint32_t a_id, const Now& a_now, Clock::time_point a_at)
		{
			if (!a_now.drawn || a_now.handle == 0) {
				return false;
			}
			auto& held = copies[a_id];
			if (held.handle != a_now.handle) {
				held = { a_now.handle, a_at, 1 };
				return true;  // also one that reads shut: its record keeps that, not that it stands still
			}
			if (a_now.shut || held.tries >= TRIES || a_at - held.at < AGAIN) {
				return false;
			}
			held.at = a_at;
			++held.tries;
			return true;
		}

		// One not shut after every try: to be said once, by the caller, as the last one is made.
		[[nodiscard]] bool LastTry(std::uint32_t a_id) const
		{
			const auto it = copies.find(a_id);
			return it != copies.end() && it->second.tries == TRIES;
		}

		// Keeps only those a_still(id) says are still copies.
		template <class Still>
		void Keep(Still a_still)
		{
			std::erase_if(copies, [&](const auto& a_copy) { return !a_still(a_copy.first); });
		}

		void                      Clear() { copies.clear(); }
		[[nodiscard]] std::size_t Size() const { return copies.size(); }

	private:
		struct Held
		{
			std::uint32_t     handle = 0;
			Clock::time_point at{};
			int               tries = 0;
		};
		std::unordered_map<std::uint32_t, Held> copies;
	};
}
