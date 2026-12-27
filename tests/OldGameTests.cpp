// The experimental core for old Fallout 4, 1.10.163 (src/oldgame/OldGameRules.h): off by default, never in a session with
// the current game, and what it does with a friend's state.

#include "ServerFixture.h"
#include "SourceTree.h"
#include "StartupCheck.h"
#include "oldgame/DevRules.h"
#include "oldgame/OldGameRules.h"
#include "oldgame/Parts.h"

#include <cmath>
#include <format>
#include <fstream>
#include <limits>
#include <numbers>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using namespace TestServer;
using namespace std::chrono_literals;

namespace
{
	const std::vector<std::string> ORDER{ "Fallout4.esm", "DLCRobot.esm", "|light|", "ccBGSFO4001-PipBoy(Black).esl" };

	// What the old game's core says hello with (OldGame.cpp), and what the current game does (Session.cpp).
	Protocol::Hello OldHello(std::string a_name, const std::vector<std::string>& a_order = ORDER)
	{
		auto hello = Fixture::MakeHello(std::move(a_name));
		hello.gameVersion = OldGameRules::GAME_VERSION;
		hello.contentHash = OldGameRules::SessionHash(a_order);
		return hello;
	}

	Protocol::Hello NewHello(std::string a_name)
	{
		auto hello = Fixture::MakeHello(std::move(a_name));
		hello.contentHash = Protocol::LoadOrderHash(ORDER);
		hello.plugins = ORDER;
		return hello;
	}

	std::string Refusal(Fixture& a_f, PeerId a_peer, const Protocol::Hello& a_hello)
	{
		a_f.fake->Connect(a_peer);
		a_f.fake->Deliver(a_peer, Protocol::Encode(a_hello));
		const auto packet = a_f.fake->WaitFor(a_peer, Type(MT::kReject));
		const auto reject = packet ? Protocol::DecodeReject(*packet) : std::nullopt;
		return reject ? reject->reason : "";
	}

	bool RefusedForOrder(Fixture& a_f, PeerId a_peer, const Protocol::Hello& a_hello)
	{
		return Refusal(a_f, a_peer, a_hello).starts_with(Protocol::REJECT_LOAD_ORDER);
	}

	bool RefusedForGame(Fixture& a_f, PeerId a_peer, const Protocol::Hello& a_hello)
	{
		return GameCheck::ReadRefusal(Refusal(a_f, a_peer, a_hello)).has_value();
	}

	// The same hello with no word of the game's version: the hash alone must keep the games apart.
	Protocol::Hello Unnamed(Protocol::Hello a_hello)
	{
		a_hello.gameVersion.clear();
		return a_hello;
	}
}

TEST("old game: off unless the ini turns it on")
{
	CHECK(!OldGameRules::Enabled(""));
	CHECK(!OldGameRules::Enabled("bHost = true\n"));
	CHECK(!OldGameRules::Enabled("bExperimentalOldGame = false\n"));
	CHECK(!OldGameRules::Enabled("bExperimentalOldGame =\n"));
	CHECK(!OldGameRules::Enabled("# bExperimentalOldGame = true\n"));
	CHECK(OldGameRules::Enabled("bHost = false\r\nbExperimentalOldGame = true\r\n"));
	CHECK(OldGameRules::Enabled("bExperimentalOldGame=TRUE"));
	CHECK(OldGameRules::Enabled("bExperimentalOldGame = 1\n"));
}

TEST("old game: the ini the mod writes doesn't have the setting, so nobody turns it on by accident")
{
	const auto root = SourceTree::Root();
	REQUIRE(root);
	const auto ini = SourceTree::Read(*root / "dist" / "F4Multiplayer.ini");
	CHECK(!ini.empty());
	CHECK(ini.find(OldGameRules::SETTING) == std::string::npos);
	CHECK(!OldGameRules::Enabled(ini));
}

TEST("old game: the log says how to try it on 1.10.163 only, and the mod is still off there")
{
	StartupCheck::Facts facts;
	const auto says = [&] {
		return std::ranges::any_of(StartupCheck::Lines(facts), [](const auto& a_line) { return a_line.text.find(OldGameRules::SETTING) != std::string::npos; });
	};
	facts.game = StartupCheck::OLD_GAME;
	facts.libraryFound = true;
	CHECK(says());
	CHECK(StartupCheck::Check(facts) == StartupCheck::Problem::kOldGen);
	CHECK(StartupCheck::LibraryProblem(facts) == StartupCheck::Problem::kNone);
	facts.libraryWhole = false;
	CHECK(StartupCheck::LibraryProblem(facts) == StartupCheck::Problem::kLibraryDamaged);
	facts.libraryFound = false;
	CHECK(StartupCheck::LibraryProblem(facts) == StartupCheck::Problem::kNoLibrary);
	for (const StartupCheck::Version other : { StartupCheck::GAME, StartupCheck::Version{ 1, 10, 984, 0 }, StartupCheck::Version{ 1, 10, 162, 0 } }) {
		facts.game = other;
		CHECK(!says());
	}
}

