#include "game/Equipment.h"
#include "game/Drop3D.h"
#include "Runtime.h"

#include "MainThread.h"
#include "Protocol.h"
#include "game/ActorMods.h"
#include "game/BipedTies.h"
#include "game/ClickWatch.h"
#include "game/ConsoleQueue.h"
#include "game/GearPlan.h"
#include "game/GearReport.h"
#include "game/Hud.h"
#include "game/InventoryStacks.h"
#include "game/ItemCopies.h"
#include "game/ItemWork.h"
#include "game/LeveledEntries.h"
#include "game/MirrorFrames.h"
#include "game/NpcSync.h"
#include "game/OpenMenus.h"
#include "game/InputLayers.h"
#include "game/Puppets.h"
#include "game/RolledGear.h"
#include "game/SaveGuard.h"
#include "game/StandInGear.h"
#include "game/Gifts.h"
#include "game/Storage.h"
#include "game/StorageGuard.h"
#include "game/HookChain.h"
#include "game/Trades.h"
#include "game/WorkshopSync.h"
#include "game/WorldSync.h"
#include "Text.h"

// kernel32: who set a climbing actor's sit state (Equipment::SetSitHook).
extern "C" {
__declspec(dllimport) unsigned short __stdcall RtlCaptureStackBackTrace(unsigned long a_skip, unsigned long a_count, void** a_frames, unsigned long* a_hash);
}

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <iterator>
#include <mutex>
#include <thread>
#include <optional>
#include <unordered_map>

namespace Equipment
{
	namespace
	{
		constexpr REL::ID POWER_ARMOR_FURNITURE_KEYWORD{ 2194741 };  // PowerArmor::GetFurnitureKeyword
		constexpr REL::ID POWER_ARMOR_FRAME_KEYWORD{ 256520, 2194744, 2194744 };  // PowerArmor::GetFrameKeyword (+374890)
		constexpr REL::ID POWER_ARMOR_DEFAULT_FRAME{ 933667, 2194757, 2194757 };  // PowerArmor::GetDefaultFrame (+374AB0)
		constexpr REL::ID POWER_ARMOR_RACE{ 2194755 };               // PowerArmor::GetPowerArmorRace (+374A70)
		// The engine's send of the load event (+52D9A0). It puts (formID, loaded) in a TESObjectLoadedEvent and sends it
		// through the event's source (+5324D0, ID 2201853). TESObjectREFR::MoveRefToNewSpace (+514F80, ID 2201149) calls
		// it with 1 as a reference comes into an attached cell, and the actor's unload (+C5DB60, ID 2229679) with 0.
		constexpr REL::ID SEND_OBJECT_LOADED{ 2201668 };
		// PowerArmor's frame pick (+987EF0): the frame item the switch-in puts on the actor (see ArmorFrames::ChoosePick).
		// With true it always picks afresh from what the actor has on, touching nothing.
		constexpr REL::ID POWER_ARMOR_FRAME_PICK{ 0, 0, 2219424 };
		// PowerArmor's switch-in (+989D90), the one the Papyrus native SwitchToPowerArmor (+10FC2E0) calls with false
		// once the frame is furniture with the frame keyword and the actor is in no frame. With false it does, in order:
		// creates the actor's ExtraPowerArmor (state 1), sets the frame as its frame, unequips what the race's body slot
		// conflicts with, gives it the power armor race, sounds the steal alarm if the frame or its cell has an owner the
		// actor is not, moves the frame's items onto the actor (filling the frame from its base's container first if it was
		// never looked into), equips the frame item and locks it on, queues the rebuild of the actor's 3D (high or
		// middle-high process only: Set3DUpdateFlag(0x520) and AIProcess::Update3dModel with true, which clears the flags
		// and hands the rebuild to TaskQueueInterface::QueueActorUpdateModel, or to nothing when the model loader already
		// holds a load for the actor), promotes the frame to persist for the power armor race, queues the frame's
		// disabling, and sets state 2. No package, no AI and no animation are involved. The power armor skeleton is on the
		// actor only once that task has run, a frame or more later.
		constexpr REL::ID SWITCH_INTO_POWER_ARMOR{ 0, 0, 2219442 };
		constexpr REL::ID GET_POWER_ARMOR_HANDLE{ 0, 0, 2190600 };  // ExtraDataList::GetPowerArmorHandle (+2908C0)
		// The engine's exit from a frame (PowerArmor, 1.11.240; see MirrorFrames.h). The state is ExtraPowerArmor's.
		constexpr REL::ID GET_POWER_ARMOR_STATE{ 2190605 };    // ExtraDataList::GetPowerArmorState (+2909C0): 7 with no ExtraPowerArmor
		constexpr REL::ID BEGIN_POWER_ARMOR_EXIT{ 2219450 };   // (Actor*) (+98BE40): from state 2, frame put at the actor, state 3; done at once below middle-high
		constexpr REL::ID POWER_ARMOR_EXIT_STEP{ 2219448 };    // (Actor*, level) (+98B580): from state 3 or 4, state 4 while the preload loads, else the transfer
		constexpr REL::ID PRELOAD_PA_EXIT{ 474811 };           // bPreloadPAExit:GamePlay's value (+2F2AF68): the exit's preload is made only when set
		constexpr REL::ID ANIM_GRAPH_PRELOAD_READY{ 2191466 }; // (ExtraAnimGraphPreload*) (+2B4C80): its graphs loaded (read only)
		constexpr REL::ID GET_EXTRA_DATA{ 2190936 };           // ExtraDataList::GetExtraData(uchar) (+2A0350), under the list's lock
		constexpr std::uint8_t EXTRA_ANIM_GRAPH_PRELOAD = 0xCE; // its graphs loaded on the background loader thread
		constexpr REL::ID POWER_ARMOR_EXIT_FINISH{ 2219449 };  // (Actor*, level) (+98B8C0): above level 0, no exit animation; ExtraPowerArmor gone
		// PowerArmor_SyncFurnitureVisualsToInventory (TESObjectREFR*, bool, void*, bool) (+98C470): a frame's 3D given the pieces
		// it holds, each one's model demanded at once (+990C70 -> +4350D0, BSModelDB::Demand). Run by the engine as a frame's 3D
		// is set (+4F65C0) and by task 0x6A (TaskQueueInterface's unpack, +C4D320), which the exit's transfer queues.
		constexpr REL::ID SYNC_FRAME_VISUALS{ 2219453 };
		// The two halves of it, for pieces that are not in the frame (DrawFramePieces). Both work on the 3D alone.
		// (array of BGSMod::Attachment::Mod*, NiNode***) (+98F3A0): takes the models of these mods off the node. Of the array
		// it reads the data pointer at +8 and the count at +18.
		constexpr REL::ID TAKE_OFF_MOD_MODELS{ 2219480 };
		// (Mod*, NiNode*, void*, TBO_InstanceData*) (+4350D0): puts a mod's model on the node, with the instance data's
		// material swaps. False with no model.
		constexpr REL::ID PUT_ON_MOD_MODEL{ 2197531 };
		constexpr REL::ID UPDATE_3D_MODEL{ 2231882 };          // AIProcess::Update3dModel(Actor*, bool) (+D02600)
		constexpr REL::ID REMOVE_EXTRA{ 2190971 };             // ExtraDataList::RemoveExtra(uchar), as the switch-in removes its preload extra
		constexpr REL::ID SET_OWNER{ 2202623 };               // TESObjectREFR::SetOwner(TESForm*) (+562380)
		// (TaskQueueInterface*, TESObjectREFR*, uchar, void*, uchar, uchar) (+C4B890): queues task 0x6A for the frame, which the
		// queue's unpack (+C4D320) runs as PowerArmor_SyncFurnitureVisualsToInventory(frame, the uchar, the pointer, ...)
		// (+98C470, ID 2219453), the frame's 3D given the pieces it holds. Called on the queue's own thread, or with the queue
		// off, it runs at once instead.
		// The engine's own put-a-piece-on-a-frame (+988CD0, ID 2219433, from the container menu's transfers) queues it with
		// the frame, 1 and no pointer as its last step, and so does the transfer of a power armor exit (+98D8C0).
		constexpr REL::ID QUEUE_FRAME_VISUALS{ 2229293 };
		// What the engine asks before it lets our player into furniture (see FrameUse.h).
		constexpr REL::ID GET_MARKER_ENABLED{ 2198041 };      // TESFurniture::GetMarkerEnabled(uint) (+44C590)
		constexpr REL::ID GET_MARKER_USER{ 2202566 };         // TESObjectREFR::GetMarkerUser(ActorHandle&, uint, bool) (+55EA40)
		constexpr REL::ID HAS_FREE_MARKER{ 2202569 };         // TESObjectREFR::HasFreeMarker(bool) (+55F0B0)
		constexpr REL::ID HAS_USERS_OTHER_THAN{ 2202574 };    // TESObjectREFR::HasUsersOtherThan(Actor*, bool) (+55F5A0)
		// The engine's own climb into a frame and out of it, for an actor whose AI runs (1.11.240, read in its code; see BeginClimbIn).
		constexpr REL::ID SET_CURRENT_FURNITURE{ 2232440 };   // AIProcess::SetCurrentFurniture(Actor*, ObjectRefHandle&) (+D3A110): middleHigh->currentFurniture
		constexpr REL::ID FURNITURE_MARKER_DATA{ 2232418 };   // (AIProcess*, Actor*, bool) (+D37400): the current furniture's marker, its entry point, angle, idle and subgraph
		constexpr REL::ID FURNITURE_START{ 2232357 };         // (AIProcess*, Actor*) (+D34EB0, which calls +D34950): want to sit, the furniture subgraph, the entry idle
		constexpr REL::ID PRELOAD_PA_ENTER{ 1398770 };        // bPreloadPAEnter:GamePlay's value (+2F2AF50): the entry's preload of the power armor graph (+989C00 -> +993130)
		constexpr REL::ID UPRIGHT_ANGLE_COSINE{ 4796566 };    // InteractionUtils::QUprightAngleCosine's value (+30EC270)
		constexpr std::uint32_t FURNITURE_MARKERS = 22;       // the markers a piece of furniture can have (its loops' bound)
		// A bone the power armor skeleton has and the human one has not (Meshes\Actors\PowerArmor\CharacterAssets\
		// skeleton.nif against Meshes\Actors\Character\CharacterAssets\skeleton.nif in Fallout4 - Meshes.ba2: the armor
		// bones, Pelvis_Armor, Helmet_Armor, Tank_Armor and the rest, are the power armor skeleton's alone; the human one
		// only has P-Armor connect points, which are no nodes).
		constexpr const char* POWER_ARMOR_BONE = "Pelvis_Armor";
		// A leg bone both skeletons have (Fallout 4's own bone names; the power armor one adds its armor bones to them).
		constexpr const char* LEG_BONE = "LLeg_Thigh";

		// The power armor calls above: off together on a runtime without all of them, said once in the log. Each answers as
		// if no frame were there.
		bool PowerArmorKnown()
		{
			static const Runtime::Feature feature{ "Equipment: power armor", { POWER_ARMOR_FURNITURE_KEYWORD, POWER_ARMOR_FRAME_KEYWORD, POWER_ARMOR_DEFAULT_FRAME,
				POWER_ARMOR_RACE, POWER_ARMOR_FRAME_PICK, SWITCH_INTO_POWER_ARMOR, GET_POWER_ARMOR_HANDLE, SET_OWNER } };
			return feature.On();
		}

		// What tells the frame's own item from other armor (IsFrameItem). Read in old Fallout 4's code too, unlike the rest.
		bool FrameItemKnown()
		{
			static const Runtime::Feature feature{ "Equipment: the power armor frame's item", { POWER_ARMOR_FRAME_KEYWORD, POWER_ARMOR_DEFAULT_FRAME } };
			return feature.On();
		}

		// The furniture marker calls above (FrameUseOf).
		bool MarkersKnown()
		{
			static const Runtime::Feature feature{ "Equipment: furniture markers", { GET_MARKER_ENABLED, GET_MARKER_USER, HAS_FREE_MARKER, HAS_USERS_OTHER_THAN,
				UPRIGHT_ANGLE_COSINE } };
			return feature.On();
		}

		RE::BGSKeyword* FrameKeyword()
		{
			static Runtime::Relocation<RE::BGSKeyword* (*)()> keyword{ POWER_ARMOR_FRAME_KEYWORD };
			return keyword();
		}

		RE::TESObjectARMO* DefaultFrame()
		{
			static Runtime::Relocation<RE::TESObjectARMO* (*)()> frame{ POWER_ARMOR_DEFAULT_FRAME };
			return frame();
		}

		// What an actor was placed from: a leveled one's own base is the game's copy, its leveled data names what was
		// placed. The engine gives a frame to this as an NPC gets out of it (TESObjectREFR::GetOriginalObjectReference).
		RE::TESForm* OriginalBase(RE::Actor* a_actor)
		{
			if (a_actor->extraList) {
				if (const auto leveled = a_actor->extraList->GetByType<RE::ExtraLeveledCreature>(); leveled && leveled->originalBase) {
					return leveled->originalBase;
				}
			}
			return a_actor->GetObjectReference();
		}

		// Both start afresh with each session (OnSessionStart).
		OwnGear::Tally     ownGear;
		OwnGear::LogBudget ownGearLog;
		// By actor: its 3D as last seen, behind a lock (ItemWork::Book): ReadyForGraph is asked on the engine's job threads too.
		ItemWork::Book itemWork;   // ReadyForItems
		ItemWork::Book graphWork;  // ReadyForGraph
		// Our player's worn items already said in the log as left out of the gear report, or said in it without the mods
		// made at runtime. Starts afresh with each session too.
		GearReport::RuntimeWorn runtimeWorn;
		// Give's warnings about a stand-in's copy, each said once for an item a session.
		GearReport::RuntimeWorn recordEffectSaid;
		GearReport::RuntimeWorn noInstanceSaid;
		GearReport::RuntimeWorn sharedListSaid;

		// Where a form comes from, for a log line: the plugin that made it and the last one to change it.
		std::string SourceOf(const RE::TESForm& a_form)
		{
			const auto first = a_form.GetFile(0);
			const auto last = a_form.GetFile(-1);
			return !first ? std::string("made at runtime") :
			       last && last != first ? std::format("from {}, last changed by {}", first->GetFilename(), last->GetFilename()) :
			                               std::format("from {}", first->GetFilename());
		}

		constexpr std::uint32_t PIP_BOY = 0x00021B3B;  // Fallout4.esm: the Pip-Boy (armor)
		constexpr std::uint32_t CAPS = 0x0000000F;     // Caps001

		bool IsThrowable(const RE::TESForm* a_form)
		{
			const auto weapon = a_form && a_form->GetFormType() == RE::ENUM_FORM_ID::kWEAP ? a_form->As<RE::TESObjectWEAP>() : nullptr;
			if (!weapon) {
				return false;
			}
			const auto type = weapon->weaponData.type.get();
			return type == RE::WEAPON_TYPE::kGrenade || type == RE::WEAPON_TYPE::kMine;
		}

		// A weapon held in the hand: a gun or a melee weapon, not a grenade or mine (GearReport::HandsAsHeld).
		bool InHand(std::uint32_t a_item)
		{
			const auto form = RE::TESForm::GetFormByID(a_item);
			return form && form->GetFormType() == RE::ENUM_FORM_ID::kWEAP && !IsThrowable(form);
		}

		bool IsOurPlayer(const RE::Actor* a_actor)
		{
			return a_actor && (a_actor->IsPlayerRef() || a_actor == RE::PlayerCharacter::GetSingleton());
		}

		// A weapon in the engine's own equipped list of an actor: its base form, and its instance data (only compared
		// with a stack's, never read through).
		struct EngineWeapon
		{
			std::uint32_t item = 0;
			const void*   instance = nullptr;
		};

		// The weapons the engine's equipped list holds (the actor's middle-high process, as MuzzleFlash's EquippedGun and
		// EngineHolds below read it), or nullopt when the actor has no such process. Read on its own, with no other lock
		// held.
		std::optional<std::vector<EngineWeapon>> EngineWeapons(RE::Actor* a_actor)
		{
			const auto process = a_actor ? a_actor->currentProcess : nullptr;
			const auto middle = process ? process->middleHigh : nullptr;
			if (!middle) {
				return std::nullopt;
			}
			std::vector<EngineWeapon> out;
			RE::BSAutoLock l{ middle->equippedItemsLock };
			for (const auto& equipped : middle->equippedItems) {
				const auto object = equipped.item.object;
				if (object && object->GetFormType() == RE::ENUM_FORM_ID::kWEAP) {
					out.push_back({ object->GetFormID(), equipped.item.instanceData.get() });
				}
			}
			return out;
		}

		// The base forms of those, for GearReport::HandsAsHeld.
		std::optional<std::vector<std::uint32_t>> HeldItems(const std::optional<std::vector<EngineWeapon>>& a_weapons)
		{
			if (!a_weapons) {
				return std::nullopt;
			}
			std::vector<std::uint32_t> out;
			for (const auto& weapon : *a_weapons) {
				out.push_back(weapon.item);
			}
			return out;
		}
	}

	// What the engine says of the reference, for OwnGear::Judge.
	static OwnGear::Target Facts(RE::TESObjectREFR* a_ref)
	{
		OwnGear::Target target;
		target.exists = a_ref && !a_ref->IsDeleted();
		if (a_ref) {
			const auto player = RE::PlayerCharacter::GetSingleton();
			target.player = a_ref->IsPlayerRef() || a_ref == player;
			const auto actor = a_ref->As<RE::Actor>();
			target.standIn = actor && Puppets::IsPuppet(actor);
			target.mirrored = actor && !target.standIn && Puppets::IsRegistered(actor);
			target.madeHere = a_ref->IsCreated();
			target.friendsRack = actor && target.madeHere && WorkshopSync::IsFriendsRack(*actor);
			const auto base = a_ref->GetObjectReference();
			target.container = !actor && base && base->Is(RE::ENUM_FORM_ID::kCONT);
			const auto ours = player ? PowerArmorFrameOf(player) : RE::NiPointer<RE::TESObjectREFR>{};
			target.playersFrame = ours && ours.get() == a_ref;
			target.inWorld = a_ref->GetParentCell() != nullptr;
			// A persistent reference an inventory took keeps the engine's handle of that inventory (ExtraReferenceHandles'
			// containerRef). Read only for one in no cell: whose inventory it is decides whether a pickup waits.
			if (!target.inWorld && a_ref->extraList) {
				if (const auto handles = a_ref->extraList->GetByType<RE::ExtraReferenceHandles>()) {
					if (const auto holder = handles->containerRef.get(); holder && holder.get() != a_ref) {
						target.heldByPlayer = holder->IsPlayerRef() || holder.get() == player;
						target.heldHere = !target.heldByPlayer;
					}
				}
			}
		}
		return target;
	}

	OwnGear::Verdict Judge(RE::TESObjectREFR* a_ref, OwnGear::Change a_change)
	{
		return OwnGear::Judge(a_change, Facts(a_ref));
	}

	bool Count(RE::TESObjectREFR* a_ref, OwnGear::Change a_change, OwnGear::Verdict a_verdict)
	{
		if (ownGear.Count(a_verdict)) {
			return true;
		}
		switch (ownGearLog.Take(a_verdict)) {
		case OwnGear::LogBudget::Log::kSkip:
			break;
		case OwnGear::LogBudget::Log::kLog:
			REX::WARN("Equipment: {} for {:08X} refused: {}", OwnGear::Name(a_change), a_ref ? a_ref->GetFormID() : 0, OwnGear::Name(a_verdict));
			break;
		case OwnGear::LogBudget::Log::kLogLast:
			REX::WARN("Equipment: {} for {:08X} refused: {} (the last {} refusal logged this session; net status counts them)", OwnGear::Name(a_change),
				a_ref ? a_ref->GetFormID() : 0, OwnGear::Name(a_verdict), OwnGear::Alarming(a_verdict) ? "alarming" : "benign");
			break;
		}
		return false;
	}

	bool MayChange(RE::TESObjectREFR* a_ref, OwnGear::Change a_change)
	{
		return Count(a_ref, a_change, Judge(a_ref, a_change));
	}

	bool ReadyForItems(RE::Actor* a_actor, std::string_view a_what, bool a_waitQuiet)
	{
		if (!a_actor) {
			return false;
		}
		ItemWork::Facts facts;
		facts.exists = !a_actor->IsDeleted();
		facts.root = reinterpret_cast<std::uintptr_t>(a_actor->Get3D());
		facts.hasProcess = a_actor->currentProcess != nullptr;
		const auto cell = a_actor->GetParentCell();
		facts.cellAttached = cell && cell->cellState == RE::TESObjectCELL::CELL_STATE::kAttached;
		const auto id = a_actor->GetFormID();
		const auto judged = itemWork.Judge(id, facts, ItemWork::Clock::now(), !a_waitQuiet);
		if (judged.say) {
			REX::INFO("Equipment: {} for {:08X} deferred: {} (item work waits for a loaded, settled actor; {} deferred so far)", a_what, id, ItemWork::Name(judged.verdict), judged.deferred);
		}
		return judged.ready;
	}

	bool ReadyForGraph(RE::Actor* a_actor, std::string_view a_what)
	{
		if (!a_actor) {
			return false;
		}
		ItemWork::Facts facts;
		facts.exists = !a_actor->IsDeleted();
		facts.root = reinterpret_cast<std::uintptr_t>(a_actor->Get3D());
		facts.hasProcess = a_actor->currentProcess != nullptr;
		const auto cell = a_actor->GetParentCell();
		facts.cellAttached = cell && cell->cellState == RE::TESObjectCELL::CELL_STATE::kAttached;
		const auto id = a_actor->GetFormID();
		const auto judged = graphWork.Judge(id, facts, ItemWork::Clock::now(), true);
		if (judged.say) {
			REX::INFO("Equipment: {} for {:08X} deferred: {} (an action or graph event waits for a loaded, settled actor; {} deferred so far)", a_what, id,
				ItemWork::Name(judged.verdict), judged.deferred);
		}
		return judged.ready;
	}

	std::uint32_t GraphDeferred()
	{
		return graphWork.Deferred();
	}

	namespace
	{
		// Item work on an actor done at the end of the change that made it (ItemWork::Worked): the next waits ItemWork::QUIET.
		struct WorkMark
		{
			explicit WorkMark(const RE::Actor* a_actor) : id(a_actor ? a_actor->GetFormID() : 0) {}
			~WorkMark()
			{
				if (id != 0) {
					itemWork.Worked(id, ItemWork::Clock::now());
				}
			}
			std::uint32_t id;
		};
	}

	std::uint32_t ItemWorkDeferred()
	{
		return itemWork.Deferred();
	}

	void ItemWorkDone(RE::Actor* a_actor)
	{
		const WorkMark mark(a_actor);
	}

	bool MayMakeWay(RE::TESObjectREFR* a_ref, bool a_pickedUp)
	{
		auto target = Facts(a_ref);
		target.pickedUp = a_pickedUp;
		return Count(a_ref, OwnGear::Change::kOwnDrop, OwnGear::Judge(OwnGear::Change::kOwnDrop, target));
	}

	namespace
	{
		void ClearReached();
		void ClearLanding();
	}

	void BeforeLoad()
	{
		itemWork.Forget();
		graphWork.Forget();
	}

	void OnSessionStart()
	{
		ClearReached();
		ClearLanding();
		itemWork.Clear();
		graphWork.Clear();
		ownGear = {};
		ownGearLog = {};
		runtimeWorn.Clear();
		recordEffectSaid.Clear();
		noInstanceSaid.Clear();
		sharedListSaid.Clear();
	}

	std::string DescribeOwnGear()
	{
		using OwnGear::Verdict;
		const auto of = [](Verdict a_verdict) { return ownGear.refused[static_cast<std::size_t>(a_verdict)]; };
		return std::format("ownGear: refused={} ourPlayer={} wrongActor={} notCopy={} ourFrame={} inOurInventory={} inInventory={} notPlaced={} gone={}", ownGear.Refused(),
			ownGear.ourPlayer, of(Verdict::kWrongActor), of(Verdict::kNotCopy), of(Verdict::kOurFrame), of(Verdict::kInOurInventory), of(Verdict::kInInventory),
			of(Verdict::kNotPlaced), of(Verdict::kGone));
	}

	std::string DescribeInventory(RE::Actor* a_actor)
	{
		const auto list = a_actor ? a_actor->inventoryList : nullptr;
		if (!list) {
			return "error: no inventory";
		}
		std::vector<std::pair<std::uint32_t, std::uint32_t>> stacks;  // form, count
		std::uint32_t weapons = 0;
		std::uint32_t armor = 0;
		std::uint32_t pipBoys = 0;
		bool          pipBoyWorn = false;
		std::uint32_t caps = 0;
		{
			RE::BSAutoReadLock l{ list->rwLock };
			for (auto& entry : list->data) {
				if (!entry.object) {
					continue;
				}
				const auto id = entry.object->GetFormID();
				const auto count = entry.GetCount();
				stacks.emplace_back(id, count);
				if (entry.object->Is(RE::ENUM_FORM_ID::kWEAP)) {
					weapons += count;
				} else if (entry.object->Is(RE::ENUM_FORM_ID::kARMO)) {
					armor += count;
				}
				if (id == PIP_BOY) {
					pipBoys += count;
					for (auto stack = entry.stackData.get(); stack; stack = stack->nextStack.get()) {
						pipBoyWorn |= stack->IsEquipped();
					}
				}
				if (id == CAPS) {
					caps += count;
				}
			}
		}
		std::ranges::sort(stacks);
		// FNV-1a over every stack, so two looks can be compared at a glance.
		std::uint64_t hash = 14695981039346656037ull;
		std::uint64_t items = 0;
		for (const auto& [id, count] : stacks) {
			for (const auto value : { id, count }) {
				for (int shift = 0; shift < 32; shift += 8) {
					hash = (hash ^ ((value >> shift) & 0xFF)) * 1099511628211ull;
				}
			}
			items += count;
		}
		const auto worn = Read(a_actor);
		std::string out = std::format("stacks={} items={} weapons={} armor={} caps={} pipboy={} pipboyWorn={} hash={:016X} equipped({})=", stacks.size(), items, weapons, armor, caps,
			pipBoys, pipBoyWorn, hash, worn.size());
		for (std::size_t i = 0; i < worn.size(); ++i) {
			out += std::format("{}{:08X}", i ? "," : "", worn[i]);
		}
		return out;
	}

	std::vector<std::uint32_t> Read(RE::Actor* a_actor)
	{
		auto items = ReadInOrder(a_actor);
		std::ranges::sort(items);
		return items;
	}

	std::vector<std::uint32_t> ReadInOrder(RE::Actor* a_actor)
	{
		std::vector<std::uint32_t> items;
		const auto list = a_actor ? a_actor->inventoryList : nullptr;
		if (!list) {
			return items;
		}
		// Our player's hand weapons are said as the engine holds them (GearReport::HandsAsHeld): a stale equipped flag on
		// a stack of a gun they no longer hold must not reach their friends. Read before the inventory's lock is taken.
		const bool own = IsOurPlayer(a_actor);
		const auto held = own ? HeldItems(EngineWeapons(a_actor)) : std::nullopt;
		std::vector<std::string> leftOut;  // lines for the log, written once the inventory's lock is let go
		{
			RE::BSAutoReadLock l{ list->rwLock };
			for (auto& item : list->data) {
				const auto object = item.object;
				if (!object || !object->Is(RE::ENUM_FORM_ID::kARMO, RE::ENUM_FORM_ID::kWEAP)) {
					continue;
				}
				bool worn = false;
				for (auto stack = item.stackData.get(); stack && !worn; stack = stack->nextStack.get()) {
					worn = stack->IsEquipped();
				}
				if (!worn) {
					continue;
				}
				// Runtime-created forms (0xFF......) don't exist in other players' games. Our player's is said once
				// (GearReport::RuntimeWorn): a weapon replacer that hands out a gun its script made is one such.
				if (GearReport::MadeAtRuntime(object->GetFormID())) {
					if (own && runtimeWorn.Fresh(object->GetFormID())) {
						leftOut.push_back(std::format("Equipment: our player wears {:08X} '{}' ({}), a form made at runtime, which no other game has: it is left out of the gear "
													  "friends are told of, so their games show our player without it",
							object->GetFormID(), RE::TESFullName::GetFullName(*object), object->Is(RE::ENUM_FORM_ID::kWEAP) ? "a weapon" : "armor"));
					}
					continue;
				}
				if (!std::ranges::contains(items, object->GetFormID())) {
					items.push_back(object->GetFormID());
				}
			}
		}
		for (const auto& line : leftOut) {
			REX::WARN("{}", line);
		}
		if (own) {
			items = GearReport::HandsAsHeld(std::move(items), held, InHand);
		}
		if (items.size() > Protocol::MAX_EQUIPMENT) {
			items.resize(Protocol::MAX_EQUIPMENT);
		}
		return items;
	}

	namespace
	{
		// The mods on one copy of an item, as its BGSObjectInstanceExtra lists them. One the engine keeps listed but
		// disabled is left out, and so is a runtime-created form (0xFF......), which no other game has.
		std::vector<Protocol::ItemMod> ModsOn(const RE::BGSObjectInstanceExtra& a_extra)
		{
			std::vector<Protocol::ItemMod> mods;
			if (!a_extra.values) {
				return mods;
			}
			for (const auto& data : a_extra.GetIndexData()) {
				if (data.disabled || data.objectID == 0 || (data.objectID >> 24) == 0xFF) {
					continue;
				}
				mods.push_back({ data.objectID, data.index, data.rank });
			}
			return mods;
		}

		// The mods ModsOn leaves out as made at runtime, for a log line ("FF000DA1,FF000DA2"); empty when there are none.
		std::string RuntimeModsOn(const RE::BGSObjectInstanceExtra& a_extra)
		{
			std::string out;
			if (!a_extra.values) {
				return out;
			}
			for (const auto& data : a_extra.GetIndexData()) {
				if (!data.disabled && GearReport::MadeAtRuntime(data.objectID)) {
					out += std::format("{}{:08X}", out.empty() ? "" : ",", data.objectID);
				}
			}
			return out;
		}

		const RE::BGSObjectInstanceExtra* InstanceOf(const RE::BGSInventoryItem::Stack& a_stack)
		{
			return a_stack.extra ? a_stack.extra->GetByType<RE::BGSObjectInstanceExtra>() : nullptr;
		}

		// The stack's instance data (its ExtraInstanceData), or nullptr; only compared with the engine's, never read.
		const void* InstanceDataOf(const RE::BGSInventoryItem::Stack& a_stack)
		{
			const auto extra = a_stack.extra ? a_stack.extra->GetByType<RE::ExtraInstanceData>() : nullptr;
			return extra ? extra->data.get() : nullptr;
		}
	}

