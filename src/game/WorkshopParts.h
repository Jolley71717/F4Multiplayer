#pragma once

// What the parts of WorkshopSync share. The namespace is written in several files, one for each job: WorkshopSync.cpp (all
// that isn't split off yet), WorkshopBuiltUse.cpp (using what someone built), WorkshopRacks.cpp (armor racks),
// WorkshopPowered.cpp (which pieces are powered), WorkshopPowerAudit.cpp (no power grid of ours names a copy),
// WorkshopKeys.cpp, WorkshopMoves.cpp, WorkshopWaiting.cpp, WorkshopWorldPieces.cpp (a friend's workshop mode; WorkshopShared.h),
// WorkshopHosting.cpp, WorkshopRepairs.cpp (the host's game serving a friend; WorkshopShared.h),
// WorkshopSettlers.cpp (their jobs, moves and supply lines), WorkshopPutAway.cpp (ours out of sight at a settlement another game runs),
// WorkshopDamage.cpp (how wrecked they are) and WorkshopWorth.cpp (what they count for in a settlement). For those files alone: the rest of the mod uses WorkshopSync.h.

#include "Protocol.h"
#include "SettlementRunners.h"
#include "SettlerRoster.h"
#include "game/BenchCompare.h"
#include "game/BuiltUse.h"
#include "game/BuiltWalk.h"
#include "game/BuriedPieces.h"
#include "game/CopyIds.h"
#include "game/CopyParts.h"
#include "game/CraftingWorkshop.h"
#include "game/MachineShare.h"
#include "game/PutAway.h"
#include "game/RackGearShare.h"
#include "game/RefSet.h"
#include "game/RemoteEdits.h"
#include "game/ResourceMirror.h"
#include "game/SendPacer.h"
#include "game/SettlerTransfers.h"
#include "game/SharedWorkshop.h"
#include "game/SwitchLook.h"
#include "game/WireAgain.h"
#include "game/WorkshopApply.h"
#include "game/WorkshopDamage.h"
#include "game/WorkshopGraveyard.h"
#include "game/WorkshopInbox.h"
#include "game/WorkshopNumbers.h"
#include "game/WorkshopPower.h"
#include "game/WorkshopResend.h"
#include "game/WorkshopResources.h"

// A grid's links are kept in sets (BSTSet<PowerUtils::GridConnection>), which CommonLibF4 gives no equality: the same
// connection to the same piece, through the same connector.
template <>
struct std::equal_to<RE::PowerUtils::GridConnection>
{
	bool operator()(const RE::PowerUtils::GridConnection& a_lhs, const RE::PowerUtils::GridConnection& a_rhs) const noexcept
	{
		return a_lhs.connection == a_rhs.connection && a_lhs.connector == a_rhs.connector;
	}
};

namespace WorkshopSync
{
	namespace Parts
	{
		using Clock = std::chrono::steady_clock;
		using Key = std::pair<std::uint32_t, std::uint32_t>;  // (player, their reference ID)

		// A copy as we keep it: its handle, and its form ID and base, which find it again when the handle names nothing (its
		// cell unloaded and loaded again: see WorkshopApply::SameCopy). Read through Live, never through the handle alone.
		struct Copy
		{
			mutable RE::ObjectRefHandle ref;  // taken anew by Live
			Clock::time_point           placedAt;
			std::uint32_t               id = 0;
			std::uint32_t               base = 0;
			std::uint32_t               heir = 0;  // the copy kept of the same piece: what our player kept in this one goes into it (DiscardInto)
			mutable Clock::time_point   missedAt{};  // Live's last look under its ID that found nothing (its cell unloaded)
			mutable bool                gone = false;  // seen deleted, by us or by our game: what has its ID next isn't it (NoteIfGone)
		};

		// WorkshopItemKeyword: what links each of a settlement's workshop items to its workbench.
		inline constexpr std::uint32_t WORKSHOP_ITEM_KEYWORD = 0x00054BA6;

