// Shared quest rewards played against a real server (common/RewardBook.h in Server.cpp): a reward one game reports is sent
// once to every other game there now, and to one that joins later with its welcome; the same turn-in from another player
// at once is refused, and nobody's game is sent its own.

#include "ServerFixture.h"

#include "RewardBook.h"

using namespace TestServer;
using namespace std::chrono_literals;

namespace
{
	using Protocol::QuestReward;
	using Protocol::RewardKind;

	constexpr std::uint32_t CAPS = 0x0000000F;
	constexpr std::uint32_t QUEST = 0x000A8258;
	constexpr std::uint32_t INFO = 0x000D60BB;
	constexpr std::uint32_t OTHER_INFO = 0x000D60BC;

	std::vector<std::uint8_t> Report(RewardKind a_kind, std::uint32_t a_source, std::int32_t a_caps, std::uint32_t a_xp = 0)
	{
		QuestReward reward{ 0, 0, a_kind, QUEST, a_source, a_xp, {} };
		if (a_caps > 0) {
			reward.items.push_back({ CAPS, a_caps });
		}
		return Protocol::Encode(reward);
	}

	std::vector<QuestReward> Rewards(Fixture& a_f, PeerId a_peer)
	{
		return Decoded(Received(a_f, a_peer), MT::kQuestReward, [](auto a_data) { return Protocol::DecodeQuestReward(a_data); });
	}

	// a_peer's game says it did QUEST's a_stage, as a turn-in's game does before it reports the stage's reward.
	void Did(Fixture& a_f, PeerId a_peer, std::uint16_t a_stage)
	{
		a_f.fake->Deliver(a_peer, Protocol::Encode(Protocol::QuestStage{ QUEST, a_stage }, MT::kReportQuestStage));
	}
}

TEST("server rewards: a turn-in's reward is sent to every other game, numbered and named by who turned it in")
{
	Fixture    f;
	const auto host = JoinAs(f, 1, "Host", 0x11);
	JoinAs(f, 2, "Bob", 0x22);
	JoinAs(f, 3, "Cait", 0x33);
	Clear(f, { 1, 2, 3 });

	f.fake->Deliver(1, Report(RewardKind::kLine, INFO, 500));
	CHECK(Rewards(f, 1).empty());  // never the giver's own
	for (const PeerId peer : { 2, 3 }) {
		const auto got = Rewards(f, peer);
		REQUIRE(got.size() == 1);
		CHECK(got[0].id != 0);
		CHECK(got[0].playerId == host);
		CHECK(got[0].kind == RewardKind::kLine);
		CHECK(got[0].quest == QUEST);
		CHECK(got[0].source == INFO);
		REQUIRE(got[0].items.size() == 1);
		CHECK(got[0].items[0].form == CAPS);
		CHECK(got[0].items[0].count == 500);
	}
	CHECK(f.LoggedSoon(std::format("server: player {} turned in {:08X} (line {})", host, QUEST, INFO)));
}

TEST("server rewards: the same turn-in from another player at once is refused, and a repeat too")
{
	Fixture f;
	f.HoldClock();
	JoinAs(f, 1, "Host", 0x11);
	const auto bob = JoinAs(f, 2, "Bob", 0x22);
	Clear(f, { 1, 2 });

	Did(f, 1, 30);  // their games said the stage is done, as a turn-in's game does first
	f.fake->Deliver(1, Report(RewardKind::kStage, 30, 50, 150));
	CHECK(Rewards(f, 2).size() == 1);
	f.Advance(10s);
	Did(f, 2, 30);
	f.fake->Deliver(2, Report(RewardKind::kStage, 30, 50, 150));  // Bob turned it in too, at the same time: his game gave his own
	CHECK(Rewards(f, 1).empty());
	CHECK(f.LoggedSoon(std::format("server: player {}'s reward ({:08X} stage 30) refused: another player turned the same in just before", bob, QUEST)));
	f.fake->Deliver(1, Report(RewardKind::kStage, 30, 50, 150));
	CHECK(Rewards(f, 2).empty());
	CHECK(f.LoggedSoon("refused: they reported it already"));

	// Past the window, the same stage is another turn-in (a repeatable quest's).
	f.Advance(RewardBook::SAME_TURN_IN);
	f.fake->Deliver(2, Report(RewardKind::kStage, 30, 50, 150));
	CHECK(Rewards(f, 1).size() == 1);
}

