#include "Test.h"

#include "game/MotionDrive.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <random>
#include <vector>

// How a puppet is moved from one engine frame to the next (src/game/MotionDrive.h): by a velocity on the frame's time,
// with what it is off its path blended out, instead of being put on its path every frame.
namespace
{
	using namespace std::chrono_literals;
	using MotionDrive::Clock;
	using MotionDrive::Vec;

	const auto      start = Clock::time_point{} + 1h;
	constexpr float RUN = 400.0f;  // units a second

	Clock::time_point At(float a_seconds)
	{
		return start + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<float>(a_seconds));
	}

	float Seconds(Clock::time_point a_at)
	{
		return std::chrono::duration<float>(a_at - start).count();
	}

	// The engine's frames: a_fps, each up to a_jitter longer or shorter, from a_from to a_to seconds.
	std::vector<Clock::time_point> Frames(float a_fps, float a_jitter, float a_from, float a_to, unsigned a_seed)
	{
		std::mt19937                          random{ a_seed };
		std::uniform_real_distribution<float> unit{ -1.0f, 1.0f };
		std::vector<Clock::time_point>        out;
		for (float t = a_from; t < a_to; t += (1.0f + a_jitter * unit(random)) / a_fps) {
			out.push_back(At(t));
		}
		return out;
	}

	struct State  // a state as it came: when it is to be drawn (its stamp plus the delay), and where
	{
		float at;
		Vec   where;
	};

	// A friend running along x at RUN, sampled every a_gap seconds (each gap up to 5% off), each state's stamp up to
	// a_noise off the moment it really was there; drawn a_delay after its stamp. With a_stopAt they stand from then on.
	std::vector<State> Run(float a_gap, float a_noise, float a_delay, unsigned a_seed, float a_stopAt = 1e9f, float a_length = 14.0f)
	{
		std::mt19937                          random{ a_seed + 100 };
		std::uniform_real_distribution<float> unit{ -1.0f, 1.0f };
		std::vector<State>                    out;
		for (float t = 0.0f; t < a_length; t += a_gap * (1.0f + 0.05f * unit(random))) {
			out.push_back({ t + a_noise * unit(random) + a_delay, { RUN * (std::min)(t, a_stopAt), 0.0f, 0.0f } });
		}
		std::ranges::sort(out, {}, &State::at);
		return out;
	}

	// The path a puppet's update has at a_now, as StateBuffer hands it over: the states come so far (those due by a_now
	// plus the delay) from a little before a_now on, then 100 ms more along the last two's line.
	MotionPath::Path PathAt(const std::vector<State>& a_states, float a_now, float a_delay)
	{
		std::vector<State> came;
		for (const auto& state : a_states) {
			if (state.at - a_delay <= a_now && state.at >= a_now - 0.25f) {
				came.push_back(state);
			}
		}
		MotionPath::Path path;
		const std::size_t from = came.size() > MotionPath::POINTS - 1 ? came.size() - (MotionPath::POINTS - 1) : 0;
		for (std::size_t i = from; i < came.size(); ++i) {
			path.Add({ At(came[i].at), came[i].where.x, came[i].where.y, came[i].where.z, 0.0f });
		}
		if (came.size() >= 2) {
			const auto& a = came[came.size() - 2];
			const auto& b = came.back();
			const auto  ahead = b.where + (b.where - a.where) * (0.1f / (b.at - a.at));
			path.Add({ At(b.at + 0.1f), ahead.x, ahead.y, ahead.z, 0.0f });
		}
		return path;
	}

	struct Evenness
	{
		float mean = 0.0f;  // of |step speed - RUN| / RUN
		float p99 = 0.0f;
		float worst = 0.0f;
		int   frames = 0;
		int   backwards = 0;  // steps back along x by more than half a unit
	};

	Evenness Measure(const std::vector<Clock::time_point>& a_frames, const std::vector<Vec>& a_drawn)
	{
		Evenness           out;
		std::vector<float> off;
		for (std::size_t i = 1; i < a_drawn.size(); ++i) {
			const float dt = std::chrono::duration<float>(a_frames[i] - a_frames[i - 1]).count();
			const auto  step = a_drawn[i] - a_drawn[i - 1];
			off.push_back(std::abs(step.Length() / dt - RUN) / RUN);
			out.backwards += step.x < -0.5f;
		}
		if (off.empty()) {
			return out;
		}
		out.frames = static_cast<int>(off.size());
		for (const float f : off) {
			out.mean += f / static_cast<float>(off.size());
		}
		std::ranges::sort(off);
		out.p99 = off[static_cast<std::size_t>(static_cast<float>(off.size()) * 0.99f)];
		out.worst = off.back();
		return out;
	}

	struct Played
	{
		std::vector<Clock::time_point> frames;
		std::vector<Vec>               driven;  // where the drive put it
		std::vector<Vec>               placed;  // where it would have been put on its path (Path::At, as today)
		int                            placements = 0;
	};

	// A friend's states drawn by an engine at a_fps from second 2 to a_to, driven and placed.
	Played Play(const std::vector<State>& a_states, float a_delay, float a_fps, unsigned a_seed, float a_lookAhead = MotionDrive::DEFAULT.lookAhead, float a_to = 12.0f)
	{
		Played              out;
		MotionDrive::State  drive;
		MotionDrive::Tuning tuning;
		tuning.lookAhead = a_lookAhead;
		for (const auto at : Frames(a_fps, 0.1f, 2.0f, a_to, a_seed)) {
			const auto path = PathAt(a_states, Seconds(at), a_delay);
			if (path.Empty()) {
				continue;
			}
			const auto step = MotionDrive::Advance(drive, path, at, tuning);
			out.placements += step.placed;
			out.frames.push_back(at);
			out.driven.push_back(step.position);
			out.placed.push_back(MotionDrive::Of(*path.At(at)));
		}
		return out;
	}

	// Along x at RUN, a point every 0.1 s up to a_until.
	MotionPath::Path Straight(float a_until = 10.5f)
	{
		MotionPath::Path path;
		for (int i = 0; i < 12; ++i) {
			const float t = a_until - 0.1f * static_cast<float>(11 - i);
			path.Add({ At(t), RUN * t, 0.0f, 0.0f, 0.0f });
		}
		return path;
	}

	bool Near(float a_a, float a_b, float a_within = 0.01f)
	{
		return std::abs(a_a - a_b) < a_within;
	}
}

