#pragma once

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <format>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

// The friend bot: test tooling for the dev channel (bDevChannel), off unless a dev command turns it on, never a
// player's feature. In a friend's game it drives our own player the way a companion moves, so one person (or the test
// rig) can play quests as two players: it follows the host on the navmesh, goes through a load door after the host,
// fights what is fighting the two of them, and waits when told. Its movement is the engine's own: the player is
// AI-driven (Game.SetPlayerAIDriven) and given a package made at run time, as the engine itself does for the player
// (FriendBot.cpp says which functions); a fight is the virtual pad's sticks and trigger. Never a teleport.
//
// What it decides from what the game says each frame is here, free of the game, so it is unit tested: the dev command's
// words, the state it is in and what to do about it, which load door the host took, which enemy to fight, how the
// right stick aims, which of the game's keys hand the player back to the person playing, and the short let-go the
// engine's own questions ask for (a save, the Pip-Boy key).
//
// While the player is AI-driven the engine refuses two things the person playing expects (Fallout4.exe 1.11.240):
//  - every save: BGSSaveLoadManager::IsSavingAllowed (+BFB3A0, id 2228045) answers no while
//    PlayerCharacter::GetUnderAIControl (+D6A3D0, id 2233042; aiControlledPackage is bit 1 of +DFE) says yes, at +0xF7. The
//    console's save, the pause menu's, quick save, autosave, the save before a load and the save before sleeping all ask it
//    (BGSSaveLoadManager::SaveGame itself, +BF9330, asks it first), before the pre-save event the bot used to let go on.
//    The loads ask nothing of it: quick load is QuickSaveLoadHandler::HandleEvent (+10773C0, id 2249427) ->
//    IsLoadingAllowed (+BFB5B0) -> QueueSaveLoadTask(0x10) (+BFE9E0) -> the task's turn in the manager's update, which
//    loads the newest save whose name begins "Quicksave" (+BFD350 compares the first 9 letters); no call of
//    GetUnderAIControl and no inline test of its bit on that way. So a quick load with no quick save before it loads
//    nothing (the rig, 2026-11-28: F5 had been refused, then F9 did nothing).
//  - the Pip-Boy key: PipboyHandler::HandleEvent (+1077010, id 2249426) asks GetUnderAIControl at +0x9C and does nothing
//    on yes. The rest of the keys go to an AI-driven player's controls, which the package's movement overrides.
// The keys' handlers (the Pip-Boy's, quick save's) run off the main thread, in the engine's input job (the rig saw the
// Pip-Boy key's three asks for one Tab on three worker threads), where the bot can't let go (it changes the player's
// AI). The save is written on the main thread only: quick save's handler queues it (QueueSaveLoadTask(8)) and the
// manager's update asks IsSavingAllowed again on the main thread before BGSSaveLoadManager::SaveGame (+BF9330), which asks
// it once more as it begins, before the pre-save event; every other save (the console's, autosave, the pause menu's) goes
// through SaveGame too.
// So FriendBot.cpp hooks both calls (EngineAsks says what each ask does): asked on the main thread while the bot drives,
// it lets go first (LetGoFor), and the engine's answer is the one it gives a player nobody drives; asked off it, the
// answer is "not AI-driven" (the key's handler goes on: the Pip-Boy opens, the quick save is queued) and the main
// thread's next frame lets go (AskedWhy). No save is written AI-driven: its main-thread asks come after that frame or
// let go themselves. The bot picks up again by itself once LET_GO_HOLD has passed and nothing else holds it (the pause
// menu, the Pip-Boy, a loading screen). Any other key of the game's own (TakesOver) hands the player back to the person
// playing for good: the bot waits until `friendbot follow`.
namespace FriendBotPlan
{
	using Clock = std::chrono::steady_clock;

	inline constexpr std::string_view USAGE =
		"usage: friendbot on [playerId] | off | wait | follow | mode follow|travel | status";

	// The package the player follows the host on: a Travel package to the host's stand-in, made again as the host moves (the
	// default), or the engine's Follow procedure. Follow runs on the player, but it leaves the engine holding the stand-in
	// after the package is gone: when the host went through a load door and their stand-in was disabled, the friend's game
	// crashed in the player's update reading the stand-in's freed AI process (Actor::UpdateInDialogue ->
	// AIProcess::GetSoundHandle), even with the bot off by then (the rig, twice). Travel, the procedure the engine's own
	// door walk gives the player, left nothing behind. So follow is kept only to look into that, never to play on.
	// Looked into again from the code alone (no rig): where the engine keeps the stand-in is not found. The follow procedure
	// (AIProcess::ProcessFollow_High, around +D18B90) makes the leader the follower's process target (AIProcess::SetTarget,
	// +CF12E0) and handles a follower's speaking topic; the crash's Actor::UpdateInDialogue (+C7BF40) is the update of an
	// actor in a conversation. So the likeliest holder is a greeting or idle line the Follow procedure starts between the
	// player and the stand-in, which outlives the package; a rig trace is needed to name it.
	enum class Mode : std::uint8_t
	{
		kFollow,
		kTravel,
	};

	inline std::string_view Name(Mode a_mode)
	{
		return a_mode == Mode::kFollow ? "follow" : "travel";
	}

	struct Command
	{
		enum class Kind : std::uint8_t
		{
			kStatus,
			kOn,
			kOff,
			kWait,
			kFollow,
			kMode,
		};
		Kind          kind = Kind::kStatus;
		std::uint32_t player = 0;  // kOn: who to follow (0: the first other player, the host in a game of two)
		Mode          mode = Mode::kFollow;
	};

	inline std::vector<std::string_view> Words(std::string_view a_text)
	{
		std::vector<std::string_view> out;
		std::size_t                   at = 0;
		while (at < a_text.size()) {
			while (at < a_text.size() && (a_text[at] == ' ' || a_text[at] == '\t')) {
				++at;
			}
			const auto start = at;
			while (at < a_text.size() && a_text[at] != ' ' && a_text[at] != '\t') {
				++at;
			}
			if (at > start) {
				out.push_back(a_text.substr(start, at - start));
			}
		}
		return out;
	}

	inline std::variant<Command, std::string> Parse(std::string_view a_args)
	{
		const auto words = Words(a_args);
		const auto error = [](std::string_view a_what) { return std::format("error: {}; {}", a_what, USAGE); };
		Command    command;
		if (words.empty() || words[0] == "status") {
			if (words.size() > 1) {
				return error("too many words");
			}
			return command;
		}
		const auto verb = words[0];
		if (verb == "on") {
			command.kind = Command::Kind::kOn;
			if (words.size() > 2) {
				return error("too many words");
			}
			if (words.size() == 2) {
				const auto word = words[1];
				std::uint32_t id = 0;
				const auto [end, ec] = std::from_chars(word.data(), word.data() + word.size(), id);
				if (ec != std::errc{} || end != word.data() + word.size() || id == 0) {
					return error(std::format("'{}' is not a player id", word));
				}
				command.player = id;
			}
			return command;
		}
		if (verb == "off" || verb == "wait" || verb == "follow") {
			if (words.size() != 1) {
				return error("too many words");
			}
			command.kind = verb == "off" ? Command::Kind::kOff : verb == "wait" ? Command::Kind::kWait : Command::Kind::kFollow;
			return command;
		}
		if (verb == "mode") {
			if (words.size() != 2 || (words[1] != "follow" && words[1] != "travel")) {
				return error("mode takes follow or travel");
			}
			command.kind = Command::Kind::kMode;
			command.mode = words[1] == "follow" ? Mode::kFollow : Mode::kTravel;
			return command;
		}
		return error(std::format("no friendbot command '{}'", verb));
	}

