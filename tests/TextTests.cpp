#include "Test.h"

#include "Protocol.h"
#include "ModVersions.h"
#include "SourceTree.h"
#include "Text.h"

#include <algorithm>
#include <filesystem>
#include <ranges>
#include <regex>
#include <map>
#include <set>
#include <string>
#include <vector>

// The mod's own texts: the placeholder formatter, the language files and the guard that keeps a new message from being
// written as a bare English literal.

namespace
{
	// Leaves the language as the plugin has it by default (English, nothing loaded) however a test ends.
	struct English
	{
		English() { Text::Use("en", {}); }
		~English() { Text::Use("en", {}); }
	};

	std::string FileOf(const std::filesystem::path& a_path)
	{
		return SourceTree::Read(a_path);
	}

	std::vector<std::filesystem::path> LanguageFiles(const std::filesystem::path& a_root)
	{
		std::vector<std::filesystem::path> files;
		std::error_code                    error;
		for (const auto& entry : std::filesystem::directory_iterator{ a_root / "dist" / "lang", error }) {
			if (entry.is_regular_file() && entry.path().extension() == ".txt") {
				files.push_back(entry.path());
			}
		}
		std::ranges::sort(files);
		return files;
	}

	// Whether the statement from a_at on (to its ';') picks between literals: cond ? "a" : "b". A Text call's key
	// ("Text::Get(\"key\")") is no such pick: its ':' is part of a "::".
	bool PicksLiteral(std::string_view a_code, std::size_t a_at)
	{
		const auto end = std::min(a_code.size(), a_code.find(';', a_at));
		for (auto i = a_at; i < end; ++i) {
			const bool colon = a_code[i] == ':' && (i + 1 >= end || a_code[i + 1] != ':') && (i == 0 || a_code[i - 1] != ':');
			if (a_code[i] != '?' && !colon) {
				continue;
			}
			const auto next = a_code.find_first_not_of(" \t\r\n", i + 1);
			if (next < end && (a_code[next] == '"' || a_code.substr(next).starts_with("std::format(\""))) {
				return true;
			}
		}
		return false;
	}

	// Whether a_code calls a_call (its name with the '(') with a text that starts as a literal: "text", or
	// std::format("text", ...).
	bool HandsLiteral(std::string_view a_code, std::string_view a_call, std::size_t a_from = 0)
	{
		const auto at = a_code.find(a_call, a_from);
		if (at == std::string_view::npos) {
			return false;
		}
		auto rest = a_code.substr(at + a_call.size());
		rest.remove_prefix(std::min(rest.size(), rest.find_first_not_of(" \t\r\n")));
		if (rest.starts_with("std::format(")) {
			rest.remove_prefix(12);
			rest.remove_prefix(std::min(rest.size(), rest.find_first_not_of(" \t\r\n")));
		}
		return rest.starts_with('"') || PicksLiteral(a_code, at + a_call.size());
	}

	// The calls in the plugin that show text and are handed a literal (each one is a test failure).
	int ShownLiterals(const std::filesystem::path& a_root)
	{
		int found = 0;
		for (const auto& entry : std::filesystem::recursive_directory_iterator{ a_root / "src" }) {
			const auto ext = entry.path().extension();
			if (!entry.is_regular_file() || (ext != ".cpp" && ext != ".h")) {
				continue;
			}
			const auto text = SourceTree::Read(entry.path());
			const auto name = std::filesystem::relative(entry.path(), a_root).generic_string();
			for (const std::string_view call : { "ShowHUDMessage(", "SetOverrideName(", "DebugNotification(", "ShowMessageBox(" }) {
				for (auto at = text.find(call); at != std::string::npos; at = text.find(call, at + 1)) {
					if (HandsLiteral(text, call, at)) {
						++found;
						Test::Fail(__FILE__, __LINE__, std::format("{} hands {}..) a literal: use a Text key", name, call));
					}
				}
			}
			for (auto at = text.find("SetRichPresence("); at != std::string::npos; at = text.find("SetRichPresence(", at + 1)) {
				const auto end = text.find(';', at);
				const auto status = text.find("\"status\",", at);
				if (status < end && HandsLiteral(text, "\"status\",", status)) {
					++found;
					Test::Fail(__FILE__, __LINE__, std::format("{} sets Steam's status line from a literal: use a Text key", name));
				}
			}
		}
		return found;
	}

	std::vector<std::string> CodesOf(const std::vector<std::filesystem::path>& a_files)
	{
		std::vector<std::string> codes;
		for (const auto& file : a_files) {
			codes.push_back(file.stem().string());
		}
		return codes;
	}
}

TEST("text: placeholders are filled by name, and a missing one stays visible")
{
	CHECK(Text::Expand("{player} killed {victim}", { { "victim", "a Raider" }, { "player", "Sam" } }) == "Sam killed a Raider");
	CHECK(Text::Expand("{n} and {n} again", { { "n", 3 } }) == "3 and 3 again");
	// An argument the text lacks is ignored; a placeholder the arguments lack is left as written.
	CHECK(Text::Expand("Hello {player}", { { "other", "x" } }) == "Hello {player}");
	CHECK(Text::Expand("Hello {player}", {}) == "Hello {player}");
	CHECK(Text::Expand("no placeholders", { { "n", 1 } }) == "no placeholders");
	// Braces that open no name are text.
	CHECK(Text::Expand("a { b } c {} d {", { { "b", "x" } }) == "a { b } c {} d {");
	CHECK(Text::Expand("{n}{n}", { { "n", std::size_t{ 12 } } }) == "1212");
	// What an argument holds is not read again.
	CHECK(Text::Expand("{a}", { { "a", "{b}" }, { "b", "x" } }) == "{b}");
	CHECK(Text::Expand("{player}: 100%", { { "player", "Zed" } }) == "Zed: 100%");
}

TEST("text: a language file is key = text lines")
{
	const auto table = Text::Parse("\xEF\xBB\xBF# a comment\r\n\r\nparty.called = Du hast deine Gruppe gerufen\r\n  menu.close=Schlie\xC3\x9F" "en  \r\nmenu.none_hosting = eins\\nzwei \\\\ drei\r\nno equals sign\r\n= no key\r\n# party.killed = ignored\r\nparty.xp = +{xp} EP\r\n");
	CHECK(table.size() == 4u);
	CHECK(table.at("party.called") == "Du hast deine Gruppe gerufen");
	CHECK(table.at("menu.close") == "Schlie\xC3\x9F" "en");
	CHECK(table.at("menu.none_hosting") == "eins\nzwei \\ drei");
	CHECK(table.at("party.xp") == "+{xp} EP");
	CHECK(!table.contains("party.killed"));
	CHECK(Text::Parse("").empty());
	// A text may hold '=' and '#'.
	CHECK(Text::Parse("k = a = b # c\n").at("k") == "a = b # c");
	CHECK(Text::Escape("a\nb\\c") == "a\\nb\\\\c");
	CHECK(Text::Parse("k = " + Text::Escape("one\ntwo\\n three")).at("k") == "one\ntwo\\n three");
}

TEST("text: a key the language file lacks shows the English")
{
	English english;
	Text::Use("de", Text::Parse("party.called = Du hast deine Gruppe gerufen\nmenu.close =\nmenu.back = Zur\xC3\xBC" "ck\n"));
	CHECK(Text::Get("party.called") == "Du hast deine Gruppe gerufen");
	CHECK(Text::Get("menu.back") == "Zur\xC3\xBC" "ck");
	CHECK(Text::Get("menu.close") == "Close");   // an empty text is a text left to translate
	CHECK(Text::Get("menu.settings") == "Settings");  // not in the file at all
	CHECK(Text::Format("party.teleported", { { "player", "Sam" } }) == "Teleported to Sam");
	CHECK(Text::Language() == "de");
	// A key nobody has shows as itself, so the mistake is seen where it is read.
	CHECK(Text::Get("no.such.key") == "no.such.key");
	// The English is what the log keeps, whatever the player reads.
	Text::Use("de", Text::Parse("party.teleported = Teleportiert zu {player}\n"));
	CHECK(Text::Format("party.teleported", { { "player", "Sam" } }) == "Teleportiert zu Sam");
	CHECK(Text::FormatEnglish("party.teleported", { { "player", "Sam" } }) == "Teleported to Sam");
	// A translation that dropped or misspelled a placeholder shows the fault instead of a gap.
	Text::Use("de", Text::Parse("party.teleported = Teleportiert zu {spieler}\n"));
	CHECK(Text::Format("party.teleported", { { "player", "Sam" } }) == "Teleportiert zu {spieler}");
}

TEST("text: a file saved with a UTF-8 byte order mark still has its first key")
{
	// Notepad's "UTF-8" is with a mark; without the mark removed the first key would be "\xEF\xBB\xBFparty.called".
	const auto table = Text::Parse("\xEF\xBB\xBFparty.called = Du hast deine Gruppe gerufen\nmenu.close = Schlie\xC3\x9F" "en\n");
	CHECK(table.size() == 2u);
	CHECK(table.at("party.called") == "Du hast deine Gruppe gerufen");
	CHECK(table.at("menu.close") == "Schlie\xC3\x9F" "en");
	// Only a mark at the very start is one; the rest of the bytes are text.
	CHECK(Text::Parse("\xEF\xBB\xBF").empty());
	CHECK(Text::Parse("a = 1\n\xEF\xBB\xBF" "b = 2\n").size() == 2u);
	CHECK(!Text::Parse("a = 1\n\xEF\xBB\xBF" "b = 2\n").contains("b"));
}

TEST("text: a file with Windows line endings reads the same as one with Unix ones")
{
	const std::string unix = "# c\nparty.called = Hello\nmenu.none_hosting = one\\ntwo\nparty.xp = +{xp} XP\n";
	std::string       windows;
	for (const char c : unix) {
		if (c == '\n') {
			windows += '\r';
		}
		windows += c;
	}
	CHECK(Text::Parse(windows) == Text::Parse(unix));
	CHECK(Text::Parse(windows).at("party.called") == "Hello");  // no CR left on the end of a text
	CHECK(Text::Parse(windows).at("party.xp") == "+{xp} XP");
	// The last line needs no line end, and blank CRLF lines between texts are skipped.
	CHECK(Text::Parse("a = 1\r\nb = 2").at("b") == "2");
	CHECK(Text::Parse("a = 1\r\n\r\n\r\nb = 2\r\n").size() == 2u);
}

TEST("text: spaces and tabs around the equals sign are optional")
{
	const auto table = Text::Parse("a=one\nb = two\n  c   =   three  \n\td\t=\tfour\t\ne= five six \n");
	CHECK(table.at("a") == "one");
	CHECK(table.at("b") == "two");
	CHECK(table.at("c") == "three");
	CHECK(table.at("d") == "four");
	CHECK(table.at("e") == "five six");  // spaces inside a text stay
	// A key with spaces inside is the key as written, not two.
	CHECK(Text::Parse("menu.close = x\n").contains("menu.close"));
	// Nothing after the sign is an empty text (a text left to translate), not a missing line.
	CHECK(Text::Parse("a =\nb=\n").at("a").empty());
	CHECK(Text::Parse("a =\nb=\n").size() == 2u);
}

TEST("text: a text may hold equals signs, the first one splits the line")
{
	const auto table = Text::Parse("a = x = y\nb = =\nc== d\nd = bHost = false\ne = 100%=full\n");
	CHECK(table.at("a") == "x = y");
	CHECK(table.at("b") == "=");
	CHECK(table.at("c") == "= d");
	CHECK(table.at("d") == "bHost = false");  // as in the "Pon bHost = false" of the Spanish texts
	CHECK(table.at("e") == "100%=full");
	// A '=' in a key's place splits nothing: a line starting with it has no key.
	CHECK(Text::Parse("= x\n").empty());
}

TEST("text: the game's language names map to the language files")
{
	CHECK(Text::CodeFor("en") == "en");
	CHECK(Text::CodeFor("EN") == "en");
	CHECK(Text::CodeFor("fr") == "fr");
	CHECK(Text::CodeFor("de") == "de");
	CHECK(Text::CodeFor("it") == "it");
	CHECK(Text::CodeFor("es") == "es");
	CHECK(Text::CodeFor("esmx") == "es-mx");  // Latin American Spanish has its own file
	CHECK(Text::CodeFor("ESMX") == "es-mx");
	CHECK(Text::CodeFor("es_MX") == "es-mx");
	CHECK(Text::CodeFor("es-ES") == "es");
	CHECK(Text::CodeFor("pl") == "pl");
	CHECK(Text::CodeFor("ru") == "ru");
	CHECK(Text::CodeFor("ptbr") == "pt-br");
	CHECK(Text::CodeFor("pt-BR") == "pt-br");
	CHECK(Text::CodeFor("ja") == "ja");
	CHECK(Text::CodeFor("cn") == "zh-cn");
	CHECK(Text::CodeFor("zh-CN") == "zh-cn");
	CHECK(Text::CodeFor("zhhant") == "zh-tw");
	CHECK(Text::CodeFor("tchinese") == "zh-tw");
	CHECK(Text::CodeFor("ar") == "ar");
	CHECK(Text::CodeFor("en_GB") == "en-gb");
	CHECK(Text::CodeFor("  Russian ") == "ru");
	// Ukrainian is "uk"; "ua" (the country) and the English name pick it too.
	CHECK(Text::CodeFor("uk") == "uk");
	CHECK(Text::CodeFor("ua") == "uk");
	CHECK(Text::CodeFor("UA") == "uk");
	CHECK(Text::CodeFor("uk_UA") == "uk");
	CHECK(Text::CodeFor("Ukrainian") == "uk");
	// What is not known keeps its name, for a language file the player adds.
	CHECK(Text::CodeFor("ko") == "ko");
	CHECK(Text::IsFileCode("zh-tw"));
	CHECK(!Text::IsFileCode(""));
	CHECK(!Text::IsFileCode("..\\..\\x"));
	CHECK(!Text::IsFileCode("a/b"));
	CHECK(!Text::IsFileCode("two words"));
}

