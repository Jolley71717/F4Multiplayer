// A friend's copy of an NPC down in the game that runs it (game/CopyDown.h, Protocol::ActorLife): its runner sends its
// states while it is down and says so, and the copy lies down with it and gets up with it. Up to 0.28 no state was sent of
// an NPC the engine calls dead (down ones too), and the copy stood on, fighting (Scribe Haylen, rig 2026-12-02).
#include "Test.h"

#include "Protocol.h"
#include "game/CopyDown.h"
#include "game/CopyRevive.h"
#include "game/SessionDeaths.h"

#include <chrono>
#include <cstdint>
#include <vector>

namespace
{
	constexpr std::int32_t ALIVE = 0;
	using SessionDeaths::LIFE_BLEEDOUT;
	using SessionDeaths::LIFE_DEAD;
	using SessionDeaths::LIFE_DYING;
	using SessionDeaths::LIFE_ESSENTIAL_DOWN;
	using SessionDeaths::LIFE_RESTRAINED;
	using SessionDeaths::LIFE_UNCONSCIOUS;
	using CopyDown::Act;
}

TEST("copy down: the runner sends an NPC that is alive or down, saying down for essential-down and bleeding out alone")
{
	CHECK(CopyDown::Sends(false, ALIVE));
	CHECK(!CopyDown::SaysDown(false, ALIVE));
	// A protected NPC knocked down, an essential one or a companion downed: the engine's IsDead answers true.
	for (const auto life : { LIFE_ESSENTIAL_DOWN, LIFE_BLEEDOUT }) {
		CHECK(CopyDown::Sends(true, life));
		CHECK(CopyDown::SaysDown(true, life));
	}
	// Dying or dead: nothing sent, as before (its death report comes).
	for (const auto life : { LIFE_DYING, LIFE_DEAD }) {
		CHECK(!CopyDown::Sends(true, life));
		CHECK(!CopyDown::SaysDown(true, life));
	}
	// Unconscious or restrained, which the engine may call dead: left as before (no state, no down).
	for (const auto life : { LIFE_UNCONSCIOUS, LIFE_RESTRAINED }) {
		CHECK(!CopyDown::Sends(true, life));
		CHECK(!CopyDown::SaysDown(true, life));
	}
}

TEST("copy down: the copy lies down with its runner's NPC and gets up with it; one down or dead of its own is the engine's")
{
	// Down there, standing here: down with it.
	CHECK(CopyDown::Decide(true, false, false) == Act::kPutDown);
	// Already lying down for it: nothing more.
	CHECK(CopyDown::Decide(true, true, true) == Act::kNone);
	// Down or dead here of its own (the session's kill of it landed, a death of ours): left as it is.
	CHECK(CopyDown::Decide(true, true, false) == Act::kNone);
	// Up there, lying down for it here: up with it.
	CHECK(CopyDown::Decide(false, true, true) == Act::kStandUp);
	// Up there and here: nothing.
	CHECK(CopyDown::Decide(false, false, false) == Act::kNone);
	// Up there, down here of its own (essential only here, a blow of ours): its own recovery, not ours.
	CHECK(CopyDown::Decide(false, true, false) == Act::kNone);
	// A save, or a kill's end of our hold, let it up while its runner's still lies: down again.
	CHECK(CopyDown::Decide(true, false, false) == Act::kPutDown);
}

TEST("copy down: a copy lying down for its runner's stays mirrored and is never raised as a copy dead here")
{
	CHECK(CopyDown::KeepsMirror(false, false));
	CHECK(CopyDown::KeepsMirror(true, true));    // lies down with its runner's: still put where that one lies
	CHECK(!CopyDown::KeepsMirror(true, false));  // dead here: let go, as before
	CHECK(CopyDown::HeardDeadHere(true, false)); // dead here, alive there: CopyRevive raises it
	CHECK(!CopyDown::HeardDeadHere(true, true)); // down there: alive, and ours lies down with it
	CHECK(!CopyDown::HeardDeadHere(false, false));
}

TEST("copy down: an NPC state says down on the wire, and a value no sender makes reads as up")
{
	using Protocol::ActorState;
	using MT = Protocol::MessageType;
	ActorState up{ .refId = 0x0005DE4B, .x = 10.0f, .y = 20.0f, .z = 30.0f };
	ActorState down = up;
	down.refId = 0x0005DE4C;
	down.life = Protocol::ActorLife::kDown;
	const auto packet = Protocol::Encode(std::vector<ActorState>{ up, down }, MT::kActorStates);
	const auto out = Protocol::DecodeActorStates(packet);
	REQUIRE(out);
	REQUIRE(out->size() == 2u);
	CHECK((*out)[0].life == Protocol::ActorLife::kUp);
	CHECK((*out)[1].life == Protocol::ActorLife::kDown);
	CHECK((*out)[1].refId == 0x0005DE4Cu);

	// The life byte is each state's last: one with a value no sender makes is read as up, the list kept.
	auto odd = packet;
	odd.back() = 7;
	const auto read = Protocol::DecodeActorStates(odd);
	REQUIRE(read);
	CHECK((*read)[1].life == Protocol::ActorLife::kUp);
	// One cut short of it (a 0.28 state's length) is no list.
	auto old = packet;
	old.pop_back();
	CHECK(!Protocol::DecodeActorStates(old));
}

