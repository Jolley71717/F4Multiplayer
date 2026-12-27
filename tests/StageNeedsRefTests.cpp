// Friends' stages whose script acts on a loaded reference (src/game/StageNeedsRef.h): Vault 81's intercom talk ends in
// V81_00_Intro 55, which opens the gear door, and a game caught up to it with the cave not loaded was left with the stage
// done and the door shut for good. The stage waits until the door is loaded for a moment.
#include "Test.h"

#include "game/StageNeedsRef.h"
#include "game/StageTargets.h"

#include <algorithm>
#include <set>
#include <utility>
#include <vector>

namespace
{
	using namespace std::chrono_literals;
	using StageNeedsRef::Settling;
	using Clock = StageNeedsRef::Clock;

	const Clock::time_point T0 = Clock::time_point{} + 1h;
	constexpr std::uint64_t KEY = 0x000B8464'0037ull;

	// The stages of its own that each quest in ROWS sets from a stage's script, read off the scripts by hand. A quest that gets
	// a row gets its entry here.
	struct OwnCalls
	{
		StageRules::File                                     file;
		std::uint32_t                                        quest;
		std::vector<std::pair<std::uint16_t, std::uint16_t>> sets;  // the stage, the one its script sets
	};
	const std::vector<OwnCalls> OWN_CALLS{
		{ StageRules::File::kFallout4, 0x000B8464, { { 300, 55 }, { 500, 1000 } } },
		{ StageRules::File::kCoast, 0x0003389A, {} },
	};
}

TEST("stage needs a loaded ref: V81_00_Intro's 55 is the row for Vault 81's gear door, and its 300, whose script sets 55, is one for the same door")
{
	const auto row = StageNeedsRef::Find(StageRules::File::kFallout4, 0x000B8464, 55);
	REQUIRE(row != nullptr);
	CHECK(row->ref == 0x000A9B71);
	const auto setter = StageNeedsRef::Find(StageRules::File::kFallout4, 0x000B8464, 300);
	REQUIRE(setter != nullptr);
	CHECK(setter->ref == row->ref);
	CHECK(setter->acts == 55);
	CHECK(StageNeedsRef::Find(StageRules::File::kFallout4, 0x000B8464, 51) == nullptr);  // the talk's other stages need nothing
	CHECK(StageNeedsRef::Find(StageRules::File::kFallout4, 0x000B8464, 400) == nullptr);
	CHECK(StageNeedsRef::Find(StageRules::File::kCoast, 0x000B8464, 55) == nullptr);  // another plugin's quest of that number
	CHECK(StageNeedsRef::Find(StageRules::File::kFallout4, 0x000B8465, 55) == nullptr);
}

TEST("stage needs a loaded ref: a door not loaded holds the stage, one loaded for the settle time lets it go")
{
	Settling settling;
	CHECK(!settling.Ready(KEY, false, T0));  // the catch-up came with the cave unloaded
	CHECK(!settling.Ready(KEY, false, T0 + 30s));
	CHECK(!settling.Ready(KEY, true, T0 + 31s));  // the player comes in: the door loads, the settle time starts
	CHECK(!settling.Ready(KEY, true, T0 + 31s + StageNeedsRef::SETTLE - 1ms));
	CHECK(settling.Ready(KEY, true, T0 + 31s + StageNeedsRef::SETTLE));
}

TEST("stage needs a loaded ref: a door that unloads again starts its settle time over")
{
	Settling settling;
	CHECK(!settling.Ready(KEY, true, T0));
	CHECK(!settling.Ready(KEY, true, T0 + 1s));
	CHECK(!settling.Ready(KEY, false, T0 + 1500ms));  // the player stepped out
	CHECK(!settling.Ready(KEY, true, T0 + 5s));
	CHECK(!settling.Ready(KEY, true, T0 + 5s + StageNeedsRef::SETTLE - 1ms));
	CHECK(settling.Ready(KEY, true, T0 + 5s + StageNeedsRef::SETTLE));
}

