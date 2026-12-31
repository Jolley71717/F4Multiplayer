// Weapons and armor in shared storage (SessionRules::storageGear) on their way down, against a real server: the host's game
// names its guns by numbers of its own and lists a container with them, and a friend who views it is told the session's numbers and
// what they stand for (common/GearTable.h). The messages themselves are in GearWireTests.cpp.

#include "ServerFixture.h"

#include "FormTranslate.h"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace
{
	using namespace TestServer;
	using Protocol::FIRST_GEAR_NUMBER;
	using Protocol::GearEntry;
	using Protocol::OwnGearItem;
	using Protocol::StorageStack;

	constexpr std::uint64_t HOST_ID = 0x0000'A11C'E000'0001;
	constexpr std::uint64_t FRIEND_ID = 0x0000'B0B0'0000'0002;
	constexpr std::uint64_t OTHER_ID = 0x0000'C0C0'0000'0003;
	constexpr PeerId        HOST_PEER = 1;
	constexpr PeerId        FRIEND_PEER = 2;
	constexpr PeerId        OTHER_PEER = 3;
	constexpr std::uint32_t CHEST = 0x0001'2345;
	constexpr std::uint32_t STIMPAK = 0x0002'3736;
	constexpr std::uint32_t BARREL = 0x0001'0001;
	constexpr std::uint32_t SIGHT = 0x0001'0002;
	constexpr std::size_t   SHARE = Protocol::MAX_GEAR_NUMBERS / 4;  // what a friend may add to the table

	Server::Options Options(bool a_gear = true)
	{
		Server::Options options;
		options.hostIdentity = HOST_ID;
		options.rules.sharedStorage = true;
		options.storagePile = true;
		options.rules.storageGear = a_gear;
		options.worldStateRefill = std::chrono::milliseconds{ 0 };
		return options;
	}

	GearEntry Gun(std::uint32_t a_mod, std::uint32_t a_base = 0x0000'4822)
	{
		return { .base = a_base, .mods = { { a_mod, 0, 1 } }, .templateIndex = 3, .name = "Old Faithful", .percent = 80 };
	}

	// A gun of its own for each a_which, none of them one of Gun's.
	GearEntry Plain(std::size_t a_which)
	{
		return { .base = static_cast<std::uint32_t>(0x0010'0000 + a_which), .mods = {}, .name = {} };
	}

	// What a friend's game makes of what it is sent, in order: a number means what it was told of it before.
	struct Viewer
	{
		std::map<std::uint32_t, GearEntry>               known;
		std::size_t                                      tables = 0;    // kGearTable packets
		std::size_t                                      told = 0;      // numbers in them
		std::size_t                                      unknown = 0;   // numbers in contents nothing was told of before
		std::size_t                                      contents = 0;  // kStorageContents packets
		std::vector<StorageStack>                        stacks;        // the last contents
		std::vector<std::pair<GearEntry, std::int32_t>>  guns;          // ... and the gear in them

		void Hear(const std::vector<std::vector<std::uint8_t>>& a_packets)
		{
			for (const auto& packet : a_packets) {
				if (Protocol::PeekType(packet) == MT::kGearTable) {
					const auto numbers = Protocol::DecodeGearNumbers(packet);
					REQUIRE(numbers);
					++tables;
					told += numbers->entries.size();
					for (const auto& [number, entry] : numbers->entries) {
						known[number] = entry;
					}
				} else if (Protocol::PeekType(packet) == MT::kStorageContents) {
					const auto listing = Protocol::DecodeStorageListing(packet);
					REQUIRE(listing);
					++contents;
					stacks = listing->stacks;
					guns.clear();
					for (const auto& stack : stacks) {
						if (!Protocol::IsGearNumber(stack.item)) {
							continue;
						}
						if (const auto it = known.find(stack.item); it != known.end()) {
							guns.push_back({ it->second, stack.count });
						} else {
							++unknown;
						}
					}
				}
			}
		}

		[[nodiscard]] std::int32_t Count(const GearEntry& a_gun) const
		{
			std::int32_t count = 0;
			for (const auto& [gun, there] : guns) {
				count += gun == a_gun ? there : 0;
			}
			return count;
		}
	};

	struct Session
	{
		Fixture f;

		explicit Session(Server::Options a_options = Options()) :
			f(std::move(a_options))
		{
			f.fake->SetLocal(HOST_PEER);
			REQUIRE(f.Join(HOST_PEER, Fixture::MakeHello("Host", HOST_ID)));
			Enter(FRIEND_PEER, Fixture::MakeHello("Guest", FRIEND_ID));
		}

		// A friend joins, and their game has nothing to settle.
		void Enter(PeerId a_peer, const Protocol::Hello& a_hello)
		{
			REQUIRE(f.Join(a_peer, a_hello));
			f.fake->Deliver(a_peer, Protocol::Encode(Protocol::StorageSettle{ 1, 0, 0, {}, {} }));
			REQUIRE(f.fake->Settle());
		}

		void Again(PeerId a_peer, const Protocol::Hello& a_hello)
		{
			f.fake->Drop(a_peer);
			REQUIRE(f.fake->Settle());
			f.fake->Take(a_peer);
			Enter(a_peer, a_hello);
		}

		void Name(PeerId a_peer, std::uint32_t a_first, std::vector<GearEntry> a_entries)
		{
			f.fake->Deliver(a_peer, Protocol::Encode(Protocol::GearNames{ a_first, std::move(a_entries) }));
		}

		// a_count guns of their own from a_from on, in as many messages as it takes.
		void NamePlain(PeerId a_peer, std::uint32_t a_first, std::size_t a_from, std::size_t a_count)
		{
			for (std::size_t i = 0; i < a_count; i += Protocol::MAX_GEAR_PER_PACKET) {
				std::vector<GearEntry> entries;
				for (std::size_t k = i; k < (std::min)(a_count, i + Protocol::MAX_GEAR_PER_PACKET); ++k) {
					entries.push_back(Plain(a_from + k));
				}
				Name(a_peer, a_first + static_cast<std::uint32_t>(i), std::move(entries));
			}
		}

		void List(std::vector<StorageStack> a_stacks)
		{
			f.fake->Deliver(HOST_PEER, Protocol::Encode(Protocol::StorageListing{ CHEST, 0, std::move(a_stacks) }, MT::kReportStorage));
			REQUIRE(f.fake->Settle());
		}

		void View(PeerId a_peer = FRIEND_PEER)
		{
			f.fake->Deliver(a_peer, Protocol::Encode(Protocol::StorageView{ CHEST, true }));
			REQUIRE(f.fake->Settle());
		}

		void Hear(Viewer& a_viewer, PeerId a_peer = FRIEND_PEER) { a_viewer.Hear(f.fake->Take(a_peer)); }
	};
}

TEST("storage gear: a friend who views the host's chest is told what its numbers stand for, then what it holds")
{
	Session s;
	s.Name(HOST_PEER, 1, { Gun(BARREL), Gun(SIGHT) });
	s.List({ { STIMPAK, 5 }, { OwnGearItem(1), 1 }, { OwnGearItem(2), 3 } });
	s.View();
	Viewer v;
	s.Hear(v);
	CHECK(v.contents == 1u);
	CHECK(v.unknown == 0u);  // (contents before the table would count here)
	CHECK(v.told == 2u);
	CHECK(v.stacks.size() == 3u);
	CHECK(v.Count(Gun(BARREL)) == 1);
	CHECK(v.Count(Gun(SIGHT)) == 3);
}

TEST("storage gear: the host's own numbers become the session's, which a friend's guns may have moved on")
{
	Session s;
	s.Name(FRIEND_PEER, 1, { Gun(SIGHT) });
	s.Name(HOST_PEER, 1, { Gun(BARREL), Gun(SIGHT) });
	s.List({ { OwnGearItem(1), 1 }, { OwnGearItem(2), 3 } });
	s.View();
	Viewer v;
	s.Hear(v);
	CHECK(v.unknown == 0u);
	CHECK(v.Count(Gun(BARREL)) == 1);
	CHECK(v.Count(Gun(SIGHT)) == 3);
	CHECK((v.known.at(FIRST_GEAR_NUMBER) == Gun(SIGHT)));  // the host's own 1 is the other gun
}

TEST("storage gear: two of the host's own numbers for one class are one stack")
{
	Session s;
	s.Name(HOST_PEER, 1, { Gun(BARREL), Gun(BARREL) });
	s.List({ { OwnGearItem(1), 2 }, { OwnGearItem(2), 3 } });
	s.View();
	Viewer v;
	s.Hear(v);
	CHECK(v.stacks.size() == 1u);
	CHECK(v.Count(Gun(BARREL)) == 5);
}

TEST("storage gear: what a friend was told isn't told again, in a view or a listing, and a new gun is")
{
	Session s;
	s.Name(HOST_PEER, 1, { Gun(BARREL) });
	s.List({ { OwnGearItem(1), 1 } });
	s.View();
	s.View();
	s.List({ { OwnGearItem(1), 2 } });
	Viewer v;
	s.Hear(v);
	CHECK(v.contents == 3u);
	CHECK(v.tables == 1u);
	CHECK(v.Count(Gun(BARREL)) == 2);

	s.Name(HOST_PEER, 2, { Gun(SIGHT) });
	s.List({ { OwnGearItem(1), 2 }, { OwnGearItem(2), 1 } });  // to a friend with the chest open
	s.Hear(v);
	CHECK(v.contents == 4u);
	CHECK(v.unknown == 0u);
	CHECK(v.told == 2u);
	CHECK(v.Count(Gun(SIGHT)) == 1);
}

TEST("storage gear: a chest with more guns than one packet names has them all told before it")
{
	Session                   s;
	constexpr std::size_t     GUNS = Protocol::MAX_GEAR_PER_PACKET + 6;
	std::vector<StorageStack> stacks;
	for (std::uint32_t i = 1; i <= GUNS; ++i) {
		stacks.push_back({ OwnGearItem(i), 1 });
	}
	s.NamePlain(HOST_PEER, 1, 0, GUNS);
	s.List(stacks);
	s.View();
	Viewer v;
	s.Hear(v);
	CHECK(v.tables == 2u);
	CHECK(v.unknown == 0u);
	CHECK(v.guns.size() == GUNS);
}

TEST("storage gear: a friend who comes back is told again, and names from 1 again")
{
	Session s;
	s.Name(HOST_PEER, 1, { Gun(BARREL) });
	s.List({ { OwnGearItem(1), 1 } });
	s.Name(FRIEND_PEER, 1, { Plain(0) });
	s.View();
	s.Again(FRIEND_PEER, Fixture::MakeHello("Guest", FRIEND_ID));
	s.Name(FRIEND_PEER, 1, { Plain(1) });  // (not taken if their old one still counted)
	s.View();
	Viewer v;
	s.Hear(v);
	CHECK(v.told == 1u);
	CHECK(v.Count(Gun(BARREL)) == 1);

	s.Name(HOST_PEER, 2, { Gun(SIGHT) });
	s.List({ { OwnGearItem(2), 1 } });
	s.Hear(v);
	REQUIRE(v.stacks.size() == 1u);
	CHECK(v.stacks[0].item == FIRST_GEAR_NUMBER + 3);  // after the host's first and the friend's two
}

TEST("storage gear: the host's names last through a load, and go as its game restarts, on the same connection or a new one")
{
	Session s;
	Viewer  v;
	s.Name(HOST_PEER, 1, { Gun(BARREL) });
	s.f.fake->Deliver(HOST_PEER, Protocol::Encode(Protocol::WorldRequest{ .reason = Protocol::WorldRequest::kLoad }));
	s.List({ { OwnGearItem(1), 1 } });
	s.View();
	s.Hear(v);
	CHECK(v.Count(Gun(BARREL)) == 1);

	for (const bool newConnection : { false, true }) {
		if (newConnection) {
			s.f.fake->Drop(HOST_PEER);
			REQUIRE(s.f.fake->Settle());
			REQUIRE(s.f.Join(HOST_PEER, Fixture::MakeHello("Host", HOST_ID)));
		} else {
			s.f.fake->Deliver(HOST_PEER, Protocol::Encode(s.f.HostHello("Host")));
		}
		const auto before = v.contents;
		s.List({ { STIMPAK, 5 }, { OwnGearItem(1), 1 } });  // a number of the game that is gone
		s.View();
		s.Hear(v);
		CHECK(v.contents == before);

		s.Name(HOST_PEER, 1, { Gun(SIGHT) });  // from 1 again
		s.List({ { OwnGearItem(1), 1 } });
		s.View();
		s.Hear(v);
		CHECK(v.Count(Gun(SIGHT)) == 1);
	}
}

TEST("storage gear: a friend who views no chest is told of no gear")
{
	Session s;
	s.Enter(OTHER_PEER, Fixture::MakeHello("Other", OTHER_ID));
	s.Name(HOST_PEER, 1, { Gun(BARREL) });
	s.Name(OTHER_PEER, 1, { Gun(SIGHT) });
	s.List({ { OwnGearItem(1), 1 } });
	s.View(FRIEND_PEER);
	s.List({ { OwnGearItem(1), 2 } });
	CHECK(Count(Received(s.f, FRIEND_PEER), MT::kGearTable) == 1u);
	CHECK(Count(Received(s.f, OTHER_PEER), MT::kGearTable) == 0u);  // everything since they joined
}

TEST("storage gear: names that leave a gap, or come twice, change nothing")
{
	Session s;
	s.Name(HOST_PEER, 1, { Gun(BARREL) });
	s.Name(HOST_PEER, 3, { Plain(0) });
	s.Name(HOST_PEER, 1, { Plain(1) });
	s.List({ { OwnGearItem(1), 1 } });
	s.View();
	Viewer v;
	s.Hear(v);
	CHECK(v.stacks.size() == 1u);
	CHECK(v.Count(Gun(BARREL)) == 1);
	CHECK(s.f.LoggedCount("names of weapons and armor: they start at 3, and 2 was expected") == 1u);
	CHECK(s.f.LoggedCount("names of weapons and armor") == 1u);  // once, for the first

	s.Name(HOST_PEER, 2, { Gun(SIGHT) });  // the next one still counts
	s.List({ { OwnGearItem(1), 1 }, { OwnGearItem(2), 1 } });
	s.Hear(v);
	CHECK(v.Count(Gun(BARREL)) == 1);
	CHECK(v.Count(Gun(SIGHT)) == 1);
}

TEST("storage gear: a gun the host named blank is left out, and the rest of the chest counts")
{
	Session s;
	s.Name(HOST_PEER, 1, { Gun(BARREL), GearEntry{}, Gun(SIGHT) });
	s.List({ { OwnGearItem(1), 1 }, { OwnGearItem(2), 1 }, { OwnGearItem(3), 1 }, { STIMPAK, 5 } });
	s.View();
	Viewer v;
	s.Hear(v);
	CHECK(v.stacks.size() == 3u);
	CHECK(v.unknown == 0u);
	CHECK(v.Count(Gun(BARREL)) == 1);
	CHECK(v.Count(Gun(SIGHT)) == 1);
	CHECK(v.stacks[0] == (StorageStack{ STIMPAK, 5 }));
}

TEST("storage gear: a listing with a number the host never named is not used at all, said once, and the next good one is")
{
	Session s;
	s.Name(HOST_PEER, 1, { Gun(BARREL) });
	s.List({ { STIMPAK, 5 }, { OwnGearItem(1), 1 }, { OwnGearItem(2), 1 } });
	s.View();
	Viewer v;
	s.Hear(v);
	CHECK(v.contents == 0u);  // (nor is the chest shared yet)

	s.List({ { STIMPAK, 5 }, { OwnGearItem(1), 1 } });
	s.View();
	s.Hear(v);
	CHECK(v.contents == 1u);
	s.List({ { STIMPAK, 2 }, { OwnGearItem(2), 1 } });
	s.Hear(v);
	CHECK(v.contents == 1u);
	CHECK(s.f.LoggedCount("storage listing with a weapon or armor it never named") == 1u);

	s.Name(HOST_PEER, 2, { Gun(SIGHT) });
	s.List({ { STIMPAK, 2 }, { OwnGearItem(2), 1 } });
	s.Hear(v);
	CHECK(v.contents == 2u);
	CHECK(v.stacks.size() == 2u);
	CHECK(v.stacks[0] == (StorageStack{ STIMPAK, 2 }));
	CHECK(v.Count(Gun(BARREL)) == 0);
	CHECK(v.Count(Gun(SIGHT)) == 1);
}

TEST("storage gear: a friend adds no more than their share of the table, coming back or not, and the host still can")
{
	Session s;
	s.NamePlain(FRIEND_PEER, 1, 0, SHARE + 10);
	s.Again(FRIEND_PEER, Fixture::MakeHello("Guest", FRIEND_ID));
	s.NamePlain(FRIEND_PEER, 1, SHARE + 10, 10);
	REQUIRE(s.f.fake->Settle());
	CHECK(s.f.LoggedTimes("weapons and armor to shared storage's table, their share") == 1u);

	// More than a friend's share, and the first of them is the next number after it.
	s.NamePlain(HOST_PEER, 1, 2 * SHARE, SHARE + 1);
	const auto last = static_cast<std::uint32_t>(SHARE + 1);
	s.List({ { OwnGearItem(1), 1 }, { OwnGearItem(last), 1 } });
	s.View();
	Viewer v;
	s.Hear(v);
	REQUIRE(v.stacks.size() == 2u);
	CHECK(v.stacks[0].item == FIRST_GEAR_NUMBER + static_cast<std::uint32_t>(SHARE));
	CHECK(v.Count(Plain(2 * SHARE)) == 1);
	CHECK(v.Count(Plain(3 * SHARE)) == 1);
}

TEST("storage gear: the table full by the host's own guns is logged once, and those it has go on")
{
	Session s;
	s.Name(FRIEND_PEER, 1, { Gun(BARREL) });
	s.NamePlain(HOST_PEER, 1, 0, Protocol::MAX_GEAR_NUMBERS - 1);
	REQUIRE(s.f.fake->Settle());
	CHECK(s.f.LoggedCount("shared storage's table of weapons and armor is full") == 0u);
	s.Name(HOST_PEER, static_cast<std::uint32_t>(Protocol::MAX_GEAR_NUMBERS), { Gun(SIGHT) });
	s.Name(FRIEND_PEER, 2, { Gun(STIMPAK), GearEntry{} });
	REQUIRE(s.f.fake->Settle());
	CHECK(s.f.LoggedCount("shared storage's table of weapons and armor is full") == 1u);
	CHECK(!s.f.Logged("their share; no more new ones"));  // (the friend is far from theirs)
	s.List({ { OwnGearItem(1), 1 }, { OwnGearItem(static_cast<std::uint32_t>(Protocol::MAX_GEAR_NUMBERS)), 1 } });
	s.View();
	Viewer v;
	s.Hear(v);
	CHECK(v.stacks.size() == 1u);
	CHECK(v.Count(Plain(0)) == 1);
}

TEST("storage gear: switched off, nothing is told of gear and a listing goes without it")
{
	Session s{ Options(false) };
	s.Name(HOST_PEER, 1, { Gun(BARREL) });
	s.List({ { STIMPAK, 5 }, { OwnGearItem(1), 1 } });
	s.View();
	Viewer v;
	s.Hear(v);
	CHECK(v.contents == 1u);
	CHECK(v.tables == 0u);
	CHECK((v.stacks == std::vector<StorageStack>{ { STIMPAK, 5 } }));
}

TEST("storage gear: with another plugin order the numbers stay, and the guns are the friend's own plugins'")
{
	const std::vector<std::string> hosts{ "Fallout4.esm", "Guns.esp", "Mods.esp" };
	const std::vector<std::string> friends{ "Fallout4.esm", "Mods.esp", "Guns.esp" };
	Fixture                        f{ Options() };
	f.fake->SetLocal(HOST_PEER);
	auto hostHello = Fixture::MakeHello("Host", HOST_ID);
	hostHello.plugins = hosts;
	REQUIRE(f.Join(HOST_PEER, hostHello));
	auto guestHello = Fixture::MakeHello("Guest", FRIEND_ID);
	guestHello.contentHash = 0x9999;
	guestHello.plugins = friends;
	REQUIRE(f.Join(FRIEND_PEER, guestHello));
	f.fake->Deliver(FRIEND_PEER, Protocol::Encode(Protocol::StorageSettle{ 1, 0, 0, {}, {} }));
	f.fake->Deliver(HOST_PEER, Protocol::Encode(Protocol::GearNames{ 1, { Gun(0x0200'0801, 0x0100'0800) } }));
	f.fake->Deliver(HOST_PEER, Protocol::Encode(Protocol::StorageListing{ CHEST, 0, { { OwnGearItem(1), 2 } } }, MT::kReportStorage));
	REQUIRE(f.fake->Settle());
	f.fake->Deliver(FRIEND_PEER, Protocol::Encode(Protocol::StorageView{ CHEST, true }));

	// The session's order is the host's, who came first; each packet as the friend's own edge hands it on.
	const FormIds::Mapper                  mapper(friends, hosts);
	std::vector<std::vector<std::uint8_t>> heard;
	for (auto& packet : Received(f, FRIEND_PEER)) {
		auto result = FormTranslate::Translate(packet, mapper, FormTranslate::Way::kToLocal);
		if (result.kind != FormTranslate::Result::Kind::kDropped) {
			heard.push_back(result.kind == FormTranslate::Result::Kind::kChanged ? std::move(result.packet) : std::move(packet));
		}
	}
	Viewer v;
	v.Hear(heard);
	CHECK((v.stacks == std::vector<StorageStack>{ { FIRST_GEAR_NUMBER, 2 } }));
	CHECK(v.Count(Gun(0x0100'0801, 0x0200'0800)) == 2);
}
