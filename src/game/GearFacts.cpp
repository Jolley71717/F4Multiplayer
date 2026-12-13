#include "game/GearFacts.h"

#include "DevChannel.h"

#include <mutex>
#include <shared_mutex>
#include <unordered_map>
#include <unordered_set>

namespace GearFacts
{
	namespace
	{
		using GearClass::FormType;

		// The power armor default objects, through the engine's own getters (1.11.240, read in its code): each returns the
		// default object's form, or null if it is not of the type it must be.
		constexpr REL::ID POWER_ARMOR_FURNITURE_KEYWORD{ 2194741 };  // PowerArmor::GetFurnitureKeyword (+374830): PowerArmorKeyword_DO
		constexpr REL::ID POWER_ARMOR_FRAME_KEYWORD{ 2194744 };      // PowerArmor::GetFrameKeyword (+374890): PowerArmorFrameKeyword_DO
		constexpr REL::ID POWER_ARMOR_RACE{ 2194755 };               // PowerArmor::GetPowerArmorRace (+374A70): PowerArmorRace_DO
		constexpr REL::ID POWER_ARMOR_DEFAULT_FRAME{ 2194757 };      // PowerArmor::GetDefaultFrame (+374AB0): PowerArmorDefaultFrameArmor_DO
		// RE::PowerArmor::GetArmorKeyword (+374870, ID 2194743): PowerArmorArmorKeyword_DO, ArmorTypePower in Fallout4.esm.
		// RE::PowerArmor::IsPowerArmorBattery (+987DF0, ID 2219422): PowerArmorBatteryKeyword_DO (GetBatteryKeyword,
		// +374810, ID 2194740) on the base form's own keywords of a MISC, AMMO or ALCH, and on no other type.

		// Default objects with no getter, by the name each is made with (BGSDefaultObject's constructor, +41D860, ID 2197003,
		// keeps it at +0x30 and lists every one in BGSDefaultObject::GetSingleton): "FeaturedItem_DO" (+85F30, a keyword),
		// "PipboyCleanObject_DO" (+F18B0) and "PipboyDustyObject_DO" (+F18F0), both armor.
		struct Defaults
		{
			bool                     resolved = false;
			const RE::BGSKeyword*    featured = nullptr;
			const RE::TESForm*       pipboyClean = nullptr;
			const RE::TESForm*       pipboyDusty = nullptr;
		};

		std::shared_mutex                                     lock;
		Defaults                                              defaults;
		std::unordered_map<std::uint32_t, GearClass::Class>   cache;
		std::shared_mutex                                     shadowLock;
		std::unordered_set<std::uint64_t>                     shadowSeen;  // form id << 8 | question: compared once a session
		std::uint32_t                                         shadowLines = 0;
		constexpr std::uint32_t                               SHADOW_BUDGET = 200;

		const RE::TESForm* DefaultObject(const char* a_name)
		{
			const auto all = RE::BGSDefaultObject::GetSingleton();
			if (!all) {
				return nullptr;
			}
			for (const auto object : *all) {
				if (object && object->formEditorID == a_name) {
					return object->form;
				}
			}
			return nullptr;
		}

		// Under the unique lock.
		void Resolve()
		{
			const auto featured = DefaultObject("FeaturedItem_DO");
			defaults.featured = featured && featured->GetFormType() == RE::ENUM_FORM_ID::kKYWD ? static_cast<const RE::BGSKeyword*>(featured) : nullptr;
			defaults.pipboyClean = DefaultObject("PipboyCleanObject_DO");
			defaults.pipboyDusty = DefaultObject("PipboyDustyObject_DO");
			defaults.resolved = true;
			REX::INFO("GearClass: default objects: FeaturedItem {:08X}, Pip-Boy {:08X} and {:08X}, power armor keyword {:08X}, battery keyword {:08X}", defaults.featured ? defaults.featured->GetFormID() : 0,
				defaults.pipboyClean ? defaults.pipboyClean->GetFormID() : 0, defaults.pipboyDusty ? defaults.pipboyDusty->GetFormID() : 0,
				RE::PowerArmor::GetArmorKeyword() ? RE::PowerArmor::GetArmorKeyword()->GetFormID() : 0, RE::PowerArmor::GetBatteryKeyword() ? RE::PowerArmor::GetBatteryKeyword()->GetFormID() : 0);
		}

		Defaults CurrentDefaults()
		{
			{
				std::shared_lock l{ lock };
				if (defaults.resolved) {
					return defaults;
				}
			}
			std::unique_lock l{ lock };
			if (!defaults.resolved) {
				Resolve();
			}
			return defaults;
		}

