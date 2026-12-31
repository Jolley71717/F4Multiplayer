#pragma once

#include <chrono>
#include <string_view>
#include <utility>

#include "Protocol.h"
#include "game/CompanionGear.h"
#include "game/FrameUse.h"
#include "game/OwnGear.h"
#include "game/Puppets.h"
#include "game/RackGearShare.h"

// Equipped armor and weapons: read from the local player, copied onto puppets. Main thread only.
namespace Equipment
{
	// Whether a change the session makes to an inventory or to what an actor wears, for a friend's game, may go to this
	// reference (OwnGear::Judge): never to the local player, whose gear is theirs alone. Every dressing below asks first,
	// and so do the shared loot and pickups (WorldSync). A refusal is counted and logged.
	[[nodiscard]] bool MayChange(RE::TESObjectREFR* a_ref, OwnGear::Change a_change);

	// Whether the actor is ready for item work (ItemWork.h): its 3D loaded and unchanged for a moment, its AI process made, its
	// cell attached. Every change to what an actor carries or wears (Apply, Wear, WearOnStandIn, WearInArmor, PutOnForPick,
	// HoldThrowable) asks it first and does nothing when not: the engine queues work for the actor on each item change and
	// runs it a frame or more later, and a 3D that was not there, or was replaced, crashed a joining game in that queue.
	// A deferral is logged once for each stretch of waiting (a_what names the change). Whoever asked tries again a frame later.
	// a_waitQuiet false: a one-shot change that is never asked again (a replayed throw's grenade) does not wait out the QUIET
	// after the last item work; only the actor's readiness and its settled 3D. Any thread (ItemWork::Book).
	[[nodiscard]] bool ReadyForItems(RE::Actor* a_actor, std::string_view a_what, bool a_waitQuiet = true);
	[[nodiscard]] std::uint32_t ItemWorkDeferred();  // deferrals this session
	// Whether the actor's animation graph may be told something now: an action performed on it (Actor::PerformAction), a graph event or a
	// graph variable set. The same readiness as item work's (ItemWork.h: a 3D, a process, an attached cell, the 3D unchanged for a
	// moment) without the wait behind earlier item work: the engine makes an actor's graph again whenever it makes its 3D again, and an
	// event handled by a graph still being built or swapped (hkbStateMachine::getStateIndex through a null array) crashed a host as a
	// friend joined. A deferral is logged once for each stretch of waiting; whoever asked tries again later. Any thread: Puppets
	// asks it in the engine's update of the actor, on the engine's job threads (ItemWork::Book keeps the tracks behind a lock).
	[[nodiscard]] bool ReadyForGraph(RE::Actor* a_actor, std::string_view a_what);
	[[nodiscard]] std::uint32_t GraphDeferred();  // deferrals this session
	// Item work on the actor was done just now by a caller outside Equipment (the shared loot's change to a corpse or an NPC):
	// the next waits ItemWork::QUIET, as it does after Equipment's own.
	void ItemWorkDone(RE::Actor* a_actor);

	// MayChange in two steps, for a caller that may wait on a refusal rather than take it (a friend's pickup of an item
	// in no cell, OwnGear::TryAgain): the verdict, read from the engine and neither counted nor logged; then Count, which
	// counts and logs a refusal and says whether the change goes ahead.
	[[nodiscard]] OwnGear::Verdict Judge(RE::TESObjectREFR* a_ref, OwnGear::Change a_change);
	bool                           Count(RE::TESObjectREFR* a_ref, OwnGear::Change a_change, OwnGear::Verdict a_verdict);

	// MayChange for our player's own drop making way for the session's copy of it (OwnGear::Change::kOwnDrop). a_pickedUp:
	// the reference is a plugin's that our player picked up this session and dropped (Drops' note), which the engine can't
	// tell.
	[[nodiscard]] bool MayMakeWay(RE::TESObjectREFR* a_ref, bool a_pickedUp);

	// A save is about to load. Every actor waits for its 3D to settle again before item work (ItemWork::Book::Forget).
	void BeforeLoad();

	// A session starts (its welcome): the refusals' counts and log budgets start again.
	void OnSessionStart();

	// The refusals so far this session, for the status line.
	std::string DescribeOwnGear();

	// What the local player carries and wears, for the read-only `inventory` dev command: the counts, a checksum of every
	// stack (form and count), the Pip-Boy and the caps, and what is equipped.
	std::string DescribeInventory(RE::Actor* a_actor);

	// Base forms of the armor and weapons the actor has equipped, sorted, without duplicates: the inventory's equipped
	// flags. For our player (the gear report friends get), a gun or melee weapon flagged equipped that the engine doesn't
	// hold is left out when it holds another one (a stale flag; GearReport::HandsAsHeld).
	std::vector<std::uint32_t> Read(RE::Actor* a_actor);

	// The same items in the order of the actor's inventory, which the engine dresses its body in when it builds it anew
	// (+51F690, ID 2201253). What our player's friends are told, for pieces that want the same biped slot (BipedTies.h).
	std::vector<std::uint32_t> ReadInOrder(RE::Actor* a_actor);

