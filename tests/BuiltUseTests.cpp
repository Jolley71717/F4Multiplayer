#include "Test.h"
#include "game/BuiltUse.h"
#include "game/MachineShare.h"
#include "game/WorkshopApply.h"

#include <map>
#include <optional>
#include <string_view>
#include <vector>

// Using what someone built across games: which pieces' presses go to their builder's game, and how the switches' and
// built doors' open state travels.
namespace
{
	using namespace BuiltUse;
	using Protocol::BuiltWant;

	constexpr std::uint32_t SWITCH = 0xFF000A01;
	constexpr std::uint32_t DOOR = 0xFF000A02;
	constexpr std::uint32_t OTHER = 0xFF000A03;
	constexpr std::uint32_t BUILDER = 2;

	Facts Of(Form a_form, bool a_switch = false, bool a_blocked = false, bool a_workbench = false, bool a_presser = false)
	{
		return Facts{ a_form, a_switch, a_blocked, a_workbench, a_presser };
	}

	// Our pieces as the builder's game has them: their open state (none: gone, or no longer ours).
	struct Pieces
	{
		std::map<std::uint32_t, std::optional<bool>> open;

		std::optional<bool> Open(std::uint32_t a_ref)
		{
			const auto it = open.find(a_ref);
			return it != open.end() ? it->second : std::nullopt;
		}
	};

	// Our copies of a friend's pieces: their state (none: not here or no 3D), and the copies whose own script sets them back.
	struct Copies
	{
		std::map<Key, std::optional<bool>> open;
		std::map<Key, bool>                stubborn;
		std::size_t                        sets = 0;

		std::optional<bool> Open(const Key& a_key)
		{
			const auto it = open.find(a_key);
			return it != open.end() ? it->second : std::nullopt;
		}

		bool SetOpen(const Key& a_key, bool a_open)
		{
			++sets;
			if (!stubborn[a_key]) {
				open[a_key] = a_open;
			}
			return true;
		}
	};
}

TEST("built use: each kind of piece gets its use from the game's data alone")
{
	// A switch (a switch box, a generator, a timer) carries a state; any other usable activator (a bell, a speaker) is pressed.
	CHECK(UseOf(Of(Form::kActivator, true)) == Use::kState);
	CHECK(UseOf(Of(Form::kActivator)) == Use::kPress);
	// Built doors carry their state: open or shut in every game as in the builder's.
	CHECK(UseOf(Of(Form::kDoor)) == Use::kState);
	// What the game won't let anyone activate (lights, conduits, a script's blocked door) is nothing to use.
	CHECK(UseOf(Of(Form::kActivator, true, true)) == Use::kNone);
	CHECK(UseOf(Of(Form::kActivator, false, true)) == Use::kNone);
	CHECK(UseOf(Of(Form::kDoor, false, true)) == Use::kNone);
	CHECK(UseOf(Of(Form::kLight)) == Use::kNone);
	CHECK(UseOf(Of(Form::kOther)) == Use::kNone);
	// Seats, beds and terminals are each player's own (a power bike too, though its state is reported).
	CHECK(UseOf(Of(Form::kFurniture)) == Use::kOwn);
	CHECK(UseOf(Of(Form::kFurniture, true)) == Use::kOwn);
	CHECK(UseOf(Of(Form::kTerminal)) == Use::kOwn);
	// Containers, turrets, crops and workbenches are shared by their own systems.
	CHECK(UseOf(Of(Form::kContainer)) == Use::kElsewhere);
	CHECK(UseOf(Of(Form::kActor)) == Use::kElsewhere);
	CHECK(UseOf(Of(Form::kFlora)) == Use::kElsewhere);
	CHECK(UseOf(Of(Form::kActivator, false, false, true)) == Use::kElsewhere);
	CHECK(UseOf(Of(Form::kFurniture, false, false, true)) == Use::kElsewhere);
}