TEST("old game: two old games with the same plugins share a session")
{
	Fixture f;
	REQUIRE(f.Join(1, OldHello("Alice")));
	REQUIRE(f.Join(2, OldHello("Bob")));
	CHECK(RefusedForOrder(f, 3, OldHello("Carol", { "Fallout4.esm" })));
}

TEST("old game: refused by a session of the current game, with the same plugins too")
{
	Fixture f;
	REQUIRE(f.Join(1, NewHello("Alice")));
	CHECK(RefusedForGame(f, 2, OldHello("Bob")));
	REQUIRE(f.Join(3, NewHello("Carol")));
	CHECK(RefusedForOrder(f, 4, Unnamed(OldHello("Dave"))));
}

TEST("old game: the current game is refused by a session an old game began")
{
	Fixture f;
	REQUIRE(f.Join(1, OldHello("Alice")));
	CHECK(RefusedForGame(f, 2, NewHello("Bob")));
}

TEST("old game: an old game on a server the current game left empty begins a session of its own")
{
	Fixture f;
	REQUIRE(f.Join(1, NewHello("Alice")));
	f.fake->Drop(1);
	REQUIRE(f.fake->Settle());
	REQUIRE(f.Join(2, OldHello("Bob")));
	CHECK(RefusedForGame(f, 3, NewHello("Alice")));
}

TEST("old game: only what the core handles is heard")
{
	CHECK(OldGameRules::Hears(MT::kWelcome));
	CHECK(OldGameRules::Hears(MT::kPasswordProof));
	CHECK(OldGameRules::Hears(MT::kPlayerStates));
	CHECK(OldGameRules::Hears(MT::kPlayerLoading));
	CHECK(OldGameRules::Hears(MT::kPlayerEquipment));
	CHECK(OldGameRules::Hears(MT::kWorldState));
	CHECK(OldGameRules::Hears(MT::kActorDied));
	CHECK(OldGameRules::Hears(MT::kActorDamaged));
	CHECK(!OldGameRules::Hears(MT::kSpawned));
	CHECK(!OldGameRules::Hears(MT::kQuestStage));
	CHECK(!OldGameRules::Hears(MT::kPlayerDamaged));
	CHECK(!OldGameRules::Hears(MT::kPluginTable));
}

TEST("old game: a friend is shown in our place, near enough to be loaded")
{
	using OldGameRules::ShowsHere;
	const OldGameRules::Spot us{ 0, 0x3C, 1000.0f, 1000.0f, 0.0f };
	CHECK(ShowsHere(us, { 0, 0x3C, 1500.0f, 1000.0f, 0.0f }, false));
	CHECK(!ShowsHere(us, { 0, 0x3D, 1500.0f, 1000.0f, 0.0f }, false));      // another worldspace
	CHECK(!ShowsHere(us, { 0x1234, 0, 1500.0f, 1000.0f, 0.0f }, false));    // inside
	CHECK(!ShowsHere({}, {}, false));                                      // nowhere, both
	CHECK(ShowsHere({ 0x1234, 0 }, { 0x1234, 0, 50.0f }, false));
	// One already shown is kept a little further out, so it doesn't come and go at the edge.
	const OldGameRules::Spot edge{ 0, 0x3C, 1000.0f + (OldGameRules::PLACE_WITHIN + OldGameRules::KEEP_WITHIN) / 2.0f, 1000.0f, 0.0f };
	CHECK(!ShowsHere(us, edge, false));
	CHECK(ShowsHere(us, edge, true));
	CHECK(!ShowsHere(us, { 0, 0x3C, 1001.0f + OldGameRules::KEEP_WITHIN, 1000.0f, 0.0f }, true));
	CHECK(!ShowsHere(us, { 0, 0x3C, std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f }, true));
}

