// A story choice asked for before it is made (src/game/ChoiceAsk.h): the asking game alone, and several of them with the
// server's book (common/StoryChoices.h) between them.

#include "Test.h"

#include "StoryChoices.h"
#include "game/ChoiceAsk.h"
#include "game/HandOver.h"

#include <atomic>
#include <deque>
#include <map>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace
{
	using namespace std::chrono_literals;
	using ChoiceAsk::Act;
	using ChoiceAsk::Asker;
	using ChoiceAsk::Gate;
	using ChoiceAsk::Out;
	using ChoiceAsk::Told;
	using ChoiceAsk::Waits;
	using Protocol::ChoiceAnswer;
	using Ask = Protocol::ChoiceAsk;
	using StoryChoices::kCabotHouse;
	using StoryChoices::kMassFusion;
	using StoryChoices::NO_SIDE;
	using Stage = std::pair<std::uint32_t, std::uint16_t>;

	constexpr std::uint8_t  INSTITUTE = 0, BROTHERHOOD = 1, KILLED = 0, FREED = 1;
	constexpr std::uint32_t ANN = 1, BOB = 2, CAROL = 3;
	constexpr std::uint32_t CABOT = StoryChoices::CABOT_HOUSE;
	constexpr Stage         RELAY{ StoryChoices::INST_MASS_FUSION, 30 }, ABOARD{ StoryChoices::BOS_MASS_FUSION, 30 };
	constexpr Stage         KILL{ CABOT, 1210 }, FREE{ CABOT, 1250 }, DOOR{ CABOT, 1260 }, TIMER{ CABOT, 1270 };
	constexpr Stage         ONE{ StoryChoices::SODA_FOUNTAIN, 510 }, TWO{ StoryChoices::SODA_FOUNTAIN, 520 }, THREE{ StoryChoices::SODA_FOUNTAIN, 530 };

	// One player's game: its stages, and the scripts that sleep for an answer.
	struct Game
	{
		Asker                                asker;
		std::set<Stage>                      done, saved;
		std::vector<Stage>                   order;  // as they were done here: a recipe's value is the last one's
		bool                                 asks = true, seated = false, inWorld = true;
		ChoiceAsk::Clock::time_point         now{ 1h };
		std::map<std::uint32_t, Stage>       asleep;
		std::map<std::uint32_t, std::string> woken;  // what each script was told
		std::set<std::uint32_t>              boxes;
		std::vector<Stage>                   setByUs;
		std::vector<Ask>                     sent;
		std::vector<Told>                    told;
		std::vector<std::string>             log;
		std::uint32_t                        nextStack = 100;

		ChoiceAsk::AllFacts Facts() const
		{
			ChoiceAsk::AllFacts all;
			for (std::uint8_t c = 0; c < all.size(); ++c) {
				all[c].asks = asks && inWorld;
				all[c].alone = !asks && inWorld;
				for (std::uint8_t s = 0; s < StoryChoices::CHOICES[c].sides.size(); ++s) {
					all[c].done[s] = StoryChoices::SideDone(c, s, [&](std::uint32_t q, std::uint16_t n) { return done.contains({ q, n }); });
				}
			}
			all[kMassFusion].aboard = seated && !done.contains(ABOARD);
			return all;
		}

		// A stage's script, as far as the choice goes: the door's sets the stage that frees him unless he is dead.
		void Set(Stage a_stage)
		{
			if (!done.insert(a_stage).second) {
				return;
			}
			order.push_back(a_stage);
			if (a_stage == DOOR && !done.contains(KILL)) {
				Call(FREE);
			}
		}

		void Take(Out&& a_out)
		{
			sent.insert(sent.end(), a_out.send.begin(), a_out.send.end());
			told.insert(told.end(), a_out.told.begin(), a_out.told.end());
			log.insert(log.end(), a_out.log.begin(), a_out.log.end());
			for (const auto& act : a_out.acts) {
				switch (act.who.what) {
				case Waits::What::kScript:
					{
						const auto it = asleep.find(act.who.id);
						REQUIRE(it != asleep.end());  // never a stack that isn't there, nor one twice
						asleep.erase(it);
						woken[act.who.id] = act.what == Act::Do::kGo ? "set" : act.what == Act::Do::kNo ? "false" : "true";
						if (act.what == Act::Do::kGo) {
							Set({ act.who.quest, act.who.stage });
						}
						break;
					}
				case Waits::What::kBox:
					REQUIRE(boxes.erase(act.who.id) == 1);
					woken[act.who.id] = act.what == Act::Do::kGo ? "button 0" : "button 1";
					break;
				case Waits::What::kOurs:
					if (act.what == Act::Do::kGo) {
						setByUs.push_back({ act.who.quest, act.who.stage });
						Set({ act.who.quest, act.who.stage });
					}
					break;
				}
			}
		}

		// A script calls for a stage. Returns its stack.
		std::uint32_t Call(Stage a_stage)
		{
			const auto stack = ++nextStack;
			const auto place = StoryChoices::Find(a_stage.first, a_stage.second);
			REQUIRE(place);
			Out        out;
			const auto gate = asker.OnStage(*place, { .id = stack, .quest = a_stage.first, .stage = a_stage.second }, Facts()[place->choice], now, out);
			gates.push_back(gate);
			if (ChoiceAsk::Goes(gate)) {
				woken[stack] = "set";
				Take(std::move(out));
				Set(a_stage);
			} else if (gate == Gate::kRefused) {
				woken[stack] = "false";
				Take(std::move(out));
			} else {
				asleep[stack] = a_stage;
				Take(std::move(out));
			}
			return stack;
		}

		// The first button of the vertibird's box.
		std::uint32_t Board()
		{
			const auto box = ++nextStack;
			Out        out;
			const auto gate = asker.OnBox(kMassFusion, BROTHERHOOD, box, Facts()[kMassFusion], now, out);
			gates.push_back(gate);
			if (ChoiceAsk::Goes(gate) || gate == Gate::kRefused) {
				woken[box] = ChoiceAsk::Goes(gate) ? "button 0" : "button 1";
			} else {
				boxes.insert(box);
			}
			Take(std::move(out));
			return box;
		}

		void Frame(ChoiceAsk::Clock::duration a_later = 16ms)
		{
			now += a_later;
			Out out;
			asker.Frame(Facts(), now, out);
			Take(std::move(out));
		}

		void Answer(const ChoiceAnswer& a_answer)
		{
			Out out;
			asker.OnAnswer(a_answer, Facts(), now, out);
			Take(std::move(out));
		}

		void LinkLost()
		{
			Out out;
			asker.LinkLost(out);
			Take(std::move(out));
		}

		// a_main: the work before the save runs on the main thread, not on the save's own.
		void Save(bool a_main = true)
		{
			Out out;
			asker.BeforeSave(a_main, now, out);
			Take(std::move(out));
			saved = done;  // the game writes its stages now
			CHECK(asleep.empty());
			CHECK(boxes.empty());
		}

		void Load()
		{
			asker.Loading();
			asleep.clear();
			boxes.clear();
			woken.clear();
		}

		std::vector<Gate> gates;
	};

	// The server between them, its messages in order.
	struct Session
	{
		std::map<std::uint32_t, Game>                                games;
		std::map<std::uint32_t, std::deque<std::pair<ChoiceAnswer, std::optional<Stage>>>> to;
		std::map<std::uint32_t, std::set<Stage>>                     reported;
		std::set<Stage>                                              stages;
		StoryChoices::Book                                           book;

		explicit Session(std::vector<std::uint32_t> a_players)
		{
			for (const auto id : a_players) {
				games.try_emplace(id);
			}
		}

		Game& operator[](std::uint32_t a_id) { return games.at(a_id); }

		void Open(const StoryChoices::Freed& a_freed)
		{
			for (const auto id : a_freed.players) {
				to[id].push_back({ { 0, a_freed.choice, NO_SIDE, 0 }, std::nullopt });
			}
		}

		// What a game has sent, and the stages it did, reach the server.
		void Serve(std::uint32_t a_id)
		{
			auto& game = games.at(a_id);
			for (const auto& ask : std::exchange(game.sent, {})) {
				if (ask.side == NO_SIDE) {
					if (const auto freed = book.GiveBack(a_id, ask.choice)) {
						Open(*freed);
					}
					continue;
				}
				const auto answer = book.Ask(a_id, ask.choice, ask.side, game.now, [&](std::uint32_t q, std::uint32_t s) { return stages.contains({ q, static_cast<std::uint16_t>(s) }); });
				to[a_id].push_back({ { ask.number, ask.choice, answer.side, answer.playerId }, std::nullopt });
			}
			for (const auto& stage : game.order) {
				if (reported[a_id].insert(stage).second && stages.insert(stage).second) {
					book.Done(a_id, stage.first, stage.second);
					for (auto& [id, other] : games) {
						if (id != a_id) {
							to[id].push_back({ {}, stage });
						}
					}
				}
			}
		}

		void Deliver(std::uint32_t a_id)
		{
			auto& game = games.at(a_id);
			for (const auto& [answer, stage] : std::exchange(to[a_id], {})) {
				if (stage) {
					game.asker.FriendSets(*StoryChoices::Find(stage->first, stage->second), game.now);
					reported[a_id].insert(*stage);
					game.Set(*stage);
				} else {
					game.Answer(answer);
				}
			}
		}

		void Left(std::uint32_t a_id)
		{
			for (const auto& freed : book.Left(a_id)) {
				Open(freed);
			}
		}

		void Settle()
		{
			for (int k = 0; k < 6; ++k) {
				for (auto& [id, game] : games) {
					game.Frame();
					Serve(id);
				}
				for (auto& [id, game] : games) {
					Deliver(id);
				}
			}
		}
	};
}

