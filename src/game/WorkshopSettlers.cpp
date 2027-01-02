#include "game/WorkshopParts.h"

#include "BuildRules.h"
#include "SettlerJobs.h"
#include "SettlerRoster.h"
#include "TakenPieces.h"
#include "Text.h"
#include "game/Companions.h"
#include "game/ConsoleQueue.h"
#include "game/HookChain.h"
#include "game/HostRules.h"
#include "game/Hud.h"
#include "game/LinkedTargets.h"
#include "game/NpcNaming.h"
#include "game/NpcSync.h"
#include "game/OpenMenus.h"
#include "game/Papyrus.h"
#include "game/Puppets.h"
#include "game/SaveGuard.h"
#include "game/SettlerRequests.h"
#include "game/SettlerSpawns.h"
#include "game/SettlerTransfers.h"
#include "game/Spawns.h"
#include "game/WorkshopCleared.h"
#include "game/WorkshopSync.h"
#include "MainThread.h"
#include "Runtime.h"
#include "trace/Mark.h"

// WorkshopSync's part for a settlement's settlers: a friend's job, supply line or move for one of the host's, which settlers
// and which taken pieces a friend's game is shown, and whose game runs each settlement.
// What it shares with the rest is in WorkshopParts.h.
namespace WorkshopSync
{
	// ---- The shared workshop's settlers (SettlerRequests.h) ----------------------------------------------
	//
	// At a settlement the host owns, the settlers are the host's game's: their jobs are in its save. A friend's job for one
	// (workshop mode's command: the settler selected, then a crop, a bed or a post) is kept from the friend's game's
	// workshop scripts and asked of the host's game, which gives the settler the job with the workshop's own script.
	namespace Parts
	{
		// PlayerCharacter's give-command (+D733A0 in 1.11.240): the player in command mode (workshop mode's settler selection
		// too) gives the commanded actor a command. At +0x153 it sends the scripts' event (OnCommandModeGiveCommand) through
		// TESObjectREFR_Events::SendCommandModeGiveCommand (+52C310); what it does after is the actor's own (its command type
		// set, its package picked again) and no workshop work: the assignment is all in the event's scripts
		// (WorkshopNPCScript, WorkshopObjectScript.ActivatedByWorkshopActor, WorkshopParentScript.AssignActorToObjectPUBLIC).
		// Read from the disassembly, not run.
		constexpr REL::ID     GIVE_COMMAND{ 2233152 };
		constexpr std::size_t GIVE_COMMAND_EVENT_CALL = 0x153;
		constexpr REL::ID     SEND_GIVE_COMMAND{ 2201591 };
		// Actor::SetCommandState(bool enable, bool workshop) (+C745D0): what the scripts' SetDoingFavor reaches. It does nothing
		// for an actor without an AI process, and ending the mode clears the player's commanded actor only while that is this one.
		constexpr REL::ID       SET_COMMAND_STATE{ 2229916 };
		constexpr std::uint32_t WORK_OBJECT_KEYWORD = 0x00020592;  // WorkshopWorkObject: what a settler works at (WorkshopObjectScript.RequiresActor)
		constexpr std::uint32_t COMPANION_FACTION = 0x00023C01;    // CurrentCompanionFaction: the scripts' own command refuses the player's companion

		using GiveCommandFn = void (*)(RE::NiPointer<RE::TESObjectREFR>&, RE::NiPointer<RE::TESObjectREFR>&, std::uint32_t);
		GiveCommandFn originalGiveCommand = nullptr;
		std::uint32_t assignsAsked = 0;      // ours: jobs asked of the host's game (nothing assigned here)
		std::uint32_t assignsNotAsked = 0;   // ...kept from our scripts and not asked either (a notice said why)
		std::uint32_t assignsApplied = 0;    // ...the host's game gave the settler the job
		std::uint32_t assignsRefused = 0;    // ...refused, or never answered
		std::uint32_t assignsServed = 0;     // the host's side: friends' jobs given to our settlers
		std::uint32_t assignsTurnedDown = 0; // ...refused
		std::uint32_t assignsPaced = 0;      // ...of those, refused for coming too fast (SettlerRequests::Pace)
		SettlerRequests::Pace servePace;     // friends' settler requests served, per player (the main thread)

		// ---- Supply lines and moves for the host's settlers (SettlerTransfers.h) ----
		//
		// 1.11.240, read from the disassembly, not run. Workshop mode's menu (2224973) offers Supply Line on the selected actor
		// when it carries the caravan keyword (the data at 4798240) and our player has Local Leader (Actor::GetPerkRank 2230125,
		// called at +0x2E54 with the perk at 4798248), and Move when it carries the move keyword (4798242) and is alive (its
		// slot 0xC0, IsDead); each opens the caravan menu with its action keyword (4798244 for a supply line, 4798246 for a
		// move). The caravan menu (Workshop_CaravanMenu::Call 2225103) lists the settlements of the engine's list of workshops
		// (Workshop::QAllWorkshopsArray 2194992) its filter (2225111, called at +0x2F9) keeps: those whose workbench reads a
		// workshopPlayerOwned value other than 0 (through its ActorValueOwner: TESObjectREFR's vtable 1493042, slot 1,
		// TESObjectREFR::GetActorValue 2201003), not the settler's own, for a supply line not linked to it yet
		// (BGSLocation::AreLocationsLinked 2199663 with the caravan link keyword 4797310), and whose workbench carries the
		// workshop keyword 4799854 exactly when the open workbench does (workshop mode opens the menu with that keyword as the
		// list's "one of" when the open workbench has it, else its "none of"; the population and 2225114 tests are off). The pick
		// calls TESObjectREFR_Events::SendWNPCTransferEvent (2201647, at +0xE7: the settler's smart pointer, the location, the
		// action keyword), which the settler's WorkshopNPCScript turns into the supply line or the move.
		constexpr REL::ID        CARAVAN_KEYWORD{ 4798240 };        // what Supply Line is offered on (WorkshopAllowCaravan)
		constexpr REL::ID        MOVE_KEYWORD{ 4798242 };           // what Move is offered on (WorkshopAllowMove)
		constexpr REL::ID        SUPPLY_ACTION_KEYWORD{ 4798244 };  // the caravan menu's action for a supply line
		constexpr REL::ID        MOVE_ACTION_KEYWORD{ 4798246 };    // ...for a move
		constexpr REL::ID        LOCAL_LEADER_PERK{ 4798248 };
		constexpr REL::ID        WORKSHOP_MENU{ 2224973 };
		constexpr std::size_t    WORKSHOP_MENU_PERK_CALL = 0x2E54;
		constexpr REL::ID        GET_PERK_RANK{ 2230125 };
		constexpr REL::ID        CARAVAN_MENU_CALL{ 2225103 };
		constexpr std::size_t    CARAVAN_FILTER_CALL = 0x2F9;
		constexpr REL::ID        CARAVAN_FILTER{ 2225111 };
		constexpr std::size_t    CARAVAN_TRANSFER_CALL = 0xE7;
		constexpr REL::ID        SEND_TRANSFER_EVENT{ 2201647 };
		constexpr REL::ID        REF_VALUE_VTABLE{ 1493042 };  // RE::VTABLE::TESObjectREFR[7]: its ActorValueOwner vtable
		constexpr std::size_t    GET_VALUE_SLOT = 1;
		constexpr REL::ID        REF_GET_VALUE{ 2201003 };     // what the slot holds in 1.11.240
		constexpr std::uintptr_t VALUE_OWNER_OFFSET = 0x58;   // TESObjectREFR's ActorValueOwner (CommonLibF4's layout too)
		constexpr std::size_t    CARAVAN_FILTER_OWNER_LEA = 0x50;  // the filter's lea rcx,[rdi+58h]: the workbench's ActorValueOwner
		constexpr REL::ID        ARE_LOCATIONS_LINKED{ 2199663 };  // BGSLocation::AreLocationsLinked(BGSLocation&, BGSLocation&, BGSKeyword&)
		constexpr REL::ID        CARAVAN_LINK_KEYWORD{ 4797310 };  // the location link a supply line makes (the filter's)
		constexpr REL::ID        CARAVAN_MATCH_KEYWORD{ 4799854 }; // the workbench keyword the menu matches between the two ends
		constexpr REL::ID        ALL_WORKSHOPS_ARRAY{ 2194992 };  // Workshop::QAllWorkshopsArray (the list itself is ALL_WORKSHOPS, 4797403)
		constexpr REL::ID        SETTLEMENT_KEYWORD{ 4797293 };          // a workbench's settlement location's keyword (the filter's)
		constexpr REL::ID        FIND_LOCATION_WITH_KEYWORD{ 2199627 };  // BGSLocation::FindLocationWithKeyword
		constexpr auto           SETTLEMENTS_EVERY = std::chrono::seconds(5);

		using PerkRankFn = std::uint8_t (*)(RE::Actor*, RE::BGSPerk*);
		using CaravanFilterFn = std::int32_t (*)(void*, const void*);
		using TransferEventFn = void (*)(const RE::NiPointer<RE::TESObjectREFR>*, RE::BGSLocation*, RE::BGSKeyword*);
		using GetValueFn = float (*)(const RE::ActorValueOwner*, const RE::ActorValueInfo&);
		PerkRankFn      originalPerkRank = nullptr;
		CaravanFilterFn originalCaravanFilter = nullptr;
		TransferEventFn originalTransferEvent = nullptr;  // set once all four are hooked
		GetValueFn      originalRefGetValue = nullptr;
		thread_local bool inCaravanList = false;  // the caravan menu's filter runs on this thread now
		// The open caravan menu's list was made from the host's settlements (the filter ran while the host's game ran the open
		// settlement): its pick is never our game's own, even if the host's game has gone by then. Cleared by the pick and when
		// workshop mode closes.
		std::atomic<bool> listedFromHost{ false };

		std::uint32_t transfersAsked = 0;       // ours: supply lines and moves asked of the host's game (none sent here)
		std::uint32_t transfersNotAsked = 0;    // ...kept from our game and not asked either (a notice said why)
		std::uint32_t transfersApplied = 0;     // ...the host's game sent the settler
		std::uint32_t transfersRefused = 0;     // ...refused, or never answered
		std::uint32_t transfersServed = 0;      // the host's side: friends' supply lines and moves sent
		std::uint32_t transfersTurnedDown = 0;  // ...refused
		std::uint32_t theirsKept = 0;           // our settlement menus' picks for another player's NPC, kept from our scripts

		SettlerTransfers::Teller   settlementsSent;   // the host's game: what it told of its settlements
		Clock::time_point          nextSettlementsRound{};
		SettlerTransfers::Heard    hostSettlements;   // a friend's game: what the host's game said (the main thread)
		// What the hooks read, on whatever thread the engine asks: the host's settlements (ascending), its Local Leader rank
		// (-1: not said), and the workbench workshop mode is open at while the host's game runs that settlement (0: none).
		std::mutex                 hostOwnedLock;
		std::vector<std::uint32_t> hostOwned;
		std::atomic<int>           hostRank{ -1 };
		std::atomic<std::uint32_t> hostRunsOpen{ 0 };
		std::atomic<std::uint32_t> listedAnswers{ 0 };  // the list's owned values answered for the host (the dev line)
		std::atomic<std::uint32_t> perkAnswers{ 0 };    // the menu's Local Leader asks answered with the host's rank

		// Whether one of the host's pieces stands at the workbench as our copy, read at most twice a second (NpcSync asks every
		// frame of workshop mode).
		struct HostsCopyThere
		{
			std::uint32_t     bench = 0;
			Clock::time_point at{};
			bool              there = false;
		};
		HostsCopyThere hostsCopyThere;

		bool HostsCopyAt(std::uint32_t a_bench)
		{
			const auto now = Clock::now();
			if (hostsCopyThere.bench != a_bench || now - hostsCopyThere.at > std::chrono::milliseconds(500)) {
				std::scoped_lock l{ copyIdsLock };
				const auto       host = hostId.load();
				hostsCopyThere = { a_bench, now,
					std::ranges::any_of(copyBuilders, [&](const auto& a_copy) { return a_copy.second == host && copyBenches.Of(a_copy.first) == a_bench; }) };
			}
			return hostsCopyThere.there;
		}

		// ---- The host's settlers named to friends (SettlerRoster.h) ----
		//
		// Workshop mode offers Command on an actor that carries the workshop's command keyword (WorkshopAllowCommand, a
		// default object; the scripts add it to a settler in each save): the general pick's filter asks IsWorkshopNPC (+4FDCE0)
		// and the menu's Command asks the keyword itself (2224973+0x3463, then SetCommandState). Both ask through the actor's
		// IKeywordFormBase::HasKeyword, Actor's slot 1 of that vtable (+4FDD50, a thunk to the reference: rcx - 0x50). On a
		// friend's game that slot answers yes for the command keyword on the host's settlers the host's game named at the
		// settlement workshop mode is open at, a settlement the host's game runs; for anything else, and everywhere else,
		// what the engine says. Read from the disassembly of 1.11.240, not run.
		constexpr REL::ID       ACTOR_KEYWORD_VTABLE{ 48089 };  // RE::VTABLE::Actor[6]: Actor's IKeywordFormBase vtable
		constexpr std::size_t   HAS_KEYWORD_SLOT = 1;
		constexpr REL::ID       REF_HAS_KEYWORD{ 2200857 };       // what the slot holds in 1.11.240 (TESObjectREFR's thunk)
		constexpr std::size_t   REF_HAS_KEYWORD_ADJUST = 0x11;    // ...its `add rcx, -0x50` (from the base to the reference)
		constexpr std::uintptr_t KEYWORD_BASE_OFFSET = 0x50;      // TESObjectREFR's IKeywordFormBase (CommonLibF4's layout too)
		constexpr REL::ID       COMMAND_KEYWORD{ 4798238 };       // the default object's keyword (what IsWorkshopNPC asks first)
		constexpr auto          ROSTER_EVERY = std::chrono::seconds(2);
		constexpr auto          OFFER_EVERY = std::chrono::milliseconds(250);

