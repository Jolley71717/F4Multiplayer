#pragma once

#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <optional>

// A friend who stands near us and is not shown (game/RemotePlayers.cpp). Kept free of the game so it can be tested.
//
// A player's report (0.20.1): a friend on the compass, acting on the world, and not drawn; three times in 25-30 h; a disconnect and
// a reload did not bring them back, a restart did. The compass goes by their newest state; what is drawn is a stand-in, and every
// way one can fail to be seen is looked for here, by that same newest state: when it says they are near us, in our space, in cells
// the engine draws, they should be seen. The ways (Why):
//   - no stand-in stands for them (placing one failed, or something kept one from being placed);
//   - it stands in a cell the engine does not draw (StandInRange.h replaces one left in such a cell; this is what is left over);
//   - its 3D never came;
//   - its 3D is culled, faded out (while they are within FADE_NEAR of us), or scaled to nothing;
//   - its 3D is a bare skeleton: no body, clothes or head on it;
//   - it is drawn somewhere else: far from where they are.
// One in a power armor frame is not looked at (its 3D is the frame's: ArmorFrames has its own watch), nor anything while a load is
// on, nor a friend whose game said it is loading, nor one whose states have stopped coming (their game stopped): that one is only
// where they were. A friend not seen for DRAW_WAIT (LOAD_WAIT while the stand-in's 3D or cell is still on the way: after it is placed, after
// a travel or a door, as its cell comes drawn, after a rebuild; and each time its 3D or cell comes or goes, the wait starts again)
// is said once, with the way; then, when a stand-in stands, it is asked to build its 3D again
// (Actor::Reset3D, what LooksMenu does after editing a face), once; still not seen that wait later it is placed again; then placed
// again plain: the default settler, without the copy of the base that wears their face and without their LooksMenu data, the two
// things a fresh stand-in takes over from the one before; then it is left as it is and said so, once, and while they stay near that
// spot and unseen a fresh one is placed again every RETRY_AFTER. When none stands and placing one has failed, the next is placed
// plain at once. Seen again for SEEN_HOLD without a break, moved on MOVED_ON from where it began, or well apart from us (APART),
// it all starts over, from a rebuild (a plain one stays plain for that friend until the next load or a new look, or until they
// move on or apart). Every fresh stand-in placed here comes from one budget per friend, FRESH_MOST an hour, that only a load or
// a new look refills; the rebuilds from another like it.
namespace StandInDraw
{
	using Clock = std::chrono::steady_clock;

	// How long a friend who should be seen gets before anything is done about it, once their stand-in's 3D is there (it fades in
	// within a second or two).
	constexpr auto DRAW_WAIT = std::chrono::seconds(5);
	// ... and while its 3D or its cell is still on the way. The engine loads a fresh stand-in's 3D in the background: on the rig's
	// two machines after fast travels it took 1.0-6.6 s (28 placements), so DRAW_WAIT alone took 4 of 6 stand-ins at one place for
	// unseen ones while they were only loading. 15 s is the bound DeferredDelete gives a load stall.
	constexpr auto LOAD_WAIT = std::chrono::seconds(15);
	// Fresh stand-ins placed for one that stayed unseen, the last of them plain, before it is left alone.
	constexpr int MAX_REPLACES = 2;
	// Seen this long without a break, the spell is over (its replaces forgotten, "shown again" said). A fresh stand-in fades in
	// as it comes, which is seen: a friend standing where the engine fades every actor out was seen for under a second after
	// each fresh stand-in, the spell started over each time, and a fresh one was placed every 12 s for as long as they stood
	// there (six in the minute before a crash, 0.29.10). Now that place takes two fresh stand-ins, the last plain, then is left.
	constexpr auto SEEN_HOLD = std::chrono::seconds(3);
	// A rebuild the engine would drop if asked now (Facts::rebuildHeld) is asked once it would not, for at most this long; then the
	// step is skipped for a fresh stand-in.
	constexpr auto REBUILD_HELD_MOST = std::chrono::seconds(10);
	// Left as it is, the friend could stay unseen for as long as both stood near (players took that for a broken mod), so it is
	// not left for good:
	//   - while they stay near the spot, a fresh stand-in is placed again every RETRY_AFTER (not rebuilt first: each retry is one
	//     placement);
	//   - once their own position (newest state, our space) is more than MOVED_ON from where it was as the spell began, all that
	//     was tried is forgotten: the engine fades actors out at spots, so a friend who walks on gets a clean slate;
	//   - and so once they are APART from us.
	// Every fresh stand-in this watch places (placed again, placed again plain, a retry) is drawn from one budget per friend:
	// FRESH_MOST in any FRESH_WINDOW. Nothing that forgets a spell refills it (seen again, moved on, apart), only a load or a new
	// look from them (Afresh): a friend pacing across the MOVED_ON line, or between two fade spots, would otherwise get a rebuild
	// and a fresh stand-in or two on every pass, the old loop again. Over budget, it is said once, then nothing until a fresh
	// one may be placed again.
	constexpr auto  RETRY_AFTER = std::chrono::seconds(60);
	constexpr int   FRESH_MOST = 10;
	constexpr auto  FRESH_WINDOW = std::chrono::hours(1);
	constexpr float MOVED_ON = 600.0f;

