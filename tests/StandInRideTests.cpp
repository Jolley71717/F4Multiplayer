// A friend riding a vertibird (GitHub #677): what their game tells of the actor they ride (StandInRide::Tell, as Party
// sends it), through the real server, to where each friend's game has their stand-in ride (StandInRide::Choose, as
// RemotePlayers' RideMotion runs it each frame: in our copy of the bird, or at their own spot, its legs still either way).

#include "ServerFixture.h"
#include "game/StandInRide.h"

#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <optional>
#include <string_view>
#include <vector>

using namespace TestServer;

namespace
{
	using StandInRide::Frame;
	using StandInRide::Vec;
	using StandInRide::Why;
	using StandInSeat::SitState;

	constexpr std::uint32_t PLACED_BIRD = 0x0010F2A1;   // a vertibird a plugin placed: every game has it
	constexpr std::uint32_t CALLED_BIRD = 0xFF00A1B2;   // one a flare called in their game
	constexpr std::uint32_t BIRD_SPAWN = 0xFF000417;    // the spawn id their game shares it under, once it fights
	constexpr std::uint32_t QUEST_FLIGHT = 0x0002BF21;  // a quest whose alias made the bird in each game's run (Shadow of Steel's)
	constexpr std::uint16_t BIRD_ALIAS = 7;
	constexpr std::uint32_t VERTIBIRD_RACE = 0x000D77E3;
	constexpr std::uint32_t RUNTIME_RACE = 0xFF000020;

	constexpr std::int32_t State(SitState a_state) { return static_cast<std::int32_t>(a_state); }

	// A bird's frame: its position and its yaw (and pitch: nose down as it flies on), as an NiTransform has them.
	Frame Bird(Vec a_at, float a_yaw, float a_pitch = 0.0f)
	{
		const float cy = std::cos(a_yaw), sy = std::sin(a_yaw);
		const float cp = std::cos(a_pitch), sp = std::sin(a_pitch);
		// Yaw about z, then pitch about x.
		Frame frame;
		frame.rotate = { { { cy, -sy * cp, sy * sp }, { sy, cy * cp, -cy * sp }, { 0.0f, sp, cp } } };
		frame.translate = a_at;
		return frame;
	}

	// Their player on the bird's door gun: 60 to its right, 140 up from its own position.
	constexpr Vec DOOR_GUN{ 60.0f, 0.0f, 140.0f };

	StandInRide::Own OnTheBird(const Frame& a_bird, std::uint32_t a_ref = PLACED_BIRD, std::uint32_t a_spawn = 0)
	{
		StandInRide::Own own;
		own.sitState = State(SitState::kIsSitting);
		own.found = true;
		own.actor = true;
		own.ref = a_ref;
		own.spawnId = a_spawn;
		own.race = VERTIBIRD_RACE;
		own.vehicle = a_bird;
		own.at = StandInRide::ToWorld(a_bird, DOOR_GUN);
		return own;
	}

	StandInRide::Ours Loaded()
	{
		return { .exists = true, .loaded = true, .sameSpace = true, .sameRace = true, .usable = true };
	}
}

TEST("rides: a spot goes into a bird's frame and back, turned and pitched as the bird is")
{
	const auto bird = Bird({ 1000.0f, -2000.0f, 3000.0f }, 1.1f, -0.2f);
	REQUIRE(StandInRide::Usable(bird));
	const Vec  world{ 1050.0f, -1900.0f, 3120.0f };
	const auto back = StandInRide::ToWorld(bird, StandInRide::ToLocal(bird, world));
	CHECK(StandInRide::Distance(back, world) < 0.01f);
	// Scaled too.
	auto big = bird;
	big.scale = 2.0f;
	CHECK(StandInRide::Distance(StandInRide::ToWorld(big, StandInRide::ToLocal(big, world)), world) < 0.01f);
	// A quarter turn takes the bird's right (+x) to the world's +y.
	const auto turned = StandInRide::ToWorld(Bird({}, std::numbers::pi_v<float> / 2), { 60.0f, 0.0f, 0.0f });
	CHECK(std::abs(turned.x) < 0.01f);
	CHECK(std::abs(turned.y - 60.0f) < 0.01f);

	// No rotation, a broken number or a mad scale places nobody.
	auto skewed = bird;
	skewed.rotate[0] = { 2.0f, 0.0f, 0.0f };
	CHECK(!StandInRide::Usable(skewed));
	auto sheared = Bird({}, 0.0f);
	sheared.rotate[1] = { 0.7071f, 0.7071f, 0.0f };  // unit length, but not at right angles to the first row
	CHECK(!StandInRide::Usable(sheared));
	auto nan = bird;
	nan.rotate[2][1] = std::numeric_limits<float>::quiet_NaN();
	CHECK(!StandInRide::Usable(nan));
	auto distant = bird;
	distant.translate.x = 1.0e9f;
	CHECK(!StandInRide::Usable(distant));
	auto flat = bird;
	flat.scale = 0.0f;
	CHECK(!StandInRide::Usable(flat));
}

