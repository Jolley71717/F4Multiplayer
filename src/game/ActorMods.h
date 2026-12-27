#pragma once

#include "Protocol.h"
#include "SessionBuilds.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

// The mods on an NPC's own reference, given to its copy in a friend's game (src/game/NpcSync.cpp). A robot's parts from
// the robot workbench (Automatron: Ada's arms, legs, head, torso, armor and paint) are mods attached to the robot itself,
// not items it wears, so the gear report (items only) never carried them: a friend saw the robot as it was before the
// workbench. The game that runs the NPC now reports them (NpcEquipment::actorMods), the server keeps the session's build
// (the first runner's, common/SessionBuilds.h), and a game that mirrors it attaches the mods its copy lacks and takes off
// those the session's build lacks. The copy keeps that build in this game's saves, as it keeps the session's roll.
//
// All of a build's changes are made in one go. The engine's attach (+249260, ID 2189033) and the Papyrus RemoveMod
// (+115C520, ID 2253522) change the list there and then and only flag an actor's 3D to be rebuilt (Actor::Set3DUpdateFlag,
// +C78860, ID 2229941, a bit set in its process), and the flags are taken together by its next update
// (AIProcess::Update3dModel, +D02600, ID 2231882). So any number of them made in one frame is one rebuild, as the robot
// workbench makes it (+99E100, ID 2219633, then +99E860, ID 2219635). Made one a second, as they were up to 0.40.3, each
// was a rebuild of its own, and a friend saw Ada blink and freeze for seconds.
//
// A part shot off is not a change of the build. For a race whose limbs break in pieces (bit 12 of its second flags, the
// robots) the engine keeps the mod in the list and marks it disabled as the limb breaks, and clears the mark as the limb
// is healed, an essential robot's as it gets up (+249BA0, ID 2189037, from the actor value change +CCB130, ID 2231019). It
// hides and shows the part in the 3D there is, with no rebuild. Kept free of the game so the rules can be tested.
namespace ActorMods
{
	using Mod = Protocol::ItemMod;
	using Clock = std::chrono::steady_clock;

	// The mods on an NPC as its game has them.
	struct Build
	{
		std::vector<Mod> on;
		std::vector<Mod> off;  // still in its list and marked disabled: parts shot off

		// What it was built with, shot off or not.
		[[nodiscard]] std::vector<Mod> Whole() const
		{
			auto all = on;
			all.insert(all.end(), off.begin(), off.end());
			return all;
		}
	};

	// What changes the copy: the mods to attach (the session's build has them, the copy lacks them) and to take off (the
	// other way), each a mod at its attach index, in the order the lists name them. The same mod at two attach indexes is
	// two parts (a paint on the torso and on the head).
	struct Plan
	{
		std::vector<Mod> attach;
		std::vector<Mod> remove;

		[[nodiscard]] bool Empty() const { return attach.empty() && remove.empty(); }
	};

	inline bool Has(std::span<const Mod> a_mods, const Mod& a_mod)
	{
		return std::ranges::any_of(a_mods, [&](const Mod& a_has) { return a_has.mod == a_mod.mod && a_has.index == a_mod.index; });
	}

	// A part shot off our copy is neither attached nor taken off. Its limb is broken here, and the engine hides a broken
	// limb's parts again each time 3D is set (+50D5D0, ID 2201056, through +24A070, ID 2189038), so attaching it anew would
	// rebuild the copy and show nothing. The engine shows it again as the limb is healed.
	inline Plan Diff(const Build& a_have, std::span<const Mod> a_want)
	{
		Plan plan;
		for (const auto& mod : a_want) {
			if (!Has(a_have.on, mod) && !Has(a_have.off, mod) && !Has(plan.attach, mod)) {
				plan.attach.push_back(mod);
			}
		}
		for (const auto& mod : a_have.on) {
			if (!Has(a_want, mod) && !Has(plan.remove, mod)) {
				plan.remove.push_back(mod);
			}
		}
		return plan;
	}

	// What one look at a copy came to (Work::Give).
	enum class Gave : std::uint8_t
	{
		kNothing,   // not looked at: done, given up on, or resting
		kMatched,   // it was the build already, nothing changed
		kGiven,     // changed, and the build now
		kNoScript,  // it has no Actor script object: left as it is
		kRefused,   // it may not be changed now: tried again at the next look
		kGaveUp,    // it isn't the build and won't be: left as it is until the build changes
	};

	// One NPC's work: the session's build, and how far our copy is from it.
	struct Work
	{
		using Clock = ActorMods::Clock;

