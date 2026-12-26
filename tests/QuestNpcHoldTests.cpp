// An NPC whose quest moved it on in one game while the stage still waits in another (MS09's Edward Deegan). First that the
// late game does not offer to run its old copy (QuestNpcHold, as NpcSync::Scan uses it ahead of NpcClaims::Book::Offer),
// then what puts a copy back that an older session pulled away (QuestPutBack over the generated QuestPlacements).

#include "Test.h"

#include "game/NpcClaims.h"
#include "game/NpcPlace.h"
#include "game/QuestNpcHold.h"
#include "game/QuestPlacements.h"
#include "game/QuestPutBack.h"
#include "game/StageRules.h"

#include <algorithm>
#include <iterator>
#include <optional>

using namespace std::chrono_literals;

namespace
{
	using QuestNpcHold::Cause;
	using QuestNpcHold::Say;
	using QuestPutBack::Judge;
	using QuestPutBack::Why;
	using Clock = QuestNpcHold::Clock;

	constexpr std::uint32_t MS09 = 0x00022A00;
	constexpr std::uint32_t EDWARD = 0x00047EC1;
	constexpr std::uint32_t CABOT_HOUSE = 0x0003A317;
	constexpr std::uint32_t PARSONS = 0x0005C257;
	constexpr std::uint32_t US = 2;
	constexpr auto          SCAN = 250ms;  // NpcSync's scan interval

	const Cause WAITS{ MS09, 750, true };

	// NpcSync::Scan for one loaded NPC nobody runs: the hold, then the offer.
	struct Scanner
	{
		QuestNpcHold::Book hold;
		NpcClaims::Book    claims;
		int                held = 0, gaveUp = 0;

		bool Offers(const std::optional<Cause>& a_cause, Clock::time_point a_now)
		{
			hold.Keep([&](std::uint32_t) { return a_cause.has_value(); });
			if (a_cause) {
				const auto answer = hold.Ask(EDWARD, a_cause, a_now);
				held += answer.say == Say::kHeld;
				gaveUp += answer.say == Say::kGaveUp;
				if (answer.hold) {
					return false;
				}
			}
			return claims.Offer(EDWARD, 0, US, false, true, a_now).has_value();
		}
	};

	// The row's NPC, left in Cabot House with 750 done and the quest at Parsons.
	QuestPutBack::Facts Pulled()
	{
		QuestPutBack::Facts facts;
		facts.running = facts.placed = facts.usable = facts.whereKnown = true;
		facts.cell = CABOT_HOUSE;
		facts.markerCell = PARSONS;
		return facts;
	}
}

TEST("quest npc hold: nobody's NPC is not offered for while a stage of its quest waits, and is at once when it is set")
{
	const auto t0 = Clock::now();
	Scanner    game;
	for (auto now = t0; now < t0 + 40s; now += SCAN) {
		CHECK(!game.Offers(WAITS, now));
	}
	CHECK(game.held == 1);  // said once
	CHECK(game.gaveUp == 0);
	CHECK(game.Offers(std::nullopt, t0 + 40s));
}

TEST("quest npc hold: a conversation that goes on holds it for the limit only, said once, and offers go on from there")
{
	const auto t0 = Clock::now();
	Scanner    game;
	Clock::time_point offered{};
	for (auto now = t0; now < t0 + 10min && offered == Clock::time_point{}; now += SCAN) {
		if (game.Offers(WAITS, now)) {
			offered = now;
		}
	}
	CHECK(offered - t0 == QuestNpcHold::LIMIT);
	CHECK(game.gaveUp == 1);
	// Let go again while the same stage still waits: no second hold.
	CHECK(game.hold.Ask(EDWARD, WAITS, offered + 1min).hold == false);
	CHECK(game.gaveUp == 1);
	// That stage is set, and a later one waits: a hold of its own.
	game.hold.Keep([](std::uint32_t) { return false; });
	CHECK(game.hold.Size() == 0);
	CHECK(game.hold.Ask(EDWARD, Cause{ MS09, 1050, false }, offered + 2min).hold);
}

TEST("quest npc hold: an NPC of no waiting shared quest is offered for as before")
{
	const auto t0 = Clock::now();
	Scanner    game;
	CHECK(game.Offers(std::nullopt, t0));  // QuestSync::WaitedNpcs names shared quests' NPCs alone
	CHECK(game.hold.Size() == 0);
}

TEST("quest npc hold: time a friend ran it, or it was not loaded, does not count towards the limit")
{
	const auto         t0 = Clock::now();
	QuestNpcHold::Book book;
	CHECK(book.Ask(EDWARD, WAITS, t0).hold);
	CHECK(book.Ask(EDWARD, WAITS, t0 + 2min).hold);
	CHECK(book.Ask(EDWARD, WAITS, t0 + 2min + 4s).hold);
}

