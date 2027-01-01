// Shared quests played end to end: simulated players (tests/sim/Sim.h) report the stages their games
// reach through the real server, and each game sets its friends' stages as QuestSync does, with the
// plugin's own StageLog and StageRules (tests/sim/QuestGame.h). The quests are the game's own form IDs, so
// what a stage does to the player (moves them, takes their caps or controls, moves their story on) comes
// from the table generated from the game's quest scripts. Each test names what a player would see go
// wrong if it failed.

#include "sim/Sim.h"

#include <algorithm>

using namespace Sim;
using namespace std::chrono_literals;

namespace
{
	// Fallout4.esm's quests.
	constexpr std::uint32_t SIDE = 0x0001ED86;   // a side quest none of whose stages does anything to the player
	constexpr std::uint32_t SIDE2 = 0x0001ED87;  // another
	constexpr std::uint32_t MS17 = 0x00022A08;   // a side quest whose 150 and 175 move the player, and whose 315 and 331 scripts wait
	constexpr std::uint32_t MIN01 = 0x0005DEE4;  // When Freedom Calls: 1500, 2000, 2010 and 2100 move the Minutemen's story on
	constexpr std::uint32_t MQ104 = 0x0001F25E;  // Unlikely Valentine: its 210 starts Getting a Clue (MQ105) at 10
	constexpr std::uint32_t MQ105 = 0x000229E6;  // Getting a Clue: 177 pays a bribe out of the player's caps
	constexpr std::uint32_t MQ206 = 0x000B1752;  // Molecular Level: 500 takes the controls, 1000 is the teleporter, 1200 gives them back
	constexpr std::uint32_t LONG = 0x0001ED88;   // a side quest given hundreds of stages, none of which does anything to the player
	constexpr std::uint32_t V81 = 0x000B8464;    // Vault 81 (V81_00_Intro): the intercom talk's stages show no objective; 55 opens the vault door
	constexpr std::uint32_t DC_GATE = 0x000190BC;  // DialogueDiamondCityEntrance: type 0, no objectives; 32, 40 and 100 open Diamond City's gate
	constexpr std::uint32_t MQ202 = 0x000229E9;    // Dangerous Minds: its 300 (the lounger) moves the player into Kellogg's memory, and its script starts NICK_TALK besides
	constexpr std::uint32_t NICK_TALK = 0x000FAC86;  // MQ202NickPostSurgery, Nick's talk after the memory: one of the quests sQuests = safe shares
	constexpr std::uint32_t MQ203 = 0x000229EA;      // Kellogg's memory: no objectives at all; 10 takes the player in, 1000 brings them out (StageRules::SOLO)
	constexpr std::uint32_t MQ204 = 0x0006B500;      // Kellogg's memory's aftermath: its first objective shows at 15

	constexpr std::uint32_t BOS201 = 0x0002BF21;     // Shadow of Steel: 5, the Prydwen's arrival, shows no objective; 10 shows the first; BoS303's quickstarts complete it (150, 255)

	constexpr const char* SIDE_ACHIEVEMENT = "the side quest's achievement";
	constexpr const char* SANCTUARY_ACHIEVEMENT = "Sanctuary's achievement";
	constexpr const char* INSTITUTE_ACHIEVEMENT = "the Institute's achievement";
	constexpr const char* VAULT_DOOR_OPENS = "Vault 81's door and walkway open";
	constexpr const char* DC_GATE_OPENS = "Diamond City's gate opens";  // the gate stage's script ran

	using Stages = std::set<std::uint16_t>;
	using History = std::vector<std::pair<std::uint32_t, std::uint16_t>>;

	// A quest the player has started (its first objective is in the Pip-Boy).
	Quest Started(Stages a_stages, std::map<std::uint16_t, std::string> a_awards = {})
	{
		Quest quest;
		quest.stages = std::move(a_stages);
		quest.running = true;
		quest.started = true;
		quest.awards = std::move(a_awards);
		return quest;
	}

	// A quest the game runs in the background, which the player hasn't come across yet.
	Quest NotStarted(Stages a_stages)
	{
		auto quest = Started(std::move(a_stages));
		quest.started = false;
		return quest;
	}

	Quest Sanctuary()
	{
		auto quest = Started({ 10, 100, 200, 1000, 1500, 2000, 2010, 2100 }, { { 2000, SANCTUARY_ACHIEVEMENT } });
		quest.finishes = { 2100 };  // its script stops the quest
		return quest;
	}

	Quest MolecularLevel()
	{
		auto quest = Started({ 40, 500, 1000, 1050, 1200 }, { { 1200, INSTITUTE_ACHIEVEMENT } });
		quest.story = true;
		return quest;
	}

	Quest GettingAClue()
	{
		auto quest = Started({ 10, 100, 177, 200 });
		quest.story = true;
		return quest;
	}

	// Unlikely Valentine, at the talk with Valentine; Getting a Clue is still to come (only MQ104's 210 starts it).
	void AtValentine(Client& a_player)
	{
		auto valentine = Started({ 200, 210, 1000 });
		valentine.story = true;
		valentine.starts = { { 210, { MQ105, 10 } } };
		a_player.GiveQuest(MQ104, std::move(valentine));
		auto clue = GettingAClue();
		clue.running = false;
		clue.started = false;
		a_player.GiveQuest(MQ105, std::move(clue));
	}

	// The player reaches these stages of a quest, one after another.
	void Reach(Client& a_player, std::uint32_t a_quest, std::initializer_list<std::uint16_t> a_stages)
	{
		for (const auto stage : a_stages) {
			a_player.Stage(a_quest, stage);
		}
	}

	// Every player has these quests.
	void GiveQuests(std::initializer_list<Client*> a_players)
	{
		for (const auto player : a_players) {
			player->GiveQuest(SIDE, Started({ 10, 20, 30, 40 }, { { 30, SIDE_ACHIEVEMENT } }));
			player->GiveQuest(SIDE2, Started({ 5, 10, 20, 50 }));
			player->GiveQuest(MS17, Started({ 0, 150, 175, 315, 331, 450 }));
			player->GiveQuest(MIN01, Sanctuary());
			player->GiveQuest(MQ105, GettingAClue());
			player->GiveQuest(MQ206, MolecularLevel());
		}
	}

	// The games have been in the world a moment: quest scripts have settled after the load (QuestSync
	// reports nothing for 5 s).
	void Settled(Session& a_session)
	{
		a_session.PlayFor(6s);
	}

	Stages Done(const Client& a_player, std::uint32_t a_quest) { return a_player.Quests().Of(a_quest).done; }

	// The stages of a quest set in this player's game, in the order they were set.
	std::vector<std::uint16_t> Order(const Client& a_player, std::uint32_t a_quest)
	{
		std::vector<std::uint16_t> out;
		for (const auto& [quest, stage] : a_player.Quests().History()) {
			if (quest == a_quest) {
				out.push_back(stage);
			}
		}
		return out;
	}

	// Vault 81 as the game has it at the vault door: the game started the quest when the player came near
	// (10 turns the intercom on, 15 plays its first lines), and none of its objectives is shown until the
	// vault door opens. The talk at the intercom sets 20 to 51; 55's script opens the gear door and
	// extends the walkway (the quest script's OpenGearDoor), then shows the first objective.
	Quest AtVault81Door()
	{
		Quest quest;
		quest.stages = { 0, 10, 15, 20, 30, 40, 50, 51, 55, 60, 70, 100, 200, 300, 310, 400, 500, 1000 };
		quest.running = true;
		quest.done = { 10, 15 };
		quest.current = 15;
		quest.quiet = { 10, 15, 20, 30, 40, 50, 51 };
		quest.showsLater = { 55 };
		quest.awards = { { 55, VAULT_DOOR_OPENS } };
		return quest;
	}

	// Diamond City's entrance scene, before anyone has come to the gate: Piper argues with Danny Sullivan
	// over the intercom, then the gate opens. One of the game's dialogue quests (DialogueDiamondCityEntrance,
	// shared with the story), with no objectives: none of its stages ever shows one. Its stages aren't
	// reached in order: a player's game plays the argument (0 to 30, 50 to 95 and 400), and 32 opens the
	// gate, 40 goes on and 100 stops the scene, the gate open.
	Quest DiamondCityGate()
	{
		Quest quest;
		quest.stages = { 0, 1, 2, 3, 5, 7, 10, 20, 25, 30, 32, 40, 50, 52, 55, 90, 95, 100, 400 };
		quest.quiet = quest.stages;
		quest.story = true;
		quest.dialogue = true;
		quest.stops = { 100 };
		quest.awards = { { 32, DC_GATE_OPENS } };
		return quest;
	}

	// The scene as the live friend's game had it: the argument played up to its 400, the gate still shut.
	Quest AtDiamondCityGate()
	{
		auto quest = DiamondCityGate();
		quest.running = true;
		quest.done = { 0, 1, 2, 3, 5, 7, 10, 20, 25, 30, 50, 52, 55, 90, 95, 400 };
		quest.current = 400;
		return quest;
	}

	Server::Options SharedStory()
	{
		Server::Options options;
		options.sharedStory = true;
		options.rules.quests = Protocol::QuestRule::kStory;  // a test that shares more says so
		return options;
	}

	// Dangerous Minds with the stage before the lounger and the lounger (StageRules: 300 moves the player, and
	// SKIPPED_STARTS names the quest its script starts besides the move).
	Quest DangerousMinds()
	{
		auto quest = Started({ 10, 300 });
		quest.story = true;
		return quest;
	}

	// Kellogg's memory, as the game has it: Dangerous Minds' way in (160 the lounger sat in, 170, 200 its scene, 300 the
	// lounger, whose script sets MQ203 10: StageRules::SOLO), then 310 (MQ203 20's script sets it); MQ203, which shows no
	// objective at any stage (its 10 into the memory, 100 and 20 its start, the memories' 120 to 920, 1000 the way out, whose
	// script sets MQ204 10, and 1100, which stops it); MQ204, whose first objective shows at 15 (10 Amari's wake-up scene, 5
	// its end, whose script sets MQ203 1100).
	void GiveMemory(Client& a_player)
	{
		auto minds = Started({ 10, 155, 160, 170, 200, 300, 310 });
		minds.story = true;
		minds.starts = { { 300, { MQ203, 10 } } };
		a_player.GiveQuest(MQ202, std::move(minds));
		Quest memory;
		memory.stages = { 10, 20, 100, 120, 140, 200, 220, 300, 320, 900, 920, 1000, 1100 };
		memory.quiet = memory.stages;
		memory.story = true;
		memory.starts = { { 20, { MQ202, 310 } }, { 1000, { MQ204, 10 } } };
		memory.stops = { 1100 };
		a_player.GiveQuest(MQ203, std::move(memory));
		Quest after;
		after.stages = { 5, 10, 15 };
		after.quiet = { 5, 10 };
		after.story = true;
		after.starts = { { 5, { MQ203, 1100 } } };
		a_player.GiveQuest(MQ204, std::move(after));
	}

	// The memory as its player plays it: the lounger (Dangerous Minds' way in, whose 300 sets MQ203 10), MQ203's start (its
	// 10's script sets 100, then 20 seconds later) and the memories, up to its way out. With a session, its time goes by
	// between them, as in the game.
	void GoIntoMemory(Client& a_player, Session* a_session = nullptr)
	{
		Reach(a_player, MQ202, { 160, 170, 200, 300 });
		if (a_session) {
			a_session->PlayFor(1s);
		}
		a_player.Stage(MQ203, 100);
		if (a_session) {
			a_session->PlayFor(4s);
		}
		Reach(a_player, MQ203, { 20, 120, 140, 200, 220, 900, 920 });
	}

	// Nick's talk after the memory, not started: the lounger's script starts it in the game that runs that script. Its
	// recruit stage is each player's own and isn't modelled.
	Quest NicksTalk()
	{
		Quest quest;
		quest.stages = { 95, 100 };
		quest.safe = true;
		return quest;
	}
}

// ---- progress in both directions ------------------------------------------------------------------

TEST("sim quests: a side quest the host moves on moves on in the friend's game stage by stage, the friend's progress reaches the host, and the achievement fires in both")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	GiveQuests({ &host, &bob });
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	Settled(s);

	host.Stage(SIDE, 10);
	host.Stage(SIDE, 20);
	s.PlayFor(5s);
	CHECK((Done(bob, SIDE) == Stages{ 10, 20 }));
	CHECK((Order(bob, SIDE) == std::vector<std::uint16_t>{ 10, 20 }));  // each stage's script ran, in order

	bob.Stage(SIDE, 30);  // the stage with the achievement, in the friend's game
	s.PlayFor(3s);
	CHECK((Done(host, SIDE) == Stages{ 10, 20, 30 }));
	CHECK(host.Quests().Achievements().contains(SIDE_ACHIEVEMENT));
	CHECK(bob.Quests().Achievements().contains(SIDE_ACHIEVEMENT));

	// Nothing is sent back to the one who did it: each reported only its own.
	CHECK(host.Quests().reported == 2);
	CHECK(bob.Quests().reported == 1);
	CHECK(bob.Quests().WaitingCount() == 0);
	CHECK(host.Quests().WaitingCount() == 0);
}

TEST("sim quests: a stage your game's script reaches straight after a friend's isn't sent back to them as yours, and your own step a few seconds later is")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	GiveQuests({ &host, &bob });
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	Settled(s);

	host.Stage(SIDE2, 5);
	s.PlayFor(1s);
	REQUIRE(Done(bob, SIDE2).contains(5));
	host.Stage(SIDE2, 10);  // 5's script moving the quest on, in the host's game and in the friend's
	bob.Stage(SIDE2, 10);
	s.PlayFor(3s);
	CHECK(bob.Quests().reported == 0);

	s.PlayFor(1s);
	bob.Stage(SIDE2, 20);  // the friend's own doing
	s.PlayFor(2s);
	CHECK(Done(host, SIDE2).contains(20));
	CHECK(bob.Quests().reported == 1);
}

TEST("sim quests: with a shared story, Sanctuary moves on and ends in both games whoever plays it, and its achievement fires in each")
{
	Session s{ SharedStory() };
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	GiveQuests({ &host, &bob });
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	Settled(s);

	Reach(host, MIN01, { 100, 200, 1000, 1500, 2000 });
	s.PlayFor(5s);
	CHECK((Done(bob, MIN01) == Stages{ 100, 200, 1000, 1500, 2000 }));
	CHECK(bob.Quests().Achievements().contains(SANCTUARY_ACHIEVEMENT));
	s.PlayFor(3s);  // a stage the friend's game reaches right after one set from the session is its script reacting, not news

	// The friend finishes it: the host's ends too.
	bob.Stage(MIN01, 2010);
	bob.Stage(MIN01, 2100);
	s.PlayFor(3s);
	CHECK(host.Quests().Of(MIN01).completed);
	CHECK(!host.Quests().Of(MIN01).running);
	CHECK(host.Quests().Achievements().contains(SANCTUARY_ACHIEVEMENT));
	CHECK(host.Quests().Skipped().empty());
	CHECK(bob.Quests().Skipped().empty());
}

TEST("sim quests: the Prydwen's arrival, a stage that shows no objective, reaches the others at once, whoever used the terminal, and a player who joins later")
{
	const auto give = [](Client& a_player) {
		Quest steel;
		steel.stages = { 5, 10 };
		steel.quiet = { 5 };
		steel.story = true;
		a_player.GiveQuest(BOS201, std::move(steel));
	};
	// By the friend, then by the host.
	for (const bool byFriend : { true, false }) {
		Session s{ SharedStory() };
		auto&   host = s.Host();
		auto&   bob = s.Player("Bob");
		auto&   carol = s.Player("Carol");
		give(host);
		give(bob);
		give(carol);
		REQUIRE(host.Join());
		REQUIRE(bob.Join());
		Settled(s);

		auto& user = byFriend ? bob : host;
		auto& other = byFriend ? host : bob;
		user.Stage(BOS201, 5);
		s.PlayFor(5s);
		CHECK(!user.Quests().Of(BOS201).started);  // no objective shown yet
		CHECK((Done(other, BOS201) == Stages{ 5 }));

		// The announcement goes on to 10 only for one who has met the Brotherhood: later, or never.
		s.PlayFor(60s);
		CHECK((Done(other, BOS201) == Stages{ 5 }));
		REQUIRE(carol.Join());
		s.PlayFor(20s);
		CHECK((Done(carol, BOS201) == Stages{ 5 }));
		user.Stage(BOS201, 10);
		s.PlayFor(5s);
		CHECK((Done(other, BOS201) == Stages{ 5, 10 }));
	}
}

TEST("sim quests: who says yes to Preston before they have talked to Sturges makes the others Minutemen too, though Sanctuary has shown no objective yet")
{
	const auto give = [](Client& a_player) {
		auto quest = NotStarted({ 20, 100, 220, 225, 230, 250, 1000, 2000 });
		quest.quiet = { 20, 100, 220, 225, 230, 250, 2000 };  // only 1000 shows one
		quest.awards = { { 2000, SANCTUARY_ACHIEVEMENT } };
		a_player.GiveQuest(MIN01, std::move(quest));
	};
	// By the friend, then by the host.
	for (const bool byFriend : { true, false }) {
		Session s{ SharedStory() };
		auto&   host = s.Host();
		auto&   bob = s.Player("Bob");
		give(host);
		give(bob);
		REQUIRE(host.Join());
		REQUIRE(bob.Join());
		Settled(s);

		auto& user = byFriend ? bob : host;
		auto& other = byFriend ? host : bob;
		for (const std::uint16_t stage : Stages{ 20, 100, 220, 225, 230, 2000 }) {
			user.Stage(MIN01, stage);
			s.PlayFor(70s);  // longer than what is kept of a quest not started (StageLog::Unstarted)
		}
		CHECK(!user.Quests().Of(MIN01).started);
		CHECK((Done(other, MIN01) == Stages{ 20, 100, 220, 225, 230, 2000 }));
		CHECK(other.Quests().Achievements().contains(SANCTUARY_ACHIEVEMENT));

		// Sturges's talk later: nothing is told twice.
		user.Stage(MIN01, 250);
		user.Stage(MIN01, 1000);
		s.PlayFor(10s);
		CHECK((Order(other, MIN01) == std::vector<std::uint16_t>{ 20, 100, 220, 225, 230, 2000, 250, 1000 }));
	}
}

TEST("sim quests: Sanctuary's talk with Sturges starts The First Step, and a friend's game waits for that run before it runs the talk's stage")
{
	constexpr std::uint32_t FIRST_STEP = 0x0011B36E;  // MinRecruit00: each game would pick its own settlement and raiders for it
	const auto give = [](Client& a_player, bool a_comes) {
		auto talk = NotStarted({ 20, 100, 220, 225, 230 });
		talk.quiet = { 20, 100, 220, 225, 230 };
		talk.starts = { { 220, { FIRST_STEP, 50 } } };
		a_player.GiveQuest(MIN01, std::move(talk));
		auto job = NotStarted({ 50, 100, 500 });
		job.running = false;
		job.safe = !a_comes;  // (the model has no runs: its stages stand for the run, and a quest the session doesn't share for one that never comes)
		a_player.GiveQuest(FIRST_STEP, std::move(job));
	};
	for (const bool comes : { true, false }) {
		Session s{ SharedStory() };
		auto&   host = s.Host();
		auto&   bob = s.Player("Bob");
		give(host, comes);
		give(bob, comes);
		REQUIRE(host.Join());
		REQUIRE(bob.Join());
		Settled(s);
		for (const std::uint16_t stage : Stages{ 20, 100, 220, 230 }) {
			host.Stage(MIN01, stage);
		}
		s.PlayFor(5s);
		const auto& history = bob.Quests().History();
		const auto  talk = std::ranges::find(history, std::pair<std::uint32_t, std::uint16_t>{ MIN01, 220 });
		const auto  job = std::ranges::find(history, std::pair<std::uint32_t, std::uint16_t>{ FIRST_STEP, 50 });
		if (comes) {
			REQUIRE(talk != history.end());
			CHECK(job < talk);  // the other player's run first, so the talk's script starts none
		} else {
			CHECK(talk == history.end());  // waited for
			CHECK(job == history.end());
			s.PlayFor(10s);
		}
		CHECK((Done(bob, MIN01) == Stages{ 20, 100, 220, 230 }));
		CHECK(bob.Quests().Has(FIRST_STEP, 50));
	}
}

TEST("sim quests: with each player's own story, a friend finishing Sanctuary moves the side quest on in your game but doesn't make you a Minuteman or end yours")
{
	Session s;  // sStory = own
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	GiveQuests({ &host, &bob });
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	Settled(s);

	Reach(bob, MIN01, { 100, 1000, 1500, 2000, 2010, 2100 });
	s.PlayFor(6s);
	CHECK((Done(host, MIN01) == Stages{ 100, 1000 }));
	CHECK(host.Quests().Of(MIN01).running);  // 2100 would have stopped it unfinished
	CHECK(!host.Quests().Of(MIN01).completed);
	CHECK(!host.Quests().Achievements().contains(SANCTUARY_ACHIEVEMENT));
	CHECK((host.Quests().Skipped() == History{ { MIN01, 1500 }, { MIN01, 2000 }, { MIN01, 2010 }, { MIN01, 2100 } }));
	CHECK(host.Quests().WaitingCount() == 0);  // skipped, not left waiting
}

TEST("sim quests: a friend's teleport into the Institute takes you along when you stand with them, after a warning when you don't, and you get your controls back in the Institute")
{
	Session s{ SharedStory() };
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	auto&   carol = s.Player("Carol");
	GiveQuests({ &host, &bob, &carol });
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	REQUIRE(carol.Join());
	host.Move(1000.0f, 1000.0f);
	bob.Move(1200.0f, 1000.0f);
	carol.Move(50000.0f, 1000.0f);  // across the map
	Settled(s);

	Reach(bob, MQ206, { 500, 1000, 1050, 1200 });
	CHECK(bob.Quests().Controls());  // his own game gave them back at 1200
	s.PlayFor(1s);
	CHECK(host.Quests().Has(MQ206, 500));
	CHECK(!host.Quests().Controls());  // at the teleporter
	s.PlayFor(15s);
	CHECK((Order(host, MQ206) == std::vector<std::uint16_t>{ 500, 1000, 1050, 1200 }));
	CHECK(host.Quests().Controls());
	CHECK(host.Quests().moved == 2);  // 500 and the teleporter itself
	CHECK(host.Quests().released == 0);
	CHECK(host.Quests().Achievements().contains(INSTITUTE_ACHIEVEMENT));
	CHECK(!host.Quests().Locked());
	CHECK(host.Quests().Notices().empty());  // no warning: it happened beside them

	// Carol, far away, is offered to go with Bob first; she stays where she is, so once the offer runs out she is
	// warned and taken along 10 s later: nothing else starts the Institute.
	s.PlayFor(10s);
	REQUIRE(carol.Quests().Notices().size() == 1);
	CHECK(carol.Quests().Notices()[0].starts_with("Going into"));
	CHECK(!carol.Quests().Has(MQ206, 500));
	s.PlayFor(StageRules::OFFER_FOR);
	REQUIRE(carol.Quests().Notices().size() == 2);
	CHECK(carol.Quests().Notices()[1].starts_with("Catching up with your friends' story in 10 s"));
	s.PlayFor(15s);
	CHECK((Order(carol, MQ206) == std::vector<std::uint16_t>{ 500, 1000, 1050, 1200 }));
	CHECK(carol.Quests().followed == 0);
	CHECK(carol.Quests().Controls());
	CHECK(carol.Quests().Achievements().contains(INSTITUTE_ACHIEVEMENT));
}

TEST("sim quests: a friend far away when a stage moves them is offered to go with them; coming over sets it beside them, and their next steps follow")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	GiveQuests({ &host, &bob });
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	host.Move(1000.0f, 1000.0f);
	bob.Move(50000.0f, 1000.0f);  // across the map
	Settled(s);

	host.Stage(MS17, 150);  // moves the host (MS17's 150)
	host.Stage(MS17, 315);  // a step after it, which moves nobody
	host.Stage(SIDE, 10);   // another quest's step
	s.PlayFor(3s);
	REQUIRE(bob.Quests().Notices().size() == 1);
	CHECK(bob.Quests().Notices()[0].starts_with("Going into"));
	CHECK(!bob.Quests().Has(MS17, 150));
	CHECK(!bob.Quests().Has(MS17, 315));  // the quest waits for the offer
	CHECK(bob.Quests().Has(SIDE, 10));    // other quests go on
	CHECK(bob.Quests().moved == 0);

	// Past the live window, still within the offer: Bob takes the teleport key and lands beside the host.
	s.PlayFor(40s);
	CHECK(!bob.Quests().Has(MS17, 150));
	bob.Move(1100.0f, 1000.0f);
	s.PlayFor(5s);
	CHECK(bob.Quests().Has(MS17, 150));  // moved along with the host, as if he had been there
	CHECK(bob.Quests().moved == 1);
	CHECK(bob.Quests().followed == 1);
	s.PlayFor(5s);
	CHECK(bob.Quests().Has(MS17, 315));
	CHECK(bob.Quests().Skipped().empty());
	CHECK(bob.Quests().Notices().size() == 1);  // no warning, no second offer
	CHECK(bob.Quests().WaitingCount() == 0);

	// A friend who joins later catches up on the same stage: never offered (it is no longer live), skipped.
	auto& carol = s.Player("Carol");
	carol.GiveQuest(MS17, Started({ 0, 150, 175, 315, 331, 450 }));
	REQUIRE(carol.Join());
	carol.Move(90000.0f, 1000.0f);
	s.PlayFor(10s);
	CHECK(carol.Quests().Notices().empty());
	CHECK((carol.Quests().Skipped() == History{ { MS17, 150 } }));
	CHECK(carol.Quests().Has(MS17, 315));
}

