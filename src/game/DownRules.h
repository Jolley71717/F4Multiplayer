#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <deque>
#include <optional>
#include <set>
#include <span>
#include <string_view>
#include <vector>

#include "Protocol.h"

// Downed and revive, kept free of the game so it can be tested: what our own game does as the player is
// knocked down, helped up or left to bleed out (Self), and when we stand next to a downed friend (Helper).
// Downed.cpp tells both what the game shows every frame and does what they answer.
namespace DownRules
{
	using Clock = std::chrono::steady_clock;
	using namespace std::chrono_literals;

	inline constexpr auto  BLEEDOUT_TIME = 45s;
	inline constexpr auto  GET_UP_TIME = 20s;   // after being helped, the game stands the player up by then
	inline constexpr auto  KILL_RETRY = 2s;     // a bleed-out that left the player alive and down kills again then
	inline constexpr auto  HELP_TIME = 2s;      // standing next to a downed friend this long helps them up
	inline constexpr auto  HELP_RETRY = 3s;     // before helping the same friend again
	inline constexpr float HELP_RANGE = 300.0f; // game units (about 4 m): "right here" in the down notice is 5 m
	// A friend's help-up is taken from beside us: within this of our player, in our cell or worldspace, as their stand-in
	// stands here (its position comes a moment late). One from farther, or from a friend in another space, is a modified
	// game using up our revives; the server refuses those too (Server.cpp handleRevive).
	inline constexpr float HELP_UP_REACH = 2048.0f;
	constexpr bool HelpFromBeside(std::optional<float> a_apart) { return a_apart && *a_apart <= HELP_UP_REACH; }
	inline constexpr auto  EVERYBODY_DOWN = 2s;     // down, and nobody left in the session to help, this long with the game running: it ends there
	inline constexpr auto  EVERYBODY_FRAME = 500ms; // of that, what one frame counts for at most (a game that hung saw nobody meanwhile)
	inline constexpr auto  START_WAIT = 10s;        // ... or this long, where the server may yet start the whole group again (common/GroupBook.h)
	inline constexpr auto  MOVE_MAX = 10s;          // of play: the move to the group's new start is waited for this long, then up it is
	inline constexpr auto  MOVE_FRAME = 1s;         // of that, what one frame counts for at most (a loading screen lies between two)
	inline constexpr auto  FIGHT_OVER = 30s;    // out of a fight this long, it is over (revives "per fight")
	inline constexpr auto  PUT_DOWN_RETRY = 500ms;  // stood up by the game while waiting for help: put down again this often
	inline constexpr auto  PUT_DOWN_GIVE_UP = 5s;   // still up after this long of that: up it is
	inline constexpr auto  STAND_RETRY = 1s;        // helped up and still down: the engine's get-up is asked again this often
	inline constexpr auto  KNOCK_WAIT = 3s;         // helped up while knocked over: the get-up waits this long at most for the knock-down's to end
	inline constexpr auto  GET_UP_SETTLE = 2s;      // up this long, not knocked over, out of the menus: the get-up has played out
	inline constexpr auto  CAMERA_FIX_RETRY = 1s;   // a camera loop undone and still seen: undone again this often (fixCamera)
	inline constexpr auto  STRAY_WAIT = 1s;         // up and out of any down or knock-down, the bleed-out camera or layer seen this long: ended (strayBleedOut)
	inline constexpr auto  STRAY_RETRY = 5s;        // and still seen: ended again this often
	inline constexpr auto  TRANSITION_STUCK = 4s;   // the camera's transition state on this long, the game running: ended (endTransition); the game's own take 1 s at most
	inline constexpr auto  TRANSITION_RETRY = 2s;   // and still on: ended again this often
	inline constexpr auto  GAME_DOWN_TIME = 20s;    // the longest the game's own essential down lasts with the game running, by default (fEssentialDeathTime in a fight; 10 s out of one)
	inline constexpr auto  KEPT_DOWN_MARGIN = 5s;   // a script keeps the player essential, and the game's own down of them has lasted the game's time and this long more, the game running: stood up (keptUp)
	inline constexpr auto  KEPT_DOWN_WAIT = GAME_DOWN_TIME + KEPT_DOWN_MARGIN;  // that, with the game's default time

	// The session's rules for being down (the host's, Protocol::SessionRules). The defaults are what every session
	// had before there were rules: 45 s to bleed out, 2 s to help, up with 30 %, no limits.
	struct Rules
	{
		bool            revive = true;
		Clock::duration bleedOut = BLEEDOUT_TIME;
		Clock::duration helpTime = HELP_TIME;
		float           reviveHealth = 0.3f;    // of the maximum
		std::uint32_t   maxRevives = 0;         // per window (or fight); 0 = no limit
		Clock::duration window{};               // 0 = per fight
		Clock::duration cooldown{};             // helped up, a lethal hit within this long kills
		bool            outsideCombat = false;  // a helper in a fight cannot help
		bool            crawl = false;          // down, the player crawls with their movement keys (Crawl)
		bool            saveOnDown = false;     // going down makes an autosave (AutoSaveRules::DownSave)
		bool            groupRestart = false;   // everybody down: the group starts again together (StartAgain)

		static Rules From(const Protocol::SessionRules& a_session)
		{
			const auto session = a_session.Clamped();
			Rules      rules;
			rules.revive = session.revive;
			rules.bleedOut = std::chrono::seconds{ session.bleedOutSeconds };
			rules.helpTime = std::chrono::milliseconds{ session.helpTenths * 100 };
			rules.reviveHealth = session.reviveHealth / 100.0f;
			rules.maxRevives = session.maxRevives;
			rules.window = std::chrono::minutes{ session.reviveWindowMinutes };
			rules.cooldown = std::chrono::seconds{ session.downCooldownSeconds };
			rules.outsideCombat = session.reviveOutsideCombat;
			rules.crawl = session.downedCrawl;
			rules.saveOnDown = session.saveOnDown;
			rules.groupRestart = session.groupRestart;
			return rules;
		}
	};

	// The engine's ACTOR_LIFE_STATE values for an essential character that is down: kEssentialDown and kBleedout.
	inline constexpr std::int32_t LIFE_ESSENTIAL_DOWN = 7;
	inline constexpr std::int32_t LIFE_BLEEDOUT = 8;

	constexpr bool IsDownState(std::int32_t a_lifeState)
	{
		return a_lifeState == LIFE_ESSENTIAL_DOWN || a_lifeState == LIFE_BLEEDOUT;
	}

	// kDying and kDead.
	inline constexpr std::int32_t LIFE_DYING = 1;
	inline constexpr std::int32_t LIFE_DEAD = 2;

	// Dead, or on the way there, from the life state and the game's IsDead. That answers true for a character
	// that is down too (seen live: a player down at -30 health read dead), so a character down is never dead
	// here: counted dead, nobody ever went down.
	constexpr bool Dead(std::int32_t a_lifeState, bool a_isDead)
	{
		return !IsDownState(a_lifeState) && (a_isDead || a_lifeState == LIFE_DYING || a_lifeState == LIFE_DEAD);
	}

	// Whether the HUD's notices are shown (GitHub #1424). The engine shows no part of the HUD while the player is dead, by
	// the same IsDead, so a player down saw none of the notices meant for them. a_engine is its own answer; ours stands in
	// for it only in a down of ours, and asks for the rest of what the engine does: a notice is up (a_wanted) and the HUD's
	// mode has room for notices (a_mode). Dead for real, they stay hidden.
	constexpr bool NoticesShown(bool a_engine, bool a_ours, std::int32_t a_lifeState, bool a_wanted, bool a_mode)
	{
		return a_engine || (a_ours && a_lifeState == LIFE_ESSENTIAL_DOWN && a_wanted && a_mode);
	}

	// Whether the game's own line for a player going down (sBleedingOutMessage, "You can't continue fighting.") is left out:
	// in a down of ours, which has its own notices. Down alone or by a script's hand, it is the only word there is.
	constexpr bool SkipsGameLine(bool a_ours, std::int32_t a_lifeState)
	{
		return a_ours && a_lifeState == LIFE_ESSENTIAL_DOWN;
	}

	// A friend's stand-in that is dead, switched off, or down is broken. It is essential (its reference's own override,
	// Puppets) and kept at full health every update, but one hit bigger than its whole health (a grenade, a shotgun at
	// close range) still puts it down here; with its AI off nothing stood it up again, so it sat on the ground aiming its
	// gun while its friend stood and fought. Down, it is told to get up (StandInDown::KnockedDown) and replaced only if it
	// stays down; dead or switched off, it is replaced by a fresh one. A friend who is down themselves is shown down by
	// StandInDown, which lays the stand-in down itself; that one is not broken (see StandInDown::Laid).
	constexpr bool StandInBroken(std::int32_t a_lifeState, bool a_dead, bool a_disabled)
	{
		return a_dead || a_disabled || IsDownState(a_lifeState);
	}

	// The game's IsEssential condition about our player, whom downed mode marks essential for the session. The game's data
	// asks it two ways. Nearly all of it asks "not essential" before an effect that kills or takes apart (a cryo, laser or
	// plasma critical, a robot's self-destruct), or "essential and bleeding out" for the bleed-out's own idles. "Yes" is
	// right for those: our player goes down, not dead. One magic effect asks "essential" to tell a companion from the player:
	// a Stimpak's hidden "Remove Radiation" (RestoreRadsCompanion, 200 rads a second for 5 s), so in a session every Stimpak
	// took all our player's radiation (GitHub #1073). So only a magic effect's test for "essential" (a_asksFor) is told "no",
	// as without the mod, up or down. a_byUs: downed mode set the flag; a character another mod made essential keeps the
	// game's answer.
	constexpr bool EssentialAnswer(bool a_engine, bool a_asksFor, bool a_byUs)
	{
		return a_engine && !(a_asksFor && a_byUs);
	}

	// Whether a condition's comparison (CONDITION_ITEM_DATA::condition, a_op, and its value) holds for an essential actor
	// (the function's 1) and for no other (its 0): it asks for "essential".
	constexpr bool AsksForEssential(std::uint8_t a_op, float a_value)
	{
		const auto holds = [&](float a_is) {
			switch (a_op) {
			case 0:
				return a_is == a_value;
			case 1:
				return a_is != a_value;
			case 2:
				return a_is > a_value;
			case 3:
				return a_is >= a_value;
			case 4:
				return a_is < a_value;
			case 5:
				return a_is <= a_value;
			default:
				return false;
			}
		};
		return holds(1.0f) && !holds(0.0f);
	}

