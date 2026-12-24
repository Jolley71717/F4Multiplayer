// Who may move a quest on for the session (common/StageAuthority.h, docs/DESIGN.md "Who may move a quest on"), through the
// real server: the host's game and a friend's both move the story on, a joiner is caught up, and what no game in play
// reports, or none but the host's, reaches nobody and isn't kept.

#include "ServerFixture.h"
#include "SessionFile.h"
#include "StageAuthority.h"

#include <numeric>
#include <string>
#include <vector>

using namespace TestServer;
using namespace std::chrono_literals;

namespace
{
	// Every player's load order: the game's own files, then a story mod. In the session's numbering Fallout4.esm is 00,
	// DLCCoast.esm 03, DLCNukaWorld.esm 06 and the mod 07.
	const std::vector<std::string> ORDER{ "Fallout4.esm", "DLCRobot.esm", "DLCworkshop01.esm", "DLCCoast.esm", "DLCworkshop02.esm", "DLCworkshop03.esm",
		"DLCNukaWorld.esm", "SomeStoryMod.esp" };

	constexpr std::uint64_t HOST = 0x4057;
	constexpr PeerId        HOST_PEER = 1;
	constexpr PeerId        BOB_PEER = 2;
	constexpr PeerId        CAROL_PEER = 3;

	constexpr std::uint32_t MQ104 = 0x0001F25E;             // Unlikely Valentine
	constexpr std::uint32_t MQ105 = 0x000229E6;             // Getting a Clue
	constexpr std::uint32_t COAST_STORY = 0x03000802;       // a Far Harbor quest with no row
	constexpr std::uint32_t DN084 = 0x0006D646;             // its 2 is a developer's quickstart (the Brotherhood's kick-out with it)
	constexpr std::uint32_t VAULT111 = 0x0001ED62;          // DialogueVault111, the opening's
	constexpr std::uint32_t RAID = 0x0600DB37;              // DLC04RaidWipeOut, each game's own (QuestFilter::PER_GAME)
	constexpr std::uint32_t MIN_RECRUIT = 0x0011B36E;       // MinRecruit00: a radiant, whose stages go by its run
	constexpr std::uint32_t MOD_QUEST = 0x07000801;         // the story mod's
	constexpr std::uint32_t GOODNEIGHBOR08 = 0x0015DE65;    // its 25, 200, 300 and 1000 run on the host's timer
	constexpr std::uint32_t ATTACK = 0x000A1412;            // MinRadiantOwned01: raiders attack a settlement
	constexpr std::uint32_t CATCH_UP_QUEST = 0x00ABC001;    // a quest of Fallout4.esm with no row: many stages for a catch-up

	Protocol::Hello HelloAs(std::string a_name, std::uint64_t a_identity)
	{
		auto hello = Fixture::MakeHello(std::move(a_name), a_identity);
		hello.plugins = ORDER;
		return hello;
	}

	Server::Options Hosted()
	{
		Server::Options options;
		options.hostIdentity = HOST;
		return options;
	}

	// The host's game first (a hosted server lets nobody in before it), from this machine.
	std::uint32_t JoinHost(Fixture& a_f)
	{
		a_f.fake->SetLocal(HOST_PEER);
		const auto welcome = a_f.Join(HOST_PEER, HelloAs("Host", HOST));
		REQUIRE(welcome);
		return welcome->playerId;
	}

	std::uint32_t JoinFriend(Fixture& a_f, PeerId a_peer, std::string a_name, std::uint64_t a_identity)
	{
		const auto welcome = a_f.Join(a_peer, HelloAs(std::move(a_name), a_identity));
		REQUIRE(welcome);
		return welcome->playerId;
	}

	auto Stage(std::uint32_t a_quest, std::uint16_t a_stage)
	{
		return Protocol::Encode(Protocol::QuestStage{ a_quest, a_stage }, MT::kReportQuestStage);
	}

	std::vector<Protocol::QuestStage> StagesTo(Fixture& a_f, PeerId a_peer)
	{
		return Decoded(Received(a_f, a_peer), MT::kQuestStage, Protocol::DecodeQuestStage);
	}

	// The session's stages a joiner is caught up on, every chunk of its world state together.
	std::vector<Protocol::QuestStage> CaughtUp(Fixture& a_f, PeerId a_peer)
	{
		std::vector<Protocol::QuestStage> out;
		for (const auto& world : WorldStates(Received(a_f, a_peer))) {
			out.insert(out.end(), world.questStages.begin(), world.questStages.end());
		}
		return out;
	}

	bool Has(const std::vector<Protocol::QuestStage>& a_stages, std::uint32_t a_quest, std::uint16_t a_stage)
	{
		return std::ranges::any_of(a_stages, [&](const Protocol::QuestStage& a_kept) { return a_kept.quest == a_quest && a_kept.stage == a_stage; });
	}
}