	std::vector<Protocol::ItemMods> ReadMods(RE::Actor* a_actor)
	{
		std::vector<Protocol::ItemMods> out;
		const auto items = Read(a_actor);
		const auto list = a_actor ? a_actor->inventoryList : nullptr;
		if (!list || items.empty()) {
			return out;
		}
		// Our player's copy in hand is the one whose mods are said, when more than one copy of the gun is flagged equipped
		// (GearReport::StackToRead). Read before the inventory's lock is taken.
		const bool own = IsOurPlayer(a_actor);
		const auto held = own ? EngineWeapons(a_actor) : std::nullopt;
		// Lines for the log, written once the inventory's lock is let go: declared before the lock, so it is.
		struct Lines
		{
			~Lines()
			{
				for (const auto& line : lines) {
					REX::WARN("{}", line);
				}
			}
			std::vector<std::string> lines;
		} saidShort;
		RE::BSAutoReadLock l{ list->rwLock };
		for (auto& item : list->data) {
			if (!item.object || !std::ranges::binary_search(items, item.object->GetFormID()) || StandInGear::ModsOf(out, item.object->GetFormID())) {
				continue;
			}
			std::vector<const RE::BGSInventoryItem::Stack*> flagged;
			std::vector<const void*>                        instances;
			for (auto stack = item.stackData.get(); stack; stack = stack->nextStack.get()) {
				if (stack->IsEquipped()) {
					flagged.push_back(stack);
					instances.push_back(InstanceDataOf(*stack));
				}
			}
			if (flagged.empty()) {
				continue;
			}
			const void* heldInstance = nullptr;
			if (held) {
				const auto found = std::ranges::find(*held, item.object->GetFormID(), &EngineWeapon::item);
				heldInstance = found != held->end() ? found->instance : nullptr;
			}
			const auto& stack = *flagged[GearReport::StackToRead(instances, heldInstance)];
			if (const auto instance = InstanceOf(stack); instance && instance->values) {
				out.push_back({ item.object->GetFormID(), instance->itemIndex, ModsOn(*instance) });
				// Our player's worn item with mods made at runtime is said once (GearReport::RuntimeWorn): a weapon replacer
				// whose script builds the gun's mods is one such, and a friend's game builds the gun without them.
				if (own) {
					if (const auto made = RuntimeModsOn(*instance); !made.empty() && runtimeWorn.Fresh(item.object->GetFormID())) {
						saidShort.lines.push_back(std::format("Equipment: our player wears {:08X} '{}' ({}) with mods made at runtime ({}), which no other game has: friends are "
															  "told of it without them ({} of its mods are said), so their games may show it with parts missing",
							item.object->GetFormID(), RE::TESFullName::GetFullName(*item.object), SourceOf(*item.object), made, out.back().mods.size()));
					}
				}
			} else if (const auto armor = item.object->GetFormType() == RE::ENUM_FORM_ID::kARMO ? item.object->As<RE::TESObjectARMO>() : nullptr; armor && !armor->objectTemplate.items.empty()) {
				// A worn piece with combinations but no mods is said plain: said nothing, the other game rolls its own.
				out.push_back({ item.object->GetFormID(), StandInGear::NO_TEMPLATE, {} });
			}
		}
		return out;
	}

	std::optional<std::vector<Protocol::ItemMod>> ReadActorMods(RE::Actor* a_actor)
	{
		if (!a_actor || !a_actor->extraList) {
			return std::nullopt;
		}
		const auto instance = a_actor->extraList->GetByType<RE::BGSObjectInstanceExtra>();
		if (!instance || !instance->values) {
			return std::vector<Protocol::ItemMod>{};  // nothing on it: a robot with no parts of its own, or anyone else
		}
		return ActorMods::Listed(instance->GetIndexData());
	}

	bool ActorModsKnown()
	{
		static const Runtime::Feature feature{ "Equipment: robots' parts", { REMOVE_EXTRA } };
		return feature.On();
	}

	bool AttachActorMod(RE::Actor* a_actor, const Protocol::ItemMod& a_mod)
	{
		MainThread::Assert("Equipment::AttachActorMod");
		const auto mod = RE::TESForm::GetFormByID<RE::BGSMod::Attachment::Mod>(a_mod.mod);
		if (!a_actor || !a_actor->extraList || !mod) {
			return false;
		}
		// The whole of the native AttachMod (+1153970, ID 2253388), which passes rank 1 too: it makes the instance data anew
		// and flags the actor's 3D itself.
		return RE::BGSObjectInstanceExtra::AttachModToReference(*a_actor, *mod, a_mod.index, 1);
	}

	bool RemoveActorMod(RE::Actor* a_actor, const Protocol::ItemMod& a_mod)
	{
		MainThread::Assert("Equipment::RemoveActorMod");
		const auto mod = RE::TESForm::GetFormByID<RE::BGSMod::Attachment::Mod>(a_mod.mod);
		if (!a_actor || !a_actor->extraList || !mod || !ActorModsKnown()) {
			return false;
		}
		const auto instance = a_actor->extraList->GetByType<RE::BGSObjectInstanceExtra>();
		constexpr std::uint32_t NOT_FOUND = 0xFFFFFFFF;
		if (!instance || instance->RemoveMod(mod, a_mod.index) == NOT_FOUND) {
			return false;
		}
		// The rest of the native RemoveMod (+115C520, ID 2253522): the old instance data goes, it is made anew from what is
		// left, and the 3D is flagged with the bits +11827B0 (ID 2254284) gives an actor. The native takes the mod off
		// whatever index it is at. Ours names it, so the same paint on another part stays.
		static const Runtime::Relocation<void (*)(RE::ExtraDataList*, std::uint8_t)> removeExtra{ REMOVE_EXTRA };
		removeExtra(a_actor->extraList.get(), static_cast<std::uint8_t>(RE::EXTRA_DATA_TYPE::kInstanceData));
		a_actor->extraList->CreateInstanceData(a_actor->GetObjectReference(), true);
		constexpr auto REBUILD = static_cast<RE::RESET_3D_FLAGS>(0x37);
		a_actor->Set3DUpdateFlag(REBUILD);
		return true;
	}

	// Whether the actor carries at least one of the item.
	bool Has(RE::Actor* a_actor, std::uint32_t a_item)
	{
		const auto list = a_actor ? a_actor->inventoryList : nullptr;
		if (!list) {
			return false;
		}
		RE::BSAutoReadLock l{ list->rwLock };
		for (auto& entry : list->data) {
			if (entry.object && entry.object->GetFormID() == a_item) {
				return entry.GetCount() > 0;
			}
		}
		return false;
	}

	namespace
	{
		GearPlan::Slots SlotsOf(std::uint32_t a_item)
		{
			const auto form = RE::TESForm::GetFormByID(a_item);
			if (!form) {
				return 0;
			}
			if (const auto armor = form->GetFormType() == RE::ENUM_FORM_ID::kARMO ? form->As<RE::TESObjectARMO>() : nullptr) {
				return static_cast<const RE::BGSBipedObjectForm*>(armor)->bipedModelData.bipedObjectSlots;
			}
			if (form->GetFormType() == RE::ENUM_FORM_ID::kWEAP) {
				return IsThrowable(form) ? GearPlan::THROWABLE_SLOT : GearPlan::WEAPON_SLOT;
			}
			return 0;
		}
	}

	namespace
	{
		// A stack of the item the actor holds (the first, or the first flagged equipped when a_worn): its number among the
		// item's stacks and its instance data, what the equip manager is told so it puts on or takes off that copy.
		struct StackOf
		{
			RE::TESBoundObject*                       object = nullptr;
			std::uint32_t                             index = 0;
			RE::BSTSmartPointer<RE::TBO_InstanceData> data;
		};

		std::optional<StackOf> FindStackOf(RE::Actor* a_actor, std::uint32_t a_item, bool a_worn)
		{
			const auto list = a_actor ? a_actor->inventoryList : nullptr;
			if (!list) {
				return std::nullopt;
			}
			RE::BSAutoReadLock l{ list->rwLock };
			for (auto& entry : list->data) {
				if (!entry.object || entry.object->GetFormID() != a_item || entry.GetCount() == 0) {
					continue;
				}
				std::uint32_t index = 0;
				for (auto stack = entry.stackData.get(); stack; stack = stack->nextStack.get(), ++index) {
					if (a_worn && !stack->IsEquipped()) {
						continue;
					}
					StackOf out{ entry.object, index, {} };
					if (const auto extra = stack->extra ? stack->extra->GetByType<RE::ExtraInstanceData>() : nullptr) {
						out.data = extra->data;
					}
					return out;
				}
			}
			return std::nullopt;
		}

		// A weapon's own slot (a grenade's, a gun's), read from the form; none for armor (its biped slots say where it goes).
		const RE::BGSEquipSlot* EquipSlotOf(RE::TESBoundObject* a_object)
		{
			const auto weapon = a_object && a_object->GetFormType() == RE::ENUM_FORM_ID::kWEAP ? a_object->As<RE::TESObjectWEAP>() : nullptr;
			return weapon ? (weapon->weaponData.equipSlot ? weapon->weaponData.equipSlot : weapon->equipSlot) : nullptr;
		}

		// Puts the item on a friend's NPC's copy through the engine's equip manager without its equip sound: a dressing is
		// this game putting right what its own roll got wrong, not the NPC changing clothes, and the console's equipitem played
		// the engine's sound for each piece: 15 copies dressed at once made 41 equips in 10 s in a friend's game (the rig,
		// 2026-11-29), the clicking that makes players quit. Applied now when the engine takes it, else queued (still without
		// its sound), landing a moment later (RolledGear::Landing). False when it holds none, or the engine refused both.
		// a_ownSlot: the slot is the weapon's own. Without it the engine picks it itself, from the same item (By::kEngine).
		bool EquipQuietly(RE::Actor* a_actor, std::uint32_t a_item, bool a_ownSlot = true)
		{
			const auto manager = RE::ActorEquipManager::GetSingleton();
			const auto stack = manager ? FindStackOf(a_actor, a_item, false) : std::nullopt;
			if (!stack) {
				return false;
			}
			const RE::BGSObjectInstance instance{ stack->object, stack->data.get() };
			const auto                  slot = a_ownSlot ? EquipSlotOf(stack->object) : nullptr;
			// queue, force, sounds, now, locked
			if (manager->EquipObject(a_actor, instance, stack->index, 1, slot, false, false, false, true, false)) {
				return true;
			}
			return manager->EquipObject(a_actor, instance, stack->index, 1, slot, true, false, false, false, false);
		}

		// Takes the item off the copy (its stack flagged equipped) without the engine's sound, there and then. False when it
		// wears none, or the engine refused.
		bool UnequipQuietly(RE::Actor* a_actor, std::uint32_t a_item, bool a_ownSlot = true)
		{
			const auto manager = RE::ActorEquipManager::GetSingleton();
			const auto stack = manager ? FindStackOf(a_actor, a_item, true) : std::nullopt;
			if (!stack) {
				return false;
			}
			const RE::BGSObjectInstance instance{ stack->object, stack->data.get() };
			// number, slot, stack, queue, force, sounds, now, slot being replaced
			return manager->UnequipObject(a_actor, &instance, 1, a_ownSlot ? EquipSlotOf(stack->object) : nullptr, stack->index, false, false, false, true, nullptr);
		}

		// Put on quietly, else by the console as before (the engine's sound, counted by ClickWatch). Whether it went quietly.
		bool EquipOnCopy(RE::Actor* a_actor, std::uint32_t a_item)
		{
			if (EquipQuietly(a_actor, a_item)) {
				return true;
			}
			ClickWatch::Note(ClickRates::Source::kEquip);
			ConsoleQueue::Run(std::format("{:08X}.equipitem {:08X}", a_actor->GetFormID(), a_item));
			return false;
		}

		// Taken off quietly, else by the console as before (its sound, counted by ClickWatch). Whether it went quietly.
		bool UnequipOnCopy(RE::Actor* a_actor, std::uint32_t a_item)
		{
			if (UnequipQuietly(a_actor, a_item)) {
				return true;
			}
			ClickWatch::Note(ClickRates::Source::kEquip);
			ConsoleQueue::Run(std::format("{:08X}.unequipitem {:08X}", a_actor->GetFormID(), a_item));
			return false;
		}

		std::uint32_t quietEquips = 0;  // dressings' equips and unequips the engine took without its sound
		std::uint32_t loudEquips = 0;   // ... it refused, done by the console (its sound)
	}

	std::uint32_t Wear(RE::Actor* a_actor, const std::vector<std::uint32_t>& a_items)
	{
		if (!a_actor || !MayChange(a_actor, OwnGear::Change::kDressCopy) || !ReadyForItems(a_actor, "Wear")) {
			return 0;
		}
		const WorkMark done{ a_actor };
		const auto has = [&](std::uint32_t a_item) {
			const auto form = RE::TESForm::GetFormByID(a_item);
			return form && form->Is(RE::ENUM_FORM_ID::kARMO, RE::ENUM_FORM_ID::kWEAP) && Has(a_actor, a_item);
		};
		const auto piece = [](std::uint32_t a_item) { return IsPowerArmorPiece(RE::TESForm::GetFormByID(a_item)); };
		const auto equip = GearPlan::Equip(Read(a_actor), a_items, InPowerArmor(a_actor), has, piece, SlotsOf);
		for (const auto item : equip) {
			// Without the engine's sound where it takes it (EquipOnCopy): a copy put right is no NPC changing clothes.
			++(EquipOnCopy(a_actor, item) ? quietEquips : loudEquips);
		}
		// The one exception to "nothing is given": a replayed throw needs the grenade in the hand, and spends it.
		if (!InPowerArmor(a_actor)) {
			HoldThrowable(a_actor, a_items);
		}
		return static_cast<std::uint32_t>(equip.size());
	}

	namespace
	{
		// The mods on the actor's copy of an item (the one it wears, else its first; none on a copy without an instance
		// extra), or nullopt when it carries none.
		std::optional<std::vector<Protocol::ItemMod>> CarriedMods(RE::Actor* a_actor, std::uint32_t a_item)
		{
			const auto list = a_actor ? a_actor->inventoryList : nullptr;
			if (!list) {
				return std::nullopt;
			}
			RE::BSAutoReadLock l{ list->rwLock };
			for (auto& entry : list->data) {
				if (!entry.object || entry.object->GetFormID() != a_item) {
					continue;
				}
				if (entry.GetCount() == 0) {
					return std::nullopt;
				}
				const RE::BGSInventoryItem::Stack* copy = entry.stackData.get();
				for (auto stack = entry.stackData.get(); stack; stack = stack->nextStack.get()) {
					if (stack->IsEquipped()) {
						copy = stack;
						break;
					}
				}
				const auto instance = copy ? InstanceOf(*copy) : nullptr;
				return instance ? ModsOn(*instance) : std::vector<Protocol::ItemMod>{};
			}
			return std::nullopt;
		}

		// Whether this game has the mod: one from a plugin it hasn't is left off the stand-in's copy.
		bool ModHere(std::uint32_t a_mod)
		{
			return RE::TESForm::GetFormByID<RE::BGSMod::Attachment::Mod>(a_mod) != nullptr;
		}

		// One enchantment as StandInGear::Keeps weighs it.
		StandInGear::Enchantment FactsOf(const RE::EnchantmentItem* a_enchantment)
		{
			if (!a_enchantment) {
				return { .present = false };
			}
			StandInGear::Enchantment facts{ .castingType = a_enchantment->data.castingType.underlying(), .delivery = a_enchantment->data.delivery.underlying() };
			for (const auto effect : a_enchantment->listOfEffects) {
				facts.explodes |= effect && effect->effectSetting && effect->effectSetting->data.explosion;
			}
			return facts;
		}

		// The copy's enchantment list (where its instance data keeps it) and the base form's own, for an armor piece or a gun.
		struct EffectLists
		{
			RE::BSTArray<RE::EnchantmentItem*>**      copy = nullptr;
			const RE::BSTArray<RE::EnchantmentItem*>* base = nullptr;
			bool                                      armor = false;
		};

		EffectLists ListsOf(RE::TESBoundObject& a_object, RE::TBO_InstanceData* a_data)
		{
			if (!a_data) {
				return {};
			}
			// The instance data the engine made for an armor object is an armor's, a gun's a gun's (as MuzzleFlash reads one).
			if (const auto armor = a_object.GetFormType() == RE::ENUM_FORM_ID::kARMO ? a_object.As<RE::TESObjectARMO>() : nullptr) {
				return { &static_cast<RE::TESObjectARMO::InstanceData*>(a_data)->enchantments, armor->armorData.enchantments, true };
			}
			if (const auto weapon = a_object.GetFormType() == RE::ENUM_FORM_ID::kWEAP ? a_object.As<RE::TESObjectWEAP>() : nullptr) {
				return { &static_cast<RE::TESObjectWEAP::InstanceData*>(a_data)->enchantments, weapon->weaponData.enchantments, false };
			}
			return {};
		}

		// The enchantments a stand-in's copy comes with that would act here (StandInGear::PlanEffects), left off before the copy
		// is in its inventory: none of a friend's armor's effects runs here, and none of a gun's on its wielder. The base
		// form's own list is never edited. Returns how many were left off; a_shared: some were to be, but the list is the
		// base form's.
		std::size_t LeaveOffEffects(RE::TESBoundObject& a_object, RE::TBO_InstanceData* a_data, bool& a_shared)
		{
			a_shared = false;
			const auto lists = ListsOf(a_object, a_data);
			const auto list = lists.copy ? *lists.copy : nullptr;
			if (!list || list->empty()) {
				return 0;
			}
			std::vector<StandInGear::Enchantment> facts;
			for (const auto enchantment : *list) {
				facts.push_back(FactsOf(enchantment));
			}
			const auto plan = StandInGear::PlanEffects(lists.armor, facts, list == lists.base);
			switch (plan.what) {
			case StandInGear::Effects::kKeep:
				return 0;
			case StandInGear::Effects::kErase:
				for (const auto index : plan.off) {  // highest first, so the others keep their places
					list->erase(list->begin() + static_cast<std::ptrdiff_t>(index));
				}
				return plan.off.size();
			case StandInGear::Effects::kDetach:
				*lists.copy = nullptr;
				return plan.off.size();
			case StandInGear::Effects::kShared:
				a_shared = true;
				return 0;
			}
			return 0;
		}

		// The item's record's own object effect (TESEnchantableForm: a record's EITM) when the stand-in would not keep it
		// (StandInGear::Keeps), or null. No mod added it, so LeaveOffEffects does not reach it: where the engine applies it
		// from on an equip is not read yet. Said in the log (Give) and shown by the equipped dev command.
		const RE::EnchantmentItem* RecordEffectOf(const RE::TESBoundObject& a_object)
		{
			const RE::TESEnchantableForm* form = nullptr;
			if (a_object.GetFormType() == RE::ENUM_FORM_ID::kARMO) {
				form = a_object.As<RE::TESObjectARMO>();
			} else if (a_object.GetFormType() == RE::ENUM_FORM_ID::kWEAP) {
				form = a_object.As<RE::TESObjectWEAP>();
			}
			const auto enchantment = form ? form->formEnchanting : nullptr;
			return enchantment && !StandInGear::Keeps(a_object.GetFormType() == RE::ENUM_FORM_ID::kARMO, FactsOf(enchantment)) ? enchantment : nullptr;
		}

		// Gives the actor one of the item built as their copy is: with the mods of theirs that are here
		// (StandInGear::Buildable), or, none, with the item's default combination. The console's additem has the engine
		// roll the item's object template for the actor's level (a stock 10mm showed up on a friend's stand-in with a
		// long barrel). Here the instance extra is made first, as the engine's own instancing makes it (the mods, then the
		// instance data they make), and the item goes in with it: a copy that comes with its instance extra keeps it, as
		// an item handed to a companion keeps its mods. An item with neither mods nor templates is given by the console
		// as before, unless a_outfit: then it goes in with the mark of that outfit (ExtraOutfitItem, the outfit's ID, as the
		// engine's ExtraDataList::SetOutfitItemExtra makes it), one of the actor's outfit's items to the engine
		// (RolledGear.h: an actor with none of them has its outfit rolled again). a_direct: never by the console (it lands
		// a moment later), always through AddInventoryItem. The stack's extra data it went in with when that stack is in the
		// actor's inventory now (a take of the item can spare it), else nullptr. A friend's stand-in's copy goes without the
		// effects that would act here (LeaveOffEffects); an NPC copy dressed as its owner's NPC (WearRolled) keeps its own, as
		// that NPC is one of this game's.
		// a_standIn: it goes on a stand-in, or into the frame copy one climbs into (FillFrameCopy).
		const RE::ExtraDataList* Give(RE::TESObjectREFR* a_actor, bool a_standIn, std::uint32_t a_item, const Protocol::ItemMods* a_mods, std::uint32_t a_outfit, bool a_direct)
		{
			const bool standIn = a_standIn;
			const auto form = RE::TESForm::GetFormByID(a_item);
			RE::TESBoundObject* object = nullptr;
			if (form && form->GetFormType() == RE::ENUM_FORM_ID::kWEAP) {
				object = form->As<RE::TESObjectWEAP>();
			} else if (form && form->GetFormType() == RE::ENUM_FORM_ID::kARMO) {
				object = form->As<RE::TESObjectARMO>();
			}
			// Built only with mods that went on (ItemCopies::BuildWith), whether or not they name a template combination.
			ItemCopies::Built built;
			if (const auto buildable = StandInGear::Buildable(a_mods, ModHere); buildable && object) {
				built = ItemCopies::BuildWith(*object, buildable->templateIndex, buildable->mods);
			}
			const auto attached = built.attached;
			if (!object || (!built.instance && object->objectTemplate.items.empty() && a_outfit == 0 && !a_direct)) {
				if (const auto record = object && standIn ? RecordEffectOf(*object) : nullptr; record && recordEffectSaid.Fresh(a_item)) {
					REX::WARN("Equipment: {:08X} '{}' given to stand-in {:08X} carries an effect of its own record ({:08X} '{}'), with no instance data on the copy: it may "
							  "run here on the stand-in",
						a_item, RE::TESFullName::GetFullName(*object), a_actor->GetFormID(), record->GetFormID(), RE::TESFullName::GetFullName(*record));
				}
				ConsoleQueue::Run(std::format("{:08X}.additem {:08X} 1", a_actor->GetFormID(), a_item));
				return nullptr;
			}
			RE::BSTSmartPointer<RE::ExtraDataList> extra{ new RE::ExtraDataList() };
			std::size_t                            effectsOff = 0;
			bool                                   shared = false;
			bool                                   hasData = false;
			if (a_outfit != 0) {
				extra->AddExtra(new RE::ExtraOutfitItem(a_outfit));  // the list owns it from here
			}
			if (StandInGear::IsPlain(a_mods) || (!built.instance && object->objectTemplate.items.empty())) {
				// Theirs is a plain piece: given as it is, not with the default combination, which may be an armored one here.
				// Or the item has no combinations at all (a raider's underwear, a hood): nothing to build.
			} else if (built.instance) {
				extra->AddExtra(built.instance.release());  // the list owns it from here
				if (const auto& data = built.data) {
					hasData = true;
					effectsOff = standIn ? LeaveOffEffects(*object, data.get(), shared) : 0;
					extra->AddExtra(new RE::ExtraInstanceData(object, data));
				} else if (standIn && noInstanceSaid.Fresh(a_item)) {
					// Built later by the engine, if at all, from the mods: with any effects they add, which this never saw.
					REX::WARN("Equipment: {:08X} '{}' given to stand-in {:08X} with {} of their mods, but the engine made no instance data for it: effects those mods add "
							  "are not left off it",
						a_item, RE::TESFullName::GetFullName(*object), a_actor->GetFormID(), attached);
				}
			} else {
				RE::BGSMod::Template::Items::CreateInstanceDataForObjectAndExtra(*object, *extra, nullptr, true);
				if (const auto made = extra->GetByType<RE::ExtraInstanceData>(); made && made->data) {
					hasData = true;
					effectsOff = standIn ? LeaveOffEffects(*object, made->data.get(), shared) : 0;
				}
			}
			if (shared && sharedListSaid.Fresh(a_item)) {
				REX::WARN("Equipment: {:08X} '{}' on stand-in {:08X}: its copy lists the base form's own effects, some of which would act here; left as they are (the "
						  "base form's list is every copy's)",
					a_item, RE::TESFullName::GetFullName(*object), a_actor->GetFormID());
			}
			if (const auto record = standIn ? RecordEffectOf(*object) : nullptr; record && recordEffectSaid.Fresh(a_item)) {
				REX::WARN("Equipment: {:08X} '{}' given to stand-in {:08X} carries an effect of its own record ({:08X} '{}'), {}: it may run here on the stand-in (only the "
						  "effects its copy's mods add are left off)",
					a_item, RE::TESFullName::GetFullName(*object), a_actor->GetFormID(), record->GetFormID(), RE::TESFullName::GetFullName(*record),
					hasData ? "with instance data" : "with no instance data on the copy");
			}
			a_actor->AddInventoryItem(object, extra, 1, nullptr, nullptr, nullptr);
			REX::INFO("Equipment: {:08X} given to {:08X} with {} ({} of {} found here){}{}", a_item, a_actor->GetFormID(), attached ? "their mods" : "its default mods", attached,
				a_mods ? a_mods->mods.size() : 0, a_outfit != 0 ? std::format(", marked as its outfit {:08X}'s", a_outfit) : std::string{},
				effectsOff ? std::format(", without {} effect(s) that would act here", effectsOff) : std::string{});
			// Looked for while this function still holds the extra data, so the address can be no other's.
			const auto list = a_actor->inventoryList;
			if (!list) {
				return nullptr;
			}
			RE::BSAutoReadLock l{ list->rwLock };
			for (auto& entry : list->data) {
				if (entry.object != object) {
					continue;
				}
				for (auto stack = entry.stackData.get(); stack; stack = stack->nextStack.get()) {
					if (stack->extra.get() == extra.get()) {
						return extra.get();
					}
				}
			}
			return nullptr;
		}

		const RE::ExtraDataList* Give(RE::Actor* a_actor, std::uint32_t a_item, const Protocol::ItemMods* a_mods, std::uint32_t a_outfit = 0, bool a_direct = false)
		{
			return Give(a_actor, Puppets::IsPuppet(a_actor), a_item, a_mods, a_outfit, a_direct);
		}

		// What a stand-in is dressed by. The console everywhere the mod runs in full. On old Fallout 4 (src/oldgame), where the
		// console and the mod's list of stand-ins are not there, the engine's own functions, each read in both games' code.
		enum class By
		{
			kConsole,
			kEngine,
		};

		void GiveCopy(RE::Actor* a_actor, std::uint32_t a_item, const Protocol::ItemMods* a_mods, By a_by)
		{
			if (a_by == By::kEngine) {
				Give(a_actor, true, a_item, a_mods, 0, true);
			} else {
				// Armor never by the console, which gives it a moment later: its place in the inventory is the owner's then,
				// and that decides between pieces that want the same biped slot (BipedTies.h).
				const auto form = RE::TESForm::GetFormByID(a_item);
				Give(a_actor, a_item, a_mods, 0, form && form->GetFormType() == RE::ENUM_FORM_ID::kARMO);
			}
		}

		void EquipCopy(RE::Actor* a_actor, std::uint32_t a_item, By a_by)
		{
			if (a_by == By::kEngine) {
				if (!EquipQuietly(a_actor, a_item, false)) {
					REX::WARN("Equipment: {:08X} did not take {:08X} on", a_actor->GetFormID(), a_item);
				}
				return;
			}
			ClickWatch::Note(ClickRates::Source::kEquip);
			ConsoleQueue::Run(std::format("{:08X}.equipitem {:08X}", a_actor->GetFormID(), a_item));
		}

		// Gives the actor its copy of one of their items as StandInGear::ChooseCopy says, and equips it, unless it wears a
		// copy that will do already. True when a gun in its hand was only taken away, its new copy to be given in a later
		// dressing (StandInGear::TakeAwayFirst).
		bool PutOn(RE::Actor* a_actor, std::uint32_t a_item, const std::vector<Protocol::ItemMods>& a_mods, bool a_wearing, By a_by = By::kConsole)
		{
			const auto theirs = StandInGear::ModsOf(a_mods, a_item);
			// Checked against the mods its copy is built with here: one of theirs this game hasn't never is on it.
			const auto buildable = StandInGear::Buildable(theirs, ModHere);
			const auto copy = StandInGear::ChooseCopy(buildable ? &*buildable : nullptr, CarriedMods(a_actor, a_item), StandInGear::IsPlain(theirs));
			if (a_wearing && copy == StandInGear::Copy::kKeep) {
				return false;
			}
			const auto id = a_actor->GetFormID();
			const auto form = RE::TESForm::GetFormByID(a_item);
			if (StandInGear::TakeAwayFirst(copy, a_wearing, form && form->GetFormType() == RE::ENUM_FORM_ID::kWEAP && !IsThrowable(form))) {
				// The same weapon taken off and put back on in one frame came out in pieces (its parts floating apart round
				// the hand): off now, every copy, and the new one given once the engine has let go of this one's 3D. Taken out
				// here and now with the engine's own RemoveItem (InventoryStacks), which unequips it, as below. This was the
				// console's unequipitem and removeitem, which land a moment after they are called: landing after the next
				// dressing had given the new copy, they took that too, and the stand-in was left without the gun. A quest's
				// copy stays.
				MainThread::Assert("Equipment::PutOn");
				const auto taken = InventoryStacks::RemoveAllBut(a_actor, [&](RE::TESBoundObject* a_object, RE::ExtraDataList* a_extra) {
					return a_object->GetFormID() != a_item || InventoryStacks::QuestItem(a_extra);
				});
				REX::INFO("Equipment: {:08X} on {:08X} carries other mods than theirs; taken away ({} stacks), its new copy given in a moment", a_item, id, taken);
				return true;
			}
			if (copy == StandInGear::Copy::kReplace) {
				// Every copy it has (equipitem would pick any of them), taken out here and now, stack by stack, with the
				// engine's own RemoveItem (InventoryStacks), as Apply empties the stand-in. This was the console's removeitem,
				// which takes the item a moment after it is called: it could take the copy given just below with it, and the
				// stand-in was left without the gun they swapped to. A quest's copy stays.
				MainThread::Assert("Equipment::PutOn");
				const auto taken = InventoryStacks::RemoveAllBut(a_actor, [&](RE::TESBoundObject* a_object, RE::ExtraDataList* a_extra) {
					return a_object->GetFormID() != a_item || InventoryStacks::QuestItem(a_extra);
				});
				REX::INFO("Equipment: {:08X} on {:08X} carries other mods than theirs; {} stacks taken out, its new copy given now", a_item, id, taken);
			}
			// Given only when missing (or carrying other mods): every gear report used to add another copy.
			if (copy != StandInGear::Copy::kKeep) {
				GiveCopy(a_actor, a_item, theirs, a_by);
			}
			EquipCopy(a_actor, a_item, a_by);
			return false;
		}
	}

