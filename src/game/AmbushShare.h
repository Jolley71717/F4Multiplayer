#pragma once

#include "Protocol.h"

#include <chrono>
#include <cstdint>
#include <optional>

// Ambush furniture, the hole a creature bursts out of, opened in every game. A creature that lies in wait (the Deathclaw
// under Concord's street in When Freedom Calls, a mirelurk in its mound, a mole rat in its burrow) sits in a piece of
// furniture with a model of its own, the manhole, the mound or the burrow. That model has its own behavior graph
// (BSBehaviorGraphExtraData in the .nif), closed while the creature waits and opened as it comes out. Nothing of it is a
// script's. DN092's stage 77 only enables the Deathclaw (and a navmesh blocker), its AI package (an ambush, the
// AmbushTemplate's procedure, PROCEDURE_AMBUSH_WAIT +2F350F8) seats it in its LinkAmbushFurniture, and when it springs
// the creature's own ambush exit plays and the furniture's graph goes from closed to open. A loaded reference with a
// graph keeps that graph's state in the save (TESObjectREFR's save, vtable slot 0x11 +4F5AC0 ID 2200754, under change
// flag 0x10000000, which the graph's setup on 3D load +528740 ID 2201485 adds), so the hole stays open in that game.
//
// Only the game that runs the creature (NpcSync) plays its exit. In every other game the creature is a copy with no AI
// (Puppets). It never plays the exit, and is stood up out of the furniture at once when its runner's copy moves off
// (Actor::StopInteractingQuick, no exit animation). So the hole stayed shut there, and in a game that joined later (a
// Nexus report on 0.29.3 of When Freedom Calls, where the Deathclaw came out of a manhole that never opened in the
// joiner's game).
//
// The class is read from the game's data, never from a list of form ids. It is furniture (FURN) whose keywords say a
// creature lies in it and still watches for the player, IsSleepFurniture (the engine's IsSleepFurniture_DO, +7DE90 ID
// 2170618) and DetectWhileSleepingKeyword ("sleep furniture in which an actor should still do detection",
// DetectWhileSleepingKeyword_DO +7DD20 ID 2170611), and that has a behavior graph of its own once loaded. In the
// game's files that is the road Deathclaw's manhole and its wall slide, every mirelurk's, mirelurk queen's and
// hunter's mound and both mole rat burrows (several hundred placed in Fallout4.esm). An invisible ambush marker (a
// feral ghoul's, a bloodbug's) has no graph and nothing to open. A mod's ambush furniture with the same keywords and a
// graph is one too. A cryo pod (a sleep furniture with no detection) is not. A protectron's pod has the keywords and a
// graph, but its graph (GenericBehaviors\GenericFurniture) moves on its user's own stand and exit events and knows no
// "Open", so it refuses both spellings below and nothing is played (logged, left as it was).
//
// What travels is the furniture's state (Protocol::RefState, no new message, the server's table of reference states,
// the same replay to a player who joins later). Its open = kYes says the creature has come out of it, kNo that one lies
// in it again (its cell reset, a new creature waits). The game that runs the creature says it. It says kYes when that
// creature, alive, leaves the ambush furniture it sat in, and kNo when one it runs has sat in it for CLOSE_AFTER while
// the session has it open. The others play the graph's own event, "Open" or "Reset". The Deathclaw manhole's graph
// (Furniture\Deathclaw\RoadAIntYDeathclawAmbush01, states Idle, Opening, Opened) spells them so, the generic
// GenericBehaviors\Ambush graph of the mounds and burrows (waiting, open, opened) as "open" and "reset", and a graph
// that refuses the one spelling is sent the other (EventsFor). A game of an older build reads a furniture's open state
// as nothing it shares (DoorShare::Shared, as it is no door) and ignores it.
//
// Kept free of the game so the rules can be tested (tests/AmbushShareTests.cpp).
namespace AmbushShare
{
	using RefState = Protocol::RefState;
	using Clock = std::chrono::steady_clock;

	// The engine's keywords (Fallout4.esm), the default objects named above.
	inline constexpr std::uint32_t IS_SLEEP_FURNITURE = 0x00021B18;
	inline constexpr std::uint32_t DETECT_WHILE_SLEEPING = 0x0007320B;

	// What a game reads of a reference.
	struct Facts
	{
		bool furniture = false;  // its base is a FURN
		bool sleeps = false;     // the base has IsSleepFurniture
		bool detects = false;    // the base has DetectWhileSleepingKeyword
	};

	// Whether the reference is ambush furniture by its base. Its graph is checked where it is loaded (WorldSync's
	// HasOwnGraph).
	constexpr bool IsAmbush(const Facts& a_facts)
	{
		return a_facts.furniture && a_facts.sleeps && a_facts.detects;
	}

