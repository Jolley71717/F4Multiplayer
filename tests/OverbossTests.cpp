#include "Test.h"

#include "game/OverbossRules.h"
#include "game/QuestFilter.h"
#include "game/StageRules.h"

#include <algorithm>
#include <iterator>

// Overboss Colter's fight for every player in the arena (GitHub #1257).
namespace
{
	using namespace OverbossRules;
	using namespace std::chrono_literals;

	// A game whose player stands in Cola-Cars after the speech, nobody in the arena yet.
	Stages Ready()
	{
		return { .running = true, .storyGun = true, .gunTaken = true, .ready = true };
	}

	constexpr Spot BOSS_AT{ -2142.0f, -361.0f, -32.0f };
}

TEST("overboss: a friend's fight starts here too, only once this game is ready for it and its player is there")
{
	auto stages = Ready();
	CHECK(!Next(stages, true));
	stages.storyFight = true;  // a friend walked in, or shot him
	CHECK(Next(stages, true) == FIGHT);
	CHECK(!Next(stages, false));  // the arena's music would play across the map
	stages.ready = false;         // he is a ghost still, and the shield's script does not listen
	CHECK(!Next(stages, true));
	stages.ready = true;
	stages.fight = true;  // once
	CHECK(!Next(stages, true));
	CHECK(FightOn(stages));
	stages = Ready();
	stages.storyFight = true;
	stages.running = false;  // the Gauntlet is over here, or was never begun
	CHECK(!Next(stages, true));
}

TEST("overboss: a friend seen in the arena starts the fight here, though their story stage never came")
{
	auto stages = Ready();
	stages.friendIn = true;  // they stepped in moments after our 700: their 710 was taken for a scene's doing
	CHECK(Next(stages, true) == FIGHT);
	CHECK(!Next(stages, false));
	stages.ready = false;
	CHECK(!Next(stages, true));
	stages = Ready();
	stages.friendIn = stages.killed = true;  // he is dead here
	CHECK(!Next(stages, true));
}

TEST("overboss: his death and the open gates come in every game, so nobody is shut in, wherever they are")
{
	auto stages = Ready();
	stages.storyFight = stages.fight = true;
	stages.storyKilled = true;
	CHECK(!FightOn(stages));
	CHECK(Next(stages, false) == KILLED);
	stages.killed = true;
	CHECK(!Next(stages, true));  // the gates wait for Gage, as in the game
	stages.storyOpen = true;
	CHECK(Next(stages, false) == DOORS);
	stages.doors = true;
	CHECK(!Next(stages, true));

	// One who joins after it all: the death first, the gates after, the fight never.
	Stages late{ .running = true, .storyGun = true, .storyFight = true, .storyKilled = true, .storyOpen = true, .ready = true };
	CHECK(Next(late, true) == KILLED);
	late.killed = true;
	CHECK(Next(late, true) == DOORS);
}

TEST("overboss: no stage set here is one that shuts a gate, moves or traps a player")
{
	for (const int stage : { int{ FIGHT }, int{ KILLED }, int{ DOORS } }) {
		for (const int bad : { 100, 300, 410, 800, 900, 1000, 1210, 1400, 1510, 2500 }) {
			CHECK(stage != bad);
		}
	}
	// The Gauntlet's own quest stays each game's, and the story's stages it follows are shared, none of them held back.
	CHECK(!QuestFilter::IsSilent(3, GAUNTLET));
	for (const std::uint16_t stage : { STORY_GUN, STORY_FIGHT, STORY_KILLED, STORY_OPEN }) {
		CHECK(StageRules::Find(StageRules::File::kNukaWorld, STORY, stage) == nullptr);
	}
}

TEST("overboss: each player is handed their own gun once")
{
	const GunFacts here{ .inCell = true, .up = true, .lying = true };
	auto           stages = Ready();
	stages.gunTaken = false;
	CHECK(GunDue(stages, here));
	stages.storyGun = false;  // nobody took one yet: it is theirs to take
	CHECK(!GunDue(stages, here));
	stages.storyGun = true;
	auto facts = here;
	facts.inCell = false;
	CHECK(!GunDue(stages, facts));
	facts = here;
	facts.up = false;
	CHECK(!GunDue(stages, facts));
	facts = here;
	facts.lying = false;  // not in the world: nothing is made from nothing
	CHECK(!GunDue(stages, facts));
	facts = here;
	facts.holds = true;
	CHECK(!GunDue(stages, facts));
	// Taken (their 1250, which the save keeps), then dropped and lying there: not handed back.
	stages.gunTaken = true;
	CHECK(!GunDue(stages, here));
	stages.gunTaken = false;
	stages.storyKilled = true;
	CHECK(!GunDue(stages, here));
}

TEST("overboss: he is sent at everyone in the arena and nobody in the rooms beside it")
{
	CHECK(Targeted(true, true, { -1309, -9, -32 }));  // where the report's friend fought him
	CHECK(Targeted(true, true, { -1097, 759, 0 }));
	CHECK(Targeted(true, true, BOSS_AT));
	CHECK(!Targeted(true, false, { -1309, -9, -32 }));   // down
	CHECK(!Targeted(false, true, { -1309, -9, -32 }));   // another cell with the same numbers
	CHECK(!Targeted(true, true, { -688, -189, 0 }));     // before the gate
	CHECK(!Targeted(true, true, { -1349, -1517, 6 }));   // at the gun, nearer to him than the arena's far end
	CHECK(!Targeted(true, true, { -2544, -1280, 384 }));  // in the overlook
}

TEST("overboss: a friend's water shot counts where it burst on him")
{
	CHECK(WaterHit(BOSS_AT, BOSS_AT));
	CHECK(WaterHit({ BOSS_AT.x + 60, BOSS_AT.y - 40, BOSS_AT.z + 110 }, BOSS_AT));
	CHECK(!WaterHit({ BOSS_AT.x + 200, BOSS_AT.y, BOSS_AT.z + 60 }, BOSS_AT));
	CHECK(!WaterHit({ BOSS_AT.x, BOSS_AT.y, BOSS_AT.z + 300 }, BOSS_AT));
	CHECK(!WaterHit({ BOSS_AT.x, BOSS_AT.y, BOSS_AT.z - 100 }, BOSS_AT));
}

TEST("overboss: the short circuit's scene is ended for a copy only, once it has dropped the shield")
{
	// The script listens for the next hit only from a scene's end, in each of the three.
	for (const std::uint32_t scene : { 0x00A54Eu, 0x00A550u, 0x00A551u }) {
		CHECK(std::ranges::find(DISCHARGES, scene) != std::end(DISCHARGES));
	}
	CHECK(!EndsScene(true, LAST_PHASE, 3s));
	CHECK(EndsScene(true, LAST_PHASE, 4s));
	CHECK(!EndsScene(true, 1, 4s));   // the shield is not down yet
	CHECK(EndsScene(true, 1, 10s));   // stuck: the script must listen again
	CHECK(!EndsScene(false, LAST_PHASE, 60s));  // his own game ends it itself
}
