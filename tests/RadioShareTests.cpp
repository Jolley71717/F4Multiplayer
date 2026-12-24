// The radio everyone hears together, played by several games at once without the game: each has the real RadioShare::Share over a
// stand-in for the engine (its own DJ, who announces a song, plays it and speaks of it after), and the real RadioBook between them.

#include "RadioBook.h"
#include "game/RadioShare.h"

#include "Test.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

using namespace std::chrono_literals;
using Protocol::RadioState;
using RadioShare::Look;

namespace
{
	using Clock = RadioRules::Clock;
	using std::chrono::milliseconds;

	constexpr std::uint32_t CITY = 0x0001F00D;
	constexpr std::uint32_t CLASSICAL = 0x0001F00E;
	constexpr std::uint32_t VOICE = 0x0002C001;
	constexpr std::uint32_t HOST = 1, ANN = 2, BEN = 3;

	// Song n of a station, the line that announces it and the line about it afterwards.
	constexpr std::uint32_t SongOf(std::uint32_t a_n) { return 0x00010000 + a_n; }
	constexpr std::uint32_t Before(std::uint32_t a_n) { return 0x00020000 + a_n; }
	constexpr std::uint32_t After(std::uint32_t a_n) { return 0x00030000 + a_n; }

	constexpr auto SONG_LASTS = 40s;
	constexpr auto LINE_LASTS = 5s;
	constexpr auto GAP = 300ms;  // between two items

	// A recording as a game plays it.
	struct Tape
	{
		std::uint32_t     form = 0;  // 0: silence
		Clock::time_point since{};   // when it would have begun
		milliseconds      lasts{};

		[[nodiscard]] bool         Over(Clock::time_point a_now) const { return a_now - since >= lasts; }
		[[nodiscard]] milliseconds At(Clock::time_point a_now) const { return std::chrono::duration_cast<milliseconds>(a_now - since); }
	};

	bool IsLine(std::uint32_t a_form) { return a_form >= Before(0); }

	struct Game
	{
		// The game's own DJ on a station: phase 0 announces song n, phase 1 plays it, phase 50 speaks of it.
		struct Dj
		{
			std::uint32_t     n = 0;
			int               part = 0;  // 0 to 2: what comes next
			Tape              plays;
			std::uint32_t     named = 0;  // what the scene still names in the gap after it, without a place
			bool              held = false;  // as told by the share, or by the hook
			Clock::time_point quietUntil{};
		};

		std::uint32_t             id = 0;
		RadioShare::Share         share;
		std::set<std::uint32_t>   on;       // stations our player listens to
		std::set<std::uint32_t>   standIn;  // a friend's radio beside us plays these
		std::set<std::uint32_t>   signal;
		std::map<std::uint32_t, Dj>   djs;
		std::map<std::uint32_t, Tape> ours;  // what Play started
		std::map<std::uint32_t, std::pair<bool, bool>> carriers;  // whether our player's radio and a friend's heard the station a moment ago
		std::map<std::uint32_t, Clock::time_point> begun;  // when: a song started partway in reads as at 0 for a moment
		std::set<std::uint32_t>   missing;   // recordings this game doesn't have
		double                    lineLength = 1.0;  // another language's lines are longer or shorter
		double                    songLength = 1.0;  // another recording of the song
		milliseconds              gap = GAP;
		bool                      throwsAway = false;  // no sound of ours lasts
		bool                      paused = false;
		int                       tries = 0, plays = 0, seeks = 0, holds = 0, releases = 0;
		Clock::time_point         now{};

		bool Heard(std::uint32_t a_station) const { return on.contains(a_station) || standIn.contains(a_station); }

		milliseconds Lasts(std::uint32_t a_form) const
		{
			return IsLine(a_form) ? milliseconds(static_cast<int>(milliseconds(LINE_LASTS).count() * lineLength)) : milliseconds(static_cast<int>(milliseconds(SONG_LASTS).count() * songLength));
		}

		// Whether a radio that heard the station a moment ago still does: a sound goes with the last one that carried it, and one that
		// comes on while another carries it gets a copy.
		bool Carried(std::uint32_t a_station)
		{
			const std::pair carried{ on.contains(a_station), standIn.contains(a_station) };
			const auto      before = std::exchange(carriers[a_station], carried);
			return (before.first && carried.first) || (before.second && carried.second);
		}

		// ---- the engine ----

		std::vector<Look> Looks()
		{
			std::vector<Look> looks;
			for (const auto station : { CITY, CLASSICAL }) {
				if (!Heard(station)) {
					continue;
				}
				Look       look{ .station = station, .listens = on.contains(station), .heard = true, .signal = signal.contains(station) };
				const auto& dj = djs[station];
				if (dj.plays.form != 0) {
					(IsLine(dj.plays.form) ? look.own.info : look.own.sound) = dj.plays.form;
					look.own.response = IsLine(dj.plays.form) ? 1 : 0;
					look.own.voiceType = IsLine(dj.plays.form) ? VOICE : 0;
					look.own.positionMs = static_cast<std::uint32_t>(dj.plays.At(now).count());
					look.own.durationMs = look.own.positionMs < 100 ? 0 : static_cast<std::uint32_t>(dj.plays.lasts.count());  // known a moment later
				}
				if (dj.plays.form == 0 && dj.named != 0 && !dj.held && now < dj.quietUntil) {
					(IsLine(dj.named) ? look.own.info : look.own.sound) = dj.named;
					look.own.response = IsLine(dj.named) ? 1 : 0;
					look.own.voiceType = IsLine(dj.named) ? VOICE : 0;
				}
				if (const auto at = ours.find(station); at != ours.end()) {
					look.ours = RadioShare::Sound{ now - begun[station] < 300ms ? 0 : static_cast<std::uint32_t>(at->second.At(now).count()), static_cast<std::uint32_t>(at->second.lasts.count()) };
				}
				looks.push_back(look);
			}
			return looks;
		}

