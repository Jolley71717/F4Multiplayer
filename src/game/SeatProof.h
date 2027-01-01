#pragma once

#include <string>
#include <string_view>

// Dev only (seatproof): our player in an invisible chair of ours that is moved at a car's speed, to see whether the engine keeps
// them in it, and what it does as the chair passes from cell to cell. Main thread.
namespace SeatProof
{
	// "sit", "go <units a second> <seconds> [turn, degrees a second] [alone|put|ghost]", "up", "state", "end".
	std::string Command(std::string_view a_args);

	void Frame();
}
