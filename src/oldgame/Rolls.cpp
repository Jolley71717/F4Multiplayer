#include "oldgame/Rolls.h"

#include "Protocol.h"
#include "game/LeveledEntries.h"
#include "oldgame/Enemies.h"
#include "oldgame/Engine.h"
#include "oldgame/RollRules.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <excpt.h>
#include <intrin.h>
#include <utility>

namespace OldGame::Rolls
{
	namespace
	{
		using namespace std::chrono_literals;
		using Clock = OldGameRules::Clock;

		// The old game's offsets and addresses, each read beside the current one's (docs/OLDGEN.md, "The same enemy").
		constexpr REL::ID     RESOLVE{ 382446, 2192884, 2192884 };       // the leveled actor's resolver (+148C40): (TESActorBaseData* original, TESObjectREFR*, bool)
		constexpr std::size_t RESOLVED_CALL = 0xCE;                      // its call of IS_RESOLVED, which ends it at once on true (+148D0E)
		constexpr std::size_t BUILD_CALL = 0x52B;                        // its call of BUILD (+14916B)
		constexpr REL::ID     IS_RESOLVED{ 544297, 2202656, 2202656 };   // whether the reference has its roll (+4801C0)
		constexpr REL::ID     BUILD{ 472572, 2192884, 2192884 };         // the NPC made of the 13 templates (+149340), written out in the current game's resolver
		constexpr REL::ID     REF_ZONE{ 1413642, 2202627, 2202627 };     // TESObjectREFR::GetEncounterZone (+47F420)
		constexpr REL::ID     EXTRA_ZONE{ 1520699, 2190356, 2190356 };   // the extra data's zone, or none (+901C0)
		constexpr REL::ID     CELL_ZONE{ 710612, 2200243, 2200243 };     // the cell's own zone (+3B3420)
		constexpr REL::ID     NO_ZONE{ 1254572, 4798032, 4798032 };      // the zone that stands for none (+59D6470)
		constexpr REL::ID     ZONE_LEVEL{ 917456, 2199472, 2199472 };    // a zone's level for the player (+372D70)
		constexpr std::size_t ZONE_SCALE = 0x4A;                         // its multiplication by the scale (+372DBA)
		constexpr REL::ID     MODIFIER{ 1578631, 2190331, 2190331 };     // ExtraDataList::GetLevCreaModifier (+8F5D0)
		constexpr REL::ID     DIFFICULTY{ 922962, 2233056, 2233056 };    // 0 to 6 (+EB06B0)
		constexpr REL::ID     LEGENDARY{ 746800, 2209078, 2209078 };     // the difficulty's legendary multipliers (+664D10)
		constexpr REL::ID     GET_LEVEL{ 661617, 2229734, 2229734 };     // Actor::GetLevel (+D79E90)

		constexpr std::size_t   ZONE_MIN = 0x31, ZONE_FLAGS = 0x32, ZONE_MAX = 0x33;
		constexpr std::uint8_t  ZONE_MATCH_BELOW_MIN = 1 << 1;
		constexpr std::uint32_t EACH_SLOT = 1u << 9;  // the base data's flags: each slot rolls its list on its own
		constexpr std::uint32_t DELETED = 1u << 5;    // a form's flags
		constexpr std::size_t   TRAMPOLINE = 64;      // two stubs of 14 bytes

		constexpr auto          REPORT_EVERY = 100ms;  // one enemy's roll at a time, as the server drops a flood
		constexpr auto          STATUS_EVERY = 1s;
		constexpr std::uint32_t LINES = 40;

		using IsResolvedFn = bool (*)(RE::TESObjectREFR*);
		using BuildFn = RE::TESNPC* (*)(RE::TESNPC*, RE::TESForm**);

		IsResolvedFn   originalIsResolved = nullptr;
		BuildFn        originalBuild = nullptr;
		std::uintptr_t zoneScale = 0;

		std::atomic<bool>          enabled{ false };
		std::atomic<std::uint32_t> built{ 0 }, passed{ 0 };
		RollRules::Book            book;

		// Main thread.
		std::vector<std::vector<std::uint8_t>> out;
		Clock::time_point                      nextReport{};
		Clock::time_point                      nextStatus{};
		std::uint32_t                          reports = 0;
		Protocol::SessionWorld                 world;