TEST("quest npc hold: what it keeps from happening, the late copy's place taken for the NPC's by a player past the stage")
{
	// The host, past 750, walks into Cabot House, where a late friend's game runs Edward. Theirs of the host stands at Parsons.
	const NpcPlace::Spot friends{ CABOT_HOUSE, 0, 100.0f, 0.0f, 0.0f };
	const NpcPlace::Ours ours{ .exists = true, .at = { PARSONS, 0, 500.0f, 0.0f, 0.0f } };
	const NpcPlace::Spot host{ CABOT_HOUSE, 0, 300.0f, 0.0f, 0.0f };
	CHECK(NpcPlace::Decide(friends, ours, host, true) == NpcPlace::Why::kMove);  // so no late game may run him
	// A third player elsewhere keeps their own copy where it is.
	CHECK(NpcPlace::Decide(friends, ours, { 0, 0x3C, 0.0f, 0.0f, 0.0f }, true) != NpcPlace::Why::kMove);
}

TEST("quest put back: a restrained NPC pulled into another cell is moved once for each load, after the settle time")
{
	const auto         t0 = Clock::now();
	QuestPutBack::Book book;
	const auto         why = Judge(Pulled());
	REQUIRE(why == Why::kMisplaced);
	CHECK(!book.Look(EDWARD, why, t0));
	CHECK(!book.Look(EDWARD, why, t0 + 8s));
	CHECK(book.Look(EDWARD, why, t0 + 10s));
	CHECK(!book.Look(EDWARD, why, t0 + 5min));  // still there (or pulled again): not twice
	book.Loaded();
	CHECK(!book.Look(EDWARD, why, t0 + 6min));
	CHECK(book.Look(EDWARD, why, t0 + 6min + 10s));
}

TEST("quest put back: anything that holds the NPC starts the settle time again")
{
	const auto         t0 = Clock::now();
	QuestPutBack::Book book;
	CHECK(!book.Look(EDWARD, Why::kMisplaced, t0));
	CHECK(!book.Look(EDWARD, Why::kSeen, t0 + 6s));
	CHECK(!book.Look(EDWARD, Why::kMisplaced, t0 + 12s));
	CHECK(book.Look(EDWARD, Why::kMisplaced, t0 + 22s));
}

TEST("quest put back: never one dead, busy, run, seen, in place, or whose quest has not come to it or has gone on")
{
	const auto with = [](auto&& a_change) {
		auto facts = Pulled();
		a_change(facts);
		return Judge(facts);
	};
	using Facts = QuestPutBack::Facts;
	CHECK(with([](Facts& f) { f.running = false; }) == Why::kNotNow);
	CHECK(with([](Facts& f) { f.placed = false; }) == Why::kNotNow);
	CHECK(with([](Facts& f) { f.goneOn = true; }) == Why::kNotNow);
	CHECK(with([](Facts& f) { f.usable = false; }) == Why::kUnusable);
	CHECK(with([](Facts& f) { f.whereKnown = false; }) == Why::kUnusable);
	CHECK(with([](Facts& f) { f.markerCell = 0; }) == Why::kUnusable);
	CHECK(with([](Facts& f) { f.cell = PARSONS; }) == Why::kInPlace);
	CHECK(with([](Facts& f) { f.run = true; }) == Why::kBusy);
	CHECK(with([](Facts& f) { f.companion = true; }) == Why::kBusy);
	CHECK(with([](Facts& f) { f.talking = true; }) == Why::kBusy);
	CHECK(with([](Facts& f) { f.inScene = true; }) == Why::kBusy);
	CHECK(with([](Facts& f) { f.fighting = true; }) == Why::kBusy);
	CHECK(with([](Facts& f) { f.seen = true; }) == Why::kSeen);
}

TEST("quest placements: the table the scan wrote has MS09's Edward, put in Parsons by 750 until 1050 (tools/questscan.ps1 -Placements)")
{
	static_assert(std::size(QuestPlacements::ROWS) == QuestPlacements::SCANNED, "QuestPlacements.h was changed by hand: run tools/questscan.ps1 -Placements");
	const auto row = std::ranges::find_if(QuestPlacements::ROWS, [](const QuestPlacements::Row& a_row) { return a_row.file == 0 && a_row.quest == MS09 && a_row.stage == 750; });
	REQUIRE(row != QuestPlacements::ROWS.end());
	CHECK(row->alias == 0);
	CHECK(row->marker == 0x055C7A);
	CHECK(row->cell == PARSONS);
	CHECK(row->ends[0] == 1050);
	// Kent Connolly, taken to Milton General by MS04's 950. Its 1303 frees him, and a stage nothing sets (2) is no end.
	const auto kent = std::ranges::find_if(QuestPlacements::ROWS, [](const QuestPlacements::Row& a_row) { return a_row.file == 0 && a_row.quest == 0x027556; });
	REQUIRE(kent != QuestPlacements::ROWS.end());
	CHECK(kent->stage == 950);
	CHECK(kent->ends[0] == 1303);
	for (const auto& each : QuestPlacements::ROWS) {
		CHECK(each.ends[0] > each.stage);
		CHECK(each.cell != 0);
	}
}

