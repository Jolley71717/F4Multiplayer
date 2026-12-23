// A real server (common/Server.cpp) and four connections that say anything: the host's own game, two players let in, and
// one that never said hello. The input is a list of steps, each a byte for what happens, two for a length, and as many
// bytes; every input gets a server of its own, so a finding repeats from its file alone.

#include "Scenarios.h"
#include "Seeds.h"
#include "ServerFixture.h"

#include <cstring>

extern "C" std::size_t LLVMFuzzerMutate(std::uint8_t* a_data, std::size_t a_size, std::size_t a_max);

namespace
{
	constexpr std::uint64_t HOST = 0x1122334455667788ull;
	constexpr PeerId        PEERS = 4;  // 1 the host's game, 2 and 3 players, 4 a stranger
	constexpr std::size_t   MAX_STEPS = 64;

	enum Kind : std::uint8_t
	{
		kPacket,   // the bytes, as a packet from the peer
		kPacket2,  // (the same: most steps are packets)
		kTime,     // the server's clock moves on, by the first byte in half seconds
		kRejoin,   // the peer's connection drops and comes back; all but the stranger say hello again
		kKinds
	};

	struct Step
	{
		std::uint8_t  what = 0;
		Seeds::Bytes  bytes;
		Kind   kind() const { return static_cast<Kind>(what % kKinds); }
		PeerId peer() const { return 1 + (what / kKinds) % PEERS; }
	};

	// The input's first byte. Bit 0: nobody hosts (a dedicated server).
	std::uint8_t Setup(std::span<const std::uint8_t> a_data) { return a_data.empty() ? std::uint8_t{ 0 } : a_data[0]; }

	std::vector<Step> Read(std::span<const std::uint8_t> a_data)
	{
		std::vector<Step> steps;
		a_data = a_data.empty() ? a_data : a_data.subspan(1);
		while (a_data.size() >= 3 && steps.size() < MAX_STEPS) {
			const auto length = std::min<std::size_t>(a_data[1] | a_data[2] << 8, a_data.size() - 3);
			steps.push_back({ a_data[0], { a_data.begin() + 3, a_data.begin() + 3 + static_cast<std::ptrdiff_t>(length) } });
			a_data = a_data.subspan(3 + length);
		}
		return steps;
	}

	// The steps as an input again; those that don't fit in a_max are left out.
	Seeds::Bytes Write(std::uint8_t a_setup, const std::vector<Step>& a_steps, std::size_t a_max)
	{
		Seeds::Bytes out{ a_setup };
		for (const auto& step : a_steps) {
			if (step.bytes.size() > 0xFFFF || out.size() + 3 + step.bytes.size() > a_max) {
				continue;
			}
			out.push_back(step.what);
			out.push_back(static_cast<std::uint8_t>(step.bytes.size()));
			out.push_back(static_cast<std::uint8_t>(step.bytes.size() >> 8));
			out.insert(out.end(), step.bytes.begin(), step.bytes.end());
		}
		return out;
	}

	[[noreturn]] void Fault(const std::string& a_what)
	{
		std::fprintf(stderr, "FAULT: %s\n", a_what.c_str());
		std::abort();
	}

	void Join(TestServer::Fixture& a_f, PeerId a_peer)
	{
		a_f.fake->Connect(a_peer);
		if (a_peer < PEERS) {
			auto hello = a_peer == 1 && a_f.hostIdentity != 0 ? a_f.HostHello("Host") : TestServer::Fixture::MakeHello(std::format("Player {}", a_peer), a_peer);
			// The samples' plugin 05 is a mod's, which the session has to know before it takes anything of it.
			hello.plugins = { "Fallout4.esm", "DLCRobot.esm", "DLCworkshop01.esm", "DLCCoast.esm", "DLCNukaWorld.esm", "MyMod.esp" };
			a_f.fake->Deliver(a_peer, Protocol::Encode(hello));
		}
	}

