#include "Test.h"

#include "game/HeldControls.h"
#include "game/OwnAction.h"
#include "game/StageRules.h"

#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <vector>

namespace
{
	using namespace std::chrono_literals;
	using StageRules::File;
	using StageRules::HOLDS;
	using StageRules::Situation;
	using StageRules::Verdict;

	constexpr std::uint32_t MS17 = 0x022A08;    // Human Error: the test in Covenant, 150 to 175
	constexpr std::uint32_t MS19 = 0x022A0A;    // Hole in the Wall: 60 to 70
	constexpr std::uint32_t DLC03MQ03 = 0x001B41;  // the eavesdropping in Acadia: 210 to 220

	const HeldControls::Clock::time_point START = HeldControls::Clock::time_point{} + 1h;

	// One player's game: the held-controls rows by their quest, as QuestSync drives them. A friend's stage is judged by
	// StageRules::Judge as it is there, and what is set runs as the game's scripts do: the taking stage takes the
	// movement, the giving stage gives it back.
	struct Game
	{
		std::map<std::pair<std::uint32_t, std::uint16_t>, bool> done;
		std::set<std::uint32_t>                                 running{ MS17, MS19, DLC03MQ03 };
		std::map<std::uint32_t, std::string>                    session;  // the others in it, by id
		std::set<std::uint32_t>                                 playing;  // the quests whose scene plays here
		bool                                                    taken = false;
		HeldControls::Watch                                     watch;
		HeldControls::Clock::time_point                         now = START;
		std::vector<HeldControls::Watch::Due>                   gave;

		bool Done(std::uint32_t a_quest, std::uint16_t a_stage) { return done[{ a_quest, a_stage }]; }

		void Set(File a_file, std::uint32_t a_quest, std::uint16_t a_stage)
		{
			if (std::exchange(done[{ a_quest, a_stage }], true)) {
				return;
			}
			if (StageRules::HoldTaking(a_file, a_quest, a_stage)) {
				taken = true;
			}
			if (StageRules::HoldGiving(a_file, a_quest, a_stage)) {
				taken = false;
			}
		}

		Verdict Hear(File a_file, std::uint32_t a_quest, std::uint16_t a_stage, std::uint32_t a_from, bool a_live, bool a_near)
		{
			Situation at{ .sharedStory = true, .live = a_live, .nearFriend = a_near, .followable = a_live && session.contains(a_from) };
			if (const auto hold = StageRules::HoldGiving(a_file, a_quest, a_stage)) {
				at.gives = Done(a_quest, hold->takes);
			}
			const auto verdict = StageRules::Judge(StageRules::Find(a_file, a_quest, a_stage), at);
			if (verdict == Verdict::kSet) {
				if (const auto hold = StageRules::HoldTaking(a_file, a_quest, a_stage)) {
					watch.Took(*hold, a_from, session.contains(a_from) ? session[a_from] : std::string{});
				}
				Set(a_file, a_quest, a_stage);
			}
			return verdict;
		}

		void Play(HeldControls::Clock::duration a_for, bool a_paused = false)
		{
			for (const auto end = now + a_for; now < end;) {
				now += 500ms;
				const auto due = watch.Poll(
					now, a_paused,
					[&](const StageRules::HoldRow& a_row) {
						return HeldControls::Facts{ running.contains(a_row.quest), Done(a_row.quest, a_row.takes), Done(a_row.quest, a_row.gives), taken,
							playing.contains(a_row.quest) };
					},
					[&](std::uint32_t a_id) { return session.contains(a_id) ? session[a_id] : std::string{}; },
					[&](const std::string& a_name) { return std::ranges::any_of(session, [&](const auto& a_player) { return a_player.second == a_name; }); });
				for (const auto& back : due) {
					gave.push_back(back);
					Set(static_cast<File>(HOLDS[back.row].file), HOLDS[back.row].quest, HOLDS[back.row].gives);
				}
			}
		}
	};
}

