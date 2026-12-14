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
	// The size: Actor's vtable has 307 slots (vtables.tsv, +25683B0).
	static_assert(sizeof(ActorVtbl_F4MP) == 307 * 8);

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
}
