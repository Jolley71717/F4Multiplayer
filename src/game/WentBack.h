#pragma once

#include "Protocol.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

// The session went back with an earlier save of the host's (common/SessionBack.h) while a friend's game ran on: what that game
// puts back of it, and when it tells its player that a save of theirs is needed. Kept free of the game so it can be tested.
namespace WentBack
{
	// The locks opened since that save, which the session has locked again (Protocol::RefState::kWentBack). A safe or a box is
	// locked as soon as it is here. A door could shut our player in (a rejoin or a load in the very room it closes), so it is
	// locked as it next loads: only once it was seen gone, by a look with our player settled in the world. One that stands open
	// is left, and starts over. Until then the door is as it was, and a use of it is told as any other.
	class Locks
	{
	public:
		struct Look
		{
			bool here = false;     // loaded, in an attached cell
			bool door = false;
			bool open = false;     // it stands open, or is opening
			bool settled = false;  // our player has been in the world for a while: what isn't loaded now is somewhere else
		};

		void Told(const Protocol::RefState& a_state) { waiting.insert_or_assign(a_state.refId, Entry{ a_state, false }); }

		// Another word on it since, ours or a friend's.
		void Drop(std::uint32_t a_id) { waiting.erase(a_id); }
		void Clear() { waiting.clear(); }

		[[nodiscard]] bool        Empty() const { return waiting.empty(); }
		[[nodiscard]] std::size_t Size() const { return waiting.size(); }

		// The locks to put on now, each once. a_look: how our game has a reference.
		template <class Look_>
		std::vector<Protocol::RefState> Due(Look_&& a_look)
		{
			std::vector<Protocol::RefState> due;
			for (auto it = waiting.begin(); it != waiting.end();) {
				auto&      entry = it->second;
				const Look look = a_look(it->first);
				if (!look.here) {
					entry.away = entry.away || look.settled;
				} else if (look.door && (!entry.away || look.open)) {
					entry.away = false;
				} else {
					due.push_back(entry.state);
					it = waiting.erase(it);
					continue;
				}
				++it;
			}
			return due;
		}

	private:
		struct Entry
		{
			Protocol::RefState state;
			bool               away = false;  // seen gone since it was told
		};

		std::unordered_map<std::uint32_t, Entry> waiting;
	};

	// Whether our player is told to load a save of theirs from before: when their world stood through a going back that undid
	// something it can't take back (Protocol::Welcome::wentBackBeyond), or that leaves a character of a story lying dead here.
	// Once for each time. A world loaded since is as its save has it: nothing is told.
	class Notice
	{
	public:
		// Welcomed. True: tell them now.
		[[nodiscard]] bool OnWelcome(bool a_hosting, std::uint64_t a_session, std::uint32_t a_wentBack, std::uint32_t a_beyond)
		{
			const bool stood = !a_hosting && stands && a_session == session && a_wentBack > count;
			rose = stood;
			const bool tell = stood && a_beyond > count;
			through = stood && !tell;
			stands = true;
			session = a_session;
			count = a_wentBack;
			return tell;
		}

		// The last welcome was into the session gone back since our world was in it: what we had still to report is undone in it.
		[[nodiscard]] bool Rose() const { return rose; }

		// A character of a story the session had dead before is alive in the host's game, and stays dead here. True: tell them now.
		[[nodiscard]] bool OnStoryBody()
		{
			const bool tell = through;
			through = false;
			return tell;
		}

		// A save was loaded. In the session its world is brought up to it as any, so it stands in it from there.
		void OnLoad(bool a_inSession)
		{
			stands = stands && a_inSession;
			through = false;
		}

	private:
		bool          stands = false;   // our world was in `session` when it had gone back `count` times
		bool          through = false;  // it stood through a going back, and nothing was told of it
		bool          rose = false;
		std::uint64_t session = 0;
		std::uint32_t count = 0;
	};

	// The shared quests that failed in our running game and that the session has no more failed since it went back. Nothing in the
	// game takes a failure back alone: Quest.Reset (+66BB30, ID 2207747) clears every stage, a run-once quest never starts again
	// (+66B440, ID 2207742), and the stages set anew would give their rewards twice. So the player is asked to load a save of
	// theirs instead (Offer).
	using Time = std::filesystem::file_time_type;  // the clock of the saves' files
	using Clock = std::chrono::steady_clock;

