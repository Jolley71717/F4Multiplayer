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
	using CellEffect::SkipsBlast;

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

TEST("cell effect: an explosion strikes nothing only where its cell has no physics world")
{
	CHECK(SkipsBlast(true, false));   // a sentry bot's leg bursting in the arena, seen from Sanctuary
	CHECK(!SkipsBlast(true, true));   // a loaded cell: the engine's own
	CHECK(!SkipsBlast(false, false));  // no cell: the engine skips the pass itself
}

TEST("cell effect: an explosion whose passes are skipped at every update counts once")
{
	CellEffect::Blasts blasts;
	// Three legs burst together, and each explosion updates many times.
	for (int update = 0; update < 100; ++update) {
		for (const std::uint32_t id : { 0xFF00109Fu, 0xFF0010A0u, 0xFF0010A1u }) {
			CHECK(blasts.New(id) == (update == 0));
		}
	}
	// Many at once only push the oldest out.
	for (std::uint32_t id = 0xFF002000; id < 0xFF002000 + 16; ++id) {
		CHECK(blasts.New(id));
	}
	CHECK(blasts.New(0xFF00109F));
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
	// +E267DB: E8 F0 1F 00 00, an explosion's update calls the pass that strikes (+E287D0).
	static_assert(0xE265D0 + CellEffect::STRIKE_SITE.offset == 0xE267DB);
	constexpr std::array<std::uint8_t, 5> STRIKE{ 0xE8, 0xF0, 0x1F, 0x00, 0x00 };
	CHECK(HookChain::CallTarget(STRIKE, BASE + 0xE267DB) == BASE + 0xE287D0);
	// +E2B7F7: E8 64 F1 FF FF, its first step calls the pass that looks for what it reaches (+E2A960).
	static_assert(0xE2B7A0 + CellEffect::REACH_SITE.offset == 0xE2B7F7);
	constexpr std::array<std::uint8_t, 5> REACH{ 0xE8, 0x64, 0xF1, 0xFF, 0xFF };
	CHECK(HookChain::CallTarget(REACH, BASE + 0xE2B7F7) == BASE + 0xE2A960);
}
