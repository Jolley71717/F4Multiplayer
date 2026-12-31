#pragma once

#include "BuiltWalk.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

// A friend's own pieces at a settlement the host owns, put away for the session (docs/DESIGN.md, "Whose settlement it is").
//
// A friend and the host who both own Sanctuary each have their own version of it. In a session everyone sees the host's: the
// host's pieces are our copies (SharedWorkshop), so our own, built before the session, would stand through them. For the
// session they are hidden, and with bPutAwayWalkThrough walk-through: the scene-graph node is culled and the collision of its bodies is switched off
// (off by default: a loose object resting on a piece falls when its support goes, and where it lands is saved).
// Never disabled, deleted, moved, unlinked from the workbench or given a keyword: neither a node's culled flag nor a body's
// collision switch is part of a saved reference, so a save made meanwhile (or a crash) holds every piece as before, and
// nothing has to be undone in a save hook. Leaving the session (or the host losing the settlement) shows them again.
//
// Only a piece the host's version covers is put away: a copy of a host piece of the same base (object) at the same workbench,
// within COVER_TOLERANCE of its spot. Where the host's settlement has nothing there, the friend's piece stays shown and solid,
// as before 0.22.0. The copies come from the shared workshop sync and may arrive after the first look: a piece becomes
// covered when a matching copy appears and is shown again when it goes (the round's End releases what no longer qualifies).
//
// A piece the friend builds during the session is not put away: at a settlement the host owns it is the host's game's (a
// copy), and if the host was away, it stays the friend's own and stands.
//
// This header is the bookkeeping: which pieces count, which the engine was told about (and for which 3D), and which are to be
// shown again. The engine's side (the 3D, the collision) is WorkshopSync.cpp's.
namespace PutAway
{
	// How many pieces are put away (or shown again) in one frame: a settlement is hundreds of pieces.
	inline constexpr std::size_t PER_FRAME = 48;

	// How near the host's copy has to stand (units, each axis): the spot of a shared past is the same one to the unit; a few
	// units tolerate the placement's rounding (the same radius an earlier session's copy is adopted within).
	inline constexpr float COVER_TOLERANCE = 4.0f;

	// What a piece or a copy is, for matching: its object, the workbench it belongs to, its spot.
	struct Spot
	{
		std::uint32_t base = 0;
		std::uint32_t bench = 0;
		float         x = 0;
		float         y = 0;
		float         z = 0;
	};

	// Whether a_copy (a host piece's copy in our game) stands for a_piece: same object, same workbench, at its spot.
	[[nodiscard]] constexpr bool Covers(const Spot& a_copy, const Spot& a_piece)
	{
		const auto close = [](float a, float b) { return (a > b ? a - b : b - a) <= COVER_TOLERANCE; };
		return a_copy.base != 0 && a_copy.base == a_piece.base && a_copy.bench != 0 && a_copy.bench == a_piece.bench && close(a_copy.x, a_piece.x) &&
		       close(a_copy.y, a_piece.y) && close(a_copy.z, a_piece.z);
	}

	// Whether any of the copies covers the piece.
	[[nodiscard]] inline bool Covered(const Spot& a_piece, const std::vector<Spot>& a_copies)
	{
		return std::ranges::any_of(a_copies, [&](const Spot& a_copy) { return Covers(a_copy, a_piece); });
	}

	// A reference found in a host-owned workbench's list.
	struct Piece
	{
		std::uint32_t ref = 0;
		std::uint32_t bench = 0;
		bool          buildable = false;  // its object is one workshop mode builds
		bool          copy = false;       // one of our copies of a friend's piece
		bool          off = false;        // switched off or deleted: stored, scrapped
		bool          madeNow = false;    // built or handed over in this session: stands (see above)
	};

	// Whether the friend's game puts pieces away at all: the local switch (bPutAwayOwnSettlements), a friend's game (not the
	// host's) in a session whose shared workshop is the rule and whose host is there. Anything else shows all.
	[[nodiscard]] constexpr bool Active(bool a_switch, bool a_handsOver)
	{
		return a_switch && a_handsOver;
	}

	// Whether the piece is one of ours to put away: built before the session by our player at a workbench of the host's (the
	// one BuiltWalk counts), and not one made in this session.
	[[nodiscard]] constexpr bool Eligible(const Piece& a_piece, bool a_hostsBench)
	{
		const BuiltWalk::Piece built{ .ref = a_piece.ref, .bench = a_piece.bench, .buildable = a_piece.buildable, .copy = a_piece.copy, .off = a_piece.off };
		return a_hostsBench && !a_piece.madeNow && BuiltWalk::Built(built);
	}

	// What a round of looking at the workbenches asked to do.
	struct Release
	{
		std::uint32_t ref = 0;
		std::uint32_t bench = 0;
		std::uintptr_t root = 0;  // the 3D the engine was told about (0: none)
	};

	class Away
	{
	public:
		// A round of the host's settlements (ascending), each of which is looked at (the loaded ones) or not.
		void Begin()
		{
			++round;
		}