TEST("choice ask: alone nothing is asked and nothing waits")
{
	Game g;
	g.asks = false;
	CHECK(g.woken[g.Call(DOOR)] == "set");
	CHECK(g.woken[g.Board()] == "button 0");
	g.seated = true;
	g.Frame(1h);
	CHECK(g.sent.empty());
	CHECK(g.log.empty());
	CHECK(g.done == (std::set{ DOOR, FREE }));
}

TEST("choice ask: a stage waits for the yes, and the other stages of its side need none of their own")
{
	Game       g;
	const auto stack = g.Call(DOOR);
	CHECK(g.sent == (std::vector{ Ask{ 1, kCabotHouse, FREED } }));
	CHECK(g.done.empty());
	const auto second = g.Call(DOOR);  // on the same ask
	CHECK(g.sent.size() == 1);
	g.Answer({ 1, kCabotHouse, FREED, ANN });
	CHECK(g.woken[stack] == "set");
	CHECK(g.woken[second] == "set");
	CHECK(g.done == (std::set{ DOOR, FREE }));  // the door's own script set 1250, which waited for nothing
	CHECK(g.sent.size() == 1);
	CHECK(g.told.empty());
}

TEST("choice ask: the other stages of our side go on though the first isn't done yet")
{
	Game g;
	g.Call(TIMER);
	g.Answer({ 1, kCabotHouse, FREED, ANN });
	g.done.clear();  // its quest was still starting
	g.gates.clear();
	CHECK(g.woken[g.Call(DOOR)] == "set");
	CHECK(g.gates.front() == Gate::kOurs);
	g.done.clear();
	// The server holds it for so long, no longer.
	g.Frame(StoryChoices::HOLD_FOR);
	g.Call(DOOR);
	CHECK(g.gates.back() == Gate::kAsked);
}

