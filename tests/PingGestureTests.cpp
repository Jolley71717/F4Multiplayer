// Shared with SkyrimCoop, taken from its commit df7404fecb741ff752b7fe3290083ba57cec5ced as it is: a change to a rule here goes to both.
#include "Test.h"

#include "game/PingGestures.h"

#include <algorithm>
#include <chrono>
#include <deque>
#include <limits>
#include <optional>
#include <random>
#include <vector>

// The ping key by touch and the arrow by a name (src/game/PingGestures.h), shared by both sister projects: nothing of
// either game is used here.

using namespace std::chrono_literals;

namespace
{
	using PingGestures::Clock;
	using PingGestures::Do;
	using PingGestures::Key;
	using PingGestures::Level;
	using PingGestures::LevelOf;
	using PingGestures::Meaning;
	using PingGestures::Own;
	using PingGestures::Reading;
	using PingGestures::Rules;
	using PingGestures::Touch;

	constexpr auto  T0 = Clock::time_point{} + 100s;
	constexpr Rules RULES{ 10s, 1s };
	constexpr Touch TAP{ Meaning::kLook, false };
	constexpr Touch AGAIN{ Meaning::kEnemy, true };
	constexpr Touch HOLD{ Meaning::kGoing, false };

	std::optional<Touch> None() { return std::nullopt; }
	std::optional<Touch> Is(const Touch& a_touch) { return a_touch; }

	// A ping of ours placed by a tap at a_at.
	void Place(Own& a_own, Clock::time_point a_at)
	{
		REQUIRE(a_own.Touched(TAP, a_at, false, true) == Do::kPlace);
		CHECK(a_own.Placed(a_at) == Meaning::kLook);
	}
}

TEST("ping gestures: a tap is known on release, and says nothing before")
{
	Key key;
	CHECK(key.Down(T0) == None());
	CHECK(key.Held(T0 + 399ms) == None());
	CHECK(key.Up(T0 + 399ms) == Is(TAP));
	CHECK(key.Held(T0 + 2s) == None());
}

TEST("ping gestures: a hold is known at 400 ms while the key is down, once, and its release is nothing")
{
	Key key;
	CHECK(key.Down(T0) == None());
	CHECK(key.Held(T0 + 400ms) == Is(HOLD));
	CHECK(key.Held(T0 + 401ms) == None());
	CHECK(key.Up(T0 + 900ms) == None());
	CHECK(key.Down(T0 + 1000ms) == None());  // right after it: a new touch, no second tap
	CHECK(key.Up(T0 + 1100ms) == Is(TAP));

	CHECK(key.Down(T0 + 5s) == None());  // a long frame: the release comes before a look at the clock
	CHECK(key.Up(T0 + 5600ms) == Is(HOLD));
	// Where the game says how long it was down, that decides.
	(void)key.Down(T0 + 20s);
	CHECK(key.Up(T0 + 21s, 100ms) == Is(TAP));
	(void)key.Down(T0 + 30s);
	CHECK(key.Up(T0 + 31s, 400ms) == Is(HOLD));
}

TEST("ping gestures: a second tap within 350 ms of the first is the upgrade, as it goes down; one after that is a tap")
{
	Key key;
	(void)key.Down(T0);
	CHECK(key.Up(T0 + 100ms) == Is(TAP));
	CHECK(key.Down(T0 + 450ms) == Is(AGAIN));
	CHECK(key.Held(T0 + 1s) == None());  // held: it was the second tap all the same
	CHECK(key.Up(T0 + 1s) == None());

	(void)key.Down(T0 + 10s);
	CHECK(key.Up(T0 + 10100ms) == Is(TAP));
	CHECK(key.Down(T0 + 10451ms) == None());
	CHECK(key.Up(T0 + 10500ms) == Is(TAP));
}

