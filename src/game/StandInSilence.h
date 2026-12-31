#pragma once

#include "game/StateBuffer.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <string_view>
#include <vector>

// A friend's states stop for a moment: their game hitched, saved slowly, or a Steam relay route dropped. Their stand-in
// used to go once their newest state was StateBuffer::STALE_AFTER (5 s) old, without a word in the log, and a new one with a
// new form ID was placed when their states came back. NPCs fighting the old one lost their target (combat target none for
// about 80 s on the rig, 0.29.3, an 8 s stall of the friend's game).
//
// Now a stand-in that stands is kept through a silence up to HOLD_LIMIT, frozen where their newest state put it (the state
// buffer's hold: StateBuffer::Raw stops its speed a moment past the newest state), and still the NPCs' target. It fires
// nothing: its shots are replays of the friend's, and none come. Past STALE_AFTER the hits it takes are not passed on to
// the friend, as a paused game takes none (Session's ApplyDamageToPlayer): passed on, every blow of a long hitch reached
// them at once as their game came back. It cannot die here either way: it is essential, and gets up if knocked down.
//
// Past HOLD_LIMIT it goes, logged with the reason, and the NPCs of ours that fought it are kept in a Book for FOE_KEEP:
// when the next stand-in for that friend stands ready, each one still free is turned on it (the engine's own start of
// combat, as Papyrus' Actor.StartCombat does it: RemotePlayers' TurnFoes).
//
// A friend's loading screen also silences them (their game's frame work waits for it), and nothing they send says so: their
// stand-in stands frozen at the door for up to HOLD_LIMIT, then goes, or goes at once when their first state from the other
// side names another space. Kept free of the game so it can be tested.
namespace StandInSilence
{
	using Clock = std::chrono::steady_clock;
	using namespace std::chrono_literals;

	// How long a stand-in that stands is kept through a silence. Well past STALE_AFTER (the hitches and slow saves seen),
	// and short of iHangSeconds' 15 s and the transport's own 20 s (STEAM_TIMEOUT): a silence that long is a game that hangs
	// or a link that is gone, and the friend's stand-in should not stand on as if they were there.
	constexpr Clock::duration HOLD_LIMIT = 10s;
	static_assert(HOLD_LIMIT > StateBuffer::STALE_AFTER);

	// How long the NPCs that fought a stand-in that went wait for the next: past the transport's 20 s, after which the friend
	// is gone from the session anyway.
	constexpr Clock::duration FOE_KEEP = 30s;
	// How far from the new stand-in an NPC that fought the old one may be and still be turned on it (units: two exterior
	// cells). Further, it waits (it may come nearer, or the stand-in may).
	constexpr float FOE_REACH = 8192.0f;
	// The most NPCs kept for one stand-in.
	constexpr std::size_t FOES_MAX = 16;

	// How old a friend's newest state may be and still be drawn: HOLD_LIMIT for a stand-in that stands, STALE_AFTER for
	// placing a new one (none is placed from a state that old).
	constexpr Clock::duration StaleAfter(bool a_standing)
	{
		return a_standing ? HOLD_LIMIT : StateBuffer::STALE_AFTER;
	}

	// A stand-in held only because of this rule: its friend silent past STALE_AFTER. Hits on it are not passed on.
	constexpr bool Silent(bool a_standing, Clock::duration a_silence)
	{
		return a_standing && a_silence > StateBuffer::STALE_AFTER && a_silence <= HOLD_LIMIT;
	}

	// Why a friend has no stand-in here this frame, for the log and `net status`. The first cause that holds is the one said.
	struct NoneFacts
	{
		bool            sampled = true;     // their states gave a state to draw from
		bool            heardAny = true;    // they sent any state at all
		Clock::duration silence{};          // since their newest state's stamp
		bool            beyond = false;     // their state names a place our game lacks
		bool            loading = false;    // our loading screen is up
		bool            sameSpace = true;   // their state is in our space
	};

	constexpr const char* WhyNone(const NoneFacts& a_facts)
	{
		if (!a_facts.sampled) {
			return a_facts.heardAny && a_facts.silence > HOLD_LIMIT ? "they have been silent past the hold limit" : "no state of theirs to draw from";
		}
		if (a_facts.beyond) {
			return "they are in a place our game lacks";
		}
		if (a_facts.loading) {
			return "a loading screen is up";
		}
		if (!a_facts.sameSpace) {
			return "the state they are drawn from is in another space than ours";
		}
		return "the state they are drawn from is out of sight";
	}

	// The NPCs of ours that fought a stand-in as it went: by form ID (a handle would not say which one it was in the log),
	// with the stand-in they fought and when.
	struct Book
	{
		std::vector<std::uint32_t> foes;
		std::uint32_t              from = 0;  // the stand-in that went
		Clock::time_point          at{};

