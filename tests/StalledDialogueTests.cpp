// When a conversation that holds our player with no way to answer or leave is ended (StalledDialogue.h): input off and
// nothing moving for STALL (FOREIGN of it with the speaker or scene another game's), again with its scene stopped if
// another game's scene opens it anew. Input coming on for a moment does not start the wait over, and a player who is really
// still talking (a long line, a choice left open, a barter, a friend walking up) is never thrown out.

#include "Test.h"

#include "game/StalledDialogue.h"

#include <optional>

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
		return { .open = true, .speaker = CODSWORTH, .scene = SCENE, .phase = 2, .foreign = a_foreign, .sceneForeign = a_foreign };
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

TEST("stalled dialogue: a line, the scene moving on or another speaker starts the wait over")
{
	const auto t0 = Clock::now();
	const auto half = StalledDialogue::STALL / 2 + 1s;

	auto line = Held();
	line.talking = true;
	auto nextPhase = Held();
	nextPhase.phase = 3;
	auto otherSpeaker = Held();
	otherSpeaker.speaker = PRESTON;

	for (const auto& interrupt : { line, nextPhase, otherSpeaker }) {
		StalledDialogue::Watch watch;
		CHECK(!AnyEnd(watch, Held(), t0, t0 + half));
		// Each of those, at the half: no end then, nor STALL after the start.
		CHECK(watch.Update(interrupt, t0 + half) == Step::kWait);
		CHECK(!AnyEnd(watch, interrupt.phase != 2 || interrupt.speaker != CODSWORTH ? interrupt : Held(), t0 + half + 100ms, t0 + half + StalledDialogue::STALL));
	}
}

TEST("stalled dialogue: another game's scene opening it again right after an end is ended again after RETRY, its scene stopped, and after MAX_ENDS every STALL")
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

	// Out of quick ends (said once by Dialogue): it can't go on here, so it is ended again every STALL.
	for (std::uint32_t i = 1; i <= 3; ++i) {
		CHECK(!AnyEnd(watch, Held(true), t + 100ms, t + StalledDialogue::STALL));
		t += StalledDialogue::STALL;
		CHECK(watch.Update(Held(true), t) == Step::kEndAndStop);
		CHECK(watch.GaveUp());
		CHECK(watch.Total() == StalledDialogue::MAX_ENDS + i);
	}

	// The player able to answer for ANSWERABLE: the ends so far are forgotten, and a later stall is a first one.
	auto answer = Held(true);
	answer.allowInput = true;
	CHECK(!AnyEnd(watch, answer, t + 100ms, t + StalledDialogue::ANSWERABLE));
	CHECK(watch.GaveUp());
	t += StalledDialogue::ANSWERABLE;
	CHECK(watch.Update(answer, t) == Step::kWait);
	CHECK(!watch.GaveUp());
	CHECK(!AnyEnd(watch, Held(true), t + 100ms, t + StalledDialogue::FOREIGN));
	CHECK(watch.Update(Held(true), t + StalledDialogue::FOREIGN) == Step::kEnd);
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

TEST("stalled dialogue: a silent scene that goes round between the same phases by itself is no progress")
{
	// Its phase changes every second, back and forth, with input off and nobody saying anything.
	for (const bool foreign : { true, false }) {
		StalledDialogue::Watch watch;
		const auto             t0 = Clock::now();
		const auto             wait = foreign ? Clock::duration{ StalledDialogue::FOREIGN } : Clock::duration{ StalledDialogue::STALL };
		auto                   ended = Clock::duration{};
		for (auto at = Clock::duration{}; at < 3 * wait && ended == Clock::duration{}; at += 100ms) {
			auto facts = Held(foreign);
			facts.phase = at % 2s < 1s ? 2u : 3u;
			if (watch.Update(facts, t0 + at) != Step::kWait) {
				ended = at;
			}
		}
		// Each phase counts the first time, the second one a second in.
		CHECK(ended >= wait);
		CHECK(ended <= wait + 2s);
	}
}

