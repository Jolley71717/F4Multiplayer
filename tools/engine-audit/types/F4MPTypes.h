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
	// BSExternalServerStatusInfo const&>, vtable +253FF98, ID 4824486). The plugin's CreationsReply.cpp keeps the same layout.
	struct EnterCreationClubCallback_F4MP
	{
		std::uintptr_t vtable;  // 00 set where it is built: StartMenuBase's Call (+B01440, ID 2224526), case 0x2C
		StartMenuBase* menu;    // 08 the menu (`this` there); copied by its _Copy (+B04930, ID 4483066), read by its _Do_call (+B04960, ID 11752899)
	};
	static_assert(offsetof(EnterCreationClubCallback_F4MP, menu) == 0x08);
	static_assert(sizeof(EnterCreationClubCallback_F4MP) == 0x10);
}