TEST("built use: an activator whose press acts on whoever pressed it is each player's own, and is never sent")
{
	// A drink, an item, a message or a menu. The copy's press already gave it to the friend in their own game.
	CHECK(UseOf(Of(Form::kActivator, false, false, false, true)) == Use::kOwn);
	// A switch's state is shared whatever its scripts, and a blocked one is nothing to use.
	CHECK(UseOf(Of(Form::kActivator, true, false, false, true)) == Use::kState);
	CHECK(UseOf(Of(Form::kActivator, false, true, false, true)) == Use::kNone);
}

TEST("built use: a press acts on the presser when the base has a water type or any script not known to act only on the world")
{
	using Names = std::vector<std::string_view>;
	// With no scripts and no water the engine's press acts on the piece alone (its sound, its animation, a radio's toggle).
	CHECK(!ForPresser(false, Names{}));
	// Water is drunk by whoever pressed it.
	CHECK(ForPresser(true, Names{}));
	CHECK(ForPresser(true, Names{ "Default1StateActivator" }));
	// Scripts that act on the piece or the world, in any case the VM keeps.
	CHECK(!ForPresser(false, Names{ "Default1StateActivator", "WorkshopSendEventOnActivateScript" }));
	CHECK(!ForPresser(false, Names{ "workshopobjectscript" }));
	CHECK(!ForPresser(false, Names{ "dlc05:dlc05workshopelevatorscript", "DefaultSetPlayerOnElevator" }));
	CHECK(!ForPresser(false, Names{ "NukaColaMachineScript" }));
	// A drink from a fountain, a token machine taking money, and a script nobody read (a mod's) act on the presser.
	CHECK(ForPresser(false, Names{ "drinkFromFountainScript", "drinkableActivatorScript" }));
	CHECK(ForPresser(false, Names{ "DLC04:DLC04ArcadeTokenMachine" }));
	CHECK(ForPresser(false, Names{ "Default1StateActivator", "SomeModGiveItemScript" }));
	// A script extending a world one is still read by its own name, as it may add what it gives the presser.
	CHECK(ForPresser(false, Names{ "Default1StateActivatorPlus" }));
}

TEST("built use: every switch and every built door reports its state, blocked or not, and nothing else does")
{
	CHECK(ReportsState(Of(Form::kActivator, true)));
	CHECK(ReportsState(Of(Form::kActivator, true, true)));
	CHECK(ReportsState(Of(Form::kFurniture, true)));
	CHECK(ReportsState(Of(Form::kDoor)));
	CHECK(ReportsState(Of(Form::kDoor, false, true)));
	CHECK(!ReportsState(Of(Form::kActivator)));
	CHECK(!ReportsState(Of(Form::kFurniture)));
	CHECK(!ReportsState(Of(Form::kLight)));
	CHECK(!ReportsState(Of(Form::kContainer)));
}

TEST("built use: the engine's open states read as open and shut, and none as nothing")
{
	CHECK(IsOpen(0) == std::nullopt);
	CHECK(IsOpen(1) == true);
	CHECK(IsOpen(2) == true);   // opening
	CHECK(IsOpen(3) == false);
	CHECK(IsOpen(4) == false);  // closing
	CHECK(IsOpen(7) == std::nullopt);
}

TEST("built use: a press on a copy asks a press, or the state it left the copy in, and nothing for a use not shared from here")
{
	CHECK(WantOf(Use::kPress, std::nullopt) == BuiltWant::kPress);
	CHECK(WantOf(Use::kPress, true) == BuiltWant::kPress);
	CHECK(WantOf(Use::kState, true) == BuiltWant::kOpen);
	CHECK(WantOf(Use::kState, false) == BuiltWant::kClosed);
	CHECK(WantOf(Use::kState, std::nullopt) == std::nullopt);  // a state not read is never guessed
	CHECK(WantOf(Use::kNone, true) == std::nullopt);
	CHECK(WantOf(Use::kOwn, true) == std::nullopt);
	CHECK(WantOf(Use::kElsewhere, true) == std::nullopt);
}

