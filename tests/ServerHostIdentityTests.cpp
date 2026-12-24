// The host's own game against a real server (Server::HostToken, handleHello in Server.cpp): the game the server runs in
// is the host when it says hello from this machine with the host's identity and this run's host token. Any other hello
// with the host's identity is refused at once: no player ID, no connection of the host's dropped, no question to the
// host, and nothing booked for it. A dedicated server has no host, and no token.

#include "ServerFixture.h"

#include "SessionFile.h"

#include <format>

using namespace TestServer;
using namespace std::chrono_literals;

namespace
{
	constexpr std::uint64_t HOST = 0x40570000C0FFEE11;
	constexpr std::uint64_t BOB = 0xB0B;
	constexpr std::uint64_t CAROL = 0xCA401;
	constexpr PeerId        HOST_PEER = 1;
	constexpr PeerId        BOB_PEER = 2;
	constexpr PeerId        FAKE_PEER = 3;
	constexpr std::string_view REFUSED_LINE = "it says it is the host's game, but isn't";

	Server::Options Hosted()
	{
		Server::Options options;
		options.hostIdentity = HOST;
		return options;
	}

	// The host's own game: from this machine, with the run's token.
	std::uint32_t JoinHost(Fixture& a_f, PeerId a_peer = HOST_PEER)
	{
		a_f.fake->SetLocal(a_peer);
		const auto welcome = a_f.Join(a_peer, a_f.HostHello("Host"));
		REQUIRE(welcome);
		CHECK(welcome->hostId == welcome->playerId);
		return welcome->playerId;
	}

	std::uint32_t JoinFriend(Fixture& a_f, PeerId a_peer, std::string a_name, std::uint64_t a_identity)
	{
		return JoinAs(a_f, a_peer, std::move(a_name), a_identity);
	}

	// Connects a_peer and says a_hello, as it is (nothing filled in), and returns the refusal.
	std::optional<Protocol::Reject> SayHello(Fixture& a_f, PeerId a_peer, const Protocol::Hello& a_hello)
	{
		a_f.fake->Connect(a_peer);
		a_f.fake->Deliver(a_peer, Protocol::Encode(a_hello));
		const auto packet = a_f.fake->WaitFor(a_peer, Type(MT::kReject));
		return packet ? Protocol::DecodeReject(*packet) : std::nullopt;
	}

	// Refused for the host's identity, with nothing else sent to it: no welcome, no challenge, no question to wait on.
	void RefusedAsHost(Fixture& a_f, PeerId a_peer, const Protocol::Hello& a_hello)
	{
		const auto reject = SayHello(a_f, a_peer, a_hello);
		REQUIRE(reject);
		CHECK(reject->reason == Server::HOST_IDENTITY_REFUSAL);
		CHECK(a_f.fake->WaitDisconnected(a_peer));
		REQUIRE(a_f.fake->Settle());  // the server has handled everything sent: a welcome would be here by now
		const auto rest = a_f.fake->Take(a_peer);
		CHECK(Count(rest, MT::kWelcome) == 0);
		CHECK(Count(rest, MT::kChallenge) == 0);
		CHECK(Count(rest, MT::kJoinWait) == 0);
	}

	// The log names neither the host's identity nor its token.
	void LogKeepsSecrets(Fixture& a_f)
	{
		const auto identity = std::format("{:X}", HOST);
		std::string token;
		for (const auto byte : a_f.server.HostToken()) {
			token += std::format("{:02X}", byte);
		}
		for (const auto& line : a_f.LogLines()) {
			CHECK(line.find(identity) == std::string::npos);
			CHECK(line.find(std::format("{:x}", HOST)) == std::string::npos);
			CHECK(token.empty() || line.find(token) == std::string::npos);
		}
	}

	// The id of every player a_peer was told joined, by name.
	std::optional<std::uint32_t> JoinedId(const std::vector<std::vector<std::uint8_t>>& a_packets, std::string_view a_name)
	{
		for (const auto& joined : Decoded(a_packets, MT::kPlayerJoined, [](auto a_data) { return Protocol::DecodePlayerJoined(a_data); })) {
			if (joined.name == a_name) {
				return joined.playerId;
			}
		}
		return std::nullopt;
	}

