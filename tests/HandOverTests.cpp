#include "Test.h"

#include "StoryBook.h"
#include "game/HandOver.h"
#include "game/LocTypeAliases.h"

#include <algorithm>
#include <list>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

// The picks of a quest handed over (HandOver::Desk, src/game/HandOver.h, which StoryHandOver runs as it is; common/StoryBook.h):
// several games and the server between them. Only the game itself is played here.

namespace
{
	using namespace std::chrono_literals;
	using HandOver::Held;
	using HandOver::PlanIs;
	using HandOver::State;
	using HandOver::Word;
	using Protocol::RadiantFill;
	using Protocol::StoryPicks;

	constexpr std::uint32_t QUEST = 0x05000800, JOB = 0x05000801, PLACE = 0x05000100;
	const auto              start = HandOver::Clock::time_point{} + 1h;

	Protocol::StoryQuest Planned()
	{
		Protocol::StoryQuest quest{ 1, 0, 2, QUEST };
		quest.picks = { { 1, true }, { 4 } };
		return quest;
	}
	Protocol::StoryQuest PlannedJob()
	{
		Protocol::StoryQuest quest{ 1, 1, 2, JOB };
		quest.picks = { { 1, true } };
		quest.flags = Protocol::StoryQuest::kRepeats;
		return quest;
	}

	// One game: quests that pick a tower by a roll of its own when they start by themselves.
	struct Game
	{
		struct Quest
		{
			State                      state = State::kStopped;
			std::vector<RadiantFill>   fills;
			std::vector<std::uint16_t> done;
			int                        starts = 0;
		};
		std::uint32_t                         id = 0, roll = 0;
		std::map<std::uint32_t, Quest>        quests;
		std::set<std::uint32_t>               loaded{ 0x05000201, 0x05000202, 0x05000203 };
		bool                                  optional = true;   // the tower's alias
		int                                   tried = 0, warned = 0;
		bool                                  refuses = false;   // the game starts nothing
		std::set<std::uint32_t>               listed;            // what the tower's place has in its own list, loaded or not
		bool                                  byPlace = true;    // the tower's alias is filled from its place
		bool                                  reads = false;     // the game reads what it took from the place first, as it does: busy until Read
		bool                                  reserved = false;  // another quest here holds the tower: no start with it
		std::vector<HandOver::Clock::time_point> asked;          // starts with everybody's picks
		std::vector<std::uint32_t>            took;              // forms the game took from the place itself
		std::vector<std::string>              lines;
		HandOver::Clock::time_point           clock{};
		std::map<std::uint32_t, bool>         gate;
		std::vector<Held>                     held;     // by the hook, not yet taken
		std::map<std::uint32_t, bool>         answers;  // by stack: true, the call was made
		std::uint32_t                         stacks = 0;
		std::vector<StoryPicks>               out;
		std::vector<Word>                     said;
		std::vector<std::uint16_t>            ownStages, friendStages;
		std::set<std::uint32_t>               differs;
		HandOver::Desk<Game>                  desk{ *this };

		Quest&      Of(std::uint32_t a_quest = QUEST) { return quests[a_quest]; }
		State       StateOf(std::uint32_t a_quest) { return Of(a_quest).state; }
		std::string Name(std::uint32_t) const { return "a quest"; }

