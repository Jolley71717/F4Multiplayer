#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

// A scene of a shared quest that our player is in, played by NPCs another game runs, is not ours to play. Kept free of the
// game so it can be tested (tests/ForeignSceneTests.cpp).
//
// A shared quest's stages come to every game and run their fragments there, and a scene's own start conditions are true in
// every game the quest has reached: the host finishes a quest NPC's conversation, and a friend's game starts the same scene
// a moment later, with the friend as its player. The NPC is the host's (its copy in the friend's game runs no AI), so the
// scene cannot go on there: the engine holds the friend in it (no weapons, Pip-Boy or workshop), the NPC "tries to talk to
// them" and the friend has to walk up to it and answer a conversation the host has had, which splits the quest's progress.
// Past the 30 s of SceneHold::STARTED_BY_FRIEND the scene is taken for the friend's own, and NpcSync claims its people
// (Dialogue::Holds): the NPC changes hands to the friend's game, runs its scene package there waiting for the friend, and
// the host's quest never gets it where it must go.
//
// The scene can also open the dialogue menu in our game by itself, with no key pressed (the Cabot House's scene of the
// intercom, Jack and Edward, 2026-11-27): that menu is the other game's conversation, and if its speaker were taken for ours
// (Dialogue::Holds, NpcSync's talk partner) the NPCs would change hands and the quest's progress split.
//
// So a scene that holds our player, is of a quest the session shares, and is played by NPCs another game runs (and none of
// ours), with no conversation of ours open, is stopped here (the game that runs its NPCs plays it), the menu it opened is
// closed, and its NPCs are not claimed. A conversation of ours is one our player started: the dialogue menu opened with
// our player's activation of its speaker just before (Talk). A scene with one of our NPCs in it, or one our player's talk
// is part of, stays, and so does the scene that talk leads to once its menu has closed (Chain).
//
// A talk with a thing has no NPC to tell whose it is. Vault 81's intercom (V81_00_Intro's first talk): the host talks at it,
// and the friend beside them is caught up on 15, whose script starts the talk. The friend's game opened its own copy, menu and
// camera, and every later stage, the one that opens the vault's door among them, waited for a talk the friend never began (the
// rig, 2026-12-26, 0.40.3). So a scene with player dialogue and no NPC at all is another game's too when a friend's stage of its
// quest was set here moments before it began (Starts) and nothing says our player began it: they did not use its speaker or
// anything else the quest holds (the vault's console, whose stage starts the talk), and no stage of the quest was done by this
// game's own play. A scene that stops its quest as it ends is left alone: stopped here, it would stop the quest in this game.
namespace ForeignScene
{
	using Clock = std::chrono::steady_clock;

	// How long the facts must hold before the scene is stopped: the owners' states and the scene's actors can lag a moment
	// behind the scene's start, and a conversation our player started is open before its scene shows.
	inline constexpr auto GRACE = std::chrono::milliseconds(1500);
	// A stop that did not take (the scene is still ours) is asked again after this, at most MAX_TRIES times in all.
	inline constexpr auto RETRY = std::chrono::seconds(5);
	inline constexpr int  MAX_TRIES = 3;

	// The scene our player is in, as the game shows it at a look.
	struct Facts
	{
		std::uint32_t scene = 0;            // the scene (0: none)
		bool          talking = false;      // the dialogue menu is open and our player started it (Talk): a conversation of ours
		bool          menu = false;         // the dialogue menu is open, whoever started it
		bool          shared = false;       // its quest is one the session shares
		bool          foreignNpcs = false;  // an NPC in it is run by another game
		bool          ourNpcs = false;      // an NPC in it is run by ours (or by none yet, or is a town scene's of ours)
		bool          anyNpc = true;        // an NPC is in it or has a part in it, near or far, the session's or not
		bool          playerTalk = false;   // it has our player choose lines: the scene's flag, or the menu is open
		bool          friendBegan = false;  // a friend's stage of its quest was set here just before it began, and our player began nothing (Starts)
		bool          endsQuest = false;    // it stops its quest as it ends
		bool          chained = false;      // it goes on from a talk of ours that has just closed (Chain)
	};

	// How long an activation of an NPC counts as what opened its dialogue menu.
	inline constexpr auto ACTIVATION = std::chrono::seconds(5);