TEST("rides: an NiTransform-shaped transform reads into a frame as it is")
{
	struct Row
	{
		float v[4];
		float operator[](std::size_t a_i) const { return v[a_i]; }
	};
	struct Fake
	{
		struct
		{
			Row entry[3];
		} rotate;
		Vec   translate;
		float scale;
	};
	const Fake fake{ { { { { 0, -1, 0, 0 } }, { { 1, 0, 0, 0 } }, { { 0, 0, 1, 0 } } } }, { 5, 6, 7 }, 1.5f };
	const auto frame = StandInRide::FrameOf(fake);
	CHECK(frame.rotate[0][1] == -1.0f);
	CHECK(frame.rotate[1][0] == 1.0f);
	CHECK(frame.translate == (Vec{ 5, 6, 7 }));
	CHECK(frame.scale == 1.5f);
}

TEST("rides: on an actor's seat is riding, getting off is off it already, and furniture is no ride")
{
	const auto bird = Bird({ 0, 0, 2000 }, 0.3f);
	for (const auto state : { SitState::kNormal, SitState::kWantToSit, SitState::kWaitingForSitAnim, SitState::kIsSitting, SitState::kIsSleeping }) {
		auto own = OnTheBird(bird);
		own.sitState = State(state);
		CHECK(StandInRide::Rides(own));
	}
	for (const auto state : { SitState::kWantToStand, SitState::kWantToWake }) {
		auto own = OnTheBird(bird);
		own.sitState = State(state);
		CHECK(!StandInRide::Rides(own));
		CHECK(!StandInRide::Tell(own));
	}
	auto chair = OnTheBird(bird);
	chair.actor = false;  // a chair: StandInSeat's
	CHECK(!StandInRide::Tell(chair));
	auto none = OnTheBird(bird);
	none.found = false;
	CHECK(!StandInRide::Tell(none));
}

