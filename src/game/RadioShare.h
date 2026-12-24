#pragma once

#include "Protocol.h"
#include "RadioRules.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// One game's part in the radio everyone hears together, free of the game, so it is tested (common/RadioRules.h has the rules,
// common/RadioBook.h the server's part). For each station it knows whether this game leads it or follows: it says what plays here,
// holds the game's own broadcast while somebody else leads, and plays the leader's items in its place, songs and DJ lines alike.
//
// The game under it is an Engine:
//   std::vector<Look> Looks()             every station heard here now, by our player or by a radio near them
//   void Hold(station)                    our own broadcast there stands still from now on (RadioHold), what it plays ends
//   void Release(station)                 ... and goes on by itself, from its next round on
//   bool Play(station, const RadioState&) the leader's song or line, from its positionMs on where the kind can start there (a line
//                                         starts at its beginning and is moved with Seek). False: this game has no such recording
//   void Seek(station, ms)                moves what Play started
//   void Stop(station)                    ends what Play started
namespace RadioShare
{
	using namespace std::chrono_literals;
	using RadioRules::Clock;
	using Protocol::RadioState;

	constexpr auto SAY_AGAIN = 10s;     // a station's report, though nothing changed: a lost one is made up for
	constexpr auto SILENCE = 1s;        // a leader's station with nothing playing for this long is told as silent: items follow each other
	constexpr auto STARTS_WITHIN = 3s;  // an item we play is seen playing by then, or it is left out
	constexpr auto ENDS_WITHIN = 500ms;  // a sound gone this near its own end has ended; one gone earlier went with the radio that carried it
	constexpr auto SETTLES = 1s;        // a song started partway in still reads as at its beginning for a moment: not judged so soon
	constexpr auto TRY_AGAIN = 1s;      // ... and is started again where the leader is, this long after its last start at the soonest
	constexpr auto LASTED = 3s;         // a start that was heard this long was no failure: the listeners changed
	constexpr int  MOST_STARTS = 3;     // this many others in one item: a game that keeps throwing it away is let be until the next

	// What Play started, as it is now.
	struct Sound
	{
		std::uint32_t positionMs = 0;
		std::uint32_t durationMs = 0;  // of our own recording; 0: not known yet
	};

	// A station as this game has it now.
	struct Look
	{
		std::uint32_t        station = 0;
		bool                 listens = false;  // our player hears it, from the Pip-Boy or a radio near them; a friend's radio (a stand-in's) doesn't count
		bool                 heard = false;    // any radio here plays it, a stand-in's too
		bool                 signal = false;   // a scene that is no broadcast speaks there now (a job's, a distress signal): it is let speak
		RadioState           own;              // what the game's own scenes play there: sound or info, response, voice type, position, length
		std::optional<Sound> ours;             // what Play started, once it is heard
	};

	inline bool Plays(const RadioState& a_state) { return a_state.sound != 0 || a_state.info != 0; }

	// The same recording, whichever time it is played.
	inline bool SameRecording(const RadioState& a_one, const RadioState& a_other)
	{
		return a_one.sound == a_other.sound && a_one.info == a_other.info && a_one.response == a_other.response;
	}

	inline RadioRules::Item ItemOf(const RadioState& a_state)
	{
		if (!Plays(a_state)) {
			return {};
		}
		return {
			.kind = a_state.sound != 0 ? RadioRules::Kind::kSong : RadioRules::Kind::kLine,
			.form = a_state.sound != 0 ? a_state.sound : a_state.info,
			.response = a_state.response,
			.count = a_state.item,
			.positionMs = a_state.positionMs,
			.durationMs = a_state.durationMs,
			.paused = (a_state.flags & RadioState::kPaused) != 0,
		};
	}

	struct Options
	{
		bool seekLines = true;  // a DJ's line can be moved; else one come upon partway stays silent until the next item
	};

	class Share
	{
	public:
		Share() = default;
		explicit Share(Options a_options) :
			options(a_options)
		{}