TEST("server quest authority: the story moves on from either game: the host's stage reaches a friend far away and the friend's reaches the host, each stamped with who did it, and a joiner is caught up on both")
{
	Fixture    f{ Hosted() };
	const auto host = JoinHost(f);
	const auto bob = JoinFriend(f, BOB_PEER, "Bob", 0xB0B);
	StandAt(f, HOST_PEER, 0, 0x3C, 0.0f, 0.0f, 0.0f);
	StandAt(f, BOB_PEER, 0, 0x3C, 60000.0f, 0.0f, 0.0f);  // across the map: his game offers the host's moves or holds them, the server passes them on
	Clear(f, { HOST_PEER, BOB_PEER });

	f.fake->Deliver(HOST_PEER, Stage(MQ104, 200));
	f.fake->Deliver(BOB_PEER, Stage(MQ104, 210));  // Bob chooses for both
	f.fake->Deliver(BOB_PEER, Stage(COAST_STORY, 10));
	f.fake->Deliver(HOST_PEER, Stage(MQ105, 10));
	f.fake->Deliver(HOST_PEER, Stage(MQ104, 210));  // the host's game had it from Bob: nothing new

	CHECK((StagesTo(f, BOB_PEER) == std::vector<Protocol::QuestStage>{ { MQ104, 200, host }, { MQ105, 10, host } }));
	CHECK((StagesTo(f, HOST_PEER) == std::vector<Protocol::QuestStage>{ { MQ104, 210, bob }, { COAST_STORY, 10, bob } }));
	CHECK(!f.Logged("refused player"));

	JoinFriend(f, CAROL_PEER, "Carol", 0xCA201);
	CHECK((CaughtUp(f, CAROL_PEER) == std::vector<Protocol::QuestStage>{ { MQ104, 200 }, { MQ104, 210 }, { COAST_STORY, 10 }, { MQ105, 10 } }));
}

TEST("server quest authority: what no game in play reports reaches nobody and no joiner, from a friend's game or the host's: a developer's quickstart, the opening, a quest each game fills itself, a radiant's stage as its quest's, a mod's quest")
{
	Fixture    f{ Hosted() };
	const auto host = JoinHost(f);
	const auto bob = JoinFriend(f, BOB_PEER, "Bob", 0xB0B);
	Clear(f, { HOST_PEER, BOB_PEER });

	f.fake->Deliver(BOB_PEER, Stage(DN084, 2));  // the quickstart that runs the Brotherhood's kick-out
	f.fake->Deliver(BOB_PEER, Stage(DN084, 2));
	f.fake->Deliver(BOB_PEER, Stage(VAULT111, 40));
	f.fake->Deliver(BOB_PEER, Stage(RAID, 20));
	f.fake->Deliver(BOB_PEER, Stage(MIN_RECRUIT, 400));
	f.fake->Deliver(BOB_PEER, Stage(MOD_QUEST, 10));
	f.fake->Deliver(HOST_PEER, Stage(DN084, 3));
	f.fake->Deliver(BOB_PEER, Stage(MQ104, 210));  // and his real progress still goes

	CHECK((StagesTo(f, HOST_PEER) == std::vector<Protocol::QuestStage>{ { MQ104, 210, bob } }));
	CHECK(StagesTo(f, BOB_PEER).empty());
	CHECK(f.LoggedSoon(std::format("refused player {}'s quest stage (a developer's quickstart, which only a console sets): {:08X} stage 2", bob, DN084)));
	CHECK(f.LoggedCount(std::format("refused player {}'s quest stage (a developer's quickstart", bob)) == 1);  // once a connection
	CHECK(f.Logged(std::format("refused player {}'s quest stage (the opening's", bob)));
	CHECK(f.Logged(std::format("refused player {}'s quest stage (a quest each game fills its own way", bob)));
	CHECK(f.Logged(std::format("refused player {}'s quest stage (a radiant's", bob)));
	CHECK(f.Logged(std::format("refused player {}'s quest stage (a quest of a plugin that isn't one of the game's own", bob)));
	CHECK(f.Logged(std::format("refused player {}'s quest stage (a developer's quickstart", host)));

	JoinFriend(f, CAROL_PEER, "Carol", 0xCA201);
	CHECK((CaughtUp(f, CAROL_PEER) == std::vector<Protocol::QuestStage>{ { MQ104, 210 } }));
}

