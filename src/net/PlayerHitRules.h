#pragma once

#include "Protocol.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <unordered_map>

// A hit on our stand-in in a friend's game comes as kPlayerDamaged (Session::ApplyDamageToPlayer): an NPC their game
// runs struck it there, so our player takes the damage here. Our copy of that NPC never hurts us itself: a copy another
// game runs plays its moves and its attacks are disabled (Puppets), so every hit by an enemy a friend's game runs that
// doesn't get through this is a hit our player never takes, and that enemy can't hurt us at all.
//
// Up to 0.9.2 the hit was taken only if our copy of the NPC was there to see: loaded, alive, in our cell or worldspace
// and within RANGE. It was ignored when our copy was a corpse (the session had it dead and the host's game brought it
// back with a cell reset, ours not yet), stood outside while the friend and the NPC went through a door, had not loaded
// here, or was an NPC of a plugin our game lacks (the hit named nothing: FormTranslate makes such an attacker 0). The
// friend saw the enemy fight us; we took nothing.
//
// So a hit whose attacker isn't to be seen here is taken all the same when the friend who reported it is near us: the NPC
// stands within weapon range of our stand-in in their game, and their game runs only NPCs loaded around their player, so
// their player is within REPORTER_RANGE of us. A hit from a friend nowhere near is still ignored: their game has an NPC
// of theirs fighting a stand-in that stands nowhere near our player.
//
// An NPC hurts each player once, from one game's copy of it (specs/tla/NpcAttack.tla). A copy acts (its own AI, its blows
// real) where its game runs it, where nobody runs it, and where its runner's states have been silent for a while (NpcSync
// lets it go to its own AI); everywhere else it is a puppet that hurts nobody. Up to 0.29 every acting copy's blow on a
// friend's stand-in was passed on as well: while nobody ran an NPC (it had just loaded, or was being handed over), while a
// takeover's news crossed, and while a bad connection left our copy on its own AI, our player took its blows here and the
// same NPC's blows there, twice. Now a game passes on only the blows of an NPC it runs (Forward), the server only those
// from the NPC's runner, and a game whose own copy acts ignores the friend's (kActsHere), and for ACTED_GRACE after it
// stopped: those were made while it hurt us itself (a stalled link's backlog comes in a burst as the states come back).
//
// And no hit at all is taken from a friend we can see is farther than HIT_REACH, in our cell or worldspace: not their own
// shot, nor one by an NPC of ours that stands beside us (a modified game naming whatever NPC is near us). Nothing their
// game has loaded reaches us from there. One whose place we don't know (another cell, a door between us) is judged as
// before; the server judges it too (Server.cpp handlePlayerHit). Pure, so it can be tested without the game.
namespace PlayerHits
{
	// How long after our copy of an NPC became a puppet again its friends' blows on our stand-in are still ignored: longer
	// than such a blow's trip here, made while ours acted.
	constexpr std::chrono::steady_clock::duration ACTED_GRACE = std::chrono::seconds{ 1 };

	constexpr float RANGE = 10000.0f;           // about 140 m: a sniper rifle's reach
	constexpr float REPORTER_RANGE = 20000.0f;  // the NPC within RANGE of our stand-in there, their player within RANGE of the NPC
	// Past the farthest a game loads around its player (uGridsToLoad raised to 7 included): no hit from a friend farther.
	constexpr float HIT_REACH = 32768.0f;

	// Our copy of the NPC that hit our stand-in.
	enum class Attacker : std::uint8_t
	{
		kUnnamed,    // the hit names no NPC: one of a plugin our game (or the session's table) lacks
		kNotHere,    // no such actor here, or not loaded
		kDead,       // dead here (the session had it dead; the friend's game has it alive again)
		kElsewhere,  // in another cell or worldspace
		kFar,        // farther than RANGE
		kHere,       // loaded, alive, in our cell or worldspace, within RANGE
		kActsHere,   // ... and it runs its own AI here (ours, nobody's, or let go): its own blows reach our player here
	};

