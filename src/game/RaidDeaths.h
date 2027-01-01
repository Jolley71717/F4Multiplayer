#pragma once

#include "Protocol.h"

#include "game/SavedIds.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <utility>
#include <vector>

// Who died in our own player's raids (RaidHold.h), kept with their save.
//
// The others' games must never kill a settler for our raid (common/RaidBook.h), however late they hear of the death: we may have
// raided with the link down, or alone before the session, or loaded a save from after it. By then nothing in the world tells such
// a corpse from any other: the settler's death takes its workbench off it, and the raid's aliases go as its quest stops. So our
// game writes them down as they die, in a session or out of one, tells the server the lists (Told: before any of the dead), and says
// "in a raid of mine" with every such death it reports.
//
// Kept free of the game so it can be tested: tests/RaidDeathsTests.cpp.
namespace RaidDeaths
{
	using Clock = std::chrono::steady_clock;

	inline constexpr std::uint32_t VERSION = 1;
	inline constexpr std::size_t   MAX_RAIDS = Protocol::MAX_RAIDS_EACH;
	inline constexpr std::size_t   MAX_PLACES = Protocol::MAX_PAST_RAIDS;       // workbenches with dead: a later raid's join an earlier one's
	inline constexpr std::size_t   MAX_SETTLERS = Protocol::MAX_RAID_SETTLERS;  // of one raid, and the dead of one place
	inline constexpr std::size_t   MAX_LENGTH = 4 + (MAX_RAIDS + MAX_PLACES) * (6 + 4 * MAX_SETTLERS);

	// How long a raid's settlers are still known after it is over: a death is heard a while after the killing blow.
	inline constexpr auto LINGER = std::chrono::seconds(10);

	// A raid underway in our world, as read now: the settlers linked to the workbench or in the quest's aliases.
	struct Seen
	{
		std::uint32_t              bench = 0;
		std::vector<std::uint32_t> settlers;

		bool operator==(const Seen&) const = default;
	};

	class Record
	{
	public:
		// The raids underway now. A raid's settlers only grow: a dead one is linked to nothing any more.
		void Look(const std::vector<Seen>& a_now, Clock::time_point a_at)
		{
			for (auto& [bench, raid] : raids) {
				const bool on = std::ranges::any_of(a_now, [&](const Seen& a_seen) { return a_seen.bench == bench; });
				if (on) {
					raid.over.reset();
				} else if (!raid.over) {
					raid.over = a_at;
				}
			}
			std::erase_if(raids, [&](const auto& a_entry) { return a_entry.second.over && a_at - *a_entry.second.over >= LINGER; });
			for (const auto& seen : a_now) {
				if (seen.bench == 0 || (!raids.contains(seen.bench) && raids.size() >= MAX_RAIDS)) {
					continue;
				}
				auto& raid = raids[seen.bench];
				for (const auto settler : seen.settlers) {
					if (Plugin(settler) && raid.settlers.size() < MAX_SETTLERS) {
						raid.settlers.insert(settler);
					}
				}
			}
		}

		// Someone died in our world. Whether it was in a raid of ours: written down.
		bool Died(std::uint32_t a_id)
		{
			if (Has(a_id)) {
				return true;
			}
			for (const auto& [bench, raid] : raids) {
				if (raid.settlers.contains(a_id) && (dead.contains(bench) || dead.size() < MAX_PLACES) && dead[bench].size() < MAX_SETTLERS) {
					return dead[bench].insert(a_id).second;
				}
			}
			return false;
		}

		// Whether a corpse of our world is one of our raids', however long ago.
		[[nodiscard]] bool Has(std::uint32_t a_id) const
		{
			return std::ranges::any_of(dead, [&](const auto& a_entry) { return a_entry.second.contains(a_id); });
		}

		// It is alive in our world (raised, or its place reset): its next death is a new one.
		void Alive(std::uint32_t a_id)
		{
			std::erase_if(dead, [&](auto& a_entry) { return a_entry.second.erase(a_id) > 0 && a_entry.second.empty(); });
		}

		// All of it as the server is told (Protocol::OwnSettlements::raids): the raids underway, each with its settlers since it began, and
		// the dead of each place. One just over is still told as underway until its last deaths are in (LINGER).
		[[nodiscard]] std::vector<Protocol::SettlementRaid> Told() const
		{
			std::vector<Protocol::SettlementRaid> out;
			for (const auto& [bench, raid] : raids) {
				out.push_back({ .bench = bench, .settlers = { raid.settlers.begin(), raid.settlers.end() } });
			}
			for (const auto& [bench, died] : dead) {
				// (Those of a raid still told are on its list: the word needn't go again with each death.)
				const auto                 raid = raids.find(bench);
				std::vector<std::uint32_t> settlers;
				std::ranges::copy_if(died, std::back_inserter(settlers), [&](std::uint32_t a_id) { return raid == raids.end() || !raid->second.settlers.contains(a_id); });
				if (!settlers.empty()) {
					out.push_back({ .bench = bench, .settlers = std::move(settlers), .over = true });
				}
			}
			std::ranges::sort(out, {}, [](const Protocol::SettlementRaid& a_raid) { return std::pair{ a_raid.bench, a_raid.over }; });
			return out;
		}

