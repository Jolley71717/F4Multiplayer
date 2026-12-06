#pragma once

#include <chrono>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

// How the server talks to players. Each transport (ENet over UDP, Steam networking) hands out
// its own peer IDs; the server tells them apart by transport.
using PeerId = std::uint32_t;

// How long a Steam link stays silent before either side calls it lost (SteamClient, SteamServerTransport; keepalives
// go every second). A link failure is noticed no sooner than this after the last packet (Encounters::CONTACT_GRACE).
inline constexpr auto STEAM_TIMEOUT = std::chrono::seconds(20);

struct TransportEvent
{
	enum class Type
	{
		kConnect,
		kDisconnect,
		kPacket,
	};

	Type                      type;
	PeerId                    peer = 0;
	std::vector<std::uint8_t> data;  // kPacket only
};

class ServerTransport
{
public:
	virtual ~ServerTransport() = default;

	// Appends everything that happened since the last call. May wait up to a_waitMs for the first event.
	virtual void Poll(std::vector<TransportEvent>& a_out, int a_waitMs) = 0;

	virtual void Send(PeerId a_peer, std::span<const std::uint8_t> a_data, bool a_reliable) = 0;

	// Closes the connection after queued packets are delivered; a kDisconnect event follows.
	virtual void Disconnect(PeerId a_peer) = 0;

	// Drops every connection immediately (server shutdown).
	virtual void Close() = 0;

	// For log lines, e.g. "udp 1.2.3.x:5678" or "steam ~3fa2c1": masked, see Redact.
	[[nodiscard]] virtual std::string Describe(PeerId a_peer) const = 0;

	// The peer connects from this machine, as the host's own game does (the server also checks that it
	// is that game: Server::Options::hostIdentity).
	[[nodiscard]] virtual bool IsLocal(PeerId) const { return false; }

	// Who the peer is, as the transport itself knows them (a Steam ID), or 0 when it can't say (UDP). A
	// client can't choose it, so the server keeps each player's budgets under it across reconnects.
	[[nodiscard]] virtual std::uint64_t Identity(PeerId) const { return 0; }

	// A value that is the same for every connection from one remote address, and 0 when there is none to tell (this
	// machine, Steam). A UDP peer's password never travels readable and the host decides on it by hand; a source of 0
	// doesn't need either (nothing readable crosses a wire, or Steam's own connection is private) and is never limited
	// (common/JoinGuard.h). Salted: never logged or saved, only compared.
	[[nodiscard]] virtual std::uint64_t Source(PeerId) const { return 0; }

	// What names this one connection to both ends, and nobody else's (the encrypted link's channel binding over UDP,
	// common/SecureLink.h), or empty when the transport has none (Steam). The password's answer is tied to it
	// (common/JoinProof.h), so an answer heard or passed on works on no other connection.
	[[nodiscard]] virtual std::vector<std::uint8_t> ChannelBinding(PeerId) const { return {}; }

	// Packets dropped since the last call because they failed the link's check (changed, replayed or forged on the
	// way), for the server's log now and then. Never their bytes.
	[[nodiscard]] virtual std::uint64_t TakeForged() { return 0; }
};
