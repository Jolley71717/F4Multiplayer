#include "Test.h"
#include "game/SharedMove.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <span>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

// A friend's move of the host's piece (src/game/SharedMove.h): the grab key on a copy, the hold followed to its drop, what a
// drop asks, the answer's verdict, the host's checks and the order of its move.
namespace
{
	using namespace SharedMove;
	using namespace std::chrono_literals;
	namespace Op = Protocol::WorkshopRequestOp;

	constexpr std::uint32_t BENCH = 0x000250FE;
	constexpr std::uint32_t COPY = 0xFF001001;
	constexpr std::uint32_t OTHER = 0xFF001002;

	constexpr Transform HERE{ { 100.0f, 200.0f, 300.0f }, { 0.0f, 0.0f, 1.0f }, 1.0f };
	constexpr Transform THERE{ { 164.0f, 200.0f, 300.0f }, { 0.0f, 0.0f, 1.0f }, 1.0f };
	constexpr Transform TURNED{ { 100.0f, 200.0f, 300.0f }, { 0.0f, 0.0f, 1.5f }, 1.0f };

	// A copy the grab key admits.
	constexpr GrabFacts Admissible()
	{
		GrabFacts facts;
		facts.hostsCopy = true;
		facts.grabOn = true;
		facts.editAllowed = true;
		return facts;
	}

	// A move the host's game makes.
	constexpr SharedWorkshop::Facts Servable()
	{
		SharedWorkshop::Facts facts;
		facts.benchKnown = true;
		facts.hostOwned = true;
		facts.benchLoaded = true;
		facts.benchOpened = true;
		facts.editAllowed = true;
		facts.targetKnown = true;
		facts.targetAtBench = true;
		facts.targetLoaded = true;
		return facts;
	}

	// A piece of the host's the engine lets be moved: built in the host's game, passing the engine's tests, nobody in it.
	constexpr Target Built()
	{
		Target target;
		target.builtHere = true;
		target.canSelect = true;
		target.canBeMoved = true;
		target.canScrap = true;
		target.canStore = true;
		return target;
	}

	constexpr MoveFacts Movable()
	{
		MoveFacts move;
		move.target = Built();
		move.inArea = true;
		move.inReach = true;
		move.cellReady = true;
		return move;
	}

	// The engine as Move drives it: records the steps in order, and whether the workbench and the moving byte are set while
	// they run.
	struct FakeEngine
	{
		std::vector<MoveStep>   done;
		bool                    benchSet = false;
		bool                    movingSet = false;
		bool                    bothSetForEach = true;
		std::optional<MoveStep> throwAt;

		struct Scope
		{
			bool& flag;
			explicit Scope(bool& a_flag) :
				flag(a_flag)
			{
				flag = true;
			}
			Scope(const Scope&) = delete;
			Scope& operator=(const Scope&) = delete;
			~Scope() { flag = false; }
		};

		Scope Bench() { return Scope{ benchSet }; }
		Scope Moving() { return Scope{ movingSet }; }

		void Do(MoveStep a_step)
		{
			bothSetForEach = bothSetForEach && benchSet && movingSet;
			if (throwAt && *throwAt == a_step) {
				throw std::runtime_error("the engine threw");
			}
			done.push_back(a_step);
		}
	};
}

TEST("shared move: the grab key is the engine's own on anything but the host's copy, whatever else is set")
{
	GrabFacts facts;
	CHECK(OnGrabKey(facts) == GrabKey::kEngine);
	facts.grabOn = true;
	facts.editAllowed = true;
	facts.power = true;
	facts.stacked = true;
	facts.pending = true;
	facts.holding = true;
	CHECK(OnGrabKey(facts) == GrabKey::kEngine);
	CHECK(Notice(GrabKey::kEngine) == nullptr);
}

TEST("shared move: with the switch off a copy's grab is refused as it was before the move, whatever the piece")
{
	auto facts = Admissible();
	facts.grabOn = false;
	CHECK(OnGrabKey(facts) == GrabKey::kRefuseOff);
	facts.editAllowed = false;
	facts.power = true;
	CHECK(OnGrabKey(facts) == GrabKey::kRefuseOff);
	CHECK(std::string{ Notice(GrabKey::kRefuseOff) } == "workshop.shared.no_grab");
}

TEST("shared move: a copy is picked up only when the host allows edits and the piece is one the host's game would move")
{
	CHECK(OnGrabKey(Admissible()) == GrabKey::kAdmit);
	CHECK(Notice(GrabKey::kAdmit) == nullptr);

	auto facts = Admissible();
	facts.editAllowed = false;
	CHECK(OnGrabKey(facts) == GrabKey::kRefuseEditOff);
	CHECK(std::string{ Notice(GrabKey::kRefuseEditOff) } == "workshop.shared.move_off");

	facts = Admissible();
	facts.wire = true;
	CHECK(OnGrabKey(facts) == GrabKey::kRefuseKind);
	facts = Admissible();
	facts.actor = true;  // a turret: carried by the host
	CHECK(OnGrabKey(facts) == GrabKey::kAdmit);
	// A damaged piece: the engine's Accept on it is its repair, never a grab (and never the engine's repair of a copy).
	facts = Admissible();
	facts.damaged = true;
	CHECK(OnGrabKey(facts) == GrabKey::kRefuseKind);
	CHECK(std::string{ Notice(GrabKey::kRefuseKind) } == "workshop.shared.no_grab");

	// A power piece is picked up: the host's game moves its wires and grid places with it. One our own game finds tied in is not.
	facts = Admissible();
	facts.power = true;
	CHECK(OnGrabKey(facts) == GrabKey::kAdmit);
	facts = Admissible();
	facts.tied = true;
	CHECK(OnGrabKey(facts) == GrabKey::kRefusePower);
	CHECK(std::string{ Notice(GrabKey::kRefusePower) } == "workshop.shared.move_wired");

	facts = Admissible();
	facts.stacked = true;  // the host carries what stands on it
	CHECK(OnGrabKey(facts) == GrabKey::kAdmit);
	CHECK(std::string{ Notice(GrabKey::kRefuseStacked) } == "workshop.shared.move_stacked");

	facts = Admissible();
	facts.pending = true;
	CHECK(OnGrabKey(facts) == GrabKey::kRefusePending);
	CHECK(Notice(GrabKey::kRefusePending) == nullptr);  // the caller names what is asked
	CHECK(std::string{ PENDING_NOTICE } == "workshop.shared.move_pending");

	facts = Admissible();
	facts.holding = true;
	CHECK(OnGrabKey(facts) == GrabKey::kRefuseHolding);
	CHECK(std::string{ Notice(GrabKey::kRefuseHolding) } == "workshop.shared.no_grab");
}

