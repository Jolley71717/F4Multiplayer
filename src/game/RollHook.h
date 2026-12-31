#pragma once

#include "Protocol.h"

#include <cstdint>
#include <optional>
#include <string>

namespace RE
{
	class Actor;
	class TESObjectREFR;
}

// One roll per leveled NPC for the session, made as the game builds the NPC (docs/SHARED-ROLLS.md; the pure part is
// SharedRoll.h).
//
// Two hooks in the engine's resolver of a leveled actor (TESActorBaseData's, 1.11.240 +309B10, ID 2192884), which every
// game runs once per reference, the first time it needs the NPC:
// - its call to IsLeveledCreatureResolved (+0xCB): the reference is about to be rolled. We decide what it is to be (the
//   session's roll of it, a friend's spawn's roll as we place our copy, or the session's deterministic pick) and hold it
//   for this thread, keyed to that resolver's call and the NPC it builds from (RollPairing.h);
// - TESNPC's TESActorBaseData::CopyFromTemplateForms (its vtable's slot 7), which the resolver calls with the 13 templates
//   it rolled: for the held roll's owner alone, they are made ours before the NPC is put together from them, and the same array is what the engine then
//   keeps on the reference (ExtraLeveledCreature), saves, and reports. A level that is its player's times a multiplier
//   is made the roll's after.
// Anything unexpected (bytes not as 1.11.240 has them, a template that is no NPC here, a fault reading the game's data)
// leaves the engine's own roll, said once in the log. Off with bSharedRolls = false.
namespace RollHook
{
	// At plugin load, after F4SE::Init: one 14-byte trampoline stub and one vtable slot.
	void Install();

	// kGameDataReady (on the game's loading thread, not the main one; before any session): the plugins' names, which key a
	// reference in every game whatever the load order.
	void OnDataReady();

	// Welcomed into a session (main thread): its id seeds every roll; a_rule is the host's sNpcLevel.
	void OnWelcome(std::uint64_t a_sessionId, Protocol::NpcLevelRule a_rule);
	// The host changed the rule as the session runs: for the NPCs rolled from now on (its level follows, kSessionWorld).
	void OnRule(Protocol::NpcLevelRule a_rule);

	// The session's NPC level and legendary chance multiplier (kSessionWorld): 0 = none for either (each game its own
	// player's level, its own difficulty's multiplier).
	void SetSessionWorld(const Protocol::SessionWorld& a_world);

	// Our game's difficulty (RE::DifficultyLevel, Protocol::NO_DIFFICULTY if it can't be read) and the legendary chance
	// multiplier it gives, in thousandths (0 if it can't be read): reported in our status (Party).
	struct Difficulty
	{
		std::uint8_t  level = Protocol::NO_DIFFICULTY;
		std::uint16_t legendaryMult = 0;
	};
	[[nodiscard]] Difficulty OwnDifficulty();

	// The session ended: back to the game's own rolls.
	void Clear();

	// A roll of a plugin's leveled NPC: the session's (a_session: from the server, it replaces any we had), or our own
	// game's report (kept only where the session has none yet). A spawn's is not kept (its copy is armed: Placement).
	void Learn(const Protocol::NpcIdentity& a_identity, bool a_session);

	// How many times a plugin's NPC died in the session, from the server (kRollLives): the next pick of it is its next
	// life's, and the roll we kept of it goes. True when that is news (a death we hadn't counted).
	bool SetLives(const Protocol::RollLife& a_life);

	// a_refId starts a new life without dying (Curie's new body at her quest's 300, one SharedRoll::RolledByGlobals): any
	// roll we kept of it goes, before the engine builds it again. Main thread.
	void Renew(std::uint32_t a_refId);

	// Main thread, once a frame: the session's rolls written on our references that have one of their own but are not
	// loaded, so the next time their cell loads they are the session's (Rolls::Apply's write; counted as prewritten).
	void Frame();

	// While one lives, a reference placed on this thread from a_identity.originalBase is built as a_identity's roll (our
	// copy of a friend's spawn, Spawns::PlaceCopy). Consumed() after the placement: whether the resolver took it.
	class Placement
	{
	public:
		explicit Placement(const Protocol::NpcIdentity* a_identity);
		~Placement();
		Placement(const Placement&) = delete;
		Placement& operator=(const Placement&) = delete;

		[[nodiscard]] bool Armed() const { return armed; }
		[[nodiscard]] bool Consumed() const;

	private:
		bool armed = false;
	};

	// Whether our game has the session's roll of a_refId as an entry (dev, tests of the game side).
	[[nodiscard]] bool Knows(std::uint32_t a_refId);

	// net status: rollHook= (hooked, off, unhooked) sessionRolls= rollsForced= rollsPlaced= rollsPicked= rollsMissed= ...
	[[nodiscard]] std::string Describe();

	// Dev: what the session's pick of a_ref would be now, as a line (without making it).
	[[nodiscard]] std::string DescribePick(RE::TESObjectREFR* a_ref);

	// For the leveled items' hooks (ItemRollHook): the session's id, whether the host's NPC level rule is `own`, and the
	// session's NPC level (0 until it has come); ItemRoll::RollLevel makes the level a roll is read at from the last two.
	struct ItemSession
	{
		std::uint64_t id = 0;
		bool          own = true;
		std::uint16_t level = 0;
	};
	[[nodiscard]] ItemSession ForItems();

	// A plugin's form by its plugin's name and its id there (SharedRoll::StableKey), the same in every game whatever the load
	// order: nothing for a runtime form or before the plugins' names are read (OnDataReady). Any thread.
	[[nodiscard]] std::optional<std::uint64_t> StableKeyOf(std::uint32_t a_formId);

	// The level a_ref's leveled lists are read at for the session's NPC level a_session: SharedRoll::ListLevel through the
	// zone the NPC picks read (its own, else its cell's from the cell's own data), no modifier. Nothing on a fault reading it.
	[[nodiscard]] std::optional<std::uint16_t> ZoneListLevel(RE::TESObjectREFR* a_ref, std::uint16_t a_session);

	// Counted by NpcSync::CheckRolls: a runner's report that differs from what our game built (the check the report
	// became: with one roll per session, it should be 0).
	void NoteDiffer();
}
