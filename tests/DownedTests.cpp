// Downed and revive (src/game/DownRules.h, which Downed.cpp runs every frame): the player's own down state
// driven across whole sequences against a model of the game's side of it, and two players helping each other
// up through the real server, their status and Revive messages encoded and decoded as the plugin sends them.

#include "Test.h"
#include "SourceTree.h"
#include "sim/Sim.h"

#include "game/DownRules.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <map>
#include <random>
#include <span>

namespace
{
	using DownRules::Clock;
	using Phase = DownRules::Self::Phase;
	using namespace std::chrono_literals;

	constexpr auto FRAME = 100ms;

	// What the game does with our player, as far as being down goes: a lethal hit puts an essential character
	// down and kills anyone else; with the "stay down" flag off the game stands a down character up a few
	// seconds later; a console kill takes a few frames (or, with killIgnored, never takes).
	struct Body
	{
		bool essential = false;  // our flag on the character
		bool keptEssential = false;  // a script's own essential on the reference (DiMA's memories), which outweighs ours either way
		bool stayDown = false;
		bool down = false;
		bool dead = false;
		bool god = false;
		bool killIgnored = false;
		int  killIn = -1;      // frames until a pending kill takes
		int  killFrames = 2;   // how long a kill takes
		int  standUpIn = -1;   // frames until the game stands them up
		int  standUpFrames = 30;
		bool fullHealth = false;  // the game stood them up with full health
		int  trims = 0;
		bool putDownIgnored = false;  // the engine's put-down does not take
		int  putDowns = 0;
		bool getUpIgnored = false;    // the engine's own end of the down (Downed.cpp StandUp) does not take
		int  getUpsAsked = 0;
		bool knockedOver = false;     // a knock-down's ragdoll or its get-up
		bool sneaking = false;        // the sneak stance
		bool sneakHiddenDown = false; // the game's IsSneaking answers false while down, whatever the stance
		bool unsneakIgnored = false;  // our stand out of sneak does not take
		bool graphSneaking = false;   // the behaviour graph's own sneak, which the sneak key's start and stop must agree with
		bool stanceOnlyGetUp = false; // the game's end of the down stands them by the stance alone (SetSneaking), the graph left in sneak
		bool graphStopIgnored = false;  // the graph is still in the get-up and does not take a sneak stop
		int  graphStops = 0;
		bool bleedOutCamera = false;    // the player camera's bleed-out state, on or waiting to come back
		bool bleedOutLayer = false;     // the input layer the engine's start of a down puts on
		bool upLeavesBleedOut = false;  // the game's stand-ups other than the engine's end of the down leave both on (a knock-down's get-up)
		bool finishIgnored = false;     // our end of those (Downed.cpp FinishDown) does not take
		int  finishes = 0;
		// The player camera's states as the engine's start and end of a bleed-out move them (DownRules::Camera), and the
		// frames its transition back from the bleed-out camera takes.
		DownRules::Camera camera;
		int               transitionFrames = 5;
		int               transitionLeft = 0;
		int               lastView = DownRules::Camera::THIRD_PERSON;  // as Downed.cpp keeps it, while up
		int               cameraFixes = 0;
		bool              transitionFrozen = false;  // a transition whose time never runs out
		bool              pushHook = false;          // Downed.cpp's hook on the camera's push (DownRules::Camera::Pushed); off, the engine alone
		bool              deathCamera = false;       // a kill that takes on a down player ends the down's camera and starts the death camera

		// The engine's start of a bleed-out (+1028580): the current state pushed (in a tween, the bleed-out camera), and
		// the bleed-out camera.
		void CameraStart()
		{
			if (camera.current == DownRules::Camera::BLEEDOUT) {
				return;
			}
			if (camera.current == DownRules::Camera::TWEEN) {
				camera.returns.push_back(DownRules::Camera::BLEEDOUT);
				return;
			}
			Push();
			camera.current = DownRules::Camera::BLEEDOUT;
		}

		// The engine's push of the current state onto the return stack (+102BCC0), which every start over it makes; with
		// Downed.cpp's hook on it, a transition pushed as where it goes.
		void Push()
		{
			camera.returns.push_back(pushHook ? DownRules::Camera::Pushed(camera.current, camera.transitionTo) : camera.current);
		}

		// The death camera (VATS's), which starts as a kill takes: pushed over the current state, as the bleed-out camera's.
		void DeathCameraStart()
		{
			Push();
			camera.current = DownRules::Camera::VATS;
		}

		// Its end (+1028600): from the bleed-out camera, a transition to the state popped (the first person if none);
		// with the bleed-out camera waiting on the stack, taken out of it.
		void CameraEnd()
		{
			if (camera.current == DownRules::Camera::BLEEDOUT) {
				int to = DownRules::Camera::FIRST_PERSON;
				if (!camera.returns.empty()) {
					to = camera.returns.back();
					camera.returns.pop_back();
				}
				camera.transitionTo = to;
				camera.current = DownRules::Camera::TRANSITION;
				transitionLeft = transitionFrames;
				return;
			}
			std::erase(camera.returns, DownRules::Camera::BLEEDOUT);
		}

		// A knock-down's ragdoll (+D4B4A0): the same start of the bleed-out camera; its end, as the player is up from it and
		// the knock state normal again (+D36149), the same end with a transition that takes no time.
		void KnockStart()
		{
			knockedOver = true;
			CameraStart();
		}

		void KnockEnd()
		{
			knockedOver = false;
			const bool fromBleedOut = camera.current == DownRules::Camera::BLEEDOUT;
			CameraEnd();
			if (fromBleedOut) {
				transitionLeft = 0;
			}
		}

		// The bleed-out camera on, or waiting on the return stack (Downed.cpp BleedOutCamera).
		[[nodiscard]] bool CameraHasBleedOut() const
		{
			return camera.current == DownRules::Camera::BLEEDOUT || std::ranges::find(camera.returns, DownRules::Camera::BLEEDOUT) != camera.returns.end();
		}

		// The camera's frame: a transition whose time is up switches to where it goes (to itself, it stays a transition).
		void CameraFrame()
		{
			if (camera.current != DownRules::Camera::TRANSITION) {
				return;
			}
			if (transitionLeft > 0 && !transitionFrozen) {
				--transitionLeft;
			}
			if (transitionLeft == 0 && camera.transitionTo >= 0) {
				camera.current = camera.transitionTo;
			}
		}

		[[nodiscard]] bool InView() const
		{
			return camera.current == DownRules::Camera::FIRST_PERSON || camera.current == DownRules::Camera::THIRD_PERSON;
		}

		// The engine's start of a down: the camera and the input layer with it.
		void GoDown()
		{
			down = true;
			bleedOutCamera = true;
			bleedOutLayer = true;
			CameraStart();
		}

		// Up from a down, however it ends. a_engineEnd: the life state's own end of the down (the engine's recovery, or
		// Downed.cpp StandUp), which takes the camera and the layer off; another path of the game's may not.
		void Up(bool a_engineEnd = false)
		{
			down = false;
			if (a_engineEnd || !upLeavesBleedOut) {
				bleedOutCamera = false;
				bleedOutLayer = false;
				CameraEnd();
			}
			if (stanceOnlyGetUp) {
				sneaking = false;
			}
		}

		// The game stands them up on a path the stay-down flag does not hold back.
		void StoodUpByGame()
		{
			if (down && !dead) {
				Up();
			}
		}

		// The sneak key: the stance says whether a start or a stop is asked of the graph, which refuses one it is already in.
		bool PressSneak()
		{
			if (sneaking != graphSneaking) {
				return false;
			}
			sneaking = !sneaking;
			graphSneaking = sneaking;
			return true;
		}

		void LethalHit()
		{
			if (god || dead) {
				return;
			}
			if (essential || keptEssential) {
				GoDown();
			} else {
				dead = true;
			}
		}
	};

	// One player's game: the plugin's rules and the model of the game they act on.
	struct Game
	{
		DownRules::Self   self;
		DownRules::Helper helper;
		Body              body;
		bool              withFriends = true;
		bool              nobodyLeft = false;  // every friend is down or dead (RemotePlayers::NobodyLeftToHelp)
		bool              paused = false;  // the pause menu is open
		bool              fighting = false;  // in combat
		bool              console = false;   // the console is open (or just was)
		Clock::duration   gameDownTime = DownRules::GAME_DOWN_TIME;  // the game's settings for its own essential down
		int               downNotices = 0;
		int               everybodyNotices = 0;
		int               toldHelp = 0;       // "You're down!" and what comes if nobody helps
		int               toldEverybody = 0;  // "Everybody is down."
		int               kills = 0;
		int               lastRevives = 0;
		int               revivesBack = 0;
		int               stoodUp = 0;
		int               backDown = 0;
		int               stayedUp = 0;
		int               upByCommand = 0;
		int               gotUp = 0;
		int               settled = 0;
		int               unsneaks = 0;
		int               sneakKept = 0;
		int               strayEnds = 0;
		int               transitionEnds = 0;
		int               keptUps = 0;
		std::vector<int>  reminders;

		void GameFrame()
		{
			if (body.killIn > 0 && --body.killIn == 0) {
				body.killIn = -1;
				if (!body.essential && !body.keptEssential) {
					const bool wasDown = body.down;
					body.dead = true;
					body.down = false;
					if (wasDown && body.deathCamera) {
						// The life state's end of the down (its camera's way back), then the death camera within a frame or two.
						body.bleedOutCamera = false;
						body.bleedOutLayer = false;
						body.CameraEnd();
						body.DeathCameraStart();
					}
				}
			}
			if (body.down && !body.dead && !body.stayDown && body.standUpIn < 0) {
				body.standUpIn = body.standUpFrames;
			}
			if (body.standUpIn > 0 && --body.standUpIn == 0) {
				body.standUpIn = -1;
				if (body.down && !body.dead && !body.stayDown) {
					body.Up(true);
					body.fullHealth = true;
				}
			}
		}

		DownRules::Step Frame(Clock::time_point a_now)
		{
			// The game's own frame first: a pending kill, standing up. A menu stops all of it.
			if (!paused) {
				GameFrame();
				body.CameraFrame();
			}
			// As Downed.cpp keeps the last view: while up and out of any down.
			if (!body.down && !self.IsDown() && !self.Settling() && body.InView()) {
				body.lastView = body.camera.current;
			}

			// As Downed.cpp reads it: the life state, and the game's IsDead, which is true while down as well.
			const std::int32_t     lifeState = body.down ? DownRules::LIFE_ESSENTIAL_DOWN : body.dead ? DownRules::LIFE_DEAD : 0;
			const DownRules::Facts facts{ .enabled = withFriends && self.GetRules().revive, .essential = body.essential, .down = body.down, .dead = DownRules::Dead(lifeState, body.dead || body.down), .paused = paused, .inCombat = fighting, .console = console,
				.knockedOver = body.knockedOver, .sneaking = body.sneaking && !(body.sneakHiddenDown && body.down), .bleedOutCamera = body.bleedOutCamera || body.CameraHasBleedOut(),
				.bleedOutLayer = body.bleedOutLayer, .cameraLoop = body.camera.Loops(), .inTransition = body.camera.current == DownRules::Camera::TRANSITION,
				.keptEssential = body.keptEssential, .nobodyLeft = withFriends && nobodyLeft, .gameDownTime = gameDownTime };
			const auto             step = self.Frame(facts, a_now);
			if (step.essential) {
				body.essential = *step.essential;
			}
			if (step.stayDown) {
				body.stayDown = *step.stayDown;
				if (*step.stayDown) {
					body.standUpIn = -1;
				}
			}
			if (step.putDown) {
				++body.putDowns;
				if (!body.putDownIgnored && !body.dead) {
					body.GoDown();
				}
			}
			if (step.standUp) {
				// Downed.cpp StandUp: the stay-down flag off, health, and the engine's own end of the down.
				++body.getUpsAsked;
				body.stayDown = false;
				if (!body.getUpIgnored && body.down && !body.dead) {
					body.Up(true);
					body.fullHealth = true;
				}
			}
			if (step.fixCamera) {
				// Downed.cpp FixCamera (before FinishDown, as there).
				body.camera = body.camera.Unlooped(body.lastView);
				++body.cameraFixes;
			}
			if (step.finishDown) {
				// Downed.cpp FinishDown: the engine's end of the camera's bleed-out state, and of the layer.
				++body.finishes;
				strayEnds += step.strayBleedOut;
				if (!body.finishIgnored) {
					body.bleedOutCamera = false;
					body.bleedOutLayer = false;
					body.CameraEnd();
				}
			}
			if (step.endTransition && body.camera.current == DownRules::Camera::TRANSITION) {
				// Downed.cpp EndTransition.
				body.camera.current = body.camera.StuckEnd(body.down, body.lastView);
				++transitionEnds;
			}
			if (step.unsneak) {
				// Downed.cpp Unsneak: the stance, and the graph told its sneak stop.
				body.sneaking = body.sneaking && body.unsneakIgnored;
				body.graphSneaking = body.graphSneaking && body.graphStopIgnored;
				++unsneaks;
			}
			if (step.graphSneakStop) {
				body.graphSneaking = body.graphSneaking && body.graphStopIgnored;
				++body.graphStops;
			}
			gotUp += step.gotUp;
			keptUps += step.keptUp;
			settled += step.settled;
			sneakKept += step.sneakKept;
			stoodUp += step.stoodUp;
			backDown += step.backDown;
			stayedUp += step.stayedUp;
			upByCommand += step.upByCommand;
			if (step.trimHealth) {
				body.fullHealth = false;
				++body.trims;
			}
			downNotices += step.wentDown;
			everybodyNotices += step.everybodyDown;
			toldHelp += step.tellHelp;
			toldEverybody += step.tellEverybody;
			revivesBack += step.revivesBack;
			if (step.secondsLeft >= 0) {
				reminders.push_back(step.secondsLeft);
			}
			if (step.kill) {
				++kills;
				if (!body.killIgnored) {
					body.killIn = body.killFrames;
				}
			}
			return step;
		}

		// As Downed::ApplyRevive: a friend's help stands us up only once per down (the next frame's standUp does it).
		bool Revived(Clock::time_point a_now)
		{
			if (!self.Revive(a_now)) {
				return false;
			}
			lastRevives += self.AfterRevive(a_now).lastRevive;
			return true;
		}

		// Frames for a while; the time is moved on.
		void Run(Clock::time_point& a_now, Clock::duration a_for)
		{
			for (const auto end = a_now + a_for; a_now < end; a_now += FRAME) {
				Frame(a_now);
			}
		}
	};

	Clock::time_point Start()
	{
		return Clock::time_point{} + 1h;
	}
}

// ---- the player's own down state ---------------------------------------------------------------------

TEST("downed: a lethal hit with friends knocks the player down once, and a friend's help stands them up hurt")
{
	Game game;
	auto now = Start();
	game.Run(now, 1s);
	CHECK(game.body.essential);  // with friends the character is essential
	game.body.LethalHit();
	game.Run(now, 3s);
	CHECK(game.self.Now() == Phase::kDown);
	CHECK(game.self.WaitsForHelp());
	CHECK(game.body.stayDown);  // the game does not stand them up by itself
	CHECK(!game.body.dead);
	CHECK(game.downNotices == 1);  // down while already down says it once
	CHECK(game.self.downs == 1);

	REQUIRE(game.Revived(now));
	CHECK(game.self.Now() == Phase::kGettingUp);
	CHECK(game.self.IsDown());          // still on the ground until the next frame stands them up
	CHECK(!game.self.WaitsForHelp());   // friends are told they are being helped up
	game.Run(now, 5s);
	CHECK(!game.body.down);
	CHECK(game.self.Now() == Phase::kUp);
	CHECK(game.body.trims == 1);  // the full health the game gave is cut back
	CHECK(game.kills == 0);
	CHECK(game.self.revives == 1);
}

TEST("downed: a helped player stays where they are until the get-up has played, then moves again")
{
	Game game;
	auto now = Start();
	game.Run(now, 1s);
	CHECK(!game.self.HoldsStill(false));  // up all along: nothing is held
	game.body.LethalHit();
	game.Run(now, 1s);
	game.Revived(now);
	while (game.self.Now() != Phase::kUp) {
		game.Run(now, 100ms);
	}
	game.Run(now, 1s);
	CHECK(game.self.HoldsStill(false));
	CHECK(!game.self.HoldsStill(true));  // dead meanwhile: a body is not held
	game.Run(now, DownRules::GET_UP_SETTLE);
	CHECK(!game.self.HoldsStill(false));
}

TEST("downed: a second help-up, from the same friend or another, does nothing")
{
	Game game;
	auto now = Start();
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, 1s);
	CHECK(game.Revived(now));
	game.Run(now, 1s);
	CHECK(!game.Revived(now));  // the same friend again, 5 s later
	CHECK(!game.Revived(now));  // another friend
	CHECK(game.self.revives == 1);
	game.Run(now, 5s);
	CHECK(game.self.Now() == Phase::kUp);
	CHECK(!game.Revived(now));  // up already: no help to take
	CHECK(game.body.trims == 1);
}

TEST("downed: bleeding out kills the player instead of putting them down again")
{
	// The kill did not take by the next frame: the old code made the character essential again, the kill
	// put them down instead, and "You're down!" came back every 45 s.
	Game game;
	auto now = Start();
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, DownRules::BLEEDOUT_TIME + 1s);
	CHECK(game.kills == 1);
	CHECK(game.body.dead);
	CHECK(!game.body.essential);
	CHECK(game.downNotices == 1);
	CHECK(game.self.bleedOuts == 1);
	CHECK((game.reminders == std::vector<int>{ 30, 10 }));
	game.Run(now, 10s);  // the death screen: nothing more
	CHECK(game.kills == 1);
	CHECK(game.downNotices == 1);
	CHECK(!game.body.essential);

	// The save that loads after the death is a fresh start.
	game.body = {};
	CHECK(!game.self.Loaded(false, now));
	game.Run(now, 1s);
	CHECK(game.self.Now() == Phase::kUp);
	CHECK(game.body.essential);
}

TEST("downed: a bleed-out kill that does not take is tried again, and never puts the player down again")
{
	Game game;
	auto now = Start();
	game.Run(now, 1s);
	game.body.LethalHit();
	game.body.killIgnored = true;
	game.body.standUpFrames = 100000;  // the game leaves them down
	game.Run(now, DownRules::BLEEDOUT_TIME + 5s);
	CHECK(game.self.Now() == Phase::kBledOut);
	CHECK(game.downNotices == 1);
	CHECK(!game.body.essential);
	CHECK(game.kills >= 3);  // once, then every KILL_RETRY
	CHECK(game.self.killRetries == static_cast<std::uint32_t>(game.kills - 1));

	game.body.killIgnored = false;
	game.Run(now, 3s);
	CHECK(game.body.dead);
	CHECK(game.downNotices == 1);
}

TEST("downed: a bleed-out the game ends by standing the player up starts over as up")
{
	// With essential off and the stay-down flag off, the game itself stands them up: from then on they can be
	// knocked down again as usual.
	Game game;
	auto now = Start();
	game.Run(now, 1s);
	game.body.LethalHit();
	game.body.killIgnored = true;
	game.body.standUpFrames = 5;
	game.Run(now, DownRules::BLEEDOUT_TIME + 2s);
	CHECK(!game.body.down);
	CHECK(game.self.Now() == Phase::kUp);
	CHECK(game.body.essential);
	game.body.LethalHit();
	game.Run(now, 1s);
	CHECK(game.self.Now() == Phase::kDown);
	CHECK(game.downNotices == 2);
}

TEST("downed: while a script keeps the player essential (DiMA's memories), a lethal hit is the game's own down, and the game stands them up")
{
	// Inside one of DiMA's memories the memory's script keeps the player essential: the unmodded game's knee and get-up,
	// with no "You're down!", nobody told, no bleed-out and no kill (no friend can come, and no kill could take).
	Game game;
	auto now = Start();
	game.body.keptEssential = true;
	game.Run(now, 1s);
	CHECK(!game.body.essential);  // ours stays off: the script's does it
	game.body.LethalHit();
	game.Run(now, 1s);
	CHECK(game.body.down);
	CHECK(game.self.Now() == Phase::kUp);
	CHECK(!game.self.WaitsForHelp());
	game.Run(now, 5s);  // the game's recovery (3 s in the model)
	CHECK(!game.body.down);
	CHECK(!game.body.dead);
	CHECK(game.downNotices == 0);
	CHECK(game.kills == 0);
	CHECK(game.keptUps == 0);
	CHECK(game.self.downs == 0);
	CHECK(game.self.revives == 0);

	// Out of the memory (the script's essential gone, or taken away: NotEssentialLeft), a lethal hit is a down of ours again.
	game.body.keptEssential = false;
	game.Run(now, 1s);
	CHECK(game.body.essential);
	game.body.LethalHit();
	game.Run(now, 1s);
	CHECK(game.self.Now() == Phase::kDown);
	CHECK(game.downNotices == 1);
}

