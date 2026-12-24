#pragma once

#include <chrono>
#include <cstdint>

// How a reported attack (a shot, a swing or a punch) is replayed on a stand-in, by what it holds.
namespace AttackKind
{
	constexpr std::int32_t GUN_TYPE = 9;  // RE::WEAPON_TYPE::kGun

	// Guns replay through the animation graph ("attackStart": the firing animation; its bullet is kept from the engine,
	// HoldsOwnFire, when it is a plain one or would go off with no inert launch to give it, ShotReplay).
	// Melee weapons, and fists when nothing is held, refuse that event: they perform the engine's
	// own attack action instead.
	constexpr bool ReplaysAsGun(std::int32_t a_weaponType, bool a_holdsWeapon)
	{
		return a_holdsWeapon && a_weaponType == GUN_TYPE;
	}

	// Whether an actor with these weapons equipped (their types, in the order the engine lists them) replays as a gun:
	// any one of them a gun. A grenade or a mine is equipped beside the gun, and at times listed before it: taken as
	// what it holds, a friend's shots were replayed as swings with their gun out, and went unheard.
	template <class Types>
	constexpr bool HoldsGun(const Types& a_weaponTypes)
	{
		for (const std::int32_t type : a_weaponTypes) {
			if (ReplaysAsGun(type, true)) {
				return true;
			}
		}
		return false;
	}

	// What the attacker's own animation graph announced: "WeaponFire" (a shot leaving the gun) or "weaponSwing" (the hit
	// frame of a melee swing, a punch, or a gun's bash).
	enum class Event
	{
		kFire,
		kSwing,
	};

	// Whether an attack the attacker's graph announced goes to the others as a shot (ShotAction::kShot). A gun's bash
	// ("weaponSwing" with a gun in hand) does not: the receiver replays whatever a friend holding a gun reports as a shot
	// (ReplayShot: the firing animation, the muzzle flash and the gunshot), so every bash was heard as a gunshot. It has
	// no replay of its own on the wire; what it hits takes its damage in the attacker's game, and health sync carries it.
	constexpr bool ReportsAsShot(Event a_event, bool a_holdsGun)
	{
		return a_event == Event::kFire || !a_holdsGun;
	}

	// Whether a stand-in's own "WeaponFire" is kept from the engine: a gun's (a throw's, payload "2", is held by
	// ThrowReplays) within HOLD_FIRE_FOR of a shot replayed on it. The replay's "attackStart" plays the firing animation,
	// and the animation's "WeaponFire" had the engine fire a real bullet from the stand-in (seen on the rig: a 10mm round
	// of the stand-in's hit our player on every replayed shot, whichever way it faced, so a friend's every shot showed
	// the other player a hit's flash, blood and damage marker). The friend's shot is fired in their game, not here. A
	// stand-in never attacks on its own (Puppets), so a window after the last replay is enough: an automatic gun's next
	// replay renews it.
	inline constexpr std::chrono::milliseconds HOLD_FIRE_FOR{ 1500 };

	constexpr bool HoldsOwnFire(Event a_event, bool a_throw, std::chrono::steady_clock::duration a_sinceReplay)
	{
		return a_event == Event::kFire && !a_throw && a_sinceReplay >= std::chrono::steady_clock::duration::zero() && a_sinceReplay <= HOLD_FIRE_FOR;
	}

	// The projectile record's flags (BGSProjectile::BGSProjectileFlags; WeaponFire.cpp checks them against CommonLib's):
	// hitscan, its explosion flag, and its motion type (one bit each, in the high half).
	inline constexpr std::uint32_t PROJECTILE_HITSCAN = 0x1;
	inline constexpr std::uint32_t PROJECTILE_EXPLOSION = 0x2;
	inline constexpr std::uint32_t PROJECTILE_MOTION_MISSILE = 0x10000;  // a bullet, and a missile launcher's missile
	inline constexpr std::uint32_t PROJECTILE_MOTION_BEAM = 0x40000;
	inline constexpr std::uint32_t PROJECTILE_MOTION_TYPES = 0x7F0000;

	// Whether a record's motion type is a plain bullet's or a beam's: none set, missile or beam (not a lobbed grenade, a
	// flamer's stream, a cone, a barrier or an arrow).
	constexpr bool IsPlainMotion(std::uint32_t a_flags)
	{
		const auto motion = a_flags & PROJECTILE_MOTION_TYPES;
		return motion == 0 || motion == PROJECTILE_MOTION_MISSILE || motion == PROJECTILE_MOTION_BEAM;
	}

	// Whether a plain bullet or beam may fly as a friend's trail: a plain motion and not hitscan. A hitscan record may
	// settle what it hits inside Projectile::Launch, before the inert launch zeroes the made projectile's damage
	// (InertShots), so it is held as before. None of the game's own guns seen has the flag (their bullets and lasers are
	// 40A0C and 40A08); this is for other and modded records.
	constexpr bool IsPlainTrail(std::uint32_t a_flags)
	{
		return IsPlainMotion(a_flags) && (a_flags & PROJECTILE_HITSCAN) == 0;
	}

	// An enchantment's casting type and delivery as the engine keeps them (EnchantmentItem::Data, MagicSystem::CastingType
	// and MagicSystem::Delivery, which CommonLib leaves undefined): a constant effect on the wielder.
	inline constexpr std::int32_t CAST_CONSTANT_EFFECT = 0;
	inline constexpr std::int32_t DELIVERY_SELF = 0;

