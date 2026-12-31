#include "ServerFixture.h"

using namespace TestServer;

namespace
{
	// Join returns at Alice's Welcome, but the server tells Bob (peer 1) she joined only after it, so a
	// Take right away could miss that and leave it to be mistaken for the PlayerJoined of her rejoin.
	// Waiting for it first, then taking the rest, leaves Bob's queue empty for what comes next.
	void TakeAliceJoined(Fixture& a_f)
	{
		REQUIRE(a_f.fake->WaitFor(1, Type(MT::kPlayerJoined)));
		a_f.fake->Take(1);
	}
}

TEST("server: a player who says hello is welcomed")
{
	Fixture f;
	const auto welcome = f.Join(1, Fixture::MakeHello("Alice"));
	REQUIRE(welcome);
	CHECK(welcome->playerId != 0);
}

TEST("server: a returning player gets their old ID back")
{
	Fixture f;
	const auto first = f.Join(1, Fixture::MakeHello("Alice", 0xA11CE));
	REQUIRE(first);
	f.fake->Drop(1);
	const auto again = f.Join(2, Fixture::MakeHello("Alice", 0xA11CE));
	REQUIRE(again);
	CHECK(again->playerId == first->playerId);
}

// Review finding 2: their game restarted before the old connection timed out.
TEST("server: rejoining while the old connection is still open replaces it")
{
	Fixture f;
	const auto bob = f.Join(1, Fixture::MakeHello("Bob", 0xB0B));
	const auto alice = f.Join(2, Fixture::MakeHello("Alice", 0xA11CE));
	REQUIRE(bob);
	REQUIRE(alice);
	TakeAliceJoined(f);

	const auto again = f.Join(3, Fixture::MakeHello("Alice", 0xA11CE));
	REQUIRE(again);
	CHECK(again->playerId == alice->playerId);
	CHECK(f.fake->WaitDisconnected(2));
	// Bob saw Alice leave and come back under the same ID.
	const auto left = f.fake->WaitFor(1, Type(MT::kPlayerLeft));
	REQUIRE(left);
	CHECK(Protocol::DecodePlayerLeft(*left)->playerId == alice->playerId);
	const auto joined = f.fake->WaitFor(1, Type(MT::kPlayerJoined));
	REQUIRE(joined);
	CHECK(Protocol::DecodePlayerJoined(*joined)->playerId == alice->playerId);
}

TEST("server: a full server still lets a stale player's replacement in")
{
	Server::Options options;
	options.maxPlayers = 2;
	Fixture f{ options };
	REQUIRE(f.Join(1, Fixture::MakeHello("Bob", 0xB0B)));
	const auto alice = f.Join(2, Fixture::MakeHello("Alice", 0xA11CE));
	REQUIRE(alice);
	const auto again = f.Join(3, Fixture::MakeHello("Alice", 0xA11CE));
	REQUIRE(again);
	CHECK(again->playerId == alice->playerId);
}

// Review finding 1: Steam keeps one connection per friend, so a restarted game says hello again
// on the connection the server already has.
TEST("server: hello again on the same connection welcomes them again")
{
	Fixture f;
	const auto bob = f.Join(1, Fixture::MakeHello("Bob", 0xB0B));
	const auto alice = f.Join(2, Fixture::MakeHello("Alice", 0xA11CE));
	REQUIRE(bob);
	REQUIRE(alice);
	TakeAliceJoined(f);

	f.fake->Deliver(2, Protocol::Encode(Fixture::MakeHello("Alice", 0xA11CE)));
	const auto packet = f.fake->WaitFor(2, Type(MT::kWelcome));
	REQUIRE(packet);
	CHECK(Protocol::DecodeWelcome(*packet)->playerId == alice->playerId);
	CHECK(!f.fake->Disconnected(2));
	CHECK(f.fake->WaitFor(1, Type(MT::kPlayerLeft)));
	CHECK(f.fake->WaitFor(1, Type(MT::kPlayerJoined)));
}

