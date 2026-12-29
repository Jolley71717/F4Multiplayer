#pragma once

#include <algorithm>
#include <compare>
#include <cstdint>
#include <format>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "GameVersions.h"
#include "Text.h"

// What the plugin checks of the player's setup before it touches the game (Startup.cpp gathers the facts at F4SE's
// query and load): the game's version, the Address Library file for it, and Steam. The plugin reads the game's code
// through the Address Library (CommonLibF4's REL::ID), and a wrong setup ended in a crash or in the library's own
// "Redownload the latest Address Library" box, which closed the game before our log said why. Now a game the mod is
// not built for, or a missing or broken Address Library file, turns the mod off for that launch: F4SE is told no
// (a next-gen F4SE then asks whether to go on without it), a box says in plain words what is wrong and what to install, and the log's first lines say the same.
// Pure, so it is unit tested.
namespace StartupCheck
{
	using GameVersions::Support;
	using GameVersions::Version;

	// The game the plugin is built for and tested in (CommonLibF4's RUNTIME_LATEST: Startup.cpp checks the two agree).
	inline constexpr Version GAME = GameVersions::TESTED;
	// The first next-gen build (2024-04-25); everything before it is old-gen (1.10.163 is its last).
	inline constexpr Version FIRST_NEXT_GEN = GameVersions::FIRST_NEXT_GEN;
	// Old-gen's last version, the one the experimental core is for (oldgame/OldGame.h).
	inline constexpr Version OLD_GAME = GameVersions::OLD_GAME;
	// The first F4SE whose interface has GetSaveFolderName (and so the log's folder CommonLib opens).
	inline constexpr Version F4SE_SAVE_FOLDER{ 0, 7, 1, 0 };

	// A version as F4SE packs it in its interface (MAKE_EXE_VERSION: major 8 bits, minor 8, build 12, sub 4).
	[[nodiscard]] constexpr Version Unpack(std::uint32_t a_packed)
	{
		return { static_cast<std::uint16_t>((a_packed >> 24) & 0xFF), static_cast<std::uint16_t>((a_packed >> 16) & 0xFF), static_cast<std::uint16_t>((a_packed >> 4) & 0xFFF),
			static_cast<std::uint16_t>(a_packed & 0xF) };
	}

	// "1.11.240"; the fourth number only when it isn't 0.
	[[nodiscard]] inline std::string Name(const Version& a_version)
	{
		auto name = std::format("{}.{}.{}", a_version.major, a_version.minor, a_version.build);
		if (a_version.sub != 0) {
			name += std::format(".{}", a_version.sub);
		}
		return name;
	}

	// The Address Library's file for a game version, as CommonLib looks for it beside the plugin
	// (Data/F4SE/Plugins/version-1-11-240-0.bin).
	[[nodiscard]] inline std::string LibraryFile(const Version& a_game)
	{
		return std::format("version-{}-{}-{}-{}.bin", a_game.major, a_game.minor, a_game.build, a_game.sub);
	}

	// The game version an Address Library file is for, from its name ("version-1-11-191-0.bin"); nothing for any
	// other file. Case does not matter (Windows' file names don't).
	[[nodiscard]] inline std::optional<Version> LibraryVersion(std::string_view a_file)
	{
		std::string lower;
		for (const char c : a_file) {
			lower += static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
		}
		std::string_view rest{ lower };
		if (!rest.starts_with("version-") || !rest.ends_with(".bin")) {
			return std::nullopt;
		}
		rest = rest.substr(8, rest.size() - 12);
		std::uint16_t parts[4]{};
		for (std::size_t i = 0; i < 4; ++i) {
			const auto dash = i < 3 ? rest.find('-') : rest.size();
			if (dash == std::string_view::npos || dash == 0 || dash > 5) {
				return std::nullopt;
			}
			std::uint32_t value = 0;
			for (const char c : rest.substr(0, dash)) {
				if (c < '0' || c > '9') {
					return std::nullopt;
				}
				value = value * 10 + static_cast<std::uint32_t>(c - '0');
			}
			if (value > 0xFFFF) {
				return std::nullopt;
			}
			parts[i] = static_cast<std::uint16_t>(value);
			rest = i < 3 ? rest.substr(dash + 1) : std::string_view{};
		}
		return Version{ parts[0], parts[1], parts[2], parts[3] };
	}

