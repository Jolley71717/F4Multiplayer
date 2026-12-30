#pragma once

#include "Protocol.h"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

// Where the weapons and armor given through containers lie, kept on this PC for when our player plays alone. The session
// keeps them, no game's save does, so a chest full of them is empty without it: opened then, it says where they are. Only
// a note to tell the player by: nothing is ever made or taken from it. A file beside the settings, by our character's
// world and the session, so another character's chests say nothing. Kept free of the game so it can be tested.
namespace GiftNotes
{
	inline constexpr std::size_t      MAX_SESSIONS = 16;    // the latest played
	inline constexpr std::size_t      MAX_PLACES = 4096;    // containers of one session
	inline constexpr std::uintmax_t   MAX_FILE = 4u << 20;  // a larger file is none of ours
	inline constexpr std::string_view HEADER = "F4Multiplayer gifts 1";

	using Places = std::map<std::uint32_t, std::uint32_t>;  // a container's reference in our game -> the items lying in it

	// The places of what lies in the session: a plugin's containers, and those our player (a_localId) built. A friend's piece
	// stands in our world only while we play with them.
	template <class Lying>
	Places PlacesOf(const Lying& a_lying, std::uint32_t a_localId)
	{
		Places out;
		for (const auto& [id, drop] : a_lying) {
			if (drop.holder != 0 && (drop.holderBuilder == 0 || drop.holderBuilder == a_localId)) {
				++out[drop.holder];
			}
		}
		return out;
	}

	class Book
	{
	public:
		// What lies in a_session, as a_world's player has just heard. True: it wasn't what the book said.
		bool Note(std::uint64_t a_world, std::uint64_t a_session, Places a_places)
		{
			while (a_places.size() > MAX_PLACES) {
				a_places.erase(std::prev(a_places.end()));
			}
			const auto it = std::ranges::find_if(entries, [&](const Entry& a_entry) { return a_entry.world == a_world && a_entry.session == a_session; });
			if (it == entries.end() ? a_places.empty() : it == entries.begin() && it->places == a_places) {
				return false;
			}
			if (it != entries.end()) {
				entries.erase(it);
			}
			if (!a_places.empty()) {
				entries.insert(entries.begin(), Entry{ a_world, a_session, std::move(a_places) });
				if (entries.size() > MAX_SESSIONS) {
					entries.pop_back();
				}
			}
			return true;
		}

		// The items lying in a_ref in a_world's sessions.
		[[nodiscard]] std::uint32_t In(std::uint64_t a_world, std::uint32_t a_ref) const
		{
			std::uint32_t n = 0;
			for (const auto& entry : entries) {
				if (const auto it = entry.world == a_world ? entry.places.find(a_ref) : entry.places.end(); it != entry.places.end()) {
					n += it->second;
				}
			}
			return n;
		}

		[[nodiscard]] bool Empty() const { return entries.empty(); }

		[[nodiscard]] std::string Text() const
		{
			std::string out{ HEADER };
			out += '\n';
			for (const auto& entry : entries) {
				out += std::format("session {:016X} {:016X}\n", entry.world, entry.session);
				for (const auto& [ref, n] : entry.places) {
					out += std::format("{:08X} {}\n", ref, n);
				}
			}
			return out;
		}

		// Anything it can't read, cut off or edited, is left out.
		static Book Parse(const std::string& a_text)
		{
			Book               out;
			std::istringstream in{ a_text };
			std::string        line;
			if (!std::getline(in, line) || !line.starts_with(HEADER)) {
				return out;
			}
			bool open = false;
			while (std::getline(in, line)) {
				std::istringstream words{ line };
				if (line.starts_with("session ")) {
					Entry       entry;
					std::string word;
					open = static_cast<bool>(words >> word >> std::hex >> entry.world >> entry.session) && out.entries.size() < MAX_SESSIONS;
					if (open) {
						out.entries.push_back(std::move(entry));
					}
					continue;
				}
				std::uint32_t ref = 0;
				std::uint32_t n = 0;
				if (open && words >> std::hex >> ref >> std::dec >> n && ref != 0 && n != 0 && n <= Protocol::MAX_DROP_RECORD && out.entries.back().places.size() < MAX_PLACES) {
					out.entries.back().places[ref] = n;
				}
			}
			std::erase_if(out.entries, [](const Entry& a_entry) { return a_entry.places.empty(); });
			return out;
		}

	private:
		struct Entry
		{
			std::uint64_t world = 0;
			std::uint64_t session = 0;
			Places        places;
		};

		std::vector<Entry> entries;  // the latest heard of first
	};

	inline Book ReadFile(const std::filesystem::path& a_path)
	{
		std::error_code ec;
		const auto      size = std::filesystem::file_size(a_path, ec);
		if (ec || size > MAX_FILE) {
			return {};
		}
		std::ifstream      in{ a_path, std::ios::binary };
		std::ostringstream text;
		text << in.rdbuf();
		return Book::Parse(text.str());
	}

	// False when it could not be written. An empty book removes the file.
	inline bool WriteFile(const std::filesystem::path& a_path, const Book& a_book)
	{
		std::error_code ec;
		if (a_book.Empty()) {
			std::filesystem::remove(a_path, ec);
			return !std::filesystem::exists(a_path, ec);
		}
		auto temp = a_path;
		temp += ".tmp";
		{
			std::ofstream out{ temp, std::ios::binary | std::ios::trunc };
			out << a_book.Text();
			if (!out) {
				return false;
			}
		}
		std::filesystem::rename(temp, a_path, ec);
		if (ec) {
			std::filesystem::remove(temp, ec);
			return false;
		}
		return true;
	}
}
