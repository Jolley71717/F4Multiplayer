// Whose game runs each settlement (common/SettlementRunners.h): the wire, the server's choice, what a game tells, and a real server.

#include "ServerFixture.h"

#include "FormTranslate.h"
#include "SettlementRunners.h"
#include "WorkshopStore.h"

using namespace TestServer;

namespace
{
	using Protocol::OwnSettlement;
	using Protocol::OwnSettlements;
	using Protocol::SettlementRunner;
	using Protocol::WorkshopItem;
	using SettlementRunners::Change;
	using Changes = std::vector<Change>;
	using Runners = std::vector<SettlementRunner>;

	constexpr std::uint64_t HOST = 0x11;
	constexpr std::uint32_t WORLD = 0x0000003C;
	constexpr std::uint32_t SANCTUARY = 0x000250FE;
	constexpr std::uint32_t RED_ROCKET = 0x000250FF;
	constexpr std::uint32_t WALL = 0x0010AAAA;
	constexpr std::uint32_t PIECE = 0xFF000801;

	const OwnSettlement SANCTUARYS{ SANCTUARY, 0, WORLD, 1000.0f, 2000.0f, 0.0f };
	const OwnSettlement RED_ROCKETS{ RED_ROCKET, 0, WORLD, 90000.0f, 2000.0f, 0.0f };

	constexpr auto NOBODY = [](const OwnSettlement&) { return false; };
	constexpr auto SOMEBODY = [](const OwnSettlement&) { return true; };

	Server::Options Hosted(bool a_shared = true)
	{
		Server::Options options;
		options.hostIdentity = HOST;
		options.rules.sharedWorkshop = a_shared;
		return options;
	}

	void At(Fixture& a_f, PeerId a_peer, float a_x, std::uint32_t a_cell = 0)
	{
		StandAt(a_f, a_peer, a_cell, a_cell != 0 ? 0 : WORLD, a_x, 2000.0f, 0.0f);
		Sync(a_f, a_peer);
	}

	void Owns(Fixture& a_f, PeerId a_peer, std::vector<OwnSettlement> a_owned)
	{
		a_f.fake->Deliver(a_peer, Protocol::Encode(OwnSettlements{ std::move(a_owned) }));
		Sync(a_f, a_peer);
	}

	void Builds(Fixture& a_f, PeerId a_peer, std::uint32_t a_ref, std::uint32_t a_bench)
	{
		a_f.fake->Deliver(a_peer, Protocol::Encode(WorkshopItem{ .refId = a_ref, .op = Protocol::WorkshopOp::kPlaced, .base = WALL, .workshop = a_bench, .position = { 1000.0f, 2000.0f, 0.0f } },
									  MT::kReportWorkshopItem));
		Sync(a_f, a_peer);
	}

	std::vector<Runners> Tables(const std::vector<std::vector<std::uint8_t>>& a_packets)
	{
		std::vector<Runners> out;
		for (const auto& told : Decoded(a_packets, MT::kSettlementRunners, [](auto a_data) { return Protocol::DecodeSettlementRunners(a_data); })) {
			out.push_back(told.runners);
		}
		return out;
	}

	// The pieces scrapped in the lists (kWorkshopItems) among the packets.
	std::vector<std::uint32_t> Scrapped(const std::vector<std::vector<std::uint8_t>>& a_packets)
	{
		std::vector<std::uint32_t> out;
		for (const auto& list : Decoded(a_packets, MT::kWorkshopItems, [](auto a_data) { return Protocol::DecodeWorkshopItems(a_data); })) {
			for (const auto& item : list) {
				if (item.op == Protocol::WorkshopOp::kScrapped) {
					out.push_back(item.refId);
				}
			}
		}
		return out;
	}
}

