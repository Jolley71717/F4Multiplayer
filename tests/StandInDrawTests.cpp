// A friend who stands near us and is not shown (game/StandInDraw.h): every way a stand-in can fail to be seen is named; unseen for
// DRAW_WAIT (LOAD_WAIT while its 3D or cell is on the way) it is asked to build its 3D again, then placed again, then placed again
// plain, then left alone and said once, and one more placed RETRY_AFTER later; none standing is said once, or, when placing failed,
// the next is placed plain; seen again, or well apart from us, it starts over. A stand-in that is only loading (after a placement, a travel, its cell coming drawn) is never acted on.

#include "Test.h"

#include "game/LoadingNotice.h"
#include "game/StandInDraw.h"

#include <cmath>
#include <limits>
#include <string_view>
#include <vector>

using namespace StandInDraw;
using namespace std::chrono_literals;

namespace
{
	const auto t0 = Clock::time_point{} + 1h;

	// A stand-in that is seen: placed, in a drawn cell, with a 3D that has its parts, where they are.
	Facts Seen()
	{
		return { .wanted = true, .placed = true, .cellDrawn = true, .has3D = true, .culled = false, .fade = 1.0f, .scale = 1.0f, .parts = 6, .off = 10.0f };
	}

	Facts No3D()
	{
		auto facts = Seen();
		facts.has3D = false;
		facts.fade = 0.0f;
		facts.scale = 0.0f;
		facts.parts = 0;
		return facts;
	}

	Facts Culled()
	{
		auto facts = Seen();
		facts.culled = true;
		return facts;
	}

	Facts NoneStanding(bool a_spawnFailed = false)
	{
		return { .wanted = true, .placed = false, .spawnFailed = a_spawnFailed };
	}
}

TEST("StandInDraw: each way of not being seen has its name, and a whole stand-in is seen")
{
	CHECK(WhyNot(Seen()) == Why::kSeen);
	CHECK(WhyNot(NoneStanding()) == Why::kNone);
	auto facts = Seen();
	facts.cellDrawn = false;
	CHECK(WhyNot(facts) == Why::kCell);
	CHECK(WhyNot(No3D()) == Why::kNo3D);
	facts = Seen();
	facts.culled = true;
	CHECK(WhyNot(facts) == Why::kCulled);
	facts = Seen();
	facts.fade = 0.0f;
	CHECK(WhyNot(facts) == Why::kFaded);
	facts.away = FADE_NEAR + 1.0f;  // far enough for the engine's own actor fade: not ours to mend
	CHECK(WhyNot(facts) == Why::kSeen);
	facts.away = 100.0f;
	facts.fade = 0.2f;  // fading in or out is seen
	CHECK(WhyNot(facts) == Why::kSeen);
	facts = Seen();
	facts.scale = 0.0f;
	CHECK(WhyNot(facts) == Why::kTiny);
	facts.scale = 0.9f;  // a short friend is seen
	CHECK(WhyNot(facts) == Why::kSeen);
	facts = Seen();
	facts.parts = 0;
	CHECK(WhyNot(facts) == Why::kBare);
	facts = Seen();
	facts.off = ELSEWHERE + 1.0f;
	CHECK(WhyNot(facts) == Why::kElsewhere);
	// a broken number is never "seen"
	facts = Seen();
	facts.fade = std::numeric_limits<float>::quiet_NaN();
	CHECK(WhyNot(facts) == Why::kFaded);
	facts = Seen();
	facts.scale = std::numeric_limits<float>::quiet_NaN();
	CHECK(WhyNot(facts) == Why::kTiny);
	facts = Seen();
	facts.off = std::numeric_limits<float>::quiet_NaN();
	CHECK(WhyNot(facts) == Why::kElsewhere);
	for (const auto why : { Why::kSeen, Why::kNone, Why::kCell, Why::kNo3D, Why::kCulled, Why::kFaded, Why::kTiny, Why::kBare, Why::kElsewhere }) {
		CHECK(std::string_view(Name(why)) != "?");
	}
	// what is still on the way gets the time a load takes
	CHECK(WaitFor(Why::kNo3D) == LOAD_WAIT);
	CHECK(WaitFor(Why::kCell) == LOAD_WAIT);
	CHECK(WaitFor(Why::kCulled) == DRAW_WAIT);
	CHECK(WaitFor(Why::kBare) == DRAW_WAIT);
	CHECK(LOAD_WAIT > DRAW_WAIT);
}

TEST("StandInDraw: a fresh stand-in whose 3D is still loading is left to load (the rig's slowest was 6.6 s)")
{
	// 3D after 6.6 s, fading in from nothing with only the body on at first: nothing done, nothing said
	Track track;
	Placed(track);
	auto t = t0;
	for (; t < t0 + 6600ms; t += 100ms) {
		CHECK(Frame(track, No3D(), t) == Then::kNothing);
	}
	auto arriving = Seen();
	arriving.fade = 0.0f;
	arriving.parts = 0;
	CHECK(Frame(track, arriving, t) == Then::kNothing);
	arriving.parts = 2;
	CHECK(Frame(track, arriving, t + 500ms) == Then::kNothing);
	CHECK(Frame(track, Seen(), t + 1s) == Then::kNothing);  // never acted on, so no "shown again" either
	CHECK(!track.acted);
	CHECK(!track.rebuilt);

	// one whose 3D comes just before LOAD_WAIT runs out, still faded: it gets DRAW_WAIT from then, not the time already spent
	Track late;
	Placed(late);
	CHECK(Frame(late, No3D(), t0) == Then::kNothing);
	CHECK(Frame(late, No3D(), t0 + LOAD_WAIT - 1ms) == Then::kNothing);
	auto faded = Seen();
	faded.fade = 0.0f;
	CHECK(Frame(late, faded, t0 + LOAD_WAIT) == Then::kNothing);
	CHECK(Frame(late, faded, t0 + LOAD_WAIT + DRAW_WAIT - 1ms) == Then::kNothing);
	CHECK(Frame(late, faded, t0 + LOAD_WAIT + DRAW_WAIT) == Then::kSay);  // still faded out DRAW_WAIT after its 3D came: said
}