		// Workshop::IsPowered(TESObjectREFR&): whether a workshop item of a workbench is powered (a generator: whether
		// it makes power).
		inline constexpr REL::ID IS_POWERED{ 0, 0, 2194916 };

		// Workshop::ExtraData::RemoveItem(TESObjectREFR&): takes the reference off the workbench's power grids (its
		// links with it), as scrapping it does (Workshop::FinishDestroyItem).
		inline constexpr REL::ID REMOVE_GRID_ITEM{ 0, 0, 2194997 };
		// SplineUtils::DisconnectSpline(TESObjectREFR&): takes the reference out of the power links (ExtraPowerLinks) of
		// everything it is linked to, and drops its own; for a wire, what scrapping it does.
		inline constexpr REL::ID DISCONNECT_SPLINE{ 750682, 2195074, 2195074 };
		// PowerUtils::ItemGeneratesPower(TESObjectREFR&): its power generated (an actor value) is above 0.
		inline constexpr REL::ID ITEM_GENERATES_POWER{ 0, 0, 2195079 };
		// TESObjectLIGH::SwitchLight(TESObjectREFR&, bool off): the lights of a reference's 3D on or off (a LIGH's own, or one in a
		// model), as the game's own powering does for every piece (the power handler, 2195089, passes the "off" it fires PowerOffEvent for).
		// What it does is decided by whether the reference has its light (ExtraLight) when it is called, and done later, by a
		// task (0x7A) the game runs in a frame after ours: with "off" and a light, the light is removed (+5003E0); otherwise, with
		// 3D and no light, one is made (+500260, through the light maker), "off" or not. In the game's own powering that make
		// is harmless, as the light maker asks Workshop::IsPowered first; for our copies it asks litCopies (LightPoweredHook).
		inline constexpr REL::ID SWITCH_LIGHT{ 0, 0, 2198253 };

		inline constexpr std::size_t CALL_STUB = 14;  // what a write_call<5> takes of the trampoline

		// ---- The copies ----

		extern std::map<Key, Copy> copies;

		RE::NiPointer<RE::TESObjectREFR> Live(const Copy& a_copy, bool a_now = false);
		std::uint32_t                    BaseIdOf(const RE::TESObjectREFR& a_ref);
		bool                             IsCopy(const RE::TESObjectREFR* a_ref);
		std::optional<Key>               KeyOfCopy(std::uint32_t a_id);
		void                             Bury(RE::TESObjectREFR& a_ref);

		std::optional<WorkshopApply::Standing> StandingOf(const Copy& a_copy, bool a_now = false);
		void                                   ForgetCopy(const Copy& a_copy);
		void                                   Delete(RE::TESObjectREFR* a_ref, const char* a_why, std::uint32_t a_heir = 0);
		std::uint32_t                          EmptyNow(RE::TESObjectREFR& a_ref);  // what is in it is gone

		struct CopyId
		{
			std::uint32_t operator()(const Copy& a_copy) const { return a_copy.id; }
		};

		extern WorkshopInbox::Inbox<Key, Protocol::WorkshopItem> inbox;      // other players' reports to place, and those waiting for their cell
		extern WorkshopGraveyard::List<Copy, CopyId>             graveyard;  // copies waiting to be deleted
		extern BuriedPieces::Book                                buriedBook;
		extern std::mutex                                        copyIdsLock;
		extern CopyIds::Book                                     copyIds;      // under copyIdsLock
		extern CraftingWorkshop::Benches                         copyBenches;  // under copyIdsLock

		extern CopyParts::Pressable pressable;
		extern CopyParts::Book      copyParts;
		extern std::uint32_t        copyPartsGiven;
		extern std::uint32_t        copyPartsGone;

		// The parts a copy's script placed at it (CopyParts), as TakeAway asks for them.
		RE::TESObjectREFR* PieceOfPart(RE::TESObjectREFR& a_ref);  // WorkshopBuiltUse.cpp

