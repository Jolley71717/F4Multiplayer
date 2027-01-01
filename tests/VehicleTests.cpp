// The vehicle of a mod that a player drives, shown to the others: the rules (src/game/VehicleRules.h), the message
// (Protocol::Vehicle), its place in the player state (Protocol::VehiclePose) and the server passing it on.

#include "ServerFixture.h"
#include "game/StateBuffer.h"
#include "SourceTree.h"
#include "game/VehicleRules.h"

#include <limits>
#include <numbers>

using namespace TestServer;
using namespace std::chrono_literals;
using namespace VehicleRules;

namespace
{
	using Protocol::Vehicle;
	using Protocol::VehiclePose;
	using Time = VehicleRules::Clock::time_point;
	constexpr std::uint32_t CAR = 0x0001D971, TRUCK = 0x0001D972, WORLD = 0x3C, INDOORS = 0x0001A2B3, MADE = 0xFF000801;
	constexpr auto          FRAME = 16ms;
	constexpr float         NAN_F = std::numeric_limits<float>::quiet_NaN();

	Place At(float a_x, float a_heading = 0.0f) { return { 0, WORLD, { { a_x, 0.0f, 0.0f }, { 0.0f, 0.0f, a_heading } } }; }

	Seated In(float a_x, std::uint32_t a_base = CAR, std::uint32_t a_ref = MADE)
	{
		return { .ref = a_ref, .base = a_base, .place = At(a_x), .player = { a_x - 10.0f, 5.0f, 20.0f } };
	}

	const auto GONE = [](std::uint32_t) { return std::optional<Place>{}; };
	const auto LEFT_AT = [](float a_x) { return [a_x](std::uint32_t) { return std::optional{ At(a_x) }; }; };

	// Frames of the same for a while: the words said.
	template <class Parked>
	std::vector<Vehicle> Run(Sender& a_sender, const std::optional<Seated>& a_seated, Parked&& a_parked, Time& a_now, VehicleRules::Clock::duration a_for)
	{
		std::vector<Vehicle> out;
		for (const auto end = a_now + a_for; a_now < end; a_now += FRAME) {
			if (const auto said = a_sender.Frame(a_seated, a_parked, a_now); said.word) {
				out.push_back(*said.word);
			}
		}
		return out;
	}

	// They got in at 0 and drove to a_to.
	std::vector<Vehicle> Drive(Sender& a_sender, Time& a_now, float a_to, std::uint32_t a_base = CAR, std::uint32_t a_ref = MADE)
	{
		std::vector<Vehicle> out;
		for (float x = 0.0f; x <= a_to; x += 10.0f, a_now += FRAME) {
			if (const auto said = a_sender.Frame(In(x, a_base, a_ref), GONE, a_now); said.word) {
				out.push_back(*said.word);
			}
		}
		return out;
	}

	Drawn DrawnAt(float a_x, bool a_driving = true)
	{
		Drawn out{ .worldspace = WORLD, .at = { a_x, 0.0f, 0.0f } };
		if (a_driving) {
			out.vehicle = VehiclePose{ { 10.0f, 0.0f, -5.0f }, { 0.0f, 0.0f, 1.0f } };
		}
		return out;
	}

	Vehicle Driving(std::uint32_t a_sequence, std::uint32_t a_base = CAR) { return { .playerId = 1, .sequence = a_sequence, .base = a_base, .driving = true }; }
	Vehicle Parked(std::uint32_t a_sequence, float a_x) { return { .playerId = 1, .sequence = a_sequence, .base = CAR, .worldspace = WORLD, .position = { a_x, 0.0f, 0.0f } }; }

	std::vector<Vehicle> Heard(Fixture& a_f, PeerId a_peer)
	{
		REQUIRE(a_f.fake->Settle());
		std::vector<Vehicle> out;
		for (const auto& sent : a_f.fake->TakeSent(a_peer)) {
			if (Protocol::PeekType(sent.data) == MT::kVehicle) {
				const auto word = Protocol::DecodeVehicle(sent.data);
				REQUIRE(word);
				CHECK(sent.reliable);
				out.push_back(*word);
			}
		}
		return out;
	}
}

TEST("vehicle: a chair is never told, and furniture that went 64 units with its player is, with its place in each state")
{
	Sender sender;
	Time   now{ 1h };
	CHECK(Run(sender, In(0.0f), GONE, now, 10s).empty());
	CHECK(!sender.Frame(In(63.0f), GONE, now).state);
	const auto said = sender.Frame(In(64.0f), GONE, now);
	REQUIRE(said.word);
	CHECK(said.word->base == CAR);
	CHECK(said.word->driving);
	REQUIRE(said.state);
	CHECK((said.state->offset == std::array{ 10.0f, -5.0f, -20.0f }));
	CHECK(Run(sender, In(64.0f), GONE, now, 1s).empty());
	CHECK(Run(sender, In(64.0f), GONE, now, 10s).size() == 5);  // said again, for as long as it is so
}

TEST("vehicle: one of a kind that travelled once is told from the moment they get in")
{
	Sender sender;
	Time   now{ 1h };
	REQUIRE(Drive(sender, now, 100.0f).size() == 1);
	CHECK(Run(sender, std::nullopt, GONE, now, 1s).size() == 1);
	CHECK(sender.Frame(In(500.0f, CAR, MADE + 1), GONE, now).word);
	CHECK(!Sender{}.Frame(In(500.0f), GONE, now).word);

	// Not of furniture every game has: a plugin's chair on a ship that sailed makes no vehicle of the same chair ashore.
	Sender aboard;
	REQUIRE(Drive(aboard, now, 100.0f, CAR, 0x00012345).size() == 1);
	CHECK(Run(aboard, std::nullopt, GONE, now, 1s).size() == 1);
	CHECK(!aboard.Frame(In(500.0f, CAR, 0x00012346), GONE, now).word);
	CHECK(!aboard.Frame(In(500.0f, CAR, MADE), GONE, now).word);  // ... nor of one built at a settlement
	CHECK(!sender.Frame(In(500.0f, CAR, 0x00012345), GONE, now).state);  // and one of a known kind that every game has is told once it moves
}

