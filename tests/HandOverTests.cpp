#include "Test.h"

#include "StoryBook.h"
#include "game/HandOver.h"

#include <array>
#include <map>
#include <set>
#include <string>
#include <vector>

// The picks of a quest handed over (src/game/HandOver.h, common/StoryBook.h): several games and the server between them.

namespace
{
	using namespace std::chrono_literals;
	using HandOver::Book;
	using HandOver::Do;
	using HandOver::State;
	using Protocol::RadiantFill;
	using Protocol::StoryPicks;

	constexpr std::uint32_t QUEST = 0x05000800, PLACE = 0x05000100;
	const auto              start = HandOver::Clock::time_point{} + 1h;

	// One game: a quest that picks a tower by a roll of its own when it starts by itself.
	struct Game
	{
		std::uint32_t                         id = 0, roll = 0;
		Book                                  book;
		State                                 state = State::kStopped;
		std::vector<RadiantFill>              fills;
		std::set<std::uint32_t>               loaded{ 0x05000201, 0x05000202, 0x05000203 };
		std::vector<Do>                       did;
		std::vector<StoryPicks>               out;
		bool                                  differs = false;

		void StartOwn()
		{
			state = State::kRunning;
			fills = { { 1, 1, PLACE }, { 4, 0, roll } };
		}

		std::optional<std::uint32_t> Resolve(const RadiantFill& a_fill) const
		{
			return a_fill.kind == 1 ? (a_fill.form == PLACE ? std::optional{ a_fill.form } : std::nullopt) : loaded.contains(a_fill.form) ? std::optional{ a_fill.form } : std::nullopt;
		}

		void Frame(HandOver::Clock::time_point a_now)
		{
			const auto resolve = [&](const RadiantFill& f) { return Resolve(f); };
			for (const auto& step : book.Poll(a_now, [&](std::uint32_t) { return state; })) {
				did.push_back(step.what);
				switch (step.what) {
				case Do::kAsk:
					out.push_back({ 0, QUEST });
					break;
				case Do::kReport:
					out.push_back({ 0, QUEST, fills });
					break;
				case Do::kCompare:
					differs = HandOver::Differs(*book.Fills(QUEST), fills, resolve).has_value();
					break;
				case Do::kStart:
					if (const auto forced = HandOver::ForcesFor(*book.Fills(QUEST), resolve); !forced.refused.empty()) {
						book.Refuse(QUEST);
					} else if (!forced.waits.empty()) {
						book.CannotYet(QUEST);
					} else {
						state = State::kRunning;
						fills = forced.forces;
					}
					break;
				case Do::kStartOwn:
					StartOwn();
					break;
				default:
					break;
				}
			}
		}
	};

	struct Session
	{
		StoryBook                   server;
		std::vector<Game>           games;
		HandOver::Clock::time_point now = start;

		explicit Session(int a_games)
		{
			Protocol::StoryQuest quest{ 1, 0, 1, QUEST };
			quest.picks = { { 1, true }, { 4 } };
			server.Take(quest, "Big.esm", true);
			for (int k = 0; k < a_games; ++k) {
				Join();
			}
		}

		Game& Join()
		{
			auto& game = games.emplace_back();
			game.id = static_cast<std::uint32_t>(games.size());
			game.roll = 0x05000200 + game.id;
			game.book.SetUs(game.id);
			for (const auto& picks : server.AllPicks()) {
				game.book.OnPicks(picks);  // before the plan is checked there
			}
			game.book.SetQuests({ QUEST });
			return game;
		}