	struct Failed
	{
		std::uint32_t quest = 0;
		std::uint16_t stage = 0;
		Time          at{};  // when it was first seen done here

		bool operator==(const Failed&) const = default;
	};

	class Failures
	{
	public:
		static constexpr auto LIST_WITHIN = std::chrono::seconds(30);  // the session's list follows the welcome at once
		static constexpr auto SETTLE = std::chrono::seconds(3);        // ... and its packets each other

		// Seen done in this world, and not so at the first look: one the world was loaded with is never the session's to undo.
		void Done(std::uint32_t a_quest, std::uint16_t a_stage, Time a_at)
		{
			done.try_emplace({ a_quest, a_stage }, a_at);
			ours.erase({ a_quest, a_stage });  // done anew, in a world loaded since
		}

		// The session has it: a friend's report, its list, or ours.
		void Had(std::uint32_t a_quest, std::uint16_t a_stage)
		{
			had.insert({ a_quest, a_stage });
			if (since) {
				listed.insert({ a_quest, a_stage });
			}
		}

		// Welcomed. a_wentBack: our world stood through a going back that undid something (Notice::OnWelcome). The list begins anew
		// with each welcome, so one cut off by a lost link counts for nothing.
		void OnWelcome(std::uint64_t a_session, bool a_wentBack, Clock::time_point a_now)
		{
			if (std::exchange(session, a_session) != a_session) {
				had.clear();
				ours.clear();
				since.reset();
			}
			if (a_wentBack || since) {
				since = a_now;
				lastPacket.reset();
				listed.clear();
			}
		}

		// A packet of the session's list. A full one may have another after it, and one without a stage says nothing: the server sends
		// an empty one ahead of the list to a game that counted container changes past the session's file (ServerRun::sendWorldState).
		// A quest mod's plan brings some stages in a packet too, maybe ahead of a list that is owed: hence SETTLE.
		void Listed(std::span<const Protocol::QuestStage> a_stages, Clock::time_point a_now)
		{
			if (!since || a_stages.empty()) {
				return;
			}
			for (const auto& stage : a_stages) {
				listed.insert({ stage.quest, stage.stage });
			}
			lastPacket = a_stages.size() < Protocol::WORLD_STATE_CHUNK ? std::optional{ a_now } : std::nullopt;
		}

		// Once after each going back, while welcomed: the failures it undid, the earliest first (none: an empty list). Each is given
		// once. a_failing(quest): of a quest that reads failed here, the stages done whose entry fails it (none: a script failed it,
		// with the last stage done); nullopt: it isn't failed.
		template <class Failing>
		[[nodiscard]] std::optional<std::vector<Failed>> Take(Clock::time_point a_now, Failing&& a_failing)
		{
			if (!since || (a_now - *since < LIST_WITHIN && (!lastPacket || a_now - *lastPacket < SETTLE))) {
				return std::nullopt;
			}
			since.reset();
			std::vector<Failed> undone;
			for (auto it = done.begin(); it != done.end();) {
				const auto quest = it->first.first;
				const auto end = done.upper_bound({ quest, std::uint16_t{ 0xFFFF } });
				if (std::optional<std::vector<std::uint16_t>> failing = a_failing(quest)) {
					if (failing->empty()) {
						auto last = end;
						for (auto at = it; at != end; ++at) {
							if (had.contains(at->first) && (last == end || at->second >= last->second)) {
								last = at;
							}
						}
						if (last != end) {
							failing->push_back(last->first.second);
						}
					}
					// All of them, or it is failed in the session too. One without a time was done as the world was loaded.
					const auto gone = [&](std::uint16_t a_stage) { return done.contains({ quest, a_stage }) && had.contains({ quest, a_stage }) && !listed.contains({ quest, a_stage }); };
					if (!failing->empty() && std::ranges::all_of(*failing, gone)) {
						const auto first = std::ranges::min(*failing, {}, [&](std::uint16_t a_stage) { return done.at({ quest, a_stage }); });
						undone.push_back({ quest, first, done.at({ quest, first }) });
						for (const auto stage : *failing) {
							ours.insert({ quest, stage });
						}
					}
				}
				it = end;
			}
			for (const auto& key : ours) {
				done.erase(key);
			}
			std::ranges::stable_sort(undone, {}, &Failed::at);
			return undone;
		}