TEST("stalled dialogue: a talk that comes back to its choices time and again goes on as long as lines are said")
{
	// A vendor's or a companion's hub: a line (phase 3) of 40 s, then a silent moment (phase 2) with input not on yet.
	StalledDialogue::Watch watch;
	auto                   t = Clock::now();
	for (int round = 0; round < 10; ++round) {
		auto line = Held();
		line.phase = 3;
		line.talking = true;
		CHECK(!AnyEnd(watch, line, t, t + 40s));
		t += 40s;
		CHECK(!AnyEnd(watch, Held(), t, t + 10s));
		t += 10s;
		auto choice = Held();
		choice.allowInput = true;
		CHECK(!AnyEnd(watch, choice, t, t + 20s));
		t += 20s;
	}
	CHECK(watch.Total() == 0);
}

TEST("stalled dialogue: input coming back on for a moment does not start the wait over")
{
	// Vault 81's greeting, its speaker a friend's: input on and off by itself, no key ending it. On for 0.2 s of every
	// second: only the time it is off counts, so the end comes a quarter later than without.
	for (const bool foreign : { true, false }) {
		StalledDialogue::Watch watch;
		const auto             t0 = Clock::now();
		const auto             wait = foreign ? Clock::duration{ StalledDialogue::FOREIGN } : Clock::duration{ StalledDialogue::STALL };
		auto                   ended = Clock::duration{};
		for (auto at = Clock::duration{}; at < 3 * wait && ended == Clock::duration{}; at += 100ms) {
			auto facts = Held(foreign);
			facts.allowInput = at % 1s < 200ms;
			if (watch.Update(facts, t0 + at) != Step::kWait) {
				ended = at;
			}
		}
		CHECK(ended >= wait);
		CHECK(ended <= wait * 5 / 4 + 1s);
		CHECK(watch.Ends() == 1);
	}
}

TEST("stalled dialogue: moments of input do not add up to a player who can answer")
{
	// Ended MAX_ENDS times and still open, input on for 0.2 s of every second: over the minutes that is far more than
	// ANSWERABLE, but never without a break, so the ends are not forgotten.
	StalledDialogue::Watch watch;
	const auto             t0 = Clock::now();
	bool                   gaveUp = false;
	for (auto at = Clock::duration{}; at < 10 * StalledDialogue::STALL; at += 100ms) {
		auto facts = Held(true);
		facts.allowInput = at % 1s < 200ms;
		watch.Update(facts, t0 + at);
		gaveUp = gaveUp || watch.GaveUp();
		CHECK(watch.GaveUp() == gaveUp);
	}
	CHECK(gaveUp);
	CHECK(watch.Ends() == watch.Total());
	CHECK(watch.Ends() > StalledDialogue::MAX_ENDS);
}

TEST("stalled dialogue: input on for a moment does not forget the ends either")
{
	StalledDialogue::Watch watch;
	auto                   t = Clock::now();
	CHECK(AnyEnd(watch, Held(true), t, t + StalledDialogue::FOREIGN + 100ms));
	t += StalledDialogue::FOREIGN + 1s;
	watch.Update({}, t);
	auto flicker = Held(true);
	flicker.allowInput = true;
	t += 1s;
	CHECK(!AnyEnd(watch, flicker, t, t + 1s));  // the scene opens it anew, input on at first
	t += 1s;
	CHECK(!AnyEnd(watch, Held(true), t, t + StalledDialogue::RETRY - 200ms));
	CHECK(AnyEnd(watch, Held(true), t + StalledDialogue::RETRY - 200ms, t + StalledDialogue::RETRY + 200ms));
	CHECK(watch.Ends() == 2);
}

TEST("stalled dialogue: a long line is never cut off, whoever runs its speaker")
{
	for (const bool foreign : { false, true }) {
		StalledDialogue::Watch watch;
		const auto             t0 = Clock::now();
		auto                   line = Held(foreign);
		line.talking = true;
		CHECK(!AnyEnd(watch, line, t0, t0 + 10min));
		// The pause after it is a whole wait of its own.
		const auto wait = foreign ? Clock::duration{ StalledDialogue::FOREIGN } : Clock::duration{ StalledDialogue::STALL };
		CHECK(!AnyEnd(watch, Held(foreign), t0 + 10min, t0 + 10min + wait - 200ms));
	}
}

