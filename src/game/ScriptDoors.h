#pragma once

#include "Protocol.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

// Doors only a quest's script opens, shared by the stage that opens them. A door a player opens is shared by its
// open state (DoorShare), but an activator's open state is its script's and isn't shared, and some doors are opened
// by a quest stage that nothing a friend does sets in their game. Vault 114's gear door at Park Street station
// (2026-10-19): the host pulled the lever, its console (VaultDoorConsoleScript) set DN142's stage 50 in the host's
// game, and that stage opened the door. In the friend's game DN142 stayed at 0 and the door shut. The console's
// press, replayed by the host's stand-in (WorldSync::ApplyRemoteActivation), does nothing there: the console's
// script works only for the player. Playing the door's open animation in the friend's game wouldn't let them in
// either: the stage also disables an invisible wall in the doorway (DN142QuestScript::OpenGearDoor disables
// VDoorCollision, a CollisionMarker, then lights the klaxons).
//
// So the stage itself is shared, through the session's quest stages (kReportQuestStage, kept by the server and
// replayed to a player who joins later or loads a save). QuestSync shares these quests only with the host's
// sQuests = safe (QuestFilter::SILENT: dungeon quests and Vault 118's intercom, under no type with no objectives), but never these stages:
// they are shared here with either setting (Owns). Only stages listed here, each read off the game's
// files and found to do nothing but open the way: no item, no XP, no scene, no other quest, nothing that moves
// anyone (Vault 118's also ends what its intercom was for: see its row). A stage of a quest the session shares otherwise is QuestSync's and isn't listed. Left out on purpose:
//   - Vault 81's console (VaultDoorConsoleScript_V81) sets V81_00_Intro's 15, which starts the intercom talk; that
//     quest is a side quest with objectives, QuestSync's.
//   - Vault 111's gear door: the opening (MQ101, MQ102), each player's own.
//   - Vault 75's and Vault 95's gear doors are statics, already open.
//   - The console's own lever animation: cosmetic, and the friend's console still works (once the stage is done,
//     pulling it only plays the lever).
//   - Every other stage that opens a way. docs/script-doors-survey.md read the whole game for them (2026-10-19)
//     and found none that only opens it: the rest also start scenes, send NPCs out, set objectives or more stages
//     (DN050, DN102, DN048...), are the story's (DN084, DN136...), are set by a quest QuestSync shares (DN017's
//     200, DN130's 20; DN017's 85, ArcJet's power, was missed then and has its row now: POWER), or are set by nothing placed in the world (DN066's 10 and 20; its terminals open the doors).
//     A door a terminal or a card reader opens is an activator's open state (below), not a stage.
//   - Any activator's open state (an elevator's doors and car, a call panel: DoorShare), and the open state of the
//     containers, furniture and markers a player uses (their lids and the like), which WorldSync logs as "opened by
//     a script (not a door)".
//
// A friend's stage is set here only once the door it opens is loaded, and has been for a moment: the stage plays
// the door's open animation, which an unloaded door doesn't take, and a stage is done once (DN142 doesn't allow
// repeated stages), so a stage set while the player was elsewhere would leave the wall gone and the door shut for
// good. Not over a stage done here already (the player opened it, or the session's stage came twice), nor while the
// quest doesn't run here (setting it would start the quest over). Kept free of the game so it can be tested.
//
// The same list shares the Prydwen (2026-10-27, a Nexus report on 0.9.2: a friend didn't see it arrive though both
// left the place together). Read off Fallout4.esm and its scripts: the terminal on Fort Hagen's roof, after Kellogg
// (000BF415), enables a flyover effect (MQ201FXPrydFlyoverRef 0019537C, persistent, full LOD, parked in the sky far
// west) unless Shadow of Steel's 5 (BoS201) is done, then sets that stage. (Out of Time's 130 enables it too, but only
// while the global DemoVSAirship is 1: a demo's.) The effect's script
// (FXPrydwenFlyoverScript) plays once its 3D loads, flies the airship across the Commonwealth to Boston Airport
// over some minutes, and at the end of the flight (or when the effect unloads, the player waits or travels) sets
// BoSEnable's 15, which enables the airship moored at the airport (BoSPrydwen 00184FD9, a persistent, initially
// disabled marker whose enable-parent children are the moored airship's parts, perches and markers), then disables
// itself. The moored airship appears in a game only when that game's own flight ends. So BoSEnable's 15 is shared here:
// BoSEnable is start-game-enabled and
// internal (type 0, no objectives: QuestSync's only as above), 15 does nothing but enable the marker, and a persistent
// marker is enabled from anywhere (Door::loaded false: no wait for it to load, no settle). A friend whose story is
// behind sees the airship moored before their own Brotherhood quests, as the game itself orders it: the flyover opens
// Shadow of Steel (BoS201), whose scene and vertibird ride take the airship as there
// already; no script reads BoSEnable's stages (every script naming it sets them: the Brotherhood's, the Institute's
// and the Railroad's quests, the destruction script's 200; DN165Exterior's fragment asks only whether it runs), the
// marker is held only by its own 15 (enabled), RR304's fragment (enabled) and PrydwenDestructionScript (disabled),
// and the only conditions on BoSEnable are Liberty Prime's scribes' packages, which read its stage for Prime's 20
// to 40 (every pex and every record of the plugins, read again at review). Their own flight later sets 15 again,
// which BoSEnable (no repeated stages) ignores. A game whose own flyover is on its way (the effect enabled: in the air, or
// not loaded yet because the player is indoors; Door::effect, Look::busy) waits for it instead: its script sets 15 itself at the end of the flight, or
// when the player waits, travels or goes indoors, and set sooner the moored airship would stand at the airport
// while the flying one is still crossing.
//
// The flight itself is shared too (Flight below; 2026-12-29, a Nexus report: the friend used the terminal and saw the
// airship, the host didn't, and got nothing from the terminal afterwards). The terminal's script runs only in the game
// of whoever uses it, while Shadow of Steel's 5 reaches the others through QuestSync, and with it done their own
// terminal skips the flight. So a game that gets the stage without the effect enables the effect itself, once.
// Never after the flight is over, here or in the session (BoSEnable's 15): the effect plays only once in a game (its
// script never resets), and enabled again after its flight it would hang, in full LOD, where it stopped over the airport.
namespace ScriptDoors
{
	using Clock = std::chrono::steady_clock;