TEST("vehicle: it stands where they got out, is said again when pushed, and is told gone once")
{
	Sender sender;
	Time   now{ 1h };
	REQUIRE(Drive(sender, now, 100.0f).size() == 1);
	std::uint32_t asked = 0;
	const auto    out = sender.Frame(std::nullopt, [&](std::uint32_t a_ref) { asked = a_ref; return std::optional{ At(100.0f, 0.5f) }; }, now);
	CHECK(asked == MADE);
	REQUIRE(out.word);
	CHECK(!out.word->driving);
	CHECK(out.word->worldspace == WORLD);
	CHECK(out.word->position[0] == 100.0f);
	CHECK(out.word->rotation[2] == 0.5f);
	CHECK(!out.state);
	CHECK(Run(sender, std::nullopt, [](std::uint32_t) { return std::optional{ At(102.0f, 0.51f) }; }, now, 1s).empty());  // a tremble
	CHECK(Run(sender, std::nullopt, LEFT_AT(150.0f), now, 100ms).size() == 1);
	CHECK(Run(sender, std::nullopt, LEFT_AT(200.0f), now, 200ms).size() <= 1);  // four a second at most
	int pushed = 0;
	for (int i = 0; i < 125; ++i, now += 8ms) {  // pushed along for a second
		pushed += sender.Frame(std::nullopt, LEFT_AT(200.0f + 5.0f * static_cast<float>(i)), now).word.has_value();
	}
	CHECK(pushed >= 3);
	CHECK(pushed <= 4);
	const auto gone = Run(sender, std::nullopt, GONE, now, 10s);
	REQUIRE(gone.size() == 1);
	CHECK(gone[0].base == 0);
}

TEST("vehicle: another one replaces it, a chair does not, and a new session or a load starts afresh")
{
	Sender sender;
	Time   now{ 1h };
	REQUIRE(Drive(sender, now, 100.0f).size() == 1);
	auto chair = In(100.0f, 0x00022222, 0x00033333);
	auto said = sender.Frame(chair, LEFT_AT(100.0f), now);
	REQUIRE(said.word);
	CHECK(said.word->base == CAR);
	CHECK(!said.word->driving);
	CHECK(!said.state);
	const auto truck = Drive(sender, now, 100.0f, TRUCK, MADE + 1);
	REQUIRE(!truck.empty());
	CHECK(truck.back().base == TRUCK);
	CHECK(truck.back().driving);

	sender.Loaded();
	said = sender.Frame(std::nullopt, LEFT_AT(100.0f), now);  // (another object under its number)
	REQUIRE(said.word);
	CHECK(said.word->base == 0);
	CHECK(said.word->sequence > truck.back().sequence);

	REQUIRE(Drive(sender, now, 100.0f).size() >= 1);
	// In a session again, the one they left standing is said afresh; one that went meanwhile is no news there.
	REQUIRE(Run(sender, std::nullopt, LEFT_AT(100.0f), now, 100ms).size() == 1);
	CHECK(!sender.Frame(std::nullopt, LEFT_AT(100.0f), now).word);
	const auto before = sender.Frame(std::nullopt, LEFT_AT(100.0f), now += 2s).word;
	REQUIRE(before);
	sender.Forget();
	said = sender.Frame(std::nullopt, LEFT_AT(100.0f), now);
	REQUIRE(said.word);
	CHECK(said.word->base == CAR);
	CHECK(!said.word->driving);
	CHECK(said.word->position[0] == 100.0f);
	CHECK(said.word->sequence > before->sequence);
	sender.Forget();
	CHECK(Run(sender, std::nullopt, GONE, now, 5s).empty());
	CHECK(Run(sender, std::nullopt, LEFT_AT(100.0f), now, 5s).empty());

	// The save has the chair they sit in elsewhere: it didn't travel there.
	Sender loaded;
	CHECK(!loaded.Frame(In(0.0f, CAR, 0x00012345), GONE, now).word);
	loaded.Loaded();
	CHECK(!loaded.Frame(In(500.0f, CAR, 0x00012345), GONE, now).word);
}

TEST("vehicle: nothing that can't be told is told")
{
	Sender sender;
	Time   now{ 1h };
	CHECK(Drive(sender, now, 200.0f, 0xFF000123).empty());  // furniture made as the game runs
	REQUIRE(Drive(sender, now, 200.0f).size() == 1);
	auto far = In(200.0f);
	far.player[1] = 100000.0f;
	CHECK(!sender.Frame(far, GONE, now).state);
	const auto said = sender.Frame(std::nullopt, LEFT_AT(NAN_F), now);  // no place to stand: gone
	REQUIRE(said.word);
	CHECK(said.word->base == 0);
}

TEST("vehicle: a friend's is shown with them as they are drawn, then where they left it, and goes on their word")
{
	Shown shown;
	Time  now{ 1h };
	CHECK(!shown.Now(1, DrawnAt(0.0f), false, now));  // which one it is hasn't come yet
	REQUIRE(shown.Hear(Driving(1), now));
	CHECK(!shown.Now(1, std::nullopt, false, now));  // ... nor where
	CHECK(!shown.Now(1, DrawnAt(0.0f, false), false, now));
	auto view = shown.Now(1, DrawnAt(100.0f), false, now);
	REQUIRE(view);
	CHECK(view->base == CAR);
	CHECK(view->driving);
	CHECK((view->place.pose.position == std::array{ 110.0f, 0.0f, -5.0f }));
	CHECK(view->place.pose.rotation[2] == 1.0f);
	CHECK(!shown.Now(2, DrawnAt(100.0f), false, now));  // it is player 1's

	// The word that they got out comes before the last of the drive is drawn.
	REQUIRE(shown.Hear(Parked(2, 300.0f), now));
	CHECK(shown.Now(1, DrawnAt(200.0f), false, now)->place.pose.position[0] == 210.0f);
	view = shown.Now(1, DrawnAt(290.0f, false), false, now);
	REQUIRE(view);
	CHECK(!view->driving);
	CHECK(view->place.pose.position[0] == 300.0f);
	CHECK(shown.Now(1, std::nullopt, false, now)->place.pose.position[0] == 300.0f);  // they may be anywhere

	CHECK(!shown.Hear(Driving(1), now));  // an old word
	REQUIRE(shown.Hear({ .playerId = 1, .sequence = 3 }, now));
	CHECK(!shown.Now(1, DrawnAt(290.0f), false, now));
}

TEST("vehicle: a friend's goes after five seconds without a word, stays put without states, and is another's at once")
{
	Shown shown;
	Time  now{ 1h };
	REQUIRE(shown.Hear(Driving(9), now));
	REQUIRE(shown.Now(1, DrawnAt(100.0f), false, now));
	CHECK(shown.Now(1, DrawnAt(100.0f, false), false, now)->place.pose.position[0] == 110.0f);
	CHECK(shown.Now(1, std::nullopt, false, now + 4999ms));
	CHECK(!shown.Now(1, DrawnAt(100.0f), false, now + 5s));
	REQUIRE(shown.Hear(Driving(1), now + 5s));  // their game started again

	REQUIRE(shown.Hear(Driving(2, TRUCK), now + 5s));
	CHECK(!shown.Now(1, std::nullopt, false, now + 5s));  // not the truck where the car was
	CHECK(shown.Now(1, DrawnAt(0.0f), false, now + 5s)->base == TRUCK);
	shown.Left(1);
	CHECK(!shown.Now(1, DrawnAt(0.0f), false, now + 5s));
	REQUIRE(shown.Hear(Driving(1), now + 5s));
	shown.Clear();
	CHECK(!shown.Now(1, DrawnAt(0.0f), false, now + 5s));
}

