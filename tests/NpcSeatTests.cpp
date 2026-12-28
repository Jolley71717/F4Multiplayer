// An NPC in furniture, in the other games: the message, what the server takes, keeps and tells a joiner (common/NpcSeats.h),
// and when a game tells of one and seats its copy (src/game/NpcSeatRules.h).

#include "ServerFixture.h"

#include "NpcSeats.h"
#include "game/NpcSeatRules.h"

#include <algorithm>
#include <chrono>
#include <limits>
#include <optional>
#include <vector>

using namespace TestServer;
using namespace std::chrono_literals;

namespace
{
	constexpr std::uint32_t WORLD = 0x0000003C;
	constexpr std::uint32_t SETTLER_BASE = 0x0001D15C;
	constexpr std::uint32_t SETTLER = 0xFF001234;  // a spawn
	constexpr std::uint32_t MARCY = 0x00019FD8;    // a plugin's NPC
	constexpr std::uint32_t CHAIR = 0x000B3F4E;
	constexpr std::uint32_t BED = 0x000B3F4F;
	constexpr std::uint32_t PLACED = 0x0001A2B3;  // a chair every game has

	const Protocol::Seat IN_CHAIR{ .ref = PLACED, .base = CHAIR, .x = 100.0f, .y = 200.0f, .z = 30.0f };
	const Protocol::Seat IN_BED{ .base = BED, .x = 400.0f, .y = 200.0f, .z = 30.0f };

	using Seats = std::vector<Protocol::NpcSeat>;

	std::vector<std::uint8_t> Claim(std::uint32_t a_ref, Protocol::ClaimReason a_reason = Protocol::ClaimReason::kUnowned)
	{
		return Protocol::Encode(std::vector<Protocol::ActorClaim>{ { a_ref, a_reason } });
	}

	std::vector<std::uint8_t> Sits(std::uint32_t a_ref, std::optional<Protocol::Seat> a_seat)
	{
		return Protocol::Encode(Protocol::NpcSeat{ 99, a_ref, a_seat }, MT::kReportNpcSeat);
	}

	Seats Told(Fixture& a_f, PeerId a_peer)
	{
		return Decoded(Received(a_f, a_peer), MT::kNpcSeat, [](auto a_data) { return Protocol::DecodeNpcSeat(a_data); });
	}
}

TEST("protocol: an NPC's seat round trip, and what is refused")
{
	for (const auto type : { MT::kReportNpcSeat, MT::kNpcSeat }) {
		for (const auto& msg : { Protocol::NpcSeat{ 7, SETTLER, IN_BED }, Protocol::NpcSeat{ 7, MARCY, IN_CHAIR }, Protocol::NpcSeat{ 7, MARCY, {} } }) {
			const auto back = Protocol::DecodeNpcSeat(Protocol::Encode(msg, type));
			REQUIRE(back);
			CHECK(*back == msg);
		}
	}
	const auto refused = [](Protocol::NpcSeat a_msg) { return !Protocol::DecodeNpcSeat(Protocol::Encode(a_msg, MT::kNpcSeat)); };
	for (const auto ref : { Protocol::PLAYER_REF_ID, 0xFF000000u, 0u }) {
		CHECK(refused({ 7, ref, IN_CHAIR }));
		CHECK(refused({ 7, ref, {} }));
	}
	auto seat = IN_CHAIR;
	seat.base = 0;
	CHECK(refused({ 7, MARCY, seat }));
	seat = IN_CHAIR;
	seat.ref = 0xFF001111;  // one made in a game: no other has it
	CHECK(refused({ 7, MARCY, seat }));
	for (const float bad : { std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), 1.0e30f }) {
		seat = IN_CHAIR;
		seat.x = bad;
		CHECK(refused({ 7, MARCY, seat }));
		seat = IN_CHAIR;
		seat.z = bad;
		CHECK(refused({ 7, MARCY, seat }));
	}
	const auto whole = Protocol::Encode(Protocol::NpcSeat{ 7, MARCY, IN_CHAIR }, MT::kNpcSeat);
	for (std::size_t size = 1; size < whole.size(); ++size) {
		CHECK(!Protocol::DecodeNpcSeat(std::span{ whole }.first(size)));
	}
	auto longer = whole;
	longer.push_back(0);
	CHECK(!Protocol::DecodeNpcSeat(longer));
	auto flag = whole;
	flag[whole.size() - 21] = 2;  // before the seat's 20 bytes
	CHECK(!Protocol::DecodeNpcSeat(flag));
	flag = Protocol::Encode(Protocol::NpcSeat{ 7, MARCY, {} }, MT::kNpcSeat);
	flag.back() = 2;  // neither a seat nor none
	CHECK(!Protocol::DecodeNpcSeat(flag));
}

