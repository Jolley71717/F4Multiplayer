#include "ReportScrub.h"

#include "Redact.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <functional>
#include <regex>

namespace ReportScrub
{
	namespace
	{
		constexpr std::uint64_t STEAM_BASE = 76561197960265728ull;  // SteamID64 of account 0 (individual, public universe)
		constexpr std::size_t   REGEX_LINE_MAX = 2000;              // longer lines skip the old-line patterns (see OldLines)

		char Lower(char a_c) { return a_c >= 'A' && a_c <= 'Z' ? static_cast<char>(a_c - 'A' + 'a') : a_c; }

		bool IsDigit(char a_c) { return a_c >= '0' && a_c <= '9'; }

		bool IsHex(char a_c) { return IsDigit(a_c) || (a_c >= 'a' && a_c <= 'f') || (a_c >= 'A' && a_c <= 'F'); }

		bool IsAlpha(char a_c) { return (a_c >= 'a' && a_c <= 'z') || (a_c >= 'A' && a_c <= 'Z'); }

		// A letter or digit of a word: ASCII ones, '_' and every byte of a UTF-8 character other than ASCII (a name in
		// Cyrillic or Chinese is one word too).
		bool IsWord(char a_c) { return IsDigit(a_c) || IsAlpha(a_c) || a_c == '_' || static_cast<unsigned char>(a_c) >= 0x80; }

		bool IsSep(char a_c) { return a_c == '\\' || a_c == '/'; }

		bool EqualNoCase(std::string_view a_a, std::string_view a_b)
		{
			return a_a.size() == a_b.size() && std::ranges::equal(a_a, a_b, [](char a_x, char a_y) { return Lower(a_x) == Lower(a_y); });
		}

		// Where a folder name goes on: a letter of it, '-', or a '.' with more of the name after it.
		bool NameGoesOn(std::string_view a_line, std::size_t a_at)
		{
			if (a_at >= a_line.size()) {
				return false;
			}
			const char c = a_line[a_at];
			return IsWord(c) || c == '-' || (c == '.' && a_at + 1 < a_line.size() && IsWord(a_line[a_at + 1]));
		}

		// The length of a_path at a_at in a_line, with any case and any slashes ('\', '/', or a doubled backslash, as
		// JSON and C strings write it), ending where the folder's name ends; 0 when it is not there.
		std::size_t PathAt(std::string_view a_line, std::size_t a_at, std::string_view a_path)
		{
			if (a_at > 0 && IsWord(a_line[a_at - 1]) && !a_path.empty() && IsWord(a_path[0])) {
				return 0;
			}
			std::size_t j = a_at;
			for (std::size_t p = 0; p < a_path.size(); ++p) {
				if (IsSep(a_path[p])) {
					while (p + 1 < a_path.size() && IsSep(a_path[p + 1])) {
						++p;
					}
					if (j >= a_line.size() || !IsSep(a_line[j])) {
						return 0;
					}
					while (j < a_line.size() && IsSep(a_line[j])) {
						++j;
					}
					continue;
				}
				if (j >= a_line.size() || Lower(a_line[j]) != Lower(a_path[p])) {
					return 0;
				}
				++j;
			}
			return NameGoesOn(a_line, j) ? 0 : j - a_at;
		}

		std::vector<Known::Entry> Longest(std::vector<Known::Entry> a_entries, bool a_paths)
		{
			if (a_paths) {
				for (auto& entry : a_entries) {
					while (!entry.text.empty() && IsSep(entry.text.back())) {
						entry.text.pop_back();
					}
				}
			}
			std::erase_if(a_entries, [](const Known::Entry& a_entry) { return a_entry.text.empty(); });
			std::ranges::stable_sort(a_entries, std::greater{}, [](const Known::Entry& a_entry) { return a_entry.text.size(); });
			return a_entries;
		}

		std::string KnownPaths(std::string_view a_line, const std::vector<Known::Entry>& a_paths)
		{
			if (a_paths.empty()) {
				return std::string{ a_line };
			}
			std::string out;
			out.reserve(a_line.size());
			for (std::size_t i = 0; i < a_line.size();) {
				bool replaced = false;
				for (const auto& path : a_paths) {
					if (Lower(a_line[i]) != Lower(path.text[0]) && !(IsSep(a_line[i]) && IsSep(path.text[0]))) {
						continue;
					}
					if (const auto length = PathAt(a_line, i, path.text); length != 0) {
						out += path.label;
						i += length;
						replaced = true;
						break;
					}
				}
				if (!replaced) {
					out += a_line[i++];
				}
			}
			return out;
		}

