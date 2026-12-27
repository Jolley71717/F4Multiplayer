// The mods on an NPC's own reference (a robot's parts from the robot workbench), given to its copy in a friend's game
// (src/game/ActorMods.h): what is attached and taken off, in which order, all in one look, when our game stops trying, and
// what a game that runs the NPC says of them (parts shot off in a fight are not a new build).

#include "Test.h"

#include "game/ActorMods.h"

#include <algorithm>
#include <chrono>
#include <optional>
#include <utility>
#include <vector>

namespace
{
	using ActorMods::Gave;
	using ActorMods::Mod;
	using Clock = ActorMods::Clock;
	using std::chrono::seconds;

	constexpr Mod ARMS_CLAWS{ 0x0100A101, 0, 0 };
	constexpr Mod ARMS_SAWS{ 0x0100A102, 0, 0 };
	constexpr Mod LEGS_WHEEL{ 0x0100A201, 0, 0 };
	constexpr Mod HEAD_EYEBOT{ 0x0100A301, 0, 0 };
	constexpr Mod PAINT_RED{ 0x0100A401, 1, 0 };

	constexpr Clock::time_point T0{ std::chrono::hours{ 1 } };

	using Mods = std::vector<Mod>;

	// An entry of the engine's list (BGSMod::ObjectIndexData).
	struct Entry
	{
		std::uint32_t objectID = 0;
		std::uint8_t  index = 0;
		std::uint8_t  rank = 0;
		std::uint8_t  disabled = 0;
	};

	// What our game reads of a list with the last a_off parts shot off.
	std::optional<Mods> ReadWith(const Mods& a_mods, std::size_t a_off)
	{
		std::vector<Entry> list;
		for (std::size_t n = 0; n < a_mods.size(); ++n) {
			list.push_back({ a_mods[n].mod, a_mods[n].index, a_mods[n].rank, static_cast<std::uint8_t>(n + a_off >= a_mods.size() ? 1 : 0) });
		}
		return ActorMods::Listed(list);
	}

	// A copy as the engine keeps it: attaching puts a part where another of its place sat, a part whose place is missing
	// doesn't stay, and each frame's changes are one rebuild however many they are.
	struct Copy
	{
		struct Place
		{
			std::uint32_t mod;
			int           place;       // what it fills: one part each
			std::uint32_t parent = 0;  // the part that brings the place, 0 for the body itself
		};

		Mods                       build;
		std::vector<Place>         places;
		std::vector<std::uint32_t> refused;  // mods that never take
		bool                       scripted = true;
		bool                       mayChange = true;
		int                        scriptLooks = 0;
		int                        attaches = 0;
		int                        removes = 0;
		bool                       flagged = false;
		int                        rebuilds = 0;

		const Place* PlaceOf(std::uint32_t a_mod) const
		{
			const auto it = std::ranges::find(places, a_mod, &Place::mod);
			return it != places.end() ? &*it : nullptr;
		}

		void DropInvalid()
		{
			bool dropped = true;
			while (dropped) {
				const auto now = build;  // looked in while the list itself is being cut
				const auto count = std::erase_if(build, [&](const Mod& a_mod) {
					const auto place = PlaceOf(a_mod.mod);
					return place && place->parent != 0 && std::ranges::find(now, place->parent, &Mod::mod) == now.end();
				});
				dropped = count > 0;
			}
		}

		bool Scripted()
		{
			++scriptLooks;
			return scripted;
		}
		bool MayChange() { return mayChange; }
		void Attach(const Mod& a_mod)
		{
			++attaches;
			flagged = true;
			if (std::ranges::find(refused, a_mod.mod) != refused.end()) {
				return;
			}
			if (const auto place = PlaceOf(a_mod.mod)) {
				std::erase_if(build, [&](const Mod& a_has) {
					const auto other = PlaceOf(a_has.mod);
					return other && other->place == place->place && a_has.index == a_mod.index;
				});
			}
			build.push_back(a_mod);
			DropInvalid();
		}
		void Remove(const Mod& a_mod)
		{
			++removes;
			flagged = true;
			std::erase_if(build, [&](const Mod& a_has) { return a_has.mod == a_mod.mod && a_has.index == a_mod.index; });
			DropInvalid();
		}
		std::optional<Mods> Read() { return build; }

