#include "game/ItemRollHook.h"

#include "Config.h"
#include "game/ItemRoll.h"
#include "game/RollHook.h"
#include "game/HookChain.h"
#include "game/WorldClock.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <format>
#include <span>

namespace ItemRollHook
{
	namespace
	{
		// 1.11.240, by Address Library ID: each site is a call (E8 rel32) in the function with that ID, at that offset, to the
		// group's target, checked before anything is written (docs/SHARED-ROLLS.md, "Leveled items", names each target).
		struct Site
		{
			std::uint64_t id;
			std::size_t   offset;
		};

		// generate_canonical<float> of the engine's one Mersenne twister (+165B6A0), as its float wrappers call it: RandomUInt(n)
		// (+165B2B0), the float range (+165B380) and six more. The integer ones (2267949, 2267951) use another generator the
		// list code never reads; the seeding at +165B160 (2267947) is left alone.
		constexpr REL::ID                 CANONICAL{ 2267959 };
		constexpr std::array<Site, 8>     RNG_SITES{ { { 2267948, 0x29 }, { 2267950, 0x33 }, { 2267952, 0x22 }, { 2267953, 0x2A }, { 2267954, 0x18 }, { 2267956, 0x18 },
            { 2267957, 0x18 }, { 2267958, 0x18 } } };
		// A reference's inventory made or reset from its base's container (+504D80: its first stock as its cell loads, ResetInventory
		// and a cell's respawn, a vendor's restock, the leveled actor resolver's call): (ref, bool).
		constexpr REL::ID                 INIT_INVENTORY{ 2200961 };
		constexpr std::array<Site, 9>     INIT_SITES{ { { 2190664, 0x2B11 }, { 2192301, 0x931 }, { 2192301, 0xA13 }, { 2192884, 0x70E }, { 2200352, 0x3FA }, { 2200618, 0x4C8 },
            { 2201152, 0x1B2 }, { 2205589, 0xA4 }, { 2251647, 0x7F } } };
		// Its leveled entries resolved (+5045B0): (ref).
		constexpr REL::ID                 LEVELED_ENTRIES{ 2200959 };
		constexpr std::array<Site, 5>     ENTRY_SITES{ { { 2200878, 0x8E }, { 2200961, 0x25A }, { 2204800, 0x190 }, { 2219442, 0x46F }, { 2219636, 0x66 } } };
		// An NPC's outfit put on (+989D90, also its re-roll when the engine puts it on again): (actor, bool, bool).
		constexpr REL::ID                 OUTFIT{ 2219442 };
		constexpr std::array<Site, 8>     OUTFIT_SITES{ { { 2200961, 0x304 }, { 2210555, 0x2F8 }, { 2211321, 0x3E3 }, { 2229723, 0x115 }, { 2230072, 0x1265 },
            { 2233251, 0x3FD }, { 2235285, 0x1D5 }, { 2251668, 0x100 } } };
		// An NPC's death items (+CBF220): (TESLevItem*, actor); from Actor::AddDeathItems (+C59D90) and its visitor.
		constexpr REL::ID                 DEATH_ITEMS{ 2230799 };
		constexpr std::array<Site, 2>     DEATH_SITES{ { { 2229588, 0x4B }, { 2230720, 0x18 } } };
		// TESLeveledList::CalculateCurrentFormList (+317630), where the four paths above read a list: (list, level, count, out,
		// allBelow, clamp, filter, name). Its calls of itself (a list in a list) are inside it and stay as they are.
		constexpr REL::ID                 CALCULATE_LIST{ 2193259 };
		constexpr std::array<Site, 5>     LIST_SITES{ { { 2200959, 0x37B }, { 2201013, 0xC8 }, { 2201330, 0x9B }, { 2219486, 0xE6 }, { 2230799, 0xA9 } } };
		// The level those lists are read at: TESObjectREFR's calc level (+562AA0: its zone's level for the player, (ref, bool
		// variance)) for a container and an outfit, TESActorBaseData::GetLevel (+30A7E0) for an NPC's inventory and death items.
		constexpr REL::ID                 CALC_LEVEL{ 2202630 };
		constexpr std::array<Site, 2>     CALC_LEVEL_SITES{ { { 2200959, 0x53 }, { 2219486, 0x72 } } };
		constexpr REL::ID                 NPC_LEVEL{ 2192891 };
		constexpr std::array<Site, 2>     NPC_LEVEL_SITES{ { { 2200959, 0x47 }, { 2230799, 0x81 } } };
		// Actor::GetLevel (+C633E0) on the player, which the list code reads beside the level it is given: in the pick-one helper
		// (+319310, ID 2193273, at +31939B) it caps the list's level at the player's (its 10th argument set, its 9th not: all five
		// calls above pass it set) and feeds the epic loot reshape (+31A210); in CalculateCurrentFormList's use-all branch (at
		// +317960) it feeds that reshape too.
		constexpr REL::ID                 ACTOR_LEVEL{ 2229734 };
		constexpr std::array<Site, 1>     PICK_LEVEL_SITES{ { { 2193273, 0x8B } } };
		constexpr std::array<Site, 1>     USE_ALL_LEVEL_SITES{ { { 2193259, 0x330 } } };