TEST("built use: the builder's game sets a state piece only when it differs, presses a button, and refuses anything else")
{
	CHECK(Decide(Use::kPress, BuiltWant::kPress, std::nullopt) == Replay::kPress);
	CHECK(Decide(Use::kPress, BuiltWant::kOpen, std::nullopt) == Replay::kRefuse);  // a button has no state to set
	CHECK(Decide(Use::kState, BuiltWant::kOpen, false) == Replay::kToggle);
	CHECK(Decide(Use::kState, BuiltWant::kClosed, true) == Replay::kToggle);
	// The copy was behind (the switch was already turned): the press never flips the real one the wrong way.
	CHECK(Decide(Use::kState, BuiltWant::kOpen, true) == Replay::kAlready);
	CHECK(Decide(Use::kState, BuiltWant::kClosed, false) == Replay::kAlready);
	CHECK(Decide(Use::kState, BuiltWant::kPress, false) == Replay::kRefuse);  // never toggled blind
	CHECK(Decide(Use::kState, BuiltWant::kOpen, std::nullopt) == Replay::kRefuse);
	for (const auto use : { Use::kNone, Use::kOwn, Use::kElsewhere }) {
		for (const auto want : { BuiltWant::kPress, BuiltWant::kOpen, BuiltWant::kClosed }) {
			CHECK(Decide(use, want, true) == Replay::kRefuse);
		}
	}
}

TEST("built use: a friend's press on a built radio sets its station as the player's own press would")
{
	// For a radio that is a switch, switched off (open) the station stops, switched on (closed) it starts, as the player's
	// presses keep them together, whatever the script held before.
	CHECK(RadioOnAfter(Replay::kToggle, BuiltWant::kOpen, true) == false);
	CHECK(RadioOnAfter(Replay::kToggle, BuiltWant::kOpen, false) == false);
	CHECK(RadioOnAfter(Replay::kToggle, BuiltWant::kClosed, false) == true);
	CHECK(RadioOnAfter(Replay::kToggle, BuiltWant::kPress, true) == std::nullopt);
	// A radio that isn't a switch, pressed by the stand-in, flips, as the player's press flips it.
	CHECK(RadioOnAfter(Replay::kPress, BuiltWant::kPress, true) == false);
	CHECK(RadioOnAfter(Replay::kPress, BuiltWant::kPress, false) == true);
	// A press that changed nothing, or a refused one, leaves the script as it is.
	CHECK(RadioOnAfter(Replay::kAlready, BuiltWant::kOpen, true) == std::nullopt);
	CHECK(RadioOnAfter(Replay::kRefuse, BuiltWant::kClosed, false) == std::nullopt);
	// Through the whole decision, a friend switches our radio off, then on, and a press on one that stands so already.
	CHECK(RadioOnAfter(Decide(Use::kState, BuiltWant::kOpen, false), BuiltWant::kOpen, true) == false);
	CHECK(RadioOnAfter(Decide(Use::kState, BuiltWant::kClosed, true), BuiltWant::kClosed, false) == true);
	CHECK(RadioOnAfter(Decide(Use::kState, BuiltWant::kClosed, false), BuiltWant::kClosed, true) == std::nullopt);
}

