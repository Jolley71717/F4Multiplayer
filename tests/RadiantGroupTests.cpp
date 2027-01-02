#include "Test.h"

#include "RadiantRuns.h"
#include "ServerFixture.h"
#include "SourceTree.h"
#include "game/JobSettlementRules.h"
#include "game/RadiantRules.h"
#include "game/RadiantWaits.h"

#include <algorithm>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <set>

// A settlement job for a whole group (RadiantSync): which run each game has where several rolled one of their own, what becomes of a
// run turned down, and who sends a run whose owner has left. Each game here does as RadiantSync does with the Book, the List and the
// holders, and the server as handleRadiantStart does with RadiantRuns; the real server is asked at the end.
namespace
{
	using namespace std::chrono_literals;
	using Protocol::RadiantFill;
	using Protocol::RadiantStage;
	using Protocol::RadiantStart;
	using RadiantRules::Answer;
	using RadiantRules::Run;
	using Time = RadiantWaits::Clock::time_point;

	constexpr std::uint32_t JOB = 0x00098136;  // MinRecruit01
	constexpr std::uint16_t OFFERED = 50, CLEARED = 200, WON = 400, OVER = 0xFFFF;

	struct Here
	{
		std::uint32_t           place = 0;
		bool                    given = false;
		std::set<std::uint16_t> done;
	};

	struct Game
	{
		explicit Game(std::uint32_t a_id) :
			id(a_id), book(a_id * 1000)
		{}

		std::uint32_t                    id;
		RadiantRules::Book               book;
		RadiantWaits::List               waits;
		RadiantRules::RunHolders         holders;
		std::deque<RadiantStart>         line;
		std::optional<Time>              settles;
		std::optional<Here>              job;         // the quest as it runs here
		std::map<std::uint32_t, int>     paid;        // by place
		JobSettlements::Book             settlements;
		std::set<std::uint32_t>          owns;        // settlements, by place
		bool                             never = false;  // a target of the friends' job is missing here
		int                              differs = 0;
		std::vector<std::vector<std::uint8_t>> out;

		void Set(std::uint16_t a_stage)
		{
			if (!job || !job->done.insert(a_stage).second) {
				return;
			}
			job->given = job->given || a_stage == OFFERED;
			if (a_stage == WON) {
				++paid[job->place];
				owns.insert(job->place);
			}
		}

		static std::vector<RadiantFill> Fills(std::uint32_t a_place) { return { RadiantFill{ 9, 0, a_place } }; }

		void Send(const Run& a_run)
		{
			out.push_back(Protocol::Encode(RadiantStart{ a_run.origin == id ? 0 : a_run.origin, JOB, a_run.serial, Fills(job->place), { job->done.begin(), job->done.end() }, 0, false },
				Protocol::MessageType::kReportRadiantStart));
		}

		// This player does a stage of the job here.
		void Do(std::uint16_t a_stage)
		{
			REQUIRE(job.has_value());
			Set(a_stage);
			for (const auto& run : book.Report(JOB, a_stage)) {
				out.push_back(Protocol::Encode(RadiantStage{ 0, JOB, run.origin, run.serial, a_stage }, Protocol::MessageType::kReportRadiantStage));
			}
		}

		void End(Time a_now)
		{
			for (const auto& run : book.RunsOf(JOB)) {
				if (run.origin == id) {
					out.push_back(Protocol::Encode(RadiantStage{ 0, JOB, run.origin, run.serial, OVER }, Protocol::MessageType::kReportRadiantStage));
				}
			}
			book.Ended(JOB, a_now);
			job.reset();
		}

		void SendForOwners(const std::set<std::uint32_t>& a_present, std::uint32_t a_owner = 0)
		{
			for (const auto& [quest, run] : book.Shared()) {
				if ((a_owner == 0 || run.origin == a_owner) && !job->done.contains(WON) && RadiantRules::SendsForOwner(RadiantRules::Find(0, JOB), run.origin == id, a_present.contains(run.origin))) {
					Send(run);
				}
			}
		}

		void Resend(const std::set<std::uint32_t>& a_present)
		{
			for (const auto& [quest, run] : book.Ours(id)) {
				Send(run);
			}
			SendForOwners(a_present);
			for (const auto& [quest, run] : book.Shared()) {
				for (const auto stage : job->done) {
					out.push_back(Protocol::Encode(RadiantStage{ 0, JOB, run.origin, run.serial, stage }, Protocol::MessageType::kReportRadiantStage));
				}
			}
		}

