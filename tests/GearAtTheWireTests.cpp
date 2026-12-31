// The numbers weapons and armor have inside our game, on a connection and in the session (src/game/GearWire.h). The server's side is
// its own book of names (common/GearTable.h), so each message is read as the server reads it.

#include "Test.h"

#include "GearTable.h"
#include "Protocol.h"
#include "game/GearWire.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace
{
	using GearWire::Packet;
	using GearWire::Wire;
	using Protocol::ContainerChange;
	using Protocol::GearEntry;
	using MT = Protocol::MessageType;

	constexpr std::uint32_t CHEST = 0x0001'2345;
	constexpr std::uint32_t AMMO = 0x0001'F276;

	GearEntry Gun(std::uint32_t a_mod, std::string a_name = {}) { return { .base = 0x0000'4822, .mods = { { a_mod, 0, 1 } }, .name = std::move(a_name), .percent = 80 }; }

	// What the server keeps of one connection (ServerStorage.cpp's handleNameGear), and the session's table.
	struct Reader
	{
		GearTable::Table                       table;
		GearTable::Names                       names;
		std::vector<ContainerChange>           moves;     // by the session's numbers
		std::vector<Protocol::StorageListing>  listings;  // by our own
		std::vector<Protocol::StorageSettle>   settles;
		bool                                   gap = false;  // names that didn't start where they had to

		void Read(const Packet& a_packet)
		{
			switch (*Protocol::PeekType(a_packet)) {
			case MT::kHello:
				names.Clear();
				break;
			case MT::kNameGear:
				if (const auto msg = Protocol::DecodeGearNames(a_packet); msg && msg->first == names.Size() + 1) {
					for (const auto& entry : msg->entries) {
						CHECK(names.Add(table.Number(entry)));
					}
				} else {
					gap = true;
				}
				break;
			case MT::kReportContainer:
				moves.push_back(Protocol::DecodeContainerChange(a_packet).value());
				if (auto& item = moves.back().item; Protocol::IsGearNumber(item)) {
					item = names.Of(Protocol::OwnGearNumber(item));
				}
				break;
			case MT::kReportStorage:
				listings.push_back(Protocol::DecodeStorageListing(a_packet).value());
				break;
			case MT::kStorageSettle:
				settles.push_back(Protocol::DecodeStorageSettle(a_packet).value());
				break;
			default:
				break;
			}
		}

		const GearEntry* Gun(std::size_t a_move) const { return table.Find(moves.at(a_move).item); }
	};

	// Session's SendOut. False: it didn't go.
	bool Send(Wire& a_wire, Reader& a_reader, const Packet& a_packet)
	{
		const auto out = a_wire.ToServer(a_packet);
		for (const auto& some : out.names) {
			a_reader.Read(some);
		}
		if (!out.dropped) {
			a_reader.Read(out.packet ? *out.packet : a_packet);
		}
		return !out.dropped;
	}

	Packet Move(std::uint32_t a_item, std::int32_t a_count = 1) { return Protocol::Encode(ContainerChange{ CHEST, a_item, a_count }, MT::kReportContainer); }
	Packet Hello() { return Protocol::Encode(Protocol::Hello{}); }

	// More kinds than a table has numbers for.
	void Fill(Wire& a_wire)
	{
		for (std::uint32_t i = 0; a_wire.Size() < GearTable::MAX_ENTRIES; ++i) {
			REQUIRE(a_wire.Number(Gun(0x0002'0000 + i)) != 0);
		}
	}
}

TEST("gear at the wire: a gun is named right before the first message that has it, once a connection")
{
	Wire       wire;
	Reader     reader;
	const auto one = wire.Number(Gun(1));
	const auto two = wire.Number(Gun(2));
	CHECK(one != two);
	CHECK(wire.Number(Gun(1)) == one);
	CHECK(wire.ToServer(Move(two)).names.size() == 1);
	CHECK(wire.ToServer(Move(two)).names.empty());
	const auto other = wire.ToServer(Move(one, -1));
	REQUIRE(other.names.size() == 1);
	CHECK(Protocol::DecodeGearNames(other.names[0])->first == 2);
	CHECK(Protocol::DecodeContainerChange(*other.packet)->item == Protocol::OwnGearItem(2));
	CHECK(wire.Stats().named == 2);
}

TEST("gear at the wire: a move that waited while the link was down is of the same gun after it, whatever is named first there")
{
	Wire       wire;
	Reader     reader;
	const auto one = wire.Number(Gun(1));
	const auto two = wire.Number(Gun(2));
	Send(wire, reader, Hello());
	Send(wire, reader, Move(one));
	Send(wire, reader, Move(two));
	const auto waits = Move(two, -1);  // made as the link was down
	Send(wire, reader, Hello());
	Send(wire, reader, Move(wire.Number(Gun(3))));
	Send(wire, reader, Move(one));
	Send(wire, reader, waits);
	CHECK(!reader.gap);
	REQUIRE(reader.moves.size() == 5);
	CHECK(*reader.Gun(2) == Gun(3));
	CHECK(*reader.Gun(3) == Gun(1));
	CHECK(*reader.Gun(4) == Gun(2));
	CHECK(reader.names.Size() == 3);
}

TEST("gear at the wire: names start over with every hello, one on the same connection too, and a load keeps them")
{
	Wire       wire;
	Reader     reader;
	const auto gun = Move(wire.Number(Gun(1)));
	Send(wire, reader, Hello());
	Send(wire, reader, Hello());  // (the server asked for a password)
	CHECK(Send(wire, reader, gun));
	CHECK(wire.Stats().named == 1);
	Send(wire, reader, Protocol::Encode(Protocol::WorldRequest{ .sessionId = 5, .containerFrom = 0 }));
	CHECK(Send(wire, reader, gun));
	CHECK(wire.Stats().named == 1);
	Send(wire, reader, Hello());
	CHECK(Send(wire, reader, gun));
	CHECK(wire.Stats().named == 2);
	CHECK(!reader.gap);
	for (std::size_t i = 0; i < reader.moves.size(); ++i) {
		CHECK(*reader.Gun(i) == Gun(1));
	}
}

TEST("gear at the wire: a listing with a gun that has no number doesn't go at all, nor does a move of it, and the next one is named right")
{
	Wire       wire;
	Reader     reader;
	const auto gun = wire.Number(Gun(7));
	const auto gone = gun + 1;  // a number nothing has
	const Protocol::StorageListing listing{ CHEST, 3, { { AMMO, 50 }, { gun, 1 }, { gone, 1 } } };
	CHECK(!Send(wire, reader, Protocol::Encode(listing, MT::kReportStorage)));
	CHECK(reader.listings.empty());
	CHECK(!Send(wire, reader, Move(gone)));
	CHECK(!Send(wire, reader, Protocol::Encode(Protocol::OthersTook{ CHEST, gone, 1 })));
	CHECK(!Send(wire, reader, Protocol::Encode(Protocol::StashReport{ CHEST, { { gun, 1 }, { gone, 1 } } })));
	CHECK(wire.Stats().dropped == 4);
	CHECK(wire.Stats().unnamed == 4);
	// What our world owes goes without that gun.
	Protocol::StorageSettle settle;
	settle.asked = 1;
	settle.debts = { { CHEST, AMMO, 4 }, { CHEST, gun, 1 }, { CHEST, gone, 1 } };
	settle.late = { { CHEST, gone, 1 }, { CHEST, gun, -1 } };
	CHECK(Send(wire, reader, Protocol::Encode(settle)));
	REQUIRE(reader.settles.size() == 1);
	CHECK(reader.settles[0].debts.size() == 2);
	CHECK(reader.settles[0].late.size() == 1);
	CHECK(Send(wire, reader, Move(gun)));
	CHECK(!reader.gap);
	CHECK(*reader.Gun(0) == Gun(7));
}

TEST("gear at the wire: past the last number a new kind has none, and those that have one keep it")
{
	Wire wire;
	Fill(wire);
	CHECK(wire.Number(Gun(1)) == 0);
	const auto known = wire.Number(Gun(0x0002'0005));
	REQUIRE(wire.Find(known));
	CHECK(*wire.Find(known) == Gun(0x0002'0005));
	CHECK(wire.Size() == GearTable::MAX_ENTRIES);
}

TEST("gear at the wire: every kind there is a number for can be listed on one connection, and again on the next")
{
	Wire   wire;
	Reader reader;
	Fill(wire);
	for (int link = 0; link < 2; ++link) {
		Send(wire, reader, Hello());
		std::uint32_t at = 0;
		while (at < GearTable::MAX_ENTRIES) {
			Protocol::StorageListing listing{ CHEST + at, 0, {} };
			for (std::size_t i = 0; i < Protocol::MAX_STORAGE_STACKS && at < GearTable::MAX_ENTRIES; ++i, ++at) {
				listing.stacks.push_back({ GearTable::FIRST + (static_cast<std::uint32_t>(GearTable::MAX_ENTRIES) - 1 - at), 1 });
			}
			REQUIRE(Send(wire, reader, Protocol::Encode(listing, MT::kReportStorage)));
		}
		CHECK(reader.names.Size() == GearTable::MAX_ENTRIES);
	}
	CHECK(!reader.gap);
	CHECK(wire.Stats().unnamed == 0);
}

TEST("gear at the wire: the session's numbers are read as ours, and a change of a gun we weren't told keeps its place, empty")
{
	Wire                    wire;
	const auto              ours = wire.Number(Gun(9));
	const std::uint32_t     nine = GearTable::FIRST + 40;
	const std::uint32_t     eight = GearTable::FIRST;  // looks like ours of the first
	const std::uint32_t     never = GearTable::FIRST + 1;
	Protocol::GearNumbers   told{ { { eight, Gun(8) }, { nine, Gun(9) } } };
	CHECK(!wire.FromServer(Protocol::Encode(told)).packet);
	const auto read = [&](std::uint32_t a_item) {
		return Protocol::DecodeIndexedContainerChange(*wire.FromServer(Protocol::Encode(Protocol::IndexedContainerChange{ 7, 2, { CHEST, a_item, -1 } })).packet)->change;
	};
	CHECK((read(nine) == ContainerChange{ CHEST, ours, -1 }));
	const auto other = read(eight);
	CHECK(other.item != ours);
	REQUIRE(wire.Find(other.item));
	CHECK(*wire.Find(other.item) == Gun(8));
	CHECK(Protocol::IsEmpty(read(never)));
	CHECK(wire.Stats().unknown == 1);

	Protocol::WorldState world;
	world.containerFirstIndex = 3;
	world.containerChanges = { { 3, 2, { CHEST, AMMO, 5 } }, { 4, 2, { CHEST, never, 1 } }, { 5, 0, { CHEST, nine, 1 } } };
	const auto state = Protocol::DecodeWorldState(*wire.FromServer(Protocol::Encode(world)).packet);
	REQUIRE(state);
	REQUIRE(state->containerChanges.size() == 3);
	CHECK(state->containerChanges[0].change.item == AMMO);
	CHECK(Protocol::IsEmpty(state->containerChanges[1].change));
	CHECK(state->containerChanges[2].change.item == ours);

	const Protocol::StorageListing shown{ CHEST, 9, { { AMMO, 2 }, { nine, 1 }, { never, 1 } } };
	for (const auto type : { MT::kStorageContents, MT::kStorageEarlier }) {
		const auto packet = wire.FromServer(Protocol::Encode(shown, type)).packet;
		REQUIRE(packet);
		CHECK(Protocol::PeekType(*packet) == type);
		CHECK((Protocol::DecodeStorageListing(*packet)->stacks == std::vector<Protocol::StorageStack>{ { AMMO, 2 }, { ours, 1 } }));
	}
	Protocol::PileTotals totals;
	totals.entries = { { CHEST, nine, 1 } };
	CHECK(Protocol::DecodePileTotals(*wire.FromServer(Protocol::Encode(totals)).packet)->entries[0].item == ours);
}

TEST("gear at the wire: a refused move is of the gun we named, a numbered one refused later of the session's")
{
	Wire       wire;
	Reader     reader;
	const auto first = wire.Number(Gun(1));
	const auto second = wire.Number(Gun(2));
	Send(wire, reader, Hello());
	Send(wire, reader, Move(second));  // ours: 1
	static_cast<void>(wire.FromServer(Protocol::Encode(Protocol::GearNumbers{ { { GearTable::FIRST, Gun(1) } } })));
	const auto refused = [&](std::uint32_t a_index) {
		return Protocol::DecodeStorageRefusal(*wire.FromServer(Protocol::Encode(Protocol::StorageRefusal{ CHEST, GearTable::FIRST, 1, a_index, Protocol::StorageReason::kClosed })).packet)->item;
	};
	CHECK(refused(Protocol::STORAGE_NOT_NUMBERED) == second);
	CHECK(refused(12) == first);
	const auto stash = wire.FromServer(Protocol::Encode(Protocol::StashRefusal{ CHEST, Protocol::StashReason::kClosed, { { GearTable::FIRST, 1 }, { AMMO, 3 } } }));
	CHECK((Protocol::DecodeStashRefusal(*stash.packet)->stacks == std::vector<Protocol::StorageStack>{ { second, 1 }, { AMMO, 3 } }));
}

TEST("gear at the wire: with no gun in a message it goes and comes as it is, and nothing is named")
{
	Wire                    wire;
	Protocol::StorageSettle settle;
	settle.debts = { { CHEST, AMMO, 4 } };
	static_cast<void>(wire.Number(Gun(1)));  // of a session before
	for (const auto& packet : { Hello(), Move(AMMO), Protocol::Encode(Protocol::OthersTook{ CHEST, AMMO, 1 }), Protocol::Encode(settle),
			 Protocol::Encode(Protocol::StorageListing{ CHEST, 1, { { AMMO, 5 } } }, MT::kReportStorage), Protocol::Encode(Protocol::StashReport{ CHEST, { { AMMO, 5 } } }) }) {
		const auto out = wire.ToServer(packet);
		CHECK(out.names.empty());
		CHECK(!out.packet);
		CHECK(!out.dropped);
	}
	for (const auto& packet : { Protocol::Encode(Protocol::IndexedContainerChange{ 1, 2, { CHEST, AMMO, 1 } }), Protocol::Encode(Protocol::StorageListing{ CHEST, 1, { { AMMO, 5 } } }, MT::kStorageContents),
			 Protocol::Encode(Protocol::StorageRefusal{ CHEST, 0, 0, Protocol::STORAGE_NOT_NUMBERED, Protocol::StorageReason::kClosed }) }) {
		const auto in = wire.FromServer(packet);
		CHECK(!in.packet);
		CHECK(!in.dropped);
	}
	CHECK(wire.Stats().named == 0);
}
