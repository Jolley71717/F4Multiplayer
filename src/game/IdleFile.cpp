#include "game/IdleFile.h"

#include <algorithm>
#include <format>
#include <map>
#include <utility>

namespace IdleFile
{
	namespace
	{
		// Idles of the game's that name a file and whose event the third-person graph takes for any human: Kellogg cleaning
		// his gun (dyn_ActivationLoop) and the arrival by teleport (dyn_ActivationAllowMovement).
		constexpr std::uint32_t LOOPING = 0x00100506;
		constexpr std::uint32_t ONCE = 0x001EB156;
		constexpr std::size_t   MOST = 64;

		// Our idles, one a file and way, kept for good: an actor's process and its graph hold on to the one they play. Their
		// form ID is 0, so a save written meanwhile names none.
		std::map<std::pair<std::string, bool>, RE::TESIdleForm*> idles;

		RE::TESIdleForm* IdleFor(std::string_view a_path, bool a_loop, std::string& a_why)
		{
			const auto key = std::pair{ std::string{ a_path }, a_loop };
			if (const auto it = idles.find(key); it != idles.end()) {
				return it->second;
			}
			if (idles.size() >= MOST) {
				a_why = "too many files played already";
				return nullptr;
			}
			const auto like = RE::TESForm::GetFormByID<RE::TESIdleForm>(a_loop ? LOOPING : ONCE);
			const auto factory = RE::IFormFactory::GetFormFactories()[std::to_underlying(RE::ENUM_FORM_ID::kIDLE)];
			const auto form = like && factory ? factory->DoCreate() : nullptr;
			const auto idle = form ? form->As<RE::TESIdleForm>() : nullptr;
			if (!idle) {
				a_why = "no idle could be made";
				return nullptr;
			}
			// Not its conditions, its parent or its neighbours: ours is asked for by itself and stands in no list.
			idle->data = like->data;
			idle->behaviorGraphName = like->behaviorGraphName;
			idle->animEventName = like->animEventName;
			idle->animFileName = key.first.c_str();
			idles.emplace(key, idle);
			return idle;
		}
	}

	std::string Play(RE::Actor* a_actor, std::string_view a_path, bool a_loop)
	{
		const auto process = a_actor ? a_actor->currentProcess : nullptr;
		if (!process || !process->high || !a_actor->Get3D()) {
			return "error: the actor isn't near enough (no 3D or no high process)";
		}
		if (a_actor->IsDead(false)) {
			return "error: the actor is dead";
		}
		std::string why;
		const auto  idle = IdleFor(a_path, a_loop, why);
		if (!idle) {
			return "error: " + why;
		}
		const bool said = process->SetupSpecialIdle(*a_actor, RE::DEFAULT_OBJECT::kActionIdle, idle, false, nullptr);
		REX::INFO("IdleFile: {:08X} plays {} ({}), the engine said {}", a_actor->GetFormID(), a_path, idle->animEventName.c_str(), said);
		return std::format("{} event={} loading='{}'", said ? "asked" : "refused", idle->animEventName.c_str(), process->high->loadingDynamicIdleFilename.c_str());
	}

	bool Lingers(RE::Actor* a_actor)
	{
		const auto process = a_actor ? a_actor->currentProcess : nullptr;
		if (!process || !process->high || !process->middleHigh) {
			return false;
		}
		// The game's stop (+CFB470, ID 2231705) leaves currentIdle as it is: that one only says what played last. A stop the
		// graph refused is marked stopIdleFailed.
		const std::string_view loading{ process->high->loadingDynamicIdleFilename.c_str() };
		return std::ranges::any_of(idles, [&](const auto& a_one) {
			return (process->middleHigh->stopIdleFailed && process->middleHigh->currentIdle == a_one.second) ||
			       (!loading.empty() && loading == a_one.second->animFileName.c_str());
		});
	}

	std::string Stop(RE::Actor* a_actor)
	{
		const auto process = a_actor ? a_actor->currentProcess : nullptr;
		if (!process) {
			return "error: the actor has no process";
		}
		// Only the stop that isn't instant calls off a file still being loaded (+CFB470), which would begin once it is there.
		if (process->high && !std::string_view{ process->high->loadingDynamicIdleFilename.c_str() }.empty()) {
			process->StopCurrentIdle(a_actor, false, false);
		}
		process->StopCurrentIdle(a_actor, true, false);
		return "asked to stop";
	}
}