	// A position: where the friend belongs here (Places).
	struct Spot
	{
		float x = 0.0f;
		float y = 0.0f;
		float z = 0.0f;
	};

	constexpr float Distance2(const Spot& a_one, const Spot& a_other)
	{
		const float dx = a_one.x - a_other.x;
		const float dy = a_one.y - a_other.y;
		const float dz = a_one.z - a_other.z;
		return dx * dx + dy * dy + dz * dz;
	}

	// How far one moved on, as the log says it: the distance rounded up to a tenth, so that a move on (farther than MOVED_ON)
	// never reads as MOVED_ON itself ("moved on 600 units (more than 600)" was 600.x, rounded). In double: the float square
	// root of the least squared distance past MOVED_ON's rounds to MOVED_ON exactly.
	inline double Shown(float a_distance2)
	{
		return std::ceil(std::sqrt(static_cast<double>(a_distance2)) * 10.0) / 10.0;
	}

	// Well apart: farther than this from us, or in another space. Beyond NEAR, where nothing is looked at: one this watch acts
	// on is never apart, so forgetting can never feed a loop of fresh stand-ins.
	constexpr float APART = 3000.0f;

	constexpr bool Apart(bool a_sameSpace, float a_away)
	{
		return !a_sameSpace || a_away > APART;
	}
	// Only a friend this near (by their newest state) is looked at: well inside the cells the engine draws and the distance it
	// fades actors out at.
	constexpr float NEAR = 2500.0f;
	static_assert(APART > NEAR, "a friend this watch acts on must never count as apart");
	// A stand-in's 3D further than this from where they are is drawn somewhere else.
	constexpr float ELSEWHERE = 2000.0f;
	// A 3D faded out counts only this near: further off the engine fades actors out by the player's own actor fade setting.
	constexpr float FADE_NEAR = 800.0f;
	// A 3D scaled below this is not seen.
	constexpr float TINY = 0.05f;

	// What the game shows this frame.
	struct Facts
	{
		bool  wanted = false;       // they should be seen: near us in our space where they belong here (Places), their states still coming, no load on
		bool  theirLoad = false;    // their game said it is loading (LoadingNotice.h, for its LIMIT at most): rightly not shown
		bool  placed = false;       // a stand-in stands for them
		bool  spawnFailed = false;  // ... none, and placing one has failed since the last one stood
		bool  busy = false;         // its 3D is a power armor frame's (or it is on its way into one): not looked at
		// A rebuild asked now would be dropped by the engine: its model is still loading (modelState 1), or it has no AI process
		// or no 3D. Actor::Reset3D (+C742F0) queues task 0x19, which runs +CA2550: that returns at once with no process (+0x300)
		// or no 3D, and AIProcess::Update3dModel (+D02600) returns at once while the model loader holds the reference
		// (TESObjectREFR::modelState == 1, +2C6E60). Nothing asks again: the rebuild never came (rig batch A3, on two stand-ins
		// placed just before).
		bool  rebuildHeld = false;
		bool  cellDrawn = false;    // it is in a cell the engine draws
		bool  has3D = false;        // its 3D is loaded
		bool  culled = false;       // ... with its root culled
		float fade = 1.0f;          // ... its root's fade (0: fully transparent)
		float scale = 1.0f;         // ... its root's scale
		int   parts = 1;            // ... what hangs on its skeleton: body, clothes and head pieces
		float off = 0.0f;           // ... how far it is from where they are
		float away = 0.0f;          // how far they are from us
		bool  apart = false;        // they are well apart from us (Apart), whether wanted or not
		bool  located = false;      // where they are is known (Places, in our space)
		Spot  at{};                 // ... and is this
	};

