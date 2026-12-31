// Friends' stages that only this game's own player's boarding of a ride reaches (src/game/OwnAction.h): Shadow of Steel's
// first flight (GitHub #688). Whoever boarded first reported 45; set in the other game before its player boarded, it
// moved that quest past 30, their own press then set nothing, and their bird never took off. The stage waits here until
// the player boards (their own scene sets it) or until the wait's way out, and nothing of its quest overtakes it.
#include "Test.h"

#include "game/OwnAction.h"
#include "game/StageLog.h"

#include <algorithm>
#include <map>
#include <set>
#include <utility>
#include <vector>

namespace
{
	using namespace std::chrono_literals;
	using OwnAction::Clock;
	using OwnAction::Facts;
	using OwnAction::Holds;
	using OwnAction::Why;

	constexpr std::uint32_t BOS201 = 0x0002BF21;
	constexpr std::uint32_t OTHER = 0x0001ED86;
	constexpr std::uint64_t KEY45 = (std::uint64_t{ BOS201 } << 16) | 45;
	constexpr std::uint64_t KEY90 = (std::uint64_t{ BOS201 } << 16) | 90;

	const Clock::time_point T0 = Clock::time_point{} + 1h;

	const OwnAction::Row& Row45()
	{
		return *OwnAction::Find(StageRules::File::kFallout4, BOS201, 45);
	}
	const OwnAction::Row& Row90()
	{
		return *OwnAction::Find(StageRules::File::kFallout4, BOS201, 90);
	}

	// On the roof beside the bird, at 30, not yet in it.
	Facts Waiting()
	{
		return Facts{ .rideHere = true, .atGate = true, .riding = false, .nearRide = true, .besideFriend = false };
	}

	// One poll a second, Tick first as QuestSync's Frame does: the judgement a poll gives with these facts.
	struct Clocked
	{
		Holds             holds;
		Clock::time_point now = T0;

		Holds::Judged Look(std::uint64_t a_key, const OwnAction::Row& a_row, const Facts& a_facts, Clock::duration a_step = 1s, bool a_paused = false)
		{
			now += a_step;
			holds.Tick(now, a_paused);
			return holds.Judge(a_key, a_row, a_facts);
		}
	};
}

TEST("own action: the rides are rows, and the stages around them are not")
{
	const auto& board = Row45();
	CHECK(board.kind == OwnAction::Kind::kBoard);
	CHECK(board.at == 30);
	CHECK(board.exact);  // BoSVBAliasBoardingScript reads GetStage() == QuestCheckStage
	CHECK(board.ride == 7);
	CHECK(board.global == 0x001EB87C);  // BoS201BoardGo
	CHECK(Row90().kind == OwnAction::Kind::kAboard);
	const auto bos202 = OwnAction::Find(StageRules::File::kFallout4, 0x000537FF, 30);
	REQUIRE(bos202 != nullptr);
	CHECK(bos202->at == 20);
	CHECK(bos202->ride == 13);
	CHECK(bos202->global == 0x001EB87B);  // BoS202BoardGo
	const auto rr303 = OwnAction::Find(StageRules::File::kFallout4, 0x00043275, 800);
	REQUIRE(rr303 != nullptr);
	CHECK(rr303->at == 750);
	CHECK(!rr303->exact);  // RR303PlayerSitScript reads GetStageDone(750)
	CHECK(OwnAction::Find(StageRules::File::kFallout4, 0x00043275, 1100) != nullptr);
	// Unrelated stages have no row: the boarding's own stage, the patrol's end, and other quests or files.
	CHECK(OwnAction::Find(StageRules::File::kFallout4, BOS201, 30) == nullptr);
	CHECK(OwnAction::Find(StageRules::File::kFallout4, BOS201, 80) == nullptr);
	CHECK(OwnAction::Find(StageRules::File::kFallout4, OTHER, 45) == nullptr);
	CHECK(OwnAction::Find(StageRules::File::kCoast, BOS201, 45) == nullptr);
	CHECK(OwnAction::RowsOf(StageRules::File::kFallout4, BOS201).size() == 2);
	// Every row names its ride, and a boarding row the stage before the one it holds.
	for (const auto& row : OwnAction::ROWS) {
		CHECK(!row.what.empty());
		if (row.kind == OwnAction::Kind::kBoard) {
			CHECK(row.at < row.stage);
		}
	}
}

TEST("own action: a friend's boarding stage waits while this player can still board, and the wait begins once")
{
	Clocked c;
	const auto first = c.Look(KEY45, Row45(), Waiting());
	CHECK(first.held);
	CHECK(first.begun);
	const auto again = c.Look(KEY45, Row45(), Waiting());
	CHECK(again.held);
	CHECK(!again.begun);
	CHECK(again.played == 1s);
	CHECK(c.holds.Holding(KEY45));
	CHECK(c.holds.Size() == 1);
}

