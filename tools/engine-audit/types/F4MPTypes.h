#pragma once

// Game structures the plugin has mapped itself, for the typed decompile (tools/engine-audit/types.ps1, README "Typed").
// types.ps1 compiles this after CommonLibF4's headers, so a struct here gets its field names in the decompiled text.
//
// The habit: an engine fix that reads or writes a structure CommonLibF4 doesn't have (or has only as padXXX) adds what
// it learned here, in the same pull request. Then the next look at that code reads names instead of offsets.
//
// Rules for an entry:
// - Name it as the game's RTTI does (vtables.tsv has the names), in namespace RE, so the type lands on that class.
//   A structure with no RTTI name (a plain struct the engine passes around) gets a name of ours ending in _F4MP.
// - Only fields actually read in the game's code. Unknown space is std::byte padNN[...], never a guessed field.
// - Each field cites the function that shows it (+RVA, Address Library ID).
// - static_assert the size, and the offset of every named field: an entry without a size assert is not trusted
//   and is not applied.
// - Facts only: no decompiled code, no comments copied from the game.
// - Don't redefine a class CommonLibF4 has. If its layout is wrong or thin there, fix it in our fork, or add the fields
//   in a struct of ours named <Class>_F4MP and say which class it overlays. An overlay is a type for reading only:
//   it never goes on a function's `this` by itself, where the class keeps CommonLibF4's type.
//
// The plugin doesn't include this file. If the plugin itself needs a layout, it keeps its own (with the same
// asserts), and this file mirrors it.

#include <cstddef>
#include <cstdint>

namespace RE
{
	// Entries go here, one block each, most recently mapped last.

	// The std::function that StartMenuBase's EnterCreationClub hands Bethesda.net's server-status request
	// (std::_Func_impl_no_alloc<lambda_b4c5b0b43adc9175cc4e5b0308e10dbd, void, BNetResult, unsigned __int64,
	// BSExternalServerStatusInfo const&>, vtable +253FF98, ID 4824486). Its RTTI name is no C++ name (a template of a
	// lambda), so the entry has a name of ours. The plugin's CreationsReply.cpp keeps the same layout.
	struct EnterCreationClubCallback_F4MP
	{
		std::uintptr_t vtable;  // 00 set where it is built: StartMenuBase's Call (+B01440, ID 2224526), case 0x2C
		StartMenuBase* menu;    // 08 the menu (`this` there); copied by its _Copy (+B04930, ID 4483066), read by its _Do_call (+B04960, ID 11752899)
	};
	static_assert(offsetof(EnterCreationClubCallback_F4MP, menu) == 0x08);
	// The size: its _Delete_this (slot 4, +B04950, ID 4483067) frees 0x10 bytes.
	static_assert(sizeof(EnterCreationClubCallback_F4MP) == 0x10);

	// BSResource::EntryDB<BSTextureDB::DBTraits>, the texture database (one, in static storage, pointer +30E88F8, ID
	// 4796306; made by +17A33F0, ID 2274872). Overlays that class, which CommonLibF4 lacks; a nested template's RTTI name
	// is no C++ name, so the entry has a name of ours. For reading only.
	struct TextureEntryDBReleaseBin_F4MP
	{
		std::int32_t   lock;     // 00 a spin lock: taken by +2CB690 (ID 2191991) and +17A79D0 (ID 2274934)
		std::uint32_t  pad04;
		std::uintptr_t head;     // 08 the first entry queued (+17A79D0 takes from here)
		std::uintptr_t tail;     // 10 where the next entry is linked (+2CB690 writes through it, then points it at entry + 0x18)
	};
	static_assert(offsetof(TextureEntryDBReleaseBin_F4MP, head) == 0x08);
	static_assert(offsetof(TextureEntryDBReleaseBin_F4MP, tail) == 0x10);
	static_assert(sizeof(TextureEntryDBReleaseBin_F4MP) == 0x18);