TEST("downed: while a script keeps the player essential, a game's own down that lasts is stood up by us, never killed")
{
	Game game;
	auto now = Start();
	game.body.keptEssential = true;
	game.body.standUpFrames = 100000;  // the game leaves them down
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, DownRules::KEPT_DOWN_WAIT - 1s);
	CHECK(game.body.down);
	CHECK(game.keptUps == 0);
	game.Run(now, 2s);
	CHECK(game.keptUps == 1);
	CHECK(!game.body.down);
	CHECK(game.body.getUpsAsked >= 1);
	game.Run(now, 5s);
	CHECK(game.self.Now() == Phase::kUp);
	CHECK(!game.body.essential);  // ours off again once up: the script's still does it
	CHECK(!game.body.dead);
	CHECK(game.kills == 0);
	CHECK(game.downNotices == 0);
	CHECK(game.self.revives == 0);  // no revive counted against the host's limit
}

TEST("downed: a down of ours that a script's essential meets (the old stuck down) is stood up at once, never bled out")
{
	// 0.20.2 inside DiMA's memory: our flag and the script's both on, a lethal hit was our down; 45 s on the bleed-out's
	// kill was refused (the script's essential) every KILL_RETRY and the player lay there until a load.
	Game game;
	auto now = Start();
	game.body.standUpFrames = 100000;
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, 1s);
	CHECK(game.self.Now() == Phase::kDown);
	game.body.keptEssential = true;
	game.Run(now, 1s);
	CHECK(game.keptUps == 1);
	CHECK(!game.body.down);
	game.Run(now, DownRules::BLEEDOUT_TIME + 10s);
	CHECK(!game.body.dead);
	CHECK(!game.body.down);
	CHECK(game.kills == 0);
	CHECK(game.self.Now() == Phase::kUp);
}

TEST("downed: bled out while a script's essential refuses the kill, the player is stood up, not left down")
{
	Game game;
	auto now = Start();
	game.body.killIgnored = true;
	game.body.standUpFrames = 100000;
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, DownRules::BLEEDOUT_TIME + 1s);
	CHECK(game.self.Now() == Phase::kBledOut);
	game.body.keptEssential = true;  // as the memory's own essential refuses the kill
	game.Run(now, 1s);
	CHECK(game.keptUps == 1);
	CHECK(!game.body.down);
	game.Run(now, 10s);
	CHECK(game.self.Now() == Phase::kUp);
	CHECK(!game.body.dead);
}

TEST("downed: stood up for a script's essential, a get-up that never takes is asked again, never turned into a kill")
{
	Game game;
	auto now = Start();
	game.body.keptEssential = true;
	game.body.standUpFrames = 100000;
	game.body.getUpIgnored = true;
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, DownRules::KEPT_DOWN_WAIT + DownRules::GET_UP_TIME + 30s);
	CHECK(game.keptUps == 1);
	CHECK(game.kills == 0);
	CHECK(!game.body.dead);
	CHECK(game.body.getUpsAsked >= 30);
	game.body.getUpIgnored = false;
	game.Run(now, 5s);
	CHECK(!game.body.down);
	CHECK(game.self.Now() == Phase::kUp);
}

TEST("downed: the memory's box at a script's essential down stops our wait as it stops the game's: No, and the game stands them up, not us")
{
	// DiMA's memory, unmodded (rig 2026-11-20): the box "Do you want to exit the simulation?" comes the moment the player is
	// down and stops the game; the game's own clock (10 s out of a fight) runs once No is answered, and it stands them up with
	// full health ~10 s after the No. 0.20.2 counted 20 s of real time from the down: with the box up 12 s it stood them up
	// first, with 30 % health.
	Game game;
	auto now = Start();
	game.body.keptEssential = true;
	game.body.standUpFrames = 100;  // the game's 10 s, counted only while it runs
	game.Run(now, 1s);
	game.body.LethalHit();
	game.paused = true;  // the box
	game.Run(now, 12s);
	CHECK(game.body.down);
	game.paused = false;  // No
	game.Run(now, 9s);
	CHECK(game.body.down);
	CHECK(game.keptUps == 0);
	game.Run(now, 2s);
	CHECK(!game.body.down);
	CHECK(game.body.fullHealth);  // the game's own stand-up, its own health
	CHECK(game.keptUps == 0);
	game.Run(now, 30s);
	CHECK(game.keptUps == 0);
	CHECK(game.body.trims == 0);
	CHECK(!game.body.dead);
}

TEST("downed: a script's essential down is never stood up by us while a menu stops the game, however long, nor in the seconds after it closes")
{
	// The memory's Yes: the box closes, and its script takes ~4 s of play to end the memory (a death, as unmodded). 0.20.2's
	// 20 s from the down, met in that second, stood the player up first and left them alive inside the memory.
	Game game;
	auto now = Start();
	game.body.keptEssential = true;
	game.body.standUpFrames = 100000;  // the game leaves them down
	game.Run(now, 1s);
	game.body.LethalHit();
	game.paused = true;
	game.Run(now, DownRules::KEPT_DOWN_WAIT + 60s);
	CHECK(game.keptUps == 0);
	CHECK(game.body.down);
	CHECK(game.body.getUpsAsked == 0);
	game.paused = false;  // Yes
	game.Run(now, 4s);
	CHECK(game.keptUps == 0);
	CHECK(game.body.getUpsAsked == 0);
	// The net: still down with the game running past its own time and the margin, stood up (and never killed).
	game.Run(now, DownRules::KEPT_DOWN_WAIT - 4s - 1s);
	CHECK(game.keptUps == 0);
	game.Run(now, 2s);
	CHECK(game.keptUps == 1);
	CHECK(!game.body.down);
	CHECK(game.kills == 0);
}

TEST("downed: a script's essential down waits out the game's own time from its settings, and the margin, before we stand them up")
{
	Game game;
	auto now = Start();
	game.gameDownTime = 30s;  // a mod or setgs made the game's down longer
	game.body.keptEssential = true;
	game.body.standUpFrames = 100000;
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, 30s + DownRules::KEPT_DOWN_MARGIN - 1s);
	CHECK(game.keptUps == 0);
	game.paused = true;  // the pause menu between: not counted
	game.Run(now, 10s);
	CHECK(game.keptUps == 0);
	game.paused = false;
	game.Run(now, 2s);
	CHECK(game.keptUps == 1);
	CHECK(!game.body.down);
}

TEST("downed: alone, a script's essential down is the game's alone, however long it lasts")
{
	Game game;
	auto now = Start();
	game.withFriends = false;
	game.body.keptEssential = true;
	game.body.standUpFrames = 100000;
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, DownRules::KEPT_DOWN_WAIT + 5s);
	CHECK(game.body.down);
	CHECK(game.keptUps == 0);
	CHECK(game.kills == 0);
}

TEST("downed: giving up bleeds out at once")
{
	Game game;
	auto now = Start();
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, 2s);
	game.self.GiveUp();
	game.Run(now, 1s);
	CHECK(game.kills == 1);
	CHECK(game.body.dead);
	CHECK(game.downNotices == 1);
}

TEST("downed: the last friend leaving does not kill: the player bleeds out on the clock, and a friend back before then can still help")
{
	{
		Game game;
		auto now = Start();
		game.Run(now, 1s);
		game.body.LethalHit();
		game.Run(now, 2s);
		game.withFriends = false;
		game.Run(now, 10s);
		CHECK(game.kills == 0);
		CHECK(game.self.IsDown());
		CHECK(game.body.essential);
		game.withFriends = true;
		REQUIRE(game.Revived(now));
		game.Run(now, 5s);
		CHECK(game.kills == 0);
		CHECK(game.self.Now() == Phase::kUp);
	}
	{
		Game game;
		auto now = Start();
		game.Run(now, 1s);
		game.body.LethalHit();
		game.Run(now, 2s);
		game.withFriends = false;
		game.Run(now, DownRules::BLEEDOUT_TIME - 5s);
		CHECK(game.kills == 0);
		game.Run(now, 10s);
		CHECK(game.kills == 1);
	}
}

// ---- everybody down ----------------------------------------------------------------------------------
TEST("downed: with every friend down too, the down ends after 2 s as a bleed-out does, once")
{
	// Nobody could come, and everybody lay there for the rest of the 45 s.
	Game game;
	auto now = Start();
	game.Run(now, 1s);
	game.nobodyLeft = true;  // the friend is down already
	game.Run(now, 10s);
	CHECK(game.kills == 0);  // up: nothing to end
	game.body.LethalHit();
	game.Run(now, DownRules::EVERYBODY_DOWN);
	CHECK(game.self.Now() == Phase::kDown);
	CHECK(game.kills == 0);
	game.Run(now, 1s);
	CHECK(game.kills == 1);
	CHECK(game.body.dead);
	CHECK(game.everybodyNotices == 1);
	CHECK(game.self.bleedOuts == 1);
	CHECK(game.self.everybodyDowns == 1);
	CHECK(game.reminders.empty());
	game.Run(now, 10s);  // the death screen: nothing more
	CHECK(game.kills == 1);
	CHECK(game.everybodyNotices == 1);
	CHECK(game.downNotices == 1);

	// The save that loads after the death is a fresh start, and the next down's wait is its own.
	game.body = {};
	CHECK(!game.self.Loaded(false, now));
	game.nobodyLeft = false;
	game.Run(now, 1s);
	CHECK(game.self.Now() == Phase::kUp);
	game.nobodyLeft = true;
	game.body.LethalHit();
	game.Run(now, DownRules::EVERYBODY_DOWN);
	CHECK(game.kills == 1);
}

TEST("downed: the last one down is told at once that everybody is, once, and nothing of help")
{
	// "Everybody is down." waited on the HUD behind the two lines about help until the save loaded.
	Game game;
	auto now = Start();
	game.Run(now, 1s);
	game.nobodyLeft = true;
	game.Run(now, 1s);
	CHECK(game.toldEverybody == 0);  // up
	game.body.LethalHit();
	const auto step = game.Frame(now);
	CHECK(step.wentDown);  // the autosave and the log are a down's as ever
	CHECK(step.tellEverybody);
	CHECK(!step.tellHelp);
	now += FRAME;
	game.Run(now, 5s);
	CHECK(game.kills == 1);
	CHECK(game.toldEverybody == 1);
	CHECK(game.toldHelp == 0);

	// The next down is told its own.
	game.body = {};
	game.self.Loaded(false, now);
	game.nobodyLeft = false;
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, 1s);
	CHECK(game.toldHelp == 1);
	CHECK(game.toldEverybody == 1);
}

TEST("downed: the first one down is told of help at once, and that everybody is down as it ends")
{
	Game game;
	auto now = Start();
	game.Run(now, 1s);
	game.body.LethalHit();
	const auto step = game.Frame(now);
	CHECK(step.tellHelp);
	CHECK(!step.tellEverybody);
	now += FRAME;
	game.Run(now, 5s);
	game.nobodyLeft = true;
	game.Run(now, DownRules::EVERYBODY_DOWN);
	CHECK(game.toldEverybody == 0);  // the wait isn't over: somebody may be up again
	game.Run(now, 1s);
	CHECK(game.kills == 1);
	CHECK(game.toldEverybody == 1);
	CHECK(game.toldHelp == 1);
}

TEST("downed: the last one down is told of help once somebody can help after all, and of everybody again only as it ends")
{
	Game game;
	auto now = Start();
	game.Run(now, 1s);
	game.nobodyLeft = true;
	game.body.LethalHit();
	game.Run(now, 1s);
	CHECK(game.toldHelp == 0);
	game.nobodyLeft = false;  // stale news, or somebody joined
	const auto step = game.Frame(now);
	CHECK(step.tellHelp);
	CHECK(!step.wentDown);  // no second autosave
	CHECK(game.self.BleedOutSecondsLeft(now) < 45);
	now += FRAME;
	game.Run(now, 10s);
	CHECK(game.kills == 0);
	CHECK(game.toldHelp == 1);
	CHECK(game.toldEverybody == 1);
	game.nobodyLeft = true;
	game.Run(now, 3s);
	CHECK(game.kills == 1);
	CHECK(game.toldEverybody == 2);
	CHECK(game.toldHelp == 1);

	// The bleed-out's time ran out in a menu: too late for the lines about help.
	Game late;
	now = Start();
	late.Run(now, 1s);
	late.nobodyLeft = true;
	late.body.LethalHit();
	late.Run(now, 1s);
	late.paused = true;
	now += DownRules::BLEEDOUT_TIME;
	late.nobodyLeft = false;
	late.Frame(now);
	CHECK(late.kills == 1);
	CHECK(late.toldHelp == 0);
}

TEST("downed: alone in the session, or with revive off, a lethal hit is a death and neither line is said")
{
	CHECK(!DownRules::NobodyLeft({}));  // the last friend left: not everybody down
	for (const bool alone : { true, false }) {
		Game game;
		auto now = Start();
		game.withFriends = !alone;
		game.nobodyLeft = true;
		if (!alone) {
			game.self.SetRules({ .revive = false });
		}
		game.Run(now, 1s);
		game.body.LethalHit();
		game.Run(now, 5s);
		CHECK(game.body.dead);
		CHECK(game.toldHelp == 0);
		CHECK(game.toldEverybody == 0);
	}
}

TEST("downed: a friend who can help again within the 2 s starts the wait over, and their help still counts")
{
	Game game;
	auto now = Start();
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, 5s);
	game.nobodyLeft = true;
	game.Run(now, 1900ms);
	game.nobodyLeft = false;  // up at 1.9 s
	game.Run(now, FRAME);
	game.nobodyLeft = true;  // and down again
	game.Run(now, 1900ms);
	CHECK(game.kills == 0);
	CHECK(game.self.Now() == Phase::kDown);
	game.nobodyLeft = false;
	CHECK(game.Revived(now));
	game.nobodyLeft = true;  // the helper goes down as we get up: the help-up is ours all the same
	game.Run(now, 10s);
	CHECK(game.kills == 0);
	CHECK(game.self.Now() == Phase::kUp);
	CHECK(!game.body.down);

	// Down again with the friend still down: 2 s of its own.
	game.body.LethalHit();
	game.Run(now, 1500ms);
	CHECK(game.kills == 0);
	game.Run(now, 1s);
	CHECK(game.kills == 1);
}

TEST("downed: help that arrives while the helper goes down is not cut off")
{
	// The helper was hit as their 2 s were done: they are down before their help-up is here.
	Game game;
	auto now = Start();
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, 3s);
	game.nobodyLeft = true;
	game.Run(now, 1500ms);
	CHECK(game.Revived(now));
	game.Run(now, 10s);
	CHECK(game.self.Now() == Phase::kUp);
	CHECK(game.kills == 0);
	CHECK(game.everybodyNotices == 0);
}

TEST("downed: the wait for everybody down stands still in a menu, and a game that hung doesn't end it")
{
	Game game;
	auto now = Start();
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, 1s);
	game.nobodyLeft = true;
	game.Run(now, 1s);
	game.paused = true;
	game.Run(now, 10s);
	CHECK(game.kills == 0);
	game.paused = false;
	game.Run(now, 500ms);
	CHECK(game.kills == 0);
	game.Run(now, 1s);  // the second goes on where it stood
	CHECK(game.kills == 1);

	// One frame that took 5 s: what the friends did meanwhile isn't read yet.
	Game hung;
	now = Start();
	hung.Run(now, 1s);
	hung.nobodyLeft = true;
	hung.body.LethalHit();
	hung.Run(now, 500ms);
	now += 5s;
	hung.Run(now, FRAME);
	CHECK(hung.kills == 0);
	hung.Run(now, 2s);
	CHECK(hung.kills == 1);

	// In the menu, the bleed-out's own time runs on as ever.
	Game menu;
	now = Start();
	menu.Run(now, 1s);
	menu.nobodyLeft = true;
	menu.body.LethalHit();
	menu.Run(now, 1s);
	menu.paused = true;
	menu.Run(now, DownRules::BLEEDOUT_TIME + 1s);
	CHECK(menu.self.bleedOuts == 1);
	CHECK(menu.everybodyNotices == 0);
}

TEST("downed: a kill for everybody down that does not take is tried again, and never puts the player down again")
{
	Game game;
	game.body.killIgnored = true;
	game.body.standUpFrames = 1000;  // the game leaves them on the ground
	auto now = Start();
	game.Run(now, 1s);
	game.nobodyLeft = true;
	game.body.LethalHit();
	game.Run(now, DownRules::EVERYBODY_DOWN + 500ms);
	CHECK(game.kills == 1);
	CHECK(game.self.Now() == Phase::kBledOut);
	game.Run(now, DownRules::KILL_RETRY + FRAME);
	CHECK(game.kills == 2);
	game.nobodyLeft = false;  // a friend is back: too late for this one
	game.body.killIgnored = false;
	game.Run(now, DownRules::KILL_RETRY + 1s);
	CHECK(game.body.dead);
	CHECK(game.downNotices == 1);
	CHECK(game.everybodyNotices == 1);
	CHECK(game.self.bleedOuts == 1);
}

TEST("downed: everybody down ends no down a script's essential keeps, and none while the game has the player up")
{
	Game memory;
	memory.body.keptEssential = true;
	auto now = Start();
	memory.Run(now, 1s);
	memory.nobodyLeft = true;
	memory.body.LethalHit();
	memory.Run(now, 30s);
	CHECK(memory.kills == 0);
	CHECK(memory.everybodyNotices == 0);

	// The game keeps them up while they wait: no time on the ground, so none toward the end.
	Game up;
	up.body.putDownIgnored = true;
	now = Start();
	up.Run(now, 1s);
	up.body.LethalHit();
	up.Run(now, 1s);
	up.nobodyLeft = true;
	up.body.Up(true);
	up.Run(now, 10s);
	CHECK(up.kills == 0);
	CHECK(up.self.Now() == Phase::kUp);

	// ... and put down again after 3 s of that, they have their 2 s on the ground.
	Game again;
	again.body.putDownIgnored = true;
	now = Start();
	again.Run(now, 1s);
	again.body.LethalHit();
	again.Run(now, 1s);
	again.nobodyLeft = true;
	again.body.Up(true);
	again.Run(now, 3s);
	again.body.putDownIgnored = false;
	again.Run(now, 1s);
	CHECK(again.body.down);
	CHECK(again.kills == 0);
	again.Run(now, 2s);
	CHECK(again.kills == 1);
}

TEST("downed: who can still help: up anywhere, loading, or not heard since a load; nobody left takes a friend, and all of them down or dead")
{
	using Seen = DownRules::FriendSeen;
	const Seen up{ .health = 1 };
	const Seen down{ .downed = true, .health = 40 };
	const Seen dead{ .health = 0 };
	const Seen loading{ .health = 0, .loading = true, .told = false };
	const Seen loaded{ .health = 0, .told = false };  // back from the load a death made, that death their last word
	const auto left = [](std::vector<Seen> a_friends) { return DownRules::NobodyLeft(a_friends); };
	CHECK(!left({}));  // alone: the bleed-out's own time, for a friend who comes back
	CHECK(!left({ up }));
	CHECK(!left({ Seen{} }));
	CHECK(left({ down }));
	CHECK(left({ dead }));
	CHECK(left({ down, dead }));
	CHECK(left({ dead, down, down }));
	CHECK(!left({ loading }));
	CHECK(!left({ loaded }));
	CHECK(!left({ Seen{ .downed = true, .loading = true } }));
	for (const auto& able : { up, loading, loaded }) {
		CHECK(!left({ able, down }));
		CHECK(!left({ down, able }));
		CHECK(!left({ dead, able, down }));
	}
}

TEST("downed: a player the game has down for a script is told to friends as hurt, not as dead")
{
	// Told dead, a friend in DiMA's memory would have ended the others' downs, and "died" was said of them.
	const auto told = DownRules::StatusHealth(true, true, 0.0f, 100.0f);
	CHECK(told > 0);
	CHECK(DownRules::CanStillHelp({ .downed = false, .health = told }));
	CHECK(!DownRules::CanStillHelp({ .downed = false, .health = DownRules::StatusHealth(true, false, 0.0f, 100.0f) }));
	const auto root = SourceTree::Root();
	REQUIRE(root);
	CHECK(SourceTree::Read(*root / "src" / "game" / "Party.cpp").find("Downed::IsDown() || Downed::DownForScript()") != std::string::npos);
}

TEST("downed: giving up while being helped up is ignored")
{
	Game game;
	auto now = Start();
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, 1s);
	game.Revived(now);
	game.self.GiveUp();
	game.Run(now, 5s);
	CHECK(game.kills == 0);
	CHECK(game.self.Now() == Phase::kUp);
}

TEST("downed: helped, but the game never stands the player up: they die after GET_UP_TIME, and stay dead")
{
	Game game;
	auto now = Start();
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, 1s);
	game.Revived(now);
	game.body.standUpFrames = 100000;
	game.body.getUpIgnored = true;  // nor our stand-up
	game.Run(now, DownRules::GET_UP_TIME - 1s);
	CHECK(game.kills == 0);
	CHECK(game.body.essential);  // essential until they stand, even after a save cleared it
	game.Run(now, 2s);
	CHECK(game.kills == 1);
	game.Run(now, 5s);
	CHECK(game.body.dead);
	CHECK(game.downNotices == 1);
}

