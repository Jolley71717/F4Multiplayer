#pragma once

#include "Protocol.h"
#include "game/SharedWorkshop.h"
#include "game/WorkshopMove.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include <span>

// A friend's move of the host's piece at a settlement the host owns (the shared workshop, SharedWorkshop.h): the friend's
// workshop mode picks its copy up and puts it down as it would any piece, and where it was put down is asked of the host as
// a numbered request (Protocol::WorkshopRequestOp::kMove); the host's game moves its own piece with the engine's steps, and
// the move reaches every game through the usual placed report. The game-free half (WorkshopSync.cpp runs it against the
// engine, tests/SharedMoveTests.cpp against stand-ins):
//
// - The friend's side. The grab key on a copy (OnGrabKey): admitted only for a piece that has nothing to do with power, no
//   wire, no actor, nothing standing on it, nothing asked of it already, the host allowing edits, and (for now) the dev
//   switch on. The hold is followed frame by frame (Grab): once the engine lets go of the copy (a drop, a cancel, workshop
//   mode closed) the copy is taken off whatever the engine's drop tied it into, and the move is asked only when the copy
//   stands somewhere else than it did (OnDrop): a cancelled grab sends nothing. The answer decides (JudgeMove): applied,
//   nothing more (the host's report puts the copy where the host's piece went); refused, or no answer, the copy goes back
//   to where it stood, with a notice.
// - The host's side. What it refuses (Refusal): anything on or for a power grid (a move takes a piece off its grid and the
//   wires strung to it, and nothing read so far says how a drop outside workshop mode ties them back), a piece something
//   stands on (the engine's own move scraps what can't follow), an actor, a piece the host carries (one merely under its
//   crosshair is moved: HostHands), a spot
//   outside the build area or in a cell that isn't loaded (CellReady: a cell's border alone refuses nothing); and, asked of
//   the host's own reference (Target, JudgeTarget): a piece that was not built in this game (one that came with the settlement), one the engine's own tests
//   refuse, and furniture someone is using. What it does for the rest (MOVE_STEPS, Move): the engine's own drop of a moved
//   piece, minus the grab's grid work (none to undo) and the stacking.
namespace SharedMove
{
	using Clock = SharedWorkshop::Clock;
	using namespace std::chrono_literals;
	using Why = Protocol::WorkshopAnswer::Why;
	using Transform = WorkshopMove::Transform;

	// ---- The grab key on a copy ------------------------------------------------------------------------------

	// What the friend's game knows of the piece under its grab key (the menu's Accept on the highlighted piece).
	struct GrabFacts
	{
		bool hostsCopy = false;    // our copy of the host's piece, at a workbench the host's game hasn't refused (AdmitsCopy)
		bool grabOn = false;       // the dev switch: copies may be picked up at all (off by default until the rig has proven it)
		bool editAllowed = false;  // the host's bSharedWorkshopEdit
		bool wire = false;         // a wire (never moved: its ends are)
		bool actor = false;        // a turret, a robot, a settler
		bool rack = false;         // an armor rack: what is on it is its builder's, so it stands where they put it
		bool damaged = false;      // a piece the engine would repair at this key (Workshop::ItemNeedsRepair): never the grab
		bool power = false;        // a piece that makes, takes, passes or radiates power, or a wire can end on (its base says so)
		bool tied = false;         // ...or one our own game finds on a grid or with power links (it never should be: refused)
		bool stacked = false;      // something stands on it here (the engine's own move would carry or scrap those)
		bool pending = false;      // something is asked of this copy already (a scrap, a store, a move)
		bool holding = false;      // a grab of a copy is admitted or still being followed (not taken yet, or its drop not seen yet)
	};

	enum class GrabKey : std::uint8_t
	{
		kEngine,         // not the host's copy: the engine's own test, as before
		kAdmit,          // the host's copy: the engine picks it up, and its drop is asked of the host
		kRefuseOff,      // the host's copy, and copies aren't picked up here (the switch off): refused as before the move
		kRefuseEditOff,  // ...the host's bSharedWorkshopEdit is off
		kRefuseKind,     // ...a wire, an armor rack, or a damaged piece (the key is its repair): never moved for a friend
		kRefusePower,    // ...a power piece: the host's game refuses it, so the friend's never picks it up
		kRefuseStacked,  // ...something stands on it
		kRefusePending,  // ...something is asked of it already
		kRefuseHolding,  // ...another grab is still being followed
	};

