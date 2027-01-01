// What a game finds of the world's doors before the server lets it in, or while its link is down (src/game/TellGate.h),
// driven through the session server: said once it may be, once, and never in a session it isn't for.

#include "ServerFixture.h"

#include "game/BlockerShare.h"
#include "game/DoorShare.h"
#include "game/LinkOutbox.h"
#include "game/ScriptDoors.h"
#include "game/SharedGates.h"
#include "game/TellGate.h"

#include <map>
#include <optional>
#include <vector>

using namespace TestServer;

namespace
{
	using RS = Protocol::RefState;
	using Clock = TellGate::Gate::Clock;
	using StoryDoor = ScriptDoors::StoryDoor;
	using namespace std::chrono_literals;

	constexpr std::uint32_t PLAIN = 0x0003D001;      // a door a player opens
	constexpr std::uint32_t SAFE = 0x0003D005;       // a lock
	constexpr std::uint32_t LAIR_DOOR = 0x0100A001;  // a security door of the Mechanist's lair: said when found open (saysOpen)
	constexpr std::uint32_t GATE = 0x0003D006;       // a gate a quest opens, read by the poll
	constexpr std::uint32_t WALL = 0x0003D007;       // an invisible wall
	constexpr std::uint32_t DESK_DOOR = 0x0303BC31;  // the door behind Vault 118's front desk

	constexpr std::uint64_t ANNE = 0xA11E;  // who a player is, whatever connection they come by

	// One player's game round these doors, in WorldSync's order: the looks (LookAt, LookAtStoryLocks) go on with or without
	// a session, and what they say then is lost.
	struct Game
	{
		struct Thing
		{
			RS   reads;
			bool wall = false;
			bool gate = false;      // the poll's: only its opening is news
			bool saysOpen = false;
		};
		struct Entry
		{
			RS   lastSent;
			bool held = false;
			bool quiet = true;
			bool used = false;
		};

		PeerId                         peer;
		std::map<std::uint32_t, Thing> things;
		std::map<std::uint32_t, Entry> watched;
		DoorShare::Book                book;
		StoryDoor                      rule;
		StoryDoor::Look                desk{ .loaded = true };
		TellGate::Gate              gate;
		LinkOutbox::Sessions           sessions;
		std::uint64_t                  session = 0;
		bool                           in = false;
		bool                           stuck = false;  // the world state is still on its way, and all behind it (one ordered stream)
		std::vector<std::vector<std::uint8_t>> onTheWay;
		Clock::time_point              now = Clock::now();
		std::map<std::uint32_t, int>   told;     // what reached the server
		std::map<std::uint32_t, int>   changed;  // what a friend's or the session's word changed here

		explicit Game(PeerId a_peer) :
			peer(a_peer)
		{
			things[PLAIN] = { .reads = { PLAIN, RS::kNo } };
			things[SAFE] = { .reads = { SAFE, RS::kUnknown, RS::kYes } };
			things[LAIR_DOOR] = { .reads = { LAIR_DOOR, RS::kNo }, .saysOpen = true };
			things[GATE] = { .reads = { GATE, RS::kNo }, .gate = true };
			things[WALL] = { .reads = { WALL, RS::kNo }, .wall = true };
		}

		[[nodiscard]] bool IsOpen(std::uint32_t a_id) const { return things.at(a_id).reads.open == RS::kYes; }

		void Say(Fixture& a_f, const RS& a_state)
		{
			if (in) {
				++told[a_state.refId];
				a_f.fake->Deliver(peer, Protocol::Encode(a_state, MT::kReportRefState));
			}
		}