TEST("shared move: the grab key's refusals come in a fixed order: the host's setting before the piece's kind, power before what stands on it")
{
	auto facts = Admissible();
	facts.editAllowed = false;
	facts.wire = true;
	facts.power = true;
	facts.stacked = true;
	facts.pending = true;
	CHECK(OnGrabKey(facts) == GrabKey::kRefuseEditOff);
	facts.editAllowed = true;
	CHECK(OnGrabKey(facts) == GrabKey::kRefuseKind);
	facts.wire = false;
	CHECK(OnGrabKey(facts) == GrabKey::kRefusePending);  // power and stacked are no longer refused at the key
	facts.tied = true;
	CHECK(OnGrabKey(facts) == GrabKey::kRefusePower);
	facts.tied = false;
	CHECK(OnGrabKey(facts) == GrabKey::kRefusePending);
	facts.pending = false;
	CHECK(OnGrabKey(facts) == GrabKey::kAdmit);
}

TEST("shared move: a power piece is one that makes, radiates, needs or passes power, or that a wire can end on")
{
	CHECK(!IsPowerPiece(0.0f, 0.0f, 0.0f, 0.0f, 0.0f, false));  // a wall, a chair, a bed
	CHECK(IsPowerPiece(3.0f, 0.0f, 0.0f, 0.0f, 0.0f, false));   // a generator
	CHECK(IsPowerPiece(0.0f, 500.0f, 0.0f, 0.0f, 0.0f, false)); // a pylon's radius
	CHECK(IsPowerPiece(0.0f, 0.0f, 1.0f, 0.0f, 0.0f, false));   // a light
	CHECK(IsPowerPiece(0.0f, 0.0f, 0.0f, 1.0f, 0.0f, false));   // a conduit's snap
	CHECK(IsPowerPiece(0.0f, 0.0f, 0.0f, 0.0f, 1.0f, false));   // a connector
	CHECK(IsPowerPiece(0.0f, 0.0f, 0.0f, 0.0f, 0.0f, true));    // the keyword alone
}

TEST("shared move: a grab is followed from the key to the engine's hold to its letting go")
{
	Grab       grab;
	const auto t0 = Clock::time_point{} + 1h;
	CHECK(grab.Copy() == 0);
	CHECK(!grab.Holds(COPY));
	CHECK(grab.Frame(false, t0).event == Grab::Event::kNothing);

	REQUIRE(grab.Admit(COPY, BENCH, HERE, t0));
	CHECK(grab.Holds(COPY));
	CHECK(!grab.Holds(OTHER));
	CHECK(!grab.Holds(0));
	CHECK(!grab.Taken());

	// The engine holds it from the next frame.
	CHECK(grab.Frame(false, t0 + 10ms).event == Grab::Event::kNothing);
	const auto taken = grab.Frame(true, t0 + 20ms);
	CHECK(taken.event == Grab::Event::kTaken);
	CHECK(taken.copy == COPY);
	CHECK(taken.bench == BENCH);
	CHECK(grab.Taken());

	// Held for as long as the player likes: no deadline once taken.
	CHECK(grab.Frame(true, t0 + 10min).event == Grab::Event::kNothing);
	CHECK(grab.Holds(COPY));

	const auto let = grab.Frame(false, t0 + 10min + 16ms);
	CHECK(let.event == Grab::Event::kLetGo);
	CHECK(let.copy == COPY);
	CHECK(let.bench == BENCH);
	CHECK(WorkshopMove::Same(let.from, HERE));
	CHECK(!grab.Holds(COPY));
	CHECK(grab.Copy() == 0);
	CHECK(grab.Frame(false, t0 + 11min).event == Grab::Event::kNothing);
}

TEST("shared move: a grab the engine never took (its own repair ran instead) is forgotten after a second, with nothing to do")
{
	Grab       grab;
	const auto t0 = Clock::time_point{} + 1h;
	REQUIRE(grab.Admit(COPY, BENCH, HERE, t0));
	CHECK(grab.Frame(false, t0 + 999ms).event == Grab::Event::kNothing);
	const auto never = grab.Frame(false, t0 + GRAB_WAIT);
	CHECK(never.event == Grab::Event::kNeverTaken);
	CHECK(never.copy == COPY);
	CHECK(!grab.Holds(COPY));
	// A hold that shows after that is not ours to follow.
	CHECK(grab.Frame(true, t0 + 2s).event == Grab::Event::kNothing);
}

