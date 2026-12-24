// Power armor frames made during play are shared as spawns of a kind of their own, in places of their own
// (game/SpawnPlaces.h): as many suits as a player keeps at home stand in a friend's game, and a fight beside them has all
// of its own places.

#include "Test.h"

#include "ServerFixture.h"

#include "game/SpawnBook.h"
#include "game/SpawnPlaces.h"

using namespace TestServer;
using namespace std::chrono_literals;
using Protocol::SpawnKind;
using SpawnPlaces::Group;

namespace
{
	constexpr std::uint32_t WORLD = 0x0000003C;
	constexpr std::uint32_t FRAME = 0x000A9AAF;  // a plugin's furniture
	constexpr std::uint32_t RAIDER = 0x0001D4D2;
	constexpr std::uint32_t FRAMES = 0xFF100000;
	constexpr std::uint32_t FIGHT = 0xFF200000;
	constexpr auto          MOST = static_cast<std::uint32_t>(Protocol::MAX_FRAME_SPAWNS_PER_PLAYER);
	constexpr auto          FIGHTERS = static_cast<std::uint32_t>(Protocol::MAX_SPAWNS_PER_PLAYER);

	Protocol::Spawn Frame(std::uint32_t a_id) { return { 0, a_id, FRAME, 0, WORLD, 1000.0f, 2000.0f, 100.0f, 0.5f, 0, 0, SpawnKind::kFrame }; }

	void Share(Fixture& a_f, PeerId a_peer, const Protocol::Spawn& a_spawn)
	{
		a_f.fake->Deliver(a_peer, Protocol::Encode(a_spawn, MT::kReportSpawn));
	}

	std::vector<Protocol::Spawn> Spawned(Fixture& a_f, PeerId a_peer)
	{
		return Decoded(Received(a_f, a_peer), MT::kSpawned, [](auto a_data) { return Protocol::DecodeSpawn(a_data); });
	}

	// Of those a_peer has just reported, how many the server gave them.
	std::ptrdiff_t Granted(Fixture& a_f, PeerId a_peer)
	{
		std::ptrdiff_t granted = 0;
		for (const auto& batch : Decoded(Received(a_f, a_peer), MT::kActorOwners, [](auto a_data) { return Protocol::DecodeOwners(a_data); })) {
			granted += std::ranges::count_if(batch, [](const auto& a_owner) { return a_owner.playerId != 0; });
		}
		return granted;
	}
}

TEST("frame places: a frame made during play names no quest and no alias on the wire")
{
	for (const auto type : { MT::kReportSpawn, MT::kSpawned }) {
		CHECK(Protocol::DecodeSpawn(Protocol::Encode(Frame(FRAMES), type)) == Frame(FRAMES));
		auto bad = Frame(FRAMES);
		bad.quest = 0x000250FE;
		CHECK(!Protocol::DecodeSpawn(Protocol::Encode(bad, type)));
		bad = Frame(FRAMES);
		bad.alias = 1;
		CHECK(!Protocol::DecodeSpawn(Protocol::Encode(bad, type)));
	}
	CHECK(SpawnPlaces::GroupOf(SpawnKind::kFrame) == Group::kFrame);
	CHECK(SpawnPlaces::GroupOf(SpawnKind::kSettler) == Group::kSettler);
	for (const auto kind : { SpawnKind::kPlain, SpawnKind::kQuestActor, SpawnKind::kEncounter }) {
		CHECK(SpawnPlaces::GroupOf(kind) == Group::kFight);
	}
}

TEST("frame places: our book holds 64 frames beside a full fight, whichever came first")
{
	const auto      now = SpawnBook::Clock::time_point{} + 1h;
	const auto      none = [](std::uint32_t) { return false; };
	SpawnBook::Ours ours;
	for (std::uint32_t i = 0; i < MOST; ++i) {
		CHECK(ours.Offer(FRAMES + i, 7, now, none, Group::kFrame));
	}
	CHECK(ours.Count(Group::kFrame) == 64);
	CHECK(!ours.Offer(FRAMES + MOST, 7, now, none, Group::kFrame));
	for (std::uint32_t i = 0; i < FIGHTERS; ++i) {
		CHECK(ours.Offer(FIGHT + i, 7, now, none));
	}
	CHECK(!ours.Offer(FIGHT + FIGHTERS, 7, now, none));
	CHECK(ours.HasRoom(Group::kSettler));

	SpawnBook::Ours fight;
	for (std::uint32_t i = 0; i < FIGHTERS; ++i) {
		CHECK(fight.Offer(FIGHT + i, 7, now, none));
	}
	CHECK(fight.Offer(FRAMES, 7, now, none, Group::kFrame));
}

TEST("frame places: the server passes on 64 of a player's frames beside a full fight, and a newcomer hears of them all")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });
	for (std::uint32_t i = 0; i < 13; ++i) {
		Share(f, 1, Frame(FRAMES + i));
	}
	CHECK(Granted(f, 1) == 13);  // one more than there was room for until 0.36
	for (std::uint32_t i = 13; i < MOST; ++i) {
		Share(f, 1, Frame(FRAMES + i));
	}
	for (std::uint32_t i = 0; i < FIGHTERS; ++i) {
		Share(f, 1, { 0, FIGHT + i, RAIDER, 0, WORLD, 1000.0f, 2000.0f, 100.0f, 0.5f });
	}
	CHECK(Granted(f, 1) == MOST - 13 + FIGHTERS);
	Share(f, 1, Frame(FRAMES + MOST));
	CHECK(Granted(f, 1) == 0);

	const auto toBob = Spawned(f, 2);
	CHECK(toBob.size() == MOST + FIGHTERS);
	CHECK(std::ranges::count(toBob, SpawnKind::kFrame, &Protocol::Spawn::kind) == MOST);
	CHECK(std::ranges::all_of(toBob, [&](const auto& a_spawn) { return a_spawn.playerId == alice; }));
	JoinAs(f, 3, "Carol");
	CHECK(Spawned(f, 3).size() == MOST + FIGHTERS);
}

TEST("frame places: the session holds 128 frames, says once that there are no more, and takes none away")
{
	Fixture f;
	for (PeerId peer = 1; peer <= 3; ++peer) {
		JoinAs(f, peer, std::format("Player {}", peer));
	}
	Clear(f, { 1, 2, 3 });
	for (std::uint32_t i = 0; i < MOST; ++i) {
		Share(f, 1, Frame(FRAMES + i));
		Share(f, 2, Frame(FRAMES + 0x1000 + i));
	}
	CHECK(Granted(f, 1) + Granted(f, 2) == 2 * 2 * MOST);  // each hears of the other's too
	Clear(f, { 1, 2, 3 });

	Share(f, 3, Frame(FRAMES + 0x2000));
	Share(f, 3, Frame(FRAMES + 0x2001));
	CHECK(Granted(f, 3) == 0);
	CHECK(f.Logged("power armor frames made during play, as many as it may"));
	CHECK(!f.Logged("spawn FF102000 from player"));  // and nothing more for each one refused
	CHECK(!f.Logged("spawn FF102001 from player"));
	Share(f, 3, { 0, FIGHT, RAIDER, 0, WORLD, 1000.0f, 2000.0f, 100.0f, 0.5f });
	CHECK(Granted(f, 3) == 1);

	JoinAs(f, 4, "Late");
	CHECK(Spawned(f, 4).size() == 2 * MOST + 1);
}