		// A roll with its NPCs found here.
		struct Forced
		{
			RollRules::Roll                                       roll;
			std::array<RE::TESForm*, Protocol::IDENTITY_TEMPLATES> forms{};
		};
		constinit thread_local RollRules::Frames<Forced> frames;

		// An access violation alone is caught, as on the current game (game/RollHook.cpp). It says that something here is not as it was read.
		int OnlyAccessViolations(unsigned long a_code)
		{
			return a_code == 0xC0000005 ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH;
		}

		template <class Work>
		bool Guarded(Work& a_work)
		{
			__try {
				a_work();
				return true;
			} __except (OnlyAccessViolations(GetExceptionCode())) {
				return false;
			}
		}

		void Fault(std::string_view a_where)
		{
			if (enabled.exchange(false)) {
				REX::ERROR("Old game: rolls: reading {} failed, so leveled enemies are each game's own from now on", a_where);
			}
		}

		// ---- reading the game ----

		void ReadPlace(RE::TESObjectREFR& a_ref, RollRules::Place& a_out)
		{
			static Runtime::Relocation<void* (*)(RE::TESObjectREFR*)>                       zoneOf{ REF_ZONE };
			static Runtime::Relocation<void* (*)(RE::ExtraDataList*)>                       extraZoneOf{ EXTRA_ZONE };
			static Runtime::Relocation<void* (*)(RE::TESObjectCELL*)>                       cellZoneOf{ CELL_ZONE };
			static Runtime::Relocation<void**>                                              noZone{ NO_ZONE };
			static Runtime::Relocation<void (*)(RE::ExtraDataList*, float*, std::int32_t*)> modifierOf{ MODIFIER };
			static Runtime::Relocation<std::int32_t (*)()>                                  difficulty{ DIFFICULTY };
			static Runtime::Relocation<void (*)(std::int32_t, float*, float*)>              legendary{ LEGENDARY };

			const auto extra = a_ref.extraList.get();
			const auto own = static_cast<const std::uint8_t*>(extra ? extraZoneOf(extra) : nullptr);
			const auto cell = own ? nullptr : a_ref.parentCell;
			const auto cells = static_cast<const std::uint8_t*>(cell && cell->extraList ? cellZoneOf(cell) : nullptr);
			const auto engine = static_cast<const std::uint8_t*>(zoneOf(&a_ref));
			if (const auto zone = SharedRoll::ChooseZone(own, cells, engine, static_cast<const std::uint8_t*>(*noZone)).zone) {
				a_out.zone = SharedRoll::Zone{ zone[ZONE_MIN], zone[ZONE_MAX], (zone[ZONE_FLAGS] & ZONE_MATCH_BELOW_MIN) != 0, *reinterpret_cast<const float*>(zoneScale) };
			}
			if (extra) {
				modifierOf(extra, &a_out.modifier, &a_out.allBelow);
			}
			float count = 1.0f;
			legendary(difficulty(), &a_out.legendaryMult, &count);
			const auto life = a_ref.GetFormType() == RE::ENUM_FORM_ID::kACHR ? static_cast<std::int32_t>(static_cast<const RE::ActorState&>(static_cast<const RE::Actor&>(a_ref)).lifeState) : 0;
			a_out.mayBeLegendary = !EnemyRules::Dead(life) && (a_ref.formFlags & DELETED) == 0;
		}

		std::uint32_t IdOf(const RE::TESForm* a_form)
		{
			return a_form ? a_form->GetFormID() : 0;
		}