		// The server's word on a station: who leads it and what plays there.
		void OnWord(const RadioState& a_word, Clock::time_point a_now)
		{
			auto&      station = stations[a_word.source];
			const bool led = station.Leads();
			const bool newLead = station.word.sequence != a_word.sequence;
			const bool asked = station.Asked();
			if (RadioRules::Jumped(ItemOf(station.word), ItemOf(a_word), a_now - station.arrived)) {
				station.seeks.LeaderJumped();
				if (station.playing && station.playing->over) {
					station.playing.reset();  // it ended here, and there is more of it again
				}
			}
			station.word = a_word;
			station.arrived = a_now;
			if (station.Asked() && (!asked || newLead)) {
				station.askedAt = a_now;
			}
			if (station.Leads()) {
				// Asked and already yielded: that word was on its way, the next one names the new leader.
				if (station.yielded && !station.Asked()) {
					station.yielded = false;
				}
				if (!led || newLead) {
					// What the server knows of is what we go on from, under its count: our own word come back, or the last leader's item.
					station.told = a_word;
					station.lastPosition = 0;  // of an item long gone: the one that plays now didn't begin anew
					station.sayNow = true;
				}
			} else {
				station.yielded = false;
			}
		}

		// Once a frame, or a few times a second. a_paused: our game stands still (the pause menu, a loading screen).
		template <class Engine>
		void Frame(Engine& a_engine, bool a_paused, Clock::time_point a_now)
		{
			const bool wentOn = std::exchange(paused, a_paused) && !a_paused;
			for (auto& [id, station] : stations) {
				station.look = { .station = id };
			}
			for (auto& look : a_engine.Looks()) {
				stations[look.station].look = std::move(look);
			}
			for (auto at = stations.begin(); at != stations.end();) {
				auto& [id, station] = *at;
				if (station.look.heard) {
					station.heardAt = a_now;
				}
				if (station.look.listens) {
					station.listenedAt = a_now;
				}
				if (wentOn) {
					station.seeks.GameHeld();
				}
				if (!a_paused) {
					if (station.Heard(a_now) && station.Follows()) {
						Follow(a_engine, id, station, a_now);
					} else {
						LetGo(a_engine, id, station, a_now);
					}
				}
				Say(id, station, a_now);
				at = station.Forgotten() ? stations.erase(at) : std::next(at);
			}
		}

		// A broadcast's radio action is about to start on a station (RadioHold's StartAction). True: hold it. That is so while
		// somebody else leads, and when we lead, were asked to yield and the station goes round: then the server is told.
		[[nodiscard]] bool Starts(std::uint32_t a_station, std::uint32_t a_scene, std::uint32_t a_phase, Clock::time_point a_now)
		{
			auto&      station = stations[a_station];
			const bool round = station.round.Starts(a_scene, a_phase);
			if (station.held) {
				return true;
			}
			if (!station.Leads() || !station.Asked() || !RadioRules::MayYield(round, a_now - station.askedAt)) {
				return false;
			}
			station.held = station.yielded = true;
			reports.push_back({ .flags = RadioState::kOn | RadioState::kYielded, .sequence = station.word.sequence, .item = station.told.item, .source = a_station });
			station.told.Silent();
			station.saidAt = a_now;
			return true;
		}

		// Before a load: every hold and sound goes with the world. The others hear that we stand still. What the server said stays.
		void BeforeLoad(Clock::time_point a_now)
		{
			paused = true;
			for (auto& [id, station] : stations) {
				Say(id, station, a_now);
				station.held = station.yielded = false;
				station.playing.reset();
				station.round = {};
				station.lastPosition = 0;
			}
		}

		// The session is over, or no longer shares the radio: each station is the game's own again.
		template <class Engine>
		void End(Engine& a_engine)
		{
			for (auto& [id, station] : stations) {
				if (station.playing) {
					a_engine.Stop(id);
				}
				if (station.held) {
					a_engine.Release(id);
				}
			}
			stations.clear();
			reports.clear();
		}

		// What the server is to be told (kReportRadio), in order.
		[[nodiscard]] std::vector<RadioState> Take() { return std::exchange(reports, {}); }

		[[nodiscard]] bool Holds(std::uint32_t a_station) const
		{
			const auto at = stations.find(a_station);
			return at != stations.end() && at->second.held;
		}