	std::optional<std::vector<std::uint32_t>> ReadCarried(RE::Actor* a_actor)
	{
		const auto list = a_actor ? a_actor->inventoryList : nullptr;
		if (!list) {
			return std::nullopt;  // no inventory made yet: nothing to say of it
		}
		std::vector<std::uint32_t> items;
		{
			RE::BSAutoReadLock l{ list->rwLock };
			for (auto& item : list->data) {
				const auto object = item.object;
				if (!object || !object->Is(RE::ENUM_FORM_ID::kARMO, RE::ENUM_FORM_ID::kWEAP) || item.GetCount() == 0 || GearReport::MadeAtRuntime(object->GetFormID())) {
					continue;
				}
				bool worn = false;
				for (auto stack = item.stackData.get(); stack && !worn; stack = stack->nextStack.get()) {
					worn = stack->IsEquipped();
				}
				if (!worn) {
					items.push_back(object->GetFormID());
				}
			}
		}
		std::ranges::sort(items);
		items.erase(std::unique(items.begin(), items.end()), items.end());
		if (items.size() > Protocol::MAX_EQUIPMENT) {
			return std::nullopt;
		}
		return items;
	}

	namespace
	{
		// RolledGear::Walk's view of the game's forms: an NPC leads to its outfits, its inventory's entries and its templates;
		// an outfit to its items; a leveled list (items or NPCs) to its entries, the script-added ones too; an armor piece or
		// a weapon is a leaf.
		RolledGear::Node LookGear(std::uint32_t a_id)
		{
			RolledGear::Node node;
			const auto       form = RE::TESForm::GetFormByID(a_id);
			if (!form) {
				return node;
			}
			const auto add = [&](const RE::TESForm* a_next) {
				if (a_next) {
					node.next.push_back(a_next->GetFormID());
				}
			};
			const auto entries = [&](const RE::TESLeveledList& a_list) {
				LeveledEntries::Each(a_list.leveledLists, a_list.baseListCount, [&](const auto& a_entry) { add(a_entry.form); });
				LeveledEntries::Each(a_list.scriptAddedLists, a_list.scriptListCount, [&](const auto a_entry) {
					if (a_entry) {
						add(a_entry->form);
					}
				});
			};
			switch (form->GetFormType()) {
			case RE::ENUM_FORM_ID::kARMO:
			case RE::ENUM_FORM_ID::kWEAP:
				node.kind = RolledGear::Kind::kItem;
				break;
			case RE::ENUM_FORM_ID::kNPC_:
				if (const auto npc = form->As<RE::TESNPC>()) {
					node.kind = RolledGear::Kind::kNpc;
					add(npc->defOutfit);
					add(npc->sleepOutfit);
					static_cast<const RE::TESContainer*>(npc)->ForEachContainerObject([&](RE::ContainerObject& a_entry) {
						add(a_entry.obj);
						return true;
					});
					add(npc->baseTemplateForm);
					if (npc->templateForms) {
						for (std::size_t i = 0; i < Protocol::IDENTITY_TEMPLATES; ++i) {
							add(npc->templateForms[i]);
						}
					}
				}
				break;
			case RE::ENUM_FORM_ID::kOTFT:
				if (const auto outfit = form->As<RE::BGSOutfit>()) {
					node.kind = RolledGear::Kind::kOutfit;
					for (const auto item : outfit->outfitItems) {
						add(item);
					}
				}
				break;
			case RE::ENUM_FORM_ID::kLVLI:
				if (const auto list = form->As<RE::TESLevItem>()) {
					node.kind = RolledGear::Kind::kLeveled;
					entries(*list);
				}
				break;
			case RE::ENUM_FORM_ID::kLVLN:
				if (const auto list = form->As<RE::TESLevCharacter>()) {
					node.kind = RolledGear::Kind::kLeveled;
					entries(*list);
				}
				break;
			default:
				break;
			}
			return node;
		}

		// The outfits the engine knows the actor by (RolledGear::Outfits): its NPC's default and sleep outfits, and when its
		// NPC has no default outfit and takes its inventory from a template, the first template's along the chain that has one
		// (a leveled template is a roll this game made already: the actor's own NPC carries it).
		RolledGear::Outfits OutfitsOf(RE::Actor* a_actor)
		{
			RolledGear::Outfits out;
			const auto          base = a_actor ? a_actor->GetObjectReference() : nullptr;
			const auto          npc = base && base->GetFormType() == RE::ENUM_FORM_ID::kNPC_ ? static_cast<RE::TESNPC*>(base) : nullptr;
			if (!npc) {
				return out;
			}
			out.def = npc->defOutfit ? npc->defOutfit->GetFormID() : 0;
			out.sleep = npc->sleepOutfit ? npc->sleepOutfit->GetFormID() : 0;
			constexpr std::size_t INVENTORY_TEMPLATE = 8;  // ACTOR_BASE_DATA::TEMPLATE_USE_FLAG::kInventory's bit
			static_assert(INVENTORY_TEMPLATE < Protocol::IDENTITY_TEMPLATES);
			constexpr int         MAX_DEPTH = 8;
			const RE::TESNPC*     at = npc;
			for (int depth = 0; out.def == 0 && out.templated == 0 && at && depth < MAX_DEPTH; ++depth) {
				if (!at->actorData.templateUseFlags.all(RE::ACTOR_BASE_DATA::TEMPLATE_USE_FLAG::kInventory)) {
					break;
				}
				RE::TESForm* next = at->templateForms ? at->templateForms[INVENTORY_TEMPLATE] : nullptr;
				if (!next) {
					next = at->baseTemplateForm;
				}
				at = next ? next->As<RE::TESNPC>() : nullptr;
				if (at && at->defOutfit) {
					out.templated = at->defOutfit->GetFormID();
				}
			}
			return out;
		}

		// The outfit IDs the marks on the actor's stacks carry (ExtraOutfitItem), each once.
		std::vector<std::uint32_t> MarksOn(RE::Actor* a_actor)
		{
			std::vector<std::uint32_t> out;
			const auto                 list = a_actor ? a_actor->inventoryList : nullptr;
			if (!list) {
				return out;
			}
			RE::BSAutoReadLock l{ list->rwLock };
			for (auto& entry : list->data) {
				for (auto stack = entry.stackData.get(); stack; stack = stack->nextStack.get()) {
					const auto mark = stack->extra ? stack->extra->GetByType<RE::ExtraOutfitItem>() : nullptr;
					if (mark && mark->outfit != 0 && !std::ranges::contains(out, mark->outfit)) {
						out.push_back(mark->outfit);
					}
				}
			}
			return out;
		}

		// The ID of the outfit whose mark the actor's items carry to the engine (RolledGear::MarkOutfit), or 0.
		std::uint32_t OutfitOf(RE::Actor* a_actor)
		{
			return RolledGear::MarkOutfit(OutfitsOf(a_actor), MarksOn(a_actor));
		}

		// The outfit the stack's mark names (ExtraOutfitItem), 0 for none.
		std::uint32_t MarkOf(const RE::BGSInventoryItem::Stack& a_stack)
		{
			const auto mark = a_stack.extra ? a_stack.extra->GetByType<RE::ExtraOutfitItem>() : nullptr;
			return mark ? mark->outfit : 0;
		}

		// What the actor carries of armor and weapons, one entry an item (its stacks together). a_outfit: the outfit whose
		// mark counts as its own (Held::outfit); any other outfit's is Held::otherMark.
		std::vector<RolledGear::Held> HeldBy(RE::Actor* a_actor, std::uint32_t a_outfit)
		{
			std::vector<RolledGear::Held> out;
			const auto                    list = a_actor ? a_actor->inventoryList : nullptr;
			if (!list) {
				return out;
			}
			RE::BSAutoReadLock l{ list->rwLock };
			for (auto& entry : list->data) {
				if (!entry.object || !entry.object->Is(RE::ENUM_FORM_ID::kARMO, RE::ENUM_FORM_ID::kWEAP) || entry.GetCount() == 0) {
					continue;
				}
				const auto id = entry.object->GetFormID();
				auto       it = std::ranges::find(out, id, &RolledGear::Held::item);
				if (it == out.end()) {
					out.push_back({ .item = id, .count = 0 });
					it = std::prev(out.end());
				}
				it->count += entry.GetCount();
				const RE::BGSInventoryItem::Stack* copy = entry.stackData.get();
				bool                               worn = false;
				for (auto stack = entry.stackData.get(); stack; stack = stack->nextStack.get()) {
					if (stack->IsEquipped() && !worn) {
						copy = stack;
						worn = true;
					}
					it->quest = it->quest || InventoryStacks::QuestItem(stack->extra.get());
					const auto mark = MarkOf(*stack);
					it->outfit = it->outfit || (mark != 0 && mark == a_outfit);
					it->otherMark = it->otherMark || (mark != 0 && mark != a_outfit);
				}
				if (!it->mods || worn) {
					const auto instance = copy ? InstanceOf(*copy) : nullptr;
					it->mods = instance ? ModsOn(*instance) : std::vector<Protocol::ItemMod>{};
				}
				it->worn = it->worn || worn;
			}
			return out;
		}

		// How many of a_item the actor holds.
		std::uint32_t CountOf(RE::Actor* a_actor, std::uint32_t a_item)
		{
			const auto list = a_actor ? a_actor->inventoryList : nullptr;
			if (!list) {
				return 0;
			}
			RE::BSAutoReadLock l{ list->rwLock };
			std::uint32_t      count = 0;
			for (auto& entry : list->data) {
				if (entry.object && entry.object->GetFormID() == a_item) {
					count += entry.GetCount();
				}
			}
			return count;
		}

		std::string ListOf(const std::vector<std::uint32_t>& a_items)
		{
			std::string out;
			for (const auto item : a_items) {
				out += std::format("{}{:08X}", out.empty() ? "" : ",", item);
			}
			return out.empty() ? "-" : out;
		}

		// ", took N of X" for each throwable it held more of than the owner's NPC (RolledGear::Plan::trim), else nothing.
		std::string TrimsOf(const RolledGear::Plan& a_plan)
		{
			std::string out;
			for (const auto& trim : a_plan.trim) {
				out += std::format(", took {} of {:08X}", trim.count, trim.item);
			}
			return out;
		}

		std::uint32_t rolledSaid = 0;  // dressings logged this run
		constexpr std::uint32_t ROLLED_SAID_MAX = 64;

		// The items a copy's own leveled sources can give (RolledGear::Walk), by our reference, kept while its NPC is the same:
		// the walk looks at a few hundred forms, and a dressed copy is looked at again every few seconds (RolledCheck).
		struct Reached
		{
			std::uint32_t     npc = 0;
			RolledGear::Reach reach;
		};
		std::unordered_map<std::uint32_t, Reached> reached;
		constexpr std::size_t                      REACHED_MAX = 512;

		void ClearReached()
		{
			reached.clear();
		}

		// What the dressings put on each copy a moment ago (RolledGear::Landing): a queued equip lands later, and the next
		// dressing (a gun's new copy 300 ms on) would put it on again.
		RolledGear::Landing landing;

		void ClearLanding()
		{
			landing.Clear();
		}

		RolledGear::Owner OwnerOf(const Protocol::NpcEquipment& a_report)
		{
			return { a_report.items, a_report.carried, a_report.mods, a_report.counts };
		}

		// Some of the item out, a_count at most, its quest stacks kept, with the engine's own RemoveItem. How many went.
		std::uint32_t TakeSome(RE::Actor* a_actor, std::uint32_t a_item, std::uint32_t a_count)
		{
			std::uint32_t taken = 0;
			for (int i = 0; i < InventoryStacks::MAX_STACKS && taken < a_count; ++i) {
				auto found = InventoryStacks::FindStack(a_actor, [&](RE::TESBoundObject* a_object, RE::ExtraDataList* a_extra) {
					return a_object->GetFormID() == a_item && !InventoryStacks::QuestItem(a_extra);
				});
				if (!found || found->count <= 0) {
					break;
				}
				found->count = static_cast<std::int32_t>((std::min)(static_cast<std::uint32_t>(found->count), a_count - taken));
				InventoryStacks::RemoveStack(a_actor, *found);
				taken += static_cast<std::uint32_t>(found->count);
			}
			return taken;
		}

		// A copy of the reach (the cache may be cleared by the next walk).
		RolledGear::Reach ReachOf(RE::Actor* a_actor)
		{
			const auto id = a_actor->GetFormID();
			const auto base = a_actor->GetObjectReference();
			const auto npc = base ? base->GetFormID() : 0;
			if (const auto it = reached.find(id); it != reached.end() && it->second.npc == npc) {
				return it->second.reach;
			}
			// What its own game could have rolled for it: its own NPC (a leveled one's is the roll its game made), and for a
			// leveled one the NPC it was placed as and the roll's templates.
			std::vector<RolledGear::Root> roots;
			const auto                    leveled = a_actor->extraList ? a_actor->extraList->GetByType<RE::ExtraLeveledCreature>() : nullptr;
			if (npc != 0) {
				roots.push_back({ npc, leveled != nullptr });
			}
			if (leveled) {
				if (leveled->originalBase) {
					roots.push_back({ leveled->originalBase->GetFormID(), false });
				}
				for (const auto slot : leveled->templates) {
					if (slot) {
						roots.push_back({ slot->GetFormID(), true });
					}
				}
			}
			if (reached.size() >= REACHED_MAX) {
				reached.clear();  // copies come and go; the next look walks again
			}
			auto reach = RolledGear::Walk(roots, LookGear);
			reached[id] = { npc, reach };
			return reach;
		}

		// A dressing planned: what the copy holds, and what to do (RolledGear::Make).
		struct Planned
		{
			std::vector<RolledGear::Held> held;
			RolledGear::Plan              plan;
			RolledGear::Unexplained       odd;  // what still differs with no rule to say why (RolledGear::Unexplain), for `gear`
		};

		// The dressing that makes a_actor match a_report (RolledGear::Make), from what it carries now. a_outfit: the outfit
		// whose mark its items carry (OutfitOf). In a power armor frame only what goes in its hands is dressed
		// (GearPlan::InHands): its armor is left as it is, and dressed once it is out (CheckRolled looks again).
		Planned PlanRolled(RE::Actor* a_actor, const Protocol::NpcEquipment& a_report, const std::vector<std::uint32_t>& a_given, const RolledGear::Reach& a_reach,
			std::uint32_t a_outfit)
		{
			const bool inFrame = InPowerArmor(a_actor);
			const auto owner = OwnerOf(a_report);
			Planned    out{ HeldBy(a_actor, a_outfit), {}, {} };
			for (auto& item : out.held) {
				item.given = std::ranges::contains(a_given, item.item);
				// A grenade, mine or molotov of its own lists: the gear an NPC spends (RolledGear::Held::spent).
				item.spent = a_reach.Has(item.item) && IsThrowable(RE::TESForm::GetFormByID(item.item));
			}
			// What a dressing put on a moment ago reads as on (a queued equip lands later): not put on twice.
			landing.Apply(a_actor->GetFormID(), out.held, RolledGear::Landing::Clock::now());
			const auto wearable = [inFrame](std::uint32_t a_item) {
				const auto form = RE::TESForm::GetFormByID(a_item);
				return form && form->Is(RE::ENUM_FORM_ID::kARMO, RE::ENUM_FORM_ID::kWEAP) && !GearReport::MadeAtRuntime(a_item) && !IsPowerArmorPiece(form) && !IsFrameItem(form) &&
				       (!inFrame || GearPlan::InHands(SlotsOf(a_item)));
			};
			// What an earlier dressing gave it, or found it holding of the owner's, is its own from then on (a_given,
			// RolledGear::Rollable, RolledGear::Matched): left as it is, never given again.
			const auto rolled = [&](std::uint32_t a_item) { return RolledGear::Rollable(a_reach, a_given, a_item); };
			// An armor piece may carry its outfit's mark (an outfit holds armor and leveled lists of armor), when it has an outfit.
			const auto outfitPiece = [&](std::uint32_t a_item) {
				const auto form = a_outfit != 0 ? RE::TESForm::GetFormByID(a_item) : nullptr;
				return form && form->GetFormType() == RE::ENUM_FORM_ID::kARMO;
			};
			out.plan = RolledGear::Make(owner, out.held, rolled, wearable, SlotsOf, InHand, ModHere, outfitPiece);
			out.odd = RolledGear::Unexplain(owner, out.held, rolled, [&](std::uint32_t a_item) { return a_reach.Has(a_item); }, wearable, SlotsOf);
			return out;
		}

		// In a power armor frame too, in its hands (PlanRolled): a copy left alone there kept its own roll's gun for good, as
		// its owner's NPC got in a frame before our copy's dressing, or our game placed it in one (specs/tla NpcGear).
		bool MayDressRolled(RE::Actor* a_actor, const Protocol::NpcEquipment& a_report)
		{
			return a_actor && a_report.rolledRead && !a_actor->IsDead(false);
		}

		// Out there and then, every stack of a_item but a quest's (and a_spare, the stack this dressing just gave of it), with
		// the engine's own RemoveItem (InventoryStacks), which unequips it: the console's removeitem lands a moment later. How
		// many stacks went.
		std::uint32_t TakeAll(RE::Actor* a_actor, std::uint32_t a_item, const RE::ExtraDataList* a_spare)
		{
			return InventoryStacks::RemoveAllBut(a_actor, [&](RE::TESBoundObject* a_object, RE::ExtraDataList* a_extra) {
				return a_object->GetFormID() != a_item || InventoryStacks::QuestItem(a_extra) || (a_spare && a_extra == a_spare);
			});
		}
	}

	namespace
	{
		// CompanionGear::Make for our copy as it is now: what it wears, carries and may be lent here.
		CompanionGear::Plan CompanionPlan(RE::Actor* a_actor, const CompanionGear::Loan& a_loan, const std::vector<std::uint32_t>& a_items, bool a_whole)
		{
			const auto has = [&](std::uint32_t a_item) { return Has(a_actor, a_item); };
			const auto lendable = [](std::uint32_t a_item) {
				const auto form = RE::TESForm::GetFormByID(a_item);
				return form && (form->GetFormType() == RE::ENUM_FORM_ID::kARMO || form->GetFormType() == RE::ENUM_FORM_ID::kWEAP) && !IsThrowable(form) && !IsPowerArmorPiece(form);
			};
			const auto known = [](std::uint32_t a_item) { return RE::TESForm::GetFormByID(a_item) != nullptr; };
			return CompanionGear::Make(a_loan, Read(a_actor), a_items, a_whole, InPowerArmor(a_actor), has, lendable, known, SlotsOf);
		}
	}

	std::optional<std::string> CompanionMatch(RE::Actor* a_actor, const CompanionGear::Loan* a_loan, const std::vector<std::uint32_t>& a_items, bool a_whole)
	{
		if (!a_actor) {
			return std::string("no copy");
		}
		const CompanionGear::Loan none{ .copy = a_actor->GetFormID() };
		const auto&               loan = a_loan && a_loan->copy == a_actor->GetFormID() ? *a_loan : none;
		const auto                plan = CompanionPlan(a_actor, loan, a_items, a_whole);
		const auto                worn = Read(a_actor);
		std::vector<std::uint32_t> off;  // the owner's that it carries and doesn't wear
		for (const auto item : a_items) {
			const auto slots = SlotsOf(item);
			if (CompanionGear::Dressing(slots) && !std::ranges::contains(loan.taken, item) && Has(a_actor, item) && !std::ranges::contains(worn, item) && !(InPowerArmor(a_actor) && !GearPlan::InHands(slots))) {
				off.push_back(item);
			}
		}
		if (!plan.Changes() && off.empty()) {
			return std::nullopt;
		}
		const auto list = [](const std::vector<std::uint32_t>& a_list) {
			std::string out;
			for (const auto item : a_list) {
				out += std::format("{}{:08X}", out.empty() ? "" : ",", item);
			}
			return out.empty() ? std::string("-") : out;
		};
		return std::format("lend {}, give back {}, put away {}, not worn {}", list(plan.lend), list(plan.giveBack), list(plan.putAway), list(off));
	}

	Lent LendCompanionGear(RE::Actor* a_actor, CompanionGear::Loan& a_loan, const std::vector<std::uint32_t>& a_items, bool a_whole, const std::vector<Protocol::ItemMods>& a_mods)
	{
		Lent out;
		if (!a_actor || !MayChange(a_actor, OwnGear::Change::kDressCopy) || !ReadyForItems(a_actor, "LendCompanionGear")) {
			return out;
		}
		out.ready = true;
		if (a_loan.copy != a_actor->GetFormID()) {
			a_loan = { .copy = a_actor->GetFormID(), .taken = std::move(a_loan.taken) };  // another copy, so nothing of ours is on it
		}
		const auto plan = CompanionPlan(a_actor, a_loan, a_items, a_whole);
		// The whole dressing is one item work, marked once at its end and only when it did something (ItemWorkDone): a second
		// item work in the same frame waits ItemWork::QUIET, and a pass that marks with nothing done holds the next one back.
		// Given back first. A lent item the friend's companion stopped wearing is out before anything else goes on (RemoveItem
		// unequips it, InventoryStacks).
		for (const auto item : plan.giveBack) {
			out.givenBack += TakeSome(a_actor, item, 1);
		}
		// Lent there and then (a_direct, AddInventoryItem, never the console's additem a moment later), built with the friend's
		// mods (Give), so the equips below find it in its inventory.
		std::vector<std::uint32_t> lent;
		for (const auto item : plan.lend) {
			Give(a_actor, item, StandInGear::ModsOf(a_mods, item), 0, true);
			if (Has(a_actor, item)) {
				lent.push_back(item);
			}
		}
		const auto putAwayBefore = a_loan.putAway.size();
		CompanionGear::Record(a_loan, plan, lent);
		out.lent = static_cast<std::uint32_t>(lent.size());
		const auto has = [&](std::uint32_t a_item) {
			const auto form = RE::TESForm::GetFormByID(a_item);
			return form && form->Is(RE::ENUM_FORM_ID::kARMO, RE::ENUM_FORM_ID::kWEAP) && Has(a_actor, a_item);
		};
		const bool inFrame = InPowerArmor(a_actor);
		// What is in the way taken off, kept in its pockets (its own, in this game's saves), but only once what goes on in its
		// place is held (ToTakeOff), so a give that failed never leaves it bare. GearPlan::Equip puts nothing over a piece of
		// its own, so this comes before the equips.
		const auto off = CompanionGear::ToTakeOff(plan, a_items, inFrame, has, SlotsOf);
		auto       worn = Read(a_actor);
		for (const auto item : off) {
			++(UnequipOnCopy(a_actor, item) ? quietEquips : loudEquips);
			std::erase(worn, item);  // planned on what we did, not on a read the engine may not have caught up with
		}
		out.putAway = static_cast<std::uint32_t>(off.size());
		// The owner's items put on, as Wear does (GearPlan::Equip), without the engine's sound where it takes it (EquipOnCopy).
		const auto piece = [](std::uint32_t a_item) { return IsPowerArmorPiece(RE::TESForm::GetFormByID(a_item)); };
		const auto equip = GearPlan::Equip(worn, a_items, inFrame, has, piece, SlotsOf);
		for (const auto item : equip) {
			++(EquipOnCopy(a_actor, item) ? quietEquips : loudEquips);
		}
		CompanionGear::RecordPutOn(a_loan, equip);
		out.equipped = static_cast<std::uint32_t>(equip.size());
		// A replayed throw's grenade, as Wear holds it.
		const bool threw = !inFrame && HoldThrowable(a_actor, a_items);
		if (out.givenBack != 0 || !lent.empty() || !equip.empty() || !off.empty() || threw) {
			ItemWorkDone(a_actor);
		}
		if (CompanionGear::Tells(plan, putAwayBefore, a_loan.putAway.size())) {
			REX::INFO("Equipment: {:08X}, a friend's companion or the host's settler, lent {} of their companion's items ({} not taken), {} given back, {} taken from it (never lent again), {} put on, "
					  "{} of its own taken off ({} in the way, the rest kept on till what replaces it is held), and on loan now are {} lent and {} put away",
				a_actor->GetFormID(), out.lent, plan.lend.size() - lent.size(), out.givenBack, plan.lost.size(), out.equipped, out.putAway, plan.putAway.size(), a_loan.lent.size(),
				a_loan.putAway.size());
		}
		return out;
	}

	std::uint32_t GiveBackCompanionGear(RE::Actor* a_actor, CompanionGear::Loan& a_loan)
	{
		if (!a_actor || a_loan.Empty() || a_loan.copy != a_actor->GetFormID()) {
			return 0;
		}
		const WorkMark done{ a_actor };
		const auto     back = CompanionGear::GiveBack(a_loan, Read(a_actor), [&](std::uint32_t a_item) { return Has(a_actor, a_item); });
		std::uint32_t  out = 0;
		for (const auto item : back.takeOut) {
			out += TakeSome(a_actor, item, 1);
		}
		for (const auto item : back.putOn) {
			++(EquipOnCopy(a_actor, item) ? quietEquips : loudEquips);
		}
		REX::INFO("Equipment: {:08X}, a friend's companion or the host's settler, gave back {} of {} lent items ({} taken from it, never lent again) and put {} of its own on again", a_actor->GetFormID(), out, back.takeOut.size(), back.taken.size(),
			back.putOn.size());
		CompanionGear::Returned(a_loan, back);
		return out;
	}

	Rolled WearRolled(RE::Actor* a_actor, const Protocol::NpcEquipment& a_report, std::vector<std::uint32_t>& a_given)
	{
		Rolled out;
		if (!MayDressRolled(a_actor, a_report) || !MayChange(a_actor, OwnGear::Change::kDressCopy) || !ReadyForItems(a_actor, "WearRolled")) {
			return out;
		}
		MainThread::Assert("Equipment::WearRolled");
		out.ready = true;
		const WorkMark done{ a_actor };
		const auto     id = a_actor->GetFormID();
		const auto     outfit = OutfitOf(a_actor);
		const auto     reach = ReachOf(a_actor);
		out.cut = reach.cut;
		const auto planned = PlanRolled(a_actor, a_report, a_given, reach, outfit);
		const auto& held = planned.held;
		const auto& plan = planned.plan;
		out.changed = plan.Changes();
		out.later = plan.later;

		// Gives first, the marked ones first (RolledGear::Order): the copy is never without one of its outfit's items in
		// between, or the engine could roll the outfit again. A swapped item goes in through the engine's AddInventoryItem,
		// so its take can spare the stack just given.
		std::unordered_map<std::uint32_t, const RE::ExtraDataList*> fresh;
		// Always through AddInventoryItem (a_direct): the console's additem lands a moment later, after the equip below has
		// looked for the item.
		const auto give = [&](std::uint32_t a_item, bool a_marked) {
			if (const auto stack = Give(a_actor, a_item, StandInGear::ModsOf(a_report.mods, a_item), a_marked ? outfit : 0, true)) {
				fresh[a_item] = stack;
			}
		};
		const auto now = RolledGear::Landing::Clock::now();
		for (const auto& move : RolledGear::Order(plan)) {
			switch (move.kind) {
			case RolledGear::Move::Kind::kGive:
				give(move.item, move.marked);
				if (!std::ranges::contains(a_given, move.item)) {
					a_given.push_back(move.item);
				}
				++out.given;
				break;
			case RolledGear::Move::Kind::kTake:
				{
					if (move.count != 0) {
						// More of a throwable than the owner's NPC holds (RolledGear::Plan::trim).
						out.taken += TakeSome(a_actor, move.item, move.count) != 0 ? 1 : 0;
						break;
					}
					// Off first, without the engine's sound (RemoveItem takes a worn one off as it goes, as the engine does).
					if (!move.spare) {
						UnequipQuietly(a_actor, move.item);
					}
					const auto spare = move.spare ? fresh.find(move.item) : fresh.end();
					const auto taken = TakeAll(a_actor, move.item, spare != fresh.end() ? spare->second : nullptr);
					out.taken += taken != 0 ? 1 : 0;
					// The engine may have merged the new stack into another or copied its extra data: then the take went with
					// it, and it is given again (unmarked moments are the lesser harm than a copy without the owner's piece).
					if (const auto left = move.spare ? CountOf(a_actor, move.item) : 0; move.spare && left == 0) {
						REX::WARN("Equipment: {:08X}'s new {:08X} went with its old one; given again", id, move.item);
						Give(a_actor, move.item, StandInGear::ModsOf(a_report.mods, move.item), std::ranges::contains(plan.outfit, move.item) ? outfit : 0, true);
					} else if (left > 1) {
						// The new stack merged into an old one (the spared stack held both): the copy holds two.
						REX::WARN("Equipment: {:08X} holds {} of {:08X} after its swap; its new one may have merged into an old stack", id, left, move.item);
					}
					break;
				}
			case RolledGear::Move::Kind::kUnequip:
				++(UnequipOnCopy(a_actor, move.item) ? quietEquips : loudEquips);
				++out.unequipped;
				break;
			case RolledGear::Move::Kind::kEquip:
				// Without the engine's sound (EquipOnCopy), and read as on by the next dressing until it lands.
				++(EquipOnCopy(a_actor, move.item) ? quietEquips : loudEquips);
				landing.Note(id, move.item, now);
				++out.equipped;
				break;
			}
		}
		if (!InPowerArmor(a_actor)) {
			HoldThrowable(a_actor, a_report.items);  // as Wear: not in a frame
		}
		// What it holds of the owner's now is its own from here on (RolledGear::Matched): a pickpocket's take of it is never given back.
		for (const auto item : RolledGear::Matched(OwnerOf(a_report), held, plan)) {
			if (!std::ranges::contains(a_given, item)) {
				a_given.push_back(item);
			}
		}
		if (out.changed && rolledSaid < ROLLED_SAID_MAX) {
			++rolledSaid;
			REX::INFO("Equipment: {:08X} dressed as its owner's game rolled it (player {}): took {}, gave {} ({} of them as its outfit {:08X}'s), took off {}, put on {}{}{} (its own lists "
					  "give {} items{})",
				id, a_report.playerId, ListOf(plan.take), ListOf(plan.give), ListOf(plan.outfit), outfit, ListOf(plan.unequip), ListOf(plan.equip),
				TrimsOf(plan), plan.later ? ", its gun's new copy given in a moment" : "", reach.items.size(), reach.cut ? ", the walk cut short" : "");
		}
		return out;
	}

