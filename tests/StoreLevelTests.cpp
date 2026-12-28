#include "ServerFixture.h"
#include "Test.h"

#include "SettlerRoster.h"
#include "game/NpcRoll.h"
#include "game/StoreLevel.h"

#include <array>
#include <optional>
#include <utility>
#include <vector>

// How much a settler's store sells: src/game/StoreLevel.h.
using namespace TestServer;
using namespace std::chrono_literals;
using Protocol::FactionRank;
using Protocol::NpcIdentity;
using StoreLevel::Change;
using Ids = std::vector<std::uint32_t>;

namespace
{
	constexpr std::uint32_t SPAWN = 0xFF001234;        // a spawn id
	constexpr std::uint32_t STORE = 0x0006E7A1;
	constexpr std::uint32_t OTHER_STORE = 0x0006E7A2;
	constexpr std::uint32_t SETTLER = 0x00019FF4;
	constexpr std::uint32_t A = 0xFF001001, B = 0xFF001002, C = 0xFF001003;  // our chests of the type, by level
	constexpr std::uint32_t THEIRS = 0xFF002001;                              // a chest nobody's word linked

	std::optional<NpcIdentity> Told(FakeTransport& a_fake, std::uint32_t a_peer, std::chrono::milliseconds a_timeout = 2s)
	{
		const auto packet = a_fake.WaitFor(a_peer, Type(MT::kNpcIdentity), a_timeout);
		return packet ? Protocol::DecodeNpcIdentity(*packet) : std::nullopt;
	}

	NpcIdentity List(std::vector<FactionRank> a_factions, std::size_t a_chests)
	{
		NpcIdentity out{ .refId = SETTLER };
		NpcRoll::SetVendorFactions(out, std::move(a_factions), a_chests);
		return out;
	}
}

TEST("store level: the links an NPC has are counted from the first level on")
{
	CHECK(StoreLevel::Linked(Ids{ 0, 0, 0 }) == 0);
	CHECK(StoreLevel::Linked(Ids{ A, 0, 0 }) == 1);
	CHECK(StoreLevel::Linked(Ids{ A, B, C }) == 3);
	CHECK(StoreLevel::Linked(Ids{ 0, B, C }) == 0);
	CHECK(StoreLevel::Linked(Ids(StoreLevel::MAX_CHESTS + 1, A)) == 0);
}

TEST("store level: a count travels as a rank no faction has, and any other rank is no count")
{
	for (std::size_t n = 1; n <= StoreLevel::MAX_CHESTS; ++n) {
		CHECK(StoreLevel::CountOf(StoreLevel::RankOf(n)) == n);
		CHECK(StoreLevel::PlainRank(StoreLevel::RankOf(n)) == 0);
	}
	CHECK(StoreLevel::RankOf(0) == 0);
	CHECK(StoreLevel::RankOf(StoreLevel::MAX_CHESTS + 1) == 0);
	for (const int rank : { -1, 0, 1, 5, 100, 109, 127 }) {
		CHECK(StoreLevel::CountOf(static_cast<std::int8_t>(rank)) == 0);
		CHECK(StoreLevel::PlainRank(static_cast<std::int8_t>(rank)) == rank);
	}
}

TEST("store level: our settler is linked to as many of our chests as the store's level has, and follows a change")
{
	const Ids chests{ A, B, C };
	CHECK((StoreLevel::Changes(Ids{ 0, 0, 0 }, Ids{}, chests, 2) == std::vector<Change>{ { 0, A }, { 1, B } }));
	CHECK(StoreLevel::Changes(Ids{ A, B, 0 }, Ids{ A, B }, chests, 2).empty());
	CHECK((StoreLevel::Changes(Ids{ A, B, 0 }, Ids{ A, B }, chests, 3) == std::vector<Change>{ { 2, C } }));
	CHECK((StoreLevel::Changes(Ids{ A, B, C }, Ids{ A, B, C }, chests, 1) == std::vector<Change>{ { 1, 0 }, { 2, 0 } }));
	// Another store: its chests in the first one's place.
	CHECK((StoreLevel::Changes(Ids{ A, B, 0 }, Ids{ A, B }, Ids{ C, THEIRS }, 1) == std::vector<Change>{ { 0, C }, { 1, 0 } }));
	// Unassigned, or the session over.
	CHECK((StoreLevel::Changes(Ids{ A, B, 0 }, Ids{ A, B }, Ids{}, 0) == std::vector<Change>{ { 0, 0 }, { 1, 0 } }));
	// Fewer chests here than their level asks for: those there are.
	CHECK((StoreLevel::Changes(Ids{ 0, 0, 0 }, Ids{}, Ids{ A }, 3) == std::vector<Change>{ { 0, A } }));
}

