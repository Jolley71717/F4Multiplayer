// A player who stands on a friend's vehicle: the rules (src/game/VehicleRide.h), their place on it in the player state
// (Protocol::VehicleRide), the server passing it on, and whole drives through three games.

#include "ServerFixture.h"
#include "SourceTree.h"
#include "game/StateBuffer.h"
#include "game/VehicleRide.h"

#include <cmath>
#include <limits>
#include <numbers>

using namespace TestServer;
using namespace std::chrono_literals;

namespace
{
	using Ride = Protocol::VehicleRide;
	using VehicleRide::At;
	using VehicleRide::On;
	using VehicleRide::Placer;
	using VehicleRide::Pose;
	using VehicleRide::Sender;
	using VehicleRide::Through;
	using VehicleRide::Vec;
	using Time = VehicleRide::Clock::time_point;
	constexpr std::uint32_t WORLD = 0x3C, INDOORS = 0x0001A2B3;
	constexpr auto          FRAME = 16ms;
	constexpr float         NAN_F = std::numeric_limits<float>::quiet_NaN();

	bool Near(const Vec& a_one, const Vec& a_other, float a_by = 0.05f) { return VehicleRide::Apart(a_one, a_other) <= a_by; }

	// Always there, at one place.
	const auto HERE = [](const Pose& a_pose) { return [a_pose](std::uint32_t) { return std::optional{ a_pose }; }; };
	const auto NOWHERE = [](std::uint32_t) { return std::optional<Pose>{}; };
}

TEST("vehicle ride: a place on a turned and tilted vehicle is the same one back, and turns with it")
{
	const Pose car{ { 1000.0f, -2000.0f, 300.0f }, { 0.2f, -0.3f, 2.5f } };
	const Vec  at{ 1040.0f, -1900.0f, 420.0f };
	CHECK(Near(At(car, On(car, at)), at));
	CHECK(!Near(On(car, at), { 40.0f, 100.0f, 120.0f }, 10.0f));
	// 100 ahead of one that faces +x (a heading of a quarter turn) is 100 along +x.
	const Pose east{ { 10.0f, 20.0f, 30.0f }, { 0.0f, 0.0f, std::numbers::pi_v<float> / 2.0f } };
	CHECK(Near(At(east, { 0.0f, 100.0f, 5.0f }), { 110.0f, 20.0f, 35.0f }));
	CHECK(Near(On(east, { 110.0f, 20.0f, 35.0f }), { 0.0f, 100.0f, 5.0f }));
	CHECK(Near(VehicleRide::Turned(east, { 0.0f, 1.0f, 0.0f }), { 1.0f, 0.0f, 0.0f }, 0.001f));
}

TEST("vehicle ride: the state carries it both ways for 16 bytes, one who drives says that alone, and no nonsense is taken")
{
	Protocol::PlayerState state{ .sequence = 3, .worldspace = WORLD };
	const auto            without = Protocol::Encode(state).size();
	CHECK(!Protocol::DecodePlayerState(Protocol::Encode(state))->ride);
	state.ride = Ride{ 7, { 1.0f, -2.0f, 130.0f } };
	CHECK(Protocol::Encode(state).size() == without + 16);
	const auto read = Protocol::DecodePlayerState(Protocol::Encode(state));
	REQUIRE(read);
	CHECK(read->ride == state.ride);
	CHECK(!read->vehicle);
	for (const float bad : { NAN_F, 20000.0f, -20000.0f, std::numeric_limits<float>::infinity() }) {
		auto spoilt = state;
		spoilt.ride->at[1] = bad;
		CHECK(!Protocol::DecodePlayerState(Protocol::Encode(spoilt)));
	}
	auto nobodys = state;
	nobodys.ride->driver = 0;
	CHECK(!Protocol::DecodePlayerState(Protocol::Encode(nobodys)));
	auto cut = Protocol::Encode(state);
	cut.pop_back();
	CHECK(!Protocol::DecodePlayerState(cut));
	state.vehicle = Protocol::VehiclePose{ { 1.0f, 2.0f, 3.0f }, {} };
	const auto both = Protocol::DecodePlayerState(Protocol::Encode(state));
	REQUIRE(both);
	CHECK(both->vehicle == state.vehicle);
	CHECK(!both->ride);
}

