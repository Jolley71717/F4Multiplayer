#include "Test.h"

#include "SourceTree.h"
#include "game/SceneHang.h"
#include "game/StoryRules.h"

#include <chrono>
#include <optional>
#include <string>
#include <utility>

// A scene that stands still holds a mission's move no more (SceneHang.h). The scenes here are made up.

namespace
{
	using namespace std::chrono_literals;
	using namespace SceneHang;

	constexpr std::uint32_t SCENE = 0x00000900, OTHER = 0x00000901, QUEST = 0x00000800;
	constexpr auto          POLL = 250ms;

	struct Game
	{
		Watch             watch;
		Seen              seen{ .scene = SCENE, .phase = 2 };

		// So long in it as it is now. plays: false, the game is paused, a menu is open or a place loads.
		void Pass(Clock::duration a_for, bool a_plays = true)
		{
			for (Clock::duration done{}; done < a_for; done += POLL) {
				watch.Advance(seen, a_plays ? Clock::duration{ POLL } : Clock::duration{});
			}
		}
		bool Hangs() const { return watch.Hangs(seen.scene); }
	};
}

TEST("scene hang: a scene that stands still in one phase with nobody speaking lets go after two minutes of play")
{
	Game g;
	g.Pass(120s);
	CHECK(!g.Hangs());  // the first poll is the one it was first seen at
	g.Pass(POLL);
	CHECK(g.Hangs());
	CHECK(!g.watch.Hangs(0));
	CHECK(!g.watch.Hangs(OTHER));  // begun since the last poll
	CHECK(g.watch.Phase() == 2);
	CHECK(g.watch.Still() == HANGS);
	CHECK(g.watch.Tell());  // one line in the log
	CHECK(!g.watch.Tell());
	g.watch.Clear();
	CHECK(!g.Hangs());
}

TEST("scene hang: a slow scene that speaks now and then holds for as long as it lasts")
{
	Game g;
	for (int line = 0; line < 20; ++line) {
		g.Pass(115s);
		CHECK(!g.Hangs());
		g.seen.speaks = true;
		g.Pass(2s);
		CHECK(!g.Hangs());
		g.seen.speaks = false;
	}
}

TEST("scene hang: an open conversation menu holds without limit, and the time starts over as it closes")
{
	Game g;
	g.Pass(100s);
	g.seen.menu = true;
	g.Pass(3600s);
	CHECK(!g.Hangs());
	g.seen.menu = false;
	g.Pass(119s);
	CHECK(!g.Hangs());
	g.Pass(2s);
	CHECK(g.Hangs());
	g.seen.menu = true;  // the player is asked after all
	g.Pass(POLL);
	CHECK(!g.Hangs());
}

TEST("scene hang: each new phase and each new scene starts the time over")
{
	Game g;
	for (std::uint32_t phase = 0; phase < 10; ++phase) {
		g.seen.phase = phase;
		g.Pass(119s);
		CHECK(!g.Hangs());
	}
	g.seen.scene = OTHER;  // in the same phase
	g.Pass(119s);
	CHECK(!g.Hangs());
	g.Pass(2s);
	CHECK(g.Hangs());
	g.seen.phase = 1;  // it goes on after all, and holds again
	g.Pass(POLL);
	CHECK(!g.Hangs());
}

TEST("scene hang: the time doesn't run while the game is paused, a menu is open or a place loads")
{
	Game g;
	g.Pass(100s);
	g.Pass(3600s, false);
	CHECK(!g.Hangs());
	g.Pass(19s);
	CHECK(!g.Hangs());
	g.Pass(2s);
	CHECK(g.Hangs());
}

TEST("scene hang: a scene of the base game that takes the player's controls is never cut short, and one of a mod is")
{
	Game g;
	g.seen.game = true;
	g.Pass(30s);
	g.seen.bound = true;  // an execution, a vertibird's seat
	g.Pass(1s);
	g.Pass(3600s);
	CHECK(!g.Hangs());
	g.seen.bound = false;  // given back, and it goes on
	g.Pass(3600s);
	CHECK(!g.Hangs());
	g.seen.scene = OTHER;  // the next one is judged anew
	g.Pass(121s);
	CHECK(g.Hangs());

	Game mod;
	mod.seen.bound = true;
	mod.Pass(121s);
	CHECK(mod.Hangs());

	Game talk;  // the conversation menu's own hold on the controls, seen once as it closes
	talk.seen.game = true;
	talk.seen.bound = true;
	talk.Pass(POLL);
	talk.seen.bound = false;
	talk.Pass(121s);
	CHECK(talk.Hangs());
}

