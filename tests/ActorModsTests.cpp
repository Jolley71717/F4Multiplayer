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
	using ActorMods::Build;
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

	Build On(std::vector<Mod> a_on) { return Build{ std::move(a_on), {} }; }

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

		Build                      build;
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
				const auto now = build.on;  // looked in while the list itself is being cut
				const auto count = std::erase_if(build.on, [&](const Mod& a_mod) {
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
				std::erase_if(build.on, [&](const Mod& a_has) {
					const auto other = PlaceOf(a_has.mod);
					return other && other->place == place->place && a_has.index == a_mod.index;
				});
			}
			build.on.push_back(a_mod);
			DropInvalid();
		}
		void Remove(const Mod& a_mod)
		{
			++removes;
			flagged = true;
			std::erase_if(build.on, [&](const Mod& a_has) { return a_has.mod == a_mod.mod && a_has.index == a_mod.index; });
			DropInvalid();
		}
		std::optional<Build> Read() { return build; }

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
	const auto             plan = ActorMods::Diff(On({ ARMS_CLAWS, LEGS_WHEEL }), want);
	REQUIRE(plan.remove.size() == 1);
	CHECK(plan.remove[0].mod == ARMS_CLAWS.mod);
	REQUIRE(plan.attach.size() == 2);
	CHECK(plan.attach[0].mod == ARMS_SAWS.mod);
	CHECK(plan.attach[1].mod == PAINT_RED.mod);
	CHECK(plan.attach[1].index == 1);  // its attach index goes with it
	CHECK(ActorMods::Diff(On(want), want).Empty());
	// The same mod and index named twice is one change.
	const std::vector<Mod> twice{ PAINT_RED, PAINT_RED };
	CHECK(ActorMods::Diff({}, twice).attach.size() == 1);
	CHECK(ActorMods::Diff(On(twice), {}).remove.size() == 1);
}

TEST("actor mods: one mod at two attach indexes is two parts, and one at the wrong index is moved")
{
	constexpr Mod PAINT_TORSO{ 0x0100A402, 1, 0 };
	constexpr Mod PAINT_HEAD{ 0x0100A402, 2, 0 };
	const std::vector<Mod> both{ PAINT_TORSO, PAINT_HEAD };
	// Painted on the torso alone: the head is still to do.
	const auto plan = ActorMods::Diff(On({ PAINT_TORSO }), both);
	REQUIRE(plan.attach.size() == 1);
	CHECK(plan.attach[0].index == 2);
	CHECK(plan.remove.empty());
	// The right mod at the wrong index goes on at the right one, and the other comes off by its index.
	ActorMods::Work work;
	work.Want(std::vector<Mod>{ PAINT_TORSO });
	Copy copy;
	copy.build = On({ PAINT_HEAD });
	CHECK(Look(work, copy) == Gave::kGiven);
	REQUIRE(copy.build.on.size() == 1);
	CHECK(copy.build.on[0].index == 1);
	// The same build listed in another order is the same report.
	ActorMods::Work order;
	CHECK(order.Want(both));
	CHECK(!order.Want(std::vector<Mod>{ PAINT_HEAD, PAINT_TORSO }));
}

TEST("actor mods: a part shot off our copy is neither attached nor taken off")
{
	const Build broken{ { LEGS_WHEEL }, { ARMS_SAWS } };
	CHECK(ActorMods::Diff(broken, std::vector<Mod>{ ARMS_SAWS, LEGS_WHEEL }).Empty());
	CHECK(ActorMods::Diff(broken, std::vector<Mod>{ LEGS_WHEEL }).Empty());
	// A new arm is given all the same.
	const auto plan = ActorMods::Diff(broken, std::vector<Mod>{ ARMS_CLAWS, LEGS_WHEEL });
	CHECK(plan.attach.size() == 1);
	CHECK(plan.remove.empty());
	CHECK(broken.Whole().size() == 2);
}