	// ---- places and doors ----

	// Where someone is, as PlayerState says it: an interior cell, or a worldspace (0 for the other).
	struct Place
	{
		std::uint32_t cell = 0;
		std::uint32_t worldspace = 0;

		[[nodiscard]] bool Known() const { return cell != 0 || worldspace != 0; }
		friend bool operator==(const Place&, const Place&) = default;
	};

	struct Point
	{
		float x = 0.0f, y = 0.0f, z = 0.0f;
	};

	inline float Distance(const Point& a_a, const Point& a_b)
	{
		return std::sqrt((a_a.x - a_b.x) * (a_a.x - a_b.x) + (a_a.y - a_b.y) * (a_a.y - a_b.y) + (a_a.z - a_b.z) * (a_a.z - a_b.z));
	}

	// A load door in our loaded area and where it leads (its ExtraTeleport's linked door's place). locked: locked, and
	// we carry no key to it (activating it would open the lockpick menu, or say it needs a key: never a way through).
	struct Door
	{
		std::uint32_t ref = 0;
		Point         at;
		Place         to;
		bool          locked = false;
	};

	// How far from where the host was last seen here a door may be and still be the one they took, when none leads to
	// the place they are in now (a door whose far side our game names otherwise, or a place a door leads to by a script).
	inline constexpr float DOOR_FALLBACK_RADIUS = 1000.0f;

	// The door the host took: of those that lead where the host is now, the nearest to where they were last seen here;
	// failing that, the nearest load door within DOOR_FALLBACK_RADIUS of that spot. None when nothing fits (fast travel,
	// a script's move): the bot then waits for the host to come back or for a command. a_exactOnly (the leader never seen
	// here, a_lastSeen our own spot): only a door that leads where they are, no fallback. A locked door (Door::locked)
	// and one already given up on here (a_skip: not reached, or not through after DOOR_TRIES) are never picked.
	inline std::optional<std::size_t> PickDoor(const std::vector<Door>& a_doors, const Place& a_hostNow, const Point& a_lastSeen, bool a_exactOnly = false,
		const std::vector<std::uint32_t>& a_skip = {})
	{
		const auto usable = [&](const Door& a_door) { return !a_door.locked && std::ranges::find(a_skip, a_door.ref) == a_skip.end(); };
		std::optional<std::size_t> best;
		float                      bestDistance = 0.0f;
		for (std::size_t i = 0; i < a_doors.size(); ++i) {
			if (!(a_doors[i].to == a_hostNow) || !usable(a_doors[i])) {
				continue;
			}
			const float d = Distance(a_doors[i].at, a_lastSeen);
			if (!best || d < bestDistance) {
				best = i;
				bestDistance = d;
			}
		}
		if (best || a_exactOnly) {
			return best;
		}
		for (std::size_t i = 0; i < a_doors.size(); ++i) {
			if (!usable(a_doors[i])) {
				continue;
			}
			const float d = Distance(a_doors[i].at, a_lastSeen);
			if (d <= DOOR_FALLBACK_RADIUS && (!best || d < bestDistance)) {
				best = i;
				bestDistance = d;
			}
		}
		return best;
	}

	// Whether a reference about to be disabled or deleted must first take our package with it: the player is AI-driven on a
	// package that names it (as its target or the place near it). Its AI process goes with the disable, and the engine reads
	// a package's target's process every frame of the player's update.
	inline bool LetGoBefore(bool a_aiDriven, std::uint32_t a_target, std::uint32_t a_near, std::uint32_t a_going)
	{
		return a_aiDriven && a_going != 0 && (a_going == a_target || a_going == a_near);
	}

	// ---- the person playing takes over ----

	// The control map's user-event groups (its last column; RE::UserEvents::USER_EVENT_FLAG) that mark a menu's or the
	// console's key.
	inline constexpr std::uint32_t GROUP_MENU = 1u << 3;
	inline constexpr std::uint32_t GROUP_CONSOLE = 1u << 4;

	// The game's user events (its control map's names, a_groups its groups for the event) whose key does not take the
	// player from the bot: a key whose job is a save, a load, a menu or the console. Those are quick save and quick load
	// (the save hook lets go for the save; a load lets go before it), the Pip-Boy and its pages (Pipboy, QuickStats,
	// QuickInventory, QuickData, QuickMap, QuickRadio: the hook lets the key through and the bot lets go under the menu),
	// pause, favourites and its hotkeys, the console, screenshots and the free camera's path, by name and by group, so a
	// menu key the game or a mod adds is kept out too. Every other key the game binds in play (moving, jumping, E, the
	// weapon's keys) is the person playing taking over.
	inline bool TakesOver(std::string_view a_userEvent, std::uint32_t a_groups = 0)
	{
		constexpr std::string_view KEPT[] = { "Quicksave", "Quickload", "Pipboy", "Pause", "Journal", "Console", "ConsoleToggles", "Screenshot", "CameraPath",
			"Wait", "Quickkeys", "QuickStats", "QuickInventory", "QuickData", "QuickMap", "QuickRadio" };
		return !a_userEvent.empty() && (a_groups & (GROUP_MENU | GROUP_CONSOLE)) == 0 && std::ranges::find(KEPT, a_userEvent) == std::end(KEPT);
	}

	// The control map's devices the person playing's keys are read from.
	enum class KeyDevice : std::uint8_t
	{
		kKeyboard,
		kMouse,
	};

	// A key's code in the game's control map as the Windows virtual key to watch (GetAsyncKeyState), 0 for none. The
	// keyboard's codes are virtual keys already (the game's own map: Forward 0x57 W, Quickload 0x78 F9, Run 0x43 C; 0xFF
	// is no key): reading them as scan codes made C watched as F9, so F9 took over as "Run" (the rig, 2026-11-28). The
	// mouse's are its buttons, 0 left to 4 the second side button; its wheel and movement (0x800 and up) are no key.
	inline std::uint32_t WatchKey(KeyDevice a_device, std::int32_t a_code)
	{
		if (a_device == KeyDevice::kKeyboard) {
			return a_code > 0 && a_code < 0xFF ? static_cast<std::uint32_t>(a_code) : 0;
		}
		constexpr std::uint32_t MOUSE[] = { 0x01, 0x02, 0x04, 0x05, 0x06 };
		return a_code >= 0 && a_code < static_cast<std::int32_t>(std::size(MOUSE)) ? MOUSE[a_code] : 0;
	}

	// One of the control map's bindings in play (its main gameplay context).
	struct Binding
	{
		std::string   userEvent;
		KeyDevice     device = KeyDevice::kKeyboard;
		std::int32_t  code = 0;
		std::uint32_t groups = 0;
	};

	// A key watched for the person playing taking over, and the user event it is the key of.
	struct WatchedKey
	{
		std::uint32_t key = 0;
		std::string   userEvent;
	};

