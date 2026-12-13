// The play-along bots (src/game/PlayAlongPlan.h, and the friend bot's play-along layer in FriendBotPlan.h): the dev
// commands' words, the follow distance and speed, stuck moves, the assist target and the trigger's bursts, the patrol loop
// and its course file, the mark's line, and the bot leaving, travelling and giving up as play-along's follow.

#include "Test.h"

#include "game/FriendBotPlan.h"
#include "game/PlayAlongPlan.h"

using namespace std::chrono_literals;
using PlayAlongPlan::Speed;

namespace
{
	const auto START = PlayAlongPlan::Clock::time_point{} + 1h;

	template <class T>
	T Ok(const std::variant<T, std::string>& a_parsed)
	{
		if (const auto error = std::get_if<std::string>(&a_parsed)) {
			Test::Fail(__FILE__, __LINE__, "did not parse: " + *error);
			throw Test::Abort{};
		}
		return std::get<T>(a_parsed);
	}

	template <class T>
	bool Refused(const std::variant<T, std::string>& a_parsed)
	{
		return std::holds_alternative<std::string>(a_parsed) && std::get<std::string>(a_parsed).starts_with("error: ");
	}

	constexpr FriendBotPlan::Place HALL{ 0x0001F00D, 0 };
	constexpr FriendBotPlan::Place OUTSIDE{ 0, 0x0000003C };

	FriendBotPlan::Facts Together()
	{
		FriendBotPlan::Facts f;
		f.inGame = true;
		f.hostKnown = true;
		f.ourPlace = HALL;
		f.hostPlace = HALL;
		f.hostHere = true;
		f.hostActor = 0xFF001234;
		f.hostAt = { 500.0f, 0.0f, 0.0f };
		f.radius = 300.0f;
		f.speed = 0;
		return f;
	}

	FriendBotPlan::Bot Along(std::uint32_t a_player = 2)
	{
		FriendBotPlan::Bot bot;
		bot.TurnOn(a_player);
		bot.SetAlong(true);
		return bot;
	}
}

TEST("play-along: follow's words")
{
	using Kind = PlayAlongPlan::FollowCommand::Kind;
	CHECK(Ok(PlayAlongPlan::ParseFollow("")).kind == Kind::kStatus);
	CHECK(Ok(PlayAlongPlan::ParseFollow("status")).kind == Kind::kStatus);
	CHECK(Ok(PlayAlongPlan::ParseFollow("off")).kind == Kind::kOff);
	const auto player = Ok(PlayAlongPlan::ParseFollow("player 3"));
	CHECK(player.kind == Kind::kOn);
	CHECK(player.player == 3u);
	CHECK(!player.followProcedure);
	const auto bare = Ok(PlayAlongPlan::ParseFollow("2 follow"));
	CHECK(bare.player == 2u);
	CHECK(bare.followProcedure);
	CHECK(!player.allowTravel);  // walking only unless asked
	CHECK(!bare.allowTravel);
	const auto travel = Ok(PlayAlongPlan::ParseFollow("player 2 travel"));
	CHECK(travel.allowTravel);
	CHECK(!travel.followProcedure);
	const auto both = Ok(PlayAlongPlan::ParseFollow("2 follow travel"));
	CHECK(both.allowTravel);
	CHECK(both.followProcedure);
	CHECK(Refused(PlayAlongPlan::ParseFollow("2 travel travel")));
	CHECK(Refused(PlayAlongPlan::ParseFollow("player")));
	CHECK(Refused(PlayAlongPlan::ParseFollow("player 0")));
	CHECK(Refused(PlayAlongPlan::ParseFollow("bob")));
	CHECK(Refused(PlayAlongPlan::ParseFollow("2 run")));
	CHECK(Refused(PlayAlongPlan::ParseFollow("off now")));
	CHECK(Refused(PlayAlongPlan::ParseFollow("2 travel more")));
}

TEST("play-along: assist's words")
{
	CHECK(!Ok(PlayAlongPlan::ParseAssist("")).has_value());
	CHECK(Ok(PlayAlongPlan::ParseAssist("on")) == std::optional<bool>{ true });
	CHECK(Ok(PlayAlongPlan::ParseAssist("off")) == std::optional<bool>{ false });
	CHECK(Refused(PlayAlongPlan::ParseAssist("maybe")));
	CHECK(Refused(PlayAlongPlan::ParseAssist("on off")));
}

TEST("play-along: patrol's words")
{
	using Kind = PlayAlongPlan::PatrolCommand::Kind;
	CHECK(Ok(PlayAlongPlan::ParsePatrol("")).kind == Kind::kStatus);
	CHECK(Ok(PlayAlongPlan::ParsePatrol("off")).kind == Kind::kOff);
	CHECK(Ok(PlayAlongPlan::ParsePatrol("list")).kind == Kind::kList);
	CHECK(Ok(PlayAlongPlan::ParsePatrol("clear")).kind == Kind::kClear);
	const auto record = Ok(PlayAlongPlan::ParsePatrol("record"));
	CHECK(record.kind == Kind::kRecord);
	CHECK(record.leg == PlayAlongPlan::Leg::kWalk);
	CHECK(Ok(PlayAlongPlan::ParsePatrol("record swim")).leg == PlayAlongPlan::Leg::kSwim);
	CHECK(Ok(PlayAlongPlan::ParsePatrol("record sprint")).leg == PlayAlongPlan::Leg::kSprint);
	const auto save = Ok(PlayAlongPlan::ParsePatrol("save diner_loop-2"));
	CHECK(save.kind == Kind::kSave);
	CHECK(save.name == "diner_loop-2");
	const auto start = Ok(PlayAlongPlan::ParsePatrol("diner"));
	CHECK(start.kind == Kind::kStart);
	CHECK(start.name == "diner");
	CHECK(Refused(PlayAlongPlan::ParsePatrol("record fly")));
	CHECK(Refused(PlayAlongPlan::ParsePatrol("save")));
	CHECK(Refused(PlayAlongPlan::ParsePatrol("save a/b")));
	CHECK(Refused(PlayAlongPlan::ParsePatrol("diner now")));
	CHECK(Refused(PlayAlongPlan::ParsePatrol("off now")));
}

TEST("play-along: the follow distance grows for a frame and for the air")
{
	const PlayAlongPlan::KeepSettings keep;
	CHECK(PlayAlongPlan::GapFor(keep, false, false) == keep.gap);
	CHECK(PlayAlongPlan::GapFor(keep, true, false) == keep.powerArmorGap);
	CHECK(PlayAlongPlan::GapFor(keep, true, true) == keep.airborneGap);
	CHECK(keep.gap >= 200.0f);
	CHECK(keep.gap <= 400.0f);
}

TEST("play-along: the package's speed goes up at once and down only well inside a band")
{
	const PlayAlongPlan::KeepSettings keep;
	CHECK(PlayAlongPlan::ChooseSpeed(keep.gap + 50.0f, Speed::kWalk, keep) == Speed::kWalk);
	CHECK(PlayAlongPlan::ChooseSpeed(keep.jogFrom - 1.0f, Speed::kWalk, keep) == Speed::kWalk);
	CHECK(PlayAlongPlan::ChooseSpeed(keep.jogFrom, Speed::kWalk, keep) == Speed::kJog);
	CHECK(PlayAlongPlan::ChooseSpeed(keep.runFrom + 1.0f, Speed::kWalk, keep) == Speed::kRun);
	// Running, a little nearer than the run band: still running; well inside it: jogging; near: walking.
	CHECK(PlayAlongPlan::ChooseSpeed(keep.runFrom - 50.0f, Speed::kRun, keep) == Speed::kRun);
	CHECK(PlayAlongPlan::ChooseSpeed(keep.runFrom - keep.slowAfter - 1.0f, Speed::kRun, keep) == Speed::kJog);
	CHECK(PlayAlongPlan::ChooseSpeed(100.0f, Speed::kRun, keep) == Speed::kWalk);
	CHECK(PlayAlongPlan::ChooseSpeed(keep.jogFrom - 50.0f, Speed::kJog, keep) == Speed::kJog);
	CHECK(PlayAlongPlan::ChooseSpeed(std::numeric_limits<float>::quiet_NaN(), Speed::kJog, keep) == Speed::kJog);
	// The engine's own numbers (PACKAGE_DATA::maxSpeed).
	static_assert(static_cast<int>(Speed::kWalk) == 0);
	static_assert(static_cast<int>(Speed::kJog) == 1);
	static_assert(static_cast<int>(Speed::kRun) == 2);
}

