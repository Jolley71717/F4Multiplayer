#include "Test.h"

#include "FormTranslate.h"
#include "SourceTree.h"
#include "StoryBook.h"
#include "StoryPlanner.h"
#include "game/OverRows.h"
#include "StoryWire.h"
#include "game/RideRules.h"
#include "game/StoryRules.h"

#include <filesystem>
#include <limits>
#include <map>
#include <numeric>
#include <string>
#include <vector>

// The stories of quest mods, shared (docs/MOD-QUEST-SHARING.md): the plan the host makes, what the server takes, and how a
// friend's game goes along. The quests and scripts here are made up.

namespace
{
	using namespace std::chrono_literals;
	using namespace StoryRules;
	using Protocol::StoryMove;
	using Protocol::StoryQuest;
	using Protocol::StoryStage;
	using Protocol::StoryTalk;
	using Protocol::StoryStep;
	using QuestFacts::Form;

	const Clock::time_point T0{ std::chrono::hours{ 1 } };

	// ---- the plan ------------------------------------------------------------------------------------------------------

	struct World
	{
		std::vector<StoryPlanner::Quest>                                         quests;
		std::vector<StoryPlanner::Talk>                                          talks;
		std::vector<StoryPlanner::Rules>                                         rules;
		std::map<std::pair<Form, int>, QuestClassifier::Verdict> verdicts;

		void Rule(std::string_view a_plugin, std::string_view a_lines, std::vector<std::string> a_masters = {})
		{
			const auto file = CoopRules::Parse(std::string{ "coop-rules 1\ngame fallout4\nplugin \"" } + std::string{ a_plugin } + "\"\n" + std::string{ a_lines }, "fallout4", a_plugin,
				StoryPlanner::SUPPORTED);
			CHECK(!file.refused);
			CHECK(file.mistakeCount == 0);
			rules.push_back({ std::string{ a_plugin }, std::move(a_masters), "the test's file", file.rules });
		}

		StoryPlanner::Plan Make() const
		{
			return StoryPlanner::Make({ &quests, &talks, &rules,
				[&](Form f, std::uint16_t s) {
					const auto it = verdicts.find({ f, s });
					return it == verdicts.end() ? QuestClassifier::Verdict{} : it->second;
				},
				[](const CoopRules::Record& r, std::string_view) -> std::optional<Form> { return r.editorId == "Gone" ? std::nullopt : std::optional<Form>{ r.local.value_or(0x05000F00) }; },
				[](Form f) { return std::format("Big.esm {:06X}", f & 0xFFFFFF); },
				[](std::string_view p, std::uint32_t l) { return p == "Big.esm" ? std::optional<Form>{ 0x05000000 | l } : std::nullopt; } });
		}
	};

	World Big()
	{
		World w;
		w.quests = {
			{ 0x0001F25E, "Fallout4.esm", 0x01F25E, "MQ104", true, false, { 10, 20 }, 1 },
			{ 0x05000800, "Big.esm", 0x800, "BG_Main01", true, false, { 0, 10, 20, 30, 40, 50 }, 2 },
			{ 0x05000801, "Big.esm", 0x801, "BG_Radio", false, false, { 10 }, 3 },
			{ 0x06000800, "Patch.esp", 0x800, "PA_Side", false, false, { 10 }, 4 },
		};
		w.verdicts[{ 0x05000800, 10 }].moves = "MoveTo";
		w.verdicts[{ 0x05000800, 10 }].travels = "MoveTo";
		w.verdicts[{ 0x05000800, 10 }].wait = 35;
		w.verdicts[{ 0x05000800, 20 }].moves = "DisablePlayerControls";
		w.verdicts[{ 0x05000800, 30 }].hostileChain = "SetEnemy X";
		w.verdicts[{ 0x05000800, 30 }].hostile = { { 0x05000A00, QuestClassifier::HostileCall::kSetEnemy, QuestClassifier::HostileHow::kProperty, true } };
		w.verdicts[{ 0x05000800, 40 }].unknown = true;
		w.verdicts[{ 0x05000800, 40 }].why = "a script that could not be read";
		w.talks = {
			{ 0x05000B00, 0x05000800, {}, false, "BG_Scene", "MoveTo" },
			{ 0x05000C00, 0x05000800, { 0x05000B00 }, true, "", "FastTravel" },
			{ 0x05000C01, 0x05000800, {}, true, "", std::nullopt },
		};
		return w;
	}

	const StoryStage* At(const StoryQuest& a_quest, std::uint16_t a_stage)
	{
		const auto it = std::ranges::find(a_quest.stages, a_stage, &StoryStage::stage);
		return it == a_quest.stages.end() ? nullptr : &*it;
	}

	bool Noted(const StoryPlanner::Plan& a_plan, std::string_view a_text)
	{
		return std::ranges::any_of(a_plan.notes, [&](const std::string& n) { return n.find(a_text) != std::string::npos; });
	}
}

TEST("story plan: a mod's story is shared with what each stage, scene and line needs, and never a quest of the hand rows' masters")
{
	const auto plan = Big().Make();
	REQUIRE(plan.quests.size() == 1);
	const auto& q = plan.quests[0];
	CHECK(q.quest == 0x05000800 && q.fingerprint == 2 && q.index == 0 && q.count == 1);
	REQUIRE(q.stages.size() == 4);  // 0 and 50 need nothing and are not listed
	CHECK(At(q, 10)->flags == StoryStage::kMoves && At(q, 10)->waits == 35);
	CHECK(At(q, 20)->flags == StoryStage::kTakes);
	CHECK(At(q, 30)->flags == StoryStage::kHostile && At(q, 30)->factions == std::vector<std::uint32_t>{ 0x05000A00 });
	CHECK(At(q, 40)->flags == StoryStage::kUnreadable);
	CHECK(Noted(plan, "stage 40 can't be read in full"));
	CHECK(q.talks.size() == 2);
}

TEST("story plan: a stage that damages a workbench's own pieces is the host's game's, with the objectives the others see")
{
	auto w = Big();
	w.verdicts[{ 0x05000800, 50 }].breaks = "DamageObject on a workbench's own piece";
	w.verdicts[{ 0x05000800, 50 }].objectives = { { 5, true }, { 6, false }, { 70000, false } };
	w.verdicts[{ 0x05000800, 50 }].untold = { 8 };
	const auto plan = w.Make();
	REQUIRE(plan.quests.size() == 1);
	const auto* fifty = At(plan.quests[0], 50);
	REQUIRE(fifty);  // listed, though it needs no other care
	CHECK(fifty->hostsBench);
	const std::vector<Protocol::StoryObjective> told{ { 5, true }, { 6, false } };
	CHECK(fifty->objectives == told);
	CHECK(Noted(plan, "only the host's game runs it, and the others aren't told of the objectives 70000 8"));
	CHECK(!At(plan.quests[0], 10)->hostsBench);
}

TEST("story plan: what is shared today stays as it is, with the setting on or off")
{
	auto w = Big();
	w.quests[1].today = true;   // an official add-on's quest of a shared type
	w.quests[0].story = true;   // and the masters' never, even where the rule would take them
	CHECK(w.Make().quests.empty());
	w.Rule("Big.esm", "BG_Main01 * share\nBG_Main01 10 no-move\n");
	const auto plan = w.Make();
	CHECK(Noted(plan, "is shared already"));
	REQUIRE(plan.quests.size() == 1);  // only what its file says of the one stage, laid over what is shared
	CHECK((plan.quests[0].flags & StoryQuest::kOverRows) && plan.quests[0].stages.size() == 1 && plan.quests[0].stages[0].stage == 10);
	for (const auto master : { "Fallout4.esm", "DLCCoast.esm", "DLCRobot.esm", "DLCNukaWorld.esm", "fallout4.ESM" }) {
		CHECK(!StoryBook::MayHold(master));
	}
	CHECK(StoryBook::MayHold("DLCworkshop03.esm"));
}

TEST("story plan: a rules file shares, keeps back, and says what moves; what takes a guard away is said")
{
	auto w = Big();
	w.Rule("Big.esm", R"(BG_Radio * share
BG_Main01 10 no-move # only a door bar
BG_Main01 20 everyone-moves warn=5
BG_Main01 30 not-hostile
BG_Main01 40 only-doer
BG_Main01 50 own-choice
BG_Main01 0 hostile faction=0x000A01
BG_Main01 line:0x000C00 no-move
BG_Main01 line:0x000C01 everyone-moves warn=0
BG_Main01 * any-order
BG_Main01 77 no-move
BG_None * share
)");
	const auto plan = w.Make();
	REQUIRE(plan.quests.size() == 2);
	const auto& q = plan.quests[0];
	CHECK(q.flags == StoryQuest::kAnyOrder);
	CHECK(At(q, 10)->flags == 0 && At(q, 10)->waits == 35);
	CHECK(At(q, 20)->flags == StoryStage::kMoves && At(q, 20)->warn == 5);
	CHECK(!At(q, 30));
	CHECK(At(q, 40)->flags == StoryStage::kOnlyDoer);  // the file says what it is: no longer "can't be read"
	CHECK(At(q, 50)->flags == StoryStage::kOwnChoice);
	CHECK(At(q, 0)->factions == std::vector<std::uint32_t>{ 0xA01 });
	REQUIRE(q.talks.size() == 3);
	CHECK(q.talks[0].form == 0x05000B00 && !q.talks[0].stays);
	CHECK(q.talks[1].form == 0x05000C00 && q.talks[1].stays);
	CHECK(q.talks[2].form == 0x05000C01 && q.talks[2].warn == 0 && !q.talks[2].stays);
	CHECK(Noted(plan, "stage 10: the test's file line 5: no-move (only a door bar)"));
	CHECK(Noted(plan, "stage 30: the test's file line 7: not-hostile"));
	CHECK(Noted(plan, "run nothing of it"));
	CHECK(Noted(plan, "no such stage"));
	CHECK(Noted(plan, "no such quest"));
	CHECK(plan.quests[1].quest == 0x05000801);
}

