#pragma once

#include "Protocol.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>

// The raids players have going on settlements (src/game/RaidHold.h), whose settlers are in them, and who of those died
// (docs/DESIGN.md, "A raid's dead").
//
// A raid is one player's, in their own world. Who dies in it is dead there and in their save. In every other player's save that
// settler lives on, whoever fired the shot: a player who never raided their own settlement must not find it emptied. So a raid's
// dead are never among the session's dead, whose list kills them in every game: they are a list of their own, with whose raids
// each died in, and only those players' games hold them dead. The others hide them for the session.
//
// - Every game tells the raids underway in its world, each with the settlers of the place; the server adds whose they are.
// - It also tells who died in raids of its player's that are over (RaidDeaths.h), before it tells any of them dead: a raid fought with
//   the link down, or before the session, is on no list here, and its dead are no less its player's alone. Those lists protect nobody
//   and nobody else hears of them: they are what a game's word "it died in a raid of mine" is judged by (Listed).
// - The settlers of a raid only grow while it runs. A dead one loses its link to the workbench at once, and must stay known.
// - A raid goes from the book as it is over or its player leaves. Its dead stay, and are kept with the session.
//
// Kept free of the game and the network so it can be tested: tests/RaidBookTests.cpp.
namespace RaidBook
{
	using Raid = Protocol::SettlementRaid;
	using Dead = Protocol::RaidDead;
	using Protocol::MAX_PAST_RAIDS;
	using Protocol::MAX_RAID_SETTLERS;
	using Protocol::MAX_RAIDERS;
	using Protocol::MAX_RAIDS;
	using Protocol::MAX_RAIDS_EACH;

	namespace detail
	{
		// The two lists as one, ascending, each once, the first's before the second's where there is no room for all.
		inline std::vector<std::uint32_t> Joined(std::vector<std::uint32_t> a_first, std::vector<std::uint32_t> a_second, std::size_t a_most)
		{
			const auto tidy = [](std::vector<std::uint32_t>& a_list) {
				std::erase(a_list, 0u);
				std::ranges::sort(a_list);
				a_list.erase(std::unique(a_list.begin(), a_list.end()), a_list.end());
			};
			tidy(a_first);
			tidy(a_second);
			std::erase_if(a_second, [&](std::uint32_t a_one) { return std::ranges::binary_search(a_first, a_one); });
			a_second.resize((std::min)(a_second.size(), a_most - (std::min)(a_most, a_first.size())));
			a_first.insert(a_first.end(), a_second.begin(), a_second.end());
			std::ranges::sort(a_first);
			a_first.resize((std::min)(a_first.size(), a_most));
			return a_first;
		}
	}

	// The settlers a raid of a_us's or another's names: whether some other player's raid has it and none of ours does, so that in
	// our world it must not die.
	[[nodiscard]] inline bool Spares(const std::vector<Raid>& a_raids, std::uint32_t a_settler, std::uint32_t a_us)
	{
		bool spared = false;
		for (const auto& raid : a_raids) {
			if (std::ranges::binary_search(raid.settlers, a_settler)) {
				if (raid.raider == a_us) {
					return false;
				}
				spared = true;
			}
		}
		return spared;
	}

	// Whether a death is real in a_player's world: the settler died in a raid of theirs, or in nobody's.
	[[nodiscard]] inline bool RealFor(const std::vector<std::uint32_t>& a_raiders, std::uint32_t a_player)
	{
		return a_raiders.empty() || std::ranges::find(a_raiders, a_player) != a_raiders.end();
	}

	// Whether a_us raids there now, with the settler among those there.
	[[nodiscard]] inline bool RaidsNow(const std::vector<Raid>& a_raids, std::uint32_t a_settler, std::uint32_t a_us)
	{
		return std::ranges::any_of(a_raids, [&](const Raid& a_raid) { return a_raid.raider == a_us && std::ranges::binary_search(a_raid.settlers, a_settler); });
	}

