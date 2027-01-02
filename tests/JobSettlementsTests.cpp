// Who is given a settlement that a friend's Minutemen job won (src/game/JobSettlementRules.h), by the rules alone and with
// several players' games as a small model.

#include "Test.h"

#include "game/JobSettlementRules.h"
#include "game/RadiantRules.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <map>
#include <set>
#include <vector>

using namespace std::chrono_literals;
using JobSettlements::Book;
using JobSettlements::Do;
using JobSettlements::HandOver;
using JobSettlements::Run;
using JobSettlements::Seen;

namespace
{
	using Benches = std::vector<std::uint32_t>;
	using Fills = std::vector<Protocol::RadiantFill>;

	constexpr std::uint32_t RAIDERS = 0x098136;  // MinRecruit01
	constexpr std::uint32_t HOSTILE = 0x15F03F;  // MinRecruit05
	constexpr std::uint32_t TENPINES = 0x02A192;
	constexpr std::uint32_t OUTPOST = 0x0654BD;
	constexpr std::uint32_t THIRD = 0x0654B8;
	constexpr Run           RUN{ 1, 7 };

	// A list that is looked at as the game's frames do, twenty times a second.
	struct Frames
	{
		HandOver                            list;
		JobSettlements::Clock::time_point   now{ 1h };
		int                                 calls = 0;
		std::vector<Do>                     ends;

		void Run(std::chrono::milliseconds a_for, Seen a_seen, bool a_stopped = false)
		{
			for (auto at = 0ms; at < a_for; at += 50ms) {
				now += 50ms;
				list.Tick(now, a_stopped);
				const auto due = list.Due();
				for (const auto bench : due) {
					const auto what = list.Look(bench, a_seen);
					calls += what == Do::kCall ? 1 : 0;
					if (what != Do::kCall && what != Do::kWait) {
						ends.push_back(what);
					}
				}
			}
		}
	};

	// One player's game.
	struct Game
	{
		Book                         book;
		HandOver                     list;
		std::set<std::uint32_t>      owns;
		std::map<std::uint32_t, int> asked;        // the calls made, by workbench
		std::map<std::uint32_t, int> handed;       // how often each was put on the list
		bool                         here = true;  // connected
		bool                         holds = false;  // the run is shared here: its quest runs
		bool                         won = false;    // that quest has its 400
		bool                         loading = false;
		int                          caps = 0;
	};

	// A session with one friend's job (RUN, of player 1), whose messages go to everybody else as the server relays them.
	struct Session
	{
		std::map<std::uint32_t, Game>     games;
		Fills                             fills{ { 9, 0, TENPINES } };
		JobSettlements::Clock::time_point now{ 1h };

		explicit Session(std::uint32_t a_players)
		{
			for (std::uint32_t id = 1; id <= a_players; ++id) {
				games[id];
			}
		}

		// The run's start, told by its owner, or once they have left by everybody who holds it. a_takes: who can start it.
		void Start(const std::set<std::uint32_t>& a_takes)
		{
			games[RUN.origin].holds = true;
			for (auto& [id, game] : games) {
				game.holds = game.holds || (game.here && a_takes.contains(id));
			}
			Tell();
		}

		void Tell()
		{
			const bool owned = games[RUN.origin].here;
			for (const auto& [from, teller] : games) {
				if (!teller.here || !teller.holds || (owned && from != RUN.origin)) {
					continue;
				}
				for (auto& [id, game] : games) {
					if (game.here && id != from) {
						game.book.Heard(RAIDERS, RUN, JobSettlements::SettlementsOf(RAIDERS, fills), teller.won);
					}
				}
			}
		}

		void Leave(std::uint32_t a_id)
		{
			games[a_id].here = false;
			Tell();
		}

		// A save from before the job was won.
		void LoadOlder(std::uint32_t a_id)
		{
			auto& game = games[a_id];
			game.owns.clear();
			game.list.Loaded();
			const auto given = game.book.Given();
			for (const auto bench : given) {
				game.list.Add(bench);
			}
		}

		void Stage400(std::uint32_t a_from)
		{
			for (auto& [id, game] : games) {
				if (!game.here || id == a_from) {
					continue;
				}
				const auto benches = game.book.Won(RAIDERS, RUN, game.holds);
				for (const auto bench : benches) {
					game.list.Add(bench);
					++game.handed[bench];
				}
			}
		}

