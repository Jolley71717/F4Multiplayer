// The encryption of connections over UDP (common/LinkCrypto.h): the key exchange, the sealed packets, the replay window.

#include "Test.h"

#include "LinkCrypto.h"

#include <algorithm>
#include <chrono>
#include <iostream>
#include <string_view>
#include <vector>

namespace
{
	using namespace LinkCrypto;

	std::vector<std::uint8_t> Bytes(std::string_view a_text) { return { a_text.begin(), a_text.end() }; }

	// Both ends of one connection, after the handshake.
	struct Pair
	{
		KeyPair client;
		KeyPair server;
		Keys    clientKeys;
		Keys    serverKeys;

		Pair()
		{
			auto c = NewKeyPair();
			auto s = NewKeyPair();
			REQUIRE(c);
			REQUIRE(s);
			client = std::move(*c);
			server = std::move(*s);
			auto ck = ClientKeys(client, server.publicKey);
			auto sk = ServerKeys(server, client.publicKey);
			REQUIRE(ck);
			REQUIRE(sk);
			clientKeys = std::move(*ck);
			serverKeys = std::move(*sk);
		}
	};

	std::vector<std::uint8_t> Sealed(Sealer& a_sealer, std::uint8_t a_channel, std::span<const std::uint8_t> a_plain)
	{
		std::vector<std::uint8_t> out;
		REQUIRE(a_sealer.Seal(a_channel, a_plain, out));
		return out;
	}

	bool Opens(Opener& a_opener, std::uint8_t a_channel, std::span<const std::uint8_t> a_sealed, std::vector<std::uint8_t>* a_plain = nullptr)
	{
		std::vector<std::uint8_t> out;
		const bool                ok = a_opener.Open(a_channel, a_sealed, out);
		if (ok && a_plain) {
			*a_plain = out;
		}
		return ok;
	}
}

TEST("link crypto: both ends make the same keys, crossed, and the same binding; another connection makes others")
{
	REQUIRE(Ready());
	Pair one;
	CHECK(one.clientKeys.tx == one.serverKeys.rx);
	CHECK(one.clientKeys.rx == one.serverKeys.tx);
	CHECK(one.clientKeys.tx != one.clientKeys.rx);  // each direction its own key
	CHECK(one.clientKeys.binding == one.serverKeys.binding);
	CHECK(one.clientKeys.binding == MakeBinding(one.client.publicKey, one.server.publicKey));
	CHECK(one.clientKeys.binding != MakeBinding(one.server.publicKey, one.client.publicKey));  // the roles count

	Pair two;
	CHECK(two.client.publicKey != one.client.publicKey);
	CHECK(two.clientKeys.tx != one.clientKeys.tx);
	CHECK(two.clientKeys.rx != one.clientKeys.rx);
	CHECK(two.clientKeys.binding != one.clientKeys.binding);
}

TEST("link crypto: someone between the two ends with a key of their own gets other keys than either end")
{
	Pair       real;
	const auto mallory = NewKeyPair();
	REQUIRE(mallory);
	// The client's key exchanged with Mallory's instead of the server's: the binding differs from the server's, so an
	// answer the client makes on its connection to Mallory fails on Mallory's connection to the server.
	const auto toMallory = ClientKeys(real.client, mallory->publicKey);
	REQUIRE(toMallory);
	CHECK(toMallory->binding != real.serverKeys.binding);
	CHECK(toMallory->tx != real.serverKeys.rx);
	// A public key of all zeros is no key: crypto_kx refuses it.
	CHECK(!ClientKeys(real.client, PublicKey{}));
	CHECK(!ServerKeys(real.server, PublicKey{}));
}

TEST("link crypto: a sealed packet opens on its channel at the other end, and nothing of it is readable")
{
	Pair       p;
	Sealer     out{ p.clientKeys.tx };
	Opener     in{ p.serverKeys.rx };
	const auto plain = Bytes("F4MP hello from the joiner, a message as long as a short one");
	const auto sealed = Sealed(out, 0, plain);
	CHECK(sealed.size() == plain.size() + OVERHEAD);
	CHECK(std::ranges::search(sealed, Bytes("hello")).empty());
	std::vector<std::uint8_t> opened;
	CHECK(Opens(in, 0, sealed, &opened));
	CHECK(opened == plain);
	// An empty packet too.
	const auto empty = Sealed(out, 1, {});
	CHECK(empty.size() == OVERHEAD);
	CHECK(Opens(in, 1, empty, &opened));
	CHECK(opened.empty());
	// Its own direction's opener (the client reading what it sent) can't.
	Opener self{ p.clientKeys.rx };
	CHECK(!Opens(self, 0, Sealed(out, 0, plain)));
	// No channel beyond the link's.
	std::vector<std::uint8_t> none;
	CHECK(!out.Seal(CHANNELS, plain, none));
	CHECK(!in.Open(CHANNELS, Sealed(out, 0, plain), none));
}

