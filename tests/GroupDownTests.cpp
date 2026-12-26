#include "Test.h"

#include "ConfigRead.h"
#include "FormTranslate.h"
#include "GroupBook.h"
#include "Protocol.h"
#include "ServerFixture.h"
#include "game/DownRules.h"
#include "game/HostRules.h"
#include "game/SafeSpot.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>
#include <limits>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <tuple>
#include <utility>
#include <vector>

// The whole group down (docs/DESIGN.md, "The whole group down"): the message, the server's book, the way back to a safe spot,
// and our own down's part of it.

using namespace std::chrono_literals;
using namespace TestServer;

namespace
{
	using Word = Protocol::GroupDown;
	using Seen = GroupBook::Seen;
	using Clock = std::chrono::steady_clock;

	constexpr std::uint32_t CELL = 0x000A0359;

	Word OfferAt(float a_lies, std::optional<float> a_spot = std::nullopt, bool a_shut = false, std::uint32_t a_cell = CELL)
	{
		Word word{ .kind = Word::kOffer, .cell = a_cell, .lies = { a_lies, 0.0f, 0.0f }, .shut = a_shut };
		if (a_spot) {
			word.spot = true;
			word.at = { *a_spot, 0.0f, 0.0f };
			word.heading = 1.0f;
		}
		return word;
	}

	Seen Down(std::uint32_t a_player, std::chrono::seconds a_left = 40s) { return { .player = a_player, .inWorld = true, .waiting = true, .left = a_left }; }
	Seen Up(std::uint32_t a_player) { return { .player = a_player, .inWorld = true }; }
	Seen Away(std::uint32_t a_player) { return { .player = a_player, .inWorld = true, .away = true }; }
	Seen Dead(std::uint32_t a_player) { return { .player = a_player, .inWorld = true, .dead = true }; }

	// Whether the book starts anybody, held for HOLD.
	std::vector<GroupBook::Start> Held(GroupBook& a_book, const std::vector<Seen>& a_players, Clock::time_point a_from = Clock::time_point{ 1000s })
	{
		CHECK(a_book.Tick(a_players, a_from).empty());
		CHECK(a_book.Tick(a_players, a_from + GroupBook::HOLD - 1ms).empty());
		return a_book.Tick(a_players, a_from + GroupBook::HOLD);
	}
}

// ---- the message ----

TEST("group down protocol: a word comes back as it went, and one that does not hold is refused")
{
	const Word word{ .kind = Word::kStart, .number = 7, .cell = 1, .worldspace = 2, .lies = { 1, 2, 3 }, .spot = true, .shut = true, .at = { 4, 5, 6 }, .heading = 0.5f };
	const auto packet = Protocol::Encode(word);
	CHECK(Protocol::PeekType(packet) == MT::kGroupDown);
	CHECK(Protocol::DecodeGroupDown(packet) == word);
	auto cut = packet;
	cut.pop_back();
	CHECK(!Protocol::DecodeGroupDown(cut));
	auto longer = packet;
	longer.push_back(0);
	CHECK(!Protocol::DecodeGroupDown(longer));
	auto kind = packet;
	kind[3] = 2;
	CHECK(!Protocol::DecodeGroupDown(kind));
	auto flags = packet;
	flags[16] = 4;
	CHECK(!Protocol::DecodeGroupDown(flags));
	for (const float bad : { std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), 1.0e12f }) {
		auto far = word;
		far.at.x = bad;
		CHECK(!Protocol::DecodeGroupDown(Protocol::Encode(far)));
		far = word;
		far.lies.z = bad;
		CHECK(!Protocol::DecodeGroupDown(Protocol::Encode(far)));
	}
	auto turned = word;
	turned.heading = std::numeric_limits<float>::quiet_NaN();
	CHECK(!Protocol::DecodeGroupDown(Protocol::Encode(turned)));
}

TEST("group down: the host's rule is on by default, goes with the others and changes as the session runs")
{
	CHECK(Protocol::SessionRules{}.groupRestart);
	Config::Settings settings;
	CHECK(HostRules::FromSettings(settings).groupRestart);
	const auto rules = HostRules::FromSettings(settings);
	CHECK(rules.groupRestart);
	CHECK(HostRules::Describe(rules).find("groupRestart=true") != std::string::npos);
	CHECK(DownRules::Rules::From(rules).groupRestart);
	settings.groupRestart = false;
	CHECK(!Protocol::SessionRules{}.WithLive(HostRules::LiveFrom(settings).rules).groupRestart);
	const auto changed = Protocol::DecodeSessionRules(Protocol::Encode(Protocol::SessionRulesChanged{ rules, true }));
	REQUIRE(changed);
	CHECK(changed->rules == rules);
	CHECK(changed->friendlyFire);
}

TEST("group down protocol: the place reaches another load order as its own, and one it lacks reads nowhere")
{
	const std::vector<std::string> guest{ "Fallout4.esm", "Shared.esp" };
	const std::vector<std::string> session{ "Fallout4.esm", "Mine.esp", "Shared.esp" };
	const FormIds::Mapper          guestEdge(guest, session);
	const auto                     read = [&](std::uint32_t a_cell) {
		const auto out = FormTranslate::Translate(Protocol::Encode(OfferAt(0.0f, 5.0f, false, a_cell)), guestEdge, FormTranslate::Way::kToLocal);
		REQUIRE(out.kind == FormTranslate::Result::Kind::kChanged);
		const auto word = Protocol::DecodeGroupDown(out.packet);
		REQUIRE(word);
		CHECK(word->at.x == 5.0f);
		return word->cell;
	};
	CHECK(read(0x02000900) == 0x01000900u);
	CHECK(read(0x01000900) == 0u);
}

// ---- who can still help ----

TEST("group down: with everybody down for three seconds each starts again, once; with one on their feet nobody does")
{
	GroupBook book;
	book.Offer(1, OfferAt(0.0f, 5000.0f));
	book.Offer(2, OfferAt(100.0f, 4000.0f));
	CHECK(Held(book, { Down(1), Up(2) }).empty());
	const auto t = Clock::time_point{ 2000s };
	const auto starts = Held(book, { Down(1), Down(2) }, t);
	REQUIRE(starts.size() == 2u);
	CHECK(starts[0].word.kind == Word::kStart);
	CHECK(starts[0].word.spot);
	CHECK(starts[0].word.at == starts[1].word.at);
	CHECK(book.Tick({ Down(1), Down(2) }, t + 60s).empty());  // told: their games' words are used up
}

TEST("group down: a start names the down each game's own word was for")
{
	GroupBook book;
	auto      one = OfferAt(0.0f, 500.0f), other = OfferAt(10.0f, 600.0f);
	one.number = 4;
	other.number = 9;
	book.Offer(1, one);
	book.Offer(2, other);
	const auto starts = Held(book, { Down(1), Down(2) });
	REQUIRE(starts.size() == 2u);
	CHECK(starts[0].word.number == 4u);
	CHECK(starts[1].word.number == 9u);
}

TEST("group down: a friend up again within the three seconds starts the wait over")
{
	GroupBook book;
	book.Offer(1, OfferAt(0.0f, 500.0f));
	book.Offer(2, OfferAt(0.0f, 500.0f));
	const auto t = Clock::time_point{ 1000s };
	CHECK(book.Tick({ Down(1), Down(2) }, t).empty());
	CHECK(book.Tick({ Down(1), Up(2) }, t + 2900ms).empty());
	CHECK(book.Tick({ Down(1), Down(2) }, t + 3s).empty());
	CHECK(book.Tick({ Down(1), Down(2) }, t + 5900ms).empty());
	CHECK(book.Tick({ Down(1), Down(2) }, t + 6s).size() == 2u);
}

TEST("group down: one who plays alone, and one whose friend is not in the world yet, die as the game has it")
{
	GroupBook book;
	book.Offer(1, OfferAt(0.0f, 500.0f));
	CHECK(Held(book, { Down(1, 1s) }).empty());
	CHECK(Held(book, { Down(1, 1s), { .player = 2, .away = true } }, Clock::time_point{ 2000s }).empty());
}

TEST("group down: the dead can't help, and don't start again; one who loads may, till the last seconds")
{
	GroupBook book;
	book.Offer(1, OfferAt(0.0f, 500.0f));
	book.Offer(2, OfferAt(0.0f, 500.0f));
	const auto dead = Held(book, { Down(1), Down(2), Dead(3) });
	REQUIRE(dead.size() == 2u);
	CHECK(dead[0].player == 1u);
	CHECK(dead[1].player == 2u);

	const auto t = Clock::time_point{ 2000s };
	book.Offer(1, OfferAt(0.0f, 500.0f));
	CHECK(Held(book, { Down(1, 30s), Away(2) }, t).empty());
	CHECK(book.Tick({ Down(1, GroupBook::LAST + 1s), Away(2) }, t + 30s).empty());
	const auto last = book.Tick({ Down(1, GroupBook::LAST), Away(2) }, t + 31s);
	REQUIRE(last.size() == 1u);
	CHECK(last[0].player == 1u);
}