		void LookAt(Fixture& a_f, std::uint32_t a_id)
		{
			const auto& thing = things.at(a_id);
			auto&       entry = watched[a_id];
			const auto& state = thing.reads;
			if (thing.wall && state.open != RS::kYes && entry.lastSent.refId != 0) {
				entry.lastSent = state;
				entry.held = false;
				return;
			}
			if (thing.gate && entry.quiet && SharedGates::KeptUnsaid(true, state.open == RS::kYes, entry.held, false)) {
				entry.lastSent = state;
				return;
			}
			DoorShare::Watch look;
			look.quiet = entry.quiet;
			look.seen = entry.lastSent.refId != 0;
			look.changed = thing.wall ? BlockerShare::Opened(state, entry.lastSent) : !state.SameState(entry.lastSent);
			look.used = entry.used && !thing.wall;
			look.locked = state.locked == RS::kYes;
			look.near = true;
			if (!look.seen && thing.saysOpen && state.open == RS::kYes) {
				const auto known = book.Known(a_id);
				look.seen = look.changed = !known || known->open != RS::kYes;
			}
			switch (DoorShare::OnLook(TellGate::Held(look, gate.MaySay(now)))) {
			case DoorShare::Look::kBaseline:
				entry.lastSent = state;
				break;
			case DoorShare::Look::kHold:
				entry.held = true;
				break;
			case DoorShare::Look::kSend:
				entry.lastSent = state;
				entry.held = entry.used = false;
				book.Sent(state);
				Say(a_f, state);
				break;
			case DoorShare::Look::kNothing:
				if (!look.changed) {
					entry.held = false;
				}
				break;
			}
		}

		void LookAtDesk(Fixture& a_f)
		{
			const auto known = book.Known(DESK_DOOR);
			desk.sessionUnlocked = known && known->locked == RS::kNo;
			switch (TellGate::Held(rule.See(desk, now), gate.MaySay(now))) {
			case StoryDoor::Do::kTell:
				{
					const RS state{ DESK_DOOR, desk.open ? RS::kYes : RS::kNo, RS::kNo };
					book.Sent(state);
					Say(a_f, state);
					break;
				}
			case StoryDoor::Do::kUnlock:
				desk.locked = false;
				break;
			case StoryDoor::Do::kNothing:
				break;
			}
		}

		void Looks(Fixture& a_f)
		{
			for (const auto& [id, thing] : things) {
				LookAt(a_f, id);
			}
			LookAtDesk(a_f);
		}

		// A few seconds of looks. In a session, what the server sent is taken first, as each frame does.
		void Runs(Fixture& a_f)
		{
			for (const auto end = now + 5s; now < end; now += 500ms) {
				if (in) {
					Takes(a_f);
				}
				Looks(a_f);
			}
			if (in) {
				Takes(a_f);
			}
		}

		// The player uses a door: read every frame from now on, and said once whatever it reads.
		void Uses(std::uint32_t a_id, std::uint8_t a_open)
		{
			things.at(a_id).reads.open = a_open;
			watched[a_id].quiet = false;
			watched[a_id].used = true;
		}

		void Takes(Fixture& a_f)
		{
			std::ranges::move(Received(a_f, peer), std::back_inserter(onTheWay));
			if (stuck) {
				return;
			}
			const auto packets = std::exchange(onTheWay, {});
			for (const auto& world : WorldStates(packets)) {
				for (const auto& state : world.refStates) {
					Offer(state);
				}
				gate.StateTaken();
			}
			for (const auto& state : Decoded(packets, MT::kRefStateChanged, Protocol::DecodeRefState)) {
				Offer(state);
			}
		}

		// OfferRefState and TryApplyRefState.
		void Offer(const RS& a_state)
		{
			if (a_state.refId == DESK_DOOR) {
				if (ScriptDoors::TakesStoryLock(a_state) && book.Take(a_state)) {
					changed[DESK_DOOR] += desk.locked;
					desk.locked = false;
				}
				return;
			}
			const auto found = things.find(a_state.refId);
			if (found == things.end()) {
				return;
			}
			auto& thing = found->second;
			auto& entry = watched[a_state.refId];
			if (DoorShare::KeepsOurUnlock(entry.lastSent, thing.reads, a_state) || !book.Take(a_state)) {
				return;
			}
			entry.lastSent = DoorShare::Heard(a_state, entry.lastSent.refId != 0 ? entry.lastSent : thing.reads, thing.reads.open != RS::kUnknown);
			if (thing.wall) {
				if (BlockerShare::Decide(a_state, thing.reads.open == RS::kYes) == BlockerShare::Apply::kOpen) {
					thing.reads.open = RS::kYes;
					++changed[a_state.refId];
				}
				return;
			}
			const auto before = thing.reads;
			if (a_state.open != RS::kUnknown && thing.reads.open != RS::kUnknown) {
				thing.reads.open = a_state.open;
			}
			if (a_state.locked != RS::kUnknown && thing.reads.locked != RS::kUnknown) {
				thing.reads.locked = a_state.locked;
			}
			changed[a_state.refId] += !thing.reads.SameState(before);
		}

