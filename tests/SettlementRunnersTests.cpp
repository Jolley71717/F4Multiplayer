// Whose game runs each settlement (common/SettlementRunners.h): the wire, the server's choice, what a game tells, and a real server.

#include "ServerFixture.h"

#include "BenchNumbersBook.h"
#include "FormTranslate.h"
#include "SessionBack.h"
#include "SessionFile.h"
#include "SettlementRunners.h"
#include "SettlerJobs.h"
#include "TakenPieces.h"
#include "WorkshopStore.h"

#include "game/BuiltWalk.h"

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
	constexpr auto ALONE = [](std::uint32_t, std::uint32_t) { return false; };   // nobody else has built there
	constexpr auto OTHERS = [](std::uint32_t, std::uint32_t) { return true; };  // somebody else has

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
	CHECK(book.Decide(true, 0, NOBODY, ALONE).empty());  // the host's game isn't in yet
	CHECK(book.Decide(true, 1, NOBODY, ALONE).empty());  // ...or hasn't said
	book.Report(3, { RED_ROCKETS });
	book.Report(1, { SANCTUARYS });
	CHECK((book.Decide(true, 1, SOMEBODY, ALONE) == Changes{ { SANCTUARY, 0, 1 }, { RED_ROCKET, 0, 2 } }));  // at once: nobody ran them
	CHECK((book.Message().runners == Runners{ { RED_ROCKET, 2 } }));                                 // the host's isn't told
	CHECK(book.Decide(true, 1, NOBODY, ALONE).empty());
}

TEST("settlement runners: a change waits while anybody stands there")
{
	SettlementRunners::Book book;
	book.Report(1, {});
	book.Report(2, { SANCTUARYS });
	CHECK((book.Decide(true, 1, SOMEBODY, ALONE) == Changes{ { SANCTUARY, 0, 2 } }));
	book.Report(1, { SANCTUARYS });  // the host becomes the owner with the friend's settlement around them
	CHECK(book.Decide(true, 1, SOMEBODY, ALONE).empty());
	CHECK(book.Of(SANCTUARY) == 2);
	const auto elsewhere = [](const OwnSettlement& a_at) { return a_at.bench != SANCTUARY; };
	CHECK((book.Decide(true, 1, elsewhere, ALONE) == Changes{ { SANCTUARY, 2, 1 } }));
	CHECK(book.Message().runners.empty());
	// And back: the host's world is one from before it was theirs.
	book.Report(1, {});
	CHECK(book.Decide(true, 1, SOMEBODY, ALONE).empty());
	CHECK((book.Decide(true, 1, NOBODY, ALONE) == Changes{ { SANCTUARY, 1, 2 } }));
}

TEST("settlement runners: one won by both during the session is the host's, whoever's game tells of it first")
{
	using namespace std::chrono_literals;
	const SettlementRunners::Clock::time_point start{};
	SettlementRunners::Book                    book;
	book.Report(1, {}, start);
	book.Report(2, { RED_ROCKETS }, start);
	CHECK((book.Decide(true, 1, SOMEBODY, ALONE, start) == Changes{ { RED_ROCKET, 0, 2 } }));  // what they came with waits for nothing
	book.Report(2, { SANCTUARYS, RED_ROCKETS }, start + 100s);
	CHECK(book.Decide(true, 1, SOMEBODY, ALONE, start + 100s).empty());
	book.Report(1, { SANCTUARYS }, start + 104s);
	CHECK((book.Decide(true, 1, SOMEBODY, ALONE, start + 104s) == Changes{ { SANCTUARY, 0, 1 } }));
	CHECK((book.Message().runners == Runners{ { RED_ROCKET, 2 } }));
}

TEST("settlement runners: one that a friend's own press wins is the host's, whose game is given it by the quest's stage within the wait")
{
	using namespace std::chrono_literals;
	// Vault 88: the friend puts the control board in. Each game looks at what it owns every 5 s, and the host's is first made
	// its owner once the stage has come (VaultRules).
	const SettlementRunners::Clock::time_point start{};
	SettlementRunners::Book                    book;
	book.Report(1, {}, start);
	book.Report(2, {}, start);
	book.Report(2, { SANCTUARYS }, start + 100s);
	CHECK(book.Decide(true, 1, SOMEBODY, ALONE, start + 110s).empty());
	book.Report(1, { SANCTUARYS }, start + 110s);
	CHECK((book.Decide(true, 1, SOMEBODY, ALONE, start + 110s) == Changes{ { SANCTUARY, 0, 1 } }));
	CHECK(book.Decide(true, 1, SOMEBODY, ALONE, start + 200s).empty());
	CHECK(book.Of(SANCTUARY) == 1);
}

TEST("settlement runners: one a friend alone wins during the session is theirs once the host's game had time to say")
{
	using namespace std::chrono_literals;
	const SettlementRunners::Clock::time_point start{};
	SettlementRunners::Book                    book;
	book.Report(1, {}, start);
	book.Report(2, {}, start);
	book.Report(2, { SANCTUARYS }, start + 100s);
	CHECK(book.Decide(true, 1, SOMEBODY, ALONE, start + 119s).empty());
	book.Report(2, { SANCTUARYS }, start + 119s);  // told again (a load): no new wait
	CHECK((book.Decide(true, 1, SOMEBODY, ALONE, start + 120s) == Changes{ { SANCTUARY, 0, 2 } }));

	// Lost and won again is won anew.
	SettlementRunners::Book again;
	again.Report(1, {}, start);
	again.Report(2, { SANCTUARYS }, start);
	again.Report(2, {}, start + 10s);
	again.Report(2, { SANCTUARYS }, start + 50s);
	CHECK(again.Decide(true, 1, SOMEBODY, ALONE, start + 60s).empty());

	// A dedicated server has no host's game to wait for.
	SettlementRunners::Book dedicated;
	dedicated.Report(2, {}, start);
	dedicated.Report(2, { SANCTUARYS }, start + 1s);
	CHECK(dedicated.Decide(false, 0, SOMEBODY, ALONE, start + 1s).size() == 1);
}

