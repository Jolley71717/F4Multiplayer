#include "Test.h"

#include "game/StandInTraits.h"

#include <array>
#include <string>
#include <vector>

// A friend's stand-in carries what of its player changes how our game's NPCs and traps treat it: their Sneak and
// other detection perks, their crippled limbs, what hides them. Only allowed perks are given, only what we gave is
// taken back, and a new stand-in is given all of it afresh.
namespace
{
	namespace Limb = Protocol::Limb;
	namespace Veil = Protocol::Veil;
	using StandInTraits::Given;
	using StandInTraits::Wanted;

	constexpr std::uint32_t STAND_IN = 0xFF001234;
	constexpr std::uint32_t SNEAK1 = 0x0004C935;
	constexpr std::uint32_t SNEAK2 = 0x000B9882;
	constexpr std::uint32_t SNEAK3 = 0x000B9883;
	constexpr std::uint32_t SNEAK5 = 0x000B9881;    // carries a sneaking spell too: never given
	constexpr std::uint32_t INTIMIDATION = 0x001D02B5;  // an Activate entry with a script: never given

	bool Has(const std::vector<std::string>& a_lines, const std::string& a_line)
	{
		return std::ranges::contains(a_lines, a_line);
	}
}

TEST("stand-in traits: a crippled limb is one whose condition is at 0 or below, in the status's bit order")
{
	CHECK((StandInTraits::Crippled({ 100, 100, 100, 100, 100, 100 }) == 0));
	CHECK((StandInTraits::Crippled({ 100, 100, 100, 100, 0, 100 }) == Limb::kLeftLeg));
	CHECK((StandInTraits::Crippled({ -5, 1, 100, 0, 100, 0 }) == (Limb::kHead | Limb::kRightArm | Limb::kRightLeg)));
	CHECK((StandInTraits::Crippled({ 0, 0, 0, 0, 0, 0 }) == Limb::kAll));
	static_assert(StandInTraits::LIMBS.size() == 6);
	for (std::size_t i = 0; i < StandInTraits::LIMBS.size(); ++i) {
		CHECK(StandInTraits::LIMBS[i].bit == (1u << i));
	}
}

TEST("stand-in traits: only perks that change how the world treats their owner are told and given")
{
	CHECK(StandInTraits::Allowed(SNEAK1));
	CHECK(StandInTraits::Allowed(SNEAK3));
	CHECK(!StandInTraits::Allowed(SNEAK5));
	CHECK(!StandInTraits::Allowed(INTIMIDATION));
	CHECK(!StandInTraits::Allowed(0));
	CHECK((StandInTraits::Told({ SNEAK1, INTIMIDATION, SNEAK2, SNEAK1, SNEAK5 }) == std::vector<std::uint32_t>{ SNEAK1, SNEAK2 }));

	// A status naming a perk not on the list (another game's choice, or a made-up packet) gives nothing.
	Given      given;
	const auto plan = StandInTraits::Next(given, Wanted{ .perks = { INTIMIDATION, SNEAK2, SNEAK2 } }, STAND_IN, false);
	CHECK(plan.give == std::vector<std::uint32_t>{ SNEAK2 });
	CHECK(given.perks == std::vector<std::uint32_t>{ SNEAK2 });
}

TEST("stand-in traits: perks are given once, taken back when the owner loses them, and only those we gave")
{
	Given given;
	auto  plan = StandInTraits::Next(given, Wanted{ .perks = { SNEAK1, SNEAK2 } }, STAND_IN, false);
	CHECK((plan.give == std::vector<std::uint32_t>{ SNEAK1, SNEAK2 }));
	CHECK(plan.takeBack.empty());
	CHECK(!StandInTraits::Next(given, Wanted{ .perks = { SNEAK2, SNEAK1 } }, STAND_IN, false).Any());  // the same, in another order

	plan = StandInTraits::Next(given, Wanted{ .perks = { SNEAK1, SNEAK2, SNEAK3 } }, STAND_IN, false);  // a rank up
	CHECK(plan.give == std::vector<std::uint32_t>{ SNEAK3 });
	plan = StandInTraits::Next(given, Wanted{ .perks = { SNEAK3 } }, STAND_IN, false);  // a respec
	CHECK((plan.takeBack == std::vector<std::uint32_t>{ SNEAK1, SNEAK2 }));
	const auto lines = StandInTraits::Commands(STAND_IN, plan);
	CHECK(Has(lines, "FF001234.removeperk 0004C935"));
	CHECK(Has(lines, "FF001234.removeperk 000B9882"));
	CHECK(lines.size() == 2);
}