TEST("StandInDraw: a faded stand-in is said once and never rebuilt or placed again")
{
	// The engine's fade (KeepShown ends it): a rebuild queues a 3D reset, and a fresh 3D starts the same fade in from 0.
	Track track;
	Placed(track);
	auto faded = Seen();
	faded.fade = 0.0f;
	CHECK(Frame(track, faded, t0) == Then::kNothing);
	CHECK(Frame(track, faded, t0 + DRAW_WAIT) == Then::kSay);
	for (auto t = t0 + DRAW_WAIT + 1s; t < t0 + 10min; t += 5s) {
		CHECK(Frame(track, faded, t) == Then::kNothing);
	}
	CHECK(!track.rebuilt);
	CHECK(track.replaces == 0);
	CHECK(Frame(track, Seen(), t0 + 10min) == Then::kNothing);
	CHECK(Frame(track, Seen(), t0 + 10min + SEEN_HOLD) == Then::kSeenAgain);  // seen without a break for SEEN_HOLD
	// Faded again later: said again, once.
	CHECK(Frame(track, faded, t0 + 11min) == Then::kNothing);
	CHECK(Frame(track, faded, t0 + 11min + DRAW_WAIT) == Then::kSay);
	CHECK(Frame(track, faded, t0 + 12min) == Then::kNothing);
}

TEST("StandInDraw: a stand-in whose cell comes drawn late, or seen again after our own load, gets a whole load's wait")
{
	// placed into a cell not drawn yet (a travel's cells attaching): the cell comes at 10 s, then its 3D loads for 12 s more
	Track track;
	Placed(track);
	auto cell = No3D();
	cell.cellDrawn = false;
	CHECK(Frame(track, cell, t0) == Then::kNothing);
	CHECK(Frame(track, cell, t0 + 10s) == Then::kNothing);
	CHECK(Frame(track, No3D(), t0 + 10s + 1ms) == Then::kNothing);  // the cell came: the 3D's load starts now
	CHECK(Frame(track, No3D(), t0 + 22s) == Then::kNothing);
	CHECK(Frame(track, Seen(), t0 + 22s + 1ms) == Then::kNothing);
	CHECK(!track.acted);
	// ... but one that never gets its 3D after the cell came is mended a load's wait later
	CHECK(Frame(track, { .wanted = false }, t0 + 30s) == Then::kNothing);  // our own loading screen
	CHECK(Frame(track, No3D(), t0 + 40s) == Then::kNothing);                // out of it: the stand-in's 3D on its way again
	CHECK(Frame(track, No3D(), t0 + 40s + LOAD_WAIT - 1ms) == Then::kNothing);
	CHECK(Frame(track, No3D(), t0 + 40s + LOAD_WAIT) == Then::kRebuild);
}

TEST("StandInDraw: unseen for its wait is a rebuild, then a fresh stand-in, then a plain one, then left alone and said once")
{
	Track track;
	Placed(track);
	CHECK(Frame(track, No3D(), t0) == Then::kNothing);
	CHECK(Frame(track, No3D(), t0 + LOAD_WAIT - 1ms) == Then::kNothing);
	CHECK(Frame(track, No3D(), t0 + LOAD_WAIT) == Then::kRebuild);
	// the rebuild gets a wait of its own
	CHECK(Frame(track, No3D(), t0 + LOAD_WAIT + 1s) == Then::kNothing);
	CHECK(Frame(track, No3D(), t0 + 2 * LOAD_WAIT) == Then::kReplace);
	CHECK(track.replaces == 1);
	CHECK(!track.plain);
	// the fresh one, watched afresh: its own wait, its own rebuild, then the plain one
	Placed(track);
	auto t = t0 + 2 * LOAD_WAIT + 100ms;
	CHECK(Frame(track, No3D(), t) == Then::kNothing);
	CHECK(Frame(track, No3D(), t + LOAD_WAIT) == Then::kRebuild);
	CHECK(Frame(track, No3D(), t + 2 * LOAD_WAIT) == Then::kPlain);
	CHECK(track.replaces == 2);
	CHECK(track.plain);
	Placed(track);
	t = t + 2 * LOAD_WAIT + 100ms;
	CHECK(Frame(track, No3D(), t) == Then::kNothing);
	CHECK(Frame(track, No3D(), t + LOAD_WAIT) == Then::kRebuild);
	CHECK(Frame(track, No3D(), t + 2 * LOAD_WAIT) == Then::kGiveUp);
	CHECK(Frame(track, No3D(), t + 3 * LOAD_WAIT) == Then::kNothing);
	CHECK(track.replaces == 2);
	CHECK(track.plain);
}

TEST("StandInDraw: a culled 3D is rebuilt after DRAW_WAIT; the new 3D loads in its own time and is judged when it comes")
{
	Track track;
	Placed(track);
	CHECK(Frame(track, Seen(), t0) == Then::kNothing);
	CHECK(Frame(track, Culled(), t0 + 1s) == Then::kNothing);
	CHECK(Frame(track, Culled(), t0 + 1s + DRAW_WAIT) == Then::kRebuild);
	auto t = t0 + 1s + DRAW_WAIT;
	// Reset3D took the 3D away; it loads for 8 s and comes back culled again
	CHECK(Frame(track, No3D(), t + 100ms) == Then::kNothing);
	CHECK(Frame(track, No3D(), t + 8s) == Then::kNothing);
	CHECK(Frame(track, Culled(), t + 8s) == Then::kNothing);  // the new 3D came: judged from now
	CHECK(Frame(track, Culled(), t + 8s + DRAW_WAIT - 1ms) == Then::kNothing);
	CHECK(Frame(track, Culled(), t + 8s + DRAW_WAIT) == Then::kReplace);
	// once more, and seen this time: the culled one was mended
	Track once;
	Placed(once);
	CHECK(Frame(once, Culled(), t0) == Then::kNothing);
	CHECK(Frame(once, Culled(), t0 + DRAW_WAIT) == Then::kRebuild);
	CHECK(Frame(once, No3D(), t0 + DRAW_WAIT + 100ms) == Then::kNothing);
	CHECK(Frame(once, Seen(), t0 + DRAW_WAIT + 2s) == Then::kNothing);  // seen: said once it has been for SEEN_HOLD
	CHECK(Frame(once, Seen(), t0 + DRAW_WAIT + 2s + SEEN_HOLD) == Then::kSeenAgain);
}