	// The health friends are told (Party's status), in percent of the maximum; 0 is dead. a_isDead is the game's
	// IsDead, true while the player is on the ground too; a_onGround is Self::IsDown, down or helped and getting
	// up, and then the real health is told (at least 1). Helped and still on the ground, the player was told as
	// no longer down with no health: friends read "Host died", and "is back up" never came. A maximum that is infinite
	// or no number, or a health that is no number, has no share to tell: told as full rather than as all but dead (an
	// infinite maximum made every share 0, told as 1%).
	inline std::uint8_t StatusHealth(bool a_isDead, bool a_onGround, float a_current, float a_maximum)
	{
		if ((a_isDead && !a_onGround) || a_maximum <= 0.0f) {
			return 0;
		}
		const auto fraction = Protocol::HealthFraction(a_current, a_maximum);
		return fraction ? static_cast<std::uint8_t>(std::clamp(std::lround(*fraction * 100.0f), 1L, 100L)) : std::uint8_t{ 100 };
	}

	// A reference's own essential setting over its base form's (the engine's ExtraEssentialProtected, which a script's
	// Actor.SetEssential sets): none, essential, or not essential. The engine works the character's essential flag out
	// again from it every frame and on every kill, and only without one from the base form's flag, the flag downed mode sets
	// on our player (Downed.cpp). So a "not essential" on our player's reference kills them on a lethal hit whatever downed
	// mode does, and it is kept in every save made since.
	enum class EssentialOverride : std::uint8_t
	{
		kNone = 0,
		kEssential = 1,
		kNotEssential = 2,
	};

	// A mark on the player's own base form that downed mode did not set: another co-op mod's, left in the save, or the
	// console's. The engine takes the form's flag for the character's where the reference has no setting of its own
	// (Actor::CalculateEssentialProtected, 1.11.240 +C5B2B0, ID 2229621). A quest's alias never writes there: the engine asks
	// the aliases apart from it (+28F5F0, ID 2190570), and downed mode works beside one. Left alone, a mark here kept downed
	// mode's own flag off: a lethal hit was a down with no word, no help and no end.
	struct BaseMarks
	{
		bool essential = false;
		bool protectedFlag = false;
		bool essentialOurs = false;  // downed mode turned the essential flag on

		[[nodiscard]] constexpr bool Others() const { return (essential && !essentialOurs) || protectedFlag; }
	};
	// With friends here it is taken off, and ours stands in for it until they are gone. Alone everything stays as it is, and
	// so it does while a script keeps the player essential on their own reference (Self::keptEssential).
	constexpr bool TakesMark(bool a_enabled, bool a_keptEssential, const BaseMarks& a_marks)
	{
		return a_enabled && !a_keptEssential && a_marks.Others();
	}
	// Our flag stood on the bit a mark we hold was on, and the bit is off: somebody turned it off meanwhile (the console, that
	// mod itself). The mark is no more, and is not given back.
	constexpr bool Cured(const BaseMarks& a_marks) { return a_marks.essentialOurs && !a_marks.essential; }
	// The engine's own recovery from a down turned off by somebody else (Actor.SetNoBleedoutRecovery): no get-up would come.
	constexpr bool TakesNoRecovery(bool a_enabled, bool a_keptEssential, bool a_noRecovery, bool a_ours)
	{
		return a_enabled && !a_keptEssential && a_noRecovery && !a_ours;
	}

	// The marks taken off, until they are given back: for a save, before a load, and once the friends are gone.
	struct MarksHeld
	{
		bool          essential = false;
		bool          protectedFlag = false;
		bool          noRecovery = false;  // the recovery turned off (TakesNoRecovery): a script may have meant it, so alone it is off again
		std::uint32_t taken = 0;

		[[nodiscard]] constexpr bool Any() const { return essential || protectedFlag || noRecovery; }

		// Whether to turn the recovery on now.
		constexpr bool TakeNoRecovery(bool a_enabled, bool a_keptEssential, bool a_noRecovery, bool a_ours)
		{
			const bool takes = TakesNoRecovery(a_enabled, a_keptEssential, a_noRecovery, a_ours);
			noRecovery = noRecovery || takes;
			return takes;
		}

		// Before our own flag is asked for. What to turn off now.
		struct Off
		{
			bool essential = false;
			bool protectedFlag = false;
			bool noRecovery = false;
		};
		constexpr Off Take(bool a_enabled, bool a_keptEssential, const BaseMarks& a_marks)
		{
			Drop(a_marks);
			if (!TakesMark(a_enabled, a_keptEssential, a_marks)) {
				return {};
			}
			const Off off{ a_marks.essential && !a_marks.essentialOurs, a_marks.protectedFlag };
			essential = essential || off.essential;
			protectedFlag = protectedFlag || off.protectedFlag;
			++taken;
			return off;
		}
		// Cured meanwhile: not ours to give back.
		constexpr void Drop(const BaseMarks& a_marks) { essential = essential && !Cured(a_marks); }
		// What to turn on again. Held no more.
		constexpr Off GiveBack()
		{
			const Off on{ essential, protectedFlag, noRecovery };
			essential = protectedFlag = noRecovery = false;
			return on;
		}
	};

	// A "not essential" a script left on our player, taken away while downed mode wants them essential (back to none: the
	// base form decides again, which outside a session is not essential, as the game had it before the script's pair of
	// calls). DiMA's memories (Far Harbor, MQ04Script.EnterVR) set the player essential going in and not essential coming
	// out, by whichever way out, and leave that: after them every lethal hit killed outright, in the session and after any
	// load of a save made since (a player report; rig 2026-11-19). Only once it has stood WAIT on end, so a script that makes
	// the player not essential in order to kill them (Actor.KillEssential's SetEssential(false), then Kill) still does; and
	// never an override that makes the player essential (inside the memory), nor while downed mode doesn't want them
	// essential (outside a session, out of revives, bleeding out to a kill).
	struct NotEssentialLeft
	{
		static constexpr auto WAIT = 3s;

		std::optional<Clock::time_point> since;  // the override first seen "not essential", this time
		std::uint32_t                    cleared = 0;

		// Each frame: whether downed mode wants the player essential now, and the reference's override. True: take it away.
		bool Frame(bool a_wanted, EssentialOverride a_override, Clock::time_point a_now)
		{
			if (!a_wanted || a_override != EssentialOverride::kNotEssential) {
				since.reset();
				return false;
			}
			if (!since) {
				since = a_now;
				return false;
			}
			if (a_now - *since < WAIT) {
				return false;
			}
			since.reset();
			++cleared;
			return true;
		}
	};

	// What a friend's new status tells us about them, against the one before.
	enum class FriendNews
	{
		kNone,
		kDown,    // "... is down!"
		kDied,    // "... died"
		kBackUp,  // "... is back up"
	};

	constexpr FriendNews ReadFriendStatus(bool a_wasDowned, std::uint8_t a_wasHealth, bool a_downed, std::uint8_t a_health)
	{
		const bool wasDead = a_wasHealth == 0 && !a_wasDowned;
		if (a_downed && !a_wasDowned) {
			return FriendNews::kDown;
		}
		if (a_health == 0 && !a_downed && !wasDead) {
			return FriendNews::kDied;
		}
		if (a_wasDowned && !a_downed && a_health > 0) {
			return FriendNews::kBackUp;
		}
		return FriendNews::kNone;
	}

	// The player camera as far as a down goes, by its states' numbers (RE::CameraStates): the state it is in, where its
	// transition state goes (-1: nowhere), and the states it is to go back to (its return stack, the top last). The engine's
	// start of a bleed-out (1.11.240: +1028580) pushes the current state there and switches to the bleed-out camera (in a
	// tween it pushes the bleed-out camera instead); its end (+1028600) sets the transition from the bleed-out camera to the
	// state it pops (the first person when there is none), and the transition, when its time is up, switches to that state.
	struct Camera
	{
		static constexpr int FIRST_PERSON = 0;
		static constexpr int VATS = 2;  // VATS, and the camera the player's death plays in
		static constexpr int TRANSITION = 5;
		static constexpr int TWEEN = 6;
		static constexpr int THIRD_PERSON = 8;
		static constexpr int BLEEDOUT = 11;

		int              current = THIRD_PERSON;
		int              transitionTo = -1;
		std::vector<int> returns;

		// A state a transition may end in: neither the transition itself nor the bleed-out camera.
		static constexpr bool View(int a_state) { return a_state >= 0 && a_state != TRANSITION && a_state != BLEEDOUT; }

		// Where a transition left on too long is sent (Self's endTransition): where it goes when that is a view; down (the life
		// state's), the bleed-out camera; otherwise a_lastView.
		[[nodiscard]] int StuckEnd(bool a_down, int a_lastView) const
		{
			return View(transitionTo) ? transitionTo : a_down ? BLEEDOUT : a_lastView;
		}

		// What the engine's push of the current state onto the return stack (1.11.240: +102BCC0, which every start of a
		// camera state over the current one calls: the bleed-out camera's, VATS's and the others, Downed.cpp's PUSH_SITES)
		// keeps for a_current, the state pushed, with the transition state going to a_transitionTo. The engine pushes the
		// transition state itself when the camera is in one, and an end that goes back by a transition to what it pops (the
		// bleed-out camera's) then makes a transition to itself, which never ends: the loop below. Downed.cpp's hook on the
		// push keeps where the transition goes instead, when that is the first or the third person: the start's switch to
		// its own state is about to cut the transition short anyway (TESCamera's SetState ends it), and the way back then
		// goes to the view it was heading for. Only those two: a transition going anywhere else is pushed as the engine
		// would (the net undoes a loop it makes). The animated camera's start (+1028720) points the transition at the
		// animated camera before it pushes, so keeping the target there would put the animated camera itself on the stack,
		// which nothing looks for, and the way back could go into it and stay; VATS, the furniture, the dialogue, the iron
		// sights or the tween as a way back are no better. Anything else pushed is unchanged.
		[[nodiscard]] static constexpr int Pushed(int a_current, int a_transitionTo)
		{
			return a_current == TRANSITION && (a_transitionTo == FIRST_PERSON || a_transitionTo == THIRD_PERSON) ? a_transitionTo : a_current;
		}

		// The way back loops on the transition: a start made while a transition ran pushed the transition state itself, and
		// the end after it makes a transition to itself, which never ends (DownRules::Self's fixCamera; with Downed.cpp's
		// hook on the push, see Pushed, only a push the hook could not make right).
		[[nodiscard]] bool Loops() const
		{
			return (current == TRANSITION && transitionTo == TRANSITION) || std::ranges::find(returns, TRANSITION) != returns.end();
		}