		// The frame ends: the engine takes the flags together.
		void Frame()
		{
			rebuilds += flagged ? 1 : 0;
			flagged = false;
		}
	};

	Gave Look(ActorMods::Work& a_work, Copy& a_copy, Clock::time_point a_now = T0)
	{
		const auto gave = a_work.Give(a_copy.build, a_now, a_copy);
		a_copy.Frame();
		return gave;
	}
}

TEST("actor mods: the copy gains what the session's robot has and loses what it lacks")
{
	const std::vector<Mod> want{ ARMS_SAWS, LEGS_WHEEL, PAINT_RED };
	const auto             plan = ActorMods::Diff(Mods{ ARMS_CLAWS, LEGS_WHEEL }, want);
	REQUIRE(plan.remove.size() == 1);
	CHECK(plan.remove[0].mod == ARMS_CLAWS.mod);
	REQUIRE(plan.attach.size() == 2);
	CHECK(plan.attach[0].mod == ARMS_SAWS.mod);
	CHECK(plan.attach[1].mod == PAINT_RED.mod);
	CHECK(plan.attach[1].index == 1);  // its attach index goes with it
	CHECK(ActorMods::Diff(want, want).Empty());
	// The same mod and index named twice is one change.
	const std::vector<Mod> twice{ PAINT_RED, PAINT_RED };
	CHECK(ActorMods::Diff({}, twice).attach.size() == 1);
	CHECK(ActorMods::Diff(twice, {}).remove.size() == 1);
}

TEST("actor mods: one mod at two attach indexes is two parts, and one at the wrong index is moved")
{
	constexpr Mod PAINT_TORSO{ 0x0100A402, 1, 0 };
	constexpr Mod PAINT_HEAD{ 0x0100A402, 2, 0 };
	const std::vector<Mod> both{ PAINT_TORSO, PAINT_HEAD };
	// Painted on the torso alone: the head is still to do.
	const auto plan = ActorMods::Diff(Mods{ PAINT_TORSO }, both);
	REQUIRE(plan.attach.size() == 1);
	CHECK(plan.attach[0].index == 2);
	CHECK(plan.remove.empty());
	// The right mod at the wrong index goes on at the right one, and the other comes off by its index.
	ActorMods::Work work;
	work.Want(std::vector<Mod>{ PAINT_TORSO });
	Copy copy;
	copy.build = Mods{ PAINT_HEAD };
	CHECK(Look(work, copy) == Gave::kGiven);
	REQUIRE(copy.build.size() == 1);
	CHECK(copy.build[0].index == 1);
	// The same build listed in another order is the same report.
	ActorMods::Work order;
	CHECK(order.Want(both));
	CHECK(!order.Want(std::vector<Mod>{ PAINT_HEAD, PAINT_TORSO }));
}

TEST("actor mods: a part shot off is read as one the robot is built with, and its mark is not said")
{
	const Mods built{ LEGS_WHEEL, HEAD_EYEBOT, PAINT_RED, ARMS_SAWS };
	for (std::size_t off = 0; off <= built.size(); ++off) {
		const auto read = ReadWith(built, off);
		REQUIRE(read.has_value());
		CHECK(*read == built);  // the very same list, order and all: the report repeats, so nothing is sent
	}
	// Ours broken, theirs whole: nothing to attach or take off. A part the build doesn't have comes off, broken or not.
	const auto broken = *ReadWith(built, 2);
	CHECK(ActorMods::Diff(broken, built).Empty());
	CHECK(ActorMods::Diff(broken, Mods{ LEGS_WHEEL, HEAD_EYEBOT, PAINT_RED }).remove.size() == 1);
	// One made at runtime, on or off, or too many: not read at all.
	CHECK(!ReadWith(Mods{ LEGS_WHEEL, { 0xFF000DA1, 0, 0 } }, 0).has_value());
	CHECK(!ReadWith(Mods{ LEGS_WHEEL, { 0xFF000DA1, 0, 0 } }, 1).has_value());
	CHECK(!ReadWith(Mods(Protocol::MAX_ACTOR_MODS + 1, LEGS_WHEEL), 0).has_value());
}

