// Ambush furniture opened in every game (src/game/AmbushShare.h), the hole a creature lies in, whose own graph opens
// as the creature comes out in the game that runs it. When Freedom Calls' Deathclaw bursts out of a manhole in
// Concord's street (DN092's ambush, ConcordAmbushDeathclaw in its LinkAmbushFurniture), and the manhole stayed shut in
// the joiner's game, where the Deathclaw is a copy with no AI. Which furniture is an ambush's, what the game that runs
// the creature says and when, what a friend's game plays and when, and the state's way through the session server to a
// friend there, a friend who joins later and a game of an older build.

#include "ServerFixture.h"

#include "game/AmbushShare.h"
#include "game/DoorShare.h"

#include <map>
#include <set>

using namespace TestServer;

namespace
{
	using RS = Protocol::RefState;
	using Clock = AmbushShare::Clock;
	using AmbushShare::Apply;
	using AmbushShare::Say;
	using namespace std::chrono_literals;

	constexpr std::uint32_t MANHOLE = 0x0001F50A;   // DeathclawRoadAIntYAmbush01 in Concord's street, ConcordAmbushDeathclaw's LinkAmbushFurniture
	constexpr std::uint32_t MOUND = 0x00034500;     // a mirelurk's mound (AmbushMirelurk) of any river bank
	constexpr std::uint32_t CHAIR = 0x00012345;     // a chair, furniture but no ambush's

	AmbushShare::Look Sits(std::uint32_t a_furniture, std::optional<bool> a_sessionOpen = std::nullopt)
	{
		return { a_furniture, true, true, a_sessionOpen };
	}

	AmbushShare::Look Out()
	{
		return { 0, false, true, std::nullopt };
	}

	// One game's ambush furniture, judged as WorldSync judges it, what it takes from the server (OfferRefState and
	// TryApplyAmbush, with the reach of a live report) and what it plays on each graph.
	struct HoleGame
	{
		struct Hole
		{
			bool        loaded = true;
			bool        settled = true;
			bool        graph = true;
			bool        open = false;
			int         played = 0;
			std::string last;
		};
		std::map<std::uint32_t, Hole> holes;
		std::map<std::uint32_t, RS>   pending;
		DoorShare::Book               book;
		bool                          oldBuild = false;  // a game before this, to which a furniture's open state is nothing it shares
		float                         reporterDistance = 0.0f;

		HoleGame()
		{
			holes[MANHOLE] = {};
			holes[MOUND] = {};
		}

		void Offer(const RS& a_state)
		{
			if (!holes.contains(a_state.refId)) {
				return;
			}
			if (a_state.playerId != 0 && reporterDistance > (oldBuild ? 1500.0f : AmbushShare::REACH)) {
				return;  // refused, the reporter nowhere near (kept and offered again in the game, and refused again)
			}
			if (!book.Take(a_state)) {
				return;
			}
			if (!TryApply(a_state)) {
				pending[a_state.refId] = a_state;
			} else {
				pending.erase(a_state.refId);
			}
		}

		bool TryApply(const RS& a_state)
		{
			auto& hole = holes.at(a_state.refId);
			if (oldBuild) {
				// ReadRefState reads a FURN's open state as not shared (DoorShare::Shared), and it has no lock, so nothing is said.
				const auto read = DoorShare::Shared(RS{ a_state.refId, hole.open ? RS::kYes : RS::kNo }, false);
				CHECK(!DoorShare::Says(read));
				return true;
			}
			const auto apply = AmbushShare::Decide(a_state, hole.loaded, hole.settled, hole.graph);
			if (apply == Apply::kWait) {
				return false;
			}
			if (apply == Apply::kOpen || apply == Apply::kReset) {
				hole.open = apply == Apply::kOpen;
				hole.last = AmbushShare::EventsFor(apply).first;
				++hole.played;
			}
			return true;
		}

		// The furniture's 3D came in and settled, and what waited for it is tried.
		void Loads(std::uint32_t a_ref)
		{
			holes[a_ref].loaded = true;
			holes[a_ref].settled = true;
			if (const auto it = pending.find(a_ref); it != pending.end() && TryApply(it->second)) {
				pending.erase(it);
			}
		}