TEST("shared move: one grab at a time: a second key is refused from the first key on, before the engine shows the copy as held and while it is")
{
	Grab       grab;
	const auto t0 = Clock::time_point{} + 1h;
	CHECK(!grab.Admit(0, BENCH, HERE, t0));
	REQUIRE(grab.Admit(COPY, BENCH, HERE, t0));
	// A second key in the same frame, before the hold shows: refused, and the first is still the one followed (the engine
	// may yet take it, and then its drop must be seen).
	CHECK(!grab.Admit(OTHER, BENCH, THERE, t0));
	CHECK(!grab.Admit(OTHER, BENCH, THERE, t0 + 100ms));
	CHECK(!grab.Admit(COPY, BENCH, THERE, t0 + 100ms));  // the same copy again changes nothing either
	CHECK(grab.Holds(COPY));
	CHECK(!grab.Holds(OTHER));
	const auto taken = grab.Frame(true, t0 + 120ms);
	CHECK(taken.event == Grab::Event::kTaken);
	CHECK(taken.copy == COPY);
	CHECK(WorkshopMove::Same(taken.from, HERE));  // where the first key found it, not where a refused key said
	CHECK(!grab.Admit(OTHER, BENCH, THERE, t0 + 200ms));
	CHECK(grab.Holds(COPY));
	const auto let = grab.Frame(false, t0 + 1s);
	CHECK(let.event == Grab::Event::kLetGo);
	CHECK(let.copy == COPY);
	CHECK(WorkshopMove::Same(let.from, HERE));
	CHECK(grab.Admit(OTHER, BENCH, THERE, t0 + 2s));
}

TEST("shared move: a grab the engine never took frees the key again once it is forgotten, not before")
{
	Grab       grab;
	const auto t0 = Clock::time_point{} + 1h;
	REQUIRE(grab.Admit(COPY, BENCH, HERE, t0));
	CHECK(grab.Frame(false, t0 + 500ms).event == Grab::Event::kNothing);
	CHECK(!grab.Admit(OTHER, BENCH, THERE, t0 + 500ms));
	CHECK(grab.Frame(false, t0 + GRAB_WAIT).event == Grab::Event::kNeverTaken);
	CHECK(grab.Admit(OTHER, BENCH, THERE, t0 + GRAB_WAIT));
	CHECK(grab.Holds(OTHER));
}

TEST("shared move: the grab key is refused while any grab is followed, the same whether the engine holds that copy yet or not")
{
	// GrabKeyOnCopy sets `holding` from Grab::Copy() != 0: the rule sees no difference between admitted and taken.
	Grab       grab;
	const auto t0 = Clock::time_point{} + 1h;
	auto       facts = Admissible();
	facts.holding = grab.Copy() != 0;
	CHECK(OnGrabKey(facts) == GrabKey::kAdmit);
	REQUIRE(grab.Admit(COPY, BENCH, HERE, t0));
	facts.holding = grab.Copy() != 0;
	CHECK(!grab.Taken());
	CHECK(OnGrabKey(facts) == GrabKey::kRefuseHolding);
	CHECK(grab.Frame(true, t0 + 16ms).event == Grab::Event::kTaken);
	facts.holding = grab.Copy() != 0;
	CHECK(OnGrabKey(facts) == GrabKey::kRefuseHolding);
	CHECK(grab.Frame(false, t0 + 1s).event == Grab::Event::kLetGo);
	facts.holding = grab.Copy() != 0;
	CHECK(OnGrabKey(facts) == GrabKey::kAdmit);
}

TEST("shared move: clearing a grab says what was followed, so a held copy is still cleaned up")
{
	Grab       grab;
	const auto t0 = Clock::time_point{} + 1h;
	CHECK(grab.Clear().event == Grab::Event::kNothing);

	REQUIRE(grab.Admit(COPY, BENCH, HERE, t0));
	const auto untaken = grab.Clear();
	CHECK(untaken.event == Grab::Event::kNeverTaken);
	CHECK(untaken.copy == COPY);
	CHECK(grab.Copy() == 0);

	REQUIRE(grab.Admit(COPY, BENCH, HERE, t0));
	CHECK(grab.Frame(true, t0 + 16ms).event == Grab::Event::kTaken);
	const auto held = grab.Clear();
	CHECK(held.event == Grab::Event::kLetGo);
	CHECK(held.copy == COPY);
	CHECK(held.bench == BENCH);
	CHECK(!grab.Taken());
	CHECK(grab.Clear().event == Grab::Event::kNothing);
}

TEST("shared move: a cancelled grab sends nothing; a drop elsewhere is asked of the host, or put back when nothing can be asked")
{
	// Cancelled (the engine puts the piece back), or put down where it stood.
	CHECK(OnDrop(HERE, HERE, true) == Drop::kLeave);
	CHECK(OnDrop(HERE, HERE, false) == Drop::kLeave);
	Transform nudged = HERE;
	nudged.position[0] += 0.25f;  // within the same-place tolerance
	CHECK(OnDrop(HERE, nudged, true) == Drop::kLeave);

	CHECK(OnDrop(HERE, THERE, true) == Drop::kAsk);
	CHECK(OnDrop(HERE, TURNED, true) == Drop::kAsk);  // turned in place is a move too
	CHECK(OnDrop(HERE, THERE, false) == Drop::kPutBack);
	CHECK(OnDrop(HERE, TURNED, false) == Drop::kPutBack);
}

