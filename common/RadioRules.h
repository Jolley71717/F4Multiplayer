#pragma once

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

// Everyone on the same radio station hears the same at the same moment, songs and the DJ's lines: the rules, free of the game,
// so they are tested.
//
// Each game runs a station by itself: scenes whose radio actions play a song (a sound) or say a line (a topic's info). Of the
// players listening to a station one leads. The others' games hold their own scene on that station and play what the leader's
// plays, item by item, from the same place in it. So an announcement and the song it announces come from one game, and nothing in
// a follower's quests moves because of the radio.
//
// The numbers are proposals until they are measured in the game.
namespace RadioRules
{
	using Clock = std::chrono::steady_clock;
	using namespace std::chrono_literals;

	constexpr float         SHORTEST_SONG = 30.0f;  // seconds: a signal's beep or a play's effect is shorter
	constexpr std::uint32_t FEWEST_SONGS = 3;       // a quest that broadcasts has this many songs on its station
	constexpr std::uint32_t FEWEST_LINES = 20;      // or this many infos
	constexpr std::uint32_t TOLERANCE_MS = 2000;    // a song this far apart, or more, is put right
	constexpr std::uint32_t FROM_START_MS = 1000;   // an item the leader is no further into than this is played from its start
	constexpr std::uint32_t LAST_SONG_MS = 5000;    // of an item come upon partway, less than this left is not worth playing
	constexpr std::uint32_t LAST_LINE_MS = 2000;
	constexpr auto          OWN_LINE = 3s;       // a line of ours still speaking when the next item comes may finish for this long
	constexpr auto          PAUSED_LEADER = 3s;  // a paused leader whose item ran out leads this much longer
	constexpr auto          LONGEST_WISH = 10min;  // a host waits this long for the leader's station to go round
	constexpr auto          UNHEARD = 2s;          // a station nobody has heard for this long is heard no more: the signal flickers
	constexpr auto          LONGEST_SKIP = 3s;  // a game that leads again skips the rest of its own round for this long at most

	// A running radio action of a scene, as the game has it.
	struct Action
	{
		bool  running = false;         // its status says running and not complete
		bool  sound = false;           // it has a sound of its own
		bool  topic = false;           // it says a topic's line
		bool  lineBySubtype = false;   // its line comes from a dialogue subtype (Radio Freedom's announcer)
		bool  transmitter = false;     // its alias holds a radio transmitter (a holotape's holds the player)
		float seconds = 0.0f;          // how long its sound is, 0 while that is not known
	};

	// Whether an action plays a song. By what it is, never by a list of stations or songs, so a mod's station counts as well.
	constexpr bool IsSong(const Action& a_action)
	{
		return a_action.running && a_action.sound && !a_action.topic && !a_action.lineBySubtype && a_action.transmitter && a_action.seconds >= SHORTEST_SONG;
	}

	// What a quest puts on a station (a transmitter), over all its scenes.
	struct Repertoire
	{
		bool          objectives = false;  // the quest has some: its station is part of a job
		std::uint32_t songs = 0;           // different ones, of SHORTEST_SONG or more
		std::uint32_t lines = 0;           // different infos
		bool          others = false;      // it says lines of other quests: those offer their jobs (Radio Freedom's announcer)
	};

	// Whether its scenes are a broadcast, which a follower's game may hold: a station to listen to, not a signal that leads to a
	// quest. By what it is too.
	constexpr bool IsBroadcast(const Repertoire& a_repertoire)
	{
		return !a_repertoire.objectives && (a_repertoire.songs >= FEWEST_SONGS || a_repertoire.lines >= FEWEST_LINES);
	}

	enum class Kind : std::uint8_t
	{
		kNothing,  // between two items, or nothing told
		kSong,
		kLine,
	};

	// Whether a radio action says lines of other quests. With the subtype flag the game looks the topic up among all quests, whatever
	// topic the action has too (StartAction +416F80, ID 2196835): the flag decides alone. Quests by form ID, 0: no topic, or no owner.
	constexpr bool SaysOthers(bool a_bySubtype, std::uint32_t a_topicOwner, std::uint32_t a_quest)
	{
		return a_bySubtype || (a_topicOwner != 0 && a_topicOwner != a_quest);
	}