TEST("story plan: share on a stage that moves keeps its warning, dont-share keeps the quest out, a scene's rule covers its lines")
{
	auto w = Big();
	w.Rule("Big.esm", "BG_Main01 10 share\nBG_Main01 scene:BG_Scene no-move\n");
	const auto kept = w.Make();
	CHECK(At(kept.quests.at(0), 10)->flags == StoryStage::kMoves);
	// listed as ones that stay: a scene or line that isn't listed counts as it plays
	REQUIRE(!kept.quests[0].talks.empty());
	CHECK(std::ranges::all_of(kept.quests[0].talks, &StoryTalk::stays));
	CHECK(kept.quests[0].TalkOf(0x05000B00).stays);
	CHECK(!kept.quests[0].TalkOf(0x05000B77).stays && kept.quests[0].TalkOf(0x05000B77).warn == 10);
	auto out = Big();
	out.Rule("Big.esm", "BG_Main01 * dont-share\n");
	CHECK(out.Make().quests.empty());
}

TEST("story plan: a rule on a scene or line the game hasn't loaded yet holds by its ID, and says so when it can't")
{
	auto w = Big();
	w.talks.clear();  // what a host sees whose quest's scenes come with its start
	w.Rule("Big.esm", "BG_Main01 scene:0x000B00 no-move\nBG_Main01 line:0x000C01 everyone-moves warn=0\nBG_Main01 scene:BG_Scene no-move\n");
	const auto  plan = w.Make();
	const auto& q = plan.quests.at(0);
	REQUIRE(q.talks.size() == 2);
	CHECK(q.TalkOf(0x05000B00).stays);
	CHECK(!q.TalkOf(0x05000C01).stays && q.TalkOf(0x05000C01).warn == 0 && q.TalkOf(0x05000C01).line);
	CHECK(Noted(plan, "name it by its ID"));
	auto all = Big();
	all.talks.clear();
	all.Rule("Big.esm", "BG_Main01 * no-move\nBG_Main01 scene:0x000B00 everyone-moves\n");
	const auto still = all.Make().quests.at(0);
	CHECK(still.TalkOf(0x05000B01).stays);   // no scene of it, whichever the game loads later
	CHECK(!still.TalkOf(0x05000B00).stays);  // but the one named
}

TEST("story plan: another plugin's rules are laid over, if it has the quest's as a master; the base game's quests take none")
{
	auto w = Big();
	w.Rule("Patch.esp", "Big.esm:BG_Main01 10 no-move\nFallout4.esm:MQ104 10 dont-share\nOther.esm:X 10 share\n", { "Fallout4.esm", "Big.esm" });
	w.Rule("Big.esm", "BG_Main01 10 everyone-moves\n");  // read later, still under the patch's
	const auto plan = w.Make();
	REQUIRE(plan.quests.size() == 1);
	CHECK(At(plan.quests[0], 10)->flags == 0);
	CHECK(Noted(plan, "laid over Big.esm's quest BG_Main01"));
	CHECK(Noted(plan, "MQ104 isn't shared by its stages"));
	CHECK(Noted(plan, "no master"));
}

TEST("over rows: a mod's file is laid over our rows of a base game quest, stage by stage, and what keeps a guard says so")
{
	// Everything has a name here: g++ 14 crashed on this test with its lists and lambdas written in the calls.
	const std::vector<std::uint16_t> none, startUps{ 240 }, stages{ 10, 200, 240 };
	// CZ 200 and 240 turn a faction on the player by our rows
	const auto world = [&](std::string_view a_plugin, std::string_view a_lines) {
		World w = Big();
		StoryPlanner::Quest cz{ 0x0002074B, "Fallout4.esm", 0x02074B, "CZ", false, true, stages, 0 };
		w.quests[0] = cz;
		w.Rule(a_plugin, a_lines, { "Fallout4.esm" });
		return w.Make();
	};
	const auto plain = world("Big.esm", "");
	CHECK(plain.quests.size() == 1 && plain.laidBy.empty());  // our rows stay as they are without a file

	const auto  plan = world("Big.esm", "Fallout4.esm:CZ 200 not-hostile\nFallout4.esm:CZ 10 everyone-moves warn=5\n");
	const auto  it = std::ranges::find(plan.quests, 0x0002074Bu, &StoryQuest::quest);
	REQUIRE(it != plan.quests.end());
	CHECK((it->flags & StoryQuest::kOverRows) && it->fingerprint == 0 && it->picks.empty());
	CHECK(it->stages.size() == 2 && !At(*it, 240));
	CHECK(At(*it, 200)->flags == StoryStage::kCalm);
	CHECK(At(*it, 10)->flags == StoryStage::kMoves && At(*it, 10)->warn == 5);
	CHECK(Noted(plan, "stage 200") && Noted(plan, "waits for nobody"));
	const auto& by = plan.laidBy.at(0x0002074B);
	CHECK(by.size() == 1 && by.contains("Big.esm"));

	// The whole quest left to each player, but for one stage: no stage of it is set in a friend's game, listed or not.
	const auto own = world("Big.esm", "Fallout4.esm:CZ * dont-share\nFallout4.esm:CZ 200 not-hostile\nFallout4.esm:CZ 10 share\n");
	const auto ownIt = std::ranges::find(own.quests, 0x0002074Bu, &StoryQuest::quest);
	REQUIRE(ownIt != own.quests.end());
	CHECK((ownIt->flags & StoryQuest::kOwn) && ownIt->stages.size() == 1 && At(*ownIt, 10));
	CHECK(Noted(own, "CZ is each player's own"));
	const StoryRules::Situation      here{};
	const std::vector<std::uint16_t> unlisted{ 200, 240, 999 };
	for (const auto stage : unlisted) {
		const auto care = StoryRules::CareOf(*ownIt, stage);
		REQUIRE(care.has_value());
		CHECK(StoryRules::Judge(*care, here) == StoryRules::Verdict::kOwn);
	}
	CHECK(!(StoryRules::CareOf(*ownIt, 10)->flags & StoryStage::kOwnChoice));
	const auto alone = world("Big.esm", "Fallout4.esm:CZ * own-choice\n");
	CHECK(alone.quests.size() == 2);  // with nothing else said of it
	CHECK(world("Big.esm", "Fallout4.esm:CZ * share\n").quests.size() == 1);  // shared already
	// One that gives back the controls another quest takes stays shared, whoever's game made the plan.
	CHECK(!OverRows::NoOwn(StageRules::File::kFallout4, 0x0B1752, std::nullopt).empty());
	CHECK(!OverRows::NoOwn(StageRules::File::kFallout4, 0x0B1752, std::uint16_t{ 1200 }).empty());
	CHECK(OverRows::NoOwn(StageRules::File::kFallout4, 0x0B26BC, std::nullopt).empty());
	StoryQuest gives{ 1, 0, 1, 0x000B1752 };
	gives.flags = StoryQuest::kOverRows | StoryQuest::kOwn;
	StoryStage kept1200;
	kept1200.stage = 1200;
	kept1200.flags = StoryStage::kOwnChoice;
	gives.stages.push_back(kept1200);
	StoryBook checks;
	CHECK(checks.Take(gives, "Fallout4.esm", true) == StoryBook::Took::kYes);
	REQUIRE(checks.Quests().size() == 1);
	CHECK(!(checks.Quests().front().flags & StoryQuest::kOwn) && checks.Quests().front().stages.empty());

	using StageRules::File;
	CHECK(!StageRules::HostileRows(File::kFallout4, 0x02074B, 200, none).empty());
	const auto calm = OverRows::For(File::kFallout4, 0x02074B, 200, none, *it);
	CHECK(calm.hostile.empty() && calm.care);
	const auto kept = OverRows::For(File::kFallout4, 0x02074B, 240, none, *it);
	CHECK(kept.hostile.size() == StageRules::HostileRows(File::kFallout4, 0x02074B, 240, none).size() && !kept.care);
	CHECK(OverRows::For(File::kFallout4, 0x02074B, 200, startUps, *it).hostile.size() == kept.hostile.size());  // a start-up stage's own guard stays

	// The base game's own file says nothing of our rows; a mod left out takes what it lays over with it.
	CHECK(Noted(world("Fallout4.esm", "CZ 200 not-hostile\n"), "go by this mod's own rows"));
	const std::vector<std::string> out{ "big.esm" };
	const auto                     plugin = [](Form f) { return f >> 24 ? std::string{ "Big.esm" } : std::string{ "Fallout4.esm" }; };
	const auto                     left = StoryPlanner::LeaveOut(plan.quests, out, plugin, plan.laidBy);
	CHECK(left.quests.empty());

	StoryBook book;
	auto      sent = *it;
	sent.plan = 1;
	sent.index = 0;
	sent.count = 1;
	CHECK(book.Take(sent, "Fallout4.esm", true) == StoryBook::Took::kYes);
	CHECK(book.Quests().front().stages == sent.stages);

	// Whoever's game made it, a stage no rules file may touch is asked about again as it comes: one not left out by the maker is.
	const auto quickstart = std::ranges::find_if(StageRules::RULES, [](const auto& r) { return static_cast<File>(r.file) == File::kFallout4 && (r.flags & StageRules::kDebug); });
	REQUIRE(quickstart != std::ranges::end(StageRules::RULES));
	StoryQuest sly{ 2, 0, 1, quickstart->quest };
	sly.flags = StoryQuest::kOverRows;
	StoryStage calmed;
	calmed.stage = quickstart->stage;
	calmed.flags = StoryStage::kCalm;
	sly.stages.push_back(calmed);
	StoryBook asked;
	asked.Offer(5);
	REQUIRE(asked.Ask(std::chrono::steady_clock::time_point{}) == 5u);
	CHECK(asked.Take(sly, "Fallout4.esm", false, 5) == StoryBook::Took::kYes);
	REQUIRE(asked.Quests().size() == 1);
	CHECK(asked.Quests().front().stages.empty());
	const StoryQuest last{ 2, 1, 1 };
	CHECK(asked.Take(last, "", false, 5) == StoryBook::Took::kYes);
	CHECK(asked.Take(sly, "Fallout4.esm", false, 5) == StoryBook::Took::kNotHost);  // that was the one
}

