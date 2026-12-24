// A returning player's identity is kept for the Steam account that first used it (common/IdentityBinding.h, handleHello in
// Server.cpp): the same account gets its player ID back, another account is refused with nothing changed, an identity the
// session kept unbound (first used by address, or saved before accounts were kept) is bound by the first account that
// uses it, and a join by address is decided as before.

#include "ServerFixture.h"

#include "IdentityBinding.h"
#include "SessionFile.h"

#include <format>

using namespace TestServer;
using namespace std::chrono_literals;
using IdentityBinding::Verdict;

namespace
{
	constexpr std::uint64_t ALICE = 0xA11CE0000000A11Cull;  // her game's identity
	constexpr std::uint64_t ALICE_STEAM = 76561198000000001ull;
	constexpr std::uint64_t MALLORY_STEAM = 76561198000000002ull;
	constexpr std::uint64_t BOB = 0xB0B0000000000B0Bull;
	constexpr std::uint64_t BOB_STEAM = 76561198000000003ull;

	// Connects a_peer, says a_hello and returns the refusal (none: nullopt).
	std::optional<Protocol::Reject> Refused(Fixture& a_f, PeerId a_peer, const Protocol::Hello& a_hello)
	{
		a_f.fake->Connect(a_peer);
		a_f.fake->Deliver(a_peer, Protocol::Encode(a_hello));
		const auto packet = a_f.fake->WaitFor(a_peer, Type(MT::kReject));
		return packet ? Protocol::DecodeReject(*packet) : std::nullopt;
	}

	std::uint32_t JoinOverSteam(Fixture& a_f, PeerId a_peer, std::uint64_t a_account, std::uint64_t a_identity)
	{
		a_f.fake->SetIdentity(a_peer, a_account);
		return JoinAs(a_f, a_peer, "Player", a_identity);
	}

	// Refused for an identity kept for another account, with nothing else sent to it.
	void RefusedForAccount(Fixture& a_f, PeerId a_peer, std::uint64_t a_account, std::uint64_t a_identity)
	{
		a_f.fake->SetIdentity(a_peer, a_account);
		const auto reject = Refused(a_f, a_peer, Fixture::MakeHello("Player", a_identity));
		REQUIRE(reject);
		CHECK(reject->reason == Server::ACCOUNT_IDENTITY_REFUSAL);
		CHECK(a_f.fake->WaitDisconnected(a_peer));
		REQUIRE(a_f.fake->Settle());
		CHECK(Count(a_f.fake->Take(a_peer), MT::kWelcome) == 0);
	}

	// The log names neither the identity nor an account.
	void LogNamesNobody(Fixture& a_f)
	{
		for (const auto& line : a_f.LogLines()) {
			for (const auto value : { ALICE, ALICE_STEAM, MALLORY_STEAM, BOB, BOB_STEAM }) {
				CHECK(line.find(std::format("{:x}", value)) == std::string::npos);
				CHECK(line.find(std::format("{:X}", value)) == std::string::npos);
				CHECK(line.find(std::format("{}", value)) == std::string::npos);
			}
		}
	}
}

TEST("identity binding: the decision")
{
	constexpr std::uint64_t A = 0xAAAA;
	constexpr std::uint64_t B = 0xBBBB;
	// The same account returns; another is refused.
	CHECK(IdentityBinding::Decide(true, A, A) == Verdict::kReturns);
	CHECK(IdentityBinding::Decide(true, A, B) == Verdict::kRefused);
	// Unbound (an older session's, or first used by address): the first account binds it.
	CHECK(IdentityBinding::Decide(true, 0, B) == Verdict::kBinds);
	// Unknown: a new player ID, whatever the account.
	CHECK(IdentityBinding::Decide(false, 0, A) == Verdict::kNew);
	CHECK(IdentityBinding::Decide(false, 0, 0) == Verdict::kNew);
	// By address (no account): as before, bound or not.
	CHECK(IdentityBinding::Decide(true, A, 0) == Verdict::kReturns);
	CHECK(IdentityBinding::Decide(true, 0, 0) == Verdict::kReturns);
}

