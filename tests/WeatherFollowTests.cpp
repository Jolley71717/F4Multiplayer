// How a follower's sky takes the host's weather (src/game/WeatherFollow.h): at once on arriving or when its own game went
// its own way, by the same transition when the host's game changes weather, forced over its region's while it follows,
// and let go only where its own weather belongs.

#include "Test.h"

#include "game/WeatherFollow.h"

#include <cmath>
#include <limits>
#include <optional>
#include <vector>

using namespace std::chrono_literals;
using WeatherFollow::Action;
using WeatherFollow::Follower;
using WeatherFollow::Place;
using WeatherFollow::Shown;
using WeatherFollow::Sky;
using WeatherFollow::Step;

namespace
{
	// Fallout4.esm's.
	constexpr std::uint32_t CLEAR = 0x0002B52A;     // CommonwealthClear
	constexpr std::uint32_t OVERCAST = 0x001C8556;  // CommonwealthOvercast
	constexpr std::uint32_t RADSTORM = 0x001C3D5E;  // CommonwealthGSRadstorm
	constexpr std::uint32_t QUEST = 0x00123456;     // a weather a quest of our own forced

	const auto T0 = WeatherFollow::Clock::time_point{} + 1h;

	Shown Settled(std::uint32_t a_weather) { return { a_weather, 0, 1.0f }; }
	Shown Changing(std::uint32_t a_to, std::uint32_t a_from, float a_transition) { return { a_to, a_from, a_transition }; }
	Sky   Ours(Shown a_shown, std::uint32_t a_forced = 0) { return { a_shown, a_forced }; }

	// A follower already settled on the host's clear sky, forced, as after its first decision and the game's change.
	Follower SettledOnClear()
	{
		Follower f;
		const auto first = f.Decide(Place::kWith, Settled(CLEAR), Ours(Settled(OVERCAST)), T0);
		CHECK(first == (Action{ Step::kSnap, CLEAR }));
		CHECK(f.Decide(Place::kWith, Settled(CLEAR), Ours(Settled(CLEAR), CLEAR), T0 + 1s) == (Action{ Step::kHold, CLEAR }));
		return f;
	}
}

TEST("weather follow: arriving, the host's weather comes at once, forced")
{
	Follower f;
	CHECK(f.Asked() == 0);
	CHECK(f.Decide(Place::kWith, Settled(RADSTORM), Ours(Settled(CLEAR)), T0) == (Action{ Step::kSnap, RADSTORM }));
	CHECK(f.Asked() == RADSTORM);
}

TEST("weather follow: arriving partway through the host's change: under halfway the whole change from its start, else its end")
{
	// The bug: the host's sky had only begun to turn into a radiation storm (its current weather is the storm from the
	// first frame) and the followers had the whole storm.
	Follower early;
	CHECK(early.Decide(Place::kWith, Changing(RADSTORM, CLEAR, 0.1f), Ours(Settled(OVERCAST)), T0) == (Action{ Step::kSnap, CLEAR, RADSTORM }));
	Follower late;
	CHECK(late.Decide(Place::kWith, Changing(RADSTORM, CLEAR, 0.8f), Ours(Settled(OVERCAST)), T0) == (Action{ Step::kSnap, RADSTORM }));
}

TEST("weather follow: arriving to the host's weather already shown, it is forced, and then kept")
{
	Follower f;
	CHECK(f.Decide(Place::kWith, Settled(CLEAR), Ours(Settled(CLEAR)), T0) == (Action{ Step::kLock, CLEAR }));
	CHECK(f.Decide(Place::kWith, Settled(CLEAR), Ours(Settled(CLEAR), CLEAR), T0 + 1s) == (Action{ Step::kHold, CLEAR }));
	Follower forced;
	CHECK(forced.Decide(Place::kWith, Settled(CLEAR), Ours(Settled(CLEAR), CLEAR), T0) == (Action{ Step::kHold, CLEAR }));
}

