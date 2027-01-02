// The gang of a raid of our player's, seen by friends before the fight (src/game/RaidGang.h): who is shared calm, and that one
// shared keeps its one spawn, by the game's own book of spawns and a real server.

#include "ServerFixture.h"

#include "game/RaidGang.h"
#include "game/RaidHold.h"
#include "game/SpawnBook.h"

#include <chrono>
#include <cstdint>
#include <optional>
#include <vector>

using namespace TestServer;
using namespace std::chrono_literals;

namespace
{
	using RaidGang::Facts;
	using RaidGang::Verdict;

	constexpr std::uint32_t WORLD = 0x0000003C;
	constexpr std::uint32_t RAIDER = 0x0001D4D2;
	constexpr std::uint32_t HANDLE = 0x00100007;
	constexpr std::uint32_t FIRST = 0xFF001000;  // the first reference of the gang
	constexpr std::uint32_t WIPE_OUT = 0x0600DB37;

	constexpr Facts CALM{ .ours = true };
	constexpr Facts FIGHTS{ .ours = true, .spokesperson = false, .fights = true };
	constexpr Facts SPOKESPERSON{ .ours = true, .spokesperson = true };

	constexpr auto SHARED = [](std::uint32_t) { return true; };

	const auto T0 = SpawnBook::Clock::time_point{} + 1h;

	// A game's calm list with every place taken by others of the gang.
	RaidGang::Calm Full()
	{
		RaidGang::Calm calm;
		for (std::uint32_t i = 0; i < RaidGang::MAX_CALM; ++i) {
			calm.Reported(FIRST + 0x100 + i, CALM);
		}
		return calm;
	}

	// The raider's game: what Spawns::Share does with one of the gang, in its order.
	struct Raider
	{
		SpawnBook::Ours ours;
		RaidGang::Calm  calm;

		// What is reported to the server now, if anything.
		std::optional<Protocol::Spawn> Share(std::uint32_t a_local, const Facts& a_facts, SpawnBook::Clock::time_point a_now)
		{
			if (ours.IdOf(a_local) != 0 || calm.Look(a_local, a_facts, [&](std::uint32_t a_id) { return ours.Shares(a_id); }) != Verdict::kShare) {
				return std::nullopt;
			}
			const auto id = ours.Offer(a_local, HANDLE, a_now, [](std::uint32_t) { return false; });
			if (!id) {
				return std::nullopt;
			}
			calm.Reported(a_local, a_facts);
			return Protocol::Spawn{ 0, *id, RAIDER, 0, WORLD, 1000.0f, 2000.0f, 100.0f, 0.5f };
		}

		void Hear(const std::vector<std::vector<std::uint8_t>>& a_packets, std::uint32_t a_us)
		{
			for (const auto& batch : Decoded(a_packets, MT::kActorOwners, [](auto a_data) { return Protocol::DecodeOwners(a_data); })) {
				for (const auto& owner : batch) {
					ours.Answered(owner.refId, owner.playerId, a_us, T0);
				}
			}
		}
	};

	std::vector<Protocol::Spawn> Spawned(const std::vector<std::vector<std::uint8_t>>& a_packets)
	{
		return Decoded(a_packets, MT::kSpawned, [](auto a_data) { return Protocol::DecodeSpawn(a_data); });
	}
}

TEST("raid gang: one our raid made is shared from the moment it stands, and nobody else by this rule")
{
	RaidGang::Calm calm;
	CHECK(calm.Look(FIRST, CALM, SHARED) == Verdict::kShare);
	CHECK(calm.Look(FIRST, FIGHTS, SHARED) == Verdict::kShare);
	CHECK(calm.Look(FIRST, SPOKESPERSON, SHARED) == Verdict::kShare);
	// Made by no raid of ours, or by one not begun, over or a friend's: the other rules decide, fighting or not.
	CHECK(calm.Look(FIRST, Facts{}, SHARED) == Verdict::kNo);
	CHECK(calm.Look(FIRST, Facts{ .ours = false, .spokesperson = true, .fights = true }, SHARED) == Verdict::kNo);
}

TEST("raid gang: with every calm place taken one waits, but never the spokesperson nor one that fights")
{
	auto calm = Full();
	CHECK(calm.Look(FIRST, CALM, SHARED) == Verdict::kWait);
	CHECK(calm.Look(FIRST, SPOKESPERSON, SHARED) == Verdict::kShare);
	CHECK(calm.Look(FIRST, FIGHTS, SHARED) == Verdict::kShare);
	CHECK(calm.Look(FIRST + 0x100, CALM, SHARED) == Verdict::kShare);  // it has its place
	CHECK(calm.Look(FIRST, Facts{}, SHARED) == Verdict::kNo);
	// Neither of the two takes a calm one's place.
	RaidGang::Calm few;
	few.Reported(FIRST, SPOKESPERSON);
	few.Reported(FIRST + 1, FIGHTS);
	CHECK(few.Size() == 0);
}

