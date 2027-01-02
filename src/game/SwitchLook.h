#pragma once

#include "game/BuiltUse.h"
#include "game/WorkshopPower.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string_view>

// How a copy of a friend's switch looks: its lever, on or off. The game-free half: WorkshopBuiltUse.cpp runs it against the
// engine, and tests/SwitchLookTests.cpp against a stand-in.
//
// The game opens and shuts a piece (SetOpenState, +305A90, ID 2192798, and a press, +304B40, ID 2192791) by the Open and
// Close sequences of its 3D. A piece without them, which a switch is, gets its open flag set (open: off), and its animation
// graph is told (+306640, ID 2192806): "Open" or "Close", or "TurnOff" or "TurnOn" if the graph has no move for the first.
// But it is told only if the piece is linked to a workbench as its workshop item (+3823D0, ID 2194912), which no copy is. So
// a copy had its flag right and its lever as its model starts: on, whatever its builder's game said, and whoever pressed it.
//
// So a copy's graph is told here, by the copy's own flag: whatever set it (BuiltUse::Mirror, our player's press, a save or a
// cell that brought the copy back off), the lever follows.
namespace SwitchLook
{
	using Clock = std::chrono::steady_clock;
	using namespace std::chrono_literals;
	using BuiltUse::Key;

	inline constexpr auto         REFRESH = 250ms;
	inline constexpr auto         RETRY = 1s;
	inline constexpr std::uint8_t MAX_TRIES = 8;        // a graph that won't take it is let be (until the flag, its power or the graph is another)
	inline constexpr auto         POWER_FIRST = 3s;     // a new graph's first power show is waited for this long
	inline constexpr std::size_t  MAX_MIRRORED = 4096;  // as many as the states kept (BuiltUse::Mirror)

	// What the game tells a graph, in its order: the second only if the first isn't taken.
	struct Events
	{
		std::string_view first;
		std::string_view second;

		bool operator==(const Events&) const = default;
	};

	[[nodiscard]] constexpr Events EventsFor(bool a_open) { return a_open ? Events{ "Open", "TurnOff" } : Events{ "Close", "TurnOn" }; }

	// The copies of the pieces whose state their builders' games report.
	class Mirror
	{
	public:
		// False if it's one not seen before and too many are kept.
		bool Track(const Key& a_key)
		{
			if (wants.size() >= MAX_MIRRORED && !wants.contains(a_key)) {
				return false;
			}
			wants.try_emplace(a_key);
			return true;
		}

		void Forget(const Key& a_key) { wants.erase(a_key); }

		// The copies are other references now (a load): each is told again.
		void Invalidate()
		{
			for (auto& [key, want] : wants) {
				want = {};
			}
			nextRefresh = {};
		}

		void Clear()
		{
			wants.clear();
			nextRefresh = {};
		}

		// Tells the copies' graphs what they weren't told yet; how many took it. The Engine gives:
		//
		//   std::uintptr_t      Graph(const Key&)                    the copy's loaded graph; 0 while there is none, and for a
		//                                                            copy that isn't ours to tell
		//   std::optional<bool> Open(const Key&)                     the copy's open flag now
		//   bool                PowerAwaited(const Key&)             its builder's game said how it is powered
		//   WorkshopPower::Told Power(const Key&, std::uintptr_t)    what the graph was last told of its power
		//   bool                Tell(const Key&, std::string_view)   false if the graph didn't take the event
		//
		// A graph made anew is told its power first, as a real switch has its power before anybody turns it. One that refuses
		// "on" (Close, TurnOn) before it was told "off" shows it already: a graph starts on. One that refuses "off" is asked again,
		// MAX_TRIES times, and again once its power is another: a graph may have no such move while dark.
		template <class Engine>
		std::size_t Refresh(Engine& a_engine, Clock::time_point a_now)
		{
			if (a_now < nextRefresh) {
				return 0;
			}
			nextRefresh = a_now + REFRESH;
			std::size_t now = 0;
			for (auto& [key, want] : wants) {
				const auto graph = a_engine.Graph(key);
				if (graph == 0) {
					want = {};  // its next graph may have this one's address
					continue;
				}
				const auto open = a_engine.Open(key);
				if (!open) {
					continue;
				}
				const auto power = a_engine.Power(key, graph);
				if (graph != want.graph) {
					want = Want{ .graph = graph, .since = a_now };
				}
				if (!want.asked && power == WorkshopPower::Told::kNothing && a_now - want.since < POWER_FIRST && a_engine.PowerAwaited(key)) {
					continue;
				}
				if (want.asked != open) {
					want.asked = open;
					want.waiting = true;
					want.tries = 0;
					want.nextTry = {};
				} else if (want.power != power && !want.shows) {
					want.waiting = true;
					want.tries = 0;
					want.nextTry = {};
				}
				want.power = power;
				if (!want.waiting || a_now < want.nextTry) {
					continue;
				}
				const auto events = EventsFor(*open);
				if (a_engine.Tell(key, events.first) || a_engine.Tell(key, events.second)) {
					want.waiting = false;
					want.shows = true;
					want.wasOff = *open;
					++now;
					++told;
				} else if (!*open && !want.wasOff) {
					want.waiting = false;
					want.shows = true;
				} else {
					want.shows = false;
					if (++want.tries >= MAX_TRIES) {
						want.waiting = false;
						++refused;
					} else {
						want.nextTry = a_now + RETRY;
					}
				}
			}
			return now;
		}

		[[nodiscard]] std::size_t   Size() const { return wants.size(); }
		[[nodiscard]] std::uint64_t Told() const { return told; }
		[[nodiscard]] std::uint64_t Refused() const { return refused; }

		// Whether the copy's lever stands as its flag does, as far as its graph took it (none: not told yet).
		[[nodiscard]] std::optional<bool> Shows(const Key& a_key) const
		{
			const auto it = wants.find(a_key);
			return it != wants.end() && it->second.asked ? std::optional{ it->second.shows } : std::nullopt;
		}

	private:
		struct Want
		{
			std::uintptr_t      graph = 0;
			Clock::time_point   since{};                                  // when that graph was first seen
			std::optional<bool> asked;                                    // the flag it was last told, or asked to take
			bool                waiting = false;                          // not taken yet
			bool                shows = false;                            // taken, or shown already
			bool                wasOff = false;                           // the last one it took was "off"
			WorkshopPower::Told power = WorkshopPower::Told::kNothing;
			std::uint8_t        tries = 0;
			Clock::time_point   nextTry{};
		};

		std::map<Key, Want> wants;
		Clock::time_point   nextRefresh{};
		std::uint64_t       told = 0;
		std::uint64_t       refused = 0;
	};
}