		// That loop undone: the transition on the return stack is where it was going when that is the first or the third
		// person (the view the last down left), otherwise a_lastView (the animated camera's start points the transition at
		// itself, which is no way back: see Pushed); a current transition to itself goes to a_lastView, as its time runs out.
		// One to the bleed-out camera is no loop: a down begun in a tween goes there, and its end is FinishDown's.
		[[nodiscard]] Camera Unlooped(int a_lastView) const
		{
			Camera     fixed = *this;
			const int  view = transitionTo == FIRST_PERSON || transitionTo == THIRD_PERSON ? transitionTo : a_lastView;
			std::ranges::replace(fixed.returns, TRANSITION, view);
			if (current == TRANSITION && transitionTo == TRANSITION) {
				fixed.transitionTo = a_lastView;
			}
			return fixed;
		}
	};

	// A friend in the session, as their game last told of them (RemotePlayers).
	struct FriendSeen
	{
		bool         downed = false;   // on the ground, waiting for help
		std::uint8_t health = 100;     // 0: dead
		bool         loading = false;  // their game loads
		bool         told = true;      // that health is theirs of now; not before their first, nor from a load's start until the first after it
	};

	// Whether they could still help somebody up, wherever they are. One who loads, or hasn't told their health since, counts as
	// able to: nobody's down is ended on a guess.
	constexpr bool CanStillHelp(const FriendSeen& a_friend)
	{
		return a_friend.loading || !a_friend.told || (!a_friend.downed && a_friend.health > 0);
	}

	// Friends are in the session, and every one of them is down or dead.
	constexpr bool NobodyLeft(std::span<const FriendSeen> a_friends)
	{
		return !a_friends.empty() && std::ranges::none_of(a_friends, CanStillHelp);
	}

	// What the game shows of our player this frame.
	struct Facts
	{
		bool enabled = false;    // in a session with friends, revive on, in the world
		bool essential = false;  // our essential flag is on the player's character
		bool down = false;       // the game has them down (IsDownState)
		bool dead = false;       // dead or dying
		bool paused = false;     // a menu has the game stopped (the pause menu, the Pip-Boy)
		bool inCombat = false;   // the player is in a fight (revives per fight)
		bool console = false;    // the console is open, or was a moment ago (Downed.cpp): a stand-up then is the player's command
		bool knockedOver = false;  // the knock state is not normal: a ragdoll, or the get-up after it
		bool sneaking = false;     // the game has the player sneaking (Actor::IsSneaking)
		bool bleedOutCamera = false;  // the player camera is in its bleed-out state, or has it to go back to (Downed.cpp BleedOutCamera)
		bool bleedOutLayer = false;   // the input layer the engine's start of a down puts on the player is in use (Downed.cpp BleedOutLayer)
		bool cameraLoop = false;      // the player camera goes back to its own transition, or that transition goes to itself (Downed.cpp CameraLoop); read always
		bool inTransition = false;    // the player camera is in its transition state (kPCTransition)
		bool keptEssential = false;   // a script keeps the player essential on their own reference (Actor.SetEssential(true): DiMA's memories), whatever downed mode does (Self)
		bool nobodyLeft = false;      // every friend in the session is down or dead (NobodyLeft)
		bool startMayCome = false;    // we are in touch with the server, our word on where we would start again sent or still to come: not once our starts are used up (SafeSpot::Starts)
		bool landed = true;           // no move of our player is on its way (StartAgain)
		Clock::duration gameDownTime = GAME_DOWN_TIME;  // the longest the game's own essential down lasts with the game running (its settings; Self)
	};

	// What to do about it this frame.
	struct Step
	{
		std::optional<bool> essential;  // set our essential flag on or off
		std::optional<bool> stayDown;   // keep the game from standing them up by itself
		bool                kill = false;
		bool                wentDown = false;    // knocked down, and waiting for help
		bool                tellHelp = false;    // say "You're down!", and what comes if nobody helps
		bool                tellEverybody = false;  // say "Everybody is down."
		bool                everybodyDown = false;  // with kill: ended before its time, nobody being left to help
		bool                trimHealth = false;  // up after being helped: the game gave full health, cut it back
		int                 secondsLeft = -1;    // a reminder of the time left to be helped up
		bool                lastRevive = false;    // (AfterRevive) helped up for the last time this window or fight
		bool                revivesBack = false;   // the window or the fight is over: a lethal hit knocks down again
		int                 cooldownSeconds = -1;  // (AfterRevive) for this long a lethal hit kills
		bool                stoodUp = false;       // the game stood the player up while they wait for help (once per time)
		bool                putDown = false;       // put them down again (the engine's own essential down)
		bool                backDown = false;      // down again after that
		bool                stayedUp = false;      // the game kept them up through PUT_DOWN_GIVE_UP of that: up it is
		bool                upByCommand = false;   // stood up while the console was open (player.resurrect and the like): up it is
		bool                standUp = false;       // helped up: stand them up now, the engine's own end of the down (Downed.cpp StandUp)
		bool                gotUp = false;         // up again after a down, however it ended: what the down left on is taken off
		bool                unsneak = false;       // up again, and still in the sneak they went down in: they stand (as they got up, and once more if that did not take)
		bool                sneakKept = false;     // up again sneaking, though they went down standing: the sneak key pressed while down, theirs
		bool                graphSneakStop = false;  // up again standing, though they went down sneaking: the graph told its sneak stop (as they got up, and settled)
		bool                settled = false;       // GET_UP_SETTLE after getting up: the get-up has played out
		bool                finishDown = false;    // up again, and the down's bleed-out camera or input layer still on: the engine's end of those (Downed.cpp FinishDown)
		bool                fixCamera = false;     // the camera's way back loops on its transition, whenever seen: pointed at the view (Downed.cpp FixCamera)
		bool                strayBleedOut = false;  // with finishDown: up, settled, out of any down or knock-down, and the bleed-out camera or layer still on
		bool                endTransition = false;  // the camera's transition state on for TRANSITION_STUCK: switched to where it goes, or a view (Downed.cpp EndTransition)
		bool                keptUp = false;  // a script keeps the player essential: down, they are stood up (the engine's own end, as standUp), never left to bleed out (Self)
	};

	// The player's own down state. Up; down and waiting for help; helped and getting up; or bled out (essential
	// off and killed, waiting to be dead). A bled-out player is not made essential again while still alive: the
	// kill had not taken by the next frame, essential went back on, and the player was "down!" again instead of
	// dead, every 45 s for as long as they waited.
	//
	// The session's rules can limit it: out of revives for the window (or the fight), or within the cooldown after
	// being helped up, the player is not made essential, and a lethal hit kills as it would alone.
	//
	// Helped up (or a save loaded with them down), the player is stood up the engine's own way at once (standUp), not left
	// to its recovery a few seconds on, when other paths of the game could stand them up first and leave part of the down
	// on: once a knock-down's ragdoll and its get-up are over (KNOCK_WAIT at most), never in a stopped game, and again every
	// STAND_RETRY while it has not taken. However a down ends with the player up (helped, stood up by the game, a bleed-out
	// the kill did not take, a load), what the down left on is taken off (gotUp). The down's start and end leave the sneak
	// stance alone, so a player downed sneaking got up crouched and stayed so until they pressed the key again: one who went
	// down sneaking (as last seen up; a save loaded down counts so) and is sneaking as they get up is stood (unsneak), and
	// once more when the get-up has played out (settled, GET_UP_SETTLE on) only if that did not take, the stance never
	// having left sneak since. A sneak the player chose is theirs: one they went down standing and are sneaking as they get
	// up pressed the key while down (sneakKept), and a change of the stance after they are up is their key too.
	//
	// One who went down sneaking and is standing as they get up was stood by the game, and the game's ways of doing it set
	// the stance alone (Actor::SetSneaking: the stance and iIsInSneak, no graph event): the behaviour graph stayed in its
	// sneak. The sneak key reads the stance, asks a graph already in sneak to start one, is refused, and does nothing until
	// a load builds the graph again. The graph is told its own sneak stop (graphSneakStop) as they get up, and once more
	// when the get-up has played out (a graph still in the get-up may not take it then), unless the stance changed since.
	//
	// The engine's start of a down puts the player camera in its bleed-out state and an input layer on the player; only
	// the life state's own end of the down takes them off again. A player stood up some other way kept both: downed while
	// knocked over by a grenade and helped up, the camera stayed on the ground and the Pip-Boy would not open until a load
	// (a player's report, 2026-11-03). Up again with either still on, the rest of the down is ended the engine's way
	// (finishDown): not while knocked over (a knock-down's ragdoll has the bleed-out camera too, and its own end takes it
	// off) nor in a stopped game; once as soon as it can be, and once more when the get-up has played out if that did not
	// take.
	//
	// The camera's end of a down goes back to the view the start left (the top of the camera's return stack) by its
	// transition state, and its start, made while another camera transition runs, leaves that transition state as the
	// view to go back to. A player downed again within a moment of a help-up (the camera still on its way back from the
	// first down) was stood up the second time into a transition to itself, which never ends: the camera stayed by the
	// ground and the Pip-Boy shut until a load (a player's report, 2026-11-04: a rocket engine's fire, twice). The loop is
	// undone as soon as it is seen (fixCamera), and again every CAMERA_FIX_RETRY while it is still seen.
	//
	// That loop was looked for only on the ground and until the get-up had played out, and it can come later: a knock-down's
	// ragdoll starts the same bleed-out camera, so one begun in the half second a help-up's transition runs pushes that
	// transition too, and its end, when the player has got up from the ragdoll (the knock state normal again, the frame the
	// get-up counts as played out, or seconds after), makes the transition to itself; the same report again on 0.13.0, after
	// repeated downs in the fire. A transition to itself, or one waiting on the return stack, is never the game's own: it is
	// looked for every frame, in and out of a session. And up, settled, out of any down and any knock-down, a bleed-out camera
	// or the down's input layer seen for STRAY_WAIT is a down's left behind: ended the engine's way (finishDown, strayBleedOut),
	// and again every STRAY_RETRY while it is still seen. Last, whatever the cause: the camera's transition state on for
	// TRANSITION_STUCK while the game runs (the game's own last half a second or one at most, and a loop restarts it for good)
	// is ended there (endTransition), again every TRANSITION_RETRY while it is still on.
	//
	// The loop itself is the engine's: every start of a camera state over the current one pushes the current state on the
	// return stack, the transition state included (only the tween is special-cased), so any start in the half second of a
	// help-up's way back (downed again at once, a knock-down's ragdoll) or of a bleed-out's (the death camera, which is
	// VATS's, as the kill ends the down) pushed the transition. Downed.cpp hooks that push and keeps where the transition goes
	// instead (Camera::Pushed): the soak's downs at once on each help-up and every death made one before (0.16.0's soak: 9
	// fixes on the downs, one per death). fixCamera, finishDown and endTransition stay as the net under it, for a push the
	// hook is not on (another plugin's patch at one of its calls) and whatever else may leave a loop.
	//
	// With every friend in the session down or dead too (nobodyLeft), nobody can come: after EVERYBODY_DOWN of that without a
	// break the down ends as if its time had run out, instead of everybody lying there for the rest of it. The wait keeps a
	// help-up that is on its way from being cut off (the helper went down as it was done). It counts only while no menu stops
	// the game, and starts over when any friend can help again (up, loading, or new).
	//
	// The last one down is told "Everybody is down." as they go down, and nothing of help: those two lines were wrong by then,
	// and kept it waiting on the HUD until the save loaded. Should somebody be able to help after all while they still lie
	// there, the two are said then (tellHelp). Whoever was told of help is told that everybody is down as the down ends for it.
	//
	// Where the host has it (groupRestart), the server starts the whole group again then (common/GroupBook.h, StartAgain):
	// our player is moved to a safe spot while still down (kMoving), and gets up there as from a help-up, no revive counted.
	// While that start may come (startMayCome) the wait is START_WAIT instead. It ends all the same: with no word from the
	// server the down ends as ever, by then or by its own time if that is sooner, and at once (EVERYBODY_DOWN gone by) when a
	// start can come no more. A start is taken only by the very down it was offered for (its number, downs), never by one who
	// is up, helped, bled out or giving up. A move that doesn't come within MOVE_MAX leaves nobody lying: up they get.
	//
	// A script can keep the player essential on their own reference (Actor.SetEssential(true), the engine's
	// ExtraEssentialProtected), which outweighs the base form's flag downed mode sets: DiMA's memories (Far Harbor,
	// MQ04Script.EnterVR) do it for as long as the player is in one. The game then never lets the player die, so a
	// bleed-out's kill can never take: downed after a lethal hit inside a memory (where no friend can come), the player bled
	// out, the kill was refused every KILL_RETRY, and they lay there until a load (rig, 2026-11-19). While a script keeps
	// them essential (keptEssential) downed mode stays out of the way, as the unmodded game has it: our flag off, a lethal
	// hit's down the game's own (no "You're down!", no friend told, no bleed-out), and the game stands them up. Should the
	// game's own down outlast the game's own time for it (gameDownTime) by KEPT_DOWN_MARGIN, or a down of ours meet it (one
	// begun before the script's essential, or bled out since), they are stood up the engine's way (keptUp, then as from a
	// help-up without counting a revive), never killed.
	//
	// That wait counts only while no menu stops the game, as the game's own clock for the down does. The memory asks "Do
	// you want to exit the simulation?" the moment the player is down, and its box stops the game: the game's clock (10 s
	// out of a fight) runs only once No is answered, and the game stands the player up with full health then, ~10 s after
	// the No (unmodded, rig 2026-11-20). A wait of 20 s of real time from the down (0.20.2's) ran on while the box was up:
	// with the box up 10 s it stood the player up before the game did (with 30 % health), and a Yes answered in that same
	// second found them standing, so the memory's way out (a death, as unmodded) left them alive inside it and no longer
	// essential. Counting only the game's running time, the wait cannot end while the box is up, nor before the game's own
	// stand-up, nor within the few seconds the memory's Yes takes to end it.
	class Self
	{
	public:
		enum class Phase
		{
			kUp,
			kDown,
			kMoving,  // the whole group starts again: on the way there, still down
			kGettingUp,
			kBledOut,
		};

