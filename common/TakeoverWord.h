#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <unordered_map>

// The old runner's word on an NPC taken over (specs/tla/NpcBlow.tla, NpcBlow_TakeoverWear and fix "lastword").
//
// A health report from a game that no longer runs the NPC is dropped: passed on, a report from before a takeover set the
// new runner's NPC back to that older health, undoing the very hit that took it over. But such a report is also the only
// word of what the old runner dealt since its last report (a friend's grenade, fire, an NPC's blows: only the runner deals
// those), and the new runner's copy may not have it. So for WINDOW after a takeover the report of the game it took the NPC
// from goes to the new runner alone, whose game takes off what it says the NPC lost beyond its own reading and never sets
// the NPC by it (src/game/HandOverWord.h). Any other game's stale report, or one after the window, is dropped as before.
// Pure, so it can be tested without the server.
namespace TakeoverWord
{
	using Clock = std::chrono::steady_clock;

	// The old runner hears of the takeover and sends its last reading at once: a trip each way, and a frame.
	constexpr Clock::duration WINDOW = std::chrono::seconds{ 2 };
	constexpr std::size_t     MAX_TRACKED = 256;  // a guard: takeovers at most every takeoverCooldown per NPC

	class Book
	{
	public:
		// a_ref was granted to player a_to now, taken over from player a_from's game.
		void Granted(std::uint32_t a_ref, std::uint32_t a_from, std::uint32_t a_to, Clock::time_point a_now)
		{
			if (a_from == 0 || a_from == a_to) {
				entries.erase(a_ref);
				return;
			}
			if (!entries.contains(a_ref) && entries.size() >= MAX_TRACKED) {
				Expire(a_now);
				if (entries.size() >= MAX_TRACKED) {
					return;
				}
			}
			entries.insert_or_assign(a_ref, Entry{ a_from, a_to, a_now });
		}

		// A health report on a_ref from player a_sender, which player a_owner runs now as the server has it: whether it goes
		// to a_owner alone, as the old runner's word.
		[[nodiscard]] bool Forward(std::uint32_t a_ref, std::uint32_t a_sender, std::uint32_t a_owner, Clock::time_point a_now) const
		{
			const auto it = entries.find(a_ref);
			return it != entries.end() && it->second.from == a_sender && it->second.to == a_owner && a_now - it->second.at < WINDOW;
		}

		void Forget(std::uint32_t a_ref) { entries.erase(a_ref); }

		void Expire(Clock::time_point a_now)
		{
			std::erase_if(entries, [&](const auto& a_entry) { return a_now - a_entry.second.at >= WINDOW; });
		}

		void Clear() { entries.clear(); }

		[[nodiscard]] std::size_t Size() const { return entries.size(); }

	private:
		struct Entry
		{
			std::uint32_t     from = 0;
			std::uint32_t     to = 0;
			Clock::time_point at{};
		};

		std::unordered_map<std::uint32_t, Entry> entries;
	};
}
