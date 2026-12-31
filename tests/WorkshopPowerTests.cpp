#include "Test.h"
#include "game/WorkshopPower.h"

#include <map>
#include <set>
#include <vector>

// Settlement power across games: no grid in a save names a friend's copy, and each builder's game says what is powered.
namespace
{
	using namespace WorkshopPower;
	using namespace std::chrono_literals;

	constexpr std::uint32_t GENERATOR = 0xFF000A01;  // a friend's generator: our copy of it
	constexpr std::uint32_t PYLON = 0xFF000A02;      // another copy
	constexpr std::uint32_t LIGHT = 0xFF000B01;      // our own light
	constexpr std::uint32_t WIRE = 0xFF000B02;       // our wire, from our light to their generator's copy

	// A settlement's power as the game keeps it, and our copies in it: wiring to a copy puts it on the grid, gives it
	// power links and links it to the workbench, as the game does.
	struct Settlement
	{
		Grid                    grid;
		std::set<std::uint32_t> copies{ GENERATOR, PYLON };
		std::set<std::uint32_t> wired;    // with power links
		std::set<std::uint32_t> benched;  // linked to the workbench
		std::set<std::uint32_t> stubborn;  // what the game won't take off
		std::set<std::uint32_t> deleted;
		std::set<std::uint32_t> retired;

		void Wire(std::uint32_t a_from, std::uint32_t a_to, std::uint32_t a_wire)
		{
			for (const auto id : { a_from, a_to }) {
				if (std::ranges::find(grid.nodes, id) == grid.nodes.end()) {
					grid.nodes.push_back(id);
				}
				wired.insert(id);
				benched.insert(id);
			}
			grid.edges.push_back({ a_from, a_to, a_wire });
			grid.edges.push_back({ a_to, a_from, a_wire });
			grid.powered = { a_from, a_to };
		}

		// What a save of it would hold: every reference the grid names.
		[[nodiscard]] std::vector<std::uint32_t> Saved() const { return Named(grid); }

		// The engine, as WorkshopPower asks it.
		Links LinksOf(std::uint32_t a_id) const
		{
			const auto named = Named(grid);
			return { std::ranges::find(named, a_id) != named.end(), wired.contains(a_id), benched.contains(a_id) };
		}

		std::uint32_t detaches = 0;  // the game's grid and wire code run on a copy

		void Detach(std::uint32_t a_id)
		{
			++detaches;
			if (stubborn.contains(a_id)) {
				return;
			}
			std::erase(grid.nodes, a_id);
			std::erase(grid.powered, a_id);
			std::erase_if(grid.edges, [&](const Edge& a_edge) { return a_edge.node == a_id || a_edge.connection == a_id || a_edge.connector == a_id; });
			wired.erase(a_id);
			benched.erase(a_id);
		}

		void Delete(std::uint32_t a_id)
		{
			copies.erase(a_id);
			deleted.insert(a_id);
		}

		void Retire(std::uint32_t a_id)
		{
			copies.erase(a_id);
			retired.insert(a_id);
		}

		std::vector<Grid>          Grids() const { return { grid }; }
		std::vector<std::uint32_t> Copies() const { return { copies.begin(), copies.end() }; }
		bool                       IsCopy(std::uint32_t a_id) const { return copies.contains(a_id); }
	};

	// What a save may never hold: a grid naming a reference that was deleted.
	bool SaveIsSound(const Settlement& a_s)
	{
		for (const auto id : a_s.Saved()) {
			if (a_s.deleted.contains(id)) {
				return false;
			}
		}
		return true;
	}
}

TEST("workshop power: a grid names its nodes, their links and the wires between them, each once")
{
	Grid grid;
	grid.nodes = { LIGHT, GENERATOR };
	grid.edges = { { LIGHT, GENERATOR, WIRE }, { GENERATOR, LIGHT, WIRE }, { LIGHT, PYLON, 0 } };
	grid.powered = { LIGHT };
	CHECK((Named(grid) == std::vector<std::uint32_t>{ GENERATOR, PYLON, LIGHT, WIRE }));
	const std::vector<Grid> grids{ grid, grid };
	CHECK((NamedWhere(std::span<const Grid>{ grids }, [](std::uint32_t a_id) { return a_id == GENERATOR || a_id == PYLON; }) ==
		   std::vector<std::uint32_t>{ GENERATOR, PYLON }));
}

TEST("workshop power: a copy wired into our grid is taken off it before it is deleted, so no save names it")
{
	Settlement s;
	s.Wire(LIGHT, GENERATOR, WIRE);
	CHECK(!SaveIsSound([&] { auto gone = s; gone.Delete(GENERATOR); return gone; }()));  // deleted as before: the save would name it
	Counts counts;
	CHECK(Remove(s, GENERATOR, counts) == Removal::kDelete);
	CHECK(s.deleted.contains(GENERATOR));
	CHECK(SaveIsSound(s));
	CHECK(!s.LinksOf(GENERATOR).Any());
	CHECK(counts.found == 1);
	CHECK(counts.detached == 1);
	CHECK(counts.retired == 0);
	CHECK(s.LinksOf(LIGHT).Any());  // our own light stays on our grid
}

TEST("workshop power: a copy on no grid is deleted as it always was")
{
	Settlement s;
	Counts     counts;
	CHECK(Remove(s, PYLON, counts) == Removal::kDelete);
	CHECK(s.deleted.contains(PYLON));
	CHECK(counts.found == 0);
}

TEST("workshop power: a copy the game won't take off its grid is only switched off, never deleted")
{
	Settlement s;
	s.Wire(LIGHT, GENERATOR, WIRE);
	s.stubborn.insert(GENERATOR);
	Counts counts;
	CHECK(Remove(s, GENERATOR, counts) == Removal::kRetire);
	CHECK(!s.deleted.contains(GENERATOR));
	CHECK(s.retired.contains(GENERATOR));
	CHECK(SaveIsSound(s));  // the grid names it, and it is still there under its own ID
	CHECK(counts.retired == 1);
}

TEST("workshop power: the audit finds copies on a grid, or with power links or a workbench of their own, and takes them off")
{
	Settlement s;
	s.Wire(LIGHT, GENERATOR, WIRE);
	s.benched.insert(PYLON);  // linked to the workbench only (a wire half strung)
	Counts counts;
	CHECK(Audit(s, counts).empty());
	CHECK(!s.LinksOf(GENERATOR).Any());
	CHECK(!s.LinksOf(PYLON).Any());
	CHECK(counts.detached == 2);
	CHECK(s.copies.size() == 2);  // still copies: nothing is deleted by an audit
	CHECK(s.deleted.empty());
	for (const auto id : s.Saved()) {
		CHECK(!s.IsCopy(id));
	}
	Counts again;
	CHECK(Audit(s, again).empty());
	CHECK(again.found == 0);  // nothing left to do
}

TEST("workshop power: the audit names the copies the game kept tied in")
{
	Settlement s;
	s.Wire(LIGHT, GENERATOR, WIRE);
	s.stubborn.insert(GENERATOR);
	Counts counts;
	CHECK((Audit(s, counts) == std::vector<std::uint32_t>{ GENERATOR }));
}

TEST("workshop power: a copy the game kept tied in is not taken off again by every audit, but still named")
{
	Settlement s;
	s.Wire(LIGHT, GENERATOR, WIRE);
	s.stubborn.insert(GENERATOR);
	Counts                  counts;
	std::set<std::uint32_t> kept;
	const auto              skip = [&](std::uint32_t a_id) { return kept.contains(a_id); };
	auto                    stuck = Audit(s, counts, skip);
	CHECK((stuck == std::vector<std::uint32_t>{ GENERATOR }));
	kept.insert(stuck.begin(), stuck.end());
	const auto detaches = s.detaches;
	for (int i = 0; i < 30; ++i) {  // a minute of the session's audits
		CHECK((Audit(s, counts, skip) == std::vector<std::uint32_t>{ GENERATOR }));
	}
	CHECK(s.detaches == detaches);  // its grid and wires were left alone
	CHECK(counts.found == 1);
	// The audit before a save still tries it.
	CHECK((Audit(s, counts) == std::vector<std::uint32_t>{ GENERATOR }));
	CHECK(s.detaches == detaches + 1);
}

