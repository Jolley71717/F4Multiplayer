// What a player rides (Protocol::Ride) against a real server: passed on as theirs, kept for joiners, refused when it can't be.

#include "ServerFixture.h"

#include "FormTranslate.h"

using namespace TestServer;

namespace
{
	using Protocol::Ride;
	using Protocol::RideSeat;

	constexpr Ride FLIGHT{ 0, RideSeat::kGunner, 0xFFB01234, 0x0002BF21, 7 };

	auto Say(const Ride& a_ride) { return Protocol::Encode(a_ride, MT::kReportRide); }

	std::vector<Ride> Rides(Fixture& a_f, PeerId a_peer)
	{
		return Decoded(Received(a_f, a_peer), MT::kPlayerRide, [](auto a_data) { return Protocol::DecodeRide(a_data); });
	}
}

TEST("ride: what can't be ridden is no ride")
{
	const auto good = [](Ride a_ride) { return Protocol::DecodeRide(Say(a_ride)).has_value(); };
	CHECK(good(FLIGHT));
	CHECK(good(Ride{}));
	CHECK(good(Ride{ 0, RideSeat::kPassenger, 0, 0, 0 }));  // a bird no other game has a name for
	CHECK(!good(Ride{ 0, static_cast<RideSeat>(7), 0xFFB01234, 0, 0 }));
	CHECK(!good(Ride{ 0, RideSeat::kNone, 0xFFB01234, 0, 0 }));   // nothing ridden, yet named
	CHECK(!good(Ride{ 0, RideSeat::kGunner, 0x14, 0, 0 }));        // a player is no bird
	CHECK(!good(Ride{ 0, RideSeat::kGunner, 0, 0, 7 }));           // an alias of no quest
}

TEST("server: a ride goes to the others as its sender's, whatever id it claims, and not back")
{
	Fixture    f;
	const auto flyer = JoinAs(f, 1, "Flyer");
	JoinAs(f, 2, "Watcher");
	Clear(f, { 1, 2 });
	auto ride = FLIGHT;
	ride.playerId = 77;
	f.fake->Deliver(1, Say(ride));
	Sync(f, 1);
	const auto seen = Rides(f, 2);
	REQUIRE(seen.size() == 1);
	ride.playerId = flyer;
	CHECK(seen[0] == ride);
	CHECK(Rides(f, 1).empty());
}

TEST("server: who joins during a flight hears of it, who joins after it does not")
{
	Fixture    f;
	const auto flyer = JoinAs(f, 1, "Flyer");
	f.fake->Deliver(1, Say(FLIGHT));
	Sync(f, 1);
	JoinAs(f, 2, "Late");
	const auto seen = Rides(f, 2);
	REQUIRE(seen.size() == 1);
	CHECK(seen[0].playerId == flyer);
	CHECK(seen[0].vehicle == FLIGHT.vehicle);
	f.fake->Deliver(1, Say(Ride{}));
	Sync(f, 1);
	const auto off = Rides(f, 2);
	REQUIRE(off.size() == 1);
	CHECK(off[0].seat == RideSeat::kNone);
	JoinAs(f, 3, "After");
	CHECK(Rides(f, 3).empty());
}

TEST("server: a ride that can't be is passed to nobody and kept for nobody")
{
	Fixture f;
	JoinAs(f, 1, "Flyer");
	JoinAs(f, 2, "Watcher");
	Clear(f, { 1, 2 });
	f.fake->Deliver(1, Say(Ride{ 0, static_cast<RideSeat>(200), 0xFFB01234, 0, 0 }));
	auto cut = Say(FLIGHT);
	cut.pop_back();
	f.fake->Deliver(1, cut);
	Sync(f, 1);
	CHECK(Rides(f, 2).empty());
	JoinAs(f, 3, "Late");
	CHECK(Rides(f, 3).empty());
}

TEST("form translate: a ride of a plugin we lack stays a ride, its bird and its quest unnamed")
{
	const FormIds::Mapper mapper(Protocol::ComparedLoadOrder({ "Fallout4.esm" }, {}), Protocol::ComparedLoadOrder({ "Fallout4.esm", "Theirs.esp" }, {}));
	const auto            result = FormTranslate::Translate(Protocol::Encode(Ride{ 3, RideSeat::kGunner, 0x01000801, 0x01000802, 5 }, MT::kPlayerRide), mapper, FormTranslate::Way::kToLocal);
	REQUIRE(result.kind == FormTranslate::Result::Kind::kChanged);
	const auto ride = Protocol::DecodeRide(result.packet);
	REQUIRE(ride);
	CHECK(*ride == (Ride{ 3, RideSeat::kGunner, 0, 0, 0 }));
}
