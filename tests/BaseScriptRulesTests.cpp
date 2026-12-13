// Which copies of a workshop piece start their scripts, from the scripts its base carries in its data
// (src/game/BaseScriptRules.h): only a copy whose base carries nothing but the settlement's bookkeeping script is made
// with none started; a trap, a weapon rack, a door, a gate or a mod's scripted piece starts its own as before.

#include "Test.h"

#include "game/BaseScriptRules.h"

#include <array>
#include <string_view>
#include <vector>

using namespace std::string_view_literals;

TEST("base scripts: a copy of a piece with only the bookkeeping script starts no scripts")
{
	using BaseScriptRules::OnlyBookkeeping;
	// A bed, a crop, a pump: the bookkeeping script alone, in any case the game's files spell it.
	CHECK(OnlyBookkeeping(std::array{ "WorkshopObjectScript"sv }));
	CHECK(OnlyBookkeeping(std::array{ "workshopobjectscript"sv }));
	CHECK(OnlyBookkeeping(std::vector<std::string_view>{ "WorkshopObjectScript"sv, "WORKSHOPOBJECTSCRIPT"sv }));
}

TEST("base scripts: a copy of a piece with any other script starts its scripts as before")
{
	using BaseScriptRules::OnlyBookkeeping;
	// Nothing in its data: nothing to start, and nothing said of it.
	CHECK(!OnlyBookkeeping(std::vector<std::string_view>{}));
	// A trap (a grenade bouquet has the bookkeeping script beside its trap script), a weapon rack, a gate, a door, a light's
	// switch, a mod's piece: each works by its script.
	CHECK(!OnlyBookkeeping(std::array{ "WorkshopObjectScript"sv, "TrapGrenadeBouquet"sv }));
	CHECK(!OnlyBookkeeping(std::array{ "DLC05:WeaponRackScript"sv }));
	CHECK(!OnlyBookkeeping(std::array{ "defaultblockfolloweractivation"sv, "DLC05:WeaponRackScript"sv }));
	CHECK(!OnlyBookkeeping(std::array{ "Default1StateActivator"sv }));
	CHECK(!OnlyBookkeeping(std::array{ "WorkshopObjectScript"sv, "Default2StateActivator"sv }));
	CHECK(!OnlyBookkeeping(std::array{ "SomeMod:WorkshopObjectScript"sv }));
	// A script that extends the bookkeeping one adds what it does on top: not the bookkeeping script, by name.
	CHECK(!OnlyBookkeeping(std::array{ "WorkshopObjectScriptExtended"sv }));
}

TEST("base scripts: a base carries a script by its name, whatever the case")
{
	using BaseScriptRules::Carries;
	const std::array rack{ "defaultblockfolloweractivation"sv, "DLC05:WeaponRackScript"sv };
	CHECK(Carries(rack, "DLC05:WeaponRackScript"));
	CHECK(Carries(rack, "dlc05:weaponrackscript"));
	CHECK(!Carries(rack, "WeaponRackScript"));
	CHECK(!Carries(std::vector<std::string_view>{}, "TrapBase"));
}
