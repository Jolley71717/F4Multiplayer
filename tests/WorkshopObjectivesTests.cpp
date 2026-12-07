#include "Test.h"

#include "game/StageRules.h"
#include "game/WorkshopObjectives.h"

#include <algorithm>
#include <iterator>
#include <tuple>
#include <utility>

using namespace std::chrono_literals;

TEST("workshop objectives: KEPT is tools/questscan.ps1 -WorkshopObjectives's (Sanctuary's beds, water, food and defense, Nuka-World's outposts), sorted, one row each")
{
	using namespace WorkshopObjectives;
	const auto key = [](const Row& a_row) { return std::tuple{ a_row.file, a_row.quest, a_row.objective }; };
	CHECK(std::ranges::is_sorted(KEPT, {}, key));
	CHECK(std::ranges::adjacent_find(KEPT, {}, key) == std::end(KEPT));
	REQUIRE(std::size(KEPT) == 7);

	// Sanctuary's beds: the only objective of the game's files that reads the rating's base value, which the resource
	// mirror never touches (beds are put on no workbench) and the Pip-Boy and daily update read too.
	const auto beds = std::ranges::find_if(KEPT, [](const Row& a_row) { return a_row.quest == MIN01 && a_row.objective == MIN01_BEDS; });
	REQUIRE(beds != std::end(KEPT));
	CHECK(beds->file == static_cast<std::uint8_t>(StageRules::File::kFallout4));
	CHECK(beds->startStage == 1000);
	CHECK(beds->doneStage == MIN01_BEDS_DONE);
	CHECK(beds->doneStage == 1010);
	CHECK(beds->baseValue);
	CHECK(beds->rollback);
	CHECK(std::ranges::count_if(KEPT, [](const Row& a_row) { return a_row.baseValue; }) == 1);

	// Min01's other three count GetValue and roll back too: water 1200/1210, food 1300/1310, defense 1400/1410.
	for (const auto [objective, done] : { std::pair{ 1200, 1210 }, std::pair{ 1300, 1310 }, std::pair{ 1400, 1410 } }) {
		const auto row = std::ranges::find_if(KEPT, [&](const Row& a_row) { return a_row.quest == MIN01 && a_row.objective == objective; });
		REQUIRE(row != std::end(KEPT));
		CHECK(row->startStage == objective);
		CHECK(row->doneStage == done);
		CHECK(!row->baseValue);
		CHECK(row->rollback);
	}
	CHECK(std::ranges::count_if(KEPT, [](const Row& a_row) { return a_row.rollback; }) == 4);

	// Nuka-World's outposts: no rollback, but their done stage doesn't complete them; the objective is its done stage.
	for (const auto& row : KEPT) {
		if (row.quest != DLC04MQ04) {
			continue;
		}
		CHECK(row.file == static_cast<std::uint8_t>(StageRules::File::kNukaWorld));
		CHECK(row.startStage == 270);
		CHECK(row.doneStage == row.objective);
		CHECK(!row.rollback);
	}

	// A done stage is never the start stage (an objective shown and met by one stage is no count), and only Min01 and
	// DLC04MQ04 are in it: the attacks' defense, MinRadiantOwned06/07, RRR04 and the Castle complete theirs at their done
	// stage and never roll back; Far Harbor's S01Defend is left out by hand (its done stage is also the attack's start).
	for (const auto& row : KEPT) {
		CHECK(row.doneStage != row.startStage);
		CHECK(row.quest == MIN01 || row.quest == DLC04MQ04);
		CHECK(row.file != static_cast<std::uint8_t>(StageRules::File::kCoast));
	}
}

TEST("workshop objectives: Min01's script is told to look at its objectives again (bAllObjectivesComplete); DLC04MQ04's isn't")
{
	using namespace WorkshopObjectives;
	const auto min01 = RefreshFor(0, MIN01);
	REQUIRE(min01 != nullptr);
	CHECK(min01->script == "Min01Script");
	CHECK(min01->function == "HandleWorkshopEvent");
	CHECK(RefreshFor(3, DLC04MQ04) == nullptr);
	CHECK(RefreshFor(3, MIN01) == nullptr);  // by file too
	for (const auto& refresh : REFRESH) {
		CHECK(std::ranges::any_of(KEPT, [&](const Row& a_row) { return a_row.file == refresh.file && a_row.quest == refresh.quest; }));
	}
}