TEST("settlement runners: both messages go on the wire and back, and nothing else decodes")
{
	const auto owned = [](std::vector<OwnSettlement> a_owned) { return Protocol::DecodeOwnSettlements(Protocol::Encode(OwnSettlements{ std::move(a_owned) })); };
	const OwnSettlement inside{ RED_ROCKET, 0x1F0, 0, 1.0f, 2.0f, 3.0f };
	CHECK((owned({ SANCTUARYS, inside }) == OwnSettlements{ { SANCTUARYS, inside } }));
	CHECK((owned({}) == OwnSettlements{}));
	CHECK((!owned({ RED_ROCKETS, SANCTUARYS })));  // not ascending
	CHECK((!owned({ SANCTUARYS, SANCTUARYS })));
	CHECK((!owned({ { PIECE, 0, WORLD, 0.0f, 0.0f, 0.0f } })));        // no workbench of a plugin
	CHECK((!owned({ { SANCTUARY, 0, 0, 0.0f, 0.0f, 0.0f } })));        // nowhere
	CHECK((!owned({ { SANCTUARY, 0x1F0, WORLD, 0.0f, 0.0f, 0.0f } })));  // inside and outside
	CHECK((!owned({ { SANCTUARY, 0, WORLD, std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f } })));

	const auto run = [](Runners a_runners) { return Protocol::DecodeSettlementRunners(Protocol::Encode(Protocol::SettlementRunners{ std::move(a_runners) })); };
	CHECK((run({ { SANCTUARY, 2 }, { RED_ROCKET, 2 } }) == Protocol::SettlementRunners{ { { SANCTUARY, 2 }, { RED_ROCKET, 2 } } }));
	CHECK((!run({ { SANCTUARY, 0 } })));
	CHECK((!run({ { RED_ROCKET, 2 }, { SANCTUARY, 2 } })));
	CHECK((!run({ { PIECE, 2 } })));
}

TEST("settlement runners: what the other side can't name is left out")
{
	// Ours: A.esp is load index 01. The session's: 02, and it has no B.esp.
	const FormIds::Mapper mapper({ "Fallout4.esm", "A.esp", "B.esp" }, { "Fallout4.esm", "C.esp", "A.esp" });
	const auto            sent = FormTranslate::Translate(Protocol::Encode(OwnSettlements{ { SANCTUARYS, { 0x01000800, 0, WORLD, 1.0f, 2.0f, 3.0f }, { 0x02000800, 0, WORLD, 0.0f, 0.0f, 0.0f } } }), mapper,
				   FormTranslate::Way::kToSession);
	const auto owned = Protocol::DecodeOwnSettlements(sent.packet);
	REQUIRE(owned);
	CHECK((owned->owned == std::vector<OwnSettlement>{ SANCTUARYS, { 0x02000800, 0, WORLD, 1.0f, 2.0f, 3.0f } }));
	const auto back = FormTranslate::Translate(Protocol::Encode(Protocol::SettlementRunners{ { { SANCTUARY, 2 }, { 0x01000800, 3 }, { 0x02000800, 2 } } }), mapper, FormTranslate::Way::kToLocal);
	const auto told = Protocol::DecodeSettlementRunners(back.packet);
	REQUIRE(told);
	CHECK((told->runners == Runners{ { SANCTUARY, 2 }, { 0x01000800, 2 } }));
}

TEST("settlement runners: the host runs what it owns, a friend what the host doesn't, the first who told among two")
{
	SettlementRunners::Book book;
	book.Report(2, { SANCTUARYS, RED_ROCKETS });
	CHECK(book.Decide(true, 0, NOBODY).empty());  // the host's game isn't in yet
	CHECK(book.Decide(true, 1, NOBODY).empty());  // ...or hasn't said
	book.Report(3, { RED_ROCKETS });
	book.Report(1, { SANCTUARYS });
	CHECK((book.Decide(true, 1, SOMEBODY) == Changes{ { SANCTUARY, 0, 1 }, { RED_ROCKET, 0, 2 } }));  // at once: nobody ran them
	CHECK((book.Message().runners == Runners{ { RED_ROCKET, 2 } }));                                 // the host's isn't told
	CHECK(book.Decide(true, 1, NOBODY).empty());
}

