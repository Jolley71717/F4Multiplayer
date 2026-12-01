// A conversation or scene that holds our player while another game runs its speaker (or its people) is ended after a while
// (HeldTalk, Dialogue::Frame): our copy of such an NPC runs no AI and says nothing, so the conversation can't go on here.

#include "Test.h"

#include "game/HeldTalk.h"

using namespace std::chrono_literals;

namespace
{
	using HeldTalk::Clock;
	using HeldTalk::Speaker;

	constexpr std::uint32_t AUSTIN = 0x000581B6;        // Vault 81's Austin Engill
	constexpr std::uint32_t AUSTIN_GREET = 0x00090C1F;  // his greeting scene, Vault81AustinGreet
	constexpr std::uint32_t CODSWORTH = 0x0001CA7D;
	constexpr std::uint32_t QUEST_SCENE = 0x0002A0B1;

	Clock::time_point T(int a_ms)
	{
		return Clock::time_point{} + std::chrono::milliseconds(a_ms) + 1h;
	}

	// Our player in the dialogue menu with a_speaker, which another game runs (or not), in a_scene.
	HeldTalk::Facts Talk(std::uint32_t a_speaker, Speaker a_who, std::uint32_t a_scene = AUSTIN_GREET)
	{
		return { .held = true, .speakerId = a_speaker, .speaker = a_who, .scene = a_scene };
	}

	// Due() asked every 250 ms from a_from to a_to (exclusive): the first time it said so, if it did.
	std::optional<int> FirstDue(HeldTalk::Watch& a_watch, const HeldTalk::Facts& a_facts, int a_from, int a_to)
	{
		for (int ms = a_from; ms < a_to; ms += 250) {
			if (a_watch.Due(a_facts, T(ms))) {
				return ms;
			}
		}
		return std::nullopt;
	}
}

