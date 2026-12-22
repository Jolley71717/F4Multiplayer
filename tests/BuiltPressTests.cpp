#include "Test.h"

#include "../bot/BuiltPress.h"

// F4MPBot's presses on built pieces (bot/BuiltPress.h), as a friend's game sends one.

using Protocol::BuiltWant;

TEST("bot: a press on a built piece is read, one or several")
{
	const auto one = BuiltPress::Parse("138BF4:open:6");
	REQUIRE(one);
	REQUIRE(one->size() == 1);
	CHECK((one->front() == BuiltPress::Press{ 0x00138BF4, BuiltWant::kOpen, 6 }));
	const auto two = BuiltPress::Parse("00138BF4:closed:0,000C01D0:press:12");
	REQUIRE(two);
	REQUIRE(two->size() == 2);
	CHECK((two->front() == BuiltPress::Press{ 0x00138BF4, BuiltWant::kClosed, 0 }));
	CHECK((two->back() == BuiltPress::Press{ 0x000C01D0, BuiltWant::kPress, 12 }));
}

TEST("bot: a press that is not whole is refused, and with it the flag")
{
	for (const auto* wrong : { "", "138BF4", "138BF4:open", "138BF4:off:6", ":open:6", "0:open:6", "138BF4:open:", "138BF4:open:-1", "138BF4:open:6s", "xyz:open:6", "138BF4:open:6,", "138BF4:open:6,C01D0" }) {
		CHECK(!BuiltPress::Parse(wrong));
	}
}
