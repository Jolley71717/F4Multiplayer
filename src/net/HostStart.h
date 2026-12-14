#pragma once

#include "CrashReport.h"
#include "LogRotation.h"
#include "ReportBundle.h"

#include <array>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ios>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

// Hosting is remembered for the next launch (bHost = true in the ini) only once it has worked: once our own game is
// welcomed by our own server. A crash while hosting starts (the server's start, our own connection to it) used to leave
// bHost on, written as Host a session was picked: every launch then hosted again at world load (a crash loop if the
// crash repeated), and a friend's invite or Join Game was refused while bHost was on, which a player reads as "I can't
// join my friend".
// So a start leaves a marker file beside the sessions (F4Multiplayer_hosting.txt) until our game is welcomed, or the
// start ends without a crash (it failed, Stop hosting, another character, the game quit). A launch that finds the marker
// knows the last start never got going: bHost goes off, the player is told, and Host a session tries again (and is
// remembered once it works). An ini from an older version, which wrote bHost before hosting worked and left no marker,
// is judged by the last launch's crash report instead (StartCrashed). This is the game-free part, which the tests run.
namespace HostStart
{
	// Beside the sessions and the player id (My Games\Fallout4\F4SE). The dev channel's own, as its bans are: a rig run
	// that crashed while hosting started never turns off a player's hosting.
	constexpr std::string_view MARKER = "F4Multiplayer_hosting.txt";
	constexpr std::string_view DEV_MARKER = "F4Multiplayer.dev_hosting.txt";

	inline std::filesystem::path MarkerPath(const std::filesystem::path& a_folder, bool a_dev)
	{
		return a_folder / (a_dev ? DEV_MARKER : MARKER);
	}

	// The marker's text: for a player who finds the file, what it is.
	constexpr std::string_view MARKER_TEXT =
		"F4Multiplayer: hosting was starting and our own game was not in it yet. If the game closed before it was, the next "
		"launch turns bHost off (hosting didn't get going). This file goes once hosting has started.\n";

	// True when written.
	inline bool WriteMarker(const std::filesystem::path& a_path)
	{
		std::ofstream out{ a_path, std::ios::binary | std::ios::trunc };
		out << MARKER_TEXT;
		return static_cast<bool>(out.flush());
	}

	// True when it is gone (or was never there).
	inline bool RemoveMarker(const std::filesystem::path& a_path)
	{
		std::error_code ec;
		std::filesystem::remove(a_path, ec);
		return !ec;
	}

	inline bool MarkerThere(const std::filesystem::path& a_path)
	{
		std::error_code ec;
		return std::filesystem::exists(a_path, ec) && !ec;
	}

	// --- What a start does, and when bHost is written ---

	struct Steps
	{
		bool writeMarker = false;   // the marker goes down: the start may crash from here
		bool removeMarker = false;  // the start is over, worked or not, without a crash
		bool rememberHost = false;  // write bHost = true: the start that was asked to be remembered worked
	};

	// One per game. a_remember: the start is the menu's Host a session (bHost is written once it works); the ini's bHost
	// starting at world load is no new wish to remember (it is in the ini already).
	class Tracker
	{
	public:
		// Just before the server starts (the start may crash in there).
		Steps Starting(bool a_remember)
		{
			pending = true;
			remember = remember || a_remember;
			return { .writeMarker = true };
		}

		// Our own game was welcomed by our own server: hosting works.
		Steps Welcomed()
		{
			if (!pending) {
				return {};
			}
			pending = false;
			return { .removeMarker = true, .rememberHost = std::exchange(remember, false) };
		}

		// The server stopped or never started, without a crash. a_byPlayer: Stop hosting (or a failed menu start), which
		// drops the wish to remember; a stop by the game (another character loaded, the game quitting) keeps it for the
		// start that follows, so a menu Host still gets remembered once the next start works.
		Steps Ended(bool a_byPlayer)
		{
			if (a_byPlayer) {
				remember = false;
			}
			return { .removeMarker = std::exchange(pending, false) };
		}

		[[nodiscard]] bool Pending() const { return pending; }
		[[nodiscard]] bool Remember() const { return remember; }

	private:
		bool pending = false;
		bool remember = false;
	};

	// --- At launch ---

	// The plugin version a crash report names: "0.21.1.0" (four numbers, as F4SE formats it; fewer are zeros).
	using Version = std::array<std::uint32_t, 4>;

	// The last version that wrote bHost before hosting worked and left no marker.
	constexpr Version LAST_WITHOUT_MARKER{ 0, 29, 2, 0 };

	inline std::optional<Version> ParseVersion(std::string_view a_text)
	{
		Version out{};
		std::size_t part = 0;
		while (!a_text.empty()) {
			if (part == out.size()) {
				return std::nullopt;
			}
			const auto end = a_text.find('.');
			const auto number = a_text.substr(0, end);
			const auto [at, ec] = std::from_chars(number.data(), number.data() + number.size(), out[part]);
			if (ec != std::errc{} || at != number.data() + number.size() || number.empty()) {
				return std::nullopt;
			}
			++part;
			if (end == std::string_view::npos) {
				break;
			}
			a_text.remove_prefix(end + 1);
			if (a_text.empty()) {
				return std::nullopt;  // "0.29."
			}
		}
		return part == 0 ? std::nullopt : std::optional{ out };
	}

