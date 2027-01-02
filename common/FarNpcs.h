#pragma once

#include "Protocol.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <vector>

// Which of an NPC's states each player's game is sent (ServerRun::handleActorStates). Its runner's game sends 10 or 20 a
// second, and up to 0.49 the server passed every one on to everybody, wherever they were: with 8 players spread over the map
// that was most of what the host uploads, for NPCs no game but the runner's had loaded. An NPC outside the area a player's
// game can have loaded goes to them twice a second instead, its newest state each time.
//
// What the receiving game does with a far NPC's state (NpcSync::ApplyStates) needs no more: it places, switches on or brings
// in a copy only for one near its player (at most 9,000 units), lets a copy go to its own AI after NpcPlace::LOST_AFTER (3 s)
// without a state, and mirrors only a copy it has loaded that stands within NpcPlace::MAX_FOLLOW_DISTANCE (one cell) of where
// the runner's game has the NPC. So every NPC a game can be mirroring is inside INSIDE, and none of those is ever sent less.
//
// Sent as they come, wherever the player is: the first state of an NPC, one that changes what it does (down or up, its
// weapon drawn or put away, sneaking), one from a new runner, the one it leaves the area with; and every state of a
// companion, of what a player rides, and of an NPC whose runner or receiver has not said where they are (the caller's word:
// a_always, and no Place). Pure, with the time given, so it can be tested without a server.
namespace FarNpcs
{
	using Clock = std::chrono::steady_clock;

	constexpr float CELL = 4096.0f;
	// Outdoors, how far from a player along either axis an NPC still gets every state. The engine loads a square of
	// uGridsToLoad cells around the player's: at 7 (the game's own is 5) it reaches up to 4 cells from a player at their
	// cell's edge; and one cell more, which a copy may be from its runner's.
	constexpr float INSIDE = 5.0f * CELL;
	// One inside stays so until it is this far: nobody walking along the edge has an NPC flip between the two rates.
	constexpr float OUTSIDE = 6.0f * CELL;
	// How often the newest states of those outside go: six in a row must be lost before a copy's LOST_AFTER is up.
	constexpr std::chrono::milliseconds EVERY = std::chrono::milliseconds{ 500 };
	// An NPC not heard of for this long is forgotten: its next state is its first again.
	constexpr Clock::duration FORGET = std::chrono::seconds{ 10 };
	// The flags whose change is sent at once.
	constexpr std::uint8_t TOLD_AT_ONCE = Protocol::kWeaponDrawn | Protocol::kSneaking;

	// Where the receiving player is; none while they have not said so yet.
	struct Place
	{
		std::uint32_t cell = 0;
		std::uint32_t worldspace = 0;
		float         x = 0.0f, y = 0.0f;
	};

	// Whether the player's game can have the NPC loaded. a_was: it could, by the state before. An interior is loaded whole.
	inline bool Near(const std::optional<Place>& a_player, const Protocol::ActorState& a_npc, bool a_was)
	{
		if (!a_player || (a_player->cell == 0 && a_player->worldspace == 0) || (a_npc.cell == 0 && a_npc.worldspace == 0)) {
			return true;  // no telling
		}
		if (a_player->cell != a_npc.cell || a_player->worldspace != a_npc.worldspace) {
			return false;
		}
		const float reach = a_was ? OUTSIDE : INSIDE;
		return a_npc.cell != 0 || (std::abs(a_npc.x - a_player->x) <= reach && std::abs(a_npc.y - a_player->y) <= reach);
	}

	class Book
	{
	public:
		using Key = std::uint64_t;  // a receiver's connection
		using States = std::vector<Protocol::ActorState>;

		// States a_runner's game sent, before they are handed out (Now).
		void Heard(std::uint32_t a_runner, const States& a_states, Clock::time_point a_now)
		{
			for (const auto& state : a_states) {
				latest[state.refId] = { state, a_runner, a_now };
			}
		}