TEST("server rewards: one who joins later, or comes back, gets what was turned in while away, once")
{
	Fixture    f;
	const auto host = JoinAs(f, 1, "Host", 0x11);
	const auto bob = JoinAs(f, 2, "Bob", 0x22);
	Clear(f, { 1, 2 });

	// Bob is away when the host turns in a line; Cait isn't here yet.
	f.fake->Disconnect(2);
	CHECK(f.LoggedSoon(std::format("server: player {} left", bob)));
	f.fake->Deliver(1, Report(RewardKind::kLine, INFO, 500));
	Clear(f, { 1 });

	JoinAs(f, 3, "Bob", 0x22);
	const auto bobGot = Rewards(f, 3);
	REQUIRE(bobGot.size() == 1);
	CHECK(bobGot[0].playerId == host);
	CHECK(bobGot[0].source == INFO);
	const auto cait = JoinAs(f, 4, "Cait", 0x33);
	REQUIRE(Rewards(f, 4).size() == 1);
	CHECK(f.LoggedSoon(std::format("server: player {} is sent reward", cait)));

	// Back again, long after it was sent: had already.
	f.Advance(RewardBook::UNSURE_SEND);
	f.fake->Disconnect(4);
	CHECK(f.LoggedSoon(std::format("server: player {} left", cait)));
	JoinAs(f, 5, "Cait", 0x33);
	CHECK(Rewards(f, 5).empty());
	// The host, coming back, is never sent its own.
	f.fake->Disconnect(1);
	CHECK(f.LoggedSoon(std::format("server: player {} left", host)));
	JoinAs(f, 6, "Host", 0x11);
	CHECK(Rewards(f, 6).empty());
}

// The rig, 2026-11-12: the VM's game killed, the host's turn-in went to its link before the server knew it dead.
TEST("server rewards: one whose link was found gone just after a reward was sent to it gets it again when it comes back")
{
	Fixture f;
	f.HoldClock();
	JoinAs(f, 1, "Host", 0x11);
	const auto bob = JoinAs(f, 2, "Bob", 0x22);
	Clear(f, { 1, 2 });

	Did(f, 1, 30);
	f.fake->Deliver(1, Report(RewardKind::kStage, 30, 75));
	CHECK(Rewards(f, 2).size() == 1);  // sent to its link
	f.Advance(3s);
	f.fake->Disconnect(2);
	CHECK(f.LoggedSoon(std::format("server: player {} left within {} s of being sent 1 reward(s)", bob, RewardBook::UNSURE_SEND.count())));

	JoinAs(f, 3, "Bob", 0x22);
	const auto got = Rewards(f, 3);
	REQUIRE(got.size() == 1);
	CHECK(got[0].source == 30);
}

TEST("server rewards: a bad report is dropped, and nothing is sent")
{
	Fixture f;
	JoinAs(f, 1, "Host", 0x11);
	JoinAs(f, 2, "Bob", 0x22);
	Clear(f, { 1, 2 });
	f.fake->Deliver(1, Protocol::Encode(QuestReward{ 0, 0, RewardKind::kLine, QUEST, INFO, 0, {} }));  // nothing in it
	f.fake->Deliver(1, Protocol::Encode(QuestReward{ 0, 0, RewardKind::kStage, QUEST, 0x10000, 10, {} }));  // no such stage
	f.fake->Deliver(1, Protocol::Encode(QuestReward{ 0, 0, RewardKind::kLine, 0, INFO, 10, {} }));  // no quest
	CHECK(Rewards(f, 2).empty());
}

