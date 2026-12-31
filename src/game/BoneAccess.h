#pragma once

#include "game/ArmReach.h"

// The engine's transforms as ArmReach has them, for what is laid over an animation (ArmPose.cpp, CrawlPose.cpp).
namespace BoneAccess
{
	inline ArmReach::Bone BoneOf(const RE::NiTransform& a_from)
	{
		ArmReach::Bone out;
		for (std::size_t i = 0; i < 3; ++i) {
			const auto& row = a_from.rotate.entry[i];
			out.turn.row[i] = { row.x, row.y, row.z };
		}
		out.place = { a_from.translate.x, a_from.translate.y, a_from.translate.z };
		out.scale = a_from.scale;
		return out;
	}

	inline void SetTurn(RE::NiTransform& a_to, const ArmReach::Turn& a_turn)
	{
		for (std::size_t i = 0; i < 3; ++i) {
			auto& row = a_to.rotate.entry[i];
			row.x = a_turn.row[i].x;
			row.y = a_turn.row[i].y;
			row.z = a_turn.row[i].z;
		}
	}

	// Where a_name stands in the skeleton's flattened tree; negative: not in it.
	inline std::int32_t IndexOf(RE::BSFlattenedBoneTree* a_tree, const RE::BSFixedString& a_name)
	{
		static REL::Relocation<std::int32_t (*)(RE::BSFlattenedBoneTree*, const RE::BSFixedString&)> indexOf{ REL::ID(2270069) };  // +16C69F0
		return indexOf(a_tree, a_name);
	}
}
