// Our player's hit on an NPC nobody runs, as another game's offer to run it wins (UnrunBlows; specs/tla/NpcBlow.tla,
// NpcBlow_HandOffHit and NpcBlow_FixHandOffHit). Each test names what the players would see go wrong if it failed: the
// hit undone by the new runner's health.

#include "Test.h"

#include "game/UnrunBlows.h"

#include <chrono>
#include <optional>

using namespace std::chrono_literals;
using UnrunBlows::Book;
using Clock = UnrunBlows::Clock;

namespace
{
	constexpr std::uint32_t RAIDER = 0x0001A2B3;
	constexpr std::uint32_t US = 2;
	constexpr std::uint32_t FRIEND = 1;

	bool Near(std::optional<float> a_value, float a_expected) { return a_value && *a_value > a_expected - 0.0001f && *a_value < a_expected + 0.0001f; }
}

TEST("unrun blows: a hit on an NPC nobody runs goes to the game named its runner")
{
	// NpcBlow_HandOffHit: the friend's offer won; our hit took a quarter off here.
	Book       book;
	const auto now = Clock::now();
	book.OurHit(RAIDER, 0.75f, 0.25f, now);
	CHECK(book.Booked() == 1);
	CHECK(Near(book.Named(RAIDER, FRIEND, US, 0.75f), 0.25f));
	CHECK(book.Size() == 0);
	CHECK(book.Sent() == 1);
	CHECK(!book.Named(RAIDER, FRIEND, US, 0.75f));  // sent once
}

TEST("unrun blows: the health before the first hit stands, so every hit until the answer goes")
{
	Book       book;
	const auto now = Clock::now();
	book.OurHit(RAIDER, 0.8f, 0.2f, now);
	book.OurHit(RAIDER, 0.5f, 0.3f, now + 100ms);  // a second shot before the owners came
	CHECK(Near(book.Named(RAIDER, FRIEND, US, 0.5f), 0.5f));
}

TEST("unrun blows: named ours, the hits were real here; named nobody, they wait")
{
	Book       book;
	const auto now = Clock::now();
	book.OurHit(RAIDER, 0.75f, 0.25f, now);
	CHECK(!book.Named(RAIDER, 0, US, 0.75f));  // released again: still nobody's
	CHECK(book.Size() == 1);
	CHECK(!book.Named(RAIDER, US, US, 0.75f));  // our offer won
	CHECK(book.Size() == 0);
}

TEST("unrun blows: a dead one, or one healed back, sends nothing")
{
	Book       book;
	const auto now = Clock::now();
	book.OurHit(RAIDER, 0.0f, 0.4f, now);
	CHECK(!book.Named(RAIDER, FRIEND, US, std::nullopt));  // dead here: its death went with the hit
	book.OurHit(RAIDER, 0.9f, 0.1f, now);
	CHECK(!book.Named(RAIDER, FRIEND, US, 1.0f));  // a stimpak's worth back: nothing lost
	book.OurHit(RAIDER, 0.9f, 0.0f, now);          // a hit with no figure: what it left
	CHECK(!book.Named(RAIDER, FRIEND, US, 0.9f));
}

TEST("unrun blows: forgotten after a while, and capped")
{
	Book       book;
	const auto now = Clock::now();
	book.OurHit(RAIDER, 0.5f, 0.5f, now);
	book.Expire(now + UnrunBlows::KEEP - 1ms);
	CHECK(book.Size() == 1);
	book.Expire(now + UnrunBlows::KEEP);
	CHECK(book.Size() == 0);
	for (std::uint32_t i = 0; i < UnrunBlows::MAX_TRACKED + 10; ++i) {
		book.OurHit(0x01000000 + i, 0.5f, 0.1f, now);
	}
	CHECK(book.Size() == UnrunBlows::MAX_TRACKED);
	// The health it starts from is never above full.
	Book full;
	full.OurHit(RAIDER, 0.95f, 0.5f, now);
	CHECK(Near(full.Named(RAIDER, FRIEND, US, 0.5f), 0.5f));
}