	std::optional<std::uint32_t> TakeRolledLeftovers(RE::Actor* a_actor, const Protocol::NpcEquipment& a_report, const std::vector<std::uint32_t>& a_given)
	{
		if (!MayDressRolled(a_actor, a_report) || !MayChange(a_actor, OwnGear::Change::kDressCopy) || !ReadyForItems(a_actor, "TakeRolledLeftovers")) {
			return std::nullopt;
		}
		MainThread::Assert("Equipment::TakeRolledLeftovers");
		const WorkMark done{ a_actor };
		const auto     outfit = OutfitOf(a_actor);
		const auto planned = PlanRolled(a_actor, a_report, a_given, ReachOf(a_actor), outfit);
		const auto& held = planned.held;
		const auto& plan = planned.plan;
		const auto    left = RolledGear::Leftovers(plan, OwnerOf(a_report), held);
		std::uint32_t taken = 0;
		for (const auto item : left.take) {
			UnequipQuietly(a_actor, item);
			taken += TakeAll(a_actor, item, nullptr) != 0 ? 1 : 0;
		}
		for (const auto& trim : left.trim) {
			taken += TakeSome(a_actor, trim.item, trim.count) != 0 ? 1 : 0;
		}
		REX::INFO("Equipment: {:08X} given up on: took what its owner's has none of ({}), kept the rest as it is", a_actor->GetFormID(), ListOf(left.take));
		return taken;
	}

	std::optional<std::string> RolledCheck(RE::Actor* a_actor, const Protocol::NpcEquipment& a_report, const std::vector<std::uint32_t>& a_given)
	{
		if (!MayDressRolled(a_actor, a_report) || !a_actor->Get3D()) {
			return std::nullopt;
		}
		const auto planned = PlanRolled(a_actor, a_report, a_given, ReachOf(a_actor), OutfitOf(a_actor));
		const auto& plan = planned.plan;
		if (plan.Empty()) {
			return std::nullopt;
		}
		return std::format("it would take {}, give {}, take off {}, put on {}", ListOf(plan.take), ListOf(plan.give), ListOf(plan.unequip), ListOf(plan.equip));
	}

	std::optional<std::string> RolledMatch(RE::Actor* a_actor, const Protocol::NpcEquipment& a_report, const std::vector<std::uint32_t>& a_given)
	{
		if (!MayDressRolled(a_actor, a_report) || !a_actor->Get3D()) {
			return std::nullopt;
		}
		const auto planned = PlanRolled(a_actor, a_report, a_given, ReachOf(a_actor), OutfitOf(a_actor));
		const auto& plan = planned.plan;
		if (!plan.Empty()) {
			return std::format("it would take {}, give {}, take off {}, put on {}", ListOf(plan.take), ListOf(plan.give), ListOf(plan.unequip), ListOf(plan.equip));
		}
		if (!planned.odd.Empty()) {
			return std::format("it lacks {} and wears {} of its own, and a dressing would change nothing", ListOf(planned.odd.lacks), ListOf(planned.odd.extra));
		}
		return std::nullopt;
	}

	std::vector<std::uint32_t> RolledUnrolled(RE::Actor* a_actor, const Protocol::NpcEquipment& a_report)
	{
		if (!a_actor || !a_report.rolledRead) {
			return {};
		}
		const auto reach = ReachOf(a_actor);
		return RolledGear::Unrolled(OwnerOf(a_report), HeldBy(a_actor, OutfitOf(a_actor)), [&](std::uint32_t a_item) { return reach.Has(a_item); });
	}

	std::pair<std::uint32_t, std::uint32_t> DressingEquips()
	{
		return { quietEquips, loudEquips };
	}

	std::vector<Protocol::ItemCount> ReadCounts(RE::Actor* a_actor)
	{
		std::vector<Protocol::ItemCount> out;
		const auto                       list = a_actor ? a_actor->inventoryList : nullptr;
		if (!list) {
			return out;
		}
		{
			RE::BSAutoReadLock l{ list->rwLock };
			for (auto& entry : list->data) {
				const auto object = entry.object;
				if (!object || !IsThrowable(object) || entry.GetCount() == 0 || GearReport::MadeAtRuntime(object->GetFormID())) {
					continue;
				}
				const auto id = object->GetFormID();
				auto       it = std::ranges::find(out, id, &Protocol::ItemCount::item);
				if (it == out.end()) {
					out.push_back({ id, 0 });
					it = std::prev(out.end());
				}
				it->count = static_cast<std::uint16_t>((std::min)(static_cast<std::uint32_t>(it->count) + entry.GetCount(), std::uint32_t{ 0xFFFF }));
			}
		}
		std::ranges::sort(out, {}, &Protocol::ItemCount::item);
		if (out.size() > Protocol::MAX_EQUIPMENT) {
			out.resize(Protocol::MAX_EQUIPMENT);
		}
		return out;
	}

	std::vector<std::uint32_t> ReadOutfitMarked(RE::Actor* a_actor)
	{
		std::vector<std::uint32_t> out;
		const auto                 outfit = OutfitOf(a_actor);
		const auto                 list = a_actor ? a_actor->inventoryList : nullptr;
		if (!list || outfit == 0) {
			return out;
		}
		{
			RE::BSAutoReadLock l{ list->rwLock };
			for (auto& entry : list->data) {
				if (!entry.object || entry.GetCount() == 0) {
					continue;
				}
				for (auto stack = entry.stackData.get(); stack; stack = stack->nextStack.get()) {
					if (MarkOf(*stack) == outfit) {
						out.push_back(entry.object->GetFormID());
						break;
					}
				}
			}
		}
		std::ranges::sort(out);
		out.erase(std::unique(out.begin(), out.end()), out.end());
		return out;
	}

	std::uint32_t OutfitId(RE::Actor* a_actor)
	{
		return OutfitOf(a_actor);
	}

	std::string WornEffects(RE::Actor* a_actor)
	{
		std::string out;
		const auto list = a_actor ? a_actor->inventoryList : nullptr;
		if (!list) {
			return out;
		}
		{
			RE::BSAutoReadLock l{ list->rwLock };
			for (auto& item : list->data) {
				if (!item.object || !item.object->Is(RE::ENUM_FORM_ID::kARMO, RE::ENUM_FORM_ID::kWEAP)) {
					continue;
				}
				for (auto stack = item.stackData.get(); stack; stack = stack->nextStack.get()) {
					if (!stack->IsEquipped()) {
						continue;
					}
					const auto extra = stack->extra ? stack->extra->GetByType<RE::ExtraInstanceData>() : nullptr;
					const auto lists = ListsOf(*item.object, extra ? extra->data.get() : nullptr);
					std::string count = "-";  // no instance data on the copy
					if (lists.copy) {
						count = std::to_string(*lists.copy ? (*lists.copy)->size() : 0);
					}
					const RE::TESEnchantableForm* form = item.object->GetFormType() == RE::ENUM_FORM_ID::kARMO ? static_cast<const RE::TESEnchantableForm*>(item.object->As<RE::TESObjectARMO>()) :
					                                                                                              static_cast<const RE::TESEnchantableForm*>(item.object->As<RE::TESObjectWEAP>());
					const auto record = form ? form->formEnchanting : nullptr;
					out += std::format("{}{:08X}:{}{}", out.empty() ? "" : ",", item.object->GetFormID(), count, record ? std::format("+rec{:08X}", record->GetFormID()) : std::string{});
					break;
				}
			}
		}
		// What the engine runs on the actor from an item it wears (an active effect whose source is armor or a gun):
		// enchantment@item, whatever list it came from.
		std::string active;
		const auto effects = static_cast<RE::MagicTarget*>(a_actor)->GetActiveEffectList();
		if (effects) {
			for (const auto& effect : effects->data) {
				const auto e = effect.get();
				if (!e || !e->source || !e->source->Is(RE::ENUM_FORM_ID::kARMO, RE::ENUM_FORM_ID::kWEAP) || e->flags.any(RE::ActiveEffect::Flags::kDispelled)) {
					continue;
				}
				active += std::format("{}{:08X}@{:08X}", active.empty() ? "" : ",", e->spell ? e->spell->GetFormID() : 0, e->source->GetFormID());
			}
		}
		return out + " fromItems=" + active;
	}

	namespace
	{
		// The stacks of an item in a reference's inventory, numbered as RemoveItem takes them, with what tells ours on a rack's
		// copy from what was there before.
		std::vector<RackGearShare::Stack> RackStacksOf(RE::TESObjectREFR* a_ref, std::uint32_t a_item)
		{
			std::vector<RackGearShare::Stack> out;
			const auto                        list = a_ref ? a_ref->inventoryList : nullptr;
			if (!list) {
				return out;
			}
			RE::BSAutoReadLock l{ list->rwLock };
			for (auto& entry : list->data) {
				if (!entry.object || entry.object->GetFormID() != a_item) {
					continue;
				}
				for (auto stack = entry.stackData.get(); stack; stack = stack->nextStack.get()) {
					RackGearShare::Stack info{ .count = stack->count };
					if (const auto instance = InstanceOf(*stack); instance && instance->values) {
						for (const auto& data : instance->GetIndexData()) {
							if (!data.disabled && data.objectID != 0) {
								info.mods.push_back(data.objectID);
							}
						}
						std::ranges::sort(info.mods);
					}
					const auto text = stack->extra ? stack->extra->GetByType<RE::ExtraTextDisplayData>() : nullptr;
					info.marked = stack->IsEquipped() || InventoryStacks::QuestItem(stack->extra.get()) || (text && !text->displayName.empty()) ||
					              (stack->extra && stack->extra->HasType(RE::EXTRA_DATA_TYPE::kFavorite));
					out.push_back(std::move(info));
				}
				break;  // one entry per base
			}
			return out;
		}
	}

	std::optional<Protocol::RackGear> ReadRack(RE::Actor* a_rack)
	{
		if (!a_rack || !a_rack->inventoryList) {
			return std::nullopt;
		}
		Protocol::RackGear gear{ .refId = a_rack->GetFormID() };
		for (const auto item : Read(a_rack)) {
			const auto form = RE::TESForm::GetFormByID(item);
			if (form && form->Is(RE::ENUM_FORM_ID::kARMO) && !GearReport::MadeAtRuntime(item) && !IsFrameItem(form) && !IsPowerArmorPiece(form)) {
				gear.items.push_back(item);
			}
		}
		gear.mods = ReadMods(a_rack);
		return RackGearShare::Tidy(std::move(gear));
	}

	std::uint32_t DressRack(RE::Actor* a_copy, const Protocol::RackGear& a_gear, std::vector<RackGearShare::Given>& a_given)
	{
		if (!a_copy || !MayChange(a_copy, OwnGear::Change::kDressRack)) {
			return 0;
		}
		MainThread::Assert("Equipment::DressRack");
		const WorkMark done{ a_copy };
		std::uint32_t  on = 0;
		for (const auto item : a_gear.items) {
			const auto form = RE::TESForm::GetFormByID(item);
			if (!form || !form->Is(RE::ENUM_FORM_ID::kARMO) || IsFrameItem(form) || IsPowerArmorPiece(form)) {
				continue;  // not in this game, or nothing a rack wears
			}
			a_given.push_back({ item, 1, {} });  // noted first: whatever goes wrong below, it is known to be ours
			Give(a_copy, true, item, StandInGear::ModsOf(a_gear.mods, item), 0, true);
			const auto stacks = RackStacksOf(a_copy, item);
			if (stacks.empty()) {
				a_given.pop_back();
				continue;
			}
			a_given.back().mods = stacks.front().mods;  // the copy was empty: that stack is this one
			on += EquipQuietly(a_copy, item) ? 1 : 0;
		}
		// Shown as the container menu shows it when a player dresses a rack (the last thing its equip does, +103F560, ID
		// 2248618): the model brought up to what is worn.
		if (const auto process = a_copy->currentProcess; on != 0 && process && a_copy->Get3D()) {
			static REL::Relocation<void (*)(RE::AIProcess*, RE::Actor*, bool)> update3d{ UPDATE_3D_MODEL };
			update3d(process, a_copy, true);
		}
		return on;
	}

	RackGearShare::Taking TakeBackRackGear(RE::TESObjectREFR* a_holder, const std::vector<RackGearShare::Given>& a_given, std::uint32_t a_item, std::int32_t a_count)
	{
		auto       taking = RackGearShare::Judge(a_given, a_item, a_count, RackStacksOf(a_holder, a_item));
		const auto object = RE::TESForm::GetFormByID<RE::TESBoundObject>(a_item);
		if (taking.what != RackGearShare::Take::kTake) {
			return taking;
		}
		if (!object || !MayChange(a_holder, OwnGear::Change::kRackCopy)) {
			return { RackGearShare::Take::kUnsure };
		}
		InventoryStacks::RemoveStack(a_holder, { .object = object, .stack = taking.stack, .count = taking.count });
		return taking;
	}

	bool ReturnFromRack(RE::Actor* a_copy, RE::TESObjectREFR* a_to, const std::vector<RackGearShare::Given>& a_given, std::uint32_t a_item, std::int32_t a_count)
	{
		const auto object = RE::TESForm::GetFormByID<RE::TESBoundObject>(a_item);
		if (!a_copy || !a_to || !object || a_count <= 0) {
			return false;
		}
		const auto stack = RackGearShare::JudgeReturn(a_given, a_item, a_count, RackStacksOf(a_copy, a_item));
		if (!stack) {
			return false;
		}
		InventoryStacks::RemoveStack(a_copy, { .object = object, .stack = *stack, .count = a_count }, a_to);
		return true;
	}

	bool BipedHolds(RE::Actor* a_actor, const std::vector<std::uint32_t>& a_items)
	{
		const auto biped = a_actor ? a_actor->biped.get() : nullptr;
		if (!biped) {
			return false;
		}
		for (const auto item : a_items) {
			const auto form = RE::TESForm::GetFormByID(item);
			if (!form || form->GetFormType() != RE::ENUM_FORM_ID::kARMO) {
				continue;
			}
			const bool held = std::ranges::any_of(biped->object, [&](const RE::BIPOBJECT& a_slot) { return a_slot.parent.object == form && a_slot.part != nullptr; });
			if (!held) {
				return false;
			}
		}
		return true;
	}

	namespace
	{
		// The addon index an armor's instance data names, or its record's own (+4629D0, ID 2198529, is given the same).
		std::uint16_t AddonIndexOf(const RE::TESObjectARMO& a_armor, const RE::TBO_InstanceData* a_data)
		{
			return a_data ? static_cast<const RE::TESObjectARMO::InstanceData*>(a_data)->index : a_armor.armorData.index;
		}

		// Whether an addon is made for a race, its own or one whose armor it wears (+45EF70, ID 2198456).
		bool FitsRace(const RE::TESObjectARMA& a_addon, const RE::TESRace* a_race)
		{
			for (auto race = a_race; race; race = race->armorParentRace) {
				if (a_addon.formRace == race) {
					return true;
				}
				for (const RE::TESRace* other : a_addon.additionalRaces) {
					if (other == race) {
						return true;
					}
				}
			}
			return false;
		}

		// An armor as the actor would draw it, with the addon index its copy names.
		BipedTies::Piece PieceOf(const RE::Actor& a_actor, const RE::TESObjectARMO& a_armor, std::uint16_t a_index)
		{
			const auto       npc = a_actor.GetNPC();
			const auto       sex = npc && npc->IsFemale() ? 1 : 0;
			BipedTies::Piece piece{ a_armor.GetFormID(), a_armor.bipedModelData.bipedObjectSlots, {} };

			std::vector<const RE::TESObjectARMA*> fitting;
			std::vector<std::uint16_t>            indexes;
			for (const auto& model : a_armor.modelArray) {
				if (model.armorAddon && FitsRace(*model.armorAddon, a_actor.race)) {
					fitting.push_back(model.armorAddon);
					indexes.push_back(model.index);
				}
			}
			const auto drawn = BipedTies::Drawn(indexes, a_index);
			for (std::size_t i = 0; i < fitting.size(); ++i) {
				if (drawn[i]) {
					piece.addons.push_back({ fitting[i]->GetFormID(), fitting[i]->bipedModelData.bipedObjectSlots, static_cast<std::uint8_t>(fitting[i]->data.priorities[sex]) });
				}
			}
			return piece;
		}

		// The armor an actor carries, in its inventory's order: each as it would draw it, and whether it wears it.
		struct Carried
		{
			BipedTies::Piece piece;
			bool             worn = false;
		};

		std::vector<Carried> CarriedArmor(const RE::Actor& a_actor)
		{
			std::vector<Carried> out;
			const auto           list = a_actor.inventoryList;
			if (!list) {
				return out;
			}
			RE::BSAutoReadLock l{ list->rwLock };
			for (auto& entry : list->data) {
				const auto armor = entry.object && entry.object->GetFormType() == RE::ENUM_FORM_ID::kARMO ? entry.object->As<RE::TESObjectARMO>() : nullptr;
				if (!armor || entry.GetCount() == 0) {
					continue;
				}
				const RE::BGSInventoryItem::Stack* copy = entry.stackData.get();
				bool                               worn = false;
				for (auto stack = entry.stackData.get(); stack && !worn; stack = stack->nextStack.get()) {
					if (stack->IsEquipped()) {
						copy = stack;
						worn = true;
					}
				}
				const auto extra = copy && copy->extra ? copy->extra->GetByType<RE::ExtraInstanceData>() : nullptr;
				out.push_back({ PieceOf(a_actor, *armor, AddonIndexOf(*armor, extra ? extra->data.get() : nullptr)), worn });
			}
			return out;
		}

		std::vector<BipedTies::Piece> WornPieces(const RE::Actor& a_actor)
		{
			std::vector<BipedTies::Piece> out;
			for (auto& carried : CarriedArmor(a_actor)) {
				if (carried.worn) {
					out.push_back(std::move(carried.piece));
				}
			}
			return out;
		}

		// The worn piece an addon in the biped is of, 0 when none (the naked skin).
		std::uint32_t ItemOfAddon(const std::vector<BipedTies::Piece>& a_pieces, std::uint32_t a_addon)
		{
			const auto it = std::ranges::find_if(a_pieces, [&](const BipedTies::Piece& a_piece) { return std::ranges::contains(a_piece.addons, a_addon, &BipedTies::Addon::id); });
			return it != a_pieces.end() ? it->item : 0;
		}
	}

	std::vector<std::uint32_t> LeftOff(const std::vector<std::uint32_t>& a_items)
	{
		std::vector<BipedTies::Piece> pieces;
		for (const auto item : a_items) {
			if (const auto armor = RE::TESForm::GetFormByID<RE::TESObjectARMO>(item)) {
				pieces.push_back({ item, armor->bipedModelData.bipedObjectSlots, {} });
			}
		}
		return BipedTies::LeftOff(pieces);
	}

	bool OrderLost(RE::Actor* a_actor, const std::vector<std::uint32_t>& a_items, const std::vector<Protocol::ItemMods>& a_mods)
	{
		if (!a_actor) {
			return false;
		}
		std::vector<std::uint32_t>    wanted, worn, carried, replaced;
		std::vector<BipedTies::Piece> pieces;
		const auto                    has = CarriedArmor(*a_actor);
		for (const auto& entry : has) {
			carried.push_back(entry.piece.item);
			if (entry.worn) {
				worn.push_back(entry.piece.item);
			}
		}
		for (const auto item : a_items) {
			const auto armor = RE::TESForm::GetFormByID<RE::TESObjectARMO>(item);
			if (!armor) {
				continue;
			}
			wanted.push_back(item);
			// As PutOn chooses its copy.
			const auto theirs = StandInGear::ModsOf(a_mods, item);
			const auto buildable = StandInGear::Buildable(theirs, ModHere);
			const bool plain = StandInGear::IsPlain(theirs);
			const auto copy = StandInGear::ChooseCopy(buildable ? &*buildable : nullptr, CarriedMods(a_actor, item), plain);
			const auto held = std::ranges::find_if(has, [&](const Carried& a_entry) { return a_entry.piece.item == item; });
			if (copy == StandInGear::Copy::kKeep && held != has.end()) {
				pieces.push_back(held->piece);
				continue;
			}
			if (copy == StandInGear::Copy::kReplace) {
				replaced.push_back(item);
			}
			// The index of the copy Give would make.
			auto index = armor->armorData.index;
			if (buildable) {
				index = AddonIndexOf(*armor, ItemCopies::BuildWith(*armor, buildable->templateIndex, buildable->mods).data.get());
			} else if (!plain && !armor->objectTemplate.items.empty()) {
				RE::BSTSmartPointer<RE::ExtraDataList> extra{ new RE::ExtraDataList() };
				RE::BGSMod::Template::Items::CreateInstanceDataForObjectAndExtra(*armor, *extra, nullptr, true);
				const auto made = extra->GetByType<RE::ExtraInstanceData>();
				index = AddonIndexOf(*armor, made ? made->data.get() : nullptr);
			}
			pieces.push_back(PieceOf(*a_actor, *armor, index));
		}
		for (const auto& entry : has) {
			if (entry.worn && !std::ranges::contains(wanted, entry.piece.item)) {
				pieces.push_back(entry.piece);
			}
		}
		return BipedTies::OrderLost(wanted, pieces, worn, std::move(carried), replaced);
	}

	std::string DescribeTies(RE::Actor* a_actor)
	{
		const auto biped = a_actor ? a_actor->biped.get() : nullptr;
		if (!biped) {
			return {};
		}
		const auto  pieces = WornPieces(*a_actor);
		std::string out;
		for (const auto& tie : BipedTies::Find(pieces)) {
			const auto addon = biped->object[tie.slot - BipedTies::FIRST_SLOT].armorAddon;
			const auto id = addon ? addon->GetFormID() : 0;
			out += std::format("{}slot {} held by {:08X}/{:08X}, wanted by", out.empty() ? "" : "; ", tie.slot, ItemOfAddon(pieces, id), id);
			for (const auto& claim : tie.claims) {
				out += std::format(" {:08X}/{:08X}", claim.item, claim.addon);
			}
		}
		return out;
	}

	std::string DescribeBiped(RE::Actor* a_actor)
	{
		const auto biped = a_actor ? a_actor->biped.get() : nullptr;
		if (!biped) {
			return "error: no biped";
		}
		const auto  pieces = WornPieces(*a_actor);
		std::string out = "order=";
		for (const auto& piece : pieces) {
			out += std::format("{}{:08X}", &piece == &pieces.front() ? "" : ",", piece.item);
		}
		out += " slots:";
		for (std::size_t i = 0; i < BipedTies::SLOTS; ++i) {
			const auto& slot = biped->object[i];
			if (!slot.armorAddon && !slot.parent.object && !slot.part) {
				continue;
			}
			const auto addon = slot.armorAddon ? slot.armorAddon->GetFormID() : 0;
			out += std::format(" {}={:08X}/{:08X}/{}", BipedTies::FIRST_SLOT + static_cast<int>(i), ItemOfAddon(pieces, addon), addon, slot.part ? "model" : "none");
		}
		const auto ties = DescribeTies(a_actor);
		return out + " ties: " + (ties.empty() ? "none" : ties);
	}

	void SendLoaded(RE::Actor* a_actor)
	{
		if (!a_actor) {
			return;
		}
		MainThread::Assert("Equipment::SendLoaded");
		static REL::Relocation<void (*)(std::uint32_t, bool)> send{ SEND_OBJECT_LOADED };
		send(a_actor->GetFormID(), true);
		REX::INFO("Equipment: stand-in {:08X} dressed; the game's load event sent for it again (mods that change a character's look see it dressed)", a_actor->GetFormID());
	}

	// WearOnStandIn's work, once it may.
	static bool DressOver(RE::Actor* a_actor, const std::vector<std::uint32_t>& a_items, const std::vector<Protocol::ItemMods>& a_mods, By a_by)
	{
		const WorkMark done{ a_actor };
		const auto id = a_actor->GetFormID();
		const auto wearing = Read(a_actor);
		bool       tookAway = false;
		for (const auto item : a_items) {
			const auto form = RE::TESForm::GetFormByID(item);
			if (!form || !form->Is(RE::ENUM_FORM_ID::kARMO, RE::ENUM_FORM_ID::kWEAP)) {
				continue;
			}
			tookAway |= PutOn(a_actor, item, a_mods, std::ranges::binary_search(wearing, item), a_by);
		}
		// What it wears that they don't comes off, so the two look the same.
		for (const auto worn : Read(a_actor)) {
			if (std::ranges::contains(a_items, worn)) {
				continue;
			}
			if (a_by == By::kConsole) {
				ConsoleQueue::Run(std::format("{:08X}.unequipitem {:08X}", id, worn));
			} else if (UnequipQuietly(a_actor, worn, false); FindStackOf(a_actor, worn, true)) {
				// Judged by what it still wears. The function's own answer is no whatever it did: it is a byte the function
				// clears first (+E1C0B0, ID 1292493, on 1.10.163), and nothing it calls sets it.
				REX::WARN("Equipment: {:08X} did not take {:08X} off", id, worn);
			}
		}
		if (a_by == By::kConsole) {
			HoldThrowable(a_actor, a_items);
		}
		return tookAway;
	}

	bool WearOnStandIn(RE::Actor* a_actor, const std::vector<std::uint32_t>& a_items, const std::vector<Protocol::ItemMods>& a_mods)
	{
		if (!a_actor || !MayChange(a_actor, OwnGear::Change::kDressStandIn) || !ReadyForItems(a_actor, "dressing")) {
			return false;
		}
		return DressOver(a_actor, a_items, a_mods, By::kConsole);
	}

	bool InPowerArmor(const RE::Actor* a_actor)
	{
		return a_actor && a_actor->extraList && a_actor->extraList->HasType(RE::EXTRA_DATA_TYPE::kPowerArmor);
	}

	bool IsPowerArmorFrame(const RE::TESForm* a_base)
	{
		const auto furniture = a_base && a_base->GetFormType() == RE::ENUM_FORM_ID::kFURN ? a_base->As<RE::TESFurniture>() : nullptr;
		if (!furniture || !PowerArmorKnown()) {
			return false;
		}
		static Runtime::Relocation<RE::BGSKeyword* (*)()> furnitureKeyword{ POWER_ARMOR_FURNITURE_KEYWORD };
		const auto keyword = furnitureKeyword();
		return keyword && static_cast<const RE::BGSKeywordForm*>(furniture)->HasKeyword(keyword);
	}

	bool IsFrameItem(const RE::TESForm* a_item)
	{
		const auto armor = a_item && a_item->GetFormType() == RE::ENUM_FORM_ID::kARMO ? a_item->As<RE::TESObjectARMO>() : nullptr;
		if (!armor || !FrameItemKnown()) {
			return false;
		}
		if (armor == DefaultFrame()) {
			return true;
		}
		const auto keyword = FrameKeyword();
		return keyword && static_cast<const RE::BGSKeywordForm*>(armor)->HasKeyword(keyword);
	}

	bool IsPowerArmorPiece(const RE::TESForm* a_item)
	{
		const auto armor = a_item && a_item->GetFormType() == RE::ENUM_FORM_ID::kARMO ? a_item->As<RE::TESObjectARMO>() : nullptr;
		return armor && armor->HasKeywordString("ArmorTypePower") && !IsFrameItem(armor);
	}

	std::uint32_t FramePick(RE::Actor* a_actor)
	{
		if (!a_actor || !PowerArmorKnown()) {
			return 0;
		}
		static Runtime::Relocation<RE::TESObjectARMO* (*)(RE::Actor*, bool)> pick{ POWER_ARMOR_FRAME_PICK };
		const auto frame = pick(a_actor, true);
		return frame ? frame->GetFormID() : 0;
	}

