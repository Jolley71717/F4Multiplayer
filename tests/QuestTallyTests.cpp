// A quest's count of what became of a few people, one count for the session (src/game/QuestTally.h): the four synths of
// The Battle of Bunker Hill, whose search ended only in a game where one player had dealt with all of them.

#include "ServerFixture.h"

#include "StageAuthority.h"
#include "game/QuestTally.h"

#include <array>
#include <set>
#include <vector>

using namespace TestServer;

namespace
{
	using namespace QuestTally;
	using namespace std::chrono_literals;

	// A player's game: its script's variables, who lies dead there, and what it knows of the session.
	struct Game
	{
		Counts                  counts;
		std::array<bool, PARTS> dead{};
		Fates                   known;
		Watch                   watch;
		bool                    ended = false;
		bool                    hosting = false;

		// Its own player's line or kill, as the quest's script counts it.
		void Reset(std::size_t a_part)
		{
			counts.state[a_part] = 1;
			++counts.returned;
		}
		void Kill(std::size_t a_part)
		{
			dead[a_part] = true;
			++counts.killed;
			counts.state[a_part] = 1;
		}

		void Hear(std::size_t a_part, Fate a_fate)
		{
			known.Add(a_part, a_fate);
			if (a_fate == Fate::kKilled) {
				dead[a_part] = true;  // the death is shared
			}
			Settle();
		}
		void Settle()
		{
			if (!watch.Counting()) {
				counts = Reconcile(counts, known);
				ended = ended || Check(counts).allSettled;
			}
		}
	};

	struct Told
	{
		std::size_t part;
		Fate        fate;
	};

	std::vector<Told> Poll(Game& a_game, Clock::time_point a_now)
	{
		std::vector<Told> out;
		for (std::size_t part = 0; part < PARTS; ++part) {
			if (const auto fate = a_game.watch.See(part, a_game.counts.state[part], a_game.dead[part], a_game.hosting, a_game.known, a_now)) {
				a_game.known.Add(part, *fate);
				out.push_back({ part, *fate });
			}
		}
		a_game.Settle();
		return out;
	}

	// Every game looks, and tells the others, until nobody has anything new.
	void Share(std::vector<Game*> a_games, Clock::time_point& a_now)
	{
		for (int round = 0; round < 3; ++round) {
			for (auto* game : a_games) {
				for (const auto& told : Poll(*game, a_now)) {
					for (auto* other : a_games) {
						if (other != game) {
							other->Hear(told.part, told.fate);
						}
					}
				}
			}
			a_now += SETTLES;
		}
	}
}

TEST("quest tally: two players who share out the four end the search in both games")
{
	Game a, b;
	auto now = Clock::time_point{ 1h };
	Share({ &a, &b }, now);  // both look before anything happens
	a.Reset(0);
	b.Reset(1);
	Share({ &a, &b }, now);
	CHECK(!a.ended && !b.ended);
	CHECK(a.counts.returned == 2);
	a.Reset(2);
	b.Reset(3);
	Share({ &a, &b }, now);
	CHECK(a.ended && b.ended);
	CHECK(a.counts == b.counts);
	CHECK(a.counts.returned == 4);
	CHECK(a.counts.killed == 0);
}

TEST("quest tally: three players with one each, and one who joins late and does the last")
{
	Game a, b, c, late;
	auto now = Clock::time_point{ 1h };
	Share({ &a, &b, &c }, now);
	a.Reset(0);
	b.Kill(1);
	c.Reset(2);
	Share({ &a, &b, &c }, now);
	// The late one gets the list, and does the last.
	late.Hear(0, Fate::kReset);
	late.Hear(1, Fate::kKilled);
	late.Hear(2, Fate::kReset);
	CHECK(!late.ended);
	Share({ &late }, now);
	late.Reset(3);
	Share({ &a, &b, &c, &late }, now);
	CHECK(a.ended && b.ended && c.ended && late.ended);
	CHECK(late.counts.killed == 1);
	CHECK(late.counts.returned == 3);
	CHECK(late.counts == a.counts);
}

TEST("quest tally: a kill by each player is two kills in every game, and the search doesn't end as with all sent back")
{
	Game a, b;
	auto now = Clock::time_point{ 1h };
	Share({ &a, &b }, now);
	a.Kill(0);
	b.Kill(1);
	a.Reset(2);
	b.Reset(3);
	Share({ &a, &b }, now);
	CHECK(a.counts.killed == 2);
	CHECK(!a.ended && !b.ended);  // the script ends the search with fewer than two killed
	CHECK(Check(a.counts).objectives);
	CHECK(Check(a.counts).done);
}

TEST("quest tally: a fate heard twice, or again after a load, counts once")
{
	Game a;
	a.Hear(0, Fate::kReset);
	a.Hear(1, Fate::kFreed);
	const auto once = a.counts;
	a.Hear(0, Fate::kReset);
	a.Hear(1, Fate::kFreed);
	CHECK(a.counts == once);
	CHECK(once.returned == 1);
	CHECK(once.freed == 1);
	CHECK(once.state[1] == 0);  // one let go has no State

	// A save from before the friend's: the variables are back, the session's list comes again.
	a.counts = {};
	a.Settle();
	CHECK(a.counts == once);
}