TEST("npc seats: the book tells news alone, and past its most takes no other NPC")
{
	using NpcSeats::Verdict;
	NpcSeats::Book book;
	CHECK(book.Judge({ 0, MARCY, {} }) == Verdict::kSame);
	CHECK(book.Judge({ 0, MARCY, IN_CHAIR }) == Verdict::kKept);
	CHECK(book.Judge({ 0, MARCY, IN_CHAIR }) == Verdict::kSame);
	CHECK(book.Judge({ 0, MARCY, IN_BED }) == Verdict::kKept);
	CHECK(book.All().at(MARCY) == IN_BED);
	CHECK(book.Judge({ 0, MARCY, {} }) == Verdict::kCleared);
	CHECK(book.All().empty());

	for (std::uint32_t i = 0; i < NpcSeats::MAX_SEATS; ++i) {
		REQUIRE(book.Judge({ 0, 0x00100000 + i, IN_CHAIR }) == Verdict::kKept);
	}
	CHECK(book.Judge({ 0, MARCY, IN_CHAIR }) == Verdict::kFull);
	CHECK(book.Judge({ 0, MARCY, {} }) == Verdict::kSame);
	CHECK(book.All().size() == NpcSeats::MAX_SEATS);
	CHECK(book.Judge({ 0, 0x00100000, IN_BED }) == Verdict::kKept);  // one kept already changes seats all the same
	book.Forget(0x00100000);
	CHECK(book.Judge({ 0, MARCY, IN_CHAIR }) == Verdict::kKept);
}

TEST("npc seats: the owner's word reaches the others once, and a joiner")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, Claim(MARCY));
	Clear(f, { 1, 2 });

	f.fake->Deliver(1, Sits(MARCY, IN_CHAIR));
	CHECK((Told(f, 2) == Seats{ { alice, MARCY, IN_CHAIR } }));  // the sender's own id is the server's
	CHECK(Told(f, 1).empty());
	f.fake->Deliver(1, Sits(MARCY, IN_CHAIR));
	CHECK(Told(f, 2).empty());

	JoinAs(f, 3, "Carol");
	CHECK((Told(f, 3) == Seats{ { alice, MARCY, IN_CHAIR } }));

	Clear(f, { 1, 2, 3 });
	f.fake->Deliver(1, Sits(MARCY, {}));
	CHECK((Told(f, 2) == Seats{ { alice, MARCY, {} } }));
	JoinAs(f, 4, "Dave");
	CHECK(Told(f, 4).empty());
}

TEST("npc seats: nobody but the game that runs the NPC says where it sits")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, Claim(MARCY));
	f.fake->Deliver(1, Sits(MARCY, IN_CHAIR));
	Clear(f, { 1, 2 });
	f.fake->Deliver(2, Sits(MARCY, IN_BED));
	f.fake->Deliver(2, Sits(MARCY, {}));
	f.fake->Deliver(2, Sits(SETTLER, IN_BED));  // nobody runs it
	CHECK(Told(f, 1).empty());
	JoinAs(f, 3, "Carol");
	const auto told = Told(f, 3);
	REQUIRE(told.size() == 1u);
	CHECK(told[0].seat == IN_CHAIR);
}

