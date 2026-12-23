#pragma once

#include "Name.h"
#include "Protocol.h"
#include "VersionCheck.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// A game its host lists for anyone to find: what it says of itself, as short texts under short keys (a Steam lobby's data),
// and the list a player who looks for a game sees. Whatever is read here was written by a stranger, who may have written
// anything: a listing with one odd value is dropped whole, and never the list with it.
//
// A listing says nothing of who hosts: no Steam name or ID, no character's name, no address and no save's name. The
// session's name is what the host typed for the list, or DEFAULT_NAME. Free of Steam and of the game, so the tests run all
// of it.
namespace SessionListing
{
	inline constexpr std::size_t   MAX_NAME = Name::MAX_CHARACTERS;            // characters, as a player's name
	inline constexpr std::size_t   MAX_NAME_BYTES = Protocol::MAX_NAME_LENGTH;  // four for each of them
	inline constexpr std::uint32_t MAX_PLAYERS = 32;                           // the most a listing may say
	inline constexpr std::string_view DEFAULT_NAME = "Fallout 4 session";      // the host typed none

	// How far the host's main story is, in steps a stranger learns nothing more from.
	enum class Story : std::uint8_t
	{
		kStart = 0,
		kEarly = 1,
		kMiddle = 2,
		kLate = 3,
		kFinished = 4,
	};
	inline constexpr std::uint32_t LAST_STORY = 4;

	struct Listing
	{
		std::string             name{ DEFAULT_NAME };
		std::uint32_t           players = 1;  // the host counts
		std::uint32_t           maxPlayers = 4;
		VersionCheck::Version   version{};
		std::uint32_t           protocol = Protocol::HELLO_NUMBER;
		Story                   story = Story::kStart;
		bool                    mods = false;      // other mods than the game's own files are in use
		bool                    password = false;  // one is asked for

		bool operator==(const Listing&) const = default;
	};

	// The keys. KEY_FORMAT says that a listing is there and how it is written; one of another format is not read.
	inline constexpr std::string_view KEY_FORMAT = "f4mp";
	inline constexpr std::string_view KEY_NAME = "name";
	inline constexpr std::string_view KEY_PLAYERS = "players";
	inline constexpr std::string_view KEY_MAX = "max";
	inline constexpr std::string_view KEY_VERSION = "version";
	inline constexpr std::string_view KEY_PROTOCOL = "protocol";
	inline constexpr std::string_view KEY_STORY = "story";
	inline constexpr std::string_view KEY_MODS = "mods";
	inline constexpr std::string_view KEY_PASSWORD = "password";
	inline constexpr std::string_view FORMAT = "1";

	// What stands under KEY_FORMAT: FORMAT, or for a test listing (the dev channel's) one of its own made with a_testWord, so
	// that only a search with the same word finds it and an ordinary one never does. None for a word that isn't 1 to 32
	// letters and digits.
	inline constexpr std::size_t MAX_TEST_WORD = 32;
	[[nodiscard]] inline std::optional<std::string> FormatOf(std::string_view a_testWord)
	{
		if (a_testWord.empty()) {
			return std::string{ FORMAT };
		}
		const auto plain = [](char a_c) { return (a_c >= '0' && a_c <= '9') || (a_c >= 'a' && a_c <= 'z') || (a_c >= 'A' && a_c <= 'Z'); };
		if (a_testWord.size() > MAX_TEST_WORD || !std::ranges::all_of(a_testWord, plain)) {
			return std::nullopt;
		}
		return "test-" + std::string{ a_testWord };
	}

	// The session's name as it is listed: what the host typed with what can't be shown left out, or DEFAULT_NAME.
	[[nodiscard]] inline std::string ListedName(std::string_view a_typed)
	{
		auto name = Name::Sanitize(a_typed, MAX_NAME);
		return name.empty() ? std::string{ DEFAULT_NAME } : name;
	}