		void Hold(std::uint32_t a_station)
		{
			++holds;
			djs[a_station].held = true;
			djs[a_station].plays = {};
		}

		void Release(std::uint32_t a_station)
		{
			++releases;
			auto& dj = djs[a_station];
			dj.held = false;
			if (dj.part != 0) {  // the rest of its round is skipped
				dj.part = 0;
				++dj.n;
				dj.quietUntil = now + 1s;
			}
		}

		bool Play(std::uint32_t a_station, const RadioState& a_what)
		{
			const auto form = a_what.sound != 0 ? a_what.sound : a_what.info;
			++tries;
			if (missing.contains(form)) {
				return false;
			}
			++plays;
			// A line starts at its beginning, whatever is asked for.
			begun[a_station] = now;
			ours[a_station] = { form, now - (IsLine(form) ? 0ms : milliseconds(a_what.positionMs)), Lasts(form) };
			return true;
		}

		void Seek(std::uint32_t a_station, std::uint32_t a_ms)
		{
			++seeks;
			ours.at(a_station).since = now - milliseconds(a_ms);
		}

		void Stop(std::uint32_t a_station) { ours.erase(a_station); }

		// The player loads a save made a_ago: the song goes on from where it was then.
		void Load(std::uint32_t a_station, Clock::duration a_ago)
		{
			share.BeforeLoad(now);
			djs[a_station].plays.since += a_ago;
		}

		// ---- time ----

		void Run(Clock::time_point a_now)
		{
			if (paused) {  // everything it plays stands still
				for (auto& [station, dj] : djs) {
					dj.plays.since += a_now - now;
				}
				for (auto& [station, tape] : ours) {
					tape.since += a_now - now;
				}
			}
			now = a_now;
			for (const auto station : { CITY, CLASSICAL }) {
				if (!Carried(station) || throwsAway) {
					ours.erase(station);
				}
			}
			std::erase_if(ours, [&](const auto& a_entry) { return a_entry.second.Over(now); });
			for (auto& [station, dj] : djs) {
				if (paused || dj.held) {
					continue;
				}
				if (!Heard(station)) {  // it rushes through its items without a sound
					dj.plays = {};
					dj.part = 0;
					++dj.n;
					continue;
				}
				if ((dj.plays.form != 0 && !dj.plays.Over(now)) || now < dj.quietUntil) {
					continue;
				}
				if (dj.plays.form != 0) {
					dj.named = dj.plays.form;
					dj.plays = {};
					dj.quietUntil = now + gap;
					continue;
				}
				constexpr std::uint32_t phases[]{ 0, 1, 50 };
				if (share.Starts(station, 0x00087768, phases[dj.part], now)) {
					dj.held = true;
					continue;
				}
				const auto n = dj.n % 1000 + id * 1000;  // no two games choose alike
				const auto form = dj.part == 0 ? Before(n) : dj.part == 1 ? SongOf(n) : After(n);
				dj.plays = { form, now, Lasts(form) };
				if (++dj.part == 3) {
					dj.part = 0;
					++dj.n;
				}
			}
		}

		// What the player hears on a station.
		Tape Hears(std::uint32_t a_station)
		{
			if (!Heard(a_station)) {
				return {};
			}
			if (const auto at = ours.find(a_station); at != ours.end()) {
				return at->second;
			}
			return djs[a_station].plays;
		}
	};

	struct Radio
	{
		RadioBook::Book                      book;
		std::map<std::uint32_t, std::unique_ptr<Game>> games;
		Clock::time_point                    now{ 1h };
		std::deque<std::pair<Clock::time_point, std::function<void()>>> wire;
		std::map<std::uint32_t, std::vector<std::uint32_t>> heard;  // what each player heard on the City station, in order
		std::uint32_t                        reports = 0;
		int                                  items = 0;  // that began on the first one's station, as Apart looked
		milliseconds                         delay = 50ms;  // of a message, either way

		Game& Join(std::uint32_t a_id, RadioShare::Options a_options = {})
		{
			auto& game = *(games[a_id] = std::make_unique<Game>());
			game.id = a_id;
			game.now = now;
			game.share = RadioShare::Share{ a_options };
			game.djs[CITY].n = a_id * 7;
			game.djs[CLASSICAL].n = 500 + a_id * 7;
			for (const auto station : book.All()) {
				Tell({ .station = station, .only = a_id });
			}
			return game;
		}

		void Leave(std::uint32_t a_id)
		{
			games.erase(a_id);
			std::vector<RadioBook::Word> words;
			book.Left(a_id, words);
			TellAll(words);
		}