TEST("workshop power: a session's end with copies wired in leaves a save whose grids name none of them")
{
	Settlement s;
	s.Wire(LIGHT, GENERATOR, WIRE);
	s.Wire(GENERATOR, PYLON, 0xFF000B03);
	Counts counts;
	for (const auto copy : s.Copies()) {
		Remove(s, copy, counts);
	}
	CHECK(s.copies.empty());
	CHECK(SaveIsSound(s));
	CHECK((s.Saved() == std::vector<std::uint32_t>{ LIGHT }) || (s.Saved() == std::vector<std::uint32_t>{}));
}

namespace
{
	struct OwnGame
	{
		std::map<std::uint32_t, bool> powered;
		std::uint32_t                 asked = 0;

		std::optional<bool> Powered(std::uint32_t a_ref)
		{
			++asked;
			const auto it = powered.find(a_ref);
			return it == powered.end() ? std::nullopt : std::optional{ it->second };
		}
	};
}

TEST("workshop power: the builder sends all its pieces first, then only what changed, and all again now and then")
{
	Reporter reporter;
	OwnGame  game;
	game.powered = { { LIGHT, true }, { 0xFF000B05, false } };
	CHECK(reporter.Track(LIGHT));
	CHECK(reporter.Track(0xFF000B05));
	CHECK(!reporter.Track(0));
	CHECK(!reporter.Track(0x14));  // the player
	const auto t0 = Clock::now();
	CHECK(reporter.Poll(game, t0).size() == 2);
	CHECK(reporter.Poll(game, t0 + 100ms).empty());  // not due
	CHECK(reporter.Poll(game, t0 + POLL).empty());   // nothing changed
	game.powered[LIGHT] = false;
	const auto changed = reporter.Poll(game, t0 + 2 * POLL);
	CHECK((changed == std::vector<Entry>{ { LIGHT, false } }));
	CHECK(reporter.Poll(game, t0 + SNAPSHOT).size() == 2);
	reporter.SendAll();  // someone joined
	CHECK(reporter.Poll(game, t0 + SNAPSHOT + POLL).size() == 2);
}

TEST("workshop power: a piece gone, or no longer ours, is forgotten")
{
	Reporter reporter;
	OwnGame  game;
	game.powered = { { LIGHT, true } };
	reporter.Track(LIGHT);
	reporter.Track(0xFF000B05);
	const auto t0 = Clock::now();
	CHECK(reporter.Poll(game, t0).size() == 1);
	CHECK(reporter.Size() == 1);
	CHECK(!reporter.Tracks(0xFF000B05));
}

TEST("workshop power: no more than MAX_TRACKED pieces are tracked")
{
	Reporter reporter;
	for (std::uint32_t i = 1; i <= MAX_TRACKED; ++i) {
		CHECK(reporter.Track(0xFF000000 + i));
	}
	CHECK(!reporter.Track(0xFF100000));
	CHECK(reporter.Track(0xFF000001));  // one tracked already
	CHECK(reporter.Size() == MAX_TRACKED);
}

TEST("workshop power: a big snapshot goes in packets of at most MAX_POWER_ENTRIES, each decoding back")
{
	std::vector<Entry> all;
	for (std::uint32_t i = 1; i <= 600; ++i) {
		all.push_back({ 0xFF000000 + i, i % 3 == 0 });
	}
	const auto chunks = Chunks(all);
	REQUIRE(chunks.size() == 3);
	std::vector<Entry> back;
	for (const auto& chunk : chunks) {
		CHECK(chunk.size() <= Protocol::MAX_POWER_ENTRIES);
		const auto decoded = Protocol::DecodePowerStates(Protocol::Encode(Protocol::PowerStates{ 7, chunk }, Protocol::MessageType::kWorkshopPower));
		REQUIRE(decoded.has_value());
		CHECK(decoded->playerId == 7u);
		back.insert(back.end(), decoded->entries.begin(), decoded->entries.end());
	}
	CHECK(back == all);
	CHECK(Chunks({}).empty());
}

namespace
{
	struct FriendGame
	{
		std::map<Key, std::uintptr_t> drawn;  // our copies' 3D
		std::map<Key, bool>           shown;
		bool                          graphReady = true;

		std::uintptr_t Drawn(const Key& a_key)
		{
			const auto it = drawn.find(a_key);
			return it == drawn.end() ? 0 : it->second;
		}

		bool Show(const Key& a_key, bool a_on)
		{
			if (!graphReady) {
				return false;
			}
			shown[a_key] = a_on;
			return true;
		}
	};

	constexpr std::uint32_t BUILDER = 2;
}

TEST("workshop power: a copy shows what its builder's game says, once it is drawn")
{
	Mirror     mirror;
	FriendGame game;
	const auto t0 = Clock::now();
	mirror.Set(BUILDER, { GENERATOR, true });
	CHECK(mirror.Refresh(game, t0) == 0);  // no copy here yet
	game.drawn[{ BUILDER, GENERATOR }] = 0x1000;
	CHECK(mirror.Refresh(game, t0 + 10ms) == 0);  // not due
	CHECK(mirror.Refresh(game, t0 + REFRESH) == 1);
	CHECK(game.shown.at({ BUILDER, GENERATOR }));
	CHECK(mirror.Refresh(game, t0 + 2 * REFRESH) == 0);  // shown: nothing to do
	mirror.Set(BUILDER, { GENERATOR, false });
	CHECK(mirror.Refresh(game, t0 + 3 * REFRESH) == 1);
	CHECK(!game.shown.at({ BUILDER, GENERATOR }));
}

TEST("workshop power: a copy drawn anew is shown again, and a graph not ready is tried again")
{
	Mirror     mirror;
	FriendGame game;
	const auto t0 = Clock::now();
	mirror.Set(BUILDER, { LIGHT, true });
	game.drawn[{ BUILDER, LIGHT }] = 0x1000;
	game.graphReady = false;
	CHECK(mirror.Refresh(game, t0) == 0);
	game.graphReady = true;
	CHECK(mirror.Refresh(game, t0 + REFRESH) == 1);
	game.shown.clear();
	game.drawn[{ BUILDER, LIGHT }] = 0x2000;  // its cell loaded again
	CHECK(mirror.Refresh(game, t0 + 2 * REFRESH) == 1);
	CHECK(game.shown.at({ BUILDER, LIGHT }));
	game.shown.clear();
	mirror.Invalidate();  // a save was loaded
	CHECK(mirror.Refresh(game, t0 + 3 * REFRESH) == 1);
}

TEST("workshop power: a copy whose game won't take it is let be after a few tries, until it is drawn anew")
{
	Mirror     mirror;
	FriendGame game;
	auto       t = Clock::now();
	mirror.Set(BUILDER, { PYLON, true });
	game.drawn[{ BUILDER, PYLON }] = 0x1000;
	game.graphReady = false;  // a piece with no graph: nothing to tell
	for (std::uint8_t i = 0; i < MAX_TRIES; ++i, t += REFRESH) {
		CHECK(mirror.Refresh(game, t) == 0);
	}
	CHECK(mirror.GivenUp() == 1);
	CHECK(mirror.Shown() == 1);
	game.graphReady = true;
	CHECK(mirror.Refresh(game, t) == 0);  // let be
	game.drawn[{ BUILDER, PYLON }] = 0x2000;
	CHECK(mirror.Refresh(game, t + REFRESH) == 1);  // drawn anew: tried again
}

TEST("workshop power: a copy the game keeps drawing anew is shown a few times, then let be for a while")
{
	Mirror     mirror;
	FriendGame game;
	auto       t = Clock::now();
	mirror.Set(BUILDER, { LIGHT, true });
	std::size_t shows = 0;
	std::uintptr_t model = 0x1000;
	for (int i = 0; i < 240; ++i, t += REFRESH) {  // a minute, a new 3D at every look
		game.drawn[{ BUILDER, LIGHT }] = model;
		model += 0x10;
		shows += mirror.Refresh(game, t);
	}
	CHECK(shows == 1u + MAX_REDRAWS);  // the first draw, then MAX_REDRAWS anew: no 3D lasted to be shown once more
	CHECK(mirror.RedrawsCapped() > 0);
	// Once the window is over it is shown again.
	t += REDRAW_WINDOW;
	game.drawn[{ BUILDER, LIGHT }] = model + 0x10;
	CHECK(mirror.Refresh(game, t) == 1);
}

