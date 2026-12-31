// A real server (common/Server.cpp) and four connections that say anything: the host's own game, two players let in, and
// one that never said hello. The input is a list of steps (Steps.h); every input gets a server of its own, so a finding repeats from its file alone.

#include "Scenarios.h"
#include "Seeds.h"
#include "Steps.h"

#include "CountedServer.h"  // last: it brings names of the plugin's that are the samples' too

#include <map>

namespace
{
	constexpr std::uint64_t HOST = 0x1122334455667788ull;
	constexpr PeerId        PEERS = 4;  // 1 the host's game, 2 and 3 players, 4 a stranger

	enum Kind : std::uint8_t
	{
		kPacket,   // the bytes, as a packet from the peer
		kPacket2,  // the same; with a password set, the peer answers the server's challenge instead (Answer)
		kTime,     // the server's clock moves on, by the first byte in half seconds
		kRejoin,   // the peer's connection drops and comes back; all but the stranger say hello again
		kKinds
	};

	using Steps::Step;

	Kind   KindOf(const Step& a_step) { return static_cast<Kind>(a_step.what % kKinds); }
	PeerId PeerOf(const Step& a_step) { return 1 + (a_step.what / kKinds) % PEERS; }

	// The input's first byte. Bit 0: nobody hosts (a dedicated server). Bit 1: the session has a password. Bit 2: shared storage
	// is one pile, with weapons and armor in it (only with a host, as in the mod).
	constexpr std::uint8_t NO_HOST = 1, WITH_PASSWORD = 2, WITH_PILE = 4;
	std::uint8_t Setup(std::span<const std::uint8_t> a_data) { return a_data.empty() ? std::uint8_t{ 0 } : a_data[0]; }

	// The types no input can bring to their handler, and why.
	const std::map<std::string, std::string> NEVER{};

	[[noreturn]] void Fault(const std::string& a_what)
	{
		std::fprintf(stderr, "FAULT: %s\n", a_what.c_str());
		std::abort();
	}

	constexpr std::string_view PASSWORD = "sweetroll";

	// The server's answer to a password proved: counted with the messages it takes, which this type is none of.
	constexpr std::uint16_t PROVED = TestServer::Type(Protocol::MessageType::kPasswordProof);

	// What the server has sent a peer: a game must be able to read all of it.
	std::vector<Seeds::Bytes> Heard(TestServer::Fixture& a_f, PeerId a_peer)
	{
		static const bool say = std::getenv("FUZZ_SAY") != nullptr;
		auto              packets = a_f.fake->Take(a_peer);
		for (const auto& packet : packets) {
			if (say) {
				std::fprintf(stderr, "to %u: type %d, %zu bytes\n", static_cast<unsigned>(a_peer), ProtocolSamples::TypeNumber(packet), packet.size());
			}
			if (ProtocolSamples::TypeNumber(packet) == PROVED) {
				++handled[PROVED];
			}
			if (!Seeds::Decodes(packet)) {
				Fault(std::format("the server sent peer {} a message of type {} ({} bytes) that no game can read", a_peer, ProtocolSamples::TypeNumber(packet), packet.size()));
			}
		}
		return packets;
	}

	void Settle(TestServer::Fixture& a_f)
	{
		if (!a_f.fake->Settle()) {
			Fault("the server stopped answering");
		}
	}

	Protocol::Hello HelloOf(const TestServer::Fixture& a_f, PeerId a_peer)
	{
		auto hello = a_peer == 1 && a_f.hostIdentity != 0 ? a_f.HostHello("Host") : TestServer::Fixture::MakeHello(std::format("Player {}", a_peer), a_peer);
		// The samples' plugin 05 is a mod's, which the session has to know before it takes anything of it.
		hello.plugins = { "Fallout4.esm", "DLCRobot.esm", "DLCworkshop01.esm", "DLCCoast.esm", "DLCNukaWorld.esm", "MyMod.esp" };
		return hello;
	}