	// The texts of a listing, each within its limits whatever a_listing holds.
	[[nodiscard]] inline std::vector<std::pair<std::string, std::string>> Write(const Listing& a_listing, std::string_view a_format = FORMAT)
	{
		const auto most = std::clamp<std::uint32_t>(a_listing.maxPlayers, 1, MAX_PLAYERS);
		const auto flag = [](bool a_on) { return std::string{ a_on ? "1" : "0" }; };
		return {
			{ std::string{ KEY_FORMAT }, std::string{ a_format } },
			{ std::string{ KEY_NAME }, ListedName(a_listing.name) },
			{ std::string{ KEY_PLAYERS }, std::to_string(std::clamp<std::uint32_t>(a_listing.players, 1, most)) },
			{ std::string{ KEY_MAX }, std::to_string(most) },
			{ std::string{ KEY_VERSION }, VersionCheck::Format(a_listing.version) },
			{ std::string{ KEY_PROTOCOL }, std::to_string(a_listing.protocol) },
			{ std::string{ KEY_STORY }, std::to_string((std::min)(static_cast<std::uint32_t>(a_listing.story), LAST_STORY)) },
			{ std::string{ KEY_MODS }, flag(a_listing.mods) },
			{ std::string{ KEY_PASSWORD }, flag(a_listing.password) },
		};
	}

	// A number as Write writes it: digits only, no sign, no space, no leading zero, from a_least to a_most.
	[[nodiscard]] inline std::optional<std::uint32_t> Number(std::string_view a_text, std::uint32_t a_least, std::uint32_t a_most)
	{
		if (a_text.empty() || (a_text.size() > 1 && a_text.front() == '0') || !std::ranges::all_of(a_text, [](char a_c) { return a_c >= '0' && a_c <= '9'; })) {
			return std::nullopt;
		}
		std::uint32_t value = 0;
		const auto [end, error] = std::from_chars(a_text.data(), a_text.data() + a_text.size(), value);
		if (error != std::errc{} || end != a_text.data() + a_text.size() || value < a_least || value > a_most) {
			return std::nullopt;
		}
		return value;
	}

	// The listing a_get's texts make (a_get(key): the text under a key, "" when there is none), or none when any of them is
	// not one Write could have written.
	template <class Get>
	[[nodiscard]] std::optional<Listing> Read(Get&& a_get, std::string_view a_format = FORMAT)
	{
		const auto text = [&](std::string_view a_key) { return std::string{ a_get(a_key) }; };
		if (text(KEY_FORMAT) != a_format) {
			return std::nullopt;
		}
		Listing out;
		out.name = text(KEY_NAME);
		// A name that would be shown as anything but what it is (markup, hidden or reordering characters, too long) is no
		// name of ours.
		if (out.name.empty() || out.name.size() > MAX_NAME_BYTES || Name::Sanitize(out.name, MAX_NAME) != out.name) {
			return std::nullopt;
		}
		const auto most = Number(text(KEY_MAX), 1, MAX_PLAYERS);
		const auto players = most ? Number(text(KEY_PLAYERS), 1, *most) : std::nullopt;
		const auto protocol = Number(text(KEY_PROTOCOL), 1, 0xFFFF);
		const auto story = Number(text(KEY_STORY), 0, LAST_STORY);
		const auto mods = Number(text(KEY_MODS), 0, 1);
		const auto password = Number(text(KEY_PASSWORD), 0, 1);
		const auto versionText = text(KEY_VERSION);
		const auto version = versionText.size() <= VersionCheck::MAX_LENGTH ? VersionCheck::Parse(versionText) : std::nullopt;
		if (!players || !protocol || !story || !mods || !password || !version || VersionCheck::Format(*version) != versionText) {
			return std::nullopt;
		}
		out.players = *players;
		out.maxPlayers = *most;
		out.version = *version;
		out.protocol = *protocol;
		out.story = static_cast<Story>(*story);
		out.mods = *mods != 0;
		out.password = *password != 0;
		return out;
	}

