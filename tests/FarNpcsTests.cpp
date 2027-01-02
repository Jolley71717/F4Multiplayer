#include "FarNpcs.h"
#include "ServerFixture.h"
#include "Test.h"
#include "game/NpcPlace.h"
#include "game/SpawnBook.h"
#include "game/StandInRange.h"

#include <random>

// Which NPCs' states a player's game is sent as they come, and which only twice a second (common/FarNpcs.h).

using namespace TestServer;
using namespace std::chrono_literals;

namespace
{
	using FarNpcs::Book;
	using FarNpcs::Place;
	using Time = FarNpcs::Clock::time_point;

	constexpr std::uint32_t COMMONWEALTH = 0x3C;
	constexpr std::uint32_t HOUSE = 0x1234;
	constexpr std::uint32_t SETTLER = 0x0200AA;
	constexpr std::uint32_t RUNNER = 1;
	constexpr Book::Key     FRIEND = 2;

	Protocol::ActorState At(float a_x, std::uint32_t a_ref = SETTLER)
	{
		Protocol::ActorState state;
		state.refId = a_ref;
		state.worldspace = COMMONWEALTH;
		state.x = a_x;
		return state;
	}

	Place Outside(float a_x) { return { 0, COMMONWEALTH, a_x, 0.0f }; }

	constexpr auto NOBODY = [](std::uint32_t) { return false; };
	constexpr auto RUNS = [](std::uint32_t, std::uint32_t) { return true; };

	// One NPC its runner's game sends 20 times a second, a friend who moves, and a server of 16 ms ticks between them, with
	// a_loss of every message to the friend lost (each on its own).
	struct Model
	{
		Book         book;
		std::mt19937 random{ 7 };
		double       loss = 0.0;
		Time         now = Time{} + 1h;
		Time         nextState = now;
		Time         got = now;        // when the friend's game last got a state
		Time         lastSampled{};    // of the newest state it has
		int          sent = 0;
		FarNpcs::Clock::duration longest{};  // without a state

		void Arrive(const Book::States& a_states)
		{
			for (std::size_t i = 0; i < a_states.size(); ++i) {
				++sent;
				if (std::uniform_real_distribution<>{}(random) >= loss) {
					longest = (std::max)(longest, now - got);
					got = now;
					lastSampled = Time{ std::chrono::milliseconds{ a_states[i].sentMs } };
				}
			}
		}

		void Tick(const std::optional<Place>& a_friend, Protocol::ActorState a_npc)
		{
			now += 16ms;
			if (now >= nextState) {
				nextState += 50ms;
				a_npc.sentMs = static_cast<std::uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count());
				book.Heard(RUNNER, { a_npc }, now);
				Arrive(book.Now(FRIEND, a_friend, RUNNER, { a_npc }, NOBODY));
			}
			Arrive(book.Due(FRIEND, a_friend, true, now, RUNS));
			longest = (std::max)(longest, now - got);
		}

		template <class Where>
		void Run(FarNpcs::Clock::duration a_for, Where&& a_where, const Protocol::ActorState& a_npc)
		{
			for (const auto end = now + a_for; now < end;) {
				Tick(a_where(), a_npc);
			}
		}
	};
}

TEST("far NPCs: every copy a game can be mirroring is inside the area that gets every state")
{
	// The farthest a loaded copy can stand from a player at their cell's edge, and the runner's from the copy.
	for (const int grids : { 5, 7 }) {
		const float loaded = static_cast<float>(StandInRange::LoadedRadius(grids) + 1) * FarNpcs::CELL;
		CHECK(loaded + NpcPlace::MAX_FOLLOW_DISTANCE <= FarNpcs::INSIDE);
	}
	CHECK(SpawnBook::KEEP_RANGE <= FarNpcs::INSIDE);
	CHECK(NpcPlace::BRING_IN_RANGE <= FarNpcs::INSIDE);
	CHECK(FarNpcs::INSIDE < FarNpcs::OUTSIDE);
	// Five lost in a row leave it short of LOST_AFTER.
	CHECK(FarNpcs::EVERY * 5 < NpcPlace::LOST_AFTER);
}