TEST("vehicle: a friend's stands while their game loads, however long, and goes five seconds after if it says nothing")
{
	Shown shown;
	Time  now{ 1h };
	REQUIRE(shown.Hear(Parked(1, 300.0f), now));
	CHECK(shown.Now(1, std::nullopt, false, now += 3s));
	for (int i = 0; i < 50; ++i) {
		CHECK(shown.Now(1, std::nullopt, true, now += 1s));
	}
	CHECK(shown.Now(1, std::nullopt, false, now + 4999ms));
	CHECK(!shown.Now(1, std::nullopt, false, now + 5s));
	CHECK(!shown.Now(1, std::nullopt, true, now + 5s));  // gone before a load, it doesn't come back with one
	CHECK(shown.Hear(Parked(1, 300.0f), now));  // and a game that started again is heard
}

TEST("vehicle: it is solid only once nobody is inside it, and lets out whoever is")
{
	Solid solid;
	Time  now{ 1h };
	CHECK(!solid.Frame({ .place = At(0.0f), .inside = true }, now));  // a load or a join put our player there
	CHECK(!solid.Frame({ .place = At(0.0f), .inside = true }, now += 10s));
	CHECK(solid.Frame({ .place = At(0.0f) }, now));
	CHECK(solid.Frame({ .place = At(0.0f), .inside = true }, now));
	CHECK(solid.Frame({ .place = At(0.0f), .inside = true }, now += 499ms));
	CHECK(solid.Frame({ .place = At(0.0f) }, now));  // brushed: counted afresh
	CHECK(solid.Frame({ .place = At(0.0f), .inside = true }, now += 499ms));
	CHECK(!solid.Frame({ .place = At(0.0f), .inside = true }, now += 500ms));
	CHECK(!solid.Frame({ .place = At(0.0f), .inside = true }, now += 1s));
	CHECK(solid.Frame({ .place = At(0.0f) }, now));
	// Standing on it, in its box or not.
	CHECK(solid.Frame({ .place = At(0.0f), .inside = true, .standing = true }, now));
	CHECK(solid.Frame({ .place = At(0.0f), .inside = true, .standing = true }, now += 10s));
	// A ferry one walks about in.
	CHECK(solid.Frame({ .place = At(0.0f), .inside = true, .hollow = true }, now));
	CHECK(solid.Frame({ .place = At(0.0f), .inside = true, .hollow = true }, now += 10s));
}

TEST("vehicle: a jump, a door and a pause in showing it make it solid afresh, and driving does not")
{
	Solid solid;
	Time  now{ 1h };
	REQUIRE(solid.Frame({ .place = At(0.0f) }, now));
	CHECK(solid.Frame({ .place = At(255.0f) }, now));
	CHECK(!solid.Frame({ .place = At(511.0f) }, now));  // put there with its body off
	CHECK(!solid.Frame({ .place = At(511.0f), .inside = true }, now));
	CHECK(solid.Frame({ .place = At(511.0f) }, now));
	auto inside = At(511.0f);
	inside.worldspace = 0;
	inside.cell = INDOORS;
	CHECK(!solid.Frame({ .place = inside }, now));
	CHECK(solid.Frame({ .place = inside }, now));
	CHECK(!solid.Frame({}, now));
	CHECK(!solid.Frame({ .place = inside, .inside = true }, now));
	CHECK(solid.Frame({ .place = inside }, now));
	solid.TakenOff();
	CHECK(!solid.Frame({ .place = inside, .inside = true }, now));
}

TEST("vehicle: whether a point is inside goes by how it is turned")
{
	const Box  box{ { -50.0f, -200.0f, 0.0f }, { 50.0f, 200.0f, 100.0f } };
	const auto within = [&](std::array<float, 3> a_angles, std::array<float, 3> a_point, float a_margin = 0.0f) {
		return Within(box, { { 1000.0f, 0.0f, 0.0f }, a_angles }, { 1000.0f + a_point[0], a_point[1], a_point[2] }, a_margin);
	};
	constexpr float QUARTER = std::numbers::pi_v<float> / 2;
	CHECK(within({}, { 0.0f, 190.0f, 50.0f }));
	CHECK(!within({}, { 190.0f, 0.0f, 50.0f }));
	CHECK(!within({}, { 0.0f, 0.0f, -1.0f }));
	CHECK(within({}, { 0.0f, 0.0f, -1.0f }, 2.0f));
	CHECK(within({ 0.0f, 0.0f, QUARTER }, { 190.0f, 0.0f, 50.0f }));
	CHECK(!within({ 0.0f, 0.0f, QUARTER }, { 0.0f, 190.0f, 50.0f }));
	// Headings go clockwise: turned an eighth, its nose points where x and y both grow.
	CHECK(within({ 0.0f, 0.0f, QUARTER / 2 }, { 130.0f, 130.0f, 50.0f }));
	CHECK(!within({ 0.0f, 0.0f, QUARTER / 2 }, { -130.0f, 130.0f, 50.0f }));
	CHECK(!within({}, { NAN_F, 0.0f, 50.0f }));
}

TEST("vehicle: the message comes back as it went, and one that makes no sense is refused")
{
	for (const auto& word : { Driving(5), Parked(6, 100.0f), Vehicle{ .playerId = 1, .sequence = 7 } }) {
		const auto back = Protocol::DecodeVehicle(Protocol::Encode(word));
		REQUIRE(back);
		CHECK(*back == word);
	}
	const auto refused = [](auto&& a_spoil) {
		auto word = Parked(1, 100.0f);
		a_spoil(word);
		CHECK(!Protocol::DecodeVehicle(Protocol::Encode(word)));
	};
	refused([](Vehicle& m) { m.base = 0xFF000123; });
	refused([](Vehicle& m) { m.cell = INDOORS; });
	refused([](Vehicle& m) { m.worldspace = 0; });
	refused([](Vehicle& m) { m.position[1] = NAN_F; });
	refused([](Vehicle& m) { m.position[0] = 1.0e9f; });
	refused([](Vehicle& m) { m.rotation[0] = std::numeric_limits<float>::infinity(); });
	refused([](Vehicle& m) { m = Driving(1, 0xFF000123); });
	auto bytes = Protocol::Encode(Driving(1));
	bytes.back() = 2;
	CHECK(!Protocol::DecodeVehicle(bytes));
	bytes = Protocol::Encode(Driving(1));
	bytes.push_back(0);
	CHECK(!Protocol::DecodeVehicle(bytes));
}

