#pragma once

#include "Protocol.h"
#include "game/NpcRoll.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <iterator>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// The factions a friend's stand-in is in: the ones its friend's player is in (Protocol::PlayerFactions).
//
// The game puts the player in factions as the story goes (the Institute's, the Brotherhood's, a quest's for one fight),
// and a very aggressive NPC attacks whoever is neutral to it (+C7B260, ID 2229965). A stand-in was in PlayerFaction
// alone, so the Institute's synths spared our player and fought the friend's stand-in, and their hits went to the friend.
// Each game now says which factions its player is in, and every other game keeps that friend's stand-in in those, beside
// PlayerFaction at the rank it always had (StandInCalm::SetupCommands), which this never touches: SaveGuard knows a stray
// stand-in by it (SaveStrays::StandInFaction).
//
// A faction that is somebody's enemy goes too: whoever attacks the friend for it in their own game does so here. It turns
// no stand-in on our player. The engine takes the best of all pairs of the two actors' factions, an ally or a friend
// before an enemy (+C8E510, ID 2230091), and PlayerFaction is its own ally and the current companion's; and a stand-in is
// unaggressive, and its fights with us are ended (StandInCalm).
//
// Pure, so it can be tested without the game: tests/StandInFactionsTests.cpp.
namespace StandInFactions
{
	using Clock = std::chrono::steady_clock;
	using NpcRoll::FactionRank;
	using Factions = std::vector<FactionRank>;

	// Said again this long after the last time though nothing changed: a server drops a report past the sender's event
	// budget, and one it has already goes no further.
	inline constexpr auto SAY_AGAIN = std::chrono::seconds(60);

	// Whether a membership is told, and taken from a friend: a plugin's faction (never one made at runtime), a rank that is
	// one, and none of the marks no other game sets (NpcRoll::Shared: PlayerFaction, the current companion's).
	[[nodiscard]] constexpr bool Goes(const FactionRank& a_entry)
	{
		return a_entry.rank >= 0 && Protocol::IsShareableRef(a_entry.faction) && NpcRoll::Shared(a_entry.faction);
	}

	// The memberships that go, by form ID, each once, and how many were past the cap.
	struct List
	{
		Factions    factions;
		std::size_t cut = 0;
	};

	[[nodiscard]] inline List Listed(Factions a_factions)
	{
		std::erase_if(a_factions, [](const FactionRank& a_entry) { return !Goes(a_entry); });
		std::ranges::stable_sort(a_factions, {}, &FactionRank::faction);
		const auto twice = std::ranges::unique(a_factions, {}, &FactionRank::faction);
		a_factions.erase(twice.begin(), twice.end());
		List out{ std::move(a_factions), 0 };
		if (out.factions.size() > Protocol::MAX_PLAYER_FACTIONS) {
			out.cut = out.factions.size() - Protocol::MAX_PLAYER_FACTIONS;
			out.factions.resize(Protocol::MAX_PLAYER_FACTIONS);
		}
		return out;
	}

	// What we last said of our own player, and when.
	struct Said
	{
		Factions          factions;
		Clock::time_point at{};
	};

	[[nodiscard]] inline bool Changed(const std::optional<Said>& a_said, const Factions& a_now)
	{
		return !a_said || a_said->factions != a_now;
	}

	// Said at once in a session (an empty list too: they left the last one), as it changes, and every SAY_AGAIN.
	[[nodiscard]] inline bool SayDue(const std::optional<Said>& a_said, const Factions& a_now, Clock::time_point a_at)
	{
		return Changed(a_said, a_now) || a_at - a_said->at >= SAY_AGAIN;
	}

	// A friend's memberships as they last said, and what we put the stand-in that stands for them now in.
	struct Standing
	{
		Factions                   told;
		std::vector<std::uint32_t> given;        // ours to take out again
		bool                       due = false;  // the stand-in is still to be made so
	};

	// A friend's report. False when it says nothing new.
	inline bool Hear(Standing& a_standing, Factions a_factions)
	{
		auto told = Listed(std::move(a_factions)).factions;
		if (told == a_standing.told) {
			return false;
		}
		a_standing.told = std::move(told);
		a_standing.due = true;
		return true;
	}

	// A new stand-in was placed: it is in none of them yet.
	inline void Placed(Standing& a_standing)
	{
		a_standing.given.clear();
		a_standing.due = !a_standing.told.empty();
	}

	struct Plan
	{
		Factions                   add;      // to put it in (or at another rank, one we put it in)
		std::vector<std::uint32_t> remove;   // to take it out of: only what we put it in
		std::size_t                unknown = 0;  // factions this game doesn't have

		[[nodiscard]] bool Empty() const { return add.empty() && remove.empty(); }
	};

	// a_in: what the stand-in is in now (NpcRoll::Effective). a_known: whether this game has a faction by that ID.
	// a_crime: the crime faction of the stand-in's own NPC, or 0: in it, a blow of ours on the stand-in would be a crime
	// (Actor_GetCrimeTrackingFaction, +C688C0, ID 2229787), so it is left out. The default settlers have none.
	// A faction it has from its own NPC is left as it is.
	template <class Known>
	[[nodiscard]] Plan Decide(const Standing& a_standing, const Factions& a_in, std::uint32_t a_crime, Known&& a_known)
	{
		Plan                       plan;
		std::vector<std::uint32_t> wanted;
		for (const auto& entry : a_standing.told) {
			if (!Goes(entry) || entry.faction == a_crime) {
				continue;
			}
			if (!a_known(entry.faction)) {
				++plan.unknown;
				continue;
			}
			wanted.push_back(entry.faction);
			const auto in = std::ranges::find(a_in, entry.faction, &FactionRank::faction);
			if (in == a_in.end() || (in->rank != entry.rank && std::ranges::contains(a_standing.given, entry.faction))) {
				plan.add.push_back(entry);
			}
		}
		for (const auto faction : a_standing.given) {
			if (!std::ranges::contains(wanted, faction)) {
				plan.remove.push_back(faction);
			}
		}
		return plan;
	}

	// The plan was carried out.
	inline void Done(Standing& a_standing, const Plan& a_plan)
	{
		std::erase_if(a_standing.given, [&](std::uint32_t a_faction) { return std::ranges::contains(a_plan.remove, a_faction); });
		for (const auto& entry : a_plan.add) {
			if (!std::ranges::contains(a_standing.given, entry.faction)) {
				a_standing.given.push_back(entry.faction);
			}
		}
		a_standing.due = false;
	}

	// For the log and the dev command: "2 (0005E558:0 0005E559:1)", or "0".
	[[nodiscard]] inline std::string Text(const Factions& a_factions)
	{
		std::string ids;
		for (const auto& entry : a_factions) {
			std::format_to(std::back_inserter(ids), "{}{:08X}:{}", ids.empty() ? "" : " ", entry.faction, static_cast<int>(entry.rank));
		}
		return ids.empty() ? "0" : std::format("{} ({})", a_factions.size(), ids);
	}

	[[nodiscard]] inline std::string Text(const std::vector<std::uint32_t>& a_factions)
	{
		std::string ids;
		for (const auto faction : a_factions) {
			std::format_to(std::back_inserter(ids), "{}{:08X}", ids.empty() ? "" : " ", faction);
		}
		return ids.empty() ? "0" : std::format("{} ({})", a_factions.size(), ids);
	}
}