TEST("far NPCs: near is the same interior, or the same world within the area along both axes")
{
	using FarNpcs::Near;
	CHECK(Near(Outside(0), At(FarNpcs::INSIDE), false));
	CHECK(!Near(Outside(0), At(FarNpcs::INSIDE + 1), false));
	CHECK(Near(Outside(0), At(FarNpcs::OUTSIDE), true));
	CHECK(!Near(Outside(0), At(FarNpcs::OUTSIDE + 1), true));
	auto north = At(0);
	north.y = -FarNpcs::INSIDE - 1;
	CHECK(!Near(Outside(0), north, false));

	auto elsewhere = At(0);
	elsewhere.worldspace = COMMONWEALTH + 1;
	CHECK(!Near(Outside(0), elsewhere, true));
	auto indoors = At(1e6f);
	indoors.worldspace = 0;
	indoors.cell = HOUSE;
	CHECK(!Near(Outside(0), indoors, true));
	CHECK(Near(Place{ HOUSE, 0, 0, 0 }, indoors, false));
	CHECK(!Near(Place{ HOUSE + 1, 0, 0, 0 }, indoors, true));

	// No telling where the player or the NPC is: near.
	CHECK(Near(std::nullopt, At(1e6f), false));
	CHECK(Near(Place{}, At(1e6f), false));
	auto nowhere = At(1e6f);
	nowhere.worldspace = 0;
	CHECK(Near(Outside(0), nowhere, false));
}

TEST("far NPCs: one near gets 20 a second, one far 2")
{
	Model near;
	near.Run(10s, [] { return Outside(0); }, At(1000));
	CHECK(near.sent >= 195);
	Model far;
	far.Run(10s, [] { return Outside(0); }, At(100000));
	CHECK(far.sent >= 19);
	CHECK(far.sent <= 22);
}

TEST("far NPCs: what changes goes at once, and so does everything of one that is never held")
{
	Book book;
	const auto now = Time{} + 1h;
	auto       state = At(100000);
	const auto send = [&](std::uint32_t a_runner = RUNNER) {
		book.Heard(a_runner, { state }, now);
		return book.Now(FRIEND, Outside(0), a_runner, { state }, NOBODY).size();
	};
	CHECK(send() == 1);  // the first
	CHECK(send() == 0);
	state.life = Protocol::ActorLife::kDown;
	CHECK(send() == 1);
	CHECK(send() == 0);
	state.life = Protocol::ActorLife::kUp;
	CHECK(send() == 1);
	state.flags |= Protocol::kWeaponDrawn;
	CHECK(send() == 1);
	state.flags |= Protocol::kSneaking;
	CHECK(send() == 1);
	state.flags |= Protocol::kOwnGait;  // how it walks is no such change
	CHECK(send() == 0);
	CHECK(send(RUNNER + 2) == 1);  // another game runs it
	CHECK(send(RUNNER + 2) == 0);
	state.x = 100;  // it came near, and went
	CHECK(send(RUNNER + 2) == 1);
	state.x = 100000;
	CHECK(send(RUNNER + 2) == 1);
	CHECK(send(RUNNER + 2) == 0);
	CHECK(book.Now(FRIEND, Outside(0), RUNNER + 2, { state }, [](std::uint32_t a_ref) { return a_ref == SETTLER; }).size() == 1);
	CHECK(book.Now(FRIEND, std::nullopt, RUNNER + 2, { state }, NOBODY).size() == 1);
}

TEST("far NPCs: what is held is the newest, goes once, and never for a runner who no longer runs it")
{
	Book book;
	auto now = Time{} + 1h;
	const auto hear = [&](float a_x) {
		const Book::States states{ At(a_x) };
		book.Heard(RUNNER, states, now);
		return book.Now(FRIEND, Outside(0), RUNNER, states, NOBODY);
	};
	CHECK(hear(100000).size() == 1);
	CHECK(hear(100001).empty());
	CHECK(hear(100002).empty());
	CHECK(book.Due(FRIEND, Outside(0), false, now, RUNS).empty());
	now += FarNpcs::EVERY;
	const auto due = book.Due(FRIEND, Outside(0), false, now, RUNS);
	REQUIRE(due.size() == 1);
	CHECK(due[0].x == 100002.0f);
	now += FarNpcs::EVERY;
	CHECK(book.Due(FRIEND, Outside(0), false, now, RUNS).empty());

	CHECK(hear(100003).empty());
	now += FarNpcs::EVERY;
	CHECK(book.Due(FRIEND, Outside(0), false, now, [](std::uint32_t, std::uint32_t) { return false; }).empty());
	now += FarNpcs::EVERY;
	CHECK(book.Due(FRIEND, Outside(0), false, now, RUNS).empty());  // dropped, not kept
}