	// What the head of one of the mod's crash reports (CrashReport::WriteReport) says.
	struct CrashHead
	{
		Version version{};
		bool    hosting = false;  // "the session: hosting, N players"
		bool    joined = false;   // "the session: joined a friend's game, ..."
		std::uint32_t players = 0;
	};

	inline std::optional<CrashHead> ReadHead(std::string_view a_text)
	{
		constexpr std::string_view START = "F4Multiplayer ";
		constexpr std::string_view TITLE = " crash report";
		if (!a_text.starts_with(START)) {
			return std::nullopt;
		}
		const auto titleAt = a_text.find(TITLE);
		const auto lineEnd = a_text.find('\n');
		if (titleAt == std::string_view::npos || (lineEnd != std::string_view::npos && titleAt > lineEnd)) {
			return std::nullopt;
		}
		const auto version = ParseVersion(a_text.substr(START.size(), titleAt - START.size()));
		if (!version) {
			return std::nullopt;
		}
		CrashHead head{ .version = *version };
		constexpr std::string_view SESSION = "; the session: ";
		const auto sessionAt = a_text.find(SESSION);
		if (sessionAt == std::string_view::npos) {
			return std::nullopt;
		}
		auto rest = a_text.substr(sessionAt + SESSION.size());
		const auto readPlayers = [&](std::string_view a_after) {
			rest.remove_prefix(a_after.size());
			if (rest.starts_with(", ")) {
				rest.remove_prefix(2);
				if (const auto [at, ec] = std::from_chars(rest.data(), rest.data() + rest.size(), head.players); ec != std::errc{}) {
					head.players = 0;
				}
			}
		};
		if (rest.starts_with(CrashReport::Describe(CrashReport::Session::kHosting))) {
			head.hosting = true;
			readPlayers(CrashReport::Describe(CrashReport::Session::kHosting));
		} else if (rest.starts_with(CrashReport::Describe(CrashReport::Session::kJoined))) {
			head.joined = true;
			readPlayers(CrashReport::Describe(CrashReport::Session::kJoined));
		} else if (!rest.starts_with(CrashReport::Describe(CrashReport::Session::kNone))) {
			return std::nullopt;
		}
		return head;
	}

	// The text of the mod's newest crash report in a_folder (the log's), when it is the last launch's: written no more than a
	// minute before that launch's log last was, or after (ReportBundle's rule for a crash logger's log). Its first few
	// hundred bytes are enough (the head). None when there is no such report, or no previous log to tie it to.
	inline std::optional<std::string> LastLaunchCrash(const std::filesystem::path& a_folder, std::string_view a_logName)
	{
		std::vector<std::string> names;
		std::error_code          ec;
		for (std::filesystem::directory_iterator it{ a_folder, ec }, end; !ec && it != end; it.increment(ec)) {
			names.push_back(ReportBundle::Utf8(it->path().filename()));
		}
		const auto newest = ReportBundle::Newest(names, CrashReport::FILE_PREFIX);
		if (!newest) {
			return std::nullopt;
		}
		const auto report = a_folder / ReportBundle::Path(*newest);
		const auto previousLog = LogRotation::Kept(a_folder / ReportBundle::Path(a_logName), 1);
		std::error_code reportEc;
		std::error_code logEc;
		const auto      reportAt = std::filesystem::last_write_time(report, reportEc);
		const auto      logAt = std::filesystem::last_write_time(previousLog, logEc);
		if (reportEc || logEc || reportAt < logAt - std::chrono::minutes{ 1 }) {
			return std::nullopt;
		}
		std::ifstream in{ report, std::ios::binary };
		std::string   head(1024, '\0');
		in.read(head.data(), static_cast<std::streamsize>(head.size()));
		head.resize(static_cast<std::size_t>(in.gcount()));
		return head;
	}

	enum class AtLaunch
	{
		kAsSet,        // bHost as the ini has it
		kUnfinished,   // bHost on, and the last start never got going (the marker): bHost goes off
		kStartCrashed, // bHost on, from a version that left no marker, and its last launch crashed alone or before hosting
	};

	// a_host: the ini's bHost. a_marker: the marker is there. a_lastCrash: the last launch's crash report's text, if it
	// crashed and the mod wrote one.
	inline AtLaunch Decide(bool a_host, bool a_marker, const std::optional<std::string>& a_lastCrash)
	{
		if (!a_host) {
			return AtLaunch::kAsSet;  // a menu Host that crashed was never written: nothing to turn off
		}
		if (a_marker) {
			return AtLaunch::kUnfinished;
		}
		if (!a_lastCrash) {
			return AtLaunch::kAsSet;
		}
		const auto head = ReadHead(*a_lastCrash);
		// A version with the marker crashed outside a start (the marker says when one was going).
		if (!head || head->version > LAST_WITHOUT_MARKER) {
			return AtLaunch::kAsSet;
		}
		// An older version: a crash while no session was seen (the start, or the load before it), or while hosting with
		// only our own game (hosting just started, or nobody came) may well be the start's. A session with friends in it
		// had started.
		const bool alone = !head->joined && (!head->hosting || head->players <= 1);
		return alone ? AtLaunch::kStartCrashed : AtLaunch::kAsSet;
	}
}
