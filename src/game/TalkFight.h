#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <span>
#include <unordered_map>

// A friend who fights the people our player is talking to. Kept free of the game so it can be tested
// (tests/TalkFightTests.cpp).
//
// Friends' stages wait while our player is in a talk (SceneHold), however long its menu stays open. That is right for
// nearly every stage, and wrong for one: a stage that turns the very people of the talk on the player. Slag's talk in the
// Saugus Ironworks (DN121's scene 00133D1E) can't be left, only answered. A friend shoots Slag beside us, their game sets
// 450 and the whole room fights them, and in our game the room stood by and went on talking.
//
// The game has its own answer. Each actor of a scene has its behaviour in the scene's record (BGSScene's
// actorProgressionFlags, two bits each for death, combat and dialogue: pause the scene, or end it). An actor that starts to
// fight asks its scene (+CCFD30, ID 2231078, calls +6373B0, ID 2206843): "Combat End" marks the scene to end
// (+6374D0, ID 2206844, bit 0x100000), "Combat Pause" pauses it and closes the menu. The scene's next update ends a marked
// one (+636620, ID 2206836, calls SetSceneActive(false), +6376D0, ID 2206845): its end fragment is queued, and the talk is
// let go as every talk is (+BB0720, ID 2227155: the reset that lets go of the talk's input layer, then the menu closed).
// Papyrus' Scene.Stop sets that same bit (+1119D20, ID 2252269).
//
// So the talk isn't ended by us. The stage is let through it, and the game ends the talk itself once the people of it
// fight, in the same order as in a game played alone: first the stage, then the talk's end. The order matters: the end
// fragment of Eddie Winter's talk (MS07c 009) starts Nick's scene unless 240, the shooting, is done already. The choice the
// player had not made yet is lost, as it is in a game played alone. Only when a person of the talk is hostile to our player
// and the talk still goes on STOP_AFTER later (that person's AI isn't ours to run) is the scene stopped here, by Scene.Stop.
namespace TalkFight
{
	using Clock = std::chrono::steady_clock;

	// How long the facts must hold before the stage goes through the talk: a talk that is ending anyway ends, and the
	// people the talk claimed are ours by then (NpcSync).
	inline constexpr auto GRACE = std::chrono::seconds(2);
	// How long the game has to end the talk itself, and between two stops of ours, MAX_STOPS in all.
	inline constexpr auto STOP_AFTER = std::chrono::seconds(5);
	inline constexpr int  MAX_STOPS = 3;
	// A stage of the quest seen done this soon after such a talk is over was set by the talk's end.
	inline constexpr auto OVER_FOR = std::chrono::seconds(3);

	// What the game does with a scene when this actor of it fights (BGSScene::actorProgressionFlags).
	enum class InCombat : std::uint8_t
	{
		kGoesOn,
		kPauses,
		kEnds,
	};
	// As the engine reads them (+635D00, ID 2206823): bit 2 pauses, bit 3 ends, and a pause is looked at first.
	[[nodiscard]] constexpr InCombat OnCombat(std::uint32_t a_progressionFlags)
	{
		if (a_progressionFlags & (1u << 2)) {
			return InCombat::kPauses;
		}
		return a_progressionFlags & (1u << 3) ? InCombat::kEnds : InCombat::kGoesOn;
	}

	// A stage waiting here of the quest whose scene our player is in.
	struct Stage
	{
		std::uint16_t stage = 0;
		bool          moves = false;        // it moves the player (StageRules::kMoves): never set in a talk
		bool          hostile = false;      // it turns people on the player, who aren't enemies yet
		bool          breaksTalk = false;   // ... among them one whose fight ends or pauses this very scene (OnCombat)
		bool          besideDoer = false;   // the friend who did it is in the session, up, and near our player now
	};

	// The stage the talk is let go for: the first that turns the talk's own people on the player beside the friend who did
	// it. a_stages: the quest's waiting stages in the order they are set. The ones before it go through with it, so none of
	// them may be one that moves the player, or one that turns people on them away from who did it (it would wait on).
	[[nodiscard]] constexpr std::optional<std::uint16_t> StageOf(std::span<const Stage> a_stages)
	{
		for (const auto& stage : a_stages) {
			if (stage.moves || (stage.hostile && !stage.besideDoer)) {
				return std::nullopt;
			}
			if (stage.hostile && stage.breaksTalk) {
				return stage.stage;
			}
		}
		return std::nullopt;
	}