	// The mods on the actor's copies of those items (their BGSObjectInstanceExtra), for the items whose copy carries
	// one: what a friend's stand-in of the actor is given its copies built with. Of two copies flagged equipped, our
	// player's is the one the engine holds (GearReport::StackToRead).
	std::vector<Protocol::ItemMods> ReadMods(RE::Actor* a_actor);

	// The mods on the actor's own reference (its BGSObjectInstanceExtra: a robot's head, arms, legs, torso, armor and paint
	// from the robot workbench), with those the engine has marked disabled: a part shot off is still one it is built with
	// (ActorMods.h). None when one of them was made at runtime or there are more than the wire carries (ActorMods::Listed).
	[[nodiscard]] std::optional<std::vector<Protocol::ItemMod>> ReadActorMods(RE::Actor* a_actor);

	// Attaches a mod to the actor's own reference, or takes it off, as the game's Papyrus AttachMod and RemoveMod do. The
	// list changes there and then, and the 3D is only flagged: all the changes of one frame are one rebuild (ActorMods.h).
	// Main thread, and only on a runtime where ActorModsKnown. False when there is no such mod here or it did not take.
	[[nodiscard]] bool ActorModsKnown();
	bool AttachActorMod(RE::Actor* a_actor, const Protocol::ItemMod& a_mod);
	bool RemoveActorMod(RE::Actor* a_actor, const Protocol::ItemMod& a_mod);

	// The enchantments (object effects) on the armor and guns the actor wears, for the equipped dev command: per item, how many
	// its copy's instance data lists ("-" with no instance data) and its record's own ("+recXXXXXXXX"), then what the engine
	// runs on the actor from them ("fromItems=enchantment@item,..."). A friend's stand-in's armor lists 0, and runs none of
	// what its mods add (StandInGear::PlanEffects).
	std::string WornEffects(RE::Actor* a_actor);

	// Replaces everything the puppet carries with these items and equips them, each built with its mods in a_mods (or the
	// item's default combination, none on record; see Give). Emptied there and then with the engine's RemoveItem
	// (InventoryStacks), a quest's item kept; a gun of theirs it has on already is kept and put on as WearOnStandIn puts
	// it on. True when that gun was only taken away, its new copy to be given in a later dressing (as WearOnStandIn).
	bool Apply(RE::Actor* a_puppet, const std::vector<std::uint32_t>& a_items, const std::vector<Protocol::ItemMods>& a_mods);

	// A stand-in of old Fallout 4's core (src/oldgame/Gear.cpp), dressed afresh as Apply does it or over what it wears as
	// WearOnStandIn does, and true as there. By the engine's own functions alone: no console, and nothing of the mod's other
	// parts, which do not run there. Every address, slot and field it comes to was read in both games' code (oldgame/Parts.h).
	// The caller knows its stand-ins; our player and any reference that was not made at runtime are refused here all the
	// same. Not for grenades or power armor: the caller leaves those out.
	bool DressByEngine(RE::Actor* a_standIn, const std::vector<std::uint32_t>& a_items, const std::vector<Protocol::ItemMods>& a_mods, bool a_afresh);

	// Dresses a mirrored NPC like its owner's copy as far as its own inventory allows (GearPlan): equips those of
	// these items it carries, unless one would take off something it wears that they are not. Nothing is given
	// and nothing taken off (the NPC and its inventory are this game's, and go into its saves), and an actor in a
	// power armor frame is left alone. Where its own roll lacks the owner's item, it wears its own. The one item
	// it may be given is a grenade or mine to hold for a replayed throw (HoldThrowable), which the throw spends.
	// Returns how many equip commands it issued.
	std::uint32_t Wear(RE::Actor* a_actor, const std::vector<std::uint32_t>& a_items);

	// The armor and weapons the actor carries and doesn't wear (no stack of it flagged equipped), sorted, without
	// duplicates and forms made at runtime; nullopt when there are more than the wire carries (Protocol::MAX_EQUIPMENT).
	// With Read and ReadMods, what an NPC's gear report says of what its game rolled (NpcEquipment::rolledRead).
	[[nodiscard]] std::optional<std::vector<std::uint32_t>> ReadCarried(RE::Actor* a_actor);

	// How many the actor holds of each throwable it has, worn or carried (a grenade, a mine, a molotov), sorted by item, at
	// most Protocol::MAX_EQUIPMENT of them: NpcEquipment::counts, so a friend's copy holds no more of one than the NPC.
	[[nodiscard]] std::vector<Protocol::ItemCount> ReadCounts(RE::Actor* a_actor);

	// What one WearRolled did.
	struct Rolled
	{
		bool          ready = false;  // the actor could be dressed now (else nothing was done: try again later)
		bool          changed = false;  // it took, gave or took off something (RolledGear::Plan::Changes)
		bool          later = false;    // a gun in its hand was only taken away: dress it again StandInGear::REGIVE_GAP from now
		std::uint32_t taken = 0;
		std::uint32_t given = 0;
		std::uint32_t equipped = 0;
		std::uint32_t unequipped = 0;
		bool          cut = false;  // the walk over its lists stopped at RolledGear::MAX_NODES
	};

