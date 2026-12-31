#pragma once

// A real Server with one FakeTransport; the test plays the players. Stopped at the end of the test.

#include "FakeTransport.h"
#include "Test.h"

#include "Protocol.h"
#include "Server.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <format>
#include <iterator>
#include <map>
#include <random>
#include <string_view>
#include <system_error>
#include <thread>
#include <type_traits>

namespace TestServer
{
	using MT = Protocol::MessageType;

	// A session file of its own for one test, removed at the end with what saving leaves beside it. Named at
	// random: test runs in other worktrees overlap, and std::rand() names it the same in every process.
	struct TempSessionFile
	{
		std::filesystem::path path = std::filesystem::temp_directory_path() / std::format("f4mp-test-{:016X}.session", (std::uint64_t{ std::random_device{}() } << 32) | std::random_device{}());
		~TempSessionFile()
		{
			std::error_code error;
			for (const auto* suffix : { "", ".tmp", ".bak", ".corrupt", ".earlier", ".earlier.bak", ".earlier.tmp", ".earlier2", ".earlier2.bak", ".before-pile", ".before-gear" }) {
				std::filesystem::remove(path.string() + suffix, error);
			}
		}
	};

	constexpr std::uint16_t Type(MT a_type) { return static_cast<std::uint16_t>(a_type); }  // for WaitFor and its like; a packet's own: PeekType

	struct Fixture
	{
		Server         server{ [this](std::string_view a_line) { std::lock_guard lock{ logMutex }; logLines.emplace_back(a_line); } };
		FakeTransport* fake = nullptr;
		std::uint16_t  udpPort = 0;       // the server's real UDP transport (ENet), on 127.0.0.1
		std::uint64_t  hostIdentity = 0;  // the options' (Server::Options::hostIdentity)

		explicit Fixture(Server::Options a_options = {}) :
			hostIdentity(a_options.hostIdentity)
		{
			// The server also listens on UDP (this machine only). Test runs can overlap, so start
			// somewhere random and move on while a port is taken. A port that can't be had is often in
			// a block Windows reserved (Hyper-V takes them a hundred at a time), so the next try starts
			// somewhere else rather than at the next port, which would likely be reserved too.
			const auto randomPort = [] { return static_cast<std::uint16_t>(40000 + std::random_device{}() % 20000); };
			static std::uint16_t port = randomPort();
			a_options.udpLoopbackOnly = true;
			for (int attempt = 0; attempt < 50; ++attempt) {
				auto transport = std::make_unique<FakeTransport>();
				const auto raw = transport.get();
				std::vector<std::unique_ptr<ServerTransport>> extra;
				extra.push_back(std::move(transport));
				a_options.port = port++;
				if (server.Start(a_options, std::move(extra))) {
					fake = raw;
					udpPort = a_options.port;
					return;
				}
				port = randomPort();
			}
			REQUIRE(fake);
		}

		~Fixture() { server.Stop(); }

		static Protocol::Hello MakeHello(std::string a_name, std::uint64_t a_identity = 0)
		{
			Protocol::Hello hello;
			hello.contentHash = 0x1234;
			hello.name = std::move(a_name);
			hello.identity = a_identity;
			return hello;
		}

		// The host's own game's hello, as Session says it to the server in its game: the host's identity and this run's
		// host token (Server::HostToken).
		Protocol::Hello HostHello(std::string a_name) const
		{
			auto       hello = MakeHello(std::move(a_name), hostIdentity);
			const auto token = server.HostToken();
			hello.proof.assign(token.begin(), token.end());
			return hello;
		}

		// Connects a_peer, says hello and returns the Welcome. A hello with the host's identity on a peer of this machine
		// (SetLocal) that proves nothing is the host's own game's: it shows the host token, as Session's does. (A test of
		// a hello that doesn't delivers it itself.)
		std::optional<Protocol::Welcome> Join(PeerId a_peer, const Protocol::Hello& a_hello)
		{
			fake->Connect(a_peer);
			if (hostIdentity != 0 && a_hello.identity == hostIdentity && a_hello.proof.empty() && fake->IsLocal(a_peer)) {
				auto       hello = a_hello;
				const auto token = server.HostToken();
				hello.proof.assign(token.begin(), token.end());
				fake->Deliver(a_peer, Protocol::Encode(hello));
			} else {
				fake->Deliver(a_peer, Protocol::Encode(a_hello));
			}
			const auto packet = fake->WaitFor(a_peer, Type(MT::kWelcome));
			return packet ? Protocol::DecodeWelcome(*packet) : std::nullopt;
		}