TEST("own action: nothing to board, or the quest past the boarding here, holds nothing")
{
	Clocked c;
	auto facts = Waiting();
	facts.rideHere = false;  // the bird disabled (its spawn global already 1) or the alias empty
	auto judged = c.Look(KEY45, Row45(), facts);
	CHECK(!judged.held);
	CHECK(judged.why == Why::kNoRide);
	facts = Waiting();
	facts.atGate = false;  // the quest here is already past 30
	judged = c.Look(KEY45, Row45(), facts);
	CHECK(!judged.held);
	CHECK(judged.why == Why::kPastGate);
	CHECK(c.holds.Size() == 0);
	// ... and one that waited is let go once the quest moves past 30 by anything else.
	CHECK(c.Look(KEY45, Row45(), Waiting()).held);
	judged = c.Look(KEY45, Row45(), facts, 5s);
	CHECK(!judged.held);
	CHECK(judged.why == Why::kPastGate);
	CHECK(judged.played == 5s);
	CHECK(c.holds.Size() == 0);
}

TEST("own action: once the player boards, the stage goes after the grace if their own boarding hasn't set it")
{
	Clocked c;
	CHECK(c.Look(KEY45, Row45(), Waiting()).held);
	auto riding = Waiting();
	riding.riding = true;
	CHECK(c.Look(KEY45, Row45(), riding).held);  // the press: their own scene sets 45 a moment later (the queue then drops it)
	for (auto t = 1s; t < OwnAction::BOARD_GRACE; t += 1s) {
		REQUIRE(c.Look(KEY45, Row45(), riding).held);
	}
	const auto judged = c.Look(KEY45, Row45(), riding);
	CHECK(!judged.held);
	CHECK(judged.why == Why::kBoarded);
	CHECK(c.holds.Size() == 0);
}

TEST("own action: a player away from the ride lets the stage go after AWAY_FOR of play, and coming back starts it over")
{
	Clocked c;
	auto away = Waiting();
	away.nearRide = false;
	CHECK(c.Look(KEY45, Row45(), away).held);
	CHECK(c.Look(KEY45, Row45(), away, OwnAction::AWAY_FOR - 1min).held);
	CHECK(c.Look(KEY45, Row45(), Waiting()).held);  // back on the roof
	CHECK(c.Look(KEY45, Row45(), away).held);
	CHECK(c.Look(KEY45, Row45(), away, OwnAction::AWAY_FOR - 1s).held);  // away again, the time from the start
	// A pause (a menu, a loading screen) doesn't count.
	CHECK(c.Look(KEY45, Row45(), away, 10min, true).held);
	const auto judged = c.Look(KEY45, Row45(), away, 2s);
	CHECK(!judged.held);
	CHECK(judged.why == Why::kAway);
}

TEST("own action: a player who went to the friend instead, away from the ride, lets the stage go at once")
{
	Clocked c;
	CHECK(c.Look(KEY45, Row45(), Waiting()).held);
	auto beside = Waiting();
	beside.besideFriend = true;
	CHECK(c.Look(KEY45, Row45(), beside).held);  // the friend is still on the roof too: board
	beside.nearRide = false;                     // the teleport key took them to the friend, far from the bird
	const auto judged = c.Look(KEY45, Row45(), beside);
	CHECK(!judged.held);
	CHECK(judged.why == Why::kFollowed);
}

TEST("own action: a boarding's wait ends after MAX_BOARD of play even beside the ride")
{
	Clocked c;
	CHECK(c.Look(KEY45, Row45(), Waiting()).held);
	CHECK(c.Look(KEY45, Row45(), Waiting(), OwnAction::MAX_BOARD - 1s).held);
	const auto judged = c.Look(KEY45, Row45(), Waiting(), 1s);
	CHECK(!judged.held);
	CHECK(judged.why == Why::kTooLong);
}

TEST("own action: the docking's stage waits only while the player rides, until they get off or MAX_ABOARD")
{
	Clocked c;
	auto riding = Facts{ .rideHere = true, .riding = true, .nearRide = true };
	auto off = riding;
	off.riding = false;
	auto judged = c.Look(KEY90, Row90(), off);  // not on the bird (never boarded, or got off): set as it comes
	CHECK(!judged.held);
	CHECK(judged.why == Why::kNotAboard);
	CHECK(c.Look(KEY90, Row90(), riding).held);  // in the air: Danse must not get out
	CHECK(c.Look(KEY90, Row90(), riding, 2min).held);
	judged = c.Look(KEY90, Row90(), off);
	CHECK(!judged.held);
	CHECK(judged.why == Why::kNotAboard);
	CHECK(c.Look(KEY90, Row90(), riding).held);
	CHECK(c.Look(KEY90, Row90(), riding, OwnAction::MAX_ABOARD - 1s).held);
	judged = c.Look(KEY90, Row90(), riding, 1s);
	CHECK(!judged.held);
	CHECK(judged.why == Why::kTooLong);
}