	class Watch
	{
	public:
		// Each poll of play. a_scene: the scene our player is held in (0: none), of a_quest. a_stage: StageOf its quest's
		// waiting stages. Returns the quest whose stages go through the talk now (0: none), GRACE after they first could.
		std::uint32_t Update(std::uint32_t a_scene, std::uint32_t a_quest, std::optional<std::uint16_t> a_stage, Clock::time_point a_now)
		{
			if (a_scene == 0 || a_quest == 0 || !a_stage) {
				scene = 0;
				return 0;
			}
			if (a_scene != scene || *a_stage != stage) {
				scene = a_scene;
				stage = *a_stage;
				since = a_now;
			}
			return a_now - since >= GRACE ? a_quest : 0;
		}

		// A stage was set here. True when it is the one a talk was let go for: the talk is the game's to end now.
		bool Set(std::uint32_t a_quest, std::uint32_t a_throughQuest, std::uint16_t a_stage, Clock::time_point a_now)
		{
			if (scene == 0 || a_quest != a_throughQuest || a_stage != stage) {
				return false;
			}
			broken = scene;
			brokenQuest = a_quest;
			brokenAt = a_now;
			stops = 0;
			scene = 0;
			return true;
		}

		// Whether that talk is stopped now: our player is still in it (a_scene), and a person of it whose fight ends it is
		// hostile to them (a_endsForFight). Without one there is no fight, and the talk goes on.
		bool Stops(std::uint32_t a_scene, bool a_endsForFight, Clock::time_point a_now)
		{
			if (broken == 0) {
				return false;
			}
			if (a_scene != broken) {
				broken = 0;
				overQuest = brokenQuest;
				overAt = a_now;
				return false;
			}
			if (!a_endsForFight || stops >= MAX_STOPS || a_now - brokenAt < STOP_AFTER) {
				return false;
			}
			brokenAt = a_now;
			++stops;
			return true;
		}

		// Whether a talk of this quest that was let go for a fight ended within OVER_FOR: what its end sets is the player's own.
		[[nodiscard]] bool JustOver(std::uint32_t a_quest, Clock::time_point a_now) const { return overQuest != 0 && a_quest == overQuest && a_now - overAt < OVER_FOR; }

		// The scene let go for a fight and not over yet (0: none).
		[[nodiscard]] std::uint32_t Broken() const { return broken; }

		void Clear()
		{
			scene = 0;
			broken = 0;
			overQuest = 0;
		}

	private:
		std::uint32_t     scene = 0;  // the talk being watched, the stage it is let go for, and since when
		std::uint16_t     stage = 0;
		Clock::time_point since{};
		std::uint32_t     broken = 0;  // the talk let go for a fight, of brokenQuest, and when (or when it was last stopped)
		std::uint32_t     brokenQuest = 0;
		Clock::time_point brokenAt{};
		int               stops = 0;
		std::uint32_t     overQuest = 0;  // the quest whose talk ended so last, and when
		Clock::time_point overAt{};
	};

	// The friend who did a stage, as our game sees them now.
	struct Friend
	{
		bool inSession = false;
		bool up = false;        // neither downed nor dead
		bool onTheWay = false;  // our player's teleport to them hasn't landed yet
		bool close = false;     // within StageRules::NEAR_FRIEND of our player
	};
	// Whether our player is beside them, in the same fight.
	[[nodiscard]] constexpr bool Beside(const Friend& a_friend) { return a_friend.inSession && a_friend.up && !a_friend.onTheWay && a_friend.close; }

	// Who did a stage that turns people on the player, for as long as it waits here. "Live" ends StageRules::LIVE_FOR after a
	// stage came, but such a stage can wait far longer (a talk, a menu, its people near), and whether it is set beside the
	// friend who did it is asked when it is set, by where they are then. Forgotten when they leave: another player can get
	// their number.
	class Doers
	{
	public:
		void Came(std::uint64_t a_key, std::uint32_t a_player)
		{
			if (a_player != 0) {
				doers.insert_or_assign(a_key, a_player);
			}
		}
		[[nodiscard]] std::uint32_t Of(std::uint64_t a_key) const
		{
			const auto it = doers.find(a_key);
			return it != doers.end() ? it->second : 0;
		}
		void Left(std::uint32_t a_player)
		{
			std::erase_if(doers, [&](const auto& a_entry) { return a_entry.second == a_player; });
		}
		// Drops the stages a_stillWaiting(key) says no.
		template <class StillWaiting>
		void Keep(StillWaiting a_stillWaiting)
		{
			std::erase_if(doers, [&](const auto& a_entry) { return !a_stillWaiting(a_entry.first); });
		}
		void Clear() { doers.clear(); }

	private:
		std::unordered_map<std::uint64_t, std::uint32_t> doers;
	};
}