	// The keys that take over (TakesOver), one entry a key: a key that any kept event has as well (a save's, a load's, a
	// menu's) is never watched, whatever else it does.
	inline std::vector<WatchedKey> KeysToWatch(const std::vector<Binding>& a_bindings)
	{
		std::vector<std::uint32_t> kept;
		for (const auto& b : a_bindings) {
			if (const auto key = WatchKey(b.device, b.code); key != 0 && !TakesOver(b.userEvent, b.groups)) {
				kept.push_back(key);
			}
		}
		std::vector<WatchedKey> watched;
		for (const auto& b : a_bindings) {
			const auto key = WatchKey(b.device, b.code);
			if (key != 0 && TakesOver(b.userEvent, b.groups) && std::ranges::find(kept, key) == kept.end() &&
				std::ranges::find(watched, key, &WatchedKey::key) == watched.end()) {
				watched.push_back({ key, b.userEvent });
			}
		}
		return watched;
	}

	// ---- the engine asks whether the player is AI-driven (a save, the Pip-Boy key) ----

	enum class Ask : std::uint8_t
	{
		kEngineAnswers,  // the bot isn't driving: the engine's own answer
		kLetGoNow,       // the main thread: let go, then the engine's answer (it is the one for a player nobody drives)
		kNotDrivenLater, // off it: answer "not AI-driven" and let go on the main thread's next frame (AskedWhy)
	};

	inline Ask EngineAsks(bool a_driving, bool a_mainThread)
	{
		return !a_driving ? Ask::kEngineAnswers : a_mainThread ? Ask::kLetGoNow : Ask::kNotDrivenLater;
	}

	// What asked, off the main thread, since the last frame: bits the hook sets, the frame reads.
	inline constexpr std::uint32_t ASKED_SAVE = 1u << 0;
	inline constexpr std::uint32_t ASKED_PIPBOY = 1u << 1;

	// Why the frame lets go for the asks a_asked holds ("" for none): the save's reason first (the rig looks for it).
	inline std::string AskedWhy(std::uint32_t a_asked)
	{
		if (a_asked & ASKED_SAVE) {
			return "a save is asked for";
		}
		return a_asked & ASKED_PIPBOY ? "the Pip-Boy key" : std::string{};
	}

	// Which watched key went down: a key counts once it has been seen up while watched, so one held as the watch began (the
	// Enter that shut the console, a key held through a menu) never takes over until it is pressed again.
	class KeyEdges
	{
	public:
		struct Key
		{
			std::uint32_t code = 0;  // the caller's code for the key (a virtual-key code)
			bool          down = false;
		};

		// One poll of the watched keys: the first that is down now and was seen up since the watch began, if any.
		std::optional<std::uint32_t> Poll(const std::vector<Key>& a_keys)
		{
			std::optional<std::uint32_t> pressed;
			for (const auto& key : a_keys) {
				const auto at = std::ranges::find(seenUp, key.code);
				if (!key.down) {
					if (at == seenUp.end()) {
						seenUp.push_back(key.code);
					}
				} else if (at != seenUp.end() && !pressed) {
					seenUp.erase(at);  // pressed: it counts again only after it is let go (another down at once counts next poll)
					pressed = key.code;
				}
			}
			return pressed;
		}

		// Not watched now (a menu, the bot not driving): every key must be seen up again before it counts.
		void Reset() { seenUp.clear(); }

	private:
		std::vector<std::uint32_t> seenUp;
	};

	// ---- enemies ----

	// An actor near us the bot might fight.
	struct Candidate
	{
		std::uint32_t ref = 0;
		float         toUs = 0.0f;    // units from our player
		float         toHost = 0.0f;  // units from the host's stand-in (toUs when there is none)
		bool          alive = false;
		bool          hostile = false;   // hostile to our player (Actor::GetHostileToActor)
		bool          inCombat = false;  // in combat now: fighting the two of us, not just a raider asleep in a chair
		bool          seen = false;      // in our line of sight (PlayerCharacter::HasLOSToTarget)
	};

	// How near an enemy must be, to us or to the host, to be fought.
	inline constexpr float FIGHT_RANGE = 3000.0f;

	// What the bot fights: the nearest to us of the live, hostile actors in combat that we can see, within FIGHT_RANGE of
	// us or of the host. The friend's game knows only that much of what the host fights: an enemy in combat near the two
	// of them is fighting one of them.
	inline std::optional<std::size_t> PickTarget(const std::vector<Candidate>& a_candidates)
	{
		std::optional<std::size_t> best;
		for (std::size_t i = 0; i < a_candidates.size(); ++i) {
			const auto& c = a_candidates[i];
			if (!c.alive || !c.hostile || !c.inCombat || !c.seen || std::min(c.toUs, c.toHost) > FIGHT_RANGE) {
				continue;
			}
			if (!best || c.toUs < a_candidates[*best].toUs) {
				best = i;
			}
		}
		return best;
	}

	// ---- aiming with the right stick ----

	struct AimSettings
	{
		float full = 30.0f;      // degrees off at which the stick is pushed all the way
		float push = 0.8f;       // the stick's furthest push
		float deadband = 0.5f;   // degrees: closer than this, no push
		float fireWithin = 4.0f; // degrees: the trigger is held while both errors are within this
	};

	struct Aim
	{
		float rightX = 0.0f;  // + turns right
		float rightY = 0.0f;  // + looks up
		bool  fire = false;
	};

	// The game's pitch (data.angle.x, in degrees) to look at something a_dz above us, a_horizontal away: the game's pitch
	// grows looking down, so up is negative.
	inline float PitchTo(float a_dz, float a_horizontal)
	{
		return -std::atan2(a_dz, std::max(a_horizontal, 1.0f)) * 180.0f / std::numbers::pi_v<float>;
	}

	// One frame's right stick toward a target: a_yawOff is the target's bearing less our heading (-180..180, + to the
	// right), a_pitchOff the pitch to it less ours (+ means look further down). Pushed in proportion to how far off, as
	// walkto turns, and the trigger held once the aim is close.
	inline Aim AimAt(float a_yawOff, float a_pitchOff, const AimSettings& a_settings = {})
	{
		Aim        out;
		const auto axis = [&](float a_off) {
			if (!std::isfinite(a_off) || std::abs(a_off) <= a_settings.deadband) {
				return 0.0f;
			}
			return std::clamp(a_off / a_settings.full, -1.0f, 1.0f) * a_settings.push;
		};
		out.rightX = axis(a_yawOff);
		out.rightY = -axis(a_pitchOff);
		out.fire = std::isfinite(a_yawOff) && std::isfinite(a_pitchOff) && std::abs(a_yawOff) <= a_settings.fireWithin && std::abs(a_pitchOff) <= a_settings.fireWithin;
		return out;
	}

	// ---- the bot's states ----

	enum class State : std::uint8_t
	{
		kOff,
		kFollow,  // on a package after the host's stand-in
		kWait,    // told to wait: stands where it is
		kDoor,    // the host went through a load door: on its way to it, then through it
		kFight,   // aiming and firing with the pad
		kPaused,  // on, but something keeps it from moving now (Facts::Pause says what): resumes by itself
	};

