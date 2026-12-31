#include "Test.h"
#include "SourceTree.h"
#include "game/ArmorFrames.h"
#include "game/RideRules.h"
#include "game/SpawnBook.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <set>
#include <utility>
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
	CHECK(PickSeat(Seat::kGunner, Bit(Seat::kPilot), false) == Seat::kNone);
	CHECK(PickSeat(Seat::kGunner, 0, false) == Seat::kNone);
}

TEST("ride rules: with four players in one bird everybody has a place, and nobody is on the pilot's or the player's")
{
	// Our player at the gun, the quest's pilot, and some of the other seats taken by the quest's own passengers.
	const Bird waiting{ .here = true, .ownQuest = true, .shared = true };
	const auto others = { Seat::kCopilot, Seat::kPassenger, Seat::kSlot1, Seat::kSlot2 };
	for (const bool armor : { false, true }) {
		for (int quests = 0; quests < 16; ++quests) {
			std::uint32_t free = Bit(Seat::kGunner);  // the engine calls it free while our player has not boarded yet
			int           room = 0;
			int           bit = 0;
			for (const auto seat : others) {
				const bool taken = (quests >> bit++) & 1;
				free |= taken ? 0 : Bit(seat);
				room += !taken;
			}
			for (int friends = 0; friends < 3; ++friends) {
				const auto seat = PickSeat(Seat::kGunner, Offered(free, waiting), armor);
				CHECK((seat != Seat::kNone) == (friends < room));
				CHECK(seat != Seat::kGunner && seat != Seat::kPilot);
				if (seat == Seat::kNone) {
					break;
				}
				CHECK((free & Bit(seat)) != 0);
				// No seat without a pose while one with a pose is free, and only one with a pose is the engine's to give.
				const bool posed = std::ranges::any_of(others, [&](Seat a_seat) { return (free & Bit(a_seat)) != 0 && Posed(a_seat, armor); });
				CHECK(Posed(seat, armor) == posed);
				CHECK(AskEngine(seat, Seat::kGunner, armor) == posed);
				free &= ~Bit(seat);
			}
		}
	}
	CHECK(PickSeat(Seat::kGunner, ALL & ~Bit(Seat::kGunner) & ~Bit(Seat::kPassenger) & ~Bit(Seat::kCopilot), false) == Seat::kSlot1);
	CHECK(PickSeat(Seat::kGunner, Bit(Seat::kPassenger) | Bit(Seat::kCopilot), true) == Seat::kPassenger);  // the cockpit last
}

TEST("ride rules: the gunner's seat is a friend's only in their very bird, however new its copy is")
{
	// The rig, 2026-12-22: a friend was aboard before our copy of the bird was placed, and was seated in it 0.3 s after, before the
	// copy was a puppet. Taken for our own quest's bird, it gave them another seat than theirs, and the log the wrong name.
	const Bird copy{ .here = true, .copy = true };
	const Bird waiting{ .here = true, .ownQuest = true };
	const Bird ours{ .here = true, .ourRide = true, .ownQuest = true, .shared = true };
	const Bird flight{ .here = true, .flight = true };
	for (const bool armor : { false, true }) {
		CHECK(PickSeat(Seat::kGunner, Offered(ALL, copy), armor) == Seat::kGunner);
		for (const auto& bird : { waiting, ours, flight }) {
			CHECK(PickSeat(Seat::kGunner, Offered(ALL, bird), armor) == (armor ? Seat::kSlot1 : Seat::kPassenger));
		}
	}
	CHECK(NameOf(copy) == "our copy of theirs");
	CHECK(NameOf(waiting) == "our own quest's");
	CHECK(NameOf(ours) == "the bird our player rides");
	CHECK(NameOf(flight) == "another friend's of the same flight");
	CHECK(AskEngine(Seat::kGunner, Seat::kGunner, false));
}