TEST("motion drive: on an even path it steps exactly its pace at any frame rate, however uneven the frames")
{
	for (const float fps : { 16.0f, 30.0f, 60.0f, 144.0f }) {
		std::vector<State> states;
		for (int i = 0; i < 420; ++i) {
			const float t = static_cast<float>(i) / 30.0f;
			states.push_back({ t + 0.1f, { RUN * t, 0.0f, 0.0f } });
		}
		const auto played = Play(states, 0.1f, fps, 1);
		const auto even = Measure(played.frames, played.driven);
		CHECK(even.frames > 100);
		CHECK(played.placements == 1);  // its first frame only
		CHECK(even.backwards == 0);
		CHECK(even.worst < 0.01f);
	}
}

TEST("motion drive: a friend's states with their stamps a few ms off draw an even run, where placing it on the path did not")
{
	for (const float fps : { 30.0f, 60.0f, 144.0f }) {
		for (unsigned seed = 1; seed <= 3; ++seed) {
			const auto states = Run(1.0f / 30.0f, 0.004f, 0.07f, seed);
			const auto played = Play(states, 0.07f, fps, seed);
			const auto driven = Measure(played.frames, played.driven);
			const auto placed = Measure(played.frames, played.placed);
			CHECK(driven.frames > 250);
			CHECK(played.placements == 1);
			CHECK(driven.backwards == 0);
			CHECK(driven.mean < 0.035f);
			CHECK(driven.p99 < 0.1f);
			CHECK(placed.mean > 1.8f * driven.mean);
			CHECK(placed.p99 > 1.8f * driven.p99);
		}
	}
	// At 16 fps a frame is two states long: placing it was about as even, and driving it is no worse.
	for (unsigned seed = 1; seed <= 3; ++seed) {
		const auto states = Run(1.0f / 30.0f, 0.004f, 0.07f, seed);
		const auto played = Play(states, 0.07f, 16.0f, seed);
		const auto driven = Measure(played.frames, played.driven);
		const auto placed = Measure(played.frames, played.placed);
		CHECK(driven.backwards == 0);
		CHECK(driven.mean < 0.05f);
		CHECK(driven.mean < placed.mean + 0.01f);
	}
}

