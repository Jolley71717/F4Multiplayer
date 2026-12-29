// The session's rules changed as it runs (Server::DevRule, the dev channel's `rules set` on the host; kSessionRules): the
// rig tries a rule both ways in one session, without hosting again. Every game is told, a joiner's welcome carries the
// new value, and shared storage turned on or off goes as a welcome's storage part, or a rejoin's, would.

#include "ServerFixture.h"

namespace
{
	using namespace TestServer;

	constexpr std::uint64_t HOST_ID = 0x0000'A11C'E000'0001;
	constexpr std::uint64_t FRIEND_ID = 0x0000'B0B0'0000'0002;
	constexpr std::uint64_t OTHER_ID = 0x0000'C0C0'0000'0003;
	constexpr PeerId        HOST_PEER = 1;
	constexpr PeerId        FRIEND_PEER = 2;
	constexpr PeerId        OTHER_PEER = 3;
	constexpr std::uint32_t CHEST = 0x0001'2345;
	constexpr std::uint32_t STIMPAK = 0x0002'3736;

	Server::Options Options(bool a_sharedStorage)
	{
		Server::Options options;
		options.hostIdentity = HOST_ID;
		options.rules.sharedStorage = a_sharedStorage;
		return options;
	}

	std::vector<Protocol::SessionRules> RulesTold(const std::vector<std::vector<std::uint8_t>>& a_packets)
	{
		std::vector<Protocol::SessionRules> out;
		for (const auto& message : Decoded(a_packets, MT::kSessionRules, [](auto a_data) { return Protocol::DecodeSessionRules(a_data); })) {
			out.push_back(message.rules);
		}
		return out;
	}
}

TEST("dev rules: per-player loot set as the session runs is told to every game, and a later joiner's welcome carries it")
{
	Fixture f{ Options(false) };
	f.fake->SetLocal(HOST_PEER);
	REQUIRE(f.Join(HOST_PEER, Fixture::MakeHello("Host", HOST_ID)));
	REQUIRE(f.Join(FRIEND_PEER, Fixture::MakeHello("Guest", FRIEND_ID)));
	Clear(f, { HOST_PEER, FRIEND_PEER });

	f.server.DevRule("perPlayerLoot", true);
	REQUIRE(f.LoggedSoon("server: dev: perPlayerLoot on"));
	for (const auto peer : { HOST_PEER, FRIEND_PEER }) {
		const auto told = RulesTold(Received(f, peer));
		REQUIRE(told.size() == 1);
		CHECK(told[0].perPlayerLoot);
		CHECK(!told[0].sharedStorage);  // the other rules as they were
	}

	const auto welcome = f.Join(OTHER_PEER, Fixture::MakeHello("Other", OTHER_ID));
	REQUIRE(welcome);
	CHECK(welcome->rules.perPlayerLoot);

	f.server.DevRule("perPlayerLoot", false);
	REQUIRE(f.LoggedSoon("server: dev: perPlayerLoot off"));
	const auto told = RulesTold(Received(f, OTHER_PEER));
	REQUIRE(told.size() == 1);
	CHECK(!told[0].perPlayerLoot);
}

TEST("dev rules: a rule the dev channel doesn't set changes nothing and tells nobody")
{
	Fixture f{ Options(false) };
	f.fake->SetLocal(HOST_PEER);
	REQUIRE(f.Join(HOST_PEER, Fixture::MakeHello("Host", HOST_ID)));
	REQUIRE(f.Join(FRIEND_PEER, Fixture::MakeHello("Guest", FRIEND_ID)));
	Clear(f, { HOST_PEER, FRIEND_PEER });

	f.server.DevRule("revive", false);
	REQUIRE(f.LoggedSoon("server: dev: no rule 'revive'"));
	CHECK(Count(Received(f, FRIEND_PEER), MT::kSessionRules) == 0);
	const auto welcome = f.Join(OTHER_PEER, Fixture::MakeHello("Other", OTHER_ID));
	REQUIRE(welcome);
	CHECK(welcome->rules.revive);
}