	[[nodiscard]] constexpr GrabKey OnGrabKey(const GrabFacts& a_facts)
	{
		if (!a_facts.hostsCopy) {
			return GrabKey::kEngine;
		}
		if (!a_facts.grabOn) {
			return GrabKey::kRefuseOff;
		}
		if (!a_facts.editAllowed) {
			return GrabKey::kRefuseEditOff;
		}
		// Only a wire (its ends are moved), a damaged piece (the key is its repair) and an armor rack are never picked up. A power piece, a
		// piece something stands on and an actor are: the host's game carries them (Refusal, MovePiece). A copy has no grid,
		// wires or stack links of its own, so the engine's grab has none to undo here; one that does (tied) is refused.
		if (a_facts.wire || a_facts.damaged || a_facts.rack) {
			return GrabKey::kRefuseKind;
		}
		if (a_facts.tied) {
			return GrabKey::kRefusePower;
		}
		if (a_facts.pending) {
			return GrabKey::kRefusePending;
		}
		if (a_facts.holding) {
			return GrabKey::kRefuseHolding;
		}
		return GrabKey::kAdmit;
	}

	// The notice a refused grab says (a text key), or none: the engine's own answer, an admitted grab, and a pending one
	// (whose notice names what is asked: the caller's).
	[[nodiscard]] constexpr const char* Notice(GrabKey a_key)
	{
		switch (a_key) {
		case GrabKey::kRefuseOff:
		case GrabKey::kRefuseKind:
		case GrabKey::kRefuseHolding:
			return "workshop.shared.no_grab";
		case GrabKey::kRefuseEditOff:
			return "workshop.shared.move_off";
		case GrabKey::kRefusePower:
			return "workshop.shared.move_wired";
		case GrabKey::kRefuseStacked:
			return "workshop.shared.move_stacked";
		case GrabKey::kEngine:
		case GrabKey::kAdmit:
		case GrabKey::kRefusePending:
			break;
		}
		return nullptr;
	}

	// The notice for a key pressed on a copy whose move is asked already.
	inline constexpr const char* PENDING_NOTICE = "workshop.shared.move_pending";

	// Whether a piece has to do with power, by its base's values (a copy reads as its builder's piece): it makes, radiates or
	// needs power, a snap of it passes power, or a wire can end on it (SharedWorkshop::TakesWire).
	[[nodiscard]] constexpr bool IsPowerPiece(float a_generated, float a_radiated, float a_required, float a_snapTransmits, float a_connection, bool a_powerKeyword)
	{
		return a_generated != 0.0f || a_radiated != 0.0f || a_required != 0.0f || a_snapTransmits != 0.0f || SharedWorkshop::TakesWire(a_connection, a_powerKeyword);
	}

	// ---- The friend's hold of a copy -------------------------------------------------------------------------

	// The engine picks the copy up inside the key's own handler, so the hold shows in the next frame; a grab the engine
	// didn't take after all (its own repair of a damaged piece runs instead, or another test of its handler refused) is
	// forgotten after this long.
	inline constexpr auto GRAB_WAIT = 1s;

	// One grab at a time (workshop mode holds one piece): admitted at the key, taken once the engine holds the copy, let go
	// once it no longer does. From the key until then no other key is admitted, taken or not: were a second key to replace a
	// grab the engine takes after all, nobody would follow that copy to its drop. On the main thread.
	class Grab
	{
	public:
		enum class Event : std::uint8_t
		{
			kNothing,
			kTaken,       // the engine holds the copy now
			kNeverTaken,  // admitted, but the engine never held it: forgotten, nothing to do
			kLetGo,       // the engine held it and no longer does (a drop, a cancel, workshop mode closed)
		};

		struct Result
		{
			Event         event = Event::kNothing;
			std::uint32_t copy = 0;
			std::uint32_t bench = 0;
			Transform     from{};  // where the copy stood when it was admitted
		};

		// The key admitted this copy. False (and nothing changes) while a grab is followed already: admitted and not yet
		// taken (forgotten after GRAB_WAIT if the engine never takes it), or taken and not yet let go.
		[[nodiscard]] bool Admit(std::uint32_t a_copy, std::uint32_t a_bench, const Transform& a_from, Clock::time_point a_now)
		{
			if (copy != 0 || a_copy == 0) {
				return false;
			}
			copy = a_copy;
			bench = a_bench;
			from = a_from;
			admittedAt = a_now;
			return true;
		}

