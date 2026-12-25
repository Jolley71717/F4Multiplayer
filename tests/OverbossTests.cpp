#include "Test.h"

#include "Protocol.h"
#include "ServerFixture.h"
#include "game/OverbossRules.h"
#include "game/QuestFilter.h"
#include "game/StageRules.h"

#include <algorithm>
#include <chrono>
#include <iterator>
#include <limits>
#include <thread>
#include <vector>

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

TEST("overboss: a copy's shield follows the game that runs him")
{
	const auto     T0 = Clock::time_point{} + 1h;
	ShieldFollower follow;
	CHECK(!follow.Step(0.0f, T0));  // no word yet: the script here goes its own way

	// The missed shot of 2026-12-25: down there, still up here. At once, he is open for a few seconds only.
	follow.Hear(1.0f, T0);
	CHECK(follow.Step(0.0f, T0) == 1.0f);
	CHECK(!follow.Step(0.0f, T0 + 500ms));  // the script runs later: not called again at once
	CHECK(follow.Step(0.0f, T0 + 1s) == 1.0f);
	CHECK(!follow.Step(1.0f, T0 + 3s));  // it took

	// It comes back there step by step, faster or slower than here.
	follow.Hear(0.5f, T0 + 3s);
	CHECK(follow.Step(0.9f, T0 + 3s) == 0.5f - 0.9f);
	CHECK(!follow.Step(0.5f, T0 + 4s));
	CHECK(!follow.Step(0.3f, T0 + 5s));
	CHECK(follow.Step(0.1f, T0 + 6s) == 1.0f);

	// Its last bit there, and ours is up already: it is about to be there too.
	follow.Hear(0.2f, T0 + 7s);
	CHECK(!follow.Step(0.0f, T0 + 7s));
	CHECK(!follow.Step(0.0f, T0 + 8s));
	CHECK(follow.Step(0.0f, T0 + 8500ms) == 1.0f);
	follow.Hear(0.0f, T0 + 9s);
	CHECK(!follow.Step(0.0f, T0 + 9s));

	// Up there and down here: put up.
	follow.Hear(0.0f, T0 + 10s);
	CHECK(!follow.Step(0.4f, T0 + 10s));
	CHECK(follow.Step(0.4f, T0 + 12s) == -100.0f);
	CHECK(!follow.Step(0.0f, T0 + 13s));

	// An old word holds no more, nor one from before he changed hands.
	CHECK(!follow.Step(0.4f, T0 + 21s));
	CHECK(!follow.Step(0.4f, T0 + 30s));
	follow.Hear(0.0f, T0 + 31s);
	follow.Forget();
	CHECK(!follow.Step(0.4f, T0 + 31s));
	CHECK(!follow.Step(0.4f, T0 + 34s));
}

TEST("overboss: his shield is said as it turns, as it comes back, and now and then")
{
	const auto T0 = Clock::time_point{} + 1h;
	ShieldSay  say;
	CHECK(say.Due(0.0f, T0));
	CHECK(!say.Due(0.0f, T0 + 1s));
	CHECK(say.Due(1.0f, T0 + 1500ms));
	CHECK(!say.Due(0.95f, T0 + 2s));
	CHECK(say.Due(0.85f, T0 + 2500ms));
	CHECK(say.Due(0.85f, T0 + 5500ms));
	CHECK(say.Due(0.04f, T0 + 6s));
	CHECK(say.Due(0.0f, T0 + 6500ms));  // a small step, but up
	say.Forget();
	CHECK(say.Due(0.0f, T0 + 6600ms));
}

TEST("overboss: his shield is passed on from the game that runs him alone, while he lives")
{
	using namespace TestServer;
	using MT = Protocol::MessageType;
	constexpr std::uint32_t COLTER = 0x0400A52F;
	Fixture                 f;
	REQUIRE(f.Join(1, Fixture::MakeHello("Alice")));
	REQUIRE(f.Join(2, Fixture::MakeHello("Bob")));
	const auto told = [&](PeerId a_peer) {
		REQUIRE(f.fake->Settle());
		std::this_thread::sleep_for(100ms);
		std::vector<Protocol::BossShield> out;
		for (const auto& packet : f.fake->Take(a_peer)) {
			if (Protocol::PeekType(packet) == MT::kBossShield) {
				const auto msg = Protocol::DecodeBossShield(packet);
				REQUIRE(msg);
				out.push_back(*msg);
			}
		}
		return out;
	};
	const Protocol::BossShield down{ COLTER, 1.0f };
	f.fake->Deliver(1, Protocol::Encode(down));  // nobody runs him
	CHECK(told(2).empty());
	f.fake->Deliver(1, Protocol::Encode(std::vector<Protocol::ActorClaim>{ { COLTER, Protocol::ClaimReason::kUnowned } }));
	f.fake->Deliver(1, Protocol::Encode(down));
	CHECK((told(2) == std::vector{ down }));
	CHECK(told(1).empty());
	f.fake->Deliver(2, Protocol::Encode(Protocol::BossShield{ COLTER, 0.0f }));  // a copy's
	CHECK(told(1).empty());
	f.fake->Deliver(1, Protocol::Encode(Protocol::ActorDeath{ COLTER, 0, true }, MT::kReportDeath));
	f.fake->Deliver(1, Protocol::Encode(down));
	CHECK(told(2).empty());

	for (const float bad : { -0.1f, 1.1f, std::numeric_limits<float>::quiet_NaN() }) {
		CHECK(!Protocol::DecodeBossShield(Protocol::Encode(Protocol::BossShield{ COLTER, bad })));
	}
	CHECK(!Protocol::DecodeBossShield(Protocol::Encode(Protocol::BossShield{ 0, 1.0f })));
}