TEST("own action: Keep drops the waits whose stage the queue no longer has, with how long they waited; End and Clear forget")
{
	Clocked c;
	CHECK(c.Look(KEY45, Row45(), Waiting()).held);
	CHECK(c.Look(KEY45, Row45(), Waiting(), 4s).held);
	const auto ended = c.holds.Keep([](std::uint64_t) { return false; });  // done here by the player's own boarding
	REQUIRE(ended.size() == 1);
	CHECK(ended[0].first == KEY45);
	CHECK(ended[0].second == 4s);
	CHECK(c.holds.Size() == 0);
	CHECK(c.Look(KEY45, Row45(), Waiting()).begun);  // it comes again (a catch-up): a new wait
	CHECK(c.holds.End(KEY45).has_value());
	CHECK(!c.holds.End(KEY45).has_value());
	CHECK(c.Look(KEY45, Row45(), Waiting()).held);
	c.holds.Clear();
	CHECK(c.holds.Size() == 0);
}

TEST("own action: the boarding's global is written only riding the ride with the quest past the boarding and the global 0")
{
	const auto& row = Row45();
	CHECK(OwnAction::Repairs(row, true, true, 45, 0.0f));   // the friend's 45 came first: the scene still waits
	CHECK(OwnAction::Repairs(row, true, true, 90, 0.0f));   // ... or more of the quest did
	CHECK(!OwnAction::Repairs(row, true, true, 30, 0.0f));  // at 30 their own press sets it
	CHECK(!OwnAction::Repairs(row, true, true, 45, 1.0f));  // their own press did
	CHECK(!OwnAction::Repairs(row, true, false, 45, 0.0f));  // not on the bird
	CHECK(!OwnAction::Repairs(row, false, true, 45, 0.0f));  // the quest doesn't run here
	CHECK(!OwnAction::Repairs(Row90(), true, true, 95, 0.0f));  // not a boarding row
	const auto rr303 = OwnAction::Find(StageRules::File::kFallout4, 0x00043275, 800);
	CHECK(!OwnAction::Repairs(*rr303, true, true, 805, 0.0f));  // no global: its flight starts from 800's own script
}

namespace
{
	// A game's quests as the queue sees them, with a ride: a stage the queue sets is done at the next poll; the player's own
	// boarding and their own flight's end are done by the test (OwnBoards, OwnDocks). The queue's verdict for a stage with
	// a row is the hold's, as QuestSync's SetHere gives it.
	struct RideGame
	{
		struct Record
		{
			std::uint16_t           current = 0;
			std::set<std::uint16_t> done;
		};

		std::map<std::uint32_t, Record>                          quests;
		std::vector<std::pair<std::uint32_t, std::uint16_t>>     set;  // what the queue set, in order
		std::vector<std::pair<std::uint32_t, std::uint16_t>>     commands;
		Holds                                                    holds;
		Facts                                                    facts = Waiting();

		void Done(std::uint32_t a_quest, std::uint16_t a_stage)
		{
			auto& quest = quests[a_quest];
			quest.done.insert(a_stage);
			quest.current = (std::max)(quest.current, a_stage);
		}

		void Tick()
		{
			for (const auto& [quest, stage] : std::exchange(commands, {})) {
				Done(quest, stage);
			}
		}

		StageLog::Quest Quest(std::uint32_t a_quest) { return quests.contains(a_quest) ? StageLog::Quest::kReady : StageLog::Quest::kGone; }

		bool Settled(std::uint32_t a_quest, std::uint16_t a_stage)
		{
			const auto& quest = quests.at(a_quest);
			return quest.done.contains(a_stage) || a_stage <= quest.current;
		}

		StageLog::Set Set(std::uint32_t a_quest, std::uint16_t a_stage)
		{
			if (const auto row = OwnAction::Find(StageRules::File::kFallout4, a_quest, a_stage)) {
				auto here = facts;
				here.atGate = quests[a_quest].current == row->at;
				if (holds.Judge((std::uint64_t{ a_quest } << 16) | a_stage, *row, here).held) {
					return StageLog::Set::kQuestWaits;
				}
			}
			set.emplace_back(a_quest, a_stage);
			commands.emplace_back(a_quest, a_stage);
			return StageLog::Set::kSet;
		}

		Clock::duration Hold(std::uint32_t, std::uint16_t) { return Clock::duration::zero(); }
		bool            SetsAnother(std::uint32_t, std::uint16_t) { return false; }
		template <class Fn>
		void ForTargets(std::uint32_t, std::uint16_t, Fn&&)
		{}