TEST("stage needs a loaded ref: a stage set is forgotten, and each stage settles on its own")
{
	Settling settling;
	CHECK(!settling.Ready(KEY, true, T0));
	CHECK(!settling.Ready(KEY + 1, true, T0 + 1s));
	CHECK(settling.Size() == 2);
	CHECK(settling.Ready(KEY, true, T0 + StageNeedsRef::SETTLE));
	CHECK(!settling.Ready(KEY + 1, true, T0 + StageNeedsRef::SETTLE));  // the other one's time started later
	settling.Done(KEY);
	CHECK(settling.Size() == 1);
	settling.Clear();  // a load or the end of the session
	CHECK(settling.Size() == 0);
}

TEST("stage needs a loaded ref: every stage whose script leads to one that acts on a reference waits for the same reference")
{
	for (const auto& row : StageNeedsRef::ROWS) {
		// The stage that acts is a row itself, for itself.
		const auto acting = StageNeedsRef::Find(row.file, row.quest, row.acts);
		REQUIRE(acting != nullptr);
		CHECK(acting->acts == row.acts);
		CHECK(acting->ref == row.ref);
		CHECK(acting->cell == row.cell);

		const auto calls = std::ranges::find_if(OWN_CALLS, [&](const OwnCalls& a_calls) { return a_calls.file == row.file && a_calls.quest == row.quest; });
		REQUIRE(calls != OWN_CALLS.end());  // a new row's quest: read its stages' scripts, and add them above
		std::set<std::uint16_t> leads{ row.acts };
		for (bool more = true; more;) {
			more = false;
			for (const auto& [from, to] : calls->sets) {
				more = (leads.contains(to) && leads.insert(from).second) || more;
			}
		}
		CHECK(leads.contains(row.stage));  // no row for a stage that doesn't lead there
		for (const auto stage : leads) {
			const auto found = StageNeedsRef::Find(row.file, row.quest, stage);
			REQUIRE(found != nullptr);
			CHECK(found->acts == row.acts);
			CHECK(found->ref == row.ref);
		}
		// Nor does another quest's stage set one: its own wait would be passed the same way.
		CHECK(std::ranges::none_of(StageTargets::ROWS, [&](const auto& a_target) {
			return static_cast<StageRules::File>(a_target.toFile) == row.file && a_target.toQuest == row.quest && leads.contains(a_target.toStage);
		}));
	}
}

TEST("stage needs a loaded ref: a reference the game has only with its cell holds the stage while the cell is away, one this game lacks doesn't")
{
	using StageNeedsRef::Holds;
	const auto vault81 = StageNeedsRef::Find(StageRules::File::kFallout4, 0x000B8464, 55);
	const auto vault118 = StageNeedsRef::Find(StageRules::File::kCoast, 0x0003389A, 100);
	REQUIRE(vault81 != nullptr);
	REQUIRE(vault118 != nullptr);
	CHECK(vault118->ref == 0x000338E0);
	CHECK(Holds(*vault81, { .found = true, .usable = true }));   // known, not loaded
	CHECK(!Holds(*vault81, { .cellKnown = true }));
	CHECK(!Holds(*vault81, {}));                                 // persistent: not found is not there
	CHECK(!Holds(*vault81, { .found = true, .usable = false }));  // deleted or switched off
	CHECK(Holds(*vault118, { .cellKnown = true }));              // its cell isn't loaded: the door comes with it
	CHECK(Holds(*vault118, { .found = true, .usable = true, .loaded = true, .cellKnown = true, .cellAttached = true }));
	CHECK(!Holds(*vault118, { .cellKnown = true, .cellAttached = true }));  // loaded, and no such door in it
	CHECK(!Holds(*vault118, {}));                                           // no Far Harbor here
	CHECK(!Holds(*vault118, { .found = true, .usable = false, .cellKnown = true }));
}