TEST("StandInDraw: every way of not being seen but a fade goes down the same steps")
{
	std::vector<Facts> ways;
	ways.push_back(No3D());
	ways.push_back(Seen());
	ways.back().cellDrawn = false;
	ways.push_back(Seen());
	ways.back().culled = true;
	ways.push_back(Seen());
	ways.back().scale = 0.0f;
	ways.push_back(Seen());
	ways.back().parts = 0;
	ways.push_back(Seen());
	ways.back().off = 50000.0f;
	for (const auto& way : ways) {
		const auto wait = WaitFor(WhyNot(way));
		Track track;
		Placed(track);
		CHECK(Frame(track, way, t0) == Then::kNothing);
		CHECK(Frame(track, way, t0 + wait - 1ms) == Then::kNothing);
		CHECK(Frame(track, way, t0 + wait) == Then::kRebuild);
		CHECK(Frame(track, way, t0 + 2 * wait) == Then::kReplace);
	}
}

TEST("StandInDraw: seen again, the spell is over; not wanted or in power armor, nothing is counted")
{
	Track track;
	Placed(track);
	CHECK(Frame(track, No3D(), t0) == Then::kNothing);
	CHECK(Frame(track, No3D(), t0 + LOAD_WAIT) == Then::kRebuild);
	CHECK(Frame(track, No3D(), t0 + 2 * LOAD_WAIT) == Then::kReplace);
	Placed(track);
	// the fresh one is seen: replaces forgotten
	CHECK(Frame(track, Seen(), t0 + 2 * LOAD_WAIT + 1s) == Then::kNothing);
	CHECK(Frame(track, Seen(), t0 + 2 * LOAD_WAIT + 1s + SEEN_HOLD) == Then::kSeenAgain);
	CHECK(Frame(track, Seen(), t0 + 2 * LOAD_WAIT + 2s + SEEN_HOLD) == Then::kNothing);  // said once
	CHECK(track.replaces == 0);
	// seen, then not wanted a while (a load, far away), then unseen: the wait starts from when they are wanted again
	auto t = t0 + 3 * LOAD_WAIT;
	CHECK(Frame(track, { .wanted = false }, t) == Then::kNothing);
	CHECK(Frame(track, { .wanted = false }, t + 10 * LOAD_WAIT) == Then::kNothing);
	t += 10 * LOAD_WAIT + 1s;
	CHECK(Frame(track, Culled(), t) == Then::kNothing);
	CHECK(Frame(track, Culled(), t + DRAW_WAIT - 1ms) == Then::kNothing);
	CHECK(Frame(track, Culled(), t + DRAW_WAIT) == Then::kRebuild);
	// in a power armor frame its 3D is the frame's: never counted, however long
	Track armored;
	Placed(armored);
	auto busy = No3D();
	busy.busy = true;
	CHECK(Frame(armored, busy, t0) == Then::kNothing);
	CHECK(Frame(armored, busy, t0 + 100 * LOAD_WAIT) == Then::kNothing);
	CHECK(!armored.unseen);
}

TEST("StandInDraw: none standing is said once; placing failed, the next is placed plain, once")
{
	Track track;
	CHECK(Frame(track, NoneStanding(), t0) == Then::kNothing);
	CHECK(Frame(track, NoneStanding(), t0 + DRAW_WAIT - 1ms) == Then::kNothing);
	CHECK(Frame(track, NoneStanding(), t0 + DRAW_WAIT) == Then::kSay);
	CHECK(Frame(track, NoneStanding(), t0 + 2 * DRAW_WAIT) == Then::kNothing);
	CHECK(Frame(track, NoneStanding(), t0 + 20 * DRAW_WAIT) == Then::kNothing);
	CHECK(!track.plain);
	// one is placed and seen, then none again: said again
	Placed(track);
	CHECK(Frame(track, Seen(), t0 + 21 * DRAW_WAIT) == Then::kNothing);
	CHECK(Frame(track, Seen(), t0 + 21 * DRAW_WAIT + SEEN_HOLD) == Then::kSeenAgain);
	CHECK(Frame(track, NoneStanding(), t0 + 22 * DRAW_WAIT) == Then::kNothing);
	CHECK(Frame(track, NoneStanding(), t0 + 23 * DRAW_WAIT) == Then::kSay);

	Track failing;
	CHECK(Frame(failing, NoneStanding(true), t0) == Then::kNothing);
	CHECK(Frame(failing, NoneStanding(true), t0 + DRAW_WAIT) == Then::kPlain);
	CHECK(failing.plain);
	// the plain one fails too: said once, nothing more to try
	CHECK(Frame(failing, NoneStanding(true), t0 + DRAW_WAIT + 1s) == Then::kNothing);
	CHECK(Frame(failing, NoneStanding(true), t0 + 2 * DRAW_WAIT) == Then::kSay);
	CHECK(Frame(failing, NoneStanding(true), t0 + 3 * DRAW_WAIT) == Then::kNothing);
}

TEST("StandInDraw: a plain stand-in stays plain until a load or a new look")
{
	Track track;
	track.plain = true;
	Placed(track);
	CHECK(track.plain);
	CHECK(Frame(track, Seen(), t0) == Then::kNothing);
	CHECK(track.plain);
	// already plain: the second fresh one is just a fresh one
	CHECK(Frame(track, Culled(), t0 + 1s) == Then::kNothing);
	CHECK(Frame(track, Culled(), t0 + 1s + DRAW_WAIT) == Then::kRebuild);
	CHECK(Frame(track, Culled(), t0 + 1s + 2 * DRAW_WAIT) == Then::kReplace);
	Placed(track);
	CHECK(Frame(track, No3D(), t0 + 2s + 2 * DRAW_WAIT) == Then::kNothing);
	CHECK(Frame(track, No3D(), t0 + 2s + 2 * DRAW_WAIT + LOAD_WAIT) == Then::kRebuild);
	CHECK(Frame(track, No3D(), t0 + 2s + 2 * DRAW_WAIT + 2 * LOAD_WAIT) == Then::kReplace);
	Afresh(track);
	CHECK(!track.plain);
	CHECK(track.replaces == 0);
}

