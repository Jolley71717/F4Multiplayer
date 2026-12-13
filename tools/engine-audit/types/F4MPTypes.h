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
}
