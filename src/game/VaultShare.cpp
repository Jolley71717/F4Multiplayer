#include "game/VaultShare.h"

#include "game/GameStop.h"
#include "game/Hud.h"
#include "game/Papyrus.h"
#include "game/QuestStageLayout.h"
#include "game/SaveGuard.h"
#include "game/StoryShare.h"
#include "game/VaultRules.h"
#include "game/WorldSync.h"

#include <chrono>
#include <cstdint>
#include <optional>
#include <set>
#include <string_view>
#include <utility>
#include <vector>

namespace VaultShare
{
	namespace
	{
		using namespace std::chrono_literals;
		using Clock = VaultRules::Clock;
		using Object = RE::BSTSmartPointer<RE::BSScript::Object>;

		constexpr auto LOOK_EVERY = 1s;

		// The add-on's quest that holds the vault's workbench and its build areas (DLC06WorkshopParent). All else is read from
		// the scripts' own properties: the quests, their stages, the places.
		constexpr std::string_view PLUGIN = "DLCworkshop03.esm";
		constexpr std::uint32_t    PARENT = 0x00080C;

		struct Spot
		{
			VaultRules::Place place;
			Object            script;
		};

		VaultRules::Calls       calls;
		Clock::time_point       nextLook{};
		std::set<std::uint32_t> said;  // places the log has said aren't given, since the load

		Object ObjectIn(const RE::BSScript::Variable* a_var)
		{
			return a_var && a_var->is<RE::BSScript::Object>() ? RE::BSScript::get<RE::BSScript::Object>(*a_var) : Object{};
		}

		Object ObjectOf(const Object& a_script, std::string_view a_name) { return a_script ? ObjectIn(Papyrus::Variable(*a_script, a_name)) : Object{}; }

		std::optional<bool> BoolOf(const Object& a_script, std::string_view a_name)
		{
			const auto var = Papyrus::Variable(*a_script, a_name);
			return var && var->is<bool>() ? std::optional{ RE::BSScript::get<bool>(*var) } : std::nullopt;
		}

		// GameScript::HandlePolicy::GetHandleForObject (+109A4F0): a form's handle is 0xFFFF << 32 | its form ID.
		std::uint32_t FormIdOf(const Object& a_object)
		{
			const auto handle = a_object ? static_cast<std::uint64_t>(a_object->GetHandle()) : 0;
			return (handle >> 32) == 0xFFFF ? static_cast<std::uint32_t>(handle) : 0;
		}

		// Whether the stage its press sets is done here, of a quest shared in this session.
		bool StageDone(const Object& a_script, std::string_view a_quest, std::string_view a_stage)
		{
			const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(FormIdOf(ObjectOf(a_script, a_quest)));
			const auto stage = Papyrus::Variable(*a_script, a_stage);
			return quest && stage && stage->is<std::int32_t>() && StoryShare::Shares(quest->GetFormID()) &&
			       QuestStageLayout::IsStageDone(quest, static_cast<std::uint16_t>(RE::BSScript::get<std::int32_t>(*stage)));
		}

		// Whether the player had the workbench and lost it (WorkshopScript.SetOwnedByPlayer's own mark). One that can't be read
		// counts as lost: nothing is given by guess.
		bool Lost(const RE::TESObjectREFR& a_bench, const Object& a_script)
		{
			const auto mark = RE::TESForm::GetFormByID<RE::ActorValueInfo>(FormIdOf(ObjectOf(ObjectOf(a_script, "WorkshopParent"), "WorkshopPlayerLostControl")));
			if (!mark) {
				if (said.insert(a_bench.GetFormID()).second) {
					REX::WARN("VaultShare: whether the vault of workbench {:08X} was lost can't be read: it isn't given", a_bench.GetFormID());
				}
				return true;
			}
			return static_cast<const RE::ActorValueOwner&>(a_bench).GetActorValue(*mark) != 0.0f;
		}

		std::optional<Spot> Bench(Object a_script)
		{
			const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(FormIdOf(a_script));
			const auto owned = ref ? BoolOf(a_script, "OwnedByPlayer") : std::nullopt;
			if (!owned) {
				return std::nullopt;
			}
			Spot spot{ .place = { .ref = ref->GetFormID(), .bench = true, .theirs = *owned, .ready = true }, .script = std::move(a_script) };
			spot.place.done = !*owned && StageDone(spot.script, "DLC06MQ02", "MQ02WorkshopStage");
			spot.place.lost = spot.place.done && Lost(*ref, spot.script);
			return spot;
		}

