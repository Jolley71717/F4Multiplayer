#pragma once

#include "Protocol.h"
#include "game/BuiltUse.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Machines players build (Contraptions Workshop's builders, hoppers, sorters, storage and elevators, and any mod's that
// work the same way), across games. The game-free half: WorldSync.cpp and WorkshopBuiltUse.cpp run it against the engine, and
// tests/MachineShareTests.cpp against stand-ins.
//
// One game runs a machine: its builder's (the host's, for what a friend builds at the host's settlement). A copy of it in
// another game carries the same scripts, but they do nothing there. Each asks ObjectReference.IsPowered first (+1158580,
// which is Workshop::IsPowered, +382530, ID 2194916), and that says no for a reference not linked to a workbench as its
// workshop item, which no copy is. So what a machine does has to come from the game that runs it:
//
// - What its scripts take out of a container the builder's player built, or put in one (a builder's materials used up, ammo
//   caught by a storage, a hopper's grab from the chest beside it): the engine's container event names the piece and no
//   player, and only the player's moves were ever reported. A friend's copy kept showing the used materials, and they could
//   be taken again: an item had twice. ScriptedMoves sums them and hands them on as the piece's own changes.
// - The animations its scripts give it: AnimReporter and AnimMirror.
// - A press on a part its script placed (an elevator's buttons): BuiltWant::kPart (WorkshopBuiltUse.cpp).
namespace MachineShare
{
	using Clock = std::chrono::steady_clock;
	using namespace std::chrono_literals;

	// ---- What scripts move in our own built containers ---------------------------------------------------

	// A net change at one of our built containers that no player made.
	struct Change
	{
		std::uint32_t holder = 0;
		std::uint32_t item = 0;
		std::int32_t  count = 0;  // < 0: out of it

		bool operator==(const Change&) const = default;
	};

	// Sums what scripts move, and says when each sum goes to the session (Protocol::MachineMoves: never numbered, so nothing
	// runs full however many machines run for however long):
	//
	// - With a friend near the piece, what was taken out goes at the next look, always: the friend could take it again until
	//   they are told.
	// - What was put in waits PUT_SETTLE: what a hopper only passes on comes and goes within it, and sums to nothing.
	// - With no friend near, nobody can use a copy of it: a sum waits FAR_SETTLE. It goes as soon as one comes near.
	class ScriptedMoves
	{
	public:
		static constexpr auto        PUT_SETTLE = 2s;
		static constexpr auto        FAR_SETTLE = 120s;
		static constexpr std::size_t MAX_SUMS = 4096;  // past this every sum is due

		void Add(std::uint32_t a_holder, std::uint32_t a_item, std::int64_t a_count, Clock::time_point a_now)
		{
			if (a_holder == 0 || a_item == 0 || a_count == 0) {
				return;
			}
			const auto it = sums.try_emplace({ a_holder, a_item }, Sum{ 0, a_now }).first;
			it->second.net += a_count;
			if (it->second.net == 0) {
				sums.erase(it);
			}
		}

		// The sums due now, takes first. a_near(holder): a friend is near enough to use a copy of that piece.
		template <class Near>
		std::vector<Change> Due(Clock::time_point a_now, Near a_near)
		{
			const bool                    full = sums.size() > MAX_SUMS;
			std::map<std::uint32_t, bool> nearBy;
			std::vector<Key>              takes, puts;
			for (const auto& [key, sum] : sums) {
				auto near = nearBy.find(key.first);
				if (near == nearBy.end()) {
					near = nearBy.emplace(key.first, a_near(key.first)).first;
				}
				const bool take = sum.net < 0;
				const auto settle = !near->second ? FAR_SETTLE : take ? Clock::duration{} : PUT_SETTLE;
				if (full || a_now - sum.since >= settle) {
					(take ? takes : puts).push_back(key);
				}
			}
			std::vector<Change> out;
			for (const auto& key : takes) {
				Give(key, out);
			}
			for (const auto& key : puts) {
				Give(key, out);
			}
			return out;
		}

		// Every sum at a_holder, now: our player is about to report a move there, which has to come after it.
		std::vector<Change> At(std::uint32_t a_holder)
		{
			std::vector<Change> out;
			std::vector<Key>    keys;
			for (auto it = sums.lower_bound({ a_holder, 0 }); it != sums.end() && it->first.first == a_holder; ++it) {
				keys.push_back(it->first);
			}
			for (const auto& key : keys) {
				Give(key, out);
			}
			return out;
		}

