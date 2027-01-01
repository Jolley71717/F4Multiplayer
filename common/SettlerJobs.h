#pragma once

#include "Protocol.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

// Who the settlers of the host's settlements are, wherever they are now, and the job each does (Protocol::SettlerJobs).
//
// Both are the work of the workshop's scripts, which run in the host's game alone. So a friend's workshop card called every
// one of the host's settlers "Unassigned", and an NPC of the game's own whom the host had recruited (Sheffield) was no
// settler in a friend's game: there he went on asking to be taken in. The friend's copies are given neither a job nor the
// settlers' faction, which their save would keep. Two questions of the game's are answered instead (WorkshopSync::InstallJobs):
// the card's, for the job, and a condition's, for the faction.
//
// SettlerRoster.h is another list: the settlers the host's game has loaded now, whom a friend may command.
//
// - The host's game (Reporter): every living settler linked to one of its player's workbenches, loaded or not, told when it
//   changes. A job can be read only while the settlement is loaded: elsewhere what was told of it stays.
// - The server (Book): the latest list per workbench, from the host's own game alone and only under the shared workshop's
//   rule; each change to the others, all of them to a joiner, forgotten when the host's game leaves.
// - A friend's game (Book).
//
// Kept free of the game so it can be tested: tests/SettlerJobsTests.cpp.
namespace SettlerJobs
{
	inline constexpr std::size_t MAX_BENCHES = 256;  // as the settlers' lists (SettlerRoster.h)

	using List = std::vector<Protocol::SettlerJob>;

	// As they go on the wire: ascending, each settler once, at most MAX_BENCH_SETTLERS.
	[[nodiscard]] inline List Normal(List a_settlers)
	{
		std::erase_if(a_settlers, [](const Protocol::SettlerJob& a_entry) { return a_entry.settler == 0; });
		std::ranges::stable_sort(a_settlers, {}, &Protocol::SettlerJob::settler);
		const auto twice = std::ranges::unique(a_settlers, {}, &Protocol::SettlerJob::settler);
		a_settlers.erase(twice.begin(), twice.end());
		if (a_settlers.size() > Protocol::MAX_BENCH_SETTLERS) {
			a_settlers.resize(Protocol::MAX_BENCH_SETTLERS);
		}
		return a_settlers;
	}

	class Book
	{
	public:
		// Whether it changed what is kept. Workbench 0 forgets them all.
		bool Take(const Protocol::SettlerJobs& a_msg)
		{
			if (a_msg.bench == 0) {
				return Clear();
			}
			auto       settlers = Normal(a_msg.settlers);
			const auto it = lists.find(a_msg.bench);
			if (settlers.empty()) {
				return lists.erase(a_msg.bench) != 0;
			}
			if (it != lists.end() ? it->second == settlers : lists.size() >= MAX_BENCHES) {
				return false;
			}
			lists[a_msg.bench] = std::move(settlers);
			return true;
		}

		// The settlements a_which names are forgotten, as BenchNumbersBook::Book::Drop: the words that say so.
		template <class Which>
		std::vector<Protocol::SettlerJobs> Drop(Which&& a_which)
		{
			std::vector<Protocol::SettlerJobs> out;
			std::erase_if(lists, [&](const auto& a_entry) {
				const bool goes = a_which(a_entry.first);
				if (goes) {
					out.push_back({ a_entry.first, {} });
				}
				return goes;
			});
			if (!out.empty() && lists.empty()) {
				return { Protocol::SettlerJobs{} };
			}
			std::ranges::sort(out, {}, &Protocol::SettlerJobs::bench);
			return out;
		}

		// Whether there was anything to forget.
		bool Clear() { return std::exchange(lists, {}).size() != 0; }

		[[nodiscard]] std::vector<Protocol::SettlerJobs> All() const
		{
			std::vector<Protocol::SettlerJobs> out;
			for (const auto& [bench, settlers] : lists) {
				out.push_back({ bench, settlers });
			}
			return out;
		}

		[[nodiscard]] std::span<const Protocol::SettlerJob> Of(std::uint32_t a_bench) const
		{
			const auto it = lists.find(a_bench);
			return it != lists.end() ? std::span<const Protocol::SettlerJob>{ it->second } : std::span<const Protocol::SettlerJob>{};
		}

		// The settlers of every settlement that are NPCs of the plugins' own, ascending, each once.
		[[nodiscard]] std::vector<std::uint32_t> Recruited() const
		{
			std::vector<std::uint32_t> out;
			for (const auto& [bench, settlers] : lists) {
				for (const auto& entry : settlers) {
					if (Protocol::IsShareableRef(entry.settler)) {
						out.push_back(entry.settler);
					}
				}
			}
			std::ranges::sort(out);
			out.erase(std::unique(out.begin(), out.end()), out.end());
			return out;
		}

		[[nodiscard]] std::size_t Benches() const { return lists.size(); }

	private:
		std::unordered_map<std::uint32_t, List> lists;  // never an empty one
	};

	// The host's game: what it told, so only a change is told.
	class Reporter
	{
	public:
		// a_looked: every settlement that was looked at now, with its settlers (none: an empty list); a job that couldn't be
		// read is JOB_UNKNOWN. The lists to send. A settlement with none, never told, is told nothing.
		std::vector<Protocol::SettlerJobs> Round(std::unordered_map<std::uint32_t, List> a_looked)
		{
			std::vector<Protocol::SettlerJobs> out;
			for (auto& [bench, settlers] : a_looked) {
				if (!Protocol::IsShareableRef(bench)) {
					continue;
				}
				const auto before = told.Of(bench);
				for (auto& entry : settlers) {
					if (entry.job == Protocol::SettlerJob::JOB_UNKNOWN) {
						const auto was = std::ranges::lower_bound(before, entry.settler, {}, &Protocol::SettlerJob::settler);
						if (was != before.end() && was->settler == entry.settler) {
							entry.job = was->job;
						}
					}
				}
				Protocol::SettlerJobs list{ bench, Normal(std::move(settlers)) };
				if (told.Take(list)) {
					out.push_back(std::move(list));
				}
			}
			std::ranges::sort(out, {}, &Protocol::SettlerJobs::bench);
			return out;
		}

		// All is told again (a welcome, or our world was loaded). Whether anything was told.
		bool Forget() { return told.Clear(); }

		// Another player's game runs that settlement now, or ours does again: what was told of it is kept by nobody.
		void ForgetAt(std::uint32_t a_bench) { told.Drop([&](std::uint32_t a_told) { return a_told == a_bench; }); }

		[[nodiscard]] std::size_t Benches() const { return told.Benches(); }

	private:
		Book told;
	};

	// What the workshop card shows of a settler (WorkshopSync's hook): the host's word where it has one.
	[[nodiscard]] constexpr std::uint8_t CardJob(std::uint8_t a_engine, std::optional<std::uint8_t> a_host)
	{
		return a_host && *a_host < Protocol::SettlerJob::JOBS ? *a_host : a_engine;
	}
}