		using HasKeywordFn = bool (*)(const RE::IKeywordFormBase*, const RE::BGSKeyword*, const RE::TBO_InstanceData*);
		HasKeywordFn                       originalActorHasKeyword = nullptr;
		SettlerRoster::Book                roster;      // a friend's game: the host's settlers, as the server told them (main thread)
		SettlerRoster::Reporter            rosterSent;  // the host's game: what it told of its settlements (main thread)
		Clock::time_point                  nextRosterRound{};
		std::size_t                        settlementsCutWarned = 0;  // the owned count last warned as over MAX_HOST_SETTLEMENTS
		std::unordered_set<std::uint32_t>  settlersCutWarned;         // workbenches warned as over MAX_BENCH_SETTLERS (once each)
		Clock::time_point                  nextOffer{};
		std::vector<std::uint32_t>         offeredHere;  // the main thread's copy of `offered`
		// What the slot's hook reads, on whatever thread the engine asks: the keyword (null while nothing is offered) and the
		// offered actors' form ids, ascending.
		std::atomic<const RE::BGSKeyword*> offeredKeyword{ nullptr };
		std::mutex                         offeredLock;
		std::vector<std::uint32_t>         offered;
		std::atomic<std::uint32_t>         offeredYes{ 0 };  // the hook's answers changed to yes (the dev line)
		std::uint32_t                      rosterTaken = 0;  // lists heard from the server

		// Whether the host's game is known to run the settlement of this workbench, for the settlement's own pieces
		// (WorldPieceOf): the rule hands pieces over, no answer said the workbench isn't the host's, and something says it is
		// (an applied answer for it, the host's game naming it among its settlements or naming its settlers there, one of the
		// host's pieces standing there as our copy). Without that nothing is assumed, as for the settlers
		// (SettlerRequests::HostRuns): the piece is scrapped or stored the engine's way, as before the rule. The main thread.
		bool HostRunsBench(std::uint32_t a_bench)
		{
			MainThread::Assert("WorkshopSync::HostRunsBench");
			return a_bench != 0 &&
			       SettlerRequests::HostRuns(HandsOver(), taught.IsNotOwned(a_bench), taught.IsOwned(a_bench), hostSettlements.Owns(a_bench) || HostsCopyAt(a_bench) || roster.Any(a_bench), RunnerOf(a_bench) != 0);
		}

		// What the give-command's and the caravan pick's hooks read, on whatever thread the engine runs them (workshop mode's
		// Accept: the UI's thread): the main thread's view, set every frame of a session (SettlerRequests::HookView). What a
		// hook keeps from the engine there is decided on the main thread (PostGive, PostPick).
		std::mutex                         hookViewLock;
		SettlerRequests::HookView          hookView;
		std::atomic<std::uint32_t>         settlerPosted{ 0 };   // commands and picks kept from the engine off the main thread, decided there
		std::atomic<std::uint32_t>         settlerDropped{ 0 };  // ...dropped when that ran: a load came between, or a reference changed
		std::uint32_t                      settlerLate = 0;      // ...where the main thread found the game's own path after all: the engine's event sent then

		const RE::BGSKeyword* CommandKeyword()
		{
			static REL::Relocation<const RE::BGSKeyword**> keyword{ COMMAND_KEYWORD };
			return *keyword;
		}

		const RE::BGSKeyword* CaravanKeyword()
		{
			static REL::Relocation<const RE::BGSKeyword**> keyword{ CARAVAN_KEYWORD };
			return *keyword;
		}

		const RE::BGSKeyword* MoveKeyword()
		{
			static REL::Relocation<const RE::BGSKeyword**> keyword{ MOVE_KEYWORD };
			return *keyword;
		}

		bool ActorHasKeywordHook(const RE::IKeywordFormBase* a_this, const RE::BGSKeyword* a_keyword, const RE::TBO_InstanceData* a_data)
		{
			const bool engine = originalActorHasKeyword(a_this, a_keyword, a_data);
			const auto keyword = offeredKeyword.load(std::memory_order_acquire);
			// Command, and with the transfers' hooks in place Supply Line and Move (SettlerTransfers.h): the host's game judges
			// each, and refuses one its own workshop mode wouldn't offer.
			if (engine || keyword == nullptr || a_keyword == nullptr ||
				(a_keyword != keyword && (originalTransferEvent == nullptr || (a_keyword != CaravanKeyword() && a_keyword != MoveKeyword())))) {
				return engine;
			}
			const auto ref = reinterpret_cast<const RE::TESObjectREFR*>(reinterpret_cast<std::uintptr_t>(a_this) - KEYWORD_BASE_OFFSET);
			const auto id = ref->GetFormID();
			bool       yes = false;
			{
				std::scoped_lock l{ offeredLock };
				yes = std::ranges::binary_search(offered, id);
			}
			if (yes) {
				offeredYes.fetch_add(1, std::memory_order_relaxed);
			}
			return SettlerRoster::Answer(engine, true, yes);
		}

		void Offer(std::vector<std::uint32_t> a_ids)
		{
			std::ranges::sort(a_ids);
			if (a_ids == offeredHere) {
				return;
			}
			if (offeredHere.empty() != a_ids.empty()) {
				REX::INFO("WorkshopSync: workshop mode at {:08X} offers Command on {} of the host's settlers its game named there", OpenBench(), a_ids.size());
			}
			offeredHere = a_ids;
			if (a_ids.empty()) {
				offeredKeyword.store(nullptr, std::memory_order_release);  // the hook stops reading the list before it empties
			}
			{
				std::scoped_lock l{ offeredLock };
				offered = std::move(a_ids);
			}
			if (!offeredHere.empty()) {
				offeredKeyword.store(CommandKeyword(), std::memory_order_release);
			}
		}

		// A friend's game: the host's settlers it named at the settlement workshop mode is open at, as our game's NPCs, while
		// that settlement is one the host's game runs (SettlerRoster::Offers).
		void OfferFrame(Clock::time_point a_now)
		{
			const auto bench = OpenBench();
			if (bench == 0) {
				hostRunsOpen.store(0, std::memory_order_release);
				listedFromHost.store(false, std::memory_order_release);  // no caravan menu without workshop mode
				Offer({});  // at once: workshop mode closed
				return;
			}
			if (a_now < nextOffer) {
				return;
			}
			nextOffer = a_now + OFFER_EVERY;
			const bool runs = HostRunsSettlement(bench);
			hostRunsOpen.store(runs ? bench : 0, std::memory_order_release);  // the caravan menu's list and Local Leader (SettlerTransfers.h)
			const auto open = originalActorHasKeyword ? bench : 0;
			if (open == 0) {
				Offer({});
				return;
			}
			std::vector<std::uint32_t> ids;
			if (SettlerRoster::Offers(HandsOver(), originalGiveCommand != nullptr, open, runs)) {
				for (const auto settler : roster.Of(open)) {
					if (const auto local = NpcSync::LocalRef(settler); local != 0) {
						ids.push_back(local);
					}
				}
			}
			Offer(std::move(ids));
		}

		// The host's own game: the settlers of each settlement our player owns, those loaded, as the session knows them. A
		// settler is what our own workshop mode offers Command on (the engine's keyword, as IsWorkshopNPC asks it first),
		// alive and enabled, linked to the workbench as one of its workshop's, and not our player's companion (the host's
		// game gives a companion no job: SettlerRequests::Refusal).
		std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> OurSettlers()
		{
			std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> out;
			const auto lists = RE::ProcessLists::GetSingleton();
			const auto keyword = CommandKeyword();
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (!lists || !keyword) {
				return out;
			}
			const auto companions = RE::TESForm::GetFormByID<RE::TESFaction>(COMPANION_FACTION);
			for (const auto& handle : lists->highActorHandles) {
				const auto actor = handle.get();
				if (!actor || actor.get() == player || actor->IsDead(false) || actor->IsDeleted() || actor->IsDisabled() || Puppets::IsPuppet(actor.get())) {
					continue;
				}
				if (!static_cast<const RE::IKeywordFormBase&>(*actor).HasKeyword(keyword) || (companions && actor->IsInFaction(companions))) {
					continue;
				}
				const auto bench = BenchOf(*actor);
				if (!bench || !IsWorkbenchAnchor(bench) || !HostsBench(bench) || !Protocol::IsShareableRef(bench->GetFormID())) {
					continue;
				}
				if (const auto session = NpcSync::SessionId(actor->GetFormID()); session != 0) {
					out[bench->GetFormID()].push_back(session);
				}
			}
			return out;
		}

		// A workbench's settlement location, as the engine finds a workshop's (its current location's ancestor with the
		// settlement keyword: the caravan menu's filter asks the same).
		RE::BGSLocation* SettlementOf(const RE::TESObjectREFR* a_ref)
		{
			static REL::Relocation<RE::BGSKeyword**>                                        keyword{ SETTLEMENT_KEYWORD };
			static REL::Relocation<RE::BGSLocation* (*)(RE::BGSLocation*, RE::BGSKeyword*)> find{ FIND_LOCATION_WITH_KEYWORD };
			const auto location = a_ref ? a_ref->GetCurrentLocation() : nullptr;
			return location && *keyword ? find(location, *keyword) : nullptr;
		}

		// Every settlement's workbench in our game (the engine's list of workshops: persistent references, loaded or not).
		std::vector<RE::NiPointer<RE::TESObjectREFR>> AllBenches()
		{
			using AllFn = RE::BSTArray<RE::ObjectRefHandle>& (*)();
			static REL::Relocation<AllFn>                  all{ ALL_WORKSHOPS_ARRAY };
			std::vector<RE::NiPointer<RE::TESObjectREFR>> out;
			for (const auto& handle : all()) {
				if (auto ref = handle.get(); ref && IsWorkbenchAnchor(ref.get())) {
					out.push_back(std::move(ref));
				}
			}
			return out;
		}

		// ---- The host's pieces that have a settler (TakenPieces.h) ----
		//
		// The workshop card (+B309E0, ID 2225003) warns of a piece that wants a settler and has none. It asks for the piece's
		// owner, an actor, with +27FE30 (ID 2190215: the reference's extra data) at +0x1040, and only looks whether there is
		// one. That one call is answered for the host's pieces; nothing else the game asks of an owner is, and no copy is
		// given one.
		constexpr REL::ID        CARD{ 2225003 };
		constexpr std::ptrdiff_t CARD_OWNER_CALL = 0x1040;
		constexpr REL::ID        ACTOR_OWNER{ 2190215 };

		using ActorOwnerFn = RE::Actor* (*)(const RE::ExtraDataList*);
		ActorOwnerFn                             originalActorOwner = nullptr;
		TakenPieces::Book                        hostsTaken;  // a friend's game: as the server told them (main thread)
		TakenPieces::Reporter                    takenSent;  // the host's game (main thread)
		Clock::time_point                        nextTakenRound{};
		Clock::time_point                        nextTakenLook{};
		std::mutex                               takenLock;
		std::vector<const RE::ExtraDataList*>    takenHere;  // those of the open settlement, ascending: only ever compared (takenLock)
		std::atomic<std::uint32_t>               takenYes{ 0 };

		// On the thread that draws the card: no lookup of a form.
		RE::Actor* CardOwnerHook(const RE::ExtraDataList* a_extra)
		{
			const auto owner = originalActorOwner(a_extra);
			if (owner || !a_extra) {
				return owner;
			}
			{
				std::scoped_lock l{ takenLock };
				if (!std::ranges::binary_search(takenHere, a_extra, std::less<>{})) {
					return nullptr;
				}
			}
			++takenYes;
			return RE::PlayerCharacter::GetSingleton();  // the card only asks whether there is one
		}

		void ShowTaken(std::vector<const RE::ExtraDataList*> a_here)
		{
			std::ranges::sort(a_here, std::less<>{});
			std::scoped_lock l{ takenLock };
			takenHere = std::move(a_here);
		}

		// The pieces with a living settler, of each settlement our game runs that is loaded.
		std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> OurTakenPieces()
		{
			static REL::Relocation<ActorOwnerFn>                          ownerOf{ ACTOR_OWNER };
			std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> out;
			for (const auto& bench : AllBenches()) {
				if (!bench || !bench->Get3D() || !TellsOf(bench.get()) || !Protocol::IsShareableRef(bench->GetFormID())) {
					continue;
				}
				auto&      pieces = out[bench->GetFormID()];
				const auto children = bench->extraList ? bench->extraList->GetByType<RE::ExtraLinkedRefChildren>() : nullptr;
				if (!children) {
					continue;
				}
				for (const auto& child : children->linkedChildren) {
					const auto piece = child.keyword && child.keyword->GetFormID() == WORKSHOP_ITEM_KEYWORD ? child.REFR.get() : nullptr;
					if (!piece || !piece->extraList || piece->IsDeleted() || piece->IsDisabled() || IsCopy(piece.get())) {
						continue;
					}
					const auto id = piece->GetFormID();
					const auto owner = Protocol::IsRuntimeRef(id) || Protocol::IsShareableRef(id) ? ownerOf(piece->extraList.get()) : nullptr;
					if (owner && !owner->IsDead(false) && !owner->IsDeleted() && !owner->IsDisabled()) {
						pieces.push_back(id);
					}
				}
			}
			return out;
		}

		// Whether another player's game runs the settlement, the host's or a friend's: what it says of it is shown here.
		bool OthersRun(std::uint32_t a_bench)
		{
			return RunnerOf(a_bench) != 0 ? RuleOn() && HostRules::InSession() && RunByAnother(a_bench) : HostRunsSettlement(a_bench);
		}

		// In workshop mode at a settlement another player's game runs: our copies of the taken pieces they built, and the
		// settlement's own that are taken.
		void LookTaken()
		{
			const auto                            open = OpenBench();
			std::vector<const RE::ExtraDataList*> here;
			if (open != 0 && OthersRun(open)) {
				const auto builder = SharedWorkshop::OwnerOfPlaced(RunnerOf(open), hostId.load());
				for (const auto piece : hostsTaken.Of(open)) {
					RE::NiPointer<RE::TESObjectREFR> ref;
					if (Protocol::IsRuntimeRef(piece)) {
						const auto it = copies.find(WorkshopPower::Key{ builder, piece });
						ref = it != copies.end() ? Live(it->second) : nullptr;
					} else {
						ref.reset(SaveGuard::LookUp<RE::TESObjectREFR>(piece));
					}
					if (ref && ref->extraList) {
						here.push_back(ref->extraList.get());
					}
				}
			}
			ShowTaken(std::move(here));
		}