		// The session's rules, and a new count. Rules that come while the player is on the ground wait until they are
		// up: a down finishes under the rules it began with (a shorter bleed-out would kill at once, revive off too).
		void SetRules(const Rules& a_rules)
		{
			Take(a_rules);
			countedFor = 0;
			helpedUpAt.clear();
			fightRevives = 0;
			upAt.reset();
			outOfRevives = false;
		}

		// The session's rules as a welcome brings them (a_session: the server's session ID; 0, out of a session). The revive
		// count, its window and the cooldown are the session's: they start over in another session, and carry on through a
		// welcome back into the same one (a dropped link, a quit to the menu and a join again), so a rejoin gives no revive
		// the host's limit doesn't. Out of a session they are kept for a return.
		void SetRules(const Rules& a_rules, std::uint64_t a_session)
		{
			if (a_session == 0 || a_session == countedFor) {
				Take(a_rules);
				return;
			}
			SetRules(a_rules);
			countedFor = a_session;
		}

		// The rules in force now (not ones waiting for the player to be up).
		[[nodiscard]] const Rules& GetRules() const { return rules; }
		[[nodiscard]] bool RulesWaiting() const { return pending.has_value(); }

		Step Frame(const Facts& a_facts, Clock::time_point a_now)
		{
			Step        step;
			const Phase before = phase;
			if (pending && !IsDown()) {
				rules = *pending;
				pending.reset();
			}
			// A fight goes on while the player is on the ground: enemies may well leave a downed player alone.
			if (a_facts.inCombat || IsDown()) {
				lastFight = a_now;
			}
			if (rules.window.count() == 0 && fightRevives > 0 && a_now - lastFight >= FIGHT_OVER) {
				fightRevives = 0;
			}
			while (rules.window.count() > 0 && !helpedUpAt.empty() && a_now - helpedUpAt.front() >= rules.window) {
				helpedUpAt.pop_front();
			}
			const bool out = RevivesLeft(a_now) == 0;
			step.revivesBack = outOfRevives && !out && a_facts.enabled;
			outOfRevives = out;
			const bool mayGoDown = a_facts.enabled && !out && !InCooldown(a_now) && !a_facts.keptEssential;
			// The game's own down of a player a script keeps essential, in a session with downed on (see the class): theirs,
			// but never for good. Outside one, the game's alone.
			if (phase != Phase::kUp || !a_facts.enabled || !a_facts.keptEssential || !a_facts.down || a_facts.dead) {
				keptDownFor.reset();
			}
			switch (phase) {
			case Phase::kUp:
				// Not while dying: making a dying character essential again could stop the death.
				if (!a_facts.dead || !mayGoDown) {
					step.essential = mayGoDown;
				}
				if (a_facts.keptEssential) {
					// A lethal hit's down is the game's own (our flag is off); ours only once it has outlasted the game's own
					// time for it, counted while the game runs (keptDownFor; see the class).
					if (keptDownFor) {
						if (!a_facts.paused) {
							*keptDownFor += a_now - (std::max)(lastFrame, keptDownAt);
						}
						if (*keptDownFor >= a_facts.gameDownTime + KEPT_DOWN_MARGIN) {
							KeptUp(step, a_now);
						}
					} else if (a_facts.enabled && a_facts.down && !a_facts.dead) {
						keptDownFor = Clock::duration{};
						keptDownAt = a_now;
					}
				} else if (a_facts.essential && a_facts.down && !a_facts.dead) {
					phase = Phase::kDown;
					giveUp = false;
					nobodyLeftFor.reset();
					downSince = a_now;
					// A reminder needs time before it: no "30 seconds left" when there were only 30 to start with.
					reminders = rules.bleedOut <= 15s ? 2 : rules.bleedOut <= 35s ? 1 : 0;
					++downs;
					// The game would stand the player up again by itself after a while.
					step.stayDown = true;
					step.wentDown = true;
					toldEverybody = a_facts.nobodyLeft;
					step.tellEverybody = toldEverybody;
					step.tellHelp = !toldEverybody;
				}
				break;
			case Phase::kDown:
				if (!a_facts.nobodyLeft) {
					nobodyLeftFor.reset();
				} else if (!nobodyLeftFor) {
					nobodyLeftFor = Clock::duration{};
				} else if (a_facts.down && !a_facts.paused) {
					*nobodyLeftFor += (std::min)(a_now - lastFrame, Clock::duration{ EVERYBODY_FRAME });
				}
				if (!a_facts.down) {
					StoodUp(a_facts, step, a_now);
					break;
				}
				if (standingSince) {
					step.backDown = true;  // the put-down took
					standingSince.reset();
					lastPutDown.reset();
				}
				// A script keeps them essential now: no bleed-out could kill them (see the class).
				if (a_facts.keptEssential) {
					KeptUp(step, a_now);
					break;
				}
				// A down ends by its own clock, a give-up, help, or everybody being down; never by the friend count: a
				// dropped connection or a friend who crashed and comes back within the bleed-out can still help.
				if (giveUp || a_now - downSince >= rules.bleedOut) {
					// Bleeding out counts real time, paused or not: friends' games go on while ours is stopped.
					BleedOut(step, a_now);
				} else if (nobodyLeftFor && *nobodyLeftFor >= (rules.groupRestart && a_facts.startMayCome ? Clock::duration{ START_WAIT } : Clock::duration{ EVERYBODY_DOWN })) {
					step.everybodyDown = true;
					step.tellEverybody = !toldEverybody;
					++everybodyDowns;
					BleedOut(step, a_now);
				} else {
					// A save clears both flags (Downed::OnBeforeSave); still down, so set them again.
					step.essential = true;
					step.stayDown = true;
					if (toldEverybody && !a_facts.nobodyLeft) {
						toldEverybody = false;  // somebody can help after all
						step.tellHelp = true;
					}
					const auto left = std::chrono::duration_cast<std::chrono::seconds>(rules.bleedOut - (a_now - downSince)).count();
					if ((reminders == 0 && left <= 30) || (reminders == 1 && left <= 10)) {
						++reminders;
						step.secondsLeft = static_cast<int>(left);
					}
				}
				break;
			case Phase::kMoving:
				if (a_facts.dead) {
					phase = Phase::kBledOut;  // a script's kill: their own load follows, as after any death
					step.stayDown = false;
					step.essential = false;
					killedAt = a_now;
				} else if (!a_facts.down) {
					phase = Phase::kUp;
					step.stayDown = false;
					step.trimHealth = true;
					upAt = a_now;
				} else {
					step.essential = true;
					step.stayDown = true;
					if (!a_facts.paused) {
						movingFor += (std::min)(a_now - lastFrame, Clock::duration{ MOVE_FRAME });
					}
					if (a_facts.landed || movingFor >= MOVE_MAX) {
						movesLost += a_facts.landed ? 0u : 1u;
						BeginGettingUp(a_now);
					}
				}
				break;
			case Phase::kGettingUp:
				// A stopped game stands nobody up, so time in a menu does not count toward GET_UP_TIME: a player
				// who opened the pause menu right after being helped was killed there 20 s later.
				if (a_facts.paused) {
					pausedGettingUp += a_now - (std::max)(lastFrame, revivedAt);
				}
				if (!a_facts.down) {
					phase = Phase::kUp;
					step.stayDown = false;
					step.trimHealth = true;
					upAt = a_now;
				} else if (a_now - revivedAt - pausedGettingUp >= GET_UP_TIME && !a_facts.keptEssential) {
					// Helped up, and neither our stand-up nor the game's own took. They die (not one a script keeps
					// essential: no kill could take, and the stand-up is asked for again instead).
					BleedOut(step, a_now);
				} else {
					// Essential until they stand, even across a save.
					step.essential = true;
					// The knock-down's get-up first (the bleed-out's played into a ragdoll does not take), then ours.
					const bool knockWait = a_facts.knockedOver && a_now - revivedAt - pausedGettingUp < KNOCK_WAIT;
					if (!a_facts.paused && !knockWait && (!standAskedAt || a_now - *standAskedAt >= STAND_RETRY)) {
						step.standUp = true;
						standAskedAt = a_now;
						++standUpAsks;
						++standUpAsksNow;
					}
				}
				break;
			case Phase::kBledOut:
				step.essential = false;
				if (a_facts.dead) {
					break;  // a load or a resurrection starts over (Loaded, or up below)
				}
				if (!a_facts.down) {
					phase = Phase::kUp;  // the kill did not take and the game stood them up: as before the down
				} else if (a_facts.keptEssential) {
					KeptUp(step, a_now);  // the kill can never take (see the class)
				} else if (a_now - killedAt >= KILL_RETRY) {
					step.kill = true;
					killedAt = a_now;
					++killRetries;
				}
				break;
			}
			GettingUp(before, a_facts, step, a_now);
			// Whatever the phase: a loop seen on the frame the get-up counts as played out was left for good (see the class).
			if (a_facts.cameraLoop && (!cameraFixedAt || a_now - *cameraFixedAt >= CAMERA_FIX_RETRY)) {
				step.fixCamera = true;
				cameraFixedAt = a_now;
				++cameraFixes;
			}
			Stray(a_facts, step, a_now);
			StuckTransition(a_facts, step, a_now);
			lastFrame = a_now;
			return step;
		}