		// Once a frame: a_held, whether the engine holds the admitted copy now.
		Result Frame(bool a_held, Clock::time_point a_now)
		{
			if (copy == 0) {
				return {};
			}
			if (!taken) {
				if (a_held) {
					taken = true;
					return { Event::kTaken, copy, bench, from };
				}
				if (a_now - admittedAt >= GRAB_WAIT) {
					return End(Event::kNeverTaken);
				}
				return {};
			}
			return a_held ? Result{} : End(Event::kLetGo);
		}

		// The copy a grab is followed for (admitted or taken), or 0.
		[[nodiscard]] std::uint32_t Copy() const { return copy; }
		[[nodiscard]] bool          Holds(std::uint32_t a_copy) const { return copy != 0 && copy == a_copy; }
		[[nodiscard]] bool          Taken() const { return taken; }

		// The session ended, a load, the copy went: nothing is followed any more. What was followed, for the caller's cleanup.
		Result Clear()
		{
			return copy == 0 ? Result{} : End(taken ? Event::kLetGo : Event::kNeverTaken);
		}

	private:
		Result End(Event a_event)
		{
			const Result result{ a_event, copy, bench, from };
			copy = 0;
			bench = 0;
			taken = false;
			return result;
		}

		std::uint32_t     copy = 0;
		std::uint32_t     bench = 0;
		Transform         from{};
		Clock::time_point admittedAt{};
		bool              taken = false;
	};

	// ---- The drop --------------------------------------------------------------------------------------------

	enum class Drop : std::uint8_t
	{
		kLeave,    // the copy stands where it stood (a cancelled grab, or put down in place): nothing is sent
		kAsk,      // it stands elsewhere: the move is asked of the host
		kPutBack,  // it stands elsewhere, but nothing can be asked (the rule or the host's setting went off, the session ended,
		           // something else is asked of it, too many requests wait): put back where it stood
	};

	[[nodiscard]] inline Drop OnDrop(const Transform& a_from, const Transform& a_now, bool a_mayAsk)
	{
		if (WorkshopMove::Same(a_from, a_now)) {
			return Drop::kLeave;
		}
		return a_mayAsk ? Drop::kAsk : Drop::kPutBack;
	}

	// ---- The answer ------------------------------------------------------------------------------------------

	struct Verdict
	{
		bool        putBack = false;        // the copy goes back to where it stood before the grab
		bool        benchNotOwned = false;  // the workbench is not the host's: remembered (SharedWorkshop::Benches)
		const char* notice = nullptr;       // the text key shown to the player
	};

	// What the friend's game does with the answer to a move (or with no answer in time). Applied: nothing; the host's placed
	// report says where its piece stands now, and the copy follows it as any moved piece's copy does.
	[[nodiscard]] constexpr Verdict JudgeMove(Why a_why)
	{
		if (a_why == Why::kApplied) {
			return {};
		}
		Verdict verdict{ true, a_why == Why::kNotHostOwned, "workshop.shared.move_refused" };
		switch (a_why) {
		case Why::kNotAllowed:
			verdict.notice = "workshop.shared.move_off";
			break;
		case Why::kPieceWired:
			verdict.notice = "workshop.shared.move_wired";
			break;
		case Why::kPieceStacked:
			verdict.notice = "workshop.shared.move_stacked";
			break;
		case Why::kHostBusy:
			verdict.notice = "workshop.shared.move_busy";
			break;
		case Why::kPieceBusy:
			verdict.notice = "workshop.shared.piece_busy";
			break;
		case Why::kOutOfReach:
			verdict.notice = "workshop.shared.move_out_of_reach";
			break;
		case Why::kNoSuchForm:
			verdict.notice = SharedWorkshop::NO_FORM_HERE;
			break;
		case Why::kNoSuchPiece:
			verdict.notice = "workshop.shared.move_no_piece";
			break;
		default:
			break;
		}
		return verdict;
	}