		// Dev: a line for each station.
		[[nodiscard]] std::string Describe(Clock::time_point a_now) const
		{
			std::string out = std::format("stations={}", stations.size());
			for (const auto& [id, station] : stations) {
				const auto leaders = RadioRules::Now(ItemOf(station.word), a_now - station.arrived);
				const auto at = leaders ? leaders->positionMs : 0;
				// What is heard here: the leader's item as we play it, else our own scene's.
				const auto sounds = station.look.ours ? Ours(station) : station.held ? std::nullopt : std::optional{ ItemOf(station.look.own) };
				out += std::format("; station={:08X} leader={} role={} asked={} held={} listens={} item={} form={:08X} at={:.2f} playing={} sounds={:08X}@{:.2f}", id, station.word.playerId,
					station.Leads() ? "leads" : station.Follows() ? "follows" : "none", station.Asked(), station.held, station.look.listens, station.word.item,
					leaders ? leaders->form : 0, static_cast<float>(at) / 1000.0f, !station.playing ? "none" : station.playing->over ? "over" : station.playing->lost ? "lost" : station.playing->seen ? "yes" : "asked", sounds ? sounds->form : 0,
					sounds ? static_cast<float>(sounds->positionMs) / 1000.0f : 0.0f);
			}
			return out;
		}

	private:
		// An item of the leader's that we play.
		struct Playing
		{
			RadioState        what;
			Clock::time_point since{};
			int               starts = 1;    // of this item, without those that lasted
			bool              seen = false;  // it was heard
			bool              lost = false;  // it went before its end, with the radio that carried it: started again
			bool              over = false;  // it ended before the leader's, or this game can't play it: silent until the next
			bool              unheard = false;  // no radio played the station for a moment since it started
			Sound             last;          // as it was seen last ...
			Clock::time_point seenAt{};      // ... and when

			[[nodiscard]] bool Sounds() const { return !lost && !over; }

			// Whether it has come to the end of our recording by now. Not to be told without its length.
			[[nodiscard]] bool Ended(Clock::time_point a_now) const
			{
				return last.durationMs != 0 && std::chrono::milliseconds(last.positionMs) + (a_now - seenAt) + ENDS_WITHIN >= std::chrono::milliseconds(last.durationMs);
			}
		};

		struct Station
		{
			Look                             look;
			RadioState                       word;  // the server's last
			Clock::time_point                arrived{};
			Clock::time_point                askedAt{};
			std::optional<Clock::time_point> heardAt, listenedAt;
			bool                             held = false;
			bool                             yielded = false;  // held for the one who leads next, not named yet
			std::optional<Playing>           playing;
			std::optional<Clock::time_point> lineSince;  // the leader's next item waits since then for our line to end
			RadioRules::Seeks                seeks;
			RadioRules::Round                round;

			// What we said last.
			RadioState                       told;
			bool                             saidOn = false, saidPaused = false;
			bool                             offAgain = false;
			bool                             sayNow = false;
			std::uint32_t                    lastPosition = 0;  // of our own item, a look ago
			RadioState                       placed;            // the last of our own that had a place
			Clock::time_point                saidAt{};
			std::optional<Clock::time_point> silentSince;

			[[nodiscard]] bool Leads() const { return (word.flags & RadioState::kYouLead) != 0; }
			[[nodiscard]] bool Follows() const { return word.playerId != 0 && !Leads(); }
			[[nodiscard]] bool Asked() const { return Leads() && (word.flags & RadioState::kPleaseYield) != 0; }
			[[nodiscard]] bool Heard(Clock::time_point a_now) const { return heardAt && !RadioRules::Unheard(a_now - *heardAt); }
			[[nodiscard]] bool Listens(Clock::time_point a_now) const { return listenedAt && !RadioRules::Unheard(a_now - *listenedAt); }

			// Nobody leads it, nothing of it is heard or held here, and the server knows.
			[[nodiscard]] bool Forgotten() const { return word.playerId == 0 && !look.heard && !look.listens && !held && !playing && !saidOn && !offAgain && !heardAt; }
		};

		template <class Engine>
		static void StopOurs(Engine& a_engine, std::uint32_t a_id, Station& a_station)
		{
			if (a_station.playing) {
				a_engine.Stop(a_id);
				a_station.playing.reset();
			}
			a_station.lineSince.reset();
		}

