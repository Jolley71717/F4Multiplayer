#include "Test.h"

#include "Protocol.h"
#include "Text.h"
#include "game/PingKey.h"
#include "game/PingRules.h"

#include <chrono>
#include <cmath>
#include <limits>
#include <string>
#include <vector>

// Pings: the message (what was pinged, and that a ping names it the way its kind does), and the rules the plugin pings
// by (src/game/PingRules.h): what the crosshair is on, how long a ping shows and how often a player may ping.
namespace
{
	using namespace Protocol;
	using namespace std::chrono_literals;
	using MT = MessageType;
	using PingRules::Candidate;
	using PingRules::Vec;

	constexpr float NaN = std::numeric_limits<float>::quiet_NaN();
	constexpr std::uint32_t RAIDER = 0x0001F3A2;       // a plugin's reference
	constexpr std::uint32_t RAIDER_BASE = 0x0001B56D;  // its base form
	constexpr std::uint32_t SPAWN = 0xFF000123;        // a spawn id (an ambush's raider, shared)

	Ping Outside(PingKind a_kind, std::uint32_t a_target, std::uint32_t a_base, std::string a_name)
	{
		Ping ping{ 4, 0, 0x3C, 100.0f, -200.0f, 30.5f };
		ping.kind = a_kind;
		ping.target = a_target;
		ping.base = a_base;
		ping.name = std::move(a_name);
		return ping;
	}

	std::optional<Ping> RoundTrip(const Ping& a_ping, MT a_type = MT::kPing)
	{
		return DecodePing(Encode(a_ping, a_type));
	}

	// The ray of a player at the origin, eyes 120 up, looking along +y (heading 0), level.
	PingRules::Ray Ahead()
	{
		return PingRules::LookRay({ 0.0f, 0.0f, 120.0f }, 0.0f, 0.0f);
	}

	Candidate Actor(std::uint32_t a_id, float a_x, float a_y, float a_z = 120.0f)
	{
		return { PingKind::kActor, a_id, { a_x, a_y, a_z }, PingRules::ACTOR_RADIUS };
	}

	Candidate Item(std::uint32_t a_id, float a_x, float a_y, float a_z)
	{
		return { PingKind::kItem, a_id, { a_x, a_y, a_z }, PingRules::ITEM_RADIUS };
	}
}

TEST("ping: every kind round-trips with what it names")
{
	for (const auto type : { MT::kPing, MT::kPinged }) {
		const auto spot = RoundTrip(Outside(PingKind::kSpot, 0, 0, ""), type);
		REQUIRE(spot);
		CHECK(spot->playerId == 4);
		CHECK(spot->worldspace == 0x3C);
		CHECK(spot->cell == 0);
		CHECK(spot->x == 100.0f);
		CHECK(spot->y == -200.0f);
		CHECK(spot->z == 30.5f);
		CHECK(spot->kind == PingKind::kSpot);

		const auto npc = RoundTrip(Outside(PingKind::kActor, RAIDER, RAIDER_BASE, "Raider"), type);
		REQUIRE(npc);
		CHECK(npc->kind == PingKind::kActor);
		CHECK(npc->target == RAIDER);
		CHECK(npc->base == RAIDER_BASE);
		CHECK(npc->name == "Raider");

		const auto spawned = RoundTrip(Outside(PingKind::kActor, SPAWN, RAIDER_BASE, "Raider"), type);
		REQUIRE(spawned);
		CHECK(spawned->target == SPAWN);  // the spawn id is the same NPC in every game (NpcSync::LocalRef finds ours)

		const auto stimpak = RoundTrip(Outside(PingKind::kItem, 0x0002A1B2, 0x00023736, "Stimpak"), type);
		REQUIRE(stimpak);
		CHECK(stimpak->kind == PingKind::kItem);
		CHECK(stimpak->target == 0x0002A1B2);
		CHECK(stimpak->base == 0x00023736);
		CHECK(stimpak->name == "Stimpak");

		const auto dropped = RoundTrip(Outside(PingKind::kItem, 0, 0x00023736, "Stimpak"), type);
		REQUIRE(dropped);
		CHECK(dropped->target == 0);  // one made at runtime goes by its base and place only

		const auto friendly = RoundTrip(Outside(PingKind::kPlayer, 2, 0, ""), type);
		REQUIRE(friendly);
		CHECK(friendly->kind == PingKind::kPlayer);
		CHECK(friendly->target == 2);
	}
	// Inside: a cell and no worldspace.
	Ping inside{ 1, 0x0001A2B3, 0, -1.5f, 2.5f, -3.5f };
	const auto in = RoundTrip(inside);
	REQUIRE(in);
	CHECK(in->cell == 0x0001A2B3);
	CHECK(in->worldspace == 0);
}

