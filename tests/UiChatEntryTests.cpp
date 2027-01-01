#include "Test.h"

#include "game/UiChatEntry.h"

// The chat's typed line and its list (src/game/UiChatEntry.h).

using namespace UiChatEntry;

TEST("chat entry: letters of any keyboard are typed and taken back whole")
{
	std::string typed;
	for (const std::uint32_t character : { 0x48u, 0xE9u, 0x416u, 0x3042u, 0x20ACu, 0x20u }) {  // H, e with an accent, Zhe, a kana, the euro sign, a space
		CHECK(Add(typed, character));
	}
	CHECK(Characters(typed) == 6);
	CHECK(typed == "H\xC3\xA9\xD0\x96\xE3\x81\x82\xE2\x82\xAC ");
	for (std::size_t left = 6; left-- > 0;) {
		CHECK(Back(typed));
		CHECK(Characters(typed) == left);
	}
	CHECK(typed.empty());
	CHECK(!Back(typed));
}

TEST("chat entry: no control characters, half characters or marks the menu reads as markup, and no more than a line holds")
{
	std::string typed;
	for (const std::uint32_t character : { 0u, 8u, 9u, 10u, 13u, 27u, 0x7Fu, 0x85u, 0x3Cu, 0x3Eu, 0xD83Du, 0xDE00u, 0x1F600u }) {
		CHECK(!Add(typed, character));
	}
	CHECK(typed.empty());
	for (std::size_t i = 0; i < MAX_CHARACTERS; ++i) {
		CHECK(Add(typed, 0x416));
	}
	CHECK(!Add(typed, 'a'));
	CHECK(Characters(typed) == MAX_CHARACTERS);
}

TEST("chat entry: the box shows the end of a long line, cut between characters")
{
	CHECK(Tail("abc", 5) == "abc");
	CHECK(Tail("abcdefgh", 6) == "...fgh");
	CHECK(Tail("ab\xD0\x96\xD0\x96\xD0\x96z", 5) == "...\xD0\x96z");
	CHECK(Characters(Tail(std::string(200, 'x'))) == BOX_SHOWS);
}

TEST("chat entry: the page holds the newest lines it has room for, and the list doesn't grow for ever")
{
	Lines lines;
	CHECK(lines.Page().empty());
	lines.Add("one");
	lines.Add("two");
	CHECK(lines.Page() == "one\ntwo");
	for (int i = 0; i < 100; ++i) {
		lines.Add(std::to_string(i));
	}
	CHECK(lines.Size() == LINES_KEPT);
	CHECK(lines.Page() == "90\n91\n92\n93\n94\n95\n96\n97\n98\n99");
	lines.Add(std::string(200, 'a'));
	lines.Add(std::string(200, 'b'));
	lines.Add(std::string(200, 'c'));
	CHECK(lines.Page() == std::string(200, 'b') + "\n" + std::string(200, 'c'));
	lines.Add(std::string(900, 'd'));  // one over all the room is still shown
	CHECK(lines.Page() == std::string(900, 'd'));
	lines.Clear();
	CHECK(lines.Page().empty());
}

TEST("chat entry: with nobody else here the box opens only for lines there are to read")
{
	Lines lines;
	CHECK(Opens(false, lines));
	CHECK(!Opens(true, lines));
	lines.Add("Sam: back in an hour");
	CHECK(Opens(false, lines));
	CHECK(Opens(true, lines));
	lines.Clear();  // another session
	CHECK(!Opens(true, lines));
}

TEST("chat entry: the time a friend left at reads as a 24-hour clock")
{
	CHECK(ClockTime(14, 30) == "14:30");
	CHECK(ClockTime(0, 5) == "00:05");
	CHECK(ClockTime(9, 0) == "09:00");
}
