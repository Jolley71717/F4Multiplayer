// Which doors' open and lock states a game shares, and which of the session's it takes again
// (src/game/DoorShare.h), driven through the session server: an elevator's open state is its script's,
// and a world state that repeats what a game knows doesn't force its doors again.

#include "ServerFixture.h"

#include "game/DoorShare.h"
#include "game/SharedGates.h"

#include <array>
#include <format>
#include <map>
#include <set>
#include <string_view>

using namespace TestServer;

namespace
{
	using RS = Protocol::RefState;
	using Packets = std::vector<std::vector<std::uint8_t>>;

	constexpr std::uint32_t DOOR = 0x0003D001;      // a plain door a player opens
	constexpr std::uint32_t ELEVATOR = 0x000A9E27;  // an elevator (an activator its script opens and closes)
	constexpr std::uint32_t CAR = 0x000A9E29;       // its car
	constexpr std::uint32_t SCRIPTED = 0x0003D002;  // a door with a script on it
	constexpr std::uint32_t AUTOMATIC = 0x0003D003; // a door that opens itself
	constexpr std::uint32_t CHAINED = 0x000645DA;   // UtilMetalDoor01 chained shut from one side (ChainedDoor)
	constexpr std::uint32_t LOAD = 0x0003D004;      // a door to another cell

	// One game's doors, judged as WorldSync judges them: what it reads of a door (ReadRefState), what it
	// reports when that changes (WatchRefStates), and what it takes from the server (OfferRefState and
	// TryApplyRefState).
	struct DoorGame
	{
		struct Door
		{
			DoorShare::Facts facts;
			std::uint8_t     open = RS::kNo;
			std::uint8_t     locked = RS::kUnknown;
		};
		std::map<std::uint32_t, Door> doors;
		std::map<std::uint32_t, RS>   lastSent;  // what the session last heard of each from us, or where it stood when the poll found it
		std::set<std::uint32_t>       quiet;     // on watch by the poll, not by the player's use
		std::set<std::uint32_t>       held;      // changed too far from the thing to report
		DoorShare::Book               book;
		int                           applied = 0;
		int                           unlocksKept = 0;

		DoorGame()
		{
			doors[DOOR] = { { .door = true } };
			doors[ELEVATOR] = { { .door = false } };
			doors[CAR] = { { .door = false } };
			doors[SCRIPTED] = { { .door = true, .scripts = 1 } };
			doors[AUTOMATIC] = { { .door = true, .doorFlags = DoorShare::DOOR_AUTOMATIC } };
			doors[CHAINED] = { { .door = true, .scripts = 1, .quietScripts = 1 } };
			doors[LOAD] = { { .door = true, .loadDoor = true, .lock = true }, RS::kNo, RS::kNo };  // a building's door, unlocked
		}

		RS Read(std::uint32_t a_ref) const
		{
			const auto& door = doors.at(a_ref);
			return DoorShare::Shared(RS{ a_ref, door.open, door.locked }, DoorShare::SharesOpen(door.facts));
		}

		// The watcher's look at a_ref (WatchRefStates, DoorShare::OnLook): its report, if it says something new.
		std::optional<std::vector<std::uint8_t>> Look(std::uint32_t a_ref, bool a_near, bool a_pending = false, bool a_used = false)
		{
			const auto state = Read(a_ref);
			if (!DoorShare::Says(state)) {
				return std::nullopt;
			}
			DoorShare::Watch look;
			look.quiet = quiet.contains(a_ref);
			look.seen = lastSent.contains(a_ref);
			look.changed = !look.seen || !state.SameState(lastSent.at(a_ref));
			look.near = a_near;
			look.pending = a_pending;
			look.used = a_used;
			look.locked = state.locked == RS::kYes;
			switch (DoorShare::OnLook(look)) {
			case DoorShare::Look::kBaseline:
				lastSent[a_ref] = state;
				return std::nullopt;
			case DoorShare::Look::kHold:
				held.insert(a_ref);
				return std::nullopt;
			case DoorShare::Look::kSend:
				lastSent[a_ref] = state;
				held.erase(a_ref);
				book.Sent(state);
				return Protocol::Encode(state, MT::kReportRefState);
			case DoorShare::Look::kNothing:
				return std::nullopt;
			}
			return std::nullopt;
		}

		// The watcher's report of a_ref the player used, standing at it.
		std::optional<std::vector<std::uint8_t>> Report(std::uint32_t a_ref)
		{
			return Look(a_ref, true);
		}

		// The player activates a_ref, standing at it (WatchRefStates): read every frame from then on, and what it reads
		// goes once even unchanged (a used door's first read).
		std::optional<std::vector<std::uint8_t>> Use(std::uint32_t a_ref)
		{
			quiet.erase(a_ref);
			return Look(a_ref, true, false, true);
		}

		// The poll comes across a_ref loaded (PollDoors): a plain door goes on watch quietly, and is read.
		std::optional<std::vector<std::uint8_t>> Poll(std::uint32_t a_ref, bool a_near)
		{
			if (!DoorShare::Polled(doors.at(a_ref).facts)) {
				return std::nullopt;  // not polled: an activator's, an automatic door's, a scripted one's, a load door's with no lock
			}
			if (!lastSent.contains(a_ref)) {
				quiet.insert(a_ref);
			}
			return Look(a_ref, a_near);
		}

		void Offer(const RS& a_state)
		{
			if (!doors.contains(a_state.refId)) {
				return;
			}
			const auto current = Read(a_state.refId);
			if (lastSent.contains(a_state.refId) && DoorShare::KeepsOurUnlock(lastSent.at(a_state.refId), current, a_state)) {
				++unlocksKept;
				return;
			}
			if (!book.Take(a_state)) {
				return;
			}
			const auto had = lastSent.contains(a_state.refId) ? lastSent.at(a_state.refId) : current;
			lastSent[a_state.refId] = DoorShare::Heard(a_state, had, current.open != RS::kUnknown);
			if (!DoorShare::Says(current)) {
				return;
			}
			auto& door = doors.at(a_state.refId);
			if (a_state.locked != RS::kUnknown && current.locked != RS::kUnknown && a_state.locked != current.locked) {
				door.locked = a_state.locked;
				++applied;
			}
			if (a_state.open != RS::kUnknown && current.open != RS::kUnknown && a_state.open != current.open) {
				door.open = a_state.open;
				++applied;
			}
		}

		// Everything about doors in what the server sent: live changes and world states.
		void Take(const Packets& a_packets)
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

	// A server that answers every request for the world at once (a game asks again once a minute).
	Server::Options Unhurried()
	{
		Server::Options options;
		options.worldStateRefill = std::chrono::milliseconds(1);
		return options;
	}