TEST("StandInDraw: a friend where every stand-in is seen a moment, then unseen, gets two fresh ones, the last plain, then is left (0.29.10's loop)")
{
	// Live (0.29.10, 3 players): each fresh stand-in faded in (seen for under a second), then faded out where it stood; the
	// spell started over each time it was seen, and a fresh one was placed every 12 s, six in the minute before a crash. A
	// fade is only said now (a test above); the loop's guard holds for every other way of not being seen, a cull here.
	auto unseen = Seen();
	unseen.culled = true;
	auto fadingIn = Seen();
	fadingIn.fade = 0.09f;
	Track track;
	Placed(track);
	auto t = t0;
	int  fresh = 0;
	int  plain = 0;
	int  gaveUp = 0;
	int  retried = 0;
	int  seenAgain = 0;
	for (int cycle = 0; cycle < 10; ++cycle) {
		// faded in for 800 ms, then unseen for good
		for (auto in = t; in < t + 800ms; in += 100ms) {
			CHECK(Frame(track, fadingIn, in) == Then::kNothing);
		}
		auto out = t + 800ms;
		bool placed = false;
		for (; out < t + 800ms + 3 * DRAW_WAIT && !placed; out += 100ms) {
			switch (Frame(track, unseen, out)) {
			case Then::kReplace:
				++fresh;
				placed = true;
				break;
			case Then::kPlain:
				++plain;
				placed = true;
				break;
			case Then::kGiveUp:
				++gaveUp;
				break;
			case Then::kRetry:
				++retried;
				placed = true;
				break;
			case Then::kSeenAgain:
				++seenAgain;
				break;
			default:
				break;
			}
		}
		if (placed) {
			Placed(track);
		}
		t = out + 1s;  // a fresh one's 3D comes a second later
	}
	CHECK(fresh == 1);
	CHECK(plain == 1);
	CHECK(gaveUp == 1);
	CHECK(retried == 1);  // one more a minute after it was left, over the ~2.5 minutes this runs
	CHECK(seenAgain == 0);  // never seen long enough to be said seen again
	CHECK(track.replaces == MAX_REPLACES);

	// seen without a break for SEEN_HOLD, it is over: a later spell may place fresh ones again
	CHECK(Frame(track, Seen(), t) == Then::kNothing);
	CHECK(Frame(track, Seen(), t + SEEN_HOLD - 1ms) == Then::kNothing);
	CHECK(Frame(track, Seen(), t + SEEN_HOLD) == Then::kSeenAgain);
	CHECK(track.replaces == 0);
	// a break in the seeing starts the hold over
	Track broken;
	Placed(broken);
	broken.replaces = 1;
	broken.acted = true;
	CHECK(Frame(broken, Seen(), t0) == Then::kNothing);
	CHECK(Frame(broken, unseen, t0 + 2s) == Then::kNothing);
	CHECK(Frame(broken, Seen(), t0 + 2500ms) == Then::kNothing);
	CHECK(Frame(broken, Seen(), t0 + 2500ms + SEEN_HOLD - 1ms) == Then::kNothing);
	CHECK(broken.replaces == 1);
	CHECK(Frame(broken, Seen(), t0 + 2500ms + SEEN_HOLD) == Then::kSeenAgain);
	CHECK(broken.replaces == 0);
}

namespace
{
	constexpr Spot SPOT_A{ 1560.0f, 1580.0f, 0.0f };

	constexpr Spot Off(Spot a_spot, float a_dx)
	{
		return { a_spot.x + a_dx, a_spot.y, a_spot.z };
	}

	// A friend near us whose stand-in is not seen (its 3D culled: a fade is only said, never acted on), they standing at a_at.
	Facts UnseenAt(Spot a_at)
	{
		auto facts = Seen();
		facts.culled = true;
		facts.located = true;
		facts.at = a_at;
		return facts;
	}

	// What a run of frames, one a second, did; a fresh stand-in is placed whenever one is asked for.
	struct Run
	{
		std::vector<Clock::time_point> fresh;   // every fresh stand-in placed (placed again, plain, retries)
		std::vector<Clock::time_point> retries;
		std::vector<Clock::time_point> capped;
		int                            rebuilds = 0;
		std::vector<Clock::time_point> rebuildTimes;
		int                            movedOn = 0;
		int                            gaveUp = 0;
		int                            other = 0;  // said, seen again, apart
	};

	template <class F>
	void RunFor(Run& a_run, Track& a_track, Clock::time_point a_from, Clock::duration a_for, F a_facts)
	{
		for (auto t = a_from; t < a_from + a_for; t += 1s) {
			switch (Frame(a_track, a_facts(t), t)) {
			case Then::kReplace:
			case Then::kPlain:
				a_run.fresh.push_back(t);
				Placed(a_track);
				break;
			case Then::kRetry:
				a_run.fresh.push_back(t);
				a_run.retries.push_back(t);
				Placed(a_track);
				break;
			case Then::kCapped:
				a_run.capped.push_back(t);
				break;
			case Then::kRebuild:
				++a_run.rebuilds;
				a_run.rebuildTimes.push_back(t);
				break;
			case Then::kMovedOn:
				++a_run.movedOn;
				break;
			case Then::kGiveUp:
				++a_run.gaveUp;
				break;
			case Then::kNothing:
				break;
			default:
				++a_run.other;
				break;
			}
		}
	}

