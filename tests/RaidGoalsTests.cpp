// What a player's raid on a settlement asks of them, and how it ended (common/RaidGoals.h): on the wire, and through a real server.

#include "ServerFixture.h"

#include "FormTranslate.h"
#include "Name.h"
#include "RaidGoals.h"

#include <initializer_list>
#include <string>
#include <vector>

using namespace TestServer;

namespace
{
	using Goals = Protocol::RaidGoals;
	using Protocol::RaidEnd;
	using Bytes = std::vector<std::uint8_t>;
	using All = std::vector<Goals>;

	constexpr std::uint32_t BENCH = 0x000250FE;
	constexpr std::uint32_t OTHER_BENCH = 0x000250FF;
	constexpr std::uint32_t QUEST = 0x06000801;
	constexpr std::uint32_t OTHER_QUEST = 0x06000802;
	constexpr std::uint32_t RUNTIME = 0xFF000801;

	// One goal's raw bytes, as no Encode would write them.
	struct Raw
	{
		std::uint16_t index;
		std::string   text;
	};

	Bytes Packed(std::uint32_t a_bench, std::uint32_t a_quest, std::uint8_t a_end, const std::vector<Raw>& a_goals)
	{
		Protocol::Writer w{ MT::kRaidGoals };
		w.U32(0);
		w.U32(a_bench);
		w.U32(a_quest);
		w.U8(a_end);
		w.U8(static_cast<std::uint8_t>(a_goals.size()));
		for (const auto& goal : a_goals) {
			w.U16(goal.index);
			w.LongStr(goal.text, 0xFFFF);
		}
		return w.Data();
	}

	bool Reads(const Bytes& a_packet) { return Protocol::DecodeRaidGoals(a_packet).has_value(); }
	bool ReadsText(const std::string& a_text) { return Reads(Packed(BENCH, QUEST, 0, { { 10, a_text } })); }

	// The raids in a player's world, by workbench.
	Bytes Raids(std::initializer_list<std::uint32_t> a_benches)
	{
		Protocol::OwnSettlements own{ .tellsOwned = false, .tellsRaids = true };
		for (const auto bench : a_benches) {
			own.raids.push_back({ .bench = bench });
		}
		return Protocol::Encode(own);
	}

	Goals Asks(std::initializer_list<std::uint16_t> a_indices, std::uint32_t a_bench = BENCH, std::uint32_t a_quest = QUEST)
	{
		Goals goals{ .bench = a_bench, .quest = a_quest };
		for (const auto index : a_indices) {
			goals.goals.push_back({ index, "Goal " + std::to_string(index) });
		}
		return goals;
	}

	Goals Ends(RaidEnd a_end, std::uint32_t a_bench = BENCH, std::uint32_t a_quest = QUEST) { return { .bench = a_bench, .quest = a_quest, .end = a_end }; }

	Goals Of(Goals a_goals, std::uint32_t a_raider)
	{
		a_goals.raider = a_raider;
		return a_goals;
	}

	void Says(Fixture& a_f, PeerId a_peer, Bytes a_packet)
	{
		a_f.fake->Deliver(a_peer, std::move(a_packet));
		Sync(a_f, a_peer);
	}

	void Says(Fixture& a_f, PeerId a_peer, const Goals& a_goals) { Says(a_f, a_peer, Protocol::Encode(a_goals)); }

	// What a player was told of raids' goals since asked last.
	All Hears(Fixture& a_f, PeerId a_peer)
	{
		return Decoded(Received(a_f, a_peer), MT::kRaidGoals, Protocol::DecodeRaidGoals);
	}
}

