#pragma once

#include <cstddef>
#include <cstdint>
#include <unordered_map>

#include "Protocol.h"

// The server's book of the furniture NPCs sit or lie in (Protocol::NpcSeat): the latest word of the game that runs each,
// told to the others as it changes and to a joiner. Only NPCs in a seat have an entry. One goes as another game runs the
// NPC, or none does, and as it dies or is gone: the next game to run it says its own. Never saved with the session. Kept
// free of the server's loop so it can be tested.
namespace NpcSeats
{
	// NPCs in a seat at once, at most: a few settlements' settlers. One past it is not told on either, or its copies would sit
	// in friends' games with nothing here to say later that it got up.
	inline constexpr std::size_t MAX_SEATS = 1024;

	enum class Verdict : std::uint8_t
	{
		kSame,     // nothing new: not told on
		kKept,     // in that seat now
		kCleared,  // in none any more
		kFull,     // MAX_SEATS others are kept
	};

	class Book
	{
	public:
		Verdict Judge(const Protocol::NpcSeat& a_report)
		{
			const auto it = seats.find(a_report.refId);
			if (!a_report.seat) {
				if (it == seats.end()) {
					return Verdict::kSame;
				}
				seats.erase(it);
				return Verdict::kCleared;
			}
			if (it != seats.end()) {
				if (it->second == *a_report.seat) {
					return Verdict::kSame;
				}
				it->second = *a_report.seat;
				return Verdict::kKept;
			}
			if (seats.size() >= MAX_SEATS) {
				return Verdict::kFull;
			}
			seats.emplace(a_report.refId, *a_report.seat);
			return Verdict::kKept;
		}

		// What a joiner is told.
		[[nodiscard]] const std::unordered_map<std::uint32_t, Protocol::Seat>& All() const { return seats; }

		// Another game runs it now, or none does, or it is dead or gone.
		void Forget(std::uint32_t a_refId) { seats.erase(a_refId); }

		void Clear() { seats.clear(); }

	private:
		std::unordered_map<std::uint32_t, Protocol::Seat> seats;
	};
}
