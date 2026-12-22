// The dev channel's replies: one line each, whatever a command says (src/DevReply.h). `net status` once came in two lines, and
// every answer after it was read as the one before.

#include "DevReply.h"

TEST("dev reply: one line, whatever a command says")
{
	CHECK(DevReply::Line("ok") == "ok\n");
	CHECK(DevReply::Line("") == "\n");
	CHECK(DevReply::Line("stories: plan=1\npicks: quests=2\r\nmore") == "stories: plan=1 picks: quests=2  more\n");
}