	// Whether a refused move's copy is put back: only while it still stands where the friend dropped it. Moved since (the
	// host moved its piece meanwhile, and the copy followed the report), it is where the host's piece is: left alone.
	[[nodiscard]] inline bool StillWhereDropped(const Transform& a_now, const Transform& a_droppedAt)
	{
		return WorkshopMove::Same(a_now, a_droppedAt);
	}

	// ---- The host's side -------------------------------------------------------------------------------------

	// What the host's game asks of its own reference before it moves it for a friend. The friend's grab key only ever tests
	// the friend's copy, a reference made in the friend's game that looks built whatever the host's piece is; a request can
	// name anything linked to the workbench. Scrap and store ask the engine about the host's piece; so does a move.
	struct Target
	{
		bool builtHere = false;   // a reference made in this game (Protocol::IsRuntimeRef), not one a plugin placed with the settlement
		bool canSelect = false;   // Workshop::WorkshopCanSelectRef: what the menu's Accept asks before it picks a piece up
		bool canBeMoved = false;  // TESObjectREFR::CanBeMoved: asked by the engine's grab, which does more for a piece that fails it
		bool canScrap = false;    // Workshop::WorkshopCanScrapRef, as a scrap request's test
		bool canStore = false;    // Workshop::CanStoreRef, as a store request's test
		bool inUse = false;       // furniture with a marker an actor uses or has reserved (a settler asleep in the bed, the host
		                          // in the chair)
	};

	enum class TargetRule : std::uint8_t
	{
		kMovable,
		kPrePlaced,      // not built in this game: a bed, a pump, a crop that came with the settlement. Its form id is the same
		                 // in every game, its move would be written into the host's save, and pre-merged scenery would keep
		                 // drawing it where it was. (The engine's own grab marks such a reference before it moves it:
		                 // UpdateActiveEdit, where CanBeMoved says no. A move for a friend never does.)
		kEngineRefuses,  // workshop mode would not let it be picked up, moved, scrapped or stored: no settlement piece
		kInUse,          // someone is in it: the move would take the furniture from under them
	};

	[[nodiscard]] constexpr TargetRule JudgeTarget(const Target& a_target)
	{
		if (!a_target.builtHere) {
			return TargetRule::kPrePlaced;
		}
		if (!a_target.canSelect || !a_target.canBeMoved || !a_target.canScrap || !a_target.canStore) {
			return TargetRule::kEngineRefuses;
		}
		if (a_target.inUse) {
			return TargetRule::kInUse;
		}
		return TargetRule::kMovable;
	}

	[[nodiscard]] constexpr const char* Name(TargetRule a_rule)
	{
		switch (a_rule) {
		case TargetRule::kMovable:
			return "movable";
		case TargetRule::kPrePlaced:
			return "prePlaced";
		case TargetRule::kEngineRefuses:
			return "engineRefuses";
		case TargetRule::kInUse:
			return "inUse";
		}
		return "?";
	}

	// What the host's game finds of a move besides SharedWorkshop::Facts (the workbench's and the target's, as a store's).
	struct MoveFacts
	{
		Target target;              // the piece itself, asked of the engine (read only for one of the workbench's own pieces, no actor)
		bool hostHolds = false;     // the host holds something in workshop mode (a ghost or a grabbed piece). Said in the log, refuses nothing
		bool tiedToHeld = false;    // ...and it is wired to the piece or to one standing on it, or is a wire being strung to one: the move waits (Waits)
		bool childHeld = false;     // a piece standing on it is in the host's hands
		bool targetPicked = false;  // workshop mode's placement item is the piece: under the host's crosshair (Facts::targetHeld says held). Said in the log, refuses nothing
		bool actor = false;         // a turret, a robot, a settler: never moved for a friend
		bool power = false;         // a power piece by its base (IsPowerPiece), or one with power links, or one a grid names
		bool snappedPower = false;   // a power link that is no wire (a piece snapped on to pass power): position-bound, so not carried
		bool stacked = false;       // something stands on it (a stack child linked to it)
		std::size_t stackChildren = 0;  // every piece standing on it, and on those (carried along)
		bool childrenRefused = false;  // one of them the host could not move itself (Target, in use, its new spot in a cell that isn't loaded)
		std::uint32_t refusedChild = 0;  // the first such piece (0: none, or the move tilts), and why. Said in the log, refuses nothing
		const char* refusedWhy = "";
		bool inArea = false;        // the destination is inside the workbench's build area
		bool inReach = false;       // ...and within the workbench's reach
		bool cellReady = false;     // ...and the cell there can take the piece (CellReady)
	};

