#include "Test.h"

#include "game/PartGuard.h"

#include <stdexcept>
#include <string>
#include <vector>

using namespace std::chrono_literals;

namespace
{
	const auto GUARD_START = PartGuard::Clock::time_point{} + 1h;
}

TEST("part guard: a part that throws stops neither the part after it nor its own next frame")
{
	PartGuard::Watch         first, second;
	std::vector<std::string> ran;
	std::vector<std::string> said;
	const auto               say = [&](std::string_view a_what, std::uint32_t) { said.emplace_back(a_what); };
	for (int frame = 0; frame < 2; ++frame) {
		const auto now = GUARD_START + frame * 16ms;
		PartGuard::Run(first, now, [&] {
			ran.push_back("first");
			throw std::runtime_error("broken");
		}, say);
		PartGuard::Run(second, now, [&] { ran.push_back("second"); }, say);
	}
	CHECK((ran == std::vector<std::string>{ "first", "second", "first", "second" }));
	CHECK((said == std::vector<std::string>{ "broken" }));  // logged once, not every frame
	CHECK(first.Failures() == 2);
	CHECK(second.Failures() == 0);
}

TEST("part guard: what isn't a std::exception is caught too")
{
	PartGuard::Watch watch;
	std::string      what;
	CHECK(!PartGuard::Run(watch, GUARD_START, [] { throw 7; }, [&](std::string_view a_what, std::uint32_t) { what = a_what; }));
	CHECK(what == "an unknown exception");
}

TEST("part guard: failures are logged once a minute, with a success between them or not")
{
	PartGuard::Watch watch;
	CHECK(watch.Failed(GUARD_START).say);
	CHECK(!watch.Failed(GUARD_START + 1s).say);
	watch.Worked();
	CHECK(!watch.Failed(GUARD_START + 59s).say);
	CHECK(watch.Failed(GUARD_START + 60s).say);
	CHECK(!watch.Failed(GUARD_START + 61s).say);
}

TEST("part guard: given up after five seconds of nothing but failures, and again five seconds on")
{
	PartGuard::Watch watch;
	int              gaveUp = 0;
	std::vector<std::chrono::milliseconds> at;
	for (auto t = 0ms; t <= 11s; t += 100ms) {
		if (watch.Failed(GUARD_START + t).giveUp) {
			++gaveUp;
			at.push_back(t);
		}
	}
	CHECK(gaveUp == 2);
	CHECK(at.at(0) == 5000ms);
	CHECK(at.at(1) == 10100ms);
}

TEST("part guard: one success starts the five seconds again, and a few failures far apart are not given up on")
{
	PartGuard::Watch mended;
	for (auto t = 0ms; t < 4900ms; t += 100ms) {
		CHECK(!mended.Failed(GUARD_START + t).giveUp);
	}
	mended.Worked();
	for (auto t = 5000ms; t < 9900ms; t += 100ms) {
		CHECK(!mended.Failed(GUARD_START + t).giveUp);
	}
	PartGuard::Watch slow;  // frames seconds long, as under a debugger or a stall
	for (int i = 0; i < 10; ++i) {
		CHECK(!slow.Failed(GUARD_START + i * 3s).giveUp);
	}
}

TEST("part guard: a needed message lost is had by joining again, once; failing again at once leaves")
{
	PartGuard::Rejoins rejoins;
	CHECK(rejoins.Again(GUARD_START));
	CHECK(!rejoins.Again(GUARD_START + 10s));
	CHECK(!rejoins.Again(GUARD_START + 100s));  // counted from the last failure, not the first
	CHECK(rejoins.Again(GUARD_START + 100s + PartGuard::Rejoins::HELPED_AFTER));
}

TEST("part guard: who holds which items is needed, a shot or a line of chat isn't")
{
	using enum Protocol::MessageType;
	for (const auto type : { kWelcome, kWorldState, kContainerChanged, kStorageContents, kPileTotals, kDropList }) {
		CHECK(PartGuard::Needed(type));
	}
	for (const auto type : { kShotFired, kPlayerStates, kVoiceRelay, kChat, kPinged }) {
		CHECK(!PartGuard::Needed(type));
	}
}
