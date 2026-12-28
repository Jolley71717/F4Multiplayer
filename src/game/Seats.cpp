#include "game/Seats.h"

#include "game/Equipment.h"
#include "game/SaveGuard.h"

#include <format>
#include <string_view>
#include <vector>

namespace Seats
{
	Used Read(RE::Actor* a_actor, bool a_powerArmor)
	{
		Used       used{ .own = { .sitState = static_cast<std::int32_t>(a_actor->DoGetSitSleepState()), .powerArmor = a_powerArmor } };
		auto&      own = used.own;
		const auto middle = a_actor->currentProcess ? a_actor->currentProcess->middleHigh : nullptr;
		const auto seat = middle ? middle->occupiedFurniture.get() : nullptr;
		if (!seat || seat->IsDeleted()) {
			return used;
		}
		const auto base = seat->GetObjectReference();
		const auto type = base ? base->GetFormType() : RE::ENUM_FORM_ID::kNONE;
		// A terminal (BGSTerminal) is furniture too.
		const auto furniture = type == RE::ENUM_FORM_ID::kFURN || type == RE::ENUM_FORM_ID::kTERM ? static_cast<const RE::TESFurniture*>(base) : nullptr;
		own.found = true;
		own.actor = seat->As<RE::Actor>() != nullptr;
		own.furniture = furniture != nullptr;
		own.frame = Equipment::IsPowerArmorFrame(base);
		own.station = furniture && furniture->wbData.type == RE::WorkbenchData::Type::kPowerArmor;
		own.workplace = type == RE::ENUM_FORM_ID::kTERM || (furniture && furniture->wbData.type != RE::WorkbenchData::Type::kNone);
		// Work furniture (a water pump, a vault door's console) takes no stand-in: a friend there is followed, standing.
		if (const auto keywords = furniture ? base->As<RE::BGSKeywordForm>() : nullptr) {
			NpcSeatCopy::Kinds kinds;
			for (std::uint32_t i = 0; i < keywords->GetNumKeywords(); ++i) {
				const auto keyword = keywords->GetKeywordAt(i).value_or(nullptr);
				kinds.Keyword(keyword && keyword->formEditorID.c_str() ? keyword->formEditorID.c_str() : "");
			}
			own.work = kinds.WorkOnly();
			used.rests = kinds.Rests();
		}
		own.ref = seat->GetFormID();
		own.base = base ? base->GetFormID() : 0;
		own.x = seat->data.location.x;
		own.y = seat->data.location.y;
		own.z = seat->data.location.z;
		return used;
	}

	bool IsSeatBase(const RE::TESBoundObject* a_base)
	{
		// A plain seat or bed only, whatever a friend's game names: never a terminal, a workbench or a station (see
		// StandInSeat.h), and never a power armor frame, which is furniture of the same kind: a stand-in put into one
		// would hold its marker (TESFurniture::Activate turns our player away without a word while another actor uses
		// it) and be switched into the armor by the engine. Their status names none (StandInSeat::Tell); one named by
		// an older or another game's build is refused here, where the stand-in is sent in.
		const auto type = a_base ? a_base->GetFormType() : RE::ENUM_FORM_ID::kNONE;
		return type == RE::ENUM_FORM_ID::kFURN && static_cast<const RE::TESFurniture*>(a_base)->wbData.type == RE::WorkbenchData::Type::kNone && !Equipment::IsPowerArmorFrame(a_base);
	}

	bool Usable(RE::TESObjectREFR* a_ref, const RE::Actor* a_actor)
	{
		if (!a_ref || a_ref->IsDisabled() || a_ref->IsDeleted() || !a_ref->Get3D() || !IsSeatBase(a_ref->GetObjectReference())) {
			return false;
		}
		const auto cell = a_ref->GetParentCell();
		const auto ourCell = a_actor->GetParentCell();
		if (!cell || !ourCell) {
			return false;
		}
		return ourCell->IsInterior() ? cell == ourCell : !cell->IsInterior() && cell->worldSpace == ourCell->worldSpace;
	}

	std::string Classes(const RE::TESBoundObject* a_base)
	{
		std::string out;
		const auto  keywords = a_base ? a_base->As<RE::BGSKeywordForm>() : nullptr;
		if (!keywords) {
			return "no keywords";
		}
		constexpr std::string_view PREFIX = "FurnitureClass";
		for (std::uint32_t i = 0; i < keywords->GetNumKeywords(); ++i) {
			const auto keyword = keywords->GetKeywordAt(i).value_or(nullptr);
			const std::string_view name = keyword && keyword->formEditorID.c_str() ? keyword->formEditorID.c_str() : "";
			if (name.starts_with(PREFIX)) {
				out += std::format("{}{}", out.empty() ? "" : "/", name.substr(PREFIX.size()));
			}
		}
		return out.empty() ? "no furniture class" : "class " + out;
	}

	RE::NiPointer<RE::TESObjectREFR> Find(Search& a_search, const Protocol::Seat& a_seat, const RE::Actor* a_actor, Clock::time_point a_now)
	{
		if (const auto kept = a_search.ref.get()) {
			const auto base = kept->GetObjectReference();
			if (base && base->GetFormID() == a_seat.base && Usable(kept.get(), a_actor)) {
				return kept;
			}
		}
		a_search.ref = {};
		if (a_now < a_search.lookAt) {
			return {};
		}
		a_search.lookAt = a_now + LOOK_INTERVAL;
		std::vector<StandInSeat::Candidate> candidates;
		const auto add = [&](RE::TESObjectREFR* a_ref) {
			const auto  base = a_ref->GetObjectReference();
			const auto& at = a_ref->data.location;
			candidates.push_back({ .id = a_ref->GetFormID(), .base = base ? base->GetFormID() : 0, .x = at.x, .y = at.y, .z = at.z, .usable = Usable(a_ref, a_actor) });
		};
		if (a_seat.ref != 0) {
			if (const auto named = SaveGuard::LookUp<RE::TESObjectREFR>(a_seat.ref)) {
				add(named);
			}
		}
		if (const auto tes = RE::TES::GetSingleton()) {
			tes->ForEachReferenceInRange(RE::NiPoint3{ a_seat.x, a_seat.y, a_seat.z }, StandInSeat::MATCH_RADIUS, [&](RE::TESObjectREFR* a_ref) {
				const auto base = a_ref ? a_ref->GetObjectReference() : nullptr;
				if (base && base->GetFormID() == a_seat.base && a_ref->GetFormID() != a_seat.ref) {
					add(a_ref);
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
		}
		const auto picked = StandInSeat::Pick(a_seat, candidates);
		const auto ref = picked ? SaveGuard::LookUp<RE::TESObjectREFR>(*picked) : nullptr;
		if (!ref) {
			++a_search.looks;
			return {};
		}
		a_search.ref = ref->GetHandle();
		return RE::NiPointer<RE::TESObjectREFR>{ ref };
	}

	bool Ready(std::optional<ArmorFrames::PlayTime>& a_since, RE::Actor* a_actor, ArmorFrames::PlayTime a_played)
	{
		const auto process = a_actor->currentProcess;
		if (!a_actor->Get3D() || !process || !process->middleHigh || a_actor->IsDisabled()) {
			a_since.reset();
			return false;
		}
		if (!a_since) {
			a_since = a_played;
		}
		return a_played - *a_since >= StandInSeat::READY_AFTER;
	}
}
