#pragma once

// F4MPBot's climb into a power armor frame and out of it, read and timed (no game or network dependency:
// tests/ClimbArgsTests.cpp).
//
//   --climb IN:STAY          with --frame and --frame-kit: stands off the frame, walks up to it, gets in IN seconds after it
//                            was welcomed, stays in it STAY seconds, gets out and stands by it
//   --climb-gun HEX          this gun in hand, holstered
//   --climb-drawn 1          ... or drawn
//   --climb-grenade HEX      this grenade equipped just before it gets in, so told with the frame's pieces
//
// What is told, in which order and when, is a real game's, read in its code (Party::SampleStatus, Session's gear check,
// NpcSync::ShareMade, Spawns' kits) and timed by two real climbs in and out, each game's log beside the other's. The gear
// comes a moment before the status: it is told at once, the status at most every quarter second (STATUS_MIN_GAP).

#include "FrameArgs.h"
#include "Protocol.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace ClimbArgs
{
	using Ms = std::chrono::milliseconds;

	struct Plan
	{
		int in = 0;    // seconds after the welcome
		int stay = 0;  // seconds in the frame, from the end of the climb in

		bool operator==(const Plan&) const = default;
	};

	// What it has on: a vault suit and a Pip-Boy, then what the flags name.
	struct Gear
	{
		std::uint32_t gun = 0;
		std::uint32_t grenade = 0;
		bool          drawn = false;
	};
	inline constexpr std::uint32_t VAULT_SUIT = 0x0001EED7;
	inline constexpr std::uint32_t PIP_BOY = 0x00021B3B;
	// The frame item the engine puts on whoever is in a T-45 frame (PowerArmorFurnitureT45_NoHelm's and its kind).
	inline constexpr std::uint32_t FRAME_ITEM = 0x0003E577;

	inline constexpr int MIN_IN = 5;  // its stand-in is placed, dressed and walks up before

	namespace detail
	{
		inline std::optional<int> Seconds(std::string_view a_text)
		{
			int value = 0;
			const auto [end, ec] = std::from_chars(a_text.data(), a_text.data() + a_text.size(), value);
			if (ec != std::errc{} || end != a_text.data() + a_text.size() || value < 0 || value > 3600) {
				return std::nullopt;
			}
			return value;
		}
	}

	// --climb's value: IN:STAY.
	inline std::optional<Plan> ParseClimb(std::string_view a_value)
	{
		const auto colon = a_value.find(':');
		if (colon == std::string_view::npos) {
			return std::nullopt;
		}
		const auto in = detail::Seconds(a_value.substr(0, colon));
		const auto stay = detail::Seconds(a_value.substr(colon + 1));
		if (!in || !stay || *in < MIN_IN || *stay < 1) {
			return std::nullopt;
		}
		return Plan{ *in, *stay };
	}

	// --climb-gun's and --climb-grenade's value: a base form in hex.
	inline std::optional<std::uint32_t> ParseItem(std::string_view a_value)
	{
		return FrameArgs::detail::Hex(a_value);
	}

	// ---- What is told, and when ---------------------------------------------------------------------------------

	enum class Tell
	{
		kGear,          // what it has on, at the start
		kGearEntering,  // the grenade and the frame's pieces too: told at once as the climb begins (Equipment::AddEnteredPieces)
		kIn,            // status: in power armor, the frame's base (no reference: every game has another), as the climb begins
		kKitEmpty,      // the frame's kit with no pieces: they are on the player
		kFrameGone,     // the frame let go of: worn, it is no spawn
		kGearIn,        // the frame item too
		kLeaving,       // status: climbing out
		kGearOut,       // the pieces are the frame's again
		kOut,           // status: out of it, the frame parked where it stands
		kFrameAgain,    // the frame shared again
		kKitAgain,      // and its kit
	};

	struct Step
	{
		Ms   at;  // after the welcome
		Tell tell;
	};

	inline constexpr Ms STATUS_AFTER{ 150 };  // the gear with the pieces, then the status
	inline constexpr Ms CLIMB_IN{ 8600 };   // from the first status that says so to being in it
	inline constexpr Ms CLIMB_OUT{ 3450 };  // from the exit's begin to the first status that says out

	inline Ms InAt(const Plan& a_plan)
	{
		return std::chrono::seconds(a_plan.in);
	}
	inline Ms OutAt(const Plan& a_plan)
	{
		return InAt(a_plan) + CLIMB_IN + std::chrono::seconds(a_plan.stay);
	}

	inline std::vector<Step> Script(const Plan& a_plan)
	{
		const auto        in = InAt(a_plan);
		const auto        out = OutAt(a_plan);
		std::vector<Step> steps{ { Ms{ 0 }, Tell::kGear } };
		steps.insert(steps.end(), {
									  { in, Tell::kGearEntering },
									  { in + STATUS_AFTER, Tell::kIn },
									  { in + Ms{ 8450 }, Tell::kKitEmpty },
									  { in + Ms{ 8580 }, Tell::kFrameGone },
									  { in + Ms{ 9150 }, Tell::kGearIn },
									  { out, Tell::kLeaving },
									  { out + Ms{ 500 }, Tell::kGearOut },
									  { out + CLIMB_OUT, Tell::kOut },
									  { out + Ms{ 3650 }, Tell::kFrameAgain },
									  { out + Ms{ 4100 }, Tell::kKitAgain },
								  });
		// A stay of a second has the gear told in the frame land after the climb out begins: a real game's check would too.
		std::ranges::stable_sort(steps, {}, &Step::at);
		return steps;
	}

	// The items worn at a step that tells gear, sorted as a game sends them. a_kit: the frame's.
	inline std::vector<std::uint32_t> Items(const Gear& a_gear, const std::vector<Protocol::LentItem>& a_kit, Tell a_tell)
	{
		std::vector<std::uint32_t> items{ VAULT_SUIT, PIP_BOY };
		if (a_gear.gun) {
			items.push_back(a_gear.gun);
		}
		if (a_gear.grenade && a_tell != Tell::kGear) {
			items.push_back(a_gear.grenade);
		}
		if (a_tell == Tell::kGearEntering || a_tell == Tell::kGearIn) {
			for (const auto& item : a_kit) {
				if (!item.core) {
					items.push_back(item.base);
				}
			}
		}
		if (a_tell == Tell::kGearIn) {
			items.push_back(FRAME_ITEM);
		}
		std::ranges::sort(items);
		return items;
	}

	// The frame's kit while its pieces are on the player: the core alone stays in it.
	inline std::vector<Protocol::LentItem> CoreOnly(std::vector<Protocol::LentItem> a_kit)
	{
		std::erase_if(a_kit, [](const auto& a_item) { return !a_item.core; });
		return a_kit;
	}

	// ---- Where it is ----------------------------------------------------------------------------------------------

	// The entry point is this far behind the frame, facing as the frame does (the furniture marker's, from the logs).
	inline constexpr float ENTRY = 76.0f;
	inline constexpr float STAND_OFF = 300.0f;  // where it stands before, behind the frame too
	inline constexpr float WALK = 150.0f;       // units a second

	struct Place
	{
		float behind = 0.0f;  // units behind the frame
		bool  walking = false;
	};

	// The walk up ends as the climb begins. In: at the entry point while the frame opens, then in it. Out: back again.
	inline Place Where(const Plan& a_plan, Ms a_at)
	{
		const auto seconds = [](Ms a_ms) { return std::chrono::duration<float>(a_ms).count(); };
		const auto in = InAt(a_plan);
		const auto out = OutAt(a_plan);
		if (a_at < in) {
			const float left = seconds(in - a_at) * WALK;
			return left < STAND_OFF - ENTRY ? Place{ ENTRY + left, true } : Place{ STAND_OFF, false };
		}
		if (a_at < out) {
			return { ENTRY * (1.0f - std::clamp((seconds(a_at - in) - 3.4f) / 2.1f, 0.0f, 1.0f)), false };
		}
		return { ENTRY * std::clamp((seconds(a_at - out) - 1.0f) / 2.0f, 0.0f, 1.0f), false };
	}

	// Whether the frame stands shared at that time: its state goes once a second then (FrameShare::STATE_INTERVAL).
	inline bool Shared(const Plan& a_plan, Ms a_at)
	{
		return a_at < InAt(a_plan) + Ms{ 8580 } || a_at >= OutAt(a_plan) + Ms{ 3650 };
	}
}