TEST("ride rules: a friend who only stands at a seat makes room for whom the quest puts there")
{
	const auto rider = [](How a_how, bool a_asked) { return Rider{ .seat = Seat::kSlot1, .how = a_how, .asked = a_asked }; };
	CHECK(MakesRoom(rider(How::kFixed, false), false));
	CHECK(!MakesRoom(rider(How::kFixed, false), true));
	// One the engine was asked to seat may be on its list itself, so that says nothing.
	CHECK(!MakesRoom(rider(How::kFixed, true), false));
	CHECK(!MakesRoom(rider(How::kEngine, true), false));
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

TEST("ride rules: a mission's move waits while our player is in the air on another quest's flight, and only then")
{
	constexpr std::uint32_t MISSION = 0x07000800, HELPER = 0x07000900, OTHER_MOD = 0x08000800;
	constexpr Flight        air{ .aboard = true, .fly = 2 };
	const AliasHold         steel{ .quest = SHADOW_OF_STEEL, .alias = 7, .fill = QuestActors::FILL_CREATED, .running = true, .shared = true, .ride = true };
	const auto              made = [](std::uint32_t a_quest) { return AliasHold{ .quest = a_quest, .fill = QuestActors::FILL_CREATED, .running = true }; };
	const auto              noted = [](std::uint32_t a_quest) { return AliasHold{ .quest = a_quest, .fill = QuestActors::FILL_EXTERNAL, .running = true }; };
	CHECK(OthersFlight(air, std::vector{ steel }, MISSION, true));
	CHECK(OthersFlight(air, std::vector{ made(OTHER_MOD) }, MISSION, true));
	// The mission's own flight may end only by its move: by itself, by another quest of its plugin, or in a bird another quest lent it.
	CHECK(!OthersFlight(air, std::vector{ made(MISSION) }, MISSION, true));
	CHECK(!OthersFlight(air, std::vector{ made(HELPER) }, MISSION, true));
	CHECK(!OthersFlight(air, std::vector{ steel, noted(MISSION) }, MISSION, true));
	// The game's own files hold many stories: there only the quest itself counts.
	CHECK(!OthersFlight(air, std::vector{ steel }, SHADOW_OF_STEEL, false));
	CHECK(OthersFlight(air, std::vector{ steel }, 0x0002BF22, false));
	// A bird no quest can be named for keeps the seat's 30 s. An alias that only notes the last bird names none.
	CHECK(!OthersFlight(air, std::vector<AliasHold>{}, MISSION, true));
	CHECK(!OthersFlight(air, std::vector{ noted(0x01000800) }, MISSION, true));
	// The ride's end lets it go: the bird on the ground or perched, gone, or the player no longer in it.
	for (std::uint8_t fly = 0; fly < 8; ++fly) {
		CHECK(OthersFlight(Flight{ .aboard = true, .fly = fly }, std::vector{ steel }, MISSION, true) == (fly != 0 && fly != 5));
	}
	CHECK(!OthersFlight(Flight{ .aboard = true, .gone = true, .fly = 2 }, std::vector{ steel }, MISSION, true));
	CHECK(!OthersFlight(Flight{ .fly = 2 }, std::vector{ steel }, MISSION, true));
}

TEST("ride rules: a travel has our player off the bird they rode as it was asked for, but not off the mission's own or one boarded since")
{
	constexpr std::uint32_t MISSION = 0x07000800, HELPER = 0x07000900, BIRD = 0x1234, NEXT = 0x5678;
	const auto              held = [](std::uint32_t a_quest) { return std::vector{ AliasHold{ .quest = a_quest, .fill = QuestActors::FILL_CREATED, .running = true } }; };
	const std::vector<AliasHold> nobodys;
	const Leaving                friends{ .bird = BIRD, .mission = MISSION, .friends = true };
	// What the rig had: a friend in a bird of no quest, and a stage's own script moving them to another cell.
	CHECK(GetsOff(friends, BIRD, nobodys, true));
	CHECK(GetsOff(friends, BIRD, held(SHADOW_OF_STEEL), true));
	CHECK(!GetsOff(friends, BIRD, held(MISSION), true));
	CHECK(!GetsOff(friends, BIRD, held(HELPER), true));
	CHECK(GetsOff(friends, BIRD, held(HELPER), false));  // the game's own files hold many stories
	// The script had them board after its move, whether the travel was made by then or not.
	CHECK(!GetsOff(friends, NEXT, nobodys, true));
	CHECK(!GetsOff(Leaving{ .mission = MISSION, .friends = true }, NEXT, nobodys, true));
	CHECK(!GetsOff(friends, 0, nobodys, true));
	// Their own mission: a bird no quest can be named for may be its script's.
	const Leaving own{ .bird = BIRD, .mission = MISSION };
	CHECK(!GetsOff(own, BIRD, nobodys, true));
	CHECK(GetsOff(own, BIRD, held(SHADOW_OF_STEEL), true));
	// Our own move to a friend, by the key or after a scene's landing: off any, the mission's too.
	CHECK(GetsOff(Leaving{ .toFriend = true }, BIRD, held(MISSION), true));
	CHECK(!GetsOff(Leaving{ .toFriend = true }, 0, nobodys, true));
}

TEST("ride rules: every travel of a mission's script and of ours to a friend is said ahead, and seen to before the engine makes it")
{
	const auto code = [](const char* a_file) { return SourceTree::CodeOnly(SourceTree::Read(a_file)); };
	const auto natives = code("src/game/StoryNatives.cpp"), party = code("src/game/Party.cpp"), start = code("src/game/LoadStart.cpp");
	CHECK(natives.contains("Rides::ScriptMoves(caller.quest, friends);"));
	// The coc and the cow go to the console in one place (LoadThenMove), and the travel is said right before it.
	const auto count = [&](std::string_view a_text) {
		std::size_t n = 0;
		for (auto at = party.find(a_text); at != std::string::npos; at = party.find(a_text, at + 1)) {
			++n;
		}
		return n;
	};
	CHECK(count("Rides::WeTravel();") == 1);
	CHECK(count("ConsoleQueue::Run(a_command);") == 1);
	const auto said = party.find("Rides::WeTravel();"), run = party.find("ConsoleQueue::Run(a_command);");
	CHECK(said != std::string::npos && said < run && run - said < 100);
	const auto off = start.find("Rides::BeforeTravel();");
	CHECK(off != std::string::npos && off < start.find("sender.Frame(queued)"));
}

TEST("ride rules: our player's E on a friend in a bird is for the bird on the ground, and for nothing in the air")
{
	constexpr Flight none, landed{ .aboard = true }, perched{ .aboard = true, .fly = 5 }, air{ .aboard = true, .fly = 2 }, wreck{ .aboard = true, .gone = true };
	CHECK(PressOn(none, none) == Press::kFriend);  // both on foot: the trade, as anywhere
	// Aboard, with a friend before the crosshair: off the bird as soon as it stands, whether the friend is in it or beside it.
	CHECK(PressOn(landed, landed) == Press::kBird);
	CHECK(PressOn(perched, none) == Press::kBird);
	CHECK(PressOn(air, air) == Press::kNothing);
	CHECK(PressOn(air, none) == Press::kNothing);
	CHECK(PressOn(landed, air) == Press::kBird);  // ours is the one that counts
	// On foot, and the friend sits in the bird our player wants to board.
	CHECK(PressOn(none, perched) == Press::kBird);
	CHECK(PressOn(none, air) == Press::kNothing);
	CHECK(PressOn(none, wreck) == Press::kFriend);
}

TEST("ride rules: a kill that is only a down leaves our player in the seat, a real one and a dead bird do not")
{
	constexpr Flight none, landed{ .aboard = true }, air{ .aboard = true, .fly = 2 }, wreck{ .aboard = true, .gone = true };
	CHECK(RideRules::KeepsSeat(air, false));
	CHECK(RideRules::KeepsSeat(landed, false));
	CHECK(!RideRules::KeepsSeat(air, true));
	CHECK(!RideRules::KeepsSeat(wreck, false));
	CHECK(!RideRules::KeepsSeat(none, false));
}

TEST("ride rules: every move of our player by SetPosition that may find them in a seat has them off it first")
{
	const auto code = [](const char* a_file) { return SourceTree::CodeOnly(SourceTree::Read(a_file)); };
	const auto offBefore = [](const std::string& a_code, std::string_view a_move) {
		const auto at = a_code.find(a_move);
		const auto off = a_code.rfind("Rides::GetOurPlayerOff();", at);
		return at != std::string::npos && off != std::string::npos && at - off < 400;
	};
	const auto party = code("src/game/Party.cpp"), spots = code("src/game/SafeSpots.cpp");
	CHECK(offBefore(party, "player->SetPosition(to, true);"));
	CHECK(offBefore(party, "player->SetPosition(position, true);"));
	CHECK(offBefore(spots, "a_player->SetPosition({ to.x, to.y, to.z + 10.0f }, true);"));
	// Everybody down: who sits in a bird gets up in it.
	CHECK(code("src/game/Downed.cpp").contains("a_msg.spot && !rides && place"));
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
	CHECK(Worth(copy) == Worth(Bird{ .here = true, .ourRide = true, .ownQuest = true, .shared = true }));
	copy.here = false;
	CHECK(Worth(copy) == 0);
}

TEST("ride rules: another friend's bird of the same flight is the last one for them, and only near where they are")
{
	auto own = Here();
	own.copy = true;
	auto waiting = Here(200.0f);
	waiting.ownQuest = waiting.shared = true;
	auto flight = Here(100.0f);
	flight.flight = true;
	CHECK(Better(own, flight) && !Better(flight, own));
	CHECK(Better(waiting, flight) && !Better(flight, waiting));  // still at the pad while the other flies off
	CHECK(Better(flight, Bird{}) && !Better(Bird{}, flight));
	// At the edge the one they are in may be a little farther.
	for (auto bird : { flight, waiting }) {
		const float range = bird.flight ? FLIGHT_RANGE : PAD_RANGE;
		bird.apart = range + EDGE / 2.0f;
		CHECK(Worth(bird) == 0);
		bird.in = true;
		CHECK(Worth(bird) > 0);
		bird.apart = range + EDGE + 1.0f;
		CHECK(Worth(bird) == 0);
	}
	// Of two such birds the one they are in, else the nearer.
	auto nearer = flight;
	nearer.apart = 50.0f;
	CHECK(Better(nearer, flight));
	flight.in = true;
	CHECK(Better(flight, nearer) && !Better(nearer, flight));

	const Protocol::Ride a{ .playerId = 2, .seat = Seat::kGunner, .vehicle = 0xFFB07101, .quest = SHADOW_OF_STEEL, .alias = 7 };
	auto                 b = a;
	b.playerId = 3;
	b.vehicle = 0xFFB07102;
	CHECK(SameFlight(a, b));
	b.alias = 8;
	CHECK(!SameFlight(a, b));
	CHECK(!SameFlight(Protocol::Ride{}, Protocol::Ride{}));  // birds no quest holds

	// Aboard one bird: the same alias, or the same bird by name. Never one who rides nothing.
	CHECK(!Protocol::RideTogether(a, b));
	b.alias = a.alias;
	CHECK(Protocol::RideTogether(a, b));
	b.quest = 0, b.alias = 0;
	CHECK(!Protocol::RideTogether(a, b));
	b.vehicle = a.vehicle;
	CHECK(Protocol::RideTogether(a, b));
	b.seat = Seat::kNone;
	CHECK(!Protocol::RideTogether(a, b));
	CHECK(!Protocol::RideTogether(Protocol::Ride{ .seat = Seat::kGunner }, Protocol::Ride{ .seat = Seat::kGunner }));
}

namespace
{
	// What a player sees who rides none of the birds of one flight: the copies here by the spawns' own rules, and the bird each
	// friend is shown in.
	struct Watcher
	{
		struct One
		{
			float at = 0.0f;  // where their bird is, along the way
			bool  placed = false;
			int   in = -1;  // whose bird their stand-in is in
			int   changes = 0;
		};
		std::vector<One> friends;

		static constexpr std::uint32_t Id(std::size_t a_index) { return 0xFFB07101 + static_cast<std::uint32_t>(a_index); }

		void Step()
		{
			for (std::size_t i = 0; i < friends.size(); ++i) {
				auto&                   mine = friends[i];
				SpawnBook::VehicleFacts facts{ .vehicle = true };
				facts.ridden = std::ranges::any_of(friends, [&](const One& a_one) { return a_one.in == static_cast<int>(i); });
				for (std::size_t j = 0; j < friends.size(); ++j) {
					if (j != i && SpawnBook::VehicleCounts(false, friends[j].placed, Id(j), Id(i), mine.placed)) {
						const float off = std::abs(friends[j].at - mine.at);
						facts.nearest = std::min(facts.nearest.value_or(off), off);
					}
				}
				mine.placed = SpawnBook::VehicleWhy(facts, mine.placed) == SpawnBook::VehicleKeep::kFree;
			}
			for (std::size_t i = 0; i < friends.size(); ++i) {
				Bird best;
				int  in = -1;
				for (std::size_t j = 0; j < friends.size(); ++j) {
					const Bird bird{ .here = friends[j].placed, .copy = j == i, .flight = j != i, .in = friends[i].in == static_cast<int>(j), .apart = std::abs(friends[j].at - friends[i].at) };
					if (Better(bird, best)) {
						best = bird;
						in = static_cast<int>(j);
					}
				}
				friends[i].changes += friends[i].in != -1 && friends[i].in != in;
				friends[i].in = in;
			}
		}
	};
}

TEST("ride rules: who only watches sees every friend of one flight in a bird, with three players and with four")
{
	for (const std::size_t count : { 2u, 3u }) {
		Watcher watcher;
		watcher.friends.resize(count);
		for (std::size_t i = 0; i < count; ++i) {
			watcher.friends[i].at = -600.0f * static_cast<float>(i);
		}
		for (int i = 0; i < 100; ++i) {
			watcher.Step();
			for (const auto& one : watcher.friends) {
				CHECK(one.in == 0);  // all in the first one's
				CHECK(one.changes == 0);
			}
		}
		CHECK(!watcher.friends[1].placed);
	}
}

TEST("ride rules: as the birds of one flight drift apart and together again, each friend changes over once at most")
{
	for (const std::size_t count : { 2u, 3u }) {
		Watcher watcher;
		watcher.friends.resize(count);
		// To and fro over both edges of the clearance, small and wide, then far apart and together again.
		for (int i = 0; i < 6000; ++i) {
			const float t = static_cast<float>(i) * 0.01f;
			const float apart = i < 2000 ? 1900.0f + 300.0f * std::sin(t * 3.0f) : i < 4000 ? 1000.0f + 900.0f * std::sin(t) : 4000.0f + 4000.0f * std::sin(t);
			for (std::size_t j = 0; j < count; ++j) {
				watcher.friends[j].at = -apart * static_cast<float>(j);
			}
			watcher.Step();
			for (const auto& one : watcher.friends) {
				CHECK(one.in != -1);
			}
		}
		for (std::size_t j = 0; j < count; ++j) {
			CHECK(watcher.friends[j].changes <= 1);
			CHECK(watcher.friends[j].in == static_cast<int>(j));  // in their own by the end
		}
	}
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

TEST("ride rules: the tries belong to one stand-in in one bird")
{
	constexpr Who one{ 0xFF001234, 1 };
	constexpr Who pad{ 0xFF000042, 2 };
	constexpr Who copy{ 0xFF000043, 3 };
	const auto    now = Tries::Clock::time_point{} + 1h;
	Tries         tries;
	const auto    choose = [&](Tries::Clock::time_point a_now) {
		auto facts = Riding();
		facts.tries = tries.count;
		facts.sinceTry = a_now - tries.at;
		return Choose(facts);
	};
	tries.For(one, pad);
	for (int i = 0; i < MAX_TRIES; ++i) {
		CHECK(choose(now + i * TRY_EVERY) == Act::kSeat);
		tries.Tried(now + i * TRY_EVERY);
	}
	tries.For(one, pad);
	CHECK(choose(now + 1h) == Act::kHide);  // the bird at the pad does not take it
	tries.For(one, {});
	CHECK(tries.count == MAX_TRIES);  // a moment with no bird is no other bird
	tries.For(one, copy);
	CHECK(choose(now + MAX_TRIES * TRY_EVERY) == Act::kSeat);  // their own bird's copy gets its own tries, at once
	tries.Tried(now + 2h);
	tries.For(one, copy);
	CHECK(tries.count == 1);
	tries.For({ one.id, one.handle + 1 }, copy);
	CHECK(tries.count == 0);
	// Seated long enough, the ones before are forgotten.
	tries.Tried(now);
	tries.Sits(now + SETTLED);
	CHECK(tries.count == 1);
	tries.Sits(now + SETTLED + 1s);
	CHECK(tries.count == 0);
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
	// Another friend's bird till their own is placed and drawn, some seconds after there is room for it.
	CHECK(FLIGHT_RANGE > SpawnBook::VEHICLE_CLEARANCE + SpawnBook::VEHICLE_MARGIN + 1500.0f);
}

namespace
{
	// A stand-in as the engine would hold it: what is taken of it now, and what the engine agrees to.
	struct FakeBody
	{
		bool engine = true;
		bool fix = true;
		bool ownKeyword = false;

		bool keyword = ownKeyword;
		bool held = false;
		bool resting = false;
		bool interacting = false;
		bool fixedOn = false;
		bool carried = false;
		bool drawn = true;

		bool GiveKeyword()
		{
			const bool give = !keyword;
			keyword = true;
			return give;
		}
		void TakeKeyword() { keyword = false; }
		void Hold(bool a_hold) { held = a_hold; }
		bool Engine()
		{
			interacting = true;  // a refused way in leaves its interaction behind too
			drawn = true;        // it takes the rider into the sky cell, and what comes in there is drawn
			return engine;
		}
		void LeaveEngine() { interacting = false; }
		void Rest(bool a_rest) { resting = a_rest; }
		bool Fix() { return fixedOn = fix; }
		void Unfix() { fixedOn = false; }
		void Carry(bool a_carry)
		{
			carried = a_carry;
			drawn = true;  // into the sky cell or out of it, as above
		}
		void Cull() { drawn = false; }

		bool Untouched() const { return keyword == ownKeyword && !held && !resting && !interacting && !fixedOn && !carried; }
	};

	constexpr Who STAND_IN{ 0xFF001234, 0x00100001 };
	constexpr Who BIRD{ 0xFF000042, 0x00200002 };
	constexpr Who OTHER_BIRD{ 0xFF000043, 0x00200003 };

	Rider AtPassenger(const Who& a_who = STAND_IN) { return { .who = a_who, .bird = BIRD, .seat = Seat::kPassenger }; }
}

TEST("ride book: every way in and out of a seat leaves nothing behind on the stand-in")
{
	for (int bits = 0; bits < 32; ++bits) {
		const bool tryEngine = bits & 1;
		const bool tryFixed = bits & 2;
		const bool own = bits & 16;
		FakeBody   body{ .engine = (bits & 4) != 0, .fix = (bits & 8) != 0, .ownKeyword = own, .keyword = own };
		SeatBook   book;
		const auto how = book.Sit(AtPassenger(), body, tryEngine, tryFixed);
		const auto want = tryEngine && body.engine ? How::kEngine : tryFixed && body.fix ? How::kFixed : How::kNot;
		CHECK(how == want);
		CHECK(book.Holds(BIRD) == (want != How::kNot));
		if (want == How::kNot) {
			CHECK(body.Untouched());  // held, it would stand where the last try left it once its friend gets off
			CHECK(book.Empty());
			CHECK(!book.Out(STAND_IN, body));
		} else {
			CHECK(body.held && body.keyword);
			CHECK(body.interacting == (want == How::kEngine));
			CHECK(body.fixedOn == (want == How::kFixed) && body.resting == body.fixedOn && body.carried == body.fixedOn);
			CHECK(book.Taken(BIRD, Seat::kPassenger) && !book.Taken(BIRD, Seat::kCopilot) && !book.Taken(OTHER_BIRD, Seat::kPassenger));
			const auto was = book.Out(STAND_IN, body);
			CHECK(was && was->how == want);
		}
		CHECK(body.Untouched());
		CHECK(book.Empty());
	}
}

TEST("ride book: five refused tries, and the friend who gets off is followed again")
{
	FakeBody body{ .engine = false, .fix = false };
	SeatBook book;
	auto     facts = Riding();
	facts.sinceTry = TRY_EVERY;
	while (Choose(facts) == Act::kSeat) {
		CHECK(book.Sit(AtPassenger(), body, true, true) == How::kNot);
		++facts.tries;
	}
	CHECK(facts.tries == MAX_TRIES);
	facts.rides = false;
	facts.in = book.Find(STAND_IN) != nullptr;
	CHECK(Choose(facts) == Act::kFollow);
	CHECK(!body.held);
}

TEST("ride book: a stand-in given a gone one's form ID is neither seated nor hidden")
{
	const Who next{ STAND_IN.id, STAND_IN.handle + 1 };
	for (const bool engine : { true, false }) {
		FakeBody body{ .engine = engine };
		SeatBook book;
		book.Sit(AtPassenger(), body, true, true);
		book.Hide(STAND_IN);  // then the game takes it away under us: nobody calls Out
		CHECK(book.Hidden(STAND_IN) && !book.Hidden(next));
		CHECK(book.BirdOf(STAND_IN) == (book.Holds(BIRD) ? BIRD : Who{}));
		CHECK(book.BirdOf(next) == Who{});
		CHECK(book.Holds(BIRD));  // asking drops nobody
		CHECK(!book.Find(next));
		CHECK(!book.Holds(BIRD));
		CHECK(!book.Show(next));
		CHECK(book.Empty());
	}
}

TEST("ride book: one the game took away keeps no seat, and the others keep theirs")
{
	const Who other{ 0xFF005678, 0x00300003 };
	FakeBody  body;
	SeatBook  book;
	book.Sit(AtPassenger(), body, true, true);
	book.Hide(STAND_IN);
	auto copilot = AtPassenger(other);
	copilot.seat = Seat::kCopilot;
	book.Sit(copilot, body, true, true);
	book.Hide(other);
	book.Sweep([&](const Who& a_who) { return a_who == other; });
	CHECK(!book.Taken(BIRD, Seat::kPassenger) && book.Taken(BIRD, Seat::kCopilot));
	CHECK(!book.Hidden(STAND_IN) && book.Hidden(other));
	book.Sweep([](const Who&) { return false; });
	CHECK(book.Empty());
}

namespace
{
	// One frame of the engine for a bird in flight and one rider, along one axis. Each actor has a job, and the jobs of one lot run in any
	// order (+DB9C00, +DB9CA0): here the rider's always comes first, the worst there is. A rider with an interaction, or that
	// follows somebody, is in the second lot (+DBCE90). The seat's node is hung by a queued task, after the main thread's turn, and has the
	// bird's place from the bird's next update on.
	struct FlownRide
	{
		static constexpr float SPEED = 25.0f;

		float bird = 1000.0f;
		float node = 787.0f;  // where the bird was when the node was made
		float rider = 0.0f;   // where the rider is drawn
		int   hungIn = 0;     // frames until the node is there
		bool  queued = false;  // seated after this frame's lots were made: in the first one still

		void UpdateRider(const FakeBody& a_body)
		{
			if ((a_body.fixedOn || a_body.interacting) && hungIn <= 0) {
				rider = node;
			}
		}

		void Frame(const FakeBody& a_body)
		{
			const bool second = (a_body.interacting || a_body.carried) && !std::exchange(queued, false);
			if (!second) {
				UpdateRider(a_body);
			}
			bird += SPEED;
			if (hungIn <= 0) {
				node = bird;
			}
			if (second) {
				UpdateRider(a_body);
			}
			--hungIn;
		}

		std::optional<float> Off() const { return hungIn < 0 ? std::optional{ std::abs(rider - node) } : std::nullopt; }
	};
}

TEST("ride book: in flight a rider is updated after its bird, seated or fixed, so it is never a frame behind")
{
	for (const bool engine : { true, false }) {
		FakeBody body{ .engine = engine };
		SeatBook book;
		FlownRide   flight;
		book.Sit(AtPassenger(), body, engine, true);
		flight.Frame(body);
		for (int frame = 0; frame < 100; ++frame) {
			flight.Frame(body);
			CHECK(flight.Off() == 0.0f);
		}
		if (!engine) {
			body.carried = false;  // in its bird's lot it is one step of the bird off: what the lane measured
			flight.Frame(body);
			CHECK(flight.Off() == FlownRide::SPEED);
		}
	}
}

TEST("ride book: one seated in flight is not drawn where it was before, though the engine draws what it takes into the sky cell")
{
	for (int bits = 0; bits < 8; ++bits) {
		FakeBody body{ .engine = (bits & 1) != 0, .fix = (bits & 2) != 0, .drawn = false };
		SeatBook book;
		book.Sit(AtPassenger(), body, (bits & 4) != 0, true, true);
		CHECK(!body.drawn);
		CHECK(book.Hidden(STAND_IN));
	}
	FakeBody body;
	SeatBook book;
	book.Sit(AtPassenger(), body, true, true);  // a dev command's rider, which nothing would show again
	CHECK(body.drawn && !book.Hidden(STAND_IN));
}

TEST("ride rules: a rider goes into the sky cell and out of it with its bird, so no border leaves it a frame behind")
{
	CHECK(MoveWith(false, false) == CellMove::kStay);
	CHECK(MoveWith(true, true) == CellMove::kStay);
	CHECK(MoveWith(true, false) == CellMove::kIntoSky);
	CHECK(MoveWith(false, true) == CellMove::kOutOfSky);

	// 1000 frames over the land's cells of 4096 units. A rider in one of those is moved at each border, and left out of that frame's updates.
	for (const bool follows : { true, false }) {
		constexpr int BORDERS = 6;
		FakeBody      body{ .engine = false };
		SeatBook      book;
		FlownRide        flight;
		book.Sit(AtPassenger(), body, false, true);
		flight.Frame(body);
		bool sky = false;
		int  behind = 0;
		for (int frame = 0; frame < 1000; ++frame) {
			sky = sky || (follows && MoveWith(true, sky) == CellMove::kIntoSky);
			const auto cell = static_cast<int>(flight.rider) / 4096;
			const auto before = flight.rider;
			flight.Frame(body);
			if (!sky && static_cast<int>(flight.rider) / 4096 != cell) {
				flight.rider = before;
				++behind;
				CHECK(flight.Off() == FlownRide::SPEED);
				flight.Frame(body);  // and in the next frame it is on its seat again
			}
			CHECK(flight.Off() == 0.0f);
		}
		CHECK(behind == (follows ? 0 : BORDERS));
	}
}

TEST("ride rules: a rider is drawn, and measured, from the frame it is on its seat")
{
	for (int bits = 0; bits < 8; ++bits) {
		const int  hungIn = bits >> 1;
		const bool queued = bits & 1;
		const bool beside = queued && hungIn == 0;  // for one frame on the node's place from before the bird moved on
		FakeBody   body;
		SeatBook   book;
		FlownRide     flight{ .hungIn = hungIn, .queued = queued };
		book.Sit(AtPassenger(), body, true, true);
		auto& rider = *book.Find(STAND_IN);
		int   settled = 0;
		for (int frame = 0; frame < 20; ++frame) {
			const auto off = flight.Off();
			settled += Settle(rider, off);
			if (rider.settled) {
				CHECK(off && *off <= Gap::OFF);
			}
			flight.Frame(body);
		}
		CHECK(settled == 1 && rider.settled);
		CHECK(rider.waited == hungIn + 1 + beside);
		CHECK((rider.first > 200.0f) == beside);
	}
}

TEST("ride rules: a rider that never gets to its seat is drawn all the same half a second later, and its gap counts")
{
	auto rider = AtPassenger();
	for (int frame = 1; frame < SETTLE_FRAMES; ++frame) {
		CHECK(!Settle(rider, 213.7f) && !rider.settled);
	}
	CHECK(Settle(rider, 213.7f) && rider.settled);
	CHECK(rider.first == 213.7f);
	CHECK(!Settle(rider, 213.7f));
	auto nodeless = AtPassenger();
	for (int frame = 0; frame < SETTLE_FRAMES; ++frame) {
		Settle(nodeless, std::nullopt);
	}
	CHECK(nodeless.settled);
}

namespace
{
	// One stand-in whose friend rides, and its switch into power armor, a frame every 10 ms.
	struct ArmorRun
	{
		using Clock = std::chrono::steady_clock;

		// When the switch-in is due, when it could run (none: it never does), and how long the new 3D takes.
		std::chrono::milliseconds                due{};
		std::optional<std::chrono::milliseconds> able;
		std::chrono::milliseconds                skeleton = 30ms;

		std::vector<std::chrono::milliseconds> seated;
		std::vector<std::chrono::milliseconds> left;
		std::optional<std::chrono::milliseconds> switched;
		bool                                   sat = false;   // in a seat as it was switched in
		bool                                   shown = false;  // drawn while in no seat
		FakeBody                               body;
		SeatBook                               book;

		void Run(std::chrono::milliseconds a_for)
		{
			ArmorWait wait;
			for (auto now = 0ms; now < a_for; now += 10ms) {
				auto armor = now < due ? Armor::kNone : !switched ? Armor::kDue : now - *switched < skeleton ? Armor::kUnderWay : Armor::kNone;
				if (armor == Armor::kDue && able && now >= *able) {
					if (book.LeaveForArmor(STAND_IN, body)) {
						left.push_back(now);
						wait.Restart();
						shown |= body.drawn || !book.Hidden(STAND_IN);
					} else {
						sat |= book.Find(STAND_IN) != nullptr || body.interacting;
						switched = now;
						armor = Armor::kUnderWay;
					}
				}
				auto facts = Riding();
				facts.in = facts.right = book.Find(STAND_IN) != nullptr;
				facts.armor = armor;
				facts.waited = wait.Waited(STAND_IN, armor == Armor::kDue, Clock::time_point{} + 1h + now);
				if (Choose(facts) == Act::kSeat) {
					book.Sit(AtPassenger(), body, true, true, true);
					seated.push_back(now);
				}
			}
		}
	};
}

TEST("ride rules: a friend in power armor is seated after the switch-in, not before it")
{
	// The rig, 2026-12-23: ready for a seat 256 ms before the switch-in could run.
	ArmorRun run{ .able = 260ms };
	run.Run(20s);
	CHECK(run.switched == 260ms && !run.sat);
	CHECK(run.left.empty());
	CHECK(run.seated == std::vector{ 290ms });  // the new 3D is there

	// Switched in, it waits for that 3D however long it takes: one that never comes has the stand-in placed again.
	ArmorRun slow{ .able = 260ms, .skeleton = 30s };
	slow.Run(20s);
	CHECK(slow.seated.empty());
}

TEST("ride rules: a switch-in that never comes keeps nobody from a seat for good")
{
	ArmorRun run;
	run.Run(20s);
	CHECK(run.seated == std::vector{ std::chrono::milliseconds{ ARMOR_WAIT } });
	CHECK(run.left.empty());
	// The switch-in has had all its tries by then.
	CHECK(ARMOR_WAIT > ArmorFrames::DRESS_SETTLE + ArmorFrames::PICK_WAIT + ArmorFrames::MAX_SWITCH_TRIES * ArmorFrames::SWITCH_RETRY);
}

TEST("ride rules: a switch-in that comes in flight finds the stand-in out of its seat, and it is seated again after")
{
	// The friend's armor heard of 5 s into the ride, and one that comes after the wait is over.
	for (auto run : { ArmorRun{ .due = 5s, .able = 6s }, ArmorRun{ .able = 15s } }) {
		run.Run(30s);
		CHECK(!run.sat && !run.shown);
		CHECK(run.left == std::vector{ *run.able });
		CHECK(run.switched == *run.able + 10ms);  // a frame later
		CHECK(run.seated == (std::vector{ run.due == 0ms ? std::chrono::milliseconds{ ARMOR_WAIT } : 0ms, *run.able + 40ms }));
		CHECK(run.book.Find(STAND_IN) && run.body.interacting);
	}
}

TEST("ride rules: the wait for a switch-in is one stand-in's, and begins again once it has left its seat")
{
	const Who  next{ STAND_IN.id, STAND_IN.handle + 1 };
	const auto now = ArmorWait::Clock::time_point{} + 1h;
	ArmorWait  wait;
	CHECK(wait.Waited(STAND_IN, true, now) == 0s);
	CHECK(wait.Waited(STAND_IN, true, now + 4s) == 4s);
	CHECK(wait.Waited(next, true, now + 5s) == 0s);
	CHECK(wait.Waited(next, true, now + 7s) == 2s);
	CHECK(wait.Waited(next, false, now + 8s) == 0s);
	CHECK(wait.Waited(next, true, now + 9s) == 0s);
	wait.Restart();
	CHECK(wait.Waited(next, true, now + 12s) == 0s);
}

TEST("ride rules: a rider far off its seat for ten frames strays, one a frame behind or with a bird being rebuilt does not")
{
	auto rider = AtPassenger();
	for (int frame = 0; frame < 2 * ASTRAY_FRAMES; ++frame) {
		CHECK(!Strays(rider, 5000.0f));  // not on its seat yet: Settle's
	}
	rider.settled = true;
	for (int frame = 0; frame < 1000; ++frame) {
		CHECK(!Strays(rider, 2.0f * FlownRide::SPEED));  // a frame behind at every border, at half the frame rate
	}
	for (int frame = 0; frame < 1000; ++frame) {
		CHECK(!Strays(rider, std::nullopt));  // the bird has no 3D
	}
	// One frame of a wild place, as where a new node was made, then on it again.
	for (int frame = 0; frame < 100; ++frame) {
		CHECK(!Strays(rider, frame % 2 == 0 ? 50000.0f : 0.0f));
		CHECK(!Strays(rider, frame % 2 == 0 ? std::optional{ 50000.0f } : std::nullopt));
		Strays(rider, 0.0f);
	}
	for (int frame = 1; frame < ASTRAY_FRAMES; ++frame) {
		CHECK(!Strays(rider, 34534.0f));
	}
	CHECK(Strays(rider, 34534.0f));

	auto facts = Riding();
	facts.in = facts.right = true;
	CHECK(Choose(facts) == Act::kKeep);
	facts.strays = true;  // the engine still names the bird as what it sits in
	CHECK(Choose(facts) == Act::kLeave);
}

TEST("ride rules: a seat strayed off is given again five times, unless one has held for a minute")
{
	const auto start = Tries::Clock::time_point{} + 1h;
	for (const auto held : { std::chrono::seconds{ 7 }, std::chrono::seconds{ 70 } }) {
		Tries tries;
		int   seatings = 0;
		auto  now = start;
		tries.For(STAND_IN, BIRD);
		for (int i = 0; i < 20; ++i, now += 2s) {
			auto facts = Riding();
			facts.tries = tries.count;
			facts.lost = tries.lost;
			facts.sinceTry = now - tries.at;
			if (Choose(facts) != Act::kSeat) {
				continue;
			}
			++seatings;
			tries.Tried(now);
			now += held;
			tries.Sits(now);
			tries.Lost();
		}
		CHECK(seatings == (held > LOST_FORGOTTEN ? 20 : MAX_LOST));
		tries.For(STAND_IN, OTHER_BIRD);
		CHECK(tries.lost == 0);
	}
}