TEST("choice ask: a no leaves the stage unset, says whose choice stands, and the next try asks again")
{
	Game       g;
	const auto stack = g.Call(DOOR);
	g.Answer({ 1, kCabotHouse, KILLED, BOB });
	CHECK(g.woken[stack] == "false");
	CHECK(g.done.empty());
	CHECK(g.told == (std::vector{ Told{ kCabotHouse, KILLED, BOB } }));
	g.Frame();
	g.Frame(1h);
	CHECK(g.sent.size() == 1);  // the door can be used again: nothing is kept of it
	g.Call(DOOR);
	CHECK(g.sent.back() == (Ask{ 2, kCabotHouse, FREED }));
}

TEST("choice ask: a friend's stage is never asked about, nor what its script sets, nor a choice settled here")
{
	Game g;
	g.asker.FriendSets(*StoryChoices::Find(CABOT, 1260), g.now);
	CHECK(g.woken[g.Call(FREE)] == "set");  // from the friend's stage's script, before that one reads done
	CHECK(g.gates.back() == Gate::kFriends);
	CHECK(g.sent.empty());

	// Lorenzo is dead here: his door opens all the same, for what he has on him. The game's own script sees to the rest.
	Game dead;
	dead.done = { KILL };
	CHECK(dead.woken[dead.Call(DOOR)] == "set");
	CHECK(dead.gates.back() == Gate::kSettled);
	CHECK(dead.sent.empty());
	CHECK(!dead.done.contains(FREE));
}

TEST("choice ask: a friend's stage that comes while we wait answers, whatever the server says after")
{
	Game       g;
	const auto stack = g.Call(DOOR);
	g.asker.FriendSets(*StoryChoices::Find(CABOT, 1210), g.now);
	g.Frame();
	CHECK(g.woken[stack] == "false");
	CHECK(g.told == (std::vector{ Told{ kCabotHouse, KILLED, 0 } }));
	g.Answer({ 1, kCabotHouse, FREED, ANN });  // given before the stage was known
	CHECK(g.done.empty());

	// In the same moment: the yes is there, and so is the stage.
	Game       h;
	const auto other = h.Call(DOOR);
	h.done.insert(KILL);
	h.Answer({ 1, kCabotHouse, FREED, ANN });
	CHECK(h.woken[other] == "false");

	// On our side: as good as a yes.
	Game       k;
	const auto same = k.Call(TIMER);
	k.asker.FriendSets(*StoryChoices::Find(CABOT, 1260), k.now);
	k.Frame();
	CHECK(k.woken[same] == "set");
}

TEST("choice ask: no answer in 5 s, or the link gone: the choice is made, and what comes later changes nothing")
{
	Game       g;
	const auto stack = g.Call(KILL);
	g.Frame(ChoiceAsk::ANSWER_WAIT - 1ms);
	CHECK(g.woken.empty());
	g.Frame(1ms);
	CHECK(g.woken[stack] == "set");
	CHECK(g.log.size() == 1);
	g.Answer({ 1, kCabotHouse, FREED, BOB });
	CHECK(g.done == std::set{ KILL });
	CHECK(g.told.empty());

	Game       h;
	const auto box = h.Board();
	h.LinkLost();
	CHECK(h.woken[box] == "button 0");
	h.Answer({ 1, kMassFusion, INSTITUTE, BOB });
	CHECK(h.told.empty());
	CHECK(h.woken.size() == 1);
	CHECK(h.asker.Waiting() == 0);
}