TEST("text: every English key is unique and gives the literal the mod showed before")
{
	// The texts as the code wrote them before they moved here (one line per key, with the arguments it filled in).
	struct Case
	{
		const char*              key;
		std::vector<Text::Arg>   args;
		const char*              expected;
	};
	const std::vector<Case> cases = {
		{ "session.connected_shared", {}, "Multiplayer: connected (shared story)" },
		{ "session.connected_own", {}, "Multiplayer: connected (everyone has their own story)" },
		{ "session.connected_shared_fire", {}, "Multiplayer: connected (shared story, friendly fire is on)" },
		{ "session.connected_own_fire", {}, "Multiplayer: connected (everyone has their own story, friendly fire is on)" },
		{ "session.friendly_fire_on", {}, "Multiplayer: friendly fire is on, players can hurt each other" },
		{ "session.friendly_fire_off", {}, "Multiplayer: friendly fire is off" },
		{ "session.storage_on", {}, "Multiplayer: shared storage is on, homes and settlements have one set of containers for everyone" },
		{ "session.storage_off", {}, "Multiplayer: shared storage is off, everyone has their own containers again, with what was left of theirs" },
		{ "session.notice", { { "text", "Wrong password" } }, "Multiplayer: Wrong password" },
		{ "session.player_joined", { { "player", "Sam" } }, "Sam joined" },
		{ "session.player_left", { { "player", "Sam" } }, "Sam left" },
		{ "session.player_renamed", { { "player", "Sam" }, { "name", "Nate" } }, "Sam is now Nate" },
		{ "session.someone_left", {}, "A player left" },
		{ "session.kicked", {}, "Multiplayer: the host removed you from the session" },
		{ "session.banned", {}, "Multiplayer: the host banned you from the session" },
		{ "session.disconnected", {}, "Multiplayer: disconnected" },
		{ "session.too_slow", {}, "Multiplayer: the connection was too slow for all there was to send, so it was closed. Joining again." },
		{ "session.leaving", {}, "Handing your things in the shared containers back to you, then leaving (press again to leave now)" },
		{ "session.stopping", {}, "Handing your friends their things in the shared containers, then stopping (press again to stop now)" },
		{ "session.direct_failed", {}, "Multiplayer: joining by address could not be opened. Friends can still join through Steam." },
		{ "menu.direct", { { "state", "On" } }, "Join by address: On" },
		{ "menu.direct_confirm", { { "port", 7779 } }, "Friends will also be able to join with your address, on your network or over the internet if you forward UDP port 7779. Anyone who can reach that port can try to join, so a password is set. The password is never sent as typed, and you let each friend in by hand. Windows may ask to let Fallout 4 through its firewall: allow it. Friends already in your game stay." },
		{ "menu.direct_turn_on", {}, "Turn on" },
		{ "menu.direct_off_confirm", {}, "Friends who joined by address are dropped. Friends who joined through Steam stay." },
		{ "menu.direct_turn_off", {}, "Turn off" },
		{ "menu.hosting_direct", { { "address", "192.0.2.10" }, { "port", 7779 } }, "Friends on your network join at 192.0.2.10:7779. Over the internet they need your public address (your router shows it) and UDP port 7779 forwarded." },
		{ "menu.hosting_direct_noaddr", { { "port", 7779 } }, "Joining by address is on (UDP port 7779), but this PC's network address was not found." },
		{ "menu.direct_no_password", {}, "No password: anyone who can reach this port can join." },
		{ "reject.join_refused", {}, "The host didn't let you in" },
		{ "reject.join_timeout", {}, "The host didn't answer in time. Try again later." },
		{ "reject.too_many", {}, "Too many wrong passwords from your address. Try again in a few minutes." },
		{ "session.join_waiting", {}, "Multiplayer: waiting for the host to let you in" },
		{ "session.join_asks", { { "name", "Bob" } }, "Multiplayer: Bob wants to join by address. Open Host controls to let them in or turn them away." },
		{ "menu.join_asks", { { "n", 2 } }, "Waiting to join: 2" },
		{ "menu.join_ask", { { "name", "Bob" } }, "Bob wants to join by address." },
		{ "menu.join_let_in", { { "name", "Bob" } }, "Let Bob in" },
		{ "menu.join_refuse", { { "name", "Bob" } }, "Turn Bob away" },
		{ "menu.join_pick", {}, "Someone is waiting for you to let them in. Choose who:" },
		{ "menu.join_nobody", {}, "Nobody is waiting to join." },
		{ "menu.allow_row_all", {}, "Allowed addresses: every address" },
		{ "menu.allow_row_n", { { "n", 2 } }, "Allowed addresses: 2" },
		{ "menu.allow_hint", {}, "Which addresses can join by address. Steam friends and this PC can always join." },
		{ "menu.allow_page_all", {}, "Every address can join by address. Add one to let only the addresses on the list join." },
		{ "menu.allow_page_n", { { "n", 2 } }, "Only the addresses on this list (2) can join by address; this PC always can. Players already in stay. A home address can change: if a friend can't join, ask for their address again." },
		{ "menu.allow_add", {}, "Add an address" },
		{ "menu.allow_add_hint", {}, "An IPv4 address like 203.0.113.7, or a range like 198.51.100.0/24. The first one turns the list on: then only the addresses on it can join by address." },
		{ "menu.allow_add_button", {}, "Add to the list" },
		{ "menu.allow_bad", {}, "That is not an IPv4 address or range. Type one like 203.0.113.7 or 198.51.100.0/24." },
		{ "menu.allow_remove", { { "address", "203.0.113.x" } }, "Remove 203.0.113.x" },
		{ "menu.allow_off", {}, "Let every address join" },
		{ "menu.allow_off_confirm", {}, "Turn the list off? Then every address can join by address again. Players already in stay." },
		{ "menu.allow_off_button", {}, "Turn the list off" },
		{ "session.hosting_cant_join", { { "key", "F1" } }, "Multiplayer: you're hosting, so you can't join friends. Pick Stop hosting in the F1 menu first." },
		{ "session.cant_enter", {}, "Multiplayer: that game can't be joined. It may have ended, or it is full." },
		{ "session.no_relay", {}, "Multiplayer: not joined. Steam couldn't be set to use its relays, and without them the host could see your IP address." },
		{ "session.host_waits_for_world", { { "key", "F1" } }, "Multiplayer: this game is set to host (bHost = true in F4Multiplayer.ini), so it can't join friends. Pick Stop hosting in the F1 menu, or set bHost = false." },
		{ "session.host_off_unfinished", { { "key", "F1" } }, "Multiplayer: hosting didn't finish starting last time (the game closed first), so this game won't host on its own. Pick Host a session in the F1 menu to host." },
		{ "session.call_guard", { { "call", "ws2_32.dll!select (r13)" } }, "Multiplayer: something loaded in the game broke a call into Windows or Steam (ws2_32.dll!select (r13)); the mod repaired it. If the game crashes when hosting or joining, the mod's log names what hooks that call." },
		{ "session.host_off_after_crash", { { "key", "F1" } }, "Multiplayer: the game crashed last time while hosting with nobody else in, so this game won't host on its own. Pick Host a session in the F1 menu to host." },
		{ "session.joining_friend", {}, "Multiplayer: joining your friend's game" },
		{ "session.no_steam", {}, "Multiplayer: Steam isn't available" },
		{ "session.host_other_session", {}, "Multiplayer: the host is in another session now (another character, or a fresh start); join again from the menu to play in it" },
		{ "session.fault_left", {}, "Multiplayer: something in the mod keeps failing, so you left the session. You can join again from the menu. Please report it with your F4Multiplayer.log" },
		{ "session.fault_stopped", {}, "Multiplayer: something in the mod keeps failing, so hosting stopped. The session is saved. Please report it with your F4Multiplayer.log" },
		{ "session.character_changed_host", {}, "Multiplayer: you loaded another character; hosting restarts with that character's session" },
		{ "session.hosting_resumes", {}, "Multiplayer: hosting starts again once your new character has a name and is out of Vault 111" },
		{ "session.character_changed_left", {}, "Multiplayer: you loaded another character and left the session; join again from the menu" },
		{ "session.unnamed_waits", {}, "Multiplayer: the session waits until your new character has a name; a save made before then has your last character's ID and would play in that character's session" },
		{ "host.err_main_menu", {}, "you can host once you've loaded a game" },
		{ "host.err_opening", {}, "you can host once you're out of Vault 111" },
		{ "host.err_opening_unnamed", {}, "you can host once your new character has a name" },
		{ "host.err_port", { { "port", 7779 } }, "could not host on port 7779" },
		{ "host.err_allowed", {}, "none of the allowed addresses (sAllowedAddresses in F4Multiplayer.ini) can be read: correct them, or leave the setting empty to let every address join" },
		{ "back.ask", {}, "Your shared world has moved on since this save was made. Carry on with the shared world as it is now, or go back to how it was at this save? Your friends keep what they have and what they put away." },
		{ "back.ask_pieces", { { "n", 3 } }, "3 of the pieces built at your settlements since then will be gone." },
		{ "back.carry_on", {}, "Carry on" },
		{ "back.go_back", {}, "Go back" },
		{ "back.done", {}, "Multiplayer: the shared world is back at this save" },
		{ "back.failed", {}, "Multiplayer: the shared world could not go back to this save, so it carries on as it is" },
		{ "back.no_answer", {}, "Multiplayer: no answer, so the shared world carries on as it is" },
		{ "back.late", {}, "Multiplayer: too late to go back, the shared world carries on. Load the save again to be asked again." },
		{ "back.hosting", {}, "Multiplayer: the shared world stays as it is now, and to take it back you stop hosting, load this save again and then host" },
		{ "back.friend_load", {}, "Multiplayer: the host went back to an earlier save. To match it, load a save of yours from before that point." },
		{ "back.friend_ask", { { "quest", "Nuka-Cola Needs" }, { "time", "2026-12-31 21:05" } }, "The host went back to an earlier save, from before \"Nuka-Cola Needs\" failed. In your game it is still failed. Load your own save of 2026-12-31 21:05, from before that? The items and progress you gained since that save are then lost in your game. You can go on playing together either way." },
		{ "back.friend_ask_more", { { "n", 2 } }, "Other quests of yours that failed after that: 2." },
		{ "back.friend_keep", {}, "Keep playing" },
		{ "back.friend_go", {}, "Load that save" },
		{ "quests.ask", {}, "Share more quests with your friends? The misc quests and the Far Harbor and Nuka-World stories then move on together, and friends who join are caught up to yours. You can change this later in the F1 menu." },
		{ "quests.ask_yes", {}, "Yes, share them" },
		{ "quests.ask_no", {}, "No, keep them separate" },
		{ "host.err_back", {}, "the shared world is still being put back, it tries again in a moment" },
		{ "world.history_full", { { "percent", 85 } }, "Multiplayer: the session's shared history is 85% full; loot and kill sharing stop at 100%. The host can start a fresh session by removing the session file (see the docs)" },
		{ "reject.not_client", {}, "Not an F4Multiplayer client" },
		{ "reject.game_version", { { "session", "1.11.240" }, { "you", "1.11.191" } }, "This session plays Fallout 4 1.11.240 and you have 1.11.191. Everyone needs the same version of the game." },
		{ "reject.version_older", { { "host", "0.22" }, { "you", "0.23.1" } }, "The host has F4Multiplayer 0.22 and you have 0.23.1. Both players need the same version: the host should update to the latest from the Nexus Files tab, and remove or disable the old copy in the mod manager or Data\\F4SE\\Plugins." },
		{ "reject.version_older_unknown", { { "you", "0.23.1" } }, "The host has an older F4Multiplayer than your 0.23.1. Both players need the same version: the host should update to the latest from the Nexus Files tab, and remove or disable the old copy in the mod manager or Data\\F4SE\\Plugins." },
		{ "reject.version_newer", { { "host", "0.24.0" }, { "you", "0.23.1" } }, "The host has F4Multiplayer 0.24.0 and you have 0.23.1. Both players need the same version: update to the latest from the Nexus Files tab, and remove or disable the old copy in the mod manager or Data\\F4SE\\Plugins." },
		{ "reject.password", {}, "Wrong password" },
		{ "reject.host_not_ready", {}, "The host isn't in the game yet" },
		{ "reject.full", {}, "Server is full" },
		{ "reject.banned", {}, "The host has banned you from this session" },
		{ "reject.locked", {}, "The session is locked: the host isn't letting anyone new in" },
		{ "reject.order", {}, "Your load order is different from the other players." },
		{ "reject.order_all", {}, "Everyone needs the same mods in the same order." },
		{ "reject.texture", {}, "Texture plugins may differ only when they load last." },
		{ "party.unstable", {}, "Multiplayer: connection to the host is unstable" },
		{ "party.restored", {}, "Multiplayer: connection restored" },
		{ "party.high_ping", { { "ms", 250 } }, "Multiplayer: high ping to the host (250 ms)" },
		{ "party.ping_info", { { "ms", 40 } }, "ping 40 ms" },
		{ "party.not_in_session", {}, "Multiplayer: not in a session" },
		{ "party.a_friend", {}, "A friend" },
		{ "party.alone", {}, "Multiplayer: nobody else is here yet" },
		{ "party.count_one", { { "ping", " (ping 40 ms)" } }, "Party: 1 other player (ping 40 ms)" },
		{ "party.count_many", { { "n", 3 }, { "ping", "" } }, "Party: 3 other players" },
		{ "player.down", {}, "down" },
		{ "player.dead", {}, "dead" },
		{ "player.status", { { "hp", 80 }, { "level", 12 } }, "80% HP, level 12" },
		{ "player.loading", {}, "loading" },
		{ "player.unreachable", {}, "somewhere your game doesn't have" },
		{ "player.right_here", {}, "right here" },
		{ "player.distance", { { "m", "230" }, { "dir", "NE" } }, "230 m NE" },
		{ "compass.n", {}, "N" },
		{ "compass.ne", {}, "NE" },
		{ "compass.e", {}, "E" },
		{ "compass.se", {}, "SE" },
		{ "compass.s", {}, "S" },
		{ "compass.sw", {}, "SW" },
		{ "compass.w", {}, "W" },
		{ "compass.nw", {}, "NW" },
		{ "party.somewhere_else", {}, "somewhere else" },
		{ "party.at_place", { { "place", "Sanctuary" } }, "at Sanctuary" },
		{ "party.friend_down_far", { { "player", "Sam" }, { "key", "F7" } }, "Sam is down! Hold F7 to teleport to them and help them up" },
		{ "party.friend_down_near", { { "player", "Sam" }, { "where", "20 m N" } }, "Sam is down! Get to them to help them up (20 m N)" },
		{ "party.friend_died", { { "player", "Sam" } }, "Sam died" },
		{ "party.friend_back_up", { { "player", "Sam" } }, "Sam is back up" },
		{ "party.ping", { { "player", "Sam" }, { "what", "Raider" }, { "where", "23 m NE" } }, "Sam: Raider (23 m NE)" },
		{ "party.called", { { "what", "Stimpak" }, { "where", "8 m N" } }, "Ping: Stimpak (8 m N)" },
		{ "party.ping_look", {}, "Look here" },
		{ "party.ping_loot", {}, "Loot" },
		{ "party.ping_enemy", {}, "Enemy here" },
		{ "party.ping_going", {}, "Going here" },
		{ "party.ping_named", { { "word", "Enemy here" }, { "name", "Raider" } }, "Enemy here: Raider" },
		{ "party.ping_meters", { { "m", 23 } }, "23 m" },
		{ "party.ping_answer", { { "player", "Sam" }, { "pinger", "Alex" } }, "Sam: on my way to Alex's mark" },
		{ "party.ping_answer_to_us", { { "player", "Sam" } }, "Sam: on my way to your mark" },
		{ "party.ping_answer_ours", { { "pinger", "Alex" } }, "On your way to Alex's mark" },
		{ "party.ping_coming", { { "where", "23 m" }, { "n", 2 } }, "23 m, on the way: 2" },
		{ "party.ping_hint", { { "key", "F8" } }, "F8 pings what you look at: tap for \"look here\", tap twice for \"enemy here\", hold for \"going here\", tap a friend's mark for \"on my way\"" },
		{ "party.ping_you", {}, "you" },
		{ "party.ping_something", {}, "something" },
		{ "talk.busy", { { "npc", "Codsworth" }, { "player", "Sam" } }, "Codsworth is talking to Sam" },
		{ "party.where", { { "player", "Sam" }, { "where", "240 m NE" } }, "Sam: 240 m NE" },
		{ "party.no_emote_armor", {}, "No emotes in power armor" },
		{ "chat.title", {}, "Text chat" },
		{ "chat.hint", {}, "Everybody in the session reads it. Enter sends, Esc closes." },
		{ "chat.send", {}, "Send" },
		{ "chat.you", {}, "You" },
		{ "chat.line", { { "player", "Sam" }, { "text", "over here" } }, "Sam: over here" },
		{ "chat.left", { { "player", "Sam" }, { "time", "14:30" } }, "Sam left (14:30)" },
		{ "chat.alone", {}, "Nobody else is in the session to read it" },
		{ "chat.too_fast", {}, "Too many lines at once. Send it again in a moment." },
		{ "together.asks_hug", { { "player", "Sam" }, { "key", "H" } }, "Sam wants a hug. H says yes." },
		{ "together.asks_five", { { "player", "Sam" }, { "key", "H" } }, "Sam wants a high five. H says yes." },
		{ "together.asks_hands", { { "player", "Sam" }, { "key", "H" } }, "Sam wants to hold hands. H says yes." },
		{ "together.wants_hug", { { "player", "Sam" } }, "Sam wants a hug." },
		{ "together.wants_five", { { "player", "Sam" } }, "Sam wants a high five." },
		{ "together.wants_hands", { { "player", "Sam" } }, "Sam wants to hold hands." },
		{ "together.asked", { { "player", "Sam" } }, "You asked Sam" },
		{ "together.said_no", { { "player", "Sam" } }, "Sam isn't up for it right now" },
		{ "together.cant", { { "player", "Sam" } }, "Sam can't right now. Stand close to each other, or try again in a moment." },
		{ "together.nobody", { { "key", "H" } }, "Look at a friend beside you, then press H" },
		{ "together.look_at", {}, "Look at a friend beside you for a hug, a high five or to hold hands." },
		{ "together.not_now", {}, "You can't do that right now" },
		{ "together.friend_armor", { { "player", "Sam" } }, "Sam is in power armor" },
		{ "together.no_way", {}, "Something is in the way between you" },
		{ "together.with", { { "player", "Sam" } }, "You and Sam" },
		{ "together.hug", {}, "Hug" },
		{ "together.five", {}, "High five" },
		{ "together.hands", {}, "Hold hands" },
		{ "together.yes", {}, "Yes" },
		{ "together.no", {}, "Not now" },
		{ "together.let_go", {}, "Let go" },
		{ "together.someone", {}, "A friend" },
		{ "emote.more", {}, "More emotes" },
		{ "emote.what", { { "key", "H" } }, "Moving ends a pose. So does H." },
		{ "emote.stop", {}, "Stop" },
		{ "emote.salute", {}, "Salute" },
		{ "emote.nod", {}, "Nod" },
		{ "emote.shake", {}, "Shake your head" },
		{ "emote.boo", {}, "Boo" },
		{ "emote.winner", {}, "Victory" },
		{ "emote.sit", {}, "Sit on the ground" },
		{ "emote.push_ups", {}, "Push-ups" },
		{ "emote.pray", {}, "Kneel and pray" },
		{ "emote.hands_up", {}, "Hands up" },
		{ "emote.cower", {}, "Cower" },
		{ "party.friends_frame", { { "player", "Sam" } }, "This is Sam's power armor. Once it is parked you can get in to borrow it, but its pieces stay theirs." },
		{ "party.frame_asking", { { "player", "Sam" } }, "Asking Sam to lend you their power armor..." },
		{ "party.frame_lent", { { "player", "Sam" } }, "Sam lent you their power armor. Press again to get in." },
		{ "party.frame_not_lending", { { "player", "Sam" } }, "Sam doesn't lend their power armor." },
		{ "party.frame_refused", { { "player", "Sam" } }, "Sam can't lend this power armor right now." },
		{ "party.frame_busy", {}, "You already have a friend's power armor on loan." },
		{ "party.frame_borrowed", { { "player", "Sam" } }, "Sam borrowed your power armor" },
		{ "party.frame_given_back", { { "player", "Sam" } }, "Sam gave your power armor back" },
		{ "party.frame_is_lent", { { "player", "Sam" } }, "Your power armor is lent to Sam" },
		{ "party.frame_owner_left", { { "player", "Sam" } }, "Sam left: their power armor goes when you get out" },
		{ "party.frame_loan_over", {}, "The power armor you borrowed went back to its owner" },
		{ "party.frame_stuck", {}, "Can't get you out of the borrowed power armor: save and load to get out" },
		{ "party.frame_stuck_save", {}, "Can't get you out of the borrowed power armor: load a save made before you borrowed it" },
		{ "party.lent_item", { { "player", "Sam" }, { "item", "T-60 Helmet" } }, "Sam's T-60 Helmet" },
		{ "party.tag_pipboy", { { "name", "Sam (60%)" } }, "Sam (60%) [Pip-Boy]" },
		{ "party.tag_menu", { { "name", "Sam" } }, "Sam [in a menu]" },
		{ "party.tag_down", { { "name", "Sam" } }, "Sam (down - help them up)" },
		{ "party.tag_dead", { { "name", "Sam" } }, "Sam (dead)" },
		{ "party.tag_hurt", { { "name", "Sam" }, { "hp", 60 } }, "Sam (60%)" },
		{ "compass.blue_circle", {}, "blue circle" },
		{ "compass.orange_square", {}, "orange square" },
		{ "compass.pink_diamond", {}, "pink diamond" },
		{ "compass.purple_triangle", {}, "purple triangle" },
		{ "conversation.line", { { "speaker", "Preston" }, { "line", "Another settlement needs our help." } }, "Preston: Another settlement needs our help." },
		{ "conversation.someone", {}, "Someone" },
		{ "steam.status_hosting", {}, "Hosting Fallout 4 co-op" },
		{ "steam.status_playing", {}, "Playing Fallout 4 co-op" },
		{ "session.file_continued", {}, "Multiplayer: this character carries on its saved co-op session" },
		{ "session.file_other_save", {}, "Multiplayer: the saved co-op session is another save's, so this character starts its own" },
		{ "session.file_rename_failed", {}, "Multiplayer: the saved co-op session's file could not be renamed (the log says why)" },
		{ "party.killed", { { "killer", "Sam" }, { "victim", "Raider" } }, "Sam killed Raider" },
		{ "party.xp", { { "xp", "25" } }, "+25 XP from your party's kills" },
		{ "party.catchup_xp", { { "xp", "40" } }, "+40 XP catching up with your party" },
		{ "party.no_teleport_target", {}, "Multiplayer: nobody to teleport to" },
		{ "party.teleport_prompt", { { "player", "Sam [a]" }, { "key", "F7" } }, "Teleport to Sam [a]? Hold F7 to go" },
		{ "party.teleport_choose", { { "key", "F7" } }, "Tap F7 to choose who to teleport to" },
		{ "party.cant_teleport_opening", {}, "Can't teleport until you've left Vault 111" },
		{ "party.cant_teleport_unnamed", {}, "Can't teleport until your new character has a name" },
		{ "party.cant_teleport_talking", {}, "Can't teleport while talking" },
		{ "party.cant_teleport_scene", {}, "Can't teleport during a scene" },
		{ "party.cant_teleport_busy", {}, "Can't teleport while sitting or using something" },
		{ "party.cant_teleport_survival", {}, "Can't teleport in Survival (no fast travel)" },
		{ "party.cant_teleport_memory", {}, "Can't teleport out of a memory" },
		{ "party.in_memory", { { "player", "Sam" } }, "Sam is in a memory: only they can be there" },
		{ "party.cant_find", { { "player", "Sam" } }, "Can't find Sam right now" },
		{ "party.cant_teleport_unreachable", { { "player", "Sam" } }, "Sam is somewhere your game doesn't have: a DLC or mod you don't own" },
		{ "party.still_in_vault", { { "player", "Sam" } }, "Sam hasn't left Vault 111 yet" },
		{ "party.teleported", { { "player", "Sam" } }, "Teleported to Sam" },
		{ "party.cant_teleport_into", { { "player", "Sam" } }, "Can't teleport into Sam's location" },
		{ "party.cant_teleport_to", { { "player", "Sam" } }, "Can't teleport to Sam" },
		{ "party.teleporting", { { "player", "Sam" } }, "Teleporting to Sam" },
		{ "down.went_down", { { "key", "F7" } }, "You're down! A friend can help you up. Hold F7 to give up" },
		{ "down.went_down_crawl", { { "key", "F7" } }, "You're down! A friend can help you up, and you can crawl. Hold F7 to give up" },
		{ "down.seconds_left", { { "n", 30 } }, "30 seconds left to be helped up" },
		{ "down.friends_gone", { { "n", 30 } }, "Nobody can help you up now; you bleed out in 30 s unless a friend comes back" },
		{ "down.helping", { { "player", "Sam" } }, "Helping Sam up..." },
		{ "down.helped", { { "player", "Sam" } }, "You helped Sam up" },
		{ "down.helped_you", { { "player", "Sam" } }, "Sam helped you up" },
		{ "companion.theirs", { { "player", "Sam" }, { "npc", "Dogmeat" } }, "Dogmeat is Sam's companion" },
		{ "companion.someone", {}, "another player" },
		{ "attack.under", { { "place", "Sanctuary" } }, "Sanctuary is under attack" },
		{ "attack.defended", { { "place", "Sanctuary" } }, "Sanctuary was defended" },
		{ "attack.lost", { { "place", "Sanctuary" } }, "Sanctuary wasn't defended" },
		{ "attack.a_settlement", {}, "A settlement" },
		{ "raid.goal", { { "player", "Bob" }, { "place", "Sanctuary" }, { "goal", "Kill the settlers" } }, "Bob's raid on Sanctuary: Kill the settlers" },
		{ "raid.won", { { "player", "Bob" }, { "place", "Sanctuary" } }, "Bob's raid on Sanctuary succeeded" },
		{ "raid.failed", { { "player", "Bob" }, { "place", "Sanctuary" } }, "Bob's raid on Sanctuary failed" },
		{ "raid.called_off", { { "player", "Bob" }, { "place", "Sanctuary" } }, "Bob's raid on Sanctuary was called off" },
		{ "raid.a_settlement", {}, "a settlement" },
		{ "down.revives_left", { { "n", 2 } }, "Revives left: 2" },
		{ "down.last_revive", {}, "That was your last revive for now: the next lethal hit kills you" },
		{ "down.revives_back", {}, "Your revives are back: a friend can help you up again" },
		{ "down.cooldown", { { "n", 30 } }, "Just helped up: for 30 seconds a lethal hit kills you" },
		{ "down.cant_help_fighting", { { "player", "Sam" } }, "Can't help Sam up during a fight" },
		{ "down.bleed_out_loads_save", { { "n", 45 } }, "If nobody helps you up in 45 seconds, you die and the game loads your last save" },
		{ "down.death_loads_save", {}, "If you die, the game loads your last save" },
		{ "down.no_save", {}, "You can't save while you're down" },
		{ "vehicle.seat_hint", {}, "You can sit in this vehicle. Press your use button by a seat." },
		{ "vehicle.no_save", {}, "You can't save while you sit in a friend's vehicle. Get out first." },
		{ "down.everybody", {}, "Everybody is down." },
		{ "down.group", {}, "Everybody was down. You start again together at the last safe spot." },
		{ "down.group_here", {}, "Everybody was down. You get up again where you fell." },
		{ "rules.host", { { "rules", "revive limit 3 per fight" } }, "Host's rules: revive limit 3 per fight" },
		{ "rules.host_usual", {}, "Host's rules: the usual ones" },
		{ "rules.revive_off", {}, "no revives, a lethal hit kills" },
		{ "rules.revives_fight", { { "n", 3 } }, "revive limit 3 per fight" },
		{ "rules.revives_window", { { "n", 1 }, { "minutes", 10 } }, "revive limit 1 per 10 min" },
		{ "rules.bleed_out", { { "n", 30 } }, "30 s to bleed out" },
		{ "rules.help_time", { { "n", "2.5" } }, "2.5 s to help a friend up" },
		{ "rules.revive_health", { { "n", 20 } }, "up with 20% health" },
		{ "rules.cooldown", { { "n", 5 } }, "a lethal hit within 5 s of a revive kills" },
		{ "rules.out_of_combat", {}, "no helping up during a fight" },
		{ "rules.save_on_down", {}, "an autosave when you go down" },
		{ "rules.per_player_loot", {}, "each player finds their own loot" },
		{ "map.discovered", { { "player", "Sam" }, { "place", "Diamond City" } }, "Sam discovered Diamond City" },
		{ "quest.caught_up", { { "names", "Out of Time, When Freedom Calls" } }, "Caught up with your friends: Out of Time, When Freedom Calls" },
		{ "quest.and_more", { { "n", 2 } }, "and 2 more" },
		{ "quest.catching_up", { { "n", 10 }, { "quest", "Reunions" } }, "Catching up with your friends' story in 10 s: Reunions (it may move you)" },
		{ "quest.a_quest", {}, "a quest" },
		{ "quest.controls_back", {}, "Your friends' story step didn't finish; you have your controls back" },
		{ "quest.stuck_in", { { "quest", "Reunions" }, { "n", 10 } }, "Your main story was stuck; it goes on with Reunions in 10 s (it may move you)" },
		{ "quest.stuck", { { "quest", "Reunions" } }, "Your main story was stuck; it goes on with Reunions" },
		{ "quest.next", {}, "the next quest" },
		{ "quest.completed", { { "player", "Sam" }, { "quest", "Reunions" } }, "Sam completed Reunions" },
		{ "quest.reward", { { "player", "Sam" }, { "what", "500 caps" } }, "Sam turned in a quest: you got 500 caps too" },
		{ "quest.reward_xp", { { "n", 100 } }, "100 XP" },
		{ "quest.follow_offer", { { "player", "Sam" }, { "quest", "Reunions" }, { "key", "Y" }, { "n", 90 } }, "Sam is going into Reunions: hold Y within 90 s to go with them" },
		{ "quest.follow_fight", { { "player", "Sam" }, { "quest", "Reunions" }, { "key", "Y" }, { "n", 90 } }, "Sam is fighting in Reunions: hold Y within 90 s to join them" },
		{ "radiant.job_back", { { "quest", "Variable Removal" } }, "Nothing was left of your friend's Variable Removal; it went back to the giver, who offers a fresh one" },
		{ "quest.hostile_set", { { "faction", "Children of Atom" }, { "player", "Sam" } }, "Children of Atom turned on your group: Sam's choice" },
		{ "quest.hostile_waiting", { { "quest", "Reunions" }, { "faction", "Children of Atom" } }, "Reunions is waiting: Children of Atom nearby" },
		{ "quest.hostile_waiting_quest", { { "quest", "Reunions" } }, "Reunions is waiting: its people are nearby" },
		{ "quest.a_friend", {}, "a friend" },
		{ "quest.board_waiting", { { "quest", "Shadow of Steel" }, { "player", "Sam" } }, "Shadow of Steel is waiting for you to board, as Sam did" },
		{ "quest.hostile_companion", { { "player", "Sam" }, { "faction", "Brotherhood of Steel" }, { "companion", "Paladin Danse" } }, "Sam's choice turns Brotherhood of Steel on you: Paladin Danse leaves you, as the game's kick-out has it" },
		{ "quest.hostile_companion_unnamed", { { "player", "Sam" }, { "companion", "Paladin Danse" } }, "Sam's choice turns a faction on you: Paladin Danse leaves you, as the game's kick-out has it" },
		{ "quest.a_companion", {}, "your companion" },
		{ "workshop.rescued", {}, "What you kept in a friend's container is in your inventory" },
		{ "workshop.putaway", {}, "Your own pieces that this settlement already shows for everyone are hidden for this session. They come back when it ends." },
		{ "workshop.shared.host_built", { { "player", "Ben" }, { "n", 14 } }, "Ben built here while you were away. Pieces: 14" },
		{ "workshop.shared.built", {}, "Built as the host's piece: on their grid, in their settlement" },
		{ "workshop.shared.waits", {}, "The host isn't here: it becomes the host's piece once they come near. Until then it stays yours" },
		{ "workshop.shared.edit_waits", {}, "The host isn't here: their game does it once they come near" },
		{ "workshop.shared.wire_waits", {}, "That piece still waits for the host: it can be wired once the host has been here" },
		{ "workshop.shared.wired", {}, "Wired on the host's grid" },
		{ "workshop.shared.not_owned", {}, "This isn't a settlement the host owns: the piece is your own" },
		{ "workshop.shared.host_away", {}, "The host isn't near this settlement: the piece is your own" },
		{ "workshop.shared.host_busy", {}, "The host is in workshop mode here: the piece is your own" },
		{ "workshop.shared.no_host", {}, "No host's game is in the session: the piece is your own" },
		{ "workshop.shared.refused", {}, "The host's game couldn't build it: the piece is your own" },
		{ "workshop.shared.wire_refused", {}, "That wire couldn't be strung on the host's grid" },
		{ "workshop.shared.wire_no_piece", {}, "The host's game has no such piece to wire: string it again once the host is near" },
		{ "workshop.shared.wire_mixed", {}, "A wire from the host's piece can only go to another of the host's pieces here" },
		{ "workshop.shared.wire_already", {}, "Those two are wired already on the host's grid" },
		{ "workshop.shared.wire_no_end", {}, "One end of that wire takes no wire in the host's game" },
		{ "workshop.shared.no_grab", {}, "That's the host's piece: you can wire it here, not move it" },
		{ "workshop.shared.no_settler_trade", {}, "That settler is another player's: only they can trade with them" },
		{ "workshop.shared.no_answer", {}, "The host's game didn't answer in time: the piece is your own" },
		{ "workshop.shared.no_form", { { "file", "DLCworkshop03.esm" } }, "The host's game doesn't have DLCworkshop03.esm: the piece is your own" },
		{ "workshop.shared.no_form_here", { { "file", "DLCworkshop03.esm" } }, "The host's game doesn't have DLCworkshop03.esm: that can't be done here" },
		{ "workshop.shared.a_mod", {}, "that DLC or mod" },
		{ "workshop.shared.pending", {}, "The host's game is building this: wait a moment" },
		{ "workshop.shared.bench_unopened", {}, "The host hasn't opened this settlement's workshop yet: the piece is your own" },
		{ "workshop.shared.host_open_bench", {}, "A friend tried to build at your settlement: open its workshop once so they can" },
		{ "workshop.shared.figures", { { "people", 3 }, { "food", 2 }, { "water", 6 }, { "power", 5 }, { "used", 3 }, { "safety", 8 }, { "beds", 2 }, { "happiness", 55 } }, "The host's settlement: people 3, food 2, water 6, power 5 (in use 3), defense 8, beds 2, happiness 55" },
		{ "workshop.shared.figures_friend", { { "name", "Ann" }, { "people", 3 }, { "food", 2 }, { "water", 6 }, { "power", 5 }, { "used", 3 }, { "safety", 8 }, { "beds", 2 }, { "happiness", 55 } }, "Ann's settlement: people 3, food 2, water 6, power 5 (in use 3), defense 8, beds 2, happiness 55" },
		{ "workshop.shared.edit_off", {}, "The host doesn't let friends scrap or store their pieces here" },
		{ "workshop.shared.no_right", {}, "The host hasn't let you build here" },
		{ "workshop.shared.no_right_kept", {}, "The host hasn't let you build here: the piece is your own" },
		{ "workshop.shared.scrap_pending", {}, "The host's game is scrapping that piece: wait a moment" },
		{ "workshop.shared.scrap_refused", {}, "The host's game couldn't scrap that piece: it stands as it was" },
		{ "workshop.shared.scrap_no_piece", {}, "The host's game has no such piece to scrap" },
		{ "workshop.shared.move_busy", {}, "The host is busy with something else: try again in a moment" },
		{ "workshop.shared.piece_busy", {}, "The host is holding that piece: try again in a moment" },
		{ "workshop.shared.scrap_gone", {}, "That piece was scrapped already" },
		{ "workshop.shared.wire_no_scrap", {}, "That's the host's wire: friends can't scrap it, only the pieces it joins" },
		{ "workshop.shared.store_pending", {}, "The host's game is storing that piece: wait a moment" },
		{ "workshop.shared.store_refused", {}, "The host's game couldn't store that piece: it stands as it was" },
		{ "workshop.shared.store_no_piece", {}, "The host's game has no such piece to store" },
		{ "workshop.shared.store_gone", {}, "That piece is gone already" },
		{ "workshop.shared.wire_no_store", {}, "That's the host's wire: friends can't store it, only the pieces it joins" },
		{ "workshop.shared.move_off", {}, "The host doesn't let friends move their pieces here" },
		{ "workshop.shared.move_pending", {}, "The host's game is moving that piece: wait a moment" },
		{ "workshop.shared.move_refused", {}, "The host's game couldn't move that piece: it is back where it was" },
		{ "workshop.shared.move_no_piece", {}, "The host's game has no such piece to move" },
		{ "workshop.shared.move_wired", {}, "That piece is part of the host's power grid: friends can't move it yet" },
		{ "workshop.shared.move_stacked", {}, "Something stands on that piece: friends can't move it yet" },
		{ "workshop.shared.move_out_of_reach", {}, "The host's game can't move the piece that far: it is back where it was" },
		{ "workshop.shared.repair_off", {}, "The host doesn't let friends repair their pieces here" },
		{ "workshop.shared.repair_pending", {}, "The host's game is repairing that piece: wait a moment" },
		{ "workshop.shared.repaired", {}, "Repaired: the host's workbench paid for it" },
		{ "workshop.shared.repair_no_materials", {}, "The host's workbench doesn't hold the materials to repair that" },
		{ "workshop.shared.repair_not_damaged", {}, "That piece needs no repair in the host's game" },
		{ "workshop.shared.repair_no_piece", {}, "The host's game has no such piece to repair" },
		{ "workshop.shared.repair_refused", {}, "The host's game couldn't repair that piece" },
		{ "workshop.shared.repair_bench_unopened", {}, "The host must open this settlement's workshop once before its pieces can be repaired" },
		{ "workshop.shared.host_open_bench_repair", {}, "A friend asked for a repair at your settlement: open its workshop once so they can" },
		{ "workshop.shared.assign_done", {}, "Assigned at the host's settlement" },
		{ "workshop.shared.assign_refused", {}, "The host's game couldn't give that settler the job" },
		{ "workshop.shared.assign_no_settler", {}, "The host's game has no such settler at this settlement" },
		{ "workshop.shared.assign_no_piece", {}, "The host's game has no such piece to give a settler" },
		{ "workshop.shared.assign_not_assignable", {}, "That piece takes no settler" },
		{ "workshop.shared.assign_host_away", {}, "The host's game isn't at this settlement: its settlers can't be given jobs now" },
		{ "workshop.shared.assign_no_answer", {}, "The host's game didn't answer in time: give the order again" },
		{ "workshop.shared.assign_off", {}, "The host doesn't let friends give its settlers jobs" },
		{ "workshop.shared.assign_pending", {}, "The host's game is giving that settler its job: wait a moment" },
		{ "workshop.shared.assign_wrong_piece", {}, "A settler of the host's settlement can only be given the host's pieces there" },
		{ "workshop.shared.assign_not_hosts", {}, "That settler isn't one of the host's settlement: it can't be given the host's piece" },
		{ "workshop.shared.assign_not_owned", {}, "This isn't a settlement the host owns: give the order again" },
		{ "workshop.shared.assign_copy", {}, "That piece is another player's: a settler of yours can't be given it" },
		{ "workshop.shared.assign_their_settler", {}, "That settler is another player's: your game can't give it a job until this settlement is known as the host's" },
		{ "workshop.shared.supply_done", {}, "Supply line set up by the host's game" },
		{ "workshop.shared.move_done", {}, "The host's game is sending that settler to the other settlement" },
		{ "workshop.shared.transfer_refused", {}, "The host's game couldn't send that settler" },
		{ "workshop.shared.transfer_no_settler", {}, "The host's game can't send that settler: not one of this settlement's, or not one it would send" },
		{ "workshop.shared.transfer_bad_destination", {}, "That isn't another settlement the host owns" },
		{ "workshop.shared.transfer_already_linked", {}, "A supply line already links these two settlements in the host's game" },
		{ "workshop.shared.transfer_no_leader", {}, "The host doesn't have Local Leader: supply lines need it" },
		{ "workshop.shared.transfer_not_hosts", {}, "That settler isn't one of the host's: it can't be sent to the host's settlements" },
		{ "workshop.shared.transfer_off", {}, "The host doesn't let friends send its settlers" },
		{ "workshop.shared.transfer_host_away", {}, "The host's game isn't at this settlement: its settlers can't be sent now" },
		{ "workshop.shared.send_theirs", {}, "That NPC is another player's: only their game can send it to a settlement" },
		{ "drops.container_hint", {}, "Weapons and armor you put in a container stay in your game only. To give one to a friend, drop it near them" },
		{ "drops.not_given", {}, "Friends can't pick this item up: it stays on the ground in your game only" },
		{ "drops.lacked", { { "plugin", "Cannon.esl" } }, "A friend dropped something here that you can't see: it comes from Cannon.esl, which your game doesn't have" },
		{ "drops.taken_first", {}, "A friend picked it up first" },
		{ "storage.closed", {}, "The host's copy of this container isn't open now (they are away from it, or their game loaded): it closed, try again once they are near it" },
		{ "storage.too_many_kinds", {}, "There are too many different weapons and armor in this game for the shared containers. Nothing was moved" },
		{ "storage.too_full", {}, "One of your containers holds too many different things to share. Friends see it as it was until it holds fewer" },
		{ "storage.no_access", {}, "The owner of this container hasn't given you access. Nothing was moved" },
		{ "storage.take_refused", {}, "That was gone from the host's container (a friend took it first?): it went back" },
		{ "storage.put_refused", {}, "That couldn't go into the host's container (their game lacks its mod?): it came back to you" },
		{ "storage.short", {}, "The container held less than it showed: what wasn't there was taken back" },
		{ "storage.settle_cut", {}, "Your moves at the host's containers could not all be put right after your load (the session's log is full, or your share of it is spent): they stay closed to you until you load again" },
		{ "storage.bench_closed", {}, "The host's workbench isn't shared right now (they are away from it, or their game loaded): you build with your own materials until it is again" },
		{ "storage.build_short", {}, "Someone else used those materials first: the build was taken back, and what you paid for it is yours again" },
		{ "storage.pile_full", {}, "The shared containers take no more things for now: what you keep in your own stays yours" },
		{ "gifts.given", {}, "Friends can take this from their copy of the container now (the first to take it has it); until one does, you can take it back" },
		{ "gifts.not_given", {}, "Friends won't get this one: it stays in your copy of the container only (a quest item, a mod only your game has, or the session is full)" },
		{ "gifts.taken_first", {}, "A friend took it first" },
		{ "gifts.home", { { "n", 3 } }, "3 weapons and armor you gave are back with you" },
		{ "gifts.in_session", { { "n", 3 } }, "Weapons and armor of your session with friends lie in here (3): host or join it again to take them" },
		{ "menu.gifts_home", { { "n", 3 } }, "Take home what you gave (3)" },
		{ "trade.prompt", {}, "Give something" },
		{ "trade.gave", { { "player", "Sam" }, { "item", "10mm Pistol" } }, "Sam has 10mm Pistol now" },
		{ "trade.gave_many", { { "player", "Sam" }, { "n", 3 } }, "Sam has the 3 different items now" },
		{ "trade.received", { { "player", "Sam" }, { "item", "10mm Pistol" } }, "Sam gave you 10mm Pistol" },
		{ "trade.received_many", { { "player", "Sam" }, { "n", 3 } }, "Sam gave you 3 different items" },
		{ "trade.not_given", { { "player", "Sam" }, { "item", "10mm Pistol" } }, "Sam doesn't get 10mm Pistol: you still have it" },
		{ "trade.not_given_many", { { "player", "Sam" }, { "n", 3 } }, "Sam doesn't get 3 of the items: you still have them" },
		{ "trade.waits", { { "player", "Sam" }, { "item", "10mm Pistol" } }, "Sam's game hasn't taken 10mm Pistol yet. You can take it back in the multiplayer menu" },
		{ "trade.waits_many", { { "player", "Sam" }, { "n", 3 } }, "Sam's game hasn't taken 3 of the items yet. You can take them back in the multiplayer menu" },
		{ "trade.back", { { "item", "10mm Pistol" } }, "You have 10mm Pistol back" },
		{ "trade.back_many", { { "n", 3 } }, "You have 3 different items back" },
		{ "trade.friend_gone", {}, "A friend who left" },
		{ "save.old_leftover", {}, "Multiplayer: this save holds a leftover from an older version of the mod. Save now, then restart the game and play from the new save" },
		{ "menu.unavailable", {}, "Multiplayer: the menu isn't available" },
		{ "menu.more", { { "page", 1 }, { "pages", 2 } }, "More (1/2)" },
		{ "menu.on", {}, "On" },
		{ "menu.off", {}, "Off" },
		{ "menu.close", {}, "Close" },
		{ "menu.back", {}, "Back" },
		{ "menu.settings", {}, "Settings" },
		{ "menu.invite", {}, "Invite friends" },
		{ "menu.stop_hosting", {}, "Stop hosting" },
		{ "menu.leave", {}, "Leave" },
		{ "menu.join_other", {}, "Join someone else" },
		{ "mainmenu.entry", {}, "MULTIPLAYER" },
		{ "menu.join_help", {}, "Friend not listed?" },
		{ "menu.searching", {}, "Looking for friends..." },
		{ "menu.keybinds", {}, "Controls" },
		{ "menu.kb_menu", {}, "Multiplayer menu" },
		{ "menu.kb_list", {}, "Player list" },
		{ "menu.kb_teleport", {}, "Teleport to a friend" },
		{ "menu.teleport_to", { { "player", "Sam" } }, "Teleport to Sam" },
		{ "menu.take_back", { { "player", "Sam" }, { "n", 3 } }, "Take back what Sam hasn't got yet (3)" },
		{ "menu.kb_ping", {}, "Ping" },
		{ "menu.kb_ping_what", {}, "tap: look here, twice: enemy here, hold: going here; a tap on your own mark takes it away, on a friend's: on my way. A side button of the mouse works too" },
		{ "menu.kb_where", {}, "Where friends are" },
		{ "menu.kb_chat", {}, "Text chat" },
		{ "menu.kb_chat_what", {}, "type a line to everybody in the session" },
		{ "menu.kb_together", {}, "Hugs and high fives" },
		{ "menu.kb_together_what", {}, "tap: ask for a hug or say yes to a friend, hold: high five, holding hands and emotes" },
		{ "menu.kb_point", {}, "Emote: point" },
		{ "menu.kb_cheer", {}, "Emote: cheer" },
		{ "menu.kb_clap", {}, "Emote: clap" },
		{ "menu.kb_voice", {}, "Push to talk" },
		{ "menu.key_off", {}, "Off" },
		{ "menu.key_waiting", {}, "press a key..." },
		{ "menu.key_how", {}, "Esc cancels, Delete turns it off" },
		{ "menu.key_taken", { { "key", "F2" }, { "name", "Ping" } }, "F2 is already Ping" },
		{ "menu.key_reserved", { { "key", "F5" } }, "F5 can't be used: the game or this menu needs it" },
		{ "menu.key_game_too", { { "key", "E" } }, "E is set, but the game uses it too: it will do both" },
		{ "key.mouse3", {}, "Mouse 3" },
		{ "key.mouse4", {}, "Mouse 4" },
		{ "key.mouse5", {}, "Mouse 5" },
		{ "key.backspace", {}, "Backspace" },
		{ "key.tab", {}, "Tab" },
		{ "key.enter", {}, "Enter" },
		{ "key.esc", {}, "Esc" },
		{ "key.delete", {}, "Delete" },
		{ "key.shift", {}, "Shift" },
		{ "key.lshift", {}, "Left Shift" },
		{ "key.rshift", {}, "Right Shift" },
		{ "key.capslock", {}, "Caps Lock" },
		{ "key.space", {}, "Space" },
		{ "key.pageup", {}, "Page Up" },
		{ "key.pagedown", {}, "Page Down" },
		{ "key.end", {}, "End" },
		{ "key.home", {}, "Home" },
		{ "key.left", {}, "Left" },
		{ "key.up", {}, "Up" },
		{ "key.right", {}, "Right" },
		{ "key.down", {}, "Down" },
		{ "key.insert", {}, "Insert" },
		{ "key.num", { { "n", 3 } }, "Num 3" },
		{ "key.code", { { "code", "FE" } }, "Key FE" },
		{ "menu.join_waiting", { { "address", "1.2.3.4" } }, "You'll join 1.2.3.4 once you've loaded a game." },
		{ "menu.about", {}, "About" },
		{ "menu.release_notes", {}, "Release notes" },
		{ "menu.about_missing", {}, "The about text is missing: about.txt isn't in Data/F4SE/Plugins/F4Multiplayer." },
		{ "menu.bug_report", {}, "Write a bug report" },
		{ "menu.bug_report_hint", {}, "Your logs and crash reports in one file for GitHub, with names, IDs and addresses taken out." },
		{ "report.written", { { "file", "F4Multiplayer-report-2026-11-29_10-15-00.txt" } },
			"Multiplayer: bug report written: F4Multiplayer-report-2026-11-29_10-15-00.txt, next to F4Multiplayer.log (Documents/My Games/Fallout4/F4SE). Attach that one file to your bug report." },
		{ "report.after_problem", { { "file", "F4Multiplayer-report-2026-11-29_10-15-00.txt" } },
			"Multiplayer: the game crashed or froze, so a bug report is ready to attach: F4Multiplayer-report-2026-11-29_10-15-00.txt, next to F4Multiplayer.log." },
		{ "report.failed", {}, "Multiplayer: the bug report couldn't be written (F4Multiplayer.log says why)" },
		{ "menu.report_written", {}, "Bug report written" },
		{ "menu.report_written_text", { { "file", "F4Multiplayer-report-2026-11-29_10-15-00.txt" } },
			"F4Multiplayer-report-2026-11-29_10-15-00.txt is next to F4Multiplayer.log, in Documents/My Games/Fallout4/F4SE. Attach that one file to your bug report." },
		{ "menu.report_failed_text", {}, "The bug report couldn't be written. F4Multiplayer.log says why." },
		{ "menu.report_friends", {}, "Write one with friends' logs" },
		{ "menu.report_friends_hint", {}, "Yours is written at once. Each friend is asked in their own game, and only those who say yes send theirs." },
		{ "menu.report_friends_title", {}, "Bug report with friends' logs" },
		{ "menu.report_friends_text", { { "file", "F4Multiplayer-report-2026-12-24_10-00-00.txt" } }, "F4Multiplayer-report-2026-12-24_10-00-00.txt is next to F4Multiplayer.log, in Documents/My Games/Fallout4/F4SE. Friends' logs land beside it, one file each: attach them all to your bug report." },
		{ "menu.report_friends_refused", {}, "Your friends weren't asked: another bug report is collecting logs, or you asked less than a minute ago. Try again in a minute." },
		{ "menu.report_friends_nobody", {}, "Nobody else is here to ask." },
		{ "report.stage_waiting", { { "player", "Ann" } }, "Ann: no answer yet" },
		{ "report.stage_next", { { "player", "Ann" } }, "Ann: said yes, next in line" },
		{ "report.stage_sending", { { "player", "Ann" }, { "percent", "40" } }, "Ann: sending, 40%" },
		{ "report.stage_saved", { { "player", "Ann" } }, "Ann: saved" },
		{ "report.stage_failed", { { "player", "Ann" } }, "Ann: couldn't be saved (F4Multiplayer.log says why)" },
		{ "report.stage_no", { { "player", "Ann" } }, "Ann: said no" },
		{ "report.stage_cant", { { "player", "Ann" } }, "Ann: their game couldn't write it" },
		{ "report.stage_stopped", { { "player", "Ann" } }, "Ann: stopped before all of it was here" },
		{ "report.stage_no_answer", { { "player", "Ann" } }, "Ann: didn't answer" },
		{ "report.asks", { { "player", "Ann" }, { "key", "F1" } }, "Multiplayer: Ann asks for your log for a bug report. Open the menu (F1) to answer." },
		{ "menu.report_asks", { { "player", "Ann" } }, "Ann asks for your log" },
		{ "menu.report_ask", { { "player", "Ann" } }, "Ann is writing a bug report and asks for your log too.\n\nIt holds the F4Multiplayer logs of this launch and the last, your newest crash and hang reports, and your list of mods. Names, Steam IDs, addresses and your Windows user name are taken out first. Ann gets it and may post it publicly.\n\nA copy of exactly what is sent is saved next to your F4Multiplayer.log." },
		{ "menu.report_dont_send", {}, "Don't send" },
		{ "menu.report_send", {}, "Send" },
		{ "menu.report_sending_text", { { "player", "Ann" }, { "file", "F4Multiplayer-report-2026-12-24_10-00-00-sent.txt" } }, "Your log goes to Ann now, a little at a time while you play. The copy is F4Multiplayer-report-2026-12-24_10-00-00-sent.txt, next to F4Multiplayer.log." },
		{ "menu.report_cant_text", {}, "Your log couldn't be written, so nothing was sent. F4Multiplayer.log says why." },
		{ "menu.report_over", {}, "That question is over. Nothing was sent." },
		{ "menu.report_stop", { { "player", "Ann" } }, "Stop sending your log to Ann" },
		{ "report.friend_saved", { { "player", "Ann" }, { "file", "F4Multiplayer-report-2026-12-24_10-00-00-player2.txt" } }, "Multiplayer: Ann's log is saved beside your bug report: F4Multiplayer-report-2026-12-24_10-00-00-player2.txt" },
		{ "mpmenu.back", {}, "BACK" },
		{ "menu.host", {}, "Host a session" },
		{ "menu.join", {}, "Join a friend" },
		{ "menu.look_again", {}, "Look again" },
		{ "menu.join_address", { { "address", "192.168.1.5:7779" } }, "Join 192.168.1.5:7779" },
		{ "menu.address_steam_named", { { "player", "Sam" } }, "Sam's game (Steam)" },
		{ "menu.address_steam_unnamed", { { "id", "76561198000000000" } }, "Steam user 76561198000000000 (Steam)" },
		{ "menu.hosting_udp", { { "port", 7779 } }, "Hosting on UDP port 7779 (friends join by address)." },
		{ "menu.hosting_udp_nosteam", { { "port", 7779 } }, "Hosting on UDP port 7779 (no Steam: friends join by address)." },
		{ "menu.hosting_steam", {}, "Hosting through Steam. Friends join from their friends list (Join Game) or your invite." },
		{ "menu.hosting_steam_opening", {}, "Hosting through Steam; opening the lobby..." },
		{ "menu.own_game_connecting", {}, "Your own game is still connecting to it." },
		{ "menu.host_waiting", {}, "Hosting starts once you're in the world and out of Vault 111." },
		{ "menu.not_in_session", {}, "Not in a session. Host one, or join a friend who is hosting." },
		{ "menu.connecting", { { "address", "Sam's game (Steam)" } }, "Connecting to Sam's game (Steam)..." },
		{ "menu.refused_soon", { { "reason", "The host isn't in the game yet" } }, "Refused: The host isn't in the game yet (trying again in a few seconds)" },
		{ "menu.refused_later", { { "reason", "Wrong password" } }, "Refused: Wrong password (trying again in a minute)" },
		{ "menu.connected", { { "address", "Sam's game (Steam)" } }, "Connected to Sam's game (Steam), joining..." },
		{ "menu.in_session", { { "address", "Sam's game (Steam)" } }, "In Sam's game (Steam)" },
		{ "menu.nobody_else", {}, "Nobody else is here yet." },
		{ "menu.with_you", { { "n", 2 } }, "With you (2):" },
		{ "menu.host_failed", { { "error", "could not host on port 7779" } }, "Could not host: could not host on port 7779." },
		{ "menu.friends_hosting", {}, "Steam friends hosting Fallout 4 co-op right now:" },
		{ "menu.joining_host", { { "player", "Sam" } }, "Multiplayer: joining Sam's game" },
		{ "menu.steam_missing", {}, "Steam isn't available in this game, so friends can't be listed." },
		{ "menu.none_hosting", { { "online", 3 }, { "friends", 12 }, { "ingame", 1 } },
			"No Steam friends are hosting now (3/12 online, 1 in Fallout 4).\nA host shows up here only when Steam shows them playing Fallout 4 (their profile must say so): start the game through Steam with F4SE as the launcher, and set the profile's Game details to Friends Only or Public.\nOtherwise the host can invite you from the Steam overlay (Shift+Tab), or pick Join Game on them in your friends list." },
		{ "menu.ini_address", { { "address", "1.2.3.4" } }, "Address from the ini: 1.2.3.4" },
		{ "menu.connecting_hud", { { "address", "1.2.3.4" } }, "Multiplayer: connecting to 1.2.3.4" },
		{ "session.no_answer", { { "port", 7779 } }, "Multiplayer: no answer from that address. Check the address, that the host is hosting, and that their firewall and router let UDP port 7779 in. Trying again." },
		{ "session.bad_name", {}, "Multiplayer: the name could not be found. Check the spelling." },
		{ "session.server_unproven", {}, "Multiplayer: the server didn't prove it has the host's password, so you didn't join. Check the address with the host." },
		{ "menu.join_by_address", {}, "Join by address" },
		{ "menu.addr_page", {}, "The last part of each address stays hidden until you hold the show button." },
		{ "menu.addr_type", {}, "Type an address" },
		{ "menu.addr_hint", {}, "Type the host's address, or press Ctrl+V to paste it. Add :port only if the host changed it." },
		{ "menu.addr_join", {}, "Join" },
		{ "menu.addr_bad", {}, "That is not an address. Use numbers like 192.0.2.10 or a name, and :port only if the host changed it." },
		{ "menu.addr_pasted_bad", {}, "The clipboard does not hold an address." },
		{ "menu.addr_forget", {}, "Forget these addresses" },
		{ "menu.addr_show", {}, "Show the addresses (hold)" },
		{ "menu.type_password", {}, "Type the host's password" },
		{ "menu.setting_button", { { "name", "Voice chat" }, { "state", "On" } }, "Voice chat: On" },
		{ "menu.setting_line", { { "name", "Voice chat" }, { "state", "On" }, { "what", "hold the voice key to talk to friends" } }, "Voice chat: On (hold the voice key to talk to friends)" },
		{ "menu.settings_saved", {}, "Changes are saved to F4Multiplayer.ini." },
		{ "menu.friendly_fire", {}, "Friendly fire" },
		{ "menu.friendly_fire_what", {}, "players can hurt each other (host's setting, at once)" },
		{ "menu.shared_story", {}, "Shared story" },
		{ "menu.shared_story_what", {}, "anyone's main story and faction progress moves everyone along, achievements included, and goes into each save (host's setting, from the next session hosted)" },
		{ "menu.safe_quests", {}, "More quests" },
		{ "menu.safe_quests_what", {}, "with the story shared, the misc quests and Far Harbor's and Nuka-World's own quests that play out the same in every game are shared too (host's setting, from the next session hosted)" },
		{ "menu.text_chat", {}, "Text chat" },
		{ "menu.text_chat_what", {}, "type to friends and see what they type" },
		{ "menu.voice_chat", {}, "Voice chat" },
		{ "menu.voice_chat_what", {}, "hold the voice key to talk to friends" },
		{ "menu.spoken_lines", {}, "Spoken lines" },
		{ "menu.spoken_lines_what", {}, "hear what's said near you in a friend's conversations, in the speaker's voice" },
		{ "menu.compass_markers", {}, "Compass markers" },
		{ "menu.compass_markers_what", {}, "friends on the compass" },
		{ "menu.developer_hud", {}, "Developer HUD" },
		{ "menu.developer_hud_what", {}, "live numbers at the top right of the screen" },
		{ "menu.talk_hud", {}, "Talk icon" },
		{ "menu.talk_hud_what", {}, "a microphone on the HUD while you transmit" },
		{ "menu.voice_volume", {}, "Voice volume" },
		{ "menu.voice_volume_what", {}, "how loud friends are" },
		{ "menu.friend_radio", {}, "Friends' radios" },
		{ "menu.friend_radio_what", {}, "how loud friends' Pip-Boy radios and holotapes are; off: you hear none" },
		{ "menu.voice_output", {}, "Output device" },
		{ "menu.voice_output_what", {}, "where friends' voices play" },
		{ "menu.voice_output_default", {}, "System default" },
		{ "menu.mic_test", {}, "Mic test" },
		{ "menu.mic_test_what", {}, "hear yourself and see your level, with headphones. Friends don't hear it" },
		{ "menu.voice_mic_note", {}, "The microphone is the one chosen in Steam's voice settings." },
		{ "menu.mic_level", { { "bar", "|||" }, { "db", "-30" } }, "Mic level: |||  -30 dB" },
		{ "menu.fast_loading", {}, "Fast loading" },
		{ "menu.fast_loading_what", {}, "vsync off during loading screens" },
		{ "menu.lend_power_armor", {}, "Lend power armor" },
		{ "menu.lend_power_armor_what", {}, "friends may borrow your parked power armor" },
		{ "menu.per_player_loot", {}, "Per-player loot" },
		{ "menu.per_player_loot_what", {}, "everyone loots chests, corpses and loose items on their own; quests, doors, kills and drops still sync (host's setting, from the next session hosted)" },
		{ "menu.vats_skips_friends", {}, "VATS skips friends" },
		{ "menu.vats_skips_friends_what", {}, "VATS never targets a friend's character" },
		{ "menu.vats_skips_companions", {}, "VATS skips friends' companions" },
		{ "menu.vats_skips_companions_what", {}, "VATS never targets a friend's companion, unless it is hostile to you" },
		{ "menu.session_options", {}, "Session options" },
		{ "menu.session_options_what", {}, "The rules of a session you host. Everyone in it plays by them. Each says when a change counts." },
		{ "menu.mods", { { "n", 3 } }, "Compare mods (3)" },
		{ "menu.mods_ask", {}, "Ask the host again" },
		{ "menu.host_controls", {}, "Host controls" },
		{ "menu.hc_waiting", {}, "Waiting for your server to answer. Try again in a moment." },
		{ "menu.hc_open", {}, "The session is open: friends can join." },
		{ "menu.hc_locked", {}, "The session is locked: new players can't join. Players already in it can rejoin if their game crashes or their connection drops; kicked and banned players can't." },
		{ "menu.hc_no_password", {}, "No password: anyone who can reach the session can join." },
		{ "menu.hc_password", { { "password", "k7m2qp9x" } }, "Password: k7m2qp9x (friends set sPassword = k7m2qp9x in their F4Multiplayer.ini)" },
		{ "menu.hc_banned", { { "n", 2 } }, "Banned players: 2" },
		{ "menu.hc_players", { { "n", 2 } }, "Kick or ban (2)" },
		{ "menu.hc_lock", {}, "Lock the session" },
		{ "menu.hc_unlock", {}, "Unlock the session" },
		{ "menu.hc_password_button", {}, "Password" },
		{ "menu.hc_bans", { { "n", 2 } }, "Banned (2)" },
		{ "menu.hc_pick_player", {}, "Pick a player to kick or ban:" },
		{ "menu.hc_nobody", {}, "Nobody else is in the session." },
		{ "menu.hc_builders", { { "state", "Everyone" } }, "Who can build (Everyone)" },
		{ "menu.hc_builder_on", { { "player", "Sam" } }, "Sam: can build" },
		{ "menu.hc_builder_off", { { "player", "Sam" } }, "Sam: can't build" },
		{ "menu.container_access", { { "container", "Dresser" }, { "state", "Only me" } }, "Who can use Dresser (Only me)" },
		{ "menu.container_access_what", {}, "who may use the container you opened last: every friend, only the friends you choose, or nobody else (at once). What friends still have in it goes back to them." },
		{ "menu.container_access_on", { { "player", "Sam" } }, "Sam: can use it" },
		{ "menu.container_access_off", { { "player", "Sam" } }, "Sam: can't use it" },
		{ "menu.hc_kick_hint", {}, "Kick: they are dropped from the session and told the host removed them; they can join again." },
		{ "menu.hc_ban_hint", {}, "Ban: kicked, and refused every time they try to join again. Kept on this PC by their Steam account; unban them under Banned." },
		{ "menu.hc_kick", { { "player", "Sam" } }, "Kick Sam" },
		{ "menu.hc_ban", { { "player", "Sam" } }, "Ban Sam" },
		{ "menu.hc_password_page", {}, "The menu can't type, so a new password is made up for you. Players already in the session stay." },
		{ "menu.hc_new_password", {}, "New password" },
		{ "menu.hc_remove_password", {}, "Remove the password" },
		{ "menu.pw_save", {}, "Save password" },
		{ "menu.pw_save_hint", {}, "Type it, then press Enter or choose this. Letters, digits and punctuation. Players already in the session stay." },
		{ "menu.pw_make_up", {}, "Make one up" },
		{ "menu.pw_setting_hint", {}, "The password for hosting or joining a session. Everyone must use the same one." },
		{ "menu.pw_line", {}, "A password is set. Friends enter it under Password in their multiplayer settings." },
		{ "menu.pw_view", {}, "View password" },
		{ "menu.pw_view_hint", {}, "Shows it on the screen." },
		{ "menu.pw_change", {}, "Change password" },
		{ "menu.pw_set", {}, "Set a password" },
		{ "menu.pw_remove", {}, "Remove password" },
		{ "menu.pw_remove_ask", {}, "Remove the password? Players already in the session stay." },
		{ "menu.hc_bans_page", { { "n", 2 } }, "Banned players (2). Pick one to unban:" },
		{ "menu.hc_no_bans", {}, "Nobody is banned." },
		{ "menu.hc_unban", { { "who", "Sam (~3fa2c1)" } }, "Unban Sam (~3fa2c1)" },
		{ "menu.hc_ban_named", { { "player", "Sam" }, { "alias", "~3fa2c1" } }, "Sam (~3fa2c1)" },
		{ "menu.hc_ban_unnamed", { { "alias", "~3fa2c1" }, { "date", "2026-10-18" } }, "~3fa2c1, banned 2026-10-18" },
		{ "menu.hc_unban_all", {}, "Unban everyone" },
		{ "menu.hc_kicked", { { "player", "Sam" } }, "Multiplayer: Sam was kicked" },
		{ "menu.hc_banned_hud", { { "player", "Sam" } }, "Multiplayer: Sam was banned" },
		{ "menu.hc_unbanned", { { "who", "Sam (~3fa2c1)" } }, "Multiplayer: Sam (~3fa2c1) was unbanned" },
		{ "menu.hc_not_saved", {}, "Multiplayer: the ban list could not be saved; it holds until you stop hosting" },
		{ "menu.hc_no_identity", { { "player", "Sam" } }, "Multiplayer: Sam could not be banned (no account known), so was kicked" },
		{ "menu.hc_gone", {}, "Multiplayer: that player is no longer in the session" },
		{ "mods.differ", { { "n", 3 }, { "key", "F1" } }, "Multiplayer: your mods differ from the host's (3): see F1" },
		{ "mods.match", {}, "Multiplayer: your mods match the host's" },
		{ "mods.ask_wait", {}, "Multiplayer: you just asked the host; try again in a few seconds" },
		{ "mods.same", {}, "Your mods match the host's." },
		{ "mods.page_intro", { { "n", 3 } }, "Your mods compared with the host's: 3 only one of you has. You can still play together: what comes from those (an NPC, an item, a quest) is left out in the other game. To share it, match the host's mods, then restart the game: it loads mods only when it starts." },
		{ "mods.missing", {}, "Missing in your game (install and enable these):" },
		{ "mods.extra", {}, "Only in your game (disable these):" },
		{ "mods.order", {}, "In another place in your load order (no need to change these):" },
		{ "mods.light_here", { { "name", "A.esp" } }, "A.esp (light in your game, full in the host's)" },
		{ "mods.full_here", { { "name", "A.esp" } }, "A.esp (full in your game, light in the host's)" },
		{ "startup.title", {}, "F4Multiplayer is off" },
		{ "startup.old_gen", { { "need", "1.11.240" }, { "have", "1.10.163" } },
			"F4Multiplayer needs Fallout 4 1.11.240 (the next-gen update), and this game is 1.10.163, the old-gen version (a downgraded game?). The mod is off for this launch. Update Fallout 4 in Steam, with the F4SE and the Address Library file made for 1.11.240, or remove F4Multiplayer." },
		{ "startup.older_game", { { "need", "1.11.240" }, { "have", "1.11.191" } },
			"F4Multiplayer needs Fallout 4 1.11.240, and this game is 1.11.191. The mod is off for this launch. Update Fallout 4 in Steam to 1.11.240, with the F4SE and the Address Library file made for it." },
		{ "startup.newer_game", { { "need", "1.11.240" }, { "have", "1.11.250" } },
			"F4Multiplayer needs Fallout 4 1.11.240, and this game is 1.11.250, newer than this F4Multiplayer knows. The mod is off for this launch. Look for an F4Multiplayer update on the Nexus Files tab." },
		{ "startup.no_library", { { "need", "1.11.240" }, { "file", "version-1-11-240-0.bin" } },
			"F4Multiplayer needs the Address Library for F4SE Plugins, its file for Fallout 4 1.11.240: version-1-11-240-0.bin is not in Data\\F4SE\\Plugins. The mod is off for this launch. Install the Address Library's file for 1.11.240 (enable and deploy it in your mod manager), then start the game again." },
		{ "startup.library_other", { { "need", "1.11.240" }, { "file", "version-1-11-240-0.bin" }, { "have", "1.11.191" } },
			"F4Multiplayer needs the Address Library's file for Fallout 4 1.11.240 (version-1-11-240-0.bin), but Data\\F4SE\\Plugins has it only for 1.11.191. The mod is off for this launch. Install the Address Library's file for 1.11.240 (enable and deploy it in your mod manager), then start the game again." },
		{ "startup.library_damaged", { { "need", "1.11.240" }, { "file", "version-1-11-240-0.bin" } },
			"The Address Library file version-1-11-240-0.bin in Data\\F4SE\\Plugins is cut off or empty. F4Multiplayer is off for this launch. Download the Address Library's file for 1.11.240 again, then start the game again." },
		{ "startup.engine_differs", { { "need", "1.11.240" }, { "have", "1.11.191" } },
			"F4Multiplayer can't run safely in this version of Fallout 4 (1.11.191): some of the game's code it needs is different or missing. The mod is off for this launch, so your saves are not at risk. F4Multiplayer is tested with Fallout 4 1.11.240." },
		{ "startup.old_f4se", { { "need", "0.7.1" }, { "have", "0.7.0" } },
			"F4Multiplayer needs a newer F4SE than 0.7.0 in this version of Fallout 4: at least 0.7.1. The mod is off for this launch. Install the newest F4SE made for your version of the game, then start the game again." },
		{ "startup.experimental", { { "need", "1.11.240" }, { "have", "1.11.191" } },
			"F4Multiplayer is experimental in Fallout 4 1.11.191: it is tested with 1.11.240 only. Some of it may be off, and F4Multiplayer.log says what." },
		{ "startup.only_looked_at", { { "need", "1.11.240" }, { "have", "1.10.984" } },
			"F4Multiplayer can't run in Fallout 4 1.10.984 yet: it is built for 1.11.240. It only compared this game's code with what it needs and wrote the result to F4Multiplayer.log, which helps us get there. The mod is off for this launch." },
		{ "startup.see_log", {}, "F4SE may then say that a plugin failed to load and ask whether to go on: choose the answer that keeps playing, and the game starts without the mod. F4Multiplayer.log in Documents\\My Games\\Fallout4\\F4SE says the same." },
		{ "menu.session_options_joined", {}, "You are in a friend's session: their rules are the ones in play. These are yours, for a session you host." },
		{ "menu.group_seeing", {}, "Friends you see" },
		{ "menu.group_voice", {}, "Voice" },
		{ "menu.group_together", {}, "Playing together" },
		{ "menu.group_sharing", {}, "Sharing" },
		{ "menu.group_game", {}, "Game" },
		{ "menu.group_session", {}, "Session and story" },
		{ "menu.group_combat", {}, "Combat and enemies" },
		{ "menu.group_down", {}, "Down and revive" },
		{ "menu.group_loot", {}, "Loot and settlements" },
		{ "menu.no_limit", {}, "No limit" },
		{ "menu.per_fight", {}, "Per fight" },
		{ "menu.everywhere", {}, "Everywhere" },
		{ "menu.level_average", {}, "Average" },
		{ "menu.level_highest", {}, "Highest" },
		{ "menu.level_host", {}, "Host's" },
		{ "menu.level_own", {}, "Each their own" },
		{ "menu.name_character", {}, "Character's name" },
		{ "menu.name_steam", {}, "Steam name" },
		{ "menu.lang_game", {}, "The game's language" },
		{ "menu.friend_faces", {}, "Friends' faces" },
		{ "menu.friend_faces_what", {}, "friends' characters wear their own face (from your next session)" },
		{ "menu.grenade_in_hand", {}, "Grenades in hand" },
		{ "menu.grenade_in_hand_what", {}, "a friend's grenade is seen in their hand as they throw it" },
		{ "menu.shot_trails", {}, "Friends' shot trails" },
		{ "menu.shot_trails_what", {}, "a friend's bullets and laser beams are seen in flight; they do no damage" },
		{ "menu.friends_on_map", {}, "Friends on the map" },
		{ "menu.friends_on_map_what", {}, "friends on the Pip-Boy's maps" },
		{ "menu.friends_on_map_names", {}, "Names on the map" },
		{ "menu.friends_on_map_names_what", {}, "friends' names beside them on the Pip-Boy's maps" },
		{ "menu.map_scale", {}, "Scale on the map" },
		{ "menu.map_scale_what", {}, "how big friends' marks and names are on the Pip-Boy's maps" },
		{ "menu.open_mic", {}, "Open mic" },
		{ "menu.open_mic_what", {}, "send your voice whenever you speak, without holding the key" },
		{ "menu.voice_range", {}, "Hearing range" },
		{ "menu.voice_range_what", {}, "how far away you still hear a friend's voice" },
		{ "menu.put_away", {}, "Put away my pieces" },
		{ "menu.put_away_what", {}, "at the host's settlements, your own pieces built before the session are hidden while it lasts" },
		{ "menu.put_away_walk", {}, "Walk through put-away pieces" },
		{ "menu.put_away_walk_what", {}, "put-away pieces lose their collision too, so loose items on them may fall (from your next session)" },
		{ "menu.hide_tutorials", {}, "Hide tutorial hints" },
		{ "menu.hide_tutorials_what", {}, "the game's help messages stay hidden in a session" },
		{ "menu.sync_quests", {}, "Share quests" },
		{ "menu.sync_quests_what", {}, "quest progress is shared with friends; everyone in the session needs this on" },
		{ "menu.shared_radiants", {}, "Share radiant quests" },
		{ "menu.shared_radiants_what", {}, "the factions' repeatable jobs are shared too; everyone in the session needs this on" },
		{ "menu.share_map", {}, "Share map locations" },
		{ "menu.share_map_what", {}, "places a friend discovers show on your map, ready for fast travel" },
		{ "menu.sync_time", {}, "Host's time and weather" },
		{ "menu.sync_time_what", {}, "your game follows the host's time of day and weather" },
		{ "menu.xp_share", {}, "Share of friends' XP" },
		{ "menu.xp_share_what", {}, "how much of a friend's kill XP you also get" },
		{ "menu.run_in_background", {}, "Run in background" },
		{ "menu.run_in_background_what", {}, "in a session, your game keeps running when you alt-tab" },
		{ "menu.force_relay", {}, "Force Steam relay" },
		{ "menu.force_relay_what", {}, "all your Steam connections, joining or hosting, go through Steam's relays, so other players can't see your IP address; it can be slower (from your next session)" },
		{ "menu.player_name", {}, "Your name" },
		{ "menu.player_name_what", {}, "the name friends see; a name of your own is written in the ini" },
		{ "menu.language", {}, "Language" },
		{ "menu.language_what", {}, "the language of the mod's texts (from the next start of the game)" },
		{ "menu.beta_new_movement", {}, "[beta] New movement for other players" },
		{ "menu.beta_new_movement_what", {}, "experimental: friends and the NPCs mirrored from their games walk with the game's own movement instead of being placed every frame; it changes only how your game shows them, so friends needn't turn it on" },
		{ "menu.beta_quest_classifier", {}, "[beta] Quest classifier" },
		{ "menu.beta_quest_classifier_what", {}, "experimental: judges your other mods' quests by their scripts and logs its verdicts; changes nothing yet (takes effect at the next load, but it judges only once per game start)" },
		{ "menu.max_players", {}, "Players" },
		{ "menu.max_players_what", {}, "how many can be in the session, you included (host's setting, at once)" },
		{ "menu.max_players_what_big", {}, "how many can be in the session, you included (host's setting, at once); a group this big needs a fast upload where the host is, about 10 Mbit/s" },
		{ "menu.save_session", {}, "Keep the session" },
		{ "menu.save_session_what", {}, "the shared world is saved and carried on the next time you host this character (host's setting, at once)" },
		{ "menu.real_time_vats", {}, "Real-time VATS" },
		{ "menu.real_time_vats_what", {}, "VATS doesn't slow the world down in a session (host's setting, at once)" },
		{ "menu.group_vats", {}, "Group VATS slowdown" },
		{ "menu.group_vats_what", {}, "while anyone is in VATS, everyone's game slows down together (host's setting, at once)" },
		{ "menu.group_vats_speed", {}, "Group VATS speed" },
		{ "menu.group_vats_speed_what", {}, "how fast the world runs then, in percent of normal (host's setting, at once)" },
		{ "menu.npc_level", {}, "Enemy level" },
		{ "menu.npc_level_what", {}, "whose level leveled enemies are rolled at (host's setting, at once)" },
		{ "menu.legendary", {}, "Legendary chance" },
		{ "menu.legendary_what", {}, "whose difficulty sets the chance of a legendary enemy (host's setting, at once)" },
		{ "menu.group_difficulty", {}, "Group difficulty" },
		{ "menu.group_difficulty_what", {}, "enemies are this much tougher for each player beyond the first (host's setting, at once)" },
		{ "menu.creature_kill_moves", {}, "Creatures' kill moves on players" },
		{ "menu.creature_kill_moves_what", {}, "a creature's kill move can play on a player its blow would put down anyway; friends can help them up as ever (host's setting, at once)" },
		{ "menu.catch_up_xp", {}, "Catch-up XP" },
		{ "menu.catch_up_xp_what", {}, "a player below the group's average level earns this much more XP for each level behind (host's setting, at once)" },
		{ "menu.revive", {}, "Revive" },
		{ "menu.revive_what", {}, "a lethal hit knocks you down and a friend can help you up (host's setting, at once)" },
		{ "menu.bleed_out", {}, "Bleed-out time" },
		{ "menu.bleed_out_what", {}, "how long a downed player waits for help (host's setting, at once)" },
		{ "menu.help_seconds", {}, "Time to help up" },
		{ "menu.help_seconds_what", {}, "how long a friend must stay next to a downed player (host's setting, at once)" },
		{ "menu.revive_health", {}, "Health when helped up" },
		{ "menu.revive_health_what", {}, "in percent of the player's maximum (host's setting, at once)" },
		{ "menu.max_revives", {}, "Revive limit" },
		{ "menu.max_revives_what", {}, "how many times one player can be helped up per fight, or per limit window (host's setting, at once)" },
		{ "menu.revive_window", {}, "Limit window" },
		{ "menu.revive_window_what", {}, "the time the revive limit counts over (host's setting, at once)" },
		{ "menu.revive_cooldown", {}, "Revive cooldown" },
		{ "menu.revive_cooldown_what", {}, "just helped up, a lethal hit within this time kills (host's setting, at once)" },
		{ "menu.revive_out_of_combat", {}, "Help only out of combat" },
		{ "menu.revive_out_of_combat_what", {}, "friends can help you up only while they are not fighting (host's setting, at once)" },
		{ "menu.downed_crawl", {}, "Crawl while down" },
		{ "menu.downed_crawl_what", {}, "experimental: a downed player crawls slowly with the movement keys (host's setting, at once)" },
		{ "menu.group_restart", {}, "Start again together" },
		{ "menu.group_restart_what", {}, "with everybody down, you all get up again at the last safe spot instead of loading a save (host's setting, at once)" },
		{ "menu.save_on_down", {}, "Save when downed" },
		{ "menu.save_on_down_what", {}, "everyone's game autosaves as they go down, so a death loads that moment (host's setting, at once)" },
		{ "menu.container_gifts", {}, "Share weapons and armor in containers" },
		{ "menu.container_gifts_what", {}, "a weapon or armor put in a container, one a player built too, can be taken once by any friend (host's setting, from the next session hosted)" },
		{ "menu.shared_radio", {}, "Everyone hears the same radio" },
		{ "menu.shared_radio_what", {}, "a radio station plays the same song and the same DJ line, at the same place, for every player who listens to it (host's setting, at once)" },
		{ "menu.shared_storage", {}, "Shared storage" },
		{ "menu.shared_storage_what", {}, "containers in homes and settlements have one copy for everyone, the host's (host's setting, at once)" },
		{ "menu.storage_gear", {}, "Weapons and armor too" },
		{ "menu.storage_gear_what", {}, "shared storage has weapons and armor in it too, one of each for everyone (host's setting; on at once, off from the next session hosted)" },
		{ "menu.shared_workshop", {}, "Shared workshop" },
		{ "menu.shared_workshop_what", {}, "at the host's settlements, what friends build becomes the host's piece, on the host's power grid (host's setting, from the next session hosted)" },
		{ "menu.shared_workshop_edit", {}, "Friends scrap and store" },
		{ "menu.shared_workshop_edit_what", {}, "with the shared workshop, friends may also scrap, store and repair the host's pieces (host's setting, at once)" },
		{ "menu.who_builds", {}, "Who can build at your settlements" },
		{ "menu.who_builds_what", {}, "with the shared workshop, who may build at the host's settlements: every friend, only the friends chosen in Host controls, or nobody else (host's setting, at once)" },
		{ "menu.build_everyone", {}, "Everyone" },
		{ "menu.build_chosen", {}, "Friends I choose" },
		{ "menu.build_host", {}, "Only me" },
		{ "menu.share_guest_builds", {}, "Friends' earlier building" },
		{ "menu.share_guest_builds_what", {}, "what friends built in their own saves before joining shows up too (host's setting, at once)" },
		{ "menu.shared_attacks", {}, "Shared settlement attacks" },
		{ "menu.shared_attacks_what", {}, "an attack on one of the host's settlements is the host's alone, seen by friends (host's setting, at once)" },
		{ "story.warn", { { "n", 5 }, { "quest", "Vault 88" } }, "The mission takes you along in 5 s: Vault 88" },
		{ "story.move_begun", { { "player", "Sam" }, { "n", 5 } }, "Sam's mission takes everyone along in 5 s" },
		{ "story.move_lost", { { "player", "Sam" } }, "Sam didn't get there, so you stay where you are" },
		{ "story.move_failed", { { "player", "Sam" }, { "key", "F7" } }, "The mission couldn't take you to Sam: press F7 to go to them" },
		{ "story.wait_opening", {}, "Your friends' mission moves on: you join them once you are out of the opening" },
		{ "story.wait_down", {}, "Your friends' mission moves on: you join them once you are back on your feet" },
		{ "story.wait_memory", {}, "Your friends' mission moves on: you join them once you are out of the memory" },
		{ "story.wait_talking", {}, "Your friends' mission moves on: you join them once this conversation is over" },
		{ "story.wait_flying", {}, "Your friends' mission moves on: you join them once you get off the vertibird" },
		{ "story.wait_seated", {}, "Your friends' mission moves on: get up to join them, or it takes you along in 30 s" },
		{ "story.wait_menu", {}, "Your friends' mission moves on: close the menu to join them" },
		{ "story.wait_doer", { { "player", "Anna" } }, "Your friends' mission moves on once Anna does: you go along then" },
		{ "story.host_shares", { { "n", 5 } }, "Stories of quest mods shared with your friends: 5" },
		{ "story.shares", { { "n", 5 } }, "Stories of quest mods you share with the host: 5" },
		{ "story.differs", { { "mod", "Big.esm" }, { "quests", "First, Second" } }, "Big.esm differs from the host's. Not shared with you: First, Second" },
		{ "story.lacks", { { "n", 5 } }, "Quests of mods you don't have, which the host shares: 5" },
		{ "story.changed", { { "n", 2 } }, "Mod quests that changed since this session was last played, so the session starts them afresh: 2" },
		{ "story.picks_wait", { { "quest", "Molecular Level" } }, "Molecular Level starts for you once you are near its place" },
		{ "story.job_waits", { { "quest", "Molecular Level" } }, "Molecular Level couldn't start in your game yet, but it will be tried again" },
		{ "story.picks_refused", { { "quest", "Molecular Level" } }, "Molecular Level is not shared with you: your game can't have a place or person it uses" },
		{ "story.picks_differ", { { "quest", "Molecular Level" } }, "Molecular Level is not shared with you: your game already runs it with other places or people" },
		{ "story.unread", { { "n", 3 } }, "Quests that could not be read in full: 3. Their moves and screen effects are left out as you catch up" },
		{ "choice.made_by", { { "player", "Sam" }, { "what", "Lorenzo Cabot goes free" } }, "Sam chose first: Lorenzo Cabot goes free" },
		{ "choice.made", { { "what", "Lorenzo Cabot dies" } }, "This choice was already made: Lorenzo Cabot dies" },
		{ "choice.fusion_institute", {}, "Mass Fusion with the Institute" },
		{ "choice.fusion_brotherhood", {}, "Mass Fusion with the Brotherhood" },
		{ "choice.lorenzo_killed", {}, "Lorenzo Cabot dies" },
		{ "choice.lorenzo_freed", {}, "Lorenzo Cabot goes free" },
		{ "choice.experiment", {}, "the setting of this experiment" },
		{ "menu.share_mod_quests", {}, "[beta] Quest mods' stories" },
		{ "menu.share_mod_quests_what", {}, "experimental: Vault 88's quests and the stories of quest mods everyone has are shared too (host's setting, from the next session hosted)" },
		{ "menu.option_now", { { "option", "45 s" } }, "45 s (now)" },
		{ "menu.unit_seconds", { { "n", 45 } }, "45 s" },
		{ "menu.unit_minutes", { { "n", 15 } }, "15 min" },
		{ "menu.unit_percent", { { "n", 30 } }, "30%" },
		{ "menu.unit_meters", { { "n", 60 } }, "60 m" },
		{ "menu.unit_times", { { "n", "1.5" } }, "x1.5" },
	};

	English english;
	std::set<std::string_view> listed;
	for (const auto& c : cases) {
		CHECK(listed.insert(c.key).second);
		CHECK(Text::Expand(Text::GetEnglish(c.key), c.args) == c.expected);
		CHECK(Text::Format(c.key, {}).find('{') != std::string::npos || c.args.empty());  // a bare Get keeps its placeholders visible
	}
	// Every key of the table is in the list above (a new text needs its literal pinned here), and none twice.
	std::set<std::string_view> keys;
	for (const auto& entry : Text::English()) {
		CHECK(keys.insert(entry.key).second);
		CHECK(!entry.text.empty());
		CHECK(listed.contains(entry.key));
	}
	CHECK(keys == listed);
}