TEST("group down: one who is down with no word of theirs gets up by themselves, so each one's own wait goes on")
{
	GroupBook book;
	book.Offer(1, OfferAt(0.0f, 500.0f));
	CHECK(Held(book, { Down(1), Down(2) }).empty());
	book.Offer(2, OfferAt(0.0f, 500.0f));
	book.Up(1);  // helped, gone, or in another world
	CHECK(Held(book, { Down(1), Down(2) }, Clock::time_point{ 2000s }).empty());
	book.Offer(1, OfferAt(0.0f, 500.0f));
	book.Clear();
	CHECK(Held(book, { Down(1), Down(2) }, Clock::time_point{ 3000s }).empty());
}

// ---- where ----

TEST("group down: those in one place share the spot furthest from where anybody lies; nobody leaves the place they fell in")
{
	GroupBook book;
	book.Offer(1, OfferAt(0.0f, 1000.0f));
	book.Offer(2, OfferAt(900.0f, 2500.0f));
	book.Offer(3, OfferAt(0.0f, 700.0f, false, 0x111));
	const auto starts = Held(book, { Down(1), Down(2), Down(3) });
	REQUIRE(starts.size() == 3u);
	CHECK(starts[0].word.at.x == 2500.0f);
	CHECK(starts[1].word.at.x == 2500.0f);
	CHECK(starts[2].word.at.x == 700.0f);
	CHECK(starts[0].word.cell == CELL);
	CHECK(starts[2].word.cell == 0x111u);
}

TEST("group down: one with no spot of their own takes a friend's in the same place, and none where nobody has one")
{
	GroupBook book;
	book.Offer(1, OfferAt(0.0f));
	book.Offer(2, OfferAt(50.0f, 1500.0f));
	auto starts = Held(book, { Down(1), Down(2) });
	REQUIRE(starts.size() == 2u);
	CHECK(starts[0].word.spot);
	CHECK(starts[0].word.at.x == 1500.0f);
	book.Offer(1, OfferAt(0.0f));
	book.Offer(2, OfferAt(50.0f));
	starts = Held(book, { Down(1), Down(2) }, Clock::time_point{ 2000s });
	REQUIRE(starts.size() == 2u);
	CHECK(!starts[0].word.spot);
	CHECK(!starts[1].word.spot);
	// A place the session has no name for is nobody else's.
	book.Offer(1, OfferAt(0.0f, std::nullopt, false, 0));
	book.Offer(2, OfferAt(50.0f, 1500.0f, false, 0));
	starts = Held(book, { Down(1), Down(2) }, Clock::time_point{ 3000s });
	REQUIRE(starts.size() == 2u);
	CHECK(!starts[0].word.spot);
	CHECK(starts[1].word.spot);
}

TEST("group down: a spot on the inner side of a gate that shut goes before one outside it, for both")
{
	GroupBook book;
	book.Offer(1, OfferAt(0.0f, 300.0f, true));   // shut in, a spot inside
	book.Offer(2, OfferAt(100.0f, 5000.0f));      // walked in by another way, theirs is far outside
	const auto starts = Held(book, { Down(1), Down(2) });
	REQUIRE(starts.size() == 2u);
	CHECK(starts[0].word.at.x == 300.0f);
	CHECK(starts[1].word.at.x == 300.0f);
}

TEST("group down: one shut in is never put outside; with no spot inside they get up where they lie")
{
	GroupBook book;
	book.Offer(1, OfferAt(0.0f, std::nullopt, true));
	book.Offer(2, OfferAt(100.0f, 5000.0f));
	auto starts = Held(book, { Down(1), Down(2) });
	REQUIRE(starts.size() == 2u);
	CHECK(!starts[0].word.spot);
	CHECK(starts[1].word.at.x == 5000.0f);
	// Two rooms, each shut: each their own.
	book.Offer(1, OfferAt(0.0f, 200.0f, true));
	book.Offer(2, OfferAt(20000.0f, 21000.0f, true));
	starts = Held(book, { Down(1), Down(2) }, Clock::time_point{ 2000s });
	REQUIRE(starts.size() == 2u);
	CHECK(starts[0].word.at.x == 200.0f);
	CHECK(starts[1].word.at.x == 21000.0f);
}

TEST("group down: two far apart in one worldspace each start by where they fell, never across the map")
{
	const auto outdoors = [](float a_x, std::optional<float> a_spot, bool a_shut) {
		auto word = OfferAt(a_x, a_spot, a_shut, 0);
		word.worldspace = 0x3C;
		return word;
	};
	GroupBook  book;
	auto       t = Clock::time_point{ 1000s };
	const auto both = [&](const Word& a_first, const Word& a_second) {
		book.Offer(1, a_first);
		book.Offer(2, a_second);
		t += 1000s;
		const auto starts = Held(book, { Down(1), Down(2) }, t);
		REQUIRE(starts.size() == 2u);
		return std::pair{ starts[0].word, starts[1].word };
	};
	auto [first, second] = both(outdoors(0.0f, 1000.0f, false), outdoors(150000.0f, 153000.0f, false));
	CHECK(first.at.x == 1000.0f);
	CHECK(second.at.x == 153000.0f);
	std::tie(first, second) = both(outdoors(0.0f, 1000.0f, false), outdoors(150000.0f, 150500.0f, true));
	CHECK(first.at.x == 1000.0f);
	CHECK(second.at.x == 150500.0f);
	std::tie(first, second) = both(outdoors(0.0f, std::nullopt, false), outdoors(150000.0f, 153000.0f, true));
	CHECK(!first.spot);
	CHECK(second.at.x == 153000.0f);
	std::tie(first, second) = both(outdoors(0.0f, std::nullopt, false), outdoors(150000.0f, 153000.0f, false));
	CHECK(!first.spot);
	// In a large interior as well.
	std::tie(first, second) = both(OfferAt(0.0f), OfferAt(9000.0f, 12000.0f));
	CHECK(!first.spot);
	CHECK(second.at.x == 12000.0f);
}

TEST("group down: with little of one's wait left as the last of them falls, all start at once, none after the other's death")
{
	GroupBook book;
	book.Offer(1, OfferAt(0.0f, 500.0f));
	const auto t = Clock::time_point{ 1000s };
	CHECK(book.Tick({ Down(1, 3s), Up(2) }, t).empty());
	book.Offer(2, OfferAt(0.0f, 500.0f));
	CHECK(book.Tick({ Down(1, 2s), Down(2, 45s) }, t + 1s).size() == 2u);
}

// ---- the way back ----

namespace
{
	using SafeSpot::Met;
	using SafeSpot::BODY;
	using SafeSpot::Point;

	// A corridor along x: walls and holes as they stand now, and what is not safe.
	struct World
	{
		std::vector<std::pair<float, std::uint32_t>> walls;  // at x, which reference
		std::set<int>                                holes;  // places (x / STEP) with no ground
		float                                        unsafeFrom = 1.0e9f;
		float                                        unsafeTo = -1.0e9f;
		bool                                         busy = false;
		float                                        loadedFrom = -1.0e9f;

		Met Look(const Point& a_from, const Point& a_to) const
		{
			if (busy) {
				return { Met::kLater };
			}
			if ((std::min)(a_from.x, a_to.x) < loadedFrom) {
				return { Met::kFar };
			}
			for (const auto& [x, ref] : walls) {
				if ((a_from.x < x) != (a_to.x < x)) {
					return { Met::kThing, ref };
				}
			}
			return {};
		}
		bool Ground(const Point& a_at) const { return !holes.contains(static_cast<int>(a_at.x / SafeSpot::STEP + 0.5f)); }
		bool Safe(const Point& a_at) const { return a_at.x < unsafeFrom || a_at.x > unsafeTo; }
	};

	const SafeSpot::Place HERE{ .cell = CELL };

	auto Looks(const World& a_world)
	{
		return [&a_world](const Point& a_from, const Point& a_to, float) { return a_world.Look(a_from, a_to); };
	}

