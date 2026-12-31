// One HUD notice kept up long enough to read (src/game/NoticeHold.h).

#include "Test.h"

#include "game/NoticeHold.h"

namespace
{
	using namespace std::chrono_literals;
	using NoticeHold::Step;

	struct Hud
	{
		NoticeHold::Hold              hold;
		NoticeHold::Clock::time_point now{ 1000s };

		Step Frame(bool a_there, bool a_fading, NoticeHold::Clock::duration a_step = 16ms)
		{
			now += a_step;
			return hold.Update(now, a_there, a_fading);
		}
	};
}

TEST("notice hold: stopped as it would fade, played on once after the time to read it")
{
	Hud hud;
	hud.hold.Expect("the game crashed");
	CHECK(hud.hold.Text() == "the game crashed");
	for (int i = 0; i < 100; ++i) {
		CHECK(hud.Frame(false, false) == Step::kNone);  // waiting its turn
	}
	CHECK(hud.Frame(true, false) == Step::kNone);  // fading in
	CHECK(hud.Frame(true, true) == Step::kStop);
	const auto stopped = hud.now;
	auto       step = Step::kNone;
	while (step == Step::kNone && hud.now - stopped < 1min) {
		step = hud.Frame(true, true);
	}
	CHECK(step == Step::kPlay);
	CHECK(hud.now - stopped >= 5s);
	CHECK(hud.now - stopped < 5100ms);
	CHECK(hud.hold.Text().empty());
	CHECK(hud.Frame(true, true) == Step::kNone);  // fading out: left alone
}

TEST("notice hold: a menu or a loading screen between two updates is no reading time, and it is played on after")
{
	Hud hud;
	hud.hold.Expect("a");
	CHECK(hud.Frame(true, true) == Step::kStop);
	CHECK(hud.Frame(true, true, 10min) == Step::kNone);
	auto step = Step::kNone;
	for (int i = 0; i < 1000 && step == Step::kNone; ++i) {
		step = hud.Frame(true, true);
	}
	CHECK(step == Step::kPlay);
}

TEST("notice hold: a clip that is gone (a load cleared the HUD) ends it")
{
	Hud hud;
	hud.hold.Expect("a");
	CHECK(hud.Frame(true, true) == Step::kStop);
	CHECK(hud.Frame(false, false) == Step::kNone);
	CHECK(hud.hold.Text().empty());
}

TEST("notice hold: a stopped clip is seen through, whatever is asked for meanwhile")
{
	Hud hud;
	hud.hold.Expect("a");
	CHECK(hud.Frame(true, true) == Step::kStop);
	hud.hold.Expect("b");
	CHECK(hud.hold.Text() == "a");
	auto step = Step::kNone;
	for (int i = 0; i < 1000 && step == Step::kNone; ++i) {
		step = hud.Frame(true, true);
	}
	CHECK(step == Step::kPlay);
}

TEST("notice hold: a notice never seen on the HUD isn't looked for for ever")
{
	Hud hud;
	hud.hold.Expect("a");
	for (int i = 0; i < 61 * 10; ++i) {
		CHECK(hud.Frame(false, false, 100ms) == Step::kNone);
	}
	CHECK(hud.hold.Text().empty());
}

TEST("notice withdrawn: hidden for a while, the others not, and shown again when it is asked for again (#1424)")
{
	NoticeHold::Withdrawn               withdrawn;
	const NoticeHold::Clock::time_point now{ 1000s };
	CHECK(!withdrawn.Any(now));
	withdrawn.Add("You're down!", now);
	withdrawn.Add("30 s left", now + 1s);
	CHECK(withdrawn.Any(now + 1s));
	CHECK(withdrawn.Hides("You're down!"));
	CHECK(withdrawn.Hides("30 s left"));
	CHECK(!withdrawn.Hides("Helped up"));
	withdrawn.Asked("You're down!");  // down again
	CHECK(!withdrawn.Hides("You're down!"));
	CHECK(withdrawn.Hides("30 s left"));
	CHECK(withdrawn.Any(now + NoticeHold::WITHDRAWN_FOR));
	CHECK(!withdrawn.Any(now + 1s + NoticeHold::WITHDRAWN_FOR));
	CHECK(!withdrawn.Hides("30 s left"));
}

TEST("notice withdrawn: withdrawn twice, it is one, from the later time")
{
	NoticeHold::Withdrawn               withdrawn;
	const NoticeHold::Clock::time_point now{ 1000s };
	withdrawn.Add("a", now);
	withdrawn.Add("a", now + 10s);
	CHECK(withdrawn.Any(now + NoticeHold::WITHDRAWN_FOR));
	withdrawn.Asked("a");
	CHECK(!withdrawn.Any(now + 10s));
}