namespace
{
	std::size_t SetAt(const Client& a_player, std::uint32_t a_quest, std::uint16_t a_stage)
	{
		const auto& history = a_player.Quests().History();
		const auto  it = std::ranges::find(history, std::pair{ a_quest, a_stage });
		return it == history.end() ? history.size() : static_cast<std::size_t>(it - history.begin());
	}
}

TEST("sim quests: a far friend's offered bridge (the Institute teleporter) holds back what came after it, as its warning did; taken up, the bridge comes first")
{
	Session s{ SharedStory() };
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	GiveQuests({ &host, &bob });
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	host.Move(1000.0f, 1000.0f);
	bob.Move(50000.0f, 1000.0f);  // across the map
	Settled(s);

	Reach(host, MQ206, { 500, 1000, 1050, 1200 });
	s.PlayFor(1s);         // (a poll reports its stages quest by quest: what came later comes in a later one)
	host.Stage(SIDE, 10);  // a step after the bridge, of another quest (as the MQ207 that MQ206's teleporter starts)
	s.PlayFor(3s);
	REQUIRE(bob.Quests().Notices().size() == 1);
	CHECK(bob.Quests().Notices()[0].starts_with("Going into"));
	CHECK(!bob.Quests().Has(MQ206, 500));
	CHECK(!bob.Quests().Has(SIDE, 10));  // held behind the offered bridge, not set first
	s.PlayFor(40s);
	CHECK(!bob.Quests().Has(SIDE, 10));

	bob.Move(1100.0f, 1000.0f);  // the teleport key: beside the host
	s.PlayFor(60s);  // the teleporter (1000) runs on 40 s before what came after it goes
	CHECK((Order(bob, MQ206) == std::vector<std::uint16_t>{ 500, 1000, 1050, 1200 }));
	CHECK(bob.Quests().followed == 1);
	CHECK(bob.Quests().Has(SIDE, 10));
	CHECK(SetAt(bob, MQ206, 1000) < SetAt(bob, SIDE, 10));  // the teleporter before what came after it
	CHECK(bob.Quests().Controls());
	CHECK(bob.Quests().Skipped().empty());
}

TEST("sim quests: a far friend's offered bridge, not taken up, still comes before what came after it; an offered stage that is no bridge lets other quests go on")
{
	Session s{ SharedStory() };
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	GiveQuests({ &host, &bob });
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	host.Move(1000.0f, 1000.0f);
	bob.Move(50000.0f, 1000.0f);
	Settled(s);

	// No bridge (MS17's 150): only its own quest waits for the offer.
	host.Stage(MS17, 150);
	host.Stage(SIDE, 10);
	s.PlayFor(3s);
	REQUIRE(bob.Quests().Notices().size() == 1);
	CHECK(!bob.Quests().Has(MS17, 150));
	CHECK(bob.Quests().Has(SIDE, 10));  // set while the offer is open
	s.PlayFor(StageRules::OFFER_FOR);
	CHECK((bob.Quests().Skipped() == History{ { MS17, 150 } }));

	// A bridge (MQ206's): what came after it waits through the offer and the warning, and comes after the teleporter.
	Reach(host, MQ206, { 500, 1000, 1050, 1200 });
	s.PlayFor(1s);
	host.Stage(SIDE, 20);
	s.PlayFor(StageRules::OFFER_FOR - 5s);
	CHECK(!bob.Quests().Has(MQ206, 500));
	CHECK(!bob.Quests().Has(SIDE, 20));
	s.PlayFor(70s);
	CHECK((Order(bob, MQ206) == std::vector<std::uint16_t>{ 500, 1000, 1050, 1200 }));
	CHECK(bob.Quests().Has(SIDE, 20));
	CHECK(SetAt(bob, MQ206, 1000) < SetAt(bob, SIDE, 20));
	CHECK(bob.Quests().followed == 0);
	CHECK(bob.Quests().Controls());
}

TEST("sim quests: a loading screen doesn't eat a follow offer's time")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	GiveQuests({ &host, &bob });
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	host.Move(1000.0f, 1000.0f);
	bob.Move(50000.0f, 1000.0f);
	Settled(s);

	host.Stage(MS17, 150);
	s.PlayFor(3s);
	REQUIRE(bob.Quests().Notices().size() == 1);
	s.PlayFor(60s);
	bob.Quests().loading = true;  // a long load: the queue is paused
	s.PlayFor(60s);
	bob.Quests().loading = false;
	s.PlayFor(10s);  // about 73 s of the offer's 90 counted
	CHECK(!bob.Quests().Has(MS17, 150));
	CHECK(bob.Quests().Skipped().empty());
	bob.Move(1100.0f, 1000.0f);
	s.PlayFor(5s);
	CHECK(bob.Quests().Has(MS17, 150));
	CHECK(bob.Quests().followed == 1);
}

TEST("sim quests: a friend's stage that turns a faction on the player (the robot shops' DN049) reaches you beside them and far away alike (the hold is HostileHold's, past the sim), and their payment never")
{
	constexpr std::uint32_t DN049 = 0x0004542B;  // shared for its outcome: 120 makes Madden's champion hostile, 711 pays pre-war money
	Session s{ SharedStory() };
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	auto&   carol = s.Player("Carol");
	for (const auto player : { &host, &bob, &carol }) {
		auto quest = Started({ 10, 120, 711 });
		quest.story = true;  // shared with the story, as QuestSync shares SAFE
		player->GiveQuest(DN049, std::move(quest));
	}
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	REQUIRE(carol.Join());
	host.Move(1000.0f, 1000.0f);
	bob.Move(1200.0f, 1000.0f);
	carol.Move(50000.0f, 1000.0f);  // across the map
	Settled(s);

	bob.Stage(DN049, 120);
	s.PlayFor(1s);
	CHECK(host.Quests().Has(DN049, 120));  // beside Bob: the champion turns on them both at once
	CHECK(host.Quests().Notices().empty());
	// Carol, far away, gets it too: no RULES row (it is StageRules::HOSTILE's: in the game it waits while any of Madden's
	// faction is near her, which the sim has no actors for), no offer, no warning, never skipped.
	s.PlayFor(11s);
	CHECK(carol.Quests().Has(DN049, 120));
	CHECK(carol.Quests().Notices().empty());
	CHECK(carol.Quests().Skipped().empty());

	bob.Stage(DN049, 711);  // Bob is paid
	s.PlayFor(12s);
	CHECK(!host.Quests().Has(DN049, 711));
	CHECK(!carol.Quests().Has(DN049, 711));
	CHECK((host.Quests().Skipped() == History{ { DN049, 711 } }));
	CHECK((carol.Quests().Skipped() == History{ { DN049, 711 } }));
}

// ---- the developers' quickstarts ----------------------------------------------------------------------

namespace
{
	constexpr std::uint32_t DN084 = 0x0006D646;           // Mass Fusion: its 1 to 9 are the developers' quickstarts, each of which runs a faction's kick-out
	constexpr std::uint32_t INST307FIGHT = 0x00174029;    // the airport battle: its 0 to 8 are
	constexpr std::uint32_t INSTMASSFUSION = 0x0015BD39;  // the Institute's side of Mass Fusion: its 30 is the Brotherhood's kick-out (it sets BoSKickOut 20)
	constexpr std::uint32_t BOSKICKOUT = 0x0016FF04;      // the Brotherhood's kick-out: its 20 and its 30
	constexpr std::uint32_t BOS303 = 0x000FDC8C;          // the Brotherhood's side of Mass Fusion: its 0 to 3 are quickstarts too; its 30 makes the Institute the player's enemy
	constexpr std::uint32_t INSTKICKOUT = 0x0016D036;     // the Institute's kick-out: its 10 and 20

	// Mass Fusion, the airport battle and the quests their quickstarts reach, shared with the story, with the scripts
	// that set another quest's stage on the way; a_done: the stages done in this game already.
	void GiveQuickstartQuests(Client& a_player, const std::map<std::uint32_t, Stages>& a_done = {})
	{
		const auto give = [&](std::uint32_t a_id, Quest a_quest) {
			a_quest.story = true;
			if (const auto done = a_done.find(a_id); done != a_done.end()) {
				for (const auto stage : done->second) {
					a_quest.done.insert(stage);
					a_quest.current = (std::max)(a_quest.current, stage);
				}
			}
			a_player.GiveQuest(a_id, std::move(a_quest));
		};
		give(DN084, Started({ 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 50 }));  // 11 and 12: the side taken, the Brotherhood's or the Institute's
		auto battle = Started({ 1, 2, 3, 4, 5, 6, 7, 8, 15 });
		battle.starts = { { 2, { INST307FIGHT, 1 } }, { 1, { BOSKICKOUT, 20 } } };  // its 2 to 8 all go through its 1, which runs the kick-out
		give(INST307FIGHT, std::move(battle));
		auto institute = Started({ 5, 10, 30, 40, 50 });
		institute.starts = { { 30, { BOSKICKOUT, 20 } } };
		give(INSTMASSFUSION, std::move(institute));
		give(BOSKICKOUT, Started({ 20, 30 }));
		auto brotherhood = Started({ 1, 2, 3, 30, 40, 200 });
		brotherhood.starts = { { 2, { DN084, 3 } } };  // its 2 goes through Mass Fusion's 3, a quickstart too
		give(BOS303, std::move(brotherhood));
		give(INSTKICKOUT, Started({ 10, 20, 100 }));
	}

	// A quickstart typed at this player's console, and the stages its script sets in that game (the quickstart reads done
	// first, as in the game).
	void Quickstart(Client& a_player, std::uint32_t a_quest, std::uint16_t a_stage, std::initializer_list<std::pair<std::uint32_t, std::uint16_t>> a_sets = {})
	{
		a_player.Stage(a_quest, a_stage);
		for (const auto& [quest, stage] : a_sets) {
			a_player.Stage(quest, stage);
		}
	}

	// Nothing of a quickstart reached this game: nothing set, dropped, skipped, kept waiting or shown.
	void CheckUntouched(const Client& a_player)
	{
		for (const auto quest : { DN084, INST307FIGHT, INSTMASSFUSION, BOSKICKOUT, BOS303, INSTKICKOUT }) {
			CHECK(Done(a_player, quest).empty());
		}
		CHECK(a_player.Quests().debugDropped == 0);
		CHECK(a_player.Quests().Skipped().empty());
		CHECK(a_player.Quests().WaitingCount() == 0);
		CHECK(a_player.Quests().Notices().empty());
	}

	// Of a quickstart, only Mass Fusion's side markers reached this game (its 11, its 12 or both): no kick-out, no other
	// quest's stage, nothing dropped, skipped, kept waiting or shown.
	void CheckOnlySide(const Client& a_player)
	{
		for (const auto stage : Done(a_player, DN084)) {
			CHECK((stage == 11 || stage == 12));
		}
		for (const auto quest : { INST307FIGHT, INSTMASSFUSION, BOSKICKOUT, BOS303, INSTKICKOUT }) {
			CHECK(Done(a_player, quest).empty());
		}
		CHECK(a_player.Quests().debugDropped == 0);
		CHECK(a_player.Quests().Skipped().empty());
		CHECK(a_player.Quests().WaitingCount() == 0);
		CHECK(a_player.Quests().Notices().empty());
	}
}

TEST("sim quests: a developer's quickstart set at a player's console is never sent, with the host's progress or live; a stage play sets after it is")
{
	Session s{ SharedStory() };
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	// Before hosting, the host jumped into Mass Fusion with a quickstart at the console (its 2) and played on to its 50.
	GiveQuickstartQuests(host, { { DN084, { 2, 50 } } });
	GiveQuickstartQuests(bob);
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	s.PlayFor(10s);
	CHECK(host.Quests().baselined == 1);  // its 50; not the quickstart
	CHECK((Done(bob, DN084) == Stages{ 50 }));

	// In the session the host sets more of them at the console, and plays a stage.
	host.Stage(DN084, 4);
	host.Stage(INST307FIGHT, 5);
	host.Stage(INST307FIGHT, 15);
	s.PlayFor(10s);
	CHECK(host.Quests().reported == 1);  // the battle's 15
	CHECK((Done(bob, DN084) == Stages{ 50 }));
	CHECK((Done(bob, INST307FIGHT) == Stages{ 15 }));
	// Nothing of them ever left the host's game: Bob's has nothing to drop, skip or keep waiting.
	CHECK(bob.Quests().debugDropped == 0);
	CHECK(bob.Quests().Skipped().empty());
	CHECK(bob.Quests().WaitingCount() == 0);
	CHECK(bob.Quests().Notices().empty());
	// The host's own game keeps what its console set.
	CHECK((Done(host, DN084) == Stages{ 2, 4, 50 }));
	CHECK((Done(host, INST307FIGHT) == Stages{ 5, 15 }));
}

TEST("sim quests: the stages a quickstart's script sets in the game whose console set it (the kick-outs of Mass Fusion's 2 and 1 and of the airport battle's 2) are never sent, from the host or a friend, live or to a later joiner; the side it took (Mass Fusion's 11 or 12) and what is played on from there are")
{
	Session s{ SharedStory() };
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	auto&   carol = s.Player("Carol");
	auto&   dave = s.Player("Dave");
	for (const auto player : { &host, &bob, &carol, &dave }) {
		GiveQuickstartQuests(*player);
	}
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	REQUIRE(carol.Join());
	Settled(s);

	// The host types Mass Fusion's 2: its script sets Mass Fusion's 10 and 12, the Institute's quest up to its 30 (the
	// Brotherhood's kick-out, which sets BoSKickOut 20) and 40, and BoSKickOut 30.
	Quickstart(host, DN084, 2, { { DN084, 10 }, { DN084, 12 }, { INSTMASSFUSION, 5 }, { INSTMASSFUSION, 10 }, { INSTMASSFUSION, 30 }, { BOSKICKOUT, 30 }, { INSTMASSFUSION, 40 } });
	s.PlayFor(10s);
	CHECK((Done(host, INSTMASSFUSION) == Stages{ 5, 10, 30, 40 }));
	CHECK((Done(host, BOSKICKOUT) == Stages{ 20, 30 }));
	CHECK(host.Quests().reported == 1);       // Mass Fusion's 12, the side it took: the quest's later stages choose by it
	CHECK(host.Quests().quickstartSet == 7);  // all the others, and BoSKickOut 20
	for (const auto player : { &bob, &carol }) {
		CHECK((Done(*player, DN084) == Stages{ 12 }));
		CheckOnlySide(*player);
	}

	// Bob types Mass Fusion's 1: its script sets the Brotherhood's side (its 11) and BoS303 30, which makes the Institute
	// his enemy. Only the side is sent, and the games that took the Institute's already are past it: it stands there.
	Quickstart(bob, DN084, 1, { { DN084, 10 }, { DN084, 11 }, { BOS303, 30 } });
	s.PlayFor(10s);
	CHECK(bob.Quests().reported == 1);
	CHECK(bob.Quests().quickstartSet == 2);
	CHECK(Done(host, BOS303).empty());
	CHECK((Done(host, DN084) == Stages{ 2, 10, 12 }));
	CHECK((Done(carol, DN084) == Stages{ 12 }));
	CheckOnlySide(carol);

	// Carol types the airport battle's 2: it sets the battle's 1 (a quickstart too), which sets BoSKickOut 20.
	Quickstart(carol, INST307FIGHT, 2);
	s.PlayFor(10s);
	CHECK((Done(carol, INST307FIGHT) == Stages{ 1, 2 }));
	CHECK((Done(carol, BOSKICKOUT) == Stages{ 20 }));
	CHECK(carol.Quests().reported == 0);
	CHECK(carol.Quests().quickstartSet == 1);  // BoSKickOut 20; the battle's 1 is a quickstart itself
	CHECK(Done(host, INST307FIGHT).empty());
	CHECK(Done(bob, INST307FIGHT).empty());
	CHECK(Done(bob, BOSKICKOUT).empty());  // not the host's two, not Carol's

	// Dave joins later: the session holds none of it but the sides.
	REQUIRE(dave.Join());
	s.PlayFor(10s);
	CHECK(Done(dave, DN084).contains(12));
	CheckOnlySide(dave);

	// The host plays on: the Institute's quest's 50 is no quickstart's of Mass Fusion's 2, and goes to everyone.
	host.Stage(INSTMASSFUSION, 50);
	s.PlayFor(10s);
	CHECK(host.Quests().reported == 2);  // and the side
	for (const auto player : { &bob, &carol, &dave }) {
		CHECK((Done(*player, INSTMASSFUSION) == Stages{ 50 }));
		CHECK(player->Quests().Skipped().empty());
		CHECK(player->Quests().WaitingCount() == 0);
	}
	// Still nothing of the host's kick-out anywhere else.
	CHECK(Done(bob, BOSKICKOUT).empty());
	CHECK(Done(dave, BOSKICKOUT).empty());
}

TEST("sim quests: a host whose save has a quickstart done reports neither it nor what its script set with its progress, on any later session; the side it took and what was played after it go")
{
	// Before hosting, the host typed Mass Fusion's 2 (as above) and played on to the Institute's quest's 50 and Mass Fusion's 50.
	const std::map<std::uint32_t, Stages> save{ { DN084, { 2, 10, 12, 50 } }, { INSTMASSFUSION, { 5, 10, 30, 40, 50 } }, { BOSKICKOUT, { 20, 30 } } };
	for (int session = 0; session < 2; ++session) {  // the progress is read again from the game each time it hosts
		Session s{ SharedStory() };
		auto&   host = s.Host();
		auto&   bob = s.Player("Bob");
		auto&   carol = s.Player("Carol");
		GiveQuickstartQuests(host, save);
		GiveQuickstartQuests(bob);
		GiveQuickstartQuests(carol);
		REQUIRE(host.Join());
		REQUIRE(bob.Join());
		s.PlayFor(10s);
		CHECK(host.Quests().baselined == 3);  // the side (Mass Fusion's 12) and the two 50s
		CHECK((Done(bob, DN084) == Stages{ 12, 50 }));
		CHECK((Done(bob, INSTMASSFUSION) == Stages{ 50 }));
		CHECK(Done(bob, BOSKICKOUT).empty());
		CHECK(bob.Quests().debugDropped == 0);
		CHECK(bob.Quests().WaitingCount() == 0);
		CHECK(bob.Quests().Notices().empty());

		REQUIRE(carol.Join());
		s.PlayFor(10s);
		CHECK((Done(carol, DN084) == Stages{ 12, 50 }));
		CHECK((Done(carol, INSTMASSFUSION) == Stages{ 50 }));
		CHECK(Done(carol, BOSKICKOUT).empty());
		CHECK(carol.Quests().WaitingCount() == 0);
	}
}

TEST("sim quests: Mass Fusion's quickstart on the Brotherhood's side sends the side it took (its 11) and nothing else it set, live, to a later joiner and from a save; the stages played from there find it in every game")
{
	{
		Session s{ SharedStory() };
		auto&   host = s.Host();
		auto&   bob = s.Player("Bob");
		auto&   carol = s.Player("Carol");
		for (const auto player : { &host, &bob, &carol }) {
			GiveQuickstartQuests(*player);
		}
		REQUIRE(host.Join());
		REQUIRE(bob.Join());
		Settled(s);

		// The host types Mass Fusion's 1: its script sets Mass Fusion's 10 and 11 and BoS303 30 (the Institute's kick-out).
		Quickstart(host, DN084, 1, { { DN084, 10 }, { DN084, 11 }, { BOS303, 30 } });
		s.PlayFor(10s);
		CHECK(host.Quests().reported == 1);  // the side
		CHECK(host.Quests().quickstartSet == 2);
		CHECK((Done(bob, DN084) == Stages{ 11 }));
		CheckOnlySide(bob);

		REQUIRE(carol.Join());
		s.PlayFor(10s);
		CHECK((Done(carol, DN084) == Stages{ 11 }));
		CheckOnlySide(carol);

		// Play goes on: Mass Fusion's 50 asks which side ("11, else if 12"), and every game has the answer.
		host.Stage(DN084, 50);
		s.PlayFor(10s);
		CHECK(host.Quests().reported == 2);
		for (const auto player : { &bob, &carol }) {
			CHECK((Done(*player, DN084) == Stages{ 11, 50 }));
			CHECK(Done(*player, BOS303).empty());
			CHECK(player->Quests().Skipped().empty());
			CHECK(player->Quests().WaitingCount() == 0);
		}
	}
	{
		// The same from a save: the host typed it before hosting and played on to Mass Fusion's 50.
		Session s{ SharedStory() };
		auto&   host = s.Host();
		auto&   bob = s.Player("Bob");
		GiveQuickstartQuests(host, { { DN084, { 1, 10, 11, 50 } }, { BOS303, { 30 } } });
		GiveQuickstartQuests(bob);
		REQUIRE(host.Join());
		REQUIRE(bob.Join());
		s.PlayFor(10s);
		CHECK(host.Quests().baselined == 2);  // the side and the 50
		CHECK((Done(bob, DN084) == Stages{ 11, 50 }));
		CHECK(Done(bob, BOS303).empty());
		CHECK(bob.Quests().debugDropped == 0);
		CHECK(bob.Quests().WaitingCount() == 0);
		CHECK(bob.Quests().Notices().empty());
	}
}

TEST("sim quests: the same kick-out stages reached in play, with no quickstart done in that game, are sent and reach the friends")
{
	Session s{ SharedStory() };
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	auto&   carol = s.Player("Carol");
	for (const auto player : { &host, &bob, &carol }) {
		GiveQuickstartQuests(*player);
	}
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	host.Move(1000.0f, 1000.0f);
	bob.Move(1200.0f, 1000.0f);
	Settled(s);

	// The host sides with the Institute in play: the Institute's quest's 30 (its script sets BoSKickOut 20), then BoSKickOut 30.
	Reach(host, INSTMASSFUSION, { 5, 10, 30 });
	host.Stage(BOSKICKOUT, 30);
	s.PlayFor(10s);
	CHECK(host.Quests().reported == 5);
	CHECK(host.Quests().quickstartSet == 0);
	CHECK((Done(bob, INSTMASSFUSION) == Stages{ 5, 10, 30 }));
	CHECK((Done(bob, BOSKICKOUT) == Stages{ 20, 30 }));

	// Bob reaches the Brotherhood's side's 30 in play.
	bob.Stage(BOS303, 30);
	s.PlayFor(10s);
	CHECK(bob.Quests().reported == 1);
	CHECK((Done(host, BOS303) == Stages{ 30 }));

	// A quickstart done in ANOTHER game changes nothing for this one: Carol typed the airport battle's 2 at home, joins,
	// and the host's kick-out stages reach her from the session all the same.
	Quickstart(carol, INST307FIGHT, 2);
	REQUIRE(carol.Join());
	s.PlayFor(15s);
	CHECK((Done(carol, BOSKICKOUT) == Stages{ 20, 30 }));
	CHECK((Done(carol, BOS303) == Stages{ 30 }));
	CHECK((Done(host, BOSKICKOUT) == Stages{ 20, 30 }));
	CHECK(Done(host, INST307FIGHT).empty());
}

TEST("sim quests: a quickstart an older version's game reports is refused by the server, never set in a friend's game, live or caught up; one a game is handed all the same is dropped there, and holds nothing up")
{
	Session s{ SharedStory() };
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	auto&   carol = s.Player("Carol");
	auto&   old = s.Player("Old");  // an older version's game: it reports the quickstarts its console sets
	for (const auto player : { &host, &bob, &carol }) {
		GiveQuickstartQuests(*player);
	}
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	Settled(s);

	REQUIRE(old.Join());
	old.Stage(DN084, 2);         // Mass Fusion on the Institute's path: the Brotherhood's kick-out
	old.Stage(INST307FIGHT, 8);  // the airport battle's front entrance: the same
	s.PlayFor(10s);
	for (const auto player : { &host, &bob }) {
		CHECK(Done(*player, DN084).empty());
		CHECK(Done(*player, INST307FIGHT).empty());
		CHECK(player->Quests().debugDropped == 0);  // the server took neither (StageAuthority), nor kept them for later
		CHECK(player->Quests().Skipped().empty());
		CHECK(player->Quests().WaitingCount() == 0);
		CHECK(player->Quests().Notices().empty());
	}

	// Handed them all the same (a server that passes every stage on, as one before StageAuthority did), a game drops
	// them: dropped, not kept for later.
	bob.Quests().Apply(Protocol::QuestStage{ DN084, 2, old.Id() }, true);
	bob.Quests().Apply(Protocol::QuestStage{ INST307FIGHT, 8, old.Id() }, true);
	s.PlayFor(5s);
	CHECK(Done(bob, DN084).empty());
	CHECK(Done(bob, INST307FIGHT).empty());
	CHECK(bob.Quests().debugDropped == 2);
	CHECK(bob.Quests().Skipped().empty());
	CHECK(bob.Quests().WaitingCount() == 0);

	// Play goes on past them: nothing waits behind a dropped quickstart.
	host.Stage(DN084, 10);
	s.PlayFor(5s);
	CHECK((Done(bob, DN084) == Stages{ 10 }));

	// Carol joins later: the session never held the old game's quickstarts.
	REQUIRE(carol.Join());
	s.PlayFor(10s);
	CHECK((Done(carol, DN084) == Stages{ 10 }));
	CHECK(Done(carol, INST307FIGHT).empty());
	CHECK(carol.Quests().debugDropped == 0);
	CHECK(carol.Quests().Skipped().empty());
	CHECK(carol.Quests().WaitingCount() == 0);
}