		// WorldSync::Reset after a load.
		void Loads()
		{
			gate.Loaded(now);
			rule.Clear();
			watched.clear();
			book.Clear();
		}

		// WorldSync::Reset as a link fails, or an attempt to make it again.
		void Fails()
		{
			in = false;
			rule.Clear();
			if (gate.Lost(now)) {
				watched.clear();
				book.Clear();
			}
		}

		void Loses(Fixture& a_f)
		{
			a_f.fake->Drop(peer);
			REQUIRE(a_f.fake->Settle());
			Fails();
		}

		[[nodiscard]] bool HoldsAny() const
		{
			return std::ranges::any_of(watched, [](const auto& a_entry) { return a_entry.second.held; });
		}

		// The server lets us in (Session's kWelcome, WorldSync::OnWelcome). Its world state is on its way.
		void Joins(Fixture& a_f, std::uint64_t a_identity)
		{
			const auto welcome = a_f.Join(peer, Fixture::MakeHello("Anne", a_identity));
			REQUIRE(welcome);
			in = true;
			session = welcome->sessionId;
			if (gate.Welcome(!sessions.Welcome(welcome->sessionId).world, now)) {
				watched.clear();
				book.Clear();
			}
		}

		[[nodiscard]] int Told(std::uint32_t a_id) const
		{
			const auto it = told.find(a_id);
			return it != told.end() ? it->second : 0;
		}

		[[nodiscard]] int Changed(std::uint32_t a_id) const
		{
			const auto it = changed.find(a_id);
			return it != changed.end() ? it->second : 0;
		}
	};

	// The session's word of a door, as someone who joins now is told it.
	std::optional<RS> SessionHas(Fixture& a_f, PeerId a_newcomer, std::uint32_t a_id)
	{
		JoinAs(a_f, a_newcomer, "Cleo");
		const auto worlds = WorldStates(Received(a_f, a_newcomer));
		REQUIRE(worlds.size() == 1);
		const auto it = std::ranges::find(worlds[0].refStates, a_id, &RS::refId);
		return it != worlds[0].refStates.end() ? std::optional{ *it } : std::nullopt;
	}

	void OpensDesk(Game& a_game)
	{
		a_game.desk = { .loaded = true, .open = true, .passed = true };
	}
}

TEST("doors before the welcome: nothing is said before the session's word, or without that word after a while; alone nothing waits")
{
	using Gate = TellGate::Gate;
	Gate       gate;
	const auto now = Clock::now();
	CHECK(gate.MaySay(now));  // no session yet: nothing waits
	CHECK(!gate.Lost(now));
	CHECK(gate.MaySay(now));
	CHECK(gate.Welcome(false, now));
	CHECK(!gate.MaySay(now));
	CHECK(!gate.MaySay(now + Gate::STATE_WITHIN - 1ms));
	CHECK(gate.MaySay(now + Gate::STATE_WITHIN));
	gate.StateTaken();
	CHECK(gate.MaySay(now));
	gate.Loaded(now + 1min);  // in the session: its word is asked for again
	CHECK(!gate.MaySay(now + 1min));
	gate.StateTaken();

	const auto down = now + 1h;
	CHECK(gate.Lost(down));
	CHECK(!gate.MaySay(down));
	CHECK(!gate.Lost(down + 5s));  // an attempt that failed
	gate.Loaded(down + 1min);
	CHECK(!gate.MaySay(down + Gate::RECONNECT_GRACE - 1ms));
	CHECK(gate.MaySay(down + Gate::RECONNECT_GRACE));  // from the failure on, whatever was tried or loaded since
	auto late = gate;
	CHECK(!gate.Welcome(true, down + Gate::RECONNECT_GRACE - 1ms));
	CHECK(!gate.MaySay(down + Gate::RECONNECT_GRACE - 1ms));
	CHECK(late.Welcome(true, down + Gate::RECONNECT_GRACE));
	CHECK(!late.MaySay(down + Gate::RECONNECT_GRACE));
	CHECK(gate.Lost(down + 1h));  // the next failure is a first one again
	CHECK(!gate.MaySay(down + 1h));

	using Do = StoryDoor::Do;
	CHECK(TellGate::Held(Do::kTell, false) == Do::kNothing);
	CHECK(TellGate::Held(Do::kTell, true) == Do::kTell);
	CHECK(TellGate::Held(Do::kUnlock, false) == Do::kUnlock);
	CHECK(!TellGate::Held(DoorShare::Watch{ .near = true }, false).near);
	CHECK(TellGate::Held(DoorShare::Watch{ .near = true }, true).near);
	CHECK(!TellGate::Held(DoorShare::Watch{ .near = false }, true).near);
}