	// Whether an Address Library file for F4SE (CommonLib's format 0) is whole: a 64-bit count, then that many
	// 16-byte pairs (an id and its offset). A cut-off download or an empty file is not, and CommonLib would read past
	// its end.
	[[nodiscard]] constexpr bool LibraryWhole(std::uint64_t a_fileSize, std::uint64_t a_count)
	{
		constexpr std::uint64_t HEADER = 8;
		constexpr std::uint64_t PAIR = 16;
		return a_fileSize >= HEADER && a_count > 0 && a_count <= (a_fileSize - HEADER) / PAIR;
	}

	struct Facts
	{
		Version              game;                   // the running Fallout4.exe, as F4SE reports it
		Version              f4se;                   // F4SE's own version
		bool                 libraryLooked = true;   // the plugin's folder could be looked in (false: no answer, no decline)
		bool                 libraryFound = false;   // LibraryFile(game) is in the plugin's folder
		std::optional<bool>  libraryWhole;           // and is whole (LibraryWhole); nothing: not read
		std::vector<Version> otherLibraries;         // Address Library files there for other game versions
		bool                 steamLibrary = false;   // the game has steam_api64.dll loaded
	};

	enum class Problem
	{
		kNone,
		kOldGen,               // an old-gen game (1.10.163, often a downgrade)
		kOlderGame,            // a next-gen game before 1.11.240 that is not one of GameVersions::EXPERIMENTAL
		kNewerGame,            // a game patch newer than this build of the mod
		kNoLibrary,            // the right game, no Address Library file at all
		kLibraryOtherVersion,  // the right game, only Address Library files for other versions
		kLibraryDamaged,       // the right game and file, but the file is cut off or empty
		kOldF4SE,              // an experimental version with an F4SE before F4SE_SAVE_FOLDER
		kOnlyLookedAt,         // one of GameVersions::LOOKED_AT, after its code was compared (Startup::Allowed, not Check)
		kEngineDiffers,        // an experimental version whose code is not what the mod needs (EngineCheck.h, not Check)
	};

	// What is wrong with the Address Library's file for the running game, if anything.
	[[nodiscard]] inline Problem LibraryProblem(const Facts& a_facts)
	{
		if (!a_facts.libraryLooked) {
			return Problem::kNone;  // could not tell: CommonLib reads the file next and says what it finds
		}
		if (!a_facts.libraryFound) {
			return a_facts.otherLibraries.empty() ? Problem::kNoLibrary : Problem::kLibraryOtherVersion;
		}
		return a_facts.libraryWhole == false ? Problem::kLibraryDamaged : Problem::kNone;
	}

	// What stops the mod from running in this game, if anything. The game's version comes first: with the wrong
	// game no Address Library file can help.
	[[nodiscard]] inline Problem Check(const Facts& a_facts)
	{
		if (GameVersions::SupportOf(a_facts.game) == Support::kRefused) {
			return a_facts.game < FIRST_NEXT_GEN ? Problem::kOldGen : a_facts.game < GAME ? Problem::kOlderGame : Problem::kNewerGame;
		}
		if (a_facts.f4se < F4SE_SAVE_FOLDER) {
			return Problem::kOldF4SE;
		}
		return LibraryProblem(a_facts);
	}

	// The text key of the box (and the log line) for a problem; empty for none.
	[[nodiscard]] inline std::string_view Key(Problem a_problem)
	{
		switch (a_problem) {
		case Problem::kOldGen:
			return "startup.old_gen";
		case Problem::kOlderGame:
			return "startup.older_game";
		case Problem::kNewerGame:
			return "startup.newer_game";
		case Problem::kNoLibrary:
			return "startup.no_library";
		case Problem::kLibraryOtherVersion:
			return "startup.library_other";
		case Problem::kLibraryDamaged:
			return "startup.library_damaged";
		case Problem::kOldF4SE:
			return "startup.old_f4se";
		case Problem::kOnlyLookedAt:
			return "startup.only_looked_at";
		case Problem::kEngineDiffers:
			return "startup.engine_differs";
		default:
			return {};
		}
	}

	// The other versions' Address Library files, named by their game version ("1.11.191, 1.10.163").
	[[nodiscard]] inline std::string OtherNames(const Facts& a_facts)
	{
		auto versions = a_facts.otherLibraries;
		std::ranges::sort(versions, std::greater{});
		std::string names;
		for (const auto& version : versions) {
			names += (names.empty() ? "" : ", ") + Name(version);
		}
		return names;
	}

