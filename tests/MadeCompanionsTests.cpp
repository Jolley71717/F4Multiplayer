// Companions a game makes at run time are shared (game/MadeCompanions.h, GitHub #927: a robot built at the robot workbench
// stood in its builder's game alone): which of our runtime NPCs is one, how many at once, and which copies can't be talked to.

#include "Test.h"

#include "game/MadeCompanions.h"
#include "Protocol.h"

using MadeCompanions::Facts;
using MadeCompanions::MAX_SHARED;
using MadeCompanions::Verdict;

namespace
{
	constexpr Facts BUILT{ .alive = true, .canBe = true };
	constexpr Facts RECRUITED{ .alive = true, .current = true, .been = true, .canBe = true };
	constexpr Facts DISMISSED{ .alive = true, .been = true, .canBe = true };
}

TEST("made companions: a built robot is shared calm, before it is recruited, while it follows and once dismissed")
{
	for (const auto& facts : { BUILT, RECRUITED, DISMISSED }) {
		CHECK(MadeCompanions::Decide(facts, 0) == Verdict::kShare);
		CHECK(MadeCompanions::Decide(facts, MAX_SHARED - 1) == Verdict::kShare);
	}
}

TEST("made companions: any one sign is enough (a mod's companion whose record lists no faction)")
{
	CHECK(MadeCompanions::Decide({ .alive = true, .current = true }, 0) == Verdict::kShare);
	CHECK(MadeCompanions::Decide({ .alive = true, .been = true }, 0) == Verdict::kShare);
	CHECK(MadeCompanions::Decide({ .alive = true, .canBe = true }, 0) == Verdict::kShare);
}

TEST("made companions: any other runtime NPC is left to the other rules, fighting or not")
{
	CHECK(MadeCompanions::Decide({ .alive = true }, 0) == Verdict::kNo);
	CHECK(MadeCompanions::Decide({ .alive = true, .fights = true }, 0) == Verdict::kNo);
}

TEST("made companions: a dead or downed one is not offered")
{
	for (auto facts : { BUILT, RECRUITED, DISMISSED }) {
		facts.alive = false;
		CHECK(MadeCompanions::Decide(facts, 0) == Verdict::kNo);
	}
}

TEST("made companions: past the cap the calm ones wait, never the one that follows nor one that fights")
{
	CHECK(MadeCompanions::Decide(BUILT, MAX_SHARED) == Verdict::kWait);
	CHECK(MadeCompanions::Decide(DISMISSED, MAX_SHARED + 5) == Verdict::kWait);
	CHECK(MadeCompanions::Decide(RECRUITED, MAX_SHARED) == Verdict::kShare);
	auto fights = DISMISSED;
	fights.fights = true;
	CHECK(MadeCompanions::Decide(fights, MAX_SHARED) == Verdict::kShare);
	static_assert(MAX_SHARED > 0 && MAX_SHARED * 4 <= Protocol::MAX_SPAWNS_PER_PLAYER);
}

TEST("made companions: a friend's living one can't be talked to here, its corpse can be searched")
{
	for (auto facts : { BUILT, RECRUITED, DISMISSED }) {
		CHECK(MadeCompanions::BlocksCopy(facts));
		facts.alive = false;
		CHECK(!MadeCompanions::BlocksCopy(facts));
	}
	CHECK(!MadeCompanions::BlocksCopy({ .alive = true }));
	CHECK(!MadeCompanions::BlocksCopy({ .alive = true, .fights = true }));
}

TEST("made companions: the log names what it is to our player, the nearest tie first")
{
	CHECK(MadeCompanions::Name(RECRUITED) == "our companion");
	CHECK(MadeCompanions::Name(DISMISSED) == "a companion of ours, dismissed");
	CHECK(MadeCompanions::Name(BUILT) == "one that can be a companion");
	CHECK(MadeCompanions::Name({}) == "no companion");
}
