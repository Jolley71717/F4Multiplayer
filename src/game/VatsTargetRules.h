#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "game/TextureFlush.h"

// VATS never picks a friend's stand-in (bVatsSkipsFriends), nor a friend's companion (bVatsSkipsFriendsCompanions);
// both your own settings, not the host's. Kept free of the game so it can be tested; game/VatsTargets.cpp patches the
// engine.
//
// How VATS picks its targets (1.11.240, read from Fallout4.exe with the game folder's Fallout4.pdb): every actor it can
// list, highlight or lock onto is first asked of one function, +B16220 (ID 2224729; called IsValidTarget here), with a
// pointer to the actor's handle and whether its 3D must be drawn. It says no for a child (TESObjectREFR::IsChild), the
// player's teammates (Actor flag 0x4000000 at +2D0, what GetPlayerTeammate reads: why a companion is never in VATS), a
// ghost, an actor with no high AI process or fading, a dead one, one whose 3D is hidden, and one with a refraction
// (a Stealth Boy). Four calls reach it, all in the VATS menu's code:
//   - the gather of potential targets (+B164B0, ID 2224731, the call at +0x18F): each high actor, by the process lists'
//     handles; a yes puts it in the potential target list (+328FE00) within fVATSMaxEngageDistance, which the menu
//     highlights and picks its first target from (the nearest first);
//   - the reference's check (+B16380, ID 2224730, +0x69), which the menu's other paths ask of a reference they have
//     (its update, its highlights, the gather of projectiles such as mines): an actor's goes to the function;
//   - the menu button's check that anything at all can be targeted (VATSMenu::HandleMenuButton, ID 2224716, +0xCB):
//     with nothing, VATS does not open and the game plays its "no target" sound;
//   - and the same check where an empty potential target list is filled again (+B15DC0, ID 2224725, +0x58): with
//     nothing to target it plays UIVATSNoTarget instead.
// Nothing else calls it (each call to it in the game, by an E8/E9 or any rel32, was looked for).
//
// The engine-honoured ways around were looked at and none fits. Teammate (the flag above) also makes the stand-in
// part of the player's team for the AI, perks and quest conditions (Lone Wanderer, GetPlayerTeammateCount). A ghost
// (ExtraGhost) cannot be hit at all, so friendly fire would stop. The VATSRestrictedTarget keyword (a default object,
// "a VATS target that will only display a full body highlight and cannot be attacked", what shows sVATSFollowerTarget)
// leaves the actor in the list, and nearest first, so the players at the back still lock onto the friend in front.
// TESForm::SetVATSTargetOverride (form flag 0x4000000 at +10, the console's SetVATSTarget) is read for destructible
// objects only (TESObjectREFR::GetVATStarget). So each of the four calls goes through VatsTargets::IsValidTarget, which
// says no for a friend's stand-in (Puppets::IsPuppet: not a mirrored NPC, which stays a target) and asks the engine
// for anyone else. Shooting a friend without VATS is untouched (friendly fire is the host's bFriendlyFire).
//
// A friend's companion is a teammate in its owner's game only: in ours it is an NPC like any other (the friend's game
// runs it and ours mirrors it), so the engine's teammate rule that keeps our own companion out of VATS listed theirs,
// and nearest first, Dogmeat at a friend's heel was the first target. Who is another player's companion is the
// server's word (Companions::FollowsFriend, protocol 65: what each game's Followers aliases hold, Companion and
// DogmeatCompanion, and the companions a quest keeps, Curie at the lab), so every companion is covered alike: the human
// ones, Dogmeat, Codsworth and Ada (Automatron's placed robot). A robot built at a robot workbench is a reference its
// builder's game made at run time and is never in a friend's game (Spawns never shares a companion), so there is
// nothing of it here to leave out. One that is hostile to our player stays a target whatever the setting.
namespace VatsTargetRules
{
	// 1.11.240: the function each call is in (Address Library ID) and the call's offset in it.
	struct Site
	{
		std::uint64_t id = 0;
		std::uintptr_t offset = 0;
	};