TEST("npc seats: a seat goes with its owner, its NPC and its spawn")
{
	const auto joinerHears = [](auto&& a_do) {
		Fixture f;
		JoinAs(f, 1, "Alice");
		JoinAs(f, 2, "Bob");
		f.fake->Deliver(1, Claim(MARCY));
		f.fake->Deliver(1, Protocol::Encode(Protocol::Spawn{ 0, SETTLER, SETTLER_BASE, 0, WORLD, 1000.0f, 2000.0f, 100.0f, 0.5f }, MT::kReportSpawn));
		f.fake->Deliver(1, Sits(MARCY, IN_CHAIR));
		f.fake->Deliver(1, Sits(SETTLER, IN_BED));
		Clear(f, { 1, 2 });
		a_do(f);
		JoinAs(f, 3, "Carol");
		std::vector<std::uint32_t> refs;
		for (const auto& told : Told(f, 3)) {
			refs.push_back(told.refId);
		}
		std::ranges::sort(refs);
		return refs;
	};
	using Refs = std::vector<std::uint32_t>;
	CHECK((joinerHears([](Fixture&) {}) == Refs{ MARCY, SETTLER }));
	// Let go, and run by the next game: that one says its own.
	CHECK((joinerHears([](Fixture& a_f) { a_f.fake->Deliver(1, Protocol::EncodeRelease({ MARCY })); a_f.fake->Deliver(2, Claim(MARCY)); }) == Refs{ SETTLER }));
	// Taken over as a companion while it still sat there.
	CHECK((joinerHears([](Fixture& a_f) { a_f.fake->Deliver(2, Claim(MARCY, Protocol::ClaimReason::kCompanion)); }) == Refs{ SETTLER }));
	// Dead.
	CHECK((joinerHears([](Fixture& a_f) { a_f.fake->Deliver(1, Protocol::Encode(Protocol::ActorDeath{ .refId = MARCY }, MT::kReportDeath)); }) == Refs{ SETTLER }));
	CHECK((joinerHears([](Fixture& a_f) { a_f.fake->Deliver(1, Protocol::Encode(Protocol::ActorDeath{ .refId = SETTLER }, MT::kReportDeath)); }) == Refs{ MARCY }));
	// Its owner left.
	CHECK(joinerHears([](Fixture& a_f) { a_f.fake->Drop(1); }).empty());
}

namespace
{
	NpcSeatRules::Run Sitting()
	{
		NpcSeatRules::Run run{ .relaxation = true };
		run.own = { .sitState = 3, .found = true, .furniture = true, .ref = PLACED, .base = CHAIR, .x = 100.2f, .y = 199.9f, .z = 30.0f };
		return run;
	}

	constexpr NpcSeatRules::Copy THERE{ .found = true, .near = true };
	using NpcSeatRules::Act;
	const NpcSeatRules::Clock::time_point START{ 1h };
}

TEST("npc seats: told of relaxation furniture alone, never of what no copy is put in")
{
	using NpcSeatRules::Tell;
	CHECK(Tell(Sitting()) == IN_CHAIR);
	const auto none = [](auto&& a_change) {
		auto run = Sitting();
		a_change(run);
		return !Tell(run);
	};
	CHECK(none([](auto& r) { r.relaxation = false; }));
	CHECK(none([](auto& r) { r.ambush = true; }));
	CHECK(none([](auto& r) { r.dead = true; }));
	CHECK(none([](auto& r) { r.own.frame = true; }));
	CHECK(none([](auto& r) { r.own.actor = true; }));
	CHECK(none([](auto& r) { r.own.workplace = true; }));
	CHECK(none([](auto& r) { r.own.powerArmor = true; }));
	CHECK(none([](auto& r) { r.own.base = StandInSeat::NEVER_SEATS[0]; }));
	CHECK(none([](auto& r) { r.own.sitState = 4; }));  // getting up
}

