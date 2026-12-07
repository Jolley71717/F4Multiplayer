#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <vector>

#include "Protocol.h"

// What a friend's stand-in carries of its player, so the NPCs and traps of our game treat it as their own game treats
// them. A stand-in is an ordinary actor in their gear: its owner's perks, crippled limbs and stealth effects were theirs
// alone, so an enemy our game runs found a friend with every rank of Sneak as easily as an unskilled one, our copy of a
// mine went off under a friend whose Sneak keeps mines quiet (and its report set theirs off), and a friend limping on a
// crippled leg walked upright here.
//
// Their game tells it in its status (Protocol::PlayerStatus: crippled, veils, perks; kept by the server for joiners) and
// ours puts it on the stand-in, through the engine's own ways, so its engine does the rest:
//   - perks: the owner's perks that change how the world treats them and nothing else (PERKS: detection, mines, floor
//     traps), given to the stand-in, taken off when the owner no longer has them. A perk with a script, an ability or
//     any other entry point is never given: it would act in our game for the wrong player.
//   - crippled limbs: the stand-in's own limb conditions damaged to 0 and restored as the owner's are, so the engine
//     plays the cripple and the limp as it does for any actor whose leg is crippled. Its health is held full apart
//     (Puppets' KeepHealthy holds health alone).
//   - veils: FO4 has no Chameleon actor value, and a Stealth Boy's chameleon effect runs a script, so neither is cast
//     on the stand-in. Their Invisibility actor value is set instead while the owner is invisible, or veiled by a
//     chameleon effect and sneaking (a Stealth Boy's and chameleon armor's work only then): NPCs here do not see them.
// Pure bookkeeping (what to give, what to take back), so it is tested without the game.
namespace StandInTraits
{
	struct AllowedPerk
	{
		std::uint32_t    id = 0;  // Fallout4.esm
		std::string_view name;
	};

	// Fallout4.esm's perks every entry of which is one of the entry points that change how the world treats the perk's
	// owner, with no script and no ability: CalculateMineExplodeChance (0x03: no mines or floor plates set off),
	// IgnoreRunningDuringDetection (0x0F), ModDetectionLight (0x2F), ModDetectionMovement (0x30) and
	// ModDetectionSneakSkill (0x39). Found by a scan of the PERK records of Fallout4.esm and the DLCs (2026-12-07): the DLCs
	// have none but a Far Harbor simulation's (left out). Sneak05 (and PlayerPerk) carry other entry points too: left
	// out, the stand-in of a rank 5 sneaker hides as rank 4 does.
	inline constexpr std::array PERKS{
		AllowedPerk{ 0x0004C935, "Sneak01" },
		AllowedPerk{ 0x000B9882, "Sneak02" },
		AllowedPerk{ 0x000B9883, "Sneak03" },  // no mines or floor plates set off
		AllowedPerk{ 0x000B9884, "Sneak04" },  // running does not give them away
		AllowedPerk{ 0x00061686, "PerkBobbleheadSneak" },
		AllowedPerk{ 0x0008E3A4, "PerkMagUSCovertOperations" },
		AllowedPerk{ 0x002496A0, "StealthBoyBonuses" },
		AllowedPerk{ 0x0004D873, "MightDelete_SilentRunning" },
	};
	static_assert(PERKS.size() <= Protocol::MAX_TRAIT_PERKS);

	// The limbs in Protocol::Limb's bit order, with the actor value (Fallout4.esm AVIF) that is each one's condition.
	struct LimbValue
	{
		std::uint8_t     bit = 0;
		std::string_view value;  // its editor ID, for the console
	};
	inline constexpr std::array LIMBS{
		LimbValue{ Protocol::Limb::kHead, "PerceptionCondition" },
		LimbValue{ Protocol::Limb::kTorso, "EnduranceCondition" },
		LimbValue{ Protocol::Limb::kLeftArm, "LeftAttackCondition" },
		LimbValue{ Protocol::Limb::kRightArm, "RightAttackCondition" },
		LimbValue{ Protocol::Limb::kLeftLeg, "LeftMobilityCondition" },
		LimbValue{ Protocol::Limb::kRightLeg, "RightMobilityCondition" },
	};

	// Our player's crippled limbs from their conditions, in LIMBS' order: one at 0 or below is crippled.
	constexpr std::uint8_t Crippled(const std::array<float, LIMBS.size()>& a_conditions)
	{
		std::uint8_t bits = 0;
		for (std::size_t i = 0; i < LIMBS.size(); ++i) {
			if (!(a_conditions[i] > 0.0f)) {
				bits = static_cast<std::uint8_t>(bits | LIMBS[i].bit);
			}
		}
		return bits;
	}

	constexpr bool Allowed(std::uint32_t a_perk)
	{
		return std::ranges::any_of(PERKS, [&](const AllowedPerk& a_allowed) { return a_allowed.id == a_perk; });
	}

