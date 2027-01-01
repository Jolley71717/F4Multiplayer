#include "Test.h"

#include "PlayerCalls.h"
#include "SourceTree.h"
#include "game/QuestFilter.h"
#include "game/ShareWork.h"
#include "game/Slices.h"
#include "game/StoryRuns.h"

#include <format>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

// What a quest mod's stage set here for a friend may do to this player while its script runs, however long that is
// (src/game/StoryRuns.h). The quests are made up. The scripts' shapes are those mods have: a wait nobody can read off the
// script, a loop on something that only loads where the others are, controls that a later stage gives back.

namespace
{
	using namespace std::chrono_literals;
	using namespace StoryRuns;
	using StoryRules::Root;
	using Clock = StoryRuns::Clock;

	constexpr std::uint32_t   QUEST = 0x07000800, OTHER = 0x07000801, THIRD = 0x07000802, SCENE = 0x07000900, LINE = 0x07000901, VERTIBIRD = 0x07000A00;
	const Clock::time_point   T0{ 1h };

	Caller StageOf(std::uint16_t a_stage, std::uint32_t a_quest = QUEST) { return { Root::kStage, a_quest, a_quest, a_stage }; }
	Caller SceneOf(std::uint32_t a_scene = SCENE) { return { Root::kScene, a_scene, QUEST, 0 }; }
}

TEST("story runs: a caught-up stage's script is kept off the player for as long as it runs, not for a time guessed from it")
{
	Book book;
	book.Set({ QUEST, 110 }, true, true, 10s, T0);
	book.Began({ { QUEST, 110 } }, T0);
	CHECK(book.Leaves(Kind::kMoves, StageOf(110), true, T0 + 1s));
	// The wait was a property's: four minutes. Then it takes the controls, fades out and moves the player.
	CHECK(book.Running({ QUEST, 110 }));
	for (const auto kind : { Kind::kMoves, Kind::kTakes }) {
		CHECK(book.Leaves(kind, StageOf(110), true, T0 + 240s));
	}
	CHECK(book.Leaves(Kind::kMoves, StageOf(110), false, T0 + 240s));  // the session is over: the script isn't
	CHECK(!book.Leaves(Kind::kMoves, StageOf(110, OTHER), true, T0 + 240s));
	book.Ended({ { QUEST, 110 } }, T0);
	CHECK(!book.Running({ QUEST, 110 }));
	CHECK(!book.Leaves(Kind::kMoves, StageOf(110), true, T0 + 241s));  // done again by this player's own play
}

TEST("story runs: a stage with no script is told done before it is told begun, and doesn't count as running")
{
	Book book;
	book.Set({ QUEST, 10 }, true, false, 0s, T0);
	book.Ended({ { QUEST, 10 } }, T0);
	book.Began({ { QUEST, 10 } }, T0);
	CHECK(!book.Running({ QUEST, 10 }));
	// Two entries, one with a script.
	book.Ended({ { QUEST, 20 }, 0 }, T0);
	book.Began({ { QUEST, 20 }, 0 }, T0);
	book.Began({ { QUEST, 20 }, 1 }, T0);
	CHECK(book.Running({ QUEST, 20 }));
	// The end of a script of an earlier game doesn't hide the next one's.
	book.Ended({ { QUEST, 30 } }, T0);
	book.Tidy(T0);
	book.Began({ { QUEST, 30 } }, T0 + 1s);
	CHECK(book.Running({ QUEST, 30 }));
}

TEST("story runs: a look at the book between an entry's end and its beginning, both on a script's thread, leaves no script running")
{
	Book book;
	book.Set({ QUEST, 10 }, true, false, 0s, T0);
	book.Ended({ { QUEST, 10 } }, T0);
	book.Tidy(T0);
	book.Began({ { QUEST, 10 } }, T0);
	CHECK(!book.Running({ QUEST, 10 }));
	CHECK(book.Kept().empty());
	book.Tidy(T0 + 1s);
	CHECK(!book.Leaves(Kind::kMoves, StageOf(10), true, T0 + 11s));
	// A script that does run stays counted through any number of looks, until its end.
	book.Set({ QUEST, 20 }, true, false, 0s, T0);
	book.Began({ { QUEST, 20 } }, T0);
	book.Tidy(T0 + 1s);
	book.Tidy(T0 + 240s);
	CHECK(book.Running({ QUEST, 20 }));
	book.Ended({ { QUEST, 20 } }, T0 + 241s);
	CHECK(!book.Running({ QUEST, 20 }));
}