// Security review: a world state can be a megabyte, so a client asking for it over and over must
// not be able to fill the host's outgoing queue. Hello again and kRequestWorldState share a budget.
// Every request is still answered in the end: the ones past the budget are owed, and all of them together get
// one world state when it refills (a test refill of a second, not ten). Hello again and again is the same:
// the latest one is answered then, once.
TEST("server: asking for the world state over and over gets only a few answers, and the rest one when the budget refills")
{
	Server::Options options;
	options.worldStateRefill = std::chrono::seconds(600);  // owed until the test moves the server clock past it (Advance), so a busy PC can't refill it early
	Fixture f{ options };
	const auto alice = f.Join(1, Fixture::MakeHello("Alice", 0xA11CE));
	REQUIRE(alice);
	// The join's own world state (from the same budget) is sent right after the Welcome, on the server's
	// thread: Take alone could run before it arrives and leave it to be counted below.
	REQUIRE(f.fake->WaitFor(1, Type(MT::kWorldState)));
	f.fake->Take(1);

	for (int i = 0; i < 20; ++i) {
		f.fake->Deliver(1, Protocol::Encode(Protocol::WorldRequest{}));
	}
	const auto atOnce = WorldStates(Received(f, 1)).size();
	CHECK(atOnce >= 1);
	CHECK(atOnce <= 3);
	CHECK(f.Logged(std::format("player {} has asked for the world too often", alice->playerId)));
	// The rest: one, owed.
	std::vector<std::vector<std::uint8_t>> later;
	f.Advance(std::chrono::seconds(601));  // the budget refills
	CHECK(Await(f, 1, MT::kWorldState, later));
	CHECK(WorldStates(later).size() == 1);
	CHECK(WorldStates(During(f, 1, std::chrono::milliseconds(300))).empty());

	for (int i = 0; i < 20; ++i) {
		f.fake->Deliver(1, Protocol::Encode(Fixture::MakeHello("Alice", 0xA11CE)));
	}
	std::vector<std::vector<std::uint8_t>> rejoined;
	REQUIRE(f.fake->Settle());  // every hello handled: the first is owed too, its budget is spent
	f.Advance(std::chrono::seconds(601));  // the budget refills: the latest hello is answered then, once
	CHECK(Await(f, 1, MT::kWelcome, rejoined));
	std::ranges::move(During(f, 1, std::chrono::milliseconds(300)), std::back_inserter(rejoined));
	CHECK(Count(rejoined, MT::kWelcome) >= 1);
	CHECK(Count(rejoined, MT::kWelcome) <= 2);  // not one per hello
	CHECK(!f.fake->Disconnected(1));
}

namespace
{
	std::vector<std::uint8_t> GearReport(std::vector<std::uint32_t> a_items)
	{
		return Protocol::Encode(Protocol::Equipment{ 0, std::move(a_items) }, MT::kEquipment);
	}

	std::optional<Protocol::Equipment> GearPassedOn(Fixture& a_f, PeerId a_to, std::chrono::milliseconds a_wait = std::chrono::milliseconds(2000))
	{
		const auto packet = a_f.fake->WaitFor(a_to, Type(MT::kPlayerEquipment), a_wait);
		return packet ? Protocol::DecodeEquipment(*packet) : std::nullopt;
	}

	constexpr std::uint32_t PISTOL = 0x0000DF42;
	constexpr std::uint32_t VAULT_SUIT = 0x0001EED7;
}

// A game sending the same list over and over (a modified one, or one that resends after loading a save) had every other
// player strip and dress its stand-in again for each copy.
TEST("server: a gear report the same as the player's last is not passed on; a changed one is, and a newcomer gets the latest")
{
	Fixture f;
	REQUIRE(f.Join(1, Fixture::MakeHello("Bob", 0xB0B)));
	const auto alice = f.Join(2, Fixture::MakeHello("Alice", 0xA11CE));
	REQUIRE(alice);
	TakeAliceJoined(f);

	f.fake->Deliver(2, GearReport({ PISTOL, VAULT_SUIT }));
	auto gear = GearPassedOn(f, 1);
	REQUIRE(gear);
	CHECK(gear->playerId == alice->playerId);
	CHECK((gear->items == std::vector<std::uint32_t>{ PISTOL, VAULT_SUIT }));

	for (int i = 0; i < 5; ++i) {
		f.fake->Deliver(2, GearReport({ PISTOL, VAULT_SUIT }));
	}
	CHECK(!GearPassedOn(f, 1, std::chrono::milliseconds(300)));

	f.fake->Deliver(2, GearReport({ VAULT_SUIT }));  // gun put away for good
	gear = GearPassedOn(f, 1);
	REQUIRE(gear);
	CHECK((gear->items == std::vector<std::uint32_t>{ VAULT_SUIT }));
	// Back to what she had before the last report: a change from the last, so passed on.
	f.fake->Deliver(2, GearReport({ PISTOL, VAULT_SUIT }));
	gear = GearPassedOn(f, 1);
	REQUIRE(gear);
	CHECK((gear->items == std::vector<std::uint32_t>{ PISTOL, VAULT_SUIT }));

	const auto carol = f.Join(3, Fixture::MakeHello("Carol", 0xCA201));
	REQUIRE(carol);
	gear = GearPassedOn(f, 3);
	REQUIRE(gear);
	CHECK(gear->playerId == alice->playerId);
	CHECK((gear->items == std::vector<std::uint32_t>{ PISTOL, VAULT_SUIT }));
}