		void TakenFrame(Clock::time_point a_now)
		{
			if (Tells()) {
				if (a_now >= nextTakenRound) {
					nextTakenRound = a_now + ROSTER_EVERY;
					for (const auto& list : takenSent.Round(OurTakenPieces())) {
						REX::INFO("WorkshopSync: our pieces with a settler at workbench {:08X} told to friends: {}", list.bench, list.pieces.size());
						PushShared(Protocol::Encode(list, Protocol::MessageType::kReportTakenPieces));
					}
				}
			} else {
				takenSent.Forget();  // the rule off, or out of the session: the server forgets ours as the host leaves
			}
			if (originalActorOwner && a_now >= nextTakenLook) {
				nextTakenLook = a_now + OFFER_EVERY;
				LookTaken();
			}
		}

		void TakenForget(bool a_leaving)
		{
			ShowTaken({});
			if (a_leaving) {
				hostsTaken.Clear();
			}
			if (takenSent.Forget() && !a_leaving && Tells()) {
				PushShared(Protocol::Encode(Protocol::TakenPieces{}, Protocol::MessageType::kReportTakenPieces));  // the old world's
			}
			nextTakenRound = {};
		}

		// ---- The host's settlers and their jobs (SettlerJobs.h) ----
		//
		// The workshop card (CARD) names a settler's job: +37D4F0 (ID 2194878), its only caller, at +0x988. It answers from the
		// actor's caravan value and the workbench's pieces it owns, 0 to 11 (Protocol::SettlerJob). And the talk of an NPC who can
		// be recruited asks whether they are in WorkshopNPCFaction, by the game's GetInFaction condition (+59DF90, ID 2203813),
		// which the recruiter's scripts alone put them in. Both are answered here in a friend's game, for the host's settlers;
		// nothing is given to the actors, which the friend's save would keep.
		constexpr std::ptrdiff_t CARD_JOB_CALL = 0x988;
		constexpr REL::ID        SETTLER_JOB{ 2194878 };
		constexpr REL::ID        IN_FACTION_CONDITION{ 2203813 };
		constexpr std::uint32_t  WORKSHOP_NPC_FACTION = 0x000337F3;
		constexpr auto           RECRUITS_EVERY = std::chrono::seconds(1);
		constexpr int            ALL_BENCHES_EVERY = 5;  // rounds: the settlements that aren't loaded are looked at this seldom

		using SettlerJobFn = std::uint8_t (*)(RE::Actor*);
		SettlerJobFn                                               originalSettlerJob = nullptr;
		RE::SCRIPT_FUNCTION::ConditionFunction_t*                  originalInFaction = nullptr;
		SettlerJobs::Book                                          hostsJobs;  // a friend's game: as the server told them (main thread)
		SettlerJobs::Reporter                                      jobsSent;   // the host's game (main thread)
		Clock::time_point                                          nextJobsRound{};
		Clock::time_point                                          nextJobsLook{};
		Clock::time_point                                          nextRecruitsLook{};
		bool                                                       jobsStale = false;  // told, then the rule went off: the server may still keep it
		int                                                        jobsRounds = 0;
		std::mutex                                                 jobsLock;       // the two below, which the hooks read on any thread
		std::vector<std::pair<const RE::Actor*, std::uint8_t>>     jobsHere;       // the open settlement's, ascending: only ever compared
		std::vector<std::uint32_t>                                 recruitedHere;  // our game's form ids, ascending
		std::atomic<const void*>                                   recruitFaction{ nullptr };  // WorkshopNPCFaction while there are any
		std::atomic<std::uint32_t>                                 jobsYes{ 0 };
		std::atomic<std::uint32_t>                                 recruitedYes{ 0 };

		// On the thread that draws the card: no lookup of a form.
		std::uint8_t CardJobHook(RE::Actor* a_settler)
		{
			const auto                  engine = originalSettlerJob(a_settler);
			std::optional<std::uint8_t> host;
			{
				std::scoped_lock l{ jobsLock };
				const auto       it = std::ranges::lower_bound(jobsHere, a_settler, std::less<>{}, &std::pair<const RE::Actor*, std::uint8_t>::first);
				if (it != jobsHere.end() && it->first == a_settler) {
					host = it->second;
				}
			}
			const auto job = SettlerJobs::CardJob(engine, host);
			if (job != engine) {
				++jobsYes;
			}
			return job;
		}

		bool InFactionHook(RE::ConditionCheckParams& a_params, void* a_first, void* a_second, float& a_result)
		{
			const bool handled = originalInFaction(a_params, a_first, a_second, a_result);
			const auto faction = recruitFaction.load(std::memory_order_acquire);
			if (faction && a_first == faction && a_result == 0.0f && a_params.actionRef) {
				const auto       id = a_params.actionRef->GetFormID();
				std::scoped_lock l{ jobsLock };
				if (std::ranges::binary_search(recruitedHere, id)) {
					a_result = 1.0f;
					++recruitedYes;
				}
			}
			return handled;
		}

		// The host's recruits, for the condition: the plugins' own NPCs, since the runtime ones' copies are in the faction by
		// the roll (NpcRoll::Shared). Not one of the companions' kind: a friend's own may be travelling with them. Looked up again
		// every RECRUITS_EVERY: most of them (Sheffield too) are no form of ours until their cell is loaded.
		void ShowRecruited()
		{
			std::vector<std::uint32_t> here;
			for (const auto settler : hostsJobs.Recruited()) {
				const auto local = NpcSync::LocalRef(settler);
				const auto actor = local != 0 ? SaveGuard::LookUp<RE::Actor>(local) : nullptr;
				if (actor && !Spawns::IsCompanionKind(actor)) {
					here.push_back(local);
				}
			}
			std::ranges::sort(here);
			const void* faction = here.empty() ? nullptr : RE::TESForm::GetFormByID<RE::TESFaction>(WORKSHOP_NPC_FACTION);
			{
				std::scoped_lock l{ jobsLock };
				recruitedHere = std::move(here);
			}
			recruitFaction.store(faction, std::memory_order_release);
		}

		// The living settlers of each settlement our game runs, the ones that aren't loaded when a_all.
		std::unordered_map<std::uint32_t, SettlerJobs::List> OurJobs(bool a_all)
		{
			static REL::Relocation<SettlerJobFn>                 jobOf{ SETTLER_JOB };
			std::unordered_map<std::uint32_t, SettlerJobs::List> out;
			const auto                                           settlers = RE::TESForm::GetFormByID<RE::TESFaction>(WORKSHOP_NPC_FACTION);
			if (!settlers) {
				return out;
			}
			for (const auto& bench : AllBenches()) {
				const bool loaded = bench && bench->Get3D();
				if (!bench || !(loaded || a_all) || !Protocol::IsShareableRef(bench->GetFormID())) {
					continue;
				}
				auto& list = out[bench->GetFormID()];
				if (!TellsOf(bench.get())) {
					continue;  // none of ours: one told before, and lost since, is told empty
				}
				const auto children = bench->extraList ? bench->extraList->GetByType<RE::ExtraLinkedRefChildren>() : nullptr;
				if (!children) {
					continue;
				}
				for (const auto& child : children->linkedChildren) {
					const auto ref = child.keyword && child.keyword->GetFormID() == WORKSHOP_ITEM_KEYWORD ? child.REFR.get() : nullptr;
					const auto actor = ref ? ref->As<RE::Actor>() : nullptr;  // (a turret is one too: not in the faction)
					if (!actor || actor->IsDeleted() || actor->IsDead(false) || Puppets::IsPuppet(actor) || !actor->IsInFaction(settlers)) {
						continue;
					}
					if (const auto session = NpcSync::SessionId(actor->GetFormID()); session != 0) {
						list.push_back({ session, loaded ? jobOf(actor) : Protocol::SettlerJob::JOB_UNKNOWN });
					}
				}
			}
			return out;
		}

		// In workshop mode at a settlement another player's game runs: its settlers there, as our actors.
		void LookJobs()
		{
			const auto                                             open = OpenBench();
			std::vector<std::pair<const RE::Actor*, std::uint8_t>> here;
			if (open != 0 && OthersRun(open)) {
				for (const auto& entry : hostsJobs.Of(open)) {
					const auto local = NpcSync::LocalRef(entry.settler);
					if (const auto actor = local != 0 ? SaveGuard::LookUp<RE::Actor>(local) : nullptr) {
						here.emplace_back(actor, entry.job);
					}
				}
			}
			std::ranges::sort(here, std::less<>{}, &std::pair<const RE::Actor*, std::uint8_t>::first);
			std::scoped_lock l{ jobsLock };
			jobsHere = std::move(here);
		}

		void JobsFrame(Clock::time_point a_now)
		{
			if (Tells()) {
				if (a_now >= nextJobsRound) {
					nextJobsRound = a_now + ROSTER_EVERY;
					if (std::exchange(jobsStale, false)) {
						PushShared(Protocol::Encode(Protocol::SettlerJobs{}, Protocol::MessageType::kReportSettlerJobs));
					}
					for (const auto& list : jobsSent.Round(OurJobs(jobsRounds++ % ALL_BENCHES_EVERY == 0))) {
						REX::INFO("WorkshopSync: our settlers and their jobs at workbench {:08X} told to friends: {}", list.bench, list.settlers.size());
						PushShared(Protocol::Encode(list, Protocol::MessageType::kReportSettlerJobs));
					}
				}
			} else {
				// The rule off, or out of the session. The server forgets ours as the host leaves, but not for the rule: once we
				// serve again it is told to, before the lists.
				jobsStale = jobsSent.Forget() || jobsStale;
				jobsRounds = 0;
			}
			if (originalSettlerJob && a_now >= nextJobsLook) {
				nextJobsLook = a_now + OFFER_EVERY;
				LookJobs();
			}
			if (originalInFaction && a_now >= nextRecruitsLook && hostsJobs.Benches() != 0) {
				nextRecruitsLook = a_now + RECRUITS_EVERY;
				ShowRecruited();
			}
		}

		void JobsForget(bool a_leaving)
		{
			{
				std::scoped_lock l{ jobsLock };
				jobsHere.clear();
			}
			if (a_leaving) {
				hostsJobs.Clear();
			}
			ShowRecruited();
			if (jobsSent.Forget() && !a_leaving && Tells()) {
				PushShared(Protocol::Encode(Protocol::SettlerJobs{}, Protocol::MessageType::kReportSettlerJobs));  // the old world's
			}
			nextJobsRound = {};
			jobsRounds = 0;
		}

		// The workbench of the settlement at that location, if any.
		RE::NiPointer<RE::TESObjectREFR> BenchAt(const RE::BGSLocation* a_location)
		{
			if (!a_location) {
				return {};
			}
			for (auto& bench : AllBenches()) {
				if (SettlementOf(bench.get()) == a_location) {
					return bench;
				}
			}
			return {};
		}

		std::uint8_t OurLocalLeader()
		{
			static REL::Relocation<RE::BGSPerk**> perk{ LOCAL_LEADER_PERK };
			const auto                           player = RE::PlayerCharacter::GetSingleton();
			return player && *perk ? player->GetPerkRank(*perk) : 0;
		}

		// The host's own game: every settlement our player owns, and our Local Leader rank, told on a change.
		void SettlementsRound(Clock::time_point a_now)
		{
			if (a_now < nextSettlementsRound) {
				return;
			}
			nextSettlementsRound = a_now + SETTLEMENTS_EVERY;
			std::vector<std::uint32_t> owned;
			for (const auto& bench : AllBenches()) {
				if (HostsBench(bench.get())) {
					owned.push_back(bench->GetFormID());
				}
			}
			if (owned.size() > Protocol::MAX_HOST_SETTLEMENTS && owned.size() != settlementsCutWarned) {
				settlementsCutWarned = owned.size();
				REX::WARN("WorkshopSync: we own {} settlements, {} over the limit of {} are not told to friends", owned.size(), owned.size() - Protocol::MAX_HOST_SETTLEMENTS, Protocol::MAX_HOST_SETTLEMENTS);
			}
			if (const auto told = settlementsSent.Round(std::move(owned), OurLocalLeader())) {
				REX::INFO("WorkshopSync: our settlements told to friends: {} (Local Leader {})", told->benches.size(), told->localLeader);
				PushShared(Protocol::Encode(*told, Protocol::MessageType::kReportHostSettlements));
			}
		}

		// Whether workshop mode is kept shut at the workbench for our player (SharedWorkshop::RefusesBench). Any thread.
		bool RefusesOpening(std::uint32_t a_bench)
		{
			SharedWorkshop::BenchDoor door;
			door.friendsGame = friendsGame.load();
			door.mayBuild = mayBuild.load();
			if (a_bench == 0 || !door.friendsGame || door.mayBuild) {
				return false;  // (the lock only where it can matter)
			}
			std::scoped_lock l{ hostOwnedLock };
			door.hostSaysOwned = std::ranges::binary_search(hostOwned, a_bench);
			return SharedWorkshop::RefusesBench(door);
		}

		// Workshop mode open at a settlement of the host's where our player may not build (the right taken away meanwhile, or
		// workshop mode opened before we were in the session): left, as the player leaves it, and said once. The main thread.
		constexpr auto    DOOR_EXIT_EVERY = std::chrono::seconds(2);  // asked again if the engine didn't leave it by then
		Clock::time_point nextDoorExit{};
		std::uint32_t     doorExitOf = 0;     // the workbench it was asked for (0: none)
		std::uint32_t     doorExits = 0;      // workshop mode left for the player

		void DoorFrame(Clock::time_point a_now)
		{
			const auto bench = OpenBench();
			if (bench == 0 || !OpenMenus::Open(OpenMenus::Menu::kWorkshop) || !RefusesOpening(bench)) {
				doorExitOf = 0;
				return;
			}
			if (doorExitOf == bench && a_now < nextDoorExit) {
				return;
			}
			nextDoorExit = a_now + DOOR_EXIT_EVERY;
			if (std::exchange(doorExitOf, bench) != bench) {
				++doorExits;
				REX::INFO("WorkshopSync: workshop mode at the host's workbench {:08X} is left: the host hasn't let our player build there", bench);
				Hud::Notify(Text::Get("workshop.shared.no_right"));
			}
			RE::Workshop::RequestExitWorkshop(false);
		}

