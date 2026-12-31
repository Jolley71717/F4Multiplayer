#include "Test.h"

#include "Selection.h"

#include <algorithm>
#include <string>
#include <vector>

namespace
{
	const std::vector<std::string> NAMES{ "radio: a", "quest classifier: a", "radio: b", "downed: a", "quest classifier: b", "downed: b", "radio: c" };

	std::vector<std::string> Taken(const std::vector<std::string>& a_args)
	{
		Test::Selection which;
		REQUIRE(which.Read(a_args).empty());
		std::vector<std::string> out;
		for (const auto& name : NAMES) {
			if (which.Takes(name)) {
				out.push_back(name);
			}
		}
		return out;
	}
}

TEST("test selection: a run's parts take every test once, whatever is left out of them runs on its own")
{
	auto all = Taken({ "quest classifier" });
	CHECK(all.size() == 2);
	for (const auto part : { "1/3", "2/3", "3/3" }) {
		const auto some = Taken({ "--not", "quest classifier", "--part", part });
		CHECK(!some.empty());
		all.insert(all.end(), some.begin(), some.end());
	}
	auto names = NAMES;
	std::ranges::sort(all);
	std::ranges::sort(names);
	CHECK(all == names);
}

TEST("test selection: no arguments take every test, a text those whose name holds it")
{
	CHECK(Taken({}) == NAMES);
	CHECK((Taken({ "downed" }) == std::vector<std::string>{ "downed: a", "downed: b" }));
	CHECK((Taken({ "radio", "--not", ": b", "--part", "2/2" }) == std::vector<std::string>{ "radio: c" }));
}

TEST("test selection: arguments with no sense in them are refused, so no run passes with tests left out by a slip")
{
	const std::vector<std::vector<std::string>> wrong{ { "--part" }, { "--not" }, { "--not", "" }, { "--part", "0/3" }, { "--part", "4/3" }, { "--part", "1/0" }, { "--part", "1" },
		{ "--part", "1/3x" }, { "--part", "-1/3" }, { "--parts", "1/3" }, { "a", "b" } };
	for (const auto& args : wrong) {
		CHECK(!Test::Selection{}.Read(args).empty());
	}
}
