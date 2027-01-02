#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>

// The runs of shared radiants the server has passed on (kReportRadiantStart), so a game that holds one can send its start for an
// owner who has left. Nothing but their names is kept. Free of the network, so it can be tested.
class RadiantRuns
{
public:
	struct Run
	{
		std::uint32_t quest = 0;
		std::uint32_t origin = 0;
		std::uint32_t serial = 0;

		bool operator==(const Run&) const = default;
	};

	// Kept for each player at most, their oldest forgotten: no one's starts push another's out.
	static constexpr std::size_t MAX_EACH = 64;

	// Passed on for its owner.
	void Passed(const Run& a_run)
	{
		if (std::ranges::find(runs, a_run) != runs.end()) {
			return;
		}
		if (static_cast<std::size_t>(std::ranges::count(runs, a_run.origin, &Run::origin)) >= MAX_EACH) {
			runs.erase(std::ranges::find(runs, a_run.origin, &Run::origin));
		}
		runs.push_back(a_run);
	}

	// Whether the start of a run is taken from a game that isn't its owner's.
	[[nodiscard]] bool TakesForOwner(const Run& a_run, bool a_ownerHere, bool a_attack) const
	{
		return !a_ownerHere && !a_attack && std::ranges::find(runs, a_run) != runs.end();
	}

private:
	std::deque<Run> runs;  // the oldest first
};