TEST("downed: helped, then the pause menu for a minute: the player is not killed, and stands up after it")
{
	// The game stands nobody up while paused; the get-up clock ran on, and the player was killed in the menu.
	Game game;
	auto now = Start();
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, 1s);
	game.paused = true;  // the help-up comes while our game is in the menu
	REQUIRE(game.Revived(now));
	game.Run(now, 60s);
	CHECK(game.kills == 0);
	CHECK(game.self.Now() == Phase::kGettingUp);
	CHECK(game.body.down);
	game.paused = false;
	game.Run(now, 5s);
	CHECK(game.kills == 0);
	CHECK(game.self.Now() == Phase::kUp);
	CHECK(!game.body.down);
	CHECK(game.body.trims == 1);
}

TEST("downed: helped and never stood up, with a pause in between: only the time out of the menu counts toward GET_UP_TIME")
{
	Game game;
	auto now = Start();
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, 1s);
	game.body.standUpFrames = 100000;
	game.body.getUpIgnored = true;
	REQUIRE(game.Revived(now));
	game.Run(now, 5s);
	game.paused = true;
	game.Run(now, DownRules::GET_UP_TIME * 3);
	game.paused = false;
	game.Run(now, DownRules::GET_UP_TIME - 5s - 1s);
	CHECK(game.kills == 0);
	game.Run(now, 2s);
	CHECK(game.kills == 1);
	game.Run(now, 5s);
	CHECK(game.body.dead);
}

TEST("downed: down and waiting for help, the pause menu does not stop the bleed-out (friends' time goes on)")
{
	Game game;
	auto now = Start();
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, 1s);
	game.paused = true;
	game.Run(now, DownRules::BLEEDOUT_TIME);
	CHECK(game.kills == 1);
	CHECK(game.self.Now() == Phase::kBledOut);
	game.paused = false;
	game.Run(now, 3s);
	CHECK(game.body.dead);
}

TEST("downed: a save cleared the flags while down; they are set again next frame")
{
	Game game;
	auto now = Start();
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, 1s);
	game.body.essential = false;  // Downed::OnBeforeSave
	game.body.stayDown = false;
	game.Frame(now);
	CHECK(game.body.essential);
	CHECK(game.body.stayDown);
	CHECK(game.self.Now() == Phase::kDown);
}

TEST("downed: the game standing the player up while they wait for help puts them down again, and a friend can still help")
{
	// Seen 2026-10-19: downed in a pile of clutter, the host was stood up by the game, and their revive state was lost.
	Game game;
	auto now = Start();
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, 5s);
	game.body.StoodUpByGame();
	game.Frame(now);
	now += FRAME;
	CHECK(game.stoodUp == 1);
	CHECK(game.body.putDowns == 1);
	CHECK(game.body.down);  // put down again
	CHECK(game.body.stayDown);
	CHECK(game.self.Now() == Phase::kDown);
	CHECK(game.self.WaitsForHelp());
	game.Frame(now);
	now += FRAME;
	CHECK(game.backDown == 1);
	CHECK(game.downNotices == 1);  // the same down: no second "You're down!"
	CHECK(game.self.downs == 1);
	CHECK(game.self.standUps == 1);

	REQUIRE(game.Revived(now));
	game.Run(now, 5s);
	CHECK(game.self.Now() == Phase::kUp);
	CHECK(game.body.trims == 1);
	CHECK(game.kills == 0);
}

TEST("downed: stood up again and again while down, the bleed-out time runs on from the first down")
{
	Game game;
	auto now = Start();
	game.Run(now, 1s);
	game.body.LethalHit();
	const auto downAt = now;
	for (int frame = 0; now - downAt < DownRules::BLEEDOUT_TIME + 3s; ++frame) {
		if (frame % 10 == 5) {
			game.body.StoodUpByGame();  // every second, a pile of clutter jostling the player
		}
		game.Frame(now);
		now += FRAME;
	}
	CHECK(game.self.standUps >= 40);
	CHECK(game.self.bleedOuts == 1);
	CHECK(game.body.dead);
	CHECK(game.self.revives == 0);
	CHECK(game.downNotices == 1);
	CHECK(game.stayedUp == 0);
}

TEST("downed: a put-down the game never takes is tried every half second, and after 5 s the player is left up")
{
	Game game;
	auto now = Start();
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, 2s);
	game.body.putDownIgnored = true;
	game.body.StoodUpByGame();
	game.Run(now, DownRules::PUT_DOWN_GIVE_UP + 1s);
	CHECK(game.stayedUp == 1);
	CHECK(game.body.putDowns == 10);  // 5 s, every 500 ms
	CHECK(game.self.Now() == Phase::kUp);
	CHECK(!game.self.WaitsForHelp());
	CHECK(!game.body.stayDown);
	CHECK(!game.body.dead);
	CHECK(game.kills == 0);
	// Up again: a lethal hit knocks them down as usual.
	game.body.putDownIgnored = false;
	game.body.LethalHit();
	game.Run(now, 1s);
	CHECK(game.self.Now() == Phase::kDown);
	CHECK(game.downNotices == 2);
}

TEST("downed: stood up as the last friend leaves, the player is left up, not killed")
{
	Game game;
	auto now = Start();
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, 2s);
	game.withFriends = false;
	game.body.StoodUpByGame();
	game.Run(now, 2s);
	CHECK(game.self.Now() == Phase::kUp);
	CHECK(game.body.putDowns == 0);
	CHECK(!game.body.dead);
	CHECK(game.kills == 0);
}

TEST("downed: dying for a moment while down is waited out, with no put-down and no second down")
{
	Game game;
	auto now = Start();
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, 2s);
	game.body.down = false;  // a hit the game is still turning into a down
	game.body.dead = true;
	game.Run(now, 1s);
	CHECK(game.body.putDowns == 0);
	CHECK(game.self.Now() == Phase::kDown);
	game.body.dead = false;
	game.body.down = true;
	game.Run(now, 1s);
	CHECK(game.self.Now() == Phase::kDown);
	CHECK(game.downNotices == 1);
	CHECK(game.backDown == 1);
}

TEST("downed: a real death while down is up (dead) after the wait, and the next life starts over")
{
	Game game;
	auto now = Start();
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, 2s);
	game.body.down = false;
	game.body.dead = true;
	game.Run(now, DownRules::PUT_DOWN_GIVE_UP + 1s);
	CHECK(game.self.Now() == Phase::kUp);
	CHECK(game.body.putDowns == 0);
	CHECK(!game.self.IsDown());
}

TEST("downed: a save loaded with the player down stands them up as if helped")
{
	Game game;
	auto now = Start();
	game.body.down = true;
	CHECK(game.self.Loaded(true, now));
	game.body.essential = true;  // as Downed::OnGameLoaded does
	game.Run(now, 5s);
	CHECK(game.self.Now() == Phase::kUp);
	CHECK(game.kills == 0);
	CHECK(game.downNotices == 0);
}

TEST("downed: with god mode on the player is never down, and friends are never told so")
{
	Game game;
	game.body.god = true;
	auto now = Start();
	for (int i = 0; i < 50; ++i) {
		game.body.LethalHit();
		game.Frame(now);
		now += FRAME;
	}
	CHECK(game.self.Now() == Phase::kUp);
	CHECK(!game.self.IsDown());
	CHECK(!game.self.WaitsForHelp());
	CHECK(game.downNotices == 0);
}

TEST("downed: alone, the character is not essential and a lethal hit kills")
{
	Game game;
	game.withFriends = false;
	auto now = Start();
	game.Run(now, 1s);
	CHECK(!game.body.essential);
	game.body.LethalHit();
	game.Run(now, 1s);
	CHECK(game.body.dead);
	CHECK(game.self.Now() == Phase::kUp);
	CHECK(game.downNotices == 0);
}

// ---- helping a friend up -------------------------------------------------------------------------------

TEST("downed: helping takes 2 s within range, starts over on stepping away, and waits before helping again")
{
	DownRules::Helper helper;
	auto              now = Start();
	helper.SetFriendDown(7, true);
	const std::vector<DownRules::Helper::Near> close{ { 7, 100.0f } };
	const std::vector<DownRules::Helper::Near> far{ { 7, DownRules::HELP_RANGE + 1.0f } };

	CHECK(helper.Frame(true, far, now).started == 0);
	CHECK(helper.Frame(true, close, now).started == 7);
	now += 1500ms;
	CHECK(helper.Frame(true, close, now).helped == 0);
	CHECK(helper.Frame(true, far, now).started == 0);  // stepped away: starts over
	now += 100ms;
	CHECK(helper.Frame(true, close, now).started == 7);
	now += 1900ms;
	CHECK(helper.Frame(true, close, now).helped == 0);
	now += 100ms;
	CHECK(helper.Frame(true, close, now).helped == 7);
	// Still told they are down (their next status is on its way): not helped again for a while.
	for (int i = 0; i < 40; ++i) {
		now += FRAME;
		CHECK(helper.Frame(true, close, now).helped == 0);
	}
	CHECK(helper.helped == 1);
}

TEST("downed: a helper who is down, dead or alone does not help, and their time next to a friend does not count")
{
	DownRules::Helper helper;
	auto              now = Start();
	helper.SetFriendDown(7, true);
	const std::vector<DownRules::Helper::Near> close{ { 7, 50.0f } };
	CHECK(helper.Frame(true, close, now).started == 7);
	now += 1s;
	for (int i = 0; i < 30; ++i) {
		now += FRAME;
		CHECK(helper.Frame(false, close, now).helped == 0);
	}
	// Able again: the 2 s start over.
	CHECK(helper.Frame(true, close, now).started == 7);
	now += 1s;
	CHECK(helper.Frame(true, close, now).helped == 0);
	now += 1s;
	CHECK(helper.Frame(true, close, now).helped == 7);
}

TEST("downed: a friend who is up, or has left, is not helped")
{
	DownRules::Helper helper;
	auto              now = Start();
	const std::vector<DownRules::Helper::Near> close{ { 7, 50.0f }, { 8, 60.0f } };
	helper.SetFriendDown(7, true);
	helper.SetFriendDown(7, false);
	helper.SetFriendDown(8, true);
	helper.Left(8);
	for (int i = 0; i < 50; ++i) {
		now += FRAME;
		const auto step = helper.Frame(true, close, now);
		CHECK(step.started == 0);
		CHECK(step.helped == 0);
	}
	CHECK(helper.FriendsDown() == 0);
}

// ---- a friend's stand-in --------------------------------------------------------------------------------

TEST("downed: a friend's stand-in that something here put down is replaced, whatever its friend is doing")
{
	using DownRules::StandInBroken;
	CHECK(!StandInBroken(0, false, false));  // alive
	CHECK(StandInBroken(DownRules::LIFE_ESSENTIAL_DOWN, false, false));
	CHECK(StandInBroken(DownRules::LIFE_BLEEDOUT, false, false));
	CHECK(StandInBroken(1, true, false));  // dying
	CHECK(StandInBroken(2, true, false));  // dead
	CHECK(StandInBroken(0, false, true));  // switched off
	CHECK(!StandInBroken(4, false, false));
}

// ---- two games through the server ----------------------------------------------------------------------

namespace
{
	// One player's whole side of it: their game (as above), what they tell the session, and what they read
	// from it, as Party and Downed do.
	struct Player
	{
		Sim::Client& client;
		Game         game;
		float        x = 0.0f;
		std::size_t  revivesRead = 0;
		int          helpedUp = 0;  // "You helped ... up"
		std::optional<Protocol::PlayerStatus> told;  // the last status sent
		std::map<std::uint32_t, Protocol::PlayerStatus> read;  // friends' statuses, as Party::ApplyStatus keeps them
		std::vector<DownRules::FriendNews>               news;  // what we were told of friends: down, died, back up

		// As Party::SampleStatus, from the game's IsDead, which is true while down and getting up as well.
		Protocol::PlayerStatus Status() const
		{
			Protocol::PlayerStatus status;
			status.health = DownRules::StatusHealth(game.body.dead || game.body.down, game.self.IsDown(), 50.0f, 100.0f);
			status.level = 10;
			status.downed = game.self.WaitsForHelp();
			return status;
		}

		[[nodiscard]] int Heard(DownRules::FriendNews a_news) const
		{
			return static_cast<int>(std::ranges::count(news, a_news));
		}
	};

	// A frame in both games, then the session settles and each reads what came: friends' statuses (Party::
	// ApplyStatus), and help-ups (Session's kRevived to Downed::ApplyRevive).
	void Tick(Sim::Session& a_session, std::span<Player*> a_players, Clock::time_point a_now)
	{
		for (const auto player : a_players) {
			std::vector<DownRules::FriendSeen> friends;
			for (const auto& [id, seen] : player->client.Friends()) {
				friends.push_back(seen.status ? DownRules::FriendSeen{ .downed = seen.status->downed, .health = seen.status->health } : DownRules::FriendSeen{ .told = false });
			}
			player->game.nobodyLeft = DownRules::NobodyLeft(friends);
			player->game.Frame(a_now);
			const auto status = player->Status();
			if (player->told != status) {
				player->told = status;
				player->client.Status(status);
			}
			std::vector<DownRules::Helper::Near> near;
			for (const auto other : a_players) {
				if (other != player) {
					near.push_back({ other->client.Id(), std::abs(other->x - player->x) });
				}
			}
			const bool able = player->game.withFriends && player->game.self.Now() == Phase::kUp && !player->game.body.dead;
			if (const auto helped = player->game.helper.Frame(able, near, a_now).helped) {
				player->client.Revive(helped);
				++player->helpedUp;
			}
		}
		a_session.Settle();
		for (const auto player : a_players) {
			for (const auto& [id, seen] : player->client.Friends()) {
				if (seen.status) {
					player->game.helper.SetFriendDown(id, seen.status->downed);
					if (const auto before = player->read.find(id); before != player->read.end()) {
						const auto news = DownRules::ReadFriendStatus(before->second.downed, before->second.health, seen.status->downed, seen.status->health);
						if (news != DownRules::FriendNews::kNone) {
							player->news.push_back(news);
						}
					}
					player->read[id] = *seen.status;
				}
			}
			const auto& revivedBy = player->client.RevivedBy();
			for (; player->revivesRead < revivedBy.size(); ++player->revivesRead) {
				player->game.Revived(a_now);
			}
		}
	}

	void Play(Sim::Session& a_session, std::span<Player*> a_players, Clock::time_point& a_now, Clock::duration a_for)
	{
		for (const auto end = a_now + a_for; a_now < end; a_now += 250ms) {
			Tick(a_session, a_players, a_now);
		}
	}
}

TEST("downed: through the server, a friend next to the downed host helps them up once, and the host stands up")
{
	Sim::Session s;
	Player       host{ s.Host() };
	Player       vm{ s.Player("VM") };
	REQUIRE(host.client.Join());
	REQUIRE(vm.client.Join());
	std::array<Player*, 2> players{ &host, &vm };
	auto                   now = Start();
	host.x = 0.0f;
	vm.x = 100.0f;  // right next to them
	Play(s, players, now, 1s);

	host.game.body.LethalHit();
	Play(s, players, now, 1s);
	REQUIRE(vm.client.FriendById(host.client.Id())->status);
	CHECK(vm.client.FriendById(host.client.Id())->status->downed);

	// The friend stays next to them while the game takes its time standing the host up: one help.
	Play(s, players, now, 15s);
	CHECK(vm.helpedUp == 1);
	CHECK(host.revivesRead == 1);
	CHECK(host.game.self.revives == 1);
	CHECK(host.game.self.Now() == Phase::kUp);
	CHECK(!host.game.body.down);
	CHECK(!host.game.body.dead);
	CHECK(!vm.client.FriendById(host.client.Id())->status->downed);
	CHECK(host.game.kills == 0);
	// Helped and still on the ground, the host was told to the friend as no longer down with no health (the game
	// says dead while down): the friend read "Host died", and "is back up" never came.
	CHECK(vm.Heard(DownRules::FriendNews::kDown) == 1);
	CHECK(vm.Heard(DownRules::FriendNews::kDied) == 0);
	CHECK(vm.Heard(DownRules::FriendNews::kBackUp) == 1);

	// Down again later: helped again.
	host.game.body.LethalHit();
	Play(s, players, now, 15s);
	CHECK(vm.helpedUp == 2);
	CHECK(host.game.self.revives == 2);
	CHECK(host.game.self.Now() == Phase::kUp);
	CHECK(vm.Heard(DownRules::FriendNews::kDown) == 2);
	CHECK(vm.Heard(DownRules::FriendNews::kDied) == 0);
	CHECK(vm.Heard(DownRules::FriendNews::kBackUp) == 2);
	CHECK(vm.client.FriendById(host.client.Id())->status->health > 0);
}

TEST("downed: through the server, a downed host nobody reaches bleeds out once and stays dead; the friend fighting with god mode on is never shown down")
{
	Sim::Session s;
	Player       host{ s.Host() };
	Player       vm{ s.Player("VM") };
	REQUIRE(host.client.Join());
	REQUIRE(vm.client.Join());
	std::array<Player*, 2> players{ &host, &vm };
	auto                   now = Start();
	host.x = 0.0f;
	vm.x = 2000.0f;
	vm.game.body.god = true;
	Play(s, players, now, 1s);

	host.game.body.LethalHit();
	for (auto end = now + DownRules::BLEEDOUT_TIME + 10s; now < end; now += 250ms) {
		vm.game.body.LethalHit();  // the fight goes on around the friend
		Tick(s, players, now);
	}
	CHECK(host.game.body.dead);
	CHECK(host.game.downNotices == 1);
	CHECK(host.game.kills == 1);
	CHECK(vm.helpedUp == 0);
	CHECK(!host.client.FriendById(vm.client.Id())->status->downed);
	CHECK(!vm.game.self.IsDown());
	CHECK(vm.client.FriendById(host.client.Id())->status->health == 0);
	CHECK(!vm.client.FriendById(host.client.Id())->status->downed);
	CHECK(vm.Heard(DownRules::FriendNews::kDown) == 1);
	CHECK(vm.Heard(DownRules::FriendNews::kDied) == 1);
	CHECK(vm.Heard(DownRules::FriendNews::kBackUp) == 0);
	CHECK(host.news.empty());  // the friend with god mode on: nothing to tell
}

TEST("downed: through the server, two friends next to the downed host: only one help-up stands them up")
{
	Sim::Session s;
	Player       host{ s.Host() };
	Player       bob{ s.Player("Bob") };
	Player       carol{ s.Player("Carol") };
	REQUIRE(host.client.Join());
	REQUIRE(bob.client.Join());
	REQUIRE(carol.client.Join());
	std::array<Player*, 3> players{ &host, &bob, &carol };
	auto                   now = Start();
	bob.x = 80.0f;
	carol.x = -80.0f;
	Play(s, players, now, 1s);

	host.game.body.LethalHit();
	Play(s, players, now, 12s);
	CHECK(bob.helpedUp + carol.helpedUp >= 1);
	CHECK(bob.helpedUp + carol.helpedUp <= 2);  // both may finish in the same frame
	CHECK(host.game.self.revives == 1);
	CHECK(host.game.self.Now() == Phase::kUp);
	CHECK(host.game.body.trims == 1);
}

TEST("downed: through the server, both down end within seconds of each other, and one of them up again helps the other")
{
	Sim::Session s;
	Player       host{ s.Host() };
	Player       vm{ s.Player("VM") };
	REQUIRE(host.client.Join());
	REQUIRE(vm.client.Join());
	std::array<Player*, 2> players{ &host, &vm };
	auto                   now = Start();
	vm.x = 5000.0f;
	Play(s, players, now, 1s);
	host.game.body.LethalHit();
	Play(s, players, now, 10s);
	CHECK(host.game.kills == 0);  // the friend is far off, but on their feet
	vm.game.body.LethalHit();
	Play(s, players, now, 5s);
	CHECK(host.game.body.dead);
	CHECK(vm.game.body.dead);
	CHECK(host.game.everybodyNotices == 1);
	CHECK(vm.game.everybodyNotices == 1);
	CHECK(host.game.toldHelp == 1);  // the first one down: help, then that everybody is down
	CHECK(host.game.toldEverybody == 1);
	CHECK(vm.game.toldHelp == 0);  // the last: only that
	CHECK(vm.game.toldEverybody == 1);
	CHECK(host.game.kills == 1);
	CHECK(vm.game.kills == 1);

	// Each loads its own save: both up, and a down alone waits for help again.
	for (const auto player : players) {
		player->game.body = {};
		player->game.self.Loaded(false, now);
	}
	vm.x = 0.0f;
	Play(s, players, now, 1s);
	host.game.body.LethalHit();
	Play(s, players, now, 10s);
	CHECK(host.game.self.Now() == Phase::kUp);
	CHECK(vm.helpedUp == 1);
	CHECK(host.game.kills == 1);
}

TEST("downed: through the server, three players: one on their feet keeps the others' downs going; dead or down, nobody does")
{
	Sim::Session s;
	Player       host{ s.Host() };
	Player       ben{ s.Player("Ben") };
	Player       cat{ s.Player("Cat") };
	REQUIRE(host.client.Join());
	REQUIRE(ben.client.Join());
	REQUIRE(cat.client.Join());
	std::array<Player*, 3> players{ &host, &ben, &cat };
	auto                   now = Start();
	ben.x = 5000.0f;
	cat.x = 10000.0f;
	Play(s, players, now, 1s);
	host.game.body.LethalHit();
	ben.game.body.LethalHit();
	Play(s, players, now, 10s);
	CHECK(host.game.kills == 0);
	CHECK(ben.game.kills == 0);
	cat.game.body.dead = true;  // out of revives: a real death
	Play(s, players, now, 5s);
	CHECK(host.game.everybodyNotices == 1);
	CHECK(ben.game.everybodyNotices == 1);
	CHECK(cat.game.everybodyNotices == 0);
	CHECK(host.game.body.dead);
	CHECK(ben.game.body.dead);
}