TEST("settlement runners: a change waits while anybody stands there")
{
	SettlementRunners::Book book;
	book.Report(1, {});
	book.Report(2, { SANCTUARYS });
	CHECK((book.Decide(true, 1, SOMEBODY) == Changes{ { SANCTUARY, 0, 2 } }));
	book.Report(1, { SANCTUARYS });  // the host becomes the owner with the friend's settlement around them
	CHECK(book.Decide(true, 1, SOMEBODY).empty());
	CHECK(book.Of(SANCTUARY) == 2);
	const auto elsewhere = [](const OwnSettlement& a_at) { return a_at.bench != SANCTUARY; };
	CHECK((book.Decide(true, 1, elsewhere) == Changes{ { SANCTUARY, 2, 1 } }));
	CHECK(book.Message().runners.empty());
	// And back: the host's world is one from before it was theirs.
	book.Report(1, {});
	CHECK(book.Decide(true, 1, SOMEBODY).empty());
	CHECK((book.Decide(true, 1, NOBODY) == Changes{ { SANCTUARY, 1, 2 } }));
}

TEST("settlement runners: one who left or lost the settlement stays named until somebody else is to run it")
{
	SettlementRunners::Book book;
	book.Report(2, { SANCTUARYS });
	CHECK((book.Decide(false, 0, NOBODY).size() == 1));  // a dedicated server: nobody's word to wait for
	book.Report(2, {});
	CHECK(book.Decide(false, 0, NOBODY).empty());
	book.Left(2);
	CHECK(book.Decide(false, 0, NOBODY).empty());
	CHECK(book.Of(SANCTUARY) == 2);
	book.Report(3, { SANCTUARYS });
	CHECK(book.Decide(false, 0, SOMEBODY).empty());
	CHECK((book.Decide(false, 0, NOBODY) == Changes{ { SANCTUARY, 2, 3 } }));
	book.Report(2, { SANCTUARYS });  // back, and it is 3's now
	CHECK(book.Decide(false, 0, NOBODY).empty());
}

TEST("settlement runners: while the host's game is away nothing changes")
{
	SettlementRunners::Book book;
	book.Report(1, { SANCTUARYS });
	book.Report(2, { SANCTUARYS, RED_ROCKETS });
	CHECK(book.Decide(true, 1, NOBODY).size() == 2);
	book.Left(1);
	CHECK(book.Decide(true, 0, NOBODY).empty());
	CHECK((book.Message().runners == Runners{ { RED_ROCKET, 2 } }));
	CHECK(book.Decide(true, 1, NOBODY).empty());  // back, and not said yet
	book.Report(1, { SANCTUARYS });
	CHECK(book.Decide(true, 1, NOBODY).empty());
}

TEST("settlement runners: a game's table says what changed, who runs what, and whose older pieces are told")
{
	SettlementRunners::Table table;
	CHECK((table.Take({ { { SANCTUARY, 2 }, { RED_ROCKET, 3 } } }) == std::vector<std::uint32_t>{ SANCTUARY, RED_ROCKET }));
	CHECK(table.Take({ { { SANCTUARY, 2 }, { RED_ROCKET, 3 } } }).empty());
	CHECK(table.RunsAny(2));
	CHECK(!table.RunsAny(1));
	CHECK((table.OfOthers(2) == std::vector<std::uint32_t>{ RED_ROCKET }));
	CHECK((table.OfOthers(1) == std::vector<std::uint32_t>{ SANCTUARY, RED_ROCKET }));
	CHECK((table.Take({ { { RED_ROCKET, 2 } } }) == std::vector<std::uint32_t>{ SANCTUARY, RED_ROCKET }));
	CHECK(table.Of(SANCTUARY) == 0);

	using SettlementRunners::SharesOlder;
	CHECK(SharesOlder(2, 2, false));   // ours to show, whatever the host lets guests share
	CHECK(!SharesOlder(3, 2, true));   // another friend's, the host's own game included
	CHECK(SharesOlder(0, 2, true));    // nobody's: as before
	CHECK(!SharesOlder(0, 2, false));
}

TEST("settlement runners: a game tells its list once, on a change, and again after a welcome even when it is empty")
{
	SettlementRunners::Reporter reporter;
	CHECK((reporter.Round({}) == OwnSettlements{}));
	CHECK(!reporter.Round({}));
	auto moved = SANCTUARYS;
	moved.bench = PIECE;  // made in play: nothing the others could name
	CHECK((reporter.Round({ RED_ROCKETS, SANCTUARYS, moved, SANCTUARYS }) == OwnSettlements{ { SANCTUARYS, RED_ROCKETS } }));
	CHECK((!reporter.Round({ SANCTUARYS, RED_ROCKETS })));
	reporter.Forget();
	CHECK((reporter.Round({ SANCTUARYS, RED_ROCKETS })));
}