		// SharedRoll's view of a form. A list's entries added by scripts are left to it as the engine's own roll leaves them (+15BDB0
		// walks the entries at +18 alone, as many as +29 says).
		std::optional<SharedRoll::Form> Look(std::uint32_t a_id)
		{
			const auto form = Engine::FormById(a_id);
			if (!form) {
				return std::nullopt;
			}
			SharedRoll::Form look;
			if (form->GetFormType() == RE::ENUM_FORM_ID::kNPC_) {
				const auto& npc = static_cast<const RE::TESNPC&>(*form);
				look.kind = SharedRoll::Form::Kind::kNpc;
				look.useFlags = npc.actorData.templateUseFlags.underlying();
				look.baseTemplate = IdOf(npc.baseTemplateForm);
				if (npc.templateForms) {
					for (std::size_t i = 0; i < look.slotTemplates.size(); ++i) {
						look.slotTemplates[i] = IdOf(npc.templateForms[i]);
					}
				}
				look.legendTemplate = IdOf(npc.legendTemplate);
				look.legendChance = npc.legendChance ? npc.legendChance->value : 0.0f;
				look.eachSlot = (npc.actorData.actorBaseFlags.underlying() & EACH_SLOT) != 0;
			} else if (form->GetFormType() == RE::ENUM_FORM_ID::kLVLN) {
				const auto& list = static_cast<const RE::TESLevCharacter&>(*form);
				look.kind = SharedRoll::Form::Kind::kList;
				look.listFlags = list.llFlags.any(RE::TESLeveledList::Flag::kCalculateFromAllLevels) ? SharedRoll::ALL_LEVELS : std::uint8_t{ 0 };
				LeveledEntries::Each(list.leveledLists, list.baseListCount, [&](const auto& a_entry) { look.entries.push_back({ IdOf(a_entry.form), a_entry.level }); });
			}
			return look;
		}

		// The roll's NPCs, all of them here, or it can't be made whole.
		bool Find(Forced& a_roll)
		{
			for (std::size_t i = 0; i < a_roll.forms.size(); ++i) {
				a_roll.forms[i] = nullptr;
				if ((a_roll.roll.mask & (1u << i)) == 0) {
					continue;
				}
				const auto form = a_roll.roll.templates[i] != 0 ? Engine::FormById(a_roll.roll.templates[i]) : nullptr;
				if (!form || form->GetFormType() != RE::ENUM_FORM_ID::kNPC_) {
					return false;
				}
				a_roll.forms[i] = form;
			}
			return a_roll.roll.mask != 0;
		}

		// What a_ref is to be built as, or none for the game's own roll.
		std::optional<Forced> Decide(RE::TESObjectREFR& a_ref)
		{
			RollRules::Place place;
			auto             who = [&] {
				place.ref = a_ref.GetFormID();
				place.base = IdOf(a_ref.data.objectReference);
			};
			if (!Guarded(who)) {
				Fault("an enemy about to be rolled");
				return std::nullopt;
			}
			if (place.base == 0 || !RollRules::Shared(place.ref)) {
				return std::nullopt;
			}
			Forced forced;
			if (const auto known = book.Known(place.ref, place.base)) {
				forced.roll = *known;
			} else {
				const auto terms = book.TermsFor(place.ref);
				if (!terms) {
					return std::nullopt;
				}
				SharedRoll::Result result;
				auto               pick = [&] {
					ReadPlace(a_ref, place);
					const auto args = RollRules::ArgsFor(place, *terms);
					result = SharedRoll::Pick(place.base, args.levels, args.seed, args.legendaryMult, Look);
				};
				if (!Guarded(pick)) {
					Fault("a leveled enemy's zone or lists");
					return std::nullopt;
				}
				if (!result.picked) {
					if (OldGameRules::Loggable(++passed, LINES)) {
						REX::INFO("Old game: rolls: {:08X} (placed as {:08X}) is left to this game's own dice, because of {}", place.ref, place.base, SharedRoll::Name(result.miss));
					}
					return std::nullopt;
				}
				forced.roll = RollRules::FromPick(place, *terms, *result.picked);
			}
			bool whole = false;
			auto find = [&] { whole = Find(forced); };
			if (!Guarded(find)) {
				Fault("a roll's NPCs");
				return std::nullopt;
			}
			if (!whole) {
				if (OldGameRules::Loggable(++passed, LINES)) {
					REX::INFO("Old game: rolls: {:08X} (placed as {:08X}) is left to this game's own dice, because its roll names an NPC that is not here", place.ref, place.base);
				}
				return std::nullopt;
			}
			return forced;
		}

		// ---- the two calls in the resolver ----

		bool IsResolvedHook(RE::TESObjectREFR* a_ref)
		{
			const auto frame = reinterpret_cast<std::uintptr_t>(_AddressOfReturnAddress());
			const bool resolved = originalIsResolved(a_ref);
			frames.Enter(frame);
			if (resolved || !a_ref || !enabled.load(std::memory_order_relaxed)) {
				return resolved;
			}
			try {
				if (const auto forced = Decide(*a_ref)) {
					frames.Keep(frame, *forced);
				}
			} catch (...) {
				Fault("a leveled enemy");
			}
			return resolved;
		}