	// Whether a death the server tells kills our copy: one in a raid, only while we raid there ourselves (after it our world knows its
	// own dead, and one loaded from before our raid is right to have it alive); one told as ordinary, unless another's raid has the
	// settler. So neither order of the two words, the raid's and the death's, kills one it mustn't.
	[[nodiscard]] inline bool Kills(const std::vector<std::uint32_t>& a_raiders, const std::vector<Raid>& a_raids, std::uint32_t a_settler, std::uint32_t a_us)
	{
		return a_raiders.empty() ? !Spares(a_raids, a_settler, a_us) : RealFor(a_raiders, a_us) && RaidsNow(a_raids, a_settler, a_us);
	}

	// The raids' dead of a session that goes back with an older save of the host's: those of the host's raids are the older copy's, and
	// those of everybody else's stay as they are now, as those players' worlds do.
	[[nodiscard]] inline std::vector<Dead> WentBack(const std::vector<Dead>& a_copy, const std::vector<Dead>& a_now, std::uint32_t a_host)
	{
		std::map<std::uint32_t, std::vector<std::uint32_t>> dead;
		for (const auto& one : a_now) {
			auto raiders = one.raiders;
			std::erase(raiders, a_host);
			dead[one.settler] = std::move(raiders);
		}
		for (const auto& one : a_copy) {
			if (std::ranges::find(one.raiders, a_host) != one.raiders.end()) {
				dead[one.settler] = detail::Joined({ a_host }, dead[one.settler], MAX_RAIDERS);
			}
		}
		std::vector<Dead> out;
		for (auto& [settler, raiders] : dead) {
			if (!raiders.empty()) {
				out.push_back({ settler, std::move(raiders) });
			}
		}
		return out;
	}

	// The server's.
	class Book
	{
	public:
		// Every raid in the player's world, in place of what they told before. Whether anything changed in what everyone is told.
		bool Report(std::uint32_t a_player, const std::vector<Raid>& a_raids)
		{
			std::vector<Raid>       now;
			std::set<std::uint32_t> died;
			std::size_t             over = 0;
			for (const auto& one : a_raids) {
				if (one.over) {
					if (over++ < MAX_PAST_RAIDS) {
						died.insert(one.settlers.begin(), one.settlers.begin() + static_cast<std::ptrdiff_t>((std::min)(one.settlers.size(), MAX_RAID_SETTLERS)));
					}
					continue;
				}
				const bool twice = std::ranges::any_of(now, [&](const Raid& a_raid) { return a_raid.bench == one.bench; });
				const bool room = now.size() < MAX_RAIDS_EACH && raids.size() - CountOf(a_player) + now.size() < MAX_RAIDS;
				if (one.bench == 0 || twice || !room) {
					continue;
				}
				const auto before = std::ranges::find_if(raids, [&](const Raid& a_raid) { return a_raid.raider == a_player && a_raid.bench == one.bench; });
				now.push_back({ one.bench, a_player, detail::Joined(before != raids.end() ? before->settlers : std::vector<std::uint32_t>{}, one.settlers, MAX_RAID_SETTLERS) });
			}
			if (died.empty()) {
				past.erase(a_player);
			} else {
				past[a_player] = std::move(died);
			}
			auto next = raids;
			std::erase_if(next, [&](const Raid& a_raid) { return a_raid.raider == a_player; });
			next.insert(next.end(), std::make_move_iterator(now.begin()), std::make_move_iterator(now.end()));
			std::ranges::sort(next, {}, [](const Raid& a_raid) { return std::pair{ a_raid.bench, a_raid.raider }; });
			const bool changed = next != raids;
			raids = std::move(next);
			return changed;
		}

