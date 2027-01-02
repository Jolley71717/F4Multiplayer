#include "Test.h"
#include "game/SwitchLook.h"
#include "game/WorkshopApply.h"

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// How a copy of a friend's switch looks: its graph told by the copy's open flag.
namespace
{
	using namespace SwitchLook;
	using PowerTold = WorkshopPower::Told;

	const Key               SWITCH{ 2, 0xFF000A01 };
	const Key               OTHER{ 2, 0xFF000A02 };
	const Clock::time_point START{ 100s };

	// A copy as the game has it: a graph of a switch, which starts on and knows TurnOff and TurnOn, each only from the other.
	struct Copy
	{
		std::uintptr_t      graph = 1;
		std::optional<bool> open = false;
		bool                off = false;            // what its lever shows
		bool                knowsOpen = false;      // a door's graph: Open and Close
		bool                darkRefuses = false;    // takes nothing until it is powered
		bool                powerAwaited = false;
		PowerTold           power = PowerTold::kNothing;
	};

	struct Game
	{
		std::map<Key, Copy>      copies;
		std::vector<std::string> told;  // every event given, taken or not

		std::uintptr_t      Graph(const Key& a_key) { return copies[a_key].graph; }
		std::optional<bool> Open(const Key& a_key) { return copies[a_key].open; }
		bool                PowerAwaited(const Key& a_key) { return copies[a_key].powerAwaited; }
		PowerTold           Power(const Key& a_key, std::uintptr_t) { return copies[a_key].power; }
		bool                Tell(const Key& a_key, std::string_view a_event)
		{
			told.emplace_back(a_event);
			auto& copy = copies[a_key];
			if (copy.darkRefuses && copy.power != PowerTold::kPowered) {
				return false;
			}
			const bool off = a_event == (copy.knowsOpen ? "Open" : "TurnOff");
			const bool on = a_event == (copy.knowsOpen ? "Close" : "TurnOn");
			if ((off && copy.off) || (on && !copy.off) || (!off && !on)) {
				return false;
			}
			copy.off = off;
			return true;
		}
	};

	// Refreshes for a_for, as often as it looks.
	void Run(Mirror& a_mirror, Game& a_game, Clock::time_point& a_now, Clock::duration a_for)
	{
		for (const auto end = a_now + a_for; a_now < end; a_now += REFRESH) {
			a_mirror.Refresh(a_game, a_now);
		}
	}
}

TEST("switch look: a copy's lever follows its state, each turn told once")
{
	Mirror m;
	Game   g;
	auto   now = START;
	REQUIRE(m.Track(SWITCH));
	Run(m, g, now, 5s);
	CHECK(!g.copies[SWITCH].off);
	CHECK((g.told == std::vector<std::string>{ "Close", "TurnOn" }));  // on as a graph starts: refused, and not asked again
	CHECK(m.Shows(SWITCH) == true);

	g.told.clear();
	g.copies[SWITCH].open = true;
	Run(m, g, now, 5s);
	CHECK(g.copies[SWITCH].off);
	CHECK((g.told == std::vector<std::string>{ "Open", "TurnOff" }));

	g.told.clear();
	g.copies[SWITCH].open = false;
	Run(m, g, now, 5s);
	CHECK(!g.copies[SWITCH].off);
	CHECK((g.told == std::vector<std::string>{ "Close", "TurnOn" }));
	CHECK(m.Told() == 2u);
	CHECK(m.Refused() == 0u);
}

TEST("switch look: a copy that was off before it was drawn is shown off, and again with each new graph")
{
	Mirror m;
	Game   g;
	auto   now = START;
	m.Track(SWITCH);
	g.copies[SWITCH] = { .graph = 0, .open = true };
	Run(m, g, now, 20s);
	CHECK(g.told.empty());  // no graph yet: waited for, at no cost
	CHECK(!m.Shows(SWITCH));

	g.copies[SWITCH].graph = 7;
	Run(m, g, now, 1s);
	CHECK(g.copies[SWITCH].off);

	g.copies[SWITCH].graph = 8;  // its cell loaded again
	g.copies[SWITCH].off = false;
	Run(m, g, now, 1s);
	CHECK(g.copies[SWITCH].off);

	g.copies[SWITCH].off = false;  // a save loaded, the new graph at the old one's address
	m.Invalidate();
	Run(m, g, now, 1s);
	CHECK(g.copies[SWITCH].off);

	g.copies[SWITCH].graph = 0;  // its cell unloaded, and the next graph made where the old one was
	Run(m, g, now, 1s);
	g.copies[SWITCH].graph = 8;
	g.copies[SWITCH].off = false;
	Run(m, g, now, 1s);
	CHECK(g.copies[SWITCH].off);

	// One that came back off, as it was kept, while its builder turned it on.
	g.copies[SWITCH].graph = 9;
	g.copies[SWITCH].open = false;
	Run(m, g, now, 1s);
	CHECK(!g.copies[SWITCH].off);
}

