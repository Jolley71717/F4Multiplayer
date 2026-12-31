#pragma once

#include <cstdint>
#include <unordered_map>
#include <vector>

// Our own settlers, robots and turrets put away at the host's settlements (PutAway.h) still count in our own world's figures
// for the settlement.
//
// They are disabled, and the workbench's recount (Workshop::RecalculateResources, +386240, ID 2194984) sets every figure to
// 0, then counts the references linked to the workbench, each but the disabled and the deleted (+3A71D0, ID 2195260). So our
// own world held none of our settlers, and with our own beacon on, WorkshopScript's daily update saw room for another every
// game day: each recruit was put away as it came, the population never rose, and the cap never held. Alone again, all of them
// stood. So WorkshopSync hooks the recount's one call of +3A71D0 and, after the game's own count, adds each of ours that the
// game left out because we disabled it, as the game adds one it counts. Read in 1.11.240, not run.
//
// Game-free, for the tests: which of ours is added, which values are, and which workbenches are due for a recount.
namespace PutAwayCount
{
	inline constexpr std::uint64_t COUNT_CALL = 0x9B;  // the call of +3A71D0 in the recount (+3862DB)

	struct Facts
	{
		bool ours = false;            // in our book, by a disable of ours (one its own game disabled counts for nothing there)
		bool linked = false;          // still linked to this workbench as the workshop's own
		bool disabledBefore = false;  // its disabled flag as the game's own count began...
		bool disabledAfter = false;   // ...and as it ended: set at both, or the game may have counted it (a disable landing on
		                              // another thread meanwhile, a flag cleared for a save)
		bool deleted = false;
	};

	[[nodiscard]] constexpr bool Adds(const Facts& a_facts)
	{
		return a_facts.ours && a_facts.linked && a_facts.disabledBefore && a_facts.disabledAfter && !a_facts.deleted;
	}

	// The actor values the game's count goes through: the workshop's resources, but those marked out of use.
	inline constexpr std::int32_t  RESOURCE_TYPE = 9;       // ActorValue::AVType::kResource
	inline constexpr std::uint32_t OUT_OF_USE = 1u << 1;    // ActorValue::Flags::kDepreciated

	[[nodiscard]] constexpr bool CountsValue(std::int32_t a_type, std::uint32_t a_flags)
	{
		return a_type == RESOURCE_TYPE && (a_flags & OUT_OF_USE) == 0;
	}

	// The workbenches to be recounted once what we did there has landed (a disable and an enable are queued), so a figure
	// that was wrong from before, or counted in that moment, is right again. Asked again before then, a workbench is counted once, from the last asking.
	class Due
	{
	public:
		static constexpr std::uint64_t AFTER_MS = 2000;

		void Ask(std::uint32_t a_bench, std::uint64_t a_nowMs)
		{
			if (a_bench != 0) {
				due[a_bench] = a_nowMs + AFTER_MS;
			}
		}

		std::vector<std::uint32_t> Take(std::uint64_t a_nowMs)
		{
			std::vector<std::uint32_t> out;
			std::erase_if(due, [&](const auto& a_one) {
				const bool now = a_nowMs >= a_one.second;
				if (now) {
					out.push_back(a_one.first);
				}
				return now;
			});
			return out;
		}

		[[nodiscard]] bool Empty() const { return due.empty(); }
		void               Clear() { due.clear(); }

	private:
		std::unordered_map<std::uint32_t, std::uint64_t> due;
	};
}
