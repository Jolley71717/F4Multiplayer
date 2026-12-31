// Which of the host's pieces have a settler (common/TakenPieces.h): the wire, the host's rounds, the lists kept, and a real server.

#include "ServerFixture.h"

#include "TakenPieces.h"

#include <unordered_map>

using namespace TestServer;

namespace
{
	using List = Protocol::TakenPieces;
	using Now = std::unordered_map<std::uint32_t, std::vector<std::uint32_t>>;

	constexpr std::uint64_t HOST = 0x11;
	constexpr std::uint32_t SANCTUARY = 0x000250FE;  // its workbench
	constexpr std::uint32_t RED_ROCKET = 0x000250FF;
	constexpr std::uint32_t OWN_BED = 0x0001CA7D;  // one of the settlement's own
	constexpr std::uint32_t STORE = 0xFF000812;    // two the host built
	constexpr std::uint32_t CROP = 0xFF000900;

	Server::Options Hosted(bool a_shared = true)
	{
		Server::Options options;
		options.hostIdentity = HOST;
		options.rules.sharedWorkshop = a_shared;
		return options;
	}

	void JoinHost(Fixture& a_f, PeerId a_peer)
	{
		a_f.fake->SetLocal(a_peer);
		JoinAs(a_f, a_peer, "Host", HOST);
	}

	std::vector<List> Lists(Fixture& a_f, PeerId a_peer)
	{
		return Decoded(Received(a_f, a_peer), MT::kTakenPieces, [](auto a_data) { return Protocol::DecodeTakenPieces(a_data); });
	}

	void Tell(Fixture& a_f, PeerId a_peer, const List& a_list)
	{
		a_f.fake->Deliver(a_peer, Protocol::Encode(a_list, MT::kReportTakenPieces));
		Sync(a_f, a_peer);
	}
}

TEST("taken pieces: a settlement's list goes on the wire and back, and nothing else decodes")
{
	const auto back = [](const List& a_list) { return Protocol::DecodeTakenPieces(Protocol::Encode(a_list, MT::kTakenPieces)); };
	const List list{ SANCTUARY, { OWN_BED, STORE, CROP } };
	CHECK(back(list) == list);
	CHECK((back(List{}) == List{}));
	CHECK((back(List{ SANCTUARY, {} }) == List{ SANCTUARY, {} }));
	CHECK((!back(List{ 0, { STORE } })));
	CHECK((!back(List{ STORE, { CROP } })));                // no workbench of a plugin
	CHECK((!back(List{ SANCTUARY, { STORE, STORE } })));    // twice
	CHECK((!back(List{ SANCTUARY, { CROP, STORE } })));     // not ascending
	CHECK((!back(List{ SANCTUARY, { SANCTUARY } })));
	CHECK((!back(List{ SANCTUARY, { 0 } })));
	CHECK((!back(List{ SANCTUARY, { Protocol::PLAYER_REF_ID } })));
	CHECK((!back(List{ SANCTUARY, { 0xFF000000 } })));
	auto packet = Protocol::Encode(list, MT::kTakenPieces);
	packet.pop_back();
	CHECK(!Protocol::DecodeTakenPieces(packet));
	packet = Protocol::Encode(list, MT::kTakenPieces);
	packet.push_back(0);
	CHECK(!Protocol::DecodeTakenPieces(packet));

	// More than a message holds is cut.
	std::vector<std::uint32_t> many;
	for (std::uint32_t i = 0; i < Protocol::MAX_TAKEN_PIECES + 5; ++i) {
		many.push_back(0xFF001000 + i);
	}
	CHECK(TakenPieces::Normal(many).size() == Protocol::MAX_TAKEN_PIECES);
	const auto cut = back(List{ SANCTUARY, TakenPieces::Normal(many) });
	REQUIRE(cut);
	CHECK(cut->pieces.size() == Protocol::MAX_TAKEN_PIECES);
}

TEST("taken pieces: the host's game tells a settlement's list when it changes, and leaves one that isn't loaded as told")
{
	TakenPieces::Reporter host;
	CHECK((host.Round(Now{ { SANCTUARY, {} } }).empty()));  // none, and none told
	CHECK((host.Round(Now{ { SANCTUARY, { CROP, STORE, CROP } } }) == std::vector<List>{ { SANCTUARY, { STORE, CROP } } }));
	CHECK((host.Round(Now{ { SANCTUARY, { STORE, CROP } } }).empty()));
	CHECK(host.Round(Now{}).empty());  // away: nothing new
	CHECK((host.Round(Now{ { SANCTUARY, { STORE, CROP } } }).empty()));
	CHECK((host.Round(Now{ { SANCTUARY, { STORE } } }) == std::vector<List>{ { SANCTUARY, { STORE } } }));  // the crop's settler died
	CHECK((host.Round(Now{ { SANCTUARY, {} } }) == std::vector<List>{ { SANCTUARY, {} } }));
	CHECK((host.Round(Now{ { 0xFF000801, { STORE } } }).empty()));  // no workbench the others could name

	// All again after a welcome or a load.
	CHECK(!host.Forget());
	CHECK((host.Round(Now{ { RED_ROCKET, { STORE } } }).size() == 1));
	CHECK(host.Forget());
	CHECK((host.Round(Now{ { RED_ROCKET, { STORE } } }).size() == 1));
}

