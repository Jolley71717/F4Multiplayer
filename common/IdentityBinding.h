#pragma once

#include <cstdint>
#include <random>

// Which Steam account each returning player's identity is kept for. A game says hello with its identity (net/Identity.h:
// 64 random bits from the player's own file), and the session gives a known identity back its player ID, and with it the
// character, inventory and everything saved under that ID. Over Steam the server also knows the account the hello came
// over (ServerTransport::Identity), which a client can't choose: the first account to use an identity in a session keeps
// it, and the same identity from another account is refused. An identity from a session saved before accounts were kept
// (or first used by address) is unbound, and is bound to the first Steam account that uses it.
//
// A join by address has no account to go by and is decided as before: the address connection's encryption keeps its
// identity off the wire, and guessing one means guessing 64 random bits. (A host's game hosting over Steam takes address
// joins only from its own machine.)
//
// The session file keeps an account only as a salted hash (Hash), as the ban list does: never a Steam ID.
namespace IdentityBinding
{
	enum class Verdict
	{
		kNew,      // the session doesn't know the identity: a new player ID (bound to the account, if there is one)
		kReturns,  // their player ID back
		kBinds,    // their player ID back, and the identity is bound to this account from now on
		kRefused,  // the identity is another account's: nothing given, nothing changed
	};

	// a_known: the session has a player ID for the identity. a_bound: the hash of the account it is bound to (0: none).
	// a_account: the hash of the account the hello came over (0: none, a join by address or from this machine).
	[[nodiscard]] constexpr Verdict Decide(bool a_known, std::uint64_t a_bound, std::uint64_t a_account)
	{
		if (!a_known) {
			return Verdict::kNew;
		}
		if (a_account == 0 || a_bound == a_account) {
			return Verdict::kReturns;
		}
		return a_bound == 0 ? Verdict::kBinds : Verdict::kRefused;
	}

	[[nodiscard]] constexpr std::uint64_t Mix(std::uint64_t a_x)
	{
		a_x ^= a_x >> 30;
		a_x *= 0xBF58476D1CE4E5B9ull;
		a_x ^= a_x >> 27;
		a_x *= 0x94D049BB133111EBull;
		a_x ^= a_x >> 31;
		return a_x;
	}

	// The account's hash under a session's salt; 0 for no account, never 0 for one.
	[[nodiscard]] constexpr std::uint64_t Hash(std::uint64_t a_salt, std::uint64_t a_account)
	{
		if (a_account == 0) {
			return 0;
		}
		const auto hash = Mix(Mix(a_account ^ a_salt) ^ (a_salt + 'a'));
		return hash ? hash : 1;
	}

	// A session's salt: random, never 0.
	[[nodiscard]] inline std::uint64_t NewSalt()
	{
		std::random_device rd;
		std::uint64_t      salt = 0;
		while (salt == 0) {
			salt = (static_cast<std::uint64_t>(rd()) << 32) | rd();
		}
		return salt;
	}
}
