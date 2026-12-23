#include "Test.h"

#include "game/QuestStartRules.h"

#include <array>
#include <cstddef>
#include <cstring>
#include <span>

// Starting one chosen quest through the engine's own start (game/QuestStartRules.h): when the engine is asked, what its
// answer means, and the check that the engine's function is the one that was read.
namespace
{
	using QuestStartRules::Facts;
	using QuestStartRules::Judge;
	using QuestStartRules::Outcome;
	using QuestStartRules::Verdict;

	// The five bytes of a near call at a_at to a_target.
	std::array<std::uint8_t, 5> CallTo(std::uintptr_t a_at, std::uintptr_t a_target)
	{
		const auto rel = static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::intptr_t>(a_target) - static_cast<std::intptr_t>(a_at + 5)));
		return { 0xE8, static_cast<std::uint8_t>(rel), static_cast<std::uint8_t>(rel >> 8), static_cast<std::uint8_t>(rel >> 16), static_cast<std::uint8_t>(rel >> 24) };
	}

	// 1.11.240, loaded at BASE: EnsureQuestStarted +66B440, FillAliases +66EE80, BeginStartUpQuest +7FF280.
	constexpr std::uintptr_t BASE = 0x7FF700000000;
	constexpr std::uintptr_t ENSURE = BASE + 0x66B440;
	constexpr std::uintptr_t FILL = BASE + 0x66EE80;
	constexpr std::uintptr_t BEGIN = BASE + 0x7FF280;
	constexpr std::uintptr_t FILL_AT = ENSURE + QuestStartRules::FILL_CALL;
	constexpr std::uintptr_t BEGIN_AT = ENSURE + QuestStartRules::BEGIN_CALL;

	static_assert(QuestStartRules::ENSURE_STARTED == 2207742);
	static_assert(QuestStartRules::FILL_ALIASES == 2207786);
	static_assert(QuestStartRules::BEGIN_START_UP == 2214209);
	static_assert(FILL_AT == BASE + 0x66B48F);
	static_assert(BEGIN_AT == BASE + 0x66B4A2);

	bool AsRead(std::span<const std::uint8_t> a_begins, const std::array<std::uint8_t, 5>& a_fillCall, const std::array<std::uint8_t, 5>& a_beginCall)
	{
		return QuestStartRules::AsRead(a_begins, a_fillCall, FILL_AT, FILL, a_beginCall, BEGIN_AT, BEGIN);
	}
}

TEST("quest start: a stopped quest with nothing of an earlier run left is started")
{
	CHECK(Judge(Facts{}) == Verdict::kStart);
	// Flags that say nothing about a run: starts enabled (0x10), failed (0x40), wants dormant (0x4000).
	CHECK(Judge(Facts{ .flags = 0x4050 }) == Verdict::kStart);
	// A quest that runs once and hasn't; one that has run and may run again.
	CHECK(Judge(Facts{ .flags = QuestStartRules::RUN_ONCE }) == Verdict::kStart);
	CHECK(Judge(Facts{ .alreadyRun = true }) == Verdict::kStart);
	CHECK(!QuestStartRules::Waits(Verdict::kStart));
}

TEST("quest start: a quest that runs, or is starting up, is never started")
{
	CHECK(Judge(Facts{ .flags = QuestStartRules::ENABLED }) == Verdict::kRunning);
	// Whatever else is on it: it is the running that counts.
	CHECK(Judge(Facts{ .flags = QuestStartRules::ENABLED | QuestStartRules::STOP_START, .promoting = true, .refsAliased = 4, .locsAliased = 1, .eventData = true, .alreadyRun = true }) ==
		  Verdict::kRunning);
	CHECK(Judge(Facts{ .flags = QuestStartRules::ENABLED | QuestStartRules::RUN_ONCE, .alreadyRun = true }) == Verdict::kRunning);
	// Not a stop to wait out: asking again would find it running again.
	CHECK(!QuestStartRules::Waits(Verdict::kRunning));
}

TEST("quest start: a quest that is stopping is never started, and may be asked again")
{
	// The game's stop-or-start flag; a start's references still being promoted.
	CHECK(Judge(Facts{ .flags = QuestStartRules::STOP_START }) == Verdict::kStopping);
	CHECK(Judge(Facts{ .promoting = true }) == Verdict::kStopping);
	CHECK(Judge(Facts{ .flags = QuestStartRules::STOP_START, .refsAliased = 3 }) == Verdict::kStopping);
	CHECK(QuestStartRules::Waits(Verdict::kStopping));
}