TEST("rides: the status names the bird every game has, or the spawn it is shared as, and where they are on it to the unit")
{
	const auto bird = Bird({ 1000.3f, -2000.7f, 3000.0f }, 0.8f, -0.1f);
	const auto placed = StandInRide::Tell(OnTheBird(bird));
	REQUIRE(placed);
	CHECK(placed->vehicle == PLACED_BIRD);
	CHECK(placed->race == VERTIBIRD_RACE);
	CHECK(placed->x == DOOR_GUN.x);
	CHECK(placed->y == DOOR_GUN.y);
	CHECK(placed->z == DOOR_GUN.z);
	CHECK(placed->Valid());

	// One a flare called in their game, shared as a spawn (it fights): named by the spawn id.
	const auto shared = StandInRide::Tell(OnTheBird(bird, CALLED_BIRD, BIRD_SPAWN));
	REQUIRE(shared);
	CHECK(shared->vehicle == BIRD_SPAWN);
	CHECK(shared->x == DOOR_GUN.x);

	// Shared with nobody: a ride with no vehicle and no spot in it; the stand-in rides at their own spot.
	const auto alone = StandInRide::Tell(OnTheBird(bird, CALLED_BIRD, 0));
	REQUIRE(alone);
	CHECK(alone->vehicle == 0u);
	CHECK(alone->race == VERTIBIRD_RACE);
	CHECK(alone->x == 0.0f);
	CHECK(alone->Valid());

	// Shared with nobody but held by a plugin quest's alias (a quest flight's bird, which each game's run makes for itself):
	// named by that alias, with their spot in it, for the friend's own run's bird.
	auto quest = OnTheBird(bird, CALLED_BIRD, 0);
	quest.quest = QUEST_FLIGHT;
	quest.alias = BIRD_ALIAS;
	const auto flight = StandInRide::Tell(quest);
	REQUIRE(flight);
	CHECK(flight->vehicle == 0u);
	CHECK(flight->quest == QUEST_FLIGHT);
	CHECK(flight->alias == BIRD_ALIAS);
	CHECK(flight->x == DOOR_GUN.x);
	CHECK(flight->z == DOOR_GUN.z);
	CHECK(flight->Named());
	CHECK(flight->Valid());
	// Shared as a spawn too (a quest's bird their game shares while it fights): named both ways, so a friend's game can take
	// its own run's bird in that alias (the one its player rides) or its copy of their spawn. A quest made at runtime names
	// nothing.
	auto both = quest;
	both.spawnId = BIRD_SPAWN;
	CHECK(StandInRide::Tell(both)->vehicle == BIRD_SPAWN);
	CHECK(StandInRide::Tell(both)->quest == QUEST_FLIGHT);
	CHECK(StandInRide::Tell(both)->alias == BIRD_ALIAS);
	CHECK(StandInRide::Tell(both)->Valid());
	auto placedToo = quest;
	placedToo.ref = PLACED_BIRD;
	CHECK(StandInRide::Tell(placedToo)->vehicle == PLACED_BIRD);
	CHECK(StandInRide::Tell(placedToo)->quest == QUEST_FLIGHT);
	auto runtimeQuest = quest;
	runtimeQuest.quest = 0xFF000999;
	CHECK(!StandInRide::Tell(runtimeQuest)->Named());
	CHECK(StandInRide::Tell(runtimeQuest)->x == 0.0f);

	// No usable 3D, or a spot farther off it than any seat (a stale seat after a load): the same, a ride at their spot.
	auto no3D = OnTheBird(bird);
	no3D.vehicle.reset();
	CHECK(StandInRide::Tell(no3D)->vehicle == 0u);
	auto away = OnTheBird(bird);
	away.at.z += 5000.0f;
	CHECK(StandInRide::Tell(away)->vehicle == 0u);
	// A race made at runtime is named as none.
	auto odd = OnTheBird(bird);
	odd.race = RUNTIME_RACE;
	CHECK(StandInRide::Tell(odd)->race == 0u);
}

TEST("rides: sitting on the door gun while the bird flies, turns and dips sends the same status every time")
{
	const auto first = StandInRide::Tell(OnTheBird(Bird({ 0, 0, 2000 }, 0.0f)));
	REQUIRE(first);
	for (int i = 1; i < 50; ++i) {
		const auto bird = Bird({ i * 37.3f, i * -11.9f, 2000.0f + i * 3.1f }, i * 0.11f, std::sin(i * 0.3f) * 0.25f);
		CHECK(StandInRide::Tell(OnTheBird(bird)) == first);
	}
}

