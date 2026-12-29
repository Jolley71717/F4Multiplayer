#pragma once

#include "Name.h"
#include "Protocol.h"
#include "TokenBucket.h"

#include <cstddef>
#include <string>
#include <string_view>

// A line of the session's text chat. The game that sends it, the server and each game that shows it clean it by the same
// rules, and none of them trusts that another did. Nobody writes the text to a log.
namespace ChatRules
{
	// Characters a line may have, and so its bytes on the wire (Protocol::MAX_CHAT_LENGTH).
	inline constexpr std::size_t MAX_CHARACTERS = 200;
	static_assert(Protocol::MAX_CHAT_LENGTH == MAX_CHARACTERS * 4, "every line of MAX_CHARACTERS fits the wire, and no longer one does");

	// What one player may send: this many lines at once, then one every two seconds.
	inline constexpr double LINES_AT_ONCE = 5;
	inline constexpr double LINES_PER_SECOND = 0.5;
	[[nodiscard]] constexpr TokenBucket Budget() { return { LINES_AT_ONCE, LINES_PER_SECOND }; }

	// Shown as a gap of some width. Trimmed at both ends, so that no line looks empty.
	[[nodiscard]] constexpr bool Blank(char32_t a_point)
	{
		return a_point == U' ' || a_point == 0xA0 || a_point == 0x1680 || (a_point >= 0x2000 && a_point <= 0x200A) || a_point == 0x202F || a_point == 0x205F ||
		       a_point == 0x2800 || a_point == 0x3000 || a_point == 0x115F || a_point == 0x1160 || a_point == 0x3164 || a_point == 0xFFA0;
	}

	// What ends a line or jumps ahead in one: a space takes its place, so that pasted words stay apart.
	[[nodiscard]] constexpr bool Break(char32_t a_point)
	{
		return (a_point >= 0x09 && a_point <= 0x0D) || a_point == 0x85 || a_point == 0x2028 || a_point == 0x2029;
	}

	// Whether a character may stand in a line: what a name may hold (Name::Allowed: no control character, no markup, none of
	// the marks that reorder or hide text), and none of the rarer marks of that kind either.
	[[nodiscard]] constexpr bool Allowed(char32_t a_point)
	{
		const bool unseen = a_point == 0xAD || a_point == 0x34F || a_point == 0x61C || (a_point >= 0x17B4 && a_point <= 0x17B5) || (a_point >= 0x180B && a_point <= 0x180F) ||
		                    (a_point >= 0x1D173 && a_point <= 0x1D17A) || (a_point >= 0xE0000 && a_point <= 0xE0FFF);
		return Name::Allowed(a_point) && !unseen;
	}

	// a_text as it may be sent and shown: valid UTF-8 (other bytes are dropped), its allowed characters alone, no gap at
	// either end, at most MAX_CHARACTERS of them and never part of one. "" when nothing is left: nothing to send or to show.
	// A line cleaned already comes back as it is.
	[[nodiscard]] inline std::string Cleaned(std::string_view a_text)
	{
		std::string out;
		std::size_t end = 0;  // after the last character that is no gap
		std::size_t kept = 0;
		for (std::size_t at = 0; at < a_text.size() && kept < MAX_CHARACTERS;) {
			const auto character = Name::Decode(a_text, at);
			if (!character) {
				++at;
				continue;
			}
			const auto bytes = a_text.substr(at, character->length);
			at += character->length;
			const bool gap = Break(character->point);
			if ((!gap && !Allowed(character->point)) || (out.empty() && (gap || Blank(character->point))) || (gap && out.ends_with(' '))) {
				continue;
			}
			out.append(gap ? " " : bytes);
			++kept;
			if (!gap && !Blank(character->point)) {
				end = out.size();
			}
		}
		out.resize(end);
		return out;
	}
}