		// ---- Whose game runs each settlement (SettlementRunners.h) ----
		//
		// Every game, the host's too, tells the settlements its player owns; the server answers with those a friend's game runs.
		// At one our game runs, what our player built before the session is told to the others (SharesBuiltAt). At one another
		// player runs, our own pieces are put away (PutAwayFrame), and the host's game says and serves nothing there though its
		// player may own it by now (HostsBench).

		SettlementRunners::Reporter ownSent;           // what the server was told that our player owns
		Clock::time_point           nextOwnRound{};
		std::set<std::uint32_t>     unplacedSaid;      // workbenches whose missing place the log has named. The main thread
		std::mutex                  runnersLock;
		SettlementRunners::Table    runners;           // under runnersLock
		bool                        lookAgain = false;  // the attached cells are looked over again for what our player built

		std::uint32_t RunnerOf(std::uint32_t a_bench)
		{
			std::scoped_lock l{ runnersLock };
			return runners.Of(a_bench);
		}

		bool RunByAnother(std::uint32_t a_bench)
		{
			const auto runner = RunnerOf(a_bench);
			return runner != 0 && runner != ourId;
		}

		bool RunsAny()
		{
			std::scoped_lock l{ runnersLock };
			return runners.RunsAny(ourId);
		}

		std::size_t RunnersKnown()
		{
			std::scoped_lock l{ runnersLock };
			return runners.Size();
		}

		bool SharesBuiltAt(std::uint32_t a_bench)
		{
			return SettlementRunners::SharesOlder(RunnerOf(a_bench), ourId, BuiltWalk::Shares(hosting, HostRules::Get()) && !PutsAwayAt(a_bench));
		}

		bool HostsBench(RE::TESObjectREFR* a_bench)
		{
			return OwnBench(a_bench) && RunnerOf(a_bench->GetFormID()) == 0;
		}

		// As the server judges our word on it (SettlementRunners::Speaks).
		bool TellsOf(RE::TESObjectREFR* a_bench)
		{
			return OwnBench(a_bench) && SettlementRunners::Speaks(RunnerOf(a_bench->GetFormID()), ourId, hosting);
		}

		bool Tells()
		{
			return Serves() || (RuleOn() && HostRules::InSession() && RunsAny());
		}

		// Where a workbench stands, loaded or not. The engine takes the parent cell from a reference whose cell unloads, a persistent
		// one's too (+4E8760, ID 2200617: SetParentCell(null), slot BF, +517350, ID 2201169); the cell it is saved with is still
		// known then (slot BE, +517320, ID 2201168): for one outside its worldspace's persistent cell, which names the worldspace.
		Protocol::OwnSettlement PlaceOfBench(const RE::TESObjectREFR& a_bench)
		{
			const auto  parent = a_bench.GetParentCell();
			const auto  cell = parent ? parent : a_bench.GetSaveParentCell();
			const auto& at = a_bench.data.location;
			const bool  inside = cell && cell->IsInterior();
			return { a_bench.GetFormID(), inside ? cell->GetFormID() : 0, !inside && cell && cell->worldSpace ? cell->worldSpace->GetFormID() : 0, at.x, at.y, at.z };
		}

		void OwnSettlementsRound(Clock::time_point a_now)
		{
			if (a_now < nextOwnRound || !RuleOn() || !HostRules::InSession()) {
				return;
			}
			nextOwnRound = a_now + SETTLEMENTS_EVERY;
			std::vector<Protocol::OwnSettlement> owned;
			for (const auto& bench : AllBenches()) {
				if (OwnBench(bench.get())) {
					owned.push_back(PlaceOfBench(*bench));
				}
			}
			const auto told = ownSent.Round(std::move(owned), a_now);
			for (const auto bench : ownSent.Unplaced()) {
				if (unplacedSaid.insert(bench).second) {
					REX::WARN("WorkshopSync: our settlement of workbench {:08X} has no place to read yet: the list of ours waits for it, {} s at most", bench, SettlementRunners::Reporter::HOLD.count());
				}
			}
			if (told) {
				REX::INFO("WorkshopSync: the settlements our player owns, told to the server: {}", told->owned.size());
				PushShared(Protocol::Encode(*told));
			}
		}

		// What the hooks read: the host's settlements as heard.
		void PublishHostSettlements()
		{
			{
				std::scoped_lock l{ hostOwnedLock };
				hostOwned = hostSettlements.Owned();
			}
			const auto rank = hostSettlements.LocalLeader();
			hostRank.store(rank ? static_cast<int>(*rank) : -1, std::memory_order_release);
		}

		// Whether a plugin's NPC (or any other) is another player's game's to send anywhere (SettlerTransfers::Theirs): a
		// friend's companion, or a settler the host's game names at its settlements (a friend's game under the rule) unless it
		// is our player's own companion. Main thread.
		bool IsTheirs(std::uint32_t a_id, std::uint32_t a_session)
		{
			const bool friends = Companions::FollowsFriend(a_id);
			const bool named = !friends && a_session != 0 && HandsOver() && roster.Names(a_session);
			return SettlerTransfers::Theirs(friends, named && Companions::Ours(a_id), named);
		}

		// The same, every one of them loaded or not, as our game's ids, for the hooks' view. Main thread.
		std::vector<std::uint32_t> TheirNpcs()
		{
			auto out = Companions::FriendsCompanions();
			if (HandsOver()) {
				for (const auto settler : roster.Named()) {
					if (const auto local = NpcSync::LocalRef(settler); local != 0 && SettlerTransfers::Theirs(false, Companions::Ours(local), true)) {
						out.push_back(local);
					}
				}
			}
			return out;
		}

		// The main thread, every frame of a session: the hooks' view (hookView). In workshop mode at a settlement while requests
		// are handed over, the runtime NPCs loaded (and the one our player commands) with the session's facts of each; anywhere
		// else the hooks pass every command on without a look at a settler, so none are named. Everywhere, the plugins' NPCs
		// another player's game holds (TheirNpcs): a settlement menu our dialogue opens for one of them is kept from our scripts.
		void PublishHookView()
		{
			const bool                                 handsOver = HandsOver();
			const auto                                 bench = OpenBench();
			const bool                                 runs = bench != 0 && HostRunsSettlement(bench);
			std::vector<SettlerRequests::HookView::Npc> runtime;
			if (handsOver && bench != 0) {
				const auto name = [&](const RE::Actor* a_actor) {
					const auto id = a_actor ? a_actor->GetFormID() : 0;
					if (Protocol::IsSpawnRef(id)) {  // (one named twice is harmless: the view finds either)
						runtime.push_back({ id, NpcSync::SessionId(id) != 0, Spawns::CopyIdOf(id) != 0 });
					}
				};
				if (const auto player = RE::PlayerCharacter::GetSingleton()) {
					name(player->actorDoingPlayerCommand.get().get());
				}
				if (const auto lists = RE::ProcessLists::GetSingleton()) {
					for (const auto* handles : { &lists->highActorHandles, &lists->middleHighActorHandles }) {
						for (const auto& handle : *handles) {
							name(handle.get().get());
						}
					}
				}
			}
			auto theirs = TheirNpcs();
			std::scoped_lock l{ hookViewLock };
			hookView.Set(handsOver, bench, runs, std::move(runtime), std::move(theirs));
		}

		void SettlersFrame(Clock::time_point a_now)
		{
			OwnSettlementsRound(a_now);
			if (Serves()) {
				SettlementsRound(a_now);
				if (a_now >= nextRosterRound) {
					nextRosterRound = a_now + ROSTER_EVERY;
					auto ours = OurSettlers();
					for (const auto& [bench, settlers] : ours) {
						if (settlers.size() > Protocol::MAX_BENCH_SETTLERS && settlersCutWarned.insert(bench).second) {
							REX::WARN("WorkshopSync: workbench {:08X} has {} settlers, {} over the limit of {} are not named to friends", bench, settlers.size(), settlers.size() - Protocol::MAX_BENCH_SETTLERS, Protocol::MAX_BENCH_SETTLERS);
						}
					}
					for (auto& list : rosterSent.Round(std::move(ours), a_now)) {
						REX::INFO("WorkshopSync: our settlers at workbench {:08X} told to friends: {}", list.bench, list.settlers.size());
						PushShared(Protocol::Encode(list, Protocol::MessageType::kReportSettlers));
					}
				}
			} else if (rosterSent.Benches() > 0) {
				rosterSent.Forget();  // the rule off, or out of the session: the server forgets ours as the host leaves
			}
			if (!Serves() && settlementsSent.Told() > 0) {
				settlementsSent.Forget();
			}
			OfferFrame(a_now);
			TakenFrame(a_now);
			JobsFrame(a_now);
			PublishHookView();
		}

		void SettlersForget(bool a_leaving)
		{
			ownSent.Forget();  // told again, of the world loaded or in the next session
			nextOwnRound = {};
			if (a_leaving) {
				std::scoped_lock l{ runnersLock };
				runners.Clear();
			}
			Offer({});
			TakenForget(a_leaving);
			JobsForget(a_leaving);
			{
				std::scoped_lock l{ hookViewLock };
				hookView.Clear();
			}
			hostRunsOpen.store(0, std::memory_order_release);
			if (a_leaving) {
				roster.Clear();
				rosterSent.Forget();
				hostSettlements.Clear();
				PublishHostSettlements();
				settlementsSent.Forget();
				return;
			}
			settlementsSent.Reload();  // our world's settlements are told again at the next round ("none", if it owns none)
			nextSettlementsRound = {};
			// Our world was loaded: the host's game's settlers named before are the old world's.
			if (Serves() && rosterSent.Benches() > 0) {
				PushShared(Protocol::Encode(Protocol::BenchSettlers{}, Protocol::MessageType::kReportSettlers));
			}
			rosterSent.Forget();
			nextRosterRound = {};
		}

		// What our player's settler is told to use (SettlerRequests::Target).
		SettlerRequests::Target TargetKind(const RE::TESObjectREFR& a_target, std::uint32_t a_bench)
		{
			const auto id = a_target.GetFormID();
			if (IsCopy(&a_target)) {
				if (!KeyOfCopy(id)) {
					return SettlerRequests::Target::kCopy;
				}
				std::scoped_lock l{ copyIdsLock };
				return HostsCopy(id) && copyBenches.Of(id) == a_bench ? SettlerRequests::Target::kHostsPiece : SettlerRequests::Target::kCopy;
			}
			return Protocol::IsRuntimeRef(id) ? SettlerRequests::Target::kOwn : SettlerRequests::Target::kPlaced;
		}

		// What the workshop's script does first when a settler in command mode is given a piece (setDoingFavor(False, False)):
		// the settler's command mode ends. The script doesn't run for a command kept from it, so the plugin ends the mode, a
		// frame later (the engine's give-command still reads its commanded actor after the event). The actor is looked up
		// again then: gone, or without an AI process (unloaded), nothing is done.
		void EndCommandLater(RE::TESObjectREFR& a_settler)
		{
			MainThread::Post([handle = a_settler.GetHandle()]() {
				const auto ref = handle.get();
				const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
				if (!actor || actor->IsDeleted() || actor->IsDisabled() || !actor->currentProcess) {
					return;
				}
				using func_t = void (*)(RE::Actor*, bool, bool);
				static REL::Relocation<func_t> func{ SET_COMMAND_STATE };
				func(actor, false, false);
			});
		}

		// Our player, in command mode, gave a settler a piece. Whether the command is kept from our game's scripts: asked of
		// the host's game, or refused with a notice (SettlerRequests::OnGive); nothing is assigned here then. The main thread
		// (the hook's own call there, or PostGive).
		bool GiveSettler(RE::TESObjectREFR& a_settler, RE::TESObjectREFR& a_target, std::uint32_t a_bench)
		{
			MainThread::Assert("WorkshopSync::GiveSettler");
			const auto settlerId = a_settler.GetFormID();
			const auto targetId = a_target.GetFormID();
			SettlerRequests::Given given;
			given.command = SettlerRequests::COMMAND_ASSIGN;
			given.hasTarget = true;
			given.handsOver = HandsOver();  // (posted from the hook a frame ago: the session may have gone since)
			given.bench = a_bench;  // where the command was given (workshop mode may have closed since a posted one)
			given.hostRuns = given.bench != 0 && HostRunsSettlement(given.bench);
			const auto session = a_settler.As<RE::Actor>() ? NpcSync::SessionId(settlerId) : 0;
			given.settlerShared = session != 0;
			given.settlerCopy = Spawns::CopyIdOf(settlerId) != 0;
			given.target = TargetKind(a_target, given.bench);
			given.editAllowed = EditAllowed();
			given.pending = requests.IsPending(settlerId);
			const auto decision = SettlerRequests::OnGive(given);
			if (decision.give == SettlerRequests::Give::kEngine) {
				return false;
			}
			EndCommandLater(a_settler);
			if (decision.give == SettlerRequests::Give::kRefuse) {
				++assignsNotAsked;
				REX::INFO("WorkshopSync: our player's job at {:08X} for the settler {:08X} at workbench {:08X} is neither given here nor asked of the host ({})", targetId, settlerId,
					given.bench, decision.notice);
				Hud::Notify(Text::Get(decision.notice));
				return true;
			}
			Protocol::WorkshopRequest request;
			request.seq = 1;  // the real number once the request is known to be sendable
			request.op = Protocol::WorkshopRequestOp::kAssign;
			request.workshop = given.bench;
			const auto key = KeyOfCopy(targetId);
			request.target = given.target == SettlerRequests::Target::kHostsPiece && key ? key->second : targetId;  // the host's own reference
			request.settler = session;
			const auto seq = Protocol::IsValid(request) ? requests.Open(Protocol::WorkshopRequestOp::kAssign, settlerId, given.bench, Clock::now()) : std::nullopt;
			if (!seq) {
				++assignsNotAsked;
				Hud::Notify(Text::Get("workshop.shared.assign_refused"));
				return true;
			}
			request.seq = *seq;
			PushShared(request);
			++assignsAsked;
			REX::INFO("WorkshopSync: our player's job for the settler {:08X} (the session's {:08X}) at the host's {:08X} (ours {:08X}), workbench {:08X}, asked of the host as request {} (nothing assigned here)",
				settlerId, session, request.target, targetId, given.bench, *seq);
			return true;
		}

