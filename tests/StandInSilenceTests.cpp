// A friend's stand-in kept through a silence of theirs (StandInSilence): frozen where their newest state put it, for up to
// HOLD_LIMIT, and the NPCs that fought one that went anyway turned on the next. Their stand-in used to go at STALE_AFTER
// (5 s), and the NPCs fighting it stood with no target for over a minute (0.29.3 on the rig, an 8 s stall of their game).

#include "Test.h"

#include "Protocol.h"
#include "game/StandInSilence.h"
#include "game/StateBuffer.h"

#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <vector>

namespace
{
	using namespace std::chrono_literals;
	using StandInSilence::Clock;
	using StandInSilence::Foe;
	using StandInSilence::Verdict;

	const Clock::time_point t0 = Clock::time_point{} + 1h;

	// A friend who ran along x and then went silent at the returned moment: 10 states, 33 ms apart, the last one standing.
	Clock::time_point Ran(StateBuffer::Buffer& a_buffer)
	{
		Protocol::PlayerState state;
		state.worldspace = 0x3C;
		auto now = t0;
		for (std::uint32_t i = 1; i <= 10; ++i) {
			state.sequence = i;
			state.sentMs = Protocol::SentMs(now);
			state.x = 13.0f * static_cast<float>(i);
			state.speed = i < 10 ? 400.0f : 0.0f;
			a_buffer.Frame(now);
			CHECK(a_buffer.Push(state, now));
			now += 33ms;
		}
		return now - 33ms;
	}
}

TEST("stand-in silence: the hold is well past STALE_AFTER, and short of the hang watch's 15 s and the transport's 20 s")
{
	static_assert(StandInSilence::HOLD_LIMIT >= 2 * StateBuffer::STALE_AFTER);
	static_assert(StandInSilence::HOLD_LIMIT < 15s);
	static_assert(StandInSilence::FOE_KEEP > 20s);
	CHECK(StandInSilence::StaleAfter(true) == StandInSilence::HOLD_LIMIT);
	CHECK(StandInSilence::StaleAfter(false) == StateBuffer::STALE_AFTER);  // none is placed from a state that old
}

TEST("stand-in silence: a stand-in that stands is held at their newest state through an 8 s silence, standing; none is placed from it")
{
	StateBuffer::Buffer buffer;
	const auto          last = Ran(buffer);
	const auto          at = last + 8s;
	buffer.Frame(at);

	// As before: past STALE_AFTER, nothing to draw a new stand-in from.
	CHECK(!buffer.Sample(at).has_value());

	// Kept: the one that stands is held where the newest state is, standing, as in the first 5 s of a silence.
	buffer.staleAfter = StandInSilence::StaleAfter(true);
	const auto held = buffer.Sample(at);
	CHECK(held.has_value());
	if (held) {
		CHECK(held->held);
		CHECK(!held->ahead);
		CHECK(held->state.speed == 0.0f);
		CHECK(std::abs(held->state.x - 130.0f) < 0.01f);
		CHECK(held->state.sequence == 10);
	}
	CHECK(StandInSilence::Silent(true, at - last));

	// Past HOLD_LIMIT, it goes.
	CHECK(!buffer.Sample(last + StandInSilence::HOLD_LIMIT + 100ms).has_value());
	CHECK(!StandInSilence::Silent(true, StandInSilence::HOLD_LIMIT + 1ms));
}

TEST("stand-in silence: a moment's silence is no silence; with no stand-in, none")
{
	CHECK(!StandInSilence::Silent(true, 300ms));
	CHECK(!StandInSilence::Silent(true, StateBuffer::STALE_AFTER));
	CHECK(StandInSilence::Silent(true, StateBuffer::STALE_AFTER + 1ms));
	CHECK(!StandInSilence::Silent(false, 8s));
}

TEST("stand-in silence: why a friend has none, said with the first cause that holds")
{
	using StandInSilence::NoneFacts;
	using StandInSilence::WhyNone;
	CHECK(std::string_view{ WhyNone({ .sampled = false, .silence = 12s }) } == "they have been silent past the hold limit");
	CHECK(std::string_view{ WhyNone({ .sampled = false, .silence = 6s }) } == "no state of theirs to draw from");  // none stood to keep
	CHECK(std::string_view{ WhyNone({ .sampled = false, .heardAny = false }) } == "no state of theirs to draw from");
	CHECK(std::string_view{ WhyNone({ .beyond = true, .loading = true }) } == "they are in a place our game lacks");
	CHECK(std::string_view{ WhyNone({ .loading = true, .sameSpace = false }) } == "a loading screen is up");
	CHECK(std::string_view{ WhyNone({ .sameSpace = false }) } == "the state they are drawn from is in another space than ours");
	CHECK(std::string_view{ WhyNone({}) } == "the state they are drawn from is out of sight");
}