TEST("vehicle: a player's state carries it both ways, costs a byte without one, and is refused with one out of reach")
{
	Protocol::PlayerState state{ .sequence = 3, .worldspace = WORLD };
	const auto            without = Protocol::Encode(state).size();
	CHECK(!Protocol::DecodePlayerState(Protocol::Encode(state))->vehicle);
	state.vehicle = VehiclePose{ { 1.0f, 2.0f, 3.0f }, { 0.1f, 0.2f, 0.3f } };
	CHECK(Protocol::Encode(state).size() == without + 24);
	CHECK(Protocol::DecodePlayerState(Protocol::Encode(state))->vehicle == state.vehicle);
	for (const float bad : { NAN_F, 20000.0f, -20000.0f }) {
		auto spoilt = state;
		spoilt.vehicle->offset[2] = bad;
		CHECK(!Protocol::DecodePlayerState(Protocol::Encode(spoilt)));
		spoilt = state;
		spoilt.vehicle->rotation[1] = bad;
		CHECK(!Protocol::DecodePlayerState(Protocol::Encode(spoilt)));
	}
}

TEST("vehicle: between two states it turns the short way, in step with its driver")
{
	const auto state = [](float a_x, float a_heading) {
		Protocol::PlayerState out{ .worldspace = WORLD, .x = a_x };
		out.vehicle = VehiclePose{ { a_x / 10.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, a_heading } };
		return out;
	};
	StateBuffer::Buffer buffer;
	const Time  start{ 1h };
	for (int i = 0; i < 20; ++i) {
		auto next = state(static_cast<float>(i) * 10.0f, i % 2 == 0 ? 3.1f : -3.1f);
		next.sequence = static_cast<std::uint32_t>(i + 1);
		buffer.Push(next, start + i * 50ms);
	}
	int seen = 0;
	for (auto now = start + 500ms; now < start + 900ms; now += 7ms) {
		const auto drawn = buffer.Sample(now);
		REQUIRE(drawn);
		REQUIRE(drawn->state.vehicle);
		CHECK(std::abs(drawn->state.vehicle->offset[0] - drawn->state.x / 10.0f) < 0.6f);
		CHECK(std::abs(std::remainder(drawn->state.vehicle->rotation[2] - std::numbers::pi_v<float>, 2 * std::numbers::pi_v<float>)) < 0.05f);
		++seen;
	}
	CHECK(seen > 50);
}

TEST("vehicle: the server passes it on as the sender's, keeps the newest for whoever joins, and nothing old")
{
	Fixture f;
	f.HoldClock();
	const auto alice = f.Join(1, Fixture::MakeHello("Alice"));
	const auto bob = f.Join(2, Fixture::MakeHello("Bob"));
	REQUIRE(alice);
	REQUIRE(bob);
	const auto say = [&](Vehicle a_word) { f.fake->Deliver(1, Protocol::Encode(a_word)); };
	say({ .sequence = 1 });
	CHECK(Heard(f, 2).empty());  // she had none
	auto word = Driving(2);
	word.playerId = bob->playerId;  // whoever it names
	say(word);
	word.playerId = alice->playerId;
	auto heard = Heard(f, 2);
	REQUIRE(heard.size() == 1);
	CHECK(heard[0] == word);
	CHECK(Heard(f, 1).empty());
	say(Driving(2));
	say(Driving(1));
	CHECK(Heard(f, 2).empty());

	say(Parked(3, 70.0f));
	REQUIRE(f.Join(3, Fixture::MakeHello("Carol")));
	heard = Heard(f, 3);
	REQUIRE(heard.size() == 1);
	CHECK(heard[0].playerId == alice->playerId);
	CHECK(heard[0].position[0] == 70.0f);
	Heard(f, 2);
	say({ .sequence = 4 });
	say({ .sequence = 5 });
	CHECK(Heard(f, 2).size() == 1);
	REQUIRE(f.Join(4, Fixture::MakeHello("Dave")));
	CHECK(Heard(f, 4).empty());

	// One her game stopped speaking of is shown nowhere, so a joiner isn't told of it.
	say(Driving(6));
	REQUIRE(Heard(f, 2).size() == 1);
	f.fake->Drop(4);
	f.Advance(5s);
	REQUIRE(f.Join(5, Fixture::MakeHello("Erin")));
	CHECK(Heard(f, 5).empty());
	f.fake->Drop(5);

	// ... but one whose driver's game loads is: it says nothing until that is over.
	const auto load = [&] { f.fake->Deliver(1, Protocol::Encode(Protocol::Loading{ .lastSequence = 100 }, MT::kReportLoading)); };
	load();  // not one that went quiet before
	REQUIRE(f.Join(6, Fixture::MakeHello("Frank")));
	CHECK(Heard(f, 6).empty());
	f.fake->Drop(6);
	say(Driving(7));
	load();
	REQUIRE(f.fake->Settle());
	f.Advance(30s);
	REQUIRE(f.Join(7, Fixture::MakeHello("Grace")));
	CHECK(Heard(f, 7).size() == 1);
	f.fake->Drop(7);
	f.Advance(31s);
	REQUIRE(f.Join(8, Fixture::MakeHello("Heidi")));
	CHECK(Heard(f, 8).empty());
}

TEST("vehicle: one of a player who left is told to nobody, a flood is cut, and one not in yet says nothing")
{
	Fixture f;
	f.HoldClock();
	REQUIRE(f.Join(1, Fixture::MakeHello("Alice")));
	REQUIRE(f.Join(2, Fixture::MakeHello("Bob")));
	for (std::uint32_t i = 1; i <= 500; ++i) {
		f.fake->Deliver(1, Protocol::Encode(Driving(i)));
	}
	CHECK(Heard(f, 2).size() == Protocol::VEHICLE_BURST);
	f.fake->Deliver(1, Protocol::Encode(Vehicle{ .sequence = 501 }));
	CHECK(Heard(f, 2).size() == 1);  // its end always goes on
	f.Advance(1s);
	f.fake->Deliver(1, Protocol::Encode(Driving(502)));
	CHECK(Heard(f, 2).size() == 1);
	CHECK(!f.Logged("sends too many events"));
	f.fake->Drop(1);
	REQUIRE(f.Join(3, Fixture::MakeHello("Carol")));
	CHECK(Heard(f, 3).empty());
	f.fake->Connect(4);
	f.fake->Deliver(4, Protocol::Encode(Driving(1)));
	CHECK(Heard(f, 2).empty());
}

TEST("vehicle: one driven fast stays solid through a slow frame, and 256 units is still a jump for a parked one")
{
	Time now{ 1h };
	{
		Solid solid;
		REQUIRE(solid.Frame({ .place = At(0.0f), .driving = true }, now));
		CHECK(solid.Frame({ .place = At(340.0f), .driving = true }, now));  // 5100 a second at 15 frames a second
		CHECK(solid.Frame({ .place = At(340.0f + 1023.0f), .driving = true }, now));
		CHECK(!solid.Frame({ .place = At(340.0f + 2047.0f), .driving = true }, now));
	}
	{
		Solid solid;
		REQUIRE(solid.Frame({ .place = At(0.0f) }, now));
		CHECK(!solid.Frame({ .place = At(256.0f) }, now));
	}
	{
		Solid solid;  // got in or out at the moment it was put elsewhere: not driven through it
		REQUIRE(solid.Frame({ .place = At(0.0f), .driving = true }, now));
		CHECK(!solid.Frame({ .place = At(300.0f) }, now));
		REQUIRE(solid.Frame({ .place = At(300.0f) }, now));
		CHECK(!solid.Frame({ .place = At(600.0f), .driving = true }, now));
	}
}

