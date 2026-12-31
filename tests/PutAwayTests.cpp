#include "Test.h"
#include "game/PutAway.h"

#include <map>
#include <set>
#include <vector>

// A friend's own pieces at a settlement the host owns, put away for the session (src/game/PutAway.h): which pieces count,
// what the engine is told and when again, and what is shown again.
namespace
{
	using PutAway::Away;
	using PutAway::Piece;

	constexpr std::uint32_t SANCTUARY = 0x000250FE;
	constexpr std::uint32_t RED_ROCKET = 0x00020A30;

	Piece Wall(std::uint32_t a_ref, std::uint32_t a_bench = SANCTUARY)
	{
		return { .ref = a_ref, .bench = a_bench, .buildable = true };
	}
}

TEST("put away: only a friend's game in a session under the rule, with the switch on, puts anything away")
{
	CHECK(PutAway::Active(true, true));
	CHECK(!PutAway::Active(false, true));  // the local switch
	CHECK(!PutAway::Active(true, false));  // the host's game, no session, the rule off or the host gone
}

TEST("put away: a piece built before the session at a host's workbench counts; anything else stands")
{
	CHECK(PutAway::Eligible(Wall(0xFF000F38), true));
	CHECK(!PutAway::Eligible(Wall(0xFF000F38), false));  // the workbench is not the host's
	auto copy = Wall(0xFF000F39);
	copy.copy = true;  // the host's piece, our copy of it
	CHECK(!PutAway::Eligible(copy, true));
	auto scrapped = Wall(0xFF000F3A);
	scrapped.off = true;
	CHECK(!PutAway::Eligible(scrapped, true));
	auto world = Wall(0x0001ABCD);  // the settlement's own, in every game
	CHECK(!PutAway::Eligible(world, true));
	auto unbuildable = Wall(0xFF000F3B);
	unbuildable.buildable = false;
	CHECK(!PutAway::Eligible(unbuildable, true));
	auto unlinked = Wall(0xFF000F3C, 0);
	CHECK(!PutAway::Eligible(unlinked, true));
	auto made = Wall(0xFF000F3D);
	made.madeNow = true;  // built in the session (the host was away): it stands
	CHECK(!PutAway::Eligible(made, true));
}

TEST("put away: the engine is told once for each 3D, and again when the piece's 3D is made anew")
{
	Away away;
	away.Begin();
	CHECK(away.Want(0xFF000001, SANCTUARY, 0x1000));
	CHECK(!away.Want(0xFF000002, SANCTUARY, 0));  // its cell is not loaded: kept, nothing to tell
	away.End(std::vector<std::uint32_t>{ SANCTUARY }, { SANCTUARY });
	CHECK(away.Has(0xFF000001));
	CHECK(away.Has(0xFF000002));
	away.Begin();
	CHECK(!away.Want(0xFF000001, SANCTUARY, 0x1000));  // the same 3D: no new call
	CHECK(away.Want(0xFF000002, SANCTUARY, 0x2000));   // loaded since
	away.End(std::vector<std::uint32_t>{ SANCTUARY }, { SANCTUARY });
	away.Begin();
	CHECK(away.Want(0xFF000001, SANCTUARY, 0x3000));  // the engine made its 3D anew
	CHECK(!away.Want(0xFF000002, SANCTUARY, 0x2000));
	CHECK(away.End(std::vector<std::uint32_t>{ SANCTUARY }, { SANCTUARY }).empty());
	CHECK(away.Size() == 2);
}

TEST("put away: a piece the workbench no longer lists is shown again; one whose workbench was not read stays")
{
	Away away;
	away.Begin();
	away.Want(0xFF000001, SANCTUARY, 0x1000);
	away.Want(0xFF000002, RED_ROCKET, 0x2000);
	away.End(std::vector<std::uint32_t>{ SANCTUARY, RED_ROCKET }, { RED_ROCKET, SANCTUARY });
	away.Begin();
	away.Want(0xFF000002, RED_ROCKET, 0x2000);  // Red Rocket's list only (Sanctuary's was read and no longer names the first)
	auto shown = away.End(std::vector<std::uint32_t>{ SANCTUARY, RED_ROCKET }, { RED_ROCKET, SANCTUARY });
	REQUIRE(shown.size() == 1);
	CHECK(shown[0].ref == 0xFF000001);
	CHECK(shown[0].root == 0x1000);  // the 3D the engine was told about, for the collision to be switched on again
	CHECK(!away.Has(0xFF000001));
	away.Begin();  // Red Rocket's workbench is not loaded this round: its pieces stay as they are
	shown = away.End(std::vector<std::uint32_t>{ SANCTUARY }, { RED_ROCKET, SANCTUARY });
	CHECK(shown.empty());
	CHECK(away.Has(0xFF000002));
}

TEST("put away: a workbench that stops being the host's shows its pieces again")
{
	Away away;
	away.Begin();
	away.Want(0xFF000001, SANCTUARY, 0x1000);
	away.Want(0xFF000002, RED_ROCKET, 0x2000);
	away.End(std::vector<std::uint32_t>{ SANCTUARY, RED_ROCKET }, { RED_ROCKET, SANCTUARY });
	away.Begin();  // the host lost Sanctuary
	away.Want(0xFF000002, RED_ROCKET, 0x2000);
	const auto shown = away.End(std::vector<std::uint32_t>{ RED_ROCKET }, { RED_ROCKET });
	REQUIRE(shown.size() == 1);
	CHECK(shown[0].ref == 0xFF000001);
	CHECK(shown[0].bench == SANCTUARY);
	// ...and gets it back: put away again, the engine told again
	away.Begin();
	CHECK(away.Want(0xFF000001, SANCTUARY, 0x1000));
}

TEST("put away: leaving the session shows everything, each once")
{
	Away away;
	away.Begin();
	away.Want(0xFF000003, SANCTUARY, 0x3000);
	away.Want(0xFF000001, SANCTUARY, 0x1000);
	away.End(std::vector<std::uint32_t>{ SANCTUARY }, { SANCTUARY });
	const auto all = away.All();
	REQUIRE(all.size() == 2);
	CHECK(all[0].ref == 0xFF000001);
	CHECK(all[1].ref == 0xFF000003);
	CHECK(away.Size() == 0);
	CHECK(away.All().empty());
	CHECK(!away.Has(0xFF000001));
}

