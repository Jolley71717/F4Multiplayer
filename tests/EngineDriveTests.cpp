#include "Test.h"

#include "game/EngineDrive.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <optional>

// A live puppet moved by the engine's own movement step with our step (src/game/EngineDrive.h, puppetdrive move on): the
// step in the actor's own frame, the catch-up and snap rule, who moves it, and the swim as the engine starts and stops it.
namespace
{
	using EngineDrive::Vec;

	constexpr float PI = std::numbers::pi_v<float>;
	constexpr float FRAME = 1.0f / 60.0f;

	bool Near(float a_a, float a_b, float a_within = 1e-4f)
	{
		return std::abs(a_a - a_b) <= a_within;
	}

	bool Near(const Vec& a_a, const Vec& a_b, float a_within = 1e-4f)
	{
		return Near(a_a.x, a_b.x, a_within) && Near(a_a.y, a_b.y, a_within) && Near(a_a.z, a_b.z, a_within);
	}

	// One puppet's engine-driven frames as MoveStepHook runs them (EngineDrive::Choose): its friend's jump count looked at each
	// frame, the last snap's time and cause, what a stall left owed. a_take: how much of each step the body takes (1, or 0 for
	// a wall); a_lands: whether a snap puts it on its path (false: a placement that does not take).
	struct Drive
	{
		Vec                     body{};
		float                   since = std::numeric_limits<float>::infinity();
		EngineDrive::Snap       last = EngineDrive::Snap::kNone;
		Vec                     owed{};
		std::optional<std::uint32_t> seen;
		int                     snaps = 0;
		int                     jumps = 0;
		int                     jumpsInGap = 0;  // a jump within SNAP_GAP of a jump
		float                   lastJump = -std::numeric_limits<float>::infinity();
		float                   t = 0.0f;

		EngineDrive::Snap Frame(const Vec& a_target, const Vec& a_velocity, float a_dt, std::uint32_t a_jumps, float a_take = 1.0f, bool a_lands = true)
		{
			t += a_dt;
			since += a_dt;
			const bool jumped = seen && *seen != a_jumps;
			seen = a_jumps;
			const auto choice = EngineDrive::Choose(body, a_target, a_velocity, a_dt, false, owed, true, true, jumped, since, last);
			const auto snap = choice.step.snap;
			if (snap != EngineDrive::Snap::kNone) {
				++snaps;
				if (snap == EngineDrive::Snap::kJump) {
					++jumps;
					jumpsInGap += t - lastJump < EngineDrive::SNAP_GAP - 1e-4f;
					lastJump = t;
				}
				since = 0.0f;
				last = snap;
				owed = {};
				if (a_lands) {
					body = a_target;
				}
				return snap;
			}
			body = body + choice.step.delta * a_take;
			owed = choice.step.owed;
			return snap;
		}
	};

	// The engine's own move of an actor in an unattached cell (Actor::ApplyMovementDelta +CAB070): position + M^T delta, M the
	// heading's matrix as +346FA0 builds it: rows (cos h, -sin h, 0), (sin h, cos h, 0), (0, 0, 1).
	Vec EngineWorld(const Vec& a_local, float a_heading)
	{
		const float m[3][3] = {
			{ std::cos(a_heading), -std::sin(a_heading), 0.0f },
			{ std::sin(a_heading), std::cos(a_heading), 0.0f },
			{ 0.0f, 0.0f, 1.0f },
		};
		return {
			a_local.x * m[0][0] + a_local.y * m[1][0] + a_local.z * m[2][0],
			a_local.x * m[0][1] + a_local.y * m[1][1] + a_local.z * m[2][1],
			a_local.x * m[0][2] + a_local.y * m[1][2] + a_local.z * m[2][2],
		};
	}

	// An engine that carries the body by what it is asked, times a_take (1: all of it; under 1: something holds it back, a
	// slope or a crowd), for a_seconds of a friend running along x at a_speed from 0; the body starts a_start off. The worst
	// error after the first second, and the snaps.
	struct Ran
	{
		float worstAfter = 0.0f;
		float last = 0.0f;
		int   snaps = 0;
		int   backSteps = 0;
	};

	Ran Run(float a_speed, Vec a_start, float a_take, float a_seconds = 3.0f)
	{
		Ran  out;
		Vec  body = a_start;
		Vec  eased{};
		bool first = true;
		for (float t = FRAME; t <= a_seconds; t += FRAME) {
			const Vec target{ a_speed * t, 0.0f, 0.0f };
			const Vec velocity{ a_speed, 0.0f, 0.0f };
			eased = first ? velocity : EngineDrive::Ease(eased, velocity, FRAME, 0.1f);
			first = false;
			const auto step = EngineDrive::Plan(body, target, eased, FRAME, false);
			if (step.snap != EngineDrive::Snap::kNone) {
				++out.snaps;
				body = target;
				continue;
			}
			out.backSteps += step.delta.x < -0.01f;
			body = body + step.delta * a_take;
			if (t > 1.0f) {
				out.worstAfter = (std::max)(out.worstAfter, step.error);
			}
			out.last = step.error;
		}
		return out;
	}
}

TEST("EngineDrive: a step in the actor's own frame is +y ahead and +x to its right")
{
	// Facing north (heading 0): its frame is the world's.
	CHECK(Near(EngineDrive::ToLocal({ 3.0f, 4.0f, 5.0f }, 0.0f), { 3.0f, 4.0f, 5.0f }));
	// Facing east (a quarter turn): east is ahead, south is to its right, up stays up.
	CHECK(Near(EngineDrive::ToLocal({ 1.0f, 0.0f, 0.0f }, PI / 2.0f), { 0.0f, 1.0f, 0.0f }));
	CHECK(Near(EngineDrive::ToLocal({ 0.0f, -1.0f, 2.0f }, PI / 2.0f), { 1.0f, 0.0f, 2.0f }));
	// Facing south: north is behind.
	CHECK(Near(EngineDrive::ToLocal({ 0.0f, 10.0f, 0.0f }, PI), { 0.0f, -10.0f, 0.0f }, 1e-3f));
}

TEST("EngineDrive: the engine moves the local step back onto the world step it came from, at any heading")
{
	const Vec world{ 6.5f, -2.25f, 0.75f };
	for (float heading = -7.0f; heading <= 7.0f; heading += 0.37f) {
		const auto local = EngineDrive::ToLocal(world, heading);
		CHECK(Near(EngineWorld(local, heading), world, 1e-4f));
		CHECK(Near(EngineDrive::ToWorld(local, heading), world, 1e-4f));
	}
}

TEST("EngineDrive: the turn to the path's heading goes the short way round")
{
	CHECK(Near(EngineDrive::TurnBy(0.0f, 0.5f), 0.5f));
	CHECK(Near(EngineDrive::TurnBy(0.5f, 0.0f), -0.5f));
	CHECK(Near(EngineDrive::TurnBy(3.0f, -3.0f), 2.0f * PI - 6.0f, 1e-4f));  // across pi: a small turn on, not most of one back
	CHECK(Near(EngineDrive::TurnBy(-3.0f, 3.0f), 6.0f - 2.0f * PI, 1e-4f));
	CHECK(Near(EngineDrive::TurnBy(0.25f, 0.25f + 4.0f * PI), 0.0f, 1e-4f));
	CHECK(std::abs(EngineDrive::TurnBy(0.0f, PI)) <= PI + 1e-5f);
	CHECK(EngineDrive::TurnBy(std::numeric_limits<float>::quiet_NaN(), 1.0f) == 0.0f);
}