TEST("built use: the reporter sends what changed, everything on a join and every snapshot, and forgets what is gone")
{
	using namespace std::chrono_literals;
	Reporter r;
	Pieces   p;
	p.open = { { SWITCH, false }, { DOOR, true } };
	CHECK(r.Track(SWITCH));
	CHECK(r.Track(DOOR));
	CHECK(!r.Track(0x0001F2A4));  // a world reference: no game has a copy of it
	const Clock::time_point t0{};

	auto sent = r.Poll(p, t0 + 1s);
	CHECK(sent.size() == 2u);  // first: all of them
	CHECK(r.Poll(p, t0 + 1s + POLL / 2).empty());  // too soon
	CHECK(r.Poll(p, t0 + 2s).empty());             // nothing changed

	p.open[SWITCH] = true;
	sent = r.Poll(p, t0 + 3s);
	REQUIRE(sent.size() == 1u);
	CHECK((sent[0] == Entry{ SWITCH, true }));

	// A friend pressed their copy: told again though it didn't change.
	r.Resend(DOOR);
	sent = r.Poll(p, t0 + 4s);
	REQUIRE(sent.size() == 1u);
	CHECK((sent[0] == Entry{ DOOR, true }));

	r.SendAll();
	CHECK(r.Poll(p, t0 + 5s).size() == 2u);
	CHECK(r.Poll(p, t0 + 5s + SNAPSHOT + 1s).size() == 2u);

	p.open.erase(DOOR);  // scrapped
	CHECK(r.Poll(p, t0 + 6s + SNAPSHOT + 1s).empty());
	CHECK(!r.Tracks(DOOR));
	CHECK(r.Size() == 1u);
}

TEST("built use: the reporter tracks at most MAX_TRACKED pieces, and splits what it sends into packets")
{
	Reporter r;
	for (std::uint32_t i = 0; i < MAX_TRACKED; ++i) {
		CHECK(r.Track(0xFF100000 + i));
	}
	CHECK(!r.Track(0xFF200000));
	CHECK(r.Track(0xFF100000));  // one already tracked still is

	std::vector<Entry> entries;
	for (std::uint32_t i = 0; i < 600; ++i) {
		entries.push_back({ 0xFF100000 + i, false });
	}
	const auto chunks = Chunks(entries);
	REQUIRE(chunks.size() == 3u);
	CHECK(chunks[0].size() == Protocol::MAX_BUILT_STATE_ENTRIES);
	CHECK(chunks[2].size() == 600u - 2 * Protocol::MAX_BUILT_STATE_ENTRIES);
	CHECK((Chunks({}).empty()));
}

TEST("built use: a friend's copies are set as their builder's game says, waited for while not here, and left be when they won't hold")
{
	using namespace std::chrono_literals;
	Mirror m;
	Copies c;
	const Key sw{ BUILDER, SWITCH };
	const Key door{ BUILDER, DOOR };
	const Clock::time_point t0{};
	c.open[sw] = false;
	c.open[door] = std::nullopt;  // no 3D yet

	CHECK((m.Set(BUILDER, { SWITCH, true })));
	CHECK((m.Set(BUILDER, { DOOR, true })));
	CHECK(m.Refresh(c, t0 + 1s) == 1u);
	CHECK(c.open[sw] == true);
	CHECK(m.Refresh(c, t0 + 1s + REFRESH / 2) == 0u);  // too soon
	CHECK(m.Refresh(c, t0 + 2s) == 0u);                // nothing to do, and the door waits for its 3D at no cost

	c.open[door] = false;  // its cell loaded
	CHECK(m.Refresh(c, t0 + 3s) == 1u);
	CHECK(c.open[door] == true);

	// One whose own script sets it back is set MAX_SETS times and let be, until the want changes.
	c.stubborn[sw] = true;
	c.open[sw] = false;
	auto t = t0 + 4s;
	for (int i = 0; i < MAX_SETS + 3; ++i) {
		m.Refresh(c, t);
		t += 1s;
	}
	CHECK(c.sets == 1u + MAX_SETS);  // its first set counts for that want too
	m.Set(BUILDER, { SWITCH, false });  // now it stands as wanted
	m.Set(BUILDER, { SWITCH, true });
	c.stubborn[sw] = false;
	CHECK(m.Refresh(c, t) == 1u);
	CHECK(c.open[sw] == true);
	CHECK(m.WantOf(sw) == true);
	CHECK((m.WantOf({ BUILDER, OTHER }) == std::nullopt));
}

