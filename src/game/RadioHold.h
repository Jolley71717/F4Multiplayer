#pragma once

#include <cstdint>
#include <string>

// A station's own scene held still while this game plays somebody else's broadcast on it: its radio action runs and does nothing, so
// no line is chosen, no fragment runs and no phase goes by. The game's own StartAction and UpdateAction of a radio action are
// wrapped for it, from the first hold on (so far only the dev channel asks for one). Never a scene stopped, started or paused, nor its
// phase written. All on the main thread.
namespace RadioHold
{
	// Holds the station (its transmitter's form ID): what its own broadcast plays now is ended and every radio action it starts
	// from here on is held, while somebody here listens. "" or why not.
	[[nodiscard]] std::string Hold(RE::TESObjectREFR* a_transmitter);

	// Lets it go: its scene skips the rest of its round without a sound and goes on aloud with the next (RadioRules::SkipEnds).
	void Release(std::uint32_t a_station);

	[[nodiscard]] bool IsHeld(std::uint32_t a_station);                      // asked to hold it
	[[nodiscard]] bool IsHeld(const RE::BGSSceneAction* a_action);           // that action is held now

	// Forgets the actions the game ended by itself. Once a frame.
	void Frame();

	// Before a load: the saved scenes know nothing of a hold.
	void BeforeLoad();
}
