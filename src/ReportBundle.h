#pragma once

#include "CrashReport.h"
#include "HangDetector.h"
#include "LogRotation.h"
#include "ReportScrub.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

// The bug report: one plain-text file, F4Multiplayer-report-<date>_<time>.txt next to the log, that is safe to attach to
// a public GitHub issue. It holds this launch's plugin log and the previous one, the mod's newest crash and hang
// reports, and a crash logger's newest crash log (Buffout 4, Addictol, Crash Logger: crash-<time>.log in the log's
// folder or one below it), each through ReportScrub (names, Steam ids, addresses, the Windows user's folder). Never a
// .dmp: a minidump holds the user's paths in binary and goes to the maintainer privately, if at all.
// One text file rather than a zip: the project links no compression library (a zip would only be stored, no smaller),
// GitHub takes .txt attachments and shows them in the browser, and a player can open it in Notepad and read what they
// are about to post. A file too long for that keeps its start and its end (PART_MAX). BugReport.cpp writes it; this
// is the game-free part, which the tests run.
namespace ReportBundle
{
	constexpr std::string_view FILE_PREFIX = "F4Multiplayer-report-";
	constexpr std::string_view SUFFIX = ".txt";
	constexpr std::size_t      KEEP_FILES = 3;
	constexpr std::uintmax_t   PART_MAX = 3 * 1024 * 1024;  // per file: GitHub takes 25 MB, and five such parts fit
	constexpr std::uintmax_t   PART_HEAD = 512 * 1024;      // of a longer file, its start (the launch's set-up), then its end

	// A path's text as UTF-8, and back. path::string() would throw on Windows for a name the system's code page lacks
	// (a player's own file in the folder named in Cyrillic, say), and the report would not be written.
	inline std::string Utf8(const std::filesystem::path& a_path)
	{
		const auto text = a_path.u8string();
		return { text.begin(), text.end() };
	}

	inline std::filesystem::path Path(std::string_view a_utf8)
	{
		return std::filesystem::path{ std::u8string{ a_utf8.begin(), a_utf8.end() } };
	}

	enum class Kind : std::uint8_t
	{
		kLog,          // this launch's plugin log
		kPreviousLog,  // the launch's before (F4Multiplayer.1.log): the one that saw a crash, after a restart
		kCrashReport,  // the mod's newest F4Multiplayer-crash-<time>.txt
		kHangReport,   // the mod's newest F4Multiplayer-hang-<time>.txt
		kCrashLogger,  // a crash logger's newest crash-<time>.log
	};

	constexpr std::string_view Describe(Kind a_kind)
	{
		switch (a_kind) {
		case Kind::kLog:
			return "this launch's plugin log";
		case Kind::kPreviousLog:
			return "the previous launch's plugin log";
		case Kind::kCrashReport:
			return "the mod's newest crash report";
		case Kind::kHangReport:
			return "the mod's newest hang report";
		default:
			return "a crash logger's newest crash log";
		}
	}

	struct Part
	{
		Kind                  kind = Kind::kLog;
		std::filesystem::path path;
		std::string           shown;  // its name, from the log's folder ("F4Multiplayer.log", "Plugins/crash-....log"): never the folder
	};

	// The "2026-11-04_07-04-37" of a name the crash or hang reports' rule makes with a_prefix (HangWatch::IsHangFile).
	inline std::optional<std::string_view> Stamp(std::string_view a_name, std::string_view a_prefix)
	{
		if (!HangWatch::IsHangFile(a_name, SUFFIX, a_prefix)) {
			return std::nullopt;
		}
		return a_name.substr(a_prefix.size(), a_name.size() - a_prefix.size() - SUFFIX.size());
	}

	// The newest of a_names that is such a report (a .txt: never a .dmp or a half-written .tmp).
	inline std::optional<std::string> Newest(const std::vector<std::string>& a_names, std::string_view a_prefix)
	{
		std::optional<std::string> newest;
		for (const auto& name : a_names) {
			if (Stamp(name, a_prefix) && (!newest || name > *newest)) {
				newest = name;
			}
		}
		return newest;
	}

