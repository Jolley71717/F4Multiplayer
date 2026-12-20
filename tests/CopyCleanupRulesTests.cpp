// What a copy of another game's workshop piece runs before it is deleted (src/game/CopyCleanupRules.h): the bookkeeping
// script's HandleDeletion, on a copy whose bound scripts hold it, so the furniture markers and damage helper its scripts
// placed go with it; queued first, then the copy deleted.

#include "Test.h"

#include "game/CopyCleanupRules.h"

#include <array>
#include <string>
#include <string_view>
#include <vector>

using namespace std::string_view_literals;

namespace
{
	// Scripts that extend the bookkeeping script, as the VM links them (the game's and its DLC's).
	bool Extends(std::string_view a_name)
	{
		return ScriptNames::Same(a_name, "DLC04:WorkshopRaiderPickMeUpScript") || ScriptNames::Same(a_name, "workshopObjectActorScript") ||
		       ScriptNames::Same(a_name, "DLC02:DLC02WorkshopArenaCombatantScript") || ScriptNames::Same(a_name, "DLC06:WorkshopObjectNoMultiResourceScript");
	}

	bool Looked(const std::vector<std::string_view>& a_names)
	{
		return CopyCleanupRules::Looked(a_names, [](std::string_view a_name) { return Extends(a_name); });
	}

	// What the copy's removal did, in order.
	struct Engine
	{
		bool                      looked = true;
		int                       call = 1;
		std::vector<std::string>* steps = nullptr;

		bool Looked(int&) { return looked; }
		int  Call(int&)
		{
			steps->emplace_back("cleanup");
			return call;
		}
	};
}

TEST("copy cleanup: the pieces whose scripts place markers are looked at")
{
	// Automatron's resource scanner terminal: an eyebot pod placed at its OnInit (bPlaceMarkerOnCreation).
	CHECK(Looked({ "DLC01:WorkshopResourceScannerScript"sv, "workshopobjectscript"sv }));
	// The Vault-Tec phoropter: a clipboard marker placed when a settler is assigned.
	CHECK(Looked({ "DLC06:WorkshopSpecialBuffScript"sv, "DLC06:WorkshopIdleObjectScript"sv, "workshopobjectscript"sv }));
	// Nuka-World's Pick-Me-Up station: three markers at its OnInit, the bookkeeping script beside the station's own.
	CHECK(Looked({ "workshopobjectscript"sv, "DLC04:PickMeUpStationScript"sv }));
	// A script that extends the bookkeeping script, alone: its HandleDeletion is the bookkeeping script's.
	CHECK(Looked({ "DLC04:WorkshopRaiderPickMeUpScript"sv }));
	CHECK(Looked({ "DLC06:WorkshopIdleObjectScript"sv, "DLC06:WorkshopObjectNoMultiResourceScript"sv }));
	// A crop or a bed: the bookkeeping script alone. Its copy is made with its scripts not started, so none is bound and
	// nothing is called (Bound); a copy made before that, found again in an older save, has it bound and is cleaned up.
	CHECK(Looked({ "WorkshopObjectScript"sv }));
	// Any case the game's files spell it in.
	CHECK(Looked({ "WORKSHOPOBJECTSCRIPT"sv }));
}

TEST("copy cleanup: a piece without the bookkeeping script is not looked at")
{
	CHECK(!Looked({}));
	// A trap, a weapon rack, a door: their own scripts, no bookkeeping script, no markers of its.
	CHECK(!Looked({ "TrapGrenadeBouquet"sv }));
	CHECK(!Looked({ "defaultblockfolloweractivation"sv, "DLC05:WeaponRackScript"sv }));
	CHECK(!Looked({ "Default2StateActivator"sv }));
	// A mod's script of the same short name in its own namespace is not the game's.
	CHECK(!Looked({ "SomeMod:WorkshopObjectScript"sv }));
	CHECK(!Looked({ "WorkshopObjectScriptExtended"sv }));
}

TEST("copy cleanup: the bound object called is the bookkeeping script or one extending it")
{
	using CopyCleanupRules::Bound;
	CHECK(Bound(std::array{ "WorkshopObjectScript"sv, "ObjectReference"sv }));
	CHECK(Bound(std::array{ "workshopobjectscript"sv, "ObjectReference"sv }));
	// The Pick-Me-Up's script, its parent the bookkeeping script.
	CHECK(Bound(std::array{ "DLC04:WorkshopRaiderPickMeUpScript"sv, "WorkshopObjectScript"sv, "ObjectReference"sv }));
	// The other scripts on the same copy: the scanner's, the phoropter's buff and idle scripts, a plain reference.
	CHECK(!Bound(std::array{ "DLC01:WorkshopResourceScannerScript"sv, "ObjectReference"sv }));
	CHECK(!Bound(std::array{ "DLC06:WorkshopIdleObjectScript"sv, "ObjectReference"sv }));
	CHECK(!Bound(std::array{ "ObjectReference"sv }));
	CHECK(!Bound(std::vector<std::string_view>{}));
}

TEST("copy cleanup: the cleanup is queued before the copy is deleted")
{
	using CopyCleanupRules::Outcome;
	std::vector<std::string> steps;
	Engine                   engine{ .steps = &steps };
	int                      copy = 0;
	const auto               outcome = CopyCleanupRules::Remove(engine, copy, [&] { steps.emplace_back("delete"); });
	CHECK(outcome == Outcome::kQueued);
	CHECK((steps == std::vector<std::string>{ "cleanup", "delete" }));
}

TEST("copy cleanup: the copy is deleted whatever became of its cleanup")
{
	using CopyCleanupRules::Outcome;
	int copy = 0;
	{
		// No bookkeeping script in its data: nothing called.
		std::vector<std::string> steps;
		Engine                   engine{ .looked = false, .steps = &steps };
		CHECK(CopyCleanupRules::Remove(engine, copy, [&] { steps.emplace_back("delete"); }) == Outcome::kNone);
		CHECK((steps == std::vector<std::string>{ "delete" }));
	}
	{
		// In its data, none bound (made with its scripts not started).
		std::vector<std::string> steps;
		Engine                   engine{ .call = 0, .steps = &steps };
		CHECK(CopyCleanupRules::Remove(engine, copy, [&] { steps.emplace_back("delete"); }) == Outcome::kNotBound);
		CHECK((steps == std::vector<std::string>{ "cleanup", "delete" }));
	}
	{
		// The VM refused the call: deleted all the same (never kept for a marker).
		std::vector<std::string> steps;
		Engine                   engine{ .call = -1, .steps = &steps };
		CHECK(CopyCleanupRules::Remove(engine, copy, [&] { steps.emplace_back("delete"); }) == Outcome::kFailed);
		CHECK((steps == std::vector<std::string>{ "cleanup", "delete" }));
	}
}