TEST("doors before the welcome: a lair door and Vault 118's desk door found open before the welcome of a first join are told once after it")
{
	Fixture f;
	Game    anne{ 1 };
	anne.things.at(LAIR_DOOR).reads.open = RS::kYes;
	OpensDesk(anne);
	anne.Fails();  // the server is switched to
	anne.Runs(f);    // the link comes up
	anne.Joins(f, ANNE);
	anne.Runs(f);
	anne.Runs(f);
	CHECK(anne.Told(LAIR_DOOR) == 1);
	CHECK(anne.Told(DESK_DOOR) == 1);
	const auto lair = SessionHas(f, 8, LAIR_DOOR);
	REQUIRE(lair);
	CHECK(lair->open == RS::kYes);
	const auto desk = SessionHas(f, 9, DESK_DOOR);
	REQUIRE(desk);
	CHECK(desk->locked == RS::kNo);
}

TEST("doors before the welcome: a gate, a wall, a lock and a used door that opened while the link was down are told once, back in the same session")
{
	Fixture f;
	JoinAs(f, 2, "Bob");
	Game anne{ 1 };
	anne.Joins(f, ANNE);
	anne.Runs(f);
	CHECK(anne.told.empty());
	anne.Loses(f);
	anne.Runs(f);
	anne.things.at(GATE).reads.open = RS::kYes;
	anne.things.at(WALL).reads.open = RS::kYes;
	anne.things.at(SAFE).reads.locked = RS::kNo;
	anne.Uses(PLAIN, RS::kYes);
	OpensDesk(anne);
	anne.Runs(f);
	for (int attempt = 0; attempt < 3; ++attempt) {
		anne.Fails();  // the host's server isn't back yet
		anne.Runs(f);
	}
	CHECK(anne.told.empty());
	Clear(f, { 2 });
	anne.Joins(f, ANNE);
	anne.Runs(f);
	anne.Runs(f);
	const auto heard = Decoded(Received(f, 2), MT::kRefStateChanged, Protocol::DecodeRefState);
	for (const auto id : { GATE, WALL, SAFE, PLAIN, DESK_DOOR }) {
		CHECK(anne.Told(id) == 1);
		CHECK(std::ranges::count(heard, id, &RS::refId) == 1);
		CHECK(anne.Changed(id) == 0);
	}
	CHECK(anne.Told(LAIR_DOOR) == 0);  // shut all along
}

TEST("doors before the welcome: what waited for one session is not told in another, but what stands open and is always said is")
{
	Fixture first;
	Fixture second;
	Game    anne{ 1 };
	anne.Joins(first, ANNE);
	anne.Runs(first);
	anne.Loses(first);
	anne.Runs(first);
	for (const auto id : { GATE, WALL, LAIR_DOOR }) {
		anne.things.at(id).reads.open = RS::kYes;
	}
	anne.things.at(SAFE).reads.locked = RS::kNo;
	anne.Uses(PLAIN, RS::kYes);
	OpensDesk(anne);
	anne.Runs(first);
	anne.Joins(second, ANNE);
	anne.Runs(second);
	anne.Runs(second);
	for (const auto id : { GATE, WALL, SAFE, PLAIN }) {
		CHECK(anne.Told(id) == 0);
	}
	CHECK(anne.Told(LAIR_DOOR) == 1);
	CHECK(anne.Told(DESK_DOOR) == 1);
}