TEST("downed: a character down is not dead, though the game's IsDead says so; dying and dead are")
{
	CHECK(!DownRules::Dead(DownRules::LIFE_ESSENTIAL_DOWN, true));
	CHECK(!DownRules::Dead(DownRules::LIFE_BLEEDOUT, true));
	CHECK(DownRules::Dead(DownRules::LIFE_DYING, false));
	CHECK(DownRules::Dead(DownRules::LIFE_DEAD, false));
	CHECK(DownRules::Dead(0, true));
	CHECK(!DownRules::Dead(0, false));
}

// ---- the host's rules ----------------------------------------------------------------------------------

namespace
{
	// Down, helped up after a moment, and standing again.
	void DownAndUp(Game& a_game, Clock::time_point& a_now)
	{
		a_game.body.LethalHit();
		a_game.Run(a_now, 1s);
		REQUIRE(a_game.self.Now() == Phase::kDown);
		REQUIRE(a_game.Revived(a_now));
		a_game.Run(a_now, 5s);
		REQUIRE(a_game.self.Now() == Phase::kUp);
	}
}

TEST("downed rules: the session's defaults are the times and health every session had before there were rules")
{
	const auto rules = DownRules::Rules::From(Protocol::SessionRules{});
	CHECK(rules.revive);
	CHECK(rules.bleedOut == DownRules::BLEEDOUT_TIME);
	CHECK(rules.helpTime == DownRules::HELP_TIME);
	CHECK(rules.reviveHealth == 0.3f);
	CHECK(rules.maxRevives == 0);
	CHECK(rules.cooldown == Clock::duration{});
	CHECK(!rules.outsideCombat);

	// And with them nothing is limited: ten downs in a fight, each helped up.
	Game game;
	auto now = Start();
	game.self.SetRules(rules);
	game.fighting = true;
	game.Run(now, 1s);
	for (int i = 0; i < 10; ++i) {
		DownAndUp(game, now);
		CHECK(game.body.essential);
	}
	CHECK(game.self.RevivesLeft(now) == -1);
	CHECK(game.lastRevives == 0);
	CHECK(game.kills == 0);
}

TEST("downed rules: the bleed-out time is the host's, and a reminder comes only with time before it")
{
	const std::vector<std::pair<int, std::vector<int>>> cases{ { 90, { 30, 10 } }, { 45, { 30, 10 } }, { 20, { 10 } }, { 10, {} } };
	for (const auto& [seconds, expected] : cases) {
		Protocol::SessionRules session;
		session.bleedOutSeconds = static_cast<std::uint16_t>(seconds);
		Game game;
		auto now = Start();
		game.self.SetRules(DownRules::Rules::From(session));
		game.Run(now, 1s);
		game.body.LethalHit();
		game.Run(now, std::chrono::seconds{ seconds } - 1s);
		CHECK(!game.body.dead);
		CHECK(game.self.Now() == Phase::kDown);
		game.Run(now, 2s);
		CHECK(game.body.dead);
		CHECK(game.reminders == expected);
	}
}

TEST("downed rules: out of revives for the fight, a lethal hit kills; after the fight they are back")
{
	Protocol::SessionRules session;
	session.maxRevives = 2;
	Game game;
	auto now = Start();
	game.self.SetRules(DownRules::Rules::From(session));
	game.fighting = true;
	game.Run(now, 1s);
	DownAndUp(game, now);
	CHECK(game.self.RevivesLeft(now) == 1);
	CHECK(game.lastRevives == 0);
	CHECK(game.body.essential);
	DownAndUp(game, now);
	CHECK(game.self.RevivesLeft(now) == 0);
	CHECK(game.lastRevives == 1);  // "that was your last revive"
	CHECK(!game.body.essential);   // the next lethal hit kills

	// Still fighting a minute on: still none.
	game.Run(now, 60s);
	CHECK(!game.body.essential);
	CHECK(game.revivesBack == 0);

	// The fight is over: back once it has been for a while.
	game.fighting = false;
	game.Run(now, DownRules::FIGHT_OVER - 2s);
	CHECK(!game.body.essential);
	game.Run(now, 3s);
	CHECK(game.body.essential);
	CHECK(game.revivesBack == 1);
	CHECK(game.self.RevivesLeft(now) == 2);
	game.body.LethalHit();
	game.Run(now, 1s);
	CHECK(game.self.Now() == Phase::kDown);
}

TEST("downed rules: out of revives, a lethal hit kills as it would alone")
{
	Protocol::SessionRules session;
	session.maxRevives = 1;
	Game game;
	auto now = Start();
	game.self.SetRules(DownRules::Rules::From(session));
	game.fighting = true;
	game.Run(now, 1s);
	DownAndUp(game, now);
	game.body.LethalHit();
	game.Run(now, 1s);
	CHECK(game.body.dead);
	CHECK(game.downNotices == 1);
}

TEST("downed rules: a long down with no fight around does not end the fight: the revive still counts once up")
{
	Protocol::SessionRules session;
	session.maxRevives = 1;
	Game game;
	auto now = Start();
	game.self.SetRules(DownRules::Rules::From(session));
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, 40s);  // down longer than FIGHT_OVER, nobody fighting
	REQUIRE(game.Revived(now));
	game.Run(now, 5s);
	REQUIRE(game.self.Now() == Phase::kUp);
	CHECK(!game.body.essential);
	CHECK(game.self.RevivesLeft(now) == 0);
	game.Run(now, DownRules::FIGHT_OVER);
	CHECK(game.body.essential);
}

TEST("downed rules: revives per window come back as each help-up leaves the window, fight or not")
{
	Protocol::SessionRules session;
	session.maxRevives = 2;
	session.reviveWindowMinutes = 10;
	Game game;
	auto now = Start();
	game.self.SetRules(DownRules::Rules::From(session));
	game.Run(now, 1s);
	DownAndUp(game, now);
	const auto first = now - 5s;  // helped up as DownAndUp began its last 5 s
	game.Run(now, 2min);  // no fight: a window does not care
	DownAndUp(game, now);
	CHECK(!game.body.essential);
	CHECK(game.lastRevives == 1);
	// Ten minutes after the first help-up, one is back.
	game.Run(now, first + 10min - now - 1s);
	CHECK(!game.body.essential);
	game.Run(now, 2s);
	CHECK(game.body.essential);
	CHECK(game.self.RevivesLeft(now) == 1);
	CHECK(game.revivesBack == 1);
}

TEST("downed rules: going down asks for the autosave only while the player has revives and no cooldown")
{
	// With revives, or the cooldown, to run out, a save made as they go down would make their death a respawn on the spot.
	Protocol::SessionRules session;
	session.saveOnDown = true;
	session.maxRevives = 1;
	session.downCooldownSeconds = 30;
	Game game;
	auto now = Start();
	game.self.SetRules(DownRules::Rules::From(session));
	game.Run(now, 1s);
	CHECK(game.self.AsksForDownSave(now));
	game.body.LethalHit();
	game.Run(now, 1s);
	REQUIRE(game.Revived(now));
	game.Run(now, 5s);
	CHECK(game.self.RevivesLeft(now) == 0);
	CHECK(!game.self.AsksForDownSave(now));

	// In the cooldown alone (revives without limit), and again after it.
	session.maxRevives = 0;
	Game other;
	auto later = Start();
	other.self.SetRules(DownRules::Rules::From(session));
	other.Run(later, 1s);
	other.body.LethalHit();
	other.Run(later, 1s);
	REQUIRE(other.Revived(later));
	other.Run(later, 5s);
	CHECK(other.self.InCooldown(later));
	CHECK(!other.self.AsksForDownSave(later));
	other.Run(later, 30s);
	CHECK(other.self.AsksForDownSave(later));

	// The host's rule off: never.
	session.saveOnDown = false;
	Game off;
	auto start = Start();
	off.self.SetRules(DownRules::Rules::From(session));
	CHECK(!off.self.AsksForDownSave(start));
}

TEST("downed rules: no save is made from going down until the player stands or the death's load; in the cooldown, saves as ever")
{
	// A save made on the ground loads with the player down, and they are stood up as if helped: a bleed-out with such a
	// save is a free revive (AutoSaveRules::SaveGate refuses every save while this holds).
	Protocol::SessionRules session;
	session.downCooldownSeconds = 30;
	Game game;
	auto now = Start();
	game.self.SetRules(DownRules::Rules::From(session));
	game.Run(now, 1s);
	CHECK(!game.self.HoldsSaves());
	game.body.LethalHit();
	game.Run(now, 1s);
	REQUIRE(game.self.Now() == Phase::kDown);
	CHECK(game.self.HoldsSaves());
	REQUIRE(game.Revived(now));
	CHECK(game.self.Now() == Phase::kGettingUp);
	CHECK(game.self.HoldsSaves());  // helped, but not standing yet
	game.Run(now, 5s);
	REQUIRE(game.self.Now() == Phase::kUp);
	CHECK(game.self.InCooldown(now));
	CHECK(!game.self.HoldsSaves());  // up: the cooldown is no down

	// Bled out: no save until the death's load, which starts over up.
	Game dying;
	now = Start();
	dying.Run(now, 1s);
	dying.body.LethalHit();
	dying.Run(now, DownRules::BLEEDOUT_TIME + 1s);
	REQUIRE(dying.self.Now() == Phase::kBledOut);
	CHECK(dying.self.HoldsSaves());
	CHECK(!dying.self.Loaded(false, now));
	CHECK(!dying.self.HoldsSaves());

	// Alone (no friends: no down), a lethal hit is the game's own death, and nothing of ours holds saves.
	Game alone;
	alone.withFriends = false;
	now = Start();
	alone.Run(now, 1s);
	alone.body.LethalHit();
	alone.Run(now, 1s);
	CHECK(alone.body.dead);
	CHECK(!alone.self.HoldsSaves());
}

TEST("downed rules: just helped up, a lethal hit kills until the cooldown is over")
{
	Protocol::SessionRules session;
	session.downCooldownSeconds = 30;
	Game game;
	auto now = Start();
	game.self.SetRules(DownRules::Rules::From(session));
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, 1s);
	REQUIRE(game.Revived(now));
	CHECK(game.self.AfterRevive(now).cooldownSeconds == 30);
	game.Run(now, 5s);
	REQUIRE(game.self.Now() == Phase::kUp);
	CHECK(!game.body.essential);
	CHECK(game.self.InCooldown(now));
	game.Run(now, 29s);
	CHECK(game.body.essential);
	CHECK(!game.self.InCooldown(now));

	// Within it, a lethal hit is the end.
	Game again;
	now = Start();
	again.self.SetRules(DownRules::Rules::From(session));
	again.Run(now, 1s);
	DownAndUp(again, now);
	again.Run(now, 10s);
	again.body.LethalHit();
	again.Run(now, 1s);
	CHECK(again.body.dead);
}

TEST("downed rules: a new session's rules start the count over")
{
	Protocol::SessionRules session;
	session.maxRevives = 1;
	Game game;
	auto now = Start();
	game.self.SetRules(DownRules::Rules::From(session));
	game.fighting = true;
	game.Run(now, 1s);
	DownAndUp(game, now);
	CHECK(!game.body.essential);
	game.self.SetRules(DownRules::Rules::From(session));
	game.Run(now, 1s);
	CHECK(game.body.essential);
}

TEST("downed rules: helping takes the host's time")
{
	Protocol::SessionRules session;
	session.helpTenths = 50;
	DownRules::Helper helper;
	helper.SetRules(DownRules::Rules::From(session));
	auto now = Start();
	helper.SetFriendDown(7, true);
	const std::vector<DownRules::Helper::Near> close{ { 7, 100.0f } };
	CHECK(helper.Frame(true, close, now).started == 7);
	now += 4900ms;
	CHECK(helper.Frame(true, close, now).helped == 0);
	now += 100ms;
	CHECK(helper.Frame(true, close, now).helped == 7);
}

TEST("downed rules: out of combat only, a helper in a fight is told once and helps after it")
{
	Protocol::SessionRules session;
	session.reviveOutsideCombat = true;
	DownRules::Helper helper;
	helper.SetRules(DownRules::Rules::From(session));
	auto now = Start();
	helper.SetFriendDown(7, true);
	const std::vector<DownRules::Helper::Near> close{ { 7, 100.0f } };
	CHECK(helper.Frame(true, close, now, true).blocked == 7);
	for (int i = 0; i < 50; ++i) {
		now += FRAME;
		const auto step = helper.Frame(true, close, now, true);
		CHECK(step.blocked == 0);  // once, not every frame
		CHECK(step.started == 0);
		CHECK(step.helped == 0);
	}
	CHECK(helper.Frame(true, close, now, false).started == 7);  // the fight is over
	now += DownRules::HELP_TIME;
	CHECK(helper.Frame(true, close, now, false).helped == 7);

	// Without the rule a fight changes nothing.
	DownRules::Helper anyTime;
	anyTime.SetFriendDown(7, true);
	CHECK(anyTime.Frame(true, close, now, true).started == 7);
	now += DownRules::HELP_TIME;
	CHECK(anyTime.Frame(true, close, now, true).helped == 7);
}

// ---- a downed friend's stand-in ------------------------------------------------------------------------

TEST("downed rules: a downed friend's stand-in lies down once it can, and gets up when they do")
{
	using Do = DownRules::StandInDown::Do;
	DownRules::StandInDown down;
	auto                   now = Start();
	// Up: nothing.
	CHECK(down.Frame(false, true, false, now) == Do::kNone);
	CHECK(!down.Laid());
	// Down, but the stand-in can't lie yet (its 3D, a frame switch on its way): it waits.
	CHECK(down.Frame(true, false, false, now) == Do::kNone);
	now += FRAME;
	CHECK(down.Frame(true, true, false, now) == Do::kLieDown);
	CHECK(down.Laid());
	CHECK(down.Lying());
	// Lying: nothing more while they are down.
	for (int i = 0; i < 50; ++i) {
		now += FRAME;
		CHECK(down.Frame(true, true, true, now) == Do::kNone);
	}
	CHECK(down.lieDowns == 1);
	// Up again: it gets up, and is ours until its life state says so.
	now += FRAME;
	CHECK(down.Frame(false, true, true, now) == Do::kGetUp);
	CHECK(down.Laid());
	now += FRAME;
	CHECK(down.Frame(false, true, true, now) == Do::kNone);
	CHECK(down.Laid());
	now += FRAME;
	CHECK(down.Frame(false, true, false, now) == Do::kNone);
	CHECK(!down.Laid());
}

TEST("downed rules: a downed friend's stand-in stood up by something here is laid down again a while later")
{
	using Do = DownRules::StandInDown::Do;
	DownRules::StandInDown down;
	auto                   now = Start();
	CHECK(down.Frame(true, true, false, now) == Do::kLieDown);
	now += FRAME;
	// The engine's own recovery stood it up: not ours any more, and laid down again only after LIE_RETRY.
	CHECK(down.Frame(true, true, false, now) == Do::kNone);
	CHECK(!down.Laid());
	CHECK(down.stoodUp == 1);
	now += DownRules::StandInDown::LIE_RETRY - 2 * FRAME;
	CHECK(down.Frame(true, true, false, now) == Do::kNone);
	now += 2 * FRAME;
	CHECK(down.Frame(true, true, false, now) == Do::kLieDown);
	CHECK(down.lieDowns == 2);
}

TEST("downed rules: a downed friend's stand-in that will not get up is placed again; one down again lies again")
{
	using Do = DownRules::StandInDown::Do;
	DownRules::StandInDown down;
	auto                   now = Start();
	CHECK(down.Frame(true, true, false, now) == Do::kLieDown);
	now += FRAME;
	CHECK(down.Frame(false, true, true, now) == Do::kGetUp);
	// Still down for GET_UP_LIMIT: replaced, standing.
	now += DownRules::StandInDown::GET_UP_LIMIT - FRAME;
	CHECK(down.Frame(false, true, true, now) == Do::kNone);
	now += FRAME;
	CHECK(down.Frame(false, true, true, now) == Do::kReplace);
	CHECK(!down.Laid());
	// Down again while getting up: lies down again at once.
	DownRules::StandInDown again;
	CHECK(again.Frame(true, true, false, now) == Do::kLieDown);
	now += FRAME;
	CHECK(again.Frame(false, true, true, now) == Do::kGetUp);
	now += FRAME;
	CHECK(again.Frame(true, true, true, now) == Do::kLieDown);
	CHECK(again.Lying());
	// A stand-in it laid down is not broken for it; any other down one still is.
	CHECK(DownRules::StandInBroken(DownRules::LIFE_ESSENTIAL_DOWN, false, false));
}

TEST("downed rules: a stand-in knocked down here while its friend is up gets up, and is placed again only if it stays down")
{
	using Do = DownRules::StandInDown::Do;
	DownRules::StandInDown down;
	auto                   now = Start();
	CHECK(down.Frame(false, true, false, now) == Do::kNone);
	// A lethal blow here put the essential stand-in down: told to get up, and its down state is ours (not broken) meanwhile.
	now += FRAME;
	CHECK(down.KnockedDown(false, now) == Do::kGetUp);
	CHECK(down.Laid());
	CHECK(down.knockedDown == 1);
	// Told once: asked again while it gets up, nothing.
	CHECK(down.KnockedDown(false, now) == Do::kNone);
	// Up the next frame: it is up, and a later blow is handled the same way.
	now += FRAME;
	CHECK(down.Frame(false, true, false, now) == Do::kNone);
	CHECK(!down.Laid());
	now += FRAME;
	CHECK(down.KnockedDown(false, now) == Do::kGetUp);
	CHECK(down.knockedDown == 2);
	// This time it stays down: placed again GET_UP_LIMIT on, not before.
	now += DownRules::StandInDown::GET_UP_LIMIT - FRAME;
	CHECK(down.Frame(false, true, true, now) == Do::kNone);
	now += FRAME;
	CHECK(down.Frame(false, true, true, now) == Do::kReplace);
	CHECK(!down.Laid());
}

TEST("downed rules: a stand-in knocked down here while its friend is down too lies on as theirs")
{
	using Do = DownRules::StandInDown::Do;
	DownRules::StandInDown down;
	auto                   now = Start();
	CHECK(down.KnockedDown(true, now) == Do::kNone);
	CHECK(!down.Laid());
	CHECK(down.knockedDown == 0);
	// The friend's down lays it down as theirs once it can.
	CHECK(down.Frame(true, true, true, now) == Do::kLieDown);
	CHECK(down.Lying());
	// Laid down already: a knock is nothing.
	now += FRAME;
	CHECK(down.KnockedDown(false, now) == Do::kNone);
	// Getting up for its friend: a knock is nothing too (its down state is still ours); the friend down again, it lies again.
	CHECK(down.Frame(false, true, true, now) == Do::kGetUp);
	CHECK(down.KnockedDown(false, now) == Do::kNone);
	now += FRAME;
	CHECK(down.Frame(true, true, true, now) == Do::kLieDown);
}

TEST("downed rules: a welcome back into the same session keeps the revives used and the cooldown; another session starts them over")
{
	constexpr std::uint64_t SESSION = 0x0000000100000000ull, OTHER = 0x0000000200000000ull;
	Protocol::SessionRules session;
	session.maxRevives = 1;
	session.downCooldownSeconds = 30;
	Game game;
	auto now = Start();
	game.self.SetRules(DownRules::Rules::From(session), SESSION);
	game.fighting = true;
	game.Run(now, 1s);
	DownAndUp(game, now);
	CHECK(!game.body.essential);
	CHECK(game.self.InCooldown(now));
	// The link drops (the session ends: the defaults, out of a session) and they join the same session again.
	game.self.SetRules(DownRules::Rules{}, 0);
	game.self.SetRules(DownRules::Rules::From(session), SESSION);
	game.Run(now, 1s);
	CHECK(!game.body.essential);  // out of revives still
	CHECK(game.self.InCooldown(now));
	CHECK(game.self.RevivesLeft(now) == 0);
	game.body.LethalHit();
	game.Run(now, 1s);
	CHECK(game.body.dead);

	// Another session: a new count.
	Game other;
	now = Start();
	other.self.SetRules(DownRules::Rules::From(session), SESSION);
	other.fighting = true;
	other.Run(now, 1s);
	DownAndUp(other, now);
	other.Run(now, 31s);
	CHECK(!other.body.essential);
	other.self.SetRules(DownRules::Rules::From(session), OTHER);
	other.Run(now, 1s);
	CHECK(other.body.essential);
	CHECK(other.self.RevivesLeft(now) == 1);
}