TEST("workshop power: a copy drawn anew is shown once more when it has settled, so the game's own setup can't leave it dark")
{
	Mirror     mirror;
	FriendGame game;
	const Key  key{ BUILDER, LIGHT };
	auto       t = Clock::now();
	const auto showsFor = [&](Clock::duration a_for) {
		std::size_t shows = 0;
		for (const auto end = t + a_for; t < end; t += REFRESH) {
			shows += mirror.Refresh(game, t);
		}
		return shows;
	};
	mirror.Set(BUILDER, { LIGHT, true });  // a friend comes to a camp already lit
	game.drawn[key] = 0x1000;
	CHECK(showsFor(REFRESH) == 1);
	game.shown.clear();                 // the game's setup of the new 3D left it dark
	CHECK(showsFor(SETTLE - REFRESH) == 0);  // not settled yet
	CHECK(showsFor(REFRESH) == 1);
	CHECK(game.shown.at(key));
	CHECK(showsFor(2min) == 0);  // once: no more for the same 3D, nor for the snapshots saying the same
	mirror.Set(BUILDER, { LIGHT, true });
	CHECK(showsFor(SETTLE * 2) == 0);
	// Their generator goes off: the same 3D is shown so at once, with no show after.
	mirror.Set(BUILDER, { LIGHT, false });
	CHECK(showsFor(SETTLE * 2) == 1);
	CHECK(!game.shown.at(key));
	// Its cell loaded again, and a save loaded: each a show, and one more when settled.
	game.drawn[key] = 0x2000;
	CHECK(showsFor(SETTLE * 2) == 2);
	mirror.Invalidate();
	CHECK(showsFor(SETTLE * 2) == 2);
}

TEST("workshop power: a copy made anew just slower than it settles is shown no more than the redraw cap allows")
{
	Mirror     mirror;
	FriendGame game;
	auto       t = Clock::now();
	mirror.Set(BUILDER, { LIGHT, true });
	std::size_t    shows = 0;
	std::uintptr_t model = 0x1000;
	const auto     every = (SETTLE + REFRESH) / REFRESH;
	for (int i = 0; i < 200; ++i, t += REFRESH) {  // 50 s, under a window: a new 3D each SETTLE + REFRESH
		if (i % every == 0) {
			game.drawn[{ BUILDER, LIGHT }] = model;
			model += 0x10;
		}
		shows += mirror.Refresh(game, t);
	}
	CHECK(shows == 1u + MAX_REDRAWS);  // the first draw, then MAX_REDRAWS shows again, settled ones counted
	CHECK(mirror.RedrawsCapped() > 0);
}

TEST("workshop power: the redraw cap holds the same on a machine just booted, whose clock is near its epoch")
{
	// A copy's redraw window starts with its first redraw. It once started at the steady clock's epoch (a time point never set),
	// which on a machine up less than a window let the count run on past the cap and reset at the wrong moment.
	Mirror     mirror;
	FriendGame game;
	auto       t = Clock::time_point{} + REDRAW_WINDOW / 2;  // the window's length since the epoch falls inside the run
	mirror.Set(BUILDER, { LIGHT, true });
	std::size_t    shows = 0;
	std::uintptr_t model = 0x1000;
	const auto     every = (SETTLE + REFRESH) / REFRESH;
	for (int i = 0; i < 200; ++i, t += REFRESH) {
		if (i % every == 0) {
			game.drawn[{ BUILDER, LIGHT }] = model;
			model += 0x10;
		}
		shows += mirror.Refresh(game, t);
	}
	CHECK(shows == 1u + MAX_REDRAWS);
	CHECK(mirror.RedrawsCapped() > 0);
}

TEST("workshop power: a copy given up on is not shown once more when it settles")
{
	Mirror     mirror;
	FriendGame game;
	auto       t = Clock::now();
	mirror.Set(BUILDER, { PYLON, true });
	game.drawn[{ BUILDER, PYLON }] = 0x1000;
	game.graphReady = false;
	for (std::uint8_t i = 0; i < MAX_TRIES; ++i, t += REFRESH) {
		CHECK(mirror.Refresh(game, t) == 0);
	}
	CHECK(mirror.GivenUp() == 1);
	game.graphReady = true;
	std::size_t shows = 0;
	for (const auto end = t + SETTLE * 2; t < end; t += REFRESH) {
		shows += mirror.Refresh(game, t);
	}
	CHECK(shows == 0u);
}

TEST("workshop power: a builder who left has their copies shown no more, until their game speaks again")
{
	Mirror     mirror;
	FriendGame game;
	auto       t = Clock::now();
	mirror.Set(BUILDER, { LIGHT, true });
	mirror.Set(3, { PYLON, true });
	game.drawn[{ BUILDER, LIGHT }] = 0x1000;
	game.drawn[{ 3, PYLON }] = 0x2000;
	CHECK(mirror.Refresh(game, t) == 2);
	mirror.Freeze(BUILDER);
	game.drawn[{ BUILDER, LIGHT }] = 0x1100;  // its cell loaded again
	game.drawn[{ 3, PYLON }] = 0x2100;
	t += REFRESH;
	CHECK(mirror.Refresh(game, t) == 1);  // only the other builder's
	CHECK(mirror.Wanted({ BUILDER, LIGHT }) == std::optional{ true });  // kept for when they come back
	mirror.Set(BUILDER, { LIGHT, true });  // back: their join's snapshot
	t += REFRESH;
	CHECK(mirror.Refresh(game, t) == 1);
	CHECK(game.shown.at({ BUILDER, LIGHT }));
}

TEST("workshop power: two builders' pieces with the same ID are told apart; a scrapped piece is forgotten")
{
	Mirror     mirror;
	FriendGame game;
	mirror.Set(2, { LIGHT, true });
	mirror.Set(3, { LIGHT, false });
	CHECK(mirror.Wanted({ 2, LIGHT }) == std::optional{ true });
	CHECK(mirror.Wanted({ 3, LIGHT }) == std::optional{ false });
	mirror.Forget({ 2, LIGHT });
	CHECK(!mirror.Wanted({ 2, LIGHT }));
	CHECK(mirror.Size() == 1);
}

TEST("workshop power: a copy shown powered is shown unpowered for a save and powered again after it (a save keeps what its graph was told)")
{
	Mirror     mirror;
	FriendGame game;
	const Key  lit{ BUILDER, GENERATOR };
	const Key  dark{ BUILDER, LIGHT };
	auto       t = Clock::now();
	mirror.Set(BUILDER, { GENERATOR, true });
	mirror.Set(BUILDER, { LIGHT, false });
	game.drawn[lit] = 0x1000;
	game.drawn[dark] = 0x2000;
	CHECK(mirror.Refresh(game, t) == 2);
	CHECK(game.shown.at(lit));
	CHECK(!game.shown.at(dark));
	t += SETTLE * 2;
	CHECK(mirror.Refresh(game, t) == 2);  // each once more, settled
	game.shown.clear();
	CHECK(mirror.Hush(game, t) == 1);  // only the one running
	CHECK(!game.shown.at(lit));         // told unpowered: what the save keeps
	CHECK(!game.shown.contains(dark));
	CHECK(mirror.Hushed() == 1);
	CHECK(mirror.Hush(game, t) == 0);   // once for a save
	t += REFRESH;
	CHECK(mirror.Refresh(game, t) == 0);  // the save isn't over
	CHECK(!game.shown.at(lit));
	mirror.SaveDone();
	CHECK(mirror.Refresh(game, t) == 1);  // at once, not at the next look
	CHECK(game.shown.at(lit));
	t += SETTLE * 3;
	CHECK(mirror.Refresh(game, t) == 0);  // and no more
	CHECK(mirror.Hush(game, t) == 1);     // the next save hushes it again
	game.shown.clear();
	mirror.SaveDone();
	CHECK(mirror.Refresh(game, t + REFRESH) == 1);
	CHECK(game.shown.at(lit));
}