TEST("far NPCs: the book forgets NPCs not heard of and players who left")
{
	Book book;
	auto now = Time{} + 1h;
	const Book::States states{ At(100000) };
	book.Heard(RUNNER, states, now);
	CHECK(book.Now(FRIEND, Outside(0), RUNNER, states, NOBODY).size() == 1);
	book.Sweep(now, [](Book::Key) { return true; });
	CHECK(book.Npcs() == 1);
	CHECK(book.Receivers() == 1);
	now += FarNpcs::FORGET + 1s;
	book.Sweep(now, [](Book::Key) { return false; });
	CHECK(book.Npcs() == 0);
	CHECK(book.Receivers() == 0);
}

TEST("far NPCs: arriving by fast travel or through a door, the NPC's newest state is there at once, then every one")
{
	for (const double loss : { 0.0, 0.01, 0.05 }) {
		for (const bool door : { false, true }) {
			for (unsigned seed = 1; seed <= 200; ++seed) {
				Model model;
				model.loss = loss;
				model.random.seed(seed);
				const auto there = [&]() -> std::optional<Place> { return door ? Place{ HOUSE, 0, 0, 0 } : Outside(200000); };
				model.Run(5s, there, At(1000));
				// Apart: never so long without one that a copy would be let go (six lost in a row).
				CHECK(model.longest < NpcPlace::LOST_AFTER);
				const auto before = model.sent;
				model.Tick(Outside(0), At(1000));
				if (loss == 0.0) {
					CHECK(model.sent > before);  // within the tick that heard where they are
					CHECK(model.now - model.lastSampled <= 66ms);
				}
				model.got = model.now;
				model.longest = {};
				model.sent = 0;
				model.Run(2s, [] { return Outside(0); }, At(1000));
				CHECK(model.sent >= 39);
				CHECK(model.longest <= 500ms);
			}
		}
	}
}

TEST("far NPCs: a game that loads more around its player than the server allows for still never lets a copy go")
{
	// uGridsToLoad 9 and 11 (the server can't know it): a copy at the far corner of what is loaded, its runner's a cell on.
	for (const int grids : { 9, 11 }) {
		const float loaded = static_cast<float>(StandInRange::LoadedRadius(grids) + 1) * FarNpcs::CELL;
		const auto  npc = At(loaded + NpcPlace::MAX_FOLLOW_DISTANCE);
		CHECK(npc.x > FarNpcs::INSIDE);
		for (const double loss : { 0.0, 0.01, 0.05 }) {
			for (unsigned seed = 1; seed <= 100; ++seed) {
				Model model;
				model.loss = loss;
				model.random.seed(seed);
				model.Run(30s, [] { return Outside(0); }, npc);
				CHECK(model.longest < NpcPlace::LOST_AFTER);
				CHECK(model.sent >= 59);
				// And on coming nearer it gets every one.
				model.sent = 0;
				model.Run(2s, [&] { return Outside(npc.x - FarNpcs::INSIDE); }, npc);
				CHECK(model.sent >= 39);
			}
		}
	}
}

TEST("far NPCs: in one interior every NPC gets every state, however far apart, and none next door does")
{
	auto npc = At(500000);
	npc.worldspace = 0;
	npc.cell = HOUSE;
	Model inside;
	inside.Run(10s, [] { return Place{ HOUSE, 0, 0, 0 }; }, npc);
	CHECK(inside.sent >= 195);
	Model nextDoor;
	nextDoor.Run(10s, [] { return Place{ HOUSE + 1, 0, 500000, 0 }; }, npc);
	CHECK(nextDoor.sent <= 22);
}

