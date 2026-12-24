#include "Test.h"
#include "game/StandInClimb.h"

using namespace std::chrono_literals;
using namespace StandInClimb;

namespace
{
	const Able able{ .standing = true, .seenFrom = 300.0f };

	Facts At(Phase a_phase, Duration a_since = 0ms)
	{
		Facts facts;
		facts.phase = a_phase;
		facts.since = a_since;
		facts.able = true;
		facts.settled = true;
		facts.on = true;
		facts.frame = true;
		facts.pieces = true;
		facts.friendAt = 60.0f;
		return facts;
	}
}

TEST("stand-in climb: it begins only as they get in, never for a friend first heard of in their armor")
{
	CHECK(Began(true, false, true));
	CHECK(!Began(false, false, true));  // joined, or loaded in, with them already in it
	CHECK(!Began(true, true, true));
	CHECK(!Began(true, true, false));
}

TEST("stand-in climb: only one standing on its feet, in our sight, climbs, one at a time")
{
	CHECK(Can(able));
	auto it = able;
	it.standing = false;
	CHECK(!Can(it));
	it = able;
	it.seated = true;
	CHECK(!Can(it));
	it = able;
	it.downed = true;
	CHECK(!Can(it));
	it = able;
	it.other = true;
	CHECK(!Can(it));
	it = able;
	it.seenFrom = SEEN + 1.0f;
	CHECK(!Can(it));
}

TEST("stand-in climb: the way in, step by step")
{
	auto facts = At(Phase::kWanted);
	facts.frame = false;
	CHECK(Next(facts) == Do::kNothing);  // their first status names no frame
	facts.frame = true;
	CHECK(Next(facts) == Do::kPickFrame);
	facts.pieces = false;
	CHECK(Next(facts) == Do::kNothing);  // the pieces in it come with their gear
	facts.since = PIECES_WAIT;
	CHECK(Next(facts) == Do::kPickFrame);  // a bare frame, or an older version that does not tell them

	facts = At(Phase::kFrame);
	CHECK(Next(facts) == Do::kNothing);  // its 3D is on its way
	facts.loaded = true;
	CHECK(Next(facts) == Do::kSetUp);
	facts.settled = false;  // dressed a moment ago: it waits, never gives the climb up for it
	CHECK(Next(facts) == Do::kNothing);
	facts.settled = true;
	facts.friendAt = AT_FRAME + 1.0f;  // they are still walking up to it
	CHECK(Next(facts) == Do::kNothing);
	facts.since = WALK_UP;
	CHECK(Next(facts) == Do::kSetUp);

	facts = At(Phase::kEntry);
	facts.entryAway = 40.0f;
	CHECK(Next(facts) == Do::kNothing);
	facts.entryAway = 2.0f;
	CHECK(Next(facts) == Do::kStart);
	facts.entryAway = 40.0f;
	facts.since = SETTLE;
	CHECK(Next(facts) == Do::kStart);
	facts.sits = true;
	CHECK(Next(facts) == Do::kClimbing);

	facts = At(Phase::kIn, 3s);
	facts.running = true;
	CHECK(Next(facts) == Do::kNothing);
	facts.in = true;
	CHECK(Next(facts) == Do::kNothing);  // switched in, the clip still carries it
	facts.running = false;
	CHECK(Next(facts) == Do::kDoneIn);
}

TEST("stand-in climb: the furniture start is asked with the set-up itself, then again only every so often until it sits")
{
	CHECK(AskStart(false, Duration{}));  // the set-up's frame: never a frame of it standing at the entry point first
	CHECK(!AskStart(true, Duration{}));
	CHECK(!AskStart(true, START_EVERY - 1ms));
	CHECK(AskStart(true, START_EVERY));
	// Put at the entry point by the set-up, the next frame finds it there: the start is due, and AskStart paces it.
	auto facts = At(Phase::kEntry);
	CHECK(Next(facts) == Do::kStart);
}

TEST("stand-in climb: wanting to sit is not climbing yet, so the furniture start is asked again until the entry idle plays")
{
	CHECK(!Took(0));
	CHECK(!Took(1));  // taken by the start, its idle not played: asked again
	CHECK(Took(2));
	CHECK(Took(3));
	CHECK(!Took(5));  // a bed's way of wanting to
	auto facts = At(Phase::kEntry, 500ms);
	facts.sits = Took(1);
	CHECK(Next(facts) == Do::kStart);
	facts.sits = Took(2);
	CHECK(Next(facts) == Do::kClimbing);
	// Never past it: the stand-in is switched into its frame at once, as before there was a climb.
	facts = At(Phase::kEntry, ENTRY_LIMIT + 1ms);
	facts.sits = Took(1);
	CHECK(Next(facts) == Do::kDrop);
}