	// Whether our copy of an NPC acts here: not a puppet, or a puppet for less than ACTED_GRACE (a_sincePuppet: since it
	// was registered; none known: long since).
	constexpr bool ActsHere(bool a_puppet, std::optional<std::chrono::steady_clock::duration> a_sincePuppet)
	{
		return !a_puppet || (a_sincePuppet && *a_sincePuppet < ACTED_GRACE);
	}

	// Our copies of friends' NPCs let go of for a save only (NpcSync::ReleaseMirrors: no save holds one mirrored). The game
	// stood still for the save, so none of them acted, while the friends' games ran on: the blows their NPCs struck on our
	// stand-in meanwhile come in a burst after it, before ours are mirrored again, and then ACTED_GRACE would follow. Read
	// as acting here, every save in a fight dropped those blows, and a second more: the NPC hurt us zero times. So such a
	// copy is still the puppet it was, for as long as it was one, until it is mirrored again (Again: no grace starts), let
	// go of for a reason of its own (Forget: its runner changed, it went silent or far, it talks to us), its runner is no
	// longer the one it had (Held), or SAVE_HOLD passed. Pure, so it can be tested without the game.
	class SavedPuppets
	{
	public:
		using Clock = std::chrono::steady_clock;

		static constexpr Clock::duration SAVE_HOLD = std::chrono::seconds{ 10 };  // longer than a save and the first states after it
		static constexpr std::size_t     MAX_KEPT = 1024;                         // a guard

		// The copy of a_id (its runner a_owner, a puppet since a_puppetSince) was let go of for a save at a_now.
		void Released(std::uint32_t a_id, std::uint32_t a_owner, Clock::time_point a_puppetSince, Clock::time_point a_now)
		{
			Expire(a_now);
			if (entries.size() < MAX_KEPT || entries.contains(a_id)) {
				entries[a_id] = Entry{ .owner = a_owner, .puppetSince = a_puppetSince, .at = a_now };
			}
		}

		// Not mirrored now: since when it counts as a puppet still, if it was let go of only for a save (a_owner: its runner
		// now, as our table has it; 0 or another than before: it acts).
		[[nodiscard]] std::optional<Clock::time_point> Held(std::uint32_t a_id, std::uint32_t a_owner, Clock::time_point a_now) const
		{
			const auto it = entries.find(a_id);
			if (it == entries.end() || a_owner == 0 || a_owner != it->second.owner || a_now - it->second.at >= SAVE_HOLD) {
				return std::nullopt;
			}
			return it->second.puppetSince;
		}

		// Mirrored again (by a_owner): since when it is a puppet, if it was let go of only for a save; else none (it acted: now).
		std::optional<Clock::time_point> Again(std::uint32_t a_id, std::uint32_t a_owner, Clock::time_point a_now)
		{
			const auto held = Held(a_id, a_owner, a_now);
			entries.erase(a_id);
			return held;
		}

		void Forget(std::uint32_t a_id) { entries.erase(a_id); }

		void Expire(Clock::time_point a_now)
		{
			std::erase_if(entries, [&](const auto& a_entry) { return a_now - a_entry.second.at >= SAVE_HOLD; });
		}

		void Clear() { entries.clear(); }

		[[nodiscard]] std::size_t Size() const { return entries.size(); }

	private:
		struct Entry
		{
			std::uint32_t     owner = 0;
			Clock::time_point puppetSince{};
			Clock::time_point at{};
		};

		std::unordered_map<std::uint32_t, Entry> entries;
	};

	// Whether a blow on a friend's stand-in in our world is passed on to them: our own (friendly fire), or one by an NPC our
	// game runs (a_owner the player whose game runs it as our table has it, a_local ours), or by a spawn of our own (only
	// its owner's game has the real one). An NPC another game runs, or nobody does, hurts them in their own game.
	constexpr bool Forward(bool a_byPlayer, bool a_ownSpawn, std::uint32_t a_owner, std::uint32_t a_local)
	{
		return a_byPlayer || a_ownSpawn || (a_local != 0 && a_owner == a_local);
	}