TEST("stand-in silence: the NPCs fighting a stand-in as it goes are kept for the next, for FOE_KEEP")
{
	StandInSilence::Book book;
	CHECK(book.Empty());
	book.Take(0xFF000801, { 0x0007BCF4, 0x0007BCE9, 0x0007BCF4, 0 }, t0);  // twice and none: once each, none left out
	CHECK((book.foes == std::vector<std::uint32_t>{ 0x0007BCF4, 0x0007BCE9 }));
	CHECK(book.from == 0xFF000801);

	// One that went with nobody on it leaves the ones kept waiting.
	book.Take(0xFF000900, {}, t0 + 2s);
	CHECK(book.from == 0xFF000801);
	CHECK(book.foes.size() == 2);

	// A newer fight's take the place of the older one's.
	book.Take(0xFF000A00, { 0x0001A4D7 }, t0 + 3s);
	CHECK((book.foes == std::vector<std::uint32_t>{ 0x0001A4D7 }));
	CHECK(book.from == 0xFF000A00);

	CHECK(book.Expire(t0 + 3s + StandInSilence::FOE_KEEP) == 0);
	CHECK(book.Expire(t0 + 3s + StandInSilence::FOE_KEEP + 1ms) == 1);
	CHECK(book.Empty());
	CHECK(book.from == 0);
}

TEST("stand-in silence: no more than FOES_MAX are kept")
{
	std::vector<std::uint32_t> many;
	for (std::uint32_t i = 1; i <= 40; ++i) {
		many.push_back(0x00100000 + i);
	}
	StandInSilence::Book book;
	book.Take(0xFF000801, many, t0);
	CHECK(book.foes.size() == StandInSilence::FOES_MAX);
}

TEST("stand-in silence: an NPC of ours, alive, near and free, is turned on the new stand-in")
{
	CHECK(StandInSilence::Judge(Foe{}) == Verdict::kTurn);
	CHECK(StandInSilence::Judge({ .distance = StandInSilence::FOE_REACH }) == Verdict::kTurn);
}

TEST("stand-in silence: one gone, dead, run by another game, on it already, fighting another or not hostile to it is dropped")
{
	CHECK(StandInSilence::Judge({ .present = false }) == Verdict::kGone);
	CHECK(StandInSilence::Judge({ .dead = true }) == Verdict::kDead);
	CHECK(StandInSilence::Judge({ .ours = false }) == Verdict::kNotOurs);
	CHECK(StandInSilence::Judge({ .onNew = true }) == Verdict::kAlready);
	CHECK(StandInSilence::Judge({ .onOther = true }) == Verdict::kBusy);
	CHECK(StandInSilence::Judge({ .hostile = false }) == Verdict::kFriendly);  // one of our own side that fought it by mistake
	CHECK(StandInSilence::Judge({ .process = false, .hostile = false }) == Verdict::kFriendly);
	CHECK(StandInSilence::Judge({ .present = false, .dead = true, .ours = false }) == Verdict::kGone);
	for (const auto verdict : { Verdict::kGone, Verdict::kDead, Verdict::kNotOurs, Verdict::kAlready, Verdict::kBusy, Verdict::kFriendly, Verdict::kTurn }) {
		CHECK(StandInSilence::Done(verdict));
		CHECK(StandInSilence::Name(verdict) != "?");
	}
}

TEST("stand-in silence: one with no AI process, talking, elsewhere or far waits (looked at again)")
{
	CHECK(StandInSilence::Judge({ .process = false }) == Verdict::kWait);
	CHECK(StandInSilence::Judge({ .talking = true }) == Verdict::kWait);
	CHECK(StandInSilence::Judge({ .sameSpace = false }) == Verdict::kWait);
	CHECK(StandInSilence::Judge({ .distance = StandInSilence::FOE_REACH + 1.0f }) == Verdict::kWait);
	CHECK(!StandInSilence::Done(Verdict::kWait));
	CHECK(StandInSilence::Name(Verdict::kWait) != "?");
}

TEST("stand-in silence: the new stand-in is fought only once it stands with its 3D and AI process, alive")
{
	using StandInSilence::Target;
	CHECK(StandInSilence::Ready(Target{}));
	CHECK(!StandInSilence::Ready({ .standing = false }));
	CHECK(!StandInSilence::Ready({ .has3D = false }));
	CHECK(!StandInSilence::Ready({ .process = false }));
	CHECK(!StandInSilence::Ready({ .dead = true }));
}