TEST("server rewards: each run of the server sends its own run id, so a game that stayed up knows a restart's ids from the old ones")
{
	// A Steam host's address is the same when the server starts again: its ids start at 1 again, its run id doesn't.
	std::uint32_t firstRun = 0;
	std::uint32_t firstId = 0;
	{
		Fixture f;
		JoinAs(f, 1, "Host", 0x11);
		JoinAs(f, 2, "Bob", 0x22);
		Clear(f, { 1, 2 });
		f.fake->Deliver(1, Report(RewardKind::kLine, INFO, 500));
		Did(f, 1, 30);
		f.fake->Deliver(1, Report(RewardKind::kStage, 30, 50, 150));
		const auto got = Rewards(f, 2);
		REQUIRE(got.size() == 2);
		CHECK(got[0].run != 0);
		CHECK(got[0].run == got[1].run);  // one run
		CHECK(got[0].id != got[1].id);
		firstRun = got[0].run;
		firstId = got[0].id;
	}
	Fixture f;
	JoinAs(f, 1, "Host", 0x11);
	JoinAs(f, 2, "Bob", 0x22);
	Clear(f, { 1, 2 });
	f.fake->Deliver(1, Report(RewardKind::kLine, OTHER_INFO, 200));
	const auto got = Rewards(f, 2);
	REQUIRE(got.size() == 1);
	CHECK(got[0].id == firstId);  // numbered from the start again ...
	CHECK(got[0].run != 0);
	CHECK(got[0].run != firstRun);  // ... in another run

	// Bob's game, up through the restart, gives the new run's reward 1 though it had the old run's.
	RewardBook::Receiver receiver;
	auto old = got[0];
	old.run = firstRun;
	old.source = INFO;
	CHECK(receiver.Judge(old, false, false, RewardBook::Clock::now()) == RewardBook::Verdict::kGive);
	CHECK(receiver.Judge(got[0], false, false, RewardBook::Clock::now()) == RewardBook::Verdict::kGive);
	CHECK(receiver.Judge(got[0], false, false, RewardBook::Clock::now()) == RewardBook::Verdict::kHad);
}
TEST("server rewards: a stage's reward is taken only from a game that said it did the stage; another player's stage is not theirs")
{
	Fixture    f;
	const auto host = JoinAs(f, 1, "Host", 0x11);
	JoinAs(f, 2, "Bob", 0x22);
	JoinAs(f, 3, "Cait", 0x33);
	Clear(f, { 1, 2, 3 });

	// A modified game reports a stage's reward with no stage of its own: refused, nobody sent it.
	f.fake->Deliver(1, Report(RewardKind::kStage, 40, 50, 150));
	CHECK(f.LoggedSoon(std::format("server: refused player {}'s quest reward (a stage's reward for a stage their game never reported)", host)));
	CHECK(Rewards(f, 2).empty());
	CHECK(Rewards(f, 3).empty());
	// Bob did stage 40; the host still didn't, so the host's report of its reward is still refused.
	Did(f, 2, 40);
	f.fake->Deliver(1, Report(RewardKind::kStage, 40, 50, 150));
	CHECK(Rewards(f, 3).empty());
	// The honest order: the stage, then its reward.
	Did(f, 1, 40);
	f.fake->Deliver(1, Report(RewardKind::kStage, 40, 50, 150));
	CHECK(Rewards(f, 2).size() == 1);
	CHECK(Rewards(f, 3).size() == 1);

	// The host did stage 50, and its game went and came back before its reward was reported: what it reported before still
	// counts (players by the identity their game says hello with).
	Did(f, 1, 50);
	Clear(f, { 1 });
	f.fake->Disconnect(1);
	CHECK(f.LoggedSoon(std::format("server: player {} left", host)));
	Clear(f, { 2, 3 });
	JoinAs(f, 4, "Host", 0x11);
	Clear(f, { 2, 3 });
	f.fake->Deliver(4, Report(RewardKind::kStage, 50, 20));
	CHECK(Rewards(f, 2).size() == 1);
}

TEST("server rewards: more than any turn-in gives is refused, an honest turn-in's is kept")
{
	Fixture    f;
	const auto host = JoinAs(f, 1, "Host", 0x11);
	JoinAs(f, 2, "Bob", 0x22);
	Clear(f, { 1, 2 });
	Did(f, 1, 30);
	Did(f, 1, 31);
	Did(f, 1, 32);

	// A line's reward with XP (a line's script hands over items only).
	f.fake->Deliver(1, Report(RewardKind::kLine, INFO, 500, 10));
	CHECK(f.LoggedSoon(std::format("server: refused player {}'s quest reward (a line's reward with XP)", host)));
	// An item count and XP past any turn-in's.
	f.fake->Deliver(1, Report(RewardKind::kLine, OTHER_INFO, RewardBook::MAX_COUNT + 1));
	CHECK(f.LoggedSoon(std::format("server: refused player {}'s quest reward (an item count past any turn-in's)", host)));
	f.fake->Deliver(1, Report(RewardKind::kStage, 30, 0, RewardBook::MAX_XP + 1));
	CHECK(f.LoggedSoon(std::format("server: refused player {}'s quest reward (XP past any turn-in's)", host)));
	f.fake->Deliver(1, Report(RewardKind::kStage, 31, Protocol::MAX_ITEM_COUNT, 100));
	CHECK(Rewards(f, 2).empty());

	// The largest honest ones are kept: Inst302's 500 caps, a turn-in's caps and its quest XP.
	f.fake->Deliver(1, Report(RewardKind::kLine, INFO, 500));
	f.fake->Deliver(1, Report(RewardKind::kStage, 32, RewardBook::MAX_COUNT, RewardBook::MAX_XP));
	CHECK(Rewards(f, 2).size() == 2);
}

