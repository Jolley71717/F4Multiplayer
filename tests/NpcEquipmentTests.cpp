#include "ServerFixture.h"

using namespace TestServer;

// NPC gear: the player who runs an NPC reports what it wears; the server keeps it, relays it to
// the others and tells newcomers.
namespace
{
	constexpr std::uint32_t RAIDER = 0x0008340C;
	constexpr std::uint32_t PIPE_PISTOL = 0x00024F55;
	constexpr std::uint32_t RAIDER_LEATHERS = 0x000B3F4E;

	std::vector<std::uint8_t> Claim(std::uint32_t a_ref)
	{
		return Protocol::Encode(std::vector<Protocol::ActorClaim>{ { a_ref, Protocol::ClaimReason::kUnowned } });
	}

	std::vector<std::uint8_t> Gear(std::uint32_t a_ref, std::vector<std::uint32_t> a_items)
	{
		return Protocol::Encode(Protocol::NpcEquipment{ 0, a_ref, std::move(a_items) }, MT::kReportNpcEquipment);
	}
}

TEST("protocol: NPC equipment round trip")
{
	const Protocol::NpcEquipment msg{ 7, RAIDER, { PIPE_PISTOL, RAIDER_LEATHERS } };
	const auto decoded = Protocol::DecodeNpcEquipment(Protocol::Encode(msg, MT::kNpcEquipment));
	REQUIRE(decoded);
	CHECK(*decoded == msg);
	// A runtime NPC is named by its spawn id (SpawnBook.h); the player and the runtime range's first id name no NPC.
	CHECK(Protocol::DecodeNpcEquipment(Protocol::Encode(Protocol::NpcEquipment{ 7, 0xFF000123, {} }, MT::kNpcEquipment)));
	CHECK(!Protocol::DecodeNpcEquipment(Protocol::Encode(Protocol::NpcEquipment{ 7, 0xFF000000, {} }, MT::kNpcEquipment)));
	CHECK(!Protocol::DecodeNpcEquipment(Protocol::Encode(Protocol::NpcEquipment{ 7, Protocol::PLAYER_REF_ID, {} }, MT::kNpcEquipment)));
}

TEST("npc gear: the owner's report reaches the others with the owner's ID")
{
	Fixture f;
	const auto alice = f.Join(1, Fixture::MakeHello("Alice"));
	REQUIRE(f.Join(2, Fixture::MakeHello("Bob")));
	REQUIRE(alice);
	f.fake->Deliver(1, Claim(RAIDER));
	REQUIRE(f.fake->WaitFor(2, Type(MT::kActorOwners)));
	f.fake->Take(2);

	f.fake->Deliver(1, Gear(RAIDER, { PIPE_PISTOL }));
	const auto packet = f.fake->WaitFor(2, Type(MT::kNpcEquipment));
	REQUIRE(packet);
	const auto gear = Protocol::DecodeNpcEquipment(*packet);
	REQUIRE(gear);
	CHECK(gear->playerId == alice->playerId);
	CHECK(gear->refId == RAIDER);
	CHECK((gear->items == std::vector<std::uint32_t>{ PIPE_PISTOL }));
	// Not echoed to the owner.
	CHECK(!f.fake->WaitFor(1, Type(MT::kNpcEquipment), std::chrono::milliseconds(300)));
}

TEST("npc gear: only the NPC's owner can report it")
{
	Fixture f;
	REQUIRE(f.Join(1, Fixture::MakeHello("Alice")));
	REQUIRE(f.Join(2, Fixture::MakeHello("Bob")));
	REQUIRE(f.Join(3, Fixture::MakeHello("Carol")));
	f.fake->Deliver(1, Claim(RAIDER));
	REQUIRE(f.fake->WaitFor(3, Type(MT::kActorOwners)));
	f.fake->Take(3);

	f.fake->Deliver(2, Gear(RAIDER, { PIPE_PISTOL }));  // Bob doesn't run it
	CHECK(!f.fake->WaitFor(3, Type(MT::kNpcEquipment), std::chrono::milliseconds(300)));
	f.fake->Deliver(2, Gear(0x00012345, { PIPE_PISTOL }));  // nobody runs this one
	CHECK(!f.fake->WaitFor(3, Type(MT::kNpcEquipment), std::chrono::milliseconds(300)));
}

