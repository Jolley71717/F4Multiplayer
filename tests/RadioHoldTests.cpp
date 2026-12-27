// A station's own broadcast held still while a friend's is played on it (src/game/RadioHoldBook.h), over a stand-in for the game:
// a scene whose line and songs follow each other, updated on a thread of its own as the game's quest job is.
#include "Test.h"

#include "game/RadioGate.h"
#include "game/RadioHoldBook.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <map>
#include <thread>

namespace
{
	using RadioHoldBook::At;
	using RadioHoldBook::Event;
	using RadioHoldBook::Next;

	constexpr std::uint32_t STATION = 0x101, SCENE = 0x202;

	struct Action
	{
		At   at;
		bool running = false;
		bool done = false;  // its sound is over: the game's own update ends it
	};

	struct Game
	{
		std::array<Action, 3> actions{ Action{ { SCENE, STATION, 1, 1, true } }, Action{ { SCENE, STATION, 5, 1, false } }, Action{ { SCENE, STATION, 9, 1, false } } };
		std::size_t           phase = 0;
		bool                  listening = true;
		bool                  yields = false;  // what a_ask says
		int                   aloud = 0;       // items begun aloud
		int                   silenced = 0;
		std::map<Event, int>  said;

		RadioHoldBook::Book<Action> book;
		std::atomic<int>            late{ 0 };

		// The engine under the book.
		bool        Listening(std::uint32_t a_station) const { return a_station == STATION && listening; }
		static bool Running(const Action* a_action) { return a_action->running; }
		static void Mark(Action* a_action)
		{
			a_action->running = true;
			a_action->done = true;
		}
		template <class Fn>
		void ForRunning(std::uint32_t a_station, Fn&& a_fn)
		{
			for (auto& action : actions) {
				if (action.running && action.at.station == a_station) {
					a_fn(&action, action.at);
				}
			}
		}
		void Silence(Action*, const At&) { ++silenced; }
		void Say(Event a_event, Action*, const At&) { ++said[a_event]; }

		void Aloud(Action& a_action)
		{
			a_action.running = true;
			a_action.done = false;
			++aloud;
		}

		void End(Action& a_action)
		{
			a_action.running = false;
			phase = (phase + 1) % actions.size();
		}

		void Do(Next a_next, Action& a_action, bool a_start)
		{
			if (a_next == Next::kEnd || (a_next == Next::kGame && !a_start && a_action.done)) {
				End(a_action);
			} else if (a_next == Next::kStart || (a_next == Next::kGame && a_start)) {
				Aloud(a_action);
			}
		}

		// The game's update of its scene.
		void Update()
		{
			auto& action = actions[phase];
			if (!action.running) {
				Do(RadioHoldBook::GameStarts(book, *this, &action, [&] { return action.at; }, [&](auto...) { return yields; }, late), action, true);
			}
			if (action.running) {
				Do(RadioHoldBook::GameUpdates(book, *this, &action, late), action, false);
			}
		}

		void UpdateOnItsThread(int a_times = 1)
		{
			std::thread{ [&] {
				for (int i = 0; i < a_times; ++i) {
					Update();
				}
			} }.join();
		}

		// What our frame does, now and then.
		void Frame()
		{
			const auto lock = RadioGate::Enter();
			book.Frame(*this);
		}

		void Hold()
		{
			const auto lock = RadioGate::Enter();
			book.Hold(*this, STATION, RadioHoldBook::Clock::now());
		}
	};
}

TEST("radio hold: a held station stays where it is, whichever thread the game updates its scene on")
{
	Game game;
	game.UpdateOnItsThread();
	CHECK(game.aloud == 1);
	game.Hold();
	CHECK(game.silenced == 1);
	for (int i = 0; i < 100; ++i) {
		game.UpdateOnItsThread(6);
		game.Update();  // a menu is open: the main thread
		game.Frame();
	}
	CHECK(game.aloud == 1);
	CHECK(game.silenced == 1);
	CHECK(game.phase == 0);
	CHECK(game.said[Event::kHeldPlaying] == 1);
	CHECK(game.late == 0);
}

TEST("radio hold: an item the game starts on its own thread is held before it is heard")
{
	Game game;
	game.Hold();
	game.UpdateOnItsThread(5);
	CHECK(game.aloud == 0);
	CHECK(game.said[Event::kHeldStarting] == 1);
	CHECK(game.said[Event::kHeldPlaying] == 0);
}

TEST("radio hold: a leader asked to yield does so as the game's thread starts the next item")
{
	Game game;
	game.yields = true;
	game.UpdateOnItsThread(3);
	CHECK(game.aloud == 0);
	CHECK(game.book.Holds(STATION));
	CHECK(game.said[Event::kHeldForNext] == 1);
}

TEST("radio hold: a station let go skips to its next round, or goes on aloud with the line that opens one")
{
	Game game;
	game.phase = 1;
	game.UpdateOnItsThread();
	game.Hold();
	game.UpdateOnItsThread();
	game.book.Release(STATION);
	game.UpdateOnItsThread();  // the held song ends
	CHECK(game.phase == 2);
	game.UpdateOnItsThread();  // so does the next, unheard
	CHECK(game.phase == 0);
	CHECK(game.aloud == 1);
	game.UpdateOnItsThread();
	CHECK(game.aloud == 2);
	CHECK(game.said[Event::kAloudAgain] == 1);

	game.Hold();
	game.book.Release(STATION);
	game.UpdateOnItsThread();
	CHECK(game.aloud == 3);
	CHECK(game.phase == 0);
	CHECK(game.said[Event::kOpensRound] == 1);
}

TEST("radio hold: the game's thread waits for ours only so long, and loses no hold by it")
{
	Game game;
	game.UpdateOnItsThread();
	game.Hold();
	{
		const auto lock = RadioGate::Enter();
		game.UpdateOnItsThread();
	}
	CHECK(game.late == 1);
	CHECK(game.phase == 0);
	game.UpdateOnItsThread();
	CHECK(game.late == 1);
	CHECK(game.aloud == 1);

	Game starting;
	starting.Hold();
	{
		const auto lock = RadioGate::Enter();
		starting.UpdateOnItsThread();  // begun aloud, and its update left out
	}
	CHECK(starting.aloud == 1);
	starting.Frame();
	CHECK(starting.silenced == 1);
	starting.UpdateOnItsThread(5);
	CHECK(starting.aloud == 1);
}