		void Tell(const RadioBook::Word& a_word)
		{
			for (const auto& [id, game] : games) {
				if (id == a_word.except || (a_word.only != 0 && a_word.only != id)) {
					continue;
				}
				wire.emplace_back(now + delay, [this, id, word = book.For(a_word.station, id, now)] {
					if (const auto at = games.find(id); at != games.end()) {
						at->second->share.OnWord(word, now);
					}
				});
			}
		}

		void TellAll(const std::vector<RadioBook::Word>& a_words)
		{
			for (const auto& word : a_words) {
				Tell(word);
			}
		}

		void Step()
		{
			now += 100ms;
			while (!wire.empty() && wire.front().first <= now) {
				const auto deliver = std::move(wire.front().second);
				wire.pop_front();
				deliver();
			}
			for (const auto& [id, game] : games) {
				game->Run(now);
				game->share.Frame(*game, game->paused, now);
				for (const auto& report : game->share.Take()) {
					// Only what the server reads.
					const auto read = Protocol::DecodeRadioState(Protocol::Encode(report, Protocol::MessageType::kReportRadio));
					CHECK(read.has_value());
					++reports;
					wire.emplace_back(now + delay, [this, id, report] {
						std::vector<RadioBook::Word> words;
						if (games.contains(id)) {
							book.Report(id, id == HOST, report, now, words);
							TellAll(words);
						}
					});
				}
				auto&      list = heard[id];
				const auto form = game->Hears(CITY).form;
				if (form != 0 && (list.empty() || list.back() != form)) {
					list.push_back(form);
				}
			}
			std::vector<RadioBook::Word> words;
			book.Tick(now, words);
			TellAll(words);
		}

		void Run(Clock::duration a_for)
		{
			for (const auto until = now + a_for; now < until;) {
				Step();
			}
		}

		std::uint32_t Leader(std::uint32_t a_station = CITY) { return book.For(a_station, 0, now).playerId; }

		// Whether they kept in step for a_for: apart for the way over at most, at the start and the end of each item,
		// and once for as long as an item come upon may have played and still be begun at its start.
		bool InStep(std::uint32_t a_one, std::uint32_t a_other, Clock::duration a_for, std::uint32_t a_station = CITY)
		{
			items = 0;
			const auto apart = Apart(a_one, a_other, a_for, a_station);
			return apart <= items * 2 * (2 * delay + 100ms) + milliseconds(RadioRules::FROM_START_MS);
		}

		// How long, in a_for, the two heard different things, or the same song 2 s or more apart.
		milliseconds Apart(std::uint32_t a_one, std::uint32_t a_other, Clock::duration a_for, std::uint32_t a_station = CITY)
		{
			milliseconds  apart{};
			std::uint32_t last = games.at(a_one)->Hears(a_station).form;
			for (const auto until = now + a_for; now < until;) {
				Step();
				const auto one = games.at(a_one)->Hears(a_station);
				const auto other = games.at(a_other)->Hears(a_station);
				if (one.form != 0 && one.form != last) {
					last = one.form;
					++items;
				}
				if (one.form != other.form || (one.form != 0 && std::abs((one.At(now) - other.At(now)).count()) >= 2000)) {
					apart += 100ms;
				}
			}
			return apart;
		}
	};

	// Every song was announced by the line for it and spoken of after by the line for it, from the first announcement on.
	bool WordsFit(const std::vector<std::uint32_t>& a_heard)
	{
		std::uint32_t announced = 0;
		std::uint32_t played = 0;
		for (const auto form : a_heard) {
			if (form >= After(0)) {
				if (played != 0 && form - After(0) != played - SongOf(0)) {
					return false;
				}
			} else if (form >= Before(0)) {
				announced = form;
			} else {
				if (announced != 0 && form - SongOf(0) != announced - Before(0)) {
					return false;
				}
				played = form;
			}
		}
		return announced != 0 && played != 0;
	}
}

TEST("radio share: a player alone leads, and their own radio plays on as ever")
{
	Radio radio;
	auto& host = radio.Join(HOST);
	host.on = { CITY };
	radio.Run(5min);
	CHECK(radio.Leader() == HOST);
	CHECK(host.holds == 0);
	CHECK(host.plays == 0);
	CHECK(radio.heard[HOST].size() >= 15);
	CHECK(WordsFit(radio.heard[HOST]));
	CHECK(radio.reports <= 2 * radio.heard[HOST].size() + 32);  // an item's start and its length, and one each 10 s: not the gaps between them
}

TEST("radio share: two on one station hear the same DJ and the same songs for ten songs, each announced and spoken of")
{
	Radio radio;
	radio.Join(HOST).on = { CITY };
	auto& ann = radio.Join(ANN);
	radio.Run(1s);
	ann.on = { CITY };
	radio.Run(3s);
	radio.heard.clear();
	CHECK(radio.InStep(HOST, ANN, 520s));
	CHECK(radio.Leader() == HOST);
	CHECK(ann.holds == 1);
	CHECK(ann.releases == 0);
	CHECK(ann.seeks <= 1);
	CHECK(WordsFit(radio.heard[ANN]));
	const auto& hosts = radio.heard[HOST];
	const auto& anns = radio.heard[ANN];
	const auto  first = std::ranges::find(hosts, anns.front());
	REQUIRE(first != hosts.end());
	const auto common = (std::min)(anns.size(), static_cast<std::size_t>(hosts.end() - first));
	CHECK(common + 1 >= anns.size());
	CHECK(std::equal(first, first + static_cast<std::ptrdiff_t>(common), anns.begin()));
	CHECK(anns.size() >= 29);
}

