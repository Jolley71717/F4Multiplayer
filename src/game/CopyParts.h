#pragma once

#include "game/CopyPartsRules.h"

#include <functional>
#include <vector>

// The engine side of CopyPartsRules.h: the parts a copy's own script places at it (an elevator's buttons). Main thread.
namespace CopyParts
{
	// Whether a_base carries the script, or one extending it.
	[[nodiscard]] bool Carries(const RE::TESForm* a_base);
	// The script's state on the copy.
	[[nodiscard]] Facts FactsOf(RE::TESObjectREFR* a_copy);
	// Queues the event on the copy's script. a_done: it has run, or the VM dropped it (on a thread of the VM's).
	bool Give(RE::TESObjectREFR& a_copy, std::function<void()> a_done);
	// The copy was moved: its script puts the parts that aren't on it back at their nodes. Nothing for a copy without it.
	void Moved(RE::TESObjectREFR& a_copy);
	// The references a_piece's script placed and linked to it (a_isPart(ref) says which are).
	[[nodiscard]] std::vector<RE::NiPointer<RE::TESObjectREFR>> Of(RE::TESObjectREFR& a_piece, const std::function<bool(RE::TESObjectREFR&)>& a_isPart);
	// Undoes the links between the two, both ways.
	void Unlink(RE::TESObjectREFR& a_piece, RE::TESObjectREFR& a_part);
}