	inline std::string_view Name(State a_state)
	{
		switch (a_state) {
		case State::kOff:
			return "off";
		case State::kFollow:
			return "follow";
		case State::kWait:
			return "wait";
		case State::kDoor:
			return "door";
		case State::kFight:
			return "fight";
		case State::kPaused:
			return "paused";
		}
		return "?";
	}

	// What the game says this frame.
	struct Facts
	{
		bool inGame = false;     // a game is loaded and our player is in a cell
		bool loading = false;    // a loading screen is up
		bool menu = false;       // a menu that takes control is open (the bot never keeps the player AI-driven under one)
		bool dialogue = false;   // our player is in a conversation
		bool down = false;       // our player is dead or downed
		bool hostKnown = false;  // the player we follow is in the session
		Place ourPlace;
		Place hostPlace;           // where the host's latest state says they are
		bool  hostHere = false;    // their stand-in is in our loaded area
		std::uint32_t hostActor = 0;  // the stand-in's form id (it changes as the mod respawns it: a save, a load)
		Point hostAt;              // the stand-in's position (hostHere)
		Point us;                  // our player's position
		std::optional<std::uint32_t> target;  // the enemy PickTarget chose, if any
		std::optional<Door>          door;    // kDoor: the door picked when the host left (the glue picks it once, on leaving)
		// Play-along (PlayAlongPlan.h), with Bot::SetAlong on: the package's location radius (the follow distance, where the
		// engine stops the player; 0: the engine's own) and its preferred speed (PACKAGE_DATA::maxSpeed; -1: the package's
		// own). A change of either makes the package again.
		float       radius = 0.0f;
		std::int8_t speed = -1;
	};

	// What the game is to do this frame.
	enum class Action : std::uint8_t
	{
		kNone,
		kRelease,       // AI-driven off, the made package dropped, the pad let go
		kFollowHost,    // AI-driven on, a package after the host's stand-in (Mode says which)
		kTravelToDoor,  // AI-driven on, a Travel package to the door
		kUseDoor,       // let go, then the player activates the door (as pressing E: the load is the game's own)
		kFight,         // let go of the AI; the pad aims at the target and fires (every frame of a fight)
		kPickDoor,      // let go, and pick the door the host took (PickDoor) to hand back in Facts::door (asked again every DOOR_RETRY)
		kTravelToHost,  // play-along: let go, and the mod's own travel to a friend (Party::TeleportTo, the teleport key's hold)
	};

	struct Decision
	{
		Action      action = Action::kNone;
		std::string log;  // a line for the plugin log when the state changes, or "" for none
		// kFollowHost only: the follow begins (from another state) or has a new leader, not the package renewed (TRAVEL_RENEW,
		// FOLLOW_RENEW, a new radius or speed). A renewal leaves an aim at the point under the leader alone (FriendBot.cpp).
		bool        fresh = false;
	};

	// How long a fight goes on with no target seen, before the bot follows again.
	inline constexpr auto FIGHT_GRACE = std::chrono::seconds(3);
	// How close to a door it must come before activating it, and how long a use is given to load before another try.
	inline constexpr float DOOR_REACH = 160.0f;
	// A Travel package to a door can end short of DOOR_REACH: the navmesh stops before a door set in a wall (the rig, 2026-11-28:
	// Valentine's office door, the friend stood still 168 units off it for 90 s). One that has stopped (moved less than
	// DOOR_STALL_MOVE in DOOR_STALL) within DOOR_STALL_REACH of the door has got as near as it will: it uses the door from there,
	// as a player can from where E reaches it.
	inline constexpr float DOOR_STALL_REACH = 400.0f;
	inline constexpr float DOOR_STALL_MOVE = 24.0f;
	inline constexpr auto  DOOR_STALL = std::chrono::seconds(3);
	inline constexpr auto  DOOR_RETRY = std::chrono::seconds(6);
	inline constexpr int   DOOR_TRIES = 3;
	// A door the Travel package does not bring us nearer (DOOR_PROGRESS closer) in DOOR_NO_PROGRESS, out of the stall's
	// reach, cannot be reached from here (no navmesh path, a gate): given up on, and another door looked for. A door given up
	// on (so, or not through after DOOR_TRIES) is not picked again in this place.
	inline constexpr float DOOR_PROGRESS = 48.0f;
	inline constexpr auto  DOOR_NO_PROGRESS = std::chrono::seconds(30);
	// A Travel package made again whenever the host has moved this far from where the last one was aimed, or this long
	// after it; a Follow package only when the stand-in changed, or this long after it (a package can end on its own).
	inline constexpr float TRAVEL_RENEW_DISTANCE = 256.0f;
	inline constexpr auto  TRAVEL_RENEW = std::chrono::seconds(3);
	inline constexpr auto  FOLLOW_RENEW = std::chrono::seconds(15);
	// How long a let-go the engine asked for (a save, the Pip-Boy key) holds before the bot drives again: past the save the
	// question came before (a quick save is queued, then made a frame or two later) or the Pip-Boy opening.
	inline constexpr auto  LET_GO_HOLD = std::chrono::seconds(2);
	// Play-along: the leader's stand-in gone from our loaded area in the same place (they ran far, fast traveled within the
	// worldspace) this long, or the door they took not found, before the mod's own travel to them; a travel given this
	// long to land before the next; and this many in TRAVEL_WINDOW, after which it walks only until the oldest is out of the window.
	inline constexpr auto  OUT_OF_RANGE_GRACE = std::chrono::seconds(8);
	inline constexpr auto  NO_DOOR_GRACE = std::chrono::seconds(2);
	inline constexpr auto  TRAVEL_RETRY = std::chrono::seconds(20);
	inline constexpr int   TRAVEL_TRIES = 3;  // in any TRAVEL_WINDOW: a long follow keeps its travels, a bad spot can't burn them all
	inline constexpr auto  TRAVEL_WINDOW = std::chrono::minutes(5);
	// A travel asked for again within TRAVEL_GAIN of the last gained nothing (the bot landed and was lost again at once);
	// TRAVELS_WITHOUT_GAIN of those in a row and the follow travels no more (the live rig: stuck again within 25 s of each
	// landing). 3 in 5 min alone still allowed 36 an hour for a bot lost for good.
	inline constexpr auto  TRAVEL_GAIN = std::chrono::minutes(2);
	inline constexpr int   TRAVELS_WITHOUT_GAIN = 2;
	// A stuck give-up with the leader more than FLOOR_APART above or below: on another floor, which the package found no
	// way to (the live rig: the host's bot stuck between floors of an interior, its travels landing on three floors). A travel
	// there is right, so it uses up neither TRAVEL_TRIES nor TRAVELS_WITHOUT_GAIN; FLOOR_TRAVELS of them at most in a follow.
	inline constexpr float FLOOR_APART = 150.0f;
	inline constexpr int   FLOOR_TRAVELS = 10;
	// Back beside the leader (within the follow radius and KEPT_UP_MARGIN) for KEPT_UP after a travel: that travel gained
	// something, and the count of ones that gained nothing starts over.
	inline constexpr float KEPT_UP_MARGIN = 150.0f;
	inline constexpr auto  KEPT_UP = std::chrono::seconds(30);

