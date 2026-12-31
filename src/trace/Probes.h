#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string_view>

#include "trace/Mark.h"

// The engine trace's probes (docs/ENGINE-TRACE.md): the engine functions a rig run can count and order, named here and
// nowhere else. A probe is never an address typed in by someone: `enginetrace on` takes names from this table only, and
// every place it patches is checked against what 1.11.240 has there first (its bytes, its call's target, its vtable
// slot's function), so a game, a library file or another plugin's hook that differs gets a refusal in the log, not a
// patch. Trace.cpp spells each Address Library ID out again as a REL::ID with its +RVA (for tools/addrcheck.ps1 and
// the engine audit) and checks the two lists agree at compile time; tests/EngineTraceTests.cpp checks the table.
//
// Each probe was read in the game's own code (1.11.240, decompiled) before it went in: its prologue, that no jump lands
// inside the bytes moved, and what its arguments are. None of the moved instructions reads memory relative to the
// instruction pointer or branches, so they run the same from the probe's stub.
namespace Trace::Probes
{
	enum class Kind : std::uint8_t
	{
		kEntry,  // the function's first instructions moved to a stub: every caller, direct or through a vtable
		kCall,   // one call instruction (E8 rel32) sent through a stub: that caller only
		kSlot,   // one vtable slot pointed at a stub: calls through that class's vtable only
		kMark,   // nothing patched: a point in the plugin's own code (Trace::Mark, Mark.h)
		kWrap,   // like an entry, but the stub calls the rest and records again as it returns (extra 0: entered, 1: returned)
	};

	// Which argument register a probe's tag or extra is read from, and how.
	enum class From : std::uint8_t
	{
		kNone,
		kRcx,
		kRdx,
		kR8,
		kCaller,  // where the call returns to, as an RVA of the game's (0: outside its image, as one of our hooks); not a wrap's
	};

	enum class As : std::uint8_t
	{
		kInt,   // its low 32 bits (a stage, a bool)
		kForm,  // a TESForm*: its form ID (0 for null)
		kPtr,   // a pointer of another kind: its low 32 bits
		kFormAt,  // a pointer to a TESForm* (a BGSObjectInstance, whose object comes first): that form's ID (0 for null)
	};

	struct Arg
	{
		From from = From::kNone;
		As   as = As::kInt;
	};

	// Whether the argument names a form (an item, a faction), so two probes' rows can be matched by it.
	constexpr bool NamesForm(const Arg& a_arg)
	{
		return a_arg.from != From::kNone && (a_arg.as == As::kForm || a_arg.as == As::kFormAt);
	}

	inline constexpr std::size_t MAX_MOVED = 16;

	struct Probe
	{
		std::string_view name;
		Kind             kind;
		std::uint32_t    id;      // Address Library ID: the function (entry), the function holding the call or the thunk (call, wrap), the vtable (slot)
		std::uint32_t    rva;     // where 1.11.240 has it: the function, the call instruction or thunk, the vtable
		std::uint32_t    at;      // call, wrap: the place's offset from the ID's function; slot: the slot's index
		std::uint32_t    target;  // call, slot: the function called there, by RVA
		std::array<std::uint8_t, MAX_MOVED> moved{};  // entry, wrap: the whole instructions moved to the stub, as the game has them
		std::uint8_t     movedSize = 0;
		std::uint8_t     ripDisp = 0;  // entry: where in the moved bytes a rip-relative disp32 is (0: none), set again for the stub's place
		MarkId           mark{};       // mark: the number senders use (Mark.h)
		Arg              tag;            // what each row and filter names: an actor's form ID, a quest's
		Arg              extra;          // a second number for the row (a stage, a flag)
		bool             actor = false;  // the tag is an actor's form ID: `enginetrace only` applies
		bool             ordered = false;  // its calls go to the ring by default (`enginetrace ring` changes it)
		std::string_view what;           // one line, for `enginetrace list`
	};

	// Shorthands for the table.
	inline constexpr Arg NONE{};
	inline constexpr Arg RCX_FORM{ From::kRcx, As::kForm };
	inline constexpr Arg RDX_FORM{ From::kRdx, As::kForm };
	inline constexpr Arg RCX_INT{ From::kRcx, As::kInt };
	inline constexpr Arg RDX_INT{ From::kRdx, As::kInt };
	inline constexpr Arg R8_INT{ From::kR8, As::kInt };
	inline constexpr Arg R8_FORM_AT{ From::kR8, As::kFormAt };
	inline constexpr Arg CALLER{ From::kCaller, As::kInt };
	inline constexpr Arg RCX_PTR{ From::kRcx, As::kPtr };
	inline constexpr Arg RDX_PTR{ From::kRdx, As::kPtr };

	// A probe's moved bytes, padded to MAX_MOVED.
	constexpr std::array<std::uint8_t, MAX_MOVED> Bytes(std::initializer_list<std::uint8_t> a_bytes)
	{
		std::array<std::uint8_t, MAX_MOVED> out{};
		std::size_t                         i = 0;
		for (const auto b : a_bytes) {
			out[i++] = b;
		}
		return out;
	}

	constexpr Probe Entry(std::string_view a_name, std::uint32_t a_id, std::uint32_t a_rva, std::initializer_list<std::uint8_t> a_moved, Arg a_tag, Arg a_extra, bool a_actor,
		bool a_ordered, std::string_view a_what, std::uint8_t a_ripDisp = 0)
	{
		return Probe{ .name = a_name, .kind = Kind::kEntry, .id = a_id, .rva = a_rva, .at = 0, .target = 0, .moved = Bytes(a_moved),
			.movedSize = static_cast<std::uint8_t>(a_moved.size()), .ripDisp = a_ripDisp, .tag = a_tag, .extra = a_extra, .actor = a_actor, .ordered = a_ordered, .what = a_what };
	}

	// A wrapped function: entered (extra 0) and returned from (extra 1), on the thread that ran it. Only for code that takes
	// no stack arguments and whose moved instructions neither move rsp nor address memory by it: the stub calls on with a frame
	// of its own (Stub::Build's a_wrap). a_function + a_offset is the place patched (a thunk with no ID of its own).
	constexpr Probe Wrap(std::string_view a_name, std::uint32_t a_function, std::uint32_t a_offset, std::uint32_t a_rva, std::initializer_list<std::uint8_t> a_moved, bool a_ordered,
		std::string_view a_what)
	{
		return Probe{ .name = a_name, .kind = Kind::kWrap, .id = a_function, .rva = a_rva, .at = a_offset, .target = 0, .moved = Bytes(a_moved),
			.movedSize = static_cast<std::uint8_t>(a_moved.size()), .ordered = a_ordered, .what = a_what };
	}

