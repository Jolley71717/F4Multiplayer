#pragma once

#include <string>
#include <string_view>

// The bug report a player attaches to a GitHub issue (ReportBundle.h says what it holds and why it is one text file;
// ReportScrub.h what is taken out). Written:
//   - on demand: the menu's About page ("Write a bug report") and the dev channel's `report`;
//   - right after a hang report, on the hang watch's thread (the game is frozen, not broken: files and the heap work);
//   - after a crash at the next launch, once Steam is up (Frame): the crash filter runs on a thread whose heap and
//     locks the crash may have broken, so it writes only its own short report, and a crash logger writes its log after
//     ours. A game that won't start at all has dist/F4Multiplayer-report.ps1 instead.
// Each write logs where the file is (the user's folder as %USERPROFILE%) and says so on the HUD.
namespace BugReport
{
	// At plugin load, after the log is open: the Windows user's name, folders and the computer's name, read now and
	// kept (a hang may hold the locks that reading them takes).
	void Install();

	// A name seen this launch, to be taken out of the report: ours (shown as <you>), a session player's (<player A>,
	// <player B>, ... in the order seen) or a Steam friend's (<friend A>, ...). Kept in memory only. Any thread.
	enum class Name
	{
		kOwn,
		kPlayer,
		kFriend,
	};
	// a_alsoAs: the same person's name written another way (as the server cleaned it), given the same label. "Player 3",
	// what a nameless player is called, is no name and is left alone.
	void Note(std::string_view a_name, Name a_kind, std::string_view a_alsoAs = {});

	enum class Why
	{
		kAsked,       // the menu's button
		kDev,         // the dev channel
		kAfterCrash,  // at start-up, for a crash or hang of an earlier launch that has no report yet
		kHang,        // the hang watch, right after its report
	};

	struct Result
	{
		bool        written = false;
		std::string file;   // the report's file name
		std::string shown;  // its path as logged, %USERPROFILE% for the user's folder
		std::string error;  // why it wasn't written
		std::string stamp;  // its "2026-11-04_07-04-37": friends' files are named by it (ReportBundle::FriendFile)
	};

	// Writes the report now and says so in the log and on the HUD. Any thread; one at a time (a second at the same
	// moment is refused: "busy").
	Result Write(Why a_why);

	// Friends' logs in one bug report (net/FriendReports.h). Ours for a_player's report: made and scrubbed now and saved
	// next to the log; a_text is then exactly what the file holds, and stays empty when it couldn't be written. Says so in
	// the log alone. Main thread.
	Result WriteForFriend(std::uint32_t a_player, std::string& a_text);

	// Saves a_player's report, as it came, beside ours of a_stamp, through our own scrub. Any thread; waits for one being written.
	Result SaveFriend(const std::string& a_stamp, std::uint32_t a_player, std::string_view a_text);

	// The game's data is loaded (F4SE's kGameDataReady).
	void OnDataReady();

	// Main thread, every frame: once, when Steam is up or 20 s after the data was ready, writes the report a crash or
	// hang of an earlier launch left without one (ReportBundle::NeedsReport), on a thread of its own.
	void Frame();
}