TEST("play-along: the bots close in from near: the follow distance and the speed bands")
{
	const PlayAlongPlan::KeepSettings keep;
	CHECK(keep.gap == 200.0f);
	CHECK(keep.powerArmorGap == 350.0f);
	CHECK(keep.jogFrom == 300.0f);
	CHECK(keep.runFrom == 450.0f);
	CHECK(keep.slowAfter == 100.0f);
	// The bands begin past the follow distance, the run past the jog, and slowing down never reaches below the gap.
	CHECK(keep.gap < keep.jogFrom);
	CHECK(keep.jogFrom < keep.runFrom);
	CHECK(keep.jogFrom - keep.slowAfter >= keep.gap);
	CHECK(PlayAlongPlan::ChooseSpeed(460.0f, Speed::kWalk, keep) == Speed::kRun);
	CHECK(PlayAlongPlan::ChooseSpeed(320.0f, Speed::kWalk, keep) == Speed::kJog);
	CHECK(PlayAlongPlan::ChooseSpeed(360.0f, Speed::kRun, keep) == Speed::kRun);  // within slowAfter of the run band
	CHECK(PlayAlongPlan::ChooseSpeed(340.0f, Speed::kRun, keep) == Speed::kJog);
	CHECK(PlayAlongPlan::ChooseSpeed(190.0f, Speed::kJog, keep) == Speed::kWalk);
}

TEST("play-along: behind a leader in power armor, distance alone gives the run")
{
	// Radius 350 (the leader in X-01): the bands are distances from the leader, the same whatever the gap, so past runFrom it
	// runs, leader running or not. (A "walk at 821" seen live was a stale re-follow line; the status line read 179 then.)
	const PlayAlongPlan::KeepSettings keep;
	const float gap = PlayAlongPlan::GapFor(keep, true, false);
	CHECK(gap == 350.0f);
	for (const auto now : { Speed::kWalk, Speed::kJog, Speed::kRun }) {
		CHECK(PlayAlongPlan::ChooseSpeed(821.0f, now, keep, false, gap) == Speed::kRun);
		CHECK(PlayAlongPlan::ChooseSpeed(gap + 450.0f, now, keep, false, gap) == Speed::kRun);
		CHECK(PlayAlongPlan::ChooseSpeed(821.0f, now, keep, true, gap) == Speed::kRun);
	}
	CHECK(PlayAlongPlan::ChooseSpeed(460.0f, Speed::kWalk, keep, false, gap) == Speed::kRun);
	CHECK(PlayAlongPlan::ChooseSpeed(400.0f, Speed::kWalk, keep, false, gap) == Speed::kJog);
	// A leader in power armor sends the same gait bits: PlayerControls' per-frame gait (+DDC640) has no power armor case.
	CHECK(PlayAlongPlan::LeaderRuns(false, false, PlayAlongPlan::LEADER_SPRINTING_BIT, 120.0f));
}

TEST("play-along: a running leader is run after from past the follow distance")
{
	const PlayAlongPlan::KeepSettings keep;
	const float gap = PlayAlongPlan::GapFor(keep, false, false);
	// Past the gap, even inside the walk band: run.
	CHECK(PlayAlongPlan::ChooseSpeed(gap + 1.0f, Speed::kWalk, keep, true, gap) == Speed::kRun);
	CHECK(PlayAlongPlan::ChooseSpeed(gap + 1.0f, Speed::kJog, keep, true, gap) == Speed::kRun);
	// At or inside the gap: the bands as ever (the engine stops the player there anyway).
	CHECK(PlayAlongPlan::ChooseSpeed(gap, Speed::kWalk, keep, true, gap) == Speed::kWalk);
	CHECK(PlayAlongPlan::ChooseSpeed(gap - 50.0f, Speed::kRun, keep, true, gap) == Speed::kWalk);
	// The leader stops running: down by the bands, slowAfter inside their edges.
	CHECK(PlayAlongPlan::ChooseSpeed(gap + 50.0f, Speed::kRun, keep, false, gap) == Speed::kJog);
	CHECK(PlayAlongPlan::ChooseSpeed(gap - 10.0f, Speed::kRun, keep, false, gap) == Speed::kWalk);
	CHECK(PlayAlongPlan::ChooseSpeed(keep.runFrom - 50.0f, Speed::kRun, keep, false, gap) == Speed::kRun);
	// Behind a frame the gap is wider.
	const float frameGap = PlayAlongPlan::GapFor(keep, true, false);
	CHECK(PlayAlongPlan::ChooseSpeed(frameGap - 10.0f, Speed::kWalk, keep, true, frameGap) == Speed::kJog);
	CHECK(PlayAlongPlan::ChooseSpeed(frameGap + 10.0f, Speed::kWalk, keep, true, frameGap) == Speed::kRun);
	// Unknown distance: as it was.
	CHECK(PlayAlongPlan::ChooseSpeed(std::numeric_limits<float>::quiet_NaN(), Speed::kWalk, keep, true, gap) == Speed::kWalk);
}

TEST("play-along: whether the leader runs, from their state")
{
	using PlayAlongPlan::LeaderRuns;
	// The kRunning flag, if a sender sets it.
	CHECK(LeaderRuns(true, false, 0, 0.0f));
	// The sprinting bit (live 0x1A6).
	CHECK(LeaderRuns(false, false, 0x1A6, 120.0f));
	// The running bit at a run's pace (live 0xA6 at 350 u/s), but not at a walk's (the run toggle, or a gamepad, at a walk).
	CHECK(LeaderRuns(false, false, 0xA6, 350.0f));
	CHECK(!LeaderRuns(false, false, 0xA6, 100.0f));
	// Walking (0x66) or standing.
	CHECK(!LeaderRuns(false, false, 0x66, 350.0f));
	CHECK(!LeaderRuns(false, false, 0, 0.0f));
	// Sneaking never counts, whatever the rest says.
	CHECK(!LeaderRuns(true, true, 0x1A6, 350.0f));
	CHECK(!LeaderRuns(false, true, 0xA6, 350.0f));
}

TEST("play-along: the leader is airborne only after their in-air flag holds")
{
	PlayAlongPlan::Airborne air;
	CHECK(!air.Step(START, true));
	CHECK(!air.Step(START + 1s, true));  // a jump, a fall
	CHECK(air.Step(START + 3s, true));   // a vertibird
	CHECK(!air.Step(START + 4s, false));
	CHECK(!air.Step(START + 5s, true));  // counted again from the start
}