		// Off the main thread: whether the give-command may go on to the engine at once, from the hooks' view and the locked copy
		// sets alone (SettlerRequests::PassesNow): false keeps it for the main thread to decide (PostGive).
		bool GivePassesNow(const RE::TESObjectREFR& a_settler, const RE::TESObjectREFR& a_target, std::uint32_t a_bench)
		{
			SettlerRequests::Given given;
			given.command = SettlerRequests::COMMAND_ASSIGN;
			given.hasTarget = true;
			given.bench = a_bench;
			given.editAllowed = EditAllowed();
			// What the rules ask of the target is only whether it is a copy (kHostsPiece and kCopy alike keep the event): the
			// copy set, under its lock. kOwn stands for every other.
			given.target = IsCopy(&a_target) ? SettlerRequests::Target::kCopy : SettlerRequests::Target::kOwn;
			std::optional<bool>                           runs;
			std::optional<SettlerRequests::HookView::Npc> settler;
			{
				std::scoped_lock l{ hookViewLock };
				given.handsOver = hookView.HandsOver();
				runs = hookView.HostRuns(given.bench);
				settler = hookView.Settler(a_settler.GetFormID(), a_settler.As<RE::Actor>() != nullptr);
			}
			given.hostRuns = runs.value_or(false);
			given.settlerShared = settler && settler->shared;
			given.settlerCopy = settler && settler->copy;
			return SettlerRequests::PassesNow(given, runs.has_value(), settler.has_value());
		}

		// A command kept from the engine off the main thread, decided there: dropped if a load came between or either reference
		// changed; else GiveSettler as ever, and where that finds the game's own path after all (the view was a frame old), the
		// engine's event sent then, as the hook would have (the scripts get it a frame later).
		void PostGive(const RE::NiPointer<RE::TESObjectREFR>& a_actor, const RE::NiPointer<RE::TESObjectREFR>& a_target, std::uint32_t a_command, std::uint32_t a_bench)
		{
			const auto actorId = a_actor->GetFormID();
			const auto actorBase = a_actor->GetObjectReference();
			const auto targetId = a_target->GetFormID();
			const auto targetBase = a_target->GetObjectReference();
			const auto generation = loadGeneration.load();
			if (settlerPosted.fetch_add(1) < 4) {
				REX::INFO("WorkshopSync: our player's job at {:08X} for {:08X} came off the main thread: decided there, at the next frame", targetId, actorId);
			}
			MainThread::Post([actor = a_actor, target = a_target, a_command, a_bench, actorId, actorBase, targetId, targetBase, generation]() mutable {
				const bool sameWorld = generation == loadGeneration.load();
				const bool actorSame = sameWorld && StillSame(actor.get(), actorId, actorBase, true);
				if (!actorSame || !StillSame(target.get(), targetId, targetBase, true)) {
					++assignsNotAsked;
					if (actorSame) {
						EndCommandLater(*actor);  // only the piece went: the settler's command mode ends, as our scripts' own first step would
					}
					if (settlerDropped.fetch_add(1) < 4) {
						REX::INFO("WorkshopSync: our player's job at {:08X} for {:08X} dropped: a load came between, or one of them went, before the main thread ran it", targetId, actorId);
					}
					return;
				}
				if (!HandsOver()) {
					// The hook kept it while requests were handed over (the view said so): the session, or the host's game, went
					// since. Neither asked nor given here (our scripts never get a job our player gave at the host's settlement).
					++assignsNotAsked;
					settlerDropped.fetch_add(1);
					EndCommandLater(*actor);
					REX::INFO("WorkshopSync: our player's job at {:08X} for {:08X} dropped: the host's game went before the main thread ran it", targetId, actorId);
					Hud::Notify(Text::Get("workshop.shared.assign_host_away"));
					return;
				}
				if (GiveSettler(*actor, *target, a_bench)) {
					return;
				}
				if (++settlerLate <= 4) {
					REX::INFO("WorkshopSync: our player's job at {:08X} for {:08X} is our game's own after all: its event sent to our scripts now", targetId, actorId);
				}
				originalGiveCommand(actor, target, a_command);
			});
		}

		// PlayerCharacter's give-command's call of the event's sender, in both games. Only workshop mode's assignment at a
		// settlement the host's game runs is kept from the scripts; everything else goes on as the game has it. On the main
		// thread (a command outside workshop mode, the player's activation) decided at once; on any other (workshop mode's
		// Accept, the UI's thread: the rig, 2026-11-12) passed on at once only where the view says it is the game's own,
		// else kept and decided on the main thread (PostGive).
		void GiveCommandHook(RE::NiPointer<RE::TESObjectREFR>& a_actor, RE::NiPointer<RE::TESObjectREFR>& a_target, std::uint32_t a_command)
		{
			if (a_command == SettlerRequests::COMMAND_ASSIGN && a_actor && a_target) {
				if (MainThread::IsMain()) {
					if (HandsOver() && GiveSettler(*a_actor, *a_target, OpenBench())) {
						return;
					}
				} else if (const auto bench = OpenBench(); !GivePassesNow(*a_actor, *a_target, bench)) {
					PostGive(a_actor, a_target, a_command, bench);
					return;
				}
			}
			originalGiveCommand(a_actor, a_target, a_command);
		}

		// Our player's pick in a settlement menu: the caravan menu of workshop mode's Supply Line or Move, or the one a dialogue,
		// a scene or a companion's dismissal opens (the same menu, SettlerTransfers.h). For a settler at a settlement the host's
		// game runs, asked of the host's game, or refused here; for another player's NPC anywhere, refused here; nothing is sent
		// anywhere by our game. False: the game's own path. The main thread (the hook's own call there, or PostPick).
		bool PickTransfer(RE::TESObjectREFR& a_settler, RE::BGSLocation* a_location, SettlerTransfers::Action a_action, std::uint32_t a_bench, bool a_listedFromHost)
		{
			MainThread::Assert("WorkshopSync::PickTransfer");
			const auto              settlerId = a_settler.GetFormID();
			SettlerTransfers::Picked picked;
			picked.action = a_action;
			picked.bench = a_bench;  // where the pick was made (workshop mode may have closed since a posted one)
			picked.hostRuns = picked.bench != 0 && HostRunsSettlement(picked.bench);
			const auto session = a_settler.As<RE::Actor>() ? NpcSync::SessionId(settlerId) : 0;
			picked.settlerShared = session != 0;
			picked.settlerCopy = Spawns::CopyIdOf(settlerId) != 0;
			picked.theirs = IsTheirs(settlerId, session);
			const auto location = a_location ? a_location->GetFormID() : 0;
			picked.destination = location != 0 && (location >> 24) != 0xFF;
			picked.editAllowed = EditAllowed();
			picked.pending = requests.IsPending(settlerId);
			picked.listedFromHost = a_listedFromHost;
			picked.handsOver = HandsOver();
			const auto decision = SettlerTransfers::OnPick(picked);
			if (decision.pick == SettlerTransfers::Pick::kEngine) {
				return false;
			}
			if (decision.pick == SettlerTransfers::Pick::kRefuse && decision.notice == SettlerTransfers::SEND_THEIRS) {
				++theirsKept;
				REX::INFO("WorkshopSync: our game's settlement menu picked {:08X} for {:08X} (another player's: {}; workbench {:08X}): not sent to our scripts, the NPC stays where its own game has it",
					location, settlerId, picked.settlerCopy ? "our copy of their runtime NPC" : Companions::FollowsFriend(settlerId) ? "a friend's companion" : "a settler the host's game names", picked.bench);
				Hud::Notify(Text::Get(decision.notice));
				return true;
			}
			if (decision.pick == SettlerTransfers::Pick::kRefuse) {
				++transfersNotAsked;
				REX::INFO("WorkshopSync: our player's {} for the settler {:08X} at workbench {:08X} to {:08X} is neither sent here nor asked of the host ({})",
					Protocol::OpName(SettlerTransfers::OpOf(a_action)), settlerId, picked.bench, location, decision.notice);
				Hud::Notify(Text::Get(decision.notice));
				return true;
			}
			Protocol::WorkshopRequest request;
			request.seq = 1;  // the real number once the request is known to be sendable
			request.op = SettlerTransfers::OpOf(a_action);
			request.workshop = picked.bench;
			request.target = location;
			request.settler = session;
			const auto seq = Protocol::IsValid(request) ? requests.Open(request.op, settlerId, picked.bench, Clock::now()) : std::nullopt;
			if (!seq) {
				++transfersNotAsked;
				Hud::Notify(Text::Get("workshop.shared.transfer_refused"));
				return true;
			}
			request.seq = *seq;
			PushShared(request);
			++transfersAsked;
			REX::INFO("WorkshopSync: our player's {} for the settler {:08X} (the session's {:08X}) at workbench {:08X} to location {:08X} asked of the host as request {} (nothing sent here)",
				Protocol::OpName(request.op), settlerId, session, picked.bench, location, *seq);
			return true;
		}

		SettlerTransfers::Action ActionOfKeyword(const RE::BGSKeyword* a_keyword)
		{
			static REL::Relocation<const RE::BGSKeyword**> supply{ SUPPLY_ACTION_KEYWORD };
			static REL::Relocation<const RE::BGSKeyword**> move{ MOVE_ACTION_KEYWORD };
			if (a_keyword == nullptr) {
				return SettlerTransfers::Action::kNone;
			}
			return a_keyword == *supply ? SettlerTransfers::Action::kSupplyLine : a_keyword == *move ? SettlerTransfers::Action::kMove : SettlerTransfers::Action::kNone;
		}

		// Off the main thread: whether the caravan menu's pick may go on to the engine at once, from the hooks' view alone
		// (SettlerTransfers::PassesNow): false keeps it for the main thread to decide (PostPick).
		bool PickPassesNow(const RE::TESObjectREFR& a_settler, const RE::BGSLocation* a_location, SettlerTransfers::Action a_action, std::uint32_t a_bench, bool a_listedFromHost)
		{
			SettlerTransfers::Picked picked;
			picked.action = a_action;
			picked.bench = a_bench;
			const auto location = a_location ? a_location->GetFormID() : 0;
			picked.destination = location != 0 && (location >> 24) != 0xFF;
			picked.editAllowed = EditAllowed();
			picked.listedFromHost = a_listedFromHost;
			std::optional<bool>                           runs;
			std::optional<SettlerRequests::HookView::Npc> settler;
			{
				std::scoped_lock l{ hookViewLock };
				picked.handsOver = hookView.HandsOver();
				runs = hookView.HostRuns(a_bench);
				settler = hookView.Settler(a_settler.GetFormID(), a_settler.As<RE::Actor>() != nullptr);
			}
			picked.hostRuns = runs.value_or(false);
			picked.settlerShared = settler && settler->shared;
			picked.settlerCopy = settler && settler->copy;
			picked.theirs = settler && settler->theirs;
			return SettlerTransfers::PassesNow(picked, runs.has_value(), settler.has_value());
		}

		// A pick kept from the engine off the main thread, decided there as PostGive decides a command: dropped if a load came
		// between, the settler changed or the location is no longer that form; dropped too when it was workshop mode's Supply
		// Line or Move at a settlement while the rule handed requests over and the host's game went since (unless the list was
		// the host's: PickTransfer refuses that with its own notice); else PickTransfer, and where that finds the game's own path
		// after all, the engine's event sent then, as the hook would have.
		void PostPick(const RE::NiPointer<RE::TESObjectREFR>& a_npc, RE::BGSLocation* a_location, RE::BGSKeyword* a_keyword, SettlerTransfers::Action a_action,
			std::uint32_t a_bench, bool a_listedFromHost, bool a_askable)
		{
			const auto npcId = a_npc->GetFormID();
			const auto npcBase = a_npc->GetObjectReference();
			const auto locationId = a_location ? a_location->GetFormID() : 0;
			const auto generation = loadGeneration.load();
			if (settlerPosted.fetch_add(1) < 4) {
				REX::INFO("WorkshopSync: our player's {} for {:08X} to {:08X} came off the main thread: decided there, at the next frame", Protocol::OpName(SettlerTransfers::OpOf(a_action)),
					npcId, locationId);
			}
			MainThread::Post([npc = a_npc, a_location, a_keyword, a_action, a_bench, a_listedFromHost, a_askable, npcId, npcBase, locationId, generation] {
				const auto op = Protocol::OpName(SettlerTransfers::OpOf(a_action));
				if (generation != loadGeneration.load() || !StillSame(npc.get(), npcId, npcBase, true) ||
					(a_location && RE::TESForm::GetFormByID(locationId) != a_location)) {
					++transfersNotAsked;
					if (settlerDropped.fetch_add(1) < 4) {
						REX::INFO("WorkshopSync: our player's {} for {:08X} to {:08X} dropped: a load came between, or the settler went, before the main thread ran it", op, npcId, locationId);
					}
					return;
				}
				if (a_askable && !a_listedFromHost && !HandsOver()) {
					++transfersNotAsked;
					settlerDropped.fetch_add(1);
					REX::INFO("WorkshopSync: our player's {} for {:08X} to {:08X} dropped: the host's game went before the main thread ran it", op, npcId, locationId);
					Hud::Notify(Text::Get("workshop.shared.transfer_host_away"));
					return;
				}
				if (PickTransfer(*npc, a_location, a_action, a_bench, a_listedFromHost)) {
					return;
				}
				if (++settlerLate <= 4) {
					REX::INFO("WorkshopSync: our player's {} for {:08X} to {:08X} is our game's own after all: its event sent to our scripts now", op, npcId, locationId);
				}
				originalTransferEvent(&npc, a_location, a_keyword);
			});
		}