	// Never more than FRESH_MOST fresh stand-ins in any FRESH_WINDOW.
	bool WithinBudget(const std::vector<Clock::time_point>& a_fresh)
	{
		for (std::size_t i = 0; i + FRESH_MOST < a_fresh.size(); ++i) {
			if (a_fresh[i + FRESH_MOST] - a_fresh[i] < FRESH_WINDOW) {
				return false;
			}
		}
		return true;
	}

	int Within(const std::vector<Clock::time_point>& a_times, Clock::time_point a_from, Clock::duration a_for)
	{
		int in = 0;
		for (const auto t : a_times) {
			in += t >= a_from && t < a_from + a_for ? 1 : 0;
		}
		return in;
	}
}

TEST("StandInDraw: left at one spot, a fresh stand-in every RETRY_AFTER, each one placement (no rebuild first), FRESH_MOST an hour in all")
{
	Track track;
	Placed(track);
	Run run;
	RunFor(run, track, t0, 20min, [](auto) { return UnseenAt(SPOT_A); });
	CHECK(run.gaveUp == 1);
	CHECK(run.fresh.size() == static_cast<std::size_t>(FRESH_MOST));  // placed again, plain, then eight retries
	CHECK(run.retries.size() == static_cast<std::size_t>(FRESH_MOST - MAX_REPLACES));
	for (std::size_t i = 1; i < run.retries.size(); ++i) {
		CHECK(run.retries[i] - run.retries[i - 1] == RETRY_AFTER);
	}
	CHECK(run.rebuilds == 3);  // the first stand-in and the two placed again; none for the retries'
	CHECK(run.capped.size() == 1u);  // said once, then nothing
	CHECK(run.capped.front() == run.retries.back() + RETRY_AFTER);
	CHECK(FreshInWindow(track, t0 + 20min) == FRESH_MOST);
	CHECK(run.other == 0);

	// the budget comes back as the oldest ages out: a retry an hour after the first fresh one
	Run later;
	RunFor(later, track, t0 + 20min, 100min, [](auto) { return UnseenAt(SPOT_A); });
	CHECK(!later.retries.empty());
	CHECK(later.retries.front() == run.fresh.front() + FRESH_WINDOW);
	auto all = run.fresh;
	all.insert(all.end(), later.fresh.begin(), later.fresh.end());
	CHECK(WithinBudget(all));
}

TEST("StandInDraw: only a load or a new look refills the budget; seen again, moved on and apart do not")
{
	Track track;
	Placed(track);
	Run run;
	RunFor(run, track, t0, 20min, [](auto) { return UnseenAt(SPOT_A); });
	CHECK(FreshInWindow(track, t0 + 20min) == FRESH_MOST);
	auto t = t0 + 20min;
	// seen again: the spell is over, the budget is not
	auto seen = Seen();
	seen.located = true;
	seen.at = SPOT_A;
	RunFor(run, track, t, 10s, [&](auto) { return seen; });
	CHECK(run.other == 1);  // shown again
	CHECK(FreshInWindow(track, t + 10s) == FRESH_MOST);
	t += 10s;
	RunFor(run, track, t, 2min, [](auto) { return UnseenAt(SPOT_A); });
	t += 2min;
	// moved on, at a new spot: the steps again, but no fresh stand-in
	RunFor(run, track, t, 2min, [](auto) { return UnseenAt(Off(SPOT_A, 700.0f)); });
	t += 2min;
	// well apart and back
	auto far = UnseenAt(Off(SPOT_A, 5000.0f));
	far.wanted = false;
	far.apart = true;
	RunFor(run, track, t, 30s, [&](auto) { return far; });
	t += 30s;
	RunFor(run, track, t, 2min, [](auto) { return UnseenAt(SPOT_A); });
	t += 2min;
	CHECK(run.fresh.size() == static_cast<std::size_t>(FRESH_MOST));  // none more in all that
	CHECK(run.capped.size() == 1u);  // and the cap was said once, not again on each new spell
	CHECK(FreshInWindow(track, t) == FRESH_MOST);

	// a load: full again, and the steps place fresh ones at once
	Afresh(track);
	CHECK(FreshInWindow(track, t) == 0);
	Placed(track);
	Run after;
	RunFor(after, track, t, 1min, [](auto) { return UnseenAt(SPOT_A); });
	CHECK(after.fresh.size() == 2u);
	CHECK(after.capped.empty());
}

TEST("StandInDraw: walked more than MOVED_ON from where it began, what was tried is forgotten, once per move out")
{
	Track track;
	Placed(track);
	Run run;
	RunFor(run, track, t0, 40s, [](auto) { return UnseenAt(SPOT_A); });
	CHECK(run.gaveUp == 1);
	CHECK(track.gaveUp);
	auto t = t0 + 40s;
	// 599 units on: the same spot
	CHECK(Frame(track, UnseenAt(Off(SPOT_A, 599.0f)), t) == Then::kNothing);
	CHECK(track.gaveUp);
	// 601: forgotten, said once, the budget kept
	CHECK(Frame(track, UnseenAt(Off(SPOT_A, 601.0f)), t + 1s) == Then::kMovedOn);
	CHECK(!track.gaveUp);
	CHECK(track.replaces == 0);
	CHECK(FreshInWindow(track, t + 1s) == 2);
	// standing there: not again; the steps start over from there, anchored at the new spot
	Run there;
	RunFor(there, track, t + 2s, 30s, [](auto) { return UnseenAt(Off(SPOT_A, 601.0f)); });
	CHECK(there.movedOn == 0);
	CHECK(there.fresh.size() == 2u);  // placed again twice (the one standing was rebuilt already), then left
	CHECK(there.gaveUp == 1);
	CHECK(FreshInWindow(track, t + 32s) == 4);
	CHECK(track.spotSet);
	CHECK(Distance2(track.spot, Off(SPOT_A, 601.0f)) < 1.0f);
	// back to the first spot, 601 from the new one: forgotten again
	CHECK(Frame(track, UnseenAt(SPOT_A), t + 40s) == Then::kMovedOn);
	// moved on in another space is apart, not this
	auto elsewhere = UnseenAt(Off(SPOT_A, 100.0f));
	elsewhere.located = false;
	elsewhere.wanted = false;
	elsewhere.apart = true;
	Track other;
	Placed(other);
	Run run2;
	RunFor(run2, other, t0, 40s, [](auto) { return UnseenAt(SPOT_A); });
	CHECK(Frame(other, elsewhere, t0 + 40s) == Then::kApart);
}