TEST("npc gear: a newcomer is told what the run NPCs wear")
{
	Fixture f;
	const auto alice = f.Join(1, Fixture::MakeHello("Alice"));
	REQUIRE(alice);
	f.fake->Deliver(1, Claim(RAIDER));
	f.fake->Deliver(1, Gear(RAIDER, { PIPE_PISTOL, RAIDER_LEATHERS }));
	// The last report wins.
	f.fake->Deliver(1, Gear(RAIDER, { RAIDER_LEATHERS }));
	REQUIRE(f.fake->WaitFor(1, Type(MT::kActorOwners)));

	REQUIRE(f.Join(2, Fixture::MakeHello("Bob")));
	const auto packet = f.fake->WaitFor(2, Type(MT::kNpcEquipment));
	REQUIRE(packet);
	const auto gear = Protocol::DecodeNpcEquipment(*packet);
	REQUIRE(gear);
	CHECK(gear->playerId == alice->playerId);
	CHECK((gear->items == std::vector<std::uint32_t>{ RAIDER_LEATHERS }));
}

TEST("npc gear: forgotten when the NPC dies")
{
	Fixture f;
	REQUIRE(f.Join(1, Fixture::MakeHello("Alice")));
	f.fake->Deliver(1, Claim(RAIDER));
	f.fake->Deliver(1, Gear(RAIDER, { PIPE_PISTOL }));
	REQUIRE(f.fake->WaitFor(1, Type(MT::kActorOwners)));
	f.fake->Deliver(1, Protocol::Encode(Protocol::ActorDeath{ RAIDER, 0, true }, MT::kReportDeath));
	REQUIRE(f.fake->WaitFor(1, Type(MT::kActorOwners)));  // the death releases it

	REQUIRE(f.Join(2, Fixture::MakeHello("Bob")));
	REQUIRE(f.fake->WaitFor(2, Type(MT::kWorldState)));
	CHECK(!f.fake->WaitFor(2, Type(MT::kNpcEquipment), std::chrono::milliseconds(300)));
}

// F11: the gear kept for an NPC is its runner's. Once its runner lets it go, a newcomer used to be told the
// old gear under the next runner's name (each game rolls NPC gear on its own, so it was the wrong gear), and
// the table grew with every NPC anyone ever ran.
TEST("npc gear: after a release, a newcomer gets the next runner's gear, never the last one's")
{
	Fixture f;
	REQUIRE(f.Join(1, Fixture::MakeHello("Alice")));
	const auto bob = f.Join(2, Fixture::MakeHello("Bob"));
	REQUIRE(bob);
	f.fake->Deliver(1, Claim(RAIDER));
	f.fake->Deliver(1, Gear(RAIDER, { PIPE_PISTOL }));
	f.fake->Deliver(1, Protocol::EncodeRelease(std::vector<std::uint32_t>{ RAIDER }));  // she walked away
	REQUIRE(f.fake->WaitFor(2, Type(MT::kNpcEquipment)));                               // (her report, while she ran it)
	f.fake->Deliver(2, Claim(RAIDER));                                                  // Bob's game runs it now
	REQUIRE(f.fake->WaitFor(1, Type(MT::kActorOwners)));
	REQUIRE(f.fake->WaitFor(1, Type(MT::kActorOwners)));
	REQUIRE(f.fake->WaitFor(1, Type(MT::kActorOwners)));

	REQUIRE(f.Join(3, Fixture::MakeHello("Carol")));
	REQUIRE(f.fake->WaitFor(3, Type(MT::kWorldState)));
	CHECK(!f.fake->WaitFor(3, Type(MT::kNpcEquipment), std::chrono::milliseconds(300)));

	f.fake->Deliver(2, Gear(RAIDER, { RAIDER_LEATHERS }));
	const auto packet = f.fake->WaitFor(3, Type(MT::kNpcEquipment));
	REQUIRE(packet);
	const auto gear = Protocol::DecodeNpcEquipment(*packet);
	REQUIRE(gear);
	CHECK(gear->playerId == bob->playerId);
	CHECK((gear->items == std::vector<std::uint32_t>{ RAIDER_LEATHERS }));
	REQUIRE(f.Join(4, Fixture::MakeHello("Dan")));
	const auto told = f.fake->WaitFor(4, Type(MT::kNpcEquipment));
	REQUIRE(told);
	CHECK((Protocol::DecodeNpcEquipment(*told)->items == std::vector<std::uint32_t>{ RAIDER_LEATHERS }));
}