TEST("doors before the welcome: after five minutes without a link the player is alone: nothing waits, and only what is always said is told")
{
	for (const bool late : { false, true }) {
		Fixture f;
		Game    anne{ 1 };
		anne.Joins(f, ANNE);
		anne.Runs(f);
		anne.Loses(f);
		const auto down = anne.now;
		anne.Runs(f);
		anne.things.at(GATE).reads.open = RS::kYes;
		anne.things.at(SAFE).reads.locked = RS::kNo;
		anne.things.at(LAIR_DOOR).reads.open = RS::kYes;
		OpensDesk(anne);
		anne.Runs(f);
		CHECK(anne.HoldsAny());
		if (late) {
			anne.now = down + TellGate::Gate::RECONNECT_GRACE;
			anne.Runs(f);
			CHECK(!anne.HoldsAny());
			anne.Uses(PLAIN, RS::kYes);
			anne.things.at(WALL).reads.open = RS::kYes;
			anne.Runs(f);
			CHECK(!anne.HoldsAny());
		} else {
			anne.now = down + TellGate::Gate::RECONNECT_GRACE - 1s;
		}
		CHECK(anne.told.empty());
		anne.Joins(f, ANNE);
		anne.Runs(f);
		anne.Runs(f);
		CHECK(anne.Told(GATE) == (late ? 0 : 1));
		CHECK(anne.Told(SAFE) == (late ? 0 : 1));
		CHECK(anne.Told(PLAIN) == 0);
		CHECK(anne.Told(WALL) == 0);
		CHECK(anne.Told(LAIR_DOOR) == 1);
		CHECK(anne.Told(DESK_DOOR) == 1);
	}
}

TEST("doors before the welcome: a save loaded while the link is down empties what waited; what opens in the loaded world after it is told")
{
	Fixture f;
	Game    anne{ 1 };
	anne.Joins(f, ANNE);
	anne.Runs(f);
	anne.Loses(f);
	anne.Runs(f);
	anne.things.at(GATE).reads.open = RS::kYes;
	anne.things.at(SAFE).reads.locked = RS::kNo;
	anne.Runs(f);
	anne.Loads();  // the load: in its world the gate is shut again, and the safe was open all along
	anne.things.at(GATE).reads.open = RS::kNo;
	anne.Runs(f);
	anne.things.at(WALL).reads.open = RS::kYes;
	anne.Runs(f);
	anne.Joins(f, ANNE);
	anne.Runs(f);
	CHECK(anne.Told(GATE) == 0);
	CHECK(anne.Told(SAFE) == 0);
	CHECK(anne.Told(WALL) == 1);
}

