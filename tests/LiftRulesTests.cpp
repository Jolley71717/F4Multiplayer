// A lift goes to the same floor in every game (game/LiftRules.h).

#include "Test.h"

#include "game/LiftRules.h"

#include <vector>

using namespace std::chrono_literals;
using namespace LiftRules;

namespace
{
	using Clock = std::chrono::steady_clock;

	// One game's lift, as its script runs it, and what our side does with a friend's press.
	struct Game
	{
		Kind                   kind = Kind::kSimple;
		bool                   top = false;
		int                    left = 0;  // ticks of the ride still to go
		std::optional<Waiting> waiting;
		int                    rides = 0;

		Reading Read() const
		{
			return kind == Kind::kDoors ? ReadingOf(kind, "Busy", top, left > 0, left > 0, false) : ReadingOf(kind, left > 0 ? "busy" : "WaitingForActivate", top, false, false, false);
		}
		void Script(Button a_button)
		{
			const auto goal = a_button == Button::kTop ? true : a_button == Button::kBottom ? false : !top;
			if (left > 0 || goal == top) {
				return;
			}
			left = 10;
			++rides;
			if (kind == Kind::kDoors) {
				top = goal;  // as the car leaves
			}
		}
		LiftFloor Press(Button a_button)
		{
			const auto floor = Goal(kind, a_button, Read());
			Script(a_button);
			if (floor != LiftFloor::kNone) {
				waiting.reset();
			}
			return floor;
		}
		void Hear(Button a_button, LiftFloor a_floor)
		{
			switch (Decide(kind, a_button, a_floor, Read())) {
			case Do::kPress:
			case Do::kAsBefore:
				waiting.reset();
				Script(a_button);
				break;
			case Do::kWait:
				waiting = Waiting{ static_cast<std::uint32_t>(a_button), 2, a_floor, {} };
				break;
			default:
				waiting.reset();
			}
		}
		void Tick()
		{
			if (left > 0 && --left == 0 && kind != Kind::kDoors) {
				top = !top;
			}
			if (left == 0 && waiting) {
				const auto press = *waiting;
				Hear(static_cast<Button>(press.ref), press.floor);
			}
		}
	};

	void Run(std::vector<Game>& a_games, int a_ticks)
	{
		for (int i = 0; i < a_ticks; ++i) {
			for (auto& game : a_games) {
				game.Tick();
			}
		}
	}
}

TEST("LiftRules: a lift is known by its script, in any case of its letters, and its buttons by the link they hang on")
{
	REQUIRE(ScriptOf("elevatormasterscript"));
	CHECK(ScriptOf("elevatormasterscript")->kind == Kind::kDoors);
	CHECK(ScriptOf("dlc01:dlc01_simpleelevatormasterscript")->kind == Kind::kSimple);
	CHECK(!ScriptOf("PowerLiftMiniCartScript"));
	CHECK(ButtonOf(Kind::kSimple, LINK_2) == Button::kToggle);
	CHECK(ButtonOf(Kind::kSimple, LINK_1) == Button::kNone);  // its platform helper
	CHECK(ButtonOf(Kind::kDoors, LINK_1) == Button::kToggle);
	CHECK(ButtonOf(Kind::kDoors, LINK_2) == Button::kTop);
	CHECK(ButtonOf(Kind::kDoors, LINK_3) == Button::kBottom);
	CHECK(ButtonOf(Kind::kDoors, LINK_4) == Button::kTopDoor);
	CHECK(ButtonOf(Kind::kDoors, LINK_5) == Button::kBottomDoor);
	CHECK(ButtonOf(Kind::kDoors, 0) == Button::kNone);
	CHECK(ButtonOf(Kind::kStage, LINK_1) == Button::kBottom);
}

TEST("LiftRules: the floor a press goes to, asked before or after the script took it")
{
	for (const bool top : { false, true }) {
		const auto there = FloorOf(!top);
		CHECK(Goal(Kind::kSimple, Button::kToggle, { .top = top }) == there);
		CHECK(Goal(Kind::kSimple, Button::kToggle, { .top = top, .busy = true }) == there);
		CHECK(Goal(Kind::kDoors, Button::kToggle, { .top = top, .busy = true }) == there);  // the doors shut, the car not gone yet
		CHECK(Goal(Kind::kDoors, Button::kToggle, { .top = top, .busy = true, .riding = true }) == LiftFloor::kNone);
		CHECK(Goal(Kind::kDoors, Button::kTopDoor, { .top = top }) == LiftFloor::kTop);
		CHECK(Goal(Kind::kDoors, Button::kBottom, { .top = top, .off = true }) == LiftFloor::kNone);
		CHECK(Goal(Kind::kStage, top ? Button::kBottom : Button::kTop, { .top = top, .busy = true }) == there);
		CHECK(Goal(Kind::kStage, top ? Button::kTop : Button::kBottom, { .top = top, .busy = true }) == LiftFloor::kNone);  // only its message, or dropped
		CHECK(Goal(Kind::kSimple, Button::kNone, { .top = top }) == LiftFloor::kNone);
	}
}

