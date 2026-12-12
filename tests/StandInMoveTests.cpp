#include "Test.h"

#include "game/MotionDrive.h"
#include "game/MotionPath.h"
#include "game/StandInMove.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <span>
#include <string_view>

// The engine's own walk of a puppet between our updates (src/game/StandInMove.h): let through as shipped, or held for a
// puppet our update places, its vertical part kept or held too.

TEST("stand-in move: held, a puppet we place loses the walk across the ground and keeps its fall")
{
	const StandInMove::Delta asked{ 6.4f, 6.4f, -1.5f };  // +9 u forward along a 45 degree heading, falling 1.5 u
	const auto               kept = StandInMove::Kept(asked, StandInMove::Holds(StandInMove::Mode::kHold, true, false) ? StandInMove::Mode::kHold : StandInMove::Mode::kLet);
	CHECK(kept.x == 0.0f);
	CHECK(kept.y == 0.0f);
	CHECK(kept.z == -1.5f);
}

TEST("stand-in move: let through, or not ours to place, the engine's delta is applied whole")
{
	const StandInMove::Delta asked{ 6.4f, 6.4f, -1.5f };
	// As shipped: let through.
	CHECK(!StandInMove::Holds(StandInMove::Mode::kLet, true, false));
	// Held, but furniture holds it, its own AI drives it, or its last update was not ours (a dead mirror's ragdoll).
	CHECK(!StandInMove::Holds(StandInMove::Mode::kHold, false, false));
	CHECK(!StandInMove::Holds(StandInMove::Mode::kHold, true, true));
	const auto kept = StandInMove::Kept(asked, StandInMove::Mode::kLet);
	CHECK(kept.x == asked.x);
	CHECK(kept.y == asked.y);
	CHECK(kept.z == asked.z);
}

TEST("stand-in move: the tally counts what was asked and what was applied across the ground")
{
	StandInMove::Tally tally;
	const StandInMove::Delta asked{ 3.0f, 4.0f, -2.0f };  // 5 u across the ground, 2 u down
	tally.Add(asked, StandInMove::Kept(asked, StandInMove::Mode::kHold));
	tally.Add(asked, StandInMove::Kept(asked, StandInMove::Mode::kLet));
	CHECK(tally.calls == 2);
	CHECK(std::abs(tally.asked - 10.0f) < 0.001f);
	CHECK(std::abs(tally.applied - 5.0f) < 0.001f);
	CHECK(std::abs(tally.askedZ + 4.0f) < 0.001f);   // both falls asked ...
	CHECK(std::abs(tally.appliedZ + 4.0f) < 0.001f); // ... and both applied (held across the ground only, or let)
}

TEST("stand-in move: all held, a puppet we place loses the fall too, and one not ours to place still falls")
{
	const StandInMove::Delta asked{ 0.0f, 0.0f, -25.0f };  // a jump's frame on the rig: nothing across the ground, 25 u down
	CHECK(StandInMove::Holds(StandInMove::Mode::kAll, true, false));
	const auto kept = StandInMove::Kept(asked, StandInMove::Mode::kAll);
	CHECK(kept.x == 0.0f);
	CHECK(kept.y == 0.0f);
	CHECK(kept.z == 0.0f);
	// Furniture, its own AI or a dead mirror's ragdoll: the engine's, whole.
	CHECK(!StandInMove::Holds(StandInMove::Mode::kAll, false, false));
	CHECK(!StandInMove::Holds(StandInMove::Mode::kAll, true, true));
	StandInMove::Tally tally;
	tally.Add(asked, kept);
	CHECK(std::abs(tally.askedZ + 25.0f) < 0.001f);
	CHECK(tally.appliedZ == 0.0f);
}