TEST("rides: a ride travels in the status after everything else, in power armor too, and never with a seat")
{
	using MT = Protocol::MessageType;
	Protocol::PlayerStatus status{ .playerId = 3, .health = 80, .level = 7 };
	status.talkingTo = 0x0001F00D;
	status.ride = Protocol::Ride{ .vehicle = PLACED_BIRD, .race = VERTIBIRD_RACE, .x = 60.0f, .y = 0.0f, .z = 140.0f };
	for (const auto type : { MT::kReportStatus, MT::kPlayerStatus }) {
		const auto packet = Protocol::Encode(status, type);
		CHECK((packet[16] & 128) != 0);  // bit 7 of the flags byte
		CHECK(Protocol::DecodePlayerStatus(packet) == status);
	}
	auto none = status;
	none.ride.reset();
	CHECK(Protocol::Encode(none, MT::kReportStatus).size() + 26 == Protocol::Encode(status, MT::kReportStatus).size());
	CHECK(Protocol::DecodePlayerStatus(Protocol::Encode(none, MT::kReportStatus)) == none);

	// In power armor: a frame is no seat, and players ride the bird in their armor.
	auto armored = status;
	armored.powerArmor = true;
	armored.powerArmorFrame = 0x0017F6E4;
	CHECK(Protocol::DecodePlayerStatus(Protocol::Encode(armored, MT::kReportStatus)) == armored);
	// A spawn id names a bird their game made.
	auto spawned = status;
	spawned.ride->vehicle = BIRD_SPAWN;
	CHECK(Protocol::DecodePlayerStatus(Protocol::Encode(spawned, MT::kReportStatus)) == spawned);
	// A quest alias names a bird each game's run of that quest made.
	auto flight = status;
	flight.ride->vehicle = 0;
	flight.ride->quest = QUEST_FLIGHT;
	flight.ride->alias = BIRD_ALIAS;
	CHECK(Protocol::DecodePlayerStatus(Protocol::Encode(flight, MT::kReportStatus)) == flight);

	const auto refused = [&](auto a_change) {
		auto bad = status;
		a_change(bad);
		return !Protocol::DecodePlayerStatus(Protocol::Encode(bad, MT::kReportStatus));
	};
	CHECK(refused([](auto& a_s) { a_s.seat = Protocol::Seat{ .base = 0x0004A0F5, .x = 1.0f, .y = 2.0f, .z = 3.0f }; }));  // a chair and a bird at once
	CHECK(refused([](auto& a_s) { a_s.ride->vehicle = Protocol::PLAYER_REF_ID; }));
	CHECK(refused([](auto& a_s) { a_s.ride->race = RUNTIME_RACE; }));
	CHECK(refused([](auto& a_s) { a_s.ride->x = Protocol::MAX_RIDE_OFFSET + 1.0f; }));
	CHECK(refused([](auto& a_s) { a_s.ride->z = std::numeric_limits<float>::quiet_NaN(); }));
	CHECK(refused([](auto& a_s) { a_s.ride->vehicle = 0; }));  // a spot in no vehicle
	// A reference and an alias at once is fine: a quest's bird their game shares as a spawn too.
	auto named = status;
	named.ride->quest = QUEST_FLIGHT;
	named.ride->alias = BIRD_ALIAS;
	CHECK(Protocol::DecodePlayerStatus(Protocol::Encode(named, MT::kReportStatus)) == named);
	CHECK(refused([](auto& a_s) {
		a_s.ride->vehicle = 0;
		a_s.ride->quest = 0xFF000999;  // a quest made at runtime: no game has it
	}));
	CHECK(refused([](auto& a_s) { a_s.ride->alias = BIRD_ALIAS; }));  // an alias of no quest
	auto cut = Protocol::Encode(status, MT::kReportStatus);
	cut.pop_back();
	CHECK(!Protocol::DecodePlayerStatus(cut));
}

TEST("rides: our copy of their bird is ridden in when it flies where theirs does, else they ride at their own spot")
{
	const Protocol::Ride ride{ .vehicle = BIRD_SPAWN, .race = VERTIBIRD_RACE, .x = 60.0f, .y = 0.0f, .z = 140.0f };
	CHECK(StandInRide::Choose(ride, Loaded(), false, 300.0f) == Why::kInOurCopy);
	CHECK(StandInRide::Choose(ride, Loaded(), false, StandInRide::ATTACH_RANGE + 1.0f) == Why::kFar);  // our own scene flies ours elsewhere
	// Once in it, kept while within KEEP_RANGE: a bird banking at speed is not let go of and taken back.
	CHECK(StandInRide::Choose(ride, Loaded(), true, StandInRide::ATTACH_RANGE + 500.0f) == Why::kInOurCopy);
	CHECK(StandInRide::Choose(ride, Loaded(), true, StandInRide::KEEP_RANGE + 1.0f) == Why::kFar);
	CHECK(StandInRide::Choose(ride, Loaded(), true, std::numeric_limits<float>::quiet_NaN()) == Why::kFar);

	auto no = Protocol::Ride{ .race = VERTIBIRD_RACE };
	CHECK(StandInRide::Choose(no, Loaded(), false, 0.0f) == Why::kNoVehicle);
	const Protocol::Ride flight{ .race = VERTIBIRD_RACE, .x = 60.0f, .y = 0.0f, .z = 140.0f, .quest = QUEST_FLIGHT, .alias = BIRD_ALIAS };
	CHECK(StandInRide::Choose(flight, Loaded(), false, 300.0f) == Why::kInOurCopy);  // our own run's bird, flying where theirs does
	CHECK(StandInRide::Choose(flight, Loaded(), false, StandInRide::ATTACH_RANGE + 1.0f) == Why::kFar);
	const auto with = [&](auto a_change) {
		auto ours = Loaded();
		a_change(ours);
		return StandInRide::Choose(ride, ours, false, 0.0f);
	};
	CHECK(with([](auto& a_o) { a_o.exists = false; }) == Why::kNone);
	CHECK(with([](auto& a_o) { a_o.loaded = false; }) == Why::kNotLoaded);
	CHECK(with([](auto& a_o) { a_o.sameSpace = false; }) == Why::kElsewhere);
	CHECK(with([](auto& a_o) { a_o.sameRace = false; }) == Why::kOtherRace);
	CHECK(with([](auto& a_o) { a_o.usable = false; }) == Why::kBad3D);
	for (const auto why : { Why::kInOurCopy, Why::kNoVehicle, Why::kNone, Why::kNotLoaded, Why::kElsewhere, Why::kOtherRace, Why::kBad3D, Why::kFar }) {
		CHECK(std::string_view(StandInRide::WhyText(why)).size() > 5);
	}
}