TEST("actor mods: all of a build's changes are made in one look, one rebuild of the copy")
{
	ActorMods::Work work;
	Copy            copy;
	Mods            want;
	for (std::uint8_t n = 0; n < 18; ++n) {
		want.push_back({ 0x0100B000u + n, n, 0 });
	}
	copy.build = Mods(want.begin(), want.begin() + 13);
	copy.build.push_back(ARMS_CLAWS);
	CHECK(work.Want(want));
	CHECK(!work.Want(want));  // the same report again changes nothing
	CHECK(Look(work, copy) == Gave::kGiven);
	CHECK(copy.attaches == 5);
	CHECK(copy.removes == 1);
	CHECK(work.calls == 6);
	CHECK(copy.rebuilds == 1);
	CHECK(ActorMods::Diff(copy.build, want).Empty());
	CHECK(work.done);
	CHECK(work.gearDue);  // the owner's gear goes on again: an arm brings its weapon
	CHECK(!work.Open());
	CHECK(Look(work, copy, T0 + seconds{ 1 }) == Gave::kNothing);
	CHECK(copy.rebuilds == 1);
	// Mirrored again as a save had it: looked at afresh.
	copy.build = Mods{ ARMS_CLAWS };
	work.Again();
	CHECK(work.Open());
	CHECK(Look(work, copy, T0 + seconds{ 2 }) == Gave::kGiven);
	CHECK(copy.rebuilds == 2);
	// And one that is the build already isn't touched.
	work.Again();
	CHECK(Look(work, copy, T0 + seconds{ 3 }) == Gave::kMatched);
	CHECK(copy.rebuilds == 2);
}

TEST("actor mods: a part listed before the one it sits on, and a torso that drops the arms, still come out whole in one look")
{
	constexpr std::uint32_t OLD_TORSO = 0x0100C001, NEW_TORSO = 0x0100C002, ARM = 0x0100C003, HAND = 0x0100C004, OLD_ARM = 0x0100C005;
	const std::vector<Mod>  want{ { HAND, 0, 0 }, { ARM, 0, 0 }, { NEW_TORSO, 0, 0 } };
	Copy                    copy;
	copy.places = { { OLD_TORSO, 1 }, { NEW_TORSO, 1 }, { ARM, 2, NEW_TORSO }, { OLD_ARM, 2, OLD_TORSO }, { HAND, 3, ARM } };
	copy.build = Mods{ { OLD_TORSO, 0, 0 }, { OLD_ARM, 0, 0 } };
	ActorMods::Work work;
	work.Want(want);
	CHECK(Look(work, copy) == Gave::kGiven);
	CHECK(ActorMods::Diff(copy.build, want).Empty());
	CHECK(copy.removes == 0);  // each took the old one's place
	CHECK(copy.rebuilds == 1);
}

TEST("actor mods: a part the engine won't attach is given up on until the session's robot changes, and nothing is taken off for it")
{
	ActorMods::Work work;
	Copy            copy;
	copy.build = Mods{ ARMS_CLAWS };
	copy.refused = { ARMS_SAWS.mod };
	work.Want(std::vector<Mod>{ ARMS_SAWS });
	CHECK(Look(work, copy) == Gave::kGaveUp);
	CHECK(copy.attaches == 1);
	CHECK(copy.removes == 0);  // it keeps its old arms
	CHECK(copy.rebuilds == 1);
	CHECK(work.gaveUp);
	CHECK(!work.gearDue);
	CHECK(work.Open());  // the copy isn't the build: not said if we come to run it
	// Mirrored again every few seconds at a cell's edge: still given up on, no new blink.
	for (int n = 1; n < 10; ++n) {
		work.Again();
		CHECK(Look(work, copy, T0 + seconds{ n }) == Gave::kNothing);
	}
	CHECK(copy.rebuilds == 1);
	// Found the build after all: done.
	auto after = work;
	CHECK(after.Check(Mods{ ARMS_SAWS }));
	CHECK(!after.gaveUp);
	// A new build: tried again.
	CHECK(work.Want(std::vector<Mod>{ HEAD_EYEBOT }));
	CHECK(Look(work, copy, T0 + seconds{ 20 }) == Gave::kGiven);
	REQUIRE(copy.build.size() == 1);
	CHECK(copy.build[0].mod == HEAD_EYEBOT.mod);
}