TEST("StandInDraw: a new spell after moving on begins with a rebuild, their own look again, not plain (rig batch 2)")
{
	// Live: left at a fade spot (the last stand-in plain, the retries' stand-ins plain and not rebuilt), moved on: the new
	// spell began "fresh=1/2 rebuilt=true", placed a fresh one at once, and the friend stayed the plain default settler.
	Track track;
	Placed(track);
	Run run;
	RunFor(run, track, t0, 100s, [](auto) { return UnseenAt(SPOT_A); });
	CHECK(run.gaveUp == 1);
	CHECK(run.retries.size() == 1u);  // the stand-in standing was placed by a retry: not rebuilt
	CHECK(track.plain);
	CHECK(track.rebuilt);
	CHECK(Frame(track, UnseenAt(Off(SPOT_A, 650.0f)), t0 + 100s) == Then::kMovedOn);
	CHECK(!track.plain);    // their own look again
	CHECK(!track.rebuilt);  // the new spell's first step is the rebuild
	Run next;
	RunFor(next, track, t0 + 101s, 30s, [](auto) { return UnseenAt(Off(SPOT_A, 650.0f)); });
	CHECK(next.rebuilds >= 1);
	CHECK(!next.rebuildTimes.empty() && (next.fresh.empty() || next.rebuildTimes.front() < next.fresh.front()));
	// plain kept when a plain stand-in was what was seen where the spell began
	Track seenPlain;
	Placed(seenPlain);
	Run first;
	RunFor(first, seenPlain, t0, 25s, [](auto) { return UnseenAt(SPOT_A); });  // placed again, then plain
	CHECK(seenPlain.plain);
	auto seen = Seen();
	seen.located = true;
	seen.at = SPOT_A;
	RunFor(first, seenPlain, t0 + 25s, 5s, [&](auto) { return seen; });
	CHECK(first.other == 1);  // shown again
	CHECK(seenPlain.plain);
	// ... and through a move on after that with nothing tried: unseen at a new spot for a moment, then 650 on
	CHECK(Frame(seenPlain, UnseenAt(Off(SPOT_A, 100.0f)), t0 + 31s) == Then::kNothing);  // the new spell's spot
	CHECK(seenPlain.spotSet);
	CHECK(Frame(seenPlain, UnseenAt(Off(SPOT_A, 750.0f)), t0 + 32s) == Then::kNothing);  // moved on, nothing tried: unsaid
	CHECK(seenPlain.plain);
	// a move on after something was tried in the new spell does drop it
	Run later;
	RunFor(later, seenPlain, t0 + 33s, 40s, [](auto) { return UnseenAt(Off(SPOT_A, 750.0f)); });
	CHECK(!later.fresh.empty());
	CHECK(Frame(seenPlain, UnseenAt(Off(SPOT_A, 1400.0f)), t0 + 73s) == Then::kMovedOn);
	CHECK(!seenPlain.plain);
}

TEST("StandInDraw: rebuilds have their own hourly budget; out of it, the step goes straight to a fresh stand-in")
{
	Track track;
	for (int i = 0; i < FRESH_MOST; ++i) {
		CHECK(Spend(track.rebuilds, t0 + std::chrono::seconds(i)));
	}
	Placed(track);
	CHECK(Frame(track, UnseenAt(SPOT_A), t0 + 1min) == Then::kNothing);
	CHECK(Frame(track, UnseenAt(SPOT_A), t0 + 1min + DRAW_WAIT) == Then::kReplace);  // no rebuild: none left this hour
	CHECK(Spend(track.rebuilds, t0 + 1h));                                          // the oldest aged out
}

TEST("StandInDraw: moving on keeps the unseen wait running and a rebuild's \"shown again\"")
{
	// running while unseen, 200 units a second: across the MOVED_ON line every few seconds, still rebuilt after DRAW_WAIT
	{
		Track track;
		Placed(track);
		Run run;
		RunFor(run, track, t0, 30s, [](auto a_t) { return UnseenAt(Off(SPOT_A, 200.0f * static_cast<float>((a_t - t0) / 1s))); });
		CHECK(run.rebuilds >= 1);
		CHECK(!run.fresh.empty());
	}
	// only a rebuild in this spell, then moved on (said nothing), then seen: shown again, after the rebuild
	{
		Track track;
		Placed(track);
		Run run;
		RunFor(run, track, t0, 7s, [](auto) { return UnseenAt(SPOT_A); });
		CHECK(run.rebuilds == 1);
		CHECK(run.fresh.empty());
		CHECK(Frame(track, UnseenAt(Off(SPOT_A, 700.0f)), t0 + 7s) == Then::kNothing);  // nothing tried to forget: not said
		auto seen = Seen();
		seen.located = true;
		seen.at = Off(SPOT_A, 700.0f);
		CHECK(Frame(track, seen, t0 + 8s) == Then::kNothing);
		CHECK(Frame(track, seen, t0 + 8s + SEEN_HOLD) == Then::kSeenAgain);
	}
}

TEST("StandInDraw: a friend pacing across the MOVED_ON line, or between two unseen spots, gets FRESH_MOST an hour, the cap said once an hour")
{
	// across the line: 650 units apart, 20 s each way, for three hours
	{
		Track track;
		Placed(track);
		Run run;
		RunFor(run, track, t0, 3h, [](auto a_t) { return ((a_t - t0) / 20s) % 2 ? UnseenAt(Off(SPOT_A, 650.0f)) : UnseenAt(SPOT_A); });
		CHECK(run.movedOn > 0);
		CHECK(WithinBudget(run.fresh));
		CHECK(run.fresh.size() <= static_cast<std::size_t>(3 * FRESH_MOST));
		CHECK(Within(run.capped, t0, FRESH_WINDOW) == 1);
		CHECK(WithinBudget(run.rebuildTimes));  // rebuilds on a budget of their own: each spell begins with one
	}
	// two spots 700 apart, five minutes at each, for three hours
	{
		Track track;
		Placed(track);
		Run run;
		RunFor(run, track, t0, 3h, [](auto a_t) { return ((a_t - t0) / 5min) % 2 ? UnseenAt(Off(SPOT_A, 700.0f)) : UnseenAt(SPOT_A); });
		CHECK(run.movedOn > 0);
		CHECK(!run.retries.empty());
		CHECK(WithinBudget(run.fresh));
		CHECK(run.fresh.size() <= static_cast<std::size_t>(3 * FRESH_MOST));
		CHECK(Within(run.capped, t0, FRESH_WINDOW) == 1);
		CHECK(WithinBudget(run.rebuildTimes));
	}
}