TEST("ping: a long name is cut to MAX_PING_NAME_LENGTH, and control characters are dropped")
{
	const auto longName = RoundTrip(Outside(PingKind::kActor, RAIDER, RAIDER_BASE, std::string(200, 'a')));
	REQUIRE(longName);
	CHECK(longName->name.size() == MAX_PING_NAME_LENGTH);
	const auto control = RoundTrip(Outside(PingKind::kActor, RAIDER, RAIDER_BASE, "Rai\x01" "der\n"));
	REQUIRE(control);
	CHECK(control->name == "Raider");
}

TEST("ping: a ping whose target does not fit its kind is refused")
{
	// A spot names nothing.
	CHECK(!RoundTrip(Outside(PingKind::kSpot, RAIDER, 0, "")));
	CHECK(!RoundTrip(Outside(PingKind::kSpot, 0, RAIDER_BASE, "")));
	CHECK(!RoundTrip(Outside(PingKind::kSpot, 0, 0, "Raider")));
	// An NPC: a plugin's reference or a spawn id, never our player's own reference or another game's runtime one.
	CHECK(!RoundTrip(Outside(PingKind::kActor, PLAYER_REF_ID, RAIDER_BASE, "Raider")));
	CHECK(!RoundTrip(Outside(PingKind::kActor, 0xFF000000, RAIDER_BASE, "Raider")));
	CHECK(!RoundTrip(Outside(PingKind::kActor, RAIDER, 0xFF000010, "Raider")));  // a base made at runtime goes as 0
	CHECK(RoundTrip(Outside(PingKind::kActor, 0, 0, "Raider")));                  // one the session does not share
	// An item: its own reference (a runtime one goes as 0, its id is another item in every other game).
	CHECK(!RoundTrip(Outside(PingKind::kItem, 0xFF000123, 0x00023736, "Stimpak")));
	CHECK(!RoundTrip(Outside(PingKind::kItem, PLAYER_REF_ID, 0x00023736, "Stimpak")));
	// A friend is a player id, with no base.
	CHECK(!RoundTrip(Outside(PingKind::kPlayer, 0, 0, "")));
	CHECK(!RoundTrip(Outside(PingKind::kPlayer, 2, RAIDER_BASE, "")));
}

TEST("ping: an unknown kind, a bad place or a short or long packet is refused")
{
	auto packet = Encode(Outside(PingKind::kActor, RAIDER, RAIDER_BASE, "Raider"), MT::kPing);
	REQUIRE(DecodePing(packet));
	auto unknown = packet;
	unknown[1 + 4 * 6] = 4;  // the kind, after the player, cell, worldspace and x, y, z
	CHECK(!DecodePing(unknown));
	auto shorter = packet;
	shorter.pop_back();
	CHECK(!DecodePing(shorter));
	auto longer = packet;
	longer.push_back(0);
	CHECK(!DecodePing(longer));

	for (const float bad : { NaN, std::numeric_limits<float>::infinity(), 2.0e6f }) {
		auto ping = Outside(PingKind::kSpot, 0, 0, "");
		ping.x = bad;
		CHECK(!RoundTrip(ping));
		ping.x = 0.0f;
		ping.z = bad;
		CHECK(!RoundTrip(ping));
	}
	// Inside and outside at once, or neither.
	auto both = Outside(PingKind::kSpot, 0, 0, "");
	both.cell = 0x0001A2B3;
	CHECK(!RoundTrip(both));
	auto nowhere = Outside(PingKind::kSpot, 0, 0, "");
	nowhere.worldspace = 0;
	CHECK(!RoundTrip(nowhere));
}

TEST("ping rules: a ping shows for LIFETIME and goes then")
{
	PingRules::Board board;
	const auto       start = PingRules::Clock::now();
	board.Add(Outside(PingKind::kSpot, 0, 0, ""), start);
	board.Expire(start + PingRules::LIFETIME - 1ms);
	CHECK(board.Marks().size() == 1);
	CHECK(PingRules::LIFETIME >= 10s);
	CHECK(PingRules::LIFETIME <= 20s);
	board.Expire(start + PingRules::LIFETIME);
	CHECK(board.Marks().empty());
}

