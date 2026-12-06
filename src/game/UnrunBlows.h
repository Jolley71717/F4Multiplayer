#pragma once

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <unordered_map>

// Our player's hits on an NPC nobody runs as our game knows (specs/tla/NpcBlow.tla, finding 3 and fix "handoffhit").
//
// While nobody runs an NPC (it has just loaded in both games, or its runner let it go), every game's own copy is real:
// our player's hit takes its health down here, and its claim asks the server for it. When another game's offer was there
// first, the server grants that game, refuses ours (the grant's cooldown), and no damage was sent for a hit on an NPC
// nobody ran; the new runner's health reports then stood our copy back up. The hit was lost: the NPC took it in our
// world only, for a moment.
//
// So the health it stood at before our player's first such hit is booked, and when the owners message names another
// game, what it lost here since goes to that game as damage, not numbered (seq 0: taken off there, no answer), as
// WorldSync's kReportDamage. Named ours, it is forgotten: it was real here. Named nobody, it waits. A death here was
// reported with it, so a dead one sends nothing. Pure, so it can be tested without the game.
namespace UnrunBlows
{
	using Clock = std::chrono::steady_clock;

	constexpr Clock::duration KEEP = std::chrono::seconds{ 10 };  // longer than a claim's answer takes (a round trip)
	constexpr float           MIN_DROP = 0.001f;                   // of the maximum: less is a rounding, not a blow
	constexpr std::size_t     MAX_TRACKED = 256;                   // a guard

	class Book
	{
	public:
		// Our player hit the NPC (by its session id), which nobody runs as our table has it: a_after its health fraction
		// now, a_took the fraction the hit took (its HitData figure over the maximum, 0 when unknown).
		void OurHit(std::uint32_t a_id, float a_after, float a_took, Clock::time_point a_now)
		{
			if (auto it = entries.find(a_id); it != entries.end()) {
				it->second.at = a_now;  // the health before the first hit stands
				return;
			}
			if (entries.size() >= MAX_TRACKED) {
				Expire(a_now);
				if (entries.size() >= MAX_TRACKED) {
					return;
				}
			}
			entries[a_id] = Entry{ .before = std::clamp(a_after + (std::max)(a_took, 0.0f), 0.0f, 1.0f), .at = a_now };
			++booked;
		}

		// The owners message named a_owner for it (0: nobody; a_local: our game). a_now its health fraction here, none when
		// it is dead or not to be read. The fraction to send the new runner as damage, if any.
		std::optional<float> Named(std::uint32_t a_id, std::uint32_t a_owner, std::uint32_t a_local, std::optional<float> a_health)
		{
			const auto it = entries.find(a_id);
			if (it == entries.end() || a_owner == 0) {
				return std::nullopt;
			}
			const float before = it->second.before;
			entries.erase(it);
			if (a_owner == a_local || !a_health) {
				return std::nullopt;
			}
			const float drop = before - std::clamp(*a_health, 0.0f, 1.0f);
			if (drop < MIN_DROP) {
				return std::nullopt;
			}
			++sent;
			return (std::min)(drop, 1.0f);
		}

		void Forget(std::uint32_t a_id) { entries.erase(a_id); }

		void Expire(Clock::time_point a_now)
		{
			std::erase_if(entries, [&](const auto& a_entry) { return a_now - a_entry.second.at >= KEEP; });
		}

		void Clear() { entries.clear(); }

		[[nodiscard]] std::size_t   Size() const { return entries.size(); }
		[[nodiscard]] std::uint32_t Booked() const { return booked; }
		[[nodiscard]] std::uint32_t Sent() const { return sent; }

	private:
		struct Entry
		{
			float             before = 1.0f;  // its health fraction before our player's first hit
			Clock::time_point at{};           // our player's last hit on it
		};

		std::unordered_map<std::uint32_t, Entry> entries;
		std::uint32_t                            booked = 0;
		std::uint32_t                            sent = 0;
	};
}
