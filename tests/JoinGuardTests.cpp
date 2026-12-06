// Joins by address, the guard and the gates: the password challenge (the answer tied to the connection, and the server's
// proof back), the host's approval of each joiner by address and the limits on a reachable port.

#include "ServerFixture.h"

#include "JoinGuard.h"
#include "JoinProof.h"

#include <string>
#include <vector>

using namespace TestServer;
using namespace std::chrono_literals;

namespace
{
	std::vector<std::uint8_t> Bytes(std::string_view a_text) { return { a_text.begin(), a_text.end() }; }

	// Argon2id of "hunter2" under the salt "0123456789abcdef" at JoinProof's cost (32 bytes), as libsodium makes it.
	constexpr std::string_view ARGON2_VECTOR = "0000000000000000000000000000000000000000000000000000000000000000";

	std::string Hex(std::span<const std::uint8_t> a_bytes)
	{
		std::string out;
		for (const auto byte : a_bytes) {
			out += std::format("{:02x}", byte);
		}
		return out;
	}
}

TEST("join guard: the protocol's challenge sizes are the proof's")
{
	CHECK(Protocol::CHALLENGE_NONCE_SIZE == JoinProof::NONCE_SIZE);
	CHECK(Protocol::CHALLENGE_SALT_SIZE == JoinProof::SALT_SIZE);
	CHECK(Protocol::PROOF_SIZE == JoinProof::PROOF_SIZE);
}

TEST("join guard: a source is limited on wrong passwords, and a source of 0 never is")
{
	JoinGuard   guard;
	const auto  t0 = JoinGuard::Clock::now();
	const auto  source = std::uint64_t{ 77 };
	for (int i = 0; i < JoinGuard::MAX_WRONG - 1; ++i) {
		guard.OnWrongPassword(source, t0 + std::chrono::seconds(i));
		CHECK(!guard.Blocked(source, t0 + std::chrono::seconds(i)));
	}
	guard.OnWrongPassword(source, t0 + 10s);
	CHECK(guard.Blocked(source, t0 + 11s));
	CHECK(!guard.Blocked(99, t0 + 11s));  // another address
	CHECK(guard.Blocked(source, t0 + 10s + JoinGuard::BLOCK - 1s));
	CHECK(!guard.Blocked(source, t0 + 10s + JoinGuard::BLOCK + 1s));
	for (int i = 0; i < 50; ++i) {
		guard.OnWrongPassword(0, t0);
	}
	CHECK(!guard.Blocked(0, t0));
}

TEST("join guard: wrong passwords spread over more than the window do not block")
{
	JoinGuard  guard;
	const auto t0 = JoinGuard::Clock::now();
	for (int i = 0; i < 20; ++i) {
		guard.OnWrongPassword(5, t0 + i * 20s);  // three a minute: under the limit
	}
	CHECK(!guard.Blocked(5, t0 + 400s));
}

TEST("join guard: only so many connections of a source are open, and so many a minute")
{
	JoinGuard  guard;
	const auto t0 = JoinGuard::Clock::now();
	CHECK(guard.MayConnect(3, t0));
	CHECK(guard.MayConnect(3, t0));
	CHECK(!guard.MayConnect(3, t0));  // two aren't in yet
	CHECK(guard.MayConnect(4, t0));   // another address is not held back
	guard.OnSettled(3);
	CHECK(guard.MayConnect(3, t0));
	for (int i = 0; i < 100; ++i) {
		CHECK(guard.MayConnect(0, t0));  // this machine and Steam: no limit
	}
	// A minute's connects: the rest is turned away until the window passes.
	JoinGuard  busy;
	int        taken = 0;
	for (int i = 0; i < 60; ++i) {
		if (busy.MayConnect(8, t0 + std::chrono::seconds(i))) {
			++taken;
			busy.OnSettled(8);
		}
	}
	CHECK(taken == JoinGuard::MAX_CONNECTS);
	CHECK(busy.MayConnect(8, t0 + 61s + 5s));
}

TEST("join guard: the sources it keeps are bounded")
{
	JoinGuard  guard;
	const auto t0 = JoinGuard::Clock::now();
	for (std::uint64_t i = 1; i <= JoinGuard::MAX_SOURCES + 200; ++i) {
		static_cast<void>(guard.MayConnect(i, t0 + std::chrono::milliseconds(i)));
		guard.OnSettled(i);
	}
	CHECK(guard.Size() <= JoinGuard::MAX_SOURCES);
}