TEST("play-along: stuck: moves by our own body only, a jump only at an obstacle, then it gives up; progress starts over")
{
	using Move = PlayAlongPlan::Unstick::Move;
	PlayAlongPlan::Unstick stuck;
	const PlayAlongPlan::Point here{ 0.0f, 0.0f, 0.0f };
	int        asks = 0;
	const auto open = [&] { ++asks; return false; };
	const auto blocked = [&] { ++asks; return true; };
	// Standing still while it should move: stuck after STUCK_AFTER; on open ground, a sidestep, never a jump.
	CHECK(stuck.Step(START, here, true, open) == Move::kNone);
	CHECK(stuck.Step(START + 3s, here, true, open) == Move::kNone);
	CHECK(asks == 0);  // the way ahead is looked at only when a move is due
	CHECK(stuck.Step(START + 4s, here, true, open) == Move::kSidestepLeft);
	CHECK(asks == 1);
	CHECK(stuck.Step(START + 8s, { 10.0f, 0.0f, 40.0f }, true, open) == Move::kSidestepRight);  // a rise is no ground gained
	CHECK(stuck.Step(START + 12s, here, true, open) == Move::kSidestepLeft);
	CHECK(stuck.Step(START + 16s, here, true, open) == Move::kSidestepRight);
	CHECK(stuck.Step(START + 20s, here, true, open) == Move::kGiveUp);
	CHECK(stuck.GiveUps() == 1);
	CHECK(stuck.Times() == 4);
	// At an obstacle (blocked low, clear above): jump, left, jump, right.
	CHECK(stuck.Step(START + 24s, here, true, blocked) == Move::kJump);
	CHECK(stuck.Step(START + 28s, here, true, blocked) == Move::kSidestepLeft);
	CHECK(stuck.Step(START + 32s, here, true, blocked) == Move::kJump);
	CHECK(stuck.Step(START + 36s, here, true, blocked) == Move::kSidestepRight);
	CHECK(stuck.Step(START + 40s, here, true, blocked) == Move::kGiveUp);
	// Ground gained over a window: nothing, and the moves start over.
	CHECK(stuck.Step(START + 41s, { 200.0f, 0.0f, 0.0f }, true, open) == Move::kNone);
	CHECK(stuck.Step(START + 44s, { 200.0f, 0.0f, 0.0f }, true, open) == Move::kNone);  // the window's end: 200 gained
	CHECK(stuck.Step(START + 48s, { 200.0f, 0.0f, 0.0f }, true, open) == Move::kSidestepLeft);
}

TEST("play-along: stuck: the moves advance across each move's hold, give up, then travel")
{
	using Move = PlayAlongPlan::Unstick::Move;
	PlayAlongPlan::Unstick stuck;
	const auto open = [] { return false; };
	const PlayAlongPlan::Point here{ 0.0f, 0.0f, 0.0f };
	// As the glue runs it: each move lets the package go for 0.9 s (not driving: shouldMove false), then drives again.
	std::vector<Move>                                   moves;
	auto                                                t = START;
	std::optional<std::remove_cvref_t<decltype(START)>> holdUntil;
	for (; t < START + 60s && moves.size() < 5; t += 100ms) {
		const bool held = holdUntil && t < *holdUntil;
		const auto move = stuck.Step(t, here, !held, open);
		if (move != Move::kNone) {
			moves.push_back(move);
			holdUntil = t + 900ms;
		}
	}
	CHECK((moves == std::vector<Move>{ Move::kSidestepLeft, Move::kSidestepRight, Move::kSidestepLeft, Move::kSidestepRight, Move::kGiveUp }));
	CHECK(stuck.GiveUps() == 1);
	CHECK(t < START + 30s);  // four windows and four holds
	// The give-up is the travel trigger: with travel on, the mod's travel to the leader.
	auto bot = Along(2);
	bot.SetAlong(true, true);
	bot.Step(START, Together());
	CHECK(bot.TravelWhenStuck(t, std::format("stuck {} times in a row", PlayAlongPlan::Unstick::MOVES)).action == FriendBotPlan::Action::kTravelToHost);
	// Not driven for longer than a move's settle (the gap reached, follow off): the count starts over.
	PlayAlongPlan::Unstick again;
	CHECK(again.Step(START, here, true, open) == Move::kNone);
	CHECK(again.Step(START + 4s, here, true, open) == Move::kSidestepLeft);
	CHECK(again.Step(START + 5s, here, false, open) == Move::kNone);
	CHECK(again.Step(START + 4s + PlayAlongPlan::Unstick::MOVE_SETTLE, here, false, open) == Move::kNone);
	CHECK(again.Step(START + 10s, here, true, open) == Move::kNone);
	CHECK(again.Step(START + 14s, here, true, open) == Move::kSidestepLeft);  // the first move again, not the second
}

TEST("play-along: stuck: nothing is judged while a travel lands, nor for a while after; the window starts after that")
{
	using Move = PlayAlongPlan::Unstick::Move;
	PlayAlongPlan::Unstick stuck;
	const auto open = [] { return false; };
	const PlayAlongPlan::Point here{ 0.0f, 0.0f, 0.0f };
	// Two moves in, then a travel: the count starts over.
	CHECK(stuck.Step(START, here, true, open) == Move::kNone);
	CHECK(stuck.Step(START + 4s, here, true, open) == Move::kSidestepLeft);
	CHECK(stuck.Step(START + 8s, here, true, open) == Move::kSidestepRight);
	stuck.Travelling();
	// The live rig: the teleport at :19.5, landed at :22.5, the first stuck at :24.7. Landed now: AFTER_TRAVEL of nothing.
	const auto landed = START + 12s;
	stuck.Landed(landed);
	for (auto t = landed; t < landed + PlayAlongPlan::Unstick::AFTER_TRAVEL; t += 500ms) {
		CHECK(stuck.Step(t, here, true, open) == Move::kNone);
	}
	// Then a full window from there, and the first move of a new count.
	const auto settled = landed + PlayAlongPlan::Unstick::AFTER_TRAVEL;
	CHECK(stuck.Step(settled, here, true, open) == Move::kNone);
	CHECK(stuck.Step(settled + 3s, here, true, open) == Move::kNone);
	CHECK(stuck.Step(settled + 4s, here, true, open) == Move::kSidestepLeft);
}

TEST("play-along: stuck: a bot walking, or one at its stop distance, is never stuck")
{
	using Move = PlayAlongPlan::Unstick::Move;
	PlayAlongPlan::Unstick stuck;
	const auto open = [] { return false; };
	const PlayAlongPlan::Point here{ 0.0f, 0.0f, 0.0f };
	// Walking at a walk's slowest, however it bobs up and down: ground gained each window, no move.
	for (int i = 0; i < 300; ++i) {
		const auto t = START + i * 100ms;
		CHECK(stuck.Step(t, { 9.0f * static_cast<float>(i), 0.0f, (i % 2) ? 30.0f : 0.0f }, true, open) == Move::kNone);
	}
	CHECK(stuck.Times() == 0);
	// Standing still with a frame's spike in the window (a physics pop, a jump's lurch): judged by the window, still stuck.
	PlayAlongPlan::Unstick spiky;
	CHECK(spiky.Step(START, here, true, open) == Move::kNone);
	CHECK(spiky.Step(START + 2s, { 300.0f, 0.0f, 0.0f }, true, open) == Move::kNone);
	CHECK(spiky.Step(START + 2100ms, here, true, open) == Move::kNone);
	CHECK(spiky.Step(START + 4s, here, true, open) == Move::kSidestepLeft);
	// Not meant to move: never stuck.
	CHECK(stuck.Step(START + 40s, here, false, open) == Move::kNone);
	CHECK(stuck.Step(START + 60s, here, false, open) == Move::kNone);
	// Meant to move only past the follow distance and the margin: at the gap (the package's radius stops the player
	// there; live, both bots hopped at 299 and 304 behind a 300 gap) it never is.
	const PlayAlongPlan::KeepSettings keep;
	const float gap = PlayAlongPlan::GapFor(keep, false, false);
	CHECK(!PlayAlongPlan::ShouldMove(true, gap, gap));
	CHECK(!PlayAlongPlan::ShouldMove(true, gap + 4.0f, gap));
	CHECK(!PlayAlongPlan::ShouldMove(true, gap + PlayAlongPlan::STUCK_MARGIN, gap));
	CHECK(PlayAlongPlan::ShouldMove(true, gap + PlayAlongPlan::STUCK_MARGIN + 1.0f, gap));
	CHECK(!PlayAlongPlan::ShouldMove(false, 5000.0f, gap));
	CHECK(!PlayAlongPlan::ShouldMove(true, std::numeric_limits<float>::quiet_NaN(), gap));
}