		void Take(const std::vector<std::vector<std::uint8_t>>& a_packets)
		{
			for (const auto& state : Decoded(a_packets, MT::kRefStateChanged, Protocol::DecodeRefState)) {
				Offer(state);
			}
			for (const auto& world : WorldStates(a_packets)) {
				for (const auto& state : world.refStates) {
					Offer(state);
				}
			}
		}
	};

	// The game that runs the creature, its seat watched every look (NpcSync's WatchSeats).
	struct RunnerGame
	{
		AmbushShare::Seat seat;
		DoorShare::Book   book;
		Clock::time_point now{};

		std::optional<std::vector<std::uint8_t>> Look(const AmbushShare::Look& a_look)
		{
			now += 250ms;
			const auto said = AmbushShare::Watch(seat, a_look, now);
			if (said.say == Say::kNothing) {
				return std::nullopt;
			}
			const auto state = AmbushShare::Report(said);
			book.Sent(state);
			return Protocol::Encode(state, MT::kReportRefState);
		}
	};

	Server::Options Unhurried()
	{
		Server::Options options;
		options.worldStateRefill = std::chrono::milliseconds(1);
		return options;
	}
}

TEST("ambush share: furniture a creature lies in and still watches from is an ambush's, and a chair, a bed or a cryo pod is not")
{
	CHECK(AmbushShare::IsAmbush({ true, true, true }));    // the manhole, a mound, a burrow
	CHECK(!AmbushShare::IsAmbush({ true, true, false }));  // a bed or a cryo pod, sleep furniture that doesn't watch
	CHECK(!AmbushShare::IsAmbush({ true, false, true }));
	CHECK(!AmbushShare::IsAmbush({ true, false, false }));  // a chair
	CHECK(!AmbushShare::IsAmbush({ false, true, true }));  // no furniture, whatever keywords
	static_assert(AmbushShare::IS_SLEEP_FURNITURE == 0x00021B18);
	static_assert(AmbushShare::DETECT_WHILE_SLEEPING == 0x0007320B);
}

TEST("ambush share: the creature our game runs coming out of its hole opens it once, and dying in it or a seat never seen opens nothing")
{
	Clock::time_point now{};
	AmbushShare::Seat seat;

	// It lies in wait, then comes out, said once.
	CHECK(AmbushShare::Watch(seat, Sits(MANHOLE), now += 250ms).say == Say::kNothing);
	CHECK(AmbushShare::Watch(seat, Sits(MANHOLE), now += 250ms).say == Say::kNothing);
	const auto said = AmbushShare::Watch(seat, Out(), now += 250ms);
	CHECK(said.say == Say::kOpened);
	CHECK(said.furniture == MANHOLE);
	CHECK(AmbushShare::Report(said).refId == MANHOLE);
	CHECK(AmbushShare::Report(said).open == RS::kYes);
	CHECK(AmbushShare::Report(said).locked == RS::kUnknown);
	CHECK(AmbushShare::Watch(seat, Out(), now += 250ms).say == Say::kNothing);

	// Killed in its seat, it is pushed out dead and nothing opened.
	AmbushShare::Seat killed;
	AmbushShare::Watch(killed, Sits(MOUND), now += 250ms);
	AmbushShare::Look dead = Sits(MOUND);
	dead.alive = false;
	CHECK(AmbushShare::Watch(killed, dead, now += 250ms).say == Say::kNothing);
	CHECK(AmbushShare::Watch(killed, Out(), now += 250ms).say == Say::kNothing);

	// Out at the first look (taken over after it came out, or loaded out of it), it wasn't seen to sit.
	AmbushShare::Seat late;
	CHECK(AmbushShare::Watch(late, Out(), now += 250ms).say == Say::kNothing);

	// Forgotten while unloaded (Seat{} again), so what it sat in before is not known to be left.
	AmbushShare::Seat gone;
	AmbushShare::Watch(gone, Sits(MOUND), now += 250ms);
	gone = {};
	CHECK(AmbushShare::Watch(gone, Out(), now += 250ms).say == Say::kNothing);

	// A chair is no ambush, and leaving it says nothing.
	AmbushShare::Seat chair;
	AmbushShare::Watch(chair, { CHAIR, false, true, std::nullopt }, now += 250ms);
	CHECK(AmbushShare::Watch(chair, Out(), now += 250ms).say == Say::kNothing);

	// From one hole straight to another, the first is open.
	AmbushShare::Seat moved;
	AmbushShare::Watch(moved, Sits(MANHOLE), now += 250ms);
	const auto other = AmbushShare::Watch(moved, Sits(MOUND), now += 250ms);
	CHECK(other.say == Say::kOpened);
	CHECK(other.furniture == MANHOLE);
}