TEST("story runs: an entry whose conditions fail is told done and never begun, and says nothing of the stage's others")
{
	// The game asks each entry's conditions as it comes to it: the refused one is before the one that runs, or after it.
	for (const bool before : { true, false }) {
		const std::uint8_t refused = before ? 0 : 1, runs = before ? 1 : 0;
		Book               book;
		book.Set({ QUEST, 110 }, true, true, 10s, T0);
		if (before) {
			book.Ended({ { QUEST, 110 }, refused }, T0);
		}
		book.Began({ { QUEST, 110 }, runs }, T0);
		if (!before) {
			book.Ended({ { QUEST, 110 }, refused }, T0);
		}
		CHECK(book.Running({ QUEST, 110 }));
		CHECK(book.Leaves(Kind::kMoves, StageOf(110), true, T0 + 240s));
		REQUIRE(book.Kept().size() == 1);
		CHECK(book.Kept()[0].index == runs);
		book.Ended({ { QUEST, 110 }, runs }, T0 + 241s);
		CHECK(!book.Running({ QUEST, 110 }));
		CHECK(!book.Leaves(Kind::kMoves, StageOf(110), true, T0 + 242s));
	}
}

TEST("story runs: a refused entry that runs the next time counts then, and never goes below nothing")
{
	Book book;
	for (int k = 0; k < 3; ++k) {
		book.Ended({ { QUEST, 110 } }, T0);
	}
	book.Set({ QUEST, 110 }, true, true, 10s, T0);  // at once after them
	book.Began({ { QUEST, 110 } }, T0);
	CHECK(book.Running({ QUEST, 110 }));
	// Set again by a script, which tells us nothing first.
	book.Ended({ { QUEST, 120 } }, T0);
	book.Began({ { QUEST, 120 } }, T0 + 1s);
	CHECK(book.Running({ QUEST, 120 }));
	// Two runs of one entry at once, as a stage that repeats has.
	book.Set({ QUEST, 110 }, true, true, 10s, T0 + 2s);
	book.Began({ { QUEST, 110 } }, T0 + 2s);
	book.Ended({ { QUEST, 110 } }, T0 + 3s);
	CHECK(book.Running({ QUEST, 110 }));
	book.Ended({ { QUEST, 110 } }, T0 + 4s);
	CHECK(!book.Running({ QUEST, 110 }));
}

TEST("story runs: what a caught-up script sets of its own quest, and the scene it starts, are kept off the player too, and end with themselves")
{
	Book                             book;
	const std::vector<std::uint32_t> before{ 0x07000990 };  // a scene the player is in already
	book.Set({ QUEST, 110 }, true, true, 10s, T0, before);
	book.Began({ { QUEST, 110 } }, T0);
	book.Began({ { QUEST, 120 } }, T0 + 30s);  // the script's own SetStage(120)
	CHECK(book.Leaves(Kind::kTakes, StageOf(120), true, T0 + 200s));
	book.Began({ { OTHER, 5 } }, T0 + 30s);
	CHECK(!book.Leaves(Kind::kTakes, StageOf(5, OTHER), true, T0 + 200s));

	const std::vector<std::uint32_t> both{ 0x07000990, SCENE };
	book.Scenes(QUEST, both, T0 + 31s);
	book.Ended({ { QUEST, 110 } }, T0);
	book.Ended({ { QUEST, 120 } }, T0);
	CHECK(book.Leaves(Kind::kTakes, SceneOf(), true, T0 + 300s));  // it plays on, its next phase fades the screen
	CHECK(book.Leaves(Kind::kMoves, { Root::kLine, LINE, QUEST, 0 }, true, T0 + 300s));
	CHECK(!book.Leaves(Kind::kTakes, SceneOf(0x07000990), true, T0 + 300s));
	CHECK(!book.Leaves(Kind::kTakes, SceneOf(), false, T0 + 300s));  // a rules file leaves it be
	book.Scenes(QUEST, before, T0 + 301s);
	CHECK(!book.Leaves(Kind::kTakes, SceneOf(), true, T0 + 302s));
	CHECK(book.WantsScenes().empty());
}

