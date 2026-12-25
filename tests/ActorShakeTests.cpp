// What shakes a watched quest's actor (src/game/ActorShake.h): Ada thrown about at Automatron's campsite. Each candidate
// is played at 60 frames a second and must be named as itself, and an ordinary fight must be named steady.

#include "Test.h"

#include "game/ActorShake.h"

#include <functional>
#include <limits>
#include <vector>

namespace
{
	using namespace std::chrono_literals;
	using ActorShake::Book;
	using ActorShake::Kind;
	using ActorShake::Report;
	using ActorShake::Sample;

	constexpr std::uint32_t ADA = 0x0100FF12;
	constexpr auto          FRAME = 16ms;

	Sample Standing()
	{
		return { .place = { 100.0f, 200.0f, 50.0f }, .body = { 100.0f, 200.0f, 110.0f }, .root = 1, .runner = 1 };
	}

	// a_frames frames of what a_at gives for each, the reports.
	std::vector<Report> Play(Book& a_book, int a_frames, ActorShake::Clock::time_point& a_now, const std::function<Sample(int)>& a_at)
	{
		std::vector<Report> out;
		for (int i = 0; i < a_frames; ++i) {
			if (const auto report = a_book.Frame(ADA, a_at(i), a_now)) {
				out.push_back(*report);
			}
			a_now += FRAME;
		}
		return out;
	}

	Kind First(const std::function<Sample(int)>& a_at)
	{
		Book                          book;
		ActorShake::Clock::time_point now{};
		const auto                    reports = Play(book, 200, now, a_at);
		REQUIRE(reports.size() == 1);
		return reports.front().kind;
	}
}

TEST("actor shake: running, one placement, one fall and one hand-off are steady, said once")
{
	Book                          book;
	ActorShake::Clock::time_point now{};
	const auto                    reports = Play(book, 1000, now, [](int a_i) {
        auto at = Standing();
        at.place.x += static_cast<float>(a_i) * 8.0f + (a_i >= 50 ? 900.0f : 0.0f);  // 500 units a second, and one bring-over
        at.body.x = at.place.x;
        at.down = a_i >= 100;
        at.runner = a_i >= 120 ? 2u : 1u;
        at.mirrored = a_i >= 121;
        return at;
    });
	REQUIRE(reports.size() == 1);
	CHECK(reports[0].kind == Kind::kSteady);
	CHECK(reports[0].counts.jumps == 1);
	CHECK(reports[0].counts.knocked > 0);
}

TEST("actor shake: each source is named as itself")
{
	const auto jumping = [](int a_i) {
		auto at = Standing();
		at.place.x += a_i / 10 % 2 ? 300.0f : 0.0f;
		at.body.x = at.place.x;
		return at;
	};
	CHECK(First(jumping) == Kind::kJumps);
	CHECK(First([&](int a_i) { auto at = jumping(a_i); at.runner = a_i / 10 % 2 ? 2u : 1u; at.mirrored = at.runner == 2; return at; }) == Kind::kRunners);
	CHECK(First([&](int a_i) { auto at = jumping(a_i); at.mirrored = a_i / 10 % 2 != 0; return at; }) == Kind::kMirrors);
	CHECK(First([](int a_i) { auto at = Standing(); at.root = static_cast<std::uintptr_t>(1 + a_i / 20); return at; }) == Kind::kRebuilt);
	CHECK(First([](int a_i) { auto at = Standing(); at.knocked = a_i / 20 % 2 != 0; return at; }) == Kind::kFalls);
	CHECK(First([](int a_i) { auto at = Standing(); at.body.z += static_cast<float>(a_i) * 10.0f; return at; }) == Kind::kBodyOff);
	CHECK(First([](int a_i) { auto at = Standing(); if (a_i > 100) { at.body.y = std::numeric_limits<float>::quiet_NaN(); } return at; }) == Kind::kNotFinite);
}