		std::optional<std::uint32_t> Resolve(const RadiantFill& a_fill) const
		{
			return a_fill.kind == 1 ? (a_fill.form == PLACE ? std::optional{ a_fill.form } : std::nullopt) : loaded.contains(a_fill.form) ? std::optional{ a_fill.form } : std::nullopt;
		}
		bool        Needs(std::uint32_t, std::uint32_t a_alias) const { return a_alias != 4 || !optional; }
		RadiantRules::InPlace PickInPlace(std::uint32_t, const std::vector<RadiantFill>&, const RadiantFill& a_fill) const
		{
			using RadiantRules::InPlace;
			return !byPlace ? InPlace::kNoPlace : listed.contains(a_fill.form) ? InPlace::kListed : InPlace::kNotListed;
		}
		std::string StartWithPicks(std::uint32_t a_quest, const std::vector<RadiantFill>& a_fills, const std::vector<RadiantFill>& a_fromPlace)
		{
			asked.push_back(clock);
			if (reserved) {
				return "another quest holds it";
			}
			std::vector<RadiantFill> fills{ { 1, 1, PLACE }, { 4, 0, roll } };
			for (const auto& force : a_fills) {
				CHECK(force.form == 0 || force.kind == 1 || loaded.contains(force.form));  // only what is here can be forced
				if (force.form == 0 && Needs(a_quest, force.alias)) {
					return "an alias that must fill is empty";  // as the game's own fill does
				}
				std::ranges::find(fills, force.alias, &RadiantFill::alias)->form = force.form;
			}
			for (const auto& take : a_fromPlace) {
				CHECK(listed.contains(take.form));
				std::ranges::find(fills, take.alias, &RadiantFill::alias)->form = take.form;
				took.push_back(take.form);
			}
			Began(a_quest, fills);
			if (reads && !a_fromPlace.empty()) {
				Of(a_quest).state = State::kBusy;
			}
			return {};
		}
		void Read() { Of().state = State::kRunning; }
		std::string StartOwn(std::uint32_t a_quest)
		{
			++tried;
			if (refuses) {
				return "the game refused";
			}
			Began(a_quest, { { 1, 1, PLACE }, { 4, 0, roll } });
			return {};
		}
		void Began(std::uint32_t a_quest, std::vector<RadiantFill> a_fills)
		{
			auto& quest = Of(a_quest);
			quest.state = State::kRunning;
			quest.fills = std::move(a_fills);
			quest.done.clear();
			++quest.starts;
		}
		std::vector<RadiantFill> PicksHere(std::uint32_t a_quest, const std::vector<Protocol::StoryPick>&) { return Of(a_quest).fills; }
		std::vector<Held>        TakeHeld() { return std::exchange(held, {}); }
		void                     SetGate(std::map<std::uint32_t, bool> a_gate) { gate = std::move(a_gate); }
		std::vector<std::uint16_t> Done(std::uint32_t a_quest) { return Of(a_quest).done; }
		void SetStage(std::uint32_t a_quest, std::uint16_t a_stage)
		{
			ownStages.push_back(a_stage);
			Of(a_quest).done.push_back(a_stage);
		}
		void Apply(const Protocol::QuestStage& a_stage, bool)
		{
			auto& done = Of(a_stage.quest).done;
			if (std::ranges::find(done, a_stage.stage) == done.end()) {
				friendStages.push_back(a_stage.stage);
				done.push_back(a_stage.stage);
			}
		}
		void Say(Word a_word, std::uint32_t) { said.push_back(a_word); }
		void Log(const std::string& a_line, bool a_warn)
		{
			lines.push_back(a_line);
			warned += a_warn;
		}
		std::ptrdiff_t Said(std::string_view a_part) const
		{
			return std::ranges::count_if(lines, [&](const std::string& l) { return l.contains(a_part); });
		}
		void Send(const StoryPicks& a_picks) { out.push_back(a_picks); }
		void Differs(std::uint32_t a_quest) { differs.insert(a_quest); }

		// The game's own call, once the hook lets it through.
		void Call(std::uint32_t a_quest, int a_stage)
		{
			if (Of(a_quest).state == State::kStopped) {
				StartOwn(a_quest);
			}
			if (a_stage >= 0 && Of(a_quest).state == State::kRunning) {
				Of(a_quest).done.push_back(static_cast<std::uint16_t>(a_stage));
			}
		}
		std::map<std::uint32_t, Held> asleep;
		void                          LetGo(const Held& a_held, bool a_call)
		{
			CHECK(asleep.erase(a_held.stack) == 1);  // each woken once
			answers[a_held.stack] = a_call;
			if (a_call) {
				Call(a_held.quest, a_held.stage);
			}
		}
		// A script here starts a quest, -1, or sets a stage of a stopped one. Its stack. a_friends: from a friend's stage.
		std::uint32_t Script(int a_stage = -1, std::uint32_t a_quest = QUEST, bool a_friends = false)
		{
			const auto stack = ++stacks;
			const auto it = gate.find(a_quest);
			if (it != gate.end() && (it->second || a_friends) && Of(a_quest).state == State::kStopped) {
				held.push_back({ a_quest, stack, a_stage });
				asleep.emplace(stack, held.back());
			} else {
				answers[stack] = true;
				Call(a_quest, a_stage);
			}
			return stack;
		}
		void FriendStage(std::uint16_t a_stage, HandOver::Clock::time_point a_now)
		{
			Protocol::QuestStage stage;
			stage.quest = QUEST;
			stage.stage = a_stage;
			if (!desk.Keeps(stage, true, a_now)) {
				Apply(stage, true);
			}
		}
		// The game saved, and that save loaded: its co-save's record comes back with it.
		void SaveAndLoad(HandOver::Clock::time_point a_now)
		{
			desk.BeforeSave(a_now);
			CHECK(asleep.empty());  // no save holds a script that waits for us
			const auto record = desk.Save();
			desk.Revert();
			desk.Load(record, [](std::uint32_t a_id) { return std::optional{ a_id }; }, a_now);
			desk.Loaded(a_now);
		}
	};