	// The most pieces the host carries along with one it moves (everything standing on it, and on those). More is refused
	// (kPieceStacked): a floor with a whole house on it is not one request's work.
	inline constexpr std::size_t MAX_CARRIED = 64;

	// Where a piece that stands on the moved one ends up: it keeps its place relative to the piece, which turned by the
	// heading's difference about its own spot (only the heading turns: a piece the move tilts is refused by the caller).
	// a_from and a_to are the moved piece's transforms before and after.
	[[nodiscard]] inline Transform Carried(const Transform& a_child, const Transform& a_from, const Transform& a_to)
	{
		const float turn = a_to.rotation[2] - a_from.rotation[2];
		const float c = std::cos(turn);
		const float s = std::sin(turn);
		const float dx = a_child.position[0] - a_from.position[0];
		const float dy = a_child.position[1] - a_from.position[1];
		Transform   out = a_child;
		out.position[0] = a_to.position[0] + dx * c + dy * s;
		out.position[1] = a_to.position[1] - dx * s + dy * c;
		out.position[2] = a_to.position[2] + (a_child.position[2] - a_from.position[2]);
		out.rotation[2] = a_child.rotation[2] + turn;
		return out;
	}

	// Whether the cell a piece is to stand in can take it. An interior is one cell. Outside, the engine's own drop hands a piece
	// that lands in the next cell over to it (Workshop::MakeReferenceStatic, +38C3B0, 2195055, calls
	// TESObjectREFR::MoveRefToNewSpace, +514F80, 2201149), so a cell's border alone refuses nothing. But a piece handed to a cell
	// that is not loaded loses its 3D there and then and leaves memory, so that cell must be attached. a_attached(a_to): whether
	// the exterior cell at that spot is. Each piece carried along is asked about its own spot (Carried).
	template <class Attached>
	[[nodiscard]] constexpr bool CellReady(bool a_interior, const Transform& a_to, Attached&& a_attached)
	{
		return a_interior || a_attached(a_to);
	}

	// What to do about the cell of a reference that was put somewhere by its place alone (which never changes the cell).
	enum class CellStep : std::uint8_t
	{
		kStays,      // it is in the cell its spot is in, or in an interior
		kHandOver,   // its spot is in another cell, and that one is attached: handed over to it
		kNotLoaded,  // its spot is in a cell that is not attached, or that the worldspace has not made: left in the cell it is in
	};

	[[nodiscard]] constexpr CellStep JudgeCell(bool a_interior, bool a_sameCell, bool a_attached)
	{
		if (a_interior || a_sameCell) {
			return CellStep::kStays;
		}
		return a_attached ? CellStep::kHandOver : CellStep::kNotLoaded;
	}

	// What the host's hands are on in workshop mode, for a friend's request that would change the piece. The piece under the host's
	// crosshair is not in its hands. But the Accept key that picks it up runs on the UI's thread and a request is served on the
	// main thread, so a look can turn into a grab in the very moment of the move, and a put-down can still be at work after the
	// engine's "held" byte is off (it is cleared first). So the key and the request agree here: a request being served keeps the
	// key out, and a key just pressed, or a piece just let go of, counts as held for a moment. The lock is never held across an
	// engine call.
	class HostHands
	{
	public:
		static constexpr auto SETTLE = 100ms;  // the engine's grab follows the key within the same handler, its drop's work within the call

		// The UI's thread: Accept on a piece. False: a request is being served this very moment, the key does nothing.
		[[nodiscard]] bool OnAccept(std::uint32_t a_piece, Clock::time_point a_now)
		{
			std::scoped_lock l{ lock };
			if (serving != 0) {
				return false;
			}
			pressed = a_piece;
			pressedAt = a_now;
			return true;
		}

		// The main thread, around serving a request, before what it is judged on is read.
		void Begin()
		{
			std::scoped_lock l{ lock };
			++serving;
		}

		void End()
		{
			std::scoped_lock l{ lock };
			--serving;
		}

