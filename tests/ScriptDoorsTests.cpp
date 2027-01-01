// Doors only a quest's script opens, shared by the stage that opens them (src/game/ScriptDoors.h): Vault 114's gear
// door, which the host opened with its console while the friend's stayed shut (2026-10-19). What a game reports, when
// it sets a friend's stage, and the stage's way through the session server to a friend and to a late joiner. The
// Prydwen moored at Boston Airport is on the same list (2026-10-27): a stage enables it, so it needs no loading.

#include "ServerFixture.h"

#include "game/DoorShare.h"
#include "game/ScriptDoors.h"

#include <algorithm>

using namespace TestServer;

namespace
{
	using ScriptDoors::Act;
	using ScriptDoors::Book;
	using ScriptDoors::Look;
	using Clock = ScriptDoors::Clock;
	using namespace std::chrono_literals;

	// Fallout4.esm: DN142 (Vault 114, a dungeon quest), its stage 50 that opens the gear door, the door.
	constexpr std::uint32_t DN142 = 0x0013B747;
	constexpr std::uint16_t OPENS = 50;
	constexpr std::uint32_t GEAR_DOOR = 0x000B25D1;
	constexpr std::size_t   VAULT_114 = 0;  // its place in ScriptDoors::DOORS

	// Fallout4.esm: BoSEnable (an internal quest, start-game-enabled), its stage 15 that enables the Prydwen moored
	// at Boston Airport, and the marker it enables (the airship's parts are its enable-parent children).
	constexpr std::uint32_t BOS_ENABLE = 0x001851A0;
	constexpr std::uint16_t MOORS = 15;
	constexpr std::uint32_t PRYDWEN_REF = 0x00184FD9;
	constexpr std::size_t   PRYDWEN = 1;

	// DLCCoast.esm: DLC03_V118_Intro (Vault 118's intercom), its stage 100 that opens the gear door, the door.
	constexpr std::uint32_t V118_INTRO = 0x0003389A;
	constexpr std::uint16_t LETS_IN = 100;
	constexpr std::uint32_t V118_DOOR = 0x000338E0;
	constexpr std::size_t   VAULT_118 = 2;

	// Fallout4.esm: DN017 (ArcJet Systems), its stage 85 that puts the engine core's power on, the control room's door.
	constexpr std::uint32_t DN017 = 0x00080834;
	constexpr std::uint16_t POWER_ON = 85;
	constexpr std::size_t   ARCJET = 3;

	// The quests as a game with Fallout4.esm (its load-order byte is 00) and Far Harbor (03 here) loaded has them.
	const std::vector<std::uint32_t> QUESTS{ DN142, BOS_ENABLE, 0x03000000 | V118_INTRO };

	// At the door, in the world, the quest running: what a friend's game sees once it walks up to the vault.
	Look AtTheDoor(bool a_done = false)
	{
		return { .running = true, .done = a_done, .doorLoaded = true, .canApply = true };
	}

	Look Elsewhere(bool a_done = false)
	{
		return { .running = true, .done = a_done, .doorLoaded = false, .canApply = true };
	}

	// Looks at the door every half second from a_from for a_for, as WorldSync does; what each look said.
	std::vector<Act> LookFor(Book& a_book, const Look& a_look, Clock::time_point& a_now, Clock::duration a_for, std::size_t a_door = VAULT_114)
	{
		std::vector<Act> acts;
		for (const auto end = a_now + a_for; a_now < end; a_now += 500ms) {
			acts.push_back(a_book.See(a_door, a_look, a_now));
		}
		return acts;
	}

	std::size_t CountOf(const std::vector<Act>& a_acts, Act a_act)
	{
		return static_cast<std::size_t>(std::ranges::count(a_acts, a_act));
	}
}