TEST("taken pieces: a book keeps the latest list per workbench, and no more workbenches than its limit")
{
	TakenPieces::Book book;
	CHECK((book.Take({ SANCTUARY, { STORE } })));
	CHECK((!book.Take({ SANCTUARY, { STORE } })));
	CHECK((book.Take({ SANCTUARY, { STORE, CROP } })));
	CHECK(book.Of(SANCTUARY).size() == 2);
	CHECK(book.Of(RED_ROCKET).empty());
	CHECK((!book.Take({ RED_ROCKET, {} })));
	for (std::uint32_t i = 1; i < TakenPieces::MAX_BENCHES; ++i) {
		CHECK((book.Take({ 0x00100000 + i, { STORE } })));
	}
	CHECK((!book.Take({ RED_ROCKET, { STORE } })));
	CHECK((book.Take({ SANCTUARY, { CROP } })));  // one it has still changes
	CHECK((book.Take({ SANCTUARY, {} })));
	CHECK((book.Take({ RED_ROCKET, { STORE } })));
	CHECK(book.Take({}));
	CHECK(book.Benches() == 0);
	CHECK(!book.Take({}));
}

TEST("taken pieces: the host's list reaches the others and a joiner once, and goes as the host's game loads or leaves")
{
	Fixture f{ Hosted() };
	JoinHost(f, 1);
	JoinAs(f, 2, "Bob", 0x22);
	Clear(f, { 1, 2 });

	const List list{ SANCTUARY, { OWN_BED, STORE } };
	Tell(f, 1, list);
	CHECK((Lists(f, 2) == std::vector<List>{ list }));
	CHECK(Count(Received(f, 1), MT::kTakenPieces) == 0);
	Tell(f, 1, list);
	CHECK(Lists(f, 2).empty());
	JoinAs(f, 3, "Carol", 0x33);
	CHECK((Lists(f, 3) == std::vector<List>{ list }));

	Tell(f, 1, List{});  // its world was loaded
	CHECK((Lists(f, 2) == std::vector<List>{ List{} }));
	Tell(f, 1, list);
	Clear(f, { 2, 3 });
	f.fake->Drop(1);
	std::vector<std::vector<std::uint8_t>> got;
	REQUIRE(Await(f, 2, MT::kTakenPieces, got));
	CHECK((Decoded(got, MT::kTakenPieces, [](auto a_data) { return Protocol::DecodeTakenPieces(a_data); }) == std::vector<List>{ List{} }));
	JoinAs(f, 4, "Dave", 0x44);
	CHECK(Count(Received(f, 4), MT::kTakenPieces) == 0);
}

TEST("taken pieces: a friend's game says nothing of the host's pieces, and with the rule off nobody does")
{
	{
		Fixture f{ Hosted() };
		JoinHost(f, 1);
		JoinAs(f, 2, "Bob", 0x22);
		JoinAs(f, 3, "Carol", 0x33);
		Clear(f, { 1, 2, 3 });
		Tell(f, 2, List{ SANCTUARY, { STORE } });
		CHECK(Lists(f, 3).empty());
		CHECK(Lists(f, 1).empty());
	}
	{
		Fixture f{ Hosted(false) };
		JoinHost(f, 1);
		JoinAs(f, 2, "Bob", 0x22);
		Clear(f, { 1, 2 });
		Tell(f, 1, List{ SANCTUARY, { STORE } });
		CHECK(Lists(f, 2).empty());
	}
}

TEST("taken pieces: a settlement whose runner changed is told anew, the others not")
{
	constexpr std::uint32_t OTHER = SANCTUARY + 1;
	TakenPieces::Reporter   ours;
	CHECK(ours.Round({ { SANCTUARY, { 0x800 } }, { OTHER, { 0x801 } } }).size() == 2);
	CHECK(ours.Round({ { SANCTUARY, { 0x800 } }, { OTHER, { 0x801 } } }).empty());
	ours.ForgetAt(SANCTUARY);
	CHECK((ours.Round({ { SANCTUARY, { 0x800 } }, { OTHER, { 0x801 } } }) == std::vector<List>{ { SANCTUARY, { 0x800 } } }));
}
