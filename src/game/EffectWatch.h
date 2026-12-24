#pragma once

#include "game/EffectHold.h"

#include <cstdint>
#include <vector>

namespace RE
{
	class Actor;
}

// The engine's side of EffectHold: our player's activations of actors (a talk), Robotics Expert's Hack (no activation event: the
// hack's terminal opening with our player linked to the robot), the turrets and robots a terminal our player used commands (its LinkTerminalTurret,
// LinkTerminalProtectron and LinkTerminalAssaultron chains: the hacked terminal's and the hacker holotapes' shutdown,
// frenzy and turn-to-our-side), and the magic effects that begin on actors (TESMagicEffectApplyEvent), taken on the
// event's thread and handed to NpcSync on the main thread; and whether an actor still carries an effect.
namespace EffectWatch
{
	struct Began
	{
		std::uint32_t      target = 0;  // our game's form ID of the actor
		std::uint32_t      effect = 0;  // the magic effect (EffectSetting) form ID
		EffectHold::Caster caster = EffectHold::Caster::kOther;
	};

	void Install();

	// What came since the last call: the actors our player activated (our game's form IDs) and the effects begun.
	void Take(std::vector<std::uint32_t>& a_activated, std::vector<Began>& a_began);

	// Whether one of a_effects is on the actor and active (not inactive, dispelled or worn off).
	[[nodiscard]] bool AnyOn(RE::Actor* a_actor, const std::vector<std::uint32_t>& a_effects);

	// Counters for net status: activations and effects taken, effects dropped for a full inbox.
	[[nodiscard]] std::uint32_t Activations();
	[[nodiscard]] std::uint32_t Effects();
	[[nodiscard]] std::uint32_t Overflow();
	[[nodiscard]] std::uint32_t TerminalActors();
	[[nodiscard]] std::uint32_t Hacks();  // robots touched by our player's Robotics Expert hack (it fires no activation)
}
