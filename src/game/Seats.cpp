#include "game/Seats.h"

#include "Runtime.h"
#include "game/Equipment.h"
#include "game/Puppets.h"
#include "game/RemotePlayers.h"
#include "game/SaveGuard.h"

#include <format>
#include <string_view>
#include <utility>
#include <vector>

namespace Seats
{
	namespace
	{
		// The furniture's markers, one for each who can use it at once, and who has each (1.11.240, read in its code). The list
		// (ExtraUsedMarkers) is the running game's own: no save holds it (+294760 reads none), and a load drops it (+299900).
		constexpr REL::ID GET_MARKER_ENABLED{ 2198041 };       // TESFurniture::GetMarkerEnabled(uint) (+44C590)
		constexpr REL::ID GET_MARKER_USER{ 2202566 };          // TESObjectREFR::GetMarkerUser(ActorHandle&, uint, bool) (+55EA40)
		constexpr REL::ID HAS_FREE_MARKER{ 2202569 };          // TESObjectREFR::HasFreeMarker(bool) (+55F0B0)
		constexpr REL::ID SET_MARKER_USED{ 0, 0, 2202567 };    // TESObjectREFR::SetMarkerUsed(uint, Actor&, bool used, bool force) (+55EB70)
		constexpr std::uint32_t FURNITURE_MARKERS = 22;        // the engine's loops' bound

		bool MarkersKnown()
		{
			static const Runtime::Feature feature{ "Seats: who uses furniture", { GET_MARKER_ENABLED, GET_MARKER_USER, HAS_FREE_MARKER, SET_MARKER_USED } };
			return feature.On();
		}

		const RE::TESFurniture* FurnitureBase(RE::TESObjectREFR* a_ref)
		{
			const auto base = a_ref ? a_ref->GetObjectReference() : nullptr;
			return base && base->GetFormType() == RE::ENUM_FORM_ID::kFURN ? static_cast<const RE::TESFurniture*>(base) : nullptr;
		}

		bool HasFree(RE::TESObjectREFR* a_furniture)
		{
			static Runtime::Relocation<bool (*)(RE::TESObjectREFR*, bool)> freeMarker{ HAS_FREE_MARKER };
			return freeMarker(a_furniture, true);
		}

		// Calls a_each(marker, user) for each marker someone has.
		template <class Each>
		void ForEachUser(RE::TESObjectREFR* a_furniture, const RE::TESFurniture* a_base, Each a_each)
		{
			static Runtime::Relocation<bool (*)(const RE::TESFurniture*, std::uint32_t)>                                enabled{ GET_MARKER_ENABLED };
			static Runtime::Relocation<RE::ActorHandle* (*)(RE::TESObjectREFR*, RE::ActorHandle*, std::uint32_t, bool)> userOf{ GET_MARKER_USER };
			for (std::uint32_t i = 0; i < FURNITURE_MARKERS; ++i) {
				if (!enabled(a_base, i)) {
					continue;
				}
				RE::ActorHandle handle;
				userOf(a_furniture, &handle, i, true);
				if (const auto user = handle.get()) {
					a_each(i, user.get());
				}
			}
		}

		NpcSeatCopy::User Look(const RE::TESObjectREFR* a_furniture, RE::Actor* a_user)
		{
			return {
				.player = a_user == RE::PlayerCharacter::GetSingleton(),
				.gone = a_user->IsDisabled() || a_user->IsDeleted() || RemotePlayers::OnItsWayOut(a_user),
				.inIt = Puppets::FurnitureOf(a_user).get() == a_furniture,
				.up = static_cast<std::int32_t>(a_user->DoGetSitSleepState()) == 0,
			};
		}
	}

	std::string UsersOf(RE::TESObjectREFR* a_furniture)
	{
		const auto base = FurnitureBase(a_furniture);
		if (!base || !MarkersKnown()) {
			return "its users unknown";
		}
		std::string users;
		ForEachUser(a_furniture, base, [&](std::uint32_t a_marker, RE::Actor* a_user) {
			const auto user = Look(a_furniture, a_user);
			users += std::format("{}{}:{:08X}{}{}{} sit state {}", users.empty() ? "" : ", ", a_marker, a_user->GetFormID(), user.player ? " (our player)" : "", user.gone ? " (gone)" : "",
				user.inIt ? " in it" : " not in it", static_cast<std::int32_t>(a_user->DoGetSitSleepState()));
		});
		return std::format("a marker free={}, used by {}", HasFree(a_furniture), users.empty() ? "nobody" : users);
	}

	std::string MakeRoom(RE::TESObjectREFR* a_furniture, const std::function<bool(RE::Actor*)>& a_mirrored)
	{
		const auto base = FurnitureBase(a_furniture);
		if (!base || !MarkersKnown() || HasFree(a_furniture)) {
			return {};
		}
		std::vector<std::pair<std::uint32_t, RE::NiPointer<RE::Actor>>> users;  // standing one up changes the engine's list
		ForEachUser(a_furniture, base, [&](std::uint32_t a_marker, RE::Actor* a_user) { users.emplace_back(a_marker, RE::NiPointer<RE::Actor>{ a_user }); });
		static Runtime::Relocation<void (*)(RE::TESObjectREFR*, std::uint32_t, RE::Actor&, bool, bool)> setMarkerUsed{ SET_MARKER_USED };
		std::string done;
		for (const auto& [marker, user] : users) {
			auto facts = Look(a_furniture, user.get());
			facts.mirrored = !facts.player && a_mirrored && a_mirrored(user.get());
			switch (NpcSeatCopy::RoomFrom(facts)) {
			case NpcSeatCopy::Room::kLeave:
				break;
			case NpcSeatCopy::Room::kFree:
				setMarkerUsed(a_furniture, marker, *user, false, true);
				done += std::format("{}{:08X} isn't in it any more, its marker {} given back", done.empty() ? "" : ", ", user->GetFormID(), marker);
				break;
			case NpcSeatCopy::Room::kStandUp:
				if (Puppets::StandUp(user.get())) {
					done += std::format("{}our copy {:08X} lay in it by its own AI and is stood up", done.empty() ? "" : ", ", user->GetFormID());
				}
				break;
			}
		}
		return done;
	}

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