	// After a crash or a hang, at the next start-up: a crash or hang report in a_names (the log folder's files) is newer
	// than the newest bug report, so no bug report holds it yet. (A hang's report is written as the hang is, a second
	// before or the same second; a crash's only at the next launch: see BugReport.h.)
	inline bool NeedsReport(const std::vector<std::string>& a_names)
	{
		const auto report = Newest(a_names, FILE_PREFIX);
		const auto reportStamp = report ? Stamp(*report, FILE_PREFIX) : std::nullopt;
		for (const auto prefix : { CrashReport::FILE_PREFIX, HangWatch::FILE_PREFIX }) {
			const auto newest = Newest(a_names, prefix);
			if (newest && (!reportStamp || *Stamp(*newest, prefix) > *reportStamp)) {
				return true;
			}
		}
		return false;
	}

	// A crash logger's crash log: crash-<time>.log, as Buffout 4, Addictol and Crash Logger name theirs (any case).
	inline bool IsCrashLoggerLog(std::string_view a_name)
	{
		const auto lower = [](std::string_view a_text) {
			std::string out{ a_text };
			std::ranges::transform(out, out.begin(), [](char a_c) { return a_c >= 'A' && a_c <= 'Z' ? static_cast<char>(a_c - 'A' + 'a') : a_c; });
			return out;
		};
		const auto name = lower(a_name);
		return name.size() > 10 && name.starts_with("crash-") && name.ends_with(".log");
	}

	// Which files go in, from the log's folder a_folder (a_logName: the plugin log's file name there).
	inline std::vector<Part> Pick(const std::filesystem::path& a_folder, std::string_view a_logName)
	{
		std::vector<Part> parts;
		std::error_code   ec;
		const auto        log = a_folder / Path(a_logName);
		for (const auto& [kind, path] : { std::pair{ Kind::kLog, log }, std::pair{ Kind::kPreviousLog, LogRotation::Kept(log, 1) } }) {
			if (std::filesystem::is_regular_file(path, ec)) {
				parts.push_back({ kind, path, Utf8(path.filename()) });
			}
		}
		std::vector<std::string>        names;
		std::optional<Part>             logger;
		std::filesystem::file_time_type loggerTime{};
		const auto look = [&](const std::filesystem::path& a_dir, const std::string& a_shownDir) {
			std::error_code dirEc;
			for (std::filesystem::directory_iterator it{ a_dir, dirEc }, end; !dirEc && it != end; it.increment(dirEc)) {
				std::error_code fileEc;
				if (!it->is_regular_file(fileEc)) {
					continue;
				}
				const auto name = Utf8(it->path().filename());
				if (a_shownDir.empty()) {
					names.push_back(name);
				}
				if (IsCrashLoggerLog(name)) {
					const auto time = it->last_write_time(fileEc);
					if (!fileEc && (!logger || time > loggerTime)) {
						logger = Part{ Kind::kCrashLogger, it->path(), a_shownDir + name };
						loggerTime = time;
					}
				}
			}
		};
		look(a_folder, "");
		// One folder down too: a crash logger may keep its logs in a folder of its own there.
		ec.clear();
		for (std::filesystem::directory_iterator it{ a_folder, ec }, end; !ec && it != end; it.increment(ec)) {
			std::error_code dirEc;
			if (it->is_directory(dirEc)) {
				look(it->path(), Utf8(it->path().filename()) + "/");
			}
		}
		for (const auto& [kind, prefix] : { std::pair{ Kind::kCrashReport, CrashReport::FILE_PREFIX }, std::pair{ Kind::kHangReport, HangWatch::FILE_PREFIX } }) {
			if (const auto newest = Newest(names, prefix)) {
				parts.push_back({ kind, a_folder / Path(*newest), *newest });
			}
		}
		if (logger) {
			parts.push_back(std::move(*logger));
		}
		return parts;
	}

	// At start-up, from the log folder's files: a bug report is due. Either NeedsReport says so for the mod's own crash
	// and hang reports, or a crash logger caught a crash ours did not write up (it ended the game first, or ours is
	// off): its newest log ends the previous launch (written no more than a minute before that launch's log last was,
	// or after) and is newer than the newest bug report. An old crash log of some launch long ago is not one.
	inline bool NeedsReport(const std::filesystem::path& a_folder, std::string_view a_logName)
	{
		std::vector<std::string> names;
		std::error_code          ec;
		for (std::filesystem::directory_iterator it{ a_folder, ec }, end; !ec && it != end; it.increment(ec)) {
			names.push_back(Utf8(it->path().filename()));
		}
		if (NeedsReport(names)) {
			return true;
		}
		const auto parts = Pick(a_folder, a_logName);
		const auto time = [&](Kind a_kind) -> std::optional<std::filesystem::file_time_type> {
			const auto found = std::ranges::find(parts, a_kind, &Part::kind);
			std::error_code timeEc;
			const auto      at = found == parts.end() ? std::filesystem::file_time_type{} : std::filesystem::last_write_time(found->path, timeEc);
			return found == parts.end() || timeEc ? std::nullopt : std::optional{ at };
		};
		const auto logger = time(Kind::kCrashLogger);
		const auto previous = time(Kind::kPreviousLog);
		if (!logger || !previous || *logger < *previous - std::chrono::minutes{ 1 }) {
			return false;
		}
		const auto report = Newest(names, FILE_PREFIX);
		if (!report) {
			return true;
		}
		std::error_code reportEc;
		const auto      reportTime = std::filesystem::last_write_time(a_folder / Path(*report), reportEc);
		return reportEc || *logger > reportTime;
	}