	struct TextureEntryDB_F4MP
	{
		std::uintptr_t                vtable;           // 00000 set by +17A33F0 (ID 2274872) and its destructor +17A6A30 (ID 2274915)
		std::byte                     pad00008[0xF8];
		std::uintptr_t                releaseList;      // 00100 the release list: the address the entries' release queue (+2CB690, ID 2191991) is given, by the player's destructor body (+D53D80, ID 2232884) and the exit handler +240A980 (ID 1151058); +17A33F0 sets this first field
		std::byte                     pad00108[0x225F8];
		TextureEntryDBReleaseBin_F4MP releaseBins[64];  // 22700 the list's bins: +2CB690 picks one by its next bin index (the list + 0x22600), +17A79D0 empties them
		std::uint32_t                 nextBin;          // 22D00 the next bin index, 0 to 63 (+2CB690 reads it as the list + 0x22C00; +17A79D0 steps it). The quit crash read it with a null database: 0x22D00
		std::byte                     pad22D04[0xFC];
	};
	static_assert(offsetof(TextureEntryDB_F4MP, releaseList) == 0x100);
	static_assert(offsetof(TextureEntryDB_F4MP, releaseBins) == 0x22700);
	static_assert(offsetof(TextureEntryDB_F4MP, nextBin) == 0x22D00);
	// The size: its deleting destructor (+17A6A30, ID 2274915) frees 0x22E00 bytes.
	static_assert(sizeof(TextureEntryDB_F4MP) == 0x22E00);

	// One queued console command: an element of the console queue, a BSTArray whose data, capacity and size are the
	// globals at +3312828, +3312830 and +3312838. Console_ExecuteCommand (+1036250, ID 2248537) appends one per command
	// with an element size of 0x100 and writes both Scripts; Console_RunQueuedCommands (+1036880, ID 2248538) runs
	// `command` in place (Script_CompileAndRun +5B2690, ID 2204287) when `forEach.text` (+B8) is null, else takes `command`'s
	// text through its ForEach path over the loaded cells with `forEach` (+5B2770, +5B2050), and
	// destroys both (+5B13A0) after the walk. No RTTI name of its own (src/game/ConsoleHold.h).
	struct ConsoleQueueEntry_F4MP
	{
		Script command;  // 00
		Script forEach;  // 80
	};
	static_assert(offsetof(ConsoleQueueEntry_F4MP, command) == 0x00);
	static_assert(offsetof(ConsoleQueueEntry_F4MP, forEach) == 0x80);
	static_assert(sizeof(ConsoleQueueEntry_F4MP) == 0x100);

	// Actor's vtable (+25683B0, 307 slots in vtables.tsv), the slots of its fade. Overlays that vtable, for reading only:
	// CommonLibF4's Actor has them as virtuals (UpdateAlpha 0FB, SetAlpha 0FC), but a caller that takes the actor as a
	// plain pointer (the fade's end, +D0B410, ID 2231944) reads the slot as an offset. The plugin's RemotePlayers.cpp
	// calls slot 0xFB (KeepShown, StandInFade.h).
	struct ActorVtbl_F4MP
	{
		std::byte pad000[0x7D8];
		void*     updateAlpha;  // 7D8 slot 251: Actor::UpdateAlpha (+CDDEA0, ID 2231254); called through it by +D0B410 (ID 2231944)
		void*     setAlpha;     // 7E0 slot 252: Actor::SetAlpha (+CDE010, ID 2231255); called through it by UpdateAlpha (+CDDEA0)
		std::byte pad7E8[0x1B0];
	};
	static_assert(offsetof(ActorVtbl_F4MP, updateAlpha) == 0x7D8);
	static_assert(offsetof(ActorVtbl_F4MP, setAlpha) == 0x7E0);
	// The size: Actor's vtable has 307 slots (vtables.tsv, +25683B0).
	static_assert(sizeof(ActorVtbl_F4MP) == 307 * 8);

	// The head of BSScript::BoundScript (an entry of the bind policy's attached-scripts table), as +20E4D50 (ID 2314384)
	// reads it when it gathers a reference's scripts. Only the head is mapped. Plugin: src/game/BaseScripts.cpp.
	struct BoundScript_F4MP
	{
		std::uint32_t refCount;  // 00 (+20E37B0: counted up as it is taken)
		std::uint32_t pad04;     // 04
		void*         name;      // 08 BSFixedString: the script's name (+20E4D50)
	};
	static_assert(offsetof(BoundScript_F4MP, refCount) == 0x00);
	static_assert(offsetof(BoundScript_F4MP, name) == 0x08);
	static_assert(sizeof(BoundScript_F4MP) == 0x10);