	// How long an NPC our game runs sits in ambush furniture the session has open before that is said (kNo). That is a
	// creature that lies in wait again (its cell reset). A creature only passing through its seat (taken over mid-exit)
	// never sits this long.
	inline constexpr auto CLOSE_AFTER = std::chrono::seconds(5);

	// The furniture an NPC our game runs sat in, as of the last look (NpcSync keeps one per NPC it runs, and forgets it
	// when the NPC unloads or another game takes it).
	struct Seat
	{
		std::uint32_t     furniture = 0;  // the ambush furniture it sits in (0 for none, or none that is an ambush's)
		bool              seen = false;   // looked at before, loaded and ours
		bool              closeSaid = false;
		Clock::time_point since{};  // when it was first seen in it
	};

	// One look at an NPC our game runs.
	struct Look
	{
		std::uint32_t       furniture = 0;   // what it sits in now (Puppets::FurnitureOf), 0 for none
		bool                ambush = false;  // that furniture is ambush furniture with its graph loaded
		bool                alive = true;
		std::optional<bool> sessionOpen;  // what the session last said of that furniture (none if it said nothing)
	};

	enum class Say
	{
		kNothing,
		kOpened,  // the creature came out of the furniture, said as kYes
		kClosed,  // one lies in the furniture again, said as kNo
	};

	struct Said
	{
		Say           say = Say::kNothing;
		std::uint32_t furniture = 0;
	};

	// The look at one NPC our game runs, a_seat updated. It came out when it sat in ambush furniture at the last look and
	// is alive and out of it now (a creature killed in its seat is pushed out dead, and nothing opened). The first look
	// says nothing of a seat it left, as we didn't see it sit.
	constexpr Said Watch(Seat& a_seat, const Look& a_look, Clock::time_point a_now)
	{
		const std::uint32_t now = a_look.ambush && a_look.alive ? a_look.furniture : 0;
		Said                said;
		if (a_seat.seen && a_seat.furniture != 0 && now != a_seat.furniture && a_look.alive) {
			said = { Say::kOpened, a_seat.furniture };
		}
		if (!a_seat.seen || now != a_seat.furniture) {
			a_seat.since = a_now;
			a_seat.closeSaid = false;
		}
		a_seat.furniture = now;
		a_seat.seen = true;
		if (said.say == Say::kNothing && now != 0 && !a_seat.closeSaid && a_look.sessionOpen.value_or(false) && a_now - a_seat.since >= CLOSE_AFTER) {
			a_seat.closeSaid = true;
			said = { Say::kClosed, now };
		}
		return said;
	}

	// The state that says it.
	constexpr RefState Report(const Said& a_said)
	{
		RefState state;
		state.refId = a_said.furniture;
		state.open = a_said.say == Say::kOpened ? RefState::kYes : RefState::kNo;
		return state;
	}

	// A friend's report counts when they are within this of the furniture. The creature runs in their game, so it is
	// loaded there, within their loaded cells (uGridsToLoad 5, 2.5 cells of 4096 units out, about 14500 corner to
	// corner). A door's ACTIVATION_REACH is for a hand on the door. The Deathclaw comes out while the player is on the
	// museum's roof.
	inline constexpr float REACH = 16384.0f;

	// A furniture just loaded sets its graph up (and from the save, its state) as its 3D comes in, and an event sent then
	// can be lost. Applied once it has been loaded, and our player in the world, this long.
	inline constexpr auto LOAD_SETTLE = std::chrono::seconds(2);

	constexpr bool Settled(std::optional<Clock::time_point> a_loadedAt, Clock::time_point a_inWorldSince, Clock::time_point a_now)
	{
		const auto since = a_loadedAt && *a_loadedAt > a_inWorldSince ? *a_loadedAt : a_inWorldSince;
		return a_now - since >= LOAD_SETTLE;
	}

	// What our game does with the session's state of an ambush furniture.
	enum class Apply
	{
		kDrop,   // nothing to do, as it says neither or the furniture has no graph to play it on
		kWait,   // not loaded yet, or only just
		kOpen,   // play "Open"
		kReset,  // play "Reset"
	};

	constexpr Apply Decide(const RefState& a_state, bool a_loaded, bool a_settled, bool a_graph)
	{
		if (a_state.open == RefState::kUnknown) {
			return Apply::kDrop;
		}
		if (!a_loaded || !a_settled) {
			return Apply::kWait;
		}
		if (!a_graph) {
			return Apply::kDrop;
		}
		return a_state.open == RefState::kYes ? Apply::kOpen : Apply::kReset;
	}

	// The graph events for it in the order tried, the Deathclaw manhole's spelling and then the generic ambush graph's.
	struct Events
	{
		const char* first;
		const char* second;
	};

	constexpr Events EventsFor(Apply a_apply)
	{
		return a_apply == Apply::kOpen ? Events{ "Open", "open" } : Events{ "Reset", "reset" };
	}
}