		// A friend helped us up: true when that stands us up (only once per down; a second helper, or the
		// same one again, changes nothing).
		bool Revive(Clock::time_point a_now)
		{
			if (phase != Phase::kDown) {
				return false;
			}
			BeginGettingUp(a_now);
			++revives;
			helpedUpAt.push_back(a_now);
			++fightRevives;
			return true;
		}

		// The server's word that the whole group starts again (see the class). a_number: the down it is for, by our own count
		// (downs). a_moved: a move of our player was asked for just now (Facts::landed says when it is done); else they get
		// up where they lie. False: not for us any more, and nothing is changed.
		bool StartAgain(std::uint32_t a_number, bool a_moved, Clock::time_point a_now)
		{
			if (!MayStartAgain(a_number)) {
				return false;
			}
			++startsAgain;
			if (a_moved) {
				standingSince.reset();
				lastPutDown.reset();
				phase = Phase::kMoving;
				movingFor = {};
			} else {
				BeginGettingUp(a_now);
			}
			return true;
		}
		// Asked before the player is moved.
		[[nodiscard]] bool MayStartAgain(std::uint32_t a_number) const { return phase == Phase::kDown && !giveUp && a_number == downs; }

		// After a Revive that stood us up: what the player is told of the rules (the last revive, the cooldown).
		[[nodiscard]] Step AfterRevive(Clock::time_point a_now) const
		{
			Step step;
			step.lastRevive = RevivesLeft(a_now) == 0;
			if (rules.cooldown.count() > 0) {
				step.cooldownSeconds = static_cast<int>(std::chrono::duration_cast<std::chrono::seconds>(rules.cooldown).count());
			}
			return step;
		}

		// How many more times the player can be helped up now; -1 = no limit.
		[[nodiscard]] int RevivesLeft(Clock::time_point a_now) const
		{
			if (rules.maxRevives == 0) {
				return -1;
			}
			auto used = fightRevives;
			if (rules.window.count() > 0) {
				used = static_cast<std::uint32_t>(std::ranges::count_if(helpedUpAt, [&](Clock::time_point a_at) { return a_now - a_at < rules.window; }));
			}
			return used >= rules.maxRevives ? 0 : static_cast<int>(rules.maxRevives - used);
		}

		// Stood up after a help-up a moment ago: a lethal hit kills.
		[[nodiscard]] bool InCooldown(Clock::time_point a_now) const
		{
			return rules.cooldown.count() > 0 && upAt && a_now - *upAt < rules.cooldown;
		}

		// Whether going down at a_now asks for the autosave (the host's bSaveOnDown): not for a player out of revives or
		// in the cooldown, whose deaths the rules mean to be real. Loaded from, such a save stands the player up on the
		// spot as if helped, which would make the bleed-out a free respawn the revive limits were made to prevent.
		[[nodiscard]] bool AsksForDownSave(Clock::time_point a_now) const
		{
			return rules.saveOnDown && RevivesLeft(a_now) != 0 && !InCooldown(a_now);
		}

		void GiveUp() { giveUp = phase == Phase::kDown; }

		// A save was loaded: whatever state we were in belongs to the old game. True when the player is down in
		// it (a save made while down): they are stood up as if helped.
		bool Loaded(bool a_down, Clock::time_point a_now)
		{
			phase = Phase::kUp;
			giveUp = false;
			standingSince.reset();
			lastPutDown.reset();
			standAskedAt.reset();
			upSince.reset();  // a get-up of the old game's is nothing to this one
			straySince.reset();
			transitionSince.reset();
			if (!a_down) {
				return false;
			}
			phase = Phase::kGettingUp;
			revivedAt = a_now;
			pausedGettingUp = {};
			standUpAsksNow = 0;
			downSneaking = true;  // the down began in the saved game: a sneak it has is from before it
			return true;
		}

		[[nodiscard]] Phase Now() const { return phase; }
		// On the ground: down, taken to the group's new start, or helped and getting up (friends are told the real health, DownRules::StatusHealth).
		[[nodiscard]] bool IsDown() const { return phase == Phase::kDown || phase == Phase::kMoving || phase == Phase::kGettingUp; }
		// No save may be made (AutoSaveRules::SaveGate): on the ground, or bled out and not yet loaded or stood up. A save
		// of any of these would load with the player down, and stand them up as if helped. Up (the cooldown too), saves
		// as ever.
		[[nodiscard]] bool HoldsSaves() const { return phase != Phase::kUp; }
		// What friends are told: down and still waiting for help. Once helped, friends stop helping; they kept
		// helping while the game stood the player up, and the helper read "You helped Host up" three times for one down.
		[[nodiscard]] bool WaitsForHelp() const { return phase == Phase::kDown; }
		// Whole seconds until a player waiting for help bleeds out (0 when the time is up).
		[[nodiscard]] std::int64_t BleedOutSecondsLeft(Clock::time_point a_now) const
		{
			const auto left = std::chrono::duration_cast<std::chrono::seconds>(rules.bleedOut - (a_now - downSince)).count();
			return (std::max)(left, std::int64_t{ 0 });
		}
		// The session's rule lets the player crawl, and they are down waiting for help (not helped and getting up, not
		// bled out, not giving up), and really lying there: not while the game has them up and they are being put down
		// again (StoodUp), when the engine walks them itself and a step of ours could keep the put-down from taking.
		[[nodiscard]] bool MayCrawl() const { return rules.crawl && phase == Phase::kDown && !giveUp && !standingSince; }
		// Up again after a down, and the get-up not yet played out (settled): what the down left on is still looked for.
		[[nodiscard]] bool Settling() const { return phase == Phase::kUp && upSince.has_value(); }
		// ... and until then movement and the jump are off (Downed.cpp HoldStill), but never for a body.
		[[nodiscard]] bool HoldsStill(bool a_dead) const { return Settling() && !a_dead; }

		std::uint32_t downs = 0;
		std::uint32_t revives = 0;
		std::uint32_t bleedOuts = 0;
		std::uint32_t startsAgain = 0;     // new starts with the whole group (StartAgain)
		std::uint32_t movesLost = 0;       // of those, the move didn't come in time: got up all the same
		std::uint32_t everybodyDowns = 0;  // of those, ended early: nobody was left to help
		std::uint32_t killRetries = 0;
		std::uint32_t standUps = 0;  // times the game stood the player up while they waited for help
		std::uint32_t putDowns = 0;  // times they were put down again for it
		std::uint32_t standUpAsks = 0;  // times the engine's get-up was asked for (standUp)
		std::uint32_t standUpAsksNow = 0;  // of those, this get-up's (from the help-up or the load)
		std::uint32_t getUps = 0;       // times up again after a down (gotUp)
		std::uint32_t unsneaks = 0;     // stands asked for after those (unsneak)
		std::uint32_t graphSneakStops = 0;  // sneak stops the graph was told after those (graphSneakStop)
		std::uint32_t downFinishes = 0;     // ends of the down's camera and input layer asked for after those (finishDown)
		std::uint32_t cameraFixes = 0;      // camera loops undone (fixCamera)
		std::uint32_t strayEnds = 0;        // of downFinishes, a bleed-out camera or layer ended while up and settled (strayBleedOut)
		std::uint32_t transitionEnds = 0;   // camera transitions ended for running too long (endTransition)
		std::uint32_t keptUps = 0;          // stood up because a script keeps the player essential (keptUp)