	// One entry of the attached-scripts table: an object handle and its scripts (+20E4D50, ID 2314384; +20E37B0, ID 2314369).
	struct AttachedScriptsEntry_F4MP
	{
		std::uint64_t              handle;   // 00 the key: a form's or a reference's object handle
		std::uint32_t              count;    // 08 how many scripts
		std::uint32_t              pad0C;    // 0C
		void*                      scripts;  // 10 one BoundScript_F4MP* when count is 1, else an array of them
		AttachedScriptsEntry_F4MP* next;     // 18 the chain; the table's sentinel ends it
	};
	static_assert(offsetof(AttachedScriptsEntry_F4MP, handle) == 0x00);
	static_assert(offsetof(AttachedScriptsEntry_F4MP, count) == 0x08);
	static_assert(offsetof(AttachedScriptsEntry_F4MP, scripts) == 0x10);
	static_assert(offsetof(AttachedScriptsEntry_F4MP, next) == 0x18);
	static_assert(sizeof(AttachedScriptsEntry_F4MP) == 0x20);

	// Overlays BSScript::ObjectBindPolicy (GameScript::ObjectBindPolicy, vtable 25B86A8): CommonLibF4 puts its lock at 0x20
	// and its table at 0x50, 8 bytes off. Read in +20E4D50 (ID 2314384, the scripts a reference binds) and +20E37B0 (ID
	// 2314369); a form's load fills the table (+312FC0, ID 2193137 -> +20E3F80, ID 2314375). Only the head is mapped.
	// Plugin: src/game/BaseScripts.cpp.
	struct ObjectBindPolicy_F4MP
	{
		void*                      vtable;                   // 00
		void*                      vm;                       // 08 IVirtualMachine: its handle policy asked through it (vtable +0x198)
		std::byte                  pad10[0x8];               // 10
		std::uint32_t              attachedLockOwner;        // 18 the spin lock's owning thread id
		std::uint32_t              attachedLockCount;        // 1C the spin lock's count
		std::byte                  pad20[0xC];               // 20 the table's head
		std::uint32_t              attachedCapacity;         // 2C the table's slots (a power of 2; the hash is masked by capacity - 1)
		std::byte                  pad30[0x8];               // 30
		AttachedScriptsEntry_F4MP* attachedSentinel;         // 38 the end of a chain
		std::byte                  pad40[0x8];               // 40
		AttachedScriptsEntry_F4MP* attachedEntries;          // 48 the slots
	};
	static_assert(offsetof(ObjectBindPolicy_F4MP, vm) == 0x08);
	static_assert(offsetof(ObjectBindPolicy_F4MP, attachedLockOwner) == 0x18);
	static_assert(offsetof(ObjectBindPolicy_F4MP, attachedLockCount) == 0x1C);
	static_assert(offsetof(ObjectBindPolicy_F4MP, attachedCapacity) == 0x2C);
	static_assert(offsetof(ObjectBindPolicy_F4MP, attachedSentinel) == 0x38);
	static_assert(offsetof(ObjectBindPolicy_F4MP, attachedEntries) == 0x48);
	static_assert(sizeof(ObjectBindPolicy_F4MP) == 0x50);

	// ActivateHandler's own fields past PlayerInputHandler (CommonLibF4 declares the class with none). Allocated at 0x38 bytes
	// and zeroed field by field in PlayerControls' constructor (+DDCCB0, ID 2234820). An overlay for reading: the plugin's
	// `controls` readout (DevCommands.cpp) reads the same offsets.
	struct ActivateHandler_F4MP
	{
		std::byte pad00[0x18];       // 00 PlayerInputHandler (vtable, BSInputEventUser's enable flag, data)
		bool      inQuickContainer;  // 18 ShouldHandleEvent (+DE24C0, ID 2234913) takes QCTakeItem only while set, and +DE0E40 (ID 2234894) notes no press begin while set
		std::byte pad19[0xF];        // 19
		void*     disableLayer;      // 28 the "Activation Handler Disable" input layer, made and released by +DDF390 (ID 2234876)
		bool      pressSeen;         // 30 set at a press's begin by +DE0E40, which activates (+DDF000) on the release only while set
		bool      holdDone;          // 31 the hold past the hold time was acted on in this press (+DE0E40)
		bool      exitHoldDone;      // 32 the power armor exit hold was looked at in this press (+DE0E40)
		bool      holdActed;         // 33 a hold acted in this press, so the release activates nothing (+DE0E40)
		bool      grabHeld;          // 34 the held-object branch of +DDF390 is under way
		std::byte pad35[0x3];        // 35
	};
	static_assert(offsetof(ActivateHandler_F4MP, inQuickContainer) == 0x18);
	static_assert(offsetof(ActivateHandler_F4MP, disableLayer) == 0x28);
	static_assert(offsetof(ActivateHandler_F4MP, pressSeen) == 0x30);
	static_assert(offsetof(ActivateHandler_F4MP, holdDone) == 0x31);
	static_assert(offsetof(ActivateHandler_F4MP, exitHoldDone) == 0x32);
	static_assert(offsetof(ActivateHandler_F4MP, holdActed) == 0x33);
	static_assert(offsetof(ActivateHandler_F4MP, grabHeld) == 0x34);
	static_assert(sizeof(ActivateHandler_F4MP) == 0x38);