	struct Session
	{
		StoryBook                   server;
		std::list<Game>             games;  // each desk names its game
		std::set<std::uint32_t>     away;   // no session
		HandOver::Clock::time_point now = start;

		explicit Session(int a_games)
		{
			server.Take(Planned(), "Big.esm", true);
			server.Take(PlannedJob(), "Big.esm", true);
			for (int k = 0; k < a_games; ++k) {
				Join();
			}
			Run(200ms);  // each has seen the quest stopped
		}

		Game& operator[](std::size_t a_k) { return *std::next(games.begin(), static_cast<std::ptrdiff_t>(a_k)); }

		Game& Join()
		{
			auto& game = games.emplace_back();
			game.id = static_cast<std::uint32_t>(games.size());
			game.roll = 0x05000200 + game.id;
			Plan(game);
			return game;
		}
		void Plan(Game& a_game)
		{
			a_game.desk.SetUs(a_game.id);
			for (const auto& picks : server.AllPicks()) {
				a_game.desk.OnPicks(picks, now);  // before the plan is checked there
			}
			a_game.desk.SetQuests({ Planned(), PlannedJob() }, now);
			away.erase(a_game.id);
		}
		void Leave(Game& a_game)
		{
			a_game.desk.Clear();
			away.insert(a_game.id);
		}

		void Run(std::chrono::milliseconds a_for)
		{
			for (const auto until = now + a_for; now < until; now += 100ms) {
				for (auto& game : games) {
					game.clock = now;
					const bool here = !away.contains(game.id);
					game.desk.Alone(now, here ? PlanIs::kWhole : PlanIs::kNone, [](std::uint32_t) { return false; });
					if (here) {
						game.desk.Frame(now);
					}
				}
				for (auto& game : games) {
					for (const auto& picks : std::exchange(game.out, {})) {
						const auto took = server.TakePicks(picks, game.id);
						CHECK(took != StoryBook::Picked::kRefused);
						for (auto& to : games) {
							if (!away.contains(to.id) && (took != StoryBook::Picked::kOther || to.id == game.id)) {
								to.desk.OnPicks(*server.Picks(QUEST), now);
							}
						}
					}
				}
			}
		}
	};
}

TEST("hand over: with three players everyone's quest has the first game's picks, the one who joins late too")
{
	Session s{ 2 };
	const auto script = s[0].Script();  // the host's play starts it
	s.Run(1s);
	CHECK(s[0].Of().state == State::kRunning && s[0].answers.at(script));
	s[1].FriendStage(10, s.now);  // and its stage would at the friend's
	s.Run(1s);
	CHECK(s[1].Of().state == State::kRunning);
	CHECK(s[1].Of().fills == s[0].Of().fills);
	CHECK((s[1].friendStages == std::vector<std::uint16_t>{ 10 }));
	auto& carol = s.Join();
	carol.FriendStage(10, s.now);
	s.Run(1s);
	CHECK(carol.Of().fills == s[0].Of().fills);
	for (const auto& game : s.games) {
		CHECK(game.differs.empty());
	}
}

TEST("hand over: three who start the same quest at once make one start, with the picks of the first who asked")
{
	Session s{ 3 };
	for (auto& game : s.games) {
		game.Script();
	}
	for (auto& game : s.games) {
		CHECK(game.Of().state == State::kStopped);  // held: whose picks count isn't known yet
	}
	s.Run(2s);
	for (auto& game : s.games) {
		CHECK(game.Of().state == State::kRunning && game.Of().starts == 1);
		CHECK(game.Of().fills == s[0].Of().fills);
		CHECK(game.differs.empty() && game.asleep.empty());
	}
}