TEST("npc gear: an NPC taken over as a companion isn't shown to newcomers in its last runner's gear")
{
	Fixture f;
	REQUIRE(f.Join(1, Fixture::MakeHello("Alice")));
	REQUIRE(f.Join(2, Fixture::MakeHello("Bob")));
	f.fake->Deliver(1, Claim(RAIDER));
	f.fake->Deliver(1, Gear(RAIDER, { PIPE_PISTOL }));
	REQUIRE(f.fake->WaitFor(2, Type(MT::kNpcEquipment)));
	// It follows Bob now: his game takes it over at once.
	f.fake->Deliver(2, Protocol::Encode(std::vector<Protocol::ActorClaim>{ { RAIDER, Protocol::ClaimReason::kCompanion } }));
	REQUIRE(f.fake->WaitFor(1, Type(MT::kActorOwners)));
	REQUIRE(f.fake->WaitFor(1, Type(MT::kActorOwners)));

	REQUIRE(f.Join(3, Fixture::MakeHello("Carol")));
	REQUIRE(f.fake->WaitFor(3, Type(MT::kWorldState)));
	CHECK(!f.fake->WaitFor(3, Type(MT::kNpcEquipment), std::chrono::milliseconds(300)));
}

TEST("npc gear: forgotten when its runner leaves")
{
	Fixture f;
	REQUIRE(f.Join(1, Fixture::MakeHello("Alice")));
	REQUIRE(f.Join(2, Fixture::MakeHello("Bob")));
	f.fake->Deliver(1, Claim(RAIDER));
	f.fake->Deliver(1, Gear(RAIDER, { PIPE_PISTOL }));
	REQUIRE(f.fake->WaitFor(2, Type(MT::kNpcEquipment)));
	f.fake->Drop(1);
	REQUIRE(f.fake->WaitFor(2, Type(MT::kPlayerLeft)));
	f.fake->Deliver(2, Claim(RAIDER));  // Bob's game picks it up
	REQUIRE(f.fake->WaitFor(2, Type(MT::kActorOwners)));

	REQUIRE(f.Join(3, Fixture::MakeHello("Carol")));
	REQUIRE(f.fake->WaitFor(3, Type(MT::kWorldState)));
	CHECK(!f.fake->WaitFor(3, Type(MT::kNpcEquipment), std::chrono::milliseconds(300)));
}