	// Why a travel is made (Bot::Travel): only kStuck and kDoor can be ones that gained nothing; kFloor is not counted at all.
	enum class TravelKind : std::uint8_t
	{
		kLost,   // the leader out of range or elsewhere (a fast travel of theirs)
		kStuck,  // the stuck moves failed
		kDoor,   // a door that could not be reached or would not take us through
		kFloor,  // the stuck moves failed with the leader on another floor (FLOOR_APART)
	};
	// With travel allowed, a door of ours to where the leader is (never seen here) farther than this is not walked to: the
	// mod's travel instead. A straight line is the least a path can be, so a door this far away is at least this far to walk.
	inline constexpr float DOOR_NEAR_ENOUGH = 1500.0f;

	class Bot
	{
	public:
		// The user's commands. Each returns the line to log.
		std::string TurnOn(std::uint32_t a_player)
		{
			wanted = State::kFollow;
			player = a_player;
			Reset();
			return std::format("on, following {}", a_player == 0 ? std::string{ "the first other player" } : std::format("player {}", a_player));
		}
		std::string TurnOff()
		{
			wanted = State::kOff;
			return "off";
		}
		std::string Wait()
		{
			if (wanted == State::kOff) {
				return "off: not waiting";
			}
			wanted = State::kWait;
			return "waiting";
		}
		std::string Follow()
		{
			if (wanted == State::kOff) {
				return "off: friendbot on first";
			}
			wanted = State::kFollow;
			Reset();
			return "following";
		}
		std::string SetMode(Mode a_mode)
		{
			mode = a_mode;
			issued.reset();  // the next frame makes the new kind of package
			return a_mode == Mode::kFollow ? std::string{ "mode follow (unsafe: it crashed the friend's game once the host's stand-in went; for looking into that only)" } :
			                                 std::format("mode {}", Name(a_mode));
		}

		// Play-along's follow (PlayAlongPlan.h): the leader leaving the session turns the bot off. Where the leader went
		// can't be walked to (a fast travel, no door found, out of range), it pauses and says why, and follows again once a
		// walk reaches them. Only with a_allowTravel (follow N travel) does it use the mod's own travel to them instead
		// (Action::kTravelToHost): TRAVEL_TRIES times at most in any TRAVEL_WINDOW, however often the leader is reached between;
		// past that it pauses as without until the window frees one. Off: the friend bot as it always was.
		void SetAlong(bool a_on, bool a_allowTravel = false)
		{
			along = a_on;
			allowTravel = a_on && a_allowTravel;
			travels = 0;
			travelTimes.clear();
			travelAt.reset();
			wasted = 0;
			travelGivenUp = false;
			countedAt.reset();
			floorTravels = 0;
			keptUpSince.reset();
			undo.reset();
			refusedWhy.clear();
			retryWhy.clear();
			notHereSince.reset();
			// Where the leader was seen is this follow's to learn: a stale spot from an earlier one would send a door
			// search to the wrong side (Search).
			seenHere = {};
			lastSeen = {};
		}
		[[nodiscard]] bool Along() const { return along; }
		[[nodiscard]] bool TravelAllowed() const { return allowTravel; }
		[[nodiscard]] int Travels() const { return travels; }

		// The package the player had is gone (a save or a load let go of it): the next frame makes another.
		void Renew() { issued.reset(); }

		// The glue let go of the player because the engine asked whether it is AI-driven (a save, the Pip-Boy key): no
		// package until a_for has passed, the bot paused for a_why meanwhile. Another let-go only lengthens it.
		void LetGoFor(Clock::time_point a_now, Clock::duration a_for, std::string a_why)
		{
			if (!holdUntil || a_now + a_for > *holdUntil) {
				holdUntil = a_now + a_for;
			}
			holdWhy = std::move(a_why);
			issued.reset();
		}

		// The person playing pressed one of the game's keys (a_what names it): the bot waits, the player theirs, until
		// `friendbot follow`. "" when the bot is off or already waiting.
		std::string TakeOver(std::string_view a_what)
		{
			if (wanted == State::kOff || wanted == State::kWait) {
				return {};
			}
			wanted = State::kWait;
			holdUntil.reset();
			++takeovers;
			return std::format("the player took over ({}): waiting until friendbot follow", a_what);
		}
		[[nodiscard]] std::uint32_t Takeovers() const { return takeovers; }
		// Whether the person playing's keys are watched: the bot is on and not told to wait.
		[[nodiscard]] bool WatchesKeys() const { return wanted == State::kFollow; }

		[[nodiscard]] State Now() const { return state; }
		[[nodiscard]] State Wanted() const { return wanted; }
		[[nodiscard]] Mode Package() const { return mode; }
		[[nodiscard]] std::uint32_t Player() const { return player; }
		[[nodiscard]] const std::string& Pause() const { return pauseWhy; }
		[[nodiscard]] const std::optional<Door>& DoorTaken() const { return door; }
		[[nodiscard]] bool On() const { return wanted != State::kOff; }