TEST("radio share: a friend who tunes in late hears the song from where it is, and a DJ's line too")
{
	Radio radio;
	radio.Join(HOST).on = { CITY };
	auto& ann = radio.Join(ANN);
	radio.Run(20s);  // 15 s into the song
	ann.on = { CITY };
	radio.Run(500ms);
	CHECK(ann.Hears(CITY).form == radio.games[HOST]->Hears(CITY).form);
	CHECK(ann.Hears(CITY).At(radio.now) > 14s);
	CHECK(radio.Apart(HOST, ANN, 10s) == 0ms);
	ann.on.clear();
	radio.Run(17s);  // into the line after the song
	const auto line = radio.games[HOST]->Hears(CITY);
	REQUIRE(IsLine(line.form));
	REQUIRE(line.At(radio.now) > 1500ms);
	ann.on = { CITY };
	radio.Run(300ms);
	CHECK(ann.Hears(CITY).form == line.form);
	CHECK(std::abs((ann.Hears(CITY).At(radio.now) - line.At(radio.now)).count()) < 500);
}

TEST("radio share: where lines can't be moved, one come upon partway is silent and the next item plays")
{
	Radio radio;
	radio.Join(HOST).on = { CITY };
	auto& ann = radio.Join(ANN, { .seekLines = false });
	radio.Run(2s);
	ann.on = { CITY };
	radio.Run(1s);
	REQUIRE(IsLine(radio.games[HOST]->Hears(CITY).form));
	CHECK(ann.Hears(CITY).form == 0);
	radio.Run(4s);
	CHECK(!IsLine(ann.Hears(CITY).form));
	CHECK(radio.Apart(HOST, ANN, 30s) == 0ms);
	radio.Run(15s);
	CHECK(radio.InStep(HOST, ANN, 90s));
}

TEST("radio share: the leader leaves in a song: it plays to its end, then the next leader's DJ begins with an announcement")
{
	Radio radio;
	radio.Join(HOST).on = { CITY };
	auto& ann = radio.Join(ANN);
	auto& ben = radio.Join(BEN);
	radio.Run(1s);
	ann.on = { CITY };
	radio.Run(1s);
	ben.on = { CITY };
	radio.Run(20s);
	const auto song = ann.Hears(CITY).form;
	REQUIRE(song != 0);
	REQUIRE(!IsLine(song));
	radio.Leave(HOST);
	radio.Run(1s);
	CHECK(radio.Leader() == ANN);  // she has listened longest
	CHECK(ann.Hears(CITY).form == song);
	CHECK(ben.Hears(CITY).form == song);
	CHECK(ann.releases == 0);
	radio.heard.clear();
	CHECK(radio.InStep(ANN, BEN, 3min));
	CHECK(ann.releases == 1);
	CHECK(ben.releases == 0);
	const auto& heard = radio.heard[BEN];
	REQUIRE(heard.size() >= 4);
	CHECK(heard[0] == song);
	CHECK(heard[1] >= Before(0));
	CHECK(heard[1] < After(0));  // an announcement, not a word about a song nobody heard
	CHECK(WordsFit({ heard.begin() + 1, heard.end() }));
}

TEST("radio share: the leader switches the radio off, the other goes on; back on, they follow")
{
	Radio radio;
	auto& host = radio.Join(HOST);
	auto& ann = radio.Join(ANN);
	ann.on = host.on = { CITY };
	radio.Run(20s);
	const auto first = radio.Leader();
	auto&      leader = first == HOST ? host : ann;
	auto&      other = first == HOST ? ann : host;
	leader.on.clear();
	radio.Run(60s);
	CHECK(radio.Leader() == other.id);
	CHECK(other.Hears(CITY).form != 0);
	CHECK(leader.releases == 0);
}

TEST("radio share: a host who tunes in while a friend leads gets the lead when the station goes round, with nothing cut off")
{
	Radio radio;
	auto& host = radio.Join(HOST);
	auto& ann = radio.Join(ANN);
	ann.on = { CITY };
	radio.Run(20s);
	host.on = { CITY };
	radio.Run(2s);
	CHECK(radio.Leader() == ANN);
	radio.heard.clear();
	radio.Run(24s);  // the song's end and most of the line about it
	CHECK(radio.Leader() == ANN);
	radio.Run(3min);
	CHECK(radio.Leader() == HOST);
	CHECK(host.releases == 1);
	CHECK(ann.releases == 0);
	CHECK(WordsFit(radio.heard[HOST]));
	CHECK(WordsFit(radio.heard[ANN]));
	REQUIRE(radio.heard[ANN].size() >= 4);
	CHECK(radio.heard[ANN][1] - After(0) == radio.heard[ANN][0] - SongOf(0));  // her DJ's last word is about her song
	CHECK(radio.heard[ANN][2] >= Before(HOST * 1000));
	CHECK(radio.InStep(HOST, ANN, 60s));
}