TEST("held controls: the table is sorted, its giving stages come after the taking ones, and none is a lock's or a memory's")
{
	const auto key = [](const StageRules::HoldRow& a_row) { return std::tuple{ a_row.file, a_row.quest, a_row.takes }; };
	CHECK(std::ranges::is_sorted(HOLDS, {}, key));
	CHECK(std::ranges::adjacent_find(HOLDS, {}, key) == std::end(HOLDS));
	for (const auto& row : HOLDS) {
		const auto file = static_cast<File>(row.file);
		CHECK(row.gives > row.takes);
		CHECK(!StageRules::FindLock(file, row.quest, row.takes));
		CHECK(!StageRules::FindSolo(file, row.quest, row.takes));
		CHECK(!StageRules::FindSolo(file, row.quest, row.gives));
		CHECK(StageRules::HoldGiving(file, row.quest, row.gives) == &row);
	}
	// What nothing gives back is never set from a friend's.
	CHECK(StageRules::IsOwn(File::kFallout4, 0x0229F7, 17));
}

TEST("held controls: what gives them back is set wherever the taking stage is done, live or caught up, near or far")
{
	for (const auto& row : HOLDS) {
		const auto rule = StageRules::Find(static_cast<File>(row.file), row.quest, row.gives);
		for (const bool live : { true, false }) {
			for (const bool nearFriend : { true, false }) {
				CHECK(StageRules::Judge(rule, { .sharedStory = true, .live = live, .nearFriend = nearFriend, .gives = true, .followable = live }) == Verdict::kSet);
				CHECK(StageRules::Judge(rule, { .sharedStory = true, .live = live, .nearFriend = nearFriend, .held = true, .gives = true }) == Verdict::kSet);
			}
		}
		// A player it took nothing from is asked as before.
		if (rule && (rule->flags & StageRules::kMoves)) {
			CHECK(StageRules::Judge(rule, { .sharedStory = true, .live = false }) == Verdict::kSkip);
			CHECK(StageRules::Judge(rule, { .sharedStory = true, .live = true, .followable = true }) == Verdict::kOffer);
		}
	}
}

TEST("held controls: three players, one takes, one is held beside them, one is far; the first leaves, and only the held one is freed")
{
	Game beside;
	Game away;
	for (auto* game : { &beside, &away }) {
		game->session = { { 1, "Ann" }, { game == &beside ? 3u : 2u, "Other" } };
	}
	CHECK(beside.Hear(File::kFallout4, MS17, 150, 1, true, true) == Verdict::kSet);
	CHECK(away.Hear(File::kFallout4, MS17, 150, 1, true, false) == Verdict::kOffer);
	CHECK(beside.taken);
	CHECK(!away.taken);
	beside.Play(20s);
	away.Play(20s);
	beside.session.erase(1);
	away.session.erase(1);
	beside.Play(HeldControls::NOBODY_FOR - 2s);
	CHECK(beside.taken);
	beside.Play(4s);
	away.Play(10min);
	CHECK(!beside.taken);
	REQUIRE(beside.gave.size() == 1);
	CHECK(beside.gave[0].gone);
	CHECK(beside.gave[0].from == "Ann");
	CHECK(beside.Done(MS17, 175));
	CHECK(away.gave.empty());
	CHECK(!away.Done(MS17, 175));
	beside.Play(10min);
	CHECK(beside.gave.size() == 1);
}

TEST("held controls: the friend's own giving stage frees the one held beside them, and nothing is set twice")
{
	Game game;
	game.session = { { 1, "Ann" } };
	CHECK(game.Hear(File::kCoast, DLC03MQ03, 210, 1, true, true) == Verdict::kSet);
	game.Play(90s);
	CHECK(game.taken);
	// Gone far from them by then, or heard long after: set all the same.
	CHECK(game.Hear(File::kCoast, DLC03MQ03, 220, 1, true, false) == Verdict::kSet);
	CHECK(!game.taken);
	game.Play(10min);
	CHECK(game.gave.empty());
}