TEST("hand over: started by the game itself in two at once, which nothing holds, the second is told as differing and goes on as it was")
{
	Session s{ 3 };
	s[0].StartOwn(QUEST);
	s[1].StartOwn(QUEST);
	s[1].Of().done = { 5 };
	s.Run(3s);
	CHECK(s[0].Of().starts == 1 && s[0].differs.empty());
	CHECK(s[1].differs.contains(QUEST) && (s[1].said == std::vector<Word>{ Word::kDiffers }));
	CHECK(s[1].Of().starts == 1 && s[1].Of().state == State::kRunning);  // never stopped: a quest that runs once could be lost by it
	CHECK(s[1].Of().fills != s[0].Of().fills);
	CHECK((s[1].Of().done == std::vector<std::uint16_t>{ 5 }));
	s[2].FriendStage(5, s.now);
	s.Run(1s);
	CHECK(s[2].Of().fills == s[0].Of().fills);

	// One that ran before the plan came is told the same.
	auto& late = s.games.emplace_back();
	late.id = 4;
	late.roll = 0x05000203;
	late.StartOwn(QUEST);
	s.Plan(late);
	s.Run(3s);
	CHECK(late.differs.contains(QUEST) && late.Of().starts == 1);
	CHECK((late.said == std::vector<Word>{ Word::kDiffers }));
}

TEST("hand over: the one everybody's quest took dies there, and its kill waits in the game of the one who joins late, loaded there or not, with others of its type left")
{
	LocTypeAliases::Index index;
	index.Add(QUEST, 0, { 0x05000201, 0x05000202, 0x05000203 }, 4);
	const auto needs = [&](Game& a_game, std::uint32_t a_ref) {
		return index.Needs(index.Of(a_ref).front(), a_ref, a_game.desk.PickOf(QUEST, 4), [](std::uint32_t) { return true; });
	};
	Session s{ 2 };
	CHECK(!s[0].desk.PickOf(QUEST, 4));
	CHECK(!needs(s[1], 0x05000201));  // nobody has picked: any other will do
	s[0].StartOwn(QUEST);
	s.Run(1s);
	auto& late = s.Join();
	late.loaded.clear();
	for (auto* game : { &s[1], &late }) {
		CHECK(game->desk.PickOf(QUEST, 4) == 0x05000201u);
		CHECK(needs(*game, 0x05000201));
		CHECK(!needs(*game, 0x05000202) && !needs(*game, 0x05000203));
		CHECK(!game->desk.PickOf(QUEST, 9) && !game->desk.PickOf(JOB, 1));
	}
	s[1].desk.Clear();
	CHECK(!needs(s[1], 0x05000201));  // the plan is gone
}

TEST("hand over: a pick this game holds is everybody's by its id alone, found here by that id or not (a marker the game made a stand-in for)")
{
	const std::vector<RadiantFill> theirs{ { 1, 1, PLACE }, { 4, 0, 0x05000201 } };
	const auto                     unfound = [](const RadiantFill&) { return std::optional<std::uint32_t>{}; };
	CHECK(!HandOver::Differs(theirs, theirs, unfound));
	CHECK(HandOver::Differs(theirs, { { 1, 1, PLACE }, { 4, 0, 0x05000202 } }, unfound) == 4u);
}

TEST("hand over: when nobody's picks come for a friend's stage, one of those who wait picks for all")
{
	Session s{ 3 };
	s[1].FriendStage(10, s.now);
	s[2].FriendStage(10, s.now);
	s.Run(4s);
	CHECK(s[1].Of().state == State::kStopped && s[2].Of().state == State::kStopped);
	s.Run(3s);
	CHECK(s[1].Of().state == State::kRunning && s[2].Of().state == State::kRunning);
	CHECK(s[1].Of().fills == s[2].Of().fills);
	CHECK(s[0].Of().state == State::kStopped);  // nothing started it there
}

TEST("hand over: the one who was to pick leaves, and the next one does; one who stays silent doesn't stop the others for good")
{
	Session s{ 3 };
	s.server.TakePicks({ 0, QUEST }, 2);
	s[2].desk.OnPicks(*s.server.Picks(QUEST), s.now);
	s[2].Script();
	s.Run(10s);
	CHECK(s[2].Of().state == State::kStopped);
	s.server.Left(2);
	s[2].desk.OnPlayerLeft(2);
	s.games.erase(std::next(s.games.begin()));
	s.Run(1s);
	CHECK(s[1].Of().state == State::kRunning);
	CHECK(s.server.Picks(QUEST)->playerId == 3 && s.server.Picks(QUEST)->fills == s[1].Of().fills);

	Session silent{ 2 };
	silent.server.TakePicks({ 0, QUEST }, 9);
	silent[0].desk.OnPicks(*silent.server.Picks(QUEST), silent.now);
	silent[0].Script();
	silent.Run(29s);
	CHECK(silent[0].Of().state == State::kStopped);
	silent.Run(3s);
	CHECK(silent[0].Of().state == State::kRunning);
	CHECK(silent.server.Picks(QUEST)->playerId == 1);
}