TEST("weather follow: the host's change of weather is made the same way, and nothing is done while it runs")
{
	auto f = SettledOnClear();
	// The host's game starts turning into a storm: ours makes the same change (as long as the host's), forced.
	CHECK(f.Decide(Place::kWith, Changing(RADSTORM, CLEAR, 0.02f), Ours(Settled(CLEAR), CLEAR), T0 + 5s) == (Action{ Step::kChange, RADSTORM }));
	// Ours is changing: left alone, its time is the change's.
	CHECK(f.Decide(Place::kWith, Changing(RADSTORM, CLEAR, 0.3f), Ours(Changing(RADSTORM, CLEAR, 0.29f), RADSTORM), T0 + 6s) == Action{});
	CHECK(f.Decide(Place::kWith, Settled(RADSTORM), Ours(Changing(RADSTORM, CLEAR, 0.9f), RADSTORM), T0 + 60s) == Action{});
	// Done: kept.
	CHECK(f.Decide(Place::kWith, Settled(RADSTORM), Ours(Settled(RADSTORM), RADSTORM), T0 + 90s) == (Action{ Step::kHold, RADSTORM }));
}

TEST("weather follow: a change the host's game made at once is made at once")
{
	auto f = SettledOnClear();
	// The console's fw on the host: no transition under way by its report.
	CHECK(f.Decide(Place::kWith, Settled(RADSTORM), Ours(Settled(CLEAR), CLEAR), T0 + 5s) == (Action{ Step::kSnap, RADSTORM }));
	CHECK(f.Asked() == RADSTORM);
}

TEST("weather follow: a radiation storm our own game starts is put right at once")
{
	auto f = SettledOnClear();
	// Our game let the forced weather go and its region picked a storm: the change from clear has begun.
	CHECK(f.Decide(Place::kWith, Settled(CLEAR), Ours(Changing(RADSTORM, CLEAR, 0.01f)), T0 + 30s) == (Action{ Step::kSnap, CLEAR }));
	// The console's fw on the follower (forced or not): the same.
	auto g = SettledOnClear();
	CHECK(g.Decide(Place::kWith, Settled(CLEAR), Ours(Settled(RADSTORM), RADSTORM), T0 + 30s) == (Action{ Step::kSnap, CLEAR }));
	auto h = SettledOnClear();
	CHECK(h.Decide(Place::kWith, Settled(CLEAR), Ours(Settled(RADSTORM)), T0 + 30s) == (Action{ Step::kSnap, CLEAR }));
}

TEST("weather follow: the host's weather shown but no longer forced is forced again")
{
	auto f = SettledOnClear();
	// The game let it go (its time ran out), or a script released it: ours still shows it.
	CHECK(f.Decide(Place::kWith, Settled(CLEAR), Ours(Settled(CLEAR)), T0 + 20s) == (Action{ Step::kLock, CLEAR }));
	// Forced again while a change to it runs: forced, and the change's time is left alone.
	auto g = SettledOnClear();
	CHECK(g.Decide(Place::kWith, Settled(CLEAR), Ours(Changing(CLEAR, OVERCAST, 0.5f)), T0 + 20s) == (Action{ Step::kLock, CLEAR }));
	CHECK(g.Decide(Place::kWith, Settled(CLEAR), Ours(Changing(CLEAR, OVERCAST, 0.6f), CLEAR), T0 + 21s) == Action{});
}

TEST("weather follow: a change asked while one of our own runs waits for it, then comes at once")
{
	auto f = SettledOnClear();
	// Ours is in a change of its own (to overcast) when the host's turns to a storm: the storm is asked for, forced, and
	// comes once ours is over.
	CHECK(f.Decide(Place::kWith, Changing(RADSTORM, CLEAR, 0.05f), Ours(Changing(OVERCAST, CLEAR, 0.4f), CLEAR), T0 + 5s) == (Action{ Step::kChange, RADSTORM }));
	CHECK(f.Decide(Place::kWith, Changing(RADSTORM, CLEAR, 0.1f), Ours(Changing(OVERCAST, CLEAR, 0.7f), RADSTORM), T0 + 6s) == Action{});
	CHECK(f.Decide(Place::kWith, Changing(RADSTORM, CLEAR, 0.5f), Ours(Settled(OVERCAST), RADSTORM), T0 + 5s + WeatherFollow::PENDING - 1s) == Action{});
	// Still not there: at once.
	CHECK(f.Decide(Place::kWith, Changing(RADSTORM, CLEAR, 0.6f), Ours(Settled(OVERCAST), RADSTORM), T0 + 5s + WeatherFollow::PENDING) == (Action{ Step::kSnap, RADSTORM }));
}

