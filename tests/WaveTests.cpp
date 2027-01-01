// A wave of 40 to 80 enemies a mod's script places at once in one player's game: all of them get a place among the
// shared ones, the nearest first when more come than fit, and only the nearest keep the full state rate
// (game/SpawnPlaces.h, game/WaveOrder.h).

#include "Test.h"

#include "ServerFixture.h"

#include "game/SpawnBook.h"
#include "game/SpawnPlaces.h"
#include "game/WaveOrder.h"

#include <algorithm>
#include <limits>
#include <vector>

using namespace TestServer;
using namespace std::chrono_literals;
using SpawnPlaces::Group;
using WaveOrder::Item;

namespace
{
	constexpr std::uint32_t WORLD = 0x0000003C;
	constexpr std::uint32_t RAIDER = 0x0001D4D2;
	constexpr std::uint32_t WAVE = 0xFF100000;
	constexpr auto          PLACES = static_cast<std::uint32_t>(Protocol::MAX_SPAWNS_PER_PLAYER);

	void Share(Fixture& a_f, PeerId a_peer, std::uint32_t a_id)
	{
		a_f.fake->Deliver(a_peer, Protocol::Encode(Protocol::Spawn{ 0, a_id, RAIDER, 0, WORLD, 1000.0f, 2000.0f, 100.0f, 0.5f }, MT::kReportSpawn));
	}

	std::size_t HeardOf(Fixture& a_f, PeerId a_peer)
	{
		return Decoded(Received(a_f, a_peer), MT::kSpawned, [](auto a_data) { return Protocol::DecodeSpawn(a_data); }).size();
	}
}

TEST("waves: 60 enemies placed at once, and 80 in two games at the same time, all reach the others")
{
	Fixture f;
	f.HoldClock();
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	JoinAs(f, 3, "Carol");
	Clear(f, { 1, 2, 3 });
	for (std::uint32_t i = 0; i < 60; ++i) {
		Share(f, 1, WAVE + i);
	}
	CHECK(HeardOf(f, 2) == 60);
	for (std::uint32_t i = 60; i < 80; ++i) {
		Share(f, 1, WAVE + i);
	}
	for (std::uint32_t i = 0; i < 80; ++i) {
		Share(f, 2, WAVE + 0x1000 + i);
	}
	Clear(f, { 1, 2 });
	CHECK(HeardOf(f, 3) == 160);
	CHECK(!f.Logged("refused"));
}

TEST("waves: a second wave right after a full one comes in at eight a second; settlers and frames keep their two")
{
	Fixture f;
	f.HoldClock();
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	for (std::uint32_t i = 0; i < PLACES; ++i) {
		Share(f, 1, WAVE + i);
	}
	for (std::uint32_t i = 0; i < PLACES; ++i) {
		f.fake->Deliver(1, Protocol::Encode(Protocol::ActorDeath{ WAVE + i, 999, true, 1000.0f, 2000.0f, 100.0f }, MT::kReportDeath));
	}
	Clear(f, { 1, 2 });
	f.Advance(1s);
	for (std::uint32_t i = 0; i < 20; ++i) {
		Share(f, 1, WAVE + 0x1000 + i);
	}
	CHECK(HeardOf(f, 2) == 8);

	CHECK(SpawnPlaces::LimitOf(Group::kFight).perSecond == 8.0);
	CHECK(SpawnPlaces::LimitOf(Group::kSettler).perSecond == 2.0);
	CHECK(SpawnPlaces::LimitOf(Group::kFrame).perSecond == 2.0);
}

TEST("waves: one past our places is not offered, takes none from those shared, and is offered once one is free")
{
	const auto      now = SpawnBook::Clock::time_point{} + 1h;
	const auto      none = [](std::uint32_t) { return false; };
	SpawnBook::Ours ours;
	for (std::uint32_t i = 0; i < PLACES; ++i) {
		const auto id = ours.Offer(WAVE + i, 7, now, none);
		REQUIRE(id);
		CHECK(ours.Answered(*id, 1, 1, now));
	}
	CHECK(!ours.HasRoom(Group::kFight));
	CHECK(!ours.Offer(WAVE + PLACES, 7, now, none));
	for (std::uint32_t i = 0; i < PLACES; ++i) {
		CHECK(ours.IdOf(WAVE + i) != 0);
	}
	CHECK(ours.Answered(ours.IdOf(WAVE + 5), 0, 1, now));  // it died
	CHECK(ours.Offer(WAVE + PLACES, 7, now, none));
	CHECK(SpawnBook::Theirs::MAX == SpawnPlaces::InSession());
}

TEST("waves: the nearest come first, only while more wait than fit; one with no place in common or no finite spot comes last")
{
	CHECK(!WaveOrder::Sorts(60, 96));
	CHECK(!WaveOrder::Sorts(96, 96));
	CHECK(WaveOrder::Sorts(97, 96));
	CHECK(WaveOrder::Sorts(1, 0));

	std::vector<Item> wave{ { 900.0f, 1 }, { WaveOrder::NOBODY, 2 }, { 100.0f, 3 }, { WaveOrder::Sane(std::numeric_limits<float>::quiet_NaN()), 4 }, { 100.0f, 5 } };
	std::ranges::sort(wave, WaveOrder::Nearer);
	std::vector<std::uint32_t> order;
	for (const auto& item : wave) {
		order.push_back(item.id);
	}
	CHECK((order == std::vector<std::uint32_t>{ 3, 5, 1, 2, 4 }));
}

TEST("waves: of 80 fighting the 24 nearest a friend keep the full rate; of 24 all do")
{
	std::vector<Item> fighting;
	for (std::uint32_t i = 0; i < 80; ++i) {
		fighting.push_back({ static_cast<float>((i * 37) % 80) * 50.0f, i });  // in no order
	}
	const auto slowed = WaveOrder::Beyond(fighting);
	CHECK(slowed.size() == 80 - WaveOrder::FULL_RATE);
	for (std::uint32_t i = 0; i < 80; ++i) {
		CHECK(slowed.contains(i) == ((i * 37) % 80 >= WaveOrder::FULL_RATE));
	}
	fighting.resize(WaveOrder::FULL_RATE);
	CHECK(WaveOrder::Beyond(fighting).empty());
	fighting.clear();
	CHECK(WaveOrder::Beyond(fighting).empty());
}
