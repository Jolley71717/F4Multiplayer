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

TEST("part guard: a player let go three times in two minutes is refused the fourth time, and counted afresh after")
{
	PartGuard::LetGo player;
	CHECK(!player.TooOften(GUARD_START));
	CHECK(!player.TooOften(GUARD_START + 5s));
	CHECK(!player.TooOften(GUARD_START + 10s));
	CHECK(player.TooOften(GUARD_START + 15s));
	CHECK(!player.TooOften(GUARD_START + 20s));

	PartGuard::LetGo seldom;
	for (int i = 0; i < 10; ++i) {
		CHECK(!seldom.TooOften(GUARD_START + i * 2min));
	}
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

TEST("part guard: a message the session can't go on without is had by joining again, and failing again soon leaves")
{
	using enum PartGuard::Remedy;
	PartGuard::Losses losses;
	const auto        must = PartGuard::Loss::kMustHave;
	CHECK(losses.Lost(must, GUARD_START) == kJoinAgain);
	CHECK(losses.Lost(must, GUARD_START + 10s) == kLeave);
	CHECK(losses.Lost(must, GUARD_START + 100s) == kLeave);  // counted from the last failure, not the first
	CHECK(losses.Lost(must, GUARD_START + 100s + PartGuard::Losses::HELPED_AFTER) == kJoinAgain);
}

TEST("part guard: a piece that can't be placed joins again once a session, and never ends it")
{
	using enum PartGuard::Remedy;
	PartGuard::Losses losses;
	const auto        once = PartGuard::Loss::kJoinAgain;
	CHECK(losses.Lost(PartGuard::Loss::kNothing, GUARD_START) == kNone);
	CHECK(losses.Lost(once, GUARD_START) == kJoinAgain);
	CHECK(losses.Lost(once, GUARD_START + 5s) == kNone);
	CHECK(losses.Lost(once, GUARD_START + 1h) == kNone);
	losses.NewSession();
	CHECK(losses.Lost(once, GUARD_START + 1h + 1s) == kJoinAgain);
}

TEST("part guard: a piece that keeps failing doesn't make the first loss of what must be had leave")
{
	using enum PartGuard::Remedy;
	PartGuard::Losses losses;
	CHECK(losses.Lost(PartGuard::Loss::kJoinAgain, GUARD_START) == kJoinAgain);
	for (auto t = 10s; t <= 300s; t += 10s) {
		CHECK(losses.Lost(PartGuard::Loss::kJoinAgain, GUARD_START + t) == kNone);
	}
	CHECK(losses.Lost(PartGuard::Loss::kMustHave, GUARD_START + 301s) == kJoinAgain);
	CHECK(losses.Lost(PartGuard::Loss::kJoinAgain, GUARD_START + 302s) == kNone);
	CHECK(losses.Lost(PartGuard::Loss::kMustHave, GUARD_START + 303s) == kLeave);
}

TEST("part guard: the next session starts afresh")
{
	PartGuard::Losses losses;
	CHECK(losses.Lost(PartGuard::Loss::kMustHave, GUARD_START) == PartGuard::Remedy::kJoinAgain);
	losses.NewSession();
	CHECK(losses.Lost(PartGuard::Loss::kMustHave, GUARD_START + 10s) == PartGuard::Remedy::kJoinAgain);
}

TEST("part guard: what losing a message asks for")
{
	using enum Protocol::MessageType;
	for (const auto type : { kWelcome, kWorldState, kContainerChanged, kStorageContents, kStashRefused, kPileTotals, kGearTable, kStorageAccess, kDropList }) {
		CHECK(PartGuard::LossOf(type) == PartGuard::Loss::kMustHave);
	}
	for (const auto type : { kQuestStage, kActorDied, kWorkshopItem, kTakenPieces, kSpawned }) {
		CHECK(PartGuard::LossOf(type) == PartGuard::Loss::kJoinAgain);
	}
	for (const auto type : { kShotFired, kPlayerStates, kVoiceRelay, kChat, kPinged, kQuestReward }) {
		CHECK(PartGuard::LossOf(type) == PartGuard::Loss::kNothing);
	}
}