TEST("rides: riding, the stand-in is never in the air, jumping or swimming, and keeps its sneak and its drawn gun")
{
	const std::uint8_t all = Protocol::kInAir | Protocol::kJumping | Protocol::kSwimming | Protocol::kSneaking | Protocol::kWeaponDrawn;
	CHECK(StandInRide::RideFlags(all) == (Protocol::kSneaking | Protocol::kWeaponDrawn));
	CHECK(StandInRide::RideFlags(0) == 0);
}

TEST("rides: the host on a vertibird's door gun shows on the door gun of the friend's copy of the bird, not in the air beside it")
{
	Fixture f;
	REQUIRE(f.Join(1, Fixture::MakeHello("Alice")));
	REQUIRE(f.Join(2, Fixture::MakeHello("Bob")));

	// The host's bird, flying on and turning: their states put them where they are, a little late.
	const auto theirs = Bird({ 5000.0f, 8000.0f, 2500.0f }, 0.6f, -0.15f);
	Protocol::PlayerStatus status{ .health = 100, .level = 20 };
	status.ride = StandInRide::Tell(OnTheBird(theirs, CALLED_BIRD, BIRD_SPAWN));
	f.fake->Deliver(1, Protocol::Encode(status, MT::kReportStatus));
	const auto packets = f.fake->TakeThrough(2, Type(MT::kPlayerStatus));
	REQUIRE(!packets.empty());
	const auto heard = Protocol::DecodePlayerStatus(packets.back());
	REQUIRE(heard);
	REQUIRE(heard->ride);
	CHECK(heard->ride->vehicle == BIRD_SPAWN);

	// The friend's copy of that spawn lags the host's bird by 150 units along its way, turned a hair less; the host's own
	// states lag by another 250 (they go another way, at another pace). Riding in the copy, the stand-in is at the door gun
	// of the bird the friend sees, not at the states' spot 400 units off it.
	const Vec  back{ -150.0f * std::sin(0.6f) * -1.0f, -150.0f * std::cos(0.6f), 0.0f };
	const auto copy = Bird({ theirs.translate.x + back.x, theirs.translate.y + back.y, theirs.translate.z }, 0.58f, -0.15f);
	const auto seatInCopy = StandInRide::ToWorld(copy, { heard->ride->x, heard->ride->y, heard->ride->z });
	const auto statesSpot = StandInRide::ToWorld(Bird({ theirs.translate.x + 2.6f * back.x, theirs.translate.y + 2.6f * back.y, theirs.translate.z }, 0.6f, -0.15f), DOOR_GUN);
	CHECK(StandInRide::Choose(*heard->ride, Loaded(), false, StandInRide::Distance(seatInCopy, statesSpot)) == Why::kInOurCopy);
	CHECK(std::abs(StandInRide::Distance(seatInCopy, copy.translate) - StandInRide::Distance(DOOR_GUN, {})) < 1.0f);  // on the bird, at the gun's reach
	CHECK(StandInRide::Distance(StandInRide::ToLocal(copy, seatInCopy), DOOR_GUN) < 0.5f);

	// They get off: no ride in the next status, and the stand-in walks again.
	status.ride.reset();
	f.fake->Deliver(1, Protocol::Encode(status, MT::kReportStatus));
	const auto after = f.fake->TakeThrough(2, Type(MT::kPlayerStatus));
	REQUIRE(!after.empty());
	const auto off = Protocol::DecodePlayerStatus(after.back());
	REQUIRE(off);
	CHECK(!off->ride);
}