TEST("actor mods: a copy that isn't ours to change is let be, and given up on after a few looks")
{
	ActorMods::Work work;
	Copy            copy;
	copy.mayChange = false;
	work.Want(std::vector<Mod>{ ARMS_SAWS });
	CHECK(Look(work, copy) == Gave::kRefused);
	CHECK(Look(work, copy) == Gave::kRefused);
	CHECK(Look(work, copy) == Gave::kGaveUp);
	CHECK(copy.attaches == 0);
	CHECK(work.calls == 0);
}

TEST("actor mods: a copy with no Actor script bound (a brahmin) keeps its own, is never given up on, and is looked at again")
{
	constexpr Mod HORNS_L02{ 0x000E213C, 0, 0 };
	constexpr Mod HORNS_L03{ 0x000E213D, 0, 0 };
	ActorMods::Work work;
	Copy            copy;
	copy.build = Mods{ HORNS_L02 };
	copy.scripted = false;
	work.Want(std::vector<Mod>{ HORNS_L03 });
	for (int tick = 0; tick < 20; ++tick) {
		CHECK(Look(work, copy, T0 + seconds{ tick }) == (tick % 5 == 0 ? Gave::kNoScript : Gave::kNothing));
	}
	CHECK(copy.scriptLooks == 4);  // at 0, 5, 10 and 15 s
	CHECK(copy.attaches == 0);
	CHECK(!work.gaveUp);
	CHECK(work.Open());  // not the build: not said if our game comes to run it
	CHECK(work.Resting(T0 + seconds{ 19 }));
	// Mirrored anew, its script may be bound by then: looked at at once.
	copy.scripted = true;
	CHECK(Look(work, copy, T0 + seconds{ 19 }) == Gave::kNothing);
	work.Again();
	CHECK(Look(work, copy, T0 + seconds{ 19 }) == Gave::kGiven);
	CHECK(!work.noScript);
	// A new build clears the mark too.
	copy.scripted = false;
	work.Want(std::vector<Mod>{ HORNS_L02 });
	CHECK(Look(work, copy, T0 + seconds{ 30 }) == Gave::kNoScript);
	CHECK(work.Want(std::vector<Mod>{ HORNS_L02, PAINT_RED }));
	CHECK(!work.noScript);
	// One that already is the build is done, and its script object isn't looked up.
	ActorMods::Work same;
	Copy            twin;
	twin.build = Mods{ HORNS_L02 };
	twin.scripted = false;
	same.Want(std::vector<Mod>{ HORNS_L02 });
	CHECK(Look(same, twin) == Gave::kMatched);
	CHECK(twin.scriptLooks == 0);
}

TEST("actor mods: a copy is changed only while mirrored, loaded, up, calm and the game running")
{
	CHECK(ActorMods::Ready(true, true, false, false, false));
	CHECK(!ActorMods::Ready(false, true, false, false, false));
	CHECK(!ActorMods::Ready(true, false, false, false, false));
	CHECK(!ActorMods::Ready(true, true, true, false, false));
	CHECK(!ActorMods::Ready(true, true, false, true, false));
	CHECK(!ActorMods::Ready(true, true, false, false, true));
}

namespace
{
	// Ada as the rig had her: 18 parts.
	Mods Ada()
	{
		Mods build;
		for (std::uint8_t n = 0; n < 18; ++n) {
			build.push_back({ 0x0100D000u + n, n, 0 });
		}
		return build;
	}