TEST("shared move: an applied move leaves the copy to the host's report; a refused or unanswered one puts it back with a notice")
{
	const auto applied = JudgeMove(Why::kApplied);
	CHECK(!applied.putBack);
	CHECK(!applied.benchNotOwned);
	CHECK(applied.notice == nullptr);

	const auto expect = [](Why a_why, const char* a_notice, bool a_notOwned = false) {
		const auto verdict = JudgeMove(a_why);
		CHECK(verdict.putBack);
		CHECK(verdict.benchNotOwned == a_notOwned);
		REQUIRE(verdict.notice != nullptr);
		CHECK(std::string{ verdict.notice } == a_notice);
	};
	expect(Why::kNotAllowed, "workshop.shared.move_off");
	expect(Why::kPieceWired, "workshop.shared.move_wired");
	expect(Why::kPieceStacked, "workshop.shared.move_stacked");
	expect(Why::kHostBusy, "workshop.shared.move_busy");  // never that the host holds this piece
	expect(Why::kPieceBusy, "workshop.shared.piece_busy");
	expect(Why::kOutOfReach, "workshop.shared.move_out_of_reach");
	expect(Why::kNoSuchPiece, "workshop.shared.move_no_piece");
	expect(Why::kNotHostOwned, "workshop.shared.move_refused", true);
	expect(Why::kBenchNotLoaded, "workshop.shared.move_refused");
	expect(Why::kBenchUnopened, "workshop.shared.move_refused");
	expect(Why::kNotWorkshopItem, "workshop.shared.move_refused");
	expect(Why::kFailed, "workshop.shared.move_refused");
	expect(Why::kNoAnswer, "workshop.shared.move_refused");
	expect(Why::kNoSuchForm, "workshop.shared.no_form_here");

	// Every reason the protocol has puts the copy back, but applied.
	for (std::uint8_t why = 0; why <= static_cast<std::uint8_t>(Protocol::WorkshopAnswer::LAST_WHY); ++why) {
		const auto verdict = JudgeMove(static_cast<Why>(why));
		CHECK(verdict.putBack == (static_cast<Why>(why) != Why::kApplied));
	}
}

TEST("shared move: a refused move's copy is put back only while it still stands where the friend dropped it")
{
	CHECK(StillWhereDropped(THERE, THERE));
	CHECK(!StillWhereDropped(HERE, THERE));    // it followed a report meanwhile: it is where the host's piece is
	CHECK(!StillWhereDropped(TURNED, HERE));
}

TEST("shared move: the host's game moves a plain piece of its own workbench to a spot inside the build area")
{
	CHECK(!Refusal(Servable(), Movable()));
}

TEST("shared move: the host's game refuses a move at a workbench that isn't its own, loaded, opened, or with edits off")
{
	auto facts = Servable();
	facts.benchKnown = false;
	CHECK(Refusal(facts, Movable()) == Why::kNotHostOwned);
	facts = Servable();
	facts.hostOwned = false;
	CHECK(Refusal(facts, Movable()) == Why::kNotHostOwned);
	facts = Servable();
	facts.benchLoaded = false;
	CHECK(Refusal(facts, Movable()) == Why::kBenchNotLoaded);
	facts = Servable();
	facts.benchOpened = false;
	CHECK(Refusal(facts, Movable()) == Why::kBenchUnopened);
	facts = Servable();
	facts.editAllowed = false;
	CHECK(Refusal(facts, Movable()) == Why::kNotAllowed);
	// The setting off wins over anything about the piece: the friend hears the one thing it can't change.
	auto move = Movable();
	move.power = true;
	move.stacked = true;
	CHECK(Refusal(facts, move) == Why::kNotAllowed);
}

TEST("shared move: the host's game refuses a move while its own workshop mode is open elsewhere, not while it holds another piece")
{
	auto facts = Servable();
	facts.otherBenchOpen = true;
	CHECK(Refusal(facts, Movable()) == Why::kHostBusy);
	auto move = Movable();
	move.hostHolds = true;  // a ghost from the build menu, or another piece: two people building side by side
	CHECK(!Refusal(Servable(), move));
	CHECK(!Waits(Servable(), move, 0s));
}

TEST("shared move: a move of a piece wired to what the host holds waits for the host, and is refused as busy only when it waited too long")
{
	auto move = Movable();
	move.hostHolds = true;
	move.tiedToHeld = true;
	CHECK(Waits(Servable(), move, 0s));
	CHECK(Waits(Servable(), move, HOLD_WAIT - 1ms));
	CHECK(!Waits(Servable(), move, HOLD_WAIT));
	CHECK(Refusal(Servable(), move) == Why::kHostBusy);
	CHECK(HOLD_WAIT < SharedWorkshop::ANSWER_WAIT);  // the friend hears why, before it gives up by itself
	move.tiedToHeld = false;  // put down: made the next frame
	CHECK(!Waits(Servable(), move, 5s));
	CHECK(!Refusal(Servable(), move));

	// What waiting can't mend is refused at once: the piece itself or one standing on it in the host's hands, the friend gone,
	// the setting off, the host at another workbench, a spot out of reach.
	move.tiedToHeld = true;
	auto facts = Servable();
	facts.targetHeld = true;
	CHECK(!Waits(facts, move, 0s));
	CHECK(Refusal(facts, move) == Why::kPieceBusy);
	facts = Servable();
	facts.askerAway = true;
	CHECK(!Waits(facts, move, 0s));
	facts = Servable();
	facts.editAllowed = false;
	CHECK(!Waits(facts, move, 0s));
	facts = Servable();
	facts.otherBenchOpen = true;
	CHECK(!Waits(facts, move, 0s));
	auto other = move;
	other.inReach = false;
	CHECK(!Waits(Servable(), other, 0s));
	other = move;
	other.stacked = true;
	other.childHeld = true;
	other.childrenRefused = true;
	CHECK(!Waits(Servable(), other, 0s));
	CHECK(Refusal(Servable(), other) == Why::kPieceBusy);  // not that something stands on it
}