TEST("held controls: a friend whose connection drops and is back within the minute, with another id, has not left")
{
	Game game;
	game.session = { { 1, "Ann" }, { 2, "Ben" } };
	game.Hear(File::kFallout4, MS19, 60, 1, true, true);
	for (std::uint32_t id = 5; id < 8; ++id) {
		std::erase_if(game.session, [](const auto& a_player) { return a_player.second == "Ann"; });
		game.Play(40s);
		game.session[id] = "Ann";
		game.Play(5s);
	}
	CHECK(game.gave.empty());
	CHECK(game.taken);
	// Our own connection dropping for a moment empties the session the same way.
	const auto others = std::exchange(game.session, {});
	game.Play(8s);
	game.session = others;
	game.Play(5s);
	CHECK(game.gave.empty());
	// Back, but never at the end of the scene: they are held no longer than AT_MOST.
	game.Play(HeldControls::AT_MOST);
	CHECK(!game.taken);
	REQUIRE(game.gave.size() == 1);
	CHECK(!game.gave[0].gone);
}

TEST("held controls: a menu or a loading screen is no time held")
{
	Game game;
	game.session = { { 1, "Ann" } };
	game.Hear(File::kFallout4, MS17, 150, 1, true, true);
	game.session.clear();
	game.Play(20min, true);
	CHECK(game.gave.empty());
	game.Play(HeldControls::NOBODY_FOR + 1s);
	CHECK(game.gave.size() == 1);
}

TEST("held controls: one who joins again already stuck is freed, by the session's stage or by their own game")
{
	// The save has 150 done and the controls taken; a load doesn't give them back.
	const auto stuck = [] {
		Game game;
		game.done[{ MS17, 150 }] = true;
		game.taken = true;
		game.watch.Clear();
		return game;
	};
	// The session has the giving stage: caught up, which skipped it before.
	auto caughtUp = stuck();
	caughtUp.session = { { 1, "Ann" } };
	CHECK(caughtUp.Hear(File::kFallout4, MS17, 175, 0, false, false) == Verdict::kSet);
	CHECK(!caughtUp.taken);
	// It hasn't (the friend left before it), or the save is loaded alone: after a minute of play.
	auto alone = stuck();
	alone.Play(HeldControls::NOBODY_FOR + 1s);
	CHECK(!alone.taken);
	REQUIRE(alone.gave.size() == 1);
	CHECK(alone.gave[0].from.empty());
}

TEST("held controls: a player in the scene themselves is left to it, and one who can move is left alone")
{
	Game own;  // their own test or eavesdropping, which takes a few minutes
	own.Set(File::kCoast, DLC03MQ03, 210);
	own.playing = { DLC03MQ03 };
	own.Play(HeldControls::SCENE_AT_MOST - 10s);
	CHECK(own.gave.empty());
	CHECK(own.taken);
	own.Play(20s);  // a scene that never ends here holds nobody for good
	CHECK(!own.taken);

	Game free;  // an old save past it, whose giving stage was never set: nothing is taken
	free.done[{ MS17, 150 }] = true;
	free.Play(30min);
	CHECK(free.gave.empty());

	Game over;  // the quest is over
	over.Set(File::kFallout4, MS17, 150);
	over.running.clear();
	over.Play(30min);
	CHECK(over.gave.empty());
}

TEST("held controls: Show No Mercy's flight makes only its own passenger a ghost, and a friend who lands first doesn't end it in flight")
{
	constexpr std::uint32_t BOS202 = 0x0537FF;
	for (const bool live : { true, false }) {
		CHECK(StageRules::Judge(StageRules::Find(File::kFallout4, BOS202, 30), { .sharedStory = true, .live = live, .nearFriend = true }) == Verdict::kSkip);
	}
	const auto landing = OwnAction::Find(File::kFallout4, BOS202, 50);
	REQUIRE(landing != nullptr);
	CHECK(landing->kind == OwnAction::Kind::kAboard);
	CHECK(landing->ride == 13);
	OwnAction::Holds holds;
	holds.Tick(START, false);
	CHECK(holds.Judge(1, *landing, { .rideHere = true, .riding = true }).held);
	CHECK(!holds.Judge(1, *landing, { .rideHere = true, .riding = false }).held);
	// A ghost is not on the clock: only its landing ends it (HOLDS says controls = false).
	Game game;
	game.running = { BOS202 };
	game.done[{ BOS202, 30 }] = true;
	game.taken = true;
	game.Play(30min);
	CHECK(game.gave.empty());
}

