// A settlement its own player raids (src/game/RaidHold.h): whose it is meanwhile, and what the session makes of it at each of a
// raid's ends, by the server's own book.

#include "Test.h"

#include "SettlementRunners.h"

#include "game/RaidHold.h"
#include "game/StorageView.h"

#include <chrono>
#include <cstdint>
#include <map>
#include <optional>
#include <thread>
#include <vector>

namespace
{
	using Protocol::OwnSettlement;
	using RaidHold::Raid;
	using SettlementRunners::Change;
	using Changes = std::vector<Change>;

	constexpr std::uint32_t WORLD = 0x0000003C;
	constexpr std::uint32_t SANCTUARY = 0x000250FE;
	constexpr std::uint32_t RED_ROCKET = 0x000250FF;
	constexpr OwnSettlement SANCTUARYS{ SANCTUARY, 0, WORLD, 1000.0f, 0.0f, 0.0f };

	constexpr auto NOBODY = [](const OwnSettlement&) { return false; };
	constexpr auto ALONE = [](std::uint32_t, std::uint32_t) { return false; };

	constexpr Raid UNDERWAY{ .bench = SANCTUARY, .running = true, .begun = true, .over = false, .wasOwned = true };

	// One player's world: Sanctuary's workbench and a raid on it, moved on as the game's scripts do.
	struct World
	{
		bool owner = true;
		Raid raid{ .bench = SANCTUARY };

		void Agree()
		{
			raid.running = true;
			raid.wasOwned = owner;
		}
		void Begin() { raid.begun = true; }  // the stage; its script clears the owner after it
		void Cleared() { owner = false; }
		void Outpost() { owner = true; }
		void Over() { raid.over = true; }
		void Stop() { raid = { .bench = SANCTUARY }; }

		[[nodiscard]] bool Owns() const { return RaidHold::Owns(owner, SANCTUARY, std::vector{ raid }); }

		[[nodiscard]] std::vector<OwnSettlement> Owned() const { return Owns() ? std::vector{ SANCTUARYS } : std::vector<OwnSettlement>{}; }
	};

	// The players' games and the server's book: a round after every step, with nobody at the place, so a change would come at once.
	struct Session
	{
		SettlementRunners::Book                              book;
		std::map<std::uint32_t, World>                       worlds;
		std::map<std::uint32_t, SettlementRunners::Reporter> reporters;
		int                                                  told = 0;

		Changes Round()
		{
			for (const auto& [player, world] : worlds) {
				if (const auto report = reporters[player].Round(world.Owned())) {
					++told;
					book.Report(player, report->owned);
				}
			}
			return book.Decide(true, 1, NOBODY, ALONE);
		}
	};
}

TEST("raid hold: a settlement its own player raids stays theirs from the raid's stage 20 until it is over")
{
	World world;
	CHECK(world.Owns());
	world.Agree();
	CHECK(world.Owns());
	world.Begin();
	CHECK(world.Owns());
	world.Cleared();
	CHECK(world.Owns());
	world.Over();
	CHECK(!world.Owns());
}

TEST("raid hold: only a raid that runs, has begun and isn't over holds, only its own workbench, and one that was the player's")
{
	const auto holds = [](Raid a_raid, std::uint32_t a_bench = SANCTUARY) { return RaidHold::Owns(false, a_bench, std::vector{ a_raid }); };
	CHECK(holds(UNDERWAY));
	CHECK(!holds(UNDERWAY, RED_ROCKET));
	auto raid = UNDERWAY;
	raid.running = false;
	CHECK(!holds(raid));  // stopped, its stages still done
	raid = UNDERWAY;
	raid.begun = false;
	CHECK(!holds(raid));  // lost before the raid began: lost
	raid = UNDERWAY;
	raid.over = true;
	CHECK(!holds(raid));
	raid = UNDERWAY;
	raid.wasOwned = false;
	CHECK(!holds(raid));  // never theirs: a friend who owns it keeps it
	raid = UNDERWAY;
	raid.bench = 0;
	CHECK(!holds(raid, 0));
	CHECK(!RaidHold::Owns(false, SANCTUARY, {}));
	CHECK(RaidHold::Owns(true, SANCTUARY, {}));
	// Among several, any one of them.
	CHECK(RaidHold::Owns(false, SANCTUARY, std::vector<Raid>{ { .bench = RED_ROCKET, .running = true, .begun = true, .over = false, .wasOwned = true }, UNDERWAY }));
}

TEST("raid hold: a raid that makes an outpost is no news to the session, and a friend who owns the place changes nothing")
{
	Session session;
	session.worlds[1] = {};
	session.worlds[2] = {};
	CHECK((session.Round() == Changes{ { SANCTUARY, 0, 1 } }));
	auto& host = session.worlds[1];
	const int before = session.told;
	host.Agree();
	CHECK(session.Round().empty());
	host.Begin();
	CHECK(session.Round().empty());
	host.Cleared();
	CHECK(session.Round().empty());
	host.Outpost();
	CHECK(session.Round().empty());
	host.Over();
	CHECK(session.Round().empty());
	host.Stop();
	CHECK(session.Round().empty());
	CHECK(session.told == before);
	CHECK(session.book.Of(SANCTUARY) == 1);
}

TEST("raid hold: a vassal or a failed raid hands the place to the first friend who owns it, once and only at the end")
{
	for (const bool stopped : { false, true }) {  // stage 1000, or the quest stopped without it
		Session session;
		session.worlds[1] = {};
		session.worlds[2] = {};
		session.worlds[3] = {};
		session.Round();
		auto& host = session.worlds[1];
		host.Agree();
		host.Begin();
		host.Cleared();
		CHECK(session.Round().empty());
		stopped ? host.Stop() : host.Over();
		CHECK((session.Round() == Changes{ { SANCTUARY, 1, 2 } }));
		host.Stop();
		CHECK(session.Round().empty());
		CHECK(session.book.Of(SANCTUARY) == 2);
	}
}

