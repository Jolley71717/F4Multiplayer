#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <unordered_map>

// The old runner's last word on an NPC our game has just taken over (specs/tla/NpcBlow.tla, NpcBlow_TakeoverWear and
// fix "lastword").
//
// Only the game that runs an NPC deals the blows that are not a player's hit on a copy: a friend's grenade, fire, an
// NPC's or a companion's blows. The other games' copies follow its health reports. When our player's hit takes the NPC
// over, what the old runner dealt since the report our copy last heard reached nobody: the server dropped its reports as
// stale (passed on, a report from before the takeover set the new runner's NPC back up, undoing the very hit that took
// it over). A friend's grenade that went off as our player shot was lost so when a report of the old runner's from just
// before the blast reached our copy after the blast's drop on it (our copy keeps the drop until the runner's next report),
// and the next report, the one with the blast, came too late.
//
// So the server sends the report of the game a takeover took the NPC from, for a moment after it, to the new runner
// alone (common/TakeoverWord.h), and the old runner sends its last reading as it hears it no longer runs it
// (HealthShare::Book::Final). That report says the NPC's health in the old runner's game: every blow it dealt, and the
// hits of ours it took off (each answered "applied"), none of ours it never got. Our NPC stood at a_health as we took it
// over, our hits not taken off there yet came to a_onWay: the NPC as the old runner's word has it is the word less those,
// and when that is lower than what we had, the difference is taken off our NPC. Never raised: our reading had all of our
// hits, and a word that says more is from before one of them, or a smaller blast than ours. Our NPC's own changes since
// the takeover (our player's next shots) stand, as only the difference is taken off. Pure, so it can be tested without
// the game.
namespace HandOverWord
{
	using Clock = std::chrono::steady_clock;

	// How long after the takeover the old runner's word is taken: longer than the server's window (TakeoverWord::WINDOW)
	// and a trip on each side.
	constexpr Clock::duration KEEP = std::chrono::seconds{ 5 };
	constexpr float           MIN_DROP = 0.005f;  // of the maximum, as HealthShare::STEP: less is rounding
	constexpr std::size_t     MAX_TRACKED = 256;  // a guard

	class Book
	{
	public:
		// Our game runs the NPC (by its session id) from now, taken over from player a_from's game. a_health: its health
		// fraction here; a_onWay: what our hits took off our copy that its old runner had not answered as applied (in
		// flight, or booked and not yet sent), as a fraction of the maximum. a_heard: the old runner's last report our copy
		// took, when a blow of ours left to its game (a throw's) came after our hit's claim had gone out
		// (CopyHealth::Book::WordBeforeLateBlow): that game heard of the takeover before the blow's report and never dealt
		// it, so our copy's drop for it is no drop of its, and the base is the report it last made if that is higher.
		void TookOver(std::uint32_t a_id, std::uint32_t a_from, float a_health, float a_onWay, Clock::time_point a_now,
			std::optional<float> a_heard = std::nullopt)
		{
			if (!std::isfinite(a_health) || !std::isfinite(a_onWay) || (a_heard && !std::isfinite(*a_heard))) {
				return;
			}
			if (!entries.contains(a_id) && entries.size() >= MAX_TRACKED) {
				Expire(a_now);
				if (entries.size() >= MAX_TRACKED) {
					return;
				}
			}
			float base = std::clamp(a_health, 0.0f, 1.0f) + (std::max)(a_onWay, 0.0f);
			if (a_heard && std::clamp(*a_heard, 0.0f, 1.0f) > base) {
				base = std::clamp(*a_heard, 0.0f, 1.0f);
				++lateBlows;
			}
			entries.insert_or_assign(a_id, Entry{ .from = a_from, .base = base, .at = a_now });
			++tookOver;
		}

		// A hit of ours on it was answered as taken off by the game that ran it (kApplied), a_damage of its health: the old
		// runner's word has that hit in it, and it is no longer ours to add.
		void Applied(std::uint32_t a_id, float a_damage, Clock::time_point a_now)
		{
			const auto it = entries.find(a_id);
			if (it == entries.end() || a_now - it->second.at >= KEEP || !std::isfinite(a_damage) || a_damage <= 0.0f) {
				return;
			}
			it->second.base = (std::max)(it->second.base - a_damage, 0.0f);
		}

		// Whether a report on the NPC we run, now, is taken as its old runner's word (the server sends us no other).
		[[nodiscard]] bool Waits(std::uint32_t a_id, Clock::time_point a_now) const
		{
			const auto it = entries.find(a_id);
			return it != entries.end() && a_now - it->second.at < KEEP;
		}

		// The player the NPC was taken over from (0: none waits).
		[[nodiscard]] std::uint32_t From(std::uint32_t a_id) const
		{
			const auto it = entries.find(a_id);
			return it != entries.end() ? it->second.from : 0;
		}

		// The old runner's word: the NPC stands at a_word of its maximum in its game. The fraction to take off our NPC now,
		// if any. A second word (its last share, then its final reading) takes off only what the first did not.
		std::optional<float> Word(std::uint32_t a_id, float a_word, Clock::time_point a_now)
		{
			const auto it = entries.find(a_id);
			if (it == entries.end() || a_now - it->second.at >= KEEP || !std::isfinite(a_word)) {
				return std::nullopt;
			}
			auto&       entry = it->second;
			const float word = std::clamp(a_word, 0.0f, 1.0f);
			const float drop = entry.base - word;
			if (drop < MIN_DROP) {
				return std::nullopt;
			}
			entry.base = word;
			++lowered;
			return (std::min)(drop, 1.0f);
		}

		void Forget(std::uint32_t a_id) { entries.erase(a_id); }

		void Expire(Clock::time_point a_now)
		{
			std::erase_if(entries, [&](const auto& a_entry) { return a_now - a_entry.second.at >= KEEP; });
		}

		void Clear() { entries.clear(); }

		[[nodiscard]] std::size_t   Size() const { return entries.size(); }
		[[nodiscard]] std::uint32_t TookOvers() const { return tookOver; }
		// Words that lowered our NPC.
		[[nodiscard]] std::uint32_t Lowered() const { return lowered; }
		// Takeovers whose base was the old runner's last report, above our copy's (a throw's blow it never dealt).
		[[nodiscard]] std::uint32_t LateBlows() const { return lateBlows; }

	private:
		struct Entry
		{
			std::uint32_t     from = 0;    // the player whose game ran it
			float             base = 1.0f; // our health as we took it over, plus our hits its old runner never took off
			Clock::time_point at{};        // the takeover
		};

		std::unordered_map<std::uint32_t, Entry> entries;
		std::uint32_t                            tookOver = 0;
		std::uint32_t                            lowered = 0;
		std::uint32_t                            lateBlows = 0;
	};
}