		// A piece found this round, with the 3D it has now (an opaque value, 0 for none: a piece in a cell not loaded). True
		// when the engine is to be told: it is new, or its 3D is not the one told. The piece is then taken as told.
		bool Want(std::uint32_t a_ref, std::uint32_t a_bench, std::uintptr_t a_root)
		{
			auto& entry = kept[a_ref];
			entry.bench = a_bench;
			entry.seen = round;
			if (a_root == 0 || a_root == entry.root) {
				return false;
			}
			entry.root = a_root;
			return true;
		}

		// The round is over. a_looked: the workbenches whose list was read (loaded ones); a_hosted: the host's settlements
		// (ascending) as of now. A piece goes back to shown if its workbench is no longer the host's, or its workbench was
		// read and no longer lists it as one to put away (scrapped, stored, handed over).
		template <class Looked>
		std::vector<Release> End(const Looked& a_looked, const std::vector<std::uint32_t>& a_hosted)
		{
			std::vector<Release> out;
			for (auto it = kept.begin(); it != kept.end();) {
				const auto bench = it->second.bench;
				const bool hosted = std::ranges::binary_search(a_hosted, bench);
				const bool listed = it->second.seen == round;
				const bool looked = std::ranges::find(a_looked, bench) != a_looked.end();
				if (!hosted || (looked && !listed)) {
					out.push_back({ it->first, bench, it->second.root });
					it = kept.erase(it);
				} else {
					++it;
				}
			}
			std::ranges::sort(out, {}, &Release::ref);
			return out;
		}

		// Every piece (leaving the session, the switch turned off): all go back to shown.
		std::vector<Release> All()
		{
			std::vector<Release> out;
			for (const auto& [ref, entry] : kept) {
				out.push_back({ ref, entry.bench, entry.root });
			}
			std::ranges::sort(out, {}, &Release::ref);
			kept.clear();
			counted.clear();
			return out;
		}

		// Put away: not to be picked in workshop mode, not to stand for the host's piece at its spot (OursAt).
		[[nodiscard]] bool Has(std::uint32_t a_ref) const { return kept.contains(a_ref); }
		[[nodiscard]] std::size_t Size() const { return kept.size(); }

		[[nodiscard]] std::size_t At(std::uint32_t a_bench) const
		{
			return static_cast<std::size_t>(std::ranges::count_if(kept, [&](const auto& a_entry) { return a_entry.second.bench == a_bench && a_entry.second.root != 0; }));
		}

		// The workbenches whose put-away count differs from the last time this was asked, with the count (for one log line each).
		std::vector<std::pair<std::uint32_t, std::size_t>> Changed()
		{
			std::vector<std::pair<std::uint32_t, std::size_t>> out;
			std::unordered_map<std::uint32_t, std::size_t>     now;
			for (const auto& [ref, entry] : kept) {
				if (entry.root != 0) {
					++now[entry.bench];
				}
			}
			for (const auto& [bench, count] : now) {
				if (!counted.contains(bench) || counted[bench] != count) {
					out.emplace_back(bench, count);
				}
			}
			for (const auto& [bench, count] : counted) {
				if (!now.contains(bench)) {
					out.emplace_back(bench, 0);
				}
			}
			counted = std::move(now);
			std::ranges::sort(out);
			return out;
		}

	private:
		struct Entry
		{
			std::uint32_t bench = 0;
			std::uintptr_t root = 0;  // the 3D the engine was told about last
			std::uint64_t seen = 0;
		};

		std::unordered_map<std::uint32_t, Entry>       kept;
		std::unordered_map<std::uint32_t, std::size_t> counted;
		std::uint64_t                                  round = 0;
	};