TEST("sim quests: the Brotherhood's side's quickstarts (BoS303's 0 to 3) and what their scripts set, the Institute's kick-out and Mass Fusion's 3 among it, are never sent, live or to a later joiner; a stage played after them is")
{
	Session s{ SharedStory() };
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	auto&   carol = s.Player("Carol");
	auto&   dave = s.Player("Dave");
	for (const auto player : { &host, &bob, &carol, &dave }) {
		GiveQuickstartQuests(*player);
	}
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	REQUIRE(carol.Join());
	Settled(s);

	// The host types BoS303's 2 ("Debug StartUp Interior"): its script sets Mass Fusion's 3 (a quickstart itself) and 10,
	// its own 30 and 40, the Institute's kick-out (InstKickOut 10 and 20) and the Institute's side up to its 50.
	Quickstart(host, BOS303, 2,
		{ { DN084, 10 }, { BOS303, 30 }, { BOS303, 40 }, { INSTKICKOUT, 10 }, { INSTKICKOUT, 20 }, { INSTMASSFUSION, 5 }, { INSTMASSFUSION, 10 }, { INSTMASSFUSION, 40 }, { INSTMASSFUSION, 50 } });
	s.PlayFor(10s);
	CHECK((Done(host, DN084) == Stages{ 3, 10 }));
	CHECK((Done(host, BOS303) == Stages{ 2, 30, 40 }));
	CHECK(host.Quests().reported == 0);
	CHECK(host.Quests().quickstartSet == 9);  // all of them; BoS303's 2 and Mass Fusion's 3 are quickstarts themselves
	CheckUntouched(bob);
	CheckUntouched(carol);

	// Bob types its 1 ("Debug StartUp Roof"): the same kick-out, with less of the quest done.
	Quickstart(bob, BOS303, 1, { { DN084, 10 }, { BOS303, 30 }, { INSTKICKOUT, 10 }, { INSTKICKOUT, 20 } });
	s.PlayFor(10s);
	CHECK(bob.Quests().reported == 0);
	CHECK(bob.Quests().quickstartSet == 4);
	CHECK((Done(host, BOS303) == Stages{ 2, 30, 40 }));  // nothing of Bob's
	CHECK((Done(host, INSTKICKOUT) == Stages{ 10, 20 }));
	CHECK(!bob.Quests().Has(DN084, 3));  // and nothing of the host's: no friend's save counts Mass Fusion's 3 as done
	CHECK(!bob.Quests().Has(BOS303, 2));
	CHECK(bob.Quests().debugDropped == 0);
	CheckUntouched(carol);

	// Dave joins later: the session holds none of it.
	REQUIRE(dave.Join());
	s.PlayFor(10s);
	CheckUntouched(dave);

	// The host plays the quest to its end: its 200 is no quickstart's, and goes to everyone.
	host.Stage(BOS303, 200);
	s.PlayFor(10s);
	CHECK(host.Quests().reported == 1);
	for (const auto player : { &bob, &carol, &dave }) {
		CHECK(player->Quests().Has(BOS303, 200));
		CHECK(!player->Quests().Has(DN084, 3));
		CHECK(!player->Quests().Has(BOS303, 2));
		CHECK(player->Quests().debugDropped == 0);
		CHECK(player->Quests().Skipped().empty());
		CHECK(player->Quests().WaitingCount() == 0);
	}
	CHECK((Done(carol, BOS303) == Stages{ 200 }));
	CHECK((Done(dave, BOS303) == Stages{ 200 }));
	// Still nothing of the two kick-outs anywhere else: a friend whose game never ran one reports all of Mass Fusion as before.
	CHECK(Done(carol, INSTKICKOUT).empty());
	CHECK(Done(dave, INSTKICKOUT).empty());
	CHECK(Done(carol, DN084).empty());
	CHECK(Done(dave, INSTMASSFUSION).empty());
}

TEST("sim quests: a host whose save has BoS303's quickstart done reports neither it, Mass Fusion's 3 nor what they set with its progress, on any later session; what was played after it goes")
{
	// Before hosting, the host typed BoS303's 2 (as above) and played on to the quest's end and to Mass Fusion's 50.
	const std::map<std::uint32_t, Stages> save{ { BOS303, { 2, 30, 40, 200 } },
		{ DN084, { 3, 10, 50 } },
		{ INSTKICKOUT, { 10, 20 } },
		{ INSTMASSFUSION, { 5, 10, 40, 50 } } };
	for (int session = 0; session < 2; ++session) {  // the progress is read again from the game each time it hosts
		Session s{ SharedStory() };
		auto&   host = s.Host();
		auto&   bob = s.Player("Bob");
		auto&   carol = s.Player("Carol");
		GiveQuickstartQuests(host, save);
		GiveQuickstartQuests(bob);
		GiveQuickstartQuests(carol);
		REQUIRE(host.Join());
		REQUIRE(bob.Join());
		s.PlayFor(10s);
		CHECK(host.Quests().baselined == 2);  // BoS303's 200 and Mass Fusion's 50
		REQUIRE(carol.Join());
		s.PlayFor(10s);
		for (const auto player : { &bob, &carol }) {
			CHECK((Done(*player, BOS303) == Stages{ 200 }));
			CHECK((Done(*player, DN084) == Stages{ 50 }));
			CHECK(Done(*player, INSTKICKOUT).empty());
			CHECK(Done(*player, INSTMASSFUSION).empty());
			CHECK(player->Quests().debugDropped == 0);
			CHECK(player->Quests().Skipped().empty());
			CHECK(player->Quests().WaitingCount() == 0);
			CHECK(player->Quests().Notices().empty());
		}
	}
}

TEST("sim quests: BoS303's quickstarts from an older version's game are refused by the server and never set in a friend's, live or caught up, so no friend's game runs Mass Fusion's 3 for one; play goes on past them")
{
	Session s{ SharedStory() };
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	auto&   carol = s.Player("Carol");
	auto&   old = s.Player("Old");  // an older version's game: it reports the quickstarts its console sets
	for (const auto player : { &host, &bob, &carol }) {
		GiveQuickstartQuests(*player);
	}
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	Settled(s);

	REQUIRE(old.Join());
	old.Stage(BOS303, 2);  // in a friend's game its script would set Mass Fusion's 3 and run the Institute's kick-out
	old.Stage(BOS303, 1);
	s.PlayFor(10s);
	for (const auto player : { &host, &bob }) {
		CHECK(Done(*player, BOS303).empty());
		CHECK(Done(*player, DN084).empty());
		CHECK(Done(*player, INSTKICKOUT).empty());
		CHECK(player->Quests().debugDropped == 0);  // the server took neither (StageAuthority), nor kept them for later
		CHECK(player->Quests().Skipped().empty());
		CHECK(player->Quests().WaitingCount() == 0);
		CHECK(player->Quests().Notices().empty());
	}

	// Carol joins later: the session never held the old game's quickstarts.
	REQUIRE(carol.Join());
	s.PlayFor(10s);
	CHECK(Done(carol, BOS303).empty());
	CHECK(Done(carol, DN084).empty());
	CHECK(carol.Quests().debugDropped == 0);
	CHECK(carol.Quests().WaitingCount() == 0);

	// Handed them all the same (a server that passes every stage on), her game drops them too.
	carol.Quests().Apply(Protocol::QuestStage{ BOS303, 2, old.Id() }, true);
	carol.Quests().Apply(Protocol::QuestStage{ BOS303, 1, old.Id() }, true);
	s.PlayFor(5s);
	CHECK(Done(carol, BOS303).empty());
	CHECK(Done(carol, DN084).empty());
	CHECK(carol.Quests().debugDropped == 2);
	CHECK(carol.Quests().WaitingCount() == 0);

	// With no quickstart done in his own game, Bob's stages are play: all of them are reported.
	bob.Stage(BOS303, 30);
	bob.Stage(DN084, 10);
	s.PlayFor(10s);
	CHECK(bob.Quests().reported == 2);
	CHECK(bob.Quests().quickstartSet == 0);
	for (const auto player : { &host, &carol }) {
		CHECK((Done(*player, BOS303) == Stages{ 30 }));
		CHECK((Done(*player, DN084) == Stages{ 10 }));
	}
}

TEST("sim quests: a friend's stage that starts a quest whose start-up stage is a quickstart (the airport battle's 0, BoS303's 0) is set, not taken for the quickstart")
{
	Session s{ SharedStory() };
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	GiveQuickstartQuests(host);
	GiveQuickstartQuests(bob);
	// In Bob's game neither quest has started yet.
	for (const auto quest : { INST307FIGHT, BOS303 }) {
		auto fresh = bob.Quests().Of(quest);
		fresh.running = false;
		fresh.started = false;
		bob.GiveQuest(quest, std::move(fresh));
	}
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	Settled(s);

	host.Stage(INST307FIGHT, 15);
	Reach(host, BOS303, { 30, 40 });
	s.PlayFor(10s);
	CHECK(host.Quests().reported == 3);
	CHECK((Done(bob, INST307FIGHT) == Stages{ 15 }));
	CHECK((Done(bob, BOS303) == Stages{ 30, 40 }));
	CHECK(bob.Quests().Skipped().empty());
	CHECK(bob.Quests().debugDropped == 0);
	CHECK(bob.Quests().WaitingCount() == 0);
	// Both quests were started here by the friend's stages (the host's poll reports its quests in form-id order).
	CHECK((bob.Quests().started == std::vector<std::uint32_t>{ BOS303, INST307FIGHT }));
}

TEST("sim quests: a quest that a quickstart completes in the game whose console set it gets no \"completed\" line at the friends; the same quest completed in play does, from the player who did it")
{
	Session s{ SharedStory() };
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	auto&   carol = s.Player("Carol");
	for (const auto player : { &host, &bob, &carol }) {
		GiveQuickstartQuests(*player);
		auto steel = Started({ 150, 255 });
		steel.story = true;
		steel.finishes = { 255 };
		player->GiveQuest(BOS201, std::move(steel));
	}
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	REQUIRE(carol.Join());
	Settled(s);

	// The host types BoS303's 1: its script completes the Brotherhood's earlier quests on the way (Shadow of Steel's 150
	// and 255).
	Quickstart(host, BOS303, 1, { { BOS201, 150 }, { BOS201, 255 }, { BOS303, 30 } });
	s.PlayFor(15s);
	CHECK(host.Quests().Of(BOS201).completed);
	CHECK(host.Quests().quickstartSet == 3);
	CHECK(host.Quests().reported == 0);
	CHECK(host.Quests().completed == 0);  // no "completed" line left this game
	CHECK(bob.QuestsDone().empty());
	CHECK(carol.QuestsDone().empty());
	CHECK(Done(bob, BOS201).empty());
	CHECK(!bob.Quests().Of(BOS201).completed);

	// Carol, with no quickstart done in her game, completes it in play: the others are told that she did.
	Reach(carol, BOS201, { 150, 255 });
	s.PlayFor(15s);
	CHECK(carol.Quests().reported == 2);
	CHECK(carol.Quests().completed == 1);
	CHECK(bob.Quests().Of(BOS201).completed);  // by her stage: not his to tell
	CHECK(bob.Quests().completed == 0);
	CHECK(host.Quests().completed == 0);
	for (const auto player : { &host, &bob }) {
		REQUIRE(player->QuestsDone().size() == 1);
		CHECK(player->QuestsDone().front().quest == BOS201);
		CHECK(player->QuestsDone().front().playerId == carol.Id());
	}
	CHECK(carol.QuestsDone().empty());
}

// ---- catching up ------------------------------------------------------------------------------------

TEST("sim quests: a friend who joins late catches up on the session's stages in order, isn't moved by a step from the session, and gets the achievement")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	auto&   carol = s.Player("Carol");
	GiveQuests({ &host, &bob, &carol });
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	host.Move(0.0f, 0.0f);
	bob.Move(300.0f, 0.0f);
	Settled(s);

	Reach(host, SIDE, { 10, 20, 30, 40 });
	host.Stage(MS17, 150);  // moves the host: Bob stands with them and goes along
	host.Stage(MS17, 315);
	s.PlayFor(8s);
	bob.Stage(MS17, 331);
	s.PlayFor(3s);
	CHECK(bob.Quests().moved == 1);
	CHECK((Done(bob, MS17) == Stages{ 150, 315, 331 }));

	REQUIRE(carol.Join());
	s.PlayFor(20s);
	CHECK((Order(carol, SIDE) == std::vector<std::uint16_t>{ 10, 20, 30, 40 }));
	CHECK(carol.Quests().Achievements().contains(SIDE_ACHIEVEMENT));
	// The step that moved the host is caught up from the session, long after: not set, so Carol isn't
	// pulled across the map. The steps after it are.
	CHECK((Done(carol, MS17) == Stages{ 315, 331 }));
	CHECK((carol.Quests().Skipped() == History{ { MS17, 150 } }));
	CHECK(carol.Quests().moved == 0);
	CHECK(carol.Quests().caughtUp == 0);  // the quests were started in her game; nothing waited for them
	CHECK(carol.Quests().WaitingCount() == 0);
}

TEST("sim quests: a late joiner caught up past a mover that also starts a quest gets that quest started once, where the session doesn't share it: not one that ran there before, and not again on a rejoin")
{
	Session s{ SharedStory() };  // sQuests = story: Nick's talk is each player's own
	auto&   host = s.Host();
	auto&   carol = s.Player("Carol");
	auto&   dave = s.Player("Dave");
	for (const auto player : { &host, &carol, &dave }) {
		player->GiveQuest(MQ202, DangerousMinds());
		player->GiveQuest(NICK_TALK, NicksTalk());
	}
	auto over = NicksTalk();  // Dave had Nick's talk in his own game before
	over.done = { 95, 100 };
	over.current = 100;
	over.completed = true;
	dave.GiveQuest(NICK_TALK, over);
	REQUIRE(host.Join());
	Settled(s);

	Reach(host, MQ202, { 10, 300 });  // the lounger, in the host's game
	s.PlayFor(5s);
	CHECK(host.Quests().moved == 1);

	REQUIRE(carol.Join());
	REQUIRE(dave.Join());
	s.PlayFor(20s);
	// The lounger is not set in Carol's game (it would move her), and the quest its script starts besides the move is
	// started in its place: started only, no stage of it is made up.
	CHECK((Done(carol, MQ202) == Stages{ 10 }));
	CHECK((carol.Quests().Skipped() == History{ { MQ202, 300 } }));
	CHECK(carol.Quests().moved == 0);
	CHECK((carol.Quests().skipStarted == std::vector<std::uint32_t>{ NICK_TALK }));
	CHECK(carol.Quests().Of(NICK_TALK).running);
	CHECK(Done(carol, NICK_TALK).empty());
	// Dave's ran in his game before: left as it is.
	CHECK((dave.Quests().Skipped() == History{ { MQ202, 300 } }));
	CHECK(dave.Quests().skipStarted.empty());
	CHECK(!dave.Quests().Of(NICK_TALK).running);

	// The talk is Carol's own from there: what she does in it stays in her game.
	carol.Stage(NICK_TALK, 95);
	s.PlayFor(5s);
	CHECK((Done(carol, NICK_TALK) == Stages{ 95 }));
	CHECK(Done(host, NICK_TALK).empty());
	CHECK(!host.Quests().Of(NICK_TALK).running);

	// She leaves and joins again: the lounger comes with the session's stages again and is skipped again, and the
	// quest, which runs in her game now, is not started a second time.
	carol.Leave();
	s.PlayFor(2s);
	REQUIRE(carol.Join());
	s.PlayFor(20s);
	CHECK((carol.Quests().Skipped() == History{ { MQ202, 300 }, { MQ202, 300 } }));
	CHECK(carol.Quests().skipStarted.size() == 1);
	CHECK((Done(carol, NICK_TALK) == Stages{ 95 }));
}

TEST("sim quests: Kellogg's memory shows no objective, and its stages still reach a friend who isn't in it: the way out closes the memory's quest there, and the story after it goes on")
{
	Session s{ SharedStory() };
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	GiveMemory(host);
	GiveMemory(bob);
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	Settled(s);
	Reach(host, MQ202, { 10, 155 });
	s.PlayFor(5s);
	REQUIRE((Done(bob, MQ202) == Stages{ 10, 155 }));

	// The host lies on the lounger and goes through the memory. Its quest never shows an objective, yet it counts as
	// started in the host's game (StageRules::CHAIN_STARTS: the host's own lounger, MQ202 300, is done there), so its stages
	// are reported as they are done, not held as "done before it was started" and dropped.
	GoIntoMemory(host, &s);
	s.PlayFor(10s);
	CHECK(!host.Quests().Of(MQ203).started);
	CHECK(host.Quests().moved == 5);  // 160, 170, 200, 300 and MQ203 10: in the host's own game
	// Bob isn't pulled in: no stage of the way in is set in his game (SOLO), live, beside the host or not.
	CHECK(bob.Quests().moved == 0);
	for (const std::uint16_t stage : std::initializer_list<std::uint16_t>{ 160, 170, 200, 300 }) {
		CHECK(!bob.Quests().Has(MQ202, stage));
	}
	CHECK(!bob.Quests().Has(MQ203, 10));
	// Nor its 100 and 120 (SOLO, the memory's own): 100's voice-over scene sets 120, whose IntroDone puts the first memory's
	// paused look (PausedImod) on the screen, and only the memory's walk or its way out takes it off, neither of which runs in
	// his game. The memory's other stages reach him: its 20 starts it there for the session (what its script sets, MQ202
	// 310, came from the host's game as Dangerous Minds' own too).
	CHECK(!bob.Quests().Has(MQ203, 100));
	CHECK(!bob.Quests().Has(MQ203, 120));
	CHECK((bob.Quests().started == std::vector<std::uint32_t>{ MQ203 }));
	CHECK(bob.Quests().Of(MQ203).running);
	CHECK((Done(bob, MQ203) == Stages{ 20, 140, 200, 220, 900, 920 }));
	CHECK(bob.Quests().Has(MQ202, 310));

	// The host comes out (1000; its script sets MQ204 10, Amari's wake-up scene), and the scene ends (MQ204 5, whose script
	// stops the memory at its 1100).
	host.Stage(MQ203, 1000);
	s.PlayFor(5s);
	host.Stage(MQ204, 5);
	s.PlayFor(10s);
	CHECK(!host.Quests().Of(MQ203).running);
	CHECK(!host.Quests().Of(MQ203).completed);
	// In Bob's game the way out is skipped (it would sit him on the lounger) and closes the memory's quest instead: the door
	// (MQ202 160) and 1000 marked done without their scripts, the quest completed. Nothing moved him.
	CHECK(bob.Quests().closed == 1);
	CHECK(bob.Quests().Has(MQ203, 1000));
	CHECK(bob.Quests().Of(MQ203).completed);
	CHECK(bob.Quests().Has(MQ202, 160));
	CHECK(bob.Quests().moved == 0);
	// MQ204's 10 shows no objective either, and reaches him all the same (MQ204 counts as started in the host's game, which
	// went into the memory at MQ203 10). Its 5, which Amari's wake-up scene sets after 10, is set after it in his game too
	// (StageRules::SETS_AFTER), although MQ204 is past it there: its script runs (Virgil enabled in his game, MQ202's
	// objectives, MQ203 1100), and nothing moves him. Before, it was passed as behind 10 and his Virgil never enabled.
	CHECK((Order(bob, MQ204) == std::vector<std::uint16_t>{ 10, 5 }));
	CHECK(bob.Quests().Has(MQ203, 1100));
	CHECK(bob.Quests().moved == 0);
	CHECK(bob.Quests().Of(MQ203).completed);

	// The talk with Amari shows MQ204's first objective in the host's game, and goes on as any quest's.
	host.Stage(MQ204, 15);
	s.PlayFor(5s);
	CHECK(bob.Quests().Has(MQ204, 15));
	CHECK(bob.Quests().moved == 0);
}

TEST("sim quests: a friend's own copies of Kellogg's memory's scenes set its stages on their own clock, and none of them reaches the lounger player's game ahead of its walk")
{
	Session s{ SharedStory() };
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	GiveMemory(host);
	GiveMemory(bob);
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	Settled(s);
	Reach(host, MQ202, { 10, 155 });
	s.PlayFor(5s);
	REQUIRE((Done(bob, MQ202) == Stages{ 10, 155 }));
	const auto bobReported = bob.Quests().reported;

	// A rig run's order. The host lies on the lounger and its game sets MQ203 100 (StartQuest). It once started the quest in
	// Bob's game, and with it his own copy of Amari's voice-over scene, which set 120 (IntroDone) there 9 s later: the
	// first memory's paused look on his screen, for good. 100 and 120 are the memory's own now (SOLO): never set in his
	// game, the quest starts there at the host's 20.
	Reach(host, MQ202, { 160, 170, 200, 300 });
	s.PlayFor(1s);
	host.Stage(MQ203, 100);
	s.PlayFor(9s);
	CHECK(!bob.Quests().Has(MQ203, 100));
	CHECK(!bob.Quests().Of(MQ203).running);

	// The host's StartQuest sets 20 4 s after its 100: that starts the quest in Bob's game.
	host.Stage(MQ203, 20);
	s.PlayFor(5s);
	REQUIRE(bob.Quests().Has(MQ203, 20));
	CHECK(bob.Quests().Of(MQ203).running);

	// The host walks on to the third memory's exit (300), and Bob's game sets the next memory's 320 by itself some seconds
	// after the host's 300 came, past the 3 s in which a stage counts as a script's reaction.
	Reach(host, MQ203, { 120, 140, 200, 220, 300 });
	s.PlayFor(5s);
	REQUIRE(bob.Quests().Has(MQ203, 300));
	CHECK((Done(bob, MQ203) == Stages{ 20, 140, 200, 220, 300 }));
	s.PlayFor(4s);
	bob.Stage(MQ203, 320);
	s.PlayFor(10s);
	CHECK(!host.Quests().Has(MQ203, 320));
	// Every MQ203 stage set in the host's game is its own walk's, in its own order.
	CHECK((Order(host, MQ203) == std::vector<std::uint16_t>{ 10, 100, 20, 120, 140, 200, 220, 300 }));

	// The way out still reaches Bob, and closes the memory's quest there; MQ204 10 too.
	host.Stage(MQ203, 1000);
	s.PlayFor(5s);
	CHECK(bob.Quests().closed == 1);
	CHECK(bob.Quests().Of(MQ203).completed);
	REQUIRE(bob.Quests().Has(MQ204, 10));
	s.PlayFor(4s);
	// Bob's copy of Amari's wake-up scene ends ahead of the host's: his game sets MQ204 5 by itself (its script sets MQ203
	// 1100 there). Neither reaches the host, whose scene is still playing (SETS_AFTER would have taken that 5 there).
	bob.Stage(MQ204, 5);
	s.PlayFor(5s);
	CHECK(!host.Quests().Has(MQ204, 5));
	CHECK(!host.Quests().Has(MQ203, 1100));
	CHECK(host.Quests().Of(MQ203).running);
	// Nothing of the memory left Bob's game, its stages set here or held as done before the quest was started.
	CHECK(bob.Quests().reported == bobReported);
	CHECK(bob.Quests().othersMemory == 3);  // MQ203 320 and 1100, MQ204 5

	// The host's own scene ends; the story goes on in both games.
	host.Stage(MQ204, 5);
	s.PlayFor(5s);
	CHECK(host.Quests().Has(MQ203, 1100));
	CHECK(!host.Quests().Of(MQ203).running);
	// What follows the memory is each player's own play, Bob's too: his talk with Amari (MQ204 15) reaches the host.
	bob.Stage(MQ204, 15);
	s.PlayFor(5s);
	CHECK(host.Quests().Has(MQ204, 15));
	CHECK(bob.Quests().reported == bobReported + 1);
	CHECK(bob.Quests().moved == 0);
}