TEST("EngineDrive: on its path, the step is the path's velocity for the frame and nothing more")
{
	const auto step = EngineDrive::Plan({ 100.0f, 0.0f, 0.0f }, { 100.0f, 0.0f, 0.0f }, { 400.0f, 0.0f, 0.0f }, FRAME, false);
	CHECK(step.snap == EngineDrive::Snap::kNone);
	CHECK(!step.corrected);
	CHECK(Near(step.delta, { 400.0f * FRAME, 0.0f, 0.0f }));
	CHECK(Near(step.velocity, { 400.0f, 0.0f, 0.0f }, 1e-2f));
}

TEST("EngineDrive: off its path, a bounded part of the error is caught up each frame")
{
	EngineDrive::Tuning tuning;
	// 60 u behind a walking friend: more than the cap allows in one frame.
	const auto step = EngineDrive::Plan({ 40.0f, 0.0f, 0.0f }, { 100.0f, 0.0f, 0.0f }, { 150.0f, 0.0f, 0.0f }, FRAME, false, tuning);
	CHECK(step.snap == EngineDrive::Snap::kNone);
	CHECK(step.corrected);
	CHECK(Near(step.error, 60.0f));
	const float correction = step.delta.x - 150.0f * FRAME;
	CHECK(correction > 0.0f);
	CHECK(correction <= tuning.catchUpMax * FRAME + 1e-4f);
	// A small error is taken out by (1 - e^(-dt/catchUp)) of it.
	const auto small = EngineDrive::Plan({ 98.0f, 0.0f, 0.0f }, { 100.0f, 0.0f, 0.0f }, {}, FRAME, false, tuning);
	CHECK(Near(small.delta.x, 2.0f * (1.0f - std::exp(-FRAME / tuning.catchUp)), 1e-4f));
	CHECK(!small.corrected);  // under Tuning::noticed
}

TEST("EngineDrive: a body the engine carries as asked closes on its path and stays on it")
{
	const auto ran = Run(400.0f, { -60.0f, 30.0f, 0.0f }, 1.0f);
	CHECK(ran.snaps == 0);
	CHECK(ran.worstAfter < 2.0f);
	CHECK(ran.last < 0.5f);
	CHECK(ran.backSteps == 0);
}

TEST("EngineDrive: a body the engine holds back a little keeps up by its correction, with no snap")
{
	// 85% of every step taken (a slope, a crowd): the correction makes it up and the error stays small and bounded.
	const auto ran = Run(400.0f, {}, 0.85f);
	CHECK(ran.snaps == 0);
	CHECK(ran.worstAfter < 40.0f);
	CHECK(ran.backSteps == 0);
}

TEST("EngineDrive: a body stuck where the friend's game has none is put on its path past the snap distance")
{
	// Nothing taken (a wall here, a door closed in one game only): the error grows until it is put there.
	const auto ran = Run(300.0f, {}, 0.0f, 2.0f);
	CHECK(ran.snaps >= 1);
}

TEST("EngineDrive: put on its path far off across the ground, far off up or down, or at a NaN; never for a stall")
{
	EngineDrive::Tuning tuning;
	const Vec           here{ 0.0f, 0.0f, 0.0f };
	// A stall at 0 u off (a live session: 950 of these in 40 minutes, each warping the controller): stepped on, not placed.
	const auto stall = EngineDrive::Plan(here, here, { 300.0f, 0.0f, 0.0f }, tuning.maxFrame + 0.01f, false, tuning);
	CHECK(stall.snap == EngineDrive::Snap::kNone);
	CHECK(stall.stalled);
	CHECK(Near(stall.delta.x, 300.0f * tuning.maxFrame));  // its time clamped to maxFrame
	CHECK(Near(stall.velocity.x, 300.0f));
	CHECK(!EngineDrive::Plan(here, here, {}, tuning.maxFrame, false, tuning).stalled);
	// A long stall far behind: caught up with no faster than ever (catchUpMax), not placed.
	const auto behind = EngineDrive::Plan(here, { 100.0f, 0.0f, 0.0f }, {}, 5.0f, false, tuning);
	CHECK(behind.snap == EngineDrive::Snap::kNone);
	CHECK(behind.delta.x > 0.0f);
	CHECK(behind.delta.x <= tuning.catchUpMax * tuning.maxFrame + 0.01f);
	// Past the snap distances a long frame still snaps, as a short one does: for the offset, not the frame.
	CHECK(EngineDrive::Plan(here, { tuning.snapXY + 1.0f, 0.0f, 0.0f }, {}, 5.0f, false, tuning).snap == EngineDrive::Snap::kFar);
	CHECK(EngineDrive::Plan(here, { tuning.snapXY + 1.0f, 0.0f, 0.0f }, {}, FRAME, false, tuning).snap == EngineDrive::Snap::kFar);
	CHECK(EngineDrive::Plan(here, { tuning.snapXY - 1.0f, 0.0f, 0.0f }, {}, FRAME, false, tuning).snap == EngineDrive::Snap::kNone);
	CHECK(EngineDrive::Plan(here, { 0.0f, 0.0f, -(tuning.snapZ + 1.0f) }, {}, FRAME, false, tuning).snap == EngineDrive::Snap::kFarUp);
	CHECK(EngineDrive::Plan(here, { 0.0f, 0.0f, tuning.snapZ - 1.0f }, {}, FRAME, false, tuning).snap == EngineDrive::Snap::kNone);
	CHECK(EngineDrive::Plan(here, { std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f }, {}, FRAME, false, tuning).snap == EngineDrive::Snap::kFar);
	CHECK(std::string_view{ EngineDrive::Name(EngineDrive::Snap::kFarUp) } == "farUp");
}

TEST("EngineDrive: on the ground the step is across it only; swimming it goes up and down too")
{
	// The path 20 u up (stairs, or the friend's floor): on the ground the controller keeps the body on our ground.
	const auto ground = EngineDrive::Plan({}, { 0.0f, 0.0f, 20.0f }, { 100.0f, 0.0f, 50.0f }, FRAME, false);
	CHECK(ground.delta.z == 0.0f);
	CHECK(ground.velocity.z == 0.0f);
	CHECK(Near(ground.delta.x, 100.0f * FRAME));
	CHECK(!ground.corrected);  // its error is across the ground: none
	// Swimming (the controller's swim state keeps a step's height): the dive is the friend's.
	const auto swim = EngineDrive::Plan({}, { 0.0f, 0.0f, -20.0f }, { 0.0f, 0.0f, -50.0f }, FRAME, true);
	CHECK(swim.delta.z < -50.0f * FRAME);
	CHECK(swim.corrected);
}

TEST("EngineDrive: running, a body ahead of its path slows rather than stepping back")
{
	const auto step = EngineDrive::Plan({ 120.0f, 0.0f, 0.0f }, { 100.0f, 0.0f, 0.0f }, { 400.0f, 0.0f, 0.0f }, FRAME, false);
	CHECK(step.delta.x >= 0.0f);
	CHECK(step.delta.x < 400.0f * FRAME);
	// Standing, it may step back onto its path.
	const auto still = EngineDrive::Plan({ 110.0f, 0.0f, 0.0f }, { 100.0f, 0.0f, 0.0f }, {}, FRAME, false);
	CHECK(still.delta.x < 0.0f);
}

