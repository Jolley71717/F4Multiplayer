#pragma once

#include <chrono>
#include <cmath>
#include <optional>

// Our player's first E on an NPC another game runs started no conversation; the second did (Arturo, rig 2026-12-08; Codsworth
// granted to the joiner with no menu, 2026-12-09). Read from the 1.11.240 code: TESNPC's Activate (+655D60, ID 2207441)
// starts the talk on the NPC's own AI process: the greeting (AIProcess::ProcessGreet +CFFE70) or the initiate path (+C67F20,
// ID 2229774) sets the NPC's dialogue target, queues the line on its process and re-evaluates its package, and the dialogue
// menu is opened later (+BAEFC0, ID 2227139) by what that process and package carry on. Our copy of a friend's NPC runs no
// AI (Puppets: the do-nothing package, UpdateNoAI), so that start dies there; our E only claims the NPC, and the takeover
// lands a round trip later. The second E finds it ours.
// So the E is played again once (NpcSync: the same activation the player made, ActivateRef by our player) after the
// takeover is granted, while the press is recent, its own AI has had a moment (SETTLE), no menu is up, no conversation
// started, the NPC is alive and out of combat, our player is in no scene, and our player still faces it within reach. Kept
// free of the game so it can be tested.
namespace TalkReplay
{
	using Clock = std::chrono::steady_clock;

	constexpr auto WITHIN = std::chrono::seconds(5);             // as long after the press as the E is played again (NpcSync's ACTIVATION_TO_TALK)
	constexpr auto SETTLE = std::chrono::milliseconds(100);      // after the grant: its own AI given back (Puppets::ReleaseNpc) first
	constexpr float REACH = 250.0f;                              // game units: fActivatePickLength (180 in 1.11.240) and a body's slack
	constexpr float FACING_COS = 0.70710678f;                    // within 45 degrees of where our player faces

	// How squarely a player at (a_x, a_y) with heading a_heading (radians, the engine's angle.z: forward is (sin, cos))
	// faces the point (a_toX, a_toY): the cosine of the angle between, 1 for straight ahead. On top of it: 1.
	inline float Facing(float a_x, float a_y, float a_heading, float a_toX, float a_toY)
	{
		const float dx = a_toX - a_x;
		const float dy = a_toY - a_y;
		const float length = std::sqrt(dx * dx + dy * dy);
		if (!(length > 1.0f) || !std::isfinite(a_heading)) {
			return 1.0f;
		}
		return (std::sin(a_heading) * dx + std::cos(a_heading) * dy) / length;
	}

	// Whether our E on a copy is a talk, the one activation played again: not while sneaking (a pickpocket, which a second
	// press would repeat, a crime perhaps), not on our own companion (its command mode), nor on one dead (its loot) or hostile
	// to us (no talk). Anything else on a living NPC is the game's talk.
	constexpr bool Arms(bool a_sneaking, bool a_ourCompanion, bool a_dead, bool a_hostile)
	{
		return !a_sneaking && !a_ourCompanion && !a_dead && !a_hostile;
	}

	struct Facts
	{
		Clock::duration                sincePress{};  // since our player's E on it
		std::optional<Clock::duration> sinceGrant;    // since the server gave it to us (none yet: still the other game's)
		bool                           menuOpen = false;  // a menu is up, or one opened since the press (the dialogue menu: the first E worked; a
		                                                  // pickpocket's container, a barter), however short
		bool                           talking = false;   // a conversation is open (NpcSync::TalkingTo, the engine's dialogue)
		bool                           npcDead = false;
		bool                           npcInCombat = false;
		bool                           playerInScene = false;  // a scene holds our player
		float                          distance = 0.0f;  // from our player
		float                          facing = 1.0f;    // Facing
	};

	enum class Verdict
	{
		kWait,    // not ours yet, or just granted: asked again next frame
		kReplay,  // play the E again now (once)
		kDrop,    // too late, or the moment is gone: forgotten
	};

	constexpr Verdict Judge(const Facts& a_facts)
	{
		if (a_facts.sincePress >= WITHIN || a_facts.menuOpen || a_facts.talking) {
			return Verdict::kDrop;
		}
		if (!a_facts.sinceGrant || *a_facts.sinceGrant < SETTLE) {
			return Verdict::kWait;
		}
		if (a_facts.npcDead || a_facts.npcInCombat || a_facts.playerInScene || !(a_facts.distance <= REACH) || !(a_facts.facing >= FACING_COS)) {
			return Verdict::kDrop;
		}
		return Verdict::kReplay;
	}
}