TEST("sim quests: the mirror image: a friend lies on the lounger and the host stays outside; the host's own copies of Kellogg's memory's scenes, a reload in the memory included, reach nobody, and the friend's walk and way out reach the host")
{
	Session s{ SharedStory() };
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	auto&   carol = s.Player("Carol");
	for (const auto player : { &host, &bob, &carol }) {
		GiveMemory(*player);
	}
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	REQUIRE(carol.Join());
	Settled(s);
	Reach(bob, MQ202, { 10, 155 });
	s.PlayFor(5s);
	REQUIRE((Done(host, MQ202) == Stages{ 10, 155 }));
	const auto hostReported = host.Quests().reported;

	// Bob lies on the lounger; his game sets MQ203 100, the memory's own (SOLO): set in neither the host's game nor Carol's,
	// so neither starts its own copy of Amari's voice-over scene, whose 120 would put the memory's paused look on their screen.
	Reach(bob, MQ202, { 160, 170, 200, 300 });
	s.PlayFor(1s);
	bob.Stage(MQ203, 100);
	s.PlayFor(9s);
	for (const auto player : { &host, &carol }) {
		CHECK(!player->Quests().Has(MQ203, 100));
		CHECK(!player->Quests().Of(MQ203).running);
	}
	// Nobody else was moved or pulled in: the lounger and MQ203 10 are Bob's only (SOLO).
	CHECK(host.Quests().moved == 0);
	CHECK(!host.Quests().Has(MQ202, 300));
	CHECK(!host.Quests().Has(MQ203, 10));

	// The host loads a save, still outside: its baseline is queued again (QueueBaseline), and carries no MQ203 stage (the
	// quest isn't started there: its way in isn't done, and it isn't completed).
	const auto baselinedBefore = host.Quests().baselined;
	host.LoadGame(host.SaveGame());
	s.PlayFor(10s);
	CHECK(host.Quests().baselined > baselinedBefore);
	CHECK((Order(bob, MQ203) == std::vector<std::uint16_t>{ 10, 100 }));
	CHECK(Order(carol, MQ203).empty());

	// The quest counts as started in the host's game only once a friend's stage starts it there. A copy's 220, done before
	// that, is held (as done before the quest was started), and when Bob's walk starts it there it
	// is let go and dropped as the memory's, not reported.
	const auto othersBefore = host.Quests().othersMemory;
	host.Stage(MQ203, 220);
	s.PlayFor(4s);
	CHECK(host.Quests().othersMemory == othersBefore);  // held, not yet judged
	Reach(bob, MQ203, { 20, 120, 140, 200, 220, 300 });
	s.PlayFor(8s);
	CHECK(host.Quests().othersMemory == othersBefore + 1);
	REQUIRE(host.Quests().Has(MQ203, 300));
	// Bob walked to the third memory's exit (300); the host's copy sets the next memory's 320 some seconds after it came.
	host.Stage(MQ203, 320);
	s.PlayFor(10s);
	// Bob's MQ203 is his own walk, in its own order; Carol has his walk and nothing of the host's copy.
	CHECK((Order(bob, MQ203) == std::vector<std::uint16_t>{ 10, 100, 20, 120, 140, 200, 220, 300 }));
	CHECK((Done(carol, MQ203) == Stages{ 20, 140, 200, 220, 300 }));

	// Bob's way out reaches the host and Carol, and closes the memory's quest in both games; MQ204 10 too. Nobody moved.
	Reach(bob, MQ203, { 900, 920, 1000 });
	s.PlayFor(5s);
	for (const auto player : { &host, &carol }) {
		CHECK(player->Quests().closed == 1);
		CHECK(player->Quests().Of(MQ203).completed);
		CHECK(player->Quests().Has(MQ202, 160));
		CHECK(player->Quests().moved == 0);
		REQUIRE(player->Quests().Has(MQ204, 10));
	}
	s.PlayFor(4s);
	// The host's copy of Amari's wake-up scene ends ahead of Bob's: its MQ204 5 (whose script sets MQ203 1100) stays in the
	// host's game. Bob, still in his scene, gets neither, and his memory's quest runs on.
	host.Stage(MQ204, 5);
	s.PlayFor(5s);
	CHECK(host.Quests().Has(MQ203, 1100));
	for (const auto player : { &bob, &carol }) {
		CHECK(!player->Quests().Has(MQ204, 5));
		CHECK(!player->Quests().Has(MQ203, 1100));
	}
	CHECK(bob.Quests().Of(MQ203).running);
	// Nothing of the memory left the host's game: MQ203 220, 320 and 1100, MQ204 5.
	CHECK(host.Quests().reported == hostReported);
	CHECK(host.Quests().othersMemory == 4);

	// Bob's scene ends: his 5 reaches Carol, whose scene hasn't ended, and is set after 10 there (StageRules::SETS_AFTER),
	// its script with it (MQ203 1100). In the host's game it is done already.
	bob.Stage(MQ204, 5);
	s.PlayFor(10s);
	CHECK(!bob.Quests().Of(MQ203).running);
	CHECK((Order(carol, MQ204) == std::vector<std::uint16_t>{ 10, 5 }));
	CHECK(carol.Quests().Has(MQ203, 1100));
	CHECK(carol.Quests().moved == 0);

	// What follows the memory is each player's own play, the host's too: its talk with Amari (MQ204 15) reaches both.
	host.Stage(MQ204, 15);
	s.PlayFor(5s);
	CHECK(bob.Quests().Has(MQ204, 15));
	CHECK(carol.Quests().Has(MQ204, 15));
	CHECK(host.Quests().reported == hostReported + 1);
	CHECK(host.Quests().moved == 0);
	CHECK(carol.Quests().moved == 0);
}

TEST("sim quests: a friend left in Kellogg's memory by an older version comes out at their next join: the host's baseline carries the memory's way out")
{
	Session s{ SharedStory() };
	auto&   host = s.Host();
	auto&   carol = s.Player("Carol");
	GiveMemory(host);
	GiveMemory(carol);
	// The host did the memory and came out: its quest stopped by 1100, not completed (the game never completes it), and
	// none of its objectives ever shown, as the save has it.
	Reach(host, MQ202, { 10, 155 });
	GoIntoMemory(host);
	host.Stage(MQ203, 1000);
	host.Stage(MQ204, 5);
	REQUIRE(!host.Quests().Of(MQ203).running);
	REQUIRE(!host.Quests().Of(MQ203).completed);
	REQUIRE(host.Quests().Has(MQ204, 10));
	// Carol's save: an older version pulled her into the memory with the host's lounger (Dangerous Minds' way in and MQ203
	// 10 done in her game), and she saved in it, the Pip-Boy and her controls taken.
	Reach(carol, MQ202, { 10, 155, 160, 170, 200, 300 });
	Reach(carol, MQ203, { 100, 20, 120, 140 });
	const auto movedBefore = carol.Quests().moved;

	// The host's baseline carries every stage of the memory's quest (counted as started there: MQ202 300 is done), the way
	// out among them; Carol, in the memory (its way in done in her game), has it set: brought out.
	REQUIRE(host.Join());
	s.PlayFor(6s);
	REQUIRE(carol.Join());
	s.PlayFor(20s);
	CHECK(carol.Quests().Has(MQ203, 1000));
	CHECK(carol.Quests().moved == movedBefore + 1);  // the way out: back onto the lounger, the controls given back
	CHECK(carol.Quests().closed == 0);
	// Her memory's stages after 140 are set before its way out, and the way out before its 1100 (the host's MQ204 5 set it
	// there; it comes as the memory's own stage, in the memory's order): a 1100 first would have stopped the quest with her
	// still in it.
	const auto order = Order(carol, MQ203);
	const auto out = std::ranges::find(order, std::uint16_t{ 1000 });
	const auto stop = std::ranges::find(order, std::uint16_t{ 1100 });
	CHECK(out != order.end());
	CHECK(stop != order.end());
	CHECK(out < stop);
	CHECK((Done(carol, MQ203) == Stages{ 10, 20, 100, 120, 140, 200, 220, 900, 920, 1000, 1100 }));
	// The way out's script set MQ204 10 in her game (Amari's wake-up scene, which in the game sets 5 as it ends); the
	// baseline's 10 is behind that, and its 5, which the scene sets after 10, is set after it (StageRules::SETS_AFTER):
	// her Virgil enabled even if her scene doesn't end. Only after her way out: the queue takes 1000 first.
	CHECK((Done(carol, MQ204) == Stages{ 5, 10 }));
	CHECK((Order(carol, MQ204) == std::vector<std::uint16_t>{ 10, 5 }));
	// MQ202's 7, MQ203's 11 and MQ204's 2. Neither MQ203 nor MQ204 (before 15) shows an objective: without CHAIN_STARTS,
	// only MQ202's went.
	CHECK(host.Quests().baselined == 20);
}

TEST("sim quests: where the session shares the quest a skipped mover starts (sQuests = safe), it is not started in the stage's place: its owner's stages start it")
{
	auto options = SharedStory();
	options.rules.quests = Protocol::QuestRule::kSafe;
	Session s{ options };
	auto&   host = s.Host();
	auto&   carol = s.Player("Carol");
	for (const auto player : { &host, &carol }) {
		player->GiveQuest(MQ202, DangerousMinds());
		player->GiveQuest(NICK_TALK, NicksTalk());
	}
	auto begun = NicksTalk();  // the host's, as the lounger's script leaves it (the sim's stages run no scripts): running
	begun.running = true;
	host.GiveQuest(NICK_TALK, begun);
	REQUIRE(host.Join());
	Settled(s);

	Reach(host, MQ202, { 10, 300 });
	s.PlayFor(5s);

	REQUIRE(carol.Join());
	s.PlayFor(20s);
	// The lounger is skipped as before, but Nick's talk is the session's here: nothing is started in the stage's place.
	CHECK((carol.Quests().Skipped() == History{ { MQ202, 300 } }));
	CHECK(carol.Quests().skipStarted.empty());
	CHECK(!carol.Quests().Of(NICK_TALK).running);

	// The host's own talk with Nick brings it: its first stage starts the quest in Carol's game, as any shared quest's.
	host.Stage(NICK_TALK, 95);
	s.PlayFor(10s);
	CHECK((carol.Quests().started == std::vector<std::uint32_t>{ NICK_TALK }));
	CHECK(carol.Quests().Of(NICK_TALK).running);
	CHECK((Done(carol, NICK_TALK) == Stages{ 95 }));
	CHECK(carol.Quests().skipStarted.empty());
}

TEST("sim quests: a stage a friend reaches while your game is loading, paused or in a conversation waits, then is set, in order")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	GiveQuests({ &host, &bob });
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	Settled(s);

	host.Quests().loading = true;  // the host walks through a door
	bob.Stage(SIDE, 10);
	bob.Stage(SIDE, 20);
	s.PlayFor(5s);
	CHECK(Done(host, SIDE).empty());
	CHECK((host.Quests().Waiting(SIDE) == StageLog::Stages{ 10, 20 }));
	host.Quests().loading = false;
	host.Quests().paused = true;  // ... and opens the Pip-Boy
	s.PlayFor(5s);
	CHECK(Done(host, SIDE).empty());
	host.Quests().paused = false;
	host.Quests().talking = true;  // ... and talks to a settler
	s.PlayFor(5s);
	CHECK(Done(host, SIDE).empty());
	host.Quests().talking = false;
	s.PlayFor(3s);
	CHECK((Order(host, SIDE) == std::vector<std::uint16_t>{ 10, 20 }));
	CHECK(host.Quests().WaitingCount() == 0);
}

TEST("sim quests: a friend's progress in a quest you haven't come across yet pushes you along: it starts in your game, the host's too, in order")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	GiveQuests({ &host, &bob });
	host.GiveQuest(SIDE2, NotStarted({ 5, 10, 20, 50 }));  // run in the background in the host's game
	auto notRunning = NotStarted({ 0, 10, 20, 30, 40 });
	notRunning.running = false;
	host.GiveQuest(LONG, notRunning);  // not even running there
	bob.GiveQuest(LONG, Started({ 0, 10, 20, 30, 40 }));
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	Settled(s);

	// Bob is the one talking to the quests' people: the host goes along.
	bob.Stage(SIDE2, 10);
	bob.Stage(SIDE2, 20);
	bob.Stage(SIDE, 10);
	Reach(bob, LONG, { 10, 20, 30 });
	s.PlayFor(10s);
	CHECK((Order(host, SIDE2) == std::vector<std::uint16_t>{ 10, 20 }));
	CHECK((Done(host, SIDE) == Stages{ 10 }));
	// Starting LONG ran its start-up stage, then Bob's stages in order.
	CHECK((Order(host, LONG) == std::vector<std::uint16_t>{ 0, 10, 20, 30 }));
	CHECK((host.Quests().started == std::vector<std::uint32_t>{ SIDE2, LONG }));
	CHECK(host.Quests().caughtUp == 2);
	CHECK(host.Quests().caughtUpStarted == 2);
	CHECK(host.Quests().WaitingCount() == 0);
	CHECK(host.Quests().reported == 0);  // what Bob pushed isn't sent back as the host's own

	// Now the quests go on whoever moves them: the host's next step reaches Bob.
	host.Stage(LONG, 40);
	s.PlayFor(3s);
	CHECK(bob.Quests().Has(LONG, 40));
}

TEST("sim quests: the host's progress pushes a friend who hasn't started the quest along, and three players all go along with whoever moves it")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	auto&   carol = s.Player("Carol");
	GiveQuests({ &host, &bob, &carol });
	host.GiveQuest(SIDE2, Started({ 10, 20, 30, 40 }));
	auto fresh = NotStarted({ 10, 20, 30, 40 });
	fresh.running = false;
	bob.GiveQuest(SIDE2, fresh);
	carol.GiveQuest(SIDE2, fresh);
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	REQUIRE(carol.Join());
	host.Move(0.0f, 0.0f);
	bob.Move(300.0f, 0.0f);
	carol.Move(50000.0f, 0.0f);  // across the map: being pushed along doesn't need her near
	Settled(s);

	host.Stage(SIDE2, 10);
	host.Stage(SIDE2, 20);
	s.PlayFor(6s);
	for (const auto player : { &bob, &carol }) {
		CHECK((Order(*player, SIDE2) == std::vector<std::uint16_t>{ 10, 20 }));
		CHECK((player->Quests().started == std::vector<std::uint32_t>{ SIDE2 }));
	}

	// Carol talks to the quest's people next: the host and Bob go along.
	carol.Stage(SIDE2, 30);
	s.PlayFor(5s);
	CHECK(host.Quests().Has(SIDE2, 30));
	CHECK(bob.Quests().Has(SIDE2, 30));
	// Then Bob, a while after (a step straight after a friend's is taken for his game's script reacting to it).
	bob.Stage(SIDE2, 40);
	s.PlayFor(3s);
	for (const auto player : { &host, &bob, &carol }) {
		CHECK((Done(*player, SIDE2) == Stages{ 10, 20, 30, 40 }));
		CHECK(player->Quests().WaitingCount() == 0);
	}
	CHECK(carol.Quests().moved == 0);
}

TEST("sim quests: with a shared story, a friend who hasn't started the main story's quests is pushed through them, the next one started by the step that starts it")
{
	Session s{ SharedStory() };
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	GiveQuests({ &host, &bob });
	AtValentine(host);
	AtValentine(bob);
	auto valentine = bob.Quests().Of(MQ104);
	valentine.running = false;  // Bob hasn't come across Unlikely Valentine
	valentine.started = false;
	bob.GiveQuest(MQ104, valentine);
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	host.Move(0.0f, 0.0f);
	bob.Move(300.0f, 0.0f);
	Settled(s);

	Reach(host, MQ104, { 200, 210 });  // 210 starts Getting a Clue at 10 and ...
	host.Stage(MQ104, 1000);
	host.Stage(MQ105, 100);
	s.PlayFor(10s);
	CHECK((Order(bob, MQ104) == std::vector<std::uint16_t>{ 200, 210, 1000 }));
	CHECK((Order(bob, MQ105) == std::vector<std::uint16_t>{ 10, 100 }));
	// MQ104 was started by the host's 200; MQ105 by Bob's own 210, never twice.
	CHECK((bob.Quests().started == std::vector<std::uint32_t>{ MQ104 }));
	CHECK(bob.Quests().WaitingCount() == 0);
}

TEST("sim quests: a quest that ran in your game and was stopped isn't started over by a friend's progress, and none is started outside a session")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	GiveQuests({ &host, &bob });
	auto stopped = NotStarted({ 10, 20, 30 });
	stopped.running = false;
	stopped.done = { 10 };  // Bob failed it long ago
	stopped.current = 10;
	bob.GiveQuest(SIDE2, stopped);
	auto fresh = NotStarted({ 10, 20, 30 });
	fresh.running = false;
	bob.GiveQuest(LONG, fresh);
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	Settled(s);

	host.Stage(SIDE2, 20);
	s.PlayFor(5s);
	CHECK((Done(bob, SIDE2) == Stages{ 10 }));
	CHECK((bob.Quests().Waiting(SIDE2) == StageLog::Stages{ 20 }));
	CHECK(bob.Quests().started.empty());

	bob.Quests().loading = true;  // a stage of a quest Bob hasn't started is waiting when he leaves
	host.Stage(LONG, 10);
	s.PlayFor(2s);
	bob.Leave();
	bob.Quests().loading = false;
	s.PlayFor(5s);
	CHECK(!bob.Quests().Of(LONG).running);
	CHECK(bob.Quests().started.empty());
}

TEST("sim quests: a friend joining mid-quest is caught up to where the host's story is, from before the host hosted, and nothing goes backwards")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	auto&   carol = s.Player("Carol");
	auto&   dave = s.Player("Dave");
	GiveQuests({ &host, &bob, &carol, &dave });
	// The host played SIDE2 to its 20 and SIDE to its 20 alone, before hosting.
	auto midway = Started({ 5, 10, 20, 50 });
	midway.done = { 5, 10, 20 };
	midway.current = 20;
	host.GiveQuest(SIDE2, midway);
	auto side = Started({ 10, 20, 30, 40 }, { { 30, SIDE_ACHIEVEMENT } });
	side.done = { 10, 20 };
	side.current = 20;
	host.GiveQuest(SIDE, side);
	auto background = NotStarted({ 1, 2 });
	background.done = { 1 };  // a quest the host's game moved on in the background: not the player's progress
	background.current = 1;
	host.GiveQuest(LONG, background);
	// Bob hasn't started SIDE2; Carol is further on in it than the host, and has a stage of her own the host hasn't.
	auto fresh = NotStarted({ 5, 10, 20, 50 });
	fresh.running = false;
	bob.GiveQuest(SIDE2, fresh);
	auto ahead = Started({ 5, 10, 20, 50 });
	ahead.done = { 5, 50 };
	ahead.current = 50;
	carol.GiveQuest(SIDE2, ahead);
	bob.GiveQuest(LONG, NotStarted({ 1, 2 }));

	REQUIRE(host.Join());
	s.PlayFor(8s);
	CHECK(host.Quests().baselined == 5);
	REQUIRE(bob.Join());
	REQUIRE(carol.Join());
	s.PlayFor(10s);
	CHECK((Order(bob, SIDE2) == std::vector<std::uint16_t>{ 5, 10, 20 }));
	CHECK((Order(bob, SIDE) == std::vector<std::uint16_t>{ 10, 20 }));
	CHECK(Done(bob, LONG).empty());
	// Carol's quest is past the host's: nothing of it is set again, and her own 50 never reaches the host.
	CHECK(Order(carol, SIDE2).empty());
	CHECK((Done(carol, SIDE2) == Stages{ 5, 50 }));
	CHECK(!host.Quests().Has(SIDE2, 50));
	CHECK((Order(carol, SIDE) == std::vector<std::uint16_t>{ 10, 20 }));

	// The host goes on; Dave joins later and gets all of it, in order.
	host.Stage(SIDE, 30);
	s.PlayFor(3s);
	REQUIRE(dave.Join());
	s.PlayFor(10s);
	CHECK((Order(dave, SIDE) == std::vector<std::uint16_t>{ 10, 20, 30 }));
	CHECK(dave.Quests().Achievements().contains(SIDE_ACHIEVEMENT));
	CHECK((Order(dave, SIDE2) == std::vector<std::uint16_t>{ 5, 10, 20 }));
	CHECK(bob.Quests().Has(SIDE, 30));
}

TEST("sim quests: the host's talk at Vault 81's intercom and the vault door it opens reach the friends, though the host had no objective of it yet")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	auto&   carol = s.Player("Carol");
	GiveQuests({ &host, &bob, &carol });
	host.GiveQuest(V81, AtVault81Door());
	auto started = AtVault81Door();
	started.started = true;  // Bob has the quest in his Pip-Boy
	bob.GiveQuest(V81, started);
	carol.GiveQuest(V81, AtVault81Door());  // Carol's game played the intercom's first lines too, no more
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	REQUIRE(carol.Join());
	Settled(s);

	Reach(host, V81, { 20, 30, 50, 51 });  // the talk at the intercom
	s.PlayFor(3s);
	CHECK(!bob.Quests().Has(V81, 20));  // not yet: the host hasn't started the quest
	host.Stage(V81, 55);  // the overseer opens the door; its script shows the objective a moment later
	s.PlayFor(8s);

	CHECK(host.Quests().Achievements().contains(VAULT_DOOR_OPENS));
	CHECK(host.Quests().reported == 7);  // with the 10 and 15 done before, which the others' games have
	CHECK((Order(bob, V81) == std::vector<std::uint16_t>{ 20, 30, 50, 51, 55 }));
	CHECK(bob.Quests().Achievements().contains(VAULT_DOOR_OPENS));
	CHECK(bob.Quests().WaitingCount() == 0);
	// Carol hadn't started the quest: the host's talk pushes her along too, and her vault door opens.
	CHECK((Order(carol, V81) == std::vector<std::uint16_t>{ 20, 30, 50, 51, 55 }));
	CHECK(carol.Quests().Achievements().contains(VAULT_DOOR_OPENS));
	CHECK((carol.Quests().started == std::vector<std::uint32_t>{ V81 }));
	CHECK(carol.Quests().WaitingCount() == 0);
}

TEST("sim quests: a friend beside the host at Vault 81's intercom is caught up on the stage that starts the talk: their copy of it is stopped, and the stages up to the door go through")
{
	constexpr std::uint32_t INTERCOM_TALK = 0x000B8583;
	for (const bool late : { false, true }) {  // whether his game looks at the quest before the console has run the stage
		Session s;
		auto&   host = s.Host();
		auto&   bob = s.Player("Bob");
		GiveQuests({ &host, &bob });
		auto talk = AtVault81Door();
		talk.startsScene = { { 15, { INTERCOM_TALK, V81 } } };
		talk.quiet.insert({ 0 });
		auto before = talk;
		before.done.clear();
		before.current = 0;
		host.GiveQuest(V81, talk);
		bob.GiveQuest(V81, before);
		host.Quests().thingTalks = { INTERCOM_TALK };
		bob.Quests().thingTalks = { INTERCOM_TALK };
		bob.Quests().consoleLate = late;
		REQUIRE(host.Join());
		REQUIRE(bob.Join());
		Settled(s);

		Reach(host, V81, { 20, 30, 40, 100 });  // the host has had the talk, and takes on the errand
		s.PlayFor(20s);
		CHECK(bob.Quests().talksStopped == 1);
		CHECK(bob.Quests().PlayerScene() == 0);
		CHECK(!bob.Quests().talking);
		CHECK((Order(bob, V81) == std::vector<std::uint16_t>{ 10, 15, 20, 30, 40, 100 }));
		Reach(host, V81, { 200, 300, 55 });
		s.PlayFor(20s);
		CHECK(bob.Quests().Has(V81, 300));
		CHECK(bob.Quests().Has(V81, 55));  // the door
		CHECK(bob.Quests().WaitingCount() == 0);
		CHECK(host.Quests().talksStopped == 0);
	}
}

TEST("sim quests: a player who starts the talk at Vault 81's intercom by their own play keeps it, whatever came from the friend just before")
{
	constexpr std::uint32_t INTERCOM_TALK = 0x000B8583;
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	GiveQuests({ &host, &bob });
	auto talk = AtVault81Door();
	talk.startsScene = { { 15, { INTERCOM_TALK, V81 } } };
	talk.done.clear();
	talk.current = 0;
	talk.started = true;
	host.GiveQuest(V81, talk);
	bob.GiveQuest(V81, talk);
	bob.Quests().thingTalks = { INTERCOM_TALK };
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	Settled(s);
	host.Stage(V81, 10);
	s.PlayFor(4s);
	REQUIRE(bob.Quests().Has(V81, 10));
	bob.Stage(V81, 15);  // Bob's own hand on the console
	s.PlayFor(20s);
	CHECK(bob.Quests().talksStopped == 0);
	CHECK(bob.Quests().PlayerScene() == INTERCOM_TALK);
}

TEST("sim quests: a player whose own stage starts the talk within moments of a friend's stage keeps it, though nobody can say at first whose stage it was")
{
	constexpr std::uint32_t INTERCOM_TALK = 0x000B8583;
	for (const bool late : { false, true }) {
		Session s;
		auto&   host = s.Host();
		auto&   bob = s.Player("Bob");
		GiveQuests({ &host, &bob });
		auto talk = AtVault81Door();
		talk.done.clear();
		talk.current = 0;
		talk.started = true;
		host.GiveQuest(V81, talk);
		bob.GiveQuest(V81, talk);
		bob.Quests().thingTalks = { INTERCOM_TALK };
		bob.Quests().consoleLate = late;
		REQUIRE(host.Join());
		REQUIRE(bob.Join());
		Settled(s);
		host.Stage(V81, 10);
		for (int i = 0; i < 40 && !bob.Quests().Has(V81, 10); ++i) {
			s.PlayFor(100ms);
		}
		REQUIRE(bob.Quests().Has(V81, 10));
		s.PlayFor(500ms);
		bob.Stage(V81, 15);
		s.PlayFor(1s);
		bob.Quests().EnterScene(INTERCOM_TALK, V81);  // the stage's script gets to it a moment later
		s.PlayFor(20s);
		CHECK(bob.Quests().talksStopped == 0);
		CHECK(bob.Quests().PlayerScene() == INTERCOM_TALK);
		CHECK(host.Quests().Has(V81, 15));  // and it is reported
	}
}

