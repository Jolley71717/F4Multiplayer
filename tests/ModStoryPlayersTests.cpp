// A quest mod's shared story with more than one friend: the server's part with three players, the third joining after the
// story has begun. Nothing in it may count on there being one friend.

#include "ServerFixture.h"
#include "SessionFile.h"
#include "StoryWire.h"

#include <optional>
#include <set>

using namespace TestServer;

namespace
{
	using Protocol::QuestStage;
	using Protocol::StoryMove;
	using Protocol::StoryQuest;
	using Protocol::StoryStep;

	constexpr PeerId        HOST = 1, BOB = 2, CAROL = 3;
	constexpr std::uint32_t WORLD = 0x0000003C;
	constexpr std::uint32_t MAIN = 0x01000800;    // Big.esm's, in the plan
	constexpr std::uint32_t SIDE = 0x01000801;    // ... and one that isn't
	constexpr std::uint32_t SCENE = 0x01000B00;
	constexpr std::uint32_t RAIDER = 0x01000C00;  // an NPC the story's quest makes
	constexpr std::uint32_t LINE = 0x01000D00;
	constexpr std::uint32_t VOICE = 0x01000E00;
	constexpr std::uint32_t HOSTS = 0xFF001111, BOBS = 0xFF002222, CAROLS = 0xFF003333;

	constexpr std::uint64_t HOST_IDENTITY = 0x1234;

	Server::Options WithHost()
	{
		Server::Options options;
		options.hostIdentity = HOST_IDENTITY;
		return options;
	}

	std::uint32_t JoinWithMod(Fixture& a_f, PeerId a_peer, std::string a_name, std::string a_mod = "Big.esm")
	{
		auto hello = Fixture::MakeHello(std::move(a_name));
		hello.plugins = { "Fallout4.esm", std::move(a_mod) };
		if (a_peer == HOST) {
			hello.identity = HOST_IDENTITY;
		}
		const auto welcome = a_f.Join(a_peer, hello);
		REQUIRE(welcome);
		return welcome->playerId;
	}

	void Plan(Fixture& a_f, PeerId a_from, std::uint32_t a_plan = 1)
	{
		StoryQuest quest{ a_plan, 0, 1, MAIN, 7 };
		quest.stages = { { 30, Protocol::StoryStage::kMoves, 10 } };
		quest.talks = { { SCENE, false, 10, false } };
		a_f.fake->Deliver(a_from, Protocol::Encode(quest, MT::kReportStoryPlan));
		a_f.fake->Deliver(a_from, Protocol::Encode(StoryQuest{ a_plan, 1, 1 }, MT::kReportStoryPlan));
	}

	using Packets = std::vector<std::vector<std::uint8_t>>;

	// The quests of the plan a player was sent, with the end last.
	std::vector<StoryQuest> Plans(const Packets& a_packets)
	{
		return Decoded(a_packets, MT::kStoryPlan, [](auto d) { return Protocol::DecodeStoryQuest(d); });
	}

	bool WholePlan(const std::vector<StoryQuest>& a_plan)
	{
		return a_plan.size() == 2 && a_plan[0].quest == MAIN && a_plan[0].fingerprint == 7 && a_plan[0].stages.size() == 1 && a_plan[0].talks.size() == 1 && a_plan[1].IsEnd() && a_plan[1].count == 1;
	}

	std::vector<QuestStage> Stages(const Packets& a_packets)
	{
		return Decoded(a_packets, MT::kQuestStage, [](auto d) { return Protocol::DecodeQuestStage(d); });
	}

	std::vector<StoryMove> Moves(const Packets& a_packets)
	{
		return Decoded(a_packets, MT::kStoryMove, [](auto d) { return Protocol::DecodeStoryMove(d); });
	}

	std::vector<Protocol::Spawn> Spawns(const Packets& a_packets)
	{
		return Decoded(a_packets, MT::kSpawned, [](auto d) { return Protocol::DecodeSpawn(d); });
	}

	bool Owns(const Packets& a_packets, std::uint32_t a_ref, std::uint32_t a_player)
	{
		for (const auto& batch : Decoded(a_packets, MT::kActorOwners, [](auto d) { return Protocol::DecodeOwners(d); })) {
			for (const auto& owner : batch) {
				if (owner.refId == a_ref && owner.playerId == a_player) {
					return true;
				}
			}
		}
		return false;
	}

	std::vector<std::uint8_t> Raider(std::uint32_t a_id)
	{
		return Protocol::Encode(Protocol::Spawn{ 0, a_id, RAIDER, 0, WORLD, 1000.0f, 2000.0f, 100.0f, 0.5f, MAIN, 12, Protocol::SpawnKind::kQuestActor }, MT::kReportSpawn);
	}

	void Stand(Fixture& f, std::uint32_t a_peer, std::uint32_t a_sequence, std::uint32_t a_cell, std::uint32_t a_world, float a_x, float a_y, float a_z)
	{
		Protocol::PlayerState state;
		state.sequence = a_sequence;
		state.cell = a_cell;
		state.worldspace = a_world;
		state.x = a_x;
		state.y = a_y;
		state.z = a_z;
		f.fake->Deliver(a_peer, Protocol::Encode(state));
	}

	struct Three
	{
		Fixture       f{ WithHost() };
		std::uint32_t host = 0, bob = 0;

		Three()
		{
			f.fake->SetLocal(HOST);
			host = JoinWithMod(f, HOST, "Host");
			bob = JoinWithMod(f, BOB, "Bob");
			Clear(f, { HOST, BOB });
		}
	};
}

