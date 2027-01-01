#pragma once

// Whether a quest holds on to an item so that it can't be given to a friend (Drops, Gifts, Trades). The rule is
// DropBook::QuestHolds; this reads the quests for it.
namespace QuestHeld
{
	// a_extra: a dropped reference's extra data, or an inventory stack's (then the reference the stack was picked up as is
	// asked too, as the game does). Main thread.
	[[nodiscard]] bool Holds(const RE::ExtraDataList* a_extra);
}