		// The user's folder in any path under Users\ (Windows), Documents and Settings\ (old Windows) or /home/ (Linux,
		// and Wine's Z:\home\): "C:\Users\Alice\Documents" -> "C:\Users\<user>\Documents".
		std::string UserFolders(std::string_view a_line)
		{
			static constexpr std::array<std::string_view, 3> HOMES{ "users", "home", "documents and settings" };
			static constexpr std::array<std::string_view, 6> KEPT{ "public", "default", "default user", "all users", "<user>", "%username%" };
			std::string out;
			out.reserve(a_line.size());
			std::size_t i = 0;
			while (i < a_line.size()) {
				if (i > 0 && IsSep(a_line[i - 1])) {
					for (const auto home : HOMES) {
						if (i + home.size() >= a_line.size() || !EqualNoCase(a_line.substr(i, home.size()), home) || !IsSep(a_line[i + home.size()])) {
							continue;
						}
						auto start = i + home.size();
						while (start < a_line.size() && IsSep(a_line[start])) {
							++start;
						}
						auto end = start;
						while (end < a_line.size() && !IsSep(a_line[end]) && std::string_view{ "\"'<>|*?:;,()[]{}\t\r\n" }.find(a_line[end]) == std::string_view::npos) {
							++end;
						}
						// With no folder after it, the name ends at a space: "C:\Users\alice is ..." keeps "is ...".
						if (end == a_line.size() || !IsSep(a_line[end])) {
							end = start + (std::min)(end - start, a_line.substr(start, end - start).find(' '));
						}
						const auto name = a_line.substr(start, end - start);
						const bool kept = name.empty() || name[0] == '%' || name[0] == '<' ||
						                  std::ranges::any_of(KEPT, [&](std::string_view a_kept) { return EqualNoCase(name, a_kept); });
						if (!kept) {
							out.append(a_line.substr(i, start - i));
							out += USER;
							i = end;
						}
						break;
					}
				}
				if (i < a_line.size()) {
					out += a_line[i++];
				}
			}
			return out;
		}

		// A name of three letters or more is matched in any case; a shorter one only as written (or "Al" would take
		// "al" out of every word boundary it sits on).
		std::size_t NameAt(std::string_view a_line, std::size_t a_at, std::string_view a_name)
		{
			if (a_at + a_name.size() > a_line.size()) {
				return 0;
			}
			const auto there = a_line.substr(a_at, a_name.size());
			if (a_name.size() >= 3 ? !EqualNoCase(there, a_name) : there != a_name) {
				return 0;
			}
			if (IsWord(a_name.front()) && a_at > 0 && IsWord(a_line[a_at - 1])) {
				return 0;
			}
			const auto end = a_at + a_name.size();
			if (IsWord(a_name.back()) && end < a_line.size() && IsWord(a_line[end])) {
				return 0;
			}
			return a_name.size();
		}

		std::string KnownNames(std::string_view a_line, const std::vector<Known::Entry>& a_names)
		{
			if (a_names.empty()) {
				return std::string{ a_line };
			}
			std::string out;
			out.reserve(a_line.size());
			for (std::size_t i = 0; i < a_line.size();) {
				bool replaced = false;
				for (const auto& name : a_names) {
					if (Lower(a_line[i]) != Lower(name.text[0])) {
						continue;
					}
					if (const auto length = NameAt(a_line, i, name.text); length != 0) {
						out += name.label;
						i += length;
						replaced = true;
						break;
					}
				}
				if (!replaced) {
					out += a_line[i++];
				}
			}
			return out;
		}

		template <class T>
		bool ParseNumber(std::string_view a_text, T& a_out)
		{
			return !a_text.empty() && std::from_chars(a_text.data(), a_text.data() + a_text.size(), a_out).ec == std::errc{};
		}

		std::size_t DigitsAt(std::string_view a_line, std::size_t a_at)
		{
			auto end = a_at;
			while (end < a_line.size() && IsDigit(a_line[end])) {
				++end;
			}
			return end - a_at;
		}

