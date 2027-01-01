// Story choices that shut each other out (common/StoryChoices.h, common/server/ServerChoices.cpp): the book alone, and against
// a real server.

#include "ServerFixture.h"
#include "StoryChoices.h"
#include "StoryWire.h"

#include <set>

using namespace TestServer;

namespace
{
	using namespace std::chrono_literals;
	using Protocol::ChoiceAnswer;
	using Protocol::ChoiceAsk;
	using Protocol::QuestStage;
	using StoryChoices::Answer;
	using StoryChoices::Freed;
	using StoryChoices::kCabotHouse;
	using StoryChoices::kMassFusion;
	using StoryChoices::NO_SIDE;

	constexpr std::uint8_t  INSTITUTE = 0, BROTHERHOOD = 1, KILLED = 0, FREED = 1;
	constexpr std::uint32_t ANN = 1, BOB = 2, CAROL = 3;
	constexpr PeerId        HOST_PEER = 1, BOB_PEER = 2, CAROL_PEER = 3;

	// The book with the session's stages beside it, as the server has them.
	struct Session
	{
		StoryChoices::Book                                book;
		std::set<std::pair<std::uint32_t, std::uint32_t>> stages;
		StoryChoices::Clock::time_point                   now{ 1h };

		Answer Ask(std::uint32_t a_player, std::uint8_t a_choice, std::uint8_t a_side)
		{
			return book.Ask(a_player, a_choice, a_side, now, [&](std::uint32_t q, std::uint32_t s) { return stages.contains({ q, s }); });
		}

		std::optional<std::uint32_t> Done(std::uint32_t a_player, std::uint32_t a_quest, std::uint32_t a_stage)
		{
			stages.insert({ a_quest, a_stage });
			return book.Done(a_player, a_quest, a_stage);
		}
	};

	std::vector<ChoiceAnswer> Answers(Fixture& a_f, PeerId a_peer)
	{
		return Decoded(Received(a_f, a_peer), MT::kChoiceAnswer, [](auto d) { return Protocol::DecodeChoiceAnswer(d); });
	}
}

TEST("story choices: every stage of the list is found on its side, and no other stage is")
{
	using StoryChoices::Find;
	using StoryChoices::Stage;
	for (std::uint8_t c = 0; c < StoryChoices::CHOICES.size(); ++c) {
		for (std::uint8_t s = 0; s < 2; ++s) {
			CHECK(!StoryChoices::CHOICES[c].sides[s].stages.empty());
			for (const auto& stage : StoryChoices::CHOICES[c].sides[s].stages) {
				const auto place = Find(stage.quest, stage.stage);
				REQUIRE(place);
				CHECK(place->choice == c);
				CHECK(place->side == s);
			}
		}
	}
	CHECK(!Find(StoryChoices::CABOT_HOUSE, 1200));  // both sides'
	CHECK(!Find(StoryChoices::CABOT_HOUSE, 30));
	// The vertibird is in the air by then: never held.
	CHECK(Find(StoryChoices::BOS_MASS_FUSION, 30)->asked == Stage::Asked::kReported);
	CHECK(Find(StoryChoices::INST_MASS_FUSION, 30)->asked == Stage::Asked::kYes);
}

TEST("story choices: the first to ask has the choice, a friend on the same side too, and nobody the other")
{
	Session s;
	CHECK(s.Ask(ANN, kCabotHouse, KILLED) == (Answer{ KILLED, ANN }));
	CHECK(s.Ask(BOB, kCabotHouse, FREED) == (Answer{ KILLED, ANN }));
	CHECK(s.Ask(CAROL, kCabotHouse, KILLED) == (Answer{ KILLED, CAROL }));
	CHECK(s.Ask(BOB, kMassFusion, BROTHERHOOD) == (Answer{ BROTHERHOOD, BOB }));  // another choice
	// One of the two leaves: the other still has it.
	CHECK(s.book.Left(ANN).empty());
	CHECK(s.Ask(BOB, kCabotHouse, FREED) == (Answer{ KILLED, CAROL }));
	// The stage settles it for good, whoever leaves.
	CHECK(!s.Done(CAROL, StoryChoices::CABOT_HOUSE, 1210));
	CHECK(s.book.Left(CAROL).empty());
	CHECK(s.Ask(BOB, kCabotHouse, FREED) == (Answer{ KILLED, CAROL }));
	CHECK(s.Ask(BOB, kCabotHouse, KILLED) == (Answer{ KILLED, CAROL }));
}

