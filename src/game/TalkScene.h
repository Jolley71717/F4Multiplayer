#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>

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
//
// The rule is the same on every thread, and nearly always asked on one of the game's job threads: the manager's update is
// called by ProcessLists' (+DB28C0), and that by an entry of the frame's job table (+BD6850). So what the hook keeps here can be
// used from any thread.
namespace TalkScene
{
	struct Facts
	{
		bool scene = false;           // there is one: none takes the player out of the one they are in
		bool session = false;         // in a session, and not in the game's opening (Session)
		bool playerDialogue = false;  // the scene's player-dialogue flag, its template's if it has one
		bool quest = false;           // it has a quest: without one its cast can't be told
		bool castsPlayer = false;     // one of its actors' aliases holds our player
	};

	enum class Verdict
	{
		kRefuse,
		// Let through, and why:
		kNoScene,
		kNoSession,
		kPlayerDialogue,
		kNoQuest,
		kCast,
	};

	[[nodiscard]] constexpr Verdict Decide(const Facts& a_facts)
	{
		if (!a_facts.scene) {
			return Verdict::kNoScene;
		}
		if (!a_facts.session) {
			return Verdict::kNoSession;
		}
		if (a_facts.playerDialogue) {
			return Verdict::kPlayerDialogue;
		}
		if (!a_facts.quest) {
			return Verdict::kNoQuest;
		}
		return a_facts.castsPlayer ? Verdict::kCast : Verdict::kRefuse;
	}

	[[nodiscard]] constexpr const char* Name(Verdict a_verdict)
	{
		switch (a_verdict) {
		case Verdict::kRefuse:
			return "refused";
		case Verdict::kNoScene:
			return "no scene";
		case Verdict::kNoSession:
			return "no session";
		case Verdict::kPlayerDialogue:
			return "a player dialogue";
		case Verdict::kNoQuest:
			return "it has no quest";
		case Verdict::kCast:
			return "our player is in its cast";
		}
		return "?";
	}

	// Whether our player is in a session and out of the opening, as the main thread last said: all the hook reads of the session.
	class Session
	{
	public:
		// Every frame, on the main thread. a_localPlayer: our number in the session, 0 out of one.
		void Frame(std::uint32_t a_localPlayer, bool a_opening) { on.store(a_localPlayer != 0 && !a_opening, std::memory_order_relaxed); }

		// The session is over: not left to the next frame.
		void End() { on.store(false, std::memory_order_relaxed); }

		[[nodiscard]] bool On() const { return on.load(std::memory_order_relaxed); }

	private:
		std::atomic<bool> on = false;
	};

	// A flag of a scene, from the last template down its chain, as the engine reads it.
	template <class Scene>
	[[nodiscard]] constexpr bool HasFlag(const Scene* a_scene, std::uint32_t a_bit)
	{
		while (a_scene->templateScene) {
			a_scene = a_scene->templateScene;
		}
		return (a_scene->flags >> a_bit & 1) != 0;
	}

	// Calls of one kind (refused, or let through), counted once per stretch: the manager asks again every frame while the
	// crosshair stays there. Used from any thread.
	class Calls
	{
	public:
		using Clock = std::chrono::steady_clock;

		static constexpr auto          AGAIN = std::chrono::seconds(2);  // not asked for this long: the next one is a new one
		static constexpr std::uint32_t MAX_LOGGED = 10;                  // this many of a run are named in the log

		// A call with a_scene. Its number when it is to be logged (by the caller, with no lock held), else 0.
		[[nodiscard]] std::uint32_t Add(std::uint32_t a_scene, Clock::time_point a_now)
		{
			const std::scoped_lock lock(mutex);
			const auto             count = total.load(std::memory_order_relaxed);
			const bool             same = count != 0 && a_scene == scene && a_now - last < AGAIN;
			scene = a_scene;
			last = a_now;
			if (same) {
				return 0;
			}
			total.store(count + 1, std::memory_order_relaxed);
			return count < MAX_LOGGED ? count + 1 : 0;
		}

		// Both without the lock.
		[[nodiscard]] std::uint32_t Total() const { return total.load(std::memory_order_relaxed); }
		[[nodiscard]] bool          AllLogged() const { return Total() >= MAX_LOGGED; }

	private:
		std::mutex                 mutex;
		std::uint32_t              scene = 0;
		Clock::time_point          last{};
		std::atomic<std::uint32_t> total = 0;
	};
}
