#include "game/WorkshopResources.h"

#include "game/PutAwayCount.h"
#include "game/SaveGuard.h"
#include "game/Spawns.h"
#include "game/WorkshopSync.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <format>

namespace WorkshopResources
{
	namespace
	{
		// The settlement values, as the dev commands name them.
		struct Named
		{
			const char*                               name;
			RE::ActorValueInfo* RE::ActorValue::*     member;
		};
		constexpr std::array NAMED{
			Named{ "food", &RE::ActorValue::resourceFood },
			Named{ "water", &RE::ActorValue::resourceWater },
			Named{ "safety", &RE::ActorValue::resourceSafety },
			Named{ "beds", &RE::ActorValue::resourceBed },
			Named{ "happiness", &RE::ActorValue::resourceHappiness },
			Named{ "power", &RE::ActorValue::powerGenerated },
			Named{ "powerreq", &RE::ActorValue::powerRequired },
			// The build budget (workshop mode's totals, written to the workbench: SharedWorkshop's BudgetScope).
			Named{ "triangles", &RE::ActorValue::workshopCurrentTriangles },
			Named{ "draws", &RE::ActorValue::workshopCurrentDraws },
			Named{ "maxtriangles", &RE::ActorValue::workshopMaxTriangles },
			Named{ "maxdraws", &RE::ActorValue::workshopMaxDraws },
		};

		RE::ActorValueInfo* AvByName(std::string_view a_name)
		{
			const auto values = RE::ActorValue::GetSingleton();
			if (!values) {
				return nullptr;
			}
			for (const auto& named : NAMED) {
				if (a_name == named.name) {
					return values->*named.member;
				}
			}
			std::uint32_t id = 0;
			const auto [ptr, ec] = std::from_chars(a_name.data(), a_name.data() + a_name.size(), id, 16);
			return ec == std::errc{} && ptr == a_name.data() + a_name.size() ? RE::TESForm::GetFormByID<RE::ActorValueInfo>(id) : nullptr;
		}

		std::string Values(const RE::TESObjectREFR& a_ref, const RE::ActorValueInfo& a_av)
		{
			const auto& owner = static_cast<const RE::ActorValueOwner&>(a_ref);
			return std::format("{:.2f} (base {:.2f} perm {:.2f} temp {:.2f} dmg {:.2f})", owner.GetActorValue(a_av), owner.GetBaseActorValue(a_av),
				owner.GetModifier(RE::ACTOR_VALUE_MODIFIER::kPermanent, a_av), owner.GetModifier(RE::ACTOR_VALUE_MODIFIER::kTemporary, a_av),
				owner.GetModifier(RE::ACTOR_VALUE_MODIFIER::kDamage, a_av));
		}

		// ---- Pip-Boy -------------------------------------------------------------------------------

		void Dump(RE::PipboyValue* a_value, std::string& a_out, int a_depth)
		{
			if (!a_value || a_out.size() > 12000) {
				return;
			}
			using T = RE::PipboyValue::SERIALIZATION_DATA_TYPE;
			const auto raw = reinterpret_cast<const std::uint8_t*>(a_value) + 0x18;
			switch (a_value->GetType()) {
			case T::kBool:
				a_out += *reinterpret_cast<const bool*>(raw) ? "true" : "false";
				break;
			case T::kInt8:
				a_out += std::format("{}", *reinterpret_cast<const std::int8_t*>(raw));
				break;
			case T::kUint8:
				a_out += std::format("{}", *raw);
				break;
			case T::kInt32:
				a_out += std::format("{}", *reinterpret_cast<const std::int32_t*>(raw));
				break;
			case T::kUint32:
				a_out += std::format("{}", *reinterpret_cast<const std::uint32_t*>(raw));
				break;
			case T::kFloat:
				a_out += std::format("{:.2f}", *reinterpret_cast<const float*>(raw));
				break;
			case T::kString:
				{
					const auto& text = *reinterpret_cast<const RE::BSFixedString*>(raw);
					a_out += std::format("'{}'", text.c_str() ? text.c_str() : "");
					break;
				}
			case T::kArray:
				{
					if (a_depth > 6) {
						a_out += "[...]";
						break;
					}
					const auto array = static_cast<RE::PipboyArray*>(a_value);
					a_out += "[";
					bool first = true;
					for (const auto element : array->elements) {
						a_out += first ? "" : ",";
						first = false;
						Dump(element, a_out, a_depth + 1);
					}
					a_out += "]";
					break;
				}
			case T::kObject:
				{
					if (a_depth > 6) {
						a_out += "{...}";
						break;
					}
					const auto object = static_cast<RE::PipboyObject*>(a_value);
					a_out += "{";
					bool first = true;
					for (const auto& [name, member] : object->memberMap) {
						a_out += std::format("{}{}=", first ? "" : ",", name.c_str() ? name.c_str() : "");
						first = false;
						Dump(member, a_out, a_depth + 1);
					}
					a_out += "}";
					break;
				}
			default:
				a_out += "?";
			}
		}

	}

