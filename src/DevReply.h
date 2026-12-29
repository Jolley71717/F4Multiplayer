#pragma once

#include <algorithm>
#include <string>
#include <string_view>

// A dev channel's reply as it goes out: one line, always. A client reads one line for each command, so a second line would be
// taken as the answer to its next one, and every answer after it as the one before. No game dependency, so the tests include it.
namespace DevReply
{
	[[nodiscard]] inline std::string Line(std::string_view a_reply)
	{
		std::string line{ a_reply };
		std::ranges::replace_if(line, [](char c) { return c == '\n' || c == '\r'; }, ' ');
		return line + "\n";
	}
}
