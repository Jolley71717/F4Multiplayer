#pragma once

#include "Protocol.h"
#include "game/ScriptNames.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <string_view>

// A friend's press on a lift's button. Each game's script runs its own car, and a replayed press only toggles it: once the two
// cars stood at different floors (a press the script dropped as busy in the game whose car runs a trip behind, one made while
// the friend was elsewhere, two saves), every press after sent ours the other way from theirs, for good. And the script of the
// lifts with doors (ElevatorMasterScript) goes for `Game.GetPlayer()` alone, so a friend's press never moved ours at all.
//
// So a press says which floor it sends the presser's lift to (Protocol::Activation::floor), and ours goes there: pressed when it
// stands at the other floor, left alone when it stands there already, and while it runs the press waits until it has stopped.
// The lift is found by its script and the links the script itself reads, never by a form id of a lift, so a mod's lift built on
// these scripts (or on one that extends them) is one too. Any other lift is pressed as before.
// Kept free of the game so the rules can be tested; Lifts.cpp is the game's side.
namespace LiftRules
{
	using Protocol::LiftFloor;

	enum class Kind : std::uint8_t
	{
		kSimple,  // an open car and a chain of buttons: every one toggles, for whoever presses
		kDoors,   // a panel in the car, a call button and a door at each floor; the player's presses alone count
		kStage,   // Diamond City's: a button at each floor and one in the car
		kCar,     // Trinity Tower's outside lifts: one button, on the car, that has the script itself. No call button anywhere
	};

	struct Script
	{
		std::string_view script;
		Kind             kind;
		std::string_view top;  // its variable for "at the top"
	};

	inline constexpr std::array<Script, 5> SCRIPTS{ {
		{ "SimpleElevatorMasterScript", Kind::kSimple, "bElevatorAtTop" },
		{ "DLC01:DLC01_SimpleElevatorMasterScript", Kind::kSimple, "bElevatorAtTop" },
		{ "ElevatorMasterScript", Kind::kDoors, "bElevatorIsAtTop" },
		{ "DiamondCityElevatorScript", Kind::kStage, "ElevatorAtTop" },
		{ "DN161PowerLiftButton", Kind::kCar, "IsAtBottom" },  // the other way round, and only after its first ride: CarReading
	} };

	constexpr const Script* ScriptOf(std::string_view a_name)
	{
		for (const auto& row : SCRIPTS) {
			if (ScriptNames::Same(row.script, a_name)) {
				return &row;
			}
		}
		return nullptr;
	}

	// The keywords the scripts read their links under (Fallout4.esm's LinkCustom01 to 05).
	inline constexpr std::uint32_t LINK_1 = 0x0005D5E6;
	inline constexpr std::uint32_t LINK_2 = 0x0005D5E7;
	inline constexpr std::uint32_t LINK_3 = 0x0005D5E8;
	inline constexpr std::uint32_t LINK_4 = 0x0005D5FE;
	inline constexpr std::uint32_t LINK_5 = 0x0003094F;

	enum class Button : std::uint8_t
	{
		kNone,
		kToggle,      // to the other floor
		kTop,         // calls the lift to the top
		kBottom,
		kTopDoor,     // the outer door at the top: used from outside, it calls the lift as the button beside it does
		kBottomDoor,
	};

	// What a reference is to a lift that links to it under a_keyword.
	constexpr Button ButtonOf(Kind a_kind, std::uint32_t a_keyword)
	{
		switch (a_kind) {
		case Kind::kSimple:
			return a_keyword == LINK_2 ? Button::kToggle : Button::kNone;
		case Kind::kDoors:
			return a_keyword == LINK_1 ? Button::kToggle : a_keyword == LINK_2 ? Button::kTop : a_keyword == LINK_3 ? Button::kBottom :
			       a_keyword == LINK_4 ? Button::kTopDoor : a_keyword == LINK_5 ? Button::kBottomDoor : Button::kNone;
		case Kind::kCar:
			return Button::kNone;  // nothing links to it as a button: it is the button
		case Kind::kStage:
			return a_keyword == LINK_1 ? Button::kBottom : a_keyword == LINK_2 ? Button::kTop : a_keyword == LINK_3 ? Button::kToggle : Button::kNone;
		}
		return Button::kNone;
	}

	constexpr bool IsDoor(Button a_button)
	{
		return a_button == Button::kTopDoor || a_button == Button::kBottomDoor;
	}

	// A lift as its script has it.
	struct Reading
	{
		bool top = false;     // its variable. kDoors sets it as the car leaves, the others once it has arrived
		bool busy = false;    // a press now is dropped: the car runs, or is about to
		bool riding = false;  // kDoors: the car runs
		bool off = false;     // kDoors: switched off (bStartDeactivated)
	};

