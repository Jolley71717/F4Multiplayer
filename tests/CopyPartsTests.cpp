// The parts a piece's script places at a copy of it, an elevator's buttons (src/game/CopyPartsRules.h). The model game below
// keeps the engine's rule that lost them: a cell's attach is told to the references it holds then, never to one made later.

#include "Test.h"

#include "game/CopyPartsRules.h"

#include <map>
#include <optional>
#include <string>
#include <thread>
#include <vector>

using namespace std::chrono_literals;

namespace
{
	const CopyParts::Clock::time_point T0{ 1h };

	struct Game
	{
		struct Elevator
		{
			bool here = true, has3D = true, bound = true, placed = false;
			int  buttons = 0;
		};
		std::map<std::uint32_t, Elevator>                    elevators;
		std::vector<std::pair<std::uint32_t, std::uint32_t>> queued;  // calls the VM hasn't run
		int                                                  given = 0;
		bool                                                 refuses = false;

		CopyParts::Facts Of(std::uint32_t a_copy)
		{
			const auto it = elevators.find(a_copy);
			return it == elevators.end() ? CopyParts::Facts{} : CopyParts::Facts{ it->second.here, it->second.has3D, it->second.bound, it->second.placed };
		}
		bool Give(std::uint32_t a_copy, std::uint32_t a_token)
		{
			if (refuses) {
				return false;
			}
			++given;
			queued.emplace_back(a_copy, a_token);
			return true;
		}
		// The script's OnCellAttach: its own guard, then two buttons.
		void OnCellAttach(std::uint32_t a_copy)
		{
			auto& elevator = elevators[a_copy];
			if (!elevator.placed) {
				elevator.placed = true;
				elevator.buttons += 2;
			}
		}
		void AttachCell()
		{
			for (auto& [copy, elevator] : elevators) {
				OnCellAttach(copy);
			}
		}
		void RunScripts(CopyParts::Book& a_book)
		{
			for (const auto& [copy, token] : std::exchange(queued, {})) {
				OnCellAttach(copy);
				a_book.Ran(copy, token);
			}
		}
	};
}

TEST("copy parts: a copy made in a cell already attached is given its buttons, one set, once")
{
	Game            game;
	CopyParts::Book book;
	game.AttachCell();
	game.elevators[0xFF000001] = {};  // made after the attach: the engine tells it nothing
	CHECK(game.elevators[0xFF000001].buttons == 0);
	book.Note(0xFF000001);
	CHECK(book.Look(game, T0) == 1);
	CHECK(book.Placing(0xFF000001, T0));
	CHECK(book.Look(game, T0 + 1s) == 0);  // asked already
	game.RunScripts(book);
	CHECK(game.elevators[0xFF000001].buttons == 2);
	CHECK(!book.Placing(0xFF000001, T0 + 1s));
	CHECK(book.Waiting() == 0);
	book.Note(0xFF000001);  // found again
	CHECK(book.Look(game, T0 + 2s) == 0);
	game.AttachCell();  // its cell attaches after a trip away
	CHECK(game.elevators[0xFF000001].buttons == 2);
	CHECK(game.given == 1);
}

TEST("copy parts: its 3D gone and back, and its cell gone and back, give a copy nothing more")
{
	Game            game;
	CopyParts::Book book;
	game.elevators[0xFF000001] = {};
	book.Note(0xFF000001);
	book.Look(game, T0);
	auto& elevator = game.elevators[0xFF000001];
	elevator.has3D = false;  // gone before the script has run
	CHECK(book.Look(game, T0 + 1s) == 0);
	game.RunScripts(book);
	for (auto at = T0 + 2s; at < T0 + 60s; at += 2s) {
		elevator.has3D = !elevator.has3D;
		if (elevator.has3D) {
			game.AttachCell();
			book.Note(0xFF000001);
		}
		CHECK(book.Look(game, at) == 0);
	}
	CHECK(game.given == 1);
	CHECK(elevator.buttons == 2);
}

TEST("copy parts: a copy whose cell the engine attaches before our look, or while its script runs, gets one set")
{
	Game            game;
	CopyParts::Book book;
	game.elevators[0xFF000001] = {};
	book.Note(0xFF000001);
	game.AttachCell();
	CHECK(book.Look(game, T0) == 0);
	CHECK(game.elevators[0xFF000001].buttons == 2);

	game.elevators[0xFF000002] = {};
	book.Note(0xFF000002);
	CHECK(book.Look(game, T0 + 1s) == 1);
	game.AttachCell();
	game.RunScripts(book);
	CHECK(game.elevators[0xFF000002].buttons == 2);
}

TEST("copy parts: waited for until the copy has its 3D and its script, and asked again when the VM refuses")
{
	Game            game;
	CopyParts::Book book;
	auto&           elevator = game.elevators[0xFF000001];
	elevator.has3D = false;
	book.Note(0xFF000001);
	CHECK(book.Look(game, T0) == 0);
	elevator.has3D = true;
	elevator.bound = false;
	CHECK(book.Look(game, T0 + 1s) == 0);
	elevator.bound = true;
	elevator.here = false;  // its cell is away
	CHECK(book.Look(game, T0 + 2s) == 0);
	elevator.here = true;
	game.refuses = true;
	CHECK(book.Look(game, T0 + 3s) == 0);
	CHECK(!book.Placing(0xFF000001, T0 + 3s));
	game.refuses = false;
	CHECK(book.Look(game, T0 + 3s + 1ms) == 0);  // looked at only so often
	CHECK(book.Look(game, T0 + 4s) == 1);
}