	// Dresses a mirrored NPC in the gear its owner's game rolled (a_report with rolledRead; RolledGear.h): its own rolled
	// items the owner's copy has none of are taken out, the owner's items it lacks given (built with the owner's mods),
	// when its own leveled lists can give them, a worn item with other mods swapped, and the rest put on as Wear does.
	// Nothing its lists can't give is ever given or taken. Not on our player, a stand-in or a dead actor (Wear's rules then).
	// In a power armor frame only what goes in its hands (GearPlan::InHands): its armor is the frame's. Main thread.
	// a_given: the items an earlier dressing gave this copy (this reference). They are its own from then on: never given
	// again, taken or swapped, so a friend who pickpockets the knife it was given (a living NPC's pockets are no one's but
	// theirs) can't have another put in it by the next dressing, and an item the console's additem gives, which lands a
	// moment later, isn't given twice meanwhile. What this dressing gives is added to it.
	Rolled WearRolled(RE::Actor* a_actor, const Protocol::NpcEquipment& a_report, std::vector<std::uint32_t>& a_given);

	// A copy given up on (RolledGear::Book: the engine undid each dressing): what it holds that its owner's has none of
	// taken out, all but its last item marked as its outfit's (RolledGear::Leftovers), so its corpse holds no more than the
	// owner's. nullopt: it could not be done now (dead, its items not ready: try again later); else how many items went.
	std::optional<std::uint32_t> TakeRolledLeftovers(RE::Actor* a_actor, const Protocol::NpcEquipment& a_report, const std::vector<std::uint32_t>& a_given);

	// What one LendCompanionGear did.
	struct Lent
	{
		bool          ready = false;  // the actor could be dressed now (else nothing was done: try again later)
		std::uint32_t lent = 0;
		std::uint32_t givenBack = 0;
		std::uint32_t putAway = 0;
		std::uint32_t equipped = 0;  // equips of the owner's items it issued
	};

	// Our copy of a friend's companion lent what their companion wears and ours lacks, built with their mods, and what it
	// wears of its own that theirs does not put away (CompanionGear.h). a_loan is what is on loan to it, kept by the caller
	// and given back with GiveBackCompanionGear before we stop mirroring it. It puts the owner's items on too (what Wear does),
	// all in one item work: a copy dressed so needs no Wear after.
	// a_whole: the report says all it wears (NpcEquipment::rolledRead). Without it nothing is given back or stripped.
	Lent LendCompanionGear(RE::Actor* a_actor, CompanionGear::Loan& a_loan, const std::vector<std::uint32_t>& a_items, bool a_whole, const std::vector<Protocol::ItemMods>& a_mods);

	// Whether our copy of a friend's companion wears what theirs does as far as this game can show it: nullopt when a pass would
	// change nothing and it wears each of their items it carries, else what differs (the gear dev command's match).
	[[nodiscard]] std::optional<std::string> CompanionMatch(RE::Actor* a_actor, const CompanionGear::Loan* a_loan, const std::vector<std::uint32_t>& a_items, bool a_whole);

	// The loan given back: every lent item it still holds taken out, and what it put away of its own put on again. The loan
	// keeps only what was taken from it (CompanionGear::Returned). How many lent items went.
	std::uint32_t GiveBackCompanionGear(RE::Actor* a_actor, CompanionGear::Loan& a_loan);

	// Whether a copy WearRolled dressed still matches a_report: nullopt when it does (or it can't be dressed now: dead, no
	// 3D; in a frame only its hands are compared), else what a dressing would do to it, for the log. Read only. The engine undoes a dressing on its own: it
	// rolls an actor's outfit again when it holds none of its outfit's items (RolledGear.h), and puts its outfit's items back
	// on; a copy is looked at again every few seconds (NpcSync) and dressed again when this says so.
	[[nodiscard]] std::optional<std::string> RolledCheck(RE::Actor* a_actor, const Protocol::NpcEquipment& a_report, const std::vector<std::uint32_t>& a_given);

	// For `gear <ref>`'s match=: RolledCheck's answer, and when a dressing would change nothing, what the copy still wears
	// otherwise than the owner's NPC with no rule to say why (RolledGear::Unexplain): a copy holding another gun than its
	// owner's NPC is never read as a match. nullopt: it matches (or can't be dressed now). Read only.
	[[nodiscard]] std::optional<std::string> RolledMatch(RE::Actor* a_actor, const Protocol::NpcEquipment& a_report, const std::vector<std::uint32_t>& a_given);

	// The items the actor holds that carry the mark of its own outfit (ExtraOutfitItem), sorted: the engine rolls its outfit
	// again when there are none. And that outfit's ID (its NPC's default outfit), 0 for none. For `gear <ref>`.
	[[nodiscard]] std::vector<std::uint32_t> ReadOutfitMarked(RE::Actor* a_actor);

	// The owner's items (a_report with rolledRead) that the copy's own lists can't give and it doesn't hold, sorted: what the
	// owner's NPC came by in play (a gun picked up off a corpse), never given (RolledGear::Unrolled). For `gear <ref>`.
	[[nodiscard]] std::vector<std::uint32_t> RolledUnrolled(RE::Actor* a_actor, const Protocol::NpcEquipment& a_report);

	// The equips and unequips the dressings of friends' NPCs' copies made (Wear, WearRolled): without the engine's sound, and
	// with it (the equip manager refused, the console did it). For `net status`.
	[[nodiscard]] std::pair<std::uint32_t, std::uint32_t> DressingEquips();
	[[nodiscard]] std::uint32_t              OutfitId(RE::Actor* a_actor);