TEST("radio share: a leader who yields to a host gone meanwhile goes on by itself")
{
	Radio radio;
	auto& host = radio.Join(HOST);
	auto& ann = radio.Join(ANN);
	ann.on = { CITY };
	radio.Run(20s);
	host.on = { CITY };
	radio.Run(5s);
	host.on.clear();
	radio.Run(3min);
	CHECK(radio.Leader() == ANN);
	CHECK(ann.Hears(CITY).form != 0);
	CHECK(!ann.share.Holds(CITY));
	CHECK(WordsFit(radio.heard[ANN]));

	// Gone while her yielding is on its way.
	host.on = { CITY };
	for (int step = 0; step < 1200 && !ann.share.Holds(CITY); ++step) {
		radio.Step();
	}
	REQUIRE(ann.share.Holds(CITY));
	REQUIRE(radio.Leader() == ANN);
	radio.Leave(HOST);
	radio.Run(5s);
	CHECK(radio.Leader() == ANN);
	CHECK(!ann.share.Holds(CITY));
	CHECK(ann.Hears(CITY).form != 0);
}

TEST("radio share: a leader told of its lead only as its next item plays says that item again under the lead's number")
{
	Radio radio;
	auto& host = radio.Join(HOST);
	auto& ann = radio.Join(ANN);
	radio.delay = 3s;
	host.on = { CITY };
	radio.Run(6500ms);  // the first line is over, and the word of the lead is just here
	REQUIRE(!IsLine(host.Hears(CITY).form));
	ann.on = { CITY };
	radio.Run(6500ms);
	CHECK(ann.Hears(CITY).form == host.Hears(CITY).form);
}

TEST("radio share: a lead that comes back in the middle of a later song counts no new item, and nobody hears it start over")
{
	RadioShare::Share        share;
	const auto               at = [](std::uint32_t a_form, std::uint32_t a_ms) { return RadioState{ .sound = a_form, .positionMs = a_ms, .durationMs = 200000 }; };
	RadioState               own;
	std::optional<RadioShare::Sound> ours;
	struct Engine
	{
		RadioState&                       own;
		std::optional<RadioShare::Sound>& ours;
		std::vector<Look>                 Looks() { return { Look{ .station = CITY, .listens = true, .heard = true, .own = own, .ours = ours } }; }
		void                              Hold(std::uint32_t) { own = {}; }
		void                              Release(std::uint32_t) {}
		bool                              Play(std::uint32_t, const RadioState& a_what)
		{
			ours = RadioShare::Sound{ a_what.positionMs, a_what.durationMs };
			return true;
		}
		void Seek(std::uint32_t, std::uint32_t) {}
		void Stop(std::uint32_t) { ours.reset(); }
	} engine{ own, ours };
	const auto word = [&](std::uint32_t a_leader, std::uint8_t a_flags, std::uint16_t a_sequence, std::uint8_t a_item, RadioState a_what) {
		a_what.playerId = a_leader;
		a_what.flags = static_cast<std::uint8_t>(RadioState::kOn | a_flags);
		a_what.sequence = static_cast<std::uint16_t>(a_sequence);
		a_what.item = a_item;
		a_what.source = CITY;
		return a_what;
	};
	Clock::time_point now{ 1h };
	own = at(SongOf(1), 100000);
	share.Frame(engine, false, now);
	share.OnWord(word(ANN, RadioState::kYouLead, 1, 1, own), now);
	share.Frame(engine, false, now += 100ms);  // it leads at 1:40 of a song
	share.OnWord(word(HOST, 0, 2, 7, at(SongOf(2), 50000)), now += 1s);
	share.Frame(engine, false, now += 100ms);
	REQUIRE(ours);
	(void)share.Take();
	ours->positionMs = 60000;
	share.OnWord(word(ANN, RadioState::kYouLead, 3, 7, at(SongOf(2), 60000)), now += 10s);  // and leads again at 1:00 of another
	share.Frame(engine, false, now += 100ms);
	const auto said = share.Take();
	REQUIRE(said.size() == 1u);
	CHECK(said[0].item == 7);
	CHECK(said[0].sound == SongOf(2));
	CHECK(said[0].positionMs == 60000u);
	CHECK(said[0].sequence == 3u);
}

TEST("radio share: a line shorter than three seconds ends when it ends, and the song after it isn't kept waiting")
{
	Radio radio;
	auto& host = radio.Join(HOST);
	auto& ann = radio.Join(ANN);
	host.lineLength = ann.lineLength = 0.3;
	host.on = { CITY };
	radio.Run(5s);
	ann.on = { CITY };
	radio.Run(1s);
	CHECK(radio.InStep(HOST, ANN, 3min));
}

TEST("radio share: three players on two stations: each station has its leader, and changing over joins the other one")
{
	Radio radio;
	auto& host = radio.Join(HOST);
	auto& ann = radio.Join(ANN);
	auto& ben = radio.Join(BEN);
	host.on = { CITY };
	ann.on = { CLASSICAL };
	radio.Run(2s);
	ben.on = { CLASSICAL };
	radio.Run(5s);
	CHECK(radio.Leader(CITY) == HOST);
	CHECK(radio.Leader(CLASSICAL) == ANN);
	CHECK(host.holds == 0);
	CHECK(ann.holds == 0);
	CHECK(radio.InStep(ANN, BEN, 2min, CLASSICAL));
	ben.on = { CITY };
	radio.Run(3s);
	CHECK(!ben.share.Holds(CLASSICAL));
	CHECK(radio.InStep(HOST, BEN, 2min, CITY));
	CHECK(radio.Leader(CLASSICAL) == ANN);
	// Two radios in one place: both are followed at once.
	ben.on = { CITY, CLASSICAL };
	radio.Run(3s);
	CHECK(radio.InStep(HOST, BEN, 1min, CITY));
	CHECK(radio.InStep(ANN, BEN, 1min, CLASSICAL));
}