		// A SteamID written other ways than its 17 digits, at a_at: [U:1:n] (Steam3, the brackets stay), STEAM_0:1:n
		// (Steam2), or 0x0110000100000001 (hex). How much it covers and the SteamID64, or 0.
		std::size_t OtherSteamIdAt(std::string_view a_line, std::size_t a_at, std::uint64_t& a_id)
		{
			const auto rest = a_line.substr(a_at);
			if (rest.starts_with("U:1:")) {
				const auto digits = DigitsAt(a_line, a_at + 4);
				std::uint64_t account = 0;
				if (digits > 0 && digits <= 10 && ParseNumber(rest.substr(4, digits), account) && account <= 0xFFFFFFFFull &&
					!(a_at + 4 + digits < a_line.size() && IsWord(a_line[a_at + 4 + digits]))) {
					a_id = STEAM_BASE + account;
					return 4 + digits;
				}
			}
			if (rest.starts_with("STEAM_") && rest.size() >= 11 && IsDigit(rest[6]) && rest[7] == ':' && (rest[8] == '0' || rest[8] == '1') && rest[9] == ':') {
				const auto digits = DigitsAt(a_line, a_at + 10);
				std::uint64_t half = 0;
				if (digits > 0 && digits <= 10 && ParseNumber(rest.substr(10, digits), half) && half <= 0x7FFFFFFFull &&
					!(a_at + 10 + digits < a_line.size() && IsWord(a_line[a_at + 10 + digits]))) {
					a_id = STEAM_BASE + half * 2 + static_cast<std::uint64_t>(rest[8] - '0');
					return 10 + digits;
				}
			}
			const std::size_t skip = rest.size() > 2 && rest[0] == '0' && (rest[1] == 'x' || rest[1] == 'X') ? 2 : 0;
			auto              end = skip;
			while (end < rest.size() && IsHex(rest[end])) {
				++end;
			}
			if (end - skip == 16 && !(end < rest.size() && IsWord(rest[end])) && EqualNoCase(rest.substr(skip, 8), "01100001")) {
				std::uint64_t id = 0;
				if (std::from_chars(rest.data() + skip, rest.data() + end, id, 16).ec == std::errc{}) {
					a_id = id;
					return end;
				}
			}
			return 0;
		}

		std::string OtherSteamIds(std::string_view a_line)
		{
			if (a_line.find("U:1:") == std::string_view::npos && a_line.find("STEAM_") == std::string_view::npos && a_line.find("1100001") == std::string_view::npos) {
				return std::string{ a_line };
			}
			std::string out;
			out.reserve(a_line.size());
			for (std::size_t i = 0; i < a_line.size();) {
				std::uint64_t id = 0;
				if (i == 0 || !IsWord(a_line[i - 1])) {
					if (const auto length = OtherSteamIdAt(a_line, i, id); length != 0) {
						out += Redact::Alias(id);
						i += length;
						continue;
					}
				}
				out += a_line[i++];
			}
			return out;
		}

		// An IPv6 address a_run is (hex groups and colons: eight groups, or fewer with one "::"), masked the way
		// Redact::MaskAddress masks one ("2001:db8:85a3:8d3:x"); empty when it is none, or loopback.
		std::string MaskedIpv6(std::string_view a_run)
		{
			const auto colons = std::ranges::count(a_run, ':');
			if (colons < 2 || colons > 7 || a_run == "::1" || a_run.find(":::") != std::string_view::npos || std::ranges::none_of(a_run, IsDigit)) {
				return {};
			}
			const auto gap = a_run.find("::");
			if (gap != std::string_view::npos && a_run.find("::", gap + 1) != std::string_view::npos) {
				return {};
			}
			std::size_t pos = 0;
			while (pos <= a_run.size()) {
				const auto end = (std::min)(a_run.find(':', pos), a_run.size());
				const auto length = end - pos;
				if (length > 4) {
					return {};
				}
				// An empty group only where the "::" is.
				if (length == 0 && (gap == std::string_view::npos || pos < gap || pos > gap + 2)) {
					return {};
				}
				pos = end + 1;
			}
			if (gap == std::string_view::npos && colons != 7) {
				return {};
			}
			std::string kept;
			int         groups = 0;
			for (pos = 0; groups < 4 && pos < a_run.size();) {
				const auto end = (std::min)(a_run.find(':', pos), a_run.size());
				if (end == pos) {
					break;
				}
				kept += a_run.substr(pos, end - pos);
				kept += ':';
				++groups;
				pos = end + 1;
			}
			return kept + "x";
		}

