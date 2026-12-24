// What the server takes of a quest's progress from a game (common/StageAuthority.h): the stages no game in play reports
// and those only the host's game reports, judged by the session's plugin table. The server's side, end to end, is in
// tests/ServerStageAuthorityTests.cpp.

#include "Test.h"

#include "StageAuthority.h"

#include "game/PlacedSceneRules.h"
#include "game/ScriptDoors.h"

#include <initializer_list>
#include <string>
#include <vector>

namespace
{
	using StageAuthority::Refusal;
	using StageRules::File;

	// A load order as a hello lists it: the game's own files, a story mod, then two light plugins.
	const std::vector<std::string> ORDER{ "Fallout4.esm", "DLCRobot.esm", "DLCworkshop01.esm", "DLCCoast.esm", "DLCworkshop02.esm", "DLCworkshop03.esm",
		"DLCNukaWorld.esm", "SomeStoryMod.esp", std::string(Protocol::LIGHT_PLUGINS), "ccBGSFO4001-PipBoy(Black).esl", "LightStory.esl" };

	StageAuthority::Quest Of(File a_file, std::uint32_t a_local)
	{
		return { std::string(StageRules::FileName(a_file)), a_local };
	}

	constexpr std::uint32_t MQ104 = 0x01F25E;           // Unlikely Valentine: its 210 starts MQ105
	constexpr std::uint32_t DN084 = 0x06D646;           // the Brotherhood at Mass Fusion: its 1 to 6 are quickstarts
	constexpr std::uint32_t FIGHT = 0x043822;           // DLCCoast.esm DLC03MQ02Fight: its 5 is a quickstart
	constexpr std::uint32_t RAID = 0x00DB37;            // DLCNukaWorld.esm DLC04RaidWipeOut (QuestFilter::PER_GAME)
	constexpr std::uint32_t MIN_RECRUIT = 0x11B36E;     // MinRecruit00, a Minutemen job (RadiantRules)
	constexpr std::uint32_t GOODNEIGHBOR08 = 0x15DE65;  // FFGoodneighbor08: its 25, 200, 300 and 1000 run on the host's timer
	constexpr std::uint32_t ATTACK = 0x0A1412;          // MinRadiantOwned01, Preston's "raiders attack a settlement"
	constexpr std::uint32_t COAST_ATTACK = 0x00EB4C;    // DLCCoast.esm DLC03WorkshopRadiantOwned01
}

TEST("stage authority: a quest's plugin is named by the session's table, the light ones too; with no table at all, 00 is Fallout4.esm and nothing else is named")
{
	const auto table = FormIds::Table::Of(ORDER);
	const auto coast = StageAuthority::QuestOf(table, 0x03043822);
	CHECK(coast.plugin == "DLCCoast.esm");
	CHECK(coast.local == 0x043822);
	CHECK(StageAuthority::QuestOf(table, 0x07000801).plugin == "SomeStoryMod.esp");
	const auto light = StageAuthority::QuestOf(table, 0xFE001802);
	CHECK(light.plugin == "LightStory.esl");
	CHECK(light.local == 0x802);
	CHECK(StageAuthority::QuestOf(table, 0x2A000801).plugin.empty());  // a place the table has no plugin at
	CHECK(StageAuthority::QuestOf(table, 0xFF000801).plugin.empty());  // made at runtime: nobody's plugin's

	const FormIds::Table none;
	CHECK(StageAuthority::QuestOf(none, 0x0001F25E).plugin == "Fallout4.esm");
	CHECK(StageAuthority::QuestOf(none, 0x0001F25E).local == MQ104);
	CHECK(StageAuthority::QuestOf(none, 0x03043822).plugin.empty());
	CHECK(StageAuthority::QuestOf(none, 0xFE000802).plugin.empty());
}

