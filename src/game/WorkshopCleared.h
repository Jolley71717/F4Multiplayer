#pragma once

#include "Protocol.h"

#include <cstdint>
#include <optional>
#include <string>

// What a friend had scrapped of the settlement's own things at a settlement their game runs, before the session
// (common/ClearedJunk.h): the runner's game tells of it, the others' hide it (ClearedAway.h). WorkshopSync's walk over scrapped
// junk (SavedScraps.h) finds it in the runner's world, and asks for the rest once a frame. Main thread, but for Hides.
namespace WorkshopCleared
{
	// What WorkshopSync knows of the workshop.
	struct Workshop
	{
		std::uint32_t us = 0;  // our player's id
		std::uint32_t (*runnerOf)(std::uint32_t a_bench) = nullptr;                                 // whose game runs the settlement (0: no friend's)
		bool (*isWorkbench)(RE::TESObjectREFR& a_ref) = nullptr;
		bool (*kind)(RE::TESObjectREFR& a_ref) = nullptr;                                           // workshop mode builds or scraps such a thing (no loose junk)
		bool (*scrappable)(RE::TESObjectREFR& a_ref) = nullptr;                                     // our game lets a player scrap this one
		bool (*scripted)(RE::TESObjectREFR& a_ref) = nullptr;
		bool (*holdsItems)(RE::TESObjectREFR& a_ref) = nullptr;
		bool (*inArea)(const RE::TESObjectREFR& a_bench, const RE::TESObjectREFR& a_ref) = nullptr;  // in that workbench's cell or worldspace, and in its build area
	};

	// The walk's finds at a settlement our game runs: scrapped in our world,
	void SawScrapped(std::uint32_t a_bench, std::uint32_t a_piece);
	// ...or standing, though the session may have it as scrapped at one our game runs (an older save was loaded).
	void SawStanding(const Workshop& a_workshop, std::uint32_t a_piece);
	// The next message to send of it; none when all is told.
	[[nodiscard]] std::optional<Protocol::ClearedPieces> Next();

	// What the server passes on of a settlement a friend's game runs.
	void OnCleared(const Protocol::ClearedPieces& a_told);
	// Whether the cells are to be walked again: the server told our own game, as it came back, what it had said of its settlement
	// before, which the walk may have passed before that was known.
	[[nodiscard]] bool TakeLookAgain(const Workshop& a_workshop);
	// The settlement's runner is another now: what was known there is forgotten.
	void OnRunner(std::uint32_t a_bench);

	// Hides what is to be hidden, a little a frame, and shows again what no longer is.
	void Frame(const Workshop& a_workshop);
	// Whether our game hides that reference now: not to be picked in workshop mode. Any thread.
	[[nodiscard]] bool Hides(std::uint32_t a_ref);

	// Leaving the session: all of it is shown again and forgotten.
	void Leave();
	// The world is gone (a save loads): shown again; what the session knows stays, and what waited to be told is found anew.
	void ForgetWorld();

	// Why our game would hide that thing at the workbench's settlement, or leave it standing (ClearedAway::NameOf's words), whoever
	// runs it. For the dev command.
	[[nodiscard]] const char* WhatOf(const Workshop& a_workshop, const RE::TESObjectREFR& a_bench, RE::TESObjectREFR& a_ref);
	// For the dev command wsputaway.
	[[nodiscard]] std::string Describe();
}