TEST("mod stories, three players: the one who joins late is told the whole plan and the stages done, and all three go on alike")
{
	Three t;
	auto& f = t.f;
	Plan(f, HOST);
	CHECK(WholePlan(Plans(Received(f, BOB))));
	CHECK(Plans(Received(f, HOST)).empty());

	f.fake->Deliver(HOST, Protocol::Encode(QuestStage{ MAIN, 10 }, MT::kReportQuestStage));
	f.fake->Deliver(HOST, Protocol::Encode(QuestStage{ SIDE, 10 }, MT::kReportQuestStage));  // not in the plan: nobody's but the host's
	Sync(f, HOST);
	auto toBob = Stages(Received(f, BOB));
	REQUIRE(toBob.size() == 1);
	CHECK(toBob[0].quest == MAIN && toBob[0].stage == 10 && toBob[0].playerId == t.host);

	const auto carol = JoinWithMod(f, CAROL, "Carol");
	const auto told = Received(f, CAROL);
	CHECK(WholePlan(Plans(told)));
	bool caughtUp = false;
	std::size_t planAt = told.size(), worldAt = told.size();
	for (std::size_t i = told.size(); i-- > 0;) {
		if (!told[i].empty() && told[i][0] == Type(MT::kStoryPlan)) {
			planAt = i;
		} else if (!told[i].empty() && told[i][0] == Type(MT::kWorldState)) {
			worldAt = i;
		}
	}
	for (const auto& world : WorldStates(told)) {
		for (const auto& stage : world.questStages) {
			caughtUp = caughtUp || (stage.quest == MAIN && stage.stage == 10);
			CHECK(stage.quest != SIDE);
		}
	}
	CHECK(caughtUp);
	CHECK(planAt < worldAt);  // how to set a stage, before the stages
	Clear(f, { HOST, BOB });

	// The late one's own stage reaches both others.
	f.fake->Deliver(CAROL, Protocol::Encode(QuestStage{ MAIN, 20 }, MT::kReportQuestStage));
	Sync(f, CAROL);
	for (const auto peer : { HOST, BOB }) {
		const auto got = Stages(Received(f, peer));
		REQUIRE(got.size() == 1);
		CHECK(got[0].stage == 20 && got[0].playerId == carol);
	}
}

TEST("mod stories, three players: a scene that moves one of them is told to both others, and a line of it too")
{
	Three t;
	auto& f = t.f;
	Plan(f, HOST);
	const auto carol = JoinWithMod(f, CAROL, "Carol");
	Clear(f, { HOST, BOB, CAROL });

	Stand(f, CAROL, 1, 0, WORLD, 1.0f, 2.0f, 3.0f);
	f.fake->Deliver(CAROL, Protocol::Encode(StoryMove{ 0, 1, StoryStep::kBegun, MAIN, SCENE }, MT::kReportStoryMove));
	f.fake->Deliver(CAROL, Protocol::Encode(StoryMove{ 0, 1, StoryStep::kLanded, MAIN, SCENE, 0, WORLD, 1.0f, 2.0f, 3.0f }, MT::kReportStoryMove));
	f.fake->Deliver(CAROL, Protocol::Encode(Protocol::Line{ 0, 0x01000F00, "Hello there", LINE, 1, VOICE }, MT::kReportLine));
	Sync(f, CAROL);
	for (const auto peer : { HOST, BOB }) {
		const auto got = Received(f, peer);
		const auto moves = Moves(got);
		REQUIRE(moves.size() == 2);
		CHECK(moves[0].step == StoryStep::kBegun && moves[1].step == StoryStep::kLanded);
		CHECK(moves[0].playerId == carol && moves[1].playerId == carol);
		const auto lines = Decoded(got, MT::kLineSpoken, [](auto d) { return Protocol::DecodeLine(d); });
		REQUIRE(lines.size() == 1);
		CHECK(lines[0].info == LINE && lines[0].voiceType == VOICE && lines[0].playerId == carol);
	}
	CHECK(Moves(Received(f, CAROL)).empty());
}

TEST("mod stories, three players: a move lands where the one who sends it stands, or takes nobody anywhere, and there are only so many of them")
{
	Three t;
	auto& f = t.f;
	Plan(f, HOST);
	JoinWithMod(f, CAROL, "Carol");
	Clear(f, { HOST, BOB, CAROL });
	const auto land = [&](std::uint32_t a_serial, std::uint32_t a_cell, float a_x) {
		f.fake->Deliver(CAROL, Protocol::Encode(StoryMove{ 0, a_serial, StoryStep::kLanded, MAIN, SCENE, a_cell, a_cell ? 0 : WORLD, a_x, 2.0f, 3.0f }, MT::kReportStoryMove));
		Sync(f, CAROL);
		return Moves(Received(f, BOB)).size();
	};
	CHECK(land(1, 0, 1.0f) == 0);  // nowhere yet
	Stand(f, CAROL, 1, 0, WORLD, 1.0f, 2.0f, 3.0f);
	CHECK(land(2, 0x0002A728, 1.0f) == 0);
	CHECK(land(3, 0, 90000.0f) == 0);
	CHECK(land(4, 0, 500.0f) == 1);  // they walked on a little
	for (std::uint32_t k = 5; k < 105; ++k) {
		f.fake->Deliver(CAROL, Protocol::Encode(StoryMove{ 0, k, StoryStep::kLanded, MAIN, SCENE, 0, WORLD, 1.0f, 2.0f, 3.0f }, MT::kReportStoryMove));
	}
	Sync(f, CAROL);
	const auto passed = Moves(Received(f, BOB)).size();
	CHECK(passed > 0);
	CHECK(passed < 20);
}