TEST("over rows: every row of ours that pays, starts a memory, takes the controls or is a quickstart keeps its stage, and share lifts only the payment and the story")
{
	std::size_t pays = 0, moves = 0;
	for (const auto& row : StageRules::RULES) {
		const auto file = static_cast<StageRules::File>(row.file);
		const bool fixed = (row.flags & StageRules::kDebug) || StageRules::FindSolo(file, row.quest, row.stage) || StageRules::FindLock(file, row.quest, row.stage) ||
		                   StageRules::IsEach(file, row.quest, row.stage);
		const bool lifts = !fixed && (row.flags & (StageRules::kPays | StageRules::kStory));
		CHECK(OverRows::Refuses(file, row.quest, row.stage, true).empty() == !fixed);
		CHECK(OverRows::Refuses(file, row.quest, row.stage, false).empty() == (!fixed && !lifts));
		pays += lifts;
		if (fixed || !(row.flags & StageRules::kMoves)) {
			continue;
		}
		++moves;
		StoryQuest over{ 1, 0, 1, row.quest };
		over.flags = StoryQuest::kOverRows;
		over.stages = { { row.stage, 0, 10, row.wait } };  // no-move
		CHECK(!(OverRows::For(file, row.quest, row.stage, {}, over).rule->flags & (StageRules::kMoves | StageRules::kBridge)));
		over.stages[0].flags = StoryStage::kRowMoves;
		CHECK(OverRows::For(file, row.quest, row.stage, {}, over).rule->flags & StageRules::kMoves);
	}
	CHECK(pays > 0 && moves > 0);
}

// ---- the server ----------------------------------------------------------------------------------------------------------

TEST("story book: only the host's plan, in order, never a master's quest; it lets that quest's stages through and no others")
{
	using Took = StoryBook::Took;
	StoryBook  book;
	const auto quest = [](std::uint16_t a_index, std::uint16_t a_count, std::uint32_t a_form, std::uint32_t a_plan = 1) {
		StoryQuest q{ a_plan, a_index, a_count, a_form };
		q.talks = { { 0x05000B00, false, 10 } };
		return q;
	};
	const StageAuthority::Quest big{ "Big.esm", 0x800 };
	CHECK(book.Judge(0x05000800, big, 10, true) == StageAuthority::Refusal::kNotOfficial);
	CHECK(book.Take(quest(0, 2, 0x05000800), "Big.esm", false) == Took::kNotHost);
	CHECK(book.Take(quest(0, 1, 0x0001F25E), "Fallout4.esm", true) == Took::kHandRows);
	CHECK(book.Take(quest(0, 1, 0x0001F25E), "", true) == Took::kHandRows);
	CHECK(book.Take(quest(1, 2, 0x05000800), "Big.esm", true) == Took::kOrder);
	CHECK(book.Take(quest(0, 2, 0x05000800), "Big.esm", true) == Took::kYes);
	CHECK(book.Take(quest(1, 2, 0x05000801), "DLCworkshop03.esm", true) == Took::kYes);
	CHECK(book.Judge(0x05000800, big, 10, false) == StageAuthority::Refusal::kNone);
	CHECK(book.Judge(0x05000900, big, 10, false) == StageAuthority::Refusal::kNotOfficial);
	CHECK(book.TakesMove(StoryMove{ 0, 1, StoryStep::kBegun, 0x05000800, 0x05000B00 }));
	// not in the list: the host's game may not have had it in memory when it made the plan
	CHECK(book.TakesMove(StoryMove{ 0, 1, StoryStep::kBegun, 0x05000800, 0x05000B01 }));
	CHECK(!book.TakesMove(StoryMove{ 0, 1, StoryStep::kBegun, 0x05000900, 0x05000B00 }));  // no quest of the plan
	auto still = quest(0, 1, 0x05000800);
	still.talks = { { 0x05000B02, false, 10, true } };
	StoryBook ruled;
	CHECK(ruled.Take(still, "Big.esm", true) == Took::kYes);
	CHECK(!ruled.TakesMove(StoryMove{ 0, 1, StoryStep::kBegun, 0x05000800, 0x05000B02 }));
	CHECK(ruled.TakesMove(StoryMove{ 0, 1, StoryStep::kBegun, 0x05000800, 0x05000B03 }));
	CHECK(book.ForJoiner().size() == 2);  // the end hasn't come yet
	CHECK(book.Take(StoryQuest{ 1, 1, 2 }, "", true) == Took::kOrder);
	CHECK(book.Take(StoryQuest{ 1, 2, 2 }, "", true) == Took::kYes);
	REQUIRE(book.ForJoiner().size() == 3);
	CHECK(book.ForJoiner().back().IsEnd() && book.ForJoiner().back().index == 2 && book.ForJoiner().back().plan == 1);
	CHECK(book.Take(StoryQuest{ 2 }, "", true) == Took::kYes);
	CHECK(book.Quests().empty());
	// what the masters' stages are refused for is the same with a plan and without one
	const StageAuthority::Quest vault{ "Fallout4.esm", 0x01ED86 };
	for (int stage = 0; stage < 2000; ++stage) {
		CHECK(book.Judge(0x0001ED86, vault, static_cast<std::uint16_t>(stage), false) == StageAuthority::Judge(vault, static_cast<std::uint16_t>(stage), false));
	}
}

TEST("story wire: what no plan or move can hold is refused")
{
	using MT = Protocol::MessageType;
	const auto stage = [](std::uint16_t a_stage) { return StoryStage{ a_stage }; };
	StoryQuest good{ 1, 0, 1, 0x05000800 };
	good.stages = { stage(10), stage(20) };
	CHECK(Protocol::DecodeStoryQuest(Protocol::Encode(good, MT::kStoryPlan)) == good);
	auto bad = [&](auto a_change) {
		auto q = good;
		a_change(q);
		CHECK(!Protocol::DecodeStoryQuest(Protocol::Encode(q, MT::kStoryPlan)));
	};
	const StoryQuest end{ 1, 3, 3 };
	CHECK(Protocol::DecodeStoryQuest(Protocol::Encode(end, MT::kStoryPlan)) == end);
	CHECK(!Protocol::DecodeStoryQuest(Protocol::Encode(StoryQuest{ 1, 2, 3 }, MT::kStoryPlan)));
	bad([](StoryQuest& q) { q.index = 1; });
	bad([](StoryQuest& q) { q.count = 0; });
	bad([](StoryQuest& q) { q.count = Protocol::MAX_STORY_QUESTS + 1; });
	bad([](StoryQuest& q) { q.quest = 0; });
	bad([](StoryQuest& q) { q.flags = 32; });
	bad([](StoryQuest& q) { q.flags = StoryQuest::kOwn; });  // only over our rows
	bad([](StoryQuest& q) { q.flags = StoryQuest::kOverRows | StoryQuest::kRepeats; });
	bad([](StoryQuest& q) { q.flags = StoryQuest::kOverRows; q.picks = { { 1, true } }; });
	bad([](StoryQuest& q) { q.stages[1].stage = 10; });
	bad([](StoryQuest& q) { q.stages[1].flags = StoryStage::kRowMoves; });  // only over our rows
	bad([](StoryQuest& q) { q.stages[1].flags = StoryStage::kCalm; });
	auto over = good;
	over.flags = StoryQuest::kOverRows;
	over.stages[1].flags = StoryStage::kRowMoves | StoryStage::kCalm;
	CHECK(Protocol::DecodeStoryQuest(Protocol::Encode(over, MT::kStoryPlan)) == over);
	over.flags |= StoryQuest::kOwn;
	CHECK(Protocol::DecodeStoryQuest(Protocol::Encode(over, MT::kStoryPlan)) == over);
	auto bench = good;
	bench.stages[1].hostsBench = true;
	CHECK(Protocol::DecodeStoryQuest(Protocol::Encode(bench, MT::kStoryPlan)) == bench);
	bench.stages[1].objectives = { { 5, true }, { 6, false } };
	CHECK(Protocol::DecodeStoryQuest(Protocol::Encode(bench, MT::kStoryPlan)) == bench);
	bad([](StoryQuest& q) { q.stages[1].objectives = { { 5, true } }; });  // of a stage everyone runs
	{
		// the last stage's two bytes, ahead of the empty lists of talks (2), picks, starts (1 each) and goals (2)
		auto       packet = Protocol::Encode(bench, MT::kStoryPlan);
		const auto more = packet.size() - 6 - 2 * 3 - 2;
		REQUIRE(packet[more] == 1 && packet[more + 1] == 2);
		packet[more] = 3;  // a bit no version has
		CHECK(!Protocol::DecodeStoryQuest(packet));
		packet[more] = 1;
		packet[more + 1] = static_cast<std::uint8_t>(Protocol::MAX_STORY_OBJECTIVES + 1);
		packet.insert(packet.begin() + static_cast<std::ptrdiff_t>(more) + 2, 3 * (Protocol::MAX_STORY_OBJECTIVES - 1), 0);  // all of them there, one too many
		CHECK(!Protocol::DecodeStoryQuest(packet));
	}
	auto goals = good;
	goals.goals = { { 10, 3, Protocol::StoryGoal::kNone, true }, { 10, 4, Protocol::StoryGoal::kNone, false }, { 15, 5, 40, false, { 20, 40 } }, { 20, Protocol::StoryGoal::kNone, 50, true } };
	CHECK(Protocol::DecodeStoryQuest(Protocol::Encode(goals, MT::kStoryPlan)) == goals);
	bad([](StoryQuest& q) { q.goals = { { 10, 4, Protocol::StoryGoal::kNone, true }, { 10, 3, Protocol::StoryGoal::kNone, true } }; });  // out of order
	bad([](StoryQuest& q) { q.goals = { { 10, 4, Protocol::StoryGoal::kNone, true }, { 10, 4, Protocol::StoryGoal::kNone, true } }; });  // twice
	bad([](StoryQuest& q) { q.goals = { { 10 } }; });                                                                                    // open until nothing
	bad([](StoryQuest& q) { q.goals = { { 10, Protocol::StoryGoal::kNone, 50, false } }; });
	bad([](StoryQuest& q) { q.goals = { { 10, 4, 50, true } }; });   // a count's goes by its objective alone
	bad([](StoryQuest& q) { q.goals = { { 10, 4, 10, false, { 10 } } }; });  // never done late
	bad([](StoryQuest& q) { q.goals = { { 10, 4, 50, false } }; });          // late, and after nothing
	bad([](StoryQuest& q) { q.goals = { { 10, 4, 50, false, { 60 } } }; });
	bad([](StoryQuest& q) { q.goals = { { 10, 4, 50, false, { 40, 40 } } }; });
	bad([](StoryQuest& q) { q.goals = { { 10, 4, 50, false, { 40, 30 } } }; });
	bad([](StoryQuest& q) { q.goals = { { 10, 4, 50, false, { 10, 50 } } }; });
	bad([](StoryQuest& q) { q.goals = { { 10, 4, Protocol::StoryGoal::kNone, true, { 40 } } }; });
	bad([](StoryQuest& q) {  // more in all than a plan holds
		std::vector<std::uint16_t> many(200);
		std::iota(many.begin(), many.end(), std::uint16_t{ 100 });  // not std::ranges::iota: Apple's libc++ lacks it
		for (std::uint16_t objective = 0; objective < 6; ++objective) {
			q.goals.push_back({ 10, objective, 500, false, many });
		}
	});
	bad([](StoryQuest& q) { q.flags = StoryQuest::kOverRows; q.goals = { { 10, 4, Protocol::StoryGoal::kNone, true } }; });
	bad([](StoryQuest& q) { q.stages[1].warn = 31; });
	bad([](StoryQuest& q) { q.talks = { {} }; });
	const StoryMove landed{ 1, 1, StoryStep::kLanded, 5, 6, 0x3C, 0, 1.0f, 2.0f, 3.0f };
	const auto      badMove = [&](auto a_change) {
		auto m = landed;
		a_change(m);
		CHECK(!Protocol::DecodeStoryMove(Protocol::Encode(m, MT::kStoryMove)));
	};
	CHECK(Protocol::DecodeStoryMove(Protocol::Encode(landed, MT::kStoryMove)) == landed);
	badMove([](StoryMove& m) { m.cell = 0; });
	badMove([](StoryMove& m) { m.x = std::numeric_limits<float>::quiet_NaN(); });
	badMove([](StoryMove& m) { m.z = 2.0e7f; });
	badMove([](StoryMove& m) { m.source = 0; });
	badMove([](StoryMove& m) { m.step = StoryStep::kCount; });
	badMove([](StoryMove& m) { m.stage = 50; });              // a scene has no stage
	badMove([](StoryMove& m) { m.step = StoryStep::kRuns; });  // ... and isn't waited for before its move
	badMove([](StoryMove& m) { m.source = m.quest; });        // a stage lands nowhere: each game's own copy makes the move
	const StoryMove runs{ 1, 1, StoryStep::kRuns, 5, 5, 0, 0, 0.0f, 0.0f, 0.0f, 50 };
	CHECK(Protocol::DecodeStoryMove(Protocol::Encode(runs, MT::kStoryMove)) == runs);
}