	constexpr Probe Call(std::string_view a_name, std::uint32_t a_function, std::uint32_t a_offset, std::uint32_t a_rva, std::uint32_t a_target, Arg a_tag, bool a_actor,
		std::string_view a_what)
	{
		return Probe{ .name = a_name, .kind = Kind::kCall, .id = a_function, .rva = a_rva, .at = a_offset, .target = a_target, .tag = a_tag, .actor = a_actor, .ordered = true,
			.what = a_what };
	}

	constexpr Probe Slot(std::string_view a_name, std::uint32_t a_vtable, std::uint32_t a_rva, std::uint32_t a_slot, std::uint32_t a_target, Arg a_tag, bool a_actor,
		bool a_ordered, std::string_view a_what)
	{
		return Probe{ .name = a_name, .kind = Kind::kSlot, .id = a_vtable, .rva = a_rva, .at = a_slot, .target = a_target, .tag = a_tag, .actor = a_actor,
			.ordered = a_ordered, .what = a_what };
	}

	constexpr Probe Mark(std::string_view a_name, MarkId a_mark, bool a_actor, std::string_view a_what)
	{
		return Probe{ .name = a_name, .kind = Kind::kMark, .id = 0, .rva = 0, .mark = a_mark, .tag = RCX_FORM, .actor = a_actor, .ordered = true, .what = a_what };
	}