TEST("downed rules: rules that come while the player is down wait until they are up")
{
	constexpr std::uint64_t SESSION = 0x0000000100000000ull;
	Protocol::SessionRules  tighter;
	tighter.bleedOutSeconds = 10;
	tighter.reviveHealth = 10;
	Game game;
	auto now = Start();
	game.self.SetRules(DownRules::Rules::From(Protocol::SessionRules{}), SESSION);
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, 20s);
	REQUIRE(game.self.Now() == Phase::kDown);
	game.self.SetRules(DownRules::Rules::From(tighter), SESSION);
	CHECK(game.self.RulesWaiting());
	CHECK(game.self.GetRules().bleedOut == DownRules::BLEEDOUT_TIME);
	game.withFriends = false;  // a dropped connection between the rules and the help: the rules still wait
	game.Run(now, 3s);
	game.withFriends = true;
	game.Run(now, 2s);
	CHECK(!game.body.dead);  // 25 s down, past the new 10 s: the old 45 s still hold
	CHECK(game.self.RulesWaiting());
	REQUIRE(game.Revived(now));
	CHECK(game.self.GetRules().reviveHealth == 0.3f);  // helped up with the health of the rules the down began with
	game.Run(now, 5s);
	REQUIRE(game.self.Now() == Phase::kUp);
	CHECK(!game.self.RulesWaiting());
	CHECK(game.self.GetRules().bleedOut == 10s);
	CHECK(game.kills == 0);
}

TEST("downed rules: turning revive off while down does not kill; the next lethal hit does")
{
	Protocol::SessionRules off;
	off.revive = false;
	Game game;
	auto now = Start();
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, 2s);
	REQUIRE(game.self.Now() == Phase::kDown);
	game.self.SetRules(DownRules::Rules::From(off), 0);
	game.Run(now, 10s);
	CHECK(!game.body.dead);
	CHECK(game.self.Now() == Phase::kDown);
	CHECK(game.kills == 0);
	REQUIRE(game.Revived(now));
	game.Run(now, 5s);
	REQUIRE(game.self.Now() == Phase::kUp);
	CHECK(!game.body.essential);
	game.body.LethalHit();
	game.Run(now, 1s);
	CHECK(game.body.dead);
	CHECK(game.downNotices == 1);
}

TEST("downed rules: a shorter bleed-out applies to the next down")
{
	Protocol::SessionRules shorter;
	shorter.bleedOutSeconds = 10;
	Game game;
	auto now = Start();
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, 2s);
	game.self.SetRules(DownRules::Rules::From(shorter), 0);
	game.Run(now, 20s);
	REQUIRE(game.self.Now() == Phase::kDown);
	REQUIRE(game.Revived(now));
	game.Run(now, 5s);
	REQUIRE(game.self.Now() == Phase::kUp);
	// The next down bleeds out in the new 10 s.
	game.body.LethalHit();
	game.Run(now, 9s);
	CHECK(!game.body.dead);
	game.Run(now, 2s);
	CHECK(game.body.dead);
}

TEST("downed rules: new rules in the same session keep the revive count")
{
	constexpr std::uint64_t SESSION = 0x0000000100000000ull;
	Protocol::SessionRules  three;
	three.maxRevives = 3;
	Protocol::SessionRules two;
	two.maxRevives = 2;
	Game game;
	auto now = Start();
	game.self.SetRules(DownRules::Rules::From(three), SESSION);
	game.fighting = true;
	game.Run(now, 1s);
	DownAndUp(game, now);
	CHECK(game.self.RevivesLeft(now) == 2);
	game.self.SetRules(DownRules::Rules::From(two), SESSION);
	game.Run(now, 1s);
	CHECK(game.self.RevivesLeft(now) == 1);
	// Changed while down: the count goes on as well, under the new limit once up.
	game.body.LethalHit();
	game.Run(now, 1s);
	game.self.SetRules(DownRules::Rules::From(three), SESSION);
	REQUIRE(game.Revived(now));
	game.Run(now, 5s);
	REQUIRE(game.self.Now() == Phase::kUp);
	CHECK(game.self.RevivesLeft(now) == 1);
	CHECK(game.body.essential);
}

// ---- looking around while down (GitHub #1284) -------------------------------------------------------------

namespace
{
	using Look = DownRules::Look;

	bool Near(float a_a, float a_b) { return std::fabs(a_a - a_b) < 0.0005f; }

	bool Near(const Look::Direction& a_a, const Look::Direction& a_b)
	{
		return Near(a_a[0], a_b[0]) && Near(a_a[1], a_b[1]) && Near(a_a[2], a_b[2]);
	}

	// East, 30 degrees down, as the engine's camera begins.
	constexpr Look::Direction EAST_DOWN{ 0.8660254f, 0.0f, -0.5f };
}

TEST("downed look: the engine's direction stands until the first look, and the first look goes on from it")
{
	Look look;
	CHECK(!look.Turn(true, 0.0f, 0.0f, 0.05f, EAST_DOWN));
	CHECK(!look.Looking());
	REQUIRE(look.Turn(true, 0.001f, 0.0f, 0.05f, EAST_DOWN));
	CHECK(Near(look.Axes()[1], EAST_DOWN));
	// kept with no input, whatever the engine shows meanwhile (it turns away from a wall)
	CHECK(look.Turn(true, 0.0f, 0.0f, 0.05f, { 0.0f, 1.0f, 0.0f }));
	CHECK(Near(look.Axes()[1], EAST_DOWN));
	CHECK(look.looks == 1);
}

TEST("downed look: right turns right, up looks up, and it stops before straight up or down")
{
	Look look;
	const Look::Direction north{ 0.0f, 1.0f, 0.0f };
	REQUIRE(look.Turn(true, 1.0f, 0.0f, 1.5707964f, north));
	CHECK(Near(look.Axes()[1], { 1.0f, 0.0f, 0.0f }));  // east
	look.Turn(true, 0.0f, 1.0f, 0.5f, north);
	CHECK(look.Axes()[1][2] > 0.0f);
	look.Turn(true, 0.0f, 1.0f, 50.0f, north);
	CHECK(Near(look.Pitch(), DownRules::LOOK_UP_MOST));
	look.Turn(true, 0.0f, -1.0f, 50.0f, north);
	CHECK(Near(look.Pitch(), DownRules::LOOK_DOWN_MOST));
	for (int i = 0; i < 1000; ++i) {
		look.Turn(true, 1.0f, 0.0f, 1.0f, north);
	}
	CHECK(std::fabs(look.Yaw()) <= 3.1416f);
}

TEST("downed look: the axes are a rotation, right by forward by up")
{
	Look look;
	REQUIRE(look.Turn(true, 0.7f, -0.4f, 1.0f, EAST_DOWN));
	const auto [r, f, u] = look.Axes();
	const Look::Direction cross{ r[1] * f[2] - r[2] * f[1], r[2] * f[0] - r[0] * f[2], r[0] * f[1] - r[1] * f[0] };
	CHECK(Near(cross, u));
	CHECK(Near(r[0] * f[0] + r[1] * f[1] + r[2] * f[2], 0.0f));
	CHECK(Near(f[0] * f[0] + f[1] * f[1] + f[2] * f[2], 1.0f));
	CHECK(u[2] > 0.0f);
}

TEST("downed look: over once up, and the next down starts from the engine's direction again")
{
	Look look;
	REQUIRE(look.Turn(true, 1.0f, 0.0f, 1.0f, EAST_DOWN));
	CHECK(!look.Turn(false, 1.0f, 0.0f, 1.0f, EAST_DOWN));
	CHECK(!look.Looking());
	CHECK(!look.Turn(true, 0.0f, 0.0f, 1.0f, EAST_DOWN));
	const Look::Direction north{ 0.0f, 1.0f, 0.0f };
	REQUIRE(look.Turn(true, 0.0001f, 0.0f, 0.01f, north));
	CHECK(Near(look.Axes()[1], north));
	CHECK(look.looks == 2);
}

TEST("downed look: the camera rises over the player bit by bit, under a ceiling, and anew each down")
{
	Look look;
	REQUIRE(look.Turn(true, 1.0f, 0.0f, 1.0f, EAST_DOWN));
	const float first = look.Rise(0.02f, std::nullopt);
	CHECK(first > 0.0f);
	CHECK(first < DownRules::LOOK_LIFT / 4.0f);
	for (int i = 0; i < 100; ++i) {
		look.Rise(0.02f, std::nullopt);
	}
	CHECK(look.Rise(0.02f, std::nullopt) == DownRules::LOOK_LIFT);
	CHECK(Near(look.Rise(0.02f, 50.0f), 50.0f - DownRules::LOOK_LIFT_ROOM));
	CHECK(look.Rise(0.02f, 5.0f) == 0.0f);
	CHECK(look.Rise(std::numeric_limits<float>::quiet_NaN(), std::nullopt) == 0.0f);
	look.Rise(1.0f, std::nullopt);
	look.Turn(false, 0.0f, 0.0f, 0.0f, {});
	REQUIRE(look.Turn(true, 1.0f, 0.0f, 1.0f, EAST_DOWN));
	CHECK(look.Rise(0.0f, std::nullopt) == 0.0f);
}

TEST("downed look: with the ground between the feet and the torso the camera stays over the feet, until the next look")
{
	Look look;
	CHECK(!look.OverFeet(true));  // not looking yet: the engine's own camera
	REQUIRE(look.Turn(true, 1.0f, 0.0f, 1.0f, EAST_DOWN));
	CHECK(!look.OverFeet(false));
	CHECK(look.OverFeet(true));
	CHECK(look.OverFeet(false));  // off the slope again: no jump back
	CHECK(look.Rise(1.0f, std::nullopt) == DownRules::LOOK_LIFT);
	look.Turn(false, 0.0f, 0.0f, 0.0f, {});
	REQUIRE(look.Turn(true, 1.0f, 0.0f, 1.0f, EAST_DOWN));
	CHECK(!look.OverFeet(false));
}

TEST("downed look: input that is no number turns nothing")
{
	Look        look;
	const float nan = std::numeric_limits<float>::quiet_NaN();
	CHECK(!look.Turn(true, nan, 0.0f, 1.0f, EAST_DOWN));
	CHECK(!look.Turn(true, 1.0f, 0.0f, 1.0f, { nan, 0.0f, 0.0f }));
	REQUIRE(look.Turn(true, 1.0f, 0.0f, 1.0f, EAST_DOWN));
	const float yaw = look.Yaw();
	CHECK(look.Turn(true, 0.0f, nan, 1.0f, EAST_DOWN));
	CHECK(look.Yaw() == yaw);
}

// ---- crawling while down (bDownedCrawl) ------------------------------------------------------------------

namespace
{
	using Crawl = DownRules::Crawl;

	bool Close(float a_value, float a_expected)
	{
		return std::fabs(a_value - a_expected) < 0.001f;
	}

	// The player down and waiting for help, in a session whose rules let them crawl (or not).
	void DownIn(Game& a_game, Clock::time_point& a_now, bool a_crawl = true)
	{
		Protocol::SessionRules session;
		session.downedCrawl = a_crawl;
		a_game.self.SetRules(DownRules::Rules::From(session));
		a_game.Run(a_now, 1s);
		a_game.body.LethalHit();
		a_game.Run(a_now, 1s);
	}

	// What Downed.cpp tells the crawl of a frame with this input and nothing in the way.
	Crawl::Facts Pushing(const DownRules::Self& a_self, float a_x, float a_y, float a_seconds = 0.05f)
	{
		return { .may = a_self.MayCrawl(), .x = a_x, .y = a_y, .seconds = a_seconds };
	}
}

TEST("downed crawl: the movement keys' events give the axes the game's own movement input has")
{
	using Input = DownRules::CrawlInput;
	const auto held = [](std::string_view a_event) {
		Input input;
		input.Button(a_event, 1.0f, 0.5f);
		return input.Get();
	};
	CHECK(held("Forward").y == 1.0f);
	CHECK(held("Forward").x == 0.0f);
	CHECK(held("Back").y == -1.0f);
	CHECK(held("StrafeLeft").x == -1.0f);
	CHECK(held("StrafeRight").x == 1.0f);
	CHECK(held("StrafeRight").y == 0.0f);
	CHECK(held("strafeleft").x == -1.0f);  // the game's strings keep the case they were first made with
	// Anything else the player presses moves nothing, nor does an event an input layer turned off.
	for (const auto other : { "Jump", "Forward2", "Attack", "DISABLED", "" }) {
		CHECK(held(other).x == 0.0f);
		CHECK(held(other).y == 0.0f);
	}

	// Two keys at once, and of two against each other the later, as in the game.
	Input both;
	both.Button("Forward", 1.0f, 0.0f);
	both.Button("StrafeLeft", 1.0f, 0.0f);
	CHECK(both.Get().x == -1.0f);
	CHECK(both.Get().y == 1.0f);
	both.Button("Back", 1.0f, 0.0f);
	CHECK(both.Get().y == -1.0f);
}

TEST("downed crawl: a key let go gives nothing, and a step without events has none")
{
	using Input = DownRules::CrawlInput;
	Input released;
	released.Button("Forward", 0.0f, 1.5f);
	CHECK(released.Get().y == 0.0f);
	released.Button("Forward", 1.0f, -1.0f);
	CHECK(released.Get().y == 0.0f);
	released.Button("Forward", std::numeric_limits<float>::quiet_NaN(), 1.0f);
	CHECK(released.Get().y == 0.0f);
	// One key let go does not end the other.
	released.Button("Back", 1.0f, 1.0f);
	released.Button("Forward", 0.0f, 1.0f);
	CHECK(released.Get().y == -1.0f);

	CHECK(Input{}.Get().x == 0.0f);
	CHECK(Input{}.Get().y == 0.0f);
}

TEST("downed crawl: the stick's place is the input, and moves the player as far as it is pushed")
{
	Game game;
	auto now = Start();
	DownIn(game, now);
	DownRules::CrawlInput input;
	input.Stick(-0.5f, 0.75f);
	const auto pushed = Crawl::Wanted(Pushing(game.self, input.Get().x, input.Get().y));
	CHECK(Close(pushed.turn, -0.5f * DownRules::CRAWL_TURN * 0.05f));
	CHECK(Close(pushed.forward, 0.75f * DownRules::CRAWL_SPEED * 0.05f));
	input.Stick(0.0f, 0.0f);
	CHECK(!Crawl::Wanted(Pushing(game.self, input.Get().x, input.Get().y)).Any());
}

TEST("downed crawl: forward input moves along the heading at crawl speed, backward at half")
{
	Game game;
	auto now = Start();
	DownIn(game, now);
	REQUIRE(game.self.Now() == Phase::kDown);
	REQUIRE(game.self.MayCrawl());

	const auto forward = Crawl::Wanted(Pushing(game.self, 0.0f, 1.0f));
	CHECK(Close(forward.forward, DownRules::CRAWL_SPEED * 0.05f));
	CHECK(forward.turn == 0.0f);
	const auto back = Crawl::Wanted(Pushing(game.self, 0.0f, -1.0f));
	CHECK(Close(back.forward, -DownRules::CRAWL_SPEED * 0.05f / 2.0f));
	// Half the stick, half the speed; a stick at rest that drifts a little is no input.
	CHECK(Close(Crawl::Wanted(Pushing(game.self, 0.0f, 0.5f)).forward, DownRules::CRAWL_SPEED * 0.05f / 2.0f));
	CHECK(!Crawl::Wanted(Pushing(game.self, 0.05f, 0.1f)).Any());
	CHECK(!Crawl::Pushed(0.05f, 0.1f));
	CHECK(Crawl::Pushed(0.0f, 1.0f));

	// Along the heading, which counts from north (y) toward east (x).
	const auto north = Crawl::Along(0.0f, 10.0f);
	CHECK(Close(north[0], 0.0f));
	CHECK(Close(north[1], 10.0f));
	const auto east = Crawl::Along(1.5707964f, 10.0f);
	CHECK(Close(east[0], 10.0f));
	CHECK(Close(east[1], 0.0f));

	// A whole bleed-out of crawling covers about 25 m, no more.
	float crawled = 0.0f;
	for (std::chrono::milliseconds left = DownRules::BLEEDOUT_TIME; left > 0ms; left -= 50ms) {
		crawled += Crawl::Wanted(Pushing(game.self, 0.0f, 1.0f)).forward;
	}
	CHECK(crawled > 1700.0f);
	CHECK(crawled < 1900.0f);
}

TEST("downed crawl: sideways input turns the body and does not move it")
{
	Game game;
	auto now = Start();
	DownIn(game, now);
	const auto right = Crawl::Wanted(Pushing(game.self, 1.0f, 0.0f));
	CHECK(Close(right.turn, DownRules::CRAWL_TURN * 0.05f));
	CHECK(right.forward == 0.0f);
	const auto left = Crawl::Wanted(Pushing(game.self, -1.0f, 0.0f));
	CHECK(Close(left.turn, -DownRules::CRAWL_TURN * 0.05f));
	CHECK(left.forward == 0.0f);
	// The heading stays within a turn.
	CHECK(Close(Crawl::Turned(6.2f, 0.2f), 6.2f + 0.2f - 6.2831853f));
	CHECK(Close(Crawl::Turned(0.1f, -0.2f), 6.2831853f - 0.1f));
	CHECK(Close(Crawl::Turned(1.0f, 0.5f), 1.5f));
}

TEST("downed crawl: nothing moves while up, getting up, bled out, paused, in the air, swimming, in furniture or knocked over")
{
	Game game;
	auto now = Start();
	Protocol::SessionRules session;
	session.downedCrawl = true;
	game.self.SetRules(DownRules::Rules::From(session));
	game.Run(now, 1s);
	CHECK(!game.self.MayCrawl());  // up
	CHECK(!Crawl::Wanted(Pushing(game.self, 1.0f, 1.0f)).Any());

	game.body.LethalHit();
	game.Run(now, 1s);
	REQUIRE(game.self.MayCrawl());
	const auto base = Pushing(game.self, 1.0f, 1.0f);
	CHECK(Crawl::Wanted(base).Any());
	for (const auto blocked : { &Crawl::Facts::paused, &Crawl::Facts::inAir, &Crawl::Facts::swimming, &Crawl::Facts::inFurniture,
			 &Crawl::Facts::knockedOver, &Crawl::Facts::inScene }) {
		auto facts = base;
		facts.*blocked = true;
		CHECK(!Crawl::Wanted(facts).Any());
	}

	// Helped and getting up.
	REQUIRE(game.Revived(now));
	CHECK(!game.self.MayCrawl());

	// Bled out.
	Game alone;
	now = Start();
	DownIn(alone, now);
	alone.Run(now, DownRules::BLEEDOUT_TIME);
	CHECK(alone.self.Now() == Phase::kBledOut);
	CHECK(!alone.self.MayCrawl());

	// Giving up stops it at once, before the bleed-out the next frame.
	Game givingUp;
	now = Start();
	DownIn(givingUp, now);
	givingUp.self.GiveUp();
	CHECK(!givingUp.self.MayCrawl());
}

TEST("downed crawl: stood up by the game while waiting for help, no crawl until the put-down takes")
{
	Game game;
	auto now = Start();
	DownIn(game, now);
	REQUIRE(game.self.MayCrawl());
	// The game stands them up (clutter) and the engine's put-down does not take for a while.
	game.body.putDownIgnored = true;
	game.body.StoodUpByGame();
	for (int i = 0; i < 10; ++i) {
		game.Frame(now);
		now += FRAME;
		CHECK(game.self.Now() == Phase::kDown);
		CHECK(!game.self.MayCrawl());
		CHECK(!Crawl::Wanted(Pushing(game.self, 1.0f, 1.0f)).Any());
	}
	CHECK(game.stoodUp == 1);
	// The put-down takes: down again, and crawling again.
	game.body.putDownIgnored = false;
	game.Run(now, 1s);
	REQUIRE(game.body.down);
	CHECK(game.backDown == 1);
	CHECK(game.self.MayCrawl());
}

TEST("downed crawl: the rule off means no crawl")
{
	Game game;
	auto now = Start();
	DownIn(game, now, false);
	REQUIRE(game.self.Now() == Phase::kDown);
	CHECK(!game.self.MayCrawl());
	CHECK(!Crawl::Wanted(Pushing(game.self, 1.0f, 1.0f)).Any());
	// Out of a session there is none. A session has it unless its host turned it off.
	CHECK(!DownRules::Rules{}.crawl);
	CHECK(DownRules::Rules::From(Protocol::SessionRules{}).crawl);
}

TEST("downed crawl: a friend's stand-in within help range stops the crawl, and it resumes once they go")
{
	Game game;
	auto now = Start();
	DownIn(game, now);
	auto facts = Pushing(game.self, 0.0f, 1.0f);
	facts.friendNear = true;
	CHECK(!Crawl::Wanted(facts).Any());
	facts.friendNear = false;
	CHECK(Crawl::Wanted(facts).forward > 0.0f);
}

TEST("downed crawl: a long frame moves no farther than a tenth of a second's crawl")
{
	Game game;
	auto now = Start();
	DownIn(game, now);
	const auto hitch = Crawl::Wanted(Pushing(game.self, 1.0f, 1.0f, 2.0f));
	CHECK(Close(hitch.forward, DownRules::CRAWL_SPEED * DownRules::CRAWL_LONGEST_FRAME));
	CHECK(Close(hitch.turn, DownRules::CRAWL_TURN * DownRules::CRAWL_LONGEST_FRAME));
	// A clock that went back, or no time to tell: nothing.
	CHECK(!Crawl::Wanted(Pushing(game.self, 1.0f, 1.0f, -1.0f)).Any());
	CHECK(!Crawl::Wanted(Pushing(game.self, 1.0f, 1.0f, std::numeric_limits<float>::quiet_NaN())).Any());
	CHECK(!Crawl::Wanted(Pushing(game.self, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity())).Any());
}