		// The main thread, once a frame: the piece workshop mode holds now (0: none).
		void Frame(std::uint32_t a_held, Clock::time_point a_now)
		{
			std::scoped_lock l{ lock };
			if (a_held != 0) {
				carried = a_held;
				letGo.reset();
			} else if (carried != 0) {
				if (!letGo) {
					letGo = a_now;
				} else if (a_now - *letGo >= SETTLE) {
					carried = 0;
					letGo.reset();
				}
			}
			if (pressed != 0 && a_now - pressedAt >= SETTLE) {
				pressed = 0;
			}
		}

		[[nodiscard]] bool On(std::uint32_t a_piece) const
		{
			std::scoped_lock l{ lock };
			return a_piece != 0 && (carried == a_piece || pressed == a_piece);
		}

	private:
		mutable std::mutex               lock;
		std::uint32_t                    serving = 0;  // one inside another: only the last to end lets the key in again
		std::uint32_t                    pressed = 0;
		Clock::time_point                pressedAt{};
		std::uint32_t                    carried = 0;
		std::optional<Clock::time_point> letGo;
	};

	// Whether workshop mode's highlight must be taken off for a change to our pieces: it is on one of them, or on a wire (which a
	// change to its ends strings again or takes away). Never while the host holds something: the placement item is that then.
	[[nodiscard]] constexpr bool TakesHighlightOff(bool a_highlighted, bool a_holds, bool a_oneOfThem, bool a_wire)
	{
		return a_highlighted && !a_holds && (a_oneOfThem || a_wire);
	}

	// Why the move is refused, or none: it can be made. In the order the host's game looks.
	[[nodiscard]] constexpr std::optional<Why> Refusal(const SharedWorkshop::Facts& a_facts, const MoveFacts& a_move)
	{
		if (!a_facts.benchKnown || !a_facts.hostOwned) {
			return Why::kNotHostOwned;
		}
		if (!a_facts.benchLoaded) {
			return Why::kBenchNotLoaded;
		}
		if (!a_facts.benchOpened) {
			return Why::kBenchUnopened;
		}
		if (a_facts.askerAway) {
			return Why::kOutOfReach;  // asked from the settlement itself, as a build is (SharedWorkshop::AskerNear)
		}
		if (!a_facts.editAllowed) {
			return Why::kNotAllowed;
		}
		if (a_facts.otherBenchOpen) {
			// The move's steps run with workshop mode's current workbench set to the piece's: never under a workshop mode that is
			// open elsewhere. Refused outright: the friend tries again.
			return Why::kHostBusy;
		}
		if (!a_facts.targetKnown || !a_facts.targetAtBench) {
			return Why::kNoSuchPiece;
		}
		const auto rule = JudgeTarget(a_move.target);
		if (rule == TargetRule::kPrePlaced || rule == TargetRule::kEngineRefuses) {
			return Why::kNotWorkshopItem;
		}
		if (!a_facts.targetLoaded) {
			return Why::kBenchNotLoaded;  // its 3D not in: nothing to move but the reference's place
		}
		if (a_facts.targetHeld || a_move.childHeld || rule == TargetRule::kInUse) {
			return Why::kPieceBusy;
		}
		if (a_move.snappedPower) {
			return Why::kPieceWired;
		}
		if (a_move.stackChildren > MAX_CARRIED || a_move.childrenRefused) {
			return Why::kPieceStacked;
		}
		if (!a_move.inArea || !a_move.inReach || !a_move.cellReady) {
			return Why::kOutOfReach;
		}
		if (a_move.tiedToHeld) {
			return Why::kHostBusy;  // last, so only a move that could be made otherwise waits
		}
		return std::nullopt;
	}

	// How long the host's game keeps a move that waits for the host to let go: less than the friend's own wait for an answer
	// (SharedWorkshop::ANSWER_WAIT), so the friend hears why instead of nothing.
	inline constexpr auto HOLD_WAIT = 12s;
	static_assert(HOLD_WAIT + 2s <= SharedWorkshop::ANSWER_WAIT);

	// Whether a move that can't be made this frame is kept and tried again the next: only what the host holds is in its way.
	[[nodiscard]] constexpr bool Waits(const SharedWorkshop::Facts& a_facts, const MoveFacts& a_move, Clock::duration a_waited)
	{
		return a_move.tiedToHeld && !a_facts.otherBenchOpen && a_waited < HOLD_WAIT && Refusal(a_facts, a_move) == Why::kHostBusy;
	}