	// Dresses a friend's stand-in (a puppet of this game, not an NPC of its world) over what it wears: gives it these
	// items if it doesn't have them and equips those it doesn't wear yet, and takes off any other armor or weapon it
	// wears; the rest of its inventory is left alone. What it has on already is left alone too: two console scripts
	// fewer for each, and the gun in its hand is not equipped over again; unless its copy carries other mods than theirs
	// in a_mods (StandInGear::ChooseCopy): then the copy is taken away and one built with their mods is given and equipped.
	// A gun in its hand is only taken away (StandInGear::TakeAwayFirst), there and then with the engine's RemoveItem
	// (InventoryStacks), so nothing of the removal can land after the new copy is given: true then, and its new copy is
	// given by a later call (StandInGear::TookAway).
	bool WearOnStandIn(RE::Actor* a_actor, const std::vector<std::uint32_t>& a_items, const std::vector<Protocol::ItemMods>& a_mods);

	// What an armor rack of ours wears, as its friends are told: its armor and that armor's mods, nothing the game made at
	// runtime and no power armor. None when its things aren't read yet (no inventory list).
	[[nodiscard]] std::optional<Protocol::RackGear> ReadRack(RE::Actor* a_rack);

	// Our copy of a friend's armor rack given copies of what their rack wears and dressed in them, without their effects or a
	// sound. a_given: each thing as it is on the copy, noted before it is put on. The copy was emptied before. How many went on.
	std::uint32_t DressRack(RE::Actor* a_copy, const Protocol::RackGear& a_gear, std::vector<RackGearShare::Given>& a_given);

	// What the game says left such a copy for a_holder, taken back out of it (RackGearShare::Judge): that thing of ours
	// alone, or nothing. How many were taken is in it.
	RackGearShare::Taking TakeBackRackGear(RE::TESObjectREFR* a_holder, const std::vector<RackGearShare::Given>& a_given, std::uint32_t a_item, std::int32_t a_count);

	// What someone put into such a copy all the same, given back to them. False when there is none of it that isn't ours.
	bool ReturnFromRack(RE::Actor* a_copy, RE::TESObjectREFR* a_to, const std::vector<RackGearShare::Given>& a_given, std::uint32_t a_item, std::int32_t a_count);

	// Whether the actor's biped holds every piece of armor in a_items with its model (BIPOBJECT::part, the model the
	// engine picked for the actor's race and sex). That is what a mod reading the biped at the load event sees it
	// wearing. Weapons and other items are not looked at. False with no biped.
	bool BipedHolds(RE::Actor* a_actor, const std::vector<std::uint32_t>& a_items);

	// Those of these items of a friend's that can't be worn with the others by this game's records (BipedTies::LeftOff), out of
	// power armor. Changes nothing.
	[[nodiscard]] std::vector<std::uint32_t> LeftOff(const std::vector<std::uint32_t>& a_items);

	// Whether WearOnStandIn with these items would leave a biped slot that two of them want equally to another one than the
	// order of a_items does (BipedTies::OrderLost). The stand-in is then dressed afresh (Apply) instead. Changes nothing.
	[[nodiscard]] bool OrderLost(RE::Actor* a_actor, const std::vector<std::uint32_t>& a_items, const std::vector<Protocol::ItemMods>& a_mods);

	// The biped slots that two or more worn pieces want equally, each with the item and addon that hold it and those that
	// want it (item/addon). Empty when there are none.
	[[nodiscard]] std::string DescribeTies(RE::Actor* a_actor);

	// For the `biped` dev command: the armor worn in the inventory's order, then every filled armor slot (30 to 61) as
	// slot=item/addon/model, `none` for no model and item 00000000 for the naked skin, then DescribeTies.
	[[nodiscard]] std::string DescribeBiped(RE::Actor* a_actor);

	// Sends the game's load event (TESObjectLoadedEvent, loaded) for the actor, through the engine's own send
	// (+52D9A0, ID 2201668), as the engine sends it when a reference comes into an attached cell. See StandInLoaded.h.
	void SendLoaded(RE::Actor* a_actor);

	// Whether the engine has the actor in power armor: the ExtraPowerArmor it puts on an actor as the actor gets
	// into a frame and takes off as it gets out. (The engine's own PlayerInPowerArmor said false on a player
	// visibly in a frame, 1.11.240.)
	[[nodiscard]] bool InPowerArmor(const RE::Actor* a_actor);

	// Whether this base form is a power armor frame: furniture with the keyword the engine itself looks for before it
	// treats furniture as a frame (PowerArmor::GetFurnitureKeyword, as TESFurniture::Activate and
	// Actor::StopInteractingQuick do). A terminal or a chair is furniture too.
	[[nodiscard]] bool IsPowerArmorFrame(const RE::TESForm* a_base);

	// Whether this item is the frame itself as armor, which the engine puts on an actor as it gets into a frame and takes
	// off as it gets out: armor with PowerArmor::GetFrameKeyword, or PowerArmor::GetDefaultFrame (what the engine itself
	// looks for, 1.11.240).
	[[nodiscard]] bool IsFrameItem(const RE::TESForm* a_item);