		// The server's clock moves on by a_by at once: a cooldown or a grace period is over without a sleep that a busy PC
		// could make too short for it. (A window a test must act inside is set long, so the test is not late for it.)
		void Advance(std::chrono::milliseconds a_by) { server.AdvanceClock(a_by); }

		// Stops the server's clock (Server::HoldClock) for a test of what happens inside a window and after it: it moves
		// only by Advance. (Sync and Received go on working: they don't wait for a heartbeat's answer.)
		void HoldClock() { server.HoldClock(); }

		// Waits (up to a_timeout) for the server to log a line holding a_text. Its thread logs on its own time.
		bool LoggedSoon(std::string_view a_text, std::chrono::milliseconds a_timeout = std::chrono::seconds(30))
		{
			const auto until = std::chrono::steady_clock::now() + a_timeout;
			while (!Logged(a_text) && std::chrono::steady_clock::now() < until) {
				std::this_thread::sleep_for(std::chrono::milliseconds(5));
			}
			return Logged(a_text);
		}

		bool Logged(std::string_view a_text)
		{
			std::lock_guard lock{ logMutex };
			return std::ranges::any_of(logLines, [&](const std::string& a_line) { return a_line.find(a_text) != std::string::npos; });
		}

		// How many lines the server logged containing a_text.
		std::size_t LoggedTimes(std::string_view a_text)
		{
			std::lock_guard lock{ logMutex };
			return static_cast<std::size_t>(std::ranges::count_if(logLines, [&](const std::string& a_line) { return a_line.find(a_text) != std::string::npos; }));
		}

		// Everything the server logged so far.
		std::vector<std::string> LogLines()
		{
			std::lock_guard lock{ logMutex };
			return logLines;
		}

		// The log lines that contain a_text.
		std::vector<std::string> LogLines(std::string_view a_text)
		{
			std::lock_guard          lock{ logMutex };
			std::vector<std::string> out;
			std::ranges::copy_if(logLines, std::back_inserter(out), [&](const std::string& a_line) { return a_line.find(a_text) != std::string::npos; });
			return out;
		}

		std::size_t LoggedCount(std::string_view a_text)
		{
			std::lock_guard lock{ logMutex };
			return static_cast<std::size_t>(std::ranges::count_if(logLines, [&](const std::string& a_line) { return a_line.find(a_text) != std::string::npos; }));
		}

	private:
		std::mutex               logMutex;
		std::vector<std::string> logLines;
	};

	inline std::uint32_t JoinAs(Fixture& a_f, PeerId a_peer, std::string a_name, std::uint64_t a_identity = 0)
	{
		const auto welcome = a_f.Join(a_peer, Fixture::MakeHello(std::move(a_name), a_identity));
		REQUIRE(welcome);
		return welcome->playerId;
	}

	// Returns once the server has handled everything delivered so far (FakeTransport::Settle). a_peer sends a heartbeat too,
	// so they count as here, but its answer is not waited for: the server answers at most ten a second per player and is
	// silent past that, so a test with more Syncs in a second than that would wait for one that never comes. The answers
	// there are, and those to heartbeats a_peer sent before, are dropped here.
	inline void Sync(Fixture& a_f, PeerId a_peer)
	{
		a_f.fake->Deliver(a_peer, Protocol::Encode(Protocol::Heartbeat{ 0x5C000000 }, MT::kHeartbeat));  // no protocol sample's token, nor one byte off it
		REQUIRE(a_f.fake->Settle());
		while (a_f.fake->WaitFor(a_peer, Type(MT::kHeartbeatAck), std::chrono::milliseconds(0))) {
		}
	}

