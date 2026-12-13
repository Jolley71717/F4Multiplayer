// When a conversation holding our player with no way to answer or leave is ended (StalledDialogue.h): input off and
// nothing moving for STALL (FOREIGN when its speaker or scene is another game's), again with its scene stopped if another
// game's scene opens it anew (never one of our own game), and never while the player can answer or something moves. A
// stopped game holds the wait where it is.

#include "Test.h"

#include "game/StalledDialogue.h"

using namespace std::chrono_literals;

namespace
{
	using StalledDialogue::Clock;
	using StalledDialogue::Step;

	constexpr std::uint32_t CODSWORTH = 0x0001CA7D;
	constexpr std::uint32_t PRESTON = 0x0001A4D7;
	constexpr std::uint32_t SCENE = 0x00056898;
	constexpr std::uint32_t OTHER_SCENE = 0x0002A0B1;

	// Codsworth's conversation, its scene at phase 2, waiting with input off.
	StalledDialogue::Facts Held(bool a_foreign = false)
	{
		return { .open = true, .speaker = CODSWORTH, .scene = SCENE, .phase = 2, .foreign = a_foreign };
	}

	// Updates every 100 ms from a_from up to (not including) a_to; true if any said to end.
	bool AnyEnd(StalledDialogue::Watch& a_watch, const StalledDialogue::Facts& a_facts, Clock::time_point a_from, Clock::time_point a_to)
	{
		for (auto t = a_from; t < a_to; t += 100ms) {
			if (a_watch.Update(a_facts, t) != Step::kWait) {
				return true;
			}
		}
		return false;
	}
}

TEST("stalled dialogue: a conversation held with input off and nothing moving is ended after STALL, once")
{
	StalledDialogue::Watch watch;
	const auto             t0 = Clock::now();
	CHECK(watch.Update(Held(), t0) == Step::kWait);
	CHECK(!AnyEnd(watch, Held(), t0 + 100ms, t0 + StalledDialogue::STALL));
	CHECK(watch.Update(Held(), t0 + StalledDialogue::STALL) == Step::kEnd);
	CHECK(watch.Ends() == 1);
	CHECK(watch.Total() == 1);
	// It closed: nothing more.
	CHECK(watch.Update({}, t0 + StalledDialogue::STALL + 100ms) == Step::kWait);
	CHECK(watch.Stalled() == Clock::duration{});
}

TEST("stalled dialogue: one whose speaker or scene is another game's is ended after FOREIGN")
{
	StalledDialogue::Watch watch;
	const auto             t0 = Clock::now();
	CHECK(!AnyEnd(watch, Held(true), t0, t0 + StalledDialogue::FOREIGN));
	CHECK(watch.Update(Held(true), t0 + StalledDialogue::FOREIGN) == Step::kEnd);
}

TEST("stalled dialogue: the player able to answer, a line, the scene moving on or another speaker starts the wait over")
{
	const auto t0 = Clock::now();
	const auto half = StalledDialogue::STALL / 2 + 1s;

	auto answer = Held();
	answer.allowInput = true;
	auto line = Held();
	line.talking = true;
	auto nextPhase = Held();
	nextPhase.phase = 3;
	auto otherSpeaker = Held();
	otherSpeaker.speaker = PRESTON;

	for (const auto& interrupt : { answer, line, nextPhase, otherSpeaker }) {
		StalledDialogue::Watch watch;
		CHECK(!AnyEnd(watch, Held(), t0, t0 + half));
		// Each of those, at the half: no end then, nor STALL after the start.
		CHECK(watch.Update(interrupt, t0 + half) == Step::kWait);
		CHECK(!AnyEnd(watch, interrupt.phase != 2 || interrupt.speaker != CODSWORTH ? interrupt : Held(), t0 + half + 100ms, t0 + half + StalledDialogue::STALL));
	}

	// A player who can answer is never ended, however long they think.
	StalledDialogue::Watch thinking;
	CHECK(!AnyEnd(thinking, answer, t0, t0 + 10 * StalledDialogue::STALL));
	// Nor one in a loading screen or a stopped game (a barter the conversation opened).
	StalledDialogue::Watch trading;
	auto stopped = Held();
	stopped.paused = true;
	CHECK(!AnyEnd(trading, stopped, t0, t0 + 10 * StalledDialogue::STALL));
}

