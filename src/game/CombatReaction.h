#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

// A hit's reaction that reaches an actor with no AI process crashed the game (2026-11-03, a client, Nuka-World raiders
// firing at a friend's stand-in). Read from disk in 1.11.240:
// - The victim's reaction to an attacker (Address Library ID 2231180, +CD6F70: victim, attacker, the weapon's instance,
//   and a fourth word) checks the attacker's AI process (Actor::currentProcess, +300) but not the victim's: it reads the
//   victim's at +0xDA and, when the victim is to fight back, hands it to AIProcess::EnterCombat (2231840, +D00F80) at
//   +0x5D7 as its this, whose first instruction reads it (cmp [rcx+10h],0): with none, an access violation. On the way
//   it also calls the victim's own combat and alarm functions, which may read the process too.
// - It runs from a queued task: the task queue's unpack (2229323, +C4D320) turns the task's two handles back into the
//   victim and the attacker and calls the reaction at +0x2DAA. A handle to a disabled reference still resolves, and
//   TESObjectREFR::Disable deletes an actor's AI process at once (currentProcess null), so a reaction queued by a hit
//   and run after the victim was disabled crashes. A stand-in is disabled when it is replaced (RemotePlayers' DeleteActor,
//   Bury, Disable: a new face, a place made again, a respawn in range), often in the middle of a fight.
// - The reaction's other caller (2231148, +CD2CA0, at +0x2298) runs as the hit is handled and returns at once, at its
//   entry, when the victim has no process: the engine's own rule. Only the task's call is hooked.
// So the task's call goes through CombatReactions' hook, which lets the reaction run only for a victim that could have
// it: not deleted, not disabled, with its process. Anything else is skipped and counted. Kept free of the game so it
// can be tested; CombatReactions.cpp reads the facts and puts it to the engine.
namespace CombatReaction
{
	// The task queue's unpack, and its call of the reaction (E8 rel32).
	inline constexpr std::size_t TASK_CALL = 0x2DAA;

	// Actor::DoHitMe (ID 2231148, +CD2CA0), and its call of the reaction (E8 rel32).
	inline constexpr std::size_t HIT_CALL = 0x2298;

	// The first few skips are logged (with the victim and the attacker); the rest are only counted.
	inline constexpr std::uint32_t LOGGED = 5;

	struct Victim
	{
		bool present = true;   // the task's handle gave an actor
		bool deleted = false;  // its form is deleted
		bool disabled = false;
		bool process = true;   // Actor::currentProcess is set
	};

	enum class Verdict
	{
		kReact,      // the engine's reaction runs
		kNoVictim,   // skipped: no actor
		kDeleted,    // skipped: the victim is deleted
		kDisabled,   // skipped: the victim is disabled (its process was deleted with it)
		kNoProcess,  // skipped: the victim has no AI process
	};

	constexpr Verdict Judge(const Victim& a_victim)
	{
		if (!a_victim.present) {
			return Verdict::kNoVictim;
		}
		if (a_victim.deleted) {
			return Verdict::kDeleted;
		}
		if (a_victim.disabled) {
			return Verdict::kDisabled;
		}
		if (!a_victim.process) {
			return Verdict::kNoProcess;
		}
		return Verdict::kReact;
	}

	constexpr std::string_view Name(Verdict a_verdict)
	{
		switch (a_verdict) {
		case Verdict::kReact:
			return "reacts";
		case Verdict::kNoVictim:
			return "no victim";
		case Verdict::kDeleted:
			return "deleted";
		case Verdict::kDisabled:
			return "disabled";
		case Verdict::kNoProcess:
			return "no AI process";
		}
		return "?";
	}

	// Who somebody is to the players of the session.
	enum class Side
	{
		kNobody,           // an NPC of the world
		kUs,               // our player
		kOurCompanion,
		kFriend,           // a friend's stand-in
		kFriendsCompanion,
	};

	// Whether a hit leaves its victim calm. The reaction (+CD6F70) returns at its start when victim and attacker are both the
	// player's teammates (a flag of the actor), and forgives a player's or a teammate's first hits. To the engine a friend's
	// stand-in is neither, and to our own game a friend's companion is no teammate: one stray shot had a companion fight the
	// friend, or our player, until it was sent away and taken back. So among the players and their companions a hit has no
	// reaction, whatever it did to the health. Our own companion hit by us or by our other one is the game's to judge, as in
	// single play. One hostile to the attacker already (a quest turned it) fights on.
	constexpr bool KeepsCalm(Side a_victim, Side a_attacker, bool a_hostile)
	{
		if (a_hostile || a_attacker == Side::kNobody) {
			return false;
		}
		if (a_victim == Side::kOurCompanion) {
			return a_attacker == Side::kFriend || a_attacker == Side::kFriendsCompanion;
		}
		return a_victim == Side::kFriendsCompanion;
	}