	void AskForWorld(Fixture& a_f, PeerId a_peer, std::uint64_t a_session)
	{
		a_f.fake->Deliver(a_peer, Protocol::Encode(Protocol::WorldRequest{ a_session, 0 }));
	}
}

TEST("door share: only a plain door's open state is a player's; locks are shared on everything")
{
	CHECK(DoorShare::SharesOpen({ .door = true }));
	CHECK(!DoorShare::SharesOpen({ .door = false }));
	CHECK(!DoorShare::SharesOpen({ .door = true, .scripts = 1 }));
	CHECK(!DoorShare::SharesOpen({ .door = true, .doorFlags = DoorShare::DOOR_AUTOMATIC }));
	CHECK(DoorShare::SharesOpen({ .door = true, .doorFlags = 0x08 }));  // minimal use: NPCs seldom use it, a player opens it

	const auto elevator = DoorShare::Shared(RS{ ELEVATOR, RS::kYes, RS::kUnknown }, false);
	CHECK(elevator.open == RS::kUnknown);
	CHECK(!DoorShare::Says(elevator));
	const auto lockedGate = DoorShare::Shared(RS{ SCRIPTED, RS::kYes, RS::kYes }, false);
	CHECK(lockedGate.open == RS::kUnknown);
	CHECK(lockedGate.locked == RS::kYes);
	CHECK(DoorShare::Says(lockedGate));
}

TEST("door share: the host calling an elevator sends nothing, and the friend's elevator is left to its script")
{
	Fixture    f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });
	DoorGame host, friendGame;

	// The host calls the elevator: its doors and its car open and close as it comes and goes.
	for (int i = 0; i < 20; ++i) {
		for (const auto ref : { ELEVATOR, CAR }) {
			host.doors[ref].open = (i % 2) ? RS::kNo : RS::kYes;
			CHECK(!host.Report(ref));
		}
	}
	CHECK(Count(Received(f, 2), MT::kRefStateChanged) == 0);

	// A game that still shares them (an older version) says the elevator is open: the friend's is left alone.
	f.fake->Deliver(1, Protocol::Encode(RS{ ELEVATOR, RS::kYes, RS::kUnknown }, MT::kReportRefState));
	f.fake->Deliver(1, Protocol::Encode(RS{ CAR, RS::kYes, RS::kUnknown }, MT::kReportRefState));
	f.fake->Deliver(1, Protocol::Encode(RS{ AUTOMATIC, RS::kYes, RS::kUnknown }, MT::kReportRefState));
	friendGame.Take(Received(f, 2));
	CHECK(friendGame.applied == 0);
	CHECK(friendGame.doors[ELEVATOR].open == RS::kNo);
	CHECK(friendGame.doors[CAR].open == RS::kNo);
	CHECK(friendGame.doors[AUTOMATIC].open == RS::kNo);
}

TEST("door share: a scripted door's lock is still shared, its open state isn't")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });
	DoorGame host, friendGame;
	host.doors[SCRIPTED].locked = RS::kYes;
	friendGame.doors[SCRIPTED].locked = RS::kYes;

	host.doors[SCRIPTED].locked = RS::kNo;  // picked
	host.doors[SCRIPTED].open = RS::kYes;   // and its script opens it
	const auto report = host.Report(SCRIPTED);
	REQUIRE(report);
	f.fake->Deliver(1, *report);
	friendGame.Take(Received(f, 2));
	CHECK(friendGame.doors[SCRIPTED].locked == RS::kNo);
	CHECK(friendGame.doors[SCRIPTED].open == RS::kNo);
	CHECK(friendGame.applied == 1);
}

TEST("door share: a world state asked for again doesn't force a door the game has since closed")
{
	Fixture    f{ Unhurried() };
	const auto welcome = f.Join(1, Fixture::MakeHello("Alice"));
	REQUIRE(welcome);
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });
	DoorGame host, friendGame;

	// The host opens the door; the friend's opens with it.
	host.doors[DOOR].open = RS::kYes;
	f.fake->Deliver(1, *host.Report(DOOR));
	friendGame.Take(Received(f, 2));
	CHECK(friendGame.doors[DOOR].open == RS::kYes);

	// Later an NPC closes it in the host's game, after the host stopped watching it: nobody reports it.
	host.doors[DOOR].open = RS::kNo;
	host.lastSent.clear();

	// The host's game misses a container change and asks for the world again, and again: the session
	// still says the door is open, which the host's game knew. It stays closed.
	for (int i = 0; i < 3; ++i) {
		AskForWorld(f, 1, welcome->sessionId);
		const auto got = Received(f, 1);
		REQUIRE(WorldStates(got).size() == 1);
		REQUIRE(WorldStates(got)[0].refStates.size() == 1);
		host.Take(got);
	}
	CHECK(host.doors[DOOR].open == RS::kNo);
	CHECK(host.applied == 0);

	// The friend closes and opens it: live news, taken.
	friendGame.doors[DOOR].open = RS::kNo;
	f.fake->Deliver(2, *friendGame.Report(DOOR));
	host.Take(Received(f, 1));
	friendGame.doors[DOOR].open = RS::kYes;
	f.fake->Deliver(2, *friendGame.Report(DOOR));
	host.Take(Received(f, 1));
	CHECK(host.doors[DOOR].open == RS::kYes);
	CHECK(host.applied == 1);  // the close found it closed already

	// After a load the game's doors are the save's: the next world state is applied in full, once.
	host.doors[DOOR].open = RS::kNo;
	host.book.Clear();
	host.lastSent.clear();
	AskForWorld(f, 1, welcome->sessionId);
	host.Take(Received(f, 1));
	CHECK(host.doors[DOOR].open == RS::kYes);
	CHECK(host.applied == 2);
}

TEST("door share: a joiner's world state opens the doors the session opened, and its repeats change nothing")
{
	Fixture f{ Unhurried() };
	JoinAs(f, 1, "Alice");
	Clear(f, { 1 });
	DoorGame host, joiner;
	host.doors[DOOR].open = RS::kYes;
	f.fake->Deliver(1, *host.Report(DOOR));
	Clear(f, { 1 });

	const auto welcome = f.Join(2, Fixture::MakeHello("Bob"));
	REQUIRE(welcome);
	joiner.Take(Received(f, 2));
	CHECK(joiner.doors[DOOR].open == RS::kYes);
	CHECK(joiner.applied == 1);

	joiner.doors[DOOR].open = RS::kNo;  // its own NPC closes it
	AskForWorld(f, 2, welcome->sessionId);
	joiner.Take(Received(f, 2));
	CHECK(joiner.doors[DOOR].open == RS::kNo);
	CHECK(joiner.applied == 1);
}

TEST("door share: a reference nothing is known of does not share its open state")
{
	// Facts left as they come (not a door, no flags, no script) say nothing a player opens.
	CHECK(!DoorShare::SharesOpen(DoorShare::Facts{}));
	CHECK(!DoorShare::SharesOpen({ .doorFlags = 0x08 }));
	CHECK(!DoorShare::SharesOpen({ .scripts = 1, .quietScripts = 1 }));
	CHECK(!DoorShare::Facts{}.door);
	CHECK(DoorShare::Facts{}.scripts == 0);
	CHECK(!DoorShare::Facts{}.listedOut);
	CHECK(DoorShare::Facts{}.doorFlags == 0);
	CHECK(!DoorShare::Facts{}.loadDoor);
	CHECK(!DoorShare::Facts{}.lock);
	CHECK(!DoorShare::Polled(DoorShare::Facts{}));
}

TEST("door share: a load door's open state is each player's own; its lock is shared, and read by the poll when it has one")
{
	// A plain door: its open state and its lock, polled.
	CHECK(DoorShare::SharesOpen({ .door = true }));
	CHECK(DoorShare::Polled({ .door = true }));
	CHECK(DoorShare::Polled({ .door = true, .lock = true }));

	// A load door (an interior's, a Vault's, a workshop's): never its open state, locked or not, quiet scripts or not.
	CHECK(!DoorShare::SharesOpen({ .door = true, .loadDoor = true }));
	CHECK(!DoorShare::SharesOpen({ .door = true, .loadDoor = true, .lock = true }));
	CHECK(!DoorShare::SharesOpen({ .door = true, .doorFlags = 0x08, .loadDoor = true }));
	CHECK(!DoorShare::SharesOpen({ .door = true, .scripts = 1, .quietScripts = 1, .loadDoor = true }));  // DefaultRefOnActivate on a building's door
	// Its lock is read by the poll (a quest stage unlocking the way in); with no lock there is nothing to read.
	CHECK(DoorShare::Polled({ .door = true, .loadDoor = true, .lock = true }));
	CHECK(DoorShare::Polled({ .door = true, .scripts = 1, .quietScripts = 1, .loadDoor = true, .lock = true }));
	CHECK(!DoorShare::Polled({ .door = true, .loadDoor = true }));
	// What isn't plain stays out of the poll, load door or not.
	CHECK(!DoorShare::Polled({ .door = true, .scripts = 1, .loadDoor = true, .lock = true }));
	CHECK(!DoorShare::Polled({ .door = true, .doorFlags = DoorShare::DOOR_AUTOMATIC, .loadDoor = true, .lock = true }));
	CHECK(!DoorShare::Polled({ .door = true, .listedOut = true, .loadDoor = true, .lock = true }));
	CHECK(!DoorShare::Polled({ .door = false, .loadDoor = true, .lock = true }));

	// What a used load door reads, as shared: its lock only.
	const auto read = DoorShare::Shared(RS{ LOAD, RS::kYes, RS::kNo }, DoorShare::SharesOpen({ .door = true, .loadDoor = true, .lock = true }));
	CHECK(read.open == RS::kUnknown);
	CHECK(read.locked == RS::kNo);
	// An NPC our game runs going through one is not watched either.
	CHECK(!DoorShare::WatchesNpcOpen({ .runsHere = true, .sharesOpen = DoorShare::SharesOpen({ .door = true, .loadDoor = true }), .playerDistance = 100.0f }));
}

