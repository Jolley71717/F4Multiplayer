#pragma once

#include "Protocol.h"
#include "game/RideRules.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Friends riding a vertibird: their stand-ins put in a seat of our bird by the engine and carried by it (RideRules.h has the
// rules, docs/DESIGN.md "Riding a vertibird" how the engine does it), and what our own player rides told to them.
// Game thread only, but for Riding and KeepsSeat.
namespace Rides
{
	// Each frame in the game: what our player rides now, told when it changes. The messages wait in TakeOutgoing.
	void Frame();
	[[nodiscard]] std::vector<std::vector<std::uint8_t>> TakeOutgoing();

	// Our player rides this actor: it is shared with the friends however calm it is (Spawns), so they have a bird to see
	// us in.
	[[nodiscard]] bool OurPlayerRides(const RE::Actor* a_actor);

	// Our player is in the air on another quest's flight than this mission's (RideRules::OthersFlight), read as it is now.
	[[nodiscard]] bool OnOthersFlight(std::uint32_t a_mission);

	// Our player gets off the bird they ride, at once, for a move by SetPosition. True if they rode one.
	bool GetOurPlayerOff();

	// Our player is in a bird's seat, or getting into one.
	[[nodiscard]] bool WeRide();

	// Our player keeps the seat through a kill that is only a down (RideRules::KeepsSeat). a_dies: the engine's own word on that. Any thread.
	[[nodiscard]] bool KeepsSeat(const RE::PlayerCharacter* a_player, bool a_dies);

	// A friend rides, by their own game's word.
	[[nodiscard]] bool FriendRides(std::uint32_t a_player);

	// Our player and that friend are aboard one bird (Protocol::RideTogether): beside each other, wherever their own game flies it.
	[[nodiscard]] bool RidesWithUs(std::uint32_t a_player);

	// Our player pressed E on that stand-in (RideRules::PressOn). True: the press was for a bird, or for nothing, and is dealt with.
	bool PressOn(RE::Actor* a_standIn);

	// The engine's own travel leaves a rider in the seat, wherever it takes them (RideRules::Leaving). So these say ahead that one is
	// asked for, by a shared mission's script (any thread, before the script's call) or by us to go to a friend, and BeforeTravel, on
	// the main thread right before the engine makes it, has our player get off.
	void ScriptMoves(std::uint32_t a_mission, bool a_friends);
	void WeTravel();
	void BeforeTravel();

	// What a friend rides now (kPlayerRide), and a friend who left.
	void Set(const Protocol::Ride& a_ride);
	void Left(std::uint32_t a_player);

	// Seats a friend's stand-in, keeps it seated and lets it out (RideRules::Choose). True while it is not to follow its
	// states: seated, on its way in, or hidden. a_ready: its 3D and AI process are settled. a_inArmor: it is in power armor. a_armor: its
	// way into one. After SpotInAnother in the same frame.
	bool UpdateStandIn(std::uint32_t a_player, RE::Actor* a_standIn, bool a_ready, bool a_inArmor, RideRules::Armor a_armor);

	// The stand-in is about to be switched into power armor. True: it was in a seat and has left it, so switch it in the next frame.
	bool LeaveForArmor(RE::Actor* a_standIn);

	// Where the friend's stand-in belongs when that is not where their own game has them (a_spot): in the bird our player rides,
	// or in another friend's of the same flight. The games fly one path apart in time, and they are together all the same.
	[[nodiscard]] std::optional<RE::NiPoint3> SpotInAnother(std::uint32_t a_player, const RE::NiPoint3& a_spot);

	// The seat a stand-in was given, none when it sits in none of ours.
	struct SeatPlace
	{
		std::uint32_t bird = 0;
		RE::NiPoint3  at;
	};
	[[nodiscard]] std::optional<SeatPlace> SeatOf(const RE::Actor* a_standIn);

	// A stand-in kept from being drawn here: nothing is to take that for one that fails to show (StandInDraw).
	[[nodiscard]] bool Hidden(const RE::Actor* a_standIn);

	// The stand-in is about to be deleted: out of its seat first.
	void LetGo(RE::Actor* a_standIn);

	// A stand-in is seated in this actor (a copy of a friend's bird is not taken away under it).
	[[nodiscard]] bool Holds(const RE::Actor* a_bird);

	// Whether the bird our player rides is the one a friend aboard that spawn is on in our game: their quest alias holds it, and
	// the session shares the quest. Then no copy of theirs flies beside it (SpawnBook::VehicleFacts::ourRide).
	[[nodiscard]] bool OurRideStandsFor(std::uint32_t a_spawnId);

	// The session ended or the game loads a save.
	void Reset();

	[[nodiscard]] std::string Describe();

	// Dev: `rideseat`.
	std::string Dev(RE::Actor* a_rider, RE::Actor* a_bird, std::string_view a_seat, std::string_view a_way);
	std::string DescribeRider(RE::Actor* a_rider, bool a_reset);
}