TEST("dev rules: shared storage turned on as the session runs: a friend settles and is shown the host's chest; turned off, the view closes")
{
	Fixture f{ Options(false) };
	f.fake->SetLocal(HOST_PEER);
	REQUIRE(f.Join(HOST_PEER, Fixture::MakeHello("Host", HOST_ID)));
	REQUIRE(f.Join(FRIEND_PEER, Fixture::MakeHello("Guest", FRIEND_ID)));
	Clear(f, { HOST_PEER, FRIEND_PEER });

	// Off: the friend's view of the host's chest is shown nothing.
	f.fake->Deliver(FRIEND_PEER, Protocol::Encode(Protocol::StorageView{ CHEST, true }));
	CHECK(Count(Received(f, FRIEND_PEER), MT::kStorageContents) == 0);

	f.server.DevRule("sharedStorage", true);
	REQUIRE(f.LoggedSoon("server: dev: sharedStorage on"));
	const auto got = Received(f, FRIEND_PEER);
	const auto told = RulesTold(got);
	REQUIRE(told.size() == 1);
	CHECK(told[0].sharedStorage);
	// The catch-up comes after the rules (their game takes the rule first, then settles against it).
	const auto rulesAt = std::ranges::find_if(got, [](const auto& a_packet) { return Protocol::PeekType(a_packet) == MT::kSessionRules; });
	const auto caughtAt = std::ranges::find_if(got, [](const auto& a_packet) { return Protocol::PeekType(a_packet) == MT::kStorageCaughtUp; });
	REQUIRE(caughtAt != got.end());
	CHECK(rulesAt < caughtAt);
	const auto caughtUp = Decoded(got, MT::kStorageCaughtUp, [](auto a_data) { return Protocol::DecodeStorageCaughtUp(a_data); });
	REQUIRE(caughtUp.size() == 1);

	// The host's game lists its chest (its storage side came on with the rule), the friend settles and views it.
	f.fake->Deliver(HOST_PEER, Protocol::Encode(Protocol::StorageListing{ CHEST, 0, { { STIMPAK, 5 } } }, MT::kReportStorage));
	Sync(f, HOST_PEER);
	f.fake->Deliver(FRIEND_PEER, Protocol::Encode(Protocol::StorageSettle{ caughtUp[0].asked, 0, 0, {}, {} }));
	Sync(f, FRIEND_PEER);
	Received(f, FRIEND_PEER);
	f.fake->Deliver(FRIEND_PEER, Protocol::Encode(Protocol::StorageView{ CHEST, true }));
	const auto shown = Decoded(Received(f, FRIEND_PEER), MT::kStorageContents, [](auto a_data) { return Protocol::DecodeStorageListing(a_data); });
	REQUIRE(shown.size() == 1);
	CHECK((shown[0].stacks == std::vector<Protocol::StorageStack>{ { STIMPAK, 5 } }));

	// Off again: the friend's view closes, and a view after it is shown nothing.
	f.server.DevRule("sharedStorage", false);
	REQUIRE(f.LoggedSoon("server: dev: sharedStorage off"));
	const auto off = Received(f, FRIEND_PEER);
	const auto toldOff = RulesTold(off);
	REQUIRE(toldOff.size() == 1);
	CHECK(!toldOff[0].sharedStorage);
	const auto closed = Decoded(off, MT::kStorageRefused, [](auto a_data) { return Protocol::DecodeStorageRefusal(a_data); });
	REQUIRE(closed.size() == 1);
	CHECK(closed[0].container == CHEST);
	CHECK(closed[0].reason == Protocol::StorageReason::kClosed);
	f.fake->Deliver(FRIEND_PEER, Protocol::Encode(Protocol::StorageView{ CHEST, true }));
	const auto after = Received(f, FRIEND_PEER);
	CHECK(Count(after, MT::kStorageContents) == 0);
	CHECK(Count(after, MT::kStorageRefused) == 1);  // the session goes on keeping it: closed
}

TEST("dev rules: shared storage set to what it is already tells the rules but asks no settle")
{
	Fixture f{ Options(true) };
	f.fake->SetLocal(HOST_PEER);
	REQUIRE(f.Join(HOST_PEER, Fixture::MakeHello("Host", HOST_ID)));
	REQUIRE(f.Join(FRIEND_PEER, Fixture::MakeHello("Guest", FRIEND_ID)));
	Clear(f, { HOST_PEER, FRIEND_PEER });

	f.server.DevRule("sharedStorage", true);
	REQUIRE(f.LoggedSoon("server: dev: sharedStorage on"));
	const auto got = Received(f, FRIEND_PEER);
	CHECK(RulesTold(got).size() == 1);
	CHECK(Count(got, MT::kStorageCaughtUp) == 0);
	CHECK(Count(got, MT::kStorageOwners) == 0);
}