TEST("raid gang: a place is free again once its one is shared no more")
{
	auto calm = Full();
	CHECK(calm.Look(FIRST, CALM, [](std::uint32_t a_id) { return a_id != FIRST + 0x100; }) == Verdict::kShare);
	calm = Full();
	calm.Forget(FIRST + 0x101);
	CHECK(calm.Look(FIRST, CALM, SHARED) == Verdict::kShare);
	calm = Full();
	calm.Clear();
	CHECK(calm.Size() == 0);
}

TEST("raid gang: a raid is our player's and underway only from its stage 20 until it is over, and never without a fresh reading")
{
	using RaidHold::Raid;
	using RaidHold::Reading;
	const auto now = Reading::Clock::time_point{} + 1h;
	const auto reads = [&](const Raid& a_raid, std::uint32_t a_quest) {
		Reading reading;
		reading.Take({ a_raid }, now);
		return reading.Underway(a_quest, now);
	};
	constexpr Raid RAID{ .bench = 0x000250FE, .running = true, .begun = true, .quest = WIPE_OUT };
	CHECK(reads(RAID, WIPE_OUT));  // also of a settlement that wasn't the player's before
	CHECK(!reads(RAID, WIPE_OUT + 1));
	CHECK(!reads(RAID, 0));
	auto raid = RAID;
	raid.begun = false;
	CHECK(!reads(raid, WIPE_OUT));
	raid = RAID;
	raid.over = true;
	CHECK(!reads(raid, WIPE_OUT));
	raid = RAID;
	raid.running = false;
	CHECK(!reads(raid, WIPE_OUT));
	// Nothing read, a reading forgotten as a save loads, and one no frame has renewed since.
	Reading reading;
	CHECK(!reading.Underway(WIPE_OUT, now));
	reading.Take({ RAID }, now);
	CHECK(reading.Underway(WIPE_OUT, now + Reading::EVERY));
	CHECK(!reading.Underway(WIPE_OUT, now + Reading::FRESH + 1ms));
	reading.Clear();
	CHECK(!reading.Underway(WIPE_OUT, now));
}

TEST("raid gang: one shared calm keeps its one spawn into the fight, with the calm list full and a third player joining between")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });

	// The raid's whole calm list, and the one watched is the last of it.
	Raider                  game;
	constexpr std::uint32_t WATCHED = FIRST + RaidGang::MAX_CALM - 1;
	for (std::uint32_t local = FIRST; local <= WATCHED; ++local) {
		const auto spawn = game.Share(local, CALM, T0);
		REQUIRE(spawn);
		CHECK(spawn->kind == Protocol::SpawnKind::kPlain);
		f.fake->Deliver(1, Protocol::Encode(*spawn, MT::kReportSpawn));
	}
	CHECK(game.calm.Size() == RaidGang::MAX_CALM);
	CHECK(!game.Share(WATCHED + 1, CALM, T0));  // one too many waits

	// It starts to fight before the server answered: asked again, if at all, under the same ID.
	CHECK(!game.Share(WATCHED, FIGHTS, T0 + 1s));
	const auto again = game.Share(WATCHED, FIGHTS, T0 + SpawnBook::Ours::ANSWER_WAIT);
	REQUIRE(again);
	CHECK(again->refId == game.ours.UnansweredIdOf(WATCHED));

	game.Hear(Received(f, 1), alice);
	const auto id = game.ours.IdOf(WATCHED);
	REQUIRE(id != 0);
	CHECK(id == again->refId);
	CHECK(Spawned(Received(f, 2)).size() == RaidGang::MAX_CALM);

	// A third player joins, and is told each of them once.
	JoinAs(f, 3, "Carol");
	const auto toCarol = Spawned(Received(f, 3));
	CHECK(toCarol.size() == RaidGang::MAX_CALM);
	CHECK(std::ranges::count_if(toCarol, [&](const auto& a_spawn) { return a_spawn.refId == id; }) == 1);
	Clear(f, { 1, 2, 3 });

	// Then the fight: nothing is reported of it again, and the one that waited is shared, once.
	CHECK(!game.Share(WATCHED, FIGHTS, T0 + 60s));
	const auto late = game.Share(WATCHED + 1, FIGHTS, T0 + 60s);
	REQUIRE(late);
	f.fake->Deliver(1, Protocol::Encode(*late, MT::kReportSpawn));
	f.fake->Deliver(1, Protocol::Encode(*late, MT::kReportSpawn));  // ... also if its report goes twice
	for (const PeerId peer : { PeerId{ 2 }, PeerId{ 3 } }) {
		const auto told = Spawned(Received(f, peer));
		REQUIRE(told.size() == 1);
		CHECK(told[0].refId == late->refId);
	}
	CHECK(game.ours.Size() == RaidGang::MAX_CALM + 1);
}