	// What of our quests reaches the others and theirs us: our own settings, and whether the session shares the story.
	struct Sharing
	{
		bool quests = true;    // bSyncQuests
		bool radiants = true;  // bSharedRadiants
		bool story = true;
	};

	// Whether this game goes along on a broadcast. While it follows, its own lines are not said and move no quest of its own: the
	// leader's do, and the job comes by quest sync. Where that brings none, a station that says other quests' lines stays our own.
	constexpr bool GoesAlong(const Repertoire& a_repertoire, const Sharing& a_sharing)
	{
		return IsBroadcast(a_repertoire) && (!a_repertoire.others || (a_sharing.quests && a_sharing.radiants && a_sharing.story));
	}

	// What a station plays, and the place in it: a song by its sound's form, or one response of a DJ's line by its info's.
	struct Item
	{
		Kind          kind = Kind::kNothing;
		std::uint32_t form = 0;
		std::uint8_t  response = 0;
		std::uint8_t  count = 0;  // the leader counts the items, so the same one again is another
		std::uint32_t positionMs = 0;
		std::uint32_t durationMs = 0;  // 0: not known
		bool          paused = false;

		bool operator==(const Item&) const = default;
	};

	constexpr bool Same(const Item& a_one, const Item& a_other)
	{
		return a_one.kind == a_other.kind && a_one.form == a_other.form && a_one.response == a_other.response && a_one.count == a_other.count;
	}

	// Where an item told a_since ago is now. Nothing once it has ended, or when none was told. One of unknown length goes on.
	constexpr std::optional<Item> Now(const Item& a_told, Clock::duration a_since)
	{
		if (a_told.kind == Kind::kNothing) {
			return std::nullopt;
		}
		const auto since = a_told.paused ? 0 : std::max<std::int64_t>(0, std::chrono::duration_cast<std::chrono::milliseconds>(a_since).count());
		const auto position = static_cast<std::int64_t>(a_told.positionMs) + since;
		if (position > INT32_MAX || (a_told.durationMs != 0 && position >= a_told.durationMs)) {
			return std::nullopt;
		}
		auto now = a_told;
		now.positionMs = static_cast<std::uint32_t>(position);
		return now;
	}

	// What is left of an item, nothing when its length is not known.
	constexpr std::optional<std::uint32_t> LeftMs(const Item& a_item)
	{
		if (a_item.durationMs == 0) {
			return std::nullopt;
		}
		return a_item.durationMs > a_item.positionMs ? a_item.durationMs - a_item.positionMs : 0;
	}

	enum class Do : std::uint8_t
	{
		kNothing,
		kSeek,  // the same song: move our sound to the leader's place
		kPlay,  // play the leader's item, instead of ours if any (StartMs: from where)
	};

	// What a follower's game does about what the leader hears, both as they are now (Now). a_lineWaited: how long the leader's item
	// has been waiting for a line of ours to finish.
	constexpr Do Judge(const std::optional<Item>& a_leaders, const std::optional<Item>& a_ours, bool a_maySeek, Clock::duration a_lineWaited)
	{
		if (!a_leaders || a_leaders->kind == Kind::kNothing || a_leaders->paused || (a_ours && a_ours->paused)) {
			return Do::kNothing;
		}
		const auto left = LeftMs(*a_leaders);
		if (a_ours && Same(*a_leaders, *a_ours)) {
			// A line is short, and the next item puts it right.
			const auto apart = a_leaders->positionMs > a_ours->positionMs ? a_leaders->positionMs - a_ours->positionMs : a_ours->positionMs - a_leaders->positionMs;
			const bool ending = left && *left < LAST_SONG_MS;
			return a_leaders->kind == Kind::kSong && a_maySeek && !ending && apart >= TOLERANCE_MS ? Do::kSeek : Do::kNothing;
		}
		if (a_ours && a_ours->kind == Kind::kLine && a_lineWaited < OWN_LINE) {
			return Do::kNothing;
		}
		// Come upon partway and nearly over: the next one. A short line is played all the same when it has just begun.
		if (a_leaders->positionMs > FROM_START_MS && left && *left < (a_leaders->kind == Kind::kSong ? LAST_SONG_MS : LAST_LINE_MS)) {
			return Do::kNothing;
		}
		return Do::kPlay;
	}

