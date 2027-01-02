#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <format>
#include <string>
#include <string_view>
#include <utility>

// The line typed in the chat's box and the lines above it (docs/DESIGN.md, "Text chat"). UTF-8. Free of the game, so it is tested.
// What may be sent is ChatRules' to say (common/ChatRules.h), here and on the server alike.
namespace UiChatEntry
{
	inline constexpr std::size_t MAX_CHARACTERS = 200;
	inline constexpr std::size_t BOX_SHOWS = 44;    // characters of the box: the end of a longer line
	inline constexpr std::size_t LINES_KEPT = 50;
	inline constexpr std::size_t PAGE_ROOM = 520;   // characters of the lines above the box, so that the box stays on the screen
	inline constexpr std::size_t PAGE_LINES = 10;

	[[nodiscard]] inline std::size_t Characters(std::string_view a_text)
	{
		std::size_t count = 0;
		for (const char c : a_text) {
			count += (static_cast<unsigned char>(c) & 0xC0) != 0x80;
		}
		return count;
	}

	// One key's character, as the player's own layout types it (UiPanel gives one UTF-16 unit). True if it was added.
	inline bool Add(std::string& a_typed, std::uint32_t a_character)
	{
		const bool control = a_character < 0x20 || (a_character >= 0x7F && a_character < 0xA0);
		const bool surrogate = a_character >= 0xD800 && a_character < 0xE000;
		if (control || surrogate || a_character > 0xFFFF || a_character == '<' || a_character == '>' || Characters(a_typed) >= MAX_CHARACTERS) {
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

	// The last character, whole. False: there was none.
	inline bool Back(std::string& a_typed)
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

	// The end of the line, for the box.
	[[nodiscard]] inline std::string Tail(std::string_view a_text, std::size_t a_room = BOX_SHOWS)
	{
		auto count = Characters(a_text);
		if (count <= a_room) {
			return std::string{ a_text };
		}
		std::size_t at = 0;
		for (count -= a_room - 3; at < a_text.size(); ++at) {
			if ((static_cast<unsigned char>(a_text[at]) & 0xC0) != 0x80 && count-- == 0) {
				break;
			}
		}
		return "..." + std::string{ a_text.substr(at) };
	}

	// The session's lines, the newest last.
	class Lines
	{
	public:
		void Add(std::string a_line)
		{
			lines.push_back(std::move(a_line));
			if (lines.size() > LINES_KEPT) {
				lines.pop_front();
			}
		}
		void                      Clear() { lines.clear(); }
		[[nodiscard]] std::size_t Size() const { return lines.size(); }

		// As many of the newest as the page has room for, at least one.
		[[nodiscard]] std::string Page() const
		{
			std::size_t first = lines.size();
			std::size_t room = PAGE_ROOM;
			while (first > 0 && lines.size() - first < PAGE_LINES) {
				const auto size = Characters(lines[first - 1]);
				if (size > room && first < lines.size()) {
					break;
				}
				room -= size < room ? size : room;
				--first;
			}
			std::string out;
			for (auto i = first; i < lines.size(); ++i) {
				out += (out.empty() ? "" : "\n") + lines[i];
			}
			return out;
		}

	private:
		std::deque<std::string> lines;
	};

	// 14:30, for a line that says when.
	[[nodiscard]] inline std::string ClockTime(std::uint32_t a_hour, std::uint32_t a_minute)
	{
		return std::format("{:02}:{:02}", a_hour, a_minute);
	}

	// Whether the key opens the box: with nobody here to read a line, only for what was written before they left.
	[[nodiscard]] inline bool Opens(bool a_alone, const Lines& a_lines)
	{
		return !a_alone || a_lines.Size() > 0;
	}
}