	// Whether the server passes a friend's report of a blow on a stand-in on: by its player, by a spawn of theirs (checked
	// apart), or by an NPC the reporter runs on the server's record (a_runner: 0 when nobody does).
	constexpr bool FromRunner(bool a_byPlayer, std::uint32_t a_runner, std::uint32_t a_reporter)
	{
		return a_byPlayer || (a_runner != 0 && a_runner == a_reporter);
	}

	struct Facts
	{
		bool                 byPlayer = false;  // the friend hit us themselves (friendly fire): taken unless they are farther than HIT_REACH
		Attacker             attacker = Attacker::kNotHere;
		std::optional<float> reporterApart;  // how far the reporting friend's stand-in is from our player, if in our cell or worldspace
	};

	enum class Verdict : std::uint8_t
	{
		kTake,
		kTakeUnseen,  // taken, though the attacker isn't to be seen here: the reporter is near
		kIgnore,   // the attacker isn't here and the reporter isn't near
		kFarOff,   // the reporter is farther than HIT_REACH: nothing of theirs reaches us
	};

	constexpr Verdict Judge(const Facts& a_facts)
	{
		if (a_facts.reporterApart && !(*a_facts.reporterApart <= HIT_REACH)) {
			return Verdict::kFarOff;  // NaN too
		}
		if (a_facts.byPlayer || a_facts.attacker == Attacker::kHere) {
			return Verdict::kTake;
		}
		if (a_facts.attacker == Attacker::kActsHere) {
			return Verdict::kIgnore;
		}
		if (a_facts.reporterApart && *a_facts.reporterApart < REPORTER_RANGE) {
			return Verdict::kTakeUnseen;
		}
		return Verdict::kIgnore;
	}

	constexpr const char* Name(Attacker a_attacker)
	{
		switch (a_attacker) {
		case Attacker::kUnnamed:
			return "an NPC our game can't name";
		case Attacker::kNotHere:
			return "not here";
		case Attacker::kDead:
			return "dead here";
		case Attacker::kElsewhere:
			return "in another cell";
		case Attacker::kFar:
			return "too far";
		case Attacker::kHere:
			return "here";
		case Attacker::kActsHere:
			return "here on its own AI (it hurts us itself)";
		}
		return "?";
	}

	// ---- a real hit (since 0.36.0, src/game/RealHits.h) ----------------------------------------------------------------
	// Up to 0.35 the hit came as the number the stand-in took (its copy of our armor already took its share) and was
	// taken off our health, scaled by our difficulty and VATS: none of our own side of a hit ran. Our perks (Toughness,
	// Refractor, Adamantium Skeleton, ...), our legendary armor effects, the limb it struck, the
	// stagger. Now the sender says what the hit was, and our game makes it a real one on our player from
	// our own copy of the NPC (HitData::InitializeHitData, then Actor::DoHitMe through the task queue, as the engine's own
	// hits go): the engine runs all of it, difficulty and VATS included.

	// HitData's flags the sender reads and carries (RE::HitData::Flag).
	namespace HitFlag
	{
		inline constexpr std::uint32_t kBash = 1u << 15;
		inline constexpr std::uint32_t kTimedBash = 1u << 16;
		inline constexpr std::uint32_t kPowerAttack = 1u << 17;
		inline constexpr std::uint32_t kMeleeAttack = 1u << 18;
		inline constexpr std::uint32_t kExplosion = 1u << 20;
		inline constexpr std::uint32_t kCarried = kBash | kTimedBash | kPowerAttack;  // what the victim's hit is made with
	}