TEST("quest tally: what this game counted before never goes down")
{
	Counts here;
	here.returned = 2;
	here.freed = 1;  // stage 95 sets it where it is 0
	here.state = { 1, 1, 0, 0 };
	CHECK(Reconcile(here, Fates{}) == here);
}

TEST("quest tally: the script finishes its own count before a fate is told or a friend's is written")
{
	Game a;
	auto now = Clock::time_point{ 1h };
	CHECK(Poll(a, now).empty());
	a.counts.state[0] = 1;  // the line's script has begun: its counter follows some frames later
	CHECK(Poll(a, now).empty());
	a.Hear(1, Fate::kReset);
	CHECK(a.counts.returned == 0);
	++a.counts.returned;
	CHECK(Poll(a, now + SETTLES - 1ms).empty());
	const auto told = Poll(a, now + SETTLES);
	CHECK(told.size() == 1);
	CHECK(told[0].part == 0);
	CHECK(told[0].fate == Fate::kReset);
	CHECK(a.counts.returned == 2);
	CHECK(a.counts.state[1] == 1);
	CHECK(Poll(a, now + SETTLES * 2).empty());  // told once
}

TEST("quest tally: a friend's fate is not told again as ours")
{
	Game a;
	a.Hear(2, Fate::kKilled);
	CHECK(a.counts.state[2] == 1);
	CHECK(Poll(a, Clock::time_point{ 1h }).empty());
	CHECK(Poll(a, Clock::time_point{ 2h }).empty());
}

TEST("quest tally: one sent back in one game and killed in another at once counts as killed alone")
{
	Fates known;
	CHECK(known.Add(0, Fate::kReset));
	CHECK(known.Add(0, Fate::kKilled));
	CHECK(!known.Add(0, Fate::kKilled));
	CHECK(known.Count(Fate::kReset) == 0);
	CHECK(known.Count(Fate::kKilled) == 1);
	CHECK(!known.Add(PARTS, Fate::kReset));
}

TEST("quest tally: the check is the script's own")
{
	CHECK(Check({}) == Ending{});
	CHECK((Check({ .state = { 1, 1, 1, 1 }, .returned = 3, .killed = 1 }) == Ending{ true, true, true }));
	CHECK((Check({ .state = { 1, 1, 1, 0 }, .returned = 3, .freed = 1 }) == Ending{ false, true, true }));
	CHECK((Check({ .state = { 1, 1, 1, 0 }, .returned = 3 }) == Ending{}));
}

// The host's save may be of a moment in the middle of it, with no session file that has the marks: they come from the
// script's variables again. A joiner's own earlier play is not the session's.
TEST("quest tally: a host's save in the middle of it is told from its variables, a joiner's own earlier play isn't")
{
	auto now = Clock::time_point{ 1h };
	Game host;
	host.hosting = true;
	host.Reset(0);
	host.Kill(1);
	host.counts.freed = 1;  // whom isn't said by the variables: stays this game's own
	CHECK(Poll(host, now).empty());
	const auto told = Poll(host, now + SETTLES);
	REQUIRE(told.size() == 2);
	CHECK(told[0].part == 0);
	CHECK(told[0].fate == Fate::kReset);
	CHECK(told[1].part == 1);
	CHECK(told[1].fate == Fate::kKilled);
	CHECK(host.known.Count(Fate::kFreed) == 0);
	CHECK(host.counts.freed == 1);

	Game joiner;
	joiner.Reset(0);
	CHECK(Poll(joiner, now).empty());
	CHECK(!joiner.watch.Counting());
	CHECK(Poll(joiner, now + SETTLES).empty());
	joiner.Reset(1);
	CHECK(Poll(joiner, now + SETTLES).empty());
	const auto theirs = Poll(joiner, now + SETTLES * 2);
	REQUIRE(theirs.size() == 1);
	CHECK(theirs[0].part == 1);
}

TEST("quest tally: one let go is known by the line, once the script counted it")
{
	auto  now = Clock::time_point{ 1h };
	Watch watch;
	CHECK(!watch.Freed(1, now));  // no line said: stage 95 sets the count itself
	watch.Line(2, 1, now);
	CHECK(watch.Counting());
	CHECK(!watch.Freed(1, now));
	watch.Line(2, 1, now + 5s);
	CHECK(!watch.Freed(1, now + 5s));
	CHECK(watch.Freed(2, now + 6s) == std::optional<std::size_t>{ 2 });
	CHECK(!watch.Counting());
	CHECK(!watch.Freed(3, now + 7s));
	// A line that counted nothing is let go.
	watch.Line(3, 2, now + 10s);
	CHECK(!watch.Freed(2, now + 10s + SETTLES));
	CHECK(!watch.Counting());
	CHECK(!watch.Freed(3, now + 20s));
}

TEST("quest tally: one let go and sent back after is settled, so the search can still end")
{
	Game a;
	a.Hear(0, Fate::kFreed);
	a.Hear(0, Fate::kReset);
	a.Hear(1, Fate::kReset);
	a.Hear(2, Fate::kReset);
	CHECK(!a.ended);
	a.Hear(3, Fate::kReset);
	CHECK(a.ended);
}

