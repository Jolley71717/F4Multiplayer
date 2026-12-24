#pragma once

#include "game/PingGestures.h"

#include <chrono>
#include <optional>
#include <utility>

// The ping key as Hotkeys reads it: whether it is down at the moment, once a frame, with no event of the game's that says
// when it went down or how long it was. So a frame that hangs between two looks must not make a hold of a tap: a key that is
// up again was down only for as long as it was seen down, and one that is down is down now. Pure, so it is unit tested.
namespace PingGestures
{
	class PolledKey
	{
	public:
		// a_down: it is down now. a_pressed: it went down since the last look, maybe up again already. a_ours: it may be taken
		// now (the game's window is in front, no menu).
		[[nodiscard]] std::optional<Touch> Look(bool a_down, bool a_pressed, bool a_ours, Clock::time_point a_now)
		{
			const bool wasDown = std::exchange(down, a_down);
			if (!a_ours) {
				key.Cancel();
				return std::nullopt;
			}
			if (a_down) {
				seen = a_now;
				if (!wasDown) {
					since = a_now;
					return key.Down(a_now);
				}
				return key.Held(a_now);
			}
			if (wasDown) {
				return key.Up(a_now, seen - since);
			}
			if (!a_pressed) {
				return std::nullopt;
			}
			// A whole tap between two looks.
			const auto second = key.Down(a_now);
			const auto tap = key.Up(a_now, Clock::duration::zero());
			return second ? second : tap;
		}

	private:
		Key               key;
		bool              down = false;
		Clock::time_point since{};  // it was first seen down
		Clock::time_point seen{};   // it was last seen down
	};
}