	private:
		// Up, the get-up played out (or none), alive, neither down nor knocked over, the game running, and the bleed-out
		// camera or the down's input layer on for STRAY_WAIT: a down left them (see the class). Ended, and again every
		// STRAY_RETRY while still seen; not on a frame that ends them already.
		void Stray(const Facts& a_facts, Step& a_step, Clock::time_point a_now)
		{
			const bool stray = phase == Phase::kUp && !Settling() && (a_facts.bleedOutCamera || a_facts.bleedOutLayer) && !a_facts.down &&
			                   !a_facts.dead && !a_facts.knockedOver && !a_facts.paused;
			if (!stray) {
				straySince.reset();
				return;
			}
			if (!straySince) {
				straySince = a_now;
			}
			if (a_step.finishDown || a_now - *straySince < STRAY_WAIT || (strayEndedAt && a_now - *strayEndedAt < STRAY_RETRY)) {
				return;
			}
			a_step.finishDown = true;
			a_step.strayBleedOut = true;
			strayEndedAt = a_now;
			++downFinishes;
			++strayEnds;
		}

		// The camera's transition state on for TRANSITION_STUCK of the game running (time in a menu does not count): ended
		// (see the class), and again every TRANSITION_RETRY while still on.
		void StuckTransition(const Facts& a_facts, Step& a_step, Clock::time_point a_now)
		{
			if (!a_facts.inTransition || a_facts.paused) {
				transitionSince.reset();
				return;
			}
			if (!transitionSince) {
				transitionSince = a_now;
			}
			if (a_now - *transitionSince < TRANSITION_STUCK || (transitionEndedAt && a_now - *transitionEndedAt < TRANSITION_RETRY)) {
				return;
			}
			a_step.endTransition = true;
			transitionEndedAt = a_now;
			++transitionEnds;
		}

		// Up again after a down, however it ended (a_before: the phase as the frame began): told once (gotUp), and once the
		// get-up has played out (settled). Dead, or down again, before that: nothing to finish. The sneak: see the class.
		void GettingUp(Phase a_before, const Facts& a_facts, Step& a_step, Clock::time_point a_now)
		{
			if (phase != Phase::kUp) {
				if (a_before == Phase::kUp) {
					// The stance they went down in, as last seen up: while down the game's answer may not be the stance.
					downSneaking = sneakingUp;
				}
				upSince.reset();
				return;
			}
			if (!a_facts.down && !a_facts.dead) {
				sneakingUp = a_facts.sneaking;
			}
			if (a_before != Phase::kUp) {
				if (a_facts.dead) {
					return;
				}
				upSince = a_now;
				a_step.gotUp = true;
				a_step.unsneak = a_facts.sneaking && downSneaking;
				a_step.sneakKept = a_facts.sneaking && !downSneaking;
				a_step.graphSneakStop = !a_facts.sneaking && downSneaking;
				unsneaks += a_step.unsneak ? 1u : 0u;
				graphSneakStops += a_step.graphSneakStop ? 1u : 0u;
				++getUps;
				sneakAsked = a_step.unsneak;
				sneakSeen = a_facts.sneaking;
				sneakPressed = false;
				finishAsked = false;
				FinishDown(a_facts, a_step);
				return;
			}
			if (!upSince) {
				return;
			}
			if (a_facts.dead || a_facts.down) {
				upSince.reset();
				return;
			}
			FinishDown(a_facts, a_step);
			// A change of the stance since they got up is the player's key, but for the stand we asked for taking.
			if (a_facts.sneaking != sneakSeen) {
				sneakPressed = sneakPressed || a_facts.sneaking || !sneakAsked;
				sneakSeen = a_facts.sneaking;
			}
			if (!a_facts.knockedOver && !a_facts.paused && a_now - *upSince >= GET_UP_SETTLE) {
				upSince.reset();
				a_step.settled = true;
				a_step.unsneak = a_facts.sneaking && sneakAsked && !sneakPressed;
				a_step.graphSneakStop = !a_facts.sneaking && downSneaking && !sneakPressed;
				unsneaks += a_step.unsneak ? 1u : 0u;
				graphSneakStops += a_step.graphSneakStop ? 1u : 0u;
				// Once more, should the end asked for as they got up not have taken.
				if (!a_step.finishDown) {
					finishAsked = false;
					FinishDown(a_facts, a_step);
				}
			}
		}

		// Up again, and the down's bleed-out camera or input layer still on: their end asked for, once until settled (the
		// class). Not while knocked over or in a stopped game.
		void FinishDown(const Facts& a_facts, Step& a_step)
		{
			if (finishAsked || a_facts.knockedOver || a_facts.paused || !(a_facts.bleedOutCamera || a_facts.bleedOutLayer)) {
				return;
			}
			a_step.finishDown = true;
			finishAsked = true;
			++downFinishes;
		}

		// Down and waiting for help, neither helped up nor bled out, and the game has the player up again. The game
		// stands an essential character up by itself on several paths the stay-down flag does not hold back (seen
		// 2026-10-19: downed in a pile of clutter, the host was stood up and their revive state lost). They are put
		// down again, the engine's own way, every PUT_DOWN_RETRY, the bleed-out time running on, until they are down
		// or PUT_DOWN_GIVE_UP has gone by. Not when the session is over (up is right then), and not while they are
		// dying or dead: that is waited out (a hit the game is still turning into a down, or a real death). Nor when the
		// console was open: the player stood themselves up (player.resurrect, a heal), and up it is at once.
		void StoodUp(const Facts& a_facts, Step& a_step, Clock::time_point a_now)
		{
			if (!a_facts.enabled) {
				phase = Phase::kUp;
				a_step.stayDown = false;
				standingSince.reset();
				lastPutDown.reset();
				return;
			}
			if (a_facts.console && !a_facts.dead) {
				phase = Phase::kUp;
				a_step.stayDown = false;
				a_step.upByCommand = true;
				standingSince.reset();
				lastPutDown.reset();
				return;
			}
			if (!standingSince) {
				standingSince = a_now;
				standUpTold = false;
			}
			if (!a_facts.dead && !standUpTold) {
				standUpTold = true;
				a_step.stoodUp = true;
				++standUps;
			}
			if (giveUp || a_now - downSince >= rules.bleedOut) {
				standingSince.reset();
				lastPutDown.reset();
				BleedOut(a_step, a_now);
				return;
			}
			if (a_now - *standingSince >= PUT_DOWN_GIVE_UP) {
				phase = Phase::kUp;
				a_step.stayDown = false;
				a_step.stayedUp = !a_facts.dead;
				standingSince.reset();
				lastPutDown.reset();
				return;
			}
			if (a_facts.dead) {
				return;
			}
			a_step.essential = true;
			a_step.stayDown = true;
			if (!lastPutDown || a_now - *lastPutDown >= PUT_DOWN_RETRY) {
				a_step.putDown = true;
				lastPutDown = a_now;
				++putDowns;
			}
		}

		void Take(const Rules& a_rules)
		{
			if (IsDown()) {
				pending = a_rules;
			} else {
				rules = a_rules;
				pending.reset();
			}
		}

		void BeginGettingUp(Clock::time_point a_now)
		{
			phase = Phase::kGettingUp;
			standingSince.reset();
			lastPutDown.reset();
			revivedAt = a_now;
			pausedGettingUp = {};
			standAskedAt.reset();
			standUpAsksNow = 0;
		}

		// Down while a script keeps the player essential (see the class): stood up as from a help-up (the engine's own end of
		// the down, then the rest of a get-up), without counting a revive.
		void KeptUp(Step& a_step, Clock::time_point a_now)
		{
			BeginGettingUp(a_now);
			giveUp = false;
			keptDownFor.reset();
			a_step.stayDown = false;
			a_step.keptUp = true;
			++keptUps;
		}

		void BleedOut(Step& a_step, Clock::time_point a_now)
		{
			phase = Phase::kBledOut;
			a_step.stayDown = false;
			a_step.essential = false;
			a_step.kill = true;
			killedAt = a_now;
			++bleedOuts;
		}

		Rules                            rules;
		std::optional<Rules>             pending;     // came while on the ground: in force once up (Take)
		std::deque<Clock::time_point>    helpedUpAt;  // help-ups within the window (revives per window)
		std::uint32_t                    fightRevives = 0;
		Clock::time_point                lastFight{};
		std::optional<Clock::time_point> upAt;  // stood up after the last help-up (the cooldown)
		bool                             outOfRevives = false;
		std::uint64_t                    countedFor = 0;  // the session the count is for (0: none named)

		Phase             phase = Phase::kUp;
		bool              giveUp = false;
		std::optional<Clock::duration> nobodyLeftFor;  // down, and nobody left to help: for this long with the game running
		bool toldEverybody = false;  // this down's player knows that everybody is down, and was told nothing of help
		Clock::time_point downSince{};
		Clock::time_point revivedAt{};
		Clock::duration   movingFor{};        // on the way to the group's new start, for this long with the game running
		Clock::duration   pausedGettingUp{};  // of the time since revivedAt, how long the game was paused
		Clock::time_point lastFrame{};
		Clock::time_point killedAt{};
		int               reminders = 0;
		std::optional<Clock::time_point> standingSince;  // down and waiting, but the game has them up (StoodUp)
		std::optional<Clock::time_point> lastPutDown;
		bool                             standUpTold = false;  // this time up has been told (stoodUp)
		std::optional<Clock::time_point> standAskedAt;  // getting up: when the engine's get-up was last asked for (standUp)
		std::optional<Clock::duration>   keptDownFor;  // up (ours), and the game has a player a script keeps essential down: for this long with the game running (KeptUp)
		Clock::time_point                keptDownAt{};  // when that down was first seen
		std::optional<Clock::time_point> upSince;       // up again after a down, and the get-up not yet played out (GettingUp)
		bool                             sneakingUp = false;    // sneaking as last seen up (GettingUp): what a down that begins began in
		bool                             downSneaking = false;  // this down began sneaking (or came in a loaded save)
		bool                             sneakAsked = false;    // up again: we stood them as they got up
		bool                             sneakSeen = false;     // up again: the stance as last seen since
		bool                             sneakPressed = false;  // up again: the stance changed since by the player's key
		bool                             finishAsked = false;   // up again: the end of the down's camera and layer was asked for (finishDown)
		std::optional<Clock::time_point> cameraFixedAt;         // a camera loop was last undone (fixCamera)
		std::optional<Clock::time_point> straySince;            // up and settled, a bleed-out camera or layer seen since (Stray)
		std::optional<Clock::time_point> strayEndedAt;          // that was last ended
		std::optional<Clock::time_point> transitionSince;       // the camera in its transition state since, the game running (StuckTransition)
		std::optional<Clock::time_point> transitionEndedAt;     // that was last ended
	};

