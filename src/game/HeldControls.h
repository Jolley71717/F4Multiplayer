#pragma once

#include "game/StageRules.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// A stage that takes the player's controls (StageRules::HOLDS) is always followed by what gives them back. Set here from
// a friend's, its giving stage comes from that friend's game too, as their scene ends. When it can't come any more (the
// friend left the session, or their game never gets there) the game sets the giving stage itself (QuestSync). A load is no
// way out: the save keeps the taken controls (the input layers are the save's global data 9, written at +16692C0 and
// read back at +16696C0), so a player who saved while held is found and freed here as well. No game calls, unit tested.
namespace HeldControls
{
	using Clock = std::chrono::steady_clock;

	// Nobody is left to give them back: this much play. A friend whose connection dropped is usually back by then (a game
	// started again takes longer; its player isn't in the scene any more).
	inline constexpr auto NOBODY_FOR = std::chrono::seconds(60);
	// The friend who took them is still here, and nothing has given them back in this much play. MS17's test is nine
	// questions long, the eavesdropping of DLC03MQ03 about as long.
	inline constexpr auto AT_MOST = std::chrono::minutes(4);
	// No friend is known to have taken them, and the scene that gives them back plays here: the player's own, left to it, but
	// not for good (a scene saved while a friend's game ran its people may never end here).
	inline constexpr auto SCENE_AT_MOST = std::chrono::minutes(10);
	// They could move for this much play with the taking stage done and the giving one not: what the quest took is given back, its
	// stage or not. Covenant's test ended by a fight (MS17 90) does that: the scene's end fragment unlocks, and 175 never comes. What
	// holds them later is something else. In play that is a script's own lock (a doctor, a barber, a ride), the robot workbench
	// (+99B020, ID 2219608) or a talk: one can have the movement off (+BB0430, ID 2227152, as a scene's action makes someone
	// its speaker). Not every talk at every moment: Slag's (scene 00133D1E) had it on when read, 25 s in (rig, 2026-12-22). A seat, a workbench or a terminal has it off only until the player is in it
	// (+D5D6B0, ID 2232956, takes it, +DFD0B0, ID 2235286, gives it back).
	inline constexpr auto FREE_FOR = std::chrono::seconds(10);

	// What this game has at a poll, for one row.
	struct Facts
	{
		bool running = false;   // the quest runs
		bool taken = false;     // the taking stage is done here
		bool given = false;     // the giving stage is done here
		bool held = false;      // the player can't move: an input layer has it off
		bool playing = false;   // the scene that ends by giving them back plays here (Hold::scene)
	};

	class Watch
	{
	public:
		struct Due
		{
			std::size_t     row = 0;
			std::string     from;      // the friend whose stage took them; empty: taken in play here, or before a load
			bool            gone = false;  // nobody is left to give them back (else: AT_MOST or SCENE_AT_MOST is over)
			Clock::duration played{};  // since they were taken, or found taken
		};

		// A friend's stage took the controls here just now.
		void Took(std::size_t a_row, std::uint32_t a_playerId, std::string a_name)
		{
			held.at(a_row) = Held{ .friendId = a_playerId, .from = std::move(a_name) };
		}

		// One look at every row, some twice a second. a_facts(row) reads it; a_nameOf(id) is the name of the player with that
		// id in the session, empty if there is none; a_here(name) whether somebody of that name is in it: a friend who
		// connects again has another id. Returns what is to be given back now, once each.
		template <class FactsOf, class NameOf, class Here>
		std::vector<Due> Poll(Clock::time_point a_now, bool a_paused, FactsOf a_facts, NameOf a_nameOf, Here a_here)
		{
			const auto gap = last && !a_paused ? std::min<Clock::duration>(a_now - *last, MAX_GAP) : Clock::duration::zero();
			last = a_now;
			std::vector<Due> due;
			for (std::size_t i = 0; i < held.size(); ++i) {
				if (!StageRules::HOLDS[i].controls) {
					continue;
				}
				const Facts facts = a_facts(StageRules::HOLDS[i]);
				auto&       row = held[i];
				// A friend's taking stage is set by the console a moment after Took: not done yet is no end to it.
				if (!facts.running || facts.given || (!facts.taken && (!row || row->seen))) {
					row.reset();
					continue;
				}
				if (!facts.taken) {
					continue;
				}
				if (!row) {
					row = Held{};
				}
				row->seen = true;
				if (!facts.held) {
					row->played = row->alone = Clock::duration::zero();  // they can move: nothing is taken, or not yet
					row->free += gap;
					continue;
				}
				if (row->free >= FREE_FOR) {
					continue;  // given back already: not the quest's hold
				}
				row->free = Clock::duration::zero();
				bool here = false;
				if (!row->from.empty()) {
					if (const std::string name = a_nameOf(row->friendId); !name.empty()) {
						row->from = name;  // they may have named a new character
						here = true;
					} else {
						here = a_here(row->from);
					}
				}
				row->played += gap;
				row->alone = here || facts.playing ? Clock::duration::zero() : row->alone + gap;
				const bool gone = row->alone >= NOBODY_FOR;
				if (gone || row->played >= (row->from.empty() ? SCENE_AT_MOST : AT_MOST)) {
					due.push_back({ i, row->from, gone, row->played });
					row->played = row->alone = Clock::duration::zero();  // not again at the next look, while the stage is on its way
				}
			}
			return due;
		}

		// Another save is loaded: whose stage took what isn't known any more. What is still taken is found by Poll.
		void Clear()
		{
			held = {};
			last.reset();
		}

	private:
		static constexpr auto MAX_GAP = std::chrono::seconds(2);  // a stall or a loading screen is no play

		struct Held
		{
			std::uint32_t   friendId = 0;
			std::string     from;
			bool            seen = false;  // the taking stage has read done
			Clock::duration played{};      // held this long, in play
			Clock::duration alone{};       // ... of it in a row with nobody and no scene to give them back
			Clock::duration free{};        // able to move this long, in play, since the taking stage read done
		};

		std::array<std::optional<Held>, std::size(StageRules::HOLDS)> held{};
		std::optional<Clock::time_point>                              last;
	};
}
