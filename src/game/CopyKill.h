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
// for the kill instead and put back once the kill has landed (WorldSync::KillNamingNoKiller: clearing the flag alone was
// undone by that working out; Lifts below says when it is put back). A kill that leaves it standing is tried again.
//
// And a kill made when it can't land (a loading screen, the copy not loaded yet) was lost for good: the report marks the
// spawn dead at once (SpawnBook::Theirs::Died), so nothing tried again. Each death waits here until our reference lies
// dead or is gone, tried again every RETRY_AFTER while it stands loaded in the world, until its budget is spent (GivesUp).
namespace CopyKill
{
	using Clock = std::chrono::steady_clock;

	constexpr auto        RETRY_AFTER = std::chrono::seconds(2);
	constexpr std::size_t MAX = 256;

	// The budget of a death that waits, in tries, wall time and frames all three. It was TRIES tries alone, RETRY_AFTER
	// apart: 8 s. What the kill waits on is the game's own (a copy knocked down gets up, a fall plays out), which takes
	// more wall time in a game that runs slow: the host killed its Railroad courser, and the VM's copy (36 ms frames) was
	// given up after its 4 kills while it lay down, and stood up alive after (rig, 2026-12-08; on 12-03, at full speed,
	// the 4th try had landed). Now given up only once TRIES tries were made, GIVE_UP_AFTER has passed since the first, and
	// GIVE_UP_FRAMES frames have looked at it since (only those it could be tried in: in the world, loaded): 20 s in a
	// game at 30 frames a second or faster, longer in a slower one (21.6 s at 36 ms, 60 s at 100 ms).
	constexpr std::uint32_t TRIES = 4;
	constexpr auto          GIVE_UP_AFTER = std::chrono::seconds(20);
	constexpr std::uint32_t GIVE_UP_FRAMES = 600;

	// a_tries: the tries made; a_sinceFirst: the time since the first; a_frames: the frames that looked at it since.
	constexpr bool GivesUp(std::uint32_t a_tries, Clock::duration a_sinceFirst, std::uint32_t a_frames)
	{
		return a_tries >= TRIES && a_sinceFirst >= GIVE_UP_AFTER && a_frames >= GIVE_UP_FRAMES;
	}

	// A copy that lies down (essential-down or bleeding out: a protected one at the end of its health, which LiesDead
	// counts as standing) is stood up before its kill (Puppets::StandUpOwnDown), then killed. The console's kill made on
	// one lying down left it so, as the rig reads (not yet the engine's code): the courser's copy above read dead (down) at
	// its 4th kill (4 protections lifted in that game), and got up alive later; Wolfgang's copy, knocked down by its first
	// kill, died to the one made once it had got up (WorldSync, 2026-12-03). Not an essential one (LiesDead: as dead as the
	// game lets it be).
	constexpr bool StandsUpForKill(bool a_down, bool a_essential)
	{
		return a_down && !a_essential;
	}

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

	// A deferred kill (read from the 1.11.240 code, not yet seen in a game). The start (+CD59D0, ID 2231154) sets the actor's
	// MiddleHighProcessData::deferredKill (+0x488) to 1 and ORs its flag into scriptDeferredKill (+0x4B5). While it is set,
	// the engine's kill (+CA00C0, ID 2230339) asks +CD5A30 (ID 2231157) first and kills nothing: it only raises the count and,
	// the first time, plays the deferred kill's action (+CD59F0 -> +D3C340, ID 2232520), and tells the scripts
	// (OnDeferredKill). The death lands at the end (+CD5A10, ID 2231156 -> +D3C440, ID 2232521): with the flag matching, it
	// zeroes the count and the flag and, if the count was above 1, kills with the player as killer (+C61800).
	// Two make one, told apart by the flag:
	// - Papyrus's Actor.StartDeferredKill (+10FCE30, ID 2251680) passes 1, as its EndDeferredKill (+10FCE40) does. None of the
	//   game's own scripts calls it (one line of BoS100FightMonitor's, commented out), so it is a mod's. An actor under one is
	//   killed by nothing until that script ends it. It is ended before our kill (WorldSync::KillNamingNoKiller), only for a
	//   death the owning game made already (a_ownersDeath): a copy of an NPC another game runs, or nobody does. One our game
	//   runs keeps its script's.
	// - The engine passes 0, for its own: an actor in flight whose race has bit 13 of its data flags (+C85560, ID 2230041;
	//   +CA6120, ID 2230400), an animation's events (+E01730, ID 2235405) and a paired animation (+CD57F0, ID 2231151). That is
	//   how a vertibird shot down crashes: the kill asks for its crash landing and raises the count, its script lets the
	//   passengers go (VertibirdCrashScript, OnDeferredKill), and it dies as it lands or hits something (+CA6120, +E01A10). It
	//   is never ended by us, or the bird would die in the air. On the ground the engine ends one itself after 15 s (+D3CE50).
	inline constexpr std::uint8_t ENGINES_DEFERRAL = 0;