TEST("stage authority: the story's progress is taken from anyone, the host's game or a friend's, the game's own add-ons' too")
{
	CHECK(StageAuthority::Judge(Of(File::kFallout4, MQ104), 210, false) == Refusal::kNone);
	CHECK(StageAuthority::Judge(Of(File::kFallout4, MQ104), 210, true) == Refusal::kNone);
	CHECK(StageAuthority::Judge(Of(File::kCoast, FIGHT), 10, false) == Refusal::kNone);
	CHECK(StageAuthority::Judge(Of(File::kFallout4, DN084), 10, false) == Refusal::kNone);
	CHECK(StageAuthority::Judge({ "DLCworkshop01.esm", 0x000801 }, 10, false) == Refusal::kNone);  // an official file with no rows
	CHECK(StageAuthority::Judge({ "dlccoast.ESM", FIGHT }, 10, false) == Refusal::kNone);          // names in any case
	CHECK(StageAuthority::Judge({}, 10, false) == Refusal::kNone);  // the table names no plugin there: nothing to judge it by
}

TEST("stage authority: what no game in play reports is taken from nobody, the host's game included")
{
	for (const bool host : { false, true }) {
		CHECK(StageAuthority::Judge({ "SomeStoryMod.esp", 0x000801 }, 10, host) == Refusal::kNotOfficial);
		CHECK(StageAuthority::Judge(Of(File::kFallout4, DN084), 1, host) == Refusal::kQuickstart);
		CHECK(StageAuthority::Judge(Of(File::kCoast, FIGHT), 5, host) == Refusal::kQuickstart);
		CHECK(StageAuthority::Judge(Of(File::kFallout4, StageRules::DIALOGUE_VAULT111), 40, host) == Refusal::kOpening);
		CHECK(StageAuthority::Judge(Of(File::kFallout4, StageRules::MQ102), 5, host) == Refusal::kOpening);
		CHECK(StageAuthority::Judge(Of(File::kNukaWorld, RAID), 20, host) == Refusal::kPerGame);
		CHECK(StageAuthority::Judge(Of(File::kFallout4, MIN_RECRUIT), 100, host) == Refusal::kRadiant);
	}
	// MQ102 from its 10 (out of the vault) on is the story's.
	CHECK(StageAuthority::Judge(Of(File::kFallout4, StageRules::MQ102), StageRules::MQ102_OUT_OF_THE_VAULT, false) == Refusal::kNone);
	CHECK(!StageAuthority::Why(Refusal::kQuickstart).empty());
}

TEST("stage authority: a timer's stages are taken from the host's game alone, its shutdown stage too; the quest's other stages from anyone")
{
	for (const std::uint16_t stage : std::initializer_list<std::uint16_t>{ 25, 200, 300, 1000 }) {
		CHECK(StageAuthority::Judge(Of(File::kFallout4, GOODNEIGHBOR08), stage, false) == Refusal::kHostTimer);
		CHECK(StageAuthority::Judge(Of(File::kFallout4, GOODNEIGHBOR08), stage, true) == Refusal::kNone);
	}
	CHECK(StageAuthority::Judge(Of(File::kFallout4, GOODNEIGHBOR08), 10, false) == Refusal::kNone);
	CHECK(StageAuthority::Judge(Of(File::kFallout4, GOODNEIGHBOR08), 20, false) == Refusal::kNone);
}

TEST("stage authority: a session file's stages are kept on a load but for what no game reports; a timer's stays, its reporter unknown")
{
	CHECK(StageAuthority::KeptOnLoad(Of(File::kFallout4, MQ104), 210));
	CHECK(StageAuthority::KeptOnLoad(Of(File::kFallout4, GOODNEIGHBOR08), 1000));
	CHECK(!StageAuthority::KeptOnLoad(Of(File::kFallout4, DN084), 2));
	CHECK(!StageAuthority::KeptOnLoad(Of(File::kFallout4, StageRules::DIALOGUE_VAULT111), 95));
	CHECK(!StageAuthority::KeptOnLoad({ "SomeStoryMod.esp", 0x000801 }, 10));
	CHECK(StageAuthority::KeptOnLoad({}, 10));
}