	// ---- Our own settlers made at run time, at the host's settlements ------------------------------------------------
	//
	// A settler a game makes at run time (a beacon's recruit: WorkshopParentScript.CreateActor places a WorkshopNPC at the
	// settlement's spawn marker and AddActorToWorkshop links it to the workbench; a quest's: the Castle siege's 10 makes its
	// Defenders and makes them the Castle's settlers, MinRecruit09's refugees at its 400) exists in that game alone. At a
	// settlement the host owns the host's world is the session's: the host's game makes the recruits there, and shares each as
	// a settler spawn (SettlerSpawns.h), a copy in every friend's game that its workshop mode commands by request. A friend's
	// game makes its own as well (its own save's beacon there, its own run of a quest stage that recruits), and those stood
	// beside the host's copies: two sets of the Castle's Defenders, a recruit of the friend's own world in a settlement the
	// host's figures count without it.
	//
	// So in a friend's game, while the pieces are put away (Active), each settler our game made at run time that is linked to
	// one of the host's settlements is put away too, for the session: disabled (an actor's 3D culled would still think, talk
	// and be shot). Its own world gets it back: shown again (enabled) when the session ends, the host's game goes, the
	// settlement stops being the host's or the switch is turned off. Nothing is deleted, moved or unlinked.
	//
	// **No save may ever hold one we disabled.** A save writes a reference's form flags, the disabled flag among them. A
	// reference the engine keeps in memory is reached before every save: its flag is cleared for the save and set again once
	// it is written (BeforeSave, AfterSave, as SaveGuard does with the temporary flag). A temporary reference is not kept: when
	// its cell unloads, its state goes into the cell's saved changes, out of reach, and our handle to it dies. So only a
	// settler that cannot be unloaded while we hold it is ever put away: one with the persistent flag (a persistent reference
	// stays in memory wherever it is), in an attached cell (SettlerFacts). And it is let go (shown again) the moment either
	// stops: checked every frame (Keep), and at its cell's pre-detach event, before the cell can go, its flag is cleared at
	// once (Detaching) and it is let go at the next frame. So while it is disabled by us it is persistent, in an attached cell,
	// and reachable before a save; two guards would have to fail together for a save to hold it disabled.
	//
	// **We hold it ourselves meanwhile** (Holds). The game makes a reference persistent while something of its own holds it (an
	// alias, a scene) and lets go again whenever it likes: a built turret's flag came and went, and the turret was put away and
	// shown again every half second. So before our disable the engine is asked to keep it (BGSDynamicPersistenceManager::
	// PromoteReference, its own base object as the owner), and asked to let go (DemoteReference, the same owner) once it stands
	// again. One the engine won't keep is left standing, and not asked for again in the session. So a turret need not be
	// persistent beforehand. A settler, a robot must be, and is then held the same way.
	//
	// A save in the session may hold our promotion with the reference (its disabled flag is cleared as ever). The worst of it is
	// one reference kept in memory; nothing is lost, and the next session's let-go takes it off (a second promotion by the same
	// owner adds nothing).
	//
	// A temporary settler
	// (a beacon's recruit may be one: CreateActor places it without forcing it persistent) is left standing, as before:
	// logged, for the rig to see how many.
	//
	// **Only our own disable is undone.** The engine's Actor::Disable queues the disable (the flag is set a moment later), and
	// a game script may disable a settler we hold for its own reasons. Each entry says whether the disable is still ours: a
	// Disable call on it by anyone but us (Actor's vtable slot, hooked, and the script's and console's entry points, watched
	// ahead of their already-disabled check: GameDisabled) makes it the game's, and it is then never
	// enabled by us, nor cleared for a save. A script that enables it again (seen as the flag off after it was on) hands it
	// back: we put it away again, ours once more.
	//
	// **A disable that lands after we let go is undone too.** One let go while our queued disable has not landed yet stays in
	// the book (releasing: still covered by BeforeSave and Detaching) and is enabled once the flag comes on (Landed, checked
	// before every frame). One whose disable never lands stays in the book until the next load: whenever it lands, it is
	// still ours to clear for a save and to enable.
	//
	// **A disable of the game's queued just before ours is never claimed.** Actor's Disable only queues the disable, so the
	// flag may still be off for a moment after the game's call. The hook notes every Disable of the game's on our runtime
	// actors, held or not (WorkshopSync keeps the time of each); a look passes it to Judge (a_gameDisabling), which then
	// neither puts that settler away nor puts it away again until the flag has come on (the game's) or the note has aged out.
	//
	// Which one counts is the same test the host's game shares one by (SettlerSpawns::BenchToName), read on our own: linked as
	// a workshop's own to the workbench, alive, commandable, not our player's companion. A plugin's settler is the
	// same in every game (NpcSync runs it); our copies of a friend's spawns and pieces are theirs.
	//
	// **A robot of our own there** (Automatron's workbench) goes the same way, with two of its kind left standing: one that is
	// or ever was our player's companion (theirs to fetch whenever they like, MadeCompanions.h shares it), and one made in this
	// session (RobotsBefore), as a piece built in it stands. An armor rack is an actor too, and never one of these.
	//
	// **A turret of our own there** is a piece, so it goes as the pieces do: only one from before the session, where the host's
	// copy of the same turret stands at its spot (Covered). It is disabled as a settler is, since one only hidden would still
	// shoot and be shot. One wired or on a power grid stays: what a disable leaves of its wires is not known. A turret at the
	// host's spot keeps the host's copy from being made there, unless it is one to go (Yields).
	//
	// **What a disable would take with it.** The engine's Disable (+515FC0, ID 2201151; read in 1.11.240, not run) deletes
	// every item on the reference's dropped-item list (extra 0x39), so a settler who dropped their weapon would lose it from
	// our own world for good, and it switches the reference's enable-state children (extra 0x37) with it. One with either is
	// never put away (Harmless).
	// Whether a name the engine's string pool gave back is a_want, in any case (the pool keeps the first spelling it saw).
	[[nodiscard]] inline bool SameNameAnyCase(std::string_view a_name, std::string_view a_want)
	{
		return a_name.size() == a_want.size() && std::ranges::equal(a_name, a_want, [](char a_left, char a_right) {
			const auto lower = [](char a_c) { return a_c >= 'A' && a_c <= 'Z' ? static_cast<char>(a_c - 'A' + 'a') : a_c; };
			return lower(a_left) == lower(a_right);
		});
	}

	// The references a link chain names after a_start (DisableLinkChain's: a_next(ref) is ref's link by the keyword), in order,
	// each once: stops at the chain's end, at a reference noted already or after a_most. As the engine's worker (+11548A0),
	// which never notes the start: a loop back to it disables the start too, so it is noted then.
	template <class Ref, class Next>
	[[nodiscard]] std::vector<Ref> LinkChainAfter(Ref a_start, Next a_next, std::size_t a_most)
	{
		std::vector<Ref> out;
		if (!a_start) {
			return out;
		}
		for (auto next = a_next(a_start); next && out.size() < a_most && std::ranges::find(out, next) == out.end(); next = a_next(next)) {
			out.push_back(next);
		}
		return out;
	}

