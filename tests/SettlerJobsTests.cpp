// The host's settlers and the job each does (common/SettlerJobs.h): the wire, the host's rounds, the lists kept, and a real server.

#include "ServerFixture.h"

#include "SettlerJobs.h"

#include <unordered_map>

using namespace TestServer;

namespace
{
	using List = Protocol::SettlerJobs;
	using Protocol::SettlerJob;
	using Now = std::unordered_map<std::uint32_t, SettlerJobs::List>;

	constexpr std::uint64_t HOST = 0x11;
	constexpr std::uint32_t SANCTUARY = 0x000250FE;  // its workbench
	constexpr std::uint32_t RED_ROCKET = 0x000250FF;
	constexpr std::uint32_t SHEFFIELD = 0x00002F07;  // an NPC of the plugins'
	constexpr std::uint32_t STURGES = 0x00019FDA;
	constexpr std::uint32_t RECRUIT = 0xFF000812;  // a beacon's
	constexpr std::uint8_t  NONE = 0;
	constexpr std::uint8_t  FOOD = 1;
	constexpr std::uint8_t  ARMOR = 8;
	constexpr std::uint8_t  UNKNOWN = SettlerJob::JOB_UNKNOWN;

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
		return Decoded(Received(a_f, a_peer), MT::kSettlerJobs, [](auto a_data) { return Protocol::DecodeSettlerJobs(a_data); });
	}

	void Tell(Fixture& a_f, PeerId a_peer, const List& a_list)
	{
		a_f.fake->Deliver(a_peer, Protocol::Encode(a_list, MT::kReportSettlerJobs));
		Sync(a_f, a_peer);
	}
}

TEST("settler jobs: a settlement's list goes on the wire and back, and nothing else decodes")
{
	const auto back = [](const List& a_list) { return Protocol::DecodeSettlerJobs(Protocol::Encode(a_list, MT::kSettlerJobs)); };
	const List list{ SANCTUARY, { { SHEFFIELD, UNKNOWN }, { STURGES, NONE }, { RECRUIT, 11 } } };
	CHECK(back(list) == list);
	CHECK((back(List{}) == List{}));
	CHECK((back(List{ SANCTUARY, {} }) == List{ SANCTUARY, {} }));
	CHECK((!back(List{ 0, { { STURGES, FOOD } } })));
	CHECK((!back(List{ RECRUIT, { { STURGES, FOOD } } })));                        // no workbench of a plugin
	CHECK((!back(List{ SANCTUARY, { { STURGES, FOOD }, { STURGES, FOOD } } })));   // twice
	CHECK((!back(List{ SANCTUARY, { { STURGES, FOOD }, { SHEFFIELD, FOOD } } })));  // not ascending
	CHECK((!back(List{ SANCTUARY, { { SANCTUARY, FOOD } } })));
	CHECK((!back(List{ SANCTUARY, { { 0, FOOD } } })));
	CHECK((!back(List{ SANCTUARY, { { STURGES, SettlerJob::JOBS } } })));  // the card has no name for it
	CHECK((!back(List{ SANCTUARY, { { STURGES, 0xFE } } })));
	auto packet = Protocol::Encode(list, MT::kSettlerJobs);
	packet.pop_back();
	CHECK(!Protocol::DecodeSettlerJobs(packet));
	packet = Protocol::Encode(list, MT::kSettlerJobs);
	packet.push_back(0);
	CHECK(!Protocol::DecodeSettlerJobs(packet));
}

TEST("settler jobs: the host's game tells a list when it changes, and keeps a job it can't read now")
{
	SettlerJobs::Reporter host;
	CHECK((host.Round(Now{ { SANCTUARY, {} } }).empty()));  // none, and none told
	// Recruited, and the settlement not loaded yet.
	CHECK((host.Round(Now{ { SANCTUARY, { { STURGES, UNKNOWN }, { SHEFFIELD, UNKNOWN } } } }) == std::vector<List>{ { SANCTUARY, { { SHEFFIELD, UNKNOWN }, { STURGES, UNKNOWN } } } }));
	CHECK((host.Round(Now{ { SANCTUARY, { { SHEFFIELD, ARMOR }, { STURGES, FOOD } } } }) == std::vector<List>{ { SANCTUARY, { { SHEFFIELD, ARMOR }, { STURGES, FOOD } } } }));
	CHECK((host.Round(Now{ { SANCTUARY, { { SHEFFIELD, UNKNOWN }, { STURGES, UNKNOWN } } } }).empty()));  // left: as told
	CHECK((host.Round(Now{ { SANCTUARY, { { SHEFFIELD, UNKNOWN } } } }) == std::vector<List>{ { SANCTUARY, { { SHEFFIELD, ARMOR } } } }));  // one moved out meanwhile
	CHECK((host.Round(Now{ { SANCTUARY, { { SHEFFIELD, NONE } } } }) == std::vector<List>{ { SANCTUARY, { { SHEFFIELD, NONE } } } }));
	CHECK(host.Round(Now{}).empty());
	CHECK((host.Round(Now{ { RECRUIT, { { STURGES, FOOD } } } }).empty()));  // no workbench the others could name
	CHECK((host.Round(Now{ { SANCTUARY, {} } }) == std::vector<List>{ { SANCTUARY, {} } }));

	CHECK((host.Round(Now{ { SANCTUARY, {} } }).empty()));  // told once

	// All again after a welcome or a load.
	CHECK(!host.Forget());
	CHECK((host.Round(Now{ { RED_ROCKET, { { STURGES, FOOD } } } }).size() == 1));
	CHECK(host.Forget());
	CHECK((host.Round(Now{ { RED_ROCKET, { { STURGES, FOOD } } } }).size() == 1));
}