	// The host's game moves its piece for a friend with the engine's own drop of a moved piece (Workshop::UpdateActiveEdit's
	// second half, 1.11.240: 2195152), each step a plain function, in the engine's order, inside the bench scope (workshop
	// mode's current workbench set to the piece's) and with workshop mode's "moving, not new" byte set (so
	// Workshop::MakeReferenceStatic takes its moved branch: no scripts started again, no loaded event, no initial power
	// state). Left out on purpose: the grab's grid work and its undo (Workshop::ExtraData::RemoveItem/AddItem,
	// DisconnectSpline, the snapped power connections: a piece that has any is refused, so there is none), the stack parent
	// found again at the new spot (Workshop::CheckStackItem reads workshop mode's placement data), the budget (a move
	// changes none), the grabbed and placed events (the engine's own move sends them from workshop mode's menu; Papyrus
	// hears the moved event, which is what a move is).
	enum class MoveStep : std::uint8_t
	{
		kFurnitureTaken,  // Workshop::SetFurnitureUsed(piece, true): its furniture markers taken while it moves (the grab's own call)
		kPowerOut,        // a piece on a grid or with wires: off its grids and its wires taken off first (Workshop::ExtraData::RemoveItem, SplineUtils::DisconnectSpline), as the engine's grab does
		kStackLink,       // its own stack-parent link cleared (it no longer stands on what it stood on), as the drop does
		kTransform,       // TESObjectREFR::SetLocationOnReference, SetAngleOnReference, and its 3D moved (Update3DPosition)
		kPowerIn,         // ...and back on after it stands: its wireless links (Workshop::ExtraData::AddItem) and each wire strung again (ConnectSpline, AddConnection)
		kStatic,          // Workshop::MakeReferenceStatic(piece): the piece handed over to the cell its spot is in, and its havok body where it stands now (an actor: the hand-over alone, WorkshopSync::IntoItsCell)
		kFurnitureFree,   // Workshop::SetFurnitureUsed(piece, false): its furniture markers free again
		kMovedEvent,      // ItemMovedEvent{bench, piece}: Papyrus (OnWorkshopObjectMoved), and our own sink reports the piece as placed
		kNavmesh,         // TESObjectREFR::UpdateDynamicNavmesh(true): its embedded navmesh where it stands now
		kResources,       // Workshop::RecalculateResources(bench): beds, food, water, defense counted again
	};

	inline constexpr std::array<MoveStep, 8> MOVE_STEPS{ MoveStep::kFurnitureTaken, MoveStep::kStackLink, MoveStep::kTransform, MoveStep::kStatic, MoveStep::kFurnitureFree,
		MoveStep::kMovedEvent, MoveStep::kNavmesh, MoveStep::kResources };

	// A piece on a grid or with wires strung to it (the grab's grid work, then the drop's).
	inline constexpr std::array<MoveStep, 10> POWER_MOVE_STEPS{ MoveStep::kFurnitureTaken, MoveStep::kPowerOut, MoveStep::kStackLink, MoveStep::kTransform, MoveStep::kPowerIn, MoveStep::kStatic,
		MoveStep::kFurnitureFree, MoveStep::kMovedEvent, MoveStep::kNavmesh, MoveStep::kResources };

	// A piece that stands on a moved one goes along with it and stays standing on it: no stack link cleared.
	inline constexpr std::array<MoveStep, 7> CARRIED_STEPS{ MoveStep::kFurnitureTaken, MoveStep::kTransform, MoveStep::kStatic, MoveStep::kFurnitureFree, MoveStep::kMovedEvent,
		MoveStep::kNavmesh, MoveStep::kResources };

	inline constexpr std::array<MoveStep, 9> CARRIED_POWER_STEPS{ MoveStep::kFurnitureTaken, MoveStep::kPowerOut, MoveStep::kTransform, MoveStep::kPowerIn, MoveStep::kStatic,
		MoveStep::kFurnitureFree, MoveStep::kMovedEvent, MoveStep::kNavmesh, MoveStep::kResources };