	constexpr bool EndsDeferredKill(std::uint32_t a_deferredKill, std::uint8_t a_flag, bool a_ownersDeath)
	{
		return a_deferredKill != 0 && a_flag != ENGINES_DEFERRAL && a_ownersDeath;
	}

	// Whether a kill made already waits for a deferral's end here (the count is above 1), and we don't end that one: the death
	// lands by itself, however long the bird falls. Another kill meanwhile only asks for the crash landing again (+C9A400,
	// ID 2230232) and raises the count, so none is made, and the wait costs no try (Facts::dying).
	constexpr bool DiesOnItsOwn(std::uint32_t a_deferredKill, std::uint8_t a_flag, bool a_ownersDeath)
	{
		return a_deferredKill > 1 && !EndsDeferredKill(a_deferredKill, a_flag, a_ownersDeath);
	}

	// The value our lift leaves in ExtraEssentialProtected's override byte (+0x19): ExtraDataList::OverrideProtected
	// (+292AA0, ID 2190654) writes (protected ^ 1) + 1, so 2 (not protected) for our lift and 1 for a script's
	// Actor.SetProtected(true) (+10FB4D0, ID 2251650, which calls it the same way, then CalculateEssentialProtected).
	inline constexpr std::uint8_t LIFTED_OVERRIDE = 2;

	// Whether the override is put back as it was before our lift: only while it still holds our lifted value. A script that
	// set it again during the wait (SetProtected(true): 1) keeps what it set. A SetProtected(false) then writes the same 2 as
	// ours and can't be told apart: it is put back too, as one made before our lift would have been. SetEssential sets the
	// base's flag, which the put-back does not touch.
	constexpr bool PutsBackLift(std::uint8_t a_override)
	{
		return a_override == LIFTED_OVERRIDE;
	}

