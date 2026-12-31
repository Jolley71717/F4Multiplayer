#include "Test.h"

#include "net/RelayRule.h"

TEST("steam relay: joining, only a Steam friend's game may be reached directly, and none with the setting on")
{
	CHECK(!RelayRule::ForHost(false, true));
	CHECK(RelayRule::ForHost(false, false));
	CHECK(RelayRule::ForHost(true, true));
	CHECK(RelayRule::ForHost(true, false));
}

TEST("steam relay: hosting, a player who is no friend goes through the relays, and so does everyone after them until the next hosting")
{
	RelayRule::Hosting hosting;
	hosting.Start(false);
	CHECK(!hosting.ForJoiner(true));
	CHECK(hosting.ForJoiner(false));
	CHECK(hosting.ForJoiner(true));
	hosting.Start(false);
	CHECK(!hosting.ForJoiner(true));
}

TEST("steam relay: hosting with the setting on, friends go through the relays too")
{
	RelayRule::Hosting hosting;
	hosting.Start(true);
	CHECK(hosting.ForJoiner(true));
	CHECK(hosting.ForJoiner(false));
}