		void Polls(StageLog::Queue& a_queue, Clock::time_point& a_now, int a_polls, Clock::duration a_step = 1s)
		{
			for (int i = 0; i < a_polls; ++i) {
				a_now += a_step;
				holds.Tick(a_now, false);
				a_queue.Poll(a_now, *this);
				holds.Keep([&](std::uint64_t a_key) {
					return a_queue.Contains(static_cast<std::uint32_t>(a_key >> 16), static_cast<std::uint16_t>(a_key & 0xFFFF));
				});
				Tick();
			}
		}
	};

	// The second player on the roof: their quest at 30, the friend's 45, 80 and 90 come, and another quest's stage after them.
	void Arrive(RideGame& a_game, StageLog::Queue& a_queue)
	{
		a_game.Done(BOS201, 30);
		a_game.Done(OTHER, 0);
		a_queue.Add(BOS201, 45);
		a_queue.Add(BOS201, 80);
		a_queue.Add(BOS201, 90);
		a_queue.Add(OTHER, 10);
	}
}

TEST("own action: held, the friend's 45 keeps 80 and 90 behind it while other quests go on; the player's own boarding sets it")
{
	RideGame        game;
	StageLog::Queue queue;
	auto            now = T0;
	Arrive(game, queue);
	game.Polls(queue, now, 10);
	CHECK(game.set == (std::vector<std::pair<std::uint32_t, std::uint16_t>>{ { OTHER, 10 } }));  // nothing of BoS201 overtakes 45
	CHECK(queue.Waiting(BOS201) == (StageLog::Stages{ 45, 80, 90 }));
	CHECK(game.holds.Holding(KEY45));
	// The player presses E at 30 and sits in the bird; their own scene sets 45 as it takes off.
	game.facts.riding = true;
	game.Polls(queue, now, 2);
	game.Done(BOS201, 45);
	game.Polls(queue, now, 3);
	// The friend's 45 was done here by the player's own flight (dropped); 80 then came, and 90 waits while they fly.
	CHECK(game.set == (std::vector<std::pair<std::uint32_t, std::uint16_t>>{ { OTHER, 10 }, { BOS201, 80 } }));
	CHECK(!game.holds.Holding(KEY45));
	CHECK(game.holds.Holding(KEY90));
	CHECK(queue.Waiting(BOS201) == (StageLog::Stages{ 90 }));
	// Docked: their own scene's end sets 90, and the friend's is dropped as done.
	game.Done(BOS201, 90);
	game.Polls(queue, now, 2);
	CHECK(queue.Size() == 0);
	CHECK(game.holds.Size() == 0);
	CHECK(game.set.size() == 2);
}

TEST("own action: a wait that ends by its way out sets the held stage first, then the ones behind it, in order")
{
	RideGame        game;
	StageLog::Queue queue;
	auto            now = T0;
	Arrive(game, queue);
	game.facts.nearRide = false;  // they never came to the roof
	game.Polls(queue, now, 5);
	CHECK(game.set == (std::vector<std::pair<std::uint32_t, std::uint16_t>>{ { OTHER, 10 } }));
	game.Polls(queue, now, 1, OwnAction::AWAY_FOR);
	game.Polls(queue, now, 5);
	CHECK(game.set == (std::vector<std::pair<std::uint32_t, std::uint16_t>>{ { OTHER, 10 }, { BOS201, 45 }, { BOS201, 80 }, { BOS201, 90 } }));
	CHECK(queue.Size() == 0);
	CHECK(game.holds.Size() == 0);
}

TEST("own action: boarded and their own boarding never set it, the friend's 45 is set after the grace, then the rest")
{
	RideGame        game;
	StageLog::Queue queue;
	auto            now = T0;
	Arrive(game, queue);
	game.Polls(queue, now, 3);
	game.facts.riding = true;
	game.Polls(queue, now, 5);
	CHECK(queue.Waiting(BOS201) == (StageLog::Stages{ 45, 80, 90 }));
	game.Polls(queue, now, 1, OwnAction::BOARD_GRACE);
	game.Polls(queue, now, 3);
	// 45 and 80 set from the friend's; 90 waits while the player rides.
	CHECK(game.set == (std::vector<std::pair<std::uint32_t, std::uint16_t>>{ { OTHER, 10 }, { BOS201, 45 }, { BOS201, 80 } }));
	CHECK(queue.Waiting(BOS201) == (StageLog::Stages{ 90 }));
	game.facts.riding = false;  // off the bird
	game.Polls(queue, now, 2);
	CHECK(game.set.back() == (std::pair<std::uint32_t, std::uint16_t>{ BOS201, 90 }));
	CHECK(queue.Size() == 0);
}