	struct SettlerFacts
	{
		bool          runtime = false;      // made at run time (0xFF......): a plugin's settler is every game's (NpcSync)
		bool          theirs = false;       // our copy of a friend's spawn (the host's settler among them) or piece, or a stand-in
		std::uint32_t bench = 0;            // the workbench it is linked to as a workshop's own (WorkshopItemKeyword), 0: none
		bool          hostOwns = false;     // ...which is one of the host's settlements (the host's game said so)
		bool          alive = false;
		bool          companion = false;    // our player's companion: the companion handling's, never put away
		bool          commandable = false;  // our workshop mode would offer Command on it (no turret, brahmin or other animal)
		bool          animal = false;       // one of the settlement's animals (SettlerSpawns::Animal): goes as a settler does
		bool          rack = false;         // an armor rack: a piece that is an actor, never one of these
		bool          robot = false;        // a robot (its live race's keyword)...
		bool          wasCompanion = false; // ...that has been our player's companion
		bool          turret = false;       // a turret...
		bool          covered = false;      // ...at whose spot the host's copy of the same one stands
		bool          powered = false;      // ...that has to do with power: wires, a grid, or a need of it
		bool          madeNow = false;      // a robot (RobotsBefore) or a turret made in this session
		bool          persistent = false;   // the reference's persistent flag: kept in memory wherever it is
		bool          stands = false;       // the engine didn't keep it for us in this session (Settlers::Stands): left standing
		bool          attached = false;     // its cell is attached now
		bool          dropped = false;      // it has a dropped-item list: a disable would delete those items
		bool          switches = false;     // other references are switched on and off with it
	};

	// Whether it is of a kind that goes: a turret by the pieces' rule, a robot from before the session that never was our
	// companion, a settler, an animal of the settlement's.
	[[nodiscard]] constexpr bool KindGoes(const SettlerFacts& a_facts)
	{
		if (a_facts.rack) {
			return false;
		}
		if (a_facts.turret) {
			return a_facts.covered && !a_facts.powered && !a_facts.madeNow;
		}
		return (a_facts.commandable || a_facts.animal) && !(a_facts.robot && (a_facts.wasCompanion || a_facts.madeNow));
	}

	// Whether the actor is one of our own settlers, robots or turrets at one of the host's settlements, whatever its
	// reference's kind.
	[[nodiscard]] constexpr bool SettlerOfHost(const SettlerFacts& a_facts)
	{
		return a_facts.runtime && !a_facts.theirs && a_facts.bench != 0 && a_facts.hostOwns && a_facts.alive && !a_facts.companion && KindGoes(a_facts);
	}

	// Whether disabling it changes nothing else in our world.
	[[nodiscard]] constexpr bool Harmless(const SettlerFacts& a_facts)
	{
		return !a_facts.dropped && !a_facts.switches;
	}

	// Whether the engine keeps it in memory, or may be asked to (Holds): a turret is persistent only now and then.
	[[nodiscard]] constexpr bool Keepable(const SettlerFacts& a_facts)
	{
		return (a_facts.persistent || a_facts.turret) && !a_facts.stands;
	}

	// Whether it may be put away now: one of them (SettlerOfHost), a reference that can't be unloaded while we hold it, and
	// one whose disable takes nothing else with it.
	[[nodiscard]] constexpr bool SettlerEligible(const SettlerFacts& a_facts)
	{
		return SettlerOfHost(a_facts) && Keepable(a_facts) && a_facts.attached && Harmless(a_facts);
	}

	// Whether it is only waiting to be put away: from when it is one of them until it is disabled, whatever it does meanwhile.
	// The session never hears of it (Spawns::Share). Shared while it fought, the host's game had a second garrison beside its
	// own (the Castle's siege, 2026-12-21), and its copy's death in another game could have killed it in our world, where its
	// record's protection lets only our player do that. One shared before it was linked to the workbench is let go. A temporary
	// reference is never put away, nor is one that switches others, so either is shared as any NPC our game made. One that
	// dropped something is still kept from the session: it drops its weapon in the very fight that would share it.
	[[nodiscard]] constexpr bool SettlerAwaits(const SettlerFacts& a_facts)
	{
		return SettlerOfHost(a_facts) && Keepable(a_facts) && !a_facts.switches;
	}

	// Whether a turret of ours gives its spot to the host's copy: it would go once the copy stands there. Any other keeps the
	// copy from being made, and stands for it.
	[[nodiscard]] constexpr bool Yields(SettlerFacts a_facts)
	{
		a_facts.covered = true;
		return a_facts.turret && SettlerOfHost(a_facts) && Keepable(a_facts) && Harmless(a_facts);
	}

