#pragma once

#include "game/EmoteRules.h"

#include <cstdint>
#include <string>

namespace RE
{
	class PlayerCharacter;
}

// The emotes that play files of the game's own: gestures, and poses held until our player moves (docs/DESIGN.md, EmoteRules.h).
// Together.cpp hands its words on to here, so nothing else calls the lower half. Main thread only.
//
// Our player keeps their controls, as in a hug: moving, a hit, a drawn weapon, a menu or going down ends it at once.
namespace Emotes
{
	// From the list: begins it, in place of the one our player is in.
	void Play(EmoteRules::Emote a_emote);
	// Whether our player is in one.
	[[nodiscard]] bool Ours();
	// The key, or the list: a pose ends by its way out.
	void Leave();

	// ---- from Together --------------------------------------------------------------------------------------------------

	void Frame(RE::PlayerCharacter* a_player);
	// Ends ours at once (a hug begins, a save comes, the session ends).
	void Stop(const char* a_why);
	// A friend's figure: false if the action is none of these.
	bool Show(std::uint32_t a_player, std::uint8_t a_action);
	// Whether a friend's figure is in one.
	[[nodiscard]] bool On(std::uint32_t a_player);
	// The figure is wanted for something else, or its player left: nothing more is done to it.
	void Forget(std::uint32_t a_player);
	void Clear();  // every figure, and ours without touching our player (another world)

	[[nodiscard]] std::string Describe();
}
