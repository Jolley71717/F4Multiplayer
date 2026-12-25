// The encrypted link of one connection (common/SecureLink.h), with someone on the wire between its two ends: a real server's end
// and a real client's, and the input says who sends what and what becomes of it on the way. Kept, held back, sent twice, on the
// other channel, back to its sender, changed, cut, or made up. Neither ENet nor a server: only the link.
//
// Besides crashes it checks what the link promises: what an end hands on was sealed by the other end, for that channel, and is
// handed on once; an untouched packet is taken; nothing in plaintext passes but a refusal before the handshake.

#include "SecureLink.h"
#include "Steps.h"
#include "VersionCheck.h"

#include <sodium.h>

#include <optional>
#include <string>

namespace
{
	using Bytes = Seeds::Bytes;

	// A step's byte: its lowest three bits, then the channel (8), then whose end it is about (16: the server's).
	enum Kind : std::uint8_t
	{
		kNext,     // the oldest packet on its way to that end arrives
		kSeal,     // that end sends the bytes
		kRaw,      // the bytes arrive at that end, from anyone
		kAgain,    // a packet that was on the wire before arrives there, the one the first byte says, on the step's channel
		kChanged,  // the same, changed: three bytes for a place and what is flipped there; flipping nothing cuts it off there
		kDrop,     // the oldest packet on its way to that end is lost
		kStart,    // the client starts (once)
		kClose,    // the server's end is closed
	};
	constexpr std::uint8_t CHANNEL = 8, SERVER = 16;

	[[noreturn]] void Fault(const std::string& a_what)
	{
		std::fprintf(stderr, "FAULT: %s\n", a_what.c_str());
		std::abort();
	}

	// The keys are the input's own, by every byte of it: a finding repeats from its file alone, and a packet sealed in one run, which
	// libFuzzer picks up from the comparisons here, is worth nothing in the next.
	std::uint64_t seed = 0;
	void          Fill(void* a_to, std::size_t a_size)
	{
		auto* out = static_cast<std::uint8_t*>(a_to);
		for (std::size_t i = 0; i < a_size; ++i) {
			seed = seed * 6364136223846793005ull + 1442695040888963407ull;
			out[i] = static_cast<std::uint8_t>(seed >> 56);
		}
	}
	const char*    Name() { return "fuzz"; }
	std::uint32_t  Random()
	{
		std::uint32_t out;
		Fill(&out, sizeof(out));
		return out;
	}
	randombytes_implementation known{ .implementation_name = Name, .random = Random, .stir = nullptr, .uniform = nullptr, .buf = Fill, .close = nullptr };

	// What was on the wire, whole.
	struct Sent
	{
		Bytes                data;
		bool                 toServer = false;
		std::uint8_t         channel = 0;
		std::optional<Bytes> plain;  // sealed by an end; none: a handshake, a version hello or a refusal
		bool                 taken = false;
	};

	struct Wire
	{
		SecureLink::ServerLink server;
		SecureLink::ClientLink client;
		std::vector<Sent>      sent;
		std::size_t            next[2]{};  // of sent, for the client and the server: those before have arrived or are lost
		bool                   started = false;
		int                    replies = 0;

		// Two ends that finished the handshake with each other.
		[[nodiscard]] bool Joined() const { return server.IsOpen() && client.IsOpen() && server.Binding() == client.Binding(); }

		void Put(Bytes a_data, bool a_toServer, std::uint8_t a_channel, std::optional<Bytes> a_plain = std::nullopt)
		{
			sent.push_back({ std::move(a_data), a_toServer, a_channel, std::move(a_plain) });
		}

