#pragma once

#include "Protocol.h"
#include "game/RemoteEdits.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

// Our player's parked power armor, every suit of it, and the friends' own suits among the frames a plugin placed (SuitBook.h, FrameShare::Double).
// Main thread, but for the save's record and OnPutIn.
namespace ParkedSuits
{
	// Each frame, in a session or not: a suit used while playing alone is theirs in the next session too.
	void Frame(bool a_inSession);

	// Whether a frame standing here is our player's own: in the book, or parked in their settlement (it is written down then).
	[[nodiscard]] bool Mine(RE::TESObjectREFR* a_frame);

	// Our player put something into a container (any thread). A frame among them is theirs from now on.
	void OnPutIn(std::uint32_t a_container);

	// What a friend's game says a frame a plugin placed holds: that frame is that friend's own suit (their game tells it of no other).
	void OnFrameKit(const Protocol::FrameKit& a_kit);

	// A friend's game's word of where a frame a plugin placed stands: taken when it is that friend's own suit, which is shown as
	// a copy there (Spawns::PlacedSuit). False: not told as a suit of theirs (yet), or no frame at all. Ours is moved for neither.
	bool TakesState(const Protocol::ActorState& a_state, std::uint32_t a_owner);

	// The host's game: an NPC it runs is in this frame a plugin placed. Once they are out of it, the others are told where they left
	// it, unless a player ever used it (Protocol::FrameKit::left).
	void OnNpcIn(std::uint32_t a_frame);

	// Whether our own frame of that id stands at a_spot and is not to be hidden: no copy goes into it (FrameShare::KeepsSpot).
	[[nodiscard]] bool KeepsSpot(std::uint32_t a_id, const RemoteEdits::Spot& a_spot);

	// Our own frames not drawn now, each with the friend's copy standing on it: a press on one is meant for that copy.
	[[nodiscard]] std::vector<std::pair<std::uint32_t, RE::ObjectRefHandle>> Hidden();

	std::vector<std::vector<std::uint8_t>> TakeOutgoing();

	void OnGameLoaded();
	void Reset();             // the session is left

	std::vector<std::uint8_t> SaveRecord();
	// a_resolve: an id of the save as it is now (another load order), none for a plugin that is gone.
	void                      LoadRecord(std::span<const std::uint8_t> a_bytes, const std::function<std::optional<std::uint32_t>(std::uint32_t)>& a_resolve);
	void                      RevertRecord();
	// When each was used last, in a record of its own (SuitBook::EncodeTimes), read after the suits'.
	std::vector<std::uint8_t> SaveTimes();
	void                      LoadTimes(std::span<const std::uint8_t> a_bytes, const std::function<std::optional<std::uint32_t>(std::uint32_t)>& a_resolve);

	std::string Describe();
	std::string DescribeFrame(RE::TESObjectREFR* a_frame);  // dev `mirror`: what the hiding of ours goes by
}