TEST("weather follow: a load takes the host's weather at once again")
{
	auto f = SettledOnClear();
	f.Fresh();
	// The save's sky had its own change under way: the host's, at once from the nearer end of the host's change.
	CHECK(f.Decide(Place::kWith, Changing(RADSTORM, CLEAR, 0.1f), Ours(Changing(OVERCAST, CLEAR, 0.5f)), T0 + 10s) == (Action{ Step::kSnap, CLEAR, RADSTORM }));
	auto g = SettledOnClear();
	g.Fresh();
	CHECK(g.Decide(Place::kWith, Settled(CLEAR), Ours(Settled(CLEAR)), T0 + 10s) == (Action{ Step::kLock, CLEAR }));
}

TEST("weather follow: inside, or the host inside, nothing is done; back out, the host's weather comes at once")
{
	auto f = SettledOnClear();
	CHECK(f.Decide(Place::kPaused, Settled(CLEAR), Ours(Settled(CLEAR), CLEAR), T0 + 5s) == Action{});
	CHECK(f.Asked() == CLEAR);  // still ours to let go
	// The host is inside: its report has no weather.
	CHECK(f.Decide(Place::kWith, Shown{}, Ours(Settled(CLEAR), CLEAR), T0 + 6s) == Action{});
	// Back out with the host's weather changed meanwhile: at once.
	CHECK(f.Decide(Place::kWith, Settled(OVERCAST), Ours(Settled(CLEAR), CLEAR), T0 + 60s) == (Action{ Step::kSnap, OVERCAST }));
	// Paused, then apart: ours is let go.
	CHECK(f.Decide(Place::kPaused, Settled(OVERCAST), Ours(Settled(OVERCAST), OVERCAST), T0 + 70s) == Action{});
	CHECK(f.Decide(Place::kApart, Settled(OVERCAST), Ours(Settled(OVERCAST), OVERCAST), T0 + 80s) == (Action{ Step::kRelease, OVERCAST }));
}

TEST("weather follow: apart from the host, only a weather we forced is let go, once")
{
	auto f = SettledOnClear();
	CHECK(f.Decide(Place::kApart, Shown{}, Ours(Settled(CLEAR), CLEAR), T0 + 5s) == (Action{ Step::kRelease, CLEAR }));
	CHECK(f.Asked() == 0);
	CHECK(f.Decide(Place::kApart, Shown{}, Ours(Settled(CLEAR)), T0 + 6s) == Action{});
	// Something else forced its own weather meanwhile (a quest of ours, the console): it stays.
	auto g = SettledOnClear();
	CHECK(g.Decide(Place::kApart, Settled(CLEAR), Ours(Settled(QUEST), QUEST), T0 + 5s) == Action{});
	CHECK(g.Asked() == 0);
	// Never following: nothing to let go.
	Follower h;
	CHECK(h.Decide(Place::kApart, Settled(CLEAR), Ours(Settled(QUEST), QUEST), T0) == Action{});
}

