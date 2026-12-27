#pragma once

#include <chrono>
#include "GameCheck.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

// What becomes of a Steam lobby our player asked for, made or joined. Free of Steam and of the game, so the tests run all of it;
// Steam.cpp does what is decided here.

namespace LobbyRules
{
	// A game that joined a_lobby (doesn't host) and finds itself its owner: the host is gone from it, by a crash or a lost link
	// to Steam, and Steam passed it on. It is left: who would join it finds nobody hosting. a_owner 0: not known.
	[[nodiscard]] constexpr bool Inherited(bool a_hosting, std::uint64_t a_lobby, std::uint64_t a_owner, std::uint64_t a_self)
	{
		return !a_hosting && a_lobby != 0 && a_owner != 0 && a_owner == a_self;
	}

	// Whether Steam names an owner of a lobby who isn't us. a_owner 0: not known, which is said of a lobby just made too.
	[[nodiscard]] constexpr bool SomebodyElses(std::uint64_t a_owner, std::uint64_t a_self)
	{
		return a_owner != 0 && a_owner != a_self;
	}

	// Whether the host lets a_user's connection in: those in its lobby, and its Steam friends. a_membersOnly (old Fallout 4):
	// those in its lobby alone.
	[[nodiscard]] constexpr bool Lets(bool a_hosting, std::uint64_t a_user, bool a_member, bool a_friend, bool a_membersOnly)
	{
		return a_hosting && a_user != 0 && (a_member || (a_friend && !a_membersOnly));
	}

	// The lobby data that names the host's game version. Only old Fallout 4 sets it: a lobby without it is the current game's.
	inline constexpr auto GAME_KEY = "f4mp_game";

	// The version a lobby's mark names, as a person reads it. One that is no version is told as the current game's, and never
	// counts as anybody's own (SameGame).
	[[nodiscard]] inline std::string GameOf(std::string_view a_mark)
	{
		return GameCheck::Said(a_mark).value_or(std::string{ GameCheck::TESTED });
	}

	[[nodiscard]] inline bool SameGame(std::string_view a_mark, std::string_view a_ours)
	{
		const auto game = GameCheck::Said(a_mark);
		return game && *game == a_ours;
	}

	// The lobby our player asked to join, until Steam answers. Steam turns down one that is gone, full or closed, and may not
	// answer at all: the player is told either way, once (Failed).
	class Joining
	{
	public:
		using Clock = std::chrono::steady_clock;
		static constexpr std::chrono::seconds ANSWER_WAIT{ 20 };

		void Asked(std::uint64_t a_lobby, Clock::time_point a_now)  // instead of one asked for before
		{
			lobby = a_lobby;
			asked = a_now;
			failed = false;
		}

		[[nodiscard]] std::uint64_t Lobby() const { return lobby; }  // 0: none is waited for

		// Steam's answer for a_lobby (0: it didn't say which). true: it is the one waited for, which it is no longer.
		bool Answered(std::uint64_t a_lobby, bool a_entered)
		{
			if (lobby == 0 || (a_lobby != lobby && (a_entered || a_lobby != 0))) {
				return false;
			}
			lobby = 0;
			failed = !a_entered;
			return true;
		}

		// Entered, and nobody hosts there.
		void NobodyHosts() { failed = true; }

		// true: no answer came in time, and none is waited for any more.
		bool GiveUp(Clock::time_point a_now)
		{
			if (lobby == 0 || a_now - asked < ANSWER_WAIT) {
				return false;
			}
			lobby = 0;
			failed = true;
			return true;
		}

		[[nodiscard]] bool TakeFailed() { return std::exchange(failed, false); }

	private:
		std::uint64_t     lobby = 0;
		Clock::time_point asked{};
		bool              failed = false;
	};
}
