#pragma once

#include "Protocol.h"

#include <charconv>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>

// The dev channel's words for who may use a container of shared storage (`storage rule`, Storage::Command), as the
// menu's page says it (StorageAccessPage.h).
// Kept free of the game so it can be tested (tests/StorageDevTests.cpp).
namespace StorageDev
{
	// everyone | owner | chosen, then after chosen +<player id> and -<player id>. None: anything else, or two words about one player.
	[[nodiscard]] inline std::optional<Protocol::SetStorageAccess> ReadRule(std::uint32_t a_container, std::span<const std::string_view> a_words)
	{
		if (a_words.empty()) {
			return std::nullopt;
		}
		Protocol::SetStorageAccess out{ .container = a_container, .rule = Protocol::AccessRule::kEveryone, .changes = {} };
		if (a_words[0] == "chosen") {
			out.rule = Protocol::AccessRule::kChosen;
		} else if (a_words[0] == "owner") {
			out.rule = Protocol::AccessRule::kOwnerOnly;
		} else if (a_words[0] != "everyone") {
			return std::nullopt;
		}
		for (const auto word : a_words.subspan(1)) {
			std::uint32_t id = 0;
			const auto    digits = word.substr(word.empty() ? 0 : 1);
			const auto    read = std::from_chars(digits.data(), digits.data() + digits.size(), id);
			if (out.rule != Protocol::AccessRule::kChosen || (word[0] != '+' && word[0] != '-') || digits.empty() || read.ec != std::errc{} || read.ptr != digits.data() + digits.size() || id == 0 ||
				out.changes.size() == Protocol::SetStorageAccess::MAX_CHANGES) {
				return std::nullopt;
			}
			for (const auto& change : out.changes) {
				if (change.playerId == id) {
					return std::nullopt;
				}
			}
			out.changes.push_back({ .playerId = id, .chosen = word[0] == '+' });
		}
		return out;
	}

	// What the session says of our player's use of it; null: nothing, so it is everyone's.
	[[nodiscard]] inline std::string Describe(const Protocol::StorageAccessRight* a_right)
	{
		if (!a_right) {
			return "access=everyone";
		}
		std::string out = a_right->mayUse ? "access=ours" : "access=shut";
		if (a_right->owner) {
			out += a_right->rule == Protocol::AccessRule::kOwnerOnly ? " owner rule=owner" : a_right->rule == Protocol::AccessRule::kChosen ? " owner rule=chosen" : " owner rule=everyone";
			for (const auto id : a_right->chosen) {
				out += " +" + std::to_string(id);
			}
		}
		return out;
	}
}