TEST("sim quests: a friend away from Vault 81 while the host plays the whole of its first quest has 55 and all after it wait for the door, and set in order once it is loaded")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	GiveQuests({ &host, &bob });
	auto door = AtVault81Door();
	door.finishes = { 1000 };
	host.GiveQuest(V81, door);
	bob.GiveQuest(V81, door);
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	Settled(s);
	bob.Quests().refsLoaded = false;  // Bob is in Sanctuary

	for (const auto stage : { 55, 300, 400, 500, 1000 }) {
		host.Stage(V81, static_cast<std::uint16_t>(stage));
		s.PlayFor(3s);
	}
	s.PlayFor(60s);
	CHECK(Order(bob, V81).empty());
	CHECK(!bob.Quests().Of(V81).completed);

	bob.Quests().refsLoaded = true;  // he comes to the vault
	s.PlayFor(1s);
	CHECK(Order(bob, V81).empty());  // not at once: the door settles first
	s.PlayFor(30s);
	CHECK((Order(bob, V81) == std::vector<std::uint16_t>{ 55, 300, 500, 1000 }));  // not 400: the cores handed over are the host's (kPays);
	CHECK(bob.Quests().WaitingCount() == 0);
	CHECK(bob.Quests().Of(V81).completed);
}

TEST("sim quests: Vault 81's door opens for a friend who caught up on the errand for the fusion cores, when the host then talks their way in: 55 comes after 100 there (StageRules::SETS_AFTER)")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	GiveQuests({ &host, &bob });
	auto    errand = AtVault81Door();
	errand.done = { 10, 15, 20, 30, 40, 100, 200 };
	errand.current = 200;
	errand.started = true;
	host.GiveQuest(V81, errand);
	bob.GiveQuest(V81, AtVault81Door());
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	Settled(s);
	s.PlayFor(20s);
	REQUIRE(bob.Quests().Has(V81, 200));  // caught up on: nobody's live report says which came first
	REQUIRE(!bob.Quests().Has(V81, 55));

	host.Stage(V81, 55);
	s.PlayFor(8s);
	CHECK(bob.Quests().Has(V81, 55));
	CHECK(Order(bob, V81).back() == 55);
	CHECK(bob.Quests().WaitingCount() == 0);
}

TEST("sim quests: with a shared story, the host's talk at Diamond City's gate opens the gate in the friends' games too, though the scene has no objective to start it")
{
	Session s{ SharedStory() };
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	auto&   carol = s.Player("Carol");
	GiveQuests({ &host, &bob, &carol });
	host.GiveQuest(DC_GATE, DiamondCityGate());
	auto atGate = DiamondCityGate();  // Bob stands at the gate too: his game played the argument up to its 30
	atGate.running = true;
	atGate.done = { 0, 1, 2, 3, 5, 7, 10, 20, 25, 30 };
	atGate.current = 30;
	bob.GiveQuest(DC_GATE, atGate);
	carol.GiveQuest(DC_GATE, DiamondCityGate());  // Carol is nowhere near
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	REQUIRE(carol.Join());
	Settled(s);

	Reach(host, DC_GATE, { 0, 1, 2, 3, 5, 7, 10, 20, 25, 30, 50, 52, 55, 90, 95, 400 });  // the argument
	s.PlayFor(20s);
	Reach(host, DC_GATE, { 32, 40, 100 });  // the gate opens; the scene stops
	s.PlayFor(5s);

	CHECK(host.Quests().reported == 19);
	CHECK(!host.Quests().Of(DC_GATE).running);
	CHECK((Order(bob, DC_GATE) == std::vector<std::uint16_t>{ 50, 52, 55, 90, 95, 400, 32, 40, 100 }));
	CHECK(bob.Quests().Achievements().contains(DC_GATE_OPENS));
	CHECK(bob.Quests().started.empty());  // his game was running the scene already
	CHECK(bob.Quests().WaitingCount() == 0);
	CHECK((Order(carol, DC_GATE) == std::vector<std::uint16_t>{ 0, 1, 2, 3, 5, 7, 10, 20, 25, 30, 50, 52, 55, 90, 95, 400, 32, 40, 100 }));
	CHECK(carol.Quests().Achievements().contains(DC_GATE_OPENS));
	CHECK((carol.Quests().started == std::vector<std::uint32_t>{ DC_GATE }));
	CHECK(carol.Quests().WaitingCount() == 0);
	CHECK(bob.Quests().reported == 0);  // nothing set from the host's game goes back to it
	CHECK(carol.Quests().reported == 0);
}

TEST("sim quests: with a shared story, a friend whose own scene at Diamond City's gate got to its 400 without opening the gate gets the host's 32, 40 and 100, and the gate opens")
{
	Session s{ SharedStory() };
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	GiveQuests({ &host, &bob });
	host.GiveQuest(DC_GATE, AtDiamondCityGate());
	bob.GiveQuest(DC_GATE, AtDiamondCityGate());  // the live case: running, at 400, without 32, 40 and 100
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	Settled(s);

	Reach(host, DC_GATE, { 32, 40, 100 });  // Danny opens the gate in the host's game
	s.PlayFor(5s);

	// Below Bob's 400, but not done in his game: set, in the order they came, and the gate's script runs.
	CHECK((Order(bob, DC_GATE) == std::vector<std::uint16_t>{ 32, 40, 100 }));
	CHECK(bob.Quests().Achievements().contains(DC_GATE_OPENS));
	CHECK(!bob.Quests().Of(DC_GATE).running);  // the scene is over in his game too
	CHECK(bob.Quests().WaitingCount() == 0);
	CHECK(bob.Quests().started.empty());
	CHECK(host.Quests().WaitingCount() == 0);
}

namespace
{
	// A place's own quest with no objectives that the host's sQuests = safe shares (QuestFilter::SILENT, as the Castle's
	// waves, DN029*): 10 and 30 its events, 20 one a game can come to after 30, 100 its end, which stops it. Shared as
	// a dialogue quest is (the sim's dialogue flag is QuestSync's Unordered); an ID of its own, with no StageRules row.
	constexpr std::uint32_t PLACE = 0x0001ED89;

	Quest PlacesOwn()
	{
		Quest quest;
		quest.stages = { 0, 10, 20, 30, 100 };
		quest.quiet = quest.stages;
		quest.story = true;
		quest.dialogue = true;
		quest.stops = { 100 };
		return quest;
	}
}

TEST("sim quests: a place's own quest with no objectives (sQuests = safe) is started in a friend's game by the host's stages, taken in any order, and left alone where it ran and stopped")
{
	Session s{ SharedStory() };
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	auto&   carol = s.Player("Carol");
	GiveQuests({ &host, &bob, &carol });
	auto here = PlacesOwn();  // the host is there: the quest runs
	here.running = true;
	host.GiveQuest(PLACE, here);
	bob.GiveQuest(PLACE, PlacesOwn());  // Bob never went there
	auto over = PlacesOwn();            // Carol went there before and saw it through
	over.done = { 0, 10, 100 };
	over.current = 100;
	carol.GiveQuest(PLACE, over);
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	REQUIRE(carol.Join());
	Settled(s);

	host.Stage(PLACE, 10);
	host.Stage(PLACE, 30);
	s.PlayFor(5s);
	host.Stage(PLACE, 20);  // below 30, but not done in Bob's game
	s.PlayFor(5s);
	host.Stage(PLACE, 100);
	s.PlayFor(5s);

	CHECK(host.Quests().reported == 4);
	CHECK((Order(bob, PLACE) == std::vector<std::uint16_t>{ 0, 10, 30, 20, 100 }));  // 0 the game runs as it starts the quest
	CHECK((bob.Quests().started == std::vector<std::uint32_t>{ PLACE }));
	CHECK(!bob.Quests().Of(PLACE).running);  // over in his game too
	CHECK(bob.Quests().WaitingCount() == 0);
	// Carol's ran and stopped: starting it again would play it over, so the host's stages are dropped.
	CHECK(Order(carol, PLACE).empty());
	CHECK(!carol.Quests().Of(PLACE).running);
	CHECK(carol.Quests().WaitingCount() == 0);
	CHECK(bob.Quests().reported == 0);  // nothing set from the host's game goes back to it
}

TEST("sim quests: a stage below where your quest already is, though you never did it, still isn't set from a friend's game unless the quest is a dialogue quest")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	GiveQuests({ &host, &bob });
	auto ahead = Started({ 5, 10, 20, 50 });
	ahead.done = { 5, 50 };  // Bob's quest went from 5 straight to 50
	ahead.current = 50;
	bob.GiveQuest(SIDE2, ahead);
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	Settled(s);

	host.Stage(SIDE2, 5);
	host.Stage(SIDE2, 20);
	s.PlayFor(5s);
	CHECK(host.Quests().reported == 2);
	CHECK(Order(bob, SIDE2).empty());
	CHECK(!bob.Quests().Has(SIDE2, 20));
	CHECK(bob.Quests().WaitingCount() == 0);
}

TEST("sim quests: with a shared story, a friend who joins after the host opened Diamond City's gate is caught up and their gate opens")
{
	Session s{ SharedStory() };
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	GiveQuests({ &host, &bob });
	auto opened = DiamondCityGate();  // the host went through the gate before hosting; the scene stopped
	opened.done = opened.stages;
	opened.current = 400;
	host.GiveQuest(DC_GATE, opened);
	bob.GiveQuest(DC_GATE, DiamondCityGate());

	REQUIRE(host.Join());
	s.PlayFor(8s);
	CHECK(host.Quests().baselined == 19);
	REQUIRE(bob.Join());
	s.PlayFor(20s);
	// The baseline comes lowest first, so 100 stops Bob's scene before 400: the scene is over in his game,
	// and 400 is dropped rather than left waiting for good.
	CHECK((Order(bob, DC_GATE) == std::vector<std::uint16_t>{ 0, 1, 2, 3, 5, 7, 10, 20, 25, 30, 32, 40, 50, 52, 55, 90, 95, 100 }));
	CHECK(bob.Quests().Achievements().contains(DC_GATE_OPENS));
	CHECK(!bob.Quests().Of(DC_GATE).running);
	CHECK(bob.Quests().WaitingCount() == 0);
}

TEST("sim quests: what your game did in a quest just before you started it reaches your friends, and what it did in the background long before only once you start it")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	GiveQuests({ &host, &bob });
	auto background = NotStarted({ 5, 10, 20, 50 });
	background.quiet = { 5 };
	host.GiveQuest(SIDE2, background);
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	Settled(s);

	host.Stage(SIDE2, 5);  // the game moves it on in the background
	s.PlayFor(2min);
	CHECK(Done(bob, SIDE2).empty());  // nobody has started it: nobody is told
	host.Stage(SIDE2, 10);  // the host starts it, minutes later
	s.PlayFor(5s);
	CHECK((Order(bob, SIDE2) == std::vector<std::uint16_t>{ 5, 10 }));  // whole, as the host's next catch-up would send it

	auto quick = NotStarted({ 5, 10, 20, 30, 40 });
	quick.quiet = { 5, 10 };
	quick.showsLater = { 20 };
	host.GiveQuest(SIDE, quick);
	bob.GiveQuest(SIDE, Started({ 5, 10, 20, 30, 40 }));
	s.PlayFor(1s);
	host.Stage(SIDE, 5);  // a conversation that leads to the quest
	s.PlayFor(20s);
	host.Stage(SIDE, 10);
	s.PlayFor(1s);
	host.Stage(SIDE, 20);  // whose script shows the first objective a moment after the stage reads done
	s.PlayFor(5s);
	CHECK((Order(bob, SIDE) == std::vector<std::uint16_t>{ 5, 10, 20 }));
	host.Stage(SIDE, 30);
	s.PlayFor(3s);
	CHECK((Order(bob, SIDE) == std::vector<std::uint16_t>{ 5, 10, 20, 30 }));
}

// ---- leaving, solo play, coming back --------------------------------------------------------------

TEST("sim quests: after leaving, a stage still waiting from the session is never set in your solo game, and your solo progress never reaches the session")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	GiveQuests({ &host, &bob });
	bob.GiveQuest(SIDE2, NotStarted({ 5, 10, 20, 50 }));
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	Settled(s);

	host.Stage(SIDE2, 5);
	host.Stage(SIDE2, 10);
	bob.Quests().loading = true;
	host.Stage(SIDE, 10);
	s.PlayFor(3s);
	CHECK((bob.Quests().Waiting(SIDE2) == StageLog::Stages{ 5, 10 }));
	CHECK((bob.Quests().Waiting(SIDE) == StageLog::Stages{ 10 }));

	bob.Leave();
	bob.Quests().loading = false;
	bob.Stage(SIDE2, 5);  // he starts it alone
	s.PlayFor(5s);
	CHECK((Done(bob, SIDE2) == Stages{ 5 }));  // not caught up to the session's 10
	CHECK(Done(bob, SIDE).empty());
	CHECK(bob.Quests().WaitingCount() == 0);

	// Alone, he gets further in a quest of his own; then he joins again.
	bob.Stage(SIDE, 40);
	s.PlayFor(3s);
	REQUIRE(bob.Join());
	s.PlayFor(5s);
	CHECK(!host.Quests().Has(SIDE, 40));
	auto& carol = s.Player("Carol");
	GiveQuests({ &carol });
	REQUIRE(carol.Join());
	s.PlayFor(5s);
	CHECK(!carol.Quests().Has(SIDE, 40));
	CHECK(carol.Quests().Has(SIDE, 10));  // what the session did reaches her
	// Back in the session, Bob's game takes the session's stages again (his own quest is past SIDE's 10).
	CHECK((Done(bob, SIDE2) == Stages{ 5, 10 }));
}

TEST("sim quests: a stage you reach while the connection is being remade reaches your friends once it is back")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	GiveQuests({ &host, &bob });
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	Settled(s);

	s.StopServer();  // the host's server goes down; Bob's game keeps trying
	bob.Stage(SIDE, 10);
	s.PlayFor(2s);
	s.StartServer();
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	s.PlayFor(3s);
	CHECK(host.Quests().Has(SIDE, 10));
}

TEST("sim quests: with a shared story, the main story step you finish while your connection drops reaches your friends once it is back, and the next quest starts in their game too")
{
	Session s{ SharedStory() };
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	GiveQuests({ &host, &bob });
	AtValentine(host);
	AtValentine(bob);
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	host.Move(0.0f, 0.0f);
	bob.Move(100.0f, 0.0f);
	Settled(s);

	bob.Stage(MQ104, 200);
	s.PlayFor(4s);
	REQUIRE(host.Quests().Has(MQ104, 200));

	bob.LoseConnection();  // a relay hiccup; his game keeps trying
	bob.Stage(MQ104, 210);  // the talk with Valentine ends: its script starts Getting a Clue
	bob.Stage(MQ104, 1000);
	s.PlayFor(2s);
	REQUIRE(bob.Join());
	s.PlayFor(1s);
	bob.Stage(MQ105, 100);
	s.PlayFor(6s);
	CHECK((Order(host, MQ104) == std::vector<std::uint16_t>{ 200, 210, 1000 }));
	CHECK(host.Quests().Of(MQ105).running);  // 210's script ran in the host's game too
	CHECK((Done(host, MQ105) == Stages{ 10, 100 }));
	CHECK(host.Quests().WaitingCount() == 0);  // nothing left waiting for a quest that never starts
}

TEST("sim quests: with a shared story, the host's own story progress while their server restarts reaches the friends")
{
	Session s{ SharedStory() };
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	GiveQuests({ &host, &bob });
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	Settled(s);

	s.StopServer();  // a restart: the host's own game loses its connection too
	host.Stage(MQ105, 100);
	s.PlayFor(2s);
	s.StartServer();
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	s.PlayFor(3s);
	CHECK(bob.Quests().Has(MQ105, 100));
}

TEST("sim quests: hundreds of stages reached while the connection was down all reach the host once it is back, none lost to the server's flood limit")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	GiveQuests({ &host, &bob });
	Stages many;
	for (std::uint16_t stage = 1; stage <= 600; ++stage) {
		many.insert(stage);
	}
	host.GiveQuest(LONG, Started(many));
	bob.GiveQuest(LONG, Started(many));
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	Settled(s);

	bob.LoseConnection();
	for (const auto stage : many) {
		bob.Stage(LONG, stage);
	}
	s.PlayFor(2s);
	REQUIRE(bob.Join());
	s.PlayInRealTime(4s);
	CHECK(!s.Logged("sends too many events"));
	auto arrived = Done(host, LONG);  // set in the host's game, or waiting their turn there
	for (const auto stage : host.Quests().Waiting(LONG)) {
		arrived.insert(stage);
	}
	CHECK(arrived == many);
}

TEST("sim quests: what you do alone for minutes while your game keeps trying a host who quit isn't sent when the host comes back")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	GiveQuests({ &host, &bob });
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	Settled(s);

	s.StopServer();  // the host quits for the night; Bob plays on, his game still trying the host
	bob.Stage(SIDE, 10);
	s.PlayFor(60s);
	bob.Stage(SIDE2, 5);
	s.PlayFor(10min);
	s.StartServer();  // the host is back, and Bob's game, still trying, gets in
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	s.PlayFor(5s);
	CHECK(!host.Quests().Has(SIDE, 10));
	CHECK(!host.Quests().Has(SIDE2, 5));

	bob.Stage(SIDE, 20);  // in the session again, his progress is shared again
	s.PlayFor(3s);
	CHECK(host.Quests().Has(SIDE, 20));
}

TEST("sim quests: what you do alone after your host quits never reaches the next friend's session you join")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	GiveQuests({ &host, &bob });
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	Settled(s);

	host.Stage(SIDE, 10);
	s.PlayFor(2s);
	REQUIRE(bob.Quests().Has(SIDE, 10));
	s.StopServer();  // the host quits; Bob plays on, his game still trying the host
	bob.Stage(SIDE, 20);
	bob.Stage(SIDE2, 5);
	s.PlayFor(30s);

	s.ServeAnotherSession();  // Carol hosts a session of her own, and invites Bob
	auto& carol = s.Host("Carol");
	GiveQuests({ &carol });
	REQUIRE(carol.Join());
	REQUIRE(bob.SwitchServer());
	s.PlayFor(5s);
	CHECK(Done(carol, SIDE).empty());
	CHECK(Done(carol, SIDE2).empty());
	auto& dave = s.Player("Dave");  // the session's own record has none of it either
	GiveQuests({ &dave });
	REQUIRE(dave.Join());
	s.PlayFor(5s);
	CHECK(Done(dave, SIDE).empty());
	CHECK(Done(dave, SIDE2).empty());

	bob.Stage(SIDE, 30);  // what he does in Carol's session is shared there
	s.PlayFor(3s);
	CHECK(carol.Quests().Has(SIDE, 30));
}

TEST("sim quests: a host who stops hosting, plays alone and hosts again starts the session from where their story is now")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	GiveQuests({ &host, &bob });
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	Settled(s);

	host.Leave();  // Session::StopHosting: its own connection first, then the server
	s.StopServer();
	host.Stage(SIDE, 10);
	s.PlayFor(3s);
	s.StartServer();
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	s.PlayFor(5s);
	// The session's story is the host's (QuestSync::QueueBaseline): Bob is caught up to it.
	CHECK(bob.Quests().Has(SIDE, 10));
	CHECK(host.Quests().baselined == 1);
}

TEST("sim quests: a friend who rejoins catches up on what the others did while they were away, and nothing twice")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	GiveQuests({ &host, &bob });
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	Settled(s);

	host.Stage(SIDE, 10);
	s.PlayFor(2s);
	bob.Leave();
	host.Stage(SIDE, 20);
	host.Stage(SIDE, 30);
	s.PlayFor(2s);
	REQUIRE(bob.Join());
	s.PlayFor(5s);
	CHECK((Order(bob, SIDE) == std::vector<std::uint16_t>{ 10, 20, 30 }));
	CHECK(bob.Quests().Achievements().contains(SIDE_ACHIEVEMENT));
}

TEST("sim quests: after the host's server restarts from its session file, the shared stages are still the session's: a friend away meanwhile and a late joiner catch up")
{
	Session s{ SharedStory() };
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	GiveQuests({ &host, &bob });
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	Settled(s);

	host.Stage(SIDE, 10);
	bob.Stage(MIN01, 1000);
	s.PlayFor(3s);
	bob.Leave();
	host.Stage(SIDE, 20);
	host.Stage(MIN01, 1500);
	host.Stage(MIN01, 2000);
	s.PlayFor(3s);
	const auto hostApplied = host.Quests().applied;

	s.RestartServer();
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	auto& carol = s.Player("Carol");
	GiveQuests({ &carol });
	REQUIRE(carol.Join());
	s.PlayFor(10s);
	CHECK(s.Logged("loaded the saved session"));
	for (const auto player : { &bob, &carol }) {
		CHECK((Done(*player, SIDE) == Stages{ 10, 20 }));
		CHECK((Done(*player, MIN01) == Stages{ 1000, 1500, 2000 }));
		CHECK(player->Quests().Achievements().contains(SANCTUARY_ACHIEVEMENT));
	}
	CHECK((Order(carol, MIN01) == std::vector<std::uint16_t>{ 1000, 1500, 2000 }));
	CHECK(host.Quests().applied == hostApplied);  // its own stages, back from the file, are nothing new to it
}

TEST("sim quests: a friend who loads a save from before the session's stages gets them back, in order")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	GiveQuests({ &host, &bob });
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	Settled(s);
	const auto save = bob.SaveGame();

	host.Stage(SIDE, 10);
	host.Stage(SIDE, 20);
	s.PlayFor(3s);
	REQUIRE((Done(bob, SIDE) == Stages{ 10, 20 }));

	bob.LoadGame(save);
	CHECK(Done(bob, SIDE).empty());
	s.PlayFor(8s);
	CHECK((Done(bob, SIDE) == Stages{ 10, 20 }));
	CHECK(bob.Quests().reported == 0);  // the stages set again aren't his own progress
}

// ---- what a friend's game can't make yours do -----------------------------------------------------

TEST("sim quests: a friend's game that says another player did a step can't move you with it: the server says who did it")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	auto&   carol = s.Player("Carol");
	GiveQuests({ &host, &bob, &carol });
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	REQUIRE(carol.Join());
	host.Move(0.0f, 0.0f);
	carol.Move(200.0f, 0.0f);  // with the host
	bob.Move(60000.0f, 0.0f);  // across the map
	Settled(s);

	// Bob's game claims the host moved on to the step that teleports; it was Bob.
	bob.Raw(Protocol::Encode(Protocol::QuestStage{ MS17, 150, host.Id() }, Protocol::MessageType::kReportQuestStage));
	s.PlayFor(3s);
	CHECK(!carol.Quests().Has(MS17, 150));
	CHECK(!host.Quests().Has(MS17, 150));
	CHECK(carol.Quests().moved == 0);
	CHECK(host.Quests().moved == 0);
	// Each is offered to go with Bob, who did it (not the host beside Carol); neither goes.
	CHECK(carol.Quests().Notices().size() == 1);
	CHECK(host.Quests().Notices().size() == 1);
	s.PlayFor(StageRules::OFFER_FOR);
	CHECK(!carol.Quests().Has(MS17, 150));
	CHECK((carol.Quests().Skipped() == History{ { MS17, 150 } }));

	// A step Bob really does takes along the friend who stands with him, and only her.
	carol.Move(60100.0f, 0.0f);
	s.PlayFor(1s);
	bob.Stage(MS17, 175);
	s.PlayFor(3s);
	CHECK(carol.Quests().Has(MS17, 175));
	CHECK(carol.Quests().moved == 1);
	CHECK(!host.Quests().Has(MS17, 175));
	s.PlayFor(StageRules::OFFER_FOR);  // the host's offer to go with Bob runs out
	CHECK(!host.Quests().Has(MS17, 175));
	CHECK((host.Quests().Skipped() == History{ { MS17, 150 }, { MS17, 175 } }));
	bob.Stage(MS17, 315);  // a step that moves nobody reaches everyone
	s.PlayFor(3s);
	CHECK(host.Quests().Has(MS17, 315));
	CHECK(carol.Quests().Has(MS17, 315));
}