	// a_state: the script's state. The simple lift is in "Busy" and Diamond City's in "DoNothing" while the car runs.
	constexpr Reading ReadingOf(Kind a_kind, std::string_view a_state, bool a_top, bool a_moving, bool a_activated, bool a_off)
	{
		switch (a_kind) {
		case Kind::kSimple:
			return { .top = a_top, .busy = ScriptNames::Same(a_state, "Busy") };
		case Kind::kStage:
			return { .top = a_top, .busy = ScriptNames::Same(a_state, "DoNothing") };
		case Kind::kDoors:
			return { .top = a_top, .busy = a_moving || a_activated, .riding = a_moving, .off = a_off };
		case Kind::kCar:
			break;  // CarReading
		}
		return {};
	}

	// Trinity Tower's two outside lifts (DN161PowerLiftButton, "Curtain Call"). The first ride of each is the quest's, always down,
	// in the script's state "QuestState", and takes a press by anyone. After it ("PostQuestState") it goes up and down for the
	// player alone, and is in "DoNothing" while it runs.
	//
	// Until that first ride the button is blocked and has no prompt, and a press on a blocked one never reaches the script:
	// ActivateRef (+5144B0, ID 2201147) turns back at extra flag 8, before it sends the event. The upper one is unblocked only while
	// this game's own player stands in a trigger beside it, from stage 410 on, and stage 415, which the ride sets as it leaves,
	// switches that trigger off for good. So a friend's press did nothing in our game, and their stage 415 then left our button
	// dead with the car at the top: nobody but the friend could get down (two players' reports).
	struct CarStages
	{
		std::uint16_t open = 0;  // from here on a player may press it
		std::uint16_t left = 0;  // done and no ride begun here: another game's lift left, and nothing unblocks ours any more
	};
	constexpr CarStages StagesOf(bool a_upper)
	{
		return a_upper ? CarStages{ 410, 415 } : CarStages{ 450, 450 };
	}

	// a_begun: the first ride has begun in this game. The script enables its TopNavCut as it leaves and never disables it again.
	constexpr Reading CarReading(std::string_view a_state, bool a_atBottom, bool a_begun, bool a_open)
	{
		if (ScriptNames::Same(a_state, "QuestState")) {
			return { .top = true, .busy = a_begun, .off = !a_begun && !a_open };
		}
		return { .top = !a_atBottom, .busy = ScriptNames::Same(a_state, "DoNothing") };
	}

	// Its button is dead in our game: still blocked for a first ride that another game had. After it was so for DEAD_FOR (the
	// quest's own scripts are done by then) it is unblocked, which also frees who comes later, and a save this happened in.
	constexpr bool ButtonDead(std::string_view a_state, bool a_loaded, bool a_begun, bool a_leftDone, bool a_blocked)
	{
		return ScriptNames::Same(a_state, "QuestState") && a_loaded && !a_begun && a_leftDone && a_blocked;
	}
	inline constexpr auto DEAD_FOR = std::chrono::seconds(5);

	// With no call button, a car that leaves with nobody but a friend's stand-in on it strands our player. So ours stays while our
	// player is at its height and not on it: they press its button themselves. a_height: from the button, as drawn, to our player.
	inline constexpr float SAME_LEVEL = 512.0f;
	inline bool LeavesUs(Kind a_kind, bool a_onCar, float a_height)
	{
		return a_kind == Kind::kCar && !a_onCar && std::fabs(a_height) < SAME_LEVEL;
	}

	constexpr LiftFloor FloorOf(bool a_top)
	{
		return a_top ? LiftFloor::kTop : LiftFloor::kBottom;
	}

	// The floor our own press sends our lift to, asked right after it: the script has not taken it yet, or took it a moment ago
	// and the car hasn't left (kDoors shuts its doors first, half a second or more). kNone: nowhere we can tell.
	constexpr LiftFloor Goal(Kind a_kind, Button a_button, const Reading& a_lift)
	{
		if (a_button == Button::kNone || a_lift.off || a_lift.riding) {
			return LiftFloor::kNone;  // a press the script refuses or drops
		}
		if (a_kind != Kind::kDoors && a_lift.busy) {
			// Where the ride it is on ends. Diamond City's button for the floor its lift stands at makes it busy too, for the message
			// it shows, which looks the same as a press dropped while it leaves that floor: nowhere we can tell.
			const auto end = FloorOf(!a_lift.top);
			return (a_button == Button::kTop && end == LiftFloor::kBottom) || (a_button == Button::kBottom && end == LiftFloor::kTop) ? LiftFloor::kNone : end;
		}
		switch (a_button) {
		case Button::kTop:
		case Button::kTopDoor:
			return LiftFloor::kTop;
		case Button::kBottom:
		case Button::kBottomDoor:
			return LiftFloor::kBottom;
		default:
			return FloorOf(!a_lift.top);
		}
	}