	std::string DescribeValues(RE::TESObjectREFR* a_ref)
	{
		const auto values = RE::ActorValue::GetSingleton();
		if (!a_ref || !values) {
			return "error: no reference";
		}
		const auto base = a_ref->GetObjectReference();
		std::string out = std::format("{:08X} base={:08X}", a_ref->GetFormID(), base ? base->GetFormID() : 0);
		if (const auto owner = a_ref->GetOwner()) {
			out += std::format(" owner={:08X}", owner->GetFormID());
		}
		for (const auto& named : NAMED) {
			if (const auto av = values->*named.member) {
				out += std::format("; {}[{:08X} flags={:08X} type={} derived={}]={}", named.name, av->GetFormID(), av->flags.underlying(), av->avType.underlying(),
					static_cast<bool>(av->derivationFunction), Values(*a_ref, *av));
			}
		}
		return out;
	}

	std::string ModValue(RE::TESObjectREFR* a_ref, std::string_view a_av, std::string_view a_kind, float a_delta)
	{
		const auto av = AvByName(a_av);
		if (!a_ref || !av) {
			return "error: no such reference or value";
		}
		auto& owner = static_cast<RE::ActorValueOwner&>(*a_ref);
		if (a_kind == "base") {
			owner.ModBaseActorValue(*av, a_delta);
		} else if (a_kind == "perm" || a_kind == "temp" || a_kind == "damage") {
			const auto kind = a_kind == "perm" ? RE::ACTOR_VALUE_MODIFIER::kPermanent : a_kind == "temp" ? RE::ACTOR_VALUE_MODIFIER::kTemporary : RE::ACTOR_VALUE_MODIFIER::kDamage;
			owner.ModActorValue(kind, *av, a_delta);
		} else {
			return "error: kind is base, perm, temp or damage";
		}
		return std::format("{:08X} {} = {}", a_ref->GetFormID(), a_av, Values(*a_ref, *av));
	}

	std::string DescribePipboy(std::string_view a_filter)
	{
		const auto data = RE::PipboyDataManager::GetSingleton();
		if (!data) {
			return "error: no Pip-Boy data";
		}
		auto&       workshop = data->workshopData;
		std::string out = std::format("workshops map={} array={}", workshop.workshopMap.size(), workshop.workshopArray ? workshop.workshopArray->elements.size() : 0);
		if (!workshop.workshopArray) {
			return out;
		}
		for (const auto element : workshop.workshopArray->elements) {
			std::string one;
			Dump(element, one, 0);
			if (a_filter.empty() || one.find(a_filter) != std::string::npos) {
				out += "; " + one;
			}
			if (out.size() > 12000) {
				break;
			}
		}
		return out;
	}

}

namespace WorkshopResources
{
	namespace
	{
		constexpr std::uint32_t WORKSHOP_ITEM_KEYWORD = 0x00054BA6;