TEST("stand-in move: held in the air, a puppet we place keeps its footing on the ground and loses the fall while its friend is in the air")
{
	using namespace std::chrono_literals;
	const auto               t0 = std::chrono::steady_clock::time_point{} + 1h;
	const StandInMove::Delta step{ 6.4f, 6.4f, 4.0f };    // on the ground: walked on, and stepped up a stair by the controller
	const StandInMove::Delta fall{ 0.0f, 0.0f, -25.0f };  // in the air: the controller's fall
	CHECK(StandInMove::Holds(StandInMove::Mode::kAir, true, false));
	CHECK(!StandInMove::Holds(StandInMove::Mode::kAir, false, false));  // not ours to place (a dead mirror's ragdoll)
	CHECK(!StandInMove::Holds(StandInMove::Mode::kAir, true, true));    // its own AI's turn
	StandInMove::Air air;
	// On the ground: the stair's step up is ours (the engine's footing), the walk is not.
	air.Saw(false, t0);
	CHECK(!air.Airborne(t0));
	auto kept = StandInMove::Kept(step, StandInMove::Mode::kAir, air.Airborne(t0));
	CHECK(kept.x == 0.0f);
	CHECK(kept.y == 0.0f);
	CHECK(kept.z == 4.0f);
	// Its friend jumps: nothing of the fall, every update of the jump.
	for (int i = 0; i < 20; ++i) {
		const auto now = t0 + 33ms * (i + 1);
		air.Saw(true, now);
		CHECK(air.Airborne(now));
		kept = StandInMove::Kept(fall, StandInMove::Mode::kAir, air.Airborne(now));
		CHECK(kept.x == 0.0f);
		CHECK(kept.y == 0.0f);
		CHECK(kept.z == 0.0f);
	}
	// Landed by their states: still held for LANDED (the flag is read up to a state ahead of what is drawn), then the footing.
	const auto landed = t0 + 33ms * 21;
	air.Saw(false, landed);
	CHECK(air.Airborne(landed));
	CHECK(air.Airborne(landed - 33ms + StandInMove::LANDED - 1ms));  // LANDED from the last Saw(true), 33 ms before
	CHECK(!air.Airborne(landed - 33ms + StandInMove::LANDED));
	kept = StandInMove::Kept(step, StandInMove::Mode::kAir, air.Airborne(landed + 200ms));
	CHECK(kept.z == 4.0f);
	// The other modes are as they were whatever the air says.
	CHECK(StandInMove::Kept(fall, StandInMove::Mode::kHold, true).z == -25.0f);
	CHECK(StandInMove::Kept(step, StandInMove::Mode::kAll, false).z == 0.0f);
	CHECK(StandInMove::Kept(fall, StandInMove::Mode::kLet, true).z == -25.0f);
	CHECK(std::string_view{ StandInMove::Name(StandInMove::Mode::kAir) } == "air");
}

TEST("stand-in move: the tally shows the fall held in the air and the footing let on the ground")
{
	StandInMove::Tally tally;
	const StandInMove::Delta stair{ 0.0f, 9.0f, 5.0f };
	const StandInMove::Delta fall{ 0.0f, 0.0f, -20.0f };
	tally.Add(stair, StandInMove::Kept(stair, StandInMove::Mode::kAir, false));
	tally.Add(fall, StandInMove::Kept(fall, StandInMove::Mode::kAir, true));
	CHECK(std::abs(tally.askedZ + 15.0f) < 0.001f);
	CHECK(std::abs(tally.appliedZ - 5.0f) < 0.001f);
	CHECK(tally.applied == 0.0f);
}

TEST("stand-in move: our legs' speed and direction are put back only for a puppet whose update fed them and that is still ours to drive")
{
	CHECK(StandInMove::FeedsBack(true, false, false, false));
	// Its update did not feed them: a dead mirror, its own AI's turn, furniture, lying down or no target (the update clears them).
	CHECK(!StandInMove::FeedsBack(false, false, false, false));
	// Fed, but since then its AI was let run, furniture holds it, or (a mirror) it died: the engine's own feedback stands.
	CHECK(!StandInMove::FeedsBack(true, true, false, false));
	CHECK(!StandInMove::FeedsBack(true, false, true, false));
	CHECK(!StandInMove::FeedsBack(true, false, false, true));
}

TEST("stand-in move: in the air the controller's fall is not let onto a puppet we place, in air and all")
{
	// The rig: the body dropped 3-5 u between two of our updates 7 ms apart while its friend rose, the controller in the air.
	constexpr std::int32_t inAir = 2;
	constexpr std::int32_t jumping = 1;
	CHECK(StandInMove::KeepsHeight(StandInMove::Mode::kAir, true, true, inAir, 120.0f, 116.0f));
	CHECK(StandInMove::KeepsHeight(StandInMove::Mode::kAir, true, true, jumping, 120.0f, 116.0f));
	// The friend in the air, our controller on the ground (its arc starts over our ground): the arc is the friend's still.
	CHECK(StandInMove::KeepsHeight(StandInMove::Mode::kAir, true, true, 0, 120.0f, 121.0f));
	// All: the height is the friend's alone, up or down, in the air or not.
	CHECK(StandInMove::KeepsHeight(StandInMove::Mode::kAll, true, false, 0, 120.0f, 125.0f));
	CHECK(StandInMove::KeepsHeight(StandInMove::Mode::kAll, true, false, inAir, 120.0f, 116.0f));
}