// An NPC down in its runner's game changes hands only when it can't be helped (its runner lets it go or leaves; the server
// refuses every takeover meanwhile: ServerWorldTests). Then the copy that lay down for it stays down as it is, in the game
// that runs it now, and so in every other: Haylen was taken over while down in the host's game and stood up at once in
// the joiner's, which ran her now, while the host's own lay on (rig, 2026-12-04).
TEST("copy down: a copy lying down for its runner's stays down when its runner changes, and gets up when it is let go for any other reason")
{
	using CopyDown::LetGo;
	// Ours to run now, or nobody's: down as it is, our hold ended, the engine's own get-up.
	CHECK(CopyDown::AtLetGo(true, true) == LetGo::kStaysDown);
	// Unloaded here, a talk of ours, a save, the session's end: up first, as before (no hold of ours in a save).
	CHECK(CopyDown::AtLetGo(true, false) == LetGo::kStandUp);
	// Standing, or down of its own (not ours to stand up): nothing.
	CHECK(CopyDown::AtLetGo(false, true) == LetGo::kNone);
	CHECK(CopyDown::AtLetGo(false, false) == LetGo::kNone);
}

TEST("copy down: a copy down of its own while its runner's game has it up is stood up; one lying down for its runner's, or with its runner down, is not")
{
	// The old runner's own NPC, down there when the run changed hands (or one a blow of ours took down, essential here), now
	// a copy no mirror keeps (KeepsMirror: dead to the engine, not held by us): stood up, then mirrored again.
	CHECK(CopyDown::DownOfItsOwn(true, false, false));
	CHECK(!CopyDown::KeepsMirror(true, false));
	// Lying down for its runner's: MirrorDown stands it up with its runner's (CopyDown::Decide), not this.
	CHECK(!CopyDown::DownOfItsOwn(true, true, false));
	// Its runner's game has it down too: it lies down there as well, nothing to do.
	CHECK(!CopyDown::DownOfItsOwn(true, false, true));
	// Up here: nothing.
	CHECK(!CopyDown::DownOfItsOwn(false, false, false));
	// And what the copy's runner states put on the wire for it: only one heard as up while ours lies there is looked at
	// (HeardDeadHere: none while its runner's says down).
	CHECK(CopyDown::HeardDeadHere(true, false));
	CHECK(!CopyDown::HeardDeadHere(true, true));
}

TEST("copy down: a copy down of its own is stood up on the raise's clock: after it has lain so a while, with its runner heard up just now, a few tries at most")
{
	using CopyRevive::Book;
	using CopyRevive::Verdict;
	using Clock = CopyRevive::Clock;
	Book       standUps;
	const auto t0 = Clock::time_point{} + std::chrono::hours(1);
	constexpr std::uint32_t HAYLEN = 0x0005DE4B;
	// Down of its own, its runner's state just now saying up (WorldSync's RaiseCopies' facts for a stand-up).
	const CopyRevive::Facts down{ .deadHere = CopyDown::DownOfItsOwn(true, false, false), .runsElsewhere = true, .heardAlive = true, .heardNow = true };
	CHECK(standUps.Judge(HAYLEN, down, t0) == Verdict::kWait);  // not at once: its runner's get-up may still be on its way
	CHECK(standUps.Judge(HAYLEN, down, t0 + CopyRevive::DEAD_FOR - std::chrono::milliseconds(1)) == Verdict::kWait);
	// No state saying up within HEARD_NOW (its runner's game has it down again, or is silent): held.
	auto unheard = down;
	unheard.heardNow = false;
	CHECK(standUps.Judge(HAYLEN, unheard, t0 + CopyRevive::DEAD_FOR) == Verdict::kWait);
	CHECK(standUps.Judge(HAYLEN, down, t0 + CopyRevive::DEAD_FOR) == Verdict::kRaise);
	// A story character too (Haylen is one): down is no death of its story.
	CHECK(!down.story);
	// The session has it dead: never stood up (its death is the session's).
	auto dead = down;
	dead.deadForUs = true;
	CHECK(standUps.Judge(0x0005DE4C, dead, t0) == Verdict::kNo);
	// Ours to run, or nobody's: not ours to stand up as a copy.
	auto ours = down;
	ours.runsElsewhere = false;
	CHECK(standUps.Judge(0x0005DE4D, ours, t0) == Verdict::kNo);
}