		struct CopyPartsEngine
		{
			std::vector<RE::NiPointer<RE::TESObjectREFR>> Of(RE::TESObjectREFR& a_copy)
			{
				return CopyParts::Of(a_copy, [&](RE::TESObjectREFR& a_ref) { return PieceOfPart(a_ref) == &a_copy; });
			}
			void Unlink(RE::TESObjectREFR& a_copy, const RE::NiPointer<RE::TESObjectREFR>& a_part) { CopyParts::Unlink(a_copy, *a_part); }
			void Bury(const RE::NiPointer<RE::TESObjectREFR>& a_part) { Parts::Bury(*a_part); }
		};

		// ---- Our own pieces, and the workbenches ----

		RE::TESObjectREFR*              BenchOf(const RE::TESObjectREFR& a_ref);
		std::vector<RE::TESObjectREFR*> PowerBenches();
		std::vector<RE::TESObjectREFR*> NotedBenches();
		RE::Workshop::ExtraData*        WorkshopDataOf(const RE::TESObjectREFR* a_bench);
		extern std::set<std::uint32_t>  powerBenches;  // workbenches seen in loaded cells, and ones a copy was linked to
		bool                            IsWorkshopObject(const RE::TESObjectREFR* a_ref);
		bool                            IsWire(const RE::TESBoundObject* a_base);
		bool                            IsTurretBase(std::uint32_t a_base);
		std::uint32_t                   HandleOf(std::uint32_t a_id);
		bool                            IsRackBase(const RE::TESForm* a_base);  // an armor rack's (ArmorRacks.h)
		bool                            IsRackCopy(const RE::TESObjectREFR& a_ref);
		bool                            OwnPiece(RE::TESObjectREFR& a_ref, bool a_turrets = false, bool a_racks = false);
		bool                            ActivationBlocked(RE::TESObjectREFR* a_ref);
		std::uintptr_t                  LoadedGraph(const RE::TESObjectREFR& a_ref);
		bool                            Available();
		bool                            Blocked(const RE::TESObjectREFR& a_ref);  // a copy workshop mode can't pick
		bool                            InGraveyard(const RE::TESObjectREFR* a_ref);
		bool                            AuditSettled();
		void                            AuditStrays(std::string_view a_when);
		void                            UnlinkFromBench(RE::TESObjectREFR& a_ref);
		void                            Unbuild(RE::TESObjectREFR& a_ref, RE::TESObjectREFR* a_bench, bool a_budgeted);
		bool                            ReportRef(RE::TESObjectREFR* a_ref, RE::TESObjectREFR* a_workshop, std::uint8_t a_op);
		std::vector<RE::NiPointer<RE::TESObjectREFR>> WiresOf(const RE::TESObjectREFR& a_ref);
		bool                            Serves();                                 // the host's game serves friends' requests
		bool                            HostsBench(RE::TESObjectREFR* a_bench);
		bool                            HostsReport(std::uint32_t a_player);

		// ---- Reports on their way to the server ----

		// A report waiting to be sent, and the piece of the world it reports scrapped, if it does. A move or a scrap is kept
		// for after a link failure too (WorkshopResend).
		struct Outgoing
		{
			std::vector<std::uint8_t>             packet;
			std::uint32_t                         worldScrap = 0;
			std::optional<WorkshopResend::Report> report{};
		};

		extern std::mutex                 outLock;
		extern SendPacer::Queue<Outgoing> outgoing;  // under outLock

		// ---- What friends' games say of their pieces ----

		extern WorkshopPower::Mirror    mirror;
		extern WorkshopDamage::Mirror   damageMirror;
		extern MachineShare::AnimMirror animMirror;

		// ---- Watching the scripts' native functions ----

		inline constexpr std::size_t MARSHALL_SLOT = 0x16;       // NativeFunctionBase::MarshallAndDispatch
		inline constexpr std::size_t NATIVE_VTABLE_SLOTS = 0x17;  // the slots NativeFunctionBase declares (0x00 to 0x16)

