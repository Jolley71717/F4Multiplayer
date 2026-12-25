#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <string_view>

// Everything of the game's the plugin names by Address Library ID, and which part of the plugin needs it. EngineCheck.h
// reads this on a game version other than the tested one, before any hook goes in.
//
// - TABLE (EngineIds.inl) has a row per ID the DLL uses, the plugin's own, CommonLibF4's and the vtables and types. It is
//   written by a test (docs/HOOKS.md, "Other game versions"), and a test fails while an ID in src/ has no row.
// - WITNESSES (EngineIds.inl) are places in the game's code that refer to a global. The code of a function can be compared
//   with 1.11.240's, a global's address can't, so the game's own references say whether an ID still means that global.
// - FEATURES names the parts that can be left out on their own, by the source files their IDs are in. An ID in any other
//   file is the core's, which the mod does not run without.
namespace EngineIds
{
	enum class Kind : std::uint8_t
	{
		kFunction,
		kData,
		kVtable,
		kType,  // a type descriptor (fallout_cast)
	};

	// Parts whose whole use of the game stands behind one Install, which EngineCheck::On gates. A part whose IDs other code
	// uses too, or which does without its hook only half way, is not one of these.
	enum class Feature : std::uint8_t
	{
		kCore,
		kCreationsReply,
		kEffectTasks,
		kExitInventory,
		kConsoleQueue,
		kPlacePick,
		kBoneStrengths,
		kCellEffects,
		kLoadStart,
		kItemRolls,
		kExitMusic,
		kExitTexture,
		kHavokGuard,
		kFormTypeGuard,
		kInertShots,
		kSyncAnimMark,
		kEngineTrace,
		kCount,
	};

	struct Part
	{
		Feature                         feature;
		std::string_view                name;     // as its log lines begin
		std::string_view                without;  // what a player has without it, for the log
		std::array<std::string_view, 3> files;    // under src/, a folder when it ends in /
	};

	inline constexpr std::array PARTS{
		Part{ Feature::kCreationsReply, "CreationsReply", "the Creations menu can crash as it does without the mod", { "game/CreationsReply.cpp" } },
		Part{ Feature::kEffectTasks, "EffectTasks", "a hit effect freed before its turn can crash the game", { "game/EffectTasks.cpp", "game/EffectTask.h" } },
		Part{ Feature::kExitInventory, "ExitInventory", "quitting from workshop mode can crash as it does without the mod", { "game/ExitInventory.cpp", "game/ExitInventory.h" } },
		Part{ Feature::kConsoleQueue, "ConsoleQueue", "our console commands do not wait for the game's own to end", { "game/ConsoleQueue.cpp", "game/ConsoleHold.h" } },
		Part{ Feature::kPlacePick, "PlacePick", "a friend's quest whose marker is not loaded here may pick another marker", { "game/PlacePick.cpp", "game/PlacePickRules.h" } },
		Part{ Feature::kBoneStrengths, "BoneStrengths", "two NPCs made at once can crash as they do without the mod", { "game/BoneStrengths.cpp", "game/BoneStrengths.h" } },
		Part{ Feature::kCellEffects, "CellEffects", "an effect in a cell that is not loaded can crash as it does without the mod", { "game/CellEffects.cpp", "game/CellEffect.h" } },
		Part{ Feature::kLoadStart, "LoadStart", "a friend is told of a door's move as of any other", { "game/LoadStart.cpp" } },
		Part{ Feature::kItemRolls, "ItemRollHook", "every game rolls its own leveled items", { "game/ItemRollHook.cpp", "game/ItemRoll.h" } },
		Part{ Feature::kExitMusic, "ExitMusic", "the game can crash as it quits, as it does without the mod", { "game/ExitMusic.cpp" } },
		Part{ Feature::kExitTexture, "ExitTexture", "the game can crash as it quits, as it does without the mod", { "game/ExitTexture.cpp" } },
		Part{ Feature::kHavokGuard, "HavokGuard", "the game's own endless loop in its physics can still happen", { "game/HavokGuard.cpp", "game/HavokNan.h" } },
		Part{ Feature::kFormTypeGuard, "FormTypeGuard", "the game's rare crash while an area loads can still happen", { "game/FormTypeGuard.cpp", "game/FormTypeLookup.h" } },
		Part{ Feature::kInertShots, "InertShots", "friends' missiles and shells are not shown in flight", { "game/InertShots.cpp", "game/InertShot.h", "game/InertImpact.h" } },
		Part{ Feature::kSyncAnimMark, "SyncAnimMark", "a new actor can start marked as in a synced animation", { "game/SyncAnimMark.cpp" } },
		Part{ Feature::kEngineTrace, "EngineTrace", "the engine trace is not available", { "trace/" } },
	};

	constexpr const Part* PartOf(Feature a_feature)
	{
		const auto it = std::ranges::find(PARTS, a_feature, &Part::feature);
		return it == PARTS.end() ? nullptr : &*it;
	}

	constexpr std::uint32_t Bit(Feature a_feature) { return 1u << static_cast<std::uint32_t>(a_feature); }
	static_assert(static_cast<std::uint32_t>(Feature::kCount) <= 32);

	// Whose IDs a source file under src/ holds.
	constexpr Feature FeatureOf(std::string_view a_file)
	{
		for (const auto& part : PARTS) {
			for (const auto file : part.files) {
				if (!file.empty() && (file.ends_with('/') ? a_file.starts_with(file) : a_file == file)) {
					return part.feature;
				}
			}
		}
		return Feature::kCore;
	}

	struct Row
	{
		std::uint32_t id;
		Kind          kind;
		std::uint32_t length;    // to the next address in 1.11.240's Address Library
		std::uint64_t print;     // a function's CodePrint, a vtable's or type's name (EngineCheck::TypePrint), 0 when not compared
		std::uint32_t features;  // Bit of each part that uses it
	};

	struct Witness
	{
		std::uint32_t               id;        // the global
		std::uint32_t               function;  // a function that refers to it, whose own ID is the same in every family but old-gen
		std::uint32_t               at;        // its 4-byte rip-relative displacement, from the function's start
		std::uint8_t                after;     // bytes of the instruction after the displacement
		std::array<std::uint8_t, 2> before;    // the two bytes before it, which must still be there
	};

	// Functions a part only hooks a call in. Their code may differ, as the call itself is looked for (HookChain::Site).
	// A function of a part's that is not here turns the part off when its code differs.
	inline constexpr std::array<std::uint32_t, 1> CALLERS{
		2228917,  // Main::OnIdle, ConsoleQueue's walk
	};

	// An ID whose number is not the Anniversary's in another family. 0 is a number nobody knows, so the witnesses alone
	// must find it. Old-gen's (1.10.163) numbers all differ, so supporting it would fill that column for every row.
	struct FamilyId
	{
		std::uint32_t anniversary;
		std::uint32_t nextGen;
		std::uint32_t oldGen = 0;
	};

	// Stage 2 fills this for next-gen.
	inline constexpr std::array<FamilyId, 0> FAMILY_IDS{};

#include "EngineIds.inl"
}