TEST("actor mods: all of a build's changes are made in one look, one rebuild of the copy")
{
	ActorMods::Work work;
	Copy            copy;
	std::vector<Mod> want;
	for (std::uint8_t n = 0; n < 18; ++n) {
		want.push_back({ 0x0100B000u + n, n, 0 });
	}
	copy.build = On({ want.begin(), want.begin() + 13 });
	copy.build.on.push_back(ARMS_CLAWS);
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
	copy.build = On({ ARMS_CLAWS });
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
	copy.build = On({ { OLD_TORSO, 0, 0 }, { OLD_ARM, 0, 0 } });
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
	copy.build = On({ ARMS_CLAWS });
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
	CHECK(after.Check(On({ ARMS_SAWS })));
	CHECK(!after.gaveUp);
	// A new build: tried again.
	CHECK(work.Want(std::vector<Mod>{ HEAD_EYEBOT }));
	CHECK(Look(work, copy, T0 + seconds{ 20 }) == Gave::kGiven);
	REQUIRE(copy.build.on.size() == 1);
	CHECK(copy.build.on[0].mod == HEAD_EYEBOT.mod);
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
	copy.build = On({ HORNS_L02 });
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
	twin.build = On({ HORNS_L02 });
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
	// Ada as the rig had her: 18 parts, of which the last a_off are shot off.
	Build Ada(std::size_t a_off)
	{
		Build build;
		for (std::uint8_t n = 0; n < 18; ++n) {
			(n < 18 - a_off ? build.on : build.off).push_back({ 0x0100D000u + n, n, 0 });
		}
		return build;
	}
}

TEST("actor mods: parts shot off a robot that gets up whole again are never said, however often")
{
	ActorMods::Run run;
	auto           at = T0;
	CHECK(run.Say(Ada(0), false, false, at).read);
	for (int knock = 0; knock < 14; ++knock) {
		for (const std::size_t off : { std::size_t{ 1 }, std::size_t{ 2 }, std::size_t{ 4 }, std::size_t{ 5 } }) {  // 17, 16, 14, 13 left
			const auto said = run.Say(Ada(off), false, true, at += seconds{ 1 });
			CHECK(said.read);
			CHECK(!said.changed);
			CHECK(run.said->size() == 18);  // the list said again: the report is the same, so nothing is sent
		}
		run.Unsettle();  // down
		CHECK(!run.Say(Ada(0), false, true, at += seconds{ 4 }).changed);
		CHECK(run.said->size() == 18);
	}
}

TEST("actor mods: a part that stays off is said once it has for PARTS_SETTLE out of combat and up")
{
	ActorMods::Run run;
	run.Say(Ada(0), false, false, T0);
	CHECK(!run.Say(Ada(2), false, true, T0 + seconds{ 1 }).changed);
	CHECK(!run.Say(Ada(2), false, true, T0 + seconds{ 60 }).changed);  // a long fight: not in it
	const auto calm = T0 + seconds{ 61 };
	CHECK(!run.Say(Ada(2), false, false, calm).changed);
	CHECK(!run.Say(Ada(2), false, false, calm + seconds{ 8 }).changed);
	auto said = run.Say(Ada(2), false, false, calm + ActorMods::PARTS_SETTLE + seconds{ 1 });
	CHECK(said.read);
	CHECK(said.changed);
	CHECK(run.said->size() == 16);
	CHECK(!run.Say(Ada(2), false, false, calm + seconds{ 20 }).changed);  // once
	// Repaired later: the same wait, and one report.
	const auto fixed = calm + seconds{ 30 };
	CHECK(!run.Say(Ada(0), false, false, fixed).changed);
	CHECK(run.Say(Ada(0), false, false, fixed + ActorMods::PARTS_SETTLE).changed);
	CHECK(run.said->size() == 18);
}

TEST("actor mods: another loss, a new fight or lying down starts the wait again")
{
	ActorMods::Run run;
	run.Say(Ada(0), false, false, T0);
	run.Say(Ada(1), false, false, T0 + seconds{ 1 });
	CHECK(!run.Say(Ada(2), false, false, T0 + seconds{ 9 }).changed);   // one more is off
	CHECK(!run.Say(Ada(2), false, false, T0 + seconds{ 12 }).changed);
	CHECK(!run.Say(Ada(2), false, true, T0 + seconds{ 15 }).changed);   // a fight
	CHECK(!run.Say(Ada(2), false, false, T0 + seconds{ 20 }).changed);
	run.Unsettle();                                                      // down, not read
	CHECK(!run.Say(Ada(2), false, false, T0 + seconds{ 40 }).changed);
	CHECK(run.Say(Ada(2), false, false, T0 + seconds{ 50 }).changed);
}

