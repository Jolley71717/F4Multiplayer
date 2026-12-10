#pragma once

#include "BuiltWalk.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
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
	// settlement stops being the host's or the switch is turned off; and never saved put away. A save writes a reference's
	// form flags, and the disabled flag is cleared on every one of them for the save (Settlers::Held, as SaveGuard clears the
	// temporary flag of what stays through a save) and set again once it is written. Nothing is deleted, moved or unlinked: the
	// friend's own world's settlers and their jobs are all there after the session, in the game and in every save.
	//
	// Which one counts is the same test the host's game shares one by (SettlerSpawns::BenchToName), read on our own: linked as
	// a workshop's own to the workbench, alive, commandable, no robot, not our player's companion. A plugin's settler is the
	// same in every game (NpcSync runs it); our copies of a friend's spawns and pieces are theirs.
	struct SettlerFacts
	{
		bool          runtime = false;      // made at run time (0xFF......): a plugin's settler is every game's (NpcSync)
		bool          theirs = false;       // our copy of a friend's spawn (the host's settler among them) or piece, or a stand-in
		std::uint32_t bench = 0;            // the workbench it is linked to as a workshop's own (WorkshopItemKeyword), 0: none
		bool          hostOwns = false;     // ...which is one of the host's settlements (the host's game said so)
		bool          alive = false;
		bool          companion = false;    // our player's companion: the companion handling's, never put away
		bool          commandable = false;  // our workshop mode would offer Command on it (no turret, brahmin or other creature)
		bool          built = false;        // a robot: a piece workshop mode builds (the pieces' rule, BuiltWalk)
	};

	// Whether the actor is one of our own settlers at one of the host's settlements: to be put away while Active.
	[[nodiscard]] constexpr bool SettlerEligible(const SettlerFacts& a_facts)
	{
		return a_facts.runtime && !a_facts.theirs && a_facts.bench != 0 && a_facts.hostOwns && a_facts.alive && !a_facts.companion && a_facts.commandable &&
		       !a_facts.built;
	}

	// What a look does with an eligible settler.
	enum class SettlerDo : std::uint8_t
	{
		kNone,     // put away already, or switched off by its own game's scripts (never ours to switch on)
		kPutAway,  // disable it now: it is ours to show again
		kAgain,    // ours, and a script of its own enabled it since: disabled again
		kWait,     // busy (our player talks to it or commands it, or it fights): not now, at a later look
	};

	struct SettlerRelease
	{
		std::uint32_t ref = 0;
		std::uint32_t bench = 0;
	};

	class Settlers
	{
	public:
		// At most this many at once (a large settlement has twenty-odd, and the host owns a few dozen settlements at most).
		static constexpr std::size_t MAX = 512;

		void Begin()
		{
			++round;
		}

		// An eligible settler found this round (SettlerEligible), at a_bench. a_disabled: it is disabled now; a_busy: our
		// player talks to it or commands it, or it is in a fight (never taken out of one).
		SettlerDo Judge(std::uint32_t a_ref, std::uint32_t a_bench, bool a_disabled, bool a_busy)
		{
			if (const auto it = kept.find(a_ref); it != kept.end()) {
				it->second.bench = a_bench;
				it->second.seen = round;
				if (a_disabled) {
					return SettlerDo::kNone;
				}
				return a_busy ? SettlerDo::kWait : SettlerDo::kAgain;
			}
			if (a_disabled) {
				return SettlerDo::kNone;  // its own game's scripts switched it off: they switch it on, not us
			}
			if (a_busy || kept.size() >= MAX) {
				return SettlerDo::kWait;
			}
			kept.emplace(a_ref, Entry{ a_bench, round });
			return SettlerDo::kPutAway;
		}

		// The round is over (see Away::End): one goes back (shown again) when its workbench is no longer the host's, or its
		// workbench was read and no longer lists it as an eligible settler (moved, dead, deleted, a companion now).
		template <class Looked>
		std::vector<SettlerRelease> End(const Looked& a_looked, const std::vector<std::uint32_t>& a_hosted)
		{
			std::vector<SettlerRelease> out;
			for (auto it = kept.begin(); it != kept.end();) {
				const auto bench = it->second.bench;
				const bool hosted = std::ranges::binary_search(a_hosted, bench);
				const bool listed = it->second.seen == round;
				const bool looked = std::ranges::find(a_looked, bench) != a_looked.end();
				if (!hosted || (looked && !listed)) {
					out.push_back({ it->first, bench });
					it = kept.erase(it);
				} else {
					++it;
				}
			}
			std::ranges::sort(out, {}, &SettlerRelease::ref);
			return out;
		}

		// Every one, to be shown again (the session over, the switch off, the host's game gone).
		std::vector<SettlerRelease> All()
		{
			std::vector<SettlerRelease> out;
			for (const auto& [ref, entry] : kept) {
				out.push_back({ ref, entry.bench });
			}
			std::ranges::sort(out, {}, &SettlerRelease::ref);
			kept.clear();
			counted.clear();
			return out;
		}

		// The world they stood in is gone (a load): nothing to show again, the loaded save holds them as they were (no save
		// holds one put away).
		void Forget()
		{
			kept.clear();
			counted.clear();
		}

		// What a save is about to hold: every one put away, for its disabled flag to be cleared for the save and set again after.
		[[nodiscard]] std::vector<std::uint32_t> Held() const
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
		[[nodiscard]] std::size_t Size() const { return kept.size(); }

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
		struct Entry
		{
			std::uint32_t bench = 0;
			std::uint64_t seen = 0;
		};

		std::unordered_map<std::uint32_t, Entry>       kept;
		std::unordered_map<std::uint32_t, std::size_t> counted;
		std::uint64_t                                  round = 0;
	};
}