TEST("server: a player's first gear report is passed on even when they wear nothing")
{
	Fixture f;
	REQUIRE(f.Join(1, Fixture::MakeHello("Bob", 0xB0B)));
	REQUIRE(f.Join(2, Fixture::MakeHello("Alice", 0xA11CE)));
	TakeAliceJoined(f);

	f.fake->Deliver(2, GearReport({}));
	const auto gear = GearPassedOn(f, 1);
	REQUIRE(gear);
	CHECK(gear->items.empty());
	f.fake->Deliver(2, GearReport({}));
	CHECK(!GearPassedOn(f, 1, std::chrono::milliseconds(300)));
}

TEST("server: which of a player's workshop pieces are powered goes to the others as theirs, not back to them, and is not kept")
{
	Fixture f;
	REQUIRE(f.Join(1, Fixture::MakeHello("Bob", 0xB0B)));
	const auto alice = f.Join(2, Fixture::MakeHello("Alice", 0xA11CE));
	REQUIRE(alice);
	TakeAliceJoined(f);

	const Protocol::PowerStates power{ 99, { { 0xFF000042, true }, { 0xFF000043, false } } };  // claims to be someone else's
	f.fake->Deliver(2, Protocol::Encode(power, MT::kReportWorkshopPower));
	const auto packet = f.fake->WaitFor(1, Type(MT::kWorkshopPower));
	REQUIRE(packet);
	const auto relayed = Protocol::DecodePowerStates(*packet);
	REQUIRE(relayed);
	CHECK(relayed->playerId == alice->playerId);
	CHECK(relayed->entries == power.entries);
	CHECK(Count(Received(f, 2), MT::kWorkshopPower) == 0u);

	REQUIRE(f.Join(3, Fixture::MakeHello("Carol", 0xCA201)));
	CHECK(Count(Received(f, 3), MT::kWorkshopPower) == 0u);  // Alice's game sends it all again for her
}

TEST("server: whether a player's switches and built doors stand open goes to the others as theirs, not back to them, and is not kept")
{
	Fixture f;
	REQUIRE(f.Join(1, Fixture::MakeHello("Bob", 0xB0B)));
	const auto alice = f.Join(2, Fixture::MakeHello("Alice", 0xA11CE));
	REQUIRE(alice);
	TakeAliceJoined(f);

	const Protocol::BuiltStates states{ 99, { { 0xFF000042, true }, { 0xFF000043, false } } };  // claims to be someone else's
	f.fake->Deliver(2, Protocol::Encode(states, MT::kReportBuiltStates));
	const auto packet = f.fake->WaitFor(1, Type(MT::kBuiltStates));
	REQUIRE(packet);
	const auto relayed = Protocol::DecodeBuiltStates(*packet);
	REQUIRE(relayed);
	CHECK(relayed->playerId == alice->playerId);
	CHECK(relayed->entries == states.entries);
	CHECK(Count(Received(f, 2), MT::kBuiltStates) == 0u);

	REQUIRE(f.Join(3, Fixture::MakeHello("Carol", 0xCA201)));
	CHECK(Count(Received(f, 3), MT::kBuiltStates) == 0u);  // Alice's game sends them all again for her
}