TEST("door share: five players go through the same load door within a second, each opening only their own")
{
	constexpr int   PLAYERS = 5;
	Server::Options options;
	options.maxPlayers = PLAYERS;  // a host's own setting: the report was a five-player session
	Fixture f{ options };
	for (int i = 1; i <= PLAYERS; ++i) {
		JoinAs(f, static_cast<PeerId>(i), std::format("Player{}", i));
	}
	Clear(f, { 1, 2, 3, 4, 5 });
	std::array<DoorGame, PLAYERS> games;

	// Everyone's poll found the building's door shut and unlocked: where it stands.
	for (auto& game : games) {
		CHECK(!game.Poll(LOAD, true));
	}

	// One after another, a fraction of a second apart, each activates it: their own door swings open as they go through.
	// Each one's word on it says its lock (as it stands) and nothing of the door's opening.
	for (int i = 0; i < PLAYERS; ++i) {
		games[i].doors[LOAD].open = RS::kYes;
		const auto report = games[i].Use(LOAD);
		REQUIRE(report);
		const auto said = Protocol::DecodeRefState(*report);
		REQUIRE(said);
		CHECK(said->open == RS::kUnknown);
		CHECK(said->locked == RS::kNo);
		f.fake->Deliver(static_cast<PeerId>(i + 1), *report);
		for (int j = 0; j < PLAYERS; ++j) {
			games[j].Take(Received(f, static_cast<PeerId>(j + 1)));
		}
		// The ones yet to go still have theirs shut, nothing moving it: their "Enter" stays theirs to press.
		for (int j = i + 1; j < PLAYERS; ++j) {
			CHECK(games[j].doors[LOAD].open == RS::kNo);
		}
	}
	for (const auto& game : games) {
		CHECK(game.applied == 0);
	}

	// The first one's door shuts behind them and they come back through it (interior to outdoors is the same kind of
	// door) while the others are still going through theirs: nothing of it moves the others' doors.
	games[0].doors[LOAD].open = RS::kNo;
	f.fake->Deliver(1, *games[0].Use(LOAD));
	for (int j = 1; j < PLAYERS; ++j) {
		games[j].doors[LOAD].open = RS::kYes;  // the others still going through theirs
		games[j].Take(Received(f, static_cast<PeerId>(j + 1)));
		CHECK(games[j].doors[LOAD].open == RS::kYes);
		CHECK(games[j].applied == 0);
	}
}

TEST("door share: a load door's lock still goes to friends: picked, or locked by a quest; its opening never comes from one")
{
	Fixture f{ Unhurried() };
	JoinAs(f, 1, "Alice");
	const auto welcome = f.Join(2, Fixture::MakeHello("Bob"));
	REQUIRE(welcome);
	Clear(f, { 1, 2 });
	DoorGame host, friendGame;
	host.doors[LOAD].locked = RS::kYes;
	friendGame.doors[LOAD].locked = RS::kYes;
	CHECK(!host.Poll(LOAD, true));
	CHECK(!friendGame.Poll(LOAD, true));

	// The friend picks the lock and goes through: the host's unlocks, and stays shut.
	friendGame.doors[LOAD].locked = RS::kNo;
	friendGame.doors[LOAD].open = RS::kYes;
	f.fake->Deliver(2, *friendGame.Use(LOAD));
	host.Take(Received(f, 1));
	CHECK(host.doors[LOAD].locked == RS::kNo);
	CHECK(host.doors[LOAD].open == RS::kNo);
	CHECK(host.applied == 1);

	// A quest locks it again in the host's game, and the poll finds it: the friend's locks too.
	host.doors[LOAD].locked = RS::kYes;
	const auto relocked = host.Poll(LOAD, true);
	REQUIRE(relocked);
	f.fake->Deliver(1, *relocked);
	friendGame.Take(Received(f, 2));
	CHECK(friendGame.doors[LOAD].locked == RS::kYes);

	// A game from before this fix still says the door is open (live, and in the session's world state): not applied.
	friendGame.doors[LOAD].open = RS::kNo;
	f.fake->Deliver(1, Protocol::Encode(RS{ LOAD, RS::kYes, RS::kYes }, MT::kReportRefState));
	friendGame.Take(Received(f, 2));
	CHECK(friendGame.doors[LOAD].open == RS::kNo);
	friendGame.book.Clear();  // a load: the next world state is taken in full
	AskForWorld(f, 2, welcome->sessionId);
	friendGame.Take(Received(f, 2));
	CHECK(friendGame.doors[LOAD].open == RS::kNo);
	CHECK(friendGame.doors[LOAD].locked == RS::kYes);
}

TEST("door share: a door whose scripts are all quiet shares its open state; any other script, or the story's, doesn't")
{
	CHECK(DoorShare::SharesOpen({ .door = true, .scripts = 1, .quietScripts = 1 }));                  // ChainedDoor
	CHECK(DoorShare::SharesOpen({ .door = true, .scripts = 2, .quietScripts = 2 }));                  // DefaultRefEnableLinkedRefOnActivate and DefaultRefOnActivate
	CHECK(!DoorShare::SharesOpen({ .door = true, .scripts = 2, .quietScripts = 1 }));                 // POI_OnOpenActivateAmbush beside PulowskShelterScript
	CHECK(!DoorShare::SharesOpen({ .door = true, .scripts = 1, .quietScripts = 1, .listedOut = true }));  // Mass Fusion's
	CHECK(!DoorShare::SharesOpen({ .door = true, .doorFlags = DoorShare::DOOR_AUTOMATIC, .scripts = 1, .quietScripts = 1 }));
	CHECK(!DoorShare::SharesOpen({ .door = false, .scripts = 1, .quietScripts = 1 }));  // an activator with such a script

	// By the VM's names, whatever their case (a reference's copy is often lower case in the game's files).
	CHECK(DoorShare::IsQuiet("ChainedDoor"));
	CHECK(DoorShare::IsQuiet("defaultrefonactivate"));
	CHECK(DoorShare::IsQuiet("DefaultRefEnableLinkedRefOnActivate"));
	CHECK(DoorShare::IsQuiet("DefaultActivateLinkOnUnlock"));
	CHECK(DoorShare::IsQuiet("defaultblockfolloweractivation"));
	// Scripts that answer the door opening, open or close it themselves, block it or are each player's own.
	for (const auto loud : { "DefaultRefOnOpen", "POI_OnOpenActivateAmbush", "DLC04:DLC04_GauntletMonkeyTrapScript", "PulowskShelterScript", "Vault111LeverScript",
			 "loadelevatordoorscript", "LoadElevatorDoorScript", "ElevatorDoorForwardActivationScript", "InvisibleDoorBlockActivationScript", "DefaultBlockActivationOnLoad",
			 "DisableEnableLinkOnActivateOnce", "StimObjectScript", "SentinelSiteDoorBlockAfterActivate", "MS17CovenantDoor", "MS17DoorLockOnLoadScript",
			 "DN130_CambridgePDDoorStateToggle", "DLC03:DLC03POI04LockedBunkerDoorScript", "REObject02FakeDoorScript",
			 "CharGenFridgeDoorScript", "ChainedDoorX", "" }) {
		CHECK(!DoorShare::IsQuiet(loud));
	}
}