TEST("weather follow: the weather's time moves with the clock, so a clock moved on doesn't run it out")
{
	using WeatherFollow::WeatherTimeMoved;
	const auto near = [](float a_a, float a_b) { return std::fabs(a_a - a_b) < 1e-4f; };
	CHECK(near(WeatherTimeMoved(10.0f, 12.0f, 15.0f), 13.0f));    // three hours on
	CHECK(near(WeatherTimeMoved(10.0f, 12.0f, 11.5f), 9.5f));     // half an hour back
	CHECK(near(WeatherTimeMoved(22.0f, 23.0f, 23.99f), 22.99f));  // up to midnight
	CHECK(near(WeatherTimeMoved(23.0f, 1.0f, 5.0f), 3.0f));       // across midnight: wrapped
	CHECK(near(WeatherTimeMoved(1.0f, 12.0f, 3.0f), 16.0f));      // back across: wrapped
	CHECK(near(WeatherTimeMoved(10.0f, 12.0f, std::nanf("")), 10.0f));  // no number: as it was
}

TEST("weather follow: a save never holds our lock: unforced for it, forced again after only while still ours")
{
	using WeatherFollow::ForceAfterSave;
	using WeatherFollow::UnforceForSave;
	CHECK(UnforceForSave(CLEAR, CLEAR) == CLEAR);
	CHECK(UnforceForSave(0, QUEST) == 0);      // not following: a forced weather is our game's own, saved as it is
	CHECK(UnforceForSave(CLEAR, QUEST) == 0);  // something else forced its own: not ours to touch
	CHECK(UnforceForSave(CLEAR, 0) == 0);      // ours isn't forced now (the game let it go): nothing to do
	// After the save.
	CHECK(ForceAfterSave(CLEAR, CLEAR, 0));
	CHECK(!ForceAfterSave(0, CLEAR, 0));          // nothing was unforced
	CHECK(!ForceAfterSave(CLEAR, 0, 0));          // the session ended meanwhile
	CHECK(!ForceAfterSave(CLEAR, OVERCAST, 0));   // the host's changed meanwhile: the next look makes the change
	CHECK(!ForceAfterSave(CLEAR, CLEAR, QUEST));  // something else forced a weather meanwhile
}

TEST("weather follow: a loaded save's lock of ours goes unless the session wants that very weather")
{
	using WeatherFollow::Loaded;
	using WeatherFollow::LoadedLock;
	// No record (every save BeforeSave unforced, and every save of a build before this one): its forced weather is its own.
	CHECK(LoadedLock(0, QUEST, Place::kApart, 0) == Loaded::kNone);
	CHECK(LoadedLock(0, CLEAR, Place::kWith, CLEAR) == Loaded::kNone);
	// The record names another weather than the one forced: not ours.
	CHECK(LoadedLock(CLEAR, QUEST, Place::kApart, 0) == Loaded::kNone);
	CHECK(LoadedLock(CLEAR, 0, Place::kApart, 0) == Loaded::kNone);
	// Ours: loaded alone, inside, or in another land: let go.
	CHECK(LoadedLock(CLEAR, CLEAR, Place::kApart, 0) == Loaded::kRelease);
	CHECK(LoadedLock(CLEAR, CLEAR, Place::kPaused, CLEAR) == Loaded::kRelease);
	// In the session, outside with the host: kept when it is the host's weather, else let go (the host's comes at once).
	CHECK(LoadedLock(CLEAR, CLEAR, Place::kWith, CLEAR) == Loaded::kKeep);
	CHECK(LoadedLock(CLEAR, CLEAR, Place::kWith, RADSTORM) == Loaded::kRelease);
}

TEST("weather follow: a lock kept through a load is held on, not set again")
{
	auto f = SettledOnClear();
	f.Fresh();
	CHECK(f.Decide(Place::kWith, Settled(CLEAR), Ours(Settled(CLEAR), CLEAR), T0 + 10s) == (Action{ Step::kHold, CLEAR }));
}
TEST("weather follow: arriving at exactly halfway through the host's change takes its new weather")
{
	Follower f;
	CHECK(f.Decide(Place::kWith, Changing(RADSTORM, CLEAR, 0.5f), Ours(Settled(OVERCAST)), T0) == (Action{ Step::kSnap, RADSTORM }));
	Follower under;
	CHECK(under.Decide(Place::kWith, Changing(RADSTORM, CLEAR, 0.49f), Ours(Settled(OVERCAST)), T0) == (Action{ Step::kSnap, CLEAR, RADSTORM }));
}