TEST("story runs: what a caught-up script sets of another quest, and a quest it starts, are kept off the player too, for as long as those run")
{
	Book book;
	book.Set({ QUEST, 110 }, true, true, 10s, T0);
	book.Began({ { QUEST, 110 } }, T0);
	// Four minutes on, long past what its waits foretold, the script sets another quest's stage, which moves the player.
	CHECK(book.Sets(StageOf(110), { OTHER, 5 }, T0 + 240s));
	book.Began({ { OTHER, 5 } }, T0 + 240s);
	CHECK(book.Leaves(Kind::kMoves, StageOf(5, OTHER), true, T0 + 600s));
	const std::vector<std::uint32_t> its{ SCENE };
	book.Scenes(OTHER, its, T0 + 241s);  // and that one's scene
	CHECK(book.Leaves(Kind::kTakes, { Root::kScene, SCENE, OTHER, 0 }, true, T0 + 600s));
	book.Ended({ { OTHER, 5 } }, T0 + 600s);
	CHECK(!book.Leaves(Kind::kMoves, StageOf(5, OTHER), true, T0 + 601s));  // done again by this player's own play

	// It starts a quest: whichever stage that begins with, and what the scene sets.
	CHECK(book.Sets(StageOf(110), { THIRD, Book::ANY }, T0 + 700s));
	book.Began({ { THIRD, 10 } }, T0 + 730s);  // the game takes its time to start it
	book.Began({ { THIRD, 11 } }, T0 + 732s);
	CHECK(book.Leaves(Kind::kMoves, StageOf(11, THIRD), true, T0 + 900s));
	CHECK(book.Leaves(Kind::kMoves, StageOf(10, THIRD), true, T0 + 900s));
	book.Ended({ { THIRD, 10 } }, T0 + 735s);
	book.Ended({ { THIRD, 11 } }, T0 + 735s);
	book.Began({ { THIRD, 20 } }, T0 + 745s);  // and what this player does there afterwards is theirs
	CHECK(!book.Leaves(Kind::kMoves, StageOf(20, THIRD), true, T0 + 746s));
	CHECK(book.Sets({ Root::kScene, SCENE, OTHER, 0 }, { THIRD, 30 }, T0 + 750s));
	book.Began({ { THIRD, 30 } }, T0 + 750s);
	CHECK(book.Leaves(Kind::kMoves, StageOf(30, THIRD), true, T0 + 900s));
	book.Ended({ { THIRD, 30 } }, T0 + 901s);

	// This player's own scripts, and a friend's live stage, pass nothing on.
	CHECK(!book.Sets(StageOf(50, OTHER), { THIRD, 40 }, T0 + 911s));
	CHECK(!book.Sets({ Root::kOther, 0, 0, 0 }, { THIRD, 40 }, T0 + 911s));
	book.Set({ OTHER, 60 }, false, true, 0s, T0 + 911s);
	book.Began({ { OTHER, 60 } }, T0 + 911s);
	CHECK(!book.Sets(StageOf(60, OTHER), { THIRD, 40 }, T0 + 912s));
	book.Began({ { THIRD, 40 } }, T0 + 912s);
	CHECK(!book.Leaves(Kind::kMoves, StageOf(40, THIRD), true, T0 + 913s));
}

TEST("story runs: while a friend's stage is caught up, what this player's own play moves them by is never left out")
{
	const auto moves = [](const Book& a_book, const Caller& a_caller, Clock::time_point a_now) { return !a_book.Leaves(Kind::kMoves, a_caller, true, a_now); };
	const auto scene = [](std::uint32_t a_quest, std::uint32_t a_scene = SCENE) { return Caller{ Root::kScene, a_scene, a_quest, 0 }; };
	const auto line = [](std::uint32_t a_quest) { return Caller{ Root::kLine, LINE, a_quest, 0 }; };

	// A friend's stage of QUEST that moves is set here, its move left out; its script takes 30 s, and 10 more to begin things.
	Book                             book;
	const std::vector<std::uint32_t> before{ 0x07000990 };
	book.Set({ QUEST, 110 }, true, true, 40s, T0, before);
	book.Began({ { QUEST, 110 } }, T0);
	const auto in = T0 + 5s;
	CHECK(!moves(book, StageOf(110), in));
	CHECK(!moves(book, scene(QUEST), in) && !moves(book, line(QUEST), in));  // the ones it begins, before a poll has seen them

	// This player's own stage, scene and line of another quest of the same mod, and of another mod.
	for (const std::uint32_t quest : { OTHER, 0x09000800u }) {
		CHECK(!book.Sets(line(quest), { quest, 20 }, in));
		book.Began({ { quest, 20 } }, in);
		CHECK(moves(book, StageOf(20, quest), in + 1s));
		CHECK(!book.Leaves(Kind::kTakes, StageOf(20, quest), true, in + 1s));
		CHECK(moves(book, scene(quest, 0x07000991), in + 1s) && moves(book, line(quest), in + 1s));
	}
	// Of the same quest: the scene that played already, and what it sets. The script's own stage beside it stays out.
	CHECK(moves(book, scene(QUEST, before[0]), in));
	CHECK(!book.Sets(scene(QUEST, before[0]), { QUEST, 130 }, in));
	book.Began({ { QUEST, 130 } }, in);
	CHECK(moves(book, StageOf(130), in + 1s));
	CHECK(book.Sets(StageOf(110), { QUEST, 120 }, in));
	book.Began({ { QUEST, 120 } }, in);
	CHECK(!moves(book, StageOf(120), in + 1s));
	// This player starts a quest: whichever stages that begins with are theirs.
	CHECK(!book.Sets(line(THIRD), { THIRD, Book::ANY }, in));
	book.Began({ { THIRD, 10 } }, in + 2s);
	CHECK(moves(book, StageOf(10, THIRD), in + 3s));

	// A quest the friend's stage starts is touched by it too: its scene that begins at once is.
	CHECK(book.Sets(StageOf(110), { OTHER, Book::ANY }, in + 4s));
	book.Began({ { OTHER, 1 } }, in + 4s);
	CHECK(!moves(book, StageOf(1, OTHER), in + 5s) && !moves(book, scene(OTHER), in + 5s));
	CHECK(moves(book, scene(OTHER), in + 60s));
}

