#include "Test.h"

#include "game/QuickLooks.h"

// When the quick list's look at another game's container opens its view and closes it (src/game/QuickLooks.h).

namespace
{
	using namespace QuickLooks;
	using namespace std::chrono_literals;

	constexpr std::uint32_t BOX = 0x0008'6214, CRATE = 0x0008'6215;
	const Clock::time_point T0{ 1h };
}

TEST("quick looks: a look opens once the list has shown the container for a moment, and closes the frame it goes")
{
	Looks looks;
	CHECK(looks.Step(T0, BOX, {}) == Act::kNone);
	CHECK(looks.Step(T0 + WAIT - 1ms, BOX, {}) == Act::kNone);
	CHECK(looks.Step(T0 + WAIT, BOX, {}) == Act::kOpen);
	CHECK(looks.Step(T0 + 1s, BOX, BOX) == Act::kNone);
	CHECK(looks.Step(T0 + 1s + 1ms, 0, BOX) == Act::kClose);
	CHECK(looks.Step(T0 + 1s + 2ms, 0, {}) == Act::kNone);
}

TEST("quick looks: from one box to the next the first closes at once, and the next waits its own moment")
{
	Looks looks;
	(void)looks.Step(T0, BOX, {});
	CHECK(looks.Step(T0 + WAIT, BOX, {}) == Act::kOpen);
	CHECK(looks.Step(T0 + 1s, CRATE, BOX) == Act::kClose);
	CHECK(looks.Step(T0 + 1s + 1ms, CRATE, {}) == Act::kNone);
	CHECK(looks.Step(T0 + 1s + WAIT, CRATE, {}) == Act::kOpen);
}

TEST("quick looks: walking past a row of boxes asks for none")
{
	Looks looks;
	for (std::uint32_t i = 0; i < 50; ++i) {
		CHECK(looks.Step(T0 + i * (WAIT - 1ms), BOX + i, {}) == Act::kNone);
	}
}

TEST("quick looks: one that opened nothing is tried again after a while, or once our player has looked away")
{
	Looks looks;
	(void)looks.Step(T0, BOX, {});
	const auto at = T0 + WAIT;
	CHECK(looks.Step(at, BOX, {}) == Act::kOpen);
	looks.NotNow(at);
	CHECK(looks.Step(at + RETRY - 1ms, BOX, {}) == Act::kNone);
	CHECK(looks.Step(at + RETRY, BOX, {}) == Act::kOpen);
	looks.NotNow(at + RETRY);
	CHECK(looks.Step(at + RETRY + 1ms, 0, {}) == Act::kNone);
	CHECK(looks.Step(at + RETRY + 2ms, BOX, {}) == Act::kNone);
	CHECK(looks.Step(at + RETRY + 2ms + WAIT, BOX, {}) == Act::kOpen);
}

TEST("quick looks: a view a save closed opens again in the next frame, as the list still shows the container")
{
	Looks looks;
	(void)looks.Step(T0, BOX, {});
	CHECK(looks.Step(T0 + WAIT, BOX, {}) == Act::kOpen);
	CHECK(looks.Step(T0 + 2s, BOX, BOX) == Act::kNone);
	CHECK(looks.Step(T0 + 2s + 1ms, BOX, {}) == Act::kOpen);
}