TEST("EngineDrive: a second step in one frame moves nothing")
{
	const auto step = EngineDrive::Plan({ 90.0f, 0.0f, 0.0f }, { 100.0f, 0.0f, 0.0f }, { 400.0f, 0.0f, 0.0f }, 0.0f, false);
	CHECK(step.snap == EngineDrive::Snap::kNone);
	CHECK(Near(step.delta, {}));
	CHECK(Near(step.velocity, {}));
}

TEST("EngineDrive: the path's velocity is eased with half the window as its time constant")
{
	const Vec path{ 400.0f, 0.0f, 0.0f };
	CHECK(Near(EngineDrive::Ease({}, path, 0.0f, 0.1f), {}));
	const auto once = EngineDrive::Ease({}, path, 0.05f, 0.1f);
	CHECK(Near(once.x, 400.0f * (1.0f - std::exp(-1.0f)), 1e-3f));
	Vec eased{};
	for (int i = 0; i < 60; ++i) {
		eased = EngineDrive::Ease(eased, path, FRAME, 0.1f);
	}
	CHECK(Near(eased.x, 400.0f, 0.5f));
}

TEST("EngineDrive: the engine moves only a live gliding puppet on the ground whose graph does not drive it")
{
	EngineDrive::Facts facts{ .live = true, .gliding = true, .started = true };
	CHECK(EngineDrive::Decide(facts) == EngineDrive::Who::kEngine);
	auto f = facts;
	f.live = false;
	CHECK(EngineDrive::Decide(f) == EngineDrive::Who::kOurs);
	f = facts;
	f.gliding = false;
	CHECK(EngineDrive::Decide(f) == EngineDrive::Who::kOurs);
	f = facts;
	f.started = false;  // its first frame, a new space: our update puts it there first
	CHECK(EngineDrive::Decide(f) == EngineDrive::Who::kOurs);
	f = facts;
	f.airborne = true;
	CHECK(EngineDrive::Decide(f) == EngineDrive::Who::kAir);
	f.animationDriven = true;
	CHECK(EngineDrive::Decide(f) == EngineDrive::Who::kAir);
	f = facts;
	f.animationDriven = true;
	CHECK(EngineDrive::Decide(f) == EngineDrive::Who::kGraph);
}

TEST("EngineDrive: the engine's own step runs for a body it holds still, and for a second caller in one frame")
{
	EngineDrive::Facts facts{ .live = true, .gliding = true, .started = true };
	auto               f = facts;
	f.stilled = true;
	CHECK(EngineDrive::Decide(f) == EngineDrive::Who::kStill);
	f.airborne = true;  // knocked down in the air: still the engine's step that holds it
	CHECK(EngineDrive::Decide(f) == EngineDrive::Who::kStill);
	f = facts;
	f.again = true;  // the loop over the high actors after its job: it already took ours this frame
	CHECK(EngineDrive::Decide(f) == EngineDrive::Who::kAgain);
	f.live = false;
	CHECK(EngineDrive::Decide(f) == EngineDrive::Who::kOurs);
	// What +C66910 holds still: +C74250, reanimating, a knock state, and sitting; taken wider: any life state but alive.
	CHECK(!EngineDrive::Stilled(false, false, 0, 0, 0));
	CHECK(EngineDrive::Stilled(true, false, 0, 0, 0));
	CHECK(EngineDrive::Stilled(false, true, 0, 0, 0));
	CHECK(EngineDrive::Stilled(false, false, 6, 0, 0));
	CHECK(EngineDrive::Stilled(false, false, 0, 4, 0));
	CHECK(EngineDrive::Stilled(false, false, 0, 0, 3));
}

TEST("EngineDrive: a placed frame after one the engine moved glides on from where the body is, not where it was aimed")
{
	using namespace std::chrono_literals;
	const auto       start = MotionDrive::Clock::time_point{} + 1h;
	const auto       at = [&](float a_s) { return start + std::chrono::duration_cast<MotionDrive::Clock::duration>(std::chrono::duration<float>(a_s)); };
	MotionPath::Path path;
	for (int i = 0; i < 12; ++i) {
		const float t = 0.1f * static_cast<float>(i);
		path.Add({ at(t), 400.0f * t, 0.0f, 0.0f, 0.0f });
	}
	// The engine's last frame: its step was aimed 7 u ahead, a wall held the body back 60 u behind its path.
	const float      last = 0.5f;
	const Vec        found{ 400.0f * last - 60.0f, 0.0f, 0.0f };
	MotionDrive::State drive{ true, found + Vec{ 67.0f, 0.0f, 0.0f }, { 400.0f, 0.0f, 0.0f }, at(last) };
	EngineDrive::HandBack(drive, found);
	CHECK(Near(drive.position, found));
	MotionDrive::Tuning tuning;
	tuning.heightFromPath = true;
	const auto step = MotionDrive::Advance(drive, path, at(last + FRAME), tuning, found);
	CHECK(!step.placed);
	// From the body: a frame's run and part of the 60 u it is behind, not the 67 u jump to where the step was aimed.
	const float moved = step.position.x - found.x;
	CHECK(moved > 400.0f * FRAME - 0.1f);
	CHECK(moved < 400.0f * FRAME + 30.0f);
	CHECK(Near(step.error, 60.0f + 400.0f * FRAME, 0.5f));  // measured from the body
}