		FormType TypeOf(const RE::TESForm& a_form)
		{
			using T = RE::ENUM_FORM_ID;
			switch (a_form.GetFormType()) {
			case T::kARMO:
				return FormType::kArmor;
			case T::kWEAP:
				return FormType::kWeapon;
			case T::kAMMO:
				return FormType::kAmmo;
			case T::kMISC:
				return FormType::kMisc;
			case T::kALCH:
				return FormType::kAid;
			case T::kBOOK:
				return FormType::kBook;
			case T::kNOTE:
				return FormType::kNote;
			case T::kKEYM:
				return FormType::kKey;
			case T::kINGR:
				return FormType::kIngredient;
			case T::kCMPO:
				return FormType::kComponent;
			case T::kFURN:
				return FormType::kFurniture;
			default:
				return FormType::kOther;
			}
		}

		bool HasKeyword(const RE::TESForm& a_form, const RE::BGSKeyword* a_keyword)
		{
			const auto keywords = a_keyword ? a_form.As<RE::BGSKeywordForm>() : nullptr;
			return keywords && keywords->HasKeyword(a_keyword);
		}

		bool Runtime(std::uint32_t a_id)
		{
			return (a_id >> 24) == 0xFF;
		}

		std::string SourceOf(const RE::TESForm& a_form)
		{
			const auto file = a_form.GetFile(0);
			return file ? std::string{ file->GetFilename() } : std::string{ "made at runtime" };
		}

		std::string Describe(const RE::TESForm& a_form, const GearClass::Class& a_class)
		{
			return std::format("{:08X} '{}' ({}) = {} slots={} traits={}", a_form.GetFormID(), RE::TESFullName::GetFullName(a_form), SourceOf(a_form), GearClass::Name(a_class.kind),
				GearClass::SlotNames(a_class.bipedSlots), GearClass::TraitNames(a_class.traits));
		}

		// Whether a_form's question is compared for the first time (and a line may still be written).
		// Asked on every call of a hot test (Equipment::IsPowerArmorPiece): a shared look first, the insert only once.
		bool FirstCompare(std::uint32_t a_id, GearClass::Question a_question)
		{
			const auto key = (static_cast<std::uint64_t>(a_id) << 8) | static_cast<std::uint8_t>(a_question);
			{
				std::shared_lock l{ shadowLock };
				if (shadowSeen.contains(key)) {
					return false;
				}
			}
			std::unique_lock l{ shadowLock };
			return shadowSeen.insert(key).second;
		}

		void ShadowLine(const RE::TESForm& a_form, GearClass::Question a_question, std::string_view a_old, const GearClass::Class& a_class)
		{
			std::uint32_t line = 0;
			{
				std::unique_lock l{ shadowLock };
				line = ++shadowLines;
			}
			if (line > SHADOW_BUDGET + 1) {
				return;
			}
			if (line == SHADOW_BUDGET + 1) {
				REX::INFO("GearClass: {} disagreements logged this session; no more are", SHADOW_BUDGET);
				return;
			}
			REX::INFO("GearClass: {} differs: today's test says {}, the class {}", GearClass::Name(a_question), a_old, Describe(a_form, a_class));
		}
	}

	void OnDataReady()
	{
		std::unique_lock l{ lock };
		cache.clear();
		Resolve();
	}

	void OnLoad()
	{
		std::unique_lock l{ lock };
		cache.clear();
	}