TEST("mod stories, three players: a stage whose doer hasn't been moved yet is waited with by both others and by one who joins meanwhile, until its doer moves, stays or leaves")
{
	Three t;
	auto& f = t.f;
	Plan(f, HOST);
	Clear(f, { HOST, BOB });
	std::uint32_t serial = 0;
	const auto    say = [&](std::uint32_t a_from, StoryStep a_step, std::uint16_t a_stage = 30) {
		f.fake->Deliver(a_from, Protocol::Encode(StoryMove{ 0, ++serial, a_step, MAIN, MAIN, 0, 0, 0.0f, 0.0f, 0.0f, a_stage }, MT::kReportStoryMove));
		Sync(f, a_from);
	};
	say(BOB, StoryStep::kRuns, 10);  // no stage that moves, by the plan
	say(BOB, StoryStep::kBegun);     // nobody waits for it
	CHECK(Moves(Received(f, HOST)).empty());

	say(BOB, StoryStep::kRuns);
	say(BOB, StoryStep::kRuns);  // once
	auto toHost = Moves(Received(f, HOST));
	REQUIRE(toHost.size() == 1);
	CHECK(toHost[0].step == StoryStep::kRuns && toHost[0].playerId == t.bob && toHost[0].IsStage() && toHost[0].stage == 30);
	f.fake->Deliver(BOB, Protocol::Encode(QuestStage{ MAIN, 30 }, MT::kReportQuestStage));
	Sync(f, BOB);
	Clear(f, { HOST, BOB });

	// Carol joins during the wait: they hear of it ahead of the stages done, among which it is.
	JoinWithMod(f, CAROL, "Carol");
	const auto  told = Received(f, CAROL);
	std::size_t runsAt = told.size(), worldAt = told.size(), planAt = told.size();
	for (std::size_t i = told.size(); i-- > 0;) {
		const auto type = Protocol::PeekType(told[i]);
		if (type == MT::kStoryMove) {
			runsAt = i;
		} else if (type == MT::kWorldState) {
			worldAt = i;
		} else if (type == MT::kStoryPlan) {
			planAt = i;
		}
	}
	CHECK(planAt < runsAt);
	CHECK(runsAt < worldAt);
	const auto toCarol = Moves(told);
	REQUIRE(toCarol.size() == 1);
	CHECK(toCarol[0].playerId == t.bob && toCarol[0].step == StoryStep::kRuns && toCarol[0].stage == 30);
	Clear(f, { HOST, BOB, CAROL });

	// Carol loses the link while they wait, and what ends the wait comes meanwhile: back again they hear of no wait.
	f.fake->Drop(CAROL);
	Sync(f, BOB);
	say(BOB, StoryStep::kEnded);
	const auto ended = Moves(Received(f, HOST));
	REQUIRE(ended.size() == 1);
	CHECK(ended[0].step == StoryStep::kEnded && ended[0].playerId == t.bob);
	JoinWithMod(f, CAROL, "Carol");
	CHECK(Moves(Received(f, CAROL)).empty());
	Clear(f, { HOST, BOB, CAROL });

	// Carol does one and leaves before it moves them: the leave says it, and nobody who joins later waits for them.
	say(CAROL, StoryStep::kRuns);
	CHECK(Moves(Received(f, HOST)).size() == 1);
	f.fake->Drop(CAROL);
	Sync(f, BOB);
	CHECK(!Decoded(Received(f, HOST), MT::kPlayerLeft, [](auto d) { return Protocol::DecodePlayerLeft(d); }).empty());
	constexpr PeerId DAVE = 4;
	JoinWithMod(f, DAVE, "Dave");
	CHECK(Moves(Received(f, DAVE)).empty());
	Clear(f, { HOST, BOB, DAVE });

	// It moves Bob: both who wait are told, whatever Bob's budget for moves says by then.
	say(BOB, StoryStep::kRuns);
	CHECK(Moves(Received(f, HOST)).size() == 1);
	for (std::uint32_t k = 0; k < 40; ++k) {
		f.fake->Deliver(BOB, Protocol::Encode(StoryMove{ 0, 100 + k, StoryStep::kBegun, MAIN, SCENE }, MT::kReportStoryMove));
	}
	Sync(f, BOB);
	Clear(f, { HOST, DAVE });
	say(BOB, StoryStep::kBegun);
	for (const auto peer : { HOST, DAVE }) {
		const auto moves = Moves(Received(f, peer));
		REQUIRE(moves.size() == 1);
		CHECK(moves[0].step == StoryStep::kBegun && moves[0].stage == 30 && moves[0].playerId == t.bob);
	}
}

TEST("mod stories, three players: a planned quest's enemy is one for all three, whoever reports it, and the late one hears whose it is")
{
	Three t;
	auto& f = t.f;
	Plan(f, HOST);
	Clear(f, { HOST, BOB });
	f.fake->Deliver(HOST, Raider(HOSTS));
	const auto toBob = Spawns(Received(f, BOB));
	REQUIRE(toBob.size() == 1);
	CHECK(toBob[0].quest == MAIN && toBob[0].alias == 12 && toBob[0].playerId == t.host);

	const auto carol = JoinWithMod(f, CAROL, "Carol");
	const auto toCarol = Spawns(Received(f, CAROL));
	REQUIRE(toCarol.size() == 1);
	CHECK(toCarol[0].quest == MAIN && toCarol[0].alias == 12 && toCarol[0].playerId == t.host);

	// Both friends' games made one of their own from the same alias: neither is a second enemy for the others.
	f.fake->Deliver(BOB, Raider(BOBS));
	f.fake->Deliver(CAROL, Raider(CAROLS));
	CHECK(Owns(Received(f, BOB), BOBS, 0));
	CHECK(Owns(Received(f, CAROL), CAROLS, 0));
	CHECK(!Owns(Received(f, CAROL), CAROLS, carol));
	CHECK(Spawns(Received(f, HOST)).empty());
	CHECK(Spawns(Received(f, BOB)).empty());
}

TEST("mod stories, three players: a friend can't make the plan, and one who leaves takes nothing of it along")
{
	Three t;
	auto& f = t.f;
	Plan(f, BOB);
	CHECK(Plans(Received(f, HOST)).empty());
	Plan(f, HOST);
	JoinWithMod(f, CAROL, "Carol");
	Clear(f, { HOST, BOB, CAROL });
	f.fake->Drop(BOB);
	f.fake->Deliver(HOST, Protocol::Encode(QuestStage{ MAIN, 10 }, MT::kReportQuestStage));
	Sync(f, HOST);
	CHECK(Stages(Received(f, CAROL)).size() == 1);
}

// ---- the picks of a quest (docs/MOD-QUEST-SHARING.md, "Picks a quest makes as it starts") ----

namespace
{
	using Protocol::StoryPicks;

	constexpr std::uint32_t TOWER = 0x01000F00, OTHER_TOWER = 0x01000F01, DUNGEON = 0x01000F02;

	// A plan of one quest with a place and a reference to hand over. a_print: which version of the mod the host has.
	void PlanWithPicks(Fixture& a_f, std::uint8_t a_flags = 0, std::uint64_t a_print = 7)
	{
		StoryQuest quest{ 1, 0, 1, MAIN, a_print, a_flags };
		quest.picks = { { 1, true }, { 4 } };
		a_f.fake->Deliver(HOST, Protocol::Encode(quest, MT::kReportStoryPlan));
		a_f.fake->Deliver(HOST, Protocol::Encode(StoryQuest{ 1, 1, 1 }, MT::kReportStoryPlan));
	}

	void Pick(Fixture& a_f, PeerId a_from, std::uint32_t a_tower)
	{
		StoryPicks picks{ 0, MAIN };
		if (a_tower != 0) {
			picks.fills = { { 1, 1, DUNGEON }, { 4, 0, a_tower } };
		}
		a_f.fake->Deliver(a_from, Protocol::Encode(picks, MT::kReportStoryPicks));
	}

