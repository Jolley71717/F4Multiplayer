#pragma once

#include <chrono>
#include <cstdint>

// Which scene the game may put our player in (Dialogue.cpp's hook on the player's SetCurrentScene). Kept free of the game so
// it can be tested (tests/TalkSceneTests.cpp).
//
// While a conversation is open, the manager's update (+BAF9C0, ID 2227151) looks at the reference under the crosshair. When
// that one is in a scene without the player-dialogue flag, it gives our player that scene, every frame until they have it: two
// residents chatting in the street behind the NPC our player talks to are enough. The dialogue menu takes input only while a
// player-dialogue action runs in the player's own scene (+639680, ID 2206872), and such a scene has none, so the menu stood
// there with no choices and no way out until the stall guard ended it (StalledDialogue.h).
//
// So in a session a scene that is no player dialogue and has no part for our player is refused: they keep the scene they are
// in. A scene that has them in its cast is given to them by its own start (+639FE0, ID 2206886) through the same slot, flagged
// or not, and goes through.
namespace TalkScene
{
	struct Facts
	{
		bool scene = false;           // there is one: none takes the player out of the one they are in
		bool session = false;         // in a session, and not in the game's opening
		bool playerDialogue = false;  // the scene's player-dialogue flag, its template's if it has one
		bool castsPlayer = false;     // one of its actors' aliases holds our player, or that can't be told
	};

	[[nodiscard]] constexpr bool Refuse(const Facts& a_facts)
	{
		return a_facts.scene && a_facts.session && !a_facts.playerDialogue && !a_facts.castsPlayer;
	}

	// A flag of a scene, from the last template down its chain, as the engine reads it.
	template <class Scene>
	[[nodiscard]] constexpr bool HasFlag(const Scene* a_scene, std::uint32_t a_bit)
	{
		while (a_scene->templateScene) {
			a_scene = a_scene->templateScene;
		}
		return (a_scene->flags >> a_bit & 1) != 0;
	}

	// The refusals, counted once per stretch: the manager asks again every frame while the crosshair stays there.
	class Refusals
	{
	public:
		using Clock = std::chrono::steady_clock;

		static constexpr auto          AGAIN = std::chrono::seconds(2);  // not asked for this long: the next one is a new one
		static constexpr std::uint32_t MAX_LOGGED = 10;                  // this many of a run are named in the log

		// Our player was refused a_scene. True when it is to be logged.
		bool Add(std::uint32_t a_scene, Clock::time_point a_now)
		{
			const bool same = total != 0 && a_scene == scene && a_now - last < AGAIN;
			scene = a_scene;
			last = a_now;
			if (same) {
				return false;
			}
			return ++total <= MAX_LOGGED;
		}

		[[nodiscard]] std::uint32_t Total() const { return total; }

	private:
		std::uint32_t     scene = 0;
		std::uint32_t     total = 0;
		Clock::time_point last{};
	};
}