TEST("door share: the quiet scripts and the never list name each once, with a reason")
{
	std::set<std::string_view> names;
	for (const auto& quiet : DoorShare::QUIET_SCRIPTS) {
		CHECK(!quiet.why.empty());
		CHECK(names.insert(quiet.script).second);
	}
	std::set<std::uint32_t> ids;
	for (const auto& form : DoorShare::NEVER) {
		CHECK(form.file == "Fallout4.esm");
		CHECK(form.id != 0 && form.id < 0x01000000);
		CHECK(!form.what.empty());
		CHECK(ids.insert(form.id).second);
	}
	CHECK(ids.contains(0x0009D568));
}

TEST("door share: a chained door the host opens from its unchained side opens for the friend")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });
	DoorGame host, friendGame;
	host.doors[CHAINED].locked = RS::kYes;
	friendGame.doors[CHAINED].locked = RS::kYes;

	// The chain (an activator) unlocks it, then the host opens it.
	host.doors[CHAINED].locked = RS::kNo;
	host.doors[CHAINED].open = RS::kYes;
	const auto report = host.Report(CHAINED);
	REQUIRE(report);
	f.fake->Deliver(1, *report);
	friendGame.Take(Received(f, 2));
	CHECK(friendGame.doors[CHAINED].locked == RS::kNo);
	CHECK(friendGame.doors[CHAINED].open == RS::kYes);
	CHECK(friendGame.applied == 2);
}

TEST("door share: a door with a script on it in one game only is not sent back and forth between the two")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });
	// A plugin only the host has puts a script on the door: its open state is that script's there, a player's here.
	DoorGame host, friendGame;
	host.doors[DOOR].facts = { .door = true, .scripts = 1 };
	host.doors[DOOR].locked = RS::kYes;
	friendGame.doors[DOOR].locked = RS::kYes;
	CHECK(!friendGame.Poll(DOOR, true));  // the friend's poll: where it stands

	// The host picks the lock: only the lock goes (the open state isn't the host's to share).
	host.doors[DOOR].locked = RS::kNo;
	const auto picked = host.Report(DOOR);
	REQUIRE(picked);
	f.fake->Deliver(1, *picked);
	friendGame.Take(Received(f, 2));
	CHECK(friendGame.doors[DOOR].locked == RS::kNo);
	// The friend's watcher reads its door shut and unlocked: what the host said, and the open state the host left out
	// is the friend's as it stood. Nothing goes back.
	CHECK(friendGame.lastSent.at(DOOR).open == RS::kNo);
	CHECK(!friendGame.Poll(DOOR, true));
	CHECK(!friendGame.Report(DOOR));

	// The friend opens it: that goes; the host's game takes the lock part (same) and sends nothing back either.
	friendGame.doors[DOOR].open = RS::kYes;
	const auto opened = friendGame.Report(DOOR);
	REQUIRE(opened);
	f.fake->Deliver(2, *opened);
	host.Take(Received(f, 1));
	CHECK(host.doors[DOOR].open == RS::kNo);  // the host's script's, left alone
	CHECK(host.lastSent.at(DOOR).open == RS::kUnknown);
	CHECK(!host.Report(DOOR));

	// What a friend's state leaves out is ours: what we last said, else what it reads; and no open state where we read none.
	const RS ours{ DOOR, RS::kYes, RS::kNo };
	CHECK(DoorShare::Heard(RS{ DOOR, RS::kUnknown, RS::kYes }, ours, true).SameState(RS{ DOOR, RS::kYes, RS::kYes }));
	CHECK(DoorShare::Heard(RS{ DOOR, RS::kNo, RS::kUnknown }, ours, true).SameState(RS{ DOOR, RS::kNo, RS::kNo }));
	CHECK(DoorShare::Heard(RS{ DOOR, RS::kNo, RS::kYes }, ours, false).SameState(RS{ DOOR, RS::kUnknown, RS::kYes }));
	CHECK(DoorShare::Heard(RS{ DOOR, RS::kUnknown, RS::kYes }, RS{}, true).SameState(RS{ DOOR, RS::kUnknown, RS::kYes }));
	CHECK(DoorShare::Heard(RS{ DOOR, RS::kNo, RS::kYes, 7 }, ours, true).playerId == 7);
}

TEST("door share: a door a script flips over and over is reported a burst, then once every few seconds, its latest state last")
{
	using Clock = DoorShare::Pace::Clock;
	const auto       t0 = Clock::time_point{} + std::chrono::hours(1);
	DoorShare::Pace pace;
	for (std::uint32_t i = 0; i < DoorShare::REPORT_BURST; ++i) {
		CHECK(pace.May(t0));
		pace.Spend(t0);
	}
	CHECK(!pace.May(t0));
	CHECK(!pace.May(t0 + DoorShare::REPORT_EVERY - std::chrono::milliseconds(1)));
	CHECK(pace.May(t0 + DoorShare::REPORT_EVERY));
	pace.Spend(t0 + DoorShare::REPORT_EVERY);
	CHECK(!pace.May(t0 + DoorShare::REPORT_EVERY));
	// Left alone long enough, a full burst again; never more than one a REPORT_EVERY over a long run.
	CHECK(pace.May(t0 + DoorShare::REPORT_EVERY * (DoorShare::REPORT_BURST + 1)));
	DoorShare::Pace run;
	int             sent = 0;
	for (auto t = t0; t < t0 + std::chrono::minutes(10); t += std::chrono::milliseconds(16)) {
		if (run.May(t)) {
			run.Spend(t);
			++sent;
		}
	}
	CHECK(sent <= static_cast<int>(DoorShare::REPORT_BURST + 600 / 2));
	CHECK(sent >= static_cast<int>(600 / 2));

	// Paced, a change is held even beside the door, and goes when it may (OnLook).
	CHECK(DoorShare::OnLook({ .quiet = true, .seen = true, .changed = true, .near = true, .paced = true }) == DoorShare::Look::kHold);
	CHECK(DoorShare::OnLook({ .quiet = false, .seen = true, .changed = true, .near = true, .paced = true }) == DoorShare::Look::kHold);
	CHECK(DoorShare::OnLook({ .quiet = true, .seen = true, .changed = false, .near = true, .paced = true }) == DoorShare::Look::kNothing);
	CHECK(DoorShare::OnLook({ .quiet = true, .seen = false, .changed = true, .near = true, .paced = true }) == DoorShare::Look::kBaseline);
}

TEST("door share: a look at a watched door: a polled door's first read is its baseline, a change goes from near and waits from far")
{
	using DoorShare::Look;
	using DoorShare::OnLook;
	// The player used it: its state goes at once (the first read too), from where they stand.
	CHECK(OnLook({ .quiet = false, .seen = false, .changed = true, .near = true }) == Look::kSend);
	CHECK(OnLook({ .quiet = false, .seen = true, .changed = true, .near = true }) == Look::kSend);
	CHECK(OnLook({ .quiet = false, .seen = true, .changed = false, .near = true }) == Look::kNothing);
	// A terminal's door down the corridor: a friend would refuse the report from here, so it waits for us to come near.
	CHECK(OnLook({ .quiet = false, .seen = false, .changed = true, .near = false }) == Look::kHold);
	CHECK(OnLook({ .quiet = false, .seen = true, .changed = true, .near = false }) == Look::kHold);
	// The poll found it loaded: where it stands is kept, not reported; a change from that is, as above.
	CHECK(OnLook({ .quiet = true, .seen = false, .changed = true, .near = true }) == Look::kBaseline);
	CHECK(OnLook({ .quiet = true, .seen = false, .changed = true, .near = false }) == Look::kBaseline);
	CHECK(OnLook({ .quiet = true, .seen = true, .changed = false, .near = true }) == Look::kNothing);
	CHECK(OnLook({ .quiet = true, .seen = true, .changed = true, .near = true }) == Look::kSend);
	CHECK(OnLook({ .quiet = true, .seen = true, .changed = true, .near = false }) == Look::kHold);
	// The session's state of it waits to be applied here: what we read is the old one, not news.
	CHECK(OnLook({ .quiet = true, .seen = true, .changed = true, .near = true, .pending = true }) == Look::kNothing);
	CHECK(OnLook({ .quiet = false, .seen = false, .changed = true, .near = true, .pending = true }) == Look::kNothing);
	CHECK(OnLook({}) == Look::kNothing);
	// Used after the poll took its state as the baseline (a load door the player walks through: no change to read): its
	// state goes once all the same, so a friend whose save has it otherwise is put right, as before the poll.
	CHECK(OnLook({ .quiet = false, .seen = true, .changed = false, .near = true, .used = true }) == Look::kSend);
	CHECK(OnLook({ .quiet = false, .seen = true, .changed = false, .near = false, .used = true }) == Look::kHold);
	CHECK(OnLook({ .quiet = false, .seen = true, .changed = false, .near = true, .pending = true, .used = true }) == Look::kNothing);
	// From how near: a friend takes a door's report from 1500 (WorldSync's ACTIVATION_REACH), a gate's from
	// SharedGates::REACH, measured from where they last saw us.
	static_assert(DoorShare::REPORT_REACH < 1500.0f);
	static_assert(DoorShare::REPORT_REACH == DoorShare::NPC_REACH);
	static_assert(SharedGates::REPORT_REACH < SharedGates::REACH);
	static_assert(SharedGates::REACH - SharedGates::REPORT_REACH >= 1500.0f - DoorShare::REPORT_REACH);
}