	std::vector<StoryPicks> Picks(const Packets& a_packets)
	{
		return Decoded(a_packets, MT::kStoryPicks, [](auto d) { return Protocol::DecodeStoryPicks(d); });
	}
}

TEST("mod story: the first picks for a quest are everyone's, and one who joins late gets them before any stage")
{
	Three t;
	auto& f = t.f;
	PlanWithPicks(f);
	Pick(f, HOST, TOWER);
	f.fake->Deliver(HOST, Protocol::Encode(QuestStage{ MAIN, 10 }, MT::kReportQuestStage));
	const auto told = Picks(Received(f, BOB));
	REQUIRE(told.size() == 1);
	CHECK(told[0].playerId == t.host && told[0].fills.size() == 2 && told[0].fills[1].form == TOWER);
	Received(f, HOST);

	// Bob's game started it too, with a tower of its own: he is told the host's, and nobody else hears of his.
	Pick(f, BOB, OTHER_TOWER);
	const auto corrected = Picks(Received(f, BOB));
	REQUIRE(corrected.size() == 1);
	CHECK(corrected[0].fills == told[0].fills && corrected[0].playerId == t.host);
	CHECK(Picks(Received(f, HOST)).empty());

	JoinWithMod(f, CAROL, "Carol");
	const auto packets = Received(f, CAROL);
	const auto late = Picks(packets);
	REQUIRE(late.size() == 1);
	CHECK(late[0] == told[0]);
}

TEST("mod story: of two games about to start a quest at once one picks, and if they leave first another may")
{
	Three t;
	auto& f = t.f;
	const auto carol = JoinWithMod(f, CAROL, "Carol");
	PlanWithPicks(f);
	for (const auto peer : { HOST, BOB, CAROL }) {
		Received(f, peer);
	}
	Pick(f, BOB, 0);
	Pick(f, CAROL, 0);
	const auto forBob = Picks(Received(f, BOB)), forCarol = Picks(Received(f, CAROL)), forHost = Picks(Received(f, HOST));
	REQUIRE(forBob.size() == 1);
	CHECK(forBob[0].playerId == t.bob && forBob[0].fills.empty());
	REQUIRE(forCarol.size() == 2);  // as Bob asked, and in answer
	CHECK(forCarol[0].playerId == t.bob && forCarol[1].playerId == t.bob);
	CHECK(forHost.size() == 1);

	f.fake->Drop(BOB);
	Received(f, CAROL);
	Pick(f, CAROL, 0);
	const auto now = Picks(Received(f, CAROL));
	REQUIRE(now.size() == 1);
	CHECK(now[0].playerId == carol && now[0].fills.empty());
	Pick(f, CAROL, TOWER);
	CHECK(Picks(Received(f, HOST)).size() == 2);  // that Carol picks, and what
}

TEST("mod story: picks that aren't the plan's, or of a job that runs again, are refused")
{
	Three t;
	auto& f = t.f;
	Pick(f, HOST, TOWER);  // no plan
	Plan(f, HOST);         // the quest has nothing to pick
	Pick(f, HOST, TOWER);
	PlanWithPicks(f, StoryQuest::kRepeats);
	Pick(f, HOST, TOWER);
	PlanWithPicks(f);
	StoryPicks one{ 0, MAIN, { { 1, 1, DUNGEON } } };
	f.fake->Deliver(HOST, Protocol::Encode(one, MT::kReportStoryPicks));
	CHECK(Picks(Received(f, BOB)).empty());
	Pick(f, HOST, TOWER);
	CHECK(Picks(Received(f, BOB)).size() == 1);
}

TEST("mod story: the first picks are kept with the session, and one who joins after a restart gets those, whatever the quest holds by then")
{
	TempSessionFile file;
	auto            options = WithHost();
	options.sessionFile = file.path.string();
	{
		Fixture f{ options };
		f.fake->SetLocal(HOST);
		JoinWithMod(f, HOST, "Host");
		PlanWithPicks(f);
		Pick(f, HOST, TOWER);
		Sync(f, HOST);
	}
	Fixture f{ options };
	f.fake->SetLocal(HOST);
	JoinWithMod(f, HOST, "Host");
	PlanWithPicks(f);
	f.fake->Deliver(HOST, Protocol::Encode(StoryPicks{ 0, MAIN, { { 1, 1, DUNGEON }, { 4, 0, 0 } } }, MT::kReportStoryPicks));  // the tower let go of since
	Sync(f, HOST);
	JoinWithMod(f, CAROL, "Carol");
	const auto picks = Picks(Received(f, CAROL));
	REQUIRE(picks.size() == 1);
	CHECK(picks[0].fills.size() == 2 && picks[0].fills[1].form == TOWER);
}

// A quest's picks and its creatures that died (QuestAliasDeaths) are two records of one quest: a restart keeps both.
TEST("mod story: the picks of a quest and the creature of it that died are both kept over a restart, and one who joins late gets both")
{
	constexpr Protocol::QuestAliasKey DEAD{ MAIN, 9 };
	const auto dead = [](const Packets& a_packets) { return Decoded(a_packets, MT::kQuestAliasDeaths, [](auto d) { return Protocol::DecodeQuestAliasDeaths(d); }); };
	TempSessionFile file;
	auto            options = WithHost();
	options.sessionFile = file.path.string();
	{
		Fixture f{ options };
		f.fake->SetLocal(HOST);
		JoinWithMod(f, HOST, "Host");
		JoinWithMod(f, BOB, "Bob");
		PlanWithPicks(f);
		Pick(f, HOST, TOWER);
		f.fake->Deliver(BOB, Protocol::Encode(Protocol::QuestAliasDeath{ DEAD }));
		Sync(f, HOST);
		const auto told = dead(Received(f, HOST));
		REQUIRE(!told.empty());
		CHECK(told.back().aliases == std::vector{ DEAD });
	}
	for (int run = 0; run < 2; ++run) {  // the second reads the file the first wrote again
		Fixture f{ options };
		f.fake->SetLocal(HOST);
		JoinWithMod(f, HOST, "Host");
		PlanWithPicks(f);
		Sync(f, HOST);
		JoinWithMod(f, CAROL, "Carol");
		const auto late = Received(f, CAROL);
		const auto picks = Picks(late);
		REQUIRE(picks.size() == 1);
		CHECK(picks[0].fills.size() == 2 && picks[0].fills[1].form == TOWER);
		const auto told = dead(late);
		REQUIRE(told.size() == 1);
		CHECK(told[0].aliases == std::vector{ DEAD });
	}
}