		// The job is won in the game of each who holds the run, one after the other, and each tells it.
		void Win()
		{
			for (auto& [id, game] : games) {
				if (game.here && game.holds && !game.won) {
					game.won = true;
					game.owns.insert(TENPINES);
					game.caps += 100;
					Stage400(id);
				}
			}
		}

		// Somebody joined: the owner tells the run again, and everybody who holds it its stages.
		void Join(std::uint32_t a_id)
		{
			games[a_id].here = true;
			Tell();
			for (const auto& [id, game] : games) {
				if (game.here && game.holds && game.won) {
					Stage400(id);
				}
			}
		}

		void Play(std::chrono::seconds a_for)
		{
			for (auto at = 0ms; at < a_for; at += 50ms) {
				now += 50ms;
				for (auto& [id, game] : games) {
					game.list.Tick(now, game.loading);
					const auto due = game.list.Due();
					for (const auto bench : due) {
						if (game.list.Look(bench, game.owns.contains(bench) ? Seen::kOurs : Seen::kNotOurs) == Do::kCall) {
							++game.asked[bench];
							game.owns.insert(bench);
						}
					}
				}
			}
		}

		[[nodiscard]] std::set<std::uint32_t> Owners() const
		{
			std::set<std::uint32_t> out;
			for (const auto& [id, game] : games) {
				if (game.owns.contains(TENPINES)) {
					out.insert(id);
				}
			}
			return out;
		}
	};
}

TEST("job settlements: a run wins the settlements its job is about, never the one its player walked into")
{
	using JobSettlements::SettlementsOf;
	CHECK((SettlementsOf(RAIDERS, Fills{ { 9, 0, TENPINES }, { 20, 0, OUTPOST } }) == Benches{ TENPINES }));
	CHECK((SettlementsOf(0x099848, Fills{ { 1, 0, TENPINES }, { 53, 0, OUTPOST }, { 9, 0, THIRD } }) == Benches{ TENPINES }));
	CHECK((SettlementsOf(HOSTILE, Fills{ { 9, 0, TENPINES }, { 19, 0, THIRD }, { 20, 0, OUTPOST } }) == Benches{ TENPINES, OUTPOST }));
	CHECK((SettlementsOf(0x164167, Fills{ { 9, 0, TENPINES }, { 20, 0, OUTPOST } }) == Benches{ OUTPOST }));
	CHECK(SettlementsOf(0x157577, Fills{ { 9, 0, TENPINES }, { 20, 0, OUTPOST } }).empty());  // MinRecruit08
	CHECK(!JobSettlements::IsJob(0x157577));

	// An alias that is empty, a location, or a reference of that game alone.
	CHECK(SettlementsOf(RAIDERS, Fills{ { 9, 0, 0 } }).empty());
	CHECK(SettlementsOf(RAIDERS, Fills{ { 9, 1, TENPINES } }).empty());
	CHECK(SettlementsOf(RAIDERS, Fills{ { 9, 0, Protocol::RADIANT_UNSHARED_REF } }).empty());

	// Every one is a job the session shares.
	for (const auto& won : JobSettlements::WINS) {
		const auto row = std::ranges::find_if(RadiantRules::RADIANTS, [&](const auto& a_entry) { return a_entry.file == 0 && a_entry.quest == won.quest; });
		REQUIRE(row != std::ranges::end(RadiantRules::RADIANTS));
		CHECK(row->share == RadiantRules::Share::kShared);
	}
}