		using MarshallFn = bool (*)(const RE::BSScript::NF_util::NativeFunctionBase*, RE::BSScript::Variable&, RE::BSScript::Internal::VirtualMachine&, std::uint32_t,
			RE::BSScript::Variable&, const RE::BSScript::StackFrame&);

		struct ScriptDisableWatch
		{
			const RE::BSScript::IFunction*                      function = nullptr;
			MarshallFn                                          original = nullptr;
			std::array<std::uintptr_t, NATIVE_VTABLE_SLOTS + 1> vtable{};  // [0]: the RTTI locator, then the slots
		};

		void*                                             ScriptForm(const RE::BSScript::Variable& a_var, std::uint32_t a_type);
		RE::BSTSmartPointer<RE::BSScript::ObjectTypeInfo> LinkedReferenceType();
		RE::BSScript::IFunction*                          NativeOf(RE::BSScript::ObjectTypeInfo& a_type, std::string_view a_name);

		// ---- Using what someone built (WorkshopBuiltUse.cpp) ----

		extern MachineShare::AnimReporter animReporter;
		extern BuiltUse::Reporter         usedReporter;
		extern BuiltUse::Mirror           usedMirror;
		extern SwitchLook::Mirror         lookMirror;
		extern std::mutex                 pressLock;
		extern std::vector<std::uint32_t> pressInbox;  // under pressLock

		void ForgetStatesOf(const Key& a_key);        // a friend's piece scrapped (WorkshopApply::ForgetStates)
		void ForgetPlayed(std::uint32_t a_id);        // a machine of ours is gone: what it played last goes with it
		void BuiltUseFrame(Clock::time_point a_now);
		// Our player's press on a part a script placed at a copy, taken from the copy's own scripts and asked of the builder's
		// game (BuiltWant::kPart).
		bool TakesPartPress(RE::TESObjectREFR& a_part);
		RE::BSTEventSink<RE::TESActivateEvent>* PressWatcher();  // hears our player's presses

		// ---- Armor racks (WorkshopRacks.cpp) ----

		extern RackGearShare::Reporter    rackReporter;     // ours, for our friends
		extern RackGearShare::Heard       racksHeard;       // theirs, as they said
		extern RackGearShare::Dressed     racksDressed;     // our copies of theirs with armor on
		extern std::atomic<std::uint32_t> rackPressesKept;  // presses kept from a copy's script

		void        WatchRack(const Copy& a_copy);  // a copy just made, or found
		void        ForgetRackMoves();
		void        ForgetRackGear(const Key& a_key);
		void        UndressRacks();
		void        RackFrame(Clock::time_point a_now);
		std::string DescribeRacks();

		// ---- Which pieces are powered (WorkshopPowered.cpp) ----

		extern std::mutex                        litLock;
		extern std::unordered_set<std::uint32_t> litCopies;     // our copies of friends' lights shown powered. Under litLock
		extern std::unordered_set<std::uint32_t> placedOn;      // the plugins' pieces the host's game powers. Under litLock
		extern WorkshopPower::Reporter           reporter;      // our pieces with power
		extern WorkshopPower::Placed             placedPieces;  // what the host's game says of the plugins' pieces at its settlements
		extern WorkshopPower::Strays             strays;        // friends' copies our save holds that no session keeps
		extern WorkshopPower::GraphsTold         graphsTold;    // what we last told each copy's graph
		extern std::uint32_t                     powerSent;
		extern std::uint32_t                     powerReceived;
		extern std::uint32_t                     powerShown;
		extern std::int64_t                      pollUsMax;
		extern std::uint32_t                     graphRefused;
		extern std::uint32_t                     graphAlready;
		extern std::uint32_t                     graphWaits;
		extern std::uint32_t                     showsLogged;
		extern std::uint32_t                     beltsSwitched;
		extern std::int64_t                      hushUsLast;
		extern std::int64_t                      hushUsMax;
		extern bool                              hushLogEach;
		extern std::atomic<std::uint32_t>        copyLightsMade;