TEST("hand over: a pick that isn't loaded here is waited for, said once, and the script goes on with its stage kept")
{
	Session s{ 2 };
	s[0].Script();
	s.Run(1s);
	auto& friends = s[1];
	friends.loaded.clear();
	const auto script = friends.Script(20);
	s.Run(14s);
	CHECK(friends.asleep.contains(script));
	s.Run(46s);
	CHECK(friends.Of().state == State::kStopped);
	CHECK(friends.answers.contains(script) && !friends.answers.at(script));  // it sleeps no longer than that
	CHECK(std::ranges::count(friends.said, Word::kWaits) == 1);
	friends.loaded = { 0x05000201 };
	s.Run(11s);
	CHECK(friends.Of().fills == s[0].Of().fills);
	CHECK((friends.ownStages == std::vector<std::uint16_t>{ 20 }));  // what the script asked for, once
	CHECK(friends.Of().starts == 1);
	s.Run(20s);
	CHECK(friends.ownStages.size() == 1);
}

TEST("hand over: a pick that isn't loaded here is taken from its place, so the quest starts wherever each of three players is, the late one too")
{
	Session s{ 2 };
	s[0].Script();
	s.Run(1s);
	const auto tower = s[0].roll;
	const auto far = [&](Game& a_game) {
		a_game.loaded.clear();
		a_game.listed = { 0x05000201, 0x05000202, 0x05000203 };
		a_game.reads = true;
	};
	const auto follows = [&](Game& a_game) {
		a_game.FriendStage(10, s.now);
		a_game.FriendStage(20, s.now);
		s.Run(1s);
		CHECK((a_game.took == std::vector<std::uint32_t>{ tower }));
		CHECK(a_game.friendStages.empty());  // the game still reads the tower: no stage before it runs
		a_game.FriendStage(30, s.now);
		a_game.Read();
		s.Run(1s);
		CHECK(a_game.Of().fills == s[0].Of().fills);
		CHECK((a_game.friendStages == std::vector<std::uint16_t>{ 10, 20, 30 }));  // in their order
		CHECK(a_game.said.empty() && a_game.differs.empty() && a_game.Of().starts == 1);
	};
	far(s[1]);
	follows(s[1]);
	s.Run(5min);
	auto& late = s.Join();
	far(late);
	follows(late);
	CHECK(s[1].Of().starts == 1);
}

TEST("hand over: a save made and loaded while the game still reads what it took from the place loses nothing")
{
	Session s{ 2 };
	s[0].Script();
	s.Run(1s);
	auto& friends = s[1];
	friends.loaded.clear();
	friends.listed = { s[0].roll };
	friends.reads = true;
	friends.FriendStage(10, s.now);
	s.Run(1s);
	CHECK(friends.Of().state == State::kBusy);
	friends.SaveAndLoad(s.now);  // the save has the quest with its pick, and the server sends the stages again
	friends.FriendStage(10, s.now);
	s.Run(1s);
	friends.Read();
	s.Run(1s);
	CHECK((friends.friendStages == std::vector<std::uint16_t>{ 10 }));
	CHECK(friends.differs.empty() && friends.Of().starts == 1);
}

TEST("hand over: each of several picks of one place is handed on for its own alias, those loaded here and those not, and what can't be had is named")
{
	using RadiantRules::InPlace;
	const std::vector<RadiantFill> theirs{ { 25, 0, 0x12 }, { 26, 0, 0x10 }, { 27, 0, 0x11 }, { 38, 0, 0x20 }, { 40, 0, 0 } };
	const auto                     needs = [](std::uint32_t) { return false; };
	for (unsigned here = 0; here < 16; ++here) {
		const auto is = [&](const RadiantFill& f) { return ((here >> (f.form == 0x20 ? 3 : f.form - 0x10)) & 1) != 0; };
		const auto out = HandOver::ForcesFor(theirs, [&](const RadiantFill& f) { return is(f) ? std::optional{ f.form } : std::nullopt; }, needs, [](const RadiantFill&) { return InPlace::kListed; });
		CHECK(out.waits.empty() && out.refused.empty());
		CHECK(out.forces.size() + out.fromPlace.size() == theirs.size());
		for (const auto& fill : theirs) {
			const auto& in = fill.form == 0 || is(fill) ? out.forces : out.fromPlace;
			CHECK(std::ranges::count(in, fill) == 1);
		}
	}
	const auto none = [](const RadiantFill&) { return std::optional<std::uint32_t>{}; };
	const auto out = HandOver::ForcesFor(theirs, none, needs, [](const RadiantFill& f) { return f.alias == 26 ? InPlace::kNoPlace : f.alias == 27 ? InPlace::kNotListed : InPlace::kListed; });
	CHECK(out.waits.contains("alias 26 is 00000010") && out.waits.contains("alias 27 is 00000011"));  // both, not the first alone
	CHECK(!out.waits.contains("alias 25") && !out.waits.contains("alias 38"));
	// An actor another game made has no place's list to be in.
	const std::vector<RadiantFill> made{ { 4, 0, 0xFF000123 } };
	CHECK(!HandOver::ForcesFor(made, none, needs, [](const RadiantFill&) { return InPlace::kListed; }).waits.empty());
}