TEST("door share: a door is first read ten seconds after it loaded and after the loading screen ended, the later of the two")
{
	using namespace std::chrono_literals;
	using Clock = std::chrono::steady_clock;
	const Clock::time_point start{};
	static_assert(DoorShare::LOAD_SETTLE == 10s);
	// Loaded with the cell, our player in the world a moment later: a lock the cell's script sets seconds after the
	// loading screen is where the door stands here, not news.
	CHECK(!DoorShare::Settled(start, start + 3s, start + 3s));
	CHECK(!DoorShare::Settled(start, start + 3s, start + 12s));  // 9 s out of the loading screen
	CHECK(DoorShare::Settled(start, start + 3s, start + 13s));
	// Found later in the same stay (a cell that attached): ten seconds from the find.
	CHECK(!DoorShare::Settled(start + 20s, start, start + 29s));
	CHECK(DoorShare::Settled(start + 20s, start, start + 30s));
}

TEST("door share: a change held while far outlives the door's cell")
{
	using DoorShare::Look;
	using DoorShare::OnLook;
	// A quest unlocks a door across a long interior: read while far, it is held.
	CHECK(OnLook({ .quiet = true, .seen = true, .changed = true, .near = false }) == Look::kHold);
	// The door's 3D goes (its cell unloads) before we come near: the entry stays, its last-sent state still the old one.
	CHECK(DoorShare::KeptWhenGone(true));
	// The door is back and we are near: the same look now reads as the change and sends it.
	CHECK(OnLook({ .quiet = true, .seen = true, .changed = true, .near = true }) == Look::kSend);
	// An entry with nothing held is forgotten with the door, as before.
	CHECK(!DoorShare::KeptWhenGone(false));
}

TEST("door share: a plain door a script unlocks and opens in the host's game does the same for the friend once the host is near it")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });
	DoorGame host, friendGame;
	host.doors[DOOR].locked = RS::kYes;
	friendGame.doors[DOOR].locked = RS::kYes;

	// The poll comes across the door locked and shut, in both games: where it stands, nothing sent.
	CHECK(!host.Poll(DOOR, false));
	CHECK(!friendGame.Poll(DOOR, true));
	CHECK(!host.Poll(DOOR, true));
	CHECK(Count(Received(f, 2), MT::kRefStateChanged) == 0);

	// A quest stage unlocks it in the host's game, with the host across the building: kept until they come near.
	host.doors[DOOR].locked = RS::kNo;
	CHECK(!host.Poll(DOOR, false));
	CHECK(host.held.contains(DOOR));
	CHECK(!host.Poll(DOOR, false));
	CHECK(Count(Received(f, 2), MT::kRefStateChanged) == 0);

	// Near: reported once; the friend's unlocks, and their own poll doesn't send it back.
	const auto report = host.Poll(DOOR, true);
	REQUIRE(report);
	CHECK(!host.held.contains(DOOR));
	CHECK(!host.Poll(DOOR, true));
	f.fake->Deliver(1, *report);
	friendGame.Take(Received(f, 2));
	CHECK(friendGame.doors[DOOR].locked == RS::kNo);
	CHECK(friendGame.applied == 1);
	CHECK(!friendGame.Poll(DOOR, true));

	// The script opens it too, with the host still near: the friend's opens.
	host.doors[DOOR].open = RS::kYes;
	const auto opened = host.Poll(DOOR, true);
	REQUIRE(opened);
	f.fake->Deliver(1, *opened);
	friendGame.Take(Received(f, 2));
	CHECK(friendGame.doors[DOOR].open == RS::kYes);
	CHECK(friendGame.applied == 2);

	// A change that goes back before the host comes near is nothing: the session's word still stands.
	host.doors[DOOR].open = RS::kNo;
	CHECK(!host.Poll(DOOR, false));
	host.doors[DOOR].open = RS::kYes;
	CHECK(!host.Poll(DOOR, true));
	CHECK(Count(Received(f, 2), MT::kRefStateChanged) == 0);
}

TEST("door share: the poll reports no door the save has open already, and reads only plain doors")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	Clear(f, { 1 });
	DoorGame host;

	// A save with the door open, and a locked chained door: where they stand, nothing sent as the host walks past.
	host.doors[DOOR].open = RS::kYes;
	host.doors[CHAINED].locked = RS::kYes;
	CHECK(!host.Poll(DOOR, true));
	CHECK(!host.Poll(CHAINED, true));
	CHECK(host.quiet.contains(DOOR) && host.quiet.contains(CHAINED));

	// An elevator's doors, an automatic door, a scripted door: not polled, whatever they do (their locks are still
	// shared when the player uses them).
	for (const auto ref : { ELEVATOR, CAR, AUTOMATIC, SCRIPTED }) {
		host.doors[ref].open = RS::kYes;
		CHECK(!host.Poll(ref, true));
		CHECK(!host.quiet.contains(ref));
	}
	host.doors[SCRIPTED].locked = RS::kNo;
	CHECK(!host.Poll(SCRIPTED, true));
	CHECK(host.Report(SCRIPTED));

	// The player then uses the open door: shut, reported as ever.
	host.doors[DOOR].open = RS::kNo;
	CHECK(host.Report(DOOR));
	CHECK(!host.Poll(DOOR, true));

	// After a load the game's doors are the save's: the poll takes them as they stand, once more.
	host.lastSent.clear();
	host.quiet.clear();
	host.doors[DOOR].open = RS::kYes;
	CHECK(!host.Poll(DOOR, true));
	CHECK(host.lastSent.at(DOOR).open == RS::kYes);
}

TEST("door share: only a plain door near our player that an NPC our game runs opens is watched")
{
	const DoorShare::NpcOpen ours{ .runsHere = true, .sharesOpen = true, .loadDoor = false, .playerDistance = 400.0f };
	CHECK(DoorShare::WatchesNpcOpen(ours));
	auto open = ours;
	open.runsHere = false;  // a friend's NPC (our copy has its AI off), or a stand-in
	CHECK(!DoorShare::WatchesNpcOpen(open));
	open = ours;
	open.sharesOpen = false;  // an elevator's door, an automatic door, a scripted one
	CHECK(!DoorShare::WatchesNpcOpen(open));
	open = ours;
	open.loadDoor = true;
	CHECK(!DoorShare::WatchesNpcOpen(open));
	open = ours;
	open.playerDistance = DoorShare::NPC_REACH + 1.0f;  // the friend would refuse our report of it
	CHECK(!DoorShare::WatchesNpcOpen(open));
	open.playerDistance = DoorShare::NPC_REACH;
	CHECK(DoorShare::WatchesNpcOpen(open));
	static_assert(DoorShare::NPC_REACH < 1500.0f);
	CHECK(!DoorShare::WatchesNpcOpen(DoorShare::NpcOpen{}));
}