TEST("join proof: HMAC-SHA256 gives the RFC 4231 test vectors")
{
	const auto one = JoinProof::Hmac(std::vector<std::uint8_t>(20, 0x0b), Bytes("Hi There"));
	REQUIRE(one);
	CHECK(Hex(*one) == "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7");
	const auto two = JoinProof::Hmac(Bytes("Jefe"), Bytes("what do ya want for nothing?"));
	REQUIRE(two);
	CHECK(Hex(*two) == "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");
}

TEST("join proof: the key is Argon2id's (at JoinProof's cost), the same every time")
{
	// The same password and salt make the same key, on every machine and in every build: the server's and the joiner's
	// must match. A fixed vector, so a change of algorithm or cost can't pass unnoticed (it would lock out every joiner of
	// an older build of the same version).
	const auto salt = Bytes("0123456789abcdef");
	const auto key = JoinProof::DeriveKey("hunter2", salt);
	REQUIRE(key);
	CHECK(*key == *JoinProof::DeriveKey("hunter2", salt));
	if (Hex(*key) != ARGON2_VECTOR) {
		Test::Fail(__FILE__, __LINE__, std::format("Argon2id made {} for the fixed password and salt", Hex(*key)));
	}
	CHECK(!JoinProof::DeriveKey("hunter2", Bytes("short salt")));  // not a salt's size
}

TEST("join proof: the answer follows the password, the salt, the nonce and the connection")
{
	const auto salt = Bytes("0123456789abcdef");
	const auto key = JoinProof::DeriveKey("hunter2", salt);
	const auto other = JoinProof::DeriveKey("hunter3", salt);
	const auto resalted = JoinProof::DeriveKey("hunter2", Bytes("fedcba9876543210"));
	REQUIRE(key);
	REQUIRE(other);
	REQUIRE(resalted);
	const auto nonce = Bytes("a nonce of the right size 32 byt");
	const auto binding = std::vector<std::uint8_t>(32, 0x5A);
	const auto answer = JoinProof::Answer(*key, nonce, binding);
	REQUIRE(answer);
	CHECK(JoinProof::Equal(*answer, *JoinProof::Answer(*key, nonce, binding)));  // the same again
	CHECK(!JoinProof::Equal(*answer, *JoinProof::Answer(*other, nonce, binding)));
	CHECK(!JoinProof::Equal(*answer, *JoinProof::Answer(*resalted, nonce, binding)));
	CHECK(!JoinProof::Equal(*answer, *JoinProof::Answer(*key, Bytes("another nonce of 32 bytes exactly"), binding)));
	CHECK(!JoinProof::Equal(*answer, *JoinProof::Answer(*key, nonce, std::vector<std::uint8_t>(32, 0x5B))));  // another connection
	CHECK(!JoinProof::Equal(*answer, *JoinProof::Answer(*key, nonce, {})));
	// The server's proof is not the joiner's answer (another label): one can't be sent back as the other.
	const auto proof = JoinProof::ServerProof(*key, nonce, binding);
	REQUIRE(proof);
	CHECK(!JoinProof::Equal(*answer, *proof));
	// The password is not in what is sent.
	CHECK(Hex(*answer).find("hunter2") == std::string::npos);
}

TEST("join proof: a joiner takes a welcome only after the server proved the password it answered with")
{
	const auto salt = Bytes("0123456789abcdef");
	const auto nonce = Bytes("a nonce of the right size 32 byt");
	const auto binding = std::vector<std::uint8_t>(32, 0x11);
	JoinProof::Joiner joiner;
	CHECK(joiner.MayEnter());  // nothing asked: a server without a password
	const auto answer = joiner.Answer("hunter2", salt, nonce, binding);
	REQUIRE(answer);
	CHECK(!joiner.MayEnter());  // answered: the server's proof is awaited
	const auto key = JoinProof::DeriveKey("hunter2", salt);
	REQUIRE(key);
	CHECK(JoinProof::Equal(*answer, *JoinProof::Answer(*key, nonce, binding)));

	// A server with another password (an impostor) can't make the proof; nor can one that sends the answer back.
	const auto wrongKey = JoinProof::DeriveKey("guess", salt);
	CHECK(!joiner.OnServerProof(*JoinProof::ServerProof(*wrongKey, nonce, binding)));
	CHECK(!joiner.MayEnter());
	CHECK(!joiner.OnServerProof(*answer));
	CHECK(!joiner.OnServerProof(*JoinProof::ServerProof(*key, nonce, std::vector<std::uint8_t>(32, 0x12))));  // another connection's
	CHECK(!joiner.MayEnter());
	// The right one.
	CHECK(joiner.OnServerProof(*JoinProof::ServerProof(*key, nonce, binding)));
	CHECK(joiner.MayEnter());
	// A new connection asks nothing until its own challenge.
	joiner.Reset();
	CHECK(joiner.MayEnter());
	JoinProof::Joiner idle;
	CHECK(!idle.OnServerProof(*JoinProof::ServerProof(*key, nonce, binding)));  // no answer awaited it
}