		// One frame.
		Decision Step(Clock::time_point a_now, const Facts& a_facts)
		{
			if (wanted == State::kOff) {
				return Enter(State::kOff, Action::kRelease, "off");
			}
			if (along && a_facts.inGame && !a_facts.loading && !a_facts.hostKnown) {
				wanted = State::kOff;
				return Enter(State::kOff, Action::kRelease, std::format("player {} is not in the session (left, or the session ended): follow off", player));
			}
			if (holdUntil) {
				if (a_now < *holdUntil) {
					pauseWhy = holdWhy;
					return Enter(State::kPaused, Action::kRelease, std::format("paused: {}", pauseWhy));
				}
				holdUntil.reset();
			}
			if (const auto why = PauseReason(a_facts); !why.empty()) {
				// A door the host took is kept through the load it leads to (a loading screen is a pause): the cell is
				// compared again once it is over.
				pauseWhy = why;
				return Enter(State::kPaused, Action::kRelease, std::format("paused: {}", why));
			}
			pauseWhy.clear();
			if (wanted == State::kWait) {
				door.reset();
				return Enter(State::kWait, Action::kRelease, "waiting");
			}
			if (a_facts.hostHere) {
				lastSeen = a_facts.hostAt;
				seenHere = a_facts.ourPlace;
			}

			// A fight comes first, wherever the host is.
			if (a_facts.target) {
				lastTargetAt = a_now;
				const bool changed = state != State::kFight || fighting != *a_facts.target;
				fighting = *a_facts.target;
				state = State::kFight;
				issued.reset();
				return { Action::kFight, changed ? std::format("fight {:08X}", *a_facts.target) : std::string{} };
			}
			if (state == State::kFight && a_now - lastTargetAt < FIGHT_GRACE) {
				return { Action::kFight, {} };  // no target this frame: the pad is let go, and it looks again
			}

			// The host is somewhere else than we are: the door they took.
			if (a_facts.ourPlace.Known() && a_facts.hostPlace.Known() && !(a_facts.hostPlace == a_facts.ourPlace)) {
				if (door && arrivedFrom && !(a_facts.ourPlace == *arrivedFrom)) {
					// Through a door, but not yet where the host is (a door to a hall, the host already further on): the
					// next door from here.
					door.reset();
				}
				if (!(failedIn == a_facts.ourPlace)) {
					failedDoors.clear();  // the doors given up on were another place's
					failedIn = a_facts.ourPlace;
				}
				if (!door) {
					const bool usable = a_facts.door && !a_facts.door->locked && std::ranges::find(failedDoors, a_facts.door->ref) == failedDoors.end();
					if (!usable) {
						// Never seen here (we came here without them: a walkto errand, a follow begun elsewhere): no door
						// they took to look for, so a load door of ours that leads where they are, the nearest to us
						// (DoorSearch). Seen here: the door near where they were last seen.
						const bool neverSeen = !(seenHere == a_facts.ourPlace);
						if (neverSeen != searchFromUs) {
							searchFromUs = neverSeen;
							askedAt.reset();
							searchSince.reset();
						}
						const bool none = searchSince && a_now - *searchSince >= NO_DOOR_GRACE;
						if (CanTravel(a_now) && none) {
							return Travel(a_now, neverSeen ? "the leader is elsewhere, was never seen here, and no load door here leads where they are" :
							                                 "no load door near where the leader was last seen leads where they went (a fast travel?)");
						}
						const std::string given = failedDoors.empty() ? std::string{} : std::format(" ({} given up on here)", failedDoors.size());
						if (neverSeen) {
							pauseWhy = (none ? "the host is elsewhere, was never seen here, and no load door here leads where they are" :
							                   "looking for a load door here that leads where the host is") +
							           given + WalkOnly(a_now);
						} else {
							pauseWhy = "looking for the load door the host took" + given + WalkOnly(a_now);
						}
						auto decision = Enter(State::kPaused, Action::kRelease, std::format("paused: {}", pauseWhy));
						if (!askedAt || a_now - *askedAt >= DOOR_RETRY) {
							askedAt = a_now;
							if (!searchSince) {
								searchSince = a_now;
							}
							searchAt = a_facts.us;
							decision.action = Action::kPickDoor;
						}
						return decision;
					}
					if (searchFromUs && CanTravel(a_now) && Distance(a_facts.door->at, a_facts.us) > DOOR_NEAR_ENOUGH) {
						// Never seen here (a fresh follow, a walkto errand), and the door that leads to them a long walk
						// off: the mod's travel first.
						return Travel(a_now, std::format("the leader is elsewhere, was never seen here, and the load door here that leads where they are "
														 "({:08X}) is {:.0f} away",
												 a_facts.door->ref, Distance(a_facts.door->at, a_facts.us)));
					}
					door = a_facts.door;
					searchSince.reset();
					arrivedFrom = a_facts.ourPlace;
					tries = 0;
					usedAt.reset();
					stillSince.reset();
					doorBest = Distance(door->at, a_facts.us);
					doorProgressAt = a_now;
					state = State::kDoor;
					issued = a_now;
					return { Action::kTravelToDoor, std::format("door {:08X} to {} (cell {:08X} world {:08X}), {:.0f} away", door->ref,
														  door->to == a_facts.hostPlace ? "where the host is" : "near where the host was last seen", door->to.cell,
														  door->to.worldspace, Distance(door->at, a_facts.us)) };
				}
				const float toDoor = Distance(door->at, a_facts.us);
				if (state != State::kDoor) {
					// Back on the way to the door after something else (a fight, a menu, the Pip-Boy, a conversation, a
					// hold): the package is made again, and the clocks start over from here. Time spent off it is no
					// failure to reach the door, nor a stop near it.
					doorBest = toDoor;
					doorProgressAt = a_now;
					stillSince.reset();
				}
				state = State::kDoor;
				if (!stillSince || Distance(a_facts.us, stillAt) > DOOR_STALL_MOVE) {
					stillAt = a_facts.us;
					stillSince = a_now;
				}
				const bool stalled = toDoor <= DOOR_STALL_REACH && a_now - *stillSince >= DOOR_STALL;
				if (toDoor > DOOR_REACH && !stalled) {
					if (toDoor < doorBest - DOOR_PROGRESS) {
						doorBest = toDoor;
						doorProgressAt = a_now;
					}
					if (a_now - doorProgressAt >= DOOR_NO_PROGRESS) {
						// Not reached: given up on. With travel, the mod's travel at once (the next door is as likely out
						// of reach as this one: the live rig gave up on two in a row outside Corvega); else another door
						// looked for, or a pause.
						const auto ref = door->ref;
						GiveUpDoor();
						if (CanTravel(a_now)) {
							return Travel(a_now, std::format("door {:08X} could not be reached ({} s without getting nearer)", ref,
													 std::chrono::duration_cast<std::chrono::seconds>(DOOR_NO_PROGRESS).count()),
								TravelKind::kDoor);
						}
						pauseWhy = std::format("door {:08X} could not be reached ({} s without getting nearer): looking for another", ref,
									   std::chrono::duration_cast<std::chrono::seconds>(DOOR_NO_PROGRESS).count()) +
						           WalkOnly(a_now);
						return Enter(State::kPaused, Action::kRelease, std::format("paused: {}", pauseWhy));
					}
					if (!issued || a_now - *issued >= FOLLOW_RENEW) {
						issued = a_now;
						return { Action::kTravelToDoor, {} };
					}
					return {};
				}
				if (!usedAt || a_now - *usedAt >= DOOR_RETRY) {
					if (tries >= DOOR_TRIES) {
						const auto ref = door->ref;
						GiveUpDoor();
						if (CanTravel(a_now)) {
							return Travel(a_now, std::format("door {:08X} did not take us through after {} tries", ref, DOOR_TRIES), TravelKind::kDoor);
						}
						pauseWhy = std::format("door {:08X} did not take us through after {} tries", ref, DOOR_TRIES) + WalkOnly(a_now);
						return Enter(State::kPaused, Action::kRelease, std::format("paused: {}", pauseWhy));
					}
					++tries;
					usedAt = a_now;
					issued.reset();
					return { Action::kUseDoor, std::format("activate door {:08X} (try {} of {})", door->ref, tries, DOOR_TRIES) };
				}
				return {};
			}

			// The same place: after the host.
			door.reset();
			arrivedFrom.reset();
			askedAt.reset();
			searchSince.reset();
			failedDoors.clear();
			if (!a_facts.hostKnown || !a_facts.hostHere) {
				if (CanTravel(a_now) && a_facts.hostKnown) {
					if (!notHereSince) {
						notHereSince = a_now;
					}
					if (a_now - *notHereSince >= OUT_OF_RANGE_GRACE) {
						return Travel(a_now, "the leader is out of range (their stand-in is not in our loaded area)");
					}
				}
				pauseWhy = a_facts.hostKnown ? "the host's stand-in is not here" + WalkOnly(a_now) : std::string{ "no host in the session" };
				return Enter(State::kPaused, Action::kRelease, std::format("paused: {}", pauseWhy));
			}
			notHereSince.reset();
			// With the leader again. The travels made stay counted: TRAVEL_TRIES is for any TRAVEL_WINDOW.
			travelAt.reset();
			// Kept up with the leader for KEPT_UP since a counted travel: it gained something (Wasted starts over).
			if (countedAt && Distance(a_facts.hostAt, a_facts.us) <= a_facts.radius + KEPT_UP_MARGIN) {
				if (!keptUpSince) {
					keptUpSince = a_now;
				} else if (a_now - *keptUpSince >= KEPT_UP) {
					wasted = 0;
					countedAt.reset();
					keptUpSince.reset();
				}
			} else {
				keptUpSince.reset();
			}
			const bool entering = state != State::kFollow;
			const bool newLeader = issued && a_facts.hostActor != issuedFor;
			bool       renew = entering || !issued || a_facts.hostActor != issuedFor || a_facts.radius != issuedRadius || a_facts.speed != issuedSpeed;
			if (!renew) {
				const auto age = a_now - *issued;
				renew = mode == Mode::kTravel ? (age >= TRAVEL_RENEW || Distance(a_facts.hostAt, issuedAt) >= TRAVEL_RENEW_DISTANCE) : age >= FOLLOW_RENEW;
			}
			state = State::kFollow;
			if (!renew) {
				return {};
			}
			issued = a_now;
			issuedFor = a_facts.hostActor;
			issuedAt = a_facts.hostAt;
			issuedRadius = a_facts.radius;
			issuedSpeed = a_facts.speed;
			return { Action::kFollowHost,
				entering ? std::format("follow {:08X} on a {} package, {:.0f} away", a_facts.hostActor, Name(mode), Distance(a_facts.hostAt, a_facts.us)) : std::string{},
				entering || newLeader };
		}

