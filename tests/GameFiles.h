#pragma once

// The installed game's own files, for the tests that measure the quest classifier on them where the game is (skipped
// without it), and the C# scans (tools/questscan.cs) that read them.

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace GameFiles
{
	inline std::optional<std::string> Env(const char* a_name)
	{
#ifdef _WIN32
		char*       value = nullptr;
		std::size_t size = 0;
		if (_dupenv_s(&value, &size, a_name) == 0 && value) {
			std::string text = value;
			std::free(value);
			return text.empty() ? std::nullopt : std::optional<std::string>{ text };
		}
		return std::nullopt;
#else
		const auto* value = std::getenv(a_name);
		return value && *value ? std::optional<std::string>{ value } : std::nullopt;
#endif
	}

	// The game's Data folder with the four masters and their scripts' archives (GearScan.MASTERS): F4MP_FO4_DATA's, else
	// questscan.ps1's default, else Steam's. None, with why: not Windows, or not there.
	inline std::optional<std::filesystem::path> Data(std::string& a_why)
	{
#ifndef _WIN32
		a_why = "not on Windows";
		return std::nullopt;
#else
		static constexpr std::string_view MASTERS[] = { "Fallout4.esm", "Fallout4 - Misc.ba2", "DLCCoast.esm", "DLCCoast - Main.ba2", "DLCRobot.esm",
			"DLCRobot - Main.ba2", "DLCNukaWorld.esm", "DLCNukaWorld - Main.ba2" };
		std::vector<std::filesystem::path> places;
		if (const auto set = Env("F4MP_FO4_DATA")) {
			places.emplace_back(*set);
		} else {
			places.emplace_back(R"(F:\SteamLibrary\steamapps\common\Fallout 4\Data)");
			places.emplace_back(R"(C:\Program Files (x86)\Steam\steamapps\common\Fallout 4\Data)");
		}
		std::string_view missing;
		for (const auto& place : places) {
			missing = {};
			for (const auto file : MASTERS) {
				std::error_code ec;
				if (!std::filesystem::exists(place / file, ec)) {
					missing = file;
					break;
				}
			}
			if (missing.empty()) {
				return place;
			}
		}
		a_why = std::format("no Fallout 4 with all four masters and their archives at {} ({} missing; set F4MP_FO4_DATA to its Data folder)", places.back().string(), missing);
		return std::nullopt;
#endif
	}

	// A path as a PowerShell literal
	inline std::string Quoted(const std::filesystem::path& a_path)
	{
		std::string text = "'";
		for (const char c : a_path.string()) {
			text += c == '\'' ? std::string{ "''" } : std::string{ c };
		}
		return text + "'";
	}

	// Runs a_script in PowerShell, its output into a_log; false if it failed.
	inline bool PowerShell(std::string_view a_script, const std::filesystem::path& a_log)
	{
		// -EncodedCommand: the script as UTF-16LE in base64, so nothing in it needs quoting for the command line
		std::string bytes;
		for (const char c : a_script) {
			bytes += c;
			bytes += '\0';
		}
		static constexpr char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
		std::string           encoded;
		for (std::size_t k = 0; k < bytes.size(); k += 3) {
			const std::uint32_t n = static_cast<std::uint8_t>(bytes[k]) << 16 | (k + 1 < bytes.size() ? static_cast<std::uint8_t>(bytes[k + 1]) << 8 : 0) |
			                        (k + 2 < bytes.size() ? static_cast<std::uint8_t>(bytes[k + 2]) : 0);
			encoded += B64[n >> 18 & 63];
			encoded += B64[n >> 12 & 63];
			encoded += k + 1 < bytes.size() ? B64[n >> 6 & 63] : '=';
			encoded += k + 2 < bytes.size() ? B64[n & 63] : '=';
		}
		const auto command = "powershell -NoProfile -NonInteractive -EncodedCommand " + encoded + " > \"" + a_log.string() + "\" 2>&1";
		return std::system(command.c_str()) == 0;
	}
}