TEST("store level: a link our own scripts or a plugin gave is never changed, and no other is put beside it")
{
	const Ids chests{ A, B, C };
	CHECK(StoreLevel::Changes(Ids{ THEIRS, 0, 0 }, Ids{}, chests, 3).empty());
	CHECK(StoreLevel::Changes(Ids{ THEIRS, 0, 0 }, Ids{}, Ids{}, 0).empty());
	CHECK(StoreLevel::Changes(Ids{ 0, THEIRS, 0 }, Ids{}, chests, 1).empty());
	// Our own scripts gave it a store since: theirs stays, ours beside it goes.
	CHECK((StoreLevel::Changes(Ids{ THEIRS, B, 0 }, Ids{ A, B }, chests, 2) == std::vector<Change>{ { 1, 0 } }));
}

TEST("store level: a recruited settler's copy is put in the store at a plain rank, and the count is no change to it")
{
	NpcIdentity theirs{ .playerId = 1, .refId = SPAWN };
	NpcRoll::SetFactions(theirs, { { STORE, StoreLevel::RankOf(3) } });
	const auto none = [](std::uint32_t) { return false; };
	CHECK((NpcRoll::Decide(NpcRoll::Ours{ .copy = true }, theirs, none).add == std::vector<FactionRank>{ { STORE, 0 } }));
	CHECK(!NpcRoll::Decide(NpcRoll::Ours{ .copy = true, .factions = { { STORE, 0 } } }, theirs, none).Any());
}

TEST("store level: another level of the same store is news, the same one is not")
{
	NpcRoll::VendorSent sent;
	CHECK(sent.Changed(SETTLER, { { STORE, 0 } }, 1));
	CHECK(!sent.Changed(SETTLER, { { STORE, 0 } }, 1));
	CHECK(sent.Changed(SETTLER, { { STORE, 0 } }, 3));
	CHECK(!sent.Changed(SETTLER, { { STORE, 0 } }, 3));
	CHECK(sent.Changed(SETTLER, {}, 0));
	CHECK(List({ { STORE, 0 } }, 3).level == 3);
	CHECK(List({ { STORE, 0 } }, 99).level == 0);
	CHECK(List({}, 3).level == 0);
}

TEST("store level: the server tells the level with the store, its change, and a newcomer, and none once the store is gone")
{
	Fixture f;
	REQUIRE(f.Join(1, Fixture::MakeHello("Alice")));
	REQUIRE(f.Join(2, Fixture::MakeHello("Bob")));
	const auto report = [&](std::uint32_t a_peer, const NpcIdentity& a_list) { f.fake->Deliver(a_peer, Protocol::Encode(a_list, MT::kReportNpcIdentity)); };

	report(1, List({ { STORE, 0 } }, 1));
	auto told = Told(*f.fake, 2);
	REQUIRE(told);
	CHECK(told->level == 1);
	report(1, List({ { STORE, 0 } }, 3));  // the same faction: only the level is new
	told = Told(*f.fake, 2);
	REQUIRE(told);
	CHECK(told->level == 3);
	report(1, List({ { STORE, 0 } }, 3));
	CHECK(!Told(*f.fake, 2, 300ms));

	// Another game's word beside it: the highest.
	report(2, List({ { OTHER_STORE, 0 } }, 1));
	told = Told(*f.fake, 2);
	REQUIRE(told);
	CHECK(told->level == 3);
	report(2, List({}, 0));
	REQUIRE(Told(*f.fake, 2));

	REQUIRE(f.Join(3, Fixture::MakeHello("Carol")));
	const auto packet = f.fake->WaitFor(3, Type(MT::kNpcIdentities));
	REQUIRE(packet);
	const auto rolls = Protocol::DecodeNpcIdentities(*packet);
	REQUIRE(rolls && rolls->size() == 1);
	CHECK(rolls->front().level == 3);

	report(1, List({}, 0));
	told = Told(*f.fake, 2);
	REQUIRE(told);
	CHECK(told->factions.empty());
	CHECK(told->level == 0);
}

TEST("store level: the roster says which workbench the host named a settler at")
{
	SettlerRoster::Book book;
	book.Take({ 0x00001000, { SETTLER, 0x00020000 } });
	book.Take({ 0x00002000, { 0x00030000 } });
	CHECK(book.BenchOf(SETTLER) == 0x00001000);
	CHECK(book.BenchOf(0x00030000) == 0x00002000);
	CHECK(book.BenchOf(0x00040000) == 0);
	CHECK(book.BenchOf(0) == 0);
}
