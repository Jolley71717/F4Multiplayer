#include "game/WorkshopShared.h"

#include "game/RaidSettlements.h"

// WorkshopSync's part for using the host's workbench in a friend's game: opening it, the workshop key, crafting at a copy of a
// station, and the console's ScrapAll.
// What it shares with the rest is in WorkshopParts.h and WorkshopShared.h.
namespace WorkshopSync
{
	namespace Parts
	{
		// The crafting menus' gather of what their recipes may use, and the settlement lookup it calls (CraftingWorkshop.h).
		constexpr REL::ID     WORKBENCH_GATHER{ 2224943 };  // (+B28540)
		constexpr REL::ID     GET_WORKSHOP{ 2194973 };      // Workshop::GetWorkshop(TESObjectREFR&) (+385A80)

		using GetWorkshopFn = RE::TESObjectREFR* (*)(RE::TESObjectREFR&);
		GetWorkshopFn              originalGetWorkshop = nullptr;
		std::atomic<std::uint32_t> craftingAtCopies{ 0 };   // gathers at a copy of a friend's station, read from our workbench
		std::atomic<std::uint32_t> craftingUnbenched{ 0 };  // ... at one whose workbench is no workbench here: the player's alone
		constexpr std::uint32_t    MAX_CRAFTING_LOGGED = 20;

		// The gather asks which settlement the menu's workbench reads. The engine's answer (the station's link) stands; a
		// station with none that is our copy of a friend's piece reads the workbench their report named, as theirs does in
		// their game. On the menu's thread: the copies' workbenches are read under their lock, and the log is the main
		// thread's.
		RE::TESObjectREFR* CraftingWorkshopHook(RE::TESObjectREFR& a_workbench)
		{
			const auto linked = originalGetWorkshop(a_workbench);
			if (linked) {
				return linked;
			}
			const auto    station = a_workbench.GetFormID();
			std::uint32_t named = 0;
			if (IsCopy(&a_workbench)) {
				std::scoped_lock l{ copyIdsLock };
				named = copyBenches.Of(station);
			}
			if (named == 0) {
				return nullptr;  // a station of the world's or ours with no settlement: vanilla reads the player's things alone
			}
			const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(named);
			if (CraftingWorkshop::Pick(0, named, IsWorkbenchAnchor(bench)) == 0) {
				if (craftingUnbenched.fetch_add(1) < MAX_CRAFTING_LOGGED) {
					MainThread::Post([station, named] {
						REX::WARN("WorkshopSync: crafting at {:08X}, our copy of a friend's station, reads only our player's things: its workbench {:08X} is no workbench here",
							station, named);
					});
				}
				return nullptr;
			}
			if (craftingAtCopies.fetch_add(1) < MAX_CRAFTING_LOGGED) {
				MainThread::Post([station, named] {
					REX::INFO("WorkshopSync: crafting at {:08X}, our copy of a friend's station, reads workbench {:08X}'s junk and supply lines, as a station of ours would",
						station, named);
				});
			}
			return bench;
		}

		// TESObjectREFR::ActivateRef (+5144B0 in 1.11.240) sends the scripts' activate event at +0x42B through
		// TESObjectREFR_Events::SendActivate (+52B880: TESActivateEvent{target, actionRef}, which the Papyrus VM turns into
		// OnActivate), for every activation, and only then reads the target's blocked flag (TESObjectREFR::IsActivationBlocked,
		// +514430: the block keyword or the extra flag BlockActivation sets); blocked, it returns false without the base form's
		// Activate. Workshop::StartWorkshop (+3960A0) starts workshop mode at the reference it is given: input layers, the menu
		// tree, the shared container, the WorkshopModeEvent; no owner, keyword or activation flag is read. Read from the
		// disassembly, not run.
		constexpr REL::ID     ACTIVATE_REF{ 2201147 };
		constexpr std::size_t ACTIVATE_REF_EVENT_CALL = 0x42B;
		constexpr REL::ID     SEND_ACTIVATE{ 2201555 };
		constexpr REL::ID     IS_ACTIVATION_BLOCKED{ 2201146 };
		// The workshop key (TogglePOVHandler's hold, and Workshop::StartNearbyWorkshop 2194880 after it) finds the workbench with
		// Workshop::FindNearbyWorkshop (+37D5C0): the nearest valid one, then at +0x3E IsActivationBlocked; blocked (and a
		// player check at +0x47 false), it answers kActivationBlocked and nothing starts. Read from the disassembly, not run.
		constexpr REL::ID     FIND_NEARBY_WORKSHOP{ 2194879 };
		constexpr std::size_t FIND_NEARBY_BLOCKED_CALL = 0x3E;

