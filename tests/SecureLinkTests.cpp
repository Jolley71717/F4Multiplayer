// The encrypted link of a connection over UDP (common/SecureLink.h): the handshake, the versions on each side of it,
// and the password's challenge on a real connection to the server's UDP transport (ENet, on 127.0.0.1).

#include "ServerFixture.h"
#include "UdpClient.h"

#include "JoinProof.h"
#include "SecureLink.h"
#include "VersionCheck.h"

#include <chrono>
#include <thread>

using namespace TestServer;
using namespace std::chrono_literals;

namespace
{
	std::string Own() { return VersionCheck::Format(*VersionCheck::Parse(VersionCheck::OWN)); }

	// The refusal a packet holds, read back as VersionCheck wrote it.
	std::optional<VersionCheck::Refused> VersionRefusal(std::span<const std::uint8_t> a_packet)
	{
		const auto reject = Protocol::DecodeReject(a_packet);
		return reject ? VersionCheck::ReadRefusal(reject->reason) : std::nullopt;
	}

	std::string Reason(std::span<const std::uint8_t> a_packet)
	{
		const auto reject = Protocol::DecodeReject(a_packet);
		return reject ? reject->reason : std::string{ "(not a refusal)" };
	}

	// A client and a server link, the handshake done (and the version hello skipped).
	struct OpenLinks
	{
		SecureLink::ClientLink client;
		SecureLink::ServerLink server;

		OpenLinks()
		{
			const auto start = client.Start();
			REQUIRE(start.size() == 2u);
			const auto answer = server.Receive(0, start[0]);
			REQUIRE(!answer.close);
			REQUIRE(!answer.packet);
			REQUIRE(!answer.reply.empty());
			const auto skipped = server.Receive(0, start[1]);
			REQUIRE(!skipped.packet);
			REQUIRE(!skipped.close);
			REQUIRE(server.TakeForged() == 0u);
			const auto opened = client.Receive(0, answer.reply);
			REQUIRE(opened.opened);
			REQUIRE(!opened.packet);
		}
	};

	std::vector<std::uint8_t> Seal(SecureLink::Link& a_link, std::uint8_t a_channel, const std::vector<std::uint8_t>& a_plain)
	{
		std::vector<std::uint8_t> out;
		REQUIRE(a_link.Seal(a_channel, a_plain, out));
		return out;
	}
}

TEST("secure link: a client and a server open the link, and packets pass sealed both ways")
{
	OpenLinks links;
	CHECK(links.client.IsOpen());
	CHECK(links.server.IsOpen());
	CHECK(links.client.Binding() == links.server.Binding());
	CHECK(links.client.Binding() != LinkCrypto::Binding{});

	const auto hello = Protocol::Encode(Fixture::MakeHello("Alice", 0xA11CE));
	const auto up = links.server.Receive(0, Seal(links.client, 0, hello));
	REQUIRE(up.packet);
	CHECK(*up.packet == hello);
	CHECK(up.reply.empty());
	const auto state = std::vector<std::uint8_t>{ 2, 3, 4 };
	const auto down = links.client.Receive(1, Seal(links.server, 1, state));
	REQUIRE(down.packet);
	CHECK(*down.packet == state);
	CHECK(links.client.TakeForged() == 0u);
	CHECK(links.server.TakeForged() == 0u);

	// Another connection has another binding.
	OpenLinks other;
	CHECK(other.client.Binding() != links.client.Binding());
}