	[[nodiscard]] constexpr const char* Name(MoveStep a_step)
	{
		switch (a_step) {
		case MoveStep::kFurnitureTaken:
			return "furnitureTaken";
		case MoveStep::kPowerOut:
			return "powerOut";
		case MoveStep::kPowerIn:
			return "powerIn";
		case MoveStep::kStackLink:
			return "stackLink";
		case MoveStep::kTransform:
			return "transform";
		case MoveStep::kStatic:
			return "static";
		case MoveStep::kFurnitureFree:
			return "furnitureFree";
		case MoveStep::kMovedEvent:
			return "movedEvent";
		case MoveStep::kNavmesh:
			return "navmesh";
		case MoveStep::kResources:
			return "resources";
		}
		return "?";
	}

	// What the order must keep, whatever is added to it later: every step once; the furniture taken before the piece moves
	// and freed after it stands; the piece made static only where it ends up; and the moved event (which our sink turns into
	// the report every friend's copy follows) only once the piece stands there, static.
	[[nodiscard]] constexpr bool InOrder(std::span<const MoveStep> a_steps)
	{
		const auto at = [&](MoveStep a_step) -> std::optional<std::size_t> {
			std::optional<std::size_t> found;
			for (std::size_t i = 0; i < a_steps.size(); ++i) {
				if (a_steps[i] == a_step) {
					if (found) {
						return std::nullopt;  // twice
					}
					found = i;
				}
			}
			return found;
		};
		const auto taken = at(MoveStep::kFurnitureTaken);
		const auto transform = at(MoveStep::kTransform);
		const auto still = at(MoveStep::kStatic);
		const auto freed = at(MoveStep::kFurnitureFree);
		const auto event = at(MoveStep::kMovedEvent);
		if (!taken || !transform || !still || !freed || !event) {
			return false;
		}
		// the stack link is cleared before the piece is made static (a carried piece keeps it: none in its steps, never twice)
		if (const auto stack = at(MoveStep::kStackLink); stack && *stack > *still) {
			return false;
		}
		if (std::count(a_steps.begin(), a_steps.end(), MoveStep::kStackLink) > 1) {
			return false;
		}
		// the grid work: off before the piece moves, on after it stands and before it is made static; both or neither
		const auto out = at(MoveStep::kPowerOut);
		const auto in = at(MoveStep::kPowerIn);
		if (out.has_value() != in.has_value() || std::count(a_steps.begin(), a_steps.end(), MoveStep::kPowerOut) > 1 || std::count(a_steps.begin(), a_steps.end(), MoveStep::kPowerIn) > 1) {
			return false;
		}
		if (out && !(*taken < *out && *out < *transform && *transform < *in && *in < *still)) {
			return false;
		}
		return *taken < *transform && *transform < *still && *still < *freed && *freed < *event;
	}

	// Runs the steps in order, with the workbench set as workshop mode's current one and its moving byte set for all of them,
	// both put back when the function is left. The Engine gives:
	//
	//   auto Bench()        an object that sets the current workbench and restores it when it goes out of scope
	//   auto Moving()       an object that sets workshop mode's "moving, not new" byte and restores it when it goes out of scope
	//   void Do(MoveStep)   one step
	//
	// The two scopes cover a return and a C++ exception (the tests' engine throws one). They do not cover a fault inside an
	// engine call: that is a structured exception, and the plugin is built with /EHsc, under which no destructor runs for one.
	// Nothing here promises the workbench or the byte back after such a fault.
	//
	// How many steps ran.
	template <class Engine>
	std::size_t Move(Engine& a_engine, std::span<const MoveStep> a_steps = MOVE_STEPS)
	{
		std::size_t                 done = 0;
		[[maybe_unused]] const auto bench = a_engine.Bench();
		[[maybe_unused]] const auto moving = a_engine.Moving();
		for (const auto step : a_steps) {
			a_engine.Do(step);
			++done;
		}
		return done;
	}

	// Whether the host's piece stands where the request put it once the steps ran (the answer says applied only then).
	[[nodiscard]] inline bool Arrived(const Transform& a_now, const Transform& a_asked)
	{
		return WorkshopMove::Same(a_now, a_asked);
	}

	// The transform a request names: its position and rotation, with the piece's own scale (a move changes no size).
	[[nodiscard]] inline Transform Asked(const Protocol::WorkshopRequest& a_request, float a_scale)
	{
		return { { a_request.position[0], a_request.position[1], a_request.position[2] }, { a_request.rotation[0], a_request.rotation[1], a_request.rotation[2] }, a_scale };
	}
}