TEST("LiftRules: with anything unknown a press is replayed as before, and a lift that is switched off stays")
{
	const Reading bottom{};
	CHECK(Decide(Kind::kSimple, Button::kToggle, LiftFloor::kNone, bottom) == Do::kAsBefore);
	CHECK(Decide(Kind::kSimple, Button::kToggle, LiftFloor::kTop, std::nullopt) == Do::kAsBefore);
	CHECK(Decide(Kind::kSimple, Button::kNone, LiftFloor::kTop, bottom) == Do::kAsBefore);
	CHECK(Decide(Kind::kDoors, Button::kToggle, LiftFloor::kTop, Reading{ .off = true }) == Do::kNothing);
	CHECK(Decide(Kind::kDoors, Button::kToggle, LiftFloor::kBottom, bottom) == Do::kNothing);
	CHECK(Decide(Kind::kDoors, Button::kBottom, LiftFloor::kBottom, bottom) == Do::kPress);  // it opens the doors
	CHECK(Decide(Kind::kStage, Button::kBottom, LiftFloor::kBottom, bottom) == Do::kNothing);
	CHECK(Decide(Kind::kSimple, Button::kToggle, LiftFloor::kTop, Reading{ .busy = true }) == Do::kWait);
}

TEST("LiftRules: three games' lifts end at the floor of the last press, whoever presses, from floors that differ, and through a press made while another's car runs")
{
	for (const auto kind : { Kind::kSimple, Kind::kDoors, Kind::kStage }) {
		for (int start = 0; start < 8; ++start) {
			for (int presser = 0; presser < 3; ++presser) {
				std::vector<Game> games(3);
				for (int i = 0; i < 3; ++i) {
					games[i].kind = kind;
					games[i].top = (start >> i & 1) != 0;
				}
				const auto press = [&](int a_who) {
					const auto floor = games[a_who].Press(Button::kToggle);
					Run(games, 2);  // the trip
					for (int i = 0; i < 3; ++i) {
						if (i != a_who) {
							games[i].Hear(Button::kToggle, floor);
						}
					}
				};
				const bool goal = !games[presser].top;
				press(presser);
				Run(games, 9);  // the presser's car has just stopped, the others' run still
				CHECK(games[presser].left == 0);
				CHECK(games[presser].top == goal);
				press(presser);  // back at once: the others drop nothing
				Run(games, 40);
				for (const auto& game : games) {
					CHECK(game.top == !goal);
					CHECK(!game.waiting);
					CHECK(game.left == 0);
				}
				press((presser + 1) % 3);  // and another takes it up again
				Run(games, 40);
				for (const auto& game : games) {
					CHECK(game.top == goal);
				}
			}
		}
	}
}

TEST("LiftRules: two who press at the same time send both cars one way, once")
{
	for (const auto kind : { Kind::kSimple, Kind::kDoors }) {
		std::vector<Game> games(2, Game{ .kind = kind });
		const auto        first = games[0].Press(Button::kToggle);
		const auto        second = games[1].Press(Button::kToggle);
		Run(games, 2);
		games[0].Hear(Button::kToggle, second);
		games[1].Hear(Button::kToggle, first);
		Run(games, 40);
		for (const auto& game : games) {
			CHECK(game.top);
			CHECK(game.rides == 1);
		}
	}
}

TEST("LiftRules: a press waits a minute at most")
{
	const auto    t0 = Clock::now();
	const Waiting press{ 1, 2, LiftFloor::kTop, t0 };
	CHECK(!Expired(press, t0 + 59s));
	CHECK(Expired(press, t0 + 61s));
}

TEST("LiftRules: a door is used from its front or from outside, by its heading")
{
	constexpr float HALF = 1.5707963f;
	CHECK(InFrontOf(0, 0, 0, 0, 50));  // heading 0 looks along +y, a quarter turn along +x
	CHECK(!InFrontOf(0, 0, 0, 0, -50));
	CHECK(InFrontOf(0, 0, HALF, 50, 0));
	CHECK(!InFrontOf(0, 0, HALF, -50, 0));
}

