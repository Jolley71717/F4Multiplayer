#pragma once

#include "Protocol.h"
#include "game/DrawMatch.h"
#include "game/StandInGear.h"
#include "oldgame/OldGameRules.h"

#include <optional>
#include <vector>

// What friends wear and hold on old Fallout 4. The rules are the current game's (game/StandInGear.h, game/DrawMatch.h), and
// so is the code that reads an inventory and dresses a stand-in (game/Equipment.cpp, by its engine-only way in). Off, with a
// reason in the log, unless every address it needs is there (oldgame/Parts.h). Main thread, between frames.
//
// Left out here: grenades and mines, which need a throw to be of use, and power armor with its frame.
namespace OldGame::Gear
{
	using Clock = StandInGear::Clock;

	// One friend's: what they reported, and what their stand-in was last told.
	struct Worn
	{
		StandInGear::Gear gear;
		DrawMatch::Track  draw;
		bool              redraw = false;  // its gun changed: put away and drawn again
		Clock::time_point drawFrom{};      // no draw before then, while an equip lands
		OldGameRules::GearHold hold;       // its 3D is held each frame meanwhile (OldGame.cpp)
	};

	// Our player's gear when it is another than a_told, for the others. Only read, never changed.
	std::optional<Protocol::Equipment> News(const std::optional<Protocol::Equipment>& a_told);

	// A new stand-in was placed for them.
	void Placed(Worn& a_worn);

	// One frame: what goes on it now, and its weapon out or away as theirs is.
	void Frame(RE::Actor& a_standIn, Worn& a_worn, bool a_weaponOut, Clock::time_point a_now);

	// Before a load: what was known of the world's actors goes with them.
	void BeforeLoad();
}
