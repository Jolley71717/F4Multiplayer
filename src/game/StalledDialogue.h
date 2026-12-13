#pragma once

#include <chrono>
#include <cstdint>

// When a conversation that holds our player with no way to answer or leave is ended (Dialogue::Frame). Kept free of the
// game so it can be tested (tests/StalledDialogueTests.cpp).
//
// The dialogue menu takes input (MenuTopicManager::allowInput) only while the player's scene waits for their answer: the
// manager's update (+BAF9C0, ID 2227151) sets it once the scene's current phase holds a running player-dialogue action
// (+639680, ID 2206872), with the menu shown, the speaker's enter-dialogue idle done, the dialogue camera up or the speaker
// in the player's sight (+C96FA0, ID 2230188), and clears it otherwise. With it off, the menu's buttons do nothing but
// skip a line (+1043720, ID 2248680), and Tab never ends the conversation: only the scene going on, or the speaker's own
// dialogue update (Actor::UpdateInDialogue, vtable 0x5E, +C7BF40, ID 2229971), ends it. A joiner sat in Codsworth's
// conversation for six minutes, allowInput off, Tab and Esc dead.
//
// So a conversation open with input off is watched for progress: a line spoken by anyone in the player's scene, the speaker
// or the scene changed, the scene's phase moved on. None for STALL, or for FOREIGN when its speaker or scene is another
// game's, and it is ended the engine's way (Dialogue::EndStalled). A loading screen or a menu that stops the game (a barter
// or container the conversation opened, the pause menu) holds the wait where it is: neither progress nor stall. If a scene of
// another game's holds the player in a conversation again right after (one the player may not walk out of opens it anew),
// the next end comes after RETRY and stops that scene here too. A scene of our own game is never stopped: one the player
// may not walk out of (NoPlayerExitDialogue) just opens its menu again, and is ended again only after STALL. After MAX_ENDS
// ends of one scene nothing more is tried (logged once).
namespace StalledDialogue
{
	using Clock = std::chrono::steady_clock;

	// Input off with nothing moving this long: a scene's NPC action (a walk, an idle) with the player waiting in the menu
	// takes a while, and a line can be long, but not this long.
	constexpr auto STALL = std::chrono::seconds(45);
	// ... when its speaker is another game's (our copy of it runs no AI) or its scene is played by another game's NPCs.
	// A talk to a friend's NPC is ours to run within a round trip of the takeover the talk claims (NpcSync), or refused
	// within the server's 5 s cooldown and ended (TalkOwner).
	constexpr auto FOREIGN = std::chrono::seconds(15);
	// A conversation another game's scene opens again this soon after an end is that scene's doing: ended after RETRY,
	// scene and all.
	constexpr auto REOPEN = std::chrono::seconds(20);
	constexpr auto RETRY = std::chrono::seconds(5);
	constexpr std::uint32_t MAX_ENDS = 3;
	// The most one frame adds to the wait.
	constexpr auto MAX_STEP = std::chrono::seconds(1);

	// The player's conversation as the game shows it this frame.
	struct Facts
	{
		bool          open = false;        // the player is in dialogue: the manager's menuOpen, the dialogue camera or the menu
		bool          allowInput = false;  // MenuTopicManager::allowInput: the menu takes the player's answer
		bool          talking = false;     // a line is being said: the speaker's, or anyone's in the player's scene
		std::uint32_t speaker = 0;         // the speaker's form ID (0: none resolves)
		std::uint32_t scene = 0;           // the scene the player is in (0: none)
		std::uint32_t phase = 0;           // that scene's current phase (BGSScene::currentActivePhase)
		bool          foreign = false;     // its speaker or scene is another game's (see FOREIGN)
		bool          paused = false;      // a loading screen, or a menu stopping the game: the wait holds still
	};

	enum class Step
	{
		kWait,         // nothing to do
		kEnd,          // end the conversation the engine's way
		kEndAndStop,   // end it, and stop the other game's scene that holds the player in it again
	};

	class Watch
	{
	public:
		Step Update(const Facts& a_facts, Clock::time_point a_now)
		{
			if (!a_facts.open) {
				watching = false;
				return Step::kWait;
			}
			const bool moved = !watching || a_facts.speaker != speaker || a_facts.scene != scene || a_facts.phase != phase;
			speaker = a_facts.speaker;
			scene = a_facts.scene;
			phase = a_facts.phase;
			// One frame's step, MAX_STEP at most: a hitch, or a stretch with no frames (a load), is no stall.
			const auto step = !watching ? Clock::duration{} : a_now - last < MAX_STEP ? a_now - last : Clock::duration{ MAX_STEP };
			last = a_now;
			if (!watching) {
				watching = true;
				still = {};
				// A conversation opened again by the scene just ended is a reopening: the count of its ends goes on.
				if (ends == 0 || a_facts.scene == 0 || a_facts.scene != endedScene || a_now - endedAt >= REOPEN) {
					ends = 0;
					gaveUp = false;
				}
			}
			if (a_facts.allowInput) {
				ends = 0;  // the player can answer, or leave: nothing is stalled
				gaveUp = false;
			}
			if (moved || a_facts.allowInput || a_facts.talking) {
				still = {};
				return Step::kWait;
			}
			if (a_facts.paused) {
				return Step::kWait;  // the wait holds where it is
			}
			still += step;
			// Only another game's scene is ended at once when it reopens: ours waits the full STALL each time.
			const bool reopened = a_facts.foreign && ends > 0 && a_facts.scene != 0 && a_facts.scene == endedScene;
			const auto wait = reopened ? Clock::duration{ RETRY } : a_facts.foreign ? Clock::duration{ FOREIGN } : Clock::duration{ STALL };
			if (still < wait) {
				return Step::kWait;
			}
			if (ends >= MAX_ENDS) {
				gaveUp = true;
				return Step::kWait;
			}
			++ends;
			++total;
			endedScene = a_facts.scene;
			endedAt = a_now;
			still = {};
			return reopened ? Step::kEndAndStop : Step::kEnd;
		}

		// How long nothing has moved, as of the last Update, paused stretches left out (zero out of dialogue).
		[[nodiscard]] Clock::duration Stalled() const { return watching ? still : Clock::duration{}; }
		// The ends of this stretch of one scene: 1 the first time.
		[[nodiscard]] std::uint32_t Ends() const { return ends; }
		// Every end asked for.
		[[nodiscard]] std::uint32_t Total() const { return total; }
		// Whether MAX_ENDS ends left the player in it.
		[[nodiscard]] bool GaveUp() const { return gaveUp; }

	private:
		bool              watching = false;
		std::uint32_t     speaker = 0;
		std::uint32_t     scene = 0;
		std::uint32_t     phase = 0;
		Clock::time_point last{};
		Clock::duration   still{};
		std::uint32_t     ends = 0;
		std::uint32_t     endedScene = 0;
		Clock::time_point endedAt{};
		std::uint32_t     total = 0;
		bool              gaveUp = false;
	};
}