TEST("script doors: the list holds Vault 114's gear door (DN142's 50) and only stages it was checked for")
{
	REQUIRE(ScriptDoors::DOORS.size() == 4);
	const auto& vault = ScriptDoors::DOORS[VAULT_114];
	CHECK(vault.file == "Fallout4.esm");
	CHECK(vault.quest == DN142);
	CHECK(vault.stage == OPENS);
	CHECK(vault.door == GEAR_DOOR);
	CHECK(vault.loaded);  // the stage plays the door's animation: only once it is loaded
	const auto& prydwen = ScriptDoors::DOORS[PRYDWEN];
	CHECK(prydwen.file == "Fallout4.esm");
	CHECK(prydwen.quest == BOS_ENABLE);
	CHECK(prydwen.stage == MOORS);
	CHECK(prydwen.door == PRYDWEN_REF);
	CHECK(!prydwen.loaded);  // the stage enables it: from anywhere
	const auto& v118 = ScriptDoors::DOORS[VAULT_118];
	CHECK(v118.file == "DLCCoast.esm");
	CHECK(v118.quest == V118_INTRO);
	CHECK(v118.stage == LETS_IN);
	CHECK(v118.door == V118_DOOR);
	CHECK(v118.loaded);
	CHECK(v118.effect == 0);
	CHECK(ScriptDoors::Find(QUESTS, 0x03000000 | V118_INTRO, LETS_IN) == VAULT_118);
	CHECK(!ScriptDoors::Find({ DN142, BOS_ENABLE, 0 }, V118_INTRO, LETS_IN));  // no Far Harbor here
	CHECK(ScriptDoors::Owns("DLCCoast.esm", V118_INTRO, LETS_IN));
	CHECK(!ScriptDoors::Owns("Fallout4.esm", V118_INTRO, LETS_IN));
	for (const std::uint16_t own : std::initializer_list<std::uint16_t>{ 5, 10, 15, 21, 200, 250, 300 }) {  // the talk, the receptionist's money, the front desk's scenes
		CHECK(!ScriptDoors::Owns("DLCCoast.esm", V118_INTRO, own));
	}
	for (const auto& door : ScriptDoors::DOORS) {
		// IDs within their file, with no load-order byte: the game adds its own.
		CHECK(door.quest != 0 && (door.quest >> 24) == 0);
		CHECK(door.door != 0 && (door.door >> 24) == 0);
		CHECK(!door.what.empty());
		CHECK(!door.state.empty());
	}
	CHECK(ScriptDoors::Find(QUESTS, BOS_ENABLE, MOORS) == PRYDWEN);
	CHECK(!ScriptDoors::Find(QUESTS, BOS_ENABLE, 10));   // BoSEnable's 10, the Brotherhood's airport base, is Shadow of Steel's (BoS201, QuestSync's)
	CHECK(!ScriptDoors::Find(QUESTS, BOS_ENABLE, 200));  // its 200, the airship destroyed, is a faction ending's
	CHECK(!ScriptDoors::Find(QUESTS, 0x0001CC2A, 130));  // Out of Time's 130 enables the flyover only in a demo (DemoVSAirship)
	CHECK(!ScriptDoors::Find({ DN142, 0 }, BOS_ENABLE, MOORS));  // Fallout4.esm not loaded (never, but the rule holds)

	// What the host used to open it (2026-10-19's report named 00145DA1 and 00145DA2): the console VaultDoorConsole01,
	// an activator whose script sets the stage, and the furniture it links to, NPCVaultConsoleActivate, the lever the
	// player pulls. Neither is a door: their open state is nobody's to share (DoorShare), the stage is.
	CHECK(!DoorShare::SharesOpen({ .door = false, .scripts = 1 }));  // the console (VaultDoorConsoleScript)
	CHECK(!DoorShare::SharesOpen({ .door = false }));                // its furniture, and the gear door itself (an activator)
	CHECK(ScriptDoors::Find(QUESTS, DN142, OPENS) == VAULT_114);
	CHECK(!ScriptDoors::Find(QUESTS, DN142, 5));        // DN142's other stages are its own
	CHECK(!ScriptDoors::Find(QUESTS, 0x000B8464, 15));  // Vault 81's console: V81_00_Intro's 15 starts the intercom talk (QuestSync's)
	CHECK(!ScriptDoors::Find(QUESTS, 0x0001F25E, 50));  // MQ104, the story quest that leads there
	CHECK(!ScriptDoors::Find({ 0 }, 0, OPENS));         // a door whose plugin isn't loaded is never matched
	CHECK(!ScriptDoors::Find({}, DN142, OPENS));        // nor before the game's data is loaded

	// DN142 and BoSEnable are SILENT's (QuestSync shares them with sQuests = safe), but these two stages stay ScriptDoors'
	// with either setting: QuestSync never reports them (Owns, by the quest's plugin and its form ID there).
	CHECK(ScriptDoors::Owns("Fallout4.esm", DN142, OPENS));
	CHECK(ScriptDoors::Owns("FALLOUT4.ESM", BOS_ENABLE, MOORS));
	CHECK(!ScriptDoors::Owns("Fallout4.esm", DN142, 5));
	CHECK(!ScriptDoors::Owns("Fallout4.esm", BOS_ENABLE, 10));
	CHECK(!ScriptDoors::Owns("DLCCoast.esm", DN142, OPENS));
}

TEST("script doors: the stages the survey left out are not listed (docs/script-doors-survey.md)")
{
	// Each opens a way, and was read off the game's files and found to do more, to be set by a quest QuestSync
	// shares already, or to be set by nothing placed in the world.
	struct Stage
	{
		std::string_view file;
		std::uint32_t    quest;
		std::uint16_t    stage;
	};
	constexpr std::array LEFT_OUT{
		Stage{ "Fallout4.esm", 0x00045770, 15 },   // DN050 (General Atomics): the Proctor's test course doors, nothing sets 15
		Stage{ "Fallout4.esm", 0x00045770, 30 },   //   30 and 40 also start the Proctor's next test scene
		Stage{ "Fallout4.esm", 0x00045770, 40 },
		Stage{ "Fallout4.esm", 0x00084CE1, 10 },   // DN066 (Med-Tek): its lab doors, but nothing placed sets 10 (terminals open them)
		Stage{ "Fallout4.esm", 0x00084CE1, 20 },   //   the cell doors, same
		Stage{ "Fallout4.esm", 0x0003479A, 23 },   // DN102 (HalluciGen): the amnesiac's door, and sends him out
		Stage{ "Fallout4.esm", 0x0003479A, 55 },   //   55, 56, 58: lab doors, and the test subjects let go
		Stage{ "Fallout4.esm", 0x0003479A, 56 },
		Stage{ "Fallout4.esm", 0x0003479A, 58 },
		Stage{ "Fallout4.esm", 0x000CC19F, 10 },   // DN048 (Fraternal Post 115): unlocks the doors and springs an ambush
		Stage{ "Fallout4.esm", 0x000FF3C2, 400 },  // DN011 (Boston Public Library): makes the player a friend of the robots
		Stage{ "Fallout4.esm", 0x000C5093, 730 },  // DN019JoinCult: the amphitheater door, a reward for joining
		Stage{ "Fallout4.esm", 0x001243D6, 15 },   // DN083_Barney (Gun Run): objectives, and Barney runs to his bunker
		Stage{ "Fallout4.esm", 0x00080834, 200 },  // DN017 (Arcjet): set by BoS101, which QuestSync shares
		Stage{ "Fallout4.esm", 0x00080834, 80 },   //   the generators' terminal: its timer starts the synths' attack
		Stage{ "Fallout4.esm", 0x00080834, 86 },   //   the attack itself
		Stage{ "Fallout4.esm", 0x0006F08A, 20 },   // DN130 (Cambridge PD): set by BoS100, which QuestSync shares
		Stage{ "DLCCoast.esm", 0x000052B7, 100 },  // DLC03AcadiaDialogue: set by DLC03DialogueDiMA, which QuestSync shares
		Stage{ "DLCCoast.esm", 0x000140FC, 20 },   // DLC03KyeDialogue: ends the talk with Kye
		Stage{ "DLCCoast.esm", 0x00043822, 100 },  // DLC03MQ02Fight: Far Harbor's gate, and the story quest's 300
	};
	for (const auto& door : ScriptDoors::DOORS) {
		for (const auto& left : LEFT_OUT) {
			CHECK(!(door.file == left.file && door.quest == left.quest && door.stage == left.stage));
		}
	}
	for (const auto& left : LEFT_OUT) {
		CHECK(left.quest != 0 && (left.quest >> 24) == 0);  // IDs within their file, as the list has them
		CHECK(!ScriptDoors::Find(QUESTS, left.quest, left.stage));
	}
}

