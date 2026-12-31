#pragma once

// What the parts of WorkshopSync share. The namespace is written in several files, one for each job: WorkshopSync.cpp (all
// that isn't split off yet), WorkshopBuiltUse.cpp (using what someone built), WorkshopRacks.cpp (armor racks),
// WorkshopDamage.cpp (how wrecked pieces are) and WorkshopWorth.cpp (what they count for in a settlement). For those files
// alone: the rest of the mod uses WorkshopSync.h.

#include "Protocol.h"
#include "game/BuiltUse.h"
#include "game/BuriedPieces.h"
#include "game/CopyParts.h"
#include "game/CraftingWorkshop.h"
#include "game/MachineShare.h"
#include "game/RackGearShare.h"
#include "game/RefSet.h"
#include "game/ResourceMirror.h"
#include "game/SendPacer.h"
#include "game/WorkshopApply.h"
#include "game/WorkshopDamage.h"
#include "game/WorkshopGraveyard.h"
#include "game/WorkshopInbox.h"
#include "game/WorkshopNumbers.h"
#include "game/WorkshopPower.h"
#include "game/WorkshopResend.h"
#include "game/WorkshopResources.h"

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
		extern RefSet                   retired;  // copies switched off and kept
		bool                            IsRackBase(const RE::TESForm* a_base);  // an armor rack's (ArmorRacks.h)
		bool                            IsRackCopy(const RE::TESObjectREFR& a_ref);
		bool                            OwnPiece(RE::TESObjectREFR& a_ref, bool a_turrets = false, bool a_racks = false);
		bool                            ActivationBlocked(RE::TESObjectREFR* a_ref);
		std::uintptr_t                  LoadedGraph(const RE::TESObjectREFR& a_ref);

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
	}
	using namespace Parts;
}