TEST("stand-in move: on the ground the footing stays ours, and a controller falling off a rim is not let take the body down")
{
	constexpr std::int32_t onGround = 0;
	constexpr std::int32_t inAir = 2;
	for (const auto mode : { StandInMove::Mode::kAir, StandInMove::Mode::kHold }) {
		// A step up (stairs, a curb) or a controller on the ground following a slope down: our ground, let through.
		CHECK(!StandInMove::KeepsHeight(mode, true, false, onGround, 100.0f, 108.0f));
		CHECK(!StandInMove::KeepsHeight(mode, true, false, onGround, 100.0f, 97.0f));
		// Off the ground while its friend stands (a rim, a ledge's edge): not under where we put it ...
		CHECK(StandInMove::KeepsHeight(mode, true, false, inAir, 100.0f, 96.0f));
		CHECK(StandInMove::KeepsHeight(mode, true, false, 1, 100.0f, 96.0f));
		// ... but a controller off the ground that the step took up is let through.
		CHECK(!StandInMove::KeepsHeight(mode, true, false, inAir, 100.0f, 101.0f));
		// No controller to read: the engine's.
		CHECK(!StandInMove::KeepsHeight(mode, true, false, -1, 100.0f, 96.0f));
	}
	CHECK(StandInMove::Falling(1));
	CHECK(StandInMove::Falling(2));
	CHECK(!StandInMove::Falling(0));
	CHECK(!StandInMove::Falling(3));
	CHECK(!StandInMove::Falling(-1));
}

TEST("stand-in move: a puppet not ours to place, or with the walk let through, takes the controller's height")
{
	constexpr std::int32_t inAir = 2;
	// Not held (furniture, its own AI's turn in power armor, a dead mirror's ragdoll: Holds false, or a died mirror).
	for (const auto mode : { StandInMove::Mode::kAir, StandInMove::Mode::kAll, StandInMove::Mode::kHold }) {
		CHECK(!StandInMove::KeepsHeight(mode, false, true, inAir, 120.0f, 100.0f));
	}
	// Let (as shipped up to 0.29): the engine's as it likes, even if called held.
	CHECK(!StandInMove::KeepsHeight(StandInMove::Mode::kLet, true, true, inAir, 120.0f, 100.0f));
	// Holds itself: a puppet furniture holds or its AI drives is never held, so never kept.
	CHECK(!StandInMove::Holds(StandInMove::Mode::kAir, false, false));
	CHECK(!StandInMove::Holds(StandInMove::Mode::kAir, true, true));
}

TEST("stand-in move: the step ends' tally keeps the last heights and the worst drop")
{
	StandInMove::Finish finish;
	CHECK(finish.calls == 0);
	CHECK(finish.state == -1);
	finish.Add(120.0f, 116.0f, 120.0f, true, 2);   // kept: the write left it where it was
	finish.Add(121.0f, 119.5f, 119.5f, false, 0);  // let: the write took it down 1.5 u
	finish.Add(119.5f, 122.0f, 122.0f, false, 0);  // a step up
	CHECK(finish.calls == 3);
	CHECK(finish.kept == 1);
	CHECK(finish.was == 119.5f);
	CHECK(finish.step == 122.0f);
	CHECK(finish.after == 122.0f);
	CHECK(std::abs(finish.drop - 4.0f) < 0.001f);
	CHECK(finish.state == 0);
	// Without a path rise (as the first version's callers had it): no step up's against anything, the lift is still counted.
	CHECK(std::abs(finish.lift - 2.5f) < 0.001f);
	CHECK(finish.rise == 0.0f);
	CHECK(finish.against == 0);
}

