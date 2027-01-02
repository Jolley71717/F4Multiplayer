#pragma once

#include "steam/SteamApi.h"

#include <charconv>
#include <cstdint>
#include <string_view>

namespace SteamTransport
{
	// Steam's own connection with somebody, as it says it is now.
	struct SteamsConnection
	{
		int           state = 0;   // SteamApi::ConnectionStatus::state
		std::uint32_t number = 0;  // 0: none, or Steam doesn't say
	};

	// Steam's description has the connection's number behind its first '#'. The rest names whom it is with and is never shown.
	inline std::uint32_t NumberIn(std::string_view a_description)
	{
		std::uint32_t number = 0;
		if (const auto at = a_description.find('#'); at != std::string_view::npos) {
			std::from_chars(a_description.data() + at + 1, a_description.data() + a_description.size(), number);
		}
		return number;
	}

	inline SteamsConnection ConnectionWith(const SteamApi::Api* a_api, SteamApi::SteamId a_with)
	{
		if (!a_api->GetSessionConnectionInfo) {
			return {};
		}
		const auto               identity = SteamApi::IdentityOf(a_with);
		SteamApi::ConnectionInfo info;
		const int                state = a_api->GetSessionConnectionInfo(a_api->messages, &identity, &info, nullptr);
		info.description[sizeof(info.description) - 1] = '\0';
		return { state, NumberIn(info.description) };
	}

	// Whether Steam's connection is still the one ours began on. When Steam's breaks, what was on its way is gone, and only the
	// side it came from is refused its next message. Even that is not certain: the other side may have nothing on its way, gets
	// a new connection without a word, and that one coming in clears the refusal here. So each side looks before every
	// reliable message it sends and for every message it takes, and ends ours when the number is another.
	class SameLine
	{
	public:
		// False: it is another one, or none any more. Always true while Steam has said no number for one that is up.
		bool Holds(const SteamApi::Api* a_api, SteamApi::SteamId a_with)
		{
			const auto now = ConnectionWith(a_api, a_with);
			if (first == 0) {
				// (Before it is up its number may still change: both sides may have begun one.)
				first = now.state == SteamApi::CONNECTION_CONNECTED ? now.number : 0;
				return true;
			}
			return now.number == first;
		}

	private:
		std::uint32_t first = 0;
	};
}