TEST("script doors: the player opening the door is reported once; a door already open in the save is no news")
{
	Book book;
	auto now = Clock::now();
	CHECK(book.See(VAULT_114, AtTheDoor(), now) == Act::kNone);  // the first look after a load: shut
	now += 500ms;
	CHECK(book.See(VAULT_114, AtTheDoor(true), now) == Act::kReport);  // the player pulled the lever
	CHECK(CountOf(LookFor(book, AtTheDoor(true), now, 30s), Act::kReport) == 0);

	Book loaded;  // a save with the door open
	CHECK(loaded.See(VAULT_114, AtTheDoor(true), now) == Act::kNone);
	CHECK(CountOf(LookFor(loaded, AtTheDoor(true), now, 10s), Act::kReport) == 0);
}

TEST("script doors: the host's game reports what its world has open once its server welcomes it, a joiner's doesn't")
{
	auto now = Clock::now();
	Book host;
	host.ReportOpen();
	CHECK(host.See(VAULT_114, Elsewhere(true), now) == Act::kReport);  // opened before hosting, even far from it
	CHECK(CountOf(LookFor(host, Elsewhere(true), now, 10s), Act::kReport) == 0);

	Book shut;
	shut.ReportOpen();
	CHECK(shut.See(VAULT_114, Elsewhere(), now) == Act::kNone);
	now += 500ms;
	CHECK(shut.See(VAULT_114, AtTheDoor(true), now) == Act::kReport);  // opened later: reported as it happens

	Book joiner;  // never told to report what it has open
	CHECK(CountOf(LookFor(joiner, Elsewhere(true), now, 10s), Act::kReport) == 0);
}

TEST("script doors: a friend's stage is set once the door has been loaded a moment, and once")
{
	Book book;
	auto now = Clock::now();
	CHECK(book.See(VAULT_114, Elsewhere(), now) == Act::kNone);
	book.Take(VAULT_114);
	CHECK(book.Pending(VAULT_114));

	// Elsewhere: the door's animation wouldn't play, and the stage can't be done again.
	CHECK(CountOf(LookFor(book, Elsewhere(), now, 5min), Act::kSet) == 0);
	CHECK(book.Pending(VAULT_114));

	// At the door: set after it has been loaded for SETTLE, then waited on.
	const auto acts = LookFor(book, AtTheDoor(), now, Book::SETTLE + 2s);
	CHECK(CountOf(acts, Act::kSet) == 1);
	CHECK(acts.front() == Act::kNone);
	CHECK(acts[static_cast<std::size_t>(Book::SETTLE / 500ms)] == Act::kSet);

	// The stage runs: the door opens, and nothing is reported back (it is the session's already).
	CHECK(book.See(VAULT_114, AtTheDoor(true), now) == Act::kNone);
	CHECK(!book.Pending(VAULT_114));
	CHECK(CountOf(LookFor(book, AtTheDoor(true), now, 10s), Act::kReport) == 0);
}

TEST("script doors: the wait starts over when the door unloads before it settled; nothing is set in a menu or the opening")
{
	Book book;
	auto now = Clock::now();
	book.Take(VAULT_114);
	CHECK(CountOf(LookFor(book, AtTheDoor(), now, Book::SETTLE - 500ms), Act::kSet) == 0);
	CHECK(book.See(VAULT_114, Elsewhere(), now) == Act::kNone);  // stepped out
	now += 500ms;
	CHECK(CountOf(LookFor(book, AtTheDoor(), now, Book::SETTLE - 500ms), Act::kSet) == 0);  // back: the full wait again

	auto paused = AtTheDoor();
	paused.canApply = false;  // the Pip-Boy, a loading screen, the opening
	CHECK(CountOf(LookFor(book, paused, now, 1min), Act::kSet) == 0);
	CHECK(CountOf(LookFor(book, AtTheDoor(), now, Book::SETTLE + 500ms), Act::kSet) == 1);
}

TEST("script doors: not while the quest doesn't run here, and not over a door already open here")
{
	Book book;
	auto now = Clock::now();
	book.Take(VAULT_114);
	auto stopped = AtTheDoor();
	stopped.running = false;  // setting the stage would start the quest over
	CHECK(CountOf(LookFor(book, stopped, now, 1min), Act::kSet) == 0);
	CHECK(book.Pending(VAULT_114));

	Book open;  // the friend pulled their own lever first
	CHECK(open.See(VAULT_114, AtTheDoor(true), now) == Act::kNone);
	open.Take(VAULT_114);
	const auto acts = LookFor(open, AtTheDoor(true), now, 10s);
	CHECK(CountOf(acts, Act::kSet) == 0);
	CHECK(CountOf(acts, Act::kReport) == 0);
	CHECK(!open.Pending(VAULT_114));

	Book twice;  // the session's stage live, then again in a world state
	twice.Take(VAULT_114);
	twice.Take(VAULT_114);
	CHECK(CountOf(LookFor(twice, AtTheDoor(), now, 10s), Act::kSet) == 1);
}

TEST("script doors: a stage set that never gets done is given up on, not set again")
{
	Book book;
	auto now = Clock::now();
	book.Take(VAULT_114);
	const auto acts = LookFor(book, AtTheDoor(), now, Book::SETTLE + Book::TIMEOUT + 5s);
	CHECK(CountOf(acts, Act::kSet) == 1);
	CHECK(CountOf(acts, Act::kGiveUp) == 1);
	CHECK(!book.Pending(VAULT_114));
	CHECK(CountOf(LookFor(book, AtTheDoor(), now, 1min), Act::kSet) == 0);
}

TEST("script doors: a load or the session's end forgets the session's stages and what was seen")
{
	Book book;
	auto now = Clock::now();
	book.ReportOpen();
	book.Take(VAULT_114);
	book.Clear();
	CHECK(!book.Pending(VAULT_114));
	CHECK(book.PendingCount() == 0);
	CHECK(CountOf(LookFor(book, AtTheDoor(), now, 10s), Act::kSet) == 0);
	CHECK(book.See(VAULT_114, AtTheDoor(true), now) == Act::kReport);  // seen shut since the load, then opened

	Book loaded;
	loaded.ReportOpen();
	loaded.Clear();  // a load after the welcome: reported again only if the host's game is told to again
	CHECK(loaded.See(VAULT_114, AtTheDoor(true), now) == Act::kNone);
}