	// Which of our robots at the host's settlements were there before the session. The robot workbench sends no event of a
	// robot it makes, and workshop mode's hand-over leaves robots alone, so what tells is the workbench's own list: a robot
	// listed at our first look at it in the session was there before; one listed later was made in it (or sent there), and
	// stands. The list names a persistent reference wherever it is, and no other kind is put away. By id and handle: an id
	// the game gave to another robot since is not the first one's. Any doubt leaves the robot standing.
	class RobotsBefore
	{
	public:
		struct Seen
		{
			std::uint32_t ref = 0;
			std::uint32_t handle = 0;
		};

		// A look at a_bench: every robot of ours linked to it.
		void Look(std::uint32_t a_bench, const std::vector<Seen>& a_robots)
		{
			const auto [it, first] = before.try_emplace(a_bench);
			for (const auto& robot : a_robots) {
				if (first) {
					it->second.insert_or_assign(robot.ref, robot.handle);
				} else if (const auto was = it->second.find(robot.ref); was == it->second.end() || was->second != robot.handle) {
					made.insert(robot.ref);
				}
			}
		}

		[[nodiscard]] bool Has(std::uint32_t a_bench, std::uint32_t a_ref, std::uint32_t a_handle) const
		{
			const auto it = before.find(a_bench);
			if (it == before.end() || made.contains(a_ref)) {
				return false;
			}
			const auto was = it->second.find(a_ref);
			return was != it->second.end() && was->second == a_handle;
		}

		// A load in the session: every handle is another. What was made in the session is still that in the save loaded.
		void Loaded() { before.clear(); }

		// The session was left for good.
		void Left()
		{
			before.clear();
			made.clear();
		}

	private:
		std::unordered_map<std::uint32_t, std::unordered_map<std::uint32_t, std::uint32_t>> before;  // by workbench: id, handle
		std::unordered_set<std::uint32_t>                                                   made;
	};

	// The settlers seen waiting, for the log: each is said once, and once more when one said as calm gets into a fight. The rig
	// tells by it whether a run had a fight in it at all (repro/castle-siege.sh garrison).
	class Awaiting
	{
	public:
		enum class Say : std::uint8_t
		{
			kNothing,
			kFirst,  // not seen waiting before
			kFight,  // said before as calm, in a fight now
		};

		Say Note(std::uint32_t a_id, bool a_fighting)
		{
			const auto [it, first] = said.try_emplace(a_id, a_fighting);
			if (first) {
				return Say::kFirst;
			}
			if (a_fighting && !it->second) {
				it->second = true;
				return Say::kFight;
			}
			return Say::kNothing;
		}

		[[nodiscard]] std::size_t Size() const { return said.size(); }
		void                      Clear() { said.clear(); }

	private:
		std::unordered_map<std::uint32_t, bool> said;  // whether it was said to be in a fight
	};

	// Closer than this to our player it counts as seen, wherever the camera looks (units; about 14 m).
	inline constexpr float SEEN_NEAR = 1000.0f;
	// How far past the screen's edge a settler still counts as on it, a part of the screen: a body is wider than its spot.
	inline constexpr float SCREEN_MARGIN = 0.15f;

	// Whether our player may see it, walls left out. The spot is the engine's projection (HUDMenuUtils::WorldPtToScreenPt3): x
	// and y 0 to 1 across the screen, z 0 to 1 in front of the camera.
	[[nodiscard]] constexpr bool SettlerSeen(float a_distance, float a_x, float a_y, float a_z)
	{
		const auto on = [](float a_at) { return a_at >= -SCREEN_MARGIN && a_at <= 1.0f + SCREEN_MARGIN; };
		return a_distance <= SEEN_NEAR || (a_z >= 0.0f && a_z <= 1.0f && on(a_x) && on(a_y));
	}

	// Whether it must wait: our player talks to it or commands it, or it is in a fight they may see. Out of their sight a fight
	// is no reason to wait: nobody watches it go, and against the host's NPCs, which our game only mirrors, it might never end.
	[[nodiscard]] constexpr bool SettlerBusy(bool a_spokenTo, bool a_inCombat, bool a_seen)
	{
		return a_spokenTo || (a_inCombat && a_seen);
	}

	// What the frame's guard does with one we hold.
	enum class SettlerKeep : std::uint8_t
	{
		kKeep,     // persistent and attached: held
		kRelease,  // no longer persistent, or its cell not attached (or about to detach): let go now, before it can be unloaded
		kForget,   // gone (deleted, or no such reference any more): nothing to show
	};

	[[nodiscard]] constexpr SettlerKeep Keep(bool a_exists, bool a_deleted, bool a_persistent, bool a_attached)
	{
		if (!a_exists || a_deleted) {
			return SettlerKeep::kForget;
		}
		return a_persistent && a_attached ? SettlerKeep::kKeep : SettlerKeep::kRelease;
	}

	// Our own hold on each one put away, so its persistent flag can't go while our disable is on it. Main thread only.
	// a_engine: Hold(ref), LetGo(ref), Persistent(ref), Disabled(ref), Gone(ref) (deleted, or no such reference any more).
	class Holds
	{
	public:
		// Before our disable. False: the engine doesn't keep it, nothing of ours is left on it, and it is to stand.
		template <class Engine>
		bool Take(std::uint32_t a_ref, Engine& a_engine)
		{
			a_engine.Hold(a_ref);  // (one held already, by us or by a save's hold of ours: adds nothing)
			if (a_engine.Persistent(a_ref)) {
				held[a_ref] = false;
				return true;
			}
			a_engine.LetGo(a_ref);  // whatever it did take
			held.erase(a_ref);
			return false;
		}

