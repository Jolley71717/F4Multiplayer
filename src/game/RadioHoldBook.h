#pragma once

#include "RadioRules.h"
#include "game/RadioGate.h"

#include <atomic>
#include <cstdint>
#include <unordered_map>

// Which of the game's radio actions are held still, and what becomes of each as the game starts or updates it: RadioHold's part that
// is free of the game, so it is tested. GameStarts and
// GameUpdates are the game's side, on any thread; for all else the caller has RadioGate's lock.
//
// The game under it is an Engine, over an Action of the game's:
//   bool Listening(station)              somebody here listens now
//   bool Running(const Action*)          the game's own word
//   void Mark(Action*)                   the action runs and does nothing from now on
//   void ForRunning(station, fn)         fn(Action*, const At&) for each running action of the station's broadcast
//   void Silence(Action*, const At&)     what that action plays ends
//   void Say(Event, Action*, const At&)  for the log
namespace RadioHoldBook
{
	using RadioRules::Clock;

	// Where an action is.
	struct At
	{
		std::uint32_t scene = 0;
		std::uint32_t station = 0;  // 0: no broadcast's
		std::uint32_t phase = 0;
		std::uint32_t firstPhase = 0;  // of its scene's radio actions
		bool          line = false;
	};

	// What the game is to do with the action now.
	enum class Next
	{
		kGame,     // what it was about to
		kNothing,  // the action is held
		kEnd,      // end it
		kStart,    // start it aloud
	};

	enum class Event
	{
		kHeldPlaying,
		kHeldStarting,
		kHeldForNext,
		kAloudAgain,
		kUnheard,
		kOpensRound,
		kSkipping,
	};

	template <class Action>
	class Book
	{
	public:
		// The game is about to start an action. a_ask(station, scene, phase): whether to hold the station from here on.
		template <class Engine, class Ask>
		[[nodiscard]] Next Start(Engine& a_engine, Action* a_action, const At& a_at, Ask&& a_ask, Clock::time_point a_now)
		{
			held.erase(a_action);
			if (a_at.station == 0) {
				return Next::kGame;
			}
			if (holding.contains(a_at.station) && Heard(a_engine, a_at.station, a_now)) {
				Hold(a_engine, a_action, a_at, Event::kHeldStarting);
				return Next::kNothing;
			}
			if (const auto skip = skipping.find(a_at.station); skip != skipping.end()) {
				if (!RadioRules::SkipEnds(skip->second.scene, skip->second.phase, a_at.scene, a_at.phase, a_now - skip->second.since)) {
					a_engine.Mark(a_action);
					return Next::kEnd;
				}
				skipping.erase(skip);
				a_engine.Say(Event::kAloudAgain, a_action, a_at);
			}
			if (Heard(a_engine, a_at.station, a_now) && a_ask(a_at.station, a_at.scene, a_at.phase)) {
				holding.insert_or_assign(a_at.station, a_now);
				Hold(a_engine, a_action, a_at, Event::kHeldForNext);
				return Next::kNothing;
			}
			return Next::kGame;
		}

		// The game updates a running action.
		template <class Engine>
		[[nodiscard]] Next Update(Engine& a_engine, Action* a_action, Clock::time_point a_now)
		{
			const auto found = held.find(a_action);
			if (found == held.end()) {
				return Next::kGame;
			}
			const auto at = found->second;
			const bool heard = Heard(a_engine, at.station, a_now);
			if (heard && holding.contains(at.station)) {
				return Next::kNothing;
			}
			held.erase(found);
			if (!heard) {  // nobody listens: the scene goes on unheard, as it always did
				a_engine.Say(Event::kUnheard, a_action, at);
				return Next::kEnd;
			}
			if (RadioRules::OpensRound(at.line, at.phase, at.firstPhase)) {
				a_engine.Say(Event::kOpensRound, a_action, at);
				return Next::kStart;
			}
			skipping.insert_or_assign(at.station, Skip{ at.scene, at.phase, a_now });
			a_engine.Say(Event::kSkipping, a_action, at);
			return Next::kEnd;
		}