	// Whether we may help friends up now: in a session with them, and up ourselves. Not whether the rules have revive on: turned
	// off as the session runs, a friend who is down stays down under the rules they went down with (Self::SetRules), and nobody
	// goes down anew, so whoever is known to be down can still be helped.
	[[nodiscard]] constexpr bool MayHelp(bool a_withFriends, Self::Phase a_phase, bool a_dead, bool a_down)
	{
		return a_withFriends && a_phase == Self::Phase::kUp && !a_dead && !a_down;
	}

	// Helping downed friends up: stay within HELP_RANGE of one's stand-in for the rules' help time (HELP_TIME), and,
	// when the rules say so, not while in a fight.
	class Helper
	{
	public:
		void SetRules(const Rules& a_rules) { rules = a_rules; }

		// A friend's stand-in in our world, and how far it is from us.
		struct Near
		{
			std::uint32_t id = 0;
			float         distance = 0.0f;
		};

		struct HelpStep
		{
			std::uint32_t started = 0;  // began helping this friend ("Helping ... up")
			std::uint32_t helped = 0;   // send them a Revive
			std::uint32_t blocked = 0;  // next to this friend, but in a fight ("Can't help ... up during a fight")
		};

		void SetFriendDown(std::uint32_t a_id, bool a_down)
		{
			if (a_down) {
				friendsDown.insert(a_id);
			} else {
				friendsDown.erase(a_id);
			}
		}

		void Left(std::uint32_t a_id) { friendsDown.erase(a_id); }

		void Clear()
		{
			friendsDown.clear();
			helping = 0;
			blockedFor = 0;
		}

		// a_able: we are up, alive and in a session with revive on. a_near: friends' stand-ins in our world.
		// a_fighting: we are in a fight (helping waits for its end when the rules say so).
		HelpStep Frame(bool a_able, std::span<const Near> a_near, Clock::time_point a_now, bool a_fighting = false)
		{
			HelpStep      step;
			std::uint32_t near = 0;
			if (a_able && !friendsDown.empty() && a_now >= helpAgain) {
				for (const auto& friendNear : a_near) {
					if (friendsDown.contains(friendNear.id) && friendNear.distance <= HELP_RANGE) {
						near = friendNear.id;
						break;
					}
				}
			}
			if (near && rules.outsideCombat && a_fighting) {
				if (near != blockedFor) {
					step.blocked = near;
				}
				blockedFor = near;
				near = 0;
			} else {
				blockedFor = 0;
			}
			if (near != helping) {
				helping = near;
				helpSince = a_now;
				step.started = near;
			} else if (near && a_now - helpSince >= rules.helpTime) {
				step.helped = near;
				++helped;
				helping = 0;
				helpAgain = a_now + HELP_RETRY;
			}
			return step;
		}

		[[nodiscard]] std::size_t FriendsDown() const { return friendsDown.size(); }
		[[nodiscard]] bool        FriendDown(std::uint32_t a_id) const { return friendsDown.contains(a_id); }

		std::uint32_t helped = 0;

	private:
		Rules                   rules;
		std::set<std::uint32_t> friendsDown;
		std::uint32_t           helping = 0;
		std::uint32_t           blockedFor = 0;  // told we can't help this friend during the fight (once, not every frame)
		Clock::time_point       helpSince{};
		Clock::time_point       helpAgain{};
	};

	// Crawling while down (the session's rule, bDownedCrawl): the player's own movement input (CrawlInput)
	// moves their character slowly in their own game; friends see it through the position they already get,
	// their stand-in lying where the player is (StandInDown). Forward and back crawl along the heading and sideways turns
	// the body, since the bleed-out camera gives no direction to go by. Each step is checked against the world first
	// (Accept): Downed.cpp casts the rays through the cell's physics and does what this answers.
	inline constexpr float CRAWL_SPEED = 40.0f;           // game units a second forward (half that backward): 25 m in a 45 s bleed-out
	inline constexpr float CRAWL_TURN = 1.5707964f;       // radians a second (90 degrees)
	inline constexpr float CRAWL_LONGEST_FRAME = 0.1f;    // seconds: a hitch moves no farther than this much crawl
	inline constexpr float CRAWL_DEAD_ZONE = 0.15f;       // input under this is none (a pad's stick at rest drifts)
	inline constexpr float CRAWL_BODY = 20.0f;            // something solid closer than this past the step is a wall
	inline constexpr float CRAWL_AHEAD = 20.0f;           // the ground is judged this far ahead too, so a slope reads as one
	inline constexpr float CRAWL_CLIMB = 30.0f;           // the most the ground may rise there (a stair's step, a 55 degree slope)
	inline constexpr float CRAWL_DROP = 45.0f;            // the most it may fall there: more is a ledge
	inline constexpr float CRAWL_PROBE_LOW = 35.0f;       // the low wall ray and the ground rays start this high above the feet
	inline constexpr float CRAWL_PROBE_HIGH = 60.0f;      // the high wall ray (under a table is still a way)
	inline constexpr float CRAWL_GROUND_REACH = 120.0f;   // the ground rays reach this far below the feet

	// What stops a crawl, by the collision layer (the engine's COL_LAYER) of what a ray hit: the world's own solid
	// things. Characters (our own body first: the rays start inside it), loose clutter, water, triggers and the like are
	// passed through.
	constexpr bool CrawlStops(std::uint32_t a_layer)
	{
		switch (a_layer) {
		case 0:   // unidentified: a hit that can't be told is taken as solid
		case 1:   // static
		case 2:   // animated static
		case 3:   // transparent (glass, a fence)
		case 9:   // trees
		case 10:  // props
		case 13:  // terrain
		case 17:  // ground
		case 20:  // large debris
		case 26:  // small transparent (a railing, a grate, a small fence)
		case 27:  // invisible wall
		case 28:  // small transparent, animated
		case 29:  // large clutter
			return true;
		default:
			return false;
		}
	}

	// One input step's movement for the crawl, read from the step's own events, as the game drops them all while the player
	// is down. It keeps what the game's movement handler would have put in moveInputVec: a stick's place as it is, a held
	// key's whole way on its axis, the later event winning. The events carry the control map's names, so keys the player
	// moved elsewhere count. Made anew each step, as the game clears its own: a key let go sends no more, and nothing stays.
	class CrawlInput
	{
	public:
		struct Axes
		{
			float x = 0.0f;  // -1 (left) to 1 (right)
			float y = 0.0f;  // -1 (back) to 1 (forward)
		};

		// A button's event: its user event, how far it is pressed (0: let go) and how long it has been.
		void Button(std::string_view a_event, float a_value, float a_heldSeconds)
		{
			if (a_value == 0.0f || !std::isfinite(a_value) || a_heldSeconds < 0.0f) {
				return;
			}
			if (Is(a_event, "Forward")) {
				axes.y = 1.0f;
			} else if (Is(a_event, "Back")) {
				axes.y = -1.0f;
			} else if (Is(a_event, "StrafeLeft")) {
				axes.x = -1.0f;
			} else if (Is(a_event, "StrafeRight")) {
				axes.x = 1.0f;
			}
		}

		// The movement stick's event. The pad's own dead zone is already taken out of it; Crawl has its own on top.
		void Stick(float a_x, float a_y) { axes = { a_x, a_y }; }

		[[nodiscard]] Axes Get() const { return axes; }

	private:
		// The game's strings are the same whatever their case, and keep the case they were first made with.
		static bool Is(std::string_view a_event, std::string_view a_name)
		{
			return std::ranges::equal(a_event, a_name, [](unsigned char a_l, unsigned char a_r) { return std::tolower(a_l) == std::tolower(a_r); });
		}

		Axes axes;
	};

	class Crawl
	{
	public:
		// What the game shows this frame.
		struct Facts
		{
			bool  may = false;          // the session's rule, down and waiting for help (Self::MayCrawl)
			float x = 0.0f;             // the movement input, -1 (left) to 1 (right)
			float y = 0.0f;             // -1 (back) to 1 (forward)
			float seconds = 0.0f;       // since the last frame
			bool  paused = false;       // a menu has the game stopped
			bool  inAir = false;
			bool  swimming = false;
			bool  inFurniture = false;
			bool  knockedOver = false;  // the knock state is not normal: a ragdoll, or the get-up after it
			bool  inScene = false;
			bool  friendNear = false;   // a friend's stand-in within HELP_RANGE: kept still, so their help isn't broken
		};

		struct Move
		{
			float turn = 0.0f;     // radians, to the right
			float forward = 0.0f;  // game units along the heading after the turn; backward is negative

			[[nodiscard]] bool Any() const { return turn != 0.0f || forward != 0.0f; }
		};

		// The input is held at all (worth a look for friends near).
		static bool Pushed(float a_x, float a_y)
		{
			return std::fabs(a_x) >= CRAWL_DEAD_ZONE || std::fabs(a_y) >= CRAWL_DEAD_ZONE;
		}

		static Move Wanted(const Facts& a_facts)
		{
			if (!a_facts.may || a_facts.paused || a_facts.inAir || a_facts.swimming || a_facts.inFurniture || a_facts.knockedOver ||
				a_facts.inScene || a_facts.friendNear) {
				return {};
			}
			const float seconds = std::isfinite(a_facts.seconds) ? std::clamp(a_facts.seconds, 0.0f, CRAWL_LONGEST_FRAME) : 0.0f;
			const auto  axis = [](float a_value) {
				return std::isfinite(a_value) && std::fabs(a_value) >= CRAWL_DEAD_ZONE ? std::clamp(a_value, -1.0f, 1.0f) : 0.0f;
			};
			const float x = axis(a_facts.x);
			const float y = axis(a_facts.y);
			Move move;
			move.turn = x * CRAWL_TURN * seconds;
			move.forward = y * CRAWL_SPEED * seconds * (y < 0.0f ? 0.5f : 1.0f);
			return move;
		}

		// The heading turned by a_turn, within 0 to 2 pi.
		static float Turned(float a_heading, float a_turn)
		{
			constexpr float FULL = 6.2831853f;
			const float     heading = std::fmod(a_heading + a_turn, FULL);
			return heading < 0.0f ? heading + FULL : heading;
		}

		// How far east (x) and north (y) a_distance along a_heading is: the engine's heading counts from north toward east.
		static std::array<float, 2> Along(float a_heading, float a_distance)
		{
			return { std::sin(a_heading) * a_distance, std::cos(a_heading) * a_distance };
		}

		// What the rays found for a step, each nothing when they hit nothing that stops a crawl (CrawlStops).
		struct Probe
		{
			std::optional<float> wall;         // how far along the step's way something solid is, from the feet, at either height
			std::optional<float> groundThere;  // the height of the ground where the step ends
			std::optional<float> groundAhead;  // and CRAWL_AHEAD along the way from the feet
		};