		bool                IsPowerPiece(const RE::TESObjectREFR& a_ref);
		bool                IsLightBase(const RE::TESObjectREFR& a_ref);
		std::optional<bool> BeltRuns(RE::TESObjectREFR& a_ref);
		void                ForgetGraphTold(std::uint32_t a_copy);
		void                HushStrays(Clock::time_point a_now);
		void                PowerFrame(Clock::time_point a_now);
		void                HushPower();
		std::string         ShownPowerText(const RE::TESObjectREFR& a_copy);
		std::optional<bool> PoweredHere(std::uint32_t a_id);

		// ---- The power audit (WorkshopPowerAudit.cpp) ----

		extern WorkshopPower::Counts untied;  // copies found tied into our power, and what became of them
		extern std::uint32_t         wiresUntied;
		extern std::uint32_t         audits;
		extern std::uint32_t         auditSkips;
		extern RefSet                retired;   // copies switched off and kept
		extern RefSet                keptTied;  // copies an audit could not take off
		extern std::uint64_t         frameNumber;     // counted by Frame
		extern std::uint64_t         gridNamedFrame;  // ~0 once the grids changed: GridNamed reads them again

		std::vector<WorkshopPower::Grid>         GridsOf(const RE::TESObjectREFR* a_bench);
		bool                                     GridsName(const RE::TESObjectREFR* a_bench, std::uint32_t a_id);
		const std::unordered_set<std::uint32_t>& GridNamed();
		bool                                     HasPowerLinks(const RE::TESObjectREFR& a_ref);
		std::vector<WorkshopPower::Grid>         AllGrids();
		void                                     TakeOffPower(std::uint32_t a_copy);  // off our grids, then deleted; kept, switched off, if still on one
		void                                     AuditPower(std::string_view a_when);

		// ---- Damage (WorkshopDamage.cpp) ----

		extern WorkshopDamage::Reporter      damageReporter;  // our own pieces that can be damaged
		extern bool                          damageMirrorOn;
		extern bool                          repairsOn;
		extern std::uint32_t                 damageSent;
		extern std::uint32_t                 damageReceived;
		extern std::uint32_t                 copiesBack;
		extern std::set<WorkshopDamage::Key> copiesLost;
		extern std::uint32_t                 repairsAsked;
		extern std::atomic<std::uint32_t>    repairsNotAsked;
		extern std::uint32_t                 repairsServed;
		extern std::uint32_t                 repairsUnpaid;
		extern std::uint32_t                 repairsRefunded;

		RE::Actor*                           TurretOf(RE::TESObjectREFR& a_ref);
		float                                TurretHealth(RE::Actor& a_turret);
		bool                                 TurretIsDown(RE::Actor& a_turret);
		bool                                 TurretIsGone(RE::Actor& a_turret);
		void                                 HealTurret(RE::Actor& a_turret);
		bool                                 TakeTurretDown(RE::Actor& a_turret);
		bool                                 NeedsRepair(RE::TESObjectREFR& a_ref);
		std::optional<WorkshopDamage::State> DamageOf(RE::TESObjectREFR* a_ref, bool* a_destructible = nullptr);
		std::string                          HealthText(const WorkshopDamage::State& a_state);
		void                                 DamageFrame(Clock::time_point a_now);

		// ---- What pieces count for in a settlement (WorkshopWorth.cpp) ----

		using BenchValues = std::vector<std::pair<std::uint32_t, ResourceMirror::Values>>;

		struct BenchEngine
		{
			bool Add(std::uint32_t a_bench, ResourceMirror::Kind a_kind, float a_delta) { return WorkshopResources::AddToBench(a_bench, a_kind, a_delta); }
			std::optional<float> Temporary(std::uint32_t a_bench, ResourceMirror::Kind a_kind) { return WorkshopResources::TemporaryOf(a_bench, a_kind); }
		};

