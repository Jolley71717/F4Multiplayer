// Whose suit a power armor frame a plugin placed is (common/FrameUseBook.h) as the server judges it: the joiner whose save holds
// the host's suit, the host whose game says so later than a friend's, a use now, and such a frame lent by its own id. Played
// against a real server.

#include "ServerFixture.h"

#include <algorithm>

using namespace TestServer;
using namespace std::chrono_literals;

namespace
{
	using Packets = std::vector<std::vector<std::uint8_t>>;
	using Protocol::LoanRefusal;

	constexpr PeerId        HOST = 1, BOB = 2, CAROL = 3;
	constexpr std::uint64_t HOST_ID = 101, BOB_ID = 202, CAROL_ID = 303;
	constexpr std::uint32_t FRAME = 0x0001A2B3;  // a placed frame's reference
	constexpr std::uint32_t BASE = 0x0019DED9;   // its furniture
	constexpr std::uint64_t LONG_AGO = 1'000'000, LATER = 2'000'000;

	auto Saved(std::uint64_t a_at, std::uint32_t a_frame = FRAME)
	{
		return Protocol::Encode(Protocol::FrameUses{ false, { { a_frame, BASE, a_at } } });
	}

	auto Now(std::uint32_t a_frame = FRAME)
	{
		return Protocol::Encode(Protocol::FrameUses{ true, { { a_frame, BASE, 0 } } });
	}

	auto NoSuits()
	{
		return Protocol::Encode(Protocol::FrameUses{});
	}

	auto Offer()
	{
		return Protocol::Encode(std::vector<Protocol::ActorClaim>{ { FRAME, Protocol::ClaimReason::kUnowned } });
	}

	auto Lends()
	{
		Protocol::PlayerStatus status;
		status.health = 100;
		status.level = 5;
		status.lends = true;
		return Protocol::Encode(status, MT::kReportStatus);
	}

	// Who runs the frame by the last word in these packets; none when they say nothing of it.
	std::optional<std::uint32_t> RunnerIn(const Packets& a_packets)
	{
		std::optional<std::uint32_t> runner;
		for (const auto& owners : Decoded(a_packets, MT::kActorOwners, [](auto a_data) { return Protocol::DecodeOwners(a_data); })) {
			for (const auto& owner : owners) {
				if (owner.refId == FRAME) {
					runner = owner.playerId;
				}
			}
		}
		return runner;
	}

	std::vector<Protocol::FrameLending> Lent(const Packets& a_packets)
	{
		return Decoded(a_packets, MT::kFrameLent, [](auto a_data) { return Protocol::DecodeFrameLending(a_data); });
	}

	Server::Options Hosted()
	{
		Server::Options options;
		options.hostIdentity = HOST_ID;
		return options;
	}

	struct Session
	{
		Fixture       f{ Hosted() };
		std::uint32_t host = 0, bob = 0, carol = 0;

		Session()
		{
			f.fake->SetLocal(HOST);
			host = JoinAs(f, HOST, "Alice", HOST_ID);
			bob = JoinAs(f, BOB, "Bob", BOB_ID);
			carol = JoinAs(f, CAROL, "Carol", CAROL_ID);
			Clear(f, { HOST, BOB, CAROL });
		}

		void Say(PeerId a_peer, const std::vector<std::uint8_t>& a_packet)
		{
			f.fake->Deliver(a_peer, a_packet);
			Sync(f, a_peer);
		}

		// The host used the frame, and its game runs it.
		void HostsSuit()
		{
			Say(HOST, Saved(LATER));
			REQUIRE(RunnerIn(Received(f, HOST)) == host);
			Clear(f, { HOST, BOB, CAROL });
		}

		// Bob asks for the host's suit and the host's game lends it.
		void Lend()
		{
			Say(HOST, Lends());
			Say(BOB, Protocol::Encode(Protocol::FrameBorrow{ 0, FRAME }, MT::kBorrowFrame));
			REQUIRE(Count(Received(f, HOST), MT::kLoanAsked) == 1);
			Say(HOST, Protocol::Encode(Protocol::FrameLending{ 0, bob, FRAME, LoanRefusal::kNone, { { .slot = 0, .base = 0x00154ABC, .health = 0.5f } } }, MT::kLendFrame));
			const auto lent = Lent(Received(f, BOB));
			REQUIRE(lent.size() == 1);
			REQUIRE(lent[0].refusal == LoanRefusal::kNone);
			CHECK(lent[0].spawnId == FRAME);
			Clear(f, { HOST, BOB, CAROL });
		}
	};
}

TEST("placed suits: a joiner whose save holds the host's suit from long ago doesn't take it, and is told whose it is")
{
	Session s;
	s.HostsSuit();
	s.Say(BOB, Saved(LONG_AGO));
	CHECK(RunnerIn(Received(s.f, BOB)) == s.host);
	CHECK(!RunnerIn(Received(s.f, HOST)));  // nothing changed for the host
}

