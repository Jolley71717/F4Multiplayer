// Creatures that walk with an NPC our game runs are shared calm (game/LedCreatures.h, GitHub #813: a friend saw the host's
// provisioner walk the supply line and not its pack brahmin): which of our runtime creatures is one, and how many at once.

#include "Test.h"

#include "game/LedCreatures.h"
#include "Protocol.h"

using LedCreatures::Facts;
using LedCreatures::Verdict;

namespace
{
	// A supply line's brahmin: a creature, calm, linked to its provisioner (a plugin's NPC our game runs), a few steps behind.
	constexpr Facts Brahmin()
	{
		Facts facts;
		facts.creature = true;
		facts.leader = true;
		facts.leaderRunHere = true;
		facts.leaderNear = true;
		return facts;
	}

	template <class Change>
	constexpr Verdict With(Change a_change, std::size_t a_shared = 0)
	{
		auto facts = Brahmin();
		a_change(facts);
		return LedCreatures::Decide(facts, a_shared);
	}
}

TEST("led creatures: a provisioner's pack brahmin is shared calm")
{
	static_assert(LedCreatures::Led(Brahmin()));
	CHECK(LedCreatures::Decide(Brahmin(), 0) == Verdict::kShare);
	CHECK(LedCreatures::Decide(Brahmin(), LedCreatures::MAX_SHARED - 1) == Verdict::kShare);
}

TEST("led creatures: only a creature that walks with an NPC our game runs, beside it, and calm")
{
	// A person (a race the player talks to: a settler, a dog companion's DogmeatRace) is never led so: each game's quests make
	// their own people, and a copy would stand beside a friend's own.
	CHECK(With([](Facts& f) { f.creature = false; }) == Verdict::kNo);
	// A vertibird is ridden, never led.
	CHECK(With([](Facts& f) { f.vertibird = true; }) == Verdict::kNo);
	// One that fights or is hostile is a fight's spawn already (Spawns' own rule), not this one's.
	CHECK(With([](Facts& f) { f.fights = true; }) == Verdict::kNo);
	// Linked to no living actor (a workbench's brahmin is linked to the workbench; a dead provisioner leads nobody).
	CHECK(With([](Facts& f) { f.leader = false; }) == Verdict::kNo);
	// Its leader is run by a friend's game (ours mirrors it), or is a runtime NPC of ours no friend's game has.
	CHECK(With([](Facts& f) { f.leaderRunHere = false; }) == Verdict::kNo);
	// Its leader is far off or in another space: a link, but no lead.
	CHECK(With([](Facts& f) { f.leaderNear = false; }) == Verdict::kNo);
	CHECK(With([](Facts& f) { f.creature = false; f.leader = false; f.leaderRunHere = false; f.leaderNear = false; }) == Verdict::kNo);
}

TEST("led creatures: at most MAX_SHARED at once, past them one waits")
{
	CHECK(LedCreatures::Decide(Brahmin(), LedCreatures::MAX_SHARED) == Verdict::kWait);
	CHECK(LedCreatures::Decide(Brahmin(), LedCreatures::MAX_SHARED + 3) == Verdict::kWait);
	// One that is no led creature is never held for a place.
	CHECK(With([](Facts& f) { f.leaderRunHere = false; }, LedCreatures::MAX_SHARED) == Verdict::kNo);
	// The places are a few of a game's spawns: a fight still has most of its share.
	static_assert(LedCreatures::MAX_SHARED > 0 && LedCreatures::MAX_SHARED * 4 <= Protocol::MAX_SPAWNS_PER_PLAYER);
}

TEST("led creatures: near is the same space and within LEAD_RANGE, in 3D")
{
	CHECK(LedCreatures::Near(true, 0.0f, 0.0f, 0.0f));
	CHECK(LedCreatures::Near(true, 300.0f, -200.0f, 10.0f));  // a follow package's few steps behind
	CHECK(LedCreatures::Near(true, LedCreatures::LEAD_RANGE, 0.0f, 0.0f));
	CHECK(!LedCreatures::Near(true, LedCreatures::LEAD_RANGE + 1.0f, 0.0f, 0.0f));
	CHECK(!LedCreatures::Near(true, 1500.0f, 1500.0f, 0.0f));  // 2121 units off
	CHECK(!LedCreatures::Near(true, 0.0f, 0.0f, -LedCreatures::LEAD_RANGE - 1.0f));
	CHECK(!LedCreatures::Near(false, 0.0f, 0.0f, 0.0f));  // another cell or worldspace, however close the numbers
}