		static constexpr std::chrono::seconds LOOK_AGAIN{ 5 };  // between looks for the script object of a noScript copy
		static constexpr int                  ATTACH_PASSES = 4;
		static constexpr int                  REFUSALS = 3;  // looks at which the copy may not be changed before our game gives up

		std::vector<Mod> want;
		int              calls = 0;       // attaches and removals the last change of the copy took
		int              refused = 0;     // looks at which it might not be changed
		bool             done = false;    // the copy matches
		bool             gaveUp = false;  // it doesn't, and won't
		bool             gearDue = false;  // it has new parts, and its owner's gear is still to be put on again (a part brings its weapon)
		// No Actor script object was bound to the copy at the last look (a brahmin's horns and heads are mods on it, and its
		// base has no script; or the VM hasn't bound a robot's yet, just after a load). Such a creature's variant is each
		// game's own, so the copy keeps the mods it has and the work stays open (not said if our game comes to run it).
		// Looked at again LOOK_AGAIN later, and at once when the copy is mirrored anew or the build changes.
		bool              noScript = false;
		Clock::time_point noScriptAt{};  // the look that found none

		// A new report: the same build (in any order) leaves the work as it stands (a report of the items alone repeats
		// it); another starts it again.
		bool Want(std::span<const Mod> a_want)
		{
			if (SessionBuilds::Same(want, a_want)) {
				return false;
			}
			Start(a_want);
			return true;
		}

		// The copy is looked at afresh (it was mirrored again: loaded anew, or from a save of before). One given up on stays
		// given up on until the build changes: a copy at a cell's edge is mirrored again every few seconds, and each try at a
		// part the engine never takes rebuilds its 3D.
		void Again()
		{
			noScript = false;
			done = false;
		}

		// Our player made a_build while our game ran the NPC (the robot workbench: Say said it changed). It is what our copy
		// has, and the session's once the server takes it: nothing to do, so no later mirror of it undoes it.
		void Mine(std::span<const Mod> a_build)
		{
			Start(a_build);
			done = true;
		}

		// Not finished: the copy may not be the session's build. Our game doesn't say the mods of an NPC it runs with work
		// open (Say).
		[[nodiscard]] bool Open() const { return !done; }

		// The copy looked at without changing it (our game runs it now): the work is done if it already is the build, given up
		// on or not. Whether it is.
		bool Check(const Build& a_have)
		{
			if (!done && Diff(a_have, want).Empty()) {
				done = true;
				gaveUp = false;
			}
			return done;
		}

		// No script object at the last look, and it isn't time to look again: the copy isn't even read.
		[[nodiscard]] bool Resting(Clock::time_point a_now) const { return noScript && a_now - noScriptAt < LOOK_AGAIN; }

		// The copy as it is now, made the session's build in one go. a_copy is the game's side:
		//   bool Scripted()              an Actor script object is bound to it. Asked only when something is to change.
		//   bool MayChange()             ours to change at all (OwnGear). Asked once.
		//   void Attach(const Mod&), void Remove(const Mod&)
		//   std::optional<Build> Read()  as it is after those
		// The attaches come first. A part attached where another sits takes its place, so what is left to take off is little,
		// and nothing is taken off while a part is missing: a copy is never left short of an arm for a part it couldn't be
		// given. An attach also drops every mod whose place its part no longer has (+248BA0, ID 2189028), and one whose place
		// a later one brings doesn't take, so the attaches go round again until nothing is missing or nothing more takes.
		template <class Copy>
		Gave Give(const Build& a_have, Clock::time_point a_now, Copy&& a_copy)
		{
			if (done || gaveUp || Resting(a_now)) {
				return Gave::kNothing;
			}
			auto plan = Diff(a_have, want);
			if (plan.Empty()) {
				done = true;
				noScript = false;
				return Gave::kMatched;
			}
			if (!a_copy.Scripted()) {
				noScript = true;
				noScriptAt = a_now;
				return Gave::kNoScript;
			}
			noScript = false;
			if (!a_copy.MayChange()) {
				gaveUp = ++refused >= REFUSALS;
				return gaveUp ? Gave::kGaveUp : Gave::kRefused;
			}
			refused = 0;
			calls = 0;
			bool       known = true;
			const auto look = [&] {
				const auto now = a_copy.Read();
				known = now.has_value();
				if (known) {
					plan = Diff(*now, want);
				}
			};
			for (int pass = 0; pass < ATTACH_PASSES && known && !plan.attach.empty(); ++pass) {
				const auto asked = plan.attach;
				for (const auto& mod : asked) {
					++calls;
					a_copy.Attach(mod);
				}
				look();
				if (plan.attach == asked) {
					break;  // none of them took
				}
			}
			if (known && plan.attach.empty() && !plan.remove.empty()) {
				const auto asked = plan.remove;
				for (const auto& mod : asked) {
					++calls;
					a_copy.Remove(mod);
				}
				look();
			}
			done = known && plan.Empty();
			gearDue = done;
			gaveUp = !done;
			return done ? Gave::kGiven : Gave::kGaveUp;
		}

