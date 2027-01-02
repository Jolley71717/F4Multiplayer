#pragma once

#include "AddressAllowList.h"

#include <cstdint>

// Why a connection to the session server ended before or after it was up (ClientConnection::Failure). Nothing here names an
// address: the log and the menu say what it was. Free of the game, to be tested.
enum class ConnectionFailure : std::uint8_t
{
	kNone,
	kResolve,     // the name could not be found
	kNoAnswer,    // nothing answered in time, or the peer went away before the connection was up
	kLost,        // it was up, and ended
	kNotAllowed,  // the server keeps our address out (its allowed addresses: AddressAllowList::REFUSED)
	kBehind,      // one side had more to send than the connection could carry (steam/SendQueue.h)
};

// Why an ENet connection ended, from whether it was up and the disconnect's data (0 for a plain one).
[[nodiscard]] constexpr ConnectionFailure EnetFailure(bool a_connected, std::uint32_t a_data)
{
	if (a_data == AddressAllowList::REFUSED) {
		return ConnectionFailure::kNotAllowed;
	}
	return a_connected ? ConnectionFailure::kLost : ConnectionFailure::kNoAnswer;
}
