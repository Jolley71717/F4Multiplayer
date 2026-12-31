#pragma once

#include "Protocol.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <set>
#include <span>
#include <unordered_set>
#include <utility>
#include <vector>

// What a player built before the session (the host, and a guest when the host lets them): the walls, wires
// and turrets of a settlement built in an earlier game, before the mod was installed, or while hosting
// someone who has since left with the session file gone. The workshop's events only tell of building done
// while we watch, so a friend who joins would never see any of it. The host's game (and, with the host's
// bShareGuestBuilds, a guest's: Shares) looks over the references of the cells as they attach, and the
// workshop items its workbenches list, and reports each piece it built once a session, as if it had just
// been placed: the server keeps it for whoever joins later, and a friend's game that has a copy already
// (from the session file) leaves it where it stands. Building done in the session is reported by the
// workshop's events, from every game, whatever the rule.
//
// A piece counts if the game made it at runtime (a built piece's reference ID is 0xFF...), it is linked
// to a workbench as one of its workshop items, its object is something workshop mode builds, and it is
// no copy of a friend's piece. The engine is behind Engine (WorkshopSync.cpp's, or a test's stand-in), so
// the bookkeeping is what the tests drive. An Engine gives:
//
//   bool Report(const Piece&)   reported as placed; false if it couldn't be now (too many reports waiting)
namespace BuiltWalk
{
	inline constexpr std::size_t REPORT_PER_FRAME = 32;  // the send queue paces them on (SendPacer)
	inline constexpr std::size_t MAX_QUEUED = 20000;     // the server keeps no more built pieces than this anyway

	// A reference as the walk finds it.
	struct Piece
	{
		std::uint32_t ref = 0;
		std::uint32_t bench = 0;  // the workbench it is linked to as a workshop item; 0 if none
		bool          buildable = false;  // its object is one workshop mode builds
		bool          copy = false;       // one of our copies of a friend's piece
		bool          off = false;        // switched off or deleted: stored, scrapped, or on its way out
		bool          late = false;       // found by comparing the workbench's list (BenchCompare): it came after the walk
	};

	// Whether this game reports what its player built before the session: the host's always; a guest's only when the
	// host's rules say so (off by default: each player keeps their own save, and a guest's solo settlement would land on
	// top of the host's own building).
	[[nodiscard]] constexpr bool Shares(bool a_host, const Protocol::SessionRules& a_rules)
	{
		return a_host || a_rules.shareGuestBuilds;
	}

	// Whether the piece is one its player built: see above.
	[[nodiscard]] constexpr bool Built(const Piece& a_piece)
	{
		return a_piece.ref != 0 && a_piece.ref != Protocol::PLAYER_REF_ID && !Protocol::IsShareableRef(a_piece.ref) && a_piece.bench != 0 && a_piece.buildable &&
		       !a_piece.copy && !a_piece.off;
	}

	// Whether a report of a piece may go out. One our own check calls no piece of workshop mode's (a_buildable) is refused by
	// every friend's game by the same check: it is never told placed, or the look over the workbench's list, which reads it by
	// that check too, would take it for gone. A piece the settlement came with stands in every game, whatever it is, and a
	// scrap always goes: an older version of ours may have told of the piece.
	[[nodiscard]] constexpr bool Tells(std::uint8_t a_op, std::uint32_t a_ref, bool a_buildable)
	{
		return a_op != Protocol::WorkshopOp::kPlaced || a_buildable || Protocol::IsShareableRef(a_ref);
	}

	// ---- A turret or a robot is a piece, never a spawn too ------------------------------------------------
	//
	// A turret (and, with Automatron, a robot) is an actor workshop mode builds: its builder's game reports it as a piece and
	// every other game holds a copy of it, an actor too. Both are references made at run time, and a game shares the NPCs it
	// made at run time that fight as spawns (Spawns::Share). So a turret that fired was offered a second time, as a spawn: a
	// friend's game stood a second turret where its copy of the piece stood, and the friend's copy, once it fired back, went
	// to the builder's game as a spawn of the friend's. An actor that is shared as a piece (ours, or our copy of a friend's)
	// is never offered as a spawn.
	struct ActorFacts
	{
		std::uint32_t ref = 0;
		bool          copy = false;      // our copy of a friend's piece (standing, marked, or waiting to be deleted)
		bool          linked = false;    // linked to a settlement's workbench as one of its workshop items
		bool          builds = false;    // its object (the one it is reported under) is one workshop mode builds
		bool          shares = false;    // our game reports what its player built before the session (Shares)
		bool          reported = false;  // our game reported it placed in this session (built in it: reported whatever the rule)
	};

	enum class ActorPiece : std::uint8_t
	{
		kNo,    // an NPC as any other
		kCopy,  // a friend's piece, our copy
		kOurs,  // our own, which the others hold copies of
	};