TEST("EngineDrive: a jump is put on its path before the engine's step: past the jump distance either way, a new space, a new body")
{
	EngineDrive::Tuning tuning;
	const Vec           here{ 100.0f, -50.0f, 20.0f };
	const auto          off = [&](float a_x, float a_y, float a_z) { return Vec{ here.x + a_x, here.y + a_y, here.z + a_z }; };
	// Within the jump distance: Plan's to decide (its own snaps at 128/160 u, a stall).
	CHECK(EngineDrive::Arrival(here, here, {}, {}, true, true, true, tuning) == EngineDrive::Snap::kNone);
	CHECK(EngineDrive::Arrival(here, off(tuning.jump - 1.0f, 0.0f, 0.0f), {}, {}, true, true, true, tuning) == EngineDrive::Snap::kNone);
	CHECK(EngineDrive::Arrival(here, off(0.0f, 0.0f, -(tuning.jump - 1.0f)), {}, {}, true, true, true, tuning) == EngineDrive::Snap::kNone);
	// The travel that was taken back: 3417 u across the ground.
	CHECK(EngineDrive::Arrival(here, off(3392.0f, 410.0f, 0.0f), {}, {}, true, true, true, tuning) == EngineDrive::Snap::kJump);
	CHECK(EngineDrive::Arrival(here, off(0.0f, tuning.jump + 1.0f, 0.0f), {}, {}, true, true, true, tuning) == EngineDrive::Snap::kJump);
	CHECK(EngineDrive::Arrival(here, off(0.0f, 0.0f, tuning.jump + 1.0f), {}, {}, true, true, true, tuning) == EngineDrive::Snap::kJump);
	CHECK(EngineDrive::Arrival(here, off(std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f), {}, {}, true, true, true, tuning) == EngineDrive::Snap::kJump);
	// A new space, however near: a door.
	CHECK(EngineDrive::Arrival(here, here, {}, {}, false, true, false, tuning) == EngineDrive::Snap::kSpace);
	CHECK(EngineDrive::Arrival(here, off(5000.0f, 0.0f, 0.0f), {}, {}, false, false, false, tuning) == EngineDrive::Snap::kSpace);
	// A new body (a fresh stand-in's 3D, a rebuilt one) only past Plan's snap distances: nearer, Plan catches it up (a
	// live session's fresh snaps were at 0 u off, each warping the controller and zeroing its velocity).
	CHECK(EngineDrive::Arrival(here, here, {}, {}, true, false, false, tuning) == EngineDrive::Snap::kNone);
	CHECK(EngineDrive::Arrival(here, off(tuning.snapXY - 1.0f, 0.0f, 0.0f), {}, {}, true, false, false, tuning) == EngineDrive::Snap::kNone);
	CHECK(EngineDrive::Arrival(here, off(tuning.snapXY + 1.0f, 0.0f, 0.0f), {}, {}, true, false, false, tuning) == EngineDrive::Snap::kFresh);
	CHECK(EngineDrive::Arrival(here, off(0.0f, 0.0f, tuning.snapZ + 1.0f), {}, {}, true, false, false, tuning) == EngineDrive::Snap::kFresh);
	CHECK(EngineDrive::Arrival(here, off(3392.0f, 410.0f, 0.0f), {}, {}, true, false, false, tuning) == EngineDrive::Snap::kFresh);
	// Far off with no jump of its friend's is no jump, however far: a long frame of ours. Plan judges it.
	CHECK(EngineDrive::Arrival(here, off(3392.0f, 410.0f, 0.0f), {}, {}, true, true, false, tuning) == EngineDrive::Snap::kNone);
	CHECK(EngineDrive::Arrival(here, off(0.0f, 0.0f, tuning.jump + 1.0f), {}, {}, true, true, false, tuning) == EngineDrive::Snap::kNone);
	// A NaN is put on its path all the same.
	CHECK(EngineDrive::Arrival(here, off(std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f), {}, {}, true, true, false, tuning) == EngineDrive::Snap::kJump);
	// A fresh body is judged past its path's run over the gap: 272 u behind after a 0.72 s frame at 400 u/s is on its path.
	const Vec run{ 400.0f * 0.72f, 0.0f, 0.0f };
	CHECK(EngineDrive::Arrival(here, off(272.0f, 0.0f, 0.0f), run, {}, true, false, false, tuning) == EngineDrive::Snap::kNone);
	CHECK(EngineDrive::Arrival(here, off(272.0f + tuning.snapXY + 20.0f, 0.0f, 0.0f), run, {}, true, false, false, tuning) == EngineDrive::Snap::kFresh);
	CHECK(EngineDrive::Arrival(here, off(-(tuning.snapXY + 1.0f), 0.0f, 0.0f), run, {}, true, false, false, tuning) == EngineDrive::Snap::kFresh);  // ahead of a run
	// The jump is the default's: the glide's own snap distance.
	CHECK(Near(EngineDrive::DEFAULT.jump, 256.0f));
	CHECK(EngineDrive::DEFAULT.jump > EngineDrive::DEFAULT.snapXY);
	CHECK(std::string_view{ EngineDrive::Name(EngineDrive::Snap::kJump) } == "jump");
	CHECK(std::string_view{ EngineDrive::Name(EngineDrive::Snap::kSpace) } == "space");
	CHECK(std::string_view{ EngineDrive::Name(EngineDrive::Snap::kFresh) } == "fresh");
}

TEST("EngineDrive: only a jump or a new space starts the drive again at rest; a fresh body and Plan's snaps keep the path's velocity")
{
	CHECK(EngineDrive::Jumped(EngineDrive::Snap::kJump));
	CHECK(EngineDrive::Jumped(EngineDrive::Snap::kSpace));
	CHECK(!EngineDrive::Jumped(EngineDrive::Snap::kFresh));  // each new stand-in stopped and started again
	CHECK(!EngineDrive::Jumped(EngineDrive::Snap::kNone));
	CHECK(!EngineDrive::Jumped(EngineDrive::Snap::kStall));
	CHECK(!EngineDrive::Jumped(EngineDrive::Snap::kFar));
	CHECK(!EngineDrive::Jumped(EngineDrive::Snap::kFarUp));
}

TEST("EngineDrive: a snap waits SNAP_GAP after the last; a new space never waits, a jump only after a jump")
{
	using EngineDrive::Snap;
	const float none = std::numeric_limits<float>::infinity();
	CHECK(EngineDrive::MaySnap(Snap::kFar, none, Snap::kNone));
	CHECK(EngineDrive::MaySnap(Snap::kFar, EngineDrive::SNAP_GAP, Snap::kFar));
	CHECK(!EngineDrive::MaySnap(Snap::kFar, EngineDrive::SNAP_GAP - 0.01f, Snap::kFar));
	CHECK(!EngineDrive::MaySnap(Snap::kFarUp, 0.0f, Snap::kFresh));
	CHECK(!EngineDrive::MaySnap(Snap::kFresh, 0.5f, Snap::kFar));
	// A far snap waits after a jump or a new space too: a body put on its path is caught up with for a second.
	CHECK(!EngineDrive::MaySnap(Snap::kFar, 0.5f, Snap::kJump));
	CHECK(!EngineDrive::MaySnap(Snap::kFresh, 0.0f, Snap::kSpace));
	// A jump after a snap of another cause: a party teleport within one worldspace just after a far snap.
	CHECK(EngineDrive::MaySnap(Snap::kJump, 0.0f, Snap::kFar));
	CHECK(EngineDrive::MaySnap(Snap::kJump, 0.0f, Snap::kSpace));
	CHECK(EngineDrive::MaySnap(Snap::kJump, none, Snap::kNone));
	// A jump within SNAP_GAP of a jump waits: a placement that did not take is not made again every frame.
	CHECK(!EngineDrive::MaySnap(Snap::kJump, 0.0f, Snap::kJump));
	CHECK(!EngineDrive::MaySnap(Snap::kJump, EngineDrive::SNAP_GAP - 0.01f, Snap::kJump));
	CHECK(EngineDrive::MaySnap(Snap::kJump, EngineDrive::SNAP_GAP, Snap::kJump));
	// A new space whenever it comes.
	CHECK(EngineDrive::MaySnap(Snap::kSpace, 0.0f, Snap::kSpace));
	CHECK(EngineDrive::MaySnap(Snap::kSpace, 0.0f, Snap::kJump));
	CHECK(!EngineDrive::MaySnap(Snap::kNone, none, Snap::kNone));
	// Within the gap, Plan catches a far body up instead: a NaN is given no step.
	EngineDrive::Tuning tuning;
	const auto          far = EngineDrive::Plan({}, { tuning.snapXY + 50.0f, 0.0f, 0.0f }, {}, FRAME, false, tuning, false);
	CHECK(far.snap == Snap::kNone);
	CHECK(far.delta.x > 0.0f);
	CHECK(EngineDrive::Plan({}, { 0.0f, 0.0f, tuning.snapZ + 50.0f }, {}, FRAME, false, tuning, false).snap == Snap::kNone);
	const auto nan = EngineDrive::Plan({}, { std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f }, {}, FRAME, false, tuning, false);
	CHECK(nan.snap == Snap::kNone);  // given no step until it may be placed
	CHECK(Near(nan.delta, Vec{}));
	CHECK(EngineDrive::Plan({}, { std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f }, {}, FRAME, false, tuning, true).snap == Snap::kFar);
}