// The numbers of stages, and the aliases, may stand for something else in a mod's next version.
TEST("mod story: a mod updated between two sessions has its old stages and picks set aside, all four players are told in one line, and it goes on from there")
{
	constexpr PeerId DAVE = 4;
	TempSessionFile  file;
	auto             options = WithHost();
	options.sessionFile = file.path.string();
	{
		Fixture f{ options };
		f.fake->SetLocal(HOST);
		JoinWithMod(f, HOST, "Host");
		PlanWithPicks(f);
		Pick(f, HOST, TOWER);
		f.fake->Deliver(HOST, Protocol::Encode(QuestStage{ MAIN, 10 }, MT::kReportQuestStage));
		Sync(f, HOST);
	}
	const auto has = [](const Packets& a_packets, std::uint16_t a_stage) {
		return std::ranges::any_of(WorldStates(a_packets), [&](const auto& w) { return std::ranges::any_of(w.questStages, [&](const QuestStage& s) { return s.quest == MAIN && s.stage == a_stage; }); });
	};
	const auto lines = [](const Packets& a_packets) { return Decoded(a_packets, MT::kStoryAsk, [](auto d) { return Protocol::DecodeStoryOffer(d); }); };
	for (int run = 0; run < 3; ++run) {  // the same version, another, and that one again
		const std::uint64_t print = run == 0 ? 7 : 8;
		Fixture             f{ options };
		f.fake->SetLocal(HOST);
		JoinWithMod(f, HOST, "Host");
		JoinWithMod(f, BOB, "Bob");
		JoinWithMod(f, CAROL, "Carol");
		PlanWithPicks(f, 0, print);
		Sync(f, HOST);
		JoinWithMod(f, DAVE, "Dave");
		const bool changed = run == 1;
		for (const auto peer : { HOST, BOB, CAROL }) {
			const auto seen = Received(f, peer);
			CHECK(has(seen, 10) == (run == 0));
			CHECK(lines(seen).size() == (changed ? 1u : 0u));
			CHECK(!changed || lines(seen).front().changed == 1);
		}
		const auto late = Received(f, DAVE);
		CHECK(has(late, 10) == (run == 0));
		REQUIRE(Picks(late).size() == (changed ? 0u : 1u));
		CHECK(f.Logged("is another version's than when the session was last played: 1 stage(s) and the picks") == changed);
		if (changed) {  // played on in the new version: picks and stages are of it from here
			Pick(f, HOST, OTHER_TOWER);
			f.fake->Deliver(HOST, Protocol::Encode(QuestStage{ MAIN, 20 }, MT::kReportQuestStage));
			Sync(f, HOST);
			CHECK(Stages(Received(f, DAVE)).size() == 1);
		} else if (run == 2) {
			CHECK(has(late, 20));
			CHECK(Picks(late).front().fills[1].form == OTHER_TOWER);
		}
	}
}

// An alias's number may stand for someone else in the new version: a game would kill whoever its quest makes there.
TEST("mod story: a mod's update drops the dead creatures of that plugin's quests and nobody else's, for good, and one who joins later isn't told of them")
{
	using Key = Protocol::QuestAliasKey;
	constexpr Key         PLANNED{ MAIN, 9 }, UNPLANNED{ SIDE, 4 }, OTHER_MODS{ 0x02000800, 9 }, THE_GAMES{ 0x000BACBC, 3 };
	const std::vector     all{ PLANNED, UNPLANNED, OTHER_MODS, THE_GAMES };
	const std::vector     others{ OTHER_MODS, THE_GAMES };
	constexpr const char* LINE_SAID = "server: 2 dead creature(s) of quests are off the session's list";
	const auto            join = [](Fixture& a_f, PeerId a_peer, std::string a_name) {
		auto hello = Fixture::MakeHello(std::move(a_name));
		hello.plugins = { "Fallout4.esm", "Big.esm", "Other.esm" };
		if (a_peer == HOST) {
			hello.identity = HOST_IDENTITY;
		}
		REQUIRE(a_f.Join(a_peer, hello));
	};
	const auto lists = [](const Packets& a_packets) { return Decoded(a_packets, MT::kQuestAliasDeaths, [](auto d) { return Protocol::DecodeQuestAliasDeaths(d); }); };
	TempSessionFile file;
	auto            options = WithHost();
	options.sessionFile = file.path.string();
	{
		Fixture f{ options };
		f.fake->SetLocal(HOST);
		join(f, HOST, "Host");
		join(f, BOB, "Bob");
		PlanWithPicks(f);
		for (const auto& key : all) {
			f.fake->Deliver(BOB, Protocol::Encode(Protocol::QuestAliasDeath{ key }));
		}
		Sync(f, HOST);
	}
	// The same version, an update, a restart after it, and the old version back. No stage or pick is ever in the session.
	for (const std::uint64_t print : { 7, 8, 8, 7 }) {
		const auto saved = SessionFile::Load(file.path);
		REQUIRE(saved);
		const bool before = saved->questAliasDeaths == all;
		CHECK(before || saved->questAliasDeaths == others);
		Fixture f{ options };
		f.fake->SetLocal(HOST);
		join(f, HOST, "Host");
		PlanWithPicks(f, 0, print);
		Sync(f, HOST);
		const bool drops = before && print == 8;
		CHECK(f.Logged(LINE_SAID) == drops);
		const auto here = lists(Received(f, HOST));
		REQUIRE(here.size() == (drops ? 2u : 1u));  // with the welcome, and again as it changed
		CHECK(here.back().aliases == (before && !drops ? all : others));
		join(f, CAROL, "Carol");
		const auto late = lists(Received(f, CAROL));
		REQUIRE(late.size() == 1);
		CHECK(late[0].aliases == (before && !drops ? all : others));
	}
	const auto last = SessionFile::Load(file.path);
	REQUIRE(last);
	CHECK(last->questAliasDeaths == others);
}