TEST("ambush share: a creature our game runs lying in a hole the session has open again closes it, after a while and once")
{
	Clock::time_point now{};
	AmbushShare::Seat seat;
	// The session has it open (its cell reset in our world, a new mirelurk lies in the mound).
	CHECK(AmbushShare::Watch(seat, Sits(MOUND, true), now += 1s).say == Say::kNothing);
	CHECK(AmbushShare::Watch(seat, Sits(MOUND, true), now += 3s).say == Say::kNothing);
	const auto said = AmbushShare::Watch(seat, Sits(MOUND, true), now += 2s);
	CHECK(said.say == Say::kClosed);
	CHECK(said.furniture == MOUND);
	CHECK(AmbushShare::Report(said).open == RS::kNo);
	CHECK(AmbushShare::Watch(seat, Sits(MOUND, true), now += 5s).say == Say::kNothing);
	// It comes out again later and opens it again.
	CHECK(AmbushShare::Watch(seat, Out(), now += 1s).say == Say::kOpened);

	// Shut, or never said, it is nothing to say however long it lies there.
	AmbushShare::Seat shut;
	AmbushShare::Watch(shut, Sits(MANHOLE, false), now);
	CHECK(AmbushShare::Watch(shut, Sits(MANHOLE, false), now += 10s).say == Say::kNothing);
	AmbushShare::Seat unsaid;
	AmbushShare::Watch(unsaid, Sits(MANHOLE), now);
	CHECK(AmbushShare::Watch(unsaid, Sits(MANHOLE), now += 10s).say == Say::kNothing);
}

TEST("ambush share: a friend's state is played on the furniture's graph once it is loaded and settled, and never on one without a graph")
{
	const RS opened{ MANHOLE, RS::kYes, RS::kUnknown };
	const RS shut{ MANHOLE, RS::kNo, RS::kUnknown };
	const RS nothing{ MANHOLE, RS::kUnknown, RS::kUnknown };
	CHECK(AmbushShare::Decide(opened, true, true, true) == Apply::kOpen);
	CHECK(AmbushShare::Decide(shut, true, true, true) == Apply::kReset);
	CHECK(AmbushShare::Decide(nothing, true, true, true) == Apply::kDrop);
	CHECK(AmbushShare::Decide(opened, false, true, true) == Apply::kWait);
	CHECK(AmbushShare::Decide(opened, true, false, true) == Apply::kWait);
	CHECK(AmbushShare::Decide(opened, true, true, false) == Apply::kDrop);  // an invisible ambush marker, nothing to open
	CHECK(std::string_view{ AmbushShare::EventsFor(Apply::kOpen).first } == "Open");
	CHECK(std::string_view{ AmbushShare::EventsFor(Apply::kOpen).second } == "open");
	CHECK(std::string_view{ AmbushShare::EventsFor(Apply::kReset).first } == "Reset");
	CHECK(std::string_view{ AmbushShare::EventsFor(Apply::kReset).second } == "reset");

	// Settled once loaded and our player in the world for LOAD_SETTLE, whichever came last.
	const Clock::time_point t0{ 100s };
	CHECK(!AmbushShare::Settled(t0, t0 - 10s, t0 + 1s));
	CHECK(AmbushShare::Settled(t0, t0 - 10s, t0 + 2s));
	CHECK(!AmbushShare::Settled(std::nullopt, t0, t0 + 1s));
	CHECK(AmbushShare::Settled(std::nullopt, t0, t0 + 2s));
	CHECK(!AmbushShare::Settled(t0 - 10s, t0, t0 + 1s));

	// A report counts from anywhere in the reporter's loaded cells, a door's only from arm's length.
	static_assert(AmbushShare::REACH >= 2.5f * 4096.0f * 1.41f);
}

