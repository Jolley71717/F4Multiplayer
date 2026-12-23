// A quest mod's shared story with more than one friend: the server's part with three players, the third joining after the
// story has begun. Nothing in it may count on there being one friend.

#include "ServerFixture.h"
#include "StoryWire.h"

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

	std::uint32_t JoinWithMod(Fixture& a_f, PeerId a_peer, std::string a_name)
	{
		auto hello = Fixture::MakeHello(std::move(a_name));
		hello.plugins = { "Fallout4.esm", "Big.esm" };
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
		const auto type = told[i].empty() ? std::uint8_t{ 0 } : told[i][0];
		if (type == Type(MT::kStoryMove)) {
			runsAt = i;
		} else if (type == Type(MT::kWorldState)) {
			worldAt = i;
		} else if (type == Type(MT::kStoryPlan)) {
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