TEST("workshop power: a save's hush says what it touched and what it let be, and why (its log line)")
{
	Mirror     mirror;
	FriendGame game;
	constexpr std::uint32_t OTHER = 0xFF000B03;
	constexpr std::uint32_t FAR = 0xFF000B04;
	constexpr std::uint32_t DEAF = 0xFF000B05;
	const Key  lit{ BUILDER, GENERATOR };     // shown powered, drawn: hushed
	const Key  dark{ BUILDER, LIGHT };        // their game says unpowered: not looked at
	const Key  waiting{ BUILDER, PYLON };     // powered, never drawn here: not shown yet
	const Key  gone{ BUILDER, OTHER };        // shown powered, its cell gone since: not drawn here
	const Key  far{ BUILDER + 1, FAR };       // another builder's, shown powered: hushed
	const Key  deaf{ BUILDER + 1, DEAF };     // shown powered, the game won't take the hush
	auto       t = Clock::now();
	CHECK(mirror.LastHush() == HushTally{});  // no save yet
	for (const auto& key : { lit, waiting, gone, far, deaf }) {
		mirror.Set(key.first, { key.second, true });
	}
	mirror.Set(BUILDER, { LIGHT, false });
	game.drawn[lit] = 0x1000;
	game.drawn[dark] = 0x2000;
	game.drawn[gone] = 0x3000;
	game.drawn[far] = 0x4000;
	game.drawn[deaf] = 0x5000;
	CHECK(mirror.Refresh(game, t) == 5);
	game.drawn.erase(gone);

	struct HalfDeaf : FriendGame
	{
		Key deafTo;
		bool Show(const Key& a_key, bool a_on) { return a_key == deafTo ? false : FriendGame::Show(a_key, a_on); }
	};
	HalfDeaf half;
	half.drawn = game.drawn;
	half.deafTo = deaf;
	CHECK(mirror.Hush(half, t) == 2);
	auto expected = HushTally{ .kept = 6, .powered = 5, .stillHushed = 0, .notShown = 1, .notDrawn = 1, .hushed = 2, .refused = 1 };
	CHECK(mirror.LastHush() == expected);
	CHECK(!half.shown.at(lit));
	CHECK(!half.shown.at(far));
	CHECK(!half.shown.contains(deaf));

	// A second save before the first is over: the two hushed are left so (and still counted as powered), the refused one is
	// tried again.
	CHECK(mirror.Hush(game, t + REFRESH) == 1);
	expected = HushTally{ .kept = 6, .powered = 5, .stillHushed = 2, .notShown = 1, .notDrawn = 1, .hushed = 1, .refused = 0 };
	CHECK(mirror.LastHush() == expected);
	CHECK(mirror.Hushed() == 3);  // the total over both saves
}

TEST("workshop power: a copy hushed for a save is shown again after HUSH_LIMIT if nothing says the save is over")
{
	Mirror     mirror;
	FriendGame game;
	const Key  key{ BUILDER, GENERATOR };
	const auto t = Clock::now();
	mirror.Set(BUILDER, { GENERATOR, true });
	game.drawn[key] = 0x1000;
	CHECK(mirror.Refresh(game, t) == 1);
	CHECK(mirror.Hush(game, t) == 1);
	CHECK(mirror.Refresh(game, t + REFRESH) == 0);
	CHECK(!game.shown.at(key));
	CHECK(mirror.Refresh(game, t + HUSH_LIMIT + REFRESH) == 1);
	CHECK(game.shown.at(key));
}

TEST("workshop power: a frozen copy (its builder left) is hushed for a save and keeps what it showed after it")
{
	Mirror     mirror;
	FriendGame game;
	const Key  key{ BUILDER, GENERATOR };
	auto       t = Clock::now();
	mirror.Set(BUILDER, { GENERATOR, true });
	game.drawn[key] = 0x1000;
	CHECK(mirror.Refresh(game, t) == 1);
	mirror.Freeze(BUILDER);
	CHECK(mirror.Hush(game, t) == 1);
	CHECK(!game.shown.at(key));
	mirror.SaveDone();
	CHECK(mirror.Refresh(game, t + REFRESH) == 1);
	CHECK(game.shown.at(key));
	// Their game comes back while the copy is hushed (no save message yet): shown at once, not after the limit.
	mirror.Freeze(BUILDER);
	CHECK(mirror.Hush(game, t + 2 * REFRESH) == 1);
	mirror.Set(BUILDER, { GENERATOR, true });
	CHECK(mirror.Refresh(game, t + 3 * REFRESH) == 1);
	CHECK(game.shown.at(key));
	// A copy drawn anew between the hush and the show after is not shown again for it.
	CHECK(mirror.Hush(game, t + 4 * REFRESH) == 1);
	game.drawn[key] = 0x2000;
	mirror.SaveDone();
	CHECK(mirror.Refresh(game, t + 5 * REFRESH) == 1);
	CHECK(mirror.Refresh(game, t + 6 * REFRESH) == 0);
	// A second save while it is hushed renews the hush: the first one's time doesn't end it.
	const auto later = t + 10 * REFRESH;
	CHECK(mirror.Hush(game, later) == 1);
	CHECK(mirror.Hush(game, later + HUSH_LIMIT - REFRESH) == 0);
	CHECK(mirror.Refresh(game, later + HUSH_LIMIT + REFRESH) == 0);
	CHECK(mirror.Refresh(game, later + 2 * HUSH_LIMIT) == 1);
}

TEST("workshop power: a hush ends when its builder's game says otherwise, or a load comes, and a game that won't take it is let be")
{
	Mirror     mirror;
	FriendGame game;
	const Key  key{ BUILDER, GENERATOR };
	auto       t = Clock::now();
	mirror.Set(BUILDER, { GENERATOR, true });
	game.drawn[key] = 0x1000;
	CHECK(mirror.Refresh(game, t) == 1);
	CHECK(mirror.Hush(game, t) == 1);
	mirror.Set(BUILDER, { GENERATOR, false });  // their generator went off in the meantime
	mirror.SaveDone();
	t += REFRESH;
	CHECK(mirror.Refresh(game, t) == 1);  // shown as it is now, once
	CHECK(!game.shown.at(key));
	CHECK(mirror.Refresh(game, t + REFRESH) == 0);
	// A load after a hush: every copy is shown again as usual.
	mirror.Set(BUILDER, { GENERATOR, true });
	t += REFRESH * 2;
	CHECK(mirror.Refresh(game, t) == 1);
	CHECK(mirror.Hush(game, t) == 1);
	mirror.Invalidate();
	t += REFRESH;
	CHECK(mirror.Refresh(game, t) == 1);
	CHECK(game.shown.at(key));
	// The game takes the hush but not the show after: it is shown as any copy is, with the usual tries, and is not left
	// unpowered for good while they last.
	CHECK(mirror.Hush(game, t) == 1);
	game.graphReady = false;
	mirror.SaveDone();
	t += REFRESH;
	CHECK(mirror.Refresh(game, t) == 0);
	game.graphReady = true;
	t += REFRESH;
	CHECK(mirror.Refresh(game, t) == 1);  // the graph came back: powered again
	CHECK(game.shown.at(key));
	CHECK(mirror.GivenUp() == 0);
	// ... and after MAX_TRIES of them, let be.
	CHECK(mirror.Hush(game, t) == 1);
	game.graphReady = false;
	mirror.SaveDone();
	for (std::uint8_t i = 0; i < MAX_TRIES + 1; ++i) {
		t += REFRESH;
		CHECK(mirror.Refresh(game, t) == 0);
	}
	CHECK(mirror.GivenUp() == 1);
	// A hush the game won't take is no hush: nothing is shown again for it.
	FriendGame deaf;
	deaf.drawn[key] = 0x1000;
	deaf.graphReady = false;
	CHECK(mirror.Hush(deaf, t) == 0);
}

TEST("workshop power: a copy gone between a save's hush and the show after is shown powered when it is made again, and one scrapped is let go")
{
	Mirror     mirror;
	FriendGame game;
	const Key  gone{ BUILDER, GENERATOR };
	const Key  scrapped{ BUILDER, LIGHT };
	auto       t = Clock::now();
	mirror.Set(BUILDER, { GENERATOR, true });
	mirror.Set(BUILDER, { LIGHT, true });
	game.drawn[gone] = 0x1000;
	game.drawn[scrapped] = 0x2000;
	CHECK(mirror.Refresh(game, t) == 2);
	CHECK(mirror.Hush(game, t) == 2);
	// The save is over, but the copy's cell went (a travel's save) and the other was scrapped by its builder.
	game.drawn.erase(gone);
	game.drawn.erase(scrapped);
	mirror.Forget(scrapped);
	game.shown.clear();
	mirror.SaveDone();
	t += REFRESH;
	CHECK(mirror.Refresh(game, t) == 0);  // nothing to show it on
	CHECK(game.shown.empty());
	CHECK(mirror.Size() == 1);
	t += HUSH_LIMIT;
	CHECK(mirror.Refresh(game, t) == 0);  // nor later, while it isn't drawn
	game.drawn[gone] = 0x3000;            // made again
	t += REFRESH;
	CHECK(mirror.Refresh(game, t) == 1);
	CHECK(game.shown.at(gone));
	CHECK(!game.shown.contains(scrapped));
}