	// The count the deferral is set to before the engine's end runs: 1, so the end only clears it and kills nobody (above 1
	// it kills naming our player, whose kill it was not: each kill tried meanwhile raised it). Our console kill follows.
	inline constexpr std::uint32_t DEFERRED_COUNT_BEFORE_END = 1;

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
		bool dying = false;     // a kill waits for a deferral's end here, its death lands by itself (DiesOnItsOwn)
	};

	enum class Verdict
	{
		kNone,    // no death waits for it
		kDone,    // dead here, or gone: forgotten
		kWait,    // not now (out of the world, not loaded, dying by itself, or a try made less than RETRY_AFTER ago)
		kKill,    // kill it now (a try is counted)
		kGiveUp,  // its budget (GivesUp) spent, it still stands: forgotten (said once, by the caller)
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
			if (!a_facts.inWorld || !a_facts.loaded || a_facts.dying) {
				return Verdict::kWait;
			}
			auto& entry = it->second;
			if (entry.tries > 0) {
				++entry.frames;
				if (a_now - entry.triedAt < RETRY_AFTER) {
					return Verdict::kWait;
				}
			}
			if (GivesUp(entry.tries, a_now - entry.firstAt, entry.frames)) {
				waiting.erase(it);
				return Verdict::kGiveUp;
			}
			if (entry.tries == 0) {
				entry.firstAt = a_now;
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
			std::uint32_t     frames = 0;  // looked at since the first try, in the world and loaded (GivesUp)
			Clock::time_point firstAt{};   // the first try
			Clock::time_point triedAt{};   // the last
			Whose             whose = Whose::kCopy;
		};
		std::unordered_map<std::uint32_t, Entry> waiting;
	};

	// A protection lifted for a kill (WorldSync::KillNamingNoKiller), put back once the kill has landed. Not at once, nor as
	// the console's walk ends: the console's kill (+5C03D0, ID 2204420) hands the kill to the task queue through +C61800
	// (ID 2229715) and +C463C0 (ID 2229199), which runs it at once only on the thread that last emptied that queue (its id at
	// +32FF800, written by the queue's drains +C45150, ID 2229181, and +C452C0, ID 2229183) and queues it from any other. The
	// job lists' steps empty it too (+C35690, ID 2228933, from +BD7240, ID 2227626; +C365F0, ID 2228937, from +BD6170, ID
	// 2227597), so the main thread's kill is mostly queued. Main::OnIdle (+C339D0, ID 2228917) walks the console queue at +C34794 and empties the task queue at +C3488B, after it:
	// put back as the walk ended, the protection was worked out again before the kill (rig, 2026-12-13: the engine trace
	// found Actor::CalculateEssentialProtected, +C5B2B0, ID 2229621, before Actor::KillImpl, +CA00C0, ID 2230339, in each of
	// 4 kills of a protected copy). KillImpl works it out again itself (+CA0297) and asks CanKillMe (+C5B410, ID 2229623, at
	// +CA0AB9), which lets only the player kill a protected one: the copy went down (essential-down) and got up again.
	// So the lift is held until our reference is dying or dead, LIFT_HOLD at most after the last lift (a kill that never
	// lands: put back all the same, as the reference's override is kept in its save), and every one is put back before a
	// save or a load and at a session's end.
	constexpr auto LIFT_HOLD = std::chrono::seconds(10);  // past the last of the Book's tries (RETRY_AFTER * TRIES)

	// Where a lifted reference's kill stands, as a frame reads it.
	enum class Landing
	{
		kStanding,  // alive, or down (it gets up): the kill has not landed
		kLanded,    // dying or dead
		kGone,      // no reference, or deleted: nothing to put back on
	};

	// Why a lift is put back.
	enum class PutBack
	{
		kLanded,    // the kill landed
		kTimedOut,  // LIFT_HOLD passed with no kill landing
		kNow,       // a save, a load or the session's end comes
	};

	class Lifts
	{
	public:
		struct Due
		{
			std::uint32_t id = 0;
			std::uint8_t  before = 0;  // the override to put back
			PutBack       why = PutBack::kLanded;
		};

		// A lift for a kill: a_current is the override as it reads now. The first lift keeps it, to be put back; a kill tried
		// again while it waits reads its own lift, so the first value is kept. Either way the hold starts again.
		void Lift(std::uint32_t a_id, std::uint8_t a_current, Clock::time_point a_now)
		{
			const auto it = waiting.try_emplace(a_id, Entry{ .before = a_current }).first;
			it->second.liftedAt = a_now;
		}

		// Each frame: a_landing(id) says where each lifted reference's kill stands. Landed, or standing LIFT_HOLD after its
		// last lift: due. Gone: forgotten.
		template <class LandingOf>
		[[nodiscard]] std::vector<Due> Take(Clock::time_point a_now, LandingOf&& a_landing)
		{
			std::vector<Due> due;
			for (auto it = waiting.begin(); it != waiting.end();) {
				const Landing landing = a_landing(it->first);
				if (landing == Landing::kGone) {
					it = waiting.erase(it);
					continue;
				}
				const bool landed = landing == Landing::kLanded;
				if (landed || a_now - it->second.liftedAt >= LIFT_HOLD) {
					due.push_back({ it->first, it->second.before, landed ? PutBack::kLanded : PutBack::kTimedOut });
					it = waiting.erase(it);
					continue;
				}
				++it;
			}
			return due;
		}

		// Before a save or a load, and at a session's end: every one, at once.
		[[nodiscard]] std::vector<Due> TakeAll()
		{
			std::vector<Due> due;
			due.reserve(waiting.size());
			for (const auto& [id, entry] : waiting) {
				due.push_back({ id, entry.before, PutBack::kNow });
			}
			waiting.clear();
			return due;
		}

		[[nodiscard]] bool        Waiting(std::uint32_t a_id) const { return waiting.contains(a_id); }
		[[nodiscard]] std::size_t Size() const { return waiting.size(); }

	private:
		struct Entry
		{
			std::uint8_t      before = 0;
			Clock::time_point liftedAt{};
		};
		std::unordered_map<std::uint32_t, Entry> waiting;
	};
}