	struct Door
	{
		std::string_view file;   // the plugin that has the quest and the door
		std::uint32_t    quest;  // the quest, its form ID in that file (no load-order byte)
		std::uint16_t    stage;  // the stage that opens the door
		std::uint32_t    door;   // the door the stage opens, its form ID in that file: the stage waits for it to load
		std::string_view what;   // which door, for the log
		std::string_view state;  // what the stage leaves it as, for the log ("open")
		bool             loaded = true;  // the stage animates it: set only once it is loaded (an enable needs no 3D)
		std::uint32_t    effect = 0;     // a reference that is enabled (its 3D loaded, or not yet: the player indoors) means this game's own script is on its way to the stage (the flyover in the air): the session's stage waits for it
		bool             starts = false;  // the quest isn't in every game from the start: where it never ran it is started for the session's stage
		bool             owned = false;   // told by whoever has it done as they come into a session, a joiner too (else the host alone): only with a STORY_GATES row
	};

	// Fallout4.esm's DN142 (Vault 114) 50: Fragment_Stage_0050 calls DN142QuestScript::OpenGearDoor, which plays
	// "Stage2" on the GearDoor alias (the reference 000B25D1 of the activator VltGearDoor114 000C01CA in the Vault114
	// cell, filled by its location ref type AutofillGeneric20), disables VDoorCollision (00178F07) and enables and
	// activates the klaxon lights. Set by the console at 00145DA1 (VaultDoorConsole01, StageToSet 50), which the player
	// uses through the furniture it links to at 00145DA2 (NPCVaultConsoleActivate, LinkVaultDoorConsoleFurniture): the
	// lever's animation, each player's own, which WorldSync logs as opened by a script (a FURN, not a door). DN142 is
	// start-game-enabled (DNAM 0x0111), so it runs in every game from the start and the stage can be set in any.
	inline constexpr std::array DOORS{
		Door{ "Fallout4.esm", 0x0013B747, 50, 0x000B25D1, "Vault 114's gear door", "open" },
		// BoSEnable (001851A0) 15: Fragment_Stage_0015 enables BoSPrydwen (00184FD9), the marker whose children are the
		// airship moored at Boston Airport, and nothing else (see above). Set by the flyover effect's script
		// (MQ201FXPrydFlyoverRef 0019537C) at the end of its flight: while that effect is in the air here, waited for.
		Door{ "Fallout4.esm", 0x001851A0, 15, 0x00184FD9, "the Prydwen", "moored at Boston Airport", false, 0x0019537C },
		// DLC03_V118_Intro 100, the end of the talk at the intercom: its script plays "Stage2" on the alias VaultDoor
		// (DLC03_V118GearDoorRef 000338E0, in the game only while its cell 000054D9 is loaded) and lights the klaxons. Besides:
		// a piece of music, the intercom is out of use, Pearl's scene outside the door stops if it plays, and
		// DLC03_V118_MiscObjectives' 41 ticks off those of its objectives that are shown (how to get in). No item, no XP, no
		// scene begun, nobody moved; the quest goes on by who walks in, as for the player who talked. The rig, 2026-12-27
		// (0.41.0, sQuests = story): the friend's door stayed shut beside the host's open one.
		// The quest is not start-game-enabled. Only Pearl's (DLC03_V118_PearlHiring 200 and 600) starts it, by setting its 6,
		// and that is each player's own: for a friend who never talked to Pearl it is started here, as hers would. Its first
		// stage (5) shuts the door behind the front desk and locks it until a scene at the desk opens it (STORY_LOCKS).
		Door{ "DLCCoast.esm", 0x0003389A, 100, 0x000338E0, "Vault 118's gear door", "open", true, 0, true },
		// DN017 (ArcJet Systems) 85, the main power of the engine core (ArcjetSystems02), by its control room's door: see POWER.
		Door{ "Fallout4.esm", 0x00080834, 85, 0x001463ED, "ArcJet's main power", "on", true, 0, false, true },
	};