TEST("StandInDraw: apart is farther than APART or another space; nothing tried, nothing to forget")
{
	CHECK(!Apart(true, APART));
	CHECK(Apart(true, APART + 1.0f));
	CHECK(Apart(false, 10.0f));
	static_assert(APART > NEAR);  // one this watch acts on is never apart: forgetting cannot feed a loop
	CHECK(!Apart(true, NEAR));
	Track track;
	auto  far = Seen();
	far.wanted = false;
	far.apart = true;
	CHECK(Frame(track, far, t0) == Then::kNothing);
}

TEST("StandInDraw: the dev's restart (standindraw off) forgets what was tried but keeps the budget; a load refills it")
{
	Track track;
	Placed(track);
	Run run;
	RunFor(run, track, t0, 20min, [](auto) { return UnseenAt(SPOT_A); });
	CHECK(FreshInWindow(track, t0 + 20min) == FRESH_MOST);
	Restart(track);
	CHECK(!track.gaveUp);
	CHECK(!track.plain);
	CHECK(track.replaces == 0);
	CHECK(FreshInWindow(track, t0 + 20min) == FRESH_MOST);
	Placed(track);
	Run after;
	RunFor(after, track, t0 + 20min, 1min, [](auto) { return UnseenAt(SPOT_A); });
	CHECK(after.fresh.empty());
	CHECK(after.rebuilds == 1);
	Afresh(track);
	CHECK(FreshInWindow(track, t0 + 21min) == 0);
}

TEST("StandInDraw: a rebuild the engine would drop now waits, said once; asked once it would not; skipped after REBUILD_HELD_MOST")
{
	auto held = Culled();
	held.rebuildHeld = true;  // its model still loading in the background (modelState 1): Reset3D would be thrown away
	Track track;
	Placed(track);
	CHECK(Frame(track, held, t0) == Then::kNothing);
	CHECK(Frame(track, held, t0 + DRAW_WAIT) == Then::kRebuildHeld);
	CHECK(Frame(track, held, t0 + DRAW_WAIT + 1s) == Then::kNothing);  // said once
	CHECK(Frame(track, Culled(), t0 + DRAW_WAIT + 2s) == Then::kRebuild);  // the load is done: asked now

	// held past REBUILD_HELD_MOST: no rebuild asked, straight on to a fresh stand-in
	Track stuck;
	Placed(stuck);
	CHECK(Frame(stuck, held, t0) == Then::kNothing);
	CHECK(Frame(stuck, held, t0 + DRAW_WAIT) == Then::kRebuildHeld);
	CHECK(Frame(stuck, held, t0 + DRAW_WAIT + REBUILD_HELD_MOST - 1ms) == Then::kNothing);
	CHECK(Frame(stuck, held, t0 + DRAW_WAIT + REBUILD_HELD_MOST) == Then::kReplace);
}

TEST("StandInDraw: a rebuild asked for a culled root shows the root as it is asked for, not when the rebuild is seen to come in")
{
	// culled: rebuilt, and the root is to be shown at once (the engine's rebuild keeps the root and its cull). Nothing waits
	// for the rebuild to be seen: a plain stand-in's rebuild gives no sign the watch sees, and its root stayed culled for 37 s.
	Track track;
	Placed(track);
	CHECK(Frame(track, Culled(), t0) == Then::kNothing);
	CHECK(Frame(track, Culled(), t0 + DRAW_WAIT) == Then::kRebuild);
	CHECK(ShowAtRebuild(Culled()));
	// shown the next frame: seen, so shown again SEEN_HOLD on, after the rebuild
	CHECK(Frame(track, Seen(), t0 + DRAW_WAIT + 100ms) == Then::kNothing);
	CHECK(Frame(track, Seen(), t0 + DRAW_WAIT + 100ms + SEEN_HOLD) == Then::kSeenAgain);

	// held culled (the dev's hold culls it again each frame): shown once, culled again, and the steps go on as before
	Track hold;
	Placed(hold);
	CHECK(Frame(hold, Culled(), t0) == Then::kNothing);
	CHECK(Frame(hold, Culled(), t0 + DRAW_WAIT) == Then::kRebuild);
	CHECK(Frame(hold, Culled(), t0 + DRAW_WAIT + 100ms) == Then::kNothing);
	CHECK(Frame(hold, Culled(), t0 + 2 * DRAW_WAIT) == Then::kReplace);

	// any other way: nothing to show (no 3D, a bare skeleton, faded, scaled to nothing, elsewhere, no cell drawn)
	auto bare = Seen();
	bare.parts = 0;
	auto faded = Seen();
	faded.fade = 0.0f;
	auto tiny = Seen();
	tiny.scale = 0.0f;
	auto elsewhere = Seen();
	elsewhere.off = ELSEWHERE + 1.0f;
	auto noCell = Culled();
	noCell.cellDrawn = false;
	for (const auto& way : { No3D(), bare, faded, tiny, elsewhere, noCell, Seen(), NoneStanding() }) {
		CHECK(!ShowAtRebuild(way));
	}
	// culled and bare as well: the cull is the first way it is unseen, so the root is shown
	auto culledBare = Culled();
	culledBare.parts = 0;
	CHECK(ShowAtRebuild(culledBare));
}

