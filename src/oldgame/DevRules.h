#pragma once

#include "game/PadPlan.h"

#include <chrono>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

// TEST BUILD ONLY, never merged: the two commands old Fallout 4's dev channel has beside the pad's own (oldgame/Dev.cpp).
// Pure, so the tests include it.
namespace OldGame::DevRules
{
	// ---- around [radius] ----

	inline constexpr float            AROUND_RADIUS = 5000.0f;
	inline constexpr std::string_view AROUND_USAGE = "usage: around [radius]";

	inline std::variant<float, std::string> ParseAround(std::string_view a_args)
	{
		const auto words = PadPlan::Words(a_args);
		if (words.empty()) {
			return AROUND_RADIUS;
		}
		const auto radius = PadPlan::Number(words[0]);
		if (words.size() > 1 || !radius || !(*radius > 0.0f)) {
			return "error: " + std::string{ AROUND_USAGE };
		}
		return *radius;
	}

	// Where something is, as seen by our player: the way to it, and how far to turn for it (+ to the right).
	struct Bearing
	{
		float distance = 0.0f;
		float bearing = 0.0f;
		float off = 0.0f;
	};

	inline Bearing Look(float a_dx, float a_dy, float a_dz, float a_yawDegrees)
	{
		const float bearing = PadPlan::Bearing(a_dx, a_dy);
		return { std::hypot(a_dx, a_dy, a_dz), bearing, PadPlan::AngleDiff(bearing, a_yawDegrees) };
	}

	// ---- aimat ----

	inline constexpr float            CHEST = 60.0f;  // what is aimed at, above the target's feet
	inline constexpr auto             AIM_FOR = std::chrono::milliseconds(3000);
	inline constexpr std::string_view AIM_USAGE =
		"usage: aimat <refHex | nearest> [ms] [height above its feet] [fire] | aimat stop | aimat";

	struct AimCommand
	{
		enum class Kind : std::uint8_t
		{
			kStatus,
			kStop,
			kRef,
			kNearest,  // the nearest living one that is hostile
		};
		Kind                      kind = Kind::kStatus;
		std::uint32_t             ref = 0;
		std::chrono::milliseconds hold = AIM_FOR;
		float                     height = CHEST;
		bool                      fire = false;  // the right trigger too, while on it
	};

	inline std::variant<AimCommand, std::string> ParseAim(std::string_view a_args)
	{
		auto       words = PadPlan::Words(a_args);
		const auto error = [](std::string_view a_what) { return std::format("error: {}; {}", a_what, AIM_USAGE); };
		AimCommand command;
		if (words.empty()) {
			return command;
		}
		if (words[0] == "stop") {
			if (words.size() != 1) {
				return error("too many words");
			}
			command.kind = AimCommand::Kind::kStop;
			return command;
		}
		if (words[0] == "nearest") {
			command.kind = AimCommand::Kind::kNearest;
		} else if (const auto id = PadPlan::FormId(words[0])) {
			command.kind = AimCommand::Kind::kRef;
			command.ref = *id;
		} else {
			return error("a target is a reference or nearest");
		}
		if (words.size() > 1 && words.back() == "fire") {
			command.fire = true;
			words.pop_back();
		}
		if (words.size() > 3) {
			return error("too many words");
		}
		if (words.size() > 1) {
			const auto hold = PadPlan::Millis(words[1]);
			if (!hold) {
				return error("the time is milliseconds, 0 to 600000");
			}
			command.hold = *hold;
		}
		if (words.size() > 2) {
			const auto height = PadPlan::Number(words[2]);
			if (!height) {
				return error("the height is a number");
			}
			command.height = *height;
		}
		return command;
	}
}
