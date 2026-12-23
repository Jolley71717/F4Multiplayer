#pragma once

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <utility>
#include <vector>

// Whether the scene the player is in still goes on, free of the game (StoryShare keeps one Watch).
//
// A mission's move waits for the end of a scene the player is in, and of a conversation. A scene can stand still for good: it
// waits for someone to arrive who can't, or for a player who has walked away. The friends would then go on alone. So one in which
// nothing has happened for HANGS of play, in the same phase and with nobody in it speaking, holds a mission's move no more. The
// conversation menu holds without limit: the player is choosing. So does a ride in a vertibird, whoever's scene it is: the scene
// waits for the flight to end, in one phase and often in silence, and a player taken out of the seat would be lost to it.
//
// The base game's scenes that take the player's controls are left out: an opening, a vertibird ride or an execution stands still
// for as long as it likes, and a player taken out of one can be left without their controls or their quest.
//
// Only the stages and moves of a shared story go past it. The base game's own quests wait for a scene as before
// (QuestSync::PlayerBusy).
namespace SceneHang
{
	using Clock = std::chrono::steady_clock;

	inline constexpr std::chrono::seconds HANGS{ 120 };

	// The scene the player is in, as the game shows it at a poll.
	struct Seen
	{
		std::uint32_t scene = 0;      // 0: none
		std::uint32_t phase = 0;
		bool          game = false;   // a quest's of the game's own files, or of no file that can be told
		bool          speaks = false; // someone of the scene, or the player
		bool          menu = false;   // the conversation menu is open
		bool          bound = false;  // the player's controls are taken, or they sit
		bool          rides = false;  // in a vertibird or whatever else carries them, not just in a seat
	};

	class Watch
	{
	public:
		// a_played: the play since the last poll, none while the game is paused, a menu is open or a place loads.
		void Advance(const Seen& a_seen, Clock::duration a_played, Clock::time_point a_now)
		{
			if (a_seen.scene != _seen.scene) {
				_still = {};
				_keeps = false;
				_told = false;
				_since = a_now;
			} else if (a_seen.phase != _seen.phase || a_seen.speaks || a_seen.menu || a_seen.rides) {
				_still = {};
				_told = false;
			} else {
				_still += a_played;
			}
			// Seen twice in a row: the conversation menu's own hold on the controls ends a moment after the menu.
			_keeps = _keeps || (a_seen.game && a_seen.bound && _seen.bound && a_seen.scene == _seen.scene);
			_seen = a_seen;
		}

		// Whether this scene, the player's now, stands still and holds a mission's move no more.
		bool Hangs(std::uint32_t a_scene) const { return a_scene != 0 && a_scene == _seen.scene && !_keeps && !_seen.menu && !_seen.rides && _still >= HANGS; }

		// True once for each time it stands still: to be told in the log.
		bool Tell() { return !std::exchange(_told, true); }

		std::uint32_t     Phase() const { return _seen.phase; }
		Clock::duration   Still() const { return _still; }
		Clock::time_point Since() const { return _since; }  // when the player was first seen in it

		void Clear() { *this = {}; }

	private:
		Seen              _seen;
		Clock::duration   _still{};
		Clock::time_point _since{};
		bool              _keeps = false;  // of the game's own, and the player's controls were taken in it
		bool              _told = false;
	};

	// The controls that scripts have taken from the player, by the quest they are of, so that those a scene took are given back as
	// it is left. Written from the scripts' calls (StoryNatives).
	class Takes
	{
	public:
		static constexpr std::size_t MAX = 256;

		struct Take
		{
			std::uint32_t     layer = 0;
			std::uint32_t     user = 0, other = 0;  // the events it turned off
			std::uint32_t     scene = 0;            // whose own script it was, or none: a line's, a stage's
			Clock::time_point at{};
		};

		void Took(std::uint32_t a_quest, const Take& a_take)
		{
			if (_count < MAX) {
				_quests[a_quest].push_back(a_take);
				++_count;
			}
		}

		// Those of this scene: its own scripts', and what the rest of its quest took since the player was in it. a_lets(layer): what
		// it lets through now, user and other events; what is let through again was given back. Each is told once.
		template <class Lets>
		std::vector<Take> Of(std::uint32_t a_quest, std::uint32_t a_scene, Clock::time_point a_since, Lets&& a_lets)
		{
			constexpr std::chrono::seconds BEFORE{ 1 };  // the scene is seen at a poll, a moment after it began
			std::vector<Take>              taken;
			const auto                     it = _quests.find(a_quest);
			if (it == _quests.end()) {
				return taken;
			}
			_count -= std::erase_if(it->second, [&](const Take& t) {
				if (t.scene != a_scene && t.at < a_since - BEFORE) {
					return false;
				}
				if (const std::optional<std::pair<std::uint32_t, std::uint32_t>> lets = a_lets(t.layer)) {
					const auto user = t.user & ~lets->first, other = t.other & ~lets->second;
					if (user != 0 || other != 0) {
						taken.push_back({ t.layer, user, other, t.scene, t.at });
					}
				}
				return true;
			});
			if (it->second.empty()) {
				_quests.erase(it);
			}
			return taken;
		}

		// Now and then: what was given back, or whose layer is gone, is no longer kept.
		template <class Lets>
		void Tidy(Lets&& a_lets)
		{
			for (auto& [quest, takes] : _quests) {
				_count -= std::erase_if(takes, [&](const Take& t) {
					const std::optional<std::pair<std::uint32_t, std::uint32_t>> lets = a_lets(t.layer);
					return !lets || ((t.user & ~lets->first) == 0 && (t.other & ~lets->second) == 0);
				});
			}
			std::erase_if(_quests, [](const auto& q) { return q.second.empty(); });
		}

		bool Any() const { return !_quests.empty(); }
		void Clear() { *this = {}; }

	private:
		std::map<std::uint32_t, std::vector<Take>> _quests;
		std::size_t                                _count = 0;
	};
}