	// From where to play the leader's item, our own copy of it being a_oursMs long (0: not known). A line's recording in another
	// language has another length: the same part of the way into it then.
	constexpr std::uint32_t StartMs(const Item& a_leaders, std::uint32_t a_oursMs)
	{
		if (a_leaders.positionMs <= FROM_START_MS) {
			return 0;
		}
		if (a_oursMs == 0 || a_leaders.durationMs == 0) {
			return a_leaders.positionMs;
		}
		const auto     apart = a_oursMs > a_leaders.durationMs ? a_oursMs - a_leaders.durationMs : a_leaders.durationMs - a_oursMs;
		constexpr auto part = 20u;  // 5 %
		if (apart <= a_leaders.durationMs / part) {
			return std::min(a_leaders.positionMs, a_oursMs);
		}
		return static_cast<std::uint32_t>(static_cast<std::uint64_t>(std::min(a_leaders.positionMs, a_leaders.durationMs)) * a_oursMs / a_leaders.durationMs);
	}

	// Whether the leader's place in an item, told anew a_since after the last time, isn't where it would be by then: the leader
	// loaded a save and is back in the song, or stood still and goes on.
	constexpr bool Jumped(const Item& a_before, const Item& a_now, Clock::duration a_since)
	{
		if (a_now.kind == Kind::kNothing || !Same(a_before, a_now)) {
			return false;
		}
		if (a_before.paused) {
			return !a_now.paused;
		}
		const auto by = static_cast<std::int64_t>(a_before.positionMs) + std::max<std::int64_t>(0, std::chrono::duration_cast<std::chrono::milliseconds>(a_since).count());
		const auto apart = by - static_cast<std::int64_t>(a_now.positionMs);
		return apart >= static_cast<std::int64_t>(TOLERANCE_MS) || -apart >= static_cast<std::int64_t>(TOLERANCE_MS);
	}

	// How often a song may be moved: once, and once more after our game was paused or loading, or after the leader jumped.
	class Seeks
	{
	public:
		void NewItem() { left = true; }
		void GameHeld() { left = true; }
		void LeaderJumped() { left = true; }
		void Used() { left = false; }

		[[nodiscard]] bool May() const { return left; }

	private:
		bool left = true;
	};

	// Whether a station has gone round: its next radio action starts at a phase no later than the last one's in the same scene, or in
	// a scene that already played this round (Radio Freedom's loop, which plays each song in a scene of its own). That is when a
	// host who wishes for the lead gets it: a DJ announces a song, plays it and speaks of it afterwards, all of it one game's.
	class Round
	{
	public:
		// A radio action starts: whether a new round begins with it.
		bool Starts(std::uint32_t a_scene, std::uint32_t a_phase)
		{
			const bool played = std::ranges::find(scenes, a_scene) != scenes.end();
			const bool round = !scenes.empty() && (a_scene == scene ? a_phase <= phase : played);
			if (round) {
				scenes.clear();
			}
			if (round || !played) {
				scenes.push_back(a_scene);
			}
			scene = a_scene;
			phase = a_phase;
			return round;
		}

	private:
		std::vector<std::uint32_t> scenes;  // those that played this round
		std::uint32_t              scene = 0;
		std::uint32_t              phase = 0;
	};

	constexpr bool Unheard(Clock::duration a_sinceHeard)
	{
		return a_sinceHeard >= UNHEARD;
	}

	// A held station let go in a game that now leads skips the rest of its round without a sound: its own closing line would speak of a
	// song nobody heard. Whether the radio action starting now is where it goes on aloud: at a phase no later than the held one's, in
	// another scene, or after LONGEST_SKIP.
	constexpr bool SkipEnds(std::uint32_t a_heldScene, std::uint32_t a_heldPhase, std::uint32_t a_scene, std::uint32_t a_phase, Clock::duration a_skipped)
	{
		return a_scene != a_heldScene || a_phase <= a_heldPhase || a_skipped >= LONGEST_SKIP;
	}