		extern ResourceMirror::Reporter   resources;       // our pieces that count for something
		extern ResourceMirror::Tally      theirResources;  // what friends' games say theirs count for
		extern ResourceMirror::Applier    onBenches;       // what of theirs is on our workbenches
		extern std::uint32_t              resourcesSent;
		extern std::uint32_t              resourcesReceived;
		extern std::uint32_t              resourceChanges;
		extern std::uint32_t              resourcesHushed;
		extern std::uint32_t              resourcesLeftover;
		extern std::int64_t               resourcePollUsMax;
		extern std::mutex                 resourceRecordLock;
		extern ResourceMirror::SaveRecord resourceRecord;   // under resourceRecordLock
		extern BenchValues                resourcesLoaded;  // under resourceRecordLock

		extern std::mutex             numbersLock;
		extern WorkshopNumbers::Heard numbersHeard;    // under numbersLock
		extern std::size_t            numbersLeftOut;  // under numbersLock

		extern std::map<std::uint32_t, ResourceMirror::Values> friendsWorth;
		extern std::map<std::uint32_t, float>                  artillerySeen;

		void NoteResourcesOn();
		void SeeMainMenu();
		void PutResourcesOn(Clock::time_point a_now);
		void ForgetOwnPieces(std::string_view a_why);
		void ResourceFrame(Clock::time_point a_now);
		void ClearResourcesForNewWorld(bool a_newGame);
		void TakeResourcesOff(std::string_view a_why);

		// ---- Whose game runs a settlement, and what the host's game said ----

		std::uint32_t RunnerOf(std::uint32_t a_bench);  // the friend whose game runs the settlement (SettlementRunners.h; 0: none). Any thread
		bool RunByAnother(std::uint32_t a_bench);       // ...and it isn't our player
		bool          RunsAny();                        // whether our game runs any
		std::size_t   RunnersKnown();

		extern std::mutex               runnersLock;
		extern SettlementRunners::Table runners;  // under runnersLock

		extern std::uint32_t           ourId;            // our player ID in the session (OnWelcome)
		extern bool                    hosting;          // Frame's a_host
		extern SettlerTransfers::Heard hostSettlements;  // a friend's game: what the host's game said (the main thread)
		extern SettlerRoster::Book     roster;           // a friend's game: the host's settlers, as the server told them (main thread)

		bool HandsOver();  // a friend's game: what our player builds is the host's game's to make
		bool HostsCopy(std::uint32_t a_id);                                // our copy of one of the host's pieces. Under copyIdsLock
		bool CopyOfPlayers(std::uint32_t a_id, std::uint32_t a_player);  // ...of that player's. Under copyIdsLock
		bool IsPendingPiece(std::uint32_t a_id);  // a piece of ours that waits for the host's answer
		bool IsPowerPieceRef(const RE::TESObjectREFR& a_ref);
		bool TiedToPower(const RE::TESObjectREFR& a_ref);
		bool OwnBench(RE::TESObjectREFR* a_bench);
		bool OursAt(const Protocol::WorkshopItem& a_item);  // a piece of ours, the same object, at that piece's spot
		BuiltWalk::Piece PieceOf(RE::TESObjectREFR& a_ref);
		void RecountBench(RE::TESObjectREFR& a_bench);
		const RE::BGSKeyword* CommandKeyword();

		extern std::mutex                                       actorPiecesLock;
		extern std::unordered_map<std::uint32_t, std::uint32_t> actorPieces;  // turrets and robots we reported, by id, with the workbench. Under actorPiecesLock

		inline constexpr std::uint32_t PERSISTENT_FLAG = 1u << 10;  // the reference's form flag (as SaveGuard reads it)
		inline constexpr REL::ID RECALCULATE_RESOURCES{ 2194984 };  // Workshop::RecalculateResources(TESObjectREFR& bench)
		inline constexpr REL::ID COUNT_LINKED{ 2195260 };  // +3A71D0: its count of the workbench's linked references (PutAwayCount.h)
		inline constexpr REL::ID COUNTS_FOR_BENCH{ 2194917 };  // +382610: char(TESObjectREFR*), asked of each once; not 0: it counts
		inline constexpr REL::ID ADD_RESOURCE{ 2195481 };  // +3B5670: (a reference's and the workbench's addresses, a value); 0: no more