	private:
		// The mod's travels made in the TRAVEL_WINDOW before a_now.
		[[nodiscard]] int RecentTravels(Clock::time_point a_now) const
		{
			return static_cast<int>(std::ranges::count_if(travelTimes, [&](Clock::time_point a_at) { return a_now - a_at < TRAVEL_WINDOW; }));
		}

		// Play-along may still use the mod's travel to the leader: asked for (follow N travel), and fewer than TRAVEL_TRIES
		// made in the last TRAVEL_WINDOW.
		[[nodiscard]] bool CanTravel(Clock::time_point a_now) const
		{
			return along && allowTravel && !travelGivenUp && refusedWhy.empty() && RecentTravels(a_now) < TRAVEL_TRIES;
		}

		// The travels in a row that gained nothing, counting the last one if a new one (stuck or door) is asked for within
		// TRAVEL_GAIN of it.
		[[nodiscard]] int Wasted(Clock::time_point a_now) const
		{
			return countedAt && a_now - *countedAt < TRAVEL_GAIN ? wasted + 1 : 0;
		}

		// Why play-along pauses where a travel would reach the leader: nothing while it may still travel, or for the friend
		// bot of old.
		[[nodiscard]] std::string WalkOnly(Clock::time_point a_now) const
		{
			if (!along || CanTravel(a_now)) {
				return {};
			}
			if (allowTravel && !refusedWhy.empty()) {
				return std::format(" (walking only: the mod's travel was refused: {})", refusedWhy);
			}
			if (allowTravel && travelGivenUp) {
				return std::format(" (walking only: {} travels in a row gained nothing)", TRAVELS_WITHOUT_GAIN);
			}
			return allowTravel ? std::format(" (walking only: the {} travels allowed in {} min are used)", TRAVEL_TRIES,
									 std::chrono::duration_cast<std::chrono::minutes>(TRAVEL_WINDOW).count()) :
			                     std::string{ " (walking only: follow N travel allows the mod's travel)" };
		}

		// Play-along, with CanTravel: the leader can't be walked to (a_why): the mod's own travel to them, once every
		// TRAVEL_RETRY (it lands with a load, which pauses the bot). After the last one the bot only walks (CanTravel).
		// a_kind: only a stuck or a door travel can be one that gained nothing (a leader gone off by fast travel twice in a
		// minute is followed each time); one to another floor (TravelWhenStuck) is right whatever came before, so it is
		// counted neither against TRAVEL_TRIES nor as one that gained nothing, FLOOR_TRAVELS of them at most in a follow.
		Decision Travel(Clock::time_point a_now, std::string a_why, TravelKind a_kind = TravelKind::kLost)
		{
			door.reset();
			arrivedFrom.reset();
			if (travelAt && a_now - *travelAt < TRAVEL_RETRY) {
				pauseWhy = retryWhy.empty() ? std::format("waiting for the travel to player {} to land", player) : retryWhy;
				return Enter(State::kPaused, Action::kRelease, std::format("paused: {}", pauseWhy));
			}
			const bool judged = a_kind == TravelKind::kStuck || a_kind == TravelKind::kDoor;
			const int  wastedNow = judged ? Wasted(a_now) : wasted;
			if (judged && wastedNow >= TRAVELS_WITHOUT_GAIN) {
				// A third stuck or door travel asked for within TRAVEL_GAIN of the last, twice over: travelling does not help
				// here (the bot lands and is lost again at once). No more for this follow.
				travelGivenUp = true;
				pauseWhy = std::format("{}: no travel, as the last {} gained nothing (each needed again within {} min)", a_why, TRAVELS_WITHOUT_GAIN,
							   std::chrono::duration_cast<std::chrono::minutes>(TRAVEL_GAIN).count()) +
				           WalkOnly(a_now);
				return Enter(State::kPaused, Action::kRelease, std::format("paused: {}", pauseWhy));
			}
			++travels;
			travelAt = a_now;
			retryWhy.clear();
			keptUpSince.reset();
			undo = Undo{ a_kind, wasted, countedAt };
			std::string counted;
			if (a_kind == TravelKind::kFloor) {
				++floorTravels;
				counted = std::format("the leader on another floor: not counted; {} of {} such in this follow", floorTravels, FLOOR_TRAVELS);
			} else {
				if (judged) {
					wasted = wastedNow;
					countedAt = a_now;
				}
				std::erase_if(travelTimes, [&](Clock::time_point a_at) { return a_now - a_at >= TRAVEL_WINDOW; });
				travelTimes.push_back(a_now);
				counted = std::format("{} of {} in {} min", travelTimes.size(), TRAVEL_TRIES, std::chrono::duration_cast<std::chrono::minutes>(TRAVEL_WINDOW).count());
			}
			state = State::kPaused;
			pauseWhy = std::format("travelling to player {}", player);
			pauseLogged = pauseWhy;
			issued.reset();
			return { Action::kTravelToHost, std::format("{}: the mod's travel to player {} (as the teleport key's hold; {})", a_why, player, counted) };
		}

		static std::string PauseReason(const Facts& a_facts)
		{
			if (!a_facts.inGame) {
				return "not in a game";
			}
			if (a_facts.loading) {
				return "a loading screen";
			}
			if (a_facts.down) {
				return "our player is down";
			}
			if (a_facts.dialogue) {
				return "a conversation";
			}
			if (a_facts.menu) {
				return "a menu is open";
			}
			return {};
		}

		// Into a state, once: the same state again (a pause for the same reason) does and logs nothing.
		Decision Enter(State a_state, Action a_action, std::string a_log)
		{
			if (state == a_state && (a_state != State::kPaused || pauseLogged == pauseWhy)) {
				return {};
			}
			state = a_state;
			issued.reset();
			pauseLogged = a_state == State::kPaused ? pauseWhy : std::string{};
			return { a_action, std::move(a_log) };
		}