	// Where a friend belongs in our game. That is where their newest state has them, but not for one who rides a vertibird: every
	// game flies its own bird of a flight, thousands of units apart in time, and their stand-in sits in the one here. Measured
	// from their own game's bird, a body right on its seat was taken for one drawn somewhere else, and rebuilt in flight.
	struct Places
	{
		Spot                state;   // by their newest state
		std::optional<Spot> flight;  // in the bird here that they ride, when their own game's flight of it is elsewhere (Rides::SpotInAnother)
		std::optional<Spot> seat;    // the seat their stand-in was given (Rides::SeatOf)
		std::optional<Spot> body;    // where the stand-in is: for a seated one where its 3D is drawn
		Spot                us;
		bool                sameSpace = false;
	};

	constexpr Spot Belongs(const Places& a_places)
	{
		return a_places.seat ? *a_places.seat : a_places.flight ? *a_places.flight : a_places.state;
	}

	// The facts that go by where they are.
	inline void Locate(Facts& a_facts, const Places& a_places)
	{
		const auto there = Belongs(a_places);
		a_facts.at = there;
		a_facts.located = a_places.sameSpace;
		a_facts.away = std::sqrt(Distance2(there, a_places.us));
		a_facts.off = a_places.body ? std::sqrt(Distance2(there, *a_places.body)) : 0.0f;
		a_facts.apart = Apart(a_places.sameSpace, a_facts.away);
	}

	enum class Why
	{
		kSeen,
		kNone,       // no stand-in
		kCell,       // in a cell the engine does not draw
		kNo3D,
		kCulled,
		kFaded,
		kTiny,
		kBare,       // a skeleton with nothing on it
		kElsewhere,
	};

	constexpr Why WhyNot(const Facts& a_facts)
	{
		if (!a_facts.placed) {
			return Why::kNone;
		}
		if (!a_facts.cellDrawn) {
			return Why::kCell;
		}
		if (!a_facts.has3D) {
			return Why::kNo3D;
		}
		if (a_facts.culled) {
			return Why::kCulled;
		}
		if (!(a_facts.fade > 0.0f) && a_facts.away <= FADE_NEAR) {
			return Why::kFaded;
		}
		if (!(a_facts.scale >= TINY)) {
			return Why::kTiny;
		}
		if (a_facts.parts <= 0) {
			return Why::kBare;
		}
		if (!(a_facts.off <= ELSEWHERE)) {
			return Why::kElsewhere;
		}
		return Why::kSeen;
	}

	constexpr const char* Name(Why a_why)
	{
		switch (a_why) {
		case Why::kSeen:
			return "seen";
		case Why::kNone:
			return "no stand-in stands for them";
		case Why::kCell:
			return "it is in a cell the engine does not draw";
		case Why::kNo3D:
			return "it has no 3D";
		case Why::kCulled:
			return "its 3D is culled";
		case Why::kFaded:
			return "its 3D is faded out";
		case Why::kTiny:
			return "its 3D is scaled to nothing";
		case Why::kBare:
			return "its 3D is a bare skeleton";
		case Why::kElsewhere:
			return "it is drawn somewhere else";
		}
		return "?";
	}

	// How long one unseen this way is given: a 3D or a cell still on its way gets the time a load takes, the rest DRAW_WAIT.
	constexpr Clock::duration WaitFor(Why a_why)
	{
		return a_why == Why::kNo3D || a_why == Why::kCell ? Clock::duration(LOAD_WAIT) : Clock::duration(DRAW_WAIT);
	}

	enum class Then
	{
		kNothing,
		kSay,      // none stands, for a reason of the game's or ours: said once
		kRebuild,  // ask the engine to build its 3D again
		kRebuildHeld,  // a rebuild is due but the engine would drop it now (Facts::rebuildHeld): waited for, said once
		kReplace,  // place a fresh stand-in
		kPlain,    // place a fresh one, plain (or, none standing, the next one)
		kGiveUp,   // left as it is, said once
		kRetry,        // left, and still unseen RETRY_AFTER after the last try: a fresh stand-in again
		kCapped,       // a fresh stand-in is due, but FRESH_MOST were placed in the last FRESH_WINDOW: none, said once
		kMovedOn,      // they moved more than MOVED_ON from where the spell began after something was tried: forgotten, said
		kApart,        // they moved well apart (APART) after something was tried: all of it forgotten, said
		kSeenAgain     // seen after any of the above: said once
	};