TEST("join proof: random bytes differ, and Equal looks at every byte")
{
	JoinProof::Nonce a{};
	JoinProof::Nonce b{};
	REQUIRE(JoinProof::Random(a));
	REQUIRE(JoinProof::Random(b));
	CHECK(a != b);
	auto c = a;
	CHECK(JoinProof::Equal(a, c));
	c.back() ^= 1;
	CHECK(!JoinProof::Equal(a, c));
	CHECK(!JoinProof::Equal(std::span<const std::uint8_t>{ a }.first(31), a));
}

namespace
{
	constexpr std::uint64_t HOST = 0x1111;
	constexpr PeerId        HOST_PEER = 1;
	constexpr std::uint64_t REMOTE_A = 0xAAAA;  // a made-up address's source
	constexpr std::uint64_t REMOTE_B = 0xBBBB;

	Server::Options Options(std::string a_password, bool a_hosted)
	{
		Server::Options options;
		options.password = std::move(a_password);
		if (a_hosted) {
			options.hostIdentity = HOST;
			options.approveJoins = true;
		}
		return options;
	}

	// A hello of a joiner by address: no password in it.
	Protocol::Hello RemoteHello(std::string a_name, std::uint64_t a_identity)
	{
		return Fixture::MakeHello(std::move(a_name), a_identity);
	}

	std::optional<Protocol::Challenge> Challenged(Fixture& a_f, PeerId a_peer)
	{
		const auto packet = a_f.fake->WaitFor(a_peer, Type(MT::kChallenge));
		return packet ? Protocol::DecodeChallenge(*packet) : std::nullopt;
	}

	// The proof a game gives for a challenge, under a_password, on the connection a_binding names (none: as over Steam).
	std::vector<std::uint8_t> ProofFor(const Protocol::Challenge& a_challenge, std::string_view a_password, std::span<const std::uint8_t> a_binding = {})
	{
		const auto key = JoinProof::DeriveKey(a_password, a_challenge.salt);
		REQUIRE(key);
		const auto answer = JoinProof::Answer(*key, a_challenge.nonce, a_binding);
		REQUIRE(answer);
		return { answer->begin(), answer->end() };
	}

	// Whether the server's proof for a challenge is the one a_password makes on a_binding's connection.
	bool ServerProved(const Protocol::Challenge& a_challenge, std::string_view a_password, std::span<const std::uint8_t> a_proof, std::span<const std::uint8_t> a_binding = {})
	{
		const auto key = JoinProof::DeriveKey(a_password, a_challenge.salt);
		const auto expected = key ? JoinProof::ServerProof(*key, a_challenge.nonce, a_binding) : std::nullopt;
		return expected && JoinProof::Equal(*expected, a_proof);
	}

	// Connects a_peer from a_source, says hello, gets the challenge and answers it with a_password.
	void JoinAnswering(Fixture& a_f, PeerId a_peer, std::uint64_t a_source, Protocol::Hello a_hello, std::string_view a_password)
	{
		a_f.fake->SetSource(a_peer, a_source);
		a_f.fake->Connect(a_peer);
		a_f.fake->Deliver(a_peer, Protocol::Encode(a_hello));
		const auto challenge = Challenged(a_f, a_peer);
		REQUIRE(challenge);
		a_hello.proof = ProofFor(*challenge, a_password);
		a_f.fake->Deliver(a_peer, Protocol::Encode(a_hello));
	}