TEST("secure link: nothing in plaintext is taken after the handshake, either way")
{
	OpenLinks  links;
	const auto hello = Protocol::Encode(Fixture::MakeHello("Mallory"));
	CHECK(!links.server.Receive(0, hello).packet);
	CHECK(!links.server.Receive(0, SecureLink::VersionHello()).packet);  // the version hello is skipped once, right after the handshake only
	CHECK(links.server.TakeForged() == 2u);
	const auto reject = Protocol::Encode(Protocol::Reject{ "Wrong password" });
	CHECK(!links.client.Receive(0, reject).packet);
	const auto refusal = Protocol::Encode(Protocol::Reject{ VersionCheck::Refusal(false, "9.0.0", Own()) });
	CHECK(!links.client.Receive(0, refusal).packet);  // not even a version's refusal, once the link is open
	CHECK(links.client.TakeForged() == 2u);
	// A packet the client sealed, sent again, is taken once.
	const auto sealed = Seal(links.client, 0, hello);
	CHECK(links.server.Receive(0, sealed).packet);
	CHECK(!links.server.Receive(0, sealed).packet);
	CHECK(links.server.TakeForged() == 1u);
}

TEST("secure link: a copy before 0.36 says its whole hello in plaintext and is refused by its version")
{
	{
		SecureLink::ServerLink server;
		auto                   hello = Fixture::MakeHello("Bob");
		hello.modVersion = "0.34.0";
		const auto step = server.Receive(0, Protocol::Encode(hello));
		CHECK(step.close);
		CHECK(!step.packet);
		CHECK(server.IsClosed());
		const auto refused = VersionRefusal(step.reply);
		REQUIRE(refused);
		CHECK(!refused->hostOlder);  // the joiner updates
		CHECK(refused->host == Own());
		CHECK(refused->you == "0.34.0");
		CHECK(!server.Receive(0, Protocol::Encode(hello)).packet);  // nothing more of it is taken
	}
	{
		// A copy at 0.23 or older: its protocol number names its version.
		SecureLink::ServerLink server;
		auto                   hello = Fixture::MakeHello("Bob");
		hello.number = 86;
		const auto refused = VersionRefusal(server.Receive(0, Protocol::Encode(hello)).reply);
		REQUIRE(refused);
		CHECK(refused->you == "0.23");
	}
	{
		// A build of this very version from before the link: an older one, to the player.
		SecureLink::ServerLink server;
		const auto             step = server.Receive(0, Protocol::Encode(Fixture::MakeHello("Bob")));
		CHECK(step.close);
		const auto refused = VersionRefusal(step.reply);
		REQUIRE(refused);
		CHECK(refused->you == "an older version");
	}
	{
		// Not a hello or a handshake: the connection just ends.
		SecureLink::ServerLink server;
		const auto             step = server.Receive(0, std::vector<std::uint8_t>{ 0xEE, 1, 2, 3 });
		CHECK(step.close);
		CHECK(step.reply.empty());
		SecureLink::ServerLink state;
		CHECK(state.Receive(1, SecureLink::VersionHello()).close);  // and nothing goes first on the state channel
	}
}

TEST("secure link: a handshake of another link version or another minor is refused by version, the connection ended")
{
	{
		SecureLink::ServerLink server;
		const auto             step = server.Receive(0, SecureLink::Encode(SecureLink::Handshake{ SecureLink::VERSION, "0.28.1", {} }));
		CHECK(step.close);
		const auto refused = VersionRefusal(step.reply);
		REQUIRE(refused);
		CHECK(!refused->hostOlder);
		CHECK(refused->you == "0.28.1");
	}
	{
		// A later version, whose handshake may be laid out otherwise after its mod version.
		SecureLink::ServerLink server;
		auto                   later = SecureLink::Encode(SecureLink::Handshake{ static_cast<std::uint8_t>(SecureLink::VERSION + 1), "9.1.0", {} });
		later.push_back(0x77);  // more than this version's handshake holds
		const auto decoded = SecureLink::DecodeHandshake(later);
		REQUIRE(decoded);
		CHECK(decoded->modVersion == "9.1.0");
		const auto step = server.Receive(0, later);
		CHECK(step.close);
		const auto refused = VersionRefusal(step.reply);
		REQUIRE(refused);
		CHECK(refused->hostOlder);  // the host updates
		CHECK(refused->you == "9.1.0");
	}
	{
		// The same minor but another link version: no build makes that.
		SecureLink::ServerLink server;
		const auto             step = server.Receive(0, SecureLink::Encode(SecureLink::Handshake{ static_cast<std::uint8_t>(SecureLink::VERSION + 1), std::string{ VersionCheck::OWN }, {} }));
		CHECK(step.close);
		CHECK(Reason(step.reply) == SecureLink::REFUSAL_NOT_CLIENT);
	}
	{
		// A key that is no key (all zeros): the exchange fails, and the connection ends.
		SecureLink::ServerLink server;
		const auto             step = server.Receive(0, SecureLink::Encode(SecureLink::Handshake{ SecureLink::VERSION, std::string{ VersionCheck::OWN }, {} }));
		CHECK(step.close);
		CHECK(!server.IsOpen());
	}
}

