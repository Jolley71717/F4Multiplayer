#pragma once

#include "Protocol.h"

// What each side reads from a connection before the welcome. Anyone who can reach a forwarded port (join by address,
// F4MPServer.exe) can send any message, so only what the join itself needs is looked at before it: everything else is
// dropped unread, whatever its handler would do with it. The server's handlers check the welcome on their own too; this
// keeps one that forgets it from being reachable.
namespace WelcomeGate
{
	// The server reads only a hello from a connection that isn't in the session yet (an answer to the password challenge
	// is a hello again).
	[[nodiscard]] constexpr bool ServerReads(Protocol::MessageType a_type)
	{
		return a_type == Protocol::MessageType::kHello;
	}

	// What a player's game sends on its own while it waits for its welcome (the host's answer can take a minute): dropped
	// like the rest, but expected, so not counted as anything strange.
	[[nodiscard]] constexpr bool ServerExpects(Protocol::MessageType a_type)
	{
		return a_type == Protocol::MessageType::kHeartbeat;
	}

	// A player's game reads only what the server says about its hello before the welcome: the challenge, the server's
	// own proof of the password, the wait for the host, a refusal (with the session's load order ahead of it), a removal, and the plugin table and welcome themselves.
	[[nodiscard]] constexpr bool ClientReads(Protocol::MessageType a_type)
	{
		using MT = Protocol::MessageType;
		switch (a_type) {
		case MT::kWelcome:
		case MT::kPluginTable:
		case MT::kLoadOrder:
		case MT::kReject:
		case MT::kChallenge:
		case MT::kPasswordProof:
		case MT::kJoinWait:
		case MT::kRemoved:
			return true;
		default:
			return false;
		}
	}
}