		using SendActivateFn = void (*)(RE::NiPointer<RE::TESObjectREFR>&, RE::NiPointer<RE::TESObjectREFR>&);
		using BlockedFn = bool (*)(RE::TESObjectREFR*);
		SendActivateFn             originalSendActivate = nullptr;
		BlockedFn                  originalNearbyBlocked = nullptr;
		std::atomic<std::uint32_t> benchUsesTaken{ 0 };  // our E at the host's workbench kept from our scripts
		std::uint32_t              benchOpens = 0;       // ...and workshop mode opened there (the main thread)
		std::uint32_t              benchOpensLate = 0;   // ...but by the next frame no longer to be opened: nothing opened
		std::atomic<std::uint32_t> benchKeyOpens{ 0 };   // the workshop key's search let through at the host's workbench

		bool ActivationBlocked(RE::TESObjectREFR* a_ref)
		{
			static REL::Relocation<BlockedFn> fn{ IS_ACTIVATION_BLOCKED };
			return fn(a_ref);
		}

		// The facts, on whatever thread the engine activates: the hooks' copies of the session's state (admitsCopies, the host's
		// settlements as published, the workbenches answered as not the host's), never the main thread's own.
		SharedWorkshop::BenchUse BenchUseOf(RE::TESObjectREFR* a_ref, RE::TESObjectREFR* a_by)
		{
			SharedWorkshop::BenchUse use;
			use.byPlayer = a_by && a_by->IsPlayerRef();
			use.workbench = use.byPlayer && IsWorkbenchAnchor(a_ref);
			if (!use.workbench) {
				return use;
			}
			const auto id = a_ref->GetFormID();
			use.handsOver = admitsCopies.load();
			{
				std::scoped_lock l{ hostOwnedLock };
				use.hostSaysOwned = std::ranges::binary_search(hostOwned, id);
			}
			if (!use.handsOver || !use.hostSaysOwned) {
				return use;  // (no engine read for a settlement that isn't the host's)
			}
			{
				std::scoped_lock l{ copyIdsLock };
				use.taughtNotOwned = notOwnedBenches.contains(id);
			}
			use.activationBlocked = ActivationBlocked(a_ref);
			use.ownedHere = RaidSettlements::OwnerIsPlayer(a_ref);
			use.inWorkshopMode = OpenMenus::Open(OpenMenus::Menu::kWorkshop);
			return use;
		}

		// Every start of workshop mode the engine makes goes to Workshop::StartWorkshop from one of two places: the workshop
		// key's call (Workshop::StartNearbyWorkshop, +37D640, at +0x3C: +37D67C, E8) and the jump +37E390 ends with (at +0xC:
		// +37E39C, E9; the exit's bytes from +37E3A1 on are another path's). Both are hooked, each as what it is, so a friend
		// whose own save owns the settlement is asked too (OpenHostBench, ours, asks for itself). The bytes are 1.11.240's
		// (tools/addrcheck.ps1 checks them).
		constexpr REL::ID START_WORKSHOP{ 2195134 };
		struct StartSite
		{
			REL::ID     function;
			std::size_t offset;
			bool        jump;  // a tail jump, not a call
		};
		constexpr std::array<StartSite, 2> START_SITES{ { { REL::ID{ 2194880 }, 0x3C, false }, { REL::ID{ 2194903 }, 0xC, true } } };
		using StartWorkshopFn = void (*)(RE::TESObjectREFR*);
		StartWorkshopFn            originalStartWorkshop = nullptr;
		std::uint32_t              startSitesHooked = 0;
		std::atomic<std::uint32_t> startsRefused{ 0 };  // workshop mode not started: the host hasn't let our player build there