		// What we play for the leader, kept up to date with what is heard of it. The engine gives each radio its own copy of a sound,
		// one that comes on while it plays too, and the sound is gone with the last of them. So one that is gone has ended only if it
		// was near its end: else our radio went off as a friend's came on, or the other way round, and it is lost.
		static void Watch(Station& a_station, Clock::time_point a_now)
		{
			auto& playing = a_station.playing;
			if (!playing || !playing->Sounds()) {
				return;
			}
			if (!a_station.look.heard) {
				playing->unheard = true;  // no radio to see it on: judged when there is one again
			} else if (a_station.look.ours) {
				playing->seen = true;
				playing->unheard = false;
				playing->last = *a_station.look.ours;
				playing->seenAt = a_now;
			} else if (playing->seen ? playing->Ended(a_now) : !playing->unheard && a_now - playing->since >= STARTS_WITHIN) {
				playing->over = true;
			} else if (playing->unheard || playing->seen) {
				playing->lost = true;
				if (playing->unheard || playing->seenAt - playing->since >= LASTED) {
					--playing->starts;  // the listeners' doing, not the game's
				}
				playing->over = playing->starts >= MOST_STARTS;
			}
		}

		// Our copy of the leader's item, as an item.
		static std::optional<RadioRules::Item> Ours(const Station& a_station)
		{
			if (!a_station.playing) {
				return std::nullopt;
			}
			auto item = ItemOf(a_station.playing->what);
			if (a_station.look.ours) {
				item.positionMs = a_station.look.ours->positionMs;
				item.durationMs = a_station.look.ours->durationMs;
			}
			return item;
		}

		template <class Engine>
		void Follow(Engine& a_engine, std::uint32_t a_id, Station& a_station, Clock::time_point a_now)
		{
			if (!a_station.held) {
				a_engine.Hold(a_id);
				a_station.held = true;
			}
			if (a_station.look.signal) {
				StopOurs(a_engine, a_id, a_station);  // joined again where the leader is once it is over
				return;
			}
			const auto leaders = RadioRules::Now(ItemOf(a_station.word), a_now - a_station.arrived);
			Watch(a_station, a_now);
			if (!a_station.look.heard) {
				return;  // nothing is started for nobody: it would never be seen
			}
			auto&      playing = a_station.playing;
			const auto ours = Ours(a_station);
			const bool same = leaders && playing && RadioRules::Same(*leaders, ItemOf(playing->what));
			const bool again = same && !playing->over && playing->lost;
			if (again && a_now - playing->since < TRY_AGAIN) {
				return;
			}
			if (same && !again) {
				a_station.lineSince.reset();
				if (playing->over || !a_station.look.ours) {
					return;
				}
				if (leaders->kind == RadioRules::Kind::kLine) {
					// A line begins at its start and is moved once it is heard, as far as our own recording goes.
					if (playing->what.positionMs != 0 && a_station.look.ours->durationMs != 0) {
						a_engine.Seek(a_id, RadioRules::StartMs(*leaders, a_station.look.ours->durationMs));
						playing->what.positionMs = 0;
					}
				} else if (a_now - playing->since >= SETTLES && RadioRules::Judge(leaders, ours, a_station.seeks.May(), {}) == RadioRules::Do::kSeek) {
					a_engine.Seek(a_id, RadioRules::StartMs(*leaders, a_station.look.ours->durationMs));
					a_station.seeks.Used();
				}
				return;
			}
			if (!leaders) {
				return;  // between two items; what we play of the last one goes on to its end
			}
			const bool speaking = playing && playing->Sounds() && playing->what.info != 0;
			if (speaking && !a_station.lineSince) {
				a_station.lineSince = a_now;
			}
			const auto waited = a_station.lineSince ? a_now - *a_station.lineSince : Clock::duration{};
			if (RadioRules::Judge(leaders, speaking ? ours : std::nullopt, true, waited) != RadioRules::Do::kPlay) {
				return;
			}
			const auto from = RadioRules::StartMs(*leaders, 0);
			if (from != 0 && leaders->kind == RadioRules::Kind::kLine && !options.seekLines) {
				return;
			}
			const int starts = again ? playing->starts + 1 : 1;
			StopOurs(a_engine, a_id, a_station);
			auto what = a_station.word;
			what.positionMs = from;
			playing = Playing{ .what = what, .since = a_now, .starts = starts };
			playing->over = !a_engine.Play(a_id, what);
			a_station.seeks.NewItem();
		}

