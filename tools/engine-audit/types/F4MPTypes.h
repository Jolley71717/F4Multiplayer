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

	// GameScript::FragmentSystem::boundScripts' value, BSScript::BoundScript (CommonLibF4 only declares it; no RTTI): a
	// form's unbound fragment script and its properties as the VMAD gave them, the properties held inline after it.
	// Read by src/game/QuestClassifierGame.cpp (BoundScriptView), the quest classifier's shadow mode.
	// The same struct is an entry of the bind policy's attached-scripts table, whose head +20E4D50 (ID 2314384) reads as it
	// gathers a reference's scripts (+20E37B0, ID 2314369, counts it up as it is taken): src/game/BaseScripts.cpp.
	struct BoundScript_F4MP
	{
		std::uint32_t refCount;   // 00: +1095D00 (ID 2249926) takes a reference
		std::byte     pad04[4];   // 04
		void*         script;     // 08: BSFixedString, compared with a fragment's script name by +10ED9E0 (ID 2251346)
		std::uint32_t countBits;  // 10: the properties' count << 3, 3 bits of flags: +20F7470 (ID 2314644), +10BA4F0 (ID 2250498)
		std::byte     pad14[4];   // 14
		// 18: BoundScriptProperty_F4MP[count]: +20F7470, +10BA4F0
	};
	static_assert(offsetof(BoundScript_F4MP, refCount) == 0x00);
	static_assert(offsetof(BoundScript_F4MP, script) == 0x08);
	static_assert(offsetof(BoundScript_F4MP, countBits) == 0x10);
	static_assert(sizeof(BoundScript_F4MP) == 0x18);

	// One property of a BoundScript_F4MP: its name and its value packed (an object as its VM handle, an array as a count
	// and its elements), which ObjectBindPolicy::ConvertProperties turns into a Variable.
	struct BoundScriptProperty_F4MP
	{
		void*         name;      // 00: BSFixedString: +20F7470 releases it, +10BA4F0 passes it on
		std::uint16_t type;      // 08: 1 an object (+20F5C70, ID 2314622), 2 a string (+20F5CD0, ID 2314625), 3 an int (+20F5C90, ID 2314623), 0x0B-0x11 the arrays (+20F5D30, ID 2314627)
		std::uint16_t flags;     // 0A: 3 is a value ConvertProperties leaves out (+10BD240, ID 2250534)
		std::byte     pad0C[4];  // 0C
		std::uint64_t value;     // 10: an object's VM handle (+20F5C70, then +10BDC90 ID 2250549 finds its object); an array's count in the low 32 bits (+20F5D30)
		void*         elements;  // 18: an array's elements, 8 bytes each for objects (+20F5D30)
	};
	static_assert(offsetof(BoundScriptProperty_F4MP, name) == 0x00);
	static_assert(offsetof(BoundScriptProperty_F4MP, type) == 0x08);
	static_assert(offsetof(BoundScriptProperty_F4MP, flags) == 0x0A);
	static_assert(offsetof(BoundScriptProperty_F4MP, value) == 0x10);
	static_assert(offsetof(BoundScriptProperty_F4MP, elements) == 0x18);
	static_assert(sizeof(BoundScriptProperty_F4MP) == 0x20);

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
	// The size: Actor's vtable has 307 slots of 8 bytes (vtables.tsv, +25683B0). One number, not a sum: types.ps1 reads only that.
	static_assert(sizeof(ActorVtbl_F4MP) == 0x998);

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

	// A region's area: one of its point lists (TESRegion::pointLists). It has no vtable, so no RTTI name; the name is not
	// ours: CommonLibF4 already declares RE::TESRegionPointList (RE/T/TESRegion.h, for TESRegion::pointLists) without a
	// layout, and this only fills that declaration in, so the typed decompile reads the region's areas by field.
	// Allocated with this size, bounds unset, by +3F6B30 (ID 2196420). The game's area test (+3F6E70, ID 2196424) needs
	// more than two points, checks the bounds, then the polygon.
	class TESRegionPointList
	{
	public:
		BSSimpleList<TESRegionPoint*> points;      // 00 the polygon's corners, in order (+3F6E70, ID 2196424; +3F6B30, ID 2196420)
		std::byte                     pad10[0x8];  // 10 zeroed by +3F6B30 (ID 2196420), read nowhere seen
		bool                          ownsPoints;  // 18 copies its points when set (+3F6B30, ID 2196420)
		std::byte                     pad19[0x3];  // 19
		float                         minX;        // 1C FLT_MAX until worked out (+3F6610, ID 2196415; +3F6E70, ID 2196424)
		float                         minY;        // 20 FLT_MAX until worked out (+3F66B0, ID 2196417; +3F6E70, ID 2196424)
		float                         maxX;        // 24 -FLT_MAX until worked out (+3F6660, ID 2196416; +3F6E70, ID 2196424)
		float                         maxY;        // 28 -FLT_MAX until worked out (+3F6700, ID 2196418; +3F6E70, ID 2196424)
		std::byte                     pad2C[0x4];  // 2C set to 0x400 by +3F6B30 (ID 2196420), read nowhere seen
		std::uint32_t                 count;       // 30 points; an area needs 3 (+3F6E70, ID 2196424; +3F6DA0, ID 2196423)
		std::byte                     pad34[0x4];  // 34
	};
	static_assert(offsetof(TESRegionPointList, points) == 0x00);
	static_assert(offsetof(TESRegionPointList, ownsPoints) == 0x18);
	static_assert(offsetof(TESRegionPointList, minX) == 0x1C);
	static_assert(offsetof(TESRegionPointList, minY) == 0x20);
	static_assert(offsetof(TESRegionPointList, maxX) == 0x24);
	static_assert(offsetof(TESRegionPointList, maxY) == 0x28);
	static_assert(offsetof(TESRegionPointList, count) == 0x30);
	static_assert(sizeof(TESRegionPointList) == 0x38);  // allocated with this size (+3F6B30, ID 2196420)

	// The player's region state, made with the player (+DA67D0, ID 2233961; the game's pointer to it +30EB310,
	// ID 4796421). It listens for the player's cell changes (+DA6930, ID 2233963) and hot loads (+DA6AD0, ID 2233964);
	// each picks the regions over the player's position (+DA6DD0, ID 2233969) under its lock. The weather region is the
	// one the sky runs outside (Sky::UpdateWeather +6BC5E0, ID 2208848; +6C1F10, ID 2208876); Sky::ForceWeather
	// (+6BFCE0, ID 2208861) and Sky::SetWeather when not forced (+6BFB60, ID 2208859) clear it. The plugin reads it
	// (src/game/WorldClock.cpp, its own copy of this layout).
	class PlayerRegionState
	{
	public:
		std::byte       pad00[0x48];    // 00 its two event sinks' vtables (+DA67D0, ID 2233961), then the pick's sound and border lists (+DA6DD0, ID 2233969)
		TESRegion*      weatherRegion;  // 48 set by +DA6DD0 (ID 2233969); read by +6BC5E0 (ID 2208848) and +6C1F10 (ID 2208876); cleared by +6BFCE0 (ID 2208861) and +6BFB60 (ID 2208859); saved by +DA6C80 (ID 2233967), loaded by +DA6CF0 (ID 2233968)
		std::byte       pad50[0x18];    // 50
		BSReadWriteLock lock;           // 68 taken to write by +DA6930 (ID 2233963) and +DA6CF0 (ID 2233968), to read by +DA6B60 (ID 2233965) and +DA6C80 (ID 2233967)
		std::byte       pad70[0x8];     // 70 the player's cell event source it listens to (+DA67D0, ID 2233961; +DA68B0, ID 2233962)
	};
	static_assert(offsetof(PlayerRegionState, weatherRegion) == 0x48);
	static_assert(offsetof(PlayerRegionState, lock) == 0x68);
	static_assert(sizeof(PlayerRegionState) == 0x78);  // freed with this size (+DA7530, ID 2233976)

	// What PostAllRenderJobList's TESAnim step (+BD5760, ID 2227557) builds on its stack and hands each animated root's
	// queueing (+4C1960, ID 2200154; +4C4990, ID 2200174 by way of +2D1B40): the frame's time, and the two job lists the
	// root's jobs go on. No RTTI (a plain struct): a name of ours.
	struct TESAnimJobs_F4MP
	{
		float          delta;          // 00 the frame's time (+32DD124), set by +BD5760
		std::uint32_t  walkArg;        // 04 handed to +4C1F70 as its first argument by +4C1960 and +4C4990
		std::uintptr_t actorUpdate;    // 08 ActorUpdateJobList's slot: +4DF1F0, the root's animation job, goes on it (+4C1960, +4C4990)
		std::uintptr_t dynamic;        // 10 DynamicJobList's slot: +4C1A30 (ID 2200155), the root's scene walk, goes on it; +BD7240 waits on it
	};
	static_assert(offsetof(TESAnimJobs_F4MP, walkArg) == 0x04);
	static_assert(offsetof(TESAnimJobs_F4MP, actorUpdate) == 0x08);
	static_assert(offsetof(TESAnimJobs_F4MP, dynamic) == 0x10);
	// The size: the four fields +BD5760 fills, and nothing past them read by +4C1960 or +4C4990.
	static_assert(sizeof(TESAnimJobs_F4MP) == 0x18);

	// JobListManager::ServingThread (vtable +255E3B8; one, in static storage at +32A1320, its pointer at +32A12F0), a
	// BSThread (CommonLibF4's, 0x50) that runs the frame's job lists in order. Overlays that class, which CommonLibF4
	// lacks; laid out flat (the BSThread part as one block) so it stays a plain struct. For reading only.
	struct JobListServingThread_F4MP
	{
		std::uintptr_t vtable;          // 00 set by +BD44A0 (ID 2227533) and its destructor +BD72E0 (ID 2227627)
		std::byte      bsThread[0x48];  // 08 the rest of BSThread (CommonLibF4's RE::BSThread)
		std::byte      pad50[0x08];
		void*          kick;            // 58 auto-reset event, made unsignalled by +BD44A0; set by +BD5190 (ID 2227537), waited on by the run loop +BD7430 (ID 2227631)
		void*          done;            // 60 manual-reset event, made signalled by +BD44A0; reset by +BD7430 as a cycle begins and set as it ends, waited on by +BD51C0 (ID 2227538)
		std::int32_t   state;           // 68 1: run the job lists (+BD5190 sets it from 0, +BD51C0 puts it back to 0); 2: +BD7430's other loop
		std::uint8_t   quit;            // 6C +BD7430 loops while it is 0
		std::uint8_t   inLists;         // 6D 1 while +BD7430 starts and waits on each list in turn
		std::uint8_t   running;         // 6E set to 1 as +BD7430 starts, 0 as it ends
		std::uint8_t   pad6F;
	};
	static_assert(offsetof(JobListServingThread_F4MP, kick) == 0x58);
	static_assert(offsetof(JobListServingThread_F4MP, done) == 0x60);
	static_assert(offsetof(JobListServingThread_F4MP, state) == 0x68);
	static_assert(offsetof(JobListServingThread_F4MP, quit) == 0x6C);
	static_assert(offsetof(JobListServingThread_F4MP, inLists) == 0x6D);
	static_assert(offsetof(JobListServingThread_F4MP, running) == 0x6E);
	// The size: its deleting destructor (+BD72E0, ID 2227627) frees 0x70 bytes.
	static_assert(sizeof(JobListServingThread_F4MP) == 0x70);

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

	// Overlays BSScript::ObjectTypeInfo::NamedStateInfo, a script type's named state: CommonLibF4 cuts the offset of its
	// functions to 9 bits, and the game's lookup (+20EEDE0, ID 2314534; +20EEC90, ID 2314533) takes the whole rest of the
	// word. Plugin: src/game/BaseScripts.cpp.
	struct NamedStateInfo_F4MP
	{
		void*         name;                  // 00 BSFixedString (+20F45E0, ID 2314582: the states are sorted by it, case ignored)
		std::uint32_t functionCount: 9;      // 08
		std::uint32_t functionOffset: 23;    // 08:09 bytes from this state to its functions (an IFunction* each)
		std::uint32_t pad0C;                 // 0C
	};
	static_assert(offsetof(NamedStateInfo_F4MP, pad0C) == 0x0C);
	static_assert(sizeof(NamedStateInfo_F4MP) == 0x10);

	// ActorCause, the counted structure that names who a projectile or an explosion is for (Projectile::actorCause +1A0,
	// Explosion::actorCause +5A0; a reference's own through ExtraActorCause, read by TESObjectREFR's GetActorCause, slot
	// 102, +562C60, ID 2202634). No RTTI, and CommonLibF4 only declares the class, so the entry has a name of ours.
	// Projectile::Launch (+E421E0, ID 2236958) gives the projectile its shooter's, or makes one of an actor shooter with
	// none. Plugin: src/game/InertShot.h (ActorCauseLayout).
	struct ActorCause_F4MP
	{
		std::uint32_t actor;     // 00 the actor's handle: its constructor (+6F7DB0, ID 2209667) writes the actor's, or the null handle
		float         at[3];     // 04 the actor's data.location (actor +D0) when made (+6F7DB0)
		std::uint32_t serial;    // 10 the next value of a global counter (+6F7DB0)
		std::uint32_t refCount;  // 14 the count: its release (+6F7F80, ID 2209669) takes one off and frees it at none
	};
	static_assert(offsetof(ActorCause_F4MP, actor) == 0x00);
	static_assert(offsetof(ActorCause_F4MP, at) == 0x04);
	static_assert(offsetof(ActorCause_F4MP, serial) == 0x10);
	static_assert(offsetof(ActorCause_F4MP, refCount) == 0x14);
	// The size: Projectile::Launch allocates 0x18 bytes for the one it makes (+E421E0).
	static_assert(sizeof(ActorCause_F4MP) == 0x18);

	// MovementPlannerAgentWarp (RTTI, vtables +2570CF8 and its IMovementSetWarp part +2570CB8 at 0x20): an actor's warp after
	// failed paths. 200 bytes: allocated so by its factory (+DD58B0, ID 2234673). Equipment.cpp's NoPathFailureWarp sets
	// noFailureWarp through the IMovementSetWarp part (+0xA1 from it). For reading only.
	struct MovementPlannerAgentWarp_F4MP
	{
		std::byte      pad00[0x20];    // 00
		std::uintptr_t setWarpVtable;  // 20 IMovementSetWarp: the part the controller's interface query hands out (+DD5DC0, ID 2234681 registers it)
		std::byte      pad28[0x68];    // 28
		Actor*         actor;          // 90 set from the controller's actor handle as the agent is attached (+DD5E30, ID 2234683)
		std::byte      pad98[0x29];    // 98
		bool           noFailureWarp;  // C1 the actor has NoPathFailureWarping_DO's keyword (+DD5E30); read by the failure count (+DD68B0, ID 2234690)
		std::byte      padC2[0x06];    // C2
	};
	static_assert(offsetof(MovementPlannerAgentWarp_F4MP, setWarpVtable) == 0x20);
	static_assert(offsetof(MovementPlannerAgentWarp_F4MP, actor) == 0x90);
	static_assert(offsetof(MovementPlannerAgentWarp_F4MP, noFailureWarp) == 0xC1);
	static_assert(sizeof(MovementPlannerAgentWarp_F4MP) == 0xC8);

	// BGSRefAlias::fillData (CommonLibF4: GenericFillData, three opaque words at BGSRefAlias +28) as a forced alias and a
	// unique actor's alias hold it; the word means what fillType (BGSBaseAlias +20) says. An overlay of GenericFillData,
	// read only. Read by src/game/QuestClassifierGame.cpp (SpeakerOf), the quest classifier's scenes; RadiantSync
	// calibrates the forced word at run time.
	struct BGSRefAliasFill_F4MP
	{
		// 00: fillType 1 (forced, ALFR): the reference's ObjectRefHandle, from TESObjectREFR::GetHandle in
		//     BGSRefAlias::Load +62C850 (ID 2206688); fillType 6 (unique actor, ALUA): the TESNPC*, a form ID from Load
		//     until InitItem +62DA60 (ID 2206689) looks it up
		std::uint32_t refHandle;
		std::byte     pad04[0x14];  // 04: other fill types' words
	};
	static_assert(offsetof(BGSRefAliasFill_F4MP, refHandle) == 0x00);
	static_assert(sizeof(BGSRefAliasFill_F4MP) == 0x18);

	// Bits of Projectile::flags (0x260, a plain std::uint64_t in CommonLibF4). Only the two the HUD's mine and grenade
	// warning tests (+9C51C0, ID 2220413). Plugin: src/game/TrapRules.h (MINE_TURNED_OFF, MINE_KILLED).
	enum ProjectileFlags_F4MP : std::uint64_t
	{
		kProjectileTurnedOff = 0x200,      // set by TurnOff (vtable slot 0xD7, +E471F0, ID 2237010); cleared by +E45860 (ID 2236984)
		kProjectileKilled = 0x2000000,     // set by the kill (+E43740, ID 2236961), which returns at once when it is set already
	};
	static_assert(sizeof(ProjectileFlags_F4MP) == 8);

	// PassengerInteraction (RTTI, vtable +252B1B8): an actor riding a mount with hasPassengerMounts (a vertibird). Counted, one
	// object held by the rider's and the mount's ExtraInteraction (extra type 0xA9). Plugin: src/game/Rides.cpp.
	struct PassengerInteraction
	{
		std::uintptr_t vtable;    // 00
		std::uint32_t  refCount;  // 08 counted by its reader (+4FE6E0, ID 2200870)
		std::uint32_t  pad0C;     // 0C
		std::uint32_t  rider;     // 10 its handle (+984A20)
		std::uint32_t  mount;     // 14 its handle (+DBF8D0)
		bool           attached;  // 18 the rider's 3D is on the seat (+985610, ID 2219367)
		std::byte      pad19[7];  // 19
		BGSKeyword*    seat;      // 20 the keyword the seat's node is named by (+CDD3C0, ID 2231243)
	};
	static_assert(offsetof(PassengerInteraction, rider) == 0x10);
	static_assert(offsetof(PassengerInteraction, mount) == 0x14);
	static_assert(offsetof(PassengerInteraction, attached) == 0x18);
	static_assert(offsetof(PassengerInteraction, seat) == 0x20);
	// The size: its maker allocates 0x28 bytes for it (+CDD3C0).
	static_assert(sizeof(PassengerInteraction) == 0x28);

	// One of a model's connect points, in the list a BSConnectPoint::Parents holds (the "CPA" extra data: the list's data at
	// +18, its count at +28). A vertibird's seats are such points. Counted. No RTTI name, so a name of ours.
	struct ConnectPoint_F4MP
	{
		std::uint32_t refCount;     // 00 (+186EFA0, ID 2277627)
		std::uint32_t pad04;        // 04
		std::byte     pad08[0x08];  // 08
		void*         name;         // 10 BSFixedString (+984630, ID 2219354; +186ECF0, ID 2277623)
		std::byte     pad18[0x20];  // 18
	};
	static_assert(offsetof(ConnectPoint_F4MP, name) == 0x10);
	// The size: freed as 0x38 bytes (+186EFA0).
	static_assert(sizeof(ConnectPoint_F4MP) == 0x38);

	// TESObjectREFRSync::REFRSyncController (RTTI, vtable +24A6228), the NiTimeController on a passenger's 3D that carries it:
	// its Update (+569050, ID 2202735) puts the 3D and the reference on the node. Made by +569600 (ID 2202739), put on by
	// +568CB0 (ID 2202729), taken off by +568E10 (ID 2202730). A nested class, so the entry has a name of ours.
	struct REFRSyncController_F4MP
	{
		std::byte      pad00[0x48];  // 00 NiTimeController
		std::uint32_t  rider;        // 48 the handle of the reference it carries (+569050)
		std::uint32_t  mount;        // 4C the handle of what carries it (+569600)
		NiAVObject*    node;         // 50 the seat's node, counted (+569050 reads its world transform)
		std::uintptr_t collision;    // 58 a bhkNPCollisionObject used in the node's place when there is one, counted (+569050, +569730)
		std::byte      offset[0x40]; // 60 NiTransform from the node (+569600)
		std::byte      padA0[0x10];  // A0
	};
	static_assert(offsetof(REFRSyncController_F4MP, rider) == 0x48);
	static_assert(offsetof(REFRSyncController_F4MP, mount) == 0x4C);
	static_assert(offsetof(REFRSyncController_F4MP, node) == 0x50);
	static_assert(offsetof(REFRSyncController_F4MP, collision) == 0x58);
	static_assert(offsetof(REFRSyncController_F4MP, offset) == 0x60);
	// The size: +568CB0 allocates 0xB0 bytes for it.
	static_assert(sizeof(REFRSyncController_F4MP) == 0xB0);

	// CommonLibF4 has both of these events, with the layouts src/game/StoryNatives.cpp reads them by, so there is no struct
	// of ours: only what the game's code shows of them, and the offsets, asserted on CommonLibF4's own classes.
	//
	// TESQuestStageEvent (its source +532C20, ID 2201862): a quest stage's entry run, script or not, fired by the item's Run
	// (+683860, ID 2208070). Its callback is the StageItemFinishedCallback (made by +682A80, ID 2208043) the entry's script
	// takes along, saved with its stack.
	static_assert(offsetof(TESQuestStageEvent, callback) == 0x00);
	static_assert(offsetof(TESQuestStageEvent, questFormID) == 0x08);
	static_assert(offsetof(TESQuestStageEvent, stageID) == 0x0C);
	static_assert(offsetof(TESQuestStageEvent, itemID) == 0x0E);
	static_assert(sizeof(TESQuestStageEvent) == 0x10);

	// TESQuestStageItemDoneEvent (its source +532CF0, ID 2201863): the entry's script ended or was stopped, or it has none
	// (then before the event above).
	static_assert(offsetof(TESQuestStageItemDoneEvent, questFormID) == 0x00);
	static_assert(offsetof(TESQuestStageItemDoneEvent, stageID) == 0x04);
	static_assert(offsetof(TESQuestStageItemDoneEvent, itemID) == 0x06);
	static_assert(sizeof(TESQuestStageItemDoneEvent) == 0x08);

	// One reference of a location by its kind (BGSLocation::specialRefs, +80, whose element CommonLibF4 only names, and the list
	// a reference alias's fill collects). Read by +67AD80 (ID 2207884). Plugin: src/game/PlacePickRules.h (PlaceRef).
	struct SpecialRefData_F4MP
	{
		void*         refType;  // 00: BGSLocationRefType
		std::uint32_t ref;      // 08: form ID, loaded or not
		std::byte     pad0C[12];
	};
	static_assert(offsetof(SpecialRefData_F4MP, ref) == 0x08);
	static_assert(sizeof(SpecialRefData_F4MP) == 0x18);

	// What a reference alias filled from a location asks it with (made on its stack by +675D60, ID 2207851, fill type 2; read by
	// +67AD80, ID 2207884, and +67E3D0, ID 2207948). The four flags are the alias's own.
	struct LocationRefFinder_F4MP
	{
		void*     found;           // 00: BSTArray of SpecialRefData_F4MP
		void*     refType;         // 08: BGSLocationRefType
		void*     alias;           // 10: BGSRefAlias
		bool      allowFlags[4];   // 18: 1A allows a reserved reference
		std::byte pad1C[4];        // 1C
	};
	static_assert(offsetof(LocationRefFinder_F4MP, alias) == 0x10);
	static_assert(offsetof(LocationRefFinder_F4MP, allowFlags) == 0x18);
	static_assert(sizeof(LocationRefFinder_F4MP) == 0x20);

	// The head of BGSStoryTeller (one, pointer +30E88B8, ID 4796298; its lists under the spin lock +326CB98, ID 4800802).
	// Only the lists read so far, so not its whole size. For reading only. Plugin: src/game/QuestStart.cpp.
	struct BGSStoryTellerHead_F4MP
	{
		std::byte           pad00[0x40];  // 00
		BSTArray<TESQuest*> starting;     // 40 quests begun and not done with (+7FF280, ID 2214209 adds; +8011F0, ID 2214231 sends their init event and takes them out)
		BSTArray<TESQuest*> running;      // 58 quests whose start is done (+8011F0 adds; +7FF4E0, ID 2214211 takes out those no longer enabled)
		std::byte           pad70[0x18];  // 70
		BSTArray<TESQuest*> stopping;     // 88 quests looked at by +7FF4E0 until their stop is done
	};
	static_assert(offsetof(BGSStoryTellerHead_F4MP, starting) == 0x40);
	static_assert(offsetof(BGSStoryTellerHead_F4MP, running) == 0x58);
	static_assert(offsetof(BGSStoryTellerHead_F4MP, stopping) == 0x88);
	static_assert(sizeof(BGSStoryTellerHead_F4MP) == 0xA0);

	// Overlays BSInputEnableManager, what is on and off for the player's input. CommonLibF4's class names the same fields, but
	// compiles with everything from +110 to +12F 4 bytes too low (an empty singleton base, then members that need only
	// 4-byte alignment). Plugin: src/game/InputLayersLayout.h.
	struct BSInputEnableManager_F4MP
	{
		std::byte     pad000[0x110];     // 000
		std::uint32_t cacheLockOwner;    // 110 the masks' lock: a thread id (+1668C20, ID 2268248, takes it and tests the masks)
		std::uint32_t cacheLockCount;    // 114
		std::uint32_t cachedUserEvents;  // 118 the layers in use ANDed together (+166AB60, ID 2268269)
		std::uint32_t cachedOtherEvents;  // 11C the same (+166AB60)
		std::uint32_t forcedUserEvents;  // 120 set and cleared by +1668E20 (ID 2268250); wins over the layers (+1668C20)
		std::uint32_t forcedOtherEvents;  // 124 set and cleared by +1668F20 (ID 2268251)
		std::uint32_t layerLockOwner;    // 128 the layers' lock (+166A510, ID 2268262), taken before the masks' (+166AFE0, ID 2268274)
		std::uint32_t layerLockCount;    // 12C
		std::byte     pad130[0x50];      // 130 the layers' masks, their holders (+148), their names (+160): right in CommonLibF4
	};
	static_assert(offsetof(BSInputEnableManager_F4MP, cacheLockOwner) == 0x110);
	static_assert(offsetof(BSInputEnableManager_F4MP, cacheLockCount) == 0x114);
	static_assert(offsetof(BSInputEnableManager_F4MP, cachedUserEvents) == 0x118);
	static_assert(offsetof(BSInputEnableManager_F4MP, cachedOtherEvents) == 0x11C);
	static_assert(offsetof(BSInputEnableManager_F4MP, forcedUserEvents) == 0x120);
	static_assert(offsetof(BSInputEnableManager_F4MP, forcedOtherEvents) == 0x124);
	static_assert(offsetof(BSInputEnableManager_F4MP, layerLockOwner) == 0x128);
	static_assert(offsetof(BSInputEnableManager_F4MP, layerLockCount) == 0x12C);
	static_assert(sizeof(BSInputEnableManager_F4MP) == 0x180);

	// NiFormArray (CommonLibF4 only declares it): a TESIdleForm's children (+30), and a camera path's. Read by
	// src/game/GrabSync.cpp (ForFriends).
	struct NiFormArray_F4MP
	{
		void*         vtable;  // 00: +64AC20 (ID 2207250) makes one
		void**        forms;   // 08: +649630 (ID 2207226) walks an idle's
		std::uint32_t room;    // 10: +649630
		std::uint32_t size;    // 14: one past the last used, those between may be null: +649630, +64A810 (ID 2207241)
		std::uint32_t used;    // 18: how many aren't null: +649630, +64A810
		std::uint32_t growBy;  // 1C: 1 as made (+64AC20)
	};
	static_assert(offsetof(NiFormArray_F4MP, forms) == 0x08);
	static_assert(offsetof(NiFormArray_F4MP, room) == 0x10);
	static_assert(offsetof(NiFormArray_F4MP, size) == 0x14);
	static_assert(offsetof(NiFormArray_F4MP, used) == 0x18);
	static_assert(offsetof(NiFormArray_F4MP, growBy) == 0x1C);
	static_assert(sizeof(NiFormArray_F4MP) == 0x20);

	// The player camera's bleed-out state (CommonLibF4 has only its RTTI and vtable names): a third-person state whose own
	// fields hold one direction, picked as it begins. Read by src/game/Downed.cpp (BleedOutState), looking around while down.
	class BleedoutCameraState : public ThirdPersonState
	{
	public:
		std::byte     pad138[8];     // 138
		NiMatrix3     view;          // 140: the camera's rotation by rows: +101F9B0 (ID 2248251) clears it, +101FB70 (ID 2248253) fills it
		float         distance;      // 170: from what it looks at, 200: +1025480 (ID 2248326), +101FB70
		float         pitch;         // 174: down, 30 degrees: +1025480, +101FB70
		float         yawFromActor;  // 178: added to the actor's heading with fromActor on: +101FB70
		float         yaw;           // 17C: picked at random by +101F9B0, a quarter turn added for each wall in the way: +101FB70
		void*         target;        // 180: the 3D it looks at, counted, none for the actor's own: +101F9B0, +1020170 (ID 2248254)
		std::byte     pad188[8];     // 188: a sound's handle, started by +101F9B0 and stopped by +101FAF0 (ID 2248252)
		bool          fromActor;     // 190: +101FB70
		std::byte     pad191[0xF];   // 191
	};
	static_assert(offsetof(BleedoutCameraState, view) == 0x140);
	static_assert(offsetof(BleedoutCameraState, distance) == 0x170);
	static_assert(offsetof(BleedoutCameraState, pitch) == 0x174);
	static_assert(offsetof(BleedoutCameraState, yawFromActor) == 0x178);
	static_assert(offsetof(BleedoutCameraState, yaw) == 0x17C);
	static_assert(offsetof(BleedoutCameraState, target) == 0x180);
	static_assert(offsetof(BleedoutCameraState, fromActor) == 0x190);
	static_assert(sizeof(BleedoutCameraState) == 0x1A0);

	// The player's movement keys and stick (CommonLibF4 only declares it): the input handler base with nothing added. The
	// player controls' constructor makes it with 0x20 bytes (+DDCD1F) and keeps it at their +1E0 (+DDCD4F). Read by
	// src/game/Downed.cpp (ReadCrawl), crawling while down.
	class MovementHandler : public PlayerInputHandler
	{
	};
	static_assert(sizeof(MovementHandler) == 0x20);

	// The animation graphs whose ragdolls the next physics step works on: the static at +2F3D390 (ID 2665471), whose RTTI name
	// is GraphPhysicsStepListener in an unnamed namespace (vtable +262E9F0). Read by src/game/ExitAnimation.cpp, as the game closes.
	struct GraphPhysicsStepListener_F4MP
	{
		std::uintptr_t vtable;        // 000
		std::byte      pad008[8];     // 008
		std::uint32_t  count;         // 010 how many of `first` are in use: +132F680 (ID 2257028) counts it up, +131ABB0 (ID 2256823) clears it
		std::byte      pad014[4];     // 014
		void*          first[30];     // 018 counted graphs: +132F680
		void**         more;          // 108 the graphs past thirty, a BSTArray: +132F680
		std::uint32_t  moreRoom;      // 110
		std::byte      pad114[4];     // 114
		std::uint32_t  moreCount;     // 118 +131ABB0
		std::byte      pad11C[4];     // 11C
		std::uint32_t  lockThread;    // 120 a BSSpinLock, held as a graph is added: +132F680
		std::uint32_t  lockCount;     // 124
		void*          results;       // 128 0x30 bytes for each graph, a BSTArray: +131A7D0 (ID 2256822)
		std::uint32_t  resultsRoom;   // 130
		std::byte      pad134[4];     // 134
		std::uint32_t  resultsCount;  // 138 +131A7D0, +131ABB0
		std::byte      pad13C[4];     // 13C
	};
	static_assert(offsetof(GraphPhysicsStepListener_F4MP, count) == 0x10);
	static_assert(offsetof(GraphPhysicsStepListener_F4MP, first) == 0x18);
	static_assert(offsetof(GraphPhysicsStepListener_F4MP, more) == 0x108);
	static_assert(offsetof(GraphPhysicsStepListener_F4MP, moreCount) == 0x118);
	static_assert(offsetof(GraphPhysicsStepListener_F4MP, lockThread) == 0x120);
	static_assert(offsetof(GraphPhysicsStepListener_F4MP, results) == 0x128);
	static_assert(offsetof(GraphPhysicsStepListener_F4MP, resultsCount) == 0x138);
	// The size: its deleting destructor (+131AD90, ID 2256824) frees 0x140 bytes.
	static_assert(sizeof(GraphPhysicsStepListener_F4MP) == 0x140);

	// What a generator of an animation graph (a clip, a blender) says of its time, for others to be matched to it: hangs at +0x78
	// of the generator, 0xA8 bytes (+14AFB80, ID 2261066, makes it). Read by src/game/ClipSync.h.
	struct GeneratorSyncInfo_F4MP
	{
		struct Point
		{
			std::int32_t event;  // 0
			float        time;   // 4
		};

		Point        points[16];  // 000 +14AFB80
		float        length;      // 080 0: it isn't matched. +14AFB80, +14B9D00 (ID 2261200)
		float        time;        // 084 +14AFB80, +14B9D00
		float        speed;       // 088 +14AFB80
		std::int8_t  pointCount;  // 08C +14AFB80
		bool         loops;       // 08D +14AFB80
		std::byte    pad08E[2];   // 08E
		std::int32_t startPoint;  // 090 the point before its time, -2: none. +14B9B30 (ID 2261199)
		float        start;       // 094 +14B9B30
		std::int32_t endPoint;    // 098 the point after its time, -2: none. +14B9B30
		float        end;         // 09C +14B9B30
		float        part;        // 0A0 how far its time is between the two: +14BA060 (ID 2261201)
		float        rate;        // 0A4 the speed it plays at: +14AFB80
	};
	static_assert(offsetof(GeneratorSyncInfo_F4MP, length) == 0x80);
	static_assert(offsetof(GeneratorSyncInfo_F4MP, time) == 0x84);
	static_assert(offsetof(GeneratorSyncInfo_F4MP, speed) == 0x88);
	static_assert(offsetof(GeneratorSyncInfo_F4MP, pointCount) == 0x8C);
	static_assert(offsetof(GeneratorSyncInfo_F4MP, loops) == 0x8D);
	static_assert(offsetof(GeneratorSyncInfo_F4MP, startPoint) == 0x90);
	static_assert(offsetof(GeneratorSyncInfo_F4MP, start) == 0x94);
	static_assert(offsetof(GeneratorSyncInfo_F4MP, endPoint) == 0x98);
	static_assert(offsetof(GeneratorSyncInfo_F4MP, end) == 0x9C);
	static_assert(offsetof(GeneratorSyncInfo_F4MP, part) == 0xA0);
	static_assert(offsetof(GeneratorSyncInfo_F4MP, rate) == 0xA4);
	static_assert(sizeof(GeneratorSyncInfo_F4MP) == 0xA8);
}