TEST("text: a server's refusals read in the player's language, and a changed server's own text is shown as it came")
{
	English english;
	const std::vector<std::string> sent = {
		"Not an F4Multiplayer client",
		"Wrong password",
		"The host isn't in the game yet",
		"Server is full",
		std::string{ Protocol::REJECT_JOIN_REFUSED },
		Protocol::LoadOrderDifference({ "Fallout4.esm", "Evil.esp", "Mine.esp" }, { "Fallout4.esm", "Theirs.esp" }),
		Protocol::LoadOrderDifference({ "Fallout4.esm", "A.esp", "B.esp" }, { "Fallout4.esm", "B.esp", "A.esp" }),
		Protocol::LoadOrderDifference({ "Fallout4.esm", "ccbgsfo4044-hellfirepowerarmor.esl" }, {}),
		Protocol::LoadOrderDifference({ "Fallout4.esm", "HD.esp", "Other.esp" }, { "Fallout4.esm", "Other.esp" }, { "HD.esp" }),
		"Some refusal a changed server made up",
		std::string{ Protocol::REJECT_BANNED },
		std::string{ Protocol::REJECT_LOCKED },
		GameCheck::Refusal("1.11.240", "1.11.191"),
	};
	// In English nothing changes: the text is the server's, byte for byte (a version mismatch is the next test's).
	for (const auto& reason : sent) {
		CHECK(Text::Reject(reason, "") == reason);
	}
	// In another language the parts this client knows are translated, the plugin names and numbers stay.
	Text::Use("de", Text::Parse(
		"reject.password = Falsches Passwort\n"
		"reject.order = Deine Ladereihenfolge ist anders.\n"
		"reject.order_all = Alle brauchen dieselben Mods.\n"));
	CHECK(Text::Reject("Wrong password") == "Falsches Passwort");
	CHECK(Text::Reject("Server is full") == "Server is full");  // no German text: the English
	CHECK(Text::Reject(sent[5]) == "Deine Ladereihenfolge ist anders.");
	CHECK(Text::Reject(sent[7]) == "Deine Ladereihenfolge ist anders. Alle brauchen dieselben Mods.");
	// No German text for the texture sentence: it stays English.
	CHECK(Text::Reject(sent[8]) == "Deine Ladereihenfolge ist anders. Texture plugins may differ only when they load last.");
	CHECK(Text::Reject("Some refusal a changed server made up") == "Some refusal a changed server made up");
	CHECK(Text::Reject("") == "");
}

