#include "game/RadioHold.h"

#include "MainThread.h"
#include "RadioRules.h"
#include "game/HookChain.h"
#include "game/RadioGate.h"
#include "game/RadioHoldBook.h"
#include "game/RadioLayout.h"
#include "game/RadioStations.h"
#include "game/SaveGuard.h"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <format>
#include <string>
#include <utility>

namespace RadioHold
{
	namespace
	{
		using Clock = RadioRules::Clock;
		using Action = RE::BGSSceneActionRadio;
		using ActionFn = void (*)(Action*, RE::BGSScene*);
		using RadioHoldBook::At;
		using RadioHoldBook::Event;
		using RadioHoldBook::Next;

		constexpr REL::ID     START{ 2196835 };   // +416F80
		constexpr REL::ID     END{ 2196836 };     // +4173D0
		constexpr REL::ID     UPDATE{ 2196837 };  // +417510
		constexpr std::size_t START_SLOT = 0x12;
		constexpr std::size_t UPDATE_SLOT = 0x15;

		constexpr std::uint8_t  RUNNING = 1;       // of an action's status
		constexpr std::uint32_t FLAG_14 = 1 << 14;  // of its flags: cleared as StartAction does

		ActionFn originalStart = nullptr;
		ActionFn originalUpdate = nullptr;

		// RadioGate's lock is held for these two.
		Ask                         ask = nullptr;
		RadioHoldBook::Book<Action> book;

		std::atomic<int> otherThreads{ 0 };
		std::atomic<int> late{ 0 };

		// The station a broadcast's action plays on; none for a holotape's, a signal's or a job's.
		RE::NiPointer<RE::TESObjectREFR> StationOf(const Action* a_action, const RE::BGSScene* a_scene)
		{
			if (!a_scene || !a_scene->parentQuest || !RadioStations::IsRadioAction(a_action) || !RadioStations::IsBroadcast(a_scene->parentQuest, a_action->actorID)) {
				return nullptr;
			}
			return a_scene->parentQuest->GetAliasedRef(a_action->actorID).get();
		}

		// Running and doing nothing: what the game's own update ends at once when it runs again (after a load without us).
		void MarkHeld(Action* a_action)
		{
			using Status = RE::BGSSceneAction::Status;
			a_action->status = static_cast<Status>(RUNNING);
			a_action->flags = static_cast<RE::BGSSceneAction::Flag>(a_action->flags.underlying() & ~FLAG_14);
			a_action->topicSound = nullptr;
			a_action->currentTopic = nullptr;
			a_action->soundDuration = -1.0f;
			a_action->soundID = static_cast<std::uint32_t>(-1);
			a_action->soundDone = true;
			a_action->failTimer = 0.0f;
		}

		void EndOriginal(Action* a_action, RE::BGSScene* a_scene)
		{
			static REL::Relocation<void(Action*, RE::BGSScene*)> fn{ END };
			fn(a_action, a_scene);
		}

		std::uint32_t FirstPhase(const RE::BGSScene* a_scene)
		{
			std::uint32_t first = UINT32_MAX;
			for (const auto action : a_scene->actions) {
				if (RadioStations::IsRadioAction(action)) {
					first = std::min<std::uint32_t>(first, action->startPhase);
				}
			}
			return first;
		}

		At AtOf(const Action* a_action, const RE::BGSScene* a_scene)
		{
			const auto transmitter = StationOf(a_action, a_scene);
			if (!transmitter) {
				return {};
			}
			return { .scene = a_scene->GetFormID(), .station = transmitter->GetFormID(), .phase = a_action->startPhase, .firstPhase = FirstPhase(a_scene), .line = RadioStations::IsLine(*a_action) };
		}

		struct Engine
		{
			static bool Listening(std::uint32_t a_station)
			{
				const RE::NiPointer<RE::TESObjectREFR> transmitter{ SaveGuard::LookUp<RE::TESObjectREFR>(a_station) };
				return transmitter && RadioLayout::IsAnyoneListening(transmitter.get());
			}

			static bool Running(const Action* a_action) { return RadioLayout::IsRunning(*a_action); }

			static void Mark(Action* a_action) { MarkHeld(a_action); }

			template <class Fn>
			static void ForRunning(std::uint32_t a_station, Fn&& a_fn)
			{
				for (const auto id : RadioStations::Scenes()) {
					const auto scene = RE::TESForm::GetFormByID<RE::BGSScene>(id);
					if (!scene || (scene->niFlags.flags & 1) == 0) {
						continue;
					}
					for (const auto action : scene->actions) {
						if (!RadioStations::IsRadioAction(action) || !RadioLayout::IsRunning(*action)) {
							continue;
						}
						const auto radio = static_cast<Action*>(action);
						if (const auto at = AtOf(radio, scene); at.station == a_station) {
							a_fn(radio, at);
						}
					}
				}
			}

			static void Silence(const Action*, const At& a_at)
			{
				if (!a_at.line) {
					RadioLayout::StopSounds(a_at.scene);
				} else if (const RE::NiPointer<RE::TESObjectREFR> transmitter{ SaveGuard::LookUp<RE::TESObjectREFR>(a_at.station) }) {
					RadioLayout::StopLine(transmitter.get());
				}
			}