TEST("identity binding: an account's hash is never 0, is 0 for none, and differs with the salt")
{
	CHECK(IdentityBinding::Hash(0x5A17, 0) == 0);
	CHECK(IdentityBinding::Hash(0x5A17, ALICE_STEAM) != 0);
	CHECK(IdentityBinding::Hash(0x5A17, ALICE_STEAM) == IdentityBinding::Hash(0x5A17, ALICE_STEAM));
	CHECK(IdentityBinding::Hash(0x5A17, ALICE_STEAM) != IdentityBinding::Hash(0x5A17, MALLORY_STEAM));
	CHECK(IdentityBinding::Hash(0x5A17, ALICE_STEAM) != IdentityBinding::Hash(0x5A18, ALICE_STEAM));
	CHECK(IdentityBinding::Hash(0x5A17, ALICE_STEAM) != ALICE_STEAM);
	CHECK(IdentityBinding::NewSalt() != 0);
}

TEST("identity binding: over Steam the same account gets its player ID back, another account is refused and changes nothing")
{
	Fixture    f;
	const auto alice = JoinOverSteam(f, 1, ALICE_STEAM, ALICE);
	f.fake->Take(1);

	// Another account with her identity: refused, and her connection stays.
	RefusedForAccount(f, 2, MALLORY_STEAM, ALICE);
	CHECK(!f.fake->Disconnected(1));
	Sync(f, 1);
	CHECK(Count(f.fake->Take(1), MT::kPlayerLeft) == 0);
	CHECK(f.Logged("kept for another Steam account"));

	// Her own account, her game restarted: her player ID back (the old connection goes).
	CHECK(JoinOverSteam(f, 3, ALICE_STEAM, ALICE) == alice);
	CHECK(f.fake->WaitDisconnected(1));

	// Still refused while she is away.
	f.fake->Drop(3);
	REQUIRE(f.fake->Settle());
	RefusedForAccount(f, 4, MALLORY_STEAM, ALICE);
	CHECK(JoinOverSteam(f, 5, ALICE_STEAM, ALICE) == alice);
	LogNamesNobody(f);
}

TEST("identity binding: a player in the session who says hello again as another account's player is refused, and that player stays")
{
	Fixture    f;
	const auto alice = JoinOverSteam(f, 1, ALICE_STEAM, ALICE);
	const auto bob = JoinOverSteam(f, 2, BOB_STEAM, BOB);
	CHECK(bob != alice);
	REQUIRE(f.fake->Settle());
	f.fake->Take(1);
	f.fake->Take(2);

	// The same connection, already welcomed: in the session, so neither the lock nor the host's word would ask about it.
	f.fake->Deliver(2, Protocol::Encode(Fixture::MakeHello("Bob", ALICE)));
	const auto packet = f.fake->WaitFor(2, Type(MT::kReject));
	REQUIRE(packet);
	CHECK(Protocol::DecodeReject(*packet)->reason == Server::ACCOUNT_IDENTITY_REFUSAL);
	CHECK(f.fake->WaitDisconnected(2));
	CHECK(!f.fake->Disconnected(1));
	CHECK(!f.Logged(std::format("dropping the old connection of player {}", alice)));

	// Each still comes back as themselves.
	CHECK(JoinOverSteam(f, 3, BOB_STEAM, BOB) == bob);
	CHECK(!f.fake->Disconnected(1));
	CHECK(JoinOverSteam(f, 4, ALICE_STEAM, ALICE) == alice);
	LogNamesNobody(f);
}

TEST("identity binding: a player who says hello again as themselves keeps their player ID")
{
	Fixture    f;
	const auto alice = JoinOverSteam(f, 1, ALICE_STEAM, ALICE);
	f.fake->Take(1);
	f.fake->Deliver(1, Protocol::Encode(Fixture::MakeHello("Alice", ALICE)));
	const auto packet = f.fake->WaitFor(1, Type(MT::kWelcome));
	REQUIRE(packet);
	CHECK(Protocol::DecodeWelcome(*packet)->playerId == alice);
	CHECK(!f.fake->Disconnected(1));
}

