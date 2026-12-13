#pragma once

#include <chrono>
#include <cstdint>

// How long the scene our player is in keeps its NPCs claimed for us (Dialogue::HoldsForClaim, NpcSync's holding: claimed
// every TALK_CLAIM_INTERVAL, which refreshes the server's takeover cooldown each time). After the joiner talked to Arturo,
// the host could neither target nor talk to him for about 18 minutes (rig, 2026-12-08): each talk was ended by `dialogue
// reset`, whose bare reset (+BAEED0, ID 2227138) never walks the player out of the scene, unlike the game's own goodbye
// (MenuTopicManager::SpeakerShutMenu +BB0720, ID 2227155, which Dialogue::End now uses). Left in the scene, our player held
// him, and our claims kept the host's E refused. So a scene keeps its claim CLAIM_FOR past the later of our player entering
// it and the dialogue menu last being up; past that, its NPCs are no longer claimed for it (our game still runs one it runs,
// and hands none off for it: Dialogue::Holds is unchanged). Kept free of the game so it can be tested.
namespace SceneClaim
{
	using Clock = std::chrono::steady_clock;

	constexpr auto CLAIM_FOR = std::chrono::seconds(60);

	class Watch
	{
	public:
		// Every frame: a_scene is our player's scene (0: none), a_menuUp the dialogue menu.
		void Frame(std::uint32_t a_scene, bool a_menuUp, Clock::time_point a_now)
		{
			if (a_scene != scene) {
				scene = a_scene;
				since = a_now;
				capped = false;
			}
			if (a_menuUp) {
				since = a_now;
				capped = false;
			}
		}

		// Whether our player's scene keeps a claim on its NPCs now.
		[[nodiscard]] bool KeepsClaim(Clock::time_point a_now) const { return scene != 0 && a_now - since < CLAIM_FOR; }

		// True the first time the claim is found run out in this stretch of the scene (to say it once).
		bool FirstCapped(Clock::time_point a_now)
		{
			if (scene == 0 || KeepsClaim(a_now) || capped) {
				return false;
			}
			capped = true;
			return true;
		}

		[[nodiscard]] std::uint32_t Scene() const { return scene; }

	private:
		std::uint32_t     scene = 0;
		Clock::time_point since{};
		bool              capped = false;
	};
}
