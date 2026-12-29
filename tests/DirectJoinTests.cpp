// Joins by address: the server's UDP port opened (and closed) on more addresses of the machine while the session runs.

#include "ServerFixture.h"

#include "UdpClient.h"

#include <chrono>
#include <thread>

using namespace TestServer;
using namespace std::chrono_literals;

namespace
{
	// A game connecting over UDP to a_ip, as a friend joining by address does (its connection encrypted).
	using UdpGame = UdpClient;
}

#ifndef __APPLE__  // 127.0.0.2 is this machine's on Windows and Linux; macOS has 127.0.0.1 alone until an alias is added
TEST("direct join: the port opens beside a running session and closes again, and only those who came by address are dropped")
{
	Fixture f;
	REQUIRE(f.Join(1, Fixture::MakeHello("A")));  // a friend over another transport (Steam, in the game)
	CHECK(!f.server.DirectOpen());

	// 127.0.0.2 stands for the machine's network address: the listener on 127.0.0.1 is still there.
	{
		UdpGame early{ "127.0.0.2", f.udpPort };
		CHECK(!early.Wait(true, 600ms));  // nobody listens there yet
	}
	CHECK(f.server.SetDirect(true, { "127.0.0.2" }).empty());
	CHECK(f.server.DirectOpen());
	CHECK(f.Logged("joins by address open"));

	UdpGame joiner{ "127.0.0.2", f.udpPort };
	CHECK(joiner.Wait(true));
	// Opened already: nothing changes.
	CHECK(f.server.SetDirect(true, { "127.0.0.2" }).empty());
	CHECK(joiner.Wait(true, 300ms));

	CHECK(f.server.SetDirect(false, {}).empty());
	CHECK(!f.server.DirectOpen());
	CHECK(joiner.Wait(false));          // the one who came by address is gone
	CHECK(!f.Logged("player 1 left"));  // the friend in the session never noticed

	// And it can be opened again.
	CHECK(f.server.SetDirect(true, { "127.0.0.2" }).empty());
	UdpGame again{ "127.0.0.2", f.udpPort };
	CHECK(again.Wait(true));
}
#endif

TEST("direct join: an address that is not this machine's opens nothing, and says so")
{
	Fixture f;
	CHECK(!f.server.SetDirect(true, { "not an address" }).empty());
	CHECK(!f.server.DirectOpen());
	CHECK(!f.server.SetDirect(true, {}).empty());  // no network address at all
	CHECK(!f.server.DirectOpen());
	// A second address that fails leaves none of the first open.
	CHECK(!f.server.SetDirect(true, { "127.0.0.2", "not an address" }).empty());
	UdpGame none{ "127.0.0.2", f.udpPort };
	CHECK(!none.Wait(true, 600ms));
}