		// It was let go of (shown again, or left as the game's own disable, a_games). Our hold goes once it is enabled: at once,
		// or at a later Check while the engine's Enable has not landed. True when the hold went now.
		template <class Engine>
		bool Release(std::uint32_t a_ref, bool a_games, Engine& a_engine)
		{
			const auto it = held.find(a_ref);
			if (it == held.end()) {
				return false;
			}
			if (a_engine.Gone(a_ref)) {
				held.erase(it);  // nothing to let go of
				return false;
			}
			if (!a_games && a_engine.Disabled(a_ref)) {
				it->second = true;
				return false;
			}
			held.erase(it);
			a_engine.LetGo(a_ref);
			return true;
		}

		// Every frame while any waits for its Enable to land (Waiting). a_games(ref): the game has disabled it since.
		template <class Engine, class Games>
		void Check(Engine& a_engine, Games a_games)
		{
			std::vector<std::uint32_t> waiting;
			for (const auto& [ref, leaving] : held) {
				if (leaving) {
					waiting.push_back(ref);
				}
			}
			for (const auto ref : waiting) {
				Release(ref, a_games(ref), a_engine);
			}
		}

		[[nodiscard]] std::size_t Waiting() const
		{
			return static_cast<std::size_t>(std::ranges::count_if(held, [](const auto& a_one) { return a_one.second; }));
		}
		[[nodiscard]] bool        Has(std::uint32_t a_ref) const { return held.contains(a_ref); }
		[[nodiscard]] std::size_t Size() const { return held.size(); }
		void                      Forget() { held.clear(); }  // their world is gone

	private:
		std::unordered_map<std::uint32_t, bool> held;  // whether it only waits to be enabled
	};

	// What a look does with an eligible settler.
	enum class SettlerDo : std::uint8_t
	{
		kNone,     // put away already (or ours on its way), or switched off by its own game (never ours to switch on)
		kPutAway,  // disable it now: it is ours to show again
		kAgain,    // a script of its own enabled it after us (or our disable never landed): disabled again, ours
		kWait,     // busy (our player talks to it or commands it, or it fights): not now, at a later look
	};

	struct SettlerRelease
	{
		std::uint32_t ref = 0;
		std::uint32_t bench = 0;
		bool          enable = false;       // the disable is ours: switch it on. False: the game's own disable since, left as it is
		bool          flagCleared = false;  // we cleared its flag by hand (a save being written, its cell detaching): set it back
		                                    // first, so the engine's Enable sees it disabled and undoes the rest of the disable
	};

	class Settlers
	{
	public:
		// At most this many at once (a large settlement has twenty-odd, and the host owns a few dozen settlements at most).
		static constexpr std::size_t MAX = 512;
		// Looks (half a second each) our queued disable may take to land before it is asked again.
		static constexpr std::uint32_t PENDING_LOOKS = 6;

		void Begin()
		{
			++round;
		}

		// An eligible settler found this round (SettlerEligible), at a_bench. a_disabled: its disabled flag now; a_busy: our
		// player talks to it or commands it, or it is in a fight they may see (SettlerBusy); a_gameDisabling: the game called
		// Disable on it lately and the flag has not come on yet (its disable is queued: the game's, never ours to claim).
		SettlerDo Judge(std::uint32_t a_ref, std::uint32_t a_bench, bool a_disabled, bool a_busy, bool a_gameDisabling = false)
		{
			if (const auto it = kept.find(a_ref); it != kept.end()) {
				auto& entry = it->second;
				if (entry.releasing) {
					return SettlerDo::kNone;  // let go while our disable was queued: enabled once it lands (Landed)
				}
				entry.bench = a_bench;
				entry.seen = round;
				if (std::ranges::find(detached, a_ref) != detached.end()) {
					return SettlerDo::kNone;  // its cell is detaching: the guard lets it go
				}
				if (a_disabled) {
					entry.off = true;
					entry.pendingLooks = 0;
					return SettlerDo::kNone;
				}
				if (!entry.off && ++entry.pendingLooks < PENDING_LOOKS) {
					return SettlerDo::kNone;  // a disable is queued (ours, or the game's since): it lands in a moment
				}
				if (a_gameDisabling) {
					return SettlerDo::kNone;  // the game's own disable is queued: never put away again as ours
				}
				// Enabled after it was off (a script of its own), or our disable never landed: put away again, ours.
				if (a_busy) {
					return SettlerDo::kWait;
				}
				entry.ours = true;
				entry.off = false;
				entry.pendingLooks = 0;
				return SettlerDo::kAgain;
			}
			if (stands.contains(a_ref)) {
				return SettlerDo::kNone;  // the engine didn't keep it for us
			}
			if (a_disabled || a_gameDisabling) {
				return SettlerDo::kNone;  // its own game switched it off (or is about to): it switches it on, not us
			}
			if (a_busy || kept.size() >= MAX) {
				return SettlerDo::kWait;
			}
			kept.emplace(a_ref, Entry{ .bench = a_bench, .seen = round });
			return SettlerDo::kPutAway;
		}