TEST("downed crawl: a step into a wall, off a ledge, or over nothing is refused; a small rise or fall snaps to the ground")
{
	using Refused = Crawl::Refused;
	constexpr float FEET = 100.0f, STEP = 2.0f;
	// Flat ground and nothing in the way.
	const auto flat = Crawl::Accept(FEET, STEP, { .groundThere = FEET, .groundAhead = FEET });
	CHECK(flat.refused == Refused::kNone);
	CHECK(flat.z == FEET);
	// A wall within the step and the body: refused, forward or back; one farther on is no matter yet.
	CHECK(Crawl::Accept(FEET, STEP, { .wall = 15.0f, .groundThere = FEET, .groundAhead = FEET }).refused == Refused::kWall);
	CHECK(Crawl::Accept(FEET, -STEP, { .wall = 15.0f, .groundThere = FEET, .groundAhead = FEET }).refused == Refused::kWall);
	CHECK(Crawl::Accept(FEET, STEP, { .wall = STEP + DownRules::CRAWL_BODY + 1.0f, .groundThere = FEET, .groundAhead = FEET }).refused == Refused::kNone);
	// Nothing under the step, or ahead of it.
	CHECK(Crawl::Accept(FEET, STEP, { .groundAhead = FEET }).refused == Refused::kNoGround);
	CHECK(Crawl::Accept(FEET, STEP, { .groundThere = FEET }).refused == Refused::kNoGround);
	CHECK(Crawl::Accept(FEET, STEP, { .groundThere = std::numeric_limits<float>::quiet_NaN(), .groundAhead = FEET }).refused == Refused::kNoGround);
	// A ledge ahead, a cliff ahead.
	CHECK(Crawl::Accept(FEET, STEP, { .groundThere = FEET, .groundAhead = FEET - 60.0f }).refused == Refused::kLedge);
	CHECK(Crawl::Accept(FEET, STEP, { .groundThere = FEET, .groundAhead = FEET + 40.0f }).refused == Refused::kClimb);
	// A stair's step up, a kerb down: onto the ground.
	const auto up = Crawl::Accept(FEET, STEP, { .groundThere = FEET + 16.0f, .groundAhead = FEET + 16.0f });
	CHECK(up.refused == Refused::kNone);
	CHECK(up.z == FEET + 16.0f);
	const auto down = Crawl::Accept(FEET, STEP, { .groundThere = FEET - 10.0f, .groundAhead = FEET - 20.0f });
	CHECK(down.refused == Refused::kNone);
	CHECK(down.z == FEET - 10.0f);

	// What the rays count as solid: the world, not our own body or any character, nor loose clutter.
	CHECK(DownRules::CrawlStops(1));   // static
	CHECK(DownRules::CrawlStops(13));  // terrain
	CHECK(DownRules::CrawlStops(27));  // invisible wall
	CHECK(DownRules::CrawlStops(26));  // a railing, a grate
	CHECK(DownRules::CrawlStops(28));  // the same, animated
	CHECK(DownRules::CrawlStops(0));   // a hit that can't be told
	CHECK(!DownRules::CrawlStops(8));   // biped
	CHECK(!DownRules::CrawlStops(30));  // character controller
	CHECK(!DownRules::CrawlStops(33));  // biped, no character controller
	CHECK(!DownRules::CrawlStops(4));   // clutter
	CHECK(!DownRules::CrawlStops(12));  // trigger

	// The count, and a refusal logged once, not every frame it goes on.
	Crawl crawl;
	CHECK(!crawl.Count(flat, STEP));
	CHECK(crawl.Count({ Refused::kWall }, STEP));
	CHECK(!crawl.Count({ Refused::kWall }, STEP));
	CHECK(crawl.Count({ Refused::kLedge }, STEP));
	CHECK(!crawl.Count(flat, -STEP));
	CHECK(crawl.Count({ Refused::kWall }, STEP));
	CHECK(crawl.steps == 2);
	CHECK(crawl.refused == 4);
	CHECK(Close(crawl.distance, 2.0f * STEP));
	CHECK(crawl.Last() == Refused::kWall);
}

TEST("downed crawl: a load while down leaves nothing to crawl")
{
	Game game;
	auto now = Start();
	DownIn(game, now);
	REQUIRE(game.self.MayCrawl());
	// The save had the player down: they are stood up as if helped, and crawl no more.
	CHECK(game.self.Loaded(true, now));
	CHECK(!game.self.MayCrawl());
	CHECK(!Crawl::Wanted(Pushing(game.self, 0.0f, 1.0f)).Any());
	// A save made up: up.
	Game other;
	now = Start();
	DownIn(other, now);
	CHECK(!other.self.Loaded(false, now));
	CHECK(!other.self.MayCrawl());
}

TEST("downed: stood up with the console open (player.resurrect, a heal) while waiting for help, up it is: no putting down again")
{
	Game game;
	auto now = Start();
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, 5s);
	REQUIRE(game.self.Now() == Phase::kDown);
	game.console = true;
	game.body.StoodUpByGame();
	game.Frame(now);
	now += FRAME;
	CHECK(game.upByCommand == 1);
	CHECK(game.stoodUp == 0);
	CHECK(game.body.putDowns == 0);
	CHECK(!game.body.down);
	CHECK(!game.body.stayDown);
	CHECK(game.self.Now() == Phase::kUp);
	game.console = false;
	game.Run(now, 6s);
	CHECK(game.body.putDowns == 0);
	CHECK(game.self.Now() == Phase::kUp);
	CHECK(game.kills == 0);
	// The next lethal hit puts them down as usual.
	game.body.LethalHit();
	game.Run(now, 1s);
	CHECK(game.self.Now() == Phase::kDown);
}

TEST("downed get-up: helped up, the engine's own get-up is asked for at once, and the player is up the next frame")
{
	// Left to the game's update, a revived host stood up on the bleed-out's own path and, on their own screen, sank
	// into the ground: the get-up is the engine's full end of a down, asked for straight away.
	Game game;
	auto now = Start();
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, 2s);
	REQUIRE(game.Revived(now));
	CHECK(game.body.getUpsAsked == 0);  // the help-up itself only marks them helped
	game.Frame(now);
	now += FRAME;
	CHECK(game.body.getUpsAsked == 1);
	CHECK(!game.body.down);
	CHECK(game.gotUp == 0);  // seen up only by the next frame
	game.Frame(now);
	now += FRAME;
	CHECK(game.self.Now() == Phase::kUp);
	CHECK(game.gotUp == 1);
	CHECK(game.body.trims == 1);
	game.Run(now, 5s);
	CHECK(game.body.getUpsAsked == 1);  // once up, never again
	CHECK(game.gotUp == 1);
	CHECK(game.settled == 1);
	CHECK(game.self.standUpAsks == 1);
	CHECK(game.self.getUps == 1);
}

TEST("downed get-up: a get-up that does not take is asked for again every second, never in the pause menu")
{
	Game game;
	auto now = Start();
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, 2s);
	game.body.getUpIgnored = true;
	game.body.standUpFrames = 1000;  // nor the game's own recovery, for now
	REQUIRE(game.Revived(now));
	game.Run(now, 3s);
	CHECK(game.body.getUpsAsked == 3);  // at 0, 1 and 2 s
	game.paused = true;
	game.Run(now, 10s);
	CHECK(game.body.getUpsAsked == 3);  // a stopped game stands nobody up
	game.paused = false;
	game.body.getUpIgnored = false;
	game.Run(now, 1s);
	CHECK(game.body.getUpsAsked == 4);
	CHECK(game.self.Now() == Phase::kUp);
	CHECK(game.kills == 0);
}

TEST("downed get-up: helped up while knocked over, the get-up waits for the knock-down to end, KNOCK_WAIT at most")
{
	Game game;
	auto now = Start();
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, 2s);
	game.body.knockedOver = true;  // a ragdoll the bleed-out's end would not take in
	REQUIRE(game.Revived(now));
	game.Run(now, 2s);
	CHECK(game.body.getUpsAsked == 0);
	CHECK(game.body.down);
	game.body.knockedOver = false;
	game.Frame(now);
	now += FRAME;
	CHECK(game.body.getUpsAsked == 1);
	CHECK(!game.body.down);

	// Knocked over for good (a ragdoll that never settles): asked anyway once KNOCK_WAIT is over.
	Game stuck;
	auto then = Start();
	stuck.Run(then, 1s);
	stuck.body.LethalHit();
	stuck.Run(then, 2s);
	stuck.body.knockedOver = true;
	REQUIRE(stuck.Revived(then));
	stuck.Run(then, DownRules::KNOCK_WAIT);
	CHECK(stuck.body.getUpsAsked == 0);
	stuck.Run(then, FRAME);
	CHECK(stuck.body.getUpsAsked == 1);
	CHECK(!stuck.body.down);
}

TEST("downed get-up: sneaking as they went down, the player stands as they get up; a sneak after that is theirs")
{
	// The game keeps the sneak stance through a down: a player helped up was left in sneak.
	Game game;
	auto now = Start();
	game.body.sneaking = true;
	game.Run(now, 1s);
	CHECK(game.unsneaks == 0);  // sneaking while up is the player's own
	game.body.LethalHit();
	game.Run(now, 2s);
	REQUIRE(game.Revived(now));
	game.Run(now, 1s);
	CHECK(game.gotUp == 1);
	CHECK(game.unsneaks == 1);
	CHECK(game.sneakKept == 0);
	CHECK(!game.body.sneaking);
	game.body.sneaking = true;  // the player presses the sneak key before the get-up has played out
	game.Run(now, DownRules::GET_UP_SETTLE);
	CHECK(game.settled == 1);
	CHECK(game.unsneaks == 1);  // theirs: not overridden
	CHECK(game.body.sneaking);
	game.Run(now, 10s);
	CHECK(game.unsneaks == 1);
	CHECK(game.body.sneaking);
	CHECK(game.self.unsneaks == 1);
}

TEST("downed get-up: a stand out of sneak that does not take is asked once more when the get-up has played out")
{
	Game game;
	auto now = Start();
	game.body.sneaking = true;
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, 2s);
	REQUIRE(game.Revived(now));
	game.body.unsneakIgnored = true;
	game.Run(now, 1s);
	CHECK(game.unsneaks == 1);
	CHECK(game.body.sneaking);
	game.body.unsneakIgnored = false;
	game.Run(now, DownRules::GET_UP_SETTLE);
	CHECK(game.settled == 1);
	CHECK(game.unsneaks == 2);
	CHECK(!game.body.sneaking);
	game.Run(now, 10s);
	CHECK(game.unsneaks == 2);

	// Not taken, then the player stands and sneaks again themselves before it has played out: theirs.
	Game pressed;
	auto then = Start();
	pressed.body.sneaking = true;
	pressed.Run(then, 1s);
	pressed.body.LethalHit();
	pressed.Run(then, 2s);
	REQUIRE(pressed.Revived(then));
	pressed.body.unsneakIgnored = true;
	pressed.Run(then, 500ms);
	REQUIRE(pressed.unsneaks == 1);
	pressed.body.unsneakIgnored = false;
	pressed.body.sneaking = false;
	pressed.Run(then, 300ms);
	pressed.body.sneaking = true;
	pressed.Run(then, DownRules::GET_UP_SETTLE);
	CHECK(pressed.settled == 1);
	CHECK(pressed.unsneaks == 1);
	CHECK(pressed.body.sneaking);
}

TEST("downed get-up: down standing, the sneak key pressed while down, they get up sneaking as they chose")
{
	Game game;
	auto now = Start();
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, 2s);
	game.body.sneaking = true;  // the bleed-out's controls let the sneak key through
	REQUIRE(game.Revived(now));
	game.Run(now, 1s);
	CHECK(game.gotUp == 1);
	CHECK(game.sneakKept == 1);
	CHECK(game.unsneaks == 0);
	game.Run(now, DownRules::GET_UP_SETTLE + 1s);
	CHECK(game.settled == 1);
	CHECK(game.unsneaks == 0);
	CHECK(game.body.sneaking);
}

TEST("downed get-up: the sneak they went down in is read as last seen up, whatever the game answers while down")
{
	// Down sneaking, the game's IsSneaking may answer false while the player lies there, the stance kept: still stood.
	Game game;
	auto now = Start();
	game.body.sneakHiddenDown = true;
	game.body.sneaking = true;
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, 2s);
	REQUIRE(game.Revived(now));
	game.Run(now, 1s);
	CHECK(game.gotUp == 1);
	CHECK(game.unsneaks == 1);
	CHECK(game.sneakKept == 0);
	CHECK(!game.body.sneaking);

	// Down standing, the same: nothing to stand.
	Game standing;
	auto then = Start();
	standing.body.sneakHiddenDown = true;
	standing.Run(then, 1s);
	standing.body.LethalHit();
	standing.Run(then, 2s);
	REQUIRE(standing.Revived(then));
	standing.Run(then, DownRules::GET_UP_SETTLE + 1s);
	CHECK(standing.unsneaks == 0);
	CHECK(standing.sneakKept == 0);
}

TEST("downed get-up: stood by the stance alone, the graph left in its sneak, it is told to stop and the sneak key works again")
{
	// The game's end of the down unsneaks by the stance alone: the graph stayed in sneak, and the key asked a start of it
	// that it refused, until a load.
	Game game;
	auto now = Start();
	game.body.sneaking = true;
	game.body.graphSneaking = true;
	game.body.stanceOnlyGetUp = true;
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, 2s);
	REQUIRE(game.Revived(now));
	game.Run(now, 1s);
	CHECK(game.gotUp == 1);
	CHECK(game.unsneaks == 0);  // the stance is standing already
	CHECK(game.sneakKept == 0);
	CHECK(game.body.graphStops == 1);
	CHECK(!game.body.graphSneaking);
	CHECK(game.body.PressSneak());  // the key sneaks again
	CHECK(game.body.sneaking);
	game.Run(now, DownRules::GET_UP_SETTLE + 1s);
	CHECK(game.settled == 1);
	CHECK(game.body.graphStops == 1);  // their sneak since: not stopped
	CHECK(game.body.graphSneaking);
	CHECK(game.body.PressSneak());
	CHECK(!game.body.sneaking);
	CHECK(game.self.graphSneakStops == 1);

	// Without the stop the key does nothing: the model's own check.
	Game stuck;
	stuck.body.graphSneaking = true;
	CHECK(!stuck.body.PressSneak());
	CHECK(!stuck.body.sneaking);
}

TEST("downed get-up: stood by the stance alone, a sneak and a stand of their own before the get-up has played out are not followed by a stop")
{
	// Their key, twice: the stance is back where it was at the get-up, but the graph's stand is theirs, and a stop then
	// could cut off a sneak they start a moment later.
	Game game;
	auto now = Start();
	game.body.sneaking = true;
	game.body.graphSneaking = true;
	game.body.stanceOnlyGetUp = true;
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, 2s);
	REQUIRE(game.Revived(now));
	game.Run(now, 1s);
	CHECK(game.body.graphStops == 1);
	CHECK(game.body.PressSneak());
	game.Run(now, 200ms);
	CHECK(game.body.PressSneak());
	CHECK(!game.body.sneaking);
	game.Run(now, DownRules::GET_UP_SETTLE);
	CHECK(game.settled == 1);
	CHECK(game.body.graphStops == 1);
	CHECK(game.self.graphSneakStops == 1);
}

TEST("downed get-up: a sneak stop the graph does not take as they get up is told once more when the get-up has played out")
{
	Game game;
	auto now = Start();
	game.body.sneaking = true;
	game.body.graphSneaking = true;
	game.body.stanceOnlyGetUp = true;
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, 2s);
	REQUIRE(game.Revived(now));
	game.body.graphStopIgnored = true;  // still in the get-up
	game.Run(now, 1s);
	CHECK(game.body.graphStops == 1);
	CHECK(game.body.graphSneaking);
	CHECK(!game.body.PressSneak());  // the key refused
	game.body.graphStopIgnored = false;
	game.Run(now, DownRules::GET_UP_SETTLE);
	CHECK(game.settled == 1);
	CHECK(game.body.graphStops == 2);
	CHECK(!game.body.graphSneaking);
	CHECK(game.body.PressSneak());
	CHECK(game.body.sneaking);
	game.Run(now, 10s);
	CHECK(game.body.graphStops == 2);
	CHECK(game.self.graphSneakStops == 2);
}

TEST("downed get-up: stood out of sneak by us, the graph is told its stop once more when the get-up has played out")
{
	// Our stand (Unsneak) tells the graph its stop as they get up, when the graph may still be in the get-up.
	Game game;
	auto now = Start();
	game.body.sneaking = true;
	game.body.graphSneaking = true;
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, 2s);
	REQUIRE(game.Revived(now));
	game.body.graphStopIgnored = true;
	game.Run(now, 1s);
	CHECK(game.unsneaks == 1);
	CHECK(!game.body.sneaking);
	CHECK(game.body.graphSneaking);
	CHECK(game.body.graphStops == 0);  // the stand told it
	game.body.graphStopIgnored = false;
	game.Run(now, DownRules::GET_UP_SETTLE);
	CHECK(game.settled == 1);
	CHECK(game.unsneaks == 1);
	CHECK(game.body.graphStops == 1);
	CHECK(!game.body.graphSneaking);
	CHECK(game.body.PressSneak());
}

TEST("downed get-up: down standing, the graph is never told a sneak stop")
{
	Game game;
	auto now = Start();
	game.body.stanceOnlyGetUp = true;
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, 2s);
	REQUIRE(game.Revived(now));
	game.Run(now, DownRules::GET_UP_SETTLE + 2s);
	CHECK(game.settled == 1);
	CHECK(game.body.graphStops == 0);
	CHECK(game.self.graphSneakStops == 0);
	CHECK(game.body.PressSneak());
}

TEST("downed get-up: the log's stand-up count is this get-up's, not the session's")
{
	Game game;
	auto now = Start();
	for (int down = 0; down < 5; ++down) {
		game.Run(now, 1s);
		game.body.LethalHit();
		game.Run(now, 2s);
		REQUIRE(game.Revived(now));
		game.Run(now, 1s);
		CHECK(game.self.standUpAsksNow == 1);
		game.Run(now, DownRules::FIGHT_OVER + 1s);
	}
	CHECK(game.self.standUpAsks == 5);
}

TEST("downed get-up: not sneaking, getting up stands nobody; knocked over or in a menu, the settle waits")
{
	Game game;
	auto now = Start();
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, 2s);
	REQUIRE(game.Revived(now));
	game.Run(now, 1s);
	CHECK(game.gotUp == 1);
	CHECK(game.unsneaks == 0);
	game.body.knockedOver = true;
	game.Run(now, 3s);
	game.body.knockedOver = false;
	game.paused = true;
	game.Run(now, 3s);
	CHECK(game.settled == 0);
	game.paused = false;
	game.Frame(now);
	now += FRAME;
	CHECK(game.settled == 1);
	CHECK(game.unsneaks == 0);
}

TEST("downed get-up: down again before the get-up has played out, nothing is left to finish")
{
	Game game;
	auto now = Start();
	game.body.sneaking = true;
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, 2s);
	REQUIRE(game.Revived(now));
	game.Run(now, 500ms);
	REQUIRE(game.gotUp == 1);
	game.body.LethalHit();
	game.Run(now, 5s);
	CHECK(game.settled == 0);
	CHECK(game.unsneaks == 1);
}

TEST("downed get-up: however the down ends with the player up, they get up the same way; dead, they do not")
{
	const auto downed = [](Game& a_game, Clock::time_point& a_now) {
		a_game.body.sneaking = true;
		a_game.Run(a_now, 1s);
		a_game.body.LethalHit();
		a_game.Run(a_now, 2s);
		REQUIRE(a_game.self.Now() == Phase::kDown);
	};

	// A bleed-out the game ends by standing them up.
	{
		Game game;
		auto now = Start();
		downed(game, now);
		game.body.killIgnored = true;
		game.body.standUpFrames = 5;
		game.Run(now, DownRules::BLEEDOUT_TIME + 2s);
		CHECK(game.self.Now() == Phase::kUp);
		CHECK(game.gotUp == 1);
		CHECK(!game.body.sneaking);
	}
	// Stood up as the last friend leaves.
	{
		Game game;
		auto now = Start();
		downed(game, now);
		game.withFriends = false;
		game.body.StoodUpByGame();
		game.Run(now, 1s);
		CHECK(game.self.Now() == Phase::kUp);
		CHECK(game.gotUp == 1);
		CHECK(!game.body.sneaking);
	}
	// Stood up with the console.
	{
		Game game;
		auto now = Start();
		downed(game, now);
		game.console = true;
		game.body.StoodUpByGame();
		game.Run(now, 1s);
		CHECK(game.upByCommand == 1);
		CHECK(game.gotUp == 1);
		CHECK(!game.body.sneaking);
	}
	// A save loaded with the player down: stood up the engine's way, as if helped.
	{
		Game game;
		auto now = Start();
		game.body.sneaking = true;
		game.body.down = true;
		REQUIRE(game.self.Loaded(true, now));
		game.body.essential = true;  // as Downed::OnGameLoaded does
		game.Run(now, 1s);
		CHECK(game.body.getUpsAsked == 1);
		CHECK(game.self.Now() == Phase::kUp);
		CHECK(game.gotUp == 1);
		CHECK(!game.body.sneaking);
	}
	// Bled out and dead: nothing to get up from.
	{
		Game game;
		auto now = Start();
		downed(game, now);
		game.Run(now, DownRules::BLEEDOUT_TIME + 5s);
		CHECK(game.body.dead);
		CHECK(game.gotUp == 0);
		CHECK(game.unsneaks == 0);
	}
}

