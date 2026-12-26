#pragma once

#include <format>
#include <optional>
#include <string>
#include <string_view>

#include "VersionCheck.h"

// Players of one session have one version of Fallout 4. The load order doesn't tell versions apart (it holds plugin names
// only), and nobody has seen two versions play together: the plugin sends positions in the engine's own lists (an
// inventory's stacks, a reference's extra data) as well as form IDs, and those lists are the version's. So a joiner with
// another version than the session's is refused, with a text that says so.
namespace GameCheck
{
	// What a hello that names no version has (Protocol::Hello::gameVersion): the version the mod is built for, which was the
	// only one that could join before the experimental ones.
	inline constexpr std::string_view TESTED = "1.11.240";

	// The game version a hello says, "1.11.191" as a person reads it, or none when what it says isn't one.
	[[nodiscard]] inline std::optional<std::string> Said(std::string_view a_hello)
	{
		const auto version = VersionCheck::Parse(a_hello.empty() ? TESTED : a_hello);
		return version ? std::optional{ VersionCheck::Format(*version) } : std::nullopt;
	}

	// The server's refusal, in English on the wire (at most Protocol::MAX_REASON_LENGTH), which a game reads back
	// (ReadRefusal) to show it in the player's language. An older joiner shows it as it came.
	inline constexpr std::string_view REFUSAL_START = "This session plays Fallout 4 ";
	inline constexpr std::string_view REFUSAL_MIDDLE = " and you have ";
	inline constexpr std::string_view REFUSAL_END = ". Everyone needs the same version of the game.";

	[[nodiscard]] inline std::string Refusal(std::string_view a_session, std::string_view a_you)
	{
		return std::format("{}{}{}{}{}", REFUSAL_START, a_session, REFUSAL_MIDDLE, a_you, REFUSAL_END);
	}

	struct Refused
	{
		std::string session;
		std::string you;
	};

	// A refusal Refusal wrote, read back; none for any other text.
	[[nodiscard]] inline std::optional<Refused> ReadRefusal(std::string_view a_reason)
	{
		if (!a_reason.starts_with(REFUSAL_START) || !a_reason.ends_with(REFUSAL_END) || a_reason.size() < REFUSAL_START.size() + REFUSAL_END.size()) {
			return std::nullopt;
		}
		const auto rest = a_reason.substr(REFUSAL_START.size(), a_reason.size() - REFUSAL_START.size() - REFUSAL_END.size());
		const auto middle = rest.find(REFUSAL_MIDDLE);
		if (middle == std::string_view::npos) {
			return std::nullopt;
		}
		const auto session = VersionCheck::Parse(rest.substr(0, middle));
		const auto you = VersionCheck::Parse(rest.substr(middle + REFUSAL_MIDDLE.size()));
		if (!session || !you) {
			return std::nullopt;
		}
		return Refused{ VersionCheck::Format(*session), VersionCheck::Format(*you) };
	}
}