		// The engine didn't keep one for us as we were about to disable it (Holds::Take): it stands, for the session.
		void Refused(std::uint32_t a_ref)
		{
			kept.erase(a_ref);
			std::erase(detached, a_ref);
			LeaveStanding(a_ref);
		}

		// Never put away again in the session. True the first time.
		bool               LeaveStanding(std::uint32_t a_ref) { return stands.insert(a_ref).second; }
		[[nodiscard]] bool Stands(std::uint32_t a_ref) const { return stands.contains(a_ref); }

		// The session was left for good (a load in it keeps them standing).
		void Left() { stands.clear(); }

		// Someone other than us called the engine's Disable on one we hold (the hook): the disable is the game's from now on.
		// True when we held it.
		bool GameDisabled(std::uint32_t a_ref)
		{
			const auto it = kept.find(a_ref);
			if (it == kept.end()) {
				return false;
			}
			it->second.ours = false;
			return true;
		}

		// One let go now (the guard: Keep said so, or a round's End, or All), with what to do; none when we don't hold it, or
		// when our disable of it is still queued (not landed): it is then let go once it lands (Landed), so a disable landing
		// after we let go is never left behind.
		std::optional<SettlerRelease> Drop(std::uint32_t a_ref)
		{
			const auto it = kept.find(a_ref);
			if (it == kept.end()) {
				return std::nullopt;
			}
			std::erase(detached, a_ref);
			auto& entry = it->second;
			if (entry.releasing) {
				return std::nullopt;
			}
			if (entry.ours && !entry.off) {
				entry.releasing = true;
				entry.pendingLooks = 0;
				return std::nullopt;
			}
			auto out = ReleaseOf(it->first, entry);
			kept.erase(it);
			return out;
		}

		// Every frame while any is let go with our disable still queued (Releasing): each one that landed is let go now (to be
		// enabled). One that has not landed stays, however long: a disable landing late is still undone, and BeforeSave still
		// covers it meanwhile. Only a load (Forget) drops it. a_engine as for BeforeSave.
		template <class Engine>
		std::vector<SettlerRelease> Landed(Engine& a_engine)
		{
			std::vector<SettlerRelease> out;
			for (const auto ref : Refs()) {
				auto& entry = kept.at(ref);
				if (!entry.releasing) {
					continue;
				}
				const bool cleared = std::ranges::find(savedShown, ref) != savedShown.end() || std::ranges::find(detachedCleared, ref) != detachedCleared.end();
				if (a_engine.Disabled(ref) || cleared) {
					out.push_back(ReleaseOf(ref, entry));
					kept.erase(ref);
				}
			}
			return out;
		}

		[[nodiscard]] std::size_t Releasing() const
		{
			return static_cast<std::size_t>(std::ranges::count_if(kept, [](const auto& a_entry) { return a_entry.second.releasing; }));
		}

		// The round is over (see Away::End): one goes back when its workbench is no longer the host's, or its workbench was
		// read and no longer lists it as an eligible settler (moved, dead, a companion now, no longer persistent).
		template <class Looked>
		std::vector<SettlerRelease> End(const Looked& a_looked, const std::vector<std::uint32_t>& a_hosted)
		{
			std::vector<std::uint32_t> go;
			for (const auto& [ref, entry] : kept) {
				const bool hosted = std::ranges::binary_search(a_hosted, entry.bench);
				const bool listed = entry.seen == round;
				const bool looked = std::ranges::find(a_looked, entry.bench) != a_looked.end();
				if (!hosted || (looked && !listed)) {
					go.push_back(ref);
				}
			}
			return DropAll(go);
		}

		// Every one, to be shown again (the session over, the switch off, the host's game gone).
		std::vector<SettlerRelease> All()
		{
			auto out = DropAll(Refs());
			counted.clear();
			return out;
		}

		// The world they stood in is gone (a load): nothing to show again, the loaded save holds them as it was written (no
		// save holds one we disabled).
		void Forget()
		{
			kept.clear();
			counted.clear();
			savedShown.clear();
			detached.clear();
			detachedCleared.clear();
		}

		// A save is about to be written: every one whose disable is ours and is off now gets its flag cleared, so the save holds
		// it standing. a_engine: Disabled(ref) and ClearDisabled(ref). How many.
		template <class Engine>
		std::size_t BeforeSave(Engine& a_engine)
		{
			savedShown.clear();
			for (const auto ref : Refs()) {
				if (kept.at(ref).ours && a_engine.Disabled(ref)) {
					a_engine.ClearDisabled(ref);
					savedShown.push_back(ref);
				}
			}
			std::ranges::sort(savedShown);
			return savedShown.size();
		}

		// The save is written: the flags cleared for it are set again, on those we still hold (ours or, a Disable of the game's
		// meanwhile, the game's: off either way). One let go meanwhile had it set back by its release (flagCleared). a_engine:
		// Disabled(ref) and SetDisabled(ref). How many.
		template <class Engine>
		std::size_t AfterSave(Engine& a_engine)
		{
			std::size_t set = 0;
			for (const auto ref : savedShown) {
				const auto it = kept.find(ref);
				if (it != kept.end() && !a_engine.Disabled(ref)) {
					a_engine.SetDisabled(ref);
					++set;
				}
			}
			savedShown.clear();
			return set;
		}