// Protocol 83: the mods on the NPC's own reference (a robot's parts) and the power armor frame it is in.
TEST("protocol: NPC equipment carries the NPC's own mods and its frame, or says it read none")
{
	const Protocol::NpcEquipment robot{ 7, RAIDER, { PIPE_PISTOL }, true, { { 0x0100A1B2, 0, 1 }, { 0x0100A1B3, 3, 0 } }, 0x0002DB1A };
	const auto decoded = Protocol::DecodeNpcEquipment(Protocol::Encode(robot, MT::kNpcEquipment));
	REQUIRE(decoded);
	CHECK(*decoded == robot);
	// Read, and none: carried as said (the server takes it as unread while it keeps a build: SessionBuilds).
	const Protocol::NpcEquipment bare{ 7, RAIDER, {}, true, {}, 0 };
	CHECK(Protocol::DecodeNpcEquipment(Protocol::Encode(bare, MT::kNpcEquipment)) == bare);
	// Not read: no mods go, whatever the list held.
	const auto unread = Protocol::DecodeNpcEquipment(Protocol::Encode(Protocol::NpcEquipment{ 7, RAIDER, {}, false, { { 0x0100A1B2, 0, 0 } }, 0 }, MT::kNpcEquipment));
	REQUIRE(unread);
	CHECK(!unread->modsRead);
	CHECK(unread->actorMods.empty());
	// More than a robot has: none said at all, never a part of them.
	Protocol::NpcEquipment many{ 7, RAIDER, {}, true, {}, 0 };
	many.actorMods.assign(Protocol::MAX_ACTOR_MODS + 1, Protocol::ItemMod{ 0x0100A1B2, 0, 0 });
	const auto capped = Protocol::DecodeNpcEquipment(Protocol::Encode(many, MT::kNpcEquipment));
	REQUIRE(capped);
	CHECK(!capped->modsRead);
	CHECK(capped->actorMods.empty());
	// A mod made at runtime, or a frame that is, names nothing another game has.
	CHECK(!Protocol::DecodeNpcEquipment(Protocol::Encode(Protocol::NpcEquipment{ 7, RAIDER, {}, true, { { 0xFF000801, 0, 0 } }, 0 }, MT::kNpcEquipment)));
	CHECK(!Protocol::DecodeNpcEquipment(Protocol::Encode(Protocol::NpcEquipment{ 7, RAIDER, {}, true, {}, 0xFF000802 }, MT::kNpcEquipment)));
	// A flag byte with bits nobody set, and a packet cut short, are refused.
	auto packet = Protocol::Encode(bare, MT::kNpcEquipment);
	packet[1 + 4 + 4 + 1] = 0x02;
	CHECK(!Protocol::DecodeNpcEquipment(packet));
	packet = Protocol::Encode(robot, MT::kNpcEquipment);
	packet.pop_back();
	CHECK(!Protocol::DecodeNpcEquipment(packet));
}

TEST("npc gear: a newcomer is told the run NPCs' own mods and frames too")
{
	Fixture f;
	const auto alice = f.Join(1, Fixture::MakeHello("Alice"));
	REQUIRE(alice);
	f.fake->Deliver(1, Claim(RAIDER));
	const Protocol::NpcEquipment robot{ 0, RAIDER, { PIPE_PISTOL }, true, { { 0x0100A1B2, 0, 1 } }, 0x0002DB1A };
	f.fake->Deliver(1, Protocol::Encode(robot, MT::kReportNpcEquipment));
	REQUIRE(f.fake->WaitFor(1, Type(MT::kActorOwners)));

	REQUIRE(f.Join(2, Fixture::MakeHello("Bob")));
	const auto packet = f.fake->WaitFor(2, Type(MT::kNpcEquipment));
	REQUIRE(packet);
	const auto gear = Protocol::DecodeNpcEquipment(*packet);
	REQUIRE(gear);
	CHECK(gear->playerId == alice->playerId);
	CHECK(gear->modsRead);
	CHECK(gear->actorMods == robot.actorMods);
	CHECK(gear->frame == robot.frame);
}

TEST("protocol: NPC equipment says whether the NPC's own mods changed where it runs")
{
	Protocol::NpcEquipment edited{ 7, RAIDER, {}, true, { { 0x0100A1B2, 0, 1 } }, 0 };
	edited.modsChanged = true;
	const auto decoded = Protocol::DecodeNpcEquipment(Protocol::Encode(edited, MT::kNpcEquipment));
	REQUIRE(decoded);
	CHECK(*decoded == edited);
	// A change of mods that aren't said is never sent, and a bit past it is nobody's.
	auto packet = Protocol::Encode(edited, MT::kNpcEquipment);
	packet[1 + 4 + 4 + 1] = 0x07;
	CHECK(!Protocol::DecodeNpcEquipment(packet));
	Protocol::NpcEquipment unsaid{ 7, RAIDER, {}, false, {}, 0 };
	unsaid.modsChanged = true;
	const auto quiet = Protocol::DecodeNpcEquipment(Protocol::Encode(unsaid, MT::kNpcEquipment));
	REQUIRE(quiet);
	CHECK(!quiet->modsChanged);
}