TEST("vehicle ride: the server passes it on, but not of somebody who isn't there or of the sender")
{
	Fixture f;
	f.HoldClock();
	const auto alice = f.Join(1, Fixture::MakeHello("Alice"));
	const auto bob = f.Join(2, Fixture::MakeHello("Bob"));
	REQUIRE(alice);
	REQUIRE(bob);
	std::uint32_t sequence = 0;
	const auto    heard = [&](std::uint32_t a_driver) {
		Protocol::PlayerState state{ .sequence = ++sequence, .worldspace = WORLD, .x = static_cast<float>(sequence) };
		state.ride = Ride{ a_driver, { 5.0f, 6.0f, 7.0f } };
		f.fake->TakeSent(2);
		f.fake->Deliver(1, Protocol::Encode(state));
		std::optional<Protocol::PlayerState> out;
		for (int i = 0; i < 50 && !out; ++i) {
			f.Advance(20ms);
			REQUIRE(f.fake->Settle());
			for (const auto& sent : f.fake->TakeSent(2)) {
				if (const auto batch = Protocol::PeekType(sent.data) == MT::kPlayerStates ? Protocol::DecodePlayerStates(sent.data) : std::nullopt) {
					for (const auto& entry : batch->players) {
						if (entry.playerId == alice->playerId && entry.state.sequence == sequence) {
							out = entry.state;
						}
					}
				}
			}
		}
		REQUIRE(out);
		CHECK(out->x == static_cast<float>(sequence));  // where they are goes on whatever they ride
		return out->ride;
	};
	CHECK((heard(bob->playerId) == Ride{ bob->playerId, { 5.0f, 6.0f, 7.0f } }));
	CHECK(!heard(alice->playerId));
	CHECK(!heard(9999));
}

TEST("vehicle ride: said while their feet are on it, moving or not, and with the way they walked on it")
{
	Sender     sender;
	Time       now{ 1h };
	const Pose start{ { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f } };
	CHECK(!sender.Sample(0, false, HERE(start), { 0.0f, 0.0f, 120.0f }, now));
	auto said = sender.Sample(4, false, HERE(start), At(start, { 10.0f, 20.0f, 120.0f }), now);
	REQUIRE(said);
	CHECK(said->ride.driver == 4);
	CHECK(Near(said->ride.at, { 10.0f, 20.0f, 120.0f }));
	CHECK(!said->walked);
	// Standing still on one that goes and turns: no way of their own.
	Pose car = start;
	for (int i = 1; i <= 50; ++i) {
		car.position[0] += 65.0f;
		car.rotation[2] += 0.02f;
		said = sender.Sample(4, false, HERE(car), At(car, { 10.0f, 20.0f, 120.0f }), now += 33ms);
		REQUIRE(said);
		CHECK(Near(said->ride.at, { 10.0f, 20.0f, 120.0f }, 0.1f));
		REQUIRE(said->walked);
		CHECK(Near(*said->walked, {}, 0.2f));
	}
	// Five units ahead on it, as the world has that way.
	said = sender.Sample(4, false, HERE(car), At(car, { 10.0f, 25.0f, 120.0f }), now += 33ms);
	REQUIRE(said);
	REQUIRE(said->walked);
	CHECK(Near(*said->walked, { 5.0f * std::sin(car.rotation[2]), 5.0f * std::cos(car.rotation[2]), 0.0f }, 0.1f));
	// Onto another's: afresh.
	said = sender.Sample(5, false, HERE(car), At(car, { 0.0f, 0.0f, 120.0f }), now += 33ms);
	REQUIRE(said);
	CHECK(said->ride.driver == 5);
	CHECK(!said->walked);
}

