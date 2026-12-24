#include "game/RadioHold.h"

#include "RadioRules.h"
#include "game/HookChain.h"
#include "game/RadioLayout.h"
#include "game/RadioStations.h"
#include "game/SaveGuard.h"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <format>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>

namespace RadioHold
{
	namespace
	{
		using Clock = RadioRules::Clock;
		using Action = RE::BGSSceneActionRadio;
		using ActionFn = void (*)(Action*, RE::BGSScene*);

		constexpr REL::ID     START{ 2196835 };   // +416F80
		constexpr REL::ID     END{ 2196836 };     // +4173D0
		constexpr REL::ID     UPDATE{ 2196837 };  // +417510
		constexpr std::size_t START_SLOT = 0x12;
		constexpr std::size_t UPDATE_SLOT = 0x15;

		constexpr std::uint8_t  RUNNING = 1;       // of an action's status
		constexpr std::uint32_t FLAG_14 = 1 << 14;  // of its flags: cleared as StartAction does

		struct Held
		{
			std::uint32_t scene = 0;
			std::uint32_t station = 0;
			std::uint32_t phase = 0;
		};

		// A station let go, skipping the rest of the held scene's round.
		struct Skip
		{
			std::uint32_t     scene = 0;
			std::uint32_t     phase = 0;
			Clock::time_point since{};
			int               ended = 0;
		};

		ActionFn originalStart = nullptr;
		ActionFn originalUpdate = nullptr;
		Ask      ask = nullptr;

		std::thread::id  mainThread;  // all below is its own
		std::atomic<int> otherThreads{ 0 };

		std::unordered_map<std::uint32_t, Clock::time_point> holding;  // stations, and when each was last heard here
		std::unordered_map<const RE::BGSSceneAction*, Held> held;
		std::unordered_map<std::uint32_t, Skip>  skipping;  // by station

		// The station a broadcast's action plays on; none for a holotape's, a signal's or a job's.
		RE::NiPointer<RE::TESObjectREFR> StationOf(const Action* a_action, const RE::BGSScene* a_scene)
		{
			if (!a_scene || !a_scene->parentQuest || !RadioStations::IsRadioAction(a_action) || !RadioStations::IsBroadcast(a_scene->parentQuest, a_action->actorID)) {
				return nullptr;
			}
			return a_scene->parentQuest->GetAliasedRef(a_action->actorID).get();
		}

		std::string What(const Action* a_action, const Held& a_held)
		{
			return std::format("station {:08X} scene {:08X} phase {} action {} ({})", a_held.station, a_held.scene, a_held.phase, a_action->uniqueID, RadioStations::IsLine(*a_action) ? "a line" : "a song");
		}

		// Somebody listens, or did a moment ago: the signal flickers.
		bool Heard(std::uint32_t a_station, RE::TESObjectREFR* a_transmitter)
		{
			const auto now = Clock::now();
			const bool listening = RadioLayout::IsAnyoneListening(a_transmitter);
			const auto station = holding.find(a_station);
			if (station == holding.end()) {
				return listening;
			}
			if (listening) {
				station->second = now;
			}
			return !RadioRules::Unheard(now - station->second);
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

		void OnStart(Action* a_action, RE::BGSScene* a_scene)
		{
			if (std::this_thread::get_id() != mainThread) {
				++otherThreads;
				originalStart(a_action, a_scene);
				return;
			}
			if (holding.empty() && skipping.empty() && !ask) {
				originalStart(a_action, a_scene);
				return;
			}
			held.erase(a_action);
			const auto transmitter = StationOf(a_action, a_scene);
			const auto station = transmitter ? transmitter->GetFormID() : 0;
			const Held now{ a_scene ? a_scene->GetFormID() : 0, station, a_action->startPhase };
			if (station != 0 && holding.contains(station) && Heard(station, transmitter.get())) {
				MarkHeld(a_action);
				held.insert_or_assign(a_action, now);
				REX::INFO("RadioHold: held as it starts: {}", What(a_action, now));
				return;
			}
			if (const auto skip = station != 0 ? skipping.find(station) : skipping.end(); skip != skipping.end()) {
				const auto took = Clock::now() - skip->second.since;
				if (!RadioRules::SkipEnds(skip->second.scene, skip->second.phase, now.scene, now.phase, took)) {
					++skip->second.ended;
					MarkHeld(a_action);
					EndOriginal(a_action, a_scene);
					return;
				}
				REX::INFO("RadioHold: aloud again after {:.2f} s and {} actions skipped: {}", std::chrono::duration<double>(took).count(), skip->second.ended, What(a_action, now));
				skipping.erase(skip);
			}
			if (ask && station != 0 && Heard(station, transmitter.get()) && ask(station, now.scene, now.phase)) {
				holding.insert_or_assign(station, Clock::now());
				MarkHeld(a_action);
				held.insert_or_assign(a_action, now);
				REX::INFO("RadioHold: held for the next leader: {}", What(a_action, now));
				return;
			}
			originalStart(a_action, a_scene);
		}

		void OnUpdate(Action* a_action, RE::BGSScene* a_scene)
		{
			if (std::this_thread::get_id() != mainThread) {
				originalUpdate(a_action, a_scene);
				return;
			}
			const auto at = held.empty() ? held.end() : held.find(a_action);
			if (at == held.end()) {
				originalUpdate(a_action, a_scene);
				return;
			}
			const auto one = at->second;
			const auto transmitter = SaveGuard::LookUp<RE::TESObjectREFR>(one.station);
			const bool heard = transmitter && Heard(one.station, transmitter);
			if (holding.contains(one.station) && heard) {
				return;
			}
			held.erase(at);
			if (!heard) {  // nobody listens: the scene goes on unheard, as it always did
				EndOriginal(a_action, a_scene);
				REX::INFO("RadioHold: let go, nobody listens: {}", What(a_action, one));
				return;
			}
			if (RadioRules::OpensRound(RadioStations::IsLine(*a_action), one.phase, FirstPhase(a_scene))) {
				REX::INFO("RadioHold: let go and aloud at once, it opens the round: {}", What(a_action, one));
				originalStart(a_action, a_scene);
				return;
			}
			skipping.insert_or_assign(one.station, Skip{ one.scene, one.phase, Clock::now(), 0 });
			REX::INFO("RadioHold: let go, skipping to the next round: {}", What(a_action, one));
			EndOriginal(a_action, a_scene);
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
			mainThread = std::this_thread::get_id();
			originalStart = reinterpret_cast<ActionFn>(startNow);
			originalUpdate = reinterpret_cast<ActionFn>(updateNow);
			REL::WriteSafeData(start, reinterpret_cast<std::uintptr_t>(&OnStart));
			REL::WriteSafeData(update, reinterpret_cast<std::uintptr_t>(&OnUpdate));
			REX::INFO("RadioHold: radio actions wrapped (vtable {:X})", table);
			return {};
		}
	}