TEST("shared move: a request served inside another keeps the host's key out until the outer one is done")
{
	HostHands               hands;
	const Clock::time_point now{ 1000s };
	hands.Begin();
	hands.Begin();
	hands.End();
	CHECK(!hands.OnAccept(0xFF002001, now));
	hands.End();
	CHECK(hands.OnAccept(0xFF002001, now));
}

TEST("shared move: the host's game refuses a piece it doesn't know, an actor, one whose 3D isn't in, and one it has picked or holds")
{
	auto facts = Servable();
	facts.targetKnown = false;
	CHECK(Refusal(facts, Movable()) == Why::kNoSuchPiece);
	facts = Servable();
	facts.targetAtBench = false;  // a copy, the workbench, a wire, another workbench's piece
	CHECK(Refusal(facts, Movable()) == Why::kNoSuchPiece);

	auto move = Movable();
	move.target.canStore = false;  // a settler or a companion: the engine's own store test refuses it
	move.actor = true;
	CHECK(Refusal(Servable(), move) == Why::kNotWorkshopItem);
	move = Movable();
	move.actor = true;  // a turret passes the tests: moved like any piece
	CHECK(!Refusal(Servable(), move));

	facts = Servable();
	facts.targetLoaded = false;
	CHECK(Refusal(facts, Movable()) == Why::kBenchNotLoaded);

	facts = Servable();
	facts.targetHeld = true;
	CHECK(Refusal(facts, Movable()) == Why::kPieceBusy);
	move = Movable();
	move.targetPicked = true;  // only under the host's crosshair, not in its hands: two people building side by side
	CHECK(!Refusal(Servable(), move));
	CHECK(Refusal(facts, move) == Why::kPieceBusy);  // carried: refused as ever
	move.hostHolds = true;
	CHECK(!Refusal(Servable(), move));  // and with another piece in hand
}

TEST("shared move: the host's look at a piece leaves it free, and a grab or a put-down at the same moment does not")
{
	constexpr std::uint32_t PIECE = 0xFF002001;
	const Clock::time_point start{ 1000s };
	HostHands               hands;
	hands.Frame(0, start);
	CHECK(!hands.On(PIECE));

	// The key first: the request served right after finds the piece taken, before the engine shows it as held.
	CHECK(hands.OnAccept(PIECE, start));
	hands.Begin();
	CHECK(hands.On(PIECE));
	CHECK(!hands.On(PIECE + 1));
	hands.End();
	// A key the engine picked nothing up with is forgotten.
	hands.Frame(0, start + HostHands::SETTLE);
	CHECK(!hands.On(PIECE));

	// The request first: the key does nothing until it is done, and leaves no trace.
	hands.Begin();
	CHECK(!hands.OnAccept(PIECE, start + 1s));
	CHECK(!hands.On(PIECE));
	hands.End();
	CHECK(hands.OnAccept(PIECE, start + 1s));

	// Carried for a while, then let go: the engine's drop may still be at work, however long the frame before took.
	hands.Frame(PIECE, start + 2s);
	hands.Frame(PIECE, start + 5s);
	CHECK(hands.On(PIECE));
	hands.Frame(0, start + 9s);
	CHECK(hands.On(PIECE));
	hands.Frame(0, start + 9s + HostHands::SETTLE - 1ms);
	CHECK(hands.On(PIECE));
	hands.Frame(0, start + 9s + HostHands::SETTLE);
	CHECK(!hands.On(PIECE));
}

TEST("shared move: the host's highlight is taken off the piece a request changes, never off what the host holds")
{
	CHECK(TakesHighlightOff(true, false, true, false));
	CHECK(TakesHighlightOff(true, false, false, true));    // a wire: strung again or gone with its end
	CHECK(!TakesHighlightOff(true, false, false, false));  // another piece keeps it
	CHECK(!TakesHighlightOff(true, true, true, true));     // held: the placement item is what the host carries
	CHECK(!TakesHighlightOff(false, false, false, false));
}

TEST("shared move: the host's own piece is movable only when it was built in this game, the engine's tests all pass and nobody uses it")
{
	CHECK(JudgeTarget(Built()) == TargetRule::kMovable);
	// Nothing known of it (the facts as they start) is never movable.
	CHECK(JudgeTarget(Target{}) == TargetRule::kPrePlaced);

	// A reference a plugin placed with the settlement: refused whatever the engine's tests say of it (the engine's store
	// test passes a pre-placed bed whose base can be built).
	auto target = Built();
	target.builtHere = false;
	CHECK(JudgeTarget(target) == TargetRule::kPrePlaced);

	// Each of the engine's four tests refuses on its own.
	for (const auto test : { &Target::canSelect, &Target::canBeMoved, &Target::canScrap, &Target::canStore }) {
		target = Built();
		target.*test = false;
		CHECK(JudgeTarget(target) == TargetRule::kEngineRefuses);
	}

	// Furniture someone is in.
	target = Built();
	target.inUse = true;
	CHECK(JudgeTarget(target) == TargetRule::kInUse);

	// What the piece is comes before who is in it: a pre-placed bed with a settler in it is no settlement piece first.
	target.builtHere = false;
	CHECK(JudgeTarget(target) == TargetRule::kPrePlaced);
	target.builtHere = true;
	target.canSelect = false;
	CHECK(JudgeTarget(target) == TargetRule::kEngineRefuses);

	CHECK(std::string{ Name(TargetRule::kMovable) } == "movable");
	CHECK(std::string{ Name(TargetRule::kPrePlaced) } == "prePlaced");
	CHECK(std::string{ Name(TargetRule::kEngineRefuses) } == "engineRefuses");
	CHECK(std::string{ Name(TargetRule::kInUse) } == "inUse");
}