TEST("scene hang: no scene lets go while the player rides in a vertibird, a mod's own no more than the game's, and the time starts over as they get out")
{
	for (const bool official : { false, true }) {
		Game g;
		g.seen.game = official;
		g.Pass(100s);
		g.seen.rides = true;  // a silent flight in one phase
		g.Pass(3600s);
		CHECK(!g.Hangs());
		g.seen.rides = false;
		g.Pass(119s);
		CHECK(!g.Hangs());
		g.Pass(2s);
		CHECK(g.Hangs());
		g.seen.rides = true;  // it stood still before they got in
		g.Pass(POLL);
		CHECK(!g.Hangs());
	}
	Game chair;  // a seat of a mod's that carries nobody anywhere
	chair.seen.bound = true;
	chair.Pass(121s);
	CHECK(chair.Hangs());
	const auto share = SourceTree::CodeOnly(SourceTree::Read("src/game/StoryShare.cpp"));
	CHECK(share.contains("seen.rides = Rides(player);"));
	CHECK(share.contains("GetMountHandle()"));
}

TEST("scene hang: the opening, a memory, a load and a player who is down hold a move whatever their scene does")
{
	using namespace StoryRules;
	Game g;
	g.Pass(100s);
	CHECK(HoldOf({ .scene = true, .hangs = g.Hangs() }) == Hold::kTalking);
	g.Pass(21s);
	REQUIRE(g.Hangs());
	const bool hangs = g.Hangs();
	CHECK(HoldOf({ .scene = true, .hangs = hangs }) == Hold::kNone);
	CHECK(HoldOf({ .opening = true, .scene = true, .hangs = hangs }) == Hold::kOpening);
	CHECK(HoldOf({ .loading = true, .scene = true, .hangs = hangs }) == Hold::kLoading);
	CHECK(HoldOf({ .down = true, .scene = true, .hangs = hangs }) == Hold::kDown);
	CHECK(HoldOf({ .memory = true, .scene = true, .hangs = hangs }) == Hold::kMemory);
	CHECK(HoldOf({ .talking = true, .scene = true, .hangs = hangs }) == Hold::kTalking);
	CHECK(HoldOf({ .scene = true, .hangs = hangs, .seated = true }) == Hold::kSeated);
	CHECK(HoldOf({ .scene = true, .hangs = hangs, .menu = true }) == Hold::kMenu);
}

TEST("scene hang: a move that waited for the scene is warned of again as it lets go, once; one that waited for nothing isn't")
{
	using namespace StoryRules;
	using Do = Followed::Do;
	const StoryRules::Clock::time_point t0{ std::chrono::hours{ 1 } };
	Protocol::StoryMove                 move;
	move.playerId = 2;
	move.serial = 1;
	move.source = 0x07000900;
	move.step = Protocol::StoryStep::kLanded;

	Followed f;
	CHECK(f.Heard(move, 10, t0));
	CHECK(f.Poll(Hold::kTalking, t0 + 11s).what == Do::kWait);
	CHECK(f.Poll(Hold::kTalking, t0 + 120s).what == Do::kNothing);
	CHECK(f.LetGo(10, t0 + 121s));
	CHECK(f.Player() == 2);
	CHECK(!f.LetGo(10, t0 + 122s));
	CHECK(f.Poll(Hold::kNone, t0 + 130s).what == Do::kNothing);
	CHECK(f.Poll(Hold::kNone, t0 + 131s).what == Do::kGo);
	CHECK(!f.LetGo(10, t0 + 132s));

	Followed early;
	CHECK(early.Heard(move, 10, t0));
	CHECK(!early.LetGo(10, t0 + 1s));  // its scene hung before the move came: the one warning is enough
	CHECK(early.Poll(Hold::kNone, t0 + 10s).what == Do::kGo);

	Followed ended;  // the conversation ended by itself
	CHECK(ended.Heard(move, 10, t0));
	CHECK(ended.Poll(Hold::kTalking, t0 + 11s).what == Do::kWait);
	CHECK(ended.Poll(Hold::kNone, t0 + 12s).what == Do::kGo);
}

