#include "Test.h"

#include "game/RadiantRules.h"

#include <chrono>
#include <map>
#include <set>
#include <vector>

// A quest mod's job that runs again and again, shared by its runs with the host's plan (docs/MOD-QUEST-SHARING.md):
// RadiantRules' part of it, in several games.

namespace
{
	using namespace RadiantRules;
	using namespace std::chrono_literals;
	using Protocol::RadiantFill;

	constexpr std::uint32_t JOB = 0x05000800, OTHER = 0x05000900, TOWN = 0x05000100, MINE = 0x05000101;

	// What the job's record says: a place by conditions, a boss in it, a guard, the giver. The plan names the first two.
	std::vector<Alias> Aliases()
	{
		std::vector<Alias> all{ { 1, Kind::kLoc, Fill::kSource, false, "Place" }, { 2, Kind::kRef, Fill::kDerived, false, "Boss" }, { 3, Kind::kRef, Fill::kSource, false, "Guard" },
			{ 4, Kind::kRef, Fill::kFixed, false, "Giver" } };
		for (auto& alias : all) {
			alias.fill = PlannedFill(alias.fill, alias.id == 1 || alias.id == 2);
		}
		return all;
	}

	std::vector<RadiantFill> Fills(std::uint32_t a_place) { return { { 1, 1, a_place }, { 2, 0, a_place + 0x1000 } }; }

	struct Game
	{
		std::uint32_t                                   id = 0;
		Book                                            book;
		std::map<std::uint32_t, std::vector<RadiantFill>> running;
		std::set<std::uint32_t>                         has{ TOWN, MINE, TOWN + 0x1000, MINE + 0x1000 };
		Book::Time                                      now{};

		// Another game's run of a quest.
		bool Hears(std::uint32_t a_quest, const Run& a_run, const std::vector<RadiantFill>& a_fills, bool a_fresh = true)
		{
			if (book.OnStart(a_quest, a_run, running.contains(a_quest), a_fills, now, a_fresh) != Answer::kStart) {
				return false;
			}
			const auto aliases = Aliases();
			const auto plan = MakePlan(aliases, a_fills, [&](Kind, std::uint32_t f) { return has.contains(f) ? std::optional{ f } : std::nullopt; });
			if (!plan.Ok()) {
				book.Refuse(a_quest, a_run);
				return false;
			}
			book.Starting(a_quest, a_run, a_fills);
			book.Join(a_quest, a_run, a_fills);
			auto& here = running[a_quest];
			for (const auto& force : plan.forces) {
				here.push_back({ force.alias, static_cast<std::uint8_t>(force.kind), force.form });
			}
			return true;
		}

		void Over(std::uint32_t a_quest)
		{
			running.erase(a_quest);
			book.Ended(a_quest, now);
		}
	};
}

TEST("mod job: only the plan's picks are forced in a friend's game, and one it can't have refuses the run")
{
	const auto aliases = Aliases();
	CHECK(aliases[0].fill == Fill::kSource && aliases[1].fill == Fill::kSource && aliases[2].fill == Fill::kDerived && aliases[3].fill == Fill::kFixed);
	const auto all = [](Kind, std::uint32_t f) { return std::optional{ f }; };
	const auto plan = MakePlan(aliases, Fills(TOWN), all);
	REQUIRE(plan.Ok());
	REQUIRE(plan.forces.size() == 2);  // the guard is this game's own, though its conditions pick it
	CHECK(plan.forces[0].form == TOWN && plan.forces[1].form == TOWN + 0x1000);
	CHECK(!MakePlan(aliases, Fills(TOWN), [](Kind k, std::uint32_t f) { return k == Kind::kLoc ? std::optional{ f } : std::nullopt; }).Ok());
	auto made = Fills(TOWN);
	made[1].form = Protocol::RADIANT_UNSHARED_REF;  // a boss their game made
	CHECK(!MakePlan(aliases, made, [](Kind, std::uint32_t f) { return f == Protocol::RADIANT_UNSHARED_REF ? std::nullopt : std::optional{ f }; }).Ok());
}