TEST("motion drive: a mirrored NPC's states 50 or 100 ms apart draw evenly with its own window")
{
	for (const float gap : { 0.05f, 0.1f }) {
		for (const float fps : { 16.0f, 60.0f }) {
			const float delay = 2.5f * gap;
			const auto  states = Run(gap, 0.004f, delay, 1);
			const auto  played = Play(states, delay, fps, 1, MotionDrive::LookAheadFor(gap));
			const auto  driven = Measure(played.frames, played.driven);
			const auto  placed = Measure(played.frames, played.placed);
			CHECK(driven.backwards == 0);
			CHECK(driven.mean < 0.025f);
			CHECK(driven.p99 < 0.06f);
			CHECK(placed.mean > 1.5f * driven.mean);
		}
	}
}

TEST("motion drive: a friend who stops is eased to a stand where they stopped, without running past or stepping back")
{
	for (const float fps : { 16.0f, 60.0f, 144.0f }) {
		const auto states = Run(1.0f / 30.0f, 0.004f, 0.07f, 2, 6.0f);
		const auto played = Play(states, 0.07f, fps, 2, MotionDrive::DEFAULT.lookAhead, 9.0f);
		float      furthest = 0.0f;
		int        backwards = 0;
		for (std::size_t i = 0; i < played.driven.size(); ++i) {
			furthest = (std::max)(furthest, played.driven[i].x);
			backwards += i > 0 && played.driven[i].x < played.driven[i - 1].x - 0.5f;
		}
		CHECK(backwards == 0);
		CHECK(furthest < RUN * 6.0f + 8.0f);
		CHECK(Near(played.driven.back().x, RUN * 6.0f, 1.0f));  // and stands there
	}
}

TEST("motion drive: a turn is taken with the path, a little inside its corner, at no more than its pace")
{
	std::vector<State> states;
	for (int i = 0; i < 150; ++i) {
		const float t = static_cast<float>(i) / 30.0f;
		states.push_back({ t, { RUN * (std::min)(t, 2.0f), RUN * (std::max)(0.0f, t - 2.0f), 0.0f } });
	}
	for (const float fps : { 16.0f, 60.0f, 144.0f }) {
		MotionDrive::State drive;
		float              worst = 0.0f;
		float              fastest = 0.0f;
		float              slowest = RUN;
		for (const auto at : Frames(fps, 0.1f, 0.5f, 4.5f, 1)) {
			MotionPath::Path all;
			for (const auto& state : states) {
				if (state.at >= Seconds(at) - 0.2f && all.count < MotionPath::POINTS) {
					all.Add({ At(state.at), state.where.x, state.where.y, 0.0f, 0.0f });
				}
			}
			const auto step = MotionDrive::Advance(drive, all, at);
			worst = (std::max)(worst, (step.position - MotionDrive::Of(*all.At(at))).Length());
			if (step.stepped) {
				const float speed = step.velocity.LengthXY();
				fastest = (std::max)(fastest, speed);
				slowest = (std::min)(slowest, speed);
			}
		}
		CHECK(worst < 30.0f);
		CHECK(fastest < 1.1f * RUN);
		CHECK(slowest > 0.6f * RUN);
	}
}