TEST("choice ask: the last friend leaves, or the session ends: what waits goes ahead at once")
{
	Game g;
	const auto button = g.Call(KILL);
	g.asks = false;
	g.Frame();
	CHECK(g.woken[button] == "set");
	CHECK(g.asleep.empty());

	Game box;
	const auto pressed = box.Board();
	box.asks = false;
	box.Frame();
	CHECK(box.woken[pressed] == "button 0");

	// A loading screen: somebody may still be there. The wait has its end all the same.
	Game door;
	const auto between = door.Call(KILL);
	door.inWorld = false;
	door.Frame();
	CHECK(door.woken.empty());
	door.Frame(ChoiceAsk::ANSWER_WAIT);
	CHECK(door.woken[between] == "set");

	Game over;
	const auto last = over.Call(KILL);
	Out        out;
	over.asker.SessionOver(out);
	over.Take(std::move(out));
	CHECK(over.woken[last] == "set");
	CHECK(over.asker.Waiting() == 0);
}

TEST("choice ask: a mod story's plan that ends, with the starts held for it, leaves what waits for an answer alone")
{
	Game           g;
	HandOver::Book plan;
	const auto     button = g.Call(KILL);
	plan.Clear();
	CHECK(g.asker.Waiting() == 1);
	CHECK(g.asleep.contains(button));
	g.Answer({ 1, kCabotHouse, KILLED, ANN });
	CHECK(g.woken[button] == "set");
}

TEST("choice ask: an answer for a choice never asked, or an older ask of it, is nothing")
{
	Game g;
	g.Answer({ 7, kCabotHouse, KILLED, BOB });
	g.Answer({ 0, kMassFusion, NO_SIDE, 0 });
	g.Frame();
	CHECK(g.sent.empty());
	CHECK(g.told.empty());
	const auto stack = g.Call(DOOR);
	g.Answer({ 1, kMassFusion, BROTHERHOOD, ANN });  // the number, but not the choice
	g.Answer({ 9, kCabotHouse, KILLED, BOB });
	CHECK(g.woken.empty());
	g.Answer({ 1, kCabotHouse, FREED, ANN });
	CHECK(g.woken[stack] == "set");
}

TEST("choice ask: two opposite asks in one game: the first stands, the second is a no at once")
{
	Game       g;
	const auto first = g.Call(TIMER);
	const auto second = g.Call(KILL);
	CHECK(g.woken[second] == "false");
	CHECK(g.sent.size() == 1);
	g.Answer({ 1, kCabotHouse, FREED, ANN });
	CHECK(g.woken[first] == "set");
	g.Frame();
	CHECK(g.sent.size() == 1);  // settled: the button isn't asked for again
}

TEST("choice ask: no script that waits is in a save, and the ask goes on without it")
{
	Game       g;
	const auto stack = g.Call(DOOR), second = g.Call(DOOR);
	g.Save();
	CHECK(g.woken[stack] == "true");
	CHECK(g.woken[second] == "true");
	CHECK(g.done.empty());
	g.Answer({ 1, kCabotHouse, FREED, ANN });
	CHECK(g.setByUs == std::vector{ DOOR });
	CHECK(g.done == (std::set{ DOOR, FREE }));

	// A no: nothing is set.
	Game h;
	h.Call(DOOR);
	h.Save();
	h.Answer({ 1, kCabotHouse, KILLED, BOB });
	CHECK(h.setByUs.empty());

	// The box: its own no, and its ask is given back. The answer on its way is for nothing.
	Game       k;
	const auto box = k.Board();
	k.Save();
	CHECK(k.woken[box] == "button 1");
	CHECK(k.sent == (std::vector{ Ask{ 1, kMassFusion, BROTHERHOOD }, Ask{ 0, kMassFusion, NO_SIDE } }));
	k.Answer({ 1, kMassFusion, BROTHERHOOD, ANN });
	CHECK(k.woken.size() == 1);
	k.Board();
	CHECK(k.sent.back() == (Ask{ 2, kMassFusion, BROTHERHOOD }));
}

TEST("choice ask: a stage that can't be tried again is made as a save comes, and the save has it")
{
	for (const auto& [stage, side] : { std::pair{ KILL, KILLED }, std::pair{ TIMER, FREED } }) {
		const std::uint8_t other = side == KILLED ? FREED : KILLED;
		for (const bool refused : { false, true }) {
			Game       g;
			const auto stack = g.Call(stage);
			CHECK(g.done.empty());
			g.Save();
			CHECK(g.saved.contains(stage));
			CHECK(g.woken[stack] == "set");
			CHECK(g.asker.Waiting() == 0);
			// The answer comes later: nothing is undone, and nothing made again.
			g.Frame();
			const auto done = g.done;
			const auto said = g.log.size();
			g.Answer({ 1, kCabotHouse, refused ? other : side, refused ? BOB : ANN });
			CHECK(g.log.size() == said + (refused ? 1 : 0));  // that both stand
			g.Frame(1h);
			g.Answer({ 0, kCabotHouse, NO_SIDE, 0 });
			g.Frame();
			CHECK(g.done == done);
			CHECK(g.setByUs.empty());
			CHECK(g.sent.size() == 1);
			CHECK(g.told.empty());
		}
	}
}