TEST("copy parts: a copy that already has its buttons, one a save held, is given no more")
{
	Game            game;
	CopyParts::Book book;
	game.elevators[0xFF000001] = { .placed = true, .buttons = 2 };
	book.Note(0xFF000001);
	CHECK(book.Look(game, T0) == 0);
	CHECK(book.Waiting() == 0);
}

TEST("copy parts: a copy going while its script places them is waited for, but not for ever")
{
	Game            game;
	CopyParts::Book book;
	game.elevators[0xFF000001] = {};
	book.Note(0xFF000001);
	book.Look(game, T0);
	book.Forget(0xFF000001);
	CHECK(book.Placing(0xFF000001, T0 + 1s));  // deleted now, it would leave the buttons placed after
	book.ForgetAll();
	CHECK(book.Placing(0xFF000001, T0 + 1s));
	CHECK(!book.Placing(0xFF000001, T0 + CopyParts::PLACING_AT_MOST));
	game.RunScripts(book);
	CHECK(!book.Placing(0xFF000001, T0 + 1s));
	book.Note(0xFF000002);  // one not asked yet
	book.Forget(0xFF000002);
	CHECK(book.Waiting() == 0);
}

TEST("copy parts: an answer to an earlier copy of the same id settles nothing")
{
	Game            game;
	CopyParts::Book book;
	game.elevators[0xFF000001] = {};
	book.Note(0xFF000001);
	book.Look(game, T0);
	const auto old = game.queued.front();
	book.Clear();  // another world, whose copy has the id
	book.Note(0xFF000001);
	book.Look(game, T0 + 1s);
	book.Ran(old.first, old.second);
	CHECK(book.Placing(0xFF000001, T0 + 1s));
}

TEST("copy parts: a press is judged on another thread than the main one, by what the main one last said")
{
	CopyParts::Pressable pressable;
	CHECK(pressable.Due(T0));
	CHECK(!pressable.Due(T0 + 1ms));
	const auto ask = [&](std::uint32_t a_copy) {
		std::optional<CopyParts::Pressable::Key> key;
		std::thread{ [&] { key = pressable.Of(a_copy); } }.join();
		return key;
	};
	CHECK(!ask(0xFF000001));
	pressable.Publish({ { 0xFF000001, { 2, 0xFF00B071 } }, { 0xFF000002, { 3, 0xFF00B071 } } });
	CHECK((ask(0xFF000001) == CopyParts::Pressable::Key{ 2, 0xFF00B071 }));
	CHECK((ask(0xFF000002) == CopyParts::Pressable::Key{ 3, 0xFF00B071 }));  // the same reference ID in another builder's world
	pressable.Forget(0xFF000001);
	CHECK(!ask(0xFF000001));
	pressable.Publish({ { 0xFF000001, { 2, 0xFF00B071 } } });  // the other lost its power
	CHECK(!ask(0xFF000002));
}

TEST("copy parts: a real press, off the main thread, is asked of the builder's game, once a press")
{
	struct Engine
	{
		bool                                                              shared = true;
		std::vector<std::pair<std::uint32_t, CopyParts::Pressable::Key>> asked;
		std::uint32_t PieceOf(int& a_part) { return a_part == 1 ? 0xFF000001 : a_part == 2 ? 0xFF000002 : 0; }  // 3: no part of anything
		bool          Shared(int&) { return shared; }
		void          Ask(int&, std::uint32_t a_copy, CopyParts::Pressable::Key a_key) { asked.emplace_back(a_copy, a_key); }
	} engine;
	CopyParts::Pressable pressable;
	pressable.Publish({ { 0xFF000001, { 2, 0xFF00B071 } } });
	const auto press = [&](int a_part) {
		bool taken = false;
		std::thread{ [&] { taken = CopyParts::TakePress(engine, pressable, a_part); } }.join();
		return taken;
	};
	CHECK(press(1));
	CHECK(engine.asked.size() == 1);
	CHECK(press(1));
	REQUIRE(engine.asked.size() == 2);
	CHECK((engine.asked[1] == std::pair{ std::uint32_t{ 0xFF000001 }, CopyParts::Pressable::Key{ 2, 0xFF00B071 } }));
	CHECK(!press(2));  // no power: the copy's own scripts say so
	CHECK(!press(3));
	engine.shared = false;
	CHECK(!press(1));
	CHECK(engine.asked.size() == 2);
}

TEST("copy parts: as a copy goes, every link goes before any part")
{
	struct Engine
	{
		std::vector<std::string> done;
		std::vector<int>         Of(int&) { return { 1, 2 }; }
		void                     Unlink(int&, int a_part) { done.push_back("unlink " + std::to_string(a_part)); }
		void                     Bury(int a_part) { done.push_back("bury " + std::to_string(a_part)); }
	} engine;
	int copy = 7;
	CHECK(CopyParts::TakeAway(engine, copy) == 2);
	CHECK((engine.done == std::vector<std::string>{ "unlink 1", "unlink 2", "bury 1", "bury 2" }));
}