	namespace
	{
		// What its broadcast plays now ends, and its action is held where it is.
		void HoldRunning(RE::TESObjectREFR* a_transmitter)
		{
			const auto station = a_transmitter->GetFormID();
			for (const auto id : RadioStations::Scenes()) {
				const auto scene = RE::TESForm::GetFormByID<RE::BGSScene>(id);
				if (!scene || (scene->niFlags.flags & 1) == 0) {
					continue;
				}
				for (const auto action : scene->actions) {
					if (!RadioStations::IsRadioAction(action) || held.contains(action) || !RadioLayout::IsRunning(*action)) {
						continue;
					}
					const auto radio = static_cast<Action*>(action);
					if (StationOf(radio, scene).get() != a_transmitter) {
						continue;
					}
					if (RadioStations::IsLine(*radio)) {
						RadioLayout::StopLine(a_transmitter);
					} else {
						RadioLayout::StopSounds(id);
					}
					MarkHeld(radio);
					const Held now{ id, station, action->startPhase };
					held.insert_or_assign(action, now);
					REX::INFO("RadioHold: held as it plays: {}", What(radio, now));
				}
			}
		}
	}

	std::string Hold(RE::TESObjectREFR* a_transmitter)
	{
		if (!RadioLayout::IsAnyoneListening(a_transmitter)) {
			return "nobody hears it";
		}
		if (auto why = Install(); !why.empty()) {
			return why;
		}
		const auto station = a_transmitter->GetFormID();
		holding.insert_or_assign(station, Clock::now());
		skipping.erase(station);
		HoldRunning(a_transmitter);
		return {};
	}

	void Release(std::uint32_t a_station)
	{
		holding.erase(a_station);  // its scene's next update does the rest (OnUpdate)
	}

	bool IsHeld(std::uint32_t a_station)
	{
		return holding.contains(a_station);
	}

	bool IsHeld(const RE::BGSSceneAction* a_action)
	{
		return held.contains(a_action);
	}

	std::string Wrap(Ask a_ask)
	{
		auto why = Install();
		ask = why.empty() ? a_ask : nullptr;
		return why;
	}

	void Unask()
	{
		ask = nullptr;
	}

	int OnOtherThreads()
	{
		return otherThreads.load();
	}

	void Frame()
	{
		if (!held.empty()) {
			std::erase_if(held, [](const auto& a_entry) { return !RadioLayout::IsRunning(*a_entry.first); });
		}
		for (const auto& [station, heardAt] : holding) {
			if (const auto transmitter = SaveGuard::LookUp<RE::TESObjectREFR>(station); transmitter && RadioLayout::IsAnyoneListening(transmitter)) {
				HoldRunning(transmitter);
			}
		}
	}

	void BeforeLoad()
	{
		holding.clear();
		held.clear();
		skipping.clear();
	}
}