namespace
{
	// A friend's light bulb here: its light is switched by a task the game runs after the show (SwitchLight), so a light
	// can go out after it was shown on (a removal asked a moment before ran after the show).
	struct BulbGame
	{
		std::map<Key, std::uintptr_t> drawn;
		std::map<Key, bool>           lit;  // whether its light is there
		std::uint32_t                 shows = 0;

		std::uintptr_t Drawn(const Key& a_key)
		{
			const auto it = drawn.find(a_key);
			return it == drawn.end() ? 0 : it->second;
		}

		bool Show(const Key& a_key, bool a_on)
		{
			++shows;
			lit[a_key] = a_on;
			return true;
		}

		bool Holds(const Key& a_key, bool a_on)
		{
			const auto it = lit.find(a_key);
			return (it != lit.end() && it->second) == a_on;
		}
	};
}

TEST("workshop power: a light shown on whose light goes out (the game's switch ran late) is shown again, as often as the redraw cap allows")
{
	Mirror     mirror;
	BulbGame   game;
	const Key  bulb{ BUILDER, GENERATOR };
	auto       t = Clock::now();
	mirror.Set(BUILDER, { GENERATOR, true });
	game.drawn[bulb] = 0x1000;
	CHECK(mirror.Refresh(game, t) == 1);
	CHECK(game.lit.at(bulb));
	t += SETTLE * 2;
	CHECK(mirror.Refresh(game, t) == 1);  // settled: once more
	const auto shows = game.shows;
	t += REFRESH;
	CHECK(mirror.Refresh(game, t) == 0);  // lit: nothing to do
	CHECK(game.shows == shows);
	game.lit[bulb] = false;  // the light went out, drawn the same
	t += REFRESH;
	CHECK(mirror.Refresh(game, t) == 1);
	CHECK(game.lit.at(bulb));
	CHECK(mirror.Lapses() == 1);
	// A copy shown off whose light is still there is shown off again too.
	mirror.Set(BUILDER, { GENERATOR, false });
	t += REFRESH;
	CHECK(mirror.Refresh(game, t) == 1);
	CHECK(!game.lit.at(bulb));
	game.lit[bulb] = true;
	t += REFRESH;
	CHECK(mirror.Refresh(game, t) == 1);
	CHECK(!game.lit.at(bulb));
	CHECK(mirror.Lapses() == 2);
	// A light the game keeps putting out is shown again no more often than MAX_REDRAWS in REDRAW_WINDOW.
	std::size_t again = 0;
	for (int i = 0; i < 4 * MAX_REDRAWS; ++i) {
		game.lit[bulb] = true;
		t += REFRESH;
		again += mirror.Refresh(game, t);
	}
	CHECK(again <= MAX_REDRAWS);
	CHECK(again > 0);
	t += REDRAW_WINDOW;
	game.lit[bulb] = true;
	CHECK(mirror.Refresh(game, t) == 1);  // a new window
	CHECK(!game.lit.at(bulb));
}

TEST("workshop power: a light hushed for a save and shown on after it is shown on again if its light went out meanwhile")
{
	Mirror     mirror;
	BulbGame   game;
	const Key  bulb{ BUILDER, GENERATOR };
	auto       t = Clock::now();
	mirror.Set(BUILDER, { GENERATOR, true });
	game.drawn[bulb] = 0x1000;
	CHECK(mirror.Refresh(game, t) == 1);
	t += SETTLE * 2;
	CHECK(mirror.Refresh(game, t) == 1);
	for (int save = 0; save < 3; ++save) {
		CHECK(mirror.Hush(game, t) == 1);
		CHECK(!game.lit.at(bulb));
		mirror.SaveDone();
		t += REFRESH;
		CHECK(mirror.Refresh(game, t) == 1);  // shown on after the save
		CHECK(game.lit.at(bulb));
		game.lit[bulb] = false;  // the save's off ran after the on (the rig's bulb, every other save)
		t += REFRESH;
		CHECK(mirror.Refresh(game, t) == 1);
		CHECK(game.lit.at(bulb));
		t += REFRESH;
		CHECK(mirror.Refresh(game, t) == 0);  // and then let be
	}
}

TEST("workshop power: no more than MAX_MIRRORED pieces are kept")
{
	Mirror mirror;
	for (std::uint32_t i = 1; i <= MAX_MIRRORED; ++i) {
		CHECK(mirror.Set(BUILDER, { 0xFF000000 + i, true }));
	}
	CHECK(!mirror.Set(BUILDER, { 0xFF100000, true }));
	CHECK(mirror.Set(BUILDER, { 0xFF000001, false }));  // known already: changed
	CHECK(mirror.Dropped() == 1);
}

TEST("workshop power: a power message names only pieces a game made or the plugins placed, and each state is on or off")
{
	using namespace Protocol;
	const PowerStates power{ 4, { { 0xFF000042, true }, { 0xFF001234, false } } };
	const auto          back = DecodePowerStates(Encode(power, MessageType::kReportWorkshopPower));
	REQUIRE(back.has_value());
	CHECK(*back == power);
	CHECK(!DecodePowerStates(Encode(PowerStates{ 4, {} }, MessageType::kWorkshopPower)));                        // names nothing
	CHECK(DecodePowerStates(Encode(PowerStates{ 4, { { 0x0009FF48, true } } }, MessageType::kWorkshopPower)));  // a piece the plugins placed (the Castle's transmitter)
	CHECK(!DecodePowerStates(Encode(PowerStates{ 4, { { 0, true } } }, MessageType::kWorkshopPower)));
	CHECK(!DecodePowerStates(Encode(PowerStates{ 4, { { 0xFF000000, true } } }, MessageType::kWorkshopPower)));
	auto bytes = Encode(power, MessageType::kWorkshopPower);
	bytes[1 + 4 + 1 + 4] = 2;  // the first entry's state
	CHECK(!DecodePowerStates(bytes));
	std::vector<PowerState> many(MAX_POWER_ENTRIES + 10, { 0xFF000042, true });
	const auto                      capped = DecodePowerStates(Encode(PowerStates{ 4, many }, MessageType::kWorkshopPower));
	REQUIRE(capped.has_value());
	CHECK(capped->entries.size() == MAX_POWER_ENTRIES);
}

TEST("workshop power: what a copy is drawn as waits for the graph its model names, and changes when the graph is made anew")
{
	CHECK(Drawing(0, true, false, 0) == 0);           // no 3D
	CHECK(Drawing(0x1000, false, false, 0) == 0);     // not in the scene yet
	CHECK(Drawing(0x1000, true, false, 0) == 0x1000);  // no graph named: its 3D
	CHECK(Drawing(0x1000, true, true, 0) == 0);       // a graph named, not loaded yet
	CHECK(Drawing(0x1000, false, true, 0x2000) == 0);
	const auto first = Drawing(0x1000, true, true, 0x2000);
	CHECK(first != 0);
	CHECK(first != 0x1000);                           // the graph counts
	CHECK(Drawing(0x1000, true, true, 0x2000) == first);  // the same 3D and graph: the same drawing
	CHECK(Drawing(0x1000, true, true, 0x3000) != first);  // a graph made anew under the same 3D
	CHECK(Drawing(0x5000, true, true, 0x2000) != first);  // a 3D made anew with the same graph
	CHECK(Drawing(0x1000, true, false, 0x2000) == first);  // a loaded graph counts whether named or not
	for (std::uintptr_t model = 0x10; model < 0x4000; model += 0x10) {
		CHECK(Drawing(model, true, true, model) != 0);  // never 0 once drawn
	}
}

namespace
{
	// A friend's activator light as the game has it: the 3D comes first, its graph some time later, and the graph is
	// what's lit. An event sent while there is no graph is dropped; a graph made anew starts unpowered.
	struct ActivatorLight
	{
		std::uintptr_t model = 0;
		std::uintptr_t graph = 0;
		bool           lit = false;  // what its graph shows
		std::size_t    looksWaiting = 0;

