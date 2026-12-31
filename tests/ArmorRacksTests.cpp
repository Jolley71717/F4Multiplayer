#include "Test.h"

#include "game/ActorTemplates.h"
#include "game/ArmorRacks.h"

// Armor racks: actors workshop mode builds. A friend sees an empty copy nobody can get into.
using ArmorRacks::Asked;
using ArmorRacks::Clock;
using ArmorRacks::Holds;
using ArmorRacks::Marks;
using namespace std::chrono_literals;

TEST("armor racks: a rack is a piece, but no turret: it stays its builder's own, as a robot does")
{
	constexpr Marks rack{ .rack = true };
	constexpr Marks robot{ .robot = true };
	constexpr Marks turret{ .turret = true };
	constexpr Marks settler{};
	CHECK(ArmorRacks::Says(rack, Asked::kPieces));
	CHECK(!ArmorRacks::Says(rack, Asked::kTurrets));
	CHECK(ArmorRacks::Says(rack, Asked::kRacks));
	CHECK(ArmorRacks::Says(robot, Asked::kPieces));
	CHECK(!ArmorRacks::Says(robot, Asked::kTurrets));
	CHECK(!ArmorRacks::Says(robot, Asked::kRacks));
	CHECK(ArmorRacks::Says(turret, Asked::kPieces));
	CHECK(ArmorRacks::Says(turret, Asked::kTurrets));
	CHECK(!ArmorRacks::Says(turret, Asked::kRacks));
	CHECK(!ArmorRacks::Says(settler, Asked::kPieces));  // a settler or a companion never is
	CHECK(!ArmorRacks::Says(settler, Asked::kRacks));
	CHECK(!ArmorRacks::Says({ .turret = true, .rack = true }, Asked::kRacks));  // a mod's turret with the keyword still fires
}

TEST("armor racks: the add-on's first rack takes its keywords from the second one's record")
{
	constexpr std::uint32_t FIRST = 0x030008AC;
	constexpr std::uint32_t SECOND = 0x030008B3;
	const auto              look = [](std::uint32_t a_id) -> std::optional<ActorTemplates::Form> {
		ActorTemplates::Form form;
		form.kind = ActorTemplates::Form::Kind::kNpc;
		if (a_id == FIRST) {
			form.useFlags = 0x9FBE;  // as the rig read it: the keywords' flag, not the traits'
			form.baseTemplate = SECOND;
			return form;
		}
		form.builds = ArmorRacks::Says({ .rack = a_id == SECOND }, Asked::kPieces);
		return form;
	};
	CHECK(ActorTemplates::Builds(FIRST, look).builds);
	CHECK(ActorTemplates::Builds(SECOND, look).builds);
	CHECK(!ActorTemplates::Builds(0x0001F0C8, look).builds);
}

TEST("armor racks: a friend's rack is shut to a press and to an item menu; our own opens as ever")
{
	CHECK(ArmorRacks::Shut(true, true));
	CHECK(!ArmorRacks::Shut(false, true));
	CHECK(!ArmorRacks::Shut(true, false));  // a copy of anything else
}

TEST("armor racks: a copy is held once it is drawn, again until it reads shut, and again as its cell makes it anew")
{
	Holds                   holds;
	const Clock::time_point t0{ 100s };
	CHECK(!holds.Due(1, { .handle = 7, .drawn = false }, t0));
	CHECK(holds.Due(1, { .handle = 7, .drawn = true }, t0));
	CHECK(!holds.Due(1, { .handle = 7, .drawn = true }, t0 + 1s));
	CHECK(holds.Due(1, { .handle = 7, .drawn = true }, t0 + Holds::AGAIN));
	CHECK(!holds.Due(1, { .handle = 7, .drawn = true, .shut = true }, t0 + 60s));
	CHECK(holds.Due(1, { .handle = 8, .drawn = true, .shut = true }, t0 + 61s));  // back with its cell: its record says shut, not still
	CHECK(!holds.Due(1, { .handle = 0, .drawn = true }, t0 + 90s));
}

TEST("armor racks: one that never reads shut is let be after so many tries, and one that is gone is forgotten")
{
	Holds             holds;
	Clock::time_point now{ 100s };
	int               held = 0;
	for (int i = 0; i < 100; ++i, now += Holds::AGAIN) {
		held += holds.Due(1, { .handle = 7, .drawn = true }, now) ? 1 : 0;
	}
	CHECK(held == Holds::TRIES);
	CHECK(holds.LastTry(1));
	holds.Keep([](std::uint32_t a_id) { return a_id != 1; });
	CHECK(holds.Size() == 0);
	CHECK(!holds.LastTry(1));
	CHECK(holds.Due(1, { .handle = 7, .drawn = true }, now));
}