TEST("identity binding: a joiner without the password hears only about the password, never about the identity")
{
	Server::Options options;
	options.password = "letmein";
	Fixture f{ options };
	f.fake->SetIdentity(1, ALICE_STEAM);
	auto hello = Fixture::MakeHello("Alice", ALICE);
	hello.password = "letmein";
	const auto welcome = f.Join(1, hello);
	REQUIRE(welcome);

	// Another account with her identity and a wrong password: the password's refusal, not the identity's.
	f.fake->SetIdentity(2, MALLORY_STEAM);
	auto wrong = Fixture::MakeHello("Mallory", ALICE);
	wrong.password = "guess";
	const auto reject = Refused(f, 2, wrong);
	REQUIRE(reject);
	CHECK(reject->reason == "Wrong password");
	CHECK(f.fake->WaitDisconnected(2));

	// With none typed: asked for it, nothing more.
	f.fake->SetIdentity(3, MALLORY_STEAM);
	f.fake->Connect(3);
	f.fake->Deliver(3, Protocol::Encode(Fixture::MakeHello("Mallory", ALICE)));
#ifdef _WIN32
	CHECK(f.fake->WaitFor(3, Type(MT::kChallenge)));
	REQUIRE(f.fake->Settle());
	const auto rest = f.fake->Take(3);
	CHECK(Count(rest, MT::kReject) == 0);
	CHECK(Count(rest, MT::kWelcome) == 0);
#else
	// Off Windows the challenge can't be made (common/JoinProof.cpp): refused for that, and still not for the identity.
	const auto unasked = f.fake->WaitFor(3, Type(MT::kReject));
	REQUIRE(unasked);
	CHECK(Protocol::DecodeReject(*unasked)->reason != Server::ACCOUNT_IDENTITY_REFUSAL);
#endif
	CHECK(!f.Logged("kept for another Steam account"));

	// With the password: the identity's refusal, and hers stays.
	f.fake->SetIdentity(4, MALLORY_STEAM);
	auto right = Fixture::MakeHello("Mallory", ALICE);
	right.password = "letmein";
	const auto refused = Refused(f, 4, right);
	REQUIRE(refused);
	CHECK(refused->reason == Server::ACCOUNT_IDENTITY_REFUSAL);
	CHECK(!f.fake->Disconnected(1));
	LogNamesNobody(f);
}

TEST("identity binding: a locked session answers another account with a bound identity as locked")
{
	Server::Options options;
	options.hostIdentity = 0x40570000C0FFEE11ull;
	Fixture f{ options };
	f.fake->SetLocal(1);
	REQUIRE(f.Join(1, f.HostHello("Host")));
	JoinOverSteam(f, 2, ALICE_STEAM, ALICE);
	f.fake->Take(1);
	f.fake->Deliver(1, Protocol::Encode(Protocol::HostCommand{ Protocol::HostAction::kLock }));
	REQUIRE(f.fake->WaitFor(1, Type(MT::kHostInfo)));
	REQUIRE(f.fake->Settle());

	f.fake->SetIdentity(3, MALLORY_STEAM);
	const auto reject = Refused(f, 3, Fixture::MakeHello("Mallory", ALICE));
	REQUIRE(reject);
	CHECK(reject->reason == Protocol::REJECT_LOCKED);
	CHECK(!f.Logged("kept for another Steam account"));
	CHECK(!f.fake->Disconnected(2));
}

TEST("identity binding: a join by address is decided as before")
{
	Fixture f;
	// First used by address: unbound, and her address joins get it back.
	const auto alice = JoinAs(f, 1, "Alice", ALICE);
	f.fake->Drop(1);
	REQUIRE(f.fake->Settle());
	CHECK(JoinAs(f, 2, "Alice", ALICE) == alice);
	f.fake->Drop(2);
	REQUIRE(f.fake->Settle());

	// Over Steam it is bound to the first account that uses it ...
	CHECK(JoinOverSteam(f, 3, ALICE_STEAM, ALICE) == alice);
	f.fake->Drop(3);
	REQUIRE(f.fake->Settle());
	RefusedForAccount(f, 4, MALLORY_STEAM, ALICE);

	// ... and a join by address still gets it back (it has no account to go by: a host's game over Steam takes address
	// joins only from its own machine, and a host that hosts by address has no Steam joins).
	CHECK(JoinAs(f, 5, "Alice", ALICE) == alice);
}

TEST("identity binding: an identity with no player ID yet, or none at all, is as before")
{
	Fixture f;
	const auto first = JoinOverSteam(f, 1, ALICE_STEAM, ALICE);
	const auto other = JoinOverSteam(f, 2, MALLORY_STEAM, 0x0BADull);
	CHECK(other != first);
	// No identity: a new player ID each time, from any account.
	const auto a = JoinOverSteam(f, 3, MALLORY_STEAM, 0);
	const auto b = JoinOverSteam(f, 4, ALICE_STEAM, 0);
	CHECK(a != b);
}