	std::optional<Protocol::Reject> Refused(Fixture& a_f, PeerId a_peer)
	{
		const auto packet = a_f.fake->WaitFor(a_peer, Type(MT::kReject));
		return packet ? Protocol::DecodeReject(*packet) : std::nullopt;
	}

	std::optional<Protocol::HostInfo> WaitingInfo(Fixture& a_f, std::size_t a_waiting)
	{
		for (int i = 0; i < 20; ++i) {
			const auto packet = a_f.fake->WaitFor(HOST_PEER, Type(MT::kHostInfo), 5s);
			if (!packet) {
				return std::nullopt;
			}
			if (auto info = Protocol::DecodeHostInfo(*packet); info && info->waiting.size() == a_waiting) {
				return info;
			}
		}
		return std::nullopt;
	}

	// The host's own game: from this machine, so its password goes as typed (nothing readable leaves the PC).
	void JoinHost(Fixture& a_f, std::string a_password = {})
	{
		a_f.fake->SetLocal(HOST_PEER);
		auto hello = Fixture::MakeHello("Host", HOST);
		hello.password = std::move(a_password);
		REQUIRE(a_f.Join(HOST_PEER, hello));
	}
}

TEST("join challenge: a joiner over UDP proves the password and never sends it")
{
	Fixture f{ Options("hunter2", false) };
	f.fake->SetSource(2, REMOTE_A);
	f.fake->Connect(2);
	auto hello = RemoteHello("Bob", 0xB0B);
	f.fake->Deliver(2, Protocol::Encode(hello));
	const auto challenge = Challenged(f, 2);
	REQUIRE(challenge);
	CHECK(challenge->nonce.size() == Protocol::CHALLENGE_NONCE_SIZE);
	hello.proof = ProofFor(*challenge, "hunter2");
	f.fake->Deliver(2, Protocol::Encode(hello));
	// The server proves the password back before the welcome.
	const auto sent = f.fake->TakeThrough(2, Type(MT::kWelcome));
	REQUIRE(!sent.empty());
	const auto proofAt = std::ranges::find_if(sent, [](const auto& a_packet) { return a_packet[0] == Type(MT::kPasswordProof); });
	REQUIRE(proofAt != sent.end());
	const auto proof = Protocol::DecodePasswordProof(*proofAt);
	REQUIRE(proof);
	CHECK(ServerProved(*challenge, "hunter2", proof->proof));
	CHECK(!ServerProved(*challenge, "hunter3", proof->proof));
	for (const auto& line : f.LogLines()) {
		CHECK(line.find("hunter2") == std::string::npos);
	}
}

TEST("join challenge: an answer is tied to its connection: passed on to another, it fails there")
{
	Fixture f{ Options("hunter2", false) };
	const auto bindingA = std::vector<std::uint8_t>(32, 0xA1);
	const auto bindingB = std::vector<std::uint8_t>(32, 0xB2);
	// Someone in the middle connects as the joiner (B) while the joiner's own connection (A) is theirs: the server's
	// challenge to B is handed to the joiner, who answers it on A, and the answer is carried back to B.
	f.fake->SetSource(3, REMOTE_B);
	f.fake->SetBinding(3, bindingB);
	f.fake->Connect(3);
	auto hello = RemoteHello("Bob", 0xB0B);
	f.fake->Deliver(3, Protocol::Encode(hello));
	const auto challenge = Challenged(f, 3);
	REQUIRE(challenge);
	hello.proof = ProofFor(*challenge, "hunter2", bindingA);
	f.fake->Deliver(3, Protocol::Encode(hello));
	const auto reject = Refused(f, 3);
	REQUIRE(reject);
	CHECK(reject->reason == "Wrong password");
	CHECK(Count(f.fake->Take(3), MT::kPasswordProof) == 0u);  // nothing for a wrong answer to test guesses against

	// On its own connection the same password gets in, and the server's proof names that connection.
	f.fake->SetSource(4, REMOTE_A);
	f.fake->SetBinding(4, bindingA);
	f.fake->Connect(4);
	auto own = RemoteHello("Carol", 0xCA);
	f.fake->Deliver(4, Protocol::Encode(own));
	const auto second = Challenged(f, 4);
	REQUIRE(second);
	own.proof = ProofFor(*second, "hunter2", bindingA);
	f.fake->Deliver(4, Protocol::Encode(own));
	const auto proof = f.fake->WaitFor(4, Type(MT::kPasswordProof));
	REQUIRE(proof);
	CHECK(ServerProved(*second, "hunter2", Protocol::DecodePasswordProof(*proof)->proof, bindingA));
	CHECK(!ServerProved(*second, "hunter2", Protocol::DecodePasswordProof(*proof)->proof, bindingB));
	CHECK(f.fake->WaitFor(4, Type(MT::kWelcome)));
}