TEST("sim quests: a friend's bribe isn't paid from your caps, a stage your quest doesn't have is ignored, and neither holds up what comes after")
{
	Session s{ SharedStory() };
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	GiveQuests({ &host, &bob });
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	Settled(s);

	bob.Stage(MQ105, 100);
	bob.Stage(MQ105, 177);  // Bob pays the bribe
	bob.Stage(MQ105, 200);
	bob.Raw(Protocol::Encode(Protocol::QuestStage{ SIDE, 999 }, Protocol::MessageType::kReportQuestStage));  // no such stage
	bob.Stage(SIDE, 10);
	s.PlayFor(4s);
	CHECK(bob.Quests().paid == 1);
	CHECK(host.Quests().paid == 0);
	CHECK((Done(host, MQ105) == Stages{ 100, 200 }));
	CHECK((host.Quests().Skipped() == History{ { MQ105, 177 } }));
	CHECK(host.Quests().unknown == 1);
	CHECK((Done(host, SIDE) == Stages{ 10 }));
	CHECK(host.Quests().WaitingCount() == 0);
}

TEST("sim quests: a friend's game that sends only the step that takes your controls can't freeze you, and your other quests go on")
{
	Session s{ SharedStory() };
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	GiveQuests({ &host, &bob });
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	host.Move(0.0f, 0.0f);
	bob.Move(100.0f, 0.0f);
	Settled(s);

	bob.Raw(Protocol::Encode(Protocol::QuestStage{ MQ206, 500 }, Protocol::MessageType::kReportQuestStage));
	bob.Stage(SIDE, 10);
	s.PlayFor(120s);
	CHECK(host.Quests().Controls());
	CHECK(!host.Quests().Has(MQ206, 500));
	CHECK((host.Quests().Waiting(MQ206) == StageLog::Stages{ 500 }));  // until the step that gives them back comes
	CHECK(host.Quests().Has(SIDE, 10));
}

// ---- the Institute's teleporter -------------------------------------------------------------------

TEST("sim quests: pausing for two minutes at the Institute teleporter doesn't give you your controls back and leave you behind")
{
	Session s{ SharedStory() };
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	GiveQuests({ &host, &bob });
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	host.Move(0.0f, 0.0f);
	bob.Move(100.0f, 0.0f);
	Settled(s);

	Reach(bob, MQ206, { 500, 1000, 1050, 1200 });
	s.PlayFor(1s);
	REQUIRE(host.Quests().Has(MQ206, 500));
	REQUIRE(!host.Quests().Controls());
	host.Quests().paused = true;  // the host alt-tabs at the teleporter
	s.PlayFor(120s);
	CHECK(!host.Quests().Has(MQ206, 1000));
	CHECK(!host.Quests().Controls());
	host.Quests().paused = false;
	s.PlayFor(15s);
	CHECK((Order(host, MQ206) == std::vector<std::uint16_t>{ 500, 1000, 1050, 1200 }));  // taken through the teleporter
	CHECK(host.Quests().Controls());
	CHECK(host.Quests().released == 0);  // not by the timeout
}

TEST("sim quests: leaving the session in the middle of the Institute teleport still takes you through it and gives your controls back, and nothing else of the session follows you")
{
	Session s{ SharedStory() };
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	GiveQuests({ &host, &bob });
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	host.Move(0.0f, 0.0f);
	bob.Move(100.0f, 0.0f);
	Settled(s);

	// Bob hasn't come across this one yet: it would start in his game once the teleport's steps before it are set.
	bob.GiveQuest(SIDE2, NotStarted({ 5, 10, 20, 50 }));
	Reach(host, MQ206, { 500, 1000, 1050, 1200 });
	s.PlayFor(500ms);
	host.Stage(SIDE2, 10);
	s.PlayFor(1s);
	REQUIRE(bob.Quests().Has(MQ206, 500));
	REQUIRE(!bob.Quests().Controls());
	REQUIRE((bob.Quests().Waiting(SIDE2) == StageLog::Stages{ 10 }));
	bob.Quests().paused = true;  // he alt-tabs at the teleporter, and the connection drops meanwhile
	s.PlayFor(1s);

	bob.Leave();  // his story is his own again (Story::SetShared(false))
	bob.Quests().paused = false;
	bob.Stage(SIDE2, 5);  // alone, he picks up the quest the host was further in
	s.PlayFor(15s);
	CHECK((Order(bob, MQ206) == std::vector<std::uint16_t>{ 500, 1000, 1050, 1200 }));
	CHECK(bob.Quests().Controls());
	CHECK(bob.Quests().released == 0);
	CHECK(bob.Quests().Achievements().contains(INSTITUTE_ACHIEVEMENT));
	CHECK((Done(bob, SIDE2) == Stages{ 5 }));  // the session's 10 stays out of his solo game
	CHECK(!bob.Quests().Locked());
	CHECK(bob.Quests().WaitingCount() == 0);
}

TEST("sim quests: leaving mid-teleport with more of the session's Institute steps waiting gives your controls back, and nothing past that step is set in your solo game")
{
	Session s{ SharedStory() };
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	GiveQuests({ &host, &bob });
	for (const auto player : { &host, &bob }) {
		auto quest = MolecularLevel();
		quest.stages.insert(1300);  // a step of the session's after the one that gives the controls back
		player->GiveQuest(MQ206, std::move(quest));
	}
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	host.Move(0.0f, 0.0f);
	bob.Move(100.0f, 0.0f);
	Settled(s);

	Reach(host, MQ206, { 500, 1000, 1050, 1200, 1300 });
	s.PlayFor(1s);
	REQUIRE(bob.Quests().Has(MQ206, 500));
	REQUIRE(!bob.Quests().Controls());
	bob.Quests().paused = true;  // he alt-tabs at the teleporter
	s.PlayFor(1s);

	bob.Leave();
	bob.Quests().paused = false;
	s.PlayFor(15s);
	CHECK((Order(bob, MQ206) == std::vector<std::uint16_t>{ 500, 1000, 1050, 1200 }));
	CHECK(bob.Quests().Controls());
	CHECK(!bob.Quests().Locked());
	CHECK(bob.Quests().WaitingCount() == 0);  // nothing of the session is left to be set in the next one he joins
}


// ---- Out of Time: Vault 111, then Codsworth in Sanctuary ------------------------------------------------

namespace
{
	// Fallout4.esm's, read off its quest records and fragments (QF_MQ102_0001CC2A, QF_DialogueCodsworthPostWar_0001E64E).
	constexpr std::uint32_t MQ102 = 0x0001CC2A;      // Out of Time: main quest (type 1); below 10 the vault's, each player's own
	constexpr std::uint32_t CODSWORTH = 0x0001E64E;  // DialogueCodsworthPostWar: type 0, no objectives, runs from the start; his talk and search
	constexpr std::uint32_t CONCORD_AREA = 0x000179F3;  // DialogueConcordArea: no objectives; its 5 sets MQ102's 89, its 200 MQ102's 200
	constexpr std::uint32_t VAULT111 = 0x0001ED62;   // DialogueVault111: the vault's own scenes, each player's own
	constexpr std::uint32_t MQ103 = 0x000229E5;      // When Freedom Calls
	// Codsworth's search of Sanctuary's houses (MQ102_CodsworthSearch01): a scene of his quest with Codsworth and the
	// player as its actors, started by his 50's script and stopped by his 100's. A scene of the player's own, for
	// contrast: Preston's balcony scene (MQ103DetectiveSignScene, of When Freedom Calls, which nothing here moves).
	constexpr std::uint32_t SEARCH_SCENE = 0x0019E137;
	constexpr std::uint32_t OWN_SCENE = 0x000865AB;

	// Out of Time from the cryopod to Concord. 1 to 9 are the vault (each player's own), 10 the trigger at the top of
	// the lift, 15 on the way home, 20 "Talk to Codsworth", 22 his holotape, 25 the bloatflies, 30 to 38 the search (he
	// walks off and stops at the houses; 34 or 38, whichever comes second, sets 40), 40 sets Codsworth's 100 (his
	// search scene stops), 50 "Look for help in Concord" (it completes 10 to 34), 60 starts Preston's balcony scene.
	Quest OutOfTime()
	{
		auto quest = Started({ 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 15, 20, 22, 25, 30, 32, 34, 36, 38, 40, 50, 60, 65, 70, 150, 200 });
		quest.story = true;
		quest.starts = { { 38, { MQ102, 40 } }, { 40, { CODSWORTH, 100 } } };
		return quest;
	}

	// Codsworth's own quest: his 50 is the talk, which sets Out of Time's 30 and starts his search scene (the player in
	// it); his 100, set by Out of Time's 40, stops the scene; his 200, back with him after it, sets its 50. These are
	// in StageRules::SETS_ANOTHER (with his 275, and Out of Time's 34, 38 and 40).
	Quest CodsworthPostWar()
	{
		Quest quest;
		quest.stages = { 5, 15, 20, 30, 35, 50, 100, 200, 250, 275, 300, 500 };
		quest.quiet = quest.stages;
		quest.story = true;
		quest.dialogue = true;
		quest.running = true;
		quest.starts = { { 50, { MQ102, 30 } }, { 200, { MQ102, 50 } } };
		quest.startsScene = { { 50, { SEARCH_SCENE, CODSWORTH } } };
		quest.stopsScene = { { 100, SEARCH_SCENE } };
		quest.stops = { 500 };
		return quest;
	}

	Quest Vault111Scenes()
	{
		Quest quest;
		quest.stages = { 40, 55, 95, 97, 98, 100, 110 };
		quest.quiet = quest.stages;
		quest.story = true;
		quest.dialogue = true;
		quest.running = true;
		return quest;
	}

	// A new character in the cryopod: the vault's stages so far done, still in the opening.
	void InTheVault(Client& a_player, std::initializer_list<std::uint16_t> a_done)
	{
		auto outOfTime = OutOfTime();
		for (const auto stage : a_done) {
			outOfTime.done.insert(stage);
			outOfTime.current = (std::max)(outOfTime.current, stage);
		}
		a_player.GiveQuest(MQ102, std::move(outOfTime));
		a_player.GiveQuest(CODSWORTH, CodsworthPostWar());
		a_player.GiveQuest(VAULT111, Vault111Scenes());
		a_player.Quests().opening = true;
	}

	// Out of the vault: the trigger at the top of the lift.
	void OutOfTheVault(Client& a_player)
	{
		a_player.Quests().opening = false;
		a_player.Stage(MQ102, 10);
	}

	// Home, Codsworth's talk, his search and Concord's lead, as one player plays them: a few seconds between steps,
	// so each goes in a report of its own (what is done in one poll goes in one, in the game's order of quests).
	void Sanctuary(Session& a_session, Client& a_player)
	{
		const auto step = [&](std::uint32_t a_quest, std::uint16_t a_stage) {
			a_player.Stage(a_quest, a_stage);
			a_session.PlayFor(3s);
		};
		step(MQ102, 15);
		step(MQ102, 20);
		step(MQ102, 22);
		step(MQ102, 25);
		step(CODSWORTH, 50);  // the talk: Out of Time's 30, and he walks off searching
		step(MQ102, 32);
		step(MQ102, 34);
		step(MQ102, 36);
		step(MQ102, 38);       // its script sets 40, whose sets his 100
		step(CODSWORTH, 200);  // back with him: Out of Time's 50
		step(MQ102, 60);       // Concord
	}

	const std::vector<std::uint16_t> OUT_OF_SANCTUARY{ 15, 20, 22, 25, 30, 32, 34, 36, 38, 40, 50, 60 };
	const std::vector<std::uint16_t> CODSWORTH_SEARCH{ 50, 100, 200 };

	// The stages of Out of Time set in this game past the vault's lift (10), in order.
	std::vector<std::uint16_t> PastTheVault(const Client& a_player)
	{
		auto order = Order(a_player, MQ102);
		std::erase_if(order, [](std::uint16_t a_stage) { return a_stage <= 10; });
		return order;
	}

	// Host and friend both out of the vault, in a session.
	void BothOut(Session& a_session, Client& a_host, Client& a_friend)
	{
		GiveQuests({ &a_host, &a_friend });
		InTheVault(a_host, { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 });
		a_host.Quests().opening = false;
		InTheVault(a_friend, { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 });
		a_friend.Quests().opening = false;
		REQUIRE(a_host.Join());
		REQUIRE(a_friend.Join());
		Settled(a_session);
	}
}

TEST("sim quests: with a shared story, a friend's talk with Codsworth and his search of Sanctuary move the host's Out of Time along as they play it")
{
	Session s{ SharedStory() };
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	BothOut(s, host, bob);

	Sanctuary(s, bob);
	s.PlayFor(10s);
	CHECK(PastTheVault(host) == OUT_OF_SANCTUARY);
	CHECK(Order(host, CODSWORTH) == CODSWORTH_SEARCH);  // his search started and stopped in the host's game too
	CHECK(host.Quests().WaitingCount() == 0);
	CHECK(host.Quests().Skipped().empty());
	CHECK(PastTheVault(bob) == OUT_OF_SANCTUARY);  // nothing came back to Bob as the host's
}

TEST("sim quests: with a shared story, a host who was in a conversation while a friend did Codsworth's search catches up on all of it in order, none of it lost to Codsworth's stages")
{
	Session s{ SharedStory() };
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	BothOut(s, host, bob);

	host.Quests().talking = true;  // the host talks with someone else the whole time
	Sanctuary(s, bob);
	CHECK(PastTheVault(host).empty());
	CHECK(host.Quests().WaitingCount() == 15);  // 12 of Out of Time and 3 of Codsworth's

	// All at once: Codsworth's 50 and 200 set Out of Time's 30 and 50. Set ahead of the stages of it that came before
	// them, those would read as behind it and be dropped: 0.9.1 left the host without 20 to 25, and the end of the
	// search (36 to 40) never ran.
	host.Quests().talking = false;
	s.PlayFor(30s);
	CHECK(PastTheVault(host) == OUT_OF_SANCTUARY);
	CHECK(Order(host, CODSWORTH) == CODSWORTH_SEARCH);
	CHECK(host.Quests().WaitingCount() == 0);
	CHECK(host.Quests().Skipped().empty());
}

TEST("sim quests: friends who join a host already past Concord run all of Out of Time, though Concord's own stages, which set its 89 and its end, come first in the catch-up; the last of three too")
{
	Session s{ SharedStory() };
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	auto&   carol = s.Player("Carol");
	GiveQuests({ &host, &bob, &carol });
	// The rest of Out of Time, on to its end, and the Concord people's quest, which the game holds before it: its 5 sets Out
	// of Time's 89 and its 200 sets its 200, which stops it. What the maintainer's host had done when he joined at 25.
	const auto give = [](Client& a_player) {
		InTheVault(a_player, { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 });
		a_player.Quests().opening = false;
		auto outOfTime = a_player.Quests().Of(MQ102);
		outOfTime.stages.insert({ 89, 90, 100 });
		outOfTime.stops = { 200 };
		a_player.GiveQuest(MQ102, outOfTime);
		Quest concord;
		concord.stages = { 5, 50, 100, 200 };
		concord.quiet = concord.stages;
		concord.story = concord.dialogue = concord.running = true;
		concord.starts = { { 5, { MQ102, 89 } }, { 200, { MQ102, 200 } } };
		concord.stops = { 200 };
		a_player.GiveQuest(CONCORD_AREA, concord);
	};
	for (const auto player : { &host, &bob, &carol }) {
		give(*player);
	}
	const std::vector<std::uint16_t> whole{ 15, 20, 22, 25, 30, 32, 34, 36, 38, 40, 50, 60, 65, 70, 89, 90, 100, 150, 200 };
	for (const auto stage : { 15, 20, 22, 25 }) {
		host.Stage(MQ102, static_cast<std::uint16_t>(stage));
		bob.Stage(MQ102, static_cast<std::uint16_t>(stage));
	}
	host.Stage(CODSWORTH, 50);
	for (const auto stage : { 32, 34, 36, 38 }) {
		host.Stage(MQ102, static_cast<std::uint16_t>(stage));
	}
	host.Stage(CODSWORTH, 200);
	for (const auto stage : { 60, 65, 70 }) {
		host.Stage(MQ102, static_cast<std::uint16_t>(stage));
	}
	host.Stage(CONCORD_AREA, 5);
	for (const auto stage : { 90, 100, 150 }) {
		host.Stage(MQ102, static_cast<std::uint16_t>(stage));
	}
	host.Stage(CONCORD_AREA, 50);
	host.Stage(CONCORD_AREA, 200);
	REQUIRE(PastTheVault(host) == whole);

	REQUIRE(host.Join());
	Settled(s);
	REQUIRE(bob.Join());
	s.PlayFor(60s);
	CHECK(PastTheVault(bob) == whole);
	CHECK(bob.Quests().WaitingCount() == 0);
	CHECK(!bob.Quests().Of(MQ102).running);
	REQUIRE(carol.Join());
	s.PlayFor(60s);
	CHECK(PastTheVault(carol) == whole);
	CHECK(carol.Quests().WaitingCount() == 0);
}

TEST("sim quests: a save an older version left with Out of Time cut short has it completed at the next join, once, none of the skipped stages run; four players, one joins late; one with nothing missed gets nothing, and Tactical Thinking, which the Brotherhood's enemy lost, stays as it ended")
{
	Session s{ SharedStory() };
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");      // broken as the maintainer's save was
	auto&   carol = s.Player("Carol");  // broken the same way, joins last
	auto&   dave = s.Player("Dave");    // did all the host did
	GiveQuests({ &host, &bob, &carol, &dave });
	const std::set<std::uint16_t> whole{ 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 15, 20, 22, 25, 30, 32, 34, 36, 38, 40, 50, 60, 65, 70, 200, 1000 };
	const auto give = [&](Client& a_player, std::set<std::uint16_t> a_done) {
		InTheVault(a_player, {});
		a_player.Quests().opening = false;
		auto quest = a_player.Quests().Of(MQ102);
		quest.stages.insert(1000);
		quest.done = std::move(a_done);
		quest.current = 1000;
		quest.running = false;
		quest.started = true;
		quest.open = { 20 };
		quest.completes = { 65 };
		quest.shutDown = 1000;
		quest.runOnce = true;
		quest.type = StageLog::MAIN_QUEST;
		quest.completed = quest.done.contains(65);
		quest.active = !quest.completed;
		a_player.GiveQuest(MQ102, quest);
	};
	// Read in the maintainer's game after the live play, and made again on the rig: at 1000, stopped, 20 shown, 30 to 88 not done.
	const std::set<std::uint16_t> broken{ 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 15, 20, 22, 25, 200, 1000 };
	give(host, whole);
	give(bob, broken);
	give(carol, broken);
	give(dave, whole);
	// Bob is the Brotherhood's enemy: BoSKickOutScript stops a BoS202 below its 10 (one at 10 or above it fails). The host did it (255) and went on (300).
	constexpr std::uint32_t BOS202 = 0x000537FF;
	const auto              thinking = [&](Client& a_player, std::set<std::uint16_t> a_done) {
		Quest quest;
		quest.story = true;
		quest.stages = { 0, 10, 20, 255, 300, 1000 };
		quest.done = std::move(a_done);
		quest.current = 1000;
		quest.started = true;
		quest.open = { 10 };
		quest.completes = { 255 };
		quest.shutDown = 1000;
		quest.runOnce = true;
		quest.type = 2;
		quest.completed = quest.done.contains(255);
		a_player.GiveQuest(BOS202, quest);
	};
	thinking(host, { 0, 10, 20, 255, 300, 1000 });
	thinking(bob, { 0, 1000 });
	const auto old = bob.Quests().Save();
	// The goal can't be ticked on it: the engine's setter does nothing on a quest that isn't running.
	bob.Quests().ConsoleCompleteObjective(MQ102, 20);
	REQUIRE(bob.Quests().Of(MQ102).open.contains(20));
	REQUIRE(host.Join());
	Settled(s);
	for (const auto player : { &bob, &dave }) {
		REQUIRE(player->Join());
	}
	s.PlayFor(30s);
	REQUIRE(carol.Join());
	s.PlayFor(30s);
	const auto mended = [&](Client& a_player) {
		const auto& quest = a_player.Quests().Of(MQ102);
		CHECK(quest.completed);
		CHECK(!quest.active);
		CHECK(quest.xp == 1);
		CHECK(quest.done == broken);  // none of the skipped scripts ran
		CHECK(!quest.running);
		CHECK(a_player.Quests().WaitingCount() == 0);
		CHECK(a_player.Quests().completed == 0);  // not told to the others as this player's own
	};
	mended(bob);
	mended(carol);
	CHECK(!bob.Quests().Of(BOS202).completed);
	CHECK(bob.Quests().Of(BOS202).xp == 0);
	CHECK(!bob.Quests().Has(BOS202, 255));
	CHECK(dave.Quests().Of(MQ102).xp == 0);
	CHECK(host.Quests().Of(MQ102).xp == 0);

	// Joining again gives nothing more. Nor does a load of a save made since. One from before has neither the XP nor the
	// completion, and gets both back.
	const auto since = bob.Quests().Save();
	bob.Leave();
	s.PlayFor(5s);
	REQUIRE(bob.Join());
	s.PlayFor(30s);
	mended(bob);
	bob.Leave();
	bob.Quests().Load(since);
	REQUIRE(bob.Join());
	s.PlayFor(30s);
	mended(bob);
	bob.Leave();
	bob.Quests().Load(old);
	CHECK(bob.Quests().Of(MQ102).xp == 0);
	REQUIRE(bob.Join());
	s.PlayFor(30s);
	mended(bob);
}

TEST("sim quests: with a shared story, the host's talk with Codsworth and his search reach a friend once they are out of the vault, and a late joiner too; the vault stays each player's")
{
	Session s{ SharedStory() };
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	auto&   carol = s.Player("Carol");
	auto&   old = s.Player("Old");  // an older version's game: it reports the vault's stages, which 0.9.0 stopped sharing
	GiveQuests({ &host, &bob, &carol });
	InTheVault(host, { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 });
	host.Quests().opening = false;
	InTheVault(bob, { 0, 1, 2 });
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	Settled(s);
	CHECK(host.Quests().baselined == 1);  // its 10; not the vault's 0 to 9

	Sanctuary(s, host);
	REQUIRE(old.Join());
	old.Stage(MQ102, 4);      // the Pip-Boy's effect
	old.Stage(VAULT111, 40);  // into the cryopod
	s.PlayFor(10s);
	CHECK((Done(bob, MQ102) == Stages{ 0, 1, 2 }));  // still in the vault: it all waits
	CHECK(bob.Quests().openingDropped == 0);         // the server refuses the old game's vault stages

	// Handed them all the same (a server that passes every stage on), a game drops them, not keeping them for later.
	bob.Quests().Apply(Protocol::QuestStage{ MQ102, 4, old.Id() }, true);
	bob.Quests().Apply(Protocol::QuestStage{ VAULT111, 40, old.Id() }, true);
	CHECK((Done(bob, MQ102) == Stages{ 0, 1, 2 }));
	CHECK(bob.Quests().openingDropped == 2);

	Reach(bob, MQ102, { 3, 4, 5, 6, 7, 8, 9 });
	OutOfTheVault(bob);
	s.PlayFor(30s);
	CHECK(PastTheVault(bob) == OUT_OF_SANCTUARY);
	CHECK(Order(bob, CODSWORTH) == CODSWORTH_SEARCH);
	CHECK(Done(bob, VAULT111).empty());
	CHECK(Done(host, VAULT111).empty());
	CHECK(bob.Quests().WaitingCount() == 0);
	CHECK(bob.Quests().Skipped().empty());

	// Carol joins later, a new character in the vault: she plays it herself, then catches up from the session.
	InTheVault(carol, { 0, 1 });
	REQUIRE(carol.Join());
	s.PlayFor(8s);
	CHECK((Done(carol, MQ102) == Stages{ 0, 1 }));
	Reach(carol, MQ102, { 2, 3, 4, 5, 6, 7, 8, 9 });
	OutOfTheVault(carol);
	s.PlayFor(30s);
	CHECK(PastTheVault(carol) == OUT_OF_SANCTUARY);
	CHECK(Order(carol, CODSWORTH) == CODSWORTH_SEARCH);
	CHECK(Done(carol, VAULT111).empty());
	CHECK(carol.Quests().Skipped().empty());
}

TEST("sim quests: with a shared story, a friend's teleport into the Institute waits while your game is in the opening, though you stand beside them, and takes you along once you are out of the vault")
{
	Session s{ SharedStory() };
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	GiveQuests({ &host, &bob });
	InTheVault(host, { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 });
	host.Quests().opening = false;
	InTheVault(bob, { 0, 1, 2 });
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	host.Move(1000.0f, 1000.0f);
	bob.Move(1200.0f, 1000.0f);
	Settled(s);

	Reach(host, MQ206, { 500, 1000, 1050, 1200 });
	s.PlayFor(15s);
	CHECK(Done(bob, MQ206).empty());  // still in the vault: the vault's own scripts have the screen and the controls
	CHECK(bob.Quests().moved == 0);
	CHECK(bob.Quests().Controls());

	Reach(bob, MQ102, { 3, 4, 5, 6, 7, 8, 9 });
	OutOfTheVault(bob);
	s.PlayFor(30s);
	CHECK((Order(bob, MQ206) == std::vector<std::uint16_t>{ 500, 1000, 1050, 1200 }));
	CHECK(bob.Quests().Controls());
	CHECK(!bob.Quests().Locked());
	CHECK(bob.Quests().Skipped().empty());
}

