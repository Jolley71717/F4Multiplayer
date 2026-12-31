#pragma once

#include "Protocol.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

// Our player's parked power armor, every suit of it, and what a friend's frame of our world looks like (SuitBook.h).
// Main thread, but for the save's record and OnPutIn.
namespace ParkedSuits
{
	// Each frame, in a session or not: a suit used while playing alone is theirs in the next session too.
	void Frame(bool a_inSession);

	// Whether a frame standing here is our player's own: in the book, or parked in their settlement (it is written down then).
	[[nodiscard]] bool Mine(RE::TESObjectREFR* a_frame);

	// Our player put something into a container (any thread). A frame among them is theirs from now on.
	void OnPutIn(std::uint32_t a_container);

	// What a friend's game says a frame a plugin placed holds.
	void OnFrameKit(const Protocol::FrameKit& a_kit);

	std::vector<std::vector<std::uint8_t>> TakeOutgoing();

	void BeforeSaveOrLoad();  // no save holds a friend's pieces drawn on a frame of ours
	void OnGameLoaded();
	void Reset();             // the session is left

	std::vector<std::uint8_t> SaveRecord();
	// a_resolve: an id of the save as it is now (another load order), none for a plugin that is gone.
	void                      LoadRecord(std::span<const std::uint8_t> a_bytes, const std::function<std::optional<std::uint32_t>(std::uint32_t)>& a_resolve);
	void                      RevertRecord();

	std::string Describe();
}