TEST("weather follow: a host's change with no outgoing weather is taken at once, arriving or not")
{
	// A sky with no weather before (a fresh game's first) reports no outgoing one: nothing to change from.
	Follower arriving;
	CHECK(arriving.Decide(Place::kWith, Changing(RADSTORM, 0, 0.3f), Ours(Settled(CLEAR)), T0) == (Action{ Step::kSnap, RADSTORM }));
	auto f = SettledOnClear();
	CHECK(f.Decide(Place::kWith, Changing(RADSTORM, 0, 0.3f), Ours(Settled(CLEAR), CLEAR), T0 + 5s) == (Action{ Step::kSnap, RADSTORM }));
	// An outgoing weather the same as the new one is no change either.
	auto g = SettledOnClear();
	CHECK(g.Decide(Place::kWith, Changing(RADSTORM, RADSTORM, 0.3f), Ours(Settled(CLEAR), CLEAR), T0 + 5s) == (Action{ Step::kSnap, RADSTORM }));
}

TEST("weather follow: out of the host's weather region ours is let go, and walking back in changes to the host's slowly")
{
	auto f = SettledOnClear();
	// Out of the host's region: our forced clear goes, our region's weather runs.
	CHECK(f.Decide(Place::kOutOfRange, Settled(CLEAR), Ours(Settled(CLEAR), CLEAR), T0 + 10s) == (Action{ Step::kRelease, CLEAR }));
	CHECK(f.Asked() == 0);
	// Our region's storm: left alone, however long.
	CHECK(f.Decide(Place::kOutOfRange, Settled(CLEAR), Ours(Settled(RADSTORM)), T0 + 20s) == Action{});
	CHECK(f.Decide(Place::kOutOfRange, Settled(CLEAR), Ours(Settled(RADSTORM)), T0 + 600s) == Action{});
	// Back in: a change to the host's, as at any region's edge, not at once.
	CHECK(f.Decide(Place::kWith, Settled(CLEAR), Ours(Settled(RADSTORM)), T0 + 601s) == (Action{ Step::kChange, CLEAR }));
	CHECK(f.Decide(Place::kWith, Settled(CLEAR), Ours(Changing(CLEAR, RADSTORM, 0.2f), CLEAR), T0 + 602s) == Action{});
	CHECK(f.Decide(Place::kWith, Settled(CLEAR), Ours(Settled(CLEAR), CLEAR), T0 + 700s) == (Action{ Step::kHold, CLEAR }));
}

TEST("weather follow: joining or loading out of the host's region, walking in later is still a slow change")
{
	Follower f;  // fresh, as on a join
	CHECK(f.Decide(Place::kOutOfRange, Settled(CLEAR), Ours(Settled(RADSTORM)), T0) == Action{});
	CHECK(f.Decide(Place::kWith, Settled(CLEAR), Ours(Settled(RADSTORM)), T0 + 30s) == (Action{ Step::kChange, CLEAR }));
	// But a load (or a trip through another land) in between makes it arriving again: at once.
	Follower g;
	CHECK(g.Decide(Place::kOutOfRange, Settled(CLEAR), Ours(Settled(RADSTORM)), T0) == Action{});
	g.Fresh();
	CHECK(g.Decide(Place::kWith, Settled(CLEAR), Ours(Settled(RADSTORM)), T0 + 30s) == (Action{ Step::kSnap, CLEAR }));
}

TEST("weather follow: out of the host's region a weather something else forced stays")
{
	auto f = SettledOnClear();
	CHECK(f.Decide(Place::kOutOfRange, Settled(CLEAR), Ours(Settled(QUEST), QUEST), T0 + 10s) == Action{});
	CHECK(f.Asked() == 0);
}

TEST("weather follow: the session's end forgets our weather for the caller to let go")
{
	auto f = SettledOnClear();
	CHECK(f.Forget() == CLEAR);
	CHECK(f.Asked() == 0);
	CHECK(f.Forget() == 0);
	// Next session: arriving again.
	CHECK(f.Decide(Place::kWith, Settled(OVERCAST), Ours(Settled(CLEAR)), T0 + 1h) == (Action{ Step::kSnap, OVERCAST }));
}