		enum class Refused
		{
			kNone,
			kWall,
			kNoGround,
			kLedge,
			kClimb,
		};

		struct Verdict
		{
			Refused refused = Refused::kNone;
			float   z = 0.0f;  // taken: the height to put the feet at, on the ground
		};

		// A step of a_step units (negative: backward) from feet at a_fromZ.
		static Verdict Accept(float a_fromZ, float a_step, const Probe& a_probe)
		{
			if (a_probe.wall && *a_probe.wall < std::fabs(a_step) + CRAWL_BODY) {
				return { Refused::kWall };
			}
			if (!a_probe.groundThere || !a_probe.groundAhead || !std::isfinite(*a_probe.groundThere) || !std::isfinite(*a_probe.groundAhead)) {
				return { Refused::kNoGround };
			}
			for (const float ground : { *a_probe.groundThere, *a_probe.groundAhead }) {
				if (ground - a_fromZ > CRAWL_CLIMB) {
					return { Refused::kClimb };
				}
				if (a_fromZ - ground > CRAWL_DROP) {
					return { Refused::kLedge };
				}
			}
			return { Refused::kNone, *a_probe.groundThere };
		}

		// Counts a step's verdict. True for a refusal that is news (not the same as the step before it was), for the log.
		bool Count(const Verdict& a_verdict, float a_step)
		{
			const bool news = a_verdict.refused != Refused::kNone && a_verdict.refused != last;
			last = a_verdict.refused;
			if (a_verdict.refused == Refused::kNone) {
				++steps;
				distance += std::fabs(a_step);
			} else {
				++refused;
			}
			return news;
		}

		[[nodiscard]] Refused Last() const { return last; }

		std::uint32_t steps = 0;
		std::uint32_t refused = 0;
		float         distance = 0.0f;  // game units crawled in all

	private:
		Refused last = Refused::kNone;
	};

	constexpr const char* RefusedName(Crawl::Refused a_refused)
	{
		switch (a_refused) {
		case Crawl::Refused::kWall:
			return "wall";
		case Crawl::Refused::kNoGround:
			return "no ground";
		case Crawl::Refused::kLedge:
			return "ledge";
		case Crawl::Refused::kClimb:
			return "too steep";
		default:
			return "none";
		}
	}

	// Looking around while down (GitHub #1284). The engine's bleed-out camera picks one direction as it begins and never
	// reads the look input, so the player lay looking one way until they were up. From their first look on, the camera's
	// direction is this one's, turned by the same look input and at the same speed as the third person's; Downed.cpp puts
	// the camera there after the engine's own update. Until then the engine's direction stands, as it finds one with no
	// wall in the way.
	inline constexpr float LOOK_DOWN_MOST = 1.3962634f;  // radians (80 degrees): from almost straight above
	inline constexpr float LOOK_UP_MOST = -0.6108652f;   // (35 degrees up): lower, the ground pushes the camera into the player
	inline constexpr float LOOK_LIFT = 80.0f;            // units: the camera circles a place this far over the player's torso, which lies on the ground
	inline constexpr float LOOK_LIFT_SPEED = 250.0f;     // units a second it rises there from the engine's place, once they look
	inline constexpr float LOOK_LIFT_ROOM = 20.0f;       // kept free under a ceiling
	inline constexpr float LOOK_OVER_FEET = 35.0f;       // over the feet, which are on the ground: clear of a slope they lie on

	class Look
	{
	public:
		using Direction = std::array<float, 3>;

		// One update of the camera. a_x (right) and a_y (up) are the look input, a_scale what the engine multiplies it by
		// (its look speed times the frame's length), a_shown where the camera looks now, a unit direction. True while the
		// direction is ours.
		bool Turn(bool a_may, float a_x, float a_y, float a_scale, const Direction& a_shown)
		{
			if (!a_may) {
				looking = false;
				lift = 0.0f;
				overFeet = false;
				return false;
			}
			const float right = a_x * a_scale;
			const float up = a_y * a_scale;
			if (!std::isfinite(right) || !std::isfinite(up) || (right == 0.0f && up == 0.0f)) {
				return looking;
			}
			if (!looking) {
				if (!std::isfinite(a_shown[0]) || !std::isfinite(a_shown[1]) || !std::isfinite(a_shown[2])) {
					return false;
				}
				looking = true;
				++looks;
				yaw = std::atan2(a_shown[0], a_shown[1]);
				pitch = -std::asin(std::clamp(a_shown[2], -1.0f, 1.0f));
			}
			yaw = std::remainder(yaw + right, 6.2831853f);
			pitch = std::clamp(pitch - up, LOOK_UP_MOST, LOOK_DOWN_MOST);
			return true;
		}

		// Whether the camera circles over the feet and not the torso (GitHub #1510). They lie level on a slope too, so the torso
		// can be under it, and the slope over it would be a ceiling that keeps the camera below. a_between: something solid is
		// between the place over the feet and the torso. Once so, for the rest of this look: it would jump to and fro in a crawl.
		bool OverFeet(bool a_between)
		{
			overFeet = overFeet || (looking && a_between);
			return overFeet;
		}

		// How far over the torso (or the place over the feet) the camera circles this frame, a_seconds after the last: it rises to LOOK_LIFT, and stays
		// under a_ceiling (how far up something solid is, if anything is).
		float Rise(float a_seconds, std::optional<float> a_ceiling)
		{
			const float most = a_ceiling ? std::clamp(*a_ceiling - LOOK_LIFT_ROOM, 0.0f, LOOK_LIFT) : LOOK_LIFT;
			const float step = std::isfinite(a_seconds) ? (std::max)(a_seconds, 0.0f) * LOOK_LIFT_SPEED : 0.0f;
			lift = (std::min)(lift + step, most);
			return lift;
		}

		// The camera's axes in the world, as the rows of its rotation: to its right, where it looks, and up from it.
		[[nodiscard]] std::array<Direction, 3> Axes() const
		{
			const float sy = std::sin(yaw);
			const float cy = std::cos(yaw);
			const float sp = std::sin(pitch);
			const float cp = std::cos(pitch);
			return { Direction{ cy, -sy, 0.0f }, Direction{ sy * cp, cy * cp, -sp }, Direction{ sy * sp, cy * sp, cp } };
		}

		[[nodiscard]] bool  Looking() const { return looking; }
		[[nodiscard]] float Yaw() const { return yaw; }      // radians from north toward east
		[[nodiscard]] float Pitch() const { return pitch; }  // radians, down is positive

		std::uint32_t looks = 0;  // downs (or parts of one) the player looked around in

	private:
		bool  looking = false;
		bool  overFeet = false;
		float yaw = 0.0f;
		float pitch = 0.0f;
		float lift = 0.0f;
	};

	// A friend who is down is shown down: their stand-in lies where they are, in the engine's own downed pose (its life
	// state put to essential-down, which plays its graph's bleedout, in a power armor frame too), held there until they
	// are up again, and then it gets up (alive again, which plays the get-up). It stood or walked about before, crouched,
	// while the friend lay elsewhere in their own game, and in a frame not even that. Once a frame per stand-in:
	// a_friendDown, their status says they are down; a_ready, it can lie down now (its 3D in, no furniture or frame switch
	// under way); a_lying, its life state is a down one.
	class StandInDown
	{
	public:
		static constexpr auto LIE_RETRY = 2s;       // laid down and found up again while its friend is down: laid down again then
		static constexpr auto GET_UP_LIMIT = 4s;    // told to get up and still down this long after: placed again

		enum class Do
		{
			kNone,
			kLieDown,  // put its life state down and hold it there
			kGetUp,    // put its life state back to alive and drive it again
			kReplace,  // it would not get up: a fresh stand-in, standing
		};

		Do Frame(bool a_friendDown, bool a_ready, bool a_lying, Clock::time_point a_now)
		{
			switch (phase) {
			case Phase::kUp:
			case Phase::kGettingUp:
				if (a_friendDown) {
					if (!a_ready || (triedAt && a_now - *triedAt < LIE_RETRY)) {
						return Do::kNone;
					}
					phase = Phase::kLying;
					triedAt = a_now;
					++lieDowns;
					return Do::kLieDown;
				}
				if (phase == Phase::kGettingUp) {
					if (!a_lying) {
						phase = Phase::kUp;
					} else if (a_now - gotUpAt >= GET_UP_LIMIT) {
						phase = Phase::kUp;
						return Do::kReplace;
					}
				}
				return Do::kNone;
			case Phase::kLying:
				if (!a_friendDown) {
					phase = Phase::kGettingUp;
					gotUpAt = a_now;
					triedAt.reset();
					return Do::kGetUp;
				}
				if (!a_lying) {
					// Something here stood it up (the engine's own recovery): laid down again after LIE_RETRY.
					phase = Phase::kUp;
					++stoodUp;
				}
				return Do::kNone;
			}
			return Do::kNone;
		}

		// Put down here by something of this game (a lethal blow on the essential stand-in: an NPC, an explosion, a fall)
		// while its friend is up: told to get up now, as when its friend gets up, and placed again only if it is still down
		// GET_UP_LIMIT later (Frame's kReplace). A stand-in was replaced at once before, a fresh one sometimes downed or
		// killed again within 2 s. Its friend down too: nothing, Frame lays it down as theirs (kNone).
		Do KnockedDown(bool a_friendDown, Clock::time_point a_now)
		{
			if (a_friendDown || phase != Phase::kUp) {
				return Do::kNone;
			}
			phase = Phase::kGettingUp;
			gotUpAt = a_now;
			++knockedDown;
			return Do::kGetUp;
		}

		// Its down life state is ours (laid down, or told to get up and not up yet): it is not broken for it (StandInBroken).
		[[nodiscard]] bool Laid() const { return phase != Phase::kUp; }
		[[nodiscard]] bool Lying() const { return phase == Phase::kLying; }

		std::uint32_t lieDowns = 0;  // times laid down
		std::uint32_t stoodUp = 0;   // of those, found up again while its friend was still down
		std::uint32_t knockedDown = 0;  // put down here while its friend was up, and told to get up (KnockedDown)

	private:
		enum class Phase
		{
			kUp,
			kLying,
			kGettingUp,
		};
		Phase                            phase = Phase::kUp;
		std::optional<Clock::time_point> triedAt;
		Clock::time_point                gotUpAt{};
	};
}