	// The reference to remember as what our player used last (Talk, Starts), 0 for none, by this game's own id: the menu's speaker
	// is compared by it. So one no other game knows by that id counts as well: a recruited settler is a spawn of the host's, and
	// a friend's own copy of them has a runtime id (0xFF...). Left out, a friend's talk with a settler of theirs whose scene a
	// shared quest has (the clinic's, 0005FD39) was taken for the host's and ended before its first choice (2026-12-27).
	[[nodiscard]] constexpr std::uint32_t Pressed(std::uint32_t a_ref, bool a_byOurPlayer) { return a_byOurPlayer ? a_ref : 0; }

	// Whether the open dialogue menu was started by our player: its speaker was activated by them just before it opened (or
	// the activation is seen a look later). Kept until it closes.
	class Talk
	{
	public:
		// a_menu: the dialogue menu is open. a_activated: our player activated its speaker within ACTIVATION of now.
		// The activation reaches Dialogue through WorldSync's inbox, drained in WorldSync's own frame, so it can arrive a look
		// after the menu opened: an activation of the speaker seen while the menu is open makes it ours (an E on that NPC is
		// our player's talk either way; the stop waits GRACE, so a late one is in before it). Ours is never taken back while
		// the menu stays open.
		bool Update(bool a_menu, bool a_activated)
		{
			if (!a_menu) {
				ours = false;
				return false;
			}
			ours = ours || a_activated;
			return ours;
		}

	private:
		bool ours = false;
	};

	// How long after our talk a scene still goes on from it: the line's own script starts it as the menu closes, a moment later
	// where scripts are slow.
	inline constexpr auto CHAINED_WITHIN = std::chrono::seconds(5);

	// The scenes our player's talk leads to. A talk is ours only while its menu is open (Talk), but the quest can go on in another
	// scene with the same speaker after it: the clinic's treatment starts its closing scene from the line chosen. While our game runs
	// the speaker, that scene has an NPC of ours in it. A friend's copy of a recruited settler stays the host's to run all through
	// the talk, so the scene was taken for the host's and stopped GRACE after it began (seen in a game).
	// So a scene of the quest our talk was in, first seen while that talk was open or within CHAINED_WITHIN of it, with the talk's
	// speaker in it, is ours, and so is one that goes on from that one. Not one that another player's talk may have begun: a friend's
	// stage of the quest was set here moments before it (Starts), or a friend is in a conversation with the speaker. A player who did
	// not talk to the speaker has no talk for a scene to go on from, however many others did.
	class Chain
	{
	public:
		// What else is known of the scene of the last Follow.
		struct Facts
		{
			bool speakerIn = false;    // the talk's speaker (Speaker) is in it
			bool friendStage = false;  // a friend's stage of its quest was set here moments before it began (Starts::Began)
			bool friendTalks = false;  // a friend is in a conversation with the speaker
		};

		// Every look. a_scene: the scene our player is in, of a_quest (0: none). a_talking: a conversation of ours is open (Talk).
		// a_pressed: its speaker, as our player's activation names it (0: not seen at this look).
		void Follow(std::uint32_t a_scene, std::uint32_t a_quest, bool a_talking, std::uint32_t a_pressed, Clock::time_point a_now)
		{
			if (a_talking && !talking) {
				speaker = 0;
				quest = 0;
			}
			talking = a_talking;
			if (talking) {
				speaker = a_pressed != 0 ? a_pressed : speaker;
				quest = quest != 0 ? quest : a_quest;  // the one it began in
			}
			if (a_scene != scene) {
				scene = a_scene;
				ours = false;
				follows = scene != 0 && speaker != 0 && quest != 0 && a_quest == quest && (talking || a_now - last < CHAINED_WITHIN);
			}
			if (talking || ours) {
				last = a_now;
			}
		}

		// Whether the scene of the last Follow goes on from our talk. Its people can come into it a look later, so it is asked at
		// every look until it is; from then on it is ours until it is over.
		bool Ours(const Facts& a_facts)
		{
			ours = ours || (follows && a_facts.speakerIn && !a_facts.friendStage && !a_facts.friendTalks);
			return ours;
		}

		// Our last talk's speaker, by this game's own id (0: none).
		[[nodiscard]] std::uint32_t Speaker() const { return speaker; }

		// A load, or the session's end.
		void Clear() { *this = {}; }

