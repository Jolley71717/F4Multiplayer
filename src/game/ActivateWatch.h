#pragma once

#include <optional>
#include <string>

// A dev-channel watch of the player's activate presses, for a crafting bench's lost taps (GitHub #816). After a first
// bench on the rig, a 60-100 ms E or A activated nothing and a 500 ms one went to the hold path with the press's begin
// never seen by the activate handler (its pressSeen byte stayed 0). It changes nothing in the game.
//
// Fallout4.exe 1.11.240: PlayerControls::PerformInputProcessing (+DDBE50, ID 2234814, slot 0 of the vtable at +2571A30)
// hands a frame's input events to the player's handlers only while no menu counts toward menu mode, the player input
// isn't blocked, the Pip-Boy isn't opening, closing or lowered, and the player is out of furniture. Each event then goes
// through the handlers in order (+DDC350, ID 2234816), which stops at the first that marks it handled (+24 == 2). The
// activate handler (+DDF390, ID 2234876, then +DE0E40, ID 2234894) notes a press's begin only from its first event
// (value 1, held 0), and activates on the release only if it noted it. So a tap is lost if its first event is dropped
// by that gate or handled before the activate handler.
//
// Armed, the slot-0 hook logs each button event of the frame that is a press or a release (any user event, so a key
// mapped to something else after a bench shows too): its user event, device, id code, value, held seconds and handled
// mark before and after the player's handlers, with the gate's parts and the activate handler's bytes around it.
namespace ActivateWatch
{
	// At plugin load, with the dev channel on only. False when the slot doesn't hold 1.11.240's function.
	bool Install();

	// What the crosshair is on, as the activate handler reads it: a form id, "none", or "nodata" before a game is loaded.
	std::string CrosshairRef();

	// The same as the reference: null when the crosshair is on nothing, nullopt before a game is loaded. Main thread.
	std::optional<RE::NiPointer<RE::TESObjectREFR>> CrosshairTarget();

	// Dev channel: log for a_seconds (1 to 60), at most 400 lines. Returns what it did.
	std::string Arm(int a_seconds);
}