TEST("door share: a door an NPC the host's game runs walks through opens and closes behind it in the friend's game")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });
	DoorGame host, friendGame;

	// Our NPC opens the door; the door goes on watch.
	REQUIRE(DoorShare::WatchesNpcOpen({ .runsHere = true, .sharesOpen = DoorShare::SharesOpen(host.doors[DOOR].facts), .playerDistance = 300.0f }));
	host.doors[DOOR].open = RS::kYes;
	f.fake->Deliver(1, *host.Report(DOOR));
	friendGame.Take(Received(f, 2));
	CHECK(friendGame.doors[DOOR].open == RS::kYes);

	// It closes behind the NPC a moment later: still watched, so the friend's closes too.
	host.doors[DOOR].open = RS::kNo;
	f.fake->Deliver(1, *host.Report(DOOR));
	friendGame.Take(Received(f, 2));
	CHECK(friendGame.doors[DOOR].open == RS::kNo);
	CHECK(friendGame.applied == 2);

	// The friend's own NPC opens it later: the host takes it the same way, and doesn't report it back.
	friendGame.doors[DOOR].open = RS::kYes;
	f.fake->Deliver(2, *friendGame.Report(DOOR));
	host.Take(Received(f, 1));
	CHECK(host.doors[DOOR].open == RS::kYes);
	CHECK(!host.Report(DOOR));

	// An NPC through a load door or a scripted door: not watched, nothing sent.
	CHECK(!DoorShare::WatchesNpcOpen({ .runsHere = true, .sharesOpen = true, .loadDoor = true, .playerDistance = 300.0f }));
	CHECK(!DoorShare::WatchesNpcOpen({ .runsHere = true, .sharesOpen = DoorShare::SharesOpen(host.doors[SCRIPTED].facts), .playerDistance = 300.0f }));
}

TEST("door share: the walk of the attached cells reads a few references a frame, every cell of a pass, then rests")
{
	using namespace std::chrono_literals;
	DoorShare::Walk walk;
	const auto      t0 = DoorShare::Walk::Clock::time_point{} + 10s;
	REQUIRE(walk.Due(t0));
	CHECK(walk.Cell() == 0);

	// Two cells: 300 references, then 100. The first takes two frames (256, then 44), the second one.
	walk.Begin({ 0x1001, 0x1002 }, t0);
	CHECK(!walk.Due(t0));
	CHECK(walk.Cell() == 0x1001);
	CHECK(walk.From() == 0);
	CHECK(walk.Chunk(300) == DoorShare::FIND_PER_FRAME);
	walk.Read(DoorShare::FIND_PER_FRAME, 300, t0);
	CHECK(walk.Cell() == 0x1001);
	CHECK(walk.From() == DoorShare::FIND_PER_FRAME);
	CHECK(walk.Chunk(300) == 300 - DoorShare::FIND_PER_FRAME);
	walk.Read(300 - DoorShare::FIND_PER_FRAME, 300, t0);
	CHECK(walk.Cell() == 0x1002);
	CHECK(walk.From() == 0);
	CHECK(walk.Chunk(100) == 100);
	walk.Read(100, 100, t0 + 50ms);
	CHECK(walk.Cell() == 0);
	CHECK(walk.Passes() == 1);

	// The rest: no pass until FIND_REST after the last ended.
	CHECK(!walk.Due(t0 + 50ms));
	CHECK(!walk.Due(t0 + 50ms + DoorShare::FIND_REST - 1ms));
	CHECK(walk.Due(t0 + 50ms + DoorShare::FIND_REST));

	// A cell that lost references since the last frame is done with; one detached is skipped; an empty cell too.
	walk.Begin({ 0x1001, 0x1002, 0x1003 }, t0 + 2s);
	walk.Read(DoorShare::FIND_PER_FRAME, 300, t0 + 2s);
	CHECK(walk.Chunk(200) == 0);
	walk.Read(0, 200, t0 + 2s);
	CHECK(walk.Cell() == 0x1002);
	walk.Skip(t0 + 2s);
	CHECK(walk.Cell() == 0x1003);
	CHECK(walk.Chunk(0) == 0);
	walk.Read(0, 0, t0 + 2s);
	CHECK(walk.Cell() == 0);
	CHECK(walk.Passes() == 2);

	// Nothing attached: nothing to walk, and the rest begins.
	walk.Begin({}, t0 + 4s);
	CHECK(walk.Cell() == 0);
	CHECK(!walk.Due(t0 + 4s));
	CHECK(walk.Due(t0 + 4s + DoorShare::FIND_REST));

	// Cheap enough to run every frame: a big interior's pass is over in well under a second.
	static_assert(8000 / DoorShare::FIND_PER_FRAME < 60);
}

TEST("doors: the poll stops at its budget and the walk waits for the next frame")
{
	using namespace std::chrono_literals;
	const auto              t0 = DoorShare::Budget::Clock::time_point{} + 10s;
	const DoorShare::Budget budget{ t0 };

	// Spent from POLL_BUDGET on.
	CHECK(!budget.Spent(t0));
	CHECK(!budget.Spent(t0 + DoorShare::POLL_BUDGET - 1us));
	CHECK(budget.Spent(t0 + DoorShare::POLL_BUDGET));

	// A frame's poll, each door taking a_cost: how many it reads of a_left, and how often it looked at the clock.
	struct Frame
	{
		std::size_t polled = 0;
		int         looks = 0;
	};
	const auto poll = [&](std::size_t a_left, std::chrono::microseconds a_cost) {
		Frame frame;
		auto  t = t0;
		frame.polled = budget.Poll(
			a_left, [&] { ++frame.looks; return t; }, [&] { t += a_cost; });
		return frame;
	};
	// Cheap doors: all POLL_PER_FRAME read, the clock looked at before every POLL_CHECK_EVERY-th but the first.
	static_assert(DoorShare::POLL_PER_FRAME % DoorShare::POLL_CHECK_EVERY == 0);
	auto frame = poll(100, 1us);
	CHECK(frame.polled == DoorShare::POLL_PER_FRAME);
	CHECK(frame.looks == static_cast<int>(DoorShare::POLL_PER_FRAME / DoorShare::POLL_CHECK_EVERY - 1));
	// Fewer doors left than a frame reads: those.
	CHECK(poll(5, 1us).polled == 5);
	CHECK(poll(0, 1us).polled == 0);
	// Slow doors (20 us each): it stops at the first look past the budget, before the 16th door (320 us gone).
	CHECK(poll(100, 20us).polled == 16);
	// Doors slower than the whole budget: a frame still reads the first few, never none.
	CHECK(poll(100, 1000us).polled == DoorShare::POLL_CHECK_EVERY);

	// The walk after the poll (Budget::WalkCap; Walk::Allowed keeps whether it waited): a full chunk with half the budget
	// left, half a chunk with less, none once it is spent.
	CHECK(budget.WalkCap(t0 + 100us, false) == DoorShare::FIND_PER_FRAME);
	CHECK(budget.WalkCap(t0 + DoorShare::POLL_BUDGET / 2, false) == DoorShare::FIND_PER_FRAME / 2);
	CHECK(budget.WalkCap(t0 + DoorShare::POLL_BUDGET, false) == 0);
	// ... but a walk that waited last frame reads a little all the same: a poll spending every frame doesn't stop it.
	CHECK(budget.WalkCap(t0 + DoorShare::POLL_BUDGET, true) == DoorShare::FIND_MIN);
	CHECK(budget.WalkCap(t0 + 100us, true) == DoorShare::FIND_PER_FRAME);

	// The walk's chunk under a cap: no more than the cap, nothing at a cap of none, and the cell is read on from there.
	DoorShare::Walk walk;
	walk.Begin({ 0x1001 }, t0);
	CHECK(walk.Chunk(300, 0) == 0);
	walk.Read(0, 300, t0);
	CHECK(walk.Cell() == 0x1001);
	CHECK(walk.From() == 0);
	CHECK(walk.Chunk(300, DoorShare::FIND_PER_FRAME / 2) == DoorShare::FIND_PER_FRAME / 2);
	walk.Read(DoorShare::FIND_PER_FRAME / 2, 300, t0);
	CHECK(walk.From() == DoorShare::FIND_PER_FRAME / 2);
	CHECK(walk.Chunk(300, DoorShare::FIND_MIN) == DoorShare::FIND_MIN);
	CHECK(walk.Chunk(140, DoorShare::FIND_PER_FRAME) == 140 - DoorShare::FIND_PER_FRAME / 2);

	// The cap halves only within reason: half a chunk and the minimum are reads, not none.
	static_assert(DoorShare::FIND_MIN > 0 && DoorShare::FIND_MIN <= DoorShare::FIND_PER_FRAME / 2);
}