TEST("raid goals on the wire: a message comes back as it went; too many goals and too long a text are cut as it is written")
{
	auto goals = Of(Asks({ 0, 10, 65535 }), 3);
	goals.goals[1].text.clear();  // their game couldn't read it
	goals.goals[2].text = "\xC3\x9C\xE2\x82\xAC\xF0\x9F\x98\x80 <b>";
	CHECK(Protocol::DecodeRaidGoals(Protocol::Encode(goals)) == goals);
	for (const auto end : { RaidEnd::kWon, RaidEnd::kFailed, RaidEnd::kCalledOff, RaidEnd::kForgotten }) {
		CHECK(Protocol::DecodeRaidGoals(Protocol::Encode(Ends(end))) == Ends(end));
	}

	Goals many = Asks({});
	for (std::uint16_t i = 0; i < Protocol::MAX_RAID_GOALS + 3; ++i) {
		many.goals.push_back({ i, std::string(Protocol::MAX_RAID_GOAL_TEXT - 1, 'a') + "\xE2\x82\xAC" });  // cut through its last character
	}
	const auto read = Protocol::DecodeRaidGoals(Protocol::Encode(many));
	REQUIRE(read);
	CHECK(read->goals.size() == Protocol::MAX_RAID_GOALS);
	CHECK(read->goals.back().text == std::string(Protocol::MAX_RAID_GOAL_TEXT - 1, 'a'));
}

TEST("raid goals on the wire: what breaks a rule or a limit doesn't decode")
{
	CHECK(Reads(Packed(BENCH, QUEST, 0, { { 10, "a" }, { 20, "b" } })));
	CHECK(!Reads(Packed(0, QUEST, 0, {})));
	CHECK(!Reads(Packed(RUNTIME, QUEST, 0, {})));
	CHECK(!Reads(Packed(BENCH, RUNTIME, 0, {})));
	CHECK(Reads(Packed(BENCH, 0, 0, {})));  // of a plugin the receiver lacks
	CHECK(Reads(Packed(BENCH, QUEST, 4, {})));
	CHECK(!Reads(Packed(BENCH, QUEST, 5, {})));
	for (std::uint8_t end = 1; end <= 4; ++end) {
		CHECK(!Reads(Packed(BENCH, QUEST, end, { { 10, "a" } })));
	}
	std::vector<Raw> most;
	for (std::uint16_t i = 0; i < Protocol::MAX_RAID_GOALS; ++i) {
		most.push_back({ i, "a" });
	}
	CHECK(Reads(Packed(BENCH, QUEST, 0, most)));
	most.push_back({ 99, "a" });
	CHECK(!Reads(Packed(BENCH, QUEST, 0, most)));
	CHECK(!Reads(Packed(BENCH, QUEST, 0, { { 20, "a" }, { 10, "b" } })));
	CHECK(!Reads(Packed(BENCH, QUEST, 0, { { 10, "a" }, { 10, "b" } })));

	CHECK(ReadsText(std::string(Protocol::MAX_RAID_GOAL_TEXT, 'a')));
	CHECK(!ReadsText(std::string(Protocol::MAX_RAID_GOAL_TEXT + 1, 'a')));
	for (const auto* text : { "\n", "a\x1F", "a\x7F", "\xC2\x80", "a\xC2\x9F" }) {
		CHECK(!ReadsText(text));  // control characters
	}
	CHECK(!ReadsText(std::string(1, '\0')));
	CHECK(ReadsText("\xC2\xA0"));  // the first past them
	for (const auto* text : { "\x80", "\xC3", "\xC0\x80", "\xC1\x81", "\xE0\x82\x80", "\xE2\x82", "\xED\xA0\x80", "\xF0\x82\x82\xAC", "\xF4\x90\x80\x80", "\xF8\x88\x80\x80\x80", "\xC3(" }) {
		CHECK(!Name::ValidUtf8(text));
		CHECK(!ReadsText(text));
	}
	for (const auto* text : { "\xED\x9F\xBF", "\xEE\x80\x80", "\xF4\x8F\xBF\xBF", "\xF0\x90\x80\x80", "\xE0\xA0\x80" }) {
		CHECK(Name::ValidUtf8(text));
		CHECK(ReadsText(text));
	}

	auto packet = Protocol::Encode(Asks({ 10 }));
	packet.push_back(0);
	CHECK(!Reads(packet));
	packet.resize(packet.size() - 2);
	CHECK(!Reads(packet));
}