	void WalkTo(SafeSpot::Way& a_way, const World& a_world, int a_from, int a_to, bool a_calm = true)
	{
		for (int i = a_from; i <= a_to; ++i) {
			const Point      at{ static_cast<float>(i) * SafeSpot::STEP, 0.0f, 0.0f };
			SafeSpot::Sample sample{ .at = at, .calm = a_calm, .ground = a_world.Ground(at) };
			CHECK(a_way.Due(HERE, at, a_calm));
			a_way.Keep(HERE, sample, BODY, Looks(a_world));
		}
	}

	SafeSpot::Found Back(const SafeSpot::Way& a_way, const World& a_world, float a_lies, const SafeSpot::Place& a_place = HERE)
	{
		return a_way.Find(
			a_place, { a_lies, 0.0f, 0.0f }, BODY, Looks(a_world), [&](const Point& a_at) { return a_world.Ground(a_at); },
			[&](const Point& a_at) { return a_world.Safe(a_at); });
	}

	int PlaceNumber(const SafeSpot::Found& a_found) { return a_found.spot ? static_cast<int>(a_found.spot->at.x / SafeSpot::STEP + 0.5f) : -1; }
}

TEST("safe spot: the newest calm place far enough from where they fell, never one of the fight")
{
	World         world;
	SafeSpot::Way way;
	WalkTo(way, world, 0, 60);
	WalkTo(way, world, 61, 70, false);
	const float lies = 70 * SafeSpot::STEP;
	const auto  found = Back(way, world, lies);
	CHECK(!found.shut);
	CHECK(PlaceNumber(found) == 38);  // 32 steps of 96 are 3072
	// A short way: the furthest calm place there is.
	SafeSpot::Way brief;
	WalkTo(brief, world, 0, 5);
	WalkTo(brief, world, 6, 8, false);
	CHECK(PlaceNumber(Back(brief, world, 8 * SafeSpot::STEP)) == 0);
}

TEST("safe spot: somebody hostile there now, or a trap, and an older place is taken")
{
	World         world;
	SafeSpot::Way way;
	WalkTo(way, world, 0, 70);
	world.unsafeFrom = 20 * SafeSpot::STEP;
	world.unsafeTo = 38 * SafeSpot::STEP;
	CHECK(PlaceNumber(Back(way, world, 70 * SafeSpot::STEP)) == 19);
	world.unsafeFrom = -1.0f;
	world.unsafeTo = 1.0e6f;
	CHECK(!Back(way, world, 70 * SafeSpot::STEP).spot);  // nowhere: they get up where they lie
}

TEST("safe spot: a gate that shut behind them is never gone back through; with no calm place inside there is no spot")
{
	World         world;
	SafeSpot::Way way;
	WalkTo(way, world, 0, 60);
	world.walls.push_back({ 50.5f * SafeSpot::STEP, 0xABC });
	auto found = Back(way, world, 60 * SafeSpot::STEP);
	CHECK(found.shut);
	CHECK(found.by == 0xABCu);
	CHECK(PlaceNumber(found) == 52);  // the furthest inside but for the one right behind the gate, which may be in it
	// They came in fighting.
	SafeSpot::Way fought;
	World         open;
	WalkTo(fought, open, 0, 50);
	WalkTo(fought, open, 51, 60, false);
	found = Back(fought, world, 60 * SafeSpot::STEP);
	CHECK(found.shut);
	CHECK(!found.spot);
}

namespace
{
	// A room entered at y = 0 through an opening in the wall x = 0, and a gate in that opening. The wall itself runs along x = 0
	// from y = 40 on.
	struct Room
	{
		bool gate = false;
		bool wall = true;

		Met operator()(const Point& a_from, const Point& a_to, float) const
		{
			if ((a_from.x < 0.0f) == (a_to.x < 0.0f)) {
				return {};
			}
			const float y = a_from.y + (a_to.y - a_from.y) * (0.0f - a_from.x) / (a_to.x - a_from.x);
			if (y >= 40.0f) {
				return wall ? Met{ Met::kThing, 0x1 } : Met{};
			}
			return gate ? Met{ Met::kThing, 0x2 } : Met{};
		}
	};

	// As SafeSpots::Walk does: a look, and a place kept where one is due.
	template <class Sweep>
	void LookAt(SafeSpot::Way& a_way, const Sweep& a_look, const Point& a_at)
	{
		if (a_way.Due(HERE, a_at, true)) {
			a_way.Keep(HERE, { .at = a_at, .calm = true }, BODY, a_look);
		} else {
			a_way.Passed(HERE, a_at, BODY, a_look);
		}
	}

	template <class Sweep>
	SafeSpot::Found Back(const SafeSpot::Way& a_way, const Sweep& a_look, const Point& a_lies)
	{
		return a_way.Find(HERE, a_lies, BODY, a_look, [](const Point&) { return true; }, [](const Point&) { return true; });
	}
}

TEST("safe spot: a gate that falls right behind them, before the next place is kept, has shut all the same")
{
	Room          room;
	SafeSpot::Way way;
	for (float x = -960.0f; x <= -20.0f; x += 37.0f) {
		LookAt(way, room, { x, 0.0f, 0.0f });
	}
	room.gate = true;  // from the first look inside on
	for (float x = 17.0f; x <= 800.0f; x += 37.0f) {
		LookAt(way, room, { x, 0.0f, 0.0f });
	}
	const auto found = Back(way, room, { 800.0f, 0.0f, 0.0f });
	CHECK(found.shut);
	CHECK(found.by == 0x2u);
	REQUIRE(found.spot.has_value());
	CHECK(found.spot->at.x > 0.0f);
}

TEST("safe spot: a corner walked round shuts nothing, though the straight line of the step meets it; a gate in that opening does")
{
	Room                     room;
	SafeSpot::Way            way;
	const std::vector<Point> steps{ { -320, 100, 0 }, { -220, 100, 0 }, { -120, 100, 0 }, { -20, 100, 0 }, { -20, 60, 0 }, { -10, 20, 0 }, { 10, 20, 0 }, { 20, 60, 0 }, { 60, 100, 0 }, { 100, 140, 0 }, { 200, 140, 0 }, { 300, 140, 0 } };
	const auto               walk = [&](const std::vector<Point>& a_steps) {
		for (const auto& at : a_steps) {
			LookAt(way, room, at);
		}
	};
	walk(steps);
	auto found = Back(way, room, { 300.0f, 140.0f, 0.0f });
	CHECK(!found.shut);
	REQUIRE(found.spot.has_value());
	CHECK(found.spot->at.x == -320.0f);
	// The gate falls much later. The straight line met the wall then and meets it now.
	room.gate = true;
	found = Back(way, room, { 300.0f, 140.0f, 0.0f });
	CHECK(found.shut);
	CHECK((!found.spot || found.spot->at.x > 0.0f));
}

TEST("safe spot: one who falls at once behind the gate that fell, before a place is kept inside, is not put outside")
{
	Room          room;
	SafeSpot::Way way;
	for (float x = -960.0f; x <= -20.0f; x += 37.0f) {
		LookAt(way, room, { x, 0.0f, 0.0f });
	}
	CHECK(Back(way, room, { 15.0f, 0.0f, 0.0f }).spot.has_value());
	room.gate = true;
	const auto found = Back(way, room, { 15.0f, 0.0f, 0.0f });
	CHECK(found.shut);
	CHECK(!found.spot);
}

TEST("safe spot: with something in the step and no look in between to say how it was passed, it has shut")
{
	Room          room;
	SafeSpot::Way way;
	for (float x = -960.0f; x <= -96.0f; x += 96.0f) {
		LookAt(way, room, { x, 0.0f, 0.0f });
	}
	room.gate = true;  // while the game hung, as a place had just been kept
	for (float x = 160.0f; x <= 800.0f; x += 40.0f) {
		LookAt(way, room, { x, 0.0f, 0.0f });
	}
	const auto found = Back(way, room, { 800.0f, 0.0f, 0.0f });
	CHECK(found.shut);
	REQUIRE(found.spot.has_value());
	CHECK(found.spot->at.x > 0.0f);
	// It opens again: nothing says so of the step it shut in, and they stay inside.
	room.gate = false;
	CHECK(Back(way, room, { 800.0f, 0.0f, 0.0f }).shut);
}

TEST("safe spot: no spot right behind what shut, not even one far enough from where they fell")
{
	World         world;
	SafeSpot::Way way;
	WalkTo(way, world, 0, 40);
	world.walls.push_back({ 7.9f * SafeSpot::STEP, 0xABC });  // a hand's breadth from place 8, the newest 3000 units off
	const auto found = Back(way, world, 40 * SafeSpot::STEP);
	CHECK(found.shut);
	CHECK(PlaceNumber(found) == 9);
}