TEST("doors: a poll that spends the budget every frame still lets the walk finish its pass, more slowly")
{
	using namespace std::chrono_literals;
	using Clock = DoorShare::Walk::Clock;

	// The walk of one frame as WorldSync's FindDoors runs it, after the frame's poll ended at a_pollEnd: what the budget
	// leaves (Walk::Allowed), read from the cell. a_refs: each cell's reference count.
	const auto frame = [](DoorShare::Walk& a_walk, Clock::time_point a_start, Clock::time_point a_pollEnd, const std::map<std::uint32_t, std::size_t>& a_refs) {
		const DoorShare::Budget budget{ a_start };
		const auto              cap = a_walk.Allowed(budget, a_pollEnd);
		if (cap == 0 || a_walk.Cell() == 0) {
			return std::size_t{ 0 };
		}
		const auto total = a_refs.at(a_walk.Cell());
		const auto read = a_walk.Chunk(total, cap);
		a_walk.Read(read, total, a_pollEnd);
		return read;
	};
	const std::map<std::uint32_t, std::size_t> refs{ { 0x1001, 300 }, { 0x1002, 300 }, { 0x1003, 300 } };

	// Every frame's poll goes over the budget: the walk reads FIND_MIN every other frame, and the pass still ends.
	{
		DoorShare::Walk walk;
		auto            t = Clock::time_point{} + 10s;
		walk.Begin({ 0x1001, 0x1002, 0x1003 }, t);
		int         frames = 0, idle = 0;
		std::size_t read = 0;
		while (walk.Passes() == 0 && frames < 1000) {
			const auto n = frame(walk, t, t + DoorShare::POLL_BUDGET + 50us, refs);
			read += n;
			idle += n == 0 ? 1 : 0;
			CHECK(n == 0 || n <= DoorShare::FIND_MIN);
			++frames;
			t += 16ms;
		}
		CHECK(walk.Passes() == 1);
		CHECK(read == 900);
		// 900 references, FIND_MIN every other frame: 60 frames (a second at 60 a second), not the 6 of a frame with
		// the budget left.
		CHECK(idle > 0);
		CHECK(frames <= static_cast<int>(2 * ((300 + DoorShare::FIND_MIN - 1) / DoorShare::FIND_MIN) * 3));
	}

	// The budget never spent: FIND_PER_FRAME a frame, two frames a cell.
	{
		DoorShare::Walk walk;
		auto            t = Clock::time_point{} + 10s;
		walk.Begin({ 0x1001, 0x1002, 0x1003 }, t);
		int frames = 0;
		while (walk.Passes() == 0 && frames < 1000) {
			CHECK(frame(walk, t, t + 10us, refs) > 0);
			++frames;
			t += 16ms;
		}
		CHECK(frames == 6);
	}

	// A frame that waited, then one with the budget left: the full chunk again, and the wait is forgotten.
	{
		DoorShare::Walk walk;
		const auto      t = Clock::time_point{} + 10s;
		walk.Begin({ 0x1001 }, t);
		CHECK(frame(walk, t, t + DoorShare::POLL_BUDGET, refs) == 0);
		CHECK(frame(walk, t, t + 10us, refs) == DoorShare::FIND_PER_FRAME);
		CHECK(frame(walk, t, t + DoorShare::POLL_BUDGET, refs) == 0);
	}
}

TEST("door share: a friend's door refused as it came is offered again until it is taken, a later state of the door comes, or a minute has passed")
{
	using Refused = DoorShare::Refused;
	using namespace std::chrono_literals;
	constexpr std::uint32_t THE_DOOR = 0x0001A001, THE_OTHER = 0x0001A002;
	const Refused::Clock::time_point t0{ 1h };
	Refused refused;
	CHECK(refused.Due(t0).empty());

	// The host opens the door as the friend's game still has the host's stand-in unplaced (just through a load door).
	refused.Keep(RS{ THE_DOOR, RS::kYes, RS::kUnknown, 1 }, t0);
	auto due = refused.Due(t0);
	REQUIRE(due.size() == 1);
	CHECK(due.front().open == RS::kYes);
	CHECK(refused.Due(t0 + Refused::RETRY / 2).empty());  // not every frame

	// Refused again (still far): kept with its first refusal's time, the latest state of the door.
	refused.Keep(RS{ THE_DOOR, RS::kNo, RS::kUnknown, 1 }, t0 + Refused::RETRY);
	due = refused.Due(t0 + Refused::RETRY);
	REQUIRE(due.size() == 1);
	CHECK(due.front().open == RS::kNo);

	// Taken once the stand-in is near: nothing more.
	refused.Settled(THE_DOOR);
	CHECK(refused.Due(t0 + 2 * Refused::RETRY).empty());
	CHECK(refused.Size() == 0);

	// One from across the map stays refused: given up after KEEP.
	refused.Keep(RS{ THE_OTHER, RS::kYes, RS::kUnknown, 2 }, t0);
	CHECK(refused.Due(t0 + Refused::KEEP - 1s).size() == 1);
	refused.Keep(RS{ THE_OTHER, RS::kYes, RS::kUnknown, 2 }, t0 + Refused::KEEP - 1s);
	CHECK(refused.Due(t0 + Refused::KEEP).empty());
	CHECK(refused.Expired() == 1);

	// The session ends (or a save loads): nothing kept goes into the next.
	refused.Keep(RS{ THE_DOOR, RS::kYes, RS::kUnknown, 1 }, t0 + 2min);
	refused.Clear();
	CHECK(refused.Due(t0 + 3min).empty());
}

TEST("door share: a door unlocked far from our player stays unlocked whatever a friend's locked one says, and is unlocked for all once we are near")
{
	for (const bool friendFirst : { true, false }) {  // the friend's locked state comes before our poll has read the unlock, or after
		Fixture f;
		JoinAs(f, 1, "Alice");
		JoinAs(f, 2, "Bob");
		Clear(f, { 1, 2 });
		DoorGame host, friendGame;
		host.doors[DOOR].locked = friendGame.doors[DOOR].locked = RS::kYes;
		CHECK(!host.Poll(DOOR, false));
		CHECK(!friendGame.Poll(DOOR, true));

		host.doors[DOOR].locked = RS::kNo;  // a scene unlocks and opens it, the host across the hall
		host.doors[DOOR].open = RS::kYes;
		if (!friendFirst) {
			CHECK(!host.Poll(DOOR, false));
			CHECK(host.held.contains(DOOR));
		}
		// An older game's press on its locked door still says so.
		f.fake->Deliver(2, Protocol::Encode(RS{ DOOR, RS::kNo, RS::kYes }, MT::kReportRefState));
		host.Take(Received(f, 1));
		CHECK(host.unlocksKept == 1);
		CHECK(host.doors[DOOR].locked == RS::kNo);
		CHECK(host.doors[DOOR].open == RS::kYes);

		// Someone joins meanwhile: locked, as the session has it. The host comes near: unlocked for everyone.
		JoinAs(f, 3, "Cleo");
		DoorGame joiner;
		joiner.doors[DOOR].locked = RS::kYes;
		joiner.Take(Received(f, 3));
		CHECK(joiner.doors[DOOR].locked == RS::kYes);
		CHECK(!host.Poll(DOOR, false));
		const auto said = host.Poll(DOOR, true);
		REQUIRE(said);
		f.fake->Deliver(1, *said);
		friendGame.Take(Received(f, 2));
		joiner.Take(Received(f, 3));
		CHECK(friendGame.doors[DOOR].locked == RS::kNo);
		CHECK(joiner.doors[DOOR].locked == RS::kNo);

		// One who joins after it is told too.
		JoinAs(f, 4, "Dora");
		DoorGame late;
		late.doors[DOOR].locked = RS::kYes;
		late.Take(Received(f, 4));
		CHECK(late.doors[DOOR].locked == RS::kNo);
	}
}