// A hand-off of a robot whose copy in the new runner's game isn't the session's build yet: the others (the first runner's
// game among them) are told the session's build, never the new runner's (common/SessionBuilds.h).
TEST("npc gear: a robot handed off keeps the first runner's build in every game")
{
	Fixture f;
	REQUIRE(f.Join(1, Fixture::MakeHello("Alice")));
	REQUIRE(f.Join(2, Fixture::MakeHello("Bob")));
	const std::vector<Protocol::ItemMod> saws{ { 0x0100A102, 0, 0 } };
	const std::vector<Protocol::ItemMod> stock{ { 0x0100A101, 0, 0 } };
	f.fake->Deliver(1, Claim(RAIDER));
	f.fake->Deliver(1, Protocol::Encode(Protocol::NpcEquipment{ 0, RAIDER, {}, true, saws, 0 }, MT::kReportNpcEquipment));
	REQUIRE(f.fake->WaitFor(2, Type(MT::kNpcEquipment)));
	f.fake->Deliver(1, Protocol::EncodeRelease(std::vector<std::uint32_t>{ RAIDER }));
	f.fake->Deliver(2, Claim(RAIDER));
	REQUIRE(f.fake->WaitFor(1, Type(MT::kActorOwners)));
	REQUIRE(f.fake->WaitFor(1, Type(MT::kActorOwners)));
	REQUIRE(f.fake->WaitFor(1, Type(MT::kActorOwners)));
	f.fake->Take(1);

	f.fake->Deliver(2, Protocol::Encode(Protocol::NpcEquipment{ 0, RAIDER, {}, true, stock, 0 }, MT::kReportNpcEquipment));
	auto packet = f.fake->WaitFor(1, Type(MT::kNpcEquipment));
	REQUIRE(packet);
	auto gear = Protocol::DecodeNpcEquipment(*packet);
	REQUIRE(gear);
	CHECK(gear->modsRead);
	CHECK(gear->actorMods == saws);

	// Bob at the robot workbench: a change his game saw, which is the session's now.
	Protocol::NpcEquipment edited{ 0, RAIDER, { PIPE_PISTOL }, true, stock, 0 };
	edited.modsChanged = true;
	f.fake->Deliver(2, Protocol::Encode(edited, MT::kReportNpcEquipment));
	packet = f.fake->WaitFor(1, Type(MT::kNpcEquipment));
	REQUIRE(packet);
	gear = Protocol::DecodeNpcEquipment(*packet);
	REQUIRE(gear);
	CHECK(gear->actorMods == stock);
}

// 0.25.0: the rest of what the NPC's game rolled (src/game/RolledGear.h): the armor and weapons it carries and the mods on
// what it wears, so a friend's copy is given and has taken what its own roll differs in.
namespace
{
	constexpr std::uint32_t KNIFE = 0x0002F21A;
	constexpr std::uint32_t GOGGLES = 0x0001A2B4;

	Protocol::NpcEquipment Rolled()
	{
		Protocol::NpcEquipment gear{ 7, RAIDER, { PIPE_PISTOL, RAIDER_LEATHERS } };
		gear.rolledRead = true;
		gear.carried = { KNIFE, GOGGLES };
		gear.mods = { { PIPE_PISTOL, 4, { { 0x0100A1B2, 0, 1 }, { 0x0100A1B3, 2, 0 } } } };
		return gear;
	}
}