TEST("vehicle: taken off for a save it is solid again at once under whoever stood on it, and only for a moment")
{
	Solid solid;
	Time  now{ 1h };
	REQUIRE(solid.Frame({ .place = At(0.0f), .standing = true }, now));
	solid.TakenOff();
	CHECK(!solid.IsSolid());
	CHECK(solid.Frame({ .place = At(0.0f), .inside = true }, now += 499ms));
	solid.TakenOff();
	CHECK(!solid.Frame({ .place = At(0.0f), .inside = true }, now += 1ms));
	// It jumped from under them: where it went, they never stood on it.
	Solid other;
	REQUIRE(other.Frame({ .place = At(0.0f), .standing = true }, now));
	CHECK(!other.Frame({ .place = At(300.0f), .inside = true }, now));
	CHECK(!other.Frame({ .place = At(300.0f), .inside = true }, now));
}

TEST("vehicle: whether a point is inside goes by its nose as the engine turns it")
{
	// The nose is the furniture's own y axis: pitched up a quarter, a long one's nose is overhead.
	const Box       box{ { -50.0f, -200.0f, 0.0f }, { 50.0f, 200.0f, 100.0f } };
	constexpr float QUARTER = std::numbers::pi_v<float> / 2;
	for (const auto& angles : { std::array{ QUARTER, 0.0f, 0.0f }, std::array{ 0.3f, -0.4f, 1.1f }, std::array{ -0.6f, 0.2f, -2.5f } }) {
		const auto turn = ObjectShare::FromAngles(angles);
		const auto at = [&](float a_x, float a_y, float a_z) {
			std::array<float, 3> out{};
			for (std::size_t i = 0; i < 3; ++i) {
				out[i] = turn[0][i] * a_x + turn[1][i] * a_y + turn[2][i] * a_z;  // the matrix as VehicleModels writes it to the node
			}
			return out;
		};
		CHECK(Within(box, { {}, angles }, at(45.0f, 195.0f, 95.0f), 0.0f));
		CHECK(!Within(box, { {}, angles }, at(45.0f, 205.0f, 95.0f), 0.0f));
		CHECK(!Within(box, { {}, angles }, at(-55.0f, -195.0f, 5.0f), 0.0f));
	}
}

TEST("vehicle: whose are shown are those told of and not told gone")
{
	Shown      shown;
	const Time now{ 1h };
	REQUIRE(shown.Hear(Parked(1, 300.0f), now));
	auto other = Parked(1, 300.0f);
	other.playerId = 9;
	REQUIRE(shown.Hear(other, now));
	std::vector<std::uint32_t> players;
	const auto                 look = [&] { players.clear(); shown.Each([&](std::uint32_t a_player, std::uint32_t) { players.push_back(a_player); }); };
	look();
	CHECK(players.size() == 2);
	other.sequence = 2;
	other.base = 0;
	REQUIRE(shown.Hear(other, now));
	look();
	REQUIRE(players.size() == 1);
	CHECK(players[0] != 9);
}

TEST("vehicle: a driver's stand-in faces where the nose points, uphill and tilted too")
{
	constexpr float QUARTER = std::numbers::pi_v<float> / 2;
	for (const float heading : { -3.0f, -1.2f, 0.0f, 0.7f, 2.9f }) {
		CHECK(std::abs(HeadingOf({ 0.0f, 0.0f, heading }) - heading) < 1e-4f);
	}
	// East is a quarter turn clockwise from north, as a player's own heading is told.
	const auto nose = ObjectShare::FromAngles({ 0.4f, -0.3f, QUARTER })[1];
	CHECK(std::abs(std::sin(HeadingOf({ 0.4f, -0.3f, QUARTER })) - nose[0] / std::hypot(nose[0], nose[1])) < 1e-4f);
	CHECK(nose[0] > 0.8f);
}

TEST("vehicle: the driver's stand-in sits while they drive one shown here, and gets up as that ends")
{
	using Do = Sitting::Do;
	Sitting    sitting;
	Time       now{ 1h };
	const auto frame = [&](bool a_drives, bool a_able, std::uint32_t a_figure = 7, bool a_lingers = false) {
		return sitting.Frame({ .figure = a_figure, .drives = a_drives, .able = a_able, .lingers = a_lingers }, now);
	};
	CHECK(frame(false, true) == Do::kNothing);
	CHECK(frame(true, false) == Do::kNothing);  // in furniture yet, in power armor, down
	CHECK(frame(true, true, 0) == Do::kNothing);
	REQUIRE(frame(true, true) == Do::kPlay);
	CHECK(!sitting.Sits());
	sitting.Asked(false, now);  // refused: at a calm pace
	CHECK(frame(true, true) == Do::kNothing);
	now += 1999ms;
	CHECK(frame(true, true) == Do::kNothing);
	now += 1ms;
	REQUIRE(frame(true, true) == Do::kPlay);
	sitting.Asked(true, now);
	CHECK(sitting.Sits());
	CHECK(!sitting.Idle());
	now += 10s;
	CHECK(frame(true, true) == Do::kNothing);  // once
	// Another stand-in of theirs begins anew, with no stop for the one that is gone.
	REQUIRE(frame(true, true, 8) == Do::kPlay);
	sitting.Asked(true, now);
	CHECK(frame(true, false, 8) == Do::kStop);  // they go down
	CHECK(!sitting.Sits());
	REQUIRE(frame(true, true, 8) == Do::kPlay);
	sitting.Asked(true, now);
	REQUIRE(frame(false, true, 8) == Do::kStop);
	CHECK(frame(false, true, 8, true) == Do::kNothing);  // looked at again a moment later
	CHECK(!sitting.Idle());
	now += 300ms;
	CHECK(frame(false, true, 8, false) == Do::kNothing);
	now += 300ms;
	CHECK(frame(false, true, 8, true) == Do::kStop);  // its file came in late
	for (int i = 0; i < 10; ++i) {
		now += 300ms;
		static_cast<void>(frame(false, true, 8));
	}
	CHECK(sitting.Idle());
	now += 1s;
	CHECK(frame(false, true, 8, true) == Do::kNothing);
}