		// Every sum, now (a save or a load: the save's world has them, so the session must).
		std::vector<Change> All()
		{
			std::vector<Change> out;
			while (!sums.empty()) {
				Give(sums.begin()->first, out);
			}
			return out;
		}

		void Clear() { sums.clear(); }

		[[nodiscard]] std::size_t Size() const { return sums.size(); }

	private:
		using Key = std::pair<std::uint32_t, std::uint32_t>;  // (holder, item)

		struct Sum
		{
			std::int64_t      net = 0;
			Clock::time_point since{};  // when the first of it came
		};

		void Give(const Key& a_key, std::vector<Change>& a_out)
		{
			const auto it = sums.find(a_key);
			if (it == sums.end()) {
				return;
			}
			// More than one change may carry goes as several.
			for (auto left = it->second.net; left != 0;) {
				const auto part = std::clamp<std::int64_t>(left, -Protocol::MAX_ITEM_COUNT, Protocol::MAX_ITEM_COUNT);
				a_out.push_back({ a_key.first, a_key.second, static_cast<std::int32_t>(part) });
				left -= part;
			}
			sums.erase(it);
		}

		std::map<Key, Sum> sums;
	};

	// ---- A machine's animations --------------------------------------------------------------------------

	// Whether a piece's scripted animations go to its copies: a container (its use is its contents'), a piece nobody can
	// press (an elevator's car, which blocks its own activation), and an activator whose press stays each player's own. Not
	// one with an open state (that is mirrored, BuiltUse::Mirror) nor one pressed again in the builder's game (a bell: the
	// presser's own copy played it already).
	[[nodiscard]] constexpr bool SharesAnimation(const BuiltUse::Facts& a_facts)
	{
		if (a_facts.workbench || BuiltUse::ReportsState(a_facts)) {
			return false;
		}
		if (a_facts.form == BuiltUse::Form::kContainer) {
			return true;
		}
		return a_facts.form == BuiltUse::Form::kActivator && BuiltUse::UseOf(a_facts) != BuiltUse::Use::kPress;
	}

	using Entry = Protocol::BuiltAnim;

	// The builder's side: the last animation event each of our machines was given.
	class AnimReporter
	{
	public:
		static constexpr auto        POLL = 250ms;
		static constexpr auto        SNAPSHOT = 60s;
		static constexpr std::size_t MAX_TRACKED = 1024;

		// A script gave a_ref the event. False when it can't go.
		bool Played(std::uint32_t a_ref, std::string_view a_event)
		{
			if (!Protocol::IsRuntimeRef(a_ref) || !Protocol::IsBuiltAnimName(a_event) || (last.size() >= MAX_TRACKED && !last.contains(a_ref))) {
				return false;
			}
			last.insert_or_assign(a_ref, Last{ std::string{ a_event }, true });
			return true;
		}

		// The machine is gone (scrapped): the one that has its ID next has played nothing yet.
		void Forget(std::uint32_t a_ref) { last.erase(a_ref); }

		void SendAll() { all = true; }

		// What to send now. a_ours(ref): still a machine of ours whose animations go (forgotten otherwise).
		template <class Ours>
		std::vector<Entry> Poll(Clock::time_point a_now, Ours a_ours)
		{
			std::vector<Entry> out;
			if (a_now < nextPoll) {
				return out;
			}
			nextPoll = a_now + POLL;
			const bool full = all || a_now >= nextSnapshot;
			if (full) {
				all = false;
				nextSnapshot = a_now + SNAPSHOT;
			}
			for (auto it = last.begin(); it != last.end();) {
				if (!full && !it->second.fresh) {
					++it;
					continue;
				}
				if (!a_ours(it->first)) {
					it = last.erase(it);
					continue;
				}
				out.push_back({ it->first, it->second.fresh, it->second.event });
				it->second.fresh = false;
				++it;
			}
			return out;
		}

		void Clear()
		{
			last.clear();
			all = true;
			nextPoll = {};
			nextSnapshot = {};
		}

		[[nodiscard]] std::size_t Size() const { return last.size(); }

	private:
		struct Last
		{
			std::string event;
			bool        fresh = false;
		};

		std::map<std::uint32_t, Last> last;
		bool                          all = true;
		Clock::time_point             nextPoll{};
		Clock::time_point             nextSnapshot{};
	};