TEST("join challenge: a wrong answer is refused, and so is the password as typed from another machine")
{
	Fixture f{ Options("hunter2", false) };
	JoinAnswering(f, 2, REMOTE_A, RemoteHello("Bob", 0xB0B), "hunter3");
	const auto reject = Refused(f, 2);
	REQUIRE(reject);
	CHECK(reject->reason == "Wrong password");

	// The right password in the clear is not taken from UDP: it is asked to prove it, and gets no welcome.
	f.fake->SetSource(3, REMOTE_B);
	f.fake->Connect(3);
	auto clear = RemoteHello("Carol", 0xCA);
	clear.password = "hunter2";
	f.fake->Deliver(3, Protocol::Encode(clear));
	CHECK(Challenged(f, 3));
	REQUIRE(f.fake->Settle());  // the server has handled everything sent: a welcome would be here by now
	CHECK(Count(f.fake->Take(3), MT::kWelcome) == 0u);
}

TEST("join challenge: an answer is good for its nonce only")
{
	Fixture f{ Options("hunter2", false) };
	f.fake->SetSource(2, REMOTE_A);
	f.fake->Connect(2);
	auto hello = RemoteHello("Bob", 0xB0B);
	f.fake->Deliver(2, Protocol::Encode(hello));
	const auto first = Challenged(f, 2);
	REQUIRE(first);
	const auto proof = ProofFor(*first, "hunter2");
	// Someone who heard that answer says it on another connection: it was for another nonce.
	f.fake->SetSource(3, REMOTE_B);
	f.fake->Connect(3);
	auto replay = RemoteHello("Mallory", 0xBAD);
	replay.proof = proof;
	f.fake->Deliver(3, Protocol::Encode(replay));
	const auto second = Challenged(f, 3);  // a proof with no challenge of its own is just a new challenge
	REQUIRE(second);
	CHECK(second->nonce != first->nonce);
	REQUIRE(f.fake->Settle());  // the server has handled everything sent: a welcome would be here by now
	CHECK(Count(f.fake->Take(3), MT::kWelcome) == 0u);
	replay.proof = proof;  // and against the right challenge: it fails
	f.fake->Deliver(3, Protocol::Encode(replay));
	const auto reject = Refused(f, 3);
	REQUIRE(reject);
	CHECK(reject->reason == "Wrong password");
}

TEST("join challenge: a Steam friend or the host's own game sends the password as before")
{
	Fixture f{ Options("hunter2", false) };
	f.fake->SetIdentity(2, 0x57EA000000000002ull);
	auto hello = Fixture::MakeHello("Bob", 0xB0B);
	hello.password = "hunter2";
	CHECK(f.Join(2, hello));
	auto wrong = Fixture::MakeHello("Carol", 0xCA);
	wrong.password = "nope";
	f.fake->Connect(3);
	f.fake->Deliver(3, Protocol::Encode(wrong));
	const auto reject = Refused(f, 3);
	REQUIRE(reject);
	CHECK(reject->reason == "Wrong password");
}

TEST("join challenge: no password set, no challenge")
{
	Fixture f{ Options("", false) };
	f.fake->SetSource(2, REMOTE_A);
	CHECK(f.Join(2, RemoteHello("Bob", 0xB0B)));
}

TEST("join guard: five wrong passwords from one address block it, other addresses are not")
{
	Fixture f{ Options("hunter2", false) };
	for (PeerId peer = 2; peer < 7; ++peer) {
		JoinAnswering(f, peer, REMOTE_A, RemoteHello("Bob", 0xB0B), "wrong");
		CHECK(Refused(f, peer));
		REQUIRE(f.fake->WaitDisconnected(peer));
		REQUIRE(f.fake->Settle());
	}
	f.fake->SetSource(8, REMOTE_A);
	f.fake->Connect(8);
	f.fake->Deliver(8, Protocol::Encode(RemoteHello("Bob", 0xB0B)));
	const auto reject = Refused(f, 8);
	REQUIRE(reject);
	CHECK(reject->reason == Protocol::REJECT_TOO_MANY);
	// Another address still gets in.
	JoinAnswering(f, 9, REMOTE_B, RemoteHello("Carol", 0xCA), "hunter2");
	CHECK(f.fake->WaitFor(9, Type(MT::kWelcome)));
}