TEST("protocol: NPC equipment carries its rolled gear: what it carries and its worn items' mods")
{
	const auto gear = Rolled();
	const auto decoded = Protocol::DecodeNpcEquipment(Protocol::Encode(gear, MT::kNpcEquipment));
	REQUIRE(decoded);
	CHECK(*decoded == gear);
	// Said with nothing carried and no mods: still said (everything it has is what it wears).
	Protocol::NpcEquipment worn{ 7, RAIDER, { RAIDER_LEATHERS } };
	worn.rolledRead = true;
	CHECK(Protocol::DecodeNpcEquipment(Protocol::Encode(worn, MT::kNpcEquipment)) == worn);
	// Not said: none of it goes, whatever the lists held.
	auto unsaid = gear;
	unsaid.rolledRead = false;
	const auto quiet = Protocol::DecodeNpcEquipment(Protocol::Encode(unsaid, MT::kNpcEquipment));
	REQUIRE(quiet);
	CHECK(!quiet->rolledRead);
	CHECK(quiet->carried.empty());
	CHECK(quiet->mods.empty());
	CHECK(quiet->items == gear.items);
}

TEST("protocol: NPC rolled gear past the wire's bounds is not said, never said in part")
{
	// More carried than the wire holds: not said at all (a list that is not everything would strip a friend's copy).
	auto many = Rolled();
	many.carried.assign(Protocol::MAX_EQUIPMENT + 1, KNIFE);
	const auto cut = Protocol::DecodeNpcEquipment(Protocol::Encode(many, MT::kNpcEquipment));
	REQUIRE(cut);
	CHECK(!cut->rolledRead);
	CHECK(cut->carried.empty());
	// More worn than the wire holds (the worn list is cut): not said either.
	auto dressed = Rolled();
	dressed.items.assign(Protocol::MAX_EQUIPMENT + 1, RAIDER_LEATHERS);
	const auto worn = Protocol::DecodeNpcEquipment(Protocol::Encode(dressed, MT::kNpcEquipment));
	REQUIRE(worn);
	CHECK(worn->items.size() == Protocol::MAX_EQUIPMENT);
	CHECK(!worn->rolledRead);
	// Exactly as many as it holds: said.
	auto full = Rolled();
	full.carried.assign(Protocol::MAX_EQUIPMENT, KNIFE);
	const auto whole = Protocol::DecodeNpcEquipment(Protocol::Encode(full, MT::kNpcEquipment));
	REQUIRE(whole);
	CHECK(whole->rolledRead);
	CHECK(whole->carried.size() == Protocol::MAX_EQUIPMENT);
	// Mods of an item it doesn't wear, or a second entry for one, are not sent; an item's mods past MAX_ITEM_MODS are cut.
	auto odd = Rolled();
	odd.mods.push_back({ KNIFE, 1, { { 0x0100A1B4, 0, 0 } } });
	odd.mods.push_back({ PIPE_PISTOL, 1, {} });
	odd.mods[0].mods.assign(Protocol::MAX_ITEM_MODS + 3, Protocol::ItemMod{ 0x0100A1B2, 0, 0 });
	const auto sent = Protocol::DecodeNpcEquipment(Protocol::Encode(odd, MT::kNpcEquipment));
	REQUIRE(sent);
	REQUIRE(sent->mods.size() == 1u);
	CHECK(sent->mods[0].item == PIPE_PISTOL);
	CHECK(sent->mods[0].mods.size() == Protocol::MAX_ITEM_MODS);
}