// ---- a stage ---------------------------------------------------------------------------------------------------------------

TEST("story rules: a stage that moves the player is warned of, then set, wherever they are, and never skipped")
{
	const StoryStage moves{ 10, StoryStage::kMoves, 10 };
	Situation        far{ .live = true };
	CHECK(Judge(moves, far) == Verdict::kWarn);
	far.warned = 9s;
	CHECK(Judge(moves, far) == Verdict::kWaits);
	far.warned = 10s;
	CHECK(Judge(moves, far) == Verdict::kSet);
	Situation near{ .live = true, .nearDoer = true, .warned = 3s };
	CHECK(Judge(moves, near) == Verdict::kSet);
	// whatever is in the way is waited for, before the warning, so that the warning's seconds are theirs to use
	for (const auto hold : { Hold::kOpening, Hold::kLoading, Hold::kDown, Hold::kMemory, Hold::kTalking, Hold::kFlying, Hold::kMenu, Hold::kSeated }) {
		CHECK(Judge(moves, Situation{ .live = true, .hold = hold }) == Verdict::kWaits);
		CHECK(Judge(moves, Situation{ .live = true, .hold = hold, .warned = 20s }) == Verdict::kWaits);
	}
	// caught up: set without the move where the calls can be left out, else as a live one
	CHECK(Judge(moves, Situation{ .callsLeftOut = true }) == Verdict::kSetStaying);
	// One the host's game couldn't read may do any of it: as it is when live, kept off the player when caught up.
	const StoryStage unread{ .stage = 90, .flags = StoryStage::kUnreadable };
	CHECK(Judge(unread, { .live = true, .callsLeftOut = true }) == Verdict::kSet);
	CHECK(Judge(unread, { .callsLeftOut = true }) == Verdict::kSetStaying);
	CHECK(Judge(unread, {}) == Verdict::kSet);
	CHECK(Judge(moves, Situation{}) == Verdict::kWarn);
}

TEST("story rules: a live move held longer than a stage counts as live is still made, with its warning, and beside the doer still told as beside them")
{
	constexpr std::uint64_t KEY = 0x07000800ull << 16 | 20;
	constexpr auto          LIVE = 30s;  // StageRules::LIVE_FOR
	const StoryStage        moves{ 20, StoryStage::kMoves, 10 };
	for (const auto held : { 5s, 29s, 31s, 600s }) {
		LiveStages                           live;
		Clock::time_point                    now{ 1h };
		const auto                           came = now;
		std::optional<Clock::time_point>     warnedAt;
		std::optional<Verdict>               set;
		bool                                 waits = true;
		live.Came(KEY, 3, now);
		for (; now < came + held + 60s && !set; now += 1s) {
			live.Age(now, LIVE, [&](std::uint64_t a_key) { return a_key == KEY && waits; });
			Situation here{ .live = live.Find(KEY) != nullptr, .callsLeftOut = true };
			here.hold = now < came + held ? Hold::kSeated : Hold::kNone;
			if (warnedAt) {
				here.warned = now - *warnedAt;
			}
			const auto verdict = Judge(moves, here);
			if (verdict == Verdict::kWarn) {
				warnedAt = now;
			} else if (verdict != Verdict::kWaits) {
				set = verdict;
			}
		}
		CHECK(warnedAt && *warnedAt == came + held);
		CHECK(set == Verdict::kSet);  // not kSetStaying: they were told they're taken along
		REQUIRE(live.Find(KEY));
		CHECK(live.Find(KEY)->playerId == 3);
		// Set: it ages as any other, and the same stage caught up later is history.
		waits = false;
		live.Age(came + held + 60s, LIVE, [&](std::uint64_t) { return waits; });
		CHECK(!live.Find(KEY));
	}
}

TEST("story rules: a catch-up tells of the quests it couldn't read in full in one line, once it is through")
{
	Unread unread;
	CHECK(!unread.Due(false, T0));
	for (std::uint32_t k = 0; k < 95; ++k) {
		unread.Add(0x07000800 + k % 12, T0 + 1s * k);
		CHECK(!unread.Due(true, T0 + 1s * k));
	}
	CHECK(!unread.Due(true, T0 + 200s));  // stages still wait
	CHECK(unread.Due(false, T0 + 201s) == 12u);
	unread.Add(0x07000900, T0 + 202s);
	CHECK(!unread.Due(false, T0 + 900s));  // once
	unread.Clear();
	unread.Add(0x07000900, T0 + 1000s);
	CHECK(!unread.Due(true, T0 + 1299s));
	CHECK(unread.Due(true, T0 + 1300s) == 1u);  // one held stage doesn't hold it for good
}

TEST("story rules: a load, a talk, a chair and the like hold a move; a fight and Survival don't")
{
	CHECK(HoldOf({}) == Hold::kNone);  // no field for them at all
	CHECK(HoldOf({ .talking = true, .menu = true }) == Hold::kTalking);
	CHECK(HoldOf({ .opening = true, .talking = true }) == Hold::kOpening);
	CHECK(HoldOf({ .seated = true }) == Hold::kSeated);
	CHECK(HoldOf({ .menu = true }) == Hold::kMenu);
	// Another quest's flight is what they are told of, not its scene or its seat, and it holds past the seat's 30 s.
	CHECK(HoldOf({ .flies = true, .scene = true, .seated = true, .menu = true }) == Hold::kFlying);
	CHECK(HoldOf({ .flies = true, .scene = true, .hangs = true }) == Hold::kFlying);
	CHECK(HoldOf({ .talking = true, .flies = true }) == Hold::kTalking);
	CHECK(HoldOf({ .down = true, .flies = true }) == Hold::kDown);
	CHECK(HoldOf({ .loading = true, .flies = true }) == Hold::kLoading);
	CHECK(HoldOf({ .memory = true, .talking = true }) == Hold::kMemory);
	CHECK(HoldOf({ .down = true, .memory = true }) == Hold::kDown);
	CHECK(HoldOf({ .loading = true, .down = true, .memory = true, .talking = true, .seated = true, .menu = true }) == Hold::kLoading);
	CHECK(HoldText(Hold::kLoading).empty());  // the loading screen says so itself
	// where the game is asked: neither a fight nor Survival's thirst and hunger is among it
	const auto code = SourceTree::CodeOnly(SourceTree::Read("src/game/StoryShare.cpp"));
	const auto from = code.find("StoryRules::Hold HoldNow("), to = code.find("void SayWaits(");
	REQUIRE(from != std::string::npos && to != std::string::npos && from < to);
	const auto asks = code.substr(from, to - from);
	CHECK(asks.contains("here.loading ="));
	CHECK(asks.contains("here.flies = ::Rides::OnOthersFlight(a_quest);"));
	for (const auto* never : { "InCombat", "Combat", "Survival", "Difficulty", "Hardcore" }) {
		CHECK(!asks.contains(never));
	}
	for (const auto hold : { Hold::kOpening, Hold::kDown, Hold::kMemory, Hold::kTalking, Hold::kFlying, Hold::kMenu, Hold::kSeated }) {
		CHECK(!HoldText(hold).empty());
	}
}

TEST("story rules: controls are taken from a player only beside the doer; a hostile stage waits, a rules file's own words hold")
{
	const StoryStage takes{ 10, StoryStage::kTakes };
	CHECK(Judge(takes, { .live = true, .nearDoer = true, .callsLeftOut = true }) == Verdict::kSet);
	CHECK(Judge(takes, { .live = true, .callsLeftOut = true }) == Verdict::kSetStaying);
	CHECK(Judge(takes, { .callsLeftOut = true }) == Verdict::kSetStaying);
	const StoryStage hostile{ 10, StoryStage::kHostile, 10, 0, { 1 } };
	CHECK(Judge(hostile, { .live = true, .factionNear = true }) == Verdict::kHostileWaits);
	CHECK(Judge(hostile, { .live = true, .nearDoer = true, .factionNear = true }) == Verdict::kSet);
	CHECK(Judge(hostile, { .live = true }) == Verdict::kSet);
	const StoryStage both{ 10, StoryStage::kHostile | StoryStage::kMoves, 10, 0, { 1 } };
	CHECK(Judge(both, { .factionNear = true, .callsLeftOut = true }) == Verdict::kHostileWaits);
	CHECK(Judge({ 10, StoryStage::kOnlyDoer }, {}) == Verdict::kMark);
	CHECK(Judge({ 10, StoryStage::kOwnChoice | StoryStage::kMoves }, { .live = true, .nearDoer = true }) == Verdict::kOwn);
	CHECK(Judge({ 10, StoryStage::kUnreadable }, {}) == Verdict::kSet);
}