TEST("script doors: the Prydwen is moored in a friend's game at once, wherever they are, and once")
{
	Book book;
	auto now = Clock::now();
	CHECK(book.See(PRYDWEN, Elsewhere(), now) == Act::kNone);  // the first look after a load: not there yet
	now += 500ms;
	book.Take(PRYDWEN);
	CHECK(book.Pending(PRYDWEN));

	// Far from the airport (the airship isn't loaded, being disabled): set on the next look, with no settle.
	auto acts = LookFor(book, Elsewhere(), now, 2s, PRYDWEN);
	CHECK(acts.front() == Act::kSet);
	CHECK(CountOf(acts, Act::kSet) == 1);

	// The stage runs: the airship is enabled, and nothing is reported back (it is the session's already).
	CHECK(book.See(PRYDWEN, Elsewhere(true), now) == Act::kNone);
	CHECK(!book.Pending(PRYDWEN));
	CHECK(CountOf(LookFor(book, Elsewhere(true), now, 10s, PRYDWEN), Act::kReport) == 0);
	CHECK(CountOf(LookFor(book, AtTheDoor(true), now, 10s, PRYDWEN), Act::kReport) == 0);  // at the airport later

	// Not in a menu or a loading screen, and not while BoSEnable doesn't run (it always does; the rule holds).
	Book paused;
	paused.Take(PRYDWEN);
	auto menu = Elsewhere();
	menu.canApply = false;
	CHECK(CountOf(LookFor(paused, menu, now, 1min, PRYDWEN), Act::kSet) == 0);
	auto stopped = Elsewhere();
	stopped.running = false;
	CHECK(CountOf(LookFor(paused, stopped, now, 1min, PRYDWEN), Act::kSet) == 0);
	CHECK(paused.Pending(PRYDWEN));
	CHECK(CountOf(LookFor(paused, Elsewhere(), now, 2s, PRYDWEN), Act::kSet) == 1);

	// The Vault 114 door still waits to be loaded: the two don't share a rule.
	Book vault;
	vault.Take(VAULT_114);
	CHECK(CountOf(LookFor(vault, Elsewhere(), now, 1min), Act::kSet) == 0);
}

TEST("script doors: the Prydwen's stage waits while this game's own flyover is in the air, and is set once the effect is gone with the stage still not done")
{
	Book book;
	auto now = Clock::now();
	CHECK(book.See(PRYDWEN, Elsewhere(), now) == Act::kNone);
	now += 500ms;
	book.Take(PRYDWEN);

	// Our own flyover is crossing the Commonwealth (the effect enabled and loaded): the session's stage waits for its
	// script to set it, and the wait is said once.
	auto flying = Elsewhere();
	flying.busy = true;
	CHECK(book.See(PRYDWEN, flying, now) == Act::kHold);
	now += 500ms;
	const auto acts = LookFor(book, flying, now, 5min, PRYDWEN);
	CHECK(CountOf(acts, Act::kSet) == 0);
	CHECK(CountOf(acts, Act::kHold) == 0);
	CHECK(book.Pending(PRYDWEN));

	// The flight ends and its script sets the stage: done here, nothing to set, and nothing more to say after.
	Book landed = book;
	CHECK(landed.See(PRYDWEN, Elsewhere(true), now) != Act::kSet);
	CHECK(!landed.Pending(PRYDWEN));
	CHECK(CountOf(LookFor(landed, Elsewhere(true), now, 1min, PRYDWEN), Act::kReport) == 0);
	CHECK(CountOf(LookFor(landed, flying, now, 1min, PRYDWEN), Act::kHold) == 0);

	// The effect went (unloaded, disabled) with the stage still not done: set at once.
	Book gone = book;
	CHECK(gone.See(PRYDWEN, Elsewhere(), now) == Act::kSet);
	CHECK(CountOf(LookFor(gone, Elsewhere(true), now, 1min, PRYDWEN), Act::kReport) == 0);

	// In a menu while it flies: nothing, and still waiting; the wait is said again only after a set or a stage done.
	auto menu = flying;
	menu.canApply = false;
	CHECK(CountOf(LookFor(book, menu, now, 1min, PRYDWEN), Act::kSet) == 0);
	CHECK(CountOf(LookFor(book, flying, now, 1min, PRYDWEN), Act::kHold) == 0);
	CHECK(book.Pending(PRYDWEN));

	// A game not flying (the effect never enabled, or the player indoors so it has no 3D) is set at once, as before.
	Book still;
	still.Take(PRYDWEN);
	CHECK(still.See(PRYDWEN, Elsewhere(), now) == Act::kSet);

	// The vault door has no effect of its own: never held.
	CHECK(ScriptDoors::DOORS[VAULT_114].effect == 0);
	CHECK(ScriptDoors::DOORS[PRYDWEN].effect == 0x0019537C);  // MQ201FXPrydFlyoverRef
}

TEST("script doors: a friend who used the terminal: the Prydwen's flight is enabled here too, once")
{
	using ScriptDoors::Flight;
	CHECK(ScriptDoors::ARRIVAL.quest == 0x0002BF21);  // BoS201, Shadow of Steel
	CHECK(ScriptDoors::ARRIVAL.stage == 5);           // what the terminal 000BF415 sets
	CHECK(ScriptDoors::PRYDWEN == PRYDWEN);
	CHECK(!ScriptDoors::Owns("Fallout4.esm", ScriptDoors::ARRIVAL.quest, ScriptDoors::ARRIVAL.stage));  // QuestSync's: only read here

	constexpr Flight::Look before{ .effectOff = true, .canApply = true };
	constexpr Flight::Look told{ .told = true, .effectOff = true, .canApply = true };
	Flight flight;
	CHECK(!flight.See(before));
	CHECK(flight.See(told));
	CHECK(!flight.See(told));  // the console's enable runs a moment later: not asked again
	auto flying = told;
	flying.effectOff = false;
	CHECK(!flight.See(flying));
	auto moored = told;  // the flight is over and the effect disabled itself: never a second one
	moored.over = true;
	CHECK(!flight.See(moored));
	CHECK(!flight.See(told));

	Flight menu;  // the stage came while a menu pauses scripts: enabled after it
	CHECK(!menu.See(before));
	auto paused = told;
	paused.canApply = false;
	CHECK(!menu.See(paused));
	CHECK(!menu.See(paused));
	CHECK(menu.See(told));
}

