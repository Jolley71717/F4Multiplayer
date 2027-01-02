// A calming perk on our copy of a fighting NPC (CalmPressRules.h): which word of its combat state only repeats the fight
// it was pressed in, and is kept from the perk's script.

#include "Test.h"

#include "game/CalmPressRules.h"

#include <chrono>
#include <cstdint>

using namespace std::chrono_literals;

namespace
{
	using CalmPressRules::Book;
	using CalmPressRules::Clock;
	using CalmPressRules::Notes;

	constexpr std::uint32_t  RAIDER = 0x0002BAEE;
	constexpr std::uint32_t  OTHER = 0x0002BAEA;
	constexpr std::uintptr_t FIGHT = 0x1000;
	constexpr std::uintptr_t NEW_FIGHT = 0x2000;
	constexpr std::uint32_t  LEFT = 0;
	constexpr std::uint32_t  ENTERED = 1;
	constexpr std::uint32_t  SEARCHES = 2;
}

static_assert(Notes({ .npc = true, .copy = true, .fighting = true }));
static_assert(!Notes({ .npc = true, .copy = false, .fighting = true }), "an NPC our game runs has had its word as in the game alone");
static_assert(!Notes({ .npc = true, .copy = true, .fighting = false }), "one in no fight stays as it is");
static_assert(!Notes({ .npc = false, .copy = true, .fighting = true }));

TEST("calm press: the word that the pressed copy entered its fight is kept back, from both places that say it")
{
	Book       book;
	const auto t0 = Clock::now();
	CHECK(!book.Repeats(RAIDER, FIGHT, ENTERED, t0));  // nothing pressed: said as ever
	book.Pressed(RAIDER, FIGHT, t0);
	CHECK(book.Repeats(RAIDER, FIGHT, ENTERED, t0 + 100ms));  // the group's search ended
	CHECK(book.Repeats(RAIDER, FIGHT, ENTERED, t0 + 500ms));  // the controller's first update, after the takeover
	CHECK(!book.Repeats(OTHER, FIGHT, ENTERED, t0 + 500ms));  // another NPC's own
}

TEST("calm press: that it left combat or searches is said, and a fight after the calm is a new one")
{
	Book       book;
	const auto t0 = Clock::now();
	book.Pressed(RAIDER, FIGHT, t0);
	CHECK(!book.Repeats(RAIDER, FIGHT, SEARCHES, t0 + 100ms));
	CHECK(book.Repeats(RAIDER, FIGHT, ENTERED, t0 + 200ms));  // still the same fight
	CHECK(!book.Repeats(RAIDER, 0, LEFT, t0 + 500ms));        // the script's StopCombat: no controller any more
	CHECK(!book.Repeats(RAIDER, NEW_FIGHT, ENTERED, t0 + 600ms));
	CHECK(!book.Repeats(RAIDER, FIGHT, ENTERED, t0 + 700ms));  // a new controller at the old one's address
}

TEST("calm press: it ends by itself, a second press begins it anew, and a full book drops the oldest")
{
	Book       book;
	const auto t0 = Clock::now();
	book.Pressed(RAIDER, FIGHT, t0);
	CHECK(!book.Repeats(RAIDER, FIGHT, ENTERED, t0 + CalmPressRules::REPEAT_FOR));
	book.Pressed(RAIDER, FIGHT, t0);
	book.Pressed(RAIDER, NEW_FIGHT, t0 + 4s);
	CHECK(book.Repeats(RAIDER, NEW_FIGHT, ENTERED, t0 + 8s));
	book.Pressed(OTHER, 0, t0);  // in no fight: not kept
	CHECK(!book.Repeats(OTHER, 0, ENTERED, t0));
	book.Pressed(0, FIGHT, t0);
	CHECK(!book.Repeats(0, FIGHT, ENTERED, t0));

	Book full;
	for (std::uint32_t i = 0; i <= CalmPressRules::MAX_PRESSED; ++i) {
		full.Pressed(0x100 + i, FIGHT, t0 + std::chrono::milliseconds(i));
	}
	CHECK(!full.Repeats(0x100, FIGHT, ENTERED, t0 + 1s));
	CHECK(full.Repeats(0x101, FIGHT, ENTERED, t0 + 1s));
	CHECK(full.Repeats(0x100 + CalmPressRules::MAX_PRESSED, FIGHT, ENTERED, t0 + 1s));
}