TEST("play-along: stuck moves that fail end in the mod's travel when the follow allows it")
{
	auto bot = Along(2);
	bot.SetAlong(true, true);
	bot.Step(START, Together());
	const auto travel = bot.TravelWhenStuck(START + 1s, "stuck 4 times in a row");
	CHECK(travel.action == FriendBotPlan::Action::kTravelToHost);
	CHECK(travel.log.find("stuck 4 times in a row: the mod's travel to player 2") != std::string::npos);
	CHECK(bot.Travels() == 1);
	// Again before it lands: a wait, not a second travel.
	CHECK(bot.TravelWhenStuck(START + 2s, "stuck").action == FriendBotPlan::Action::kRelease);
	CHECK(bot.Travels() == 1);
	// Walking only: nothing, the glue pauses as before.
	auto walking = Along(2);
	walking.Step(START, Together());
	CHECK(walking.TravelWhenStuck(START + 1s, "stuck").action == FriendBotPlan::Action::kNone);
	CHECK(walking.Travels() == 0);
}

TEST("play-along: assist shoots what the leader aims at, else what attacks them, else what attacks us")
{
	PlayAlongPlan::AssistCandidate aimed{ .ref = 1, .toUs = 900, .toLeader = 700, .alive = true, .hostile = true, .inCombat = true, .seen = true, .leaderAimOff = 3.0f };
	PlayAlongPlan::AssistCandidate onLeader{ .ref = 2, .toUs = 500, .toLeader = 300, .alive = true, .hostile = true, .inCombat = true, .seen = true, .attacksLeader = true, .leaderAimOff = 40.0f };
	PlayAlongPlan::AssistCandidate onUs{ .ref = 3, .toUs = 200, .toLeader = 600, .alive = true, .hostile = true, .inCombat = true, .seen = true, .attacksUs = true };
	PlayAlongPlan::AssistCandidate idle{ .ref = 4, .toUs = 100, .toLeader = 100, .alive = true, .hostile = true, .seen = true };
	std::vector<PlayAlongPlan::AssistCandidate> all{ idle, onUs, onLeader, aimed };
	CHECK(all[*PlayAlongPlan::PickAssistTarget(all, true)].ref == 1u);
	// The leader's weapon away: their aim says nothing.
	CHECK(all[*PlayAlongPlan::PickAssistTarget(all, false)].ref == 2u);
	// Unseen, or out of range: not that one.
	all[2].seen = false;
	CHECK(all[*PlayAlongPlan::PickAssistTarget(all, false)].ref == 3u);
	all[1].toUs = all[1].toLeader = PlayAlongPlan::ASSIST_RANGE + 1.0f;
	CHECK(!PlayAlongPlan::PickAssistTarget(all, false));
	// An actor nobody fights, aimed at by the leader in passing, is no target: the bot starts no fight.
	std::vector<PlayAlongPlan::AssistCandidate> calm{ idle };
	calm[0].leaderAimOff = 1.0f;
	CHECK(!PlayAlongPlan::PickAssistTarget(calm, true));
}

TEST("play-along: the angle off the leader's aim")
{
	const PlayAlongPlan::Point eye{ 0.0f, 0.0f, 0.0f };
	// Heading 0 is north (+y); pi/2 is east (+x).
	CHECK(PlayAlongPlan::AimOff(eye, 0.0f, 0.0f, { 0.0f, 1000.0f, 0.0f }) < 0.1f);
	CHECK(std::abs(PlayAlongPlan::AimOff(eye, 0.0f, 0.0f, { 1000.0f, 0.0f, 0.0f }) - 90.0f) < 0.1f);
	CHECK(PlayAlongPlan::AimOff(eye, std::numbers::pi_v<float> / 2.0f, 0.0f, { 1000.0f, 0.0f, 0.0f }) < 0.1f);
	// Up is positive pitch.
	CHECK(PlayAlongPlan::AimOff(eye, 0.0f, 45.0f, { 0.0f, 1000.0f, 1000.0f }) < 0.1f);
	CHECK(PlayAlongPlan::AimOff(eye, 0.0f, 0.0f, eye) < 0.0f);  // on top of it: unknown
}

TEST("play-along: the trigger in bursts while the aim is on")
{
	PlayAlongPlan::Burst burst;
	CHECK(!burst.Fire(START, false));
	CHECK(burst.Fire(START, true));
	CHECK(burst.Fire(START + 500ms, true));
	CHECK(!burst.Fire(START + 700ms, true));
	CHECK(burst.Fire(START + 1000ms, true));
	CHECK(!burst.Fire(START + 1100ms, false));
	CHECK(burst.Fire(START + 1200ms, true));  // a new aim starts a burst at once
}

TEST("play-along: the course file round trips, and skips what it can't read")
{
	std::vector<PlayAlongPlan::Course> courses;
	PlayAlongPlan::PutCourse(courses, { "diner", 0, 0x3C, { { PlayAlongPlan::Leg::kWalk, { 1.0f, 2.0f, 3.0f } }, { PlayAlongPlan::Leg::kSwim, { -400.5f, 20.0f, -8.0f } } } });
	PlayAlongPlan::PutCourse(courses, { "cellar", 0x0001F00D, 0, { { PlayAlongPlan::Leg::kJump, { 5.0f, 5.0f, 5.0f } } } });
	const auto text = PlayAlongPlan::WriteCourses(courses);
	const auto read = PlayAlongPlan::ParseCourses(text);
	CHECK(read.skipped == 0);
	REQUIRE(read.courses.size() == 2);
	CHECK(read.courses[0].name == "diner");
	CHECK(read.courses[0].worldspace == 0x3Cu);
	REQUIRE(read.courses[0].points.size() == 2);
	CHECK(read.courses[0].points[1].leg == PlayAlongPlan::Leg::kSwim);
	CHECK(read.courses[0].points[1].at.x == -400.5f);
	CHECK(read.courses[1].cell == 0x0001F00Du);
	// A course saved again under its name takes the old one's place.
	PlayAlongPlan::PutCourse(courses, { "diner", 0, 0x3C, { { PlayAlongPlan::Leg::kRun, { 9.0f, 9.0f, 9.0f } } } });
	CHECK(courses.size() == 2);
	CHECK(courses[0].points.size() == 1);
	// Lines it can't read: counted and skipped, the rest kept (CRLF and comments too).
	const auto messy = PlayAlongPlan::ParseCourses("# hi\r\nwalk 1 2 3\r\ncourse a cell 0 world 3C\r\nfly 1 2 3\r\nrun 1 2\r\nrun 1 2 3 # end\r\ncourse b/ cell 0 world 3C\r\n");
	CHECK(messy.skipped == 4);
	REQUIRE(messy.courses.size() == 1);
	CHECK(messy.courses[0].points.size() == 1);
}

TEST("play-along: a patrol walks its points in a loop, jumps where told, and skips a point it can't reach")
{
	using Do = PlayAlongPlan::PatrolRun::Do;
	PlayAlongPlan::Course course{ "loop", 0, 0x3C, { { PlayAlongPlan::Leg::kWalk, { 1000.0f, 0.0f, 0.0f } }, { PlayAlongPlan::Leg::kJump, { 1000.0f, 1000.0f, 0.0f } } } };
	PlayAlongPlan::PatrolRun run{ course, START };
	CHECK(run.Step(START, { 0.0f, 0.0f, 0.0f }).what == Do::kSteer);
	const auto first = run.Step(START + 5s, { 950.0f, 0.0f, 0.0f });
	CHECK(first.what == Do::kArrived);
	CHECK(first.log.starts_with("patrol loop loop 1 point 1 of 2 (walk) reached in 5.0 s"));
	CHECK(run.Index() == 1u);
	CHECK(run.Step(START + 6s, { 1000.0f, 500.0f, 0.0f }).what == Do::kSteer);
	CHECK(run.Step(START + 7s, { 1000.0f, 850.0f, 0.0f }).what == Do::kJump);  // the jump leg's jump, once
	CHECK(run.Step(START + 7s, { 1000.0f, 860.0f, 0.0f }).what == Do::kSteer);
	CHECK(run.Step(START + 8s, { 1000.0f, 950.0f, 0.0f }).what == Do::kArrived);
	CHECK(run.Index() == 0u);
	CHECK(run.Loops() == 1);
	// Stuck on the first leg (begun at 8 s): the first check, a standing start's grace later, only notes how far it got;
	// the next finds no ground gained and jumps; the one after skips the point.
	const auto t = START + 10s;
	CHECK(run.Step(t, { 0.0f, 0.0f, 0.0f }).what == Do::kSteer);
	CHECK(run.Step(t + 10s, { 5.0f, 0.0f, 0.0f }).what == Do::kSteer);
	const auto jump = run.Step(t + 15s, { 6.0f, 0.0f, 0.0f });
	CHECK(jump.what == Do::kJump);
	CHECK(jump.log.find("stuck") != std::string::npos);
	const auto skip = run.Step(t + 20s, { 7.0f, 0.0f, 0.0f });
	CHECK(skip.what == Do::kSkip);
	CHECK(run.Index() == 1u);
}