TEST("secure link: a new client tells a server before 0.36 its version, and shows only a refusal from it")
{
	SecureLink::ClientLink client;
	const auto             start = client.Start();
	REQUIRE(start.size() == 2u);
	// The handshake's first byte is no message type: an older server's dispatch passes it by.
	CHECK(start[0][0] == SecureLink::HANDSHAKE_TYPE);
	// The version hello is a hello as far as its version, which every server since 0.24.0 reads first.
	Protocol::Reader r{ start[1] };
	CHECK(r.U8() == static_cast<std::uint8_t>(MT::kHello));
	CHECK(r.U32() == Protocol::MAGIC);
	CHECK(r.U16() == Protocol::HELLO_NUMBER);
	CHECK(r.Str(VersionCheck::MAX_LENGTH) == VersionCheck::OWN);
	CHECK(r.AtEnd());
	CHECK(!Protocol::DecodeHello(start[1]));  // and no more: a server of this version reads no hello from it

	// Before the handshake, a refusal of the version is shown as it came; nothing else unsealed is.
	const auto refusal = Protocol::Encode(Protocol::Reject{ VersionCheck::Refusal(true, "0.35.3", Own()) });
	const auto shown = client.Receive(0, refusal);
	REQUIRE(shown.packet);
	CHECK(*shown.packet == refusal);
	CHECK(!shown.opened);
	CHECK(client.Receive(0, Protocol::Encode(Protocol::Reject{ std::string{ SecureLink::REFUSAL_NOT_CLIENT } })).packet);
	CHECK(!client.Receive(0, Protocol::Encode(Protocol::Reject{ "Visit some web page to fix your game" })).packet);
	CHECK(!client.Receive(0, Protocol::Encode(Protocol::Reject{ "Wrong password" })).packet);
	CHECK(!client.Receive(1, refusal).packet);  // only on the reliable channel
	CHECK(!client.Receive(0, Protocol::Encode(Fixture::MakeHello("Mallory"))).packet);
	CHECK(!client.IsOpen());
}

namespace
{
	// A server of 0.35 or older, as far as a joiner's first packets go: it passes by what isn't a hello, reads a hello up to
	// its version, and refuses a version not its own by naming both, in plaintext.
	class OldServer
	{
	public:
		explicit OldServer(std::string a_version) :
			version(std::move(a_version))
		{
			initialized = Net::Initialize();
			for (int attempt = 0; initialized && !host && attempt < 50; ++attempt) {
				ENetAddress address{};
				enet_address_set_host_ip(&address, "127.0.0.1");
				address.port = static_cast<std::uint16_t>(40000 + std::random_device{}() % 20000);
				host = enet_host_create(&address, 4, Protocol::CHANNEL_COUNT, 0, 0);
				port = address.port;
			}
		}

		~OldServer()
		{
			if (host) {
				enet_host_destroy(host);
			}
			if (initialized) {
				Net::Shutdown();
			}
		}

		OldServer(const OldServer&) = delete;
		OldServer& operator=(const OldServer&) = delete;