	// Whether a_peer is sent a state of player a_id within a few seconds.
	bool HearsStateOf(Fixture& a_f, PeerId a_peer, std::uint32_t a_id)
	{
		const auto until = std::chrono::steady_clock::now() + 10s;
		while (std::chrono::steady_clock::now() < until) {
			for (const auto& batch : Decoded(a_f.fake->Take(a_peer), MT::kPlayerStates, [](auto a_data) { return Protocol::DecodePlayerStates(a_data); })) {
				if (std::ranges::any_of(batch.players, [&](const auto& a_entry) { return a_entry.playerId == a_id; })) {
					return true;
				}
			}
			std::this_thread::sleep_for(20ms);
		}
		return false;
	}

	std::vector<std::uint8_t> TimeReport(float a_hour)
	{
		Protocol::WorldTime time;
		time.gameHour = a_hour;
		time.daysPassed = 3.0f;
		time.worldspace = 0x3C;
		return Protocol::Encode(time, MT::kReportTime);
	}
}

TEST("server host identity: a friend over Steam or UDP sending the host's identity is refused, gets no player id, and the host's game stays")
{
	Fixture    f{ Hosted() };
	const auto host = JoinHost(f);
	JoinFriend(f, BOB_PEER, "Bob", BOB);
	Clear(f, { HOST_PEER, BOB_PEER });

	// Over Steam (a Steam account, no address) and over UDP from another machine (an address): neither is this machine.
	f.fake->SetIdentity(FAKE_PEER, 0x57EA000000000003ull);
	RefusedAsHost(f, FAKE_PEER, Fixture::MakeHello("Faker", HOST));
	f.fake->SetSource(FAKE_PEER + 1, 0xAAAA);
	RefusedAsHost(f, FAKE_PEER + 1, Fixture::MakeHello("Faker", HOST));

	CHECK(f.LoggedTimes(REFUSED_LINE) == 2);
	CHECK(!f.fake->Disconnected(HOST_PEER));
	CHECK(!f.Logged("dropping the old connection"));
	const auto bob = Received(f, BOB_PEER);
	CHECK(Count(bob, MT::kPlayerLeft) == 0);
	CHECK(Count(bob, MT::kPlayerJoined) == 0);
	// The host's game is still the one Bob hears.
	StandAt(f, HOST_PEER, 0, 0x3C, 1.0f, 2.0f, 3.0f);
	CHECK(HearsStateOf(f, BOB_PEER, host));
	LogKeepsSecrets(f);
}

TEST("server host identity: the same with the host's game away; when it is back it has its old id and is named the host")
{
	Fixture    f{ Hosted() };
	const auto host = JoinHost(f);
	JoinFriend(f, BOB_PEER, "Bob", BOB);
	f.fake->Drop(HOST_PEER);
	Sync(f, BOB_PEER);
	Clear(f, { BOB_PEER });

	RefusedAsHost(f, FAKE_PEER, Fixture::MakeHello("Faker", HOST));
	CHECK(Count(Received(f, BOB_PEER), MT::kPlayerJoined) == 0);

	// The host's game comes back: its old id, and the host.
	f.fake->SetLocal(10);
	const auto back = f.Join(10, f.HostHello("Host"));
	REQUIRE(back);
	CHECK(back->playerId == host);
	CHECK(back->hostId == host);
	const auto carol = f.Join(11, Fixture::MakeHello("Carol", CAROL));
	REQUIRE(carol);
	CHECK(carol->hostId == host);
}

TEST("server host identity: a connection from this machine with the host's identity but no token, or a wrong one, is no host and is refused")
{
	auto options = Hosted();
	options.password = "pw";  // a challenge would be sent to a joiner here: none is
	Fixture f{ options };
	JoinHost(f);
	Clear(f, { HOST_PEER });

	f.fake->SetLocal(FAKE_PEER);
	RefusedAsHost(f, FAKE_PEER, Fixture::MakeHello("Faker", HOST));

	auto wrong = Fixture::MakeHello("Faker", HOST);
	wrong.proof.assign(Protocol::PROOF_SIZE, 0x5A);
	const auto token = f.server.HostToken();
	REQUIRE(!std::ranges::equal(wrong.proof, token));
	f.fake->SetLocal(FAKE_PEER + 1);
	RefusedAsHost(f, FAKE_PEER + 1, wrong);

	// The token with one byte changed.
	auto near = f.HostHello("Faker");
	near.proof.back() ^= 1;
	f.fake->SetLocal(FAKE_PEER + 2);
	RefusedAsHost(f, FAKE_PEER + 2, near);

	CHECK(f.LoggedTimes(REFUSED_LINE) == 3);
	CHECK(!f.fake->Disconnected(HOST_PEER));
	CHECK(!f.Logged("dropping the old connection"));
	CHECK(!f.Logged("wrong password"));
	LogKeepsSecrets(f);
}