TEST("story rules: a stage that damages a workbench's own pieces is marked done where another player's game hosts, and runs whole elsewhere")
{
	const StoryStage bench{ .stage = 600, .hostsBench = true, .objectives = { { 5, true } } };
	CHECK(Judge(bench, { .otherHosts = true, .live = true, .nearDoer = true }) == Verdict::kHostsBench);
	CHECK(Judge(bench, { .otherHosts = true }) == Verdict::kHostsBench);  // a joiner, long after
	CHECK(Judge(bench, { .live = true }) == Verdict::kSet);               // our game hosts, or nobody's does
	CHECK(Judge(StoryStage{ .stage = 600 }, { .otherHosts = true, .live = true }) == Verdict::kSet);
	CHECK(Judge(StoryStage{ .stage = 600, .flags = StoryStage::kOwnChoice, .hostsBench = true }, { .otherHosts = true }) == Verdict::kOwn);

	// a start-up stage's says nothing of the stage that starts the quest
	StoryQuest q;
	q.stages = { bench, { 700, StoryStage::kHostile, 10, 0, { 7 } } };
	const std::vector<std::uint16_t> start{ 600 };
	CHECK(!CareOf(q, 650, start)->hostsBench);
	CHECK(CareOf(q, 650, start)->objectives.empty());
	CHECK(!CareOf(q, 700, start)->hostsBench);
	CHECK(CareOf(q, 600, start)->hostsBench);
	CHECK(CareOf(q, 600, start)->objectives.size() == 1);
}

TEST("story rules: a stage that starts its quest is judged with the start-up stages the game runs first")
{
	StoryQuest q;
	q.stages = { { 0, StoryStage::kMoves | StoryStage::kOwnChoice, 15, 50, {} }, { 20, StoryStage::kHostile, 10, 0, { 7 } } };
	const std::vector<std::uint16_t> start{ 0 };
	CHECK(!CareOf(q, 30));
	CHECK(CareOf(q, 30, start)->flags == StoryStage::kMoves);
	CHECK(CareOf(q, 30, start)->warn == 15);
	const auto both = CareOf(q, 20, start);
	CHECK(both->flags == (StoryStage::kMoves | StoryStage::kHostile) && both->factions.size() == 1 && both->waits == 50 && both->stage == 20);
	CHECK(CareOf(q, 0, start)->flags == (StoryStage::kMoves | StoryStage::kOwnChoice));
	CHECK(RunsOn(StoryStage{ 1, 0, 10, 65535 }) == MAX_WAITS);
}

// ---- a scene's or a line's move --------------------------------------------------------------------------------------------

namespace
{
	StoryMove Move(std::uint32_t a_player, std::uint32_t a_serial, StoryStep a_step, std::uint32_t a_source = 0xB00, float a_x = 0.0f)
	{
		return { a_player, a_serial, a_step, 0x800, a_source, 0, a_step == StoryStep::kLanded ? 0x3Cu : 0u, a_x, 0.0f, 0.0f };
	}
	using Do = Followed::Do;
}

TEST("story move: the friend is warned as it begins and goes once the doer has landed and the warning is over")
{
	Followed f;
	CHECK(f.Heard(Move(2, 1, StoryStep::kBegun), 10, T0));
	CHECK(f.Poll(Hold::kNone, T0 + 20s).what == Do::kNothing);  // the doer is still on the way
	CHECK(!f.Heard(Move(2, 1, StoryStep::kLanded, 0xB00, 50.0f), 10, T0 + 21s));
	const auto step = f.Poll(Hold::kNone, T0 + 22s);
	CHECK(step.what == Do::kGo && step.move.x == 50.0f);
	CHECK(!f.Pending());
	// landed before the warning is over: the rest of it first
	Followed g;
	CHECK(g.Heard(Move(2, 1, StoryStep::kLanded), 10, T0));  // the begun never came: warned by the landing
	CHECK(g.Poll(Hold::kNone, T0 + 5s).what == Do::kNothing);
	CHECK(g.Poll(Hold::kNone, T0 + 10s).what == Do::kGo);
}

TEST("story move: what is in the way is waited for as long as it takes, and said once for each reason")
{
	for (const auto hold : { Hold::kOpening, Hold::kDown, Hold::kMemory, Hold::kTalking, Hold::kFlying, Hold::kMenu, Hold::kSeated }) {
		Followed f;
		f.Heard(Move(2, 1, StoryStep::kLanded), 0, T0);
		const auto first = f.Poll(hold, T0 + 1s);
		CHECK(first.what == Do::kWait && first.hold == hold);
		CHECK(f.Poll(hold, T0 + 2s).what == Do::kNothing);
		CHECK(f.Poll(hold, T0 + 3h).what == Do::kNothing);
		CHECK(f.Pending());
		CHECK(f.Poll(Hold::kNone, T0 + 3h + 1s).what == Do::kGo);
	}
	Followed f;
	f.Heard(Move(2, 1, StoryStep::kLanded), 0, T0);
	CHECK(f.Poll(Hold::kLoading, T0 + 1s).what == Do::kNothing);  // the loading screen says so itself
	CHECK(f.Poll(Hold::kTalking, T0 + 2s).what == Do::kWait);
	CHECK(f.Poll(Hold::kDown, T0 + 3s).what == Do::kWait);
}

TEST("story move: several in a row end at the last place, with one warning")
{
	Followed f;
	CHECK(f.Heard(Move(2, 1, StoryStep::kBegun, 0xB00), 10, T0));
	CHECK(!f.Heard(Move(2, 1, StoryStep::kLanded, 0xB00, 1.0f), 10, T0 + 4s));
	CHECK(!f.Heard(Move(2, 2, StoryStep::kBegun, 0xB01), 10, T0 + 8s));  // off again before the friend went
	CHECK(f.Poll(Hold::kNone, T0 + 11s).what == Do::kNothing);
	CHECK(!f.Heard(Move(2, 1, StoryStep::kLanded, 0xB00, 1.0f), 10, T0 + 12s));  // the older landing, late
	CHECK(f.Poll(Hold::kNone, T0 + 12s).what == Do::kNothing);
	f.Heard(Move(2, 2, StoryStep::kLanded, 0xB01, 2.0f), 10, T0 + 15s);
	const auto step = f.Poll(Hold::kNone, T0 + 15s);
	CHECK(step.what == Do::kGo && step.move.x == 2.0f);
	CHECK(!f.Heard(Move(2, 3, StoryStep::kLanded, 0xB02, 3.0f), 10, T0 + 30s));  // soon after: no second warning
	CHECK(f.Poll(Hold::kNone, T0 + 30s).move.x == 3.0f);
}

TEST("story move: two friends in the scene at once are one move for a third, to whichever lands first")
{
	Followed f;
	CHECK(f.Heard(Move(2, 1, StoryStep::kBegun), 10, T0));
	CHECK(!f.Heard(Move(3, 7, StoryStep::kBegun), 10, T0 + 1s));   // no second warning
	CHECK(!f.Heard(Move(3, 7, StoryStep::kLanded, 0xB00, 3.0f), 10, T0 + 5s));
	CHECK(!f.Heard(Move(2, 1, StoryStep::kLanded, 0xB00, 2.0f), 10, T0 + 6s));
	const auto step = f.Poll(Hold::kNone, T0 + 11s);
	CHECK(step.what == Do::kGo && step.move.x == 3.0f);
	CHECK(f.Poll(Hold::kNone, T0 + 12s).what == Do::kNothing);
	CHECK(!f.Pending());
	// the slower one lands after this player went: they stay where they are
	Followed g;
	g.Heard(Move(2, 1, StoryStep::kLanded, 0xB00, 2.0f), 0, T0);
	g.Heard(Move(3, 7, StoryStep::kBegun), 0, T0);
	CHECK(g.Poll(Hold::kNone, T0 + 1s).move.x == 2.0f);
	CHECK(!g.Heard(Move(3, 7, StoryStep::kLanded, 0xB00, 3.0f), 0, T0 + 4s));
	CHECK(!g.Pending());
	// but the same friend taken there again is a move of its own
	g.Heard(Move(2, 2, StoryStep::kLanded, 0xB00, 5.0f), 0, T0 + 8s);
	CHECK(g.Poll(Hold::kNone, T0 + 8s).move.x == 5.0f);
}

TEST("story move: of two friends in the scene, one who dies or leaves doesn't lose a third player the other's")
{
	for (const bool leaves : { true, false }) {
		Followed f;
		f.Heard(Move(2, 1, StoryStep::kBegun), 10, T0);
		f.Heard(Move(3, 7, StoryStep::kBegun), 10, T0 + 1s);
		if (leaves) {
			f.Left(2);
		} else {
			f.Heard(Move(2, 1, StoryStep::kEnded), 10, T0 + 2s);
		}
		CHECK(f.Poll(Hold::kNone, T0 + 3s).what == Do::kNothing);
		f.Heard(Move(3, 7, StoryStep::kLanded, 0xB00, 3.0f), 10, T0 + 5s);
		CHECK(f.Poll(Hold::kNone, T0 + 10s).move.x == 3.0f);
		// and with both gone it is off
		Followed g;
		g.Heard(Move(2, 1, StoryStep::kBegun), 10, T0);
		g.Heard(Move(3, 7, StoryStep::kBegun), 10, T0);
		g.Left(3);
		g.Left(2);
		CHECK(g.Poll(Hold::kNone, T0 + 1s).what == Do::kLost);
	}
}