TEST("motion drive: a puppet found off its path is blended onto it, gently near and faster further off, and put there when far")
{
	struct Case
	{
		float off;
		bool  placed;
		float most;    // u/s the blend may add to its pace
		float within;  // s until it is on its path
	};
	for (const auto& c : { Case{ 50.0f, false, MotionDrive::DEFAULT.correctMax, 1.3f }, Case{ 150.0f, false, MotionDrive::DEFAULT.hurryMax, 1.7f }, Case{ 300.0f, true, 0.0f, 0.1f } }) {
		for (const float fps : { 16.0f, 60.0f, 144.0f }) {
			MotionPath::Path path;
			for (int i = 0; i < 12; ++i) {
				path.Add({ At(static_cast<float>(i)), RUN * static_cast<float>(i), 0.0f, 0.0f, 0.0f });
			}
			MotionDrive::State drive;
			const auto         frames = Frames(fps, 0.1f, 1.0f, 4.0f, 2);
			const auto         first = MotionDrive::Advance(drive, path, frames[0], MotionDrive::DEFAULT, Vec{ RUN * Seconds(frames[0]), c.off, 0.0f });
			CHECK(first.placed == c.placed);
			CHECK(!first.stepped);
			CHECK(Near(first.error, c.off, 0.5f));
			float onAfter = -1.0f;
			float extra = 0.0f;
			int   backwards = 0;
			for (std::size_t i = 1; i < frames.size(); ++i) {
				const auto step = MotionDrive::Advance(drive, path, frames[i]);
				CHECK(!step.placed);
				const float dt = std::chrono::duration<float>(frames[i] - frames[i - 1]).count();
				extra = (std::max)(extra, (step.displacement - Vec{ RUN * dt, 0.0f, 0.0f }).Length() / dt);
				backwards += step.displacement.x < 0.0f;
				if (onAfter < 0.0f && (step.position - MotionDrive::Of(*path.At(frames[i]))).Length() < 1.0f) {
					onAfter = Seconds(frames[i]) - Seconds(frames[0]);
				}
			}
			CHECK(backwards == 0);
			CHECK(extra < c.most + 1.0f);
			CHECK(onAfter >= 0.0f);
			CHECK(onAfter < c.within);
		}
	}
}

TEST("motion drive: a stand-in found behind its friend hurries to catch up and never runs back")
{
	MotionPath::Path path;
	for (int i = 0; i < 12; ++i) {
		path.Add({ At(static_cast<float>(i)), RUN * static_cast<float>(i), 0.0f, 0.0f, 0.0f });
	}
	MotionDrive::State drive;
	const auto         frames = Frames(60.0f, 0.1f, 1.0f, 4.0f, 3);
	MotionDrive::Advance(drive, path, frames[0], MotionDrive::DEFAULT, Vec{ RUN * Seconds(frames[0]) - 120.0f, 0.0f, 0.0f });
	float slowest = 1e9f;
	float fastest = 0.0f;
	for (std::size_t i = 1; i < frames.size(); ++i) {
		const auto step = MotionDrive::Advance(drive, path, frames[i]);
		slowest = (std::min)(slowest, step.velocity.x);
		fastest = (std::max)(fastest, step.velocity.x);
	}
	CHECK(slowest > RUN - 1.0f);
	CHECK(fastest < RUN + MotionDrive::DEFAULT.hurryMax + 1.0f);
	CHECK(Near(drive.position.x, MotionDrive::Of(*path.At(frames.back())).x, 1.0f));
}

TEST("motion drive: its first frame, a stall, an empty path and a second update in one frame")
{
	const auto         path = Straight();
	MotionDrive::State drive;
	// The first frame with nowhere it was found: put on its path, at its pace.
	auto step = MotionDrive::Advance(drive, path, At(9.9f));
	CHECK(step.placed);
	CHECK(drive.started);
	CHECK(Near(step.position.x, RUN * 9.9f, 0.1f));
	CHECK(Near(drive.velocity.x, RUN, 1.0f));
	// A second update in the same engine frame does not move it.
	step = MotionDrive::Advance(drive, path, At(9.9f));
	CHECK(!step.placed);
	CHECK(!step.stepped);
	CHECK(Near(step.position.x, RUN * 9.9f, 0.1f));
	// A frame after a stall of 0.3 s: put there, not blended across.
	step = MotionDrive::Advance(drive, path, At(9.9f) + 300ms);
	CHECK(step.placed);
	CHECK(Near(step.position.x, RUN * 10.2f, 0.1f));
	// An empty path: it stays where it was found, and starts again from there.
	step = MotionDrive::Advance(drive, MotionPath::Path{}, At(10.3f), MotionDrive::DEFAULT, Vec{ 1.0f, 2.0f, 3.0f });
	CHECK(step.placed);
	CHECK(!drive.started);
	CHECK(Near(step.position.x, 1.0f));
	CHECK(Near(step.position.z, 3.0f));
}