		// The caravan menu's pick, in both games: at a settlement the host's game runs, kept from our game's event and asked of
		// the host's; for another player's NPC (any settlement menu: workshop mode's, a dialogue's, a scene's or a dismissed
		// companion's), kept from our game's event; everything else goes on as the game has it. On the main thread decided at
		// once; on any other (a menu's callback may come on the UI's thread, as workshop mode's Accept does) passed on at once
		// only where the view says it is the game's own, else kept and decided on the main thread (PostPick).
		void TransferEventHook(const RE::NiPointer<RE::TESObjectREFR>* a_npc, RE::BGSLocation* a_location, RE::BGSKeyword* a_keyword)
		{
			if (a_npc && *a_npc) {
				const auto action = ActionOfKeyword(a_keyword);
				// (a list from the host's settlements is one of workshop mode's: taken here, once, by its own pick)
				const bool listed = action != SettlerTransfers::Action::kNone && listedFromHost.exchange(false, std::memory_order_acq_rel);
				const auto bench = OpenBench();
				if (MainThread::IsMain()) {
					if (PickTransfer(**a_npc, a_location, action, bench, listed)) {
						return;
					}
				} else if (!PickPassesNow(**a_npc, a_location, action, bench, listed)) {
					bool askable = false;
					{
						std::scoped_lock l{ hookViewLock };
						askable = hookView.HandsOver() && bench != 0 && action != SettlerTransfers::Action::kNone;
					}
					PostPick(*a_npc, a_location, a_keyword, action, bench, listed, askable);
					return;
				}
			}
			originalTransferEvent(a_npc, a_location, a_keyword);
		}

		// The caravan menu's filter for one workshop of the engine's list: the value slot answers for the host while it runs.
		std::int32_t CaravanFilterHook(void* a_context, const void* a_handle)
		{
			if (hostRunsOpen.load(std::memory_order_acquire) != 0) {
				listedFromHost.store(true, std::memory_order_release);
			}
			inCaravanList = true;
			const auto result = originalCaravanFilter(a_context, a_handle);
			inCaravanList = false;
			return result;
		}

		// TESObjectREFR's GetActorValue (a reference that is no actor): inside the caravan menu's filter, at a settlement the
		// host's game runs, a workbench's workshopPlayerOwned is whether the host's player owns it, and 0 for the open workbench
		// (the settler's own: SettlerTransfers::Owned); anything else, the engine's.
		float RefGetValueHook(const RE::ActorValueOwner* a_this, const RE::ActorValueInfo& a_value)
		{
			const float engine = originalRefGetValue(a_this, a_value);
			const auto  open = hostRunsOpen.load(std::memory_order_acquire);
			if (!inCaravanList || open == 0) {
				return engine;
			}
			const auto values = RE::ActorValue::GetSingleton();
			if (!values || &a_value != values->workshopPlayerOwned) {
				return engine;
			}
			const auto ref = reinterpret_cast<const RE::TESObjectREFR*>(reinterpret_cast<std::uintptr_t>(a_this) - VALUE_OWNER_OFFSET);
			const auto id = ref->GetFormID();
			bool       owns = false;
			{
				std::scoped_lock l{ hostOwnedLock };
				owns = std::ranges::binary_search(hostOwned, id);
			}
			listedAnswers.fetch_add(1, std::memory_order_relaxed);
			return SettlerTransfers::Owned(engine, true, open, id, owns);
		}

		// Workshop mode's Supply Line asks for our player's Local Leader rank: at a settlement the host's game runs, the host's.
		std::uint8_t PerkRankHook(RE::Actor* a_actor, RE::BGSPerk* a_perk)
		{
			const auto engine = originalPerkRank(a_actor, a_perk);
			static REL::Relocation<RE::BGSPerk**> localLeader{ LOCAL_LEADER_PERK };
			const bool hostRuns = hostRunsOpen.load(std::memory_order_acquire) != 0 && a_perk != nullptr && a_perk == *localLeader;
			const int  rank = hostRank.load(std::memory_order_acquire);
			if (hostRuns) {
				perkAnswers.fetch_add(1, std::memory_order_relaxed);
			}
			return SettlerTransfers::PerkRank(engine, hostRuns, rank < 0 ? std::nullopt : std::optional<std::uint8_t>{ static_cast<std::uint8_t>(rank) });
		}

		// Supply lines and moves (SettlerTransfers.h): the three calls and the reference's value slot, each checked as 1.11.240
		// has it, all or none (the menus then list and offer what our own game has, as before).
		void InstallTransfers()
		{
			struct Site
			{
				std::uintptr_t at;
				std::uintptr_t target;
				const char*    what;
			};
			const std::array<Site, 3> sites{ {
				{ HookChain::Site(WORKSHOP_MENU.id(), WORKSHOP_MENU_PERK_CALL, GET_PERK_RANK.address()), GET_PERK_RANK.address(), "workshop mode's Supply Line asks for Local Leader" },
				{ HookChain::Site(CARAVAN_MENU_CALL.id(), CARAVAN_FILTER_CALL, CARAVAN_FILTER.address()), CARAVAN_FILTER.address(), "the caravan menu's list calls its filter" },
				{ HookChain::Site(CARAVAN_MENU_CALL.id(), CARAVAN_TRANSFER_CALL, SEND_TRANSFER_EVENT.address()), SEND_TRANSFER_EVENT.address(), "the caravan menu's pick sends the transfer event" },
			} };
			// Each the game's call or another plugin's hook of it (ours then goes in front of it and calls it).
			std::array<HookChain::Found, 3> found{};
			for (std::size_t i = 0; i < sites.size(); ++i) {
				const auto& site = sites[i];
				found[i] = HookChain::AtCall(site.at, site.target);
				if (!found[i].Chains()) {
					REX::WARN("WorkshopSync: {} ({:X}) isn't as 1.11.240 has it (another plugin's patch?); a friend's supply line or move at the host's settlement is not asked of the host",
						site.what, site.at);
					return;
				}
			}
			// The filter hands the value slot the workbench's ActorValueOwner (lea rcx,[rdi+58h]): what RefGetValueHook undoes.
			constexpr std::array<std::uint8_t, 4> OWNER_LEA{ 0x48, 0x8D, 0x4F, static_cast<std::uint8_t>(VALUE_OWNER_OFFSET) };
			if (std::memcmp(reinterpret_cast<const void*>(CARAVAN_FILTER.address() + CARAVAN_FILTER_OWNER_LEA), OWNER_LEA.data(), OWNER_LEA.size()) != 0) {
				REX::WARN("WorkshopSync: the caravan list's filter doesn't hand its workbench's value owner as 1.11.240 does; a friend's supply line or move at the host's settlement is not asked of the host");
				return;
			}
			const auto slot = REF_VALUE_VTABLE.address() + sizeof(void*) * GET_VALUE_SLOT;
			const auto current = *reinterpret_cast<const std::uintptr_t*>(slot);
			// The game's, or another plugin's hook of the slot. Ours calls it and changes only its answer.
			const auto value = HookChain::AtSlot(current, REF_GET_VALUE.address());
			if (!value.Chains()) {
				REX::WARN("WorkshopSync: a reference's GetActorValue (slot {} of {:X}) is {:X}, not 1.11.240's {:X}; a friend's supply line or move at the host's settlement is not asked of the host",
					GET_VALUE_SLOT, REF_VALUE_VTABLE.address(), current, REF_GET_VALUE.address());
				return;
			}
			auto& trampoline = REL::GetTrampoline();
			if (trampoline.free_size() < sites.size() * CALL_STUB) {
				REX::WARN("WorkshopSync: no room for the supply lines' hooks ({} bytes free); a friend's supply line or move at the host's settlement is not asked of the host",
					trampoline.free_size());
				return;
			}
			HookChain::Note(value, "WorkshopSync: a reference's GetActorValue");
			for (std::size_t i = 0; i < sites.size(); ++i) {
				HookChain::Note(found[i], std::format("WorkshopSync: {}", sites[i].what));
			}
			originalRefGetValue = reinterpret_cast<GetValueFn>(current);
			REL::WriteSafeData(slot, reinterpret_cast<std::uintptr_t>(&RefGetValueHook));
			originalPerkRank = reinterpret_cast<PerkRankFn>(trampoline.write_call<5>(sites[0].at, reinterpret_cast<void*>(&PerkRankHook)));
			originalCaravanFilter = reinterpret_cast<CaravanFilterFn>(trampoline.write_call<5>(sites[1].at, reinterpret_cast<void*>(&CaravanFilterHook)));
			originalTransferEvent = reinterpret_cast<TransferEventFn>(trampoline.write_call<5>(sites[2].at, reinterpret_cast<void*>(&TransferEventHook)));
			REX::INFO("WorkshopSync: the caravan menu hooked: at a settlement the host's game runs, it lists the host's settlements, Local Leader is the host's, and a supply line or move is asked of the host's game");
		}

		void TransferAnswered(std::uint32_t a_seq, std::uint8_t a_op, Protocol::WorkshopAnswer::Why a_why, const SharedWorkshop::Pending& a_pending, std::uint32_t a_lacked)
		{
			const auto verdict = SettlerTransfers::Judge(a_why, SettlerTransfers::ActionOf(a_op));
			if (verdict.benchNotOwned) {
				NoteNotOwned(a_pending.bench);
			} else if (verdict.benchOwned) {
				NoteOwned(a_pending.bench);
			}
			++(a_why == Protocol::WorkshopAnswer::Why::kApplied ? transfersApplied : transfersRefused);
			REX::INFO("WorkshopSync: request {} ({}) for the settler {:08X} at workbench {:08X}: {}", a_seq, Protocol::OpName(a_op), a_pending.piece, a_pending.bench, Protocol::Name(a_why));
			NotifyAnswer(verdict.notice, a_why, a_lacked);
		}

		void SettlerAnswered(std::uint32_t a_seq, std::uint8_t a_op, Protocol::WorkshopAnswer::Why a_why, const SharedWorkshop::Pending& a_pending, std::uint32_t a_lacked)
		{
			if (Protocol::WorkshopRequestOp::IsTransfer(a_op)) {
				TransferAnswered(a_seq, a_op, a_why, a_pending, a_lacked);
				return;
			}
			const auto verdict = SettlerRequests::Judge(a_why);
			if (verdict.benchNotOwned) {
				NoteNotOwned(a_pending.bench);
			} else if (verdict.benchOwned) {
				NoteOwned(a_pending.bench);
			}
			++(a_why == Protocol::WorkshopAnswer::Why::kApplied ? assignsApplied : assignsRefused);
			REX::INFO("WorkshopSync: request {} (assign) for the settler {:08X} at workbench {:08X}: {}", a_seq, a_pending.piece, a_pending.bench, Protocol::Name(a_why));
			NotifyAnswer(verdict.notice, a_why, a_lacked);
		}

		// ---- The host's side ----

		void AnswerSettler(const Protocol::WorkshopRequest& a_request, Protocol::WorkshopAnswer::Why a_why)
		{
			const bool applied = a_why == Protocol::WorkshopAnswer::Why::kApplied;
			if (Protocol::WorkshopRequestOp::IsTransfer(a_request.op)) {
				++(applied ? transfersServed : transfersTurnedDown);
			} else {
				++(applied ? assignsServed : assignsTurnedDown);
			}
			REX::INFO("WorkshopSync: player {}'s request {} ({}) at workbench {:08X}, the settler {:08X} to {:08X}: {}", a_request.playerId, a_request.seq,
				Protocol::OpName(a_request.op), a_request.workshop, a_request.settler, a_request.target, Protocol::Name(a_why));
			PushShared(Protocol::Encode(Protocol::WorkshopAnswer{ a_request.seq, a_request.playerId, a_request.op, a_why, a_request.workshop, applied ? a_request.target : 0 },
				Protocol::MessageType::kReportWorkshopAnswer));
		}

		// A bed, or something a settler works at: all the workshop's script assigns (WorkshopObjectScript.IsBed, RequiresActor).
		bool TakesSettler(const RE::TESObjectREFR& a_piece)
		{
			const auto keyword = RE::TESForm::GetFormByID<RE::BGSKeyword>(WORK_OBJECT_KEYWORD);
			if (keyword && static_cast<const RE::IKeywordFormBase&>(a_piece).HasKeyword(keyword)) {
				return true;
			}
			const auto values = RE::ActorValue::GetSingleton();
			const auto beds = values ? values->resourceBed : nullptr;
			return beds && a_piece.GetBaseActorValue(*beds) > 0.0f;
		}

		// What the workshop's object script says of a piece (WorkshopObjectScript, or a script extending it, as a turret's
		// workshopObjectActorScript): bound at all, registered with a workbench (workshopID, -1 until the script's
		// AssignObjectToWorkshop), and open to the player's command (bAllowPlayerAssignment, which the data turns off on a
		// few pieces). Read on the main thread, as the game's own command reads them.
		struct PieceScript
		{
			bool scripted = false;
			bool registered = false;
			bool playerAssignable = false;
		};

		PieceScript ReadPieceScript(RE::TESObjectREFR& a_piece)
		{
			PieceScript said;
			const auto object = Papyrus::BoundObject(&a_piece, "WorkshopObjectScript", false, false);
			if (!object) {
				return said;
			}
			said.scripted = true;
			const auto id = object->GetProperty(RE::BSFixedString{ "workshopID" });
			said.registered = id && id->is<std::int32_t>() && RE::BSScript::get<std::int32_t>(*id) > -1;
			const auto allowed = object->GetProperty(RE::BSFixedString{ "bAllowPlayerAssignment" });
			said.playerAssignable = allowed && allowed->is<bool>() && RE::BSScript::get<bool>(*allowed);
			return said;
		}