		constexpr std::uint32_t ARTILLERY = 0x00000336;  // the actor value "Artillery", WorkshopParent's WorkshopRatings[21]

		// The ActorValue member of each kind, in ResourceMirror::Kind's order. Not artillery's: the engine keeps none.
		constexpr std::array<RE::ActorValueInfo* RE::ActorValue::*, ResourceMirror::kArtillery> KIND_VALUES{ &RE::ActorValue::resourceFood, &RE::ActorValue::resourceWater,
			&RE::ActorValue::resourceSafety, &RE::ActorValue::resourceBed, &RE::ActorValue::powerGenerated, &RE::ActorValue::powerRequired };

		// The piece's values. Whether it can produce is left to the caller: the engine's test costs more than the reads.
		ResourceMirror::Piece ReadPiece(RE::TESObjectREFR& a_ref)
		{
			ResourceMirror::Piece out;
			const auto&           owner = static_cast<const RE::ActorValueOwner&>(a_ref);
			for (std::size_t k = 0; k < ResourceMirror::KINDS; ++k) {
				if (const auto av = ValueOf(static_cast<ResourceMirror::Kind>(k))) {
					out.now[k] = owner.GetActorValue(*av);
					out.base[k] = owner.GetBaseActorValue(*av);
				}
			}
			return out;
		}
	}

	RE::ActorValueInfo* ValueOf(ResourceMirror::Kind a_kind)
	{
		if (a_kind == ResourceMirror::kArtillery) {
			return RE::TESForm::GetFormByID<RE::ActorValueInfo>(ARTILLERY);
		}
		const auto values = RE::ActorValue::GetSingleton();
		return values && a_kind < KIND_VALUES.size() ? values->*KIND_VALUES[a_kind] : nullptr;
	}

	std::optional<bool> CanProduce(RE::TESObjectREFR& a_ref)
	{
		static const auto function = RE::SCRIPT_FUNCTION::LocateScriptCommand("CanProduceForWorkshop");
		if (!function || !function->conditionFunction) {
			return std::nullopt;
		}
		RE::ConditionCheckParams params;
		params.actionRef = &a_ref;
		params.targetRef = &a_ref;
		float result = 0.0f;
		function->conditionFunction(params, nullptr, nullptr, result);
		return result != 0.0f;
	}

	ResourceMirror::Values Counts(RE::TESObjectREFR& a_ref)
	{
		auto piece = ReadPiece(a_ref);
		piece.produces = CanProduce(a_ref).value_or(false);
		return ResourceMirror::Worth(piece);
	}

	bool CountsForAnything(RE::TESObjectREFR& a_ref)
	{
		return ResourceMirror::MayCount(ReadPiece(a_ref));
	}