TEST("motion drive: started again where it was found (after a hold, or the AI's own update), it moves on from there")
{
	const auto         path = Straight();
	MotionDrive::State drive;
	const Vec          found{ RUN * 9.9f, 30.0f, 0.0f };
	auto               step = MotionDrive::Advance(drive, path, At(9.9f), MotionDrive::DEFAULT, found);
	CHECK(!step.placed);
	CHECK(!step.stepped);
	CHECK(Near(step.position.y, 30.0f));
	CHECK(Near(step.velocity.Length(), 0.0f));
	// Its next frame moves it on at the path's pace, a little toward its path.
	step = MotionDrive::Advance(drive, path, At(9.9f) + 16ms);
	CHECK(step.stepped);
	CHECK(step.displacement.x > 0.9f * RUN * 0.016f);
	CHECK(step.displacement.y < 0.0f);
	CHECK(step.position.y > 27.0f);
}

TEST("motion drive: Direction is the way it goes against its heading, a fraction of a turn")
{
	const float quarter = std::numbers::pi_v<float> / 2.0f;
	CHECK(Near(MotionDrive::DirectionOf({ 0.0f, 1.0f, 0.0f }, 0.0f), 0.0f));
	CHECK(Near(MotionDrive::DirectionOf({ 1.0f, 0.0f, 0.0f }, 0.0f), 0.25f));
	CHECK(Near(MotionDrive::DirectionOf({ 0.0f, -1.0f, 0.0f }, 0.0f), 0.5f));
	CHECK(Near(MotionDrive::DirectionOf({ -1.0f, 0.0f, 0.0f }, 0.0f), 0.75f));
	// Facing along +x (a quarter turn): going along +x is ahead, along -y to its right.
	CHECK(Near(MotionDrive::DirectionOf({ 1.0f, 0.0f, 0.0f }, quarter), 0.0f));
	CHECK(Near(MotionDrive::DirectionOf({ 0.0f, -1.0f, 0.0f }, quarter), 0.25f));
	CHECK(Near(MotionDrive::DirectionOf({ -1.0f, 0.0f, 0.0f }, quarter), 0.5f));
	CHECK(Near(MotionDrive::DirectionOf({ 0.0f, -1.0f, 0.0f }, -3.0f * quarter), 0.25f));  // -270 degrees is +90
	for (const float turn : { -1.25f, -0.5f, 0.0f, 0.999f, 1.0f, 2.75f }) {
		const float wrapped = MotionDrive::WrapTurn(turn);
		CHECK(wrapped >= 0.0f);
		CHECK(wrapped < 1.0f);
	}
	CHECK(Near(MotionDrive::WrapTurn(-0.25f), 0.75f));
	CHECK(Near(MotionDrive::WrapTurn(2.75f), 0.75f));
}