		void Arrive(const Bytes& a_data, bool a_server, std::uint8_t a_channel)
		{
			// The sealed packet this is, as it was sent, to whom and on the channel it was meant for (no two are alike: each has its number).
			const auto whole = std::ranges::find_if(sent, [&](const Sent& a_one) { return a_one.plain && a_one.toServer == a_server && a_one.channel == a_channel && a_one.data == a_data; });
			const bool owed = whole != sent.end() && !whole->taken && Joined() && !(a_server && server.IsClosed());
			const auto one = whole - sent.begin();
			const auto took = [&](const Bytes& a_packet) {
				if (!owed || a_packet != *sent[static_cast<std::size_t>(one)].plain) {
					Fault("a packet was taken that the other end never sent so, or that was taken before");
				}
				sent[static_cast<std::size_t>(one)].taken = true;
			};
			if (a_server) {
				const bool wasOpen = server.IsOpen(), wasClosed = server.IsClosed();
				const auto step = server.Receive(a_channel, a_data);
				if (wasClosed && (!step.reply.empty() || step.packet || step.close)) {
					Fault("a closed connection still answers");
				}
				if (!step.reply.empty()) {
					if (wasOpen || ++replies > 1) {
						Fault("a second answer in plaintext");
					}
					if (step.close ? !SecureLink::IsLinkRefusal(step.reply) : !SecureLink::DecodeHandshake(step.reply)) {
						Fault("the server's answer is neither a handshake nor a refusal a client shows");
					}
					Put(step.reply, false, Protocol::CHANNEL_RELIABLE);
				}
				if (step.close != (server.IsClosed() && !wasClosed)) {
					Fault("an ended connection isn't closed");
				}
				if (step.packet) {
					took(*step.packet);
				}
			} else {
				const bool wasOpen = client.IsOpen();
				const auto step = client.Receive(a_channel, a_data);
				if (step.opened != (client.IsOpen() && !wasOpen)) {
					Fault("the client wasn't told that its link opened");
				}
				if (step.packet && wasOpen) {
					took(*step.packet);
				} else if (step.packet && (*step.packet != a_data || !SecureLink::IsLinkRefusal(*step.packet))) {
					Fault("something other than a refusal passed before the handshake");
				}
			}
			if (owed && !sent[static_cast<std::size_t>(one)].taken) {  // at most MAX_STEPS packets are ever sent: never past the replay window
				Fault("an untouched packet was refused");
			}
		}

		void Do(const Steps::Step& a_step)
		{
			const bool         toServer = (a_step.what & SERVER) != 0;
			const std::uint8_t channel = (a_step.what & CHANNEL) != 0 ? 1 : 0;
			auto&              at = next[toServer ? 1 : 0];
			while (at < sent.size() && sent[at].toServer != toServer) {
				++at;
			}
			switch (static_cast<Kind>(a_step.what & 7)) {
			case kNext:
				if (at < sent.size()) {
					const auto one = sent[at++];
					Arrive(one.data, toServer, one.channel);
				}
				break;
			case kDrop:
				at += at < sent.size() ? 1 : 0;
				break;
			case kSeal:
				{
					Bytes      out;
					auto&      from = toServer ? static_cast<SecureLink::Link&>(server) : client;
					const bool sealed = from.Seal(channel, a_step.bytes, out);
					if (sealed != from.IsOpen() || (sealed && out.size() != a_step.bytes.size() + LinkCrypto::OVERHEAD)) {
						Fault("a packet was sealed with no link, or not sealed with one");
					}
					if (sealed) {
						Put(std::move(out), !toServer, channel, a_step.bytes);
					}
					break;
				}
			case kRaw:
				Arrive(a_step.bytes, toServer, channel);
				break;
			case kAgain:
			case kChanged:
				if (!sent.empty() && !a_step.bytes.empty()) {
					auto data = sent[a_step.bytes[0] % sent.size()].data;
					for (std::size_t i = 1; (a_step.what & 7) == kChanged && i + 2 < a_step.bytes.size() && !data.empty(); i += 3) {
						const auto place = static_cast<std::size_t>(a_step.bytes[i] | a_step.bytes[i + 1] << 8) % data.size();
						if (a_step.bytes[i + 2] == 0) {
							data.resize(place);
						} else {
							data[place] ^= a_step.bytes[i + 2];
						}
					}
					Arrive(data, toServer, channel);
				}
				break;
			case kStart:
				if (!std::exchange(started, true)) {
					for (auto& packet : client.Start()) {
						Put(std::move(packet), true, Protocol::CHANNEL_RELIABLE);
					}
				}
				break;
			case kClose:
				server.Close();
				break;
			}
		}
	};

	constexpr std::uint8_t ON_STATE = CHANNEL;

	struct Named
	{
		const char*              name;
		std::vector<Steps::Step> steps;
	};