TEST("story runs: what a scene or a line of a friend's stage sets of another quest is kept off the player before any poll has seen the scene")
{
	const Caller scene{ Root::kScene, SCENE, QUEST, 0 }, line{ Root::kLine, LINE, QUEST, 0 };
	for (const auto& caller : { scene, line }) {
		Book book;
		book.Set({ QUEST, 110 }, true, true, 10s, T0);
		book.Began({ { QUEST, 110 } }, T0);
		CHECK(book.Sets(caller, { OTHER, 5 }, T0 + 2s));
		book.Began({ { OTHER, 5 } }, T0 + 2s);
		CHECK(book.Leaves(Kind::kMoves, StageOf(5, OTHER), true, T0 + 3s));
		CHECK(!book.Sets(caller, { THIRD, 5 }, T0 + 60s));  // long after, one no poll has seen is this player's own
		book.Began({ { THIRD, 5 } }, T0 + 60s);
		CHECK(!book.Leaves(Kind::kMoves, StageOf(5, THIRD), true, T0 + 61s));
	}
}

TEST("story runs: a stage a trigger sets as this player walks in is their own, while a friend's of the same quest is caught up")
{
	Book book;
	book.Set({ QUEST, 110 }, true, true, 10s, T0);
	book.Began({ { QUEST, 110 } }, T0);
	const Caller trigger{ .root = Root::kOther, .form = 0x07000995, .byPlayer = true };
	CHECK(!book.Sets(trigger, { QUEST, 130 }, T0 + 2s));
	book.Began({ { QUEST, 130 } }, T0 + 2s);
	CHECK(!book.Leaves(Kind::kMoves, StageOf(130), true, T0 + 3s));
	const Caller timer{ .root = Root::kOther, .form = QUEST };  // the friend's script may have started it
	CHECK(!book.Sets(timer, { QUEST, 140 }, T0 + 2s));
	book.Began({ { QUEST, 140 } }, T0 + 2s);
	CHECK(book.Leaves(Kind::kMoves, StageOf(140), true, T0 + 3s));

	CHECK(ByWhom("OnTriggerEnter") == 0u);
	CHECK(ByWhom("onactivate") == 0u);
	CHECK(ByWhom("::remote_ObjectReference_OnActivate") == 1u);
	CHECK(!ByWhom("OnTimer"));
	CHECK(!ByWhom("OnTriggerLeave"));
	CHECK(!ByWhom(""));
}

TEST("story runs: three players: two friends' stages caught up at once keep this player out of theirs, and not out of their own")
{
	Book book;
	book.Set({ QUEST, 110 }, true, true, 30s, T0);
	book.Began({ { QUEST, 110 } }, T0);
	book.Set({ OTHER, 40 }, true, true, 20s, T0 + 2s);  // the third player's
	book.Began({ { OTHER, 40 } }, T0 + 2s);
	CHECK(book.Leaves(Kind::kMoves, StageOf(110), true, T0 + 3s) && book.Leaves(Kind::kMoves, StageOf(40, OTHER), true, T0 + 3s));
	book.Began({ { THIRD, 10 } }, T0 + 3s);
	CHECK(!book.Leaves(Kind::kMoves, StageOf(10, THIRD), true, T0 + 3s));
	CHECK(!book.Leaves(Kind::kMoves, { Root::kLine, LINE, THIRD, 0 }, true, T0 + 3s));
	// one's end leaves the other's
	book.Ended({ { OTHER, 40 } }, T0 + 25s);
	CHECK(!book.Leaves(Kind::kMoves, { Root::kLine, LINE, OTHER, 0 }, true, T0 + 25s));
	CHECK(book.Leaves(Kind::kMoves, { Root::kLine, LINE, QUEST, 0 }, true, T0 + 25s));
}

TEST("story runs: a scene begun because of a friend's stage is still that stage's when the game was loading its quest's scenes as we looked")
{
	Book book;
	book.Set({ QUEST, 110 }, true, true, 10s, T0);
	book.Began({ { QUEST, 110 } }, T0);
	LastPlaying last;
	book.Scenes(QUEST, last.Read(QUEST, { SCENE }), T0 + 1s);
	book.Ended({ { QUEST, 110 } }, T0 + 2s);
	book.Scenes(QUEST, last.Last(QUEST), T0 + 60s);
	CHECK(last.Last(QUEST).scenes == std::vector<std::uint32_t>{ SCENE } && !last.Last(QUEST).now);
	CHECK(book.Leaves(Kind::kMoves, SceneOf(), true, T0 + 61s));
	book.Scenes(QUEST, last.Last(OTHER), T0 + 62s);  // nothing known of it, which isn't "none plays"
	CHECK(book.Leaves(Kind::kMoves, SceneOf(), true, T0 + 63s));
	CHECK(last.Read(QUEST, {}).now);
	CHECK(last.Last(QUEST).scenes.empty());
	book.Scenes(QUEST, last.Read(QUEST, {}), T0 + 64s);
	CHECK(!book.Leaves(Kind::kMoves, SceneOf(), true, T0 + 65s));
}