TEST("stand-in move: the step ends' tally counts the steps up and those against its friend's way")
{
	StandInMove::Finish finish;
	finish.Add(100.0f, 97.0f, 100.0f, true, 0, 250.0f);    // a friend rising, the footing snapping down: against
	finish.Add(110.0f, 112.0f, 110.0f, true, 0, -250.0f);  // coming down, the capsule stepping up: against
	finish.Add(110.0f, 108.0f, 108.0f, false, 0, -250.0f); // coming down, the step down with them: not against
	finish.Add(110.0f, 113.0f, 113.0f, false, 0, 10.0f);   // a level path's step up (a curb): not against
	CHECK(finish.calls == 4);
	CHECK(finish.kept == 2);
	CHECK(finish.against == 2);
	CHECK(std::abs(finish.lift - 3.0f) < 0.001f);
	CHECK(std::abs(finish.drop - 3.0f) < 0.001f);
	CHECK(finish.rise == 10.0f);
	// The 3D's heights are the probe's to fill in (Puppets::MoveFinishHook): not seen until then, which the trace writes -99999.
	CHECK(std::isnan(finish.drawnZ));
	CHECK(std::isnan(finish.localZ));
}

TEST("stand-in move: while its friend's path goes up or down, the controller's footing is not let move the height either way")
{
	using StandInMove::Height;
	constexpr std::int32_t onGround = 0;
	constexpr float        rising = 300.0f;   // a jump's take-off, stairs run up
	constexpr float        falling = -300.0f; // a landing, stairs run down
	for (const auto mode : { StandInMove::Mode::kAir, StandInMove::Mode::kHold }) {
		// Its friend going up or down: on the ground, both ways, whatever the friend's states say of the air yet.
		for (const float rise : { rising, falling, StandInMove::VERTICAL_FROM + 1.0f, -StandInMove::VERTICAL_FROM - 1.0f }) {
			CHECK(StandInMove::KeepsHeight(mode, true, false, onGround, 100.0f, 96.0f, rise));
			CHECK(StandInMove::KeepsHeight(mode, true, false, onGround, 100.0f, 104.0f, rise));
			CHECK(StandInMove::KeepsHeight(mode, true, false, onGround, 100.0f, 104.0f, rise, Height::kOurs));
		}
		// A level path (standing, a gentle slope walked, a curb's foot): the footing is our ground's, as before.
		for (const float rise : { 0.0f, StandInMove::VERTICAL_FROM, -StandInMove::VERTICAL_FROM, 12.0f }) {
			CHECK(!StandInMove::KeepsHeight(mode, true, false, onGround, 100.0f, 96.0f, rise));
			CHECK(!StandInMove::KeepsHeight(mode, true, false, onGround, 100.0f, 104.0f, rise));
		}
		// fall (PR 911's first version): only the falls off the ground; the footing moves the height whatever the path does.
		CHECK(!StandInMove::KeepsHeight(mode, true, false, onGround, 100.0f, 96.0f, rising, Height::kFall));
		CHECK(!StandInMove::KeepsHeight(mode, true, false, onGround, 100.0f, 104.0f, falling, Height::kFall));
		CHECK(StandInMove::KeepsHeight(mode, true, false, 2, 100.0f, 96.0f, 0.0f, Height::kFall));
		// Not ours to place: the engine's, rising or not.
		CHECK(!StandInMove::KeepsHeight(mode, false, false, onGround, 100.0f, 96.0f, rising));
	}
	CHECK(StandInMove::KeepsHeight(StandInMove::Mode::kAir, true, true, onGround, 100.0f, 104.0f, 0.0f, Height::kFall));
	// Let: the engine's, rising or not.
	CHECK(!StandInMove::KeepsHeight(StandInMove::Mode::kLet, true, false, onGround, 100.0f, 96.0f, rising));
	// engine (as before PR 911): nothing is kept, not even in the air or with the walk all held.
	CHECK(!StandInMove::KeepsHeight(StandInMove::Mode::kAll, true, true, 2, 100.0f, 96.0f, rising, Height::kEngine));
	CHECK(!StandInMove::KeepsHeight(StandInMove::Mode::kAir, true, true, 2, 100.0f, 96.0f, rising, Height::kEngine));
	CHECK(!StandInMove::KeepsHeight(StandInMove::Mode::kHold, true, false, 2, 100.0f, 96.0f, rising, Height::kEngine));

	CHECK(StandInMove::Climbing(StandInMove::VERTICAL_FROM + 0.1f));
	CHECK(StandInMove::Climbing(-StandInMove::VERTICAL_FROM - 0.1f));
	CHECK(!StandInMove::Climbing(StandInMove::VERTICAL_FROM));
	CHECK(!StandInMove::Climbing(0.0f));
	CHECK(StandInMove::Against(rising, 100.0f, 99.0f));
	CHECK(!StandInMove::Against(rising, 100.0f, 101.0f));
	CHECK(StandInMove::Against(falling, 100.0f, 101.0f));
	CHECK(!StandInMove::Against(falling, 100.0f, 99.0f));
	CHECK(!StandInMove::Against(10.0f, 100.0f, 90.0f));
	CHECK(std::string_view{ StandInMove::Name(Height::kOurs) } == "ours");
	CHECK(std::string_view{ StandInMove::Name(Height::kFall) } == "fall");
	CHECK(std::string_view{ StandInMove::Name(Height::kEngine) } == "engine");
}