namespace
{
	using StandInRide::AliasHold;

	constexpr std::uint32_t FOLLOWERS = 0x000289E4;            // Followers: its LastPlayerVertibird, filled by a script for the bird a player last rode
	constexpr std::uint32_t AUTOMATRON_VERTIBIRD = 0x01008C00;  // DLC01CompanionRobotVertibird: alias 1, an external alias of Followers'
	constexpr std::uint16_t FILL_FORCED = 1;

	AliasHold Flight() { return { .quest = QUEST_FLIGHT, .alias = BIRD_ALIAS, .fill = StandInRide::FILL_CREATED, .running = true, .shared = true, .ride = true }; }
	AliasHold LastPlayerVertibird() { return { .quest = FOLLOWERS, .alias = 16, .fill = FILL_FORCED, .running = true }; }
	AliasHold RobotVertibird() { return { .quest = AUTOMATRON_VERTIBIRD, .alias = 1, .fill = StandInRide::FILL_EXTERNAL, .running = true, .shared = true }; }
}

TEST("rides: the bird is named by the quest alias that makes it the same bird in every game, however the engine lists them")
{
	// The rig's names for one bird: quest 0002BF21 alias 7 (made by it), then 01008C00 alias 1 once airborne. Whatever
	// order the engine lists its aliases in, and whatever joins them mid-flight, Shadow of Steel's alias 7 names it.
	const std::vector<AliasHold> airborne{ RobotVertibird(), LastPlayerVertibird(), Flight() };
	REQUIRE(StandInRide::PickAlias(airborne));
	CHECK(StandInRide::PickAlias(airborne)->quest == QUEST_FLIGHT);
	CHECK(StandInRide::PickAlias(airborne)->alias == BIRD_ALIAS);
	const std::vector<AliasHold> reversed{ Flight(), LastPlayerVertibird(), RobotVertibird() };
	CHECK(StandInRide::PickAlias(reversed)->quest == QUEST_FLIGHT);
	// An external alias (another quest's, borrowed) never names it, nor a script's alias on a quest each game runs alone:
	// in a friend's game those hold the bird the friend last rode.
	CHECK(!StandInRide::PickAlias(std::vector<AliasHold>{ RobotVertibird() }));
	CHECK(!StandInRide::PickAlias(std::vector<AliasHold>{ LastPlayerVertibird() }));
	CHECK(!StandInRide::PickAlias(std::vector<AliasHold>{ RobotVertibird(), LastPlayerVertibird() }));
	// A quest made at runtime, one that is not running, or an alias ID past the wire's: nothing.
	auto runtime = Flight();
	runtime.quest = 0xFF000999;
	auto stopped = Flight();
	stopped.running = false;
	auto wide = Flight();
	wide.alias = 0x10000;
	CHECK(!StandInRide::PickAlias(std::vector<AliasHold>{ runtime, stopped, wide }));
	// The ranks: a ride OwnAction knows, then the alias that made it, then a shared quest's own alias.
	auto made = Flight();
	made.ride = false;
	made.quest = 0x00043275;
	auto sharedOwn = Flight();
	sharedOwn.ride = false;
	sharedOwn.fill = FILL_FORCED;
	sharedOwn.quest = 0x00010000;
	CHECK(StandInRide::RankOf(Flight()) > StandInRide::RankOf(made));
	CHECK(StandInRide::RankOf(made) > StandInRide::RankOf(sharedOwn));
	CHECK(StandInRide::RankOf(sharedOwn) > 0);
	CHECK(StandInRide::PickAlias(std::vector<AliasHold>{ sharedOwn, made })->quest == made.quest);
	// Equal ranks: the lower quest, then the lower alias, so both games pick the same.
	auto other = made;
	other.quest = made.quest + 1;
	auto lowAlias = made;
	lowAlias.alias = 3;
	CHECK(StandInRide::PickAlias(std::vector<AliasHold>{ other, made })->quest == made.quest);
	CHECK(StandInRide::PickAlias(std::vector<AliasHold>{ made, lowAlias })->alias == 3u);
}