TEST("ping gestures: more quick taps are the same series and do nothing; after a pause the key begins anew")
{
	Key key;
	(void)key.Down(T0);
	(void)key.Up(T0 + 50ms);
	CHECK(key.Down(T0 + 150ms) == Is(AGAIN));
	(void)key.Up(T0 + 200ms);
	for (int i = 3; i < 9; ++i) {
		CHECK(key.Down(T0 + 100ms * i) == None());
		CHECK(key.Up(T0 + 100ms * i + 50ms) == None());
	}
	(void)key.Down(T0 + 2s);
	CHECK(key.Up(T0 + 2050ms) == Is(TAP));
}

TEST("ping gestures: a key taken from us half-way comes to nothing, and a release never seen spoils no later tap")
{
	Key key;
	(void)key.Down(T0);
	key.Cancel();
	CHECK(key.Held(T0 + 1s) == None());
	CHECK(key.Up(T0 + 1s) == None());
	(void)key.Down(T0 + 1100ms);
	CHECK(key.Up(T0 + 1200ms) == Is(TAP));
	key.Cancel();  // a menu between the two taps
	(void)key.Down(T0 + 1300ms);
	CHECK(key.Up(T0 + 1400ms) == Is(TAP));

	(void)key.Down(T0 + 5s);
	(void)key.Down(T0 + 5200ms);
	CHECK(key.Up(T0 + 5300ms) == Is(TAP));
}

TEST("own ping: the second tap changes the first one's ping, whatever the crosshair is on by then, and only once")
{
	for (const bool on : { false, true }) {  // on its own mark, as it mostly is
		Own own{ RULES };
		Place(own, T0);
		CHECK(own.Touched(AGAIN, T0 + 200ms, on, true) == Do::kChange);
		CHECK(own.Shown(T0 + 200ms) == std::optional{ Meaning::kEnemy });
		CHECK(own.Touched(AGAIN, T0 + 300ms, on, true) == Do::kNothing);
		CHECK(own.Up(T0 + 9999ms));
		CHECK(!own.Up(T0 + 10s));  // no longer up for it
	}
}

TEST("own ping: a later tap on it takes it away, a tap beside it and a hold on it make a new one")
{
	Own own{ RULES };
	Place(own, T0);
	CHECK(own.Touched(TAP, T0 + 500ms, true, true) == Do::kTakeAway);
	CHECK(!own.Up(T0 + 500ms));
	CHECK(own.Touched(TAP, T0 + 900ms, true, true) == Do::kNothing);  // too soon after the one that went out
	Place(own, T0 + 1s);
	Place(own, T0 + 3s);
	CHECK(own.Touched(HOLD, T0 + 5s, true, true) == Do::kPlace);
	CHECK(own.Placed(T0 + 5s) == Meaning::kGoing);
	CHECK(own.Touched(TAP, T0 + 16s, true, true) == Do::kPlace);  // gone by itself: nothing to take away
}

TEST("own ping: a double tap whose first tap made no ping makes one that means an enemy, never changes an older one")
{
	Own own{ RULES };
	Place(own, T0);
	CHECK(own.Touched(TAP, T0 + 800ms, false, true) == Do::kNothing);  // too soon
	CHECK(own.Touched(AGAIN, T0 + 900ms, false, true) == Do::kNothing);
	CHECK(own.Shown(T0 + 900ms) == std::optional{ Meaning::kLook });
	CHECK(own.Touched(TAP, T0 + 1900ms, true, true) == Do::kTakeAway);
	CHECK(own.Touched(AGAIN, T0 + 2100ms, false, true) == Do::kPlace);
	CHECK(own.Placed(T0 + 2100ms) == Meaning::kEnemy);

	CHECK(own.Touched(TAP, T0 + 5s, false, true) == Do::kPlace);
	own.Missed();  // the sky
	CHECK(own.Touched(AGAIN, T0 + 5200ms, false, true) == Do::kPlace);
	own.Missed();
	CHECK(own.Shown(T0 + 5200ms) == std::optional{ Meaning::kEnemy });  // the one before is still up
}