TEST("stand-in move: a jump with the controller's footing fighting it draws back-steps with fall, none with ours")
{
	using namespace std::chrono_literals;
	using Clock = MotionPath::Clock;
	const auto start = Clock::time_point{} + 1h;
	const auto at = [&](float a_seconds) { return start + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<float>(a_seconds)); };
	// The friend's height: a jump from 0.5 s, 45 u up at 0.8 s, down at 1.1 s, onto a step 6 u lower, then stairs down to 1.6 s.
	const auto friendAt = [](float a_t) {
		if (a_t < 0.5f) {
			return 0.0f;
		}
		const float p = a_t - 0.5f;
		if (p < 0.6f) {
			return 300.0f * p - 500.0f * p * p;
		}
		return a_t < 1.2f ? -6.0f : (std::max)(-6.0f - 120.0f * (a_t - 1.2f), -54.0f);
	};
	const auto run = [&](StandInMove::Height a_height, int& a_backSteps, int& a_counted) {
		std::uint32_t seed = 12345;
		const auto    noise = [&] {  // the controller's footing: a snap or a step of up to 4 u either way, frame to frame
			seed = seed * 1664525u + 1013904223u;
			return (static_cast<float>(seed >> 8) / static_cast<float>(1u << 24)) * 8.0f - 4.0f;
		};
		float drawn = 0.0f;
		float friendBefore = friendAt(0.0f);
		for (int frame = 1; frame < 120; ++frame) {  // 60 fps, 2 s
			const float t = frame / 60.0f;
			// Its path: the friend's states every 33 ms, drawn 100 ms after; the air the states say is not used (worst case:
			// the window never opens, so everything here is on the ground's decision).
			MotionPath::Path path;
			for (int s = -6; s <= 6; ++s) {
				const float st = std::floor(t / 0.033f) * 0.033f + s * 0.033f;
				path.Add({ at(st + 0.1f), 0.0f, 0.0f, friendAt(st), 0.0f });
			}
			const float put = path.At(at(t))->z;
			const float rise = MotionDrive::VerticalSpeed(path, at(t), StandInMove::VERTICAL_WINDOW);
			const float step = put + noise();
			const bool  keep = StandInMove::KeepsHeight(StandInMove::Mode::kAir, true, false, 0, put, step, rise, a_height);
			const float now = keep ? put : step;
			const float friendNow = friendAt(t - 0.1f);
			const float friendStep = friendNow - friendBefore;
			const float drawnStep = now - drawn;
			if (std::abs(friendStep) > 0.5f) {
				++a_counted;
				a_backSteps += std::abs(drawnStep) > 0.5f && drawnStep * friendStep < 0.0f ? 1 : 0;
			}
			drawn = now;
			friendBefore = friendNow;
		}
	};
	int oursBack = 0;
	int oursCounted = 0;
	int fallBack = 0;
	int fallCounted = 0;
	run(StandInMove::Height::kOurs, oursBack, oursCounted);
	run(StandInMove::Height::kFall, fallBack, fallCounted);
	CHECK(oursCounted > 40);
	CHECK(oursCounted == fallCounted);
	CHECK(fallBack > oursCounted / 10);  // the footing's noise against a moving friend
	CHECK(oursBack == 0);                // the path's height, its own way, every frame the friend goes up or down
}