TEST("motion drive: the legs follow the way it goes, turned the short way round and no faster than their slew")
{
	MotionDrive::Legs legs;
	// The first frame plays where it goes at once.
	CHECK(Near(legs.Next({ 0.0f, RUN, 0.0f }, 0.0f, 0.5f, 0.016f), 0.0f));
	// Going right: turned toward 0.25 at SLEW turns a second.
	CHECK(Near(legs.Next({ RUN, 0.0f, 0.0f }, 0.0f, 0.0f, 0.016f), MotionDrive::Legs::SLEW * 0.016f, 0.001f));
	for (int i = 0; i < 30; ++i) {
		legs.Next({ RUN, 0.0f, 0.0f }, 0.0f, 0.0f, 0.016f);
	}
	CHECK(Near(*legs.direction, 0.25f, 0.001f));
	// From 0.9 to 0.1 it goes up through 0, not down through 0.5.
	MotionDrive::Legs round;
	round.direction = 0.9f;
	const float fraction = 0.1f;  // going 0.1 of a turn to the right of +y
	const Vec   way{ std::sin(fraction * 2.0f * std::numbers::pi_v<float>) * RUN, std::cos(fraction * 2.0f * std::numbers::pi_v<float>) * RUN, 0.0f };
	CHECK(Near(round.Next(way, 0.0f, 0.0f, 0.01f), 0.93f, 0.001f));
	for (int i = 0; i < 10; ++i) {
		round.Next(way, 0.0f, 0.0f, 0.01f);
	}
	CHECK(Near(*round.direction, 0.1f, 0.001f));
	// Slower than FROM_SPEED a step's way is noise: the sender's Direction is played.
	MotionDrive::Legs slow;
	slow.direction = 0.25f;
	CHECK(Near(slow.Next({ 10.0f, 0.0f, 0.0f }, 0.0f, 0.75f, 0.01f), 0.22f, 0.001f));  // toward 0.75 the short way: down
	for (int i = 0; i < 20; ++i) {
		slow.Next({ 0.0f, 5.0f, 0.0f }, 0.0f, 0.75f, 0.01f);
	}
	CHECK(Near(*slow.direction, 0.75f, 0.001f));
}

TEST("motion drive: a mirrored NPC's window is two of its gaps, within bounds")
{
	CHECK(Near(MotionDrive::LookAheadFor(0.01f), MotionDrive::MIN_LOOK_AHEAD));
	CHECK(Near(MotionDrive::LookAheadFor(0.05f), 0.1f));
	CHECK(Near(MotionDrive::LookAheadFor(0.08f), 0.16f));
	CHECK(Near(MotionDrive::LookAheadFor(0.5f), MotionDrive::MAX_LOOK_AHEAD));
}

TEST("motion drive: the path's velocity is its average over the window ahead, easing to nothing where the path ends")
{
	const auto path = Straight();  // ends at 10.5 s
	CHECK(Near(MotionDrive::PathVelocity(path, At(10.2f), 0.1f).x, RUN, 1.0f));
	CHECK(Near(MotionDrive::PathVelocity(path, At(10.45f), 0.1f).x, RUN / 2.0f, 2.0f));
	CHECK(Near(MotionDrive::PathVelocity(path, At(10.6f), 0.1f).x, 0.0f));
	CHECK(Near(MotionDrive::PathVelocity(MotionPath::Path{}, At(10.0f), 0.1f).x, 0.0f));
}

TEST("motion drive: the probe's mode says how each update moved it")
{
	MotionDrive::Step step;
	CHECK(MotionDrive::MovedBy(false, step) == MotionDrive::Moved::kPlaced);
	CHECK(MotionDrive::MovedBy(true, step) == MotionDrive::Moved::kGlided);
	step.placed = true;
	CHECK(MotionDrive::MovedBy(true, step) == MotionDrive::Moved::kGlidePlaced);
	CHECK(MotionDrive::MovedBy(false, step) == MotionDrive::Moved::kPlaced);  // placing never glides, whatever the step says
	CHECK(static_cast<int>(MotionDrive::Moved::kPlaced) == 0);                // the trace's mode column (tools/rig/jitter.awk)
	CHECK(static_cast<int>(MotionDrive::Moved::kGlided) == 1);
	CHECK(static_cast<int>(MotionDrive::Moved::kGlidePlaced) == 2);
}