TEST("weather region: an override region first, then a strictly higher priority; a tie keeps the first listed")
{
	using WeatherFollow::RegionCandidate;
	using WeatherFollow::WeatherRegion;
	using List = std::vector<RegionCandidate>;
	CHECK(WeatherRegion(List{}) == 0);
	CHECK(WeatherRegion(List{ { 0, 90, true } }) == 0);
	CHECK(WeatherRegion(List{ { 0x100, 50, false } }) == 0x100);
	// Priority: the higher, wherever it is listed.
	CHECK(WeatherRegion(List{ { 0x100, 50, false }, { 0x200, 60, false } }) == 0x200);
	CHECK(WeatherRegion(List{ { 0x200, 60, false }, { 0x100, 50, false } }) == 0x200);
	// An override region over any that isn't, whatever their priorities, either way round.
	CHECK(WeatherRegion(List{ { 0x100, 90, false }, { 0x200, 10, true } }) == 0x200);
	CHECK(WeatherRegion(List{ { 0x200, 10, true }, { 0x100, 90, false } }) == 0x200);
	// Between override regions, the priority again.
	CHECK(WeatherRegion(List{ { 0x100, 10, true }, { 0x200, 20, true }, { 0x300, 90, false } }) == 0x200);
	// A tie keeps the one listed first, not the lowest form id.
	CHECK(WeatherRegion(List{ { 0x300, 50, false }, { 0x100, 50, false } }) == 0x300);
	CHECK(WeatherRegion(List{ { 0x100, 50, false }, { 0x300, 50, false } }) == 0x100);
	CHECK(WeatherRegion(List{ { 0x300, 50, true }, { 0x100, 50, true }, { 0x200, 40, true } }) == 0x300);
	// A later tie doesn't displace a better one taken in between.
	CHECK(WeatherRegion(List{ { 0x100, 50, false }, { 0x200, 70, false }, { 0x300, 70, false }, { 0x400, 50, false } }) == 0x200);
	// Priority 0 still counts (the first region with weather data is taken before any comparison).
	CHECK(WeatherRegion(List{ { 0x500, 0, false } }) == 0x500);
}

TEST("weather range: same region in, another out; a move holds EDGE_HOLD first")
{
	WeatherFollow::Range r;
	const auto far = 100.0f * WeatherFollow::CELL_UNITS;
	// The first answer at once.
	CHECK(r.Update(0x100, 0x200, 0.0f, T0) == false);  // regions decide over distance
	CHECK(r.Update(0x100, 0x100, 0.0f, T0 + 1s) == false);
	CHECK(r.Update(0x100, 0x100, far, T0 + 3s) == false);
	CHECK(r.Update(0x100, 0x100, far, T0 + 6s) == true);  // held 5 s
	// Along the edge: out for a moment, back in, never switched.
	CHECK(r.Update(0x200, 0x100, far, T0 + 7s) == true);
	CHECK(r.Update(0x100, 0x100, far, T0 + 10s) == true);
	CHECK(r.Update(0x200, 0x100, far, T0 + 13s) == true);
	CHECK(r.Update(0x200, 0x100, far, T0 + 17s) == true);
	CHECK(r.Update(0x200, 0x100, far, T0 + 18s) == false);
	// Forgotten (a load): the next answer at once.
	r.Forget();
	CHECK(r.Update(0x100, 0x100, far, T0 + 19s) == true);
}

