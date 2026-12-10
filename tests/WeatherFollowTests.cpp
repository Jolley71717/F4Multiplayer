// How a follower's sky takes the host's weather (src/game/WeatherFollow.h): at once on arriving or when its own game went
// its own way, by the same transition when the host's game changes weather, forced over its region's while it follows,
// and let go only where its own weather belongs.

#include "Test.h"

#include "game/WeatherFollow.h"

#include <cmath>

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

TEST("weather follow: arriving partway through the host's change, from its nearer end and the rest the same way")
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