TEST("doors before the welcome: with no world state within fifteen seconds what waits is told all the same, and not again when one comes late")
{
	Fixture f;
	Game    anne{ 1 };
	Game    bob{ 2 };
	bob.desk.locked = true;
	bob.Joins(f, 0xB0B);
	bob.Runs(f);
	for (const auto open : { RS::kYes, RS::kNo }) {  // the session's word of this one is that it is shut
		bob.Uses(PLAIN, open);
		bob.Runs(f);
	}
	anne.Joins(f, ANNE);
	anne.Runs(f);
	anne.Loses(f);
	anne.Runs(f);
	for (const auto id : { GATE, WALL, LAIR_DOOR }) {
		anne.things.at(id).reads.open = RS::kYes;
	}
	anne.things.at(SAFE).reads.locked = RS::kNo;
	anne.Uses(PLAIN, RS::kYes);
	OpensDesk(anne);
	anne.Runs(f);
	const auto all = { GATE, WALL, LAIR_DOOR, SAFE, PLAIN, DESK_DOOR };
	anne.stuck = true;
	anne.Joins(f, ANNE);
	const auto welcomed = anne.now;
	while (anne.now + 5s < welcomed + TellGate::Gate::STATE_WITHIN) {
		anne.Runs(f);
	}
	CHECK(anne.told.empty());
	anne.Runs(f);
	anne.Runs(f);
	for (const auto id : all) {
		CHECK(anne.Told(id) == 1);
	}
	bob.told.clear();
	bob.changed.clear();
	bob.Runs(f);

	anne.stuck = false;  // the world state from before they told anything, and the server's answers to what they told
	for (int i = 0; i < 3; ++i) {
		anne.Runs(f);
		bob.Runs(f);
	}
	anne.stuck = true;
	f.fake->Deliver(1, Protocol::Encode(Protocol::WorldRequest{ anne.session, 0 }));  // and one made after it
	anne.Runs(f);
	REQUIRE(WorldStates(anne.onTheWay).size() == 1);
	anne.stuck = false;
	for (int i = 0; i < 3; ++i) {
		anne.Runs(f);
		bob.Runs(f);
	}
	for (const auto id : all) {
		CHECK(anne.Told(id) == 1);
	}
	for (const auto id : { GATE, WALL, LAIR_DOOR, SAFE, DESK_DOOR }) {
		CHECK(anne.Changed(id) == 0);
		CHECK(bob.Changed(id) == 1);
	}
	CHECK(anne.Changed(PLAIN) == 2);  // the one door the session had another word of: shut by the old word, opened by the answer behind it
	CHECK(anne.IsOpen(PLAIN));
	CHECK(bob.Changed(PLAIN) == 1);
	CHECK(bob.IsOpen(PLAIN));
	CHECK(bob.told.empty());
}

TEST("doors before the welcome: where a friend worked the same doors meanwhile, one word stands for all at once and no door goes back and forth")
{
	Fixture f;
	Game    anne{ 1 };
	Game    bob{ 2 };
	anne.Joins(f, ANNE);
	bob.Joins(f, 0xB0B);
	anne.Runs(f);
	bob.Runs(f);
	anne.Loses(f);
	anne.Runs(f);
	// Anne's own quest opens the gate, they pick the safe and open the door. Bob opens the gate and shuts it again, opens the
	// door and shuts it, and a try at the safe leaves it locked; the session hears of Bob's alone.
	anne.things.at(GATE).reads.open = RS::kYes;
	anne.things.at(WALL).reads.open = RS::kYes;
	anne.things.at(SAFE).reads.locked = RS::kNo;
	anne.Uses(PLAIN, RS::kYes);
	anne.Runs(f);
	for (const auto open : { RS::kYes, RS::kNo }) {
		bob.Uses(GATE, open);
		bob.Uses(PLAIN, open);
		bob.Runs(f);
	}
	f.fake->Deliver(2, Protocol::Encode(RS{ SAFE, RS::kUnknown, RS::kYes }, MT::kReportRefState));
	bob.told.clear();
	anne.Joins(f, ANNE);
	anne.Looks(f);  // before the session's word of its doors has come
	for (int i = 0; i < 4; ++i) {
		anne.Runs(f);
		bob.Runs(f);
	}
	// The open state: the session's word is taken, once. An unlock and a wall that is down: ours stands, and goes to all.
	for (const auto id : { GATE, PLAIN }) {
		CHECK(!anne.IsOpen(id));
		CHECK(!bob.IsOpen(id));
		CHECK(anne.Changed(id) == 1);
		CHECK(bob.Changed(id) == 0);
	}
	CHECK(anne.IsOpen(WALL));
	CHECK(bob.IsOpen(WALL));
	CHECK(anne.Changed(WALL) == 0);
	CHECK(bob.Changed(WALL) == 1);
	CHECK(anne.things.at(SAFE).reads.locked == RS::kNo);
	CHECK(bob.things.at(SAFE).reads.locked == RS::kNo);
	CHECK(anne.Changed(SAFE) == 0);
	CHECK(bob.Changed(SAFE) == 1);
	CHECK(anne.Told(SAFE) == 1);
	CHECK(anne.Told(WALL) == 1);
	CHECK(bob.told.empty());
}