TEST("put away: the count at each workbench is said once, and again when it changes")
{
	Away away;
	away.Begin();
	away.Want(0xFF000001, SANCTUARY, 0x1000);
	away.Want(0xFF000002, SANCTUARY, 0x2000);
	away.Want(0xFF000003, SANCTUARY, 0);  // not loaded: not counted
	away.End(std::vector<std::uint32_t>{ SANCTUARY }, { SANCTUARY });
	auto said = away.Changed();
	REQUIRE(said.size() == 1);
	CHECK(said[0].first == SANCTUARY);
	CHECK(said[0].second == 2);
	CHECK(away.At(SANCTUARY) == 2);
	CHECK(away.Changed().empty());
	away.Begin();
	away.Want(0xFF000001, SANCTUARY, 0x1000);
	away.Want(0xFF000002, SANCTUARY, 0x2000);
	away.Want(0xFF000003, SANCTUARY, 0x3000);
	away.End(std::vector<std::uint32_t>{ SANCTUARY }, { SANCTUARY });
	said = away.Changed();
	REQUIRE(said.size() == 1);
	CHECK(said[0].second == 3);
	away.All();
	CHECK(away.Changed().empty());
}

// ---- Our own settlers made at run time at the host's settlements (PutAway::Settlers) ----

namespace
{
	using PutAway::SettlerDo;
	using PutAway::SettlerFacts;
	using PutAway::SettlerKeep;
	using PutAway::Settlers;

	constexpr std::uint32_t CASTLE = 0x0009B1A3;

	// A recruit our own beacon brought to the host's Sanctuary (WorkshopParentScript.CreateActor, AddActorToWorkshop), a
	// persistent reference (an alias holds it) in an attached cell.
	SettlerFacts Recruit(std::uint32_t a_bench = SANCTUARY)
	{
		return { .runtime = true, .bench = a_bench, .hostOwns = true, .alive = true, .commandable = true, .persistent = true, .attached = true };
	}

	// The engine's side of the flag work, as WorkshopSync's SettlerFlags does it on the references: each one's disabled flag.
	struct FakeFlags
	{
		std::map<std::uint32_t, bool> off;
		std::vector<std::uint32_t>    cleared, set;

		bool Disabled(std::uint32_t a_ref) const { return off.contains(a_ref) && off.at(a_ref); }
		void ClearDisabled(std::uint32_t a_ref)
		{
			off[a_ref] = false;
			cleared.push_back(a_ref);
		}
		void SetDisabled(std::uint32_t a_ref)
		{
			off[a_ref] = true;
			set.push_back(a_ref);
		}
	};

	// Puts a_ref away at a_bench and lets our disable land (the flag seen on at the next look).
	void PutAwayLanded(Settlers& a_away, FakeFlags& a_flags, std::uint32_t a_ref, std::uint32_t a_bench)
	{
		a_away.Begin();
		CHECK(a_away.Judge(a_ref, a_bench, a_flags.Disabled(a_ref), false) == SettlerDo::kPutAway);
		a_flags.off[a_ref] = true;
		a_away.Begin();
		CHECK(a_away.Judge(a_ref, a_bench, true, false) == SettlerDo::kNone);
	}
}

TEST("put away settlers: one that waits to be put away is never the session's, whatever holds it up; one that never goes is shared as before")
{
	// The Castle's siege (rig, 2026-12-21): the friend's own Defenders fought mirelurks, so they waited, and were shared.
	CHECK(PutAway::SettlerAwaits(Recruit(CASTLE)));
	auto detached = Recruit();
	detached.attached = false;  // not to be put away this moment, but still one of them
	CHECK(PutAway::SettlerAwaits(detached));
	auto unlinked = Recruit();
	unlinked.bench = 0;  // not linked to the workbench yet: shared if it fights, and let go once linked
	CHECK(!PutAway::SettlerAwaits(unlinked));
	auto temporary = Recruit();
	temporary.persistent = false;  // left standing for good
	CHECK(!PutAway::SettlerAwaits(temporary));
	auto own = Recruit();
	own.hostOwns = false;
	CHECK(!PutAway::SettlerAwaits(own));
	auto companion = Recruit();
	companion.companion = true;
	CHECK(!PutAway::SettlerAwaits(companion));
}

TEST("put away settlers: one that waits is said once, and once more when it gets into a fight after it was said as calm")
{
	using Say = PutAway::Awaiting::Say;
	PutAway::Awaiting said;
	CHECK(said.Note(0xFF000001, false) == Say::kFirst);
	CHECK(said.Note(0xFF000001, false) == Say::kNothing);
	CHECK(said.Note(0xFF000001, true) == Say::kFight);
	CHECK(said.Note(0xFF000001, false) == Say::kNothing);
	CHECK(said.Note(0xFF000001, true) == Say::kNothing);
	CHECK(said.Note(0xFF000002, true) == Say::kFirst);  // in a fight as it appears: its first line says so
	CHECK(said.Note(0xFF000002, true) == Say::kNothing);
	CHECK(said.Size() == 2);
	said.Clear();
	CHECK(said.Note(0xFF000001, true) == Say::kFirst);
}

TEST("put away settlers: a fight holds one up only where our player may see it; a talk or a command always")
{
	CHECK(!PutAway::SettlerBusy(false, false, true));  // calm: goes in plain sight
	CHECK(PutAway::SettlerBusy(false, true, true));    // never taken out of a fight they watch
	CHECK(!PutAway::SettlerBusy(false, true, false));
	CHECK(PutAway::SettlerBusy(true, false, false));
	CHECK(PutAway::SettlerBusy(true, true, false));

	constexpr float FAR = 3000.0f;
	CHECK(PutAway::SettlerSeen(FAR, 0.5f, 0.5f, 0.9f));
	CHECK(PutAway::SettlerSeen(FAR, -0.1f, 0.5f, 0.9f));   // its spot just past the edge: an arm may show
	CHECK(!PutAway::SettlerSeen(FAR, -0.3f, 0.5f, 0.9f));
	CHECK(!PutAway::SettlerSeen(FAR, 0.5f, 1.4f, 0.9f));
	CHECK(!PutAway::SettlerSeen(FAR, 0.5f, 0.5f, 1.2f));   // behind the camera
	CHECK(!PutAway::SettlerSeen(FAR, 0.5f, 0.5f, -0.1f));
	CHECK(PutAway::SettlerSeen(500.0f, 0.5f, 0.5f, 1.2f));  // behind the player but close: a turn shows it
}