TEST("choice ask: on the save's own thread no call is made, and the log says what the save lacks")
{
	for (const auto& stage : { KILL, TIMER }) {
		Game       g;
		const auto stack = g.Call(stage);
		g.Save(false);
		CHECK(g.saved.empty());
		CHECK(g.woken[stack] == "true");
		CHECK(g.log.size() == 1);
		const std::uint8_t side = stage == KILL ? KILLED : FREED;
		g.Answer({ 1, kCabotHouse, side, ANN });  // and our game goes on with it as before
		CHECK(g.setByUs == std::vector{ stage });
	}
}

TEST("choice ask: a stage that the player can try again is not made for a save, on its own or beside one that is")
{
	for (const auto& stage : { RELAY, FREE, DOOR }) {
		Game       g;
		const auto stack = g.Call(stage);
		g.Save();
		CHECK(g.saved.empty());
		CHECK(g.woken[stack] == "true");
		CHECK(g.asker.Waiting() == 1);
		CHECK(g.log.empty());
	}
	// The door and the timer at once, one side and one ask: the timer's is made, which makes the choice, and the door's is set by us.
	Game       g;
	const auto door = g.Call(DOOR), timer = g.Call(TIMER);
	g.Save();
	CHECK(g.woken[door] == "true");
	CHECK(g.woken[timer] == "set");
	CHECK(g.setByUs == std::vector{ DOOR });
	CHECK(g.saved.contains(TIMER));
	CHECK(g.asker.Waiting() == 0);
}

TEST("choice ask: a load drops what waits, and nothing is called for it")
{
	Game g;
	g.Call(DOOR);
	g.Board();
	g.Load();
	g.Answer({ 1, kCabotHouse, FREED, ANN });
	g.Answer({ 2, kMassFusion, BROTHERHOOD, ANN });
	g.Frame(1h);
	g.LinkLost();
	CHECK(g.woken.empty());
	CHECK(g.done.empty());
	CHECK(g.setByUs.empty());
	g.Call(DOOR);
	CHECK(g.sent.back().number == 3);  // no number comes twice
}

TEST("choice ask: a refused last button is asked for again when the choice is open, and set on a yes")
{
	Session s{ { ANN, BOB } };
	s[BOB].Call(DOOR);
	s.Serve(BOB);
	const auto stack = s[ANN].Call(KILL);
	s.Serve(ANN);
	s.Deliver(ANN);
	CHECK(s[ANN].woken[stack] == "false");
	CHECK(s[ANN].told == (std::vector{ Told{ kCabotHouse, FREED, BOB } }));
	s[ANN].Frame(1h);
	CHECK(s[ANN].sent.empty());  // not before it is open
	s.to[BOB].clear();
	s.Left(BOB);  // Bob is gone, his yes never used
	s.games.erase(BOB);
	s.Settle();
	CHECK(s[ANN].setByUs == std::vector{ KILL });
	CHECK(s.stages == std::set{ KILL });
	CHECK(s[ANN].told.size() == 1);

	// Joined again in the same world: the server has forgotten whom it refused, so the game asks.
	Session t{ { ANN, BOB } };
	t[BOB].Call(DOOR);
	t.Serve(BOB);
	t[ANN].Call(KILL);
	t.Serve(ANN);
	t.Deliver(ANN);
	t[ANN].LinkLost();
	t.Left(ANN);
	t[ANN].Frame();
	t.Serve(ANN);
	t.Deliver(ANN);
	CHECK(t[ANN].setByUs.empty());
	CHECK(t[ANN].told.size() == 1);  // asked by the game alone: nobody is told twice
	t.Settle();
	CHECK(t.stages == (std::set{ DOOR, FREE }));
	CHECK(!t[ANN].done.contains(KILL));
}

TEST("choice ask: a refused last button is done after all once nobody has been there to ask for a while")
{
	const auto refused = [] {
		Game g;
		g.Call(KILL);
		g.Answer({ 1, kCabotHouse, FREED, BOB });
		g.Frame();
		g.asks = false;  // Bob leaves without having opened the door
		g.Frame();
		return g;
	};
	Game g = refused();
	g.Frame(ChoiceAsk::ALONE_FOR - 1ms);
	CHECK(g.setByUs.empty());
	g.Frame(1ms);
	CHECK(g.setByUs == std::vector{ KILL });
	g.Frame(1h);
	CHECK(g.setByUs.size() == 1);

	// A link that comes back in time: asked for, and not done by itself.
	Game back = refused();
	back.LinkLost();
	back.Frame(ChoiceAsk::ALONE_FOR - 1s);
	back.asks = true;
	back.Frame();
	CHECK(back.setByUs.empty());
	CHECK(back.sent.back() == (Ask{ 2, kCabotHouse, KILLED }));
	back.Answer({ 2, kCabotHouse, FREED, BOB });
	back.asks = false;
	back.Frame();
	back.Frame(ChoiceAsk::ALONE_FOR - 1ms);  // counted anew
	CHECK(back.setByUs.empty());

	// A loading screen is no time alone, leaving the session keeps it, and a load drops it.
	Game left = refused();
	Out  out;
	left.asker.SessionOver(out);
	left.Take(std::move(out));
	CHECK(left.asker.Keeps());
	left.inWorld = false;
	left.Frame(1h);
	left.inWorld = true;
	left.Frame();
	CHECK(left.setByUs.empty());
	left.Frame(ChoiceAsk::ALONE_FOR);
	CHECK(left.setByUs == std::vector{ KILL });
	Game loaded = refused();
	loaded.Load();
	loaded.Frame(1h);
	loaded.Frame(1h);
	CHECK(loaded.setByUs.empty());

	// His side came meanwhile.
	Game freed = refused();
	freed.Set(TIMER);
	freed.Frame(1h);
	CHECK(freed.setByUs.empty());
}

