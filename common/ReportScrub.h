#pragma once

#include <string>
#include <string_view>
#include <vector>

// The bug report's scrub (src/ReportBundle.h makes the report, src/BugReport.cpp knows the names). Players attach the
// report to public GitHub issues, and the files it gathers are not all as careful as today's log: a log from an older
// build named players ('Alice' joined as player 2), the Steam account ("Steam: ready as Alice (7656...)") and a file's
// whole path; a crash logger's log names the Windows user in its paths; a hang or crash report of ours never does, but
// is scrubbed the same. So every line of every file goes through Line:
//   - the lines older builds wrote with a name in them (OldLines in ReportScrub.cpp), whoever the name is;
//   - the folders a_known lists (the user's profile, a Documents folder elsewhere), with either slash or doubled
//     backslashes, and the user folder of any other path under Users\ or /home/ (Wine's and Proton's too);
//   - the names a_known lists (our Steam name, the session's players, friends, the Windows user and computer names),
//     as whole words, in any case for names of three letters or more;
//   - what Redact::Scrub takes out of every log line (SteamID64s, IPv4 addresses), and also SteamIDs written as
//     [U:1:n], STEAM_0:1:n or in hex, IPv6 addresses, e-mail addresses and Steam profile names in a community URL.
// Pure and game-free; dist/F4Multiplayer-report.ps1 does the same for a game that won't start, and both are checked on
// the same cases (tests/ReportScrubCases.txt).
namespace ReportScrub
{
	// What stands in for what was taken out.
	inline constexpr std::string_view PLAYER = "<player>";    // a name an older build logged
	inline constexpr std::string_view YOU = "<you>";          // our own Steam name, where an older build logged it
	inline constexpr std::string_view FRIEND = "<friend>";    // a Steam friend an older build logged
	inline constexpr std::string_view ADDRESS = "<address>";  // a host name or address an older build logged
	inline constexpr std::string_view USER = "<user>";        // the user folder of a path not in a_known
	inline constexpr std::string_view EMAIL = "<email>";
	inline constexpr std::string_view VANITY = "<vanity>";    // a Steam profile's custom URL name

	struct Known
	{
		struct Entry
		{
			std::string text;   // what is taken out
			std::string label;  // what goes in its place ("%USERPROFILE%", "<player A>")
		};
		std::vector<Entry> paths;  // folders: matched as a path prefix, with any slashes
		std::vector<Entry> names;  // names: matched as whole words
	};

	// a_line (one line, no line break) with all of the above taken out.
	std::string Line(std::string_view a_line, const Known& a_known);

	// Every line of a_text through Line; the line breaks ("\n" or "\r\n") stay as they are.
	std::string Text(std::string_view a_text, const Known& a_known);

	// A Windows user name so common it is no one's ("User", "Admin", "Owner", Proton's "steamuser"): taken out of paths,
	// but not out of the text as a word (it would take "user" out of every sentence).
	bool IsCommonUserName(std::string_view a_name);

	// "Player 3", in any case: what a player with no name is called, and what the log calls every player. Never noted as
	// a name (it would take "player 3" out of every line about them).
	bool IsNumberedPlayer(std::string_view a_name);
}