TEST("server: how damaged a player's workshop pieces are goes to the others as theirs, not back to them, and is not kept")
{
	Fixture f;
	REQUIRE(f.Join(1, Fixture::MakeHello("Bob", 0xB0B)));
	const auto alice = f.Join(2, Fixture::MakeHello("Alice", 0xA11CE));
	REQUIRE(alice);
	TakeAliceJoined(f);

	// Claims to be someone else's: a wrecked piece, one damaged and standing, one mended.
	const Protocol::PieceDamages damage{ 99, { { 0xFF000042, 0.0f, true }, { 0xFF000043, 40.0f, false }, { 0xFF000044, Protocol::NO_PIECE_HEALTH, false } } };
	f.fake->Deliver(2, Protocol::Encode(damage, MT::kReportWorkshopDamage));
	const auto packet = f.fake->WaitFor(1, Type(MT::kWorkshopDamage));
	REQUIRE(packet);
	const auto relayed = Protocol::DecodePieceDamages(*packet);
	REQUIRE(relayed);
	CHECK(relayed->playerId == alice->playerId);
	CHECK(relayed->entries == damage.entries);
	CHECK(Count(Received(f, 2), MT::kWorkshopDamage) == 0u);

	// One naming a piece no game made at runtime is dropped whole.
	auto forged = damage;
	forged.entries[1].refId = 0x0001F2A4;
	f.fake->Deliver(2, Protocol::Encode(forged, MT::kReportWorkshopDamage));
	CHECK(!f.fake->WaitFor(1, Type(MT::kWorkshopDamage), std::chrono::milliseconds(300)));

	REQUIRE(f.Join(3, Fixture::MakeHello("Carol", 0xCA201)));
	CHECK(Count(Received(f, 3), MT::kWorkshopDamage) == 0u);  // Alice's game sends it all again for her
}

TEST("server: what a player's workshop pieces count for goes to the others as theirs, not back to them, and is not kept")
{
	Fixture f;
	REQUIRE(f.Join(1, Fixture::MakeHello("Bob", 0xB0B)));
	const auto alice = f.Join(2, Fixture::MakeHello("Alice", 0xA11CE));
	REQUIRE(alice);
	TakeAliceJoined(f);

	const Protocol::ResourceStates resources{ 99, { { 0xFF000042, { 0.5f, 0, 0, 0, 0, 0 } }, { 0xFF000043, {} } } };  // claims to be someone else's
	f.fake->Deliver(2, Protocol::Encode(resources, MT::kReportWorkshopResources));
	const auto packet = f.fake->WaitFor(1, Type(MT::kWorkshopResources));
	REQUIRE(packet);
	const auto relayed = Protocol::DecodeResourceStates(*packet);
	REQUIRE(relayed);
	CHECK(relayed->playerId == alice->playerId);
	CHECK(relayed->entries == resources.entries);
	CHECK(Count(Received(f, 2), MT::kWorkshopResources) == 0u);

	REQUIRE(f.Join(3, Fixture::MakeHello("Carol", 0xCA201)));
	CHECK(Count(Received(f, 3), MT::kWorkshopResources) == 0u);  // Alice's game sends it all again for her
}

TEST("server: the weapons a player's racks show go to the others as theirs, not back to them, and are not kept")
{
	Fixture f;
	REQUIRE(f.Join(1, Fixture::MakeHello("Bob", 0xB0B)));
	const auto alice = f.Join(2, Fixture::MakeHello("Alice", 0xA11CE));
	REQUIRE(alice);
	TakeAliceJoined(f);

	// Claims to be someone else's.
	Protocol::DroppedItem gun{ .base = 0x0004F46A, .count = 1, .templateIndex = 0xFFFF, .mods = { { 0x0004F46B, 0, 0 } }, .name = "Old Reliable", .worldspace = 0x0000003C, .x = 10.0f, .y = 20.0f, .z = 30.0f };
	const Protocol::RackWeapons racks{ 99, { Protocol::RackWeapon{ 0xFF000042, gun, 0.0f, 0.0f, 1.25f, 0x0300B001, 40.0f, 20.0f, 0.0f } } };
	f.fake->Deliver(2, Protocol::Encode(racks, MT::kReportRackWeapons));
	const auto packet = f.fake->WaitFor(1, Type(MT::kRackWeapons));
	REQUIRE(packet);
	const auto relayed = Protocol::DecodeRackWeapons(*packet);
	REQUIRE(relayed);
	CHECK(relayed->playerId == alice->playerId);
	CHECK(relayed->entries == racks.entries);
	CHECK(Count(Received(f, 2), MT::kRackWeapons) == 0u);

	// One naming a weapon of the world (not one a game made at runtime) is dropped whole; so is a stack of them, and one
	// that names no rack.
	auto forged = racks;
	forged.entries[0].key = 0x0001F2A4;
	f.fake->Deliver(2, Protocol::Encode(forged, MT::kReportRackWeapons));
	auto stack = racks;
	stack.entries[0].item.count = 5;
	f.fake->Deliver(2, Protocol::Encode(stack, MT::kReportRackWeapons));
	auto rackless = racks;
	rackless.entries[0].rackBase = 0;
	f.fake->Deliver(2, Protocol::Encode(rackless, MT::kReportRackWeapons));
	CHECK(!f.fake->WaitFor(1, Type(MT::kRackWeapons), std::chrono::milliseconds(300)));

	// None now: passed on as it is, so Bob's copies go.
	f.fake->Deliver(2, Protocol::Encode(Protocol::RackWeapons{}, MT::kReportRackWeapons));
	const auto none = f.fake->WaitFor(1, Type(MT::kRackWeapons));
	REQUIRE(none);
	CHECK(Protocol::DecodeRackWeapons(*none)->entries.empty());

	REQUIRE(f.Join(3, Fixture::MakeHello("Carol", 0xCA201)));
	CHECK(Count(Received(f, 3), MT::kRackWeapons) == 0u);  // Alice's game sends it all again for her
}

