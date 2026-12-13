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
}
