#include "Test.h"

#include "game/StandInSpells.h"

#include <cstdint>

// A friend's stand-in refuses every magic effect that pacifies, calms, frightens, frenzies or commands it (GitHub #713):
// Intimidation's pacify left one walking with its hands up on the intimidator's screen until they slept. Anyone else, and
// every other effect, is left as the game has it.
namespace
{
	using StandInSpells::Effect;
	using StandInSpells::Kind;

	// The effects as Fallout4.esm and the add-ons have them (form ID, archetype, HoldupKeyword).
	constexpr Effect HOLDUP_PACIFY{ .archetype = StandInSpells::SCRIPT, .formId = 0x000E1A52, .holdupKeyword = true };    // Intimidation 1, Animal Friend, Wasteland Whisperer
	constexpr Effect HOLDUP_COMMAND{ .archetype = StandInSpells::SCRIPT, .formId = 0x001C504F, .holdupKeyword = true };   // Intimidation 3
	constexpr Effect HOLDUP_FRENZY{ .archetype = StandInSpells::SCRIPT, .formId = 0x001C504D, .holdupKeyword = false };   // Intimidation 2's incite
	constexpr Effect HOLDUP_POISON{ .archetype = StandInSpells::SCRIPT, .formId = 0x000644DB, .holdupKeyword = false };
	constexpr Effect ROBOTICS_FRENZY{ .archetype = StandInSpells::SCRIPT, .formId = 0x002495DA, .holdupKeyword = false };
	constexpr Effect LEGENDARY_FRENZY{ .archetype = StandInSpells::FRENZY, .formId = 0x001F6AD5 };  // a frenzy legendary
	constexpr Effect MESMETRON{ .archetype = StandInSpells::FRENZY, .formId = 0x01002A9E };         // Automatron's robot frenzy
	constexpr Effect ARENA_CALM{ .archetype = StandInSpells::CALM, .formId = 0x00020754 };
	constexpr Effect YAO_GUAI_ROAR{ .archetype = StandInSpells::DEMORALIZE, .formId = 0x00106FBA };
	constexpr Effect MOD_COMMAND{ .archetype = StandInSpells::COMMAND_SUMMONED, .formId = 0x05000801 };  // a mod's, by its archetype alone

	// What must still land on a stand-in: a hit's damage, a chem, a script effect of another kind.
	constexpr Effect DAMAGE{ .archetype = 0, .formId = 0x00000D0A };
	constexpr Effect STAGGER{ .archetype = 33, .formId = 0x00012345 };
	constexpr Effect PARALYZE{ .archetype = 21, .formId = 0x0018526E };
	constexpr Effect OTHER_SCRIPT{ .archetype = StandInSpells::SCRIPT, .formId = 0x001C504E };  // HoldupCommandSpell's form ID: a spell, never an effect
}

TEST("stand-in spells: every rank of the hold-up perks is refused on a stand-in")
{
	for (const auto& effect : { HOLDUP_PACIFY, HOLDUP_COMMAND, HOLDUP_FRENZY, HOLDUP_POISON }) {
		CHECK(StandInSpells::Classify(effect) == Kind::kHoldup);
		CHECK(StandInSpells::Refuse(effect, true));
	}
}

TEST("stand-in spells: the engine's calm, fear, frenzy and command archetypes are refused, whatever their form")
{
	CHECK(StandInSpells::Classify(ARENA_CALM) == Kind::kCalm);
	CHECK(StandInSpells::Classify(YAO_GUAI_ROAR) == Kind::kFear);
	CHECK(StandInSpells::Classify(LEGENDARY_FRENZY) == Kind::kFrenzy);
	CHECK(StandInSpells::Classify(MESMETRON) == Kind::kFrenzy);
	CHECK(StandInSpells::Classify(MOD_COMMAND) == Kind::kCommand);
	for (const auto& effect : { ARENA_CALM, YAO_GUAI_ROAR, LEGENDARY_FRENZY, MESMETRON, MOD_COMMAND, ROBOTICS_FRENZY }) {
		CHECK(StandInSpells::Refuse(effect, true));
	}
	CHECK(StandInSpells::Classify(ROBOTICS_FRENZY) == Kind::kScript);
}

TEST("stand-in spells: a keyword alone marks a hold-up effect, a mod's own included")
{
	constexpr Effect modHoldup{ .archetype = StandInSpells::SCRIPT, .formId = 0x06000ABC, .holdupKeyword = true };
	CHECK(StandInSpells::Classify(modHoldup) == Kind::kHoldup);
	CHECK(StandInSpells::Refuse(modHoldup, true));
}

TEST("stand-in spells: anyone but a stand-in takes them as the game has it")
{
	for (const auto& effect : { HOLDUP_PACIFY, HOLDUP_FRENZY, LEGENDARY_FRENZY, ARENA_CALM, YAO_GUAI_ROAR }) {
		CHECK(StandInSpells::OfTheClass(effect));
		CHECK(!StandInSpells::Refuse(effect, false));
	}
}

TEST("stand-in spells: damage, a stagger, a paralysis and other script effects still land on a stand-in")
{
	for (const auto& effect : { DAMAGE, STAGGER, PARALYZE, OTHER_SCRIPT }) {
		CHECK(StandInSpells::Classify(effect) == Kind::kNone);
		CHECK(!StandInSpells::OfTheClass(effect));
		CHECK(!StandInSpells::Refuse(effect, true));
	}
}

TEST("stand-in spells: the known script effects keep their own form IDs (Fallout4.esm's, loaded first)")
{
	for (const auto& known : StandInSpells::SCRIPT_EFFECTS) {
		CHECK((known.formId & 0xFF000000) == 0);
		CHECK(known.kind != Kind::kNone);
		CHECK(StandInSpells::Classify(Effect{ .archetype = StandInSpells::SCRIPT, .formId = known.formId }) == known.kind);
	}
	CHECK(StandInSpells::Name(Kind::kHoldup) == "hold-up");
	CHECK(StandInSpells::Name(Kind::kNone) == "none");
}