TEST("safe spot: one who walks about within a step has the loop left out, and a place kept after many looks")
{
	Room          room;
	SafeSpot::Way way;
	LookAt(way, room, {});
	for (int round = 0; round < 50; ++round) {
		for (float x = 0.0f; x <= 80.0f; x += 16.0f) {
			LookAt(way, room, { x, 0.0f, 0.0f });
		}
	}
	CHECK(way.Size() == 1u);
	for (std::size_t i = 0; i < SafeSpot::MOST_LOOKS + 6; ++i) {
		LookAt(way, room, { 10.0f * static_cast<float>(i % 8), 10.0f * static_cast<float>(i / 8), 0.0f });
	}
	CHECK(way.Size() == 2u);
}

namespace
{
	// From above: how near the line from a_from to a_to comes to a point.
	float Near(const Point& a_from, const Point& a_to, float a_x, float a_y)
	{
		const float dx = a_to.x - a_from.x, dy = a_to.y - a_from.y, square = dx * dx + dy * dy;
		const float on = square > 0.0f ? std::clamp(((a_x - a_from.x) * dx + (a_y - a_from.y) * dy) / square, 0.0f, 1.0f) : 0.0f;
		return std::hypot(a_from.x + dx * on - a_x, a_from.y + dy * on - a_y);
	}

	// A wall along x < 0, y = 0, whose end is the corner, met as the game's side does: by a ball swept along the line.
	Met Corner(const Point& a_from, const Point& a_to, float a_wide)
	{
		const auto beside = [&](const Point& a_at) { return a_at.x < 0.0f && std::abs(a_at.y) <= a_wide; };
		const bool through = (a_from.y < 0.0f) != (a_to.y < 0.0f) && a_from.x + (a_to.x - a_from.x) * (0.0f - a_from.y) / (a_to.y - a_from.y) < 0.0f;
		return through || beside(a_from) || beside(a_to) || Near(a_from, a_to, 0.0f, 0.0f) <= a_wide ? Met{ Met::kThing, 0x1 } : Met{};
	}

	// A gate of single poles along x = 0, one each a_every, as the game's own (PortGatePole01 to 06: 4 wide, 24 to 40 apart).
	struct Poles
	{
		float every = 0.0f;
		float wide = 4.0f;
		bool  up = false;

		Met operator()(const Point& a_from, const Point& a_to, float a_wide) const
		{
			for (int i = -8; up && i <= 8; ++i) {
				if (Near(a_from, a_to, 0.0f, every * static_cast<float>(i)) <= a_wide + wide / 2.0f) {
					return { .what = Met::kThing, .ref = 0x2, .moves = true };
				}
			}
			return {};
		}
	};

	// Our player along the wall, round its end at a_past and back along its other side, a_frame units a frame; the game's side
	// asks whether a place is due every a_due frames.
	SafeSpot::Found Round(float a_past, float a_frame, int a_due, float a_begin)
	{
		constexpr float PI = 3.14159265f;
		constexpr float ALONG = 500.0f;
		const float     arc = PI * a_past;
		SafeSpot::Way   way;
		Point           at;
		int             n = 0;
		for (float s = a_begin; s < 2 * ALONG + arc; s += a_frame, ++n) {
			if (s < ALONG) {
				at = { s - ALONG, a_past, 0.0f };
			} else if (s < ALONG + arc) {
				const float turn = (s - ALONG) / a_past;
				at = { a_past * std::sin(turn), a_past * std::cos(turn), 0.0f };
			} else {
				at = { ALONG + arc - s, -a_past, 0.0f };
			}
			if (n % a_due == 0 && way.Due(HERE, at, true)) {
				way.Keep(HERE, { .at = at, .calm = true }, BODY, Corner);
			} else {
				way.Passed(HERE, at, BODY, Corner);
			}
		}
		return way.Find(HERE, at, BODY, Corner, [](const Point&) { return true; }, [](const Point&) { return true; });
	}
}

TEST("safe spot: a corner taken closely at a run shuts nothing, wherever the frames fall")
{
	// 20 units from the corner, and 16, where a body of 18 rubs along it; 50 units each 100 ms: six frames.
	for (const float past : { 16.0f, 20.0f }) {
		for (float begin = 0.0f; begin < 100.0f; begin += 2.5f) {
			CHECK(!Round(past, 50.0f / 6.0f, 6, begin).shut);
			CHECK(!Round(past, 70.0f / 6.0f, 6, begin).shut);  // at a sprint
			CHECK(!Round(past, 50.0f / 3.0f, 3, begin).shut);  // at 30 frames a second
		}
	}
	// The model can say no: with a look each 100 ms alone some of these are cut.
	int cut = 0;
	for (float begin = 0.0f; begin < 100.0f; begin += 2.5f) {
		cut += Round(20.0f, 50.0f, 1, begin).shut ? 1 : 0;
	}
	CHECK(cut > 0);
}

TEST("safe spot: what only crosses the step as it is kept shuts nothing, and is said")
{
	Room          room;
	SafeSpot::Way way;
	const auto    walk = [&](float a_from, float a_to) {
		int said = 0;
		for (float x = a_from; x <= a_to; x += 12.0f) {
			const Point at{ x, 0.0f, 0.0f };
			if (way.Due(HERE, at, true)) {
				said += way.Keep(HERE, { .at = at, .calm = true }, BODY, room) == Met{ Met::kThing, 0x2 } ? 1 : 0;
			} else {
				way.Passed(HERE, at, BODY, room);
			}
		}
		return said;
	};
	CHECK(walk(-960.0f, -6.0f) == 0);
	room.gate = true;  // a blade, as the place beyond is kept
	CHECK(walk(6.0f, 150.0f) == 1);
	room.gate = false;
	CHECK(walk(162.0f, 800.0f) == 0);
	const auto found = Back(way, room, { 800.0f, 0.0f, 0.0f });
	CHECK(!found.shut);
	REQUIRE(found.spot.has_value());
	CHECK(found.spot->at.x < 0.0f);
}

TEST("safe spot: one thrown over a rail as they fell still has a way back, by the looks while they fly")
{
	// The rail stands across the straight line, its top at 90.
	const auto rail = [](const Point& a_from, const Point& a_to, float) -> Met {
		if ((a_from.x < 50.0f) == (a_to.x < 50.0f)) {
			return {};
		}
		return a_from.z + (a_to.z - a_from.z) * (50.0f - a_from.x) / (a_to.x - a_from.x) < 90.0f ? Met{ Met::kThing, 0x3 } : Met{};
	};
	const auto    yes = [](const Point&) { return true; };
	SafeSpot::Way way;
	for (float x = -960.0f; x <= 0.0f; x += 96.0f) {
		way.Keep(HERE, { .at = { x, 0.0f, 0.0f }, .calm = true }, BODY, rail);
	}
	const Point lies{ 90.0f, 0.0f, 0.0f };
	CHECK(way.Find(HERE, lies, BODY, rail, yes, yes).shut);  // with none
	for (const Point& at : { Point{ 20, 0, 60 }, Point{ 40, 0, 100 }, Point{ 60, 0, 100 }, Point{ 80, 0, 50 } }) {
		CHECK(way.Passed(HERE, at, BODY, rail));  // the search begins anew
	}
	CHECK(way.Passed(HERE, lies, BODY, rail));
	CHECK(!way.Passed(HERE, lies, BODY, rail));  // still: it goes on
	const auto found = way.Find(HERE, lies, BODY, rail, yes, yes);
	CHECK(!found.shut);
	CHECK(found.spot.has_value());
}

TEST("safe spot: a gate of poles our player can't pass is never gone back through, however far apart they stand and wherever they went")
{
	// Where our player went through, and how far they had come as it rose: long gone, or not yet at the next place.
	const auto outside = [](Poles a_poles, float a_rises) {
		int out = 0;
		for (float y = 0.0f; y < a_poles.every; y += 1.0f) {
			for (float begin = -700.0f; begin < -604.0f; begin += 12.0f) {
				SafeSpot::Way way;
				Point         at;
				a_poles.up = false;
				for (float x = begin; x < 600.0f; x += 7.0f) {
					at = { x, y, 0.0f };
					a_poles.up = x > a_rises;
					LookAt(way, a_poles, at);
				}
				const auto found = Back(way, a_poles, at);
				out += !found.shut || (found.spot && found.spot->at.x < 0.0f) ? 1 : 0;
			}
		}
		return out;
	};
	for (const float rises : { 24.0f, 60.0f, 590.0f }) {
		for (const float every : { 21.5f, 24.0f, 28.0f, 32.0f, 36.0f, 40.0f }) {
			CHECK(outside({ .every = every }, rises) == 0);
		}
		CHECK(outside({ .every = 21.9f * 1.55f, .wide = 3.8f * 1.55f }, rises) == 0);  // the Imperial portcullis, placed larger
		CHECK(outside({ .every = 23.0f * 2.45f, .wide = 9.0f * 2.45f }, rises) == 0);  // the Nordic one
	}
	// Our player can walk through this one as it stands: it shuts nothing for those who go through its middle.
	CHECK(outside({ .every = 60.0f }, 590.0f) > 0);
}