	// One entry of a combat group's target list (no RTTI name; the engine's own name for it is CombatTarget). Entries are
	// 0xD0 bytes apart: CombatGroup::AddTarget (+E922A0, ID 2238104) grows the list by that and the target selector's pick
	// (+EE8D00, ID 2240429) steps by it. Plugin: src/game/NpcSync.cpp (CombatTargetEntry).
	struct CombatTarget_F4MP
	{
		std::uint32_t handle;          // 00 the target's handle: AddTarget writes it, the selector's pick reads it
		std::byte     pad04[0xB0];     // 04
		float         lastAttackedAt;  // B4 the AI timer of the target's last attack on the group: +E95DE0 (ID 2238154) stamps it
		std::byte     padB8[0x18];     // B8
	};
	static_assert(offsetof(CombatTarget_F4MP, lastAttackedAt) == 0xB4);
	static_assert(sizeof(CombatTarget_F4MP) == 0xD0);

	// One member of a combat group (no RTTI name), 0x18 bytes apart: AddTarget walks them, the member's handle first.
	struct CombatGroupMember_F4MP
	{
		std::uint32_t handle;  // 00
		std::byte     pad04[0x14];
	};
	static_assert(sizeof(CombatGroupMember_F4MP) == 0x18);

	// Overlays CombatGroup (no RTTI; CommonLibF4 only declares the class). 0x128 bytes: allocated so by +ED4A20 (ID
	// 2240029). For reading only. Plugin: src/game/NpcSync.cpp (CombatGroupLayout).
	struct CombatGroup_F4MP
	{
		std::byte               pad00[0x08];     // 00
		CombatTarget_F4MP*      targets;         // 08 AddTarget's list (a BSTArray), read by the selector's pick
		std::uint32_t           targetCapacity;  // 10 AddTarget passes it when it grows the list
		std::uint32_t           pad14;           // 14
		std::uint32_t           targetCount;     // 18 AddTarget grows it, the selector's pick counts to it
		std::uint32_t           pad1C;           // 1C
		CombatGroupMember_F4MP* members;         // 20 AddTarget walks them
		std::byte               pad28[0x08];     // 28
		std::uint32_t           memberCount;     // 30 AddTarget counts to it
		std::byte               pad34[0xEC];     // 34
		BSReadWriteLock         lock;            // 120 AddTarget takes it for writing
	};
	static_assert(offsetof(CombatGroup_F4MP, targets) == 0x08);
	static_assert(offsetof(CombatGroup_F4MP, targetCapacity) == 0x10);
	static_assert(offsetof(CombatGroup_F4MP, targetCount) == 0x18);
	static_assert(offsetof(CombatGroup_F4MP, members) == 0x20);
	static_assert(offsetof(CombatGroup_F4MP, memberCount) == 0x30);
	static_assert(offsetof(CombatGroup_F4MP, lock) == 0x120);
	static_assert(sizeof(CombatGroup_F4MP) == 0x128);

	// Overlays CombatController (no RTTI; CommonLibF4 only declares the class, Actor::combatController at 0x328). 0x190
	// bytes: CombatManager's start of combat (+ED28C0, ID 2239999) allocates it so and builds it with +878990 (ID 2216378).
	// For reading only.
	struct CombatController_F4MP
	{
		std::byte         pad00[0x40];  // 00
		CombatGroup_F4MP* group;        // 40 the constructor's third argument; the start of combat adds a target to it
		std::byte         pad48[0x20];  // 48
		std::uint32_t     attacker;     // 68 the actor's own handle, set by the constructor; the selector reads it
		std::byte         pad6C[0x124]; // 6C
	};
	static_assert(offsetof(CombatController_F4MP, group) == 0x40);
	static_assert(offsetof(CombatController_F4MP, attacker) == 0x68);
	static_assert(sizeof(CombatController_F4MP) == 0x190);
}
