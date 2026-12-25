#pragma once

// A game's connection to the server's real UDP transport (ENet), the way the game, the host's own game and the bot
// connect: its encrypted link (common/SecureLink.h) comes up first, and every packet after goes sealed. kPlain is a
// copy from before the link (0.35 or older): nothing but what the test sends, as it is.

#include "Net.h"
#include "Protocol.h"
#include "SecureLink.h"

#include <chrono>
#include <optional>
#include <vector>

class UdpClient
{
public:
	enum class Kind
	{
		kEncrypted,
		kPlain,
	};

	UdpClient(const char* a_ip, std::uint16_t a_port, Kind a_kind = Kind::kEncrypted) :
		kind(a_kind)
	{
		initialized = Net::Initialize();
		host = initialized ? enet_host_create(nullptr, 1, Protocol::CHANNEL_COUNT, 0, 0) : nullptr;
		if (host) {
			ENetAddress address{};
			enet_address_set_host_ip(&address, a_ip);
			address.port = a_port;
			peer = enet_host_connect(host, &address, Protocol::CHANNEL_COUNT, 0);
		}
	}

	~UdpClient()
	{
		if (peer) {
			enet_peer_reset(peer);
		}
		if (host) {
			enet_host_destroy(host);
		}
		if (initialized) {
			Net::Shutdown();
		}
	}

	UdpClient(const UdpClient&) = delete;
	UdpClient& operator=(const UdpClient&) = delete;

	// Services the connection until a packet of a_type arrives (or a_timeout passes); the packets before it are kept
	// (Received).
	std::optional<std::vector<std::uint8_t>> WaitFor(std::uint16_t a_type, std::chrono::milliseconds a_timeout = std::chrono::seconds(30))
	{
		const auto until = std::chrono::steady_clock::now() + a_timeout;
		for (;;) {
			for (auto it = received.begin(); it != received.end(); ++it) {
				if (Protocol::PeekType(*it) == static_cast<Protocol::MessageType>(a_type)) {
					auto found = std::move(*it);
					received.erase(it);
					return found;
				}
			}
			if (!host || std::chrono::steady_clock::now() >= until) {
				return std::nullopt;
			}
			Service(std::chrono::milliseconds(10));
		}
	}

	// Services the connection for up to a_wait; true once it is up (its link open; a kPlain one: ENet's connection), or
	// (a_wantUp false) gone.
	bool Wait(bool a_wantUp, std::chrono::milliseconds a_wait = std::chrono::seconds(10))
	{
		const auto until = std::chrono::steady_clock::now() + a_wait;
		while (host && Up() != a_wantUp && std::chrono::steady_clock::now() < until) {
			Service(std::chrono::milliseconds(10));
		}
		return Up() == a_wantUp;
	}

	bool Connect(std::chrono::milliseconds a_wait = std::chrono::seconds(30)) { return Wait(true, a_wait); }

	// A packet sealed by the link (a kPlain client sends it as it is).
	void Send(const std::vector<std::uint8_t>& a_packet, bool a_reliable = true)
	{
		if (!peer) {
			return;
		}
		if (kind == Kind::kPlain) {
			Net::SendRaw(peer, a_reliable ? Protocol::CHANNEL_RELIABLE : Protocol::CHANNEL_STATE, a_packet, a_reliable);
		} else {
			Net::Send(peer, link, a_packet, a_reliable);
		}
		enet_host_flush(host);
	}

	// Bytes as they are, on a_channel: what someone on the way could put on the wire.
	void SendRaw(std::uint8_t a_channel, const std::vector<std::uint8_t>& a_bytes, bool a_reliable = true)
	{
		if (peer) {
			Net::SendRaw(peer, a_channel, a_bytes, a_reliable);
			enet_host_flush(host);
		}
	}

	// Quits the way a game does: tells the server, and waits for it to agree.
	void Leave()
	{
		if (!peer) {
			return;
		}
		enet_peer_disconnect(peer, 0);
		const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(30);
		while (peer && std::chrono::steady_clock::now() < until) {
			Service(std::chrono::milliseconds(20));
		}
	}

	[[nodiscard]] SecureLink::ClientLink& Link() { return link; }
	[[nodiscard]] bool                    Gone() const { return gone; }

	// What the server sent (unsealed), not yet taken by WaitFor.
	[[nodiscard]] std::vector<std::vector<std::uint8_t>>& Received() { return received; }

private:
	[[nodiscard]] bool Up() const { return enetUp && (kind == Kind::kPlain || link.IsOpen()); }

	void Service(std::chrono::milliseconds a_wait)
	{
		ENetEvent event;
		if (enet_host_service(host, &event, static_cast<enet_uint32>(a_wait.count())) <= 0) {
			return;
		}
		do {
			switch (event.type) {
			case ENET_EVENT_TYPE_CONNECT:
				enetUp = true;
				if (kind == Kind::kEncrypted) {
					for (const auto& packet : link.Start()) {
						Net::SendRaw(peer, Protocol::CHANNEL_RELIABLE, packet, true);
					}
				}
				break;
			case ENET_EVENT_TYPE_DISCONNECT:
				enetUp = false;
				gone = true;
				peer = nullptr;
				break;
			case ENET_EVENT_TYPE_RECEIVE:
				{
					std::vector<std::uint8_t> data{ event.packet->data, event.packet->data + event.packet->dataLength };
					const auto                channel = event.channelID;
					enet_packet_destroy(event.packet);
					if (kind == Kind::kPlain) {
						received.push_back(std::move(data));
					} else if (auto step = link.Receive(channel, data); step.packet) {
						received.push_back(std::move(*step.packet));
					}
				}
				break;
			default:
				break;
			}
		} while (host && enet_host_service(host, &event, 0) > 0);
	}

	Kind                                   kind;
	bool                                   initialized = false;
	ENetHost*                              host = nullptr;
	ENetPeer*                              peer = nullptr;
	bool                                   enetUp = false;
	bool                                   gone = false;
	SecureLink::ClientLink                 link;
	std::vector<std::vector<std::uint8_t>> received;
};