	// ArcJet's power (a Nexus report, 2027-01-01: the friend failed the hack, the host did it; the lights, both elevators and the
	// control room's door came on for the host alone, and with survival on the friend had to climb). Read off Fallout4.esm and
	// its scripts. The terminal in the generator room (000F9CCE) sets DN017's 80: a timer lights that room
	// (PowerEnableMarkers[0]), starts the synths' attack (86) and ticks off Call to Arms' goal (BoS101 260). As the player walks
	// out, a trigger (0011E271, asks for 80) sets 85, whose timer makes both elevators work, opens the control room's door,
	// wakes the buttons and lights the rest. QuestSync shares BoS101 but not DN017 (repeatable: QuestFilter). So 85 is shared
	// here. Not 80: its timer would start the attack once more in every game; the lights it switches on are POWER's.
	// - Only where Call to Arms is past the terminal (STORY_GATES): the terminal's menu is there below DN017's 80 alone, so a
	//   game given 85 before its own 260 could never start the generators, and its quest would stand still.
	// - It waits for the door to be loaded: the stage's timer waits for the buttons' 3D, and the cell is reset by DN017's 20
	//   (Call to Arms 20), which a friend catching up runs first.
	// - A friend outside can't get to where it loads: BoS101 260 locks the way in from the offices (254) and the other way, the
	//   elevator on the surface, is off. So that one's panel is switched on by itself once it is loaded (Lift).
	struct Power
	{
		std::string_view             file;
		std::uint32_t                lightsOn;   // enabled as the stage is set ...
		std::uint32_t                lightsOff;  // ... and disabled: what the stage before it does besides, in the generator room
		std::uint32_t                panel;      // the elevator's call button outside (LoadElevatorPanelScript)
		std::string_view             call;       // the function of its script that switches it on
	};
	inline constexpr std::size_t ARCJET = 3;  // its place in DOORS
	static_assert(DOORS[ARCJET].quest == 0x00080834 && DOORS[ARCJET].owned);
	inline constexpr Power POWER{ "Fallout4.esm", 0x0011EA6E, 0x0011EA6F, 0x0011D81A, "LoadElevatorPanelScript.MakeElevatorFunctional" };

	// A door's stage that waits until this game's own story is where it may come: any of these stages done.
	struct StoryGate
	{
		std::size_t                  door;  // its place in DOORS
		std::string_view             file;
		std::uint32_t                quest;
		std::array<std::uint16_t, 3> stages;
	};
	inline constexpr std::array STORY_GATES{
		StoryGate{ ARCJET, "Fallout4.esm", 0x0006F5C1, { 260, 455, 555 } },  // BoS101, Call to Arms: the generators started, and its two ends
	};