TEST("workshop store: a player's pieces at one workbench are taken out, and nothing else")
{
	WorkshopStore store(100, 100);
	const auto    built = [](std::uint32_t a_player, std::uint32_t a_ref, std::uint32_t a_bench) {
        return WorkshopItem{ .playerId = a_player, .refId = a_ref, .op = Protocol::WorkshopOp::kPlaced, .base = WALL, .workshop = a_bench, .character = 7 };
	};
	store.Report(built(2, PIECE, SANCTUARY));
	store.Report(built(2, PIECE + 1, SANCTUARY));
	store.Report(built(2, PIECE + 2, RED_ROCKET));
	store.Report(built(3, PIECE, SANCTUARY));
	store.Report(built(2, 0x00012345, SANCTUARY));  // a piece of the world they moved: it is everyone's
	store.Gone(built(2, PIECE + 1, SANCTUARY), 7);  // kept as lost
	const auto out = store.TakeOut(2, SANCTUARY);
	REQUIRE(out.size() == 1);
	CHECK(out[0].refId == PIECE);
	CHECK(out[0].op == Protocol::WorkshopOp::kScrapped);
	CHECK(store.Built().size() == 3);
	CHECK(store.BuiltBy(2, 7).size() == 1);  // the one at the other workbench: the lost one isn't asked for either
	CHECK(store.TakeOut(2, SANCTUARY).empty());
	CHECK(store.Report(built(2, PIECE, SANCTUARY)).relay);  // told anew, should it be theirs again
}

TEST("server runners: a friend's settlement is told to everyone and a joiner, ahead of what stands there")
{
	Fixture f{ Hosted() };
	f.fake->SetLocal(1);
	const auto host = JoinAs(f, 1, "Host", HOST);
	const auto bob = JoinAs(f, 2, "Bob", 0x22);
	At(f, 1, 500000.0f);
	At(f, 2, 1000.0f);
	Clear(f, { 1, 2 });
	Owns(f, 2, { SANCTUARYS, RED_ROCKETS });
	CHECK(Tables(Received(f, 1)).empty());  // the host's game hasn't said
	Owns(f, 1, { RED_ROCKETS });
	CHECK((Tables(Received(f, 1)) == std::vector<Runners>{ { { SANCTUARY, bob } } }));
	CHECK((Tables(Received(f, 2)) == std::vector<Runners>{ { { SANCTUARY, bob } } }));
	Builds(f, 2, PIECE, SANCTUARY);

	f.fake->Drop(2);  // their settlement stands
	const auto carol = JoinAs(f, 3, "Carol", 0x33);
	CHECK(carol != host);
	const auto got = Received(f, 3);
	CHECK((Tables(got) == std::vector<Runners>{ { { SANCTUARY, bob } } }));
	const auto at = [&](MT a_type) { return std::ranges::find_if(got, [&](const auto& a_packet) { return Protocol::PeekType(a_packet) == a_type; }); };
	REQUIRE(at(MT::kWorkshopItems) != got.end());
	CHECK(at(MT::kSettlementRunners) < at(MT::kWorkshopItems));
}