	// The table. Each line's evidence, by +RVA in 1.11.240:
	// - Actor_Reset3D +C742F0 (ID 2229913): (actor, char, uint, char queue, int); runs +CA2550 at once, or hands it to
	//   the task queue (+C48730) when asked to queue and the actor's process allows. Prologue mov [rsp+8],rbx.
	// - Actor_Reset3DRun +CA2550 (2230341): (actor, char, uint, uint): the reset itself; called by Actor_Reset3D
	//   (+C74369) and by the task queue's unpack (+C4E1A4), so its thread says which path ran. mov [rsp+18h],rbx.
	// - AIProcess_Update3dModel +D02600 (2231882): (AIProcess*, actor, bool) (Equipment.cpp names it too). mov [rsp+18h],rbp.
	// - ReleaseList_4C18D0 +4C18D0 (2200153): (bool): drops a reference on each entry of a global list (stride 0x18) and
	//   empties it; called first by +BD7240 and by +BD4F15, +BD525E. mov [rsp+18h],rbx.
	// - TaskQueue_Drain +C45150 (2229181): (queue, float, uint): runs the task queue's messages under its spin lock; called
	//   from +C3488B, +C356BA, +C3660E, +C452AE. mov rax,rsp; mov [rax+8],rbx (7 bytes, two instructions).
	// - JobList_MainStep: +BD7240 (2227626), entered and returned from: +4C18D0(0), +DB30D0, +4DF9B0, +C35690, then four
	//   job lists each waited on by +16884A0, then a tail jump to +C34DD0. The name is older than what it shows: it never
	//   runs on the main thread. It is DynamicJobList's end callback, called by JobListManager::ServingThread (+BD7430,
	//   2227631) after that list's completion event, on the serving thread, inside the serving cycle the main thread
	//   brackets in Main::Update (+BD5190 the kick, +BD51C0 the wait). So `between JobList_MainStep` finds no spans
	//   (offMain counts them); `window` reads it. Its one way in is the 10-byte thunk +BD6D40
	//   (mov rdx,rcx; xor ecx,ecx; jmp +BD7240), reached only through DynamicJobList's handler table (an initialized
	//   .data pointer at +2F31048, handed to the list in +BD44A0); nothing else calls or jumps to +BD7240, and nothing
	//   lands inside the thunk. So the thunk is wrapped: its first two instructions (5 bytes) moved, and the stub calls
	//   +BD6D45 (the jmp) with a frame of its own. +BD7240 takes no stack arguments (sub rsp,28h, then globals only).
	//   The thunk has no ID: BD6CE0's (2227616) + 0x60.
	// - JobList_Wait +16884A0 (2268879): (job list slot*): spins, then waits on the list's event; 39 callers, many a frame.
	//   Counted, not ordered (its rows would fill the ring in seconds). mov rcx,[rcx]; test rcx,rcx (6 bytes; the jne at +6 is where the stub goes back to).
	// - Actor_Update: Actor's vtable (+25683B0, ID 1455516) slot 0xCF, +C648A0 (2229751): NPCs' and stand-ins' update
	//   (PlayerCharacter's vtable has its own, +D58F50). Puppets hooks the same slot when the first stand-in is made: either
	//   order chains.
	// - Actor_MoveStep +C66910 (2229759): (actor, float): the movement step, called from +C66280. mov rax,rsp; push rbp; push rdi.
	// - Actor_ApplyMovementDelta +CAB070 (2230460): slot 0xAD of Actor's and PlayerCharacter's vtables (+2568918, +256CEA0),
	//   so an entry probe sees both. mov rax,rsp; mov [rax+10h],rbx.
	// - Actor_SetPosition +C60B50 (2229706): slot 0xCA of both vtables. push rbx; push rsi; sub rsp,28h.
	// - REFR_SetLocation +513DB0 (2201138): what every placing ends in (Actor_SetPosition among them), and what the movement
	//   step and the physics (+5179C0) call without it. Extra: the caller, so a run names who moved an actor. mov [rsp+18h],rbx.
	// - Actor_Swim +CA5F90 (2230399): (actor, bool): sets or clears the swimming flag (0x400 of +0x128). mov [rsp+8],rbx.
	//   Only when the flag changed, it performs ActionSwimStart_DO or ActionSwimStop_DO (+32172A8, +32172E0) with the action
	//   data Actor_PerformAction builds; called by the water step of Actor's update (+C648A0: +C656F2, +C6591E, +C65CBF)
	//   and by +D584CB.
	// - VM_DispatchMethodCall: the VM's DispatchMethodCall on a script object, IVirtualMachine slot 0x2D in VirtualMachine's
	//   vtable (+28FB520), +211D030 (2315168): a 29-byte thunk that passes a false flag on to +2129210 (2315262), the queued
	//   call itself. Probed at the thunk, not at +2129210, which the VM's SendEvent (slot 0x2B, +211C500) also calls for every
	//   script an event reaches. A native or a plugin queues a method this way (Papyrus.h's CallOn and CallMethod); the
	//   thunk's only references are data (the slot at +28FB688, and +40B9FA8), none a jump into it. Counted, not ordered.
	//   sub rsp,38h; mov rax,[rsp+60h] (9 bytes: the stub runs the stack read at the caller's rsp).
	// - Actor_Subgraph_CB3560 +CB3560 (2230557), Actor_WeaponSubgraph_CB37A0 +CB37A0 (2230558): (actor, bool): the actor's
	//   graph and weapon subgraph steps (AIProcess_IsWeaponSubgraphFinishedLoading in the second). push rbp; push rbx;
	//   push rdi; lea rbp,[rsp-47h].
	// - Actor_PerformAction +CD6C60 (2231177): (actor, action, target): an action performed (TESActionData, priority 2, run
	//   by +DC0250); Puppets performs the swim's and a drink's on a stand-in by it. Tag: the actor; extra: the action's form
	//   ID. push rbx; sub rsp,90h.
	// - LoopingActivate_Handle +E00360 (2235378): LoopingActivateHandler's handler (slot 1 of +2574920): the graph's
	//   `LoopingActivate` event, each sip of a drink from water; for the player it activates the water again (+D69AA0).
	//   Tag: the actor (rdx). sub rsp,28h; cmp rdx,[rip+..] (the disp32 at byte 7 set again for the stub; the jne at
	//   +E0036B is past the moved bytes and nothing lands inside).
	// - Anim_ReevaluateGraphState +E00390 (2235379): slot 1 of ReevaluateGraphStateHandler (vtable +2574938), the engine's
	//   handler of the graph event "ReevaluateGraphState" (handler, actor, event). It performs ActionInitializeGraphToBaseState
	//   (ActionInitializeToBaseState_DO) on the actor, whose idles put the graph in its base state, or back in the swim
	//   while the actor's move mode swims. The swim's modifiers send it on "SwimStop" (ActionState.h). Tag: the actor.
	//   mov [rsp+8],rbx.
	// - TESQuest_SetStage +66B550 (2207743): (quest, uint16 stage). mov [rsp+10h],rbx.
	// - TESQuest_SetCompleted +66ACE0 (2207732): (quest, bool): sets or clears the completed flag (2 of +0xF4). push rbx;
	//   sub rsp,30h.
	// - ExtraDataList_SetOwner +27AC00 (2190115): (a reference's extra data list, owner form, bool): sets a reference's
	//   ExtraOwnership, or takes it off for a null owner. ObjectReference.SetActorRefOwner's native (+115CE00, 2253534,
	//   registered in +115F4A0) calls it with the reference's list and the actor, so the workshop scripts' AssignActor lands
	//   here; 23 direct callers, none a frame's (TESObjectREFR::SetOwner +562380 among them). Tag: the owner (an actor for
	//   SetActorRefOwner: `only` filters it); extra: the bool. push rbp; push r12; push r14; push r15 (8 bytes).
	// - QuestEvent_668260 +668260 (2207701): (uint kind, pointer): fills an event and sends it through +6807B0's source.
	//   No direct caller in the decompile (a function-pointer table's). sub rsp,38h; mov [rsp+20h],ecx.
	// - Sky_ForceWeather +6BFCE0 (2208861): (sky, weather, bool override): the weather at once; clears the player's weather
	//   region pick (+30EB310's state + 0x48). Called by Sky_SetWeather with no current weather (+6BFBCA), by +835803 and
	//   by the task queue's unpack (+C4ED1C, task 0x35), which the console's fw queues (+5D1430, 2204793). The console's
	//   optional second parameter is override, so a bare `fw <weather>` sets the default weather, not a forced one.
	//   Tag: the weather; extra: override. mov [rsp+8],rbx.
	// - Sky_SetWeather +6BFB60 (2208859): (sky, weather, bool override, bool accelerate): with no current weather it is
	//   ForceWeather; else forced (override) or the default weather, which also clears the region pick. Called by the
	//   console's SetWeather (+5CFA5D), +D7657D and +118A9B0. Tag: the weather; extra: override. cmp qword [rcx+48h],0
	//   (5 bytes; the je at +6BFB65 reads its flags after the stub's jump back, and nothing lands inside).
	// - Regions_Pick_DA6DD0 +DA6DD0 (2233969): (cell, position*, region state*): the regions over a position in a cell,
	//   the weather region among them; called by the player's region state on a cell change (+DA6A53) and a hot load
	//   (+DA6B2C), and by the sky into a state of its own (+6C2515, from the cell loader's task +4A96E0, 2199857, only
	//   while the sky has no weather). The cell change's pick runs on the thread that moves the player into the cell,
	//   since PlayerCharacter::SetParentCell (+D5C4D0, 2232940) sends the event. On a walk over a cell's edge the rig
	//   counted it off the main thread. Tag: the cell. mov rax,rsp; mov [rax+10h],rbx.
	// - TESObjectREFR_SetDelete +4FAAE0 (2200787): (reference, bool): TESForm's SetDelete (slot 0x28) in the vtables of
	//   TESObjectREFR, Hazard, Explosion and the projectiles; Actor's own (+C81450) calls it first. ObjectReference.Delete's
	//   native (+11546B0, 2253403) calls the slot, as does the plugin's deletion of a copy (WorkshopSync's Bury). Direct
	//   callers +2FEF35, +B9C2C9, +C81460; nothing jumps inside its first bytes. Counted, not ordered (a projectile goes
	//   through it). Tag: the reference; extra: deleted or not. push rsi; push rdi; sub rsp,78h (7 bytes).
	// - Budget_AddObject +3903E0 (2195107), Budget_RemoveObject +3905A0 (2195108): (budget's ref&) (WorkshopSync.cpp
	//   names both). mov [rsp+20h],rbx.
	// - Console_RunQueuedCommands +1036880 (2248538): the console queue's walk, once a frame from Main::OnIdle's call at
	//   +C34794 (ConsoleQueue hooks that call, not this entry). mov rax,rsp; sub rsp,478h (10 bytes; the rip-relative cmp
	//   at +0xA stays where it is).
	// - Script_CompileAndRun +5B2690 (2204287): (Script*, compiler, int compiler name, target ref): one console line run,
	//   called by the walk (+1036983) and by +A73582, +A73CC9, +1038E7F. Tag: the Script's low bits. mov [rsp+10h],rbx.
	// - Actor_SetGhost +C5D360 (2229669): (actor, bool): sets or clears the ghost flag in its extra data; the console's
	//   SetGhost (+5CEE74) and 9 others call it. mov [rsp+18h],rbp.
	// - Actor_AddToFaction +C8F9F0 (2230113): (actor, faction, rank), from the console's addtofaction (+5D36BC) and
	//   +5EFACA. mov [rsp+8],rbx. Actor_RemoveFromFaction +C8FB70 (2230115): (actor, faction), from removefromfaction
	//   (+5D3757) and one more. push rbx; sub rsp,20h.
	// - Actor_KillImpl +CA00C0 (2230339): (actor, killer, damage, bool, bool): the kill itself, slot 0x117 of Actor's
	//   vtable, and called from +D77B70 and +D78B7B; the console's kill (+5C03D0) reaches it through +C61800, whose task
	//   (+C463C0) runs at once on the thread whose id is at +32FF800 and is queued from any other. It works the protection out again at +CA0297. Extra: the killer's form ID
	//   (0: none). mov [rsp+20h],r9b.
	// - Actor_CalculateEssentialProtected +C5B2B0 (2229621): (actor): kProtected and kEssential worked out again from the
	//   reference's override, its base and its aliases; called by KillImpl (+CA0297), the player's update (+D58FDB, every
	//   frame: counted, not ordered) and four more. push rbx; sub rsp,20h.
	// - ActorEquipManager_EquipObject +CE5E20 (2231392): (manager, actor, instance&, ...): 54 callers, many at a cell's
	//   load: counted, not ordered. Tag: the actor (rdx). Extra: the item's form ID, from the BGSObjectInstance r8 points
	//   to (its object first, which the function reads before anything else), so an order of a give before an equip
	//   matches the same item. Some callers run off the main thread, the task queue's equip among them: task 0x85, queued
	//   by +C4CEC0 (2229317) for Papyrus's Actor.EquipItem (+10F8590, 2251583) and run by the drain (+C45150) on whichever
	//   thread empties the queue, through +C4D320's call at +C50389 of +CA8240 (2230440). mov r11,rsp; mov [r11+20h],rsi.
	// - Actor_GetLevel +C633E0 (2229734) is 16 bytes (two movs and a jmp): not patched at its entry. Its two calls of the
	//   leveled-list code are probed instead: +31939B (2193273 +0x8B) and +317960 (TESLeveledList::CalculateCurrentFormList,
	//   2193259 +0x330), each with the player in rcx (read from +32DD370).
	// - TESObjectREFR_AddInventoryItem +502C70 (2200949): (ref, object, extra, count, ...): an item put into a reference's
	//   inventory, the console's additem's (+522E30) and 36 more callers (leveled lists, a workshop's scrap): counted, not
	//   ordered. Tag: the reference (a container or an actor, never filtered); extra: the item's form ID. mov rax,rsp;
	//   mov [rax+20h],r9d.
	// - The engine's window-message pumps, counted only (a pump nested in a load, a menu or a video shows there):
	//   +C336B0 (2228915) push rbp; push rbx; push rdi; lea rbp,[rsp-47h]. +C33950 (2228916) mov r11,rsp; sub rsp,68h.
	//   +C3A010 (2228984) push rbx; sub rsp,60h. +C3B030 (2228998) sub rsp,68h; xor r9d,r9d. +C42470 (2229119) sub rsp,68h;
	//   mov rax,[rip+disp32] (the global at +32DD150): the one moved instruction that reads rip-relative, its disp32 (at 7 of
	//   the moved bytes) set again for the stub's place.
	// - TESObjectREFR_RemoveItem +500BA0 (2200919): (ref, handle out, RemoveItemData*): TESObjectREFR's vtable slot 0x6D
	//   (the projectiles', explosions' and hazards' too); Actor's own slot (+C9ACD0, 2230239) calls it first (+C9ACF2), so this
	//   one entry sees every reference's removal, an actor's too, and +C9ACD0 is not probed besides. Counted, not ordered.
	//   Tag: the reference (never filtered). mov [rsp+18h],r8.
	// - TemplateItems_CreateInstanceData +2550F0 (2189244, BGSMod::Template::Items::CreateInstanceDataForObjectAndExtra):
	//   (object, extra list, filter, bool): an item's instance built from its template, called by the console's additem
	//   step (+522F4A), inside AddInventoryItem (+502E60) and by three more: counted, not ordered. Tag: the object.
	//   mov [rsp+20h],r9b.
	// - TESAnim_Queue +BD5760 (2227557): PostAllRenderJobList's TESAnim step (its step table at +2F30F50). It hands +BD54F0 to
	//   ActorUpdateJobList and +BD5720 to DynamicJobList, then +2D1B40 -> +4C4990 and +E41160 -> +E55E80 add each animated
	//   root to the scene walk's list (+4C1F70: one reference each, released by +4C18D0 at +BD7240's start) and hand the walk
	//   +4C1A30 to DynamicJobList, which +BD7240 waits on (+16884A0). Those appends come after this cycle's Dynamic ran:
	//   the walk runs in the next serving cycle, between Dynamic's start and +BD7240's wait, its root held meanwhile. So a
	//   TESAnim -> JobList_MainStep window covers where roots are taken and walks queued; the walk itself runs inside a
	//   WalkJob_4C1A30 -> JobList_MainStep one. sub rsp,48h; mov eax,[rip+disp32] (10 bytes; the disp32 at 6, set again for the stub's place).
	// - WalkJob_4C1A30 +4C1A30 (2200155): one root's scene walk (-> +4E5E70, the crash's reader), a job on a worker; rcx is
	//   its entry in the list (stride 0x18). Counted, not ordered: put it in the ring only for a short sub-scene.
	//   mov r11,rsp; push rbp; push rsi (5 bytes).
	// - Actor_Disable +C5D0D0 (2229661): Actor's vtable slot 0xB0, the disable we call: not the player, not disabled
	//   already, it queues task 0x4A (+C4A5F0) and sets moreFlags 0x400. push rbx; sub rsp,20h (6 bytes).
	// - REFR_DisableRun +515FC0 (2201151): the disable itself (task 0x4A's work; a non-actor's slot 0xB0 runs it at once).
	//   It asks for its 3D to be dropped through +C48390 (task 0x15, Set3D(nullptr, false)): queued from anywhere but the
	//   task drain, and run at once inside it. mov r11,rsp; push r15 (5 bytes).
	// - Actor_Drop3D: the call at +C58F81 (+C58D50, 2229568, + 0x231) of +CE06C0, in Actor::Set3D (slot 0x88): reached
	//   only when an actor that has 3D is given none, after its root is let go of (+50C8D0); rcx is the actor (mov rcx,rsi).
	//   So its thread and place in the ring say where an actor's 3D was dropped: our frame, or the engine's task drain.
	// - TaskQueueInterface::QueueUpdate3D +C48470 (2229234) is not probed: it opens with test rdx,rdx; je (a branch can't
	//   be moved), and its only callers are the workshop's (+37E026, +38204D, +38C50A), none of a stand-in's.
	// - The shared workshop's engine steps (docs/DESIGN.md, the shared workshop), each counted and ordered: a workshop change
	//   happens in a game only through these, so a plan counts them in both games and checks each lands once, in the
	//   right game. None is hooked at its entry by the plugin (its hooks are calls inside other functions: +3C1AC7, +3B825E,
	//   +D734F3), so the moved bytes are the game's own.
	//   Workshop_PlaceCurrentReference +398CB0 (2195155): (context): workshop mode's own placement of the held piece, called
	//   by its menu's handler (+B2D370 and four more calls there) and by +397420 (+3975A7). A player's real placement only:
	//   the plugin's finish of a friend's piece never calls it. mov rax,rsp; mov [rax+8],rcx.
	//   Workshop_PutDown +397780 (2195152, a name of ours): (context, bool): the put-down of the held piece, new or moved: the menu's
	//   Accept with a piece held calls it with 0 (+B2D667 for a moved one, +B2D6CF for a new one) and only then, in one mode,
	//   PlaceCurrentReference (+B2D6E2), so a plain Enter on a new piece reaches this and not that (the rig counted 0
	//   PlaceCurrentReference calls for three pieces put down). It ends in MakeReferenceStatic (+3982CD). The plugin never
	//   calls it: the host's move of a friend's piece runs its second half's steps one by one (SharedMove.h). Extra: none (the
	//   bool is read as a whole register here). mov [rsp+10h],dl; mov [rsp+8],rcx.
	//   Workshop_MakeReferenceStatic +38C3B0 (2195055): (ref&): the last step of a placement and of a move's drop, called by
	//   PlaceCurrentReference (+399564), +397780 (+3982CD), +39B9A0 (+39BAA2), +37DF60 (+37E11C), and by the plugin's
	//   finish of a friend's piece, its wire and its move (WorkshopSync.cpp). Tag: the piece. push rsi; sub rsp,50h.
	//   Workshop_ScrapReference +393F30 (2195125): (context, NiPointer&, rewards*): the engine's scrap of a piece, called by
	//   the Scrap dialogue's accept (+3C1AC7, which the plugin's hook takes in a friend's game), +397780 (+3985B9), +39B470
	//   (+39B604) and +3A7AD0 (+3A7BA0). The host's ScrapPiece calls it. It runs FinishDestroyItem (+394206). Tag: none
	//   (a pointer to a pointer). mov rax,rsp; mov [rax+18h],r8.
	//   Workshop_DestroyItem +393220 (2195122): (context, NiPointer&, bool store, bool only disconnect, bool quiet): the
	//   engine's store, and the removal of a piece's wires. Called by the Store dialogue's accept (+3B825E, the plugin's
	//   hook in a friend's game), FinishDestroyItem (+393C21, a piece's wires), +398B20, +39B470, +39B9A0, +39CB40,
	//   CheckSnappedPowerConnections (+3A2BC1) and +3A7AD0. The host's StorePiece calls it. Extra: the store flag.
	//   mov [rsp+20h],r9b.
	//   Workshop_FinishDestroyItem +393660 (2195123): (context, NiPointer&, char): a removed piece's finish, the destroyed
	//   event and the budget. Called by DestroyItem (+3933B9) and ScrapReference (+394206) only. Extra: its flag.
	//   mov rax,rsp; mov [rax+10h],rdx.
	//   PlayerCharacter_GiveCommand +D733A0 (2233152): (NiPointer& actor, NiPointer& target, uint command): the player's
	//   command to an NPC (a settler's job is command 10, SettlerRequests::COMMAND_ASSIGN), called by
	//   TESObjectREFR::ActivateRef (+514701), +5FABC0 (+5FAD0F), SetCommandState (+C746EE) and +D777D0 (+D7787C). Its call of
	//   the event's sender at +D734F3 (+0x153) is the plugin's settler hook, far past the moved bytes. Extra: the command.
	//   push rbp; push rbx; push rsi; push rdi.
	//   SendCommandModeGiveCommand +52C310 (2201591): (NiPointer& actor, NiPointer& target, uint command): the event the
	//   settlement's scripts take a job from, called by GiveCommand (+D734F3, through the plugin's hook) and +C7DB10 (+C7DEAC).
	//   In a friend's game a job at the host's settlement never reaches it. Extra: the command. push rbx; sub rsp,40h.
	//   Console_ShowMap +5C8770 (2204588): the console's ShowMap (ParseParameters, then the marker's MapMarkerData made
	//   visible and, with a second argument of 1, travelable, and the reference's change recorded for the save). Reached only
	//   through the console's command table, no direct call. What MapShare queues for a friend's discovery.
	//   push rbx; sub rsp,170h.
	// - The plugin's own marks (Trace::Mark, nothing patched): f4mp_frame, the frame message's work on the main
	//   thread (main.cpp, extra 0 as it begins and 1 as it ends); f4mp_disable, a stand-in or a copy we disable
	//   (RemotePlayers, Spawns); f4mp_reset3d_queued, a 3D rebuild we queue (Face). So a plan can check none of ours lands
	//   inside JobList_MainStep on the main thread (`enginetrace between`), and our 3D work inside our frames and our frames outside the walk
	//   (`enginetrace window`). The sync's own steps, so a plan can tell a
	//   change asked for from one carried out, and an echo from none: f4mp_ws_request (a workshop request sent to the
	//   host's game, WorkshopSync's PushShared), f4mp_ws_serve (the host's game carrying one out: the finish of a friend's
	//   build or wire, its scrap, its store, its settler job), f4mp_ws_adopt (our piece taken as our copy of the host's),
	//   f4mp_ws_copy and f4mp_ws_copy_gone (a copy of another game's piece made, discarded), f4mp_loot_sent and
	//   f4mp_loot_apply (a container change reported, a friend's put in here, WorldSync), f4mp_map_apply (a friend's map
	//   discovery queued here, MapShare). None of their tags is an actor: never filtered.
	inline constexpr std::array PROBES{
		Entry("Actor_Reset3D", 2229913, 0xC742F0, { 0x48, 0x89, 0x5C, 0x24, 0x08 }, RCX_FORM, RDX_INT, true, true, "an actor's 3D reset asked for (runs it or queues it)"),
		Entry("Actor_Reset3DRun", 2230341, 0xCA2550, { 0x48, 0x89, 0x5C, 0x24, 0x18 }, RCX_FORM, RDX_INT, true, true, "an actor's 3D reset run (at once or from the task queue)"),
		Entry("AIProcess_Update3dModel", 2231882, 0xD02600, { 0x48, 0x89, 0x6C, 0x24, 0x18 }, RDX_FORM, R8_INT, true, true, "an actor's 3D model updated by its AI process"),
		Entry("ReleaseList_4C18D0", 2200153, 0x4C18D0, { 0x48, 0x89, 0x5C, 0x24, 0x18 }, NONE, RCX_INT, false, true, "a global list of references released and emptied"),
		Entry("TaskQueue_Drain", 2229181, 0xC45150, { 0x48, 0x8B, 0xC4, 0x48, 0x89, 0x58, 0x08 }, RCX_PTR, NONE, false, true, "the task queue's messages run"),
		Wrap("JobList_MainStep", 2227616, 0x60, 0xBD6D40, { 0x48, 0x8B, 0xD1, 0x33, 0xC9 }, true, "+BD7240, DynamicJobList's end callback on the serving thread: the drain, then job lists waited on (extra 0: entered, 1: returned)"),
		Entry("JobList_Wait", 2268879, 0x16884A0, { 0x48, 0x8B, 0x09, 0x48, 0x85, 0xC9 }, RCX_PTR, NONE, false, false, "a job list waited on"),
		Slot("Actor_Update", 1455516, 0x25683B0, 0xCF, 0xC648A0, RCX_FORM, true, false, "an NPC's or a stand-in's update (Actor's vtable)"),
		Entry("Actor_MoveStep", 2229759, 0xC66910, { 0x48, 0x8B, 0xC4, 0x55, 0x57 }, RCX_FORM, NONE, true, false, "an actor's movement step"),
		Entry("Actor_ApplyMovementDelta", 2230460, 0xCAB070, { 0x48, 0x8B, 0xC4, 0x48, 0x89, 0x58, 0x10 }, RCX_FORM, NONE, true, false, "an actor's movement applied"),
		Entry("Actor_SetPosition", 2229706, 0xC60B50, { 0x40, 0x53, 0x56, 0x48, 0x83, 0xEC, 0x28 }, RCX_FORM, CALLER, true, false, "an actor placed (extra: who called)"),
		Entry("REFR_SetLocation", 2201138, 0x513DB0, { 0x48, 0x89, 0x5C, 0x24, 0x18 }, RCX_FORM, CALLER, true, false, "a reference's location written, an actor's too (extra: who called)"),
		Entry("Actor_Swim", 2230399, 0xCA5F90, { 0x48, 0x89, 0x5C, 0x24, 0x08 }, RCX_FORM, RDX_INT, true, true, "an actor's swimming set or cleared"),
		Entry("VM_DispatchMethodCall", 2315168, 0x211D030, { 0x48, 0x83, 0xEC, 0x38, 0x48, 0x8B, 0x44, 0x24, 0x60 }, NONE, NONE, false, false, "a method call on a script object queued in the VM"),
		Entry("Actor_Subgraph_CB3560", 2230557, 0xCB3560, { 0x40, 0x55, 0x53, 0x57, 0x48, 0x8D, 0x6C, 0x24, 0xB9 }, RCX_FORM, RDX_INT, true, true, "an actor's graph step"),
		Entry("Actor_WeaponSubgraph_CB37A0", 2230558, 0xCB37A0, { 0x40, 0x55, 0x53, 0x57, 0x48, 0x8D, 0x6C, 0x24, 0xB9 }, RCX_FORM, RDX_INT, true, true, "an actor's weapon subgraph step"),
		Entry("Actor_PerformAction", 2231177, 0xCD6C60, { 0x40, 0x53, 0x48, 0x81, 0xEC, 0x90, 0x00, 0x00, 0x00 }, RCX_FORM, Arg{ From::kRdx, As::kForm }, true, true,
			"an action performed by an actor (tag: the actor; extra: the action)"),
		Entry("LoopingActivate_Handle", 2235378, 0xE00360, { 0x48, 0x83, 0xEC, 0x28, 0x48, 0x3B, 0x15, 0xE5, 0xDA, 0x3E, 0x02 }, RDX_FORM, NONE, true, true,
			"a sip of a looping activate (a drink from water) handled (tag: the actor)", 7),
		Entry("Anim_ReevaluateGraphState", 2235379, 0xE00390, { 0x48, 0x89, 0x5C, 0x24, 0x08 }, RDX_FORM, NONE, true, true,
			"an actor's graph reevaluated by the engine's handler (tag: the actor)"),
		Entry("TESQuest_SetStage", 2207743, 0x66B550, { 0x48, 0x89, 0x5C, 0x24, 0x10 }, RCX_FORM, RDX_INT, false, true, "a quest's stage set (extra: the stage)"),
		Entry("TESQuest_SetCompleted", 2207732, 0x66ACE0, { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x30 }, RCX_FORM, RDX_INT, false, true, "a quest's completed flag set or cleared"),
		Entry("ExtraDataList_SetOwner", 2190115, 0x27AC00, { 0x40, 0x55, 0x41, 0x54, 0x41, 0x56, 0x41, 0x57 }, RDX_FORM, R8_INT, true, false, "a reference's owner set or taken off (tag: the owner)"),
		Entry("QuestEvent_668260", 2207701, 0x668260, { 0x48, 0x83, 0xEC, 0x38, 0x89, 0x4C, 0x24, 0x20 }, RDX_PTR, RCX_INT, false, true, "a quest event sent (extra: its kind)"),
		Entry("Sky_ForceWeather", 2208861, 0x6BFCE0, { 0x48, 0x89, 0x5C, 0x24, 0x08 }, RDX_FORM, R8_INT, false, true, "the sky's weather set at once (tag: the weather; extra: forced)"),
		Entry("Sky_SetWeather", 2208859, 0x6BFB60, { 0x48, 0x83, 0x79, 0x48, 0x00 }, RDX_FORM, R8_INT, false, true, "the sky's weather set or changed to (tag: the weather; extra: forced)"),
		Entry("Regions_Pick_DA6DD0", 2233969, 0xDA6DD0, { 0x48, 0x8B, 0xC4, 0x48, 0x89, 0x58, 0x10 }, RCX_FORM, NONE, false, true,
			"the regions over a position picked, the weather region among them (tag: the cell)"),
		Entry("TESObjectREFR_SetDelete", 2200787, 0x4FAAE0, { 0x40, 0x56, 0x57, 0x48, 0x83, 0xEC, 0x78 }, RCX_FORM, RDX_INT, false, false, "a reference marked deleted or not (extra: which)"),
		Entry("Budget_AddObject", 2195107, 0x3903E0, { 0x48, 0x89, 0x5C, 0x24, 0x20 }, RCX_FORM, NONE, false, true, "a workshop budget's object added"),
		Entry("Budget_RemoveObject", 2195108, 0x3905A0, { 0x48, 0x89, 0x5C, 0x24, 0x20 }, RCX_FORM, NONE, false, true, "a workshop budget's object removed"),
		Entry("Console_RunQueuedCommands", 2248538, 0x1036880, { 0x48, 0x8B, 0xC4, 0x48, 0x81, 0xEC, 0x78, 0x04, 0x00, 0x00 }, NONE, NONE, false, true,
			"the console queue's walk (once a frame, from Main::OnIdle)"),
		Entry("Script_CompileAndRun", 2204287, 0x5B2690, { 0x48, 0x89, 0x5C, 0x24, 0x10 }, RCX_PTR, R8_INT, false, true, "a console line compiled and run (extra: the compiler name)"),
		Entry("Actor_SetGhost", 2229669, 0xC5D360, { 0x48, 0x89, 0x6C, 0x24, 0x18 }, RCX_FORM, RDX_INT, true, true, "an actor's ghost flag set or cleared (extra: on)"),
		Entry("Actor_AddToFaction", 2230113, 0xC8F9F0, { 0x48, 0x89, 0x5C, 0x24, 0x08 }, RCX_FORM, RDX_FORM, true, true, "an actor put in a faction (extra: the faction)"),
		Entry("Actor_RemoveFromFaction", 2230115, 0xC8FB70, { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x20 }, RCX_FORM, RDX_FORM, true, true,
			"an actor taken out of a faction (extra: the faction)"),
		Entry("Actor_KillImpl", 2230339, 0xCA00C0, { 0x44, 0x88, 0x4C, 0x24, 0x20 }, RCX_FORM, RDX_FORM, true, true, "an actor's kill (extra: the killer, 0 for none)"),
		Entry("Actor_CalculateEssentialProtected", 2229621, 0xC5B2B0, { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x20 }, RCX_FORM, NONE, true, false,
			"an actor's protection and essential flags worked out again"),
		Entry("ActorEquipManager_EquipObject", 2231392, 0xCE5E20, { 0x4C, 0x8B, 0xDC, 0x49, 0x89, 0x73, 0x20 }, RDX_FORM, R8_FORM_AT, true, false,
			"an item equipped on an actor (extra: the item)"),
		Call("Actor_GetLevel_31939B", 2193273, 0x8B, 0x31939B, 0xC633E0, RCX_FORM, true, "the player's level read by the leveled-list code at +31939B"),
		Call("Actor_GetLevel_317960", 2193259, 0x330, 0x317960, 0xC633E0, RCX_FORM, true, "the player's level read by CalculateCurrentFormList at +317960"),
		Entry("TESObjectREFR_AddInventoryItem", 2200949, 0x502C70, { 0x48, 0x8B, 0xC4, 0x44, 0x89, 0x48, 0x20 }, RCX_FORM, RDX_FORM, false, false,
			"an item put into a reference's inventory (extra: the item)"),
		Entry("Pump_C336B0", 2228915, 0xC336B0, { 0x40, 0x55, 0x53, 0x57, 0x48, 0x8D, 0x6C, 0x24, 0xB9 }, NONE, NONE, false, false, "the engine pumps window messages (+C336B0)"),
		Entry("Pump_C33950", 2228916, 0xC33950, { 0x4C, 0x8B, 0xDC, 0x48, 0x83, 0xEC, 0x68 }, NONE, NONE, false, false, "the engine pumps window messages (+C33950)"),
		Entry("Pump_C3A010", 2228984, 0xC3A010, { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x60 }, NONE, NONE, false, false, "the engine pumps window messages (+C3A010)"),
		Entry("Pump_C3B030", 2228998, 0xC3B030, { 0x48, 0x83, 0xEC, 0x68, 0x45, 0x33, 0xC9 }, NONE, NONE, false, false, "the engine pumps window messages (+C3B030)"),
		Entry("Pump_C42470", 2229119, 0xC42470, { 0x48, 0x83, 0xEC, 0x68, 0x48, 0x8B, 0x05, 0xD5, 0xAC, 0x69, 0x02 }, NONE, NONE, false, false, "the engine pumps window messages (+C42470)", 7),
		Entry("TESObjectREFR_RemoveItem", 2200919, 0x500BA0, { 0x4C, 0x89, 0x44, 0x24, 0x18 }, RCX_FORM, NONE, false, false, "an item taken out of a reference's inventory"),
		Entry("TemplateItems_CreateInstanceData", 2189244, 0x2550F0, { 0x44, 0x88, 0x4C, 0x24, 0x20 }, RCX_FORM, NONE, false, false,
			"an item's instance data built from its template (tag: the item)"),
		Entry("TESAnim_Queue", 2227557, 0xBD5760, { 0x48, 0x83, 0xEC, 0x48, 0x8B, 0x05, 0x1E, 0xBB, 0x6C, 0x02 }, NONE, NONE, false, true, "TESAnim: the scene walk's roots taken and its jobs queued", 6),
		Entry("WalkJob_4C1A30", 2200155, 0x4C1A30, { 0x4C, 0x8B, 0xDC, 0x55, 0x56 }, NONE, RCX_INT, false, false, "one root's scene walk run on a worker (extra: its entry)"),
		Entry("Actor_Disable", 2229661, 0xC5D0D0, { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x20 }, RCX_FORM, NONE, true, true, "an actor's disable asked for (queues task 0x4A)"),
		Entry("REFR_DisableRun", 2201151, 0x515FC0, { 0x4C, 0x8B, 0xDC, 0x41, 0x57 }, RCX_FORM, NONE, true, true, "a reference's disable run (at once, or task 0x4A in the drain)"),
		Call("Actor_Drop3D", 2229568, 0x231, 0xC58F81, 0xCE06C0, RCX_FORM, true, "an actor's 3D dropped (Actor::Set3D given none)"),
		Entry("Workshop_PlaceCurrentReference", 2195155, 0x398CB0, { 0x48, 0x8B, 0xC4, 0x48, 0x89, 0x48, 0x08 }, NONE, NONE, false, true,
			"workshop mode's own placement of the held piece (a player's)"),
		Entry("Workshop_PutDown", 2195152, 0x397780, { 0x88, 0x54, 0x24, 0x10, 0x48, 0x89, 0x4C, 0x24, 0x08 }, NONE, NONE, false, true,
			"workshop mode puts the held piece down (a player's Accept on a new or moved piece)"),
		Entry("Workshop_MakeReferenceStatic", 2195055, 0x38C3B0, { 0x40, 0x56, 0x48, 0x83, 0xEC, 0x50 }, RCX_FORM, NONE, false, true,
			"a placed or moved workshop piece made static (tag: the piece)"),
		Entry("Workshop_ScrapReference", 2195125, 0x393F30, { 0x48, 0x8B, 0xC4, 0x4C, 0x89, 0x40, 0x18 }, NONE, NONE, false, true, "the engine's scrap of a workshop piece"),
		Entry("Workshop_DestroyItem", 2195122, 0x393220, { 0x44, 0x88, 0x4C, 0x24, 0x20 }, NONE, R8_INT, false, true,
			"a workshop piece stored or its wires removed (extra: the store flag)"),
		Entry("Workshop_FinishDestroyItem", 2195123, 0x393660, { 0x48, 0x8B, 0xC4, 0x48, 0x89, 0x50, 0x10 }, NONE, R8_INT, false, true,
			"a scrapped or stored piece's finish: its destroyed event and budget"),
		Entry("PlayerCharacter_GiveCommand", 2233152, 0xD733A0, { 0x40, 0x55, 0x53, 0x56, 0x57 }, NONE, R8_INT, false, true,
			"the player's command to an NPC (extra: the command, 10 a settler's job)"),
		Entry("SendCommandModeGiveCommand", 2201591, 0x52C310, { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x40 }, NONE, R8_INT, false, true,
			"a command's event sent to the scripts (extra: the command)"),
		Entry("Console_ShowMap", 2204588, 0x5C8770, { 0x40, 0x53, 0x48, 0x81, 0xEC, 0x70, 0x01, 0x00, 0x00 }, NONE, NONE, false, true,
			"the console's ShowMap: a map marker made known (and travelable)"),
		Entry("CharController_SetSupportBody", 2278217, 0x1897140, { 0x48, 0x8B, 0xC1, 0x48, 0x8B, 0x89, 0x90, 0x03, 0x00, 0x00 }, RCX_PTR, RDX_PTR, false, false,
			"the body a character stands on set (tag: the controller; extra: the body)"),
		Mark("f4mp_frame", MarkId::kFrame, false, "the plugin's frame work on the main thread (extra 0: begins, 1: ends)"),
		Mark("f4mp_disable", MarkId::kDisable, true, "a stand-in or a copy disabled by the plugin"),
		Mark("f4mp_reset3d_queued", MarkId::kReset3DQueued, true, "a 3D rebuild queued by the plugin"),
		Mark("f4mp_drop3d_hold", MarkId::kDrop3DHold, true, "a 3D drop held by the plugin (reserved)"),
		Mark("f4mp_drop3d_release", MarkId::kDrop3DRelease, true, "a held 3D drop let go (reserved)"),
		Mark("f4mp_friends_blow", MarkId::kFriendsBlow, true, "a friend's blow on an NPC we run, given the hit reaction (extra 1) or not (0)"),
		Mark("f4mp_ws_request", MarkId::kWsRequest, false, "a workshop request sent to the host's game (tag: its piece or base; extra: the op)"),
		Mark("f4mp_ws_serve", MarkId::kWsServe, false, "a friend's workshop request carried out by the host's game (tag: the piece; extra: the op)"),
		Mark("f4mp_ws_adopt", MarkId::kWsAdopt, false, "our piece taken as our copy of the host's (tag: our piece)"),
		Mark("f4mp_ws_copy", MarkId::kWsCopy, false, "a copy of another game's workshop piece made (tag: the copy)"),
		Mark("f4mp_ws_copy_gone", MarkId::kWsCopyGone, false, "a copy of another game's workshop piece discarded (tag: the copy)"),
		Mark("f4mp_loot_sent", MarkId::kLootSent, false, "our container change reported (tag: the container; extra: the item)"),
		Mark("f4mp_loot_apply", MarkId::kLootApply, false, "a friend's container change put in here (tag: the container; extra: the item)"),
		Mark("f4mp_map_apply", MarkId::kMapApply, false, "a friend's map marker discovery queued here (tag: the marker)"),
	};