		// A friend's supply line or move for one of our settlers (kSupplyLine, kTransfer). What our game finds of it decides
		// (SettlerTransfers::Refusal); then our game sends the engine's own event for it, as our caravan menu's pick would, and
		// the settler's workshop script does the rest in our save. The main thread.
		void ServeTransfer(const Protocol::WorkshopRequest& a_request)
		{
			const auto action = SettlerTransfers::ActionOf(a_request.op);
			const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_request.workshop);
			const auto localId = NpcSync::LocalRef(a_request.settler);
			const auto settlerRef = localId != 0 ? SaveGuard::LookUp<RE::TESObjectREFR>(localId) : nullptr;
			const auto actor = settlerRef ? settlerRef->As<RE::Actor>() : nullptr;
			const auto location = RE::TESForm::GetFormByID<RE::BGSLocation>(a_request.target);
			SettlerTransfers::Facts facts;
			facts.action = action;
			facts.benchKnown = IsWorkbenchAnchor(bench);
			facts.hostOwned = facts.benchKnown && HostsBench(bench);
			facts.editAllowed = EditAllowed();
			facts.settlerKnown = actor && actor != RE::PlayerCharacter::GetSingleton() && !Puppets::IsPuppet(actor) && !actor->IsDead(false) && !actor->IsDeleted() && !actor->IsDisabled();
			facts.settlerOfBench = facts.settlerKnown && bench && BenchOf(*actor) == bench;
			// What our own workshop mode would offer that on: the engine's keyword on the live actor (our game names no actor
			// for the keyword hook's yes: that is a friend's game's).
			const auto keyword = action == SettlerTransfers::Action::kSupplyLine ? CaravanKeyword() : MoveKeyword();
			facts.offered = facts.settlerOfBench && keyword && static_cast<const RE::IKeywordFormBase&>(*actor).HasKeyword(keyword);
			if (facts.settlerKnown) {
				const auto companions = RE::TESForm::GetFormByID<RE::TESFaction>(COMPANION_FACTION);
				facts.companion = companions && actor->IsInFaction(companions);
			}
			const auto destination = BenchAt(location);
			facts.destinationKnown = static_cast<bool>(destination);
			facts.destinationOwned = destination && HostsBench(destination.get());
			facts.destinationOther = destination && bench && destination.get() != bench;
			// What our own caravan menu would list from there (the filter's tests workshop mode turns on: see the constants).
			static REL::Relocation<RE::BGSKeyword**> match{ CARAVAN_MATCH_KEYWORD };
			const auto carries = [](const RE::TESObjectREFR* a_ref) { return *match && static_cast<const RE::IKeywordFormBase&>(*a_ref).HasKeyword(*match); };
			facts.destinationFits = facts.destinationOther && carries(destination.get()) == carries(bench);
			facts.localLeader = action != SettlerTransfers::Action::kSupplyLine || OurLocalLeader() > 0;
			if (action == SettlerTransfers::Action::kSupplyLine && facts.destinationOther) {
				static REL::Relocation<RE::BGSKeyword**> link{ CARAVAN_LINK_KEYWORD };
				static REL::Relocation<bool (*)(RE::BGSLocation*, RE::BGSLocation*, RE::BGSKeyword*)> linked{ ARE_LOCATIONS_LINKED };
				const auto from = SettlementOf(bench);
				// Unknown (no settlement location, no keyword): taken as linked, so nothing is made that our menu wouldn't.
				facts.routeLinked = !from || !location || !*link || linked(from, location, *link) || linked(location, from, *link);
			}
			if (facts.benchKnown) {
				Protocol::WorkshopItem spot;
				spot.workshop = a_request.workshop;
				spot.position[0] = bench->data.location.x;
				spot.position[1] = bench->data.location.y;
				spot.position[2] = bench->data.location.z;
				facts.benchLoaded = SpotLoaded(spot) && actor && actor->Get3D();
			}
			if (const auto why = SettlerTransfers::Refusal(facts)) {
				AnswerSettler(a_request, *why);
				return;
			}
			static REL::Relocation<RE::BGSKeyword**> supply{ SUPPLY_ACTION_KEYWORD };
			static REL::Relocation<RE::BGSKeyword**> move{ MOVE_ACTION_KEYWORD };
			const auto actionKeyword = action == SettlerTransfers::Action::kSupplyLine ? *supply : *move;
			if (!actionKeyword) {
				AnswerSettler(a_request, Protocol::WorkshopAnswer::Why::kFailed);
				return;
			}
			static REL::Relocation<TransferEventFn> send{ SEND_TRANSFER_EVENT };
			const RE::NiPointer<RE::TESObjectREFR> npc{ actor };
			send(&npc, location, actionKeyword);
			NpcSync::OnLocalInteraction(a_request.settler);
			AnswerSettler(a_request, Protocol::WorkshopAnswer::Why::kApplied);
		}