		void Hear(const RadiantStart& a_start, bool a_ownerHere, Time a_now)
		{
			if (a_start.playerId == id) {
				return;
			}
			settlements.Heard(JOB, { a_start.playerId, a_start.serial }, JobSettlements::SettlementsOf(JOB, a_start.fills), std::ranges::contains(a_start.stages, WON));
			if (a_ownerHere) {
				holders.Note({ a_start.playerId, a_start.serial }, a_start.playerId);
			}
			if (waits.Heard(a_start, a_now)) {
				return;
			}
			std::erase_if(line, [&](const RadiantStart& a_older) { return RadiantRules::Replaced(a_older, a_start); });
			for (auto& waiting : line) {
				if (RadiantRules::Supersedes(waiting, a_start)) {
					return;
				}
			}
			line.push_back(a_start);
		}

		void Hear(const RadiantStage& a_stage)
		{
			const Run run{ a_stage.origin, a_stage.serial };
			if (a_stage.stage == OVER) {
				if (a_stage.playerId == run.origin) {
					holders.Over(run);
					settlements.Over(JOB, run);
					waits.Drop(JOB, run);
					std::erase_if(line, [&](const RadiantStart& a_start) { return Run{ a_start.playerId, a_start.serial } == run; });
				}
				return;
			}
			holders.Note(run, a_stage.playerId);
			if (a_stage.stage == WON) {
				for (const auto place : settlements.Won(JOB, run, std::ranges::contains(book.RunsOf(JOB), run))) {
					owns.insert(place);
				}
			}
			if (waits.Stage(JOB, run, a_stage.stage)) {
				if (waits.IsBehind(JOB, run) && RadiantRules::RecruitWon(RadiantRules::Find(0, JOB), std::array{ a_stage.stage })) {
					Decline(run);
				}
				return;
			}
			for (auto& start : line) {
				if (Run{ start.playerId, start.serial } == run) {
					start.stages.push_back(a_stage.stage);
					return;
				}
			}
			if (book.Accept(JOB, run, a_stage.stage)) {
				Set(a_stage.stage);
			}
		}

		void Decline(const Run& a_run)
		{
			book.Refuse(JOB, a_run);
			waits.Drop(JOB, a_run);
		}

		void Start(const RadiantStart& a_start)
		{
			const Run run{ a_start.playerId, a_start.serial };
			waits.Drop(JOB, run);
			if (!job) {
				job = Here{ .place = a_start.fills.front().form };
				book.Starting(JOB, run, a_start.fills);
			}
			book.Join(JOB, run, a_start.fills);
			for (const auto stage : a_start.stages) {
				if (book.Accept(JOB, run, stage)) {
					Set(stage);
				}
			}
		}

		void Frame(Time a_now)
		{
			for (const auto quest : waits.QuestsBehind()) {
				if (!job && !book.Knows(quest)) {
					waits.Freed(quest, a_now);
				}
			}
			if (settles) {
				if (a_now < *settles) {
					return;
				}
				settles.reset();
				RadiantRules::OrderStarts(line, holders);
			}
			if (line.empty()) {
				if (auto again = waits.Due(a_now, holders)) {
					line.push_back(std::move(*again));
				}
			}
			if (!line.empty()) {
				const auto start = line.front();
				line.pop_front();
				const Run run{ start.playerId, start.serial };
				if (never) {
					Decline(run);
					return;
				}
				switch (book.OnStart(JOB, run, job.has_value(), start.fills, a_now, start.fresh)) {
				case Answer::kStart:
				case Answer::kTake:
					Start(start);
					break;
				case Answer::kCompare:
					{
						const auto&                      entry = *RadiantRules::Find(0, JOB);
						const std::vector<std::uint16_t> done(job->done.begin(), job->done.end());
						if (job->place == start.fills.front().form) {
							Start(start);
						} else if (RadiantRules::RecruitWon(&entry, start.stages)) {
							Decline(run);
						} else if (RadiantRules::Replaces(entry, book.Knows(JOB), job->given, false) && !RadiantRules::EarnedAhead(entry, done)) {
							job.reset();
							Start(start);
						} else {
							differs += waits.Behind(start);
						}
						break;
					}
				default:
					waits.Drop(JOB, run);
					break;
				}
			}
			if (job && job->given && !book.Knows(JOB) && line.empty()) {
				const std::vector<std::uint16_t> done(job->done.begin(), job->done.end());
				Send(book.Begin(JOB, id, done, Fills(job->place)));
			}
		}
	};