TEST("put away settlers: our own runtime settler at the host's settlement goes; the host's, a plugin's and the rest stand")
{
	CHECK(PutAway::SettlerEligible(Recruit()));
	CHECK(PutAway::SettlerEligible(Recruit(CASTLE)));  // the Castle siege's Defenders our own run of it made at its 10
	auto plugin = Recruit();
	plugin.runtime = false;  // Sturges, Codsworth: the same in every game, NpcSync runs them
	CHECK(!PutAway::SettlerEligible(plugin));
	auto copy = Recruit();
	copy.theirs = true;  // our copy of the host's recruit (a settler spawn), a stand-in, our copy of a friend's piece
	CHECK(!PutAway::SettlerEligible(copy));
	auto ownSettlement = Recruit();
	ownSettlement.hostOwns = false;  // a settlement the host doesn't own: ours, as before
	CHECK(!PutAway::SettlerEligible(ownSettlement));
	auto unlinked = Recruit(0);
	CHECK(!PutAway::SettlerEligible(unlinked));
	auto dead = Recruit();
	dead.alive = false;
	CHECK(!PutAway::SettlerEligible(dead));
	auto companion = Recruit();
	companion.companion = true;
	CHECK(!PutAway::SettlerEligible(companion));
	auto brahmin = Recruit();
	brahmin.commandable = false;  // neither a settler nor an animal of the settlement's: a pack brahmin, one a vendor leads
	CHECK(!PutAway::SettlerEligible(brahmin));
	CHECK(!PutAway::SettlerAwaits(brahmin));
	auto rack = Recruit();
	rack.rack = true;  // an armor rack: an actor workshop mode builds
	CHECK(!PutAway::SettlerEligible(rack));
}

TEST("put away robots: our own robot from before the session goes; one that was our companion or was made in it stands")
{
	auto robot = Recruit();
	robot.robot = true;
	CHECK(PutAway::SettlerEligible(robot));
	CHECK(PutAway::SettlerAwaits(robot));
	auto follows = robot;
	follows.companion = true;
	CHECK(!PutAway::SettlerEligible(follows));
	CHECK(!PutAway::SettlerAwaits(follows));
	auto dismissed = robot;
	dismissed.wasCompanion = true;  // our player may want it back at any time
	CHECK(!PutAway::SettlerEligible(dismissed));
	CHECK(!PutAway::SettlerAwaits(dismissed));  // shared as any companion made at run time
	auto made = robot;
	made.madeNow = true;
	CHECK(!PutAway::SettlerEligible(made));
	CHECK(!PutAway::SettlerAwaits(made));
}

TEST("put away: one that dropped something, or switches others with it, is never disabled: a settler and a robot")
{
	for (const bool robot : { false, true }) {
		auto one = Recruit();
		one.robot = robot;
		CHECK(PutAway::SettlerEligible(one));
		auto dropped = one;
		dropped.dropped = true;  // the disable would delete the weapon it dropped from our world
		CHECK(!PutAway::SettlerEligible(dropped));
		CHECK(PutAway::SettlerAwaits(dropped));  // still nothing of the session's: it dropped it in a fight
		auto switches = one;
		switches.switches = true;
		CHECK(!PutAway::SettlerEligible(switches));
		CHECK(!PutAway::SettlerAwaits(switches));  // never put away: shared as any NPC
	}
}

TEST("put away animals: our own brahmin at the host's settlement goes as a settler does, under the same guards")
{
	auto brahmin = Recruit();
	brahmin.commandable = false;
	brahmin.animal = true;
	CHECK(PutAway::SettlerEligible(brahmin));
	CHECK(PutAway::SettlerAwaits(brahmin));
	const auto stays = [&](auto a_change) {
		auto one = brahmin;
		a_change(one);
		return !PutAway::SettlerEligible(one);
	};
	CHECK(stays([](SettlerFacts& a_one) { a_one.runtime = false; }));
	CHECK(stays([](SettlerFacts& a_one) { a_one.theirs = true; }));  // our copy of the host's
	CHECK(stays([](SettlerFacts& a_one) { a_one.hostOwns = false; }));
	CHECK(stays([](SettlerFacts& a_one) { a_one.alive = false; }));
	CHECK(stays([](SettlerFacts& a_one) { a_one.companion = true; }));
	CHECK(stays([](SettlerFacts& a_one) { a_one.persistent = false; }));
	CHECK(stays([](SettlerFacts& a_one) { a_one.attached = false; }));
	CHECK(stays([](SettlerFacts& a_one) { a_one.dropped = true; }));
	CHECK(stays([](SettlerFacts& a_one) { a_one.switches = true; }));
}

TEST("put away animals: one put away stays so as it turns hostile and calm again")
{
	Settlers  away;
	FakeFlags flags;
	PutAwayLanded(away, flags, 0xFF000009, SANCTUARY);
	for (const bool fights : { true, false, true, false }) {
		away.Begin();
		CHECK(away.Judge(0xFF000009, SANCTUARY, flags.Disabled(0xFF000009), PutAway::SettlerBusy(false, fights, true)) == SettlerDo::kNone);
		CHECK(away.End(std::vector{ SANCTUARY }, { SANCTUARY }).empty());
	}
	CHECK(away.Has(0xFF000009));
}

TEST("put away turrets: our own goes only where the host's copy of it stands, and never one with power or made now")
{
	auto turret = Recruit();
	turret.turret = true;
	turret.commandable = false;
	turret.covered = true;
	CHECK(PutAway::SettlerEligible(turret));
	CHECK(PutAway::SettlerAwaits(turret));
	auto alone = turret;
	alone.covered = false;  // as a wall the host's settlement has nothing for
	CHECK(!PutAway::SettlerEligible(alone));
	CHECK(!PutAway::SettlerAwaits(alone));
	auto wired = turret;
	wired.powered = true;
	CHECK(!PutAway::SettlerEligible(wired));
	auto made = turret;
	made.madeNow = true;  // waits for the host, or was kept as ours while the host was away
	CHECK(!PutAway::SettlerEligible(made));
	auto temporary = turret;
	temporary.persistent = false;  // the game makes it persistent only now and then: we hold it while it is put away
	CHECK(PutAway::SettlerEligible(temporary));
	CHECK(PutAway::SettlerAwaits(temporary));
	temporary.attached = false;
	CHECK(!PutAway::SettlerEligible(temporary));
	auto refused = turret;
	refused.stands = true;  // the engine didn't keep it for us
	CHECK(!PutAway::SettlerEligible(refused));
	CHECK(!PutAway::SettlerAwaits(refused));
}

namespace
{
	// References as the engine keeps them: persistent while the game or we hold one, Enable landing at once or later.
	struct FakeKeeper
	{
		std::set<std::uint32_t>      games, ours, off, gone, refuses;
		std::map<std::uint32_t, int> letGo;

		void Hold(std::uint32_t a_ref)
		{
			if (!refuses.contains(a_ref)) {
				ours.insert(a_ref);
			}
		}
		void LetGo(std::uint32_t a_ref)
		{
			CHECK(!off.contains(a_ref) || games.contains(a_ref));
			ours.erase(a_ref);
			++letGo[a_ref];
		}
		bool Persistent(std::uint32_t a_ref) const { return games.contains(a_ref) || ours.contains(a_ref); }
		bool Disabled(std::uint32_t a_ref) const { return off.contains(a_ref); }
		bool Gone(std::uint32_t a_ref) const { return gone.contains(a_ref); }
	};
}

