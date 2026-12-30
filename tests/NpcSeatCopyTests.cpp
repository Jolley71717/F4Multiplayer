// What the game's half of an NPC in furniture decides around the rules (src/game/NpcSeatCopy.h): which furniture is told of,
// whose word a change of owner ends, whether its owner's copy walks, and whose hold of a copy is let go of.

#include "Test.h"

#include "game/NpcSeatCopy.h"
#include "game/NpcSeatRules.h"

#include <initializer_list>
#include <string_view>
#include <vector>

using namespace std::chrono_literals;

namespace
{
	using NpcSeatCopy::Clock;
	const Clock::time_point START{ 1h };

	struct Point
	{
		Clock::time_point at;
		float             x = 0, y = 0;
	};

	NpcSeatCopy::Kinds Of(std::initializer_list<std::string_view> a_keywords)
	{
		NpcSeatCopy::Kinds kinds;
		for (const auto keyword : a_keywords) {
			kinds.Keyword(keyword);
		}
		return kinds;
	}

	// States 100 ms apart, along x from a_from, a_step units each.
	std::vector<Point> Path(float a_from, float a_step, int a_count)
	{
		std::vector<Point> points;
		for (int i = 0; i < a_count; ++i) {
			points.push_back({ START + i * 100ms, a_from + a_step * static_cast<float>(i), 0.0f });
		}
		return points;
	}
}

TEST("npc seat copies: chairs and beds are rested in, by their keywords")
{
	CHECK(Of({ "AnimFurnChairSitAnims", "AnimFurnAllowEating", "FurnitureClassRelaxation" }).Rests());
	CHECK(Of({ "IsSleepFurniture", "AnimFurnBedAnims" }).Rests());  // a bed has no class at all
	CHECK(Of({ "AnimFurnFloorBedAnims", "IsSleepFurniture", "WorkshopWorkObject", "HC_ObjType_SleepingBag" }).Rests());
	CHECK(!Of({}).Rests());
	CHECK(!Of({ "FurnitureClassWork" }).Rests());
	CHECK(Of({ "FurnitureClassWork" }).WorkOnly());
	CHECK(Of({ "FurnitureClassWork", "FurnitureClassRelaxation" }).Rests());
	CHECK(!Of({ "FurnitureClassWork", "FurnitureClassRelaxation" }).WorkOnly());
	CHECK(!Of({ "AnimFurnCryoPodFurniture", "IsSleepFurniture" }).Rests());
	CHECK(!Of({ "AnimFurnCoverKneelingAmbush", "IsSleepFurniture" }).Rests());
	CHECK(!Of({ "IsSleepFurniture", "AnimFurnMoleratSleep" }).Rests());
	CHECK(!Of({ "IsSleepFurniture", "AnimFurnFloorBedAnims", "DetectWhileSleepingKeyword" }).Rests());
}

TEST("npc seat copies: one down is told up, a dead one is forgotten, an unloaded one keeps what was told")
{
	using enum NpcSeatCopy::Look;
	CHECK(NpcSeatCopy::LookAt(true, false, false) == kTell);
	CHECK(NpcSeatCopy::LookAt(true, true, true) == kTell);
	CHECK(NpcSeatCopy::LookAt(true, true, false) == kForget);
	CHECK(NpcSeatCopy::LookAt(false, false, false) == kLeave);
}

TEST("npc seat copies: a change of owner ends the seat told, the same owner said again does not")
{
	using enum NpcSeatCopy::Change;
	constexpr std::uint32_t US = 1;
	CHECK(NpcSeatCopy::OwnerWord(2, 2, US) == kNone);
	CHECK(NpcSeatCopy::OwnerWord(0, 0, US) == kNone);
	CHECK(NpcSeatCopy::OwnerWord(2, 3, US) == kAnothers);
	CHECK(NpcSeatCopy::OwnerWord(2, 0, US) == kAnothers);
	CHECK(NpcSeatCopy::OwnerWord(US, 2, US) == kAnothers);
	CHECK(NpcSeatCopy::OwnerWord(2, US, US) == kOurs);
	CHECK(NpcSeatCopy::OwnerWord(0, 0, 0) == kNone);  // not joined: nobody's is not ours

	CHECK(NpcSeatCopy::WaitsForWord(false, 0ms, false));
	CHECK(!NpcSeatCopy::WaitsForWord(true, 0ms, false));  // told already
	CHECK(!NpcSeatCopy::WaitsForWord(false, 0ms, true));
	CHECK(!NpcSeatCopy::WaitsForWord(false, NpcSeatCopy::WORD_WAIT, false));
}

