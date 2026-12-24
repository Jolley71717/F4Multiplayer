// What belongs to a quest of the host's plan counts as the game's own (src/game/PlannedQuests.h), and what belongs to a
// mod's quest that isn't in it counts as it did before there was a plan.

#include "Test.h"

#include "game/PlannedQuests.h"
#include "game/QuestActors.h"

using PlannedQuests::Counts;
using PlannedQuests::LineCounts;
using PlannedQuests::LineFacts;
using PlannedQuests::VoiceCounts;

namespace
{
	// An enemy fight of a mod's story: running, once, of no quest type.
	QuestActors::Quest ModQuest(bool a_shared)
	{
		return { .shared = a_shared, .official = Counts(false, a_shared), .flags = QuestActors::QUEST_RUNNING | QuestActors::QUEST_RUN_ONCE, .type = QuestActors::QUEST_TYPE_NONE };
	}
}

TEST("planned quests: a line is heard if its quest is in the plan")
{
	CHECK(LineCounts({ .questKnown = true, .questShared = true, .pluginShared = true }));
	CHECK(VoiceCounts({ .questKnown = true, .questShared = true, .pluginShared = true }, false, false));  // in the mod's own voice
	CHECK(VoiceCounts({ .questKnown = true, .questShared = true, .pluginShared = true }, true, false));
	// not in our memory, so of no quest we can name: by its plugin
	CHECK(LineCounts({ .pluginShared = true }));
}

TEST("planned quests: a mod's line outside the plan stays text only")
{
	CHECK(!LineCounts({}));
	CHECK(!LineCounts({ .questKnown = true }));
	CHECK(!LineCounts({ .questKnown = true, .pluginShared = true }));  // another quest of that mod is shared, not this one
	CHECK(!LineCounts({ .made = true, .pluginShared = true }));
	CHECK(!VoiceCounts({ .questKnown = true, .pluginShared = true }, false, false));
}

TEST("planned quests: the game's own lines go as before")
{
	CHECK(LineCounts({ .official = true }));
	CHECK(LineCounts({ .official = true, .questKnown = true }));
	CHECK(VoiceCounts({ .official = true }, true, false));
	CHECK(!VoiceCounts({ .official = true, .pluginShared = true }, false, false));  // no mod's voice for them
	CHECK(!VoiceCounts({ .questKnown = true, .questShared = true }, false, true));  // nor a voice made as the game ran
}

TEST("planned quests: the enemies of a quest in the plan are paired, those of one outside it are not")
{
	CHECK(QuestActors::QuestPairs(ModQuest(true), true));
	CHECK(QuestActors::QuestPairs(ModQuest(true), false));  // its creatures too
	CHECK(!QuestActors::QuestPairs(ModQuest(false), true));
	CHECK(!QuestActors::QuestPairs(ModQuest(false), false));

	auto again = ModQuest(true);  // one that comes again: another run's enemies would be taken for this one's
	again.flags = QuestActors::QUEST_RUNNING;
	CHECK(!QuestActors::QuestPairs(again, true));
}

TEST("planned quests: what is read from the quests is read again when the plan changes")
{
	CHECK(Counts(true, false));
	CHECK(Counts(false, true));
	CHECK(!Counts(false, false));

	PlannedQuests::ReadFor read;
	CHECK(read.Stale(0));
	read.Read(0);
	CHECK(!read.Stale(0));
	CHECK(read.Stale(1));  // a plan came
	read.Read(1);
	CHECK(!read.Stale(1));
	CHECK(read.Stale(2));  // and was dropped
}
