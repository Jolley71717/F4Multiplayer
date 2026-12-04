// A friend's copy of an NPC down in the game that runs it (game/CopyDown.h, Protocol::ActorLife): its runner sends its
// states while it is down and says so, and the copy lies down with it and gets up with it. Up to 0.28 no state was sent of
// an NPC the engine calls dead (down ones too), and the copy stood on, fighting (Scribe Haylen, rig 2026-12-02).
#include "Test.h"

#include "Protocol.h"
#include "game/CopyDown.h"
#include "game/SessionDeaths.h"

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
