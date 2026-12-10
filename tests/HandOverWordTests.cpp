// The old runner's last word on an NPC our hit took over (HandOverWord; specs/tla/NpcBlow.tla, NpcBlow_TakeoverWear and
// NpcBlow_FixTakeoverWear), and the server's side of it (TakeoverWord). Each test names what the players would see go
// wrong if it failed: a friend's grenade lost as their shot took the NPC over, or a blow dealt twice.

#include "Test.h"

#include "TakeoverWord.h"
#include "game/HandOverWord.h"

#include <chrono>
#include <limits>
#include <optional>

using namespace std::chrono_literals;

namespace
{
	constexpr std::uint32_t RAIDER = 0x0001A2B3;
	constexpr std::uint32_t HOST = 1;
	constexpr std::uint32_t BOB = 2;
	constexpr std::uint32_t CAROL = 3;

	bool Near(std::optional<float> a_value, float a_expected) { return a_value && *a_value > a_expected - 0.0001f && *a_value < a_expected + 0.0001f; }
}

TEST("hand-over word: Bob's grenade undone on his copy by an older report is taken off once the host's game's last word comes")
{
	// NpcBlow_TakeoverWear: a fire took 10 in the host's game (reported: 0.9), Bob's grenade went off, and that report
	// reached his copy after the blast, setting it back to 0.9. His shot took 0.2 and the raider over: 0.7 here, the shot
	// still on its way. The host's game dealt the blast (0.3) and its last word says 0.6.
	HandOverWord::Book book;
	const auto         now = HandOverWord::Clock::now();
	book.TookOver(RAIDER, HOST, 0.7f, 0.2f, now);
	CHECK(book.Waits(RAIDER, now));
	CHECK(book.From(RAIDER) == HOST);
	CHECK(Near(book.Word(RAIDER, 0.6f, now + 100ms), 0.3f));  // the blast, and not the shot: the host's game never took it
	CHECK(book.Lowered() == 1);
}

TEST("hand-over word: a blast Bob's copy already had is not taken off again (NpcBlow_HandOverDoubles)")
{
	// Bob's copy kept the blast's drop: 0.5 here after his shot of 0.2, and the host's game, which dealt the blast too,
	// says 0.7. A server that turned that into damage dealt the blast twice.
	HandOverWord::Book book;
	const auto         now = HandOverWord::Clock::now();
	book.TookOver(RAIDER, HOST, 0.5f, 0.2f, now);
	CHECK(!book.Word(RAIDER, 0.7f, now + 100ms));
	// A word that says more than our reading (a smaller blast there, or a report from before our hit) never raises ours.
	CHECK(!book.Word(RAIDER, 0.9f, now + 100ms));
	CHECK(book.Lowered() == 0);
}

TEST("hand-over word: a hit of ours the old runner took off before it let go is in its word, and not ours to add")
{
	// Bob's first shot (0.1) was taken off in the host's game (answered applied after the takeover's owners came); his
	// second (0.2) took the raider over and never reached it. Our reading 0.6: the host's word 0.7 has the first shot.
	HandOverWord::Book book;
	const auto         now = HandOverWord::Clock::now();
	book.TookOver(RAIDER, HOST, 0.6f, 0.3f, now);
	book.Applied(RAIDER, 0.1f, now + 50ms);
	CHECK(!book.Word(RAIDER, 0.8f, now + 100ms));  // nothing dealt there beyond our hits
	// Its word with a fire's 0.05 more: only that.
	CHECK(Near(book.Word(RAIDER, 0.75f, now + 150ms), 0.05f));
}

TEST("hand-over word: a second word (the last share, then the last reading) takes off only what the first did not")
{
	HandOverWord::Book book;
	const auto         now = HandOverWord::Clock::now();
	book.TookOver(RAIDER, HOST, 0.8f, 0.0f, now);
	CHECK(Near(book.Word(RAIDER, 0.7f, now + 50ms), 0.1f));
	CHECK(!book.Word(RAIDER, 0.7f, now + 60ms));   // the same again
	CHECK(!book.Word(RAIDER, 0.75f, now + 70ms));  // an older one, late
	CHECK(Near(book.Word(RAIDER, 0.6f, now + 80ms), 0.1f));
	CHECK(book.Lowered() == 2);
}

TEST("hand-over word: no word is taken without a takeover of ours, after KEEP, nor once forgotten")
{
	HandOverWord::Book book;
	const auto         now = HandOverWord::Clock::now();
	CHECK(!book.Waits(RAIDER, now));
	CHECK(!book.Word(RAIDER, 0.1f, now));
	book.TookOver(RAIDER, HOST, 0.8f, 0.0f, now);
	CHECK(!book.Waits(RAIDER, now + HandOverWord::KEEP));
	CHECK(!book.Word(RAIDER, 0.1f, now + HandOverWord::KEEP));
	book.TookOver(RAIDER, HOST, 0.8f, 0.0f, now);
	book.Forget(RAIDER);
	CHECK(!book.Word(RAIDER, 0.1f, now));
	book.TookOver(RAIDER, HOST, 0.8f, 0.0f, now);
	book.Expire(now + HandOverWord::KEEP);
	CHECK(book.Size() == 0);
}

TEST("hand-over word: a word with no number, or a drop under rounding, takes nothing off")
{
	HandOverWord::Book book;
	const auto         now = HandOverWord::Clock::now();
	book.TookOver(RAIDER, HOST, 0.8f, 0.0f, now);
	CHECK(!book.Word(RAIDER, std::numeric_limits<float>::quiet_NaN(), now));
	CHECK(!book.Word(RAIDER, 0.8f - HandOverWord::MIN_DROP / 2.0f, now));
	CHECK(Near(book.Word(RAIDER, -0.5f, now), 0.8f));  // clamped: all of it
	book.TookOver(RAIDER, HOST, std::numeric_limits<float>::infinity(), 0.0f, now + 1s);
	CHECK(book.TookOvers() == 1);
}

TEST("takeover word: the report of the game a takeover took the NPC from goes to the new runner alone, for WINDOW")
{
	TakeoverWord::Book book;
	const auto         now = TakeoverWord::Clock::now();
	book.Granted(RAIDER, HOST, BOB, now);
	CHECK(book.Forward(RAIDER, HOST, BOB, now + 100ms));
	CHECK(!book.Forward(RAIDER, CAROL, BOB, now + 100ms));  // anyone else's stale report: dropped as before
	CHECK(!book.Forward(RAIDER, HOST, CAROL, now + 100ms));  // it changed hands again since
	CHECK(!book.Forward(RAIDER, HOST, BOB, now + TakeoverWord::WINDOW));
	CHECK(!book.Forward(RAIDER + 1, HOST, BOB, now));
}

TEST("takeover word: a grant of an NPC nobody ran, or a later takeover, leaves no word of the one before")
{
	TakeoverWord::Book book;
	const auto         now = TakeoverWord::Clock::now();
	book.Granted(RAIDER, HOST, BOB, now);
	book.Granted(RAIDER, BOB, CAROL, now + 1s);
	CHECK(!book.Forward(RAIDER, HOST, BOB, now + 1s));
	CHECK(book.Forward(RAIDER, BOB, CAROL, now + 1s));
	book.Granted(RAIDER, 0, BOB, now + 2s);
	CHECK(!book.Forward(RAIDER, BOB, CAROL, now + 2s));
	CHECK(book.Size() == 0);
	book.Granted(RAIDER, HOST, BOB, now);
	book.Expire(now + TakeoverWord::WINDOW);
	CHECK(book.Size() == 0);
}