TEST("job settlements: a run gives what it wins once, by its newest fills, and only that run")
{
	Book book;
	CHECK(book.Won(RAIDERS, RUN, false).empty());  // never heard of
	book.Heard(RAIDERS, RUN, { OUTPOST }, false);
	book.Heard(RAIDERS, RUN, { TENPINES }, false);
	book.Heard(RAIDERS, { 1, 8 }, { OUTPOST }, false);  // the same friend's next run
	book.Heard(RAIDERS, { 2, 7 }, { THIRD }, false);    // another friend's of the same number
	CHECK((book.Won(RAIDERS, RUN, false) == Benches{ TENPINES }));
	CHECK(book.Won(RAIDERS, RUN, false).empty());
	book.Heard(RAIDERS, RUN, { TENPINES }, true);
	CHECK(book.Won(RAIDERS, RUN, false).empty());
	CHECK((book.Won(RAIDERS, { 1, 8 }, false) == Benches{ OUTPOST }));

	CHECK(book.Won(RAIDERS, { 2, 7 }, true).empty());   // shared here: the quest gives it
	CHECK(book.Won(RAIDERS, { 2, 7 }, false).empty());  // told again once that quest is over here

	book.Heard(HOSTILE, RUN, { TENPINES, OUTPOST }, false);
	CHECK((book.Given() == Benches{ TENPINES, OUTPOST, THIRD }));  // what was won, each once
	book.Over(HOSTILE, RUN);
	CHECK(book.Won(HOSTILE, RUN, false).empty());
	book.Over(RAIDERS, RUN);  // won, and over soon after: a save from before it is given it still
	CHECK((book.Given() == Benches{ TENPINES, OUTPOST, THIRD }));
	book.Clear();
	CHECK(book.Size() == 0);
}

TEST("job settlements: a run won before we heard of it gives nothing, until its owner is back before the win")
{
	Book book;
	book.Heard(RAIDERS, RUN, { TENPINES }, true);
	CHECK(book.Won(RAIDERS, RUN, false).empty());
	book.Heard(RAIDERS, RUN, { TENPINES }, true);
	CHECK(book.Won(RAIDERS, RUN, false).empty());
	book.Heard(RAIDERS, RUN, { TENPINES }, false);
	CHECK((book.Won(RAIDERS, RUN, false) == Benches{ TENPINES }));

	// Told again with the stage before the stage itself comes.
	book.Heard(HOSTILE, RUN, { TENPINES }, false);
	book.Heard(HOSTILE, RUN, { TENPINES }, true);
	CHECK((book.Won(HOSTILE, RUN, false) == Benches{ TENPINES }));
}

TEST("job settlements: the book keeps the 64 runs heard of last")
{
	Book book;
	for (std::uint32_t serial = 0; serial <= Book::MOST; ++serial) {
		book.Heard(RAIDERS, { 1, serial }, { TENPINES }, false);
	}
	CHECK(book.Size() == Book::MOST);
	CHECK(book.Won(RAIDERS, { 1, 0 }, false).empty());
	CHECK(!book.Won(RAIDERS, { 1, 1 }, false).empty());
	CHECK(!book.Won(RAIDERS, { 1, 64 }, false).empty());
}

TEST("job settlements: handing one over is asked again only after ten seconds, and given up after three calls")
{
	Frames frames;
	frames.list.Add(TENPINES);
	frames.Run(1s, Seen::kNotOurs);
	CHECK(frames.calls == 1);
	frames.Run(8s, Seen::kNotOurs);
	CHECK(frames.calls == 1);
	frames.Run(3s, Seen::kNotOurs);
	CHECK(frames.calls == 2);
	frames.Run(60s, Seen::kNotOurs);
	CHECK(frames.calls == 3);
	CHECK((frames.ends == std::vector{ Do::kGaveUp }));
	CHECK(frames.list.Size() == 0);

	Frames ours;
	ours.list.Add(TENPINES);
	ours.Run(2s, Seen::kOurs);
	CHECK(ours.calls == 0);
	CHECK((ours.ends == std::vector{ Do::kDone }));
}

TEST("job settlements: no time passes and nothing is asked while the game is stopped")
{
	Frames frames;
	frames.list.Add(TENPINES);
	frames.Run(60s, Seen::kNotOurs, true);
	CHECK(frames.calls == 0);
	frames.Run(1s, Seen::kNotOurs);
	CHECK(frames.calls == 1);
	frames.Run(10min, Seen::kNotOurs, true);
	frames.Run(5s, Seen::kNotOurs);
	CHECK(frames.calls == 1);
	frames.now += 1h;  // one long hitch is no hour of scripts
	frames.Run(2s, Seen::kNotOurs);
	CHECK(frames.calls == 1);
	frames.Run(5s, Seen::kNotOurs);
	CHECK(frames.calls == 2);
}