TEST("far NPCs: a friend walking along the edge has no NPC flip between the rates")
{
	for (const double loss : { 0.0, 0.01, 0.05 }) {
		Model model;
		model.loss = loss;
		// Back and forth over the inner edge, 1,500 units each way, for two minutes.
		float      walked = 0;
		const auto walk = [&] {
			walked += 6.0f;
			return Outside(std::sin(walked / 500.0f) * 1500.0f);
		};
		const auto npc = At(FarNpcs::INSIDE);
		model.Run(5s, walk, npc);  // it was near once
		model.sent = 0;
		model.longest = {};
		model.Run(120s, walk, npc);
		CHECK(model.sent >= 2395);  // all of them
		CHECK(model.longest < 1s);

		// And over the outer one: near again only well inside, so twice a second throughout.
		Model outer;
		outer.loss = loss;
		const auto farther = At(FarNpcs::OUTSIDE + 1600.0f);
		outer.Run(5s, walk, farther);
		outer.sent = 0;
		outer.Run(120s, walk, farther);
		CHECK(outer.sent <= 245);
		CHECK(outer.longest < NpcPlace::LOST_AFTER);
	}
}

namespace
{
	std::vector<std::uint8_t> Claim(std::uint32_t a_ref) { return Protocol::Encode(std::vector<Protocol::ActorClaim>{ { a_ref } }); }

	std::size_t StatesOf(const std::vector<std::vector<std::uint8_t>>& a_packets, std::uint32_t a_ref)
	{
		std::size_t count = 0;
		for (const auto& states : Decoded(a_packets, MT::kActorStatesRelay, [](auto a_data) { return Protocol::DecodeActorStates(a_data); })) {
			count += static_cast<std::size_t>(std::ranges::count(states, a_ref, &Protocol::ActorState::refId));
		}
		return count;
	}

	void Stand(Fixture& a_f, PeerId a_peer, float a_x)
	{
		static std::uint32_t sequence = 0;
		Protocol::PlayerState state;
		state.sequence = ++sequence;
		state.worldspace = COMMONWEALTH;
		state.x = a_x;
		a_f.fake->Deliver(a_peer, Protocol::Encode(state));
	}

	// With the clock held no tick comes: one to start the friends' beat, and the next after a whole one.
	void Beat(Fixture& a_f)
	{
		for (const auto by : { 20ms, FarNpcs::EVERY }) {
			a_f.Advance(by);
			std::this_thread::sleep_for(100ms);
		}
	}

	std::vector<std::uint8_t> Sent(float a_x, std::uint32_t a_ref)
	{
		return Protocol::Encode(std::vector<Protocol::ActorState>{ At(a_x, a_ref) }, MT::kActorStates);
	}
}

TEST("server far NPCs: a friend elsewhere gets few, one beside it, the host's own game and one not yet placed all")
{
	Server::Options options;
	options.maxPlayers = 8;
	options.hostIdentity = 0x4057;
	Fixture f{ options };
	f.fake->SetLocal(1);
	JoinAs(f, 1, "Host", 0x4057);
	for (const PeerId peer : { 2, 3, 4, 5 }) {
		JoinAs(f, peer, std::format("P{}", peer));
	}
	f.fake->Deliver(2, Claim(SETTLER));
	Stand(f, 1, 200000);
	Stand(f, 2, 0);
	Stand(f, 3, 200000);
	Stand(f, 4, 500);
	Clear(f, { 1, 2, 3, 4, 5 });
	f.HoldClock();
	for (int i = 0; i < 20; ++i) {
		f.fake->Deliver(2, Sent(static_cast<float>(i), SETTLER));
	}
	CHECK(StatesOf(Received(f, 1), SETTLER) == 20);
	CHECK(StatesOf(Received(f, 4), SETTLER) == 20);
	CHECK(StatesOf(Received(f, 5), SETTLER) == 20);
	CHECK(StatesOf(Received(f, 3), SETTLER) == 1);
	// The newest is held, and comes though its runner's game says no more.
	Beat(f);
	const auto rest = Decoded(Received(f, 3), MT::kActorStatesRelay, [](auto a_data) { return Protocol::DecodeActorStates(a_data); });
	REQUIRE(rest.size() == 1);
	CHECK(rest[0][0].x == 19.0f);

	// They fast travel to it: what is held then comes at once.
	f.fake->Deliver(2, Sent(50, SETTLER));
	CHECK(StatesOf(Received(f, 3), SETTLER) == 0);
	Stand(f, 3, 100);
	(void)f.fake->Settle();
	f.Advance(20ms);
	std::this_thread::sleep_for(100ms);
	CHECK(StatesOf(Received(f, 3), SETTLER) == 1);
	for (int i = 0; i < 10; ++i) {
		f.fake->Deliver(2, Sent(static_cast<float>(i), SETTLER));
	}
	CHECK(StatesOf(Received(f, 3), SETTLER) == 10);
}