TEST("radio share: the leader's pause menu: the song plays on for the other, who leads if it runs out, and the pauser joins again")
{
	Radio radio;
	auto& host = radio.Join(HOST);
	auto& ann = radio.Join(ANN);
	host.on = { CITY };
	radio.Run(1s);
	ann.on = { CITY };
	radio.Run(9s);
	host.paused = true;
	radio.Run(10s);
	CHECK(radio.Leader() == HOST);
	CHECK(ann.Hears(CITY).form != 0);
	host.paused = false;
	radio.Run(1s);
	CHECK(radio.Leader() == HOST);
	CHECK(radio.InStep(HOST, ANN, 60s));
	host.paused = true;
	radio.Run(80s);
	CHECK(radio.Leader() == ANN);
	host.paused = false;
	radio.Run(5s);
	CHECK(host.share.Holds(CITY) == (radio.Leader() == ANN));
	radio.Run(2min);
	CHECK(radio.Leader() == HOST);  // as the host, at the station's next round
	CHECK(radio.InStep(HOST, ANN, 60s));
}

TEST("radio share: a follower's pause menu costs one move of the song at most")
{
	Radio radio;
	auto& host = radio.Join(HOST);
	auto& ann = radio.Join(ANN);
	host.on = { CITY };
	radio.Run(1s);
	ann.on = { CITY };
	radio.Run(9s);
	const auto seeks = ann.seeks;
	ann.paused = true;
	radio.Run(10s);
	ann.paused = false;
	radio.Run(300ms);
	CHECK(ann.seeks == seeks + 1);
	CHECK(radio.Apart(HOST, ANN, 5s) == 0ms);
	CHECK(ann.seeks == seeks + 1);
	ann.paused = true;  // and again in the same song
	radio.Run(5s);
	ann.paused = false;
	radio.Run(300ms);
	CHECK(ann.seeks == seeks + 2);
	CHECK(radio.Apart(HOST, ANN, 5s) == 0ms);
}

TEST("radio share: a recording this game lacks is silent, not another in its place, and the next one plays")
{
	Radio radio;
	auto& host = radio.Join(HOST);
	auto& ann = radio.Join(ANN);
	host.on = { CITY };
	radio.Run(1s);
	const auto n = host.Hears(CITY).form - Before(0);
	ann.missing = { SongOf(n) };
	ann.on = { CITY };
	radio.Run(20s);
	CHECK(host.Hears(CITY).form == SongOf(n));
	CHECK(ann.Hears(CITY).form == 0);
	CHECK(ann.plays == 1);  // the line before it
	CHECK(ann.tries == 2);  // the song isn't tried again and again
	radio.Run(27s);
	CHECK(ann.Hears(CITY).form == After(n));
}

TEST("radio share: a game in another language finishes its longer lines, for three seconds, and its shorter ones aren't said twice")
{
	for (const double length : { 1.4, 0.6 }) {
		Radio radio;
		auto& host = radio.Join(HOST);
		auto& ann = radio.Join(ANN);
		ann.lineLength = length;
		host.on = { CITY };
		radio.Run(200ms);
		ann.on = { CITY };
		radio.Run(4min);
		CHECK(WordsFit(radio.heard[ANN]));
		CHECK(ann.plays <= static_cast<int>(radio.heard[HOST].size()));
		radio.Run(20s);
		CHECK(radio.Leader() == HOST);
		if (const auto song = host.Hears(CITY).form; song != 0 && !IsLine(song) && host.Hears(CITY).At(radio.now) > 4s) {
			CHECK(std::abs((ann.Hears(CITY).At(radio.now) - host.Hears(CITY).At(radio.now)).count()) < 2000);
		}
	}
}

TEST("radio share: a friend's radio beside us plays the station in step, and never makes us its listener or its leader")
{
	Radio radio;
	auto& host = radio.Join(HOST);
	auto& ann = radio.Join(ANN);
	ann.on = { CITY };
	radio.Run(1s);
	host.standIn = { CITY };
	radio.Run(3s);
	CHECK(radio.InStep(HOST, ANN, 2min));
	CHECK(radio.Leader() == ANN);  // no wish of the host's either
	ann.on.clear();
	radio.Run(3s);
	CHECK(radio.Leader() == 0);
	CHECK(!host.share.Holds(CITY) || !host.ours.empty());
}