		// ---- The shared workshop, as its other parts use it ----

		extern std::atomic<std::uint32_t>                       hostId;  // the host's player ID (0: no host's game)
		extern std::unordered_map<std::uint32_t, std::uint32_t> copyBuilders;     // under copyIdsLock
		extern std::set<std::uint32_t>                          notOwnedBenches;  // Benches::IsNotOwned, for the hooks. Under copyIdsLock
		extern SharedWorkshop::Requests requests;  // what our player asked of the host
		extern SharedWorkshop::Benches                          taught;           // what the answers taught
		extern std::atomic<bool>                                friendsGame;
		extern std::atomic<bool>                                mayBuild;
		extern std::atomic<std::uint32_t>                       loadGeneration;
		extern std::mutex                                       reportedLock;
		extern std::vector<std::pair<Protocol::WorkshopItem, std::uint32_t>> compareInbox;  // under reportedLock
		extern BenchCompare::Compare                            compare;       // what a script builds. The main thread
		extern BuiltWalk::Walk                                  builtWalk;
		extern Clock::time_point                                nextCellLook;

		bool              RuleOn();
		bool              EditAllowed();
		std::uint32_t     OpenBench();  // the workbench workshop mode is open at (0: none)
		RemoteEdits::Spot SpotOfRef(const RE::TESObjectREFR& a_ref);
		bool              StillSame(RE::TESObjectREFR* a_ref, std::uint32_t a_id, const RE::TESBoundObject* a_base, bool a_live);
		bool              SpotLoaded(const Protocol::WorkshopItem& a_item);  // its settlement is here, and the cell it stands in attached
		void              NoteNotOwned(std::uint32_t a_bench);
		void              NoteOwned(std::uint32_t a_bench);
		void              PushShared(std::vector<std::uint8_t> a_packet);
		void              PushShared(const Protocol::WorkshopRequest& a_request);
		void              NotifyAnswer(const char* a_notice, Protocol::WorkshopAnswer::Why a_why, std::uint32_t a_lacked);

		// ---- The settlers (WorkshopSettlers.cpp) ----

		extern std::mutex                  hostOwnedLock;
		extern std::vector<std::uint32_t>  hostOwned;  // the host's settlements, ascending, for the hooks. Under hostOwnedLock
		extern SettlementRunners::Reporter ownSent;    // what the server was told that our player owns
		extern Clock::time_point           nextOwnRound;
		extern bool                        lookAgain;  // the attached cells are looked over again for what our player built
		extern std::uint32_t               doorExits;  // workshop mode left for the player

		bool SharesBuiltAt(std::uint32_t a_bench);      // whether our game tells what our player built there before the session
		bool HostsBench(RE::TESObjectREFR* a_bench);    // the host's game: a settlement our player owns, and that our game runs
		bool TellsOf(RE::TESObjectREFR* a_bench);       // ...or a friend's game: whether the others are told what our game says of it (figures, jobs, taken pieces)
		bool Tells();                                   // ...and whether there may be any such settlement
		bool HostRunsBench(std::uint32_t a_bench);      // the host's game is known to run the settlement
		bool RefusesOpening(std::uint32_t a_bench);     // the host hasn't let our player build there
		void DoorFrame(Clock::time_point a_now);
		// The shared workshop's settlers (SettlerRequests.h): the answer to our player's job for one of
		// the host's settlers, and the host's game's serving of a friend's.
		void SettlerAnswered(std::uint32_t a_seq, std::uint8_t a_op, Protocol::WorkshopAnswer::Why a_why, const SharedWorkshop::Pending& a_pending, std::uint32_t a_lacked);
		void ServeSettler(const Protocol::WorkshopRequest& a_request);
		void AnswerSettler(const Protocol::WorkshopRequest& a_request, Protocol::WorkshopAnswer::Why a_why);  // a friend's job turned down or served
		// ...and the host's settlers named to friends (SettlerRoster.h): each frame of the shared workshop (the host's game
		// tells them, a friend's offers Command on them), and what goes when the world does (a_leaving: the session too).
		void SettlersFrame(Clock::time_point a_now);
		void SettlersForget(bool a_leaving);
		void SettlersWelcome();