		// A friend's job for one of our settlers (kAssign). What our game finds of it decides (SettlerRequests::Refusal); then
		// the workshop's own script gives the settler the job, as our player's command would, and our game runs the settler
		// (taken over as one our player talked to is) so it walks to the job here. The script reports nothing back: the answer
		// says the job was given once every fact held. The main thread (the session's messages).
		void ServeSettler(const Protocol::WorkshopRequest& a_request)
		{
			MainThread::Assert("WorkshopSync::ServeSettler");
			if (!Protocol::WorkshopRequestOp::IsSettler(a_request.op)) {
				AnswerSettler(a_request, Protocol::WorkshopAnswer::Why::kFailed);
				return;
			}
			// A few a second per friend (each runs a workshop script); past them refused without a look, logged the first times.
			if (!servePace.Take(a_request.playerId, Clock::now())) {
				if (++assignsPaced <= 5) {
					REX::WARN("WorkshopSync: player {}'s settler requests come faster than {} a second; request {} refused", a_request.playerId, SettlerRequests::SERVE_PER_SECOND,
						a_request.seq);
				}
				++(Protocol::WorkshopRequestOp::IsTransfer(a_request.op) ? transfersTurnedDown : assignsTurnedDown);
				PushShared(Protocol::Encode(Protocol::WorkshopAnswer{ a_request.seq, a_request.playerId, a_request.op, Protocol::WorkshopAnswer::Why::kFailed, a_request.workshop, 0 },
					Protocol::MessageType::kReportWorkshopAnswer));
				return;
			}
			if (Protocol::WorkshopRequestOp::IsTransfer(a_request.op)) {
				ServeTransfer(a_request);
				return;
			}
			const auto bench = SaveGuard::LookUp<RE::TESObjectREFR>(a_request.workshop);
			const auto localId = NpcSync::LocalRef(a_request.settler);
			const auto settlerRef = localId != 0 ? SaveGuard::LookUp<RE::TESObjectREFR>(localId) : nullptr;
			const auto actor = settlerRef ? settlerRef->As<RE::Actor>() : nullptr;
			const auto piece = SaveGuard::LookUp<RE::TESObjectREFR>(a_request.target);
			SettlerRequests::Facts facts;
			facts.benchKnown = IsWorkbenchAnchor(bench);
			facts.hostOwned = facts.benchKnown && HostsBench(bench);
			facts.editAllowed = EditAllowed();
			facts.settlerKnown = actor && actor != RE::PlayerCharacter::GetSingleton() && !Puppets::IsPuppet(actor) && !actor->IsDead(false) && !actor->IsDeleted() && !actor->IsDisabled();
			facts.settlerOfBench = facts.settlerKnown && bench && BenchOf(*actor) == bench;
			// What our own workshop mode would offer Command on (the roster's test, OurSettlers): a turret, a brahmin or anything
			// else the workshop links there carries no command keyword, and the workshop's script is never run on it.
			const auto keyword = CommandKeyword();
			facts.commandable = facts.settlerOfBench && keyword && static_cast<const RE::IKeywordFormBase&>(*actor).HasKeyword(keyword);
			if (facts.settlerKnown) {
				const auto companions = RE::TESForm::GetFormByID<RE::TESFaction>(COMPANION_FACTION);
				facts.companion = companions && actor->IsInFaction(companions);
			}
			facts.pieceKnown = piece && !piece->IsDeleted() && !piece->IsDisabled();
			// One of this workbench's own pieces: linked to it, not our copy of a friend's piece (its builder's game's), not the
			// workbench, and no actor (a settler is linked to the bench like a piece).
			facts.pieceOfBench = facts.pieceKnown && bench && piece != bench && BenchOf(*piece) == bench && !IsCopy(piece) && !IsWorkbenchAnchor(piece) && !piece->As<RE::Actor>();
			facts.assignable = facts.pieceOfBench && TakesSettler(*piece);
			if (facts.assignable) {
				// What the game's own command reads of the piece's script before it assigns (WorkshopObjectScript.
				// ActivatedByWorkshopActor, WorkshopParentScript.AssignActorToObject).
				const auto script = ReadPieceScript(*piece);
				facts.scripted = script.scripted;
				facts.registered = script.registered;
				facts.playerAssignable = script.playerAssignable;
			}
			Protocol::WorkshopItem spot;
			spot.workshop = a_request.workshop;
			if (const auto at = facts.pieceKnown ? piece : bench) {
				spot.position[0] = at->data.location.x;
				spot.position[1] = at->data.location.y;
				spot.position[2] = at->data.location.z;
			}
			facts.benchLoaded = facts.benchKnown && SpotLoaded(spot);
			if (const auto why = SettlerRequests::Refusal(facts)) {
				AnswerSettler(a_request, *why);
				return;
			}
			Trace::Mark(Trace::MarkId::kWsServe, piece->GetFormID(), a_request.op);  // the job queued for the console's walk
			ConsoleQueue::Run(SettlerRequests::AssignCommand(actor->GetFormID(), piece->GetFormID()));
			// The rest of the game's own command (WorkshopObjectScript.ActivatedByWorkshopActor): the settler's "just assigned"
			// state (WorkshopNPCScript.StartAssignmentTimer: the WorkshopActorAssigned value, its timer, the package looked at
			// again, which the script's assignment does only for a work object, not a bed). Its own call, so it may run before the
			// console's assignment (which waits for the workshop's edit lock): nothing in it reads the assignment, and the AI looks at
			// the settler's packages again on its own (at once for a work object, whose assignment asks for it). Not the command's message or the settler's line: those
			// are our player's, and the friend has the answer's notice.
			Papyrus::CallMethod(actor, "WorkshopNPCScript", "StartAssignmentTimer", false, true);
			NpcSync::OnLocalInteraction(a_request.settler);
			AnswerSettler(a_request, Protocol::WorkshopAnswer::Why::kApplied);
		}
	}

	RE::NiPointer<RE::TESObjectREFR> BenchOfSettler(const RE::Actor& a_actor, std::uint32_t a_sessionId)
	{
		for (const auto bench : { BenchOf(a_actor), SaveGuard::LookUp<RE::TESObjectREFR>(roster.BenchOf(a_sessionId)) }) {
			if (bench && IsWorkbenchAnchor(bench)) {
				return RE::NiPointer<RE::TESObjectREFR>{ bench };
			}
		}
		return BenchAt(SettlementOf(&a_actor));
	}

	void InstallSettlers()
	{
		if (originalGiveCommand) {
			return;
		}
		InstallSettlersAway();  // our own runtime settlers at the host's settlements put away (PutAway::Settlers)
		const auto where = HookChain::Site(GIVE_COMMAND.id(), GIVE_COMMAND_EVENT_CALL, SEND_GIVE_COMMAND.address());
		if (!HookChain::Note(HookChain::AtCall(where, SEND_GIVE_COMMAND.address()), "WorkshopSync: command mode's give-command event")) {
			REX::WARN("WorkshopSync: the give-command's event ({:X}+{:X}) doesn't call what 1.11.240 calls there (another plugin's patch?); not patched, so a friend's job for one of the host's settlers is not asked of the host",
				GIVE_COMMAND.address(), GIVE_COMMAND_EVENT_CALL);
			return;
		}
		auto& trampoline = REL::GetTrampoline();
		if (trampoline.free_size() < CALL_STUB) {
			REX::WARN("WorkshopSync: no room for the settlers' hook ({} bytes free); a friend's job for one of the host's settlers is not asked of the host", trampoline.free_size());
			return;
		}
		originalGiveCommand = reinterpret_cast<GiveCommandFn>(trampoline.write_call<5>(where, reinterpret_cast<void*>(&GiveCommandHook)));
		REX::INFO("WorkshopSync: command mode's give-command hooked: at a settlement the host owns, a friend's job for a settler is asked of the host's game, which assigns it");
		InstallTransfers();  // supply lines and moves (SettlerTransfers.h): they need the settlement known as the host's, as jobs do
		// Command offered on the host's settlers (SettlerRoster.h): Actor's HasKeyword slot, as 1.11.240 has it (TESObjectREFR's
		// thunk, which takes the reference 0x50 before the keyword base), or not patched: Command is then offered on our own
		// save's settlers alone, as before.
		const auto                  slot = ACTOR_KEYWORD_VTABLE.address() + sizeof(void*) * HAS_KEYWORD_SLOT;
		const auto                  current = *reinterpret_cast<const std::uintptr_t*>(slot);
		std::array<std::uint8_t, 4> adjust{};
		std::memcpy(adjust.data(), reinterpret_cast<const void*>(REF_HAS_KEYWORD.address() + REF_HAS_KEYWORD_ADJUST), adjust.size());
		// The slot may hold another plugin's hook instead of the game's thunk (ours then calls it). The offset the hook takes off
		// is the thunk's own, read from the game's code either way.
		const auto found = HookChain::AtSlot(current, REF_HAS_KEYWORD.address());
		if (!found.Chains() || adjust != std::array<std::uint8_t, 4>{ 0x48, 0x83, 0xC1, 0xB0 }) {
			REX::WARN("WorkshopSync: Actor's HasKeyword (slot {} of {:X}) is {:X}, not 1.11.240's {:X} as read (another plugin's hook?); Command is offered on our own save's settlers alone",
				HAS_KEYWORD_SLOT, ACTOR_KEYWORD_VTABLE.address(), current, REF_HAS_KEYWORD.address());
			return;
		}
		HookChain::Note(found, "WorkshopSync: Actor's HasKeyword");
		originalActorHasKeyword = reinterpret_cast<HasKeywordFn>(current);
		REL::WriteSafeData(slot, reinterpret_cast<std::uintptr_t>(&ActorHasKeywordHook));
		REX::INFO("WorkshopSync: Actor's HasKeyword hooked (slot {} of {:X}): in workshop mode at a settlement the host's game runs, Command is offered on the settlers its game named there",
			HAS_KEYWORD_SLOT, ACTOR_KEYWORD_VTABLE.address());
	}

	void InstallTaken()
	{
		if (originalActorOwner) {
			return;
		}
		const auto where = HookChain::Site(CARD.id(), CARD_OWNER_CALL, ACTOR_OWNER.address());
		const auto found = HookChain::AtCall(where, ACTOR_OWNER.address());
		if (!HookChain::Note(found, "WorkshopSync: the workshop card's question of an owner")) {
			REX::WARN("WorkshopSync: the workshop card doesn't ask for a piece's owner where 1.11.240 does (another plugin's patch?); not patched, so the host's stores, crops and beds look unoccupied to a friend");
			return;
		}
		auto& trampoline = REL::GetTrampoline();
		if (trampoline.free_size() < CALL_STUB) {
			REX::WARN("WorkshopSync: no room for the workshop card's hook ({} bytes free); the host's stores, crops and beds look unoccupied to a friend", trampoline.free_size());
			return;
		}
		originalActorOwner = reinterpret_cast<ActorOwnerFn>(found.target);  // first: the card may be drawn as the call is written
		trampoline.write_call<5>(where, reinterpret_cast<void*>(&CardOwnerHook));
		REX::INFO("WorkshopSync: the workshop card's question of an owner hooked: the host's pieces that have a settler aren't shown as unoccupied");
	}

	void InstallJobs()
	{
		const auto where = HookChain::Site(CARD.id(), CARD_JOB_CALL, SETTLER_JOB.address());
		const auto found = HookChain::AtCall(where, SETTLER_JOB.address());
		auto&      trampoline = REL::GetTrampoline();
		if (!originalSettlerJob) {
			if (!HookChain::Note(found, "WorkshopSync: the workshop card's question of a settler's job") || trampoline.free_size() < CALL_STUB) {
				REX::WARN("WorkshopSync: the workshop card doesn't ask for a settler's job where 1.11.240 does (another plugin's patch?), or there is no room for the hook; the host's settlers read as unassigned to a friend");
			} else {
				originalSettlerJob = reinterpret_cast<SettlerJobFn>(found.target);  // first: the card may be drawn as the call is written
				trampoline.write_call<5>(where, reinterpret_cast<void*>(&CardJobHook));
			}
		}
		if (!originalInFaction) {
			const auto function = RE::SCRIPT_FUNCTION::LocateScriptCommand("GetInFaction");
			if (!function || !function->conditionFunction) {
				REX::WARN("WorkshopSync: the game's GetInFaction condition wasn't found; an NPC the host recruited can still ask a friend to be taken in");
				return;
			}
			const auto slot = reinterpret_cast<std::uintptr_t>(std::addressof(function->conditionFunction));
			HookChain::Note(HookChain::AtSlot(*reinterpret_cast<const std::uintptr_t*>(slot), IN_FACTION_CONDITION.address()), "WorkshopSync: the GetInFaction condition");
			originalInFaction = function->conditionFunction;  // set before the patch, so the hook never finds none
			REL::WriteSafeData(slot, reinterpret_cast<std::uintptr_t>(&InFactionHook));
		}
	}

	void OnSettlerJobs(const Protocol::SettlerJobs& a_list)
	{
		MainThread::Assert("WorkshopSync::OnSettlerJobs");
		if (hostsJobs.Take(a_list)) {
			nextJobsLook = {};
			ShowRecruited();
			REX::INFO("WorkshopSync: another player's settlers and their jobs at workbench {:08X}: {}", a_list.bench, a_list.settlers.size());
		}
	}

	void OnTakenPieces(const Protocol::TakenPieces& a_list)
	{
		MainThread::Assert("WorkshopSync::OnTakenPieces");
		if (hostsTaken.Take(a_list)) {
			nextTakenLook = {};
			REX::INFO("WorkshopSync: another player's pieces with a settler at workbench {:08X}: {}", a_list.bench, a_list.pieces.size());
		}
	}

	void OnSettlers(const Protocol::BenchSettlers& a_list)
	{
		MainThread::Assert("WorkshopSync::OnSettlers");
		++rosterTaken;
		if (roster.Take(a_list)) {
			nextOffer = {};  // offered again at the next frame
			REX::INFO("WorkshopSync: the host's settlers at workbench {:08X}: {} ({} settlements named)", a_list.bench, a_list.settlers.size(), roster.Benches());
		}
	}

	void OnBuildRight(bool a_mayBuild)
	{
		MainThread::Assert("WorkshopSync::OnBuildRight");
		if (mayBuild.exchange(a_mayBuild) != a_mayBuild) {
			REX::INFO("WorkshopSync: our player {} build at the host's settlements", a_mayBuild ? "may" : "may not");
		}
	}

	void OnHostSettlements(const Protocol::HostSettlements& a_told)
	{
		MainThread::Assert("WorkshopSync::OnHostSettlements");
		const auto before = hostSettlements.Owned();
		if (hostSettlements.Take(a_told)) {
			PublishHostSettlements();
			for (const auto bench : hostSettlements.Owned()) {
				if (!std::ranges::binary_search(before, bench)) {
					taught.Forget(bench);  // an answer from before it was the host's
					std::scoped_lock l{ copyIdsLock };
					notOwnedBenches.erase(bench);
				}
			}
			REX::INFO("WorkshopSync: the host's settlements: {} (Local Leader {})", hostSettlements.Owned().size(), hostSettlements.LocalLeader().value_or(0));
		}
	}

	void OnSettlementRunners(const Protocol::SettlementRunners& a_told)
	{
		MainThread::Assert("WorkshopSync::OnSettlementRunners");
		std::vector<std::uint32_t> changed;
		{
			std::scoped_lock l{ runnersLock };
			changed = runners.Take(a_told);
		}
		if (changed.empty()) {
			return;
		}
		for (const auto bench : changed) {
			WorkshopCleared::OnRunner(bench);
			takenSent.ForgetAt(bench);  // the server dropped the former runner's word on it
			jobsSent.ForgetAt(bench);
			const auto runner = RunnerOf(bench);
			REX::INFO("WorkshopSync: the settlement of workbench {:08X} is run by {}", bench, runner == 0 ? "nobody but the host" : runner == ourId ? "our game" : "a friend's game");
			const auto walked = builtWalk.ForgetAt(bench);
			if (SharesBuiltAt(bench)) {
				continue;  // told anew as the cells are looked over again, those built in the session too
			}
			// Out of the session by the server's word (WorkshopStore::TakeOut), those built in it too: not compared, and no pieces
			// of the others'. Reports of ours the comparison hasn't heard of yet are the same pieces'.
			{
				std::scoped_lock r{ reportedLock };
				std::erase_if(compareInbox, [&](const auto& a_entry) { return a_entry.first.workshop == bench; });
			}
			compare.ForgetAt(bench);
			for (const auto ref : walked) {
				compare.Forget(ref);
			}
			std::scoped_lock l{ actorPiecesLock };
			std::erase_if(actorPieces, [&](const auto& a_entry) { return a_entry.second == bench; });
		}
		lookAgain = true;
		nextCellLook = {};
		nextPutAway = {};
	}

	bool HostRunsSettlement(std::uint32_t a_bench)
	{
		MainThread::Assert("WorkshopSync::HostRunsSettlement");
		if (a_bench == 0 || !originalGiveCommand || !HandsOver()) {
			return false;  // without the hook nothing could be asked: the settlers are run as before the rule
		}
		// One of the host's pieces standing there as our copy, or the host's game naming its settlers there (SettlerRoster.h:
		// its game names those of settlements it owns, and the server takes the names from it alone).
		return SettlerRequests::HostRuns(true, taught.IsNotOwned(a_bench), taught.IsOwned(a_bench), HostsCopyAt(a_bench) || roster.Any(a_bench), RunnerOf(a_bench) != 0);
	}

	bool AwaitsPutAway(RE::Actor& a_actor)
	{
		if (!Protocol::IsSpawnRef(a_actor.GetFormID()) || !settlersAwayReady) {
			return false;
		}
		const auto bench = BenchOf(a_actor);
		return bench && PutsAwayAt(bench->GetFormID()) && WatchScriptDisables() && PutAway::SettlerAwaits(SettlerAwayFacts(a_actor, bench->GetFormID()));
	}

	std::uint32_t SettlerBenchToShare(RE::Actor& a_actor)
	{
		if (!Serves() && !RunsAny()) {
			return 0;
		}
		const auto bench = BenchOf(a_actor);
		if (!bench) {
			return 0;
		}
		auto facts = SettlerSpawns::FactsAt(bench->GetFormID(), IsWorkbenchAnchor(bench), RunnerOf(bench->GetFormID()), ourId, OwnBench(bench), Serves());
		facts.alive = !a_actor.IsDead(false);
		facts.companion = NpcSync::IsOurCompanion(&a_actor);
		// What our own workshop mode offers Command on, as the engine answers it for the live actor (the roster's test,
		// OurSettlers): a turret, whatever its base record (a templated one carries neither keyword there), or a brahmin has
		// no command keyword. The settlement's animals are shared all the same, and offered Command by nobody.
		const auto keyword = CommandKeyword();
		facts.commandable = keyword && static_cast<const RE::IKeywordFormBase&>(a_actor).HasKeyword(keyword);
		facts.animal = !facts.commandable && IsSettlementAnimal(a_actor);
		// A robot (Automatron's, built at the robot workbench): commandable, but a built piece. Its live race says so (a
		// templated record's own race need not).
		const auto race = a_actor.race;
		facts.built = (race && static_cast<const RE::BGSKeywordForm*>(race)->HasKeywordString("ActorTypeRobot")) || IsRackBase(a_actor.GetObjectReference());
		return SettlerSpawns::BenchToName(facts);
	}

	std::string DescribeSettlers()
	{
		// Every field's name is this line's own: the dev command prints it after DescribeShared's, and the rig reads a field by
		// its name. assignCommanded is the actor in our player's command mode (PlayerCharacter's own handle), 0 when none.
		const auto player = RE::PlayerCharacter::GetSingleton();
		const auto commanded = player ? player->actorDoingPlayerCommand.get() : nullptr;
		// offerHook: Actor's HasKeyword slot hooked; rosterBenches: the host's settlements whose settlers we heard;
		// rosterHere: of the one workshop mode is open at; offered: those offered Command now (offeredIds: the first eight,
		// our game's form ids); offeredYes: the engine's questions answered yes for them; rosterSent/rosterReports: the host's
		// game's settlements told, and the lists sent. settlerPosted: jobs and caravan picks the hooks kept from the engine off
		// the main thread and handed to it; settlerDropped: of those, dropped there (a load, a reference gone, the host gone);
		// settlerLate: of those, our game's own after all (the engine's event sent then); theirsKept: our settlement menus' picks
		// (workshop mode's, a dialogue's, a scene's) for another player's NPC, kept from our scripts with a notice.
		std::string ids;
		for (std::size_t i = 0; i < offeredHere.size() && i < 8; ++i) {
			ids += std::format("{}{:08X}", i ? "," : "", offeredHere[i]);
		}
		// takenHere: the host's pieces with a settler at the open settlement, found here; takenYes: the card's questions answered for them.
		const auto here = [] {
			std::scoped_lock l{ takenLock };
			return takenHere.size();
		}();
		// jobsHere: the host's settlers of the open settlement, found here; jobsYes: the card's questions answered with the host's
		// word; recruited: the host's recruits a condition is answered for, recruitedYes: how often.
		const auto [jobs, recruited] = [] {
			std::scoped_lock l{ jobsLock };
			return std::pair{ jobsHere.size(), recruitedHere.size() };
		}();
		return std::format("settlers: assignHook={} assignOpen={:08X} assignHostRuns={} assignCommanded={:08X} assignsAsked={} assignsNotAsked={} assignsApplied={} assignsRefused={} assignsServed={} assignsTurnedDown={} assignsPaced={} offerHook={} rosterBenches={} rosterHere={} rosterTaken={} offered={} offeredIds={} offeredYes={} rosterSent={} rosterReports={} transferHooks={} transfersAsked={} transfersNotAsked={} transfersApplied={} transfersRefused={} transfersServed={} transfersTurnedDown={} hostSettlements={} hostLeader={} hostRunsOpen={:08X} listedAnswers={} perkAnswers={} settlementsTold={} settlementsReports={} settlerPosted={} settlerDropped={} settlerLate={} theirsKept={} takenHook={} takenBenches={} takenHere={} takenYes={} takenSent={} jobHook={} jobBenches={} jobsHere={} jobsYes={} jobsSent={} recruitHook={} recruited={} recruitedYes={}",
			originalGiveCommand != nullptr, OpenBench(), OpenBench() != 0 && HostRunsSettlement(OpenBench()), commanded ? commanded->GetFormID() : 0, assignsAsked, assignsNotAsked, assignsApplied,
			assignsRefused, assignsServed, assignsTurnedDown, assignsPaced, originalActorHasKeyword != nullptr, roster.Benches(), roster.Of(OpenBench()).size(), rosterTaken, offeredHere.size(),
			ids.empty() ? std::string{ "none" } : ids, offeredYes.load(), rosterSent.Benches(), rosterSent.Reports(), originalTransferEvent != nullptr, transfersAsked, transfersNotAsked,
			transfersApplied, transfersRefused, transfersServed, transfersTurnedDown, hostSettlements.Owned().size(), hostRank.load(), hostRunsOpen.load(), listedAnswers.load(),
			perkAnswers.load(), settlementsSent.Told(), settlementsSent.Reports(), settlerPosted.load(), settlerDropped.load(), settlerLate, theirsKept, originalActorOwner != nullptr, hostsTaken.Benches(), here, takenYes.load(), takenSent.Benches(),
			originalSettlerJob != nullptr, hostsJobs.Benches(), jobs, jobsYes.load(), jobsSent.Benches(), originalInFaction != nullptr, recruited, recruitedYes.load());
	}

	namespace Parts
	{
		// A new session, or the same one again: what the server tells anew is emptied, and what we tell it is told again.
		void SettlersWelcome()
		{
			roster.Clear();       // the server sends the host's settlers again after the welcome
			rosterSent.Forget();  // ...and the host's game tells them again
			hostsTaken.Clear();        // ...and which pieces have a settler
			takenSent.Forget();
			nextTakenRound = {};
			hostsJobs.Clear();  // ...and the settlers' jobs
			ShowRecruited();
			jobsSent.Forget();
			nextJobsRound = {};
			jobsRounds = 0;
			nextRosterRound = {};
			hostSettlements.Clear();     // ...and the host's settlements
			PublishHostSettlements();
			settlementsSent.Forget();
			nextSettlementsRound = {};
		}
	}
}
