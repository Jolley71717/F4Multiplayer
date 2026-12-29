#include "EnetTransport.h"

#include "Net.h"
#include "Protocol.h"
#include "Redact.h"

#include <format>
#include <utility>

namespace
{
	// Bigger packets than any message we send are an attack or a bug.
	constexpr std::size_t MAX_PACKET_SIZE = 1024 * 1024;
}

std::unique_ptr<EnetServerTransport> EnetServerTransport::Create(std::uint16_t a_port, std::size_t a_maxPeers, bool a_loopbackOnly, std::string& a_error, const std::string& a_bindIp)
{
	if (a_maxPeers == 0 || a_maxPeers > ENET_PROTOCOL_MAXIMUM_PEER_ID) {
		a_error = std::format("can't host {} connections", a_maxPeers);
		return nullptr;
	}
	if (!Net::Initialize()) {
		a_error = "failed to initialize networking";
		return nullptr;
	}
	ENetAddress address{};
	if (!a_bindIp.empty()) {
		if (enet_address_set_host_ip(&address, a_bindIp.c_str()) != 0) {
			Net::Shutdown();
			a_error = "not an address of this machine";
			return nullptr;
		}
	} else if (a_loopbackOnly) {
		enet_address_set_host_ip(&address, "127.0.0.1");
	} else {
		address.host = ENET_HOST_ANY;
	}
	address.port = a_port;
	const auto host = enet_host_create(&address, a_maxPeers, Protocol::CHANNEL_COUNT, 0, 0);
	if (!host) {
		Net::Shutdown();
		a_error = std::format("could not bind UDP port {} (already in use?)", a_port);
		return nullptr;
	}
	host->maximumPacketSize = MAX_PACKET_SIZE;
	return std::unique_ptr<EnetServerTransport>(new EnetServerTransport(host));
}

EnetServerTransport::EnetServerTransport(ENetHost* a_host) :
	host(a_host)
{}

EnetServerTransport::~EnetServerTransport()
{
	Close();
	enet_host_destroy(host);
	Net::Shutdown();
}

void EnetServerTransport::SetAllowList(AddressAllowList a_allow, std::function<void(std::string_view)> a_log)
{
	allow = std::move(a_allow);
	log = std::move(a_log);
}

void EnetServerTransport::Poll(std::vector<TransportEvent>& a_out, int a_waitMs)
{
	ENetEvent  event;
	int        wait = a_waitMs;
	const auto now = std::chrono::steady_clock::now();
	while (enet_host_service(host, &event, static_cast<enet_uint32>(wait)) > 0) {
		wait = 0;
		switch (event.type) {
		case ENET_EVENT_TYPE_CONNECT:
			if (const auto ip = ENET_NET_TO_HOST_32(event.peer->address.host); !allow.Allows(ip)) {
				// Not on the allowed addresses: dropped now, the disconnect saying why (AddressAllowList::REFUSED: a friend
				// whose address changed reads it at once instead of trying in silence). It never gets an id, so nothing it
				// sends reaches the server.
				if (log && refusals.ShouldLog(ip, RefusalLog::Clock::now())) {
					char text[64]{};
					enet_address_get_host_ip(&event.peer->address, text, sizeof(text));
					log(std::format("server: refused udp {}: not on the allowed addresses (said once a minute per address)",
						Redact::MaskAddress(text, event.peer->address.port)));
				}
				enet_peer_disconnect_now(event.peer, AddressAllowList::REFUSED);
			} else {
				const auto id = nextId++;
				peers[id] = event.peer;
				ids[event.peer] = id;
				links[id].connectedAt = now;
				enet_peer_timeout(event.peer, 0, 10000, 20000);
				a_out.push_back({ TransportEvent::Type::kConnect, id, {} });
			}
			break;
		case ENET_EVENT_TYPE_RECEIVE:
			if (const auto it = ids.find(event.peer); it != ids.end()) {
				// The link first (common/SecureLink.h): the server gets only what its seal let through.
				auto& link = links[it->second].link;
				auto  step = link.Receive(event.channelID, { event.packet->data, event.packet->dataLength });
				if (!step.reply.empty()) {
					Net::SendRaw(event.peer, Protocol::CHANNEL_RELIABLE, step.reply, true);
				}
				if (step.close) {
					enet_peer_disconnect_later(event.peer, 0);
				}
				if (step.packet) {
					a_out.push_back({ TransportEvent::Type::kPacket, it->second, std::move(*step.packet) });
				}
			}
			enet_packet_destroy(event.packet);
			break;
		case ENET_EVENT_TYPE_DISCONNECT:
			if (const auto it = ids.find(event.peer); it != ids.end()) {
				a_out.push_back({ TransportEvent::Type::kDisconnect, it->second, {} });
				if (const auto link = links.find(it->second); link != links.end()) {
					forged += link->second.link.TakeForged();
					links.erase(link);
				}
				peers.erase(it->second);
				ids.erase(it);
			}
			break;
		default:
			break;
		}
	}
	// A connection that hasn't opened its link in time goes (the server drops one that says no hello too).
	for (auto& [id, link] : links) {
		if (!link.link.IsOpen() && !link.link.IsClosed() && now - link.connectedAt > SecureLink::HANDSHAKE_TIMEOUT) {
			link.link.Close();
			if (const auto peer = peers.find(id); peer != peers.end()) {
				enet_peer_disconnect(peer->second, 0);
			}
		}
	}
}