TEST("vehicle: its bodies are of the driver's collision group while they drive, and of their own once parked, set only on a change")
{
	using Set = std::optional<std::uint32_t>;
	Group group;
	CHECK(group.Next(true, 5) == std::nullopt);  // not in the world
	group.Added(40);
	CHECK(group.Next(false, 0) == std::nullopt);
	CHECK(group.Next(true, 0) == std::nullopt);  // no controller yet: never 0
	CHECK(group.Next(true, 5) == Set{ 5 });
	CHECK(group.Next(true, 5) == std::nullopt);
	CHECK(group.Next(true, 0) == std::nullopt);
	CHECK(group.Has() == 5);
	CHECK(group.Next(true, 6) == Set{ 6 });  // another stand-in
	CHECK(group.Next(false, 6) == Set{ 40 });
	CHECK(group.Next(false, 6) == std::nullopt);
	CHECK(group.Removed() == std::nullopt);  // it has its own
	CHECK(group.Next(true, 5) == std::nullopt);
	group.Added(0);  // unknown: it couldn't be put back
	CHECK(group.Next(true, 5) == std::nullopt);
}

namespace
{
	std::string PluginCodeOf(std::string_view a_file)
	{
		if (const auto root = SourceTree::Root()) {
			for (auto& [file, code] : SourceTree::PluginCode(*root)) {
				if (file == a_file) {
					std::erase(code, '\r');
					return code;
				}
			}
		}
		return {};
	}

	std::string Function(const std::string& a_code, std::string_view a_start, std::string_view a_end = "\n\t}\n")
	{
		const auto at = a_code.find(a_start);
		return at == std::string::npos ? std::string{} : a_code.substr(at, a_code.find(a_end, at) - at);
	}
}

// Our copies hang in the cells' 3D with bodies in the physics world: every way out of the world takes them off.
TEST("vehicle: the copies come off before a save, a load and the session's end, after a load, at the exit, and as a player leaves")
{
	const auto session = PluginCodeOf("src/net/Session.cpp");
	REQUIRE(!session.empty());
	CHECK(Function(session, "void OnBeforeSaveOrLoad(bool a_load, std::string_view a_save)").find("VehicleModels::DropAll();") != std::string::npos);
	CHECK(Function(session, "void OnGameLoaded(bool a_newGame)").find("VehicleModels::OnGameLoaded();") != std::string::npos);
	CHECK(Function(session, "void OnDisconnected()", "\n\t\t}\n").find("VehicleModels::Release();") != std::string::npos);
	const auto shutdown = Function(session, "void Shutdown()");
	REQUIRE(shutdown.find("VehicleModels::AtExit();") != std::string::npos);
	CHECK(shutdown.find("VehicleModels::AtExit();") < shutdown.find("client->Disconnect();"));
	CHECK(session.find("VehicleModels::OnPlayerLeft(msg->playerId);") != std::string::npos);
	REQUIRE(session.find("&DoVehicles,") != std::string::npos);
	CHECK(session.find("&DoRemotePlayers,") < session.find("&DoVehicles,"));  // which has where their drivers are drawn
}

TEST("vehicle: the main menu and a player in no cell take the copies off too, and bodies leave the world before anything is let go")
{
	const auto code = PluginCodeOf("src/game/VehicleModels.cpp");
	REQUIRE(!code.empty());
	const auto frame = Function(code, "\n\tvoid Frame()");
	const auto menu = frame.find("OpenMenus::MainMenuOpen() || UiMainMenuEntry::MainMenuThere()");
	REQUIRE(menu != std::string::npos);
	CHECK(menu < frame.find("Hud::LoadingScreenUp()"));  // or a loading screen on the way there would leave them
	CHECK(frame.find("if (!here) {\n\t\t\tTakeAllOff(") != std::string::npos);
	const auto off = Function(code, "void TakeOff(", "\n\t\t}\n");
	CHECK(off.find("GoSoft(") < off.find("Unhang("));
	const auto drop = Function(code, "\n\tvoid DropAll()");
	CHECK(drop.find("TakeOff(vehicle);") < drop.find("parkedWorlds.push_back("));
	CHECK(drop.find("FreeParked") == std::string::npos);  // it may run on the load's thread
	CHECK(drop.find(".clear()") == std::string::npos);
	// Nothing of it is ever a reference: the mod can't find it and no save holds it.
	CHECK(code.find("PlaceObjectAtMe") == std::string::npos);
	CHECK(code.find("CreateReference") == std::string::npos);
}

TEST("vehicle: taken out and put back while it is driven, it is of its own group again once parked")
{
	using Set = std::optional<std::uint32_t>;
	// A body keeps the last group it was given while it is out of the world.
	std::uint32_t body = 40;
	Group         group;
	const auto    set = [&](const Set& a_group) { body = a_group.value_or(body); };
	group.Added(body);
	set(group.Next(true, 5));
	REQUIRE(body == 5);
	for (int i = 0; i < 2; ++i) {  // a jump, a save
		set(group.Removed());
		CHECK(body == 40);
		group.Added(body);
		set(group.Next(true, 5));
		CHECK(body == 5);
	}
	set(group.Next(false, 5));
	CHECK(body == 40);
	CHECK(group.Removed() == std::nullopt);
	CHECK(group.Removed() == std::nullopt);
	// And it is set while the bodies are still in the world.
	const auto code = PluginCodeOf("src/game/VehicleModels.cpp");
	const auto soft = Function(code, "void GoSoft(", "\n\t\t}\n");
	REQUIRE(soft.find("SetGroup(") != std::string::npos);
	CHECK(soft.find("SetGroup(") < soft.find("RemoveObjects("));
}

TEST("vehicle: their Pip-Boy is not raised over the driver's pose")
{
	const auto code = PluginCodeOf("src/game/RemotePlayers.cpp");
	const auto ready = Function(code, "pipboyFacts.ready =", ";");
	CHECK(ready.find("!VehicleModels::Sits(remote.id)") != std::string::npos);
}

TEST("vehicle: the world is locked while a collision group is set, and never while bodies go in or out, which lock it themselves")
{
	const auto code = PluginCodeOf("src/game/VehicleModels.cpp");
	REQUIRE(!code.empty());
	const auto count = [](std::string_view a_in, std::string_view a_what) {
		int out = 0;
		for (auto at = a_in.find(a_what); at != std::string_view::npos; at = a_in.find(a_what, at + 1)) {
			++out;
		}
		return out;
	};
	// The copy's bodies, and those of a stand-in while we have a vehicle of our own: nowhere else.
	for (const auto* name : { "void SetGroup(", "void KeepBodies(" }) {
		const auto group = Function(code, name, "\n\t\t}\n");
		CHECK(count(group, "SetCollisionGroup(") == 1);
		CHECK(count(group, "WorldLock lock{") == 1);
		CHECK(group.find("const WorldLock lock{") < group.find("SetCollisionGroup("));
		CHECK(group.find("Objects(") == std::string::npos);
	}
	CHECK(count(code, "SetCollisionGroup(") == 2);
	CHECK(count(code, "WorldLock lock{") == 2);
	// The lock is Collisions.h's, for all that change a filter.
	CHECK(Function(PluginCodeOf("src/game/Collisions.h"), "~WorldLock()", "\n\t\t}\n").find("unlock(world)") != std::string::npos);
	const auto ward = Function(PluginCodeOf("src/game/RaidWard.cpp"), "void SetTouchable(", "\n\t\t}\n");
	REQUIRE(ward.find("SetCollisionFilterInfo(") != std::string::npos);
	CHECK(ward.find("WorldLock lock{") < ward.find("SetCollisionFilterInfo("));
}