TEST("server host identity: with the token the host's game is the host and needs no password; the same hello from elsewhere is refused")
{
	auto options = Hosted();
	options.password = "pw";
	Fixture f{ options };
	f.fake->SetLocal(HOST_PEER);
	f.fake->Connect(HOST_PEER);
	const auto hello = f.HostHello("Host");
	REQUIRE(hello.password.empty());
	f.fake->Deliver(HOST_PEER, Protocol::Encode(hello));
	const auto packet = f.fake->WaitFor(HOST_PEER, Type(MT::kWelcome));
	REQUIRE(packet);
	const auto welcome = Protocol::DecodeWelcome(*packet);
	REQUIRE(welcome);
	CHECK(welcome->hostId == welcome->playerId);
	CHECK(f.fake->WaitFor(HOST_PEER, Type(MT::kHostInfo)));  // host controls: only the host's game is told
	CHECK(Count(Received(f, HOST_PEER), MT::kChallenge) == 0);

	f.fake->SetSource(FAKE_PEER, 0xAAAA);
	RefusedAsHost(f, FAKE_PEER, hello);
	CHECK(!f.fake->Disconnected(HOST_PEER));
}

TEST("server host identity: the host's token on a peer that isn't this machine is still no host")
{
	Fixture    f{ Hosted() };
	const auto host = JoinHost(f);
	JoinFriend(f, BOB_PEER, "Bob", BOB);
	Clear(f, { HOST_PEER, BOB_PEER });

	// A Steam connection showing the very token (as if it had it) is no host: the token counts from this machine only.
	f.fake->SetIdentity(FAKE_PEER, 0x57EA000000000003ull);
	RefusedAsHost(f, FAKE_PEER, f.HostHello("Faker"));
	CHECK(!f.fake->Disconnected(HOST_PEER));
	CHECK(!f.Logged("dropping the old connection"));
	CHECK(Count(Received(f, BOB_PEER), MT::kPlayerLeft) == 0);
	const auto carol = f.Join(11, Fixture::MakeHello("Carol", CAROL));
	REQUIRE(carol);
	CHECK(carol->hostId == host);
}

TEST("server host identity: the host's game reconnecting in the same run is the host again and drops its stale connection")
{
	Fixture    f{ Hosted() };
	const auto host = JoinHost(f);
	JoinFriend(f, BOB_PEER, "Bob", BOB);

	// Its game restarted before the old connection timed out: a new connection from this machine, the same token.
	f.fake->SetLocal(10);
	const auto again = f.Join(10, f.HostHello("Host"));
	REQUIRE(again);
	CHECK(again->playerId == host);
	CHECK(again->hostId == host);
	CHECK(f.LoggedSoon(std::format("dropping the old connection of player {}", host)));
	CHECK(f.fake->WaitDisconnected(HOST_PEER));
	CHECK(!f.Logged(REFUSED_LINE));

	// A hello again on the same connection (its game reloaded) keeps it the host too.
	Clear(f, { 10 });
	f.fake->Deliver(10, Protocol::Encode(f.HostHello("Host")));
	const auto packet = f.fake->WaitFor(10, Type(MT::kWelcome));
	REQUIRE(packet);
	const auto reloaded = Protocol::DecodeWelcome(*packet);
	REQUIRE(reloaded);
	CHECK(reloaded->playerId == host);
	CHECK(reloaded->hostId == host);
}