	// What a game that runs the NPC reports of it, as the server is told.
	Protocol::NpcEquipment Report(std::uint32_t a_ref, const ActorMods::Said& a_said, const Mods& a_mods)
	{
		Protocol::NpcEquipment report;
		report.refId = a_ref;
		report.modsRead = a_said.read;
		report.modsChanged = a_said.changed;
		if (a_said.read) {
			report.actorMods = a_mods;
		}
		return report;
	}
}

TEST("actor mods: parts shot off a robot are never said as a change, however often and however long they stay off")
{
	std::optional<Mods> first;
	CHECK(ActorMods::Say(false, first, Ada()).read);
	for (int knock = 0; knock < 14; ++knock) {
		for (const auto off : { std::size_t{ 1 }, std::size_t{ 2 }, std::size_t{ 4 }, std::size_t{ 5 }, std::size_t{ 0 } }) {
			const auto said = ActorMods::Say(false, first, *ReadWith(Ada(), off));
			CHECK(said.read);
			CHECK(!said.changed);
		}
	}
	for (int second = 0; second < 600; ++second) {
		CHECK(!ActorMods::Say(false, first, *ReadWith(Ada(), 2)).changed);
	}
	CHECK(*first == Ada());
}

TEST("actor mods: a robot first read with parts shot off is said whole, in a fight or out of one")
{
	std::optional<Mods> first;
	const auto          said = ActorMods::Say(false, first, *ReadWith(Ada(), 5));
	CHECK(said.read);
	CHECK(!said.changed);
	REQUIRE(first.has_value());
	CHECK(*first == Ada());
	CHECK(!ActorMods::Say(false, first, Ada()).changed);  // healed
}

TEST("actor mods: an arm off for a minute, a hand-off, and healed in the first world: nothing said as changed, nothing taken off anywhere")
{
	constexpr std::uint32_t ADA = 0x0100FF12;
	constexpr std::uint32_t FIRST = 1, SECOND = 2;
	SessionBuilds::Book     server;
	Copy                    here, there;  // Ada in the first runner's world and in the friend's
	here.build = there.build = Ada();
	ActorMods::Work hereWork, thereWork;

	// The first game runs her and loses her an arm for a minute. The friend's mirrors her all the while.
	std::optional<Mods> hereFirst;
	for (int second = 0; second < 60; ++second) {
		const auto mods = *ReadWith(here.build, second < 5 ? 0 : 2);
		auto       report = Report(ADA, ActorMods::Say(false, hereFirst, mods), mods);
		CHECK(!report.modsChanged);
		server.Judge(FIRST, false, report);
		CHECK(SessionBuilds::Same(report.actorMods, Ada()));
		thereWork.Want(report.actorMods);
		Look(thereWork, there, T0 + seconds{ second });
	}
	// The friend's game takes her over. Ours mirrors her with the arm still off, and again once it has healed.
	std::optional<Mods> thereFirst;
	for (int second = 60; second < 120; ++second) {
		const bool open = !thereWork.Check(there.build);
		CHECK(!open);
		auto report = Report(ADA, ActorMods::Say(open, thereFirst, there.build), there.build);
		CHECK(!report.modsChanged);
		server.Judge(SECOND, false, report);
		CHECK(SessionBuilds::Same(report.actorMods, Ada()));
		hereWork.Want(report.actorMods);
		hereWork.Again();  // mirrored anew each time
		CHECK(hereWork.Give(*ReadWith(here.build, second < 90 ? 2 : 0), T0 + seconds{ second }, here) == Gave::kMatched);
		here.Frame();
	}
	for (const auto* copy : { &here, &there }) {
		CHECK(copy->attaches == 0);
		CHECK(copy->removes == 0);
		CHECK(copy->rebuilds == 0);
		CHECK(copy->build == Ada());
	}
}