TEST("ping rules: a player's next ping replaces their last one, early, and starts its own time")
{
	PingRules::Board board;
	const auto       start = PingRules::Clock::now();
	board.Add(Outside(PingKind::kSpot, 0, 0, ""), start);
	auto other = Outside(PingKind::kSpot, 0, 0, "");
	other.playerId = 7;
	board.Add(other, start);
	REQUIRE(board.Marks().size() == 2);

	auto again = Outside(PingKind::kActor, RAIDER, RAIDER_BASE, "Raider");  // player 4 again, 10 s later
	board.Add(again, start + 10s);
	REQUIRE(board.Marks().size() == 2);
	CHECK(board.Marks().at(4).ping.kind == PingKind::kActor);
	CHECK(board.Marks().at(4).ping.target == RAIDER);

	board.Expire(start + PingRules::LIFETIME + 1ms);  // player 7's first is gone; player 4's second is not
	REQUIRE(board.Marks().size() == 1);
	CHECK(board.Marks().contains(4));
	board.Expire(start + 10s + PingRules::LIFETIME);
	CHECK(board.Marks().empty());
}

TEST("ping rules: a player who leaves takes their ping with them")
{
	PingRules::Board board;
	const auto       now = PingRules::Clock::now();
	board.Add(Outside(PingKind::kSpot, 0, 0, ""), now);
	board.Forget(9);
	CHECK(board.Marks().size() == 1);
	board.Forget(4);
	CHECK(board.Marks().empty());
}

TEST("ping rules: one ping a second, as the server passes them on")
{
	PingGestures::Own own{ { PingRules::LIFETIME, PingRules::MIN_GAP } };
	const auto        start = PingRules::Clock::now();
	const auto        tap = [&](PingRules::Clock::duration a_after) {
		const bool goes = own.Touched({}, start + a_after, false, true) == PingGestures::Do::kPlace;
		if (goes) {
			static_cast<void>(own.Placed(start + a_after));
		}
		return goes;
	};
	CHECK(tap(0ms));
	CHECK(!tap(PingRules::MIN_GAP - 1ms));
	CHECK(tap(PingRules::MIN_GAP));
	CHECK(PingRules::MIN_GAP == 1s);
	CHECK(PingRules::MIN_GAP - Protocol::PING_SERVER_GAP >= 200ms);  // Server.cpp's handlePing passes on any of them, a little early or not
}

TEST("ping rules: a word changes what a ping means, has it told again, or takes it away")
{
	using PingGestures::Meaning;
	using PingGestures::Reading;
	PingRules::Board board;
	const auto       now = PingRules::Clock::now();
	board.Word({ 4, 1 });  // about no ping: nothing
	CHECK(board.Marks().empty());
	board.Add(Outside(PingKind::kActor, RAIDER, RAIDER_BASE, "Raider"), now);
	auto& mark = board.Marks().at(4);
	CHECK(PingRules::ReadingOf(mark) == Reading::kLook);
	mark.told = true;
	board.Word({ 7, 1 });  // another player's
	CHECK(mark.meaning == Meaning::kLook);
	board.Word({ 4, 1 });
	CHECK(PingRules::ReadingOf(mark) == Reading::kEnemy);
	CHECK(!mark.told);
	mark.told = true;
	board.Word({ 4, 1 });  // no news
	CHECK(mark.told);
	board.Word({ 4, 2 });
	CHECK(PingRules::ReadingOf(mark) == Reading::kGoing);
	board.Word({ 4, 77 });  // a later version's: a plain ping
	CHECK(PingRules::ReadingOf(mark) == Reading::kLook);
	board.Word({ 4, Protocol::PingWord::GONE });
	CHECK(board.Marks().empty());

	board.Add(Outside(PingKind::kItem, 0x0001F3A2, RAIDER_BASE, "Stimpak"), now);
	CHECK(PingRules::ReadingOf(board.Marks().at(4)) == Reading::kLoot);
	board.Word({ 4, 2 });
	board.Add(Outside(PingKind::kSpot, 0, 0, ""), now);  // the next ping starts as a plain one
	CHECK(PingRules::ReadingOf(board.Marks().at(4)) == Reading::kLook);
}