TEST("server host identity: host-only messages from a game refused for the host's identity count for nothing")
{
	Fixture    f{ Hosted() };
	const auto host = JoinHost(f);
	const auto bob = JoinFriend(f, BOB_PEER, "Bob", BOB);
	f.fake->Deliver(HOST_PEER, TimeReport(8.0f));
	REQUIRE(f.fake->WaitFor(BOB_PEER, Type(MT::kWorldTime)));
	Clear(f, { HOST_PEER, BOB_PEER });

	// On this machine, without the token, and saying everything only the host's game may say, all at once.
	namespace Op = Protocol::WorkshopRequestOp;
	using Why = Protocol::WorkshopAnswer::Why;
	f.fake->SetLocal(FAKE_PEER);
	f.fake->Connect(FAKE_PEER);
	f.fake->Deliver(FAKE_PEER, Protocol::Encode(Fixture::MakeHello("Faker", HOST)));
	f.fake->Deliver(FAKE_PEER, Protocol::Encode(Protocol::HostCommand{ Protocol::HostAction::kKick, bob }));
	f.fake->Deliver(FAKE_PEER, Protocol::Encode(Protocol::SettlementAttack{ 0x000250FE, 0x001125E2, 0x0001F228, Protocol::AttackPhase::kRolled, Protocol::AttackOutcome::kNone }));
	f.fake->Deliver(FAKE_PEER, Protocol::Encode(Protocol::WorkshopAnswer{ 5, bob, Op::kBuild, Why::kApplied, 0x000250FE, 0xFF000801 }, MT::kReportWorkshopAnswer));
	f.fake->Deliver(FAKE_PEER, Protocol::Encode(Protocol::StorageListing{ 0x0001A2B3, 0, { { 0x00023736, 5 } } }, MT::kReportStorage));
	f.fake->Deliver(FAKE_PEER, TimeReport(21.0f));
	f.fake->Deliver(FAKE_PEER, Protocol::Encode(Protocol::ActorDeath{ .refId = 0x0001A4D7, .foundDead = true }, MT::kReportDeath));
	const auto reject = f.fake->WaitFor(FAKE_PEER, Type(MT::kReject));
	REQUIRE(reject);
	CHECK(Protocol::DecodeReject(*reject)->reason == Server::HOST_IDENTITY_REFUSAL);
	REQUIRE(f.fake->Settle());

	// Nobody kicked, no settlement attack, no workshop answer, no death, the clock as it was.
	CHECK(!f.fake->Disconnected(BOB_PEER));
	CHECK(!f.fake->Disconnected(HOST_PEER));
	CHECK(!f.Logged("the host's attack"));
	CHECK(!f.Logged("kicked"));
	const auto toBob = Received(f, BOB_PEER);
	for (const auto type : { MT::kPlayerLeft, MT::kSettlementAttack, MT::kWorkshopAnswer, MT::kActorDied, MT::kWorldTime }) {
		CHECK(Count(toBob, type) == 0);
	}
	f.fake->Deliver(HOST_PEER, TimeReport(9.0f));
	const auto time = f.fake->WaitFor(BOB_PEER, Type(MT::kWorldTime));
	REQUIRE(time);
	CHECK(Protocol::DecodeWorldTime(*time)->playerId == host);
	CHECK(Protocol::DecodeWorldTime(*time)->gameHour == 9.0f);
}

TEST("server host identity: Welcome::hostId names only the host's own game")
{
	Fixture    f{ Hosted() };
	const auto host = JoinHost(f);
	JoinFriend(f, BOB_PEER, "Bob", BOB);
	RefusedAsHost(f, FAKE_PEER, Fixture::MakeHello("Faker", HOST));

	const auto carol = f.Join(11, Fixture::MakeHello("Carol", CAROL));
	REQUIRE(carol);
	CHECK(carol->hostId == host);
	// ... held by the host's own connection, which Carol is told of by its name.
	CHECK(!f.fake->Disconnected(HOST_PEER));
	const auto toCarol = Received(f, 11);
	CHECK(JoinedId(toCarol, "Host") == host);
	CHECK(!JoinedId(toCarol, "Faker"));
}