TEST("StandInDraw: a move on is said to a tenth rounded up, so it never reads as MOVED_ON itself")
{
	CHECK(Shown(MOVED_ON * MOVED_ON) == 600.0);
	const float past = std::nextafter(MOVED_ON * MOVED_ON, std::numeric_limits<float>::infinity());
	CHECK(past > MOVED_ON * MOVED_ON);  // a move on, by Frame's test
	CHECK(Shown(past) > MOVED_ON);
	CHECK(Shown(past) == 600.1);
	CHECK(Shown(604.02f * 604.02f) == 604.1);
	CHECK(Shown(1200.0f * 1200.0f) == 1200.0);
	CHECK(Shown(0.0f) == 0.0);
	// every squared distance Frame takes for a move on is said past MOVED_ON
	for (float d = MOVED_ON; d < MOVED_ON + 1.0f; d += 0.001f) {
		const float d2 = d * d;
		if (d2 > MOVED_ON * MOVED_ON) {
			CHECK(Shown(d2) > MOVED_ON);
		}
	}
}

TEST("StandInDraw: a rider is measured from the seat here, not from their own game's flight of the bird (2346 units off on the rig)")
{
	// The friend's own bird is 2435 units from us, and their stand-in sits in ours, right on its seat.
	Places places{ .state = { 2435.0f, 0.0f, 0.0f }, .seat = Spot{ 89.0f, 0.0f, 0.0f }, .body = Spot{ 89.0f, 0.0f, 0.0f }, .sameSpace = true };
	auto   facts = Seen();
	Locate(facts, places);
	CHECK(facts.off == 0.0f);
	CHECK(facts.away == 89.0f);
	CHECK(facts.located);
	CHECK(!facts.apart);
	Track track;
	for (auto now = t0; now < t0 + 60s; now += 100ms) {
		CHECK(Frame(track, facts, now) == Then::kNothing);
	}

	// Their own flight farther on yet: with us in the bird, neither apart nor out of the watch's sight.
	places.state.x = 9000.0f;
	Locate(facts, places);
	CHECK(facts.away <= NEAR);
	CHECK(!facts.apart);

	// Drawn far from the seat, it is found.
	places.body = Spot{ 89.0f, 2500.0f, 0.0f };
	Locate(facts, places);
	CHECK(WhyNot(facts) == Why::kElsewhere);
}

TEST("StandInDraw: a rider who really isn't drawn is still found and rebuilt")
{
	const Places places{ .state = { 2435.0f, 0.0f, 0.0f }, .seat = Spot{ 89.0f, 0.0f, 0.0f }, .body = Spot{ 89.0f, 0.0f, 0.0f }, .sameSpace = true };
	auto         facts = Culled();
	Locate(facts, places);
	Track track;
	bool  rebuilt = false;
	for (auto now = t0; now < t0 + DRAW_WAIT + 1s; now += 100ms) {
		rebuilt |= Frame(track, facts, now) == Then::kRebuild;
	}
	CHECK(rebuilt);
}

TEST("StandInDraw: a friend belongs at their seat, else in the bird they ride here, else where their state has them")
{
	Places places{ .state = { 1.0f, 0.0f, 0.0f } };
	CHECK(Belongs(places).x == 1.0f);
	places.flight = Spot{ 2.0f, 0.0f, 0.0f };
	CHECK(Belongs(places).x == 2.0f);
	places.seat = Spot{ 3.0f, 0.0f, 0.0f };
	CHECK(Belongs(places).x == 3.0f);

	// On foot, a stand-in left far behind is drawn somewhere else, and another space is apart.
	auto facts = Seen();
	Locate(facts, { .state = { 100.0f, 0.0f, 0.0f }, .body = Spot{ 2200.0f, 0.0f, 0.0f }, .sameSpace = true });
	CHECK(WhyNot(facts) == Why::kElsewhere);
	Locate(facts, { .state = { 100.0f, 0.0f, 0.0f } });
	CHECK(facts.apart);
	CHECK(!facts.located);
}

// Rig, 2026-12-23: a friend moved on by coc, their stand-in went at once as it should, and 5 s later they were said to be near us
// and not shown, then to be shown again.
TEST("StandInDraw: a friend known to be loading is not missed, however long it takes; once they are back they get the whole wait")
{
	LoadingNotice::Track notice;
	Track                track;
	REQUIRE(notice.Start(Protocol::LoadingKind::kOther, 100, 100, t0));
	auto       facts = NoneStanding();
	const auto end = t0 + 40s;
	for (auto now = t0; now < end; now += 100ms) {
		facts.theirLoad = notice.Now(now).has_value();
		CHECK(Frame(track, facts, now) == Then::kNothing);
	}
	REQUIRE(notice.OnState(101));
	facts.theirLoad = notice.Now(end).has_value();
	CHECK(!facts.theirLoad);
	CHECK(Frame(track, facts, end) == Then::kNothing);
	CHECK(Frame(track, facts, end + DRAW_WAIT - 1ms) == Then::kNothing);
	CHECK(Frame(track, Seen(), end + DRAW_WAIT) == Then::kNothing);
	CHECK(Frame(track, Seen(), end + DRAW_WAIT + SEEN_HOLD) == Then::kNothing);  // nothing was said, so nothing is "shown again"
}

TEST("StandInDraw: a friend whose loading notice nothing ends is missed once the notice has run out")
{
	LoadingNotice::Track notice;
	Track                track;
	REQUIRE(notice.Start(Protocol::LoadingKind::kFastTravel, 100, 100, t0));
	auto facts = NoneStanding();
	auto said = Clock::time_point{};
	for (auto now = t0; now < t0 + LoadingNotice::LIMIT + 2 * DRAW_WAIT; now += 100ms) {
		facts.theirLoad = notice.Now(now).has_value();
		if (Frame(track, facts, now) == Then::kSay) {
			CHECK(said == Clock::time_point{});
			said = now;
		}
	}
	CHECK(said > t0 + LoadingNotice::LIMIT + DRAW_WAIT);
	CHECK(said <= t0 + LoadingNotice::LIMIT + DRAW_WAIT + 200ms);
}