	[[nodiscard]] constexpr const StoryGate* GateOf(std::size_t a_door)
	{
		for (const auto& gate : STORY_GATES) {
			if (gate.door == a_door) {
				return &gate;
			}
		}
		return nullptr;
	}

	// The elevator outside (POWER's panel): switched on once it has been loaded a moment (its script turns it off as it first
	// loads), while the power is on in the session and not yet here. Asked once each time it loads.
	class Lift
	{
	public:
		static constexpr auto SETTLE = std::chrono::seconds(3);

		bool See(bool a_wanted, bool a_loaded, bool a_canApply, Clock::time_point a_now)
		{
			if (!a_loaded) {
				since.reset();
				asked = false;
				return false;
			}
			if (!since) {
				since = a_now;
			}
			return a_wanted && a_canApply && a_now - *since >= SETTLE && !std::exchange(asked, true);
		}

		void Clear() { *this = {}; }

	private:
		std::optional<Clock::time_point> since;
		bool                             asked = false;
	};

	// The stage that says the airship is on its way: the terminal enables the effect (DOORS' Prydwen: Door::effect) first,
	// then sets this.
	struct Arrival
	{
		std::string_view file;
		std::uint32_t    quest;
		std::uint16_t    stage;
	};
	inline constexpr Arrival     ARRIVAL{ "Fallout4.esm", 0x0002BF21, 5 };  // BoS201, Shadow of Steel
	inline constexpr std::size_t PRYDWEN = 1;                               // its place in DOORS
	static_assert(DOORS[PRYDWEN].quest == 0x001851A0 && DOORS[PRYDWEN].effect != 0);

	// Whether this game's flyover has to be enabled for a friend who used the terminal.
	class Flight
	{
	public:
		struct Look
		{
			bool told = false;       // the arrival's stage is done here
			bool effectOff = false;  // the effect is here and disabled: not in the air, nor on its way
			bool over = false;       // the airship is moored, here or in the session (its stage waits to be set here)
			bool canApply = false;   // in the world, no menu pausing scripts
		};

		// One look; true once, when the effect is to be enabled now.
		bool See(const Look& a_look)
		{
			// The first look (after a load) is where the world stands: a stage done in the save is no news.
			if (seenTold.has_value() && !*seenTold && a_look.told) {
				wanted = true;
			}
			seenTold = a_look.told;
			// Our own terminal enabled it before the stage, or there is nothing left to see.
			if (!a_look.told || !a_look.effectOff || a_look.over) {
				wanted = false;
			}
			return a_look.canApply && std::exchange(wanted, false);
		}

		void Clear() { *this = {}; }

	private:
		std::optional<bool> seenTold;  // at the last look; none before the first
		bool                wanted = false;
	};

	// The door a quest's stage opens (by the IDs as this game has them: a_quests[i] is DOORS[i]'s quest), if it is one.
	inline std::optional<std::size_t> Find(const std::vector<std::uint32_t>& a_quests, std::uint32_t a_quest, std::uint16_t a_stage)
	{
		for (std::size_t i = 0; i < DOORS.size() && i < a_quests.size(); ++i) {
			if (a_quests[i] != 0 && a_quests[i] == a_quest && DOORS[i].stage == a_stage) {
				return i;
			}
		}
		return std::nullopt;
	}

	// Whether a stage is one of DOORS' (by the quest's plugin and its form ID in it): ScriptDoors shares it, not
	// QuestSync.
	inline bool Owns(std::string_view a_file, std::uint32_t a_quest, std::uint16_t a_stage)
	{
		const auto same = [](std::string_view a_a, std::string_view a_b) {
			return a_a.size() == a_b.size() && std::equal(a_a.begin(), a_a.end(), a_b.begin(), [](char a, char b) {
				return (a >= 'A' && a <= 'Z' ? a - 'A' + 'a' : a) == (b >= 'A' && b <= 'Z' ? b - 'A' + 'a' : b);
			});
		};
		return std::ranges::any_of(DOORS, [&](const Door& a_door) { return a_door.quest == a_quest && a_door.stage == a_stage && same(a_door.file, a_file); });
	}