TEST("job settlements: a workbench that can't be read is no try, and dropped after five minutes")
{
	Frames frames;
	frames.list.Add(TENPINES);
	frames.Run(290s, Seen::kUnread);
	CHECK(frames.calls == 0);
	CHECK(frames.list.Size() == 1);
	frames.Run(1s, Seen::kNotOurs);
	CHECK(frames.calls == 1);
	frames.Run(290s, Seen::kUnread);  // the five minutes begin again
	CHECK(frames.list.Size() == 1);
	frames.Run(15s, Seen::kUnread);
	CHECK((frames.ends == std::vector{ Do::kDropped }));
}

TEST("job settlements: what is still to hand over is asked afresh after a load")
{
	Frames frames;
	frames.list.Add(TENPINES);
	frames.Run(25s, Seen::kNotOurs);
	CHECK(frames.calls == 3);
	frames.list.Loaded();
	frames.Run(1s, Seen::kNotOurs);
	CHECK(frames.calls == 4);
	CHECK(frames.list.Calls(TENPINES) == 1);
	frames.Run(2s, Seen::kOurs);
	CHECK(frames.list.Size() == 0);
}

TEST("job settlements, three players: who holds the run wins it by the quest, who was turned down is handed it")
{
	Session session(3);
	session.Start({ 2 });  // player 3 couldn't take it
	session.Win();
	session.Play(30s);
	CHECK((session.Owners() == std::set<std::uint32_t>{ 1, 2, 3 }));
	CHECK(session.games[1].handed.empty());
	CHECK(session.games[2].handed.empty());
	CHECK(session.games[3].handed[TENPINES] == 1);  // though two games told it
	CHECK(session.games[3].asked[TENPINES] == 1);
	CHECK(session.games[3].caps == 0);
	session.Join(3);  // everything told again
	session.Play(30s);
	CHECK(session.games[3].handed[TENPINES] == 1);
}

TEST("job settlements, three players: one who is loading is handed it after, one who comes after the win isn't")
{
	Session session(3);
	session.games[3].here = false;
	session.Start({});
	session.games[2].loading = true;
	session.Win();
	session.Play(60s);
	CHECK((session.Owners() == std::set<std::uint32_t>{ 1 }));
	session.games[2].loading = false;
	session.games[2].list.Loaded();
	session.Join(3);
	session.Play(30s);
	CHECK((session.Owners() == std::set<std::uint32_t>{ 1, 2 }));
	CHECK(session.games[2].asked[TENPINES] == 1);
}

TEST("job settlements, five players after the run's owner left: everybody owns it in the end, and nobody is paid twice")
{
	Session session(6);
	session.games[5].here = false;
	session.Start({ 2 });  // players 3 and 4 have a job of their own offered, player 6 couldn't take it
	session.Leave(1);
	session.Join(5);
	session.Win();  // player 2 alone holds the run now
	session.Play(30s);
	CHECK((session.Owners() == std::set<std::uint32_t>{ 2, 3, 4, 5, 6 }));
	session.Leave(6);
	session.Join(6);  // everything told again
	session.Play(30s);
	CHECK(session.games[2].caps == 100);
	for (const std::uint32_t id : { 3, 4, 5, 6 }) {
		CHECK(session.games[id].caps == 0);
		CHECK(session.games[id].handed[TENPINES] == 1);
		CHECK(session.games[id].asked[TENPINES] == 1);
	}
	CHECK(session.games[2].handed.empty());
}

TEST("job settlements, five players: a save from before the win gets it again, one that has it isn't asked")
{
	Session session(5);
	session.Start({ 2, 3 });
	session.Win();
	session.Play(30s);
	session.LoadOlder(2);  // held the run
	session.LoadOlder(4);
	session.games[5].list.Loaded();  // a save from after it
	session.games[5].list.Add(TENPINES);
	session.Play(30s);
	CHECK((session.Owners() == std::set<std::uint32_t>{ 1, 2, 3, 4, 5 }));
	CHECK(session.games[2].asked[TENPINES] == 1);
	CHECK(session.games[2].caps == 100);
	CHECK(session.games[4].asked[TENPINES] == 2);
	CHECK(session.games[5].asked[TENPINES] == 1);
}
