#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <utility>

// A conversation or scene that holds our player and that our game can't play is ended here. Kept free of the game so it
// can be tested (tests/HeldTalkTests.cpp).
//
// An NPC another game runs has its AI off in ours (NpcSync mirrors it): it says no line and takes no step there. A
// conversation the engine opens with such a copy (our player pressed E on it, its greeting scene began here, a quest's
// scene opened the dialogue menu on its own) only goes on once our game runs it: NpcSync asks the server for it, and the
// server hands it over unless its runner claimed it again within the takeover cooldown. While that runner keeps claiming
// it (its own player in a scene with it, a fight, a town scene it plays for the session, a companion's owner), our player
// stays in a conversation with a speaker that never speaks: the dialogue menu up, no weapons, Pip-Boy or workshop, no key
// that ends it. Vault 81 (2026-11-28): both games put there, Austin's greeting scene (Vault81AustinGreet) started in both,
// the host's game ran him and kept claiming him for its own scene, and the friend's game sat in Austin's conversation
// until it was restarted. TalkOwner::KeepsHold now lets that takeover through; this is the escape for every other way a
// conversation's speaker, or a scene's people, stay run by another game.
//
// So, while our player is held in dialogue (the dialogue menu up, or the engine's dialogue state) and the conversation's
// speaker is an NPC another game runs (or, when no speaker resolves, every NPC the session shares in the scene our
// player is in is), for RELEASE_AFTER without a break, the conversation is ended (and the scene that holds our player
// with it stopped), with a log line saying why. The same hold again soon after (the greeting scene starts over) is ended
// after SOON_AGAIN, unless our player started it again with an E (the whole wait: its runner may have let go since). An
// end that doesn't take is tried again every RETRY for as long as the hold lasts. A speaker our game runs, or that nobody runs (its own AI here), or that is no NPC the session shares (a terminal, an intercom, a friend's
// stand-in), is never a reason: that conversation plays here.
namespace HeldTalk
{
	using Clock = std::chrono::steady_clock;

	// Long enough for a takeover to land: NpcSync asks again every 5 s (NpcClaims::TAKEOVER_COOLDOWN) and the server grants
	// one 5 s after the runner's last claim, so a runner that let go is gone within ~10 s.
	inline constexpr auto RELEASE_AFTER = std::chrono::seconds(20);
	// The same speaker (or scene) holding our player again this soon after it was ended here...
	inline constexpr auto REMEMBER = std::chrono::seconds(90);
	// ... is ended after this: it is the same conversation its scene started over.
	inline constexpr auto SOON_AGAIN = std::chrono::seconds(3);
	// An end that didn't take (still held) is tried again after this.
	inline constexpr auto RETRY = std::chrono::seconds(5);

	// Who runs a conversation's speaker, as our game knows it.
	enum class Speaker
	{
		kNone,       // no speaker resolves
		kPlays,      // one that plays here: our game runs it, nobody does (its own AI), or it is no NPC the session shares
		kElsewhere,  // an NPC another game runs: its copy here says nothing
	};

	// Our player, as the game shows them this frame.
	struct Facts
	{
		bool          held = false;  // in dialogue: the dialogue menu is up, or the engine has the player in its dialogue state
		std::uint32_t speakerId = 0;  // the speaker's form ID (0: none)
		Speaker       speaker = Speaker::kNone;
		std::uint32_t scene = 0;              // the scene our player is in (0: none)
		bool          sceneElsewhere = false;  // that scene has NPCs the session shares, and another game runs every one of them
		bool          loading = false;         // a loading screen is up: no part of the wait
		bool          pressed = false;         // our player activated the speaker just before (an E on it): never SOON_AGAIN
	};

	// Whether the hold is one our game can't play (the facts alone, no wait).
	constexpr bool Unplayable(const Facts& a_facts)
	{
		if (!a_facts.held) {
			return false;
		}
		switch (a_facts.speaker) {
		case Speaker::kElsewhere:
			return a_facts.speakerId != 0;
		case Speaker::kNone:
			return a_facts.scene != 0 && a_facts.sceneElsewhere;
		default:
			return false;
		}
	}

	// What holds our player: the speaker, else the scene.
	constexpr std::uint32_t KeyOf(const Facts& a_facts)
	{
		return a_facts.speaker == Speaker::kElsewhere ? a_facts.speakerId : a_facts.scene;
	}

	class Watch
	{
	public:
		// Whether to end the conversation now.
		bool Due(const Facts& a_facts, Clock::time_point a_now)
		{
			if (a_facts.loading) {
				since.reset();  // the wait starts over once the screen is gone
				return false;
			}
			if (!Unplayable(a_facts)) {
				since.reset();
				key = 0;
				tries = 0;
				return false;
			}
			const auto current = KeyOf(a_facts);
			if (current != key || !since) {
				key = current;
				since = a_now;
				tries = 0;
				soon = released && released->first == key && a_now - released->second < REMEMBER;
			}
			// A conversation our player started again with an E is no greeting starting over: the whole wait, so a takeover
			// that can land now (its runner let go since) does. The activation can be seen a look after the hold began.
			if (a_facts.pressed) {
				soon = false;
			}
			if (a_now - *since < (soon ? SOON_AGAIN : RELEASE_AFTER)) {
				return false;
			}
			if (tries > 0 && a_now - lastTry < RETRY) {
				return false;
			}
			++tries;
			++ends;
			lastTry = a_now;
			released = { key, a_now };
			return true;
		}

		// What holds our player as of the last Due() (the speaker, else the scene; 0: nothing we can't play).
		[[nodiscard]] std::uint32_t Key() const { return key; }
		// How often Due() said so for this hold: 1 the first time.
		[[nodiscard]] std::uint32_t Tries() const { return tries; }
		// Whether this hold came again soon after one ended here (ended after SOON_AGAIN).
		[[nodiscard]] bool Again() const { return soon; }
		// Ends asked for in all.
		[[nodiscard]] std::uint32_t Ends() const { return ends; }

		// A save was loaded, or the session ended: nothing waited for, nothing remembered.
		void Clear()
		{
			since.reset();
			key = 0;
			tries = 0;
			soon = false;
			released.reset();
		}

	private:
		std::optional<Clock::time_point>                           since;      // when the hold began (none: no hold, or a loading screen)
		std::uint32_t                                              key = 0;    // what holds our player (KeyOf)
		std::uint32_t                                              tries = 0;  // ends asked for this hold
		bool                                                       soon = false;
		Clock::time_point                                          lastTry{};
		std::optional<std::pair<std::uint32_t, Clock::time_point>> released;  // the hold last ended here, and when
		std::uint32_t                                              ends = 0;
	};
}