TEST("EngineDrive: property: an offset within the snap distances never snaps, for any frame time, velocity or way")
{
	EngineDrive::Tuning tuning;
	const float         dts[]{ 0.0f, 0.001f, FRAME, 0.1f, tuning.maxFrame, tuning.maxFrame + 0.001f, 0.5f, 1.0f, 5.0f, 60.0f, 3600.0f, std::numeric_limits<float>::infinity() };
	const float         speeds[]{ 0.0f, 50.0f, 400.0f, 1500.0f };
	int                 cases = 0;
	int                 snaps = 0;
	for (const float dt : dts) {
		for (const float speed : speeds) {
			for (int a = 0; a < 16; ++a) {
				const float angle = 2.0f * PI * static_cast<float>(a) / 16.0f;
				for (const float across : { 0.0f, 0.5f, 10.0f, 64.0f, tuning.snapXY * 0.99f }) {
					for (const float up : { 0.0f, -40.0f, tuning.snapZ * 0.99f }) {
						for (const bool vertical : { false, true }) {
							const Vec found{ 1000.0f, -2000.0f, 50.0f };
							const Vec target{ found.x + across * std::cos(angle), found.y + across * std::sin(angle), found.z + up };
							const Vec velocity{ speed * std::sin(angle), speed * std::cos(angle), 0.0f };
							const auto step = EngineDrive::Plan(found, target, velocity, dt, vertical, tuning);
							++cases;
							snaps += step.snap != EngineDrive::Snap::kNone;
							CHECK(std::isfinite(step.delta.x) && std::isfinite(step.delta.y) && std::isfinite(step.delta.z));
						}
					}
				}
			}
		}
	}
	CHECK(cases > 5000);
	CHECK(snaps == 0);
}

TEST("EngineDrive: property: hitches with the body on its path give no snaps")
{
	// A run at 400 u/s with a hitch of 0.26 to 0.5 s every 30th frame; the body takes every step it is given. After a
	// hitch it is behind by what the clamped step did not cover (at most 100 u, within the snap distance), caught up with
	// before the next.
	EngineDrive::Tuning tuning;
	Vec                 body{};
	const Vec           eased{ 400.0f, 0.0f, 0.0f };
	float               t = 0.0f;
	int                 snaps = 0;
	int                 stalls = 0;
	for (int i = 0; i < 900; ++i) {
		const float dt = i % 30 == 29 ? 0.26f + 0.02f * static_cast<float>((i / 30) % 13) : FRAME;
		t += dt;
		const Vec  target{ 400.0f * t, 0.0f, 0.0f };
		const auto step = EngineDrive::Plan(body, target, eased, dt, false, tuning);
		snaps += step.snap != EngineDrive::Snap::kNone;
		stalls += step.stalled;
		body = step.snap != EngineDrive::Snap::kNone ? target : body + step.delta;
	}
	CHECK(stalls == 30);
	CHECK(snaps == 0);
	// The same with the body on its path at each hitch (standing still, its friend standing): none at all.
	body = {};
	snaps = 0;
	for (int i = 0; i < 600; ++i) {
		const float dt = i % 10 == 9 ? 2.0f : FRAME;
		snaps += EngineDrive::Plan(body, {}, {}, dt, false, tuning).snap != EngineDrive::Snap::kNone;
	}
	CHECK(snaps == 0);
}

TEST("EngineDrive: property: a snap is followed by no other while the body tracks its path")
{
	EngineDrive::Tuning tuning;
	for (const float speed : { 0.0f, 150.0f, 400.0f, 700.0f }) {
		for (const float take : { 1.0f, 0.9f }) {
			// Put far behind (a wall), snapped, then free: it takes its steps (all, or 90% of them, a slope).
			Vec   body{ -500.0f, 0.0f, 0.0f };
			Vec   eased{ speed, 0.0f, 0.0f };
			float t = 0.0f;
			int   snaps = 0;
			int   after = 0;
			for (int i = 0; i < 300; ++i) {
				const float dt = i % 25 == 24 ? 0.3f : FRAME;  // with a hitch now and then
				t += dt;
				const Vec  target{ speed * t, 0.0f, 0.0f };
				const auto step = EngineDrive::Plan(body, target, eased, dt, false, tuning);
				if (step.snap != EngineDrive::Snap::kNone) {
					++snaps;
					after += i > 0;
					body = target;
					continue;
				}
				body = body + step.delta * take;
			}
			CHECK(snaps == 1);  // the first frame's, 500 u off
			CHECK(after == 0);
		}
	}
}

TEST("EngineDrive: a stalled step is counted as moved and stalled, not as a snap")
{
	EngineDrive::Counts counts;
	const auto          step = EngineDrive::Plan({}, {}, { 100.0f, 0.0f, 0.0f }, 1.0f, false);
	counts.Snapped(step);
	counts.Took(step, 1.0f, true);
	CHECK(counts.Snaps() == 0);
	CHECK(counts.moved == 1);
	CHECK(counts.stalled == 1);
	CHECK(counts.Any());
}

TEST("EngineDrive: a body held far behind is put on its path at most once a SNAP_GAP")
{
	// A wall in our game only: the body takes nothing of its steps while its path runs on at 300 u/s for 5 s.
	EngineDrive::Tuning tuning;
	Vec                 body{};
	float               lastSnap = -std::numeric_limits<float>::infinity();
	int                 snaps = 0;
	for (float t = FRAME; t <= 5.0f; t += FRAME) {
		const Vec  target{ 300.0f * t, 0.0f, 0.0f };
		const auto step = EngineDrive::Plan(body, target, { 300.0f, 0.0f, 0.0f }, FRAME, false, tuning, !(t - lastSnap < EngineDrive::SNAP_GAP));
		if (step.snap != EngineDrive::Snap::kNone) {
			++snaps;
			lastSnap = t;
			body = target;
		}
	}
	CHECK(snaps >= 4);
	CHECK(snaps <= 5);  // not every frame past 128 u
}

TEST("EngineDrive: property: a hitch of ours is never a jump; one up to hitchLead is no snap at all")
{
	// A run at each speed, one hitch of 0.26 to 3 s every 40th frame, the body taking every step, its friend never jumping:
	// the TLC finding was a 0.6 s hitch at 400 u/s, 240 u behind, taken for a jump (Arrival judged by the offset alone).
	EngineDrive::Tuning tuning;
	int                 cases = 0;
	for (const float speed : { 0.0f, 150.0f, 400.0f, 700.0f, 1500.0f }) {
		for (const float hitch : { 0.26f, 0.4f, 0.6f, 0.72f, 0.9f, 1.0f, 1.5f, 3.0f }) {
			for (int a = 0; a < 8; ++a) {
				const float angle = 2.0f * PI * static_cast<float>(a) / 8.0f;
				const Vec   velocity{ speed * std::cos(angle), speed * std::sin(angle), 0.0f };
				Drive       drive;
				int         farSnaps = 0;
				for (int i = 0; i < 400; ++i) {
					const float dt = i % 40 == 39 ? hitch : FRAME;
					const Vec   target = velocity * (drive.t + dt);
					farSnaps += drive.Frame(target, velocity, dt, 0) != EngineDrive::Snap::kNone;
				}
				++cases;
				CHECK(drive.jumps == 0);
				// Within what a run of hitchLead accounts for (a walk or run, a hitch to 1 s): nothing to snap for.
				if (speed <= 400.0f && hitch <= tuning.hitchLead) {
					CHECK(farSnaps == 0);
				}
				// Past it: a far snap at most once a hitch, never one per frame.
				CHECK(farSnaps <= 10);
			}
		}
	}
	CHECK(cases == 5 * 8 * 8);
}

