#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>

// Keeps a looping animation clip of no length from freezing the game (the rig's hang of 2026-12-31: a job thread at
// +14B9E7D for good, the main thread waiting for it).
//
// The game blends clips in step by matching each one's time to the leading one's sync points (+14B9D00, ID 2261200, called by
// +14B9B30, ID 2261199, alone). A looping clip's new time is brought into its length by two loops: `while (length < time) time -=
// length` when the leading clip is past its last sync point, and `do time += length while (time < 0)` when it is before its first.
// Neither ends on a length of 0, and a time that isn't finite never comes into any length. A clip has the length 0 when it plays
// at the speed 0 (+14AFB80, ID 2261066). One of the matching's two callers leaves such a clip out (+14811A0, ID 2260489), the other
// doesn't (+1562DC0, ID 2263178).
//
// Before the engine's function runs, Stuck says whether one of the loops would be entered and never end; then the time is set as the
// engine sets it there for a clip that doesn't loop: its end, or 0. Everything else is the engine's.
//
// Kept free of the game so it can be tested (tests/ClipSyncTests.cpp); HavokGuard.cpp is its hook.
namespace ClipSync
{
	// What the engine knows of a clip being matched (its hkbGeneratorSyncInfo, as far as the matching reads it).
	struct Info
	{
		std::byte    points[0x80];  // up to sixteen sync points: an event and a time
		float        length;        // 080 0: it isn't matched
		float        time;          // 084
		float        speed;         // 088
		std::int8_t  pointCount;    // 08C
		bool         loops;         // 08D
		std::byte    pad08E[2];     // 08E
		std::int32_t startPoint;    // 090 the sync point before its time; OPEN: none
		float        start;         // 094 ... and when that is
		std::int32_t endPoint;      // 098 the sync point after its time; OPEN: none
		float        end;           // 09C
		float        part;          // 0A0 how far it is between the two
		float        rate;          // 0A4
	};
	static_assert(sizeof(Info) == 0xA8);
	static_assert(offsetof(Info, length) == 0x80);
	static_assert(offsetof(Info, loops) == 0x8D);
	static_assert(offsetof(Info, startPoint) == 0x90);
	static_assert(offsetof(Info, end) == 0x9C);

	inline constexpr std::int32_t OPEN = -2;
	// More rounds than any real pair of clips takes: with this many the loop is as good as endless (a float's step can be too small to
	// change the time at all).
	inline constexpr float MAX_ROUNDS = 100000.0f;

	// Whether a loop that moves a time by a_length until it has gone a_way (above 0) ends.
	[[nodiscard]] inline bool Ends(float a_way, float a_length)
	{
		return a_length > 0.0f && std::isfinite(a_length) && a_way / a_length <= MAX_ROUNDS;  // false for a way that isn't finite too
	}

	// The time to give a_clip instead of the engine's matching it to a_leader, when that would never end; none: the engine may.
	// The conditions are the engine's own, in its order (+14B9D00). A time that isn't a number counts as below 0 there (an
	// unordered comiss sets the carry), so it goes round the second loop for ever and never into the first.
	[[nodiscard]] inline std::optional<float> Stuck(const Info& a_clip, const Info& a_leader)
	{
		if ((a_clip.startPoint == OPEN && a_clip.endPoint == OPEN) || !a_clip.loops) {
			return std::nullopt;
		}
		if (a_leader.end < a_leader.time || !(a_leader.time >= a_leader.start)) {
			return std::nullopt;  // the leader's time is found between its points instead: no loop there
		}
		if (a_leader.endPoint == OPEN) {
			const auto time = (a_leader.time - a_leader.start) + a_clip.start;
			if (a_clip.end < time && a_clip.length < time && !Ends(time, a_clip.length)) {
				return a_clip.end;
			}
		} else if (a_leader.startPoint == OPEN) {
			const auto time = a_clip.end - (a_leader.end - a_leader.time);
			if (!(time >= 0.0f) && !Ends(-time, a_clip.length)) {
				return 0.0f;
			}
		}
		return std::nullopt;
	}
}