TEST("door share: a door a script locks again is locked for the friend too, and one it locks again before we said it was open is no news")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });
	DoorGame host, friendGame;
	host.doors[DOOR].locked = friendGame.doors[DOOR].locked = RS::kYes;
	CHECK(!host.Poll(DOOR, false));
	CHECK(!friendGame.Poll(DOOR, true));

	host.doors[DOOR].locked = RS::kNo;
	CHECK(!host.Poll(DOOR, false));
	host.doors[DOOR].locked = RS::kYes;
	CHECK(!host.Poll(DOOR, true));
	CHECK(!host.Use(DOOR));

	host.doors[DOOR].locked = RS::kNo;
	auto said = host.Poll(DOOR, true);
	REQUIRE(said);
	f.fake->Deliver(1, *said);
	friendGame.Take(Received(f, 2));
	CHECK(friendGame.doors[DOOR].locked == RS::kNo);

	host.doors[DOOR].locked = RS::kYes;
	said = host.Poll(DOOR, true);
	REQUIRE(said);
	f.fake->Deliver(1, *said);
	friendGame.Take(Received(f, 2));
	CHECK(friendGame.doors[DOOR].locked == RS::kYes);
	CHECK(friendGame.unlocksKept == 0);
}

TEST("door share: a lock that came back in both games unsaid is unlocked for the friend too when one player opens it again")
{
	for (const bool hostOpens : { true, false }) {
		for (const auto ref : { DOOR, LOAD, SCRIPTED }) {
			Fixture f;
			JoinAs(f, 1, "Alice");
			JoinAs(f, 2, "Bob");
			Clear(f, { 1, 2 });
			DoorGame   host, friendGame;
			auto&      opener = hostOpens ? host : friendGame;
			auto&      other = hostOpens ? friendGame : host;
			const auto openerPeer = hostOpens ? 1 : 2;
			const auto otherPeer = hostOpens ? 2 : 1;

			// The session hears that it is unlocked.
			host.doors[ref].locked = friendGame.doors[ref].locked = RS::kYes;
			CHECK(!host.Use(ref));
			host.doors[ref].locked = RS::kNo;
			auto said = host.Report(ref);
			REQUIRE(said);
			f.fake->Deliver(1, *said);
			friendGame.Take(Received(f, 2));
			host.Take(Received(f, 1));
			CHECK(friendGame.doors[ref].locked == RS::kNo);

			// Both games lock it again with neither watching it (a cell reset): nobody says so.
			for (auto* game : { &host, &friendGame }) {
				game->lastSent.erase(ref);
				game->doors[ref].locked = RS::kYes;
			}
			CHECK(!opener.Use(ref));
			opener.doors[ref].locked = RS::kNo;
			said = opener.Report(ref);
			REQUIRE(said);
			f.fake->Deliver(openerPeer, *said);
			other.Take(Received(f, otherPeer));
			CHECK(other.doors[ref].locked == RS::kNo);
			// ...and nothing goes back and forth.
			CHECK(!other.Report(ref));
			CHECK(Count(Received(f, openerPeer), MT::kRefStateChanged) == 0);
		}
	}
}

TEST("door share: a press on a lock that stays locked is said to nobody, on any door; an unlocked one still puts a friend's lock right")
{
	for (const auto ref : { DOOR, LOAD, SCRIPTED }) {
		for (const bool polled : { true, false }) {
			DoorGame game;
			game.doors[ref].locked = RS::kYes;
			if (polled) {
				CHECK(!game.Poll(ref, true));
			}
			CHECK(!game.Use(ref));
			CHECK(!game.Use(ref));
			CHECK(!game.Report(ref));
			game.doors[ref].locked = RS::kNo;  // picked, or its key used
			CHECK(game.Report(ref));
			CHECK(game.Use(ref));
		}
	}

	using DoorShare::Look;
	using DoorShare::OnLook;
	CHECK(OnLook({ .seen = true, .near = true, .locked = true, .used = true }) == Look::kBaseline);
	CHECK(OnLook({ .seen = true, .near = false, .locked = true, .used = true }) == Look::kBaseline);
	CHECK(OnLook({ .changed = true, .near = true, .locked = true, .used = true }) == Look::kBaseline);
	CHECK(OnLook({ .seen = true, .changed = true, .near = true, .locked = true, .used = true }) == Look::kSend);
	CHECK(OnLook({ .seen = true, .near = true, .locked = true }) == Look::kNothing);
	CHECK(OnLook({ .seen = true, .near = true, .pending = true, .locked = true, .used = true }) == Look::kNothing);
}

TEST("door share: a friend's refused door isn't offered again over our player's later change of it, sent or held")
{
	using Refused = DoorShare::Refused;
	using namespace std::chrono_literals;
	constexpr std::uint32_t THE_DOOR = 0x0001A001;
	const Refused::Clock::time_point t0{ 1h };

	// The host opens the door as they come through a load door; our game refuses it (their stand-in isn't placed yet).
	const RS hostOpen{ THE_DOOR, RS::kYes, RS::kUnknown, 1 };
	// Then our player closes it, near enough to say so: our report goes, the book has ours.
	DoorShare::Watch look;
	look.seen = true;
	look.changed = true;
	look.near = true;
	for (const bool near : { true, false }) {  // said now, or held until we are near
		look.near = near;
		Refused refused;
		DoorShare::Book book;
		refused.Keep(hostOpen, t0);
		const auto said = DoorShare::OnLook(look);
		CHECK(said == (near ? DoorShare::Look::kSend : DoorShare::Look::kHold));
		REQUIRE(DoorShare::OursSupersedes(said));
		refused.Settled(THE_DOOR);
		book.Sent(RS{ THE_DOOR, RS::kNo, RS::kUnknown, 0 });
		// The host's stand-in arrives: nothing older is offered over ours. (Offered, the book would take it: a state
		// other than the last said, and the door would open here while the session has it shut.)
		CHECK(refused.Due(t0 + Refused::RETRY).empty());
		CHECK(book.Take(hostOpen));
	}

	// Nothing of ours (no change, a first read taken as where it stands, a friend's state still being applied) leaves a
	// refused report where it was.
	DoorShare::Watch quiet;
	quiet.seen = true;
	CHECK(!DoorShare::OursSupersedes(DoorShare::OnLook(quiet)));
	DoorShare::Watch first;
	first.quiet = true;
	CHECK(!DoorShare::OursSupersedes(DoorShare::OnLook(first)));
	DoorShare::Watch pending = look;
	pending.pending = true;
	CHECK(!DoorShare::OursSupersedes(DoorShare::OnLook(pending)));
}

TEST("door share: another player's lock is taken only on a lock our player can still open")
{
	CHECK(DoorShare::TakesFriendsLock(0, false));    // Novice
	CHECK(DoorShare::TakesFriendsLock(75, false));   // Master: a pick still opens it
	CHECK(DoorShare::TakesFriendsLock(100, false));  // a leveled lock at its highest
	CHECK(!DoorShare::TakesFriendsLock(255, false));  // a key's: no pick opens it
	CHECK(!DoorShare::TakesFriendsLock(253, false));  // a terminal's, barred, chained or inaccessible
	CHECK(DoorShare::TakesFriendsLock(255, true));    // ... unless our player carries its key
}