TEST("text: every language file holds only the mod's keys, with the placeholders they have in English")
{
	const auto root = SourceTree::Root();
	REQUIRE(root);  // run the tests from the repository or its build folder
	const auto files = LanguageFiles(*root);
	REQUIRE(!files.empty());

	std::map<std::string, std::vector<std::string>> placeholders;
	for (const auto& entry : Text::English()) {
		placeholders[std::string{ entry.key }] = Text::Placeholders(entry.text);
	}

	// The languages the mod ships, each with a file.
	const auto codes = CodesOf(files);
	for (const std::string_view wanted : { "en", "en-gb", "ru", "uk", "es", "es-mx", "de", "fr", "it", "pl", "pt-br", "ja", "zh-cn", "zh-tw" }) {
		CHECK(std::ranges::find(codes, wanted) != codes.end());
	}
	// What the game calls its languages finds one of those files.
	for (const std::string_view game : { "en", "fr", "de", "it", "es", "esmx", "pl", "ru", "ptbr", "ja", "cn", "zhhant" }) {
		CHECK(std::ranges::find(codes, Text::CodeFor(game)) != codes.end());
	}
	// And so does what players call the languages the game lacks.
	for (const std::string_view named : { "uk", "ua", "ukrainian" }) {
		CHECK(std::ranges::find(codes, Text::CodeFor(named)) != codes.end());
	}

	for (const auto& file : files) {
		const auto name = file.filename().string();
		const auto text = FileOf(file);
		CHECK(Text::IsFileCode(file.stem().string()));
		CHECK(!text.starts_with("\xEF\xBB\xBF"));  // no byte order mark: the plugin and the translators' editors agree on plain UTF-8
		const auto table = Text::Parse(text);
		for (const auto& [key, translated] : table) {
			const auto expected = placeholders.find(key);
			if (expected == placeholders.end()) {
				Test::Fail(__FILE__, __LINE__, std::format("{}: key '{}' is not one the mod uses", name, key));
				continue;
			}
			if (Text::Placeholders(translated) != expected->second) {
				Test::Fail(__FILE__, __LINE__, std::format("{}: '{}' has different placeholders than the English ({})", name, key, translated));
			}
			CHECK(!translated.empty());
		}
		// Whole files: a missing key would show in English in the middle of a translated game.
		for (const auto& [key, ignored] : placeholders) {
			if (!table.contains(key)) {
				Test::Fail(__FILE__, __LINE__, std::format("{}: lacks the key '{}'", name, key));
			}
		}
		// And it is translated: a text with words that is still the English was copied, not translated (the workshop's
		// texts once shipped in English in eleven languages). The keys a language may well keep as they are: key names
		// most keyboards print in English, the main menu's entry (as the game's own MULTIPLAYER-like entries), ping,
		// Pip-Boy and the "Multiplayer:" of a server's notice.
		if (file.stem() != "en" && file.stem() != "en-gb") {
			for (const auto& [key, translated] : table) {
				static const std::set<std::string_view> KEPT = { "mainmenu.entry", "menu.hc_password_button", "menu.kb_ping", "party.ping_info", "party.tag_pipboy", "session.notice",
					"talk.busy" /* English in every file until translated (0.23.0) */ };
				if (key.starts_with("key.") || KEPT.contains(key)) {
					continue;
				}
				auto words = translated;
				for (const auto& placeholder : Text::Placeholders(translated)) {
					for (auto at = words.find("{" + placeholder + "}"); at != std::string::npos; at = words.find("{" + placeholder + "}")) {
						words.erase(at, placeholder.size() + 2);
					}
				}
				const auto letters = std::ranges::count_if(words, [](char a_c) { return std::isalpha(static_cast<unsigned char>(a_c)); });
				if (translated == Text::GetEnglish(key) && letters > 3) {
					Test::Fail(__FILE__, __LINE__, std::format("{}: '{}' is still the English text", name, key));
				}
			}
		}
		// A file that is not English says how it was made, for the players who correct it: a machine-translated first
		// pass, or one reviewed against the game's own terminology (with the date of the review; either capitalisation).
		if (file.stem() != "en" && file.stem() != "en-gb") {
			const bool machine = text.find("# machine-translated first pass, corrections welcome") != std::string::npos;
			const bool reviewed = text.find("# Reviewed against the game's") != std::string::npos || text.find("# reviewed against the game's") != std::string::npos;
			CHECK(machine || reviewed);
		}
	}
}