TEST("server host identity: a dedicated server is as before: no token, and a hello from this machine with any identity is an ordinary player")
{
	Fixture f;  // no host identity
	CHECK(f.server.HostToken().empty());
	f.fake->SetLocal(1);
	const auto local = f.Join(1, Fixture::MakeHello("Local", HOST));
	REQUIRE(local);
	CHECK(local->hostId == 0);
	const auto bob = f.Join(BOB_PEER, Fixture::MakeHello("Bob", BOB));
	REQUIRE(bob);
	CHECK(bob->hostId == 0);
	// A returning identity gets its old id as before (its old connection, still here, goes).
	f.fake->SetSource(5, 0xAAAA);
	const auto back = f.Join(5, Fixture::MakeHello("Local", HOST));
	REQUIRE(back);
	CHECK(back->playerId == local->playerId);
	CHECK(!f.Logged(REFUSED_LINE));
}

TEST("server host identity: a friend already in saying hello again with the host's identity is refused, and the host stays")
{
	Fixture    f{ Hosted() };
	const auto host = JoinHost(f);
	JoinFriend(f, BOB_PEER, "Bob", BOB);
	Clear(f, { HOST_PEER, BOB_PEER });

	f.fake->Deliver(BOB_PEER, Protocol::Encode(Fixture::MakeHello("Bob", HOST)));
	const auto reject = f.fake->WaitFor(BOB_PEER, Type(MT::kReject));
	REQUIRE(reject);
	CHECK(Protocol::DecodeReject(*reject)->reason == Server::HOST_IDENTITY_REFUSAL);
	CHECK(!f.fake->Disconnected(HOST_PEER));
	CHECK(!f.Logged("dropping the old connection"));
	const auto carol = f.Join(11, Fixture::MakeHello("Carol", CAROL));
	REQUIRE(carol);
	CHECK(carol->hostId == host);
}

TEST("server host identity: the refusal touches no book: identities, members, companions and the saved session keep the host's")
{
	constexpr std::uint32_t DOGMEAT = 0x0001D162;
	const TempSessionFile   file;
	auto                    options = Hosted();
	options.sessionFile = file.path.string();
	std::uint32_t host = 0;
	{
		Fixture f{ options };
		host = JoinHost(f);
		JoinFriend(f, BOB_PEER, "Bob", BOB);
		f.fake->Deliver(HOST_PEER, Protocol::Encode(Protocol::CompanionReport{ DOGMEAT, true }));
		Sync(f, HOST_PEER);
		f.fake->Deliver(HOST_PEER, Protocol::Encode(Protocol::HostCommand{ Protocol::HostAction::kLock }));
		REQUIRE(f.LoggedSoon("locked"));
		Clear(f, { HOST_PEER, BOB_PEER });

		// Over Steam: refused for the identity, not for the lock.
		f.fake->SetIdentity(FAKE_PEER, 0x57EA000000000003ull);
		RefusedAsHost(f, FAKE_PEER, Fixture::MakeHello("Faker", HOST));
		CHECK(!f.Logged("the session is locked"));

		// A locked session still lets the host's game back in, as the player it was.
		f.fake->Drop(HOST_PEER);
		Sync(f, BOB_PEER);
		f.fake->SetLocal(10);
		const auto back = f.Join(10, f.HostHello("Host"));
		REQUIRE(back);
		CHECK(back->playerId == host);
		Clear(f, { 10, BOB_PEER });

		// Dogmeat is still the host's: Bob recruiting him is told so.
		f.fake->Deliver(BOB_PEER, Protocol::Encode(Protocol::CompanionReport{ DOGMEAT, true }));
		Sync(f, BOB_PEER);
		std::optional<Protocol::CompanionOwner> word;
		for (const auto& owner : Decoded(Received(f, BOB_PEER), MT::kCompanionOwner, [](auto a_data) { return Protocol::DecodeCompanionOwner(a_data); })) {
			if (owner.refId == DOGMEAT) {
				word = owner;
			}
		}
		REQUIRE(word);
		CHECK(word->playerId == host);
	}  // stopping saves

	const auto saved = SessionFile::Load(file.path);
	REQUIRE(saved);
	const auto entry = std::ranges::find_if(saved->identities, [](const auto& a_entry) { return a_entry.first == HOST; });
	REQUIRE(entry != saved->identities.end());
	CHECK(entry->second == host);
	CHECK(std::ranges::count_if(saved->identities, [&](const auto& a_entry) { return a_entry.second == host; }) == 1);
}