TEST("vehicle ride: a hop is still riding for two seconds near one's place, and stepping off, falling off or its going isn't")
{
	const Pose car{ { 500.0f, 0.0f, 0.0f }, {} };
	const auto on = [&](Sender& a_sender, Time a_now) { REQUIRE(a_sender.Sample(4, false, HERE(car), { 500.0f, 0.0f, 120.0f }, a_now)); };
	const Vec  over{ 520.0f, 0.0f, 200.0f };
	Time       now{ 1h };
	{
		Sender sender;
		on(sender, now);
		const auto said = sender.Sample(0, false, HERE(car), over, now + 1900ms);
		REQUIRE(said);
		CHECK(said->ride.driver == 4);
		CHECK(Near(said->ride.at, { 20.0f, 0.0f, 200.0f }));
		CHECK(!sender.Sample(0, false, HERE(car), over, now + 2100ms));
		CHECK(!sender.Sample(0, false, HERE(car), over, now + 2110ms));  // and it doesn't come back by itself
	}
	{
		Sender sender;
		on(sender, now);
		CHECK(!sender.Sample(0, true, HERE(car), over, now + 100ms));  // their feet are on something else
		CHECK(!sender.Sample(0, false, HERE(car), over, now + 200ms));
	}
	{
		Sender sender;
		on(sender, now);
		CHECK(!sender.Sample(0, false, HERE(car), { 800.0f, 0.0f, 120.0f }, now + 100ms));  // it drove on from under them
		CHECK(!sender.Sample(0, false, HERE(car), over, now + 200ms));
	}
	{
		Sender sender;
		on(sender, now);
		CHECK(!sender.Sample(0, false, NOWHERE, over, now + 100ms));
		CHECK(!sender.Sample(0, false, HERE(car), over, now + 200ms));
		on(sender, now);
		sender.Drop();
		CHECK(!sender.Sample(0, false, HERE(car), over, now + 100ms));
	}
	{
		Sender sender;
		CHECK(!sender.Sample(4, false, HERE(car), { NAN_F, 0.0f, 0.0f }, now));
		CHECK(!sender.Sample(4, false, HERE({ { NAN_F, 0.0f, 0.0f }, {} }), over, now));
		on(sender, now);  // and is right again after
	}
}

TEST("vehicle ride: seen first on it they are there at once, and off it they go to their own place over 0.4 s, without a leap")
{
	const Pose    car{ { 390.0f, 0.0f, 0.0f }, {} };
	Placer        placer;
	Time          now{ 1h };
	Placer::Facts facts{ .worldspace = WORLD, .told = { 300.0f, 0.0f, 120.0f }, .ride = Ride{ 4, { 0.0f, 0.0f, 120.0f } }, .vehicle = car };
	auto          spot = placer.Place(facts, now);
	CHECK(Near(spot.at, { 390.0f, 0.0f, 120.0f }));
	CHECK(spot.ours);
	CHECK(spot.onIt);
	CHECK(std::abs(spot.apart - 90.0f) < 0.1f);
	facts.ride.reset();
	facts.vehicle.reset();
	float last = 390.0f;
	int   frames = 0;
	for (; spot.ours && frames < 100; ++frames) {
		spot = placer.Place(facts, now += FRAME);
		CHECK(spot.at[0] <= last);
		CHECK(last - spot.at[0] < 5.0f);
		CHECK(!spot.onIt);
		last = spot.at[0];
	}
	CHECK(frames * FRAME >= 400ms);
	CHECK(frames * FRAME <= 450ms);
	CHECK(Near(spot.at, facts.told));
	// Back onto it: as smoothly.
	facts.ride = Ride{ 4, { 0.0f, 0.0f, 120.0f } };
	facts.vehicle = car;
	for (int i = 0; i < 30; ++i) {
		spot = placer.Place(facts, now += FRAME);
		CHECK(spot.ours);
		CHECK(spot.at[0] - last < 5.0f);
		last = spot.at[0];
	}
	CHECK(spot.onIt);
	CHECK(Near(spot.at, { 390.0f, 0.0f, 120.0f }));
	// The driver quits, and with them it goes: the same way back.
	facts.vehicle.reset();
	spot = placer.Place(facts, now += FRAME);
	CHECK(spot.at[0] > 380.0f);
	CHECK(spot.at[0] < 390.0f);
	// Through a door there is nothing to come back from.
	facts.cell = INDOORS;
	facts.worldspace = 0;
	spot = placer.Place(facts, now += FRAME);
	CHECK(!spot.ours);
	CHECK(spot.at == facts.told);
	// Nor from one world to another, both outdoors.
	Placer there;
	facts = { .worldspace = WORLD, .told = {}, .ride = Ride{ 4, {} }, .vehicle = Pose{ { 100.0f, 0.0f, 0.0f }, {} } };
	CHECK(there.Place(facts, now).onIt);
	facts.worldspace = WORLD + 1;
	facts.ride.reset();
	facts.vehicle.reset();
	CHECK(!there.Place(facts, now += FRAME).ours);
}