TEST("hand over: a pick its place doesn't list, or that no place gives, waits until the player is near, and the log names it once")
{
	for (const bool byPlace : { false, true }) {
		Session s{ 2 };
		s[0].Script();
		s.Run(1s);
		auto& friends = s[1];
		friends.loaded.clear();
		friends.byPlace = byPlace;
		friends.listed = { 0x05000203 };  // another's
		friends.FriendStage(10, s.now);
		s.Run(60s);
		CHECK(friends.Of().state == State::kStopped && friends.asked.empty());
		CHECK((friends.said == std::vector<Word>{ Word::kWaits }));
		CHECK(friends.Said("alias 4 is 05000201") == 1);
		friends.loaded = { 0x05000201 };
		s.Run(11s);
		CHECK(friends.Of().fills == s[0].Of().fills && friends.took.empty());
		CHECK((friends.friendStages == std::vector<std::uint16_t>{ 10 }));
	}
}

TEST("hand over: a start with everybody's picks that this game refuses is asked again as a job is, when somebody joins, and when the game's play asks for it")
{
	Session s{ 2 };
	s[0].Script();
	s.Run(1s);
	auto& friends = s[1];
	friends.loaded.clear();
	friends.listed = { s[0].roll };
	friends.reserved = true;
	friends.FriendStage(10, s.now);
	const auto tries = [&](std::chrono::seconds a_for) {
		const auto before = friends.asked.size();
		s.Run(a_for);
		return friends.asked.size() - before;
	};
	CHECK(tries(19s) == 1);
	CHECK(friends.said.empty());
	CHECK(tries(2s) == 1);  // after 20 s
	CHECK((friends.said == std::vector<Word>{ Word::kRefused }));  // told once it failed twice
	CHECK(tries(58s) == 0);
	CHECK(tries(4s) == 1);  // a minute
	CHECK(tries(170s) == 0);
	CHECK(tries(12s) == 1);  // three
	CHECK(tries(10min) == 1);
	CHECK(tries(30min) == 1);
	CHECK(tries(30min) == 1);  // a job would stop here: a story comes once
	friends.desk.OnPlayerJoined(s.now);
	CHECK(tries(4s) == 0);
	CHECK(tries(2s) == 1);
	friends.Script(20);
	CHECK(tries(1s) == 1);
	CHECK(friends.said.size() == 1);
	friends.reserved = false;
	friends.desk.OnPlayerJoined(s.now);
	CHECK(tries(6s) == 1);
	CHECK(friends.Of().state == State::kRunning && friends.Of().fills == s[0].Of().fills);
	CHECK((friends.friendStages == std::vector<std::uint16_t>{ 10 }));  // what came meanwhile isn't lost
	CHECK(friends.Of().starts == 1);
}

TEST("hand over: a stage a script sets is set by its own call when the wait was short, and not once more")
{
	Session s{ 2 };
	s[0].Script(20);
	s.Run(2s);
	CHECK((s[0].Of().done == std::vector<std::uint16_t>{ 20 }) && s[0].ownStages.empty());
}

TEST("hand over: a start held as the game is saved is made after the load, by this game alone when the session is gone")
{
	Session s{ 2 };
	s[0].Script();
	s.Run(1s);
	auto& friends = s[1];
	friends.loaded.clear();
	friends.Script(20);
	s.Run(1s);
	friends.SaveAndLoad(s.now);
	CHECK(friends.Of().state == State::kStopped);

	// With the others: with everybody's picks, once they are here.
	auto with = friends.desk.Save();
	friends.loaded = { 0x05000201 };
	s.Run(11s);
	CHECK(friends.Of().fills == s[0].Of().fills && (friends.ownStages == std::vector<std::uint16_t>{ 20 }));
	CHECK(friends.desk.Save().empty());

	// Alone, from that same save: with its own, after a while in the world.
	Session alone{ 1 };
	alone.Leave(alone[0]);
	alone[0].desk.Load(with, [](std::uint32_t a_id) { return std::optional{ a_id }; }, alone.now);
	alone[0].desk.Loaded(alone.now);
	alone.Run(30s);
	CHECK(alone[0].Of().state == State::kStopped);  // they may be about to join
	alone.Run(31s);
	CHECK(alone[0].Of().state == State::kRunning && alone[0].Of().fills[1].form == alone[0].roll);
	CHECK((alone[0].ownStages == std::vector<std::uint16_t>{ 20 }));
	CHECK(alone[0].desk.Save().empty());
}