		std::optional<Spot> Area(Object a_script)
		{
			const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(FormIdOf(a_script));
			const auto open = ref ? BoolOf(a_script, "bActive") : std::nullopt;
			if (!open) {
				return std::nullopt;
			}
			const auto cell = ref->GetParentCell();
			const auto state = a_script->currentState.c_str();
			Spot       spot{ .place = { .ref = ref->GetFormID(), .theirs = *open, .busy = state && _stricmp(state, "busy") == 0, .ready = cell && cell->IsAttached() }, .script = std::move(a_script) };
			spot.place.done = !*open && StageDone(spot.script, "DLC06MQ04", "turnOnStage");
			return spot;
		}

		// The vault's workbench and build areas; none while the add-on isn't loaded, its scripts aren't bound or it is still
		// setting its settlement up (WorkshopAddLocationsScript's InitializeDoneStage).
		std::vector<Spot> Spots()
		{
			std::vector<Spot> out;
			const auto        data = RE::TESDataHandler::GetSingleton();
			const auto        parent = data ? data->LookupForm<RE::TESQuest>(PARENT, PLUGIN) : nullptr;
			const auto        game = RE::GameVM::GetSingleton();
			const auto        vm = game ? game->GetVM() : nullptr;
			if (!parent || !vm) {
				return out;
			}
			const auto& handles = vm->GetObjectHandlePolicy();
			const auto  handle = handles.GetHandleForObject(RE::BSScript::GetVMTypeID<RE::TESQuest>(), parent);
			if (handle == handles.EmptyHandle()) {
				return out;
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
			for (const auto& script : scripts) {
				const auto bench = ObjectOf(script, "VaultWorkshop");
				const auto set = Papyrus::Variable(*script, "InitializeDoneStage");
				if (!bench || !set || !set->is<std::int32_t>() || !QuestStageLayout::IsStageDone(parent, static_cast<std::uint16_t>(RE::BSScript::get<std::int32_t>(*set)))) {
					continue;
				}
				if (auto spot = Bench(bench)) {
					out.push_back(std::move(*spot));
				}
				const auto areas = Papyrus::Variable(*script, "BuildAreas");
				const auto array = areas && areas->is<RE::BSScript::Array>() ? RE::BSScript::get<RE::BSScript::Array>(*areas) : nullptr;
				if (!array) {
					continue;
				}
				for (const auto& element : *array) {
					const auto row = element.is<RE::BSScript::Struct>() ? RE::BSScript::get<RE::BSScript::Struct>(element) : nullptr;
					auto       area = row ? ObjectIn(Papyrus::Field(*row, "BuildAreaActivator")) : Object{};
					if (!area) {
						continue;
					}
					if (auto spot = Area(std::move(area))) {
						out.push_back(std::move(*spot));
					}
				}
			}
			return out;
		}

		// What the press itself calls, before it sets the stage. Never StartWorkshop, which opens build mode.
		bool Give(const Spot& a_spot)
		{
			if (!a_spot.place.bench) {
				return Papyrus::CallOn(a_spot.script, "AddBuildArea", [](auto&) {});
			}
			return Papyrus::CallOn(a_spot.script, "SetOwnedByPlayer", [](auto& a_args) { a_args = RE::BSScript::detail::PackVariables(true); });
		}
	}

	void Frame(bool a_inSession)
	{
		const auto now = Clock::now();
		const bool stopped = GameStop::Now() || !WorldSync::InWorld() || Hud::LoadingScreenUp();
		calls.Tick(now, stopped);  // out of a session too: the scripts run on there
		if (!a_inSession || stopped || now < nextLook) {
			return;
		}
		nextLook = now + LOOK_EVERY;
		const auto                     spots = Spots();
		std::vector<VaultRules::Place> places;
		for (const auto& spot : spots) {
			places.push_back(spot.place);
		}
		const auto next = calls.Next(places);
		for (const auto& spot : spots) {
			if (next && spot.place.ref == *next) {
				const bool asked = Give(spot);
				REX::INFO("VaultShare: the quest's stage is done and {} {:08X} isn't our player's: {} ({} of {})", spot.place.bench ? "the vault's workbench" : "the vault's build area", *next,
					asked ? "given, as the press of a control board gives it" : "the call could not be made", calls.Made(*next), VaultRules::CallsFor(spot.place));
			}
		}
	}

	void OnGameLoaded()
	{
		calls.Loaded();
		said.clear();
		nextLook = {};
	}
}