	// Whether a player may ask to join a listed game, and if not, why.
	enum class Standing : std::uint8_t
	{
		kJoins = 0,
		kFull,
		kHostOlder,  // the host has an older version of the mod: the host updates
		kHostNewer,  // the host has a newer one: the player updates
	};

	[[nodiscard]] inline Standing Judge(const Listing& a_listing, const VersionCheck::Version& a_ours, std::uint32_t a_protocol = Protocol::HELLO_NUMBER)
	{
		if (!VersionCheck::SameMinor(a_listing.version, a_ours)) {
			return a_listing.version < a_ours ? Standing::kHostOlder : Standing::kHostNewer;
		}
		if (a_listing.protocol != a_protocol) {
			return a_listing.protocol < a_protocol ? Standing::kHostOlder : Standing::kHostNewer;
		}
		return a_listing.players >= a_listing.maxPlayers ? Standing::kFull : Standing::kJoins;
	}

	// One game of the list: which one (the lobby, a number only the search understands), what it says and where it stands.
	struct Found
	{
		std::uint64_t id = 0;
		Listing       listing;
		Standing      standing = Standing::kJoins;

		bool operator==(const Found&) const = default;
	};
	inline constexpr std::size_t MAX_FOUND = 50;

	// The list as a player sees it: each game once, those that can be joined first, then the full ones, then those of another
	// version; among equals the ones with more players first, then by name, then by number, so that the same games always
	// stand in the same order. At most MAX_FOUND.
	[[nodiscard]] inline std::vector<Found> Ordered(std::span<const std::pair<std::uint64_t, Listing>> a_games, const VersionCheck::Version& a_ours)
	{
		std::vector<Found>      out;
		std::set<std::uint64_t> seen;
		for (const auto& [id, listing] : a_games) {
			if (id != 0 && seen.insert(id).second) {
				out.push_back({ id, listing, Judge(listing, a_ours) });
			}
		}
		const auto rank = [](Standing a_standing) { return a_standing == Standing::kJoins ? 0 : a_standing == Standing::kFull ? 1 : 2; };
		std::ranges::sort(out, [&](const Found& a_one, const Found& a_other) {
			if (const auto one = rank(a_one.standing), other = rank(a_other.standing); one != other) {
				return one < other;
			}
			if (a_one.listing.players != a_other.listing.players) {
				return a_one.listing.players > a_other.listing.players;
			}
			if (a_one.listing.name != a_other.listing.name) {
				return a_one.listing.name < a_other.listing.name;
			}
			return a_one.id < a_other.id;
		});
		if (out.size() > MAX_FOUND) {
			out.resize(MAX_FOUND);
		}
		return out;
	}

	// How often a player's game may search: once every EVERY, and at most BURST times within WINDOW.
	class SearchPace
	{
	public:
		using Clock = std::chrono::steady_clock;
		static constexpr std::chrono::seconds EVERY{ 5 };
		static constexpr std::size_t          BURST = 10;
		static constexpr std::chrono::minutes WINDOW{ 5 };

		// Counts a search; false = not yet (Wait says how long).
		[[nodiscard]] bool Take(Clock::time_point a_now)
		{
			if (Wait(a_now) > Clock::duration::zero()) {
				return false;
			}
			while (!taken.empty() && a_now - taken.front() >= WINDOW) {
				taken.pop_front();
			}
			taken.push_back(a_now);
			return true;
		}

		// How long until the next search may go; zero when it may now.
		[[nodiscard]] Clock::duration Wait(Clock::time_point a_now) const
		{
			auto wait = Clock::duration::zero();
			if (!taken.empty()) {
				wait = (std::max)(wait, taken.back() + EVERY - a_now);
			}
			if (taken.size() >= BURST) {
				wait = (std::max)(wait, taken[taken.size() - BURST] + WINDOW - a_now);
			}
			return wait;
		}

	private:
		std::deque<Clock::time_point> taken;
	};
}