TEST("vehicle ride: from one friend's vehicle onto another's they go over smoothly too")
{
	Placer        placer;
	Time          now{ 1h };
	Placer::Facts facts{ .worldspace = WORLD, .told = {}, .ride = Ride{ 4, {} }, .vehicle = Pose{ { 100.0f, 0.0f, 0.0f }, {} } };
	static_cast<void>(placer.Place(facts, now));
	facts.ride->driver = 5;
	facts.vehicle = Pose{ { -100.0f, 0.0f, 0.0f }, {} };
	float last = 100.0f;
	for (int i = 0; i < 30; ++i) {
		const auto at = placer.Place(facts, now += FRAME).at[0];
		CHECK(last - at < 10.0f);
		last = at;
	}
	CHECK(last == -100.0f);
}

TEST("vehicle ride: a place on it too far from where they say they are is not used, and how far that is goes with its speed")
{
	Placer        placer;
	Time          now{ 1h };
	Placer::Facts facts{ .worldspace = WORLD, .told = {}, .ride = Ride{ 4, {} }, .vehicle = Pose{ { 300.0f, 0.0f, 0.0f }, {} } };
	auto          spot = placer.Place(facts, now);
	CHECK(!spot.ours);  // parked, and 300 away
	CHECK(spot.at == facts.told);
	facts.vehicle->position[0] = 200.0f;
	Placer near;
	CHECK(near.Place(facts, now).onIt);
	// At 2000 units a second 390 behind is no more than the delay.
	Placer fast;
	float  x = 200.0f;
	for (int i = 0; i < 60; ++i, x += 32.0f) {
		facts.vehicle->position[0] = x;
		facts.told[0] = x - (std::min)(390.0f, 10.0f * static_cast<float>(i));
		spot = fast.Place(facts, now += FRAME);
		CHECK(spot.onIt);
	}
	// It brakes hard, and their own place catches up a moment later: still on it.
	for (int i = 0; i < 12; ++i) {
		CHECK(fast.Place(facts, now += FRAME).onIt);
		facts.told[0] += 32.0f;
	}
	// But not for good.
	facts.told[0] = x - 700.0f;
	for (int i = 0; i < 300; ++i) {
		spot = fast.Place(facts, now += FRAME);
	}
	CHECK(!spot.ours);
	// What is no number is never used.
	for (int i = 0; i < 2; ++i) {
		Placer odd;
		auto   bad = facts;
		(i == 0 ? bad.vehicle->position[1] : bad.vehicle->rotation[1]) = NAN_F;
		spot = odd.Place(bad, now);
		CHECK(!spot.ours);
		CHECK(spot.at == bad.told);
	}
}

namespace
{
	// A drive through three games: the driver's, the rider's and a third player's, each hearing the others a trip later. How far the
	// rider is drawn from their true spot on the vehicle as that game has it, by this and by their own place alone.
	struct Played
	{
		float most = 0.0f;       // with this, once it has begun
		float mostStep = 0.0f;  // the farthest it moved on the vehicle from one frame to the next
		float plain = 0.0f;     // without
	};