			static void Say(Event a_event, const Action* a_action, const At& a_at)
			{
				const auto what = [&]() -> const char* {
					switch (a_event) {
					case Event::kHeldPlaying:
						return "held as it plays";
					case Event::kHeldStarting:
						return "held as it starts";
					case Event::kHeldForNext:
						return "held for the next leader";
					case Event::kAloudAgain:
						return "aloud again, the rest of the round skipped";
					case Event::kUnheard:
						return "let go, nobody listens";
					case Event::kOpensRound:
						return "let go and aloud at once, it opens the round";
					case Event::kSkipping:
						return "let go, skipping to the next round";
					}
					return "?";
				}();
				REX::INFO("RadioHold: {}: station {:08X} scene {:08X} phase {} action {} ({}){}", what, a_at.station, a_at.scene, a_at.phase, a_action->uniqueID, a_at.line ? "a line" : "a song",
					MainThread::IsMain() ? "" : " on a job thread");
			}
		};

		// What the book says, done once the lock is let go of: the game's own functions may take as long as they like.
		void Do(Next a_next, ActionFn a_game, Action* a_action, RE::BGSScene* a_scene)
		{
			switch (a_next) {
			case Next::kGame:
				a_game(a_action, a_scene);
				break;
			case Next::kNothing:
				break;
			case Next::kEnd:
				EndOriginal(a_action, a_scene);
				break;
			case Next::kStart:
				originalStart(a_action, a_scene);
				break;
			}
		}

		// The game runs both wherever its quests' job runs (RadioGate.h).
		void OnStart(Action* a_action, RE::BGSScene* a_scene)
		{
			if (!MainThread::IsMain()) {
				++otherThreads;
			}
			Engine     engine;
			const auto next = RadioHoldBook::GameStarts(book, engine, a_action, [&] { return AtOf(a_action, a_scene); },
				[](std::uint32_t a_station, std::uint32_t a_inScene, std::uint32_t a_phase) { return ask && ask(a_station, a_inScene, a_phase); }, late);
			Do(next, originalStart, a_action, a_scene);
		}

		void OnUpdate(Action* a_action, RE::BGSScene* a_scene)
		{
			Engine     engine;
			const auto next = RadioHoldBook::GameUpdates(book, engine, a_action, late);
			Do(next, originalUpdate, a_action, a_scene);
		}

		std::string Install()
		{
			if (originalStart) {
				return {};
			}
			const auto table = RE::VTABLE::BGSSceneActionRadio[0].address();
			const auto start = table + sizeof(void*) * START_SLOT;
			const auto update = table + sizeof(void*) * UPDATE_SLOT;
			const auto startNow = *reinterpret_cast<const std::uintptr_t*>(start);
			const auto updateNow = *reinterpret_cast<const std::uintptr_t*>(update);
			if (!HookChain::Note(HookChain::AtSlot(startNow, START.address()), "RadioHold: a radio action's StartAction") ||
				!HookChain::Note(HookChain::AtSlot(updateNow, UPDATE.address()), "RadioHold: a radio action's UpdateAction")) {
				return "the radio action's functions are not 1.11.240's";
			}
			originalStart = reinterpret_cast<ActionFn>(startNow);
			originalUpdate = reinterpret_cast<ActionFn>(updateNow);
			REL::WriteSafeData(start, reinterpret_cast<std::uintptr_t>(&OnStart));
			REL::WriteSafeData(update, reinterpret_cast<std::uintptr_t>(&OnUpdate));
			REX::INFO("RadioHold: radio actions wrapped (vtable {:X})", table);
			return {};
		}
	}

	std::string Hold(RE::TESObjectREFR* a_transmitter)
	{
		if (!RadioLayout::IsAnyoneListening(a_transmitter)) {
			return "nobody hears it";
		}
		const auto lock = RadioGate::Enter();
		if (auto why = Install(); !why.empty()) {
			return why;
		}
		Engine engine;
		book.Hold(engine, a_transmitter->GetFormID(), Clock::now());
		return {};
	}

	void Release(std::uint32_t a_station)
	{
		const auto lock = RadioGate::Enter();
		book.Release(a_station);
	}

	bool IsHeld(std::uint32_t a_station)
	{
		const auto lock = RadioGate::Enter();
		return book.Holds(a_station);
	}

	bool IsHeld(const RE::BGSSceneAction* a_action)
	{
		const auto lock = RadioGate::Enter();
		return book.IsHeld(static_cast<const Action*>(a_action));
	}

	std::string Wrap(Ask a_ask)
	{
		const auto lock = RadioGate::Enter();
		auto       why = Install();
		ask = why.empty() ? a_ask : nullptr;
		return why;
	}

	void Unask()
	{
		const auto lock = RadioGate::Enter();
		ask = nullptr;
	}

	int OnOtherThreads()
	{
		return otherThreads.load();
	}

	int Late()
	{
		return late.load();
	}

	void Frame()
	{
		const auto lock = RadioGate::Enter();
		Engine     engine;
		book.Frame(engine);
	}

	void BeforeLoad()
	{
		const auto lock = RadioGate::Enter();
		book.Clear();
	}
}