TEST("script doors: no flight for the player who used the terminal, for a save past it, or once the airship is moored")
{
	using ScriptDoors::Flight;
	constexpr Flight::Look before{ .effectOff = true, .canApply = true };
	constexpr Flight::Look told{ .told = true, .effectOff = true, .canApply = true };

	Flight own;  // the terminal's script enables the effect, then sets the stage
	CHECK(!own.See(before));
	CHECK(!own.See({ .effectOff = false, .canApply = true }));
	CHECK(!own.See({ .told = true, .effectOff = false, .canApply = true }));
	CHECK(!own.See(told));

	Flight loaded;  // the stage done in the save
	CHECK(!loaded.See(told));
	CHECK(!loaded.See(told));

	Flight late;  // joined after the flight: the session's stages bring the arrival and the moored airship together
	CHECK(!late.See(before));
	auto over = told;
	over.over = true;
	CHECK(!late.See(over));
	CHECK(!late.See(told));

	Flight without;  // the effect isn't in this game
	CHECK(!without.See({ .canApply = true }));
	CHECK(!without.See({ .told = true, .canApply = true }));

	Flight cleared;  // a load in between: the save's stage is no news
	CHECK(!cleared.See(before));
	cleared.Clear();
	CHECK(!cleared.See(told));
}

TEST("script doors: Vault 118's door opens for a friend who comes to it later, and not while its quest has run there and stopped")
{
	auto now = Clock::now();
	Book friendGame;
	friendGame.Take(VAULT_118);
	const auto away = LookFor(friendGame, Elsewhere(), now, 1min, VAULT_118);
	CHECK(CountOf(away, Act::kNone) == away.size());
	auto stopped = AtTheDoor();
	stopped.running = false;
	const auto over = LookFor(friendGame, stopped, now, 1min, VAULT_118);
	CHECK(CountOf(over, Act::kNone) == over.size());  // never started a second time
	CHECK(friendGame.Pending(VAULT_118));
	CHECK(CountOf(LookFor(friendGame, AtTheDoor(), now, Book::SETTLE - 500ms, VAULT_118), Act::kSet) == 0);
	CHECK(CountOf(LookFor(friendGame, AtTheDoor(), now, 2s, VAULT_118), Act::kSet) == 1);
	CHECK(CountOf(LookFor(friendGame, AtTheDoor(true), now, 1min, VAULT_118), Act::kReport) == 0);  // the session's already
	CHECK(!friendGame.Pending(VAULT_114));
}

TEST("script doors: Vault 118's quest is started once for a friend who never talked to Pearl, then its stage is set")
{
	CHECK(ScriptDoors::DOORS[VAULT_118].starts);
	CHECK(!ScriptDoors::DOORS[VAULT_114].starts);
	CHECK(!ScriptDoors::DOORS[PRYDWEN].starts);

	auto now = Clock::now();
	auto never = AtTheDoor();
	never.running = false;
	never.canStart = true;
	Book book;
	CHECK(CountOf(LookFor(book, never, now, 1min, VAULT_118), Act::kStart) == 0);  // nobody opened it
	book.Take(VAULT_118);
	auto away = never;
	away.doorLoaded = false;
	CHECK(CountOf(LookFor(book, away, now, 1min, VAULT_118), Act::kStart) == 0);  // not before our player is there
	auto menu = never;
	menu.canApply = false;
	CHECK(CountOf(LookFor(book, menu, now, 1min, VAULT_118), Act::kStart) == 0);
	CHECK(CountOf(LookFor(book, never, now, Book::SETTLE - 500ms, VAULT_118), Act::kStart) == 0);
	const auto acts = LookFor(book, never, now, 1min, VAULT_118);
	CHECK(CountOf(acts, Act::kStart) == 1);
	CHECK(CountOf(acts, Act::kSet) == 0);  // not while it doesn't run
	CHECK(book.Pending(VAULT_118));
	book.StartAgain(VAULT_118);  // a stop of it was under way
	CHECK(CountOf(LookFor(book, never, now, 1min, VAULT_118), Act::kStart) == 1);
	CHECK(CountOf(LookFor(book, AtTheDoor(), now, Book::SETTLE - 500ms, VAULT_118), Act::kSet) == 0);
	CHECK(CountOf(LookFor(book, AtTheDoor(), now, 2s, VAULT_118), Act::kSet) == 1);
	CHECK(CountOf(LookFor(book, AtTheDoor(true), now, 1min, VAULT_118), Act::kReport) == 0);

	Book quick;  // it runs by the very next look: its own first stage still gets its moment
	quick.Take(VAULT_118);
	while (quick.See(VAULT_118, never, now) != Act::kStart) {
		now += 500ms;
	}
	CHECK(CountOf(LookFor(quick, AtTheDoor(), now, Book::SETTLE - 500ms, VAULT_118), Act::kSet) == 0);
	CHECK(CountOf(LookFor(quick, AtTheDoor(), now, 2s, VAULT_118), Act::kSet) == 1);

	Book other;  // a quest every game runs from the start is never started by us
	other.Take(VAULT_114);
	CHECK(CountOf(LookFor(other, never, now, 1min), Act::kStart) == 0);
}

namespace
{
	using ScriptDoors::StoryDoor;
	constexpr std::uint32_t DESK_DOOR = 0x0303BC31;  // the door behind Vault 118's front desk, Far Harbor at 03

	// One player's game as WorldSync has it round that door: what the door reads, what the session last said of it, the rule.
	struct DeskGame
	{
		std::uint32_t     id;
		StoryDoor::Look   door{ .loaded = true };
		DoorShare::Book   book;
		StoryDoor         rule;
		int               told = 0;

		// Its quest starts: the door is shut and locked.
		void Locks()
		{
			door.locked = true;
			door.open = false;
		}