	Played Drive(float a_kmh, bool a_thirdPlayer, bool a_lossy)
	{
		constexpr float UNITS = 19.5f;  // units a second for 1 km/h (70 units a metre)
		constexpr Vec   SPOT{ -30.0f, 40.0f, 130.0f };
		const float     speed = a_kmh * UNITS;
		const auto      truth = [&](float a_seconds) {  // round a wide bend, over a hill
			const float along = speed * (std::max)(a_seconds - 1.0f, 0.0f) / 20000.0f;
			return Pose{ { 20000.0f * (1.0f - std::cos(along)), 20000.0f * std::sin(along), 300.0f * std::sin(along * 4.0f) }, { 0.1f * std::sin(along * 4.0f), 0.0f, along } };
		};
		const Time start{ 1h };
		const auto trip = [&](int a_i) { return 60ms + (a_i * 7919) % 41 * 1ms; };
		const auto lost = [&](int a_i) { return a_lossy && a_i % 17 == 5; };

		StateBuffer::Buffer driverAtRider, driverAtThird, riderSeen;
		Sender              sender;
		Placer              placer;
		struct Mail
		{
			Time                  at;
			StateBuffer::Buffer*  to;
			Protocol::PlayerState state;
		};
		std::vector<Mail> mail;
		Played            out;
		Vec               before{};
		int               sent = 0;
		Time              next = start;
		const auto        poseIn = [&](StateBuffer::Buffer& a_buffer, Time a_now) -> std::optional<Pose> {
			const auto drawn = a_buffer.Sample(a_now);
			if (!drawn || !drawn->state.vehicle) {
				return std::nullopt;
			}
			const auto& s = drawn->state;
			return Pose{ { s.x + s.vehicle->offset[0], s.y + s.vehicle->offset[1], s.z + s.vehicle->offset[2] }, s.vehicle->rotation };
		};
		for (Time now = start; now < start + 12s; now += FRAME) {
			const float seconds = std::chrono::duration<float>(now - start).count();
			for (auto& letter : mail) {
				if (letter.to && letter.at <= now) {
					letter.to->Push(letter.state, now);
					letter.to = nullptr;
				}
			}
			std::erase_if(mail, [](const Mail& a_mail) { return !a_mail.to; });
			for (auto* buffer : { &driverAtRider, &driverAtThird, &riderSeen }) {
				buffer->Frame(now);
			}
			const auto car = truth(seconds);
			const auto theirs = poseIn(driverAtRider, now);
			if (now >= next) {
				next += 33ms;
				++sent;
				Protocol::PlayerState drives{ .sequence = static_cast<std::uint32_t>(sent), .worldspace = WORLD, .x = car.position[0], .y = car.position[1], .z = car.position[2], .sentMs = Protocol::SentMs(now) };
				drives.vehicle = Protocol::VehiclePose{ {}, car.rotation };
				if (!lost(sent)) {
					mail.push_back({ now + trip(sent), &driverAtRider, drives });
				}
				if (!lost(sent + 3)) {
					mail.push_back({ now + trip(sent + 5), &driverAtThird, drives });
				}
				if (theirs) {
					const auto            at = At(*theirs, SPOT);
					Protocol::PlayerState rides{ .sequence = static_cast<std::uint32_t>(sent), .worldspace = WORLD, .x = at[0], .y = at[1], .z = at[2], .sentMs = Protocol::SentMs(now) };
					const auto            said = sender.Sample(1, false, [&](std::uint32_t) { return theirs; }, at, now);
					REQUIRE(said);
					rides.ride = said->ride;
					REQUIRE(rides.IsFinite());
					if (!lost(sent + 7)) {
						mail.push_back({ now + trip(sent + 11), &riderSeen, rides });
					}
				}
			}
			const auto seen = riderSeen.Sample(now);
			const auto vehicle = a_thirdPlayer ? poseIn(driverAtThird, now) : std::optional{ car };
			if (!seen || !vehicle) {
				continue;
			}
			const Vec  told{ seen->state.x, seen->state.y, seen->state.z };
			const auto spot = placer.Place({ .worldspace = WORLD, .told = told, .ride = seen->state.ride, .vehicle = vehicle }, now);
			const auto on = On(*vehicle, spot.at);
			if (seconds > 1.0f) {
				out.most = (std::max)(out.most, VehicleRide::Apart(on, SPOT));
				out.mostStep = (std::max)(out.mostStep, VehicleRide::Apart(on, before));
				out.plain = (std::max)(out.plain, VehicleRide::Apart(On(*vehicle, told), SPOT));
			}
			before = on;
		}
		return out;
	}
}

TEST("vehicle ride: through three games, round bends and over hills, they stay on their spot from 20 to 264 km/h")
{
	for (const float kmh : { 20.0f, 60.0f, 100.0f, 264.0f }) {
		for (const bool third : { false, true }) {
			for (const bool lossy : { false, true }) {
				const auto played = Drive(kmh, third, lossy);
				CHECK(played.most < 1.0f);
				CHECK(played.mostStep < 1.0f);
				CHECK(played.plain > (third ? 1.0f : 1.5f) * kmh);  // what it was without: they trailed behind
			}
		}
	}
}