TEST("stalled dialogue: a choice left open for minutes is never closed, whoever runs its speaker")
{
	for (const bool foreign : { false, true }) {
		StalledDialogue::Watch watch;
		const auto             t0 = Clock::now();
		auto                   choice = Held(foreign);
		choice.allowInput = true;
		CHECK(!AnyEnd(watch, choice, t0, t0 + 30min));
		// Answered: our player's own line, then the speaker's, each with input off.
		auto line = Held(foreign);
		line.talking = true;
		CHECK(!AnyEnd(watch, line, t0 + 30min, t0 + 31min));
	}
}

TEST("stalled dialogue: a barter window the conversation opened holds the wait, and what stops the game is told from the dialogue menu")
{
	for (const bool foreign : { false, true }) {
		StalledDialogue::Watch watch;
		const auto             t0 = Clock::now();
		auto                   barter = Held(foreign);
		barter.paused = true;
		CHECK(!AnyEnd(watch, barter, t0, t0 + 30min));
		CHECK(watch.Stalled() == Clock::duration{});
	}
	using StalledDialogue::Paused;
	CHECK(Paused(true, false, 0u, true));    // a loading screen
	CHECK(Paused(false, true, 0u, true));    // a barter over the conversation, counted or not
	CHECK(Paused(false, true, 1u, true));
	CHECK(Paused(false, false, 2u, true));   // some other menu that stops the game, over a dialogue menu that counts itself
	CHECK(Paused(false, false, 1u, false));  // ... with no dialogue menu
	CHECK(Paused(false, false, std::nullopt, true));
	CHECK(!Paused(false, false, 0u, true));  // the dialogue menu alone, whether it counts itself or not
	CHECK(!Paused(false, false, 1u, true));
	CHECK(!Paused(false, false, 0u, false));
}

TEST("stalled dialogue: a friend walking up and taking the speaker over ends nothing by it")
{
	StalledDialogue::Watch watch;
	const auto             t0 = Clock::now();
	// A quiet stretch of 40 s, the speaker ours; then a friend's game has it for a moment, again and again.
	CHECK(!AnyEnd(watch, Held(), t0, t0 + 40s));
	CHECK(!AnyEnd(watch, Held(true), t0 + 40s, t0 + 43s));
	auto line = Held();
	line.talking = true;
	CHECK(!AnyEnd(watch, line, t0 + 43s, t0 + 45s));
	// Taken over for good in a quiet moment: the whole FOREIGN counts from then.
	CHECK(!AnyEnd(watch, Held(), t0 + 45s, t0 + 55s));
	CHECK(!AnyEnd(watch, Held(true), t0 + 55s, t0 + 55s + StalledDialogue::FOREIGN - 200ms));
	CHECK(AnyEnd(watch, Held(true), t0 + 55s + StalledDialogue::FOREIGN - 200ms, t0 + 55s + StalledDialogue::FOREIGN + 200ms));
	CHECK(watch.Waited() >= StalledDialogue::FOREIGN);
}

TEST("stalled dialogue: another game's NPC talking in a scene our game plays: ended again after RETRY, the scene never stopped")
{
	StalledDialogue::Watch watch;
	auto                   t = Clock::now();
	auto                   facts = Held(true);
	facts.sceneForeign = false;
	CHECK(!AnyEnd(watch, facts, t, t + StalledDialogue::FOREIGN));
	t += StalledDialogue::FOREIGN;
	CHECK(watch.Update(facts, t) == Step::kEnd);
	for (int i = 0; i < 2; ++i) {
		CHECK(!AnyEnd(watch, facts, t + 100ms, t + StalledDialogue::RETRY));
		t += StalledDialogue::RETRY;
		CHECK(watch.Update(facts, t) == Step::kEnd);
	}
}