		void LoadGraph(std::uintptr_t a_graph)
		{
			graph = a_graph;
			lit = false;
		}

		std::uintptr_t Drawn(const Key&)
		{
			if (model != 0 && graph == 0) {
				++looksWaiting;
			}
			return Drawing(model, model != 0, true, graph);
		}

		bool Show(const Key&, bool a_on)
		{
			if (graph == 0) {
				return false;
			}
			lit = a_on;
			return true;
		}
	};
}

TEST("workshop power: an activator light is lit once its graph is loaded, however long that takes, and again when its graph is made anew")
{
	Mirror         mirror;
	ActivatorLight game;
	auto           t = Clock::now();
	const auto     step = [&] { t += REFRESH; return mirror.Refresh(game, t); };
	mirror.Set(BUILDER, { LIGHT, true });  // powered as its copy appears (built in a lit camp, or a friend comes to one)
	game.model = 0x1000;
	for (int i = 0; i < 4 * MAX_TRIES; ++i) {  // a camp loading many pieces: the graph takes far longer than SETTLE
		CHECK(step() == 0);
	}
	CHECK(game.looksWaiting == 4u * MAX_TRIES);
	CHECK(mirror.GivenUp() == 0);  // waiting spends no try
	CHECK(!game.lit);
	game.LoadGraph(0x2000);
	CHECK(step() == 1);
	CHECK(game.lit);
	CHECK(mirror.Shown() == 1);
	game.LoadGraph(0x3000);  // the game makes its graph anew under the same 3D: it starts unpowered
	CHECK(!game.lit);
	CHECK(step() == 1);
	CHECK(game.lit);
	mirror.Set(BUILDER, { LIGHT, false });
	CHECK(step() == 1);
	CHECK(!game.lit);
}

TEST("workshop power: a light whose graph refuses the event is tried again, up to MAX_TRIES")
{
	Mirror     mirror;
	FriendGame game;
	auto       t = Clock::now();
	const auto step = [&] { t += REFRESH; return mirror.Refresh(game, t); };
	mirror.Set(BUILDER, { LIGHT, true });
	game.drawn[{ BUILDER, LIGHT }] = Drawing(0x1000, true, true, 0x2000);
	game.graphReady = false;  // loaded, but not taking events yet
	CHECK(step() == 0);
	CHECK(step() == 0);
	game.graphReady = true;
	CHECK(step() == 1);
	CHECK(game.shown.at({ BUILDER, LIGHT }));
	CHECK(mirror.GivenUp() == 0);
}

TEST("workshop power: a graph that refuses what it shows already counts as shown, unless we told it the other way")
{
	// "Unpowered" refused: dark already, unless we told it "Powered" (still turning on: tried again).
	CHECK(RefusalShows(false, Told::kNothing));
	CHECK(RefusalShows(false, Told::kUnpowered));
	CHECK(!RefusalShows(false, Told::kPowered));
	// "Powered" refused: lit already, unless we told it "Unpowered" (still turning off: tried again).
	CHECK(RefusalShows(true, Told::kNothing));
	CHECK(RefusalShows(true, Told::kPowered));
	CHECK(!RefusalShows(true, Told::kUnpowered));
}

TEST("workshop power: what a copy's graph was told is kept per graph, and a graph made anew was told nothing")
{
	GraphsTold told;
	constexpr std::uintptr_t GRAPH = 0x5000;
	constexpr std::uintptr_t ANEW = 0x6000;
	CHECK(told.Of(GENERATOR, GRAPH) == Told::kNothing);
	told.Took(GENERATOR, GRAPH, true);
	CHECK(told.Of(GENERATOR, GRAPH) == Told::kPowered);
	CHECK(told.Of(GENERATOR, ANEW) == Told::kNothing);  // its cell loaded again, or a load: another graph
	CHECK(told.Of(PYLON, GRAPH) == Told::kNothing);
	// The settle's second "Powered" to a graph that took the first: lit already, no try spent.
	CHECK(told.Refused(GENERATOR, GRAPH, true));
	// Told "Powered", it refuses "Unpowered": still turning on, maybe; tried again.
	CHECK(!told.Refused(GENERATOR, GRAPH, false));
	told.Took(GENERATOR, GRAPH, false);
	CHECK(told.Of(GENERATOR, GRAPH) == Told::kUnpowered);
	// Told "Unpowered", it refuses "Powered": still turning off, maybe; tried again.
	CHECK(!told.Refused(GENERATOR, GRAPH, true));
	CHECK(told.Refused(GENERATOR, GRAPH, false));  // and a second "Unpowered": dark already
	told.Forget(GENERATOR);
	CHECK(told.Of(GENERATOR, GRAPH) == Told::kNothing);
	CHECK(told.Size() == 0);
}

TEST("workshop power: a graph that came back lit and refuses Powered counts as lit, and a later Unpowered it refuses is tried again")
{
	GraphsTold               told;
	constexpr std::uintptr_t GRAPH = 0x5000;
	// A copy saved lit (or whose cell unloaded and loaded again lit): its graph is new to us, and has no move to "Powered".
	CHECK(told.Refused(GENERATOR, GRAPH, true));
	CHECK(told.Of(GENERATOR, GRAPH) == Told::kPowered);
	// So it is lit as far as what comes next goes: its builder turns it off, and a refusal of that is no "dark already".
	CHECK(!told.Refused(GENERATOR, GRAPH, false));
	told.Clear();
	CHECK(told.Size() == 0);
}

namespace
{
	// A copy's graph as the game keeps it: lit or not, taking only an event that changes that.
	struct GraphGame
	{
		std::map<Key, std::uintptr_t> drawn;
		std::map<Key, bool>           lit;
		GraphsTold                    told;
		std::uint32_t                 refusals = 0;

		std::uintptr_t Drawn(const Key& a_key)
		{
			const auto it = drawn.find(a_key);
			return it == drawn.end() ? 0 : it->second;
		}

		bool Show(const Key& a_key, bool a_on)
		{
			const auto graph = drawn.at(a_key);
			if (lit[a_key] != a_on) {
				lit[a_key] = a_on;
				told.Took(a_key.second, graph, a_on);
				return true;
			}
			++refusals;
			return told.Refused(a_key.second, graph, a_on);
		}
	};
}

TEST("workshop power: a copy that comes back lit spends no tries on Powered, and still goes dark when its builder's does")
{
	Mirror     mirror;
	GraphGame  game;
	auto       t = Clock::now();
	const auto step = [&] { t += REFRESH; return mirror.Refresh(game, t); };
	const Key  key{ BUILDER, GENERATOR };
	mirror.Set(BUILDER, { GENERATOR, true });
	game.drawn[key] = Drawing(0x1000, true, true, 0x2000);
	game.lit[key] = true;  // saved lit, or its cell loaded again lit
	CHECK(step() == 1);
	CHECK(mirror.GivenUp() == 0);
	t += SETTLE;
	CHECK(step() == 1);  // the settle's show again: refused, lit already
	CHECK(game.refusals == 2);
	CHECK(mirror.GivenUp() == 0);
	mirror.Set(BUILDER, { GENERATOR, false });
	CHECK(step() == 1);
	CHECK(!game.lit.at(key));
	CHECK(mirror.GivenUp() == 0);
}

TEST("workshop power: a conveyor belt is set as its builder's says and counts as shown, with or without a graph that takes the event")
{
	ShowParts belt;
	belt.model = true;
	belt.belt = true;
	// No graph (or none loaded): the belt is what shows the power.
	CHECK(Outcome(belt, true) == Took::kBelt);
	CHECK(ShowCounts(Outcome(belt, false)));
	// A graph that takes the event: shown by it too.
	belt.graph = true;
	belt.graphTook = true;
	CHECK(Outcome(belt, true) == Took::kGraph);
	// A graph that refuses it spends no try: the belt was set.
	belt.graphTook = false;
	CHECK(Outcome(belt, true) == Took::kBelt);
	CHECK(ShowCounts(Outcome(belt, true)));
	belt.alreadyShows = true;
	CHECK(Outcome(belt, true) == Took::kLit);
	CHECK(Outcome(belt, false) == Took::kDark);
	// No 3D: nothing shown, belt or not.
	belt.model = false;
	CHECK(Outcome(belt, true) == Took::kNoModel);
	CHECK(!ShowCounts(Took::kNoModel));
}