		// Those of them that go to this player now; the rest are held for Due. a_always(refId): never held.
		template <class Always>
		[[nodiscard]] States Now(Key a_to, const std::optional<Place>& a_place, std::uint32_t a_runner, const States& a_states, Always&& a_always)
		{
			States out;
			out.reserve(a_states.size());
			auto& receiver = receivers[a_to];
			for (const auto& state : a_states) {
				const auto [it, first] = receiver.npcs.try_emplace(state.refId);
				auto&      told = it->second;
				const bool was = !first && told.near;
				const auto flags = static_cast<std::uint8_t>(state.flags & TOLD_AT_ONCE);
				const bool changed = first || told.runner != a_runner || told.life != state.life || told.flags != flags;
				told.near = a_always(state.refId) || Near(a_place, state, was);
				if (told.near || was || changed) {
					told.runner = a_runner;
					told.life = state.life;
					told.flags = flags;
					told.held = false;
					out.push_back(state);
				} else {
					told.held = true;
				}
			}
			return out;
		}

		// The held states that go to this player now: every EVERY all of them, and, as they moved (a_moved), those of the NPCs
		// that are near where they are now, at once. a_runs(refId, runner): that player still runs it; one of a runner's who no
		// longer does is dropped, since the next one's clock is another.
		template <class Runs>
		[[nodiscard]] States Due(Key a_to, const std::optional<Place>& a_place, bool a_moved, Clock::time_point a_now, Runs&& a_runs)
		{
			States     out;
			const auto found = receivers.find(a_to);
			if (found == receivers.end()) {
				return out;
			}
			auto& receiver = found->second;
			if (receiver.next == Clock::time_point{}) {
				receiver.next = a_now + EVERY * (a_to % 8 + 1) / 8;  // not all players' at one moment
			}
			const bool due = a_now >= receiver.next;
			if (!due && !a_moved) {
				return out;
			}
			if (due) {
				receiver.next = a_now + EVERY;
			}
			for (auto it = receiver.npcs.begin(); it != receiver.npcs.end();) {
				auto&      told = it->second;
				const auto newest = latest.find(it->first);
				if (newest == latest.end()) {
					it = receiver.npcs.erase(it);
					continue;
				}
				const auto& [state, runner, at] = newest->second;
				if (told.held) {
					const bool near = Near(a_place, state, false);
					if (!a_runs(it->first, runner)) {
						told.held = false;
					} else if (due || near) {
						told.near = near;
						told.held = false;
						out.push_back(state);
					}
				}
				++it;
			}
			return out;
		}

		// Now and then: NPCs not heard of for FORGET, and receivers that are gone (a_here(key) false).
		template <class Here>
		void Sweep(Clock::time_point a_now, Here&& a_here)
		{
			if (a_now - swept < EVERY) {
				return;
			}
			swept = a_now;
			std::erase_if(latest, [&](const auto& a_entry) { return a_now - a_entry.second.at > FORGET; });
			std::erase_if(receivers, [&](const auto& a_entry) { return !a_here(a_entry.first); });
		}

		void Clear()
		{
			latest.clear();
			receivers.clear();
		}

		[[nodiscard]] std::size_t Npcs() const { return latest.size(); }
		[[nodiscard]] std::size_t Receivers() const { return receivers.size(); }

	private:
		struct Newest
		{
			Protocol::ActorState state;
			std::uint32_t        runner = 0;
			Clock::time_point    at{};
		};

		// An NPC as one player was told of it last.
		struct Told
		{
			std::uint32_t runner = 0;
			std::uint8_t  life = 0;
			std::uint8_t  flags = 0;
			bool          near = false;
			bool          held = false;  // a newer state (latest) waits for them
		};

		struct Receiver
		{
			std::unordered_map<std::uint32_t, Told> npcs;
			Clock::time_point                       next{};  // when those outside go again
		};

		std::unordered_map<std::uint32_t, Newest> latest;
		std::unordered_map<Key, Receiver>         receivers;
		Clock::time_point                         swept{};
	};
}