TEST("stalled dialogue: our player pressing E on the speaker again right after an end gets the whole wait")
{
	StalledDialogue::Watch watch;
	auto                   t = Clock::now();
	CHECK(AnyEnd(watch, Held(true), t, t + StalledDialogue::FOREIGN + 100ms));
	t += StalledDialogue::FOREIGN + 1s;
	watch.Update({}, t);
	auto pressed = Held(true);
	pressed.pressed = true;
	t += 1s;
	CHECK(!AnyEnd(watch, pressed, t, t + 5s));  // the activation is known for a while
	CHECK(!AnyEnd(watch, Held(true), t + 5s, t + StalledDialogue::FOREIGN));
	CHECK(watch.Update(Held(true), t + StalledDialogue::FOREIGN) == Step::kEnd);
	CHECK(watch.Ends() == 1);
}

namespace
{
	// Input off, a line of 3 s every a_every, the a_which-th line saying a_name(a_which): when the first end comes, none within a_for.
	std::optional<Clock::duration> EndWith(auto a_name, Clock::duration a_every, Clock::duration a_for)
	{
		StalledDialogue::Watch watch;
		const auto             t0 = Clock::now();
		for (auto at = Clock::duration{}; at < a_for; at += 100ms) {
			auto facts = Held();
			facts.talking = at % a_every < 3s;
			if (facts.talking) {
				facts.line = a_name(static_cast<std::uint32_t>(at / a_every));
			}
			if (watch.Update(facts, t0 + at) != Step::kWait) {
				CHECK(!facts.talking);  // never in the middle of a line
				return at;
			}
		}
		return std::nullopt;
	}
}

TEST("stalled dialogue: the same line again and again is progress once, so a player who can't answer gets out")
{
	// A line every 43 s, which is less than STALL.
	const auto named = EndWith([](std::uint32_t) { return StalledDialogue::Line{ .info = 0x00012345, .response = 1 }; }, 43s, 10min);
	REQUIRE(named.has_value());
	CHECK(*named >= 3s + StalledDialogue::STALL);
	CHECK(*named <= 3s + StalledDialogue::STALL + 4s);  // the second line holds the wait for as long as it is said
	// One that can't be named: just so.
	CHECK(EndWith([](std::uint32_t) { return StalledDialogue::Line{}; }, 43s, 10min) == named);
	// Three lines in turn: the wait counts from the third.
	const auto three = EndWith([](std::uint32_t a_which) { return StalledDialogue::Line{ .info = 0x00012345 + a_which % 3, .response = 1 }; }, 43s, 10min);
	REQUIRE(three.has_value());
	CHECK(*three == 2 * 43s + *named);
}

TEST("stalled dialogue: a long scene of different lines never ends, told apart by info, response or text")
{
	CHECK(!EndWith([](std::uint32_t a_which) { return StalledDialogue::Line{ .info = 1 + a_which }; }, 40s, 400s));
	CHECK(!EndWith([](std::uint32_t a_which) { return StalledDialogue::Line{ .info = 1, .response = a_which }; }, 40s, 400s));
	CHECK(!EndWith([](std::uint32_t a_which) { return StalledDialogue::Line{ .info = 1, .text = 1 + a_which }; }, 40s, 400s));
}

TEST("stalled dialogue: input for a while makes the lines new again, in the same phase too")
{
	// The same line of 20 s, 20 s of silence, then 6 s of choices: over and over, the scene's phase never changing.
	StalledDialogue::Watch watch;
	auto                   t = Clock::now();
	auto                   line = Held();
	line.talking = true;
	line.line = { .info = 0x00012345, .response = 1 };
	auto choice = Held();
	choice.allowInput = true;
	for (int round = 0; round < 10; ++round) {
		CHECK(!AnyEnd(watch, line, t, t + 20s));
		CHECK(!AnyEnd(watch, Held(), t + 20s, t + 40s));
		CHECK(!AnyEnd(watch, choice, t + 40s, t + 46s));
		t += 46s;
	}
}