TEST("placed suits: a friend's save waits for the host's, though the friend's game is first to say")
{
	Session s;
	s.Say(BOB, Saved(LONG_AGO));
	CHECK(!RunnerIn(Received(s.f, BOB)));
	s.Say(HOST, Saved(LATER));
	CHECK(RunnerIn(Received(s.f, HOST)) == s.host);
	CHECK(RunnerIn(Received(s.f, BOB)) == s.host);
}

TEST("placed suits: a suit the host never used goes to the friend whose save has it, though the host's game runs it")
{
	Session s;
	s.Say(HOST, Offer());
	s.Say(HOST, NoSuits());
	CHECK(RunnerIn(Received(s.f, HOST)) == s.host);
	s.Say(BOB, Saved(0));
	CHECK(RunnerIn(Received(s.f, BOB)) == s.bob);
	CHECK(RunnerIn(Received(s.f, HOST)) == s.bob);
	// Carol's save has it too, from no known time: Bob's it stays.
	s.Say(CAROL, Saved(0));
	CHECK(RunnerIn(Received(s.f, CAROL)) == s.bob);
}

TEST("placed suits: getting in now takes a suit over, wherever the player stands, but two don't trade it by turns")
{
	auto options = Hosted();
	options.takeoverCooldown = 1000s;  // long, crossed with Fixture::Advance
	Fixture f{ options };
	f.fake->SetLocal(HOST);
	const auto host = JoinAs(f, HOST, "Alice", HOST_ID);
	const auto bob = JoinAs(f, BOB, "Bob", BOB_ID);
	f.fake->Deliver(HOST, Now());
	Sync(f, HOST);
	CHECK(RunnerIn(Received(f, HOST)) == host);
	Clear(f, { HOST, BOB });
	f.fake->Deliver(BOB, Now());
	Sync(f, BOB);
	CHECK(RunnerIn(Received(f, BOB)) == host);
	f.Advance(1001s);
	f.fake->Deliver(BOB, Now());
	Sync(f, BOB);
	CHECK(RunnerIn(Received(f, HOST)) == bob);
}

TEST("placed suits: the host's game gone, a friend's save that waited for its word is heard")
{
	Session s;
	s.Say(BOB, Saved(LONG_AGO));
	Clear(s.f, { BOB, CAROL });
	s.f.fake->Drop(HOST);
	Packets got;
	REQUIRE(Await(s.f, CAROL, MT::kActorOwners, got));
	CHECK(RunnerIn(got) == s.bob);
}

TEST("placed suits: a suit is lent by its own id by the one who used it last, and by nobody who only runs it")
{
	{
		Session s;
		s.Say(HOST, Offer());
		s.Say(HOST, NoSuits());
		s.Say(HOST, Lends());
		Clear(s.f, { HOST, BOB });
		s.Say(BOB, Protocol::Encode(Protocol::FrameBorrow{ 0, FRAME }, MT::kBorrowFrame));
		const auto refused = Lent(Received(s.f, BOB));
		REQUIRE(refused.size() == 1);
		CHECK(refused[0].refusal == LoanRefusal::kUnavailable);
		CHECK(Count(Received(s.f, HOST), MT::kLoanAsked) == 0);
	}
	Session s;
	s.HostsSuit();
	s.Lend();
}

TEST("placed suits: a press on their own frame of the same reference doesn't take a friend's suit, and the loan it asks for is given")
{
	Session s;
	s.HostsSuit();
	s.f.Advance(1h);
	s.Say(BOB, Protocol::Encode(std::vector<Protocol::ActorClaim>{ { FRAME, Protocol::ClaimReason::kInteract } }));
	CHECK(RunnerIn(Received(s.f, BOB)) == s.host);
	CHECK(!RunnerIn(Received(s.f, HOST)));
	Clear(s.f, { HOST, BOB, CAROL });
	s.Lend();
}

TEST("placed suits: while a suit is lent nobody takes it over, and the borrower is no user of it")
{
	Session s;
	s.HostsSuit();
	s.Lend();
	s.f.Advance(1h);
	s.Say(CAROL, Now());
	CHECK(RunnerIn(Received(s.f, CAROL)) == s.host);
	s.Say(CAROL, Protocol::Encode(std::vector<Protocol::ActorClaim>{ { FRAME, Protocol::ClaimReason::kInteract } }));
	CHECK(RunnerIn(Received(s.f, CAROL)) == s.host);
	s.Say(BOB, Now());
	CHECK(RunnerIn(Received(s.f, BOB)) == s.host);
	CHECK(!RunnerIn(Received(s.f, HOST)));
}