TEST("hand over: a start whose script went on is made with this game's picks when the session ends, and a sleeping one by its own call")
{
	Session s{ 2 };
	s[0].Script();
	s.Run(1s);
	auto& friends = s[1];
	friends.loaded.clear();
	friends.Script();
	s.Run(20s);
	s.Leave(friends);
	CHECK(friends.Of().state == State::kStopped);
	s.Run(61s);
	CHECK(friends.Of().state == State::kRunning && friends.Of().starts == 1);

	Session other{ 2 };
	other[0].Script();
	other.Run(1s);
	other[1].loaded.clear();
	const auto script = other[1].Script(20);
	other.Run(1s);
	other.Leave(other[1]);
	CHECK(other[1].answers.at(script) && other[1].Of().state == State::kRunning);
	other.Run(61s);
	CHECK(other[1].Of().starts == 1 && other[1].ownStages.empty());
}

TEST("hand over: something only the other game has is refused, and what a script asked for starts once no plan shares it")
{
	Session s{ 2 };
	s[0].StartOwn(QUEST);
	s[0].Of().fills[1].form = Protocol::RADIANT_UNSHARED_REF;
	s.Run(1s);
	auto& friends = s[1];
	friends.FriendStage(10, s.now);
	const auto script = friends.Script(20);
	s.Run(60s);
	CHECK(friends.Of().state == State::kStopped && !friends.answers.at(script));
	CHECK((friends.said == std::vector<Word>{ Word::kRefused }));
	friends.SaveAndLoad(s.now);
	s.Run(5s);
	CHECK(friends.Of().state == State::kStopped);
	s.Leave(friends);
	s.Run(61s);
	CHECK(friends.Of().state == State::kRunning && (friends.ownStages == std::vector<std::uint16_t>{ 20 }));
}

TEST("hand over: a start the game refuses alone too is given up after a few tries")
{
	Session s{ 1 };
	s[0].refuses = true;
	s[0].desk.Load(std::vector<std::uint8_t>{ 0, 8, 0, 5, 0 }, [](std::uint32_t a_id) { return std::optional{ a_id }; }, s.now);
	s.Leave(s[0]);
	s.Run(5min);
	CHECK(s[0].desk.Save().empty() && s[0].Of().state == State::kStopped);
}

TEST("hand over: the one who is to pick and whose game never starts the quest stops trying, and another's picks begin it anew")
{
	Session s{ 1 };
	s[0].refuses = true;
	s[0].Script(20);
	s.Run(5min);
	CHECK(s[0].tried == HandOver::MOST_TRIES);
	CHECK(s[0].warned == 1);
	CHECK(s[0].asleep.empty() && s[0].Of().state == State::kStopped);
	auto& other = s.Join();
	other.StartOwn(QUEST);
	s[0].FriendStage(10, s.now);
	s.Run(2s);
	CHECK(s[0].Of().state == State::kRunning && s[0].Of().fills == other.Of().fills);
	CHECK((s[0].ownStages == std::vector<std::uint16_t>{ 20 }));  // what the script asked for wasn't forgotten
	CHECK((s[0].friendStages == std::vector<std::uint16_t>{ 10 }));
}

TEST("hand over: a host alone whose quest was given up on gets it by playing on: the script's next start of it tries again")
{
	Session s{ 1 };
	s[0].refuses = true;
	s[0].Script(20);
	s.Run(5min);
	REQUIRE(s[0].tried == HandOver::MOST_TRIES && s[0].Of().state == State::kStopped);
	s.Run(5min);
	CHECK(s[0].tried == HandOver::MOST_TRIES);  // by itself it stays given up on
	// The game still refuses: as many tries again, and no more.
	s[0].Script(20);
	s.Run(5min);
	CHECK(s[0].tried == 2 * HandOver::MOST_TRIES);
	CHECK(s[0].asleep.empty());
	// What stood in its way is gone.
	s[0].refuses = false;
	s[0].Script(20);
	s.Run(2s);
	CHECK(s[0].Of().state == State::kRunning && s[0].Of().starts == 1);
	CHECK((s[0].Of().done == std::vector<std::uint16_t>{ 20 }));  // once, however often it was asked for
	CHECK(s[0].asleep.empty());
}