		// A cell is about to detach (its pre-detach event, before it can unload): a_inCell are the ones we hold in it. Each whose
		// disable is ours and is off now gets its flag cleared at once, so whatever the engine stores of it holds it standing;
		// the frame's guard lets it go (Detached) and shows it properly. a_engine as for BeforeSave. How many.
		template <class Engine>
		std::size_t Detaching(const std::vector<std::uint32_t>& a_inCell, Engine& a_engine)
		{
			std::size_t cleared = 0;
			for (const auto ref : a_inCell) {
				const auto it = kept.find(ref);
				if (it == kept.end() || std::ranges::find(detached, ref) != detached.end()) {
					continue;
				}
				detached.push_back(ref);
				if (it->second.ours && a_engine.Disabled(ref)) {
					a_engine.ClearDisabled(ref);
					detachedCleared.push_back(ref);
					++cleared;
				}
			}
			return cleared;
		}

		// Those whose cell began to detach, to be let go at once (Drop each).
		[[nodiscard]] std::vector<std::uint32_t> Detached() const
		{
			auto out = detached;
			std::ranges::sort(out);
			return out;
		}

		// The ones we hold, ascending (the frame's guard).
		[[nodiscard]] std::vector<std::uint32_t> Refs() const
		{
			std::vector<std::uint32_t> out;
			out.reserve(kept.size());
			for (const auto& [ref, entry] : kept) {
				out.push_back(ref);
			}
			std::ranges::sort(out);
			return out;
		}

		[[nodiscard]] bool        Has(std::uint32_t a_ref) const { return kept.contains(a_ref); }
		[[nodiscard]] bool        Ours(std::uint32_t a_ref) const { return kept.contains(a_ref) && kept.at(a_ref).ours; }
		[[nodiscard]] std::size_t Size() const { return kept.size(); }

		// Those at the workbench whose disable is ours: what our own world's recount there leaves out (PutAwayCount.h).
		[[nodiscard]] std::vector<std::uint32_t> OursAt(std::uint32_t a_bench) const
		{
			std::vector<std::uint32_t> out;
			for (const auto& [ref, entry] : kept) {
				if (entry.bench == a_bench && entry.ours) {
					out.push_back(ref);
				}
			}
			std::ranges::sort(out);
			return out;
		}

		[[nodiscard]] std::size_t At(std::uint32_t a_bench) const
		{
			return static_cast<std::size_t>(std::ranges::count_if(kept, [&](const auto& a_entry) { return a_entry.second.bench == a_bench; }));
		}

		// The workbenches whose count differs from the last time this was asked, with the count (one log line each).
		std::vector<std::pair<std::uint32_t, std::size_t>> Changed()
		{
			std::vector<std::pair<std::uint32_t, std::size_t>> out;
			std::unordered_map<std::uint32_t, std::size_t>     now;
			for (const auto& [ref, entry] : kept) {
				++now[entry.bench];
			}
			for (const auto& [bench, count] : now) {
				if (!counted.contains(bench) || counted[bench] != count) {
					out.emplace_back(bench, count);
				}
			}
			for (const auto& [bench, count] : counted) {
				if (!now.contains(bench)) {
					out.emplace_back(bench, 0);
				}
			}
			counted = std::move(now);
			std::ranges::sort(out);
			return out;
		}

	private:
		std::unordered_set<std::uint32_t> stands;  // left standing for the session: the engine did not keep them for us

		struct Entry
		{
			std::uint32_t bench = 0;
			std::uint64_t seen = 0;
			bool          ours = true;   // the disable is ours (no Disable call by the game on it since)
			bool          off = false;   // seen disabled since our last disable (ours landed)
			bool          releasing = false;  // let go while our disable was still queued: enabled once it lands (Landed)
			std::uint32_t pendingLooks = 0;
		};

		std::vector<SettlerRelease> DropAll(std::vector<std::uint32_t> a_refs)
		{
			std::ranges::sort(a_refs);
			std::vector<SettlerRelease> out;
			for (const auto ref : a_refs) {
				if (auto one = Drop(ref)) {
					out.push_back(*one);
				}
			}
			return out;
		}

		SettlerRelease ReleaseOf(std::uint32_t a_ref, const Entry& a_entry)
		{
			std::erase(detached, a_ref);
			const bool flagCleared = (std::erase(savedShown, a_ref) + std::erase(detachedCleared, a_ref)) > 0;
			return { a_ref, a_entry.bench, a_entry.ours, flagCleared };
		}

		std::unordered_map<std::uint32_t, Entry>       kept;
		std::unordered_map<std::uint32_t, std::size_t> counted;
		std::vector<std::uint32_t>                     savedShown;  // cleared for the save being written (BeforeSave)
		std::vector<std::uint32_t>                     detached;         // their cell began to detach: let go at the guard
		std::vector<std::uint32_t>                     detachedCleared;  // ...whose flag we cleared then
		std::uint64_t                                  round = 0;
	};
}