	// A friend's side: what each builder's game gave its machines, given to the copies.
	class AnimMirror
	{
	public:
		static constexpr auto         REFRESH = 100ms;
		static constexpr auto         RETRY = 1s;
		static constexpr std::uint8_t MAX_TRIES = 8;  // a graph that won't take an event (its state has no way there) is let be
		static constexpr std::size_t  MAX_MIRRORED = 4096;

		bool Set(std::uint32_t a_builder, const Entry& a_entry)
		{
			const BuiltUse::Key key{ a_builder, a_entry.refId };
			const auto          it = wants.find(key);
			if (it == wants.end()) {
				if (wants.size() >= MAX_MIRRORED) {
					return false;
				}
				wants.emplace(key, Want{ a_entry.event });
				return true;
			}
			if (a_entry.fresh || it->second.event != a_entry.event) {
				it->second = Want{ a_entry.event, it->second.graph };
			}
			return true;
		}

		// Gives the copies what they were not given yet; how many took it. The Engine gives:
		//
		//   std::uintptr_t Graph(const BuiltUse::Key&)                     the copy's loaded animation graph, 0 while there is none
		//   bool           Play(const BuiltUse::Key&, const std::string&)  false if the graph didn't take it
		//
		// A graph made anew (the copy's cell loaded again) starts at the beginning, so it is given the event again.
		template <class Engine>
		std::size_t Refresh(Engine& a_engine, Clock::time_point a_now)
		{
			if (a_now < nextRefresh) {
				return 0;
			}
			nextRefresh = a_now + REFRESH;
			std::size_t played = 0;
			for (auto& [key, want] : wants) {
				const auto graph = a_engine.Graph(key);
				if (graph == 0) {
					continue;
				}
				if (graph != want.graph) {
					want.graph = graph;
					want.waiting = true;
					want.tries = 0;
					want.nextTry = {};
				}
				if (!want.waiting || a_now < want.nextTry) {
					continue;
				}
				if (a_engine.Play(key, want.event)) {
					want.waiting = false;
					++played;
				} else if (++want.tries >= MAX_TRIES) {
					want.waiting = false;
					++refused;
				} else {
					want.nextTry = a_now + RETRY;
				}
			}
			playedTotal += played;
			return played;
		}

		// The piece is gone (scrapped), or everything of a builder who left.
		void Forget(const BuiltUse::Key& a_key) { wants.erase(a_key); }
		void ForgetBuilder(std::uint32_t a_builder)
		{
			std::erase_if(wants, [&](const auto& a_entry) { return a_entry.first.first == a_builder; });
		}

		// The copies are other references now (a load): each is given its event again.
		void Invalidate()
		{
			for (auto& [key, want] : wants) {
				want.graph = 0;
			}
			nextRefresh = {};
		}

		void Clear()
		{
			wants.clear();
			nextRefresh = {};
		}

		[[nodiscard]] std::size_t   Size() const { return wants.size(); }
		[[nodiscard]] std::uint64_t Played() const { return playedTotal; }
		[[nodiscard]] std::uint64_t Refused() const { return refused; }
		[[nodiscard]] std::string   WantOf(const BuiltUse::Key& a_key) const
		{
			const auto it = wants.find(a_key);
			return it != wants.end() ? it->second.event : std::string{};
		}

	private:
		struct Want
		{
			std::string       event;
			std::uintptr_t    graph = 0;  // the graph it was given to, or tried on
			bool              waiting = true;
			std::uint8_t      tries = 0;
			Clock::time_point nextTry{};
		};

		std::map<BuiltUse::Key, Want> wants;
		Clock::time_point             nextRefresh{};
		std::uint64_t                 playedTotal = 0;
		std::uint64_t                 refused = 0;
	};

	// The entries in packets of at most a_max.
	[[nodiscard]] inline std::vector<std::vector<Entry>> Chunks(const std::vector<Entry>& a_entries, std::size_t a_max = Protocol::MAX_BUILT_ANIM_ENTRIES)
	{
		std::vector<std::vector<Entry>> chunks;
		for (std::size_t i = 0; i < a_entries.size(); i += a_max) {
			chunks.emplace_back(a_entries.begin() + static_cast<std::ptrdiff_t>(i), a_entries.begin() + static_cast<std::ptrdiff_t>((std::min)(i + a_max, a_entries.size())));
		}
		return chunks;
	}
}
