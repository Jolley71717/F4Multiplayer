#include "game/NpcNaming.h"

#include "NpcNames.h"

#include <algorithm>
#include <format>

namespace NpcNaming
{
	namespace
	{
		constexpr REL::ID REMOVE_EXTRA{ 2190971 };  // ExtraDataList::RemoveExtra(uchar) (+2A18D0)

		RE::ExtraTextDisplayData* TextOf(RE::TESObjectREFR* a_ref)
		{
			return a_ref && a_ref->extraList ? a_ref->extraList->GetByType<RE::ExtraTextDisplayData>() : nullptr;
		}

		bool GamesOwn(const RE::ExtraTextDisplayData* a_text)
		{
			return a_text && (a_text->displayNameText || a_text->ownerQuest);
		}

		bool Typed(const RE::ExtraTextDisplayData* a_text)
		{
			return a_text && !GamesOwn(a_text) && a_text->ownerInstance.get() == RE::ExtraTextDisplayData::DisplayDataType::kCustomName && !a_text->displayName.empty();
		}

		void TakeOff(RE::TESObjectREFR* a_ref)
		{
			using func_t = void (*)(RE::ExtraDataList*, std::uint8_t);
			static REL::Relocation<func_t> func{ REMOVE_EXTRA };
			func(a_ref->extraList.get(), static_cast<std::uint8_t>(RE::EXTRA_DATA_TYPE::kTextDisplayData));
		}
	}

	std::optional<std::string> Read(RE::TESObjectREFR* a_ref)
	{
		const auto text = TextOf(a_ref);
		if (GamesOwn(text)) {
			return std::nullopt;
		}
		if (!Typed(text)) {
			return std::string{};
		}
		// The game may write more behind the name (a health suffix): customNameLength is how much of it was typed.
		const std::string_view shown{ text->displayName.c_str() };
		return NpcNames::Clean(shown.substr(0, (std::min<std::size_t>)(shown.size(), text->customNameLength)));
	}

	bool Put(RE::TESObjectREFR* a_ref, const std::string& a_name)
	{
		if (!a_ref || !a_ref->extraList) {
			return false;
		}
		const auto text = TextOf(a_ref);
		if (GamesOwn(text)) {
			return false;
		}
		if (!a_name.empty()) {
			a_ref->extraList->SetOverrideName(a_name.c_str());
		} else if (text) {
			TakeOff(a_ref);  // SetOverrideName ignores an empty text (+27DD70, ID 2190167)
		}
		return true;
	}

	std::string LogName(RE::TESObjectREFR* a_ref)
	{
		if (!a_ref) {
			return {};
		}
		if (Typed(TextOf(a_ref))) {
			const auto base = a_ref->GetObjectReference();
			return base ? std::string{ RE::TESFullName::GetFullName(*base) } : std::string{};
		}
		const char* shown = a_ref->GetDisplayFullName();
		return shown ? shown : "";
	}

	std::string Command(RE::TESObjectREFR* a_ref, std::string_view a_text)
	{
		if (!a_ref || !a_ref->extraList) {
			return "error: no such reference";
		}
		if (a_text == "-") {
			if (!Put(a_ref, {})) {
				return "error: its name is a quest's or a message's text";
			}
		} else if (!a_text.empty()) {
			a_ref->extraList->SetOverrideName(std::string{ a_text }.c_str());
		}
		const char* shown = a_ref->GetDisplayFullName();
		return std::format("ref={:08X} named={} shown='{}'", a_ref->GetFormID(), Typed(TextOf(a_ref)), shown ? shown : "");
	}
}
