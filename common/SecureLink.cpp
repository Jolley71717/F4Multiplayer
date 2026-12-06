#include "SecureLink.h"

#include "ModVersions.h"
#include "Protocol.h"
#include "VersionCheck.h"

static_assert(LinkCrypto::CHANNELS == Protocol::CHANNEL_COUNT, "a link seals every channel ENet carries");
static_assert(SecureLink::HANDSHAKE_TYPE < static_cast<std::uint8_t>(Protocol::MessageType::kHello), "a handshake is no message of any version");

namespace SecureLink
{
	namespace
	{
		std::vector<std::uint8_t> Reject(std::string_view a_reason)
		{
			return Protocol::Encode(Protocol::Reject{ std::string{ a_reason } });
		}

		// The refusal for a joiner of a_theirs (a mod version as its hello or handshake said it).
		std::vector<std::uint8_t> RefusalForVersion(std::string_view a_theirs)
		{
			const auto ours = VersionCheck::Format(*VersionCheck::Parse(VersionCheck::OWN));
			const auto verdict = VersionCheck::Compare(VersionCheck::OWN, a_theirs);
			if (verdict == VersionCheck::Verdict::kUnreadable) {
				return Reject(REFUSAL_NOT_CLIENT);
			}
			if (verdict == VersionCheck::Verdict::kJoins) {
				// The same minor, and yet no link: a build from before the link was added under this version.
				return Reject(VersionCheck::Refusal(false, ours, "an older version"));
			}
			return Reject(VersionCheck::Refusal(verdict == VersionCheck::Verdict::kHostOlder, ours, VersionCheck::Format(*VersionCheck::Parse(a_theirs))));
		}

		// A version hello (VersionHello) of any version, and nothing longer: a sealed packet never reads as one (its
		// second to fifth bytes would have to be the hello's magic, which only a counter past 2^38 puts there).
		bool IsVersionHello(std::span<const std::uint8_t> a_data)
		{
			Protocol::Reader r{ a_data };
			const bool head = r.U8() == static_cast<std::uint8_t>(Protocol::MessageType::kHello) && r.U32() == Protocol::MAGIC && r.U16() == Protocol::HELLO_NUMBER;
			static_cast<void>(r.Str(VersionCheck::MAX_LENGTH));
			return head && r.AtEnd();
		}
	}

	std::vector<std::uint8_t> Encode(const Handshake& a_handshake)
	{
		Protocol::Writer w{ Protocol::MessageType{ HANDSHAKE_TYPE } };
		w.U32(MAGIC);
		w.U8(a_handshake.version);
		w.Str(a_handshake.modVersion, VersionCheck::MAX_LENGTH);
		for (const auto byte : a_handshake.key) {
			w.U8(byte);
		}
		return w.Data();
	}

	std::optional<Handshake> DecodeHandshake(std::span<const std::uint8_t> a_data)
	{
		Protocol::Reader r{ a_data };
		if (r.U8() != HANDSHAKE_TYPE || r.U32() != MAGIC || !r.Ok()) {
			return std::nullopt;
		}
		Handshake out;
		out.version = r.U8();
		out.modVersion = r.Str(VersionCheck::MAX_LENGTH);
		if (!r.Ok()) {
			return std::nullopt;
		}
		if (out.version != VERSION) {
			return out;
		}
		for (auto& byte : out.key) {
			byte = r.U8();
		}
		if (!r.AtEnd()) {
			return std::nullopt;
		}
		return out;
	}

	std::vector<std::uint8_t> VersionHello()
	{
		Protocol::Writer w{ Protocol::MessageType::kHello };
		w.U32(Protocol::MAGIC);
		w.U16(Protocol::HELLO_NUMBER);
		w.Str(VersionCheck::OWN, VersionCheck::MAX_LENGTH);
		return w.Data();
	}

	std::vector<std::uint8_t> RefusalFor(std::span<const std::uint8_t> a_first)
	{
		if (const auto handshake = DecodeHandshake(a_first)) {
			const auto verdict = VersionCheck::Compare(VersionCheck::OWN, handshake->modVersion);
			if (handshake->version != VERSION && verdict == VersionCheck::Verdict::kJoins) {
				return Reject(REFUSAL_NOT_CLIENT);  // no version of the mod makes this: the same minor has one link version
			}
			return RefusalForVersion(handshake->modVersion);
		}
		if (Protocol::PeekType(a_first) == Protocol::MessageType::kHello) {
			const auto hello = Protocol::DecodeHello(a_first);
			if (!hello || hello->magic != Protocol::MAGIC) {
				return Reject(REFUSAL_NOT_CLIENT);
			}
			if (hello->number != Protocol::HELLO_NUMBER) {
				// A copy at 0.23 or older: its number names its version (src/ModVersions.h). It shows the English as it came.
				const auto names = ModVersions::NamesOf(hello->number);
				const auto ours = VersionCheck::Format(*VersionCheck::Parse(VersionCheck::OWN));
				return Reject(VersionCheck::Refusal(false, ours, names.empty() ? std::string_view{ "an older version" } : names));
			}
			return RefusalForVersion(hello->modVersion);
		}
		return Reject(REFUSAL_NOT_CLIENT);
	}