	// Whether this item is a power armor piece (armor with the ArmorTypePower keyword), the frame item aside.
	[[nodiscard]] bool IsPowerArmorPiece(const RE::TESForm* a_item);

	// The frame item the engine would put on the actor were it switched into a frame now (PowerArmor's frame pick, 2219424
	// in 1.11.240, picking afresh): the first frame item one of whose own keywords is on an item the actor has equipped,
	// else the default frame item. 0 when there is none. See ArmorFrames::ChoosePick.
	[[nodiscard]] std::uint32_t FramePick(RE::Actor* a_actor);

	// An item that makes the engine pick this frame item for an actor that has it on (FramePick): armor that is neither a
	// frame item nor a piece, with a keyword of the frame item's own (not the frame keyword or ArmorTypePower, which every
	// frame item has); one of a_prefer if one will do, else the first in the game's list (a vault suit for the plain
	// frame). 0 when none is (a frame item with no keyword of its own, as the default one; or no frame item here).
	[[nodiscard]] std::uint32_t FrameKey(std::uint32_t a_frame, const std::vector<std::uint32_t>& a_prefer);

	// Gives the actor the item if it has none and equips it, for the frame pick (FrameKey).
	void PutOnForPick(RE::Actor* a_actor, std::uint32_t a_item);

	// In power armor: gives the actor these pieces and weapons (if it doesn't have them) and equips those it doesn't wear
	// yet, and takes off the pieces and weapons it wears that are not among them. Nothing else is touched, and nothing
	// leaves its inventory: Apply empties it first, which would take the frame the engine put on it, and clothes put on
	// would go under the armor at best or into the frame's slots.
	// Their pieces and weapons are built with their mods as in WearOnStandIn, and true as there.
	bool WearInArmor(RE::Actor* a_actor, const std::vector<std::uint32_t>& a_items, const std::vector<Protocol::ItemMods>& a_mods);

	// The frame the engine has the actor in (ExtraPowerArmor's frame), or none.
	[[nodiscard]] RE::NiPointer<RE::TESObjectREFR> PowerArmorFrameOf(RE::Actor* a_actor);

	// Switches the actor into the frame at once, as the game's SwitchToPowerArmor does (PowerArmor's switch-in,
	// 2219442): no AI, no package, no climb. The frame's own items are taken out of it first, there and then with the
	// engine's RemoveItem (InventoryStacks; a quest's item stays), so only the pieces it is told to wear go on, and it is given to the actor's base, so getting in is never a theft where the cell has an owner. Main
	// thread; the actor must have its 3D, a high or middle-high process (the switch-in queues the rebuild of its 3D only
	// then: AIProcess::Update3dModel with true, which hands it to TaskQueueInterface::QueueActorUpdateModel) and no power
	// armor yet. Whether the engine has it in that frame now. Its 3D on return is still the one it had: the power armor
	// skeleton is there only once that task has run (HasPowerArmorSkeleton), so nothing of the new skeleton, biped or
	// collision may be read right after this.
	// A mirror (an NPC a friend's game runs, MirrorFrames) may be switched into a copy placed for it too; with a_keepItems
	// (a mirror only) the copy is not emptied: the pieces put in it go on with the switch-in.
	bool SwitchIntoPowerArmor(RE::Actor* a_actor, RE::TESObjectREFR* a_frame, bool a_keepItems = false);

	// The actor's power armor state as the engine has it (ExtraPowerArmor: 1 getting in, 2 in, 3 to 6 getting out), 7 with none.
	[[nodiscard]] std::uint8_t PowerArmorState(const RE::Actor* a_actor);

	// The frame the actor is getting into: the furniture it occupies, until the engine has it in (then PowerArmorFrameOf).
	[[nodiscard]] RE::NiPointer<RE::TESObjectREFR> FrameEntered(const RE::Actor* a_actor);
	// The power armor pieces in a frame, and the mods on them, as ReadMods says a worn one's (a frame item, and a form made
	// at runtime, left out).
	struct FramePieces
	{
		std::vector<std::uint32_t>      items;
		std::vector<Protocol::ItemMods> mods;
	};
	[[nodiscard]] FramePieces PiecesIn(const RE::TESObjectREFR* a_frame);
	// Our player's gear with the pieces in the frame they are getting into: a friend's stand-in climbs into a copy that
	// shows them. The engine puts them on our player only seconds later, as the climb ends.
	void AddEnteredPieces(const RE::Actor* a_actor, Protocol::Equipment& a_gear);

	// Whether an anim graph preload of the actor's (ExtraAnimGraphPreload) is still loading on the background loader thread.
	[[nodiscard]] bool PowerArmorPreloadPending(RE::Actor* a_actor);

	enum class ExitResult
	{
		kOut,      // out of it
		kWaiting,  // an anim graph preload of its still loading: nothing begun over it, or the exit left in state 4; tried again
		kFailed,   // begun and not out (said by the caller)
		kRefused,  // not a mirror in that copy, or getting in
	};