TEST("play-along: the mark's line")
{
	PlayAlongPlan::MarkFacts mark;
	mark.number = 3;
	mark.by = 2;
	mark.note = PlayAlongPlan::CleanNote("  the \"diner\" door\n ");
	mark.time = "2026-12-12 20:31:05.123Z";
	mark.at = { 100.0f, 0.0f, 0.0f };
	mark.worldspace = 0x3C;
	mark.friends.push_back({ 1, PlayAlongPlan::Point{ 400.0f, 0.0f, 0.0f }, PlayAlongPlan::Point{ 410.0f, 0.0f, 0.0f }, 0, 0x3C, true });
	mark.friends.push_back({ 3, std::nullopt, std::nullopt, 0x0001F00D, 0, false });
	mark.stages = { { 0x0001F25E, 30 }, { 0x000229E8, 100 } };
	mark.session = "link=joined id=2";
	CHECK(PlayAlongPlan::FormatMark(mark) ==
		  "MARK 3 by player 2 (ours) note=\"the 'diner' door\" time=2026-12-12 20:31:05.123Z at=(100,0,0) cell=00000000 world=0000003C"
		  " | player 1: standIn=(400,0,0) dist=300 reported=(410,0,0) drift=10 pa"
		  " | player 3: standIn=none reported=elsewhere(cell 0001F00D world 00000000)"
		  " | quests: 0001F25E=30 000229E8=100 | session: link=joined id=2");
	mark.ours = false;
	mark.stages.clear();
	mark.friends.clear();
	const auto theirs = PlayAlongPlan::FormatMark(mark);
	CHECK(theirs.starts_with("MARK 3 by player 2 (theirs)"));
	CHECK(theirs.find("quests: none") != std::string::npos);
}

TEST("play-along: a note is one printable line, cut on a character")
{
	CHECK(PlayAlongPlan::CleanNote("a\tb\x01") == "a b");
	CHECK(PlayAlongPlan::CleanNote(std::string(200, 'x')).size() == PlayAlongPlan::MAX_NOTE);
	// "é" is two bytes: cut before it, not through it.
	CHECK(PlayAlongPlan::CleanNote("ab\xC3\xA9", 3) == "ab");
}

TEST("play-along follow: the package carries the distance and speed, and is made again when either changes")
{
	auto bot = Along();
	auto facts = Together();
	CHECK(bot.Step(START, facts).action == FriendBotPlan::Action::kFollowHost);
	CHECK(bot.Step(START + 1s, facts).action == FriendBotPlan::Action::kNone);
	facts.speed = 2;  // fell behind: run
	CHECK(bot.Step(START + 1500ms, facts).action == FriendBotPlan::Action::kFollowHost);
	facts.radius = 450.0f;  // the leader got into a frame
	CHECK(bot.Step(START + 2s, facts).action == FriendBotPlan::Action::kFollowHost);
	CHECK(bot.Step(START + 2500ms, facts).action == FriendBotPlan::Action::kNone);
}

TEST("play-along follow: the leader leaving the session turns it off and lets go")
{
	auto bot = Along(3);
	bot.Step(START, Together());
	auto gone = Together();
	gone.hostKnown = false;
	gone.hostHere = false;
	const auto off = bot.Step(START + 1s, gone);
	CHECK(off.action == FriendBotPlan::Action::kRelease);
	CHECK(off.log == "player 3 is not in the session (left, or the session ended): follow off");
	CHECK(!bot.On());
	// A loading screen is no leaving: the friend bot of old just pauses.
	auto plain = FriendBotPlan::Bot{};
	plain.TurnOn(3);
	plain.Step(START, Together());
	CHECK(plain.Step(START + 1s, gone).log == "paused: no host in the session");
	CHECK(plain.On());
}

TEST("play-along follow: without travel asked for, a leader no walk reaches pauses it with the reason, never a travel")
{
	auto bot = Along(2);
	CHECK(!bot.TravelAllowed());
	bot.Step(START, Together());
	// A fast travel: no load door near where they were leads there. It keeps looking for one, and never travels.
	auto gone = Together();
	gone.hostPlace = OUTSIDE;
	gone.hostHere = false;
	CHECK(bot.Step(START + 1s, gone).action == FriendBotPlan::Action::kPickDoor);
	for (auto t = START + 2s; t < START + 2min; t += 1s) {
		CHECK(bot.Step(t, gone).action != FriendBotPlan::Action::kTravelToHost);
	}
	CHECK(bot.Travels() == 0);
	CHECK(bot.On());
	// Never seen where we are (back from a walkto errand): a load door here that leads where they are; none: paused, saying
	// why, once, and no travel.
	auto never = Along(2);
	const auto look = never.Step(START, gone);
	CHECK(look.action == FriendBotPlan::Action::kPickDoor);
	CHECK(look.log == "paused: looking for a load door here that leads where the host is (walking only: follow N travel allows the mod's travel)");
	CHECK(never.Search().exactOnly);
	const auto paused = never.Step(START + FriendBotPlan::NO_DOOR_GRACE, gone);
	CHECK(paused.action == FriendBotPlan::Action::kRelease);
	CHECK(paused.log ==
		  "paused: the host is elsewhere, was never seen here, and no load door here leads where they are (walking only: follow N travel allows the mod's travel)");
	CHECK(never.Step(START + FriendBotPlan::NO_DOOR_GRACE + 1s, gone).log.empty());
	CHECK(never.Travels() == 0);
	// Out of range in the same place: paused however long, and following again once their stand-in is near.
	auto far = Together();
	far.hostHere = false;
	CHECK(bot.Step(START + 3min, far).log == "paused: the host's stand-in is not here (walking only: follow N travel allows the mod's travel)");
	CHECK(bot.Step(START + 10min, far).action == FriendBotPlan::Action::kNone);
	CHECK(bot.Step(START + 10min + 1s, Together()).action == FriendBotPlan::Action::kFollowHost);
}

TEST("play-along follow: with travel asked for, a fast travel the bot can't walk: the mod's travel, then walking only")
{
	auto bot = Along(2);
	bot.SetAlong(true, true);
	CHECK(bot.TravelAllowed());
	bot.Step(START, Together());
	auto gone = Together();
	gone.hostPlace = OUTSIDE;
	gone.hostHere = false;
	CHECK(bot.Step(START + 1s, gone).action == FriendBotPlan::Action::kPickDoor);
	CHECK(bot.Step(START + 2s, gone).action == FriendBotPlan::Action::kNone);
	const auto travel = bot.Step(START + 1s + FriendBotPlan::NO_DOOR_GRACE, gone);
	CHECK(travel.action == FriendBotPlan::Action::kTravelToHost);
	CHECK(travel.log.find("the mod's travel to player 2") != std::string::npos);
	CHECK(travel.log.find("1 of 3 in 5 min") != std::string::npos);
	CHECK(bot.Travels() == 1);
	// Waiting for it to land: no second travel at once.
	CHECK(bot.Step(START + 5s, gone).action != FriendBotPlan::Action::kTravelToHost);
	auto t = START + 1s + FriendBotPlan::NO_DOOR_GRACE + FriendBotPlan::TRAVEL_RETRY;
	CHECK(bot.Step(t, gone).action == FriendBotPlan::Action::kTravelToHost);
	// A third: 3 of 3. The leader gone elsewhere is no travel that gained nothing (only stuck and door ones are judged so).
	t += FriendBotPlan::TRAVEL_RETRY;
	CHECK(bot.Step(t, gone).log.find("3 of 3 in 5 min") != std::string::npos);
	// The cap reached: no more travels in this window; it pauses walking only, still on.
	for (int i = 0; i < 10; ++i) {
		t += 10s;
		CHECK(bot.Step(t, gone).action != FriendBotPlan::Action::kTravelToHost);
	}
	CHECK(bot.Travels() == FriendBotPlan::TRAVEL_TRIES);
	CHECK(bot.On());
	CHECK(bot.Pause().find("walking only: the 3 travels allowed in 5 min are used") != std::string::npos);
	// A new follow command gives it its travels again.
	bot.SetAlong(true, true);
	CHECK(bot.Travels() == 0);
}