TEST("story move: a doer who dies or leaves before landing takes nobody along; one who landed does")
{
	Followed f;
	f.Heard(Move(2, 1, StoryStep::kBegun), 10, T0);
	f.Heard(Move(2, 1, StoryStep::kEnded), 10, T0 + 1s);
	CHECK(f.Poll(Hold::kNone, T0 + 2s).what == Do::kLost);
	CHECK(!f.Pending());
	f.Heard(Move(2, 2, StoryStep::kBegun), 10, T0 + 100s);
	f.Left(3);
	CHECK(f.Poll(Hold::kNone, T0 + 101s).what == Do::kNothing);
	f.Left(2);
	CHECK(f.Poll(Hold::kNone, T0 + 102s).what == Do::kLost);
	f.Heard(Move(4, 1, StoryStep::kLanded), 0, T0 + 300s);
	f.Left(4);
	CHECK(f.Poll(Hold::kNone, T0 + 300s).what == Do::kGo);
	// one that never lands is let go of, in play time only
	Followed g;
	g.Heard(Move(2, 1, StoryStep::kBegun), 10, T0);
	CHECK(g.Poll(Hold::kMenu, T0 + 1h).what == Do::kNothing);
	CHECK(g.Poll(Hold::kNone, T0 + 1h + LANDS_WITHIN).what == Do::kLost);
}

TEST("story move: the same scene in both games is one move each, whichever game hears first, and an arrival sends none back")
{
	// This player's own game made it first: the friend's is the same one.
	Followed a;
	a.OwnCall(0xB00, T0);
	CHECK(!a.Heard(Move(2, 1, StoryStep::kBegun), 10, T0 + 1s));
	CHECK(!a.Heard(Move(2, 1, StoryStep::kLanded), 10, T0 + 5s));
	CHECK(!a.Pending());
	// The friend's came first, then this game's own: off.
	Followed b;
	b.Heard(Move(2, 1, StoryStep::kLanded), 10, T0);
	b.OwnCall(0xB00, T0 + 1s);
	CHECK(b.Poll(Hold::kNone, T0 + 30s).what == Do::kNothing);
	CHECK(!b.Pending());
	// Another source is another move, and so is the same one much later.
	CHECK(b.Heard(Move(2, 2, StoryStep::kBegun, 0xB01), 10, T0 + 2s));
	CHECK(!a.Heard(Move(2, 2, StoryStep::kBegun), 10, T0 + SAME_SOURCE - 1s));
	CHECK(a.Heard(Move(2, 3, StoryStep::kBegun), 10, T0 + SAME_SOURCE));
	// Going to the doer is no script's call: Own hears of none, so it says nothing however far the player jumped.
	Own own;
	CHECK(!own.Poll({ 0, 0x3C, 90000.0f }, true, false, T0));
}

TEST("story move: the doer's game says begun once, landed when they stand there, and ended when it took them nowhere")
{
	const Own::Place home{ 0x100, 0 }, there{ 0, 0x3C, 9000.0f };
	Own              own;
	const auto       begun = own.Called(0x800, 0xB00, home, T0, T0);
	REQUIRE(begun);
	CHECK(begun->step == StoryStep::kBegun && begun->serial == 1);
	CHECK(!own.Called(0x800, 0xB00, home, T0 + 1s, T0 + 1s));  // the fade, then the travel: one move
	CHECK(!own.Poll(home, true, false, T0 + 2s));
	CHECK(!own.Poll(there, false, false, T0 + 4s));  // the loading screen
	CHECK(!own.Poll(there, true, false, T0 + 5s));   // in the air, or just there
	const auto landed = own.Poll(there, true, false, T0 + 7s);
	REQUIRE(landed);
	CHECK(landed->step == StoryStep::kLanded && landed->serial == 1 && landed->worldspace == 0x3C && landed->x == 9000.0f);
	CHECK(!own.Going());
	// a second place before landing takes over
	own.Called(0x800, 0xB01, home, T0 + 20s, T0 + 20s);
	const auto second = own.Called(0x800, 0xB02, home, T0 + 21s, T0 + 21s);
	CHECK(second && second->serial == 3);
	CHECK(own.Poll(there, true, true, T0 + 22s)->step == StoryStep::kEnded);  // died on the way
	own.Called(0x800, 0xB00, home, T0 + 30s, T0 + 30s);
	CHECK(!own.Poll(home, true, false, T0 + 31s));
	CHECK(own.Poll({ 0x100, 0, 100.0f }, true, false, T0 + 45s)->step == StoryStep::kEnded);  // it took them nowhere
	// a long load is not the call's time
	own.Called(0x800, 0xB00, home, T0 + 60s, T0 + 60s);
	CHECK(!own.Poll(home, false, false, T0 + 200s));
	CHECK(!own.Poll(home, true, false, T0 + 201s));
}

TEST("story move: a call told only after the load it led to lands all the same, by where the player stood as it was made")
{
	// Seen with two games: no frame ran while Vault 81 loaded, so the call was told where the player stood by then.
	const Own::Place home{ 0, 0x3C, 9000.0f }, vault{ 0x2A728, 0 }, inn{ 0x1E5D, 0 };
	Own              own;
	REQUIRE(own.Called(0x800, 0xB00, home, T0, T0 + 40s));
	CHECK(!own.Poll(vault, true, false, T0 + 40s));  // just there
	const auto landed = own.Poll(vault, true, false, T0 + 42s);
	REQUIRE(landed);
	CHECK(landed->step == StoryStep::kLanded && landed->cell == 0x2A728);
	// the load isn't the time a call has to take them anywhere
	REQUIRE(own.Called(0x800, 0xB00, home, T0 + 100s, T0 + 140s));
	CHECK(!own.Poll(home, true, false, T0 + 140s));
	CHECK(!own.Poll(home, true, false, T0 + 150s));
	CHECK(own.Poll(home, true, false, T0 + 153s)->step == StoryStep::kEnded);
	// the same cell at another spot
	REQUIRE(own.Called(0x800, 0xB00, { 0x2A728, 0, 0.0f }, T0 + 200s, T0 + 210s));
	CHECK(!own.Poll({ 0x2A728, 0, 3000.0f }, true, false, T0 + 210s));
	CHECK(own.Poll({ 0x2A728, 0, 3000.0f }, true, false, T0 + 212s)->step == StoryStep::kLanded);
	// Two moves of two scenes, both told after the second load, the last of them within one place: from where the first began.
	REQUIRE(own.Called(0x800, 0xB00, home, T0 + 300s, T0 + 340s));
	const auto second = own.Called(0x800, 0xB01, inn, T0 + 320s, T0 + 340s);
	REQUIRE(second);
	CHECK(!own.Poll(inn, true, false, T0 + 340s));
	const auto last = own.Poll(inn, true, false, T0 + 342s);
	REQUIRE(last);
	CHECK(last->step == StoryStep::kLanded && last->serial == second->serial && last->cell == 0x1E5D);
}

TEST("story move: only a scene's or a line's own fragment is one's caller; a stage's, a trigger's, a timer's is not")
{
	CHECK(RootOf("Scene", "Fragment_End") == Root::kScene);
	CHECK(RootOf("scene", "fragment_Phase_02_Begin") == Root::kScene);
	CHECK(RootOf("TopicInfo", "Fragment_Begin") == Root::kLine);
	CHECK(RootOf("Quest", "Fragment_Stage_0010_Item_00") == Root::kStage);
	CHECK(RootOf("Quest", "OnTimer") == Root::kOther);
	CHECK(RootOf("ObjectReference", "OnTriggerEnter") == Root::kOther);
	CHECK(RootOf("Scene", "OnBegin") == Root::kOther);
	CHECK(RootOf("", "") == Root::kOther);
}

TEST("story move: a doer who is put in a vertibird lands where they get off, not where the bird was")
{
	const Own::Place home{ 0, 0x3C };
	Own              own;
	REQUIRE(own.Called(0x800, 0xB00, home, T0, T0));
	for (int s = 1; s < 240; ++s) {
		CHECK(!own.Poll({ 0, 0x3C, 1000.0f * static_cast<float>(s), 0.0f, 9000.0f }, false, false, T0 + seconds{ s }));  // carried: not steady
	}
	const Own::Place dock{ 0, 0x3C, 240000.0f };
	CHECK(!own.Poll(dock, true, false, T0 + 240s));
	const auto landed = own.Poll(dock, true, false, T0 + 242s);
	REQUIRE(landed);
	CHECK(landed->step == StoryStep::kLanded && landed->x == dock.x);
}

TEST("story move: a doer whose mission has them board as it moves them hasn't landed on the way into the seat")
{
	// The rig: the call, the bird 0.1 s later, in the seat only more than 2 s after that. interactingState: 1 getting in, 2 in it, 3 getting out.
	const Own::Place home{ 0, 0x3C }, spot{ 0, 0x3C, 900.0f };
	Own              own;
	REQUIRE(own.Called(0x800, 0x809, home, T0, T0));
	for (auto at = 100ms; at < 60s; at += 100ms) {
		const std::uint32_t interacting = at < 5s ? 1 : at < 58s ? 2 : 3;
		CHECK(!own.Poll(spot, !RideRules::Carries(interacting, true), false, T0 + at));
	}
	CHECK(!RideRules::Carries(0, true));   // out of it
	CHECK(!RideRules::Carries(2, false));  // a chair
	CHECK(!own.Poll(spot, true, false, T0 + 60s));
	const auto landed = own.Poll(spot, true, false, T0 + 62s);
	REQUIRE(landed);
	CHECK(landed->step == StoryStep::kLanded);
	CHECK(SourceTree::CodeOnly(SourceTree::Read("src/game/StoryShare.cpp")).contains("RideRules::Carries("));
}

TEST("story rules: a seat holds a move for half a minute, then the mission's move takes the player out of it")
{
	Seat seat;
	CHECK(!seat.Holds(false, T0));
	for (int s = 0; s < 29; ++s) {
		CHECK(seat.Holds(true, T0 + 1s + seconds{ s }));
	}
	CHECK(!seat.Holds(true, T0 + 31s));
	CHECK(!seat.Holds(true, T0 + 32s));
	CHECK(!seat.Holds(false, T0 + 33s));
	CHECK(seat.Holds(true, T0 + 34s));   // sat down again
	CHECK(seat.Holds(true, T0 + 90s));   // not asked in between: another time
}

