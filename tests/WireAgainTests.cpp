#include "Test.h"
#include "game/WireAgain.h"

#include <map>
#include <vector>

// Power wires looked at once more: one that shows nothing drawn again, one with no shape told once it has one.
namespace
{
	using namespace WireAgain;

	constexpr std::uint32_t WIRE = 0xFF000B01;
	constexpr std::uint32_t BENCH = 0x000250FE;
	constexpr std::uint32_t HANDLE = 77;
	const Clock::time_point START{ 100s };

	struct Game
	{
		std::map<std::uint32_t, std::uint32_t> handles{ { WIRE, HANDLE } };  // the wires that stand
		bool                                   shaped = false;
		bool                                   sends = true;
		int                                    looks = 0;
		std::vector<std::uint32_t>             told;
		Unshaped*                              noted = nullptr;  // told of the report, as the game's own report does

		bool Stands(std::uint32_t a_wire, std::uint32_t a_handle, std::uint32_t a_bench)
		{
			const auto it = handles.find(a_wire);
			return it != handles.end() && it->second == a_handle && a_bench == BENCH;
		}
		bool Shaped(std::uint32_t)
		{
			++looks;
			return shaped;
		}
		bool Report(std::uint32_t a_wire, std::uint32_t)
		{
			if (!sends) {
				return false;
			}
			told.push_back(a_wire);
			if (noted) {
				noted->Told(a_wire);
			}
			return true;
		}
	};
}

TEST("wire again: one that shows nothing is drawn again a few times, apart")
{
	Redraws r;
	CHECK(!r.Due(START, START + 500ms));
	CHECK(r.Asked() == 0);
	CHECK(r.Due(START, START + REDRAW_EVERY));
	CHECK(!r.Due(START, START + REDRAW_EVERY + 100ms));
	CHECK(r.Due(START, START + 2 * REDRAW_EVERY));
	CHECK(r.Due(START, START + 3 * REDRAW_EVERY));
	CHECK(r.Asked() == MAX_REDRAWS);
	CHECK(!r.Due(START, START + 60s));
	CHECK(r.Asked() == MAX_REDRAWS);
}

TEST("wire again: a wire with no shape is told once it has one")
{
	Unshaped u;
	Game     g;
	g.noted = &u;
	u.Refused(WIRE, HANDLE, BENCH, START);
	CHECK(u.Look(g, START + 1s) == 0u);
	CHECK(g.looks == 0);  // not yet
	CHECK(u.Look(g, START + LOOK_EVERY) == 0u);
	CHECK(u.Look(g, START + LOOK_EVERY + 1s) == 0u);
	CHECK(g.looks == 1);
	g.shaped = true;
	CHECK(u.Look(g, START + 2 * LOOK_EVERY) == 1u);
	CHECK((g.told == std::vector<std::uint32_t>{ WIRE }));
	CHECK(u.Size() == 0u);

	// One whose report couldn't go stays.
	g.noted = nullptr;
	g.sends = false;
	u.Refused(WIRE, HANDLE, BENCH, START);
	CHECK(u.Look(g, START + LOOK_EVERY) == 0u);
	CHECK(u.Size() == 1u);
	g.sends = true;
	CHECK(u.Look(g, START + 2 * LOOK_EVERY) == 1u);
	CHECK(u.Size() == 0u);
}

TEST("wire again: a wire that never gets a shape is let be, refused again meanwhile or not")
{
	Unshaped u;
	Game     g;
	auto     now = START;
	u.Refused(WIRE, HANDLE, BENCH, now);
	for (int i = 0; i < MAX_LOOKS + 5; ++i) {
		now += LOOK_EVERY;
		if (i < MAX_LOOKS) {
			u.Refused(WIRE, HANDLE, BENCH, now);  // keeps its count
		}
		u.Look(g, now);
	}
	CHECK(g.looks == MAX_LOOKS);
	CHECK(u.Size() == 0u);
	CHECK(u.GivenUp() == 1u);
}

TEST("wire again: one scrapped, told otherwise, or another's ID now is not told")
{
	Unshaped u;
	Game     g;
	g.shaped = true;
	u.Refused(WIRE, HANDLE, BENCH, START);
	g.handles[WIRE] = HANDLE + 1;  // another wire under its ID
	CHECK(u.Look(g, START + LOOK_EVERY) == 0u);
	CHECK(u.Size() == 0u);

	u.Refused(WIRE, HANDLE, BENCH, START);
	u.Refused(WIRE, HANDLE + 1, BENCH, START);  // that one refused too: it is looked at, not the old one
	CHECK(u.Size() == 1u);
	CHECK(u.Look(g, START + LOOK_EVERY) == 1u);

	u.Refused(WIRE, HANDLE + 1, BENCH, START);
	u.Told(WIRE);
	CHECK(u.Size() == 0u);

	for (std::uint32_t i = 0; i < MAX_KEPT + 5; ++i) {
		u.Refused(0xFF100000 + i, 1, BENCH, START);
	}
	CHECK(u.Size() == MAX_KEPT);
	u.Clear();
	CHECK(u.Size() == 0u);
	CHECK(g.told.size() == 1u);
}