TEST("choice ask: our player thinks again: the yes they had is given back before the other side is asked for")
{
	Session s{ { ANN, BOB } };
	s[ANN].Board();
	s.Serve(ANN);
	s.Deliver(ANN);
	s[ANN].Frame();
	s[ANN].Call(RELAY);  // never got in
	CHECK(s[ANN].sent == (std::vector{ Ask{ 0, kMassFusion, NO_SIDE }, Ask{ 2, kMassFusion, INSTITUTE } }));
	s.Serve(ANN);
	s[ANN].Frame(ChoiceAsk::ABOARD_WAIT);
	s.Serve(ANN);
	// The new side is hers with the server.
	s[BOB].Board();
	s.Serve(BOB);
	s.Deliver(BOB);
	CHECK(s[BOB].told == (std::vector{ Told{ kMassFusion, INSTITUTE, ANN } }));
}

TEST("choice ask: the timer's stage refused is no line for the player")
{
	Game g;
	g.Call(TIMER);
	g.Answer({ 1, kCabotHouse, KILLED, BOB });
	CHECK(g.told.empty());
}

TEST("choice ask: the vertibird's yes is kept while the player is aboard, and given back when that ends")
{
	Game       g;
	const auto box = g.Board();
	g.Answer({ 1, kMassFusion, BROTHERHOOD, ANN });
	CHECK(g.woken[box] == "button 0");
	g.Frame();
	g.seated = true;
	g.Frame();
	g.Frame(10h);
	CHECK(g.sent.size() == 1);
	g.seated = false;  // the quest stopped
	g.Frame();
	CHECK(g.sent.back() == (Ask{ 0, kMassFusion, NO_SIDE }));
	CHECK(g.sent.size() == 2);
	g.Frame();
	CHECK(g.sent.size() == 2);

	// The stage came: there is nothing to give back.
	Game h;
	h.Board();
	h.Answer({ 1, kMassFusion, BROTHERHOOD, ANN });
	h.seated = true;
	h.Frame();
	h.Call(ABOARD);
	CHECK(h.gates.back() == Gate::kReported);
	h.Frame();
	CHECK(h.sent.size() == 1);

	// Never aboard.
	Game k;
	k.Board();
	k.Answer({ 1, kMassFusion, BROTHERHOOD, ANN });
	k.Frame(ChoiceAsk::ABOARD_WAIT - 1ms);
	CHECK(k.sent.size() == 1);
	k.Frame(1ms);
	CHECK(k.sent.size() == 2);
}

TEST("choice ask: aboard after a welcome or a load, the game asks by itself, once, and a no is only logged")
{
	Game g;
	g.seated = true;
	g.Frame();
	CHECK(g.sent == (std::vector{ Ask{ 1, kMassFusion, BROTHERHOOD } }));
	g.Answer({ 1, kMassFusion, INSTITUTE, BOB });
	g.Frame();
	g.Frame(1h);
	CHECK(g.sent.size() == 1);
	CHECK(g.told.empty());
	CHECK(g.log.size() == 1);
	g.Load();
	g.Frame();
	CHECK(g.sent.size() == 2);
	g.Answer({ 2, kMassFusion, BROTHERHOOD, ANN });
	g.Frame();
	CHECK(g.sent.size() == 2);
	g.LinkLost();
	g.asks = false;
	g.Frame();
	CHECK(g.sent.size() == 2);
	g.asks = true;  // welcomed again
	g.Frame();
	CHECK(g.sent.size() == 3);
}

TEST("choice ask: a call on another thread waits for the main one, only while that choice is asked about")
{
	using ChoiceAsk::CalledElsewhere;
	CalledElsewhere             calls;
	const CalledElsewhere::Call door{ StoryChoices::CABOT_HOUSE, 1260, 7, "a" }, timer{ StoryChoices::CABOT_HOUSE, 1270, 8, "b" };
	CHECK(!calls.Keep(kCabotHouse, door));  // alone, or before the first look: the game's own way
	CHECK(calls.Take().empty());

	calls.Open(1u << kCabotHouse);
	CHECK(!calls.Keep(kMassFusion, door));
	CHECK(calls.Keep(kCabotHouse, door));
	CHECK(calls.Keep(kCabotHouse, timer));
	CHECK(calls.Take() == (std::vector{ door, timer }));  // in their order, and once
	CHECK(calls.Take().empty());

	// A save or a load: what waits is handed over, and none comes in behind it.
	CHECK(calls.Keep(kCabotHouse, door));
	CHECK(calls.Shut() == std::vector{ door });
	CHECK(!calls.Keep(kCabotHouse, timer));
	CHECK(calls.Take().empty());
	calls.Open(1u << kCabotHouse);
	CHECK(calls.Keep(kCabotHouse, timer));
}