TEST("play-along follow: the travel cap is 3 in any 5 min, however often the leader is reached between")
{
	auto bot = Along(2);
	bot.SetAlong(true, true);
	auto far = Together();
	far.hostHere = false;
	CHECK(bot.Step(START, Together()).action == FriendBotPlan::Action::kFollowHost);
	// Travels 130 s apart, each past TRAVEL_GAIN of the last: none counts as wasted.
	auto t = START;
	for (int i = 1; i <= FriendBotPlan::TRAVEL_TRIES; ++i) {
		// The leader out of range for the grace: the mod's travel; it lands beside them; they run off again.
		bot.Step(t + 1s, far);
		CHECK(bot.Step(t + 1s + FriendBotPlan::OUT_OF_RANGE_GRACE, far).action == FriendBotPlan::Action::kTravelToHost);
		CHECK(bot.Travels() == i);
		CHECK(bot.Step(t + 30s, Together()).action == FriendBotPlan::Action::kFollowHost);
		CHECK(bot.Travels() == i);  // reaching the leader gives no travel back
		if (i < FriendBotPlan::TRAVEL_TRIES) {
			t += 130s;
		}
	}
	// A fourth within 5 min of the first (at 9 s; now 299 s): capped.
	bot.Step(t + 31s, far);
	const auto capped = bot.Step(t + 39s, far);
	CHECK(capped.action != FriendBotPlan::Action::kTravelToHost);
	CHECK(bot.Travels() == FriendBotPlan::TRAVEL_TRIES);
	CHECK(bot.Pause() == "the host's stand-in is not here (walking only: the 3 travels allowed in 5 min are used)");
	CHECK(bot.On());
	// Following again once a walk reaches them.
	CHECK(bot.Step(t + 60s, Together()).action == FriendBotPlan::Action::kFollowHost);
	// Once the first travel is 5 min old, one may be made again, in the same follow.
	bot.Step(START + 330s, far);
	const auto again = bot.Step(START + 330s + FriendBotPlan::OUT_OF_RANGE_GRACE, far);
	CHECK(again.action == FriendBotPlan::Action::kTravelToHost);
	CHECK(bot.Travels() == FriendBotPlan::TRAVEL_TRIES + 1);
}

TEST("play-along follow: with travel, a door it can't reach means the mod's travel at once, and a far door is not walked to")
{
	auto bot = Along(2);
	bot.SetAlong(true, true);
	bot.Step(START, Together());
	auto gone = Together();
	gone.hostPlace = OUTSIDE;
	gone.hostHere = false;
	gone.us = { -2000.0f, 0.0f, 0.0f };
	// Seen here: the door they took, walked to however far.
	gone.door = FriendBotPlan::Door{ 0x00DD0011, { 600.0f, 0.0f, 0.0f }, OUTSIDE };
	CHECK(bot.Step(START + 1s, gone).action == FriendBotPlan::Action::kTravelToDoor);
	gone.door.reset();
	// No nearer for DOOR_NO_PROGRESS: the mod's travel, not the next door.
	const auto quit = bot.Step(START + 1s + FriendBotPlan::DOOR_NO_PROGRESS, gone);
	CHECK(quit.action == FriendBotPlan::Action::kTravelToHost);
	CHECK(quit.log.starts_with("door 00DD0011 could not be reached (30 s without getting nearer): the mod's travel to player 2"));

	// Never seen here (a fresh follow begun elsewhere): a door of ours to them over DOOR_NEAR_ENOUGH away means the travel.
	auto fresh = Along(2);
	fresh.SetAlong(true, true);
	auto elsewhere = gone;
	elsewhere.us = { 0.0f, 0.0f, 0.0f };
	CHECK(fresh.Step(START, elsewhere).action == FriendBotPlan::Action::kPickDoor);
	elsewhere.door = FriendBotPlan::Door{ 0x00DD0012, { 4841.0f, 0.0f, 0.0f }, OUTSIDE };
	const auto far = fresh.Step(START + 1s, elsewhere);
	CHECK(far.action == FriendBotPlan::Action::kTravelToHost);
	CHECK(far.log.find("(00DD0012) is 4841 away") != std::string::npos);
	// A near one is walked to.
	auto nearby = Along(2);
	nearby.SetAlong(true, true);
	elsewhere.door.reset();
	CHECK(nearby.Step(START, elsewhere).action == FriendBotPlan::Action::kPickDoor);
	elsewhere.door = FriendBotPlan::Door{ 0x00DD0013, { 900.0f, 0.0f, 0.0f }, OUTSIDE };
	CHECK(nearby.Step(START + 1s, elsewhere).action == FriendBotPlan::Action::kTravelToDoor);
	// Walking only, the far door is walked to as before.
	auto walking = Along(2);
	elsewhere.door.reset();
	CHECK(walking.Step(START, elsewhere).action == FriendBotPlan::Action::kPickDoor);
	elsewhere.door = FriendBotPlan::Door{ 0x00DD0012, { 4841.0f, 0.0f, 0.0f }, OUTSIDE };
	CHECK(walking.Step(START + 1s, elsewhere).action == FriendBotPlan::Action::kTravelToDoor);
}

TEST("play-along follow: with travel asked for, the leader out of range in the same place: the mod's travel after a grace")
{
	auto bot = Along(2);
	bot.SetAlong(true, true);
	bot.Step(START, Together());
	auto far = Together();
	far.hostHere = false;
	CHECK(bot.Step(START + 1s, far).log == "paused: the host's stand-in is not here");
	CHECK(bot.Step(START + 5s, far).action == FriendBotPlan::Action::kNone);
	CHECK(bot.Step(START + 1s + FriendBotPlan::OUT_OF_RANGE_GRACE, far).action == FriendBotPlan::Action::kTravelToHost);
}

TEST("play-along follow: a door that won't take us through: the mod's travel with travel asked for, a pause without")
{
	for (const bool travel : { true, false }) {
		auto bot = Along(2);
		bot.SetAlong(true, travel);
		bot.Step(START, Together());
		auto gone = Together();
		gone.hostPlace = OUTSIDE;
		gone.hostHere = false;
		bot.Step(START + 1s, gone);
		gone.door = FriendBotPlan::Door{ 0x00DD0001, { 520.0f, 0.0f, 0.0f }, OUTSIDE };
		gone.us = { 510.0f, 0.0f, 0.0f };
		auto t = START + 2s;
		bot.Step(t, gone);
		gone.door.reset();
		FriendBotPlan::Decision last;
		for (int i = 0; i < 6 && !last.log.starts_with("door 00DD0001 did not") && !last.log.starts_with("paused: door 00DD0001 did not"); ++i) {
			t += FriendBotPlan::DOOR_RETRY;
			last = bot.Step(t, gone);
		}
		if (travel) {
			CHECK(last.action == FriendBotPlan::Action::kTravelToHost);
			CHECK(last.log.starts_with("door 00DD0001 did not take us through after 3 tries"));
		} else {
			CHECK(last.action == FriendBotPlan::Action::kRelease);
			CHECK(last.log == "paused: door 00DD0001 did not take us through after 3 tries (walking only: follow N travel allows the mod's travel)");
		}
	}
}