	inline constexpr std::uint64_t IS_VALID_TARGET = 2224729;  // +B16220
	inline constexpr std::array<Site, 4> SITES{ {
		{ 2224731, 0x18F },  // the gather of potential targets (+B164B0): the call at +B1663F
		{ 2224730, 0x69 },   // the reference's check (+B16380): +B163E9
		{ 2224716, 0xCB },   // VATSMenu::HandleMenuButton (+B154F0): anything to target? +B155BB
		{ 2224725, 0x58 },   // the list's refill (+B15DC0): anything to target? +B15E18
	} };

	// The call sites, checked before any is patched: how many call a_target where 1.11.240 does. All or none are
	// patched: a VATS that leaves friends out of its list but locks onto one through another path would be worse.
	struct Sites
	{
		std::size_t calling = 0;
		std::size_t total = 0;

		[[nodiscard]] constexpr bool All() const { return total != 0 && calling == total; }
	};

	// a_bytes[i]: the five bytes at a_at[i].
	constexpr Sites Check(std::span<const std::array<std::uint8_t, 5>> a_bytes, std::span<const std::uintptr_t> a_at, std::uintptr_t a_target)
	{
		Sites sites;
		sites.total = a_at.size();
		if (a_bytes.size() != a_at.size()) {
			sites.total = 0;  // a caller's mistake: nothing is patched
			return sites;
		}
		for (std::size_t i = 0; i < a_at.size(); ++i) {
			if (TextureFlush::CallTarget(std::span<const std::uint8_t, 5>(a_bytes[i]), a_at[i]) == a_target) {
				++sites.calling;
			}
		}
		return sites;
	}

	enum class Verdict
	{
		kEngine,  // the engine decides, as it would alone
		kSkip,    // not a target: a friend's stand-in (bVatsSkipsFriends) or a friend's companion (bVatsSkipsFriendsCompanions)
	};

	// The two settings, each the player's own.
	struct Skips
	{
		bool friends = true;            // bVatsSkipsFriends
		bool friendsCompanions = true;  // bVatsSkipsFriendsCompanions
	};

	// The actor VATS asks about, as far as these rules go.
	struct Target
	{
		bool standIn = false;           // a friend's stand-in (Puppets::IsPuppet; not a mirrored NPC, whose owner's game runs it)
		bool friendsCompanion = false;  // another player's companion, as the server last said (Companions::FollowsFriend)
		bool hostile = false;           // hostile to our player
	};

	// A stand-in goes by bVatsSkipsFriends alone, as before there was a companion rule. A friend's companion is left out
	// with bVatsSkipsFriendsCompanions on unless it is hostile to us. Anyone else, our own companion among them (the
	// engine already leaves a teammate out), is the engine's call.
	constexpr Verdict Judge(const Skips& a_skips, const Target& a_target)
	{
		if (a_target.standIn) {
			return a_skips.friends ? Verdict::kSkip : Verdict::kEngine;
		}
		if (a_target.friendsCompanion && a_skips.friendsCompanions && !a_target.hostile) {
			return Verdict::kSkip;
		}
		return Verdict::kEngine;
	}

	// A friend's companion as the main thread last found it, for the hook to read on whichever thread VATS asks from: its
	// form ID and whether it was hostile to our player then.
	struct Companion
	{
		std::uint32_t id = 0;
		bool          hostile = false;
	};

	// How often the main thread looks again at which friends' companions there are and whether each is hostile.
	inline constexpr std::uint32_t COMPANION_LOOK_MS = 250;

	// The companion a_id among a_known (null: not a friend's companion).
	constexpr const Companion* Find(std::span<const Companion> a_known, std::uint32_t a_id)
	{
		if (a_id == 0) {
			return nullptr;
		}
		for (const auto& companion : a_known) {
			if (companion.id == a_id) {
				return &companion;
			}
		}
		return nullptr;
	}

