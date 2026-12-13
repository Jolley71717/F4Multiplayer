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
}