TEST("text: Latin American Spanish is its own file, not Spain's with another name")
{
	const auto root = SourceTree::Root();
	REQUIRE(root);
	const auto spain = Text::Parse(FileOf(*root / "dist" / "lang" / "es.txt"));
	const auto latam = Text::Parse(FileOf(*root / "dist" / "lang" / "es-mx.txt"));
	CHECK(latam.size() == spain.size());
	std::size_t different = 0;
	for (const auto& [key, text] : latam) {
		const auto it = spain.find(key);
		CHECK(it != spain.end());
		if (it != spain.end() && it->second != text) {
			++different;
		}
		// No vosotros forms ("os", "vuestro", "-ais/-eis" with accents) and none of Spain's "pulsa", "Mayus".
		for (const std::string_view form : { "vuestr", "hab\xC3\xA9" "is", "pod\xC3\xA9" "is", "ten\xC3\xA9" "is", "vosotros", " os ", "Pulsa", "May\xC3\xBA" "s" }) {
			CHECK(text.find(form) == std::string::npos);
		}
	}
	CHECK(different > 50u);  // vocabulary and the past tense differ throughout, not in a few keys
	CHECK(latam.at("session.player_joined") == "{player} se uni\xC3\xB3");
	CHECK(latam.at("menu.stop_hosting") == "Dejar de hospedar");
	CHECK(latam.at("menu.hosting_steam").find("Steam") != std::string::npos);
}