TEST("safe spot: a gate that stands already as the step through it is measured is no reason for a narrower ball")
{
	// It rose behind our player as they took the step, so each look of it was met by the gate, 32 to 40 apart.
	for (const float every : { 32.0f, 36.0f, 40.0f }) {
		for (float y = 0.0f; y < every; y += 1.0f) {
			SafeSpot::Way way;
			Poles         poles{ .every = every };
			Point         at;
			for (float x = -700.0f; x < 600.0f; x += 7.0f) {
				at = { x, y, 0.0f };
				poles.up = x > -10.0f;
				LookAt(way, poles, at);
			}
			CHECK(Back(way, poles, at).shut);
		}
	}
}

TEST("safe spot: a trigger box stops nobody, whatever it belongs to; a gate and an invisible wall do")
{
	using SafeSpot::Kind;
	using SafeSpot::Passes;
	constexpr std::uint32_t STATIC = 1, ANIM_STATIC = 2, TRIGGER = 12, TERRAIN = 13, ACTOR_ZONE = 22, GAS_TRAP = 24, INVISIBLE_WALL = 27;
	for (const auto layer : { TRIGGER, ACTOR_ZONE, GAS_TRAP }) {
		CHECK(Passes(layer, Kind::kActivator));  // a turned box: an activator, as a gate is
		CHECK(Passes(layer, Kind::kFixed));
	}
	CHECK(!Passes(ANIM_STATIC, Kind::kActivator));  // a gate, bars
	CHECK(!Passes(STATIC, Kind::kActivator));
	CHECK(!Passes(INVISIBLE_WALL, Kind::kFixed));
	CHECK(!Passes(TERRAIN, Kind::kFixed));
	CHECK(!Passes(STATIC, Kind::kShut));
	CHECK(Passes(STATIC, Kind::kOpen));
	CHECK(Passes(STATIC, Kind::kActor));
	CHECK(Passes(STATIC, Kind::kLoose));
	CHECK(!Passes(200, Kind::kActivator));  // no layer at all
	CHECK(Passes(60, Kind::kActivator, SafeSpot::TRIGGER_LAYERS | std::uint64_t{ 1 } << 60));  // one a mod's record marks
	CHECK(!Passes(60, Kind::kActivator));
}

TEST("safe spot: ground that is gone, or a move that was no walk, is no way back")
{
	World         world;
	SafeSpot::Way way;
	WalkTo(way, world, 0, 60);
	world.holes.insert(45);
	const auto bridge = Back(way, world, 60 * SafeSpot::STEP);
	CHECK(bridge.shut);
	CHECK(PlaceNumber(bridge) == 47);
	// Carried off by a script: 40 steps on in one look.
	SafeSpot::Way moved;
	World         plain;
	WalkTo(moved, plain, 0, 10);
	WalkTo(moved, plain, 50, 60);
	const auto found = Back(moved, plain, 60 * SafeSpot::STEP);
	CHECK(found.shut);
	CHECK(PlaceNumber(found) == 51);
}

TEST("safe spot: a ray the engine turned away leaves it open, and cells no longer loaded end the search, shutting nothing")
{
	World         world;
	SafeSpot::Way way;
	WalkTo(way, world, 0, 60);
	world.busy = true;
	const auto later = Back(way, world, 60 * SafeSpot::STEP);
	CHECK(later.later);
	CHECK(!later.spot);
	world.busy = false;
	world.loadedFrom = 40 * SafeSpot::STEP;
	const auto found = Back(way, world, 60 * SafeSpot::STEP);
	CHECK(!found.later);
	CHECK(!found.shut);
	CHECK(PlaceNumber(found) == 40);
}

TEST("safe spot: another place begins the way anew, and there is no spot in one they were never in")
{
	World         world;
	SafeSpot::Way way;
	WalkTo(way, world, 0, 60);
	CHECK(!Back(way, world, 0.0f, { .worldspace = 0x3C }).spot);
	way.Keep({ .worldspace = 0x3C }, { .calm = true }, BODY, Looks(world));
	CHECK(way.Size() == 1u);
	CHECK(!Back(way, world, 0.0f).spot);
	for (std::size_t i = 0; i < SafeSpot::MOST + 50; ++i) {
		way.Keep({ .worldspace = 0x3C }, { .at = { static_cast<float>(i), 0.0f, 0.0f } }, BODY, Looks(world));
	}
	CHECK(way.Size() == SafeSpot::MOST);
	way.Clear();
	CHECK(way.Size() == 0u);
}

TEST("safe spot: a place is kept each step, and at once where a fight is over")
{
	const World   world;
	SafeSpot::Way way;
	CHECK(way.Due(HERE, {}, false));
	way.Keep(HERE, { .calm = false }, BODY, Looks(world));
	CHECK(!way.Due(HERE, { 10.0f, 0.0f, 0.0f }, false));
	CHECK(way.Due(HERE, { 10.0f, 0.0f, 0.0f }, true));
	CHECK(way.Due(HERE, { SafeSpot::STEP, 0.0f, 0.0f }, false));
	way.Keep(HERE, { .calm = true }, BODY, Looks(world));
	CHECK(!way.Due(HERE, { 10.0f, 0.0f, 0.0f }, true));
}

TEST("safe spot: three new starts soon after each other, then the game's own death; a while later it begins again")
{
	SafeSpot::Starts starts;
	auto             t = Clock::time_point{ 1000s };
	for (int i = 0; i < SafeSpot::IN_A_ROW; ++i) {
		CHECK(starts.Left(t));
		starts.Began(t);
		t += 30s;
	}
	CHECK(!starts.Left(t));
	CHECK(starts.Left(t + SafeSpot::AGAIN));
	starts.Began(t + SafeSpot::AGAIN);
	CHECK(starts.Row() == 1);
	starts.Clear();
	CHECK(starts.Row() == 0);
}

// ---- our own down ----

namespace
{
	using Phase = DownRules::Self::Phase;
	constexpr auto FRAME = 50ms;

	// Our game as far as our own down asks: the engine takes a kill and stands the player up as told.
	struct Player
	{
		DownRules::Self   self;
		DownRules::Facts  facts{ .enabled = true };
		Clock::time_point now = Clock::time_point{ 1000s };
		int               kills = 0;
		int               ups = 0;

		explicit Player(bool a_rule = true) { self.SetRules({ .groupRestart = a_rule }); }

		DownRules::Step Frame()
		{
			now += FRAME;
			const auto step = self.Frame(facts, now);
			facts.essential = step.essential.value_or(facts.essential);
			if (step.kill) {
				++kills;
				facts.down = false;
				facts.dead = true;
			}
			if (step.standUp) {
				facts.down = false;
			}
			ups += step.gotUp;
			return step;
		}
		void Run(Clock::duration a_for)
		{
			for (const auto end = now + a_for; now < end;) {
				Frame();
			}
		}
		// How long until the down has ended, one way or the other; a minute for never.
		Clock::duration Ends()
		{
			const auto from = now;
			while (self.IsDown() && now - from < 60s) {
				Frame();
			}
			return now - from;
		}
		void Fall()
		{
			Run(1s);
			facts.down = true;
			Frame();
		}
		// Down with everybody else, our word with the server.
		void AllDown()
		{
			Fall();
			facts.nobodyLeft = true;
			facts.startMayCome = true;
		}
	};

	bool About(Clock::duration a_took, Clock::duration a_want) { return a_took >= a_want && a_took <= a_want + 200ms; }
}

TEST("group down, our own: with everybody down and no word from the server, the down ends after ten seconds")
{
	Player player;
	player.AllDown();
	CHECK(About(player.Ends(), DownRules::START_WAIT));
	CHECK(player.kills == 1);
	CHECK(player.self.everybodyDowns == 1);
	CHECK(player.self.startsAgain == 0);
	// The rule off, or our starts used up: as it is without the rule.
	Player off{ false };
	off.AllDown();
	CHECK(About(off.Ends(), DownRules::EVERYBODY_DOWN));
	Player used;
	used.AllDown();
	used.facts.startMayCome = false;
	CHECK(About(used.Ends(), DownRules::EVERYBODY_DOWN));
}