		// The talk at the desk: its scene opens and unlocks it.
		void Talks()
		{
			door.passed = true;
			door.locked = false;
			door.open = true;
		}

		Protocol::RefState Reads() const
		{
			return { DESK_DOOR, door.open ? Protocol::RefState::kYes : Protocol::RefState::kNo, door.locked ? Protocol::RefState::kYes : Protocol::RefState::kNo };
		}

		bool Unlocked() const
		{
			const auto known = book.Known(DESK_DOOR);
			return known && known->locked == Protocol::RefState::kNo;
		}

		void Say(Fixture& a_f, Protocol::RefState a_state)
		{
			a_state.locked = Protocol::RefState::kNo;
			book.Sent(a_state);
			++told;
			a_f.fake->Deliver(id, Protocol::Encode(a_state, MT::kReportRefState));
		}

		// Our player presses it: what a used door says, unless it is held back.
		void Presses(Fixture& a_f)
		{
			if (StoryDoor::Shares(door.locked, Unlocked())) {
				Say(a_f, Reads());
			}
		}

		// A few seconds of looks, and whatever the server sent.
		void Runs(Fixture& a_f, Clock::time_point& a_now)
		{
			for (const auto& state : Decoded(Received(a_f, id), MT::kRefStateChanged, Protocol::DecodeRefState)) {
				if (state.refId == DESK_DOOR && ScriptDoors::TakesStoryLock(state) && book.Take(state)) {
					door.locked = false;
					door.open = state.open == Protocol::RefState::kYes;
				}
			}
			for (const auto end = a_now + 5s; a_now < end; a_now += 500ms) {
				door.sessionUnlocked = Unlocked();
				switch (rule.See(door, a_now)) {
				case StoryDoor::Do::kTell:
					Say(a_f, Reads());
					break;
				case StoryDoor::Do::kUnlock:
					door.locked = false;
					break;
				case StoryDoor::Do::kNothing:
					break;
				}
			}
		}
	};
}

TEST("script doors: the lock a quest puts on a door is told to nobody, and taken from nobody; one open here is told once the quest is past it")
{
	using Do = StoryDoor::Do;
	auto            now = Clock::now();
	StoryDoor       rule;
	StoryDoor::Look look{ .loaded = true, .locked = true };
	for (int i = 0; i < 20; ++i, now += 500ms) {
		CHECK(rule.See(look, now) == Do::kNothing);
	}
	look.passed = true;  // its scene is on the way
	CHECK(rule.See(look, now) == Do::kNothing);
	look.locked = false;
	CHECK(rule.See(look, now) == Do::kTell);
	look.locked = true;
	look.open = true;  // two of its scenes open it and leave the lock on
	CHECK(rule.See(look, now) == Do::kTell);
	look.loaded = false;
	CHECK(rule.See(look, now) == Do::kNothing);
	look = { .loaded = true };  // as the game's files have it, the quest never run here: no news
	CHECK(rule.See(look, now) == Do::kNothing);

	CHECK(!StoryDoor::Shares(true, false));
	CHECK(!StoryDoor::Shares(true, true));
	CHECK(!StoryDoor::Shares(false, false));
	CHECK(StoryDoor::Shares(false, true));
	CHECK(!ScriptDoors::TakesStoryLock({ DESK_DOOR, Protocol::RefState::kNo, Protocol::RefState::kYes }));
	CHECK(!ScriptDoors::TakesStoryLock({ DESK_DOOR, Protocol::RefState::kNo }));
	CHECK(ScriptDoors::TakesStoryLock({ DESK_DOOR, Protocol::RefState::kNo, Protocol::RefState::kNo }));
}

TEST("script doors: our own quest's lock comes off a door the session has open, each time it is put on, after a moment for its script")
{
	using Do = StoryDoor::Do;
	auto            now = Clock::now();
	StoryDoor       rule;
	StoryDoor::Look look{ .loaded = true, .locked = true, .sessionUnlocked = true };
	CHECK(rule.See(look, now) == Do::kNothing);
	CHECK(rule.See(look, now + StoryDoor::SETTLE - 1ms) == Do::kNothing);
	CHECK(rule.See(look, now + StoryDoor::SETTLE) == Do::kUnlock);
	now += 10s;
	look.locked = false;
	look.passed = true;
	CHECK(rule.See(look, now) == Do::kNothing);  // the session has it: not told again
	look.locked = true;
	CHECK(rule.See(look, now) == Do::kNothing);  // the moment begins anew
	CHECK(rule.See(look, now + StoryDoor::SETTLE) == Do::kUnlock);
	CHECK(rule.See(look, now + StoryDoor::SETTLE) == Do::kNothing);
}

TEST("script doors: whoever talks at Vault 118's front desk first, the door behind it opens for both, and a press on the locked one shuts it for nobody")
{
	for (const bool hostTalks : { true, false }) {
		Fixture f;
		JoinAs(f, 1, "Alice");
		JoinAs(f, 2, "Bob");
		Clear(f, { 1, 2 });
		auto     now = Clock::now();
		DeskGame host{ .id = 1 };
		DeskGame guest{ .id = 2 };
		auto&    first = hostTalks ? host : guest;
		auto&    second = hostTalks ? guest : host;
		first.Locks();
		second.Locks();
		second.Presses(f);
		first.Presses(f);
		first.Runs(f, now);
		second.Runs(f, now);
		CHECK(first.told + second.told == 0);
		CHECK(first.door.locked && second.door.locked);

		first.Talks();
		second.Presses(f);  // before the word has come
		first.Runs(f, now);
		second.Runs(f, now);
		CHECK(first.told == 1);
		CHECK(!second.door.locked);
		CHECK(second.door.open);
		second.Presses(f);
		second.door.open = false;  // it shuts behind them
		second.Presses(f);
		first.Runs(f, now);
		CHECK(!first.door.locked);

		second.Locks();  // their own quest starts only now
		second.Presses(f);
		second.Runs(f, now);
		CHECK(!second.door.locked);
		first.Runs(f, now);
		CHECK(!first.door.locked);

		// Someone who comes later, their own quest's lock on the door: the session's word is in what they are sent.
		DeskGame late{ .id = 3 };
		late.Locks();
		JoinAs(f, 3, "Cleo");
		const auto world = Decoded(Received(f, 3), MT::kWorldState, Protocol::DecodeWorldState);
		REQUIRE(world.size() == 1);
		const auto known = std::ranges::find(world[0].refStates, DESK_DOOR, &Protocol::RefState::refId);
		REQUIRE(known != world[0].refStates.end());
		REQUIRE(ScriptDoors::TakesStoryLock(*known));
		CHECK(late.book.Take(*known));
		late.Runs(f, now);
		CHECK(!late.door.locked);
	}
}