	// Whether a held action opens its scene's round, and so is played aloud itself instead: a line with no radio action before it. A
	// song never is, it would come without its announcement.
	constexpr bool OpensRound(bool a_line, std::uint32_t a_phase, std::uint32_t a_firstPhase)
	{
		return a_line && a_phase <= a_firstPhase;
	}

	// Whether a leader asked to yield does, now that its next item is about to start: when the station goes round, or at any item once
	// it was asked long ago (a station may never go round).
	constexpr bool MayYield(bool a_round, Clock::duration a_asked)
	{
		return a_round || a_asked >= LONGEST_WISH;
	}

	// Who leads one station: when nobody does, the host if they listen, else whoever has listened longest. A leader stays one until
	// they stop listening, or are paused past their item's end. A host who tunes in while a friend leads wishes for the lead and
	// gets it when the leader yields it (MayYield).
	class Lead
	{
	public:
		// A player listens to the station. Said again it changes nothing.
		void Listens(std::uint32_t a_player, bool a_host, Clock::time_point a_now)
		{
			if (!Find(a_player)) {
				listeners.push_back({ a_player, a_host, a_now, std::nullopt });
			}
			Choose();
		}

		// A player tuned away, switched the radio off or left the session.
		void Stopped(std::uint32_t a_player)
		{
			std::erase_if(listeners, [&](const Listener& a_listener) { return a_listener.player == a_player; });
			Choose();
		}

		// A player's game is paused, or goes on.
		void Paused(std::uint32_t a_player, bool a_paused, Clock::time_point a_now)
		{
			const auto listener = Find(a_player);
			if (!listener) {
				return;
			}
			if (!a_paused) {
				listener->pausedAt.reset();
				listener->out = false;
			} else if (!listener->pausedAt) {
				listener->pausedAt = a_now;
			}
			Choose();
		}

		// Time went by. a_itemOver: when the leader's item runs out for the others, or has.
		void Tick(Clock::time_point a_now, Clock::time_point a_itemOver)
		{
			for (auto& listener : listeners) {
				listener.out = listener.pausedAt && a_now >= std::max(*listener.pausedAt, a_itemOver) + PAUSED_LEADER;
			}
			Choose();
		}

		// Whether a host wishes for the lead: the leader is asked to yield.
		[[nodiscard]] bool Wished() const { return Wishing() != nullptr; }

		// The leader yielded.
		void Yielded()
		{
			if (const auto host = Wishing()) {
				leader = host->player;
			}
		}

		[[nodiscard]] std::optional<std::uint32_t> Leader() const { return leader; }
		[[nodiscard]] bool                         Empty() const { return listeners.empty(); }
		[[nodiscard]] bool                         Has(std::uint32_t a_player) const { return std::ranges::find(listeners, a_player, &Listener::player) != listeners.end(); }

	private:
		struct Listener
		{
			std::uint32_t                    player = 0;
			bool                             host = false;
			Clock::time_point                since{};
			std::optional<Clock::time_point> pausedAt;
			bool                             out = false;  // paused too long to lead
		};

		Listener* Find(std::uint32_t a_player)
		{
			const auto at = std::ranges::find(listeners, a_player, &Listener::player);
			return at == listeners.end() ? nullptr : &*at;
		}

		// The host, listening while somebody else leads.
		[[nodiscard]] const Listener* Wishing() const
		{
			const auto host = std::ranges::find_if(listeners, [](const Listener& a_listener) { return a_listener.host && !a_listener.pausedAt; });
			return host != listeners.end() && leader && *leader != host->player ? &*host : nullptr;
		}

		// Whoever leads goes on; else the host, else the longest here (the first in the list), of those not paused if any.
		void Choose()
		{
			if (const auto now = leader ? Find(*leader) : nullptr; now && !now->out) {
				return;
			}
			leader.reset();
			for (const bool pausedToo : { false, true }) {
				const Listener* next = nullptr;
				for (const auto& listener : listeners) {
					if (listener.out || (listener.pausedAt && !pausedToo)) {
						continue;
					}
					if (!next || (listener.host && !next->host)) {
						next = &listener;
					}
				}
				if (next) {
					leader = next->player;
					return;
				}
			}
		}

		std::vector<Listener>        listeners;  // in the order they tuned in
		std::optional<std::uint32_t> leader;
	};
}