	private:
		std::uint32_t     speaker = 0;  // the talk's
		std::uint32_t     quest = 0;
		std::uint32_t     scene = 0;  // the one our player is in
		Clock::time_point last{};     // when the talk, or a scene that goes on from it, was last there
		bool              talking = false;
		bool              follows = false;  // the scene came in time, of the talk's quest
		bool              ours = false;
	};

	// A stage or a press counts as what began a scene this long: the script that starts it can wait first, and a game with many
	// mods is behind on its scripts (as SceneHold::STARTED_BY_FRIEND).
	inline constexpr auto BEGAN_WITHIN = std::chrono::seconds(30);

	// What began the scene our player is in: a friend's stage, or our player.
	class Starts
	{
	public:
		// A friend's stage of a_quest was set here.
		void FriendStage(std::uint32_t a_quest, Clock::time_point a_now) { friends.insert_or_assign(a_quest, a_now); }
		// A stage of a_quest was done here, and not because a friend's was set.
		void OwnStage(std::uint32_t a_quest, Clock::time_point a_now) { own.insert_or_assign(a_quest, a_now); }
		// Whether a stage of a_quest was done here moments after a friend's and nobody can say yet whose it is
		// (StageLog::QuickSteps holds it for a few seconds): a scene of the quest is not taken for a friend's meanwhile.
		void Doubt(std::uint32_t a_quest, bool a_doubt)
		{
			if (a_doubt) {
				doubts.insert(a_quest);
			} else {
				doubts.erase(a_quest);
			}
		}

		// What is known of how the scene our player is in began.
		struct Began
		{
			bool friendStage = false;  // a friend's stage of its quest was set here moments before
			bool ownStage = false;     // a stage of the quest was done by this game's own play
			bool pressed = false;      // our player used something the quest holds
			bool doubt = false;        // a stage done here is not known to be a friend's or ours yet

			[[nodiscard]] constexpr bool ByFriend() const { return friendStage && !ownStage && !pressed && !doubt; }
		};

		// Each look, a_scene 0 for none. a_pressed: when our player last used something the scene's quest holds, or its speaker
		// (none: never). Whether a friend's stage began it and our player did not. What our player did can be known a moment
		// after the scene is seen, so that is asked at every look; the friend's stage goes by when the scene began.
		Began Look(std::uint32_t a_scene, std::uint32_t a_quest, std::optional<Clock::time_point> a_pressed, Clock::time_point a_now)
		{
			if (a_scene != scene) {
				scene = a_scene;
				began = a_now;
				const auto it = friends.find(a_quest);
				byFriend = a_scene != 0 && it != friends.end() && a_now - it->second < BEGAN_WITHIN;
			}
			if (!byFriend) {
				return {};
			}
			const auto it = own.find(a_quest);
			const auto recent = [&](Clock::time_point a_at) { return began - a_at < BEGAN_WITHIN; };
			return { .friendStage = true, .ownStage = it != own.end() && recent(it->second), .pressed = a_pressed && recent(*a_pressed), .doubt = doubts.contains(a_quest) };
		}
		bool ByFriend(std::uint32_t a_scene, std::uint32_t a_quest, std::optional<Clock::time_point> a_pressed, Clock::time_point a_now)
		{
			return Look(a_scene, a_quest, a_pressed, a_now).ByFriend();
		}

		// A load, or the session's end.
		void Clear() { *this = {}; }

	private:
		std::unordered_map<std::uint32_t, Clock::time_point> friends;  // by quest
		std::unordered_map<std::uint32_t, Clock::time_point> own;
		std::unordered_set<std::uint32_t>                    doubts;
		std::uint32_t                                        scene = 0;
		Clock::time_point                                    began{};
		bool                                                 byFriend = false;
	};

	// Whether it is a talk with a thing that a friend's stage began here.
	constexpr bool IsFriendsTalk(const Facts& a_facts)
	{
		return a_facts.playerTalk && !a_facts.anyNpc && a_facts.friendBegan && !a_facts.endsQuest;
	}

	// Whether the scene is another game's to play (the facts alone, no wait).
	constexpr bool IsForeign(const Facts& a_facts)
	{
		return a_facts.scene != 0 && !a_facts.talking && !a_facts.chained && a_facts.shared && !a_facts.ourNpcs && (a_facts.foreignNpcs || IsFriendsTalk(a_facts));
	}

