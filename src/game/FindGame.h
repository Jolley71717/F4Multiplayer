#pragma once

#include "Name.h"
#include "SessionListing.h"
#include "Text.h"
#include "VersionCheck.h"

#include <cstdint>
#include <format>
#include <string>
#include <string_view>

// The words of the menu's Find a game page, and the name a host types for the list. Free of the game, so it can be tested.
namespace FindGame
{
	// A game's row: "Night shift (2/4)". The name is a stranger's, cleaned as it was read (SessionListing::Read).
	[[nodiscard]] inline std::string Label(const SessionListing::Listing& a_listing)
	{
		return std::format("{} ({}/{})", a_listing.name, a_listing.players, a_listing.maxPlayers);
	}

	[[nodiscard]] constexpr const char* StoryKey(SessionListing::Story a_story)
	{
		switch (a_story) {
		case SessionListing::Story::kEarly:
			return "menu.story_early";
		case SessionListing::Story::kMiddle:
			return "menu.story_middle";
		case SessionListing::Story::kLate:
			return "menu.story_late";
		case SessionListing::Story::kFinished:
			return "menu.story_finished";
		case SessionListing::Story::kStart:
			break;
		}
		return "menu.story_start";
	}

	// Why a game can't be joined; "" when it can.
	[[nodiscard]] constexpr std::string_view WhyNotKey(SessionListing::Standing a_standing)
	{
		switch (a_standing) {
		case SessionListing::Standing::kFull:
			return "menu.find_full";
		case SessionListing::Standing::kHostOlder:
			return "menu.find_older";
		case SessionListing::Standing::kHostNewer:
			return "menu.find_newer";
		case SessionListing::Standing::kJoins:
			break;
		}
		return {};
	}

	// What stands beside a game's row, a line each: why it can't be joined first.
	[[nodiscard]] inline std::string Details(const SessionListing::Found& a_game)
	{
		const auto& listing = a_game.listing;
		std::string out;
		if (const auto why = WhyNotKey(a_game.standing); !why.empty()) {
			out += Text::Get(why) + "\n";
		}
		out += Text::Get(StoryKey(listing.story)) + "\n" + Text::Format("menu.find_version", { { "version", VersionCheck::Format(listing.version) } });
		if (listing.mods) {
			out += "\n" + Text::Get("menu.find_mods");
		}
		if (listing.password) {
			out += "\n" + Text::Get("menu.find_password");
		}
		return out;
	}

	// --- The name a host types for the list, as UTF-8 ---

	// True if a_character (what a key types, one UTF-16 unit) was added: one a shown name may hold, and room for it. Half of a
	// character past U+FFFF is none, and no space comes first.
	inline bool AddTyped(std::string& a_typed, std::uint32_t a_character)
	{
		if (a_character == 0 || a_character > 0xFFFF || (a_character >= 0xD800 && a_character <= 0xDFFF) || !Name::Allowed(static_cast<char32_t>(a_character)) ||
			(a_typed.empty() && a_character == ' ') || Name::Characters(a_typed) >= SessionListing::MAX_NAME) {
			return false;
		}
		if (a_character < 0x80) {
			a_typed.push_back(static_cast<char>(a_character));
		} else if (a_character < 0x800) {
			a_typed.push_back(static_cast<char>(0xC0 | (a_character >> 6)));
			a_typed.push_back(static_cast<char>(0x80 | (a_character & 0x3F)));
		} else {
			a_typed.push_back(static_cast<char>(0xE0 | (a_character >> 12)));
			a_typed.push_back(static_cast<char>(0x80 | ((a_character >> 6) & 0x3F)));
			a_typed.push_back(static_cast<char>(0x80 | (a_character & 0x3F)));
		}
		return true;
	}

	// Takes the last character off, all of its bytes. False when there is none.
	inline bool Backspace(std::string& a_typed)
	{
		if (a_typed.empty()) {
			return false;
		}
		while (a_typed.size() > 1 && (static_cast<unsigned char>(a_typed.back()) & 0xC0) == 0x80) {
			a_typed.pop_back();
		}
		a_typed.pop_back();
		return true;
	}

	// What a paste puts in the box: the first line, as a name may be shown.
	[[nodiscard]] inline std::string FromClipboard(std::string_view a_text)
	{
		return Name::Sanitize(a_text.substr(0, a_text.find_first_of("\r\n")), SessionListing::MAX_NAME);
	}
}