		constexpr std::size_t HOOKS = 10;      // distinct hook functions, each one trampoline stub
		constexpr std::size_t CALL_STUB = 14;  // what a write_call<5> takes of the trampoline
		constexpr std::size_t LIST_IN_FORM = 0x68;  // TESLevItem's TESLeveledList
		constexpr std::uint32_t LOGGED_ROLLS = 16;  // a session's first seeded rolls, each logged
		constexpr auto        OWN_DAYS_AFTER = std::chrono::seconds{ 20 };  // with no host report by then, our clock is the session's

		using RngFn = float (*)(void*);
		using PassFn = std::uint64_t (*)(std::uint64_t, std::uint64_t, std::uint64_t, std::uint64_t);
		using ListFn = std::uint64_t (*)(RE::TESLeveledList*, std::uint64_t, std::uint64_t, std::uint64_t, std::uint64_t, std::uint64_t, std::uint64_t, std::uint64_t);
		using CalcLevelFn = std::uint16_t (*)(RE::TESObjectREFR*, bool);
		using NpcLevelFn = std::uint16_t (*)(RE::TESActorBaseData*);
		using ActorLevelFn = std::uint16_t (*)(RE::Actor*);

		RngFn        originalRng = nullptr;
		PassFn       originalInit = nullptr;
		PassFn       originalEntries = nullptr;
		PassFn       originalOutfit = nullptr;
		PassFn       originalDeath = nullptr;
		ListFn       originalList = nullptr;
		CalcLevelFn  originalCalcLevel = nullptr;
		NpcLevelFn   originalNpcLevel = nullptr;
		ActorLevelFn originalPickLevel = nullptr;
		ActorLevelFn originalUseAllLevel = nullptr;

		std::atomic<bool>          installed{ false };
		std::atomic<std::uint32_t> epoch{ ItemRoll::NO_EPOCH };  // main thread writes, the rolling threads read
		std::atomic<std::uint32_t> seeded{ 0 }, draws{ 0 }, lists{ 0 }, levels{ 0 }, unseeded{ 0 }, noLevel{ 0 }, logBudget{ 0 };
		std::atomic<std::uint32_t> pickLevels{ 0 }, useAllLevels{ 0 };  // the player's level read as the session's, by site
		std::chrono::steady_clock::time_point inSessionSince{};  // main thread

		constinit thread_local ItemRoll::Context tl{};

		// A roll starts for a_ref on this thread: the context it runs under, or a disarmed one (the engine's own roll).
		ItemRoll::Context Decide(ItemRoll::Kind a_kind, RE::TESObjectREFR* a_ref)
		{
			if (!a_ref) {
				return {};
			}
			const auto id = a_ref->GetFormID();
			if (tl.armed && tl.kind == a_kind && tl.ref == id) {
				return tl;  // the same roll, one call in: it goes on (its lists keep their counts)
			}
			if (!Protocol::IsShareableRef(id)) {
				return {};  // made at run time in this game alone: no key every game shares
			}
			const auto session = RollHook::ForItems();
			const auto now = epoch.load(std::memory_order_relaxed);
			if (session.id == 0 || now == ItemRoll::NO_EPOCH) {
				return {};
			}
			// The session's level not come yet (a rule other than `own`): the engine's own roll, as the NPC picks.
			const auto level = ItemRoll::RollLevel(session.own, session.level);
			if (!level) {
				++noLevel;
				return {};
			}
			const auto key = RollHook::StableKeyOf(id);
			if (!key) {
				++unseeded;
				return {};
			}
			return ItemRoll::Context::Arm(a_kind, id, ItemRoll::SeedOf(session.id, *key, a_kind, now), now, *level);
		}