	// What the game says of one door at a look.
	struct Look
	{
		bool running = false;     // its quest is in this game and running, and its StoryGate (if it has one) is open
		bool done = false;        // the stage is done here
		bool doorLoaded = false;  // the door is loaded (has its 3D), so its open animation plays
		bool canApply = false;    // in the world, out of the opening, no menu pausing scripts
		bool canStart = false;    // its quest is stopped here, never ran, and can be started (asked of a Door::starts only)
		bool busy = false;        // this game's own script is on its way to the stage (Door::effect enabled, loaded or not yet): it sets it itself
	};

	enum class Act
	{
		kNone,
		kReport,  // done here, by this game's player: tell the session
		kStart,   // the session's stage, whose quest never ran here: start the quest now, the stage follows once it runs
		kSet,     // the session's stage: set it here now
		kHold,    // the session's stage, but this game's own script is about to set it (Look::busy): waiting, said once
		kGiveUp,  // set here, and still not done after TIMEOUT: left alone
	};

	// What this game knows of each door's stage: whether it was done here at the last look (reported when a look
	// finds it newly done), and the session's stages to set here.
	class Book
	{
	public:
		static constexpr auto SETTLE = std::chrono::seconds(2);    // the door loaded this long before its stage is set
		static constexpr auto TIMEOUT = std::chrono::seconds(10);  // set, and not done this long after: given up on

		// The session has this door's stage (a friend did it, now or before we joined).
		void Take(std::size_t a_door)
		{
			if (a_door < DOORS.size()) {
				doors[a_door].pending = true;
			}
		}

		// The host's game, welcomed by its own server: what its world has open is the session's (reported at the
		// next look of each door, as a joiner's own before joining is not).
		void ReportOpen()
		{
			for (auto& door : doors) {
				door.reportOpen = true;
			}
		}

		// A friend's game, let into the session (its world's state came): what it has done of the rows that are everybody's to tell (Door::owned).
		void ReportOwned()
		{
			for (std::size_t i = 0; i < DOORS.size(); ++i) {
				doors[i].reportOpen = doors[i].reportOpen || DOORS[i].owned;
			}
		}

		// One look at a door, and what to do about it.
		Act See(std::size_t a_door, const Look& a_look, Clock::time_point a_now)
		{
			if (a_door >= DOORS.size()) {
				return Act::kNone;
			}
			auto&      door = doors[a_door];
			// The first look (after a load) is where the world stands: a stage done in the save is no news.
			const bool newlyDone = door.seenDone.has_value() && !*door.seenDone && a_look.done;
			door.seenDone = a_look.done;
			const bool reportOpen = std::exchange(door.reportOpen, false);
			if (a_look.done) {
				door.pending = false;
				door.held = false;
				door.setAt.reset();
				door.loadedSince.reset();
				// One this game set is the session's already.
				return (newlyDone || reportOpen) && !door.setHere ? Act::kReport : Act::kNone;
			}
			if (!door.pending) {
				return Act::kNone;
			}
			if (door.setAt) {
				if (a_now - *door.setAt < TIMEOUT) {
					return Act::kNone;
				}
				door.pending = false;
				door.setAt.reset();
				return Act::kGiveUp;
			}
			const bool start = !a_look.running && DOORS[a_door].starts && a_look.canStart && !door.startAsked;
			if ((!a_look.running && !start) || !a_look.canApply || (DOORS[a_door].loaded && !a_look.doorLoaded)) {
				door.loadedSince.reset();
				return Act::kNone;
			}
			// This game's own script is on its way to the stage (the flyover in the air): it sets it itself, within
			// minutes or at the player's next wait, travel or door. Said once.
			if (a_look.busy) {
				door.loadedSince.reset();
				return std::exchange(door.held, true) ? Act::kNone : Act::kHold;
			}
			// One that needs no 3D (the Prydwen's enable) is set at once.
			if (DOORS[a_door].loaded) {
				if (!door.loadedSince) {
					door.loadedSince = a_now;
				}
				if (a_now - *door.loadedSince < SETTLE) {
					return Act::kNone;
				}
			}
			if (start) {
				door.startAsked = true;
				door.loadedSince.reset();  // the stage waits as long again, for the quest's own first stage
				return Act::kStart;
			}
			door.setAt = a_now;
			door.setHere = true;
			door.held = false;
			return Act::kSet;
		}