	// Everything the server sent a_peer up to now.
	inline std::vector<std::vector<std::uint8_t>> Received(Fixture& a_f, PeerId a_peer)
	{
		Sync(a_f, a_peer);
		return a_f.fake->Take(a_peer);
	}

	inline void Clear(Fixture& a_f, std::initializer_list<PeerId> a_peers)
	{
		for (const auto peer : a_peers) {
			Received(a_f, peer);
		}
	}

	inline std::size_t Count(const std::vector<std::vector<std::uint8_t>>& a_packets, MT a_type)
	{
		return static_cast<std::size_t>(std::ranges::count_if(a_packets, [&](const auto& a_packet) { return Protocol::PeekType(a_packet) == a_type; }));
	}

	// The packets of a_type, decoded.
	template <class Decode>
	auto Decoded(const std::vector<std::vector<std::uint8_t>>& a_packets, MT a_type, Decode a_decode)
	{
		using T = typename std::invoke_result_t<Decode, std::span<const std::uint8_t>>::value_type;
		std::vector<T> out;
		for (const auto& packet : a_packets) {
			if (Protocol::PeekType(packet) == a_type) {
				auto message = a_decode(std::span<const std::uint8_t>{ packet });
				REQUIRE(message);
				out.push_back(std::move(*message));
			}
		}
		return out;
	}

	inline std::vector<Protocol::WorldState> WorldStates(const std::vector<std::vector<std::uint8_t>>& a_packets)
	{
		return Decoded(a_packets, MT::kWorldState, [](auto a_data) { return Protocol::DecodeWorldState(a_data); });
	}

	// The session's NPC rolls a_peer was told so far in packed lists (kNpcIdentities: a joiner's catch-up), by reference.
	inline std::map<std::uint32_t, Protocol::NpcIdentity> WelcomeRolls(Fixture& a_f, PeerId a_peer)
	{
		std::map<std::uint32_t, Protocol::NpcIdentity> out;
		for (const auto& list : Decoded(Received(a_f, a_peer), MT::kNpcIdentities, [](auto a_data) { return Protocol::DecodeNpcIdentities(a_data); })) {
			for (const auto& roll : list) {
				out[roll.refId] = roll;
			}
		}
		return out;
	}

	// Waits up to a_timeout for a_peer to be sent a packet of a_type, keeping everything that came in a_got.
	inline bool Await(Fixture& a_f, PeerId a_peer, MT a_type, std::vector<std::vector<std::uint8_t>>& a_got,
		std::chrono::milliseconds a_timeout = std::chrono::seconds(30))
	{
		const auto deadline = std::chrono::steady_clock::now() + a_timeout;
		while (std::chrono::steady_clock::now() < deadline) {
			std::ranges::move(a_f.fake->Take(a_peer), std::back_inserter(a_got));
			if (Count(a_got, a_type) > 0) {
				return true;
			}
			std::this_thread::sleep_for(std::chrono::milliseconds(20));
		}
		return false;
	}

	// a_peer's player says where they stand (a state, as their game sends 30 a second): the server judges where their
	// reports are made (a drop, a death) by it. Each call a newer sample.
	inline void StandAt(Fixture& a_f, PeerId a_peer, std::uint32_t a_cell, std::uint32_t a_worldspace, float a_x, float a_y, float a_z)
	{
		static std::atomic<std::uint32_t> sequence{ 0 };
		Protocol::PlayerState             state;
		state.sequence = ++sequence;
		state.cell = a_cell;
		state.worldspace = a_worldspace;
		state.x = a_x;
		state.y = a_y;
		state.z = a_z;
		a_f.fake->Deliver(a_peer, Protocol::Encode(state));
	}

	// Everything a_peer is sent for a_wait.
	inline std::vector<std::vector<std::uint8_t>> During(Fixture& a_f, PeerId a_peer, std::chrono::milliseconds a_wait)
	{
		a_f.fake->Settle();  // the server has acted on all delivered: a_wait is then only for what it does on its ticks
		std::this_thread::sleep_for(a_wait);
		return a_f.fake->Take(a_peer);
	}
}
