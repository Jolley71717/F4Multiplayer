#pragma once

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <span>
#include <vector>

// What Steam would not take yet. Steam lets so many bytes wait for one player (512 KB by default) and refuses the next
// message past that, a reliable one too: nobody sends it again but us. A very built-up session's world is more than that at
// once. So a reliable message Steam refuses for that waits here, with everything reliable after it, in order, and is
// offered again. One for each connection, and gone with it. Pure, so it can be tested without Steam.
namespace SteamTransport
{
	// What Steam said to one message.
	enum class Answer
	{
		kTaken,
		kFull,     // its limit for that player is reached: later
		kRefused,  // anything else (no connection): no use offering it again
	};

	enum class SendResult
	{
		kOk,        // taken, or waiting
		kBehind,    // more waits than MAX_WAITING: the other side can't keep up
		kTooLarge,  // Steam takes no message that large, ever
		kBroken,    // Steam refused it for good
	};

	class SendQueue
	{
	public:
		using Clock = std::chrono::steady_clock;

		// Steam's limit for one message is 512 KB, and so is what it lets wait, in which it counts 5 bytes of its own for each
		// message (P2PMessageHeader in Valve's csteamnetworkingmessages.cpp): one larger than this is refused even by an empty
		// queue, as full, and would be offered for ever.
		static constexpr std::size_t STEAM_HEADER = 5;
		static constexpr std::size_t MAX_MESSAGE_SIZE = 512 * 1024 - STEAM_HEADER;
		static constexpr std::size_t MAX_WAITING = 8 * 1024 * 1024;       // about half a minute of what Steam sends a second
		static constexpr std::size_t OVERHEAD = 64;                       // counted for each message beside its bytes
		static constexpr auto        AGAIN = std::chrono::milliseconds{ 10 };  // after a refusal (256 KB a second frees 2.6 KB in it)
		static constexpr int         MOST_AT_ONCE = 64;                   // messages offered at one Pump

		// For the status line. All but waiting are of the whole connection.
		struct Counts
		{
			std::size_t waiting = 0;   // bytes, OVERHEAD included
			std::size_t most = 0;      // that ever waited
			std::size_t largest = 0;   // one message's bytes
			std::size_t refusals = 0;  // times Steam was full

			bool operator==(const Counts&) const = default;
		};

		// A reliable message: to Steam through a_send(channel, bytes) -> Answer, or behind those that wait.
		template <class Send>
		[[nodiscard]] SendResult Reliable(int a_channel, std::span<const std::uint8_t> a_data, Clock::time_point a_now, Send&& a_send)
		{
			if (a_data.size() > MAX_MESSAGE_SIZE) {
				return SendResult::kTooLarge;
			}
			largest = (std::max)(largest, a_data.size());
			if (waiting.empty()) {
				switch (a_send(a_channel, a_data)) {
				case Answer::kTaken:
					return SendResult::kOk;
				case Answer::kRefused:
					return SendResult::kBroken;
				case Answer::kFull:
					++refusals;
					next = a_now + AGAIN;
					break;
				}
			}
			if (bytes + a_data.size() + OVERHEAD > MAX_WAITING) {
				return SendResult::kBehind;
			}
			waiting.push_back({ a_channel, { a_data.begin(), a_data.end() } });
			bytes += a_data.size() + OVERHEAD;
			most = (std::max)(most, bytes);
			return SendResult::kOk;
		}

		// Offers those that wait again, oldest first, until Steam is full once more.
		template <class Send>
		[[nodiscard]] SendResult Pump(Clock::time_point a_now, Send&& a_send)
		{
			if (waiting.empty() || a_now < next) {
				return SendResult::kOk;
			}
			for (int i = 0; i < MOST_AT_ONCE && !waiting.empty(); ++i) {
				const auto& message = waiting.front();
				switch (a_send(message.channel, std::span<const std::uint8_t>{ message.data })) {
				case Answer::kTaken:
					bytes -= message.data.size() + OVERHEAD;
					waiting.pop_front();
					break;
				case Answer::kRefused:
					return SendResult::kBroken;
				case Answer::kFull:
					++refusals;
					next = a_now + AGAIN;
					return SendResult::kOk;
				}
			}
			return SendResult::kOk;
		}

		[[nodiscard]] bool        Waiting() const { return !waiting.empty(); }
		[[nodiscard]] std::size_t Bytes() const { return bytes; }
		[[nodiscard]] Counts      Numbers() const { return { bytes, most, largest, refusals }; }

		void Clear()
		{
			waiting.clear();
			bytes = 0;
		}

	private:
		struct Message
		{
			int                       channel;
			std::vector<std::uint8_t> data;
		};

		std::deque<Message> waiting;
		std::size_t         bytes = 0;
		std::size_t         most = 0;
		std::size_t         largest = 0;
		std::size_t         refusals = 0;
		Clock::time_point   next{};
	};
}