		void Service()
		{
			ENetEvent event;
			while (host && enet_host_service(host, &event, 0) > 0) {
				if (event.type != ENET_EVENT_TYPE_RECEIVE) {
					continue;
				}
				const std::span<const std::uint8_t> data{ event.packet->data, event.packet->dataLength };
				if (Protocol::PeekType(data) == MT::kHello) {
					Protocol::Reader r{ data };
					r.U8();
					const bool ours = r.U32() == Protocol::MAGIC && r.U16() == Protocol::HELLO_NUMBER;
					const auto theirs = r.Str(VersionCheck::MAX_LENGTH);
					if (ours && r.Ok()) {
						const auto verdict = VersionCheck::Compare(version, theirs);
						hellos.push_back(theirs);
						Net::SendRaw(event.peer, Protocol::CHANNEL_RELIABLE, Protocol::Encode(Protocol::Reject{ VersionCheck::Refusal(verdict == VersionCheck::Verdict::kHostOlder, version, theirs) }), true);
						enet_peer_disconnect_later(event.peer, 0);
					}
				} else {
					++passedBy;
				}
				enet_packet_destroy(event.packet);
			}
		}

		std::uint16_t            port = 0;
		std::vector<std::string> hellos;
		int                      passedBy = 0;

	private:
		std::string version;
		bool        initialized = false;
		ENetHost*   host = nullptr;
	};
}

TEST("secure link over UDP: a new joiner of an older server is told the host should update")
{
	OldServer old{ "0.1.0" };
	REQUIRE(old.port != 0);
	UdpClient                                joiner{ "127.0.0.1", old.port };
	std::optional<std::vector<std::uint8_t>> refusal;
	const auto                               until = std::chrono::steady_clock::now() + 30s;
	while (!refusal && std::chrono::steady_clock::now() < until) {
		old.Service();
		refusal = joiner.WaitFor(Type(MT::kReject), 10ms);
	}
	REQUIRE(refusal);
	const auto refused = VersionRefusal(*refusal);
	REQUIRE(refused);
	CHECK(refused->hostOlder);
	CHECK(refused->host == "0.1.0");
	CHECK(refused->you == Own());
	CHECK(old.passedBy == 1);  // the handshake
	REQUIRE(old.hellos.size() == 1u);
	CHECK(old.hellos[0] == VersionCheck::OWN);
	CHECK(!joiner.Link().IsOpen());
}

TEST("secure link over UDP: a copy before 0.36 is told to update, by version, and dropped")
{
	Fixture f;
	UdpClient old{ "127.0.0.1", f.udpPort, UdpClient::Kind::kPlain };
	REQUIRE(old.Connect());
	auto hello = Fixture::MakeHello("Old");
	hello.modVersion = "0.35.1";
	if (VersionCheck::Compare(VersionCheck::OWN, hello.modVersion) == VersionCheck::Verdict::kJoins) {
		hello.modVersion = "0.34.0";  // before this branch's version is raised to 0.36.0 by its release
	}
	old.Send(Protocol::Encode(hello));
	const auto packet = old.WaitFor(Type(MT::kReject));
	REQUIRE(packet);
	const auto refused = VersionRefusal(*packet);
	REQUIRE(refused);
	CHECK(!refused->hostOlder);
	CHECK(refused->you == hello.modVersion);
	CHECK(old.Wait(false));
	CHECK(!f.Logged("joined"));
}

TEST("secure link over UDP: a joiner proves the password on its own connection, and the server proves it back")
{
	Server::Options options;
	options.password = "hunter2";
	Fixture f{ options };
	UdpClient alice{ "127.0.0.1", f.udpPort };
	REQUIRE(alice.Connect());
	auto hello = Fixture::MakeHello("Alice", 0xA11CE);
	alice.Send(Protocol::Encode(hello));
	const auto packet = alice.WaitFor(Type(MT::kChallenge));
	REQUIRE(packet);
	const auto challenge = Protocol::DecodeChallenge(*packet);
	REQUIRE(challenge);
	const auto& binding = alice.Link().Binding();
	JoinProof::Joiner joiner;
	const auto answer = joiner.Answer("hunter2", challenge->salt, challenge->nonce, binding);
	REQUIRE(answer);
	hello.proof.assign(answer->begin(), answer->end());
	alice.Send(Protocol::Encode(hello));
	const auto proof = alice.WaitFor(Type(MT::kPasswordProof));
	REQUIRE(proof);
	CHECK(joiner.OnServerProof(Protocol::DecodePasswordProof(*proof)->proof));
	CHECK(joiner.MayEnter(true));
	CHECK(alice.WaitFor(Type(MT::kWelcome)));
	alice.Leave();
	for (const auto& line : f.LogLines()) {
		CHECK(line.find("hunter2") == std::string::npos);
	}
}