TEST("ping rules: the crosshair is on a mark within its angle, at any distance")
{
	const auto ray = PingRules::LookRay({ 0.0f, 0.0f, 100.0f }, 0.0f, 0.0f);  // along +y
	CHECK(PingRules::OnMark(ray, { 0.0f, 300.0f, 100.0f }));
	CHECK(PingRules::OnMark(ray, { 300.0f, 9000.0f, 100.0f }));   // 1.9 degrees
	CHECK(!PingRules::OnMark(ray, { 500.0f, 9000.0f, 100.0f }));  // 3.2 degrees
	CHECK(!PingRules::OnMark(ray, { 0.0f, 9000.0f, 600.0f }));
	CHECK(!PingRules::OnMark(ray, { 0.0f, -300.0f, 100.0f }));  // behind
	CHECK(!PingRules::OnMark(ray, { 0.0f, 0.0f, 100.0f }));     // where the camera is
	const float nan = std::numeric_limits<float>::quiet_NaN();
	CHECK(!PingRules::OnMark(ray, { nan, 300.0f, 100.0f }));

	auto person = Outside(PingKind::kActor, RAIDER, RAIDER_BASE, "Raider");
	auto spot = Outside(PingKind::kSpot, 0, 0, "");
	CHECK(PingRules::MarkSpot(person).z - person.z > 120.0f);  // over the head
	CHECK(PingRules::MarkSpot(spot).z - spot.z < 50.0f);
}

TEST("ping rules: a mark in view is where its spot is, and one out of view waits at the edge on the way to it")
{
	using PingRules::Place;
	const auto             look = PingRules::LookRay({ 0.0f, 0.0f, 100.0f }, 0.0f, 0.0f);  // along +y, +x to the right
	const PingRules::Stage stage;
	const PingRules::Vec   ahead{ 0.0f, 500.0f, 100.0f };

	const auto seen = Place(look, ahead, { 0.25f, 0.75f, 0.9f }, stage);
	REQUIRE(seen);
	CHECK(!seen->edge);
	CHECK(seen->x == 320.0f);
	CHECK(seen->y == 180.0f);  // the engine counts from the bottom, a movie from the top

	// In front, past the right of the screen: at the right edge, level with the middle.
	const auto right = Place(look, ahead, { 1.6f, 0.5f, 0.9f }, stage);
	REQUIRE(right);
	CHECK(right->edge);
	CHECK(right->x == stage.right - PingRules::EDGE);
	CHECK(std::abs(right->y - 360.0f) < 0.01f);
	CHECK(std::abs(right->angle) < 0.01f);
	// On the screen, but down where the compass is: held above it.
	const auto low = Place(look, ahead, { 0.5f, 0.02f, 0.9f }, stage);
	REQUIRE(low);
	CHECK(low->edge);
	CHECK(std::abs(low->y - (stage.bottom - PingRules::EDGE_BOTTOM)) < 0.01f);
	CHECK(std::abs(low->angle - 90.0f) < 0.01f);

	// Behind the camera, and to the left of it: never in the middle of the screen, however near its line it is.
	const auto rear = Place(look, { -50.0f, -500.0f, 100.0f }, { 0.45f, 0.5f, -1.01f }, stage);
	REQUIRE(rear);
	CHECK(rear->edge);
	CHECK(rear->x == stage.left + PingRules::EDGE);

	// Where the engine says nothing, the way there is the look's.
	const PingRules::Screen behind;
	const auto left = Place(look, { -800.0f, -100.0f, 100.0f }, behind, stage);
	REQUIRE(left);
	CHECK(left->edge);
	CHECK(left->x == stage.left + PingRules::EDGE);
	const auto above = Place(look, { 0.0f, -100.0f, 900.0f }, behind, stage);
	REQUIRE(above);
	CHECK(std::abs(above->y - (stage.top + PingRules::EDGE)) < 0.01f);
	// Looking the other way round, what was to the left is to the right.
	const auto turned = Place(PingRules::LookRay({ 0.0f, 0.0f, 100.0f }, 3.14159265f, 0.0f), { -800.0f, 100.0f, 100.0f }, behind, stage);
	REQUIRE(turned);
	CHECK(turned->x == stage.right - PingRules::EDGE);
	// Straight behind, level: somewhere on the edge, and never no number.
	const auto back = Place(look, { 0.0f, -500.0f, 100.0f }, behind, stage);
	REQUIRE(back);
	CHECK(back->edge);
	CHECK(back->y == stage.bottom - PingRules::EDGE_BOTTOM);

	const float nan = std::numeric_limits<float>::quiet_NaN();
	CHECK(!Place(look, { nan, 0.0f, 0.0f }, behind, stage));
	const auto odd = Place(look, ahead, { nan, 0.5f, 0.9f }, stage);  // a projection that is no number: the look's way
	REQUIRE(odd);
	CHECK(std::isfinite(odd->x) && std::isfinite(odd->y));
}