TEST("weather range: with no region on a side, by distance, entered within 3 cells and left past 4")
{
	using WeatherFollow::CELL_UNITS;
	WeatherFollow::Range r;
	CHECK(r.Update(0, 0x100, 3.5f * CELL_UNITS, T0) == false);
	CHECK(r.Update(0x100, 0, 2.9f * CELL_UNITS, T0 + 1s) == false);
	CHECK(r.Update(0x100, 0, 2.9f * CELL_UNITS, T0 + 6s) == true);
	// Between 3 and 4 cells: still in.
	CHECK(r.Update(0, 0, 3.9f * CELL_UNITS, T0 + 20s) == true);
	CHECK(r.Update(0, 0, 3.9f * CELL_UNITS, T0 + 40s) == true);
	// Past 4, held: out; back to 3.5, still out.
	CHECK(r.Update(0, 0, 4.1f * CELL_UNITS, T0 + 41s) == true);
	CHECK(r.Update(0, 0, 4.1f * CELL_UNITS, T0 + 46s) == false);
	CHECK(r.Update(0, 0, 3.5f * CELL_UNITS, T0 + 60s) == false);
	CHECK(r.Update(0, 0, 3.5f * CELL_UNITS, T0 + 70s) == false);
	// No number at all: out.
	WeatherFollow::Range n;
	CHECK(n.Update(0, 0, std::nanf(""), T0) == false);
	CHECK(n.Update(0, 0, std::numeric_limits<float>::infinity(), T0) == false);
}

TEST("weather region walk: a list is walked in order until a node or its item is null")
{
	using Node = WeatherFollow::ListNode<const int*>;
	const int one = 1, two = 2, three = 3;
	const Node tail{ &three, nullptr };
	const Node gap{ nullptr, &tail };
	const Node second{ &two, &gap };
	const Node head{ &one, &second };
	std::vector<int> seen;
	CHECK(WeatherFollow::AnyListed(&head, [&](const int* a_item) { seen.push_back(*a_item); return false; }) == false);
	CHECK((seen == std::vector<int>{ 1, 2 }));  // stops at the null item, as the game does
	seen.clear();
	CHECK(WeatherFollow::AnyListed(&head, [&](const int* a_item) { seen.push_back(*a_item); return *a_item == 1; }) == true);
	CHECK((seen == std::vector<int>{ 1 }));  // stops at the first that holds
	const Node empty{ nullptr, nullptr };
	CHECK(WeatherFollow::AnyListed(&empty, [](const int*) { return true; }) == false);
	CHECK(WeatherFollow::AnyListed<const int*>(nullptr, [](const int*) { return true; }) == false);
}

namespace
{
	struct TestRegion : WeatherFollow::RegionEntry
	{
		bool          holds = true;
		bool          weather = true;
		std::uint8_t  priority = 50;
		bool          override = false;
	};

	TestRegion Region(std::uint32_t a_id, std::uint8_t a_priority = 50, bool a_override = false)
	{
		TestRegion r;
		r.id = a_id;
		r.worldspace = 0x3C;
		r.hasArea = true;
		r.priority = a_priority;
		r.override = a_override;
		return r;
	}

	std::uint32_t Pick(const std::vector<TestRegion>& a_regions, std::vector<std::uint32_t>* a_asked = nullptr)
	{
		return WeatherFollow::PickRegion(
			a_regions, 0x3C,
			[&](const TestRegion& a_r) {
				if (a_asked) {
					a_asked->push_back(a_r.id);
				}
				return a_r.holds;
			},
			[](const TestRegion& a_r) -> std::optional<WeatherFollow::RegionCandidate> {
				if (!a_r.weather) {
					return std::nullopt;
				}
				return WeatherFollow::RegionCandidate{ 0, a_r.priority, a_r.override };
			});
	}
}