TEST("npc seats: a game sends changes alone, and everything anew after a welcome")
{
	NpcSeatRules::Teller teller;
	CHECK(!teller.Look(MARCY, {}));
	CHECK((teller.Look(MARCY, IN_CHAIR) == Protocol::NpcSeat{ 0, MARCY, IN_CHAIR }));
	CHECK(!teller.Look(MARCY, IN_CHAIR));
	CHECK((teller.Look(MARCY, IN_BED) == Protocol::NpcSeat{ 0, MARCY, IN_BED }));
	CHECK((teller.Look(MARCY, {}) == Protocol::NpcSeat{ 0, MARCY, {} }));
	CHECK(!teller.Look(MARCY, {}));
	teller.Look(MARCY, IN_CHAIR);
	teller.Clear();
	CHECK(teller.Look(MARCY, IN_CHAIR));
	teller.Forget(MARCY);
	CHECK(!teller.Look(MARCY, {}));  // the server dropped it as we let the NPC go
}

TEST("npc seats: a copy is sent in with a stand-in's ways and waits, and stays")
{
	NpcSeatRules::Copies copies;
	CHECK(copies.Step(MARCY, THERE, START) == Act::kFollow);
	copies.On({ 1, MARCY, IN_CHAIR });
	CHECK(copies.SeatOf(MARCY) == IN_CHAIR);

	auto fresh = THERE;
	fresh.ready = false;
	CHECK(copies.Step(MARCY, fresh, START) == Act::kHold);
	auto missing = THERE;
	missing.found = false;
	CHECK(copies.Step(MARCY, missing, START) == Act::kHold);
	auto far = THERE;
	far.near = false;
	CHECK(copies.Step(MARCY, far, START) == Act::kFollow);

	auto now = START;
	CHECK(copies.Step(MARCY, THERE, now) == Act::kEnter);
	CHECK(copies.Snap(MARCY));
	CHECK(copies.Step(MARCY, THERE, now + StandInSeat::ENTRY_WAIT - 1ms) == Act::kHold);
	now += StandInSeat::ENTRY_WAIT;
	CHECK(copies.Step(MARCY, THERE, now) == Act::kEnter);
	CHECK(!copies.Snap(MARCY));
	CHECK(copies.Step(MARCY, THERE, now + StandInSeat::ENTRY_WAIT) == Act::kHold);  // the next round waits longer
	now += StandInSeat::ROUND_WAIT;
	CHECK(copies.Step(MARCY, THERE, now) == Act::kEnter);
	for (int i = 3; i < StandInSeat::MAX_TRIES; ++i) {
		now += StandInSeat::ROUND_WAIT;
		CHECK(copies.Step(MARCY, THERE, now) == Act::kEnter);
	}
	CHECK(copies.Step(MARCY, THERE, now + 1h) == Act::kHold);  // left beside it

	auto in = THERE;
	in.inTarget = true;
	CHECK(copies.Step(MARCY, in, now + 2h) == Act::kHold);
	// Another seat: out of this one, and the ways in start over.
	copies.On({ 1, MARCY, IN_BED });
	auto other = THERE;
	other.inOther = true;
	CHECK(copies.Step(MARCY, other, now + 2h) == Act::kStand);
	CHECK(copies.Step(MARCY, THERE, now + 2h) == Act::kEnter);
	CHECK(copies.Snap(MARCY));
}