	// A friend's blow on an NPC our game runs reaches us as a number (Protocol::ActorHealth, WorldSync's TakeDamage takes
	// it off the NPC's health), not as a hit, so the engine's hit handling never runs here for it. Read from disk in
	// 1.11.240, the hit handling (Actor::DoHitMe, ID 2231148, +CD2CA0) ends every hit with the reaction the task queue
	// also calls (ID 2231180, +CD6F70: victim, attacker, the weapon's instance, 0). That reaction has the victim enter
	// combat with its attacker (AIProcess::EnterCombat, ID 2231840, +D00F80) and tells the victim's combat controller it
	// was attacked by it (ID 2216384, +879F20). The controller has its combat group (ID 2238154, +E95DE0) stamp the
	// attacker's entry in the group's target list with the time and the place of the attack, and the target selector
	// (CombatTargetSelectorStandard, ID 2240423, +EE89E0) scores each entry of that list (ID 2240430, +EE8F30). With no
	// such call a raider our game runs never learns that a friend's stand-in next to it is shooting it, and keeps to
	// whoever hit it here. So the friend's blow, once taken, gets that reaction with the attacker our game has of it: the
	// friend's stand-in for their player's blow, our copy of their NPC for their NPC's.
	//
	// Only for a victim hostile to that attacker already (Actor::GetHostileToActor, ID 2229968, +C7BBA0). A raider fights
	// back, but a companion or a settler a friend grazes is not turned on their stand-in by our reaction (the engine
	// counts a player's friendly hits before it turns an ally, and the stand-in is no player to it). DoHitMe also drops
	// the attacker when the attacker's process says so (ID 2232497, +D3BA90, a flag of its middle-high data), and so
	// does this.
	struct Blow
	{
		bool attacker = true;         // our game has the attacker (a stand-in, or our copy of their NPC) loaded
		bool self = false;            // the attacker is the victim itself
		bool attackerOff = false;     // the attacker is deleted or disabled
		bool attackerProcess = true;  // the attacker has its AI process (the reaction reads it)
		bool ignored = false;         // the attacker's process says its hits get no reaction (+D3BA90)
		bool hostile = true;          // the victim is hostile to the attacker already
	};

	enum class BlowVerdict
	{
		kReact,              // the engine's reaction runs
		kVictim,             // skipped: the victim can't have one (Judge)
		kNoAttacker,         // skipped: no attacker loaded here
		kSelf,               // skipped: the victim's own blow
		kAttackerOff,        // skipped: the attacker is deleted or disabled
		kAttackerNoProcess,  // skipped: the attacker has no AI process
		kIgnored,            // skipped: the attacker's process says so, as DoHitMe has it
		kNotHostile,         // skipped: the victim is not hostile to the attacker
	};

	constexpr BlowVerdict JudgeBlow(const Victim& a_victim, const Blow& a_blow)
	{
		if (Judge(a_victim) != Verdict::kReact) {
			return BlowVerdict::kVictim;
		}
		if (!a_blow.attacker) {
			return BlowVerdict::kNoAttacker;
		}
		if (a_blow.self) {
			return BlowVerdict::kSelf;
		}
		if (a_blow.attackerOff) {
			return BlowVerdict::kAttackerOff;
		}
		if (!a_blow.attackerProcess) {
			return BlowVerdict::kAttackerNoProcess;
		}
		if (a_blow.ignored) {
			return BlowVerdict::kIgnored;
		}
		if (!a_blow.hostile) {
			return BlowVerdict::kNotHostile;
		}
		return BlowVerdict::kReact;
	}

	constexpr std::string_view Name(BlowVerdict a_verdict)
	{
		switch (a_verdict) {
		case BlowVerdict::kReact:
			return "reacts";
		case BlowVerdict::kVictim:
			return "the victim can't react";
		case BlowVerdict::kNoAttacker:
			return "no attacker here";
		case BlowVerdict::kSelf:
			return "its own blow";
		case BlowVerdict::kAttackerOff:
			return "the attacker is deleted or disabled";
		case BlowVerdict::kAttackerNoProcess:
			return "the attacker has no AI process";
		case BlowVerdict::kIgnored:
			return "the attacker's hits get no reaction";
		case BlowVerdict::kNotHostile:
			return "not hostile to the attacker";
		}
		return "?";
	}
}
