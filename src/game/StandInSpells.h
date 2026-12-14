#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <string_view>

// A friend's stand-in takes no magic effect that pacifies, calms, commands, frightens or frenzies it (GitHub #713). A
// Nexus report on 0.26.0: with Charisma 10, a player's Intimidation pacified their friend's stand-in by accident, and on
// that player's screen the stand-in walked on with its hands up and its gun over its head until they slept. A save cleared it
// while stand-ins were placed again at a save; since 0.26.0 they stay through one, so nothing did.
//
// How the game does it (read from Fallout4.esm and its scripts, 1.11.240):
// - Intimidation, Wasteland Whisperer and Animal Friend pacify by a perk entry (Activate, run at once while the player aims at
//   a target its conditions pass), whose fragment casts HoldupPacifySpell (000E1A53) at the target. Its effect,
//   holdupPacifyEffect (000E1A52, a Script effect with the keyword HoldupKeyword 000E0BDE), runs holdupeffectscript: the
//   target goes into holdupquest's victim aliases (their HoldupPackage), HoldupAV (000E7726) to 1, aggression and assistance
//   down, its AI off and on again, and ChangeAnimFlavor(AnimFlavorHandsUp): the hands-up walk. Only the effect's end puts
//   them back, and on a stand-in nothing ended it. The perks' later ranks (incite, command) cast HoldupFrenzySpell and
//   HoldupCommandSpell on a target already pacified; HoldupPoison (damageHoldUpPoisonSCRIPT) does the same hands-up on its own.
// - Robotics Expert's frenzy (RoboticsExpertFrenzySpellEffect) is a Script effect as well, on robots.
// - The rest of the class has the engine's own archetypes: Calm (Arena_Calm, the calm poisons), Demoralize (fear: a yao
//   guai's roar, the fear poisons), Frenzy (the frenzy legendary ModLegendaryFrenzyEffect, the frenzy grenades and poisons,
//   Automatron's robot frenzy and its Mesmetron) and Command (none in the game's files: a mod's).
// A stand-in runs no AI and is driven by its friend's game, so none of these has anything to do to it but leave a state its
// friend's game never had. Each is refused at the target: the Character's MagicTarget::AddTarget (Puppets.cpp,
// AddTargetHook) returns false for one of them on a stand-in, as the engine's own refusals do, so no script of it runs.
// Pure rules, so they are tested without the game.
namespace StandInSpells
{
	// EffectArchetypes::ArchetypeID values (RE/E/EffectArchetypes.h).
	inline constexpr std::int32_t SCRIPT = 1;
	inline constexpr std::int32_t CALM = 6;
	inline constexpr std::int32_t DEMORALIZE = 7;
	inline constexpr std::int32_t FRENZY = 8;
	inline constexpr std::int32_t COMMAND_SUMMONED = 10;

	// Fallout4.esm's HoldupKeyword, on the hold-up effects (pacify, command, their dispel and explosion).
	inline constexpr std::uint32_t HOLDUP_KEYWORD = 0x000E0BDE;

	enum class Kind : std::uint8_t
	{
		kNone,     // anything else: a hit's damage, a chem, a shader
		kCalm,     // Calm
		kFear,     // Demoralize
		kFrenzy,   // Frenzy
		kCommand,  // Command (CommandSummoned)
		kHoldup,   // the perks' hold-up: pacify, incite, command (by keyword, or by form below)
		kScript,   // another Script effect of the class (below)
	};

	// Fallout4.esm's Script effects of the class without that keyword (Fallout4.esm loads first: these are their form IDs).
	struct Known
	{
		std::uint32_t    formId;
		Kind             kind;
		std::string_view name;
	};
	inline constexpr std::array<Known, 3> SCRIPT_EFFECTS{ {
		{ 0x001C504D, Kind::kHoldup, "HoldupFrenzyEffect" },               // Intimidation 2's incite
		{ 0x000644DB, Kind::kHoldup, "HoldupPoison" },                     // a hold-up's hands-up, by a poison
		{ 0x002495DA, Kind::kScript, "RoboticsExpertFrenzySpellEffect" },  // Robotics Expert's frenzy
	} };

	// What the game says of a magic effect landing on an actor.
	struct Effect
	{
		std::int32_t  archetype = -1;
		std::uint32_t formId = 0;
		bool          holdupKeyword = false;  // the effect has HOLDUP_KEYWORD
	};

	inline Kind Classify(const Effect& a_effect)
	{
		switch (a_effect.archetype) {
		case CALM:
			return Kind::kCalm;
		case DEMORALIZE:
			return Kind::kFear;
		case FRENZY:
			return Kind::kFrenzy;
		case COMMAND_SUMMONED:
			return Kind::kCommand;
		default:
			break;
		}
		if (a_effect.holdupKeyword) {
			return Kind::kHoldup;
		}
		const auto known = std::ranges::find(SCRIPT_EFFECTS, a_effect.formId, &Known::formId);
		return known != SCRIPT_EFFECTS.end() ? known->kind : Kind::kNone;
	}

	// Whether the effect is one of the class. Asked before whether the target is a stand-in: AddTarget runs for every NPC,
	// and few effects are of it.
	inline bool OfTheClass(const Effect& a_effect)
	{
		return Classify(a_effect) != Kind::kNone;
	}

	// Whether the effect is refused on its target: one of the class, on a friend's stand-in. Anyone else takes it as the game
	// has it (an NPC another game runs is that game's to pacify or not: not here).
	inline bool Refuse(const Effect& a_effect, bool a_standIn)
	{
		return a_standIn && OfTheClass(a_effect);
	}

	inline std::string_view Name(Kind a_kind)
	{
		switch (a_kind) {
		case Kind::kCalm:
			return "calm";
		case Kind::kFear:
			return "fear";
		case Kind::kFrenzy:
			return "frenzy";
		case Kind::kCommand:
			return "command";
		case Kind::kHoldup:
			return "hold-up";
		case Kind::kScript:
			return "frenzy script";
		default:
			return "none";
		}
	}
}