TEST("ambush share: the Deathclaw comes out of the manhole in the host's game, and the manhole opens in the joiner's, from the museum's roof")
{
	Fixture f{ Unhurried() };
	JoinAs(f, 1, "Alice");
	const auto joined = f.Join(2, Fixture::MakeHello("Bob"));
	REQUIRE(joined);
	Clear(f, { 1, 2 });
	RunnerGame host;
	HoleGame   joiner;
	joiner.reporterDistance = 6000.0f;  // the host on the museum's roof, the manhole in the street below

	CHECK(!host.Look(Sits(MANHOLE)));
	CHECK(!host.Look(Sits(MANHOLE)));
	const auto report = host.Look(Out());
	REQUIRE(report);
	f.fake->Deliver(1, *report);
	joiner.Take(Received(f, 2));
	CHECK(joiner.holes[MANHOLE].open);
	CHECK(joiner.holes[MANHOLE].played == 1);
	CHECK(joiner.holes[MANHOLE].last == "Open");
	CHECK(!joiner.holes[MOUND].open);

	// The host hears the session's answer, which is no news to it.
	const auto back = Received(f, 1);
	for (const auto& state : Decoded(back, MT::kRefStateChanged, Protocol::DecodeRefState)) {
		CHECK(!host.book.Take(state));
	}

	// A world state repeats it, played once.
	f.fake->Deliver(2, Protocol::Encode(Protocol::WorldRequest{ joined->sessionId, 0 }));
	joiner.Take(Received(f, 2));
	CHECK(joiner.holes[MANHOLE].played == 1);
}

TEST("ambush share: a joiner whose manhole isn't loaded yet, and one who joins after the Deathclaw came out, have it open once it loads")
{
	Fixture f{ Unhurried() };
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });
	RunnerGame host;
	HoleGame   joiner;
	joiner.holes[MANHOLE].loaded = false;  // still on the road from Sanctuary
	host.Look(Sits(MANHOLE));
	f.fake->Deliver(1, *host.Look(Out()));
	joiner.Take(Received(f, 2));
	CHECK(!joiner.holes[MANHOLE].open);
	CHECK(joiner.pending.contains(MANHOLE));
	joiner.Loads(MANHOLE);
	CHECK(joiner.holes[MANHOLE].open);
	CHECK(joiner.holes[MANHOLE].played == 1);

	// A friend who joins later (or rejoins after the scene) has it open from the session's world state.
	const auto welcome = f.Join(3, Fixture::MakeHello("Carol"));
	REQUIRE(welcome);
	HoleGame late;
	late.holes[MANHOLE].settled = false;
	late.Take(Received(f, 3));
	CHECK(late.pending.contains(MANHOLE));
	late.Loads(MANHOLE);
	CHECK(late.holes[MANHOLE].open);
	CHECK(late.holes[MANHOLE].last == "Open");
}

TEST("ambush share: a mound the session has open closes again in a friend's game when the runner's creature lies in it again")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });
	RunnerGame host;
	HoleGame   friendGame;
	host.Look(Sits(MOUND));
	f.fake->Deliver(1, *host.Look(Out()));
	friendGame.Take(Received(f, 2));
	REQUIRE(friendGame.holes[MOUND].open);
	Clear(f, { 1 });

	// Days on its cell reset in the host's world and a new mirelurk lies in the mound.
	host.seat = {};
	std::optional<std::vector<std::uint8_t>> closed;
	for (int i = 0; i < 40 && !closed; ++i) {
		closed = host.Look(Sits(MOUND, true));
	}
	REQUIRE(closed);
	f.fake->Deliver(1, *closed);
	friendGame.Take(Received(f, 2));
	CHECK(!friendGame.holes[MOUND].open);
	CHECK(friendGame.holes[MOUND].last == "Reset");
}

TEST("ambush share: a game of an older build takes a furniture's open state as nothing it shares, and a report from across the map is refused")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	JoinAs(f, 3, "Carol");
	Clear(f, { 1, 2, 3 });
	RunnerGame host;
	HoleGame   old, far;
	old.oldBuild = true;
	far.reporterDistance = 40000.0f;
	host.Look(Sits(MANHOLE));
	f.fake->Deliver(1, *host.Look(Out()));
	old.Take(Received(f, 2));
	far.Take(Received(f, 3));
	CHECK(!old.holes[MANHOLE].open);
	CHECK(old.holes[MANHOLE].played == 0);
	CHECK(!far.holes[MANHOLE].open);
}