TEST("story runs: nothing reads a quest's scenes past the guard that keeps the game from changing them meanwhile")
{
	for (const auto* file : { "src/game/StoryNatives.cpp", "src/game/QuestSync.cpp", "src/game/StoryShare.cpp" }) {
		const auto code = SourceTree::CodeOnly(SourceTree::Read(file));
		REQUIRE(!code.empty());
		CHECK(code.find("->scenes") == std::string::npos);
	}
}

TEST("story runs: a script a save brought along is watched with no session on, from the first frame in the world")
{
	const auto code = SourceTree::CodeOnly(SourceTree::Read("src/game/StoryShare.cpp"));
	const auto frame = code.find("void Frame(bool a_inSession");
	REQUIRE(frame != std::string::npos);
	const auto kept = code.find("StoryNatives::Keep();", frame), alone = code.find("if (!a_inSession)", frame);
	REQUIRE(alone != std::string::npos);
	CHECK(kept < alone);
	CHECK(code.substr(frame, kept - frame).contains("StoryNatives::Active()"));
	const auto natives = SourceTree::CodeOnly(SourceTree::Read("src/game/StoryNatives.cpp"));
	const auto loaded = natives.find("LoadedMoves()");
	REQUIRE(loaded != std::string::npos);
	CHECK(natives.substr(loaded, 400).contains("nextLook = {}"));  // the load binds the natives anew
	CHECK(natives.substr(loaded, 400).contains("Look(true)"));
	// a game just started runs the save's scripts before its first frame in the world
	const auto record = natives.find("void LoadRecord(");
	REQUIRE(record != std::string::npos);
	CHECK(natives.substr(record, natives.find("void RevertRecord()", record) - record).contains("Look(true)"));
	const auto look = natives.find("void Look(bool");
	REQUIRE(look != std::string::npos);
	CHECK(natives.substr(look, 200).contains("Listen();"));
}

TEST("story runs: a save's record of the scripts it keeps reads back whole, up to its most, and another version's is not read")
{
	std::vector<Entry> kept;
	for (std::size_t k = 0; k < MAX_RECORDS; ++k) {
		kept.push_back({ { QUEST + static_cast<std::uint32_t>(k), static_cast<std::uint16_t>(k * 7) }, static_cast<std::uint8_t>(k) });
	}
	const auto bytes = Pack(kept);
	CHECK(bytes.size() == RECORD_SIZE * MAX_RECORDS);
	CHECK(Unpack(RECORD_VERSION, bytes) == kept);
	kept.push_back({ { OTHER, 1 }, 0 });
	CHECK(Unpack(RECORD_VERSION, Pack(kept)).size() == MAX_RECORDS);  // one too many costs that one, not the record
	// Seven of an unreleased build's six-byte entries are as long as six of these.
	CHECK(Unpack(1, std::vector<std::uint8_t>(42, 1)).empty());
	CHECK(Unpack(RECORD_VERSION, std::vector<std::uint8_t>(43, 1)).empty());
	// The game's own reading goes by the same two numbers.
	const auto rows = SourceTree::Read(*SourceTree::Root() / "src/SaveRecords.cpp");
	CHECK(rows.contains(".oldest = StoryRuns::RECORD_VERSION, .newest = StoryRuns::RECORD_VERSION"));
	CHECK(rows.contains("StoryRuns::RECORD_SIZE * StoryRuns::MAX_RECORDS"));
}

TEST("story runs: a stage this player does while an old script loops is theirs")
{
	Book book;
	book.Set({ QUEST, 110 }, true, true, 10s, T0);
	book.Began({ { QUEST, 110 } }, T0);
	book.Began({ { QUEST, 130 } }, T0 + PASSES_ON + 1s);
	CHECK(!book.Leaves(Kind::kMoves, StageOf(130), true, T0 + PASSES_ON + 2s));
	CHECK(book.Leaves(Kind::kMoves, StageOf(110), true, T0 + PASSES_ON + 2s));
	// A live one of a friend's is let run, though the caught-up one before it still does.
	book.Set({ QUEST, 140 }, false, true, 0s, T0 + 90s);
	book.Began({ { QUEST, 140 } }, T0 + 90s);
	CHECK(!book.Leaves(Kind::kMoves, StageOf(140), true, T0 + 91s));
}

