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
}