TEST("shared move: the host's game refuses a piece that came with the settlement, and one the engine would not let be picked up, moved, scrapped or stored")
{
	// The crafted request the review named: a bed from the game's own files, linked to the host's workbench, a spot in reach.
	auto move = Movable();
	move.target.builtHere = false;
	CHECK(Refusal(Servable(), move) == Why::kNotWorkshopItem);

	for (const auto test : { &Target::canSelect, &Target::canBeMoved, &Target::canScrap, &Target::canStore }) {
		move = Movable();
		move.target.*test = false;
		CHECK(Refusal(Servable(), move) == Why::kNotWorkshopItem);
	}

	// A move whose target facts were never read (the default) is refused: nothing is moved on facts nobody asked for.
	move = Movable();
	move.target = Target{};
	CHECK(Refusal(Servable(), move) == Why::kNotWorkshopItem);

	// It is said before anything else about the piece: its 3D, the host's hold, its power, what stands on it, the spot.
	move = Movable();
	move.target.builtHere = false;
	move.targetPicked = true;
	move.power = true;
	move.stacked = true;
	move.inArea = false;
	auto facts = Servable();
	facts.targetLoaded = false;
	facts.targetHeld = true;
	CHECK(Refusal(facts, move) == Why::kNotWorkshopItem);

	// ...but after the workbench's own refusals and the target not being one of the workbench's pieces at all.
	facts = Servable();
	facts.targetAtBench = false;
	CHECK(Refusal(facts, move) == Why::kNoSuchPiece);
	facts = Servable();
	facts.editAllowed = false;
	CHECK(Refusal(facts, move) == Why::kNotAllowed);
	facts = Servable();
	facts.otherBenchOpen = true;
	CHECK(Refusal(facts, move) == Why::kHostBusy);
}

TEST("shared move: the host's game refuses furniture someone is using as busy: a settler's bed, the host's own chair")
{
	auto move = Movable();
	move.target.inUse = true;
	CHECK(Refusal(Servable(), move) == Why::kPieceBusy);
	// The friend hears it as a piece that is busy, and the copy goes back.
	const auto verdict = JudgeMove(Why::kPieceBusy);
	CHECK(verdict.putBack);
	CHECK(std::string{ verdict.notice } == "workshop.shared.piece_busy");
	// Busy comes before its power, what stands on it and the spot; its 3D not being in comes before it.
	move.power = true;
	move.stacked = true;
	move.inReach = false;
	CHECK(Refusal(Servable(), move) == Why::kPieceBusy);
	auto facts = Servable();
	facts.targetLoaded = false;
	CHECK(Refusal(facts, move) == Why::kBenchNotLoaded);
	// An actor is no workshop piece, used or not.
	move = Movable();
	move.target.inUse = true;
	move.target.canStore = false;
	move.actor = true;
	CHECK(Refusal(Servable(), move) == Why::kNotWorkshopItem);
}

TEST("shared move: the host carries a power piece and what stands on a piece, and refuses only what it cannot carry")
{
	auto move = Movable();
	move.power = true;
	move.stacked = true;
	move.stackChildren = 3;
	CHECK(!Refusal(Servable(), move));
	move.snappedPower = true;  // a piece snapped on to pass power is bound to where it stands
	CHECK(Refusal(Servable(), move) == Why::kPieceWired);
	move.stackChildren = MAX_CARRIED + 1;
	CHECK(Refusal(Servable(), move) == Why::kPieceWired);  // power first
	move.snappedPower = false;
	CHECK(Refusal(Servable(), move) == Why::kPieceStacked);
	move.stackChildren = MAX_CARRIED;
	CHECK(!Refusal(Servable(), move));
	move.childrenRefused = true;  // one of them the host would not move itself
	CHECK(Refusal(Servable(), move) == Why::kPieceStacked);
}

TEST("shared move: what stands on a moved piece keeps its place relative to it, turned by the heading's change")
{
	const Transform from{ { 100.0f, 200.0f, 10.0f }, { 0.0f, 0.0f, 0.0f }, 1.0f };
	const Transform to{ { 1100.0f, 200.0f, 10.0f }, { 0.0f, 0.0f, 0.0f }, 1.0f };
	const Transform child{ { 150.0f, 200.0f, 60.0f }, { 0.0f, 0.0f, 0.5f }, 0.5f };
	const auto      slid = Carried(child, from, to);
	CHECK(std::fabs(slid.position[0] - 1150.0f) < 0.01f);
	CHECK(std::fabs(slid.position[1] - 200.0f) < 0.01f);
	CHECK(std::fabs(slid.position[2] - 60.0f) < 0.01f);
	CHECK(std::fabs(slid.rotation[2] - 0.5f) < 0.0001f);
	CHECK(slid.scale == 0.5f);
	// A quarter turn clockwise (a positive heading turns clockwise from above): 50 units east of the piece is 50 units south.
	const float quarter = 1.5707964f;
	const Transform turned{ { 100.0f, 200.0f, 10.0f }, { 0.0f, 0.0f, quarter }, 1.0f };
	const auto      swung = Carried(child, from, turned);
	CHECK(std::fabs(swung.position[0] - 100.0f) < 0.01f);
	CHECK(std::fabs(swung.position[1] - 150.0f) < 0.01f);
	CHECK(std::fabs(swung.rotation[2] - (0.5f + quarter)) < 0.0001f);
}

