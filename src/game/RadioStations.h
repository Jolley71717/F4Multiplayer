#pragma once

#include "RadioRules.h"

#include <cstdint>
#include <string>
#include <vector>

// Which scenes of the game broadcast on a station, by the game's data (RadioRules::IsBroadcast): no list of stations. A song counts
// by its length, which the game knows only once its sound is made, so the songs are measured first, a few a frame.
namespace RadioStations
{
	// Every scene of the quests that run or ran with a radio action that isn't the player's (a holotape's is), by form ID. A quest
	// started since is found within a second. Main thread, game data ready.
	[[nodiscard]] const std::vector<std::uint32_t>& Scenes();

	[[nodiscard]] bool IsRadioAction(const RE::BGSSceneAction* a_action);  // and not the player's
	[[nodiscard]] bool IsLine(const RE::BGSSceneActionRadio& a_action);     // a DJ's line, not a sound of its own

	// Starts measuring the songs, those of stations found later too; Frame goes on with it. Measured: nothing is left to measure now.
	void Measure();
	void Frame();
	[[nodiscard]] bool Measured();

	// Whether what a_quest's scenes put on that alias is a broadcast. False until its songs are measured.
	[[nodiscard]] bool IsBroadcast(const RE::TESQuest* a_quest, std::uint32_t a_alias);

	// The transmitters of the broadcasts there are now that this game shares (RadioRules::GoesAlong), each once.
	[[nodiscard]] std::vector<RE::NiPointer<RE::TESObjectREFR>> Broadcasters(const RadioRules::Sharing& a_sharing);

	// Dev: a line for each quest's station, or how far the measuring is.
	[[nodiscard]] std::string Describe();
}