TEST("switch look: a new graph is shown its power first, but not waited for without end")
{
	Mirror m;
	Game   g;
	auto   now = START;
	m.Track(SWITCH);
	g.copies[SWITCH] = { .open = true, .powerAwaited = true };
	Run(m, g, now, 1s);
	CHECK(g.told.empty());
	g.copies[SWITCH].power = PowerTold::kUnpowered;
	Run(m, g, now, 1s);
	CHECK(g.copies[SWITCH].off);

	m.Track(OTHER);
	g.copies[OTHER] = { .open = true, .powerAwaited = true };
	Run(m, g, now, POWER_FIRST - REFRESH);
	CHECK(!g.copies[OTHER].off);
	Run(m, g, now, 1s);
	CHECK(g.copies[OTHER].off);
}

TEST("switch look: one that won't turn off is asked a few times, and again when its power is another")
{
	Mirror m;
	Game   g;
	auto   now = START;
	m.Track(SWITCH);
	g.copies[SWITCH] = { .open = true, .darkRefuses = true, .power = PowerTold::kUnpowered };
	Run(m, g, now, 60s);
	CHECK(g.told.size() == 2u * MAX_TRIES);
	CHECK(m.Refused() == 1u);
	CHECK(m.Shows(SWITCH) == false);

	g.copies[SWITCH].power = PowerTold::kPowered;
	Run(m, g, now, 1s);
	CHECK(g.copies[SWITCH].off);
	CHECK(m.Shows(SWITCH) == true);

	// Shown, its power going and coming (a save's hush does that to every copy) moves no lever.
	g.told.clear();
	g.copies[SWITCH].power = PowerTold::kUnpowered;
	Run(m, g, now, 1s);
	g.copies[SWITCH].power = PowerTold::kPowered;
	Run(m, g, now, 1s);
	CHECK(g.told.empty());
}

TEST("switch look: one told off that refuses on is asked again")
{
	Mirror m;
	Game   g;
	auto   now = START;
	m.Track(SWITCH);
	g.copies[SWITCH].open = true;
	Run(m, g, now, 1s);
	REQUIRE(g.copies[SWITCH].off);
	g.copies[SWITCH].darkRefuses = true;  // still turning
	g.copies[SWITCH].open = false;
	Run(m, g, now, 2s);
	CHECK(g.copies[SWITCH].off);
	CHECK(m.Shows(SWITCH) == false);
	g.copies[SWITCH].darkRefuses = false;
	Run(m, g, now, 2s);
	CHECK(!g.copies[SWITCH].off);
}

TEST("switch look: a door's graph takes Open and Close, and is given nothing else")
{
	Mirror m;
	Game   g;
	auto   now = START;
	m.Track(SWITCH);
	g.copies[SWITCH] = { .open = true, .knowsOpen = true };
	Run(m, g, now, 1s);
	CHECK(g.copies[SWITCH].off);
	g.copies[SWITCH].open = false;
	Run(m, g, now, 1s);
	CHECK(!g.copies[SWITCH].off);
	CHECK((g.told == std::vector<std::string>{ "Open", "Close" }));
}

TEST("switch look: a scrapped one is forgotten, and no more are kept than there is room for")
{
	Mirror m;
	m.Track(SWITCH);
	WorkshopApply::ForgetStates(SWITCH, m);
	CHECK(m.Size() == 0u);
	for (std::uint32_t i = 0; i < MAX_MIRRORED; ++i) {
		REQUIRE((m.Track({ 1, 0xFF000000 + i })));
	}
	CHECK(!m.Track(SWITCH));
	CHECK((m.Track({ 1, 0xFF000000 })));
	m.Clear();
	CHECK(m.Size() == 0u);
}