	// What a runtime actor is to the workshop's sync. One our player built that no other game has a copy of (a guest's,
	// built before the session, without the host's bShareGuestBuilds) is an NPC as any other: seen while it fights, as a spawn.
	[[nodiscard]] constexpr ActorPiece PieceActor(const ActorFacts& a_facts)
	{
		if (a_facts.copy) {
			return ActorPiece::kCopy;
		}
		const bool ours = a_facts.ref != 0 && a_facts.ref != Protocol::PLAYER_REF_ID && !Protocol::IsShareableRef(a_facts.ref) && a_facts.linked && a_facts.builds &&
		                  (a_facts.shares || a_facts.reported);
		return ours ? ActorPiece::kOurs : ActorPiece::kNo;
	}

	// Whether the spawn a living actor of ours is shared under ends: it is a piece our game has reported since. A guest's
	// turret fought as a spawn while the host kept friends' earlier building out, and the host lets it in as the session runs:
	// the others hold the piece from then on, and the spawn's copy would stand beside it. That its ID was reported is not
	// enough: the game gives a gone turret's ID to another actor later, which is no piece and stays a spawn.
	[[nodiscard]] constexpr bool EndsSpawn(const ActorFacts& a_facts, bool a_dead)
	{
		return !a_dead && a_facts.reported && PieceActor(a_facts) == ActorPiece::kOurs;
	}

	class Walk
	{
	public:
		// The cells to look over for what our player built, of a_fresh (attached since the last look) and a_attached (all that
		// are now, those with them): none while our game doesn't report it (Shares), and all of them once it does. The host may
		// turn bShareGuestBuilds on while a guest stands in their settlement, whose cells attached long ago. a_again: whose
		// settlement is whose has changed (SettlementRunners.h): all of them too.
		[[nodiscard]] std::vector<std::uint32_t> CellsToLook(bool a_shares, std::span<const std::uint32_t> a_fresh, const std::set<std::uint32_t>& a_attached, bool a_again = false)
		{
			const bool before = std::exchange(shared, a_shares);
			if (!a_shares) {
				return {};
			}
			return before && !a_again ? std::vector<std::uint32_t>{ a_fresh.begin(), a_fresh.end() } : std::vector<std::uint32_t>{ a_attached.begin(), a_attached.end() };
		}

		// A reference found in a cell, or in a workbench's list: queued to be reported, once a session.
		// False if it isn't one its player built, or it was offered already.
		bool Offer(const Piece& a_piece)
		{
			if (!Built(a_piece) || queued.size() >= MAX_QUEUED || !seen.try_emplace(a_piece.ref, a_piece.bench).second) {
				return false;
			}
			waiting.insert(a_piece.ref);
			queued.push_back(a_piece);
			return true;
		}

		// A piece that came after its cell was walked (a script built it: BenchCompare), under an ID that may have been
		// another's before (the engine uses them again). False if it isn't one its player built, or it is in line already.
		bool OfferLate(Piece a_piece)
		{
			a_piece.late = true;
			if (!Built(a_piece) || queued.size() >= MAX_QUEUED || !waiting.insert(a_piece.ref).second) {
				return false;
			}
			seen[a_piece.ref] = a_piece.bench;
			queued.push_back(a_piece);
			return true;
		}

		// The piece is gone: its ID may be another's next.
		void Forget(std::uint32_t a_ref) { seen.erase(a_ref); }

		// Whose settlement it is has changed: what was offered of it is offered anew when it is looked over again, should it be
		// ours to tell, and what is in line of it leaves the line. The pieces it had.
		std::vector<std::uint32_t> ForgetAt(std::uint32_t a_bench)
		{
			std::erase_if(queued, [&](const Piece& a_piece) { return a_piece.bench == a_bench && waiting.erase(a_piece.ref) != 0; });
			std::vector<std::uint32_t> out;
			std::erase_if(seen, [&](const auto& a_entry) {
				if (a_entry.second != a_bench) {
					return false;
				}
				out.push_back(a_entry.first);
				return true;
			});
			return out;
		}

		// Reports up to a_max of what is queued, in the order found. One that can't be reported now stays
		// first in line, for the next frame.
		template <class Engine>
		std::size_t ReportSome(Engine& a_engine, std::size_t a_max = REPORT_PER_FRAME)
		{
			std::size_t done = 0;
			while (done < a_max && !queued.empty()) {
				if (!a_engine.Report(queued.front())) {
					break;
				}
				waiting.erase(queued.front().ref);
				queued.pop_front();
				++done;
				++reported;
			}
			return done;
		}

		// A new session, or a save loaded: every piece is reported again.
		void Clear()
		{
			seen.clear();
			waiting.clear();
			queued.clear();
			shared = false;
		}

		[[nodiscard]] std::size_t   Queued() const { return queued.size(); }
		[[nodiscard]] std::uint32_t Reported() const { return reported; }

	private:
		std::unordered_map<std::uint32_t, std::uint32_t> seen;  // offered this session, and at which workbench
		std::unordered_set<std::uint32_t> waiting;  // in line
		std::deque<Piece>                 queued;
		std::uint32_t                     reported = 0;  // ever, for the status line
		bool                              shared = false;  // our game reported what its player built at the last look (CellsToLook)
	};
}