TEST("mod story: stages of a file that says no version are dropped with the plan, as an update since can't be told, but an official add-on's stay")
{
	for (const bool official : { false, true }) {
		const std::string plugin = official ? "DLCworkshop03.esm" : "Big.esm";
		TempSessionFile   file;
		auto              options = WithHost();
		options.sessionFile = file.path.string();
		{
			Fixture f{ options };
			f.fake->SetLocal(HOST);
			JoinWithMod(f, HOST, "Host", plugin);
			PlanWithPicks(f);
			f.fake->Deliver(HOST, Protocol::Encode(QuestStage{ MAIN, 10 }, MT::kReportQuestStage));
			Sync(f, HOST);
		}
		auto saved = SessionFile::Load(file.path);
		REQUIRE(saved && saved->storyPrints == (std::vector<std::pair<std::uint32_t, std::uint64_t>>{ { MAIN, 7 } }));
		saved->storyPrints.clear();
		REQUIRE(SessionFile::Save(file.path, *saved));
		Fixture f{ options };
		f.fake->SetLocal(HOST);
		JoinWithMod(f, HOST, "Host", plugin);
		JoinWithMod(f, BOB, "Bob", plugin);
		PlanWithPicks(f);
		Sync(f, HOST);
		JoinWithMod(f, CAROL, "Carol", plugin);
		const auto worlds = WorldStates(Received(f, CAROL));
		CHECK(std::ranges::any_of(worlds, [](const auto& w) { return !w.questStages.empty(); }) == official);
		CHECK(f.Logged("doesn't say which version its stages are of") == !official);
	}
}

TEST("mod stories: the host's plan sent again tells no stage a second time, but to one who came before it was whole")
{
	Three t;
	auto& f = t.f;
	f.fake->Deliver(HOST, Protocol::Encode(QuestStage{ MAIN, 10 }, MT::kReportQuestStage));  // refused: no plan yet
	Plan(f, HOST);
	f.fake->Deliver(HOST, Protocol::Encode(QuestStage{ MAIN, 10 }, MT::kReportQuestStage));
	Sync(f, HOST);
	Clear(f, { HOST, BOB });
	const auto told = [&](PeerId a_peer) {
		std::size_t n = 0;
		for (const auto& world : WorldStates(Received(f, a_peer))) {
			n += static_cast<std::size_t>(std::ranges::count_if(world.questStages, [](const QuestStage& s) { return s.quest == MAIN; }));
		}
		return n;
	};
	const auto again = [&](std::uint32_t a_from) {
		for (std::uint32_t plan = a_from; plan < a_from + 5; ++plan) {
			Plan(f, HOST, plan);
		}
		Sync(f, HOST);
	};
	// Set while the plan was whole, so it went out as a stage and not yet with a plan: that is once, and then never again.
	Plan(f, HOST, 2);
	Sync(f, HOST);
	CHECK(told(BOB) == 1);
	again(3);
	CHECK(told(BOB) == 0);
	// Carol comes between a plan's quest and its end: the stages she got as she came were before it, so she is told as it is whole.
	f.fake->Deliver(HOST, Protocol::Encode(StoryQuest{ 8, 0, 1, MAIN, 7 }, MT::kReportStoryPlan));
	Sync(f, HOST);
	JoinWithMod(f, CAROL, "Carol");
	Clear(f, { HOST, BOB, CAROL });
	f.fake->Deliver(HOST, Protocol::Encode(StoryQuest{ 8, 1, 1 }, MT::kReportStoryPlan));
	Sync(f, HOST);
	CHECK(told(CAROL) == 1);
	Clear(f, { BOB });
	again(9);
	CHECK(told(BOB) == 0 && told(CAROL) == 0);
}

TEST("mod stories, a dedicated server: one plan an ask, no more of it relayed, and a new one is made once everyone had left")
{
	Server::Options options;
	options.sharedStory = true;
	Fixture    f{ options };
	const auto offer = Protocol::Encode(Protocol::StoryOffer{}, MT::kStoryOffer);
	JoinWithMod(f, HOST, "Ann");
	JoinWithMod(f, BOB, "Bob");
	f.fake->Deliver(HOST, offer);
	REQUIRE(f.fake->WaitFor(HOST, Type(MT::kStoryAsk)));
	Clear(f, { HOST, BOB });
	Plan(f, HOST);
	Plan(f, HOST, 2);  // a second for the one ask
	Plan(f, HOST, 3);
	Sync(f, HOST);
	CHECK(WholePlan(Plans(Received(f, BOB))));

	f.fake->Drop(HOST);
	f.fake->Drop(BOB);
	JoinWithMod(f, CAROL, "Carol");
	CHECK(Plans(Received(f, CAROL)).empty());
	f.fake->Deliver(CAROL, offer);
	CHECK(f.fake->WaitFor(CAROL, Type(MT::kStoryAsk)));
}

TEST("mod stories, a dedicated server: the first who offers makes the plan, it stays when they go, and nobody else's is taken")
{
	Server::Options options;
	options.sharedStory = true;
	Fixture    f{ options };
	const auto offer = Protocol::Encode(Protocol::StoryOffer{}, MT::kStoryOffer);
	const auto asked = [&](PeerId a_peer) { return !Decoded(Received(f, a_peer), MT::kStoryAsk, [](auto d) { return Protocol::DecodeStoryOffer(d); }).empty(); };
	JoinWithMod(f, HOST, "Ann");
	JoinWithMod(f, BOB, "Bob");
	Clear(f, { HOST, BOB });

	Plan(f, BOB);  // not asked
	Sync(f, BOB);
	CHECK(Plans(Received(f, HOST)).empty());
	f.fake->Deliver(BOB, offer);
	REQUIRE(f.fake->WaitFor(BOB, Type(MT::kStoryAsk)));
	f.fake->Deliver(HOST, offer);
	Sync(f, HOST);
	CHECK(!asked(HOST));

	// Bob goes with half of it sent: the next is asked, whose plan has the same number by her own count and another by the server's.
	f.fake->Deliver(BOB, Protocol::Encode(StoryQuest{ 1, 0, 2, SIDE }, MT::kReportStoryPlan));
	Sync(f, BOB);
	const auto half = Plans(Received(f, HOST));
	REQUIRE(half.size() == 1);
	f.fake->Drop(BOB);
	REQUIRE(f.fake->WaitFor(HOST, Type(MT::kStoryAsk)));
	Plan(f, HOST);
	Sync(f, HOST);
	CHECK(Plans(Received(f, HOST)).empty());  // nobody is sent their own

	// She goes too, and her plan stays for whoever comes.
	const auto carol = JoinWithMod(f, CAROL, "Carol");
	const auto hers = Plans(Received(f, CAROL));
	CHECK(carol != 0 && WholePlan(hers));
	CHECK(std::ranges::all_of(hers, [&](const StoryQuest& q) { return q.plan > half[0].plan; }));
	f.fake->Drop(HOST);
	JoinWithMod(f, BOB, "Bob");
	CHECK(WholePlan(Plans(Received(f, BOB))));
	Clear(f, { BOB, CAROL });
	f.fake->Deliver(BOB, offer);
	Plan(f, BOB, 2);
	f.fake->Deliver(BOB, Protocol::Encode(QuestStage{ MAIN, 10 }, MT::kReportQuestStage));
	Sync(f, BOB);
	CHECK(!asked(BOB));
	const auto got = Received(f, CAROL);
	CHECK(Plans(got).empty());
	CHECK(Stages(got).size() == 1);
}