TEST("ping rules: the look ray follows the heading and the look angle")
{
	const auto north = PingRules::LookRay({ 0, 0, 0 }, 0.0f, 0.0f);
	CHECK(std::abs(north.direction.y - 1.0f) < 1e-5f);
	CHECK(std::abs(north.direction.z) < 1e-5f);
	const auto east = PingRules::LookRay({ 0, 0, 0 }, 3.14159265f / 2.0f, 0.0f);
	CHECK(std::abs(east.direction.x - 1.0f) < 1e-5f);
	const auto down = PingRules::LookRay({ 0, 0, 0 }, 0.0f, 0.5f);  // angle x positive: looking down
	CHECK(down.direction.z < -0.4f);
	const auto length = std::sqrt(down.direction.x * down.direction.x + down.direction.y * down.direction.y + down.direction.z * down.direction.z);
	CHECK(std::abs(length - 1.0f) < 1e-5f);
	const auto nonsense = PingRules::LookRay({ 0, 0, 0 }, NaN, NaN);
	CHECK(PingRules::IsFinite(nonsense.direction));
}

TEST("ping rules: the crosshair's ray is the drawn camera's, wherever the player faces")
{
	// Third person, the camera turned a quarter turn east of the player's own heading (north): the raider under the
	// crosshair is meant, not the one the player faces.
	const auto ray = PingRules::CameraRay({ -200.0f, 0.0f, 120.0f }, { 1.0f, 0.0f, 0.0f });
	REQUIRE(ray);
	const std::vector raiders{ Actor(1, 0.0f, 600.0f), Actor(2, 600.0f, 0.0f) };
	CHECK(PingRules::ChooseTarget(*ray, std::nullopt, raiders) == std::optional<std::size_t>{ 1 });
	const auto body = PingRules::LookRay({ -200.0f, 0.0f, 120.0f }, 0.0f, 0.0f);
	CHECK(PingRules::ChooseTarget(body, std::nullopt, raiders) != std::optional<std::size_t>{ 1 });
	// A scaled row still gives a length of one.
	const auto scaled = PingRules::CameraRay({ 1.0f, 2.0f, 3.0f }, { 0.0f, 0.0f, -2.0f });
	REQUIRE(scaled);
	CHECK(std::abs(scaled->direction.z + 1.0f) < 1e-5f);
	// No camera yet, or one that is no number: the player's own heading is used instead.
	CHECK(!PingRules::CameraRay({ 0.0f, 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }));
	CHECK(!PingRules::CameraRay({ 1.0f, 2.0f, 3.0f }, { 0.0f, 0.0f, 0.0f }));
	CHECK(!PingRules::CameraRay({ NaN, 2.0f, 3.0f }, { 1.0f, 0.0f, 0.0f }));
	CHECK(!PingRules::CameraRay({ 1.0f, 2.0f, 3.0f }, { NaN, 0.0f, 0.0f }));
}

TEST("ping rules: the crosshair is on the NPC it passes through, not one beside it")
{
	const auto                   ray = Ahead();
	const std::vector<Candidate> near{ Actor(1, 0.0f, 1000.0f), Actor(2, 300.0f, 1000.0f) };
	const auto                   chosen = PingRules::ChooseTarget(ray, std::nullopt, near);
	REQUIRE(chosen);
	CHECK(near[*chosen].id == 1);
	// Just off its middle, still within its body.
	const std::vector<Candidate> off{ Actor(3, 30.0f, 1000.0f, 150.0f) };
	CHECK(PingRules::ChooseTarget(ray, std::nullopt, off));
	// Nothing on the crosshair: none.
	const std::vector<Candidate> beside{ Actor(4, 400.0f, 1000.0f), Actor(5, -400.0f, 1000.0f) };
	CHECK(!PingRules::ChooseTarget(ray, std::nullopt, beside));
}