TEST("npc seats: a copy gets up at the word, as its owner's copy walks, and as another game runs it")
{
	auto in = THERE;
	in.inTarget = true;
	const auto seated = [&] {
		NpcSeatRules::Copies copies;
		copies.On({ 1, MARCY, IN_CHAIR });
		CHECK(copies.Step(MARCY, THERE, START) == Act::kEnter);
		CHECK(copies.Step(MARCY, in, START) == Act::kHold);
		return copies;
	};
	auto up = in;
	up.inTarget = false;
	up.inOther = true;  // with no seat told, none is the one named

	auto copies = seated();
	copies.On({ 1, MARCY, {} });
	CHECK(copies.Step(MARCY, up, START) == Act::kStand);
	CHECK(copies.Step(MARCY, up, START) == Act::kFollow);  // once
	CHECK(copies.Size() == 0u);

	copies = seated();
	auto walks = in;
	walks.moves = true;
	CHECK(copies.Step(MARCY, walks, START) == Act::kStand);
	walks.inTarget = false;
	CHECK(copies.Step(MARCY, walks, START + 1h) == Act::kFollow);  // nor sent in again while it walks

	copies = seated();
	copies.AnothersNow(MARCY);
	CHECK(!copies.SeatOf(MARCY));
	CHECK(copies.Step(MARCY, up, START) == Act::kStand);

	// The new owner's word comes first: it stays in the same seat.
	copies = seated();
	copies.AnothersNow(MARCY);
	copies.On({ 2, MARCY, IN_CHAIR });
	CHECK(copies.Step(MARCY, in, START) == Act::kHold);
	copies.On({ 2, MARCY, {} });
	CHECK(copies.Step(MARCY, up, START) == Act::kStand);

	// Ours to run now: it stays seated, its own AI's business, also when another game's word of getting up came just before.
	copies = seated();
	copies.OursNow(MARCY);
	CHECK(!copies.SeatOf(MARCY));
	CHECK(copies.Step(MARCY, up, START) == Act::kFollow);
	copies = seated();
	copies.AnothersNow(MARCY);
	copies.OursNow(MARCY);
	CHECK(copies.Step(MARCY, up, START) == Act::kFollow);

	// Another seat and then none, before a step between: up from the first all the same.
	copies = seated();
	copies.On({ 1, MARCY, IN_BED });
	copies.On({ 1, MARCY, {} });
	CHECK(copies.Step(MARCY, up, START) == Act::kStand);

	// Sent in and never got there: nothing to stand up from.
	copies = seated();
	copies.On({ 1, MARCY, {} });
	CHECK(copies.Step(MARCY, THERE, START) == Act::kFollow);

	copies = seated();
	copies.Forget(MARCY);
	CHECK(copies.Step(MARCY, up, START) == Act::kFollow);
}

TEST("npc seats: a copy in a scene, a talk or ambush furniture, or down, is left alone")
{
	auto in = THERE;
	in.inTarget = true;
	for (const auto fact : { &NpcSeatRules::Copy::busy, &NpcSeatRules::Copy::inAmbush, &NpcSeatRules::Copy::down }) {
		NpcSeatRules::Copies copies;
		copies.On({ 1, MARCY, IN_CHAIR });
		auto held = THERE;
		held.*fact = true;
		CHECK(copies.Step(MARCY, held, START) == Act::kFollow);
		CHECK(copies.Step(MARCY, THERE, START) == Act::kEnter);  // its first try still: none was spent
		CHECK(copies.Snap(MARCY));
		// Told up meanwhile: it gets up once it is free.
		copies.On({ 1, MARCY, {} });
		held.inOther = true;
		CHECK(copies.Step(MARCY, held, START) == Act::kFollow);
		held.*fact = false;
		CHECK(copies.Step(MARCY, held, START) == Act::kStand);
	}
	// One that sat down by its own game's doing, with no word of a seat, is not stood up.
	NpcSeatRules::Copies copies;
	auto own = THERE;
	own.inOther = true;
	CHECK(copies.Step(MARCY, own, START) == Act::kFollow);
	// Nor is a copy ever put in a memory lounger, whatever a game says.
	auto lounger = IN_CHAIR;
	lounger.base = StandInSeat::NEVER_SEATS[0];
	copies.On({ 1, MARCY, lounger });
	CHECK(copies.Step(MARCY, THERE, START) == Act::kHold);
	auto armor = THERE;
	armor.inArmor = true;
	copies.On({ 1, MARCY, IN_CHAIR });
	CHECK(copies.Step(MARCY, armor, START) == Act::kFollow);
}
