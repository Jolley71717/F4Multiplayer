#include "Net.h"

#include "Protocol.h"

#include <charconv>
#include <mutex>

namespace Net
{
	namespace
	{
		std::mutex initLock;
		int        initCount = 0;
	}

	bool Initialize()
	{
		std::scoped_lock l{ initLock };
		if (initCount == 0 && enet_initialize() != 0) {
			return false;
		}
		++initCount;
		return true;
	}

	void Shutdown()
	{
		std::scoped_lock l{ initLock };
		if (initCount > 0 && --initCount == 0) {
			enet_deinitialize();
		}
	}

	void SendRaw(ENetPeer* a_peer, std::uint8_t a_channel, std::span<const std::uint8_t> a_data, bool a_reliable)
	{
		const auto packet = enet_packet_create(a_data.data(), a_data.size(), a_reliable ? ENET_PACKET_FLAG_RELIABLE : 0);
		if (!packet) {
			return;
		}
		if (enet_peer_send(a_peer, a_channel, packet) != 0) {
			enet_packet_destroy(packet);
		}
	}

	void Send(ENetPeer* a_peer, SecureLink::Link& a_link, std::span<const std::uint8_t> a_data, bool a_reliable)
	{
		const auto channel = a_reliable ? Protocol::CHANNEL_RELIABLE : Protocol::CHANNEL_STATE;
		// One buffer per thread, reused: sealing allocates nothing once it has grown to the largest packet (ENet copies it).
		thread_local std::vector<std::uint8_t> sealed;
		if (a_link.Seal(channel, a_data, sealed)) {
			SendRaw(a_peer, channel, sealed, a_reliable);
		}
	}

	std::size_t QueuedReliable(ENetPeer* a_peer)
	{
		std::size_t bytes = a_peer->reliableDataInTransit;
		for (auto node = enet_list_begin(&a_peer->outgoingSendReliableCommands); node != enet_list_end(&a_peer->outgoingSendReliableCommands); node = enet_list_next(node)) {
			bytes += reinterpret_cast<const ENetOutgoingCommand*>(node)->fragmentLength;  // as ENet reads its own list: the node comes first
		}
		return bytes;
	}

	bool SplitAddress(std::string_view a_hostAndPort, std::uint16_t a_defaultPort, std::string& a_host, std::uint16_t& a_port)
	{
		a_host = a_hostAndPort;
		a_port = a_defaultPort;

		// "host:port", but leave bare IPv6-looking strings alone.
		if (const auto colon = a_host.rfind(':'); colon != std::string::npos && a_host.find(':') == colon) {
			const auto    portStr = a_host.substr(colon + 1);
			std::uint16_t parsed{};
			const auto [ptr, ec] = std::from_chars(portStr.data(), portStr.data() + portStr.size(), parsed);
			if (ec != std::errc{} || ptr != portStr.data() + portStr.size() || parsed == 0) {
				return false;
			}
			a_port = parsed;
			a_host.resize(colon);
		}
		return !a_host.empty();
	}

	bool ResolveAddress(const std::string& a_hostAndPort, std::uint16_t a_defaultPort, ENetAddress& a_out)
	{
		std::string   host;
		std::uint16_t port{};
		if (!SplitAddress(a_hostAndPort, a_defaultPort, host, port) || enet_address_set_host(&a_out, host.c_str()) != 0) {
			return false;
		}
		a_out.port = port;
		return true;
	}
}