TEST("put away turrets: one whose persistent flag comes and goes is put away once and shown once")
{
	constexpr std::uint32_t TURRET = 0xFF000F40;
	Settlers                away;
	PutAway::Holds          holds;
	FakeKeeper              engine;
	int                     putAway = 0;
	int                     shown = 0;
	const auto              show = [&](const std::vector<PutAway::SettlerRelease>& a_these) {
		for (const auto& one : a_these) {
			engine.off.erase(one.ref);
			++shown;
			holds.Release(one.ref, !one.enable, engine);
		}
	};
	for (int look = 0; look < 40; ++look) {
		look % 3 == 0 ? (void)engine.games.erase(TURRET) : (void)engine.games.insert(TURRET);  // something of the game's own
		for (const auto ref : away.Refs()) {
			if (PutAway::Keep(true, false, engine.Persistent(ref), true) != SettlerKeep::kKeep) {
				if (const auto one = away.Drop(ref)) {
					show({ *one });
				}
			}
		}
		away.Begin();
		if (away.Judge(TURRET, SANCTUARY, engine.Disabled(TURRET), false) == SettlerDo::kPutAway) {
			CHECK(holds.Take(TURRET, engine));
			engine.off.insert(TURRET);
			++putAway;
		}
		show(away.End(std::vector<std::uint32_t>{ SANCTUARY }, { SANCTUARY }));
	}
	CHECK(putAway == 1);
	CHECK(shown == 0);
	engine.games.clear();
	show(away.All());
	CHECK(shown == 1);
	CHECK(engine.letGo[TURRET] == 1);
	CHECK(!engine.Persistent(TURRET));
	CHECK(holds.Size() == 0);
}

TEST("put away turrets: our hold goes exactly once, however one is let go, and only once it is enabled")
{
	PutAway::Holds holds;
	FakeKeeper     engine;
	const auto     none = [](std::uint32_t) { return false; };
	for (std::uint32_t ref = 1; ref <= 5; ++ref) {
		CHECK(holds.Take(ref, engine));
		engine.off.insert(ref);
	}
	// Shown again, its Enable landed at once.
	engine.off.erase(1);
	CHECK(holds.Release(1, false, engine));
	CHECK(!holds.Release(1, false, engine));
	CHECK(engine.letGo[1] == 1);
	// Its Enable lands a moment later: held until then.
	CHECK(!holds.Release(2, false, engine));
	holds.Check(engine, none);
	CHECK(holds.Waiting() == 1);
	CHECK(engine.letGo[2] == 0);
	engine.off.erase(2);
	holds.Check(engine, none);
	holds.Check(engine, none);
	CHECK(engine.letGo[2] == 1);
	CHECK(holds.Waiting() == 0);
	// Left as the game's own disable: still disabled, and let go of at once.
	engine.games.insert(3);
	CHECK(holds.Release(3, true, engine));
	CHECK(engine.letGo[3] == 1);
	// Gone: nothing to let go of.
	engine.gone.insert(4);
	CHECK(!holds.Release(4, false, engine));
	CHECK(!holds.Has(4));
	CHECK(engine.letGo[4] == 0);
	// Its Enable never landed, as the game disabled it again.
	CHECK(!holds.Release(5, false, engine));
	engine.games.insert(5);
	holds.Check(engine, [](std::uint32_t a_ref) { return a_ref == 5; });
	CHECK(engine.letGo[5] == 1);
	CHECK(holds.Size() == 0);
}

TEST("put away turrets: let go while our disable was queued, the hold stays until that has landed and is undone")
{
	Settlers       away;
	PutAway::Holds holds;
	FakeKeeper     engine;
	away.Begin();
	CHECK(away.Judge(7, SANCTUARY, false, false) == SettlerDo::kPutAway);
	CHECK(holds.Take(7, engine));
	CHECK(away.All().empty());
	CHECK(away.Landed(engine).empty());
	CHECK(holds.Has(7));
	engine.off.insert(7);
	const auto landed = away.Landed(engine);
	REQUIRE(landed.size() == 1);
	engine.off.erase(7);
	CHECK(holds.Release(7, !landed[0].enable, engine));
	CHECK(engine.letGo[7] == 1);
}

TEST("put away turrets: put away again before its Enable landed, it keeps the hold it has")
{
	PutAway::Holds holds;
	FakeKeeper     engine;
	CHECK(holds.Take(8, engine));
	engine.off.insert(8);
	CHECK(!holds.Release(8, false, engine));
	CHECK(holds.Take(8, engine));
	CHECK(holds.Waiting() == 0);
	CHECK(engine.letGo[8] == 0);
}

TEST("put away turrets: one the engine doesn't keep stands, and is not asked for again in the session")
{
	Settlers       away;
	PutAway::Holds holds;
	FakeKeeper     engine;
	engine.refuses.insert(9);
	away.Begin();
	CHECK(away.Judge(9, SANCTUARY, false, false) == SettlerDo::kPutAway);
	CHECK(!holds.Take(9, engine));
	away.Refused(9);
	CHECK(!away.Has(9));
	CHECK(holds.Size() == 0);
	CHECK(away.Stands(9));
	away.Begin();
	CHECK(away.Judge(9, SANCTUARY, false, false) == SettlerDo::kNone);
	away.Forget();  // a load in the session
	CHECK(away.Judge(9, SANCTUARY, false, false) == SettlerDo::kNone);
	away.Left();  // the next session asks again
	CHECK(away.Judge(9, SANCTUARY, false, false) == SettlerDo::kPutAway);
	// One we held that turned temporary all the same (somebody forced it): shown again, and left standing too.
	CHECK(away.LeaveStanding(9));
	CHECK(!away.LeaveStanding(9));  // said once
	away.Begin();
	CHECK(away.Judge(9, SANCTUARY, true, false) == SettlerDo::kNone);
	CHECK(away.Drop(9).has_value());
	CHECK(away.Judge(9, SANCTUARY, false, false) == SettlerDo::kNone);
}

