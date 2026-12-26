#pragma once

#include "Protocol.h"

#include <cstdint>
#include <string>
#include <string_view>

// A lift goes to the same floor in every game (rules in LiftRules.h), and the switch for that and for a stand-in riding our own
// car (PlatformRide.h). Main thread, but for Pressing.
namespace Lifts
{
	// Our player used a_ref: the floor that sends its lift to, or kNone (no lift we know, or a press its script drops). A
	// friend's press that waited for this lift is forgotten: ours came later.
	[[nodiscard]] Protocol::LiftFloor OurPress(RE::TESObjectREFR& a_ref);

	// A friend's press on a_ref, sent with the floor it went to in their game. True: dealt with here (pressed, left alone, or it
	// waits for our car to stop); false: replay it as any button's.
	[[nodiscard]] bool TakePress(RE::TESObjectREFR& a_ref, std::uint32_t a_player, Protocol::LiftFloor a_floor);

	// a_ref is the panel inside a load elevator our player isn't in: a press on it would take them through its door
	// (LiftRules::InSameCar).
	[[nodiscard]] bool TakesUsAway(RE::TESObjectREFR& a_ref);

	void Frame();  // the presses that wait
	void Reset();  // the session ended, or a save is loading

	// On this thread, now, an activate event of ours in our player's name is going out (a lift with doors answers no one else):
	// no act of our player's, so nothing is told of it.
	[[nodiscard]] bool Pressing();

	// For a test (dev `lifts off`): as before, every press replayed and every stand-in where its player reports being.
	[[nodiscard]] bool On();
	std::string        SetTest(std::string_view a_mode);
	std::string        Describe();
}