TEST("downed get-up: helped up the engine's way, the bleed-out camera and layer go with the down and nothing more is ended")
{
	Game game;
	auto now = Start();
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, 2s);
	REQUIRE(game.body.bleedOutCamera);
	REQUIRE(game.body.bleedOutLayer);
	REQUIRE(game.Revived(now));
	game.Run(now, 1s);
	CHECK(game.gotUp == 1);
	CHECK(!game.body.bleedOutCamera);
	CHECK(!game.body.bleedOutLayer);
	// A knock-down of its own while the get-up plays out: the ragdoll has the bleed-out camera, and its own end takes it off.
	game.body.knockedOver = true;
	game.body.bleedOutCamera = true;
	game.Run(now, 2s);
	game.body.knockedOver = false;
	game.body.bleedOutCamera = false;
	game.Run(now, DownRules::GET_UP_SETTLE + 1s);
	CHECK(game.settled == 1);
	// And one once settled is nothing of the down's.
	game.body.knockedOver = true;
	game.body.bleedOutCamera = true;
	game.Run(now, 3s);
	CHECK(game.body.finishes == 0);
	CHECK(game.self.downFinishes == 0);
}

TEST("downed get-up: helped up knocked over, and the knock-down's get-up stands them first: the camera and layer it left on are ended once it is over")
{
	// Downed by a grenade that knocked them over, a player was stood up by the ragdoll's get-up before the engine's end of
	// the down could be asked, which then did nothing: the camera stayed on the ground and the Pip-Boy would not open.
	Game game;
	auto now = Start();
	game.body.upLeavesBleedOut = true;
	game.Run(now, 1s);
	game.body.LethalHit();
	game.body.knockedOver = true;
	game.Run(now, 2s);
	REQUIRE(game.Revived(now));
	game.Run(now, 1s);
	REQUIRE(game.body.getUpsAsked == 0);  // waiting for the knock-down (KNOCK_WAIT)
	game.body.StoodUpByGame();          // its get-up, still playing
	game.Run(now, 1s);
	CHECK(game.self.Now() == Phase::kUp);
	CHECK(game.gotUp == 1);
	CHECK(game.body.getUpsAsked == 0);
	CHECK(game.body.finishes == 0);  // not while knocked over: that camera may be the knock-down's
	CHECK(game.body.bleedOutCamera);
	game.body.knockedOver = false;
	game.Frame(now);
	now += FRAME;
	CHECK(game.body.finishes == 1);  // at once, not when the get-up has played out
	CHECK(!game.body.bleedOutCamera);
	CHECK(!game.body.bleedOutLayer);
	game.Run(now, DownRules::GET_UP_SETTLE + 5s);
	CHECK(game.settled == 1);
	CHECK(game.body.finishes == 1);
	CHECK(game.self.downFinishes == 1);
	CHECK(game.kills == 0);
}

TEST("downed get-up: up some other way with the camera or the layer left on, they are ended as the player gets up")
{
	// Stood up with the console open: up it is, and the rest of the down is ended.
	{
		Game game;
		auto now = Start();
		game.body.upLeavesBleedOut = true;
		game.Run(now, 1s);
		game.body.LethalHit();
		game.Run(now, 2s);
		game.console = true;
		game.body.StoodUpByGame();
		game.Frame(now);
		now += FRAME;
		CHECK(game.upByCommand == 1);
		CHECK(game.gotUp == 1);
		CHECK(game.body.finishes == 1);
		CHECK(!game.body.bleedOutCamera);
		CHECK(!game.body.bleedOutLayer);
	}
	// The layer alone left on.
	{
		Game game;
		auto now = Start();
		game.Run(now, 1s);
		game.body.LethalHit();
		game.Run(now, 2s);
		REQUIRE(game.Revived(now));
		game.Frame(now);
		now += FRAME;
		game.body.bleedOutLayer = true;  // as if the end had let go of the camera only
		game.Frame(now);
		now += FRAME;
		CHECK(game.gotUp == 1);
		CHECK(game.body.finishes == 1);
		CHECK(!game.body.bleedOutLayer);
	}
	// Up in the pause menu (the last friend gone as it opened): the end waits for the game to run.
	{
		Game game;
		auto now = Start();
		game.body.upLeavesBleedOut = true;
		game.Run(now, 1s);
		game.body.LethalHit();
		game.Run(now, 2s);
		game.withFriends = false;
		game.paused = true;
		game.body.StoodUpByGame();
		game.Run(now, 2s);
		CHECK(game.gotUp == 1);
		CHECK(game.body.finishes == 0);
		game.paused = false;
		game.Frame(now);
		now += FRAME;
		CHECK(game.body.finishes == 1);
		CHECK(!game.body.bleedOutCamera);
	}
}

TEST("downed get-up: an end of the camera and layer that does not take is asked once more when the get-up has played out, then every few seconds")
{
	Game game;
	auto now = Start();
	game.body.upLeavesBleedOut = true;
	game.body.finishIgnored = true;
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, 2s);
	game.console = true;
	game.body.StoodUpByGame();
	game.Run(now, 1s);
	CHECK(game.body.finishes == 1);
	game.Run(now, DownRules::GET_UP_SETTLE);
	CHECK(game.settled == 1);
	CHECK(game.body.finishes == 2);
	CHECK(game.strayEnds == 0);
	// Up and settled and still on: a down's left behind, ended STRAY_WAIT on and every STRAY_RETRY after, never every frame.
	game.Run(now, DownRules::STRAY_WAIT + 2 * DownRules::STRAY_RETRY + 500ms);
	CHECK(game.body.finishes == 5);
	CHECK(game.strayEnds == 3);
	CHECK(game.self.strayEnds == 3);
	CHECK(game.self.downFinishes == 5);
	CHECK(game.body.bleedOutCamera);
	// Once it takes, nothing more.
	game.body.finishIgnored = false;
	game.Run(now, DownRules::STRAY_RETRY + 1s);
	CHECK(game.strayEnds == 4);
	CHECK(!game.body.bleedOutCamera);
	CHECK(!game.body.CameraHasBleedOut());
	CHECK(game.body.InView());
	game.Run(now, 20s);
	CHECK(game.strayEnds == 4);
}

TEST("downed camera: the engine's start and end of a bleed-out, as modelled, go back to the view the down began in")
{
	Game game;
	auto now = Start();
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, 2s);
	CHECK(game.body.camera.current == DownRules::Camera::BLEEDOUT);
	REQUIRE(game.Revived(now));
	game.Run(now, 2s);
	CHECK(game.body.camera.current == DownRules::Camera::THIRD_PERSON);
	CHECK(game.body.camera.returns.empty());
	CHECK(game.body.cameraFixes == 0);
	CHECK(game.self.cameraFixes == 0);
}

TEST("downed camera: downed again while the camera is still on its way back from the last down, the next help-up goes back to the view")
{
	// A player's report: downed by a rocket engine's fire, helped up, downed again at once by the same fire; after the
	// second help-up the camera stayed by the ground and the Pip-Boy would not open until a load. The second start, made in
	// the first end's transition, pushed the transition state, and the second end made a transition to itself.
	for (const bool fix : { false, true }) {
		Game game;
		auto now = Start();
		game.body.transitionFrames = 10;  // 1 s
		game.Run(now, 1s);
		game.body.LethalHit();
		game.Run(now, 2s);
		REQUIRE(game.Revived(now));
		game.Frame(now);  // the stand-up: the camera's transition back begins
		now += FRAME;
		game.Frame(now);
		now += FRAME;
		REQUIRE(game.self.Now() == Phase::kUp);
		REQUIRE(game.body.camera.current == DownRules::Camera::TRANSITION);
		game.body.LethalHit();  // the fire again, the transition still running
		REQUIRE(game.body.camera.current == DownRules::Camera::BLEEDOUT);
		REQUIRE(game.body.camera.returns == std::vector<int>{ DownRules::Camera::TRANSITION });
		if (!fix) {
			// As the engine leaves it with nothing undone (before the fix): a transition to itself, for good.
			game.body.Up(true);
			for (int i = 0; i < 100; ++i) {
				game.body.CameraFrame();
			}
			CHECK(game.body.camera.current == DownRules::Camera::TRANSITION);
			CHECK(game.body.camera.transitionTo == DownRules::Camera::TRANSITION);
			CHECK(game.body.camera.Loops());
			continue;
		}
		game.Frame(now);  // down again: seen on the ground, undone at once
		now += FRAME;
		CHECK(game.self.Now() == Phase::kDown);
		CHECK(game.body.cameraFixes == 1);
		CHECK(game.body.camera.returns == std::vector<int>{ DownRules::Camera::THIRD_PERSON });
		game.Run(now, 2s);
		REQUIRE(game.Revived(now));
		game.Run(now, 3s);
		CHECK(game.self.Now() == Phase::kUp);
		CHECK(game.body.camera.current == DownRules::Camera::THIRD_PERSON);
		CHECK(game.body.camera.returns.empty());
		CHECK(!game.body.camera.Loops());
		CHECK(game.self.cameraFixes == 1);
		CHECK(game.kills == 0);
	}
}

TEST("downed camera: the transition on the return stack with nowhere known to go is sent to the last view, and the get-up ends there")
{
	Game game;
	auto now = Start();
	game.body.camera.current = DownRules::Camera::FIRST_PERSON;
	game.Run(now, 1s);
	CHECK(game.body.lastView == DownRules::Camera::FIRST_PERSON);
	game.body.LethalHit();
	game.Run(now, 2s);
	// As a start made in a transition leaves the stack, the transition never set going anywhere here.
	game.body.camera.returns = { DownRules::Camera::TRANSITION };
	game.body.transitionFrames = 30;
	REQUIRE(game.Revived(now));
	game.Run(now, 5s);
	CHECK(game.body.camera.current == DownRules::Camera::FIRST_PERSON);
	CHECK(!game.body.camera.Loops());
	CHECK(game.self.cameraFixes >= 1);
}

TEST("downed camera: a loop the fix does not undo is tried again once a second, up and settled too")
{
	Game game;
	auto now = Start();
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, 1s);
	// Something keeps the transition on the return stack: the fix is asked again every CAMERA_FIX_RETRY, not every frame.
	for (int i = 0; i < 30; ++i) {
		game.body.camera.returns = { DownRules::Camera::TRANSITION };
		game.Frame(now);
		now += FRAME;
	}
	CHECK(game.self.cameraFixes == 3);
	// Up and settled, a loop is still undone: the game never makes one of its own (the class's notes).
	game.body.camera.returns.clear();
	game.body.camera.returns.push_back(DownRules::Camera::THIRD_PERSON);
	REQUIRE(game.Revived(now));
	game.Run(now, DownRules::GET_UP_SETTLE + 3s);
	REQUIRE(game.settled == 1);
	const auto fixes = game.self.cameraFixes;
	game.body.camera.returns = { DownRules::Camera::TRANSITION };
	game.Frame(now);
	now += FRAME;
	CHECK(game.self.cameraFixes == fixes + 1);
	CHECK(game.body.camera.returns == std::vector<int>{ game.body.lastView });
	game.Run(now, 3s);
	CHECK(game.self.cameraFixes == fixes + 1);
}

TEST("downed camera: the loop is read and undone by the camera's own rules")
{
	using DownRules::Camera;
	CHECK(!Camera{}.Loops());
	CHECK(!(Camera{ .current = Camera::TRANSITION, .transitionTo = Camera::THIRD_PERSON }.Loops()));
	CHECK(!(Camera{ .current = Camera::TRANSITION, .transitionTo = -1 }.Loops()));  // its update does nothing
	CHECK((Camera{ .current = Camera::TRANSITION, .transitionTo = Camera::TRANSITION }.Loops()));
	CHECK(!(Camera{ .current = Camera::TRANSITION, .transitionTo = Camera::BLEEDOUT }.Loops()));  // a down begun in a tween
	CHECK((Camera{ .current = Camera::BLEEDOUT, .transitionTo = Camera::THIRD_PERSON, .returns = { Camera::FIRST_PERSON, Camera::TRANSITION } }.Loops()));
	// On the stack: where the transition was going, the view the first down left.
	const auto stacked = Camera{ .current = Camera::BLEEDOUT, .transitionTo = Camera::THIRD_PERSON, .returns = { Camera::TRANSITION } }.Unlooped(Camera::FIRST_PERSON);
	CHECK(stacked.returns == std::vector<int>{ Camera::THIRD_PERSON });
	CHECK(stacked.current == Camera::BLEEDOUT);
	CHECK(stacked.transitionTo == Camera::THIRD_PERSON);
	CHECK(!stacked.Loops());
	// Going nowhere better: the last view.
	const auto itself = Camera{ .current = Camera::TRANSITION, .transitionTo = Camera::TRANSITION, .returns = { Camera::TRANSITION } }.Unlooped(Camera::FIRST_PERSON);
	CHECK(itself.returns == std::vector<int>{ Camera::FIRST_PERSON });
	CHECK(itself.transitionTo == Camera::FIRST_PERSON);
	CHECK(!itself.Loops());
	// A transition pointed anywhere but the first or third person (the animated camera's start points it at itself) is
	// no way back: the last view.
	const auto animated = Camera{ .current = 7, .transitionTo = 7, .returns = { Camera::TRANSITION } }.Unlooped(Camera::THIRD_PERSON);
	CHECK(animated.returns == std::vector<int>{ Camera::THIRD_PERSON });
}

TEST("downed camera: downed again and again within moments of each stand-up, and once more while getting up, the camera ends in the view")
{
	// The same report again on 0.13.0: a joining player downed by a rocket engine's fire, helped up, and downed again by it
	// at once, several times over. Each next down begins while the camera is still on its way back from the one before.
	Game game;
	auto now = Start();
	game.Run(now, 1s);
	for (int round = 0; round < 5; ++round) {
		game.body.LethalHit();
		game.Run(now, 1s);
		REQUIRE(game.self.Now() == Phase::kDown);
		REQUIRE(game.Revived(now));
		game.Frame(now);  // the stand-up: the camera's transition back begins
		now += FRAME;
		REQUIRE(game.body.camera.current == DownRules::Camera::TRANSITION);
		if (round == 2) {
			// Down again before our next frame saw them up: still getting up, stood up again by STAND_RETRY.
			game.body.LethalHit();
			game.Run(now, DownRules::STAND_RETRY + 300ms);
			REQUIRE(!game.body.down);
			REQUIRE(game.body.camera.current == DownRules::Camera::TRANSITION);
		}
		game.Frame(now);
		now += FRAME;  // a moment up: the fire again
	}
	game.body.LethalHit();
	game.Run(now, 1s);
	REQUIRE(game.self.Now() == Phase::kDown);
	REQUIRE(game.Revived(now));
	game.Run(now, 10s);
	CHECK(game.self.Now() == Phase::kUp);
	CHECK(game.body.camera.current == DownRules::Camera::THIRD_PERSON);
	CHECK(!game.body.camera.Loops());
	CHECK(!game.body.CameraHasBleedOut());
	CHECK(game.self.cameraFixes >= 4);
	CHECK(game.kills == 0);
}

TEST("downed camera: a knock-down started in another's instant way back, out of any down, still has its loop undone")
{
	// Two ragdolls in one frame (a second explosion): the second start pushes the first end's transition, which takes no
	// time but has not run yet; the second end would make it a transition to itself. 0.13 looked only around a down.
	Game game;
	auto now = Start();
	game.Run(now, 1s);
	game.body.KnockStart();
	game.Run(now, 2s);
	game.body.KnockEnd();
	game.body.KnockStart();  // before the camera's next update
	REQUIRE(game.body.camera.returns == std::vector<int>{ DownRules::Camera::TRANSITION });
	game.Run(now, 3s);
	game.body.KnockEnd();
	game.Run(now, 2s);
	CHECK(game.body.InView());
	CHECK(!game.body.camera.Loops());
	CHECK(game.self.cameraFixes >= 1);
	CHECK(game.self.downs == 0);
}

TEST("downed camera: the bleed-out camera or layer on while up, settled and out of any down or knock-down is ended, after a moment")
{
	Game game;
	auto now = Start();
	game.Run(now, 5s);
	// As a start that no end followed would leave it: the camera in its bleed-out state, the player alive and up.
	game.body.CameraStart();
	game.body.bleedOutLayer = true;
	game.Run(now, DownRules::STRAY_WAIT - 200ms);
	CHECK(game.strayEnds == 0);  // not at once: the game's own ends may come a frame or two behind
	game.Run(now, 1s);
	CHECK(game.strayEnds == 1);
	CHECK(game.self.strayEnds == 1);
	CHECK(!game.body.bleedOutLayer);
	CHECK(!game.body.CameraHasBleedOut());
	game.Run(now, 1s);
	CHECK(game.body.InView());
	// Never while knocked over (the ragdoll's own), or in a menu.
	game.body.KnockStart();
	game.Run(now, 5s);
	game.paused = true;
	game.body.knockedOver = false;
	game.Run(now, 5s);
	CHECK(game.strayEnds == 1);
	game.paused = false;
	game.body.knockedOver = true;
	game.body.KnockEnd();
	game.Run(now, 5s);
	CHECK(game.strayEnds == 1);
	CHECK(game.body.InView());
}

TEST("downed camera: a transition left on far longer than the game's own is ended, where it goes or the view")
{
	// Where it goes: a view.
	{
		Game game;
		auto now = Start();
		game.Run(now, 1s);
		game.body.LethalHit();
		game.Run(now, 1s);
		game.body.transitionFrozen = true;
		REQUIRE(game.Revived(now));
		game.Run(now, DownRules::TRANSITION_STUCK - 1s);
		REQUIRE(game.body.camera.current == DownRules::Camera::TRANSITION);
		CHECK(game.transitionEnds == 0);
		game.Run(now, 2s);
		CHECK(game.transitionEnds == 1);
		CHECK(game.body.camera.current == DownRules::Camera::THIRD_PERSON);
	}
	// Nowhere known, up: the last view. A menu's time does not count.
	{
		Game game;
		auto now = Start();
		game.body.camera.current = DownRules::Camera::FIRST_PERSON;
		game.Run(now, 1s);
		game.body.camera = { .current = DownRules::Camera::TRANSITION, .transitionTo = -1 };
		game.paused = true;
		game.Run(now, 10s);
		CHECK(game.transitionEnds == 0);
		game.paused = false;
		game.Run(now, DownRules::TRANSITION_STUCK + 500ms);
		CHECK(game.transitionEnds == 1);
		CHECK(game.body.camera.current == DownRules::Camera::FIRST_PERSON);
	}
	// Nowhere known while down: the bleed-out camera, which the down's end then takes off.
	{
		Game game;
		auto now = Start();
		game.Run(now, 1s);
		game.body.LethalHit();
		game.Run(now, 1s);
		game.body.camera.current = DownRules::Camera::TRANSITION;
		game.body.camera.transitionTo = -1;
		game.Run(now, DownRules::TRANSITION_STUCK + 500ms);
		CHECK(game.body.camera.current == DownRules::Camera::BLEEDOUT);
		REQUIRE(game.Revived(now));
		game.Run(now, 3s);
		CHECK(game.body.InView());
	}
}