TEST("stand-in climb: before it sits, whatever stops it leaves it to the switch at once")
{
	for (const auto phase : { Phase::kWanted, Phase::kFrame }) {
		auto facts = At(phase);
		facts.able = false;
		CHECK(Next(facts) == Do::kDrop);
		facts = At(phase);
		facts.on = false;
		CHECK(Next(facts) == Do::kDrop);
		facts = At(phase);
		facts.in = true;
		CHECK(Next(facts) == Do::kDrop);
		facts = At(phase);
		facts.apart = GONE + 1.0f;
		CHECK(Next(facts) == Do::kDrop);
	}
	CHECK(Next(At(Phase::kWanted, WANTED_LIMIT + 1ms)) == Do::kDrop);
	CHECK(Next(At(Phase::kFrame, FRAME_LIMIT + 1ms)) == Do::kDrop);
	CHECK(Next(At(Phase::kEntry, ENTRY_LIMIT + 1ms)) == Do::kDrop);
	auto facts = At(Phase::kFrame);
	facts.frame = false;  // gone from under it
	CHECK(Next(facts) == Do::kDrop);
	// Sitting at last as the time runs out: it climbs.
	facts = At(Phase::kEntry, ENTRY_LIMIT + 1ms);
	facts.sits = true;
	CHECK(Next(facts) == Do::kClimbing);
}

TEST("stand-in climb: stopped halfway, the stand-in is placed afresh, never left held")
{
	auto facts = At(Phase::kIn, IN_LIMIT + 1ms);
	facts.running = true;
	CHECK(Next(facts) == Do::kReplace);
	facts = At(Phase::kIn, 1s);
	facts.running = true;
	facts.apart = GONE + 1.0f;  // they travelled off
	CHECK(Next(facts) == Do::kReplace);
	facts = At(Phase::kIn, 1s);
	CHECK(Next(facts) == Do::kReplace);  // let go and not in: its climb is gone
	facts = At(Phase::kOut, OUT_LIMIT + 1ms);
	facts.in = facts.running = true;
	CHECK(Next(facts) == Do::kReplace);
	facts.in = facts.running = false;  // out, its own skeleton never back
	CHECK(Next(facts) == Do::kReplace);
	// They get out again while it still climbs in: it finishes first.
	facts = At(Phase::kIn, 1s);
	facts.running = true;
	facts.on = false;
	CHECK(Next(facts) == Do::kNothing);
}

TEST("stand-in climb: the way out begins as they begin theirs, from a settled frame")
{
	auto facts = At(Phase::kNone);
	facts.in = facts.ready = true;
	CHECK(Next(facts) == Do::kNothing);
	facts.leaving = true;
	CHECK(Next(facts) == Do::kBeginOut);
	facts.ready = false;  // switched in a moment ago, its skeleton on its way
	CHECK(Next(facts) == Do::kNothing);
	facts.ready = true;
	facts.able = false;
	CHECK(Next(facts) == Do::kNothing);
	facts.able = true;
	facts.settled = false;
	CHECK(Next(facts) == Do::kNothing);
	facts.settled = true;
	facts.on = false;  // out already: the switch at once (LeaveArmor)
	CHECK(Next(facts) == Do::kNothing);

	// Their status says they are out while the stand-in is still on its way: it goes on to the end.
	facts = At(Phase::kOut, 4s);
	facts.on = false;
	facts.in = facts.running = true;
	CHECK(Next(facts) == Do::kNothing);
	facts.in = facts.running = false;
	CHECK(Next(facts) == Do::kNothing);  // its 3D being rebuilt
	facts.ownSkeleton = true;
	CHECK(Next(facts) == Do::kDoneOut);
}

TEST("stand-in climb: out ahead of their status, it does not go straight back in, and does once they get in again")
{
	CHECK(Worn(true, false));
	CHECK(!Worn(true, true));
	CHECK(!Worn(false, false));
	CHECK(StillOut(true, true, true));
	CHECK(!StillOut(true, false, false));
	CHECK(!StillOut(true, true, false));
	CHECK(!StillOut(false, true, true));
}

TEST("stand-in climb: our own frame stays drawn until the one it climbs into is, and while it climbs out")
{
	CHECK(KeepsOthers(Phase::kWanted));
	CHECK(KeepsOthers(Phase::kFrame));
	CHECK(!KeepsOthers(Phase::kEntry));
	CHECK(!KeepsOthers(Phase::kIn));
	CHECK(KeepsOthers(Phase::kOut));
	CHECK(!KeepsOthers(Phase::kNone));
	CHECK(!Busy(Phase::kNone));
	CHECK(Busy(Phase::kWanted));
}

TEST("stand-in climb: our copy of their shared frame is covered once the one it climbs into is drawn")
{
	CHECK(!CoversShared(Phase::kWanted, true));
	CHECK(!CoversShared(Phase::kFrame, false));
	CHECK(CoversShared(Phase::kFrame, true));
	CHECK(CoversShared(Phase::kEntry, true));
	CHECK(CoversShared(Phase::kIn, true));
	CHECK(!CoversShared(Phase::kOut, true));
}

TEST("stand-in climb: climbed in, it keeps the frame's pieces on until their gear tells what they wear")
{
	CHECK(DressWaits(true, false, 0ms));
	CHECK(!DressWaits(true, true, 0ms));
	CHECK(!DressWaits(true, false, DRESS_WAIT));
	CHECK(!DressWaits(false, false, 0ms));  // switched in at once: nothing is on it yet
}