	// A file's text for the report: all of it up to PART_MAX, or else its first PART_HEAD and its last bytes, each cut
	// at a line's end, with a line saying how much was left out between. a_head and a_tail are what was read of a file
	// of a_size bytes (the whole file in a_head when it is short enough).
	inline std::string Joined(std::string a_head, std::string_view a_tail, std::uintmax_t a_size)
	{
		if (a_size <= PART_MAX) {
			return a_head;
		}
		if (const auto end = a_head.rfind('\n'); end != std::string::npos) {
			a_head.resize(end + 1);
		}
		if (const auto start = a_tail.find('\n'); start != std::string_view::npos) {
			a_tail.remove_prefix(start + 1);
		}
		const auto left = a_size - a_head.size() - a_tail.size();
		return a_head + std::format("[... {} KB of this file left out here: the report keeps a long file's start and end ...]\n", (left + 1023) / 1024) + std::string{ a_tail };
	}

	// Reads a_path for the report (Joined); nothing when it can't be read.
	inline std::optional<std::string> Read(const std::filesystem::path& a_path)
	{
		std::error_code ec;
		const auto      size = std::filesystem::file_size(a_path, ec);
		std::ifstream   in{ a_path, std::ios::binary };
		if (ec || !in) {
			return std::nullopt;
		}
		const auto read = [&](std::uintmax_t a_at, std::uintmax_t a_count) {
			std::string text(static_cast<std::size_t>(a_count), '\0');
			in.seekg(static_cast<std::streamoff>(a_at));
			in.read(text.data(), static_cast<std::streamsize>(text.size()));
			text.resize(static_cast<std::size_t>(in.gcount()));
			in.clear();
			return text;
		};
		if (size <= PART_MAX) {
			return read(0, size);
		}
		const auto head = read(0, PART_HEAD);
		const auto tail = read(size - (PART_MAX - PART_HEAD), PART_MAX - PART_HEAD);
		return Joined(head, tail, size);
	}

	// "12 KB", "3 min" and the like, for the list at the top.
	inline std::string Size(std::uintmax_t a_bytes)
	{
		return a_bytes < 1024 ? std::format("{} bytes", a_bytes) : std::format("{} KB", (a_bytes + 1023) / 1024);
	}

	inline std::string Age(std::chrono::seconds a_age)
	{
		const auto minutes = std::chrono::duration_cast<std::chrono::minutes>(a_age).count();
		if (minutes < 1) {
			return "less than a minute before this report";
		}
		if (minutes < 120) {
			return std::format("{} min before this report", minutes);
		}
		if (minutes < 48 * 60) {
			return std::format("{} hours before this report", minutes / 60);
		}
		return std::format("{} days before this report", minutes / (24 * 60));
	}

	struct Facts
	{
		std::string version;  // the plugin's
		std::string time;     // "2026-11-04 07:04:37", local
		std::string why;      // "asked for in the menu", "after a crash or a hang"
	};

	struct Gathered
	{
		Part                       part;
		std::optional<std::string> text;  // none: it couldn't be read
		std::uintmax_t             size = 0;
		std::chrono::seconds       age{};
	};

