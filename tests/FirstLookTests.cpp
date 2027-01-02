#include "Test.h"
#include "game/FirstLook.h"

#include <vector>

using FirstLook::Entry;

TEST("first look: a container nobody opened gets its inventory when nothing of it is rolled")
{
	CHECK(FirstLook::Makes(false, std::vector<Entry>{}));  // an empty dresser
	CHECK(FirstLook::Makes(false, std::vector{ Entry::kPlain, Entry::kPlain }));
}

TEST("first look: one whose contents are rolled is left to the engine, wherever that entry stands")
{
	CHECK(!FirstLook::Makes(false, std::vector{ Entry::kRolled }));
	CHECK(!FirstLook::Makes(false, std::vector{ Entry::kPlain, Entry::kRolled }));
	CHECK(!FirstLook::Makes(false, std::vector{ Entry::kRolled, Entry::kPlain }));
}

TEST("first look: an inventory that is there is never made again")
{
	CHECK(!FirstLook::Makes(true, std::vector<Entry>{}));
	CHECK(!FirstLook::Makes(true, std::vector{ Entry::kPlain }));
}