TEST("sim quests: with a shared story, a friend's talk with Codsworth starts his search scene in the host's game too, and the friend's stages carry the host through it instead of the scene holding them back")
{
	Session s{ SharedStory() };
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	BothOut(s, host, bob);

	const auto step = [&](std::uint32_t a_quest, std::uint16_t a_stage) {
		bob.Stage(a_quest, a_stage);
		s.PlayFor(3s);
	};
	step(MQ102, 15);
	step(MQ102, 20);
	step(MQ102, 22);
	step(MQ102, 25);
	step(CODSWORTH, 50);  // the talk: set here, its script starts the search with the host's player in it
	CHECK(Done(host, MQ102).contains(30));
	CHECK(host.Quests().PlayerScene() == SEARCH_SCENE);
	CHECK(host.Quests().SessionScene() == SEARCH_SCENE);  // the session's, not the host's own: it holds nothing back
	// Codsworth searches the houses in Bob's game; 0.9.2 held these back as long as the host was in the scene, which
	// only 40 ends (it sets Codsworth's 100): the host had to follow Codsworth through the search themselves.
	step(MQ102, 32);
	CHECK(Done(host, MQ102).contains(32));
	step(MQ102, 34);
	step(MQ102, 36);
	step(MQ102, 38);  // its script sets 40, whose sets his 100, which stops the scene
	CHECK(Done(host, MQ102).contains(40));
	CHECK(Done(host, CODSWORTH).contains(100));
	CHECK(host.Quests().PlayerScene() == 0);
	CHECK(host.Quests().SessionScene() == 0);
	step(CODSWORTH, 200);
	step(MQ102, 60);
	s.PlayFor(10s);
	CHECK(PastTheVault(host) == OUT_OF_SANCTUARY);
	CHECK(Order(host, CODSWORTH) == CODSWORTH_SEARCH);
	CHECK(host.Quests().WaitingCount() == 0);
	CHECK(host.Quests().Skipped().empty());
	CHECK(bob.Quests().PlayerScene() == 0);  // nothing came back to Bob as the host's
}

TEST("sim quests: with a shared story, a friend whose connection drops in the middle of the host's Codsworth search is still carried through it once back")
{
	Session s{ SharedStory() };
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	BothOut(s, host, bob);

	const auto step = [&](std::uint32_t a_quest, std::uint16_t a_stage) {
		host.Stage(a_quest, a_stage);
		s.PlayFor(3s);
	};
	step(MQ102, 15);
	step(MQ102, 20);
	step(MQ102, 22);
	step(MQ102, 25);
	step(CODSWORTH, 50);  // the search starts in Bob's game too, Bob in it
	CHECK(bob.Quests().SessionScene() == SEARCH_SCENE);

	// A Steam hiccup: Bob's session ends and is made again, his player still in the search scene. Taken for his own
	// then, it would hold the rest of the search back again, and only its end (40) ends it.
	bob.LoseConnection();
	s.PlayFor(5s);
	REQUIRE(bob.Join());
	s.PlayFor(3s);
	CHECK(bob.Quests().SessionScene() == SEARCH_SCENE);
	step(MQ102, 32);
	CHECK(Done(bob, MQ102).contains(32));  // as it comes, not held back
	step(MQ102, 34);
	step(MQ102, 36);
	step(MQ102, 38);
	CHECK(Done(bob, MQ102).contains(40));
	CHECK(bob.Quests().PlayerScene() == 0);
	step(CODSWORTH, 200);
	step(MQ102, 60);
	s.PlayFor(30s);
	CHECK(PastTheVault(bob) == OUT_OF_SANCTUARY);
	CHECK(Order(bob, CODSWORTH) == CODSWORTH_SEARCH);
	CHECK(bob.Quests().PlayerScene() == 0);
	CHECK(bob.Quests().WaitingCount() == 0);
}

TEST("sim quests: with a shared story, a scene the host walks into right after a friend's stage came is the host's own: the friend's next stages wait for it")
{
	Session s{ SharedStory() };
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	BothOut(s, host, bob);

	bob.Stage(MQ102, 15);
	s.PlayFor(3s);
	REQUIRE(Done(host, MQ102).contains(15));
	host.Quests().EnterScene(OWN_SCENE, MQ103);  // a moment after it: Preston's, not anything 15 started
	s.PlayFor(1s);
	CHECK(host.Quests().SessionScene() == 0);
	bob.Stage(MQ102, 20);
	s.PlayFor(5s);
	CHECK(!Done(host, MQ102).contains(20));  // not in the middle of the host's own scene

	host.Quests().LeaveScene();
	s.PlayFor(5s);
	CHECK(Done(host, MQ102).contains(20));
	CHECK(host.Quests().WaitingCount() == 0);
}

TEST("sim quests: with a shared story, the host's own scene still holds a friend's Codsworth search back until they are out of it")
{
	Session s{ SharedStory() };
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	BothOut(s, host, bob);

	host.Quests().EnterScene(OWN_SCENE, MQ103);  // the host walked into a scene of their own, of a quest nothing moves
	Sanctuary(s, bob);
	CHECK(PastTheVault(host).empty());
	CHECK(host.Quests().SessionScene() == 0);
	CHECK(host.Quests().WaitingCount() == 15);  // 12 of Out of Time and 3 of Codsworth's

	host.Quests().LeaveScene();
	s.PlayFor(30s);
	CHECK(PastTheVault(host) == OUT_OF_SANCTUARY);
	CHECK(Order(host, CODSWORTH) == CODSWORTH_SEARCH);
	CHECK(host.Quests().PlayerScene() == 0);  // the search scene started here by Codsworth's 50 and was stopped by his 100
	CHECK(host.Quests().WaitingCount() == 0);
}

TEST("sim quests: with each player's own story, a friend's Codsworth search never reaches the host's Out of Time")
{
	Session s;  // sStory = own
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	BothOut(s, host, bob);

	Sanctuary(s, bob);
	s.PlayFor(10s);
	CHECK(PastTheVault(host).empty());  // the host talks to Codsworth and follows him around Sanctuary themselves
	CHECK(Done(host, CODSWORTH).empty());
	CHECK(host.Quests().WaitingCount() == 0);
}

// ---- a quest the host starts long after its first stages ------------------------------------------------

namespace
{
	// Sanctuary (Min01, 0005DEE4) as the game shows it: no objective before 1000. Its 100 puts the settlers in the workshop
	// and its 230 is Preston's talk over; its people's lines ask for both.
	Quest SanctuaryFromTheMuseum()
	{
		Quest quest;
		quest.stages = { 50, 100, 110, 200, 205, 230, 250, 1000, 1010 };
		quest.quiet = { 50, 100, 110, 200, 205, 230, 250 };
		quest.running = true;
		return quest;
	}
}

TEST("sim quests: when the host's player starts a quest whose first stages are long done, friends get those too, a late joiner as well, and nothing before the start")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	auto&   carol = s.Player("Carol");
	GiveQuests({ &host, &bob, &carol });
	for (const auto player : { &host, &bob, &carol }) {
		player->GiveQuest(MIN01, SanctuaryFromTheMuseum());
	}
	host.Stage(MIN01, 50);  // before the session
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	Settled(s);

	for (const auto stage : std::initializer_list<std::uint16_t>{ 100, 110, 200, 205, 230 }) {
		host.Stage(MIN01, stage);
	}
	s.PlayFor(90s);  // the host walks about: longer than StageLog::Unstarted keeps a stage
	CHECK(Done(bob, MIN01).empty());  // the game's own doing so far, as far as the session knows

	host.Stage(MIN01, 250);
	host.Stage(MIN01, 1000);
	s.PlayFor(20s);
	const Stages all{ 50, 100, 110, 200, 205, 230, 250, 1000 };
	CHECK(Done(bob, MIN01) == all);
	CHECK((Order(bob, MIN01) == std::vector<std::uint16_t>{ 50, 100, 110, 200, 205, 230, 250, 1000 }));

	REQUIRE(carol.Join());
	s.PlayFor(20s);
	CHECK(Done(carol, MIN01) == all);

	host.Stage(MIN01, 1010);
	s.PlayFor(5s);
	CHECK(bob.Quests().Has(MIN01, 1010));
	CHECK(carol.Quests().Has(MIN01, 1010));
}

TEST("sim quests: a quest a friend starts doesn't bring the friends what the host's game had done in it by itself")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	auto&   carol = s.Player("Carol");
	GiveQuests({ &host, &bob, &carol });
	for (const auto player : { &host, &bob, &carol }) {
		player->GiveQuest(MIN01, SanctuaryFromTheMuseum());
	}
	host.Stage(MIN01, 50);
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	REQUIRE(carol.Join());
	Settled(s);
	s.PlayFor(90s);
	bob.Stage(MIN01, 1000);
	s.PlayFor(10s);
	CHECK(host.Quests().Has(MIN01, 1000));
	host.Stage(MIN01, 1010);
	s.PlayFor(10s);
	CHECK((Done(bob, MIN01) == Stages{ 1000, 1010 }));
	CHECK((Done(carol, MIN01) == Stages{ 1000, 1010 }));
}

namespace
{
	// The host does the quest's first two stages long before its third starts it, with Bob in the session and Carol joining after.
	// Bob's game must then stand where Carol's does, whose stages are a catch-up from the session's list.
	void EarlyStages(Session& a_session, Client& host, Client& bob, Client& carol, std::uint32_t a_id, const Quest& a_quest)
	{
		for (const auto player : { &host, &bob, &carol }) {
			player->GiveQuest(a_id, a_quest);
		}
		REQUIRE(host.Join());
		REQUIRE(bob.Join());
		Settled(a_session);
		auto it = a_quest.stages.begin();
		host.Stage(a_id, *it++);
		host.Stage(a_id, *it++);
		a_session.PlayFor(90s);
		CHECK(Done(bob, a_id).empty());
		host.Stage(a_id, *it);
		a_session.PlayFor(20s);
		REQUIRE(carol.Join());
		a_session.PlayFor(20s);
	}

	Quest EarlyQuest(std::initializer_list<std::uint16_t> a_stages)
	{
		auto quest = NotStarted(a_stages);
		quest.running = true;
		quest.quiet = { *a_stages.begin(), *(a_stages.begin() + 1) };
		return quest;
	}
}

TEST("sim quests: an early stage that takes something from the player is never set in a friend's game, there from the start or late")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	auto&   carol = s.Player("Carol");
	constexpr std::uint32_t V81_03 = 0x00033527;  // its 3 takes caps or items (StageRules: kPays)
	EarlyStages(s, host, bob, carol, V81_03, EarlyQuest({ 3, 20, 30 }));
	for (const auto player : { &bob, &carol }) {
		CHECK((Order(*player, V81_03) == std::vector<std::uint16_t>{ 20, 30 }));
		CHECK(player->Quests().paid == 0);
	}
	CHECK(host.Quests().paid == 1);
}

TEST("sim quests: an early stage that turns a faction on the player waits while any of it is near, though the host stands right there")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	auto&   carol = s.Player("Carol");
	auto    quest = EarlyQuest({ 5, 10, 20 });
	quest.hostile = { 10 };
	bob.Quests().factionNear = true;
	carol.Quests().factionNear = true;
	EarlyStages(s, host, bob, carol, SIDE2, quest);
	for (const auto player : { &bob, &carol }) {
		CHECK((Done(*player, SIDE2) == Stages{ 5 }));  // the quest waits with it
		player->Quests().factionNear = false;
	}
	s.PlayFor(20s);
	for (const auto player : { &bob, &carol }) {
		CHECK((Order(*player, SIDE2) == std::vector<std::uint16_t>{ 5, 10, 20 }));
	}
}

TEST("sim quests: an early stage that ends the quest leaves a friend in the session where a catch-up leaves a late one")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	auto&   carol = s.Player("Carol");
	auto    quest = EarlyQuest({ 5, 10, 20 });
	quest.stops = { 10 };  // the quest failed, and the host took it up again at 20
	EarlyStages(s, host, bob, carol, SIDE2, quest);
	CHECK(Order(bob, SIDE2) == Order(carol, SIDE2));
	CHECK(bob.Quests().Of(SIDE2).running == carol.Quests().Of(SIDE2).running);
	CHECK(bob.Quests().WaitingCount() == carol.Quests().WaitingCount());
	CHECK((Order(bob, SIDE2) == std::vector<std::uint16_t>{ 5, 10 }));  // not started over
}

TEST("sim quests: a quest that only ran in the background, which the host never took up, reaches nobody, a late friend neither")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	auto&   carol = s.Player("Carol");
	for (const auto player : { &host, &bob, &carol }) {
		player->GiveQuest(SIDE2, EarlyQuest({ 5, 10, 20 }));
	}
	host.Stage(SIDE2, 5);
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	Settled(s);
	host.Stage(SIDE2, 10);
	s.PlayFor(3min);
	REQUIRE(carol.Join());
	s.PlayFor(20s);
	CHECK(Done(bob, SIDE2).empty());
	CHECK(Done(carol, SIDE2).empty());
	CHECK(host.Quests().reported == 0);
}

// ---- a stage done moments after a friend's --------------------------------------------------------------

TEST("sim quests: a step a player does within moments of a friend's reaches all three players, and what comes after it in order")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	auto&   carol = s.Player("Carol");
	GiveQuests({ &host, &bob, &carol });
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	REQUIRE(carol.Join());
	Settled(s);

	host.Stage(SIDE, 10);
	for (int i = 0; i < 40 && !bob.Quests().Has(SIDE, 10); ++i) {
		s.PlayFor(250ms);
	}
	REQUIRE(bob.Quests().Has(SIDE, 10));
	bob.Stage(SIDE, 20);  // Bob stood right at it
	s.PlayFor(4s);
	bob.Stage(SIDE, 30);  // done past the moments after the host's, but while 20 is held
	s.PlayFor(15s);
	CHECK((Order(host, SIDE) == std::vector<std::uint16_t>{ 10, 20, 30 }));
	CHECK((Order(carol, SIDE) == std::vector<std::uint16_t>{ 10, 20, 30 }));
}

TEST("sim quests: a late third player's quick step after the catch-up reaches the others")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	auto&   carol = s.Player("Carol");
	GiveQuests({ &host, &bob, &carol });
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	Settled(s);
	host.Stage(SIDE, 10);
	host.Stage(SIDE, 20);
	s.PlayFor(5s);
	REQUIRE(carol.Join());
	for (int i = 0; i < 120 && !carol.Quests().Has(SIDE, 20); ++i) {
		s.PlayFor(250ms);
	}
	REQUIRE(carol.Quests().Has(SIDE, 20));
	carol.Stage(SIDE, 30);
	s.PlayFor(15s);
	CHECK(host.Quests().Has(SIDE, 30));
	CHECK(bob.Quests().Has(SIDE, 30));
}

TEST("sim quests: what a friend's stage's script sets by itself in every game is reported by nobody but the player who did it")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	auto&   carol = s.Player("Carol");
	GiveQuests({ &host, &bob, &carol });
	for (const auto player : { &host, &bob, &carol }) {
		auto quest = Started({ 10, 20, 30 });
		quest.starts = { { 10, { SIDE, 20 } } };  // 10's script sets 20
		player->GiveQuest(SIDE, quest);
	}
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	REQUIRE(carol.Join());
	Settled(s);
	host.Stage(SIDE, 10);
	s.PlayFor(20s);
	CHECK((Done(bob, SIDE) == Stages{ 10, 20 }));
	CHECK((Done(carol, SIDE) == Stages{ 10, 20 }));
	CHECK(host.Quests().reported == 2);
	CHECK(bob.Quests().reported == 0);
	CHECK(carol.Quests().reported == 0);
}

TEST("sim quests: a stage a friend's script sets in one game only, by what is true there alone, reaches the others some seconds later as that player's")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	auto&   carol = s.Player("Carol");
	GiveQuests({ &host, &bob, &carol });
	auto quest = Started({ 5, 10, 20 });
	host.GiveQuest(SIDE2, quest);
	carol.GiveQuest(SIDE2, quest);
	quest.starts = { { 5, { SIDE2, 10 } } };  // 5's script sets 10 where a condition holds: in Bob's game, not in the host's or Carol's
	bob.GiveQuest(SIDE2, quest);
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	REQUIRE(carol.Join());
	Settled(s);

	host.Stage(SIDE2, 5);
	s.PlayFor(3s);
	REQUIRE(bob.Quests().Has(SIDE2, 10));
	CHECK(!host.Quests().Has(SIDE2, 10));  // held: the host's game may still say it did the same
	s.PlayFor(12s);
	// It didn't, so the session goes on to 10, as it always did for a script that takes longer than the 3 s.
	CHECK(host.Quests().Has(SIDE2, 10));
	CHECK(carol.Quests().Has(SIDE2, 10));
	CHECK(bob.Quests().reported == 1);

	// Where the host's script set another stage instead, Bob's stays his own.
	Session t;
	auto&   host2 = t.Host();
	auto&   dave = t.Player("Dave");
	quest.starts = { { 5, { SIDE2, 20 } } };
	host2.GiveQuest(SIDE2, quest);
	quest.starts = { { 5, { SIDE2, 10 } } };
	dave.GiveQuest(SIDE2, quest);
	REQUIRE(host2.Join());
	REQUIRE(dave.Join());
	Settled(t);
	host2.Stage(SIDE2, 5);
	t.PlayFor(15s);
	CHECK(!host2.Quests().Has(SIDE2, 10));
	CHECK(dave.Quests().reported == 0);
}

// ---- a joiner ahead of the session ----------------------------------------------------------------------

TEST("sim quests: a joiner a stage ahead who does the next one brings the stage between to the host, and to a third player who joins later")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	auto&   carol = s.Player("Carol");
	GiveQuests({ &host, &bob, &carol });
	host.Stage(SIDE, 10);
	bob.Stage(SIDE, 10);
	bob.Stage(SIDE, 20);
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	Settled(s);
	CHECK((Done(host, SIDE) == Stages{ 10 }));  // what Bob did before he joined stays his...

	bob.Stage(SIDE, 30);
	s.PlayFor(10s);
	CHECK((Order(host, SIDE) == std::vector<std::uint16_t>{ 10, 20, 30 }));  // ... until he moves the quest on

	REQUIRE(carol.Join());
	s.PlayFor(20s);
	CHECK((Order(carol, SIDE) == std::vector<std::uint16_t>{ 10, 20, 30 }));
	CHECK((Order(bob, SIDE) == std::vector<std::uint16_t>{ 10, 20, 30 }));  // nothing twice

	carol.Stage(SIDE, 40);
	s.PlayFor(10s);
	CHECK(host.Quests().Has(SIDE, 40));
	CHECK(bob.Quests().Has(SIDE, 40));
}

// ---- a lower stage play sets after a higher one ---------------------------------------------------------

TEST("sim quests: a lower stage a player did after a higher one is done in the others' games too, but not where the quest is further on")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	auto&   carol = s.Player("Carol");
	GiveQuests({ &host, &bob, &carol });
	for (const auto player : { &host, &bob, &carol }) {
		player->GiveQuest(SIDE, Started({ 10, 20, 30, 40, 50 }));
	}
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	Settled(s);

	bob.Stage(SIDE, 30);
	s.PlayFor(8s);
	bob.Stage(SIDE, 10);  // a talk he had left for later
	s.PlayFor(8s);
	CHECK((Order(host, SIDE) == std::vector<std::uint16_t>{ 30, 10 }));

	REQUIRE(carol.Join());
	s.PlayFor(20s);
	CHECK((Done(carol, SIDE) == Stages{ 10, 30 }));  // late: both, from the session

	// The host and Carol are at 40, further than Bob's own reports went (30): his 20 is passed there.
	host.Stage(SIDE, 40);
	s.PlayFor(8s);
	bob.Stage(SIDE, 20);
	s.PlayFor(8s);
	CHECK(!host.Quests().Has(SIDE, 20));
	CHECK(!carol.Quests().Has(SIDE, 20));
	CHECK(host.Quests().WaitingCount() == 0);
	CHECK(carol.Quests().WaitingCount() == 0);
}

TEST("sim quests: a quest's early stages, told as the host starts it, are never taken for steps done after the one that started it")
{
	// Holds with only the stages of the last minute told, and with all of them (StageLog::HostStarts).
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	auto&   carol = s.Player("Carol");
	GiveQuests({ &host, &bob, &carol });
	auto quest = NotStarted({ 5, 10, 20, 30, 40 });
	quest.running = true;
	quest.quiet = { 5, 10, 20 };
	host.GiveQuest(SIDE2, quest);
	bob.GiveQuest(SIDE2, quest);
	carol.GiveQuest(SIDE2, quest);
	carol.Stage(SIDE2, 30);  // Carol's own save is there already, without the early ones
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	REQUIRE(carol.Join());
	Settled(s);

	host.Stage(SIDE2, 5);
	host.Stage(SIDE2, 10);
	s.PlayFor(90s);
	host.Stage(SIDE2, 20);
	s.PlayFor(5s);
	host.Stage(SIDE2, 30);
	s.PlayFor(20s);
	const auto order = Order(bob, SIDE2);
	CHECK(std::ranges::is_sorted(order));
	CHECK((!order.empty() && order.back() == 30));
	CHECK((Order(carol, SIDE2) == std::vector<std::uint16_t>{ 30 }));  // past them: not run after her 30

	host.Stage(SIDE2, 40);
	s.PlayFor(10s);
	CHECK(bob.Quests().Has(SIDE2, 40));
	CHECK((Order(carol, SIDE2) == std::vector<std::uint16_t>{ 30, 40 }));
}

// ---- the host drops out just after doing a stage and is back within a minute ----------------------------

TEST("sim quests: what the host did just before dropping out, lost on the way, reaches both friends who stayed once, as caught up, and leaves neither quest stuck")
{
	Session s{ SharedStory() };
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	auto&   carol = s.Player("Carol");
	GiveQuests({ &host, &bob, &carol });
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	REQUIRE(carol.Join());
	host.Move(1000.0f, 1000.0f);
	bob.Move(1200.0f, 1000.0f);     // beside the host
	carol.Move(50000.0f, 1000.0f);  // across the map
	Settled(s);

	host.faults = { .drop = 1.0, .reliableToo = true };  // the link is dying: sent, never arrives
	host.Stage(SIDE, 10);
	host.Stage(MS17, 150);  // moves the player, and starts nothing the story needs
	Reach(host, MQ206, { 500, 1000, 1050, 1200 });  // the way into the Institute: nothing else starts it
	s.PlayFor(1s);
	host.LoseConnection();
	host.faults = {};
	s.PlayFor(20s);
	for (const auto player : { &bob, &carol }) {
		REQUIRE(!player->Quests().Has(SIDE, 10));
	}
	REQUIRE(host.Join());
	host.Move(1000.0f, 1000.0f);
	s.PlayFor(40s);
	for (const auto player : { &bob, &carol }) {
		CHECK((Order(*player, SIDE) == std::vector<std::uint16_t>{ 10 }));
		// The trip is over: nobody is moved for it, beside the host or not, nor asked to come.
		CHECK((player->Quests().Skipped() == History{ { MS17, 150 } }));
		// The way into the Institute is needed: each is warned, then taken there, and has their controls back.
		REQUIRE(player->Quests().Notices().size() == 1);
		CHECK(player->Quests().Notices()[0].starts_with("Catching up with your friends' story in 10 s"));
		CHECK((Order(*player, MQ206) == std::vector<std::uint16_t>{ 500, 1000, 1050, 1200 }));
		CHECK(player->Quests().Controls());
		CHECK(!player->Quests().Locked());
	}

	// Both quests go on in both games.
	host.Stage(SIDE, 20);
	host.Stage(MS17, 315);
	s.PlayFor(5s);
	for (const auto player : { &bob, &carol }) {
		CHECK((Order(*player, SIDE) == std::vector<std::uint16_t>{ 10, 20 }));
		CHECK((Order(*player, MS17) == std::vector<std::uint16_t>{ 315 }));
		CHECK(player->Quests().WaitingCount() == 0);
	}
}

TEST("sim quests: what the host does while their connection is down is still just done when it is back, and the catch-up after it brings it to nobody twice")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	auto&   carol = s.Player("Carol");
	GiveQuests({ &host, &bob, &carol });
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	REQUIRE(carol.Join());
	host.Move(1000.0f, 1000.0f);
	bob.Move(1200.0f, 1000.0f);
	carol.Move(50000.0f, 1000.0f);
	Settled(s);

	host.LoseConnection();
	host.Stage(SIDE, 10);
	host.Stage(MS17, 150);
	s.PlayFor(20s);
	REQUIRE(host.Join());
	host.Move(1000.0f, 1000.0f);
	s.PlayFor(20s);
	CHECK((Order(bob, MS17) == std::vector<std::uint16_t>{ 150 }));  // moved along, beside the host
	CHECK(bob.Quests().moved == 1);
	CHECK((Order(bob, SIDE) == std::vector<std::uint16_t>{ 10 }));
	CHECK((Order(carol, SIDE) == std::vector<std::uint16_t>{ 10 }));
	REQUIRE(carol.Quests().Notices().size() == 1);
	CHECK(carol.Quests().Notices()[0].starts_with("Going into"));  // offered to come, as when it is just done
	CHECK(!carol.Quests().Has(MS17, 150));
}

// ---- goals done in any order ----------------------------------------------------------------------

namespace
{
	constexpr std::uint32_t RELICS = 0x00035D03;  // FFDiamondCity06: a ball (20), a mitt (30) and a card (40), then 50