TEST("held controls: three players, the friend stays past 4 min; the held one is freed once, and her later end goes on in all three games")
{
	// Ann (1) is in her test, Ben is held beside her, Cat is far. Ben's game frees him, and the 180 its script sets is heard
	// by both. Ann's own 175 still ends her scene, and changes nothing in the others' games.
	Game ann, ben, cat;
	ann.session = { { 2, "Ben" }, { 3, "Cat" } };
	ben.session = { { 1, "Ann" }, { 3, "Cat" } };
	cat.session = { { 1, "Ann" }, { 2, "Ben" } };
	ann.Set(File::kFallout4, MS17, 150);
	ann.playing = { MS17 };
	CHECK(ben.Hear(File::kFallout4, MS17, 150, 1, true, true) == Verdict::kSet);
	CHECK(cat.Hear(File::kFallout4, MS17, 150, 1, true, false) == Verdict::kOffer);
	for (auto* game : { &ann, &ben, &cat }) {
		game->Play(HeldControls::AT_MOST + 1s);
	}
	REQUIRE(ben.gave.size() == 1);
	CHECK(!ben.gave[0].gone);
	CHECK(!ben.taken);
	ben.Set(File::kFallout4, MS17, 180);
	CHECK(ann.Hear(File::kFallout4, MS17, 180, 2, true, true) == Verdict::kSet);
	CHECK(cat.Hear(File::kFallout4, MS17, 180, 2, true, false) == Verdict::kSet);
	CHECK(ann.taken);  // her own scene goes on
	CHECK(ann.gave.empty());
	ann.Set(File::kFallout4, MS17, 175);
	CHECK(!ann.taken);
	ben.Hear(File::kFallout4, MS17, 175, 1, true, true);
	ben.Play(10min);
	cat.Play(10min);
	CHECK(ben.gave.size() == 1);
	CHECK(!ben.taken);
	CHECK(cat.gave.empty());
	CHECK(!cat.taken);
}

TEST("held controls: a test a fight ends gives them back without its stage, and a long talk later sets nothing")
{
	// Ben is in Covenant's test when Ann, beside him, turns the town (90). The fight ends his scene, whose end unlocks him, and
	// the test's own 175 never comes. A talk of his later can have the movement off too.
	const auto fought = [] {
		Game ben;
		ben.session = { { 1, "Ann" }, { 3, "Cat" } };
		ben.Hear(File::kFallout4, MS17, 150, 1, true, true);
		ben.playing = { MS17 };
		ben.Play(30s);
		ben.playing.clear();
		ben.taken = false;  // the scene's end fragment
		return ben;
	};
	for (const bool annStays : { true, false }) {
		auto ben = fought();
		if (!annStays) {
			ben.session.erase(1);
		}
		ben.Play(HeldControls::FREE_FOR + 1s);
		ben.taken = true;  // a talk that has it off, or a script's own lock
		ben.Play(20min);
		CHECK(ben.gave.empty());
		CHECK(!ben.Done(MS17, 175));
	}
	// The same after a load, when whose stage took them isn't known any more.
	auto loaded = fought();
	loaded.watch.Clear();
	loaded.Play(HeldControls::FREE_FOR + 1s);
	loaded.taken = true;
	loaded.Play(20min);
	CHECK(loaded.gave.empty());
	// A moment able to move is no end of it: the script that takes them can run a little after its stage reads done.
	Game late;
	late.done[{ MS17, 150 }] = true;
	late.Play(3s);
	late.taken = true;
	late.Play(HeldControls::NOBODY_FOR + 1s);
	CHECK(late.gave.size() == 1);
	// And a scene that ends without giving them back is still made up for.
	Game stuck;
	stuck.Set(File::kFallout4, MS17, 150);
	stuck.playing = { MS17 };
	stuck.Play(30s);
	stuck.playing.clear();
	stuck.Play(HeldControls::NOBODY_FOR + 1s);
	CHECK(!stuck.taken);
}