TEST("story runs: a loop on something that loads only where the others are is told it has, and a wait for one to go ends by itself")
{
	Book book;
	book.Set({ QUEST, 110 }, true, true, 10s, T0);
	book.Began({ { QUEST, 110 } }, T0);
	// While !Vertibird.Is3DLoaded(), Wait(0.5): the player was never moved to it.
	int rounds = 0;
	while (!book.Asked(77, VERTIBIRD, StageOf(110), true, T0 + 500ms * rounds)) {
		REQUIRE(++rounds < 20);
	}
	CHECK(rounds == ASKS);  // the real answer first: a loop until something is gone has ended at the first
	CHECK(book.Asked(77, VERTIBIRD, StageOf(110), true, T0 + 1h));
	CHECK(!book.Asked(78, VERTIBIRD, StageOf(110), true, T0 + 1h));  // another script's count is its own
	// Nobody else's script hears anything but the truth.
	for (int k = 0; k < 20; ++k) {
		CHECK(!book.Asked(90, VERTIBIRD, StageOf(110, OTHER), true, T0 + 1h));
		CHECK(!book.Asked(91, VERTIBIRD, { Root::kOther, 5, 0, 0 }, false, T0 + 1h));
	}
}

TEST("story runs: a stage's caps are paid by the one who did it, live and beside them too, and the player's own payments stand")
{
	Book book;
	book.Set({ QUEST, 40 }, false, false, 0s, T0);
	book.Began({ { QUEST, 40 } }, T0);
	CHECK(book.Leaves(Kind::kGives, StageOf(40), true, T0));
	CHECK(!book.Leaves(Kind::kMoves, StageOf(40), true, T0));
	book.Began({ { QUEST, 50 } }, T0);  // this player's own
	CHECK(!book.Leaves(Kind::kGives, StageOf(50), true, T0));
	CHECK(!book.Leaves(Kind::kGives, SceneOf(), true, T0));
}

TEST("story runs: a save keeps which scripts are kept off the player, and the load carries on")
{
	Book book;
	book.Set({ QUEST, 110 }, true, true, 10s, T0);
	book.Began({ { QUEST, 110 } }, T0);
	book.Set({ QUEST, 40 }, false, false, 0s, T0);
	book.Began({ { QUEST, 40 } }, T0);
	const auto kept = book.Kept();
	REQUIRE(kept.size() == 1);
	Book loaded;
	CHECK(loaded.Kept().empty());
	loaded.Restore(kept[0], T0 + 1h);
	CHECK(loaded.Leaves(Kind::kMoves, StageOf(110), false, T0 + 2h));
	loaded.Ended({ { QUEST, 110 } }, T0);
	CHECK(!loaded.Leaves(Kind::kMoves, StageOf(110), false, T0 + 2h));
}

TEST("story runs: a call left out that sleeps its script wakes it, and one that doesn't only answers")
{
	int  woken = 0;
	bool with = false;
	const auto wake = [&](bool a_true) {
		++woken;
		with = a_true;
	};
	CHECK(LeftOut(true, false, wake) == Answer::kTrue);  // MoveTo: latent, answers nothing. `true` says it began
	CHECK(woken == 1);
	CHECK(!with);
	CHECK(LeftOut(true, true, wake) == Answer::kTrue);  // WaitFor3DLoad: latent, answers true
	CHECK(woken == 2);
	CHECK(with);
	CHECK(LeftOut(false, false, wake) == Answer::kNone);  // FadeOutGame
	CHECK(LeftOut(false, true, wake) == Answer::kTrue);  // SnapIntoInteraction
	CHECK(woken == 2);
}

TEST("story runs: controls a friend's stage took and nothing gave back are given back, once nothing of its quest runs here")
{
	Bound bound;
	bound.Take({ QUEST, 3, 0x401, 0x2 });
	std::uint32_t still = 0x401;
	bool          busy = true, scene = false;
	const auto    poll = [&](Clock::duration a_played) {
        return bound.Poll(a_played, scene, [&](const Bound::Layer& l) { return (l.user & still) != 0; }, [&](std::uint32_t) { return busy; });
	};
	CHECK(poll(200s).empty());  // its scene plays: it gives them back itself
	busy = false;
	CHECK(poll(60s).empty());
	busy = true;
	CHECK(poll(1s).empty());
	busy = false;
	CHECK(poll(80s).empty());
	scene = true;  // the player is in one now, of another quest
	CHECK(poll(300s).empty());
	scene = false;
	CHECK(poll(89s).empty());
	const auto back = poll(1s);
	REQUIRE(back.size() == 1);
	CHECK(back[0].layer == 3 && back[0].user == 0x401 && back[0].other == 0x2);
	CHECK(!bound.Any());
	bound.Take({ QUEST, 3, 0x401, 0x2 });
	still = 0;  // given back by the quest
	CHECK(poll(100s).empty());
	CHECK(!bound.Any());
}

