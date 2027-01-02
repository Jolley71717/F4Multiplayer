#pragma once

#include "Transport.h"
#include "net/ClientConnection.h"
#include "steam/SameLine.h"
#include "steam/SendQueue.h"
#include "steam/SteamApi.h"

#include <unordered_set>

// Steam networking (ISteamNetworkingMessages): players address each other by Steam ID, so nobody opens ports. Traffic goes
// through Valve's relays, or directly between Steam friends where Steam chooses so (net/RelayRule.h says when it may not).
//
// Each direction has a data channel and a control channel. Control messages are one byte:
// a keepalive (also the "hello" that opens the connection) or a goodbye. More bytes, if any, say why it ends, or which
// connection a friend's keepalive is of; an older version reads only the first.
namespace SteamTransport
{
	inline constexpr int CHANNEL_TO_SERVER = 0;
	inline constexpr int CHANNEL_TO_CLIENT = 1;
	inline constexpr int CHANNEL_CONTROL_TO_SERVER = 2;
	inline constexpr int CHANNEL_CONTROL_TO_CLIENT = 3;

	// "steam:76561198000000000" -> the Steam ID, or 0.
	[[nodiscard]] SteamApi::SteamId ParseAddress(std::string_view a_address);
	[[nodiscard]] std::string       FormatAddress(SteamApi::SteamId a_id);

	// For `net status`: for each player we sent to over Steam, by alias, what waits on our side now, the most that ever
	// did, the largest message, how often Steam was full, and Steam's own connection: its state (3: connected) and number.
	// Of the connection there is or the last one. From any thread.
	[[nodiscard]] std::string DescribeWaiting();
}

// The host's side: the session server reaches players connected over Steam through this.
class SteamServerTransport final : public ServerTransport
{
public:
	explicit SteamServerTransport(std::size_t a_maxPeers);
	~SteamServerTransport() override;

	void Poll(std::vector<TransportEvent>& a_out, int a_waitMs) override;
	void Send(PeerId a_peer, std::span<const std::uint8_t> a_data, bool a_reliable) override;
	void Disconnect(PeerId a_peer) override;
	void Close() override;
	[[nodiscard]] std::string Describe(PeerId a_peer) const override;
	[[nodiscard]] std::uint64_t Identity(PeerId a_peer) const override;

private:
	using Clock = std::chrono::steady_clock;

	struct Peer
	{
		SteamApi::SteamId id;
		Clock::time_point lastHeard;
		Clock::time_point nextKeepAlive;
		std::uint32_t     connection = 0;  // the friend's number for it, 0 from an older version
		bool              closing = false;
		bool              broken = false;  // closing, and there is nobody to wait for
		Clock::time_point closeAt;      // no sooner, and only once all is out, its goodbye too
		Clock::time_point closeLatest;  // whatever is still on its way
		SteamTransport::SameLine  line{};
		SteamTransport::SendQueue queue{};
		bool              queuedSaid = false;    // the log has each once a connection
		bool              caughtUpSaid = false;
		SteamTransport::SendQueue::Counts told{};
	};

	// A message as Steam handed it over, its number in the order its sender sent them on one connection.
	struct Heard
	{
		int                       channel = 0;
		SteamApi::SteamId         from = 0;
		std::int64_t              number = 0;
		std::vector<std::uint8_t> bytes;
	};
	static std::vector<Heard> Read(int a_channel);
	void Receive(Clock::time_point a_now, std::vector<TransportEvent>& a_out);
	void Take(Heard& a_message, Clock::time_point a_now, std::vector<TransportEvent>& a_out);
	void Forget(std::unordered_map<PeerId, Peer>::iterator a_it);
	void Drop(std::unordered_map<PeerId, Peer>::iterator a_it);
	// Sends it, or ends the connection when it can't be: a reliable message left out would leave a hole nobody sees.
	void SendReliable(PeerId a_id, Peer& a_peer, int a_channel, std::span<const std::uint8_t> a_data, Clock::time_point a_now);
	void Check(PeerId a_id, Peer& a_peer, SteamTransport::SendResult a_result, std::size_t a_size, Clock::time_point a_now);
	void End(PeerId a_id, Peer& a_peer, std::span<const std::uint8_t> a_goodbye, Clock::time_point a_now);

	std::size_t                                    maxPeers;
	PeerId                                         nextId = 1;
	std::unordered_map<PeerId, Peer>               peers;
	std::unordered_map<SteamApi::SteamId, PeerId>  ids;
	std::vector<PeerId>                            pendingDisconnects;
	std::unordered_set<SteamApi::SteamId>          unaware;  // theirs broke; an older version doesn't say whether it knows
};

// A player's side: connects to a host's Steam ID ("steam:<id>").
class SteamClient final : public ClientConnection
{
public:
	~SteamClient() override { Disconnect(); }

private:
	void Run(std::string a_address, std::uint16_t a_defaultPort) override;
};