	// The stand-in is hidden from NPCs' eyes (its Invisibility actor value at 1): its owner invisible, or veiled by a
	// chameleon effect and sneaking.
	constexpr bool Hidden(std::uint8_t a_veils, bool a_sneaking)
	{
		return (a_veils & Protocol::Veil::kInvisible) != 0 || ((a_veils & Protocol::Veil::kChameleon) != 0 && a_sneaking);
	}

	// What the owner's status asks for (their perks as our game names them).
	struct Wanted
	{
		std::uint8_t               crippled = 0;
		std::uint8_t               veils = 0;
		std::vector<std::uint32_t> perks;
	};

	// What we put on the stand-in: what to take back. A new stand-in (another actor) has nothing of it.
	struct Given
	{
		std::uint32_t              actor = 0;
		std::vector<std::uint32_t> perks;
		std::uint8_t               crippled = 0;
		bool                       hidden = false;
	};

	// What to do on the stand-in now.
	struct Plan
	{
		std::vector<std::uint32_t> give;     // perks to add
		std::vector<std::uint32_t> takeBack; // perks to remove
		std::uint8_t               cripple = 0;  // limbs to damage to 0
		std::uint8_t               heal = 0;     // limbs to restore
		bool                       hide = false;
		bool                       unhide = false;

		[[nodiscard]] bool Any() const { return !give.empty() || !takeBack.empty() || cripple != 0 || heal != 0 || hide || unhide; }
	};

	// The changes that bring the stand-in a_actor (its form ID; 0: none now) to a_wanted, a_given updated as if they were
	// all made. Only allowed perks are given, each once; only perks we gave are taken back.
	inline Plan Next(Given& a_given, const Wanted& a_wanted, std::uint32_t a_actor, bool a_sneaking)
	{
		Plan plan;
		if (a_given.actor != a_actor) {
			a_given = Given{ .actor = a_actor };
		}
		if (a_actor == 0) {
			return plan;
		}
		std::vector<std::uint32_t> perks;
		for (const auto perk : a_wanted.perks) {
			if (perk != 0 && Allowed(perk) && !std::ranges::contains(perks, perk)) {
				perks.push_back(perk);
			}
		}
		for (const auto perk : perks) {
			if (!std::ranges::contains(a_given.perks, perk)) {
				plan.give.push_back(perk);
			}
		}
		for (const auto perk : a_given.perks) {
			if (!std::ranges::contains(perks, perk)) {
				plan.takeBack.push_back(perk);
			}
		}
		a_given.perks = std::move(perks);
		const auto crippled = static_cast<std::uint8_t>(a_wanted.crippled & Protocol::Limb::kAll);
		plan.cripple = static_cast<std::uint8_t>(crippled & ~a_given.crippled);
		plan.heal = static_cast<std::uint8_t>(a_given.crippled & ~crippled);
		a_given.crippled = crippled;
		const bool hidden = Hidden(a_wanted.veils, a_sneaking);
		plan.hide = hidden && !a_given.hidden;
		plan.unhide = !hidden && a_given.hidden;
		a_given.hidden = hidden;
		return plan;
	}

	// The perks of a_owned (a status's, in the sender's game) that a status carries: the allowed ones, each once.
	inline std::vector<std::uint32_t> Told(const std::vector<std::uint32_t>& a_owned)
	{
		std::vector<std::uint32_t> told;
		for (const auto perk : a_owned) {
			if (Allowed(perk) && !std::ranges::contains(told, perk) && told.size() < Protocol::MAX_TRAIT_PERKS) {
				told.push_back(perk);
			}
		}
		return told;
	}

	// The console lines that carry out a_plan on the stand-in a_actor (as StandInCalm's set-up does: the engine's own
	// paths, the same as a script's AddPerk, DamageValue, RestoreValue and SetValue).
	inline std::vector<std::string> Commands(std::uint32_t a_actor, const Plan& a_plan)
	{
		std::vector<std::string> lines;
		for (const auto perk : a_plan.give) {
			lines.push_back(std::format("{:08X}.addperk {:08X}", a_actor, perk));
		}
		for (const auto perk : a_plan.takeBack) {
			lines.push_back(std::format("{:08X}.removeperk {:08X}", a_actor, perk));
		}
		for (const auto& limb : LIMBS) {
			if ((a_plan.cripple & limb.bit) != 0) {
				lines.push_back(std::format("{:08X}.damageav {} 10000", a_actor, limb.value));
			}
			if ((a_plan.heal & limb.bit) != 0) {
				lines.push_back(std::format("{:08X}.restoreav {} 10000", a_actor, limb.value));
			}
		}
		if (a_plan.hide || a_plan.unhide) {
			lines.push_back(std::format("{:08X}.setav invisibility {}", a_actor, a_plan.hide ? 1 : 0));
		}
		return lines;
	}
}