TEST("EngineDrive: property: a jump of its friend's is put on its path that frame, after any snap of another cause")
{
	EngineDrive::Tuning tuning;
	for (const float far : { tuning.jump + 1.0f, 3417.0f, 50000.0f }) {
		for (const float after : { 0.0f, FRAME, 0.5f, 2.0f }) {
			// Running at 300 u/s, held at a wall long enough for a far snap, then its friend teleports `after` seconds later.
			Drive drive;
			Vec   path{};
			for (int i = 0; i < 90; ++i) {
				path.x += 300.0f * FRAME;
				drive.Frame(path, { 300.0f, 0.0f, 0.0f }, FRAME, 0, 0.0f);
			}
			CHECK(drive.last == EngineDrive::Snap::kFar);
			const float wait = after - drive.since;
			for (float t = 0.0f; t < wait; t += FRAME) {
				path.x += 300.0f * FRAME;
				drive.Frame(path, { 300.0f, 0.0f, 0.0f }, FRAME, 0);
			}
			path.y += far;
			CHECK(drive.Frame(path, { 300.0f, 0.0f, 0.0f }, FRAME, 1) == EngineDrive::Snap::kJump);
			CHECK(Near(drive.body, path));
		}
	}
	// A friend's jump nearer than the jump distance is Plan's: caught up with, no jump.
	Drive near;
	near.Frame({}, {}, FRAME, 0);
	CHECK(near.Frame({ tuning.jump - 1.0f, 0.0f, 0.0f }, {}, FRAME, 1) != EngineDrive::Snap::kJump);
}

TEST("EngineDrive: property: a jump within SNAP_GAP of a jump waits, whatever its friend does")
{
	// Its friend jumps every frame (an NPC zipping), each jump far; the placement never takes (the body pushed back), or
	// takes. Either way at most one jump a SNAP_GAP, and none at all once it stops jumping.
	EngineDrive::Tuning tuning;
	for (const bool lands : { false, true }) {
		for (const float dt : { FRAME, 0.1f, 0.6f }) {
			Drive         drive;
			std::uint32_t count = 0;
			for (int i = 0; i < 200; ++i) {
				drive.Frame({ 0.0f, (i % 2 ? 1.0f : -1.0f) * (tuning.jump + 500.0f), 0.0f }, {}, dt, ++count, 1.0f, lands);
			}
			CHECK(drive.jumpsInGap == 0);
			CHECK(drive.jumps >= 1);
			CHECK(static_cast<float>(drive.jumps) <= drive.t / EngineDrive::SNAP_GAP + 1.0f);
		}
	}
	// A target that is not a number every frame: put on its path at most once a SNAP_GAP too.
	Drive nan;
	for (int i = 0; i < 300; ++i) {
		nan.Frame({ std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f }, {}, FRAME, 0, 1.0f, false);
	}
	CHECK(nan.jumpsInGap == 0);
	CHECK(nan.jumps <= 6);
	// One jump of its friend's that did not take: caught up with, then a far snap a SNAP_GAP later, not a jump each frame.
	Drive stuck;
	stuck.Frame({}, {}, FRAME, 0);
	stuck.Frame({ 5000.0f, 0.0f, 0.0f }, {}, FRAME, 1, 0.0f, false);
	for (int i = 0; i < 120; ++i) {
		stuck.Frame({ 5000.0f, 0.0f, 0.0f }, {}, FRAME, 1, 0.0f);
	}
	CHECK(stuck.jumps == 1);
	CHECK(stuck.last == EngineDrive::Snap::kFar);
}

TEST("EngineDrive: the frames after a long frame are judged past what its clamped step left behind (Owed)")
{
	EngineDrive::Tuning tuning;
	// 0.72 s at 400 u/s: the stall's step covers 0.25 s, the rest less a step's catch-up is owed.
	const Vec  velocity{ 400.0f, 0.0f, 0.0f };
	const Vec  owed = EngineDrive::Owed({}, velocity, 0.72f, false, tuning);
	CHECK(Near(owed.x, 400.0f * (0.72f - tuning.maxFrame) - tuning.catchUpMax * tuning.maxFrame, 0.01f));
	// Paid off at catchUpMax a second, never below none.
	Vec left = owed;
	int frames = 0;
	while (left.x > 0.0f && frames < 1000) {
		const Vec next = EngineDrive::Owed(left, velocity, FRAME, false, tuning);
		CHECK(next.x < left.x);
		left = next;
		++frames;
	}
	CHECK(frames < 60);
	CHECK(Near(left, Vec{}));
	// A second call in one frame owes what it did; a hitch past hitchLead owes no more than hitchLead's run.
	CHECK(Near(EngineDrive::Owed(owed, velocity, 0.0f, false, tuning), owed));
	CHECK(Near(EngineDrive::Owed({}, velocity, 30.0f, false, tuning), EngineDrive::Owed({}, velocity, tuning.hitchLead, false, tuning), 0.01f));
	// Not up or down, but swimming.
	CHECK(Near(EngineDrive::Owed({}, { 0.0f, 0.0f, 400.0f }, 0.72f, false, tuning).z, 0.0f));
	CHECK(EngineDrive::Owed({}, { 0.0f, 0.0f, 400.0f }, 0.72f, true, tuning).z > 0.0f);
	// A snap owes nothing.
	CHECK(Near(EngineDrive::Plan({}, { 5000.0f, 0.0f, 0.0f }, velocity, 0.72f, false, tuning).owed, Vec{}));
	// A body behind by its owed, or on its path, or behind by the run alone (something moved it there), is near; past all
	// three, far.
	const Vec run{ 100.0f, 0.0f, 0.0f };
	const Vec debt{ 150.0f, 0.0f, 0.0f };
	CHECK(Near(EngineDrive::Beyond({ 250.0f, 0.0f, 0.0f }, run, debt).xy, 0.0f));
	CHECK(Near(EngineDrive::Beyond({ 100.0f, 0.0f, 0.0f }, run, debt).xy, 0.0f));
	CHECK(Near(EngineDrive::Beyond({ 0.0f, 0.0f, 0.0f }, run, debt).xy, 0.0f));
	CHECK(Near(EngineDrive::Beyond({ 400.0f, 0.0f, 0.0f }, run, debt).xy, 150.0f));
	CHECK(Near(EngineDrive::Beyond({ -200.0f, 0.0f, 0.0f }, run, debt).xy, 200.0f));
	CHECK(Near(EngineDrive::Beyond({ 400.0f, 0.0f, 0.0f }, run).xy, 300.0f));  // none owed: as before
}