		// Nobody else leads here, or nobody hears it: what we hold goes back to the game. The last leader's item plays to its end first.
		template <class Engine>
		static void LetGo(Engine& a_engine, std::uint32_t a_id, Station& a_station, Clock::time_point a_now)
		{
			Watch(a_station, a_now);
			if (!a_station.Heard(a_now)) {
				a_station.heardAt.reset();
				StopOurs(a_engine, a_id, a_station);
			} else if (a_station.yielded || (a_station.playing && a_station.playing->Sounds())) {
				return;
			}
			a_station.playing.reset();
			a_station.lineSince.reset();
			if (std::exchange(a_station.held, false)) {
				a_station.yielded = false;
				a_engine.Release(a_id);
			}
		}

		// What the server has to know of a station.
		void Say(std::uint32_t a_id, Station& a_station, Clock::time_point a_now)
		{
			const bool on = a_station.Listens(a_now);
			if (!on) {
				if (a_station.saidOn || (a_station.offAgain && a_now - a_station.saidAt >= SAY_AGAIN)) {
					a_station.offAgain = std::exchange(a_station.saidOn, false);  // once more later: a lost one would leave us a listener
					a_station.saidAt = a_now;
					a_station.told.Silent();  // the count goes on: another item never has an earlier one's
					reports.push_back({ .source = a_id });
				}
				return;
			}
			a_station.offAgain = false;
			// The first who listens leads from this very report on, so it says what plays here.
			const bool speaks = !a_station.yielded && (a_station.Leads() || a_station.word.playerId == 0);
			bool       now = std::exchange(a_station.sayNow, false) || !a_station.saidOn || paused != a_station.saidPaused || a_now - a_station.saidAt >= SAY_AGAIN;
			if (speaks && !paused) {
				now |= Hear(a_station, a_now);
			}
			if (!now) {
				return;
			}
			auto report = speaks ? a_station.told : RadioState{};
			report.playerId = 0;
			report.kind = RadioState::kStation;
			report.source = a_id;
			report.flags = static_cast<std::uint8_t>(RadioState::kOn | (paused ? RadioState::kPaused : 0));
			report.sequence = a_station.Leads() ? a_station.word.sequence : 0;
			reports.push_back(report);
			a_station.saidOn = true;
			a_station.saidPaused = paused;
			a_station.saidAt = a_now;
		}

		// What plays here now, for the others: the last leader's item until it is over, then our own scene's. Whether it is news.
		static bool Hear(Station& a_station, Clock::time_point a_now)
		{
			auto  own = a_station.look.own;
			auto& told = a_station.told;
			if (a_station.playing && a_station.playing->Sounds()) {
				own = a_station.playing->what;
				own.positionMs = a_station.look.ours ? a_station.look.ours->positionMs : own.positionMs;
				own.durationMs = a_station.look.ours ? a_station.look.ours->durationMs : own.durationMs;
			} else if (a_station.held) {
				own.Silent();
			}
			// A scene names its item a moment longer than the sound lasts, without a place: that is its end, not the same one begun anew.
			if (own.positionMs != 0 || own.durationMs != 0) {
				a_station.placed = own;
			} else if (Plays(own) && SameRecording(own, a_station.placed)) {
				own.Silent();
			}
			if (!Plays(own)) {
				if (!Plays(told)) {
					return false;
				}
				if (!a_station.silentSince) {
					a_station.silentSince = a_now;
				}
				if (a_now - *a_station.silentSince < SILENCE) {
					return false;
				}
				told.Silent();
				return true;
			}
			a_station.silentSince.reset();
			const bool again = own.positionMs + RadioRules::TOLERANCE_MS < a_station.lastPosition;  // the same one from its start
			const bool next = !SameRecording(own, told) || again;
			const bool length = own.durationMs != 0 && told.durationMs == 0;
			a_station.lastPosition = own.positionMs;
			const auto item = static_cast<std::uint8_t>(told.item + (next ? 1 : 0));
			const auto voiceType = own.voiceType;
			told.item = item;
			told.sound = own.sound;
			told.info = own.info;
			told.response = own.response;
			told.voiceType = voiceType;
			told.positionMs = own.durationMs != 0 ? (std::min)(own.positionMs, own.durationMs) : own.positionMs;
			told.durationMs = own.durationMs;
			return next || length;
		}

		Options                          options;
		std::map<std::uint32_t, Station> stations;
		std::vector<RadioState>          reports;
		bool                             paused = false;
	};
}
