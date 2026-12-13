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
