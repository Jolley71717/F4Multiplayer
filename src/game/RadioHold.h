#pragma once

#include <cstdint>
#include <string>

// A station's own scene held still while this game plays somebody else's broadcast on it: its radio action runs and does nothing, so
// no line is chosen, no fragment runs and no phase goes by. The game's own StartAction and UpdateAction of a radio action are
// wrapped for it, from the first hold or a session's first frame on. Never a scene stopped, started or paused, nor its
// phase written. The functions below are the main thread's; the game starts and updates its actions on whichever thread runs its
// quests' job (RadioGate.h), and they are held there just the same.
namespace RadioHold
{
	// Holds the station (its transmitter's form ID): what its own broadcast plays now is ended and every radio action it starts
	// from here on is held, while somebody here listens. "" or why not.
	[[nodiscard]] std::string Hold(RE::TESObjectREFR* a_transmitter);

	// Lets it go: its scene skips the rest of its round without a sound and goes on aloud with the next (RadioRules::SkipEnds).
	void Release(std::uint32_t a_station);

	[[nodiscard]] bool IsHeld(std::uint32_t a_station);                      // asked to hold it
	[[nodiscard]] bool IsHeld(const RE::BGSSceneAction* a_action);           // that action is held now

	// Wraps the radio actions now, and from then on asks a_ask of each action a broadcast is about to start aloud where somebody
	// listens (station, scene, phase): true holds the station from there on. "" or why they can't be wrapped. Unask: no longer asks.
	using Ask = bool (*)(std::uint32_t a_station, std::uint32_t a_scene, std::uint32_t a_phase);
	[[nodiscard]] std::string Wrap(Ask a_ask);
	void                      Unask();

	[[nodiscard]] int OnOtherThreads();  // how many actions the game started off the main thread
	[[nodiscard]] int Late();            // how often the game's thread didn't get our lock in time: a start then goes to the game, and Frame holds it after

	// Forgets the actions the game ended by itself, and holds those of a held station that started past us. Once a frame.
	void Frame();

	// Before a load: the saved scenes know nothing of a hold.
	void BeforeLoad();
}