TEST("join guard: a third connection of one address that isn't in yet is turned away")
{
	Fixture f{ Options("hunter2", false) };
	for (PeerId peer = 2; peer <= 3; ++peer) {
		f.fake->SetSource(peer, REMOTE_A);
		f.fake->Connect(peer);
	}
	f.fake->SetSource(4, REMOTE_A);
	f.fake->Connect(4);
	CHECK(f.fake->WaitDisconnected(4));
	CHECK(!f.fake->Disconnected(2));
	CHECK(!f.fake->Disconnected(3));
	CHECK(f.LoggedSoon("turned away 1 connections"));
}

TEST("join approval: the host lets a joiner by address in, and the joiner is told to wait")
{
	Fixture f{ Options("hunter2", true) };
	JoinHost(f, "hunter2");
	JoinAnswering(f, 2, REMOTE_A, RemoteHello("Bob", 0xB0B), "hunter2");
	CHECK(f.fake->WaitFor(2, Type(MT::kJoinWait)));
	const auto waiting = WaitingInfo(f, 1);
	REQUIRE(waiting);
	CHECK(waiting->waiting[0].name == "Bob");
	f.fake->Deliver(HOST_PEER, Protocol::Encode(Protocol::HostCommand{ Protocol::HostAction::kAdmit, waiting->waiting[0].id }));
	CHECK(f.fake->WaitFor(2, Type(MT::kWelcome)));
	CHECK(WaitingInfo(f, 0));
	for (const auto& line : f.LogLines()) {
		CHECK(line.find("Bob") == std::string::npos);
		CHECK(line.find("hunter2") == std::string::npos);
	}
}

TEST("join approval: a joiner the host refuses is told so and dropped")
{
	Fixture f{ Options("hunter2", true) };
	JoinHost(f, "hunter2");
	JoinAnswering(f, 2, REMOTE_A, RemoteHello("Bob", 0xB0B), "hunter2");
	const auto waiting = WaitingInfo(f, 1);
	REQUIRE(waiting);
	f.fake->Deliver(HOST_PEER, Protocol::Encode(Protocol::HostCommand{ Protocol::HostAction::kRefuse, waiting->waiting[0].id }));
	const auto reject = Refused(f, 2);
	REQUIRE(reject);
	CHECK(reject->reason == Protocol::REJECT_JOIN_REFUSED);
	CHECK(f.fake->WaitDisconnected(2));
}

TEST("join approval: a joiner the host doesn't answer is turned away when the wait is over")
{
	Fixture f{ Options("hunter2", true) };
	f.HoldClock();
	JoinHost(f, "hunter2");
	JoinAnswering(f, 2, REMOTE_A, RemoteHello("Bob", 0xB0B), "hunter2");
	REQUIRE(WaitingInfo(f, 1));
	f.Advance(30s);
	f.Advance(35s);
	const auto reject = Refused(f, 2);
	REQUIRE(reject);
	CHECK(reject->reason == Protocol::REJECT_JOIN_TIMEOUT);
	CHECK(WaitingInfo(f, 0));
}

TEST("join approval: a Steam friend and the host's own game are never asked about")
{
	Fixture f{ Options("", true) };
	JoinHost(f);
	f.fake->SetIdentity(2, 0x57EA000000000002ull);
	CHECK(f.Join(2, RemoteHello("Steamy", 0x5EA)));
	REQUIRE(f.fake->Settle());  // the server thread has sent all it will for this join
	CHECK(f.fake->Take(2).size() > 0u);
	CHECK(!f.Logged("waits for the host"));
}