TEST("secure link over UDP: an answer made on another connection is refused")
{
	Server::Options options;
	options.password = "hunter2";
	Fixture f{ options };
	// The joiner's own connection (A), and one someone in the middle made to the server in the joiner's name (B): the
	// server's challenge to B is answered by the joiner on A, and carried over to B.
	UdpClient joiner{ "127.0.0.1", f.udpPort };
	UdpClient middle{ "127.0.0.1", f.udpPort };
	REQUIRE(joiner.Connect());
	REQUIRE(middle.Connect());
	CHECK(joiner.Link().Binding() != middle.Link().Binding());
	auto hello = Fixture::MakeHello("Bob", 0xB0B);
	middle.Send(Protocol::Encode(hello));
	const auto packet = middle.WaitFor(Type(MT::kChallenge));
	REQUIRE(packet);
	const auto challenge = Protocol::DecodeChallenge(*packet);
	REQUIRE(challenge);
	const auto key = JoinProof::DeriveKey("hunter2", challenge->salt);
	REQUIRE(key);
	const auto relayed = JoinProof::Answer(*key, challenge->nonce, joiner.Link().Binding());
	REQUIRE(relayed);
	hello.proof.assign(relayed->begin(), relayed->end());
	middle.Send(Protocol::Encode(hello));
	const auto refusal = middle.WaitFor(Type(MT::kReject));
	REQUIRE(refusal);
	CHECK(Reason(*refusal) == "Wrong password");
	CHECK(!middle.WaitFor(Type(MT::kPasswordProof), 200ms));
	CHECK(!middle.WaitFor(Type(MT::kWelcome), 200ms));
}

TEST("secure link over UDP: a changed or replayed packet is dropped and counted, and the connection goes on")
{
	Fixture   f;
	UdpClient alice{ "127.0.0.1", f.udpPort };
	REQUIRE(alice.Connect());
	REQUIRE(f.server.Running());
	// Something no server reads (an unknown type), sealed: once as it is, once again, once with a bit changed.
	std::vector<std::uint8_t> sealed;
	REQUIRE(alice.Link().Seal(Protocol::CHANNEL_RELIABLE, std::vector<std::uint8_t>{ 0xEE, 1, 2, 3 }, sealed));
	alice.SendRaw(Protocol::CHANNEL_RELIABLE, sealed);
	alice.SendRaw(Protocol::CHANNEL_RELIABLE, sealed);
	auto changed = sealed;
	REQUIRE(alice.Link().Seal(Protocol::CHANNEL_RELIABLE, std::vector<std::uint8_t>{ 0xEE, 4, 5, 6 }, changed));
	changed[LinkCrypto::COUNTER_SIZE + 1] ^= 0x01;
	alice.SendRaw(Protocol::CHANNEL_RELIABLE, changed);
	CHECK(f.LoggedSoon("failed the connection's check"));
	// The connection is still there: a hello gets the welcome.
	alice.Send(Protocol::Encode(Fixture::MakeHello("Alice", 0xA11CE)));
	CHECK(alice.WaitFor(Type(MT::kWelcome)));
	CHECK(!alice.Gone());
}

TEST("secure link over UDP: a connection that never opens its link is dropped")
{
	Fixture   f;
	UdpClient silent{ "127.0.0.1", f.udpPort, UdpClient::Kind::kPlain };
	REQUIRE(silent.Connect());
	CHECK(silent.Wait(false, 30s));
}