TEST("quest start: a stopped quest that still holds its last run's fills is not started with them")
{
	// `stopquest` only clears the enabled flag; the fills stay until the story teller has shut the run down. The engine's
	// alias fill returns at once, filling nothing, while any of the three is there: the start would run with the old fills.
	CHECK(Judge(Facts{ .refsAliased = 1 }) == Verdict::kFilled);
	CHECK(Judge(Facts{ .locsAliased = 1 }) == Verdict::kFilled);
	CHECK(Judge(Facts{ .eventData = true }) == Verdict::kFilled);
	CHECK(Judge(Facts{ .flags = QuestStartRules::RUN_ONCE, .refsAliased = 2, .alreadyRun = true }) == Verdict::kFilled);
	CHECK(QuestStartRules::Waits(Verdict::kFilled));
}

TEST("quest start: a quest that runs once and has run is not started again")
{
	CHECK(Judge(Facts{ .flags = QuestStartRules::RUN_ONCE, .alreadyRun = true }) == Verdict::kRanOnce);
	// Nothing to wait for: it is never started again.
	CHECK(!QuestStartRules::Waits(Verdict::kRanOnce));
}

TEST("quest start: every verdict and outcome has its own reason for the log")
{
	const std::array verdicts{ Verdict::kStart, Verdict::kRunning, Verdict::kStopping, Verdict::kFilled, Verdict::kRanOnce };
	for (std::size_t i = 0; i < verdicts.size(); ++i) {
		CHECK(!QuestStartRules::Why(verdicts[i]).empty());
		CHECK(QuestStartRules::Why(verdicts[i]) != "unknown");
		for (std::size_t j = i + 1; j < verdicts.size(); ++j) {
			CHECK(QuestStartRules::Why(verdicts[i]) != QuestStartRules::Why(verdicts[j]));
		}
	}
	const std::array outcomes{ Outcome::kStarted, Outcome::kNoFill, Outcome::kNotEnabled };
	for (std::size_t i = 0; i < outcomes.size(); ++i) {
		CHECK(QuestStartRules::Why(outcomes[i]) != "unknown");
		for (std::size_t j = i + 1; j < outcomes.size(); ++j) {
			CHECK(QuestStartRules::Why(outcomes[i]) != QuestStartRules::Why(outcomes[j]));
		}
	}
}

TEST("quest start: the start counts only when the game says so and the quest is enabled after")
{
	using QuestStartRules::After;
	CHECK(After(true, QuestStartRules::ENABLED) == Outcome::kStarted);
	CHECK(After(true, QuestStartRules::ENABLED | 0x4010) == Outcome::kStarted);
	// The game couldn't fill an alias that must fill: it cleared the rest and says no. Whatever the flags then say.
	CHECK(After(false, 0) == Outcome::kNoFill);
	CHECK(After(false, QuestStartRules::ENABLED) == Outcome::kNoFill);
	// It says yes and the quest isn't enabled: not what was read from the game, so not a start.
	CHECK(After(true, 0) == Outcome::kNotEnabled);
	CHECK(After(true, QuestStartRules::STOP_START | QuestStartRules::RUN_ONCE) == Outcome::kNotEnabled);
}

TEST("quest start: the game's function is used only when it is the one that was read")
{
	const auto fill = CallTo(FILL_AT, FILL);
	const auto begin = CallTo(BEGIN_AT, BEGIN);
	// As 1.11.240 has them: `call FillAliases` at +66B48F is E8 EC 39 00 00, `call BeginStartUpQuest` at +66B4A2 is E8 D9 3D 19 00.
	CHECK((fill == std::array<std::uint8_t, 5>{ 0xE8, 0xEC, 0x39, 0x00, 0x00 }));
	CHECK((begin == std::array<std::uint8_t, 5>{ 0xE8, 0xD9, 0x3D, 0x19, 0x00 }));
	CHECK(AsRead(QuestStartRules::BEGINS, fill, begin));

	// Another plugin's hook at its start (a jump over the first five bytes), or another build of the game.
	auto hooked = QuestStartRules::BEGINS;
	hooked[0] = 0xE9;
	CHECK(!AsRead(hooked, fill, begin));
	for (std::size_t i = 0; i < QuestStartRules::BEGINS.size(); ++i) {
		auto other = QuestStartRules::BEGINS;
		other[i] ^= 0x01;
		CHECK(!AsRead(other, fill, begin));
	}
	// Too few bytes read.
	CHECK(!AsRead(std::span{ QuestStartRules::BEGINS }.first(12), fill, begin));
	CHECK(!AsRead(std::span<const std::uint8_t>{}, fill, begin));

	// A call that goes elsewhere (retargeted by a patch), in either place; the two swapped.
	CHECK(!AsRead(QuestStartRules::BEGINS, CallTo(FILL_AT, FILL + 0x10), begin));
	CHECK(!AsRead(QuestStartRules::BEGINS, fill, CallTo(BEGIN_AT, BEGIN - 0x40)));
	CHECK(!AsRead(QuestStartRules::BEGINS, CallTo(FILL_AT, BEGIN), CallTo(BEGIN_AT, FILL)));
	// Not a call at all: a jump with the same displacement, or nops.
	auto jump = fill;
	jump[0] = 0xE9;
	CHECK(!AsRead(QuestStartRules::BEGINS, jump, begin));
	CHECK(!AsRead(QuestStartRules::BEGINS, fill, std::array<std::uint8_t, 5>{ 0x90, 0x90, 0x90, 0x90, 0x90 }));
	// The right bytes read from the wrong place resolve elsewhere.
	CHECK(!QuestStartRules::AsRead(QuestStartRules::BEGINS, fill, FILL_AT + 1, FILL, begin, BEGIN_AT, BEGIN));
}