TEST("ping rules: a far target is easier to hit than its size alone allows, a small near one is not")
{
	const auto ray = Ahead();
	// 100 m out a raider is a few pixels: within MIN_ANGLE_DEGREES of the crosshair counts.
	const float far = 7000.0f;
	const float slack = far * std::tan(PingRules::MIN_ANGLE_DEGREES * 3.14159265f / 180.0f);
	CHECK(PingRules::ChooseTarget(ray, std::nullopt, std::vector{ Actor(1, slack * 0.9f, far) }));
	CHECK(!PingRules::ChooseTarget(ray, std::nullopt, std::vector{ Actor(1, slack * 1.2f, far) }));
	// Past the reach, nothing.
	CHECK(!PingRules::ChooseTarget(ray, std::nullopt, std::vector{ Actor(1, 0.0f, PingRules::REACH + 100.0f) }));
	// A Stimpak at our feet in front: only when the ray passes over it.
	CHECK(PingRules::ChooseTarget(PingRules::LookRay({ 0, 0, 120 }, 0.0f, 0.785f), 170.0f, std::vector{ Item(1, 0.0f, 120.0f, 0.0f) }));
	CHECK(!PingRules::ChooseTarget(ray, std::nullopt, std::vector{ Item(1, 0.0f, 120.0f, 0.0f) }));
}

TEST("ping rules: nothing behind the camera, inside our own body, or behind a wall is picked")
{
	const auto ray = Ahead();
	CHECK(!PingRules::ChooseTarget(ray, std::nullopt, std::vector{ Actor(1, 0.0f, -500.0f) }));
	CHECK(!PingRules::ChooseTarget(ray, std::nullopt, std::vector{ Actor(1, 0.0f, 10.0f) }));
	// A wall 500 units ahead: the raider at 1000 is behind it, the one at 480 in front of it.
	CHECK(!PingRules::ChooseTarget(ray, 500.0f, std::vector{ Actor(1, 0.0f, 1000.0f) }));
	CHECK(PingRules::ChooseTarget(ray, 500.0f, std::vector{ Actor(1, 0.0f, 480.0f) }));
	// The ray hit the raider's own collision, short of its middle: still the raider.
	CHECK(PingRules::ChooseTarget(ray, 1000.0f - PingRules::ACTOR_RADIUS, std::vector{ Actor(1, 0.0f, 1000.0f) }));
}

TEST("ping rules: of two on the crosshair the one it is nearer the middle of wins, and at a tie the nearer")
{
	const auto ray = Ahead();
	// An item lying just past a raider's feet, both on the crosshair: the raider's middle is on it.
	const std::vector<Candidate> both{ Item(10, 12.0f, 1500.0f, 120.0f), Actor(20, 0.0f, 1500.0f) };
	const auto                   chosen = PingRules::ChooseTarget(ray, std::nullopt, both);
	REQUIRE(chosen);
	CHECK(both[*chosen].id == 20);
	// Two raiders in a line: the front one.
	const std::vector<Candidate> line{ Actor(1, 0.0f, 2000.0f), Actor(2, 0.0f, 900.0f) };
	const auto                   front = PingRules::ChooseTarget(ray, std::nullopt, line);
	REQUIRE(front);
	CHECK(line[*front].id == 2);
	// Nonsense candidates are passed over.
	const std::vector<Candidate> bad{ Actor(1, NaN, 1000.0f), { PingKind::kActor, 2, { 0.0f, 1000.0f, 120.0f }, 0.0f }, Actor(3, 0.0f, 1200.0f) };
	const auto                   good = PingRules::ChooseTarget(ray, std::nullopt, bad);
	REQUIRE(good);
	CHECK(bad[*good].id == 3);
}

TEST("ping rules: with no target the ping goes on the surface, else where the player stands")
{
	const auto ray = Ahead();
	const Vec  standing{ 5.0f, 6.0f, 0.0f };
	const auto wall = PingRules::SpotFor(ray, 800.0f, standing);
	CHECK(std::abs(wall.y - 800.0f) < 0.01f);
	CHECK(std::abs(wall.z - 120.0f) < 0.01f);
	const auto sky = PingRules::SpotFor(ray, std::nullopt, standing);
	CHECK(sky.x == 5.0f);
	CHECK(sky.y == 6.0f);
	const auto beyond = PingRules::SpotFor(ray, PingRules::REACH * 2.0f, standing);
	CHECK(beyond.x == 5.0f);
	CHECK(PingRules::SpotFor(ray, NaN, standing).y == 6.0f);
}

