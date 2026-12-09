#pragma once

#include <cstdint>
#include <string>

namespace RE
{
	class TESObjectREFR;
}

// A friend's explosion set off in our game, and what it leaves, hurts our player and our companions only with friendly
// fire on (FriendBlast.h says what and why). This patches the engine (1.11.240, by Address Library ID) and calls
// FriendBlast::Spares:
// - Explosion::ProcessTargets (ID 2236664, +E27B70), from its one call in the explosion's update (ID 2236666, +E287D0,
//   the call at +0x15E8, only when its targets are found and not yet dealt with). It walks the explosion's target list
//   and, for each target whose "processed" bit (ExplosionTarget +4, 0x4) is clear, deals the hit (HitData from the
//   explosion, the actor's hit), casts the explosion record's object effect on it, knocks it down, and sets the bit; one
//   whose bit is set is passed by. Our hook sets the bit on our player and our companions first, for a friend's.
// - A hazard applies its spell every so often (Hazard::Update, ID 2236802, +E34960; and ID 2236821, +E35890, which does
//   the same at once) through two functions, both handed the same few words: the hazard's owner (an actor or none), the
//   hazard, its radius and that squared. One goes over the high-process actors (ID 2236825, +E35BD0, reading the list
//   at ProcessLists +40 and its count at +50; called at +0x2EB and +0x135), the other is our player's (ID 2236830,
//   +E35F40, handed the player's handle; called at +0x2FC and +0x146). For a friend's hazard our player's is skipped,
//   and the NPCs' is handed the list without our companions.
// Every call is checked to call what 1.11.240 calls before any is patched; where one isn't (another version, another
// plugin's patch), nothing of that part is, logged, and a friend's blast hurts everyone as before.
namespace FriendBlasts
{
	// At plugin load. Whether every hook is in.
	bool Install();

	// An explosion our game just placed for another game (WeaponFire::ApplyExplosion, SetOffTrapExplosion): written down
	// with whose it is, a_radius its record's. a_player: the friend whose own player set it off (their report), 0 for one
	// that is no friend's (an NPC's they reported, a destructible's stage, a trap's), written down so that what it leaves,
	// or a piece of it, is never taken for a friend's blast beside it. Main thread.
	void OnSetOff(RE::TESObjectREFR* a_explosion, std::uint32_t a_player, float a_radius);

	// A load: nothing written down stands (after a session ends, what is written down runs out within HAZARD_KEPT).
	void Clear();

	// For `net status`: whether the hooks are in, and friends' blasts and fires kept from us, and taken.
	[[nodiscard]] std::string Describe();
}