TEST("own ping: a second tap while the first is still looking makes its ping an enemy's; one look at a time")
{
	Own own{ RULES };
	CHECK(own.Touched(TAP, T0, false, true) == Do::kPlace);
	CHECK(own.Looking());
	CHECK(own.Touched(AGAIN, T0 + 100ms, false, true) == Do::kNothing);
	CHECK(own.Placed(T0 + 150ms) == Meaning::kEnemy);
	CHECK(!own.Looking());

	CHECK(own.Touched(TAP, T0 + 5s, false, true) == Do::kPlace);
	CHECK(own.Touched(HOLD, T0 + 5100ms, false, true) == Do::kNothing);
	CHECK(own.Placed(T0 + 5200ms) == Meaning::kLook);
}

TEST("own ping: a tap on a friend's mark answers it and places nothing; our own mark comes first")
{
	Own own{ RULES };
	Place(own, T0);
	CHECK(own.Touched(TAP, T0 + 5s, true, true, true) == Do::kTakeAway);
	CHECK(own.Touched(TAP, T0 + 6s, false, true, true) == Do::kAnswer);
	CHECK(!own.Looking());
	CHECK(!own.Shown(T0 + 6s));
	CHECK(own.Touched(TAP, T0 + 7s, false, true, true) == Do::kAnswer);  // whether it is answered already is the caller's to know
	CHECK(own.Touched(TAP, T0 + 8s, false, false, true) == Do::kPlace);  // a server that passes on no words: a ping, as before
}

TEST("own ping: on a friend's mark a second tap and a hold ping as anywhere, and change no ping from before")
{
	Own own{ RULES };
	Place(own, T0);
	CHECK(own.Touched(TAP, T0 + 5s, false, true, true) == Do::kAnswer);
	CHECK(own.Touched(AGAIN, T0 + 5200ms, false, true, true) == Do::kPlace);  // not kChange: the ping of T0 stays as it is
	CHECK(own.Placed(T0 + 5200ms) == Meaning::kEnemy);
	CHECK(own.Touched(HOLD, T0 + 7s, false, true, true) == Do::kPlace);
	CHECK(own.Placed(T0 + 7s) == Meaning::kGoing);
}

TEST("own ping: with a server that passes on no meanings every ping is plain on our screen too, and stays up")
{
	Own own{ RULES };
	CHECK(own.Touched(HOLD, T0, false, false) == Do::kPlace);
	CHECK(own.Placed(T0) == Meaning::kLook);
	CHECK(own.Touched(TAP, T0 + 2s, true, false) == Do::kPlace);  // no taking away: said again, as before
	(void)own.Placed(T0 + 2s);
	CHECK(own.Touched(AGAIN, T0 + 2200ms, true, false) == Do::kNothing);
	CHECK(own.Shown(T0 + 2200ms) == std::optional{ Meaning::kLook });
}