TEST("actor shake: a beam of its own moves the middle of what is drawn, not its bone: only the bone is judged")
{
	// The rig, 2026-12-24: Ada's drawn middle 412 to 451 units off in up to 93 of 180 frames, she neither knocked nor jumping.
	const auto beam = [](int a_i) { auto at = Standing(); at.firing = a_i / 45 % 2 != 0; at.drawn = at.body; at.drawn.x += at.firing ? 450.0f : 0.0f; return at; };
	Book                          book;
	ActorShake::Clock::time_point now{};
	const auto                    quiet = Play(book, 200, now, beam);
	REQUIRE(quiet.size() == 1);
	CHECK(quiet[0].kind == Kind::kSteady);
	CHECK(quiet[0].counts.bodyOff == 0);
	CHECK(quiet[0].counts.farthestDrawn >= 450.0f);
	CHECK(quiet[0].counts.firing > 0);
	const auto thrown = [&](int a_i) { auto at = beam(a_i); at.body.x += at.firing ? 450.0f : 0.0f; return at; };
	CHECK(First(thrown) == Kind::kBodyOff);
	CHECK(First([&](int a_i) { auto at = thrown(a_i); at.bone = false; return at; }) == Kind::kSteady);  // no bone to go by
	CHECK(First([&](int a_i) { auto at = beam(a_i); at.bone = false; at.body.x = std::numeric_limits<float>::quiet_NaN(); return at; }) == Kind::kSteady);
}

TEST("actor shake: falls while beaten down in a fight, or within 5 s of it, are the fight's; later ones count again")
{
	const auto falling = [](int a_i) { auto at = Standing(); at.knocked = a_i / 20 % 2 != 0; return at; };
	CHECK(First(falling) == Kind::kFalls);
	CHECK(First([&](int a_i) { auto at = falling(a_i); at.down = at.beaten = a_i < 30; return at; }) == Kind::kSteady);
	Book                          book;
	ActorShake::Clock::time_point now{};
	const auto                    reports = Play(book, 800, now, [&](int a_i) { auto at = falling(a_i); at.down = at.beaten = a_i < 30; return at; });
	REQUIRE(reports.size() >= 2);
	CHECK(reports[0].kind == Kind::kSteady);
	CHECK(reports[1].kind == Kind::kFalls);  // still at it past the 5 s
}

TEST("actor shake: jumps to and fro are counted with their way and length")
{
	Book                          book;
	ActorShake::Clock::time_point now{};
	const auto                    reports = Play(book, 200, now, [](int a_i) {
        auto at = Standing();
        at.place.y += a_i / 10 % 2 ? 300.0f : 0.0f;
        at.body.y = at.place.y;
        return at;
    });
	REQUIRE(reports.size() == 1);
	CHECK(reports[0].counts.jumps >= 10);
	CHECK(reports[0].counts.back == reports[0].counts.jumps - 1);
	CHECK(reports[0].counts.longest == 300.0f);
}

TEST("actor shake: a menu or a load between two frames is no jump")
{
	Book                          book;
	ActorShake::Clock::time_point now{};
	std::vector<Report>           all;
	for (int i = 0; i < 6; ++i) {
		const auto reports = Play(book, 100, now, [&](int) { auto at = Standing(); at.place.x += static_cast<float>(i) * 2000.0f; at.body.x = at.place.x; return at; });
		all.insert(all.end(), reports.begin(), reports.end());
		now += 2s;
	}
	CHECK(all.empty());  // no window ever ran its full length
}

TEST("actor shake: one gone a while and back is said steady again")
{
	Book                          book;
	ActorShake::Clock::time_point now{};
	const auto                    steady = [](int) { return Standing(); };
	CHECK(Play(book, 600, now, steady).size() == 1);
	now += 2s;  // a menu
	CHECK(Play(book, 600, now, steady).empty());
	now += 10s;  // its cell unloaded, and back
	CHECK(Play(book, 600, now, steady).size() == 1);
}

TEST("actor shake: steady is said again after a spell of shaking, and an actor goes quiet after its lines until a load")
{
	Book                          book;
	ActorShake::Clock::time_point now{};
	const auto                    steady = [](int) { return Standing(); };
	const auto                    shaking = [](int a_i) { auto at = Standing(); at.place.x += a_i / 10 % 2 ? 300.0f : 0.0f; at.body.x = at.place.x; return at; };
	CHECK(Play(book, 600, now, steady).size() == 1);
	const auto shaken = Play(book, 380, now, shaking);
	REQUIRE(!shaken.empty());
	CHECK(shaken.back().kind == Kind::kJumps);
	const auto after = Play(book, 600, now, steady);
	REQUIRE(!after.empty());
	CHECK(after.back().kind == Kind::kSteady);
	const auto rest = Play(book, 5000, now, shaking);
	REQUIRE(!rest.empty());
	CHECK(rest.back().last);
	CHECK(Play(book, 1000, now, shaking).empty());
	book.Forget();
	CHECK(Play(book, 200, now, shaking).size() == 1);
}
