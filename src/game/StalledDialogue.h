#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <optional>
#include <vector>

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
// So every conversation is watched for progress: a line spoken by anyone in the player's scene, the speaker or scene
// changed, the scene's phase moved on. A speaker, scene and phase counts only the first time it is seen in this stretch, and
// so does a line: a silent scene that goes round between the same phases by itself, or an NPC who says the same few lines
// to a player who can't answer (Austin of Vault 81, one every 43 s), would start the wait over for ever. There is a set
// number of either, so the wait always runs out. Only progress starts the wait over. Three things hold it where it is, and none is
// progress nor stall: a line being said, new or not (nobody is cut off in the middle of one), input on (a player reading their choices, for minutes if they like, can still answer or leave), and
// a loading screen or a menu that stops the game (a barter or container the conversation opened, the pause menu). Input
// coming on for a moment must not start the wait over: held by a friend's NPC in Vault 81's greeting it went on and off
// by itself, no key ended the conversation, and the game had to be restarted.
//
// No progress for STALL of input off, or for FOREIGN of it with the speaker or the scene another game's (our copy of that
// NPC runs no AI and says nothing: the conversation can't go on here), and it is ended the engine's way (Dialogue::Close).
// The two are counted apart, so a friend who walks up and takes the speaker over ends nothing by it: FOREIGN counts from
// then. If a scene of another game's holds the player in a conversation again right after (one the player may not walk out
// of opens it anew), the next end comes after RETRY and stops that scene here too, unless our player asked for the
// conversation again with an E. A scene our game plays is never stopped: one the player may not walk out of
// (NoPlayerExitDialogue) just opens its menu again, and is ended again only after STALL. After MAX_ENDS ends of one
// scene ours is left alone; another game's, which can't go on here, is ended again every STALL. Both are logged once.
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
	// Input on without a break this long: the player can answer or leave after all, and the ends so far are forgotten.
	constexpr auto ANSWERABLE = std::chrono::seconds(5);
	// The most one frame adds to the wait.
	constexpr auto MAX_STEP = std::chrono::seconds(1);

	// Whether the game stands still under the conversation. a_stoppingMenu: a menu known to stop the game is open.
	// a_menuMode: the UI's count of the open menus that stop it (none without the UI). Whether the dialogue menu counts
	// itself is not known, so one on the count is no stop while it is open: taken for one, nothing would ever be ended.
	[[nodiscard]] constexpr bool Paused(bool a_loading, bool a_stoppingMenu, std::optional<std::uint32_t> a_menuMode, bool a_dialogueMenu)
	{
		return a_loading || a_stoppingMenu || !a_menuMode || *a_menuMode > (a_dialogueMenu ? 1u : 0u);
	}

	// Which line is being said. All 0: one that can't be named, which counts once like any other.
	struct Line
	{
		std::uint32_t info = 0;      // its info's form ID
		std::uint32_t response = 0;  // which of the info's responses
		std::uint64_t text = 0;      // its subtitle, hashed: an NPC's dialogue item can be another line's, or none

		bool operator==(const Line&) const = default;
	};

	// The player's conversation as the game shows it this frame.
	struct Facts
	{
		bool          open = false;        // the player is in dialogue: the manager's menuOpen, the dialogue camera or the menu
		bool          allowInput = false;  // MenuTopicManager::allowInput: the menu takes the player's answer
		bool          talking = false;     // a line is being said: the speaker's, or anyone's in the player's scene
		Line          line;                // which one
		std::uint32_t speaker = 0;         // the speaker's form ID (0: none resolves)
		std::uint32_t scene = 0;           // the scene the player is in (0: none)
		std::uint32_t phase = 0;           // that scene's current phase (BGSScene::currentActivePhase)
		bool          foreign = false;     // its speaker or scene is another game's (see FOREIGN)
		bool          sceneForeign = false;  // the scene itself is: our game runs none of its NPCs, so it may be stopped here
		bool          pressed = false;     // our player activated the speaker just before (an E on it)
		bool          paused = false;      // Paused: the wait holds still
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
			scene = a_facts.scene;
			// One frame's step, MAX_STEP at most: a hitch, or a stretch with no frames (a load), is no stall.
			const auto step = !watching ? Clock::duration{} : a_now - last < MAX_STEP ? a_now - last : Clock::duration{ MAX_STEP };
			last = a_now;
			if (!watching) {
				watching = true;
				inputOn = {};
				// A conversation opened again by the scene just ended is a reopening: the count of its ends goes on.
				if (scene == 0 || scene != endedScene || a_now - endedAt >= REOPEN) {
					Fresh();
					seen.clear();
					said.clear();
				}
				still = {};
				stillForeign = {};
			}
			if (a_facts.pressed) {
				Fresh();  // our player's own talk, not the scene starting over: the whole wait, so a takeover that can land does
			}
			const bool newPlace = FirstSeen(seen, { a_facts.speaker, a_facts.scene, a_facts.phase });
			const bool newLine = a_facts.talking && FirstSeen(said, a_facts.line);
			const bool moved = newPlace || newLine;
			if (moved) {
				still = {};
				stillForeign = {};
			}
			if (a_facts.paused) {
				return Step::kWait;  // the wait holds where it is
			}
			if (a_facts.allowInput) {  // held too: the player can answer now, but input alone is no progress
				inputOn += step;
				if (inputOn >= ANSWERABLE) {
					Fresh();
					seen.assign(1, { a_facts.speaker, a_facts.scene, a_facts.phase });  // a new stretch: where it stands is no news as input goes
					said.clear();
					if (a_facts.talking) {
						said.push_back(a_facts.line);
					}
				}
				return Step::kWait;
			}
			inputOn = {};
			if (moved || a_facts.talking) {
				return Step::kWait;
			}
			still += step;
			if (a_facts.foreign) {
				stillForeign += step;
			}
			// Only another game's scene is ended at once when it reopens: ours waits the full STALL each time.
			const bool spent = ends >= MAX_ENDS;
			const bool reopened = ends > 0 && scene != 0 && scene == endedScene;
			const auto foreignWait = spent ? Clock::duration{ STALL } : reopened ? Clock::duration{ RETRY } : Clock::duration{ FOREIGN };
			if (still < STALL && !(a_facts.foreign && stillForeign >= foreignWait)) {
				return Step::kWait;
			}
			if (spent) {
				gaveUp = true;
				if (!a_facts.foreign) {
					return Step::kWait;
				}
			}
			++ends;
			++total;
			endedScene = scene;
			endedAt = a_now;
			waited = a_facts.foreign && stillForeign >= foreignWait ? stillForeign : still;
			still = {};
			stillForeign = {};
			return reopened && a_facts.sceneForeign ? Step::kEndAndStop : Step::kEnd;
		}

		// How long nothing has moved, as of the last Update, held stretches left out (zero out of dialogue).
		[[nodiscard]] Clock::duration Stalled() const { return watching ? still : Clock::duration{}; }
		// How long nothing had moved at the last end.
		[[nodiscard]] Clock::duration Waited() const { return waited; }
		// The ends of this stretch of one scene: 1 the first time.
		[[nodiscard]] std::uint32_t Ends() const { return ends; }
		// Every end asked for.
		[[nodiscard]] std::uint32_t Total() const { return total; }
		// Whether MAX_ENDS ends left the player in it.
		[[nodiscard]] bool GaveUp() const { return gaveUp; }

	private:
		// Where the conversation stands.
		struct Place
		{
			std::uint32_t speaker = 0;
			std::uint32_t scene = 0;
			std::uint32_t phase = 0;

			bool operator==(const Place&) const = default;
		};
		// The most places, and lines, kept of a stretch: far more than a scene has. One past them is no progress.
		static constexpr std::size_t MAX_SEEN = 1024;

		void Fresh()
		{
			ends = 0;
			gaveUp = false;
		}

		template <class T>
		static bool FirstSeen(std::vector<T>& a_seen, const T& a_one)
		{
			if (a_seen.size() >= MAX_SEEN || std::ranges::contains(a_seen, a_one)) {
				return false;
			}
			a_seen.push_back(a_one);
			return true;
		}

		bool              watching = false;
		std::vector<Place> seen;  // the places of this stretch
		std::vector<Line>  said;  // ... and the lines
		std::uint32_t     scene = 0;
		Clock::time_point last{};
		Clock::duration   still{};         // no progress, input off
		Clock::duration   stillForeign{};  // ... of it, while the speaker or scene was another game's
		Clock::duration   inputOn{};       // input on, without a break
		Clock::duration   waited{};
		std::uint32_t     ends = 0;
		std::uint32_t     endedScene = 0;
		Clock::time_point endedAt{};
		std::uint32_t     total = 0;
		bool              gaveUp = false;
	};
}