TEST("server rewards: a player's rewards go at a turn-in's pace, and the same line again soon is refused")
{
	Fixture f;
	f.HoldClock();
	const auto host = JoinAs(f, 1, "Host", 0x11);
	const auto bob = JoinAs(f, 2, "Bob", 0x22);
	Clear(f, { 1, 2 });

	// A burst of PACE_BURST at once is kept (a conversation of reward lines, its stage); the next is refused.
	for (std::uint32_t i = 0; i < RewardBook::PACE_BURST; ++i) {
		f.fake->Deliver(1, Report(RewardKind::kLine, INFO + 0x100 + i, 5));
	}
	CHECK(Rewards(f, 2).size() == RewardBook::PACE_BURST);
	f.fake->Deliver(1, Report(RewardKind::kLine, INFO + 0x200, 5));
	CHECK(f.LoggedSoon(std::format("server: refused player {}'s quest reward (rewards faster than turn-ins come)", host)));
	CHECK(Rewards(f, 2).empty());
	// Bob's pace is his own.
	f.fake->Deliver(2, Report(RewardKind::kLine, INFO + 0x300, 5));
	CHECK(Rewards(f, 1).size() == 1);
	// A minute on, one more.
	f.Advance(RewardBook::PACE_EVERY);
	f.fake->Deliver(1, Report(RewardKind::kLine, INFO + 0x200, 5));
	CHECK(Rewards(f, 2).size() == 1);
	f.fake->Deliver(1, Report(RewardKind::kLine, INFO + 0x201, 5));
	CHECK(Rewards(f, 2).empty());

	// The same line from Bob again past SAME_TURN_IN but within REPEAT_GAP: refused; past REPEAT_GAP, another turn-in.
	f.Advance(RewardBook::SAME_TURN_IN);
	f.fake->Deliver(2, Report(RewardKind::kLine, INFO + 0x300, 5));
	CHECK(f.LoggedSoon(std::format("server: refused player {}'s quest reward (the same line or stage again)", bob)));
	CHECK(Rewards(f, 1).empty());
	f.Advance(RewardBook::REPEAT_GAP);
	f.fake->Deliver(2, Report(RewardKind::kLine, INFO + 0x300, 5));
	CHECK(Rewards(f, 1).size() == 1);
}

TEST("server: a stage reported as done earlier goes to the others with no player, one just done with who did it, and both are kept once")
{
	Fixture    f;
	const auto host = JoinAs(f, 1, "Host", 0x11);
	JoinAs(f, 2, "Bob", 0x22);
	Clear(f, { 1, 2 });
	f.fake->Deliver(1, Protocol::Encode(Protocol::QuestStage{ QUEST, 10, Protocol::QUEST_STAGE_EARLIER }, MT::kReportQuestStage));
	f.fake->Deliver(1, Protocol::Encode(Protocol::QuestStage{ QUEST, 20 }, MT::kReportQuestStage));
	f.fake->Deliver(1, Protocol::Encode(Protocol::QuestStage{ QUEST, 20, Protocol::QUEST_STAGE_EARLIER }, MT::kReportQuestStage));
	const auto got = Decoded(Received(f, 2), MT::kQuestStage, [](auto a_data) { return Protocol::DecodeQuestStage(a_data); });
	REQUIRE(got.size() == 2);
	CHECK(got[0].stage == 10);
	CHECK(got[0].playerId == 0);
	CHECK(got[1].stage == 20);
	CHECK(got[1].playerId == host);
}