	// Whether one of a gun's enchantments lands on whatever its shot hits (ShotReplay's a_hasEnchantment): anything but a
	// constant effect on the wielder. Fallout4.esm's armor-piercing receivers (enchModArmorPenetration: the 10mm's
	// automatic ones, the assault rifle's, the combat shotgun's) and its recon scope (EnchReconScopeEquipped) are constant
	// effects on the wielder, as are some legendaries (Bloodied, Nocturnal): they act on the one holding the gun, never on
	// what it hits. A legendary's bleed, poison or cryo, a melee mod's shock and a laser receiver's fire are fire and forget,
	// by touch: those land on a hit. A stand-in of a friend whose fresh 10mm had rolled an armor-piercing automatic receiver
	// showed no trail for any of their shots.
	constexpr bool EnchantmentOnHit(std::int32_t a_castingType, std::int32_t a_delivery)
	{
		return a_castingType != CAST_CONSTANT_EFFECT || a_delivery != DELIVERY_SELF;
	}

	// What becomes of a replayed shot's own projectile on a stand-in or a copy.
	enum class Fire
	{
		kHeld,   // kept from the engine (HoldsOwnFire): nothing leaves the gun
		kFired,  // the engine's own, as before
		kInert,  // launched from a copy of its record with no blast (InertShot.h): seen in flight, goes off nowhere
	};

	// What a stand-in's (a_standIn) or a mirrored NPC's shot of a gun firing this projectile (a_flags) comes to, with
	// a_explodes: the projectile names an explosion or has the explosion flag, a_enchanted: one of the gun's
	// enchantments has an effect that sets off an explosion (which no game legendary has; Explosive swaps the
	// projectile instead), and a_hasEnchantment: the gun carries an enchantment that lands on a hit (EnchantmentOnHit: a
	// legendary's Wounding, Freezing, Poisoner's; not an armor-piercing receiver's). Whatever goes off by its projectile: a missile, a mini nuke, a grenade launcher's shell, a
	// beam or a bullet with a blast of its own, a legendary's Explosive round. Its blast goes off in the shooter's game
	// and comes here as that game's report (WeaponFire::ApplyExplosion), once: fired here as it is, it went off twice,
	// and the stand-in's own blast hurt the NPCs our game runs a second time (docs/DESIGN.md, "Who sets off an
	// explosion"). With the inert launch in place (a_inert: InertShots::Installed) it is fired from a record with no
	// blast, so friends see it fly; without it, held. One that goes off by an enchantment alone is held: there is no
	// record to take the blast from. A stand-in's plain one, a bullet or a beam, used to be held (a real round of its
	// own hit our player, and nothing flew for friends to see but what the replay draws, MuzzleFlash); with the inert
	// launch in place and the trails on (a_trails: ini bFriendShotTrails, dev `trails`) it is launched inert like a
	// missile, from a copy of its record with no damage of its own and aimed where its friend aimed (InertShot::Swaps,
	// InertShot::Aims), so friends see a tracer or a laser's beam fly. Without either it is held, as before; so is a
	// hitscan one (IsPlainTrail). A gun with an enchantment that lands on a hit is no exception while trails pass through
	// bodies (a_passes, InertShots::PassesThrough). The engine reads the effect off the projectile's gun as it handles an impact
	// that has an actor (Projectile::ProcessImpacts, +E44930, ID 2236980, and the hit it queues there), never at the launch or at
	// a wall, and a trail gets no such impact (InertImpact.h). Its friend's game applies it, once. Where the impact check is not
	// in (another plugin's patch) such a gun's shot is held, or its bleed or poison could land on top of the reported damage. A copy's plain one is the engine's, as before. What neither goes off nor flies straight is fired as before, so friends see
	// it: a flamer's or a cryolator's stream, a harpoon or a railway spike, which hurt nobody here (the puppet's damage
	// multiplier is zero, Puppets) and go where the friend aimed, not at whoever the engine has the stand-in look at
	// (InertShot::Aims). A gun whose projectile we can't read (a_known false) is taken for a plain one, and held.
	constexpr Fire ShotReplay(bool a_standIn, bool a_known, std::uint32_t a_flags, bool a_explodes, bool a_enchanted, bool a_hasEnchantment, bool a_inert, bool a_trails, bool a_passes)
	{
		if (a_known && a_explodes) {
			return a_inert ? Fire::kInert : Fire::kHeld;
		}
		if (!a_known || a_enchanted) {
			return a_standIn || a_enchanted ? Fire::kHeld : Fire::kFired;
		}
		if (!a_standIn) {
			return Fire::kFired;
		}
		if (IsPlainMotion(a_flags)) {
			return a_inert && a_trails && IsPlainTrail(a_flags) && (a_passes || !a_hasEnchantment) ? Fire::kInert : Fire::kHeld;
		}
		return Fire::kFired;
	}

	enum class Replay
	{
		kNone,       // nothing: a swing or a punch with the weapon put away
		kSwing,      // the engine's own attack action (melee, fists)
		kFire,       // the firing animation and the gun's sound
		kSoundOnly,  // the gun's sound alone: the stand-in's gun is put away (it is still drawing it again)
	};

	// What a reported attack plays on a stand-in. A gun's shot is always heard: the stand-in's gun can be put away
	// while the shooter's is out (it is drawn again after it is dressed, which takes a moment), and their shots went
	// silent for that moment. The sound is played from the stand-in and needs nothing of the gun's 3D; the firing
	// animation needs the gun out. A swing with nothing drawn would have the engine draw the weapon first, so it waits.
	constexpr Replay ReplayShot(bool a_holdsGun, bool a_drawn)
	{
		if (a_holdsGun) {
			return a_drawn ? Replay::kFire : Replay::kSoundOnly;
		}
		return a_drawn ? Replay::kSwing : Replay::kNone;
	}
}