	GearClass::ItemFacts Read(const RE::TESForm* a_form)
	{
		GearClass::ItemFacts facts;
		if (!a_form) {
			return facts;
		}
		const auto known = CurrentDefaults();
		facts.type = TypeOf(*a_form);
		facts.id = a_form->GetFormID();
		facts.runtime = Runtime(facts.id);
		facts.kwFeatured = HasKeyword(*a_form, known.featured);
		switch (facts.type) {
		case FormType::kArmor:
			if (const auto armor = a_form->As<RE::TESObjectARMO>()) {
				// Playable is read for armor only: TESObjectARMO's GetPlayable (vtable slot 0x1D) is TESForm's own (+262590,
				// ID 2189521), the record's non-playable flag (0x4) clear, whatever the instance. Other types' overrides are
				// not read (WEAP has its own, +4816C0), and the class asks playable of armor alone.
				facts.playable = armor->GetPlayable(nullptr);
				static REL::Relocation<RE::BGSKeyword* (*)()>     frameKeyword{ POWER_ARMOR_FRAME_KEYWORD };
				static REL::Relocation<RE::TESObjectARMO* (*)()>  defaultFrame{ POWER_ARMOR_DEFAULT_FRAME };
				static REL::Relocation<RE::TESRace* (*)()>        powerArmorRace{ POWER_ARMOR_RACE };
				facts.bipedSlots = static_cast<const RE::BGSBipedObjectForm*>(armor)->bipedModelData.bipedObjectSlots;
				facts.enchanted = static_cast<const RE::TESEnchantableForm*>(armor)->formEnchanting != nullptr;
				facts.kwPowerArmor = HasKeyword(*a_form, RE::PowerArmor::GetArmorKeyword());
				facts.kwFrame = HasKeyword(*a_form, frameKeyword());
				facts.defaultFrame = armor == defaultFrame();
				facts.pipboy = a_form == known.pipboyClean || a_form == known.pipboyDusty;
				if (const auto race = powerArmorRace()) {
					for (const auto& model : armor->modelArray) {
						const auto addon = model.armorAddon;
						if (addon && (addon->GetFormRace() == race || std::ranges::contains(addon->additionalRaces, race))) {
							facts.paRaceAddon = true;
							break;
						}
					}
				}
			}
			break;
		case FormType::kWeapon:
			if (const auto weapon = a_form->As<RE::TESObjectWEAP>()) {
				facts.weaponType = static_cast<std::int8_t>(weapon->weaponData.type.get());
				facts.enchanted = static_cast<const RE::TESEnchantableForm*>(weapon)->formEnchanting != nullptr;
			}
			break;
		case FormType::kAmmo:
		case FormType::kMisc:
		case FormType::kAid:
			// The engine's own test, as its power armor code asks it (+988A10, ID 2219432: a core loaded as the battery runs
			// out; +991E20, ID 2219516: which item of a frame's inventory is its core).
			facts.battery = RE::PowerArmor::IsPowerArmorBattery(a_form->As<RE::TESBoundObject>());
			break;
		case FormType::kFurniture:
			{
				static REL::Relocation<RE::BGSKeyword* (*)()> furnitureKeyword{ POWER_ARMOR_FURNITURE_KEYWORD };
				facts.kwFurniturePA = HasKeyword(*a_form, furnitureKeyword());
			}
			break;
		default:
			break;
		}
		return facts;
	}

	GearClass::Class Of(const RE::TESForm* a_form)
	{
		if (!a_form) {
			return {};
		}
		const auto id = a_form->GetFormID();
		if (!Runtime(id)) {
			std::shared_lock l{ lock };
			if (const auto it = cache.find(id); it != cache.end()) {
				return it->second;
			}
		}
		const auto out = GearClass::Classify(Read(a_form));
		if (!Runtime(id)) {
			std::unique_lock l{ lock };
			cache.emplace(id, out);
		}
		return out;
	}

	bool IsFusionCore(const RE::TESForm* a_form)
	{
		// The engine's own test, called as is (+987DF0, ID 2219422): it checks the form type itself (MISC, AMMO, ALCH) and
		// takes null.
		return a_form && RE::PowerArmor::IsPowerArmorBattery(a_form->As<RE::TESBoundObject>());
	}

	GearClass::FormType TypeOf(const RE::TESForm* a_form)
	{
		return a_form ? TypeOf(*a_form) : FormType::kOther;
	}

	void Shadow(const RE::TESForm* a_form, GearClass::Question a_question, bool a_old)
	{
		if (!a_form || Runtime(a_form->GetFormID()) || !FirstCompare(a_form->GetFormID(), a_question)) {
			return;
		}
		const auto c = Of(a_form);
		if (GearClass::Answer(c, a_question) != a_old) {
			ShadowLine(*a_form, a_question, a_old ? "yes" : "no", c);
		}
	}

	void ShadowLoot(const RE::TESForm* a_form, const LootScope::ItemFacts& a_old)
	{
		if (!a_form || Runtime(a_form->GetFormID()) || !FirstCompare(a_form->GetFormID(), GearClass::Question::kLoot)) {
			return;
		}
		const auto c = Of(a_form);
		if (!GearClass::SameLoot(GearClass::ToLoot(c), a_old)) {
			ShadowLine(*a_form, GearClass::Question::kLoot, std::format("kind {}{}", static_cast<int>(a_old.kind), a_old.featured ? ", featured" : ""), c);
		}
	}

