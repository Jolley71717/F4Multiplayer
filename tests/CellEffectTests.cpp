#include "Test.h"

#include "game/CellEffect.h"
#include "game/HookChain.h"

#include <array>

// Debris and effects in a cell that isn't loaded (game/CellEffect.h): which are left out, and the calls the guard sits on.
namespace
{
	using CellEffect::Cell;
	using CellEffect::HasNode;
	using CellEffect::LeavesOut;

	constexpr std::uintptr_t BASE = 0x140000000;
}

TEST("cell effect: a robot crippled in a cell that isn't loaded throws no debris")
{
	// RobCo Battlezone seen from Sanctuary: the actor has its cell, and the cell has no 3D.
	CHECK(LeavesOut(Cell{ .present = true }));
	CHECK(!HasNode(Cell{ .present = true }));
}

TEST("cell effect: in a loaded cell the engine makes its debris as before")
{
	constexpr Cell loaded{ .present = true, .has3D = true, .children = 9, .node = true };
	CHECK(HasNode(loaded));
	CHECK(!LeavesOut(loaded));
	// Five children are enough: the effects node is the fifth.
	CHECK(!LeavesOut(Cell{ .present = true, .has3D = true, .children = 5, .node = true }));
}

TEST("cell effect: a cell still being loaded or let go has no node either")
{
	// The engine compares the count with 4 and takes null for the node at 4 or fewer.
	for (std::uint16_t children = 0; children <= CellEffect::EFFECTS_CHILD; ++children) {
		CHECK(LeavesOut(Cell{ .present = true, .has3D = true, .children = children }));
	}
	// The count says it is there, but its place in the array is empty: the engine would hand that null on.
	CHECK(LeavesOut(Cell{ .present = true, .has3D = true, .children = 9, .node = false }));
}

TEST("cell effect: with no cell at all the engine's own way out is used, and nothing is counted")
{
	CHECK(!HasNode(Cell{}));
	CHECK(!LeavesOut(Cell{}));
}

TEST("cell effect: the engine's calls, as 1.11.240 has them, are read as calls of what the guard hooks")
{
	// +42D6C7: E8 C4 EC 33 00, the debris's spawn calls the constructor (+76C390).
	static_assert(0x42D500 + CellEffect::DEBRIS_SITES[0].offset == 0x42D6C7);
	constexpr std::array<std::uint8_t, 5> SPAWN{ 0xE8, 0xC4, 0xEC, 0x33, 0x00 };
	CHECK(HookChain::CallTarget(SPAWN, BASE + 0x42D6C7) == BASE + 0x76C390);
	// +4764A7: E8 E4 5E 2F 00, a weapon's shell casing calls it too.
	static_assert(0x476060 + CellEffect::DEBRIS_SITES[1].offset == 0x4764A7);
	constexpr std::array<std::uint8_t, 5> CASING{ 0xE8, 0xE4, 0x5E, 0x2F, 0x00 };
	CHECK(HookChain::CallTarget(CASING, BASE + 0x4764A7) == BASE + 0x76C390);
	// +771609: E8 62 43 4D 00, an effect's attach calls QueueNodeAttach (+C45970).
	static_assert(0x771440 + CellEffect::PARTICLE_SITE.offset == 0x771609);
	constexpr std::array<std::uint8_t, 5> ATTACH{ 0xE8, 0x62, 0x43, 0x4D, 0x00 };
	CHECK(HookChain::CallTarget(ATTACH, BASE + 0x771609) == BASE + 0xC45970);
}