TEST("story choices: a yes whose stage never comes is given up after a while, the vertibird's only when its game says so")
{
	Session s;
	s.Ask(ANN, kCabotHouse, KILLED);
	s.Ask(ANN, kMassFusion, BROTHERHOOD);
	s.Ask(BOB, kCabotHouse, FREED);
	s.Ask(BOB, kMassFusion, INSTITUTE);
	CHECK(s.book.Round(s.now + StoryChoices::HOLD_FOR - 1s).empty());
	CHECK(s.book.Round(s.now + StoryChoices::HOLD_FOR) == (std::vector{ Freed{ kCabotHouse, { BOB } } }));
	CHECK(s.book.Round(s.now + 24h).empty());
	CHECK(s.Ask(BOB, kMassFusion, INSTITUTE) == (Answer{ BROTHERHOOD, ANN }));
	CHECK(s.book.GiveBack(BOB, kMassFusion) == std::nullopt);  // it isn't theirs to give
	CHECK(s.Ask(BOB, kMassFusion, INSTITUTE) == (Answer{ BROTHERHOOD, ANN }));
	CHECK(s.book.GiveBack(ANN, kMassFusion) == (std::optional{ Freed{ kMassFusion, { BOB } } }));
	CHECK(s.book.GiveBack(ANN, kMassFusion) == std::nullopt);
	CHECK(s.Ask(BOB, kMassFusion, INSTITUTE) == (Answer{ INSTITUTE, BOB }));
}

TEST("story choices: who has a choice alone may change their mind, and two of them can't be overruled by one")
{
	Session s;
	s.Ask(ANN, kMassFusion, BROTHERHOOD);
	CHECK(s.Ask(ANN, kMassFusion, INSTITUTE) == (Answer{ INSTITUTE, ANN }));
	CHECK(s.Ask(BOB, kMassFusion, BROTHERHOOD) == (Answer{ INSTITUTE, ANN }));
	s.Ask(CAROL, kMassFusion, INSTITUTE);
	CHECK(s.Ask(ANN, kMassFusion, BROTHERHOOD) == (Answer{ INSTITUTE, CAROL }));
}

TEST("story choices: a stage nobody asked for stands all the same, and says whom it went against")
{
	Session s;
	s.Ask(ANN, kCabotHouse, KILLED);
	CHECK(s.Done(BOB, StoryChoices::CABOT_HOUSE, 1260) == std::optional{ ANN });  // their link was down as they chose
	CHECK(s.Ask(CAROL, kCabotHouse, KILLED) == (Answer{ FREED, BOB }));
	// Both sides done: nobody is kept from either.
	CHECK(!s.Done(ANN, StoryChoices::CABOT_HOUSE, 1210));
	CHECK(s.Ask(CAROL, kCabotHouse, KILLED).side == KILLED);
	CHECK(s.Ask(CAROL, kCabotHouse, FREED).side == FREED);
	// What is no choice's settles none.
	CHECK(!s.Done(BOB, StoryChoices::BOS_MASS_FUSION, 20));
	CHECK(s.Ask(CAROL, kMassFusion, INSTITUTE) == (Answer{ INSTITUTE, CAROL }));
}

TEST("story choices: an ask and an answer that make no sense are refused on the wire")
{
	const auto ask = [](ChoiceAsk a) { return Protocol::DecodeChoiceAsk(Protocol::Encode(a)).has_value(); };
	CHECK(ask({ 1, kCabotHouse, FREED }));
	CHECK(ask({ 0, kCabotHouse, NO_SIDE }));
	CHECK(!ask({ 0, kCabotHouse, FREED }));
	CHECK(!ask({ 1, kCabotHouse, NO_SIDE }));
	CHECK(!ask({ 1, kCabotHouse, 2 }));
	CHECK(!ask({ 1, 200, FREED }));
	const auto answer = [](ChoiceAnswer a) { return Protocol::DecodeChoiceAnswer(Protocol::Encode(a)).has_value(); };
	CHECK(answer({ 1, kCabotHouse, FREED, 0 }));
	CHECK(answer({ 0, kCabotHouse, NO_SIDE, 0 }));
	CHECK(!answer({ 0, kCabotHouse, NO_SIDE, 2 }));
	CHECK(!answer({ 0, kCabotHouse, FREED, 2 }));
	CHECK(!answer({ 1, 200, FREED, 2 }));
}

