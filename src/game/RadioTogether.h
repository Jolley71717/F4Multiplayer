#pragma once

#include "Protocol.h"

#include <cstdint>
#include <string>
#include <vector>

// The radio everyone hears together, in the game: what our player's stations play is looked at and told, and a friend's song or
// DJ line is played in its place on a station somebody else leads (RadioShare.h decides, RadioHold and RadioLayout do it). The
// host's bSharedRadio is the server's to keep: with it off nobody leads and every game plays its own. Main thread only.
namespace RadioTogether
{
	// Once a frame, in a session and with the world there. a_paused: a menu has our game stopped.
	void Frame(bool a_paused);

	[[nodiscard]] std::vector<std::vector<std::uint8_t>> TakeOutgoing();

	// The server's word on a station. Touches nothing of the world, so it may come at any time, a load too.
	void OnWord(const Protocol::RadioState& a_word);

	void BeforeLoad();
	void Reset();  // the session is over: every station is our own again

	// Dev: the output model (a sound output's form ID: how far it is heard) of friends' Pip-Boy radios, to try by ear.
	[[nodiscard]] std::string SetFriendSound(std::uint32_t a_output);

	// RemotePlayers is about to delete a stand-in (the reference's handle), still in the world: if it plays a friend's radio, that goes first.
	void BeforeStandInDeleted(std::uint32_t a_handle);

	// Dev: each station we know of, who leads it and what we do with it.
	[[nodiscard]] std::string Describe();
}
