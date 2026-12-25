#pragma once

#include <cstdint>
#include <span>
#include <string_view>
#include <string>
#include <vector>

#include <enet/enet.h>

#include "SecureLink.h"

// Small helpers around ENet shared by the server, the game client and tools.
namespace Net
{
	// Reference-counted enet_initialize/enet_deinitialize, so the plugin can host a server
	// and run a client in the same process.
	bool Initialize();
	void Shutdown();

	// Sends a packet as it is on a_channel: only a link's own packets (its handshake, a refusal) go unsealed.
	void SendRaw(ENetPeer* a_peer, std::uint8_t a_channel, std::span<const std::uint8_t> a_data, bool a_reliable);

	// Sends a packet sealed by a_link (common/SecureLink.h) on the reliable channel or the unreliable state channel.
	// Nothing is sent while the link isn't open.
	void Send(ENetPeer* a_peer, SecureLink::Link& a_link, std::span<const std::uint8_t> a_data, bool a_reliable);

	// Bytes of reliable packets a_peer hasn't acknowledged yet: on the wire, and waiting for room on it.
	std::size_t QueuedReliable(ENetPeer* a_peer);

	// Splits "host" or "host:port" (exactly one colon means a port; a port of 0 or not a number fails, so does an empty host).
	// Pure: no lookup.
	bool SplitAddress(std::string_view a_hostAndPort, std::uint16_t a_defaultPort, std::string& a_host, std::uint16_t& a_port);

	// Resolves "host" or "host:port". Returns false if the host can't be resolved.
	bool ResolveAddress(const std::string& a_hostAndPort, std::uint16_t a_defaultPort, ENetAddress& a_out);
}