		// ---- Ours, put away at a settlement another game runs (WorkshopPutAway.cpp) ----

		inline constexpr std::uint32_t DISABLED_FLAG = 1u << 11;  // TESForm::formFlags: the reference is disabled (TESForm::IsDisabled)

		extern PutAway::Away putAway;
		extern std::map<std::uint32_t, SharedWorkshop::KeptAs> keptOwnPieces;  // of ours, kept as our own in this session, with how each stood then
		extern bool putAwayNoted;
		extern Clock::time_point nextPutAway;
		extern PutAway::Settlers settlersAway;  // under settlersAwayLock
		extern std::unordered_map<std::uint32_t, RE::ObjectRefHandle> settlersAwayHandles;  // under settlersAwayLock
		extern std::mutex settlersAwayLock;
		extern bool settlersAwayReady;  // its hooks are in
		extern std::uint64_t settlersSaved;
		extern PutAway::RobotsBefore robotsBefore;  // our robots there from before the session

		// The engine's side of PutAway::Settlers' flag work (BeforeSave, AfterSave, Detaching). settlersAwayLock held.
		struct SettlerFlags
		{
			RE::NiPointer<RE::TESObjectREFR> Ref(std::uint32_t a_ref) const
			{
				const auto it = settlersAwayHandles.find(a_ref);
				auto       ref = it != settlersAwayHandles.end() ? it->second.get() : RE::NiPointer<RE::TESObjectREFR>{};
				return ref && ref->GetFormID() == a_ref && !ref->IsDeleted() ? ref : RE::NiPointer<RE::TESObjectREFR>{};
			}
			bool Disabled(std::uint32_t a_ref) const
			{
				const auto ref = Ref(a_ref);
				return ref && ref->IsDisabled();
			}
			void ClearDisabled(std::uint32_t a_ref) const
			{
				if (const auto ref = Ref(a_ref)) {
					std::atomic_ref<std::uint32_t>{ ref->formFlags }.fetch_and(~DISABLED_FLAG);
				}
			}
			void SetDisabled(std::uint32_t a_ref) const
			{
				if (const auto ref = Ref(a_ref)) {
					std::atomic_ref<std::uint32_t>{ ref->formFlags }.fetch_or(DISABLED_FLAG);
				}
			}
		};

		bool PutsAwayAt(std::uint32_t a_bench);  // whether pieces of ours at this workbench are put away
		bool PutAwayActive();
		std::vector<std::uint32_t> PutAwayBenches();
		bool PutAwayEligibleHere(RE::TESObjectREFR& a_ref);
		bool TurretYields(RE::TESObjectREFR& a_ref);  // ...and for a turret (PutAway::Yields)
		bool OursPutAway(RE::Actor& a_actor);         // whether that actor is one of them, or waits to be
		void PutAwayHide(RE::TESObjectREFR& a_ref, bool a_cull, bool a_collision);
		void PutAwayShow(RE::TESObjectREFR& a_ref, std::uintptr_t a_root, bool a_force = false);
		void PutAwayShowAll(const char* a_why);
		void PutAwayFrame(Clock::time_point a_now);
		bool IsSettlementAnimal(const RE::Actor& a_actor);
		PutAway::SettlerFacts SettlerAwayFacts(RE::Actor& a_actor, std::uint32_t a_bench, bool a_lookForCover = true);
		bool WatchScriptDisables();  // a script's and the console's Disable, watched before their already-disabled check
		void SettlersShowAll(const char* a_why);
		void SettlersForgetWorld();
		void SettlersAwayFrame(Clock::time_point a_now);
		void InstallSettlersAway();
		std::string DescribePutAwayState();
	}
	using namespace Parts;
}
