#include "Test.h"
#include "game/RideRules.h"
#include "game/SpawnBook.h"

#include <set>
#include <vector>

// A friend riding a vertibird: the seat their stand-in takes, the bird of ours it takes it in, and when.
namespace
{
	using namespace RideRules;
	using namespace std::chrono_literals;

	constexpr std::uint32_t ALL = Bit(Seat::kGunner) | Bit(Seat::kPilot) | Bit(Seat::kCopilot) | Bit(Seat::kPassenger) | Bit(Seat::kSlot1) | Bit(Seat::kSlot2);
	constexpr std::uint32_t SHADOW_OF_STEEL = 0x0002BF21;

	Bird Here(float a_apart = 0.0f) { return { .here = true, .apart = a_apart }; }
	Facts Riding() { return { .rides = true, .bird = true, .ready = true, .seat = true }; }
}

TEST("ride rules: every seat has one keyword and one node of its own")
{
	std::set<std::uint32_t>    keywords;
	std::set<std::string_view> nodes;
	for (const auto& info : SEATS) {
		CHECK(keywords.insert(info.keyword).second);
		CHECK(nodes.insert(info.node).second);
		CHECK(InfoOf(info.seat) == &info);
		CHECK(InfoOfKeyword(info.keyword) == &info);
	}
	CHECK(SEATS.size() == Protocol::MAX_RIDE_SEAT);
	CHECK(InfoOf(Seat::kNone) == nullptr);
	CHECK(InfoOfKeyword(0) == nullptr);
}

TEST("ride rules: a friend sits where they sit in their game, else where a body like theirs has a pose")
{
	CHECK(PickSeat(Seat::kGunner, ALL, false) == Seat::kGunner);
	CHECK(PickSeat(Seat::kGunner, ALL & ~Bit(Seat::kGunner), false) == Seat::kPassenger);
	CHECK(PickSeat(Seat::kGunner, Bit(Seat::kCopilot) | Bit(Seat::kSlot1), false) == Seat::kCopilot);
	CHECK(PickSeat(Seat::kGunner, ALL & ~Bit(Seat::kGunner), true) == Seat::kSlot1);
	CHECK(PickSeat(Seat::kGunner, Bit(Seat::kSlot2) | Bit(Seat::kPassenger), true) == Seat::kSlot2);
	CHECK(PickSeat(Seat::kGunner, Bit(Seat::kSlot1) | Bit(Seat::kPilot), false) == Seat::kNone);  // no pose for them there
	CHECK(PickSeat(Seat::kGunner, 0, false) == Seat::kNone);
}

TEST("ride rules: the alias that names the bird is the ride's own, whatever else took hold of it")
{
	const AliasHold ride{ .quest = SHADOW_OF_STEEL, .alias = 7, .fill = QuestActors::FILL_CREATED, .running = true, .shared = true, .ride = true };
	const AliasHold created{ .quest = 0x100, .alias = 1, .fill = QuestActors::FILL_CREATED, .running = true };
	const AliasHold external{ .quest = 0x99, .alias = 0, .fill = QuestActors::FILL_EXTERNAL, .running = true, .shared = true };
	const AliasHold stopped{ .quest = 0x98, .alias = 0, .fill = QuestActors::FILL_CREATED, .shared = true };
	CHECK(PickAlias(std::vector{ external, created, ride })->quest == SHADOW_OF_STEEL);
	CHECK(PickAlias(std::vector{ external, created, stopped })->quest == 0x100);
	CHECK(!PickAlias(std::vector{ external, stopped }));
	CHECK(!PickAlias(std::vector<AliasHold>{}));
	// Equals go by their ids, so every game picks the same.
	auto other = created;
	other.quest = 0x90;
	CHECK(PickAlias(std::vector{ created, other })->quest == 0x90);
	CHECK(PickAlias(std::vector{ other, created })->quest == 0x90);
}

TEST("ride rules: together in the bird our player rides, else in their own, else in ours while it stands at the same pad")
{
	auto ours = Here(90000.0f);
	ours.ourRide = ours.ownQuest = ours.shared = true;
	auto copy = Here();
	copy.copy = true;
	auto waiting = Here(200.0f);
	waiting.ownQuest = waiting.shared = true;
	CHECK(Worth(ours) > Worth(copy));
	CHECK(Worth(copy) > Worth(waiting));
	CHECK(Worth(waiting) > 0);
	auto gone = waiting;
	gone.apart = PAD_RANGE + 1.0f;
	CHECK(Worth(gone) == 0);
	// Our player rides a bird of a quest the session does not share: it's another flight.
	ours.shared = false;
	CHECK(Worth(ours) == 0);
	// Our player got into the friend's very bird.
	copy.ourRide = true;
	CHECK(Worth(copy) == 3);
	copy.here = false;
	CHECK(Worth(copy) == 0);
}

TEST("ride rules: a friend who rides is in a seat or not drawn, never following their states")
{
	CHECK(Choose({}) == Act::kFollow);
	CHECK(Choose(Riding()) == Act::kSeat);
	for (int i = 0; i < 32; ++i) {
		const Facts facts{ .rides = true, .bird = (i & 1) != 0, .ready = (i & 2) != 0, .seat = (i & 4) != 0, .in = (i & 8) != 0, .right = (i & 16) != 0 };
		CHECK(Choose(facts) != Act::kFollow);
	}
	auto facts = Riding();
	facts.bird = false;
	CHECK(Choose(facts) == Act::kHide);
	facts = Riding();
	facts.ready = false;
	CHECK(Choose(facts) == Act::kHide);
}

TEST("ride rules: a seat that does not take is tried again a second later, five times in all")
{
	auto facts = Riding();
	facts.tries = 1;
	CHECK(Choose(facts) == Act::kHide);
	facts.sinceTry = TRY_EVERY;
	CHECK(Choose(facts) == Act::kSeat);
	facts.tries = MAX_TRIES;
	facts.sinceTry = 1h;
	CHECK(Choose(facts) == Act::kHide);
}

TEST("ride rules: in the seat it stays till they get off or the bird is another")
{
	auto facts = Riding();
	facts.in = facts.right = true;
	facts.seat = false;  // its own, so not free
	CHECK(Choose(facts) == Act::kKeep);
	facts.right = false;
	CHECK(Choose(facts) == Act::kLeave);
	facts.right = true;
	facts.bird = false;
	CHECK(Choose(facts) == Act::kLeave);
	facts.bird = true;
	facts.rides = false;
	CHECK(Choose(facts) == Act::kLeave);
}

TEST("ride rules: the gap from the seat counts every frame")
{
	Gap gap;
	CHECK(gap.Mean() == 0.0);
	gap.Add(0.5f);
	gap.Add(3.5f);
	CHECK(gap.frames == 2);
	CHECK(gap.off == 1);
	CHECK(gap.worst == 3.5f);
	CHECK(gap.Mean() == 2.0);
}

TEST("ride rules: our waiting bird stands for theirs until a copy of theirs may stand beside it")
{
	CHECK(PAD_RANGE > SpawnBook::VEHICLE_CLEARANCE + SpawnBook::VEHICLE_MARGIN);
}
