#include "Test.h"

#include "game/FireHold.h"

#include <chrono>
#include <cstdint>

// The hold on a puppet's own gunfire after a replayed shot (game/FireHold.h): what arms it, what ends it, and that it
// has no time limit (specs/tla/WeaponFire.tla, fix "sticky").
namespace
{
	using AttackKind::Event;
	using FireHold::Clock;
	using namespace std::chrono_literals;

	constexpr std::uint32_t STAND_IN = 0xFF000801;
	constexpr std::uint32_t COPY = 0x0001A4D2;
	const Clock::time_point T0{ 100s };
}

TEST("fire hold: an armed puppet's own gunshot is held, however late it comes after the replay")
{
	FireHold::Book book;
	CHECK(!book.Armed(STAND_IN));
	// Never replayed on (our player, an NPC of ours): nothing is held.
	CHECK(!book.Holds(STAND_IN, Event::kFire, false, false, T0));

	CHECK(!book.Arm(STAND_IN, T0));
	CHECK(book.Armed(STAND_IN));
	const auto soon = book.Holds(STAND_IN, Event::kFire, false, false, T0 + 120ms);
	CHECK(soon && *soon == 120ms);
	// A wind-up (the Gatling laser's spin, a charged Gauss rifle): past the 1.5 s window of before, held all the same.
	const auto late = book.Holds(STAND_IN, Event::kFire, false, false, T0 + FireHold::LATE + 500ms);
	CHECK(late && *late == FireHold::LATE + 500ms);
	CHECK(book.Holds(STAND_IN, Event::kFire, false, false, T0 + 10min).has_value());
	// The hold stands after a fire too: a burst's second round is held as its first.
	CHECK(book.Armed(STAND_IN));
	// A clock read before the arm (another thread's): held, never a negative time.
	const auto early = book.Holds(STAND_IN, Event::kFire, false, false, T0 - 5ms);
	CHECK(early && *early == Clock::duration::zero());
}

TEST("fire hold: a throw's release and a swing are not the hold's")
{
	FireHold::Book book;
	book.Arm(STAND_IN, T0);
	CHECK(!book.Holds(STAND_IN, Event::kFire, true, false, T0 + 100ms));  // ThrowReplays holds it
	CHECK(!book.Holds(STAND_IN, Event::kSwing, false, false, T0 + 100ms));
	CHECK(book.Armed(STAND_IN));  // and the hold stays for the gunshot
	CHECK(book.Holds(STAND_IN, Event::kFire, false, false, T0 + 100ms).has_value());
}

TEST("fire hold: each replay decides: held arms or renews it, anything else forgets it")
{
	FireHold::Book book;
	book.Arm(STAND_IN, T0);
	// The next replay held too (the second round of a pair): the time is counted from it.
	book.Arm(STAND_IN, T0 + 700ms);
	const auto since = book.Holds(STAND_IN, Event::kFire, false, false, T0 + 1s);
	CHECK(since && *since == 300ms);
	// A replay that lets its fire go (the trails on: inert; a flamer: the engine's), before the graph is told: its fire
	// leaves the gun, and so does any held one's still to come (README, "Seen, and left as they are").
	book.Forget(STAND_IN);
	CHECK(!book.Armed(STAND_IN));
	CHECK(!book.Holds(STAND_IN, Event::kFire, false, false, T0 + 1100ms));
	// Held again by the next held replay.
	book.Arm(STAND_IN, T0 + 2s);
	CHECK(book.Holds(STAND_IN, Event::kFire, false, false, T0 + 2s).has_value());
	// Forgetting one actor leaves the others.
	book.Arm(COPY, T0 + 2s);
	book.Forget(STAND_IN);
	CHECK(book.Armed(COPY));
	CHECK(book.Size() == 1);
}

TEST("fire hold: a puppet that stops being one, or whose AI our game runs now, fires as its own")
{
	FireHold::Book book;
	// Our copy of an NPC, held (its missile with no inert launch); then our game runs the NPC before its mirror is let go
	// of: its own shot is never held, and the hold is gone for good.
	book.Arm(COPY, T0);
	CHECK(!book.Holds(COPY, Event::kFire, false, true, T0 + 3s));
	CHECK(!book.Armed(COPY));
	CHECK(!book.Holds(COPY, Event::kFire, false, false, T0 + 4s));
	// A throw of one our game runs leaves the hold as it is (not the hold's to judge).
	book.Arm(COPY, T0 + 5s);
	CHECK(!book.Holds(COPY, Event::kFire, true, true, T0 + 5s));
	CHECK(book.Armed(COPY));

	// The friend leaves (their stand-in deleted), or the mirror is let go of: WeaponFire::EndReplays.
	book.Arm(STAND_IN, T0);
	book.Forget(STAND_IN);
	CHECK(!book.Holds(STAND_IN, Event::kFire, false, false, T0 + 1s));
	// A load, the session's end, a save (EndAllReplays): nothing is held.
	book.Arm(STAND_IN, T0);
	book.Clear();
	CHECK(book.Size() == 0);
	CHECK(!book.Holds(STAND_IN, Event::kFire, false, false, T0 + 1s));
	CHECK(!book.Holds(COPY, Event::kFire, false, false, T0 + 1s));
}

TEST("fire hold: the book never grows past its room; the hold armed longest ago gives its place")
{
	FireHold::Book book;
	for (std::uint32_t i = 0; i < FireHold::MAX_ARMED; ++i) {
		CHECK(!book.Arm(0xFF001000 + i, T0 + std::chrono::milliseconds(i)));
	}
	CHECK(book.Size() == FireHold::MAX_ARMED);
	// One armed already is renewed in place.
	CHECK(!book.Arm(0xFF001000 + 5, T0 + 1s));
	CHECK(book.Size() == FireHold::MAX_ARMED);
	// A new one takes the oldest's place (the first armed; the sixth was renewed).
	CHECK(book.Arm(STAND_IN, T0 + 2s));
	CHECK(book.Size() == FireHold::MAX_ARMED);
	CHECK(!book.Armed(0xFF001000));
	CHECK(book.Armed(0xFF001000 + 1));
	CHECK(book.Armed(0xFF001000 + 5));
	CHECK(book.Armed(STAND_IN));
	CHECK(book.Arm(COPY, T0 + 3s));
	CHECK(!book.Armed(0xFF001000 + 1));
	CHECK(book.Armed(0xFF001000 + 5));
}

TEST("fire hold: the 2026-12-02 soak's trails-off burst, every fire as late as past the window, is held")
{
	// WeaponFire_Soak1202.cfg with fix "sticky": four clicks 1.4 s apart, two replays a click, each held (the trails
	// off), the graph's fires coming late. Every one is held; with the window of before, one 1.6 s after its replay was not.
	FireHold::Book book;
	int            held = 0;
	for (int click = 0; click < 4; ++click) {
		const auto at = T0 + click * 1400ms;
		book.Arm(STAND_IN, at);
		book.Arm(STAND_IN, at + 50ms);
		held += book.Holds(STAND_IN, Event::kFire, false, false, at + 60ms).has_value();
	}
	const auto last = book.Holds(STAND_IN, Event::kFire, false, false, T0 + 3 * 1400ms + 50ms + 1600ms);
	held += last.has_value();
	CHECK(held == 5);
	CHECK(last && *last >= FireHold::LATE);
}
