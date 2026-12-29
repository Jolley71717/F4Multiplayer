#pragma once

#include "AddressAllowList.h"
#include "SecureLink.h"
#include "Transport.h"

#include <chrono>
#include <functional>
#include <memory>
#include <string_view>
#include <unordered_map>

struct _ENetHost;
struct _ENetPeer;

// The server side of ENet: players connect to a UDP port. Every connection is encrypted (common/SecureLink.h): the
// server sees a player's packets only once their link is open, and a connection that doesn't open it in time is dropped.
class EnetServerTransport final : public ServerTransport
{
public:
	// Binds the port (on 127.0.0.1 only if a_loopbackOnly). Returns nullptr (with a reason in a_error) if it can't.
	// a_bindIp (an IPv4 address of this machine) binds that address only, beside a listener on another one (a_loopbackOnly is then ignored).
	static std::unique_ptr<EnetServerTransport> Create(std::uint16_t a_port, std::size_t a_maxPeers, bool a_loopbackOnly, std::string& a_error, const std::string& a_bindIp = {});

	~EnetServerTransport() override;

	// Only addresses a_allow lets in may connect (it always lets in this machine): any other is dropped as it connects,
	// with AddressAllowList::REFUSED as the disconnect's data, before it has a peer id or any packet of its is read, and
	// said through a_log (masked) at most once a minute per address. The default list lets in every address. Set before the
	// first Poll, on the thread that polls.
	void SetAllowList(AddressAllowList a_allow, std::function<void(std::string_view)> a_log);

	void Poll(std::vector<TransportEvent>& a_out, int a_waitMs) override;
	void Send(PeerId a_peer, std::span<const std::uint8_t> a_data, bool a_reliable) override;
	void Disconnect(PeerId a_peer) override;
	void Close() override;
	[[nodiscard]] std::string Describe(PeerId a_peer) const override;
	[[nodiscard]] bool        IsLocal(PeerId a_peer) const override;
	[[nodiscard]] std::uint64_t Source(PeerId a_peer) const override;
	[[nodiscard]] std::vector<std::uint8_t> ChannelBinding(PeerId a_peer) const override;
	[[nodiscard]] std::uint64_t TakeForged() override;

private:
	explicit EnetServerTransport(_ENetHost* a_host);

	struct Link
	{
		SecureLink::ServerLink                link;
		std::chrono::steady_clock::time_point connectedAt;
	};

	_ENetHost*                                   host;
	PeerId                                       nextId = 1;
	std::unordered_map<PeerId, _ENetPeer*>       peers;
	std::unordered_map<_ENetPeer*, PeerId>       ids;
	std::unordered_map<PeerId, Link>             links;
	std::uint64_t                                forged = 0;  // of connections gone, not yet taken
	AddressAllowList                             allow;
	std::function<void(std::string_view)>        log;
	RefusalLog                                   refusals;
};
