#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <vector>

// The pure part of the dev graph probe (GraphProbe.h, `legsprobe`): which graph variables it reads each frame and when a
// read is a row, how a field is kept in a CSV row, and which variables one watched graph has and another lacks.
namespace GraphProbeRules
{
	enum class VarType : std::uint8_t
	{
		kFloat,
		kInt,
		kBool,
	};

	struct Var
	{
		std::string_view name;
		VarType          type;
		float            step = 0.0f;  // a float's change under this is no row
	};

	// The human race graph's locomotion and sync variables (Actors\Character\Behaviors: RaiderRootBehavior, MTBehavior,
	// WeaponBehavior), and the ones the engine names that it lacks (iSyncForwardState and the other iSync names in the game's
	// executable), so the probe shows what the player's graph has and a stand-in's does not, and what changes on each.
	inline constexpr std::array VARS{
		Var{ "Direction", VarType::kFloat, 0.01f },
		Var{ "Speed", VarType::kFloat, 5.0f },
		Var{ "SpeedSmoothed", VarType::kFloat, 10.0f },
		Var{ "DirectionSmoothed", VarType::kFloat, 0.02f },
		Var{ "TurnDelta", VarType::kFloat, 0.05f },
		Var{ "iSyncDirection", VarType::kInt },
		Var{ "iSyncForwardState", VarType::kInt },
		Var{ "iSyncForwardBackward", VarType::kInt },
		Var{ "iSyncIdleLocomotion", VarType::kInt },
		Var{ "iLocomotionSpeedState", VarType::kInt },
		Var{ "iSyncTurnState", VarType::kInt },
		Var{ "iSyncReadyAlertRelaxed", VarType::kInt },
		Var{ "iSyncSneakWalkRun", VarType::kInt },
		Var{ "iSyncSprintState", VarType::kInt },
		Var{ "iSyncSightedState", VarType::kInt },
		Var{ "iSyncGunDown", VarType::kInt },
		Var{ "iSyncJumpState", VarType::kInt },
		Var{ "iSyncShuffleState", VarType::kInt },
		Var{ "iSyncStrafeState", VarType::kInt },
		Var{ "iSyncBlendDirection", VarType::kInt },
		Var{ "iSyncFreezeDirection", VarType::kInt },
		Var{ "iSyncWeaponDrawState", VarType::kInt },
		Var{ "iIsInSneak", VarType::kInt },
		Var{ "iState", VarType::kInt },
		Var{ "iRifleDrawnStateID", VarType::kInt },
		Var{ "iIsPlayer", VarType::kInt },
		Var{ "iAttackState", VarType::kInt },
		Var{ "iControlsIdleSync", VarType::kInt },
		Var{ "bSyncDirection", VarType::kBool },
		Var{ "bAnimationDriven", VarType::kBool },
		Var{ "bGraphDriven", VarType::kBool },
		Var{ "bGraphDrivenRotation", VarType::kBool },
		Var{ "bFreezeSpeedUpdate", VarType::kBool },
		Var{ "bFreezeDirectionUpdate", VarType::kBool },
		Var{ "bFreezeRotationUpdate", VarType::kBool },
		Var{ "bManualGraphChange", VarType::kBool },
		Var{ "bAllowRotation", VarType::kBool },
		Var{ "bForceIdleStop", VarType::kBool },
		Var{ "bDoNotInterrupt", VarType::kBool },
		Var{ "bInJumpState", VarType::kBool },
		Var{ "bEquipOk", VarType::kBool },
		Var{ "bIsInMT", VarType::kBool },
		Var{ "bAimActive", VarType::kBool },
		Var{ "IsPlayer", VarType::kBool },
		Var{ "IsNPC", VarType::kBool },
		Var{ "IsFirstPerson", VarType::kBool },
		Var{ "IsSprinting", VarType::kBool },
		Var{ "IsSneaking", VarType::kBool },
		Var{ "isMirrored", VarType::kBool },
	};

	// A variable's type by the graph's naming: b a bool, i an int, anything else a float (a name given on the command line).
	[[nodiscard]] constexpr VarType TypeOf(std::string_view a_name)
	{
		if (a_name.size() > 1 && a_name[0] == 'b' && a_name[1] >= 'A' && a_name[1] <= 'Z') {
			return VarType::kBool;
		}
		if (a_name.size() > 1 && a_name[0] == 'i' && a_name[1] >= 'A' && a_name[1] <= 'Z') {
			return VarType::kInt;
		}
		return VarType::kFloat;
	}

	// Whether a frame's read of a variable is a row: the first read (a_had: read before), the graph gaining or losing it, an
	// int or bool that changed, a float that moved a_step or more (or became or stopped being a number).
	[[nodiscard]] inline bool Changed(bool a_first, bool a_had, bool a_has, float a_before, float a_now, VarType a_type, float a_step)
	{
		if (a_first || a_had != a_has) {
			return true;
		}
		if (!a_has) {
			return false;
		}
		if (a_type != VarType::kFloat) {
			return a_before != a_now;
		}
		if (std::isfinite(a_before) != std::isfinite(a_now)) {
			return true;
		}
		return std::isfinite(a_now) && std::abs(a_now - a_before) >= a_step;
	}

	// How a read value is written: an int or bool as a whole number, a float to four places; "-" for a variable it lacks.
	[[nodiscard]] inline std::string ValueText(bool a_has, float a_value, VarType a_type)
	{
		if (!a_has) {
			return "-";
		}
		if (a_type == VarType::kFloat) {
			return std::format("{:.4f}", a_value);
		}
		return std::format("{}", static_cast<std::int64_t>(a_value));
	}

	// a_text in a_out (a fixed buffer, always ended by a NUL, cut to fit), a comma made ';' and a line break or other control
	// character ' ', so a CSV row stays one row of its fields.
	template <std::size_t N>
	void CopyField(char (&a_out)[N], std::string_view a_text)
	{
		static_assert(N > 0);
		std::size_t i = 0;
		for (; i < a_text.size() && i + 1 < N; ++i) {
			const char c = a_text[i];
			a_out[i] = c == ',' ? ';' : (static_cast<unsigned char>(c) < 0x20 ? ' ' : c);
		}
		a_out[i] = '\0';
	}

	// The variables (by index) whose presence is not the same in every graph: a_has[graph][variable].
	[[nodiscard]] inline std::vector<std::size_t> Differs(const std::vector<std::vector<bool>>& a_has)
	{
		std::vector<std::size_t> out;
		if (a_has.size() < 2) {
			return out;
		}
		std::size_t count = a_has.front().size();
		for (const auto& graph : a_has) {
			count = graph.size() < count ? graph.size() : count;
		}
		for (std::size_t v = 0; v < count; ++v) {
			for (const auto& graph : a_has) {
				if (graph[v] != a_has.front()[v]) {
					out.push_back(v);
					break;
				}
			}
		}
		return out;
	}
}