		std::string Ipv6(std::string_view a_line)
		{
			if (std::ranges::count(a_line, ':') < 2) {
				return std::string{ a_line };
			}
			std::string out;
			out.reserve(a_line.size());
			for (std::size_t i = 0; i < a_line.size();) {
				const char c = a_line[i];
				const bool starts = (IsHex(c) || c == ':') && (i == 0 || (!IsWord(a_line[i - 1]) && a_line[i - 1] != ':' && a_line[i - 1] != '.'));
				if (!starts) {
					out += a_line[i++];
					continue;
				}
				auto end = i;
				while (end < a_line.size() && (IsHex(a_line[end]) || a_line[end] == ':')) {
					++end;
				}
				const auto run = a_line.substr(i, end - i);
				const bool bounded = end == a_line.size() || (!IsWord(a_line[end]) && a_line[end] != '.');
				const auto masked = bounded ? MaskedIpv6(run) : std::string{};
				out += masked.empty() ? std::string{ run } : masked;
				i = end;
			}
			return out;
		}

		bool IsEmailLocal(char a_c) { return IsDigit(a_c) || IsAlpha(a_c) || std::string_view{ "._%+-" }.find(a_c) != std::string_view::npos; }

		bool IsDomain(char a_c) { return IsDigit(a_c) || IsAlpha(a_c) || a_c == '.' || a_c == '-'; }

		std::string Emails(std::string_view a_line)
		{
			if (a_line.find('@') == std::string_view::npos) {
				return std::string{ a_line };
			}
			std::string out;
			std::size_t copied = 0;
			for (auto at = a_line.find('@'); at != std::string_view::npos; at = a_line.find('@', at + 1)) {
				auto start = at;
				while (start > copied && IsEmailLocal(a_line[start - 1])) {
					--start;
				}
				while (start < at && a_line[start] == '.') {
					++start;
				}
				auto end = at + 1;
				while (end < a_line.size() && IsDomain(a_line[end])) {
					++end;
				}
				while (end > at + 1 && (a_line[end - 1] == '.' || a_line[end - 1] == '-')) {
					--end;  // the full stop of the sentence it ends
				}
				const auto domain = a_line.substr(at + 1, end - at - 1);
				const auto dot = domain.rfind('.');
				const bool email = start < at && dot != std::string_view::npos && dot > 0 && domain.size() - dot - 1 >= 2 &&
				                   std::ranges::all_of(domain.substr(dot + 1), IsAlpha) && domain[0] != '-';
				if (email) {
					out.append(a_line.substr(copied, start - copied));
					out += EMAIL;
					copied = end;
					at = end - 1;
				}
			}
			out.append(a_line.substr(copied));
			return out;
		}

		std::string Vanity(std::string_view a_line)
		{
			constexpr std::string_view URL = "steamcommunity.com/id/";
			std::string                out{ a_line };
			for (std::size_t from = 0;;) {
				std::size_t at = std::string::npos;
				for (std::size_t i = from; i + URL.size() <= out.size(); ++i) {
					if (EqualNoCase(std::string_view{ out }.substr(i, URL.size()), URL)) {
						at = i;
						break;
					}
				}
				if (at == std::string::npos) {
					return out;
				}
				const auto start = at + URL.size();
				auto       end = start;
				while (end < out.size() && std::string_view{ "/\\ \t\"'<>()[]{}|,;" }.find(out[end]) == std::string_view::npos) {
					++end;
				}
				if (end > start) {
					out.replace(start, end - start, VANITY);
				}
				from = start + (end > start ? VANITY.size() : 0);
			}
		}

		// Lines older builds wrote with a player's, a friend's or our own Steam name in them, or a host's address, before
		// the log named players by number (0.6 to 0.9). dist/F4Multiplayer-report.ps1 has the same patterns.
		struct OldLine
		{
			std::string_view trigger;  // the line holds this, or the pattern is not tried
			bool             quoted;   // ... and a single quote
			std::regex       pattern;
			std::string_view replace;
		};