TEST("vehicle ride: the driver's real vehicle never meets the stand-in on it, whose own collision group comes back after")
{
	constexpr std::uint32_t OWN = 577, CAR = 9;
	Through through;
	CHECK(!through.Next(0, CAR, OWN));
	CHECK(!through.Next(70, 0, OWN));
	CHECK(through.Next(70, CAR, OWN) == CAR);
	CHECK(through.On());
	for (int i = 0; i < 100; ++i) {
		CHECK(!through.Next(70, CAR, CAR));  // once, not each frame
	}
	// Parked, the vehicle has another.
	CHECK(through.Next(70, 12, CAR) == 12u);
	CHECK(!through.Next(70, 12, 12));
	CHECK(through.Next(70, 0, 12) == OWN);
	CHECK(!through.On());
	CHECK(!through.Next(70, 0, OWN));
	// Its body is made anew while it rides (a new 3D): that one's own is what comes back.
	CHECK(through.Next(70, CAR, OWN) == CAR);
	CHECK(!through.Next(70, CAR, 0));
	CHECK(through.Next(70, CAR, 600) == CAR);
	CHECK(through.Next(70, 0, CAR) == 600u);
	// Replaced while it rides: the new one starts afresh, and is given nothing of the old one's.
	CHECK(through.Next(70, CAR, OWN) == CAR);
	CHECK(!through.Next(71, 0, 800));
	CHECK(through.Next(71, CAR, 800) == CAR);
	CHECK(through.Next(71, 0, CAR) == 800u);
	// The engine gave it another since: that is left as it is.
	CHECK(through.Next(71, CAR, 800) == CAR);
	CHECK(!through.Next(71, 0, 900));
	// One that is never taken is not asked for forever.
	int asked = 0;
	for (int i = 0; i < 100; ++i) {
		asked += through.Next(72, CAR, OWN).has_value();
	}
	CHECK(asked == Through::TRIES);
	CHECK(through.Refused());  // then it may not stand there
	{
		auto next = through;
		CHECK(next.Next(73, CAR, OWN) == CAR);  // but the one placed after it is tried
		CHECK(!next.Refused());
	}
	CHECK(!through.Next(72, 0, OWN));
	CHECK(!through.Refused());
	for (int i = 0; i < 20; ++i) {  // one that is taken never comes to that, whatever new bodies it gets
		CHECK(through.Next(72, CAR, OWN) == CAR);
		CHECK(!through.Refused());
		CHECK(!through.Next(72, CAR, CAR));
	}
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

TEST("vehicle ride: the game's side writes to the stand-in alone, takes the driver's place of this frame, and lets go before a load")
{
	const auto models = PluginCodeOf("src/game/VehicleModels.cpp");
	const auto give = Function(models, "void GiveGroup(", "\n\t\t}\n");
	REQUIRE(!give.empty());
	CHECK(give.find("OwnVehicle") == std::string::npos);  // it is only given the group's number
	CHECK(give.find("const WorldLock lock{ *world };") < give.find("set(middle->charController.get(), *controller);"));
	CHECK(give.find("bound->SetCollisionFilterInfo(filter);") != std::string::npos);
	CHECK(give.find("RE::bhkWorld::SetCollisionGroup(root, *limbs") != std::string::npos);
	const auto read = Function(models, "std::uint32_t OwnVehicleGroup()", "\n\t\t}\n");
	REQUIRE(!read.empty());
	CHECK(read.find("Set") == std::string::npos);
	const auto let = Function(models, "bool LetThrough(", "\n\t}\n");
	CHECK(let.find("a_onOurs ? OwnVehicleGroup() : 0") != std::string::npos);
	CHECK(let.find("return !rider.controller.Refused() && !rider.bound.Refused() && !rider.limbs.Refused();") != std::string::npos);
	CHECK(models.find("ref && OwnVehicleGroup() != 0 ? PlaceOf(*ref) : std::nullopt") != std::string::npos);  // of no group, it would be touched
	CHECK(models.find("GiveAllBack();\n\t\trides.Drop();") != std::string::npos);

	const auto friends = PluginCodeOf("src/game/RemotePlayers.cpp");
	const auto frames = friends.find("remote.states.Frame(now);\n\t\t}\n\t\tfor (auto& [id, remote] : players) {");
	CHECK(frames != std::string::npos);
	CHECK(frames < friends.find("OnVehicle(remote, carried, actor, now)"));
	const auto on = Function(friends, "bool OnVehicle(", "\n\t\t}\n");
	REQUIRE(!on.empty());
	CHECK(on.find("!(onOurs && a_player.rideRefused)") != std::string::npos);
	CHECK(on.find("a_actor->IsDead(false)") != std::string::npos);
	CHECK(on.find("VehicleModels::LetThrough(a_player.id, a_actor, false);") != std::string::npos);
	CHECK(on.find("place->cell == a_state.cell && place->worldspace == a_state.worldspace") != std::string::npos);

	const auto session = PluginCodeOf("src/net/Session.cpp");
	const auto drives = session.find("state->vehicle = said.state;");
	REQUIRE(drives != std::string::npos);
	CHECK(session.find("state->ride.reset();", drives) != std::string::npos);
}