TEST("group down, our own: the last to fall, still tumbling as everybody else lies there, is there for the start")
{
	Player player;
	player.facts.nobodyLeft = true;  // the others are down already
	player.facts.startMayCome = true;
	player.facts.knockedOver = true;
	player.Fall();
	player.Run(3s);  // no offer goes out before they lie still
	CHECK(player.self.Now() == Phase::kDown);
	player.facts.knockedOver = false;
	player.Run(3s);  // and the server waits its own three seconds
	REQUIRE(player.self.StartAgain(player.self.downs, true, player.now));
	CHECK(player.Ends() <= 200ms);
	CHECK(player.ups == 1);
	CHECK(player.kills == 0);
	// A body that never comes to rest: over all the same.
	Player rolling;
	rolling.facts.nobodyLeft = rolling.facts.startMayCome = rolling.facts.knockedOver = true;
	rolling.Fall();
	CHECK(About(rolling.Ends(), DownRules::START_WAIT));
	CHECK(rolling.kills == 1);
}

TEST("group down, our own: the wait for a start never goes past the down's own time")
{
	Player player;
	player.Fall();
	player.Run(DownRules::BLEEDOUT_TIME - 4s);
	player.facts.nobodyLeft = player.facts.startMayCome = true;
	CHECK(player.Ends() <= 4s);
	CHECK(player.kills == 1);
	// In a menu, too: the wait stands still there, the down's own time does not.
	Player menu;
	menu.AllDown();
	menu.facts.paused = true;
	CHECK(menu.Ends() <= DownRules::BLEEDOUT_TIME);
	CHECK(menu.kills == 1);
}

TEST("group down, our own: the link lost, the host or every friend gone while we wait for a start, and the down still ends")
{
	const auto lost = [](auto&& a_change) {
		Player player;
		player.AllDown();
		player.Run(5s);
		CHECK(player.self.Now() == Phase::kDown);
		a_change(player.facts);
		const auto took = player.Ends();
		CHECK(player.kills == 1);
		CHECK(player.self.Now() == Phase::kBledOut);
		return took;
	};
	// Out of touch with the server, the others still down as last heard: no start can come, so at once.
	CHECK(lost([](auto& a_facts) { a_facts.startMayCome = false; }) <= 200ms);
	// The session gone and nobody in it: the down's own time.
	CHECK(lost([](auto& a_facts) { a_facts.enabled = a_facts.startMayCome = a_facts.nobodyLeft = false; }) <= DownRules::BLEEDOUT_TIME);
	CHECK(lost([](auto& a_facts) { a_facts.startMayCome = a_facts.nobodyLeft = false; }) <= DownRules::BLEEDOUT_TIME);
	// Stuck: a server that says nothing, and a game that thinks a start may come for ever.
	CHECK(lost([](auto&) {}) <= DownRules::START_WAIT);
}

TEST("group down, our own: the host turns the rule off, or on, while we are down: ours ends under the rules it began with")
{
	Player off;
	off.AllDown();
	off.self.SetRules({ .groupRestart = false });
	CHECK(About(off.Ends(), DownRules::START_WAIT));
	Player on{ false };
	on.AllDown();
	on.self.SetRules({ .groupRestart = true });
	CHECK(About(on.Ends(), DownRules::EVERYBODY_DOWN));
}

TEST("group down, our own: a start moves us first and gets us up once we are there, and it is no help-up")
{
	Player player;
	player.self.SetRules({ .maxRevives = 2, .groupRestart = true });
	player.AllDown();
	player.Run(3s);
	REQUIRE(player.self.StartAgain(player.self.downs, true, player.now));
	CHECK(player.self.Now() == Phase::kMoving);
	CHECK(player.self.IsDown());
	CHECK(player.self.HoldsSaves());
	CHECK(!player.self.WaitsForHelp());
	CHECK(!player.self.Revive(player.now));
	CHECK(!player.self.StartAgain(player.self.downs, true, player.now));
	player.facts.landed = false;
	player.Run(5s);
	CHECK(player.facts.down);
	CHECK(player.facts.essential);
	CHECK(player.self.Now() == Phase::kMoving);
	player.now += 40s;  // a loading screen between two frames is no time gone by
	player.Frame();
	CHECK(player.self.Now() == Phase::kMoving);
	player.facts.landed = true;
	player.facts.nobodyLeft = false;
	CHECK(player.Ends() <= 200ms);
	CHECK(player.self.Now() == Phase::kUp);
	CHECK(player.ups == 1);
	CHECK(player.kills == 0);
	CHECK(player.self.startsAgain == 1);
	CHECK(player.self.movesLost == 0);
	CHECK(player.self.revives == 0);
	CHECK(player.self.RevivesLeft(player.now) == 2);
}

TEST("group down, our own: a move that never comes leaves nobody lying, whether the friends are up or down by then")
{
	for (const bool nobody : { true, false }) {
		Player player;
		player.AllDown();
		REQUIRE(player.self.StartAgain(player.self.downs, true, player.now));
		player.facts.landed = false;
		player.facts.nobodyLeft = nobody;
		CHECK(About(player.Ends(), DownRules::MOVE_MAX));
		CHECK(player.self.Now() == Phase::kUp);
		CHECK(player.self.movesLost == 1);
		CHECK(player.kills == 0);
	}
	// The link lost on the way there: we get up all the same.
	Player player;
	player.AllDown();
	REQUIRE(player.self.StartAgain(player.self.downs, true, player.now));
	player.facts = { .essential = true, .down = true, .landed = false };
	CHECK(About(player.Ends(), DownRules::MOVE_MAX));
	CHECK(player.self.Now() == Phase::kUp);
}

TEST("group down, our own: with no spot we get up where we lie, also as the game has us up for a moment")
{
	Player player;
	player.AllDown();
	REQUIRE(player.self.StartAgain(player.self.downs, false, player.now));
	CHECK(player.self.Now() == Phase::kGettingUp);
	CHECK(player.Ends() <= 200ms);
	CHECK(player.ups == 1);
	Player shoved;
	shoved.AllDown();
	shoved.facts.down = false;  // stood up by the game, to be put down again
	shoved.Frame();
	CHECK(shoved.self.Now() == Phase::kDown);
	REQUIRE(shoved.self.StartAgain(shoved.self.downs, true, shoved.now));
	shoved.Run(1s);
	CHECK(shoved.self.Now() == Phase::kUp);
	CHECK(shoved.kills == 0);
}

TEST("group down, our own: a start that comes late changes nothing: up, helped, dead, giving up, or down anew")
{
	{
		Player up;
		up.Run(1s);
		CHECK(!up.self.StartAgain(up.self.downs, true, up.now));
		CHECK(up.self.Now() == Phase::kUp);
	}
	{
		Player helped;
		helped.AllDown();
		REQUIRE(helped.self.Revive(helped.now));
		CHECK(!helped.self.StartAgain(helped.self.downs, true, helped.now));
		CHECK(helped.Ends() <= 200ms);
		CHECK(helped.self.Now() == Phase::kUp);
		CHECK(!helped.self.StartAgain(helped.self.downs, true, helped.now));
		// Down again before it comes: it was for the last one.
		const auto last = helped.self.downs;
		helped.AllDown();
		CHECK(helped.self.downs == last + 1);
		CHECK(!helped.self.MayStartAgain(last));
		CHECK(!helped.self.StartAgain(last, true, helped.now));
		CHECK(helped.self.Now() == Phase::kDown);
		CHECK(About(helped.Ends(), DownRules::START_WAIT));
	}
	{
		Player dead;
		dead.AllDown();
		dead.Ends();
		CHECK(dead.self.Now() == Phase::kBledOut);
		CHECK(!dead.self.StartAgain(dead.self.downs, true, dead.now));
		dead.Run(5s);
		CHECK(dead.kills == 1);
		CHECK(!dead.self.Loaded(false, dead.now));
		CHECK(!dead.self.StartAgain(dead.self.downs, true, dead.now));
		CHECK(dead.self.Now() == Phase::kUp);
	}
	{
		Player leaving;
		leaving.AllDown();
		leaving.self.GiveUp();
		CHECK(!leaving.self.StartAgain(leaving.self.downs, true, leaving.now));
		leaving.Frame();
		CHECK(leaving.kills == 1);
	}
	CHECK(true);
}