TEST("shared move: the host's game refuses a spot outside the workbench's build area or reach")
{
	auto move = Movable();
	move.inArea = false;
	CHECK(Refusal(Servable(), move) == Why::kOutOfReach);
	move = Movable();
	move.inReach = false;
	CHECK(Refusal(Servable(), move) == Why::kOutOfReach);
	// The piece's own refusals come first: a wired piece is refused as wired wherever it was dropped.
	move.snappedPower = true;
	CHECK(Refusal(Servable(), move) == Why::kPieceWired);
}

namespace
{
	// The exterior cells attached in a game, by their place in the grid (4096 units a side), as the engine's lookup of the cell
	// at a spot finds them.
	struct AttachedCells
	{
		std::vector<std::pair<int, int>> cells;

		bool operator()(const Transform& a_at) const
		{
			const std::pair at{ static_cast<int>(std::floor(a_at.position[0] / 4096.0f)), static_cast<int>(std::floor(a_at.position[1] / 4096.0f)) };
			return std::ranges::find(cells, at) != cells.end();
		}
	};
}

TEST("shared move: a move over a cell's border is made when the next cell is attached, and refused when it isn't loaded")
{
	const AttachedCells attached{ { { -20, 21 }, { -19, 21 } } };
	// A generator 32 units west of a border, put down 100 units on: past it, in the next cell.
	const Transform next{ { -77824.0f + 68.0f, 89000.0f, 7800.0f }, {}, 1.0f };
	auto            move = Movable();
	move.cellReady = CellReady(false, next, attached);
	CHECK(!Refusal(Servable(), move));
	// And back over the same border.
	const Transform back{ { -77824.0f - 32.0f, 89000.0f, 7800.0f }, {}, 1.0f };
	move.cellReady = CellReady(false, back, attached);
	CHECK(!Refusal(Servable(), move));
	// The cell on the other side of the piece is not loaded: the engine would let the piece go from memory there.
	const Transform north{ { -77856.0f, 90113.0f, 7800.0f }, {}, 1.0f };
	move.cellReady = CellReady(false, north, attached);
	CHECK(Refusal(Servable(), move) == Why::kOutOfReach);
	// An interior is one cell, and has no grid to ask about.
	CHECK(CellReady(true, north, attached));
	// Reach and build area still decide for a spot whose cell is attached.
	move = Movable();
	move.inArea = false;
	CHECK(Refusal(Servable(), move) == Why::kOutOfReach);
}

TEST("shared move: a piece carried along is asked about the cell of its own spot, not of the piece it stands on")
{
	const Transform from{ { 3900.0f, 2000.0f, 0.0f }, {}, 1.0f };
	const Transform to{ { 4000.0f, 2000.0f, 0.0f }, {}, 1.0f };
	const Transform child{ { 4050.0f, 2000.0f, 40.0f }, {}, 1.0f };  // 150 east of it: ends at 4150, over the border
	const auto      ends = Carried(child, from, to);
	const AttachedCells alone{ { { 0, 0 } } };
	CHECK(CellReady(false, to, alone));
	CHECK(!CellReady(false, ends, alone));
	const AttachedCells both{ { { 0, 0 }, { 1, 0 } } };
	CHECK(CellReady(false, ends, both));
}

TEST("shared move: a reference put across a border goes to the cell there, and never into one that isn't loaded")
{
	CHECK(JudgeCell(false, false, true) == CellStep::kHandOver);
	CHECK(JudgeCell(false, true, true) == CellStep::kStays);
	CHECK(JudgeCell(false, false, false) == CellStep::kNotLoaded);
	CHECK(JudgeCell(true, false, false) == CellStep::kStays);  // an interior: no worldspace, no cell looked up
}

TEST("shared move: the host's move runs the engine's drop in order, with the workbench and the moving byte set for every step")
{
	FakeEngine engine;
	CHECK(Move(engine) == MOVE_STEPS.size());
	CHECK(engine.done == std::vector<MoveStep>(MOVE_STEPS.begin(), MOVE_STEPS.end()));
	CHECK(engine.bothSetForEach);
	CHECK(!engine.benchSet);
	CHECK(!engine.movingSet);

	CHECK(InOrder(MOVE_STEPS));
	static_assert(InOrder(MOVE_STEPS));
	CHECK(MOVE_STEPS.front() == MoveStep::kFurnitureTaken);
	CHECK(std::ranges::find(MOVE_STEPS, MoveStep::kTransform) < std::ranges::find(MOVE_STEPS, MoveStep::kStatic));
	CHECK(std::ranges::find(MOVE_STEPS, MoveStep::kStatic) < std::ranges::find(MOVE_STEPS, MoveStep::kMovedEvent));
	CHECK(std::ranges::find(MOVE_STEPS, MoveStep::kMovedEvent) < std::ranges::find(MOVE_STEPS, MoveStep::kResources));
	for (const auto step : MOVE_STEPS) {
		CHECK(std::string{ Name(step) } != "?");
	}

	FakeEngine throwing;
	throwing.throwAt = MoveStep::kStatic;
	bool threw = false;
	try {
		Move(throwing);
	} catch (const std::runtime_error&) {
		threw = true;
	}
	CHECK(threw);
	CHECK(throwing.done.size() == 3);
	CHECK(!throwing.benchSet);
	CHECK(!throwing.movingSet);
}