TEST("quest start: a friend's stage starts an event-scoped quest here when nothing it needs comes from the event")
{
	using QuestStartRules::AliasFill;
	using QuestStartRules::StartsFromFriend;
	// FFDiamondCity01: a registered event (CLOC), no alias from it.
	CHECK(StartsFromFriend(Facts{}, true, std::span<const AliasFill>{}));
	const std::array plain{ AliasFill{}, AliasFill{ .optional = true } };
	CHECK(StartsFromFriend(Facts{}, true, plain));
	// An optional alias from the event is left empty: still started.
	const std::array optionalEvent{ AliasFill{}, AliasFill{ .fromEvent = true, .optional = true } };
	CHECK(StartsFromFriend(Facts{}, true, optionalEvent));
	// One that must fill from the event finds nothing without it: the start would fail, so it isn't asked for.
	const std::array requiredEvent{ AliasFill{ .optional = true }, AliasFill{ .fromEvent = true } };
	CHECK(!StartsFromFriend(Facts{}, true, requiredEvent));
	// No event: the console's setstage starts it, as it always did.
	CHECK(!StartsFromFriend(Facts{}, false, plain));
	CHECK(!StartsFromFriend(Facts{}, false, std::span<const AliasFill>{}));
	// It runs already: setstage passes on a running quest, nothing to start.
	CHECK(!StartsFromFriend(Facts{ .flags = QuestStartRules::ENABLED }, true, plain));
	// Stopping, or holding an earlier run's fills: StartsFromFriend says yes, and the start itself (Judge) waits.
	CHECK(StartsFromFriend(Facts{ .flags = QuestStartRules::STOP_START }, true, plain));
	CHECK(QuestStartRules::Waits(Judge(Facts{ .flags = QuestStartRules::STOP_START })));
	CHECK(QuestStartRules::FILL_FROM_EVENT == 3);
}

TEST("quest start: after a friend's start took, the stage is set only when the start didn't run it")
{
	using QuestStartRules::SetAfterStart;
	CHECK(SetAfterStart(false, false));
	// A start-up stage: the start runs it (set again, its script could run twice), done yet or not.
	CHECK(!SetAfterStart(true, false));
	CHECK(!SetAfterStart(true, true));
	// Done already.
	CHECK(!SetAfterStart(false, true));
}

TEST("quest start: a stage whose start took is set at the next poll, and never starts its quest again if the quest stopped meanwhile")
{
	using QuestStartRules::NextStep;
	using QuestStartRules::Step;
	// Stopped and startable: started first.
	CHECK(NextStep(true, false, false) == Step::kStart);
	// Running (started by the game's own start at the last poll, or by anything else): set.
	CHECK(NextStep(true, true, true) == Step::kSet);
	CHECK(NextStep(false, true, true) == Step::kSet);
	CHECK(NextStep(true, false, true) == Step::kSet);
	// Not one to start this way: set as before (the console's setstage starts it, or the game refuses it).
	CHECK(NextStep(false, false, false) == Step::kSet);
	// Started for this stage, and stopped since (DialogueInstituteSRB2's scene ended it): given up, not started again, or it
	// would start, wait and start again for good.
	CHECK(NextStep(true, true, false) == Step::kGiveUp);
	CHECK(NextStep(false, true, false) == Step::kGiveUp);
}

