#pragma once

#include <algorithm>
#include <chrono>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <map>
#include <unordered_map>

// The strangers of a server's run: players whom the transport didn't know as the host's friends while the game was listed
// for anyone to find (common/SessionListing.h). Each is let in by the host's own word, and stays a stranger for the run,
// also once the game is no longer listed.
//
// Who a stranger is, is what their connection says (a_who: the transport's account, or their address's source), never what
// their game says of itself. In memory only: nothing of a stranger's account is saved. Free of the server, for the tests.
class StrangerBook
{
public:
	using Clock = std::chrono::steady_clock;

	static constexpr std::chrono::minutes AFTER_TURNED_AWAY{ 10 };  // turned away or kicked once; a second time: for the run
	static constexpr std::chrono::minutes AFTER_UNANSWERED{ 1 };    // the host didn't answer, or they left while waiting
	static constexpr int                  LAST_TURNED_AWAY = 2;
	static constexpr std::size_t          MAX_ASKERS = 4096;
	static constexpr std::size_t          MAX_SEATS = 1024;

	enum class Ask : std::uint8_t
	{
		kMay,
		kTurnedAway,  // the host said no a short while ago, or twice
		kUnanswered,  // the host didn't say anything a moment ago
	};

	[[nodiscard]] Ask MayAsk(std::uint64_t a_who, Clock::time_point a_now) const
	{
		const auto it = askers.find(a_who);
		if (it == askers.end()) {
			return Ask::kMay;
		}
		const auto& asker = it->second;
		if (asker.turnedAway >= LAST_TURNED_AWAY || a_now < asker.turnedAwayUntil) {
			return Ask::kTurnedAway;
		}
		return a_now < asker.unansweredUntil ? Ask::kUnanswered : Ask::kMay;
	}

	// The host turned them away, or removed them from the session.
	void TurnedAway(std::uint64_t a_who, Clock::time_point a_now)
	{
		auto& asker = Touch(a_who, a_now);
		asker.turnedAway = (std::min)(asker.turnedAway + 1, LAST_TURNED_AWAY);
		asker.turnedAwayUntil = a_now + AFTER_TURNED_AWAY;
	}

	void Unanswered(std::uint64_t a_who, Clock::time_point a_now) { Touch(a_who, a_now).unansweredUntil = a_now + AFTER_UNANSWERED; }

	// A stranger's place in the session: the identity the server knows them by, which it made up for them, and their player
	// number. A stranger's own game says an identity too, but it can say anyone's.
	struct Seat
	{
		std::uint64_t identity = 0;
		std::uint32_t player = 0;
		std::uint64_t given = 0;  // the how-manieth
	};

	// The seat of who a connection is. a_said tells two players at one address apart (0 where the transport names an account).
	[[nodiscard]] const Seat* SeatOf(std::uint64_t a_who, std::uint64_t a_said) const
	{
		const auto it = seats.find({ a_who, a_said });
		return it != seats.end() ? &it->second : nullptr;
	}

	void Give(std::uint64_t a_who, std::uint64_t a_said, std::uint64_t a_identity, std::uint32_t a_player)
	{
		if (seats.size() >= MAX_SEATS && !seats.contains({ a_who, a_said })) {
			seats.erase(std::ranges::min_element(seats, {}, [](const auto& a_entry) { return a_entry.second.given; }));
		}
		seats[{ a_who, a_said }] = { a_identity, a_player, ++given };
	}

	// Whether anyone of a_who was let in as a stranger this run.
	[[nodiscard]] bool Knows(std::uint64_t a_who) const
	{
		const auto it = seats.lower_bound({ a_who, 0 });
		return it != seats.end() && it->first.who == a_who;
	}

	[[nodiscard]] std::size_t Askers() const { return askers.size(); }
	[[nodiscard]] std::size_t Seats() const { return seats.size(); }

private:
	struct Asker
	{
		int               turnedAway = 0;
		Clock::time_point turnedAwayUntil{};
		Clock::time_point unansweredUntil{};
		Clock::time_point lastSeen{};
	};

	struct Key
	{
		std::uint64_t who = 0;
		std::uint64_t said = 0;

		auto operator<=>(const Key&) const = default;
	};

	Asker& Touch(std::uint64_t a_who, Clock::time_point a_now)
	{
		if (askers.size() >= MAX_ASKERS && !askers.contains(a_who)) {
			// Full: whoever was turned away least often makes room, and of those the one unheard of longest.
			askers.erase(std::ranges::min_element(askers, [](const auto& a_one, const auto& a_other) {
				return a_one.second.turnedAway != a_other.second.turnedAway ? a_one.second.turnedAway < a_other.second.turnedAway : a_one.second.lastSeen < a_other.second.lastSeen;
			}));
		}
		auto& asker = askers[a_who];
		asker.lastSeen = a_now;
		return asker;
	}

	std::unordered_map<std::uint64_t, Asker> askers;
	std::map<Key, Seat>                      seats;
	std::uint64_t                            given = 0;
};