TEST("stand-in traits: a crippled limb is damaged on the stand-in, and restored as the owner heals")
{
	Given given;
	auto  plan = StandInTraits::Next(given, Wanted{ .crippled = Limb::kLeftLeg }, STAND_IN, false);
	CHECK(plan.cripple == Limb::kLeftLeg);
	CHECK(Has(StandInTraits::Commands(STAND_IN, plan), "FF001234.damageav LeftMobilityCondition 10000"));

	plan = StandInTraits::Next(given, Wanted{ .crippled = Limb::kLegs | Limb::kHead }, STAND_IN, false);
	CHECK(plan.cripple == (Limb::kRightLeg | Limb::kHead));
	CHECK(plan.heal == 0);

	plan = StandInTraits::Next(given, Wanted{ .crippled = Limb::kHead }, STAND_IN, false);  // a Stimpak
	CHECK(plan.heal == Limb::kLegs);
	const auto lines = StandInTraits::Commands(STAND_IN, plan);
	CHECK(Has(lines, "FF001234.restoreav LeftMobilityCondition 10000"));
	CHECK(Has(lines, "FF001234.restoreav RightMobilityCondition 10000"));
	CHECK(lines.size() == 2);

	// Bits past the six limbs are none of ours.
	CHECK((!StandInTraits::Next(given, Wanted{ .crippled = static_cast<std::uint8_t>(Limb::kHead | 0xC0) }, STAND_IN, false).Any()));
}

TEST("stand-in traits: invisible, or veiled by a chameleon effect while sneaking, the stand-in is hidden from NPCs' eyes")
{
	CHECK(!StandInTraits::Hidden(0, true));
	CHECK(StandInTraits::Hidden(Veil::kInvisible, false));
	CHECK(!StandInTraits::Hidden(Veil::kChameleon, false));  // a Stealth Boy, chameleon armor: only while sneaking
	CHECK(StandInTraits::Hidden(Veil::kChameleon, true));

	Given given;
	auto  plan = StandInTraits::Next(given, Wanted{ .veils = Veil::kChameleon }, STAND_IN, false);
	CHECK(!plan.Any());
	plan = StandInTraits::Next(given, Wanted{ .veils = Veil::kChameleon }, STAND_IN, true);  // they crouch
	CHECK(plan.hide);
	CHECK((StandInTraits::Commands(STAND_IN, plan) == std::vector<std::string>{ "FF001234.setav invisibility 1" }));
	CHECK((!StandInTraits::Next(given, Wanted{ .veils = Veil::kChameleon }, STAND_IN, true).Any()));
	plan = StandInTraits::Next(given, Wanted{ .veils = Veil::kChameleon }, STAND_IN, false);  // they stand up
	CHECK(plan.unhide);
	CHECK((StandInTraits::Commands(STAND_IN, plan) == std::vector<std::string>{ "FF001234.setav invisibility 0" }));
}

TEST("stand-in traits: a new stand-in is given everything afresh, and none is given while there is none")
{
	Given        given;
	const Wanted wanted{ .crippled = Limb::kRightLeg, .veils = Veil::kInvisible, .perks = { SNEAK1 } };
	CHECK(StandInTraits::Next(given, wanted, STAND_IN, false).Any());
	CHECK(!StandInTraits::Next(given, wanted, STAND_IN, false).Any());

	// Gone (out of range, a load): nothing to do, and what was given went with it.
	CHECK(!StandInTraits::Next(given, wanted, 0, false).Any());
	CHECK(given.perks.empty());

	// Placed again: all of it again on the new one, nothing taken back from it.
	const auto plan = StandInTraits::Next(given, wanted, STAND_IN + 1, false);
	CHECK(plan.give == std::vector<std::uint32_t>{ SNEAK1 });
	CHECK(plan.cripple == Limb::kRightLeg);
	CHECK(plan.hide);
	CHECK(plan.takeBack.empty());
	CHECK(plan.heal == 0);
	CHECK(!plan.unhide);
}

TEST("stand-in traits: every allowed perk fits a status, and none is listed twice")
{
	static_assert(StandInTraits::PERKS.size() <= Protocol::MAX_TRAIT_PERKS);
	std::vector<std::uint32_t> ids;
	for (const auto& perk : StandInTraits::PERKS) {
		CHECK(perk.id != 0);
		CHECK(perk.id <= 0x00FFFFFF);  // Fallout4.esm's: the same in every load order
		CHECK(!std::ranges::contains(ids, perk.id));
		ids.push_back(perk.id);
	}
	CHECK(StandInTraits::Told(ids) == ids);
}