TEST("protocol: NPC rolled gear that breaks its rules is refused")
{
	const auto good = Protocol::Encode(Rolled(), MT::kNpcEquipment);
	// The byte after the frame: only bit 0 means anything.
	const auto rolledAt = 1 + 4 + 4 + 1 + 2 * 4 + 1 + 4;  // type, player, ref, count, 2 items, mods flag, frame
	REQUIRE(good[rolledAt] == 1);
	auto packet = good;
	packet[rolledAt] = 2;
	CHECK(!Protocol::DecodeNpcEquipment(packet));
	// A carried count past MAX_EQUIPMENT.
	packet = good;
	packet[rolledAt + 1] = static_cast<std::uint8_t>(Protocol::MAX_EQUIPMENT + 1);
	CHECK(!Protocol::DecodeNpcEquipment(packet));
	// Mods for an item the worn list doesn't name.
	const auto modsAt = rolledAt + 1 + 1 + 2 * 4;  // carried count, 2 carried, then the mods' count
	packet = good;
	REQUIRE(packet[modsAt] == 1);
	packet[modsAt + 1] = 0x99;  // the entry's item, its low byte
	CHECK(!Protocol::DecodeNpcEquipment(packet));
	// A mod made at runtime.
	auto runtime = Rolled();
	runtime.mods[0].mods[0].mod = 0xFF000801;
	CHECK(!Protocol::DecodeNpcEquipment(Protocol::Encode(runtime, MT::kNpcEquipment)));
	// A mods count past MAX_EQUIPMENT, an item's past MAX_ITEM_MODS.
	packet = good;
	packet[modsAt] = static_cast<std::uint8_t>(Protocol::MAX_EQUIPMENT + 1);
	CHECK(!Protocol::DecodeNpcEquipment(packet));
	packet = good;
	packet[modsAt + 1 + 4 + 2] = static_cast<std::uint8_t>(Protocol::MAX_ITEM_MODS + 1);
	CHECK(!Protocol::DecodeNpcEquipment(packet));
	// The same item's mods twice.
	auto twice = Rolled();
	const auto one = Protocol::Encode(twice, MT::kNpcEquipment);
	std::vector<std::uint8_t> doubled(one.begin(), one.begin() + static_cast<std::ptrdiff_t>(modsAt));
	doubled.push_back(2);
	const std::vector<std::uint8_t> entry(one.begin() + static_cast<std::ptrdiff_t>(modsAt) + 1, one.end());
	doubled.insert(doubled.end(), entry.begin(), entry.end());
	doubled.insert(doubled.end(), entry.begin(), entry.end());
	CHECK(!Protocol::DecodeNpcEquipment(doubled));
	// Cut short, or a byte too many.
	packet = good;
	packet.pop_back();
	CHECK(!Protocol::DecodeNpcEquipment(packet));
	packet = good;
	packet.push_back(0);
	CHECK(!Protocol::DecodeNpcEquipment(packet));
}

TEST("npc gear: the owner's rolled gear reaches the others and a newcomer whole")
{
	Fixture f;
	const auto alice = f.Join(1, Fixture::MakeHello("Alice"));
	REQUIRE(f.Join(2, Fixture::MakeHello("Bob")));
	REQUIRE(alice);
	f.fake->Deliver(1, Claim(RAIDER));
	REQUIRE(f.fake->WaitFor(2, Type(MT::kActorOwners)));
	f.fake->Take(2);

	auto report = Rolled();
	report.playerId = 0;
	f.fake->Deliver(1, Protocol::Encode(report, MT::kReportNpcEquipment));
	const auto packet = f.fake->WaitFor(2, Type(MT::kNpcEquipment));
	REQUIRE(packet);
	const auto gear = Protocol::DecodeNpcEquipment(*packet);
	REQUIRE(gear);
	CHECK(gear->playerId == alice->playerId);
	CHECK(gear->rolledRead);
	CHECK(gear->carried == report.carried);
	CHECK(gear->mods == report.mods);

	REQUIRE(f.Join(3, Fixture::MakeHello("Carol")));
	const auto told = f.fake->WaitFor(3, Type(MT::kNpcEquipment));
	REQUIRE(told);
	const auto late = Protocol::DecodeNpcEquipment(*told);
	REQUIRE(late);
	CHECK(late->rolledRead);
	CHECK(late->items == report.items);
	CHECK(late->carried == report.carried);
	CHECK(late->mods == report.mods);
}

// 0.25.0: how many of each throwable the NPC holds (NpcEquipment::counts), so a friend's copy holds no more of one than it
// (a raider that threw its molotovs left a copy's two on a corpse whose loot is the owner's: the rig, 2026-11-29).
namespace
{
	constexpr std::uint32_t MOLOTOV = 0x0010C3C6;

	Protocol::NpcEquipment Counted()
	{
		auto gear = Rolled();
		gear.items.push_back(MOLOTOV);
		gear.carried.push_back(0x000E56C2);  // a frag mine, carried
		gear.counts = { { MOLOTOV, 3 }, { 0x000E56C2, 1 } };
		return gear;
	}
}