	namespace
	{
		std::string Facts(const GearClass::ItemFacts& a_facts)
		{
			return std::format("type={} playable={} enchanted={} slots={} paRaceAddon={} kwPowerArmor={} kwFrame={} defaultFrame={} battery={} featured={} kwFurniturePA={} pipboy={} weaponType={}",
				GearClass::Name(a_facts.type), a_facts.playable, a_facts.enchanted, GearClass::SlotNames(a_facts.bipedSlots), a_facts.paRaceAddon, a_facts.kwPowerArmor, a_facts.kwFrame,
				a_facts.defaultFrame, a_facts.battery, a_facts.kwFeatured, a_facts.kwFurniturePA, a_facts.pipboy, a_facts.weaponType);
		}

		// The plugin and local id gearscan.cs keys a record by ("Fallout4.esm:075FE4").
		std::string KeyOf(const RE::TESForm& a_form)
		{
			const auto file = a_form.GetFile(0);
			if (!file) {
				return std::format("runtime:{:08X}", a_form.GetFormID());
			}
			const auto local = file->IsLight() ? a_form.GetFormID() & 0xFFF : a_form.GetFormID() & 0xFFFFFF;
			return std::format("{}:{:06X}", file->GetFilename(), local);
		}

		// A field of the TSV: a tab, newline, carriage return or backslash in a name (a mod's) is escaped, so a row stays
		// one line of the same columns.
		std::string Field(std::string_view a_text)
		{
			std::string out;
			out.reserve(a_text.size());
			for (const char c : a_text) {
				switch (c) {
				case '\t':
					out += "\\t";
					break;
				case '\n':
					out += "\\n";
					break;
				case '\r':
					out += "\\r";
					break;
				case '\\':
					out += "\\\\";
					break;
				default:
					out += c;
				}
			}
			return out;
		}

		std::string Dump()
		{
			const auto path = DevChannel::DevFile("gearclass.tsv");
			if (path.empty()) {
				return "error: no documents folder";
			}
			std::ofstream file{ path, std::ios::trunc };
			if (!file) {
				return std::format("error: could not open {}", path.string());
			}
			file << "file\ttype\tkey\tformid\tkind\ttraits\tslots\tweaponType\tname\n";
			std::size_t rows = 0;
			const auto  write = [&](auto& a_forms) {
				for (const auto form : a_forms) {
					if (!form) {
						continue;
					}
					const auto c = Of(form);
					const auto source = form->GetFile(0);
					file << Field(source ? source->GetFilename() : std::string_view{ "runtime" }) << '\t' << GearClass::Name(c.type) << '\t' << Field(KeyOf(*form)) << '\t'
						 << std::format("{:08X}", form->GetFormID()) << '\t' << GearClass::Name(c.kind) << '\t' << GearClass::TraitNames(c.traits) << '\t'
						 << GearClass::SlotNames(c.bipedSlots) << '\t' << static_cast<int>(c.weaponType) << '\t' << Field(RE::TESFullName::GetFullName(*form)) << '\n';
					++rows;
				}
			};
			const auto data = RE::TESDataHandler::GetSingleton();
			if (!data) {
				return "error: no data handler";
			}
			write(data->GetFormArray<RE::TESObjectARMO>());
			write(data->GetFormArray<RE::TESObjectWEAP>());
			write(data->GetFormArray<RE::TESAmmo>());
			write(data->GetFormArray<RE::TESObjectMISC>());
			write(data->GetFormArray<RE::AlchemyItem>());
			file.flush();
			if (!file) {
				return std::format("error: writing {} failed after {} rows", path.string(), rows);
			}
			return std::format("{} rows -> {}", rows, path.string());
		}
	}

	std::string Command(std::string_view a_args)
	{
		while (!a_args.empty() && a_args.front() == ' ') {
			a_args.remove_prefix(1);
		}
		while (!a_args.empty() && a_args.back() == ' ') {
			a_args.remove_suffix(1);
		}
		if (a_args == "dump") {
			return Dump();
		}
		if (a_args.starts_with("0x") || a_args.starts_with("0X")) {
			a_args.remove_prefix(2);
		}
		std::uint32_t id = 0;
		const auto [ptr, ec] = std::from_chars(a_args.data(), a_args.data() + a_args.size(), id, 16);
		if (a_args.empty() || ec != std::errc{} || ptr != a_args.data() + a_args.size()) {
			return "error: usage: gearclass <formid> | gearclass dump";
		}
		const auto form = RE::TESForm::GetFormByID(id);
		if (!form) {
			return std::format("error: no form {:08X}", id);
		}
		const auto facts = Read(form);
		return std::format("{}; {}", Describe(*form, GearClass::Classify(facts)), Facts(facts));
	}
}