		// The start asked for (Act::kStart) couldn't be made yet: asked again.
		void StartAgain(std::size_t a_door)
		{
			if (a_door < DOORS.size()) {
				doors[a_door].startAsked = false;
			}
		}

		// Whether a session's stage waits to be set here.
		[[nodiscard]] bool Pending(std::size_t a_door) const { return a_door < DOORS.size() && doors[a_door].pending; }

		[[nodiscard]] std::size_t PendingCount() const
		{
			std::size_t n = 0;
			for (const auto& door : doors) {
				n += door.pending ? 1 : 0;
			}
			return n;
		}

		// A save loaded (its doors are as it has them) or the session ended (nothing more of it is set here).
		void Clear() { doors = {}; }

	private:
		struct State
		{
			std::optional<bool>              seenDone;     // at the last look; none before the first
			bool                             pending = false;
			bool                             reportOpen = false;
			bool                             setHere = false;  // this game set it as the session's
			bool                             startAsked = false;  // its quest's start was asked, once a load
			bool                             held = false;     // waiting for this game's own script (Look::busy), logged
			std::optional<Clock::time_point> loadedSince;
			std::optional<Clock::time_point> setAt;
		};
		std::array<State, DOORS.size()> doors{};
	};

	// A door a quest's start shuts and locks with no pick or key for it, until a scene of the same quest opens it. The scene
	// plays in the game of whoever talks, so everybody else stands before the lock: the one word that counts is that it is
	// open. So the lock is never told to anyone, nor taken from anyone, whoever's quest put it there and whoever tries the
	// door; once it is open in one game the session has it so, and every game takes its own lock off, also one put on later
	// (a quest that starts after, a save from before).
	struct StoryLock
	{
		std::string_view             file;
		std::uint32_t                door;  // the form ID in that file
		std::uint32_t                quest;
		std::array<std::uint16_t, 3> opened;  // its stages from which on the door is open, or opening: any of them done
		std::string_view             what;    // for the log
	};

	// Vault 118: DLC03_V118_Intro 5 shuts and locks the door behind the front desk (level 255). The talk there sets 200, whose
	// scene opens and unlocks it; 300 and 1000 end the quest, after it. Two other scenes of it open the door and leave the lock
	// on it: one that stands open counts as unlocked. The rig, 2026-12-27: one player talked and went in, the other's
	// door stayed locked, and their press on it locked the first one's too.
	inline constexpr std::array STORY_LOCKS{
		StoryLock{ "DLCCoast.esm", 0x0003BC31, 0x0003389A, { 200, 300, 1000 }, "the door behind Vault 118's front desk" },
	};

	// Whether a state someone tells of such a door is taken: never a locked one, whether from a player or the session's own.
	[[nodiscard]] constexpr bool TakesStoryLock(const Protocol::RefState& a_told) { return a_told.locked == Protocol::RefState::kNo; }

	class StoryDoor
	{
	public:
		static constexpr auto SETTLE = std::chrono::seconds(2);  // its script locks it, then sets the level

		struct Look
		{
			bool loaded = false;           // it is here (has its 3D)
			bool locked = false;
			bool open = false;
			bool passed = false;           // the quest here is past the lock (StoryLock::opened)
			bool sessionUnlocked = false;  // the session's last word is that it is not locked
		};

		enum class Do
		{
			kNothing,
			kTell,    // open here, and the session doesn't have it so
			kUnlock,  // locked here, and the session has it open: ours comes off
		};

		// Whether the door's state goes to the others as any door's does (its opening and shutting, once it is unlocked for all).
		[[nodiscard]] static constexpr bool Shares(bool a_locked, bool a_sessionUnlocked) { return !a_locked && a_sessionUnlocked; }

		Do See(const Look& a_look, Clock::time_point a_now)
		{
			if (!a_look.loaded || !a_look.locked || !a_look.sessionUnlocked) {
				lockedSince.reset();
				const bool way = !a_look.locked || a_look.open;
				return a_look.loaded && !a_look.sessionUnlocked && a_look.passed && way ? Do::kTell : Do::kNothing;
			}
			if (!lockedSince) {
				lockedSince = a_now;
			}
			if (a_now - *lockedSince < SETTLE) {
				return Do::kNothing;
			}
			lockedSince.reset();
			return Do::kUnlock;
		}

		void Clear() { lockedSince.reset(); }

	private:
		std::optional<Clock::time_point> lockedSince;
	};
}
