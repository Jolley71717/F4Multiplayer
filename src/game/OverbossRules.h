#pragma once

#include <chrono>
#include <cmath>
#include <cstdint>
#include <optional>

// Nuka-World's Gauntlet and its last fight, Overboss Colter in the Cola-Cars arena, for every player who is there
// (GitHub #1257). The story's quest DLC04MQ01 is shared, but the hidden DLC04MQ01Gauntlet that runs the place is each game's
// own: its stages spring traps and shut gates behind the one player who walked in, so sharing them would lock a friend in or
// out. What a friend needs of it follows from the shared quest's stages, and is worked out here in each game by itself.
// Only his shield is told, by the game that runs him. Kept free of the game so it can be tested (Overboss.cpp reads and acts).
namespace OverbossRules
{
	using Clock = std::chrono::steady_clock;

	// Form ids in DLCNukaWorld.esm.
	inline constexpr std::uint32_t STORY = 0x000801;            // DLC04MQ01, shared with the story
	inline constexpr std::uint32_t GAUNTLET = 0x00A549;         // DLC04MQ01Gauntlet, each game's own
	inline constexpr std::uint32_t BOSS = 0x00A52F;             // Colter
	inline constexpr std::uint32_t CELL = 0x00805B;             // DLC04ColaCars01: the overlook, the locker room and the arena
	inline constexpr std::uint32_t GUN_REF = 0x00A558;          // the one Thirst Zapper placed in the locker room
	inline constexpr std::uint32_t GUN = 0x007BC8;              // its weapon, the script's hit filter
	inline constexpr std::uint32_t WATER = 0x02BDC5;            // the explosion of its shot, what a friend's game reports
	inline constexpr std::uint32_t SHIELD = 0x00A469;           // actor value: 0 shield up, 1 down
	inline constexpr std::uint32_t DISCHARGES[] = { 0x00A54E, 0x00A551, 0x00A550 };  // the short circuit's scenes (three hits, two hits, one while the shield is half down: that is a timer alone and ends by itself)

	// Stages of the story's quest, set by the Gauntlet's own.
	inline constexpr std::uint16_t STORY_GUN = 550;     // someone took the gun (Gauntlet 1250)
	inline constexpr std::uint16_t STORY_FIGHT = 710;   // the fight is on (1520)
	inline constexpr std::uint16_t STORY_KILLED = 800;  // he is dead (2000)
	inline constexpr std::uint16_t STORY_OPEN = 820;    // Gage has unlocked the way out
	// Stages of the Gauntlet's.
	inline constexpr std::uint16_t GUN_TAKEN = 1250;  // our player took it
	inline constexpr std::uint16_t READY = 1500;      // the speech is over: the shield's script listens, the ghosting is off (story 700)
	inline constexpr std::uint16_t FIGHT = 1520;      // he is made aggressive and sent at this game's player. Moves nobody, shuts nothing
	inline constexpr std::uint16_t KILLED = 2000;     // the fight's timers and music end, and the gate no longer shuts behind anyone
	inline constexpr std::uint16_t DOORS = 2020;      // every gate of the arena opens

	struct Stages
	{
		bool running = false;  // the Gauntlet's quest runs in this game
		bool friendIn = false;  // a friend is on their feet in the arena
		bool storyGun = false;
		bool storyFight = false;
		bool storyKilled = false;
		bool storyOpen = false;
		bool gunTaken = false;
		bool ready = false;
		bool fight = false;
		bool killed = false;
		bool doors = false;
	};

	// The Gauntlet's stage to set here next, from what the shared quest says a friend's game has done. A friend seen in the arena
	// starts the fight as the story's 710 does: theirs is not reported when they step in within moments of a friend's 700, while the
	// speech or Red Eye's announcement still plays (StageLog::QuickSteps, Drop::kScene). The fight only with our
	// player in the building: its arena music plays wherever they are, and he is not loaded elsewhere. The death and the doors
	// wherever they are, so nobody who comes later is shut in by the gate.
	[[nodiscard]] constexpr std::optional<std::uint16_t> Next(const Stages& a_stages, bool a_inCell)
	{
		if (!a_stages.running) {
			return std::nullopt;
		}
		if (a_stages.storyKilled) {
			if (!a_stages.killed) {
				return KILLED;
			}
			return a_stages.storyOpen && !a_stages.doors ? std::optional{ DOORS } : std::nullopt;
		}
		if ((a_stages.storyFight || a_stages.friendIn) && a_stages.ready && !a_stages.fight && !a_stages.killed && a_inCell) {
			return FIGHT;
		}
		return std::nullopt;
	}

	[[nodiscard]] constexpr bool FightOn(const Stages& a_stages)
	{
		return a_stages.running && a_stages.fight && !a_stages.killed && !a_stages.storyKilled;
	}

	struct GunFacts
	{
		bool inCell = false;  // our player is in the building
		bool up = false;      // alive and on their feet
		bool lying = false;   // our game's own gun still lies in the world
		bool holds = false;   // our player has one already, whoever's
	};

	// Whether our player is handed the gun that lies in their own game: a friend took theirs, which ends the step that says to
	// take it for everybody. Stage 1250 is set by our player's own taking and saved, so it comes once, and a gun they dropped
	// since stays dropped. Its script fills in the water ammunition as it reaches them (up to 999, never above).
	[[nodiscard]] constexpr bool GunDue(const Stages& a_stages, const GunFacts& a_facts)
	{
		return a_stages.running && a_stages.storyGun && !a_stages.gunTaken && !a_stages.killed && !a_stages.storyKilled &&
		       a_facts.inCell && a_facts.up && a_facts.lying && !a_facts.holds;
	}

	struct Spot
	{
		float x = 0;
		float y = 0;
		float z = 0;
	};