TEST("old game: the way someone goes against the way they face")
{
	const auto near = [](float a_one, float a_other) {
		const float d = std::abs(a_one - a_other);
		return d < 0.001f || d > 0.999f;  // a turn is a circle
	};
	constexpr float EAST = std::numbers::pi_v<float> / 2.0f;
	CHECK(OldGameRules::Direction(0.0f, 0.0f, 1.0f) == 0.0f);
	CHECK(near(OldGameRules::Direction(0.0f, 100.0f, 0.0f), 0.0f));     // north, facing north
	CHECK(near(OldGameRules::Direction(100.0f, 0.0f, 0.0f), 0.25f));    // to the right
	CHECK(near(OldGameRules::Direction(0.0f, -100.0f, 0.0f), 0.5f));    // backwards
	CHECK(near(OldGameRules::Direction(-100.0f, 0.0f, 0.0f), 0.75f));   // to the left
	CHECK(near(OldGameRules::Direction(100.0f, 0.0f, EAST), 0.0f));     // east, facing east
	CHECK(OldGameRules::Direction(1.0f, 1.0f, std::numeric_limits<float>::quiet_NaN()) == 0.0f);
}

TEST("old game: the legs are told once as they start or stop, and again now and then")
{
	using Tell = OldGameRules::Legs::Tell;
	OldGameRules::Legs legs;
	const auto         start = OldGameRules::Clock::now();
	CHECK(legs.Next(0.0f, start) == Tell::kStop);
	CHECK(legs.Next(0.0f, start + 100ms) == Tell::kNothing);
	CHECK(legs.Next(200.0f, start + 200ms) == Tell::kStart);
	CHECK(legs.Next(200.0f, start + 300ms) == Tell::kNothing);
	CHECK(legs.Next(200.0f, start + 2300ms) == Tell::kStillMoving);
	CHECK(legs.Next(0.0f, start + 2400ms) == Tell::kStop);
	CHECK(legs.Next(std::numeric_limits<float>::quiet_NaN(), start + 2500ms) == Tell::kNothing);  // no speed: standing
}

TEST("old game: the legs walk or run by the friend's pace, and a new body's graph is told which")
{
	OldGameRules::Legs legs;
	const auto         start = OldGameRules::Clock::now();
	CHECK(!legs.Pace(100.0f, 0, start));  // a walk, which it starts as
	CHECK(legs.gait == Gait::Kind::kWalk);
	bool changed = false;
	for (int i = 1; i <= 60; ++i) {
		changed = legs.Pace(370.0f, 0, start + i * 33ms) || changed;
	}
	CHECK(changed);
	CHECK(legs.gait == Gait::Kind::kRun);
	CHECK(legs.Pace(100.0f, Gait::MOVE_WALKING, start + 2100ms));  // the friend's own game says walking
	CHECK(legs.gait == Gait::Kind::kWalk);
	CHECK(OldGameRules::Legs{}.Next(100.0f, start) == OldGameRules::Legs::Tell::kStart);  // a new body is told, whatever the last one was
}

TEST("old game: a stand-in crouches and stands up as its friend does, and a new body is told which")
{
	OldGameRules::Legs legs;
	CHECK(legs.Stance(false).tell);  // a new body: upright, whatever it was built with
	CHECK(!legs.Stance(false).tell);
	CHECK(legs.Stance(true).tell);
	CHECK(legs.sneaking);
	CHECK(!legs.Stance(true).tell);
	CHECK(legs.Stance(false).tell);
	CHECK(!legs.sneaking);
	legs = {};
	CHECK(legs.Stance(true).tell);  // placed while they crouch
}

TEST("old game: a crouch holds against the engine's own update, and is told once")
{
	// The engine's side, as Actor::Update has it (+D7B020, ID 534717): an actor that sneaks and is not meant to, or the other
	// way round, is made to by ActionSneak. The graph's own event sets the stance.
	struct Engine
	{
		bool meant = false;
		bool stance = false;
		int  actions = 0;

		void Update()
		{
			if (meant != stance) {
				stance = meant;
				++actions;
			}
		}
	};
	Engine             engine;
	OldGameRules::Legs legs;
	int                told = 0;
	int                stood = 0;
	for (int frame = 0; frame < 600; ++frame) {  // 10 s of a friend who crouches, then 10 s upright
		const bool sneaks = frame < 300;
		const auto crouch = legs.Stance(sneaks);
		engine.meant = crouch.meant;
		if (crouch.tell) {
			++told;
			engine.stance = sneaks;
		}
		engine.Update();
		stood += engine.stance != sneaks ? 1 : 0;
	}
	CHECK(told == 2);
	CHECK(stood == 0);
	CHECK(engine.actions == 0);
}