TEST("group down, our own: a save, a script's kill, a load and another way up while being moved are taken as in any down")
{
	const auto moving = [] {
		Player player;
		player.AllDown();
		REQUIRE(player.self.StartAgain(player.self.downs, true, player.now));
		player.facts.landed = false;
		player.Frame();
		return player;
	};
	auto saved = moving();
	saved.facts.essential = false;  // a save took both flags off
	const auto step = saved.Frame();
	CHECK(step.essential == std::optional<bool>{ true });
	CHECK(step.stayDown == std::optional<bool>{ true });
	auto killed = moving();
	killed.facts.dead = true;
	killed.facts.down = false;
	killed.Frame();
	CHECK(killed.self.Now() == Phase::kBledOut);
	killed.Run(5s);
	CHECK(killed.kills == 0);  // dead as it is
	CHECK(!killed.facts.essential);
	auto up = moving();
	up.facts.down = false;
	CHECK(up.Frame().gotUp);
	CHECK(up.self.Now() == Phase::kUp);
	auto loaded = moving();
	CHECK(!loaded.self.Loaded(false, loaded.now));
	CHECK(loaded.self.Now() == Phase::kUp);
}

// ---- the server ----

namespace
{
	struct Session
	{
		Fixture                        f;
		std::map<PeerId, std::uint32_t> sequence;

		static Server::Options Options(bool a_rule, std::uint16_t a_bleedOut)
		{
			Server::Options options;
			options.rules.groupRestart = a_rule;
			options.rules.bleedOutSeconds = a_bleedOut;
			options.hostIdentity = 101;  // player 1's
			return options;
		}
		explicit Session(PeerId a_players, bool a_rule = true, std::uint16_t a_bleedOut = 45) :
			f(Options(a_rule, a_bleedOut))
		{
			f.HoldClock();
			f.fake->SetLocal(1);
			for (PeerId peer = 1; peer <= a_players; ++peer) {
				JoinAs(f, peer, std::format("Player {}", peer), 100 + peer);
				State(peer);
				Status(peer, 100);
			}
			Forget();
		}
		// The host turns the rule on or off as the session runs.
		void Rule(bool a_on, std::uint16_t a_bleedOut = 45)
		{
			Protocol::LiveRules rules;
			rules.rules.groupRestart = a_on;
			rules.rules.bleedOutSeconds = a_bleedOut;
			f.fake->Deliver(1, Protocol::Encode(Protocol::HostCommand{ .action = Protocol::HostAction::kSetRules, .rules = rules }));
			Settle();
		}
		void Forget()
		{
			for (const auto& [peer, last] : sequence) {
				Clear(f, { peer });
			}
		}
		void State(PeerId a_peer)
		{
			Protocol::PlayerState state;
			state.sequence = ++sequence[a_peer];
			state.cell = CELL;
			f.fake->Deliver(a_peer, Protocol::Encode(state));
		}
		void Status(PeerId a_peer, std::uint8_t a_health, bool a_downed = false, std::uint8_t a_menu = Protocol::MenuKind::kNone)
		{
			Protocol::PlayerStatus status;
			status.health = a_health;
			status.level = 5;
			status.downed = a_downed;
			status.menu = a_menu;
			f.fake->Deliver(a_peer, Protocol::Encode(status, MT::kReportStatus));
		}
		void Offer(PeerId a_peer, Word a_word)
		{
			f.fake->Deliver(a_peer, Protocol::Encode(a_word));
		}
		void Falls(PeerId a_peer, const Word& a_word)
		{
			Status(a_peer, 1, true);
			Offer(a_peer, a_word);
		}
		void Loads(PeerId a_peer, std::uint8_t a_kind)
		{
			f.fake->Deliver(a_peer, Protocol::Encode(Protocol::Loading{ 0, a_kind, sequence[a_peer] }, MT::kReportLoading));
		}
		// The server's looks over a while of its clock, a second each.
		void Pass(std::chrono::seconds a_for)
		{
			for (auto left = a_for; left > 0s; left -= 1s) {
				Settle();
				f.Advance(1s);
			}
			Settle();
		}
		void Settle()
		{
			const auto peer = sequence.begin()->first;
			for (int i = 0; i < 3; ++i) {
				Sync(f, peer);
			}
		}
		std::vector<Word> Told(PeerId a_peer) { return Decoded(Received(f, a_peer), MT::kGroupDown, Protocol::DecodeGroupDown); }
		// How many of a_players are started again.
		std::size_t Started(PeerId a_players)
		{
			std::size_t count = 0;
			for (PeerId peer = 1; peer <= a_players; ++peer) {
				count += Told(peer).size();
			}
			return count;
		}
	};
}

TEST("group down server: with two to four players all down, each hears once where to start again")
{
	for (const PeerId players : { 2, 3, 4 }) {
		Session r{ players };
		for (PeerId peer = 1; peer <= players; ++peer) {
			CHECK(r.Started(players) == 0);
			auto word = OfferAt(100.0f * static_cast<float>(peer), peer == 1 ? std::optional{ 2000.0f } : std::nullopt);
			word.number = 10u + static_cast<std::uint32_t>(peer);
			r.Falls(peer, word);
			r.Pass(peer < players ? 6s : 2s);
		}
		CHECK(r.Started(players) == 0);  // not before three seconds of it
		r.Pass(2s);
		for (PeerId peer = 1; peer <= players; ++peer) {
			const auto told = r.Told(peer);
			REQUIRE(told.size() == 1);
			CHECK((told[0] == Word{ .kind = Word::kStart, .number = 10u + static_cast<std::uint32_t>(peer), .cell = CELL, .spot = true, .at = { 2000.0f, 0.0f, 0.0f }, .heading = 1.0f }));
		}
		CHECK(r.f.Logged("everybody is down: player 1 starts again at a safe spot"));
		r.Pass(10s);
		CHECK(r.Started(players) == 0);
	}
}

TEST("group down server: not with the host's rule off, nor with a friend on their feet; one who dies can't help any more")
{
	Session off{ 2, false };
	off.Falls(1, OfferAt(0.0f, 2000.0f));
	off.Falls(2, OfferAt(0.0f, 2000.0f));
	off.Pass(20s);
	CHECK(off.Started(2) == 0);
	Session r{ 2 };
	r.Falls(1, OfferAt(0.0f, 2000.0f));
	r.Pass(20s);
	CHECK(r.Started(2) == 0);
	r.Status(2, 0);
	r.Pass(4s);
	CHECK(r.Told(1).size() == 1);
	CHECK(r.Told(2).empty());
}

TEST("group down server: an offer that comes before the word that they are down counts, and one from before a get-up does not")
{
	Session r{ 2 };
	r.Offer(1, OfferAt(0.0f, 500.0f));
	r.Status(1, 1, true);
	r.Falls(2, OfferAt(0.0f, 500.0f));
	r.Pass(4s);
	CHECK(r.Started(2) == 2);
	// Again; player 1 is helped, and falls once more without a word yet.
	Session again{ 2 };
	again.Falls(1, OfferAt(0.0f, 500.0f));
	again.Status(1, 30);
	again.Status(1, 1, true);
	again.Falls(2, OfferAt(0.0f, 500.0f));
	again.Pass(10s);
	CHECK(again.Started(2) == 0);
	again.Offer(1, OfferAt(0.0f, 500.0f));
	again.Pass(4s);
	CHECK(again.Started(2) == 2);
}

TEST("group down server: a friend who loads or is in a menu is waited for till five seconds are left, by the down's own time")
{
	const auto waits = [](auto&& a_away, std::uint16_t a_bleedOut) {
		Session r{ 2, true, a_bleedOut };
		a_away(r);
		r.Falls(1, OfferAt(0.0f, 500.0f));
		r.Pass(std::chrono::seconds{ a_bleedOut } - 7s);
		CHECK(r.Started(2) == 0);
		r.Pass(3s);
		CHECK(r.Told(1).size() == 1);
		CHECK(r.Told(2).empty());
	};
	for (const auto bleedOut : { std::uint16_t{ 20 }, std::uint16_t{ 45 } }) {
		waits([](Session& a_r) { a_r.Loads(2, Protocol::LoadingKind::kDoor); }, bleedOut);
		waits([](Session& a_r) { a_r.Status(2, 80, false, Protocol::MenuKind::kPipboy); }, bleedOut);
		// Dead, and their save loads: they may come back.
		waits([](Session& a_r) { a_r.Status(2, 0); a_r.Loads(2, Protocol::LoadingKind::kSaveLoad); }, bleedOut);
		// ... also once they are back, with no word on their health yet: the old one was the dead one's.
		waits([](Session& a_r) { a_r.Status(2, 0); a_r.Loads(2, Protocol::LoadingKind::kSaveLoad); a_r.State(2); }, bleedOut);
	}
	// Back and up: they can help.
	Session r{ 2 };
	r.Status(2, 0);
	r.Loads(2, Protocol::LoadingKind::kSaveLoad);
	r.State(2);
	r.Status(2, 90);
	r.Falls(1, OfferAt(0.0f, 500.0f));
	r.Pass(44s);
	CHECK(r.Started(2) == 0);
}