TEST("LiftRules: a load elevator's panel is replayed only with our player in the same car")
{
	const At door{ 0, 0, 0 };
	const At panel{ 60, -100, 50 };
	CHECK(InSameCar({ -20, -80, 0 }, panel, door, 0));
	CHECK(!InSameCar({ 0, 60, 0 }, panel, door, 0));        // just outside the door
	CHECK(!InSameCar({ 0, -2000, 0 }, panel, door, 0));     // across the building
	CHECK(!InSameCar({ -20, -80, 512 }, panel, door, 0));   // a floor up
	CHECK(InSameCar({ -20, 80, 0 }, { 60, 100, 50 }, door, 0));  // whichever way the door is turned
}

TEST("LiftRules: a press on a button that rides with its car counts at the top of the shaft too")
{
	constexpr float REACH = 1500.0f;
	const At        ref{ 0, 0, 870.9f };       // where the button was placed, at the bottom
	const At        top{ 0, 0, 4321.8f };      // where it is drawn with the car up
	const At        presser{ 60, 0, 4260 };
	CHECK(Apart(presser, ref, ref) > REACH);
	CHECK(Apart(presser, ref, top) < 100.0f);
	CHECK(PressedBeside(presser, ref, top, false, REACH));
	// Our car is still at the bottom: a press that names its floor counts all the same, a plain button's does not.
	CHECK(PressedBeside(presser, ref, ref, true, REACH));
	CHECK(!PressedBeside(presser, ref, ref, false, REACH));
	// From across the map neither does.
	CHECK(!PressedBeside({ 9000, 0, 870 }, ref, top, true, REACH));
}

TEST("LiftRules: a lift with its only button on the car goes with us, waits when we are beside it, and comes back for us")
{
	REQUIRE(ScriptOf("dn161powerliftbutton"));
	CHECK(ScriptOf("DN161PowerLiftButton")->kind == Kind::kCar);
	// Its first ride: closed until the quest opens it, down once, and busy till the script is done with it.
	CHECK(CarReading("QuestState", true, false, false).off);
	const auto first = CarReading("queststate", true, false, true);
	CHECK(first.top);  // the script's IsAtBottom says true from the start
	CHECK(!first.off);
	CHECK(Decide(Kind::kCar, Button::kToggle, LiftFloor::kBottom, first) == Do::kPress);
	CHECK(Decide(Kind::kCar, Button::kToggle, LiftFloor::kBottom, CarReading("QuestState", true, false, false)) == Do::kNothing);
	CHECK(Decide(Kind::kCar, Button::kToggle, LiftFloor::kBottom, CarReading("QuestState", true, true, true)) == Do::kWait);
	CHECK(Goal(Kind::kCar, Button::kToggle, first) == LiftFloor::kBottom);
	CHECK(Goal(Kind::kCar, Button::kToggle, CarReading("QuestState", true, true, true)) == LiftFloor::kBottom);  // the script took our press already
	// After it, up and down.
	for (const bool bottom : { false, true }) {
		const auto here = CarReading("PostQuestState", bottom, true, true);
		const auto there = bottom ? LiftFloor::kTop : LiftFloor::kBottom;
		CHECK(here.top == !bottom);
		CHECK(Goal(Kind::kCar, Button::kToggle, here) == there);
		CHECK(Goal(Kind::kCar, Button::kToggle, CarReading("DoNothing", bottom, true, true)) == there);
		CHECK(Decide(Kind::kCar, Button::kToggle, there, here, false) == Do::kPress);
		CHECK(Decide(Kind::kCar, Button::kToggle, there, here, true) == Do::kNothing);  // it would leave us
		CHECK(Decide(Kind::kCar, Button::kToggle, FloorOf(here.top), here, false) == Do::kNothing);
	}
	CHECK(!LeavesUs(Kind::kCar, true, 30.0f));
	CHECK(LeavesUs(Kind::kCar, false, 30.0f));
	CHECK(!LeavesUs(Kind::kCar, false, 3300.0f));  // the car is at the other end: a friend's ride brings it to us
	CHECK(!LeavesUs(Kind::kDoors, false, 30.0f));  // those have a call button at each floor
}

TEST("LiftRules: a car's button is dead only while blocked for a first ride that another game had")
{
	CHECK(ButtonDead("QuestState", true, false, true, true));
	CHECK(!ButtonDead("QuestState", true, false, false, true));     // the quest hasn't come to it
	CHECK(!ButtonDead("QuestState", true, true, true, true));       // our own ride runs
	CHECK(!ButtonDead("QuestState", true, false, true, false));     // open already
	CHECK(!ButtonDead("QuestState", false, false, true, true));     // its script has not set it up
	CHECK(!ButtonDead("PostQuestState", true, true, true, true));
	CHECK(StagesOf(true).open == 410);
	CHECK(StagesOf(true).left == 415);
	CHECK(StagesOf(false).left == 450);
}
