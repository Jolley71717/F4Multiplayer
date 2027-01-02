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
		kPatrolSleep,
		kExitAnimation,
		kPickPast,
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
		Part{ Feature::kExitAnimation, "ExitAnimation", "the game can crash as it closes, as it does without the mod", { "game/ExitAnimation.cpp" } },
		Part{ Feature::kHavokGuard, "HavokGuard", "the game's own endless loops in its physics and its animations can still happen", { "game/HavokGuard.cpp", "game/HavokNan.h", "game/ClipSync.h" } },
		Part{ Feature::kFormTypeGuard, "FormTypeGuard", "the game's rare crash while an area loads can still happen", { "game/FormTypeGuard.cpp", "game/FormTypeLookup.h" } },
		Part{ Feature::kInertShots, "InertShots", "friends' missiles and shells are not shown in flight", { "game/InertShots.cpp", "game/InertShot.h", "game/InertImpact.h" } },
		Part{ Feature::kPatrolSleep, "PatrolSleep", "sleeping with a slowed clock can crash as it does without the mod", { "game/PatrolSleep.cpp", "game/PatrolSleep.h" } },
		Part{ Feature::kSyncAnimMark, "SyncAnimMark", "a new actor can start marked as in a synced animation", { "game/SyncAnimMark.cpp" } },
		Part{ Feature::kPickPast, "PickPast", "a friend in front of a container or an item is in the way of the use button", { "game/PickPastHook.cpp", "game/PickPast.h" } },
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
	inline constexpr std::array<std::uint32_t, 2> CALLERS{
		2228917,  // Main::OnIdle, ConsoleQueue's walk
		2233116,  // the player's update, the crosshair's picker (PickPast)
	};

	// Vtables whose other length in an older version was looked at. A vtable has no other check of its entries' order, and one
	// entry added before a hooked slot would put the hook on another function, so any other vtable of another length is wrong.
	inline constexpr std::array<std::uint32_t, 2> LONGER_VTABLES{
		481406,  // PauseMenu: 1.11.240 has an entry more, at slot 23; the hooks are on 0 and 4 (UiMainMenuEntry)
		643428,  // MainMenu: the same
	};

	// A function of the core's whose code in an older version was read and found to do for the plugin what 1.11.240's does.
	// By its fingerprint there, so another change to the same function is not let through with it.
	struct KnownCode
	{
		std::uint32_t id;
		std::uint64_t print;
	};
	inline constexpr std::array KNOWN_CODE{
		KnownCode{ 2275476, 0x5201D566EA8607EB },  // AddToBatch, 1.11.191: a request's fields from its link on are 8 bytes lower (TextureWait reads the link's place here)
		KnownCode{ 2275477, 0x25A552618CA2ED1A },  // SubmitBatch, 1.11.191: the streamer's own fields are elsewhere, which only the game reads
		// WorkshopMenu's constructor and what follows it, up to 1.11.169: the movie is loaded with one scale mode, which later
		// versions pick by the screen's shape (62 bytes more at +1FE). The menu's fields and every call after it are the same.
		KnownCode{ 2224973, 0x4BB5100579B8EB1B },
		// The console command by its number (+5BA080), up to 1.11.191: the list has one command fewer, and its length is a number
		// in this code, which CommonLibF4 reads from here (SCRIPT_FUNCTION). Every other instruction is the same.
		KnownCode{ 2204350, 0xBBDBDADA24BEDDEE },
	};

	// A hook's place that such a change moved to a piece of its function that HookChain::Site doesn't search. Taken only when the
	// call there leads to the function expected.
	struct MovedPlace
	{
		std::uint32_t id;
		std::uint32_t offset;  // 1.11.240's
		std::uint32_t there;
	};
	inline constexpr std::array MOVED_PLACES{
		MovedPlace{ 2224973, 0x2E54, 0x2E14 },  // up to 1.11.169: workshop mode's Supply Line asks for Local Leader
	};
	constexpr std::uint32_t MovedTo(std::uint64_t a_id, std::size_t a_offset)
	{
		for (const auto& one : MOVED_PLACES) {
			if (one.id == a_id && one.offset == a_offset) {
				return one.there;
			}
		}
		return 0;
	}

	// An ID whose number is not the Anniversary's in another family. 0 is a number nobody knows, so the witnesses alone
	// must find it. Old-gen's (1.10.163) numbers all differ, so supporting it would fill that column for every row.
	struct FamilyId
	{
		std::uint32_t anniversary;
		std::uint32_t nextGen;
		std::uint32_t oldGen = 0;
	};

	// Next-gen's functions keep the Anniversary's numbers but for these few, most of its global data and types do not. Each
	// number was found by its neighbours in 1.10.980's and 1.10.984's Address Library files (the same distances in the
	// same order), or by its class for a vtable or type, or is the one CommonLibF4 states for that family, and EngineCheck
	// takes none on trust.
	inline constexpr std::array FAMILY_IDS{
		FamilyId{ 4471522, 2193197 },
		FamilyId{ 4471693, 2189084 },
		FamilyId{ 4477212, 2194967 },
		FamilyId{ 4484191, 2228908 },
		// SetCurrentScene (+C5C390): between 2229645 and 2229647 in every file, and 48 bytes longer in next-gen.
		FamilyId{ 4484329, 2229646 },
		FamilyId{ 4491359, 2268339 },
		FamilyId{ 4494126, 2285936 },
		FamilyId{ 4494254, 2287430 },
		FamilyId{ 4796064, 2688800 },
		FamilyId{ 4796065, 2688801 },
		FamilyId{ 4796078, 2688814 },
		FamilyId{ 4796135, 2688883 },
		FamilyId{ 4796160, 2688869 },
		FamilyId{ 4796297, 2689007 },
		FamilyId{ 4796298, 0 },
		FamilyId{ 4796306, 0 },
		FamilyId{ 4796312, 2689026 },
		FamilyId{ 4796314, 2689028 },
		FamilyId{ 4796372, 2689086 },
		FamilyId{ 4796373, 2689087 },
		FamilyId{ 4796374, 2689088 },
		FamilyId{ 4796375, 2689089 },
		FamilyId{ 4796377, 2689091 },
		FamilyId{ 4796378, 2689092 },
		FamilyId{ 4796381, 2689095 },
		FamilyId{ 4796420, 2689134 },
		FamilyId{ 4796421, 2689135 },
		FamilyId{ 4796464, 2689177 },
		FamilyId{ 4796465, 2689178 },
		FamilyId{ 4796466, 2689179 },
		FamilyId{ 4796476, 2689189 },
		FamilyId{ 4796477, 2689190 },
		FamilyId{ 4796566, 2689279 },
		FamilyId{ 4796586, 2689299 },
		FamilyId{ 4796889, 2689600 },
		FamilyId{ 4797146, 2689855 },
		FamilyId{ 4797147, 2689856 },
		FamilyId{ 4797148, 2689857 },
		FamilyId{ 4797162, 2689872 },
		FamilyId{ 4797163, 2689873 },
		FamilyId{ 4797181, 2689891 },
		FamilyId{ 4797192, 2689902 },
		FamilyId{ 4797212, 2689924 },
		FamilyId{ 4797235, 2689947 },
		FamilyId{ 4797239, 2689951 },
		FamilyId{ 4797240, 2689952 },
		FamilyId{ 4797241, 2689953 },
		FamilyId{ 4797248, 2689960 },
		FamilyId{ 4797252, 2689964 },
		FamilyId{ 4797256, 2689968 },
		FamilyId{ 4797293, 2690005 },
		FamilyId{ 4797310, 2690022 },
		FamilyId{ 4797312, 2690024 },
		FamilyId{ 4797360, 2690072 },
		FamilyId{ 4797403, 0 },
		FamilyId{ 4797437, 2690148 },
		FamilyId{ 4797590, 2690301 },
		FamilyId{ 4797733, 2690444 },
		FamilyId{ 4797738, 2690449 },
		FamilyId{ 4798032, 2690743 },
		FamilyId{ 4798157, 2690868 },
		FamilyId{ 4798212, 2690919 },
		FamilyId{ 4798238, 2690945 },
		FamilyId{ 4798240, 2690947 },
		FamilyId{ 4798242, 2690949 },
		FamilyId{ 4798244, 2690951 },
		FamilyId{ 4798246, 2690953 },
		FamilyId{ 4798248, 2690955 },
		FamilyId{ 4798287, 2690994 },
		FamilyId{ 4798289, 2690996 },
		FamilyId{ 4799238, 2691945 },
		FamilyId{ 4799306, 2692013 },
		FamilyId{ 4799307, 2692014 },
		FamilyId{ 4799854, 2692562 },
		FamilyId{ 4800802, 2693510 },
		FamilyId{ 4804507, 2697132 },
		FamilyId{ 4807767, 2694300 },
		FamilyId{ 4818455, 2725673 },
		// BGSPlayerMusicChanger's vtable (+24A37C0): it and its second one (24 and 16 bytes) follow 458491 in every file.
		FamilyId{ 4824099, 2731040 },
		FamilyId{ 4826539, 267421 },
		FamilyId{ 4826540, 925390 },
		FamilyId{ 4826541, 752 },
		FamilyId{ 4826542, 659755 },
		FamilyId{ 4826543, 393346 },
		FamilyId{ 4839494, 2764237 },
		FamilyId{ 4839510, 2764253 },
		FamilyId{ 4839804, 2764501 },
		FamilyId{ 4847088, 2771807 },
		FamilyId{ 4847132, 2771851 },
		FamilyId{ 4847860, 2772543 },
		FamilyId{ 4848150, 2772785 },
	};

#include "EngineIds.inl"
}