TEST("EngineDrive: a puppet with no 3D or character controller is not given to the engine's step")
{
	EngineDrive::Facts facts{ .live = true, .gliding = true, .started = true };
	facts.body = false;
	CHECK(EngineDrive::Decide(facts) == EngineDrive::Who::kNoBody);
	facts.again = true;  // no body: nothing the engine's step could have moved this frame either
	CHECK(EngineDrive::Decide(facts) == EngineDrive::Who::kNoBody);
	facts.live = false;
	CHECK(EngineDrive::Decide(facts) == EngineDrive::Who::kOurs);
	facts = { .live = true, .gliding = true, .started = false };
	facts.body = false;
	CHECK(EngineDrive::Decide(facts) == EngineDrive::Who::kOurs);  // not started: our update puts it there first anyway
}

TEST("EngineDrive: a jump's snaps are counted by cause, with the step's")
{
	EngineDrive::Counts counts;
	EngineDrive::Step   step;
	step.error = 3416.9f;
	step.snap = EngineDrive::Snap::kJump;
	counts.Snapped(step);
	step.error = 0.0f;
	step.snap = EngineDrive::Snap::kSpace;
	counts.Snapped(step);
	step.snap = EngineDrive::Snap::kFresh;
	counts.Snapped(step);
	step.snap = EngineDrive::Snap::kStall;
	counts.Snapped(step);
	CHECK(counts.snapJump == 1);
	CHECK(counts.snapSpace == 1);
	CHECK(counts.snapFresh == 1);
	CHECK(counts.snapStall == 1);
	CHECK(counts.snapFar == 0);
	CHECK(counts.Snaps() == 4);
	CHECK(Near(counts.maxSnapError, 3416.9f, 0.01f));
	counts = {};
	counts.Placed(EngineDrive::Who::kNoBody);
	CHECK(counts.placedNoBody == 1);
	CHECK(counts.Any());
}

TEST("EngineDrive: the counts count what they say")
{
	EngineDrive::Counts counts;
	EngineDrive::Step   step;
	step.error = 12.0f;
	step.errorZ = 3.0f;
	step.corrected = true;
	counts.Took(step, FRAME, true);
	CHECK(counts.moved == 1);
	CHECK(counts.corrected == 1);
	CHECK(Near(counts.maxError, 12.0f));
	CHECK(Near(counts.maxErrorZ, 3.0f));
	// A second step in one frame (dt 0) moves nothing: still, not moved.
	step.error = 40.0f;
	counts.Took(step, 0.0f, true);
	CHECK(counts.moved == 1);
	CHECK(counts.still == 1);
	CHECK(Near(counts.maxError, 12.0f));
	// The engine's step made no movement call: not moved either.
	counts.Took(step, FRAME, false);
	CHECK(counts.moved == 1);
	CHECK(counts.notTaken == 1);
	// A snap's error is kept apart from the frames moved.
	EngineDrive::Step far;
	far.snap = EngineDrive::Snap::kFar;
	far.error = 300.0f;
	counts.Snapped(far);
	EngineDrive::Step none;
	counts.Snapped(none);
	CHECK(counts.snapFar == 1);
	CHECK(counts.Snaps() == 1);
	CHECK(Near(counts.maxSnapError, 300.0f));
	CHECK(Near(counts.maxError, 12.0f));
	counts.Placed(EngineDrive::Who::kAir);
	counts.Placed(EngineDrive::Who::kStill);
	counts.Placed(EngineDrive::Who::kAgain);
	counts.Placed(EngineDrive::Who::kEngine);
	CHECK(counts.placedAir == 1);
	CHECK(counts.placedStill == 1);
	CHECK(counts.again == 1);
	counts.Swam(true, true);
	counts.Swam(false, false);
	CHECK(counts.swimStarts == 1);
	CHECK(counts.swimStops == 0);
	CHECK(counts.swimStopsRefused == 1);
	CHECK(counts.Any());
	CHECK(!EngineDrive::Counts{}.Any());
}

TEST("EngineDrive: the friend's move mode is copied with the swim bit the engine's own call left")
{
	CHECK(EngineDrive::MoveModeOf(0x0402, false) == 0x0002);
	CHECK(EngineDrive::MoveModeOf(0x0002, true) == 0x0402);
	CHECK(EngineDrive::MoveModeOf(0x0141, true) == 0x0541);
	CHECK(EngineDrive::Swims(true, 0));
	CHECK(EngineDrive::Swims(false, 0x0400));
	CHECK(!EngineDrive::Swims(false, 0x0001));
	CHECK(EngineDrive::SwimAskFor(true, false) == EngineDrive::SwimAsk::kStart);
	CHECK(EngineDrive::SwimAskFor(false, true) == EngineDrive::SwimAsk::kStop);
	CHECK(EngineDrive::SwimAskFor(true, true) == EngineDrive::SwimAsk::kNothing);
	CHECK(EngineDrive::SwimAskFor(false, false) == EngineDrive::SwimAsk::kNothing);
}

TEST("EngineDrive: switching the mode either way leaves no swim behind")
{
	// On while the friend already swims: the mode off copied their swim bit, but the engine started no swim, so the bit
	// comes in clear and a start is asked (+CA5F90 then finds a change and performs the action).
	const std::uint16_t swimming = 0x0401;
	CHECK((EngineDrive::MoveModeOf(swimming, false) & EngineDrive::SWIM_BIT) == 0);
	CHECK(EngineDrive::SwimAskFor(EngineDrive::Swims(false, swimming), false) == EngineDrive::SwimAsk::kStart);
	// Off with the engine's swim started: a stop is asked as if the friend no longer swam, and the controller leaves the
	// swim state.
	CHECK(EngineDrive::SwimAskFor(false, true) == EngineDrive::SwimAsk::kStop);
	CHECK(EngineDrive::WantStateFor(EngineDrive::SwimAsk::kStop, true, false, EngineDrive::STATE_SWIM, EngineDrive::STATE_SWIM, false) == EngineDrive::STATE_ON_GROUND);
}

TEST("EngineDrive: the controller's wanted state follows the swim as Actor::Update gives it")
{
	using EngineDrive::SwimAsk;
	// Starting: the swim state, but not in power armor.
	CHECK(EngineDrive::WantStateFor(SwimAsk::kStart, true, true, EngineDrive::STATE_ON_GROUND, EngineDrive::STATE_ON_GROUND, false) == EngineDrive::STATE_SWIM);
	CHECK(EngineDrive::WantStateFor(SwimAsk::kStart, true, true, EngineDrive::STATE_IN_AIR, EngineDrive::STATE_IN_AIR, false) == EngineDrive::STATE_SWIM);
	CHECK(EngineDrive::WantStateFor(SwimAsk::kStart, true, true, EngineDrive::STATE_ON_GROUND, EngineDrive::STATE_ON_GROUND, true) == -1);
	// Stopping: on the ground, unless in the air.
	CHECK(EngineDrive::WantStateFor(SwimAsk::kStop, true, false, EngineDrive::STATE_SWIM, EngineDrive::STATE_SWIM, false) == EngineDrive::STATE_ON_GROUND);
	CHECK(EngineDrive::WantStateFor(SwimAsk::kStop, true, false, EngineDrive::STATE_IN_AIR, EngineDrive::STATE_IN_AIR, false) == -1);
	// Swimming on, found on the ground: back to the swim state; swimming in it already, or not swimming: left alone.
	CHECK(EngineDrive::WantStateFor(SwimAsk::kNothing, true, true, EngineDrive::STATE_ON_GROUND, EngineDrive::STATE_ON_GROUND, false) == EngineDrive::STATE_SWIM);
	CHECK(EngineDrive::WantStateFor(SwimAsk::kNothing, true, true, EngineDrive::STATE_SWIM, EngineDrive::STATE_SWIM, false) == -1);
	CHECK(EngineDrive::WantStateFor(SwimAsk::kNothing, true, false, EngineDrive::STATE_ON_GROUND, EngineDrive::STATE_ON_GROUND, false) == -1);
}