		// The start not made, said on the main thread (the engine may start workshop mode from a script's thread).
		void SayStartRefused(std::uint32_t a_bench)
		{
			startsRefused.fetch_add(1);
			MainThread::Post([a_bench] {
				REX::INFO("WorkshopSync: workshop mode not opened at the host's workbench {:08X}: the host hasn't let our player build there", a_bench);
				Hud::Notify(Text::Get("workshop.shared.no_right"));
			});
		}

		void StartWorkshopHook(RE::TESObjectREFR* a_bench)
		{
			if (a_bench && RefusesOpening(a_bench->GetFormID())) {
				SayStartRefused(a_bench->GetFormID());
				return;
			}
			originalStartWorkshop(a_bench);
		}

		// The main thread, the frame after: still to be opened (the session, the host's word, our player alive and out of
		// workshop mode), workshop mode opened at the host's settlement.
		void OpenHostBench(std::uint32_t a_bench)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_bench);
			if (!player || !bench || bench->IsDeleted() || player->IsDead(false) || !SharedWorkshop::OpensHostBench(BenchUseOf(bench, player))) {
				++benchOpensLate;
				REX::INFO("WorkshopSync: our E at the host's workbench {:08X} is no longer one to open (the session, the host's settlement or workshop mode changed); nothing opened",
					a_bench);
				return;
			}
			if (RefusesOpening(a_bench)) {
				SayStartRefused(a_bench);
				return;
			}
			++benchOpens;
			REX::INFO("WorkshopSync: our E at the host's workbench {:08X}: workshop mode opened at the host's settlement (our game doesn't own it, and still doesn't)", a_bench);
			RE::Workshop::StartWorkshop(bench);
		}

		void SendActivateHook(RE::NiPointer<RE::TESObjectREFR>& a_target, RE::NiPointer<RE::TESObjectREFR>& a_by)
		{
			if (a_target && SharedWorkshop::OpensHostBench(BenchUseOf(a_target.get(), a_by.get()))) {
				// Kept from the scripts: no refusal message, and none of CheckOwnership's own claim. ActivateRef goes on to its
				// blocked test and returns, as vanilla does here; workshop mode opens on the main thread after (never inside
				// ActivateRef, whose lock is held).
				++benchUsesTaken;
				const auto id = a_target->GetFormID();
				MainThread::Post([id] { OpenHostBench(id); });
				return;
			}
			if (a_target && a_by && a_by->IsPlayerRef() && TakesPartPress(*a_target)) {
				return;
			}
			// A friend's armor rack: whatever script is on our copy of it, a press opens nothing (ArmorRacks.h).
			if (a_target && IsRackCopy(*a_target)) {
				rackPressesKept.fetch_add(1);
				return;
			}
			originalSendActivate(a_target, a_by);
		}

		// The workshop key's search: the host's workbench, blocked here only because our game doesn't own the settlement, is
		// answered as not blocked, so the key starts workshop mode there (Workshop::StartWorkshop, as the E above).
		bool NearbyBlockedHook(RE::TESObjectREFR* a_bench)
		{
			const bool blocked = originalNearbyBlocked(a_bench);
			if (!blocked || !a_bench) {
				return blocked;
			}
			auto use = BenchUseOf(a_bench, RE::PlayerCharacter::GetSingleton());
			if (!SharedWorkshop::OpensHostBench(use)) {
				return true;
			}
			++benchKeyOpens;
			return false;
		}
		// The console's ScrapAll: its command table entry (+2F03FA0) names its execute, +5FA9A0 (ID 2205648), which runs
		// +37D070 (ID 2194876): the nearest workbench made current, and every scrappable reference in the loaded cells scrapped
		// (Workshop::ScrapReference, +393F30) or stored (Workshop::DestroyItem, +393220), none of it through workshop mode's
		// keys, so none of our scrap or store hooks hears it. On a friend's game in a session it would scrap or store every copy
		// of the host's pieces there, in that game alone (SharedWorkshop::RefusesScrapAll): refused there, said in the console
		// and the log. The command's execute pointer is swapped for ours, as the table holds it.
		constexpr REL::ID SCRAP_ALL_EXECUTE{ 2205648 };

		RE::SCRIPT_FUNCTION::ExecuteFunction_t* originalScrapAll = nullptr;

		bool ScrapAllHook(const RE::SCRIPT_PARAMETER* a_parameters, const char* a_compiledParams, RE::TESObjectREFR* a_refObject, RE::TESObjectREFR* a_container,
			RE::Script* a_script, RE::ScriptLocals* a_scriptLocals, float& a_returnValue, std::uint32_t& a_offset)
		{
			// Console commands run on the main thread, where hosting is set (SharedFrame).
			if (SharedWorkshop::RefusesScrapAll(HostRules::InSession(), hosting)) {
				scrapAllRefused.fetch_add(1);
				REX::INFO("WorkshopSync: the console's ScrapAll refused: in a session on a friend's game it would scrap or store the copies of the host's pieces here alone");
				if (const auto console = RE::ConsoleLog::GetSingleton()) {
					console->AddString("ScrapAll is off in a multiplayer session on a friend's game: it would scrap the host's pieces in this game only.\n");
				}
				return true;
			}
			scrapAllRun.fetch_add(1);
			return originalScrapAll(a_parameters, a_compiledParams, a_refObject, a_container, a_script, a_scriptLocals, a_returnValue, a_offset);
		}
	}

	// ---- A friend's E at the host's workbench (SharedWorkshop::OpensHostBench) ----------------------------------------
	//
	// A friend whose own game doesn't own the host's settlement: the workbench's activation is blocked there (WorkshopScript.OnLoad
	// blocks it while OwnedByPlayer is false), and its OnActivate shows CheckOwnership's refusal and opens nothing. That activation
	// is kept from the scripts and workshop mode opened with the engine's own Workshop::StartWorkshop, which reads no owner. The
	// friend's game owns nothing more than before: no script variable, no owner, no activation flag of the workbench is changed.

	void InstallBenchUse()
	{
		if (originalSendActivate) {
			return;
		}
		const auto site = HookChain::Site(ACTIVATE_REF.id(), ACTIVATE_REF_EVENT_CALL, SEND_ACTIVATE.address());
		if (!HookChain::Note(HookChain::AtCall(site, SEND_ACTIVATE.address()), "WorkshopSync: ActivateRef's activate event")) {
			REX::WARN("WorkshopSync: ActivateRef ({:X}+{:X}) doesn't send the activate event where 1.11.240 does (another plugin's patch?); not patched, so a friend's E at a workbench of the host's settlement their game doesn't own is refused as in vanilla",
				ACTIVATE_REF.address(), ACTIVATE_REF_EVENT_CALL);
			return;
		}
		auto& trampoline = REL::GetTrampoline();
		if (trampoline.free_size() < CALL_STUB) {
			REX::WARN("WorkshopSync: no room for the workbench activation's hook ({} bytes free); a friend's E at a workbench of the host's settlement their game doesn't own is refused as in vanilla",
				trampoline.free_size());
			return;
		}
		originalSendActivate = reinterpret_cast<SendActivateFn>(trampoline.write_call<5>(site, &SendActivateHook));
		REX::INFO("WorkshopSync: the activate event hooked ({:X}+{:X}): a friend's E at a workbench of the host's settlement opens workshop mode there, their game owning nothing of it",
			ACTIVATE_REF.address(), ACTIVATE_REF_EVENT_CALL);

		const auto keySite = HookChain::Site(FIND_NEARBY_WORKSHOP.id(), FIND_NEARBY_BLOCKED_CALL, IS_ACTIVATION_BLOCKED.address());
		if (!HookChain::Note(HookChain::AtCall(keySite, IS_ACTIVATION_BLOCKED.address()), "WorkshopSync: the workshop key search's IsActivationBlocked")) {
			REX::WARN("WorkshopSync: the workshop key's search ({:X}+{:X}) doesn't ask IsActivationBlocked where 1.11.240 does (another plugin's patch?); not patched, so the workshop key at the host's settlement is refused as in vanilla (E still opens it)",
				FIND_NEARBY_WORKSHOP.address(), FIND_NEARBY_BLOCKED_CALL);
			return;
		}
		if (trampoline.free_size() < CALL_STUB) {
			REX::WARN("WorkshopSync: no room for the workshop key's hook ({} bytes free); the workshop key at the host's settlement is refused as in vanilla (E still opens it)",
				trampoline.free_size());
			return;
		}
		originalNearbyBlocked = reinterpret_cast<BlockedFn>(trampoline.write_call<5>(keySite, &NearbyBlockedHook));
		REX::INFO("WorkshopSync: the workshop key's search hooked ({:X}+{:X}): it opens workshop mode at the host's settlement too", FIND_NEARBY_WORKSHOP.address(),
			FIND_NEARBY_BLOCKED_CALL);
	}

	void InstallBenchDoor()
	{
		if (originalStartWorkshop) {
			return;
		}
		auto& trampoline = REL::GetTrampoline();
		if (trampoline.free_size() < CALL_STUB) {
			REX::WARN("WorkshopSync: no room for the workshop start's hook ({} bytes free); a friend the host doesn't let build can still open workshop mode where their own game allows it", trampoline.free_size());
			return;
		}
		// The call and the jump share the hook and its stub, and so one original (HookChain::Pick); each is whole on its own.
		const auto                                       start = START_WORKSHOP.address();
		std::array<HookChain::Found, START_SITES.size()> found{};
		std::array<std::uintptr_t, START_SITES.size()>   at{};
		for (std::size_t i = 0; i < START_SITES.size(); ++i) {
			at[i] = HookChain::Site(START_SITES[i].function.id(), START_SITES[i].offset, start, START_SITES[i].jump ? HookChain::Branch::kJump : HookChain::Branch::kCall);
			found[i] = START_SITES[i].jump ? HookChain::AtJump(at[i], start) : HookChain::AtCall(at[i], start);
		}
		const auto pick = HookChain::Pick(found, start);
		if (pick) {
			originalStartWorkshop = reinterpret_cast<StartWorkshopFn>(*pick);  // set before the first patch, so the hook never finds none
		}
		for (std::size_t i = 0; i < START_SITES.size(); ++i) {
			const auto& site = START_SITES[i];
			if (!HookChain::Joins(found[i], pick)) {
				REX::WARN("WorkshopSync: the workshop start at +{:X} is not the {} 1.11.240 has there (another plugin's patch?); left alone, so a friend the host doesn't let build can open workshop mode that way",
					site.function.offset() + site.offset, site.jump ? "jump" : "call");
				continue;
			}
			HookChain::Note(found[i], std::format("WorkshopSync: the workshop start at +{:X}", site.function.offset() + site.offset));
			if (site.jump) {
				trampoline.write_jmp<5>(at[i], &StartWorkshopHook);
			} else {
				trampoline.write_call<5>(at[i], &StartWorkshopHook);
			}
			++startSitesHooked;
		}
		REX::INFO("WorkshopSync: the workshop's start hooked at {} of its {} places: shut at the host's settlements for a friend the host doesn't let build", startSitesHooked, START_SITES.size());
	}

	void InstallScrapAll()
	{
		if (originalScrapAll) {
			return;
		}
		const auto command = RE::SCRIPT_FUNCTION::LocateConsoleCommand("ScrapAll");
		if (!command) {
			REX::WARN("WorkshopSync: the console's ScrapAll not found; not watched, so in a session on a friend's game it would scrap the host's pieces there");
			return;
		}
		// The game's execute, or another plugin's in its place (ours then calls it). A command table entry is called whole.
		const auto current = reinterpret_cast<std::uintptr_t>(command->executeFunction);
		if (!HookChain::Note(HookChain::AtSlot(current, SCRAP_ALL_EXECUTE.address()), "WorkshopSync: the console's ScrapAll")) {
			REX::WARN("WorkshopSync: the console's ScrapAll runs {:X}, not 1.11.240's {:X} (another plugin's patch?); not watched, so in a session on a friend's game it would scrap the host's pieces there",
				current, SCRAP_ALL_EXECUTE.address());
			return;
		}
		originalScrapAll = command->executeFunction;
		REL::WriteSafeData(reinterpret_cast<std::uintptr_t>(&command->executeFunction), reinterpret_cast<std::uintptr_t>(&ScrapAllHook));
		REX::INFO("WorkshopSync: the console's ScrapAll watched ({:X}): refused in a session on a friend's game", current);
	}

	std::string DescribeBenchUse()
	{
		return std::format("benchUse: hook={} keyHook={} taken={} opened={} late={} keyOpened={} | door: hooks={} mayBuild={} refused={} left={}", originalSendActivate != nullptr, originalNearbyBlocked != nullptr,
			benchUsesTaken.load(), benchOpens, benchOpensLate, benchKeyOpens.load(), startSitesHooked, mayBuild.load(), startsRefused.load(), doorExits);
	}

	void InstallCrafting()
	{
		if (originalGetWorkshop) {
			return;
		}
		auto& trampoline = REL::GetTrampoline();
		if (trampoline.free_size() < CALL_STUB) {
			REX::WARN("WorkshopSync: no room for the crafting menus' hook ({} bytes free); a friend's crafting station reads only our player's things", trampoline.free_size());
			return;
		}
		const auto site = HookChain::Site(WORKBENCH_GATHER.id(), CraftingWorkshop::GET_WORKSHOP_CALL, GET_WORKSHOP.address());
		if (!HookChain::Note(HookChain::AtCall(site, GET_WORKSHOP.address()), "WorkshopSync: the crafting menus' GetWorkshop")) {
			REX::WARN("WorkshopSync: the crafting menus' gather doesn't ask Workshop::GetWorkshop where 1.11.240 does (another plugin's patch?); a friend's crafting station reads only "
					  "our player's things");
			return;
		}
		originalGetWorkshop = reinterpret_cast<GetWorkshopFn>(trampoline.write_call<5>(site, &CraftingWorkshopHook));
		REX::INFO("WorkshopSync: crafting menus hooked (gather {:X}+{:X}): a friend's station copied here reads our workbench", WORKBENCH_GATHER.address(),
			CraftingWorkshop::GET_WORKSHOP_CALL);
		// The same question for the station a power armor frame is linked to, the menu's workbench there being the frame.
		const auto linked = HookChain::Site(WORKBENCH_GATHER.id(), CraftingWorkshop::GET_LINKED_WORKSHOP_CALL, GET_WORKSHOP.address());
		if (trampoline.free_size() < CALL_STUB || !HookChain::Note(HookChain::AtCall(linked, GET_WORKSHOP.address()), "WorkshopSync: the power armor menu's GetWorkshop")) {
			REX::WARN("WorkshopSync: the power armor menu's question of a settlement isn't hooked; a friend's power armor station reads only our player's things");
			return;
		}
		trampoline.write_call<5>(linked, &CraftingWorkshopHook);
		REX::INFO("WorkshopSync: the power armor menu hooked (gather {:X}+{:X}): a frame at a friend's station copied here reads our workbench", WORKBENCH_GATHER.address(),
			CraftingWorkshop::GET_LINKED_WORKSHOP_CALL);
	}
}