		const std::vector<OldLine>& OldLines()
		{
			static const std::vector<OldLine> lines = [] {
				std::vector<OldLine> made;
				const auto           add = [&](std::string_view a_trigger, bool a_quoted, const char* a_pattern, std::string_view a_replace) {
					made.push_back({ a_trigger, a_quoted, std::regex{ a_pattern, std::regex::ECMAScript | std::regex::optimize }, a_replace });
				};
				add("Steam: ready as ", false, R"((Steam: ready as ).*?(?= \((?:[0-9]{17}|~[0-9a-f]{6})\)))", "$1<you>");
				add("Steam: friend ", false, R"((Steam: friend ).*?(?= \((?:[0-9]{17}|~[0-9a-f]{6})\) state=))", "$1<friend>");
				add("RemotePlayers: ", true,
					R"((RemotePlayers: (?:spawned [0-9A-Fa-f]{8} for |failed to spawn puppet for |the player is in )?)'.*?'(?=s frame copy| stand-in| asked to look like|$))",
					"$1'<player>'");
				add("server: ", true, R"((server: (?:dropping the old connection of )?)'.*?'(?= joined| came back| left| sends too many| joins with| \(|$))", "$1'<player>'");
				add("NetClient: ", false, R"(((?:NetClient: (?:cannot resolve|connecting to)) '?)(?!steam:|~|127\.|localhost|\[::1\])[^'\s()]+)", "$1<address>");
				add("Connection: connecting to ", false, R"((Connection: connecting to '?)(?!steam:|~|127\.|localhost|\[::1\])[^'\s()]+)", "$1<address>");
				add("SteamClient: can't connect to ", false, R"((SteamClient: can't connect to '?)(?!steam:|~|that address)[^'\s()]+)", "$1<address>");
				return made;
			}();
			return lines;
		}

		std::string OldLinesOut(std::string_view a_line)
		{
			std::string out{ a_line };
			// A long line is no line of these (each is short); std::regex recurses, and must not run out of stack on one.
			if (out.size() > REGEX_LINE_MAX) {
				return out;
			}
			for (const auto& old : OldLines()) {
				if (out.find(old.trigger) == std::string::npos || (old.quoted && out.find('\'') == std::string::npos)) {
					continue;
				}
				out = std::regex_replace(out, old.pattern, std::string{ old.replace });
			}
			return out;
		}
	}

	bool IsCommonUserName(std::string_view a_name)
	{
		static constexpr std::array<std::string_view, 12> COMMON{ "user", "users", "admin", "administrator", "owner", "pc", "steamuser", "default", "public", "guest",
			"player", "windows" };
		return std::ranges::any_of(COMMON, [&](std::string_view a_common) { return EqualNoCase(a_name, a_common); });
	}

	bool IsNumberedPlayer(std::string_view a_name)
	{
		constexpr std::string_view PLAYER_WORD = "player ";
		return a_name.size() > PLAYER_WORD.size() && EqualNoCase(a_name.substr(0, PLAYER_WORD.size()), PLAYER_WORD) &&
		       std::ranges::all_of(a_name.substr(PLAYER_WORD.size()), IsDigit);
	}

	namespace
	{
		// a_known with its entries longest first ("Alice Smith" before "Alice"); Text sorts it once for all its lines.
		Known Sorted(const Known& a_known)
		{
			return { Longest(a_known.paths, true), Longest(a_known.names, false) };
		}

		std::string SortedLine(std::string_view a_line, const Known& a_sorted)
		{
			auto line = OldLinesOut(a_line);
			line = KnownPaths(line, a_sorted.paths);
			line = UserFolders(line);
			line = KnownNames(line, a_sorted.names);
			line = Emails(line);
			line = Vanity(line);
			line = Redact::Scrub(line);
			line = OtherSteamIds(line);
			line = Ipv6(line);
			return line;
		}
	}

	std::string Line(std::string_view a_line, const Known& a_known)
	{
		return SortedLine(a_line, Sorted(a_known));
	}

	std::string Text(std::string_view a_text, const Known& a_known)
	{
		const auto  sorted = Sorted(a_known);
		std::string out;
		out.reserve(a_text.size() + a_text.size() / 16);
		std::size_t start = 0;
		while (start <= a_text.size()) {
			const auto newline = a_text.find('\n', start);
			auto       line = a_text.substr(start, newline == std::string_view::npos ? std::string_view::npos : newline - start);
			const bool cr = line.ends_with('\r');
			if (cr) {
				line.remove_suffix(1);
			}
			out += SortedLine(line, sorted);
			if (cr) {
				out += '\r';
			}
			if (newline == std::string_view::npos) {
				break;
			}
			out += '\n';
			start = newline + 1;
		}
		return out;
	}
}
