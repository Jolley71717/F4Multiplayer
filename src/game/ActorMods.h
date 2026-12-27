#pragma once

#include "Protocol.h"
#include "SessionBuilds.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <unordered_map>
#include <unordered_set>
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
// hides and shows the part in the 3D there is, with no rebuild. So a disabled mod counts as any other, in what our game
// says and in what it compares its copy with, and the mark is never said. Up to 0.40.3 they were left out: Ada, whom a
// fight knocks down every few seconds, was reported 14 times in 2 minutes, each time stripped or made whole again in the
// friend's game. Said as a build, an arm that is off would be lost for good: the copies would really lose it, and so would
// the robot in the world that built it, mirrored there again once its limb had healed. A friend may see an arm that is
// off in the game that runs the robot, until it heals. Kept free of the game so the rules can be tested.
namespace ActorMods
{
	using Mod = Protocol::ItemMod;
	using Clock = std::chrono::steady_clock;

	// The mods on an NPC from the engine's list of them (BGSMod::ObjectIndexData), in its order, those marked disabled as the
	// others. None when one was made at runtime (no other game has it: the list would be another robot) or there are more
	// than the wire carries.
	template <class Entries>
	std::optional<std::vector<Mod>> Listed(const Entries& a_entries)
	{
		std::vector<Mod> mods;
		for (const auto& entry : a_entries) {
			if (entry.objectID == 0) {
				continue;
			}
			if ((entry.objectID >> 24) == 0xFF) {
				return std::nullopt;
			}
			mods.push_back({ entry.objectID, entry.index, entry.rank });
		}
		if (mods.size() > Protocol::MAX_ACTOR_MODS) {
			return std::nullopt;
		}
		return mods;
	}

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

