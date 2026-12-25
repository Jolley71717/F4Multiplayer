#pragma once

#include "Protocol.h"

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

// Giving a friend beside us an item directly: the engine of TradeBook.h (which holds the rules). Our player's E on a
// friend's stand-in opens the game's own container window on an empty container of ours with the friend's name on it. The
// container is made for the window, out of sight below our player, and goes as it closes, empty: it is never saved, and no
// other system of ours takes it for a container of the world (IsBox).
//
// Main thread only, but for the entry points that say otherwise.
namespace Trades
{
	// ---- the session (Session.cpp) ------------------------------------------------------------------------

	void OnWelcome(std::uint32_t a_playerId);
	void OnTrade(const Protocol::Trade& a_trade);
	// False: no trade we know of (Drops' to handle).
	bool OnGone(const Protocol::DropGone& a_gone);

	// Every frame while welcomed and in the game.
	void Frame();
	// Every frame in the game with no session: a container that wouldn't empty as the session ended is asked again.
	void Settle();

	std::vector<std::vector<std::uint8_t>> TakeOutgoing();

	// Before a save or a load, and before a move of our player (a door, a fast travel): the window closes, what is in it goes
	// back into our player's inventory, and the container goes. Nothing is given.
	void CloseNow(std::string_view a_why);
	// Every frame from TextureWait's hook, as Drops::BeforeMove: CloseNow if the call will move our player.
	void BeforeMove();

	void OnGameLoaded();

	// The session ended.
	void Reset();

	// ---- the press on a friend (Puppets.cpp) -----------------------------------------------------------------

	// Our player's E on the stand-in, with no door meant behind it: the window opens with that friend. False: not now.
	bool OpenWith(std::uint32_t a_standIn);
	// Any thread: a press on that stand-in would open the window (the prompt says so only then).
	[[nodiscard]] bool Offers(std::uint32_t a_standIn);

	// ---- the container (any thread) ----------------------------------------------------------------------------

	// Whether this thread is making one of our own inventory changes (WorldSync's and QuestRewards' watches leave them out).
	[[nodiscard]] bool Applying();
	// The reference is our container (the last one made, too).
	[[nodiscard]] bool IsBox(std::uint32_t a_ref);
	[[nodiscard]] bool IsBox(RE::ObjectRefHandle a_ref);
	// a_move, a move of the container menu's between our player and a_ref, made if it may be: into or out of our container
	// only while its window is open, and never while its things go back to our player. 0: refused.
	std::uint32_t Move(RE::ObjectRefHandle a_ref, const std::function<std::uint32_t()>& a_move);

	// At load: the container menu shows our player's own caps while its container is ours (the game leaves them out).
	void Install();

	// ---- the menu ------------------------------------------------------------------------------------------------

	// What our player gave that still waits: how many things, by friend; their name (kept for one who left; may be empty);
	// and taking it back.
	[[nodiscard]] std::map<std::uint32_t, std::size_t> Waits();
	[[nodiscard]] std::string                          NameOf(std::uint32_t a_friend);
	void                                               TakeBack(std::uint32_t a_friend);

	// For `net status`.
	[[nodiscard]] std::string Describe();

	// The dev channel's `trade`: status; `open <player id>`; `close`; `back <player id>`.
	[[nodiscard]] std::string Command(std::string_view a_args);
}
