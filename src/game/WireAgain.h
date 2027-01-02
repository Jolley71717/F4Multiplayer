#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <vector>

// Power wires looked at once more. The game-free half: WorkshopHosting.cpp and WorkshopSync.cpp run it against the engine, and
// tests/WireAgainTests.cpp against a stand-in.
namespace WireAgain
{
	using Clock = std::chrono::steady_clock;
	using namespace std::chrono_literals;

	// ---- A wire with its 3D there and nothing drawn in it ------------------------------------------------

	// The game draws a wire from its shape when its 3D loads, and again only when asked (+512700, ID 2201119), which does
	// nothing for one with no 3D yet. So a wire the host's game strings for a friend stays unseen in the host's game if its 3D
	// came before its shape and the redraw asked for then ran before the 3D was there: nothing asks again. It is asked again
	// while the wire shows nothing.
	inline constexpr std::uint8_t MAX_REDRAWS = 3;
	inline constexpr auto         REDRAW_EVERY = 2s;  // after the wire was made, and between two

	class Redraws
	{
	public:
		// The wire (made at a_made) has its 3D and shows nothing now: whether to ask for it to be drawn again.
		[[nodiscard]] bool Due(Clock::time_point a_made, Clock::time_point a_now)
		{
			if (asked >= MAX_REDRAWS || a_now - a_made < REDRAW_EVERY * (asked + 1)) {
				return false;
			}
			++asked;
			return true;
		}

		[[nodiscard]] int Asked() const { return asked; }

	private:
		std::uint8_t asked = 0;
	};

	// ---- A wire of ours with no shape to tell ------------------------------------------------------------

	// A wire still being strung, or loaded while one of its ends wasn't in memory (+383CB0, ID 2194950), has no shape, and isn't
	// told to the others. The host's game finds it again in its workbench's list every 15 s (BenchCompare). A friend's game,
	// at a settlement it runs, doesn't compare: there it is kept here and looked at again.
	inline constexpr auto         LOOK_EVERY = 15s;
	inline constexpr std::uint8_t MAX_LOOKS = 20;
	inline constexpr std::size_t  MAX_KEPT = 1024;

	class Unshaped
	{
	public:
		// It was refused for its shape. One kept already keeps its count.
		void Refused(std::uint32_t a_wire, std::uint32_t a_handle, std::uint32_t a_bench, Clock::time_point a_now)
		{
			const auto it = kept.find(a_wire);
			if (it != kept.end() && it->second.handle == a_handle) {
				it->second.bench = a_bench;
			} else if (it != kept.end() || kept.size() < MAX_KEPT) {
				kept.insert_or_assign(a_wire, Wire{ a_handle, a_bench, a_now + LOOK_EVERY });
			}
		}

		// It was told, whoever asked.
		void Told(std::uint32_t a_wire) { kept.erase(a_wire); }

		// Looks at what is due; how many were told. The Engine gives:
		//
		//   bool Stands(wire, handle, bench)   the same wire, still ours to tell at that workbench
		//   bool Shaped(wire)                  it has a shape now
		//   bool Report(wire, bench)           told placed; false if it couldn't be now
		template <class Engine>
		std::size_t Look(Engine& a_engine, Clock::time_point a_now)
		{
			std::vector<std::uint32_t> due;
			for (const auto& [id, wire] : kept) {
				if (a_now >= wire.next) {
					due.push_back(id);
				}
			}
			std::size_t told = 0;
			for (const auto id : due) {
				const auto wire = kept.at(id);
				if (!a_engine.Stands(id, wire.handle, wire.bench)) {
					kept.erase(id);
				} else if (a_engine.Shaped(id) && a_engine.Report(id, wire.bench)) {
					Told(id);  // (the report may have said so already)
					++told;
				} else if (wire.looks + 1 >= MAX_LOOKS) {
					kept.erase(id);
					++givenUp;
				} else {
					auto& again = kept.at(id);
					++again.looks;
					again.next = a_now + LOOK_EVERY;
				}
			}
			return told;
		}

		void Clear() { kept.clear(); }

		[[nodiscard]] std::size_t   Size() const { return kept.size(); }
		[[nodiscard]] std::uint32_t GivenUp() const { return givenUp; }

	private:
		struct Wire
		{
			std::uint32_t     handle = 0;
			std::uint32_t     bench = 0;
			Clock::time_point next{};
			std::uint8_t      looks = 0;
		};

		std::map<std::uint32_t, Wire> kept;
		std::uint32_t                 givenUp = 0;
	};
}