TEST("identity binding: the account an identity is kept for outlives the server, and an older session's identities bind on first use")
{
	const TempSessionFile file;
	{
		// A session saved before accounts were kept: Alice and Bob have player IDs, bound to no account.
		SessionFile::Snapshot saved;
		saved.contentHash = 0x1234;
		saved.sessionId = 0x5E55;
		saved.nextId = 8;
		saved.identities = { { ALICE, 5 }, { BOB, 6 } };
		saved.deadActors = { 0x0001D41F };
		REQUIRE(SessionFile::Save(file.path, saved));
		const auto read = SessionFile::Recover(file.path, [](const std::string&) {});
		REQUIRE(read);
		CHECK(read->accounts.empty());
	}
	Server::Options options;
	options.sessionFile = file.path.string();
	{
		Fixture f{ options };
		// Alice's account binds her identity; Bob's comes by address and stays unbound.
		CHECK(JoinOverSteam(f, 1, ALICE_STEAM, ALICE) == 5);
		CHECK(JoinAs(f, 2, "Bob", BOB) == 6);
		RefusedForAccount(f, 3, MALLORY_STEAM, ALICE);
	}
	{
		const auto read = SessionFile::Recover(file.path, [](const std::string&) {});
		REQUIRE(read);
		REQUIRE(read->accounts.size() == 1);
		CHECK(read->accounts[0].first == ALICE);
		CHECK(read->accounts[0].second != ALICE_STEAM);  // a salted hash, never the account
		CHECK(read->accountSalt != 0);
	}
	{
		// After a restart: still hers, and Bob's identity is still unbound.
		Fixture f{ options };
		RefusedForAccount(f, 1, MALLORY_STEAM, ALICE);
		CHECK(JoinOverSteam(f, 2, ALICE_STEAM, ALICE) == 5);
		CHECK(JoinOverSteam(f, 3, MALLORY_STEAM, BOB) == 6);  // the first account to use it over Steam
		LogNamesNobody(f);
	}
	{
		Fixture f{ options };
		RefusedForAccount(f, 1, ALICE_STEAM, BOB);
	}
}

TEST("identity binding: the session file keeps the accounts in layout 55, and one with none in the layout before")
{
	SessionFile::Snapshot s;
	s.contentHash = 0x1234;
	s.sessionId = 0x5E55;
	s.nextId = 3;
	s.identities = { { ALICE, 1 }, { 0xB0B, 2 } };
	s.hostDeaths = { 0x0001D41F };
	s.deadActors = { 0x0001D41F };
	const auto versionOf = [](const std::vector<std::uint8_t>& a_bytes) {
		std::uint16_t version = 0;
		std::memcpy(&version, a_bytes.data() + 4, sizeof(version));
		return version;
	};

	// None bound: an older build still reads it.
	const auto none = SessionFile::Encode(s);
	CHECK(versionOf(none) < SessionFile::BOUND_ACCOUNTS);
	const auto plain = SessionFile::Decode(none);
	REQUIRE(plain);
	CHECK(plain->accounts.empty());
	CHECK(plain->hostDeaths == s.hostDeaths);

	s.accountSalt = 0x5A17;
	s.accounts = { { ALICE, IdentityBinding::Hash(0x5A17, ALICE_STEAM) } };
	auto bytes = SessionFile::Encode(s);
	CHECK(versionOf(bytes) == SessionFile::BOUND_ACCOUNTS);
	const auto out = SessionFile::Decode(bytes);
	REQUIRE(out);
	CHECK(out->accountSalt == s.accountSalt);
	CHECK(out->accounts == s.accounts);
	CHECK(out->identities == s.identities);
	CHECK(out->hostDeaths == s.hostDeaths);
	CHECK(out->deadActors == s.deadActors);

	// A layout a build before 55 can't read is one this build can; the one after is a later build's.
	CHECK(SessionFile::Readable(SessionFile::BOUND_ACCOUNTS));
	CHECK(!SessionFile::Readable(SessionFile::FORMAT + 1));

	// Cut short in the accounts: damaged, not half-read.
	const std::size_t accountsAt = 4 + 2 + 4 + 8 + 4 + 2 + s.identities.size() * 12 + 4 + 4 + s.hostDeaths.size() * 4 + 4 /* the host's world's alias deaths, none */;
	CHECK(!SessionFile::Decode(std::span<const std::uint8_t>{ bytes.data(), accountsAt + 8 + 4 + 8 }));
	// Nor is a salt of 0: accounts hashed under none would be nobody's.
	auto unsalted = bytes;
	std::memset(unsalted.data() + accountsAt, 0, 8);
	CHECK(!SessionFile::Decode(unsalted));
	// An account of 0 is none that was written.
	std::memset(bytes.data() + accountsAt + 8 + 4 + 8, 0, 8);
	CHECK(!SessionFile::Decode(bytes));
}

