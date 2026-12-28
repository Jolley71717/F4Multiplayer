#pragma once

#include <cmath>

// A stack overflow in the game's own code while the player sleeps or waits with the clock slowed (a mod's TimeScale of 1
// or less): the patrol package (+7376E0, ID 2211148) first asks how many seconds went by since the NPC's last update
// (+CEFF90, ID 2231540: 3600 / TimeScale for each game hour), then walks the route until they are used up. While the
// player sleeps each leg (+737E00, ID 2211150) puts the NPC straight at the next marker and queues that move, and each
// queued move holds the NPC once. A sleep step is a quarter hour: 45 s at the usual 20, 900 s at 1, 9000 s at 0.1. A
// raider on a short route was held about 950 times in one step (the rig, 2026-12-28), and the count of holds has 10 bits:
// at 1024 it reads 0, so the next let-go destroys an NPC that is still there, again and again, until the stack is full.
//
// So the seconds one update may walk are capped while the player sleeps. The NPC is then somewhat less far along its route.
namespace PatrolSleep
{
	// About one leg a second was the most seen, so this stays near a third of what the count holds. At a TimeScale of 20 it
	// is 100 minutes of game time, so an ordinary sleep's steps never reach it.
	inline constexpr float MOST_SECONDS = 300.0f;

	// The seconds to walk. A TimeScale of 0 makes the game's own answer endless or no number at all, which its loop would
	// never use up: those are capped, or nothing.
	[[nodiscard]] inline float Seconds(bool a_asleep, float a_seconds)
	{
		if (!a_asleep) {
			return a_seconds;
		}
		if (std::isnan(a_seconds)) {
			return 0.0f;
		}
		return a_seconds > MOST_SECONDS ? MOST_SECONDS : a_seconds;
	}

	// At plugin load. One trampoline stub. False, said in the log, when the call isn't where 1.11.240 has it: then the game
	// is left as it is.
	bool Install();
}