		[[nodiscard]] std::vector<std::uint32_t> Dead() const
		{
			std::vector<std::uint32_t> out;
			for (const auto& [bench, died] : dead) {
				out.insert(out.end(), died.begin(), died.end());
			}
			return out;
		}

		[[nodiscard]] std::size_t Size() const
		{
			std::size_t count = 0;
			for (const auto& [bench, died] : dead) {
				count += died.size();
			}
			return count;
		}

		void Clear() { *this = {}; }

		// None: nothing to keep, and no record is written.
		[[nodiscard]] std::vector<std::uint8_t> Save() const
		{
			std::vector<std::uint8_t> out;
			if (raids.empty() && dead.empty()) {
				return out;
			}
			Put(out, static_cast<std::uint16_t>(raids.size()));
			for (const auto& [bench, raid] : raids) {
				PutPlace(out, bench, raid.settlers);
			}
			Put(out, static_cast<std::uint16_t>(dead.size()));
			for (const auto& [bench, died] : dead) {
				PutPlace(out, bench, died);
			}
			return out;
		}

		// In place of what there was. False, and nothing kept, for a record that isn't whole. What no plugin here has any more is left
		// out. A raid read is taken as underway until the first Look.
		bool Load(std::span<const std::uint8_t> a_bytes, const SavedIds::ToOurs& a_toOurs)
		{
			Clear();
			Record                                           read;
			std::map<std::uint32_t, std::set<std::uint32_t>> underway;
			if (!GetPlaces(a_bytes, MAX_RAIDS, a_toOurs, underway) || !GetPlaces(a_bytes, MAX_PLACES, a_toOurs, read.dead) || !a_bytes.empty()) {
				return false;
			}
			for (auto& [bench, settlers] : underway) {
				read.raids[bench].settlers = std::move(settlers);
			}
			std::erase_if(read.dead, [](const auto& a_entry) { return a_entry.second.empty(); });
			*this = std::move(read);
			return true;
		}

	private:
		struct Raid
		{
			std::set<std::uint32_t>          settlers;
			std::optional<Clock::time_point> over;  // when it was first seen over
		};

		static constexpr bool Plugin(std::uint32_t a_id) { return a_id != 0 && (a_id >> 24) != 0xFF; }

		template <class T>
		static void Put(std::vector<std::uint8_t>& a_out, T a_value)
		{
			const auto at = a_out.size();
			a_out.resize(at + sizeof(T));
			std::memcpy(a_out.data() + at, &a_value, sizeof(T));
		}

		template <class T>
		static bool Get(std::span<const std::uint8_t>& a_in, T& a_value)
		{
			if (a_in.size() < sizeof(T)) {
				return false;
			}
			std::memcpy(&a_value, a_in.data(), sizeof(T));
			a_in = a_in.subspan(sizeof(T));
			return true;
		}

		static void PutPlace(std::vector<std::uint8_t>& a_out, std::uint32_t a_bench, const std::set<std::uint32_t>& a_settlers)
		{
			Put(a_out, a_bench);
			Put(a_out, static_cast<std::uint16_t>(a_settlers.size()));
			for (const auto settler : a_settlers) {
				Put(a_out, settler);
			}
		}

		static bool GetPlaces(std::span<const std::uint8_t>& a_in, std::size_t a_most, const SavedIds::ToOurs& a_toOurs, std::map<std::uint32_t, std::set<std::uint32_t>>& a_out)
		{
			std::uint16_t places = 0;
			if (!Get(a_in, places) || places > a_most) {
				return false;
			}
			for (std::uint16_t i = 0; i < places; ++i) {
				std::uint32_t bench = 0;
				std::uint16_t count = 0;
				if (!Get(a_in, bench) || !Get(a_in, count) || count > MAX_SETTLERS) {
					return false;
				}
				std::set<std::uint32_t> settlers;
				for (std::uint16_t k = 0; k < count; ++k) {
					std::uint32_t id = 0;
					if (!Get(a_in, id)) {
						return false;
					}
					if (SavedIds::Take(id, a_toOurs)) {
						settlers.insert(id);
					}
				}
				if (SavedIds::Take(bench, a_toOurs)) {
					a_out[bench] = std::move(settlers);
				}
			}
			return true;
		}

		std::map<std::uint32_t, Raid>                    raids;  // by workbench
		std::map<std::uint32_t, std::set<std::uint32_t>> dead;   // by workbench, none of them empty
	};
}