TEST("scene hang: a move with a shorter warning waits for the one before it, but not for one that something else holds")
{
	using StoryRules::Turns;
	const StoryRules::Clock::time_point t0{ std::chrono::hours{ 1 } };
	Turns                               turns;
	turns.Waits(1, false, t0);
	turns.Waits(2, false, t0);
	CHECK(turns.Due(1, t0));
	CHECK(!turns.Due(2, t0));
	turns.Waits(1, true, t0 + 1s);  // held by a scene that only the second may end
	CHECK(turns.Due(2, t0 + 1s));
	turns.Waits(1, false, t0 + 2s);
	CHECK(!turns.Due(2, t0 + 2s));
	turns.Went(1, t0 + 2s);
	CHECK(!turns.Due(2, t0 + 3s));  // the first's script makes its move
	CHECK(turns.Due(2, t0 + 4s));

	Turns gone;
	gone.Waits(1, false, t0);
	CHECK(!gone.Due(2, t0 + 1s));
	CHECK(gone.Due(2, t0 + 3s));  // the first isn't judged any more: its quest ended
}

TEST("scene hang: the controls come back with the move, and not while the player is warned, or the stage waits for anything, or is set without its move")
{
	using namespace StoryRules;
	using Stage = Protocol::StoryStage;
	const StoryRules::Clock::time_point t0{ std::chrono::hours{ 1 } };
	const Stage                         moves{ 30, Stage::kMoves | Stage::kHostile, 10 };
	Turns                               turns;
	bool                                taken = true;  // by the hung scene, which runs on
	const auto                          poll = [&](const Situation& a_now, StoryRules::Clock::time_point a_at, const Stage& a_stage) {
		const auto turned = turns.Judge(a_stage.stage, a_stage, a_now, a_at);
		taken = taken && !turned.leaves;
		return turned.verdict;
	};
	Situation now;
	now.live = true;
	now.doer = DoersMove::kRuns;
	CHECK(poll(now, t0, moves) == Verdict::kDoerWaits);
	CHECK(taken);
	now.doer = DoersMove::kUnknown;
	now.factionNear = true;
	CHECK(poll(now, t0 + 1s, moves) == Verdict::kHostileWaits);
	CHECK(taken);
	now.factionNear = false;
	CHECK(poll(now, t0 + 2s, moves) == Verdict::kWarn);
	CHECK(taken);
	now.warned = 3s;
	CHECK(poll(now, t0 + 5s, moves) == Verdict::kWaits);
	CHECK(taken);
	now.warned = 10s;
	now.factionNear = true;  // they came near during the warning
	CHECK(poll(now, t0 + 12s, moves) == Verdict::kHostileWaits);
	CHECK(taken);
	now.factionNear = false;
	now.hold = Hold::kDown;
	CHECK(poll(now, t0 + 13s, moves) == Verdict::kWaits);
	CHECK(taken);
	now.hold = Hold::kNone;

	auto stays = now;  // its doer went nowhere by it
	stays.doer = DoersMove::kStayed;
	stays.callsLeftOut = true;
	CHECK(poll(stays, t0 + 14s, moves) == Verdict::kSetStaying);
	CHECK(taken);
	CHECK(poll(now, t0 + 14s, Stage{ 40 }) == Verdict::kSet);  // a stage that moves nobody
	CHECK(taken);

	CHECK(poll(now, t0 + 14s, moves) == Verdict::kSet);
	CHECK(!taken);

	// one whose turn it isn't gives nothing back either
	const auto next = turns.Judge(50, { 50, Stage::kMoves, 5 }, now, t0 + 15s);
	CHECK(next.verdict == Verdict::kSet && next.turnWaits && !next.leaves);
	const auto due = turns.Judge(50, { 50, Stage::kMoves, 5 }, now, t0 + 17s);
	CHECK(!due.turnWaits && due.leaves);
}

