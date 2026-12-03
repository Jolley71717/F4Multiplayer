// Our world's reports kept while the link is down and sent again after a failure noticed late (src/game/LinkOutbox.h),
// as Session::SendWorldEvents runs them for the pickups and container moves: no rate, every report its own kind.

#include "Test.h"

#include "game/LinkOutbox.h"

#include <string>
#include <vector>

namespace
{
	using namespace std::chrono_literals;
	using Outbox = LinkOutbox::Outbox<std::string>;
	using Clock = LinkOutbox::Clock;

	constexpr Outbox::Link IN{ true, true, true, true };
	constexpr Outbox::Link DOWN{ false, true, true, true };
	constexpr Outbox::Link ALONE{ false, false, true, true };

	// A pickup (the server takes it once: sent again after a late failure), a container move (numbered as often as it
	// comes: never again).
	void Pickup(Outbox& a_out, std::string a_what) { a_out.Add(std::move(a_what), false, false, true); }
	void Move(Outbox& a_out, std::string a_what) { a_out.Add(std::move(a_what)); }
}

TEST("link outbox: a pickup and a container move made while the link is down go after the next welcome, in order, once")
{
	Outbox     out{ Outbox::UNLIMITED };
	auto       now = Clock::time_point{ 1h };
	CHECK(out.Take(now, DOWN).empty());  // our game noticed the failure
	Pickup(out, "pickup");
	Move(out, "take");
	now += 5s;
	CHECK(out.Take(now, DOWN).empty());
	now += 2s;
	CHECK((out.Take(now, IN) == std::vector<std::string>{ "pickup", "take" }));
	CHECK(out.Take(now, IN).empty());
}

TEST("link outbox: after a failure noticed late, the pickups sent just before go again, the container moves don't")
{
	Outbox out{ Outbox::UNLIMITED };
	auto   now = Clock::time_point{ 1h };
	Pickup(out, "old pickup");
	CHECK(out.Take(now, IN).size() == 1);
	now += 5min;
	Pickup(out, "pickup");
	Move(out, "take");
	CHECK(out.Take(now, IN).size() == 2);  // into a link the server had dropped
	now += 30s;
	CHECK(out.Take(now, DOWN).empty());  // our game notices
	CHECK(out.Resent() == 1);
	Move(out, "take while down");
	now += 5s;
	CHECK((out.Take(now, IN) == std::vector<std::string>{ "pickup", "take while down" }));
}

TEST("link outbox: what was kept is dropped playing alone, past the grace, in another session and at a load")
{
	auto now = Clock::time_point{ 1h };
	{
		Outbox out{ Outbox::UNLIMITED };
		Pickup(out, "alone");
		CHECK(out.Take(now, ALONE).empty());  // no session: the player's own
		CHECK(out.Take(now, IN).empty());
	}
	{
		Outbox out{ Outbox::UNLIMITED };
		CHECK(out.Take(now, DOWN).empty());
		Move(out, "take");
		CHECK(out.Take(now + Outbox::RECONNECT_GRACE, DOWN).empty());
		CHECK(out.Take(now + Outbox::RECONNECT_GRACE + 1s, IN).empty());
	}
	{
		Outbox out{ Outbox::UNLIMITED };
		Pickup(out, "pickup");
		CHECK(out.Take(now, IN).size() == 1);
		CHECK(out.Take(now + 1s, DOWN).empty());
		Move(out, "take");
		out.NewSession();  // welcomed into another session (or the player joined someone else)
		CHECK(out.Take(now + 2s, IN).empty());
	}
	{
		Outbox out{ Outbox::UNLIMITED };
		Pickup(out, "pickup");
		CHECK(out.Take(now, IN).size() == 1);
		CHECK(out.Take(now + 1s, DOWN).empty());
		out.Clear();  // a save loaded: the reports were of the world before it
		CHECK(out.Take(now + 2s, IN).empty());
	}
}

TEST("link outbox: without a rate our world's events all go in the frame they are made")
{
	Outbox out{ Outbox::UNLIMITED };
	const auto now = Clock::time_point{ 1h };
	for (int i = 0; i < 1000; ++i) {
		Move(out, std::to_string(i));
	}
	CHECK(out.Take(now, IN).size() == 1000);
}

TEST("link outbox: a welcome into a new session at the same address empties both outboxes; a first welcome only the world's")
{
	constexpr std::uint64_t OLD = 0x7A00000000000001ull, NEW = 0x7A00000000000002ull;
	const Clock::time_point t0{ 1h };
	LinkOutbox::Sessions keptFor;
	Outbox world{ Outbox::UNLIMITED }, quests;

	// Joining: a stage made while connecting goes to the session joined; a move made then is of our own world.
	auto empty = keptFor.Welcome(OLD);
	CHECK(empty.world);
	CHECK(!empty.quests);

	// The link fails; both keep what our player does meanwhile.
	world.Add("pickup", false, false, true);
	quests.Add("stage 10", false, false, true);
	CHECK(world.Take(t0, DOWN).empty());
	CHECK(quests.Take(t0, DOWN).empty());

	// The same session again (the host's server came back from its file): what was kept goes.
	empty = keptFor.Welcome(OLD);
	CHECK(!empty.world);
	CHECK(!empty.quests);
	CHECK((world.Take(t0 + 5s, IN) == std::vector<std::string>{ "pickup" }));
	CHECK((quests.Take(t0 + 5s, IN) == std::vector<std::string>{ "stage 10" }));

	// Down again, and the host starts a new session at the same address: nothing of the old one goes into it.
	world.Add("move", false, false, false);
	quests.Add("stage 20", false, false, true);
	CHECK(world.Take(t0 + 10s, DOWN).empty());
	CHECK(quests.Take(t0 + 10s, DOWN).empty());
	empty = keptFor.Welcome(NEW);
	REQUIRE(empty.world);
	REQUIRE(empty.quests);
	world.NewSession();
	quests.NewSession();
	CHECK(world.Take(t0 + 15s, IN).empty());
	CHECK(quests.Take(t0 + 15s, IN).empty());

	// Switching servers starts over: the next welcome is a first one, whichever session it is.
	keptFor.Left();
	empty = keptFor.Welcome(OLD);
	CHECK(empty.world);
	CHECK(!empty.quests);
}