TEST("old game: the gait's events go to a graph that set off or had left its gait, and not to one that refused")
{
	using Legs = OldGameRules::Legs;
	CHECK(Legs::SendGait(Legs::Tell::kStart, false, true, false));
	CHECK(Legs::SendGait(Legs::Tell::kNothing, false, true, true));
	CHECK(Legs::SendGait(Legs::Tell::kStillMoving, true, true, false));
	CHECK(!Legs::SendGait(Legs::Tell::kStillMoving, false, true, false));
	CHECK(!Legs::SendGait(Legs::Tell::kNothing, false, true, false));
	CHECK(!Legs::SendGait(Legs::Tell::kStop, true, false, true));
}

TEST("old game: the crouch's lines in the log thin out")
{
	int lines = 0;
	for (std::uint32_t i = 1; i <= 5000; ++i) {
		lines += OldGameRules::Loggable(i, 20) ? 1 : 0;
	}
	CHECK(OldGameRules::Loggable(20, 20));
	CHECK(!OldGameRules::Loggable(21, 20));
	CHECK(lines == 120);
}

TEST("old game: every address a part needs was read in both games' code")
{
	const auto root = SourceTree::Root();
	REQUIRE(root);  // run the tests from the repository or its build folder
	std::ifstream           file(*root / "tools/oldgen/read.tsv");
	std::set<std::pair<std::uint64_t, std::uint64_t>> read;
	for (std::string line; std::getline(file, line);) {
		std::uint64_t      current = 0;
		std::uint64_t      old = 0;
		std::istringstream fields(line);
		if (fields >> current >> old) {
			read.emplace(old, current);
		}
	}
	REQUIRE(read.size() > 40u);
	int needs = 0;
	for (const auto& part : OldGameRules::PARTS) {
		CHECK(part.on || part.needs.empty());
		for (const auto& need : part.needs) {
			++needs;
			if (!read.contains({ need.id, need.current })) {
				Test::Fail(__FILE__, __LINE__, std::format("{} ({}) is needed by a part that is on and is not in tools/oldgen/read.tsv", need.name, need.id));
			}
		}
	}
	CHECK(needs > 50);
	for (const auto& need : OldGameRules::DEV) {
		CHECK(read.contains({ need.id, need.current }));
	}
}

TEST("old game's dev channel: around takes a radius or none, and tells the way to something as the player faces")
{
	using namespace OldGame::DevRules;
	CHECK(std::get<float>(ParseAround("")) == AROUND_RADIUS);
	CHECK(std::get<float>(ParseAround("800")) == 800.0f);
	for (const auto bad : { "0", "-5", "far", "800 2" }) {
		CHECK(std::get<std::string>(ParseAround(bad)).starts_with("error: "));
	}
	const auto east = Look(300.0f, 0.0f, 400.0f, 350.0f);
	CHECK(std::abs(east.distance - 500.0f) < 0.01f);
	CHECK(std::abs(east.bearing - 90.0f) < 0.01f);
	CHECK(std::abs(east.off - 100.0f) < 0.01f);  // to the right, the short way round
}

TEST("old game's dev channel: aimat's words")
{
	using namespace OldGame::DevRules;
	using Kind = AimCommand::Kind;
	const auto ok = [](std::string_view a_line) { return std::get<AimCommand>(ParseAim(a_line)); };
	CHECK(ok("").kind == Kind::kStatus);
	CHECK(ok("stop").kind == Kind::kStop);
	const auto nearest = ok("nearest");
	CHECK(nearest.kind == Kind::kNearest);
	CHECK(nearest.hold == AIM_FOR);
	CHECK(nearest.height == CHEST);
	CHECK(!nearest.fire);
	const auto one = ok("0001A2B3 5000 20 fire");
	CHECK(one.kind == Kind::kRef);
	CHECK(one.ref == 0x1A2B3u);
	CHECK(one.hold == std::chrono::milliseconds(5000));
	CHECK(one.height == 20.0f);
	CHECK(one.fire);
	CHECK(ok("nearest fire").fire);
	for (const auto bad : { "someone", "fire", "stop now", "nearest soon", "nearest 5000 high", "nearest 5000 20 30", "nearest -1" }) {
		CHECK(std::get<std::string>(ParseAim(bad)).starts_with("error: "));
	}
}

TEST("old game: the menu offers an address once")
{
	using List = std::vector<std::string>;
	const auto others = [](std::string_view a_own, const List& a_recent) { return OldGameRules::OtherAddresses(a_own, a_recent, 7779); };
	CHECK((others("127.0.0.1", { "127.0.0.1", "10.0.0.2" }) == List{ "10.0.0.2" }));
	CHECK((others("127.0.0.1", { "127.0.0.1:7779", "127.0.0.1:7780" }) == List{ "127.0.0.1:7780" }));  // the ini's port
	CHECK((others("Example.org:7779", { "example.org" }).empty()));
	CHECK((others("", { "example.org", "example.org:7779", "10.0.0.2" }) == List{ "example.org", "10.0.0.2" }));
	CHECK(others("127.0.0.1", {}).empty());
}