TEST("protocol: NPC rolled gear carries how many of each throwable it holds")
{
	const auto gear = Counted();
	const auto decoded = Protocol::DecodeNpcEquipment(Protocol::Encode(gear, MT::kNpcEquipment));
	REQUIRE(decoded);
	CHECK(*decoded == gear);
	// Not sent: none of an item, one it doesn't have, the same one twice. The rest go.
	auto odd = Counted();
	odd.counts.push_back({ KNIFE, 0 });
	odd.counts.push_back({ 0x00099999, 2 });
	odd.counts.push_back({ MOLOTOV, 9 });
	const auto sent = Protocol::DecodeNpcEquipment(Protocol::Encode(odd, MT::kNpcEquipment));
	REQUIRE(sent);
	CHECK(sent->counts == gear.counts);
	// Not said with the rolled gear unsaid.
	auto unsaid = Counted();
	unsaid.rolledRead = false;
	const auto quiet = Protocol::DecodeNpcEquipment(Protocol::Encode(unsaid, MT::kNpcEquipment));
	REQUIRE(quiet);
	CHECK(quiet->counts.empty());
}

TEST("protocol: NPC throwable counts that break their rules are refused")
{
	const auto good = Protocol::Encode(Counted(), MT::kNpcEquipment);
	// The counts are the packet's last 1 + 2 * 6 bytes: their count, then each item and a u16.
	const auto countsAt = good.size() - (1 + 2 * 6);
	REQUIRE(good[countsAt] == 2);
	// Past MAX_EQUIPMENT.
	auto packet = good;
	packet[countsAt] = static_cast<std::uint8_t>(Protocol::MAX_EQUIPMENT + 1);
	CHECK(!Protocol::DecodeNpcEquipment(packet));
	// None of it.
	packet = good;
	packet[countsAt + 1 + 4] = 0;
	packet[countsAt + 1 + 5] = 0;
	CHECK(!Protocol::DecodeNpcEquipment(packet));
	// An item it has neither worn nor carried.
	packet = good;
	packet[countsAt + 1] = 0x99;
	CHECK(!Protocol::DecodeNpcEquipment(packet));
	// The same item twice.
	packet = good;
	std::copy(good.begin() + static_cast<std::ptrdiff_t>(countsAt + 1), good.begin() + static_cast<std::ptrdiff_t>(countsAt + 1 + 4),
		packet.begin() + static_cast<std::ptrdiff_t>(countsAt + 1 + 6));
	CHECK(!Protocol::DecodeNpcEquipment(packet));
	// Cut short.
	packet = good;
	packet.pop_back();
	CHECK(!Protocol::DecodeNpcEquipment(packet));
}

TEST("npc gear: the owner's throwable counts reach the others and a newcomer")
{
	Fixture f;
	REQUIRE(f.Join(1, Fixture::MakeHello("Alice")));
	REQUIRE(f.Join(2, Fixture::MakeHello("Bob")));
	f.fake->Deliver(1, Claim(RAIDER));
	REQUIRE(f.fake->WaitFor(2, Type(MT::kActorOwners)));
	f.fake->Take(2);

	auto report = Counted();
	report.playerId = 0;
	f.fake->Deliver(1, Protocol::Encode(report, MT::kReportNpcEquipment));
	const auto packet = f.fake->WaitFor(2, Type(MT::kNpcEquipment));
	REQUIRE(packet);
	const auto gear = Protocol::DecodeNpcEquipment(*packet);
	REQUIRE(gear);
	CHECK(gear->counts == report.counts);

	REQUIRE(f.Join(3, Fixture::MakeHello("Carol")));
	const auto told = f.fake->WaitFor(3, Type(MT::kNpcEquipment));
	REQUIRE(told);
	const auto late = Protocol::DecodeNpcEquipment(*told);
	REQUIRE(late);
	CHECK(late->counts == report.counts);
}