TEST("placed suits: a lender who walks off keeps the suit until it is back, and it is nobody's then")
{
	Session s;
	s.HostsSuit();
	s.Lend();
	s.Say(HOST, Protocol::EncodeRelease({ FRAME }));
	CHECK(!RunnerIn(Received(s.f, BOB)));
	CHECK(Count(Received(s.f, BOB), MT::kFrameReturned) == 0);
	s.Say(BOB, Protocol::Encode(Protocol::FrameReturn{ .spawnId = FRAME, .ended = true }, MT::kReturnFrame));
	const auto got = Received(s.f, HOST);
	CHECK(Count(got, MT::kFrameReturned) == 1);
	CHECK(RunnerIn(got) == 0u);
	// Still the suit they used last: nobody's older save takes it.
	s.Say(CAROL, Saved(LONG_AGO));
	CHECK(RunnerIn(Received(s.f, CAROL)).value_or(0) != s.carol);
}

TEST("placed suits: a lender who loads a save ends the loan")
{
	Session s;
	s.HostsSuit();
	s.Lend();
	s.Say(HOST, Protocol::Encode(Protocol::WorldRequest{ .reason = Protocol::WorldRequest::kLoad }));
	const auto back = Decoded(Received(s.f, BOB), MT::kFrameReturned, [](auto a_data) { return Protocol::DecodeFrameReturn(a_data); });
	REQUIRE(back.size() == 1);
	CHECK(back[0].ended);
}

namespace
{
	constexpr FrameUseBook::Place THERE{ 0, 0x3C, -55000.0f, 68000.0f, 6800.0f, 1.0f };

	auto NpcLeft(const FrameUseBook::Place& a_at = THERE)
	{
		return Protocol::Encode(Protocol::FrameKit{ .spawnId = FRAME, .base = BASE, .left = a_at }, MT::kReportFrameKit);
	}

	std::vector<Protocol::FrameKit> Kits(const Packets& a_packets)
	{
		return Decoded(a_packets, MT::kFrameKit, [](auto a_data) { return Protocol::DecodeFrameKit(a_data); });
	}
}

TEST("placed suits: where a raider left a frame goes from the host's game to everyone, and to a friend who joins later")
{
	Session s;
	s.Say(HOST, Offer());
	REQUIRE(RunnerIn(Received(s.f, HOST)) == s.host);
	Clear(s.f, { HOST, BOB, CAROL });
	s.Say(HOST, NpcLeft());
	const auto got = Kits(Received(s.f, BOB));
	REQUIRE(got.size() == 1);
	REQUIRE(got[0].left);
	CHECK(*got[0].left == THERE);
	CHECK(Kits(Received(s.f, HOST)).empty());
	constexpr PeerId DAVE = 4;
	(void)JoinAs(s.f, DAVE, "Dave", 404);
	const auto late = Kits(Received(s.f, DAVE));
	REQUIRE(late.size() == 1);
	REQUIRE(late[0].left);
	CHECK(*late[0].left == THERE);
}

TEST("placed suits: a player's use takes a raider's word back for good, whether it comes after or before")
{
	Session s;
	s.Say(HOST, Offer());
	s.Say(HOST, NpcLeft());
	Clear(s.f, { HOST, BOB, CAROL });
	s.Say(BOB, Now());
	const auto got = Kits(Received(s.f, CAROL));
	REQUIRE(got.size() == 1);
	CHECK(got[0].leftOver);
	CHECK(!got[0].left);
	CHECK(Kits(Received(s.f, HOST)).size() == 1);
	Clear(s.f, { HOST, BOB, CAROL });
	s.Say(HOST, NpcLeft());
	CHECK(Kits(Received(s.f, CAROL)).empty());

	// A friend's old save that knows the suit is a use too, though the host's game goes on running the frame or not.
	Session t;
	t.Say(HOST, NoSuits());
	t.Say(BOB, Saved(LONG_AGO));
	t.Say(BOB, Protocol::EncodeRelease({ FRAME }));
	t.Say(HOST, Offer());
	Clear(t.f, { HOST, BOB, CAROL });
	t.Say(HOST, NpcLeft());
	CHECK(Kits(Received(t.f, CAROL)).empty());
}

TEST("placed suits: only the host's game says where a raider left a frame, only of one it runs, and only the server takes it back")
{
	Session s;
	s.Say(HOST, NpcLeft());  // it runs none yet
	CHECK(Kits(Received(s.f, BOB)).empty());
	s.Say(HOST, Offer());
	Clear(s.f, { HOST, BOB, CAROL });
	s.Say(BOB, NpcLeft());
	CHECK(Kits(Received(s.f, CAROL)).empty());
	s.Say(HOST, Protocol::Encode(Protocol::FrameKit{ .spawnId = FRAME, .base = BASE, .leftOver = true }, MT::kReportFrameKit));
	CHECK(Kits(Received(s.f, CAROL)).empty());
}