TEST("actor mods: a change at the robot workbench is said at the next read, parts shot off or not")
{
	ActorMods::Run run;
	CHECK(!run.Say(On({}), false, false, T0).read);  // its instance not there yet: nothing said, nothing kept
	CHECK(!run.said.has_value());
	CHECK(!run.Say(On({ ARMS_SAWS, LEGS_WHEEL }), false, false, T0).changed);
	CHECK(!run.Say(On({ LEGS_WHEEL, ARMS_SAWS }), false, false, T0 + seconds{ 1 }).changed);  // another order
	auto said = run.Say(On({ ARMS_CLAWS, LEGS_WHEEL }), false, false, T0 + seconds{ 2 });
	CHECK(said.read);
	CHECK(said.changed);
	// With an arm shot off, a new head: said at once, as it is.
	run.Say(Build{ { LEGS_WHEEL }, { ARMS_CLAWS } }, false, false, T0 + seconds{ 3 });
	CHECK(run.Say(Build{ { LEGS_WHEEL, HEAD_EYEBOT }, { ARMS_CLAWS } }, false, false, T0 + seconds{ 4 }).changed);
	CHECK(run.said->size() == 2);
	// A build that changes in a fight (a limb the engine really takes the parts of) is said as the fight ends.
	CHECK(!run.Say(On({ LEGS_WHEEL }), false, true, T0 + seconds{ 5 }).changed);
	CHECK(run.said->size() == 2);
	CHECK(run.Say(On({ LEGS_WHEEL }), false, false, T0 + seconds{ 6 }).changed);
}

TEST("actor mods: a robot taken over in a fight is said with the parts shot off it")
{
	ActorMods::Run run;
	const auto     said = run.Say(Ada(5), false, true, T0);
	CHECK(said.read);
	CHECK(!said.changed);
	CHECK(run.said->size() == 18);
	CHECK(!run.Say(Ada(0), false, false, T0 + seconds{ 5 }).changed);
}

TEST("actor mods: a robot taken over before it was given the session's build isn't said, and a workbench change after is")
{
	ActorMods::Work work;
	work.Want(std::vector<Mod>{ ARMS_SAWS, LEGS_WHEEL });
	ActorMods::Run run;
	const auto     stock = On({ ARMS_CLAWS, LEGS_WHEEL });
	CHECK(!work.Check(stock));
	CHECK(!run.Say(stock, work.Open(), false, T0).read);
	REQUIRE(run.said.has_value());
	// An arm shot off for good: nobody's build, so still not said.
	const Build broken{ { LEGS_WHEEL }, { ARMS_CLAWS } };
	CHECK(!run.Say(broken, work.Open(), false, T0 + seconds{ 1 }).read);
	CHECK(!run.Say(broken, work.Open(), false, T0 + seconds{ 20 }).read);
	// Our player rebuilds it: said with our work still open, and our work's from then on.
	const auto rebuilt = On({ HEAD_EYEBOT, ARMS_SAWS, LEGS_WHEEL });
	CHECK(!work.Check(rebuilt));
	const auto said = run.Say(rebuilt, work.Open(), false, T0 + seconds{ 21 });
	CHECK(said.read);
	CHECK(said.changed);
	work.Mine(*run.said);
	CHECK(!work.Open());
	CHECK(!run.Say(rebuilt, work.Open(), false, T0 + seconds{ 22 }).changed);
	// Mirrored again later, with our build as the session's: nothing to undo.
	CHECK(!work.Want(std::vector<Mod>{ LEGS_WHEEL, HEAD_EYEBOT, ARMS_SAWS }));
	work.Again();
	Copy copy;
	copy.build = rebuilt;
	CHECK(Look(work, copy) == Gave::kMatched);
	CHECK(copy.rebuilds == 0);
}

TEST("actor mods: a robot taken over that already is the session's build is said, one with parts shot off too")
{
	ActorMods::Work work;
	work.Want(std::vector<Mod>{ ARMS_SAWS, LEGS_WHEEL });
	CHECK(!work.Check(On({ ARMS_CLAWS, LEGS_WHEEL })));
	CHECK(work.Open());
	CHECK(work.Check(Build{ { LEGS_WHEEL }, { ARMS_SAWS } }));
	CHECK(!work.Open());
}