	// Three goals shown at once by 10, each closed by its own stage, and the next step once all three are done here: the
	// Grand Tour's flags work the same way.
	Quest Relics()
	{
		auto quest = Started({ 10, 20, 30, 40, 50 });
		quest.shows = { { 10, { 10, 20, 30 } } };
		quest.closes = { { 20, { 10 } }, { 30, { 20 } }, { 40, { 30 } } };
		quest.counted = { 20, 30, 40 };
		quest.afterCount = 50;
		return quest;
	}
}

TEST("sim quests: three players each do one of three goals, the last-numbered first, and every game counts all three")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	auto&   cara = s.Player("Cara");
	for (const auto player : { &host, &bob, &cara }) {
		player->GiveQuest(RELICS, Relics());
		player->Stage(RELICS, 10);
		REQUIRE(player->Join());
	}
	Settled(s);

	cara.Stage(RELICS, 40);
	s.PlayFor(5s);
	REQUIRE(Done(host, RELICS).contains(40));
	REQUIRE(Done(bob, RELICS).contains(40));
	bob.Stage(RELICS, 20);  // below the stage every game stands at
	s.PlayFor(5s);
	CHECK(Done(host, RELICS).contains(20));
	CHECK(Done(cara, RELICS).contains(20));
	host.Stage(RELICS, 30);
	s.PlayFor(5s);
	for (const auto player : { &host, &bob, &cara }) {
		CHECK((Done(*player, RELICS) == Stages{ 10, 20, 30, 40, 50 }));
		CHECK(player->Quests().Of(RELICS).open.empty());
		CHECK(player->Quests().WaitingCount() == 0);
	}
}

TEST("sim quests: a friend's lower goal is still passed in a game that settled that goal another way")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	auto    settles = Relics();
	settles.closes[40] = { 10, 30 };  // here 40 closes the ball's goal as well
	host.GiveQuest(RELICS, std::move(settles));
	bob.GiveQuest(RELICS, Relics());
	for (const auto player : { &host, &bob }) {
		player->Stage(RELICS, 10);
		REQUIRE(player->Join());
	}
	Settled(s);

	host.Stage(RELICS, 40);
	s.PlayFor(5s);
	bob.Stage(RELICS, 20);
	s.PlayFor(5s);
	CHECK(!Done(host, RELICS).contains(20));
	CHECK(host.Quests().WaitingCount() == 0);
}

TEST("sim quests: a friend who joins past a goal the host has done, with that goal still open, catches up on it")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	for (const auto player : { &host, &bob }) {
		player->GiveQuest(RELICS, Relics());
		player->Stage(RELICS, 10);
	}
	host.Stage(RELICS, 20);
	bob.Stage(RELICS, 40);  // before they met, or in an older version
	REQUIRE(host.Join());
	s.PlayFor(10s);
	REQUIRE(bob.Join());
	s.PlayFor(15s);
	CHECK(Done(bob, RELICS).contains(20));
	CHECK((bob.Quests().Of(RELICS).open == std::set<std::uint16_t>{ 20 }));
}

TEST("sim quests: a goal a friend does after a higher one stays passed where it is closed already, and is taken where it is open")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	auto&   cara = s.Player("Cara");
	auto    settles = Relics();
	settles.closes[40] = { 10, 30 };  // in the host's game 40 closes the ball's goal as well
	host.GiveQuest(RELICS, std::move(settles));
	bob.GiveQuest(RELICS, Relics());
	cara.GiveQuest(RELICS, Relics());
	for (const auto player : { &host, &bob, &cara }) {
		player->Stage(RELICS, 10);
		REQUIRE(player->Join());
	}
	Settled(s);

	bob.Stage(RELICS, 40);
	s.PlayFor(5s);
	REQUIRE(host.Quests().Has(RELICS, 40));
	bob.Stage(RELICS, 20);  // the same player, after his 40: StageLog::PlayedBack says it comes after
	s.PlayFor(5s);
	CHECK(!host.Quests().Has(RELICS, 20));  // the closed goal wins (StageRules::OPEN_GOALS)
	CHECK(host.Quests().WaitingCount() == 0);
	CHECK((Order(cara, RELICS) == std::vector<std::uint16_t>{ 10, 40, 20 }));

	bob.Stage(RELICS, 30);  // a goal open everywhere is taken by all
	s.PlayFor(5s);
	CHECK(host.Quests().Has(RELICS, 30));
	CHECK(cara.Quests().Has(RELICS, 30));
	CHECK(cara.Quests().Has(RELICS, 50));  // all three counted
}

// ---- the goals of a quest mod's story -------------------------------------------------------------

namespace
{
	constexpr std::uint32_t CHARGES = 0x00123456;  // no row of ours names it: what is known of its goals is the plan's

	// Five charges shown at once by 110, each placed by a stage of its own (111 to 115) whose script counts one, and 120 at
	// five. 60 closes an objective of its own and does no harm late, 65 closes one and takes something, so the plan has no goal of it.
	Quest Charges()
	{
		using Protocol::StoryGoal;
		auto quest = Started({ 10, 60, 65, 110, 111, 112, 113, 114, 115, 120 });
		quest.shows = { { 10, { 6, 7 } }, { 110, { 21, 22, 23, 24, 25 } } };
		quest.closes = { { 60, { 6 } }, { 65, { 7 } }, { 111, { 21 } }, { 112, { 22 } }, { 113, { 23 } }, { 114, { 24 } }, { 115, { 25 } } };
		quest.adds = { 111, 112, 113, 114, 115 };
		quest.afterCount = 120;
		quest.countTo = 5;
		quest.plan = Protocol::StoryQuest{};
		quest.plan->goals = { { 60, 6, StoryGoal::kNone, false }, { 111, 21, StoryGoal::kNone, true }, { 112, 22, StoryGoal::kNone, true }, { 113, 23, StoryGoal::kNone, true },
			{ 114, 24, StoryGoal::kNone, true } };
		return quest;
	}

	const Stages ALL_CHARGES{ 10, 110, 111, 112, 113, 114, 115, 120 };
}

TEST("sim quests: a mod's five goals done by three players in another order each, one of them joining after three, count five in every game")
{
	const std::vector<std::vector<std::uint16_t>> orders{ { 115, 113, 111, 114, 112 }, { 114, 112, 115, 111, 113 }, { 113, 115, 112, 111, 114 }, { 111, 112, 113, 114, 115 } };
	for (const auto& order : orders) {
		Session s;
		auto&   host = s.Host();
		auto&   bob = s.Player("Bob");
		auto&   cara = s.Player("Cara");
		for (const auto player : { &host, &bob, &cara }) {
			player->GiveQuest(CHARGES, Charges());
			player->Stage(CHARGES, 10);
			player->Stage(CHARGES, 110);
		}
		REQUIRE(host.Join());
		REQUIRE(bob.Join());
		Settled(s);
		host.Stage(CHARGES, order[0]);
		s.PlayFor(5s);
		bob.Stage(CHARGES, order[1]);
		s.PlayFor(5s);
		host.Stage(CHARGES, order[2]);
		s.PlayFor(5s);
		// Cara placed one by herself that the others have as well: it counts once
		cara.Stage(CHARGES, order[0]);
		REQUIRE(cara.Join());
		s.PlayFor(15s);
		CHECK(cara.Quests().Of(CHARGES).count == 3);
		cara.Stage(CHARGES, order[3]);
		s.PlayFor(5s);
		bob.Stage(CHARGES, order[4]);
		s.PlayFor(5s);
		for (const auto player : { &host, &bob, &cara }) {
			CHECK(Done(*player, CHARGES) == ALL_CHARGES);
			CHECK(player->Quests().Of(CHARGES).count == 5);
			CHECK((player->Quests().Of(CHARGES).open == std::set<std::uint16_t>{ 6, 7 }));
			CHECK(player->Quests().WaitingCount() == 0);
		}
	}
}

TEST("sim quests: one goal of a mod's that two players do in the same moment counts once in every game")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	auto&   cara = s.Player("Cara");
	for (const auto player : { &host, &bob, &cara }) {
		player->GiveQuest(CHARGES, Charges());
		player->Stage(CHARGES, 10);
		player->Stage(CHARGES, 110);
		REQUIRE(player->Join());
	}
	Settled(s);
	host.Stage(CHARGES, 114);
	bob.Stage(CHARGES, 114);
	s.PlayFor(5s);
	host.Stage(CHARGES, 112);
	bob.Stage(CHARGES, 112);
	s.PlayFor(5s);
	for (const auto player : { &host, &bob, &cara }) {
		CHECK((Done(*player, CHARGES) == Stages{ 10, 110, 112, 114 }));
		CHECK(player->Quests().Of(CHARGES).count == 2);
	}
}

TEST("sim quests: a friend who loads an older save of a mod's quest and plays its lower stages again sets only the open goals of the other three")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	auto&   cara = s.Player("Cara");
	auto&   dave = s.Player("Dave");
	for (const auto player : { &host, &bob, &cara, &dave }) {
		player->GiveQuest(CHARGES, Charges());
		player->Stage(CHARGES, 10);
		REQUIRE(player->Join());
	}
	Settled(s);
	bob.Stage(CHARGES, 110);  // live, so what he does lower from now on comes after it
	s.PlayFor(5s);
	bob.Stage(CHARGES, 65);  // it takes something, and its objective is open in every game
	s.PlayFor(5s);
	bob.Stage(CHARGES, 60);
	s.PlayFor(5s);
	for (const auto player : { &host, &cara, &dave }) {
		CHECK((Done(*player, CHARGES) == Stages{ 10, 60, 110 }));
		CHECK(player->Quests().WaitingCount() == 0);
	}
}

TEST("sim quests: a mod's stage that its own quest has done after a higher one reaches four players, and no game that is further on")
{
	// 20 shows an objective and sets 40, and 30 closes it: it comes after 40 in the doer's own game
	const auto make = [] {
		auto quest = Started({ 10, 20, 30, 40, 50 });
		quest.shows = { { 20, { 1 } }, { 30, { 2 } } };
		quest.closes = { { 30, { 1 } } };
		quest.starts = { { 20, { CHARGES, 40 } } };
		quest.plan = Protocol::StoryQuest{};
		quest.plan->goals = { { 30, 1, 40, false, { 40 } } };
		return quest;
	};
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	auto&   cara = s.Player("Cara");
	auto&   dave = s.Player("Dave");
	for (const auto player : { &host, &bob, &cara, &dave }) {
		player->GiveQuest(CHARGES, make());
		player->Stage(CHARGES, 10);
	}
	dave.Stage(CHARGES, 20);
	dave.Stage(CHARGES, 50);  // alone, before he joins: past where the quest has 30 done, its objective still open
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	Settled(s);
	host.Stage(CHARGES, 20);
	s.PlayFor(5s);
	bob.Stage(CHARGES, 30);
	s.PlayFor(5s);
	REQUIRE(cara.Join());
	s.PlayFor(15s);
	for (const auto player : { &host, &bob, &cara }) {
		CHECK((Done(*player, CHARGES) == Stages{ 10, 20, 30, 40 }));
		CHECK((player->Quests().Of(CHARGES).open == std::set<std::uint16_t>{ 2 }));
		CHECK(player->Quests().WaitingCount() == 0);
	}
	REQUIRE(dave.Join());
	s.PlayFor(15s);
	CHECK((Done(dave, CHARGES) == Stages{ 10, 20, 40, 50 }));
	CHECK(dave.Quests().WaitingCount() == 0);
}

TEST("sim quests: a goal that a mod's quest has done after a higher stage comes after it for whoever joins late or is still loading, with slow scripts")
{
	// AR_RQ02: 100 shows an objective, 40 closes it and shows the next. In number order 100 would open it again for good.
	const auto make = [] {
		auto quest = Started({ 5, 20, 30, 40, 90, 100, 200 });
		quest.shows = { { 100, { 10 } }, { 40, { 20 } } };
		quest.closes = { { 40, { 10 } } };
		quest.takes = { { 100, 4s } };
		quest.plan = Protocol::StoryQuest{};
		quest.plan->goals = { { 40, 10, 100, false, { 100 } } };
		return quest;
	};
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	auto&   cara = s.Player("Cara");
	auto&   dave = s.Player("Dave");
	for (const auto player : { &host, &bob, &cara, &dave }) {
		player->GiveQuest(CHARGES, make());
	}
	for (const auto player : { &host, &bob, &dave }) {
		REQUIRE(player->Join());
	}
	Settled(s);
	host.Stage(CHARGES, 5);
	s.PlayFor(5s);
	bob.Quests().loading = true;  // both stages wait for him
	host.Stage(CHARGES, 100);
	s.PlayFor(5s);
	dave.Stage(CHARGES, 40);
	s.PlayFor(5s);
	bob.Quests().loading = false;
	REQUIRE(cara.Join());
	s.PlayFor(30s);
	for (const auto player : { &host, &bob, &cara, &dave }) {
		CHECK((Order(*player, CHARGES) == std::vector<std::uint16_t>{ 5, 100, 40 }));
		CHECK((player->Quests().Of(CHARGES).open == std::set<std::uint16_t>{ 20 }));
		CHECK(player->Quests().WaitingCount() == 0);
	}
}

TEST("sim quests: a friend's goal that comes while the script which shows it still runs here is kept until it ends")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	for (const auto player : { &host, &bob }) {
		auto quest = Started({ 40, 100 });
		quest.shows = { { 100, { 10 } } };
		quest.closes = { { 40, { 10 } } };
		quest.takes = { { 100, player == &host ? 20s : 1s } };
		quest.plan = Protocol::StoryQuest{};
		quest.plan->goals = { { 40, 10, 100, false, { 100 } } };
		player->GiveQuest(CHARGES, std::move(quest));
		REQUIRE(player->Join());
	}
	Settled(s);
	host.Stage(CHARGES, 100);  // the host's own, no friend's stage
	s.PlayFor(5s);
	bob.Stage(CHARGES, 40);
	s.PlayFor(5s);
	CHECK(!host.Quests().Has(CHARGES, 40));
	s.PlayFor(20s);
	CHECK(host.Quests().Has(CHARGES, 40));
	CHECK(host.Quests().Of(CHARGES).open.empty());
}

namespace
{
	// 100 shows an objective, by a script that takes a_script, and 40 closes it.
	Quest LateGoal(std::chrono::seconds a_script)
	{
		auto quest = Started({ 40, 100, 200 });
		quest.shows = { { 100, { 10 } }, { 40, { 20 } } };
		quest.closes = { { 40, { 10 } } };
		quest.takes = { { 100, a_script } };
		quest.plan = Protocol::StoryQuest{};
		quest.plan->goals = { { 40, 10, 100, false, { 100 } } };
		return quest;
	}
}

TEST("sim quests: a player's own 100 still runs its script when friends' 40 and 200 come: 40 counts, and 200 comes after it")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	auto&   cara = s.Player("Cara");
	host.GiveQuest(CHARGES, LateGoal(40s));
	bob.GiveQuest(CHARGES, LateGoal(1s));
	cara.GiveQuest(CHARGES, LateGoal(1s));
	for (const auto player : { &host, &bob, &cara }) {
		REQUIRE(player->Join());
	}
	Settled(s);
	host.Stage(CHARGES, 100);  // by themselves, not through the queue
	s.PlayFor(8s);  // past the moments in which a step of Bob's own is held back as the script's (StageLog::QuickSteps)
	bob.Stage(CHARGES, 40);
	s.PlayFor(8s);
	cara.Stage(CHARGES, 200);
	s.PlayFor(8s);
	CHECK(!host.Quests().Has(CHARGES, 200));
	s.PlayFor(40s);
	for (const auto player : { &host, &bob, &cara }) {
		CHECK((Order(*player, CHARGES) == std::vector<std::uint16_t>{ 100, 40, 200 }));
		CHECK((player->Quests().Of(CHARGES).open == std::set<std::uint16_t>{ 20 }));
	}
}

// What happens today, not what is wanted: after a load nothing says that the script goes on, as only those kept off the player are in the save's record.
TEST("sim quests: a save loaded while the script that shows a goal's objective runs leaves the friend's goal out until the next catch-up")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	host.GiveQuest(CHARGES, LateGoal(1s));
	bob.GiveQuest(CHARGES, LateGoal(40s));
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	Settled(s);
	bob.Stage(CHARGES, 100);
	s.PlayFor(8s);
	host.Stage(CHARGES, 40);
	s.PlayFor(8s);
	REQUIRE(!bob.Quests().Has(CHARGES, 40));
	REQUIRE(bob.Quests().WaitingCount() == 1);
	bob.LoadGame(bob.SaveGame());
	s.PlayFor(40s);
	CHECK((bob.Quests().Of(CHARGES).open == std::set<std::uint16_t>{ 10 }));  // the script went on
	CHECK(!bob.Quests().Has(CHARGES, 40));
	bob.LoadGame(bob.SaveGame());  // a catch-up once the script is over
	s.PlayFor(15s);
	CHECK(bob.Quests().Has(CHARGES, 40));
	CHECK((bob.Quests().Of(CHARGES).open == std::set<std::uint16_t>{ 20 }));
}

TEST("sim quests: Vault 88's 110 counts after its 150, whose script sets the stage that shows it, live and for one who joins late")
{
	// DLC06MQ03: 150 sets 145, which shows 60, and 110 closes it. 125 and 150 show what 100 closes.
	const auto make = [] {
		auto quest = Started({ 50, 100, 110, 125, 145, 150, 200 });
		quest.shows = { { 100, { 100 } }, { 110, { 75 } }, { 125, { 50 } }, { 145, { 60 } }, { 150, { 75 } } };
		quest.closes = { { 100, { 50, 75 } }, { 110, { 60 } }, { 150, { 50 } } };
		quest.starts = { { 150, { CHARGES, 145 } } };
		quest.takes = { { 145, 2s }, { 150, 2s } };
		quest.plan = Protocol::StoryQuest{};
		quest.plan->goals = { { 100, 50, 125, false, { 125 } }, { 100, 75, 150, false, { 110, 150 } }, { 110, 60, 150, false, { 145, 150 } } };
		return quest;
	};
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	auto&   cara = s.Player("Cara");
	for (const auto player : { &host, &bob, &cara }) {
		player->GiveQuest(CHARGES, make());
	}
	REQUIRE(host.Join());
	REQUIRE(bob.Join());
	Settled(s);
	host.Stage(CHARGES, 125);
	s.PlayFor(5s);
	host.Stage(CHARGES, 150);
	s.PlayFor(10s);
	bob.Stage(CHARGES, 110);
	s.PlayFor(5s);
	CHECK(host.Quests().Has(CHARGES, 110));
	host.Stage(CHARGES, 100);
	s.PlayFor(5s);
	REQUIRE(cara.Join());
	s.PlayFor(30s);
	for (const auto player : { &host, &bob, &cara }) {
		CHECK((Done(*player, CHARGES) == Stages{ 100, 110, 125, 145, 150 }));
		CHECK((player->Quests().Of(CHARGES).open == std::set<std::uint16_t>{ 100 }));
		CHECK(player->Quests().WaitingCount() == 0);
	}
}

TEST("sim quests: America Rising 2's bomb is an ordinary step where the Railroad's headquarters stands: a friend gets 430 near, far and joining late")
{
	// AR_SQ02 there: 420 shows the bomb, 430 closes it and shows the leaders, 440 comes once they are dead. The plan has no goal of
	// it (QuestClassifierGameShapeTests: a higher stage set by another entry).
	const auto make = [] {
		auto quest = Started({ 410, 420, 430, 440 });
		quest.shows = { { 420, { 420 } }, { 430, { 421, 422 } }, { 440, { 430 } } };
		quest.closes = { { 430, { 420 } }, { 440, { 421, 422 } } };
		quest.plan = Protocol::StoryQuest{};
		return quest;
	};
	Session s;
	auto&   host = s.Host();
	auto&   nearby = s.Player("Near");
	auto&   far = s.Player("Far");
	auto&   late = s.Player("Late");
	for (const auto player : { &host, &nearby, &far, &late }) {
		player->GiveQuest(CHARGES, make());
		player->Stage(CHARGES, 410);
	}
	host.Move(0.0f, 0.0f);
	nearby.Move(100.0f, 0.0f);
	far.Move(90000.0f, 90000.0f);
	for (const auto player : { &host, &nearby, &far }) {
		REQUIRE(player->Join());
	}
	Settled(s);
	host.Stage(CHARGES, 420);
	s.PlayFor(5s);
	nearby.Stage(CHARGES, 430);
	s.PlayFor(5s);
	REQUIRE(late.Join());
	s.PlayFor(15s);
	for (const auto player : { &host, &nearby, &far, &late }) {
		CHECK((Order(*player, CHARGES) == std::vector<std::uint16_t>{ 410, 420, 430 }));
		CHECK((player->Quests().Of(CHARGES).open == std::set<std::uint16_t>{ 421, 422 }));
	}
	far.Stage(CHARGES, 440);
	s.PlayFor(5s);
	CHECK(host.Quests().Has(CHARGES, 440));
}

TEST("sim quests: a mod's lower stage with no goal the plan could tell stays dropped, and one that does no harm late is taken while its objective is open")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	for (const auto player : { &host, &bob }) {
		player->GiveQuest(CHARGES, Charges());
		player->Stage(CHARGES, 10);
		REQUIRE(player->Join());
	}
	Settled(s);
	host.Stage(CHARGES, 110);
	s.PlayFor(5s);
	bob.Stage(CHARGES, 65);
	s.PlayFor(5s);
	bob.Stage(CHARGES, 60);
	s.PlayFor(5s);
	CHECK((Done(host, CHARGES) == Stages{ 10, 60, 110 }));
	CHECK((host.Quests().Of(CHARGES).open == std::set<std::uint16_t>{ 7, 21, 22, 23, 24, 25 }));
	CHECK(host.Quests().WaitingCount() == 0);
}

// ---- the U.S.S. Constitution's launch -------------------------------------------------------------------

namespace
{
	constexpr std::uint32_t MS11 = 0x00022A02;  // 1275: a scavenger leader died. 950 launches the ship, 960 completes the quest, 975 stops it

	Quest Constitution()
	{
		auto quest = Started({ 55, 800, 850, 900, 910, 930, 950, 960, 975, 1275 });
		quest.completes = { 960 };
		quest.stops = { 975 };
		return quest;
	}
}

TEST("sim quests: the Constitution launches in every game though one player killed the scavengers' leader and another threw the breaker")
{
	Session s;
	auto&   host = s.Host();
	auto&   bob = s.Player("Bob");
	auto&   carol = s.Player("Carol");
	for (const auto player : { &host, &bob, &carol }) {
		player->GiveQuest(MS11, Constitution());
		REQUIRE(player->Join());
	}
	Settled(s);
	for (const auto stage : std::initializer_list<std::uint16_t>{ 55, 800, 850 }) {
		host.Stage(MS11, stage);
		s.PlayFor(8s);
	}
	bob.Stage(MS11, 1275);  // Bob shot Mandy
	s.PlayFor(8s);
	REQUIRE(host.Quests().Has(MS11, 1275));
	REQUIRE(carol.Quests().Has(MS11, 1275));
	for (const auto stage : std::initializer_list<std::uint16_t>{ 900, 930, 950 }) {
		host.Stage(MS11, stage);
		s.PlayFor(8s);
		CHECK(bob.Quests().Has(MS11, stage));
		CHECK(carol.Quests().Has(MS11, stage));
	}
	s.PlayFor(23s);
	host.Stage(MS11, 960);
	s.PlayFor(8s);
	for (const auto player : { &bob, &carol }) {
		CHECK((Order(*player, MS11) == std::vector<std::uint16_t>{ 55, 800, 850, 1275, 900, 930, 950, 960 }));
		CHECK(player->Quests().Of(MS11).completed);
	}
}

TEST("sim quests: a player who joins after the Constitution's launch has the whole launch before the quest stops, once")
{
	Session s;
	auto&   host = s.Host();
	auto&   late = s.Player("Late");
	for (const auto player : { &host, &late }) {
		player->GiveQuest(MS11, Constitution());
	}
	late.Stage(MS11, 1275);  // the leader is dead in the joiner's own save too
	REQUIRE(host.Join());
	Settled(s);
	for (const auto stage : std::initializer_list<std::uint16_t>{ 55, 850, 900, 930, 950, 960, 975 }) {
		host.Stage(MS11, stage);
		s.PlayFor(6s);
	}
	REQUIRE(late.Join());
	for (int i = 0; i < 60 && !late.Quests().Has(MS11, 950); ++i) {
		s.PlayFor(1s);
	}
	REQUIRE(late.Quests().Has(MS11, 950));
	s.PlayFor(48s);
	CHECK(late.Quests().Has(MS11, 960));
	CHECK(!late.Quests().Has(MS11, 975));
	CHECK(late.Quests().Of(MS11).running);
	s.PlayFor(15s);
	CHECK(late.Quests().Has(MS11, 975));
	CHECK(!late.Quests().Of(MS11).running);
	CHECK((Order(late, MS11) == std::vector<std::uint16_t>{ 1275, 55, 850, 900, 930, 950, 960, 975 }));
	CHECK(late.Quests().WaitingCount() == 0);
}