	namespace
	{
		// The keywords of a frame item that make the engine pick it: all its own but the frame keyword and ArmorTypePower,
		// which every frame item has (and every piece the second).
		std::vector<const RE::BGSKeyword*> PickKeywords(const RE::TESObjectARMO* a_frame)
		{
			std::vector<const RE::BGSKeyword*> out;
			const auto frameKeyword = FrameKeyword();
			static_cast<const RE::BGSKeywordForm*>(a_frame)->ForEachKeyword([&](RE::BGSKeyword* a_keyword) {
				if (a_keyword != frameKeyword && a_keyword->formEditorID != "ArmorTypePower") {
					out.push_back(a_keyword);
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
			return out;
		}

		// Armor that makes the engine pick the frame item for an actor wearing it: neither a frame item nor a piece (whose
		// ArmorTypePower would have it pick the first frame item of all), with one of the frame item's own keywords.
		bool PicksFrame(const RE::TESForm* a_form, const std::vector<const RE::BGSKeyword*>& a_keywords)
		{
			const auto armor = a_form && a_form->GetFormType() == RE::ENUM_FORM_ID::kARMO ? a_form->As<RE::TESObjectARMO>() : nullptr;
			if (!armor || IsFrameItem(armor) || armor->HasKeywordString("ArmorTypePower") || (armor->GetFormID() >> 24) == 0xFF) {
				return false;
			}
			const auto keywords = static_cast<const RE::BGSKeywordForm*>(armor);
			return std::ranges::any_of(a_keywords, [&](const RE::BGSKeyword* a_keyword) { return keywords->HasKeyword(a_keyword); });
		}
	}

	std::uint32_t FrameKey(std::uint32_t a_frame, const std::vector<std::uint32_t>& a_prefer)
	{
		const auto frame = RE::TESForm::GetFormByID<RE::TESObjectARMO>(a_frame);
		if (!frame || !IsFrameItem(frame)) {
			return 0;
		}
		const auto keywords = PickKeywords(frame);
		if (keywords.empty()) {
			return 0;
		}
		for (const auto item : a_prefer) {
			if (PicksFrame(RE::TESForm::GetFormByID(item), keywords)) {
				return item;
			}
		}
		// The first in the game's own list, found once per frame item.
		static std::unordered_map<std::uint32_t, std::uint32_t> found;
		if (const auto it = found.find(a_frame); it != found.end()) {
			return it->second;
		}
		std::uint32_t key = 0;
		if (const auto data = RE::TESDataHandler::GetSingleton()) {
			for (const auto armor : data->GetFormArray<RE::TESObjectARMO>()) {
				if (PicksFrame(armor, keywords)) {
					key = armor->GetFormID();
					break;
				}
			}
		}
		found.emplace(a_frame, key);
		return key;
	}

	void PutOnForPick(RE::Actor* a_actor, std::uint32_t a_item)
	{
		if (a_actor && RE::TESForm::GetFormByID(a_item) && MayChange(a_actor, OwnGear::Change::kDressStandIn) && ReadyForItems(a_actor, "PutOnForPick")) {
			const WorkMark done{ a_actor };
			PutOn(a_actor, a_item, {}, std::ranges::binary_search(Read(a_actor), a_item));
		}
	}

	bool WearInArmor(RE::Actor* a_actor, const std::vector<std::uint32_t>& a_items, const std::vector<Protocol::ItemMods>& a_mods)
	{
		if (!a_actor || !MayChange(a_actor, OwnGear::Change::kDressStandIn) || !ReadyForItems(a_actor, "dressing")) {
			return false;
		}
		const WorkMark done{ a_actor };
		const auto id = a_actor->GetFormID();
		const auto pieceOrWeapon = [](const RE::TESForm* a_form) { return a_form && (a_form->Is(RE::ENUM_FORM_ID::kWEAP) || IsPowerArmorPiece(a_form)); };
		// What it has on already is left alone, as in Wear: its gun is not equipped over again on a change that keeps it
		// (StandInGear draws it again only when it changed).
		const auto wearing = Read(a_actor);
		bool       tookAway = false;
		for (const auto item : a_items) {
			if (!pieceOrWeapon(RE::TESForm::GetFormByID(item))) {
				continue;
			}
			tookAway |= PutOn(a_actor, item, a_mods, std::ranges::binary_search(wearing, item));
		}
		for (const auto worn : Read(a_actor)) {
			if (pieceOrWeapon(RE::TESForm::GetFormByID(worn)) && !std::ranges::contains(a_items, worn)) {
				ConsoleQueue::Run(std::format("{:08X}.unequipitem {:08X}", id, worn));
			}
		}
		HoldThrowable(a_actor, a_items);
		return tookAway;
	}

	RE::NiPointer<RE::TESObjectREFR> PowerArmorFrameOf(RE::Actor* a_actor)
	{
		if (!InPowerArmor(a_actor) || !PowerArmorKnown()) {
			return {};
		}
		static Runtime::Relocation<bool (*)(RE::ExtraDataList*, RE::ObjectRefHandle&)> powerArmorHandle{ GET_POWER_ARMOR_HANDLE };
		RE::ObjectRefHandle handle;
		if (!powerArmorHandle(a_actor->extraList.get(), handle)) {
			return {};
		}
		return handle.get();
	}

	std::uint8_t PowerArmorState(const RE::Actor* a_actor)
	{
		if (!a_actor || !a_actor->extraList) {
			return 7;
		}
		static REL::Relocation<std::uint8_t (*)(RE::ExtraDataList*)> state{ GET_POWER_ARMOR_STATE };
		return state(a_actor->extraList.get());
	}

	RE::NiPointer<RE::TESObjectREFR> FrameEntered(const RE::Actor* a_actor)
	{
		const auto middle = a_actor && a_actor->currentProcess ? a_actor->currentProcess->middleHigh : nullptr;
		auto       seat = middle ? middle->occupiedFurniture.get() : RE::NiPointer<RE::TESObjectREFR>{};
		// 2 is in it, 3 to 6 on the way out (PowerArmorState).
		if (!seat || seat->IsDeleted() || !IsPowerArmorFrame(seat->GetObjectReference()) || (InPowerArmor(a_actor) && PowerArmorState(a_actor) >= 2)) {
			return {};
		}
		return seat;
	}

	FramePieces PiecesIn(const RE::TESObjectREFR* a_frame)
	{
		FramePieces out;
		const auto  list = a_frame ? a_frame->inventoryList : nullptr;
		if (!list) {
			return out;
		}
		RE::BSAutoReadLock l{ list->rwLock };
		for (auto& entry : list->data) {
			if (!entry.object || !entry.stackData || !IsPowerArmorPiece(entry.object) || IsFrameItem(entry.object) || GearReport::MadeAtRuntime(entry.object->GetFormID()) ||
				std::ranges::contains(out.items, entry.object->GetFormID())) {
				continue;
			}
			out.items.push_back(entry.object->GetFormID());
			if (const auto instance = InstanceOf(*entry.stackData); instance && instance->values) {
				out.mods.push_back({ entry.object->GetFormID(), instance->itemIndex, ModsOn(*instance) });
			} else if (const auto armor = entry.object->As<RE::TESObjectARMO>(); armor && !armor->objectTemplate.items.empty()) {
				out.mods.push_back({ entry.object->GetFormID(), StandInGear::NO_TEMPLATE, {} });  // said plain, as ReadMods says it
			}
		}
		return out;
	}

	void AddEnteredPieces(const RE::Actor* a_actor, Protocol::Equipment& a_gear)
	{
		const auto frame = FrameEntered(a_actor);
		if (!frame) {
			return;
		}
		const auto pieces = PiecesIn(frame.get());
		for (const auto item : pieces.items) {
			if (a_gear.items.size() >= Protocol::MAX_EQUIPMENT || std::ranges::contains(a_gear.items, item)) {
				continue;
			}
			a_gear.items.push_back(item);
			if (const auto mods = StandInGear::ModsOf(pieces.mods, item); mods && !StandInGear::ModsOf(a_gear.mods, item)) {
				a_gear.mods.push_back(*mods);
			}
		}
	}

	namespace
	{
		// A frame copy made ready for a_actor to get into (SwitchIntoPowerArmor, BeginClimbIn): emptied, and given to the actor's base.
		void PrepareFrameCopy(RE::Actor* a_actor, RE::TESObjectREFR* a_frame, bool a_keepItems)
		{
			// Empty, so that what goes on is only what the actor is told to wear: the switch-in below moves the frame's items
			// onto the actor. Emptied here and now, stack by stack, with the engine's own RemoveItem (InventoryStacks), as
			// FrameLoans empties a lent frame's copy: the console's removeallitems empties the reference a moment after it is
			// called, by then the switch-in had moved whatever the frame held onto the actor. A quest's item stays.
			if (a_keepItems) {
				// A mirror's copy, filled with its owner's pieces as it was placed (MirrorFrames): they go on with the switch-in.
			} else if (a_frame->inventoryList) {
				if (const auto emptied = InventoryStacks::RemoveAllBut(a_frame, [](RE::TESBoundObject*, RE::ExtraDataList* a_extra) { return InventoryStacks::QuestItem(a_extra); }); emptied > 0) {
					REX::INFO("Equipment: {} stacks taken out of frame copy {:08X} before {:08X} gets in", emptied, a_frame->GetFormID(), a_actor->GetFormID());
				}
			} else {
				// Never looked into: there is nothing to take out stack by stack, and the switch-in fills it from its base's
				// container (a loot frame's pieces) as the actor gets in. The copy was emptied as it was placed
				// (RemotePlayers' PlaceCopy), which makes its list; one without a list yet gets the engine's RemoveAllItems here.
				REX::INFO("Equipment: frame copy {:08X} has no inventory list yet as {:08X} gets in; emptied with the engine's RemoveAllItems", a_frame->GetFormID(), a_actor->GetFormID());
				InventoryStacks::MoveAll(a_frame);  // now, before the switch-in: its list made from the base and cleared
			}
			// The actor's own: the engine's switch-in sounds the steal alarm when the frame, or else its cell, has an owner the
			// actor is not. It gives a frame to the NPC getting out of it in the same way.
			static REL::Relocation<void (*)(RE::TESObjectREFR*, RE::TESForm*)> setOwner{ SET_OWNER };
			if (const auto owner = OriginalBase(a_actor)) {
				setOwner(a_frame, owner);
			}
		}

		// The engine's switch-in into a frame made ready (PrepareFrameCopy): its items go onto the actor. Whether it got in.
		bool SwitchIn(RE::Actor* a_actor, RE::TESObjectREFR* a_frame)
		{
			// The switch-in queues the actor's model update and the frame's disable for the engine's task drain: both 3Ds held
			// through it (Drop3D::Hold).
			Drop3D::Hold(a_actor);
			Drop3D::Hold(a_frame);
			static REL::Relocation<void (*)(RE::Actor&, RE::TESObjectREFR*, bool)> switchIn{ SWITCH_INTO_POWER_ARMOR };
			switchIn(*a_actor, a_frame, false);
			const bool inside = PowerArmorFrameOf(a_actor).get() == a_frame;
			// The frame's 3D dropped here, in our frame (as RemotePlayers drops a disabled stand-in's): the switch-in (+989D90,
			// ID 2219442) queues the frame's disable as task 0x4A (+C4A5F0, 2229272), whose 3D drop (+515FC0 -> +C48390) would
			// run in the engine's task drain while the scene walk may still read it. Set3D(nullptr, false) detaches and lets go
			// of it now, queuing nothing; the disable then finds none. The actor's own model update stays the engine's (+D02600
			// asked to queue it, task 0x4D through +C469D0): running it here as well would build the model twice, the second
			// in the drain. Its old 3D stays held (above).
			if (inside && a_frame->Get3D()) {
				a_frame->Set3D(nullptr, false);
			}
			return inside;
		}
	}

	bool SwitchIntoPowerArmor(RE::Actor* a_actor, RE::TESObjectREFR* a_frame, bool a_keepItems)
	{
		if (!a_actor || !a_frame || InPowerArmor(a_actor) || !IsPowerArmorFrame(a_frame->GetObjectReference())) {
			return false;
		}
		// Only a stand-in, or a mirror (MirrorFrames), and only into a copy this game placed for it: the switch-in moves the
		// frame's items onto the actor.
		const bool mirror = Puppets::IsRegistered(a_actor) && !Puppets::IsPuppet(a_actor);
		if (!MayChange(a_actor, mirror ? OwnGear::Change::kDressCopy : OwnGear::Change::kDressStandIn) || !MayChange(a_frame, OwnGear::Change::kEmptyFrame)) {
			return false;
		}
		if (a_keepItems && !mirror) {
			return false;  // a stand-in's copy is always emptied: its pieces go on after (Outfit)
		}
		MainThread::Assert("Equipment::SwitchIntoPowerArmor");
		PrepareFrameCopy(a_actor, a_frame, a_keepItems);
		return SwitchIn(a_actor, a_frame);
	}

	void FillFrameCopy(RE::TESObjectREFR* a_frame, const std::vector<std::uint32_t>& a_items, const std::vector<Protocol::ItemMods>& a_mods)
	{
		if (!a_frame || !IsPowerArmorFrame(a_frame->GetObjectReference()) || !MayChange(a_frame, OwnGear::Change::kEmptyFrame)) {
			return;
		}
		MainThread::Assert("Equipment::FillFrameCopy");
		EmptyFrameCopy(a_frame);
		for (const auto item : a_items) {
			if (const auto form = RE::TESForm::GetFormByID(item); IsPowerArmorPiece(form) && !IsFrameItem(form)) {
				Give(a_frame, true, item, StandInGear::ModsOf(a_mods, item), 0, true);
			}
		}
	}

	void EmptyFrameCopy(RE::TESObjectREFR* a_frame)
	{
		if (a_frame && IsPowerArmorFrame(a_frame->GetObjectReference()) && MayChange(a_frame, OwnGear::Change::kEmptyFrame)) {
			InventoryStacks::MoveAll(a_frame);
		}
	}

	void RedrawFramePieces(RE::TESObjectREFR* a_frame)
	{
		if (!a_frame || a_frame->IsDeleted() || !a_frame->Get3D() || !IsPowerArmorFrame(a_frame->GetObjectReference()) || !MayChange(a_frame, OwnGear::Change::kEmptyFrame)) {
			return;
		}
		MainThread::Assert("Equipment::RedrawFramePieces");
		const auto tasks = RE::TaskQueueInterface::GetSingleton();
		if (!tasks) {
			return;
		}
		// As +988CD0 queues it after a piece goes on a frame, with the frame, 1, no pointer and neither flag.
		static REL::Relocation<void (*)(RE::TaskQueueInterface*, RE::TESObjectREFR*, std::uint8_t, void*, std::uint8_t, std::uint8_t)> queue{ QUEUE_FRAME_VISUALS };
		queue(tasks, a_frame, 1, nullptr, 0, 0);
	}

	std::vector<std::uint32_t> FrameLook(RE::TESObjectREFR* a_frame)
	{
		std::vector<std::uint32_t> mods;
		const auto                 list = a_frame && a_frame->extraList ? a_frame->extraList->GetByType<RE::BGSObjectInstanceExtra>() : nullptr;
		if (list && list->values) {
			for (const auto& data : list->GetIndexData()) {
				if (!data.disabled) {
					mods.push_back(data.objectID);
				}
			}
		}
		std::ranges::sort(mods);
		return mods;
	}

	void DrawOwnPieces(RE::TESObjectREFR* a_frame)
	{
		MainThread::Assert("Equipment::DrawOwnPieces");
		if (!a_frame || a_frame->IsDeleted() || !a_frame->Get3D() || !IsPowerArmorFrame(a_frame->GetObjectReference())) {
			return;
		}
		// As the engine's task runs it (+C4D320), done as this returns: a save may be next.
		static REL::Relocation<void (*)(RE::TESObjectREFR*, bool, void*, bool)> sync{ SYNC_FRAME_VISUALS };
		sync(a_frame, true, nullptr, false);
	}

	std::size_t DrawFramePieces(RE::TESObjectREFR* a_frame, const std::vector<Protocol::LentItem>& a_kit)
	{
		MainThread::Assert("Equipment::DrawFramePieces");
		const auto root = a_frame && !a_frame->IsDeleted() && a_frame->extraList && IsPowerArmorFrame(a_frame->GetObjectReference()) ? a_frame->Get3D() : nullptr;
		RE::NiNode* node = root ? root->IsNode() : nullptr;
		if (!node) {
			return 0;
		}
		// As +98C470 does it: the models of the mods the frame lists come off, the list goes, and a new one takes each mod
		// whose model goes on.
		std::vector<RE::BGSMod::Attachment::Mod*> off;
		for (const auto id : FrameLook(a_frame)) {
			if (const auto mod = RE::TESForm::GetFormByID<RE::BGSMod::Attachment::Mod>(id)) {
				off.push_back(mod);
			}
		}
		if (!off.empty()) {
			struct ModArray
			{
				void*                          allocator = nullptr;    // 00
				RE::BGSMod::Attachment::Mod**  data = nullptr;         // 08
				std::uint64_t                  capacity = 0;           // 10
				std::uint32_t                  size = 0;               // 18
			};
			static_assert(offsetof(ModArray, data) == 0x08 && offsetof(ModArray, size) == 0x18);
			const ModArray mods{ nullptr, off.data(), off.size(), static_cast<std::uint32_t>(off.size()) };
			RE::NiNode**   at = &node;
			static REL::Relocation<bool (*)(const ModArray*, RE::NiNode***)> takeOff{ TAKE_OFF_MOD_MODELS };
			takeOff(&mods, &at);
		}
		a_frame->extraList->RemoveExtra<RE::BGSObjectInstanceExtra>();
		const auto drawn = new RE::BGSObjectInstanceExtra();
		a_frame->extraList->AddExtra(drawn);  // the list owns it from here

		static REL::Relocation<bool (*)(RE::BGSMod::Attachment::Mod*, RE::NiNode*, void*, RE::TBO_InstanceData*)> putOn{ PUT_ON_MOD_MODEL };
		std::size_t parts = 0;
		for (const auto& item : a_kit) {
			const auto form = item.core ? nullptr : RE::TESForm::GetFormByID(item.base);
			const auto piece = IsPowerArmorPiece(form) && !IsFrameItem(form) ? form->As<RE::TESObjectARMO>() : nullptr;
			if (!piece) {
				continue;
			}
			const Protocol::ItemMods theirs{ item.base, item.templateIndex, item.mods };
			const auto               buildable = StandInGear::Buildable(&theirs, ModHere);
			if (!buildable) {
				continue;  // the engine draws a piece by its mods, and draws nothing of one without
			}
			// Built apart from any inventory, and gone as this ends.
			const auto built = ItemCopies::BuildWith(*piece, buildable->templateIndex, buildable->mods);
			if (!built.instance || !built.instance->values) {
				continue;
			}
			for (const auto& data : built.instance->GetIndexData()) {
				const auto mod = data.disabled ? nullptr : RE::TESForm::GetFormByID<RE::BGSMod::Attachment::Mod>(data.objectID);
				if (mod && putOn(mod, node, nullptr, built.data.get())) {
					drawn->AddMod(*mod, 0, 1, true);
					++parts;
				}
			}
		}
		RE::NiUpdateData update;
		node->Update(update);
		return parts;
	}

	std::vector<std::uint32_t> FramePieceBases(RE::TESObjectREFR* a_frame)
	{
		std::vector<std::uint32_t> bases;
		const auto list = a_frame ? a_frame->inventoryList : nullptr;
		if (!list) {
			return bases;
		}
		RE::BSAutoReadLock l{ list->rwLock };
		for (auto& entry : list->data) {
			if (!entry.object || !IsPowerArmorPiece(entry.object) || IsFrameItem(entry.object)) {
				continue;
			}
			for (auto stack = entry.stackData.get(); stack; stack = stack->nextStack.get()) {
				for (std::uint32_t i = 0; i < stack->count && bases.size() < Protocol::MAX_LENT_ITEMS * 2; ++i) {
					bases.push_back(entry.object->GetFormID());
				}
			}
		}
		return bases;
	}

	bool PowerArmorPreloadPending(RE::Actor* a_actor)
	{
		if (!a_actor || !a_actor->extraList) {
			return false;
		}
		static REL::Relocation<RE::BSExtraData* (*)(RE::ExtraDataList*, std::uint8_t)> getExtra{ GET_EXTRA_DATA };
		static REL::Relocation<bool (*)(RE::BSExtraData*)>                              ready{ ANIM_GRAPH_PRELOAD_READY };
		const auto preload = getExtra(a_actor->extraList.get(), EXTRA_ANIM_GRAPH_PRELOAD);
		return preload && !ready(preload);
	}

	namespace
	{
		// The engine's own exit run to its end at once (SwitchOutOfPowerArmor, ForceOutOfPowerArmor): the steps its update runs
		// for an actor whose process is not high, from wherever the exit stands. a_placeIsOwners: a mirror's place is its
		// owner's, set each frame, so the finish's mark to put it right goes again.
		ExitResult RunPowerArmorExit(RE::Actor* a_actor, std::chrono::milliseconds a_wait, bool a_placeIsOwners);
	}

	ExitResult SwitchOutOfPowerArmor(RE::Actor* a_actor, RE::TESObjectREFR* a_frame, std::chrono::milliseconds a_wait)
	{
		if (!a_actor || !a_frame || !InPowerArmor(a_actor) || PowerArmorFrameOf(a_actor).get() != a_frame) {
			return ExitResult::kRefused;
		}
		// Only a mirror, and only out of a copy this game placed for it.
		if (!Puppets::IsRegistered(a_actor) || Puppets::IsPuppet(a_actor) || !MayChange(a_actor, OwnGear::Change::kDressCopy) ||
			!MayChange(a_frame, OwnGear::Change::kEmptyFrame)) {
			return ExitResult::kRefused;
		}
		return RunPowerArmorExit(a_actor, a_wait, true);
	}

	ExitResult ForceOutOfPowerArmor(RE::PlayerCharacter* a_player, RE::TESObjectREFR* a_frame)
	{
		if (!a_player || !a_frame || !InPowerArmor(a_player) || PowerArmorFrameOf(a_player).get() != a_frame) {
			return ExitResult::kRefused;
		}
		// The engine's transfer moves what our player wears of the frame back into it, as their own exit does: a loan's (the
		// copies of the lent pieces among it) is gathered from there as they get out (FrameLoans).
		if (!MayChange(a_player, OwnGear::Change::kLoan)) {
			return ExitResult::kRefused;
		}
		return RunPowerArmorExit(a_player, std::chrono::milliseconds(0), false);
	}

	namespace
	{
	ExitResult RunPowerArmorExit(RE::Actor* a_actor, std::chrono::milliseconds a_wait, bool a_placeIsOwners)
	{
		// Never a body: the engine leaves a dead, dying or ragdolled actor in its frame (MirrorFrames::Down).
		if (const auto& life = static_cast<RE::ActorState&>(*a_actor);
			MirrorFrames::Down(a_actor->IsDead(false), static_cast<std::int32_t>(life.lifeState), static_cast<std::uint32_t>(life.knockState))) {
			return ExitResult::kRefused;
		}
		const auto first = PowerArmorState(a_actor);
		if (first < 2 || first > 5) {
			return ExitResult::kRefused;  // getting in (an exit begins only from in), or not in one the engine has
		}
		// No process at all: nothing the engine's exit is ever run on (its cell unloaded leaves an actor a low one, the
		// engine's own way out for an actor that is not high, run below as it runs it).
		if (!a_actor->currentProcess) {
			return ExitResult::kRefused;
		}
		MainThread::Assert("Equipment::SwitchOutOfPowerArmor");
		// An anim graph preload of its (ExtraAnimGraphPreload) still loading on the background loader thread: nothing is begun
		// or carried on over it. The transfer changes the race and the 3D that load reads, and the finish destroys the extra,
		// which waits on the loader: run over a load still going they crashed the loader thread and hung the game (1.11.240,
		// a mirror's exit at a session end). Waited on here for at most a_wait (a save, a load, the session's end), else
		// tried again on a later frame.
		if (PowerArmorPreloadPending(a_actor)) {
			const auto until = std::chrono::steady_clock::now() + a_wait;
			while (PowerArmorPreloadPending(a_actor) && std::chrono::steady_clock::now() < until) {
				std::this_thread::sleep_for(std::chrono::milliseconds(2));
			}
			if (PowerArmorPreloadPending(a_actor)) {
				return ExitResult::kWaiting;
			}
		}
		static REL::Relocation<void (*)(RE::Actor*)>                       begin{ BEGIN_POWER_ARMOR_EXIT };
		static REL::Relocation<void (*)(RE::Actor*, std::int32_t)>         step{ POWER_ARMOR_EXIT_STEP };
		static REL::Relocation<void (*)(RE::Actor*, std::int32_t)>         finish{ POWER_ARMOR_EXIT_FINISH };
		static REL::Relocation<void (*)(RE::AIProcess*, RE::Actor*, bool)> update3d{ UPDATE_3D_MODEL };
		static REL::Relocation<bool*>                                      preloadExit{ PRELOAD_PA_EXIT };
		// The level the steps are run at: 1, middle-high, the engine's own for an actor near but not high (no exit animation,
		// the actor set down where it stands); a lower process at its own, as the engine runs it.
		const auto         process = a_actor->currentProcess;
		const std::int32_t own = process ? static_cast<std::int32_t>(process->processLevel) : 3;
		const std::int32_t level = own < 1 ? 1 : own;
		const bool         hadBadPosition = a_actor->extraList && a_actor->extraList->HasType(RE::EXTRA_DATA_TYPE::kBadPosition);
		if (first == 2) {
			// Begun without the preload of its own 3D the engine makes for a high actor's exit (bPreloadPAExit, the game's
			// setting, off for this one call on the main thread and put back at once): with none, the step goes straight on to
			// the transfer, the engine's own way for an actor that is not high, or with the setting off.
			const bool was = *preloadExit;
			*preloadExit = false;
			begin(a_actor);  // state 3; below middle-high the engine takes it through the rest here (2219448 at its own level)
			*preloadExit = was;
		}
		// The engine's step, as its update runs it each frame: from 3 (or 4) the transfer, or 4 while a preload loads (none was
		// made above; one there already had loaded, waited on above). The transfer is never called over a load.
		if (InPowerArmor(a_actor) && (PowerArmorState(a_actor) == 3 || PowerArmorState(a_actor) == 4)) {
			step(a_actor, level);
		}
		if (InPowerArmor(a_actor) && PowerArmorState(a_actor) == 5) {
			finish(a_actor, level);
		}
		// The finish marks the actor's place as one to be put right (ExtraBadPosition), for an actor set down in the frame's
		// spot: a mirror's place is its owner's, set each frame. Our player's is left to the engine to put right: set down
		// in the frame's spot, it steps them clear of it.
		if (a_placeIsOwners && !InPowerArmor(a_actor) && !hadBadPosition && a_actor->extraList && a_actor->extraList->HasType(RE::EXTRA_DATA_TYPE::kBadPosition)) {
			static REL::Relocation<void (*)(RE::ExtraDataList*, std::uint8_t)> removeExtra{ REMOVE_EXTRA };
			removeExtra(a_actor->extraList.get(), static_cast<std::uint8_t>(RE::EXTRA_DATA_TYPE::kBadPosition));
		}
		if (InPowerArmor(a_actor)) {
			return PowerArmorState(a_actor) == 4 ? ExitResult::kWaiting : ExitResult::kFailed;
		}
		// Its own 3D back, as the switch-in has the power armor one built (the transfer flagged it for rebuilding). A mirror's
		// is rebuilt here, in our frame: Update3dModel (+D02600) asked not to queue runs the rebuild (+D27280, 2232144) at
		// once, as a 3D reset run at once does (+CA2550 calls it so), dropping the old 3D with Set3D(nullptr, false); asked to
		// queue, it is task 0x4D (+C469D0, 2229205), run in the engine's task drain while the scene walk TESAnim queued may
		// still read the 3D it frees. Our player's is left to the drain as before. Held either way (Drop3D::Hold).
		if (process && a_actor->Get3D()) {
			Drop3D::Hold(a_actor);
			update3d(process, a_actor, !a_placeIsOwners);
		}
		return ExitResult::kOut;
	}
	}

	namespace
	{
		// The debug name the engine's power armor exit gives its input layer ("SwitchFromPowerArmor on (<frame>)").
		constexpr std::string_view EXIT_LAYER{ "SwitchFromPowerArmor" };
		constexpr std::string_view POWER_ARMOR_HUD{ "PowerArmorHUDMenu" };

		// That layer's slot while something besides the manager holds it, or none. The layers' lock is let go of before anything
		// is asked of the layer.
		std::optional<std::uint32_t> HeldExitLayer()
		{
			std::optional<std::uint32_t> held;
			InputLayers::Each([&](const InputLayers::Layer& a_layer) {
				if (!held && a_layer.held && std::string_view{ a_layer.name }.starts_with(EXIT_LAYER)) {
					held = a_layer.index;
				}
			});
			return held;
		}
	}

	std::string MendAfterForcedExit(RE::PlayerCharacter* a_player, RE::TESObjectREFR* a_frame)
	{
		std::string done;
		if (!a_player || InPowerArmor(a_player)) {
			return done;
		}
		MainThread::Assert("Equipment::MendAfterForcedExit");
		if (const auto held = HeldExitLayer()) {
			// The layer the exit's begin put on the frame's reference, taken off it and let go, as the engine's exit does
			// (the reference's layer release, +4FE860).
			static REL::Relocation<void (*)(RE::TESObjectREFR*)> release{ REL::ID{ 2200873 } };
			if (a_frame) {
				release(a_frame);
			}
			if (const auto still = HeldExitLayer()) {
				// Held some other way (no frame, or another's): every event on it turned back on, so it holds nothing back.
				const auto enable = RE::BSInputEnableManager::GetSingleton();
				const bool user = enable && enable->EnableUserEvent(*still, RE::UserEvents::USER_EVENT_FLAG::kAll, true, RE::UserEvents::SENDER_ID::kGameplay);
				const bool other = enable && enable->EnableOtherEvent(*still, RE::OtherInputEvents::OTHER_EVENT_FLAG::kAll, true, RE::UserEvents::SENDER_ID::kGameplay);
				done = std::format("the exit's input layer {} was still held after {}: every event on it turned back on (user {}, other {})", *still,
					a_frame ? std::format("the frame {:08X}'s was let go of", a_frame->GetFormID()) : std::string{ "no frame to let it go from" }, user, other);
			} else {
				// (let go of meanwhile some other way when there was no frame to let it go from: a_frame may be none here)
				done = std::format("the exit's input layer {} let go of {}, as the engine's exit does", *held,
					a_frame ? std::format("from the frame {:08X}", a_frame->GetFormID()) : std::string{ "with no frame to let it go from" });
			}
			// The power armor HUD was left open out of the suit with it (the rig): asked to close, as the exit's end closes it.
			// Not looked up first (OpenMenus keeps no HUD menu, as a menu up would hold the loans' forced exit back while worn):
			// a hide of a menu not open does nothing.
			if (const auto queue = RE::UIMessageQueue::GetSingleton()) {
				queue->AddMessage(RE::BSFixedString{ POWER_ARMOR_HUD }, RE::UI_MESSAGE_TYPE::kHide);
				done += "; the power armor HUD asked to close";
			}
		}
		return done;
	}

	bool HasPowerArmorSkeleton(RE::Actor* a_actor)
	{
		const auto root = a_actor ? a_actor->Get3D() : nullptr;
		if (!root) {
			return false;
		}
		static const RE::BSFixedString& bone = *new RE::BSFixedString{ POWER_ARMOR_BONE };
		return root->GetObjectByName(bone) != nullptr;
	}

	bool LegRotation(RE::Actor* a_actor, float (&a_out)[9])
	{
		const auto root = a_actor ? a_actor->Get3D() : nullptr;
		static const RE::BSFixedString& bone = *new RE::BSFixedString{ LEG_BONE };
		const auto leg = root ? root->GetObjectByName(bone) : nullptr;
		if (!leg) {
			return false;
		}
		const auto& rotate = leg->local.rotate;
		for (int row = 0; row < 3; ++row) {
			a_out[row * 3] = rotate.entry[row].x;
			a_out[row * 3 + 1] = rotate.entry[row].y;
			a_out[row * 3 + 2] = rotate.entry[row].z;
		}
		return true;
	}

	bool FeetApart(RE::Actor* a_actor, float& a_out)
	{
		const auto root = a_actor ? a_actor->Get3D() : nullptr;
		static const RE::BSFixedString& leftName = *new RE::BSFixedString{ "LLeg_Foot" };
		static const RE::BSFixedString& rightName = *new RE::BSFixedString{ "RLeg_Foot" };
		const auto left = root ? root->GetObjectByName(leftName) : nullptr;
		const auto right = root ? root->GetObjectByName(rightName) : nullptr;
		if (!left || !right) {
			return false;
		}
		const auto& l = left->world.translate;
		const auto& r = right->world.translate;
		a_out = std::sqrt((l.x - r.x) * (l.x - r.x) + (l.y - r.y) * (l.y - r.y) + (l.z - r.z) * (l.z - r.z));
		return true;
	}

	void ReleasePowerArmorFrame(RE::TESObjectREFR* a_frame)
	{
		if (!PowerArmorKnown()) {
			return;
		}
		static Runtime::Relocation<RE::TESRace* (*)()> powerArmorRace{ POWER_ARMOR_RACE };
		const auto manager = RE::BGSDynamicPersistenceManager::GetSingleton();
		const auto race = powerArmorRace();
		if (a_frame && manager && race) {
			manager->DemoteReference(a_frame, race, false);
		}
	}

	bool HoldFrame(RE::TESObjectREFR* a_frame)
	{
		const auto manager = RE::BGSDynamicPersistenceManager::GetSingleton();
		const auto base = a_frame ? a_frame->GetObjectReference() : nullptr;
		return manager && base && IsPowerArmorFrame(base) && manager->PromoteReference(a_frame, base);
	}

	bool LetGoOfFrame(RE::TESObjectREFR* a_frame)
	{
		const auto manager = RE::BGSDynamicPersistenceManager::GetSingleton();
		const auto base = a_frame ? a_frame->GetObjectReference() : nullptr;
		return manager && base && manager->DemoteReference(a_frame, base, false);
	}

	bool IsPersistent(const RE::TESObjectREFR* a_ref)
	{
		constexpr std::uint32_t PERSISTENT_FLAG = 1u << 10;
		return a_ref && (a_ref->GetFormFlags() & PERSISTENT_FLAG) != 0;
	}

	// Apply's work, once it may.
	static bool DressAfresh(RE::Actor* a_puppet, const std::vector<std::uint32_t>& a_items, const std::vector<Protocol::ItemMods>& a_mods, By a_by)
	{
		MainThread::Assert("Equipment::Apply");
		const WorkMark done{ a_puppet };
		const auto id = a_puppet->GetFormID();
		const auto wearing = Read(a_puppet);
		const bool inArmor = InPowerArmor(a_puppet);
		// A gun of theirs it has on already (one in its hand, not a grenade): kept, and put on as WearOnStandIn puts it on
		// (PutOn). Taken away, given and equipped again in one frame, the same gun's parts floated apart round the hand
		// (StandInGear::TakeAwayFirst).
		const auto gunOn = [&](const RE::TESForm* a_form) {
			return a_form && a_form->GetFormType() == RE::ENUM_FORM_ID::kWEAP && !IsThrowable(a_form) && std::ranges::contains(a_items, a_form->GetFormID()) &&
			       std::ranges::binary_search(wearing, a_form->GetFormID());
		};
		// Emptied here and now, stack by stack, with the engine's own RemoveItem (InventoryStacks), as FrameLoans empties a
		// lent frame's copy. This was the console's removeallitems, which empties the reference a moment after it is called:
		// it could take the gear given just below with it. A quest's item stays, and so does the frame item of a stand-in in
		// its frame (it is not dressed by Apply there, see RemotePlayers, but its frame is never taken).
		const bool hadList = a_puppet->inventoryList != nullptr;
		const auto emptied = InventoryStacks::RemoveAllBut(a_puppet, [&](RE::TESBoundObject* a_object, RE::ExtraDataList* a_extra) {
			return InventoryStacks::QuestItem(a_extra) || (inArmor && IsFrameItem(a_object)) || gunOn(a_object);
		});
		bool tookAway = false;
		for (const auto item : a_items) {
			const auto form = RE::TESForm::GetFormByID(item);
			if (!form || !form->Is(RE::ENUM_FORM_ID::kARMO, RE::ENUM_FORM_ID::kWEAP)) {
				continue;
			}
			if (gunOn(form)) {
				tookAway |= PutOn(a_puppet, item, a_mods, true, a_by);
				continue;
			}
			GiveCopy(a_puppet, item, StandInGear::ModsOf(a_mods, item), a_by);
			EquipCopy(a_puppet, item, a_by);
		}
		if (a_by == By::kConsole) {
			HoldThrowable(a_puppet, a_items);
		}
		REX::INFO("Equipment: stand-in {:08X} emptied ({} stacks taken out{}) and dressed in {} items", id, emptied, hadList ? "" : ", no inventory list", a_items.size());
		return tookAway;
	}

	bool Apply(RE::Actor* a_puppet, const std::vector<std::uint32_t>& a_items, const std::vector<Protocol::ItemMods>& a_mods)
	{
		// It empties the inventory first: a friend's stand-in only.
		if (!a_puppet || !MayChange(a_puppet, OwnGear::Change::kDressStandIn) || !ReadyForItems(a_puppet, "Apply")) {
			return false;
		}
		return DressAfresh(a_puppet, a_items, a_mods, By::kConsole);
	}

	bool DressByEngine(RE::Actor* a_standIn, const std::vector<std::uint32_t>& a_items, const std::vector<Protocol::ItemMods>& a_mods, bool a_afresh)
	{
		if (!a_standIn) {
			return false;
		}
		OwnGear::Target target;
		target.exists = !a_standIn->IsDeleted();
		target.player = IsOurPlayer(a_standIn);
		target.madeHere = a_standIn->IsCreated();
		target.standIn = target.madeHere;  // the caller's word that it is one, taken only for a reference made at runtime
		constexpr auto CHANGE = OwnGear::Change::kDressStandIn;
		if (!Count(a_standIn, CHANGE, OwnGear::Judge(CHANGE, target)) || !ReadyForItems(a_standIn, "dressing")) {
			return false;
		}
		return a_afresh ? DressAfresh(a_standIn, a_items, a_mods, By::kEngine) : DressOver(a_standIn, a_items, a_mods, By::kEngine);
	}

	namespace
	{
		RE::TESObjectWEAP* ThrowableForm(std::uint32_t a_item)
		{
			const auto weapon = RE::TESForm::GetFormByID<RE::TESObjectWEAP>(a_item);
			if (!weapon) {
				return nullptr;
			}
			const auto type = weapon->weaponData.type.get();
			return type == RE::WEAPON_TYPE::kGrenade || type == RE::WEAPON_TYPE::kMine ? weapon : nullptr;
		}

		// The engine's own equipped entry for an item (not the inventory's flags, which Read() sees):
		// a throw and the weaponAttach animation event read this list, by equip index.
		struct Held
		{
			std::uint32_t         index;
			RE::TBO_InstanceData* instance;
		};

		std::optional<Held> EngineHolds(RE::Actor* a_actor, std::uint32_t a_item)
		{
			const auto process = a_actor->currentProcess;
			const auto middle = process ? process->middleHigh : nullptr;
			if (!middle) {
				return std::nullopt;
			}
			RE::BSAutoLock l{ middle->equippedItemsLock };
			for (const auto& equipped : middle->equippedItems) {
				if (equipped.item.object && equipped.item.object->GetFormID() == a_item) {
					return Held{ equipped.equipIndex.index, equipped.item.instanceData.get() };
				}
			}
			return std::nullopt;
		}

		// The biped slot a throwable's 3D hangs in, which the throw's weaponAttach moves to the hand.
		RE::BIPED_OBJECT BipedSlot(const RE::TESObjectWEAP* a_weapon)
		{
			return a_weapon->weaponData.type.get() == RE::WEAPON_TYPE::kMine ? RE::BIPED_OBJECT::kWeaponMine : RE::BIPED_OBJECT::kWeaponGrenade;
		}

		bool Has3D(RE::Actor* a_actor, const RE::TESObjectWEAP* a_weapon)
		{
			const auto biped = a_actor->biped.get();
			return biped && biped->GetBipObject(BipedSlot(a_weapon))->partClone.get() != nullptr;
		}

		// The equip manager lists a throwable on an NPC but loads no model for it (seen on the rig: the
		// grenade sat at equip index 2 and the throw's weaponAttach(2) came, with the biped's grenade
		// slot empty throughout), so the hand stayed empty. AttachWeapon is the engine's own load-and-hang
		// of one equipped weapon's 3D, the step its equip path skipped. The model comes in through the
		// loader, so the slot fills a moment later; asked again (next gear report or throw) only once
		// that moment has clearly passed, never twice for one load.
		constexpr auto                                                       ATTACH_RETRY = 5s;
		std::unordered_map<std::uint32_t, std::chrono::steady_clock::time_point> attachAsked;  // actor -> when
		std::uint32_t                                                        attachesAsked = 0;

		void LoadThrowable3D(RE::Actor* a_actor, RE::TESObjectWEAP* a_weapon, const Held& a_held)
		{
			const auto now = std::chrono::steady_clock::now();
			const auto asked = attachAsked.find(a_actor->GetFormID());
			if (Has3D(a_actor, a_weapon) || (asked != attachAsked.end() && now < asked->second + ATTACH_RETRY)) {
				return;
			}
			if (attachAsked.size() > 64) {
				attachAsked.clear();  // stand-ins come and go with new form IDs; a spacing lost is one early retry
			}
			attachAsked[a_actor->GetFormID()] = now;
			++attachesAsked;
			const RE::BGSObjectInstanceT<RE::TESObjectWEAP> instance{ a_weapon, a_held.instance };
			a_actor->AttachWeapon(instance, RE::BGSEquipIndex{ a_held.index });
			REX::INFO("Equipment: throwable {:08X} 3D asked of AttachWeapon on {:08X} (index {}): loaded now={} holds{}", a_weapon->GetFormID(), a_actor->GetFormID(), a_held.index, Has3D(a_actor, a_weapon), DescribeHeld(a_actor));
		}
	}

	bool HoldThrowable(RE::Actor* a_actor, const std::vector<std::uint32_t>& a_items)
	{
		if (!a_actor || !a_actor->Get3D()) {
			return false;
		}
		if (!MayChange(a_actor, Puppets::IsPuppet(a_actor) ? OwnGear::Change::kDressStandIn : OwnGear::Change::kDressCopy) || !ReadyForItems(a_actor, "HoldThrowable", false)) {  // a throw is replayed once: not held back by the dressing just before it
			return false;
		}
		for (const auto item : a_items) {
			const auto weapon = ThrowableForm(item);
			if (!weapon) {
				continue;
			}
			if (!Has(a_actor, item)) {
				// Given here and now (Give's AddInventoryItem, +502C70, ID 2200949), as the console's additem (+5BD760, ID
				// 2204385) gives it in its call: the command, queued, ran in the walk of the console queue after this frame's
				// work (ConsoleQueue), and the equip just below asked for a throwable the actor didn't have yet.
				Give(a_actor, item, nullptr, 0, true);
			}
			if (const auto held = EngineHolds(a_actor, item)) {
				LoadThrowable3D(a_actor, weapon, *held);
				return true;
			}
			const auto manager = RE::ActorEquipManager::GetSingleton();
			if (!manager) {
				return false;
			}
			// Forced, applied now, silently: the stand-in neither chooses nor announces its gear. The
			// weapon's own slot (the grenade slot, read from the form rather than asked of the engine
			// with no instance data) is named, so the throwable goes where the throw looks for it.
			const RE::BGSEquipSlot* slot = weapon->weaponData.equipSlot ? weapon->weaponData.equipSlot : weapon->equipSlot;
			const RE::BGSObjectInstance instance{ weapon, nullptr };
			const bool accepted = manager->EquipObject(a_actor, instance, 0, 1, slot, false, true, false, true, false);
			const auto held = EngineHolds(a_actor, item);
			REX::INFO("Equipment: throwable {:08X} on {:08X} through the equip manager (slot {:08X}): accepted={} held={} holds{}", item, a_actor->GetFormID(), slot ? slot->GetFormID() : 0, accepted, held.has_value(), DescribeHeld(a_actor));
			if (held) {
				LoadThrowable3D(a_actor, weapon, *held);
			}
			return held.has_value();
		}
		return false;
	}

	std::uint32_t AttachesAsked()
	{
		return attachesAsked;
	}

	std::string DescribeHeld(RE::Actor* a_actor)
	{
		std::string out;
		const auto process = a_actor ? a_actor->currentProcess : nullptr;
		if (const auto middle = process ? process->middleHigh : nullptr) {
			RE::BSAutoLock l{ middle->equippedItemsLock };
			static const auto weaponData = RE::VTABLE::EquippedWeaponData[0].address();
			for (const auto& equipped : middle->equippedItems) {
				// An entry with no data (a weapon's holds its sounds, preloads and fire node) was never set up as a weapon.
				out += std::format(" {:08X}@{}{}", equipped.item.object ? equipped.item.object->GetFormID() : 0, equipped.equipIndex.index, equipped.data ? "" : "(nodata)");
				// A weapon's preloads, its model (m) and its projectile (p), are queued as the engine sets the weapon up;
				// what its throw shows in the hand would come from the model one. Read only off data that is a weapon's.
				const auto data = equipped.data.get();
				if (data && *reinterpret_cast<const std::uintptr_t*>(data) == weaponData) {
					const auto weapon = static_cast<const RE::EquippedWeaponData*>(data);
					out += std::format("(pre={}{})", weapon->weaponPreload ? "m" : "-", weapon->projectilePreload ? "p" : "-");
				}
			}
		}
		// A throwable's 3D hangs in the biped's grenade or mine slot once loaded; the throw's
		// weaponAttach event is meant to move it to the hand and show it.
		if (const auto biped = a_actor ? a_actor->biped.get() : nullptr) {
			for (const auto slot : { RE::BIPED_OBJECT::kWeaponGrenade, RE::BIPED_OBJECT::kWeaponMine }) {
				const auto part = biped->GetBipObject(slot)->partClone.get();
				if (!part) {
					continue;
				}
				const auto parent = part->parent;
				out += std::format(" 3d[{}]='{}' culled={} under='{}'", std::to_underlying(slot), part->name.c_str() ? part->name.c_str() : "", part->GetAppCulled(),
					parent && parent->name.c_str() ? parent->name.c_str() : "none");
			}
		}
		return out.empty() ? " nothing" : out;
	}

	RE::TESObjectWEAP* HeldThrowable(RE::Actor* a_actor)
	{
		const auto process = a_actor ? a_actor->currentProcess : nullptr;
		const auto middle = process ? process->middleHigh : nullptr;
		if (!middle) {
			return nullptr;
		}
		RE::BSAutoLock l{ middle->equippedItemsLock };
		for (const auto& equipped : middle->equippedItems) {
			if (const auto weapon = equipped.item.object ? ThrowableForm(equipped.item.object->GetFormID()) : nullptr) {
				return weapon;
			}
		}
		return nullptr;
	}

	RE::NiNode* ChildNode(RE::NiAVObject* a_root, std::string_view a_name)
	{
		const auto found = a_root ? a_root->GetObjectByName(RE::BSFixedString{ a_name }) : nullptr;
		return found ? found->IsNode() : nullptr;
	}

	RE::NiAVObject* DirectChild(RE::NiNode* a_node, std::string_view a_name)
	{
		if (!a_node) {
			return nullptr;
		}
		for (const auto& child : a_node->children) {  // the array runs to its capacity: empty slots are null
			const auto object = child.get();
			if (object && object->name.c_str() && a_name == object->name.c_str()) {
				return object;
			}
		}
		return nullptr;
	}

	std::string DescribeHands(RE::Actor* a_actor)
	{
		const auto root = a_actor ? a_actor->Get3D() : nullptr;
		if (!root) {
			return " no3D";
		}
		std::string out;
		for (const auto name : { "LArm_Hand"sv, "RArm_Hand"sv, "Weapon"sv }) {
			const auto node = ChildNode(root, name);
			if (!node) {
				continue;
			}
			out += std::format(" {}[", name);
			for (const auto& child : node->children) {
				const auto object = child.get();
				if (!object) {
					continue;
				}
				out += std::format("'{}'{}", object->name.c_str() ? object->name.c_str() : "", object->GetAppCulled() ? "(culled)" : "");
				// The engine's own grenade on its own throws: where it sits in the hand and what it holds, for placing ours.
				if (const auto held = object->IsNode(); held && object->name.c_str() && "WeaponLeft"sv == object->name.c_str()) {
					const auto& at = object->local.translate;
					out += std::format("@({:.1f},{:.1f},{:.1f})x{:.2f}{{", at.x, at.y, at.z, object->local.scale);
					for (const auto& inner : held->children) {
						if (inner.get()) {
							out += std::format("'{}' ", inner->name.c_str() ? inner->name.c_str() : "");
						}
					}
					out += "}";
				}
				out += " ";
			}
			out += "]";
		}
		return out.empty() ? " nohands" : out;
	}

	namespace
	{
		FrameGate keepOut = nullptr;  // SetFrameGate

		// The engine's ExtraFlags (EXTRA_DATA_TYPE::kFlags; CommonLibF4 has no class for it): its flags word follows the
		// BSExtraData head. Papyrus's BlockActivation puts the block in it (bit 0, value 1, on 1.11.240: the rig verified it on
		// an engine-placed drop copy and on a blocked frame; Skyrim's ExtraFlags uses 0x2 for kBlockActivate), and TESObjectREFR::Activate then does nothing: no word, no
		// seat. The whole word is shown so a block set another way is seen too.
		struct ExtraFlagsData : RE::BSExtraData
		{
			std::uint32_t flags;  // 18
		};
		constexpr std::uint32_t BLOCK_ACTIVATE = 1u << 0;
	}

	std::uint32_t ExtraFlagsOf(const RE::TESObjectREFR* a_ref)
	{
		const auto extra = a_ref && a_ref->extraList ? a_ref->extraList->GetByType(RE::EXTRA_DATA_TYPE::kFlags) : nullptr;
		return extra ? static_cast<const ExtraFlagsData*>(extra)->flags : 0;
	}

	namespace
	{
		// Whether our player is in furniture, getting in or out of some, or wears a frame.
		bool PlayerBusy(RE::PlayerCharacter* a_player)
		{
			const auto middle = a_player->currentProcess ? a_player->currentProcess->middleHigh : nullptr;
			return static_cast<int>(a_player->DoGetSitSleepState()) != 0 || (middle && middle->occupiedFurniture.get()) || InPowerArmor(a_player);
		}

		// Our player's seat word (FrameUse::Seat) for the use hook on the engine's seating thread, as the main thread put it
		// down at its last frame (ShareSeat). That thread reads our player's state only from this.
		std::mutex     seatLock;
		FrameUse::Seat seatWord;

		FrameUse::Seat SeatWord()
		{
			std::scoped_lock l{ seatLock };
			return seatWord;
		}

		// The input enable layers in use (a script's DisablePlayerControls, a conversation's, a menu's, the game's own) that
		// have the Activate user event off, by their debug names: with one, E activates nothing, while the console's activate
		// still does. The session makes no layer of its own. Empty when Activate is on.
		std::string LayersWithActivateOff()
		{
			std::string out;
			InputLayers::Each([&](const InputLayers::Layer& a_layer) {
				if (!*a_layer.name || (a_layer.user & static_cast<std::uint32_t>(RE::UserEvents::USER_EVENT_FLAG::kActivate)) != 0) {
					return;  // a free slot, or one that leaves Activate on
				}
				out += std::format("{}{}'{}'", out.empty() ? "" : ",", a_layer.index, a_layer.name);
			});
			return out;
		}

		// What else holds our player off the frame (FrameUse::Holds): the gate's answer (asked to look only: nothing is
		// told), the frame's block and state, and our player's input and state.
		FrameUse::Holds HoldsOf(RE::TESObjectREFR* a_frame)
		{
			FrameUse::Holds holds;
			holds.keptOut = keepOut && keepOut(a_frame, FrameAsk::kLook, nullptr);
			holds.activationBlocked = (ExtraFlagsOf(a_frame) & BLOCK_ACTIVATE) != 0;
			holds.disabled = a_frame->IsDisabled();
			holds.no3d = a_frame->Get3D() == nullptr;
			holds.activateOff = !LayersWithActivateOff().empty();
			const auto controls = RE::PlayerControls::GetSingleton();
			holds.inputBlocked = controls && controls->blockPlayerInput;
			const auto player = RE::PlayerCharacter::GetSingleton();
			holds.playerBusy = player && PlayerBusy(player);
			return holds;
		}
	}

	void ShareSeat()
	{
		FrameUse::Seat seat;
		if (const auto player = RE::PlayerCharacter::GetSingleton()) {
			const auto middle = player->currentProcess ? player->currentProcess->middleHigh : nullptr;
			const auto occupied = middle ? middle->occupiedFurniture.get() : nullptr;
			const auto worn = PowerArmorFrameOf(player);
			seat.busy = PlayerBusy(player);
			seat.occupied = occupied ? occupied->GetFormID() : 0;
			seat.worn = worn ? worn->GetFormID() : 0;
		}
		std::scoped_lock l{ seatLock };
		seatWord = seat;
	}

	void ClearSeat()
	{
		std::scoped_lock l{ seatLock };
		seatWord = {};
	}

	namespace
	{
		// FrameUseOf. a_seat: our player's seat word, on the engine's seating thread (UseHook), where nothing of an actor's
		// is read live: our player's state comes from the word (FrameUse::WithSeat), and another user's is not read (the
		// engine's Activate turns our player away from a frame someone else uses before it calls the use). Null on the main
		// thread, which reads it all live.
		FrameUse::Facts ReadFacts(RE::TESObjectREFR* a_frame, const FrameUse::Seat* a_seat)
		{
			FrameUse::Facts facts;
			const auto      base = a_frame ? a_frame->GetObjectReference() : nullptr;
			const auto      furniture = base && base->GetFormType() == RE::ENUM_FORM_ID::kFURN ? base->As<RE::TESFurniture>() : nullptr;
			const auto      player = RE::PlayerCharacter::GetSingleton();
			if (!furniture || !player || !MarkersKnown()) {
				return facts;
			}
			static Runtime::Relocation<float*> upMin{ UPRIGHT_ANGLE_COSINE };
			facts.upMin = *upMin;
			facts.playerBusy = a_seat ? a_seat->busy : PlayerBusy(player);
			// TESObjectREFR::GetOrientation builds a non-actor's from its angle (NiMatrix3::FromEulerAnglesXYZ), and the
			// engine compares the z of its up axis: cos x times cos y.
			facts.up = std::cos(a_frame->data.angle.x) * std::cos(a_frame->data.angle.y);
			static REL::Relocation<bool (*)(const RE::TESFurniture*, std::uint32_t)>                          markerEnabled{ GET_MARKER_ENABLED };
			static Runtime::Relocation<RE::ActorHandle* (*)(RE::TESObjectREFR*, RE::ActorHandle*, std::uint32_t, bool)> markerUser{ GET_MARKER_USER };
			for (std::uint32_t i = 0; i < FURNITURE_MARKERS; ++i) {
				if (!markerEnabled(furniture, i)) {
					continue;
				}
				++facts.markers;
				RE::ActorHandle handle;
				const auto      user = markerUser(a_frame, &handle, i, true)->get();
				if (!user) {
					continue;
				}
				if (facts.used++ == 0) {
					facts.user = user->GetFormID();
					facts.userMarker = static_cast<int>(i);
					facts.userIsPlayer = user.get() == player;
					if (!a_seat) {
						const auto middle = user->currentProcess ? user->currentProcess->middleHigh : nullptr;
						const auto occupied = middle ? middle->occupiedFurniture.get() : nullptr;
						facts.userIn = (occupied && occupied.get() == a_frame) || PowerArmorFrameOf(user.get()).get() == a_frame;
					}
				}
			}
			static Runtime::Relocation<bool (*)(RE::TESObjectREFR*, RE::Actor*, bool)> usersOtherThan{ HAS_USERS_OTHER_THAN };
			static REL::Relocation<bool (*)(RE::TESObjectREFR*, bool)>             freeMarker{ HAS_FREE_MARKER };
			facts.othersThanPlayer = usersOtherThan(a_frame, player, false);
			facts.free = freeMarker(a_frame, true);
			return a_seat ? FrameUse::WithSeat(facts, *a_seat, a_frame->GetFormID()) : facts;
		}
	}

	FrameUse::Facts FrameUseOf(RE::TESObjectREFR* a_frame)
	{
		return ReadFacts(a_frame, nullptr);
	}

	namespace
	{
		// DescribeFrameUse with a_facts as read before (the use hook's, on the engine's seating thread), the rest read now.
		// Main thread.
		std::string DescribeFrameUseWith(RE::TESObjectREFR* a_frame, const FrameUse::Facts& a_facts)
		{
			const auto& facts = a_facts;
			const auto  holds = HoldsOf(a_frame);
			const auto  base = a_frame->GetObjectReference();
			const auto  root = a_frame->Get3D();
			const auto  owner = a_frame->GetOwner();
			return std::format("{:08X} base={:08X} {}: up={:.2f} (min {:.2f}) markers={} used={} user={:08X}{}{} othersThanPlayer={} free={} disabled={} 3d={} culled={} flags={:X} ownedBy={:08X} steal={}; {}",
				a_frame->GetFormID(), base ? base->GetFormID() : 0, FrameUse::Name(FrameUse::Judge(facts)), facts.up, facts.upMin, facts.markers, facts.used, facts.user, facts.userIsPlayer ? "(player)" : "",
				facts.used ? (facts.userIn ? "(in it)" : "(not in it)") : "", facts.othersThanPlayer, facts.free, a_frame->IsDisabled(), root != nullptr, root && root->GetAppCulled(), ExtraFlagsOf(a_frame),
				owner ? owner->GetFormID() : 0, a_frame->IsCrimeToActivate(), FrameUse::Describe(holds));
		}

		// A frame the use hook handed to the main thread by its form ID: null once it is gone.
		RE::TESObjectREFR* FrameById(std::uint32_t a_local)
		{
			const auto ref = a_local ? SaveGuard::LookUp<RE::TESObjectREFR>(a_local) : nullptr;
			return ref && !ref->IsDeleted() ? ref : nullptr;
		}
	}

	std::string DescribeFrameUse(RE::TESObjectREFR* a_frame)
	{
		if (!a_frame) {
			return "none";
		}
		return DescribeFrameUseWith(a_frame, FrameUseOf(a_frame));
	}

	std::string DescribePlayerUse()
	{
		const auto player = RE::PlayerCharacter::GetSingleton();
		if (!player) {
			return "no player";
		}
		const auto middle = player->currentProcess ? player->currentProcess->middleHigh : nullptr;
		const auto occupied = middle ? middle->occupiedFurniture.get() : nullptr;
		const auto worn = PowerArmorFrameOf(player);
		const auto last = player->lastUsedPowerArmor.get();
		const auto controls = RE::PlayerControls::GetSingleton();
		const auto layersOff = LayersWithActivateOff();
		return std::format("our player: sitState={} occupied={:08X} inPA={} wornFrame={:08X} lastFrame={:08X} activateInput={}{} inputBlocked={}", static_cast<int>(player->DoGetSitSleepState()),
			occupied ? occupied->GetFormID() : 0, InPowerArmor(player), worn ? worn->GetFormID() : 0, last ? last->GetFormID() : 0, layersOff.empty() ? "on" : "off by layers ", layersOff,
			controls && controls->blockPlayerInput);
	}

	namespace
	{
		constexpr REL::ID SET_MARKER_USED{ 0, 0, 2202567 };         // TESObjectREFR::SetMarkerUsed(uint, Actor&, bool used, bool force) (+55EB70)
		constexpr REL::ID FURNITURE_ACTIVATE{ 37704, 2198054, 2198054 };  // TESFurniture::Activate (+44CA40)
		constexpr REL::ID PLAYER_USE_FURNITURE{ 0, 0, 2232956 };    // the player's furniture use, which asks for a free marker (+D5D6B0)
		constexpr REL::ID PLAYER_ENTER_FURNITURE{ 0, 0, 2233039 };  // the player's furniture enter, which picks the animation (+D69B80)
		constexpr REL::ID SHOW_HUD_MESSAGE{ 1163005, 2222440, 2222440 };  // the HUD's corner message (+A37270)
		constexpr std::size_t CALL_STUB = 14;                 // what a write_call<5> takes of the trampoline (one per target)

		using UseFn = bool (*)(RE::PlayerCharacter*, RE::TESObjectREFR*);
		using MessageFn = void (*)(const char*, const char*, bool, bool);
		UseFn                   originalUse = nullptr;
		MessageFn               originalMessage = nullptr;
		// The use hook's counts are bumped on the engine's seating thread and read on the main one (DescribeFrameMends).
		std::atomic<std::uint32_t> seatsFreed{ 0 };
		std::atomic<std::uint32_t> framesStoodUp{ 0 };
		std::atomic<std::uint32_t> refusals{ 0 };
		std::atomic<std::uint32_t> keptOut{ 0 };          // our player kept out of a frame by the gate
		std::uint32_t              transfersKeptOut = 0;  // a frame's inventory closed again by the gate (main thread)
		std::atomic<std::uint32_t> enterRefusals{ 0 };
		std::atomic<std::uint32_t> lastFrame{ 0 };  // the frame our player last asked to get into, for the enter's message
		constexpr std::uint32_t    MAX_REFUSALS_LOGGED = 20;

		// TESFurniture::Activate let our player at a frame (nobody else uses it) and asks the engine to seat them: what
		// would turn them away is mended first (FrameUse::ChooseMend), and a refusal is logged with what the engine found.
		// On the engine's seating thread, beside the main one: of the frame it reads only what the engine's own Activate and
		// use read there (its angle and markers), our player's state from the main thread's last word (ShareSeat), and the
		// rest (the logs' descriptions, the frame's 3D moved to its new angle) is the main thread's (MainThread::Post).
		bool UseHook(RE::PlayerCharacter* a_player, RE::TESObjectREFR* a_ref)
		{
			const bool frame = a_player && a_ref && IsPowerArmorFrame(a_ref->GetObjectReference());
			if (frame && keepOut && keepOut(a_ref, FrameAsk::kEnter, nullptr)) {
				// Not seated, and no word from the engine: Activate returns true whatever the use answers (FrameUse.h).
				++keptOut;
				return false;
			}
			const auto local = a_ref ? a_ref->GetFormID() : 0;
			if (frame) {
				lastFrame = local;
				const auto seat = SeatWord();
				const auto facts = ReadFacts(a_ref, &seat);
				const auto mend = FrameUse::ChooseMend(facts);
				if (mend.Any()) {
					// Described as read here, before the mend; the rest of the description is read on the main thread.
					MainThread::Post([local, facts, mend] {
						const auto ref = FrameById(local);
						REX::INFO("Equipment: our player can't get into frame {} as it is; {}{}", ref ? DescribeFrameUseWith(ref, facts) : std::format("{:08X} (gone)", local),
							mend.standUp ? "standing it up" : "",
							mend.freeSeat ? (mend.standUp ? " and giving back the seat the engine still has as theirs" : "giving back the seat the engine still has as theirs") : "");
					});
				}
				if (mend.standUp) {
					// The engine's use asks the angle next, on this thread (GetOrientation); the frame's 3D is moved to it on
					// the main thread, which owns the scene graph.
					a_ref->data.angle.x = 0.0f;
					a_ref->data.angle.y = 0.0f;
					MainThread::Post([local] {
						if (const auto ref = FrameById(local)) {
							ref->Update3DPosition(true);
						}
					});
					++framesStoodUp;
				}
				if (mend.freeSeat && facts.userMarker >= 0) {
					// What the engine's own use does to the frame's markers as it seats our player, on this thread.
					static Runtime::Relocation<void (*)(RE::TESObjectREFR*, std::uint32_t, RE::Actor&, bool, bool)> setMarkerUsed{ SET_MARKER_USED };
					setMarkerUsed(a_ref, static_cast<std::uint32_t>(facts.userMarker), *a_player, false, true);
					++seatsFreed;
				}
			}
			const bool seated = originalUse(a_player, a_ref);
			if (frame && !seated && refusals.fetch_add(1) < MAX_REFUSALS_LOGGED) {
				MainThread::Post([local] {
					const auto ref = FrameById(local);
					REX::INFO("Equipment: the engine did not let our player into frame {}; {}", ref ? DescribeFrameUse(ref) : std::format("{:08X} (gone)", local), DescribePlayerUse());
				});
			}
			return seated;
		}

		// The player's furniture enter found no animation to get them in (FrameUse.h): what it says, and the frame they
		// last asked for. Not necessarily on the main thread: what it says is copied, and described there.
		void EnterMessageHook(const char* a_text, const char* a_sound, bool a_throttle, bool a_warning)
		{
			if (enterRefusals.fetch_add(1) < MAX_REFUSALS_LOGGED) {
				MainThread::Post([text = std::string{ a_text ? a_text : "" }, last = lastFrame.load()] {
					const auto player = RE::PlayerCharacter::GetSingleton();
					const auto race = player ? player->race : nullptr;
					const auto frame = last ? RE::TESForm::GetFormByID(last) : nullptr;
					const auto ref = frame ? frame->As<RE::TESObjectREFR>() : nullptr;
					REX::INFO("Equipment: no animation gets our player into furniture (\"{}\"); race {:08X}, inPA={}, last frame {}", text, race ? race->GetFormID() : 0,
						player && InPowerArmor(player), ref ? DescribeFrameUse(ref) : "none");
				});
			}
			originalMessage(a_text, a_sound, a_throttle, a_warning);
		}

		// The call at a_function + a_offset, if it calls a_target as 1.11.240 has it, or another plugin's hook of a_target
		// (ours then goes in front of it and calls it).
		std::optional<std::uintptr_t> CallAt(const REL::ID& a_function, std::size_t a_offset, const REL::ID& a_target, std::string_view a_what)
		{
			const auto function = Runtime::TryAddress(a_function);
			const auto target = Runtime::TryAddress(a_target);
			if (!function || !target) {
				return std::nullopt;  // a runtime without either (Runtime.h)
			}
			const auto site = HookChain::Site(a_function.id(), a_offset, *target);
			if (!HookChain::Note(HookChain::AtCall(site, *target), a_what)) {
				return std::nullopt;
			}
			return site;
		}

		// Our player opened a frame's inventory (Transfer): the container menu's own messages are hooked in its vtable
		// (the menu is never looked up through the UI: OpenMenus). As it is shown, on the UI's thread, a copy our player is
		// kept out of (by its handle, from the main thread's last word: SetTransfersKeptOut) has the menu closed at once,
		// in the same pass of the UI's messages, before anything can be moved into it: items left in a copy go with it.
		// Its target is asked of the gate on the main thread too, which tells our player whose it is and closes a menu the
		// UI's thread did not (a copy placed that very frame).
		constexpr std::size_t PROCESS_MESSAGE_INDEX = 0x03;
		using ProcessMessageFn = RE::UI_MESSAGE_RESULTS (*)(RE::IMenu*, RE::UIMessage&);
		ProcessMessageFn                 originalContainerMessage = nullptr;
		std::mutex                       keptOutLock;
		std::vector<RE::ObjectRefHandle> transfersKeptOutNow;  // the copies our player is kept out of
		std::atomic<std::uint32_t>       transfersClosedAtShow{ 0 };
		std::atomic<bool>                containerRedraw{ false };  // the open menu is to draw its lists again (RedrawContainerMenu)

		bool KeptOutNow(const RE::ObjectRefHandle& a_target)
		{
			std::scoped_lock l{ keptOutLock };
			return static_cast<bool>(a_target) && std::ranges::find(transfersKeptOutNow, a_target) != transfersKeptOutNow.end();
		}

		void HideContainerMenu()
		{
			if (const auto queue = RE::UIMessageQueue::GetSingleton()) {
				queue->AddMessage(RE::ContainerMenu::MENU_NAME, RE::UI_MESSAGE_TYPE::kHide);
			}
		}

		// Closed once the UI may be written to (Hud::IsSettled), asked again each frame for a while, while it is open.
		void CloseTransfer(std::uint32_t a_tries)
		{
			if (!OpenMenus::Open(OpenMenus::Menu::kContainer)) {
				return;
			}
			if (!Hud::IsSettled()) {
				if (a_tries < 120) {
					MainThread::Post([a_tries] { CloseTransfer(a_tries + 1); });
				}
				return;
			}
			HideContainerMenu();
		}

		void CheckTransfer(RE::ObjectRefHandle a_target, bool a_closed)
		{
			const auto ref = a_target.get();
			if (!ref || !keepOut || !IsPowerArmorFrame(ref->GetObjectReference()) || !keepOut(ref.get(), FrameAsk::kTransfer, nullptr)) {
				return;
			}
			++transfersKeptOut;
			if (!a_closed) {
				CloseTransfer(0);
			}
		}

		// The container menu, open on a container that is deleted or disabled under it (a friend scraps the piece our copy
		// stands for, a copy made again, a body cleaned up): the game leaves the menu open on the gone reference, and what
		// our player puts in it then is gone with it (a friend's 10mm stored into a scrapped copy, the rig, 2026-12-09). So
		// the menu is watched every frame it is open, whoever removes its container and however, and closed the frame its
		// container goes. Each show and hide of the menu is numbered (menuShows): the watch of an earlier one stops.
		std::atomic<std::uint32_t> menuShows{ 0 };
		std::atomic<std::uint32_t> menusClosedOnGone{ 0 };

		// Whose settler the menu is open on, judged on the main thread each frame of the watch below, read by the move guard on the
		// UI's: the show it was judged for in the high half, and whether the host's settler's copy (NpcSync::HostsSettlerHere) in bit 0.
		std::atomic<std::uint64_t> settlerJudged{ 0 };

		void WatchMenuTarget(RE::ObjectRefHandle a_target, std::uint32_t a_show, std::uint32_t a_frames)
		{
			if (menuShows.load() != a_show) {
				return;  // the menu was hidden, or shown again for another container: a newer watch has it
			}
			// Until the menu is counted open (OpenMenus may lag its show by a frame or two), and for good once it is shut.
			if (!OpenMenus::Open(OpenMenus::Menu::kContainer)) {
				if (a_frames < 60) {
					MainThread::Post([a_target, a_show, a_frames] { WatchMenuTarget(a_target, a_show, a_frames + 1); });
				}
				return;
			}
			const auto ref = a_target.get();
			if (ref && !ref->IsDeleted() && !ref->IsDisabled()) {
				const auto actor = ref->As<RE::Actor>();
				settlerJudged.store((std::uint64_t{ a_show } << 32) | (actor && NpcSync::HostsSettlerHere(actor) ? 1u : 0u) |
				                    (actor && WorkshopSync::IsFriendsRack(*actor) ? 2u : 0u));
				MainThread::Post([a_target, a_show] { WatchMenuTarget(a_target, a_show, 60); });
				return;
			}
			if (!Hud::IsSettled()) {
				MainThread::Post([a_target, a_show, a_frames] { WatchMenuTarget(a_target, a_show, a_frames); });
				return;
			}
			menuShows.fetch_add(1);  // closed once: this watch ends here
			HideContainerMenu();
			++menusClosedOnGone;
			REX::INFO("Equipment: the container menu was open on {:08X}, which is {}: the menu is closed, so nothing is put into it and lost",
				ref ? ref->GetFormID() : 0, !ref ? "gone" : ref->IsDeleted() ? "deleted" : "disabled");
		}

		// The container menu draws its two lists from the inventories when it opens and again after a transfer it makes
		// itself (or as the player switches between them); an item put in or taken out from outside the menu (a gift's copy,
		// a take granted or held back) is only drawn at the next of those. So the menu's own code draws both lists again
		// when asked (UpdateList, as the engine itself calls it after a transfer), on the UI's thread, from two places of its
		// own: its frame (AdvanceMovie, hooked below) and a message of ours (kUpdate, posted through the UI's queue, which
		// lands in the message hook above; the queue is the way the plugin closes the menu too). Whichever comes first takes
		// the request. The hook on the frame alone never drew on a rig (0.10.0, redraws=0 on both games with everything
		// else of the menu working), and the message hook is the one proven to run there; each step logs its first few.
		constexpr std::size_t ADVANCE_MOVIE_INDEX = 0x04;
		using AdvanceMovieFn = void (*)(RE::IMenu*, float, std::uint64_t);
		AdvanceMovieFn             originalContainerAdvance = nullptr;
		std::atomic<std::uint32_t> containerRedraws{ 0 };   // lists drawn again
		std::atomic<std::uint32_t> redrawRequests{ 0 };    // RedrawContainerMenu calls with the hook in
		std::atomic<std::uint32_t> redrawsOnFrame{ 0 };    // drawn from the frame hook
		std::atomic<std::uint32_t> redrawsOnMessage{ 0 };  // drawn from the message hook
		std::atomic<std::uint32_t> redrawsHeld{ 0 };       // a frame or message that left the request waiting (the quantity box)
		std::atomic<std::uint32_t> redrawsCleared{ 0 };    // requests dropped at the menu's show or hide
		std::atomic<std::uint32_t> requestsClosed{ 0 };    // requests made while the book said no container menu was open
		std::atomic<std::uint32_t> containerFrames{ 0 };   // frames the frame hook saw
		std::atomic<std::uint32_t> updateMessages{ 0 };    // kUpdate messages the message hook saw
		std::atomic<bool>          redrawWaiting{ false }; // a request has been held at least once (one held line per request)

		// The first few of each step are logged, then counted only (DescribeContainerRedraw).
		constexpr std::uint32_t REDRAW_LOGGED = 8;
		std::atomic<std::uint32_t> requestsLogged{ 0 }, heldLogged{ 0 }, drawnLogged{ 0 }, closedLogged{ 0 }, clearedLogged{ 0 };
		bool                       LogFew(std::atomic<std::uint32_t>& a_logged) { return a_logged.fetch_add(1) < REDRAW_LOGGED; }

		// Whether the menu's quantity box (how many of a stack to move: a clip of the menu's own movie, shown by it) is up.
		// The transfer it ends in names its item by the item's place in the list, which drawing the list again can change
		// (a copy put in sorts before it): so no redraw while it is up; the request waits for it to close. A movie without
		// the clip (a UI mod's) has no box to wait for. The vanilla movie never hides the clip: it stays visible and is
		// faded out to alpha 0 (a rig, 0.10.0: visible=true alpha=0.00 with no box up), so the box is up only when it is
		// visible and its alpha is above 0. CommonLibF4 knows no other sign of it (no flag on the menu or the clip; the
		// menu's messageBoxIsActive is for its message boxes) and none of a transfer under way (DoItemTransfer is one call
		// at the box's confirm). Fails open: anything that can't be read, or reads oddly (alpha not a number), is no box,
		// and the lists are drawn. a_why gets what was read and what it was taken for, for the log.
		bool QuantityBoxShowing(RE::ContainerMenu* a_menu, std::string& a_why)
		{
			const auto& box = a_menu->quantityMenu_mc;
			if (!box || !box->IsDisplayObject()) {
				a_why = box ? "quantity box not a display object: drawn" : "no quantity box: drawn";
				return false;
			}
			Scaleform::GFx::Value::DisplayInfo info{};  // zeroed: a field the read leaves unset reads as hidden
			if (!box->GetDisplayInfo(&info)) {
				a_why = "quantity box unreadable: drawn";
				return false;
			}
			const bool   visible = info.GetVisible();
			const double alpha = info.GetAlpha();
			const bool   up = visible && alpha > 0.0;  // false for NaN
			a_why = std::format("quantity box visible={} alpha={:.2f}: {}", visible, alpha, up ? "up, held" : "down, drawn");
			return up;
		}

		// The request, taken on the UI's thread in the menu's own code (its frame or its message): the flag is taken only
		// once the box is down, so a request made after it is taken waits for the next frame, and a change made while the
		// lists are drawn is drawn then.
		void RedrawNow(RE::ContainerMenu* a_menu, std::string_view a_from, std::atomic<std::uint32_t>& a_drawn)
		{
			if (!containerRedraw.load()) {
				return;
			}
			std::string why;
			if (QuantityBoxShowing(a_menu, why)) {
				++redrawsHeld;
				if (!redrawWaiting.exchange(true) && LogFew(heldLogged)) {
					REX::INFO("Equipment: the container menu's redraw waits ({}): {}", a_from, why);
				}
				return;
			}
			if (!containerRedraw.exchange(false)) {
				return;
			}
			// Each side is built afresh from what its holder really holds. UpdateList (+103EC30, ID 2248611) builds a side
			// in full (+A566D0, ID 2222869: every stack of the holder's inventory list, under its lock) only when the side's
			// partial list is empty. Otherwise it builds only the items on that list, which the engine's own inventory
			// messages fill (kInventoryUpdate with an item, ProcessMessage +103CB60), and empties it. Two gifts put in at
			// once ask for one redraw, and the second's message could come after it: that redraw drew the first gift only,
			// and the second showed at the player's next category switch (a rig, 0.31.0, a gun and a dress in a mailbox, 4
			// of 4 opens). Both lists are only touched on the UI's thread, where this runs. An item a message names later
			// is built again, as a changed one, at the next UpdateList.
			a_menu->partialContainerUpdateList.clear();
			a_menu->partialPlayerUpdateList.clear();
			a_menu->UpdateList(true);
			a_menu->UpdateList(false);
			// UpdateList (+103EC30, ID 2248611) rebuilds only the lists' data; the list on screen is drawn from it only when the
			// movie is told to. The engine does both, every time: the menu's show (ProcessMessage +103CB60, at +103CCD7), its
			// own transfers (+103FAA0, at +103FD6A) and a category switch (ContainerMenuBase::Call +A54560, at +A549A9) all
			// follow UpdateList with the movie's InvalidateLists, and the show and the transfer then with
			// UpdateEncumbranceAndCaps (vtable slot 0x1E) for both sides, caps difference 0. Without it a gift put in after
			// the show was in the data but not on screen until a category switch.
			if (a_menu->menuObj.IsObject()) {
				a_menu->menuObj.Invoke("InvalidateLists");
			}
			a_menu->UpdateEncumbranceAndCaps(false, 0);
			a_menu->UpdateEncumbranceAndCaps(true, 0);
			++containerRedraws;
			++a_drawn;
			const bool waited = redrawWaiting.exchange(false);
			if (LogFew(drawnLogged)) {
				REX::INFO("Equipment: the container menu drew its lists again ({}, {}; {}; redraws={} frames={} messages={})", a_from, waited ? "after waiting" : "at once", why,
					containerRedraws.load(), containerFrames.load(), updateMessages.load());
			}
		}

		void ContainerAdvanceHook(RE::IMenu* a_menu, float a_timeDelta, std::uint64_t a_time)
		{
			if (containerFrames.fetch_add(1) == 0) {
				REX::INFO("Equipment: the container menu's first frame seen (its frame hook runs)");
			}
			RedrawNow(static_cast<RE::ContainerMenu*>(a_menu), "frame", redrawsOnFrame);
			originalContainerAdvance(a_menu, a_timeDelta, a_time);
		}

		RE::UI_MESSAGE_RESULTS ContainerMessageHook(RE::IMenu* a_menu, RE::UIMessage& a_message)
		{
			const auto result = originalContainerMessage(a_menu, a_message);
			if (a_message.type == RE::UI_MESSAGE_TYPE::kUpdate) {
				if (updateMessages.fetch_add(1) == 0) {
					REX::INFO("Equipment: the container menu's first update message seen (its message hook runs)");
				}
				RedrawNow(static_cast<RE::ContainerMenu*>(a_menu), "message", redrawsOnMessage);
			}
			if (a_message.type == RE::UI_MESSAGE_TYPE::kHide) {
				menuShows.fetch_add(1);  // its container's watch (WatchMenuTarget) ends with it
			}
			if (a_message.type == RE::UI_MESSAGE_TYPE::kHide || a_message.type == RE::UI_MESSAGE_TYPE::kShow) {
				// A redraw asked of a menu isn't owed to the next: a menu just shown draws its own lists, a hidden one is gone.
				if (containerRedraw.exchange(false)) {
					++redrawsCleared;
					redrawWaiting = false;
					if (LogFew(clearedLogged)) {
						REX::INFO("Equipment: a container menu redraw asked before the menu's {} is dropped", a_message.type == RE::UI_MESSAGE_TYPE::kShow ? "show" : "hide");
					}
				}
			}
			if (a_message.type == RE::UI_MESSAGE_TYPE::kShow) {
				const auto target = static_cast<RE::ContainerMenu*>(a_menu)->containerRef;
				// Only the handle is compared here: no game object is read off the main thread.
				const bool closed = KeptOutNow(target) && Hud::IsSettled();
				if (closed) {
					HideContainerMenu();
					++transfersClosedAtShow;
				}
				MainThread::Post([target, closed] { CheckTransfer(target, closed); });
				if (!closed) {
					const auto show = menuShows.fetch_add(1) + 1;
					MainThread::Post([target, show] { WatchMenuTarget(target, show, 0); });
				}
				if (!closed && !Trades::IsBox(target)) {  // the window our player gives a friend something in is no container of the world
					WorldSync::OnMenuShown(target);  // what waits for it goes in now, as when it loads (a chest rolls as it opens)
					Storage::OnMenuShown(target);  // a friend's storage: its true copy shown in ours
					Gifts::OnMenuShown(target);    // the gifts lying in it shown in our copy
				}
			}
			return result;
		}

		// A move into or out of the open menu's container once that container is deleted or disabled (a friend scrapped the
		// piece our copy stands for, a copy made again): refused. Nothing in the engine watches the menu's target: each of
		// its moves resolves containerRef (+0x428) by its handle, which a deleted reference not yet freed still answers, and
		// moves the item into it, gone with it (the rig: a 10mm stored into a scrapped copy, 1 -> 0, no line in the log).
		// Closing the menu is the main thread's watch (the menu's own show); this is for a move in the same frame as the
		// scrap. All three of the menu's moves go through one function, ContainerMenu's item move (+103D910, ID 2248607):
		// DoItemTransfer's (one item, +103EE80 at +103EF9E), the take-all's (+103F7F0 at +103FA1B) and the store-all-junk's
		// (+103FAA0 at +103FC9C). It answers 0 when its lookup of the container (+103D977) finds none, and every caller then moves
		// nothing more (the take-all and store-all loops stop at 0), so a refused move answers 0 as well. On the UI's
		// thread, where the engine reads and changes the same container: only its flags are read here.
		constexpr REL::ID     MOVE_ITEM{ 2248607 };         // ContainerMenu's item move (+103D910)
		constexpr REL::ID     DO_ITEM_TRANSFER{ 2248612 };  // ContainerMenu::DoItemTransfer (+103EE80), vtable slot 0x15
		constexpr REL::ID     TAKE_ALL{ 2248619 };          // ContainerMenu's take-all (+103F7F0)
		constexpr REL::ID     STORE_ALL_JUNK{ 2248620 };    // ContainerMenu's store-all-junk (+103FAA0)
		constexpr std::size_t DO_ITEM_TRANSFER_CALL = 0x11E;
		constexpr std::size_t TAKE_ALL_CALL = 0x22B;
		constexpr std::size_t STORE_ALL_JUNK_CALL = 0x1FC;
		constexpr std::uint32_t TRANSFERS_REFUSED_LOGGED = 8;

		using MoveItemFn = std::uint32_t (*)(RE::ContainerMenu*, const void*, std::uint32_t, bool);
		MoveItemFn                 originalMoveItem = nullptr;
		std::atomic<std::uint32_t> transfersRefusedOnGone{ 0 };  // moves refused: the menu's container deleted or disabled
		std::uint32_t              moveSitesHooked = 0;
		std::atomic<std::uint32_t> settlerMovesRefused{ 0 };  // moves refused: the menu open on our copy of the host's settler
		std::atomic<std::uint32_t> settlerToldShow{ 0 };      // the show the player was last told so for

		// The item an entry of the container menu's lists stands for; null: the inventory has it no more. The item move (+103D910,
		// ID 2248607) gets it the same way first: it asks for the item of the entry's handle (+347C10, ID 2194009), and takes its object.
		// What it answers with lies in the inventory's own array: read at once, and asked for anew for each entry.
		const RE::TESForm* MovedItem(const void* a_entry)
		{
			const auto inventories = RE::BGSInventoryInterface::GetSingleton();
			const auto entry = static_cast<const RE::InventoryUserUIInterfaceEntry*>(a_entry);
			const auto item = inventories && entry ? inventories->RequestInventoryItem(entry->invHandle.id) : nullptr;
			return item ? item->object : nullptr;
		}

		std::uint32_t MoveItemHook(RE::ContainerMenu* a_menu, const void* a_entry, std::uint32_t a_count, bool a_fromContainer)
		{
			const auto ref = a_menu ? a_menu->containerRef.get() : nullptr;
			if (ref && (ref->IsDeleted() || ref->IsDisabled())) {
				if (transfersRefusedOnGone.fetch_add(1) < TRANSFERS_REFUSED_LOGGED) {
					REX::INFO("Equipment: a move {} the container menu's {:08X} refused: it is {} (nothing goes into it or comes out of it to be lost)",
						a_fromContainer ? "out of" : "into", ref->GetFormID(), ref->IsDeleted() ? "deleted" : "disabled");
				}
				return 0;
			}
			if (!ref) {
				return originalMoveItem(a_menu, a_entry, a_count, a_fromContainer);
			}
			// The copy of the host's settler: an item put in would go with the copy, and one taken out would be had twice. One made at
			// runtime is refused too until the main thread has judged it (the menu's first frame or two).
			if (ref->As<RE::Actor>()) {
				const auto judged = settlerJudged.load();
				const auto show = menuShows.load();
				const bool known = static_cast<std::uint32_t>(judged >> 32) == show;
				if (!known && (ref->GetFormID() >> 24) == 0xFF) {
					return 0;
				}
				if (known && (judged & 2) != 0) {
					REX::INFO("Equipment: a move {} the container menu's {:08X} refused: our copy of a friend's armor rack", a_fromContainer ? "out of" : "into", ref->GetFormID());
					return 0;
				}
				if (known && (judged & 1) != 0) {
					if (settlerMovesRefused.fetch_add(1) < TRANSFERS_REFUSED_LOGGED) {
						REX::INFO("Equipment: a move {} the container menu's {:08X} refused: our copy of the host's settler", a_fromContainer ? "out of" : "into", ref->GetFormID());
					}
					if (settlerToldShow.exchange(show) != show) {
						Hud::Notify(Text::Get("workshop.shared.no_settler_trade"));  // once a window
					}
					return 0;
				}
			}
			// Trades' own container: only while its window is open (a move as it is emptied would be lost with it).
			return Trades::Move(a_menu->containerRef, [&] {
				// A container of shared storage its owner shut to our player: 0, as above, and take all stops there (StorageGuard.h).
				std::uint32_t moved = 0;
				(void)StorageGuard::Through(ref.get(), [&] { moved = originalMoveItem(a_menu, a_entry, a_count, a_fromContainer); }, [&] { return MovedItem(a_entry); });
				return moved;
			});
		}

		void InstallMoveGuard()
		{
			auto& trampoline = REL::GetTrampoline();
			if (trampoline.free_size() < CALL_STUB) {
				REX::WARN("Equipment: no room to guard the container menu's moves ({} bytes free); left as it is", trampoline.free_size());
				return;
			}
			// The three moves share the hook and so one original (HookChain::Pick). It is the game's item move while any still
			// calls it (a move another plugin patched is left to it), or else the one plugin hook all three reach (ours then calls it).
			const std::array<std::uintptr_t, 3> sites{ HookChain::Site(DO_ITEM_TRANSFER.id(), DO_ITEM_TRANSFER_CALL, MOVE_ITEM.address()),
				HookChain::Site(TAKE_ALL.id(), TAKE_ALL_CALL, MOVE_ITEM.address()), HookChain::Site(STORE_ALL_JUNK.id(), STORE_ALL_JUNK_CALL, MOVE_ITEM.address()) };
			std::array<HookChain::Found, 3> found{};
			for (std::size_t i = 0; i < sites.size(); ++i) {
				found[i] = HookChain::AtCall(sites[i], MOVE_ITEM.address());
			}
			const auto pick = HookChain::Pick(found, MOVE_ITEM.address());
			for (std::size_t i = 0; i < sites.size(); ++i) {
				if (HookChain::Joins(found[i], pick)) {
					HookChain::Note(found[i], "Equipment: the container menu's item move");
					const auto original = reinterpret_cast<MoveItemFn>(trampoline.write_call<5>(sites[i], &MoveItemHook));
					if (!originalMoveItem) {
						originalMoveItem = original;
					}
					++moveSitesHooked;
				}
			}
			if (moveSitesHooked < 3) {
				REX::WARN("Equipment: {} of the container menu's 3 moves call its item move where 1.11.240 does (another plugin's patch?); the others are not guarded", moveSitesHooked);
			}
		}

	}

	void RedrawContainerMenu()
	{
		if (!originalContainerAdvance) {
			if (LogFew(requestsLogged)) {
				REX::WARN("Equipment: the container menu asked to draw its lists again before its hooks are in; nothing drawn");
			}
			return;
		}
		// The request is kept whatever the book of open menus says (a request a menu doesn't take is dropped at the next
		// menu's show); the message is posted only to an open menu, as the plugin's hide is.
		containerRedraw = true;
		const auto n = redrawRequests.fetch_add(1) + 1;
		const bool open = OpenMenus::Open(OpenMenus::Menu::kContainer);
		const bool settled = Hud::IsSettled();
		const auto queue = RE::UIMessageQueue::GetSingleton();
		const bool posted = open && settled && queue;
		if (posted) {
			queue->AddMessage(RE::ContainerMenu::MENU_NAME, RE::UI_MESSAGE_TYPE::kUpdate);
		}
		if (!open) {
			++requestsClosed;
			if (LogFew(closedLogged)) {
				REX::INFO("Equipment: the container menu asked to draw its lists again (#{}) while the book says none is open: no message; the frame hook takes it if one is", n);
			}
		} else if (LogFew(requestsLogged)) {
			REX::INFO("Equipment: the container menu asked to draw its lists again (#{}): message {} (settled={}); frames seen so far {}", n, posted ? "posted" : "not posted", settled,
				containerFrames.load());
		}
	}

	std::uint32_t ContainerMenuRedraws()
	{
		return containerRedraws;
	}

	std::string DescribeContainerRedraw()
	{
		return std::format("redraws={} redrawRequests={} redrawsOnFrame={} redrawsOnMessage={} redrawsHeld={} redrawsCleared={} requestsClosed={} menuFrames={} updateMessages={} transfersRefusedOnGone={}",
			containerRedraws.load(), redrawRequests.load(), redrawsOnFrame.load(), redrawsOnMessage.load(), redrawsHeld.load(), redrawsCleared.load(), requestsClosed.load(),
			containerFrames.load(), updateMessages.load(), transfersRefusedOnGone.load());
	}

	void CloseContainerMenu()
	{
		CloseTransfer(0);
	}

	void InstallFrameGate()
	{
		if (originalContainerMessage) {
			return;
		}
		const auto slot = RE::VTABLE::ContainerMenu[0].address() + sizeof(void*) * PROCESS_MESSAGE_INDEX;
		HookChain::Note(HookChain::AtSlot(*reinterpret_cast<const std::uintptr_t*>(slot), 0), "Equipment: the container menu's messages");
		originalContainerMessage = *reinterpret_cast<ProcessMessageFn*>(slot);
		REL::WriteSafeData(slot, reinterpret_cast<std::uintptr_t>(&ContainerMessageHook));
		const auto advance = RE::VTABLE::ContainerMenu[0].address() + sizeof(void*) * ADVANCE_MOVIE_INDEX;
		HookChain::Note(HookChain::AtSlot(*reinterpret_cast<const std::uintptr_t*>(advance), 0), "Equipment: the container menu's update");
		originalContainerAdvance = *reinterpret_cast<AdvanceMovieFn*>(advance);
		REL::WriteSafeData(advance, reinterpret_cast<std::uintptr_t>(&ContainerAdvanceHook));
		InstallMoveGuard();
		REX::INFO("Equipment: the container menu watched (a friend's frame's Transfer; its lists drawn again on a gift's change): vtable {:X}, message slot {} and frame slot {} hooked; {} of 3 moves guarded",
			RE::VTABLE::ContainerMenu[0].address(), PROCESS_MESSAGE_INDEX, ADVANCE_MOVIE_INDEX, moveSitesHooked);
	}

	void InstallFrameUse()
	{
		if (originalUse) {
			return;
		}
		// FrameUse's offsets are 1.11.240's: a runtime given these IDs needs the two calls read again too.
		static const Runtime::Feature feature{ "Equipment: power armor entry", { FURNITURE_ACTIVATE, PLAYER_USE_FURNITURE, PLAYER_ENTER_FURNITURE, SHOW_HUD_MESSAGE,
			SET_MARKER_USED } };
		if (!feature.On()) {
			return;
		}
		auto& trampoline = REL::GetTrampoline();
		if (trampoline.free_size() < 2 * CALL_STUB) {
			REX::WARN("Equipment: no room to watch power armor entry ({} bytes free); left as it is", trampoline.free_size());
			return;
		}
		if (const auto site = CallAt(FURNITURE_ACTIVATE, FrameUse::USE_CALL, PLAYER_USE_FURNITURE, "Equipment: TESFurniture::Activate's furniture use")) {
			originalUse = reinterpret_cast<UseFn>(trampoline.write_call<5>(*site, &UseHook));
		} else {
			REX::WARN("Equipment: TESFurniture::Activate doesn't call the player's furniture use where 1.11.240 does (another plugin's patch?); frames are not mended");
		}
		if (const auto site = CallAt(PLAYER_ENTER_FURNITURE, FrameUse::ENTER_MESSAGE_CALL, SHOW_HUD_MESSAGE, "Equipment: the furniture enter's message")) {
			originalMessage = reinterpret_cast<MessageFn>(trampoline.write_call<5>(*site, &EnterMessageHook));
		} else {
			REX::WARN("Equipment: the player's furniture enter doesn't show its message where 1.11.240 does; its refusals are not logged");
		}
		REX::INFO("Equipment: power armor entry watched (use {}, enter message {})", originalUse != nullptr, originalMessage != nullptr);
	}

	void SetFrameGate(FrameGate a_gate)
	{
		keepOut = a_gate;
	}

	void SetTransfersKeptOut(std::vector<RE::ObjectRefHandle> a_handles)
	{
		std::scoped_lock l{ keptOutLock };
		transfersKeptOutNow = std::move(a_handles);
	}

	std::string DescribeFrameMends()
	{
		return std::format("seatsFreed={} framesStoodUp={} refusals={} enterRefusals={} keptOut={} transfersKeptOut={} transfersClosedAtShow={} menusClosedOnGone={}", seatsFreed.load(),
			framesStoodUp.load(), refusals.load(), enterRefusals.load(), keptOut.load(), transfersKeptOut, transfersClosedAtShow.load(), menusClosedOnGone.load());
	}
}

// The engine's animated climb into a frame and out of it, run step by step on a puppet (the dev channel's paclimb). See
// Equipment.h, ClimbSetUp.
namespace Equipment
{
	namespace
	{
		struct ClimbWatch
		{
			std::uint32_t actor = 0;
			std::uint32_t frame = 0;
			std::string   last;  // the states as last logged
			// The exit begun (ClimbOutBegin) and when: its step waits for the frame's 3D, at most CLIMB_STEP_WAIT.
			std::optional<std::chrono::steady_clock::time_point> exitBegun;
			// Sitting in the frame at state 6 since (the finish seats an actor at level 0 in its frame, +98B8C0 calling Actor vfunc
			// 0xCD, +C62820): the interaction exit action performed at once, then forced if still seated, each said.
			std::optional<std::chrono::steady_clock::time_point> seated;
			int                                                  getUpStep = 0;  // 0 none, 2 exit action, 3 quick stop
			std::string                                          packageSeen;    // its package as last logged while seated
			// Held for the furniture (Puppets::Hold) from the start of the way in until it is in (state 2) or out (state 7): our
			// update neither puts it at its target nor keeps the enter or exit clip's own movement from it, so the clip carries
			// it into the frame and back out (rig run 4: put at the entry point every frame, it climbed at thin air).
			bool held = false;
			// The way in got as far as the sit machine (sit state 1 or 2 seen): a sit state of 0 again before state 2 is a way in
			// broken off (rig run 5: 1 in 8, sit 2 to 0 and state 7 after 4 s, on the front side of the frame).
			bool sat = false;
			std::chrono::steady_clock::time_point nextWhere{};  // the next "where" line on the way in
			// The entry point the marker gave (ClimbSetUp).
			std::optional<Puppets::Motion> entry;
		};
		ClimbWatch climbWatch;
		constexpr auto CLIMB_STEP_WAIT = std::chrono::seconds(5);
		constexpr auto CLIMB_GETUP_WAIT = std::chrono::milliseconds(5000);
		constexpr auto CLIMB_WHERE_EVERY = std::chrono::milliseconds(250);
		// ActionInteractionExit (AACT 0002248D in Fallout4.esm, default object 0x8B): the action that plays a furniture's exit.
		constexpr std::uint32_t INTERACTION_EXIT = 0x0002248D;

		// Who sets a climbing actor's sit state (rig runs 5 to 7: about 1 way in of 15 ends 4.1 s in, sit 2 to 0 and its furniture
		// gone, with no line of ours between). Every change goes through ActorState's SetSitSleepState, slot 35 of Actor's
		// ActorState vtable (+2568F78): +CB12B0 (ID 2230495), whose case 0 clears interactingState (0C:18, as CommonLibF4 has
		// it), from which DoGetSitSleepState (slot 36, +CB13F0, ID 2230496) makes the sit state with the occupied furniture. Hooked there for the climb only (Actor's vtable: a stand-in's
		// class; PlayerCharacter's has the same function and is left alone). Each call for the watched actor logs the
		// state asked for and the return addresses above it, as game RVAs, so the caller is named.
		constexpr std::size_t    SET_SIT_INDEX = 35;
		constexpr REL::ID        ACTOR_STATE_VTABLE{ 519904 };  // Actor's ActorState vtable (+2568F78)
		using SetSitFn = std::uint64_t (*)(RE::ActorState*, std::int32_t);
		SetSitFn                      originalSetSit = nullptr;
		std::atomic<RE::ActorState*>  sitWatched{ nullptr };  // only compared, never read through
		std::atomic<std::uint32_t>    sitWatchedId{ 0 };

		std::uint64_t SetSitHook(RE::ActorState* a_this, std::int32_t a_state)
		{
			if (a_this && a_this == sitWatched.load(std::memory_order_relaxed)) {
				void*      frames[10]{};
				const auto seen = RtlCaptureStackBackTrace(1, 10, frames, nullptr);
				const auto base = reinterpret_cast<std::uintptr_t>(REX::W32::GetModuleHandleW(nullptr));
				std::string from;
				for (unsigned short i = 0; i < seen; ++i) {
					const auto at = reinterpret_cast<std::uintptr_t>(frames[i]);
					from += at > base && at - base < 0x4000000 ? std::format(" +{:X}", at - base) : std::string(" (not the game's)");
				}
				REX::INFO("Equipment: climb {:08X}: sit state set to {} on thread {}, from{}", sitWatchedId.load(std::memory_order_relaxed), a_state,
					REX::W32::GetCurrentThreadId(), from);
			}
			return originalSetSit(a_this, a_state);
		}

		// The game's warp after failed paths, off for a climbing actor. Rig run 9 named what broke off the ways in: SetSitHook
		// saw the sit cleared by StopInteractingQuick (+CDC2F9) from the actor's move (+C61100, ID 2229712, which ends a
		// furniture interaction when the actor is in one), called by the handler of MovementMessageWarpToLocation (+C9E0A0, ID
		// 2230320, registered for that message by +CBA7A0, ID 2230665) as the actor's queued movement messages ran (+DC9150, ID
		// 2234395). The message comes from the movement planner's warp agent (MovementPlannerAgentWarp): its IMovementSetWarp
		// part counts path failures in a row (+DD68B0, ID 2234690, against iWarpMaxPathFailureCount:Pathfinding) and warps the
		// actor to its goal, unless its byte +0xA1 is set. The engine sets that byte (the agent's +0xC1) from the
		// NoPathFailureWarping_DO keyword as the agent is attached (+DD5E30, ID 2234683, through +C5BBD0, ID 2229636). A stand-in
		// is placed by us, never warped by the engine, so the byte is set here on the actor's own agent, found as the engine
		// finds it (+C9DFE0, ID 2230317): the movement controller's interface query, slot 3, for IMovementSetWarp's id (ID
		// 2699124, +330C5B8, named by +150CE0). Not put back: a rebuilt controller makes a new agent from the keyword again.
		constexpr REL::ID        MOVEMENT_SET_WARP{ 2699124 };
		constexpr std::size_t    QUERY_INTERFACE_INDEX = 3;
		constexpr std::ptrdiff_t SET_WARP_NO_FAILURE_WARP = 0xA1;  // IMovementSetWarp part's byte: no warp after failed paths

		std::string NoPathFailureWarp(RE::Actor* a_actor)
		{
			const auto controller = a_actor->movementController.get();
			if (!controller) {
				return "no movement controller";
			}
			using QueryFn = void* (*)(void*, const void*);
			const auto vtable = *reinterpret_cast<const std::uintptr_t*>(controller);
			const auto query = *reinterpret_cast<const QueryFn*>(vtable + sizeof(void*) * QUERY_INTERFACE_INDEX);
			const auto warp = static_cast<std::uint8_t*>(query(controller, reinterpret_cast<const void*>(MOVEMENT_SET_WARP.address())));
			if (!warp) {
				return "no warp agent";
			}
			const bool was = warp[SET_WARP_NO_FAILURE_WARP] != 0;
			warp[SET_WARP_NO_FAILURE_WARP] = 1;
			return was ? "already off" : "off";
		}

		// Hooks the sit setter once, if the actor's ActorState vtable is Actor's; and watches this actor (or none, null).
		void WatchSit(RE::Actor* a_actor)
		{
			if (!a_actor) {
				sitWatched.store(nullptr, std::memory_order_relaxed);
				return;
			}
			const auto state = static_cast<RE::ActorState*>(a_actor);
			const auto vtable = *reinterpret_cast<std::uintptr_t*>(state);
			const auto base = reinterpret_cast<std::uintptr_t>(REX::W32::GetModuleHandleW(nullptr));
			if (vtable != ACTOR_STATE_VTABLE.address()) {
				REX::WARN("Equipment: climb {:08X}: its ActorState vtable is +{:X}, not Actor's: its sit state isn't watched", a_actor->GetFormID(), vtable - base);
				return;
			}
			if (!originalSetSit) {
				const auto slot = vtable + sizeof(void*) * SET_SIT_INDEX;
				HookChain::Note(HookChain::AtSlot(*reinterpret_cast<const std::uintptr_t*>(slot), 0), "Equipment: an actor's sit state set (the climb's watch)");
				originalSetSit = *reinterpret_cast<SetSitFn*>(slot);
				REL::WriteSafeData(slot, reinterpret_cast<std::uintptr_t>(&SetSitHook));
			}
			sitWatchedId.store(a_actor->GetFormID(), std::memory_order_relaxed);
			sitWatched.store(state, std::memory_order_relaxed);
		}

		// What runs an actor's AI now, for the climb's log: its run-once package (MiddleHighProcessData +0x68, read by
		// +D34600, ID 2232343, which +CF1770, ID 2231587, prefers) or else its current package (AIProcess +0x20), with the
		// package's type (PACKAGE_DATA +4: 0x1A is the get-up) and procedure, and its process level.
		std::string PackageNow(RE::Actor* a_actor)
		{
			const auto process = a_actor->currentProcess;
			if (!process) {
				return "no process";
			}
			const auto runOnce = process->middleHigh ? *reinterpret_cast<RE::TESPackage* const*>(reinterpret_cast<std::uintptr_t>(process->middleHigh) + 0x68) : nullptr;
			const auto package = runOnce ? runOnce : process->currentPackage.package;
			if (!package) {
				return std::format("level={} no package", process->processLevel);
			}
			return std::format("level={} package={:08X} {} type={:X} procedure={}", process->processLevel, package->GetFormID(), runOnce ? "run-once" : "current", static_cast<int>(package->data.packType),
				static_cast<int>(package->procedureType.underlying()));
		}

		RE::MiddleHighProcessData* MiddleHigh(RE::Actor* a_actor)
		{
			return a_actor && a_actor->currentProcess ? a_actor->currentProcess->middleHigh : nullptr;
		}

		// What a climb is read by, short enough to log each time it changes.
		std::string ClimbStates(RE::Actor* a_actor)
		{
			const auto& state = static_cast<const RE::ActorState&>(*a_actor);
			const auto  middle = MiddleHigh(a_actor);
			const auto  furniture = middle ? middle->currentFurniture.get() : RE::NiPointer<RE::TESObjectREFR>{};
			const auto  occupied = middle ? middle->occupiedFurniture.get() : RE::NiPointer<RE::TESObjectREFR>{};
			return std::format("pa={} sit={} interacting={} furniture={:08X} occupied={:08X} marker={} preload={} 3d={} level={}", PowerArmorState(a_actor),
				static_cast<int>(a_actor->DoGetSitSleepState()), static_cast<int>(state.interactingState), furniture ? furniture->GetFormID() : 0,
				occupied ? occupied->GetFormID() : 0, middle ? static_cast<std::int32_t>(middle->currentFurnitureMarkerID) : -2, PowerArmorPreloadPending(a_actor) ? 1 : 0,
				a_actor->Get3D() ? 1 : 0, a_actor->currentProcess ? static_cast<int>(a_actor->currentProcess->processLevel) : -1);
		}

		// The puppet a climb is run on, or an error.
		RE::Actor* ClimbActor(RE::Actor* a_actor, std::string& a_error)
		{
			if (!a_actor || !Puppets::IsPuppet(a_actor)) {
				a_error = "error: not a puppet (dev puppet <ref> first)";
				return nullptr;
			}
			if (!MiddleHigh(a_actor) || !a_actor->Get3D()) {
				a_error = "error: no middle-high process or no 3D (it must be loaded near)";
				return nullptr;
			}
			return a_actor;
		}
	}

	std::string ClimbSetUp(RE::Actor* a_actor, RE::TESObjectREFR* a_frame)
	{
		std::string error;
		if (!ClimbActor(a_actor, error)) {
			return error;
		}
		if (!a_frame || !IsPowerArmorFrame(a_frame->GetObjectReference()) || InPowerArmor(a_actor)) {
			return "error: not a power armor frame, or already in one";
		}
		MainThread::Assert("Equipment::ClimbSetUp");
		// The frame keeps its pieces: the climb's switch-in puts them on the actor and the exit puts them back in the frame, so
		// what is seen going in comes back out. Emptied here, the frame still showed them (its 3D is not rebuilt) until the
		// actor was in, then they were gone from both, frame and actor (the second PC's video of the climb).
		PrepareFrameCopy(a_actor, a_frame, true);
		// The switch-in the climb ends in queues the actor's model update and the frame's disable for the task drain.
		Drop3D::Hold(a_actor);
		Drop3D::Hold(a_frame);
		static REL::Relocation<void (*)(RE::AIProcess*, RE::Actor*, RE::ObjectRefHandle*)> setFurniture{ SET_CURRENT_FURNITURE };
		static REL::Relocation<bool (*)(RE::AIProcess*, RE::Actor*, bool)>                 markerData{ FURNITURE_MARKER_DATA };
		auto handle = a_frame->GetHandle();
		setFurniture(a_actor->currentProcess, a_actor, &handle);
		// The nearest free marker of the frame's and its entry point, angle, idle and subgraph, as a furniture package picks
		// them (+714A20 with its own flag; false takes any entry point).
		const bool picked = markerData(a_actor->currentProcess, a_actor, false);
		const auto middle = MiddleHigh(a_actor);
		climbWatch = ClimbWatch{ .actor = a_actor->GetFormID(), .frame = a_frame->GetFormID() };
		if (!picked) {
			return std::format("error: no marker picked; {}", ClimbStates(a_actor));
		}
		// The puppet put at the entry point, facing as the marker has it: the package walks it there.
		const auto point = middle->furniturePathPoint;
		climbWatch.entry = Puppets::Motion{ .position = point, .heading = middle->furnitureAngle };
		Puppets::SetTarget(a_actor, *climbWatch.entry);
		REX::INFO("Equipment: climb set up for {:08X} into {:08X}: entry {:.0f},{:.0f},{:.0f} angle {:.1f} idle {:08X} ({})", a_actor->GetFormID(), a_frame->GetFormID(),
			point.x, point.y, point.z, middle->furnitureAngle * 57.2958f, middle->furnitureIdle ? middle->furnitureIdle->GetFormID() : 0, ClimbStates(a_actor));
		return std::format("entry={:.1f},{:.1f},{:.1f} angle={:.1f} idle={:08X} {}", point.x, point.y, point.z, middle->furnitureAngle * 57.2958f,
			middle->furnitureIdle ? middle->furnitureIdle->GetFormID() : 0, ClimbStates(a_actor));
	}

	std::string ClimbStart(RE::Actor* a_actor)
	{
		std::string error;
		if (!ClimbActor(a_actor, error)) {
			return error;
		}
		MainThread::Assert("Equipment::ClimbStart");
		static REL::Relocation<void (*)(RE::AIProcess*, RE::Actor*)> start{ FURNITURE_START };
		static REL::Relocation<bool*>                                preloadEnter{ PRELOAD_PA_ENTER };
		// Without the begin-enter's preload of the power armor graph (bPreloadPAEnter, off for this one call and put back at
		// once), as the exit is begun without its own (RunPowerArmorExit): a preload on the loader thread crashed it before.
		const bool was = *preloadEnter;
		*preloadEnter = false;
		if (climbWatch.actor == a_actor->GetFormID()) {
			WatchSit(a_actor);  // from before the start, which sets the first sit state
			REX::INFO("Equipment: climb {:08X}: the warp after failed paths: {}", climbWatch.actor, NoPathFailureWarp(a_actor));
		}
		start(a_actor->currentProcess, a_actor);
		*preloadEnter = was;
		if (climbWatch.actor == a_actor->GetFormID() && !climbWatch.held) {
			climbWatch.held = true;
			Puppets::Hold(a_actor, true);
			REX::INFO("Equipment: climb {:08X}: held for the furniture (the way in moves it)", climbWatch.actor);
		}
		return ClimbStates(a_actor);
	}

	std::string ClimbOutBegin(RE::Actor* a_actor)
	{
		std::string error;
		if (!ClimbActor(a_actor, error)) {
			return error;
		}
		const auto frame = PowerArmorFrameOf(a_actor);
		if (!frame || PowerArmorState(a_actor) != 2 || PowerArmorPreloadPending(a_actor)) {
			return std::format("error: not in a frame (state 2), or a preload loads; {}", ClimbStates(a_actor));
		}
		MainThread::Assert("Equipment::ClimbOutBegin");
		static REL::Relocation<void (*)(RE::Actor*)>               begin{ BEGIN_POWER_ARMOR_EXIT };
		static REL::Relocation<void (*)(RE::Actor*, std::int32_t)> step{ POWER_ARMOR_EXIT_STEP };
		static REL::Relocation<bool*>                              preloadExit{ PRELOAD_PA_EXIT };
		climbWatch = ClimbWatch{ .actor = a_actor->GetFormID(), .frame = frame->GetFormID(), .exitBegun = std::chrono::steady_clock::now() };
		// Held, as on the way in: the exit's clips carry it out of the frame (ClimbFrame lets go at state 7).
		climbWatch.held = true;
		Puppets::Hold(a_actor, true);
		WatchSit(a_actor);
		REX::INFO("Equipment: climb {:08X}: the warp after failed paths: {}", climbWatch.actor, NoPathFailureWarp(a_actor));
		const bool was = *preloadExit;
		*preloadExit = false;
		begin(a_actor);
		*preloadExit = was;
		// Its step is ClimbFrame's, once the frame's 3D is back (the begin enabled the frame at the actor), as the engine's update
		// waits for it in state 3 (+98CF80).
		ClimbFrame();
		return std::format("{} frame3d={}", ClimbStates(a_actor), frame->Get3D() ? 1 : 0);
	}

	std::string ClimbGetUp(RE::Actor* a_actor)
	{
		std::string error;
		if (!ClimbActor(a_actor, error)) {
			return error;
		}
		MainThread::Assert("Equipment::ClimbGetUp");
		a_actor->InitiateGetUpPackage();
		return ClimbStates(a_actor);
	}

	std::string ClimbOutFinish(RE::Actor* a_actor)
	{
		std::string error;
		if (!ClimbActor(a_actor, error)) {
			return error;
		}
		const auto& state = static_cast<const RE::ActorState&>(*a_actor);
		if (!InPowerArmor(a_actor) || PowerArmorState(a_actor) != 5 || static_cast<int>(state.interactingState) != 0 || PowerArmorPreloadPending(a_actor)) {
			return std::format("error: not at state 5 with the get-up done; {}", ClimbStates(a_actor));
		}
		MainThread::Assert("Equipment::ClimbOutFinish");
		static REL::Relocation<void (*)(RE::Actor*, std::int32_t)> finish{ POWER_ARMOR_EXIT_FINISH };
		finish(a_actor, 4);
		Puppets::GraphRebuilt(a_actor);
		return ClimbStates(a_actor);
	}

	bool ClimbRefused(std::string_view a_answer)
	{
		return a_answer.starts_with("error");
	}

	std::optional<Puppets::Motion> ClimbEntry(const RE::Actor* a_actor)
	{
		return a_actor && climbWatch.actor == a_actor->GetFormID() ? climbWatch.entry : std::nullopt;
	}

	bool ClimbHolds(const RE::Actor* a_actor)
	{
		return a_actor && climbWatch.held && climbWatch.actor == a_actor->GetFormID();
	}

	bool ClimbHoldsAnother(const RE::Actor* a_actor)
	{
		return climbWatch.held && (!a_actor || climbWatch.actor != a_actor->GetFormID());
	}

	void ClimbStop(RE::Actor* a_actor)
	{
		if (!a_actor || climbWatch.actor != a_actor->GetFormID()) {
			return;
		}
		MainThread::Assert("Equipment::ClimbStop");
		REX::INFO("Equipment: climb {:08X}: no longer watched ({})", climbWatch.actor, ClimbStates(a_actor));
		WatchSit(nullptr);
		if (climbWatch.held) {
			// Still seated in the frame, stopped halfway: out of the furniture first, as ClimbFrame's own last resort does. It is
			// replaced next, and one deleted while in furniture crashed the game (RemotePlayers' DeleteActor).
			if (a_actor->currentProcess && a_actor->DoGetSitSleepState() != RE::SIT_SLEEP_STATE::kNormal) {
				a_actor->StopInteractingQuick(true, false, true);
			}
			Puppets::Hold(a_actor, false);
		}
		climbWatch = {};
	}

	std::string ClimbStatus(RE::Actor* a_actor)
	{
		return a_actor ? ClimbStates(a_actor) : "error: no actor";
	}

	void ClimbFrame()
	{
		if (!climbWatch.actor) {
			return;
		}
		const auto actor = SaveGuard::LookUp<RE::Actor>(climbWatch.actor);
		if (!actor || actor->IsDeleted() || !Puppets::IsPuppet(actor)) {
			climbWatch = {};
			return;
		}
		// On the way in, held, its package with its states (the two ways in that broke off in rig run 6 had a created package of
		// type 0x24 by then, which the furniture procedure's marker step +714A20 gives through +C6AE10, ID 2229815, as it gives
		// up), so a good climb and a broken one compare line by line.
		const bool wayIn = climbWatch.held && !climbWatch.exitBegun;
		auto       now = wayIn ? std::format("{}; {}", ClimbStates(actor), PackageNow(actor)) : ClimbStates(actor);
		if (now != climbWatch.last) {
			REX::INFO("Equipment: climb {:08X}: {}", climbWatch.actor, now);
			climbWatch.last = std::move(now);
		}
		// ... and where it is against the frame every CLIMB_WHERE_EVERY.
		if (wayIn && std::chrono::steady_clock::now() >= climbWatch.nextWhere) {
			climbWatch.nextWhere = std::chrono::steady_clock::now() + CLIMB_WHERE_EVERY;
			if (const auto frame = SaveGuard::LookUp<RE::TESObjectREFR>(climbWatch.frame)) {
				const auto& at = actor->data.location;
				const auto& frameAt = frame->data.location;
				REX::INFO("Equipment: climb {:08X}: where: {:.0f} units from the frame, {:+.0f} up, heading {:.1f} against its {:.1f}", climbWatch.actor,
					std::hypot(at.x - frameAt.x, at.y - frameAt.y), at.z - frameAt.z, actor->data.angle.z * 57.2958f, frame->data.angle.z * 57.2958f);
			}
		}
		// Held, the warp kept off: a new movement controller (getting into the armor makes one: the byte set on the way in is
		// 0 again on the way out) builds a new agent that reads the keyword again. Said only when it had to be set again (not
		// each frame while a controller or its agent is missing, as when one is swapped).
		if (climbWatch.held) {
			if (const auto warp = NoPathFailureWarp(actor); warp == "off") {
				REX::INFO("Equipment: climb {:08X}: the warp after failed paths was on again: {}; {}", climbWatch.actor, warp, ClimbStates(actor));
			}
		}
		// A way in broken off: seen in the sit machine, now standing (sit 0) and not in power armor. What was going on is said
		// (where it and the frame are, its package, whether its AI ran), it is let go where it stands, and it is put in the
		// frame at once instead (the switch-in, as a stand-in was before the animated climb).
		const auto sit = actor->DoGetSitSleepState();
		if (!climbWatch.exitBegun && sit != RE::SIT_SLEEP_STATE::kNormal) {
			climbWatch.sat = true;
		}
		if (climbWatch.held && !climbWatch.exitBegun && climbWatch.sat && sit == RE::SIT_SLEEP_STATE::kNormal && !InPowerArmor(actor)) {
			climbWatch.held = false;
			WatchSit(nullptr);
			climbWatch.sat = false;
			const auto  frame = SaveGuard::LookUp<RE::TESObjectREFR>(climbWatch.frame);
			const auto& at = actor->data.location;
			const auto  frameAt = frame ? frame->data.location : RE::NiPoint3{};
			REX::INFO("Equipment: climb {:08X}: the way in broke off: at {:.0f},{:.0f},{:.0f} heading {:.1f}, frame at {:.0f},{:.0f},{:.0f} heading {:.1f} ({:.0f} units), AI {}; {}; {}",
				climbWatch.actor, at.x, at.y, at.z, actor->data.angle.z * 57.2958f, frameAt.x, frameAt.y, frameAt.z, frame ? frame->data.angle.z * 57.2958f : 0.0f,
				frame ? std::hypot(at.x - frameAt.x, at.y - frameAt.y) : -1.0f, Puppets::AIAllowed(actor) ? "let run" : "not run", PackageNow(actor), ClimbStates(actor));
			Puppets::SetTarget(actor, Puppets::Motion{ .position = at, .heading = actor->data.angle.z });
			Puppets::Hold(actor, false);
			const bool switched = frame && SwitchIn(actor, frame);  // made ready by ClimbSetUp, its pieces kept
			REX::INFO("Equipment: climb {:08X}: let go where it stands; put in the frame at once instead: {}", climbWatch.actor, switched ? "done" : "refused");
		}
		// Let go once in (state 2, standing) or out (state 7, standing), where the clip left it: its target is put there too,
		// so it does not glide back to where it was set up. How far it is from the frame is said (the way in ends at the
		// frame's own place, the way out behind it).
		if (climbWatch.held && actor->DoGetSitSleepState() == RE::SIT_SLEEP_STATE::kNormal && ((!climbWatch.exitBegun && PowerArmorState(actor) == 2) || (climbWatch.exitBegun && PowerArmorState(actor) == 7))) {
			climbWatch.held = false;
			WatchSit(nullptr);
			Puppets::SetTarget(actor, Puppets::Motion{ .position = actor->data.location, .heading = actor->data.angle.z });
			Puppets::Hold(actor, false);
			const auto frame = SaveGuard::LookUp<RE::TESObjectREFR>(climbWatch.frame);
			const float away = frame ? std::hypot(actor->data.location.x - frame->data.location.x, actor->data.location.y - frame->data.location.y) : -1.0f;
			REX::INFO("Equipment: climb {:08X}: let go {}, {:.0f} units from the frame", climbWatch.actor, climbWatch.exitBegun ? "out" : "in", away);
		}
		// Switched in by the entry's graph event: the frame's 3D dropped now, in our frame, as SwitchIntoPowerArmor drops it
		// (the switch-in queued the frame's disable for the task drain).
		if (const auto frame = SaveGuard::LookUp<RE::TESObjectREFR>(climbWatch.frame); frame && PowerArmorState(actor) == 2 && PowerArmorFrameOf(actor).get() == frame && frame->Get3D()) {
			frame->Set3D(nullptr, false);
			REX::INFO("Equipment: climb {:08X}: in frame {:08X}, its 3D dropped", climbWatch.actor, climbWatch.frame);
		}
		// The exit's step from state 3 (or 4), the transfer, as the engine's update runs it (+98CF80): once the frame the begin
		// enabled at the actor has its 3D again, at the actor's own level (4), never over a preload still loading. A frame whose
		// 3D is not back in CLIMB_STEP_WAIT is stepped anyway (said), as a mirror's exit is.
		if (climbWatch.exitBegun && InPowerArmor(actor) && (PowerArmorState(actor) == 3 || PowerArmorState(actor) == 4) && !PowerArmorPreloadPending(actor)) {
			const auto frame = PowerArmorFrameOf(actor);
			const bool shown = frame && frame->Get3D();
			const bool late = std::chrono::steady_clock::now() - *climbWatch.exitBegun > CLIMB_STEP_WAIT;
			if (shown || late) {
				static REL::Relocation<void (*)(RE::Actor*, std::int32_t)> step{ POWER_ARMOR_EXIT_STEP };
				step(actor, 4);
				// The step's transfer (+98D8C0, ID 2219466) moves the pieces off the actor into the frame (+993880, ID 2219529),
				// unequipping them, and leaves the frame's 3D bare until the task it queues for it (0x6A, through +C4B890, ID
				// 2229293) runs that 3D's sync in the engine's next task drain: drawn in between, the stand-in stepped out of a
				// bare frame for one frame. The sync is run here at once on the frame's 3D as the task runs it (no culling
				// change); the task's own run then builds the same again.
				const bool moved = frame && frame->Get3D() && PowerArmorState(actor) >= 5;
				if (moved) {
					static REL::Relocation<void (*)(RE::TESObjectREFR*, bool, void*, bool)> syncVisuals{ SYNC_FRAME_VISUALS };
					syncVisuals(frame.get(), false, nullptr, false);
				}
				REX::INFO("Equipment: climb {:08X}: exit stepped ({}{}): {}", climbWatch.actor, shown ? "the frame shown" : "the frame's 3D not back in time",
					moved ? ", its pieces drawn on it at once" : "", ClimbStates(actor));
			}
		}
		// State 6: the exit's finish (+98B8C0, run by the engine's own update from state 5) left an actor at level 0 seated in
		// its frame (sit 3, interacting): ExtraPowerArmor (0xBB) goes, state 7, only once it stands up out of that furniture.
		// An NPC's get-up is a package (InitiateGetUpPackage, Actor vfunc 0xF9 at +C81A00, ID 2230001: a created package of
		// type 0x1A at the furniture, which PutCreatedPackage, vfunc 0xFA at +C81C00, sets as its run-once package; the player's
		// own get-up, vfunc 0xF9 at +D5DA90, calls the same). Rig run 3: she had that package already and it moved nothing,
		// while the furniture's exit action (ActionInteractionExit) got her out every round. So, once seated: that action at
		// once with the AI let run (her package logged as it changes, PackageNow), and if she is still seated 2 * CLIMB_GETUP_WAIT
		// later, StopInteractingQuick (+CDBFA0, ID 2231227: no animation, ExtraPowerArmor taken off).
		if (climbWatch.exitBegun && PowerArmorState(actor) == 6 && actor->DoGetSitSleepState() == RE::SIT_SLEEP_STATE::kIsSitting) {
			const auto clock = std::chrono::steady_clock::now();
			if (!climbWatch.seated) {
				climbWatch.seated = clock;
			}
			const auto since = clock - *climbWatch.seated;
			if (climbWatch.getUpStep == 0) {
				// At once: the get-up package is already hers then (run 3: FINISH's seat left a type 1A run-once package, which
				// did nothing in 5 s), and the furniture's exit action got her out every round, 3.4 s later, with no quick stop.
				// The AI is let run all the while, as it was then.
				climbWatch.getUpStep = 2;
				Puppets::AllowAI(actor, 2 * CLIMB_GETUP_WAIT);
				climbWatch.packageSeen = PackageNow(actor);
				const auto action = RE::TESForm::GetFormByID<RE::BGSAction>(INTERACTION_EXIT);
				const bool taken = action && actor->PerformAction(action, nullptr);
				REX::INFO("Equipment: climb {:08X}: seated in the frame at state 6: the interaction exit action {}, the AI let run {} s: {}; {}", climbWatch.actor,
					!action ? "not found" : taken ? "taken" : "not taken", 2 * CLIMB_GETUP_WAIT.count() / 1000, ClimbStates(actor), climbWatch.packageSeen);
			} else if (climbWatch.getUpStep == 2 && since > 2 * CLIMB_GETUP_WAIT) {
				climbWatch.getUpStep = 3;
				actor->StopInteractingQuick(true, false, true);
				REX::INFO("Equipment: climb {:08X}: still seated: stopped at once (StopInteractingQuick): {}", climbWatch.actor, ClimbStates(actor));
			}
			if (climbWatch.getUpStep < 3) {
				if (auto package = PackageNow(actor); package != climbWatch.packageSeen) {
					REX::INFO("Equipment: climb {:08X}: seated, its package now: {}", climbWatch.actor, package);
					climbWatch.packageSeen = std::move(package);
				}
			}
		}
	}
}