TEST("text: dist/lang/en.txt is the built-in English")
{
	const auto root = SourceTree::Root();
	REQUIRE(root);
	const auto table = Text::Parse(FileOf(*root / "dist" / "lang" / "en.txt"));
	CHECK(table.size() == Text::English().size());
	for (const auto& entry : Text::English()) {
		const auto it = table.find(entry.key);
		CHECK(it != table.end() && it->second == entry.text);
	}
}

TEST("text: British English differs from the built-in only in spelling")
{
	const auto root = SourceTree::Root();
	REQUIRE(root);
	const auto table = Text::Parse(FileOf(*root / "dist" / "lang" / "en-gb.txt"));
	for (const auto& [key, translated] : table) {
		const auto english = Text::GetEnglish(key);
		// The same words: the two texts agree once the spellings that differ are put the same.
		auto american = english;
		for (const auto& [us, uk] : std::vector<std::pair<std::string, std::string>>{ { "color", "colour" }, { "armor", "armour" }, { "favor", "favour" }, { "savor", "savour" }, { "neighbor", "neighbour" }, { "honor", "honour" }, { "center", "centre" }, { "defense", "defence" }, { "gray", "grey" }, { "ize", "ise" }, { "izing", "ising" } }) {
			for (std::size_t at = american.find(us); at != std::string::npos; at = american.find(us, at + uk.size())) {
				american.replace(at, us.size(), uk);
			}
		}
		CHECK(american == translated);
	}
}