TEST("server quest authority: a timer's stage from a friend's game reaches nobody; the host's game's, its shutdown stage too, reaches everyone")
{
	Fixture    f{ Hosted() };
	const auto host = JoinHost(f);
	const auto bob = JoinFriend(f, BOB_PEER, "Bob", 0xB0B);
	Clear(f, { HOST_PEER, BOB_PEER });

	f.fake->Deliver(BOB_PEER, Stage(GOODNEIGHBOR08, 10));  // Sammy at the gate: anyone's
	f.fake->Deliver(BOB_PEER, Stage(GOODNEIGHBOR08, 25));  // his own game's timer
	f.fake->Deliver(BOB_PEER, Stage(GOODNEIGHBOR08, 1000));
	CHECK((StagesTo(f, HOST_PEER) == std::vector<Protocol::QuestStage>{ { GOODNEIGHBOR08, 10, bob } }));
	CHECK(f.LoggedSoon(std::format("refused player {}'s quest stage (a timer's stage, which only the host's game reports)", bob)));

	f.fake->Deliver(HOST_PEER, Stage(GOODNEIGHBOR08, 25));
	f.fake->Deliver(HOST_PEER, Stage(GOODNEIGHBOR08, 1000));
	CHECK((StagesTo(f, BOB_PEER) == std::vector<Protocol::QuestStage>{ { GOODNEIGHBOR08, 25, host }, { GOODNEIGHBOR08, 1000, host } }));
}

TEST("server quest authority: the host's game's catch-up of its whole story goes through at once, far past a friend's budget, and a joiner is caught up on all of it")
{
	Fixture f{ Hosted() };
	JoinHost(f);
	JoinFriend(f, BOB_PEER, "Bob", 0xB0B);
	Clear(f, { HOST_PEER, BOB_PEER });
	f.HoldClock();

	// 1500 stages, as the host's game reports its progress once its server welcomes it (in steps under the event budget).
	constexpr std::uint16_t CATCH_UP = 1500;
	for (std::uint16_t stage = 1; stage <= CATCH_UP; ++stage) {
		REQUIRE(StageAuthority::Judge(StageAuthority::QuestOf(FormIds::Table::Of(ORDER), CATCH_UP_QUEST), stage, true) == StageAuthority::Refusal::kNone);
		f.fake->Deliver(HOST_PEER, Stage(CATCH_UP_QUEST, stage));
		if (stage % 400 == 0) {
			Sync(f, HOST_PEER);  // handled before the clock moves on
			f.Advance(1000ms);
		}
	}
	Sync(f, HOST_PEER);
	f.Advance(1000ms);
	CHECK(StagesTo(f, BOB_PEER).size() == CATCH_UP);
	CHECK(!f.Logged("past their budget"));

	f.Advance(1000ms);
	JoinFriend(f, CAROL_PEER, "Carol", 0xCA201);
	CHECK(CaughtUp(f, CAROL_PEER).size() == CATCH_UP);
}

TEST("server quest authority: a friend's game adds new stages up to its budget at once, then two a second; a stage the session has already costs nothing")
{
	Fixture    f{ Hosted() };
	const auto host = JoinHost(f);
	const auto bob = JoinFriend(f, BOB_PEER, "Bob", 0xB0B);
	Clear(f, { HOST_PEER, BOB_PEER });
	f.HoldClock();

	// 1100 new stages in three steps a second apart (under the event budget): 1024 at once and two a second since.
	std::uint16_t stage = 0;
	for (const int step : { 400, 400, 300 }) {
		for (int i = 0; i < step; ++i) {
			f.fake->Deliver(BOB_PEER, Stage(CATCH_UP_QUEST, ++stage));
		}
		if (stage < 1100) {
			Sync(f, BOB_PEER);  // handled before the clock moves on
			f.Advance(1000ms);
		}
	}
	CHECK(StagesTo(f, HOST_PEER).size() == 1024 + 2 * 2);
	CHECK(f.LoggedSoon(std::format("refused player {}'s quest stages past their budget", bob)));

	// A second on: two more. One the session has (his first) is nothing new and costs nothing.
	Sync(f, BOB_PEER);
	f.Advance(1000ms);
	f.fake->Deliver(BOB_PEER, Stage(CATCH_UP_QUEST, 1));
	f.fake->Deliver(BOB_PEER, Stage(MQ104, 200));
	f.fake->Deliver(BOB_PEER, Stage(MQ104, 210));
	f.fake->Deliver(BOB_PEER, Stage(MQ104, 220));
	CHECK((StagesTo(f, HOST_PEER) == std::vector<Protocol::QuestStage>{ { MQ104, 200, bob }, { MQ104, 210, bob } }));

	// The host's game has no budget of its own: its stages go on.
	f.fake->Deliver(HOST_PEER, Stage(MQ104, 220));
	CHECK((StagesTo(f, BOB_PEER) == std::vector<Protocol::QuestStage>{ { MQ104, 220, host } }));
}