TEST("player calls: one list for the classifier and the hooks, and the first four are the ones that must be watched")
{
	CHECK(PlayerCalls::Find("moveto", false));
	CHECK(PlayerCalls::Find("SnapIntoInteraction", false)->kind == PlayerCalls::Kind::kMoves);
	CHECK(PlayerCalls::Find("EnableMovement", false)->when == PlayerCalls::When::kFalse);
	CHECK(PlayerCalls::Find("FadeOutGame", true));
	CHECK(!PlayerCalls::Find("FadeOutGame", false));
	CHECK(!PlayerCalls::Find("GetPlayer", true));
	for (std::size_t k = 0; k < PlayerCalls::NEEDED; ++k) {
		CHECK(PlayerCalls::CALLS[k].kind != PlayerCalls::Kind::kAsks);
	}
}

TEST("player calls: what takes the player's screen or controls counts, and the call that gives them back never does")
{
	using namespace PlayerCalls;
	struct Pair
	{
		std::string_view                 name;
		bool                             global;
		std::vector<std::optional<bool>> args;
	};
	const auto left = [](const Pair& a_call) {
		const auto call = Find(a_call.name, a_call.global);
		return call && Counts(*call, a_call.args);
	};
	const std::vector<std::optional<bool>> controls(11, false);
	auto                                   fighting = controls;
	fighting[1] = true;
	const std::vector<std::pair<Pair, Pair>> pairs{
		{ { "FadeOutGame", true, { true, true, true } }, { "FadeOutGame", true, { false, true, false } } },
		{ { "SetPlayerAIDriven", true, { true } }, { "SetPlayerAIDriven", true, { false } } },
		{ { "SetRestrained", false, { true } }, { "SetRestrained", false, { false } } },
		{ { "EnableMovement", false, { false } }, { "EnableMovement", false, { true } } },
		{ { "DisablePlayerControls", false, { true, true } }, { "EnablePlayerControls", false, { true, true } } },
		{ { "DisablePlayerControls", false, fighting }, { "DisablePlayerControls", false, controls } },  // all false: it takes nothing
		{ { "DisablePlayerControls", false, {} }, { "Delete", false, {} } },                             // the layer itself
		{ { "Apply", false, {} }, { "Remove", false, {} } },
		{ { "ApplyCrossFade", false, {} }, { "RemoveCrossFade", true, {} } },
	};
	for (const auto& [takes, gives] : pairs) {
		if (!left(takes) || left(gives)) {
			Test::Fail(__FILE__, __LINE__, std::format("{} and {}", takes.name, gives.name));
		}
	}
	// Two do both in one call: what they take off is taken off all the same.
	CHECK(Find("PopTo", false)->back == GivesBack::kItself);
	CHECK(Find("ApplyCrossFade", false)->back == GivesBack::kCrossFade);
}

TEST("quest filter: a live quest's flags are read as its record's: running says nothing of how it starts")
{
	using QuestFilter::RecordFlags;
	constexpr std::uint16_t RUNNING = 0x1, DONE = 0x2, REPEATS = 0x8, STARTS = 0x10, ONCE = 0x100;
	// The same quest before its start, while it runs and once it is over is the same one: its fingerprint, its kind.
	for (const std::uint16_t record : { std::uint16_t{ 0 }, ONCE, REPEATS, static_cast<std::uint16_t>(STARTS), static_cast<std::uint16_t>(STARTS | ONCE) }) {
		const auto before = RecordFlags(record);
		CHECK((RecordFlags(record | RUNNING) & 0x109) == (before & 0x109));
		CHECK((RecordFlags(record | DONE) & 0x109) == (before & 0x109));
		const auto story = [&](std::uint16_t a_live) { return QuestFilter::IsUntypedStory({ 0, RecordFlags(a_live), 3, true, false }); };
		CHECK(story(record | RUNNING) == story(record));
	}
	CHECK((RecordFlags(STARTS) & 0x1) != 0);
	CHECK((RecordFlags(RUNNING) & 0x1) == 0);
	CHECK(!QuestFilter::IsUntypedStory({ 0, RecordFlags(RUNNING), 3, true, false }));  // a job someone has now
	CHECK(QuestFilter::IsUntypedStory({ 0, RecordFlags(STARTS | RUNNING), 3, true, false }));
	// Nothing in the classifier's game half reads them past it.
	const auto  source = SourceTree::Read("src/game/QuestClassifierGame.cpp");
	std::size_t reads = 0;
	for (auto at = source.find("data.flags"); at != std::string::npos; at = source.find("data.flags", at + 1)) {
		++reads;
		const auto line = source.rfind('\n', at);
		CHECK(source.substr(line, at - line).find("RecordFlags(") != std::string::npos);
	}
	CHECK(reads > 0);
}