	private:
		void Start(std::span<const Mod> a_want)
		{
			want.assign(a_want.begin(), a_want.end());
			calls = 0;
			refused = 0;
			done = false;
			gaveUp = false;
			gearDue = false;
			noScript = false;
		}
	};

	// Whether the copy may be changed now: mirrored here (registered, its 3D loaded), up and alive (a_dead: the engine's
	// IsDead, true for one lying down too), the game not paused, and calm: a part attached mid-fight rebuilds its 3D.
	inline bool Ready(bool a_mirrored, bool a_loaded, bool a_dead, bool a_fighting, bool a_paused)
	{
		return a_mirrored && a_loaded && !a_dead && !a_fighting && !a_paused;
	}

	// Parts shot off an NPC our game runs, or back on it, are said once they have stayed so this long with it up and out of
	// combat. Up to 0.40.3 each was said as it came: Ada, whom a fight knocks down every few seconds, was reported 14 times
	// in 2 minutes, each time stripped or made whole again in the friend's game.
	inline constexpr std::chrono::seconds PARTS_SETTLE{ 10 };

	// What our game says of the mods on an NPC it runs (NpcEquipment::modsRead and modsChanged).
	struct Said
	{
		bool read = false;     // the mods are said: Run::said is the list
		bool changed = false;  // they changed while we ran it: the session's build is ours now
	};

	// One run of an NPC by our game.
	struct Run
	{
		std::optional<std::vector<Mod>>  said;     // the build read first in this run (said or not), or the last one said as changed
		std::vector<Mod>                 whole;    // what it was built with then, shot off or not
		std::vector<Mod>                 waiting;  // another list read since, that isn't said yet
		std::optional<Clock::time_point> since;    // ... and from when it has been so

		// It is down, or not here to be read: what waits starts its time again.
		void Unsettle() { since.reset(); }

		// a_open: our own work to give the NPC the session's build hadn't finished when we took it over: its parts are our
		// world's, not a build anyone made, so it isn't said and the session's stands. a_fighting: in combat, or down.
		//
		// The first read of a run is kept, open work or not. One in a fight counts the parts shot off as on it (they are likely
		// to be back). A later one that differs is a change. One in what the NPC is built with is our player's at the robot
		// workbench: said as changed at once, open work or not, so it replaces the session's, and the caller makes it the
		// work's (Work::Mine) so no later mirror undoes it in our own world. In a fight it waits for the end of it (no
		// workbench opens then, and no copy is changed before). One in the parts shot off waits PARTS_SETTLE, and isn't a
		// build of anyone's while our work is open. Until it is said, the list said before is said again.
		//
		// A read with no mods says none and keeps none: a robot always has parts, so it is a read made before its instance was
		// there (Equipment::ReadActorMods), not a build.
		Said Say(const Build& a_now, bool a_open, bool a_fighting, Clock::time_point a_at)
		{
			if (a_now.on.empty()) {
				return {};
			}
			const auto built = a_now.Whole();
			if (!said) {
				Keep(a_fighting ? built : a_now.on, built);
			} else if (SessionBuilds::Same(*said, a_now.on)) {
				Keep(*said, built);
			} else if (!SessionBuilds::Same(whole, built)) {
				if (!a_fighting) {
					Keep(a_now.on, built);
					return { true, true };
				}
				Unsettle();
			} else if (a_fighting || !since || !SessionBuilds::Same(waiting, a_now.on)) {
				waiting = a_now.on;
				since = a_at;
			} else if (a_at - *since >= PARTS_SETTLE) {
				Keep(a_now.on, built);
				if (!a_open) {
					return { true, true };
				}
			}
			return { !a_open, false };
		}

	private:
		void Keep(std::vector<Mod> a_said, std::vector<Mod> a_whole)
		{
			said = std::move(a_said);
			whole = std::move(a_whole);
			waiting.clear();
			since.reset();
		}
	};
}
