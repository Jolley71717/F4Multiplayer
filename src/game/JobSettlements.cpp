#include "game/JobSettlements.h"

#include "game/GameStop.h"
#include "game/HostRules.h"
#include "game/Hud.h"
#include "game/JobSettlementRules.h"
#include "game/Papyrus.h"
#include "game/RadiantSync.h"
#include "game/SaveGuard.h"
#include "game/Story.h"
#include "game/WorldSync.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <utility>
#include <vector>

namespace JobSettlements
{
	namespace
	{
		using Object = RE::BSTSmartPointer<RE::BSScript::Object>;

		Book     book;
		HandOver handOver;

		struct Bench
		{
			Seen   seen = Seen::kUnread;
			Object script;
		};

		// The workbench's own script and whether the workbench is the player's by it.
		Bench Read(std::uint32_t a_bench)
		{
			const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_bench);
			const auto game = RE::GameVM::GetSingleton();
			const auto vm = game ? game->GetVM() : nullptr;
			if (!ref || ref->IsDeleted() || !vm) {
				return {};
			}
			const auto& handles = vm->GetObjectHandlePolicy();
			const auto  handle = handles.GetHandleForObject(RE::BSScript::GetVMTypeID<RE::TESObjectREFR>(), ref);
			if (handle == handles.EmptyHandle()) {
				return {};
			}
			// Found as the VM lists them (FindBoundObject misses workshop scripts), and read once its lock of them is let go.
			std::vector<Object>                                                                     scripts;
			const RE::BSTThreadScrapFunction<RE::BSContainer::ForEachResult(RE::BSScript::Object*)> visit{ [&](RE::BSScript::Object* a_object) {
				if (a_object) {
					scripts.emplace_back(a_object);
				}
				return Papyrus::BOUND_NEXT;
			} };
			vm->ForEachBoundObject(handle, visit);
			for (auto& script : scripts) {
				const auto owned = Papyrus::Variable(*script, "OwnedByPlayer");
				if (owned && owned->is<bool>()) {
					const auto seen = RE::BSScript::get<bool>(*owned) ? Seen::kOurs : Seen::kNotOurs;
					return { seen, std::move(script) };
				}
			}
			return {};
		}

		// Whether the host's rules share jobs, and settlements.
		bool Shared() { return RadiantSync::Enabled() && HostRules::InSession() && HostRules::Get().sharedWorkshop; }
	}

	void OnStart(const Protocol::RadiantStart& a_start)
	{
		if (IsJob(a_start.quest)) {
			book.Heard(a_start.quest, { a_start.playerId, a_start.serial }, SettlementsOf(a_start.quest, a_start.fills), std::ranges::contains(a_start.stages, WON));
		}
	}

	void OnStage(const Protocol::RadiantStage& a_stage, bool a_sharedHere)
	{
		if (a_stage.stage != WON || !IsJob(a_stage.quest)) {
			return;
		}
		for (const auto bench : book.Won(a_stage.quest, { a_stage.origin, a_stage.serial }, a_sharedHere)) {
			REX::INFO("JobSettlements: player {}'s run {} of {:08X}, which isn't shared here, is won: workbench {:08X} is to be our player's too", a_stage.origin, a_stage.serial, a_stage.quest, bench);
			handOver.Add(bench);
		}
	}

	void OnOver(std::uint32_t a_quest, const RadiantRules::Run& a_run) { book.Over(a_quest, a_run); }

	void Frame(bool a_inSession)
	{
		const bool stopped = GameStop::Now() || !WorldSync::InWorld() || Hud::LoadingScreenUp() || Story::InOpening();
		handOver.Tick(Clock::now(), stopped || !a_inSession || !Shared());
		const auto due = handOver.Due();
		for (const auto id : due) {
			const auto bench = Read(id);
			switch (handOver.Look(id, bench.seen)) {
			case Do::kCall:
				{
					// As the job's own stage does it; the game itself tells the player.
					const bool asked = Papyrus::CallOn(bench.script, "SetOwnedByPlayer", [](auto& a_args) { a_args = RE::BSScript::detail::PackVariables(true); });
					REX::INFO("JobSettlements: workbench {:08X} handed to our player ({} of {}){}", id, handOver.Calls(id), MOST_CALLS, asked ? "" : ": the call could not be made");
				}
				break;
			case Do::kGaveUp:
				REX::WARN("JobSettlements: workbench {:08X} isn't our player's after {} calls: given up on", id, MOST_CALLS);
				break;
			case Do::kDropped:
				REX::WARN("JobSettlements: workbench {:08X} or its script can't be read here: not handed over", id);
				break;
			case Do::kDone:
			case Do::kWait:
				break;
			}
		}
	}

	void OnGameLoaded()
	{
		handOver.Loaded();
		const auto given = book.Given();
		for (const auto bench : given) {
			handOver.Add(bench);
		}
	}

	void OnSessionEnded()
	{
		book.Clear();
		handOver.Clear();
	}
}