TEST("vehicle: where the driver's hips rest is told once they sit still, again when they sit otherwise, and not of the seat before")
{
	using At = std::array<float, 3>;
	Sender     sender;
	Time       now{ 1h };
	Drive(sender, now, 100.0f);
	const auto sit = [&](std::optional<At> a_hips, VehicleRules::Clock::duration a_for, std::uint32_t a_ref = MADE) {
		auto seated = In(100.0f, CAR, a_ref);
		seated.hips = a_hips;
		return Run(sender, seated, GONE, now, a_for);
	};
	for (const auto& word : sit(At{ 0.0f, -30.0f, 60.0f }, 900ms)) {  // climbing in
		CHECK(!word.hips);
	}
	auto words = sit(At{ 1.0f, -3.0f, 34.0f }, 1500ms);
	REQUIRE(!words.empty());
	REQUIRE(words.back().hips);
	CHECK((*words.back().hips == At{ 1.0f, -3.0f, 34.0f }));
	CHECK(std::ranges::count_if(words, [](const Vehicle& w) { return w.hips.has_value(); }) == 1);
	// A sway is no news, and neither is a look that shows none (first person): it stays as told.
	for (const auto& word : sit(At{ 1.5f, -2.0f, 34.5f }, 5s)) {
		CHECK(word.hips == words.back().hips);
	}
	for (const auto& word : sit(std::nullopt, 5s)) {
		CHECK(word.hips == words.back().hips);
	}
	for (const auto& word : sit(At{ NAN_F, 0.0f, 0.0f }, 5s)) {
		CHECK(word.hips == words.back().hips);
	}
	const auto leant = sit(At{ 1.0f, 8.0f, 34.0f }, 2s);
	REQUIRE(!leant.empty());
	CHECK((leant.back().hips == At{ 1.0f, 8.0f, 34.0f }));
	// Another of the kind, in first person from the start: they sit there as they did in the last one. Of another kind nothing is known.
	const auto other = sit(std::nullopt, 3s, MADE + 1);
	REQUIRE(!other.empty());
	CHECK((other.back().hips == At{ 1.0f, 8.0f, 34.0f }));
	auto truck = In(100.0f, TRUCK, MADE + 2);
	CHECK(std::ranges::none_of(Run(sender, truck, GONE, now, 3s), [](const Vehicle& w) { return w.hips.has_value(); }));
}

TEST("vehicle: in first person the driver is put elsewhere in it, and their hips are told where they were seen")
{
	Sender     sender;
	using At = std::array<float, 3>;
	Time       now{ 1h };
	const auto sit = [&](At a_player, std::optional<At> a_hips) {
		Seated seated{ .ref = MADE, .base = 0x0200A800, .place = { .worldspace = 0x3C, .pose = { { 100.0f, 200.0f, 0.0f }, { 0.0f, 0.0f, 1.5707963f } } }, .player = a_player, .hips = a_hips };
		for (int i = 0; i < 20; ++i) {
			now += 100ms;
			(void)sender.Frame(seated, [](std::uint32_t) -> std::optional<Place> { return std::nullopt; }, now);
		}
	};
	const auto told = [&] { return sender.HipsTold().value_or(At{}); };
	sit({ 84.0f, 200.0f, 31.0f }, std::nullopt);
	CHECK(!sender.HipsTold());  // never seen: unknown
	sit({ 84.0f, 200.0f, 31.0f }, At{ 1.0f, 0.0f, 36.0f });
	CHECK(Apart(told(), { 1.0f, 0.0f, 36.0f }) < 0.01f);
	sit({ 64.0f, 200.0f, 20.0f }, std::nullopt);  // it faces east: 20 back and 11 down
	CHECK(Apart(told(), { 1.0f, 20.0f, 47.0f }) < 0.01f);
	sit({ 84.0f, 200.0f, 31.0f }, At{ 1.0f, 0.0f, 36.0f });
	CHECK(Apart(told(), { 1.0f, 0.0f, 36.0f }) < 0.01f);
}

TEST("vehicle: the hips come back as they went, through the server too, and are refused out of reach or for a parked one")
{
	auto word = Driving(5);
	word.hips = { 1.0f, -3.0f, 34.0f };
	CHECK(Protocol::DecodeVehicle(Protocol::Encode(word)) == word);
	for (const float bad : { NAN_F, 257.0f, -257.0f }) {
		auto spoilt = word;
		(*spoilt.hips)[1] = bad;
		CHECK(!Protocol::DecodeVehicle(Protocol::Encode(spoilt)));
	}
	auto bytes = Protocol::Encode(Driving(5));
	bytes[bytes.size() - 2] = 2;  // driving
	CHECK(!Protocol::DecodeVehicle(bytes));
	auto parked = Parked(6, 100.0f);
	parked.hips = word.hips;
	CHECK(!Protocol::IsSaneVehicle(parked));
	Shown shown;
	Time  now{ 1h };
	CHECK(!shown.HipsOf(1));
	shown.Hear(word, now);
	CHECK(shown.HipsOf(1) == word.hips);
	shown.Hear(Parked(6, 100.0f), now);
	CHECK(!shown.HipsOf(1));
}

TEST("vehicle: the stand-in is put so that its hips are where its driver's are, whichever way it faces, gently, and never far")
{
	using At = std::array<float, 3>;
	const At   theirs{ 0.0f, -3.0f, 34.0f }, ours{ 1.0f, -27.0f, 33.0f };
	for (const float heading : { 0.0f, 0.9f, 2.8f, -2.0f }) {
		Shift shift;
		Time  now{ 1h };
		float before = 0.0f;
		for (int i = 0; i < 60; ++i, now += FRAME) {
			const float gone = Apart(shift.Frame(theirs, ours, now), At{});
			CHECK(gone - before <= SHIFT_SPEED * 0.016f + 0.001f);
			before = gone;
		}
		const auto put = Turned(shift.Now(), heading);
		const auto sat = Turned(ours, heading), wanted = Turned(theirs, heading);
		CHECK(Apart(At{ put[0] + sat[0], put[1] + sat[1], put[2] + sat[2] }, wanted) < 0.01f);
	}
	// As a heading is told: ahead is north at none, east at a quarter turn, and right is a quarter turn on from it.
	constexpr float QUARTER = std::numbers::pi_v<float> / 2;
	CHECK(Apart(Turned({ 0.0f, 10.0f, 2.0f }, QUARTER), At{ 10.0f, 0.0f, 2.0f }) < 0.001f);
	CHECK(Apart(Turned({ 10.0f, 0.0f, 0.0f }, 0.0f), At{ 10.0f, 0.0f, 0.0f }) < 0.001f);
	CHECK(Apart(Turned({ 10.0f, 0.0f, 0.0f }, QUARTER), At{ 0.0f, -10.0f, 0.0f }) < 0.001f);
	const auto settled = [](std::optional<At> a_told, std::optional<At> a_own) {
		Shift shift;
		Time  now{ 1h };
		for (int i = 0; i < 200; ++i, now += FRAME) {
			shift.Frame(a_told, a_own, now);
		}
		return shift.Now();
	};
	CHECK(settled(std::nullopt, ours) == At{});
	CHECK(settled(theirs, std::nullopt) == At{});
	CHECK(settled(At{ 0.0f, 60.0f, 34.0f }, ours) == At{});            // further than any seat's pose
	CHECK((settled(At{ 0.0f, -3.0f, 68.0f }, ours) == At{ -1.0f, 24.0f, 0.0f }));  // they stand at the wheel: not up in the air
}