	struct Group
	{
		Time                                         now{ 1h };
		std::map<std::uint32_t, std::unique_ptr<Game>> games;  // those here, by id
		RadiantRuns                                  runs;   // the server's
		int                                          refused = 0;

		explicit Group(std::uint32_t a_players)
		{
			for (std::uint32_t i = 1; i <= a_players; ++i) {
				games[i] = std::make_unique<Game>(i);
			}
		}

		Game& operator[](std::uint32_t a_id) { return *games.at(a_id); }

		std::set<std::uint32_t> Present() const
		{
			std::set<std::uint32_t> out;
			for (const auto& [id, game] : games) {
				out.insert(id);
			}
			return out;
		}

		// Each game rolled one for itself that nobody was told of, each at its own place.
		void EachHasOneUnoffered()
		{
			for (auto& [id, game] : games) {
				game->job = Here{ .place = 0x100 + id, .done = { 10 } };
			}
		}

		void Relay(Game& a_from, const std::vector<std::uint8_t>& a_data)
		{
			if (auto start = Protocol::DecodeRadiantStart(a_data)) {
				if (start->playerId != 0) {
					if (!runs.TakesForOwner({ JOB, start->playerId, start->serial }, games.contains(start->playerId), false)) {
						++refused;
						return;
					}
				} else {
					start->playerId = a_from.id;
					runs.Passed({ JOB, start->playerId, start->serial });
				}
				for (auto& [id, game] : games) {
					if (game.get() != &a_from) {
						game->Hear(*start, games.contains(start->playerId), now);
					}
				}
			} else if (auto stage = Protocol::DecodeRadiantStage(a_data)) {
				stage->playerId = a_from.id;
				for (auto& [id, game] : games) {
					if (game.get() != &a_from) {
						game->Hear(*stage);
					}
				}
			}
		}

		void Pass(std::chrono::seconds a_time)
		{
			for (const auto end = now + a_time; now < end; now += 500ms) {
				Deliver();
				for (auto& [id, game] : games) {
					game->Frame(now);
				}
			}
			Deliver();
		}

		// a_backwards: the games' messages reach the server the other way round.
		void Deliver(bool a_backwards = false)
		{
			std::vector<Game*> order;
			for (auto& [id, game] : games) {
				order.push_back(game.get());
			}
			if (a_backwards) {
				std::ranges::reverse(order);
			}
			for (const auto game : order) {
				for (const auto& data : std::exchange(game->out, {})) {
					Relay(*game, data);
				}
			}
		}

		Game& Join(std::unique_ptr<Game> a_game, bool a_backwards = false)
		{
			auto& game = *a_game;
			game.settles = now + 3s;
			games[game.id] = std::move(a_game);
			for (auto& [id, other] : games) {
				if (id != game.id) {
					other->waits.Joined(now);
					other->Resend(Present());
				}
			}
			Deliver(a_backwards);
			return game;
		}

		std::unique_ptr<Game> Leave(std::uint32_t a_id)
		{
			Deliver();
			auto game = std::move(games.at(a_id));
			games.erase(a_id);
			for (auto& [id, other] : games) {
				other->waits.OwnerAway(a_id, now);
				other->holders.Left(a_id);
				other->SendForOwners(Present(), a_id);
			}
			return game;
		}

		void EndEverywhere(std::uint32_t a_place)
		{
			for (auto& [id, game] : games) {
				if (game->job && game->job->place == a_place) {
					game->End(now);
				}
			}
			Deliver();
		}

		std::size_t At(std::uint32_t a_place) const
		{
			return static_cast<std::size_t>(std::ranges::count_if(games, [&](const auto& a_entry) { return a_entry.second->job && a_entry.second->job->place == a_place; }));
		}
	};
}

TEST("radiant group: where each game rolled a job nobody was told of, the one given to a player becomes everybody's, and pays each once")
{
	for (const std::uint32_t players : { 3u, 5u }) {
		Group group{ players };
		group.EachHasOneUnoffered();
		group.Pass(5s);
		group[2].Do(OFFERED);
		group.Pass(5s);
		CHECK(group.At(0x102) == players);
		group[players].Do(CLEARED);
		group[1].Do(WON);
		group.Pass(5s);
		for (auto& [id, game] : group.games) {
			CHECK((game->paid == std::map<std::uint32_t, int>{ { 0x102, 1 } }));
			CHECK(game->differs == 0);
		}
	}
}