	// What a hit on a stand-in was, from its HitData's flags: an explosion's blow, a melee one, else a shot.
	constexpr std::uint8_t KindOf(std::uint32_t a_flags)
	{
		if (a_flags & HitFlag::kExplosion) {
			return Protocol::HitKind::kExplosion;
		}
		return (a_flags & HitFlag::kMeleeAttack) ? Protocol::HitKind::kMelee : Protocol::HitKind::kRanged;
	}

	// The hit is made real here when it was taken with its attacker to be seen (our copy of it strikes us), an NPC's (a
	// friend's own hit is taken as their game made it: friendly fire's rules are theirs) and the sender said what it was.
	// Else it is taken as it came: a hit taken unseen has no copy here to strike with.
	constexpr bool MakeReal(Verdict a_verdict, bool a_byPlayer, std::uint8_t a_kind)
	{
		return a_verdict == Verdict::kTake && !a_byPlayer && a_kind != Protocol::HitKind::kNone && a_kind <= Protocol::HitKind::kMax;
	}

	// A shot of a gun that fires several projectiles (a shotgun's pellets) hits once for each, and the engine makes each
	// pellet's hit from the whole shot's damage, resisted as one, then shares it among them (HitData::InitializeHitData
	// with a projectile): the share of one.
	constexpr float PelletShare(unsigned a_projectiles)
	{
		return a_projectiles > 1 ? 1.0f / static_cast<float>(a_projectiles) : 1.0f;
	}

	// An explosion's blow is made from its base form's damage times a multiplier (the explosion's own multiplier and how
	// far from its middle the blow struck): the sender's raw damage over the base's. A base with no damage of its own takes
	// the raw damage at a multiplier of 1. MAX_BLAST_MULT bounds a multiplier no explosion makes.
	inline constexpr float MAX_BLAST_MULT = 10.0f;
	struct Blast
	{
		float damage = 0.0f;
		float mult = 0.0f;
	};
	inline Blast BlastFrom(float a_raw, float a_baseDamage)
	{
		if (!std::isfinite(a_raw) || a_raw <= 0.0f) {
			return {};
		}
		if (!std::isfinite(a_baseDamage) || a_baseDamage <= 0.0f) {
			return { a_raw, 1.0f };
		}
		return { a_baseDamage, (std::min)(a_raw / a_baseDamage, MAX_BLAST_MULT) };
	}

	// What the sender reads of a hit on a stand-in for the victim. a_physical and a_resisted: HitData's physicalDamage
	// and resistedPhysicalDamage (the stand-in's armor's share), whose sum is the blow before any armor.
	inline float RawPhysical(float a_physical, float a_resisted)
	{
		const float raw = (std::isfinite(a_physical) ? a_physical : 0.0f) + (std::isfinite(a_resisted) ? a_resisted : 0.0f);
		return raw > 0.0f ? raw : 0.0f;
	}

	// The most a real hit takes in one go: as the old path's bound.
	inline constexpr float MAX_REAL_HIT = 1000.0f;
	// ... and as many times what the friend's game said its stand-in took (what the server's budget counts), but never
	// less than the floor. The health comes from the weapon the hit names, and a wrong or mixed-up one must not make a
	// scratch there a death here. Our own armor and perks don't differ from our stand-in's by that much.
	inline constexpr float REAL_HIT_TIMES = 10.0f;
	inline constexpr float REAL_HIT_FLOOR = 20.0f;

	inline float RealHitBound(float a_reported)
	{
		const float bound = std::isfinite(a_reported) ? a_reported * REAL_HIT_TIMES : 0.0f;
		return (std::min)((std::max)(bound, REAL_HIT_FLOOR), MAX_REAL_HIT);
	}

	// The share of a real hit's health damage that stays within its bound: 1 for a sound hit.
	inline float RealHitShare(float a_health, float a_reported)
	{
		const float bound = RealHitBound(a_reported);
		return a_health > bound ? bound / a_health : 1.0f;
	}
}