TEST("put away turrets: one to go gives its spot to the host's copy; one that stays stands for it")
{
	auto turret = Recruit();
	turret.turret = true;
	turret.commandable = false;  // no copy there yet
	CHECK(PutAway::Yields(turret));
	const auto stays = [&](auto a_change) {
		auto one = turret;
		a_change(one);
		return !PutAway::Yields(one);
	};
	CHECK(stays([](SettlerFacts& a_one) { a_one.powered = true; }));
	CHECK(stays([](SettlerFacts& a_one) { a_one.madeNow = true; }));
	CHECK(stays([](SettlerFacts& a_one) { a_one.stands = true; }));
	CHECK(!stays([](SettlerFacts& a_one) { a_one.persistent = false; }));  // we hold it
	CHECK(stays([](SettlerFacts& a_one) { a_one.dropped = true; }));
	CHECK(stays([](SettlerFacts& a_one) { a_one.switches = true; }));
	CHECK(stays([](SettlerFacts& a_one) { a_one.hostOwns = false; }));
	CHECK(!PutAway::Yields(Recruit()));  // no settler stands for a piece
}

TEST("put away robots: those at a workbench at the first look were there before the session, later ones were made in it")
{
	PutAway::RobotsBefore robots;
	CHECK(!robots.Has(SANCTUARY, 0xFF000001, 11));  // not looked at yet: not judged
	robots.Look(SANCTUARY, { { 0xFF000001, 11 } });
	CHECK(robots.Has(SANCTUARY, 0xFF000001, 11));
	CHECK(!robots.Has(RED_ROCKET, 0xFF000001, 11));
	robots.Look(SANCTUARY, { { 0xFF000001, 11 }, { 0xFF000002, 12 } });  // the friend made one
	CHECK(robots.Has(SANCTUARY, 0xFF000001, 11));
	CHECK(!robots.Has(SANCTUARY, 0xFF000002, 12));
	// The first look at another workbench (the host claimed it since) takes what stands there then.
	robots.Look(RED_ROCKET, { { 0xFF000003, 13 } });
	CHECK(robots.Has(RED_ROCKET, 0xFF000003, 13));
	// The first one's id on another robot.
	CHECK(!robots.Has(SANCTUARY, 0xFF000001, 14));
	// A workbench with none at the first look was looked at all the same.
	robots.Look(CASTLE, {});
	robots.Look(CASTLE, { { 0xFF000004, 15 } });
	CHECK(!robots.Has(CASTLE, 0xFF000004, 15));
}

TEST("put away robots: a load in the session keeps what was made in it standing; leaving forgets it")
{
	PutAway::RobotsBefore robots;
	robots.Look(SANCTUARY, { { 0xFF000001, 11 } });
	robots.Look(SANCTUARY, { { 0xFF000001, 11 }, { 0xFF000002, 12 } });
	robots.Loaded();
	CHECK(!robots.Has(SANCTUARY, 0xFF000001, 11));
	robots.Look(SANCTUARY, { { 0xFF000001, 21 }, { 0xFF000002, 22 } });
	CHECK(robots.Has(SANCTUARY, 0xFF000001, 21));
	CHECK(!robots.Has(SANCTUARY, 0xFF000002, 22));
	robots.Left();
	robots.Look(SANCTUARY, { { 0xFF000001, 21 }, { 0xFF000002, 22 } });  // the next session: from before it
	CHECK(robots.Has(SANCTUARY, 0xFF000002, 22));
}

TEST("put away settlers: only a reference that can't be unloaded while held: persistent, in an attached cell")
{
	auto temporary = Recruit();
	temporary.persistent = false;  // its cell's unload would store it disabled, out of the save's reach: left standing
	CHECK(PutAway::SettlerOfHost(temporary));
	CHECK(!PutAway::SettlerEligible(temporary));
	auto detached = Recruit();
	detached.attached = false;  // its cell is in the buffer, or not loaded: not put away until we are there
	CHECK(PutAway::SettlerOfHost(detached));
	CHECK(!PutAway::SettlerEligible(detached));
	// The frame's guard: held while persistent and attached, let go the moment either stops, forgotten once gone.
	CHECK(PutAway::Keep(true, false, true, true) == SettlerKeep::kKeep);
	CHECK(PutAway::Keep(true, false, false, true) == SettlerKeep::kRelease);  // its alias let it go: temporary again
	CHECK(PutAway::Keep(true, false, true, false) == SettlerKeep::kRelease);  // its cell detached (fast travel, a door)
	CHECK(PutAway::Keep(true, true, true, true) == SettlerKeep::kForget);
	CHECK(PutAway::Keep(false, false, false, false) == SettlerKeep::kForget);
}

TEST("put away settlers: put away once, again when its own script enables it, never one its own game switched off")
{
	Settlers away;
	away.Begin();
	CHECK(away.Judge(0xFF000101, CASTLE, false, false) == SettlerDo::kPutAway);
	CHECK(away.Judge(0xFF000102, CASTLE, true, false) == SettlerDo::kNone);  // disabled by its own quest: not ours to switch on
	away.End(std::vector<std::uint32_t>{ CASTLE }, { CASTLE });
	CHECK(away.Has(0xFF000101));
	CHECK(!away.Has(0xFF000102));
	away.Begin();
	CHECK(away.Judge(0xFF000101, CASTLE, true, false) == SettlerDo::kNone);      // our disable landed: put away
	CHECK(away.Judge(0xFF000102, CASTLE, false, false) == SettlerDo::kPutAway);  // its quest enabled it since: ours now
	away.End(std::vector<std::uint32_t>{ CASTLE }, { CASTLE });
	away.Begin();
	CHECK(away.Judge(0xFF000101, CASTLE, false, false) == SettlerDo::kAgain);  // a script of its own enabled it
	CHECK(away.Judge(0xFF000102, CASTLE, true, false) == SettlerDo::kNone);
	away.End(std::vector<std::uint32_t>{ CASTLE }, { CASTLE });
	away.Begin();
	CHECK(away.Judge(0xFF000101, CASTLE, true, false) == SettlerDo::kNone);  // put away again, landed
	CHECK(away.Judge(0xFF000102, CASTLE, false, true) == SettlerDo::kWait);  // enabled again, and it fights now: after the fight
	CHECK(away.End(std::vector<std::uint32_t>{ CASTLE }, { CASTLE }).empty());
	CHECK(away.Size() == 2);
	CHECK(away.Ours(0xFF000101));
}

TEST("put away settlers: our queued disable is given time to land before it is asked again")
{
	Settlers away;
	away.Begin();
	CHECK(away.Judge(0xFF000111, SANCTUARY, false, false) == SettlerDo::kPutAway);
	for (std::uint32_t look = 1; look < Settlers::PENDING_LOOKS; ++look) {
		away.Begin();
		CHECK(away.Judge(0xFF000111, SANCTUARY, false, false) == SettlerDo::kNone);
	}
	away.Begin();
	CHECK(away.Judge(0xFF000111, SANCTUARY, false, false) == SettlerDo::kAgain);  // never landed: asked again
}

