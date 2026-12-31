#pragma once

#include "Protocol.h"
#include "game/StorageView.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// The menu's page of who may use a container (UiPages::ShowStorageAccess): for the one our player opened last, and only while it is
// theirs to say. Kept free of the game so it can be tested (tests/StorageAccessPageTests.cpp).
namespace StorageAccessPage
{
	// The container as the page shows it. Its rule and who is chosen are the session's word, never what was last pressed.
	struct Page
	{
		std::uint32_t              container = 0;
		std::string                name;
		Protocol::AccessRule       rule = Protocol::AccessRule::kEveryone;
		std::vector<std::uint32_t> chosen;

		[[nodiscard]] bool Chosen(std::uint32_t a_player) const { return std::ranges::contains(chosen, a_player); }

		bool operator==(const Page&) const = default;
	};

	struct Facts
	{
		std::uint32_t                       container = 0;  // the one opened last; 0: none since the last load
		std::string                         name;
		bool                                shared = false;  // in a session, with shared storage on: without it a rule does nothing
		bool                                hosting = false;
		bool                                workbench = false;  // a settlement's: who may build there is what says who uses it
		StorageView::Keeper                 keeper = StorageView::Keeper::kNone;
		const Protocol::StorageAccessRight* right = nullptr;  // what the session said of it; null: nothing, so it is everyone's
	};

	// None: no page. The server's word on whose it is; for a container it said nothing of, the host's, once their game keeps it.
	[[nodiscard]] inline std::optional<Page> Of(const Facts& a_facts)
	{
		const bool ours = a_facts.right ? a_facts.right->owner : a_facts.hosting && a_facts.keeper == StorageView::Keeper::kUs;
		if (a_facts.container == 0 || !a_facts.shared || a_facts.workbench || !ours) {
			return std::nullopt;
		}
		Page page{ .container = a_facts.container, .name = a_facts.name };
		if (a_facts.right) {
			page.rule = a_facts.right->rule;
			page.chosen = a_facts.right->chosen;
		}
		return page;
	}
}