TEST("server far NPCs: a companion's states all go to a friend elsewhere")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, Protocol::Encode(std::vector<Protocol::ActorClaim>{ { SETTLER, Protocol::ClaimReason::kCompanion } }));
	Stand(f, 1, 0);
	Stand(f, 2, 200000);
	Clear(f, { 1, 2 });
	f.HoldClock();
	for (int i = 0; i < 20; ++i) {
		f.fake->Deliver(1, Sent(static_cast<float>(i), SETTLER));
	}
	CHECK(StatesOf(Received(f, 2), SETTLER) == 20);
}

TEST("server far NPCs: a companion known only from its player's own word goes whole too, until they let it go")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, Claim(SETTLER));  // claimed as any NPC
	f.fake->Deliver(1, Protocol::Encode(Protocol::CompanionReport{ SETTLER, true }));
	Stand(f, 1, 0);
	Stand(f, 2, 200000);
	Clear(f, { 1, 2 });
	f.HoldClock();
	const auto send = [&] {
		for (int i = 0; i < 20; ++i) {
			f.fake->Deliver(1, Sent(static_cast<float>(i), SETTLER));
		}
		return StatesOf(Received(f, 2), SETTLER);
	};
	CHECK(send() == 20);
	f.fake->Deliver(1, Protocol::Encode(Protocol::CompanionReport{ SETTLER, false }));
	CHECK(send() == 1);
}

TEST("server far NPCs: an NPC whose runner has not said where they are goes whole")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, Claim(SETTLER));
	Stand(f, 2, 200000);
	Clear(f, { 1, 2 });
	f.HoldClock();
	for (int i = 0; i < 20; ++i) {
		f.fake->Deliver(1, Sent(static_cast<float>(i), SETTLER));
	}
	CHECK(StatesOf(Received(f, 2), SETTLER) == 20);
}

TEST("server far NPCs: what a player rides is sent whole, and an NPC beside it is not")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	constexpr std::uint32_t BIRD = 0x0200BB;
	f.fake->Deliver(1, Claim(SETTLER));
	f.fake->Deliver(1, Claim(BIRD));
	Protocol::Ride ride;
	ride.seat = Protocol::RideSeat::kPassenger;
	ride.vehicle = BIRD;
	f.fake->Deliver(1, Protocol::Encode(ride, MT::kReportRide));
	Stand(f, 1, 0);
	Stand(f, 2, 200000);
	Clear(f, { 1, 2 });
	f.HoldClock();
	for (int i = 0; i < 20; ++i) {
		f.fake->Deliver(1, Protocol::Encode(std::vector{ At(static_cast<float>(i), SETTLER), At(static_cast<float>(i), BIRD) }, MT::kActorStates));
	}
	const auto got = Received(f, 2);
	CHECK(StatesOf(got, BIRD) == 20);
	CHECK(StatesOf(got, SETTLER) == 1);
}

TEST("server far NPCs: a hundred held go out whole, in lists a game takes")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	constexpr std::uint32_t FIRST = 0x0200C0;
	Stand(f, 1, 0);
	Stand(f, 2, 200000);
	for (std::uint32_t i = 0; i < 100; ++i) {
		f.fake->Deliver(1, Claim(FIRST + i));
	}
	Clear(f, { 1, 2 });
	f.HoldClock();
	const auto send = [&](float a_x) {
		for (std::uint32_t from = 0; from < 100; from += 50) {
			std::vector<Protocol::ActorState> states;
			for (std::uint32_t i = from; i < from + 50; ++i) {
				states.push_back(At(a_x, FIRST + i));
			}
			f.fake->Deliver(1, Protocol::Encode(states, MT::kActorStates));
		}
	};
	send(1);
	send(2);
	(void)f.fake->Settle();
	Beat(f);
	const auto got = Received(f, 2);
	for (std::uint32_t i = 0; i < 100; ++i) {
		CHECK(StatesOf(got, FIRST + i) == 2);
	}
}