TEST("scene hang: a stage judged to wait for something in its way lets a later one by, and one that is only warned of doesn't")
{
	using namespace StoryRules;
	using Stage = Protocol::StoryStage;
	const StoryRules::Clock::time_point t0{ std::chrono::hours{ 1 } };
	const Stage                         first{ 10, Stage::kMoves, 10 }, second{ 20, Stage::kMoves, 5 };
	Situation                           now;
	now.live = true;
	now.warned = 6s;
	for (const bool held : { false, true }) {
		Turns turns;
		auto  before = now;
		before.hold = held ? Hold::kTalking : Hold::kNone;  // in a scene of the second's own quest, say
		CHECK(turns.Judge(1, first, before, t0).verdict == Verdict::kWaits);
		CHECK(turns.Judge(2, second, now, t0).turnWaits == !held);
	}
}

TEST("scene hang: the controls that a scene took are given back as it is left, and nobody else's")
{
	using Lets = std::optional<std::pair<std::uint32_t, std::uint32_t>>;
	Takes takes;
	takes.Took(QUEST, { 3, 0x401, 0x2, SCENE });
	takes.Took(QUEST, { 4, 0x4, 0, 0 });      // by a stage of its quest, for as long as that likes
	takes.Took(QUEST, { 5, 0x8, 0, OTHER });  // by another scene of it
	takes.Took(OTHER, { 6, 0x1, 0, 0 });
	const auto now = [](std::uint32_t a_layer) { return a_layer == 3 ? Lets{ std::pair{ ~0x1u, ~0x2u } } : Lets{ std::pair{ 0u, 0u } }; };
	const auto back = takes.Of(QUEST, SCENE, now);
	REQUIRE(back.size() == 1);
	CHECK(back[0].layer == 3 && back[0].user == 0x1 && back[0].other == 0x2);  // the rest it had given back
	CHECK(takes.Of(QUEST, SCENE, now).empty());
	CHECK(takes.Of(QUEST, 0, now).empty());  // none is no scene
	CHECK(takes.Any());

	takes.Tidy([](std::uint32_t a_layer) { return a_layer == 5 ? Lets{} : Lets{ std::pair{ ~0u, ~0u } }; });  // 5's layer is gone, the others were given back
	CHECK(!takes.Any());
}

TEST("scene hang: a story's moves and its waiting stages ask the watch, and the base game's own quests don't")
{
	const auto share = SourceTree::CodeOnly(SourceTree::Read("src/game/StoryShare.cpp"));
	const auto hold = share.find("StoryRules::Hold HoldNow(");
	REQUIRE(hold != std::string::npos);
	CHECK(share.substr(hold, 2500).contains("HungScene()"));
	const auto past = share.find("bool GoesPastScene(");
	REQUIRE(past != std::string::npos);
	CHECK(share.substr(past, 200).contains("Find(a_quest) ? HungScene()"));  // the plan's quests alone, which are never the game's own
	const auto sync = SourceTree::CodeOnly(SourceTree::Read("src/game/QuestSync.cpp"));
	CHECK(sync.contains("!StoryShare::GoesPastScene(a_quest)"));
	// JudgeStory goes by what the tests here do, and the controls come back in two places only: a stage that is set, a followed
	// move that goes
	CHECK(sync.contains("turns.Judge(key, care, now, a_now)"));
	CHECK(!sync.contains("StoryRules::Judge("));
	const auto leaves = sync.find("StoryShare::LeaveScene(");
	REQUIRE(leaves != std::string::npos);
	CHECK(sync.find("StoryShare::LeaveScene(", leaves + 1) == std::string::npos);
	CHECK(sync.rfind("setCarried();", leaves) != std::string::npos);
	const auto on = share.find("void GoOn(");
	REQUIRE(on != std::string::npos);
	const auto brought = share.find("Party::BringTo(", on), left = share.find("LeaveScene(*left)", on);
	CHECK(brought != std::string::npos && left != std::string::npos && brought < left);
	const auto gives = share.find("GiveBackOf(");
	CHECK(gives != std::string::npos && share.find("GiveBackOf(", gives + 1) == std::string::npos);
	CHECK(gives > share.find("void LeaveScene(const LeftScene& a_left)"));
}