TEST("ping rules: a ping stops at what can be seen, never at a trigger box, a zone or an invisible wall")
{
	for (const std::uint32_t seen : { 0u, 1u, 2u, 3u, 4u, 8u, 9u, 10u, 13u, 17u, 20u, 26u, 28u, 29u, 32u, 55u, 60u }) {
		CHECK(PingRules::Seen(seen));
	}
	for (const std::uint32_t unseen : { 6u, 7u, 12u, 15u, 16u, 18u, 21u, 22u, 23u, 24u, 27u, 30u, 31u, 34u, 40u, 47u, 48u, 51u, 54u, 56u }) {
		CHECK(!PingRules::Seen(unseen));
	}
}

TEST("ping rules: distances in whole meters")
{
	CHECK(PingRules::Meters(0.0f) == 0);
	CHECK(PingRules::Meters(70.0f) == 1);     // 70 units is a meter
	CHECK(PingRules::Meters(1610.0f) == 23);
	CHECK(PingRules::Meters(NaN) == 0);
}

TEST("ping rules: the eight compass points, north up and east right")
{
	// dx east, dy north (the game's x and y): N NE E SE S SW W NW as the HUD names them.
	CHECK(PingRules::BearingIndex(0.0f, 1.0f) == 0);
	CHECK(PingRules::BearingIndex(1.0f, 1.0f) == 1);
	CHECK(PingRules::BearingIndex(1.0f, 0.0f) == 2);
	CHECK(PingRules::BearingIndex(1.0f, -1.0f) == 3);
	CHECK(PingRules::BearingIndex(0.0f, -1.0f) == 4);
	CHECK(PingRules::BearingIndex(-1.0f, -1.0f) == 5);
	CHECK(PingRules::BearingIndex(-1.0f, 0.0f) == 6);
	CHECK(PingRules::BearingIndex(-1.0f, 1.0f) == 7);
	// A hair west of north is still north, not the last point; the edges fall to the nearer point.
	CHECK(PingRules::BearingIndex(-0.01f, 1.0f) == 0);
	CHECK(PingRules::BearingIndex(0.4f, 1.0f) == 0);
	CHECK(PingRules::BearingIndex(0.5f, 1.0f) == 1);
	CHECK(PingRules::BearingIndex(NaN, 1.0f) == 0);
}

TEST("ping rules: a friend's line reads \"Name: 240 m NE\"")
{
	// The same pieces the where key uses: whole meters, a compass word, and the party.where / player.distance texts.
	const long  meters = PingRules::Meters(16800.0f);
	const auto  dir = std::vector<const char*>{ "N", "NE", "E", "SE", "S", "SW", "W", "NW" }[PingRules::BearingIndex(100.0f, 100.0f)];
	CHECK(meters == 240);
	CHECK(Text::Format("party.where", { { "player", "Sam" }, { "where", Text::Format("player.distance", { { "m", std::to_string(meters) }, { "dir", dir } }) } }) == "Sam: 240 m NE");
}

TEST("ping key: a tap is a tap within one frame and through a frame that hangs, and a hold needs the key seen down that long")
{
	using PingGestures::Meaning;
	using PingGestures::Touch;
	const PingGestures::Clock::time_point start{ 100s };
	const auto is = [](const std::optional<Touch>& a_touch, Meaning a_meaning, bool a_again) { return a_touch == Touch{ a_meaning, a_again }; };

	// Down in one look, up in the next a second later: the frame between them hung.
	PingGestures::PolledKey hung;
	CHECK(!hung.Look(true, true, true, start));
	CHECK(is(hung.Look(false, false, true, start + 1s), Meaning::kLook, false));

	// Down and up between two looks, and so once more.
	PingGestures::PolledKey quick;
	CHECK(!quick.Look(false, false, true, start));
	CHECK(is(quick.Look(false, true, true, start + 16ms), Meaning::kLook, false));
	CHECK(is(quick.Look(false, true, true, start + 200ms), Meaning::kEnemy, true));
	CHECK(!quick.Look(false, false, true, start + 216ms));

	// A hold, said once, and its release nothing. Pressed while a hang goes on, it is down still when next seen.
	PingGestures::PolledKey hold;
	CHECK(!hold.Look(true, true, true, start));
	CHECK(!hold.Look(true, false, true, start + 399ms));
	CHECK(is(hold.Look(true, false, true, start + 400ms), Meaning::kGoing, false));
	CHECK(!hold.Look(true, false, true, start + 2s));
	CHECK(!hold.Look(false, false, true, start + 3s));

	// Pressed in a menu: nothing, not as it closes with the key held either.
	PingGestures::PolledKey menu;
	CHECK(!menu.Look(true, true, false, start));
	CHECK(!menu.Look(true, false, true, start + 1s));
	CHECK(!menu.Look(false, false, true, start + 2s));
	CHECK(!menu.Look(false, true, false, start + 3s));
	CHECK(!menu.Look(false, false, true, start + 4s));

	// A menu that opens while it is held calls it off, for good.
	PingGestures::PolledKey opened;
	CHECK(!opened.Look(true, true, true, start));
	CHECK(!opened.Look(true, false, false, start + 100ms));
	CHECK(!opened.Look(true, false, true, start + 1s));
	CHECK(!opened.Look(false, false, true, start + 2s));
}

