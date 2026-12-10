#include "Test.h"
#include "game/PutAway.h"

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
	using PutAway::Settlers;

	constexpr std::uint32_t CASTLE = 0x0009B1A3;

	// A recruit our own beacon brought to the host's Sanctuary (WorkshopParentScript.CreateActor, AddActorToWorkshop).
	SettlerFacts Recruit(std::uint32_t a_bench = SANCTUARY)
	{
		return { .runtime = true, .bench = a_bench, .hostOwns = true, .alive = true, .commandable = true };
	}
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
	brahmin.commandable = false;  // a brahmin, a turret: no settler (the host's game shares none of them either)
	CHECK(!PutAway::SettlerEligible(brahmin));
	auto robot = Recruit();
	robot.built = true;  // a robot: a piece, the pieces' rule
	CHECK(!PutAway::SettlerEligible(robot));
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
	CHECK(away.Judge(0xFF000101, CASTLE, true, false) == SettlerDo::kNone);   // still put away
	CHECK(away.Judge(0xFF000102, CASTLE, false, false) == SettlerDo::kPutAway);  // its quest enabled it since: ours now
	away.End(std::vector<std::uint32_t>{ CASTLE }, { CASTLE });
	away.Begin();
	CHECK(away.Judge(0xFF000101, CASTLE, false, false) == SettlerDo::kAgain);  // a script of its own enabled it
	CHECK(away.Judge(0xFF000102, CASTLE, false, true) == SettlerDo::kWait);    // ...and this one fights now: after the fight
	CHECK(away.End(std::vector<std::uint32_t>{ CASTLE }, { CASTLE }).empty());
	CHECK(away.Size() == 2);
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
	// Sanctuary is the host's no more; Red Rocket's workbench was read and no longer lists 302 (moved on, or dead)
	away.Begin();
	away.Judge(0xFF000303, SANCTUARY, true, false);
	auto shown = away.End(std::vector<std::uint32_t>{ SANCTUARY, RED_ROCKET }, { RED_ROCKET });
	REQUIRE(shown.size() == 3);
	CHECK(shown[0].ref == 0xFF000301);
	CHECK(shown[1].ref == 0xFF000302);
	CHECK(shown[1].bench == RED_ROCKET);
	CHECK(away.Size() == 0);
	// A workbench not in memory this round keeps its own as they are
	away.Begin();
	away.Judge(0xFF000304, RED_ROCKET, false, false);
	away.End(std::vector<std::uint32_t>{ RED_ROCKET }, { RED_ROCKET });
	away.Begin();
	CHECK(away.End(std::vector<std::uint32_t>{}, { RED_ROCKET }).empty());
	CHECK(away.Has(0xFF000304));
	const auto all = away.All();
	REQUIRE(all.size() == 1);
	CHECK(all[0].ref == 0xFF000304);
	CHECK(away.Size() == 0);
}

TEST("put away settlers: a save holds every one standing; a load forgets them without touching the new world")
{
	Settlers away;
	away.Begin();
	away.Judge(0xFF000402, CASTLE, false, false);
	away.Judge(0xFF000401, CASTLE, false, false);
	away.End(std::vector<std::uint32_t>{ CASTLE }, { CASTLE });
	const auto held = away.Held();
	REQUIRE(held.size() == 2);
	CHECK(held[0] == 0xFF000401);
	CHECK(held[1] == 0xFF000402);
	CHECK(away.Size() == 2);  // the save takes nothing out of the book
	away.Forget();
	CHECK(away.Size() == 0);
	CHECK(away.All().empty());  // nothing to show again: the loaded save holds them as it was written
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
	away.All();
	said = away.Changed();
	CHECK(said.empty());
	Settlers full;
	full.Begin();
	for (std::uint32_t i = 0; i < Settlers::MAX; ++i) {
		CHECK(full.Judge(0xFF100000 + i, SANCTUARY, false, false) == SettlerDo::kPutAway);
	}
	CHECK(full.Judge(0xFF200000, SANCTUARY, false, false) == SettlerDo::kWait);
}