	using Challenges = std::map<PeerId, Protocol::Challenge>;

	// A hello from someone who comes by address, and the answer to the challenge it brings. a_how: nothing, and the answer is
	// right. Else its first byte: 1 answers the last challenge again; the others change the proof, byte for byte.
	void Answer(TestServer::Fixture& a_f, PeerId a_peer, const Seeds::Bytes& a_how, Challenges& a_challenges)
	{
		auto hello = HelloOf(a_f, a_peer);
		if (a_how.empty() || (a_how[0] & 1) == 0 || !a_challenges.contains(a_peer)) {
			a_f.fake->Deliver(a_peer, Protocol::Encode(hello));
			Settle(a_f);
			for (const auto& packet : Heard(a_f, a_peer)) {
				if (const auto challenge = Protocol::PeekType(packet) == Protocol::MessageType::kChallenge ? Protocol::DecodeChallenge(packet) : std::nullopt) {
					a_challenges[a_peer] = *challenge;
				}
			}
		}
		const auto challenge = a_challenges.find(a_peer);
		if (challenge == a_challenges.end()) {
			return;  // banned, let in already, or told to wait
		}
		const auto key = CountedJoinProof::DeriveKey(PASSWORD, challenge->second.salt);
		const auto proof = key ? JoinProof::Answer(*key, challenge->second.nonce, {}) : std::nullopt;
		if (!proof) {
			Fault("no answer could be made");
		}
		hello.proof.assign(proof->begin(), proof->end());
		for (std::size_t i = 1; i < a_how.size() && i <= hello.proof.size(); ++i) {
			hello.proof[i - 1] ^= a_how[i];
		}
		a_f.fake->Deliver(a_peer, Protocol::Encode(hello));
	}

	// With a password, player 2 comes by address and answers the challenge, as does one on the server's own machine where
	// nobody hosts; the others' connections are Steam's or the host's.
	void Join(TestServer::Fixture& a_f, PeerId a_peer, bool a_password, Challenges& a_challenges)
	{
		a_f.fake->Connect(a_peer);
		if (a_peer < PEERS) {
			if (a_password && (a_peer == 2 || (a_peer == 1 && a_f.hostIdentity == 0))) {
				Answer(a_f, a_peer, {}, a_challenges);
				return;
			}
			auto hello = HelloOf(a_f, a_peer);
			hello.password = a_password ? PASSWORD : "";
			a_f.fake->Deliver(a_peer, Protocol::Encode(hello));
		}
	}

	std::vector<Step> StepsOf(const Scenarios::Scenario& a_scenario)
	{
		std::vector<Step> steps;
		for (const auto& [peer, packet] : a_scenario.steps) {
			steps.push_back({ static_cast<std::uint8_t>(peer == 0 ? +kTime : peer < 0 ? (-peer - 1) * kKinds + kPacket2 : (peer - 1) * kKinds + kPacket), packet });
		}
		return steps;
	}

	// What a new message is taken from: the samples, and the scenarios' packets, which fit each other.
	const std::vector<Seeds::Bytes>& Pool()
	{
		static const auto pool = [] {
			std::vector<Seeds::Bytes> out;
			for (const auto& sample : Seeds::All()) {
				out.push_back(sample.packet);
			}
			for (int copies = 0; copies < 8; ++copies) {  // as many again, about: there are few of them
				for (const auto& scenario : Scenarios::All()) {
					for (const auto& step : scenario.steps) {
						if (step.first > 0) {
							out.push_back(step.second);
						}
					}
				}
			}
			return out;
		}();
		return pool;
	}
}