	// Why a talk of a shared quest that came moments after a friend's stage of it is left alone all the same, for the log: once
	// a scene, when it has been there for GRACE.
	class Stays
	{
	public:
		// The reasons, the first time there are any to tell.
		std::optional<std::string> Update(const Facts& a_facts, const Starts::Began& a_began, Clock::time_point a_now)
		{
			if (a_facts.scene != scene) {
				scene = a_facts.scene;
				since = a_now;
				told = false;
			}
			if (scene == 0 || told || a_now - since < GRACE || !a_facts.shared || !a_facts.playerTalk || !a_began.friendStage || a_began.doubt || IsForeign(a_facts)) {
				return std::nullopt;
			}
			told = true;
			std::string why;
			const auto  add = [&](bool a_holds, std::string_view a_text) {
				if (a_holds) {
					why.append(why.empty() ? "" : "; ").append(a_text);
				}
			};
			add(a_facts.talking || a_began.pressed, "our player used its speaker or something the quest holds");
			add(a_began.ownStage, "a stage of the quest was done by this game's own play");
			add(a_facts.anyNpc, "an NPC has a part in it");
			add(a_facts.endsQuest, "it stops its quest as it ends");
			return why;
		}

	private:
		std::uint32_t     scene = 0;
		Clock::time_point since{};
		bool              told = false;
	};

	enum class Verdict
	{
		kKeep,  // not foreign: ours, or none
		kWait,  // foreign, not yet for GRACE (or a stop waiting for its retry, or given up)
		kStop,  // stop it now
	};

	// Stopping a scene ends it, and its end (or a phase's end) fragment can set a stage of its quest. That stage is not this
	// game's progress: the game that plays the scene reports its own, when its scene gets there, and a stage reported from
	// here would move the quest on while the scene still plays there. So for HOLD_BACK after a stop, a stage of the scene's
	// quest set here is not reported, unless the other game's report of the quest came after the stop (the stage was theirs).
	inline constexpr auto HOLD_BACK = std::chrono::seconds(10);

	class Guard
	{
	public:
		// A scene of a_quest was stopped at a_now.
		void Stopped(std::uint32_t a_quest, Clock::time_point a_now) { stops.insert_or_assign(a_quest, a_now); }

		// Whether a stage of a_quest set here is held back from the report at a_now. a_remote: when a stage of that quest last
		// came from another game (none: never).
		[[nodiscard]] bool Holds(std::uint32_t a_quest, Clock::time_point a_now, std::optional<Clock::time_point> a_remote = {}) const
		{
			const auto it = stops.find(a_quest);
			if (it == stops.end() || a_now - it->second >= HOLD_BACK) {
				return false;
			}
			return !a_remote || *a_remote < it->second;
		}

		void Clear() { stops.clear(); }

	private:
		std::unordered_map<std::uint32_t, Clock::time_point> stops;
	};

	class Watch
	{
	public:
		Verdict Update(const Facts& a_facts, Clock::time_point a_now)
		{
			if (!IsForeign(a_facts)) {
				scene = 0;
				return Verdict::kKeep;
			}
			if (a_facts.scene != scene) {
				scene = a_facts.scene;
				since = a_now;
				tries = 0;
				lastTry = {};
			}
			if (a_now - since < GRACE) {
				return Verdict::kWait;
			}
			if (tries >= MAX_TRIES || (tries > 0 && a_now - lastTry < RETRY)) {
				return Verdict::kWait;
			}
			++tries;
			lastTry = a_now;
			++stops;
			return Verdict::kStop;
		}

		// The scene being watched as foreign (0: none): its NPCs are not claimed meanwhile.
		[[nodiscard]] std::uint32_t Foreign() const { return scene; }
		// Stops asked for in all.
		[[nodiscard]] std::uint32_t Stops() const { return stops; }
		// Whether the stops asked for the scene being watched ran out without ending it.
		[[nodiscard]] bool GaveUp() const { return scene != 0 && tries >= MAX_TRIES; }

		void Clear() { scene = 0; }

	private:
		std::uint32_t     scene = 0;
		Clock::time_point since{};
		Clock::time_point lastTry{};
		int               tries = 0;
		std::uint32_t     stops = 0;
	};
}