TEST("weather region walk: deleted, another worldspace's, no area, not holding us, no weather data: not counted")
{
	CHECK(Pick({}) == 0);
	CHECK(Pick({ Region(0x100) }) == 0x100);

	auto deleted = Region(0x200, 90);
	deleted.deleted = true;
	auto elsewhere = Region(0x300, 90);
	elsewhere.worldspace = 0x99;
	auto noArea = Region(0x400, 90);
	noArea.hasArea = false;
	auto notHere = Region(0x500, 90);
	notHere.holds = false;
	auto noWeather = Region(0x600, 90);
	noWeather.weather = false;
	std::vector<std::uint32_t> asked;
	CHECK(Pick({ Region(0x100, 10), deleted, elsewhere, noArea, notHere, noWeather }, &asked) == 0x100);
	// The area is tested only for regions past the skips, as the game's pick does.
	CHECK((asked == std::vector<std::uint32_t>{ 0x100, 0x500, 0x600 }));

	// A region of no worldspace counts in any.
	auto anywhere = Region(0x700, 90);
	anywhere.worldspace = 0;
	CHECK(Pick({ Region(0x100, 10), anywhere }) == 0x700);
	// None counted: none.
	CHECK(Pick({ deleted, elsewhere, noArea, notHere, noWeather }) == 0);
}

TEST("weather region walk: ranked in the list's order, a tie keeping the first counted")
{
	auto notHere = Region(0x100, 90);
	notHere.holds = false;
	CHECK(Pick({ notHere, Region(0x300), Region(0x200) }) == 0x300);
	CHECK(Pick({ Region(0x200), Region(0x300) }) == 0x200);
	CHECK(Pick({ Region(0x200), Region(0x300, 60) }) == 0x300);
	CHECK(Pick({ Region(0x200, 90), Region(0x300, 10, true) }) == 0x300);
}

TEST("weather region memory: the game's stored pick is kept for its cell when a forced weather clears it")
{
	WeatherFollow::RegionMemory m;
	int picks = 0;
	const auto pickHere = [&](std::uint32_t a_region) {
		return [&picks, a_region] {
			++picks;
			return a_region;
		};
	};
	// The plugin's start: no way in seen, so a none read is unknown and the pick is made where we stand.
	CHECK(m.Region(0xC0, 0, pickHere(0xB)) == 0xB);
	CHECK(picks == 1);
	// The game's pick, read while it holds it.
	CHECK(m.Region(0xC1, 0xA, pickHere(0xB)) == 0xA);
	CHECK(picks == 1);
	// Our snap forced a weather, clearing it: the same cell keeps the game's pick, not the one at our position.
	CHECK(m.Region(0xC1, 0, pickHere(0xB)) == 0xA);
	CHECK(picks == 1);
	// Another cell: what was kept was the last cell's. The game's new pick...
	CHECK(m.Region(0xC2, 0xD, pickHere(0xB)) == 0xD);
	// ...or none: the cell was entered outside every weather region's area. That is the game's pick for the whole cell,
	// even where we stand in an area later (the pick where we stand would find one): not asked.
	CHECK(m.Region(0xC3, 0, pickHere(0xB)) == 0);
	CHECK(m.Region(0xC3, 0, pickHere(0xB)) == 0);
	CHECK(picks == 1);
	// A new stored pick in the same cell replaces the kept one, and is kept when cleared.
	CHECK(m.Region(0xC3, 0xE, pickHere(0xB)) == 0xE);
	CHECK(m.Region(0xC3, 0, pickHere(0xB)) == 0xE);
	// Inside, or a load: nothing kept, even back in the same cell, and the game picks again on the way back out, none or not.
	m.Forget(true);
	CHECK(m.Region(0xC3, 0, pickHere(0xB)) == 0);
	m.Forget(true);
	CHECK(m.Region(0xC3, 0xA, pickHere(0xB)) == 0xA);
	CHECK(picks == 1);
	// The session's end: the next first read may follow a weather forced earlier in this cell, so a none is unknown again
	// until the game's pick is read or we change cells.
	m.Forget(false);
	CHECK(m.Region(0xC3, 0, pickHere(0xB)) == 0xB);
	CHECK(picks == 2);
	CHECK(m.Region(0xC3, 0xF, pickHere(0xB)) == 0xF);
	CHECK(m.Region(0xC3, 0, pickHere(0xB)) == 0xF);
	m.Forget(false);
	CHECK(m.Region(0xC3, 0, pickHere(0xB)) == 0xB);
	CHECK(m.Region(0xC4, 0, pickHere(0xB)) == 0);
	CHECK(picks == 3);
}
