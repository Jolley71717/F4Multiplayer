// Our own modded vehicle and the friend who rides on it (src/game/RiderStrike.h): the mod runs over whoever is in the vehicle's way, and
// took its rider for one. Whose knock-down and whose hit are left out, and where the game's side asks.

#include "SourceTree.h"
#include "Test.h"

#include "game/RiderStrike.h"

#include <cstdint>
#include <string>
#include <string_view>

namespace
{
	using RiderStrike::ByVehicle;
	using RiderStrike::Riders;

	std::string PluginCodeOf(std::string_view a_file)
	{
		if (const auto root = SourceTree::Root()) {
			for (auto& [file, code] : SourceTree::PluginCode(*root)) {
				if (file == a_file) {
					std::erase(code, '\r');
					return code;
				}
			}
		}
		return {};
	}

	std::string Function(const std::string& a_code, std::string_view a_start, std::string_view a_end = "\n\t}\n")
	{
		const auto at = a_code.find(a_start);
		return at == std::string::npos ? std::string{} : a_code.substr(at, a_code.find(a_end, at) - at);
	}
}

TEST("rider strike: only those on our own vehicle now are spared, and nobody once they are off it")
{
	Riders riders;
	CHECK(!riders.Has(70));
	riders.Now({ 70, 71 });
	CHECK(riders.Has(70));
	CHECK(riders.Has(71));
	CHECK(!riders.Has(72));  // a friend on foot, in our way
	CHECK(!riders.Has(0));
	riders.Now({ 71 });
	CHECK(!riders.Has(70));
	CHECK(riders.Has(71));
	riders.Now({});
	CHECK(!riders.Has(71));
	riders.Now({ 0 });
	CHECK(!riders.Has(0));
}

TEST("rider strike: our vehicle's hit costs its rider nothing, and every other hit counts as before")
{
	CHECK(ByVehicle({ .rider = true, .byPlayer = true }));
	CHECK(!ByVehicle({ .rider = false, .byPlayer = true }));                                         // on foot
	CHECK(!ByVehicle({ .rider = true, .byPlayer = false }));                                         // an enemy's
	CHECK(!ByVehicle({ .rider = true, .byPlayer = true, .weapon = 0x4822 }));                        // a blow
	CHECK(!ByVehicle({ .rider = true, .byPlayer = true, .weapon = 0x1F4 }));                         // a punch (DefaultUnarmedWeapon)
	CHECK(!ByVehicle({ .rider = true, .byPlayer = true, .weapon = 0x4822, .projectile = 0xFF01 }));  // a shot
	CHECK(!ByVehicle({ .rider = true, .byPlayer = true, .projectile = 0xFF01 }));
}

TEST("rider strike: the game's side goes on the task queue's knock-down, and asks it of a rider alone")
{
	static_assert(0xC4D320 + RiderStrike::TASK_CALL == 0xC4DB39);
	const auto strikes = PluginCodeOf("src/game/RiderStrikes.cpp");
	const auto hook = Function(strikes, "void KnockHook(", "\n\t\t}\n");
	REQUIRE(!hook.empty());
	CHECK(hook.find("if (!a_actor || !riders.Has(a_actor->GetFormID())) {\n\t\t\t\toriginalKnock(a_process, a_actor, a_place, a_magnitude);\n\t\t\t\treturn;") != std::string::npos);
	CHECK(hook.find("originalKnock(") == hook.rfind("originalKnock("));
	CHECK(hook.find("RemotePlayers") == std::string::npos);  // it runs on any thread: only the list under its lock
	CHECK(strikes.find("HookChain::AtCall(site, KNOCK.address())") != std::string::npos);
	CHECK(PluginCodeOf("src/main.cpp").find("RiderStrikes::Install();") != std::string::npos);

	// Who rides is told each frame, by what holds through a hop and the way on and off; and nobody does after a load or a session.
	const auto friends = PluginCodeOf("src/game/RemotePlayers.cpp");
	const auto who = Function(friends, "std::vector<std::uint32_t> RidersOnOurs()");
	CHECK(who.find("player.rideOn != 0 && player.rideOn == Session::LocalId()") != std::string::npos);
	const auto models = PluginCodeOf("src/game/VehicleModels.cpp");
	const auto frame = Function(models, "void Frame()");
	REQUIRE(frame.find("RiderStrikes::Now(RemotePlayers::RidersOnOurs());") != std::string::npos);
	CHECK(frame.find("RiderStrikes::Now(") < frame.find("players.empty() && vehicles.empty()"));  // with no friend's vehicle too
	CHECK(Function(models, "void OnGameLoaded()").find("RiderStrikes::Now({});") != std::string::npos);
	CHECK(Function(models, "void Release()").find("RiderStrikes::Now({});") != std::string::npos);

	const auto world = PluginCodeOf("src/game/WorldSync.cpp");
	CHECK(world.find("if (damage > 0.0f && !RiderStrikes::Struck(victim->GetFormID(), byPlayer, weaponForm, a_event.projectileFormID, damage)) {") != std::string::npos);
}