TEST("choice ask: calls from several threads while a save shuts them: each is kept for us or goes on, none is lost")
{
	using ChoiceAsk::CalledElsewhere;
	constexpr std::uint32_t  EACH = 2000, THREADS = 4;
	CalledElsewhere          calls;
	std::atomic<std::size_t> went{ 0 };
	std::atomic<bool>        over{ false };
	std::size_t              kept = 0;
	calls.Open(1u << kCabotHouse);
	std::vector<std::thread> scripts;
	for (std::uint32_t t = 0; t < THREADS; ++t) {
		scripts.emplace_back([&] {
			for (std::uint32_t k = 0; k < EACH; ++k) {
				went += !calls.Keep(kCabotHouse, { StoryChoices::CABOT_HOUSE, 1260, k, {} });
			}
		});
	}
	std::thread frames{ [&] {
		while (!over) {
			kept += calls.Take().size();
			kept += calls.Shut().size();
			calls.Open(1u << kCabotHouse);
		}
	} };
	for (auto& script : scripts) {
		script.join();
	}
	over = true;
	frames.join();
	kept += calls.Take().size();
	CHECK(kept + went == EACH * THREADS);
}

TEST("choice ask: a script's box is told by its callback and the call's stack, not by its place")
{
	constexpr std::uintptr_t SCRIPTS = 0x1000, GAMES = 0x2000, OURS = 0x3000, NONE = 0;
	struct Box
	{
		std::uintptr_t vtable = 0;
		std::uint32_t  stack = 0;
	};
	const auto find = [&](const std::vector<Box>& a_boxes, std::uint32_t a_call) {
		return ChoiceAsk::BoxOf(
			a_boxes.size(), SCRIPTS, a_call, [&](std::size_t k) { return a_boxes[k].vtable; },
			[&](std::size_t k) {
				CHECK(a_boxes[k].vtable == SCRIPTS);  // another callback has nothing to read there
				return a_boxes[k].stack;
			});
	};
	CHECK(find({ { SCRIPTS, 7 } }, 7) == 0u);
	CHECK(find({ { SCRIPTS, 7 }, { GAMES, 7 } }, 7) == 0u);  // behind another box, which is shown first
	CHECK(find({ { SCRIPTS, 8 }, { SCRIPTS, 7 } }, 7) == 1u);
	CHECK(find({ { SCRIPTS, 7 }, { SCRIPTS, 8 } }, 7) == 0u);
	CHECK(find({ { NONE, 0 }, { SCRIPTS, 7 }, { NONE, 0 } }, 7) == 1u);

	CHECK(!find({}, 7));
	CHECK(!find({ { SCRIPTS, 8 }, { GAMES, 7 } }, 7));
	CHECK(!find({ { NONE, 0 } }, 0));
	CHECK(!find({ { OURS, 7 } }, 7));  // wrapped already
	CHECK(!find({ { SCRIPTS, 7 }, { SCRIPTS, 7 } }, 7));  // can't be: left alone
}

TEST("choice ask: gone ahead at the box without an answer, a late no is known, and it is asked again when open")
{
	Game g;
	g.Board();
	g.seated = true;
	g.Frame(ChoiceAsk::ANSWER_WAIT);
	g.Answer({ 1, kMassFusion, INSTITUTE, BOB });
	g.Frame();
	g.Frame();
	CHECK(g.sent.size() == 1);
	g.Answer({ 0, kMassFusion, NO_SIDE, 0 });
	g.Frame();
	CHECK(g.sent.back() == (Ask{ 2, kMassFusion, BROTHERHOOD }));
}

TEST("choice ask: two and three players choose against each other at once, in every order: one side alone is made")
{
	const std::vector<std::uint32_t> orders[]{ { ANN, BOB, CAROL }, { ANN, CAROL, BOB }, { BOB, ANN, CAROL }, { BOB, CAROL, ANN }, { CAROL, ANN, BOB }, { CAROL, BOB, ANN } };
	for (const auto& order : orders) {
		Session s{ { ANN, BOB, CAROL } };
		s[ANN].Call(KILL);
		s[BOB].Call(DOOR);
		s[CAROL].Call(TIMER);
		for (const auto id : order) {
			s.Serve(id);
		}
		s.Settle();
		const bool killed = s.stages.contains(KILL);
		CHECK(killed == (order[0] == ANN));
		CHECK(killed != (s.stages.contains(DOOR) || s.stages.contains(TIMER)));
		for (auto& [id, game] : s.games) {
			CHECK(game.asleep.empty());
			CHECK(game.done == s.stages);
			CHECK(game.log.empty());
		}

		Session m{ { ANN, BOB, CAROL } };
		const auto box = m[ANN].Board();
		m[BOB].Call(RELAY);
		m[CAROL].Call(RELAY);
		for (const auto id : order) {
			m.Serve(id);
		}
		m.Settle();
		CHECK((m[ANN].woken[box] == "button 0") == (order[0] == ANN));
		CHECK(m.stages.contains(RELAY) == (order[0] != ANN));
	}
}

