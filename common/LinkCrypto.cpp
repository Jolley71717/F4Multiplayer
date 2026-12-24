#include "LinkCrypto.h"

#include <sodium.h>

#include <algorithm>
#include <string_view>
#include <utility>

static_assert(LinkCrypto::PUBLIC_KEY_SIZE == crypto_kx_PUBLICKEYBYTES);
static_assert(LinkCrypto::SECRET_KEY_SIZE == crypto_kx_SECRETKEYBYTES);
static_assert(LinkCrypto::KEY_SIZE == crypto_kx_SESSIONKEYBYTES);
static_assert(LinkCrypto::KEY_SIZE == crypto_aead_xchacha20poly1305_ietf_KEYBYTES);
static_assert(LinkCrypto::TAG_SIZE == crypto_aead_xchacha20poly1305_ietf_ABYTES);
static_assert(LinkCrypto::BINDING_SIZE >= crypto_generichash_BYTES_MIN && LinkCrypto::BINDING_SIZE <= crypto_generichash_BYTES_MAX);
static_assert(LinkCrypto::WINDOW % 64 == 0);

namespace LinkCrypto
{
	namespace
	{
		using Nonce = std::array<std::uint8_t, crypto_aead_xchacha20poly1305_ietf_NPUBBYTES>;

		Nonce NonceOf(std::uint64_t a_counter)
		{
			Nonce nonce{};
			for (std::size_t i = 0; i < COUNTER_SIZE; ++i) {
				nonce[i] = static_cast<std::uint8_t>(a_counter >> (8 * i));
			}
			return nonce;
		}

		template <class T>
		void Wipe(T& a_bytes)
		{
			sodium_memzero(a_bytes.data(), a_bytes.size());
		}
	}

	bool Ready()
	{
		// sodium_init is safe to call from several threads and more than once (1: already started).
		static const bool ready = sodium_init() >= 0;
		return ready;
	}

	KeyPair::KeyPair(KeyPair&& a_other) noexcept :
		publicKey(a_other.publicKey),
		secretKey(a_other.secretKey)
	{
		Wipe(a_other.secretKey);
	}

	KeyPair& KeyPair::operator=(KeyPair&& a_other) noexcept
	{
		if (this != &a_other) {
			publicKey = a_other.publicKey;
			secretKey = a_other.secretKey;
			Wipe(a_other.secretKey);
		}
		return *this;
	}

	KeyPair::~KeyPair() { Wipe(secretKey); }

	std::optional<KeyPair> NewKeyPair()
	{
		if (!Ready()) {
			return std::nullopt;
		}
		KeyPair pair;
		if (crypto_kx_keypair(pair.publicKey.data(), pair.secretKey.data()) != 0) {
			return std::nullopt;
		}
		return pair;
	}

	Keys::Keys(Keys&& a_other) noexcept :
		rx(a_other.rx),
		tx(a_other.tx),
		binding(a_other.binding)
	{
		Wipe(a_other.rx);
		Wipe(a_other.tx);
	}

	Keys& Keys::operator=(Keys&& a_other) noexcept
	{
		if (this != &a_other) {
			rx = a_other.rx;
			tx = a_other.tx;
			binding = a_other.binding;
			Wipe(a_other.rx);
			Wipe(a_other.tx);
		}
		return *this;
	}

	Keys::~Keys()
	{
		Wipe(rx);
		Wipe(tx);
	}

	Binding MakeBinding(const PublicKey& a_client, const PublicKey& a_server)
	{
		static constexpr std::string_view label = "F4MP link v1";
		Binding                           out{};
		crypto_generichash_state          state;
		crypto_generichash_init(&state, nullptr, 0, out.size());
		crypto_generichash_update(&state, reinterpret_cast<const unsigned char*>(label.data()), label.size());
		crypto_generichash_update(&state, a_client.data(), a_client.size());
		crypto_generichash_update(&state, a_server.data(), a_server.size());
		crypto_generichash_final(&state, out.data(), out.size());
		return out;
	}