TEST("put away settlers: one our player talks to, commands or sees fighting waits; it is put away at a later look")
{
	Settlers away;
	away.Begin();
	CHECK(away.Judge(0xFF000201, SANCTUARY, false, true) == SettlerDo::kWait);
	away.End(std::vector<std::uint32_t>{ SANCTUARY }, { SANCTUARY });
	CHECK(!away.Has(0xFF000201));
	away.Begin();
	CHECK(away.Judge(0xFF000201, SANCTUARY, false, false) == SettlerDo::kPutAway);
}

TEST("put away settlers: shown again when the host loses the settlement, when it leaves the list, and all of them as the session ends")
{
	Settlers away;
	away.Begin();
	away.Judge(0xFF000301, SANCTUARY, false, false);
	away.Judge(0xFF000302, RED_ROCKET, false, false);
	away.Judge(0xFF000303, SANCTUARY, false, false);
	away.End(std::vector<std::uint32_t>{ SANCTUARY, RED_ROCKET }, { RED_ROCKET, SANCTUARY });
	away.Begin();  // our disables landed
	away.Judge(0xFF000301, SANCTUARY, true, false);
	away.Judge(0xFF000302, RED_ROCKET, true, false);
	away.Judge(0xFF000303, SANCTUARY, true, false);
	away.End(std::vector<std::uint32_t>{ SANCTUARY, RED_ROCKET }, { RED_ROCKET, SANCTUARY });
	// Sanctuary is the host's no more; Red Rocket's workbench was read and no longer lists 302 (moved on, or dead)
	away.Begin();
	away.Judge(0xFF000303, SANCTUARY, true, false);
	auto shown = away.End(std::vector<std::uint32_t>{ SANCTUARY, RED_ROCKET }, { RED_ROCKET });
	REQUIRE(shown.size() == 3);
	CHECK(shown[0].ref == 0xFF000301);
	CHECK(shown[0].enable);
	CHECK(!shown[0].flagCleared);
	CHECK(shown[1].ref == 0xFF000302);
	CHECK(shown[1].bench == RED_ROCKET);
	CHECK(away.Size() == 0);
	// A workbench not in memory this round keeps its own as they are
	away.Begin();
	away.Judge(0xFF000304, RED_ROCKET, false, false);
	away.End(std::vector<std::uint32_t>{ RED_ROCKET }, { RED_ROCKET });
	away.Begin();
	away.Judge(0xFF000304, RED_ROCKET, true, false);
	away.End(std::vector<std::uint32_t>{ RED_ROCKET }, { RED_ROCKET });
	away.Begin();
	CHECK(away.End(std::vector<std::uint32_t>{}, { RED_ROCKET }).empty());
	CHECK(away.Has(0xFF000304));
	const auto all = away.All();
	REQUIRE(all.size() == 1);
	CHECK(all[0].ref == 0xFF000304);
	CHECK(all[0].enable);
	CHECK(away.Size() == 0);
}

TEST("put away settlers: a Disable of the game's after ours makes it the game's: never enabled by us, saved disabled")
{
	Settlers  away;
	FakeFlags flags;
	PutAwayLanded(away, flags, 0xFF000601, CASTLE);
	PutAwayLanded(away, flags, 0xFF000602, CASTLE);
	CHECK(away.GameDisabled(0xFF000601));  // its quest's script disables it too (the hook on Actor's Disable)
	CHECK(!away.GameDisabled(0xFF000699));  // one we don't hold: nothing to note
	CHECK(!away.Ours(0xFF000601));
	away.Begin();
	CHECK(away.Judge(0xFF000601, CASTLE, true, false) == SettlerDo::kNone);
	// A save: only ours is cleared; the game's own disable is saved as it is.
	CHECK(away.BeforeSave(flags) == 1);
	CHECK(flags.cleared == std::vector<std::uint32_t>{ 0xFF000602 });
	CHECK(flags.Disabled(0xFF000601));
	CHECK(away.AfterSave(flags) == 1);
	CHECK(flags.Disabled(0xFF000602));
	// The session ends: ours is enabled, the game's left as it is.
	const auto all = away.All();
	REQUIRE(all.size() == 2);
	CHECK(all[0].ref == 0xFF000601);
	CHECK(!all[0].enable);
	CHECK(all[1].ref == 0xFF000602);
	CHECK(all[1].enable);
}

TEST("put away settlers: a script's Disable on one already put away (its flag on, nothing changes) makes it the game's")
{
	// The rig's step 5: the flag was on already, so a script's Disable changes nothing the frame could see; only the call
	// itself, watched at the script's and the console's entry (before their already-disabled check), tells us.
	Settlers  away;
	FakeFlags flags;
	PutAwayLanded(away, flags, 0xFF0010A7, SANCTUARY);  // the script's Disable (ObjectReference.Disable)
	PutAwayLanded(away, flags, 0xFF001027, SANCTUARY);  // the console's disable
	PutAwayLanded(away, flags, 0xFF001028, SANCTUARY);  // left alone
	CHECK(away.GameDisabled(0xFF0010A7));
	CHECK(away.GameDisabled(0xFF001027));
	CHECK(away.GameDisabled(0xFF001027));  // both entry points may see one call (a script Disable on one not yet off): once is enough
	away.Begin();
	CHECK(away.Judge(0xFF0010A7, SANCTUARY, true, false) == SettlerDo::kNone);
	CHECK(away.Judge(0xFF001027, SANCTUARY, true, false) == SettlerDo::kNone);
	CHECK(away.Judge(0xFF001028, SANCTUARY, true, false) == SettlerDo::kNone);
	// A save holds the game's two disabled, ours standing.
	CHECK(away.BeforeSave(flags) == 1);
	CHECK(flags.Disabled(0xFF0010A7));
	CHECK(flags.Disabled(0xFF001027));
	CHECK(!flags.Disabled(0xFF001028));
	CHECK(away.AfterSave(flags) == 1);
	// Leaving: only ours is shown again.
	const auto all = away.All();
	REQUIRE(all.size() == 3);
	CHECK(all[0].ref == 0xFF001027);
	CHECK(!all[0].enable);
	CHECK(all[1].ref == 0xFF001028);
	CHECK(all[1].enable);
	CHECK(all[2].ref == 0xFF0010A7);
	CHECK(!all[2].enable);
}

