#include "Test.h"

#include "game/PressPast.h"

#include <cmath>
#include <limits>
#include <vector>

// Our E on a friend's stand-in goes on to the door behind it (src/game/PressPast.h): which door the look means, if any.
namespace
{
	using PressPast::Door;
	using PressPast::DoorAlong;
	using PressPast::Vec;
	using PingRules::Ray;

	constexpr float NaN = std::numeric_limits<float>::quiet_NaN();

	// The Corvega plant's outside door as the rig met it: its middle 60 u up, a bound of 70, the player 55 u in front of it
	// with the eye 120 u up and a third-person camera 80 u behind the eye, looking at the door's middle.
	const Vec  DOOR_MIDDLE{ -35870.0f, 33536.0f, 3804.0f };
	const Vec  EYE{ -35870.0f, 33591.0f, 3864.0f };
	const Vec  CAMERA{ -35870.0f, 33671.0f, 3874.0f };
	Ray        LookAt(const Vec& a_from, const Vec& a_at) { return { a_from, { a_at.x - a_from.x, a_at.y - a_from.y, a_at.z - a_from.z } }; }
}

TEST("press past: a door the look goes to, behind the friend, within reach, is the one")
{
	const std::vector<Door> doors{ { DOOR_MIDDLE, 70.0f } };
	const auto              door = DoorAlong(LookAt(CAMERA, DOOR_MIDDLE), EYE, doors);
	CHECK(door.has_value());
	CHECK(door && *door == 0);
}

TEST("press past: a look beside the door, or away from it, means no door")
{
	const std::vector<Door> doors{ { DOOR_MIDDLE, 70.0f } };
	// 150 u to the door's side at its distance: past its bound
	CHECK(!DoorAlong(LookAt(CAMERA, { DOOR_MIDDLE.x + 150.0f, DOOR_MIDDLE.y, DOOR_MIDDLE.z }), EYE, doors));
	// turned round: the door is behind the camera
	CHECK(!DoorAlong(LookAt(CAMERA, { CAMERA.x, CAMERA.y + 100.0f, CAMERA.z }), EYE, doors));
	// looking up into the sky over it
	CHECK(!DoorAlong(LookAt(CAMERA, { DOOR_MIDDLE.x, DOOR_MIDDLE.y, DOOR_MIDDLE.z + 600.0f }), EYE, doors));
}

TEST("press past: a door out of the engine's reach from the eye is not taken")
{
	// the same door 400 u further: the look passes through its bound, but E would never reach it
	const Vec               far{ DOOR_MIDDLE.x, DOOR_MIDDLE.y - 400.0f, DOOR_MIDDLE.z };
	const std::vector<Door> doors{ { far, 70.0f } };
	CHECK(!DoorAlong(LookAt(CAMERA, far), EYE, doors));
	// at the edge: the bound's near side just inside reach and slack is taken, just past it is not
	const float             edge = PressPast::ACTIVATE_REACH + PressPast::REACH_SLACK + 70.0f;
	const Vec               near{ EYE.x, EYE.y - (edge - 1.0f), EYE.z };
	const Vec               past{ EYE.x, EYE.y - (edge + 1.0f), EYE.z };
	CHECK(DoorAlong(LookAt(EYE, near), EYE, std::vector<Door>{ { near, 70.0f } }).has_value());
	CHECK(!DoorAlong(LookAt(EYE, past), EYE, std::vector<Door>{ { past, 70.0f } }).has_value());
}

TEST("press past: of two doors on the look, the nearer one along it")
{
	// a double door pair, one behind the other (a vestibule): the first along the look is the one the pick would meet
	const Vec               second{ DOOR_MIDDLE.x, DOOR_MIDDLE.y - 60.0f, DOOR_MIDDLE.z };
	const std::vector<Door> doors{ { second, 70.0f }, { DOOR_MIDDLE, 70.0f } };
	const auto              door = DoorAlong(LookAt(CAMERA, DOOR_MIDDLE), EYE, doors);
	CHECK(door && *door == 1);
}

TEST("press past: a tiny bound counts at its least size, and nonsense is no door")
{
	// a 3D whose bound is not set up yet (radius 0): taken at MIN_RADIUS, so a look at its middle still finds it
	CHECK(DoorAlong(LookAt(CAMERA, DOOR_MIDDLE), EYE, std::vector<Door>{ { DOOR_MIDDLE, 0.0f } }).has_value());
	// a look 40 u off a radius-0 door's middle: past MIN_RADIUS
	CHECK(!DoorAlong(LookAt(CAMERA, { DOOR_MIDDLE.x + 40.0f, DOOR_MIDDLE.y, DOOR_MIDDLE.z }), EYE, std::vector<Door>{ { DOOR_MIDDLE, 0.0f } }).has_value());
	CHECK(!DoorAlong(LookAt(CAMERA, DOOR_MIDDLE), EYE, std::vector<Door>{ { { NaN, 0.0f, 0.0f }, 70.0f } }).has_value());
	CHECK(!DoorAlong({ CAMERA, { 0.0f, 0.0f, 0.0f } }, EYE, std::vector<Door>{ { DOOR_MIDDLE, 70.0f } }).has_value());
	CHECK(!DoorAlong({ { NaN, 0.0f, 0.0f }, { 0.0f, -1.0f, 0.0f } }, EYE, std::vector<Door>{ { DOOR_MIDDLE, 70.0f } }).has_value());
	CHECK(!DoorAlong(LookAt(CAMERA, DOOR_MIDDLE), EYE, std::vector<Door>{}).has_value());
}
