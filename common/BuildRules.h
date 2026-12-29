#pragma once

#include "Protocol.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

// Who may build at the host's settlements (Protocol::BuildRule, the host's sWhoBuilds): its names in the ini, and what a
// game takes its own player's right to be before the server says (kBuildRight). Kept free of the game so it can be tested.
namespace BuildRules
{
	[[nodiscard]] inline std::optional<Protocol::BuildRule> Parse(std::string_view a_text)
	{
		std::string lower{ a_text };
		std::ranges::transform(lower, lower.begin(), [](unsigned char a_c) { return static_cast<char>(std::tolower(a_c)); });
		if (lower == "everyone") {
			return Protocol::BuildRule::kEveryone;
		}
		if (lower == "chosen") {
			return Protocol::BuildRule::kChosen;
		}
		if (lower == "host") {
			return Protocol::BuildRule::kHostOnly;
		}
		return std::nullopt;
	}

	[[nodiscard]] constexpr std::string_view Name(Protocol::BuildRule a_rule)
	{
		switch (a_rule) {
		case Protocol::BuildRule::kEveryone:
			return "everyone";
		case Protocol::BuildRule::kChosen:
			return "chosen";
		case Protocol::BuildRule::kHostOnly:
			return "host";
		}
		return "?";
	}

	// Our player's right as the welcome comes, before the server's own word (kBuildRight, right after it): theirs with the rule
	// at everyone and in the host's own game; otherwise not until told, so nobody slips in between.
	[[nodiscard]] constexpr bool AtWelcome(Protocol::BuildRule a_rule, std::uint32_t a_hostId, std::uint32_t a_ourId)
	{
		return a_rule == Protocol::BuildRule::kEveryone || (a_hostId != 0 && a_hostId == a_ourId);
	}
}