TEST("raid hold: with no friend who owns it a lost settlement stays as it stood")
{
	Session session;
	session.worlds[1] = {};
	session.worlds[2].owner = false;
	session.Round();
	auto& host = session.worlds[1];
	host.Agree();
	host.Begin();
	host.Cleared();
	host.Over();
	CHECK(session.Round().empty());
	CHECK(session.book.Of(SANCTUARY) == 1);
	CHECK(session.book.Message().runners.empty());
}

TEST("raid hold: a raid on a place the player never owned leaves it with the friend who does")
{
	Session session;
	session.worlds[1].owner = false;
	session.worlds[2] = {};
	CHECK((session.Round() == Changes{ { SANCTUARY, 0, 2 } }));
	auto& host = session.worlds[1];
	host.Agree();
	host.Begin();
	CHECK(session.Round().empty());
	CHECK(session.book.Of(SANCTUARY) == 2);
	host.Outpost();  // now it is the host's
	CHECK((session.Round() == Changes{ { SANCTUARY, 2, 1 } }));
}

TEST("raid hold: a load, a friend who joins and the host's game gone and back in the middle change nothing")
{
	Session session;
	session.worlds[1] = {};
	session.worlds[2] = {};
	session.Round();
	auto& host = session.worlds[1];
	const World before = host;
	host.Agree();
	host.Begin();
	host.Cleared();
	const World saved = host;
	CHECK(session.Round().empty());

	host = saved;  // the save made in the middle, loaded: the game tells anew
	session.reporters[1].Forget();
	CHECK(session.Round().empty());

	session.worlds[3] = {};  // joins, and owns it too
	CHECK(session.Round().empty());

	session.book.Left(1);  // the host's game gone, and back
	CHECK(session.book.Decide(true, 0, NOBODY, ALONE).empty());
	session.reporters[1].Forget();
	CHECK(session.Round().empty());

	host = before;  // a save from before the raid
	session.reporters[1].Forget();
	CHECK(session.Round().empty());
	CHECK(session.book.Of(SANCTUARY) == 1);
}

TEST("raid hold: a friend who raids the settlement they run keeps it from another who owns it until the raid is over")
{
	Session session;
	session.worlds[1].owner = false;
	session.worlds[2] = {};
	session.worlds[3] = {};
	CHECK((session.Round() == Changes{ { SANCTUARY, 0, 2 } }));
	auto& friends = session.worlds[2];
	friends.Agree();
	friends.Begin();
	friends.Cleared();
	CHECK(session.Round().empty());
	friends.Over();
	CHECK((session.Round() == Changes{ { SANCTUARY, 2, 3 } }));
}

TEST("raid hold: the shared storage is given back only once the raid is over, and not for an outpost")
{
	for (const bool outpost : { false, true }) {
		StorageView::LostLooks looks;
		World                  host;
		const auto             look = [&] { return looks.Look(host.Owns() ? std::vector<std::uint32_t>{} : std::vector{ SANCTUARY }); };
		host.Agree();
		host.Begin();
		host.Cleared();
		CHECK(look().empty());
		CHECK(look().empty());
		CHECK(look().empty());
		if (outpost) {
			host.Outpost();
		}
		host.Over();
		CHECK(look().empty());
		CHECK((look() == (outpost ? std::vector<std::uint32_t>{} : std::vector{ SANCTUARY })));
	}
}

TEST("raid hold: one reading answers every thread the same, and none is an answer of its own")
{
	RaidHold::Reading reading;
	const auto        now = RaidHold::Reading::Clock::now();
	CHECK(!reading.Owns(false, SANCTUARY));  // nothing read: no "not owned" that would close the shared storage
	CHECK(reading.Owns(true, SANCTUARY) == true);
	reading.Take({ UNDERWAY }, now);
	std::optional<bool> elsewhere;
	std::thread{ [&] { elsewhere = reading.Owns(false, SANCTUARY); } }.join();
	CHECK(elsewhere == true);
	CHECK(reading.Owns(false, SANCTUARY) == true);
	CHECK(reading.Owns(false, RED_ROCKET) == false);
}

TEST("raid hold: the raids are read once in a while, not for every workbench, and a raid begun since is held from the old reading")
{
	using namespace std::chrono_literals;
	RaidHold::Reading reading;
	const auto        now = RaidHold::Reading::Clock::now();
	CHECK(reading.Due(now));
	const Raid agreed{ .bench = SANCTUARY, .running = true, .wasOwned = true, .ownedNow = true };
	reading.Take({ agreed }, now);
	CHECK(!reading.Due(now + RaidHold::Reading::EVERY - 1ms));
	CHECK(reading.Due(now + RaidHold::Reading::EVERY));
	CHECK(reading.Owns(false, SANCTUARY) == true);  // its stage 20 came after the reading, and took the owner

	// Lost another way before the raid began: the next reading finds no owner, and it is lost.
	auto lost = agreed;
	lost.ownedNow = false;
	reading.Take({ lost }, now);
	CHECK(reading.Owns(false, SANCTUARY) == false);

	// A load: the world before says nothing of this one.
	reading.Take({ UNDERWAY }, now);
	reading.Clear();
	CHECK(!reading.Owns(false, SANCTUARY));
	CHECK(reading.Due(now));
}
