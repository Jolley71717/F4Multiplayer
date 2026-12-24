#pragma once

#include "Background.h"

#include <optional>

// bKillCamera = false: the game's kill camera, its slow motion view of a kill or of our own death, doesn't start in a
// session. The player's own switch. Two settings of the game's keep it away, both read at the moment it would start one:
//
//   bVATSDisable:VATS      the gate (+E5E820, ID 2237224) every kill camera outside VATS passes first: after an attack of
//                          our player's (+E58C70, ID 2237187) and after a shot of theirs (+E590F0). On, there is none.
//   bVATSPlayerDeath:VATS  the one of our own player's death (+E59940, ID 2237190, from the engine's kill). Off, none.
//
// Neither is asked by VATS itself: its menu's accept starts the playback that also fires the queued shots, and that stays.
// Out of the session, or with the switch turned on again, both are back as the player had them. No game needed: tested.
namespace KillCamera
{
	inline constexpr const char* DISABLE = "bVATSDisable:VATS";
	inline constexpr const char* PLAYER_DEATH = "bVATSPlayerDeath:VATS";

	// The game's two settings.
	struct Settings
	{
		bool disable = false;
		bool playerDeath = true;

		bool operator==(const Settings&) const = default;
	};

	class Switches
	{
	public:
		// a_on: bKillCamera; a_now: the game's settings now. What to set them to, or nothing to leave both as they are.
		std::optional<Settings> Update(bool a_on, bool a_session, const Settings& a_now)
		{
			const Settings set{ disable.Update(!a_on, a_session, a_now.disable).value_or(a_now.disable),
				playerDeath.Update(!a_on, a_session, a_now.playerDeath).value_or(a_now.playerDeath) };
			return set == a_now ? std::nullopt : std::optional{ set };
		}

	private:
		Background::Switch disable{ true };
		Background::Switch playerDeath{ false };
	};
}