	enum class Do : std::uint8_t
	{
		kAsBefore,  // no lift we know, or a press that named no floor: replay it
		kNothing,   // our lift is where theirs goes, it is switched off here, or it would leave without our player (LeavesUs)
		kWait,      // it runs: ask again once it has stopped
		kPress,
	};

	// A friend's press on our copy of a_button. a_lift: none when we found no lift behind it or could not read it. a_leavesUs: LeavesUs.
	constexpr Do Decide(Kind a_kind, Button a_button, LiftFloor a_floor, const std::optional<Reading>& a_lift, bool a_leavesUs = false)
	{
		if (a_floor == LiftFloor::kNone || !a_lift || a_button == Button::kNone) {
			return Do::kAsBefore;
		}
		if (a_lift->off) {
			return Do::kNothing;
		}
		if (a_lift->busy) {
			return Do::kWait;
		}
		if (FloorOf(a_lift->top) != a_floor) {
			return a_leavesUs ? Do::kNothing : Do::kPress;
		}
		// Called to the floor it stands at, a lift with doors opens them; the others do nothing, or show their presser a message.
		return a_kind == Kind::kDoors && a_button != Button::kToggle ? Do::kPress : Do::kNothing;
	}

	// The longest ride of the game's lifts is well under this. A press that waited longer is forgotten.
	inline constexpr auto WAIT_FOR = std::chrono::seconds(60);

	// The presses that wait for our lift to stop: the latest for each lift.
	struct Waiting
	{
		std::uint32_t                         ref = 0;     // the button
		std::uint32_t                         player = 0;  // who pressed it
		LiftFloor                             floor = LiftFloor::kNone;
		std::chrono::steady_clock::time_point since{};
	};
	using Queue = std::map<std::uint32_t, Waiting>;  // by lift

	inline bool Expired(const Waiting& a_press, std::chrono::steady_clock::time_point a_now)
	{
		return a_now - a_press.since > WAIT_FOR;
	}

	// A player at an outer door on its front side only opens it (the script asks GetHeadingAngle, under 90 degrees); from the
	// other side they call the lift. a_heading: the door's, radians.
	inline bool InFrontOf(float a_doorX, float a_doorY, float a_heading, float a_x, float a_y)
	{
		return (a_x - a_doorX) * std::sin(a_heading) + (a_y - a_doorY) * std::cos(a_heading) > 0.0f;
	}

	// A load elevator's panel (LoadElevatorPanelScript with InteriorPanel) activates the load door it is linked to with
	// `Game.GetPlayer()`, whoever pressed it, and a load door used by the player takes them through from wherever they are
	// (TESObjectDOOR's Activate, +469410, ID 2198689, asks no distance). Replayed, a friend's press inside took our player along from
	// across the building. It is replayed only with our player in the same car: on the panel's side of that door, and near.
	inline constexpr std::string_view LOAD_PANEL = "LoadElevatorPanelScript";
	inline constexpr std::string_view LOAD_PANEL_INSIDE = "InteriorPanel";
	inline constexpr float            CAR_REACH = 256.0f;
	inline constexpr float            CAR_HEIGHT = 160.0f;

	struct At
	{
		float x = 0, y = 0, z = 0;
	};

	// How far a friend stands from a thing they report on. A button in a car rides with it, and only its 3D moves (its reference
	// stays at the floor it was placed at, 3,450 units under the button at the top of the Thicket Excavations), so the nearer of the two counts.
	inline float Apart(const At& a_friend, const At& a_ref, const At& a_drawn)
	{
		const auto from = [&](const At& a_at) { return std::hypot(a_friend.x - a_at.x, a_friend.y - a_at.y, a_friend.z - a_at.z); };
		return (std::min)(from(a_ref), from(a_drawn));
	}

	// Whether a press comes from beside the button. One that names its lift's floor is made in the shaft, at whatever height their
	// car stands while ours is at the other end: it counts by how far to the side they are.
	inline bool PressedBeside(At a_friend, At a_ref, At a_drawn, bool a_namesFloor, float a_reach)
	{
		if (a_namesFloor) {
			a_friend.z = a_ref.z = a_drawn.z = 0.0f;
		}
		return Apart(a_friend, a_ref, a_drawn) <= a_reach;
	}

	inline bool InSameCar(const At& a_us, const At& a_panel, const At& a_door, float a_doorHeading)
	{
		return std::hypot(a_us.x - a_panel.x, a_us.y - a_panel.y) <= CAR_REACH && std::fabs(a_us.z - a_panel.z) <= CAR_HEIGHT &&
		       InFrontOf(a_door.x, a_door.y, a_doorHeading, a_us.x, a_us.y) == InFrontOf(a_door.x, a_door.y, a_doorHeading, a_panel.x, a_panel.y);
	}
}