TEST("npc seat copies: its owner's copy walks by where it was, and a seated one is left only by one going away")
{
	using NpcSeatCopy::Walks;
	constexpr float SEAT = 100.0f;
	CHECK(!Walks(std::vector<Point>{}, SEAT, 0.0f, false));
	CHECK(!Walks(Path(0.0f, 50.0f, 1), SEAT, 0.0f, false));  // one state says nothing
	CHECK(!Walks(Path(100.0f, 0.0f, 8), SEAT, 0.0f, false));
	CHECK(!Walks(Path(100.0f, 1.0f, 8), SEAT, 0.0f, true));  // it shifts in its seat
	CHECK(Walks(Path(0.0f, 8.0f, 8), SEAT, 0.0f, false));    // on its way to it
	CHECK(!Walks(Path(0.0f, 8.0f, 8), SEAT, 0.0f, true));    // ours sits already, theirs is still getting in
	CHECK(Walks(Path(100.0f, 8.0f, 8), SEAT, 0.0f, true));   // off it goes
	// It walked, and has stood for longer than is looked back over.
	auto stopped = Path(0.0f, 8.0f, 8);
	for (int i = 1; i <= 4; ++i) {
		stopped.push_back({ START + 700ms + i * 100ms, 56.0f, 0.0f });
	}
	CHECK(!Walks(stopped, SEAT, 0.0f, false));
	// Two states of the same moment, some way apart (a teleport), are no walk.
	CHECK(!Walks(std::vector<Point>{ { START, 0.0f, 0.0f }, { START + 10ms, 90.0f, 0.0f } }, SEAT, 0.0f, false));
}

TEST("npc seat copies: one getting up already is out of its seat, a seat on an actor is none")
{
	using NpcSeatCopy::InFurniture;
	CHECK(InFurniture(true, true, false, 3).target);
	CHECK(InFurniture(true, true, false, 7).target);
	CHECK(InFurniture(true, true, false, 1).target);
	for (const auto up : { 4, 8 }) {
		CHECK(!InFurniture(true, true, false, up).target);
		CHECK(InFurniture(true, true, false, up).other);
	}
	CHECK(InFurniture(true, false, false, 3).other);
	CHECK(!InFurniture(true, false, true, 3).other);
	CHECK(!InFurniture(false, false, false, 0).other);

	// Caught getting up around a save, with its owner's still sitting: out, then in afresh.
	NpcSeatRules::Copies copies;
	constexpr std::uint32_t REF = 0x00019FD8;
	copies.On({ 1, REF, Protocol::Seat{ .ref = 0x0001A2B3, .base = 0x000B3F4E } });
	const auto rising = InFurniture(true, true, false, 4);
	NpcSeatRules::Copy copy{ .found = true, .near = true, .inTarget = rising.target, .inOther = rising.other };
	CHECK(copies.Step(REF, copy, START) == NpcSeatRules::Act::kStand);
	copy.inOther = false;
	CHECK(copies.Step(REF, copy, START) == NpcSeatRules::Act::kEnter);
}

TEST("npc seat copies: furniture with no room is given back by who isn't in it, and by our copy lying there against its owner's word")
{
	using NpcSeatCopy::RoomFrom;
	using enum NpcSeatCopy::Room;
	CHECK(RoomFrom({ .gone = true, .inIt = true }) == kFree);  // a copy taken out for a save or a load as it lay there
	CHECK(RoomFrom({ .up = true }) == kFree);                  // up and elsewhere: a marker left behind
	CHECK(RoomFrom({}) == kLeave);                             // getting in or out of something: not touched
	CHECK(RoomFrom({ .inIt = true }) == kLeave);               // a friend's stand-in, or an NPC of our own game
	CHECK(RoomFrom({ .inIt = true, .mirrored = true }) == kStandUp);
	CHECK(RoomFrom({ .up = true, .mirrored = true }) == kFree);
	// Our player's place is never taken, whatever else is read of them.
	CHECK(RoomFrom({ .player = true, .gone = true, .up = true }) == kLeave);
	CHECK(RoomFrom({ .player = true, .inIt = true, .mirrored = true }) == kLeave);
}

TEST("npc seat copies: only the seat's own hold is let go of")
{
	using enum StandInSeat::Act;
	using enum NpcSeatCopy::Grip;
	CHECK(NpcSeatCopy::GripFor(kHold, false) == kTake);
	CHECK(NpcSeatCopy::GripFor(kHold, true) == kKeep);
	CHECK(NpcSeatCopy::GripFor(kFollow, true) == kLetGo);
	CHECK(NpcSeatCopy::GripFor(kFollow, false) == kKeep);  // a kill move's, a grab's: theirs
	CHECK(NpcSeatCopy::GripFor(kEnter, false) == kKeep);   // Puppets::Enter takes it
	CHECK(NpcSeatCopy::GripFor(kStand, true) == kKeep);    // Puppets::StandUp lets go
}