TEST("old game: the menu key counts as it goes down, not while it is held or as the game starts")
{
	OldGameRules::KeyPress key;
	CHECK(!key.Look(true));  // held as the first look is taken
	CHECK(!key.Look(false));
	CHECK(key.Look(true));
	CHECK(!key.Look(true));
	CHECK(!key.Look(false));
}

TEST("old game: Esc closes the menu a look after it comes up, and only if it went down with the menu open")
{
	OldGameRules::EscWatch esc;
	CHECK(!esc.Look(true, true));
	CHECK(!esc.Look(false, true));
	CHECK(esc.Look(false, true));
	CHECK(!esc.Look(false, true));  // once
	CHECK(!esc.Look(true, false));  // down in play, and the menu opened under it
	CHECK(!esc.Look(false, true));
	CHECK(!esc.Look(false, true));
	CHECK(!esc.Look(true, true));
	CHECK(!esc.Look(false, true));
	CHECK(!esc.Look(false, false));  // closed by something else meanwhile
}

TEST("old game: a stand-in's 3D is held from its gear's change on, for five seconds after the last one")
{
	const OldGameRules::Clock::time_point start{ 100h };
	OldGameRules::GearHold                hold;
	CHECK(!hold.Holds(start));  // nothing was done to it
	hold.Worked(start);
	CHECK(hold.Holds(start));  // the same frame
	CHECK(hold.Holds(start + 4999ms));
	CHECK(!hold.Holds(start + 5s));
	hold.Worked(start + 4s);  // the gun's new copy
	CHECK(hold.Holds(start + 8s));
	CHECK(!hold.Holds(start + 9s));
	hold = {};  // a new stand-in
	CHECK(!hold.Holds(start + 4s));
}

TEST("old game: the log says once that 3D is held, and once that all of it was let go of")
{
	using Say = OldGameRules::HoldLog::Say;
	OldGameRules::HoldLog log;
	CHECK(log.Look(0) == Say::kNothing);
	CHECK(log.Look(67) == Say::kHolds);
	CHECK(log.Look(69) == Say::kNothing);
	CHECK(log.Look(0) == Say::kLetGo);
	CHECK(log.Look(0) == Say::kNothing);
	CHECK(log.Look(1) == Say::kHolds);
}

// That code runs only in the old game, so here it is held where it is written.
TEST("old game: 3D is held before the engine is asked to drop it, let go of in every frame, and the main thread is known by then")
{
	const auto root = SourceTree::Root();
	REQUIRE(root);
	const auto body = [](const std::string& a_code, std::string_view a_from, std::string_view a_to) {
		const auto from = a_code.find(a_from);
		const auto to = from == std::string::npos ? from : a_code.find(a_to, from);
		return to == std::string::npos ? std::string{} : a_code.substr(from, to - from);
	};
	const auto core = SourceTree::Read(*root / "src/oldgame/OldGame.cpp");
	const auto gear = SourceTree::Read(*root / "src/oldgame/Gear.cpp");
	const auto plugin = SourceTree::Read(*root / "src/main.cpp");
	const auto bury = body(core, "void Bury(", "void Graves(");
	CHECK(bury.find("Drop3D::Hold(ref.get())") < bury.find("ref->Disable()"));
	CHECK(body(core, "void Graves(", "void Settle(").contains("Drop3D::Hold(ref.get())"));
	CHECK(body(core, "void StandIns(", "// ---- the session ----").contains("worn.hold.Holds(a_now)"));
	const auto dress = body(gear, "void Dress(", "void Draw(");
	CHECK(dress.find("hold.Worked(a_now)") < dress.find("DressByEngine("));
	CHECK(dress.find("Drop3D::Hold(&a_standIn)") < dress.find("DressByEngine("));
	const auto frame = body(core, "void Frame()", "NestedPump::Range FunctionAt(");
	CHECK(frame.find("LetGoOfNodes();") < frame.find("if (loading)"));  // in a load and at the main menu too
	CHECK(frame.find("LetGoOfNodes();") < frame.find("StandIns(now)"));
	const auto load = body(plugin, "F4SE_PLUGIN_LOAD(", "CrashWatch::Install()");
	CHECK(load.find("mainThread = std::this_thread::get_id()") < load.find("OldGame::Load("));  // or Hold does nothing there
}

TEST("old game: every part that is off says why")
{
	for (const auto& part : OldGameRules::PARTS) {
		CHECK(!part.what.empty());
		CHECK(part.on == part.why.empty());
	}
}