TEST("story choices on a server: three players, one choice, and it is open again when who had it leaves or loads a save")
{
	Fixture    f;
	const auto host = JoinAs(f, HOST_PEER, "Host");
	const auto bob = JoinAs(f, BOB_PEER, "Bob");
	const auto carol = JoinAs(f, CAROL_PEER, "Carol");
	const auto tell = [&](PeerId a_from, const ChoiceAsk& a_ask) { f.fake->Deliver(a_from, Protocol::Encode(a_ask)); };

	tell(BOB_PEER, { 4, kMassFusion, BROTHERHOOD });
	CHECK(Answers(f, BOB_PEER) == (std::vector{ ChoiceAnswer{ 4, kMassFusion, BROTHERHOOD, bob } }));
	tell(HOST_PEER, { 9, kMassFusion, INSTITUTE });  // the host has no say over who was first
	tell(CAROL_PEER, { 1, kMassFusion, BROTHERHOOD });
	CHECK(Answers(f, HOST_PEER) == (std::vector{ ChoiceAnswer{ 9, kMassFusion, BROTHERHOOD, bob } }));
	CHECK(Answers(f, CAROL_PEER) == (std::vector{ ChoiceAnswer{ 1, kMassFusion, BROTHERHOOD, carol } }));

	f.fake->Drop(BOB_PEER);
	CHECK(Answers(f, HOST_PEER).empty());  // Carol has it still
	f.fake->Deliver(CAROL_PEER, Protocol::Encode(Protocol::WorldRequest{}));
	const std::vector open{ ChoiceAnswer{ 0, kMassFusion, NO_SIDE, 0 } };
	CHECK(Answers(f, CAROL_PEER).empty());
	CHECK(Answers(f, HOST_PEER) == open);
	tell(HOST_PEER, { 10, kMassFusion, INSTITUTE });
	CHECK(Answers(f, HOST_PEER) == (std::vector{ ChoiceAnswer{ 10, kMassFusion, INSTITUTE, host } }));
	tell(CAROL_PEER, { 2, kMassFusion, BROTHERHOOD });
	CHECK(Answers(f, CAROL_PEER) == (std::vector{ ChoiceAnswer{ 2, kMassFusion, INSTITUTE, host } }));
	tell(HOST_PEER, { 0, kMassFusion, NO_SIDE });
	CHECK(Answers(f, CAROL_PEER) == open);
}

TEST("story choices on a server: a stage settles one, for who joins later too, and the report itself is never refused")
{
	Fixture    f;
	const auto host = JoinAs(f, HOST_PEER, "Host");
	JoinAs(f, BOB_PEER, "Bob");
	const auto stage = [&](PeerId a_from, std::uint32_t a_quest, std::uint16_t a_stage) { f.fake->Deliver(a_from, Protocol::Encode(QuestStage{ a_quest, a_stage }, MT::kReportQuestStage)); };
	f.fake->Deliver(HOST_PEER, Protocol::Encode(ChoiceAsk{ 1, kCabotHouse, KILLED }));
	stage(HOST_PEER, StoryChoices::CABOT_HOUSE, 1210);
	Sync(f, HOST_PEER);
	f.fake->Drop(HOST_PEER);

	JoinAs(f, CAROL_PEER, "Carol");
	f.fake->Deliver(CAROL_PEER, Protocol::Encode(ChoiceAsk{ 1, kCabotHouse, FREED }));
	CHECK(Answers(f, CAROL_PEER) == (std::vector{ ChoiceAnswer{ 1, kCabotHouse, KILLED, host } }));
	// The Brotherhood's 30 is only reported: it is the session's, asked for or not.
	stage(BOB_PEER, StoryChoices::BOS_MASS_FUSION, 30);
	const auto got = Decoded(Received(f, CAROL_PEER), MT::kQuestStage, [](auto d) { return Protocol::DecodeQuestStage(d); });
	REQUIRE(got.size() == 1);
	CHECK(got[0].quest == StoryChoices::BOS_MASS_FUSION);
}
