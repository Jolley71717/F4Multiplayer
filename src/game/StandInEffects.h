#pragma once

#include <cstdint>

// What an effect a friend's stand-in, or our copy of their NPC, put on somebody comes to. A stand-in replays its friend's
// attacks, and some of those hit here for real: a railway spike, a harpoon, a flamer's or a cryolator's stream
// (AttackKind::Fire::kFired), a swing. The hit does no damage (Puppets' zero damage multiplier, which comes in as the hit's
// data is made: +E39D20, ID 2236864), but the engine puts the weapon's on-hit effects on whoever was hit all the same
// (Projectile::ProcessImpacts, +E44930, ID 2236980; a swing's, +CDAA40 and +CDA760). A Wounding rifle's bleed then took
// health here, while the friend's game put its own bleed on its copy and reported what that took
// (CopyHealth::Book::OurEffect): the NPC our game runs bled twice.
//
// So an effect of a stand-in's that takes health is refused at its target, where every effect lands (MagicTarget::AddTarget,
// Puppets' AddTargetHook): that health comes as their game's report. The rest still lands, because nothing reports it. A
// Cryolator's freeze is a script (cryoFreezeSCRIPT) that counts the hits, slows the target and at last paralyzes it, and
// takes no health. It has to happen in the game that runs the NPC, or the raider walks on for everyone. So do a stagger, a
// crippled leg, a slow and the frenzy of a legendary. By what the effect's record says, never by a list of guns or effects,
// so a mod's weapon goes the same way. One limit: a script's work isn't in its record, so one that takes health by itself is
// let by and still takes it twice.
//
// On another friend's stand-in nothing of a stand-in's lands: that friend's own game says what state they are in. Nor does
// anything on our player with friendly fire off, by a swing (a shot flies through them first, InertImpact::GunPasses). Our
// player's magic target has a vtable of its own with the same function in it (Actor's AddTarget, +CE1F20, ID 2231314), so it is
// asked there too. With friendly fire on everything lands on our player: their game reports the blow and nothing of its effect,
// so this is the one place it happens. A swing's own stagger is no effect: the hit has it from the weapon and the two bodies
// (+E38100, ID 2236854), whatever the damage, so it never comes this way and isn't stopped here.
//
// Our copy of an NPC a friend's game runs fires real shots and swings too (the same zero multiplier). On an NPC our game runs it
// is the same double: their game puts the burn on its copy of ours and reports the health, as it does for its own player's
// (CopyHealth::Judge). So what takes health is refused there as well. On our player it must stay. Their NPC hits our stand-in in
// their game, and what comes of that is the hit's own damage (Protocol::PlayerHit, from a hit event that carries hit data). The
// burn it leaves on the stand-in there is nobody's to report, so a raider's fire burns us by our copy's shot or not at all.
// Kept free of the game so it can be tested.
namespace StandInEffects
{
	// What the effect's record says (EffectSetting::EffectSettingData).
	struct Effect
	{
		bool health = false;       // its first or second actor value is Health, or Rads (what radiation takes off it)
		bool hostile = false;      // flag 0x1. A cold effect of the game's names Health and is hostile but not detrimental.
		bool detrimental = false;  // flag 0x4
	};

	enum class Caster : std::uint8_t
	{
		kAnyone,    // our player, an NPC our game runs or nobody does: theirs is real here
		kStandIn,   // a friend's stand-in
		kMirrored,  // our copy of an NPC a friend's game runs
	};

	enum class Target : std::uint8_t
	{
		kNpc,        // an NPC, whoever's game runs it
		kStandIn,    // a friend's, not the caster itself
		kOurPlayer,
	};

	constexpr bool TakesHealth(const Effect& a_effect)
	{
		return a_effect.health && (a_effect.hostile || a_effect.detrimental);
	}

	// Whether an effect a_caster put on somebody else is refused at its target.
	constexpr bool Refused(Caster a_caster, Target a_target, const Effect& a_effect, bool a_friendlyFire)
	{
		if (a_caster == Caster::kAnyone) {
			return false;
		}
		if (a_target == Target::kOurPlayer) {
			return a_caster == Caster::kStandIn && !a_friendlyFire;
		}
		return (a_caster == Caster::kStandIn && a_target == Target::kStandIn) || TakesHealth(a_effect);
	}
}
