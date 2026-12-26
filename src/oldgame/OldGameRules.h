#pragma once

#include "GameVersions.h"
#include "IniFile.h"
#include "Protocol.h"
#include "game/Gait.h"
#include "game/UiAddressEntry.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// The EXPERIMENTAL support for old Fallout 4 (1.10.163), its decisions only: no game needed, so they are unit tested.
// The game side is OldGame.cpp. docs/OLDGEN.md says what works, what is off and how to test it.
//
// On 1.10.163 none of the mod's ordinary parts run. They read the current game's code by addresses that game lacks, so a
// small core of its own runs instead: it joins a server, tells the others where our player is, and shows them as
// stand-ins. On every other game nothing here runs.
namespace OldGameRules
{
	using Clock = std::chrono::steady_clock;

	// The setting that turns it on, in F4Multiplayer.ini. Off unless it is there and says true. It is not in the ini the
	// mod writes: only someone who read docs/OLDGEN.md is meant to have it.
	inline constexpr std::string_view SETTING = GameVersions::OLD_GAME_SETTING;

	[[nodiscard]] inline bool Enabled(std::string_view a_ini)
	{
		auto value = IniFile::GetValue(a_ini, SETTING).value_or("");
		std::ranges::transform(value, value.begin(), [](char a_c) { return a_c >= 'A' && a_c <= 'Z' ? static_cast<char>(a_c - 'A' + 'a') : a_c; });
		return value == "true" || value == "1";
	}

	// Old and current games never share a session. The hello names the game's version (Protocol::Hello::gameVersion), and a
	// session has one version (common/GameCheck.h). A session saved on an empty server is not asked its version, so the load
	// order's hash has the game's name in front too, and the hello has no plugin list. A server takes a hello without a
	// list only by its hash (common/Server.cpp), so even without the version
	//  - an old game is refused by a session of current games (another hash, and no list to translate by), and
	//  - a current game is refused by a session an old game began (the session then has no list either).
	// Two old games with the same plugins in the same order have the same hash. With the same order nothing needs
	// translating, which is as well, because this core shares no list to translate by.
	inline constexpr std::string_view GAME_NAME = "Fallout 4 1.10.163";
	inline constexpr std::string_view GAME_VERSION = "1.10.163";

	[[nodiscard]] inline std::uint32_t SessionHash(std::vector<std::string> a_plugins)
	{
		a_plugins.insert(a_plugins.begin(), std::string{ GAME_NAME });
		return Protocol::LoadOrderHash(a_plugins);
	}

	// The messages this core acts on. Every other one is dropped unread: the session's world is not shared here.
	[[nodiscard]] constexpr bool Hears(Protocol::MessageType a_type)
	{
		using enum Protocol::MessageType;
		switch (a_type) {
		case kWelcome:
		case kReject:
		case kChallenge:
		case kPasswordProof:
		case kJoinWait:
		case kRemoved:
		case kPlayerJoined:
		case kPlayerLeft:
		case kRenamed:
		case kPlayerLoading:
		case kPlayerStates:
		case kPlayerEquipment:
			return true;
		default:
			return false;
		}
	}

	// Where someone is: an interior cell, or a worldspace outside (Protocol::PlayerState).
	struct Spot
	{
		std::uint32_t cell = 0;
		std::uint32_t worldspace = 0;
		float         x = 0.0f, y = 0.0f, z = 0.0f;
	};

	// How near a friend's stand-in is placed, and how far it is let go of. The cells around the player reach at least 8,192
	// units with the game's default uGridsToLoad (5 cells of 4,096, the player anywhere in the middle one), so one is
	// placed well inside what is loaded, and is gone before it could stand in a cell that isn't.
	inline constexpr float PLACE_WITHIN = 6000.0f;
	inline constexpr float KEEP_WITHIN = 7500.0f;

	[[nodiscard]] inline bool ShowsHere(const Spot& a_us, const Spot& a_them, bool a_shown)
	{
		if (a_us.cell != a_them.cell || a_us.worldspace != a_them.worldspace || (a_us.cell == 0 && a_us.worldspace == 0)) {
			return false;
		}
		const float dx = a_us.x - a_them.x;
		const float dy = a_us.y - a_them.y;
		const float reach = a_shown ? KEEP_WITHIN : PLACE_WITHIN;
		return dx * dx + dy * dy <= reach * reach;  // false for a NaN
	}

	// Which way someone goes against the way they face, as the animation graph's Direction has it: a part of a turn, 0
	// forward, 0.25 right, 0.5 back, 0.75 left. a_heading is the game's (radians, clockwise from north, which is +y).
	[[nodiscard]] inline float Direction(float a_vx, float a_vy, float a_heading)
	{
		if (a_vx == 0.0f && a_vy == 0.0f) {
			return 0.0f;
		}
		const float turns = (std::atan2(a_vx, a_vy) - a_heading) / (2.0f * std::numbers::pi_v<float>);
		return std::isfinite(turns) ? turns - std::floor(turns) : 0.0f;
	}