		void Reset()
		{
			state = State::kOff;  // the next Step enters its state afresh (and logs it)
			door.reset();
			arrivedFrom.reset();
			issued.reset();
			askedAt.reset();
			searchSince.reset();
			failedDoors.clear();
			holdUntil.reset();
			pauseWhy.clear();
			pauseLogged.clear();
		}

		// The door is given up on: not picked again in this place, and the next search starts afresh.
		void GiveUpDoor()
		{
			if (door) {
				failedDoors.push_back(door->ref);
			}
			door.reset();
			askedAt.reset();
			searchSince.reset();
		}

		State                            wanted = State::kOff;
		State                            state = State::kOff;
		Mode                             mode = Mode::kTravel;
		std::uint32_t                    player = 0;
		std::string                      pauseWhy;
		std::string                      pauseLogged;  // the pause last entered (and logged)
		std::optional<Clock::time_point> issued;      // when the current package was made
		std::uint32_t                    issuedFor = 0;
		Point                            issuedAt;
		Point                            lastSeen;    // where the host's stand-in was last seen in our place
		Place                            seenHere;    // the place it was seen in
		Clock::time_point                lastTargetAt{};
		std::uint32_t                    fighting = 0;
		std::optional<Door>              door;
		std::optional<Place>             arrivedFrom;  // the place the door was picked in
		std::optional<Clock::time_point> usedAt;
		int                              tries = 0;
		Point                            stillAt;     // kDoor: where we stood when we last moved (DOOR_STALL)
		std::optional<Clock::time_point> stillSince;
		std::optional<Clock::time_point> askedAt;  // when the glue was last asked to pick the door (Action::kPickDoor)
		std::optional<Clock::time_point> holdUntil;  // LetGoFor: no package before this
		std::string                      holdWhy;
		std::uint32_t                    takeovers = 0;
		float                            issuedRadius = 0.0f;  // the package's radius and speed when it was made (Facts::radius, speed)
		std::int8_t                      issuedSpeed = -1;
		bool                             along = false;        // SetAlong
		bool                             allowTravel = false;  // SetAlong's a_allowTravel (follow N travel)
		int                              travels = 0;          // the mod's travels to the leader since this follow began (SetAlong)
		std::vector<Clock::time_point>   travelTimes;          // those in the last TRAVEL_WINDOW (CanTravel)
		int                              wasted = 0;           // travels in a row before the last that gained nothing (Wasted)
		bool                             travelGivenUp = false;  // TRAVELS_WITHOUT_GAIN reached: no more travels this follow
		std::optional<Clock::time_point> countedAt;            // the last travel counted (not one to another floor): Wasted
		int                              floorTravels = 0;     // travels to the leader on another floor this follow (FLOOR_TRAVELS)
		std::optional<Clock::time_point> keptUpSince;          // beside the leader since, after the last travel (KEPT_UP)
		struct Undo
		{
			TravelKind                       kind = TravelKind::kLost;
			int                              wasted = 0;
			std::optional<Clock::time_point> countedAt;
		};
		std::optional<Undo>              undo;                  // what the last travel counted, for TravelRefused
		std::string                      refusedWhy;            // Party refused a travel for good (Survival; TravelRefused): walking only this follow
		std::string                      retryWhy;              // Party refused a travel for a moment (TravelRefused): the pause line until the next try
		std::optional<Clock::time_point> travelAt;
		std::optional<Clock::time_point> notHereSince;        // the leader's stand-in gone from our loaded area in the same place
		std::optional<Clock::time_point> searchSince;         // the first ask for a door, this search (no door by NO_DOOR_GRACE: none)
		bool                             searchFromUs = false;  // the search is for a door of ours to where they are (never seen here)
		Point                            searchAt;            // where we stood at the last ask
		float                            doorBest = 0.0f;     // kDoor: the nearest we have come to the door (DOOR_NO_PROGRESS)
		Clock::time_point                doorProgressAt{};    // when we last came DOOR_PROGRESS nearer
		std::vector<std::uint32_t>       failedDoors;         // doors given up on in failedIn (GiveUpDoor)
		Place                            failedIn;

	public:
		// Where the host's stand-in was last seen in our place: the spot PickDoor measures from.
		[[nodiscard]] const Point& LastSeen() const { return lastSeen; }

		// What Action::kPickDoor looks for: the door the leader took, near where they were last seen; or, never seen here,
		// a load door here that leads exactly where they are, the nearest to us (no fallback to a door near a spot).
		// Never a door given up on here (skip).
		struct DoorSearch
		{
			Point                      from;
			bool                       exactOnly = false;
			std::vector<std::uint32_t> skip;
		};
		[[nodiscard]] DoorSearch Search() const
		{
			return searchFromUs ? DoorSearch{ searchAt, true, failedDoors } : DoorSearch{ lastSeen, false, failedDoors };
		}

		// Play-along's stuck moves gave up (PlayAlongPlan::Unstick): the mod's travel to the leader when this follow may
		// still use it (Action::kTravelToHost, or a pause while the last travel lands); nothing (kNone) otherwise. a_heightApart:
		// the leader's height less ours; past FLOOR_APART either way the travel is one to another floor (TravelKind::kFloor),
		// made while FLOOR_TRAVELS allow, whatever the cap.
		Decision TravelWhenStuck(Clock::time_point a_now, std::string a_why, float a_heightApart = 0.0f)
		{
			if (along && allowTravel && refusedWhy.empty() && std::abs(a_heightApart) > FLOOR_APART && floorTravels < FLOOR_TRAVELS) {
				return Travel(a_now, std::format("{} (the leader {:.0f} {})", a_why, std::abs(a_heightApart), a_heightApart > 0.0f ? "above" : "below"), TravelKind::kFloor);
			}
			if (!CanTravel(a_now)) {
				return {};
			}
			return Travel(a_now, std::move(a_why), TravelKind::kStuck);
		}

		// The travel the last Decision asked for was refused (Party::TeleportTo; a_reason is Party's why, in English): it is
		// taken off every count. A lasting refusal (a_lasting: Survival) means this follow walks only from now on: Party
		// refuses the same way every time, and a try each frame was a let-go, a log line and a HUD notice each frame. Any
		// other (a menu, a scene, the leader in a memory) passes: travelAt is kept, so Travel's TRAVEL_RETRY spaces the next try.
		void TravelRefused(std::string a_reason, bool a_lasting)
		{
			if (!undo) {
				return;
			}
			if (undo->kind == TravelKind::kFloor) {
				--floorTravels;
			} else {
				if (!travelTimes.empty()) {
					travelTimes.pop_back();
				}
				wasted = undo->wasted;
				countedAt = undo->countedAt;
			}
			--travels;
			undo.reset();
			const std::string reason = a_reason.empty() ? std::string{ "refused" } : std::move(a_reason);
			if (a_lasting) {
				refusedWhy = reason;
				pauseWhy = std::format("the mod's travel to player {} was refused ({}): walking only for this follow", player, reason);
				return;
			}
			retryWhy = std::format("the mod's travel to player {} was refused ({}): trying again in {} s", player, reason,
				std::chrono::duration_cast<std::chrono::seconds>(TRAVEL_RETRY).count());
			pauseWhy = retryWhy;
		}
	};
}