TEST("choice ask: three players pick three settings of an experiment at once, in every order: one alone is made, the same everywhere")
{
	const std::vector<std::uint32_t> orders[]{ { ANN, BOB, CAROL }, { ANN, CAROL, BOB }, { BOB, ANN, CAROL }, { BOB, CAROL, ANN }, { CAROL, ANN, BOB }, { CAROL, BOB, ANN } };
	const std::map<std::uint32_t, Stage> picks{ { ANN, ONE }, { BOB, TWO }, { CAROL, THREE } };
	for (const auto& order : orders) {
		Session s{ { ANN, BOB, CAROL } };
		for (const auto& [id, pick] : picks) {
			s[id].Call(pick);
		}
		for (const auto id : order) {
			s.Serve(id);
		}
		s.Settle();
		CHECK(s.stages == (std::set{ picks.at(order[0]) }));
		for (auto& [id, game] : s.games) {
			CHECK(game.asleep.empty());
			CHECK(game.done == s.stages);
			if (id == order[0]) {
				CHECK(game.told.empty());
			} else {
				REQUIRE(game.told.size() == 1);
				CHECK(game.told[0] == (Told{ StoryChoices::kSodaFountain, static_cast<std::uint8_t>(order[0] - 1), order[0] }));
			}
		}
	}
}

TEST("choice ask: who set an experiment may set it again, for everyone, and a friend may not set it against them")
{
	Session s{ { ANN, BOB } };
	s[ANN].Call(ONE);
	s.Settle();
	const auto bobs = s[BOB].Call(THREE);
	s.Settle();
	CHECK(s[BOB].woken[bobs] == "false");
	CHECK(s[BOB].told == (std::vector{ Told{ StoryChoices::kSodaFountain, 0, ANN } }));
	const auto again = s[ANN].Call(TWO);
	s.Settle();
	CHECK(s[ANN].woken[again] == "set");
	CHECK(s[ANN].order == (std::vector{ ONE, TWO }));
	CHECK(s[BOB].order == (std::vector{ ONE, TWO }));
	// The one that is done already does nothing, as in a game alone, and asks nobody.
	const auto asks = s[ANN].sent.size();
	s[ANN].Call(ONE);
	CHECK(s[ANN].gates.back() == Gate::kSettled);
	CHECK(s[ANN].sent.size() == asks);
	s[ANN].Call(THREE);
	s.Settle();
	CHECK(s[BOB].order == (std::vector{ ONE, TWO, THREE }));
	CHECK(s[ANN].told.empty());
}

TEST("choice ask: an experiment set again while a friend sets it too ends the same in both games")
{
	for (const bool annFirst : { true, false }) {
		Session s{ { ANN, BOB } };
		s[ANN].Call(ONE);
		s.Settle();
		s[ANN].Call(TWO);
		s[BOB].Call(THREE);
		s.Serve(annFirst ? ANN : BOB);
		s.Serve(annFirst ? BOB : ANN);
		s.Settle();
		CHECK(s[ANN].order == (std::vector{ ONE, TWO }));
		CHECK(s[BOB].order == s[ANN].order);
	}
}

TEST("choice ask: a friend who still has the settings on the screen picks another after one was made: refused, before and after it reaches them")
{
	for (const auto& [first, late, last] : { std::array{ ANN, BOB, CAROL }, std::array{ BOB, CAROL, ANN }, std::array{ CAROL, ANN, BOB } }) {
		Session s{ { ANN, BOB, CAROL } };
		s[first].Call(ONE);
		s.Serve(first);
		s.Deliver(first);
		s.Serve(first);  // the stage is the session's, and not theirs yet
		const auto before = s[late].Call(TWO);
		s.Settle();
		CHECK(s[late].woken[before] == "false");
		const auto after = s[last].Call(THREE);
		s.Left(first);  // who made it gone or not
		const auto again = s[late].Call(THREE);
		s.Settle();
		CHECK(s[last].woken[after] == "false");
		CHECK(s[late].woken[again] == "false");
		CHECK(s.stages == (std::set{ ONE }));
		for (auto& [id, game] : s.games) {
			CHECK(game.done == (std::set{ ONE }));
			CHECK(game.asleep.empty());
		}
	}
}

TEST("choice ask: alone an experiment is set as often as its terminal lets the player")
{
	Game g;
	g.asks = false;
	for (const auto pick : { ONE, TWO, THREE }) {
		CHECK(g.woken[g.Call(pick)] == "set");
	}
	CHECK(g.sent.empty());
	CHECK(g.order == (std::vector{ ONE, TWO, THREE }));
}