TEST("EngineDrive: a non-swimmer left in the swim state is put back on the ground, a stop refused or none asked")
{
	using EngineDrive::SwimAsk;
	// No stop asked (the bit already clear), in the swim state: the ground.
	CHECK(EngineDrive::WantStateFor(SwimAsk::kNothing, true, false, EngineDrive::STATE_SWIM, EngineDrive::STATE_SWIM, false) == EngineDrive::STATE_ON_GROUND);
	CHECK(EngineDrive::WantStateFor(SwimAsk::kNothing, true, false, EngineDrive::STATE_SWIM, EngineDrive::STATE_SWIM, true) == EngineDrive::STATE_ON_GROUND);
	// A stop the engine refused (+CA5F90 cleared the bit all the same): the ground too, every update after.
	CHECK(EngineDrive::WantStateFor(SwimAsk::kStop, false, false, EngineDrive::STATE_SWIM, EngineDrive::STATE_SWIM, false) == EngineDrive::STATE_ON_GROUND);
	CHECK(EngineDrive::WantStateFor(SwimAsk::kNothing, true, false, EngineDrive::STATE_SWIM, EngineDrive::STATE_SWIM, false) == EngineDrive::STATE_ON_GROUND);
	// Refused, and not in the swim state (on the ground, in the air): left alone.
	CHECK(EngineDrive::WantStateFor(SwimAsk::kStop, false, false, EngineDrive::STATE_ON_GROUND, EngineDrive::STATE_ON_GROUND, false) == -1);
	CHECK(EngineDrive::WantStateFor(SwimAsk::kStop, false, false, EngineDrive::STATE_IN_AIR, EngineDrive::STATE_IN_AIR, false) == -1);
	// A swimmer in the swim state is left in it.
	CHECK(EngineDrive::WantStateFor(SwimAsk::kNothing, true, true, EngineDrive::STATE_SWIM, EngineDrive::STATE_SWIM, false) == -1);
}

TEST("EngineDrive: a swim state still wanted is given up, in the air for the air state, the mode's own stop included")
{
	using EngineDrive::SwimAsk;
	constexpr auto SWIM = EngineDrive::STATE_SWIM;
	constexpr auto AIR = EngineDrive::STATE_IN_AIR;
	constexpr auto GROUND = EngineDrive::STATE_ON_GROUND;
	// The stop given as the mode goes off while the controller is in the air with 5 still wanted: the air state, so it
	// lands on the ground and not back into the swim state.
	CHECK(EngineDrive::WantStateFor(SwimAsk::kStop, true, false, AIR, SWIM, false) == AIR);
	CHECK(EngineDrive::WantStateFor(SwimAsk::kStop, false, false, AIR, SWIM, false) == AIR);
	// ... jumping (1) the same; on the ground, the ground.
	CHECK(EngineDrive::WantStateFor(SwimAsk::kNothing, true, false, 1, SWIM, false) == AIR);
	CHECK(EngineDrive::WantStateFor(SwimAsk::kNothing, true, false, GROUND, SWIM, false) == GROUND);
	// Nothing of the swim wanted, in the air: left alone.
	CHECK(EngineDrive::WantStateFor(SwimAsk::kStop, true, false, AIR, AIR, false) == -1);
	// A swimmer still wanting it: left alone.
	CHECK(EngineDrive::WantStateFor(SwimAsk::kNothing, true, true, AIR, SWIM, false) == -1);
}

TEST("EngineDrive: a take-off is in the air before JumpTell calls it, a flicker on the flat and a ledge are not")
{
	using namespace std::chrono_literals;
	const auto           t0 = MotionDrive::Clock::time_point{} + 1h;
	const auto           at = [&](float a_s) { return t0 + std::chrono::duration_cast<MotionDrive::Clock::duration>(std::chrono::duration<float>(a_s)); };
	EngineDrive::TakeOff takeOff;
	// On the flat, the state flickering into the air with no gap to the path: the engine's.
	CHECK(!EngineDrive::Airborne(takeOff, false, true, 0.5f, at(0.0f)));
	CHECK(!EngineDrive::Airborne(takeOff, false, false, 0.0f, at(0.02f)));
	// Off a ledge: the path below the body, the engine's gravity drops it.
	CHECK(!EngineDrive::Airborne(takeOff, false, true, -20.0f, at(0.04f)));
	// A jump: in the air with the path rising over the body, before JumpTell's 32 u.
	CHECK(EngineDrive::Airborne(takeOff, false, true, EngineDrive::TAKE_OFF + 1.0f, at(0.06f)));
	// Placed on the path next frame, the gap is gone: held while the state stays in the air ...
	CHECK(EngineDrive::Airborne(takeOff, false, true, 0.0f, at(0.08f)));
	// ... and JumpTell takes it over within the hold.
	CHECK(EngineDrive::Airborne(takeOff, true, true, 0.0f, at(0.15f)));
	CHECK(EngineDrive::Airborne(takeOff, true, true, 0.0f, at(0.6f)));
	// Landed by the state: let go.
	CHECK(!EngineDrive::Airborne(takeOff, false, false, 0.0f, at(0.62f)));
	CHECK(!EngineDrive::Airborne(takeOff, false, true, 0.0f, at(0.64f)));
	// JumpTell's verdict alone is enough.
	CHECK(EngineDrive::Airborne(takeOff, true, false, 0.0f, at(0.66f)));
}

TEST("EngineDrive: a take-off JumpTell does not confirm is held 200 ms at most, and taken again only after the state lands")
{
	using namespace std::chrono_literals;
	const auto           t0 = MotionDrive::Clock::time_point{} + 1h;
	const auto           at = [&](float a_s) { return t0 + std::chrono::duration_cast<MotionDrive::Clock::duration>(std::chrono::duration<float>(a_s)); };
	EngineDrive::TakeOff takeOff;
	// Running up stairs, the state in the air and the path above the body: held ...
	CHECK(EngineDrive::Airborne(takeOff, false, true, 10.0f, at(0.0f)));
	CHECK(EngineDrive::Airborne(takeOff, false, true, 10.0f, at(0.19f)));
	// ... no longer once 200 ms are up, and not again while the state stays in the air.
	CHECK(!EngineDrive::Airborne(takeOff, false, true, 10.0f, at(0.21f)));
	CHECK(!EngineDrive::Airborne(takeOff, false, true, 10.0f, at(0.5f)));
	// The state on the ground again: a new take-off can be taken.
	CHECK(!EngineDrive::Airborne(takeOff, false, false, 10.0f, at(0.52f)));
	CHECK(EngineDrive::Airborne(takeOff, false, true, 10.0f, at(0.54f)));
}

TEST("EngineDrive: the calls from the loop over the high actors are counted")
{
	EngineDrive::Counts counts;
	CHECK(!counts.Any());
	++counts.fromLoop;
	CHECK(counts.Any());
}
