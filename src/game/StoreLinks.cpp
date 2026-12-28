#include "game/StoreLinks.h"
#include "game/LinkedTargets.h"
#include "game/NpcSync.h"
#include "game/OpenMenus.h"
#include "game/Papyrus.h"
#include "game/Rolls.h"
#include "game/SaveGuard.h"
#include "game/Spawns.h"
#include "game/StoreLevel.h"
#include "game/StoryNatives.h"
#include "game/WorkshopSync.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <format>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace StoreLinks
{
	namespace
	{
		using Clock = std::chrono::steady_clock;

		constexpr std::uint32_t WORKSHOP_PARENT = 0x0002058E;  // the quest WorkshopParent
		constexpr auto          LOOK_EVERY = std::chrono::seconds(2);
		constexpr auto          AFTER_SAVE = std::chrono::seconds(3);  // the links stay off while the save is written
		constexpr auto          ASK_EVERY = std::chrono::seconds(10);
		constexpr int           ASKS = 3;
		constexpr std::size_t   MAX_WANTS = 4096;

		// WorkshopScript.GetVendorContainersByType's arrays, by vendor type (its own order).
		constexpr std::array<std::string_view, 6> CHESTS{ "VendorContainersMisc", "VendorContainersArmor", "VendorContainersWeapons", "VendorContainersBar", "VendorContainersClinic",
			"VendorContainersClothing" };

		// What the workshop's own script holds: each level's keyword, and each vendor type's faction. The game's data: read once.
		struct Data
		{
			std::vector<RE::BGSKeyword*> levels;
			std::vector<std::uint32_t>   factions;
		};

		const Data* Script()
		{
			static Data data;
			if (!data.levels.empty()) {
				return &data;
			}
			const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(WORKSHOP_PARENT);
			const auto script = quest ? Papyrus::BoundObject(quest, "WorkshopParentScript", false, false) : nullptr;
			if (!script) {
				return nullptr;
			}
			const auto top = Papyrus::Variable(*script, "VendorTopLevel");
			const auto keywords = Papyrus::Variable(*script, "VendorContainerKeywords");
			const auto types = Papyrus::Variable(*script, "WorkshopVendorTypes");
			const auto list = keywords ? RE::TESForm::GetFormByID<RE::BGSListForm>(StoryNatives::FormOf(*keywords)) : nullptr;
			const auto count = top && top->is<std::int32_t>() ? RE::BSScript::get<std::int32_t>(*top) + 1 : 0;
			if (!list || count < 1 || static_cast<std::size_t>(count) > StoreLevel::MAX_CHESTS || !types || !types->is<RE::BSScript::Array>()) {
				return nullptr;
			}
			Data read;
			for (const auto form : list->arrayOfForms) {
				const auto keyword = form ? form->As<RE::BGSKeyword>() : nullptr;
				if (!keyword || read.levels.size() == static_cast<std::size_t>(count)) {
					break;  // past the levels come a special vendor's own two
				}
				read.levels.push_back(keyword);
			}
			if (const auto array = RE::BSScript::get<RE::BSScript::Array>(*types)) {
				for (const auto& element : *array) {
					const auto row = element.is<RE::BSScript::Struct>() ? RE::BSScript::get<RE::BSScript::Struct>(element) : nullptr;
					const auto faction = row ? Papyrus::Field(*row, "VendorFaction") : nullptr;
					read.factions.push_back(faction ? StoryNatives::FormOf(*faction) : 0u);
				}
			}
			if (read.levels.size() != static_cast<std::size_t>(count) || read.factions.empty()) {
				return nullptr;
			}
			data = std::move(read);
			return &data;
		}

		// The vendor type whose faction it is, if one of those with chests.
		std::optional<std::size_t> TypeOf(std::uint32_t a_faction)
		{
			const auto data = a_faction != 0 ? Script() : nullptr;
			if (!data) {
				return std::nullopt;
			}
			const auto at = static_cast<std::size_t>(std::ranges::find(data->factions, a_faction) - data->factions.begin());
			return at < data->factions.size() && at < CHESTS.size() ? std::optional{ at } : std::nullopt;
		}

		struct Want
		{
			std::uint32_t faction = 0;
			std::size_t   count = 0;
		};
		std::unordered_map<std::uint32_t, Want> wants;  // by session id

		// What we linked each NPC to (by its id here), level by level: chests of ours. session: whose word it was.
		struct Given
		{
			std::uint32_t              session = 0;
			std::vector<std::uint32_t> chests;
		};
		std::unordered_map<std::uint32_t, Given> given;

		struct Ask
		{
			int               count = 0;
			Clock::time_point last{};
		};
		std::unordered_map<std::uint64_t, Ask> asks;  // a workbench and a vendor type: its chests asked for
		Clock::time_point                      nextLook{};

		std::vector<std::uint32_t> LinksOf(const RE::Actor& a_actor, const Data& a_data)
		{
			std::vector<std::uint32_t> out;
			for (const auto keyword : a_data.levels) {
				out.push_back(LinkedTargets::IdUnder(a_actor, keyword->GetFormID()));
			}
			return out;
		}

		// Our own settlement's chests of that type, by level: none while it has none, and then its script is asked to make them,
		// as it does for a store of our own.
		std::vector<std::uint32_t> ChestsOf(RE::TESObjectREFR& a_bench, std::size_t a_type, Clock::time_point a_now)
		{
			std::vector<std::uint32_t> out;
			const auto                 script = Papyrus::BoundObject(&a_bench, "WorkshopScript", false, false);
			if (!script) {
				return out;
			}
			if (const auto chests = Papyrus::Variable(*script, CHESTS[a_type]); chests && chests->is<RE::BSScript::Array>()) {
				if (const auto array = RE::BSScript::get<RE::BSScript::Array>(*chests)) {
					for (const auto& element : *array) {
						out.push_back(StoryNatives::FormOf(element));
					}
				}
			}
			if (out.empty()) {
				auto& ask = asks[(static_cast<std::uint64_t>(a_bench.GetFormID()) << 32) | a_type];
				if (ask.count < ASKS && (ask.count == 0 || a_now - ask.last >= ASK_EVERY)) {
					++ask.count;
					ask.last = a_now;
					Papyrus::CallMethod(&a_bench, "WorkshopScript", "GetVendorContainersByType", false, static_cast<std::int32_t>(a_type));
				}
			}
			return out;
		}

		// Makes the changes, and keeps which links are ours.
		void Make(RE::Actor& a_actor, std::uint32_t a_session, const Data& a_data, const std::vector<StoreLevel::Change>& a_changes)
		{
			const auto id = a_actor.GetFormID();
			for (const auto& change : a_changes) {
				const auto chest = change.chest != 0 ? SaveGuard::LookUp<RE::TESObjectREFR>(change.chest) : nullptr;
				if (change.chest != 0 && !chest) {
					continue;  // not in memory: looked at again
				}
				a_actor.SetLinkedRef(chest, a_data.levels[change.level]);
				auto& ours = given[id];
				ours.session = a_session;
				ours.chests.resize((std::max)(ours.chests.size(), change.level + 1));
				ours.chests[change.level] = change.chest;
			}
			if (const auto it = given.find(id); it != given.end() && std::ranges::all_of(it->second.chests, [](std::uint32_t a_chest) { return a_chest == 0; })) {
				given.erase(it);
			}
		}

		void TakeAllOff()
		{
			std::vector<std::uint32_t> ids;
			for (const auto& [id, ours] : given) {
				ids.push_back(id);
			}
			for (const auto id : ids) {
				TakeOff(SaveGuard::LookUp<RE::Actor>(id));
			}
			given.clear();
		}

		// The NPC's store is what the others' word put it in, not our own scripts: a spawn's copy, or a plugin's NPC we put in it.
		bool TheirStore(RE::Actor& a_actor, std::uint32_t a_faction)
		{
			return Spawns::CopyIdOf(a_actor.GetFormID()) != 0 || Rolls::GaveVendor(&a_actor, a_faction);
		}

		void Look(std::uint32_t a_session, const Data& a_data, Clock::time_point a_now)
		{
			const auto local = NpcSync::LocalRef(a_session);
			const RE::NiPointer<RE::Actor> actor{ local != 0 ? SaveGuard::LookUp<RE::Actor>(local) : nullptr };
			if (!actor) {
				return;
			}
			// Only one that stands here is linked: linked, a copy would stay in memory when its cell goes.
			const bool here = actor->Get3D() && !actor->IsDeleted() && !actor->IsDisabled() && !actor->IsDead(false);
			const auto it = wants.find(a_session);
			const auto type = it != wants.end() && here && TheirStore(*actor, it->second.faction) ? TypeOf(it->second.faction) : std::nullopt;
			const auto count = type ? it->second.count : 0;
			const auto had = given.find(local);
			if (count == 0 && had == given.end()) {
				return;
			}
			std::vector<std::uint32_t> chests;
			if (count != 0) {
				const auto bench = WorkshopSync::BenchOfSettler(*actor, a_session);
				chests = bench ? ChestsOf(*bench, *type, a_now) : chests;
				if (chests.empty() && had == given.end()) {
					return;
				}
			}
			const auto changes = StoreLevel::Changes(LinksOf(*actor, a_data), had != given.end() ? had->second.chests : std::vector<std::uint32_t>{}, chests, count);
			if (changes.empty()) {
				return;
			}
			Make(*actor, a_session, a_data, changes);
			REX::INFO("StoreLinks: {:08X} sells from {} of our settlement's chests now (its owner's game: {})", local, StoreLevel::Linked(LinksOf(*actor, a_data)), count);
		}
	}

	bool IsStore(std::uint32_t a_faction)
	{
		return TypeOf(a_faction).has_value();
	}

	std::size_t OwnCount(RE::Actor* a_actor)
	{
		const auto data = a_actor && !given.contains(a_actor->GetFormID()) ? Script() : nullptr;
		return data ? StoreLevel::Linked(LinksOf(*a_actor, *data)) : 0;
	}

	void Learn(const Protocol::NpcIdentity& a_identity)
	{
		const bool vendor = a_identity.mask == 0 && (a_identity.flags & Protocol::NpcIdentity::kVendorFactions) != 0;
		if (!vendor && (a_identity.flags & Protocol::NpcIdentity::kFactions) == 0) {
			return;
		}
		for (const auto& entry : a_identity.factions) {
			const auto count = vendor ? StoreLevel::Sane(a_identity.level) : StoreLevel::CountOf(entry.rank);
			if (count != 0 && IsStore(entry.faction) && (wants.contains(a_identity.refId) || wants.size() < MAX_WANTS)) {
				wants[a_identity.refId] = { entry.faction, count };
				return;
			}
		}
		wants.erase(a_identity.refId);
	}

	void Forget(std::uint32_t a_sessionId)
	{
		wants.erase(a_sessionId);
	}

	void Update()
	{
		const auto now = Clock::now();
		if (now < nextLook || (wants.empty() && given.empty())) {
			return;
		}
		nextLook = now + LOOK_EVERY;
		const auto data = Script();
		if (!data || OpenMenus::AnyOpen({ OpenMenus::Menu::kBarter })) {
			return;  // never under an open barter
		}
		std::vector<std::uint32_t> sessions;
		for (const auto& [session, want] : wants) {
			sessions.push_back(session);
		}
		for (const auto& [id, ours] : given) {
			if (!wants.contains(ours.session)) {
				sessions.push_back(ours.session);
			}
		}
		for (const auto session : sessions) {
			Look(session, *data, now);
		}
	}

	void TakeOff(RE::Actor* a_actor)
	{
		const auto it = a_actor ? given.find(a_actor->GetFormID()) : given.end();
		const auto data = it != given.end() ? Script() : nullptr;
		if (!data) {
			return;
		}
		const auto changes = StoreLevel::Changes(LinksOf(*a_actor, *data), it->second.chests, {}, 0);
		Make(*a_actor, it->second.session, *data, changes);
		given.erase(a_actor->GetFormID());
	}

	void BeforeSave()
	{
		if (!given.empty()) {
			TakeAllOff();
			nextLook = Clock::now() + AFTER_SAVE;
		}
	}

	void OnGameLoaded()
	{
		given.clear();
		asks.clear();
	}

	void Reset()
	{
		TakeAllOff();
		wants.clear();
		asks.clear();
	}

	std::string Describe(RE::Actor* a_actor)
	{
		const auto data = a_actor ? Script() : nullptr;
		if (!data) {
			return "links=?";
		}
		std::string out = "links=";
		const auto  links = LinksOf(*a_actor, *data);
		for (std::size_t i = 0; i < links.size(); ++i) {
			const auto  chest = links[i] != 0 ? SaveGuard::LookUp<RE::TESObjectREFR>(links[i]) : nullptr;
			std::size_t stacks = 0;
			if (chest && chest->inventoryList) {
				RE::BSAutoReadLock l{ chest->inventoryList->rwLock };
				stacks = chest->inventoryList->data.size();
			}
			out += std::format("{}{:08X}(stacks {})", i ? "," : "", links[i], stacks);
		}
		return out + std::format(" linksOurs={}", given.contains(a_actor->GetFormID()));
	}
}
