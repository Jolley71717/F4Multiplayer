#include "Test.h"

#include "game/StandInEffects.h"

#include <array>

// What a friend's stand-in's weapon puts on somebody happens once in a session (game/StandInEffects.h): the health it takes as
// the friend's game reports it, the rest in the game that runs the NPC.
namespace
{
	using StandInEffects::Caster;
	using StandInEffects::Effect;
	using StandInEffects::Target;

	// The game's own records.
	constexpr Effect BLEED{ .health = true, .hostile = true, .detrimental = true };          // DamageHealthContact (Wounding)
	constexpr Effect COLD{ .health = true, .hostile = true, .detrimental = false };          // dtCryoColdEffectChanceLow
	constexpr Effect RADIATION{ .health = true, .hostile = true, .detrimental = true };      // DamageRadiationGammaGun, by Rads
	constexpr Effect CRYO_FREEZE{ .health = false, .hostile = true, .detrimental = true };   // CryoFreezeEffect01, a script
	constexpr Effect STAGGER{ .health = false, .hostile = true, .detrimental = true };       // StaggerEffect
	constexpr Effect CRYO_SLOW{ .health = false, .hostile = true, .detrimental = true };     // CryoSlow, on AnimationMult
	constexpr Effect CRIPPLE{ .health = false, .hostile = false, .detrimental = false };     // the Kneecapper's, a script
	constexpr Effect HEAL{ .health = true, .hostile = false, .detrimental = false };         // a mod's gun that heals
}

TEST("stand-in effects: with three players, a friend's bleed takes an NPC's health once and their freeze lands on it once")
{
	// Player `shooter`'s gun hits an NPC that player `runner`'s game runs. In the shooter's game their own player fired, so the
	// engine puts everything on the copy there, and that game reports the health it took to the runner's (CopyHealth). In the
	// other games the shot is a stand-in's.
	for (int runner = 0; runner < 3; ++runner) {
		for (int shooter = 0; shooter < 3; ++shooter) {
			if (runner == shooter) {
				continue;  // their own NPC, their own shot: no stand-in's hit counts for it
			}
			int                healthTaken = 0;  // off the NPC the session has, the runner's
			std::array<int, 3> frozen{};
			for (int game = 0; game < 3; ++game) {
				const auto caster = game == shooter ? Caster::kAnyone : Caster::kStandIn;
				frozen[game] += !StandInEffects::Refused(caster, Target::kNpc, CRYO_FREEZE, false);
				if (game == shooter || game == runner) {
					healthTaken += !StandInEffects::Refused(caster, Target::kNpc, BLEED, false);  // reported there, its own here
				}
			}
			CHECK(healthTaken == 1);
			CHECK(frozen[runner] == 1);
		}
	}
}

TEST("stand-in effects: with three players, a raider's burn takes a settler's health once, and a player's once")
{
	// A raider one game runs is mirrored in the other two, whose copies of it fire real shots.
	for (int raider = 0; raider < 3; ++raider) {
		const auto casterIn = [&](int a_game) { return a_game == raider ? Caster::kAnyone : Caster::kMirrored; };
		// It burns a settler that `runner`'s game runs. The raider's game reports the health its copy of the settler lost.
		for (int runner = 0; runner < 3; ++runner) {
			int healthTaken = 0;
			for (int game = 0; game < 3; ++game) {
				if (game == raider || game == runner) {
					healthTaken += !StandInEffects::Refused(casterIn(game), Target::kNpc, BLEED, false);
				}
			}
			CHECK(healthTaken == 1);
			CHECK(!StandInEffects::Refused(casterIn(runner), Target::kNpc, STAGGER, false));  // nobody reports a stagger
		}
		// It burns a player. Another game reports the blow alone, so the burn is their own game's to give, whatever friendly
		// fire is set to: refused there, no raider would ever burn a player it isn't run by.
		for (int player = 0; player < 3; ++player) {
			for (const bool friendlyFire : { false, true }) {
				CHECK(!StandInEffects::Refused(casterIn(player), Target::kOurPlayer, BLEED, friendlyFire));
				CHECK(!StandInEffects::Refused(casterIn(player), Target::kOurPlayer, CRYO_FREEZE, friendlyFire));
			}
		}
	}
}

TEST("stand-in effects: a friend's swing puts nothing on our player with friendly fire off, and everything with it on")
{
	for (const auto& effect : { BLEED, COLD, RADIATION, CRYO_FREEZE, STAGGER, CRYO_SLOW, CRIPPLE, HEAL }) {
		CHECK(StandInEffects::Refused(Caster::kStandIn, Target::kOurPlayer, effect, false));
		CHECK(!StandInEffects::Refused(Caster::kStandIn, Target::kOurPlayer, effect, true));
	}
}

TEST("stand-in effects: on an NPC what takes health is refused by its record, and nothing else is")
{
	for (const bool friendlyFire : { false, true }) {
		for (const auto caster : { Caster::kStandIn, Caster::kMirrored }) {
			for (const auto& effect : { BLEED, COLD, RADIATION }) {
				CHECK(StandInEffects::Refused(caster, Target::kNpc, effect, friendlyFire));
			}
			for (const auto& effect : { CRYO_FREEZE, STAGGER, CRYO_SLOW, CRIPPLE, HEAL }) {
				CHECK(!StandInEffects::Refused(caster, Target::kNpc, effect, friendlyFire));
			}
		}
	}
}

TEST("stand-in effects: nothing of one friend's lands on another friend's stand-in, and what is real here is left alone")
{
	for (const auto& effect : { BLEED, COLD, RADIATION, CRYO_FREEZE, STAGGER, CRYO_SLOW, CRIPPLE, HEAL }) {
		CHECK(StandInEffects::Refused(Caster::kStandIn, Target::kStandIn, effect, false));
		for (const auto target : { Target::kNpc, Target::kStandIn, Target::kOurPlayer }) {
			CHECK(!StandInEffects::Refused(Caster::kAnyone, target, effect, false));
		}
	}
}