// The sideways run (M5 in tools/rig/jitter.awk) is the played Direction against the way the body went. Gliding, the legs
// are given the drawn Direction, so the probe records that, not the sender's: a friend strafing whose game sent "ahead"
// is played going right, and only the sender's Direction would count as off.
TEST("motion drive: a strafe glided plays the way it is drawn going, not the sender's Direction")
{
	const auto         path = Straight();  // along +x, its heading 0 (facing +y): a strafe to the right
	MotionDrive::State drive;
	MotionDrive::Legs  legs;
	const float        sent = 0.0f;  // the sender's graph said ahead
	auto               last = MotionDrive::Advance(drive, path, At(9.5f)).position;
	int                played = 0;
	int                offPlayed = 0;
	int                offSent = 0;
	const auto         frames = Frames(60.0f, 0.3f, 9.5f + 0.016f, 10.2f, 7);
	auto               previous = At(9.5f);
	for (const auto at : frames) {
		const auto  step = MotionDrive::Advance(drive, path, at);
		const float dt = std::chrono::duration<float>(at - previous).count();
		previous = at;
		const float direction = legs.Next(step.velocity, step.heading, sent, step.stepped ? dt : 0.0f);
		const float real = MotionDrive::DirectionOf(step.position - last, step.heading);
		last = step.position;
		if (Seconds(at) < 9.7f) {
			continue;  // the legs' slew from the first frame's
		}
		++played;
		const auto off = [](float a_a, float a_b) { const float d = MotionDrive::WrapTurn(a_a - a_b); return (std::min)(d, 1.0f - d) > 0.125f; };
		offPlayed += off(direction, real);
		offSent += off(sent, real);
	}
	CHECK(played > 20);
	CHECK(offPlayed == 0);
	CHECK(offSent == played);
}

TEST("motion drive: on frames of uneven length it is even on the time its update runs, not on the frame timer's")
{
	// The rig's VM (2026-11-29): the engine's frames alternate about 8 and 69 ms, and its frame timer gives each frame the
	// length of the one before it. Driven on the update's own time each step is as long as the time since the last; driven on
	// the timer's, a 69 ms step comes 8 ms after the last and an 8 ms one 69 ms after it: a stall and a leap in every pair,
	// on the time the frames are drawn at.
	std::vector<State> states;
	for (int i = 0; i < 420; ++i) {
		const float t = static_cast<float>(i) / 30.0f;
		states.push_back({ t + 0.1f, { RUN * t, 0.0f, 0.0f } });
	}
	std::vector<Clock::time_point> updates;  // when each frame's update runs
	for (float t = 2.0f, i = 0.0f; t < 12.0f; i += 1.0f) {
		t += std::fmod(i, 2.0f) == 0.0f ? 0.008f : 0.069f;
		updates.push_back(At(t));
	}
	MotionDrive::State wall;
	MotionDrive::State timer;
	std::vector<Vec>   onWall;
	std::vector<Vec>   onTimer;
	auto               timerAt = updates[0];
	for (std::size_t i = 0; i < updates.size(); ++i) {
		if (i >= 2) {
			timerAt += updates[i - 1] - updates[i - 2];  // the timer's frame: the length of the one before
		}
		const auto path = PathAt(states, Seconds(updates[i]), 0.1f);
		onWall.push_back(MotionDrive::Advance(wall, path, updates[i]).position);
		onTimer.push_back(MotionDrive::Advance(timer, path, timerAt).position);
	}
	const auto even = Measure(updates, onWall);
	const auto lagged = Measure(updates, onTimer);
	CHECK(even.frames > 200);
	CHECK(even.mean < 0.02f);
	CHECK(even.backwards == 0);
	CHECK(lagged.mean > 0.5f);
}

