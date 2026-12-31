#include "Test.h"

#include "../bot/QuestArgs.h"

// F4MPBot's quest stage flags (bot/QuestArgs.h): the bot does a quest's steps one after another, as the third player of a
// rig plan.

using namespace std::chrono_literals;

TEST("quest args: a stage is a quest in hex and a stage in decimal")
{
	const auto stage = QuestArgs::ParseStage("00022A02:410");
	CHECK(stage && stage->quest == 0x00022A02 && stage->stage == 410);
	CHECK(stage && stage->playerId == 0);  // told live, not as done earlier
	const auto prefixed = QuestArgs::ParseStage("0x22a02:0");
	CHECK(prefixed && prefixed->quest == 0x00022A02 && prefixed->stage == 0);
	CHECK(QuestArgs::ParseStage("06000803:65535").has_value());
	CHECK(!QuestArgs::ParseStage(""));
	CHECK(!QuestArgs::ParseStage("00022A02"));
	CHECK(!QuestArgs::ParseStage("00022A02:"));
	CHECK(!QuestArgs::ParseStage(":410"));
	CHECK(!QuestArgs::ParseStage("0:410"));
	CHECK(!QuestArgs::ParseStage("00022A02:65536"));  // past what a stage holds
	CHECK(!QuestArgs::ParseStage("00022A02:-1"));
	CHECK(!QuestArgs::ParseStage("00022A02:410,310"));
	CHECK(!QuestArgs::ParseStage("MS11:410"));
	CHECK(!QuestArgs::ParseStage("100022A02:410"));
}

TEST("quest args: a gap is seconds, a part of one too")
{
	CHECK(QuestArgs::ParseGap("8") == 8.0);
	CHECK(QuestArgs::ParseGap("0.5") == 0.5);
	CHECK(QuestArgs::ParseGap("0") == 0.0);
	CHECK(!QuestArgs::ParseGap(""));
	CHECK(!QuestArgs::ParseGap("-1"));
	CHECK(!QuestArgs::ParseGap("5s"));
	CHECK(!QuestArgs::ParseGap("nan"));
	CHECK(!QuestArgs::ParseGap("3601"));
}

TEST("quest args: the stages go in the order given, a gap apart, and again after a rejoin")
{
	const QuestArgs::Clock::time_point start{ 100s };
	QuestArgs::Schedule                schedule;
	CHECK(!schedule.Take(start));  // no --quest at all
	schedule.Add(*QuestArgs::ParseStage("00022A02:410"));
	schedule.Add(*QuestArgs::ParseStage("00022A02:310"));  // the lower one after the higher one: never sorted
	schedule.SetGap(8.0);
	schedule.Begin(start);
	const auto first = schedule.Take(start);
	CHECK(first && first->stage == 410);
	CHECK(!schedule.Take(start));
	CHECK(!schedule.Take(start + 7900ms));
	const auto second = schedule.Take(start + 8s);
	CHECK(second && second->stage == 310);
	CHECK(!schedule.Take(start + 60s));  // once each
	schedule.Begin(start + 90s);
	const auto again = schedule.Take(start + 90s);
	CHECK(again && again->stage == 410);
}

TEST("quest args: five seconds between two stages unless a gap is given")
{
	const QuestArgs::Clock::time_point start{ 100s };
	QuestArgs::Schedule                schedule;
	schedule.Add(*QuestArgs::ParseStage("00022A02:410"));
	schedule.Add(*QuestArgs::ParseStage("00022A02:510"));
	schedule.Begin(start);
	CHECK(schedule.Take(start).has_value());
	CHECK(!schedule.Take(start + 4900ms));
	CHECK(schedule.Take(start + 5s).has_value());
}
