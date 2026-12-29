#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "Protocol.h"

namespace RE
{
	class Actor;
	class PlayerCharacter;
}

// A hit an NPC a friend's game runs lands on our stand-in there, made a real hit on our own player here (since
// 0.36.0). Up to 0.35 the friend's game sent only the number its stand-in took, after the stand-in's copy of our armor took
// its share, and we took that off our health: none of our own side of a hit ran (our perks, legendary armor effects,
// the limb, the stagger). Now it says what the hit was (PlayerHit::kind, weapon, explosion, rawDamage,
// attack, flags), and our game makes it as the engine makes any NPC's hit on the player, from our own copy of that NPC
// (read from Fallout4.exe 1.11.240):
//   - HitData's constructor (ID 2236839, +E36380), then, for a swing or a shot, HitData::InitializeHitData(aggressor,
//     target, BGSObjectInstanceT<TESObjectWEAP>&, BGSEquipIndex by value, bool melee) (ID 2236845, +E36AD0): the
//     weapon's damage from the copy (CombatFormulas::CalcWeaponDamage, its perks' entry points, a shot's fall-off with
//     the copy's distance), the attack's damage multiplier (an attack data set on the HitData first is kept: the friend's
//     attack, found by its event in the copy's race), the critical and the typed damage (radiation, energy, poison...),
//     the limb (HitData::SetTargetedLimb), and HitData::ReduceDamage (ID 2236862): our armor, our perks' entry points,
//     the limb's damage, blocking, reflected damage and VATS's damage multipliers, all of them our player's;
//   - for an explosion's blow, the explosion's own part of HitData's explosion set-up (ID 2236849, +E376A0: aggressor,
//     target, the weapon instance, the BGSExplosion, the damage and a multiplier), as the engine's explosion step calls
//     it (ID 2236848) with the explosion reference's base, damage and fall-off;
//   - then QueueDoHitMe(target, HitData*) (ID 2231111, +CD1B90: the task queue's QueueActorHitMe, ID 2229193), which
//     copies the HitData and runs Actor::DoHitMe (ID 2231148) on our player on the main thread: the health damage with
//     our difficulty (fDiffMultHPToPC*), the limb's condition and crippling, the stagger and the knock-down (the attack
//     data's), the image space. Asked for on the main thread, the hit runs within the call.
// Only the hit is made. The weapon's effects (a burn, radiation, poison) are not cast again: the copy's own replayed shot
// puts them on our player, whatever its damage multiplier (Projectile::ProcessImpacts, +E44930, ID 2236980;
// StandInEffects.h lets them land), and cast here too they came twice. The one exception is an explosion that went off in
// the friend's game alone: no copy here brings its own enchantment, so CastBlast does, once (net/BlastCasts.h).
// The copy's own outgoing damage is zeroed (Puppets::SetAttackDamage: its swings and shots are replays), and the engine
// multiplies a hit's damage by the aggressor's AttackDamageMult (+E3A258, in ID 2236864): the zero is lifted for the
// call that makes the hit and put back after.
// Not made real, but taken as it came (the old way): friendly fire (the shooter's game made it, its rules are theirs), a
// hit whose NPC is not to be seen here (no copy to strike with: PlayerHits::Judge's kTakeUnseen), a hit that names no
// kind (a sender that couldn't read it), and any hit when one of the functions does not begin as 1.11.240 has it.
// What stays on the friend's side: the reflected damage of our Ricochet-like perks hurts our copy of the NPC here, not
// the NPC in the friend's game; the limb is the engine's own choice for a hit without a projectile (weighted by the
// race's body parts), not the one the stand-in was struck in.
namespace RealHits
{
	// The functions, checked once: true when every one begins as 1.11.240 has it.
	bool Ready();

	// The hit made real on our player from a_attacker (our copy of the NPC that struck our stand-in), when it can be:
	// the health it takes before the engine's difficulty share, or nothing when it can't be (then it is taken as it came).
	std::optional<float> Strike(RE::PlayerCharacter* a_player, RE::Actor* a_attacker, const Protocol::PlayerHit& a_hit);

	// The same hit worked out and not made: the health it would take, before the engine's difficulty share. The engine's own
	// flag for a hit it only tries (kPredictDamage) is on it, as when it asks whether a blow would kill.
	std::optional<float> WouldTake(RE::PlayerCharacter* a_player, RE::Actor* a_attacker, const Protocol::PlayerHit& a_hit);

	// The hit landed on our stand-in in a friend's game, where nothing knew our difficulty or that we're in VATS: how our own
	// game scales damage to the player.
	float TakenMult(RE::PlayerCharacter* a_player, bool a_byPlayer);

	// Whether this explosion has an enchantment to cast.
	bool BlastHasEffect(std::uint32_t a_explosion);
	// The explosion's own enchantment cast on our player by a_attacker, as Explosion::ProcessTargets (+E27B70, ID 2236664)
	// casts it on each target it hit: at once by the owner's instant caster, at full strength, naming nobody else. Never
	// the weapon's.
	bool CastBlast(RE::PlayerCharacter* a_player, RE::Actor* a_attacker, std::uint32_t a_explosion);

	// For `net status`: " realHits=<made> realHitsFailed=<not made though asked> realLast='<the last one>'".
	std::string Describe();
}
