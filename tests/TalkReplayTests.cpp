// Our first E on a copy of an NPC another game runs starts no conversation (its talk starts on its own AI, held on our copy):
// played again once the takeover it claimed is ours (TalkReplay.h).

#include "Test.h"

#include "game/TalkReplay.h"

#include <numbers>

using namespace std::chrono_literals;

namespace
{
	// Arturo granted to us 300 ms after our E, our player still in front of him.
	TalkReplay::Facts Granted()
	{
		return { .sincePress = 400ms, .sinceGrant = 300ms, .distance = 120.0f, .facing = 0.98f };
	}
}

TEST("talk replay: our E is played again once the takeover is ours and its AI has had a moment")
{
	CHECK(TalkReplay::Judge(Granted()) == TalkReplay::Verdict::kReplay);
	auto facts = Granted();
	facts.sinceGrant = std::nullopt;  // still the other game's
	CHECK(TalkReplay::Judge(facts) == TalkReplay::Verdict::kWait);
	facts.sinceGrant = 10ms;  // just granted: its own AI given back first
	CHECK(TalkReplay::Judge(facts) == TalkReplay::Verdict::kWait);
	facts.sinceGrant = std::nullopt;
	facts.sincePress = TalkReplay::WITHIN;  // never granted in time (a spawn stays its owner's)
	CHECK(TalkReplay::Judge(facts) == TalkReplay::Verdict::kDrop);
}

TEST("talk replay: not played again once a menu is up, a conversation started, or the moment is gone")
{
	auto facts = Granted();
	facts.menuOpen = true;  // the dialogue menu opened after all, or the Pip-Boy
	CHECK(TalkReplay::Judge(facts) == TalkReplay::Verdict::kDrop);
	facts = Granted();
	facts.talking = true;
	CHECK(TalkReplay::Judge(facts) == TalkReplay::Verdict::kDrop);
	facts = Granted();
	facts.npcInCombat = true;
	CHECK(TalkReplay::Judge(facts) == TalkReplay::Verdict::kDrop);
	facts = Granted();
	facts.npcDead = true;
	CHECK(TalkReplay::Judge(facts) == TalkReplay::Verdict::kDrop);
	facts = Granted();
	facts.playerInScene = true;
	CHECK(TalkReplay::Judge(facts) == TalkReplay::Verdict::kDrop);
	facts = Granted();
	facts.distance = TalkReplay::REACH + 1.0f;  // walked off
	CHECK(TalkReplay::Judge(facts) == TalkReplay::Verdict::kDrop);
	facts = Granted();
	facts.facing = 0.2f;  // turned away
	CHECK(TalkReplay::Judge(facts) == TalkReplay::Verdict::kDrop);
	facts = Granted();
	facts.sincePress = TalkReplay::WITHIN + 1s;
	CHECK(TalkReplay::Judge(facts) == TalkReplay::Verdict::kDrop);
}

TEST("talk replay: facing is the engine's heading, forward (sin, cos)")
{
	// Heading 0 faces +y.
	CHECK(TalkReplay::Facing(0, 0, 0.0f, 0, 100) > 0.99f);
	CHECK(TalkReplay::Facing(0, 0, 0.0f, 0, -100) < -0.99f);
	// Heading a quarter turn faces +x.
	CHECK(TalkReplay::Facing(0, 0, std::numbers::pi_v<float> / 2, 100, 0) > 0.99f);
	CHECK(TalkReplay::Facing(0, 0, std::numbers::pi_v<float> / 2, 0, 100) < 0.01f);
	// 30 degrees off is facing it, 60 is not.
	CHECK(TalkReplay::Facing(0, 0, std::numbers::pi_v<float> / 6, 0, 100) >= TalkReplay::FACING_COS);
	CHECK(TalkReplay::Facing(0, 0, std::numbers::pi_v<float> / 3, 0, 100) < TalkReplay::FACING_COS);
	// On top of it: facing.
	CHECK(TalkReplay::Facing(5, 5, 2.0f, 5, 5) == 1.0f);
}

TEST("talk replay: only a talk arms it: no pickpocket, companion command, loot or hostile")
{
	CHECK(TalkReplay::Arms(false, false, false, false));
	CHECK(!TalkReplay::Arms(true, false, false, false));  // sneaking: a pickpocket, a crime perhaps if played again
	CHECK(!TalkReplay::Arms(false, true, false, false));  // our companion: its command mode
	CHECK(!TalkReplay::Arms(false, false, true, false));  // dead: its loot
	CHECK(!TalkReplay::Arms(false, false, false, true));  // hostile: no talk
}
