#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

// A death another player's game reports, applied to our reference of that NPC (Spawns::ApplyDeath: our copy of a friend's
// runtime NPC, or our own one a friend killed first; WorldSync::TryKill: a plugin's NPC). Kept free of the game so it can be
// tested.
//
// Protected: only the player may kill it. The engine's kill (Actor::KillImpl, 1.11.240 +CA00C0) asks whether the killer
// may kill this actor (CanKillMe +C5B410): an essential or a child never, a protected one only by the player (Actor::boolFlags
// kProtected, which the kill works out again first, at +CA0297, from the reference's override, its base and its aliases);
// otherwise it is only knocked down. The console's `kill` names no killer, so a
// protected one stood on, though the report was taken as applied: a Railroad job's courser (RRR07's CourserTarget, a
// protected alias) the host killed stood alive in the other game, where its alias holds our copy (rig, 2026-11-12). Naming
// our player as the killer would make it our player's kill (experience, a crime); the reference's protection is overridden
// for the kill instead and put back right after it (WorldSync::KillNamingNoKiller: clearing the flag alone was undone by
// that working out; read from the 1.11.240 disassembly, not yet seen in a game). A kill that leaves it standing is tried again.
//
// And a kill made when it can't land (a loading screen, the copy not loaded yet) was lost for good: the report marks the
// spawn dead at once (SpawnBook::Theirs::Died), so nothing tried again. Each death waits here until our reference lies
// dead or is gone, tried again every RETRY_AFTER while it stands loaded in the world, at most TRIES times.
namespace CopyKill
{
	using Clock = std::chrono::steady_clock;

	constexpr auto          RETRY_AFTER = std::chrono::seconds(2);
	constexpr std::uint32_t TRIES = 4;
	constexpr std::size_t   MAX = 256;

	// A ghost of ours (BlastShield: a friend's explosion went off beside our copy a moment ago) is no actor a kill lands on.
	// The owner's own grenade killed Wolfgang at Drumlin Diner in their game and reported him dead as he began to fall, 80 ms
	// later; the other game's copy was still the ghost the grenade's replay had made it, and the console's kill (protection
	// lifted) only knocked it down: it got up alive and stayed so, while the session had him dead (rig, 2026-12-03; a Nexus
	// report of 4 players on 0.28.0, alive on every screen but the thrower's). The ghost comes off with the setghost 0 that
	// the death sends (WeaponFire::EndShield; a frame later when it goes through the console), so the kill waits for that,
	// GHOST_WAIT at most (a ghost that never comes off is the ledger's to send again: past this the kill goes, and the Book
	// below tries it again).
	constexpr auto GHOST_WAIT = std::chrono::seconds(5);

	constexpr bool WaitsForGhost(bool a_ourGhost, Clock::duration a_sinceHeard)
	{
		return a_ourGhost && a_sinceHeard < GHOST_WAIT;
	}

	// Whether its protection is lifted for the kill: protected, but not essential (an essential one is only knocked down
	// whoever kills it: WorldSync holds those deaths).
	constexpr bool LiftsProtection(bool a_protected, bool a_essential)
	{
		return a_protected && !a_essential;
	}

	// A data-file NPC's death another game reported (WorldSync), unlike our copy of a friend's runtime NPC (Spawns: the copy
	// stands in for the friend's actor, so its death follows whatever killed it there). Our reference is our own story's:
	// its protection is lifted only for a player's kill (Protocol::KillerOf: the reporter's game credits the kill to its
	// player, their companion's hits included, or names the friend whose blow it was), as the game lets a player kill a
	// protected NPC. Killed by anything else there (an NPC, a fall, a script), or a death the session replays (nobody's
	// kill), our protected one stands here as the game keeps it (the console's kill only knocks it down), said once.
	enum class Protection
	{
		kNone,  // not protected here, or essential (held before this): killed as it is
		kLift,  // protected, the reporter's kill: lifted for the kill
		kKept,  // protected, nobody's kill we know of: left protected (it stands)
	};

	constexpr Protection ForReportedDeath(bool a_protected, bool a_essential, bool a_reportersKill)
	{
		if (!LiftsProtection(a_protected, a_essential)) {
			return Protection::kNone;
		}
		return a_reportersKill ? Protection::kLift : Protection::kKept;
	}

	// Whose death waits in the Book (Spawns::ApplyDeath).
	enum class Whose
	{
		kCopy,         // our copy of a friend's spawn: it stands in for their NPC, dead there, so it dies here whatever killed it
		kOwnByPlayer,  // our own spawn, whose copy fell in a friend's game to a player's kill (Protocol::KillerOf)
		kOwnByNobody,  // our own spawn, whose copy fell there to anything else (an NPC, a fall, a relayed blow)
	};