		[[nodiscard]] bool Empty() const { return foes.empty(); }

		// A stand-in went with these fighting it: the ones kept before (for an earlier stand-in) give way to them, as
		// the newer fight is the one going on. None: what was kept stays (a stand-in that went with nobody on it, one that
		// never stood, leaves the earlier ones waiting for the next).
		void Take(std::uint32_t a_from, const std::vector<std::uint32_t>& a_foes, Clock::time_point a_now)
		{
			if (a_foes.empty()) {
				return;
			}
			foes.clear();
			for (const auto id : a_foes) {
				if (id != 0 && foes.size() < FOES_MAX && std::find(foes.begin(), foes.end(), id) == foes.end()) {
					foes.push_back(id);
				}
			}
			from = a_from;
			at = a_now;
		}

		// Kept past FOE_KEEP: forgotten. Returns how many went.
		std::size_t Expire(Clock::time_point a_now)
		{
			if (foes.empty() || a_now - at <= FOE_KEEP) {
				return 0;
			}
			const auto n = foes.size();
			Clear();
			return n;
		}

		void Clear()
		{
			foes.clear();
			from = 0;
			at = {};
		}
	};

	// One NPC kept in the Book, as it is now.
	struct Foe
	{
		bool  present = true;     // its form resolves to an actor
		bool  dead = false;
		bool  ours = true;        // our game runs it: not a stand-in, not mirrored from another game (NpcSync::Mirrored)
		bool  process = true;     // it has an AI process (Actor::currentProcess)
		bool  talking = false;    // in a dialogue package (+C959B0, ID 2230165): Actor.StartCombat leaves one alone
		bool  onNew = false;      // its combat target is the new stand-in already
		bool  onOther = false;    // its combat target is someone else: a fight of its own, left alone
		bool  hostile = true;     // hostile to the new stand-in (Actor::GetHostileToActor): one of our own side that fought it by mistake is not set on it again
		bool  sameSpace = true;   // in the new stand-in's cell, or both outside in one worldspace
		float distance = 0.0f;    // from the new stand-in, units
	};

	enum class Verdict
	{
		kTurn,     // turned on the new stand-in
		kWait,     // not now (no process, talking, too far or elsewhere): looked at again next frame
		kGone,     // dropped: no such actor any more
		kDead,     // dropped
		kNotOurs,  // dropped: another game runs it (or it is a stand-in)
		kAlready,  // dropped: on the new stand-in already
		kBusy,     // dropped: fighting someone else
		kFriendly, // dropped: not hostile to the new stand-in
	};

	constexpr Verdict Judge(const Foe& a_foe)
	{
		if (!a_foe.present) {
			return Verdict::kGone;
		}
		if (a_foe.dead) {
			return Verdict::kDead;
		}
		if (!a_foe.ours) {
			return Verdict::kNotOurs;
		}
		if (a_foe.onNew) {
			return Verdict::kAlready;
		}
		if (a_foe.onOther) {
			return Verdict::kBusy;
		}
		if (!a_foe.hostile) {
			return Verdict::kFriendly;
		}
		if (!a_foe.process || a_foe.talking || !a_foe.sameSpace || !(a_foe.distance <= FOE_REACH)) {
			return Verdict::kWait;
		}
		return Verdict::kTurn;
	}

	// Whether a verdict takes the NPC out of the Book.
	constexpr bool Done(Verdict a_verdict)
	{
		return a_verdict != Verdict::kWait;
	}

	constexpr std::string_view Name(Verdict a_verdict)
	{
		switch (a_verdict) {
		case Verdict::kTurn:
			return "turned on it";
		case Verdict::kWait:
			return "waits";
		case Verdict::kGone:
			return "gone";
		case Verdict::kDead:
			return "dead";
		case Verdict::kNotOurs:
			return "not ours";
		case Verdict::kAlready:
			return "on it already";
		case Verdict::kBusy:
			return "fighting another";
		case Verdict::kFriendly:
			return "not hostile to it";
		}
		return "?";
	}

	// The new stand-in can be fought: in the world with its 3D and its AI process, alive (Actor.StartCombat's native,
	// +10FBD30 ID 2251663, wants both actors alive and with a process; the task's unpack, +C4D320 ID 2229323, hands the
	// target to AIProcess::EnterCombat).
	struct Target
	{
		bool standing = true;  // there, not disabled or deleted
		bool has3D = true;
		bool process = true;
		bool dead = false;
	};

	constexpr bool Ready(const Target& a_target)
	{
		return a_target.standing && a_target.has3D && a_target.process && !a_target.dead;
	}
}