extern "C" int LLVMFuzzerInitialize(int* a_argc, char*** a_argv)
{
	if (Seeds::Counting()) {
		auto types = Handlers();
		types.emplace("(a password proved)", PROVED);
		Seeds::CountAtEnd(handled, std::move(types), NEVER);
		// The real keys (the server's here are quicker, CountedServer.h), once: of a password, and of none.
		for (const auto password : { PASSWORD, std::string_view{} }) {
			if (!JoinProof::DeriveKey(password, std::array<std::uint8_t, JoinProof::SALT_SIZE>{})) {
				Fault("no key could be made");
			}
		}
	}
	if (*a_argc == 3 && std::string_view{ (*a_argv)[1] } == "--seeds") {
		std::filesystem::create_directories((*a_argv)[2]);
		for (const auto& scenario : Scenarios::All()) {
			const auto    input = Steps::Write(scenario.setup, StepsOf(scenario), 1 << 20);
			std::ofstream file{ std::filesystem::path{ (*a_argv)[2] } / ("scenario-" + scenario.name), std::ios::binary };
			file.write(reinterpret_cast<const char*>(input.data()), static_cast<std::streamsize>(input.size()));
		}
	}
	// Each sample from the host's game and then from a player.
	return Seeds::WriteIfAsked(a_argc, a_argv, [](const Seeds::Bytes& a_packet) {
		return Steps::Write(0, { { 0 * kKinds + kPacket, a_packet }, { 1 * kKinds + kPacket, a_packet } }, 1 << 20);
	});
}

extern "C" std::size_t LLVMFuzzerCustomMutator(std::uint8_t* a_data, std::size_t a_size, std::size_t a_max, unsigned int a_seed)
{
	return Steps::Mutate(a_data, a_size, a_max, a_seed, Pool(), NO_HOST | WITH_PASSWORD | WITH_PILE);
}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* a_bytes, std::size_t a_size)
{
	const auto steps = Steps::Read({ a_bytes, a_size });
	if (steps.empty()) {
		return 0;
	}
	Server::Options options;
	const auto setup = Setup({ a_bytes, a_size });
	const bool password = (setup & WITH_PASSWORD) != 0;
	options.hostIdentity = (setup & NO_HOST) != 0 ? 0 : HOST;
	options.password = password ? PASSWORD : "";
	options.friendlyFire = true;
	options.sharedStory = true;
	options.rules.sharedStorage = true;
	options.storagePile = options.rules.storageGear = (setup & WITH_PILE) != 0 && options.hostIdentity != 0;
	TestServer::Fixture f{ options };
	f.HoldClock();  // time is the input's alone
	f.fake->SetLocal(1);
	if (password) {
		f.fake->SetSource(2, 0x0A000002);
	} else {
		f.fake->SetIdentity(2, 2);
	}
	Challenges challenges;
	f.fake->SetIdentity(3, 3);
	f.fake->SetSource(4, 0x0A000004);
	for (PeerId peer = 1; peer <= PEERS; ++peer) {
		Join(f, peer, password, challenges);
	}
	for (PeerId peer = 1; peer < PEERS; ++peer) {
		if (!f.fake->WaitFor(peer, TestServer::Type(Protocol::MessageType::kWelcome))) {
			Fault("a player was not let in");
		}
	}
	for (const auto& step : steps) {
		switch (KindOf(step)) {
		case kTime:
			Settle(f);
			f.Advance(std::chrono::milliseconds(500) * (step.bytes.empty() ? 1 : step.bytes[0]));
			break;
		case kRejoin:
			f.fake->Drop(PeerOf(step));
			challenges.erase(PeerOf(step));  // a new connection gets a new one
			Join(f, PeerOf(step), password, challenges);
			break;
		case kPacket2:
			if (password) {
				Answer(f, PeerOf(step), step.bytes, challenges);
				break;
			}
			[[fallthrough]];
		default:
			f.fake->Deliver(PeerOf(step), step.bytes);
			break;
		}
	}
	// A tick with everything in it, and what it sends: each game must be able to read what the server passes on.
	Settle(f);
	f.Advance(std::chrono::seconds(1));
	Settle(f);
	for (PeerId peer = 1; peer <= PEERS; ++peer) {
		static_cast<void>(Heard(f, peer));
	}
	return 0;
}