TEST("server runners: a host who becomes the owner runs it once everyone has left, and the friend's pieces go from the others' games")
{
	Fixture f{ Hosted() };
	f.fake->SetLocal(1);
	JoinAs(f, 1, "Host", HOST);
	const auto bob = JoinAs(f, 2, "Bob", 0x22);
	JoinAs(f, 3, "Carol", 0x33);
	At(f, 1, 1500.0f);
	At(f, 2, 1000.0f);
	At(f, 3, 500000.0f);
	Owns(f, 1, {});
	Owns(f, 2, { SANCTUARYS });
	Builds(f, 2, PIECE, SANCTUARY);
	Builds(f, 2, PIECE + 1, RED_ROCKET);
	Clear(f, { 1, 2, 3 });

	Owns(f, 1, { SANCTUARYS });
	At(f, 2, 500000.0f);
	CHECK(Tables(Received(f, 3)).empty());  // the host stands there
	At(f, 1, 1000.0f, 0x1F0);               // inside a house, at the same numbers: not there
	std::vector<std::vector<std::uint8_t>> got;
	REQUIRE(Await(f, 3, MT::kSettlementRunners, got));
	CHECK((Tables(got) == std::vector<Runners>{ {} }));
	CHECK((Scrapped(got) == std::vector<std::uint32_t>{ PIECE }));
	const auto theirs = Received(f, 2);
	CHECK((Tables(theirs) == std::vector<Runners>{ {} }));
	CHECK(Scrapped(theirs).empty());  // Bob's world keeps it

	JoinAs(f, 4, "Dave", 0x44);
	const auto joined = Received(f, 4);
	CHECK((Tables(joined) == std::vector<Runners>{ {} }));
	std::size_t pieces = 0;
	for (const auto& list : Decoded(joined, MT::kWorkshopItems, [](auto a_data) { return Protocol::DecodeWorkshopItems(a_data); })) {
		for (const auto& item : list) {
			++pieces;
			CHECK(item.refId == PIECE + 1);
			CHECK(item.playerId == bob);
		}
	}
	CHECK(pieces == 1);
}

TEST("server runners: with the rule off nobody runs anything")
{
	Fixture f{ Hosted(false) };
	f.fake->SetLocal(1);
	JoinAs(f, 1, "Host", HOST);
	JoinAs(f, 2, "Bob", 0x22);
	Owns(f, 1, {});
	Owns(f, 2, { SANCTUARYS });
	CHECK(Tables(Received(f, 1)).empty());
}

TEST("settlement runners: a settler is the word of whoever runs the settlement, and the host's with nobody named")
{
	CHECK(SettlementRunners::Speaks(0, 1, true));
	CHECK(!SettlementRunners::Speaks(0, 2, false));
	CHECK(SettlementRunners::Speaks(2, 2, false));
	CHECK(!SettlementRunners::Speaks(2, 3, false));
	CHECK(!SettlementRunners::Speaks(2, 1, true));  // the host's own there are put away
}

TEST("server runners: a friend's settler is taken as one only at a settlement they run, the host's only elsewhere")
{
	Fixture f{ Hosted() };
	f.fake->SetLocal(1);
	const auto host = JoinAs(f, 1, "Host", HOST);
	const auto bob = JoinAs(f, 2, "Bob", 0x22);
	JoinAs(f, 3, "Carol", 0x33);
	Owns(f, 1, { RED_ROCKETS });
	Owns(f, 2, { SANCTUARYS });
	Clear(f, { 1, 2, 3 });
	const auto recruit = [&](PeerId a_peer, std::uint32_t a_id, std::uint32_t a_bench) {
		f.fake->Deliver(a_peer, Protocol::Encode(Protocol::Spawn{ 0, a_id, 0x00020593, 0, 0x0000003C, 1000.0f, 2000.0f, 100.0f, 0.0f, a_bench, 0, Protocol::SpawnKind::kSettler }, MT::kReportSpawn));
		Sync(f, a_peer);
	};
	recruit(2, 0xFF001001, SANCTUARY);
	recruit(2, 0xFF001002, RED_ROCKET);
	recruit(1, 0xFF001003, RED_ROCKET);
	recruit(1, 0xFF001004, SANCTUARY);
	const auto got = Decoded(Received(f, 3), MT::kSpawned, [](auto a_data) { return Protocol::DecodeSpawn(a_data); });
	REQUIRE(got.size() == 4);
	CHECK(got[0].playerId == bob);
	CHECK(got[0].kind == Protocol::SpawnKind::kSettler);
	CHECK(got[0].quest == SANCTUARY);
	CHECK(got[1].kind == Protocol::SpawnKind::kPlain);
	CHECK(got[1].quest == 0);
	CHECK(got[2].playerId == host);
	CHECK(got[2].kind == Protocol::SpawnKind::kSettler);
	CHECK(got[3].kind == Protocol::SpawnKind::kPlain);
}
