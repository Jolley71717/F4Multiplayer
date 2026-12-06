#pragma once

#include "LinkCrypto.h"

#include <chrono>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// The encrypted link of a connection over UDP (ENet), from 0.30.0 on: what the server's transport (EnetTransport) and
// each game, bot or test that connects to it do with the packets before the server or the game sees them. No ENet in
// here: a packet in, what to do out, so the tests drive it as they like.
//
// When ENet's connection is up the client sends, reliably on channel 0 and as they are:
//   1. its handshake: type byte 0 (no message type: a server or a game before 0.30 skips it), the magic "F4LK", the
//      link's version (VERSION), the mod's version, and the client's public key for this connection;
//   2. a version hello: a hello cut after its mod version (Protocol::Hello's first fields). A server before 0.30 reads
//      that much of every hello and refuses a version not its own by naming both versions, so the player is told to
//      update rather than left waiting. A server of 0.30 or newer skips it.
// The server answers with a handshake of its own (its public key), and from then on every packet either way is sealed
// (common/LinkCrypto.h): nothing in plaintext is taken on that connection again.
//
// A server refuses, with a plaintext refusal (a Reject) the player's game shows and then the end of the connection: a
// handshake of another version, or of a mod version it can't play with (VersionCheck), and a client before 0.30, whose
// first packet is its whole hello in plaintext (the refusal names its version as the server's own check would). Before
// the server's handshake a client takes only such a refusal; nothing else in plaintext.
namespace SecureLink
{
	inline constexpr std::uint8_t  VERSION = 1;
	inline constexpr std::uint8_t  HANDSHAKE_TYPE = 0;          // the first byte of a handshake (no Protocol::MessageType)
	inline constexpr std::uint32_t MAGIC = 0x4B4C3446;          // "F4LK" as the bytes go
	inline constexpr auto          HANDSHAKE_TIMEOUT = std::chrono::seconds(5);  // a connection that hasn't done it by then is dropped
	// The only refusal that isn't a version's (VersionCheck::Refusal): what the server says to a first packet that is
	// neither a handshake nor a hello of a version it can name.
	inline constexpr std::string_view REFUSAL_NOT_CLIENT = "Not an F4Multiplayer client";

	struct Handshake
	{
		std::uint8_t          version = VERSION;
		std::string           modVersion;  // the sender's mod version, "0.30.0"
		LinkCrypto::PublicKey key{};       // read only from a handshake of VERSION

		bool operator==(const Handshake&) const = default;
	};

	[[nodiscard]] std::vector<std::uint8_t> Encode(const Handshake& a_handshake);

	// None when a_data isn't a handshake (another type byte or magic, or cut short before the mod version). A handshake
	// of another version is read up to its mod version: what comes after may be laid out otherwise.
	[[nodiscard]] std::optional<Handshake> DecodeHandshake(std::span<const std::uint8_t> a_data);

	// The version hello: Protocol::Hello's magic, number and mod version (this build's), and nothing more. Not a hello
	// any server of 0.30 or newer reads as one: a whole hello comes sealed.
	[[nodiscard]] std::vector<std::uint8_t> VersionHello();

	// The refusal (an encoded Reject) for a first packet that can't start a link: names both versions where it can.
	[[nodiscard]] std::vector<std::uint8_t> RefusalFor(std::span<const std::uint8_t> a_first);

	// Whether a refusal before the handshake is one a server sends there (a version's, or REFUSAL_NOT_CLIENT): a client
	// shows no other text that came unsealed.
	[[nodiscard]] bool IsLinkRefusal(std::span<const std::uint8_t> a_packet);

	// What both ends do with an open link.
	class Link
	{
	public:
		[[nodiscard]] bool IsOpen() const { return open; }

		// The channel binding of this connection (LinkCrypto::MakeBinding); all zero until the link is open.
		[[nodiscard]] const LinkCrypto::Binding& Binding() const { return binding; }

		// a_out becomes a_plain sealed for a_channel. False when the link isn't open (nothing is ever sent unsealed
		// after the handshake, and nothing but the link's own packets before it).
		bool Seal(std::uint8_t a_channel, std::span<const std::uint8_t> a_plain, std::vector<std::uint8_t>& a_out);

		// Packets dropped because they failed their check, since the last call (for a log line now and then).
		[[nodiscard]] std::uint64_t TakeForged() { return std::exchange(forged, 0); }

	protected:
		void OpenWith(LinkCrypto::Keys&& a_keys);
		[[nodiscard]] std::optional<std::vector<std::uint8_t>> Unseal(std::uint8_t a_channel, std::span<const std::uint8_t> a_data);

	private:
		bool                  open = false;
		LinkCrypto::Sealer    tx;
		LinkCrypto::Opener    rx;
		LinkCrypto::Binding   binding{};
		std::uint64_t         forged = 0;
	};

	// The server's side of one connection.
	class ServerLink : public Link
	{
	public:
		struct Step
		{
			std::vector<std::uint8_t>                reply;  // to send as it is, reliably on channel 0: the handshake's answer or a refusal
			std::optional<std::vector<std::uint8_t>> packet;  // for the server
			bool                                     close = false;  // refused: the connection ends once the reply is out
		};

		Step Receive(std::uint8_t a_channel, std::span<const std::uint8_t> a_data);

		// Refused, or ended by the server: nothing more of this connection is taken.
		[[nodiscard]] bool IsClosed() const { return closed; }
		void               Close() { closed = true; }

	private:
		bool closed = false;
		bool versionHelloMayCome = false;  // the client's version hello follows its handshake on channel 0
	};

	// A client's side of its connection.
	class ClientLink : public Link
	{
	public:
		// What to send, as it is and reliably on channel 0, once ENet's connection is up: the handshake and the version
		// hello. Empty when no key pair can be made (libsodium didn't start): the connection can't go on.
		[[nodiscard]] std::vector<std::vector<std::uint8_t>> Start();

		struct Step
		{
			std::optional<std::vector<std::uint8_t>> packet;  // for the game
			bool                                     opened = false;  // the server's handshake came: say hello now
		};

		Step Receive(std::uint8_t a_channel, std::span<const std::uint8_t> a_data);

	private:
		std::optional<LinkCrypto::KeyPair> mine;
	};
}