TEST("server: the armor on a player's armor racks goes to the others as theirs, not back to them, and is not kept")
{
	Fixture f;
	REQUIRE(f.Join(1, Fixture::MakeHello("Bob", 0xB0B)));
	const auto alice = f.Join(2, Fixture::MakeHello("Alice", 0xA11CE));
	REQUIRE(alice);
	TakeAliceJoined(f);

	// Claims to be someone else's: one dressed, one bare.
	const Protocol::RackGears gear{ 99, { { 0xFF000042, { 0x0001F276 }, { { 0x0001F276, 1, { { 0x0004F46B, 0, 1 } } } } }, { 0xFF000043, {}, {} } } };
	f.fake->Deliver(2, Protocol::Encode(gear, MT::kReportRackGear));
	const auto packet = f.fake->WaitFor(1, Type(MT::kRackGear));
	REQUIRE(packet);
	const auto relayed = Protocol::DecodeRackGears(*packet);
	REQUIRE(relayed);
	CHECK(relayed->playerId == alice->playerId);
	CHECK(relayed->entries == gear.entries);
	CHECK(Count(Received(f, 2), MT::kRackGear) == 0u);

	// One naming an actor of the world (no game built it) is dropped whole.
	auto forged = gear;
	forged.entries[1].refId = 0x0001F2A4;
	f.fake->Deliver(2, Protocol::Encode(forged, MT::kReportRackGear));
	CHECK(!f.fake->WaitFor(1, Type(MT::kRackGear), std::chrono::milliseconds(300)));

	REQUIRE(f.Join(3, Fixture::MakeHello("Carol", 0xCA201)));
	CHECK(Count(Received(f, 3), MT::kRackGear) == 0u);  // Alice's game says it all again for her
}

TEST("server: the animation a player's built machines were last given goes to the others as theirs, not back to them, and is not kept")
{
	Fixture f;
	REQUIRE(f.Join(1, Fixture::MakeHello("Bob", 0xB0B)));
	const auto alice = f.Join(2, Fixture::MakeHello("Alice", 0xA11CE));
	REQUIRE(alice);
	TakeAliceJoined(f);

	const Protocol::BuiltAnims anims{ 99, { { 0xFF000042, true, "Manufacture" }, { 0xFF000043, false, "Level02" } } };  // claims to be someone else's
	f.fake->Deliver(2, Protocol::Encode(anims, MT::kReportBuiltAnims));
	const auto packet = f.fake->WaitFor(1, Type(MT::kBuiltAnims));
	REQUIRE(packet);
	const auto relayed = Protocol::DecodeBuiltAnims(*packet);
	REQUIRE(relayed);
	CHECK(relayed->playerId == alice->playerId);
	CHECK(relayed->entries == anims.entries);
	CHECK(Count(Received(f, 2), MT::kBuiltAnims) == 0u);

	REQUIRE(f.Join(3, Fixture::MakeHello("Carol", 0xCA201)));
	CHECK(Count(Received(f, 3), MT::kBuiltAnims) == 0u);  // Alice's game sends them all again for her
}