TEST("put away settlers: the script natives are found by name in any case the string pool gave back")
{
	CHECK(PutAway::SameNameAnyCase("Disable", "Disable"));
	CHECK(PutAway::SameNameAnyCase("disable", "Disable"));
	CHECK(PutAway::SameNameAnyCase("DISABLENOWAIT", "DisableNoWait"));
	CHECK(PutAway::SameNameAnyCase("disableLinkChain", "DisableLinkChain"));
	CHECK(!PutAway::SameNameAnyCase("DisableNoWait", "Disable"));  // no prefix match: each native its own
	CHECK(!PutAway::SameNameAnyCase("Disable", "DisableNoWait"));
	CHECK(!PutAway::SameNameAnyCase("Enable", "Disable"));
	CHECK(!PutAway::SameNameAnyCase("", "Disable"));
}

TEST("put away settlers: DisableLinkChain's settlers are those down the chain from where it starts, each once")
{
	// A chain 1 -> 2 -> 3 -> 4 by the keyword; the call starts at 1 (not disabled itself, unless the chain loops back to it).
	std::map<std::uint32_t, std::uint32_t> links{ { 1, 2 }, { 2, 3 }, { 3, 4 } };
	const auto next = [&](std::uint32_t a_ref) { return links.contains(a_ref) ? links.at(a_ref) : 0u; };
	CHECK((PutAway::LinkChainAfter(1u, next, 256) == std::vector<std::uint32_t>{ 2, 3, 4 }));
	CHECK((PutAway::LinkChainAfter(3u, next, 256) == std::vector<std::uint32_t>{ 4 }));
	CHECK(PutAway::LinkChainAfter(4u, next, 256).empty());  // no link: nothing
	CHECK(PutAway::LinkChainAfter(0u, next, 256).empty());
	// A loop back to the start notes the start too (the engine's worker disables it), then ends; one back to a reference met
	// before ends the walk.
	links[4] = 1;
	CHECK((PutAway::LinkChainAfter(1u, next, 256) == std::vector<std::uint32_t>{ 2, 3, 4, 1 }));
	links[4] = 2;
	CHECK((PutAway::LinkChainAfter(1u, next, 256) == std::vector<std::uint32_t>{ 2, 3, 4 }));
	// At most a_most.
	CHECK((PutAway::LinkChainAfter(1u, next, 2) == std::vector<std::uint32_t>{ 2, 3 }));
}

TEST("put away settlers: one the game disabled and then enabled again is ours once more when put away again")
{
	Settlers  away;
	FakeFlags flags;
	PutAwayLanded(away, flags, 0xFF000611, SANCTUARY);
	away.GameDisabled(0xFF000611);
	away.Begin();
	CHECK(away.Judge(0xFF000611, SANCTUARY, false, false) == SettlerDo::kAgain);  // its script enabled it: put away again
	CHECK(away.Ours(0xFF000611));
	away.Begin();
	CHECK(away.Judge(0xFF000611, SANCTUARY, true, false) == SettlerDo::kNone);  // ours landed
	const auto all = away.All();
	REQUIRE(all.size() == 1);
	CHECK(all[0].enable);
}

TEST("put away settlers: a save clears our flags and sets them back once written; a load forgets them without touching the new world")
{
	Settlers  away;
	FakeFlags flags;
	PutAwayLanded(away, flags, 0xFF000402, CASTLE);
	PutAwayLanded(away, flags, 0xFF000401, CASTLE);
	away.Begin();
	CHECK(away.Judge(0xFF000403, CASTLE, false, false) == SettlerDo::kPutAway);  // our disable not landed yet: its flag is off
	// The save's pass (WorkshopSync::BeforeSave calls this, the lock held): every one disabled by us is written standing.
	CHECK(away.BeforeSave(flags) == 2);
	CHECK((flags.cleared == std::vector<std::uint32_t>{ 0xFF000401, 0xFF000402 }));
	CHECK(!flags.Disabled(0xFF000401));
	CHECK(!flags.Disabled(0xFF000402));
	CHECK(!flags.Disabled(0xFF000403));
	CHECK(away.Size() == 3);  // the save takes nothing out of the book
	// One let go while the save is written (the session ends, its cell detaches): its release sets the flag back first.
	const auto dropped = away.Drop(0xFF000402);
	REQUIRE(dropped.has_value());
	CHECK(dropped->flagCleared);
	CHECK(dropped->enable);
	// Written (WorkshopSync::AfterSaveSettlers): the one still held is disabled again; the one let go is its release's.
	CHECK(away.AfterSave(flags) == 1);
	CHECK(flags.set == std::vector<std::uint32_t>{ 0xFF000401 });
	CHECK(flags.Disabled(0xFF000401));
	CHECK(away.AfterSave(flags) == 0);  // nothing twice
	away.Forget();
	CHECK(away.Size() == 0);
	CHECK(away.All().empty());  // nothing to show again: the loaded save holds them as it was written
}

TEST("put away settlers: a cell detaching clears our flags at once and the guard lets them go")
{
	Settlers  away;
	FakeFlags flags;
	PutAwayLanded(away, flags, 0xFF000701, CASTLE);
	PutAwayLanded(away, flags, 0xFF000702, CASTLE);
	PutAwayLanded(away, flags, 0xFF000703, SANCTUARY);
	away.GameDisabled(0xFF000702);
	// The Castle's cell detaches (fast travel): 701 is ours (cleared now), 702 the game's (left disabled), 703 elsewhere.
	CHECK((away.Detaching({ 0xFF000701, 0xFF000702 }, flags) == 1));
	CHECK(!flags.Disabled(0xFF000701));
	CHECK(flags.Disabled(0xFF000702));
	CHECK(away.Detaching({ 0xFF000701 }, flags) == 0);  // said twice: once
	CHECK((away.Detached() == std::vector<std::uint32_t>{ 0xFF000701, 0xFF000702 }));
	// A look before the guard ran: never disabled again while its cell detaches.
	away.Begin();
	CHECK(away.Judge(0xFF000701, CASTLE, false, false) == SettlerDo::kNone);
	// A save now: 701's flag is off already (it is written standing), 702 is the game's, 703 ours.
	CHECK(away.BeforeSave(flags) == 1);
	CHECK(away.AfterSave(flags) == 1);
	// The guard: let go.
	const auto first = away.Drop(0xFF000701);
	REQUIRE(first.has_value());
	CHECK(first->enable);
	CHECK(first->flagCleared);  // set back, then enabled, so the engine undoes the whole disable
	const auto second = away.Drop(0xFF000702);
	REQUIRE(second.has_value());
	CHECK(!second->enable);
	CHECK(!second->flagCleared);
	CHECK(away.Detached().empty());
	CHECK(away.Refs() == std::vector<std::uint32_t>{ 0xFF000703 });
	CHECK(!away.Drop(0xFF000701).has_value());
}