TEST("radio share: our radio off and on again in one song, a friend's playing it meanwhile: each of the two hears the song from where it is")
{
	Radio radio;
	auto& host = radio.Join(HOST);
	auto& ann = radio.Join(ANN);
	host.on = { CITY };
	radio.Run(1s);
	ann.on = { CITY };
	radio.Run(9s);
	REQUIRE(!IsLine(ann.Hears(CITY).form));
	ann.on.clear();
	ann.standIn = { CITY };  // the host's Pip-Boy beside her takes over at once: the station is heard throughout
	radio.Run(500ms);
	CHECK(radio.Apart(HOST, ANN, 5s) == 0ms);
	ann.standIn.clear();
	ann.on = { CITY };  // and hers again
	radio.Run(500ms);
	CHECK(radio.Apart(HOST, ANN, 5s) == 0ms);
	// With a moment in between, shorter than the two seconds that let the station go.
	ann.on.clear();
	radio.Run(1s);
	ann.on = { CITY };
	radio.Run(500ms);
	CHECK(radio.Apart(HOST, ANN, 5s) == 0ms);
	CHECK(ann.releases == 0);
	CHECK(ann.plays == 5);  // the line, the song, and the song once for each change
}

TEST("radio share: a leader who loads a save is back in the song, and the other moves there each time, once")
{
	Radio radio;
	auto& host = radio.Join(HOST);
	auto& ann = radio.Join(ANN);
	host.on = { CITY };
	radio.Run(8s);
	ann.on = { CITY };
	radio.Run(5s);
	const auto song = ann.Hears(CITY).form;
	REQUIRE(!IsLine(song));
	CHECK(ann.seeks == 0);  // it was begun where the leader is
	for (int load = 1; load <= 2; ++load) {
		radio.Run(10s);
		host.Load(CITY, 8s);
		radio.Run(1s);
		CHECK(ann.Hears(CITY).form == song);
		CHECK(radio.Apart(HOST, ANN, 3s) == 0ms);
		CHECK(ann.seeks == load);
	}
	CHECK(ann.plays == 1);
}

TEST("radio share: a song that ended here is heard again when the leader is back in it")
{
	Radio radio;
	auto& host = radio.Join(HOST);
	auto& ann = radio.Join(ANN);
	ann.songLength = 0.6;
	host.on = { CITY };
	radio.Run(8s);
	ann.on = { CITY };
	radio.Run(25s);
	REQUIRE(!IsLine(host.Hears(CITY).form));
	REQUIRE(ann.Hears(CITY).form == 0);
	host.Load(CITY, 20s);
	radio.Run(1s);
	CHECK(ann.Hears(CITY).form == host.Hears(CITY).form);
}

TEST("radio share: the leader's word every few seconds, a little off each time, moves nothing")
{
	RadioShare::Share share;
	Clock::time_point now{ 1h };
	const auto        start = now;
	struct Engine
	{
		Clock::time_point& now;
		Clock::time_point  since{};
		bool               plays = false;
		int                seeks = 0;
		std::vector<Look>  Looks()
		{
			Look look{ .station = CITY, .listens = true, .heard = true };
			if (plays) {
				look.ours = RadioShare::Sound{ static_cast<std::uint32_t>(std::chrono::duration_cast<milliseconds>(now - since).count()), 200000 };
			}
			return { look };
		}
		void Hold(std::uint32_t) {}
		void Release(std::uint32_t) {}
		bool Play(std::uint32_t, const RadioState& a_what)
		{
			since = now - milliseconds(a_what.positionMs);
			return plays = true;
		}
		void Seek(std::uint32_t, std::uint32_t) { ++seeks; }  // and nothing comes of it: another would show at once
		void Stop(std::uint32_t) { plays = false; }
	} engine{ now };
	for (int step = 0; step < 600; ++step, now += 100ms) {
		if (step % 30 == 0) {
			const auto off = step % 60 == 0 ? 200ms : -200ms;
			const auto at = std::chrono::duration_cast<milliseconds>(now - start) + 20s + off;
			share.OnWord({ .playerId = HOST, .flags = RadioState::kOn, .sequence = 1, .item = 1, .source = CITY, .sound = SongOf(1), .positionMs = static_cast<std::uint32_t>(at.count()), .durationMs = 200000 }, now);
		}
		if (step == 100) {
			engine.since += 5s;  // it falls behind once: the one move it has
		}
		share.Frame(engine, false, now);
	}
	CHECK(engine.plays);
	CHECK(engine.seeks == 1);
}

TEST("radio share: however often the listeners change in one song it is heard, and an item that begins while nobody listens waits for them")
{
	Radio radio;
	auto& host = radio.Join(HOST);
	auto& ann = radio.Join(ANN);
	host.on = { CITY };
	radio.Run(8s);
	ann.on = { CITY };
	radio.Run(2s);
	for (int change = 0; change < 6; ++change) {
		std::swap(ann.on, ann.standIn);
		radio.Run(4s);
		CHECK(ann.Hears(CITY).form == host.Hears(CITY).form);
	}
	const auto song = host.Hears(CITY).form;
	REQUIRE(!IsLine(song));
	for (int step = 0; step < 400 && host.Hears(CITY).At(radio.now) < SONG_LASTS - 700ms; ++step) {
		radio.Step();
	}
	const auto tries = ann.tries;
	const auto on = std::exchange(ann.on, {});
	const auto standIn = std::exchange(ann.standIn, {});
	radio.Run(1500ms);
	REQUIRE(host.Hears(CITY).form != song);
	CHECK(ann.tries == tries);
	ann.on = on;
	ann.standIn = standIn;
	radio.Run(300ms);
	CHECK(ann.tries == tries + 1);
	CHECK(ann.Hears(CITY).form == host.Hears(CITY).form);
}

