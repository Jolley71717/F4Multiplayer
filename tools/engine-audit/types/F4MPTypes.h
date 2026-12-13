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

	// MovementParameters: a path request's movement settings (BSPathingRequest::defaultParameters, +100), the speed the path
	// follower goes by among them. CommonLibF4 only declares its base, IMovementParameters. Mapped for play-along's follow
	// (src/game/FriendBot.cpp, ApplySpeed), whose speed reaches the player only through +D017A0 (ID 2231849), which writes
	// speedLevel into the current request's parameters (or makes new ones of 0x30 and sets every field below).
	// Size: +DC3500 (ID 2234327), +723BB0 (ID 2210770) and +D017A0 allocate 0x30 for one and set its vtable (24683A8).
	class MovementParameters
	{
	public:
		void*         vftable;            // 00 RE::VTABLE::MovementParameters (+24683A8): slot 0 +22C480 (ID 2188654), slot 1 +22CEF0 (ID 2188677)
		std::uint32_t refCount;           // 08 counted up and down locked by every holder (+DC3500, +D017A0)
		std::byte     pad0C[4];           // 0C
		float         unit10;             // 10 the three of +10..+18 are read together by +22CF20 (ID 2188679) and held to 0..1
		float         unit14;             // 14    by the load +22DAA0 (ID 2188698); set from game settings by the makers above
		float         unit18;             // 18
		float         speedLevel;         // 1C read by +22CEF0 (ID 2188677, vtable slot 1); set from +C71180 (ID 2229870): 2.0 for
		                                  //    the moveMode's run bit 0x80, 1.5 jog 0x1000, 1.25 fast walk 0x2000, else 1.0
		float         fromMovementData1A4;  // 20 read by +22CB90 (ID 2188671); +C71410 (ID 2229871): 1 over the actor's movement data +1A4
		float         fromMovementData1A8;  // 24 read by +22CBC0 (ID 2188674); +C71440 (ID 2229872): 1 over +1A8
		float         fromMovementData1D0;  // 28 read by +22CBB0 (ID 2188673); +C71470 (ID 2229873): 1 over +1D0
		std::byte     pad2C[4];           // 2C
	};
	static_assert(sizeof(MovementParameters) == 0x30);
	static_assert(offsetof(MovementParameters, vftable) == 0x00);
	static_assert(offsetof(MovementParameters, refCount) == 0x08);
	static_assert(offsetof(MovementParameters, unit10) == 0x10);
	static_assert(offsetof(MovementParameters, unit14) == 0x14);
	static_assert(offsetof(MovementParameters, unit18) == 0x18);
	static_assert(offsetof(MovementParameters, speedLevel) == 0x1C);
	static_assert(offsetof(MovementParameters, fromMovementData1A4) == 0x20);
	static_assert(offsetof(MovementParameters, fromMovementData1A8) == 0x24);
	static_assert(offsetof(MovementParameters, fromMovementData1D0) == 0x28);

	// FindTriangleForLocationTraversableFilter: which navmesh triangles a location may be put on, and how far above or below
	// it. CommonLibF4 lacks it. Built by +1DF33B0 (ID 2300685: this, flags in dl, above in xmm2, below in xmm3), tested by
	// its vtable slot 1 +1DF33E0 (ID 2300686). ObjectReference.MoveToNearestNavmeshLocation's functor (+11501D0, ID 2253333)
	// makes one with flags 1, above 0, below 64. Mapped for play-along's landing after a travel (src/game/FriendBot.cpp,
	// NearestNavmeshPoint), which mirrors it.
	class FindTriangleForLocationTraversableFilter
	{
	public:
		void*        vftable;   // 00 RE::VTABLE (+289B590): slot 0 +1DFF5F0, slot 1 +1DF33E0 (ID 2300686)
		float        maxAbove;  // 08 written from xmm2 by +1DF33B0; FLT_MAX when flags has 8; read by +1DF33E0 as the most a point
		                        //    may be above the triangle (with the triangle's own height, +0x0C of its 0x18 record)
		float        maxBelow;  // 0C written from xmm3 by +1DF33B0; read by +1DF33E0 as the most a point may be below it
		std::uint8_t flags;     // 10 written from dl by +1DF33B0; tested by +1DF33E0 against the triangle's flags (+0x14)
		std::byte    pad11[7];  // 11
	};
	static_assert(sizeof(FindTriangleForLocationTraversableFilter) == 0x18);
	static_assert(offsetof(FindTriangleForLocationTraversableFilter, vftable) == 0x00);
	static_assert(offsetof(FindTriangleForLocationTraversableFilter, maxAbove) == 0x08);
	static_assert(offsetof(FindTriangleForLocationTraversableFilter, maxBelow) == 0x0C);
	static_assert(offsetof(FindTriangleForLocationTraversableFilter, flags) == 0x10);
}
