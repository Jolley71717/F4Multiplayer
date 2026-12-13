#pragma once

#include <cstdint>
#include <optional>

// A map marker's flags as MapShare counts them. A friend's marker is put on our map with the console's showmap (+5C8770,
// ID 2204588: it sets the marker visible, and can-travel when asked, and records the change for the save, the reason
// it is the console's), which is queued: it runs in the walk of the console queue after the frame's work (ConsoleQueue).
// Read right after it was asked for, the marker still had its old flags; the next poll then took the flags the command
// set as our own discovery and sent the friend's marker back to everyone. So the flags the command will leave are
// written down as it is asked for, and a poll counts them until it reads them. Kept free of the game so it can be tested.
namespace MapFlags
{
	inline constexpr std::uint8_t VISIBLE = 0x01;
	inline constexpr std::uint8_t CAN_TRAVEL = 0x02;  // discovered
	inline constexpr std::uint8_t SHARED = VISIBLE | CAN_TRAVEL;

	// What showmap leaves a marker with a_flags at: visible, and can-travel when a_travel.
	constexpr std::uint8_t AfterShowMap(std::uint8_t a_flags, bool a_travel)
	{
		return static_cast<std::uint8_t>(a_flags | VISIBLE | (a_travel ? CAN_TRAVEL : 0));
	}

	struct Counted
	{
		std::uint8_t flags = 0;  // what a poll counts the marker at
		bool         landed = true;  // the showmap on its way has set what it will (or none was on its way)
	};

	// A marker read at a_read, with a_landing the flags a showmap of ours on its way will leave it at (none: none is).
	constexpr Counted Count(std::uint8_t a_read, std::optional<std::uint8_t> a_landing)
	{
		if (!a_landing) {
			return { a_read, true };
		}
		return { static_cast<std::uint8_t>(a_read | *a_landing), (a_read & *a_landing) == *a_landing };
	}

	// What a poll reports as our own discovery: the flags it counts now that it hadn't counted before.
	constexpr std::uint8_t Gained(std::uint8_t a_counted, std::uint8_t a_last)
	{
		return static_cast<std::uint8_t>(a_counted & ~a_last);
	}
}