	// Past the challengers' gate (x -910) and clear of the locker room and the overlook, which lie south of the arena in the same
	// cell and nearer to him than its far end.
	[[nodiscard]] constexpr bool InArena(const Spot& a_spot)
	{
		return a_spot.x < -900.0f && a_spot.y > -1152.0f;
	}

	// Whom he is sent at in the game that runs him. His fight stage sends him at that game's own player only, and a friend's
	// stand-in is neutral to him (raiders and the player have no quarrel until one is made), so he never looked at anyone else.
	[[nodiscard]] constexpr bool Targeted(bool a_sameCell, bool a_up, const Spot& a_spot)
	{
		return a_sameCell && a_up && InArena(a_spot);
	}

	// A friend's water shot that burst at a_burst hit him, standing at a_boss here: his body in power armor, and what he may have
	// walked since their game saw it.
	inline constexpr float HIT_AROUND = 160.0f;
	inline constexpr float HIT_BELOW = 60.0f;
	inline constexpr float HIT_ABOVE = 240.0f;
	[[nodiscard]] inline bool WaterHit(const Spot& a_burst, const Spot& a_boss)
	{
		const float up = a_burst.z - a_boss.z;
		return std::hypot(a_burst.x - a_boss.x, a_burst.y - a_boss.y) <= HIT_AROUND && up >= -HIT_BELOW && up <= HIT_ABOVE;
	}

	// The shield is the script's own in each game: it counts the water hits against the clock and comes back with his steps, so
	// a hit one game missed left it up there and down elsewhere (rig, 2026-12-25). While it is up the script makes his base
	// invulnerable, and neither bullets nor a kill told by a friend's game touch him (the console's kill, +5C03D0, ID 2204420,
	// asks +C93640, ID 2230154, first and does nothing for one that is). So the game that runs him says where it stands and the copies follow.
	inline constexpr float SHIELD_STEP = 0.1f;                              // a change in its value worth a word
	inline constexpr auto  SHIELD_AGAIN = std::chrono::seconds{ 3 };        // said again, for who came since
	inline constexpr auto  SHIELD_KEPT = std::chrono::seconds{ 10 };        // a word older than this holds no more
	inline constexpr auto  SHIELD_APART = std::chrono::milliseconds{ 1500 };  // up in one and down in the other: the same shot's scenes may end this far apart
	inline constexpr auto  SHIELD_CALLS = std::chrono::seconds{ 1 };        // between two calls of the script, which runs later
	inline constexpr float SHIELD_LAG = 0.3f;                               // ours has come back this much further than theirs

	class ShieldSay
	{
	public:
		// Whether a_value is to be said now.
		[[nodiscard]] bool Due(float a_value, Clock::time_point a_now)
		{
			if (said && (*said > 0.0f) == (a_value > 0.0f) && std::abs(*said - a_value) < SHIELD_STEP && a_now - at < SHIELD_AGAIN) {
				return false;
			}
			said = a_value;
			at = a_now;
			return true;
		}
		void Forget() { said.reset(); }

	private:
		std::optional<float> said;
		Clock::time_point    at{};
	};

	class ShieldFollower
	{
	public:
		void Hear(float a_value, Clock::time_point a_now)
		{
			theirs = a_value;
			heard = a_now;
		}
		void Forget() { *this = {}; }

		// What our script's SetRaiderOverbossResistanceMult is to be called with now, or none: above 0 it takes the shield down
		// (value 1), else it is added to the value, which at 0 puts the shield up. Both with all that goes with it.
		[[nodiscard]] std::optional<float> Step(float a_ours, Clock::time_point a_now)
		{
			if (!theirs || a_now - heard > SHIELD_KEPT) {
				apart.reset();
				return std::nullopt;
			}
			const bool down = *theirs > 0.0f;
			if (down == (a_ours > 0.0f)) {
				apart.reset();
			} else if (!apart) {
				apart = a_now;
			}
			if (a_now < next) {
				return std::nullopt;
			}
			std::optional<float> call;
			if (apart) {
				// Down there and up here is followed at once: he can be hurt for a few seconds only (rig, 2026-12-25), and it does
				// no harm if the script here comes to the same a moment later. Not in its last bit, when ours is just ahead of it.
				if (*theirs > SHIELD_LAG || a_now - *apart >= SHIELD_APART) {
					call = down ? 1.0f : -100.0f;
				}
			} else if (down && *theirs > a_ours + SHIELD_LAG) {
				call = 1.0f;
			} else if (down && *theirs < a_ours - SHIELD_STEP) {
				call = *theirs - a_ours;
			}
			if (call) {
				next = a_now + SHIELD_CALLS;
			}
			return call;
		}

	private:
		std::optional<float>             theirs;
		Clock::time_point                heard{};
		std::optional<Clock::time_point> apart;  // since when it is up in one and down in the other
		Clock::time_point                next{};
	};

	// The short circuit's scene in a game that has only a copy of him. Its timers drop the shield (2.8 s in all, in its last phase),
	// but its end waits for a package he runs, and a copy runs none. The script listens for the next hit only from that end, so the
	// scene is stopped here, which runs its end as any other.
	inline constexpr std::uint32_t LAST_PHASE = 3;
	inline constexpr auto          SCENE_LENGTH = std::chrono::seconds{ 4 };
	inline constexpr auto          SCENE_STUCK = std::chrono::seconds{ 10 };  // whatever phase it is in
	[[nodiscard]] constexpr bool EndsScene(bool a_copy, std::uint32_t a_phase, Clock::duration a_played)
	{
		return a_copy && ((a_phase >= LAST_PHASE && a_played >= SCENE_LENGTH) || a_played >= SCENE_STUCK);
	}
}
