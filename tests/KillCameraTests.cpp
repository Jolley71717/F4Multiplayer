#include "Test.h"

#include "game/KillCamera.h"

TEST("kill camera: off in a session by the player's switch, and the game's own settings are back after it or once it is on")
{
	using KillCamera::Settings;
	constexpr Settings   GAME{ false, true };  // the game's own: kill cameras outside VATS and at our death
	constexpr Settings   NONE{ true, false };
	KillCamera::Switches switches;
	Settings             now = GAME;
	int                  changes = 0;
	const auto           frame = [&](bool a_on, bool a_session) {
		if (const auto set = switches.Update(a_on, a_session, now)) {
			now = *set;
			++changes;
		}
	};
	// On (the default), or off but playing alone: nothing is touched.
	frame(true, false);
	frame(true, true);
	frame(false, false);
	CHECK(now == GAME);
	CHECK(changes == 0);
	// Off in a session: both held, set once, and set again if the game's own is read anew.
	frame(false, true);
	frame(false, true);
	CHECK(now == NONE);
	CHECK(changes == 1);
	now = GAME;
	frame(false, true);
	CHECK(now == NONE);
	// The session over.
	frame(false, false);
	CHECK(now == GAME);
	// Turned on again in the middle of a session.
	frame(false, true);
	CHECK(now == NONE);
	frame(true, true);
	CHECK(now == GAME);

	// A player who had one of them their own way in the game's ini gets that back.
	constexpr Settings NO_DEATH{ false, false };
	now = NO_DEATH;
	frame(false, true);
	CHECK(now == NONE);
	frame(false, false);
	CHECK(now == NO_DEATH);
}