TEST("co-op rules: every rules file we ship reads without a mistake, for the plugin it is named after")
{
	const auto good = [](const std::string& a_plugin, const std::string& a_text) {
		const auto file = CoopRules::Parse(a_text, "fallout4", a_plugin, StoryPlanner::SUPPORTED);
		return CoopRules::IsPluginName(a_plugin) && !file.refused && file.mistakeCount == 0 && !file.rules.empty();
	};
	const auto root = SourceTree::Root();
	REQUIRE(root);
	std::size_t files = 0;
	for (const auto& entry : std::filesystem::directory_iterator{ *root / "dist" / "CoopRules" }) {
		++files;
		if (entry.path().extension() == ".txt") {
			CHECK(good(entry.path().stem().string(), SourceTree::Read(entry.path())));  // "AmericaRising2.esm.txt"
		}
	}
	CHECK(files > 0);  // the README at the least: this is the folder that is shipped
	// None is shipped now: what is asked of one, on a file made up here.
	const std::string text = "coop-rules 1\ngame fallout4\nplugin Example.esp\nEX_Main 300 only-doer\n";
	CHECK(good("Example.esp", text));
	CHECK(!good("Other.esp", text));
	CHECK(!good("Example.esp", text + "EX_Main 310 no-such-rule\n"));
	CHECK(!good("Example.esp", "coop-rules 1\ngame fallout4\nplugin Example.esp\n"));
	CHECK(!good("Example.esp", ""));
}

TEST("story plan: the plugins the host leaves out are gone from it, numbered anew, and a name of nothing there is told")
{
	const auto plugin = [](Form f) { return std::string{ (f >> 24) == 5 ? "Big.esm" : "Side.esp" }; };
	std::vector<StoryQuest> quests{ { 0, 0, 3, 0x05000800 }, { 0, 1, 3, 0x06000800 }, { 0, 2, 3, 0x05000801 } };
	const auto some = StoryPlanner::LeaveOut(quests, { "side.ESP", "Gone.esp", "Side.esp" }, plugin);
	REQUIRE(some.quests.size() == 2);
	CHECK(some.quests[0].quest == 0x05000800 && some.quests[0].index == 0 && some.quests[0].count == 2);
	CHECK(some.quests[1].quest == 0x05000801 && some.quests[1].index == 1 && some.quests[1].count == 2);
	CHECK((some.plugins == std::vector<std::pair<std::string, std::size_t>>{ { "side.ESP", std::size_t{ 1 } }, { "Gone.esp", std::size_t{ 0 } } }));
	CHECK(StoryPlanner::LeaveOut(quests, {}, plugin).quests == quests);  // empty by default: nothing is left out
	CHECK(StoryPlanner::LeaveOut(quests, { "Big.esm", "Side.esp" }, plugin).quests.empty());
}

TEST("mod stories: a quest that differs here is left out with those a stage of which starts it, and the rest of the mod stays shared")
{
	const auto                quest = [](std::uint32_t a_id, std::vector<std::uint32_t> a_starts) { StoryQuest q{ 1, 0, 5, a_id }; q.starts = std::move(a_starts); return q; };
	const std::vector         plan{ quest(1, { 2 }), quest(2, { 3 }), quest(3, { 4 }), quest(4, { 5 }), quest(5, {}) };
	std::vector<const StoryQuest*> all;
	for (const auto& q : plan) {
		all.push_back(&q);
	}
	const auto out = StoryRules::LeftOutHere(all, [](const StoryQuest& q) { return q.quest != 4; });
	CHECK((out == std::map<std::uint32_t, std::uint32_t>{ { 3, 4 }, { 4, 4 } }));  // 2 starts 3, which is the same here
	CHECK(StoryRules::LeftOutHere(all, [](const StoryQuest&) { return true; }).empty());
	CHECK(StoryRules::Named({ "One", "Two" }) == "One, Two");
	CHECK(StoryRules::Named({ "One", "Two", "Three", "Four", "Five" }) == "One, Two, Three +2");
}

TEST("story rules: a stage lower than the quest's is news only while its goal is open here")
{
	constexpr auto NONE = Protocol::StoryGoal::kNone;
	StoryQuest     quest{ 1, 0, 1, 0x05000800 };
	quest.goals = { { 10, 1, NONE, true }, { 20, 2, NONE, false }, { 20, 3, NONE, false }, { 30, NONE, 50, true } };
	std::map<int, int> state;
	std::set<int>      done;
	bool               running = true;
	std::uint16_t      current = 45;
	const auto         judge = [&](std::uint16_t a_stage) { return JudgeLower(quest, a_stage, running, current, [&](std::uint16_t a) { return state[a]; }, [&](std::uint16_t a) { return done.contains(a); }); };
	CHECK(judge(10) == Lower::kPassed);  // its objective was never shown here
	state = { { 1, 1 }, { 2, 2 }, { 3, 1 } };
	CHECK(judge(10) == Lower::kCounted);
	CHECK(judge(20) == Lower::kHarmless);  // one of the two it closes is open
	CHECK(judge(30) == Lower::kCounted);
	CHECK(judge(40) == Lower::kNoGoal);
	quest.goals.push_back({ 43, 7, 45, false, { 44, 45 } });  // 42 shows its objective and sets 45
	quest.goals.push_back({ 43, 8, 48, false, { 45, 48 } });
	CHECK((ComesAfter(quest, 43) == std::vector<std::uint16_t>{ 44, 45, 48 }));  // whichever it closes
	CHECK(ComesAfter(quest, 10).empty());
	CHECK(LateUntil(quest, 43) == 48);  // the furthest of its objectives'
	CHECK(!LateUntil(quest, 10) && !LateUntil(quest, 99));
	CHECK(ComesAfter(quest, 99).empty());
	quest.goals.pop_back();
	CHECK(judge(43) == Lower::kPassed);
	state[7] = 1;
	CHECK(judge(43) == Lower::kOwnOrder);
	current = 46;
	CHECK(judge(43) == Lower::kPassed);
	current = 45;
	state[7] = 2;
	CHECK(judge(43) == Lower::kPassed);
	for (const std::uint16_t past : { std::uint16_t{ 50 }, std::uint16_t{ 60 } }) {  // past the count by another way, its stage never done
		current = past;
		CHECK(judge(30) == Lower::kClosed);
		CHECK(judge(10) == Lower::kCounted);  // one with an objective of its own goes by that
	}
	current = 45;
	state = { { 1, 2 }, { 2, 2 }, { 3, 3 } };
	done = { 50 };
	CHECK(judge(10) == Lower::kClosed);
	CHECK(judge(20) == Lower::kPassed);
	CHECK(judge(30) == Lower::kClosed);  // the count is through
	state[1] = 1;
	running = false;
	CHECK(judge(10) == Lower::kNotRunning);
	for (const auto lower : { Lower::kCounted, Lower::kHarmless, Lower::kOwnOrder, Lower::kClosed, Lower::kPassed, Lower::kNoGoal, Lower::kNotRunning }) {
		CHECK(!Why(lower).empty());
		CHECK(IsNews(lower) == (lower == Lower::kCounted || lower == Lower::kHarmless || lower == Lower::kOwnOrder));
	}
}

TEST("story rules: a lower stage a friend played after a higher one is taken for the game's own quests, and for a mod's only by its goals")
{
	CHECK(TakesPlayedBack(std::nullopt, true, false));
	CHECK(!TakesPlayedBack(std::nullopt, true, true));
	CHECK(!TakesPlayedBack(std::nullopt, false, false));
	for (const auto lower : { Lower::kCounted, Lower::kHarmless, Lower::kClosed, Lower::kPassed, Lower::kNoGoal, Lower::kNotRunning }) {
		CHECK(!TakesPlayedBack(lower, true, false));
	}
}

TEST("story plan: a quest's goals go into its plan, but for one a rules file makes each player's own and a harmless one the plan says more of")
{
	std::vector<StoryPlanner::Quest> quests(1);
	quests[0].form = 0x05000800;
	quests[0].plugin = "Big.esm";
	quests[0].editorId = "BigQuest";
	quests[0].story = true;
	quests[0].stages = { 40, 10, 20, 30 };
	const std::vector<StoryPlanner::Talk>  talks;
	const std::vector<StoryPlanner::Rules> rules;
	StoryPlanner::Inputs                   in;
	in.quests = &quests;
	in.talks = &talks;
	in.rules = &rules;
	in.judge = [](Form, std::uint16_t a_stage) {
		QuestClassifier::Verdict verdict;
		if (a_stage == 20) {
			verdict.travels = "MoveTo";
		}
		return verdict;
	};
	using QuestClassifier::GoalRule;
	std::vector<int> asked;
	in.goals = [&](Form, const std::vector<int>& a_stages, std::vector<QuestClassifier::NoGoal>& a_dropped, std::vector<QuestClassifier::NoGoal>& a_harms) {
		asked = a_stages;
		a_dropped = { { 40, "Disable Gate" } };
		a_harms = { { 30, "Start Talk" } };
		// 0x10001 and 0xFFFF cut to 16 bits would be another's objective, and none
		return std::vector<QuestClassifier::Goal>{ { 10, 1, -1, GoalRule::kCounted }, { 10, 0x10001, -1, GoalRule::kCounted }, { 10, 0xFFFF, -1, GoalRule::kCounted }, { 20, 2, -1, GoalRule::kHarmless },
			{ 20, 3, 40, GoalRule::kOwnOrder, { 30, 40 } }, { 20, 4, 0x10032, GoalRule::kOwnOrder, { 0x10032 } },  // it moves the player, as it does in the doer's game
			{ 30, -1, 40, GoalRule::kCounted }, { 40, -1, 0x10032, GoalRule::kCounted } };
	};
	const auto plan = StoryPlanner::Make(in);
	CHECK((asked == std::vector<int>{ 10, 20, 30, 40 }));
	REQUIRE(plan.quests.size() == 1);
	constexpr auto NONE = Protocol::StoryGoal::kNone;
	CHECK((plan.quests[0].goals == std::vector<Protocol::StoryGoal>{ { 10, 1, NONE, true }, { 20, 3, 40, false, { 30, 40 } }, { 30, NONE, 40, true } }));
	CHECK(std::ranges::any_of(plan.notes, [](const std::string& n) { return n.contains("stages 20 close an objective that the quest shows only after a higher stage"); }));
	CHECK(std::ranges::any_of(plan.notes, [](const std::string& n) { return n.contains("stages 10, 30 are goals of one count or check"); }));
	CHECK(std::ranges::count_if(plan.notes, [](const std::string& n) { return n.contains("a number no plan holds"); }) == 4);
	CHECK(std::ranges::any_of(plan.notes, [](const std::string& n) { return n.contains("40 (Disable Gate)"); }));
	CHECK(std::ranges::any_of(plan.notes, [](const std::string& n) { return n.contains("30 (Start Talk)"); }));
}

