// The host controls' pages while somebody waits to be let in (game/UiHostPages.h, GitHub #1512).
#include "Test.h"

#include "game/UiHostPages.h"

#include <vector>

using UiHostPages::Next;
using UiHostPages::Page;

TEST("host pages: who comes to wait shows on the page that is open")
{
	const std::vector<Protocol::HostInfo::Waiting> one{ { 7, "Pal" } };
	CHECK(Next(Page::kControls, 1, 2, one, 0) == Page::kControls);
	CHECK(Next(Page::kWaiting, 1, 2, one, 0) == Page::kWaiting);
	CHECK(Next(Page::kWaiting, 2, 3, {}, 0) == Page::kWaiting);  // gone again: the list says nobody
}

TEST("host pages: nothing new, or another page, is left alone")
{
	const std::vector<Protocol::HostInfo::Waiting> one{ { 7, "Pal" } };
	CHECK(Next(Page::kControls, 2, 2, one, 0) == Page::kNone);
	CHECK(Next(Page::kWaiting, 2, 2, one, 0) == Page::kNone);
	CHECK(Next(Page::kNone, 1, 2, one, 0) == Page::kNone);
}

TEST("host pages: the question about one stays while they wait, and goes back to the list once they don't")
{
	const std::vector<Protocol::HostInfo::Waiting> both{ { 7, "Pal" }, { 8, "Medic" } };
	const std::vector<Protocol::HostInfo::Waiting> other{ { 8, "Medic" } };
	CHECK(Next(Page::kAsk, 1, 2, both, 7) == Page::kNone);
	CHECK(Next(Page::kAsk, 1, 2, other, 7) == Page::kWaiting);
	CHECK(Next(Page::kAsk, 1, 2, {}, 7) == Page::kWaiting);
}