TEST("workshop power: what a show took is as before for lights, graphs and pieces with neither")
{
	ShowParts parts;
	parts.model = true;
	CHECK(Outcome(parts, true) == Took::kNothing);
	CHECK(ShowCounts(Took::kNothing));
	parts.light = true;
	CHECK(Outcome(parts, true) == Took::kLight);
	parts.graph = true;
	CHECK(Outcome(parts, true) == Took::kLight);  // a refusing graph: its light is what was switched
	parts.alreadyShows = true;
	CHECK(Outcome(parts, false) == Took::kLight);
	parts.light = false;
	parts.alreadyShows = false;
	CHECK(Outcome(parts, true) == Took::kRefused);  // a plain graph that refused: tried again
	CHECK(!ShowCounts(Took::kRefused));
	parts.alreadyShows = true;
	CHECK(Outcome(parts, true) == Took::kLit);
	CHECK(Outcome(parts, false) == Took::kDark);
	parts.graphTook = true;
	CHECK(Outcome(parts, false) == Took::kGraph);
}

TEST("workshop power: a copy still shows what it was shown while its light and its belt are as shown")
{
	CHECK(StillShows(std::nullopt, std::nullopt, true));  // a graph keeps what it was told
	CHECK(StillShows(true, std::nullopt, true));
	CHECK(!StillShows(false, std::nullopt, true));
	CHECK(StillShows(std::nullopt, false, false));
	CHECK(!StillShows(std::nullopt, true, false));  // stopped when shown off, but running
	CHECK(!StillShows(std::nullopt, false, true));  // running when shown on, but its script stopped it
}

namespace
{
	// A friend's conveyor belt here: running or stopped as last set, by our show or by the copy's own script (its OnLoad
	// stops it: a copy is never powered for its script). No graph that matters to it.
	struct ConveyorGame
	{
		std::map<Key, std::uintptr_t> drawn;
		std::map<Key, bool>           runs;
		std::uint32_t                 shows = 0;

		std::uintptr_t Drawn(const Key& a_key)
		{
			const auto it = drawn.find(a_key);
			return it == drawn.end() ? 0 : it->second;
		}

		bool Show(const Key& a_key, bool a_on)
		{
			++shows;
			runs[a_key] = a_on;
			ShowParts parts;
			parts.model = true;
			parts.belt = true;
			return ShowCounts(Outcome(parts, a_on));
		}

		bool Holds(const Key& a_key, bool a_on)
		{
			const auto it = runs.find(a_key);
			return StillShows(std::nullopt, it == runs.end() ? std::nullopt : std::optional{ it->second }, a_on);
		}
	};

	constexpr std::uint32_t CONVEYOR = 0xFF000C01;  // a friend's conveyor belt: our copy of it
}

TEST("workshop power: a friend's conveyor runs while their game says it is powered, and runs again when its own script stops it")
{
	Mirror       mirror;
	ConveyorGame game;
	const Key    belt{ BUILDER, CONVEYOR };
	auto         t = Clock::now();
	mirror.Set(BUILDER, { CONVEYOR, true });
	game.drawn[belt] = 0x1000;
	CHECK(mirror.Refresh(game, t) == 1);
	CHECK(game.runs.at(belt));
	CHECK(mirror.GivenUp() == 0);
	t += REFRESH;
	CHECK(mirror.Refresh(game, t) == 0);  // running: nothing to do
	game.runs[belt] = false;              // the copy's script stops it (its OnLoad: unpowered here)
	t += REFRESH;
	CHECK(mirror.Refresh(game, t) == 1);
	CHECK(game.runs.at(belt));
	CHECK(mirror.Lapses() == 1);
	// Their game says it lost power: stopped here too.
	mirror.Set(BUILDER, { CONVEYOR, false });
	t += REFRESH;
	CHECK(mirror.Refresh(game, t) == 1);
	CHECK(!game.runs.at(belt));
	// A script that keeps starting it again is answered no more often than the redraw cap allows.
	std::size_t again = 0;
	for (int i = 0; i < 4 * MAX_REDRAWS; ++i) {
		game.runs[belt] = true;
		t += REFRESH;
		again += mirror.Refresh(game, t);
	}
	CHECK(again <= MAX_REDRAWS);
	CHECK(again > 0);
}

TEST("workshop power: a friend's running conveyor is stopped for a save and runs again after it")
{
	Mirror       mirror;
	ConveyorGame game;
	const Key    belt{ BUILDER, CONVEYOR };
	auto         t = Clock::now();
	mirror.Set(BUILDER, { CONVEYOR, true });
	game.drawn[belt] = 0x1000;
	CHECK(mirror.Refresh(game, t) == 1);
	CHECK(mirror.Hush(game, t) == 1);
	CHECK(!game.runs.at(belt));
	t += REFRESH;
	CHECK(mirror.Refresh(game, t) == 0);  // the save isn't over: stopped, and not shown again for the lapse
	mirror.SaveDone();
	t += REFRESH;
	CHECK(mirror.Refresh(game, t) == 1);
	CHECK(game.runs.at(belt));
}

TEST("workshop power: a conveyor whose builder left, unpowered but running again (its 3D made anew), is stopped for a save and stays so")
{
	Mirror       mirror;
	ConveyorGame game;
	const Key    belt{ BUILDER, CONVEYOR };
	auto         t = Clock::now();
	mirror.Set(BUILDER, { CONVEYOR, false });
	game.drawn[belt] = 0x1000;
	CHECK(mirror.Refresh(game, t) == 1);
	CHECK(!game.runs.at(belt));
	mirror.Freeze(BUILDER);  // they left
	game.drawn[belt] = 0x2000;  // its cell loaded again: the model starts its belt running
	game.runs[belt] = true;
	t += REFRESH;
	CHECK(mirror.Refresh(game, t) == 0);  // frozen: let be
	CHECK(game.runs.at(belt));
	CHECK(mirror.Hush(game, t) == 0);  // nothing to show powered again after the save...
	CHECK(!game.runs.at(belt));        // ... but stopped, so the save doesn't keep it running
	CHECK(mirror.LastHush().stopped == 1);
	CHECK(mirror.LastHush().hushed == 0);
	mirror.SaveDone();
	t += REFRESH;
	CHECK(mirror.Refresh(game, t) == 0);
	CHECK(!game.runs.at(belt));
	// One stopped already is not touched again; one not drawn here isn't either.
	const auto shows = game.shows;
	CHECK(mirror.Hush(game, t) == 0);
	CHECK(mirror.LastHush().stopped == 0);
	game.drawn.erase(belt);
	game.runs[belt] = true;
	CHECK(mirror.Hush(game, t) == 0);
	CHECK(mirror.LastHush().stopped == 0);
	CHECK(game.shows == shows);
}

// ---- Strays: copies no session of ours keeps ---------------------------------------------------------

namespace
{
	constexpr std::uint32_t OLD_GENERATOR = 0xFF000C01;  // a friend's generator an older save kept running
	constexpr std::uint32_t OLD_LIGHT = 0xFF000C02;      // a copy whose piece the friend's game no longer has

	// The loaded cells as the game has them: the marked references no session keeps, each with its 3D.
	struct StrayWorld
	{
		std::map<std::uint32_t, std::uintptr_t> strays;  // found, with its 3D (0: not drawn)
		std::vector<std::uint32_t>              hushed;  // shown unpowered, in order
		bool                                    graphReady = true;

		std::vector<std::uint32_t> Found() const
		{
			std::vector<std::uint32_t> out;
			for (const auto& [id, drawn] : strays) {
				out.push_back(id);
			}
			return out;
		}

		std::uintptr_t Drawn(std::uint32_t a_id) const
		{
			const auto it = strays.find(a_id);
			return it == strays.end() ? 0 : it->second;
		}

		bool Show(std::uint32_t a_id)
		{
			if (!graphReady) {
				return false;
			}
			hushed.push_back(a_id);
			return true;
		}
	};
}