TEST("radio share: a friend's radio going away while ours is on cuts nothing off and starts nothing again")
{
	Radio radio;
	auto& host = radio.Join(HOST);
	auto& ann = radio.Join(ANN);
	host.on = { CITY };
	radio.Run(8s);
	ann.standIn = { CITY };
	radio.Run(1s);
	ann.on = { CITY };
	radio.Run(1s);
	const auto plays = ann.plays;
	ann.standIn.clear();
	CHECK(radio.Apart(HOST, ANN, 10s) == 0ms);
	CHECK(ann.plays == plays);
}

TEST("radio share: a recording shorter here than the leader's ends once and is silent until the next item")
{
	Radio radio;
	auto& host = radio.Join(HOST);
	auto& ann = radio.Join(ANN);
	ann.songLength = 0.6;
	host.on = { CITY };
	radio.Run(1s);
	ann.on = { CITY };
	radio.Run(9s);
	const auto song = ann.Hears(CITY).form;
	REQUIRE(!IsLine(song));
	const auto tries = ann.tries;
	radio.Run(25s);
	CHECK(host.Hears(CITY).form == song);
	CHECK(ann.Hears(CITY).form == 0);
	CHECK(ann.tries == tries);
	radio.Run(13s);
	CHECK(ann.tries == tries + 1);
	CHECK(ann.Hears(CITY).form == host.Hears(CITY).form);
}

TEST("radio share: a sound the game keeps throwing away is started three times in an item, a second apart, and not again until the next")
{
	Radio radio;
	auto& host = radio.Join(HOST);
	auto& ann = radio.Join(ANN);
	host.on = { CITY };
	radio.Run(8s);
	REQUIRE(!IsLine(host.Hears(CITY).form));
	ann.on = { CITY };
	std::vector<Clock::time_point> starts;
	const auto                     run = [&](Clock::duration a_for) {
		for (const auto until = radio.now + a_for; radio.now < until;) {
			const auto tries = ann.tries;
			radio.Step();
			if (ann.tries != tries) {
				starts.push_back(radio.now);
			}
		}
	};
	// Each is seen for a moment, then gone.
	for (int step = 0; step < 200; ++step) {
		ann.throwsAway = !starts.empty() && radio.now - starts.back() >= 200ms;
		run(100ms);
	}
	REQUIRE(starts.size() == 3u);
	CHECK(starts[1] - starts[0] >= 1s);
	CHECK(starts[2] - starts[1] >= 1s);
	ann.throwsAway = false;
	run(5s);
	CHECK(starts.size() == 3u);
	run(20s);
	CHECK(starts.size() >= 4u);
	CHECK(ann.Hears(CITY).form == host.Hears(CITY).form);
}

TEST("radio share: an item the leader's scene still names after its end isn't begun anew for the others")
{
	for (const auto gap : { 300ms, 2500ms }) {
		Radio radio;
		auto& host = radio.Join(HOST);
		auto& ann = radio.Join(ANN);
		host.gap = ann.gap = gap;
		host.on = { CITY };
		radio.Run(1s);
		ann.on = { CITY };
		radio.Run(4min);
		const auto items = radio.heard[HOST].size();
		CHECK(items >= 12);
		CHECK(ann.plays <= static_cast<int>(items));
		CHECK(ann.plays + 1 >= static_cast<int>(items));
	}
}

TEST("radio share: a job's signal on the station is let speak, and the leader's item is joined again after it")
{
	Radio radio;
	auto& host = radio.Join(HOST);
	auto& ann = radio.Join(ANN);
	host.on = { CITY };
	radio.Run(1s);
	ann.on = { CITY };
	radio.Run(9s);
	REQUIRE(!ann.ours.empty());
	ann.signal = { CITY };
	radio.Run(5s);
	CHECK(ann.ours.empty());
	ann.signal.clear();
	radio.Run(500ms);
	CHECK(radio.Apart(HOST, ANN, 10s) == 0ms);
}

TEST("radio share: a flicker of the signal ends nothing, two seconds without it let the station go, and a load forgets every hold")
{
	Radio radio;
	auto& host = radio.Join(HOST);
	auto& ann = radio.Join(ANN);
	host.on = { CITY };
	radio.Run(1s);
	ann.on = { CITY };
	radio.Run(9s);
	ann.on.clear();
	radio.Run(1s);
	CHECK(ann.share.Holds(CITY));
	ann.on = { CITY };
	radio.Run(1s);
	CHECK(ann.releases == 0);
	ann.on.clear();
	radio.Run(3s);
	CHECK(!ann.share.Holds(CITY));
	CHECK(ann.releases == 1);
	ann.on = { CITY };
	radio.Run(1s);
	CHECK(ann.share.Holds(CITY));

	ann.share.BeforeLoad(radio.now);
	ann.ours.clear();
	ann.djs[CITY].held = false;
	CHECK(!ann.share.Holds(CITY));
	radio.Run(1s);
	CHECK(ann.share.Holds(CITY));
	CHECK(radio.Apart(HOST, ANN, 5s) == 0ms);

	ann.share.End(ann);
	CHECK(ann.ours.empty());
	CHECK(!ann.djs[CITY].held);
}