TEST("actor mods: a change at the robot workbench is said at the next read, parts shot off or not")
{
	std::optional<Mods> first;
	CHECK(!ActorMods::Say(false, first, Mods{}).read);  // its instance not there yet: nothing said, nothing kept
	CHECK(!first.has_value());
	CHECK(!ActorMods::Say(false, first, Mods{ ARMS_SAWS, LEGS_WHEEL }).changed);
	CHECK(!ActorMods::Say(false, first, Mods{ LEGS_WHEEL, ARMS_SAWS }).changed);  // another order
	auto said = ActorMods::Say(false, first, Mods{ ARMS_CLAWS, LEGS_WHEEL });
	CHECK(said.read);
	CHECK(said.changed);
	CHECK(!ActorMods::Say(false, first, Mods{ ARMS_CLAWS, LEGS_WHEEL }).changed);  // once
	// With an arm shot off, a new head: said at once, with the arm.
	const Mods headed{ LEGS_WHEEL, HEAD_EYEBOT, ARMS_CLAWS };
	CHECK(!ActorMods::Say(false, first, *ReadWith(Mods{ LEGS_WHEEL, ARMS_CLAWS }, 1)).changed);
	CHECK(ActorMods::Say(false, first, *ReadWith(headed, 1)).changed);
	CHECK(*first == headed);
	CHECK(!ActorMods::Say(false, first, headed).changed);  // healed
}

TEST("actor mods: a robot taken over before it was given the session's build isn't said, and a workbench change after is")
{
	ActorMods::Work work;
	work.Want(Mods{ ARMS_SAWS, LEGS_WHEEL });
	std::optional<Mods> first;
	const Mods          stock{ LEGS_WHEEL, ARMS_CLAWS };
	CHECK(!work.Check(stock));
	CHECK(!ActorMods::Say(work.Open(), first, stock).read);
	REQUIRE(first.has_value());
	CHECK(!ActorMods::Say(work.Open(), first, *ReadWith(stock, 1)).read);  // an arm shot off: nobody's build either
	// Our player rebuilds it: said with our work still open, and our work's from then on.
	const Mods rebuilt{ HEAD_EYEBOT, ARMS_SAWS, LEGS_WHEEL };
	CHECK(!work.Check(rebuilt));
	const auto said = ActorMods::Say(work.Open(), first, rebuilt);
	CHECK(said.read);
	CHECK(said.changed);
	work.Mine(rebuilt);
	CHECK(!work.Open());
	CHECK(!ActorMods::Say(work.Open(), first, rebuilt).changed);
	// Mirrored again later, with our build as the session's: nothing to undo.
	CHECK(!work.Want(Mods{ LEGS_WHEEL, HEAD_EYEBOT, ARMS_SAWS }));
	work.Again();
	Copy copy;
	copy.build = rebuilt;
	CHECK(Look(work, copy) == Gave::kMatched);
	CHECK(copy.rebuilds == 0);
}

TEST("actor mods: a robot taken over that already is the session's build is said, one with parts shot off too")
{
	ActorMods::Work work;
	work.Want(Mods{ ARMS_SAWS, LEGS_WHEEL });
	CHECK(!work.Check(Mods{ ARMS_CLAWS, LEGS_WHEEL }));
	CHECK(work.Open());
	CHECK(work.Check(*ReadWith(Mods{ LEGS_WHEEL, ARMS_SAWS }, 1)));
	CHECK(!work.Open());
}

namespace
{
	constexpr std::uint32_t ROBOT = 0x0100FD5A, OTHER = 0x0100FD5B;
	const Mods              BEFORE{ ARMS_CLAWS, LEGS_WHEEL };
	const Mods              LOOKED{ ARMS_SAWS, LEGS_WHEEL };
	const Mods              BUILT{ ARMS_SAWS, HEAD_EYEBOT, LEGS_WHEEL };

	// One look of the game that runs a robot: what is said, and the build that goes with it.
	std::pair<ActorMods::Said, Mods> LookAt(ActorMods::BenchHold& a_hold, bool a_browsing, std::optional<Mods>& a_first, Mods a_now, std::uint32_t a_id = ROBOT, bool a_open = false)
	{
		const auto said = a_hold.Say(a_browsing, a_id, a_open, a_first, a_now);
		return { said, a_now };
	}
}

