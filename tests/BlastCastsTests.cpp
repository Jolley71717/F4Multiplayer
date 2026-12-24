// The poison or radiation of an explosion that went off in a friend's game alone and struck our stand-in there: cast on our
// player once, and never when the explosion went off here too (BlastCasts, RemoteEdits::KeptAlone).

#include "Test.h"

#include "game/RemoteEdits.h"
#include "net/BlastCasts.h"

using namespace std::chrono_literals;

namespace
{
	using Clock = BlastCasts::Clock;

	constexpr std::uint32_t FRIEND = 2, BLAST = 0xFF001234, BASE = 0x000E574F;

	BlastCasts::Cast Reported(std::uint32_t a_blast = BLAST) { return { FRIEND, a_blast, BASE, 0x0001A4D7, 0 }; }

	constexpr auto NONE_HERE = [](std::uint32_t) { return std::optional{ false }; };
	constexpr auto ONE_HERE = [](std::uint32_t) { return std::optional{ true }; };

	// Frames of 100 ms from a_from up to and including a_to: how many casts were made.
	template <class Here>
	std::size_t Casts(BlastCasts& a_casts, Clock::time_point a_from, Clock::time_point a_to, Here&& a_here)
	{
		std::size_t made = 0;
		for (auto at = a_from; at <= a_to; at += 100ms) {
			made += a_casts.Due(at, a_here).size();
		}
		return made;
	}
}

TEST("blast casts: an explosion that went off in the friend's game alone is cast once")
{
	BlastCasts casts;
	const auto t = Clock::now();
	CHECK(casts.Hear(Reported(), t));
	CHECK(Casts(casts, t, t + BlastCasts::HOLD - 1ms, NONE_HERE) == 0u);
	const auto due = casts.Due(t + BlastCasts::HOLD, NONE_HERE);
	REQUIRE(due.size() == 1u);
	CHECK(due[0].base == BASE);
	CHECK(due[0].attacker == 0x0001A4D7u);
	CHECK(Casts(casts, t + BlastCasts::HOLD, t + 30s, NONE_HERE) == 0u);
}

TEST("blast casts: an explosion that is here too as the message comes is not cast")
{
	BlastCasts casts;
	const auto t = Clock::now();
	CHECK(casts.Hear(Reported(), t));
	CHECK(casts.Due(t, ONE_HERE).empty());
	// Gone from our world again within the wait: still not cast.
	CHECK(Casts(casts, t + 100ms, t + 30s, NONE_HERE) == 0u);
	CHECK(casts.Dropped() == 1u);
}

TEST("blast casts: an explosion that goes off here after the message came is not cast")
{
	BlastCasts casts;
	const auto t = Clock::now();
	CHECK(casts.Hear(Reported(), t));
	CHECK(Casts(casts, t, t + 800ms, NONE_HERE) == 0u);
	CHECK(casts.Due(t + 900ms, ONE_HERE).empty());
	CHECK(Casts(casts, t + BlastCasts::HOLD, t + 30s, NONE_HERE) == 0u);
}

TEST("blast casts: an explosion that goes off here after the cast is told once, for the log")
{
	BlastCasts casts;
	const auto t = Clock::now();
	CHECK(casts.Hear(Reported(), t));
	CHECK(casts.Late(t, ONE_HERE).empty());  // still held: nothing was cast
	REQUIRE(casts.Due(t + BlastCasts::HOLD, NONE_HERE).size() == 1u);
	CHECK(casts.Late(t + 2s, NONE_HERE).empty());
	CHECK(casts.Late(t + 3s, ONE_HERE).size() == 1u);
	CHECK(casts.Late(t + 4s, ONE_HERE).empty());
	// One never cast is never told.
	CHECK(casts.Hear(Reported(BLAST + 1), t + 4s));
	CHECK(casts.Due(t + 4s, ONE_HERE).empty());
	CHECK(casts.Late(t + 6s, ONE_HERE).empty());
}

TEST("blast casts: another kind of explosion here stops nothing")
{
	BlastCasts casts;
	const auto t = Clock::now();
	CHECK(casts.Hear(Reported(), t));
	CHECK(Casts(casts, t, t + 2s, [](std::uint32_t a_base) { return std::optional{ a_base != BASE }; }) == 1u);
}

TEST("blast casts: the same explosion reported twice is cast once, before and after its cast")
{
	BlastCasts casts;
	const auto t = Clock::now();
	CHECK(casts.Hear(Reported(), t));
	CHECK(!casts.Hear(Reported(), t + 200ms));
	CHECK(Casts(casts, t, t + 2s, NONE_HERE) == 1u);
	CHECK(!casts.Hear(Reported(), t + 2s));
	CHECK(Casts(casts, t + 2s, t + 5s, NONE_HERE) == 0u);
	// One dropped stays dropped.
	CHECK(casts.Hear(Reported(BLAST + 1), t + 5s));
	CHECK(casts.Due(t + 5s, ONE_HERE).empty());
	CHECK(!casts.Hear(Reported(BLAST + 1), t + 5s + 100ms));
	CHECK(Casts(casts, t + 5s + 100ms, t + 8s, NONE_HERE) == 0u);
}

TEST("blast casts: two explosions, or two friends' that share an id, are each cast")
{
	BlastCasts casts;
	const auto t = Clock::now();
	auto       other = Reported();
	other.reporter = FRIEND + 1;
	CHECK(casts.Hear(Reported(), t));
	CHECK(casts.Hear(Reported(BLAST + 1), t));
	CHECK(casts.Hear(other, t));
	CHECK(Casts(casts, t, t + 2s, NONE_HERE) == 3u);
}

TEST("blast casts: nothing is cast when the explosion isn't named, or our world can't be looked at")
{
	BlastCasts casts;
	const auto t = Clock::now();
	CHECK(!casts.Hear(Reported(0), t));
	CHECK(casts.Hear(Reported(), t));
	CHECK(casts.Due(t, [](std::uint32_t) { return std::optional<bool>{}; }).empty());
	CHECK(Casts(casts, t + 100ms, t + 3s, NONE_HERE) == 0u);
}

TEST("blast casts: an explosion is named only when the record of that very one says it was kept in that game alone")
{
	using namespace RemoteEdits;
	const Spot at{ 0, 0x3C, 100.0f, 0.0f, 0.0f };
	const auto t = Clock::now();
	const Seen kept{ at, 500.0f, Fate::kOurs, t, BLAST, true };
	CHECK(KeptAlone(kept, BLAST));
	// Found by where it was, not by its reference; or the hit names none.
	CHECK(!KeptAlone(kept, BLAST + 1));
	CHECK(!KeptAlone(Seen{ at, 500.0f, Fate::kOurs, t, 0, true }, 0));
	CHECK(!KeptAlone(std::nullopt, BLAST));
	// It goes off in the other games too, or whose it was isn't known.
	CHECK(!KeptAlone(Seen{ at, 500.0f, Fate::kShared, t, BLAST, true }, BLAST));
	CHECK(!KeptAlone(Seen{ at, 500.0f, Fate::kEachOwn, t, BLAST, true }, BLAST));
	CHECK(!KeptAlone(Seen{ at, 500.0f, Fate::kOurs, t, BLAST, false }, BLAST));
}