namespace
{
	using QuestPutBack::KeepsApart;
	using QuestPutBack::LetsGo;
	using QuestPutBack::Side;

	constexpr std::uint32_t COMMONWEALTH = 0x0000003C;

	NpcPlace::Spot In(std::uint32_t a_cell) { return { a_cell, a_cell ? 0 : COMMONWEALTH, 100.0f, 0.0f, 0.0f }; }

	// Whether our copy, unloaded in a_ours, is moved to the runner's in a_theirs (NpcSync::CopyFor), our player in a_player.
	bool Moves(Side a_side, std::uint32_t a_ours, std::uint32_t a_theirs, std::uint32_t a_player)
	{
		return NpcPlace::Decide(In(a_theirs), { .exists = true, .at = In(a_ours) }, In(a_player), true) == NpcPlace::Why::kMove &&
		       !KeepsApart(a_side, a_theirs, PARSONS);
	}
}

TEST("quest put back: the host ahead of a friend who runs the NPC keeps its own at the marker")
{
	const auto host = QuestPutBack::SideOf(true, true, false, false);
	REQUIRE(host == Side::kPlaced);
	CHECK(Moves(Side::kNone, PARSONS, CABOT_HOUSE, CABOT_HOUSE));  // the bug, with no such rule
	CHECK(!Moves(host, PARSONS, CABOT_HOUSE, CABOT_HOUSE));
	// The friend's stage waits, then is set: their copy goes to the marker by their own script, and their game lets it go.
	const auto late = QuestPutBack::SideOf(true, false, true, false);
	REQUIRE(late == Side::kWaits);
	CHECK(!LetsGo(late, CABOT_HOUSE, PARSONS, CABOT_HOUSE, false));  // not before the script has moved it
	const auto caughtUp = QuestPutBack::SideOf(true, true, false, false);
	CHECK(!LetsGo(caughtUp, CABOT_HOUSE, PARSONS, CABOT_HOUSE, false));  // set, the script still on its way
	CHECK(LetsGo(caughtUp, PARSONS, PARSONS, CABOT_HOUSE, false));
	CHECK(!LetsGo(caughtUp, PARSONS, PARSONS, CABOT_HOUSE, true));  // busy with their player
	CHECK(!LetsGo(caughtUp, PARSONS, PARSONS, PARSONS, false));     // beside it: theirs to run
}

TEST("quest put back: a friend ahead of the host, who runs the NPC, keeps theirs at the marker, and the host's is moved by its own script")
{
	const auto host = QuestPutBack::SideOf(true, false, true, false);
	CHECK(!Moves(Side::kPlaced, PARSONS, CABOT_HOUSE, CABOT_HOUSE));  // the friend's game, the host running its late copy
	CHECK(!Moves(host, CABOT_HOUSE, PARSONS, PARSONS));               // the host's, the friend's game running the one at Parsons
	CHECK(Moves(Side::kPlaced, CABOT_HOUSE, PARSONS, PARSONS));       // both past it: one left behind follows the one at the marker
}

TEST("quest put back: a third player far away is not moved for, and keeps theirs at the marker when they come")
{
	CHECK(!Moves(Side::kPlaced, PARSONS, CABOT_HOUSE, 0));
	CHECK(!Moves(Side::kPlaced, PARSONS, CABOT_HOUSE, PARSONS));
	CHECK(!Moves(Side::kPlaced, PARSONS, CABOT_HOUSE, CABOT_HOUSE));
}

TEST("quest put back: once the quest has gone on past the stage, or does not run, copies follow their runner as any other")
{
	for (const auto side : { QuestPutBack::SideOf(true, true, false, true), QuestPutBack::SideOf(false, true, false, false), QuestPutBack::SideOf(true, false, false, false) }) {
		CHECK(side == Side::kNone);
		CHECK(Moves(side, PARSONS, CABOT_HOUSE, CABOT_HOUSE));
		CHECK(!LetsGo(side, PARSONS, PARSONS, CABOT_HOUSE, false));
	}
}