TEST("rides: the same bird in both games: by its quest alias, however its reference comes and goes")
{
	const Protocol::Ride flight{ .race = VERTIBIRD_RACE, .x = -210.0f, .y = 35.0f, .z = 4.0f, .quest = QUEST_FLIGHT, .alias = BIRD_ALIAS };
	auto                 shared = flight;
	shared.vehicle = BIRD_SPAWN;  // their game started sharing it as a spawn mid-flight (it fights)
	CHECK(StandInRide::SameRide(flight, shared));
	CHECK(StandInRide::SameRide(shared, flight));
	auto otherAlias = flight;
	otherAlias.alias = 13;  // Show No Mercy's bird is another ride
	CHECK(!StandInRide::SameRide(flight, otherAlias));
	const Protocol::Ride placed{ .vehicle = PLACED_BIRD, .race = VERTIBIRD_RACE };
	auto                 placedAgain = placed;
	placedAgain.x = 12.0f;
	CHECK(StandInRide::SameRide(placed, placedAgain));
	const Protocol::Ride otherPlaced{ .vehicle = PLACED_BIRD + 1, .race = VERTIBIRD_RACE };
	CHECK(!StandInRide::SameRide(placed, otherPlaced));
	CHECK(!StandInRide::SameRide(placed, flight));
}

TEST("rides: the bird our player rides is theirs too: however far apart when its quest is shared here, else only near")
{
	const Protocol::Ride flight{ .race = VERTIBIRD_RACE, .x = -210.0f, .y = 35.0f, .z = 4.0f, .quest = QUEST_FLIGHT, .alias = BIRD_ALIAS };
	auto                 ours = Loaded();
	ours.ourRide = true;
	ours.sharedQuest = true;
	// The rig's run (a shared story): the host's bird left 40 s before the joiner's, 2052 units apart: still the bird both
	// ride, however far apart the two scenes fly.
	CHECK(StandInRide::Choose(flight, ours, false, 2052.0f) == Why::kInOurCopy);
	CHECK(StandInRide::Choose(flight, ours, true, 50000.0f) == Why::kInOurCopy);
	CHECK(StandInRide::Together(ours, std::numeric_limits<float>::infinity()));
	// Its quest not shared here (sStory = own: each game flies its own Shadow of Steel; two flares' birds): our bird is
	// theirs only within TOGETHER_RANGE. A friend on another flight thousands of units off is not pulled into ours.
	auto own = ours;
	own.sharedQuest = false;
	CHECK(StandInRide::Choose(flight, own, false, 2052.0f) == Why::kInOurCopy);
	CHECK(StandInRide::Choose(flight, own, false, StandInRide::TOGETHER_RANGE) == Why::kInOurCopy);
	CHECK(StandInRide::Choose(flight, own, false, StandInRide::TOGETHER_RANGE + 1.0f) == Why::kFar);
	CHECK(StandInRide::Choose(flight, own, true, 6000.0f) == Why::kFar);
	CHECK(!StandInRide::Together(own, std::numeric_limits<float>::quiet_NaN()));
	CHECK(!StandInRide::Together(own, std::numeric_limits<float>::infinity()));
	const Protocol::Ride flare{ .vehicle = PLACED_BIRD, .race = VERTIBIRD_RACE, .x = -210.0f, .y = 35.0f, .z = 4.0f };
	CHECK(StandInRide::Choose(flare, own, false, 5000.0f) == Why::kFar);
	// A shared quest does nothing for a bird our player does not ride: the usual range.
	auto notOurs = Loaded();
	notOurs.sharedQuest = true;
	CHECK(!StandInRide::Together(notOurs, 0.0f));
	CHECK(StandInRide::Choose(flight, notOurs, false, 2052.0f) == Why::kFar);
	// Not loaded, elsewhere, of another race, without usable 3D: still none.
	auto unloaded = ours;
	unloaded.loaded = false;
	CHECK(StandInRide::Choose(flight, unloaded, false, 0.0f) == Why::kNotLoaded);
	auto elsewhere = ours;
	elsewhere.sameSpace = false;
	CHECK(StandInRide::Choose(flight, elsewhere, false, 0.0f) == Why::kElsewhere);
	// Our player on the ground: our bird parked on its pad is used only while theirs is near it (683's rule).
	CHECK(StandInRide::Choose(flight, Loaded(), false, 2052.0f) == Why::kFar);
}