	bool IsLinkRefusal(std::span<const std::uint8_t> a_packet)
	{
		if (Protocol::PeekType(a_packet) != Protocol::MessageType::kReject) {
			return false;
		}
		const auto reject = Protocol::DecodeReject(a_packet);
		return reject && (reject->reason == REFUSAL_NOT_CLIENT || VersionCheck::ReadRefusal(reject->reason));
	}

	bool Link::Seal(std::uint8_t a_channel, std::span<const std::uint8_t> a_plain, std::vector<std::uint8_t>& a_out)
	{
		return open && tx.Seal(a_channel, a_plain, a_out);
	}

	void Link::OpenWith(LinkCrypto::Keys&& a_keys)
	{
		tx = LinkCrypto::Sealer{ a_keys.tx };
		rx = LinkCrypto::Opener{ a_keys.rx };
		binding = a_keys.binding;
		open = true;
	}

	std::optional<std::vector<std::uint8_t>> Link::Unseal(std::uint8_t a_channel, std::span<const std::uint8_t> a_data)
	{
		std::vector<std::uint8_t> out;
		if (!rx.Open(a_channel, a_data, out)) {
			++forged;
			return std::nullopt;
		}
		return out;
	}

	ServerLink::Step ServerLink::Receive(std::uint8_t a_channel, std::span<const std::uint8_t> a_data)
	{
		Step step;
		if (closed) {
			return step;
		}
		if (IsOpen()) {
			if (a_channel == Protocol::CHANNEL_RELIABLE && std::exchange(versionHelloMayCome, false) && IsVersionHello(a_data)) {
				return step;  // the client's version hello, for servers before 0.30
			}
			step.packet = Unseal(a_channel, a_data);
			return step;
		}
		// The first packet: a handshake this server can answer, or the connection ends (with a refusal the player's game
		// shows, where it is a game's).
		const auto handshake = a_channel == Protocol::CHANNEL_RELIABLE ? DecodeHandshake(a_data) : std::nullopt;
		if (handshake && handshake->version == VERSION && VersionCheck::Compare(VersionCheck::OWN, handshake->modVersion) == VersionCheck::Verdict::kJoins) {
			auto mine = LinkCrypto::NewKeyPair();
			auto keys = mine ? LinkCrypto::ServerKeys(*mine, handshake->key) : std::nullopt;
			if (keys) {
				step.reply = Encode(Handshake{ VERSION, std::string{ VersionCheck::OWN }, mine->publicKey });
				OpenWith(std::move(*keys));
				versionHelloMayCome = true;
				return step;
			}
			closed = true;
			step.close = true;  // not a public key, or libsodium didn't start: nothing a game can be told
			return step;
		}
		closed = true;
		step.close = true;
		if (a_channel == Protocol::CHANNEL_RELIABLE && (handshake || Protocol::PeekType(a_data) == Protocol::MessageType::kHello)) {
			step.reply = RefusalFor(a_data);
		}
		return step;
	}

	std::vector<std::vector<std::uint8_t>> ClientLink::Start()
	{
		mine = LinkCrypto::NewKeyPair();
		if (!mine) {
			return {};
		}
		return { Encode(Handshake{ VERSION, std::string{ VersionCheck::OWN }, mine->publicKey }), VersionHello() };
	}

	ClientLink::Step ClientLink::Receive(std::uint8_t a_channel, std::span<const std::uint8_t> a_data)
	{
		Step step;
		if (IsOpen()) {
			step.packet = Unseal(a_channel, a_data);
			return step;
		}
		if (a_channel != Protocol::CHANNEL_RELIABLE || !mine) {
			return step;
		}
		if (const auto handshake = DecodeHandshake(a_data)) {
			if (handshake->version != VERSION) {
				return step;
			}
			if (auto keys = LinkCrypto::ClientKeys(*mine, handshake->key)) {
				mine.reset();
				OpenWith(std::move(*keys));
				step.opened = true;
			}
			return step;
		}
		if (IsLinkRefusal(a_data)) {
			step.packet.emplace(a_data.begin(), a_data.end());
		}
		return step;
	}
}