TEST("raid goals on the wire: a game without the quest's plugin still hears the goals, one without the workbench's hears nothing")
{
	const std::vector<std::string> session{ "Fallout4.esm", "Workbench.esm", "Nuka.esm" };
	const auto                     told = Protocol::Encode(Of(Asks({ 10 }, 0x01000800, 0x02000801), 3));
	const auto                     heard = [&](const std::vector<std::string>& a_plugins) {
		const FormIds::Mapper mapper{ a_plugins, session };
		return Protocol::DecodeRaidGoals(FormTranslate::Translate(told, mapper, FormTranslate::Way::kToLocal).packet);
	};
	CHECK(heard({ "Fallout4.esm", "Nuka.esm", "Workbench.esm" }) == Of(Asks({ 10 }, 0x02000800, 0x01000801), 3));
	CHECK(heard({ "Fallout4.esm", "Workbench.esm" }) == Of(Asks({ 10 }, 0x01000800, 0), 3));
	CHECK(!heard({ "Fallout4.esm", "Nuka.esm" }));
	const FormIds::Mapper noWorkbench{ { "Fallout4.esm", "Nuka.esm" }, session };
	CHECK(FormTranslate::Translate(told, noWorkbench, FormTranslate::Way::kToLocal).kind == FormTranslate::Result::Kind::kDropped);
}

TEST("raid goals: only a raider's own raid, underway at that workbench, counts; the others hear what is news, and whose it is")
{
	Fixture f;  // (the session shares no workshop)
	const auto anne = JoinAs(f, 1, "Anne");
	JoinAs(f, 2, "Bob");
	JoinAs(f, 3, "Cleo");
	Says(f, 1, Asks({ 10 }));  // before the raid is told
	Says(f, 1, Raids({ BENCH }));
	Says(f, 2, Asks({ 10 }));                // Anne's raid, not theirs
	Says(f, 1, Asks({ 10 }, OTHER_BENCH));   // no raid there
	Says(f, 1, Ends(RaidEnd::kWon));         // no goals were told
	for (const PeerId peer : { 1, 2, 3 }) {
		CHECK(Hears(f, peer).empty());
	}
	CHECK(f.LoggedTimes("told of a raid") == 1);
	CHECK(!f.Logged("Goal"));

	Says(f, 1, Of(Asks({ 10 }), 77));  // whoever's it says it is
	Says(f, 1, Asks({ 10 }));          // no news
	Says(f, 1, Asks({ 10, 20 }));
	Says(f, 1, Asks({}));
	const All told{ Of(Asks({ 10 }), anne), Of(Asks({ 10, 20 }), anne), Of(Asks({}), anne) };
	CHECK(Hears(f, 1).empty());
	CHECK(Hears(f, 2) == told);
	CHECK(Hears(f, 3) == told);

	Says(f, 1, Asks({ 10 }, OTHER_BENCH, 0));  // no raid there, whatever its quest
	Says(f, 1, Asks({ 10 }, BENCH, 0));        // its quest is of a plugin the session lacks
	Says(f, 1, Ends(RaidEnd::kWon, BENCH, 0));
	CHECK((Hears(f, 3) == All{ Of(Asks({ 10 }, BENCH, 0), anne), Of(Ends(RaidEnd::kWon, BENCH, 0), anne) }));

	Says(f, 1, Asks({ 10 }));
	Says(f, 1, Asks({ 10 }, BENCH, OTHER_QUEST));  // another raid there, in place of the first
	CHECK((Hears(f, 3) == All{ Of(Asks({ 10 }), anne), Of(Asks({ 10 }, BENCH, OTHER_QUEST), anne) }));
	Says(f, 2, Ends(RaidEnd::kWon));  // not theirs to end
	Says(f, 1, Ends(RaidEnd::kWon));  // the first's, which is none any more
	CHECK(Hears(f, 3).empty());
	Says(f, 1, Ends(RaidEnd::kWon, BENCH, OTHER_QUEST));
	CHECK((Hears(f, 3) == All{ Of(Ends(RaidEnd::kWon, BENCH, OTHER_QUEST), anne) }));
}