		// The context for one hooked call: armed for its holder (or disarmed), and what was before put back after.
		class Scope
		{
		public:
			Scope(ItemRoll::Kind a_kind, RE::TESObjectREFR* a_ref) :
				saved(tl)
			{
				tl = Decide(a_kind, a_ref);
				fresh = tl.armed && !(saved.armed && saved.kind == tl.kind && saved.ref == tl.ref);
			}

			~Scope()
			{
				if (fresh) {
					++seeded;
					draws += tl.draws;
					lists += tl.listsRead;
					levels += tl.levelsSet;
					if (logBudget.fetch_add(1, std::memory_order_relaxed) < LOGGED_ROLLS) {
						REX::INFO("ItemRollHook: {:08X}'s {} rolled with the session's dice (epoch {}, lists at {}: {} lists, {} draws, {} levels set)", tl.ref,
							ItemRoll::Name(tl.kind), tl.epoch, tl.level ? std::format("the session's level {}", tl.level) : std::string{ "our own level" }, tl.listsRead,
							tl.draws, tl.levelsSet);
					}
				} else if (tl.armed && saved.armed && saved.kind == tl.kind && saved.ref == tl.ref) {
					saved = tl;  // the same roll went on: what it drew counts for the rest of it
				}
				tl = saved;
			}

			Scope(const Scope&) = delete;
			Scope& operator=(const Scope&) = delete;

		private:
			ItemRoll::Context saved;
			bool              fresh = false;
		};

		float RngHook(void* a_generator)
		{
			if (tl.armed) {
				return tl.Draw();
			}
			return originalRng(a_generator);
		}

		std::uint64_t InitHook(std::uint64_t a_ref, std::uint64_t a_2, std::uint64_t a_3, std::uint64_t a_4)
		{
			Scope scope{ ItemRoll::Kind::kInventory, reinterpret_cast<RE::TESObjectREFR*>(a_ref) };
			return originalInit(a_ref, a_2, a_3, a_4);
		}

		std::uint64_t EntriesHook(std::uint64_t a_ref, std::uint64_t a_2, std::uint64_t a_3, std::uint64_t a_4)
		{
			Scope scope{ ItemRoll::Kind::kInventory, reinterpret_cast<RE::TESObjectREFR*>(a_ref) };
			return originalEntries(a_ref, a_2, a_3, a_4);
		}

		std::uint64_t OutfitHook(std::uint64_t a_actor, std::uint64_t a_2, std::uint64_t a_3, std::uint64_t a_4)
		{
			Scope scope{ ItemRoll::Kind::kOutfit, reinterpret_cast<RE::TESObjectREFR*>(a_actor) };
			return originalOutfit(a_actor, a_2, a_3, a_4);
		}

		std::uint64_t DeathHook(std::uint64_t a_list, std::uint64_t a_actor, std::uint64_t a_3, std::uint64_t a_4)
		{
			Scope scope{ ItemRoll::Kind::kDeath, reinterpret_cast<RE::TESObjectREFR*>(a_actor) };
			return originalDeath(a_list, a_actor, a_3, a_4);
		}

		// The list's key (0 for one made at run time, or none we can name): its own seed within the roll.
		std::uint64_t ListKey(RE::TESLeveledList* a_list)
		{
			const auto form = reinterpret_cast<RE::TESForm*>(reinterpret_cast<std::uintptr_t>(a_list) - LIST_IN_FORM);
			if (form->GetFormType() != RE::ENUM_FORM_ID::kLVLI) {
				return 0;
			}
			return RollHook::StableKeyOf(form->GetFormID()).value_or(0);
		}