// Layouts before 55 that a session is still written in, from what it holds.
TEST("identity binding: with no identity bound a session takes the layout it always did and reads as unbound; with one it is 55 and loses nothing")
{
	static constexpr std::uint32_t QUEST = 0x05000800;
	using Snapshot = SessionFile::Snapshot;
	const auto base = [] {
		Snapshot s;
		s.contentHash = 0x1234;
		s.sessionId = 0x5E55;
		s.nextId = 3;
		s.identities = { { ALICE, 1 }, { BOB, 2 } };
		s.deadActors = { 0x0001D41F };
		return s;
	};
	const auto hostDeaths = [](Snapshot& a_s) { a_s.hostDeaths = { 0x0001D41F }; };
	const auto picks = [](Snapshot& a_s) {
		a_s.storyPrints = { { QUEST, 3 } };
		a_s.storyPicks = { { 1, QUEST, { { 4, 0, 0x05000201 } } } };
	};
	const auto aliasDeaths = [](Snapshot& a_s) {
		a_s.questAliasDeaths = { { QUEST, 7 }, { 0x000BACBC, 3 } };
		a_s.hostQuestAliasDeaths = { { 0x000BACBC, 3 } };
	};
	std::vector<std::pair<std::uint16_t, Snapshot>> cases;
	const auto add = [&](std::uint16_t a_layout, auto... a_with) {
		auto s = base();
		(a_with(s), ...);
		cases.emplace_back(a_layout, std::move(s));
	};
	add(SessionFile::OBJECT_PLACES);
	add(SessionFile::HOST_DEATHS, hostDeaths);
	add(SessionFile::STORY_PICKS, hostDeaths, picks);
	add(SessionFile::QUEST_ALIAS_DEATHS, hostDeaths, aliasDeaths);
	add(SessionFile::PICKS_AND_ALIAS_DEATHS, hostDeaths, picks, aliasDeaths);

	const auto same = [](const Snapshot& a_out, const Snapshot& a_in) {
		CHECK(a_out.identities == a_in.identities);
		CHECK(a_out.deadActors == a_in.deadActors);
		CHECK(a_out.hostDeaths == a_in.hostDeaths);
		CHECK(a_out.storyPrints == a_in.storyPrints);
		CHECK(a_out.storyPicks == a_in.storyPicks);
		CHECK(a_out.questAliasDeaths == a_in.questAliasDeaths);
		CHECK(a_out.hostQuestAliasDeaths == a_in.hostQuestAliasDeaths);
	};
	for (auto& [layout, s] : cases) {
		const auto plain = SessionFile::Encode(s);
		CHECK(plain[4] == layout);
		s.accountSalt = 0x5A17;  // a server always has one: alone it changes nothing
		CHECK(SessionFile::Encode(s) == plain);
		const auto unbound = SessionFile::Decode(plain);
		REQUIRE(unbound);
		CHECK(unbound->accounts.empty());
		CHECK(unbound->accountSalt == 0);
		same(*unbound, s);

		s.accounts = { { ALICE, IdentityBinding::Hash(0x5A17, ALICE_STEAM) } };
		const auto bytes = SessionFile::Encode(s);
		CHECK(bytes[4] == 55);
		const auto bound = SessionFile::Decode(bytes);
		REQUIRE(bound);
		CHECK(bound->accounts == s.accounts);
		CHECK(bound->accountSalt == s.accountSalt);
		same(*bound, s);
		CHECK(SessionFile::Encode(*bound) == bytes);
	}
}