TEST("play-along: the engine's path to the leader: failed searches, a held failure or a partial path's end mean it fails")
{
	using State = PlayAlongPlan::PathState;
	using Watch = PlayAlongPlan::PathWatch;
	// Two failures in a row, the Travel procedure asking again between: it fails.
	{
		Watch watch;
		CHECK(!watch.Step(START, State::kSearching, true));
		CHECK(!watch.Step(START + 200ms, State::kFailed, true));
		CHECK(!watch.Step(START + 400ms, State::kSearching, true));
		const auto why = watch.Step(START + 600ms, State::kFailed, true);
		CHECK(why.has_value());
		CHECK(why->find("failed 2 times in 4 s") != std::string::npos);
		// Said once: the watch starts over.
		CHECK(!watch.Step(START + 700ms, State::kFailed, true));
	}
	// A failure held: it fails once HELD is up.
	{
		Watch watch;
		CHECK(!watch.Step(START, State::kFailed, true));
		CHECK(!watch.Step(START + 1s, State::kFailed, true));
		const auto why = watch.Step(START + Watch::HELD, State::kFailed, true);
		CHECK(why.has_value());
		CHECK(why->find("not asked again for 1500 ms") != std::string::npos);
	}
	// A path followed to its end with the leader still beyond the gap (a partial path): it fails.
	{
		Watch watch;
		CHECK(!watch.Step(START, State::kFollowing, true));
		CHECK(!watch.Step(START + 1s, State::kDone, true));
		CHECK(!watch.Step(START + 2s, State::kDone, true));  // held 1 s: not yet
		const auto why = watch.Step(START + 2s + 600ms, State::kDone, true);
		CHECK(why.has_value());
		CHECK(why->find("path ended") != std::string::npos);
	}
	// "Done" with no path seen in the watch (the reader says true with no arbiter at all): never a failure.
	{
		Watch watch;
		for (auto t = START; t < START + 10s; t += 250ms) {
			CHECK(!watch.Step(t, State::kDone, true));
		}
	}
	// A path followed between failures: nothing fails.
	{
		Watch watch;
		CHECK(!watch.Step(START, State::kFailed, true));
		CHECK(!watch.Step(START + 300ms, State::kFollowing, true));
		CHECK(!watch.Step(START + 600ms, State::kFailed, true));
		CHECK(!watch.Step(START + 900ms, State::kFollowing, true));
		CHECK(!watch.Step(START + 1200ms, State::kFailed, true));
	}
	// Failures far apart: each out of the window by the next.
	{
		Watch watch;
		CHECK(!watch.Step(START, State::kFailed, true));
		CHECK(!watch.Step(START + 1s, State::kSearching, true));
		CHECK(!watch.Step(START + 6s, State::kFailed, true));
		CHECK(!watch.Step(START + 6s + 100ms, State::kSearching, true));
	}
	// Not behind (within the gap) or not driven: nothing is judged, and what was seen is forgotten.
	{
		Watch watch;
		CHECK(!watch.Step(START, State::kFailed, true));
		CHECK(!watch.Step(START + 100ms, State::kSearching, true));
		CHECK(!watch.Step(START + 200ms, State::kFailed, false));
		CHECK(!watch.Step(START + 300ms, State::kFailed, true));
		CHECK(!watch.Step(START + 400ms, State::kSearching, true));
		CHECK(watch.Step(START + 500ms, State::kFailed, true).has_value());
	}
}

TEST("play-along: the point under the leader stands for them only near, and the aim at it ends")
{
	CHECK(PlayAlongPlan::PointStandsFor(0.0f, 0.0f));
	CHECK(PlayAlongPlan::PointStandsFor(200.0f, 100.0f));    // the leader on a crate beside the navmesh
	CHECK(!PlayAlongPlan::PointStandsFor(300.0f, 10.0f));    // past a wall, or another room
	CHECK(!PlayAlongPlan::PointStandsFor(20.0f, 500.0f));    // the floor below
	CHECK(!PlayAlongPlan::PointStandsFor(20.0f, -100.0f));   // above them
	CHECK(PlayAlongPlan::PointAimEnds(1s, 500.0f, 10.0f).empty());
	CHECK(PlayAlongPlan::PointAimEnds(1s, 90.0f, 10.0f).find("reached the point") != std::string::npos);
	CHECK(PlayAlongPlan::PointAimEnds(1s, 500.0f, 400.0f).find("the leader left the point") != std::string::npos);
	CHECK(PlayAlongPlan::PointAimEnds(PlayAlongPlan::POINT_FOR, 500.0f, 10.0f).find("15 s at the point") != std::string::npos);
}

TEST("play-along follow: a new follow forgets where the leader was last seen")
{
	auto bot = Along(2);
	bot.SetAlong(true, true);
	bot.Step(START, Together());
	CHECK(bot.LastSeen().x == 500.0f);
	bot.SetAlong(true, true);
	CHECK(bot.LastSeen().x == 0.0f);
	// A door search now starts from our own spot (never seen here in this follow), not the old sighting.
	auto gone = Together();
	gone.hostPlace = OUTSIDE;
	gone.hostHere = false;
	CHECK(bot.Step(START + 1s, gone).action == FriendBotPlan::Action::kPickDoor);
	CHECK(bot.Search().exactOnly);
}

TEST("play-along follow: a stuck with the leader on another floor travels uncounted; the same floor uses up the cap")
{
	auto bot = Along(2);
	bot.SetAlong(true, true);
	CHECK(bot.Step(START, Together()).action == FriendBotPlan::Action::kFollowHost);
	auto t = START;
	// The live rig: travels 30 to 40 s apart, the leader floors away. Each is made, none counted, past the cap and the
	// "gained nothing" rule both.
	for (int i = 1; i <= FriendBotPlan::TRAVEL_TRIES + 2; ++i) {
		t += 35s;
		const auto travel = bot.TravelWhenStuck(t, "stuck 4 times in a row", -500.0f);
		CHECK(travel.action == FriendBotPlan::Action::kTravelToHost);
		CHECK(travel.log.find("(the leader 500 below)") != std::string::npos);
		CHECK(travel.log.find(std::format("not counted; {} of {} such in this follow", i, FriendBotPlan::FLOOR_TRAVELS)) != std::string::npos);
		CHECK(bot.Step(t + 5s, Together()).action == FriendBotPlan::Action::kFollowHost);
	}
	// On the same floor: counted, 1 of 3.
	const auto same = bot.TravelWhenStuck(t + 40s, "stuck 4 times in a row", 40.0f);
	CHECK(same.action == FriendBotPlan::Action::kTravelToHost);
	CHECK(same.log.find("1 of 3 in 5 min") != std::string::npos);
	// FLOOR_TRAVELS of them at most in a follow, then the capped kind.
	auto floors = Along(2);
	floors.SetAlong(true, true);
	floors.Step(START, Together());
	auto u = START;
	for (int i = 0; i < FriendBotPlan::FLOOR_TRAVELS; ++i) {
		u += 35s;
		CHECK(floors.TravelWhenStuck(u, "stuck", 300.0f).log.find("not counted") != std::string::npos);
		floors.Step(u + 5s, Together());
	}
	u += 35s;
	CHECK(floors.TravelWhenStuck(u, "stuck", 300.0f).log.find("1 of 3 in 5 min") != std::string::npos);
}