TEST("robot bench: parts only looked at are never said, and the build is said once as the menu closes")
{
	ActorMods::BenchHold hold;
	std::optional<Mods>  first;
	CHECK(LookAt(hold, false, first, BEFORE).first.read);
	for (int part = 0; part < 8; ++part) {
		const auto [said, build] = LookAt(hold, true, first, part % 2 == 0 ? LOOKED : BUILT);
		CHECK(said.read);
		CHECK(!said.changed);
		CHECK(build == BEFORE);  // the report is the one before, so it isn't sent
	}
	CHECK(hold.Holds(ROBOT));
	const auto [said, build] = LookAt(hold, false, first, BUILT);
	CHECK(said.changed);
	CHECK(build == BUILT);
	CHECK(!hold.Holds(ROBOT));
	CHECK(!LookAt(hold, false, first, BUILT).first.changed);
}

TEST("robot bench: left as it was, nothing is said; a robot first seen with the menu open is said then, and its build after")
{
	ActorMods::BenchHold hold;
	std::optional<Mods>  first;
	CHECK(LookAt(hold, false, first, BEFORE).first.read);
	CHECK(!LookAt(hold, true, first, LOOKED).first.changed);
	CHECK(!LookAt(hold, true, first, BEFORE).first.changed);
	CHECK(!hold.Holds(ROBOT));
	CHECK(!LookAt(hold, false, first, BEFORE).first.changed);

	std::optional<Mods> made;
	CHECK(LookAt(hold, true, made, LOOKED, OTHER).first.read);
	CHECK(!LookAt(hold, true, made, BUILT, OTHER).first.changed);
	CHECK(LookAt(hold, false, made, BUILT, OTHER).first.changed);
}

TEST("robot bench: a read made before its instance is there neither says nor settles anything")
{
	ActorMods::BenchHold hold;
	std::optional<Mods>  first;
	CHECK(LookAt(hold, false, first, BEFORE).first.read);
	CHECK(!LookAt(hold, true, first, LOOKED).first.changed);
	CHECK(!LookAt(hold, false, first, Mods{}).first.read);
	CHECK(hold.Holds(ROBOT));
	CHECK(LookAt(hold, false, first, LOOKED).first.changed);
}

TEST("robot bench: the menu holds while it is open and a second after, never one of the world before a load")
{
	using ActorMods::Browsing;
	const auto s = [](int a_n) { return T0 + seconds{ a_n }; };
	constexpr Clock::time_point NEVER{};
	CHECK(!Browsing(false, NEVER, NEVER, NEVER, s(0)));
	CHECK(Browsing(true, s(0), NEVER, NEVER, s(0)));
	CHECK(Browsing(true, s(0), NEVER, NEVER, s(3600)));
	CHECK(Browsing(false, s(0), s(10), NEVER, s(10)));
	CHECK(!Browsing(false, s(0), s(10), NEVER, s(11)));
	// loaded at 20 with the menu open: its closing may never have been said
	CHECK(!Browsing(true, s(0), NEVER, s(20), s(21)));
	CHECK(!Browsing(false, s(0), s(19), s(20), s(19)));
	CHECK(Browsing(true, s(30), s(19), s(20), s(31)));
}

TEST("robot bench: a robot let go with the menu's build unsaid is said first, and only if it is another")
{
	ActorMods::BenchHold hold;
	std::optional<Mods>  first;
	CHECK(!hold.LastWord(ROBOT, BUILT));  // nothing held: the last report stands
	CHECK(LookAt(hold, false, first, BEFORE).first.read);
	CHECK(!LookAt(hold, true, first, LOOKED).first.changed);
	CHECK(hold.LastWord(ROBOT, BUILT));
	CHECK(!hold.LastWord(ROBOT, BUILT));  // once
	CHECK(!LookAt(hold, true, first, LOOKED).first.changed);
	CHECK(!hold.LastWord(ROBOT, BEFORE));  // looked at and put back
	CHECK(!hold.Holds(ROBOT));
}

