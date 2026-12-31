#include "JoinProof.h"

#include "LinkCrypto.h"

#include <sodium.h>

#include <algorithm>
#include <string>

static_assert(JoinProof::SALT_SIZE == crypto_pwhash_SALTBYTES);
static_assert(JoinProof::KEY_SIZE >= crypto_pwhash_BYTES_MIN);
static_assert(JoinProof::OPS_LIMIT >= crypto_pwhash_OPSLIMIT_MIN && JoinProof::MEM_LIMIT >= crypto_pwhash_MEMLIMIT_MIN);

namespace JoinProof
{
	namespace
	{
		// HMAC-SHA256 of a label and then each part, as one message.
		std::optional<Proof> Mac(const Key& a_key, std::string_view a_label, std::span<const std::uint8_t> a_nonce, std::span<const std::uint8_t> a_binding)
		{
			if (!LinkCrypto::Ready()) {
				return std::nullopt;
			}
			crypto_auth_hmacsha256_state state;
			Proof                        out{};
			crypto_auth_hmacsha256_init(&state, a_key.data(), a_key.size());
			crypto_auth_hmacsha256_update(&state, reinterpret_cast<const unsigned char*>(a_label.data()), a_label.size());
			crypto_auth_hmacsha256_update(&state, a_nonce.data(), a_nonce.size());
			crypto_auth_hmacsha256_update(&state, a_binding.data(), a_binding.size());
			crypto_auth_hmacsha256_final(&state, out.data());
			sodium_memzero(&state, sizeof(state));
			return out;
		}
	}

	bool Random(std::span<std::uint8_t> a_out)
	{
		if (!LinkCrypto::Ready()) {
			return false;
		}
		randombytes_buf(a_out.data(), a_out.size());
		return true;
	}

	std::optional<std::array<std::uint8_t, 32>> Hmac(std::span<const std::uint8_t> a_key, std::span<const std::uint8_t> a_message)
	{
		if (!LinkCrypto::Ready()) {
			return std::nullopt;
		}
		crypto_auth_hmacsha256_state state;
		std::array<std::uint8_t, 32> out{};
		crypto_auth_hmacsha256_init(&state, a_key.data(), a_key.size());
		crypto_auth_hmacsha256_update(&state, a_message.data(), a_message.size());
		crypto_auth_hmacsha256_final(&state, out.data());
		sodium_memzero(&state, sizeof(state));
		return out;
	}

	std::optional<Key> DeriveKey(std::string_view a_password, std::span<const std::uint8_t> a_salt)
	{
		if (a_salt.size() != SALT_SIZE || !LinkCrypto::Ready()) {
			return std::nullopt;
		}
		Key key{};
		// No password has no text to point at, and libsodium asks for one also when its length is 0.
		const auto* text = a_password.empty() ? "" : a_password.data();
		if (crypto_pwhash(key.data(), key.size(), text, a_password.size(), a_salt.data(), OPS_LIMIT, MEM_LIMIT, crypto_pwhash_ALG_ARGON2ID13) != 0) {
			return std::nullopt;  // out of memory
		}
		return key;
	}

	std::optional<Proof> Answer(const Key& a_key, std::span<const std::uint8_t> a_nonce, std::span<const std::uint8_t> a_binding)
	{
		return Mac(a_key, "F4MP join v2", a_nonce, a_binding);
	}

	std::optional<Proof> ServerProof(const Key& a_key, std::span<const std::uint8_t> a_nonce, std::span<const std::uint8_t> a_binding)
	{
		return Mac(a_key, "F4MP server v1", a_nonce, a_binding);
	}

	std::optional<Proof> Joiner::Answer(std::string_view a_password, std::span<const std::uint8_t> a_salt, std::span<const std::uint8_t> a_nonce, std::span<const std::uint8_t> a_binding)
	{
		awaited.reset();
		proved = false;
		if (AskedTooOften() || ++asked > MOST_ASKED || a_salt.size() != SALT_SIZE) {
			return std::nullopt;
		}
		if (!key || keyPassword != a_password || !Equal(keySalt, a_salt)) {
			key = DeriveKey(a_password, a_salt);
			keyPassword = a_password;
			std::copy(a_salt.begin(), a_salt.end(), keySalt.begin());
		}
		if (!key) {
			return std::nullopt;
		}
		const auto answer = JoinProof::Answer(*key, a_nonce, a_binding);
		awaited = ServerProof(*key, a_nonce, a_binding);
		if (!answer || !awaited) {
			awaited.reset();
			return std::nullopt;
		}
		return answer;
	}

	bool Joiner::OnServerProof(std::span<const std::uint8_t> a_proof)
	{
		proved = awaited && Equal(*awaited, a_proof);
		return proved;
	}

	bool Equal(std::span<const std::uint8_t> a_a, std::span<const std::uint8_t> a_b)
	{
		if (a_a.size() != a_b.size()) {
			return false;
		}
		std::uint8_t difference = 0;
		for (std::size_t i = 0; i < a_a.size(); ++i) {
			difference |= static_cast<std::uint8_t>(a_a[i] ^ a_b[i]);
		}
		return difference == 0;
	}
}