TEST("play-along follow: the routine renewal is no fresh follow, and leaves an aim at the point under the leader")
{
	using Action = FriendBotPlan::Action;
	auto bot = Along(2);
	bot.SetAlong(true, true);
	bot.SetMode(FriendBotPlan::Mode::kTravel);
	const auto first = bot.Step(START, Together());
	CHECK(first.action == Action::kFollowHost);
	CHECK(first.fresh);
	// Every TRAVEL_RENEW the Travel package is made again: not fresh.
	const auto renewed = bot.Step(START + FriendBotPlan::TRAVEL_RENEW, Together());
	CHECK(renewed.action == Action::kFollowHost);
	CHECK(!renewed.fresh);
	const auto again = bot.Step(START + 2 * FriendBotPlan::TRAVEL_RENEW, Together());
	CHECK(again.action == Action::kFollowHost);
	CHECK(!again.fresh);
	// A new leader's stand-in: fresh.
	auto other = Together();
	other.hostActor = 0xFF005678;
	const auto newLeader = bot.Step(START + 2 * FriendBotPlan::TRAVEL_RENEW + 100ms, other);
	CHECK(newLeader.action == Action::kFollowHost);
	CHECK(newLeader.fresh);
	// An aim at the point outlasts renewals, not a fresh follow, and never with the player let go of.
	CHECK(PlayAlongPlan::RenewalKeepsAim(true, renewed.fresh, true));
	CHECK(!PlayAlongPlan::RenewalKeepsAim(true, first.fresh, true));
	CHECK(!PlayAlongPlan::RenewalKeepsAim(true, renewed.fresh, false));
	CHECK(!PlayAlongPlan::RenewalKeepsAim(false, renewed.fresh, true));
}

TEST("play-along follow: only stuck and door travels can gain nothing; keeping up, or a refused travel, clears them")
{
	using Action = FriendBotPlan::Action;
	// A leader's quick fast travels: each followed, none counted as gaining nothing, so a stuck after them still travels.
	{
		auto bot = Along(2);
		bot.SetAlong(true, true);
		auto far = Together();
		far.hostHere = false;
		CHECK(bot.Step(START, Together()).action == Action::kFollowHost);
		auto t = START;
		for (int i = 0; i < 2; ++i) {
			bot.Step(t + 1s, far);
			CHECK(bot.Step(t + 1s + FriendBotPlan::OUT_OF_RANGE_GRACE, far).action == Action::kTravelToHost);
			bot.Step(t + 25s, Together());
			t += 30s;
		}
		bot.Step(t, Together());
		CHECK(bot.TravelWhenStuck(t + 1s, "stuck").action == Action::kTravelToHost);
	}
	auto beside = Together();
	beside.us = { 400.0f, 0.0f, 0.0f };  // 100 from the leader, within the radius and KEPT_UP_MARGIN
	// Two stuck travels within TRAVEL_GAIN, then KEPT_UP beside the leader: the third may travel.
	{
		auto bot = Along(2);
		bot.SetAlong(true, true);
		bot.Step(START, beside);
		CHECK(bot.TravelWhenStuck(START + 10s, "stuck").action == Action::kTravelToHost);
		bot.Step(START + 15s, beside);
		CHECK(bot.TravelWhenStuck(START + 40s, "stuck").action == Action::kTravelToHost);
		bot.Step(START + 45s, beside);
		bot.Step(START + 45s + FriendBotPlan::KEPT_UP, beside);
		CHECK(bot.TravelWhenStuck(START + 80s, "stuck").action == Action::kTravelToHost);
	}
	// The same without keeping up (500 away, past the radius and margin): the third is refused, travel off for the follow.
	{
		auto bot = Along(2);
		bot.SetAlong(true, true);
		bot.Step(START, Together());
		CHECK(bot.TravelWhenStuck(START + 10s, "stuck").action == Action::kTravelToHost);
		bot.Step(START + 15s, Together());
		CHECK(bot.TravelWhenStuck(START + 40s, "stuck").action == Action::kTravelToHost);
		bot.Step(START + 45s, Together());
		bot.Step(START + 45s + FriendBotPlan::KEPT_UP, Together());
		const auto refused = bot.TravelWhenStuck(START + 80s, "stuck");
		CHECK(refused.action == Action::kRelease);
		CHECK(refused.log.find("gained nothing") != std::string::npos);
	}
	// A travel Party refused counts for nothing.
	{
		auto bot = Along(2);
		bot.SetAlong(true, true);
		bot.Step(START, Together());
		CHECK(bot.TravelWhenStuck(START + 10s, "stuck").action == Action::kTravelToHost);
		bot.TravelRefused("not here", false);
		CHECK(bot.Travels() == 0);
		// Counted for nothing, and not tried again before TRAVEL_RETRY (the frame-by-frame test below).
		CHECK(bot.TravelWhenStuck(START + 11s, "stuck").action != Action::kTravelToHost);
		CHECK(bot.TravelWhenStuck(START + 31s, "stuck").action == Action::kTravelToHost);
		CHECK(bot.Travels() == 1);
	}
}

TEST("play-along follow: a travel refused (Survival, a place no teleport reaches): walking only for the follow, frame by frame")
{
	using Action = FriendBotPlan::Action;
	auto bot = Along(2);
	bot.SetAlong(true, true);
	auto far = Together();
	far.hostHere = false;
	CHECK(bot.Step(START, Together()).action == Action::kFollowHost);
	bot.Step(START + 1s, far);
	const auto at = START + 1s + FriendBotPlan::OUT_OF_RANGE_GRACE;
	CHECK(bot.Step(at, far).action == Action::kTravelToHost);
	bot.TravelRefused("Survival difficulty", true);
	CHECK(bot.Travels() == 0);
	// Every frame for a minute after: no travel, and at most one line (the pause, once).
	int lines = 0;
	int releases = 0;
	for (auto t = at + 16ms; t < at + 60s; t += 16ms) {
		const auto d = bot.Step(t, far);
		CHECK(d.action != Action::kTravelToHost);
		lines += d.log.empty() ? 0 : 1;
		releases += d.action == Action::kRelease ? 1 : 0;
		CHECK(bot.TravelWhenStuck(t, "stuck", -500.0f).action != Action::kTravelToHost);
	}
	CHECK(lines <= 1);
	CHECK(releases <= 1);
	CHECK(bot.Travels() == 0);
	CHECK(bot.Pause().find("walking only: the mod's travel was refused: Survival difficulty") != std::string::npos);
	// Back with the leader: followed; travel still off for this follow; a new follow command gives it back.
	CHECK(bot.Step(at + 61s, Together()).action == Action::kFollowHost);
	bot.SetAlong(true, true);
	bot.Step(at + 62s, Together());
	bot.Step(at + 63s, far);
	CHECK(bot.Step(at + 63s + FriendBotPlan::OUT_OF_RANGE_GRACE, far).action == Action::kTravelToHost);
}

TEST("play-along follow: a travel refused for a moment (the leader in a memory) is tried again 20 s later, frame by frame")
{
	using Action = FriendBotPlan::Action;
	auto bot = Along(2);
	bot.SetAlong(true, true);
	auto far = Together();
	far.hostHere = false;
	CHECK(bot.Step(START, Together()).action == Action::kFollowHost);
	bot.Step(START + 1s, far);
	const auto at = START + 1s + FriendBotPlan::OUT_OF_RANGE_GRACE;
	CHECK(bot.Step(at, far).action == Action::kTravelToHost);
	bot.TravelRefused("they are in a memory", false);
	CHECK(bot.Travels() == 0);
	// Every frame for the 20 s after: no travel, at most one line and one let-go, and the pause says it will try again.
	int lines = 0;
	int releases = 0;
	for (auto t = at + 16ms; t < at + 19900ms; t += 16ms) {
		const auto d = bot.Step(t, far);
		CHECK(d.action != Action::kTravelToHost);
		lines += d.log.empty() ? 0 : 1;
		releases += d.action == Action::kRelease ? 1 : 0;
		CHECK(bot.Pause().find("trying again") != std::string::npos);
	}
	CHECK(lines <= 1);
	CHECK(releases <= 1);
	CHECK(bot.Travels() == 0);
	// After TRAVEL_RETRY the travel is asked for again, counted once.
	CHECK(bot.Step(at + FriendBotPlan::TRAVEL_RETRY, far).action == Action::kTravelToHost);
	CHECK(bot.Travels() == 1);
	CHECK(bot.Pause().find("refused") == std::string::npos);
}