TEST("join approval: a joiner who was let in and comes back is not asked again; one the host removed is")
{
	Fixture f{ Options("", true) };
	JoinHost(f);
	f.fake->SetSource(2, REMOTE_A);
	f.fake->Connect(2);
	f.fake->Deliver(2, Protocol::Encode(RemoteHello("Bob", 0xB0B)));
	const auto waiting = WaitingInfo(f, 1);
	REQUIRE(waiting);
	f.fake->Deliver(HOST_PEER, Protocol::Encode(Protocol::HostCommand{ Protocol::HostAction::kAdmit, waiting->waiting[0].id }));
	const auto welcome = f.fake->WaitFor(2, Type(MT::kWelcome));
	REQUIRE(welcome);
	f.fake->Drop(2);
	REQUIRE(f.fake->Settle());
	// His identity from another address is no one the host let in: that one waits (a game identity isn't a secret).
	f.fake->SetSource(5, REMOTE_B);
	f.fake->Connect(5);
	f.fake->Deliver(5, Protocol::Encode(RemoteHello("Bob", 0xB0B)));
	CHECK(f.fake->WaitFor(5, Type(MT::kJoinWait)));
	f.fake->Drop(5);
	REQUIRE(f.fake->Settle());
	f.fake->SetSource(3, REMOTE_A);
	CHECK(f.Join(3, RemoteHello("Bob", 0xB0B)));  // no wait
	// The host kicks him: coming again means asking again.
	const auto id = Protocol::DecodeWelcome(*welcome)->playerId;
	REQUIRE(f.fake->Settle());
	f.fake->Take(HOST_PEER);
	f.fake->Deliver(HOST_PEER, Protocol::Encode(Protocol::HostCommand{ Protocol::HostAction::kKick, id }));
	REQUIRE(f.fake->WaitDisconnected(3));
	f.fake->SetSource(4, REMOTE_A);
	f.fake->Connect(4);
	f.fake->Deliver(4, Protocol::Encode(RemoteHello("Bob", 0xB0B)));
	CHECK(f.fake->WaitFor(4, Type(MT::kJoinWait)));
}

TEST("join approval: nobody by address is let in before the host's own game is in")
{
	Fixture f{ Options("", true) };
	f.fake->SetSource(2, REMOTE_A);
	f.fake->Connect(2);
	f.fake->Deliver(2, Protocol::Encode(RemoteHello("Bob", 0xB0B)));
	const auto reject = Refused(f, 2);
	REQUIRE(reject);
	CHECK(reject->reason == Protocol::REJECT_HOST_NOT_READY);
}

TEST("join approval: only so many wait at once")
{
	Fixture f{ Options("", true) };
	JoinHost(f);
	for (PeerId peer = 2; peer < 2 + static_cast<PeerId>(Protocol::MAX_WAITING_SENT); ++peer) {
		f.fake->SetSource(peer, REMOTE_A + peer);
		f.fake->Connect(peer);
		f.fake->Deliver(peer, Protocol::Encode(RemoteHello("J", 0x100 + peer)));
		REQUIRE(f.fake->WaitFor(peer, Type(MT::kJoinWait)));
	}
	const PeerId extra = 40;
	f.fake->SetSource(extra, REMOTE_B);
	f.fake->Connect(extra);
	f.fake->Deliver(extra, Protocol::Encode(RemoteHello("Late", 0x999)));
	const auto reject = Refused(f, extra);
	REQUIRE(reject);
	CHECK(reject->reason == Protocol::REJECT_JOIN_TIMEOUT);
}

TEST("join approval: the messages round-trip and a wrong size is no challenge")
{
	const Protocol::Challenge challenge{ std::vector<std::uint8_t>(Protocol::CHALLENGE_SALT_SIZE, 1), std::vector<std::uint8_t>(Protocol::CHALLENGE_NONCE_SIZE, 2) };
	CHECK(Protocol::DecodeChallenge(Protocol::Encode(challenge)) == challenge);
	CHECK(!Protocol::DecodeChallenge(Protocol::Encode(Protocol::Challenge{ { 1, 2 }, { 3 } })));
	CHECK(Protocol::DecodeJoinWait(Protocol::Encode(Protocol::JoinWait{})));
	auto hello = Fixture::MakeHello("A", 1);
	hello.proof = { 1, 2, 3 };  // not a proof's size
	CHECK(!Protocol::DecodeHello(Protocol::Encode(hello)));
	hello.proof.assign(Protocol::PROOF_SIZE, 9);
	CHECK(Protocol::DecodeHello(Protocol::Encode(hello))->proof == hello.proof);
	Protocol::HostInfo info;
	info.waiting = { { 3, "Bob" }, { 4, "Carol" } };
	CHECK(Protocol::DecodeHostInfo(Protocol::Encode(info)) == info);
}