void EnetServerTransport::Send(PeerId a_peer, std::span<const std::uint8_t> a_data, bool a_reliable)
{
	if (const auto it = peers.find(a_peer); it != peers.end()) {
		if (const auto link = links.find(a_peer); link != links.end()) {
			Net::Send(it->second, link->second.link, a_data, a_reliable);
		}
	}
}

void EnetServerTransport::Disconnect(PeerId a_peer)
{
	if (const auto it = peers.find(a_peer); it != peers.end()) {
		enet_peer_disconnect_later(it->second, 0);
	}
}

void EnetServerTransport::Close()
{
	for (const auto& [id, peer] : peers) {
		enet_peer_disconnect_now(peer, 0);
	}
	peers.clear();
	ids.clear();
	links.clear();
	enet_host_flush(host);
}

std::vector<std::uint8_t> EnetServerTransport::ChannelBinding(PeerId a_peer) const
{
	const auto it = links.find(a_peer);
	if (it == links.end() || !it->second.link.IsOpen()) {
		return {};
	}
	const auto& binding = it->second.link.Binding();
	return { binding.begin(), binding.end() };
}

std::uint64_t EnetServerTransport::TakeForged()
{
	auto total = std::exchange(forged, 0);
	for (auto& [id, link] : links) {
		total += link.link.TakeForged();
	}
	return total;
}

bool EnetServerTransport::IsLocal(PeerId a_peer) const
{
	const auto it = peers.find(a_peer);
	if (it == peers.end()) {
		return false;
	}
	// The host's game connects to 127.0.0.1 (Session::StartHosting), so that is where it comes from.
	char ip[64]{};
	enet_address_get_host_ip(&it->second->address, ip, sizeof(ip));
	return std::string_view{ ip } == "127.0.0.1" || std::string_view{ ip } == "::1";
}

std::uint64_t EnetServerTransport::Source(PeerId a_peer) const
{
	const auto it = peers.find(a_peer);
	if (it == peers.end() || IsLocal(a_peer)) {
		return 0;
	}
	// FNV-1a over the address, keyed with this run's salt: the same for every connection from one address, and nothing
	// that could be looked up from it.
	char ip[64]{};
	enet_address_get_host_ip(&it->second->address, ip, sizeof(ip));
	std::uint64_t hash = 0xCBF29CE484222325ull ^ Redact::Salt();
	for (const char c : std::string_view{ ip }) {
		hash = (hash ^ static_cast<std::uint8_t>(c)) * 0x100000001B3ull;
	}
	return hash | 1;  // never 0: that means no source
}

std::string EnetServerTransport::Describe(PeerId a_peer) const
{
	const auto it = peers.find(a_peer);
	if (it == peers.end()) {
		return "udp ?";
	}
	char ip[64]{};
	enet_address_get_host_ip(&it->second->address, ip, sizeof(ip));
	return "udp " + Redact::MaskAddress(ip, it->second->address.port);
}