TEST("stand-in move: the move-finish sink is hooked only when its code is as 1.11.240 has it")
{
	namespace Code = StandInMove::FinishCode;
	// The sink at 0x140CAC7D0, its call at +0x19C to 0x140E1C7F0 (rel32 0x0016FE79, as the game has it).
	constexpr std::uintptr_t sink = 0x140CAC7D0;
	constexpr std::uintptr_t write = 0x140E1C7F0;
	constexpr std::uintptr_t site = sink + Code::SITE_AT;
	static_assert(site == 0x140CAC96C);
	std::array<std::uint8_t, Code::SITE_SIZE> call{};
	std::copy(Code::SITE.begin(), Code::SITE.end(), call.begin());
	constexpr auto rel = static_cast<std::int32_t>(write - (site + Code::SITE_SIZE));
	static_assert(rel == 0x0016FE79);
	std::memcpy(call.data() + Code::SITE.size(), &rel, sizeof(rel));
	CHECK(Code::AsRead(Code::SINK_HEAD, call, site, write, Code::WRITE_BACK_HEAD));
	// Another target of the call (a plugin's detour, another version): refused.
	CHECK(!Code::AsRead(Code::SINK_HEAD, call, site, write + 0x10, Code::WRITE_BACK_HEAD));
	// A byte of the sink's head changed (a jump patched over its start): refused.
	auto head = Code::SINK_HEAD;
	head[0] = 0xE9;
	CHECK(!Code::AsRead(head, call, site, write, Code::WRITE_BACK_HEAD));
	// The event kept elsewhere than r14 at the call (mov rdx,r15): refused.
	auto other = call;
	other[2] = 0xD7;
	CHECK(!Code::AsRead(Code::SINK_HEAD, other, site, write, Code::WRITE_BACK_HEAD));
	// The write-back reads the event differently (movss xmm0,[rdx+0Ch]): refused.
	auto back = Code::WRITE_BACK_HEAD;
	back[back.size() - 1] = 0x0C;
	CHECK(!Code::AsRead(Code::SINK_HEAD, call, site, write, back));
	// The call to the write-back at +0x1A2 (0x140CAC972), in the sink's middle: not a call any more, or its rel32 changed by
	// one byte (moved by a game update, or a plugin's detour): refused.
	static_assert(Code::CALL_AT == 0x1A2 && sink + Code::CALL_AT == 0x140CAC972);
	auto notCall = call;
	notCall[Code::CALL_AT - Code::SITE_AT] = 0xE9;
	CHECK(!Code::AsRead(Code::SINK_HEAD, notCall, site, write, Code::WRITE_BACK_HEAD));
	for (std::size_t i = 0; i < 4; ++i) {
		auto moved = call;
		moved[Code::SITE.size() + i] ^= 0x01;
		CHECK(!Code::AsRead(Code::SINK_HEAD, moved, site, write, Code::WRITE_BACK_HEAD));
	}
	// Too few bytes read: refused.
	CHECK(!Code::AsRead(std::span<const std::uint8_t>{ Code::SINK_HEAD.data(), 10 }, call, site, write, Code::WRITE_BACK_HEAD));
}

TEST("stand-in move: a puppet riding an actor is held whole in every held mode, so it never drops under its seat in flight")
{
	using StandInMove::Mode;
	const StandInMove::Delta fall{ 0.0f, 0.0f, -25.0f };  // the controller's fall, nothing under a flying bird
	// Its friend's states never say they are in the air (a seated player is not): held in the air let the fall through.
	CHECK(StandInMove::Kept(fall, StandInMove::ModeFor(Mode::kAir, false), false).z == -25.0f);
	for (const auto mode : { Mode::kHold, Mode::kAll, Mode::kAir }) {
		const auto riding = StandInMove::ModeFor(mode, true);
		CHECK(riding == Mode::kAll);
		CHECK(StandInMove::Holds(riding, true, false));
		const auto kept = StandInMove::Kept(fall, riding, false);
		CHECK(kept.x == 0.0f);
		CHECK(kept.y == 0.0f);
		CHECK(kept.z == 0.0f);
		// Not riding: the mode as it is.
		CHECK(StandInMove::ModeFor(mode, false) == mode);
	}
	// Let through (the dev switch) stays let through, and one held for furniture (a seat) or its own AI is the engine's.
	CHECK(StandInMove::ModeFor(Mode::kLet, true) == Mode::kLet);
	CHECK(!StandInMove::Holds(StandInMove::ModeFor(Mode::kAir, true), false, false));
	CHECK(!StandInMove::Holds(StandInMove::ModeFor(Mode::kAir, true), true, true));
}