	// What the dev command `vatstargets` reads (VatsTargets::DescribeTargets), 1.11.240. The potential target list
	// (+328FE00) is only the gather's scratch: each update of the open menu (+B1B910, ID 2224763) gathers into it, then
	// +B1BAE0 (ID 2224764) asks the reference's check of each entry (the hook), copies the ones it keeps into the menu's
	// own targets and frees the list (size 0); the menu's close frees it too (+B15BDA). So between two frames, where a dev
	// command runs, it is empty, VATS open or not. The targets VATS shows and cycles through are the menu's:
	// VATSMenu+E8 holds its VATSMenuPrivate::VatsMenuObj (0x15E0 bytes, made in the menu's constructor; the menu's
	// AdvanceMovie, +B15C70, ID 2224723, reads it at +0x16), and in that object:
	inline constexpr std::uint64_t MENU_UPDATE = 2224723;    // VATSMenu's AdvanceMovie: mov rbx,[rbx+E8h] at +0x16
	inline constexpr std::uint64_t MENU_REBUILD = 2224764;   // the menu's targets rebuilt from the potential list
	inline constexpr std::size_t   MENU_OBJECT = 0xE8;       // VATSMenu: its VatsMenuObj*
	inline constexpr std::size_t   MENU_TARGETS = 0x220;     // BSTArray<NiPointer<TESObjectREFR>>: data, capacity +8, size +10
	inline constexpr std::size_t   MENU_ORDER = 0x238;       // BSTArray of { std::uint32_t index into the targets, float }
	inline constexpr std::size_t   MENU_CURRENT = 0x1230;    // the current target: an index into the order (-1: none)
	inline constexpr std::uint32_t LISTED = 64;              // at most this many entries of a list are read

	// How many entries of a game list may be read: none without data or when its size is past its capacity (a list read
	// as it changes), else its size up to a_max.
	constexpr std::uint32_t Readable(bool a_data, std::uint32_t a_size, std::uint32_t a_capacity, std::uint32_t a_max)
	{
		if (!a_data || a_size > a_capacity) {
			return 0;
		}
		return a_size < a_max ? a_size : a_max;
	}

	// The target a_current (an index into the order) names: an index into the targets, or -1 for none (no current
	// target, or an index past either list).
	constexpr std::uint32_t CurrentTarget(std::uint32_t a_current, std::span<const std::uint32_t> a_order, std::uint32_t a_targets)
	{
		if (a_current >= a_order.size()) {
			return 0xFFFFFFFF;
		}
		const auto index = a_order[a_current];
		return index < a_targets ? index : 0xFFFFFFFF;
	}

	// An entry `vatstargets` lists: who it is to us.
	enum class Kind
	{
		kOther,
		kFriend,            // a friend's stand-in
		kFriendsCompanion,  // a friend's companion
	};

	struct Row
	{
		std::uint32_t id = 0;
		float         distance = 0.0f;
		Kind          kind = Kind::kOther;
		bool          current = false;  // VATS's current target
	};

	// One list as `vatstargets` prints it: "<a_name> <a_count>: id@distance(friend)(current) ...", or "<a_name> closed:"
	// with no count (VATS is not open, so the menu has no list). The rig's scripts read this.
	inline std::string ListText(std::string_view a_name, std::optional<std::uint32_t> a_count, std::span<const Row> a_rows)
	{
		std::string out = a_count ? std::format("{} {}:", a_name, *a_count) : std::format("{} closed:", a_name);
		for (const auto& row : a_rows) {
			const char* kind = row.kind == Kind::kFriend ? "(friend)" : row.kind == Kind::kFriendsCompanion ? "(friend's companion)" : "";
			out += std::format(" {:08X}@{:.0f}{}{}", row.id, row.distance, kind, row.current ? "(current)" : "");
		}
		return out;
	}

	// The friends' companions the hook knows, as `vatstargets` prints them (whatever VATS's lists hold).
	inline std::string CompanionsText(std::span<const Companion> a_known)
	{
		std::string out = std::format("friends' companions {}:", a_known.size());
		for (const auto& companion : a_known) {
			out += std::format(" {:08X}{}", companion.id, companion.hostile ? "(hostile)" : "");
		}
		return out;
	}
}
