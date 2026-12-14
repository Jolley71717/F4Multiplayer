#pragma once

#include <cstdint>
#include <cstring>
#include <optional>
#include <string_view>

// The one way another part of the game process tells the trace about a point in its own code (docs/ENGINE-TRACE.md,
// "Extracting it as its own mod"): the multiplayer plugin's frame, its queued teardowns and its sync steps, so the ring
// orders the engine's calls against them.
//
// Today the trace is part of the plugin and Mark is a plain call. As a plugin of its own it would take the same thing as
// an F4SE message (F4SE::MessagingInterface::Dispatch to RECEIVER, type MARK_MESSAGE, a MarkMessage as the data): F4SE
// calls the receiver's listener at once, on the sender's thread, so the thread and the frame the trace notes are still
// the sender's. The sender's side then becomes Dispatch in place of the call, nothing else.
namespace Trace
{
	// Stable numbers: a sender and a trace built apart agree on them. A new mark takes the next number; none is reused.
	enum class MarkId : std::uint32_t
	{
		kFrame = 1,          // f4mp_frame: the plugin's frame work on the main thread (extra 0 begins, 1 ends)
		kDisable = 2,        // f4mp_disable: a stand-in or a copy the plugin disables (tag: its form ID)
		kReset3DQueued = 3,  // f4mp_reset3d_queued: a 3D rebuild the plugin queues (tag: whose)
		kDrop3DHold = 4,     // f4mp_drop3d_hold: a 3D drop held (reserved: sent once the plugin holds them)
		kDrop3DRelease = 5,  // f4mp_drop3d_release: ... and let go (reserved likewise)
		kFriendsBlow = 6,    // f4mp_friends_blow: a friend's blow on an NPC we run (tag: the NPC; extra 1: given the engine's hit reaction, 0: not)
		kWsRequest = 7,      // f4mp_ws_request: our game asks the host's game for a workshop change (tag: the host's piece, or the base built; extra: the op)
		kWsServe = 8,        // f4mp_ws_serve: the host's game carries a friend's request out (tag: its piece, for a wire its first end; extra: the op)
		kWsAdopt = 9,        // f4mp_ws_adopt: our piece the host built for us becomes our copy of the host's (tag: our piece)
		kWsCopy = 10,        // f4mp_ws_copy: a copy made of another game's piece (tag: the copy)
		kWsCopyGone = 11,    // f4mp_ws_copy_gone: a copy discarded: scrapped, stored, made again, or the session ended (tag: the copy)
		kLootSent = 12,      // f4mp_loot_sent: our player's container change reported (tag: the container; extra: the item)
		kLootApply = 13,     // f4mp_loot_apply: a friend's container change put in here (tag: the container; extra: the item)
		kMapApply = 14,      // f4mp_map_apply: a friend's map marker discovery queued here (tag: the marker; extra: its flags)
	};

	inline constexpr std::string_view RECEIVER = "F4MPTrace";  // the trace plugin's name, as F4SE's Dispatch takes it
	inline constexpr std::uint32_t    MARK_MESSAGE = 0x4B4D5254;  // "TRMK"
	inline constexpr std::uint32_t    MARK_VERSION = 1;

	// The message's data: 16 bytes, little-endian, no pointers (nothing outlives the call).
	struct MarkMessage
	{
		std::uint32_t version = MARK_VERSION;
		std::uint32_t mark = 0;   // a MarkId
		std::uint32_t tag = 0;    // a form ID, or 0
		std::uint32_t extra = 0;  // the mark's own number (f4mp_frame: 0 begins, 1 ends)
	};
	static_assert(sizeof(MarkMessage) == 16);

	// A message as F4SE hands it over: a MarkMessage of this version, or nothing (another type, a short one, a later version
	// this trace can't read).
	inline std::optional<MarkMessage> ReadMark(std::uint32_t a_type, const void* a_data, std::uint32_t a_length)
	{
		if (a_type != MARK_MESSAGE || !a_data || a_length < sizeof(MarkMessage)) {
			return std::nullopt;
		}
		MarkMessage message;
		std::memcpy(&message, a_data, sizeof(message));
		if (message.version != MARK_VERSION) {
			return std::nullopt;
		}
		return message;
	}

	// The in-process call (Trace.cpp): any thread; one byte read when the trace isn't recording.
	void Mark(MarkId a_mark, std::uint32_t a_tag = 0, std::uint32_t a_extra = 0);
}