TEST("raid goals: a joiner hears those underway once, after the raids themselves, and nothing of one that is over")
{
	Fixture f;
	const auto anne = JoinAs(f, 1, "Anne");
	const auto bob = JoinAs(f, 2, "Bob");
	Says(f, 1, Raids({ BENCH, OTHER_BENCH }));
	Says(f, 2, Raids({ BENCH }));
	Says(f, 1, Asks({ 10 }));
	Says(f, 1, Asks({ 20 }));
	Says(f, 1, Asks({ 30 }, OTHER_BENCH));
	Says(f, 1, Ends(RaidEnd::kFailed, OTHER_BENCH));  // (still on the list of raids)
	Says(f, 2, Asks({ 40 }));
	JoinAs(f, 3, "Cleo");
	const auto got = Received(f, 3);
	const All  live{ Of(Asks({ 20 }), anne), Of(Asks({ 40 }), bob) };
	CHECK(Decoded(got, MT::kRaidGoals, Protocol::DecodeRaidGoals) == live);
	const auto at = [&](MT a_type) { return std::ranges::find(got, a_type, [](const auto& a_packet) { return Protocol::PeekType(a_packet).value_or(MT{}); }); };
	REQUIRE(at(MT::kSettlementRunners) != got.end());
	CHECK(at(MT::kSettlementRunners) < at(MT::kRaidGoals));
}

TEST("raid goals: an end is told once, and the same raid after it afresh")
{
	Fixture f;
	const auto anne = JoinAs(f, 1, "Anne");
	JoinAs(f, 2, "Bob");
	Says(f, 1, Raids({ BENCH }));
	for (int round = 0; round < 2; ++round) {
		Says(f, 1, Asks({ 10 }));
		Says(f, 1, Ends(RaidEnd::kWon));
		Says(f, 1, Ends(RaidEnd::kWon));
		Says(f, 1, Ends(RaidEnd::kFailed));
		CHECK((Hears(f, 2) == All{ Of(Asks({ 10 }), anne), Of(Ends(RaidEnd::kWon), anne) }));
	}
}

TEST("raid goals: as the raider leaves, or loads a save without the raid, the others are told it is forgotten, and no end")
{
	Fixture f;
	const auto anne = JoinAs(f, 1, "Anne");
	const auto bob = JoinAs(f, 2, "Bob");
	JoinAs(f, 3, "Cleo");
	Says(f, 1, Raids({ BENCH }));
	Says(f, 2, Raids({ BENCH, OTHER_BENCH }));
	Says(f, 1, Asks({ 10 }));
	Says(f, 2, Asks({ 20 }));
	Says(f, 2, Asks({ 30 }, OTHER_BENCH));
	Clear(f, { 1, 2, 3 });
	f.fake->Drop(1);
	REQUIRE(f.fake->Settle());
	CHECK((Hears(f, 2) == All{ Of(Ends(RaidEnd::kForgotten), anne) }));
	CHECK((Hears(f, 3) == All{ Of(Ends(RaidEnd::kForgotten), anne) }));
	Says(f, 2, Raids({ BENCH }));  // the one of the two that is gone
	CHECK((Hears(f, 3) == All{ Of(Ends(RaidEnd::kForgotten, OTHER_BENCH), bob) }));
	CHECK(Hears(f, 2).empty());
	JoinAs(f, 4, "Dora");
	CHECK((Hears(f, 4) == All{ Of(Asks({ 20 }), bob) }));
}

TEST("raid goals: an end just before the raid leaves the list is all that is told; one just after it comes too late")
{
	Fixture f;
	const auto anne = JoinAs(f, 1, "Anne");
	JoinAs(f, 2, "Bob");
	Says(f, 1, Raids({ BENCH }));
	Says(f, 1, Asks({ 10 }));
	Clear(f, { 2 });
	Says(f, 1, Ends(RaidEnd::kCalledOff));
	Says(f, 1, Raids({}));
	CHECK((Hears(f, 2) == All{ Of(Ends(RaidEnd::kCalledOff), anne) }));

	Says(f, 1, Raids({ BENCH }));
	Says(f, 1, Asks({ 10 }));
	Clear(f, { 2 });
	Says(f, 1, Raids({}));
	Says(f, 1, Ends(RaidEnd::kCalledOff));
	CHECK((Hears(f, 2) == All{ Of(Ends(RaidEnd::kForgotten), anne) }));
}
