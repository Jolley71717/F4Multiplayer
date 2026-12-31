#pragma once

#include "game/TeleportRules.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

// When our player has dropped out of the world, and what to do about it, kept free of the game so it can be tested
// (PlayerOutOfWorld.cpp does what this answers).
//
// Each frame the game asks of every moving reference in the attached cells whether the cell at its position is still its
// own (+2D19B0, ID 2192054, through +4E5870, ID 2200555). One whose cell changed is moved over (+514F80, ID 2201149), and
// when there is no cell at its position it loses its 3D and its cell. Nothing there checks the position first, and a
// player with no cell isn't in an attached one, so no later frame looks at them again: they stay nowhere while the game
// goes on (seen once in a long walk; what made it happen is not known). So the last good spot is remembered, and a player
// who stays out with nothing moving them is taken back to it by the game's own travel.
namespace PlayerOutOfWorld
{
	using Clock = std::chrono::steady_clock;
	using namespace std::chrono_literals;

	inline constexpr auto        OUT_FOR = 2s;      // out for this long, with nothing moving them: taken back
	inline constexpr auto        TRY_AGAIN = 10s;   // still or again out this long after a try has ended: the next one
	inline constexpr auto        SETTLED = 30s;     // back for this long: the next time out is a new one
	inline constexpr std::uint32_t MOST_TRIES = 2;  // then no more, so a spot that throws them out again is no loop

	// A spot in the world, its space as in states: (interior cell, 0) or (0, worldspace).
	struct Spot
	{
		std::uint32_t cell = 0;
		std::uint32_t worldspace = 0;
		float         x = 0.0f;
		float         y = 0.0f;
		float         z = 0.0f;
	};

	// What a frame shows of our player's place.
	struct Seen
	{
		bool hasCell = false;
		bool attached = false;  // the cell is attached (its references are in the running world)
		int  cellX = 0;         // an exterior cell's own grid
		int  cellY = 0;
		Spot at;
	};

	enum class Place : std::uint8_t
	{
		kGood,     // in an attached cell, at a position in it
		kBetween,  // in a cell that is loading, or at a border the game has yet to move them over: neither good nor out
		kOut,      // in no cell, at no position, or in a cell that isn't loaded and isn't the one they stand in
	};

	inline bool Finite(const Spot& a_at)
	{
		return std::isfinite(a_at.x) && std::isfinite(a_at.y) && std::isfinite(a_at.z);
	}

	// The last of kOut is a position that is no number too: the game takes it for the grid's 0, 0, and moves the player to
	// that cell when it happens to be made.
	inline Place PlaceOf(const Seen& a_seen)
	{
		if (!a_seen.hasCell || !Finite(a_seen.at)) {
			return Place::kOut;
		}
		const auto on = [](float a_coord, int a_cell) {
			const float low = static_cast<float>(a_cell) * TeleportRules::CELL_SIZE;
			return a_coord >= low && a_coord < low + TeleportRules::CELL_SIZE;
		};
		const bool inIt = a_seen.at.cell != 0 || (on(a_seen.at.x, a_seen.cellX) && on(a_seen.at.y, a_seen.cellY));
		if (a_seen.attached) {
			return inIt ? Place::kGood : Place::kBetween;
		}
		return inIt ? Place::kBetween : Place::kOut;
	}

	enum class Step : std::uint8_t
	{
		kNone,
		kTakeBack,  // take them back to Kept()
		kBack,      // they are back in the world after a try
		kNoSpot,    // out, and no good spot is known: nothing to do
		kGiveUp,    // the tries didn't take: no more
	};

	class Watch
	{
	public:
		// A save was loaded, or the session ended: what was known is of another world.
		void Forget() { *this = {}; }

		// A frame. a_travels: the game or we are moving the player (a queued move, a teleport on its way). a_held: a load, a
		// menu or their death, whose own end brings them back. Asked only when out.
		template <class Held>
		Step Frame(Clock::time_point a_now, const Seen& a_seen, bool a_travels, Held&& a_held)
		{
			const auto place = PlaceOf(a_seen);
			if (a_travels) {
				outSince.reset();
				backSince.reset();
				if (tries == 0) {
					spot.reset();  // they leave it for another place. Our own way back keeps it for the second try
				}
				return Step::kNone;
			}
			if (place != Place::kOut) {
				outSince.reset();
				return place == Place::kGood ? Good(a_now, a_seen.at) : Step::kNone;
			}
			backSince.reset();
			if (a_held()) {
				outSince.reset();
				return Step::kNone;
			}
			if (!outSince) {
				outSince = a_now;
			}
			if (stopped || a_now - *outSince < (tries == 0 ? OUT_FOR : TRY_AGAIN)) {
				return Step::kNone;
			}
			if (!spot || tries == MOST_TRIES) {
				stopped = true;
				return spot ? Step::kGiveUp : Step::kNoSpot;
			}
			++tries;
			outSince.reset();
			return Step::kTakeBack;
		}

		[[nodiscard]] const std::optional<Spot>& Kept() const { return spot; }
		[[nodiscard]] std::uint32_t              Tries() const { return tries; }

	private:
		Step Good(Clock::time_point a_now, const Spot& a_at)
		{
			spot = a_at;
			if (tries == 0) {
				stopped = false;
				return Step::kNone;
			}
			if (!backSince) {
				backSince = a_now;
				return Step::kBack;
			}
			if (a_now - *backSince >= SETTLED) {
				tries = 0;
				stopped = false;
				backSince.reset();
			}
			return Step::kNone;
		}

		std::optional<Spot>              spot;
		std::optional<Clock::time_point> outSince;
		std::optional<Clock::time_point> backSince;
		std::uint32_t                    tries = 0;
		bool                             stopped = false;
	};

	// ---- in the game (PlayerOutOfWorld.cpp, the main thread's alone) ----

	// Every frame. Out of a session nothing is watched.
	void Frame(Clock::time_point a_now, bool a_inSession);
	// A save was loaded.
	void Forget();
	// For net status.
	[[nodiscard]] std::string Describe();
	// The dev command breakpos: our player's position made no number ("nan") or far beyond any cell ("far"), once, as the
	// fault this is for would leave it.
	std::string BreakPosition(std::string_view a_how);
}