TEST("settler jobs: a book keeps the latest list per workbench, and names the recruits that are the plugins' own")
{
	SettlerJobs::Book book;
	CHECK((book.Take({ SANCTUARY, { { STURGES, FOOD }, { RECRUIT, FOOD } } })));
	CHECK((!book.Take({ SANCTUARY, { { STURGES, FOOD }, { RECRUIT, FOOD } } })));
	CHECK((book.Take({ RED_ROCKET, { { SHEFFIELD, UNKNOWN }, { STURGES, NONE } } })));  // on the move: at both for a round
	CHECK((book.Recruited() == std::vector<std::uint32_t>{ SHEFFIELD, STURGES }));
	CHECK(book.Of(SANCTUARY).size() == 2);
	CHECK((book.Take({ SANCTUARY, {} })));
	CHECK(book.Of(SANCTUARY).empty());
	for (std::uint32_t i = 1; i < SettlerJobs::MAX_BENCHES; ++i) {
		CHECK((book.Take({ 0x00100000 + i, { { STURGES, FOOD } } })));
	}
	CHECK((!book.Take({ SANCTUARY, { { STURGES, FOOD } } })));
	CHECK((book.Take({ RED_ROCKET, { { STURGES, FOOD } } })));  // one it has still changes
	CHECK(book.Take({}));
	CHECK(book.Benches() == 0);
	CHECK(book.Recruited().empty());
	CHECK(!book.Take({}));
}

TEST("settler jobs: the card shows the host's word where it has one, and the game's own elsewhere")
{
	CHECK(SettlerJobs::CardJob(NONE, ARMOR) == ARMOR);
	CHECK(SettlerJobs::CardJob(FOOD, NONE) == NONE);  // the friend's own save says otherwise: the settlement is the host's
	CHECK(SettlerJobs::CardJob(FOOD, UNKNOWN) == FOOD);
	CHECK(SettlerJobs::CardJob(FOOD, std::nullopt) == FOOD);
}

TEST("settler jobs: the host's list reaches the others and a joiner once, and goes as the host's game loads or leaves")
{
	Fixture f{ Hosted() };
	JoinHost(f, 1);
	JoinAs(f, 2, "Bob", 0x22);
	Clear(f, { 1, 2 });

	const List list{ SANCTUARY, { { SHEFFIELD, ARMOR }, { RECRUIT, FOOD } } };
	Tell(f, 1, list);
	CHECK((Lists(f, 2) == std::vector<List>{ list }));
	CHECK(Count(Received(f, 1), MT::kSettlerJobs) == 0);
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
	REQUIRE(Await(f, 2, MT::kSettlerJobs, got));
	CHECK((Decoded(got, MT::kSettlerJobs, [](auto a_data) { return Protocol::DecodeSettlerJobs(a_data); }) == std::vector<List>{ List{} }));
	JoinAs(f, 4, "Dave", 0x44);
	CHECK(Count(Received(f, 4), MT::kSettlerJobs) == 0);
}

TEST("settler jobs: a friend's game says nothing of the host's settlers, and with the rule off nobody does")
{
	{
		Fixture f{ Hosted() };
		JoinHost(f, 1);
		JoinAs(f, 2, "Bob", 0x22);
		JoinAs(f, 3, "Carol", 0x33);
		Clear(f, { 1, 2, 3 });
		Tell(f, 2, List{ SANCTUARY, { { STURGES, FOOD } } });
		CHECK(Lists(f, 3).empty());
		CHECK(Lists(f, 1).empty());
	}
	{
		Fixture f{ Hosted(false) };
		JoinHost(f, 1);
		JoinAs(f, 2, "Bob", 0x22);
		Clear(f, { 1, 2 });
		Tell(f, 1, List{ SANCTUARY, { { STURGES, FOOD } } });
		CHECK(Lists(f, 2).empty());
	}
}
