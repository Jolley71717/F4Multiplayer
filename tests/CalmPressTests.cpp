// A calming perk on our copy of a fighting NPC (CalmPressRules.h): which word of its combat state is kept from the perk's
// script, and when it is said after all.

#include "Test.h"

#include "game/CalmPressRules.h"

#include <chrono>
#include <cstdint>

using namespace std::chrono_literals;

namespace
{
	using CalmPressRules::Book;
	using CalmPressRules::Clock;
	using CalmPressRules::EFFECT_SEEN;
	using CalmPressRules::Facts;
	using CalmPressRules::KEEP_FOR;
	using CalmPressRules::Notes;

	constexpr std::uint32_t  RAIDER = 0x0002BAEE;
	constexpr std::uint32_t  OTHER = 0x0002BAEA;
	constexpr std::uint32_t  HOLDUP = 0x000E1A52;
	constexpr std::uintptr_t FIGHT = 0x1000;
	constexpr std::uintptr_t NEW_FIGHT = 0x2000;
	constexpr std::uint32_t  LEFT = 0;
	constexpr std::uint32_t  ENTERED = 1;
	constexpr std::uint32_t  SEARCHES = 2;

	constexpr Facts HELD{ .controller = FIGHT, .effectOn = true };
	constexpr Facts NOT_HELD{ .controller = FIGHT, .effectOn = false };

	Book PressedAndHeld(Clock::time_point a_at)
	{
		Book book;
		book.Press(RAIDER, FIGHT, a_at);
		book.EffectBegan(RAIDER, HOLDUP, a_at + 50ms);
		return book;
	}
}

static_assert(Notes({ .npc = true, .copy = true, .fighting = true }));
static_assert(!Notes({ .npc = true, .copy = false, .fighting = true }), "an NPC our game runs has had its word as in the game alone");
static_assert(!Notes({ .npc = true, .copy = true, .fighting = false }), "one in no fight stays as it is");
static_assert(!Notes({ .npc = false, .copy = true, .fighting = true }));

TEST("calm press: the word that the pressed copy entered its fight is kept back while the perk's effect is on it")
{
	const auto t0 = Clock::now();
	Book       none;
	CHECK(none.Empty());
	CHECK(!none.Keeps(RAIDER, FIGHT, ENTERED, t0));  // nothing pressed: said as ever
	auto book = PressedAndHeld(t0);
	CHECK(!book.Empty());
	CHECK(book.Keeps(RAIDER, FIGHT, ENTERED, t0 + 100ms));  // the group's search ended
	CHECK(!book.Settle(RAIDER, HELD, t0 + 110ms));
	CHECK(book.Keeps(RAIDER, FIGHT, ENTERED, t0 + 500ms));  // the controller's first update, after the takeover
	CHECK(!book.Keeps(OTHER, FIGHT, ENTERED, t0 + 500ms));  // another NPC's own
	CHECK(!book.Keeps(RAIDER, FIGHT, SEARCHES, t0 + 500ms));
}

TEST("calm press: the calm stopped the fight: nothing is said later, and the next fight is a new one")
{
	const auto t0 = Clock::now();
	auto       book = PressedAndHeld(t0);
	CHECK(book.Keeps(RAIDER, FIGHT, ENTERED, t0 + 100ms));
	CHECK(!book.Keeps(RAIDER, 0, LEFT, t0 + 500ms));  // the script's StopCombat: no controller any more
	CHECK(book.Empty());
	CHECK(!book.Keeps(RAIDER, NEW_FIGHT, ENTERED, t0 + 600ms));
	CHECK(!book.Keeps(RAIDER, FIGHT, ENTERED, t0 + 700ms));  // a new controller at the old one's address

	auto unheard = PressedAndHeld(t0);  // the same, had nobody said that it left
	CHECK(unheard.Keeps(RAIDER, FIGHT, ENTERED, t0 + 100ms));
	CHECK(!unheard.Settle(RAIDER, { .controller = 0, .effectOn = true }, t0 + 500ms));
	CHECK(unheard.Empty());
}