	const std::vector<Named>& Beginnings()
	{
		static const auto all = [] {
			const Bytes              hello{ 1, 2, 3 }, state{ 9, 8, 7, 6 };
			const Steps::Step        toServer{ kNext | SERVER, {} }, toClient{ kNext, {} }, start{ kStart, {} };
			const Steps::Step        says{ kSeal, hello }, states{ kSeal | ON_STATE, state }, answers{ kSeal | SERVER, hello }, relays{ kSeal | SERVER | ON_STATE, state };
			std::vector<Steps::Step> open{ start, toServer, toServer, toClient };
			const auto               then = [&](std::vector<Steps::Step> a_more) {
				auto steps = open;
				steps.insert(steps.end(), a_more.begin(), a_more.end());
				return steps;
			};
			auto otherVersion = SecureLink::Encode(SecureLink::Handshake{ 2, "0.99.0", {} });
			return std::vector<Named>{
				{ "good", then({ says, states, toServer, toServer, answers, relays, toClient, toClient }) },
				{ "hello-late", { start, toServer, toClient, says, { kDrop | SERVER, {} }, toServer, answers, toClient } },
				{ "cut-short", { start, { kChanged | SERVER, { 0, 10, 0, 0 } }, toServer, toClient } },
				{ "cut-answer", { start, toServer, { kChanged, { 2, 20, 0, 0 } }, toClient, says, toServer } },
				{ "replayed", then({ says, toServer, { kAgain | SERVER, { 3 } }, { kAgain | SERVER, { 0 } }, { kAgain | SERVER, { 1 } }, answers, { kAgain, { 4 } }, toClient, { kAgain, { 2 } } }) },
				{ "sent-back", then({ says, { kAgain, { 3 } }, answers, { kAgain | SERVER, { 4 } }, { kAgain | SERVER | ON_STATE, { 3 } }, toServer, toClient }) },
				{ "out-of-order", then({ says, states, states, says, { kAgain | SERVER, { 6 } }, { kAgain | SERVER | ON_STATE, { 5 } }, toServer, toServer, toServer, toServer }) },
				{ "changed", then({ says, { kChanged | SERVER, { 3, 0, 0, 1 } }, { kChanged | SERVER, { 3, 9, 0, 128 } }, { kChanged | SERVER, { 3, 26, 0, 1 } }, toServer }) },
				{ "other-version", { { kRaw | SERVER, otherVersion }, start, { kAgain, { 0 } }, toServer } },
				{ "old-copy", { { kRaw | SERVER, SecureLink::VersionHello() }, start, toClient } },
				{ "closed", then({ says, { kClose, {} }, toServer, answers, toClient }) },
			};
		}();
		return all;
	}

	// What a new step's bytes are taken from.
	const std::vector<Bytes>& Pool()
	{
		static const auto pool = [] {
			std::vector<Bytes> out{ {}, { 0 }, { 1 }, { 2 }, { 3 }, { 4, 0, 0, 1 }, { 0, 20, 0, 0 }, SecureLink::VersionHello(), SecureLink::Encode(SecureLink::Handshake{ .modVersion = std::string{ VersionCheck::OWN } }) };
			for (const auto& one : Beginnings()) {
				for (const auto& step : one.steps) {
					out.push_back(step.bytes);
				}
			}
			for (const auto& sample : Seeds::All()) {
				if (sample.packet[0] == static_cast<std::uint8_t>(Protocol::MessageType::kHello) || sample.packet[0] == static_cast<std::uint8_t>(Protocol::MessageType::kReject)) {
					out.push_back(sample.packet);
				}
			}
			return out;
		}();
		return pool;
	}
}

extern "C" int LLVMFuzzerInitialize(int* a_argc, char*** a_argv)
{
	randombytes_set_implementation(&known);
	if (!LinkCrypto::Ready()) {
		Fault("libsodium did not start");
	}
	if (*a_argc == 3 && std::string_view{ (*a_argv)[1] } == "--seeds") {
		std::filesystem::create_directories((*a_argv)[2]);
		for (const auto& one : Beginnings()) {
			const auto    input = Steps::Write(0, one.steps, 1 << 20);
			std::ofstream file{ std::filesystem::path{ (*a_argv)[2] } / one.name, std::ios::binary };
			file.write(reinterpret_cast<const char*>(input.data()), static_cast<std::streamsize>(input.size()));
		}
		std::exit(0);
	}
	return 0;
}

extern "C" std::size_t LLVMFuzzerCustomMutator(std::uint8_t* a_data, std::size_t a_size, std::size_t a_max, unsigned int a_seed)
{
	return Steps::Mutate(a_data, a_size, a_max, a_seed, Pool(), 0);
}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* a_bytes, std::size_t a_size)
{
	seed = 14695981039346656037ull;
	for (std::size_t i = 0; i < a_size; ++i) {
		seed = (seed ^ a_bytes[i]) * 1099511628211ull;
	}
	Wire wire;
	for (const auto& step : Steps::Read({ a_bytes, a_size })) {
		wire.Do(step);
	}
	if (std::getenv("FUZZ_SAY") != nullptr) {
		std::size_t sealed = 0, taken = 0;
		for (const auto& one : wire.sent) {
			sealed += one.plain ? 1 : 0;
			taken += one.taken ? 1 : 0;
		}
		std::fprintf(stderr, "joined %d, closed %d, %zu sealed, %zu taken, refused %llu and %llu\n", wire.Joined(), wire.server.IsClosed(), sealed, taken,
			static_cast<unsigned long long>(wire.server.TakeForged()), static_cast<unsigned long long>(wire.client.TakeForged()));
	}
	return 0;
}