TEST("notice withdrawn: its clip goes to its end only when the HUD can't be left believing it still moves (#1424)")
{
	using NoticeHold::MayEnd;
	CHECK(MayEnd(true, false, true, 1, 20));    // at full strength, nothing moving
	CHECK(MayEnd(true, true, false, 1, 20));    // fading out: the HUD takes no new one, but looks again
	CHECK(MayEnd(true, false, false, 2, 13));   // another is sliding in: it keeps the HUD looking
	CHECK(!MayEnd(false, false, true, 2, 1));   // not begun
	CHECK(!MayEnd(true, false, false, 1, 6));   // the only one, and it still moves
	CHECK(!MayEnd(true, false, true, 2, NoticeHold::END_FRAME));  // there already
}

namespace
{
	// The HUD free from a_from on: what is given once it has settled.
	std::optional<std::string> NextOnceSettled(NoticeHold::InTurn& a_turn, NoticeHold::Clock::time_point a_from)
	{
		CHECK(!a_turn.Next(a_from, false, true));
		CHECK(!a_turn.Next(a_from + NoticeHold::SETTLED - 1ms, false, true));
		return a_turn.Next(a_from + NoticeHold::SETTLED, false, true);
	}
}

TEST("notices in turn: the next is given when the HUD has none up, not sooner")
{
	NoticeHold::InTurn                  turn;
	const NoticeHold::Clock::time_point now{ 1000s };
	CHECK(turn.Idle());
	CHECK(!turn.Next(now, false, true));
	turn.Push("down");
	turn.Push("warning");
	CHECK(!turn.Idle());
	CHECK(NextOnceSettled(turn, now) == "down");
	CHECK(turn.Given() == "down");
	CHECK(!turn.Next(now + 300ms, false, true));  // its clip isn't there yet
	CHECK(!turn.Next(now + 400ms, true, false));
	CHECK(!turn.Next(now + 10s, true, false));    // seen, so it is waited for however long it stands
	CHECK(!turn.Next(now + 11s, false, false));   // gone, but somebody else's is up
	CHECK(NextOnceSettled(turn, now + 12s) == "warning");
	CHECK(!turn.Next(now + 13s, true, false));
	CHECK(!turn.Next(now + 14s, false, true));
	CHECK(turn.Idle());
}

TEST("notices in turn: helped up at once, only the first was ever given, whatever else the HUD shows (#1424)")
{
	NoticeHold::InTurn                  turn;
	const NoticeHold::Clock::time_point now{ 1000s };
	turn.Push("down");
	turn.Push("warning");
	CHECK(NextOnceSettled(turn, now) == "down");
	for (auto at = 283ms; at < 1400ms; at += 33ms) {
		CHECK(!turn.Next(now + at, at > 310ms, false));  // up, and a friend's "joined" beside it
	}
	turn.Remove("down");
	turn.Remove("warning");
	CHECK(turn.Idle());
	CHECK(!turn.Next(now + 5s, false, true));
	turn.Push("down");  // the next down starts afresh
	CHECK(NextOnceSettled(turn, now + 6s) == "down");
}

TEST("notices in turn: one handed to the engine just before isn't on the HUD yet, and none is given behind it (#1424)")
{
	NoticeHold::InTurn                  turn;
	const NoticeHold::Clock::time_point now{ 1000s };
	turn.Push("down");
	CHECK(!turn.Next(now, false, true));           // looks free
	CHECK(!turn.Next(now + 33ms, false, false));   // "left" comes up
	CHECK(!turn.Next(now + 1s, false, false));
	turn.Remove("down");                           // helped up: it was never given
	CHECK(turn.Idle());
	turn.Push("down");
	CHECK(NextOnceSettled(turn, now + 3s) == "down");
}

TEST("notices in turn: a HUD that never shows its clips, or is never free, doesn't hold them for ever")
{
	NoticeHold::InTurn                  turn;
	const NoticeHold::Clock::time_point now{ 1000s };
	turn.Push("a");
	turn.Push("b");
	CHECK(NextOnceSettled(turn, now) == "a");
	const auto given = now + NoticeHold::SETTLED;
	CHECK(!turn.Next(given + NoticeHold::NOT_SEEN - 1ms, false, true));
	const auto gone = given + NoticeHold::NOT_SEEN;
	CHECK(!turn.Next(gone, false, false));
	CHECK(!turn.Next(gone + NoticeHold::MAX_BUSY - 1ms, false, false));
	CHECK(turn.Next(gone + NoticeHold::MAX_BUSY, false, false) == "b");
}