TEST("mod job: three players, two runs in a row with other places, and one who joins between them")
{
	Game host{ 1 }, bob{ 2 }, carol{ 3 };
	host.running[JOB] = Fills(TOWN);
	const auto first = host.book.Begin(JOB, host.id, {}, Fills(TOWN));
	REQUIRE(bob.Hears(JOB, first, Fills(TOWN)));
	CHECK(bob.running[JOB] == Fills(TOWN));
	CHECK(bob.book.Accept(JOB, first, 100));
	CHECK(!bob.book.Accept(JOB, first, 100));  // each stage once
	host.Over(JOB);
	bob.Over(JOB);

	for (auto* game : { &host, &bob, &carol }) {
		game->now += 24h;
	}
	host.running[JOB] = Fills(MINE);
	const auto second = host.book.Begin(JOB, host.id, {}, Fills(MINE));
	CHECK(second != first);
	REQUIRE(bob.Hears(JOB, second, Fills(MINE)));
	REQUIRE(carol.Hears(JOB, second, Fills(MINE)));  // sent again as she joins
	CHECK(bob.running[JOB] == Fills(MINE) && carol.running[JOB] == Fills(MINE));
	CHECK(!bob.book.Accept(JOB, first, 200));  // a late stage of the first run is none of the second's
	CHECK(bob.book.Accept(JOB, second, 100));   // the same stage as in the first, done again
	CHECK(!carol.Hears(JOB, first, Fills(TOWN)));  // the first run, told late: hers runs with the second
}

TEST("mod job: the same place again a minute later is a new run, and one taken up again after a load isn't")
{
	Game host{ 1 }, bob{ 2 }, carol{ 3 };
	const auto done = [&](const Run& a_run) {
		CHECK(bob.book.Accept(JOB, a_run, 100) && carol.book.Accept(JOB, a_run, 100));
		for (auto* game : { &host, &bob, &carol }) {
			game->Over(JOB);
			game->now += 1min;
		}
	};
	host.running[JOB] = Fills(TOWN);
	const auto first = host.book.Begin(JOB, host.id, {}, Fills(TOWN), true);
	REQUIRE(bob.Hears(JOB, first, Fills(TOWN), host.book.Fresh(JOB)) && carol.Hears(JOB, first, Fills(TOWN)));
	done(first);

	host.running[JOB] = Fills(TOWN);
	const auto second = host.book.Begin(JOB, host.id, {}, Fills(TOWN), true);
	REQUIRE(bob.Hears(JOB, second, Fills(TOWN), host.book.Fresh(JOB)) && carol.Hears(JOB, second, Fills(TOWN)));
	done(second);

	// The host loads a save from inside the second run, made before it was shared: it runs as they first see it.
	host.running[JOB] = Fills(TOWN);
	const auto again = host.book.Begin(JOB, host.id, {}, Fills(TOWN), false);
	CHECK(!bob.Hears(JOB, again, Fills(TOWN), host.book.Fresh(JOB)));
	CHECK(!carol.Hears(JOB, again, Fills(TOWN), false));
}

TEST("mod job: two jobs at once, of two players, each with its own places")
{
	Game host{ 1 }, bob{ 2 }, carol{ 3 };
	const auto hosts = host.book.Begin(JOB, host.id, {}, Fills(TOWN));
	const auto bobs = bob.book.Begin(OTHER, bob.id, {}, Fills(MINE));
	host.running[JOB] = Fills(TOWN);
	bob.running[OTHER] = Fills(MINE);
	CHECK(bob.Hears(JOB, hosts, Fills(TOWN)) && host.Hears(OTHER, bobs, Fills(MINE)));
	CHECK(carol.Hears(OTHER, bobs, Fills(MINE)) && carol.Hears(JOB, hosts, Fills(TOWN)));
	for (auto* game : { &host, &bob, &carol }) {
		CHECK(game->running[JOB] == Fills(TOWN) && game->running[OTHER] == Fills(MINE));
	}
	CHECK(!carol.book.Accept(OTHER, hosts, 10));  // the one job's run is no run of the other
}

TEST("mod job: an entry for a planned job is shared as soon as it runs, and in no list of the base game's")
{
	Entry entry{ NO_FILE, 0x800, {}, Share::kShared };
	entry.planned = true;
	CHECK(Handed(entry, false) && Begins(entry, false) && Joins(entry, true) && SendsPlayers(entry));
	CHECK(!IsTriggered(entry.file, entry.quest) && !Replaces(entry, false, false, false) && JoinsRunning(entry, {}));
	CHECK(!Find(entry.file, entry.quest));
}