	// The report's text: what it is and holds, then every file through ReportScrub::Text.
	inline std::string Assemble(const Facts& a_facts, const std::vector<Gathered>& a_parts, const ReportScrub::Known& a_known)
	{
		std::string out = std::format("F4Multiplayer {} bug report, {} ({})\n", a_facts.version, a_facts.time, a_facts.why);
		out += "Attach this one file to your bug report: https://github.com/Jolley71717/F4Multiplayer/issues/new?template=bug_report.yml\n";
		out += "Taken out of every file below: the Steam names of you, the players and the friends this game saw this launch, and "
		       "any name an older build of the mod logged; Steam IDs (as ~ aliases: the same account has the same alias all through "
		       "this file); the last part of IP addresses; e-mail addresses; your Windows user name, computer name and user folder "
		       "(%USERNAME%, %COMPUTERNAME%, %USERPROFILE%). No .dmp file is ever in it. It is plain text: read it before you post it.\n";
		out += "It holds:\n";
		for (const auto kind : { Kind::kLog, Kind::kPreviousLog, Kind::kCrashReport, Kind::kHangReport, Kind::kCrashLogger }) {
			const auto found = std::ranges::find_if(a_parts, [&](const Gathered& a_gathered) { return a_gathered.part.kind == kind; });
			if (found == a_parts.end()) {
				out += std::format("  {}: none\n", Describe(kind));
			} else if (!found->text) {
				out += std::format("  {}: {} couldn't be read\n", Describe(kind), ReportScrub::Line(found->part.shown, a_known));
			} else {
				out += std::format("  {}: {} ({}, written {})\n", Describe(kind), ReportScrub::Line(found->part.shown, a_known), Size(found->size), Age(found->age));
			}
		}
		for (const auto& gathered : a_parts) {
			if (!gathered.text) {
				continue;
			}
			const auto shown = ReportScrub::Line(gathered.part.shown, a_known);
			out += std::format("\n===== {}: {} =====\n", shown, Describe(gathered.part.kind));
			out += ReportScrub::Text(*gathered.text, a_known);
			if (!out.ends_with('\n')) {
				out += '\n';
			}
			out += std::format("===== end of {} =====\n", shown);
		}
		return out;
	}

	// The report files' rule: the newest KEEP_FILES stay, and none half-written.
	inline std::vector<std::string> FilesToRemove(std::vector<std::string> a_names)
	{
		return HangWatch::HangFilesToRemove(std::move(a_names), KEEP_FILES, FILE_PREFIX);
	}

	struct Written
	{
		std::filesystem::path path;   // the report (empty when it wasn't written)
		std::string           error;  // why not
	};

	// Gathers, scrubs and writes the report into a_folder as F4Multiplayer-report-<a_stamp>.txt (a_stamp as
	// "2026-11-04_07-04-37"), by way of a .tmp file renamed when whole; then removes older reports past KEEP_FILES.
	inline Written Write(const std::filesystem::path& a_folder, std::string_view a_logName, std::string_view a_stamp, const Facts& a_facts, const ReportScrub::Known& a_known)
	{
		std::vector<Gathered> gathered;
		const auto            now = std::filesystem::file_time_type::clock::now();
		for (auto& part : Pick(a_folder, a_logName)) {
			std::error_code ec;
			Gathered        one{ .part = part, .text = Read(part.path) };
			one.size = std::filesystem::file_size(part.path, ec);
			const auto time = std::filesystem::last_write_time(part.path, ec);
			one.age = ec ? std::chrono::seconds{} : std::chrono::duration_cast<std::chrono::seconds>(now - time);
			gathered.push_back(std::move(one));
		}
		const auto text = Assemble(a_facts, gathered, a_known);
		const auto name = std::format("{}{}{}", FILE_PREFIX, a_stamp, SUFFIX);
		const auto path = a_folder / name;
		auto       partial = path;
		partial += HangWatch::PARTIAL_SUFFIX;
		{
			std::ofstream out{ partial, std::ios::binary | std::ios::trunc };
			out.write(text.data(), static_cast<std::streamsize>(text.size()));
			out.close();
			if (!out) {
				std::error_code ec;
				std::filesystem::remove(partial, ec);
				return { {}, "couldn't write " + Utf8(partial.filename()) };
			}
		}
		std::error_code ec;
		std::filesystem::rename(partial, path, ec);
		if (ec) {
			std::filesystem::remove(partial, ec);
			return { {}, std::format("couldn't name it {} ({})", name, ec.message()) };
		}
		std::vector<std::string> names;
		for (std::filesystem::directory_iterator it{ a_folder, ec }, end; !ec && it != end; it.increment(ec)) {
			names.push_back(Utf8(it->path().filename()));
		}
		for (const auto& old : FilesToRemove(std::move(names))) {
			std::filesystem::remove(a_folder / old, ec);
		}
		return { path, {} };
	}
}