TEST("shared move: the order guard catches a piece made static before it moved, an event before it stands, and a step twice or missing")
{
	using S = MoveStep;
	const std::array good{ S::kFurnitureTaken, S::kStackLink, S::kTransform, S::kStatic, S::kFurnitureFree, S::kMovedEvent, S::kNavmesh, S::kResources };
	CHECK(InOrder(good));
	const std::array staticFirst{ S::kFurnitureTaken, S::kStackLink, S::kStatic, S::kTransform, S::kFurnitureFree, S::kMovedEvent, S::kNavmesh, S::kResources };
	CHECK(!InOrder(staticFirst));
	const std::array eventEarly{ S::kFurnitureTaken, S::kStackLink, S::kTransform, S::kMovedEvent, S::kStatic, S::kFurnitureFree, S::kNavmesh, S::kResources };
	CHECK(!InOrder(eventEarly));
	const std::array furnitureLate{ S::kStackLink, S::kTransform, S::kFurnitureTaken, S::kStatic, S::kFurnitureFree, S::kMovedEvent, S::kNavmesh, S::kResources };
	CHECK(!InOrder(furnitureLate));
	const std::array twice{ S::kFurnitureTaken, S::kStackLink, S::kTransform, S::kTransform, S::kStatic, S::kFurnitureFree, S::kMovedEvent, S::kNavmesh };
	CHECK(!InOrder(twice));
	const std::array missing{ S::kFurnitureTaken, S::kStackLink, S::kTransform, S::kStatic, S::kMovedEvent, S::kNavmesh, S::kResources };
	CHECK(!InOrder(missing));
	const std::array stackLate{ S::kFurnitureTaken, S::kTransform, S::kStatic, S::kStackLink, S::kFurnitureFree, S::kMovedEvent, S::kNavmesh, S::kResources };
	CHECK(!InOrder(stackLate));
}

TEST("shared move: a request names where the piece goes, with the piece's own size, and the answer says applied only once it stands there")
{
	Protocol::WorkshopRequest request{};
	request.op = Op::kMove;
	request.position[0] = 164.0f;
	request.position[1] = 200.0f;
	request.position[2] = 300.0f;
	request.rotation[2] = 1.0f;
	request.scale = 3.0f;  // never read: a move changes no size
	const auto asked = Asked(request, 1.0f);
	CHECK(WorkshopMove::Same(asked, THERE));
	CHECK(Arrived(THERE, asked));
	CHECK(!Arrived(HERE, asked));
}

TEST("shared move: a piece on a grid or with wires is taken off before it moves and put back after it stands; a carried one keeps its stack link")
{
	static_assert(InOrder(POWER_MOVE_STEPS));
	static_assert(InOrder(CARRIED_STEPS));
	static_assert(InOrder(CARRIED_POWER_STEPS));
	CHECK(InOrder(POWER_MOVE_STEPS));
	CHECK(std::ranges::find(POWER_MOVE_STEPS, MoveStep::kPowerOut) < std::ranges::find(POWER_MOVE_STEPS, MoveStep::kTransform));
	CHECK(std::ranges::find(POWER_MOVE_STEPS, MoveStep::kTransform) < std::ranges::find(POWER_MOVE_STEPS, MoveStep::kPowerIn));
	CHECK(std::ranges::find(POWER_MOVE_STEPS, MoveStep::kPowerIn) < std::ranges::find(POWER_MOVE_STEPS, MoveStep::kStatic));
	CHECK(std::ranges::find(CARRIED_STEPS, MoveStep::kStackLink) == CARRIED_STEPS.end());
	CHECK(std::ranges::find(CARRIED_POWER_STEPS, MoveStep::kStackLink) == CARRIED_POWER_STEPS.end());

	// The guard: off without back on, back on before it moved, or back on after it is made static, is wrong.
	using S = MoveStep;
	const std::array noIn{ S::kFurnitureTaken, S::kPowerOut, S::kStackLink, S::kTransform, S::kStatic, S::kFurnitureFree, S::kMovedEvent, S::kNavmesh, S::kResources };
	CHECK(!InOrder(noIn));
	const std::array inBeforeMove{ S::kFurnitureTaken, S::kPowerOut, S::kPowerIn, S::kStackLink, S::kTransform, S::kStatic, S::kFurnitureFree, S::kMovedEvent, S::kNavmesh, S::kResources };
	CHECK(!InOrder(inBeforeMove));
	const std::array inAfterStatic{ S::kFurnitureTaken, S::kPowerOut, S::kStackLink, S::kTransform, S::kStatic, S::kPowerIn, S::kFurnitureFree, S::kMovedEvent, S::kNavmesh, S::kResources };
	CHECK(!InOrder(inAfterStatic));

	for (const auto steps : { std::span<const MoveStep>{ POWER_MOVE_STEPS }, std::span<const MoveStep>{ CARRIED_STEPS }, std::span<const MoveStep>{ CARRIED_POWER_STEPS } }) {
		FakeEngine engine;
		CHECK(Move(engine, steps) == steps.size());
		CHECK(engine.done == std::vector<MoveStep>(steps.begin(), steps.end()));
		CHECK(engine.bothSetForEach);
		CHECK(!engine.benchSet);
	}
}

TEST("shared move: the host's game refuses a move asked from away from the settlement, after the settlement's own refusals")
{
	auto facts = Servable();
	facts.askerAway = true;
	CHECK(Refusal(facts, Movable()) == Why::kOutOfReach);
	facts.benchOpened = false;
	CHECK(Refusal(facts, Movable()) == Why::kBenchUnopened);
}

TEST("shared move: a friend never picks up the host's armor rack, nor does the host's game move it for one")
{
	auto facts = Admissible();
	facts.actor = true;
	CHECK(OnGrabKey(facts) == GrabKey::kAdmit);  // a turret
	facts.rack = true;
	CHECK(OnGrabKey(facts) == GrabKey::kRefuseKind);
	CHECK(SharedMove::JudgeTarget({}) != SharedMove::TargetRule::kMovable);  // what the host's game says of an actor that is no turret
}