	// Our own spawn, a friend's copy of which fell (Spawns::ApplyDeath): ours is the NPC itself, so it dies here only as the
	// game lets it die. A protected one only to a player's kill: their copy may lack the alias that protects ours (RRR07's
	// courser is protected by its alias alone) and fall to their NPCs, and the console's kill with its protection lifted
	// killed ours for it. An essential one never (the game only knocks it down; its kill would be tried and given up). Kept,
	// ours lives on: their copy is raised again as their game hears it alive when the server dropped the death (Spawns,
	// RaiseCopies); a death the session took ends the spawn, and their copy stays dead while ours stands (rare: a runtime NPC
	// protected here that their NPCs killed there). Not protected: killed as it is. A copy (kCopy) is not asked: its NPC is
	// dead in its own game.
	constexpr Protection ForOwnDeath(bool a_protected, bool a_essential, Whose a_whose)
	{
		if (a_whose == Whose::kCopy) {
			return LiftsProtection(a_protected, a_essential) ? Protection::kLift : Protection::kNone;
		}
		if (a_essential) {
			return Protection::kKept;
		}
		if (!a_protected) {
			return Protection::kNone;
		}
		return a_whose == Whose::kOwnByPlayer ? Protection::kLift : Protection::kKept;
	}

	// Whether our reference lies dead for a death that waits (Facts::deadHere): the engine's IsDead(false) (a_isDead) answers
	// true for one knocked down too (essential-down: a_down), which gets up again. A protected copy our NPCs knocked down
	// was taken for dead when its friend's report came, and stood up later alive in our game, dead in theirs. Down, it is
	// killed like a standing one; an essential one is as dead as the game lets it be when down.
	constexpr bool LiesDead(bool a_isDead, bool a_down, bool a_essential)
	{
		return a_isDead && (!a_down || a_essential);
	}

	struct Facts
	{
		bool there = false;     // our reference exists and is not deleted
		bool deadHere = false;  // it lies dead here
		bool inWorld = false;   // our player is in the world (WorldSync::InWorld: not a loading screen or the main menu)
		bool loaded = false;    // it has its 3D
	};

	enum class Verdict
	{
		kNone,    // no death waits for it
		kDone,    // dead here, or gone: forgotten
		kWait,    // not now (out of the world, not loaded, or a try made less than RETRY_AFTER ago)
		kKill,    // kill it now (a try is counted)
		kGiveUp,  // TRIES tries left it standing: forgotten (said once, by the caller)
	};

	class Book
	{
	public:
		// Its NPC died in another player's game. Known already: kept as it is (its tries go on).
		void Add(std::uint32_t a_local, Whose a_whose = Whose::kCopy)
		{
			if (a_local == 0 || waiting.contains(a_local)) {
				return;
			}
			if (waiting.size() >= MAX) {
				waiting.erase(waiting.begin());
			}
			waiting.emplace(a_local, Entry{ .whose = a_whose });
		}

		// Whose death waits for it (kCopy when none does).
		[[nodiscard]] Whose WhoseOf(std::uint32_t a_local) const
		{
			const auto it = waiting.find(a_local);
			return it != waiting.end() ? it->second.whose : Whose::kCopy;
		}

		// A death that is not to land (ForOwnDeath: kept): forgotten.
		void Forget(std::uint32_t a_local) { waiting.erase(a_local); }

		Verdict Judge(std::uint32_t a_local, const Facts& a_facts, Clock::time_point a_now)
		{
			const auto it = waiting.find(a_local);
			if (it == waiting.end()) {
				return Verdict::kNone;
			}
			if (!a_facts.there || a_facts.deadHere) {
				waiting.erase(it);
				return Verdict::kDone;
			}
			if (!a_facts.inWorld || !a_facts.loaded) {
				return Verdict::kWait;
			}
			auto& entry = it->second;
			if (entry.tries > 0 && a_now - entry.triedAt < RETRY_AFTER) {
				return Verdict::kWait;
			}
			if (entry.tries >= TRIES) {
				waiting.erase(it);
				return Verdict::kGiveUp;
			}
			++entry.tries;
			entry.triedAt = a_now;
			return Verdict::kKill;
		}

		// The tries made on it so far (0: none, or no death waits for it).
		[[nodiscard]] std::uint32_t Tries(std::uint32_t a_local) const
		{
			const auto it = waiting.find(a_local);
			return it != waiting.end() ? it->second.tries : 0;
		}

		[[nodiscard]] std::vector<std::uint32_t> Ids() const
		{
			std::vector<std::uint32_t> ids;
			ids.reserve(waiting.size());
			for (const auto& [id, entry] : waiting) {
				ids.push_back(id);
			}
			return ids;
		}

		[[nodiscard]] std::size_t Size() const { return waiting.size(); }
		void                      Clear() { waiting.clear(); }

	private:
		struct Entry
		{
			std::uint32_t     tries = 0;
			Clock::time_point triedAt{};
			Whose             whose = Whose::kCopy;
		};
		std::unordered_map<std::uint32_t, Entry> waiting;
	};
}
