#pragma once

#include "Protocol.h"
#include "RaidBook.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <utility>
#include <vector>

// The goals of each raid underway on a settlement, as the raider's game shows them, and how the raid ended (Protocol::RaidGoals).
//
// A raid is its raider's alone (RaidBook.h), and its quest runs in their game only. Their game tells the goals, and the others
// show them as notices.
//
// - Goals count only from the player whose raid on that workbench is underway. What is the same as before is no news. Those of
//   another quest at the same workbench are a new raid's, in place of the old.
// - An end counts only for a raid whose goals were told, by the quest they were told of. It is told once, and nothing of it is kept.
//   The same raid told afresh after it is a new one.
// - A raid that goes without an end (its raider left, or loaded a save without it) is told as forgotten.
//
// Not kept with the session: each game tells it again. Kept free of the game and the network so it can be tested:
// tests/RaidGoalsTests.cpp.
namespace RaidGoals
{
	using Goals = Protocol::RaidGoals;
	using Protocol::RaidEnd;

	enum class Took : std::uint8_t
	{
		kNews,     // the others are to hear it
		kSame,     // as it was
		kRefused,  // no raid of that player's there, or the end of one never told
	};

	// The server's.
	class Book
	{
	public:
		// a_goals: as the raider's game told it, with whose it is. a_raids: those underway (RaidBook::Book::Raids).
		Took Take(const Goals& a_goals, const std::vector<RaidBook::Raid>& a_raids)
		{
			const Key  key{ a_goals.bench, a_goals.raider };
			const auto it = live.find(key);
			if (a_goals.end != RaidEnd::kUnderway) {
				if (it == live.end() || it->second.quest != a_goals.quest) {
					return Took::kRefused;
				}
				live.erase(it);
				return Took::kNews;
			}
			if (!Underway(key, a_raids)) {
				return Took::kRefused;
			}
			if (it != live.end() && it->second == a_goals) {
				return Took::kSame;
			}
			live.insert_or_assign(key, a_goals);
			return Took::kNews;
		}

		// The raids underway changed: what everyone is told of those that went without an end.
		std::vector<Goals> Gone(const std::vector<RaidBook::Raid>& a_raids)
		{
			std::vector<Goals> out;
			std::erase_if(live, [&](const auto& a_entry) {
				if (Underway(a_entry.first, a_raids)) {
					return false;
				}
				out.push_back({ .raider = a_entry.second.raider, .bench = a_entry.second.bench, .quest = a_entry.second.quest, .end = RaidEnd::kForgotten });
				return true;
			});
			return out;
		}

		// What a joiner is told, by workbench and raider.
		[[nodiscard]] std::vector<Goals> All() const
		{
			std::vector<Goals> out;
			out.reserve(live.size());
			for (const auto& [key, goals] : live) {
				out.push_back(goals);
			}
			return out;
		}

		void Clear() { live.clear(); }

	private:
		using Key = std::pair<std::uint32_t, std::uint32_t>;  // (workbench, raider)

		[[nodiscard]] static bool Underway(const Key& a_key, const std::vector<RaidBook::Raid>& a_raids)
		{
			return std::ranges::any_of(a_raids, [&](const RaidBook::Raid& a_raid) { return a_raid.bench == a_key.first && a_raid.raider == a_key.second; });
		}

		std::map<Key, Goals> live;  // as many as there are raids underway at most
	};
}