TEST("radiant group: two players already given jobs keep their own, everybody else is on one and the same, and each job comes to all once the other is over")
{
	for (const std::uint32_t players : { 3u, 5u }) {
		Group group{ players };
		group.EachHasOneUnoffered();
		group[1].Do(OFFERED);
		group[2].Do(OFFERED);
		group.Pass(5s);
		REQUIRE(group[1].job.has_value());
		CHECK(group[1].job->place == 0x101);
		REQUIRE(group[2].job.has_value());
		CHECK(group[2].job->place == 0x102);
		CHECK(group.At(0x101) == players - 1);
		CHECK(group[2].differs == 1);
		// The first is won and over: those who did it go on to the other, with what was done there meanwhile.
		group[2].Do(CLEARED);
		group[1].Do(WON);
		group.Pass(5s);
		group.EndEverywhere(0x101);
		group.Pass(5s);
		CHECK(group.At(0x102) == players);
		group[2].Do(WON);
		group.Pass(5s);
		for (auto& [id, game] : group.games) {
			CHECK(game->paid[0x102] == 1);
			CHECK(game->paid[0x101] == (id == 2 ? 0 : 1));
		}
		group.EndEverywhere(0x102);
		group.Pass(3600s);
		for (auto& [id, game] : group.games) {
			CHECK(!game->job.has_value());  // no job comes back
			CHECK(game->paid[0x102] == 1);
		}
	}
}

TEST("radiant group: a job whose place its player cleared before being told of it stays theirs")
{
	Group group{ 3 };
	group.EachHasOneUnoffered();
	group[3].job->done.insert(CLEARED);
	group[1].Do(OFFERED);
	group.Pass(5s);
	REQUIRE(group[3].job.has_value());
	CHECK(group[3].job->place == 0x103);
	CHECK(group.At(0x101) == 2);
	group[3].Do(OFFERED);
	group[3].Do(WON);
	group[3].End(group.now);
	group.Pass(5s);
	CHECK(group[3].paid[0x103] == 1);
	CHECK(group.At(0x101) == 3);
}

TEST("radiant group: who joins takes the run most games hold, whichever reaches them first, and the lowest origin's of two as widely held")
{
	for (const bool backwards : { false, true }) {
		// Player 1 is alone with theirs; 2, 3 and 4 are on 2's.
		Group group{ 4 };
		group.EachHasOneUnoffered();
		group[1].job->given = true;
		group[1].job->done.insert(OFFERED);
		group[2].Do(OFFERED);
		group[2].Frame(group.now);  // 2's reaches the server first
		group.Deliver();
		group.Pass(5s);
		REQUIRE(group.At(0x102) == 3);
		auto& late = group.Join(std::make_unique<Game>(5u), backwards);
		group.Pass(10s);
		REQUIRE(late.job.has_value());
		CHECK(late.job->place == 0x102);

		Group two{ 2 };
		two.EachHasOneUnoffered();
		for (auto& [id, game] : two.games) {
			game->job->given = true;
			game->job->done.insert(OFFERED);
		}
		two.Pass(5s);
		auto& third = two.Join(std::make_unique<Game>(3u), backwards);
		two.Pass(10s);
		REQUIRE(third.job.has_value());
		CHECK(third.job->place == 0x101);
	}
}

