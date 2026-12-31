#pragma once

#include "steam/SteamApi.h"

namespace SteamApi
{
	// Calls a_fn(message) for every waiting message on a channel. Steam's memory for each is let go of whatever a_fn makes of
	// it: one it takes, one it refuses or can't read, and the rest of them when it throws.
	template <class Fn>
	void DrainMessages(const Api* a_api, int a_channel, Fn&& a_fn)
	{
		constexpr int BATCH = 64;

		struct Waiting
		{
			const Api*          api;
			NetworkingMessage** next;
			NetworkingMessage** end;

			void Release()
			{
				if (const auto message = *next++) {
					api->ReleaseMessage(message);
				}
			}

			~Waiting()
			{
				while (next != end) {
					Release();
				}
			}
		};

		NetworkingMessage* messages[BATCH]{};
		int                count = 0;
		do {
			count = a_api->ReceiveMessagesOnChannel(a_api->messages, a_channel, messages, BATCH);
			Waiting waiting{ a_api, messages, messages + (count > 0 ? count : 0) };
			while (waiting.next != waiting.end) {
				if (*waiting.next) {
					a_fn(static_cast<const NetworkingMessage&>(**waiting.next));
				}
				waiting.Release();
			}
		} while (count == BATCH);
	}
}