TEST("robot bench: a build the session dropped before is said in the next run of the robot, in that session and world alone")
{
	for (const int then : { 0, 1, 2 }) {
		ActorMods::BenchHold hold;
		hold.Welcome(7);
		std::optional<Mods> first;
		CHECK(LookAt(hold, false, first, BEFORE).first.read);
		CHECK(!LookAt(hold, true, first, BUILT).first.changed);
		CHECK(!hold.LastWord(ROBOT, Mods{}));  // it can't be read: owed still
		CHECK(hold.Holds(ROBOT));
		first.reset();  // the run is over
		if (then == 1) {
			hold.Welcome(8);
		} else {
			hold.Welcome(7);
		}
		if (then == 2) {
			hold.Loaded();
		}
		const auto [said, build] = LookAt(hold, false, first, BUILT);
		CHECK(said.read);
		CHECK(said.changed == (then == 0));
		CHECK(build == BUILT);
		CHECK(!LookAt(hold, false, first, BUILT).first.changed);
	}
}

TEST("robot bench: nothing of a robot's gear is reported while its parts are looked at, and all of it once after")
{
	// The robot as each look reads it: its build, and the weapon the part under the cursor brought.
	struct Look
	{
		bool browsing;
		Mods build;
		int  weapon;
	};
	const Look                       LOOKS[] = { { false, BEFORE, 1 }, { true, BEFORE, 1 }, { true, LOOKED, 1 }, { true, LOOKED, 2 }, { true, BUILT, 3 },
							  { true, BEFORE, 3 }, { true, BEFORE, 1 }, { true, BUILT, 3 }, { false, BUILT, 3 }, { false, BUILT, 3 }, { false, BUILT, 4 } };
	ActorMods::BenchHold             hold;
	std::optional<Mods>              first;
	std::vector<std::pair<Mods, int>> sent;
	for (const auto& look : LOOKS) {
		const auto [said, build] = LookAt(hold, look.browsing, first, look.build);
		if (!hold.Quiet(ROBOT, !sent.empty(), said) && (sent.empty() || sent.back() != std::pair{ build, look.weapon })) {
			sent.emplace_back(build, look.weapon);
		}
	}
	// as it was, then the build with its weapon, then a change of its gear as ever
	CHECK((sent == std::vector<std::pair<Mods, int>>{ { BEFORE, 1 }, { BUILT, 3 }, { BUILT, 4 } }));
}

TEST("robot bench: gear is reported as ever for a robot not reported yet, one not looked at, and in the world after a load")
{
	ActorMods::BenchHold hold;
	std::optional<Mods>  first;
	CHECK(LookAt(hold, false, first, BEFORE).first.read);
	CHECK(!hold.Quiet(ROBOT, true, LookAt(hold, true, first, BEFORE).first));
	const auto held = LookAt(hold, true, first, LOOKED).first;
	CHECK(hold.Quiet(ROBOT, true, held));
	CHECK(!hold.Quiet(ROBOT, false, held));
	CHECK(!hold.Quiet(OTHER, true, held));
	CHECK(!hold.Quiet(ROBOT, true, { .read = true, .changed = true }));
	CHECK(!LookAt(hold, true, first, BEFORE).first.changed);
	CHECK(hold.Quiet(ROBOT, true, held));  // the last part's weapon is still on it
	hold.Loaded();
	CHECK(!hold.Quiet(ROBOT, true, held));
}

TEST("robot bench: the builds held are bounded; one more is said as it comes")
{
	ActorMods::BenchHold hold;
	for (std::uint32_t i = 1; i <= ActorMods::BenchHold::MAX_HELD + 1; ++i) {
		std::optional<Mods> first;
		CHECK(LookAt(hold, false, first, BEFORE, i).first.read);
		CHECK(LookAt(hold, true, first, LOOKED, i).first.changed == (i > ActorMods::BenchHold::MAX_HELD));
	}
}