	// Takes a mirror out of the frame copy placed for it (MirrorFrames): the engine's own exit, its steps run one after
	// another as its update runs them for an actor whose process is not high (no exit animation), the pieces moved back into
	// the frame, its race and 3D given back. Begun without the engine's preload of its own 3D (bPreloadPAExit off for that
	// call), and never begun or carried on over a preload still loading: waited on for at most a_wait, else kWaiting. From
	// state 2 (in) it begins; from 3 to 5 (an exit begun and left) it is carried on. Only a mirror, only out of that frame.
	// Main thread.
	ExitResult SwitchOutOfPowerArmor(RE::Actor* a_actor, RE::TESObjectREFR* a_frame, std::chrono::milliseconds a_wait = std::chrono::milliseconds(0));

	// The last resort for our player sent out of a borrowed frame again and again and still in it (FrameLoan::ForcesOut): the
	// same steps of the engine's own exit, run to their end at once (no exit animation, set down where they stand, the engine
	// left to step them clear of the frame), from wherever the exit stands (2 in, 3 to 5 begun and left). Never over an anim
	// graph preload still loading (kWaiting: tried again later), never on a body. Only out of the frame the engine has them
	// in (a_frame). Main thread.
	ExitResult ForceOutOfPowerArmor(RE::PlayerCharacter* a_player, RE::TESObjectREFR* a_frame);

	// What the engine's own exit of our player lets go of and ForceOutOfPowerArmor's steps (no animation) leave behind: the
	// exit's input layer, held minutes later on the rig (no move, no jump, no Pip-Boy, no HUD), and the power armor HUD open
	// out of the suit. 1.11.240, read in its code: the exit's begin (+98C099, for the player only) puts the layer on the
	// FRAME's reference ("SwitchFromPowerArmor", events 0x5E5 off: +4FE760), and the exit lets it go from the furniture
	// the actor still occupies (+98A4A5: the reference's layer release, +4FE860, ID 2200873). Run at once, our player is out
	// of the frame by then, and the release finds no furniture. So it is let go of here from a_frame, the engine's own
	// release (it does nothing to a reference with no layer); a layer of that name still held after that has every event
	// on it turned back on. Only once our player is out of the suit. What it found and did, for the log; empty when nothing
	// was left. Main thread.
	std::string MendAfterForcedExit(RE::PlayerCharacter* a_player, RE::TESObjectREFR* a_frame);

	// The engine's own animated climb into a frame and out of it, run step by step on a puppet for the dev channel's
	// paclimb (an experiment: a friend's stand-in climbing in and out as their player does, rather than switched at once).
	// 1.11.240, read in its code. In: a furniture package sets the actor's current furniture (+D3A110), picks the nearest
	// free marker and its entry point (+D37400), walks the actor there and starts the furniture (+D34EB0 -> +D34950), which
	// plays the entry idle (EnterFromStand) and calls the begin-enter (+989C00). The idle's graph event reaches
	// ChairEnterHandler (+DFCE60), which switches the actor in (+989D90 with 1). Out: the exit's begin (+98BE40) and its
	// step (+98B580) to state 5, the actor human again and still sitting in the frame; the get-up (ExitToStand) stands it
	// up, and with interactingState 0 the finish (+98B8C0) lets go of the frame (the engine's update, +98CF80).
	// Each says what it did; "error: ..." when it was refused. Only a puppet, only a power armor frame. Main thread.
	std::string ClimbSetUp(RE::Actor* a_actor, RE::TESObjectREFR* a_frame);  // current furniture and marker; the entry point
	std::string ClimbStart(RE::Actor* a_actor);                               // the furniture start, once (tried again until sitting)
	std::string ClimbOutBegin(RE::Actor* a_actor);                            // begin and step to state 5
	std::string ClimbGetUp(RE::Actor* a_actor);                               // Actor::InitiateGetUpPackage (vfunc 0xF9)
	std::string ClimbOutFinish(RE::Actor* a_actor);                           // the finish, once the get-up is done
	std::string ClimbStatus(RE::Actor* a_actor);
	[[nodiscard]] bool ClimbRefused(std::string_view a_answer);              // one of the above said "error: ..."
	// What a friend's stand-in climbs by (StandInClimb). One climb is watched at a time.
	[[nodiscard]] std::optional<Puppets::Motion> ClimbEntry(const RE::Actor* a_actor);  // the entry point it was set up for
	[[nodiscard]] bool ClimbHolds(const RE::Actor* a_actor);                  // started and not yet let go, in or out
	[[nodiscard]] bool ClimbHoldsAnother(const RE::Actor* a_actor);           // another actor's climb runs
	void               ClimbStop(RE::Actor* a_actor);                        // over, or given up: let go where it stands, no longer watched