		RE::TESNPC* BuildHook(RE::TESNPC* a_original, RE::TESForm** a_templates)
		{
			const auto forced = frames.Take(reinterpret_cast<std::uintptr_t>(_AddressOfReturnAddress()));
			if (!forced || !a_original || !a_templates || a_original->GetFormID() != forced->roll.base) {
				return originalBuild(a_original, a_templates);
			}
			// The resolver's own array, which it also keeps on the reference afterwards, as the save has it.
			std::memcpy(a_templates, forced->forms.data(), sizeof(forced->forms));
			const auto npc = originalBuild(a_original, a_templates);
			if (!npc) {
				return npc;
			}
			auto& data = npc->actorData;
			if (data.actorBaseFlags.all(RE::ACTOR_BASE_DATA::Flag::kPCLevelMult)) {
				if (const auto level = RollRules::LevelFor(forced->roll, data.level, data.calcLevelMin, data.calcLevelMax); level != 0) {
					data.actorBaseFlags.reset(RE::ACTOR_BASE_DATA::Flag::kPCLevelMult);
					data.level = level;
				}
			}
			if (const auto count = ++built; OldGameRules::Loggable(count, LINES)) {
				try {
					const auto& roll = forced->roll;
					REX::INFO("Old game: rolls: {:08X} (placed as {:08X}) is built as {}{}, roll {:08X}, level {} ({} so far)", roll.ref, roll.base, roll.told ? "the session has it" : "all games pick it",
						roll.legendary ? ", legendary" : "", RollRules::PrintOf(roll.templates), data.level, count);
				} catch (...) {
				}
			}
			return npc;
		}

		template <std::size_t N>
		std::array<std::uint8_t, N> BytesAt(std::uintptr_t a_at)
		{
			std::array<std::uint8_t, N> bytes{};
			std::memcpy(bytes.data(), reinterpret_cast<const void*>(a_at), N);
			return bytes;
		}

		// ---- what the session is told ----

		// One of ours as it was rolled. None for one that is no leveled enemy, whose base is a plugin's own.
		std::optional<Protocol::NpcIdentity> ReadRoll(const RE::Actor& a_actor)
		{
			const auto base = a_actor.data.objectReference;
			if (!base || Protocol::IsShareableRef(base->GetFormID()) || !a_actor.extraList) {
				return std::nullopt;
			}
			const auto rolled = a_actor.extraList->GetByType<RE::ExtraLeveledCreature>();
			if (!rolled || !Protocol::IsShareableRef(IdOf(rolled->originalBase))) {
				return std::nullopt;
			}
			static Runtime::Relocation<std::uint16_t (*)(const RE::Actor*)> levelOf{ GET_LEVEL };
			Protocol::NpcIdentity                                           ours;
			ours.refId = a_actor.GetFormID();
			ours.originalBase = IdOf(rolled->originalBase);
			ours.level = (std::min)(levelOf(&a_actor), Protocol::MAX_IDENTITY_LEVEL);
			for (std::size_t i = 0; i < ours.templates.size(); ++i) {
				if (const auto id = IdOf(rolled->templates[i]); id != 0) {
					ours.mask = static_cast<std::uint16_t>(ours.mask | (1u << i));
					ours.templates[i] = Protocol::IsShareableRef(id) ? id : 0;
				}
			}
			return ours;
		}