TEST("vehicle: the driver's stand-in sits down once its weapon is away for a moment, or after six seconds of waiting")
{
	using Do = Sitting::Do;
	const auto playedAfter = [](VehicleRules::Clock::duration a_away) {
		Sitting    sitting;
		const Time start{ 1h };
		for (Time now = start; now < start + 20s; now += FRAME) {
			if (sitting.Frame({ .figure = 7, .drives = true, .able = true, .armed = now - start < a_away }, now) == Do::kPlay) {
				return std::chrono::duration_cast<std::chrono::milliseconds>(now - start);
			}
		}
		return std::chrono::milliseconds{ -1 };
	};
	CHECK(playedAfter(0ms) == 0ms);
	const auto away = playedAfter(800ms);
	CHECK(away >= 1200ms);
	CHECK(away <= 1400ms);
	const auto never = playedAfter(1h);
	CHECK(never >= 6s);
	CHECK(never <= 6100ms);
	// One that sits is not got up by it.
	Sitting sitting;
	Time    now{ 1h };
	REQUIRE(sitting.Frame({ .figure = 7, .drives = true, .able = true }, now) == Do::kPlay);
	sitting.Asked(true, now);
	CHECK(sitting.Frame({ .figure = 7, .drives = true, .able = true, .armed = true }, now += 1s) == Do::kNothing);
}

TEST("vehicle: a stand-in whose hips show another pose is asked again, three times a drive, once the file had time to load")
{
	using Do = Sitting::Do;
	const auto asks = [](float a_hips) {
		Sitting sitting;
		int     plays = 0;
		Time    at{ 1h };
		for (Time now = at; now < at + 60s; now += FRAME) {
			const auto what = sitting.Frame({ .figure = 7, .drives = true, .able = true, .hips = sitting.Sits() ? std::optional{ a_hips } : std::nullopt }, now);
			if (what == Do::kPlay) {
				++plays;
				sitting.Asked(true, now);
				CHECK(sitting.Frame({ .figure = 7, .drives = true, .able = true, .hips = a_hips }, now + 2s) == Do::kNothing);
			}
		}
		CHECK(sitting.Sits());
		CHECK(sitting.Retakes() == plays - 1);
		return plays;
	};
	CHECK(asks(34.0f) == 1);
	CHECK(asks(50.0f) == 4);
}

TEST("vehicle: a kind known from before, its Seat heard after it is shown or before, never gets its driver's stand-in up")
{
	using Do = Sitting::Do;
	for (const int seatAt : { 0, 3, 10 }) {
		for (const int shownAt : { 0, 3, 10 }) {
			Sitting sitting;
			Time    now{ 1h };
			bool    held = false;
			int     plays = 0, stops = 0;
			for (int i = 0; i < 100; ++i, now += FRAME) {
				const bool drives = i >= shownAt;
				if (i >= seatAt) {
					held = StandInSeat::Choose({ .wanted = true, .near = true, .vehicle = drives }) == StandInSeat::Act::kHold;
				}
				const auto what = sitting.Frame({ .figure = 7, .drives = drives, .able = !held }, now);
				plays += what == Do::kPlay;
				stops += what == Do::kStop;
				if (what == Do::kPlay) {
					sitting.Asked(true, now);
				}
			}
			CHECK(plays == 1);
			CHECK(stops == 0);
			CHECK(sitting.Sits());
		}
	}
}

TEST("vehicle: a car of several pieces lets out whoever is stuck in it, a ferry doesn't, and a jump on either is no being stuck")
{
	const Box car{ { -104.0f, -281.0f, 0.0f }, { 104.0f, 226.0f, 122.0f } }, ferry{ { -634.0f, -1010.0f, 0.0f }, { 634.0f, 1010.0f, 1022.0f } };
	CHECK(!WalkedIn(car, false));
	CHECK(!WalkedIn(car, true));
	CHECK(WalkedIn(ferry, false));
	CHECK(!WalkedIn(ferry, true));
	CHECK(WalkedIn({ {}, { NAN_F, NAN_F, NAN_F } }, false));
	Solid solid;
	Time  now{ 1h };
	REQUIRE(solid.Frame({ .place = At(0.0f) }, now));
	REQUIRE(solid.Frame({ .place = At(0.0f), .inside = true, .standing = true }, now += FRAME));
	for (int i = 0; i < 100; ++i) {
		CHECK(solid.Frame({ .place = At(0.0f), .inside = true }, now += FRAME));  // 1.6 s off its bed
	}
	now += 500ms;
	static_cast<void>(solid.Frame({ .place = At(0.0f), .inside = true }, now));
	CHECK(!solid.Frame({ .place = At(0.0f), .inside = true }, now += 510ms));  // not coming down: stuck
}

TEST("vehicle: the game's side asks for the hips, the shift and the seat's vehicle where the rules expect them")
{
	const auto friends = PluginCodeOf("src/game/RemotePlayers.cpp");
	CHECK(friends.find("facts.vehicle = a_player.seat && VehicleModels::Shows(a_player.id, a_player.seat->base);") != std::string::npos);
	CHECK(friends.find("VehicleRules::Turned(VehicleModels::ShiftOf(remote.id), heading)") != std::string::npos);
	const auto models = PluginCodeOf("src/game/VehicleModels.cpp");
	const auto seat = Function(models, "void Seat(", "\n\t\t}\n");
	CHECK(seat.find(".armed = armed") != std::string::npos);
	CHECK(seat.find(".hips = high") != std::string::npos);
	CHECK(seat.find("hips.Forget()") < seat.find("hips.Look("));
	const auto ours = Function(models, "std::string DescribeOurs()", "\n\t}\n");
	REQUIRE(!ours.empty());
	for (const auto* changes : { "Set", "AddObjects", "RemoveObjects", "ActivateBody" }) {
		CHECK(ours.find(changes) == std::string::npos);  // the mod's own: only read
	}
}
