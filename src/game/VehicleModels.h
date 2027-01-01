#pragma once

#include "game/RemotePlayers.h"
#include "game/VehicleRide.h"
#include "game/VehicleRules.h"

#include <functional>

// The vehicle of a mod that a friend drives or left standing, shown here solid (VehicleRules says what, where and when), and what
// we tell the others of our player's. The copy is a model of our own hung in the loaded cell's 3D, as the piece a friend is
// placing is (PlacingPreview), but with its own collision left on and put in the cell's physics world, moved by the engine as
// the node moves. No reference and no form: nothing of it can be saved, entered, or found by the mod it is from.
//
// It comes off: before a save and a load (DropAll), after a load (OnGameLoaded), with the session (Release), at the game's exit
// (AtExit), as its player leaves, and in Frame while the main menu is up or our player is in no cell, which is no load and
// ends no session. All on the main thread but DropAll.
namespace VehicleModels
{
	// What to tell the others of the vehicle our player drives or left standing, as our state is sampled: a_at is where that
	// state has our player. Only in a session.
	[[nodiscard]] VehicleRules::Sender::Said Say(RE::PlayerCharacter& a_player, const std::array<float, 3>& a_at);

	// What our state says of the friend's vehicle our player stands on (VehicleRide), or none. a_at: where that state has our player.
	[[nodiscard]] std::optional<VehicleRide::Sender::Said> SayRide(RE::PlayerCharacter& a_player, const std::array<float, 3>& a_at);

	// Where a player's vehicle is in our game this frame: the mod's own when it is ours (once it is the one that no
	// stand-in meets), else as it is shown here or, without its mod, as its driver's states have it. a_driver: that player, unless it is us.
	[[nodiscard]] std::optional<VehicleRules::Place> PlaceNow(std::uint32_t a_playerId, bool a_ours, const RemotePlayers::Driver& a_driver);

	// Each friend's vehicle that is shown here: its player, its base, and where it is drawn.
	void EachShown(const std::function<void(std::uint32_t, std::uint32_t, const VehicleRules::Pose&)>& a_each);

	// The box of a base shown here, in its own axes, or none.
	[[nodiscard]] std::optional<VehicleRules::Box> BoxOf(std::uint32_t a_base);

	// A friend's word of theirs (Protocol::Vehicle).
	void Hear(const Protocol::Vehicle& a_word);

	void OnPlayerLeft(std::uint32_t a_playerId);

	// A friend's stand-in sits in a vehicle here, their own or as a passenger of somebody's: it goes where the vehicle goes, turned with it, and plays nothing else.
	[[nodiscard]] bool Sits(std::uint32_t a_playerId);

	// Whether that is a friend's stand-in which Sits in one.
	[[nodiscard]] bool SitsInOne(std::uint32_t a_figure);

	// Whether the vehicle of theirs shown here is of that base: the seat their status names is that one then, no furniture of ours.
	[[nodiscard]] bool Shows(std::uint32_t a_playerId, std::uint32_t a_base);

	// How far their stand-in is put from their place while it Sits, as it faces (right, ahead, up), so its hips are on the seat.
	[[nodiscard]] std::array<float, 3> ShiftOf(std::uint32_t a_playerId);

	// Each frame, after RemotePlayers::Update (which says where the friends are drawn). No copy is moved while a loading screen is up.
	void Frame();

	// Before a save or a load, which may run on the load's thread (main.cpp's RunBeforeSaveOrLoad): every body out of the world and
	// every copy off, and nothing freed there. What still stands is shown again by the next Frame.
	void DropAll();

	// After a load: every copy let go. What friends told still holds; what we told of ours is of the world before.
	void OnGameLoaded();

	// When the session ends: every copy off and let go, and what was heard and said forgotten.
	void Release();

	// At the game's shutdown: what we hold of the engine's is let go of without being freed, and nothing runs again
	// (MenuBadges::AtExit says why).
	void AtExit();

	// Dev (vehicles): what is shown, its bodies, and the counts.
	[[nodiscard]] std::string Describe();

	// Dev (vehiclebody): the physics bodies of the vehicle our own player drives or left standing, the mod's own: read only.
	[[nodiscard]] std::string DescribeOurs();
}