TEST("share work: work that throws is said to have failed, and is asked for again")
{
	std::string said;
	const auto  log = [&](const char* a_what) { said = a_what; };
	CHECK(ShareWork::Guarded([] {}, log));
	CHECK(!ShareWork::Guarded([] { throw std::runtime_error{ "a bad file" }; }, log));
	CHECK(said == "a bad file");
	CHECK(!ShareWork::Guarded([] { throw 5; }, log));

	ShareWork::Asking asking;
	CHECK(asking.Due(T0));
	asking.Asked(true, T0);
	CHECK(!asking.Due(T0 + 1h));  // under way
	asking.Failed(T0 + 1s);
	CHECK(!asking.Due(T0 + 2s));
	CHECK(asking.Due(T0 + 6s));
	asking.Asked(false, T0 + 6s);  // couldn't begin
	CHECK(asking.Due(T0 + 11s));
	for (int k = 0; k < 50; ++k) {
		asking.Failed(T0);
	}
	CHECK(asking.Due(T0 + ShareWork::Asking::LONGEST));
}

TEST("slices: work on the main thread is left at a yield once its share of the frame is used, and goes on in the next")
{
	struct Ticks
	{
		using duration = std::chrono::milliseconds;
		using time_point = std::chrono::time_point<Ticks, duration>;
		static time_point& At()
		{
			static time_point at;
			return at;
		}
		static time_point now() { return At(); }
	};
	std::vector<int> done;
	const auto       make = [](std::vector<int>& a_done) -> Slices::Work {
		for (int k = 0; k < 5; ++k) {
			a_done.push_back(k);
			Ticks::At() += 1ms;
			co_yield Slices::Next{};
		}
	};
	auto work = make(done);
	CHECK(!work.Run<Ticks>(2ms));
	CHECK(done.size() == 2);
	CHECK(!work.Run<Ticks>(2ms));
	CHECK(work.Run<Ticks>(2ms));
	CHECK((done == std::vector<int>{ 0, 1, 2, 3, 4 }));
	CHECK(work.Done());
	const auto bad = []() -> Slices::Work {
		co_yield Slices::Next{};
		throw std::runtime_error{ "torn" };
	};
	auto torn = bad();
	bool threw = false;
	try {
		torn.Run(1s);
	} catch (const std::runtime_error&) {
		threw = true;
	}
	CHECK(threw);
}

TEST("story runs: a stage that damages the workbench's own pieces is left to the host's game, called here by this game's own script")
{
	Protocol::StoryQuest quest{ .quest = QUEST };
	quest.stages.push_back({ .stage = 500 });
	quest.stages.push_back({ .stage = 600, .hostsBench = true });
	Protocol::StoryQuest other{ .quest = OTHER };
	other.stages.push_back({ .stage = 600 });
	const std::vector quests{ quest, other };

	HostsStages theirs;
	theirs.Set(quests, true);
	CHECK(theirs.Has({ QUEST, 600 }));   // the timer that 500 started here too
	CHECK(!theirs.Has({ QUEST, 500 }));  // what a script of ours sets otherwise goes on
	CHECK(!theirs.Has({ OTHER, 600 }));
	CHECK(theirs.SayIt({ QUEST, 600 }));
	CHECK(!theirs.SayIt({ QUEST, 600 }));
	theirs.Set(quests, true);  // the plan told again
	CHECK(!theirs.SayIt({ QUEST, 600 }));

	HostsStages ours;
	ours.Set(quests, false);  // we host, or nobody does: no other game would set it
	CHECK(!ours.Has({ QUEST, 600 }));

	// The link fails and is back: the plan is told again, and until it is checked the stage is still the host's.
	theirs.Set({}, true, true);
	CHECK(theirs.Has({ QUEST, 600 }));
	theirs.Set({}, true);  // checked, and the quest isn't shared any more
	CHECK(!theirs.Has({ QUEST, 600 }));
	theirs.Set(quests, true);

	theirs.Set({}, false);  // the session is left: this player's own game sets it as it always did
	CHECK(!theirs.Has({ QUEST, 600 }));

	// The first join: what is checked already is left out, though other quests of the plan are still to be.
	theirs.Set(quests, true, true);
	CHECK(theirs.Has({ QUEST, 600 }));
	theirs.Set(quests, false, true);  // nobody else hosts
	CHECK(!theirs.Has({ QUEST, 600 }));
}

TEST("story runs: the timer whose call was left out runs again, and nothing else is started")
{
	const auto hours = AgainFor("OnTimerGameTime"), seconds = AgainFor("ontimer");  // the game's names have no case
	REQUIRE(hours);
	REQUIRE(seconds);
	CHECK(hours->function == "StartTimerGameTime");
	CHECK(seconds->function == "StartTimer");
	CHECK(hours->after > 0);
	CHECK(seconds->after > 0);
	CHECK(!AgainFor("OnActivate"));
	CHECK(!AgainFor("Fragment_Stage_0500_Item_00"));
	CHECK(!AgainFor(""));
}