TEST("mod stories, a hosted session: an offer is nobody's to answer, the host's game makes the plan or none does")
{
	Three t;
	t.f.fake->Deliver(BOB, Protocol::Encode(Protocol::StoryOffer{}, MT::kStoryOffer));
	Sync(t.f, BOB);
	std::this_thread::sleep_for(std::chrono::milliseconds(100));  // a few ticks
	CHECK(!t.f.fake->WaitFor(BOB, Type(MT::kStoryAsk), std::chrono::milliseconds(50)));
}

// The server takes an official add-on's stages without a plan, so they go out with the welcome. The games that were here before
// the plan let them go then, not knowing the quest for a shared one, and a resumed session never caught them up.
TEST("mod stories: an official add-on's stages from the session's file are told again with the plan to those who had them too soon")
{
	TempSessionFile file;
	auto            options = WithHost();
	options.sessionFile = file.path.string();
	const std::string workshop = "DLCworkshop03.esm";
	{
		Fixture f{ options };
		f.fake->SetLocal(HOST);
		JoinWithMod(f, HOST, "Host", workshop);
		Plan(f, HOST);
		f.fake->Deliver(HOST, Protocol::Encode(QuestStage{ MAIN, 10 }, MT::kReportQuestStage));
		Sync(f, HOST);
	}
	const auto told = [](Fixture& a_f, PeerId a_peer) {
		std::size_t n = 0;
		for (const auto& world : WorldStates(Received(a_f, a_peer))) {
			n += static_cast<std::size_t>(std::ranges::count_if(world.questStages, [](const QuestStage& s) { return s.quest == MAIN && s.stage == 10; }));
		}
		return n;
	};
	Fixture f{ options };
	f.fake->SetLocal(HOST);
	JoinWithMod(f, HOST, "Host", workshop);
	JoinWithMod(f, BOB, "Bob", workshop);
	CHECK(told(f, HOST) == 1 && told(f, BOB) == 1);  // with the welcome: too soon
	Plan(f, HOST);
	Sync(f, HOST);
	CHECK(told(f, HOST) == 1 && told(f, BOB) == 1);
	JoinWithMod(f, CAROL, "Carol", workshop);
	CHECK(told(f, CAROL) == 1);  // the plan was there first: once is enough
}

TEST("mod stories: the stages a session's file holds come back with the plan, to those here and those who join later")
{
	TempSessionFile file;
	auto            options = WithHost();
	options.sessionFile = file.path.string();
	{
		Fixture f{ options };
		f.fake->SetLocal(HOST);
		JoinWithMod(f, HOST, "Host");
		Plan(f, HOST);
		f.fake->Deliver(HOST, Protocol::Encode(QuestStage{ MAIN, 10 }, MT::kReportQuestStage));
		Sync(f, HOST);
	}
	const auto has = [](const Packets& a_packets) {
		std::size_t n = 0;
		for (const auto& world : WorldStates(a_packets)) {
			n += static_cast<std::size_t>(std::ranges::count_if(world.questStages, [](const QuestStage& s) { return s.quest == MAIN && s.stage == 10; }));
		}
		return n;
	};
	for (int run = 0; run < 2; ++run) {  // the first without a plan (the setting off): the file keeps them all the same
		Fixture f{ options };
		f.fake->SetLocal(HOST);
		JoinWithMod(f, HOST, "Host");
		JoinWithMod(f, BOB, "Bob");
		CHECK(has(Received(f, HOST)) == 0 && has(Received(f, BOB)) == 0);
		if (run == 0) {
			continue;
		}
		Plan(f, HOST);
		Sync(f, HOST);
		CHECK(has(Received(f, HOST)) == 1 && has(Received(f, BOB)) == 1);
		JoinWithMod(f, CAROL, "Carol");
		CHECK(has(Received(f, CAROL)) == 1);
	}
}