TEST("motion drive: a jump's height is the friend's when taken from the path, and rounded when glided")
{
	// A friend running along x jumps at 3 s: up 47 u in 0.3 s and down again in 0.3 s (the rig's jump, 2026-11-29), sent at
	// 30 Hz with stamps up to 2 ms off, drawn 100 ms late, on 60 fps frames up to 30% uneven.
	const auto height = [](float a_t) {
		const float s = a_t - 3.0f;
		return s <= 0.0f || s >= 0.6f ? 0.0f : 313.0f * s - 522.0f * s * s;
	};
	std::mt19937                          random{ 11 };
	std::uniform_real_distribution<float> unit{ -1.0f, 1.0f };
	std::vector<State>                    states;
	for (float t = 0.0f; t < 6.0f; t += 1.0f / 30.0f) {
		states.push_back({ t + 0.002f * unit(random) + 0.1f, { RUN * t, 0.0f, height(t) } });
	}
	std::ranges::sort(states, {}, &State::at);
	MotionDrive::Tuning fromPath;
	fromPath.heightFromPath = true;
	MotionDrive::State path;
	MotionDrive::State glided;
	float              worstPath = 0.0f;
	float              worstGlided = 0.0f;
	float              peakPath = 0.0f;
	int                downWhileRising = 0;
	float              last = 0.0f;
	for (const auto at : Frames(60.0f, 0.3f, 2.0f, 4.5f, 5)) {
		const auto  pathNow = PathAt(states, Seconds(at), 0.1f);
		const float truth = height(Seconds(at) - 0.1f);
		const auto  a = MotionDrive::Advance(path, pathNow, at, fromPath);
		const auto  b = MotionDrive::Advance(glided, pathNow, at);
		if (Seconds(at) < 2.5f) {
			last = a.position.z;
			continue;  // started
		}
		worstPath = (std::max)(worstPath, std::abs(a.position.z - truth));
		worstGlided = (std::max)(worstGlided, std::abs(b.position.z - truth));
		peakPath = (std::max)(peakPath, a.position.z);
		const float rising = height(Seconds(at) - 0.1f) - height(Seconds(at) - 0.1f - 0.016f);
		downWhileRising += rising > 0.5f && a.position.z < last - 0.1f;
		last = a.position.z;
	}
	CHECK(worstPath < 4.0f);            // the friend's arc, within the corner a 30 Hz path cuts at the landing
	CHECK(peakPath > 47.0f - 1.5f);     // and its peak
	CHECK(downWhileRising == 0);
	CHECK(worstGlided > worstPath);     // glided, the average rounds the take-off and the landing
}

TEST("motion drive: the path's vertical speed is read around the moment, the way it goes there and not the way it will")
{
	// A friend's states every 100 ms: level, up at 300 u/s from 1 s, level at the top from 1.2 s, down at 300 u/s from 1.4 s.
	const auto height = [](float a_t) {
		return a_t < 1.0f ? 0.0f : a_t < 1.2f ? 300.0f * (a_t - 1.0f) : a_t < 1.4f ? 60.0f : (std::max)(60.0f - 300.0f * (a_t - 1.4f), 0.0f);
	};
	MotionPath::Path path;
	for (int i = 0; i < 10; ++i) {
		const float t = 0.8f + 0.1f * static_cast<float>(i);
		CHECK(path.Add({ At(t), 0.0f, 0.0f, height(t), 0.0f }));
	}
	const auto speed = [&](float a_t) { return MotionDrive::VerticalSpeed(path, At(a_t), 0.05f); };
	CHECK(Near(speed(0.85f), 0.0f, 0.01f));     // level
	CHECK(Near(speed(1.1f), 300.0f, 5.0f));     // going up
	CHECK(Near(speed(1.3f), 0.0f, 0.01f));      // at the top: level, not the way down ahead (PathVelocity's look-ahead)
	CHECK(Near(speed(1.55f), -300.0f, 5.0f));   // coming down
	CHECK(Near(speed(1.0f), 150.0f, 5.0f));     // the take-off's corner: half its way, around it
	CHECK(MotionDrive::VerticalSpeed(path, At(1.1f), 0.0f) == 0.0f);                // no window
	CHECK(MotionDrive::VerticalSpeed(MotionPath::Path{}, At(1.1f), 0.05f) == 0.0f);  // nothing to read
	// Before the path starts and after it ends it stands at its ends: level.
	CHECK(MotionDrive::VerticalSpeed(path, At(0.2f), 0.05f) == 0.0f);
	CHECK(MotionDrive::VerticalSpeed(path, At(3.0f), 0.05f) == 0.0f);
}