TEST("workshop power: a stray copy a save kept running is shown unpowered once its 3D has been there a whole sweep, once")
{
	Strays     strays;
	StrayWorld world;
	auto       t = Clock::now();
	world.strays[OLD_GENERATOR] = 0x1000;
	CHECK(strays.Sweep(world, t) == 0);  // seen first: its 3D may still be setting up
	CHECK(strays.Size() == 1);
	t += 1s;
	CHECK(strays.Sweep(world, t) == 0);  // not due
	t += STRAY_SWEEP;
	CHECK(strays.Sweep(world, t) == 1);  // there a whole sweep: hushed
	CHECK(world.hushed == std::vector<std::uint32_t>{ OLD_GENERATOR });
	CHECK(strays.Hushed() == 1);
	t += STRAY_SWEEP;
	CHECK(strays.Sweep(world, t) == 0);  // and no more
	t += STRAY_SWEEP;
	CHECK(strays.Sweep(world, t) == 0);
	CHECK(world.hushed.size() == 1);
}

TEST("workshop power: a stray drawn anew (its cell loaded again) is shown unpowered again; one not drawn waits")
{
	Strays     strays;
	StrayWorld world;
	auto       t = Clock::now();
	world.strays[OLD_GENERATOR] = 0;  // in a loaded cell, its 3D not in yet
	CHECK(strays.Sweep(world, t) == 0);
	t += STRAY_SWEEP;
	CHECK(strays.Sweep(world, t) == 0);  // still nothing to show it on
	world.strays[OLD_GENERATOR] = 0x1000;
	t += STRAY_SWEEP;
	CHECK(strays.Sweep(world, t) == 0);  // drawn: settles first
	t += STRAY_SWEEP;
	CHECK(strays.Sweep(world, t) == 1);
	world.strays[OLD_GENERATOR] = 0x2000;  // drawn anew: a new graph starts as the save kept it
	t += STRAY_SWEEP;
	CHECK(strays.Sweep(world, t) == 0);
	t += STRAY_SWEEP;
	CHECK(strays.Sweep(world, t) == 1);
	CHECK(world.hushed.size() == 2);
}

TEST("workshop power: a stray whose game won't take it is tried a few times and let be, until it is drawn anew")
{
	Strays     strays;
	StrayWorld world;
	auto       t = Clock::now();
	world.strays[OLD_LIGHT] = 0x1000;
	world.graphReady = false;
	CHECK(strays.Sweep(world, t) == 0);
	for (std::uint8_t i = 0; i < MAX_TRIES; ++i) {
		t += STRAY_SWEEP;
		CHECK(strays.Sweep(world, t) == 0);
	}
	CHECK(strays.GivenUp() == 1);
	world.graphReady = true;
	t += STRAY_SWEEP;
	CHECK(strays.Sweep(world, t) == 0);  // let be
	world.strays[OLD_LIGHT] = 0x2000;
	t += STRAY_SWEEP;
	CHECK(strays.Sweep(world, t) == 0);
	t += STRAY_SWEEP;
	CHECK(strays.Sweep(world, t) == 1);  // drawn anew: tried again, and taken
}

TEST("workshop power: a stray a report adopts (or whose cell unloads) is forgotten, and one found again is looked at afresh; a load forgets them all")
{
	Strays     strays;
	StrayWorld world;
	auto       t = Clock::now();
	world.strays[OLD_GENERATOR] = 0x1000;
	world.strays[OLD_LIGHT] = 0x1100;
	CHECK(strays.Sweep(world, t) == 0);
	t += STRAY_SWEEP;
	CHECK(strays.Sweep(world, t) == 2);
	world.strays.erase(OLD_GENERATOR);  // adopted by a friend's report: a copy now, Mirror's
	t += STRAY_SWEEP;
	CHECK(strays.Sweep(world, t) == 0);
	CHECK(strays.Size() == 1);
	world.strays[OLD_GENERATOR] = 0x1000;  // the session ended, and the copy it let go is a stray again
	t += STRAY_SWEEP;
	CHECK(strays.Sweep(world, t) == 0);  // afresh: settles first
	t += STRAY_SWEEP;
	CHECK(strays.Sweep(world, t) == 1);
	strays.Clear();  // a load
	CHECK(strays.Size() == 0);
	CHECK(strays.Sweep(world, t) == 0);  // at once (the sweep is due again), both seen first
	t += STRAY_SWEEP;
	CHECK(strays.Sweep(world, t) == 2);
	CHECK(strays.Hushed() == 5);
}

namespace
{
	// A friend's game with the pieces the plugins placed at the host's settlement.
	struct PlacedWorld
	{
		std::map<std::uint32_t, std::uintptr_t>      drawn;
		std::set<std::uint32_t>                      ownPower;
		std::vector<std::pair<std::uint32_t, bool>> told;
		std::vector<std::uint32_t>                   shown;

		std::uintptr_t Drawn(std::uint32_t a_id) const
		{
			const auto it = drawn.find(a_id);
			return it != drawn.end() ? it->second : 0;
		}
		bool OwnPowered(std::uint32_t a_id) const { return ownPower.contains(a_id); }
		void Tell(std::uint32_t a_id, bool a_on) { told.emplace_back(a_id, a_on); }
		void Show(std::uint32_t a_id) { shown.push_back(a_id); }
	};

	constexpr std::uint32_t TRANSMITTER = 0x0009FF48;
}

TEST("workshop power: a piece the plugins placed hears once that the host powers it, when it is here, and once that it no longer does")
{
	Placed      placed;
	PlacedWorld world;
	auto        now = Clock::now();
	const auto  look = [&] {
		now += POLL;
		return placed.Refresh(world, now);
	};
	CHECK(!placed.Set({ GENERATOR, true }));  // a runtime piece is a copy: the Mirror's
	CHECK(placed.Set({ TRANSMITTER, true }));
	CHECK(look() == 0);  // not here yet: waited for
	world.drawn[TRANSMITTER] = 1;
	CHECK(look() == 0);  // just drawn
	CHECK(look() == 1);
	CHECK(placed.Refresh(world, now) == 0);  // not due
	CHECK(placed.Set({ TRANSMITTER, true }));  // the host's game says it again every SNAPSHOT
	CHECK(look() == 0);
	CHECK((world.told == std::vector<std::pair<std::uint32_t, bool>>{ { TRANSMITTER, true } }));

	// Drawn anew (its cell left and came back): shown powered, its scripts not told a second time.
	world.drawn[TRANSMITTER] = 2;
	CHECK(look() == 0);
	CHECK(look() == 0);
	CHECK(look() == 0);
	CHECK(world.shown == std::vector<std::uint32_t>{ TRANSMITTER });
	CHECK(world.told.size() == 1);

	CHECK(placed.Set({ TRANSMITTER, false }));
	CHECK(look() == 1);
	CHECK((world.told.back() == std::pair{ TRANSMITTER, false }));
	CHECK(look() == 0);
}

TEST("workshop power: a loaded world hears the host's word again, off as well as on, and a placed piece our own grid powers is never told off")
{
	Placed      placed;
	PlacedWorld world;
	auto        now = Clock::now();
	const auto  look = [&] {
		now += POLL;
		return placed.Refresh(world, now);
	};
	world.drawn[TRANSMITTER] = 1;
	CHECK(placed.Set({ TRANSMITTER, false }));
	look();
	CHECK(look() == 1);  // our save may have heard "on" before the host cut it
	CHECK(look() == 0);
	CHECK((world.told == std::vector<std::pair<std::uint32_t, bool>>{ { TRANSMITTER, false } }));
	world.told.clear();

	CHECK(placed.Set({ TRANSMITTER, true }));
	CHECK(look() == 1);
	placed.Invalidate();  // a load: the new world's scripts have heard nothing
	CHECK(look() == 0);
	CHECK(look() == 1);
	CHECK(world.told.size() == 2);

	// The host cut the power while we were away: the save we load had heard "on".
	placed.Invalidate();
	CHECK(placed.Set({ TRANSMITTER, false }));
	CHECK(look() == 0);
	CHECK(look() == 1);
	CHECK((world.told.back() == std::pair{ TRANSMITTER, false }));
	world.told.clear();
	CHECK(placed.Set({ TRANSMITTER, true }));
	CHECK(look() == 1);

	world.ownPower.insert(TRANSMITTER);
	CHECK(placed.Set({ TRANSMITTER, false }));
	CHECK(look() == 0);
	CHECK(world.told.size() == 1);

	placed.Clear();
	CHECK(placed.Size() == 0);
}