TEST("rides: of our own run's bird and our copy of theirs, the one our player rides is taken, else the one it rode in, else the nearer")
{
	using StandInRide::Candidate;
	// The rig's run: our run's bird in alias 7 (our player rides it, 2052 units from their states' spot) and our copy of
	// their spawn (67 units off): ours, the bird we ride together, whatever is nearer.
	const std::array<Candidate, 2> together{ Candidate{ .why = Why::kInOurCopy, .distance = 2052.0f, .ourRide = true }, Candidate{ .why = Why::kInOurCopy, .distance = 67.0f } };
	CHECK(StandInRide::Pick(together) == std::optional<std::size_t>{ 0 });
	const std::array<Candidate, 2> swapped{ together[1], together[0] };
	CHECK(StandInRide::Pick(swapped) == std::optional<std::size_t>{ 1 });
	// Our player on the ground: our parked bird is too far from theirs, our copy of their spawn flies with them.
	const std::array<Candidate, 2> ground{ Candidate{ .why = Why::kFar, .distance = 2052.0f }, Candidate{ .why = Why::kInOurCopy, .distance = 67.0f } };
	CHECK(StandInRide::Pick(ground) == std::optional<std::size_t>{ 1 });
	// Both may be ridden in: the one it rode in last is kept, else the nearer.
	const std::array<Candidate, 2> both{ Candidate{ .why = Why::kInOurCopy, .distance = 300.0f, .current = true }, Candidate{ .why = Why::kInOurCopy, .distance = 60.0f } };
	CHECK(StandInRide::Pick(both) == std::optional<std::size_t>{ 0 });
	const std::array<Candidate, 2> fresh{ Candidate{ .why = Why::kInOurCopy, .distance = 300.0f }, Candidate{ .why = Why::kInOurCopy, .distance = 60.0f } };
	CHECK(StandInRide::Pick(fresh) == std::optional<std::size_t>{ 1 });
	// Neither: at their spot.
	const std::array<Candidate, 2> neither{ Candidate{ .why = Why::kFar }, Candidate{ .why = Why::kNone } };
	CHECK(!StandInRide::Pick(neither));
}

TEST("rides: Shadow of Steel in two games: each names its own alias-7 bird, and each finds the other's rider in its own")
{
	// The host's bird, shared with the joiner as a spawn as well (it fought on the roof), and the joiner's own, at the same
	// marker: the host tells both names.
	const auto hostBird = Bird({ -29519.8f, 9247.8f, 2298.4f }, 1.1f);
	auto       host = OnTheBird(hostBird, CALLED_BIRD, BIRD_SPAWN);
	const std::vector<AliasHold> holds{ RobotVertibird(), Flight(), LastPlayerVertibird() };
	const auto pick = StandInRide::PickAlias(holds);
	REQUIRE(pick);
	host.quest = pick->quest;
	host.alias = static_cast<std::uint16_t>(pick->alias);
	const auto told = StandInRide::Tell(host);
	REQUIRE(told);
	CHECK(told->quest == QUEST_FLIGHT);
	CHECK(told->alias == BIRD_ALIAS);
	CHECK(told->vehicle == BIRD_SPAWN);
	CHECK(told->Valid());
	// In the joiner's game: alias 7 holds the joiner's own bird, which the joiner rides; the copy of the host's spawn flies
	// a little off it. The stand-in goes to the joiner's own.
	const std::array<StandInRide::Candidate, 2> candidates{
		StandInRide::Candidate{ .why = StandInRide::Choose(*told, [] { auto o = Loaded(); o.ourRide = true; return o; }(), false, 900.0f), .distance = 900.0f, .ourRide = true },
		StandInRide::Candidate{ .why = StandInRide::Choose(*told, Loaded(), false, 7.0f), .distance = 7.0f },
	};
	CHECK(StandInRide::Pick(candidates) == std::optional<std::size_t>{ 0 });
	// The same bird again once airborne (more aliases hold it, its spawn id came and went): the same ride, no new seat.
	auto later = *told;
	later.vehicle = 0;
	CHECK(StandInRide::SameRide(*told, later));
}