TEST("script doors: the game whose flyover ends first reports the Prydwen moored; a friend whose own flight ends later reports nothing")
{
	auto now = Clock::now();
	Book host;  // the flyover played here and the airship moored: BoSEnable's 15 read newly done
	CHECK(host.See(PRYDWEN, Elsewhere(), now) == Act::kNone);
	now += 500ms;
	CHECK(host.See(PRYDWEN, Elsewhere(true), now) == Act::kReport);
	CHECK(CountOf(LookFor(host, Elsewhere(true), now, 30s, PRYDWEN), Act::kReport) == 0);

	Book friendGame;  // the session's stage set here, then this game's own flight ends and sets 15 again: no news
	CHECK(friendGame.See(PRYDWEN, Elsewhere(), now) == Act::kNone);
	friendGame.Take(PRYDWEN);
	now += 500ms;
	CHECK(friendGame.See(PRYDWEN, Elsewhere(), now) == Act::kSet);
	CHECK(CountOf(LookFor(friendGame, Elsewhere(true), now, 5min, PRYDWEN), Act::kReport) == 0);

	Book saved;  // a save with the airship moored already: no news either, and the session's stage over it does nothing
	CHECK(saved.See(PRYDWEN, Elsewhere(true), now) == Act::kNone);
	saved.Take(PRYDWEN);
	const auto acts = LookFor(saved, Elsewhere(true), now, 10s, PRYDWEN);
	CHECK(CountOf(acts, Act::kSet) == 0);
	CHECK(CountOf(acts, Act::kReport) == 0);
	CHECK(!saved.Pending(PRYDWEN));

	Book welcomed;  // the host's game, told to report what its world has: the airship moored before hosting
	welcomed.ReportOpen();
	CHECK(welcomed.See(PRYDWEN, Elsewhere(true), now) == Act::kReport);
	CHECK(welcomed.See(VAULT_114, Elsewhere(), now) == Act::kNone);  // the vault door shut: nothing to report
}

TEST("script doors: the host's flyover moors the Prydwen in the friend's game and a late joiner's, through the session's quest stages")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });
	auto now = Clock::now();

	// The host's flight ends: its game sees BoSEnable at 15, and reports it as a quest stage.
	Book host;
	CHECK(host.See(PRYDWEN, Elsewhere(), now) == Act::kNone);
	now += 500ms;
	REQUIRE(host.See(PRYDWEN, Elsewhere(true), now) == Act::kReport);
	f.fake->Deliver(1, Protocol::Encode(Protocol::QuestStage{ BOS_ENABLE, MOORS }, MT::kReportQuestStage));

	// The friend's game takes it as the Prydwen's stage (not QuestSync's, which never shares BoSEnable), and sets it
	// at once, wherever its player is.
	const auto live = Decoded(Received(f, 2), MT::kQuestStage, Protocol::DecodeQuestStage);
	REQUIRE(live.size() == 1);
	Book friendGame;
	CHECK(friendGame.See(PRYDWEN, Elsewhere(), now) == Act::kNone);
	const auto door = ScriptDoors::Find(QUESTS, live[0].quest, live[0].stage);
	REQUIRE(door == PRYDWEN);
	friendGame.Take(*door);
	now += 500ms;
	CHECK(friendGame.See(PRYDWEN, Elsewhere(), now) == Act::kSet);

	// Someone joining later gets it with the session's world.
	JoinAs(f, 3, "Carol");
	std::size_t caughtUp = 0;
	Book late;
	for (const auto& world : WorldStates(Received(f, 3))) {
		for (const auto& stage : world.questStages) {
			if (const auto found = ScriptDoors::Find(QUESTS, stage.quest, stage.stage)) {
				late.Take(*found);
				++caughtUp;
			}
		}
	}
	CHECK(caughtUp == 1);
	CHECK(late.Pending(PRYDWEN));
	CHECK(!late.Pending(VAULT_114));
	CHECK(late.See(PRYDWEN, Elsewhere(), now) == Act::kSet);
}

TEST("script doors: the host's lever opens the friend's door and a late joiner's, through the session's quest stages")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });
	auto now = Clock::now();

	// The host's game sees DN142 at 50 after the lever: reported as a quest stage.
	Book host;
	CHECK(host.See(VAULT_114, AtTheDoor(), now) == Act::kNone);
	now += 500ms;
	REQUIRE(host.See(VAULT_114, AtTheDoor(true), now) == Act::kReport);
	f.fake->Deliver(1, Protocol::Encode(Protocol::QuestStage{ DN142, OPENS }, MT::kReportQuestStage));

	// The friend's game takes it as the door's stage (not QuestSync's), and sets it at the door.
	const auto live = Decoded(Received(f, 2), MT::kQuestStage, Protocol::DecodeQuestStage);
	REQUIRE(live.size() == 1);
	Book friendGame;
	CHECK(friendGame.See(VAULT_114, Elsewhere(), now) == Act::kNone);
	const auto door = ScriptDoors::Find(QUESTS, live[0].quest, live[0].stage);
	REQUIRE(door);
	friendGame.Take(*door);
	CHECK(CountOf(LookFor(friendGame, AtTheDoor(), now, Book::SETTLE + 1s), Act::kSet) == 1);

	// Someone joining later gets it with the session's world, and opens the door once they reach it.
	JoinAs(f, 3, "Carol");
	std::size_t caughtUp = 0;
	Book late;
	for (const auto& world : WorldStates(Received(f, 3))) {
		for (const auto& stage : world.questStages) {
			if (const auto found = ScriptDoors::Find(QUESTS, stage.quest, stage.stage)) {
				late.Take(*found);
				++caughtUp;
			}
		}
	}
	CHECK(caughtUp == 1);
	CHECK(late.Pending(VAULT_114));
	CHECK(CountOf(LookFor(late, AtTheDoor(), now, Book::SETTLE + 1s), Act::kSet) == 1);
}