TEST("text: no player-facing message is a bare English literal in the code")
{
	const auto root = SourceTree::Root();
	REQUIRE(root);
	int found = 0;
	for (const auto& entry : std::filesystem::recursive_directory_iterator{ *root / "src" }) {
		const auto ext = entry.path().extension();
		if (!entry.is_regular_file() || (ext != ".cpp" && ext != ".h")) {
			continue;
		}
		const auto text = SourceTree::Read(entry.path());
		const auto name = std::filesystem::relative(entry.path(), *root).generic_string();
		// A HUD notice is a Text key's text, not a literal (a friend's conversation line too: conversation.line).
		for (std::size_t at = text.find("Hud::Notify("); at != std::string::npos; at = text.find("Hud::Notify(", at + 1)) {
			auto rest = std::string_view{ text }.substr(at + 12);
			rest.remove_prefix(rest.find_first_not_of(" \t\r\n"));
			if (rest.starts_with("std::format(")) {
				rest.remove_prefix(12);
				rest.remove_prefix(rest.find_first_not_of(" \t\r\n"));
			}
			if (rest.starts_with('"')) {
				++found;
				Test::Fail(__FILE__, __LINE__, std::format("{} shows a literal on the HUD: {}", name, std::string{ rest.substr(0, 60) }));
			}
		}
	}
	// The menu's pages and buttons, in every Ui file: a button label or a page's text starting from a letter is English
	// in the code. (A line break or a lower-case key, as in { "page", n }, is not.)
	for (const auto& entry : std::filesystem::directory_iterator{ *root / "src" / "game" }) {
		const auto file = entry.path().filename().string();
		if (!file.starts_with("Ui") || (entry.path().extension() != ".cpp" && entry.path().extension() != ".h")) {
			continue;
		}
		const auto menu = SourceTree::Read(entry.path());
		for (const std::string_view start : { "push_back({ \"", "{ { \"", "body = \"", "body += \"" }) {
			for (auto at = menu.find(start); at != std::string::npos; at = menu.find(start, at + 1)) {
				const char next = at + start.size() < menu.size() ? menu[at + start.size()] : '\0';
				if (std::isupper(static_cast<unsigned char>(next)) || (start != "{ { \"" && std::isalpha(static_cast<unsigned char>(next)))) {
					++found;
					Test::Fail(__FILE__, __LINE__, std::format("src/game/{} builds text from a literal ({}{}...): use Text::Get", file, start, next));
				}
			}
		}
	}
	// The other calls that put text in front of a player: the HUD's own message, a name the game shows over an actor or
	// an item, a message box, and Steam's status line (SetRichPresence's "status"; its "connect" is no text). What they
	// are handed is a Text key's text, never a literal or a std::format of one.
	CHECK(found == 0);
	CHECK(ShownLiterals(*root) == 0);
	// The guard finds what it looks for, so a renamed call does not leave it checking nothing.
	CHECK(HandsLiteral("x->SetOverrideName(\"Sam (dead)\");", "SetOverrideName("));
	CHECK(HandsLiteral("x->SetOverrideName( std::format(\"{} (dead)\", n).c_str());", "SetOverrideName("));
	CHECK(!HandsLiteral("x->SetOverrideName(label.c_str());", "SetOverrideName("));
	CHECK(HandsLiteral("x->SetOverrideName(dead ? \"Sam (dead)\" : n);", "SetOverrideName("));
	CHECK(HandsLiteral("api->SetRichPresence(api->friends, \"status\", hosting ? \"Hosting\" : \"Playing\");", "\"status\","));
	CHECK(!HandsLiteral("api->SetRichPresence(api->friends, \"status\", status.c_str());", "\"status\","));
	CHECK(!HandsLiteral("x->SetOverrideName(Text::Get(\"party.tag_dead\").c_str());", "SetOverrideName("));
}