TEST("link crypto: a packet with any bit changed (counter, ciphertext or tag), or moved to the other channel, is refused")
{
	Pair       p;
	Sealer     out{ p.clientKeys.tx };
	Opener     in{ p.serverKeys.rx };
	const auto sealed = Sealed(out, 0, Bytes("a reliable message"));
	std::size_t refused = 0;
	for (std::size_t bit = 0; bit < sealed.size() * 8; ++bit) {
		auto changed = sealed;
		changed[bit / 8] ^= static_cast<std::uint8_t>(1u << (bit % 8));
		refused += !Opens(in, 0, changed);
	}
	CHECK(refused == sealed.size() * 8);
	CHECK(!Opens(in, 1, sealed));  // the channel is in what the tag covers
	// Cut short, or nothing but a counter.
	CHECK(!Opens(in, 0, std::span{ sealed }.first(sealed.size() - 1)));
	CHECK(!Opens(in, 0, std::span{ sealed }.first(COUNTER_SIZE)));
	// None of that cost the real packet its place: it still opens, once.
	CHECK(Opens(in, 0, sealed));
	CHECK(!Opens(in, 0, sealed));
}

TEST("link crypto: a replayed packet is refused; reordered ones within the window are taken, older ones not")
{
	Pair   p;
	Sealer out{ p.clientKeys.tx };
	Opener in{ p.serverKeys.rx };
	std::vector<std::vector<std::uint8_t>> sent;
	for (int i = 0; i < 4; ++i) {
		sent.push_back(Sealed(out, 1, Bytes("state")));
	}
	CHECK(Opens(in, 1, sent[0]));
	CHECK(!Opens(in, 1, sent[0]));  // the same again
	CHECK(Opens(in, 1, sent[3]));
	CHECK(Opens(in, 1, sent[1]));  // late, but within the window
	CHECK(Opens(in, 1, sent[2]));
	CHECK(!Opens(in, 1, sent[2]));
	CHECK(!Opens(in, 1, sent[1]));

	// Far behind: WINDOW packets later, the first of them is older than the window and refused, the newest ones are not.
	std::vector<std::vector<std::uint8_t>> many;
	for (std::uint64_t i = 0; i < WINDOW + 10; ++i) {
		many.push_back(Sealed(out, 1, Bytes("s")));
	}
	CHECK(Opens(in, 1, many.back()));
	CHECK(!Opens(in, 1, many[5]));                  // WINDOW + 4 behind
	CHECK(Opens(in, 1, many[many.size() - WINDOW + 1]));  // WINDOW - 2 behind: still known
	CHECK(Opens(in, 1, many[many.size() - 2]));
}

TEST("link crypto: each channel has its own window: a reliable packet held back behind thousands of states is taken")
{
	// ENet resends a lost reliable packet while the state channel goes on: it can arrive far behind the newest state.
	// Each channel's window is its own, and channel 0's packets come in order, so it is never too old.
	Pair       p;
	Sealer     out{ p.serverKeys.tx };
	Opener     in{ p.clientKeys.rx };
	const auto reliable = Sealed(out, 0, Bytes("a world state"));
	std::vector<std::uint8_t> state;
	for (int i = 0; i < 5000; ++i) {
		state = Sealed(out, 1, Bytes("npc states"));
	}
	CHECK(Opens(in, 1, state));
	CHECK(Opens(in, 0, reliable));
	CHECK(!Opens(in, 0, reliable));
}

TEST("link crypto: the replay window's edges")
{
	ReplayWindow window;
	CHECK(window.Fresh(0));
	CHECK(window.Fresh(~std::uint64_t{ 0 }));
	window.Take(10);
	CHECK(!window.Fresh(10));
	CHECK(window.Fresh(9));
	CHECK(window.Fresh(11));
	window.Take(10 + WINDOW);  // the old top just leaves the window
	CHECK(!window.Fresh(10));
	CHECK(window.Fresh(11));
	CHECK(!window.Fresh(10 + WINDOW));
	window.Take(5 * WINDOW);  // a jump past the window forgets everything below
	CHECK(window.Fresh(5 * WINDOW - 1));
	CHECK(!window.Fresh(4 * WINDOW));
	CHECK(!window.Fresh(5 * WINDOW));
	window.Take(5 * WINDOW + 1);  // one more: what was fresh just below stays fresh
	CHECK(window.Fresh(5 * WINDOW - 1));
}

TEST("link crypto: sealing and opening 100,000 small packets is quick")
{
	Pair                      p;
	Sealer                    out{ p.clientKeys.tx };
	Opener                    in{ p.serverKeys.rx };
	std::vector<std::uint8_t> plain(64, 0x42);
	std::vector<std::uint8_t> sealed;
	std::vector<std::uint8_t> opened;
	constexpr int             PACKETS = 100000;
	int                       ok = 0;
	const auto                start = std::chrono::steady_clock::now();
	for (int i = 0; i < PACKETS; ++i) {
		plain[0] = static_cast<std::uint8_t>(i);
		ok += out.Seal(1, plain, sealed) && in.Open(1, sealed, opened) && opened[0] == plain[0];
	}
	const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start);
	std::cout << "link crypto: " << PACKETS << " packets of " << plain.size() << " bytes sealed and opened in " << took.count() << " ms\n";
	CHECK(ok == PACKETS);
	// About a tenth of a second on a desktop; the bound is for a slow, busy CI machine, not a measure.
	CHECK(took < std::chrono::seconds(20));
}