TEST("script doors: ArcJet's power is DN017's 85 alone, told by whoever has it, and waits for our own Call to Arms")
{
	const auto& power = ScriptDoors::DOORS[ARCJET];
	CHECK(ScriptDoors::ARCJET == ARCJET);
	CHECK(power.file == "Fallout4.esm");
	CHECK(power.quest == DN017);
	CHECK(power.stage == POWER_ON);
	CHECK(power.door == 0x001463ED);
	CHECK(power.loaded);   // its timer waits for the buttons' 3D
	CHECK(!power.starts);  // Call to Arms starts DN017 in every game
	CHECK(power.owned);
	CHECK(ScriptDoors::Owns("Fallout4.esm", DN017, POWER_ON));
	for (const std::uint16_t own : std::initializer_list<std::uint16_t>{ 20, 35, 40, 60, 80, 86, 87, 90, 100, 140, 200 }) {
		CHECK(!ScriptDoors::Owns("Fallout4.esm", DN017, own));
	}

	// Its gate: the generators started in our own Call to Arms, or that quest over.
	const auto gate = ScriptDoors::GateOf(ARCJET);
	REQUIRE(gate != nullptr);
	CHECK(gate->quest == 0x0006F5C1);
	CHECK(std::ranges::find(gate->stages, 260) != gate->stages.end());
	// Every row a joiner tells has a gate, so nobody's old save puts another's story past where it is.
	for (std::size_t i = 0; i < ScriptDoors::DOORS.size(); ++i) {
		CHECK(ScriptDoors::DOORS[i].owned == (ScriptDoors::GateOf(i) != nullptr));
	}
}

TEST("script doors: a joiner whose ArcJet has the power tells it as they come in, and nothing else they have open")
{
	auto now = Clock::now();
	Book joiner;
	joiner.ReportOwned();
	CHECK(joiner.See(ARCJET, Elsewhere(true), now) == Act::kReport);
	CHECK(joiner.See(VAULT_114, Elsewhere(true), now) == Act::kNone);
	CHECK(joiner.See(PRYDWEN, Elsewhere(true), now) == Act::kNone);
	CHECK(joiner.See(VAULT_118, Elsewhere(true), now) == Act::kNone);
	CHECK(CountOf(LookFor(joiner, Elsewhere(true), now, 10s, ARCJET), Act::kReport) == 0);

	Book without;  // no power there: nothing to tell, and told when it comes
	without.ReportOwned();
	CHECK(without.See(ARCJET, Elsewhere(), now) == Act::kNone);
	CHECK(without.See(ARCJET, AtTheDoor(true), now) == Act::kReport);
}

TEST("script doors: a game left without ArcJet's power gets it, the host's or the joiner's, and not before its own generators ran")
{
	for (const bool hostHasIt : { true, false }) {
		Fixture f;
		JoinAs(f, 1, "Alice");  // the host
		JoinAs(f, 2, "Bob");
		Clear(f, { 1, 2 });
		const PeerId has = hostHasIt ? 1 : 2;
		const PeerId stuck = hostHasIt ? 2 : 1;

		auto now = Clock::now();
		Book theirs;
		if (hostHasIt) {
			theirs.ReportOpen();
		} else {
			theirs.ReportOwned();
		}
		REQUIRE(theirs.See(ARCJET, Elsewhere(true), now) == Act::kReport);
		f.fake->Deliver(has, Protocol::Encode(Protocol::QuestStage{ DN017, POWER_ON }, MT::kReportQuestStage));
		const auto stages = Decoded(Received(f, stuck), MT::kQuestStage, Protocol::DecodeQuestStage);
		REQUIRE(stages.size() == 1);
		const std::vector<std::uint32_t> quests{ DN142, BOS_ENABLE, 0, DN017 };
		REQUIRE(ScriptDoors::Find(quests, stages[0].quest, stages[0].stage) == ARCJET);

		Book ours;
		ours.Take(ARCJET);
		auto early = AtTheDoor();
		early.running = false;  // the gate shut: our terminal must stay usable
		CHECK(CountOf(LookFor(ours, early, now, 5min, ARCJET), Act::kSet) == 0);
		CHECK(CountOf(LookFor(ours, Elsewhere(), now, 5min, ARCJET), Act::kSet) == 0);
		CHECK(ours.Pending(ARCJET));
		CHECK(CountOf(LookFor(ours, AtTheDoor(), now, Book::SETTLE + 1s, ARCJET), Act::kSet) == 1);
		CHECK(CountOf(LookFor(ours, AtTheDoor(true), now, 1min, ARCJET), Act::kReport) == 0);
		CHECK(!ours.Pending(ARCJET));
	}
}

TEST("script doors: the elevator outside ArcJet is switched on once each time it loads, while the power waits for us")
{
	using ScriptDoors::Lift;
	const auto run = [](Lift& a_lift, bool a_wanted, bool a_loaded, bool a_canApply, Clock::time_point& a_now, Clock::duration a_for) {
		int asked = 0;
		for (const auto end = a_now + a_for; a_now < end; a_now += 500ms) {
			asked += a_lift.See(a_wanted, a_loaded, a_canApply, a_now) ? 1 : 0;
		}
		return asked;
	};
	auto now = Clock::now();
	Lift lift;
	CHECK(run(lift, true, false, true, now, 1min) == 0);               // not loaded
	CHECK(run(lift, true, true, true, now, Lift::SETTLE - 500ms) == 0);  // its own script turns it off as it loads
	CHECK(run(lift, true, true, true, now, 1min) == 1);
	CHECK(run(lift, true, false, true, now, 1s) == 0);
	CHECK(run(lift, true, true, true, now, 1min) == 1);  // loaded anew

	Lift none;
	CHECK(run(none, false, true, true, now, 1min) == 0);  // nobody has the power, or we have it ourselves
	CHECK(run(none, true, true, false, now, 1min) == 0);  // a menu
	CHECK(run(none, true, true, true, now, 1s) == 1);     // the power came on while we stood there
}
