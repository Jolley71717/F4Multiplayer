#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <optional>
#include <vector>

// What an explosion's own enchantment (its poison, its radiation) does to our player, when the explosion went off in a
// friend's game alone and struck our stand-in there. The hit is made real here (game/RealHits.h) and brings only the
// damage. A shot's effects come by our copy's own replayed shot, but this explosion has no copy here, so nothing brings
// its enchantment: it is cast once with the hit.
//
// Cast beside an explosion that went off here as well, it would come twice, so both games have to know better:
//   - the friend's game names the explosion (PlayerHit::blast) only when its own record of that very one says it was kept
//     there alone (RemoteEdits::KeptAlone). Not found, or found only by where it was: not named, and nothing is cast.
//   - ours waits HOLD, and casts nothing if an explosion of that kind is about our player at any time until then, or if
//     that can't be looked at. It should never be: a copy's shots that may go off are held (WeaponFire).
// Once for each explosion, however often it is reported. A friend's own hit is never made real and never comes here.
// Free of the game (tests/BlastCastsTests.cpp). Main thread.
class BlastCasts
{
public:
	using Clock = std::chrono::steady_clock;
	// How long our own copy of the blast may come after the message (of the world's time: GameClock).
	static constexpr auto        HOLD = std::chrono::seconds(1);
	// How long a cast is remembered: well past a repeated message, before the game gives the reference's id to another.
	static constexpr auto        REMEMBERED = std::chrono::seconds(10);
	static constexpr auto        LATE_LOOK = std::chrono::milliseconds(250);
	static constexpr std::size_t MAX = 64;

	struct Cast
	{
		std::uint32_t reporter = 0;  // the player whose game it went off in
		std::uint32_t blast = 0;     // the explosion there (PlayerHit::blast), 0: not known to be kept there
		std::uint32_t base = 0;      // the explosion's base form
		std::uint32_t attacker = 0;  // the NPC that set it off, the session's id
		std::uint32_t weapon = 0;
	};

	// A hit by an explosion was made real on our player: its cast is held, or not wanted (false).
	bool Hear(const Cast& a_cast, Clock::time_point a_now)
	{
		std::erase_if(entries, [&](const Entry& a_entry) { return a_now - a_entry.heard >= REMEMBERED; });
		if (a_cast.blast == 0 || a_cast.base == 0 || entries.size() >= MAX ||
			std::ranges::any_of(entries, [&](const Entry& a_entry) { return a_entry.cast.reporter == a_cast.reporter && a_entry.cast.blast == a_cast.blast; })) {
			return false;
		}
		entries.push_back({ a_cast, a_now, true, false });
		return true;
	}

	// The casts to make now. a_here(base): whether an explosion of that base is about our player, nothing when that can't
	// be told. Every frame, so one that shows up while a cast is held is seen.
	template <class Here>
	std::vector<Cast> Due(Clock::time_point a_now, Here&& a_here)
	{
		std::vector<Cast> due;
		for (auto& entry : entries) {
			if (!entry.held) {
				continue;
			}
			const std::optional<bool> here = a_here(entry.cast.base);
			if (!here || *here) {
				entry.held = false;
				++dropped;
			} else if (a_now - entry.heard >= HOLD) {
				entry.held = false;
				entry.made = true;
				due.push_back(entry.cast);
			}
		}
		return due;
	}

	// The casts made whose kind of explosion turned up here after all, each told once: our copy of it may have come later
	// than HOLD, and then its effect came twice. For the log only. Looked at every LATE_LOOK until a cast is forgotten.
	template <class Here>
	std::vector<Cast> Late(Clock::time_point a_now, Here&& a_here)
	{
		std::vector<Cast> late;
		if (a_now - lateLooked < LATE_LOOK) {
			return late;
		}
		lateLooked = a_now;
		for (auto& entry : entries) {
			if (entry.made && a_now - entry.heard < REMEMBERED && a_here(entry.cast.base).value_or(false)) {
				entry.made = false;
				late.push_back(entry.cast);
			}
		}
		return late;
	}

	[[nodiscard]] std::uint32_t Dropped() const { return dropped; }
	void Clear() { entries.clear(); }

private:
	struct Entry
	{
		Cast              cast;
		Clock::time_point heard{};
		bool              held = false;
		bool              made = false;  // handed out, and none of its kind seen here since
	};

	std::vector<Entry> entries;
	Clock::time_point  lateLooked{};
	std::uint32_t      dropped = 0;
};
