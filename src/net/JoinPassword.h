#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <utility>

// The password a player typed for a join by address (the menu's "Type the host's password"). Kept in memory only, for the
// address it was typed for: it answers that server's password challenge and no other's, and is never written to the ini
// or the log. Once that server says an answer made from it is wrong it is forgotten, so the game's own tries again (every
// minute while the menu asks) answer with nothing typed, which the server refuses without counting it as a guess, and a
// wrong password left behind never makes the player's address wait longer and longer. Free of the game, to be tested.
class JoinPassword
{
public:
	void Set(std::string a_password, std::string a_address)
	{
		password = std::move(a_password);
		address = std::move(a_address);
	}

	// What answers a_address's challenge: what was typed for it, else nothing ("").
	[[nodiscard]] std::string For(std::string_view a_address) const { return address == a_address ? password : std::string{}; }

	// An answer to a_address's challenge went out, made from For(a_address).
	void Answered(std::string_view a_address) { tried = For(a_address); }

	// The server said the last answer was wrong: what it was made from is forgotten, unless the player has typed another
	// since (that one hasn't been tried yet).
	void OnWrong()
	{
		if (tried && !tried->empty() && *tried == password) {
			password.clear();
		}
		tried.reset();
	}

	// The server at a_address let us in without asking for a password: the one typed for it is forgotten, so the player's
	// next join goes without one.
	void NotAsked(std::string_view a_address)
	{
		if (address == a_address) {
			password.clear();
			tried.reset();
		}
	}

private:
	std::string                password;
	std::string                address;
	std::optional<std::string> tried;  // what the last answer was made from, until the server's word on it
};