namespace
{
	constexpr auto          FALLOUT4 = StageRules::File::kFallout4;
	constexpr std::uint32_t BUNKER_HILL = 0x0A8258;

	StageAuthority::Quest In(std::uint32_t a_local) { return { "Fallout4.esm", a_local }; }
}

TEST("quest tally marks: each of a row's marks reads back as its person and fate; a real stage is a stage, any other number in the range nobody's")
{
	std::set<std::uint16_t> numbers;
	for (std::size_t part = 0; part < PARTS; ++part) {
		for (const auto fate : { Fate::kReset, Fate::kFreed, Fate::kKilled }) {
			const auto number = MarkOf(part, fate);
			CHECK(numbers.insert(number).second);
			const auto read = Read(FALLOUT4, BUNKER_HILL, number);
			CHECK(read.kind == Kind::kMark);
			CHECK(read.row == &ROWS[0]);
			CHECK(read.mark.part == part);
			CHECK(read.mark.fate == fate);
			CHECK(Read(FALLOUT4, 0x0E2058, number).kind == Kind::kUnknown);  // another quest's
			CHECK(Read(StageRules::File::kCoast, BUNKER_HILL, number).kind == Kind::kUnknown);
			CHECK(Read(std::nullopt, BUNKER_HILL, number).kind == Kind::kUnknown);
		}
	}
	for (const auto stage : std::array<std::uint16_t, 9>{ 0, 10, 60, 90, 95, 1500, 59999, 61000, 65535 }) {
		CHECK(Read(FALLOUT4, BUNKER_HILL, stage).kind == Kind::kStage);
	}
	CHECK(Read(FALLOUT4, BUNKER_HILL, FIRST_MARK + PARTS * FATES).kind == Kind::kUnknown);
	CHECK(Read(FALLOUT4, BUNKER_HILL, LAST_MARK).kind == Kind::kUnknown);
}

TEST("quest tally marks: no table of the stages has a number in the marks' range")
{
	for (const auto& row : StageRules::RULES) {
		CHECK(!IsMarkNumber(row.stage));
	}
	for (const auto& row : ROWS) {
		CHECK(!IsMarkNumber(row.from));
		CHECK(!IsMarkNumber(row.ends));
		CHECK(StageRules::Find(row.file, row.quest, MarkOf(0, Fate::kReset)) == nullptr);
	}
}

TEST("quest tally marks: the server takes a row's marks from anyone and keeps them on a load; an unknown one from nobody; a quest mod's own stage there is judged as its own")
{
	using StageAuthority::Refusal;
	const auto unknown = static_cast<std::uint16_t>(FIRST_MARK + PARTS * FATES);
	for (const bool host : { true, false }) {
		CHECK(StageAuthority::Judge(In(BUNKER_HILL), MarkOf(3, Fate::kKilled), host) == Refusal::kNone);
		CHECK(StageAuthority::Judge(In(BUNKER_HILL), unknown, host) == Refusal::kNoSuchMark);
		CHECK(StageAuthority::Judge(In(0x0E2058), MarkOf(0, Fate::kReset), host) == Refusal::kNoSuchMark);
		CHECK(StageAuthority::Judge({ "SomeStoryMod.esp", 0x801 }, MarkOf(0, Fate::kReset), host) == Refusal::kNotOfficial);
	}
	CHECK(StageAuthority::KeptOnLoad(In(BUNKER_HILL), MarkOf(0, Fate::kFreed)));
	CHECK(!StageAuthority::KeptOnLoad(In(BUNKER_HILL), unknown));
}

TEST("quest tally marks: a friend's mark reaches the others and a late joiner once; an unknown one reaches nobody")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });
	const auto mark = MarkOf(1, Fate::kReset);
	f.fake->Deliver(2, Protocol::Encode(Protocol::QuestStage{ BUNKER_HILL, mark }, MT::kReportQuestStage));
	f.fake->Deliver(1, Protocol::Encode(Protocol::QuestStage{ BUNKER_HILL, mark }, MT::kReportQuestStage));
	f.fake->Deliver(2, Protocol::Encode(Protocol::QuestStage{ BUNKER_HILL, FIRST_MARK + PARTS * FATES }, MT::kReportQuestStage));
	const auto live = Decoded(Received(f, 1), MT::kQuestStage, Protocol::DecodeQuestStage);
	REQUIRE(live.size() == 1);
	CHECK(live[0].quest == BUNKER_HILL);
	CHECK(live[0].stage == mark);
	CHECK(live[0].playerId != 0);
	CHECK(Decoded(Received(f, 2), MT::kQuestStage, Protocol::DecodeQuestStage).empty());

	JoinAs(f, 3, "Carol");
	std::vector<std::uint16_t> caughtUp;
	for (const auto& world : WorldStates(Received(f, 3))) {
		for (const auto& stage : world.questStages) {
			caughtUp.push_back(stage.stage);
		}
	}
	CHECK(caughtUp == std::vector<std::uint16_t>{ mark });
}