TEST("text: every key the plugin asks for by name is in the English table")
{
	// A key nobody wrote shows as the key itself (a friend's name tag once read "STANDIN.TAG_PIPBOY").
	const auto root = SourceTree::Root();
	REQUIRE(root);
	const std::regex call{ R"(Text::(?:Format|Get|FormatEnglish|GetEnglish)\("([a-z0-9_.]+)\")" };
	std::size_t      keys = 0;
	for (const auto& file : std::filesystem::recursive_directory_iterator(*root / "src")) {
		const auto extension = file.path().extension();
		if (!file.is_regular_file() || (extension != ".cpp" && extension != ".h")) {
			continue;
		}
		const auto text = FileOf(file.path());
		for (auto it = std::sregex_iterator(text.begin(), text.end(), call); it != std::sregex_iterator(); ++it) {
			const auto key = (*it)[1].str();
			++keys;
			const bool known = std::ranges::any_of(Text::English(), [&](const auto& a_entry) { return a_entry.key == key; });
			if (!known) {
				Test::Print("  unknown text key %s in %s\n", key.c_str(), file.path().filename().string().c_str());
			}
			CHECK(known);
		}
	}
	CHECK(keys > 50);

	// A key handed on before it is looked up (a compass marker's, a session file's notice, Steam's status picked by a
	// condition) is not in a Text:: call: any literal named like a key of the table ("compass.pink_diamond") must be one.
	std::set<std::string> families;
	for (const auto& entry : Text::English()) {
		families.emplace(entry.key.substr(0, entry.key.find('.')));
	}
	const std::regex shaped{ R"re("([a-z]+)\.([a-z0-9_.]+)")re" };
	std::size_t      named = 0;
	for (const auto& file : std::filesystem::recursive_directory_iterator(*root / "src")) {
		const auto extension = file.path().extension();
		if (!file.is_regular_file() || (extension != ".cpp" && extension != ".h") || file.path().filename() == "TextEnglish.h") {
			continue;
		}
		const auto text = FileOf(file.path());
		for (auto it = std::sregex_iterator(text.begin(), text.end(), shaped); it != std::sregex_iterator(); ++it) {
			if (!families.contains((*it)[1].str())) {
				continue;
			}
			const auto key = (*it)[1].str() + "." + (*it)[2].str();
			if (key == "player.kill" || key.ends_with(".")) {
				continue;  // the game's console command (DevCommands), not a text; a prefix ("key.") a check looks for
			}
			++named;
			if (std::ranges::none_of(Text::English(), [&](const auto& a_entry) { return a_entry.key == key; })) {
				Test::Fail(__FILE__, __LINE__, std::format("{} names the text key '{}', which src/TextEnglish.h lacks", file.path().filename().string(), key));
			}
		}
	}
	CHECK(named > keys);
}

// A player's own texts (a correction, or a language the mod doesn't ship) are kept beside the log, where no update
// replaces them, and go over the mod's file for that language (Text::Load).
TEST("text: a player's own file goes over the mod's texts for that language, key by key")
{
	CHECK(Text::OwnFileName("ru") == "F4Multiplayer_lang_ru.txt");
	CHECK(Text::OwnFileName("es-mx") == "F4Multiplayer_lang_es-mx.txt");

	auto table = Text::Parse("session.left = shipped left\nsession.kicked = shipped kicked\n");
	Text::Overlay(table, Text::Parse("# mine\nsession.kicked = my kicked\nsession.banned = my banned\n"));
	CHECK(table.size() == 3);
	CHECK(table["session.left"] == "shipped left");  // the mod's own stays where the player's file says nothing
	CHECK(table["session.kicked"] == "my kicked");
	CHECK(table["session.banned"] == "my banned");

	// A language the mod has no file for: the player's file alone.
	Text::Table none;
	Text::Overlay(none, Text::Parse("session.left = x\n"));
	CHECK(none.size() == 1);
	// An empty file of the player's changes nothing.
	Text::Overlay(table, Text::Parse(""));
	CHECK(table.size() == 3);
}

// The package holds no file a player is told to keep their own changes in: the settings file is written by the
// plugin, and a player's texts are beside the log. A file the zip held would replace theirs on every update.
TEST("text: the package script ships no settings file, and the install guide names the player's own files")
{
	const auto root = SourceTree::Root();
	REQUIRE(root);
	const auto package = SourceTree::Read(*root / "tools" / "package.ps1");
	REQUIRE(!package.empty());
	CHECK(package.find("dist\\F4Multiplayer.ini') (Join-Path $stage") == std::string::npos);
	CHECK(package.find("F4Multiplayer.ini') (Join-Path $stage") == std::string::npos);
	CHECK(package.find("-Filter 'F4Multiplayer.ini'") != std::string::npos);  // and it refuses a package that holds one
	const auto guide = SourceTree::Read(*root / "dist" / "INSTALL.md");
	CHECK(guide.find("F4Multiplayer_lang_") != std::string::npos);
}

TEST("text: a version mismatch names mod versions, never a number, and says who updates")
{
	English english;
	const std::string hostUpdates = "Both players need the same version: the host should update to the latest from the Nexus Files tab, and remove or disable the old copy in the mod manager or Data\\F4SE\\Plugins.";
	const std::string youUpdate = "Both players need the same version: update to the latest from the Nexus Files tab, and remove or disable the old copy in the mod manager or Data\\F4SE\\Plugins.";
	// A server from 0.24.0 on names both versions; the client shows its own text for them.
	CHECK(Text::Reject(VersionCheck::Refusal(true, "0.24.1", "0.25.0"), "0.25.0") == "The host has F4Multiplayer 0.24.1 and you have 0.25.0. " + hostUpdates);
	CHECK(Text::Reject(VersionCheck::Refusal(false, "1.0.2", "0.24.3"), "0.24.3") == "The host has F4Multiplayer 1.0.2 and you have 0.24.3. " + youUpdate);
	// The English of the same, for the log.
	CHECK(Text::Reject(VersionCheck::Refusal(false, "1.0.2", "0.24.3"), "0.24.3", true) == "The host has F4Multiplayer 1.0.2 and you have 0.24.3. " + youUpdate);

	// A server at 0.23 or older says numbers: the host has the older version (ours is above all of them), named by the table.
	const auto refusal = [](int a_server, int a_you) {
		return std::format("Version mismatch: server uses protocol {}, you have {}. Install the same mod version.", a_server, a_you);
	};
	CHECK(Text::Reject(refusal(86, Protocol::HELLO_NUMBER), "0.24.0") == "The host has F4Multiplayer 0.23 and you have 0.24.0. " + hostUpdates);
	CHECK(Text::Reject(refusal(62, Protocol::HELLO_NUMBER), "0.24.0") == "The host has F4Multiplayer 0.13.0 to 0.15.1 and you have 0.24.0. " + hostUpdates);
	// A number older than the table's first line, or one no release used: the host's is just "older".
	CHECK(Text::Reject(refusal(30, Protocol::HELLO_NUMBER), "0.24.0") == "The host has an older F4Multiplayer than your 0.24.0. " + hostUpdates);
	CHECK(Text::Reject(refusal(80, Protocol::HELLO_NUMBER), "0.24.0") == "The host has an older F4Multiplayer than your 0.24.0. " + hostUpdates);
	// Whatever the text, no number of the protocol's reaches the player.
	for (const auto& reason : { refusal(86, 87), refusal(30, 87), std::string{ "Version mismatch: server uses protocol x, you have 87. Install the same mod version." } }) {
		const auto shown = Text::Reject(reason, "0.24.0");
		CHECK(shown.find("87") == std::string::npos);
		CHECK(shown.find("protocol") == std::string::npos);
	}

	// A language file's own text for a key goes over the English, with the same placeholders.
	Text::Use("de", Text::Parse(
		"reject.version_older = Der Host hat {host}, du {you}.\n"
		"reject.version_newer = Der Host hat {host}, du {you}; aktualisiere.\n"));
	CHECK(Text::Reject(refusal(85, Protocol::HELLO_NUMBER), "0.24.0") == "Der Host hat 0.22, du 0.24.0.");
	CHECK(Text::Reject(VersionCheck::Refusal(true, "0.24.1", "0.25.0"), "0.25.0") == "Der Host hat 0.24.1, du 0.25.0.");
	CHECK(Text::Reject(VersionCheck::Refusal(false, "0.25.0", "0.24.1"), "0.24.1") == "Der Host hat 0.25.0, du 0.24.1; aktualisiere.");
	// ... and the log keeps the English.
	CHECK(Text::Reject(VersionCheck::Refusal(true, "0.24.1", "0.25.0"), "0.25.0", true) == "The host has F4Multiplayer 0.24.1 and you have 0.25.0. " + hostUpdates);
	// No German text for the unknown-host case: the English.
	CHECK(Text::Reject(refusal(30, Protocol::HELLO_NUMBER), "0.24.0") == "The host has an older F4Multiplayer than your 0.24.0. " + hostUpdates);
}

TEST("text: the protocol numbers are frozen, every one a release used is named, and this build's version parses")
{
	// Since 0.24.0 the mod's version names the protocol: the table of numbers ends at the last one, 0.23's.
	CHECK(ModVersions::NamesOf(Protocol::LAST_NUMBER) == "0.23");
	CHECK(std::ranges::rbegin(ModVersions::TABLE)->protocol == Protocol::LAST_NUMBER);
	CHECK(ModVersions::NamesOf(Protocol::HELLO_NUMBER).empty());
	static_assert(Protocol::HELLO_NUMBER > Protocol::LAST_NUMBER);
	CHECK(VersionCheck::Parse(Text::OwnVersion()).has_value());
	CHECK(Text::OwnVersion() == VersionCheck::OWN);
	std::uint32_t last = 0;
	for (const auto& entry : ModVersions::TABLE) {
		CHECK(entry.protocol > last);  // ascending, none twice
		CHECK(!entry.versions.empty());
		CHECK(entry.versions.size() <= VersionCheck::MAX_NAMED_LENGTH);  // fits a refusal
		last = entry.protocol;
	}
}

TEST("text: the version a refusal names as the player's own is the one xmake.lua sets")
{
	const auto root = SourceTree::Root();
	REQUIRE(root.has_value());
	const auto lua = FileOf(*root / "xmake.lua");
	const std::regex setVersion{ R"re(set_version\("([0-9.]+)"\))re" };
	std::smatch match;
	REQUIRE(std::regex_search(lua, match, setVersion));
	CHECK(match[1].str() == std::string{ Text::OwnVersion() });
}