TEST("workshop objectives: an objective is completed again only in a session, its quest running, its done stage done here, and shown and open")
{
	using namespace WorkshopObjectives;
	// The report: the host's 5 beds set Min01 1010, a friend's game took it, then its own count (1 bed of its own) took the
	// completion back: shown, not completed. Completed again.
	CHECK(Completes(true, true, true, STATE_SHOWN));

	// Out of a session: vanilla's own count decides (a save that went on alone).
	CHECK(!Completes(false, true, true, STATE_SHOWN));
	// The quest stopped or completed: nothing to keep.
	CHECK(!Completes(true, false, true, STATE_SHOWN));
	// The done stage not done here: the count still runs (each game's own, or the shared stage not here yet).
	CHECK(!Completes(true, true, false, STATE_SHOWN));
	// Not shown yet (0), completed (2, 3 with shown), failed (4, 5): left alone.
	CHECK(!Completes(true, true, true, 0));
	CHECK(!Completes(true, true, true, STATE_COMPLETED));
	CHECK(!Completes(true, true, true, STATE_SHOWN | STATE_COMPLETED));
	CHECK(!Completes(true, true, true, STATE_FAILED));
	CHECK(!Completes(true, true, true, STATE_SHOWN | STATE_FAILED));
}

TEST("workshop objectives: the asks: again after RETRY while still open, TRIES in a row, then one give-up; a rollback after a completion is asked for afresh")
{
	using namespace WorkshopObjectives;
	Book       book;
	const auto key = Key(0, MIN01, MIN01_BEDS);
	const auto other = Key(0, MIN01, 1200);
	CHECK(key != other);
	CHECK(Key(3, MIN01, MIN01_BEDS) != key);  // the file is part of it

	const auto t0 = Clock::time_point{} + 1h;
	CHECK(book.Open(key, t0) == Ask::kAsk);
	CHECK(book.Open(key, t0 + 1s) == Ask::kNone);  // the console runs a moment later: not again at once
	CHECK(book.Open(key, t0 + RETRY - 1ms) == Ask::kNone);
	CHECK(book.Open(other, t0 + 1s) == Ask::kAsk);  // each objective its own

	// It read completed: ours (the quest's script is told), and a later rollback starts again from none.
	CHECK(book.Settled(key));
	CHECK(book.Tries(key) == 0);
	CHECK(!book.Settled(key));  // once
	CHECK(book.Open(key, t0 + 2s) == Ask::kAsk);
	CHECK(book.Tries(key) == 1);

	// Still open after each ask: TRIES asks, then a give-up once, then nothing for the session.
	CHECK(book.Open(key, t0 + 2s + RETRY) == Ask::kAsk);
	CHECK(book.Open(key, t0 + 2s + 2 * RETRY) == Ask::kAsk);
	CHECK(book.Tries(key) == TRIES);
	CHECK(book.Open(key, t0 + 2s + 3 * RETRY) == Ask::kGiveUp);
	CHECK(book.Open(key, t0 + 2s + 4 * RETRY) == Ask::kNone);
	CHECK(book.Open(key, t0 + 1h) == Ask::kNone);
	CHECK(!book.Settled(key));  // a give-up holds until the session ends
	CHECK(book.Open(key, t0 + 2h) == Ask::kNone);

	// Never asked: settling it is nothing of ours.
	CHECK(!book.Settled(Key(3, DLC04MQ04, 300)));

	// The session ends: asked again from none.
	book.Clear();
	CHECK(book.Tries(key) == 0);
	CHECK(book.Open(key, t0 + 3h) == Ask::kAsk);
}

TEST("workshop objectives: the quest's script looks again whenever one more of its objectives is met here, a friend's done stage too")
{
	using namespace WorkshopObjectives;
	Met        met;
	const auto min01 = QuestKey(0, MIN01);
	const auto dlc04 = QuestKey(3, DLC04MQ04);
	CHECK(min01 != dlc04);
	CHECK(QuestKey(0, MIN01) != QuestKey(3, MIN01));  // by file too

	// None met at the first look: nothing to look at.
	CHECK(!met.Grew(min01, 0));
	// The host's beds met (its own 1010, or a friend's game that took it): look again.
	CHECK(met.Grew(min01, 1));
	CHECK(!met.Grew(min01, 1));  // once
	// The rig's case (2026-12-07): a friend's game took water's, food's and defense's done stages (1210, 1310, 1410) from the
	// host; their fragments completed them, no workshop event ran here, and bAllObjectivesComplete stayed false until it looked.
	CHECK(met.Grew(min01, 4));
	CHECK(!met.Grew(min01, 4));
	// That game's own next bed took beds back (3 met), then KeepWorkshopObjectives completed it again (4): look again.
	CHECK(!met.Grew(min01, 3));
	CHECK(met.Grew(min01, 4));
	// Each quest its own count.
	CHECK(met.Grew(dlc04, 1));
	CHECK(!met.Grew(min01, 4));
	// A later session looks afresh (a session that joined with some met already looks once).
	met.Clear();
	CHECK(met.Grew(min01, 4));
}
