#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

// A robot crippled in a cell this game hasn't loaded crashed it (2026-12-14, a player's report: every save crashed as it
// loaded, with the mod on; then the rig's host in Sanctuary, the moment a friend's game reached RobCo Battlezone's stage
// 11). The stage's script cripples three limbs of a sentry bot that stands in the arena. In the game's own
// play the player is in the arena by then. Shared, the stage also runs in a game whose player is far away, and again at
// every load of a save from before it. Read from disk in 1.11.240:
// - Crippling a limb (+CA7DA0, Address Library ID 2230438) throws the part's debris (BGSDebris's spawn, 2197355, +42D500) and
//   then its effect (a BSTempEffectParticle, 2212102, +770680), both in the actor's parent cell. It never asks whether
//   the cell is loaded or the actor has 3D.
// - Both effects hang their model on the cell's effects node: child 4 of the cell's 3D (2200234, +4C9110: LOADED_CELL_DATA's
//   cell3D at +1C0). A cell that isn't loaded has none, and both then take null for the node.
// - Both hand the model and the node to TaskQueueInterface::QueueNodeAttach (2229188, +C45970), which takes a reference on
//   each with no test: `lock inc [rsi+8]` at +C459CC writes through null, an access violation on whichever thread it is.
//   The debris does it as it is made (BSTempEffectDebris's constructor, 2212059, +76C390, the call at +0x218). The effect
//   does it once its model has been read from disk (2212112, +771440, the call at +0x1C9), seconds later.
// So any script, console command or hit that cripples or bursts an actor in an unloaded cell crashes the game, vanilla
// too. The game's own quests hold dozens of stages that do so, and the session runs stages in games that aren't there.
//
// What the guard does: nobody can see debris or an effect in a cell that isn't loaded, so neither is hung anywhere.
// - The debris's constructor already has a way out when the cell is none (it returns an effect with no model that nothing
//   updates). Both calls of it (the debris's spawn, and a weapon's shell casing) go through a hook that names no cell when
//   the cell has no effects node.
//   An effect made that way is never listed, and the debris's spawn lets go of it without freeing it: 0x48 bytes and a
//   reference on the model for each piece left out, the engine's own loss whenever it makes debris with no cell.
// - The effect's attach is skipped when it has no node. The rest of what it does is to its own model, and its update ends it.
// The limb is crippled all the same, and where the cell is loaded the engine does everything, as before.
// Kept free of the game so it can be tested; CellEffects.cpp reads the cell and patches the engine.
namespace CellEffect
{
	// 1.11.240: the function each call is in (Address Library ID) and the call's offset in it.
	struct Site
	{
		std::uint64_t  id = 0;
		std::uintptr_t offset = 0;
	};

	inline constexpr std::uint64_t DEBRIS_CONSTRUCTOR = 2212059;  // BSTempEffectDebris's constructor (+76C390)
	inline constexpr std::uint64_t NODE_ATTACH = 2229188;         // TaskQueueInterface::QueueNodeAttach (+C45970)

	// Every call of the debris's constructor in the game.
	inline constexpr std::array<Site, 2> DEBRIS_SITES{ {
		{ 2197355, 0x1C7 },  // BGSDebris's spawn (+42D500): +42D6C7
		{ 2198917, 0x447 },  // TESObjectWEAP::EjectShellCasing (+476060): +4764A7
	} };
	// The effect's attach, once its model is read (BSTempEffectParticle, +771440): +771609.
	inline constexpr Site PARTICLE_SITE{ 2212112, 0x1C9 };

	// The cell's 3D (a NiNode), as the effects read it for their node.
	inline constexpr std::size_t   CHILDREN = 0x128;     // the children's array
	inline constexpr std::size_t   CHILD_COUNT = 0x132;  // how many of it are in use (16 bits)
	inline constexpr std::uint16_t EFFECTS_CHILD = 4;    // the child that effects hang on

	// The first few skipped effects are logged; the rest are only counted.
	inline constexpr std::uint32_t LOGGED = 5;

	// A cell, as far as an effect in it goes.
	struct Cell
	{
		bool          present = false;  // there is a cell
		bool          has3D = false;    // it is loaded, with its 3D
		std::uint16_t children = 0;     // how many children the 3D has in use
		bool          node = false;     // the effects child is there (read only when children is above EFFECTS_CHILD)
	};

	// Whether the engine finds a node to hang an effect on in this cell.
	constexpr bool HasNode(const Cell& a_cell)
	{
		return a_cell.present && a_cell.has3D && a_cell.children > EFFECTS_CHILD && a_cell.node;
	}

	// Whether debris in this cell is made without it: there is a cell, and the constructor would crash on it. With no
	// cell at all the constructor has its own way out, so that stays the engine's.
	constexpr bool LeavesOut(const Cell& a_cell)
	{
		return a_cell.present && !HasNode(a_cell);
	}
}