		// This failure is our game's alone since the session went back: never told to it again. Kept over a load, as the save may
		// have been made after it.
		[[nodiscard]] bool Ours(std::uint32_t a_quest, std::uint16_t a_stage) const { return ours.contains({ a_quest, a_stage }); }

		void OnLoad()
		{
			done.clear();
			since.reset();
		}

	private:
		using Key = std::pair<std::uint32_t, std::uint16_t>;

		std::map<Key, Time>              done;
		std::set<Key>                    had, listed, ours;
		std::uint64_t                    session = 0;
		std::optional<Clock::time_point> since;       // waiting for the list since
		std::optional<Clock::time_point> lastPacket;  // its last packet came, as far as we can tell
	};

	struct Save
	{
		std::string name;  // the file's, without ".fos"
		Time        at{};

		bool operator==(const Save&) const = default;
	};

	// Our player's newest save from before a failure at a_failed. Only of the world they are in: the save it was loaded from
	// (a_loaded, if it still is that file) or one made since (a_loadedAt). One older than that may be of another go at the same
	// time, with the failure in it. A file is written a moment after its world was read, and a failure seen a moment after it
	// happened, so one made just before doesn't count.
	inline constexpr auto JUST_BEFORE = std::chrono::seconds(10);

	[[nodiscard]] inline std::optional<Save> Before(std::span<const Save> a_saves, const std::optional<Save>& a_loaded, Time a_loadedAt, Time a_failed)
	{
		std::optional<Save> best;
		for (const auto& save : a_saves) {
			if ((a_loaded && save == *a_loaded) || (save.at >= a_loadedAt && save.at < a_failed - JUST_BEFORE)) {
				if (!best || save.at > best->at) {
					best = save;
				}
			}
		}
		return best;
	}

	// The box that offers that save: one for all the failures, once our player can answer calmly. It has no time limit.
	class Offer
	{
	public:
		static constexpr auto          CALM_FOR = std::chrono::seconds(3);
		static constexpr std::uint32_t KEEP_PLAYING = 0;  // the box's first button, which Tab presses
		static constexpr std::uint32_t LOAD = 1;

		// Another going back before the box was up adds to it. One while it is up waits: its answer is for what it names, and a
		// player who keeps playing is then asked about all of them.
		void Ask(std::vector<Failed> a_failed)
		{
			auto& to = shown ? later : failed;
			to.insert(to.end(), a_failed.begin(), a_failed.end());
			std::ranges::stable_sort(to, {}, &Failed::at);
		}
		void Drop()
		{
			failed.clear();
			later.clear();
			shown = false;
			calm.reset();
			++serial;
		}

		// True once: show it now.
		[[nodiscard]] bool Show(Clock::time_point a_now, bool a_calm)
		{
			if (failed.empty() || shown) {
				return false;
			}
			if (!a_calm) {
				calm.reset();
				return false;
			}
			if (!calm) {
				calm = a_now;
			}
			shown = a_now - *calm >= CALM_FOR;
			return shown;
		}

		// A press of box a_serial. True: load the save.
		[[nodiscard]] bool Answer(std::uint32_t a_serial, std::uint32_t a_button)
		{
			if (!shown || a_serial != serial) {
				return false;
			}
			if (a_button == LOAD || later.empty()) {
				Drop();
				return a_button == LOAD;
			}
			auto all = std::move(failed);
			all.insert(all.end(), later.begin(), later.end());
			Drop();
			Ask(std::move(all));
			return false;
		}

		[[nodiscard]] bool                       Open() const { return !failed.empty(); }
		[[nodiscard]] bool                       Shown() const { return shown; }
		[[nodiscard]] std::uint32_t              Serial() const { return serial; }
		[[nodiscard]] const std::vector<Failed>& All() const { return failed; }  // the earliest first

	private:
		std::vector<Failed>              failed, later;
		std::optional<Clock::time_point> calm;
		std::uint32_t                    serial = 0;
		bool                             shown = false;
	};
}