TEST("ping rules: who answers a ping is kept with it, once each, and goes with it, with its next one or as they leave")
{
	using Protocol::PingWord;
	PingRules::Board board;
	const auto       now = PingRules::Clock::now();
	const auto       answers = [&](std::uint32_t a_from, std::uint32_t a_about, std::uint8_t a_word = PingWord::ON_MY_WAY) { board.Word({ a_from, a_word, a_about }); };
	answers(7, 4);  // no ping of theirs is up
	CHECK(board.Marks().empty());
	board.Add(Outside(PingKind::kSpot, 0, 0, ""), now);
	const auto until = board.Marks().at(4).until;
	answers(7, 4);
	answers(9, 4);
	answers(7, 4);                    // again
	answers(4, 4);                    // their own
	answers(8, 4, 1);                 // another word
	answers(8, 4, PingWord::GONE);    // not theirs to take away
	answers(8, 5);                    // of a player with none
	REQUIRE(board.Marks().contains(4));
	const auto& mark = board.Marks().at(4);
	REQUIRE(mark.answers.size() == 2);
	CHECK(mark.answers[0].playerId == 7);
	CHECK(mark.answers[1].playerId == 9);
	CHECK(mark.meaning == PingGestures::Meaning::kLook);
	CHECK(mark.until == until);  // no longer up for it
	CHECK(board.Answered(7, 4));
	CHECK(!board.Answered(8, 4));
	board.Forget(7);
	CHECK(!board.Answered(7, 4));
	CHECK(board.Answered(9, 4));
	board.Word({ 4, 1 });  // what it means now: those on their way still are
	CHECK(board.Answered(9, 4));
	board.Add(Outside(PingKind::kSpot, 0, 0, ""), now + 1s);
	CHECK(!board.Answered(9, 4));
	answers(9, 4);
	board.Word({ 4, PingWord::GONE });
	CHECK(!board.Answered(9, 4));
}

TEST("ping rules: the crosshair picks the friend's mark nearest its middle, in our space, and never our own")
{
	const auto ray = PingRules::LookRay({ 0.0f, 0.0f, 100.0f }, 0.0f, 0.0f);  // along +y
	std::map<std::uint32_t, PingRules::Mark> marks;
	const auto put = [&](std::uint32_t a_player, float a_x, std::uint32_t a_worldspace = 0x3C) {
		Protocol::Ping ping;
		ping.playerId = a_player;
		ping.worldspace = a_worldspace;
		ping.x = a_x;
		ping.y = 9000.0f;
		ping.z = 75.0f;  // its mark hangs 25 over it, level with the ray
		marks[a_player] = { .ping = ping };
	};
	const auto on = [&] { return PingRules::FriendsMark(ray, marks, 1, 0, 0x3C); };
	CHECK(!on());
	put(1, 0.0f);  // ours
	put(2, 0.0f, 0x99);  // another worldspace
	put(3, 900.0f);  // beside it
	CHECK(!on());
	put(4, 300.0f);
	CHECK(on() == 4u);
	put(5, -100.0f);
	CHECK(on() == 5u);
	CHECK(!PingRules::FriendsMark(ray, marks, 1, 0x1234, 0));  // we are indoors
	put(6, 0.0f, 0);
	marks[6].ping.cell = 0x1234;
	CHECK(PingRules::FriendsMark(ray, marks, 1, 0x1234, 0) == 6u);
	CHECK(!PingRules::FriendsMark(ray, marks, 1, 0x5678, 0));  // in another building
}