TEST("put away settlers: one let go while our disable is still queued is enabled once it lands, never left disabled")
{
	Settlers  away;
	FakeFlags flags;
	away.Begin();
	CHECK(away.Judge(0xFF000801, CASTLE, false, false) == SettlerDo::kPutAway);
	CHECK(away.Judge(0xFF000802, CASTLE, false, false) == SettlerDo::kPutAway);
	// The session ends at once, our two disables still queued: nothing to enable yet, both wait for theirs to land.
	CHECK(away.All().empty());
	CHECK(away.Releasing() == 2);
	away.Begin();
	CHECK(away.Judge(0xFF000801, CASTLE, false, false) == SettlerDo::kNone);  // never put away again meanwhile
	CHECK(away.Landed(flags).empty());
	// 801's lands; a save comes before the next check: written standing, set back after.
	flags.off[0xFF000801] = true;
	CHECK(away.BeforeSave(flags) == 1);
	CHECK(away.AfterSave(flags) == 1);
	auto landed = away.Landed(flags);
	REQUIRE(landed.size() == 1);
	CHECK(landed[0].ref == 0xFF000801);
	CHECK(landed[0].enable);
	CHECK(away.Releasing() == 1);
	// 802's takes ever so long: still listed, however many checks.
	for (std::uint32_t check = 0; check < 5000; ++check) {
		CHECK(away.Landed(flags).empty());
	}
	CHECK(away.Releasing() == 1);
	// It lands at last, and a save comes first: still ours, so written standing and set back after.
	flags.off[0xFF000802] = true;
	CHECK(away.BeforeSave(flags) == 1);
	CHECK(!flags.Disabled(0xFF000802));
	CHECK(away.AfterSave(flags) == 1);
	landed = away.Landed(flags);
	REQUIRE(landed.size() == 1);
	CHECK(landed[0].ref == 0xFF000802);
	CHECK(landed[0].enable);
	CHECK(away.Size() == 0);
}

TEST("put away settlers: one never landed is dropped only by a load")
{
	Settlers  away;
	FakeFlags flags;
	away.Begin();
	CHECK(away.Judge(0xFF000821, CASTLE, false, false) == SettlerDo::kPutAway);
	CHECK(away.All().empty());
	CHECK(away.Landed(flags).empty());
	CHECK(away.Releasing() == 1);
	away.Forget();
	CHECK(away.Releasing() == 0);
	CHECK(away.Size() == 0);
}

TEST("put away settlers: a Disable of the game's queued just before ours is never claimed as ours")
{
	Settlers away;
	// The game called Disable on it a moment ago, the flag not on yet: not put away (it would be claimed as ours).
	away.Begin();
	CHECK(away.Judge(0xFF000831, CASTLE, false, false, true) == SettlerDo::kNone);
	CHECK(!away.Has(0xFF000831));
	// Held and ours, then the game's script disables it and enables it again before a look saw the flag: put away again,
	// only once the game's disable is no longer queued.
	away.Begin();
	CHECK(away.Judge(0xFF000832, CASTLE, false, false) == SettlerDo::kPutAway);
	away.Begin();
	CHECK(away.Judge(0xFF000832, CASTLE, true, false) == SettlerDo::kNone);  // ours landed
	CHECK(away.GameDisabled(0xFF000832));
	away.Begin();
	CHECK(away.Judge(0xFF000832, CASTLE, false, false, true) == SettlerDo::kNone);  // the game's queued: never claimed
	CHECK(!away.Ours(0xFF000832));
	away.Begin();
	CHECK(away.Judge(0xFF000832, CASTLE, false, false) == SettlerDo::kAgain);  // the note gone (landed, or aged out): ours again
	CHECK(away.Ours(0xFF000832));
	// Ours queued, and the game's Disable comes in the same moment (the hook): the game's, even when both land as one flag.
	away.Begin();
	CHECK(away.Judge(0xFF000833, CASTLE, false, false) == SettlerDo::kPutAway);
	CHECK(away.GameDisabled(0xFF000833));
	for (std::uint32_t look = 1; look < Settlers::PENDING_LOOKS; ++look) {
		away.Begin();
		CHECK(away.Judge(0xFF000833, CASTLE, false, false, true) == SettlerDo::kNone);
	}
	away.Begin();
	CHECK(away.Judge(0xFF000833, CASTLE, false, false, true) == SettlerDo::kNone);  // still the game's queued: not claimed
	away.Begin();
	CHECK(away.Judge(0xFF000833, CASTLE, true, false) == SettlerDo::kNone);  // landed
	const auto all = away.All();
	REQUIRE(all.size() == 1);  // 832 is ours again, but its disable has not landed: it waits (Releasing)
	CHECK(all[0].ref == 0xFF000833);
	CHECK(!all[0].enable);  // the game's: left disabled
	CHECK(away.Releasing() == 1);
}

TEST("put away settlers: a queued disable let go as its cell detaches is enabled once it lands")
{
	Settlers  away;
	FakeFlags flags;
	away.Begin();
	CHECK(away.Judge(0xFF000811, CASTLE, false, false) == SettlerDo::kPutAway);
	CHECK(away.Detaching({ 0xFF000811 }, flags) == 0);  // not landed: nothing to clear
	CHECK(!away.Drop(0xFF000811).has_value());          // the guard: let go once it lands
	CHECK(away.Detached().empty());
	flags.off[0xFF000811] = true;  // lands in the detached cell
	const auto landed = away.Landed(flags);
	REQUIRE(landed.size() == 1);
	CHECK(landed[0].enable);
	CHECK(!landed[0].flagCleared);
}

TEST("put away settlers: the count at each workbench is said when it changes; past the cap a settler waits")
{
	Settlers away;
	away.Begin();
	away.Judge(0xFF000501, CASTLE, false, false);
	away.Judge(0xFF000502, CASTLE, false, false);
	away.End(std::vector<std::uint32_t>{ CASTLE }, { CASTLE });
	auto said = away.Changed();
	REQUIRE(said.size() == 1);
	CHECK(said[0].first == CASTLE);
	CHECK(said[0].second == 2);
	CHECK(away.At(CASTLE) == 2);
	CHECK(away.Changed().empty());
	away.Begin();
	away.Judge(0xFF000501, CASTLE, true, false);
	away.Judge(0xFF000502, CASTLE, true, false);
	CHECK(away.All().size() == 2);
	said = away.Changed();
	CHECK(said.empty());
	Settlers full;
	full.Begin();
	for (std::uint32_t i = 0; i < Settlers::MAX; ++i) {
		CHECK(full.Judge(0xFF100000 + i, SANCTUARY, false, false) == SettlerDo::kPutAway);
	}
	CHECK(full.Judge(0xFF200000, SANCTUARY, false, false) == SettlerDo::kWait);
}