	std::vector<Step> StepsOf(const Scenarios::Scenario& a_scenario)
	{
		std::vector<Step> steps;
		for (const auto& [peer, packet] : a_scenario.steps) {
			steps.push_back({ static_cast<std::uint8_t>(peer == 0 ? +kTime : (peer - 1) * kKinds + kPacket), packet });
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
						if (step.first != 0) {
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
	if (*a_argc == 3 && std::string_view{ (*a_argv)[1] } == "--seeds") {
		std::filesystem::create_directories((*a_argv)[2]);
		for (const auto& scenario : Scenarios::All()) {
			const auto    input = Write(scenario.setup, StepsOf(scenario), 1 << 20);
			std::ofstream file{ std::filesystem::path{ (*a_argv)[2] } / ("scenario-" + scenario.name), std::ios::binary };
			file.write(reinterpret_cast<const char*>(input.data()), static_cast<std::streamsize>(input.size()));
		}
	}
	// Each sample from the host's game and then from a player.
	return Seeds::WriteIfAsked(a_argc, a_argv, [](const Seeds::Bytes& a_packet) {
		return Write(0, { { 0 * kKinds + kPacket, a_packet }, { 1 * kKinds + kPacket, a_packet } }, 1 << 20);
	});
}

// Changes one step and leaves the others whole: bytes put in at random would shift every length after them.
extern "C" std::size_t LLVMFuzzerCustomMutator(std::uint8_t* a_data, std::size_t a_size, std::size_t a_max, unsigned int a_seed)
{
	std::minstd_rand random{ a_seed };
	const auto       below = [&](std::size_t a_n) { return static_cast<std::size_t>(random()) % a_n; };
	auto             steps = Read({ a_data, a_size });
	auto             setup = Setup({ a_data, a_size });
	const auto       choice = below(10);
	if (below(40) == 0) {
		setup ^= 1;
	}
	if (steps.empty() || (choice < 3 && steps.size() < MAX_STEPS)) {
		// Another message from someone, often a valid one.
		const auto& packet = Pool()[below(Pool().size())];
		steps.insert(steps.begin() + static_cast<std::ptrdiff_t>(below(steps.size() + 1)), { static_cast<std::uint8_t>(random() >> 8), packet });
	} else if (choice == 3) {
		steps.erase(steps.begin() + static_cast<std::ptrdiff_t>(below(steps.size())));
	} else if (choice == 4) {
		steps[below(steps.size())].what = static_cast<std::uint8_t>(random() >> 8);
	} else if (choice == 5 && steps.size() < MAX_STEPS) {
		steps.push_back(steps[below(steps.size())]);
	} else {
		auto&        step = steps[below(steps.size())];
		const auto   used = Write(setup, steps, a_max).size();
		const auto   room = std::min<std::size_t>(0xFFFF, step.bytes.size() + (a_max > used ? a_max - used : 0));
		Seeds::Bytes bytes(std::max<std::size_t>(room, 1));
		std::ranges::copy(step.bytes, bytes.begin());
		bytes.resize(LLVMFuzzerMutate(bytes.data(), step.bytes.size(), bytes.size()));
		step.bytes = std::move(bytes);
	}
	const auto out = Write(setup, steps, a_max);
	std::memcpy(a_data, out.data(), out.size());
	return out.size();
}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* a_bytes, std::size_t a_size)
{
	const auto steps = Read({ a_bytes, a_size });
	if (steps.empty()) {
		return 0;
	}
	Server::Options options;
	options.hostIdentity = (Setup({ a_bytes, a_size }) & 1) != 0 ? 0 : HOST;
	options.friendlyFire = true;
	options.sharedStory = true;
	options.rules.sharedStorage = true;
	TestServer::Fixture f{ options };
	f.HoldClock();  // time is the input's alone
	f.fake->SetLocal(1);
	f.fake->SetIdentity(2, 2);
	f.fake->SetIdentity(3, 3);
	f.fake->SetSource(4, 0x0A000004);
	for (PeerId peer = 1; peer <= PEERS; ++peer) {
		Join(f, peer);
	}
	for (PeerId peer = 1; peer < PEERS; ++peer) {
		if (!f.fake->WaitFor(peer, TestServer::Type(Protocol::MessageType::kWelcome))) {
			Fault("a player was not let in");
		}
	}
	for (const auto& step : steps) {
		switch (step.kind()) {
		case kTime:
			if (!f.fake->Settle()) {
				Fault("the server stopped answering");
			}
			f.Advance(std::chrono::milliseconds(500) * (step.bytes.empty() ? 1 : step.bytes[0]));
			break;
		case kRejoin:
			f.fake->Drop(step.peer());
			Join(f, step.peer());
			break;
		default:
			f.fake->Deliver(step.peer(), step.bytes);
			break;
		}
	}
	// A tick with everything in it, and what it sends: each game must be able to read what the server passes on.
	if (!f.fake->Settle()) {
		Fault("the server stopped answering");
	}
	f.Advance(std::chrono::seconds(1));
	if (!f.fake->Settle()) {
		Fault("the server stopped answering");
	}
	const bool said = std::getenv("FUZZ_SAY") != nullptr;
	for (PeerId peer = 1; peer <= PEERS; ++peer) {
		for (const auto& packet : f.fake->Take(peer)) {
			if (said) {
				std::fprintf(stderr, "to %u: type %d, %zu bytes\n", static_cast<unsigned>(peer), packet.empty() ? 0 : packet[0], packet.size());
			}
			if (!Seeds::Decodes(packet)) {
				Fault(std::format("the server sent peer {} a message of type {} ({} bytes) that no game can read", peer, packet.empty() ? 0 : packet[0], packet.size()));
			}
		}
	}
	return 0;
}
