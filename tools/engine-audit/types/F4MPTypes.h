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

	// PackageLocation: where a package sends its actor (TESPackage::packLoc, +38). CommonLibF4 only declares it. Mapped for
	// the friend bot's and play-along's follow (src/game/FriendBot.cpp), which makes one on the stack, sets its type, its
	// reference and its radius, and hands it to TESPackage::SetLocation (+759030, ID 2211681).
	// Size: TESPackage::SetProcedureType (+758B20, ID 2211680) allocates 0x20 for one before the ctor runs. The ctor
	// (+764980, ID 2211912) and the copy from a form's data (+7649B0, ID 2211913) write every field up to +0x20.
	class PackageLocation
	{
	public:
		void*         vftable;       // 00 PackageLocation's vtable (2517AC8), set by the ctor +764980 (ID 2211912); the dtor
		                             //    +764A80 (ID 2211914) puts IAIWorldLocationHandle's back
		std::int8_t   locationType;  // 08 read by +764AA0 (ID 2716722), set by SetType +764AB0 (ID 2211916); the ctor makes it 3,
		                             //    SetNearReference +764CC0 (ID 2211923) 0, the dtor -1
		std::byte     pad09[3];      // 09
		std::uint32_t radius;        // 0C written by SetRadius +764B50 (ID 2211917) for every type but -1, 1 and 13; SetType
		                             //    +764AB0 zeroes it for types 1 and 13; copied from a form's location data +8 (+7649B0)
		std::byte     pad10[8];      // 10 (+10 is zeroed by SetType and copied from the form's data +C: not named yet)
		union
		{
			std::uint32_t refHandle;  // 18 type 0: the reference's handle (SetNearReference +764CC0; read as a handle by +764B70, ID 2211918)
			void*         object;     // 18 types 1 and 4: the 8 bytes returned by +764C00 (ID 2211919) and +764C20 (ID 2211920)
		};
	};
	static_assert(sizeof(PackageLocation) == 0x20);
	static_assert(offsetof(PackageLocation, vftable) == 0x00);
	static_assert(offsetof(PackageLocation, locationType) == 0x08);
	static_assert(offsetof(PackageLocation, radius) == 0x0C);
	static_assert(offsetof(PackageLocation, refHandle) == 0x18);
	static_assert(offsetof(PackageLocation, object) == 0x18);
}