TEST("stage authority: a settlement attack's run is the host's game's to share and its stages are of the host's run; every other run is anyone's")
{
	CHECK(StageAuthority::IsAttack(Of(File::kFallout4, ATTACK)));
	CHECK(StageAuthority::IsAttack(Of(File::kCoast, COAST_ATTACK)));
	CHECK(!StageAuthority::IsAttack(Of(File::kFallout4, MIN_RECRUIT)));
	CHECK(!StageAuthority::IsAttack({}));

	CHECK(StageAuthority::TakesRadiantStart(Of(File::kFallout4, ATTACK), true));
	CHECK(!StageAuthority::TakesRadiantStart(Of(File::kFallout4, ATTACK), false));
	CHECK(StageAuthority::TakesRadiantStart(Of(File::kFallout4, MIN_RECRUIT), false));

	constexpr std::uint32_t host = 1;
	CHECK(StageAuthority::TakesRadiantStage(Of(File::kFallout4, ATTACK), host, host));  // the host's run, from anyone following it
	CHECK(!StageAuthority::TakesRadiantStage(Of(File::kFallout4, ATTACK), 2, host));    // a friend's own attack: theirs alone
	CHECK(!StageAuthority::TakesRadiantStage(Of(File::kFallout4, ATTACK), 2, 0));       // a dedicated server: nobody shares one
	CHECK(StageAuthority::TakesRadiantStage(Of(File::kFallout4, MIN_RECRUIT), 2, host));
	CHECK(StageAuthority::TakesRadiantStage(Of(File::kFallout4, MIN_RECRUIT), 2, 0));
}

// Each stage a game in play reports goes through, from a friend's game: a refusal here would leave everyone else's story
// behind theirs. The stages below are those the shared quests' special paths report or need, each from its own table.
TEST("stage authority: every stage a game's own paths report is taken from a friend: a script door's, a town scene's, a mirror's timer, a lock and its release, a memory's, a carried stage")
{
	for (const auto& door : ScriptDoors::DOORS) {
		CHECK(StageAuthority::Judge({ std::string(door.file), door.quest }, door.stage, false) == Refusal::kNone);
	}
	for (const auto& event : PlacedSceneRules::EVENTS) {
		const auto quest = Of(static_cast<File>(event.file), event.quest);
		for (const auto& claim : event.claims) {
			CHECK(StageAuthority::Judge(quest, claim.prereq, false) == Refusal::kNone);
			CHECK(StageAuthority::Judge(quest, claim.stage, false) == Refusal::kNone);
		}
		for (const auto stage : event.ends) {
			CHECK(StageAuthority::Judge(quest, stage, false) == Refusal::kNone);
		}
		CHECK(StageAuthority::Judge(quest, event.shutdown, false) == Refusal::kNone);
		CHECK(StageAuthority::Judge(quest, event.released, false) == Refusal::kNone);
	}
	for (const auto& timer : StageRules::MIRROR_TIMERS) {
		CHECK(StageAuthority::Judge(Of(static_cast<File>(timer.file), timer.quest), timer.after, false) == Refusal::kNone);
		CHECK(StageAuthority::Judge(Of(static_cast<File>(timer.file), timer.quest), timer.sets, false) == Refusal::kNone);
	}
	for (const auto& lock : StageRules::LOCKS) {
		CHECK(StageAuthority::Judge(Of(static_cast<File>(lock.file), lock.quest), lock.stage, false) == Refusal::kNone);
		CHECK(StageAuthority::Judge(Of(static_cast<File>(lock.file), lock.releaseQuest), lock.releaseStage, false) == Refusal::kNone);
	}
	for (const auto& solo : StageRules::SOLO) {
		CHECK(StageAuthority::Judge(Of(static_cast<File>(solo.file), solo.quest), solo.stage, false) == Refusal::kNone);
	}
	for (const auto& carried : StageRules::CARRIES) {
		CHECK(StageAuthority::Judge(Of(static_cast<File>(carried.file), carried.quest), carried.stage, false) == Refusal::kNone);
	}
	for (const auto& price : StageRules::PRICES) {
		CHECK(StageAuthority::Judge(Of(static_cast<File>(price.file), price.quest), price.stage, false) == Refusal::kNone);
	}
}

// The other way round: each developer's quickstart is refused from everyone, and no row the games share by is one.
TEST("stage authority: every developer's quickstart row is refused from the host's game and a friend's alike")
{
	std::size_t quickstarts = 0;
	for (const auto& rule : StageRules::RULES) {
		if ((rule.flags & StageRules::kDebug) == 0) {
			continue;
		}
		++quickstarts;
		const auto quest = Of(static_cast<File>(rule.file), rule.quest);
		CHECK(StageAuthority::Judge(quest, rule.stage, false) != Refusal::kNone);
		CHECK(StageAuthority::Judge(quest, rule.stage, true) != Refusal::kNone);
	}
	CHECK(quickstarts > 200);
}