		void TellStatus()
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto values = RE::ActorValue::GetSingleton();
			if (!player || !values || !values->health) {
				return;
			}
			static Runtime::Relocation<std::uint16_t (*)(const RE::Actor*)>    levelOf{ GET_LEVEL };
			static Runtime::Relocation<std::int32_t (*)()>                     difficulty{ DIFFICULTY };
			static Runtime::Relocation<void (*)(std::int32_t, float*, float*)> legendary{ LEGENDARY };
			const auto                                                         hard = difficulty();
			float                                                              chance = 1.0f;
			float                                                              count = 1.0f;
			legendary(hard, &chance, &count);
			const auto& owner = static_cast<const RE::ActorValueOwner&>(*player);
			const float most = owner.GetPermanentActorValue(*values->health);
			const auto  level = levelOf(player);
			if (auto status = book.Status(level, hard, chance, most > 0.0f ? 100.0f * owner.GetActorValue(*values->health) / most : 100.0f)) {
				out.push_back(std::move(*status));
				REX::INFO("Old game: rolls: told the session our player's level {} and difficulty {}", level, hard);
			}
		}
	}

	bool Install()
	{
		const auto resolve = Runtime::TryAddress(RESOLVE);
		const auto zoneLevel = Runtime::TryAddress(ZONE_LEVEL);
		if (!resolve || !zoneLevel) {
			REX::ERROR("Old game: rolls: OFF after all, because this Address Library lacks the resolver");
			return false;
		}
		const RollRules::Site sites[]{
			{ "asks whether an enemy has its roll", *resolve + RESOLVED_CALL, BytesAt<5>(*resolve + RESOLVED_CALL), Runtime::TryAddress(IS_RESOLVED).value_or(0) },
			{ "builds an enemy", *resolve + BUILD_CALL, BytesAt<5>(*resolve + BUILD_CALL), Runtime::TryAddress(BUILD).value_or(0) },
		};
		for (const auto& site : sites) {
			if (!RollRules::AsRead(site)) {
				REX::ERROR("Old game: rolls: OFF after all, because the call that {} is not as it was read ({:02X}{:02X}{:02X}{:02X}{:02X}), which another plugin may have changed. Nothing was patched", site.what,
					site.bytes[0], site.bytes[1], site.bytes[2], site.bytes[3], site.bytes[4]);
				return false;
			}
		}
		const auto scale = RollRules::ScaleAt(BytesAt<8>(*zoneLevel + ZONE_SCALE), *zoneLevel + ZONE_SCALE);
		if (!scale) {
			REX::ERROR("Old game: rolls: OFF after all, because a zone's level is not worked out as it was read. Nothing was patched");
			return false;
		}
		zoneScale = *scale;
		auto& trampoline = REL::GetTrampoline();
		trampoline.create(TRAMPOLINE);  // near the game's code, as a 5-byte call reaches 2 GB
		originalIsResolved = reinterpret_cast<IsResolvedFn>(sites[0].target);
		originalBuild = reinterpret_cast<BuildFn>(sites[1].target);
		trampoline.write_call<5>(sites[1].at, &BuildHook);
		trampoline.write_call<5>(sites[0].at, &IsResolvedHook);
		enabled = true;
		REX::INFO("Old game: rolls: two calls patched in the leveled actor's resolver");
		return true;
	}

	void Welcomed(std::uint64_t a_session)
	{
		Left();
		book.Welcomed(a_session);
	}

	void Left()
	{
		book.Left();
		out.clear();
		nextReport = {};
		nextStatus = {};
		world = {};
	}

	void Hear(std::span<const std::uint8_t> a_data)
	{
		book.Hear(a_data);
		if (const auto now = book.World(); now != world) {
			world = now;
			REX::INFO("Old game: rolls: the session's level for leveled enemies is {}{}", now.level, now.level == 0 ? ", so each game rolls its own" : "");
		}
	}

	void Frame(bool a_enemies)
	{
		const auto now = Clock::now();
		if (now >= nextStatus) {
			nextStatus = now + STATUS_EVERY;
			TellStatus();
		}
		if (!a_enemies || now < nextReport) {
			return;
		}
		nextReport = now + REPORT_EVERY;
		Enemies::EachWeRun([&](const RE::Actor& a_actor) {
			if (!book.Wants(a_actor.GetFormID())) {
				return true;
			}
			const auto ours = ReadRoll(a_actor);
			auto       packet = ours ? book.Report(*ours) : std::nullopt;
			if (!packet) {
				return true;
			}
			out.push_back(std::move(*packet));
			if (OldGameRules::Loggable(++reports, LINES)) {
				REX::INFO("Old game: rolls: told the session what {:08X} (placed as {:08X}) is here, roll {:08X}, level {}", ours->refId, ours->originalBase, RollRules::PrintOf(ours->templates), ours->level);
			}
			return false;  // the next one next time
		});
	}

	std::vector<std::vector<std::uint8_t>> TakeOut()
	{
		return std::exchange(out, {});
	}
}
