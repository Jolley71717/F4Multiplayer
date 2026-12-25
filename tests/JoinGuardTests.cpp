// Joins by address, the guard and the gates: the password challenge (the answer tied to the connection, and the server's
// proof back), the host's approval of each joiner by address and the limits on a reachable port.

#include "ServerFixture.h"

#include "JoinGuard.h"
#include "JoinProof.h"
#include "WelcomeGate.h"

#include <string>
#include <vector>

using namespace TestServer;
using namespace std::chrono_literals;

namespace
{
	std::vector<std::uint8_t> Bytes(std::string_view a_text) { return { a_text.begin(), a_text.end() }; }

	// Argon2id of "hunter2" under the salt "0123456789abcdef" at JoinProof's cost (32 bytes), as libsodium makes it.
	constexpr std::string_view ARGON2_VECTOR = "08604975361fa62cd17815b1d518ab89aebc2b1ec8234299c5133dc709a65918";
	// The same of no password.
	constexpr std::string_view ARGON2_EMPTY_VECTOR = "f86580ba5808b9bac61e840d1daca75c825763406013fd0234748c74d30119e9";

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

TEST("join guard: each wrong password makes the source wait twice as long, up to the long wait; a source of 0 never waits")
{
	JoinGuard  guard;
	const auto t0 = JoinGuard::Clock::now();
	const auto source = std::uint64_t{ 77 };
	CHECK(!guard.Blocked(source, t0));
	auto now = t0;
	for (int count = 1; count < JoinGuard::MAX_WRONG; ++count) {
		CHECK(guard.OnWrongPassword(source, now) == count);
		const auto wait = JoinGuard::FIRST_WAIT * (1 << (count - 1));  // 1 s, 2 s, 4 s ... 256 s
		CHECK(JoinGuard::WaitAfter(count) == wait);
		CHECK(guard.Blocked(source, now));
		CHECK(guard.Blocked(source, now + wait - 1ms));
		CHECK(!guard.Blocked(source, now + wait));
		CHECK(!guard.Blocked(99, now));  // another address
		now += wait;
	}
	// The tenth: the long wait, and again after every one past it.
	CHECK(guard.OnWrongPassword(source, now) == JoinGuard::MAX_WRONG);
	CHECK(guard.Blocked(source, now + JoinGuard::BLOCK - 1s));
	CHECK(!guard.Blocked(source, now + JoinGuard::BLOCK));
	now += JoinGuard::BLOCK;
	CHECK(guard.OnWrongPassword(source, now) == JoinGuard::MAX_WRONG + 1);
	CHECK(guard.Blocked(source, now + JoinGuard::BLOCK - 1s));
	CHECK(JoinGuard::WaitAfter(JoinGuard::MAX_WRONG + 50) == JoinGuard::BLOCK);
	// About six guesses an hour from one address, once it is in the long waits.
	CHECK(std::chrono::hours(1) / JoinGuard::BLOCK == 6);
	for (int i = 0; i < 50; ++i) {
		CHECK(guard.OnWrongPassword(0, t0) == 0);
	}
	CHECK(!guard.Blocked(0, t0));
}

TEST("join guard: the right password, or an hour with no wrong one, starts a source afresh")
{
	JoinGuard  guard;
	const auto t0 = JoinGuard::Clock::now();
	for (int i = 0; i < 5; ++i) {
		static_cast<void>(guard.OnWrongPassword(5, t0 + std::chrono::minutes(i * 10)));
	}
	guard.OnPasswordOk(5);
	CHECK(!guard.Blocked(5, t0 + 50min));
	CHECK(guard.OnWrongPassword(5, t0 + 50min) == 1);  // a friend who mistyped once more waits a second, not minutes

	for (int i = 0; i < 4; ++i) {
		static_cast<void>(guard.OnWrongPassword(6, t0 + std::chrono::minutes(i * 10)));
	}
	CHECK(guard.OnWrongPassword(6, t0 + 30min + JoinGuard::FORGET) == 1);
	CHECK(guard.OnWrongPassword(6, t0 + 30min + JoinGuard::FORGET + 2s) == 2);  // within the hour: counted on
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

TEST("join guard: the sources it keeps are bounded, and a source that guessed wrong is the last forgotten")
{
	JoinGuard  guard;
	const auto t0 = JoinGuard::Clock::now();
	static_cast<void>(guard.OnWrongPassword(1, t0));  // the first address seen, the longest unheard of
	for (std::uint64_t i = 2; i <= JoinGuard::MAX_SOURCES + 200; ++i) {
		static_cast<void>(guard.MayConnect(i, t0 + std::chrono::milliseconds(i)));
		guard.OnSettled(i);
	}
	CHECK(guard.Size() <= JoinGuard::MAX_SOURCES);
	// Past its wait, its count is still there: its next wrong one is the second, not a fresh first.
	CHECK(guard.OnWrongPassword(1, t0 + 10s) == 2);
}

TEST("welcome gate: before the welcome the server reads a hello only, a game only the answers to its hello")
{
	using Protocol::MessageType;
	std::size_t serverReads = 0;
	for (int value = 0; value <= 0xFFFF; ++value) {
		const auto type = static_cast<MessageType>(value);
		serverReads += WelcomeGate::ServerReads(type) ? 1 : 0;
	}
	CHECK(serverReads == 1u);
	CHECK(WelcomeGate::ServerReads(MessageType::kHello));
	CHECK(!WelcomeGate::ServerReads(MessageType::kHeartbeat));
	CHECK(WelcomeGate::ServerExpects(MessageType::kHeartbeat));
	CHECK(!WelcomeGate::ServerReads(MessageType::kHostCommand));
	CHECK(!WelcomeGate::ServerReads(MessageType::kReportDeath));
	for (const auto type : { MessageType::kWelcome, MessageType::kPluginTable, MessageType::kLoadOrder, MessageType::kReject, MessageType::kChallenge, MessageType::kPasswordProof, MessageType::kJoinWait,
			 MessageType::kRemoved }) {
		CHECK(WelcomeGate::ClientReads(type));
	}
	for (const auto type : { MessageType::kPlayerJoined, MessageType::kWorldState, MessageType::kActorDied, MessageType::kHostInfo, MessageType::kSessionRules, MessageType::kHeartbeatAck,
			 MessageType::kHello }) {
		CHECK(!WelcomeGate::ClientReads(type));
	}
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

	// No password has a key of its own, the same for a text that is empty and for none at all.
	const auto none = JoinProof::DeriveKey({}, salt);
	REQUIRE(none);
	CHECK(*none == *JoinProof::DeriveKey("", salt));
	if (Hex(*none) != ARGON2_EMPTY_VECTOR) {
		Test::Fail(__FILE__, __LINE__, std::format("Argon2id made {} for no password and the fixed salt", Hex(*none)));
	}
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
	CHECK(joiner.MayEnter(false));  // nothing asked: a server without a password
	const auto answer = joiner.Answer("hunter2", salt, nonce, binding);
	REQUIRE(answer);
	CHECK(!joiner.MayEnter(false));  // answered: the server's proof is awaited
	const auto key = JoinProof::DeriveKey("hunter2", salt);
	REQUIRE(key);
	CHECK(JoinProof::Equal(*answer, *JoinProof::Answer(*key, nonce, binding)));

	// A server with another password (an impostor) can't make the proof; nor can one that sends the answer back.
	const auto wrongKey = JoinProof::DeriveKey("guess", salt);
	CHECK(!joiner.OnServerProof(*JoinProof::ServerProof(*wrongKey, nonce, binding)));
	CHECK(!joiner.MayEnter(false));
	CHECK(!joiner.OnServerProof(*answer));
	CHECK(!joiner.OnServerProof(*JoinProof::ServerProof(*key, nonce, std::vector<std::uint8_t>(32, 0x12))));  // another connection's
	CHECK(!joiner.MayEnter(false));
	// The right one.
	CHECK(joiner.OnServerProof(*JoinProof::ServerProof(*key, nonce, binding)));
	CHECK(joiner.MayEnter(false));
	// A new connection asks nothing until its own challenge.
	joiner.Reset();
	CHECK(joiner.MayEnter(false));
	JoinProof::Joiner idle;
	CHECK(!idle.OnServerProof(*JoinProof::ServerProof(*key, nonce, binding)));  // no answer awaited it
}

TEST("join proof: a typed password has to be proved by the server, asked for or not")
{
	const auto salt = Bytes("0123456789abcdef");
	const auto nonce = Bytes("a nonce of the right size 32 byt");
	const auto binding = std::vector<std::uint8_t>(32, 0x11);
	JoinProof::Joiner joiner;
	CHECK(!joiner.MayEnter(true));
	CHECK(!joiner.WasAsked());
	REQUIRE(joiner.Answer("hunter2", salt, nonce, binding));
	CHECK(joiner.WasAsked());
	CHECK(!joiner.MayEnter(true));
	CHECK(joiner.OnServerProof(*JoinProof::ServerProof(*JoinProof::DeriveKey("hunter2", salt), nonce, binding)));
	CHECK(joiner.MayEnter(true));
	// Another connection has to prove it anew.
	joiner.Reset();
	CHECK(!joiner.MayEnter(true));
}

TEST("join proof: a connection's challenges are answered three times at most, a new connection's again")
{
	const auto nonce = Bytes("a nonce of the right size 32 byt");
	const auto binding = std::vector<std::uint8_t>(32, 0x11);
	JoinProof::Joiner joiner;
	for (const auto salt : { "0123456789abcde0", "0123456789abcde1", "0123456789abcde2" }) {
		CHECK(joiner.Answer("hunter2", Bytes(salt), nonce, binding).has_value());
		CHECK(!joiner.AskedTooOften());
	}
	CHECK(!joiner.Answer("hunter2", Bytes("0123456789abcde3"), nonce, binding));
	CHECK(joiner.AskedTooOften());
	CHECK(!joiner.MayEnter(false));
	joiner.Reset();
	CHECK(joiner.Answer("hunter2", Bytes("0123456789abcde3"), nonce, binding).has_value());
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

	// The host's own game: from this machine, with this run's host token (it is never asked for the password).
	void JoinHost(Fixture& a_f)
	{
		a_f.fake->SetLocal(HOST_PEER);
		REQUIRE(a_f.Join(HOST_PEER, a_f.HostHello("Host")));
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
	const auto proofAt = std::ranges::find_if(sent, [](const auto& a_packet) { return Protocol::PeekType(a_packet) == MT::kPasswordProof; });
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

TEST("join challenge: a Steam friend sends the password as before; the host's own game shows its token and is never challenged")
{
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

	// Hosted: the host's game sends no password, only the token, and is welcomed without a challenge.
	Fixture f{ Options("hunter2", true) };
	f.fake->SetLocal(HOST_PEER);
	const auto hello = f.HostHello("Host");
	CHECK(hello.password.empty());
	CHECK(hello.proof.size() == Protocol::PROOF_SIZE);
	f.fake->Connect(HOST_PEER);
	f.fake->Deliver(HOST_PEER, Protocol::Encode(hello));
	CHECK(f.fake->WaitFor(HOST_PEER, Type(MT::kWelcome)));
	CHECK(Count(f.fake->Take(HOST_PEER), MT::kChallenge) == 0u);
	// A Steam friend there still sends the password as typed.
	f.fake->SetIdentity(2, 0x57EA000000000002ull);
	auto bob = Fixture::MakeHello("Bob", 0xB0B);
	bob.password = "hunter2";
	CHECK(f.Join(2, bob));
}

TEST("join challenge: no password set, no challenge")
{
	Fixture f{ Options("", false) };
	f.fake->SetSource(2, REMOTE_A);
	CHECK(f.Join(2, RemoteHello("Bob", 0xB0B)));
}

TEST("join guard: wrong passwords from one address make it wait longer each time, other addresses do not wait")
{
	Fixture f{ Options("hunter2", false) };
	f.HoldClock();  // the waits are counted on the server's clock: moved by hand here
	PeerId peer = 2;
	const auto wrongOnce = [&] {
		JoinAnswering(f, peer, REMOTE_A, RemoteHello("Bob", 0xB0B), "wrong");
		const auto reject = Refused(f, peer);
		REQUIRE(reject);
		CHECK(reject->reason == "Wrong password");
		REQUIRE(f.fake->WaitDisconnected(peer));
		REQUIRE(f.fake->Settle());
		++peer;
	};
	// Comes again at once: refused without its password being looked at (no challenge).
	const auto refusedAtOnce = [&] {
		f.fake->SetSource(peer, REMOTE_A);
		f.fake->Connect(peer);
		f.fake->Deliver(peer, Protocol::Encode(RemoteHello("Bob", 0xB0B)));
		const auto reject = Refused(f, peer);
		REQUIRE(reject);
		CHECK(reject->reason == Protocol::REJECT_TOO_MANY);
		REQUIRE(f.fake->WaitDisconnected(peer));
		REQUIRE(f.fake->Settle());
		CHECK(Count(f.fake->Take(peer), MT::kChallenge) == 0u);
		++peer;
	};
	for (int count = 1; count < JoinGuard::MAX_WRONG; ++count) {
		wrongOnce();
		refusedAtOnce();
		f.Advance(std::chrono::duration_cast<std::chrono::milliseconds>(JoinGuard::WaitAfter(count)));
		f.Advance(61s);  // and past the minute's connects (JoinGuard::MAX_CONNECTS)
	}
	wrongOnce();  // the tenth
	f.Advance(std::chrono::duration_cast<std::chrono::milliseconds>(JoinGuard::BLOCK) - 1s);
	refusedAtOnce();  // still, nearly ten minutes on
	// Logged when the row starts and when the long waits start, not for each guess.
	CHECK(f.LoggedTimes("wrong password from") == 1u);
	CHECK(f.LoggedTimes("wrong passwords in a row from") == 1u);
	for (const auto& line : f.LogLines()) {
		CHECK(line.find("hunter2") == std::string::npos);
	}
	// Another address gets in all along.
	JoinAnswering(f, 90, REMOTE_B, RemoteHello("Carol", 0xCA), "hunter2");
	CHECK(f.fake->WaitFor(90, Type(MT::kWelcome)));
	// And the address itself, once its wait is over, with the right password.
	f.Advance(2s);
	JoinAnswering(f, 91, REMOTE_A, RemoteHello("Bob", 0xB0B), "hunter2");
	CHECK(f.fake->WaitFor(91, Type(MT::kWelcome)));
}

TEST("join guard: an answer made from no password is refused but is no guess: the right one gets in at once after many")
{
	Fixture f{ Options("hunter2", false) };
	f.HoldClock();
	// A game joining by address before its player typed the host's password, trying again on its own: refused each time
	// for the password (the menu asks for it), never for too many wrong ones.
	PeerId peer = 2;
	for (int i = 0; i < JoinGuard::MAX_WRONG + 2; ++i, ++peer) {
		JoinAnswering(f, peer, REMOTE_A, RemoteHello("Bob", 0xB0B), "");
		const auto reject = Refused(f, peer);
		REQUIRE(reject);
		CHECK(reject->reason == "Wrong password");
		REQUIRE(f.fake->WaitDisconnected(peer));
		REQUIRE(f.fake->Settle());
	}
	CHECK(f.LoggedTimes("wrong password from") == 0u);
	// The player types it: in at once, no wait.
	JoinAnswering(f, peer, REMOTE_A, RemoteHello("Bob", 0xB0B), "hunter2");
	CHECK(f.fake->WaitFor(peer, Type(MT::kWelcome)));
}

TEST("join guard: after a few wrong passwords at an address, the right one gets in once the short wait is over, and the row starts again")
{
	Fixture f{ Options("hunter2", false) };
	f.HoldClock();
	PeerId peer = 2;
	// Someone at the same address (one NAT, one tunnel) guesses wrong three times, each after its wait.
	for (int count = 1; count <= 3; ++count, ++peer) {
		JoinAnswering(f, peer, REMOTE_A, RemoteHello("Mallory", 0xBAD), "wrong");
		const auto reject = Refused(f, peer);
		REQUIRE(reject);
		CHECK(reject->reason == "Wrong password");
		REQUIRE(f.fake->WaitDisconnected(peer));
		REQUIRE(f.fake->Settle());
		f.Advance(std::chrono::duration_cast<std::chrono::milliseconds>(JoinGuard::WaitAfter(count)));
	}
	// The wait after the third is over: a player there with the right password gets in.
	JoinAnswering(f, peer, REMOTE_A, RemoteHello("Bob", 0xB0B), "hunter2");
	CHECK(f.fake->WaitFor(peer, Type(MT::kWelcome)));
	++peer;
	// The right password started the address afresh: a wrong one now waits the first wait only.
	JoinAnswering(f, peer, REMOTE_A, RemoteHello("Mallory", 0xBAD), "wrong");
	REQUIRE(Refused(f, peer));
	REQUIRE(f.fake->WaitDisconnected(peer));
	REQUIRE(f.fake->Settle());
	CHECK(f.LoggedTimes("wrong password from") == 2u);  // a second row started
	++peer;
	f.Advance(std::chrono::duration_cast<std::chrono::milliseconds>(JoinGuard::WaitAfter(1)));
	JoinAnswering(f, peer, REMOTE_A, RemoteHello("Carol", 0xCA), "hunter2");
	CHECK(f.fake->WaitFor(peer, Type(MT::kWelcome)));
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
	JoinHost(f);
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
	JoinHost(f);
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
	JoinHost(f);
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

TEST("join guard: another game on this machine, or a tunnel delivering joiners to it, proves the password and waits for the host")
{
	Fixture f{ Options("hunter2", true) };
	JoinHost(f);
	// From this machine (a tunnel's own connection, say), not the host's game: its password as typed isn't taken.
	f.fake->SetLocal(2);
	f.fake->Connect(2);
	auto hello = RemoteHello("Bob", 0xB0B);
	hello.password = "hunter2";
	f.fake->Deliver(2, Protocol::Encode(hello));
	const auto challenge = Challenged(f, 2);
	REQUIRE(challenge);
	hello.password.clear();
	hello.proof = ProofFor(*challenge, "hunter2");
	f.fake->Deliver(2, Protocol::Encode(hello));
	CHECK(f.fake->WaitFor(2, Type(MT::kJoinWait)));  // and the host is asked, as for anyone by address

	// A wrong one makes every joiner through this machine wait, as one address.
	f.fake->SetLocal(3);
	JoinAnswering(f, 3, 0, RemoteHello("Mallory", 0xBAD), "nope");
	REQUIRE(Refused(f, 3));
	f.fake->SetLocal(4);
	f.fake->Connect(4);
	f.fake->Deliver(4, Protocol::Encode(RemoteHello("Mallory", 0xBAD2)));
	const auto reject = Refused(f, 4);
	REQUIRE(reject);
	CHECK(reject->reason == Protocol::REJECT_TOO_MANY);
}

TEST("join guard: a joiner by address the host banned can't come back from that address as someone new")
{
	Fixture f{ Options("hunter2", true) };
	JoinHost(f);
	JoinAnswering(f, 2, REMOTE_A, RemoteHello("Bob", 0xB0B), "hunter2");
	const auto waiting = WaitingInfo(f, 1);
	REQUIRE(waiting);
	f.fake->Deliver(HOST_PEER, Protocol::Encode(Protocol::HostCommand{ Protocol::HostAction::kAdmit, waiting->waiting[0].id }));
	const auto welcome = f.fake->WaitFor(2, Type(MT::kWelcome));
	REQUIRE(welcome);
	f.fake->Deliver(HOST_PEER, Protocol::Encode(Protocol::HostCommand{ Protocol::HostAction::kBan, Protocol::DecodeWelcome(*welcome)->playerId }));
	REQUIRE(f.fake->WaitDisconnected(2));
	REQUIRE(f.fake->Settle());

	// Back from the same address with a new game identity: refused as banned, the host not asked.
	f.fake->SetSource(3, REMOTE_A);
	f.fake->Connect(3);
	f.fake->Deliver(3, Protocol::Encode(RemoteHello("Robert", 0xB0B2)));
	const auto reject = Refused(f, 3);
	REQUIRE(reject);
	CHECK(reject->reason == Protocol::REJECT_BANNED);
	CHECK(f.LoggedSoon("banned by address"));
	// Someone else, from another address, is asked about as usual.
	JoinAnswering(f, 4, REMOTE_B, RemoteHello("Carol", 0xCA), "hunter2");
	CHECK(f.fake->WaitFor(4, Type(MT::kJoinWait)));

	// The host lifts every ban: the address may ask again.
	f.fake->Deliver(HOST_PEER, Protocol::Encode(Protocol::HostCommand{ Protocol::HostAction::kUnban, 0 }));
	REQUIRE(f.fake->Settle());
	JoinAnswering(f, 5, REMOTE_A, RemoteHello("Robert", 0xB0B2), "hunter2");
	CHECK(f.fake->WaitFor(5, Type(MT::kJoinWait)));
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

TEST("join guard: a joiner adds at most so many new plugins to a session's table that has some")
{
	Fixture f;  // a dedicated server: the first arrival's plugins make the table
	auto    first = Fixture::MakeHello("Alice", 0xA11CE);
	first.plugins = Protocol::ComparedLoadOrder({ "Fallout4.esm" }, {});
	REQUIRE(f.Join(1, first));
	CHECK(f.LoggedSoon("the session's plugin table has 1 plugins (1 new)"));

	std::vector<std::string> full{ "Fallout4.esm" };
	for (int i = 0; i < 300; ++i) {
		full.push_back(std::format("MadeUp{}.esp", i));
	}
	auto many = Fixture::MakeHello("Mallory", 0xBAD);
	many.plugins = Protocol::ComparedLoadOrder(full, {});
	REQUIRE(f.Join(2, many));  // let in all the same: their game translates by plugin name, and skips what has no place
	CHECK(f.LoggedSoon("the session's plugin table has 65 plugins (64 new)"));
	CHECK(f.LoggedSoon("brought 64 new plugins, as many as a joiner may add"));
}