// Any keys at any times, by both projects' numbers: a server that passes on so many pings passes every one of ours, and
// what our screen shows is what a friend has.
TEST("own ping: however the key is hammered, the others get every ping and see what our screen shows")
{
	struct Case
	{
		Rules           rules;
		Clock::duration every;  // the server passes on one per this, and a burst of 2
	};
	const auto seed = std::random_device{}();
	Test::Print("  seed %u\n", seed);
	std::mt19937 random{ seed };
	const auto   roll = [&](int a_from, int a_to) { return std::chrono::milliseconds{ std::uniform_int_distribution<int>{ a_from, a_to }(random) }; };
	for (const auto& one : { Case{ { 10s, 1s }, 1s }, Case{ { 15s, 800ms }, 800ms } }) {
		Key    key;
		Own    own{ one.rules };
		double tokens = 2.0;
		auto   filled = T0, now = T0, arrives = T0;
		struct There
		{
			Clock::time_point until{};
			Meaning           meaning{};
		};
		std::optional<There> there;  // the friend's screen
		int                  placed = 0, changed = 0, taken = 0;
		const auto           take = [&](const std::optional<Touch>& a_touch) {
			if (!a_touch) {
				return;
			}
			const auto what = own.Touched(*a_touch, now, roll(0, 1) == 0ms, true);
			if (what == Do::kPlace) {
				if (roll(0, 5) == 0ms) {
					own.Missed();
					return;
				}
				const auto meaning = own.Placed(now);
				arrives = (std::max)(arrives, now + roll(0, 300));  // the way there, in order
				tokens = (std::min)(2.0, tokens + std::chrono::duration<double>(arrives - filled) / std::chrono::duration<double>(one.every));
				filled = arrives;
				CHECK(tokens >= 0.999);  // the server has room for it
				tokens -= 1.0;
				there = There{ now + one.rules.lifetime, meaning };
				++placed;
			} else if (what == Do::kChange) {
				REQUIRE(there);
				there->meaning = Meaning::kEnemy;
				++changed;
			} else if (what == Do::kTakeAway) {
				there.reset();
				++taken;
			}
		};
		for (int i = 0; i < 20000; ++i) {
			take(key.Down(now));
			for (auto left = roll(20, 600); left > 0ms; left -= 16ms) {
				now += 16ms;
				take(key.Held(now));
			}
			take(key.Up(now));
			CHECK(own.Shown(now) == (there && now < there->until ? std::optional{ there->meaning } : std::nullopt));
			now += roll(20, 900);
		}
		CHECK(placed > 1000 && changed > 300 && taken > 300);
	}
}

TEST("ping meanings: one this version does not know is a plain ping; loot is only what lies about")
{
	using PingGestures::MeaningOf;
	using PingGestures::ReadingOf;
	CHECK(MeaningOf(0) == Meaning::kLook);
	CHECK(MeaningOf(1) == Meaning::kEnemy);
	CHECK(MeaningOf(2) == Meaning::kGoing);
	CHECK(MeaningOf(3) == Meaning::kLook);
	CHECK(MeaningOf(255) == Meaning::kLook);
	CHECK(ReadingOf(Meaning::kLook, true) == Reading::kLoot);
	CHECK(ReadingOf(Meaning::kLook, false) == Reading::kLook);  // a chest, a body, a wall
	CHECK(ReadingOf(Meaning::kEnemy, true) == Reading::kEnemy);
	CHECK(ReadingOf(Meaning::kGoing, true) == Reading::kGoing);
}

TEST("above or below: on at 2.5 m, off under 1.75 m, each way, and never between two places")
{
	CHECK(LevelOf(Level::kSame, 2.49f) == Level::kSame);
	CHECK(LevelOf(Level::kSame, 2.5f) == Level::kAbove);
	CHECK(LevelOf(Level::kAbove, 1.75f) == Level::kAbove);
	CHECK(LevelOf(Level::kAbove, 1.74f) == Level::kSame);
	CHECK(LevelOf(Level::kSame, -2.49f) == Level::kSame);
	CHECK(LevelOf(Level::kSame, -2.5f) == Level::kBelow);
	CHECK(LevelOf(Level::kBelow, -1.75f) == Level::kBelow);
	CHECK(LevelOf(Level::kBelow, -1.74f) == Level::kSame);
	CHECK(LevelOf(Level::kAbove, -2.0f) == Level::kSame);  // from over us to a little under us
	CHECK(LevelOf(Level::kAbove, -3.0f) == Level::kBelow);
	CHECK(LevelOf(Level::kBelow, 3.0f) == Level::kAbove);
	CHECK(LevelOf(Level::kAbove, std::nullopt) == Level::kSame);
	CHECK(LevelOf(Level::kAbove, std::numeric_limits<float>::quiet_NaN()) == Level::kSame);
	CHECK(LevelOf(Level::kBelow, -std::numeric_limits<float>::infinity()) == Level::kSame);
}