TEST("group down server: who leaves, loads or restarts takes their word with them, and the one left behind is told nothing alone")
{
	Session gone{ 3 };
	for (const PeerId peer : { 1, 2, 3 }) {
		gone.Falls(peer, OfferAt(0.0f, 500.0f));
	}
	gone.f.fake->Drop(3);
	gone.sequence.erase(3);
	gone.Pass(4s);
	CHECK(gone.Started(2) == 2);
	// Two, and one leaves: alone, each game ends its own down.
	Session alone{ 2 };
	alone.Falls(1, OfferAt(0.0f, 500.0f));
	alone.Falls(2, OfferAt(0.0f, 500.0f));
	alone.f.fake->Drop(2);
	alone.sequence.erase(2);
	alone.Pass(45s);
	CHECK(alone.Told(1).empty());
	// One loads a save as they lie there, and falls anew with no word of a spot: theirs of before is gone.
	Session loads{ 2 };
	loads.Falls(1, OfferAt(0.0f, 500.0f));
	loads.Falls(2, OfferAt(0.0f, 500.0f));
	loads.Loads(2, Protocol::LoadingKind::kSaveLoad);
	loads.State(2);
	loads.Status(2, 1, true);
	loads.Pass(10s);
	CHECK(loads.Started(2) == 0);
	// Their game restarted.
	Session again{ 2 };
	again.Falls(1, OfferAt(0.0f, 500.0f));
	again.Falls(2, OfferAt(0.0f, 500.0f));
	again.f.fake->Deliver(2, Protocol::Encode(Fixture::MakeHello("Player 2", 102)));
	again.Pass(10s);
	CHECK(again.Started(2) == 0);
}

TEST("group down server: the rule turned off as they lie there starts nobody, and turned on it holds from the next down")
{
	Session r{ 2 };
	r.Falls(1, OfferAt(0.0f, 500.0f));
	r.Falls(2, OfferAt(0.0f, 500.0f));
	r.Pass(1s);
	r.Rule(false);
	r.Pass(5s);
	CHECK(r.Started(2) == 0);
	r.Rule(true);  // the words of before are gone with it
	r.Pass(5s);
	CHECK(r.Started(2) == 0);
	for (const PeerId peer : { 1, 2 }) {
		r.Status(peer, 80);
		r.Falls(peer, OfferAt(0.0f, 500.0f));
	}
	r.Pass(4s);
	CHECK(r.Started(2) == 2);
}

TEST("group down server: a down's time is the one it began with, whatever the host changes meanwhile")
{
	Session r{ 2 };
	r.Loads(2, Protocol::LoadingKind::kDoor);
	r.Falls(1, OfferAt(0.0f, 500.0f));
	r.Pass(1s);
	r.Rule(true, 600);
	r.Pass(36s);
	CHECK(r.Started(2) == 0);
	r.Pass(5s);
	CHECK(r.Told(1).size() == 1);
}

TEST("group down server: a start said by a game is no offer")
{
	Session r{ 2 };
	r.Falls(1, OfferAt(0.0f, 500.0f));
	auto start = OfferAt(0.0f, 500.0f);
	start.kind = Word::kStart;
	r.Falls(2, start);
	r.Pass(10s);
	CHECK(r.Started(2) == 0);
	r.Offer(2, OfferAt(0.0f, 500.0f));
	r.Pass(4s);
	CHECK(r.Started(2) == 2);
}

// ---- both sides ----

TEST("group down: whatever the server says or doesn't, and whenever it comes, every down ends")
{
	std::mt19937 random{ 7 };
	std::size_t  started = 0, bledOut = 0, refused = 0;
	for (int run = 0; run < 4000; ++run) {
		Player player{ run % 5 != 0 };
		player.AllDown();
		const auto from = player.now;
		// Any of these at any moment: a start (for this down or another, with a move or none), the link lost, a friend up and
		// down again, a menu, a landing.
		while (player.self.IsDown() && player.now - from < 120s) {
			switch (random() % 200) {
			case 0:
				{
					const auto number = player.self.downs - random() % 2;
					const bool may = player.self.MayStartAgain(number);
					const bool moved = random() % 2 == 0;
					const bool taken = player.self.StartAgain(number, moved, player.now);
					CHECK(taken == may);
					player.facts.landed = !(taken && moved);
					started += taken;
					refused += !taken;
					break;
				}
			case 1:
				player.facts.startMayCome = !player.facts.startMayCome;
				break;
			case 2:
				player.facts.nobodyLeft = !player.facts.nobodyLeft;
				break;
			case 3:
				player.facts.enabled = !player.facts.enabled;
				break;
			case 4:
				player.facts.landed = true;
				break;
			default:
				break;
			}
			player.Frame();
		}
		if (player.self.IsDown() || player.now - from > DownRules::BLEEDOUT_TIME + DownRules::MOVE_MAX + 1s) {
			Test::Fail(__FILE__, __LINE__, std::format("run {}: the down did not end in time", run));
			return;
		}
		bledOut += player.self.Now() == Phase::kBledOut;
	}
	CHECK(started > 500);
	CHECK(refused > 100);
	CHECK(bledOut > 500);
}

// ---- put at the new start ----

TEST("group down, put there: one still tumbling is put there only once they lie still, and is there after lying there a while")
{
	using Do = SafeSpot::Landing::Do;
	const Point       spot{ 1000.0f, 0.0f, 0.0f };
	const Point       fell{};
	SafeSpot::Landing landing;
	auto              t = Clock::time_point{ 1000s };
	CHECK(landing.Frame(fell, false, t) == Do::kThere);  // no move asked for
	landing.Begin(spot);
	for (int i = 0; i < 20; ++i, t += FRAME) {
		CHECK(landing.Frame(fell, true, t) == Do::kNothing);
	}
	CHECK(landing.Frame(fell, false, t) == Do::kPut);
	CHECK(landing.Frame(spot, false, t += FRAME) == Do::kNothing);
	CHECK(landing.Frame(spot, false, t += SafeSpot::Landing::SETTLE) == Do::kThere);
	CHECK(!landing.To());
}

TEST("group down, put there: taken back to where they fell, they are put there again, not each frame, and not told as there")
{
	using Do = SafeSpot::Landing::Do;
	const Point       spot{ 1000.0f, 0.0f, 0.0f };
	SafeSpot::Landing landing;
	auto              t = Clock::time_point{ 1000s };
	landing.Begin(spot);
	int puts = 0;
	for (const auto end = t + 2s; t < end; t += FRAME) {
		const auto what = landing.Frame({}, false, t);
		CHECK(what != Do::kThere);
		puts += what == Do::kPut;
	}
	CHECK(puts == 4);
	// Tumbling again where they were put: the time there starts over.
	CHECK(landing.Frame(spot, true, t) == Do::kNothing);
	CHECK(landing.Frame(spot, false, t += FRAME) == Do::kPut);
	CHECK(landing.Frame(spot, false, t += FRAME) == Do::kNothing);
	landing.Clear();
	CHECK(landing.Frame({}, false, t) == Do::kThere);
}

TEST("group down, the way: a layer tells people and loose things apart from walls, and a place its cell")
{
	CHECK(SafeSpot::KindOfLayer(30) == SafeSpot::Kind::kActor);
	CHECK(SafeSpot::KindOfLayer(56) == SafeSpot::Kind::kActor);
	CHECK(SafeSpot::KindOfLayer(19) == SafeSpot::Kind::kLoose);
	for (const auto layer : { 1u, 2u, 13u, 17u, 27u }) {
		CHECK(!SafeSpot::KindOfLayer(layer));
	}
	CHECK(SafeSpot::GridOf(0.0f) == 0);
	CHECK(SafeSpot::GridOf(4095.0f) == 0);
	CHECK(SafeSpot::GridOf(-1.0f) == -1);
	CHECK(SafeSpot::GridOf(-4096.0f) == -1);
}

TEST("group down: the ini's bGroupRestart turns the rule off and on")
{
	Config::Settings settings;
	Config::Read("bGroupRestart = false\n", settings, [](bool, const std::string&) {});
	CHECK(!HostRules::FromSettings(settings).groupRestart);
	Config::Read("bGroupRestart = true\n", settings, [](bool, const std::string&) {});
	CHECK(HostRules::FromSettings(settings).groupRestart);
}