TEST("stalled dialogue: another game's scene opening it again right after an end is ended again after RETRY, its scene stopped, MAX_ENDS times at most")
{
	StalledDialogue::Watch watch;
	auto                   t = Clock::now();
	CHECK(!AnyEnd(watch, Held(true), t, t + StalledDialogue::FOREIGN));
	t += StalledDialogue::FOREIGN;
	CHECK(watch.Update(Held(true), t) == Step::kEnd);

	// The scene puts the player straight back in its conversation (one they may not walk out of).
	t += 1s;
	CHECK(watch.Update({}, t) == Step::kWait);
	t += 1s;
	CHECK(!AnyEnd(watch, Held(true), t, t + StalledDialogue::RETRY));
	t += StalledDialogue::RETRY;
	CHECK(watch.Update(Held(true), t) == Step::kEndAndStop);
	CHECK(watch.Ends() == 2);

	// The end did not take at all (still open): the next comes after RETRY again.
	CHECK(!AnyEnd(watch, Held(true), t + 100ms, t + StalledDialogue::RETRY));
	t += StalledDialogue::RETRY;
	CHECK(watch.Update(Held(true), t) == Step::kEndAndStop);
	CHECK(watch.Ends() == StalledDialogue::MAX_ENDS);
	CHECK(!watch.GaveUp());

	// Out of ends: nothing more, said once by Dialogue.
	CHECK(!AnyEnd(watch, Held(true), t + 100ms, t + 10 * StalledDialogue::STALL));
	CHECK(watch.GaveUp());
	CHECK(watch.Total() == StalledDialogue::MAX_ENDS);

	// The player able to answer again: a later stall is ended again.
	auto answer = Held(true);
	answer.allowInput = true;
	t += 10 * StalledDialogue::STALL;
	CHECK(watch.Update(answer, t) == Step::kWait);
	CHECK(!watch.GaveUp());
	CHECK(AnyEnd(watch, Held(true), t + 100ms, t + StalledDialogue::FOREIGN + 1s));
}

TEST("stalled dialogue: a new conversation in another scene, or the same one long after, starts counting afresh")
{
	StalledDialogue::Watch watch;
	auto                   t = Clock::now();
	CHECK(AnyEnd(watch, Held(), t, t + StalledDialogue::STALL + 1s));
	CHECK(watch.Ends() == 1);
	t += StalledDialogue::STALL + 1s;
	watch.Update({}, t);

	// Another scene right after: a plain stall, a plain end.
	auto other = Held();
	other.scene = OTHER_SCENE;
	t += 1s;
	CHECK(!AnyEnd(watch, other, t, t + StalledDialogue::STALL));
	t += StalledDialogue::STALL;
	CHECK(watch.Update(other, t) == Step::kEnd);
	CHECK(watch.Ends() == 1);
	watch.Update({}, t + 100ms);

	// The first scene again, long after its end: no reopening, a plain end after STALL.
	t += StalledDialogue::REOPEN + 1s;
	CHECK(!AnyEnd(watch, Held(), t, t + StalledDialogue::STALL));
	CHECK(watch.Update(Held(), t + StalledDialogue::STALL) == Step::kEnd);
	CHECK(watch.Ends() == 1);
}

TEST("stalled dialogue: a loading screen or a menu stopping the game holds the wait where it is, neither progress nor stall")
{
	StalledDialogue::Watch watch;
	const auto             t0 = Clock::now();
	const auto             half = StalledDialogue::STALL / 2;
	auto                   stopped = Held();
	stopped.paused = true;

	CHECK(!AnyEnd(watch, Held(), t0, t0 + half));
	// The pause menu up for ten times STALL: no end, and the wait does not start over.
	CHECK(!AnyEnd(watch, stopped, t0 + half, t0 + half + 10 * StalledDialogue::STALL));
	auto t = t0 + half + 10 * StalledDialogue::STALL;
	CHECK(watch.Stalled() <= half);
	// Back in the game: the rest of STALL, not all of it.
	CHECK(!AnyEnd(watch, Held(), t, t + (StalledDialogue::STALL - half)));
	t += StalledDialogue::STALL - half;
	CHECK(watch.Update(Held(), t) == Step::kEnd);

	// A frame long in coming (a hitch, a stretch with no frames) adds MAX_STEP at most.
	StalledDialogue::Watch hitch;
	CHECK(hitch.Update(Held(), t0) == Step::kWait);
	CHECK(hitch.Update(Held(), t0 + 10 * StalledDialogue::STALL) == Step::kWait);
	CHECK(hitch.Stalled() == StalledDialogue::MAX_STEP);
}

TEST("stalled dialogue: a scene of our own game that opens it again is ended again only after STALL, and never stopped")
{
	StalledDialogue::Watch watch;
	auto                   t = Clock::now();
	CHECK(!AnyEnd(watch, Held(), t, t + StalledDialogue::STALL));
	t += StalledDialogue::STALL;
	CHECK(watch.Update(Held(), t) == Step::kEnd);

	// A NoPlayerExitDialogue scene opens its menu again at once: not ended after RETRY, nor stopped.
	for (std::uint32_t i = 1; i < StalledDialogue::MAX_ENDS; ++i) {
		t += 1s;
		CHECK(watch.Update({}, t) == Step::kWait);
		t += 1s;
		CHECK(!AnyEnd(watch, Held(), t, t + StalledDialogue::STALL));
		t += StalledDialogue::STALL;
		CHECK(watch.Update(Held(), t) == Step::kEnd);
	}
	CHECK(watch.Ends() == StalledDialogue::MAX_ENDS);
	CHECK(!AnyEnd(watch, Held(), t + 100ms, t + 10 * StalledDialogue::STALL));
	CHECK(watch.GaveUp());
}