TEST("hand over: a start asked for again as the game saves is tried again after the load, for three players alike")
{
	Session s{ 3 };
	for (int k = 0; k < 3; ++k) {
		s[k].refuses = true;
	}
	s[0].Script();
	s.Run(5min);
	REQUIRE(s[0].Of().state == State::kStopped);
	for (int k = 0; k < 3; ++k) {
		s[k].refuses = false;
	}
	s[0].Script();
	s[0].desk.BeforeSave(s.now);  // it is held no longer than that
	CHECK(s[0].asleep.empty());
	s.Run(2s);
	CHECK(s[0].Of().state == State::kRunning);
	s[1].Script();
	s[2].Script();
	s.Run(2s);
	CHECK(s[1].Of().fills == s[0].Of().fills && s[2].Of().fills == s[0].Of().fills);
}

TEST("hand over: a place theirs has let go of stays empty where it may, and is this game's own pick where the quest can't start without")
{
	for (const bool optional : { true, false }) {
		Session s{ 2 };
		s[0].StartOwn(QUEST);
		s[0].Of().fills[1].form = 0;
		s.Run(1s);
		s[1].optional = optional;
		s[1].FriendStage(10, s.now);
		s.Run(2s);
		REQUIRE(s[1].Of().state == State::kRunning);
		CHECK(s[1].Of().fills[1].form == (optional ? 0 : s[1].roll));
		CHECK(s[1].differs.empty());
	}
}

TEST("hand over: a friend's stage starts a job here: held for their run of it, and made by a save's reader when a save came between")
{
	Session s{ 2 };
	const auto script = s[1].Script(-1, JOB, true);
	s.Run(7s);
	CHECK(s[1].asleep.contains(script));
	s.Run(2s);
	CHECK(s[1].answers.at(script) && s[1].Of(JOB).starts == 1);
	CHECK(s[1].desk.Save().empty());

	Session saved{ 2 };
	saved[1].Script(30, JOB, true);
	saved.Run(1s);
	saved[1].SaveAndLoad(saved.now);
	saved.Run(10s);
	CHECK(saved[1].Of(JOB).starts == 1 && (saved[1].ownStages == std::vector<std::uint16_t>{ 30 }));
	CHECK(saved[0].Script(-1, JOB) != 0 && saved[0].Of(JOB).starts == 1);  // one's own start of a job isn't held
}

TEST("hand over: after a load the quest starts with everybody's picks again, and one that ran with others is told apart")
{
	Session s{ 2 };
	s[0].Script();
	s.Run(1s);
	auto& friends = s[1];
	friends.FriendStage(10, s.now);
	s.Run(1s);
	friends.Of() = {};  // an earlier save
	friends.desk.Loaded(s.now);
	friends.FriendStage(10, s.now);
	s.Run(1s);
	CHECK(friends.Of().state == State::kRunning && friends.Of().fills == s[0].Of().fills && friends.differs.empty());
	friends.desk.Loaded(s.now);
	friends.Of().fills[1].form = 0x05000203;  // a save of another session
	s.Run(1s);
	CHECK(friends.differs.contains(QUEST) && friends.Of().starts == 1);
	friends.Of().state = State::kOver;
	friends.Script();
	s.Run(1s);
	CHECK(friends.asleep.empty());  // done here: its scripts go on
}

TEST("hand over: the record of what scripts asked for reads back, and a damaged one gives what it can")
{
	HandOver::Wanted wanted;
	wanted.Ask(QUEST, 20, start);
	wanted.Ask(QUEST, -1, start);
	wanted.Ask(JOB, 65535, start);
	auto                 bytes = wanted.Save();
	HandOver::Wanted     back;
	back.Load(bytes, [](std::uint32_t a_id) { return a_id == JOB ? std::nullopt : std::optional{ a_id + 0x01000000 }; }, start);
	CHECK(back.All().size() == 1 && (back.Take(QUEST + 0x01000000) == std::vector<std::uint16_t>{ 20 }));
	bytes.pop_back();
	back.Load(bytes, [](std::uint32_t a_id) { return std::optional{ a_id }; }, start);
	CHECK(back.Has(QUEST) && !back.Has(JOB));
}