TEST("downed camera: downs, help-ups, ragdolls and their ends in any order and timing, the camera always ends in the view")
{
	// Random sequences of what drives the engine's starts and ends of the bleed-out camera: lethal hits (on the ground,
	// getting up, just up), friends' help, ragdolls begun and ended, the game's own stand-ups, a few frames apart. Once it
	// is all over the camera must be a view, with no loop and no bleed-out camera or layer left anywhere.
	// With Downed.cpp's hook on the camera's push, and without it (another plugin's patch on its calls): the net alone.
	for (const bool hooked : { false, true }) {
		int                        windowMissed = 0;  // runs that reached a loop or a stray bleed-out camera outside 0.13's window
		std::uint32_t              fixes = 0;         // loops undone, in all the runs
		std::vector<std::uint32_t> failed;
		for (std::uint32_t seed = 1; seed <= 400; ++seed) {
			std::mt19937 random{ seed };
			const auto   chance = [&](int a_percent) { return static_cast<int>(random() % 100) < a_percent; };
			Game         game;
			auto         now = Start();
			game.body.pushHook = hooked;
			game.body.transitionFrames = 1 + static_cast<int>(random() % 6);
			if (chance(30)) {
				game.body.camera.current = DownRules::Camera::FIRST_PERSON;
			}
			game.Run(now, 1s);
			bool missed = false;
			for (int event = 0; event < 40; ++event) {
				switch (random() % 6) {
				case 0:
				case 1:
					game.body.LethalHit();
					break;
				case 2:
					game.Revived(now);
					break;
				case 3:
					if (!game.body.knockedOver) {
						game.body.KnockStart();
					}
					break;
				case 4:
					if (game.body.knockedOver) {
						game.body.KnockEnd();
					}
					break;
				default:
					if (chance(30)) {
						game.body.StoodUpByGame();
					}
					break;
				}
				const int frames = static_cast<int>(random() % 12);
				for (int i = 0; i < frames; ++i) {
					const bool outside = !game.self.IsDown() && !game.self.Settling();
					missed = missed || (outside && (game.body.camera.Loops() || (game.body.CameraHasBleedOut() && !game.body.knockedOver && !game.body.down)));
					game.Frame(now);
					now += FRAME;
				}
			}
			// It all ends: out of the ragdoll and the fire, helped up.
			game.body.god = true;
			if (game.body.knockedOver) {
				game.body.KnockEnd();
			}
			game.Run(now, 1s);
			game.Revived(now);
			game.Run(now, DownRules::GET_UP_TIME);
			windowMissed += missed ? 1 : 0;
			fixes += game.self.cameraFixes;
			const bool ok = !game.body.dead && game.self.Now() == Phase::kUp && !game.body.down && game.body.InView() && !game.body.camera.Loops() &&
			                !game.body.CameraHasBleedOut() && !game.body.bleedOutLayer;
			if (!ok) {
				failed.push_back(seed);
			}
		}
		for (std::size_t i = 0; i < failed.size() && i < 10; ++i) {
			Test::Print("    camera left wrong with seed %u (push hook %s)\n", failed[i], hooked ? "on" : "off");
		}
		CHECK(failed.empty());
		if (hooked) {
			CHECK(fixes == 0);  // the loop never made: nothing for the net to undo
		} else {
			CHECK(windowMissed > 0);  // the sequences do reach what 0.13 never looked at
			CHECK(fixes > 0);         // and the loop the hook keeps from being made
		}
	}
}

TEST("downed camera: a push of the camera's transition keeps where it goes, when that is the first or third person; anything else as the engine has it")
{
	using DownRules::Camera;
	CHECK(Camera::Pushed(Camera::TRANSITION, Camera::FIRST_PERSON) == Camera::FIRST_PERSON);
	CHECK(Camera::Pushed(Camera::TRANSITION, Camera::THIRD_PERSON) == Camera::THIRD_PERSON);
	// Going anywhere but the first or third person: pushed as the engine does; the net undoes any loop. Nowhere, itself,
	// the bleed-out camera; and the other states, never a way back: the animated camera (its start points the transition
	// at itself before it pushes), VATS, the furniture, the dialogue, the iron sights, the tween.
	constexpr int ANIMATED = 7;
	constexpr int IRON_SIGHTS = 4;
	constexpr int FURNITURE = 9;
	constexpr int DIALOGUE = 12;
	for (const int target : { -1, Camera::TRANSITION, Camera::BLEEDOUT, ANIMATED, Camera::VATS, FURNITURE, DIALOGUE, IRON_SIGHTS, Camera::TWEEN }) {
		CHECK(Camera::Pushed(Camera::TRANSITION, target) == Camera::TRANSITION);
	}
	// Any other state, whatever the transition's target: as asked.
	for (const int state : { Camera::FIRST_PERSON, Camera::VATS, Camera::TWEEN, Camera::THIRD_PERSON, Camera::BLEEDOUT }) {
		CHECK(Camera::Pushed(state, Camera::FIRST_PERSON) == state);
		CHECK(Camera::Pushed(state, Camera::TRANSITION) == state);
	}
}

TEST("downed camera: with the push hooked, downed again at once on each help-up, the way back never loops")
{
	// The soak's repeated downs (0.16.0: 9 loops undone per soak): helped up, and hit again while the camera is still on
	// its way back. The second start pushes where the way back went, so its end goes there.
	Game game;
	auto now = Start();
	game.body.pushHook = true;
	game.body.camera.current = DownRules::Camera::FIRST_PERSON;
	game.body.transitionFrames = 5;
	game.Run(now, 1s);
	for (int round = 0; round < 5; ++round) {
		game.body.LethalHit();
		game.Run(now, 1s);
		REQUIRE(game.self.Now() == Phase::kDown);
		REQUIRE(game.Revived(now));
		game.Frame(now);  // the stand-up: the camera's transition back begins
		now += FRAME;
		game.Frame(now);
		now += FRAME;
		REQUIRE(game.self.Now() == Phase::kUp);
		REQUIRE(game.body.camera.current == DownRules::Camera::TRANSITION);
		game.body.LethalHit();  // the hit again, the transition still running
		CHECK(game.body.camera.current == DownRules::Camera::BLEEDOUT);
		CHECK(game.body.camera.returns == std::vector<int>{ DownRules::Camera::FIRST_PERSON });
		CHECK(!game.body.camera.Loops());
		game.Run(now, 1s);
		REQUIRE(game.Revived(now));
		game.Run(now, 3s);
		CHECK(game.body.camera.current == DownRules::Camera::FIRST_PERSON);
	}
	CHECK(game.self.cameraFixes == 0);
	CHECK(game.transitionEnds == 0);
	CHECK(game.body.camera.returns.empty());
	CHECK(game.kills == 0);
}

TEST("downed camera: a bleed-out's death camera, started in the down's way back, pushes the view only with the push hooked")
{
	// The menu check's deaths (0.16.0: one loop undone per death): the kill ends the down, whose camera goes back by its
	// transition, and the death camera (VATS's) starts over it a frame or two later.
	for (const bool hooked : { false, true }) {
		Game game;
		auto now = Start();
		game.body.pushHook = hooked;
		game.body.deathCamera = true;
		game.body.transitionFrames = 5;
		game.Run(now, 1s);
		game.body.LethalHit();
		game.Run(now, DownRules::BLEEDOUT_TIME + 1s);
		REQUIRE(game.kills == 1);
		REQUIRE(game.body.dead);
		CHECK(game.body.camera.current == DownRules::Camera::VATS);
		// Either way the stack ends with the view: the hook pushes it, or (the engine alone) the net puts it there.
		CHECK(game.body.camera.returns == std::vector<int>{ DownRules::Camera::THIRD_PERSON });
		CHECK(game.self.cameraFixes == (hooked ? 0u : 1u));
	}
}

TEST("downed camera: the animated camera started in a help-up's way back is never pushed as its own way back")
{
	// The animated camera's start (+1028720) points the transition at the animated camera, then pushes the current state:
	// in a help-up's way back that is the transition. The hook leaves that push as the engine has it (keeping the target
	// would put the animated camera on the stack, which nothing looks for), and the net sends it to the view.
	constexpr int ANIMATED = 7;
	Game game;
	auto now = Start();
	game.body.pushHook = true;
	game.body.camera.current = DownRules::Camera::FIRST_PERSON;
	game.body.transitionFrames = 5;
	game.Run(now, 1s);
	game.body.LethalHit();
	game.Run(now, 1s);
	REQUIRE(game.Revived(now));
	game.Frame(now);
	now += FRAME;
	REQUIRE(game.body.camera.current == DownRules::Camera::TRANSITION);
	game.body.camera.transitionTo = ANIMATED;
	game.body.Push();
	game.body.camera.current = ANIMATED;
	CHECK(game.body.camera.returns == std::vector<int>{ DownRules::Camera::TRANSITION });
	game.Frame(now);
	now += FRAME;
	CHECK(game.self.cameraFixes == 1);
	CHECK(game.body.camera.returns == std::vector<int>{ DownRules::Camera::FIRST_PERSON });
}

// ---- a script's "not essential" left on the player (DiMA's memories) ------------------------------------------------------------

TEST("downed: a script's 'not essential' left on the player is taken away once it has stood, while downed mode wants them essential")
{
	// DiMA's memories set the player essential going in and not essential coming out, and leave that: it outweighs the base
	// form's flag downed mode sets, so every lethal hit after killed outright.
	using DownRules::EssentialOverride;
	DownRules::NotEssentialLeft left;
	auto now = Start();
	CHECK(!left.Frame(true, EssentialOverride::kNone, now));
	CHECK(!left.Frame(true, EssentialOverride::kEssential, now));  // inside the memory: essential, left alone
	for (auto t = 0ms; t < DownRules::NotEssentialLeft::WAIT; t += FRAME) {
		CHECK(!left.Frame(true, EssentialOverride::kNotEssential, now + t));  // out of it: not yet
	}
	CHECK(left.Frame(true, EssentialOverride::kNotEssential, now + DownRules::NotEssentialLeft::WAIT));
	CHECK(left.cleared == 1);
	// Taken away (none now): nothing more; one set again later (the next memory, a load of a save from before) waits its own time.
	CHECK(!left.Frame(true, EssentialOverride::kNone, now + 4s));
	CHECK(!left.Frame(true, EssentialOverride::kNotEssential, now + 10s));
	CHECK(!left.Frame(true, EssentialOverride::kNotEssential, now + 12s));
	CHECK(left.Frame(true, EssentialOverride::kNotEssential, now + 13s));
	CHECK(left.cleared == 2);
}

TEST("downed: a 'not essential' is left alone while downed mode doesn't want the player essential, and a short one is never taken")
{
	using DownRules::EssentialOverride;
	DownRules::NotEssentialLeft left;
	auto now = Start();
	// Outside a session (or out of revives, or bleeding out to the kill): the player is the game's own, as it would be alone.
	for (int i = 0; i < 100; ++i) {
		CHECK(!left.Frame(false, EssentialOverride::kNotEssential, now + i * FRAME));
	}
	// A script that makes the player not essential to kill them (KillEssential: SetEssential(false), then Kill): the kill
	// comes within the moment and the override is gone with the death (not wanted: dying), so nothing is taken.
	now += 1min;
	CHECK(!left.Frame(true, EssentialOverride::kNotEssential, now));
	CHECK(!left.Frame(true, EssentialOverride::kNotEssential, now + 1s));
	CHECK(!left.Frame(false, EssentialOverride::kNotEssential, now + 1100ms));
	// The wait starts over when it is wanted again, and when the override went away in between.
	CHECK(!left.Frame(true, EssentialOverride::kNotEssential, now + 1200ms));
	CHECK(!left.Frame(true, EssentialOverride::kNotEssential, now + 4s));
	CHECK(!left.Frame(true, EssentialOverride::kNone, now + 4100ms));
	CHECK(!left.Frame(true, EssentialOverride::kNotEssential, now + 4200ms));
	CHECK(!left.Frame(true, EssentialOverride::kNotEssential, now + 7s));
	CHECK(left.Frame(true, EssentialOverride::kNotEssential, now + 7200ms));
	CHECK(left.cleared == 1);
}

// ---- a mark somebody else left on the player's form (another co-op mod's in the save, the console's) -------------------------------

TEST("downed: another's essential or protected mark is taken off while friends are here, and ours stands in for it")
{
	using DownRules::BaseMarks;
	const BaseMarks foreign{ .essential = true };
	CHECK(!BaseMarks{}.Others());
	CHECK(foreign.Others());
	CHECK(BaseMarks{ .protectedFlag = true }.Others());
	const BaseMarks ours{ .essential = true, .essentialOurs = true };
	CHECK(!ours.Others());
	CHECK(DownRules::TakesMark(true, false, foreign));
	CHECK(!DownRules::TakesMark(false, false, foreign));  // alone, or with revive off: left as it is
	CHECK(!DownRules::TakesMark(true, true, foreign));    // a script keeps them essential on their reference (DiMA's memories)

	DownRules::MarksHeld held;
	CHECK(!held.Take(false, false, foreign).essential);
	CHECK(!held.Any());
	const auto off = held.Take(true, false, BaseMarks{ .essential = true, .protectedFlag = true });
	CHECK(off.essential);
	CHECK(off.protectedFlag);
	CHECK(held.taken == 1);
	// Ours is on the same bit now: nothing more to take, and what is held stays held.
	const auto again = held.Take(true, false, BaseMarks{ .essential = true, .essentialOurs = true });
	CHECK(!again.essential);
	CHECK(!again.protectedFlag);
	CHECK(held.Any());
	CHECK(held.taken == 1);
	// A down is ours from here on: said, and helped or ended like any other.
	DownRules::Self self;
	const auto      now = Start();
	CHECK(self.Frame({ .enabled = true }, now).essential == std::optional<bool>{ true });
	CHECK(self.Frame({ .enabled = true, .essential = true, .down = true }, now + FRAME).wentDown);
	CHECK(self.WaitsForHelp());
}

TEST("downed: another's mark is in the save as it was, and taken off again after it")
{
	using DownRules::BaseMarks;
	DownRules::MarksHeld held;
	(void)held.Take(true, false, BaseMarks{ .essential = true, .protectedFlag = true });
	held.Drop(BaseMarks{ .essential = true, .essentialOurs = true });  // the save's look first: ours still on the bit
	const auto on = held.GiveBack();
	CHECK(on.essential);
	CHECK(on.protectedFlag);
	CHECK(!held.Any());
	CHECK(!held.GiveBack().essential);  // once
	// The frame after the save: the mark is there again, ours is not.
	const auto off = held.Take(true, false, BaseMarks{ .essential = true, .protectedFlag = true });
	CHECK(off.essential);
	CHECK(off.protectedFlag);
	CHECK(held.taken == 2);
}

TEST("downed: before a load another's mark goes back, and nothing of it is held into the loaded game")
{
	using DownRules::BaseMarks;
	DownRules::MarksHeld held;
	(void)held.Take(true, false, BaseMarks{ .protectedFlag = true });
	const auto on = held.GiveBack();
	CHECK(!on.essential);  // only what was taken
	CHECK(on.protectedFlag);
	// The loaded character has none: none is made up, alone or with friends.
	CHECK(!held.Take(true, false, BaseMarks{}).protectedFlag);
	const auto none = held.GiveBack();
	CHECK(!none.essential);
	CHECK(!none.protectedFlag);
	CHECK(held.taken == 1);
}

TEST("downed: a mark turned off by the console while ours stood on its bit is not given back")
{
	using DownRules::BaseMarks;
	const BaseMarks cured{ .essentialOurs = true };
	CHECK(DownRules::Cured(cured));
	CHECK(!DownRules::Cured(BaseMarks{ .essential = true, .essentialOurs = true }));
	CHECK(!DownRules::Cured(BaseMarks{}));
	DownRules::MarksHeld held;
	(void)held.Take(true, false, BaseMarks{ .essential = true, .protectedFlag = true });
	(void)held.Take(true, false, cured);
	const auto on = held.GiveBack();
	CHECK(!on.essential);
	CHECK(on.protectedFlag);
	// The console's word and the save in one frame: the save's own look finds it.
	(void)held.Take(true, false, BaseMarks{ .essential = true });
	held.Drop(cured);
	CHECK(!held.Any());
}

TEST("downed: the engine's recovery turned off by somebody else is on again while friends are here")
{
	CHECK(DownRules::TakesNoRecovery(true, false, true, false));
	CHECK(!DownRules::TakesNoRecovery(true, false, true, true));    // our own stay-down
	CHECK(!DownRules::TakesNoRecovery(false, false, true, false));  // alone
	CHECK(!DownRules::TakesNoRecovery(true, true, true, false));    // a script's own down
	CHECK(!DownRules::TakesNoRecovery(true, false, false, false));

	// Taken once, and off again for a save and once the friends are gone: a script may have meant it.
	DownRules::MarksHeld held;
	CHECK(!held.TakeNoRecovery(false, false, true, false));
	CHECK(!held.Any());
	CHECK(held.TakeNoRecovery(true, false, true, false));
	CHECK(!held.TakeNoRecovery(true, false, false, false));  // on by now
	CHECK(!held.TakeNoRecovery(true, false, true, true));    // our own stay-down is never taken for theirs
	const auto on = held.GiveBack();
	CHECK(on.noRecovery);
	CHECK(!on.essential);
	CHECK(!held.GiveBack().noRecovery);
	// Our own alone: nothing is given back.
	CHECK(!held.TakeNoRecovery(true, false, true, true));
	CHECK(!held.GiveBack().noRecovery);
}

TEST("downed: a friend who joins as another's mark holds the player down gets a down of ours, essential from that frame on")
{
	DownRules::MarksHeld held;
	DownRules::Self      self;
	auto                 now = Start();
	// Alone, down by the mark: theirs, nothing of ours.
	CHECK(!self.Frame({ .down = true }, now).wentDown);
	// The friend is here. The mark comes off before the step, and the step asks for ours in the same frame.
	now += FRAME;
	CHECK(held.Take(true, false, DownRules::BaseMarks{ .essential = true }).essential);
	const auto joined = self.Frame({ .enabled = true, .down = true }, now);
	CHECK(joined.essential == std::optional<bool>{ true });
	CHECK(!joined.wentDown);
	// The next one finds ours on, and the down is said, held and waited in like any other.
	now += FRAME;
	const auto ours = self.Frame({ .enabled = true, .essential = true, .down = true }, now);
	CHECK(ours.wentDown);
	CHECK(ours.stayDown == std::optional<bool>{ true });
	CHECK(self.WaitsForHelp());
}

TEST("downed: a help-up is taken only from a friend beside us, never from across the map or another space")
{
	CHECK(DownRules::HelpFromBeside(250.0f));                        // beside us, as their game helped
	CHECK(DownRules::HelpFromBeside(DownRules::HELP_UP_REACH));      // their stand-in a moment behind them here
	CHECK(!DownRules::HelpFromBeside(DownRules::HELP_UP_REACH + 1.0f));
	CHECK(!DownRules::HelpFromBeside(40000.0f));                     // a modified game using up our revives
	CHECK(!DownRules::HelpFromBeside(std::nullopt));                 // in another cell or worldspace
	CHECK(!DownRules::HelpFromBeside(std::numeric_limits<float>::quiet_NaN()));
}

TEST("downed: only a magic effect that asks for an essential actor is told no about our player, so a Stimpak leaves their radiation (#1073)")
{
	CHECK(!DownRules::EssentialAnswer(true, true, true));   // a Stimpak's companion effect
	CHECK(DownRules::EssentialAnswer(true, false, true));   // a cryo critical's "not essential", the bleed-out's idles: the engine's yes stands
	CHECK(DownRules::EssentialAnswer(true, true, false));   // another mod made them essential: the game's own answer
	CHECK(!DownRules::EssentialAnswer(false, true, true));  // never essential where the engine says not
	CHECK(!DownRules::EssentialAnswer(false, false, false));

	// The comparisons the game's data has: "= 1" asks for essential, "= 0" and "<> 1" for not.
	CHECK(DownRules::AsksForEssential(0, 1.0f));
	CHECK(!DownRules::AsksForEssential(0, 0.0f));
	CHECK(!DownRules::AsksForEssential(1, 1.0f));
	// Other ways to say it.
	CHECK(DownRules::AsksForEssential(1, 0.0f));
	CHECK(DownRules::AsksForEssential(2, 0.0f));
	CHECK(DownRules::AsksForEssential(3, 1.0f));
	CHECK(!DownRules::AsksForEssential(3, 0.0f));  // always
	CHECK(!DownRules::AsksForEssential(4, 1.0f));
	CHECK(!DownRules::AsksForEssential(5, 0.0f));
	CHECK(!DownRules::AsksForEssential(7, 1.0f));  // no comparison the game has
}

TEST("downed: the HUD's notices are seen in a down of ours, and otherwise as the engine has it (#1424)")
{
	using DownRules::NoticesShown;
	constexpr std::int32_t ALIVE = 0;
	// Down, the engine hides them (its IsDead says dead).
	CHECK(NoticesShown(false, true, DownRules::LIFE_ESSENTIAL_DOWN, true, true));
	CHECK(!NoticesShown(false, true, DownRules::LIFE_ESSENTIAL_DOWN, false, true));  // no notice is up
	CHECK(!NoticesShown(false, true, DownRules::LIFE_ESSENTIAL_DOWN, true, false));  // a mode of the HUD without notices
	CHECK(!NoticesShown(false, false, DownRules::LIFE_ESSENTIAL_DOWN, true, true));  // a down that isn't ours (alone, a script's)
	// Dead, or up: the engine's word.
	CHECK(!NoticesShown(false, true, DownRules::LIFE_DYING, true, true));
	CHECK(!NoticesShown(false, true, DownRules::LIFE_DEAD, true, true));
	CHECK(!NoticesShown(false, true, ALIVE, true, true));
	CHECK(NoticesShown(true, false, ALIVE, true, true));
}

TEST("downed: the game's own line is left out in a down of ours only (#1424)")
{
	using DownRules::SkipsGameLine;
	CHECK(SkipsGameLine(true, DownRules::LIFE_ESSENTIAL_DOWN));
	CHECK(!SkipsGameLine(false, DownRules::LIFE_ESSENTIAL_DOWN));  // alone, or a script's
	CHECK(!SkipsGameLine(true, DownRules::LIFE_DYING));
	CHECK(!SkipsGameLine(true, 0));
}