	// The frame copy a stand-in climbs into, given these power armor pieces, built as a stand-in's are (their mods, without
	// the effects that would act here), in place of what it held. A frame's 3D shows what it held as it loaded: filled as it
	// is placed, it is drawn with them. Emptied again later, it is still drawn with them. Only a copy of ours. Main thread.
	void FillFrameCopy(RE::TESObjectREFR* a_frame, const std::vector<std::uint32_t>& a_items, const std::vector<Protocol::ItemMods>& a_mods);
	void EmptyFrameCopy(RE::TESObjectREFR* a_frame);
	// Has the engine draw what a frame copy of ours holds on its 3D again, as it does after a piece goes on a frame. A copy
	// filled after its 3D loaded (FrameKit) is drawn with what it held then until this runs. Nothing for one with no 3D,
	// which is drawn with what it holds as its 3D loads. Main thread.
	void RedrawFramePieces(RE::TESObjectREFR* a_frame);
	// The bases of the power armor pieces a frame holds, one entry for each piece (FrameKit::Holds). Main thread.
	[[nodiscard]] std::vector<std::uint32_t> FramePieceBases(RE::TESObjectREFR* a_frame);
	// A friend's pieces drawn on a frame of our world in place of its own (SuitBook.h). Its inventory is neither read nor
	// changed. How many parts went on. The engine draws the frame's own again whenever it draws it (its 3D loading, a piece
	// put on), and DrawOwnPieces has it do so now. FrameLook: the mods whose models the frame lists as drawn. Main thread.
	std::size_t                              DrawFramePieces(RE::TESObjectREFR* a_frame, const std::vector<Protocol::LentItem>& a_kit);
	void                                     DrawOwnPieces(RE::TESObjectREFR* a_frame);
	[[nodiscard]] std::vector<std::uint32_t> FrameLook(RE::TESObjectREFR* a_frame);
	// Each frame: the watched climb's states logged as they change, and the frame's 3D dropped once the actor is switched
	// in (as SwitchIntoPowerArmor does). Nothing when no climb is watched.
	void ClimbFrame();

	// Whether the actor's 3D is built on the power armor skeleton: the one the switch-in's queued rebuild gives an actor
	// in a frame, which has bones its own skeleton has not. Power armor pieces are modelled for those bones.
	[[nodiscard]] bool HasPowerArmorSkeleton(RE::Actor* a_actor);

	// The rotation of the actor's left thigh (LEG_BONE, which both skeletons have) relative to its parent, row by row:
	// what its animation graph writes each frame it plays something (see ArmorFrames::Stride). False when its 3D or the
	// bone is not there.
	bool LegRotation(RE::Actor* a_actor, float (&a_out)[9]);

	// How far apart the actor's feet are as drawn (the world positions of its LLeg_Foot and RLeg_Foot, units): a walk swings
	// it from about nothing to a stride and back, a pose held while gliding keeps it. False when its 3D or a bone is not there.
	// For the rig's reads (anim feet=).
	bool FeetApart(RE::Actor* a_actor, float& a_out);

	// The engine keeps a frame persistent while an actor is in it (BGSDynamicPersistenceManager::PromoteReference, owner
	// the power armor race) and lets it go as the actor's exit finishes; an actor deleted in its frame never gets out, so
	// the frame is let go here, as that exit does, before both are deleted. Nothing is done to a frame no actor was
	// switched into: DemoteReference finds no promotion by that owner on it and returns (ExtraDataList::
	// RemovePromotedRefOwner false; read from disk, 1.11.240), so every frame of ours may be let go before it is deleted.
	void ReleasePowerArmorFrame(RE::TESObjectREFR* a_frame);

	// A frame of our world held persistent by our own word, and let go of again (FrameLoans holds a frame of ours while it is
	// lent: FrameLoan::ChooseHold). The engine frees a frame made at runtime as its cell unloads unless something holds it
	// so; held, it stays in memory (its 3D unloaded) wherever our player goes. The owner is the frame's own base, never the
	// power armor race the engine promotes a worn frame for: a demotion takes only its own owner's promotion off a reference
	// (ExtraDataList::RemovePromotedRefOwner, see ReleasePowerArmorFrame), so ours never lets go of a wear's, nor a wear's
	// of ours. HoldFrame: true when the engine took the promotion. LetGoOfFrame: the engine's answer, true only when no
	// owner is left holding the frame (ExtraDataList::RemovePromotedRefOwner): false when another still holds it (a quest
	// alias, the engine's own while worn), ours taken off all the same.
	bool HoldFrame(RE::TESObjectREFR* a_frame);
	bool LetGoOfFrame(RE::TESObjectREFR* a_frame);

	// Whether a reference is persistent now (the form flag the engine sets as it promotes one).
	[[nodiscard]] bool IsPersistent(const RE::TESObjectREFR* a_ref);

	// Puts the grenade or mine among these items in the actor's hand the way the combat AI does before
	// a throw: through the equip manager, in the weapon's own slot. The console's equipitem leaves a
	// throwable in an NPC's inventory but never in the engine's equipped list (the one the throw
	// animation's weaponAttach event shows and WeaponFire launches), so a replayed throw played
	// empty-handed. One is given when the actor has none left (a replayed throw spends it). Returns
	// whether the engine lists it as equipped afterwards; false when the items hold no throwable.
	bool HoldThrowable(RE::Actor* a_actor, const std::vector<std::uint32_t>& a_items);

	// How often a throwable's 3D was asked of the engine's AttachWeapon (its equip path loads none on
	// an NPC); for the status line.
	std::uint32_t AttachesAsked();

	// What the engine lists as equipped on the actor (form@equipIndex, a weapon's preloads), and the state
	// of a throwable's 3D in its biped: for the log and the equipped dev command.
	std::string DescribeHeld(RE::Actor* a_actor);