		// What the station's broadcast plays now ends, and every action it starts from here on is held.
		template <class Engine>
		void Hold(Engine& a_engine, std::uint32_t a_station, Clock::time_point a_now)
		{
			holding.insert_or_assign(a_station, a_now);
			skipping.erase(a_station);
			HoldRunning(a_engine, a_station);
		}

		void Release(std::uint32_t a_station) { holding.erase(a_station); }  // its scene's next update does the rest

		// Forgets the actions the game ended by itself, and holds those that started past us.
		template <class Engine>
		void Frame(Engine& a_engine)
		{
			std::erase_if(held, [&](const auto& a_entry) { return !a_engine.Running(a_entry.first); });
			for (const auto& [station, heardAt] : holding) {
				if (a_engine.Listening(station)) {
					HoldRunning(a_engine, station);
				}
			}
		}

		void Clear()
		{
			holding.clear();
			held.clear();
			skipping.clear();
		}

		[[nodiscard]] bool Holds(std::uint32_t a_station) const { return holding.contains(a_station); }
		[[nodiscard]] bool IsHeld(const Action* a_action) const { return held.contains(a_action); }

	private:
		// A station let go, skipping the rest of the held scene's round.
		struct Skip
		{
			std::uint32_t     scene = 0;
			std::uint32_t     phase = 0;
			Clock::time_point since{};
		};

		// Somebody listens, or did a moment ago: the signal flickers.
		template <class Engine>
		bool Heard(Engine& a_engine, std::uint32_t a_station, Clock::time_point a_now)
		{
			const bool listening = a_engine.Listening(a_station);
			const auto station = holding.find(a_station);
			if (station == holding.end()) {
				return listening;
			}
			if (listening) {
				station->second = a_now;
			}
			return !RadioRules::Unheard(a_now - station->second);
		}

		template <class Engine>
		void Hold(Engine& a_engine, Action* a_action, const At& a_at, Event a_why)
		{
			a_engine.Mark(a_action);
			held.insert_or_assign(a_action, a_at);
			a_engine.Say(a_why, a_action, a_at);
		}

		template <class Engine>
		void HoldRunning(Engine& a_engine, std::uint32_t a_station)
		{
			a_engine.ForRunning(a_station, [&](Action* a_action, const At& a_at) {
				if (!held.contains(a_action)) {
					a_engine.Silence(a_action, a_at);
					Hold(a_engine, a_action, a_at, Event::kHeldPlaying);
				}
			});
		}

		std::unordered_map<std::uint32_t, Clock::time_point> holding;  // stations, and when each was last heard here
		std::unordered_map<const Action*, At>                held;
		std::unordered_map<std::uint32_t, Skip>              skipping;  // by station
	};

	// The game's side: under RadioGate's lock, on whichever thread the game is. a_late counts the times the lock took too long.
	// a_at(): where the action is, asked under the lock.
	template <class Action, class Engine, class Where, class Ask>
	[[nodiscard]] Next GameStarts(Book<Action>& a_book, Engine& a_engine, Action* a_action, Where&& a_at, Ask&& a_ask, std::atomic<int>& a_late)
	{
		const auto lock = RadioGate::TryEnter();
		if (!lock.owns_lock()) {
			++a_late;
			return Next::kGame;  // it starts, and Frame holds it after
		}
		return a_book.Start(a_engine, a_action, a_at(), a_ask, Clock::now());
	}

	template <class Action, class Engine>
	[[nodiscard]] Next GameUpdates(Book<Action>& a_book, Engine& a_engine, Action* a_action, std::atomic<int>& a_late)
	{
		const auto lock = RadioGate::TryEnter();
		if (!lock.owns_lock()) {
			++a_late;
			return Next::kNothing;  // the game's own would end a held one, and no action misses one update
		}
		return a_book.Update(a_engine, a_action, Clock::now());
	}
}