TEST("radiant group: a run whose owner has left goes to who joins after, from the games that hold it, under its own name, and is never paid twice")
{
	for (const std::uint32_t players : { 3u, 5u }) {
		Group group{ players };
		group.EachHasOneUnoffered();
		group[1].Do(OFFERED);
		group.Pass(5s);
		const auto run = group[2].book.RunsOf(JOB).front();
		CHECK(run.origin == 1);
		auto  owner = group.Leave(1);
		auto& late = group.Join(std::make_unique<Game>(9u));
		group.Pass(10s);
		REQUIRE(late.job.has_value());
		CHECK(late.job->place == 0x101);
		CHECK(late.book.RunsOf(JOB).front() == run);
		group[2].Do(WON);
		group.Pass(5s);
		for (auto& [id, game] : group.games) {
			CHECK((game->paid == std::map<std::uint32_t, int>{ { 0x101, 1 } }));
		}
		// Player 2 is done with it, leaves and comes back while the others hold it still: known there as finished.
		group[2].End(group.now);
		auto again = group.Leave(2);
		group.Pass(1200s);  // longer than SAME_RUN_WINDOW: the run's own name must do
		auto& back = group.Join(std::move(again));
		group.Pass(10s);
		CHECK(!back.job.has_value());
		CHECK(back.paid[0x101] == 1);
		// The owner is back with the run still theirs: nobody sends it for them, and what was done since reaches them.
		group.refused = 0;
		auto& returned = group.Join(std::move(owner));
		group.Pass(10s);
		CHECK(group.refused == 0);
		CHECK(returned.paid[0x101] == 1);
	}
}

TEST("radiant group: a player who waits with a friend's job has it from the others when the friend leaves first")
{
	Group group{ 5 };
	group.EachHasOneUnoffered();
	group[1].Do(OFFERED);
	group[5].Do(OFFERED);
	group.Pass(5s);
	CHECK(group.At(0x101) == 4);
	group.Leave(1);
	group[5].Do(WON);
	group[5].End(group.now);
	group.Pass(10s);
	CHECK(group.At(0x101) == 4);
	CHECK(group[5].paid[0x105] == 1);
}

TEST("radiant group: five players, two with jobs of their own, one who joined after the owner left and one whose game can't have the job: all own the settlement, and nobody is paid twice")
{
	Group group{ 5 };
	group.EachHasOneUnoffered();
	group[1].Do(OFFERED);
	group[3].Do(OFFERED);
	group[4].Do(OFFERED);
	group[5].never = true;
	group.Pass(5s);
	group.Leave(1);
	group.Join(std::make_unique<Game>(6u));
	group.Pass(10s);
	REQUIRE(group[6].job.has_value());
	CHECK(group[6].job->place == 0x101);
	group[2].Do(WON);
	group.Pass(5s);
	for (auto& [id, game] : group.games) {
		CHECK(game->owns.contains(0x101));
		CHECK(game->paid[0x101] == (id == 2 || id == 6 ? 1 : 0));
	}
	// Two end their own: the one won long ago doesn't start there. Then somebody joins, and all is told again.
	group[3].End(group.now);
	group[4].End(group.now);
	group.Pass(10s);
	CHECK(!group[3].job.has_value());
	auto& last = group.Join(std::make_unique<Game>(7u));
	group.Pass(10s);
	CHECK(last.owns.empty());  // won before they came
	CHECK(last.paid[0x101] == 0);
	for (const std::uint32_t id : { 2u, 3u, 4u, 5u, 6u }) {
		CHECK(group[id].owns.contains(0x101));
		CHECK(group[id].paid[0x101] == (id == 2 || id == 6 ? 1 : 0));
	}
}

TEST("radiant group: an attack, a job with its owner's own people and one a trigger rolls are never sent for an owner who left, nor an attack looked at again")
{
	using RadiantRules::Find;
	using RadiantRules::SendsForOwner;
	CHECK(SendsForOwner(Find(0, JOB), false, false));
	CHECK(SendsForOwner(nullptr, false, false));  // a quest mod's
	CHECK(!SendsForOwner(Find(0, JOB), true, false));
	CHECK(!SendsForOwner(Find(0, JOB), false, true));
	CHECK(!SendsForOwner(Find(0, 0x0A1412), false, false));  // MinRadiantOwned01, an attack
	CHECK(!SendsForOwner(Find(0, 0x157577), false, false));  // MinRecruit08's synth boss
	CHECK(!SendsForOwner(Find(2, 0x003E8A), false, false));  // a Rogue Robot job
	CHECK(RadiantRules::LooksAgain(Find(0, JOB), false));
	CHECK(!RadiantRules::LooksAgain(Find(0, JOB), true));
	CHECK(!RadiantRules::LooksAgain(Find(0, 0x0A1412), false));
	CHECK(!RadiantRules::LooksAgain(Find(2, 0x003E8A), false));
}