	bool AddToBench(std::uint32_t a_bench, ResourceMirror::Kind a_kind, float a_delta)
	{
		const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_bench);
		const auto av = ValueOf(a_kind);
		if (!bench || bench->IsDeleted() || !WorkshopSync::IsWorkbenchAnchor(bench) || !av) {
			return false;
		}
		static_cast<RE::ActorValueOwner&>(*bench).ModActorValue(RE::ACTOR_VALUE_MODIFIER::kTemporary, *av, a_delta);
		return true;
	}

	std::optional<float> TemporaryOf(std::uint32_t a_bench, ResourceMirror::Kind a_kind)
	{
		const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_bench);
		const auto av = ValueOf(a_kind);
		if (!bench || bench->IsDeleted() || !WorkshopSync::IsWorkbenchAnchor(bench) || !av) {
			return std::nullopt;
		}
		return static_cast<const RE::ActorValueOwner&>(*bench).GetModifier(RE::ACTOR_VALUE_MODIFIER::kTemporary, *av);
	}

	WorkshopNumbers::Read ReadFigures(RE::TESObjectREFR& a_bench)
	{
		// Workshop::Get*(TESObjectREFR* workbench): an int each, the calls of the workshop bar's fill (1.11.240; WorkshopSync's
		// InstallNumbers names each call's place). None tests the workbench for null; the power rating reads its extra data
		// without a test either, so it is asked only of a workbench that has some.
		using Getter = int (*)(RE::TESObjectREFR*);
		static REL::Relocation<Getter> power{ REL::ID(2194882) };
		static REL::Relocation<Getter> food{ REL::ID(2194883) };
		static REL::Relocation<Getter> water{ REL::ID(2194884) };
		static REL::Relocation<Getter> beds{ REL::ID(2194885) };
		static REL::Relocation<Getter> safety{ REL::ID(2194886) };
		static REL::Relocation<Getter> population{ REL::ID(2194887) };
		static REL::Relocation<Getter> happiness{ REL::ID(2194888) };
		static REL::Relocation<Getter> happinessTarget{ REL::ID(2194890) };  // the target less the happiness now
		static REL::Relocation<Getter> powerRating{ REL::ID(2194892) };
		static REL::Relocation<Getter> foodRating{ REL::ID(2194893) };
		static REL::Relocation<Getter> waterRating{ REL::ID(2194894) };
		static REL::Relocation<Getter> safetyRating{ REL::ID(2194895) };
		static REL::Relocation<Getter> bedsRating{ REL::ID(2194896) };
		WorkshopNumbers::Read out;
		out.power = power(&a_bench);
		out.food = food(&a_bench);
		out.water = water(&a_bench);
		out.beds = beds(&a_bench);
		out.defense = safety(&a_bench);
		out.population = population(&a_bench);
		out.happiness = happiness(&a_bench);
		out.happinessChange = happinessTarget(&a_bench);
		out.foodRating = foodRating(&a_bench);
		out.waterRating = waterRating(&a_bench);
		out.defenseRating = safetyRating(&a_bench);
		out.bedsRating = bedsRating(&a_bench);
		out.powerRating = a_bench.extraList ? powerRating(&a_bench) : 0;
		if (const auto needed = ValueOf(ResourceMirror::kPowerNeeded)) {
			out.powerUsed = static_cast<int>(static_cast<const RE::ActorValueOwner&>(a_bench).GetActorValue(*needed));
		}
		return out;
	}

	std::string DescribeProduce(RE::TESObjectREFR* a_ref)
	{
		if (!a_ref) {
			return "error: no reference";
		}
		const auto can = CanProduce(*a_ref);
		return std::format("canProduce={} {}", can ? (*can ? "true" : "false") : "none", DescribeValues(a_ref));
	}

	std::string SumPieces(RE::TESObjectREFR* a_bench)
	{
		const auto values = RE::ActorValue::GetSingleton();
		const auto children = a_bench && a_bench->extraList ? a_bench->extraList->GetByType<RE::ExtraLinkedRefChildren>() : nullptr;
		if (!values || !children) {
			return "error: no workbench with workshop items";
		}
		std::array<float, NAMED.size()> all{};
		std::array<float, NAMED.size()> producing{};
		std::string                     pieces;
		std::size_t                     items = 0;
		std::size_t                     listed = 0;
		for (const auto& child : children->linkedChildren) {
			const auto ref = child.REFR.get();
			if (!ref || !child.keyword || child.keyword->GetFormID() != WORKSHOP_ITEM_KEYWORD) {
				continue;
			}
			++items;
			const auto& owner = static_cast<const RE::ActorValueOwner&>(*ref);
			const auto  can = CanProduce(*ref).value_or(false);
			std::string counts;
			for (std::size_t k = 0; k < NAMED.size(); ++k) {
				const auto av = values->*NAMED[k].member;
				const auto v = av ? owner.GetActorValue(*av) : 0.0f;
				if (v != 0.0f) {
					all[k] += v;
					producing[k] += can ? v : 0.0f;
					counts += std::format(" {}={:.2f}", NAMED[k].name, v);
				}
			}
			if (!counts.empty() && listed < 40) {
				++listed;
				const auto base = ref->GetObjectReference();
				pieces += std::format("; {:08X} {} can={}{}{}", ref->GetFormID(), base ? base->GetFormTypeString() : "?", can, counts,
					ref->GetOwner() ? std::format(" owner={:08X}", ref->GetOwner()->GetFormID()) : "");
			}
		}
		std::string out = std::format("{:08X} items={}", a_bench->GetFormID(), items);
		for (std::size_t k = 0; k < NAMED.size(); ++k) {
			const auto av = values->*NAMED[k].member;
			out += std::format(" {}: all={:.2f} producing={:.2f} bench={}", NAMED[k].name, all[k], producing[k], av ? Values(*a_bench, *av) : "?");
		}
		return out + pieces;
	}

	std::string DescribeCounted(RE::TESObjectREFR* a_ref)
	{
		const auto data = RE::TESDataHandler::GetSingleton();
		if (!a_ref || !data) {
			return "error: no reference";
		}
		const auto& owner = static_cast<const RE::ActorValueOwner&>(*a_ref);
		std::string out = std::format("{:08X}:", a_ref->GetFormID());
		for (const auto av : data->GetFormArray<RE::ActorValueInfo>()) {
			if (!av || !PutAwayCount::CountsValue(static_cast<std::int32_t>(av->avType.underlying()), static_cast<std::uint32_t>(av->flags.underlying()))) {
				continue;
			}
			if (const auto now = owner.GetActorValue(*av); now != 0.0f) {
				const char* name = av->formEditorID.c_str();
				out += std::format(" {}[{:08X}]={:.2f}", name && *name ? name : "?", av->GetFormID(), now);
			}
		}
		return out;
	}

	std::string DescribePeople(RE::TESObjectREFR* a_bench)
	{
		const auto children = a_bench && a_bench->extraList ? a_bench->extraList->GetByType<RE::ExtraLinkedRefChildren>() : nullptr;
		if (!children) {
			return "error: no workbench with workshop items";
		}
		std::string out;
		std::size_t people = 0;
		for (const auto& child : children->linkedChildren) {
			const auto ref = child.REFR.get();
			const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
			if (!actor || !child.keyword || child.keyword->GetFormID() != WORKSHOP_ITEM_KEYWORD) {
				continue;
			}
			++people;
			const auto base = actor->GetObjectReference();
			const bool theirs = Spawns::CopyIdOf(actor->GetFormID()) != 0 || WorkshopSync::IsCopyMarked(*actor);
			out += std::format("; {:08X} base={:08X} copy={} disabled={} deleted={} persistent={} dead={} 3d={} '{}'", actor->GetFormID(), base ? base->GetFormID() : 0,
				theirs, actor->IsDisabled(), actor->IsDeleted(), (actor->GetFormFlags() & 0x400) != 0, actor->IsDead(false), actor->Get3D() != nullptr,
				base ? RE::TESFullName::GetFullName(*base) : std::string_view{});
		}
		return std::format("{:08X} people={}", a_bench->GetFormID(), people) + out;
	}

	std::string FindBuildable(std::string_view a_text)
	{
		const auto lower = [](std::string_view a_str) {
			std::string out{ a_str };
			std::ranges::transform(out, out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			return out;
		};
		const auto  needle = lower(a_text);
		std::string out;
		int         found = 0;
		for (const auto recipe : RE::TESDataHandler::GetSingleton()->GetFormArray<RE::BGSConstructibleObject>()) {
			const auto made = recipe ? recipe->GetCreatedItem() : nullptr;
			if (!made) {
				continue;
			}
			const auto name = RE::TESFullName::GetFullName(*made);
			if (name.empty() || lower(name).find(needle) == std::string::npos) {
				continue;
			}
			out += std::format("{}{:08X} {} '{}' bench={:08X}", found ? "; " : "", made->GetFormID(), made->GetFormTypeString(), name,
				recipe->benchKeyword ? recipe->benchKeyword->GetFormID() : 0);
			if (++found == 20) {
				break;
			}
		}
		return found ? out : "no matches";
	}
}