	inline constexpr std::size_t COUNT = PROBES.size();

	// The index of a probe by name, or COUNT.
	constexpr std::size_t Find(std::string_view a_name)
	{
		for (std::size_t i = 0; i < COUNT; ++i) {
			if (PROBES[i].name == a_name) {
				return i;
			}
		}
		return COUNT;
	}

	// The probe of a mark sent by number (Mark.h), or COUNT.
	constexpr std::size_t FindMark(std::uint32_t a_mark)
	{
		for (std::size_t i = 0; i < COUNT; ++i) {
			if (PROBES[i].kind == Kind::kMark && static_cast<std::uint32_t>(PROBES[i].mark) == a_mark) {
				return i;
			}
		}
		return COUNT;
	}
	static_assert(FindMark(static_cast<std::uint32_t>(MarkId::kFrame)) < COUNT && FindMark(static_cast<std::uint32_t>(MarkId::kDrop3DRelease)) < COUNT);
	static_assert(FindMark(static_cast<std::uint32_t>(MarkId::kWsRequest)) < COUNT && FindMark(static_cast<std::uint32_t>(MarkId::kMapApply)) < COUNT);

	constexpr std::string_view KindName(Kind a_kind)
	{
		switch (a_kind) {
		case Kind::kEntry:
			return "entry";
		case Kind::kCall:
			return "call";
		case Kind::kSlot:
			return "slot";
		case Kind::kMark:
			return "mark";
		case Kind::kWrap:
			return "wrap";
		}
		return "?";
	}
}