TEST("quest start: run-once handlers that act on this game's world are never started from a friend's stage (NOT_FROM_FRIEND)")
{
	using QuestStartRules::NOT_FROM_FRIEND;
	using QuestStartRules::NotFromFriend;
	// Sorted by (file, quest), no row twice.
	for (std::size_t i = 1; i < std::size(NOT_FROM_FRIEND); ++i) {
		const auto& a = NOT_FROM_FRIEND[i - 1];
		const auto& b = NOT_FROM_FRIEND[i];
		CHECK(a.file < b.file || (a.file == b.file && a.quest < b.quest));
	}
	for (const auto& row : NOT_FROM_FRIEND) {
		CHECK(row.file <= 2);
		CHECK(row.quest <= 0x00FFFFFF);
	}
	// The change-of-location handlers that start their place's quest and stop themselves.
	CHECK(NotFromFriend(0, 0x0423D6));  // DN046_ChangeLocation
	CHECK(NotFromFriend(0, 0x0684D2));  // DN123_ChangeLocation
	CHECK(NotFromFriend(0, 0x0AEC4E));  // DN053_ChangeLocation
	CHECK(NotFromFriend(0, 0x069813));  // DN080_ChangeLocation
	CHECK(NotFromFriend(0, 0x11132E));  // DN070_ChangeLocation
	CHECK(NotFromFriend(0, 0x112D0F));  // DN165_ChangeLocation
	CHECK(NotFromFriend(2, 0x004CD5));  // DLC01Lair_ChangeLocation (DLCRobot.esm)
	// The ones that decide by this game's own state, or move the player or other actors.
	CHECK(NotFromFriend(1, 0x00215E));  // DLC03MQ01ChangeLocationHandler (DLCCoast.esm)
	CHECK(NotFromFriend(0, 0x17CA39));  // Inst307ChangeLocation
	CHECK(NotFromFriend(0, 0x215CC7));  // MQ302Post
	CHECK(NotFromFriend(0, 0x162A3E));  // BoS303LL
	CHECK(NotFromFriend(0, 0x08651F));  // MinVsInstCleanUp
	// Not the event-scoped quests a friend's stage does start: Goodneighbor's gate guards, Diamond City's paint job.
	CHECK(!NotFromFriend(0, 0x15DE65));  // FFGoodneighbor08
	CHECK(!NotFromFriend(0, 0x01D727));  // FFDiamondCity01
	// The file counts: the same form ID in another file is another quest.
	CHECK(!NotFromFriend(1, 0x004CD5));
	CHECK(!NotFromFriend(2, 0x0423D6));
}

TEST("quest starts: the reset's mark is bit 0 of the script object's lock word, not the constructed bit at its start")
{
	alignas(8) std::array<std::byte, 0x30> object{};
	const auto                             put = [&](std::size_t a_at, std::uint64_t a_word) { std::memcpy(object.data() + a_at, &a_word, sizeof(a_word)); };
	put(0x00, 0b111);  // constructed, initialized, valid: any live script
	CHECK(!QuestStartRules::ResetPending(object.data()));
	put(0x18, 1);  // queued for its reset
	CHECK(QuestStartRules::ResetPending(object.data()));
	put(0x18, 0x00000001'40A08010);  // locked by a running script, not marked
	CHECK(!QuestStartRules::ResetPending(object.data()));
	put(0x18, 0x00000001'40A08011);  // locked and marked
	CHECK(QuestStartRules::ResetPending(object.data()));
	put(0x00, 0);
	put(0x18, 0);
	CHECK(!QuestStartRules::ResetPending(object.data()));
}

TEST("quest starts: a script is ready once its init event is sent and its reset is over, not as the start returns")
{
	using QuestStartRules::ScriptFacts;
	using QuestStartRules::ScriptsReady;
	ScriptFacts facts;
	CHECK(!ScriptsReady(facts));
	facts.running = true;
	facts.startPending = true;
	CHECK(!ScriptsReady(facts));  // as the start returns, and while its references are promoted: nothing marks the reset that is still to come
	facts.startPending = false;
	facts.resetPending = true;
	CHECK(!ScriptsReady(facts));  // the event sent, the reset asked for
	facts.resetPending = false;
	CHECK(ScriptsReady(facts));
	facts.running = false;
	CHECK(!ScriptsReady(facts));
}

TEST("quest starts: the init event is still to come while the story teller lists the quest among its starts, whatever its stages say")
{
	using QuestStartRules::StartPending;
	constexpr int                   job = 0, other = 0;  // quests: only where they are counts
	const std::array<const int*, 2> starting{ &other, &job };
	const std::span                 both{ starting };
	CHECK(StartPending<const int>(both, &job, 0x8001));              // begun
	CHECK(!StartPending<const int>(both, &job, 0x8081));             // the event sent, listed on until its scenes are there
	CHECK(!StartPending<const int>(both.first(1), &job, 0x8001));    // done with. The other quest of the same moment is its own.
	CHECK(StartPending<const int>(both.first(1), &other, 0x8001));
	CHECK(!StartPending<const int>({}, &job, 0xA021));               // a run joined, or a late joiner's from their save
}
