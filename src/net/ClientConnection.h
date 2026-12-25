#pragma once

#include "net/ConnectionFailure.h"

// A connection from this game to the session server, over ENet (NetClient) or Steam (SteamClient).
// The network runs on a background thread so the connection stays alive through loading screens;
// the game thread exchanges packets through queues.
class ClientConnection
{
public:
	enum class Status
	{
		kDisconnected,
		kConnecting,
		kConnected,  // transport is up; the server may still reject the Hello
	};

	// Why a connection ended before or after it was up (net/ConnectionFailure.h).
	using Failure = ConnectionFailure;

	struct Event
	{
		enum class Type
		{
			kConnected,
			kDisconnected,
			kPacket,
		};

		Type                      type;
		std::vector<std::uint8_t> data;
		Failure                   failure = Failure::kNone;  // with kDisconnected: why the connection ended, when it was not by our own Disconnect
	};

	ClientConnection() = default;
	virtual ~ClientConnection() = default;  // derived classes call Disconnect() in their destructors

	ClientConnection(const ClientConnection&) = delete;
	ClientConnection& operator=(const ClientConnection&) = delete;

	// Starts connecting in the background. Returns false if networking can't start.
	bool Connect(const std::string& a_address, std::uint16_t a_defaultPort)
	{
		Disconnect();
		{
			// Events of an earlier connection stay in the inbox until polled.
			std::scoped_lock l{ queueLock };
			outbox.clear();
		}
		stopRequested = false;
		transportQueued = -1;
		status = Status::kConnecting;
		SetChannelBinding({});
		thread = std::thread([this, a_address, a_defaultPort] { Run(a_address, a_defaultPort); });
		// Not the address: it is a Steam account or someone's IP, and this repeats every few seconds while
		// the host is gone. The transport's own lines say who it reached (by alias).
		REX::INFO("Connection: connecting ({})", a_address.starts_with("steam:") ? "steam" : "udp");
		return true;
	}

	void Disconnect()
	{
		if (!thread.joinable()) {
			return;
		}
		stopRequested = true;
		thread.join();
		status = Status::kDisconnected;
	}

	void Send(std::vector<std::uint8_t> a_data, bool a_reliable)
	{
		if (status != Status::kConnected) {
			return;
		}
		std::scoped_lock l{ queueLock };
		outbox.push_back({ std::move(a_data), a_reliable });
	}

	// Returns all events received since the last call. Call from the game thread.
	std::vector<Event> Poll()
	{
		std::scoped_lock l{ queueLock };
		return std::exchange(inbox, {});
	}

	[[nodiscard]] Status GetStatus() const { return status; }

	// Whether the network thread should keep count of what is still on its way (it asks the transport for it only then).
	void WatchQueue(bool a_on) { queueWatched = a_on; }

	// Bytes sent reliably that the other side hasn't confirmed, those the network thread hasn't taken yet among them; none
	// while not watched, or when the transport can't say. For what may wait until play's own messages are through.
	[[nodiscard]] std::optional<std::size_t> QueuedReliable()
	{
		const auto there = transportQueued.load();
		if (!queueWatched || there < 0) {
			return std::nullopt;
		}
		std::scoped_lock l{ queueLock };
		auto             bytes = static_cast<std::size_t>(there);
		for (const auto& packet : outbox) {
			bytes += packet.reliable ? packet.data.size() : 0;
		}
		return bytes;
	}

	// What names this connection to both ends (the encrypted link's channel binding over UDP, common/SecureLink.h), or
	// empty (Steam, or not up yet). The password's answer is tied to it (common/JoinProof.h).
	[[nodiscard]] std::vector<std::uint8_t> ChannelBinding() const
	{
		std::scoped_lock l{ bindingLock };
		return binding;
	}

protected:
	struct Outgoing
	{
		std::vector<std::uint8_t> data;
		bool                      reliable;
	};

	// The background thread. Runs until stopRequested is set or the connection ends, and must
	// push kDisconnected (and set status) when it returns.
	virtual void Run(std::string a_address, std::uint16_t a_defaultPort) = 0;

	std::vector<Outgoing> TakeOutgoing()
	{
		std::scoped_lock l{ queueLock };
		return std::exchange(outbox, {});
	}

	void Push(Event a_event)
	{
		std::scoped_lock l{ queueLock };
		inbox.push_back(std::move(a_event));
	}

	// Set by the background thread before it says kConnected.
	void SetChannelBinding(std::vector<std::uint8_t> a_binding)
	{
		std::scoped_lock l{ bindingLock };
		binding = std::move(a_binding);
	}

	// For the background thread: whether to count, and what it counted (none: the transport can't say).
	[[nodiscard]] bool QueueWatched() const { return queueWatched; }
	void               SetQueued(std::optional<std::size_t> a_bytes) { transportQueued = a_bytes ? static_cast<std::int64_t>(*a_bytes) : -1; }

	void Finish(Failure a_failure = Failure::kNone)
	{
		status = Status::kDisconnected;
		Push({ Event::Type::kDisconnected, {}, a_failure });
	}

	std::atomic<bool>   stopRequested{ false };
	std::atomic<Status> status{ Status::kDisconnected };

private:
	std::thread           thread;
	std::mutex            queueLock;
	std::vector<Outgoing> outbox;
	std::vector<Event>    inbox;
	mutable std::mutex        bindingLock;
	std::vector<std::uint8_t> binding;
	std::atomic<bool>         queueWatched{ false };
	std::atomic<std::int64_t> transportQueued{ -1 };  // -1: not known
};