	std::optional<Keys> ClientKeys(const KeyPair& a_client, const PublicKey& a_server)
	{
		if (!Ready()) {
			return std::nullopt;
		}
		Keys keys;
		if (crypto_kx_client_session_keys(keys.rx.data(), keys.tx.data(), a_client.publicKey.data(), a_client.secretKey.data(), a_server.data()) != 0) {
			return std::nullopt;
		}
		keys.binding = MakeBinding(a_client.publicKey, a_server);
		return keys;
	}

	std::optional<Keys> ServerKeys(const KeyPair& a_server, const PublicKey& a_client)
	{
		if (!Ready()) {
			return std::nullopt;
		}
		Keys keys;
		if (crypto_kx_server_session_keys(keys.rx.data(), keys.tx.data(), a_server.publicKey.data(), a_server.secretKey.data(), a_client.data()) != 0) {
			return std::nullopt;
		}
		keys.binding = MakeBinding(a_client, a_server.publicKey);
		return keys;
	}

	bool ReplayWindow::Fresh(std::uint64_t a_counter) const
	{
		if (!any || a_counter > top) {
			return true;
		}
		if (top - a_counter >= WINDOW) {
			return false;  // older than the window: whether it was taken is no longer known
		}
		const auto slot = a_counter % WINDOW;
		return (bits[slot / 64] & (std::uint64_t{ 1 } << (slot % 64))) == 0;
	}

	void ReplayWindow::Take(std::uint64_t a_counter)
	{
		if (!any) {
			any = true;
			top = a_counter;
		} else if (a_counter > top) {
			// The counters between the old top and the new one were not taken: their slots are cleared.
			if (a_counter - top >= WINDOW) {
				bits.fill(0);
			} else {
				for (auto c = top + 1; c < a_counter; ++c) {
					const auto slot = c % WINDOW;
					bits[slot / 64] &= ~(std::uint64_t{ 1 } << (slot % 64));
				}
			}
			top = a_counter;
		}
		const auto slot = a_counter % WINDOW;
		bits[slot / 64] |= std::uint64_t{ 1 } << (slot % 64);
	}

	Sealer::~Sealer() { Wipe(key); }

	bool Sealer::Seal(std::uint8_t a_channel, std::span<const std::uint8_t> a_plain, std::vector<std::uint8_t>& a_out)
	{
		if (a_channel >= CHANNELS) {
			return false;
		}
		const auto counter = next++;
		const auto nonce = NonceOf(counter);
		a_out.resize(COUNTER_SIZE + a_plain.size() + TAG_SIZE);
		std::copy_n(nonce.begin(), COUNTER_SIZE, a_out.begin());
		unsigned long long sealed = 0;
		crypto_aead_xchacha20poly1305_ietf_encrypt(a_out.data() + COUNTER_SIZE, &sealed, a_plain.data(), a_plain.size(), &a_channel, 1, nullptr, nonce.data(), key.data());
		return sealed == a_plain.size() + TAG_SIZE;
	}

	Opener::~Opener() { Wipe(key); }

	bool Opener::Open(std::uint8_t a_channel, std::span<const std::uint8_t> a_sealed, std::vector<std::uint8_t>& a_out)
	{
		if (a_channel >= CHANNELS || a_sealed.size() < OVERHEAD) {
			return false;
		}
		std::uint64_t counter = 0;
		for (std::size_t i = 0; i < COUNTER_SIZE; ++i) {
			counter |= std::uint64_t{ a_sealed[i] } << (8 * i);
		}
		auto& window = windows[a_channel];
		if (!window.Fresh(counter)) {
			return false;
		}
		const auto         nonce = NonceOf(counter);
		const auto         body = a_sealed.subspan(COUNTER_SIZE);
		unsigned long long opened = 0;
		a_out.resize(body.size() - TAG_SIZE);
		if (crypto_aead_xchacha20poly1305_ietf_decrypt(a_out.data(), &opened, nullptr, body.data(), body.size(), &a_channel, 1, nonce.data(), key.data()) != 0) {
			return false;
		}
		a_out.resize(static_cast<std::size_t>(opened));
		window.Take(counter);
		return true;
	}
}