TEST("built use: a copy our player pressed is held for the builder's answer, then shows what the builder's game says")
{
	using namespace std::chrono_literals;
	Mirror m;
	Copies c;
	const Key sw{ BUILDER, SWITCH };
	const Clock::time_point t0{};
	c.open[sw] = false;
	m.Set(BUILDER, { SWITCH, false });
	CHECK(m.Refresh(c, t0 + 1s) == 0u);

	// Our player turns it: the copy shows it at once, and a report sent before the builder's game had the press doesn't undo it.
	c.open[sw] = true;
	m.Pressed(sw, t0 + 2s);
	m.Set(BUILDER, { SWITCH, false });
	CHECK(m.Refresh(c, t0 + 2s + PRESS_HOLD / 2) == 0u);
	CHECK(c.open[sw] == true);

	// The builder's game refused it: once the hold is over, the copy is put back.
	CHECK(m.Refresh(c, t0 + 2s + PRESS_HOLD + 1s) == 1u);
	CHECK(c.open[sw] == false);

	// Taken: the builder's answer matches the copy, and nothing is set.
	c.open[sw] = true;
	m.Pressed(sw, t0 + 10s);
	m.Set(BUILDER, { SWITCH, true });
	CHECK(m.Refresh(c, t0 + 10s + PRESS_HOLD + 1s) == 0u);
	CHECK(c.open[sw] == true);
}

TEST("built use: the mirror keeps at most MAX_MIRRORED pieces, forgets one, and looks afresh after a load")
{
	using namespace std::chrono_literals;
	Mirror m;
	for (std::uint32_t i = 0; i < MAX_MIRRORED; ++i) {
		CHECK((m.Set(BUILDER, { 0xFF100000 + i, true })));
	}
	CHECK((!m.Set(BUILDER, { 0xFF200000, true })));
	CHECK(m.Dropped() == 1u);
	CHECK((m.Set(BUILDER, { 0xFF100000, false })));  // one kept takes a new want
	m.Forget({ BUILDER, 0xFF100000 });
	CHECK(m.Size() == MAX_MIRRORED - 1);

	Mirror  small;
	Copies  c;
	const Key sw{ BUILDER, SWITCH };
	const Clock::time_point t0{};
	c.open[sw] = false;
	c.stubborn[sw] = true;
	small.Set(BUILDER, { SWITCH, true });
	auto t = t0 + 1s;
	for (int i = 0; i < MAX_SETS + 1; ++i) {
		small.Refresh(c, t);
		t += 1s;
	}
	CHECK(c.sets == MAX_SETS);
	small.Invalidate();  // a save was loaded: its copies are new references
	small.Refresh(c, t);
	CHECK(c.sets == MAX_SETS + 1u);
	small.Clear();
	CHECK(small.Size() == 0u);
}

TEST("built use: a press on a part never sets or presses the piece itself")
{
	for (const auto use : { BuiltUse::Use::kNone, BuiltUse::Use::kPress, BuiltUse::Use::kState, BuiltUse::Use::kOwn, BuiltUse::Use::kElsewhere }) {
		CHECK(BuiltUse::Decide(use, Protocol::BuiltWant::kPart, true) == BuiltUse::Replay::kRefuse);
	}
	// An elevator's button only sends its elevator, so a friend's stand-in may press it.
	CHECK(!BuiltUse::ForPresser(false, std::vector<std::string_view>{ "DLC05:DLC05WorkshopElevatorButtonScript" }));
}

TEST("built use: a door a friend builds under a scrapped one's ID isn't set open as that one was")
{
	Mirror                   used;
	MachineShare::AnimMirror played;
	const Key                key{ BUILDER, DOOR };
	used.Set(key.first, { key.second, true });
	played.Set(key.first, { key.second, true, "Open" });
	REQUIRE(used.WantOf(key).has_value());
	WorkshopApply::ForgetStates(key, played, used);
	CHECK(!used.WantOf(key));
	CHECK(played.Size() == 0);
}