TEST("radiant group: the Minutemen's jobs give way while not offered, are left to the game to roll again, and only those cleared already stay")
{
	for (const std::uint32_t quest : { 0x11B36Eu, 0x098136u, 0x099848u, 0x157CA5u, 0x15F03Fu, 0x15F040u, 0x186642u, 0x157577u, 0x164167u }) {
		const auto entry = RadiantRules::Find(0, quest);
		REQUIRE(entry != nullptr);
		CHECK(entry->replace);
		CHECK(RadiantRules::Restarts(0, quest) == (quest == 0x11B36E));
		CHECK(!RadiantRules::EarnedAhead(*entry, std::vector<std::uint16_t>{ 10, 90 }));
		CHECK(RadiantRules::EarnedAhead(*entry, std::vector<std::uint16_t>{ 10, 200 }));
	}
	CHECK(!RadiantRules::Find(0, 0x106F05)->replace);  // Abernathy Farm's: one settlement, never other targets
	CHECK(!RadiantRules::EarnedAhead(*RadiantRules::Find(0, 0x000EDE28), std::vector<std::uint16_t>{ 200 }));  // the Institute's
}

TEST("radiant group: the server keeps so many runs of each player, and no one's push another's out")
{
	RadiantRuns runs;
	runs.Passed({ JOB, 1, 1 });
	for (std::uint32_t i = 0; i < 10 * RadiantRuns::MAX_EACH; ++i) {
		runs.Passed({ JOB, 2, i });
	}
	CHECK(runs.TakesForOwner({ JOB, 1, 1 }, false, false));
	CHECK(!runs.TakesForOwner({ JOB, 2, 0 }, false, false));
	CHECK(runs.TakesForOwner({ JOB, 2, 10 * RadiantRuns::MAX_EACH - 1 }, false, false));
	CHECK(!runs.TakesForOwner({ JOB + 1, 1, 1 }, false, false));
	CHECK(!runs.TakesForOwner({ JOB, 1, 1 }, true, false));
	CHECK(!runs.TakesForOwner({ JOB, 1, 1 }, false, true));
}

TEST("radiant group: the server takes a run's start from another game only for an owner who has left and a run it has passed on")
{
	using namespace TestServer;
	using Kind = Protocol::MessageType;
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	JoinAs(f, 3, "Cody");
	Clear(f, { 1, 2, 3 });
	const auto send = [&](std::uint32_t a_peer, std::uint32_t a_origin, std::uint32_t a_serial) {
		f.fake->Deliver(a_peer, Protocol::Encode(RadiantStart{ a_origin, JOB, a_serial, {}, { 10 } }, Kind::kReportRadiantStart));
	};
	const auto heard = [&](std::uint32_t a_peer) { return Decoded(Received(f, a_peer), Kind::kRadiantStarted, Protocol::DecodeRadiantStart); };
	send(1, 0, 7);
	REQUIRE(heard(3).size() == 1);
	send(2, alice, 7);  // she is here: hers to send
	CHECK(heard(3).empty());
	f.fake->Drop(1);
	heard(3);
	send(2, alice, 8);  // none of hers the server knows
	send(2, 999, 7);
	CHECK(heard(3).empty());
	send(2, alice, 7);
	const auto sent = heard(3);
	REQUIRE(sent.size() == 1);
	CHECK(sent[0].playerId == alice);
	CHECK(sent[0].serial == 7);
	send(2, bob, 9);  // their own, by their own id
	const auto own = heard(3);
	REQUIRE(own.size() == 1);
	CHECK(own[0].playerId == bob);
}

TEST("radiant group: RadiantSync orders what came while it joined, and sends for an owner who left when they leave and when somebody joins")
{
	const auto code = SourceTree::CodeOnly(SourceTree::Read("src/game/RadiantSync.cpp"));
	CHECK(code.find("RadiantRules::OrderStarts(pending, runHolders);") != std::string::npos);
	CHECK(code.find("SendForOwners(a_playerId);") != std::string::npos);
	CHECK(code.find("SendForOwners();") != std::string::npos);
	for (const std::string call : { "JobSettlements::OnStart(a_start);", "JobSettlements::OnStage(a_stage, ", "JobSettlements::OnOver(a_stage.quest, run);", "JobSettlements::Frame(a_inSession);",
			 "JobSettlements::OnGameLoaded();", "JobSettlements::OnSessionEnded();" }) {
		CHECK(code.find(call) != std::string::npos);
	}
	CHECK(code.find("!RadiantRules::EarnedAhead(*entry, QuestStageLayout::Done(quest))") != std::string::npos);
}