		std::uint64_t ListHook(RE::TESLeveledList* a_list, std::uint64_t a_level, std::uint64_t a_count, std::uint64_t a_out, std::uint64_t a_allBelow, std::uint64_t a_clamp,
			std::uint64_t a_filter, std::uint64_t a_name)
		{
			if (!tl.armed || !a_list) {
				return originalList(a_list, a_level, a_count, a_out, a_allBelow, a_clamp, a_filter, a_name);
			}
			const auto key = ListKey(a_list);
			const auto ordinal = tl.BeginList(key);
			const auto out = originalList(a_list, a_level, a_count, a_out, a_allBelow, a_clamp, a_filter, a_name);
			tl.EndList(key, ordinal);
			return out;
		}

		std::uint16_t CalcLevelHook(RE::TESObjectREFR* a_ref, bool a_variance)
		{
			if (tl.armed && tl.level != 0) {
				if (const auto level = RollHook::ZoneListLevel(a_ref, tl.level)) {
					++tl.levelsSet;
					return *level;
				}
			}
			return originalCalcLevel(a_ref, a_variance);
		}

		std::uint16_t NpcLevelHook(RE::TESActorBaseData* a_data)
		{
			if (tl.armed && tl.level != 0 && a_data) {
				const auto& data = a_data->actorData;
				if (data.actorBaseFlags.all(RE::ACTOR_BASE_DATA::Flag::kPCLevelMult)) {
					++tl.levelsSet;
					return SharedRoll::NpcLevel(tl.level, data.level, data.calcLevelMin, data.calcLevelMax);
				}
			}
			return originalNpcLevel(a_data);
		}

		// The player's own level, read inside a list (its cap and its epic loot): the session's while a roll at it runs.
		std::uint16_t PickLevelHook(RE::Actor* a_player)
		{
			if (const auto level = tl.PlayerLevel()) {
				++pickLevels;
				return *level;
			}
			return originalPickLevel(a_player);
		}

		std::uint16_t UseAllLevelHook(RE::Actor* a_player)
		{
			if (const auto level = tl.PlayerLevel()) {
				++useAllLevels;
				return *level;
			}
			return originalUseAllLevel(a_player);
		}

		// Every site of a group, where each calls a_target as 1.11.240 does, or each calls one other plugin's hook of it (the
		// group shares one original, which ours then calls). Nothing if one doesn't.
		template <std::size_t N>
		std::optional<std::array<std::uintptr_t, N>> Sites(const std::array<Site, N>& a_sites, const REL::ID& a_target, const char* a_what)
		{
			std::array<std::uintptr_t, N>   out{};
			std::array<HookChain::Found, N> found{};
			for (std::size_t i = 0; i < N; ++i) {
				out[i] = HookChain::Site(a_sites[i].id, a_sites[i].offset, a_target.address());
				found[i] = HookChain::AtCall(out[i], a_target.address());
				if (!found[i].Chains() || found[i].function != found[0].function) {
					REX::WARN("ItemRollHook: {} call {} ({}+{:X}) is not 1.11.240's (another plugin's patch?); every game rolls its own leveled items", a_what, i, a_sites[i].id,
						a_sites[i].offset);
					return std::nullopt;
				}
			}
			for (std::size_t i = 0; i < N; ++i) {
				HookChain::Note(found[i], std::format("ItemRollHook: {} call {}", a_what, i));
			}
			return out;
		}

		template <class F, std::size_t N>
		F Write(const std::array<std::uintptr_t, N>& a_sites, F a_hook)
		{
			auto&          trampoline = REL::GetTrampoline();
			std::uintptr_t original = 0;
			for (const auto site : a_sites) {
				original = trampoline.write_call<5>(site, a_hook);
			}
			return reinterpret_cast<F>(original);
		}
	}