TEST("calm press: a failed roll: the effect is over, the fight is not, and the word kept back is said once")
{
	const auto t0 = Clock::now();
	auto       book = PressedAndHeld(t0);
	CHECK(!book.Settle(RAIDER, NOT_HELD, t0 + 60ms));  // told as begun, not on it yet
	CHECK(!book.Settle(RAIDER, HELD, t0 + 80ms));
	CHECK(book.Keeps(RAIDER, FIGHT, ENTERED, t0 + 100ms));
	CHECK(book.Settle(RAIDER, NOT_HELD, t0 + 300ms));
	CHECK(!book.Settle(RAIDER, NOT_HELD, t0 + 310ms));
	CHECK(!book.Keeps(RAIDER, FIGHT, ENTERED, t0 + 320ms));  // from here on as ever

	auto nothingKept = PressedAndHeld(t0);
	CHECK(!nothingKept.Settle(RAIDER, HELD, t0 + 80ms));
	CHECK(!nothingKept.Settle(RAIDER, NOT_HELD, t0 + 300ms));  // no word came: none to say
	CHECK(nothingKept.Empty());

	auto neverOn = PressedAndHeld(t0);
	CHECK(neverOn.Keeps(RAIDER, FIGHT, ENTERED, t0 + 100ms));
	CHECK(neverOn.Settle(RAIDER, NOT_HELD, t0 + 50ms + EFFECT_SEEN));
}

TEST("calm press: a press that puts no effect on the NPC keeps nothing back")
{
	const auto t0 = Clock::now();
	Book       book;
	book.Press(RAIDER, FIGHT, t0);
	CHECK(!book.Keeps(RAIDER, FIGHT, ENTERED, t0 + 100ms));
	book.EffectBegan(OTHER, HOLDUP, t0 + 100ms);
	CHECK(!book.Keeps(RAIDER, FIGHT, ENTERED, t0 + 200ms));
	CHECK(!book.Settle(RAIDER, NOT_HELD, t0 + 200ms));
	CHECK(!book.Empty());  // its script may still come
	CHECK(!book.Settle(RAIDER, NOT_HELD, t0 + KEEP_FOR));
	CHECK(book.Empty());
}

TEST("calm press: it ends by itself with the word said, a second press keeps what is owed, and a full book drops the oldest")
{
	const auto t0 = Clock::now();
	auto       book = PressedAndHeld(t0);
	CHECK(book.Keeps(RAIDER, FIGHT, ENTERED, t0 + 100ms));
	CHECK(!book.Settle(RAIDER, HELD, t0 + KEEP_FOR - 1ms));
	CHECK(!book.Keeps(RAIDER, FIGHT, ENTERED, t0 + KEEP_FOR));
	CHECK(book.Settle(RAIDER, HELD, t0 + KEEP_FOR));

	auto again = PressedAndHeld(t0);
	CHECK(again.Keeps(RAIDER, FIGHT, ENTERED, t0 + 100ms));
	again.Press(RAIDER, FIGHT, t0 + 4s);
	CHECK(again.Settle(RAIDER, NOT_HELD, t0 + 4s + KEEP_FOR));

	Book none;
	none.Press(OTHER, 0, t0);  // in no fight
	none.Press(0, FIGHT, t0);
	CHECK(none.Empty());

	Book full;
	for (std::uint32_t i = 0; i <= CalmPressRules::MAX_PRESSED; ++i) {
		full.Press(0x100 + i, FIGHT, t0 + std::chrono::milliseconds(i));
		full.EffectBegan(0x100 + i, HOLDUP, t0 + std::chrono::milliseconds(i));
	}
	CHECK_EQ(full.All().size(), CalmPressRules::MAX_PRESSED);
	CHECK(!full.Keeps(0x100, FIGHT, ENTERED, t0 + 1s));
	CHECK(full.Keeps(0x101, FIGHT, ENTERED, t0 + 1s));
	CHECK(full.Keeps(0x100 + CalmPressRules::MAX_PRESSED, FIGHT, ENTERED, t0 + 1s));
}