	// What is wrong and what the player needs, in a sentence or three. a_english: the English (the log's), else the
	// player's language. Empty for none.
	[[nodiscard]] inline std::string Explain(const Facts& a_facts, Problem a_problem, bool a_english = false)
	{
		const auto key = Key(a_problem);
		if (key.empty()) {
			return {};
		}
		// An Address Library file is the running game's own. With the wrong game, what is needed is the tested one.
		const bool own = a_problem == Problem::kNoLibrary || a_problem == Problem::kLibraryOtherVersion || a_problem == Problem::kLibraryDamaged;
		const auto need = own && GameVersions::SupportOf(a_facts.game) != Support::kRefused ? a_facts.game : GAME;
		return Text::Expand(a_english ? Text::GetEnglish(key) : Text::Get(key),
			{ { "need", Name(a_problem == Problem::kOldF4SE ? F4SE_SAVE_FOLDER : need) },
				{ "have", a_problem == Problem::kLibraryOtherVersion ? OtherNames(a_facts) : Name(a_problem == Problem::kOldF4SE ? a_facts.f4se : a_facts.game) }, { "file", LibraryFile(need) } });
	}

	// The box the player reads: the problem, then where the log is. Empty for none.
	[[nodiscard]] inline std::string Message(const Facts& a_facts, Problem a_problem, bool a_english = false)
	{
		const auto text = Explain(a_facts, a_problem, a_english);
		if (text.empty()) {
			return text;
		}
		return text + "\n\n" + (a_english ? Text::GetEnglish("startup.see_log") : Text::Get("startup.see_log"));
	}

	struct Line
	{
		bool        warn = false;
		std::string text;
	};

	// The log's first lines: the game, F4SE, the Address Library and Steam, whether or not anything is wrong, so a
	// player's log answers "which game, which files" without asking. No path is in a line (paths hold the user name).
	[[nodiscard]] inline std::vector<Line> Lines(const Facts& a_facts)
	{
		std::vector<Line> lines;
		const auto        problem = Check(a_facts);
		if (a_facts.game == GAME) {
			lines.push_back({ false, std::format("Startup: Fallout 4 {} (the version this mod is built for)", Name(a_facts.game)) });
		} else if (GameVersions::SupportOf(a_facts.game) == Support::kExperimental) {
			lines.push_back({ true, std::format("Startup: Fallout 4 {}: EXPERIMENTAL. This mod is built for and tested in {}; in this version it looks for what it needs and leaves out what it can't find", Name(a_facts.game), Name(GAME)) });
		} else if (GameVersions::SupportOf(a_facts.game) == Support::kLookedAt) {
			lines.push_back({ true, std::format("Startup: Fallout 4 {}: this mod is built for {} and can't run in this version yet; it only compares the game's code with what it needs and writes that here", Name(a_facts.game), Name(GAME)) });
		} else {
			lines.push_back({ true, std::format("Startup: Fallout 4 {}{}; this mod is built for {} only", Name(a_facts.game), a_facts.game < FIRST_NEXT_GEN ? " (old-gen)" : "", Name(GAME)) });
		}
		lines.push_back({ false, std::format("Startup: F4SE {}", Name(a_facts.f4se)) });

		const auto file = LibraryFile(a_facts.game);
		const auto others = OtherNames(a_facts);
		std::string library;
		bool        warn = false;
		if (!a_facts.libraryLooked) {
			library = std::format("Startup: Address Library: could not look for {} (the plugin's folder could not be read)", file);
			warn = true;
		} else if (!a_facts.libraryFound) {
			library = std::format("Startup: Address Library: no {} in Data/F4SE/Plugins", file);
			warn = true;
		} else if (a_facts.libraryWhole == false) {
			library = std::format("Startup: Address Library: {} is there but cut off or empty", file);
			warn = true;
		} else {
			library = std::format("Startup: Address Library: {} found", file);
		}
		if (!others.empty()) {
			library += std::format(" (files for other game versions there: {})", others);
		}
		lines.push_back({ warn, std::move(library) });

		if (!a_facts.steamLibrary) {
			lines.push_back({ true, "Startup: Steam: the game has no steam_api64.dll (not the Steam version of Fallout 4?); multiplayer goes through Steam" });
		} else {
			// Not whether Steam runs: at the load its library says no even while it does. Session::Initialize warns once the game has started it.
			lines.push_back({ false, "Startup: Steam: the game's steam_api64.dll is loaded" });
		}

		if (problem != Problem::kNone) {
			lines.push_back({ true, "Startup: F4Multiplayer is off for this launch: " + Explain(a_facts, problem, true) });
		}
		if (a_facts.game == OLD_GAME) {
			lines.push_back({ false, "Startup: a small first part of the mod can be tried on this game, experimental and unsupported. docs/OLDGEN.md in the mod's repository says how (bExperimentalOldGame)" });
		}
		return lines;
	}
}
