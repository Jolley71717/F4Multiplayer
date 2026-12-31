#pragma once

#include <charconv>
#include <string>
#include <string_view>
#include <vector>

// Which tests a run of F4MPTests takes, from its arguments (tests/Main.cpp). Parts of one run can go side by side
// (tools/tests.sh): together they take every test once.
namespace Test
{
	class Selection
	{
	public:
		static constexpr const char* USAGE =
			"usage: F4MPTests [text] [--not text] [--part K/N]\n"
			"  text       only tests whose name holds it\n"
			"  --not text no test whose name holds it\n"
			"  --part K/N of those, the Kth of N parts (every Nth test)";

		// Takes the arguments after the program's name. What is wrong with them; empty: nothing.
		[[nodiscard]] std::string Read(const std::vector<std::string>& a_args)
		{
			for (std::size_t i = 0; i < a_args.size(); ++i) {
				const auto& arg = a_args[i];
				if (arg == "--not" || arg == "--part") {
					if (++i == a_args.size() || a_args[i].empty()) {
						return arg + " needs a value";
					}
					if (arg == "--not") {
						without = a_args[i];
					} else if (!ReadPart(a_args[i])) {
						return "--part wants K/N, K from 1 to N, not '" + a_args[i] + "'";
					}
				} else if (arg.starts_with("--")) {
					return "no such option: " + arg;
				} else if (!with.empty()) {
					return "one text only: '" + with + "' and '" + arg + "'";
				} else {
					with = arg;
				}
			}
			return {};
		}

		// Asked once of every test, in their order.
		[[nodiscard]] bool Takes(std::string_view a_name)
		{
			if (a_name.find(with) == std::string_view::npos || (!without.empty() && a_name.find(without) != std::string_view::npos)) {
				return false;
			}
			return seen++ % parts == part - 1;
		}

	private:
		bool ReadPart(std::string_view a_text)
		{
			const auto slash = a_text.find('/');
			if (slash == std::string_view::npos) {
				return false;
			}
			return Number(a_text.substr(0, slash), part) && Number(a_text.substr(slash + 1), parts) && part <= parts;
		}

		static bool Number(std::string_view a_text, unsigned& a_out)
		{
			const auto end = a_text.data() + a_text.size();
			const auto read = std::from_chars(a_text.data(), end, a_out);
			return read.ec == std::errc{} && read.ptr == end && a_out > 0;
		}

		std::string with;     // empty: every name
		std::string without;  // empty: none left out
		unsigned    part = 1;
		unsigned    parts = 1;
		unsigned    seen = 0;
	};
}