	// The newest FRESH_MOST times something was done, over every spell: at most that many in any FRESH_WINDOW.
	struct Budget
	{
		std::array<Clock::time_point, FRESH_MOST> times{};
		std::uint32_t                             count = 0;  // ever: times[count % FRESH_MOST] is the oldest once full
	};

	constexpr int InWindow(const Budget& a_budget, Clock::time_point a_now)
	{
		const auto kept = a_budget.count < static_cast<std::uint32_t>(FRESH_MOST) ? a_budget.count : static_cast<std::uint32_t>(FRESH_MOST);
		int        in = 0;
		for (std::uint32_t i = 0; i < kept; ++i) {
			in += a_now - a_budget.times[i] < FRESH_WINDOW ? 1 : 0;
		}
		return in;
	}

	constexpr bool Spend(Budget& a_budget, Clock::time_point a_now)
	{
		if (InWindow(a_budget, a_now) >= FRESH_MOST) {
			return false;
		}
		a_budget.times[a_budget.count % FRESH_MOST] = a_now;
		++a_budget.count;
		return true;
	}

	// What is kept of one friend from frame to frame.
	struct Track
	{
		bool              unseen = false;   // not seen though wanted, since unseenSince
		Clock::time_point unseenSince{};
		bool              said = false;     // none standing was said in this spell
		bool              rebuilt = false;  // this stand-in was asked to build its 3D again
		bool              heldSaid = false;  // its rebuild waited for the engine (kRebuildHeld) in this spell, since heldSince
		Clock::time_point heldSince{};
		int               replaces = 0;     // fresh stand-ins placed in this spell
		bool              plain = false;    // theirs are placed plain
		bool              gaveUp = false;   // said once
		bool              acted = false;    // something was said or done in this spell
		bool              had3D = false;    // last frame, the stand-in standing had its 3D
		bool              hadCell = false;  // ... and stood in a cell the engine draws
		bool              seeing = false;   // seen since seenSince, without a break
		Clock::time_point seenSince{};
		Clock::time_point lastTryAt{};      // when it was left as it is, or last retried
		int               retries = 0;      // fresh stand-ins placed again after it was left, in this spell
		bool              spotSet = false;  // where they were as the spell began (their own position, our space)
		Spot              spot{};
		// The fresh stand-ins this watch placed, the newest FRESH_MOST, over every spell: the budget. Only Afresh empties it.
		Budget                                    fresh;
		bool                                      capSaid = false;  // over budget was said: not again until one is placed
		// The rebuilds this watch asked for, on a budget of their own like it: each new spell (seen again, moved on, apart)
		// begins with one, and a friend pacing between fade spots would otherwise have one asked on every pass. Out of it,
		// the step is skipped.
		Budget rebuilds;
	};

	// Fresh stand-ins placed by this watch in the FRESH_WINDOW up to a_now.
	constexpr int FreshInWindow(const Track& a_track, Clock::time_point a_now)
	{
		return InWindow(a_track.fresh, a_now);
	}

	// One fresh stand-in from the budget, if there is one left.
	constexpr bool Spend(Track& a_track, Clock::time_point a_now)
	{
		if (!Spend(a_track.fresh, a_now)) {
			return false;
		}
		a_track.capSaid = false;
		return true;
	}

	// A fresh stand-in was due and the budget has none: said once, then nothing until one is placed again.
	constexpr Then OverBudget(Track& a_track)
	{
		if (a_track.capSaid) {
			return Then::kNothing;
		}
		a_track.capSaid = true;
		return Then::kCapped;
	}

	// What was tried in this spell is forgotten (seen again, moved on, apart): the steps may be taken again, from the rebuild
	// (the stand-in standing was asked once, or placed by a retry, in a spell that is over). The budgets are not refilled.
	constexpr void Forget(Track& a_track)
	{
		a_track.said = false;
		a_track.replaces = 0;
		a_track.gaveUp = false;
		a_track.retries = 0;
		a_track.spotSet = false;
		a_track.rebuilt = false;
		a_track.heldSaid = false;
	}