	// The grenade or mine the engine lists as equipped on the actor, or null.
	RE::TESObjectWEAP* HeldThrowable(RE::Actor* a_actor);

	// The node of that name anywhere under a_root, or null (also when the object by that name is no node).
	RE::NiNode* ChildNode(RE::NiAVObject* a_root, std::string_view a_name);

	// The child of a_node (not deeper) with that name, or null.
	RE::NiAVObject* DirectChild(RE::NiNode* a_node, std::string_view a_name);

	// What hangs under the actor's hand and weapon nodes (the children's names; the engine's WeaponLeft with
	// where it sits and what it holds): where a throwable's model is during a throw, for the log.
	std::string DescribeHands(RE::Actor* a_actor);

	// What the engine looks at as our player tries to get into a frame (see FrameUse.h): its tilt, its markers' users,
	// and the engine's own two answers. Main thread (the use hook, on the engine's seating thread, reads our player's
	// part from ShareSeat's word instead).
	[[nodiscard]] FrameUse::Facts FrameUseOf(RE::TESObjectREFR* a_frame);

	// Puts down our player's seat word (FrameUse::Seat: busy, the furniture they occupy, the frame they wear) for the use
	// hook below, which runs on the engine's seating thread and reads our player's state only from it. Each frame, on the
	// main thread; ClearSeat during a loading screen.
	void ShareSeat();
	void ClearSeat();

	// That, with what else holds our player off it (FrameUse::Holds: the gate asked to look, FrameAsk::kLook, nothing told;
	// its activation block; its state; our player's input), for the log and the paframes dev command.
	std::string DescribeFrameUse(RE::TESObjectREFR* a_frame);

	// The reference's ExtraFlags word (EXTRA_DATA_TYPE::kFlags), 0 without one: Papyrus's BlockActivation sets bit 0 (value 1) in
	// it on 1.11.240, as the rig verified (Skyrim uses 0x2) (DescribeFrameUse's `flags=`, FrameUse::Holds::activationBlocked).
	// Read-only; for the refinfo dev command, where a dropped item's copy (Drops blocks those) shows the bit. Main thread.
	[[nodiscard]] std::uint32_t ExtraFlagsOf(const RE::TESObjectREFR* a_ref);

	// Our player as the engine has them for furniture: their sit state, the furniture they occupy, the frame they wear or
	// left last, the frame they last asked to get into, and whether an input layer has the Activate user event off (by
	// the layers' names) or their input is blocked. For the log and paframes. Main thread.
	std::string DescribePlayerUse();

	// Patches TESFurniture::Activate's call into the player's furniture use (FrameUse::USE_CALL): as our player gets into
	// a frame, what would have the engine say "You cannot use this at this time." is mended first (FrameUse::ChooseMend),
	// and a refusal is logged with what the engine found (DescribeFrameUse). The player's furniture enter's message, the
	// other place the game says it, is logged too (FrameUse::ENTER_MESSAGE_CALL). Each call is patched only where
	// 1.11.240 has it. Once, at load.
	void InstallFrameUse();

	// What is asked of a frame when the gate is asked.
	enum class FrameAsk
	{
		kEnter,     // our player gets in (before anything is mended or the engine starts getting them in)
		kTransfer,  // our player opened its inventory (Transfer): the menu is closed again
		kOther,     // someone else here got in (a companion ordered into it): they are sent out again (RemotePlayers)
		kLook,      // only asked whether our player would be kept out (DescribeFrameUse): nobody is told, nothing is counted
	};

	// Asked as our player gets into a frame or opens its inventory, and as anyone else here is found in one: true keeps
	// them out (RemotePlayers::KeepOutOfFrame, which says why on the HUD). a_by: who (null for our player). The main thread,
	// but for our player getting in (kEnter), and the look at the frame that comes with it (kLook): the engine seats them on
	// another thread (a job of its own), beside the main one.
	using FrameGate = bool (*)(RE::TESObjectREFR* a_frame, FrameAsk a_ask, const RE::Actor* a_by);
	void SetFrameGate(FrameGate a_gate);

	// The copies our player is kept out of now, by their handles, each frame from the main
	// thread: the container menu's hook closes Transfer on one as the menu is shown (on the UI's thread).
	void SetTransfersKeptOut(std::vector<RE::ObjectRefHandle> a_handles);

	// Hooks the container menu's messages in its vtable, for a frame's Transfer (kTransfer), and its frame, for
	// RedrawContainerMenu. Once, at load.
	void InstallFrameGate();

	// Main thread: the open container menu is closed, as soon as the UI may be told (nothing when none is open).
	void CloseContainerMenu();

	// Any thread: the open container menu draws both its lists again (on the UI's thread, in its own code: its next frame or
	// an update message posted to it, whichever is first), after an item was put in or taken out from outside the menu,
	// which it doesn't draw by itself until the player's next move in it. Waits while its quantity box is up. A request
	// made while none is open is dropped as the next one shows. ContainerMenuRedraws: how many it drew;
	// DescribeContainerRedraw: that and each step's count (`gifts`).
	void          RedrawContainerMenu();
	std::uint32_t ContainerMenuRedraws();
	std::string   DescribeContainerRedraw();

	// What that hook mended and logged, for the paframes dev command.
	std::string DescribeFrameMends();
}
