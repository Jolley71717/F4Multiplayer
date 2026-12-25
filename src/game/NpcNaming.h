#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

// The name a player gave an NPC, on its reference in our game (common/NpcNames.h). The robot workbench writes it with
// ExtraDataList::SetOverrideName on the robot's own extra data (RobotModMenu's 45th virtual, +AF61A0, ID 2224395), and
// TESObjectREFR::GetDisplayFullName (+513630, ID 2201126) reads it for the activation text, a dialogue's speaker, hit
// messages and the workbench's own list. The game saves it with the reference (+2AD110, ID 2191326). Main thread.
namespace NpcNaming
{
	// The player's name on it, cleaned as the wire has it ("" none). Nothing when its name is a quest's or a message's text
	// (a provisioner's), which SetOverrideName leaves alone (+2ACAA0, ID 2191320).
	[[nodiscard]] std::optional<std::string> Read(RE::TESObjectREFR* a_ref);

	// Puts a cleaned name on it, or takes the player's name off (""). False when its name is a quest's or a message's text.
	bool Put(RE::TESObjectREFR* a_ref, const std::string& a_name);

	// What a log line calls it: its base's name when a player named it, never the text they typed.
	[[nodiscard]] std::string LogName(RE::TESObjectREFR* a_ref);

	// The dev channel's npcname: what the reference shows, and whether a player's name is on it. With a_text, that name is
	// written as the robot workbench writes it, uncleaned ("-" takes it off).
	[[nodiscard]] std::string Command(RE::TESObjectREFR* a_ref, std::string_view a_text);
}