	// A speed no one walks or runs at: a door, a load or a console move. It is not sent as a speed.
	inline constexpr float JUMPED = 2000.0f;
	// Under this many units a second they stand.
	inline constexpr float MOVING = 10.0f;

	// The move events a stand-in's graph is told: one as it sets off, one as it stops, and the same again now and then
	// (a graph busy with something else refuses one, and would slide or walk on the spot for good).
	struct Legs
	{
		static constexpr auto AGAIN = std::chrono::seconds(2);

		enum class Tell
		{
			kNothing,
			kStart,
			kStillMoving,  // the same again: a graph that moves as told refuses it
			kStop,
		};

		bool              moving = false;
		Clock::time_point told{};

		// Walk or run. The graph never picks it by Speed (game/Gait.h): one that was told nothing keeps the gait it was
		// built with, and a new body then went at a walk's pace in another gait's clip.
		Gait::Kind        gait = Gait::Kind::kWalk;
		Gait::WalkPace    walkPace;
		float             gaitSpeed = 0.0f;
		Clock::time_point gaitAt{};

		// The gait for this frame. True when it is another than the last one.
		bool Pace(float a_speed, std::uint16_t a_moveMode, Clock::time_point a_now)
		{
			const float seconds = gaitAt == Clock::time_point{} ? 0.0f : std::chrono::duration<float>(a_now - gaitAt).count();
			gaitAt = a_now;
			gaitSpeed = Gait::Smoothed(gaitSpeed, a_speed, seconds);
			const auto next = Gait::Pick(gaitSpeed, gait, walkPace.Filter(a_moveMode, a_speed, gaitSpeed, seconds));
			return std::exchange(gait, next) != next;
		}

		Tell Next(float a_speed, Clock::time_point a_now)
		{
			const bool now = a_speed >= MOVING;
			if (now == moving && told != Clock::time_point{} && a_now - told < AGAIN) {
				return Tell::kNothing;
			}
			const bool same = std::exchange(moving, now) == now && told != Clock::time_point{};
			told = a_now;
			return !now ? Tell::kStop : same ? Tell::kStillMoving : Tell::kStart;
		}

		// Crouched or upright. True when the graph is to be told: as they crouch or stand up, for a new body, and the same
		// again now and then.
		bool              sneaking = false;
		Clock::time_point stanceTold{};
		bool Stance(bool a_sneaking, Clock::time_point a_now)
		{
			if (a_sneaking == sneaking && stanceTold != Clock::time_point{} && a_now - stanceTold < AGAIN) {
				return false;
			}
			sneaking = a_sneaking;
			stanceTold = a_now;
			return true;
		}
	};

	// The addresses the menu offers beside the ini's own: the recent ones, without the ini's own again. The same one with
	// and without the default port is one address.
	[[nodiscard]] inline std::vector<std::string> OtherAddresses(std::string_view a_own, const std::vector<std::string>& a_recent, std::uint16_t a_port)
	{
		const auto same = [&](std::string_view a_one, std::string_view a_other) {
			std::string_view oneHost;
			std::string_view otherHost;
			std::uint16_t    onePort = 0;
			std::uint16_t    otherPort = 0;
			return UiAddressEntry::Split(a_one, oneHost, onePort, a_port) && UiAddressEntry::Split(a_other, otherHost, otherPort, a_port) && onePort == otherPort &&
			       UiAddressEntry::detail::SameAddress(oneHost, otherHost);
		};
		std::vector<std::string> out;
		for (const auto& address : a_recent) {
			if (!same(address, a_own) && std::ranges::none_of(out, [&](const std::string& a_other) { return same(address, a_other); })) {
				out.push_back(address);
			}
		}
		return out;
	}

	// A key that counts once, as it goes down. One already down at the first look doesn't count.
	struct KeyPress
	{
		bool down = true;

		bool Look(bool a_down)
		{
			return !std::exchange(down, a_down) && a_down;
		}
	};

	// Esc while the menu is in the middle of the screen, where the game keeps it from the menu. It counts the look after the
	// key has come up again: closed any sooner, the game's own Esc finds no menu in its way and opens the pause menu
	// (UiPages::Frame does the same on the current game).
	struct EscWatch
	{
		bool down = false;
		bool armed = false;  // went down with the menu open
		bool up = false;     // and has come up

		bool Look(bool a_down, bool a_open)
		{
			const bool counts = std::exchange(up, false) && a_open;
			if (a_down && !down) {
				armed = a_open;
			} else if (!a_down && down) {
				up = std::exchange(armed, false);
			}
			down = a_down;
			return counts;
		}
	};
}