TEST("held talk: a speaker another game runs holds our player: the conversation is ended after the wait, not before")
{
	HeldTalk::Watch watch;
	const auto      facts = Talk(AUSTIN, Speaker::kElsewhere);
	CHECK(HeldTalk::Unplayable(facts));
	const auto due = FirstDue(watch, facts, 0, 60'000);
	REQUIRE(due);
	CHECK(*due == std::chrono::duration_cast<std::chrono::milliseconds>(HeldTalk::RELEASE_AFTER).count());
	CHECK(watch.Key() == AUSTIN);
	CHECK(watch.Tries() == 1);
	CHECK(!watch.Again());
}

TEST("held talk: the takeover lands within the wait (the speaker runs here now): nothing is ended")
{
	HeldTalk::Watch watch;
	CHECK(!FirstDue(watch, Talk(AUSTIN, Speaker::kElsewhere), 0, 10'000));
	CHECK(!FirstDue(watch, Talk(AUSTIN, Speaker::kPlays), 10'000, 120'000));
	CHECK(watch.Ends() == 0);
	CHECK(watch.Key() == 0);
}

TEST("held talk: a conversation that plays here is never ended, however long it lasts")
{
	HeldTalk::Watch watch;
	// Our game runs the speaker, or nobody does (its own AI), or it is no NPC the session shares (a terminal, an intercom).
	CHECK(!FirstDue(watch, Talk(CODSWORTH, Speaker::kPlays, QUEST_SCENE), 0, 600'000));
	// No speaker, in a scene with one of our NPCs in it (sceneElsewhere false), or in none.
	CHECK(!FirstDue(watch, Talk(0, Speaker::kNone, QUEST_SCENE), 600'000, 700'000));
	CHECK(!FirstDue(watch, Talk(0, Speaker::kNone, 0), 700'000, 800'000));
	CHECK(watch.Ends() == 0);
}

TEST("held talk: out of dialogue nothing is ended, whoever runs the NPC")
{
	HeldTalk::Watch watch;
	auto            facts = Talk(AUSTIN, Speaker::kElsewhere);
	facts.held = false;
	CHECK(!HeldTalk::Unplayable(facts));
	CHECK(!FirstDue(watch, facts, 0, 120'000));
}

TEST("held talk: no speaker resolves and another game runs every NPC of the scene that holds our player: ended, keyed by the scene")
{
	HeldTalk::Watch watch;
	auto            facts = Talk(0, Speaker::kNone, AUSTIN_GREET);
	facts.sceneElsewhere = true;
	const auto due = FirstDue(watch, facts, 0, 60'000);
	REQUIRE(due);
	CHECK(*due == 20'000);
	CHECK(watch.Key() == AUSTIN_GREET);
}

TEST("held talk: a break in the hold starts the wait over")
{
	HeldTalk::Watch watch;
	const auto      facts = Talk(AUSTIN, Speaker::kElsewhere);
	CHECK(!FirstDue(watch, facts, 0, 15'000));
	CHECK(!watch.Due({}, T(15'000)));  // the menu closed a moment
	const auto due = FirstDue(watch, facts, 15'250, 60'000);
	REQUIRE(due);
	CHECK(*due == 35'250);
}

TEST("held talk: a loading screen is no part of the wait")
{
	HeldTalk::Watch watch;
	auto            facts = Talk(AUSTIN, Speaker::kElsewhere);
	CHECK(!FirstDue(watch, facts, 0, 15'000));
	facts.loading = true;
	CHECK(!FirstDue(watch, facts, 15'000, 60'000));
	facts.loading = false;
	const auto due = FirstDue(watch, facts, 60'000, 120'000);
	REQUIRE(due);
	CHECK(*due == 80'000);
}

TEST("held talk: another speaker that holds our player starts its own wait")
{
	HeldTalk::Watch watch;
	CHECK(!FirstDue(watch, Talk(AUSTIN, Speaker::kElsewhere), 0, 15'000));
	const auto due = FirstDue(watch, Talk(CODSWORTH, Speaker::kElsewhere, QUEST_SCENE), 15'000, 60'000);
	REQUIRE(due);
	CHECK(*due == 35'000);
	CHECK(watch.Key() == CODSWORTH);
}

TEST("held talk: an end that didn't take is tried again every RETRY for as long as the hold lasts")
{
	HeldTalk::Watch watch;
	const auto      facts = Talk(AUSTIN, Speaker::kElsewhere);
	REQUIRE(FirstDue(watch, facts, 0, 20'250) == 20'000);
	CHECK(!FirstDue(watch, facts, 20'250, 25'000));
	CHECK(FirstDue(watch, facts, 25'000, 30'000) == 25'000);
	CHECK(FirstDue(watch, facts, 25'250, 31'000) == 30'000);
	CHECK(watch.Tries() == 3);
	CHECK(watch.Ends() == 3);
}

TEST("held talk: the same greeting starting over soon after it was ended is ended after a moment, not the whole wait")
{
	HeldTalk::Watch watch;
	const auto      facts = Talk(AUSTIN, Speaker::kElsewhere);
	REQUIRE(FirstDue(watch, facts, 0, 30'000) == 20'000);
	CHECK(!watch.Due({}, T(21'000)));  // ended: out of dialogue
	// The scene starts it again: ended SOON_AGAIN after.
	const auto again = FirstDue(watch, facts, 30'000, 60'000);
	REQUIRE(again);
	CHECK(*again == 30'000 + std::chrono::duration_cast<std::chrono::milliseconds>(HeldTalk::SOON_AGAIN).count());
	CHECK(watch.Again());
	CHECK(watch.Tries() == 1);
	// Long after (past REMEMBER), it is a new hold: the whole wait.
	CHECK(!watch.Due({}, T(34'000)));
	const auto later = FirstDue(watch, facts, 200'000, 300'000);
	REQUIRE(later);
	CHECK(*later == 220'000);
	CHECK(!watch.Again());
}

TEST("held talk: Clear forgets the hold and what was ended")
{
	HeldTalk::Watch watch;
	const auto      facts = Talk(AUSTIN, Speaker::kElsewhere);
	REQUIRE(FirstDue(watch, facts, 0, 30'000) == 20'000);
	watch.Clear();
	CHECK(watch.Key() == 0);
	const auto due = FirstDue(watch, facts, 30'000, 60'000);
	REQUIRE(due);
	CHECK(*due == 50'000);  // the whole wait: nothing remembered
}

TEST("held talk: our player pressing E on the same speaker again soon after is the whole wait, not a greeting starting over")
{
	HeldTalk::Watch watch;
	const auto      facts = Talk(AUSTIN, Speaker::kElsewhere);
	REQUIRE(FirstDue(watch, facts, 0, 30'000) == 20'000);
	CHECK(!watch.Due({}, T(21'000)));  // ended: out of dialogue
	// The E's activation is seen a look after the menu opened.
	CHECK(!watch.Due(facts, T(30'000)));
	auto pressed = facts;
	pressed.pressed = true;
	CHECK(!watch.Due(pressed, T(30'250)));
	CHECK(!watch.Again());
	const auto due = FirstDue(watch, facts, 30'500, 60'000);
	REQUIRE(due);
	CHECK(*due == 50'000);
}