	// Whether the root is to be shown as the rebuild is asked for (Then::kRebuild): it is unseen because its root is culled. The
	// engine rebuilds a stand-in's 3D under the same root object and leaves the root's own cull as it was. Face::Rebuild's
	// Actor::Reset3D (+C742F0, ID 2229913) runs +CA2550 (2230341) at once, which asks AIProcess::Update3dModel (+D02600,
	// 2231882) for flags 0x17. Bit 0x4 sends +D27280 (2232144) to queue an AIProcess::PendingActorHeadData (vtable +256AAC0)
	// and return, the root untouched. Its finish (+D2E520, 2232247) runs +D27280 again with flags & 0x113. Without bit 0x20 it
	// never takes the root away (Set3D(nullptr) through vtable slot 0x88, then TESObjectCELL::AttachReference3D), and on the
	// root the reference already has (its Get3D) it clears only flag bit 30. Nothing on that path calls NiAVObject::SetAppCulled
	// (+16C86C0, 2270107, flag bit 0). So the root is the same object before and after, and shown now it stays shown. It used to
	// be shown when the rebuild was seen to come in (DeferredDelete::SeeTree), but a plain stand-in's rebuild gives no sign the
	// watch sees, though its tree (69 nodes on the rig) is well within the walk. Its root stayed culled for 37 s, until a fresh
	// stand-in.
	constexpr bool ShowAtRebuild(const Facts& a_facts)
	{
		return WhyNot(a_facts) == Why::kCulled;
	}

	// A new stand-in was placed for them: watched afresh; the spell's replaces are kept until one is seen for SEEN_HOLD. One
	// placed after the spell was left (a retry) is not asked to rebuild first: the next retry replaces it.
	constexpr void Placed(Track& a_track)
	{
		a_track.seeing = false;
		a_track.unseen = false;
		a_track.rebuilt = a_track.gaveUp;
		a_track.heldSaid = false;
		a_track.had3D = false;
		a_track.hadCell = false;
	}

	// A load, or a new look from them: their own face and data get their chance again, and the budget is full again.
	constexpr void Afresh(Track& a_track)
	{
		a_track = {};
	}

	// Everything tried forgotten, plain included, the budget kept (the dev's `standindraw off`, `rebuildfaces`): nothing but a
	// load or a new look from them refills it.
	constexpr void Restart(Track& a_track)
	{
		const auto fresh = a_track.fresh;
		const auto rebuilds = a_track.rebuilds;
		const auto capSaid = a_track.capSaid;
		a_track = {};
		a_track.fresh = fresh;
		a_track.rebuilds = rebuilds;
		a_track.capSaid = capSaid;
	}