	inline Plan Diff(std::span<const Mod> a_have, std::span<const Mod> a_want)
	{
		Plan plan;
		for (const auto& mod : a_want) {
			if (!Has(a_have, mod) && !Has(plan.attach, mod)) {
				plan.attach.push_back(mod);
			}
		}
		for (const auto& mod : a_have) {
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
		bool Check(std::span<const Mod> a_have)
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
		//   std::optional<std::vector<Mod>> Read()  as it is after those
		// The attaches come first. A part attached where another sits takes its place, so what is left to take off is little,
		// and nothing is taken off while a part is missing: a copy is never left short of an arm for a part it couldn't be
		// given. An attach also drops every mod whose place its part no longer has (+248BA0, ID 2189028), and one whose place
		// a later one brings doesn't take, so the attaches go round again until nothing is missing or nothing more takes.
		template <class Copy>
		Gave Give(std::span<const Mod> a_have, Clock::time_point a_now, Copy&& a_copy)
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

	// What our game says of the mods on an NPC it runs (NpcEquipment::modsRead and modsChanged).
	struct Said
	{
		bool read = false;     // the mods are said
		bool changed = false;  // they changed while we ran it: the session's build is ours now
	};

	// a_open: our own work to give the NPC the session's build hadn't finished when we took it over: its parts are our
	// world's, not a build anyone made, so it isn't said and the session's stands. a_first: the build read first in this run
	// of it (none yet: this one is kept, open work or not), or the last one said as changed. A later one that differs is a
	// change our player made (the robot workbench), open work or not: said as changed once, so it replaces the session's,
	// and the caller makes it the work's (Work::Mine) so no later mirror undoes it in our own world. It becomes a_first in
	// turn: changed means changed since the last said. A fight makes no difference: it changes no robot's list, and a game
	// that mirrors the NPC waits out the fight itself (Ready). A read with no mods says none and keeps none: a robot always
	// has parts, so it is a read made before its instance was there (Equipment::ReadActorMods), not a build.
	inline Said Say(bool a_open, std::optional<std::vector<Mod>>& a_first, std::span<const Mod> a_now)
	{
		if (a_now.empty()) {
			return {};
		}
		if (!a_first) {
			a_first.emplace(a_now.begin(), a_now.end());
		} else if (!SessionBuilds::Same(*a_first, a_now)) {
			a_first->assign(a_now.begin(), a_now.end());
			return { true, true };
		}
		return { !a_open, false };
	}

	// The robot workbench puts the part under the cursor on the robot itself, so every part a player only looks at reads as a
	// change of the build: 8 were said in 6 minutes of looking through Ada's, most of them a rebuild of her 3D in the friend's
	// game. While its menu is open our game says what it said before, and what the robot is once it has closed.
	inline constexpr auto BENCH_SETTLE = std::chrono::seconds{ 1 };  // after it closes: the last part looked at comes off again

	// Whether builds are held back now. a_open, a_openedAt, a_closedAt: the menu (OpenMenus::TimesOf). a_loadedAt: when the world
	// our player is in was loaded; a menu of the world before holds nothing, whether or not its closing was ever said.
	inline bool Browsing(bool a_open, Clock::time_point a_openedAt, Clock::time_point a_closedAt, Clock::time_point a_loadedAt, Clock::time_point a_now)
	{
		if (a_open) {
			return a_openedAt >= a_loadedAt;
		}
		return a_closedAt != Clock::time_point{} && a_closedAt >= a_loadedAt && a_now - a_closedAt < BENCH_SETTLE;
	}

	// The builds held back, each with the one said last. One still held as our game stops running the robot (it unloaded, another
	// game took it, the session dropped) is owed: our next run of it in that session and world begins from the build said last,
	// so what the player made meanwhile is said as their change and the session's older one never undoes it.
	class BenchHold
	{
	public:
		static constexpr std::size_t MAX_HELD = 64;

		// What our game says of a robot it runs, with a_now to be sent (a held one is made the build said last).
		Said Say(bool a_browsing, std::uint32_t a_refId, bool a_open, std::optional<std::vector<Mod>>& a_first, std::vector<Mod>& a_now)
		{
			if (!a_browsing) {
				looked.clear();
			}
			if (const auto it = held.find(a_refId); it != held.end() && !a_first) {
				a_first = it->second;
			}
			if (a_browsing && a_first && !a_now.empty() && !SessionBuilds::Same(*a_first, a_now) && (held.contains(a_refId) || held.size() < MAX_HELD)) {
				held.insert_or_assign(a_refId, *a_first);
				looked.insert(a_refId);
				a_now = *a_first;
			} else if (!a_now.empty()) {
				held.erase(a_refId);
			}
			return ActorMods::Say(a_open, a_first, a_now);
		}

		// Our game lets the robot go: the build to say first (a_now, as it is), or none. a_now empty: it can't be read, and the
		// build stays owed.
		[[nodiscard]] bool LastWord(std::uint32_t a_refId, std::span<const Mod> a_now)
		{
			const auto it = held.find(a_refId);
			if (it == held.end() || a_now.empty()) {
				return false;
			}
			const bool other = !SessionBuilds::Same(it->second, a_now);
			held.erase(it);
			return other;
		}

		[[nodiscard]] bool Holds(std::uint32_t a_refId) const { return held.contains(a_refId); }

		// Whether nothing at all is reported of a robot now, its gear neither: an arm brings its weapon, so a report of the gear
		// with the build said last would give the copy a weapon its parts don't have. For as long as the menu holds once a part
		// was looked at, for the cursor back on the robot's own part leaves the last one's weapon a moment. Only one reported
		// before (a_reported), and never what Say said is a change (a_said).
		[[nodiscard]] bool Quiet(std::uint32_t a_refId, bool a_reported, Said a_said) const
		{
			return a_reported && !a_said.changed && (held.contains(a_refId) || looked.contains(a_refId));
		}

		// Let into a session: what is owed is another one's unless it is the one from before.
		void Welcome(std::uint64_t a_session)
		{
			if (std::exchange(session, a_session) != a_session) {
				Loaded();
			}
		}
		// Another world: its robots are as it was saved.
		void Loaded()
		{
			held.clear();
			looked.clear();
		}

	private:
		std::unordered_map<std::uint32_t, std::vector<Mod>> held;
		std::unordered_set<std::uint32_t>                   looked;  // held at some time since the menu opened
		std::uint64_t                                       session = 0;
	};
}