TEST("settlement runners: one who left or lost the settlement stays named until somebody else is to run it")
{
	SettlementRunners::Book book;
	book.Report(2, { SANCTUARYS });
	CHECK((book.Decide(false, 0, NOBODY, ALONE).size() == 1));  // a dedicated server: nobody's word to wait for
	book.Report(2, {});
	CHECK(book.Decide(false, 0, NOBODY, ALONE).empty());
	book.Left(2);
	CHECK(book.Decide(false, 0, NOBODY, ALONE).empty());
	CHECK(book.Of(SANCTUARY) == 2);
	book.Report(3, { SANCTUARYS });
	CHECK(book.Decide(false, 0, SOMEBODY, ALONE).empty());
	CHECK((book.Decide(false, 0, NOBODY, ALONE) == Changes{ { SANCTUARY, 2, 3 } }));
	book.Report(2, { SANCTUARYS });  // back, and it is 3's now
	CHECK(book.Decide(false, 0, NOBODY, ALONE).empty());
}

TEST("settlement runners: while the host's game is away nothing changes")
{
	SettlementRunners::Book book;
	book.Report(1, { SANCTUARYS });
	book.Report(2, { SANCTUARYS, RED_ROCKETS });
	CHECK(book.Decide(true, 1, NOBODY, ALONE).size() == 2);
	book.Left(1);
	CHECK(book.Decide(true, 0, NOBODY, ALONE).empty());
	CHECK((book.Message().runners == Runners{ { RED_ROCKET, 2 } }));
	CHECK(book.Decide(true, 1, NOBODY, ALONE).empty());  // back, and not said yet
	book.Report(1, { SANCTUARYS });
	CHECK(book.Decide(true, 1, NOBODY, ALONE).empty());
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

namespace
{
	// As read while its area is unloaded: the workbench is in no cell, so neither a cell nor a worldspace is known.
	OwnSettlement Away(OwnSettlement a_one)
	{
		a_one.cell = 0;
		a_one.worldspace = 0;
		return a_one;
	}

	constexpr std::chrono::steady_clock::time_point START{ std::chrono::hours(1) };
}

TEST("settlement runners: a settlement stays in the list while its player is away from it")
{
	SettlementRunners::Reporter reporter;
	CHECK((reporter.Round({ SANCTUARYS, RED_ROCKETS }, START) == OwnSettlements{ { SANCTUARYS, RED_ROCKETS } }));
	CHECK((!reporter.Round({ Away(SANCTUARYS), RED_ROCKETS }, START + std::chrono::seconds(5))));         // no news
	CHECK((!reporter.Round({ Away(SANCTUARYS), Away(RED_ROCKETS) }, START + std::chrono::minutes(60))));  // however long
	CHECK(reporter.Unplaced().empty());
	// A real loss of another is told at once, with where the far one last stood.
	CHECK((reporter.Round({ Away(SANCTUARYS) }, START + std::chrono::minutes(61)) == OwnSettlements{ { SANCTUARYS } }));
	// Told again after a load, far from it: as it was.
	reporter.Forget();
	CHECK((reporter.Round({ Away(SANCTUARYS) }, START + std::chrono::minutes(62)) == OwnSettlements{ { SANCTUARYS } }));
	// And lost itself.
	CHECK((reporter.Round({}, START + std::chrono::minutes(63)) == OwnSettlements{}));
}

TEST("settlement runners: a list with a place never read waits, and the rest isn't held back for long")
{
	using SettlementRunners::Reporter;
	Reporter reporter;
	CHECK((!reporter.Round({ Away(SANCTUARYS), RED_ROCKETS }, START)));
	CHECK((reporter.Unplaced() == std::vector<std::uint32_t>{ SANCTUARY }));
	CHECK((!reporter.Round({ Away(SANCTUARYS), RED_ROCKETS }, START + Reporter::HOLD - std::chrono::seconds(1))));
	CHECK((reporter.Round({ Away(SANCTUARYS), RED_ROCKETS }, START + Reporter::HOLD) == OwnSettlements{ { RED_ROCKETS } }));
	CHECK((reporter.Round({ Away(SANCTUARYS) }, START + Reporter::HOLD + std::chrono::seconds(5)) == OwnSettlements{}));  // lost meanwhile: told at once by now
	CHECK((reporter.Round({ SANCTUARYS }, START + Reporter::HOLD + std::chrono::seconds(10)) == OwnSettlements{ { SANCTUARYS } }));
	CHECK(reporter.Unplaced().empty());
}

// Two games and the server's book. Each player's game reads what it owns; the places go missing as its player travels away.
TEST("settlement runners: a settlement two players own stays with who runs it while both are away")
{
	for (const bool hostOwns : { true, false }) {
		SettlementRunners::Book     book;
		SettlementRunners::Reporter first;   // the host's game, or a friend's where the host owns nothing
		SettlementRunners::Reporter second;  // another friend's
		const std::uint32_t         runner = hostOwns ? 1 : 2;
		const std::uint32_t         other = hostOwns ? 2 : 3;
		const auto                  tell = [&](std::uint32_t a_player, SettlementRunners::Reporter& a_game, OwnSettlement a_at, int a_second) {
			if (const auto told = a_game.Round({ a_at }, START + std::chrono::seconds(a_second))) {
				book.Report(a_player, told->owned, START + std::chrono::seconds(a_second));
			}
		};
		if (!hostOwns) {
			book.Report(1, {}, START);
		}
		tell(runner, first, SANCTUARYS, 0);
		tell(other, second, SANCTUARYS, 0);
		CHECK(book.Decide(true, 1, SOMEBODY, ALONE, START).size() == 1);
		CHECK(book.Of(SANCTUARY) == runner);
		// The runner's game reads no place first; the other's old word still holds, and nobody is there.
		tell(runner, first, Away(SANCTUARYS), 30);
		CHECK(book.Decide(true, 1, NOBODY, ALONE, START + std::chrono::seconds(30)).empty());
		tell(other, second, Away(SANCTUARYS), 35);
		CHECK(book.Decide(true, 1, NOBODY, ALONE, START + std::chrono::seconds(35)).empty());
		// The other one is back first, then the runner.
		tell(other, second, SANCTUARYS, 60);
		CHECK(book.Decide(true, 1, SOMEBODY, ALONE, START + std::chrono::seconds(90)).empty());
		tell(runner, first, SANCTUARYS, 100);
		CHECK(book.Decide(true, 1, SOMEBODY, ALONE, START + std::chrono::seconds(100)).empty());
		CHECK(book.Of(SANCTUARY) == runner);
	}
}

TEST("settlement runners: a friend as the first runner waits too while somebody stands there, if others have built there")
{
	SettlementRunners::Book book;
	std::vector<std::pair<std::uint32_t, std::uint32_t>> asked;
	const auto others = [&](std::uint32_t a_bench, std::uint32_t a_player) {
		asked.emplace_back(a_bench, a_player);
		return true;
	};
	book.Report(1, { RED_ROCKETS });
	book.Report(2, { SANCTUARYS });
	CHECK((book.Decide(true, 1, SOMEBODY, others) == Changes{ { RED_ROCKET, 0, 1 } }));  // the host at once: no game hears of it
	CHECK((asked == std::vector<std::pair<std::uint32_t, std::uint32_t>>{ { SANCTUARY, 2 } }));
	CHECK(book.Of(SANCTUARY) == 0);
	CHECK(book.Message().runners.empty());
	CHECK((book.Decide(true, 1, NOBODY, OTHERS) == Changes{ { SANCTUARY, 0, 2 } }));
	CHECK(!book.TakesOut({ RED_ROCKET, 0, 1 }));
	CHECK(book.TakesOut({ SANCTUARY, 0, 2 }));
	CHECK(book.TakesOut({ SANCTUARY, 2, 1 }));

	SettlementRunners::Book dedicated;  // no host to be the first
	dedicated.Report(1, { SANCTUARYS });
	CHECK(dedicated.Decide(false, 0, SOMEBODY, OTHERS).empty());
	CHECK((dedicated.Decide(false, 0, SOMEBODY, ALONE) == Changes{ { SANCTUARY, 0, 1 } }));
	CHECK(dedicated.TakesOut({ SANCTUARY, 0, 1 }));
}

TEST("settlement runners: those kept with the session are no first naming, and one kept as the host's is left out")
{
	SettlementRunners::Book book;
	book.Restore({ { SANCTUARY, 2 }, { RED_ROCKET, 1 } }, 1);
	CHECK((book.Message().runners == Runners{ { SANCTUARY, 2 } }));  // before anyone has said anything
	book.Report(1, {});
	CHECK(book.Decide(true, 1, NOBODY, OTHERS).empty());
	book.Report(2, { SANCTUARYS });
	CHECK(book.Decide(true, 1, NOBODY, OTHERS).empty());  // theirs already: nothing goes
	book.Report(1, { SANCTUARYS });
	CHECK(book.Decide(true, 1, SOMEBODY, ALONE).empty());  // a change, which waits
	CHECK((book.Decide(true, 1, NOBODY, ALONE) == Changes{ { SANCTUARY, 2, 1 } }));
	book.Clear();
	CHECK(book.Of(SANCTUARY) == 0);
}

TEST("settlement runners: the last word on a settlement's own pieces is the host's, and its runner's")
{
	using SettlementRunners::HasLastWord;
	CHECK(HasLastWord(1, 1, 0));
	CHECK(HasLastWord(1, 1, 2));
	CHECK(HasLastWord(2, 1, 2));
	CHECK(!HasLastWord(3, 1, 2));
	CHECK(!HasLastWord(2, 1, 0));
	CHECK(HasLastWord(2, 0, 2));  // a dedicated server
	CHECK(!HasLastWord(0, 0, 0));
}

TEST("workshop store: everybody's pieces at one workbench but the runner's are taken out, and nothing else")
{
	WorkshopStore store(100, 100);
	const auto    built = [](std::uint32_t a_player, std::uint32_t a_ref, std::uint32_t a_bench, std::uint64_t a_character = 7) {
        return WorkshopItem{ .playerId = a_player, .refId = a_ref, .op = Protocol::WorkshopOp::kPlaced, .base = WALL, .workshop = a_bench, .character = a_character };
	};
	store.Report(built(3, PIECE, SANCTUARY));
	CHECK(store.Report(built(3, PIECE, SANCTUARY, 8)).builder != 3);  // the runner's, in another world of theirs
	store.Report(built(2, 0x00012345, SANCTUARY));  // a piece of the world they moved: it is everyone's
	store.Report(built(2, PIECE + 2, RED_ROCKET));
	CHECK(!store.OthersBuiltAt(3, SANCTUARY));
	CHECK(store.TakeOut(3, SANCTUARY).empty());
	store.Report(built(2, PIECE, SANCTUARY));
	store.Report(built(2, PIECE + 1, SANCTUARY));
	store.Report(built(1, PIECE + 5, SANCTUARY));
	const auto second = store.Report(built(2, PIECE, SANCTUARY, 8)).builder;  // a second character's
	CHECK(WorkshopStore::IsBuilderId(second));
	store.Gone(built(2, PIECE + 1, SANCTUARY), 7);  // kept as lost
	CHECK(store.OthersBuiltAt(3, SANCTUARY));
	std::vector<WorkshopStore::Key> gone;
	for (const auto& item : store.TakeOut(3, SANCTUARY)) {
		CHECK(item.op == Protocol::WorkshopOp::kScrapped);
		gone.emplace_back(item.playerId, item.refId);
	}
	CHECK((gone == std::vector<WorkshopStore::Key>{ { 1, PIECE + 5 }, { 2, PIECE }, { second, PIECE } }));
	CHECK(store.Built().size() == 4);
	CHECK(store.BuiltBy(2, 7).size() == 1);  // the one at the other workbench: the lost one isn't asked for either
	CHECK(!store.OthersBuiltAt(3, SANCTUARY));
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

TEST("server runners: a host who lost the settlement leaves it to the friend who owns it, and only the host's world keeps the host's pieces")
{
	// The end of a raid that made no outpost (src/game/RaidHold.h), with a third player who owns nothing.
	Fixture f{ Hosted() };
	f.fake->SetLocal(1);
	JoinAs(f, 1, "Host", HOST);
	JoinAs(f, 2, "Bob", 0x22);
	JoinAs(f, 3, "Carol", 0x33);
	At(f, 1, 1000.0f);
	At(f, 2, 500000.0f);
	At(f, 3, 500000.0f);
	Owns(f, 1, { SANCTUARYS });
	Owns(f, 2, { SANCTUARYS });
	Owns(f, 3, {});
	Builds(f, 1, PIECE, SANCTUARY);
	Builds(f, 1, PIECE + 1, RED_ROCKET);
	Clear(f, { 1, 2, 3 });

	Owns(f, 1, {});
	CHECK(Tables(Received(f, 3)).empty());  // the host stands there still
	At(f, 1, 500000.0f);
	std::vector<std::vector<std::uint8_t>> got;
	REQUIRE(Await(f, 3, MT::kSettlementRunners, got));
	CHECK((Scrapped(got) == std::vector<std::uint32_t>{ PIECE }));  // not what stands elsewhere
	CHECK((Scrapped(Received(f, 2)) == std::vector<std::uint32_t>{ PIECE }));
	CHECK(Scrapped(Received(f, 1)).empty());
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

TEST("server runners: a settlement host and friend win together is the host's though the friend's game tells first")
{
	using namespace std::chrono_literals;
	Fixture f{ Hosted() };
	f.fake->SetLocal(1);
	JoinAs(f, 1, "Host", HOST);
	const auto bob = JoinAs(f, 2, "Bob", 0x22);
	At(f, 1, 1500.0f);
	At(f, 2, 1000.0f);
	Owns(f, 1, {});
	Owns(f, 2, {});
	Clear(f, { 1, 2 });
	Owns(f, 2, { SANCTUARYS });
	f.Advance(4s);
	Owns(f, 1, { SANCTUARYS });
	f.Advance(60s);
	Sync(f, 1);
	CHECK(Tables(Received(f, 1)).empty());  // the host's: no friend is ever named
	Owns(f, 2, { SANCTUARYS, RED_ROCKETS });  // one the host doesn't get
	CHECK(Tables(Received(f, 2)).empty());
	f.Advance(21s);
	std::vector<std::vector<std::uint8_t>> got;
	REQUIRE(Await(f, 2, MT::kSettlementRunners, got));
	CHECK((Tables(got) == std::vector<Runners>{ { { RED_ROCKET, bob } } }));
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

namespace
{
	using Kept = std::set<WorkshopStore::Key>;

	// What a game of the session keeps by what it is told: its player's own pieces it has told of (src/game/BuiltWalk.h, as
	// OnSettlementRunners goes by), and the copies it has of everyone else's.
	struct Game
	{
		std::uint32_t            player = 0;
		SettlementRunners::Table table;
		BuiltWalk::Walk          walk;
		Kept                     copies;
		std::set<std::uint32_t>  forgot;

		void Hear(const std::vector<std::vector<std::uint8_t>>& a_packets)
		{
			for (const auto& packet : a_packets) {
				if (Protocol::PeekType(packet) == MT::kSettlementRunners) {
					const auto changed = table.Take(*Protocol::DecodeSettlementRunners(packet));
					for (const auto bench : changed) {
						for (const auto ref : walk.ForgetAt(bench)) {
							if (!SettlementRunners::SharesOlder(table.Of(bench), player, false)) {
								forgot.insert(ref);
							}
						}
					}
				} else if (Protocol::PeekType(packet) == MT::kWorkshopItem) {
					Take(*Protocol::DecodeWorkshopItem(packet));
				} else if (Protocol::PeekType(packet) == MT::kWorkshopItems) {
					const auto list = Protocol::DecodeWorkshopItems(packet);
					REQUIRE(list);
					for (const auto& item : *list) {
						Take(item);
					}
				}
			}
		}

		void Take(const WorkshopItem& a_item)
		{
			CHECK(WorkshopStore::PlayerOf(a_item.playerId) != player);  // never told of their own
			if (a_item.op == Protocol::WorkshopOp::kPlaced) {
				copies.emplace(a_item.playerId, a_item.refId);
			} else {
				copies.erase({ a_item.playerId, a_item.refId });
			}
		}

		// Told of, by the walk over what stands or as it is built.
		void Told(Fixture& a_f, PeerId a_peer, std::uint32_t a_ref, std::uint32_t a_bench)
		{
			CHECK(walk.Offer({ .ref = a_ref, .bench = a_bench, .buildable = true }));
			Builds(a_f, a_peer, a_ref, a_bench);
		}
	};

	// What a joiner is told stands.
	Kept Standing(Fixture& a_f, PeerId a_peer, std::uint64_t a_identity)
	{
		Game game;
		game.player = JoinAs(a_f, a_peer, "Newcomer", a_identity);
		game.Hear(Received(a_f, a_peer));
		return game.copies;
	}
}

TEST("server runners: on a dedicated server, of two friends who both own it and told their pieces, only the runner's stay")
{
	Fixture f;
	Game    ann, bob;
	ann.player = JoinAs(f, 1, "Ann", 0x21);
	bob.player = JoinAs(f, 2, "Bob", 0x22);
	At(f, 1, 1000.0f);
	At(f, 2, 500000.0f);
	ann.Told(f, 1, PIECE, SANCTUARY);
	ann.Told(f, 1, PIECE + 9, RED_ROCKET);
	bob.Told(f, 2, PIECE, SANCTUARY);
	bob.Told(f, 2, PIECE + 1, SANCTUARY);
	Owns(f, 1, { SANCTUARYS });
	Owns(f, 2, { SANCTUARYS });
	ann.Hear(Received(f, 1));
	bob.Hear(Received(f, 2));
	CHECK(ann.table.Of(SANCTUARY) == 0);  // Ann stands among them: it waits
	CHECK(ann.copies.size() == 2);
	At(f, 1, 500000.0f);
	std::vector<std::vector<std::uint8_t>> got;
	REQUIRE(Await(f, 1, MT::kSettlementRunners, got));
	ann.Hear(got);
	bob.Hear(Received(f, 2));
	CHECK(ann.table.Of(SANCTUARY) == ann.player);
	CHECK(ann.copies.empty());
	CHECK(ann.forgot.empty());
	CHECK((bob.forgot == std::set<std::uint32_t>{ PIECE, PIECE + 1 }));
	CHECK((bob.copies == Kept{ { ann.player, PIECE }, { ann.player, PIECE + 9 } }));
	CHECK((Standing(f, 3, 0x33) == bob.copies));
}

TEST("server runners: what the host built at a place it doesn't own goes as a friend becomes its first runner, and what it owns is no change")
{
	Fixture f{ Hosted() };
	f.fake->SetLocal(1);
	Game host, bob;
	host.player = JoinAs(f, 1, "Host", HOST);
	bob.player = JoinAs(f, 2, "Bob", 0x22);
	At(f, 1, 1000.0f);
	At(f, 2, 500000.0f);
	host.Told(f, 1, PIECE, SANCTUARY);
	host.Told(f, 1, PIECE + 1, RED_ROCKET);
	bob.Told(f, 2, PIECE + 2, RED_ROCKET);
	Owns(f, 2, { SANCTUARYS });
	Owns(f, 1, { RED_ROCKETS });
	host.Hear(Received(f, 1));
	CHECK(host.table.Size() == 0);  // the host stands there
	CHECK((host.copies == Kept{ { bob.player, PIECE + 2 } }));  // at the host's: a guest's piece stays
	At(f, 1, 500000.0f);
	std::vector<std::vector<std::uint8_t>> got;
	REQUIRE(Await(f, 1, MT::kSettlementRunners, got));
	host.Hear(got);
	bob.Hear(Received(f, 2));
	CHECK((host.forgot == std::set<std::uint32_t>{ PIECE }));
	CHECK((bob.copies == Kept{ { host.player, PIECE + 1 } }));
	CHECK(bob.forgot.empty());
}

TEST("server runners: what a third player added goes with the former runner's as the runner changes")
{
	Fixture f{ Hosted() };
	f.fake->SetLocal(1);
	Game host, bob, carol;
	host.player = JoinAs(f, 1, "Host", HOST);
	bob.player = JoinAs(f, 2, "Bob", 0x22);
	carol.player = JoinAs(f, 3, "Carol", 0x33);
	for (const PeerId peer : { 1, 2, 3 }) {
		At(f, peer, 500000.0f);
	}
	Owns(f, 1, {});
	Owns(f, 2, { SANCTUARYS });
	bob.Hear(Received(f, 2));
	host.Hear(Received(f, 1));
	carol.Hear(Received(f, 3));
	CHECK(host.table.Of(SANCTUARY) == bob.player);  // at once: nobody else had built there
	bob.Told(f, 2, PIECE, SANCTUARY);
	carol.Told(f, 3, PIECE, SANCTUARY);
	host.Told(f, 1, PIECE + 1, SANCTUARY);
	Owns(f, 1, { SANCTUARYS });
	host.Hear(Received(f, 1));
	bob.Hear(Received(f, 2));
	carol.Hear(Received(f, 3));
	CHECK(host.table.Of(SANCTUARY) == 0);
	CHECK(host.copies.empty());
	CHECK(host.forgot.empty() == false);  // (its game looks its own over again there and tells them anew: the server keeps them)
	CHECK((bob.forgot == std::set<std::uint32_t>{ PIECE }));
	CHECK((carol.forgot == std::set<std::uint32_t>{ PIECE }));
	CHECK((bob.copies == Kept{ { host.player, PIECE + 1 } }));
	CHECK(bob.copies == carol.copies);
}

TEST("server runners: a kept session carries on with its runners, and one from before them gets its first anew")
{
	TempSessionFile file;
	auto            options = Hosted();
	options.sessionFile = file.path.string();
	Game host, bob, carol;
	{
		Fixture f{ options };
		f.fake->SetLocal(1);
		host.player = JoinAs(f, 1, "Host", HOST);
		bob.player = JoinAs(f, 2, "Bob", 0x22);
		carol.player = JoinAs(f, 3, "Carol", 0x33);
		for (const PeerId peer : { 1, 2, 3 }) {
			At(f, peer, 500000.0f);
		}
		Owns(f, 1, {});
		Owns(f, 2, { SANCTUARYS });
		Builds(f, 2, PIECE, SANCTUARY);
		Builds(f, 3, PIECE, SANCTUARY);
	}
	auto saved = SessionFile::Load(file.path);
	REQUIRE(saved);
	CHECK((saved->settlementRunners == Runners{ { SANCTUARY, bob.player } }));
	const Kept all{ { bob.player, PIECE }, { carol.player, PIECE } };
	for (const bool before : { false, true }) {
		if (before) {
			saved->settlementRunners.clear();
			CHECK(SessionFile::Encode(*saved)[4] < SessionFile::SETTLEMENT_RUNNERS);
			REQUIRE(SessionFile::Save(file.path, *saved));
		}
		Fixture f{ options };
		f.fake->SetLocal(1);
		Game h;
		h.player = JoinAs(f, 1, "Host", HOST);
		CHECK(h.player == host.player);
		h.Hear(Received(f, 1));
		CHECK(h.table.Of(SANCTUARY) == (before ? 0 : bob.player));
		CHECK(h.copies == all);
		At(f, 1, 500000.0f);
		Owns(f, 1, {});
		CHECK(JoinAs(f, 2, "Bob", 0x22) == bob.player);
		At(f, 2, 500000.0f);
		Owns(f, 2, { SANCTUARYS });
		h.Hear(Received(f, 1));
		CHECK(h.table.Of(SANCTUARY) == bob.player);
		CHECK((h.copies == (before ? Kept{ { bob.player, PIECE } } : all)));
	}
}

TEST("session file: the settlements friends run take layout 64, a session with none is written as before, and a damaged list is refused")
{
	const auto layoutOf = [](const std::vector<std::uint8_t>& a_bytes) {
		std::uint16_t layout = 0;
		std::memcpy(&layout, a_bytes.data() + 4, sizeof(layout));
		return layout;
	};
	SessionFile::Snapshot s;
	s.contentHash = 0x1234;
	s.sessionId = 9;
	s.nextId = 4;
	s.identities = { { HOST, 1 }, { 0x22, 2 } };
	CHECK(s.Empty());
	s.deadActors = { 0x0001'D41F };
	CHECK(layoutOf(SessionFile::Encode(s)) < SessionFile::FRAME_USES);

	auto run = s;
	run.settlementRunners = { { SANCTUARY, 2 }, { RED_ROCKET, 3 } };
	run.access = { { 0x0004'B003, 0x22, SessionFile::AccessMode::kOwner, {} } };  // beside what 62 holds
	const auto bytes = SessionFile::Encode(run);
	CHECK(layoutOf(bytes) == SessionFile::SETTLEMENT_RUNNERS);
	const auto out = SessionFile::Decode(bytes);
	REQUIRE(out);
	CHECK(out->settlementRunners == run.settlementRunners);
	CHECK(out->access == run.access);
	CHECK(out->deadActors == s.deadActors);  // what follows is read as before

	// Beside what 63 holds, which stands ahead of it: one file has both, and each alone is read right too.
	auto both = run;
	both.frameUses = { { 0x0001'A2B3, 0x0004'B001, 0x22, 1'700'000'000 } };
	both.framesLeft = { { 0x0001'A2B5, 0x0004'B001, { 0, WORLD, -55701.0f, 68383.0f, 6828.0f, 1.5f } } };
	const auto together = SessionFile::Encode(both);
	CHECK(layoutOf(together) == SessionFile::SETTLEMENT_RUNNERS);
	const auto again = SessionFile::Decode(together);
	REQUIRE(again);
	CHECK(again->settlementRunners == both.settlementRunners);
	CHECK(again->frameUses == both.frameUses);
	CHECK(again->framesLeft == both.framesLeft);
	CHECK(again->access == both.access);
	CHECK(again->deadActors == both.deadActors);
	CHECK(SessionFile::Encode(*again) == together);
	CHECK(out->frameUses.empty());
	CHECK(out->framesLeft.empty());
	auto suits = both;
	suits.settlementRunners.clear();
	const auto before = SessionFile::Encode(suits);
	CHECK(layoutOf(before) == SessionFile::FRAME_USES);
	const auto older = SessionFile::Decode(before);
	REQUIRE(older);
	CHECK(older->settlementRunners.empty());
	CHECK(older->frameUses == both.frameUses);

	SessionFile::Snapshot alone;
	alone.settlementRunners = run.settlementRunners;
	CHECK(!alone.Empty());

	for (const Runners& bad : { Runners{ { 0, 2 } }, Runners{ { PIECE, 2 } }, Runners{ { SANCTUARY, 0 } }, Runners{ { SANCTUARY, 2 }, { SANCTUARY, 3 } }, Runners{ { RED_ROCKET, 2 }, { SANCTUARY, 2 } } }) {
		auto damaged = s;
		damaged.settlementRunners = bad;
		CHECK(!SessionFile::Decode(SessionFile::Encode(damaged)));
	}
}

TEST("session back: what the host had at a settlement a friend runs since stays out as the session goes back")
{
	const auto built = [](std::uint32_t a_player, std::uint32_t a_ref, std::uint32_t a_bench) {
		return WorkshopItem{ .playerId = a_player, .refId = a_ref, .op = Protocol::WorkshopOp::kPlaced, .base = WALL, .workshop = a_bench };
	};
	SessionFile::Snapshot then;
	then.contentHash = 0x1234;
	then.sessionId = 9;
	then.nextId = 3;
	then.identities = { { HOST, 1 }, { 0x22, 2 } };
	then.plugins = { "Fallout4.esm" };
	then.workshopItems = { built(1, PIECE, SANCTUARY), built(1, PIECE + 1, SANCTUARY), built(1, PIECE + 2, RED_ROCKET) };
	auto now = then;
	now.settlementRunners = { { SANCTUARY, 2 } };
	now.workshopItems = { built(1, PIECE + 1, SANCTUARY), built(2, PIECE, SANCTUARY) };  // the one the host has built there since, say
	std::string why;
	const auto  merged = SessionBack::Merge(then, now, HOST, [] { return std::uint64_t{ 1 }; }, why);
	REQUIRE(merged);
	CHECK(merged->session.settlementRunners == now.settlementRunners);
	Kept kept;
	for (const auto& item : merged->session.workshopItems) {
		kept.emplace(item.playerId, item.refId);
	}
	CHECK((kept == Kept{ { 1, PIECE + 1 }, { 1, PIECE + 2 }, { 2, PIECE } }));
}

// What the game that runs a settlement tells of it: its figures, its settlers and their jobs, which pieces have one.
namespace
{
	using Figures = Protocol::BenchFigures;

	constexpr std::uint32_t CASTLE = 0x00001F02;
	constexpr std::uint32_t RECRUIT = 0xFF001001;

	Figures Fed(std::uint32_t a_bench, std::uint16_t a_food)
	{
		Figures out;
		out.bench = a_bench;
		out.flags = Figures::kHosts;
		out.food = a_food;
		return out;
	}

	void Tells(Fixture& a_f, PeerId a_peer, std::uint32_t a_bench, std::uint16_t a_food)
	{
		a_f.fake->Deliver(a_peer, Protocol::Encode(Protocol::BenchNumbers{ { Fed(a_bench, a_food) } }));
		a_f.fake->Deliver(a_peer, Protocol::Encode(Protocol::SettlerJobs{ a_bench, { { RECRUIT, 1 } } }, MT::kReportSettlerJobs));
		a_f.fake->Deliver(a_peer, Protocol::Encode(Protocol::TakenPieces{ a_bench, { PIECE } }, MT::kReportTakenPieces));
		Sync(a_f, a_peer);
	}

	// What a game holds of the settlements after those messages, as it takes them.
	struct Hears
	{
		BenchNumbersBook::Book numbers;
		SettlerJobs::Book      jobs;
		TakenPieces::Book      taken;

		void Take(const std::vector<std::vector<std::uint8_t>>& a_packets)
		{
			for (const auto& packet : a_packets) {
				const auto type = Protocol::PeekType(packet);
				if (!type) {
					continue;
				}
				switch (*type) {
				case MT::kBenchNumbers:
					numbers.Take(Protocol::DecodeBenchNumbers(packet).value());
					break;
				case MT::kSettlerJobs:
					jobs.Take(Protocol::DecodeSettlerJobs(packet).value());
					break;
				case MT::kTakenPieces:
					taken.Take(Protocol::DecodeTakenPieces(packet).value());
					break;
				default:
					break;
				}
			}
		}

		// The food it was told there, all three told; -1: nothing at all; -2: some of it only.
		int At(std::uint32_t a_bench) const
		{
			const auto        figures = numbers.Of(a_bench);
			const std::size_t held = (figures ? 1 : 0) + (jobs.Of(a_bench).empty() ? 0 : 1) + (taken.Of(a_bench).empty() ? 0 : 1);
			return held == 0 ? -1 : held == 3 ? figures->food : -2;
		}
	};
}

TEST("server runners: what a settlement's figures, settlers and taken pieces are is its runner's word, the host's elsewhere, and nobody else's")
{
	Fixture f{ Hosted() };
	f.fake->SetLocal(1);
	JoinAs(f, 1, "Host", HOST);
	JoinAs(f, 2, "Bob", 0x22);
	JoinAs(f, 3, "Carol", 0x33);
	Owns(f, 1, { RED_ROCKETS });
	Owns(f, 2, { SANCTUARYS });
	Clear(f, { 1, 2, 3 });
	Tells(f, 1, RED_ROCKET, 10);
	Tells(f, 2, SANCTUARY, 20);
	Tells(f, 1, SANCTUARY, 11);   // not the host's
	Tells(f, 2, RED_ROCKET, 21);  // not Bob's
	Tells(f, 3, SANCTUARY, 31);
	Tells(f, 3, CASTLE, 32);
	Tells(f, 2, CASTLE, 22);
	Hears host, bob, carol;
	host.Take(Received(f, 1));
	bob.Take(Received(f, 2));
	carol.Take(Received(f, 3));
	CHECK(host.At(SANCTUARY) == 20);
	CHECK(host.At(RED_ROCKET) == -1);  // its own, never told back
	CHECK(bob.At(RED_ROCKET) == 10);
	CHECK(bob.At(SANCTUARY) == -1);
	CHECK(carol.At(SANCTUARY) == 20);
	CHECK(carol.At(RED_ROCKET) == 10);
	for (const auto* one : { &host, &bob, &carol }) {
		CHECK(one->At(CASTLE) == -1);
	}

	JoinAs(f, 4, "Dave", 0x44);
	Hears      dave;
	const auto joined = Received(f, 4);
	dave.Take(joined);
	CHECK(dave.At(SANCTUARY) == 20);
	CHECK(dave.At(RED_ROCKET) == 10);
	const auto at = [&](MT a_type) { return std::ranges::find_if(joined, [&](const auto& a_packet) { return Protocol::PeekType(a_packet) == a_type; }); };
	CHECK(at(MT::kSettlementRunners) < at(MT::kBenchNumbers));  // whose they are is known first
	CHECK(at(MT::kSettlementRunners) < at(MT::kTakenPieces));
}

TEST("server runners: a game that loads or leaves takes back only what it told of the settlements it runs")
{
	Fixture f{ Hosted() };
	f.fake->SetLocal(1);
	JoinAs(f, 1, "Host", HOST);
	JoinAs(f, 2, "Bob", 0x22);
	JoinAs(f, 3, "Carol", 0x33);
	JoinAs(f, 4, "Dave", 0x44);
	Owns(f, 1, { RED_ROCKETS });
	Owns(f, 2, { SANCTUARYS });
	Owns(f, 3, { { CASTLE, 0, 0x3C, 9000.0f, 9000.0f, 0.0f } });
	Clear(f, { 1, 2, 3, 4 });
	Tells(f, 1, RED_ROCKET, 10);
	Tells(f, 2, SANCTUARY, 20);
	Tells(f, 3, CASTLE, 30);
	Hears dave;
	dave.Take(Received(f, 4));
	CHECK(dave.At(SANCTUARY) == 20);
	CHECK(dave.At(CASTLE) == 30);

	const auto forgets = [&](PeerId a_peer) {
		f.fake->Deliver(a_peer, Protocol::Encode(Protocol::BenchNumbers{}));
		f.fake->Deliver(a_peer, Protocol::Encode(Protocol::SettlerJobs{}, MT::kReportSettlerJobs));
		f.fake->Deliver(a_peer, Protocol::Encode(Protocol::TakenPieces{}, MT::kReportTakenPieces));
		Sync(f, a_peer);
	};
	forgets(2);
	dave.Take(Received(f, 4));
	CHECK(dave.At(SANCTUARY) == -1);
	CHECK(dave.At(RED_ROCKET) == 10);
	CHECK(dave.At(CASTLE) == 30);
	forgets(4);  // who runs none takes nothing back
	Tells(f, 2, SANCTUARY, 23);
	dave.Take(Received(f, 4));
	CHECK(dave.At(SANCTUARY) == 23);
	CHECK(dave.At(RED_ROCKET) == 10);

	std::vector<std::vector<std::uint8_t>> got;
	f.fake->Drop(3);
	REQUIRE(Await(f, 4, MT::kTakenPieces, got));
	dave.Take(got);
	CHECK(dave.At(CASTLE) == -1);
	CHECK(dave.At(SANCTUARY) == 23);
	CHECK(dave.At(RED_ROCKET) == 10);

	got.clear();
	f.fake->Drop(1);
	REQUIRE(Await(f, 4, MT::kTakenPieces, got));
	dave.Take(got);
	CHECK(dave.At(RED_ROCKET) == -1);
	CHECK(dave.At(SANCTUARY) == 23);  // Bob's stands without the host
}

TEST("server runners: as the runner changes, what the former one told goes first, and a report of theirs still on its way is dropped")
{
	Fixture f{ Hosted() };
	f.fake->SetLocal(1);
	JoinAs(f, 1, "Host", HOST);
	JoinAs(f, 2, "Bob", 0x22);
	JoinAs(f, 3, "Carol", 0x33);
	At(f, 1, 500000.0f);
	At(f, 2, 500000.0f);
	At(f, 3, 500000.0f);
	Owns(f, 1, {});
	Owns(f, 2, { SANCTUARYS });
	Clear(f, { 1, 2, 3 });
	Tells(f, 2, SANCTUARY, 20);
	Hears carol;
	Hears host;
	carol.Take(Received(f, 3));
	host.Take(Received(f, 1));
	CHECK(carol.At(SANCTUARY) == 20);
	CHECK(host.At(SANCTUARY) == 20);

	Owns(f, 1, { SANCTUARYS });
	Tells(f, 2, SANCTUARY, 25);  // sent before Bob's game heard of it
	const auto told = Received(f, 3);
	carol.Take(told);
	host.Take(Received(f, 1));
	CHECK(carol.At(SANCTUARY) == -1);
	CHECK(host.At(SANCTUARY) == -1);
	const auto at = [&](MT a_type) { return std::ranges::find_if(told, [&](const auto& a_packet) { return Protocol::PeekType(a_packet) == a_type; }); };
	REQUIRE(at(MT::kSettlementRunners) != told.end());
	CHECK(at(MT::kBenchNumbers) < at(MT::kSettlementRunners));
	CHECK(at(MT::kSettlerJobs) < at(MT::kSettlementRunners));
	CHECK(at(MT::kTakenPieces) < at(MT::kSettlementRunners));

	Tells(f, 1, SANCTUARY, 12);
	carol.Take(Received(f, 3));
	CHECK(carol.At(SANCTUARY) == 12);
	JoinAs(f, 4, "Dave", 0x44);
	Hears dave;
	dave.Take(Received(f, 4));
	CHECK(dave.At(SANCTUARY) == 12);
}

TEST("settlement figures: some settlements dropped are said by workbench, all of them in one word, and none in none")
{
	BenchNumbersBook::Book book;
	Protocol::BenchNumbers many;
	for (std::uint32_t i = 1; i <= Protocol::MAX_BENCH_NUMBERS; ++i) {
		many.benches.push_back(Fed(i, 1));
	}
	book.Take(many);
	for (auto& one : many.benches) {
		one.bench += 0x1000;
	}
	book.Take(many);
	book.Take({ { Fed(0x5000, 1), Fed(0x5001, 1) } });
	const auto some = book.Drop([](std::uint32_t a_bench) { return a_bench != 0x5001; });
	REQUIRE(some.size() == 3);
	CHECK(some[0].benches.size() == Protocol::MAX_BENCH_NUMBERS);
	CHECK((some[2] == Protocol::BenchNumbers{ { Figures{ .bench = 0x5000 } } }));
	CHECK(book.Benches() == 1);
	CHECK(book.Drop([](std::uint32_t a_bench) { return a_bench == 7; }).empty());
	CHECK((book.Drop([](std::uint32_t) { return true; }) == std::vector<Protocol::BenchNumbers>{ {} }));
	CHECK(book.Drop([](std::uint32_t) { return true; }).empty());
}