	constexpr Then Frame(Track& a_track, const Facts& a_facts, Clock::time_point a_now)
	{
		// Its 3D came or went, or its cell came drawn or went: what it is now gets a wait of its own, from now. A 3D that came
		// may still be fading in or getting its clothes and head; a cell that came drawn only now starts loading the 3D in it. (A 3D
		// that kept coming and going would keep the wait from ending: shown half the time, it is not what this watch is for.)
		const bool changed = a_facts.placed && (a_facts.has3D != a_track.had3D || a_facts.cellDrawn != a_track.hadCell);
		a_track.had3D = a_facts.placed && a_facts.has3D;
		a_track.hadCell = a_facts.placed && a_facts.cellDrawn;
		// Well apart after fresh stand-ins were tried: forgotten, so a friend left unseen at one spot is tried afresh elsewhere.
		if (a_facts.apart && (a_track.replaces > 0 || a_track.gaveUp)) {
			Forget(a_track);
			a_track.plain = false;  // not shown at a spot says nothing of their face or body: theirs again
			a_track.acted = false;
			a_track.unseen = false;
			a_track.seeing = false;
			return Then::kApart;
		}
		// Moved on from where the spell began: forgotten (said only when fresh stand-ins were tried), and the next spell begins
		// where they are now. The unseen wait runs on (a friend running while unseen is not given a new wait every MOVED_ON),
		// and what was done is still owed its "shown again" (a rebuild, say). When fresh stand-ins were tried, plain goes too:
		// a plain stand-in placed at a spot where every stand-in fades proved nothing about their face or body data, and they
		// stayed the default settler for the rest of the session (rig batch 2). Plain from a spell that ended seen (a plain one
		// shown where theirs was not) is kept through a move on with nothing tried since.
		if (a_facts.located && a_track.spotSet && Distance2(a_facts.at, a_track.spot) > MOVED_ON * MOVED_ON) {
			const bool tried = a_track.replaces > 0 || a_track.gaveUp;
			const bool rebuilt = a_track.rebuilt;
			Forget(a_track);
			if (tried) {
				a_track.plain = false;
			} else {
				a_track.rebuilt = rebuilt;  // nothing but a rebuild in it: the spell runs on, its next step the fresh stand-in
			}
			a_track.spotSet = true;
			a_track.spot = a_facts.at;
			return tried ? Then::kMovedOn : Then::kNothing;
		}
		if (!a_facts.wanted || a_facts.theirLoad || (a_facts.placed && a_facts.busy)) {
			a_track.unseen = false;  // not looked at: looked at afresh when they should be seen again
			a_track.seeing = false;
			return Then::kNothing;
		}
		if (WhyNot(a_facts) == Why::kSeen) {
			a_track.unseen = false;
			if (!a_track.seeing) {
				a_track.seeing = true;
				a_track.seenSince = a_now;
			}
			if (a_now - a_track.seenSince < SEEN_HOLD) {
				return Then::kNothing;
			}
			Forget(a_track);
			if (a_track.acted) {
				a_track.acted = false;
				return Then::kSeenAgain;
			}
			return Then::kNothing;
		}
		a_track.seeing = false;
		if (a_facts.located && !a_track.spotSet) {
			a_track.spotSet = true;
			a_track.spot = a_facts.at;
		}
		if (!a_track.unseen || changed) {
			a_track.unseen = true;
			a_track.unseenSince = a_now;
			return Then::kNothing;
		}
		if (a_now - a_track.unseenSince < WaitFor(WhyNot(a_facts))) {
			return Then::kNothing;
		}
		// Faded out (the engine's actor fade, which RemotePlayers' KeepShown ends): said once and nothing more. A rebuild queues a
		// 3D reset and a fresh stand-in's 3D starts the same fade in from 0 (+C85560, StandInFade.h), so neither mends it, and a
		// faded stand-in rebuilt or placed again preceded a job thread walking its freed 3D.
		if (a_facts.placed && WhyNot(a_facts) == Why::kFaded) {
			if (a_track.said) {
				return Then::kNothing;
			}
			a_track.said = true;
			a_track.acted = true;
			return Then::kSay;
		}
		if (!a_facts.placed) {
			// Nothing to rebuild or replace. Placing failed: the next is tried plain. Else it is said, once.
			if (a_facts.spawnFailed && !a_track.plain) {
				if (!Spend(a_track, a_now)) {
					return OverBudget(a_track);
				}
				a_track.plain = true;
				a_track.unseenSince = a_now;
				a_track.acted = true;
				return Then::kPlain;
			}
			if (a_track.said) {
				return Then::kNothing;
			}
			a_track.said = true;
			a_track.acted = true;
			return Then::kSay;
		}
		if (!a_track.rebuilt && a_facts.rebuildHeld) {
			if (!a_track.heldSaid) {
				a_track.heldSaid = true;
				a_track.heldSince = a_now;
				a_track.acted = true;
				return Then::kRebuildHeld;
			}
			if (a_now - a_track.heldSince < REBUILD_HELD_MOST) {
				return Then::kNothing;
			}
			a_track.rebuilt = true;  // held too long: no rebuild asked, straight on to a fresh stand-in
		}
		if (!a_track.rebuilt) {
			a_track.rebuilt = true;
			if (Spend(a_track.rebuilds, a_now)) {  // out of the rebuilds' budget: straight on to a fresh one
				a_track.unseenSince = a_now;        // the rebuild gets its own wait (LOAD_WAIT while the new 3D loads)
				a_track.acted = true;
				return Then::kRebuild;
			}
		}
		if (a_track.replaces < MAX_REPLACES) {
			if (!Spend(a_track, a_now)) {
				return OverBudget(a_track);
			}
			++a_track.replaces;
			if (a_track.replaces == MAX_REPLACES && !a_track.plain) {
				a_track.plain = true;
				a_track.acted = true;
				return Then::kPlain;
			}
			a_track.acted = true;
			return Then::kReplace;
		}
		if (a_track.gaveUp) {
			if (a_now - a_track.lastTryAt < RETRY_AFTER) {
				return Then::kNothing;
			}
			if (!Spend(a_track, a_now)) {
				return OverBudget(a_track);
			}
			++a_track.retries;
			a_track.lastTryAt = a_now;
			a_track.unseenSince = a_now;
			a_track.acted = true;
			return Then::kRetry;
		}
		a_track.gaveUp = true;
		a_track.lastTryAt = a_now;
		return Then::kGiveUp;
	}
}