	void Install()
	{
		if (installed) {
			return;
		}
		if (!Config::Get().sharedRolls) {
			REX::INFO("ItemRollHook: off (bSharedRolls = false): every game rolls its own leveled items");
			return;
		}
		// All or nothing: a roll seeded in one path and the engine's in the next would be no use.
		const auto rng = Sites(RNG_SITES, CANONICAL, "a random float's");
		const auto init = rng ? Sites(INIT_SITES, INIT_INVENTORY, "an inventory's start") : std::nullopt;
		const auto entries = init ? Sites(ENTRY_SITES, LEVELED_ENTRIES, "a container's leveled entries'") : std::nullopt;
		const auto outfit = entries ? Sites(OUTFIT_SITES, OUTFIT, "an outfit's") : std::nullopt;
		const auto death = outfit ? Sites(DEATH_SITES, DEATH_ITEMS, "death items'") : std::nullopt;
		const auto list = death ? Sites(LIST_SITES, CALCULATE_LIST, "a leveled list's") : std::nullopt;
		const auto calcLevel = list ? Sites(CALC_LEVEL_SITES, CALC_LEVEL, "a reference's level's") : std::nullopt;
		const auto npcLevel = calcLevel ? Sites(NPC_LEVEL_SITES, NPC_LEVEL, "an NPC's level's") : std::nullopt;
		const auto pickLevel = npcLevel ? Sites(PICK_LEVEL_SITES, ACTOR_LEVEL, "a list pick's player level's") : std::nullopt;
		const auto useAllLevel = pickLevel ? Sites(USE_ALL_LEVEL_SITES, ACTOR_LEVEL, "a use-all list's player level's") : std::nullopt;
		if (!useAllLevel) {
			return;
		}
		auto& trampoline = REL::GetTrampoline();
		if (trampoline.free_size() < HOOKS * CALL_STUB) {
			REX::WARN("ItemRollHook: no room for its hooks ({} bytes free, {} needed); every game rolls its own leveled items", trampoline.free_size(), HOOKS * CALL_STUB);
			return;
		}
		originalRng = Write(*rng, &RngHook);
		originalInit = Write(*init, &InitHook);
		originalEntries = Write(*entries, &EntriesHook);
		originalOutfit = Write(*outfit, &OutfitHook);
		originalDeath = Write(*death, &DeathHook);
		originalList = Write(*list, &ListHook);
		originalCalcLevel = Write(*calcLevel, &CalcLevelHook);
		originalNpcLevel = Write(*npcLevel, &NpcLevelHook);
		originalPickLevel = Write(*pickLevel, &PickLevelHook);
		originalUseAllLevel = Write(*useAllLevel, &UseAllLevelHook);
		installed = true;
		REX::INFO("ItemRollHook: leveled items are rolled with the session's dice ({} calls hooked)",
			RNG_SITES.size() + INIT_SITES.size() + ENTRY_SITES.size() + OUTFIT_SITES.size() + DEATH_SITES.size() + LIST_SITES.size() + CALC_LEVEL_SITES.size() + NPC_LEVEL_SITES.size() +
				PICK_LEVEL_SITES.size() + USE_ALL_LEVEL_SITES.size());
	}

	void Frame(bool a_hosting)
	{
		const auto now = std::chrono::steady_clock::now();
		if (inSessionSince == std::chrono::steady_clock::time_point{}) {
			inSessionSince = now;
		}
		// The host's days; ours when we are its game (the server sends the clock's owner none), or when no report came in a
		// while (a dedicated server's longest-here player owns the clock). Before that, the engine's own rolls.
		auto days = WorldClock::HostDays();
		const bool host = days.has_value();
		if (!days && (a_hosting || now - inSessionSince >= OWN_DAYS_AFTER)) {
			days = WorldClock::OwnDays();
		}
		const auto next = days ? ItemRoll::EpochOf(*days) : ItemRoll::NO_EPOCH;
		const auto before = epoch.exchange(next, std::memory_order_relaxed);
		if (before != next && next != ItemRoll::NO_EPOCH && installed) {
			REX::INFO("ItemRollHook: respawn epoch {} (session day {:.3f}, {})", next, *days, host ? "the host's clock" : "our own clock");
		}
	}

	void Clear()
	{
		epoch = ItemRoll::NO_EPOCH;
		inSessionSince = {};
		logBudget = 0;
	}

	std::string Describe()
	{
		const auto now = epoch.load();
		return std::format(
			"itemRolls={} itemRollsSeeded={} itemDraws={} itemLists={} itemLevels={} itemPickLevels={} itemUseAllLevels={} itemRollsUnkeyed={} itemRollsNoLevel={} itemEpoch={}",
			installed ? "hooked" : (Config::Get().sharedRolls ? "unhooked" : "off"), seeded.load(), draws.load(), lists.load(), levels.load(), pickLevels.load(),
			useAllLevels.load(), unseeded.load(), noLevel.load(), now == ItemRoll::NO_EPOCH ? std::string{ "none" } : std::to_string(now));
	}
}