		void Run(std::chrono::milliseconds a_for)
		{
			for (const auto until = now + a_for; now < until; now += 100ms) {
				for (auto& game : games) {
					game.Frame(now);
				}
				for (auto& game : games) {
					for (const auto& picks : std::exchange(game.out, {})) {
						const auto took = server.TakePicks(picks, game.id);
						CHECK(took != StoryBook::Picked::kRefused);
						for (auto& to : games) {
							if (took != StoryBook::Picked::kOther || to.id == game.id) {
								to.book.OnPicks(*server.Picks(QUEST));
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
	s.games[0].StartOwn();                       // the host's play starts it
	s.games[1].book.Hold(QUEST, s.now);          // its stage would start it at the friend's
	s.Run(1s);
	CHECK(s.games[1].state == State::kRunning);
	CHECK(s.games[1].fills == s.games[0].fills);
	auto& carol = s.Join();
	carol.book.Hold(QUEST, s.now);
	s.Run(1s);
	CHECK(carol.fills == s.games[0].fills);
	for (const auto& game : s.games) {
		CHECK(!game.differs);
		CHECK(std::ranges::count(game.did, Do::kStartOwn) == 0);
	}
}

TEST("hand over: when nobody's picks come, one of those who wait picks for all")
{
	Session s{ 3 };
	s.games[1].book.Hold(QUEST, s.now);
	s.games[2].book.Hold(QUEST, s.now);
	s.Run(4s);
	CHECK(s.games[1].state == State::kStopped && s.games[2].state == State::kStopped);
	s.Run(3s);
	CHECK(s.games[1].state == State::kRunning && s.games[2].state == State::kRunning);
	CHECK(s.games[1].fills == s.games[2].fills);
	CHECK(s.games[0].state == State::kStopped);  // nothing started it there
}

TEST("hand over: the one who was to pick leaves, and the next one does")
{
	Session s{ 3 };
	s.server.TakePicks({ 0, QUEST }, 2);
	s.games[2].book.OnPicks(*s.server.Picks(QUEST));
	s.games[2].book.Hold(QUEST, s.now);
	s.Run(10s);
	CHECK(s.games[2].state == State::kStopped);
	s.server.Left(2);
	s.games[2].book.OnPlayerLeft(2);
	s.games.erase(s.games.begin() + 1);
	s.Run(6s);
	CHECK(s.games[1].state == State::kRunning);
	CHECK(s.server.Picks(QUEST)->playerId == 3 && s.server.Picks(QUEST)->fills == s.games[1].fills);
}

TEST("hand over: one who is to pick and stays silent doesn't stop the others for good")
{
	Session s{ 2 };
	s.server.TakePicks({ 0, QUEST }, 9);
	s.games[0].book.OnPicks(*s.server.Picks(QUEST));
	s.games[0].book.Hold(QUEST, s.now);
	s.Run(29s);
	CHECK(s.games[0].state == State::kStopped);
	s.Run(3s);
	CHECK(s.games[0].state == State::kRunning);
	CHECK(s.server.Picks(QUEST)->playerId == 1);
}

TEST("hand over: two games that started it by themselves at once: the second is told it differs, and nobody else")
{
	Session s{ 3 };
	s.games[0].StartOwn();
	s.games[1].StartOwn();
	s.Run(2s);
	CHECK(!s.games[0].differs);
	CHECK(s.games[1].differs);
	s.games[2].book.Hold(QUEST, s.now);
	s.Run(1s);
	CHECK(s.games[2].fills == s.games[0].fills);
}

TEST("hand over: a pick that isn't loaded here is waited for, said once, and never replaced by an own one")
{
	Session s{ 2 };
	s.games[0].StartOwn();
	s.games[1].loaded.clear();
	s.games[1].book.Hold(QUEST, s.now);
	s.Run(60s);
	auto& friends = s.games[1];
	CHECK(friends.state == State::kStopped && friends.book.Held(QUEST));
	CHECK(std::ranges::count(friends.did, Do::kWait) == 1);
	friends.loaded = { 0x05000201 };
	s.Run(1s);
	CHECK(friends.fills == s.games[0].fills);
	CHECK(std::ranges::count(friends.did, Do::kRelease) == 1);
	CHECK(std::ranges::count(friends.did, Do::kStartOwn) == 0);
}

TEST("hand over: something only the other game has is refused, and the quest stays unstarted here")
{
	Session s{ 2 };
	s.games[0].StartOwn();
	s.games[0].fills[1].form = Protocol::RADIANT_UNSHARED_REF;
	s.games[1].book.Hold(QUEST, s.now);
	s.Run(60s);
	CHECK(s.games[1].state == State::kStopped && s.games[1].book.Refused(QUEST) && !s.games[1].book.Held(QUEST));
	const auto resolve = [&](const RadiantFill& f) { return s.games[1].Resolve(f); };
	CHECK(HandOver::ForcesFor({ { 1, 1, 0x05000101 } }, resolve).refused.contains("05000101"));
	const auto empty = HandOver::ForcesFor({ { 4, 0, 0 } }, resolve);
	CHECK(empty.refused.empty() && empty.waits.empty() && empty.forces.size() == 1 && empty.forces[0].form == 0);
}

TEST("hand over: after a load the quest starts with everybody's picks again, and one that ran with others is told apart")
{
	Session s{ 2 };
	s.games[0].StartOwn();
	s.games[1].book.Hold(QUEST, s.now);
	s.Run(1s);
	auto& friends = s.games[1];
	friends.state = State::kStopped;  // an earlier save
	friends.book.Loaded();
	friends.book.Hold(QUEST, s.now);
	s.Run(1s);
	CHECK(friends.state == State::kRunning && friends.fills == s.games[0].fills && !friends.differs);
	friends.book.Loaded();
	friends.fills[1].form = 0x05000203;  // a save of another session
	s.Run(1s);
	CHECK(friends.differs);
	friends.state = State::kOver;
	friends.book.Hold(QUEST, s.now);
	s.Run(1s);
	CHECK(!friends.book.Held(QUEST));  // done here: its scripts go on
}