TEST("story book: what is set aside of other versions has a bound, the oldest goes first and is told, and a quest's own version is never lost to another quest's")
{
	StoryBook  book;
	const auto plan = [](std::uint64_t a_print, std::uint32_t a_quest = 0x05000800) { return StoryQuest{ 1, 0, 1, a_quest, a_print }; };
	const auto did = [](std::uint16_t a_stage, std::uint32_t a_quest = 0x05000800) { return std::vector<Protocol::QuestStage>{ { a_quest, a_stage } }; };
	CHECK(book.VersionIs(plan(1)) == StoryBook::Is::kUnknown);
	CHECK(!book.Turn(plan(1), {}).aside);
	CHECK(book.VersionIs(plan(1)) == StoryBook::Is::kSame);
	// a new version each time, each played a stage
	for (std::uint64_t print = 2; print <= StoryBook::MAX_ASIDE_VERSIONS + 1; ++print) {
		const auto turned = book.Turn(plan(print), did(static_cast<std::uint16_t>(print - 1)));
		CHECK(turned.aside && !turned.back && turned.forgotten.empty());
	}
	CHECK(book.Aside().size() == StoryBook::MAX_ASIDE_VERSIONS);
	const auto one = book.Turn(plan(100), did(99));
	REQUIRE(one.forgotten.size() == 1);
	CHECK(one.forgotten[0].fingerprint == 1);
	const auto back = book.Turn(plan(2), {});  // nothing done in 100: nothing to set aside
	REQUIRE(back.back.has_value());
	CHECK(!back.aside && back.back->stages == did(2));
	CHECK(book.Aside().size() == StoryBook::MAX_ASIDE_VERSIONS - 1);
	// the stages of all of them together
	std::vector<Protocol::QuestStage> many(StoryBook::MAX_ASIDE_STAGES, { 0x05000900, 1 });
	static_cast<void>(book.Turn(plan(1, 0x05000900), {}));
	const auto full = book.Turn(plan(2, 0x05000900), many);
	CHECK(full.aside && full.forgotten.size() == StoryBook::MAX_ASIDE_VERSIONS - 1);
	REQUIRE(book.Aside().size() == 1);
	CHECK(book.Aside()[0].quest == 0x05000900);
}

TEST("story book: a player who makes plan after plan of made-up quests can't grow the session, nor push out the picks people play with")
{
	StoryBook                  book;
	const std::uint32_t        count = Protocol::MAX_STORY_QUESTS;
	const Protocol::StoryPicks real{ 0, 0x04000800, { { 4, 0, 0x04000201 } } };
	const auto                 make = [&](std::uint32_t a_first, std::uint32_t a_count) {
		for (std::uint32_t n = 0; n < a_count; ++n) {
			StoryQuest q{ 1, static_cast<std::uint16_t>(n), static_cast<std::uint16_t>(a_count), a_first + n, 9 };
			q.picks = { { 4 } };
			CHECK(book.Take(q, "Big.esm", true) == StoryBook::Took::kYes);
		}
		CHECK(book.Take(StoryQuest{ 1, static_cast<std::uint16_t>(a_count), static_cast<std::uint16_t>(a_count) }, "", true) == StoryBook::Took::kYes);
		const auto quests = book.Quests();
		for (const auto& q : quests) {
			static_cast<void>(book.Turn(q, {}));
		}
	};
	make(real.quest, 1);
	CHECK(book.TakePicks(real, 1) == StoryBook::Picked::kKept);
	std::uint32_t last = 0;
	for (std::uint32_t plan = 0; plan < Protocol::MAX_STORY_KEPT / count + 3; ++plan) {
		CHECK(book.Take(StoryQuest{ 1 }, "", true) == StoryBook::Took::kYes);  // an empty one in between, as the way to be asked again
		last = 0x05000000 + plan * count;
		make(last, count);
		for (std::uint32_t n = 0; n < count; ++n) {
			CHECK(book.TakePicks({ 0, last + n, { { 4, 0, 0x05000201 } } }, 5) == StoryBook::Picked::kKept);
		}
		CHECK(book.AllPicks().size() <= Protocol::MAX_STORY_KEPT);
		CHECK(book.Prints().size() <= Protocol::MAX_STORY_KEPT);
	}
	CHECK(book.AllPicks().size() == Protocol::MAX_STORY_KEPT);
	CHECK(book.Prints().size() == Protocol::MAX_STORY_KEPT);
	REQUIRE(book.Picks(real.quest) != nullptr);  // the one that was here first
	CHECK(book.Picks(real.quest)->fills == real.fills);
	CHECK(book.Picks(last) && book.Picks(last + count - 1));  // and all of the plan played now
}

TEST("story book: one asked for the plan who takes too long is asked again after the others who offered, and nobody before their turn")
{
	StoryBook  book;
	const auto LATE = StoryBook::MAKES_WITHIN;
	const auto t0 = std::chrono::steady_clock::now();
	const auto plan = [](std::uint32_t a_count) { return StoryQuest{ 1, 0, static_cast<std::uint16_t>(a_count), a_count ? 0x05000800u : 0u }; };
	book.Offer(5);
	book.Offer(6);
	book.Offer(7);
	REQUIRE(book.Ask(t0) == 5u);
	CHECK(!book.Ask(t0 + LATE - std::chrono::seconds(1)));
	REQUIRE(book.Ask(t0 + LATE) == 6u);
	CHECK(book.Take(plan(1), "Big.esm", false, 5) == StoryBook::Took::kNotHost);  // done too late: it is 6's turn
	book.Offer(5);  // in the line already
	book.Left(6);
	REQUIRE(book.Ask(t0 + LATE) == 7u);  // who hasn't been asked yet
	REQUIRE(book.Ask(t0 + LATE * 2) == 5u);
	book.Left(5);
	REQUIRE(book.Ask(t0 + LATE * 2) == 7u);
	CHECK(!book.Ask(t0 + LATE * 9));  // nobody else is there: 7 may take as long as it needs
	CHECK(book.Take(plan(1), "Big.esm", false, 7) == StoryBook::Took::kYes);
	CHECK(book.Take(StoryQuest{ 1, 1, 1 }, "", false, 7) == StoryBook::Took::kYes);
	book.Offer(8);
	CHECK(!book.Ask(t0 + LATE * 20));  // there is a plan

	StoryBook none;  // one who made an empty plan has had their turn
	none.Offer(5);
	none.Offer(6);
	REQUIRE(none.Ask(t0) == 5u);
	CHECK(none.Take(plan(0), "", false, 5) == StoryBook::Took::kYes);
	REQUIRE(none.Ask(t0) == 6u);
	CHECK(!none.Ask(t0 + LATE));
}

TEST("story book: half a plan of one maker and the next one's are never told as one, though each game counts its own from 1")
{
	StoryBook  book;
	const auto quest = [](std::uint16_t a_index, std::uint32_t a_form) { return StoryQuest{ 1, a_index, 2, a_form }; };
	const auto now = std::chrono::steady_clock::now();
	book.Offer(5);
	book.Offer(6);
	REQUIRE(book.Ask(now) == 5u);
	CHECK(book.Take(quest(0, 0x05000800), "Big.esm", false, 5) == StoryBook::Took::kYes);
	const auto half = book.ForJoiner();
	REQUIRE(half.size() == 1);
	CHECK(half[0].plan == book.Number());
	REQUIRE(book.Ask(now + StoryBook::MAKES_WITHIN) == 6u);  // the first took too long
	CHECK(book.Take(quest(1, 0x05000801), "Big.esm", false, 5) == StoryBook::Took::kNotHost);
	CHECK(book.Take(quest(1, 0x05000802), "Big.esm", false, 6) == StoryBook::Took::kOrder);
	CHECK(book.Take(quest(0, 0x05000802), "Big.esm", false, 6) == StoryBook::Took::kYes);
	CHECK(book.Take(quest(1, 0x05000803), "Big.esm", false, 6) == StoryBook::Took::kYes);
	CHECK(book.Take(StoryQuest{ 1, 2, 2 }, "", false, 6) == StoryBook::Took::kYes);
	const auto whole = book.ForJoiner();
	REQUIRE(whole.size() == 3);
	CHECK(whole[0].quest == 0x05000802 && whole[1].quest == 0x05000803 && whole[2].IsEnd());
	for (const auto& q : whole) {
		CHECK(q.plan == book.Number() && q.plan > half[0].plan);
	}
}

TEST("mod stories: a game asked for the plan that gets another's goes by that one, and the host's by none but its own")
{
	StoryRules::Maker maker;
	CHECK(!maker.Makes());
	CHECK(maker.Asked(false));
	maker.Send();
	CHECK(maker.Makes() && maker.Sent());
	CHECK(maker.Hears(false));
	CHECK(!maker.Makes());
	CHECK(maker.Asked(false));  // asked anew: it is sent anew
	CHECK(maker.Makes() && !maker.Sent());
	StoryRules::Maker host;
	CHECK(!host.Asked(true) && !host.Hears(true) && !host.Makes());
}

TEST("story book: versions nobody has can't push out the one the session was played in")
{
	StoryBook  book;
	const auto plan = [](std::uint64_t a_print) { return StoryQuest{ 1, 0, 1, 0x05000800, a_print }; };
	const auto did = [](int a_count) {
		std::vector<Protocol::QuestStage> stages;
		for (int n = 1; n <= a_count; ++n) {
			stages.push_back({ 0x05000800, static_cast<std::uint16_t>(n) });
		}
		return stages;
	};
	static_cast<void>(book.Turn(plan(1), {}));
	static_cast<void>(book.Turn(plan(2), did(9)));  // 1 is the real one, with nine stages
	for (std::uint64_t print = 3; print < 20; ++print) {
		const auto turned = book.Turn(plan(print), did(1));
		CHECK(turned.forgotten.size() == (print < 6 ? 0u : 1u));
		CHECK(turned.forgotten.empty() || turned.forgotten[0].fingerprint == print - 4);  // the oldest of those with one stage
	}
	const auto back = book.Turn(plan(1), {});
	REQUIRE(back.back.has_value());
	CHECK(back.back->stages == did(9));
}
