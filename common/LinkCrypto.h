#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

// The encryption of a connection over UDP (ENet): the joins by address and the dedicated server. Steam's connections
// are encrypted by Steam and don't use it. Everything here is libsodium's; nothing is a cipher or hash of ours, and
// nothing here knows ENet or logs (common/SecureLink.h puts it on a connection).
//
// A link starts with a key exchange: each side makes a new X25519 key pair for the connection and sends its public key
// (crypto_kx); both get one key for each direction from it, and a channel binding that names this connection (the
// password's answer is tied to it, common/JoinProof.h). After that every packet is sealed with XChaCha20-Poly1305:
//
//   counter (8 bytes, little-endian, in clear) | ciphertext | tag (16 bytes)
//
// The counter counts the sender's packets on the link (both channels), from 0; the nonce is the counter, zero-padded to
// 24 bytes; the ENet channel the packet goes on is the associated data, so a packet can't be moved to the other
// channel. A receiver takes each counter once: a window per channel remembers the last WINDOW counters, anything older
// is refused, and so is anything that fails the tag.
namespace LinkCrypto
{
	inline constexpr std::size_t   PUBLIC_KEY_SIZE = 32;
	inline constexpr std::size_t   SECRET_KEY_SIZE = 32;
	inline constexpr std::size_t   KEY_SIZE = 32;
	inline constexpr std::size_t   BINDING_SIZE = 32;
	inline constexpr std::size_t   COUNTER_SIZE = 8;
	inline constexpr std::size_t   TAG_SIZE = 16;
	inline constexpr std::size_t   OVERHEAD = COUNTER_SIZE + TAG_SIZE;  // a sealed packet's size beyond its plaintext's
	inline constexpr std::uint64_t WINDOW = 2048;                       // counters remembered per channel (a multiple of 64)
	inline constexpr std::uint8_t  CHANNELS = 2;                        // ENet channels a link carries (Protocol::CHANNEL_COUNT)

	using PublicKey = std::array<std::uint8_t, PUBLIC_KEY_SIZE>;
	using Key = std::array<std::uint8_t, KEY_SIZE>;
	using Binding = std::array<std::uint8_t, BINDING_SIZE>;

	// Starts libsodium (once; any thread). False when it can't: nothing here works then.
	[[nodiscard]] bool Ready();

	// A key pair for one connection. Its secret is wiped when it goes.
	struct KeyPair
	{
		PublicKey                                     publicKey{};
		std::array<std::uint8_t, SECRET_KEY_SIZE>     secretKey{};

		KeyPair() = default;
		KeyPair(const KeyPair&) = delete;
		KeyPair& operator=(const KeyPair&) = delete;
		KeyPair(KeyPair&&) noexcept;
		KeyPair& operator=(KeyPair&&) noexcept;
		~KeyPair();
	};

	// A new key pair; none when libsodium can't start.
	[[nodiscard]] std::optional<KeyPair> NewKeyPair();

	// What one side of a link holds after the exchange: the key it reads with, the key it writes with, and the binding.
	struct Keys
	{
		Key     rx{};
		Key     tx{};
		Binding binding{};

		Keys() = default;
		Keys(const Keys&) = delete;
		Keys& operator=(const Keys&) = delete;
		Keys(Keys&&) noexcept;
		Keys& operator=(Keys&&) noexcept;
		~Keys();
	};

	// The channel binding: BLAKE2b-256 of "F4MP link v1", the client's public key and the server's. Both sides make the
	// same one; another connection (other keys) makes another.
	[[nodiscard]] Binding MakeBinding(const PublicKey& a_client, const PublicKey& a_server);

	// The client's and the server's keys. None when the other side's public key is not one (crypto_kx refuses it).
	[[nodiscard]] std::optional<Keys> ClientKeys(const KeyPair& a_client, const PublicKey& a_server);
	[[nodiscard]] std::optional<Keys> ServerKeys(const KeyPair& a_server, const PublicKey& a_client);

	// Which counters of one channel were taken: the highest, and the WINDOW below it.
	class ReplayWindow
	{
	public:
		// Not taken yet, and not older than the window.
		[[nodiscard]] bool Fresh(std::uint64_t a_counter) const;
		// Takes a_counter (after its packet checked out).
		void Take(std::uint64_t a_counter);

	private:
		bool                                        any = false;
		std::uint64_t                               top = 0;
		std::array<std::uint64_t, WINDOW / 64>      bits{};
	};

	// One direction of a link, as its sender: seals packets under the direction's key with the next counter.
	class Sealer
	{
	public:
		Sealer() = default;
		explicit Sealer(const Key& a_key) :
			key(a_key) {}
		~Sealer();
		Sealer(const Sealer&) = delete;
		Sealer& operator=(const Sealer&) = delete;
		Sealer(Sealer&&) noexcept = default;
		Sealer& operator=(Sealer&&) noexcept = default;

		// a_out becomes the sealed packet (its old contents go). False only when a_channel is not a link's.
		bool Seal(std::uint8_t a_channel, std::span<const std::uint8_t> a_plain, std::vector<std::uint8_t>& a_out);

		[[nodiscard]] std::uint64_t Next() const { return next; }

	private:
		Key           key{};
		std::uint64_t next = 0;
	};

	// One direction of a link, as its receiver.
	class Opener
	{
	public:
		Opener() = default;
		explicit Opener(const Key& a_key) :
			key(a_key) {}
		~Opener();
		Opener(const Opener&) = delete;
		Opener& operator=(const Opener&) = delete;
		Opener(Opener&&) noexcept = default;
		Opener& operator=(Opener&&) noexcept = default;

		// a_out becomes the packet's plaintext. False (a_out's contents unspecified) when the packet is too short, its
		// counter was taken or is older than the window, its tag doesn't check out (anything in it changed, or it was
		// sealed for the other channel or under another key), or a_channel is not a link's.
		bool Open(std::uint8_t a_channel, std::span<const std::uint8_t> a_sealed, std::vector<std::uint8_t>& a_out);

	private:
		Key                                  key{};
		std::array<ReplayWindow, CHANNELS>   windows{};
	};
}
