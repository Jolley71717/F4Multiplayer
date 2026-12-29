#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

// The password challenge: the password never travels. The server sends a salt and a fresh random nonce; the joiner
// answers with HMAC-SHA256, under a key made from the password (Argon2id with that salt), of a fixed label, the nonce
// and the connection's channel binding (ServerTransport::ChannelBinding: the encrypted link's over UDP, none over
// Steam); the server compares in constant time. Tied to the binding, an answer is good on its own connection only: one
// passed on to another connection fails there. Once the answer checked out, the server proves it knows the password
// too (ServerProof, under another label), so a joiner who answered is never let into a session by someone who only
// pretends to be the host. libsodium does the hashing: nothing here is a hash or cipher of ours. Nothing here logs.
namespace JoinProof
{
	inline constexpr std::size_t NONCE_SIZE = 32;
	inline constexpr std::size_t SALT_SIZE = 16;
	inline constexpr std::size_t KEY_SIZE = 32;
	inline constexpr std::size_t PROOF_SIZE = 32;
	// Argon2id's cost (libsodium's "interactive" numbers, written out so a libsodium update can't change them: both ends
	// must make the same key). An answer seen by someone who pretends to be the server costs this much per guess of the
	// password; the server makes its key once per password, a joiner once per join (well under a second, 64 MiB).
	inline constexpr std::uint64_t OPS_LIMIT = 2;
	inline constexpr std::size_t   MEM_LIMIT = 64 * 1024 * 1024;

	using Nonce = std::array<std::uint8_t, NONCE_SIZE>;
	using Salt = std::array<std::uint8_t, SALT_SIZE>;
	using Key = std::array<std::uint8_t, KEY_SIZE>;
	using Proof = std::array<std::uint8_t, PROOF_SIZE>;

	// Random bytes from the system's generator; false when it can't be had.
	[[nodiscard]] bool Random(std::span<std::uint8_t> a_out);

	// HMAC-SHA256 (RFC 2104 / 4231).
	[[nodiscard]] std::optional<std::array<std::uint8_t, 32>> Hmac(std::span<const std::uint8_t> a_key, std::span<const std::uint8_t> a_message);

	// The key a password makes under a salt (SALT_SIZE bytes): Argon2id with OPS_LIMIT and MEM_LIMIT.
	[[nodiscard]] std::optional<Key> DeriveKey(std::string_view a_password, std::span<const std::uint8_t> a_salt);

	// The joiner's answer to a nonce on the connection a_binding names: HMAC-SHA256(a_key, "F4MP join v2" + nonce + binding).
	[[nodiscard]] std::optional<Proof> Answer(const Key& a_key, std::span<const std::uint8_t> a_nonce, std::span<const std::uint8_t> a_binding);

	// The server's proof that it knows the password too: HMAC-SHA256(a_key, "F4MP server v1" + nonce + binding).
	[[nodiscard]] std::optional<Proof> ServerProof(const Key& a_key, std::span<const std::uint8_t> a_nonce, std::span<const std::uint8_t> a_binding);

	// Whether two byte strings are the same, in a time that doesn't depend on where they differ (their sizes are not secret).
	[[nodiscard]] bool Equal(std::span<const std::uint8_t> a_a, std::span<const std::uint8_t> a_b);

	// A joiner's side of the challenge, one connection at a time: its answer, and whether the server proved the password
	// back. The key is kept while the password and the server's salt stay the same, so joining the same server again
	// doesn't make it again (Argon2id takes a moment, and the game waits for it).
	class Joiner
	{
	public:
		// A new connection: nothing answered on it yet.
		void Reset()
		{
			awaited.reset();
			proved = false;
			asked = 0;
		}

		// The answer to a challenge (the server's salt and nonce) for a_password on the connection a_binding names; none
		// when it can't be made, or this connection asked more than MOST_ASKED times. From then on the server's proof is
		// awaited.
		[[nodiscard]] std::optional<Proof> Answer(std::string_view a_password, std::span<const std::uint8_t> a_salt, std::span<const std::uint8_t> a_nonce, std::span<const std::uint8_t> a_binding);

		// The server's proof (Protocol::PasswordProof): false when it isn't the one awaited, or none is.
		bool OnServerProof(std::span<const std::uint8_t> a_proof);

		// Whether the server's welcome (or its wait for the host) may be taken: the server proved the password on this
		// connection, or never asked for one and a_typed says the player typed none for it.
		[[nodiscard]] bool MayEnter(bool a_typed) const { return proved || (asked == 0 && !a_typed); }

		// Whether the server asked for a password on this connection at all.
		[[nodiscard]] bool WasAsked() const { return asked != 0; }

		// Whether it asked more often than a server ever does (it asks once): nothing more is answered on this connection.
		[[nodiscard]] bool AskedTooOften() const { return asked > MOST_ASKED; }

		static constexpr std::uint32_t MOST_ASKED = 3;

	private:
		std::optional<Proof> awaited;
		bool                 proved = false;
		std::uint32_t        asked = 0;  // challenges on this connection
		std::optional<Key>   key;
		std::string          keyPassword;
		Salt                 keySalt{};
	};
}