TEST("server quest authority: a session file an older server kept a quickstart and the opening in leaves them out on load, a mod's quest waits for a plan; the story's stages, a timer's too, stay")
{
	const TempSessionFile file;
	{
		SessionFile::Snapshot snapshot;
		snapshot.contentHash = 0x1234;  // Fixture::MakeHello's
		snapshot.sessionId = 0x5E55;
		snapshot.plugins = ORDER;
		snapshot.questStages = { { MQ104, 200 }, { DN084, 2 }, { VAULT111, 40 }, { MOD_QUEST, 10 }, { GOODNEIGHBOR08, 1000 }, { MQ104, 210 } };
		REQUIRE(SessionFile::Save(file.path, snapshot));
	}
	Server::Options options;
	options.sessionFile = file.path.string();
	Fixture f{ options };
	CHECK(f.LoggedSoon("the saved session had 2 quest stage(s) no game in play reports"));
	CHECK(f.Logged("the saved session has 1 stage(s) of quest mods' quests; kept aside"));  // nobody gets it without a plan (below)
	JoinFriend(f, BOB_PEER, "Bob", 0xB0B);
	CHECK((CaughtUp(f, BOB_PEER) == std::vector<Protocol::QuestStage>{ { MQ104, 200 }, { GOODNEIGHBOR08, 1000 }, { MQ104, 210 } }));
}

TEST("server quest authority: a settlement attack's run is shared from the host's game alone, a friend following it reports its stages; a friend's own attack run reaches nobody; a Minutemen job is anyone's")
{
	Fixture    f{ Hosted() };
	const auto host = JoinHost(f);
	const auto bob = JoinFriend(f, BOB_PEER, "Bob", 0xB0B);
	Clear(f, { HOST_PEER, BOB_PEER });

	f.fake->Deliver(HOST_PEER, Protocol::Encode(Protocol::RadiantStart{ 0, ATTACK, 7, {}, { 10 } }, MT::kReportRadiantStart));
	const auto toBob = Decoded(Received(f, BOB_PEER), MT::kRadiantStarted, Protocol::DecodeRadiantStart);
	REQUIRE(toBob.size() == 1);
	CHECK(toBob[0].playerId == host);
	// Bob's game follows the host's run and reports its stages as they come there; his own attack run is his alone.
	f.fake->Deliver(BOB_PEER, Protocol::Encode(Protocol::RadiantStage{ 0, ATTACK, host, 7, 20 }, MT::kReportRadiantStage));
	f.fake->Deliver(BOB_PEER, Protocol::Encode(Protocol::RadiantStart{ 0, ATTACK, 3, {}, { 10 } }, MT::kReportRadiantStart));
	f.fake->Deliver(BOB_PEER, Protocol::Encode(Protocol::RadiantStage{ 0, ATTACK, bob, 3, 20 }, MT::kReportRadiantStage));
	f.fake->Deliver(BOB_PEER, Protocol::Encode(Protocol::RadiantStart{ 0, MIN_RECRUIT, 4, {}, { 10 } }, MT::kReportRadiantStart));
	const auto toHost = Received(f, HOST_PEER);
	CHECK((Decoded(toHost, MT::kRadiantStage, Protocol::DecodeRadiantStage) == std::vector<Protocol::RadiantStage>{ { bob, ATTACK, host, 7, 20 } }));
	const auto started = Decoded(toHost, MT::kRadiantStarted, Protocol::DecodeRadiantStart);
	REQUIRE(started.size() == 1);
	CHECK(started[0].quest == MIN_RECRUIT);
	CHECK(started[0].playerId == bob);
	CHECK(f.LoggedSoon(std::format("refused player {}'s settlement attack's run", bob)));
	CHECK(f.Logged(std::format("refused player {}'s stage of a settlement attack's run that isn't the host's game's", bob)));
}

TEST("server quest authority: a dedicated server takes the story from every player, and a timer's stage or a settlement attack's run from none")
{
	Fixture    f;
	const auto alice = JoinFriend(f, 1, "Alice", 0xA11CE);
	const auto bob = JoinFriend(f, 2, "Bob", 0xB0B);
	Clear(f, { 1, 2 });

	f.fake->Deliver(1, Stage(MQ104, 210));
	f.fake->Deliver(2, Stage(MQ105, 10));
	f.fake->Deliver(1, Stage(GOODNEIGHBOR08, 25));
	f.fake->Deliver(1, Protocol::Encode(Protocol::RadiantStart{ 0, ATTACK, 7, {}, { 10 } }, MT::kReportRadiantStart));
	const auto toBob = Received(f, 2);
	CHECK((Decoded(toBob, MT::kQuestStage, Protocol::DecodeQuestStage) == std::vector<Protocol::QuestStage>{ { MQ104, 210, alice } }));
	CHECK(Count(toBob, MT::kRadiantStarted) == 0);
	CHECK((StagesTo(f, 1) == std::vector<Protocol::QuestStage>{ { MQ105, 10, bob } }));
}