// Players of a dedicated server come and go with a mod of one version or another. Whoever makes the plan with another one must not cost the rest what they had.
TEST("mod stories, a dedicated server: one player with another version of a mod sets the progress aside, and it is back with the next who has the old one")
{
	TempSessionFile file;
	Server::Options options;
	options.sharedStory = true;
	options.sessionFile = file.path.string();
	const auto quest = [](std::uint64_t a_print, std::uint16_t a_count = 1) {
		StoryQuest q{ 1, 0, a_count, MAIN, a_print };
		q.picks = { { 1, true }, { 4 } };
		return Protocol::Encode(q, MT::kReportStoryPlan);
	};
	const auto stage = [](std::uint16_t a_stage) { return Protocol::Encode(QuestStage{ MAIN, a_stage }, MT::kReportQuestStage); };
	const auto stages = [](const Packets& a_packets) {
		std::set<std::uint16_t> found;
		for (const auto& world : WorldStates(a_packets)) {
			for (const auto& s : world.questStages) {
				if (s.quest == MAIN) {
					found.insert(s.stage);
				}
			}
		}
		return found;
	};
	const auto afresh = [](const Packets& a_packets) {
		std::size_t n = 0;
		for (const auto& ask : Decoded(a_packets, MT::kStoryAsk, [](auto d) { return Protocol::DecodeStoryOffer(d); })) {
			n += ask.changed;
		}
		return n;
	};
	using Set = std::set<std::uint16_t>;
	std::optional<Fixture> f;
	// One comes to the empty server, and is asked for the plan. What they got by its end: the welcome's, and what came with the plan.
	const auto play = [&](PeerId a_peer, std::uint64_t a_print) {
		JoinWithMod(*f, a_peer, "Player");
		f->fake->Deliver(a_peer, Protocol::Encode(Protocol::StoryOffer{}, MT::kStoryOffer));
		REQUIRE(f->fake->WaitFor(a_peer, Type(MT::kStoryAsk)));
		auto before = Received(*f, a_peer);
		CHECK(Picks(before).empty());  // nobody can say yet whose version they are of
		f->fake->Deliver(a_peer, quest(a_print));
		f->fake->Deliver(a_peer, Protocol::Encode(StoryQuest{ 1, 1, 1 }, MT::kReportStoryPlan));
		Sync(*f, a_peer);
		return Received(*f, a_peer);
	};
	f.emplace(options);
	play(HOST, 7);
	Pick(*f, HOST, TOWER);
	f->fake->Deliver(HOST, stage(10));
	f->fake->Deliver(HOST, stage(20));
	Sync(*f, HOST);
	f->fake->Drop(HOST);

	// Another version, but its player goes before the plan is whole: nothing is touched, and nothing of theirs is taken.
	JoinWithMod(*f, BOB, "Half");
	f->fake->Deliver(BOB, Protocol::Encode(Protocol::StoryOffer{}, MT::kStoryOffer));
	REQUIRE(f->fake->WaitFor(BOB, Type(MT::kStoryAsk)));
	f->fake->Deliver(BOB, quest(8, 2));
	f->fake->Deliver(BOB, stage(15));
	Pick(*f, BOB, OTHER_TOWER);
	Sync(*f, BOB);
	f->fake->Drop(BOB);
	{
		const auto got = play(CAROL, 7);
		CHECK(afresh(got) == 0);
		CHECK((stages(got) == Set{ 10, 20 }));
		REQUIRE(Picks(got).size() == 1);
		CHECK(Picks(got).front().fills[1].form == TOWER);
	}
	f->fake->Drop(CAROL);

	// All of it this time: it begins afresh for them, and they play on.
	{
		const auto got = play(BOB, 8);
		CHECK(afresh(got) == 1);
		CHECK(stages(got).empty());
		CHECK(Picks(got).empty());
		Pick(*f, BOB, OTHER_TOWER);
		f->fake->Deliver(BOB, stage(30));
		Sync(*f, BOB);
		JoinWithMod(*f, CAROL, "Late");  // one who joins them has theirs alone
		const auto late = Received(*f, CAROL);
		CHECK((stages(late) == Set{ 30 }));
		REQUIRE(Picks(late).size() == 1);
		CHECK(Picks(late).front().fills[1].form == OTHER_TOWER);
	}
	f->fake->Drop(BOB);
	f->fake->Drop(CAROL);
	f.reset();

	// The server starts again, and each version finds its own, as often as they take turns.
	f.emplace(options);
	for (int turn = 0; turn < 4; ++turn) {
		const bool old = turn % 2 == 0;
		const auto got = play(old ? HOST : BOB, old ? 7 : 8);
		CHECK(afresh(got) == 0);
		CHECK(stages(got) == (old ? Set{ 10, 20 } : Set{ 30 }));
		REQUIRE(Picks(got).size() == 1);
		CHECK(Picks(got).front().fills[1].form == (old ? TOWER : OTHER_TOWER));
		f->fake->Drop(old ? HOST : BOB);
	}
}

TEST("mod story players: what an alias holds in the host's game reaches the others and a joiner, and goes with the piece and the host")
{
	using Protocol::AliasPiece;
	constexpr std::uint32_t BIKE = 0xFF004444, WORKSHOPS = 0x01000900;  // the mod's quest beside its story, in no plan
	const auto              pieces = [](const Packets& a_packets) { return Decoded(a_packets, MT::kAliasPiece, [](auto d) { return Protocol::DecodeAliasPiece(d); }); };
	auto                    options = WithHost();
	options.rules.sharedWorkshop = true;
	Fixture f{ options };
	f.fake->SetLocal(HOST);
	const auto host = JoinWithMod(f, HOST, "Host");
	JoinWithMod(f, BOB, "Bob");
	const auto tell = [&](PeerId a_from, const AliasPiece& a_piece) { f.fake->Deliver(a_from, Protocol::Encode(a_piece)); };

	tell(HOST, { MAIN, 3, 0, BIKE });  // no plan yet: nobody shares that quest
	CHECK(pieces(Received(f, BOB)).empty());
	Plan(f, HOST);
	tell(HOST, { MAIN, 3, 0, BIKE });
	tell(HOST, { WORKSHOPS, 8, 0, BIKE });
	tell(HOST, { 0x0001ABCD, 1, 0, BIKE });  // the game's own quest
	tell(HOST, { MAIN, 3, 0, BIKE });        // nothing new
	const std::vector both{ AliasPiece{ MAIN, 3, host, BIKE }, AliasPiece{ WORKSHOPS, 8, host, BIKE } };
	CHECK(pieces(Received(f, BOB)) == both);
	tell(BOB, { MAIN, 4, 0, BIKE });  // the host's word alone
	CHECK(pieces(Received(f, HOST)).empty());

	JoinWithMod(f, CAROL, "Carol");
	CHECK(pieces(Received(f, CAROL)) == both);

	// The piece is scrapped: out of both, and a joiner hears of neither.
	Protocol::WorkshopItem bike;
	bike.refId = BIKE;
	bike.base = 0x0001F00D;
	bike.workshop = 0x000250FE;
	bike.op = Protocol::WorkshopOp::kPlaced;
	f.fake->Deliver(HOST, Protocol::Encode(bike, MT::kReportWorkshopItem));
	bike.op = Protocol::WorkshopOp::kScrapped;
	f.fake->Deliver(HOST, Protocol::Encode(bike, MT::kReportWorkshopItem));
	const std::vector none{ AliasPiece{ MAIN, 3 }, AliasPiece{ WORKSHOPS, 8 } };
	CHECK(pieces(Received(f, BOB)) == none);

	tell(HOST, { MAIN, 3, 0, BIKE + 1 });
	CHECK(pieces(Received(f, BOB)).size() == 1);
	f.fake->Drop(HOST);
	const std::vector forget{ AliasPiece{} };
	CHECK(pieces(Received(f, BOB)) == forget);
	JoinWithMod(f, CAROL + 1, "Dave");
	CHECK(pieces(Received(f, CAROL + 1)).empty());  // who joins without the host hears of none
}