		// Whether the player's game may say the settler died in a raid of theirs: it is on one of the lists it told, underway or over.
		[[nodiscard]] bool Listed(std::uint32_t a_player, std::uint32_t a_settler) const
		{
			const auto it = past.find(a_player);
			return (it != past.end() && it->second.contains(a_settler)) || std::ranges::any_of(raids, [&](const Raid& a_raid) {
				return a_raid.raider == a_player && std::ranges::binary_search(a_raid.settlers, a_settler);
			});
		}

		bool Left(std::uint32_t a_player) { return Report(a_player, {}); }

		// What everyone is told, by workbench and raider.
		[[nodiscard]] const std::vector<Raid>& Raids() const { return raids; }

		// In whose raids the settler is now, ascending.
		[[nodiscard]] std::vector<std::uint32_t> RaidersOf(std::uint32_t a_settler) const
		{
			std::vector<std::uint32_t> out;
			for (const auto& raid : raids) {
				if (std::ranges::binary_search(raid.settlers, a_settler)) {
					out.push_back(raid.raider);
				}
			}
			return detail::Joined(std::move(out), {}, MAX_RAIDERS);
		}

		// A settler died in the session. In whose raids, if it is news (told to everybody); none if it is no raid's, whose death is an
		// ordinary one unless Has says it is known already. a_reporter: the player whose game says it died in a raid of theirs, 0 for
		// one that doesn't. That counts only for a settler Listed for them.
		std::optional<Dead> Die(std::uint32_t a_settler, std::uint32_t a_reporter = 0)
		{
			const auto raiders = detail::Joined(RaidersOf(a_settler), { Listed(a_reporter, a_settler) ? a_reporter : 0 }, MAX_RAIDERS);
			if (raiders.empty()) {
				return std::nullopt;
			}
			auto&      known = dead[a_settler];
			auto       all = detail::Joined(known, raiders, MAX_RAIDERS);
			const bool news = all != known;
			known = std::move(all);
			return news ? std::optional{ Dead{ a_settler, known } } : std::nullopt;
		}

		[[nodiscard]] bool Has(std::uint32_t a_settler) const { return dead.contains(a_settler); }

		[[nodiscard]] std::size_t DeadCount() const { return dead.size(); }

		[[nodiscard]] std::vector<std::uint32_t> DeadFor(std::uint32_t a_settler) const
		{
			const auto it = dead.find(a_settler);
			return it != dead.end() ? it->second : std::vector<std::uint32_t>{};
		}

		// The player's game has the settler alive. That counts only from one in whose raid it died (their world is another now: an
		// older save); every other game has it alive all along. Whether nobody's raid holds it dead any more.
		bool Alive(std::uint32_t a_settler, std::uint32_t a_player)
		{
			const auto it = dead.find(a_settler);
			if (it == dead.end() || std::erase(it->second, a_player) == 0 || !it->second.empty()) {
				return false;
			}
			dead.erase(it);
			return true;
		}

		// What a joiner is told, and what is kept with the session.
		[[nodiscard]] std::vector<Dead> AllDead() const
		{
			std::vector<Dead> out;
			out.reserve(dead.size());
			for (const auto& [settler, raiders] : dead) {
				out.push_back({ settler, raiders });
			}
			return out;
		}

		void Restore(const std::vector<Dead>& a_kept)
		{
			for (const auto& one : a_kept) {
				if (auto raiders = detail::Joined(one.raiders, {}, MAX_RAIDERS); one.settler != 0 && !raiders.empty()) {
					dead[one.settler] = std::move(raiders);
				}
			}
		}

		void Clear() { *this = {}; }

	private:
		[[nodiscard]] std::size_t CountOf(std::uint32_t a_player) const
		{
			return static_cast<std::size_t>(std::ranges::count(raids, a_player, &Raid::raider));
		}

		std::vector<Raid>                                   raids;  // by workbench, then raider
		std::map<std::uint32_t, std::vector<std::uint32_t>> dead;   // by settler: in whose raids
		std::map<std::uint32_t, std::set<std::uint32_t>>    past;   // by player: who died in raids of theirs that are over
	};
}
