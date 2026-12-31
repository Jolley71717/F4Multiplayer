#include "Test.h"
#include "game/SharedWorkshop.h"

#include <algorithm>
#include <array>
#include <map>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// The shared workshop (src/game/SharedWorkshop.h): a friend's build or wire at the host's settlement as a numbered request the
// host's game performs, the answer's verdict, the host's checks and finish order, and the friend's grid assertion.
namespace
{
	using namespace SharedWorkshop;
	using namespace std::chrono_literals;
	namespace Op = Protocol::WorkshopRequestOp;

	constexpr std::uint32_t BENCH = 0x000250FE;
	constexpr std::uint32_t PIECE = 0xFF001001;
	constexpr std::uint32_t OTHER = 0xFF001002;
	constexpr std::uint32_t WIRE = 0xFF001003;

	// The engine as Finish drives it: records the steps in order, and whether the workbench is set while they run.
	struct FakeEngine
	{
		std::vector<Step> done;
		bool              benchSet = false;
		bool              benchWasSetForEach = true;
		std::optional<Step> throwAt;

		struct Scope
		{
			FakeEngine& engine;
			explicit Scope(FakeEngine& a_engine) :
				engine(a_engine)
			{
				engine.benchSet = true;
			}
			~Scope() { engine.benchSet = false; }
		};

		Scope Bench() { return Scope{ *this }; }

		void Do(Step a_step)
		{
			benchWasSetForEach = benchWasSetForEach && benchSet;
			if (throwAt && *throwAt == a_step) {
				throw std::runtime_error("the engine threw");
			}
			done.push_back(a_step);
		}
	};
}

TEST("shared workshop: a friend's game hands over under the host's rule in a session, and the host's game serves then; neither otherwise")
{
	CHECK(HandsOver(true, true, false));
	CHECK(!HandsOver(true, true, true));   // the host's pieces are its own already
	CHECK(!HandsOver(false, true, false));  // the rule off: as before
	CHECK(!HandsOver(true, false, false));  // out of a session
	CHECK(Serves(true, true, true));
	CHECK(!Serves(true, true, false));
	CHECK(!Serves(false, true, true));
	CHECK(!Serves(true, false, true));
}

TEST("shared workshop: the console's ScrapAll is refused on a friend's game in a session, whatever the rule, and runs as the game does otherwise")
{
	CHECK(RefusesScrapAll(true, false));    // a friend's game: the host's pieces' copies would go here alone
	CHECK(!RefusesScrapAll(true, true));    // the host's game: its scraps are its own, reported as any
	CHECK(!RefusesScrapAll(false, false));  // out of a session: the game's own command
	CHECK(!RefusesScrapAll(false, true));
}

TEST("shared workshop: requests are numbered on from where they start, answered once by number, expire unanswered, and know their pending pieces")
{
	Requests   requests{ 0 };  // (a known start: a game's own starts anywhere, Requests::FirstNumber)
	const auto t0 = Clock::time_point{} + 1h;
	const auto a = requests.Open(Op::kBuild, PIECE, BENCH, t0);
	const auto b = requests.Open(Op::kWire, 0, BENCH, t0 + 1s);
	REQUIRE(a && b);
	CHECK(*a == 1);
	CHECK(*b == 2);
	CHECK(requests.Size() == 2);
	CHECK(requests.IsPending(PIECE));
	CHECK(!requests.IsPending(OTHER));
	CHECK(!requests.IsPending(0));  // a wire's "piece" is none, never pending
	CHECK(requests.Pieces() == std::vector<std::uint32_t>{ PIECE });
	REQUIRE(requests.Builds().size() == 1);  // the builds with their workbenches (a wire has no piece to drop)
	CHECK(requests.Builds()[0].piece == PIECE);
	CHECK(requests.Builds()[0].bench == BENCH);

	const auto answered = requests.Take(1);
	REQUIRE(answered);
	CHECK(answered->op == Op::kBuild);
	CHECK(answered->piece == PIECE);
	CHECK(answered->bench == BENCH);
	CHECK(!requests.Take(1));   // once
	CHECK(!requests.Take(99));  // never asked
	CHECK(!requests.IsPending(PIECE));

	CHECK(requests.Expire(t0 + 1s + ANSWER_WAIT - 1ms).empty());
	const auto late = requests.Expire(t0 + 1s + ANSWER_WAIT);
	REQUIRE(late.size() == 1);
	CHECK(late[0].first == 2);
	CHECK(late[0].second.op == Op::kWire);
	CHECK(requests.Size() == 0);

	// The numbers go on after a clear (a session's answers never match an earlier session's requests).
	requests.Clear();
	CHECK(*requests.Open(Op::kBuild, OTHER, BENCH, t0) == 3);
}

TEST("shared workshop: a build kept back until its components are paid waits for its answer from when it is asked")
{
	Requests   requests;
	const auto t0 = Clock::time_point{} + 1h;
	const auto build = requests.Open(Op::kBuild, PIECE, BENCH, t0);
	REQUIRE(build);
	CHECK(requests.IsPending(PIECE));  // waiting from the moment it is placed, asked or not
	// Asked of the host 10 s later: the wait for the answer starts there.
	CHECK(requests.Sent(*build, t0 + 10s));
	CHECK(requests.Expire(t0 + ANSWER_WAIT).empty());
	CHECK(requests.Expire(t0 + 10s + ANSWER_WAIT - 1ms).empty());
	CHECK(requests.Expire(t0 + 10s + ANSWER_WAIT).size() == 1);
	// Not open any more (answered, expired, or never opened): nothing to ask.
	CHECK(!requests.Sent(*build, t0 + 30s));
	CHECK(!requests.Sent(99, t0));
	// Taken back unasked: closed by its number, and no piece waits.
	const auto other = requests.Open(Op::kBuild, OTHER, BENCH, t0);
	REQUIRE(other);
	CHECK(requests.Take(*other));
	CHECK(!requests.Sent(*other, t0 + 1s));
	CHECK(!requests.IsPending(OTHER));
	CHECK(requests.Size() == 0);
}

TEST("shared workshop: a build dropped before a save no longer waits, and its late answer is still matched")
{
	Requests   requests;
	const auto t0 = Clock::time_point{} + 1h;
	const auto build = requests.Open(Op::kBuild, PIECE, BENCH, t0);
	const auto wire = requests.Open(Op::kWire, 0, BENCH, t0);
	REQUIRE(build && wire);
	CHECK(requests.Waiting() == 2);
	CHECK(requests.Dropped() == 0);

	const auto dropped = requests.DropBuilds();
	REQUIRE(dropped.size() == 1);  // the build's piece goes; the wire had none
	CHECK(dropped[0].piece == PIECE);
	CHECK(dropped[0].bench == BENCH);
	CHECK(dropped[0].dropped);
	CHECK(requests.DropBuilds().empty());  // once
	CHECK(requests.Waiting() == 1);        // the wire still waits
	CHECK(requests.Dropped() == 1);
	CHECK(requests.Size() == 2);           // both still open
	CHECK(!requests.IsPending(PIECE));     // gone: nothing of ours waits on it
	CHECK(requests.Pieces().empty());
	CHECK(requests.Builds().empty());      // not dropped twice (leaving, another save)

	const auto answered = requests.Take(*build);  // the host built it after all: the answer is ours, matched
	REQUIRE(answered);
	CHECK(answered->dropped);
	CHECK(answered->piece == PIECE);
	CHECK(requests.Dropped() == 0);
	CHECK(requests.Waiting() == 1);

	// a dropped build that is never answered expires as any other
	requests.Open(Op::kBuild, OTHER, BENCH, t0);
	CHECK(requests.DropBuilds().size() == 1);
	const auto late = requests.Expire(t0 + ANSWER_WAIT);
	CHECK(late.size() == 2);
	CHECK(requests.Size() == 0);
	CHECK(requests.Waiting() == 0);
}

TEST("shared workshop: a scrap's pending piece is our copy: pending (not asked twice, not grabbed), but never dropped before a save or on leaving")
{
	Requests   requests;
	const auto t0 = Clock::time_point{} + 1h;
	const auto scrap = requests.Open(Op::kScrap, OTHER, BENCH, t0);
	const auto build = requests.Open(Op::kBuild, PIECE, BENCH, t0);
	REQUIRE(scrap && build);
	CHECK(requests.IsPending(OTHER));
	CHECK(requests.IsPending(PIECE));
	CHECK(requests.Pieces() == std::vector<std::uint32_t>{ PIECE });  // the copy is not ours to delete
	REQUIRE(requests.Builds().size() == 1);
	CHECK(requests.Builds()[0].piece == PIECE);
	const auto dropped = requests.DropBuilds();
	REQUIRE(dropped.size() == 1);
	CHECK(dropped[0].piece == PIECE);
	CHECK(requests.IsPending(OTHER));  // the scrap still waits, its copy untouched
	CHECK(requests.Waiting() == 1);
	CHECK(requests.Dropped() == 1);
	const auto answered = requests.Take(*scrap);
	REQUIRE(answered);
	CHECK(answered->op == Op::kScrap);
	CHECK(answered->piece == OTHER);
	CHECK(!requests.IsPending(OTHER));
}

TEST("shared workshop: the pending pieces, each once with its op, none for a dropped build or a wire")
{
	Requests   requests;
	const auto t0 = Clock::time_point{} + 1h;
	REQUIRE(requests.Open(Op::kScrap, OTHER, BENCH, t0));
	REQUIRE(requests.Open(Op::kBuild, PIECE, BENCH, t0));
	REQUIRE(requests.Open(Op::kWire, 0, BENCH, t0));
	REQUIRE(requests.Open(Op::kStore, OTHER, BENCH, t0));  // a second ask of the same copy: listed once, as PendingOp says
	auto pieces = requests.PendingPieces();
	std::ranges::sort(pieces);
	REQUIRE(pieces.size() == 2);
	CHECK(pieces[0].first == PIECE);
	CHECK(pieces[0].second == Op::kBuild);
	CHECK(pieces[1].first == OTHER);
	CHECK(pieces[1].second == *requests.PendingOp(OTHER));
	CHECK(requests.DropBuilds().size() == 1);
	pieces = requests.PendingPieces();
	REQUIRE(pieces.size() == 1);
	CHECK(pieces[0].first == OTHER);
}

// The view workshop mode's keys read on the UI's thread (the requests themselves are the main thread's).
TEST("shared workshop: the keys' view of what is asked follows the requests, the builds waiting for adoption and the keys' own marks")
{
	Requests   requests;
	const auto t0 = Clock::time_point{} + 1h;
	REQUIRE(requests.Open(Op::kScrap, OTHER, BENCH, t0));
	REQUIRE(requests.Open(Op::kBuild, PIECE, BENCH, t0));
	const std::array<std::uint32_t, 2> later{ WIRE, PIECE };  // answered, waiting to be adopted (PIECE also still open)

	AskedView view;
	CHECK(!view.IsAsked(OTHER));
	CHECK(!view.HandsOver());
	view.Set(requests, later, false);
	CHECK(view.IsAsked(OTHER));
	CHECK(view.IsAsked(PIECE));
	CHECK(view.IsAsked(WIRE));
	CHECK(!view.IsAsked(0));
	CHECK(!view.IsAsked(BENCH));
	CHECK(view.Op(OTHER) == std::optional<std::uint8_t>{ Op::kScrap });
	CHECK(view.Op(PIECE) == std::optional<std::uint8_t>{ Op::kBuild });  // its open request's op, not the adoption's none
	CHECK(!view.Op(WIRE).has_value());
	CHECK(!view.Op(BENCH).has_value());

	// the Scrap and Store keys: a copy asked of is pending; a piece of ours only while pieces are handed over
	CHECK(view.PendingFor(true, OTHER));
	CHECK(!view.PendingFor(false, PIECE));
	CHECK(!view.PendingFor(true, BENCH));
	view.Set(requests, later, true);
	CHECK(view.HandsOver());
	CHECK(view.PendingFor(false, PIECE));
	CHECK(view.PendingFor(false, WIRE));
	CHECK(!view.PendingFor(false, BENCH));

	// a key's mark: pending at once, its op said; the next Set from the requests forgets it
	constexpr std::uint32_t MARKED = 0xFF001004;
	view.Mark(MARKED, Op::kRepair);
	view.Mark(0, Op::kRepair);
	CHECK(view.IsAsked(MARKED));
	CHECK(!view.IsAsked(0));
	CHECK(view.Op(MARKED) == std::optional<std::uint8_t>{ Op::kRepair });
	view.Mark(OTHER, Op::kMove);  // the latest mark wins
	CHECK(view.Op(OTHER) == std::optional<std::uint8_t>{ Op::kMove });
	view.Set(requests, {}, true);
	CHECK(!view.IsAsked(MARKED));
	CHECK(!view.IsAsked(WIRE));
	CHECK(view.Op(OTHER) == std::optional<std::uint8_t>{ Op::kScrap });

	// what the grids name, as last set
	CHECK(!view.GridNames(PIECE));
	view.SetGridNamed({ PIECE, WIRE });
	CHECK(view.GridNames(PIECE));
	CHECK(view.GridNames(WIRE));
	CHECK(!view.GridNames(OTHER));
	view.Set(requests, {}, false);  // Set leaves the grids' names alone
	CHECK(view.GridNames(PIECE));
}

TEST("shared workshop: a settler's job, supply line or move waiting is no piece of the keys' (Command on the settler goes on)")
{
	Requests                requests;
	const auto              t0 = Clock::time_point{} + 1h;
	constexpr std::uint32_t SETTLER = 0x0001CA7D;
	constexpr std::uint32_t SPAWNED = 0xFF000A01;
	constexpr std::uint32_t MOVED = 0xFF000A02;
	REQUIRE(requests.Open(Op::kAssign, SETTLER, BENCH, t0));
	REQUIRE(requests.Open(Op::kSupplyLine, SPAWNED, BENCH, t0));
	REQUIRE(requests.Open(Op::kTransfer, MOVED, BENCH, t0));
	REQUIRE(requests.Open(Op::kScrap, OTHER, BENCH, t0));
	CHECK(requests.IsPending(SETTLER));  // (the requests still hold them: a second job or pick is refused where it is given)
	AskedView view;
	view.Set(requests, {}, true);
	for (const auto settler : { SETTLER, SPAWNED, MOVED }) {
		CHECK(!view.IsAsked(settler));
		CHECK(!view.Op(settler).has_value());
		CHECK(!view.PendingFor(false, settler));
		CHECK(!view.PendingFor(true, settler));
	}
	CHECK(view.IsAsked(OTHER));
}

TEST("shared workshop: no more than MAX_PENDING requests wait at once")
{
	Requests requests{ 0 };  // numbered from 1
	for (std::size_t i = 0; i < MAX_PENDING; ++i) {
		CHECK(requests.Open(Op::kBuild, 0xFF002000 + static_cast<std::uint32_t>(i), BENCH, {}));
	}
	CHECK(!requests.Open(Op::kBuild, PIECE, BENCH, {}));
	CHECK(requests.Take(1));
	CHECK(requests.Open(Op::kBuild, PIECE, BENCH, {}));
}

TEST("shared workshop: the answer's verdict: a build applied is adopted, refused is kept as our own (and a settlement not the host's is remembered); a wire is nothing either way, with its notice")
{
	const auto built = Judge(Op::kBuild, Why::kApplied);
	CHECK(built.outcome == Outcome::kAdopt);
	CHECK(!built.benchNotOwned);
	CHECK(std::string{ built.notice } == "workshop.shared.built");

	const auto notOwned = Judge(Op::kBuild, Why::kNotHostOwned);
	CHECK(notOwned.outcome == Outcome::kKeepOwn);
	CHECK(notOwned.benchNotOwned);
	CHECK(std::string{ notOwned.notice } == "workshop.shared.not_owned");

	for (const auto why : { Why::kBenchNotLoaded, Why::kHostBusy, Why::kHostAway, Why::kOff, Why::kNotWorkshopItem, Why::kOverBudget, Why::kOutOfReach, Why::kFailed, Why::kNoAnswer, Why::kBenchUnopened }) {
		const auto verdict = Judge(Op::kBuild, why);
		CHECK(verdict.outcome == Outcome::kKeepOwn);
		CHECK(!verdict.benchNotOwned);
		CHECK(verdict.notice != nullptr);
	}
	CHECK(std::string{ Judge(Op::kBuild, Why::kBenchNotLoaded).notice } == "workshop.shared.host_away");
	CHECK(std::string{ Judge(Op::kBuild, Why::kHostBusy).notice } == "workshop.shared.host_busy");
	CHECK(std::string{ Judge(Op::kBuild, Why::kHostAway).notice } == "workshop.shared.no_host");
	CHECK(std::string{ Judge(Op::kBuild, Why::kFailed).notice } == "workshop.shared.refused");
	CHECK(std::string{ Judge(Op::kBuild, Why::kNoAnswer).notice } == "workshop.shared.no_answer");  // no answer in time: not "no host"
	CHECK(std::string{ Judge(Op::kBuild, Why::kBenchUnopened).notice } == "workshop.shared.bench_unopened");

	// What the host's game lacks: a build stays the friend's own, and a wire, a scrap or a store does nothing.
	const auto lacked = Judge(Op::kBuild, Why::kNoSuchForm);
	CHECK(lacked.outcome == Outcome::kKeepOwn);
	CHECK(!lacked.benchNotOwned);
	CHECK(std::string{ lacked.notice } == "workshop.shared.no_form");
	for (const auto op : { Op::kWire, Op::kScrap, Op::kStore }) {
		const auto other = Judge(op, Why::kNoSuchForm);
		CHECK(other.outcome == Outcome::kNothing);
		CHECK(std::string{ other.notice } == NO_FORM_HERE);
	}

	const auto wired = Judge(Op::kWire, Why::kApplied);
	CHECK(wired.outcome == Outcome::kNothing);
	CHECK(std::string{ wired.notice } == "workshop.shared.wired");
	const auto noPiece = Judge(Op::kWire, Why::kNoSuchPiece);
	CHECK(noPiece.outcome == Outcome::kNothing);
	CHECK(!noPiece.benchNotOwned);
	CHECK(std::string{ noPiece.notice } == "workshop.shared.wire_no_piece");
	const auto wireNotOwned = Judge(Op::kWire, Why::kNotHostOwned);
	CHECK(wireNotOwned.outcome == Outcome::kNothing);
	CHECK(wireNotOwned.benchNotOwned);
	CHECK(std::string{ wireNotOwned.notice } == "workshop.shared.wire_refused");
	// A second wire between two pieces the host's grid joins, and an end that takes no wire: said as such (a friend told
	// "couldn't be strung" strung the same wire again and again), never as the build's "the piece is your own".
	const std::pair<Why, std::string_view> WIRE_NOTICES[] = { { Why::kAlreadyWired, "workshop.shared.wire_already" }, { Why::kNotWireEnd, "workshop.shared.wire_no_end" },
		{ Why::kPieceBusy, "workshop.shared.piece_busy" },
		{ Why::kFailed, "workshop.shared.wire_refused" }, { Why::kBenchNotLoaded, "workshop.shared.wire_refused" } };
	for (const auto& [why, notice] : WIRE_NOTICES) {
		const auto verdict = Judge(Op::kWire, why);
		CHECK(verdict.outcome == Outcome::kNothing);
		CHECK(!verdict.benchNotOwned);
		CHECK(std::string_view{ verdict.notice } == notice);
	}
}

TEST("shared workshop: a scrap's verdict is nothing either way: applied without a notice (the engine said scrapped, the host's report takes the copy), refused with one")
{
	const auto scrapped = Judge(Op::kScrap, Why::kApplied);
	CHECK(scrapped.outcome == Outcome::kNothing);
	CHECK(!scrapped.benchNotOwned);
	CHECK(scrapped.notice == nullptr);
	CHECK(std::string{ Judge(Op::kScrap, Why::kNotAllowed).notice } == "workshop.shared.edit_off");
	CHECK(std::string{ Judge(Op::kScrap, Why::kPieceBusy).notice } == "workshop.shared.piece_busy");
	CHECK(std::string{ Judge(Op::kScrap, Why::kNoSuchPiece).notice } == "workshop.shared.scrap_no_piece");
	for (const auto why : { Why::kNotHostOwned, Why::kBenchNotLoaded, Why::kBenchUnopened, Why::kHostAway, Why::kOff, Why::kFailed, Why::kNoAnswer, Why::kOverBudget }) {
		const auto verdict = Judge(Op::kScrap, why);
		CHECK(verdict.outcome == Outcome::kNothing);
		CHECK(verdict.benchNotOwned == (why == Why::kNotHostOwned));
		CHECK(std::string{ verdict.notice } == "workshop.shared.scrap_refused");
	}
}

TEST("shared workshop: the Scrap key on the host's copy asks the host when the host allows it and no scrap of it waits; the engine's own otherwise")
{
	CHECK(OnScrapKey(false, true, false, false) == ScrapKey::kEngine);
	CHECK(OnScrapKey(false, false, true, false) == ScrapKey::kEngine);  // our own piece (a wire too): the host's setting is no concern of ours
	// Our own piece, its build still asked of the host: never scrapped here meanwhile (the host's game builds its own, which
	// comes back as a copy: the scrap would pay for a piece that still stands), whatever the host's setting, wire or not.
	CHECK(OnScrapKey(false, true, false, true) == ScrapKey::kRefuseOwnPending);
	CHECK(OnScrapKey(false, false, false, true) == ScrapKey::kRefuseOwnPending);
	CHECK(OnScrapKey(false, true, true, true) == ScrapKey::kRefuseOwnPending);
	CHECK(OnScrapKey(false, false, true, true) == ScrapKey::kRefuseOwnPending);
	CHECK(OnScrapKey(true, true, false, false) == ScrapKey::kAsk);
	CHECK(OnScrapKey(true, false, false, false) == ScrapKey::kRefuseEditOff);
	CHECK(OnScrapKey(true, true, false, true) == ScrapKey::kRefusePending);
	CHECK(OnScrapKey(true, false, false, true) == ScrapKey::kRefuseEditOff);  // the rule first: it never changes mid-session
	CHECK(OnScrapKey(true, true, true, false) == ScrapKey::kAskWire);  // the host's wire: asked at the key, no engine confirmation
	CHECK(OnScrapKey(true, true, true, true) == ScrapKey::kRefusePending);
	CHECK(OnScrapKey(true, false, true, false) == ScrapKey::kRefuseEditOff);
}

TEST("shared workshop: the scrap confirmation's Yes judges the reference as it is now: gone is never scrapped, a copy is asked while admitted, else refused; one's own piece goes to the engine")
{
	CHECK(OnScrapAccept(false, false, false) == ScrapAccept::kEngine);
	CHECK(OnScrapAccept(false, true, true) == ScrapAccept::kAsk);
	CHECK(OnScrapAccept(false, false, true) == ScrapAccept::kAsk);        // admitted says copy: asked
	CHECK(OnScrapAccept(false, true, false) == ScrapAccept::kRefuseCopy);  // the host left, the rule off, the bench learned not the host's
	CHECK(OnScrapAccept(true, false, false) == ScrapAccept::kRefuseGone);  // the host's own piece, scrapped for a friend while the confirmation stood
	CHECK(OnScrapAccept(true, true, false) == ScrapAccept::kRefuseGone);   // the friend's copy, taken by the host's scrapped report meanwhile
	CHECK(OnScrapAccept(true, true, true) == ScrapAccept::kRefuseGone);    // gone first, whatever else is true
}

TEST("shared workshop: a wire ends only on a piece with the workshopPowerConnection value or the WorkshopPowerConnection keyword")
{
	CHECK(!TakesWire(0.0f, false));  // a light bulb: neither
	CHECK(TakesWire(1.0f, false));
	CHECK(TakesWire(0.0f, true));  // a construction light: the keyword
	CHECK(TakesWire(1.0f, true));
	CHECK(TakesWire(-1.0f, false));  // the filter tests the value against 0, nothing else
	// The radio beacons (the recruitment beacon 0002A193, Nuka-World's raider radio beacon 01015AA0, both read from the
	// masters) have the keyword and no value, as the construction light: a wire ends on them in the host's game.
	CHECK(TakesWire(0.0f, true));
}

TEST("shared workshop: the grids join two pieces when an edge links them, either way round; a shared grid alone does not")
{
	constexpr std::uint32_t GEN = 0xFF000010, LIGHT = 0xFF000020, PYLON = 0xFF000030, WIRE_REF = 0xFF000040, OTHER_REF = 0xFF000050;
	std::vector<WorkshopPower::Grid> grids(2);
	grids[0].nodes = { GEN, LIGHT, PYLON };
	grids[0].edges = { { GEN, LIGHT, WIRE_REF }, { LIGHT, PYLON, 0 } };
	grids[1].nodes = { OTHER_REF };
	CHECK(Joined(grids, GEN, LIGHT));
	CHECK(Joined(grids, LIGHT, GEN));    // the other way round: the same wire
	CHECK(Joined(grids, PYLON, LIGHT));  // a snap (no wire) joins them too
	CHECK(!Joined(grids, GEN, PYLON));   // one grid, but no edge between them: a wire may go there
	CHECK(!Joined(grids, GEN, OTHER_REF));
	CHECK(!Joined({}, GEN, LIGHT));
}

TEST("shared workshop: what joins two pieces is each edge's connector between them, either way round, each once, a snap's 0 too")
{
	constexpr std::uint32_t GEN = 0xFF000010, BEACON = 0xFF000020, PYLON = 0xFF000030, STRUNG = 0xFF000040, STALE = 0xFF000041, APART = 0xFF000050;
	std::vector<WorkshopPower::Grid> grids(2);
	grids[0].edges = { { GEN, BEACON, STRUNG }, { BEACON, GEN, STRUNG }, { BEACON, PYLON, 0 } };
	grids[1].edges = { { BEACON, GEN, STALE }, { GEN, APART, 0xFF000060 } };
	CHECK((Joining(grids, GEN, BEACON) == std::vector<std::uint32_t>{ STRUNG, STALE }));  // both grids, each connector once, either way round
	CHECK((Joining(grids, BEACON, GEN) == std::vector<std::uint32_t>{ STRUNG, STALE }));
	CHECK((Joining(grids, PYLON, BEACON) == std::vector<std::uint32_t>{ 0 }));  // a snap
	CHECK(Joining(grids, GEN, PYLON).empty());
	CHECK(Joining({}, GEN, BEACON).empty());
	// Joining names something exactly when Joined says they are joined.
	for (const auto& [one, other] : std::vector<std::pair<std::uint32_t, std::uint32_t>>{ { GEN, BEACON }, { PYLON, BEACON }, { GEN, PYLON }, { GEN, APART }, { APART, PYLON } }) {
		CHECK(Joining(grids, one, other).empty() == !Joined(grids, one, other));
	}
}

TEST("shared workshop: a connector between two wired pieces is a snap, gone, no wire, a copy, an undrawn wire or our wire; only our drawn wire is reported again")
{
	CHECK(WhatJoins(0, false, false, false, false, false) == Connector::kSnap);
	CHECK(WhatJoins(WIRE, false, false, false, false, false) == Connector::kGone);  // no reference under the id: a stale edge
	CHECK(WhatJoins(WIRE, true, true, true, false, true) == Connector::kGone);      // deleted or switched off, drawn or not
	CHECK(WhatJoins(WIRE, true, false, false, false, false) == Connector::kNotWire);
	CHECK(WhatJoins(WIRE, true, false, true, true, true) == Connector::kCopy);
	CHECK(WhatJoins(WIRE, true, false, true, false, false) == Connector::kUnshaped);
	CHECK(WhatJoins(WIRE, true, false, true, false, true) == Connector::kWire);
	std::set<std::string> names;
	for (const auto what : { Connector::kSnap, Connector::kGone, Connector::kNotWire, Connector::kCopy, Connector::kUnshaped, Connector::kWire }) {
		CHECK(ReportsAgain(what) == (what == Connector::kWire));
		names.insert(Name(what));
	}
	CHECK(names.size() == 6);
}

TEST("shared workshop: the workbenches the answers taught: refused as not the host's, or the host's; the newest word stands")
{
	Benches benches;
	CHECK(!benches.IsNotOwned(BENCH));
	CHECK(!benches.IsOwned(BENCH));
	benches.NotOwned(BENCH);
	CHECK(benches.IsNotOwned(BENCH));
	benches.Owned(BENCH);
	CHECK(!benches.IsNotOwned(BENCH));
	CHECK(benches.IsOwned(BENCH));
	CHECK(benches.Size() == 1);
	benches.Clear();
	CHECK(benches.Size() == 0);
	CHECK(!benches.IsOwned(BENCH));
}

TEST("shared workshop: a request that can't be sent is answered here as the server answers one, and only a workbench the host's game lacks is not the host's")
{
	constexpr std::uint32_t BASE = 0x02004981;
	Protocol::WorkshopRequest request{ 0, 9, Op::kBuild, BENCH, BASE, { 1.0f, 2.0f, 3.0f }, {}, 1.0f, 0, 0 };
	const auto answer = UnsentAnswer(request, BASE);
	CHECK((answer == Protocol::WorkshopAnswer{ 9, 0, Op::kBuild, Why::kNoSuchForm, BENCH, BASE }));
	CHECK(!LacksBench(answer.why, answer.refId, BENCH));
	CHECK(LacksBench(Why::kNoSuchForm, BENCH, BENCH));
	CHECK(!LacksBench(Why::kNoSuchForm, 0, 0));       // what it lacks isn't known
	CHECK(!LacksBench(Why::kApplied, BENCH, BENCH));  // a piece made, not one lacked
}

TEST("shared workshop: a piece the plugins placed is the runner's at a friend's settlement, so no wire to it is asked of the host")
{
	constexpr std::uint32_t HOSTS = 1, FRIENDS = 2;
	CHECK(OwnerOfPlaced(0, HOSTS) == HOSTS);
	CHECK(OwnerOfPlaced(FRIENDS, HOSTS) == FRIENDS);
	CHECK(OwnerOfPlaced(FRIENDS, 0) == FRIENDS);  // a dedicated server has no host's game
	// As TakeWire judges it: a request only with both ends the host's.
	const auto wire = [&](std::uint32_t a_runner, std::uint32_t a_copyOf) {
		const auto placed = OwnerOfPlaced(a_runner, HOSTS);
		return KindOfWire(WireEnd::kCopy, WireEnd::kPlaced, a_copyOf == placed && a_copyOf == HOSTS);
	};
	CHECK(wire(0, HOSTS) == WireKind::kRequest);
	CHECK(wire(FRIENDS, HOSTS) == WireKind::kMixed);
	CHECK(wire(FRIENDS, FRIENDS) == WireKind::kMixed);  // the runner's own: not asked of the host either
}

TEST("shared workshop: a wire is ours with both ends ours, a request with both ends one builder's copies, and mixed otherwise")
{
	CHECK(KindOfWire(WireEnd::kOurs, WireEnd::kOurs, false) == WireKind::kOwn);
	CHECK(KindOfWire(WireEnd::kCopy, WireEnd::kCopy, true) == WireKind::kRequest);
	CHECK(KindOfWire(WireEnd::kCopy, WireEnd::kCopy, false) == WireKind::kMixed);  // two friends' copies: no one game holds both
	CHECK(KindOfWire(WireEnd::kCopy, WireEnd::kOurs, false) == WireKind::kMixed);
	CHECK(KindOfWire(WireEnd::kOurs, WireEnd::kCopy, false) == WireKind::kMixed);
	// A waiting end: taken off, never left as ours, whoever has the other end; to one that is ours for good it is mixed.
	for (const bool same : { false, true }) {
		CHECK(KindOfWire(WireEnd::kWaits, WireEnd::kWaits, same) == WireKind::kWaits);
		CHECK(KindOfWire(WireEnd::kWaits, WireEnd::kCopy, same) == WireKind::kWaits);
		CHECK(KindOfWire(WireEnd::kCopy, WireEnd::kWaits, same) == WireKind::kWaits);
		CHECK(KindOfWire(WireEnd::kWaits, WireEnd::kOurs, same) == WireKind::kMixed);
		CHECK(KindOfWire(WireEnd::kOurs, WireEnd::kWaits, same) == WireKind::kMixed);
		CHECK(KindOfWire(WireEnd::kPlaced, WireEnd::kWaits, same) == WireKind::kWaits);
		CHECK(KindOfWire(WireEnd::kPlaced, WireEnd::kOurs, same) == WireKind::kOwn);  // a piece of our own for good: ours, as before
		CHECK(KindOfWire(WireEnd::kOurs, WireEnd::kPlaced, same) == WireKind::kOwn);
	}
	// What the plugins placed at the host's settlement (the Castle's transmitter) is the host's: asked of the host.
	CHECK(KindOfWire(WireEnd::kCopy, WireEnd::kPlaced, true) == WireKind::kRequest);
	CHECK(KindOfWire(WireEnd::kPlaced, WireEnd::kCopy, true) == WireKind::kRequest);
	CHECK(KindOfWire(WireEnd::kPlaced, WireEnd::kPlaced, true) == WireKind::kRequest);
	CHECK(KindOfWire(WireEnd::kCopy, WireEnd::kPlaced, false) == WireKind::kMixed);  // another friend's copy
}

TEST("shared workshop: the host's game refuses in the order it looks: the settlement, the host being there, then the object or the wire's ends")
{
	Facts facts;
	CHECK(Refusal(Op::kBuild, facts) == Why::kNotHostOwned);
	facts.benchKnown = true;
	CHECK(Refusal(Op::kBuild, facts) == Why::kNotHostOwned);
	facts.hostOwned = true;
	CHECK(Refusal(Op::kBuild, facts) == Why::kBenchNotLoaded);
	facts.benchLoaded = true;
	CHECK(Refusal(Op::kBuild, facts) == Why::kBenchUnopened);  // no workshop data yet: the host opens the workshop once
	CHECK(Refusal(Op::kWire, facts) == Why::kBenchUnopened);
	facts.benchOpened = true;
	CHECK(Refusal(Op::kBuild, facts) == Why::kNotWorkshopItem);
	facts.objectKnown = true;
	CHECK(Refusal(Op::kBuild, facts) == Why::kNotWorkshopItem);
	facts.buildable = true;
	CHECK(Refusal(Op::kBuild, facts) == Why::kOutOfReach);
	facts.inReach = true;
	CHECK(!Refusal(Op::kBuild, facts));

	CHECK(Refusal(Op::kWire, facts) == Why::kNoSuchPiece);
	facts.endsKnown = true;
	CHECK(Refusal(Op::kWire, facts) == Why::kNoSuchPiece);
	facts.endsAtBench = true;
	CHECK(Refusal(Op::kWire, facts) == Why::kNotWireEnd);  // an end no wire can end on (a light bulb): workshop mode never strings it
	facts.alreadyWired = true;
	CHECK(Refusal(Op::kWire, facts) == Why::kNotWireEnd);  // the end rule first
	facts.endsTakeWire = true;
	CHECK(Refusal(Op::kWire, facts) == Why::kAlreadyWired);  // a second wire between the same two ends
	facts.alreadyWired = false;
	facts.targetHeld = true;
	CHECK(Refusal(Op::kWire, facts) == Why::kPieceBusy);  // the host carries one of the ends
	facts.targetHeld = false;
	CHECK(!Refusal(Op::kWire, facts));
	CHECK(!Refusal(Op::kBuild, facts));  // a build asks nothing of the wire facts
	facts.endsAtBench = false;
	CHECK(Refusal(Op::kWire, facts) == Why::kNoSuchPiece);
	facts.endsAtBench = true;
	facts.hostOwned = false;
	CHECK(Refusal(Op::kWire, facts) == Why::kNotHostOwned);
}

TEST("shared workshop: a scrap is refused in order: the settlement and the host being there as for a build, then the host's setting, its workshop mode elsewhere, the piece, the engine's scrap test, its 3D, and the host's hands")
{
	Facts facts;
	facts.benchKnown = true;
	facts.hostOwned = true;
	facts.benchLoaded = true;
	CHECK(Refusal(Op::kScrap, facts) == Why::kBenchUnopened);
	facts.benchOpened = true;
	CHECK(Refusal(Op::kScrap, facts) == Why::kNotAllowed);  // the host's bSharedWorkshopEdit off: nothing else is looked at
	facts.targetKnown = true;
	facts.targetAtBench = true;
	facts.targetScrappable = true;
	facts.targetLoaded = true;
	CHECK(Refusal(Op::kScrap, facts) == Why::kNotAllowed);
	facts.editAllowed = true;
	CHECK(!Refusal(Op::kScrap, facts));
	facts.inWorkshopMode = true;
	CHECK(!Refusal(Op::kScrap, facts));  // the host in workshop mode at this very workbench: the engine's scrap fills its list from the right bench
	facts.otherBenchOpen = true;
	CHECK(Refusal(Op::kScrap, facts) == Why::kHostBusy);  // ...at another workbench: refused outright (its list would show this one's stock)
	facts.otherBenchOpen = false;
	facts.inWorkshopMode = false;
	facts.targetHeld = true;
	CHECK(Refusal(Op::kScrap, facts) == Why::kPieceBusy);
	facts.targetHeld = false;
	facts.targetLoaded = false;
	CHECK(Refusal(Op::kScrap, facts) == Why::kBenchNotLoaded);  // the piece's 3D not in: its grid would keep naming a deleted reference
	facts.targetLoaded = true;
	facts.targetScrappable = false;
	CHECK(Refusal(Op::kScrap, facts) == Why::kNotWorkshopItem);  // a settler, a companion, the scrap-block keyword: the engine's own test says no
	facts.targetScrappable = true;
	facts.targetAtBench = false;
	CHECK(Refusal(Op::kScrap, facts) == Why::kNoSuchPiece);  // another settlement's piece, a copy, a wire, or the workbench itself
	facts.targetAtBench = true;
	facts.targetKnown = false;
	CHECK(Refusal(Op::kScrap, facts) == Why::kNoSuchPiece);
	facts.targetKnown = true;
	facts.hostOwned = false;
	CHECK(Refusal(Op::kScrap, facts) == Why::kNotHostOwned);
	CHECK(!Refusal(Op::kBuild, Facts{ .benchKnown = true, .hostOwned = true, .benchLoaded = true, .benchOpened = true, .objectKnown = true, .buildable = true, .inReach = true }));  // a build asks nothing of the scrap facts
}

TEST("shared workshop: the host's scrap for a friend is the engine's one call inside the bench and budget scopes")
{
	CHECK(SCRAP_STEPS.size() == 3);
	CHECK(SCRAP_STEPS.front() == ScrapStep::kBench);
	CHECK(SCRAP_STEPS.back() == ScrapStep::kScrap);
	CHECK(std::ranges::find(SCRAP_STEPS, ScrapStep::kBudget) < std::ranges::find(SCRAP_STEPS, ScrapStep::kScrap));
	for (const auto step : SCRAP_STEPS) {
		CHECK(std::string{ Name(step) } != "?");
	}
}

TEST("shared workshop: a store's pending piece is our copy, as a scrap's: pending (not asked twice, not grabbed), never dropped before a save, and its op is known")
{
	Requests   requests;
	const auto t0 = Clock::time_point{} + 1h;
	const auto store = requests.Open(Op::kStore, OTHER, BENCH, t0);
	const auto scrap = requests.Open(Op::kScrap, WIRE, BENCH, t0);
	const auto build = requests.Open(Op::kBuild, PIECE, BENCH, t0);
	REQUIRE(store && scrap && build);
	CHECK(requests.IsPending(OTHER));
	CHECK(requests.PendingOp(OTHER) == Op::kStore);
	CHECK(requests.PendingOp(WIRE) == Op::kScrap);
	CHECK(requests.PendingOp(PIECE) == Op::kBuild);
	CHECK(!requests.PendingOp(0));
	CHECK(!requests.PendingOp(0xFF009999));
	CHECK(requests.Pieces() == std::vector<std::uint32_t>{ PIECE });  // the copies are not ours to delete
	CHECK(requests.Builds().size() == 1);
	CHECK(requests.DropBuilds().size() == 1);
	CHECK(requests.IsPending(OTHER));  // the store still waits, its copy untouched
	CHECK(requests.Waiting() == 2);
	const auto answered = requests.Take(*store);
	REQUIRE(answered);
	CHECK(answered->op == Op::kStore);
	CHECK(answered->piece == OTHER);
	CHECK(!requests.IsPending(OTHER));
	CHECK(!requests.PendingOp(OTHER));
	// The notice for a key on a copy something is asked of: what is asked of it.
	CHECK(std::string{ PendingNotice(Op::kStore) } == "workshop.shared.store_pending");
	CHECK(std::string{ PendingNotice(Op::kScrap) } == "workshop.shared.scrap_pending");
}

TEST("shared workshop: a store's verdict is nothing either way, as a scrap's: applied without a notice, refused with the store's own")
{
	const auto stored = Judge(Op::kStore, Why::kApplied);
	CHECK(stored.outcome == Outcome::kNothing);
	CHECK(!stored.benchNotOwned);
	CHECK(stored.notice == nullptr);
	// The engine's store sound is the friend's to hear once the host's game stored the piece (the engine's own call, which
	// plays it, is skipped for a copy): with the applied answer only, and for a store only.
	REQUIRE(stored.sound != nullptr);
	CHECK(std::string{ stored.sound } == "UIWorkshopModeItemStore");
	for (const auto op : { Op::kBuild, Op::kWire, Op::kScrap }) {
		CHECK(Judge(op, Why::kApplied).sound == nullptr);
	}
	for (const auto why : { Why::kNotAllowed, Why::kPieceBusy, Why::kNoSuchPiece, Why::kNotHostOwned, Why::kHostAway, Why::kOff, Why::kFailed, Why::kNoAnswer, Why::kHostBusy }) {
		CHECK(Judge(Op::kStore, why).sound == nullptr);
	}
	CHECK(std::string{ Judge(Op::kStore, Why::kNotAllowed).notice } == "workshop.shared.edit_off");
	CHECK(std::string{ Judge(Op::kStore, Why::kPieceBusy).notice } == "workshop.shared.piece_busy");
	CHECK(std::string{ Judge(Op::kStore, Why::kNoSuchPiece).notice } == "workshop.shared.store_no_piece");
	for (const auto why : { Why::kNotHostOwned, Why::kBenchNotLoaded, Why::kBenchUnopened, Why::kHostAway, Why::kOff, Why::kFailed, Why::kNoAnswer, Why::kOverBudget, Why::kHostBusy, Why::kNotWorkshopItem }) {
		const auto verdict = Judge(Op::kStore, why);
		CHECK(verdict.outcome == Outcome::kNothing);
		CHECK(verdict.benchNotOwned == (why == Why::kNotHostOwned));
		CHECK(std::string{ verdict.notice } == "workshop.shared.store_refused");
	}
	CHECK(std::string{ Judge(Op::kScrap, Why::kNoSuchPiece).notice } == "workshop.shared.scrap_no_piece");  // the scrap's own stay its own
}

TEST("shared workshop: the Store key on the host's copy decides as the Scrap key does")
{
	for (const bool copy : { false, true }) {
		for (const bool allowed : { false, true }) {
			for (const bool wire : { false, true }) {
				for (const bool pending : { false, true }) {
					CHECK(OnStoreKey(copy, allowed, wire, pending) == OnScrapKey(copy, allowed, wire, pending));
				}
			}
		}
	}
	CHECK(OnStoreKey(true, true, false, false) == ScrapKey::kAsk);
	CHECK(OnStoreKey(true, false, false, false) == ScrapKey::kRefuseEditOff);
	CHECK(OnStoreKey(true, true, true, false) == ScrapKey::kAskWire);
	CHECK(OnStoreKey(true, true, false, true) == ScrapKey::kRefusePending);
	CHECK(OnStoreKey(false, false, true, false) == ScrapKey::kEngine);
	CHECK(OnStoreKey(false, true, false, false) == ScrapKey::kEngine);
	// Our own piece, its build still asked of the host: never stored here meanwhile (it would sit in our stored list while
	// the host's game builds its own).
	CHECK(OnStoreKey(false, true, false, true) == ScrapKey::kRefuseOwnPending);
	CHECK(OnStoreKey(false, false, true, true) == ScrapKey::kRefuseOwnPending);
	// The box's Yes is judged as the scrap confirmation's: gone first, then a copy asked while admitted, else the engine.
	CHECK(OnScrapAccept(true, true, true) == ScrapAccept::kRefuseGone);
	CHECK(OnScrapAccept(false, true, false) == ScrapAccept::kRefuseCopy);
	CHECK(OnScrapAccept(false, false, false) == ScrapAccept::kEngine);
}

TEST("shared workshop: a store is refused in order: the settlement and the host being there, the host's setting, its workshop mode elsewhere, the piece, the engine's own store test, its 3D, and the host's hands")
{
	Facts facts;
	facts.benchKnown = true;
	facts.hostOwned = true;
	facts.benchLoaded = true;
	CHECK(Refusal(Op::kStore, facts) == Why::kBenchUnopened);
	facts.benchOpened = true;
	CHECK(Refusal(Op::kStore, facts) == Why::kNotAllowed);  // the host's bSharedWorkshopEdit off: nothing else is looked at
	facts.editAllowed = true;
	facts.otherBenchOpen = true;
	CHECK(Refusal(Op::kStore, facts) == Why::kHostBusy);  // the engine's store would fill the host's workshop menu's list from this bench
	facts.otherBenchOpen = false;
	CHECK(Refusal(Op::kStore, facts) == Why::kNoSuchPiece);
	facts.targetKnown = true;
	facts.targetAtBench = true;
	CHECK(Refusal(Op::kStore, facts) == Why::kNotWorkshopItem);  // the engine's own store test refused it (a settler, a companion)
	facts.targetStorable = true;
	CHECK(Refusal(Op::kStore, facts) == Why::kBenchNotLoaded);  // its 3D not in: its grid would keep naming a deleted reference
	facts.targetLoaded = true;
	CHECK(!Refusal(Op::kStore, facts));
	facts.targetScrappable = false;  // the scrap's own test is no concern of a store's
	CHECK(!Refusal(Op::kStore, facts));
	facts.targetHeld = true;
	CHECK(Refusal(Op::kStore, facts) == Why::kPieceBusy);
	facts.targetHeld = false;
	facts.inWorkshopMode = true;  // the host in workshop mode at this very bench: no concern of a store's
	CHECK(!Refusal(Op::kStore, facts));
	facts.targetAtBench = false;
	CHECK(Refusal(Op::kStore, facts) == Why::kNoSuchPiece);
	facts.targetAtBench = true;
	facts.targetKnown = false;
	CHECK(Refusal(Op::kStore, facts) == Why::kNoSuchPiece);
	facts.targetKnown = true;
	facts.hostOwned = false;
	CHECK(Refusal(Op::kStore, facts) == Why::kNotHostOwned);
	facts.hostOwned = true;
	facts.benchLoaded = false;
	CHECK(Refusal(Op::kStore, facts) == Why::kBenchNotLoaded);
	// A scrap asks nothing of the store's own test (and a store nothing of the scrap's); the rest they share.
	facts.benchLoaded = true;
	facts.targetStorable = false;
	facts.targetScrappable = true;
	CHECK(!Refusal(Op::kScrap, facts));
	facts.otherBenchOpen = true;
	CHECK(Refusal(Op::kScrap, facts) == Why::kHostBusy);
	CHECK(Refusal(Op::kStore, facts) == Why::kHostBusy);
}

TEST("shared workshop: the host's store for a friend is the engine's one call inside the bench and budget scopes, as the scrap")
{
	CHECK(STORE_STEPS.size() == 4);
	CHECK(STORE_STEPS.front() == StoreStep::kBench);
	CHECK(STORE_STEPS.back() == StoreStep::kStore);
	CHECK(std::ranges::find(STORE_STEPS, StoreStep::kBudget) < std::ranges::find(STORE_STEPS, StoreStep::kStore));
	// A terminal's holotape is taken out before the terminal is stored, as the engine's own store does: after it there is
	// no terminal to take it from, and the tape is lost.
	CHECK(std::ranges::find(STORE_STEPS, StoreStep::kHolotape) < std::ranges::find(STORE_STEPS, StoreStep::kStore));
	CHECK(std::string{ Name(StoreStep::kHolotape) } == "holotape");
	for (const auto step : STORE_STEPS) {
		CHECK(std::string{ Name(step) } != "?");
	}
	CHECK(std::string{ Name(StoreStep::kStore) } == "store");
}

TEST("shared workshop: a piece is finished once its 3D is there (nothing of the host's workshop mode holds it off); one whose 3D never comes is refused")
{
	CHECK(Ready(true, 0s) == Readiness::kReady);
	CHECK(Ready(true, MODEL_WAIT) == Readiness::kReady);
	CHECK(Ready(false, 0s) == Readiness::kWait);
	CHECK(Ready(false, MODEL_WAIT - 1ms) == Readiness::kWait);
	CHECK(Ready(false, MODEL_WAIT) == Readiness::kNoModel);
}

TEST("shared workshop: the finish runs the engine's eleven placement steps in the engine's order, the workbench set for every one, and restored even when a step throws")
{
	FakeEngine engine;
	CHECK(Finish(engine) == 11);
	CHECK(engine.done == std::vector<Step>(FINISH_STEPS.begin(), FINISH_STEPS.end()));
	CHECK(engine.benchWasSetForEach);
	CHECK(!engine.benchSet);
	// The order the engine's own Workshop::PlaceCurrentReference has (docs/DESIGN.md "Shared workshop"): linked first (the
	// navmesh and the wireless steps ask IsWorkshopItem), the event last (Papyrus and our report see a finished piece).
	CHECK(FINISH_STEPS.front() == Step::kLink);
	CHECK(FINISH_STEPS.back() == Step::kEvent);
	CHECK(std::ranges::find(FINISH_STEPS, Step::kStatic) < std::ranges::find(FINISH_STEPS, Step::kSnap));
	CHECK(std::ranges::find(FINISH_STEPS, Step::kSnap) < std::ranges::find(FINISH_STEPS, Step::kAddItem));
	CHECK(std::ranges::find(FINISH_STEPS, Step::kPower) < std::ranges::find(FINISH_STEPS, Step::kResources));
	for (const auto step : FINISH_STEPS) {
		CHECK(std::string{ Name(step) } != "?");
	}

	FakeEngine throwing;
	throwing.throwAt = Step::kSnap;
	bool threw = false;
	try {
		Finish(throwing);
	} catch (const std::runtime_error&) {
		threw = true;
	}
	CHECK(threw);
	CHECK(throwing.done.size() == 4);
	CHECK(!throwing.benchSet);
}

namespace
{
	// The host's grid as StringWire drives it, outside workshop mode (1.11.240): the connection merges the generator's grid
	// with the light's and evaluates it (the light powered). UpdateMovingWirelessItem on a wired end no radiator reaches
	// (kEndWireless) takes it out of the powered set and fires its PowerOff; the wired edge stays. The engine makes that call
	// too, after its own connection, but in workshop mode, where a wired light still ends up lit; nothing powers it again on
	// this path, so the light stays dark (seen on the rig). The fake encodes that reading: it guards the order, not the engine.
	struct FakeWireEngine
	{
		std::vector<WireStep> done;
		bool                  benchSet = false;
		bool                  benchWasSetForEach = true;
		bool                  splined = false;
		bool                  connected = false;
		bool                  lightPowered = false;
		// The far end a pylon (it radiates, takes no power), with a light in its range on no grid (placed after the pylon stood
		// on an unpowered grid with another receiver: the engine didn't connect it then). Only the radiator half of the
		// wireless update connects it: once on the generator's grid (after the connection), it is powered.
		bool                  radiatorEnd = false;
		bool                  strayGathered = false;
		bool                  strayPowered = false;

		struct Scope
		{
			FakeWireEngine& engine;
			explicit Scope(FakeWireEngine& a_engine) :
				engine(a_engine)
			{
				engine.benchSet = true;
			}
			~Scope() { engine.benchSet = false; }
		};

		Scope Bench() { return Scope{ *this }; }

		void Do(WireStep a_step)
		{
			benchWasSetForEach = benchWasSetForEach && benchSet;
			done.push_back(a_step);
			switch (a_step) {
			case WireStep::kSpline:
				splined = true;
				break;
			case WireStep::kConnect:
				connected = splined;
				lightPowered = connected;
				strayPowered = strayGathered && connected;  // the merge evaluates what the pylon reaches
				break;
			case WireStep::kRadiatorWireless:
				if (GathersReceivers(radiatorEnd, false)) {
					strayGathered = true;
					strayPowered = connected;  // on the generator's grid already, or not yet
				}
				break;
			case WireStep::kEndWireless:
				lightPowered = false;  // out of the powered set, PowerOff fired; the edge stays
				break;
			default:
				break;
			}
		}

		// The steps in this order, as StringWire runs WIRE_STEPS.
		void Run(std::span<const WireStep> a_steps)
		{
			[[maybe_unused]] const auto scope = Bench();
			for (const auto step : a_steps) {
				Do(step);
			}
		}
	};
}

TEST("shared workshop: a wire nobody gave a thickness is drawn as thick as any other, and any other keeps its own")
{
	CHECK(WireThickness(UNSET_WIRE_THICKNESS) == WIRE_THICKNESS);
	CHECK(WireThickness(WIRE_THICKNESS) == WIRE_THICKNESS);
	CHECK(WireThickness(2.0f) == 2.0f);
	CHECK(WireThickness(9.5f) == 9.5f);
	CHECK(WireThickness(Protocol::WireShape{}.thickness) == WIRE_THICKNESS);
}

TEST("shared workshop: the host strings a friend's wire with the connection last to decide its ends' power, so the light it wires stays powered")
{
	FakeWireEngine engine;
	CHECK(StringWire(engine) == WIRE_STEPS.size());
	CHECK(engine.done == std::vector<WireStep>(WIRE_STEPS.begin(), WIRE_STEPS.end()));
	CHECK(engine.benchWasSetForEach);
	CHECK(!engine.benchSet);
	CHECK(engine.connected);
	CHECK(engine.lightPowered);
	CHECK(KeepsEndPower(WIRE_STEPS));
	CHECK(std::ranges::find(WIRE_STEPS, WireStep::kEndWireless) == WIRE_STEPS.end());
	CHECK(WIRE_STEPS.front() == WireStep::kLink);
	CHECK(WIRE_STEPS.back() == WireStep::kEvent);
	for (const auto step : WIRE_STEPS) {
		CHECK(std::string{ Name(step) } != "?");
		CHECK(!DecidesEndPower(step));
	}

	// The first version's order, the engine's own in workshop mode: both ends' wireless state updated after the connection.
	// Outside workshop mode nothing powers the light again: it went dark on the rig, with its edge still in the grid. Don't
	// add kEndWireless back to WIRE_STEPS for parity with the engine.
	constexpr std::array<WireStep, 10> FIRST{ WireStep::kLink, WireStep::kSpline, WireStep::kConnect, WireStep::kCount, WireStep::kRebuild, WireStep::kStatic,
		WireStep::kEndWireless, WireStep::kEndWireless, WireStep::kResources, WireStep::kEvent };
	CHECK(!KeepsEndPower(FIRST));
	FakeWireEngine first;
	first.Run(FIRST);
	CHECK(!first.lightPowered);
	CHECK(first.connected);  // the wired edge stays; only the light's power is lost

	// Other orders that can't keep it: no connection, the connection before the spline or twice, the totals or the event
	// before the connection.
	constexpr std::array<WireStep, 3> UNCONNECTED{ WireStep::kLink, WireStep::kSpline, WireStep::kEvent };
	constexpr std::array<WireStep, 3> BEFORE_SPLINE{ WireStep::kLink, WireStep::kConnect, WireStep::kSpline };
	constexpr std::array<WireStep, 3> TWICE{ WireStep::kSpline, WireStep::kConnect, WireStep::kConnect };
	constexpr std::array<WireStep, 3> EVENT_FIRST{ WireStep::kSpline, WireStep::kEvent, WireStep::kConnect };
	constexpr std::array<WireStep, 3> TOTALS_FIRST{ WireStep::kSpline, WireStep::kResources, WireStep::kConnect };
	CHECK(!KeepsEndPower(UNCONNECTED));
	CHECK(!KeepsEndPower(BEFORE_SPLINE));
	CHECK(!KeepsEndPower(TWICE));
	CHECK(!KeepsEndPower(EVENT_FIRST));
	CHECK(!KeepsEndPower(TOTALS_FIRST));
	// An end's wireless state updated before the connection is undone by it (the connection decides last): kept.
	constexpr std::array<WireStep, 3> WIRELESS_FIRST{ WireStep::kSpline, WireStep::kEndWireless, WireStep::kConnect };
	CHECK(KeepsEndPower(WIRELESS_FIRST));
	// The radiators' step decides nothing of an end's own power, and comes after the connection.
	CHECK(!DecidesEndPower(WireStep::kRadiatorWireless));
	constexpr std::array<WireStep, 3> RADIATORS_FIRST{ WireStep::kSpline, WireStep::kRadiatorWireless, WireStep::kConnect };
	CHECK(!KeepsEndPower(RADIATORS_FIRST));
}

TEST("shared workshop: the host's wire for a friend is shaped between its ends by the workshop's own shaping, after its ends are linked and before its 3D is rebuilt or it is made static")
{
	CHECK(ShapesBetweenEnds(WIRE_STEPS));
	CHECK(std::ranges::count(WIRE_STEPS, WireStep::kShape) == 1);
	CHECK(std::string{ Name(WireStep::kShape) } == "shape");
	CHECK(!DecidesEndPower(WireStep::kShape));
	// The order before the shaping (ConnectSpline alone): no shape, so a wire whose 3D loaded first stayed shapeless.
	constexpr std::array<WireStep, 9> UNSHAPED{ WireStep::kLink, WireStep::kSpline, WireStep::kConnect, WireStep::kRadiatorWireless, WireStep::kCount,
		WireStep::kRebuild, WireStep::kStatic, WireStep::kResources, WireStep::kEvent };
	CHECK(!ShapesBetweenEnds(UNSHAPED));
	CHECK(KeepsEndPower(UNSHAPED));  // the shaping decides nothing of the ends' power: the power rule is the same either way
	// Shaped before the ends are known, twice, or after the rebuild or the static step: not the engine's.
	constexpr std::array<WireStep, 3> BEFORE_SPLINE{ WireStep::kShape, WireStep::kSpline, WireStep::kRebuild };
	constexpr std::array<WireStep, 3> TWICE{ WireStep::kSpline, WireStep::kShape, WireStep::kShape };
	constexpr std::array<WireStep, 3> AFTER_REBUILD{ WireStep::kSpline, WireStep::kRebuild, WireStep::kShape };
	constexpr std::array<WireStep, 3> AFTER_STATIC{ WireStep::kSpline, WireStep::kStatic, WireStep::kShape };
	CHECK(!ShapesBetweenEnds(BEFORE_SPLINE));
	CHECK(!ShapesBetweenEnds(TWICE));
	CHECK(!ShapesBetweenEnds(AFTER_REBUILD));
	CHECK(!ShapesBetweenEnds(AFTER_STATIC));
}

TEST("shared workshop: a host's wire for a friend that goes before it was counted takes nothing out of the budget, whoever removes it")
{
	// Counted already: taken out, by us or the engine.
	CHECK(Uncount(false, false) == WireUncount::kRemove);
	CHECK(Uncount(false, true) == WireUncount::kRemove);
	// Never counted: our removal skips Budget::RemoveObject; the engine's (DestroyItem) can't be skipped, so it is counted
	// first at its destroyed event and the removal nets to nothing.
	CHECK(Uncount(true, false) == WireUncount::kSkip);
	CHECK(Uncount(true, true) == WireUncount::kCountFirst);

	// The budget, in step: the wire strung (waiting to be counted), then gone before CountWiresLater, each way. It drifted
	// down by one wire each time when every removal took it out.
	for (const bool engine : { false, true }) {
		std::int64_t budget = 10;  // the settlement's other pieces
		switch (Uncount(true, engine)) {
		case WireUncount::kRemove:
			--budget;
			break;
		case WireUncount::kSkip:
			break;
		case WireUncount::kCountFirst:
			++budget;  // counted at the destroyed event
			--budget;  // the engine's removal right after it
			break;
		}
		CHECK(budget == 10);
	}

	// The destroyed event counts a waiting wire only for the engine's removal: our own RemoveWire raises the event for the
	// wire it removes, and leaves it waiting for its Unbuild to skip. Counted at the event, its add would go to one set of
	// totals (the current workbench's) and Unbuild's removal come from another (the wire's bench).
	CHECK(CountsAtDestroyed(true, false));
	CHECK(!CountsAtDestroyed(true, true));
	CHECK(!CountsAtDestroyed(false, false));
	CHECK(!CountsAtDestroyed(false, true));

	// Our RemoveWire, in step: the event first, then Unbuild. Each set of totals ends where it began.
	std::int64_t current = 10;  // the totals an add at the event would land in
	std::int64_t bench = 10;    // the totals Unbuild's BudgetScope removes from
	bool         waiting = true;
	if (CountsAtDestroyed(waiting, true)) {
		++current;
		waiting = false;
	}
	switch (Uncount(waiting, false)) {
	case WireUncount::kRemove:
		--bench;
		break;
	case WireUncount::kSkip:
	case WireUncount::kCountFirst:
		break;
	}
	CHECK(current == 10);
	CHECK(bench == 10);
}

TEST("shared workshop: the host's wire for a friend gathers a pylon's receivers in range after the connection, as the engine's own wiring does, so a light under the pylon is lit in both games")
{
	// Which ends get the engine's wireless update: one that radiates and takes no power (a pylon, a conduit). A receiver (a
	// light, a beacon) never: on this path its half unpowers the light the wire powered. A generator radiates nothing.
	CHECK(GathersReceivers(true, false));
	CHECK(!GathersReceivers(true, true));
	CHECK(!GathersReceivers(false, true));
	CHECK(!GathersReceivers(false, false));

	CHECK(std::ranges::count(WIRE_STEPS, WireStep::kRadiatorWireless) == 1);
	CHECK(GathersAfterConnect(WIRE_STEPS));
	CHECK(std::ranges::find(WIRE_STEPS, WireStep::kConnect) < std::ranges::find(WIRE_STEPS, WireStep::kRadiatorWireless));
	CHECK(std::ranges::find(WIRE_STEPS, WireStep::kRadiatorWireless) < std::ranges::find(WIRE_STEPS, WireStep::kResources));

	// The wire to a pylon: the light under it, on no grid before, is gathered and powered; the wired end stays powered.
	FakeWireEngine pylon;
	pylon.radiatorEnd = true;
	StringWire(pylon);
	CHECK(pylon.lightPowered);
	CHECK(pylon.strayGathered);
	CHECK(pylon.strayPowered);

	// The 0.24.0 order (no radiators' step): the wire strung, the pylon on the generator's grid, the light under it dark
	// in both games (the rig's sharedws-power, 2026-11-24).
	constexpr std::array<WireStep, 8> BEFORE{ WireStep::kLink, WireStep::kSpline, WireStep::kConnect, WireStep::kCount, WireStep::kRebuild, WireStep::kStatic,
		WireStep::kResources, WireStep::kEvent };
	CHECK(KeepsEndPower(BEFORE));
	CHECK(!GathersAfterConnect(BEFORE));
	FakeWireEngine before;
	before.radiatorEnd = true;
	before.Run(BEFORE);
	CHECK(before.lightPowered);
	CHECK(!before.strayPowered);

	// A wire to a light (no radiator end): nothing gathered, the light lit by the connection as before.
	FakeWireEngine light;
	StringWire(light);
	CHECK(light.lightPowered);
	CHECK(!light.strayGathered);

	// Orders that don't gather as the engine does: before the connection, twice, or after the totals.
	constexpr std::array<WireStep, 4> GATHER_FIRST{ WireStep::kSpline, WireStep::kRadiatorWireless, WireStep::kConnect, WireStep::kResources };
	constexpr std::array<WireStep, 5> GATHER_TWICE{ WireStep::kSpline, WireStep::kConnect, WireStep::kRadiatorWireless, WireStep::kRadiatorWireless, WireStep::kResources };
	constexpr std::array<WireStep, 4> GATHER_LATE{ WireStep::kSpline, WireStep::kConnect, WireStep::kResources, WireStep::kRadiatorWireless };
	CHECK(!GathersAfterConnect(GATHER_FIRST));
	CHECK(!GathersAfterConnect(GATHER_TWICE));
	CHECK(!GathersAfterConnect(GATHER_LATE));
}

TEST("shared workshop: the budget's totals are live only with workshop mode open at the very bench the engine holds current; a bench our own scope set there, another bench, or no menu loads them")
{
	constexpr std::uint32_t HANDLE = 0x00A01234;
	constexpr std::uint32_t OTHER_HANDLE = 0x00A05678;
	CHECK(BudgetLive(HANDLE, HANDLE, true));
	CHECK(!BudgetLive(HANDLE, HANDLE, false));      // the menu closed: the statics are whatever was left
	CHECK(!BudgetLive(OTHER_HANDLE, HANDLE, true));  // workshop mode at another settlement: its totals
	CHECK(!BudgetLive(0, HANDLE, true));             // the engine holds none (not in workshop mode, whatever the menu says)
	CHECK(!BudgetLive(0, HANDLE, false));            // out of workshop mode after a load: 0s
	// What our own BenchScope sets as current must not count as the engine's: the decision takes the engine's value from
	// before the scope, so a finish inside the scope still loads the bench's totals.
	CHECK(!BudgetLive(0, HANDLE, true));
}

TEST("shared workshop: the friend's grids may name none of the in-session pieces adopted or taken off")
{
	WorkshopPower::Grid grid;
	grid.nodes = { PIECE, 0xFF000500 };
	grid.edges = { { PIECE, OTHER, WIRE } };
	grid.powered = { 0xFF000500 };
	const std::vector<WorkshopPower::Grid> grids{ grid };
	const std::set<std::uint32_t>          none;
	const std::set<std::uint32_t>          elsewhere{ 0xFF000600 };
	const std::set<std::uint32_t>          three{ WIRE, PIECE, OTHER };
	const std::set<std::uint32_t>          wireOnly{ WIRE };
	const std::vector<std::uint32_t>       sorted{ PIECE, OTHER, WIRE };
	const std::vector<std::uint32_t>       justWire{ WIRE };
	CHECK(Strays(grids, none).empty());
	CHECK(Strays(grids, elsewhere).empty());
	CHECK(Strays(grids, three) == sorted);
	CHECK(Strays(grids, wireOnly) == justWire);  // a deleted wire's id still on a grid
}

TEST("shared workshop: a held wire's status is named as the engine's spline status sets it")
{
	CHECK(std::string_view{ WireStatusName(1) } == "ok");
	CHECK(std::string_view{ WireStatusName(2) } == "no-end");
	CHECK(std::string_view{ WireStatusName(3) } == "blocked");
	CHECK(std::string_view{ WireStatusName(6) } == "too-long");
	CHECK(std::string_view{ WireStatusName(8) } == "already-wired");
	CHECK(std::string_view{ WireStatusName(0) } == "other");  // never set by it: no wire held, or another piece's verdict
	CHECK(std::string_view{ WireStatusName(4) } == "other");
}

TEST("shared workshop: the engine's scrap test refuses in its own order, and refuses every wire for want of a recipe")
{
	// A wire (BlackWireSpline01, a BendableSpline): a base, nothing one carries, and no recipe makes it, in any game.
	constexpr ScrapFacts wire{ .base = true };
	CHECK(ScrapRefusal(wire, false) == ScrapFail::kNoRecipe);
	CHECK(ScrapRefusal(wire, true) == ScrapFail::kNoRecipe);
	CHECK(std::string_view{ ScrapFailName(ScrapRefusal(wire, false)) } == "recipe");

	// A built piece: its base marked by the recipe that makes it.
	constexpr ScrapFacts built{ .base = true, .recipe = true };
	CHECK(ScrapRefusal(built, false) == ScrapFail::kNone);
	CHECK(ScrapRefusal(ScrapFacts{}, false) == ScrapFail::kNoBase);
	CHECK(ScrapRefusal(ScrapFacts{ .base = true, .blockKeyword = true, .recipe = true }, false) == ScrapFail::kBlockKeyword);

	// A thing one carries: never with the flag; without it, only an armor, misc item or weapon, then by recipe, components or
	// an object instance.
	constexpr ScrapFacts junk{ .base = true, .inventoryType = true, .loose = true, .miscComponents = true };
	CHECK(ScrapRefusal(junk, true) == ScrapFail::kLoose);
	CHECK(ScrapRefusal(junk, false) == ScrapFail::kNone);
	CHECK(ScrapRefusal(ScrapFacts{ .base = true, .loose = true, .recipe = true }, false) == ScrapFail::kLooseNotItem);
	CHECK(ScrapRefusal(ScrapFacts{ .base = true, .inventoryType = true, .loose = true, .objectInstance = true }, false) == ScrapFail::kNone);
	CHECK(ScrapRefusal(ScrapFacts{ .base = true, .inventoryType = true, .loose = true }, false) == ScrapFail::kNoRecipe);
	CHECK(ScrapRefusal(ScrapFacts{ .base = true, .objectInstance = true }, false) == ScrapFail::kNoRecipe);  // not loose
}

TEST("shared workshop: the settlement's own piece is asked of the host at the confirmation's Yes only where the host's game is known to run the settlement; the engine's own way anywhere else")
{
	// A crop the game's data placed, linked to the workbench of a settlement the host's game runs, the host letting friends edit.
	constexpr WorldPiece crop{ .plugin = true, .linked = true, .handsOver = true, .hostRuns = true, .editAllowed = true };
	CHECK(OnWorldAccept(crop) == WorldAccept::kAsk);

	// Not that: the engine's own scrap or store, as before the rule.
	CHECK(OnWorldAccept(WorldPiece{}) == WorldAccept::kEngine);
	auto piece = crop;
	piece.plugin = false;  // a piece our player built (its own, or still waiting to be adopted), or an actor
	CHECK(OnWorldAccept(piece) == WorldAccept::kEngine);
	piece = crop;
	piece.linked = false;  // the junk a settlement starts with (a tyre, a fallen tree): no workbench's item, scrapped here and told as ever
	CHECK(OnWorldAccept(piece) == WorldAccept::kEngine);
	piece = crop;
	piece.handsOver = false;  // the rule off, no session, or our own game is the host's
	CHECK(OnWorldAccept(piece) == WorldAccept::kEngine);
	piece = crop;
	piece.hostRuns = false;  // a settlement the host's game is not known to run (our own, nobody's): nothing is assumed
	CHECK(OnWorldAccept(piece) == WorldAccept::kEngine);
	piece.editAllowed = false;  // ...whatever the host's setting says,
	piece.pending = true;       // ...and whatever waits
	piece.wire = true;
	CHECK(OnWorldAccept(piece) == WorldAccept::kEngine);

	// The host's piece, refused with a notice: the host's setting first, then a wire (never served), then one asked already.
	piece = crop;
	piece.editAllowed = false;
	CHECK(OnWorldAccept(piece) == WorldAccept::kRefuseEditOff);
	piece.pending = true;
	piece.wire = true;
	CHECK(OnWorldAccept(piece) == WorldAccept::kRefuseEditOff);
	piece = crop;
	piece.wire = true;
	CHECK(OnWorldAccept(piece) == WorldAccept::kRefuseWire);
	piece.pending = true;
	CHECK(OnWorldAccept(piece) == WorldAccept::kRefuseWire);
	piece = crop;
	piece.pending = true;  // the box stood open while an earlier Yes on the same piece was sent
	CHECK(OnWorldAccept(piece) == WorldAccept::kRefusePending);
}

TEST("shared workshop: the request for the settlement's own piece names it by its form id, waits as any other, and the keys refuse the piece meanwhile")
{
	constexpr std::uint32_t CROP = 0x00118F54;  // a reference of the game's data: the same in every game
	Requests                requests;
	const auto              t0 = Clock::time_point{} + 1h;
	const auto              seq = requests.Open(Op::kStore, CROP, BENCH, t0);
	REQUIRE(seq);
	CHECK(requests.IsPending(CROP));
	CHECK(requests.PendingOp(CROP) == std::optional<std::uint8_t>{ Op::kStore });
	CHECK(requests.Builds().empty());  // never dropped before a save or on leaving: nothing of ours stands for it

	Protocol::WorkshopRequest request;
	request.seq = *seq;
	request.op = Op::kStore;
	request.workshop = BENCH;
	request.target = CROP;
	CHECK(Protocol::IsValid(request));
	request.op = Op::kScrap;
	CHECK(Protocol::IsValid(request));

	// The keys' view: no copy, but asked, so the Store and Scrap keys refuse it while pieces are handed over.
	AskedView view;
	view.Set(requests, {}, true);
	CHECK(view.PendingFor(false, CROP));
	CHECK(OnStoreKey(false, true, false, view.PendingFor(false, CROP)) == ScrapKey::kRefuseOwnPending);
	CHECK(OnScrapKey(false, true, false, view.PendingFor(false, CROP)) == ScrapKey::kRefuseOwnPending);
	const auto asked = view.Op(CROP);
	REQUIRE(asked);
	CHECK(std::string_view{ PendingNotice(*asked) } == "workshop.shared.store_pending");

	// Its answer: nothing of ours to adopt or keep either way; a refusal for a settlement that is not the host's is remembered.
	const auto pending = requests.Take(*seq);
	REQUIRE(pending);
	CHECK(pending->piece == CROP);
	CHECK(Judge(Op::kStore, Why::kApplied).outcome == Outcome::kNothing);
	CHECK(Judge(Op::kScrap, Why::kApplied).outcome == Outcome::kNothing);
	CHECK(Judge(Op::kStore, Why::kNotHostOwned).outcome == Outcome::kNothing);
	CHECK(Judge(Op::kStore, Why::kNotHostOwned).benchNotOwned);
	CHECK(!requests.IsPending(CROP));
}

TEST("shared workshop: the host's game serves a store or a scrap of its settlement's own piece as it serves one of a piece it built")
{
	// What the host's game finds under the form id the friend named: its own reference, linked to its workbench, no copy, no
	// wire, one its engine's tests pass, loaded and not in its hands.
	Facts facts;
	facts.benchKnown = true;
	facts.hostOwned = true;
	facts.benchLoaded = true;
	facts.benchOpened = true;
	facts.editAllowed = true;
	facts.targetKnown = true;
	facts.targetAtBench = true;
	facts.targetScrappable = true;
	facts.targetStorable = true;
	facts.targetLoaded = true;
	CHECK(!Refusal(Op::kStore, facts));
	CHECK(!Refusal(Op::kScrap, facts));
	// A crop no recipe makes: stored, never scrapped (the engine's own tests, each asked of the piece).
	facts.targetScrappable = false;
	CHECK(!Refusal(Op::kStore, facts));
	CHECK(Refusal(Op::kScrap, facts) == Why::kNotWorkshopItem);
	// Linked to another settlement's workbench in the host's game (or to none): no piece of this one.
	facts.targetAtBench = false;
	CHECK(Refusal(Op::kStore, facts) == Why::kNoSuchPiece);
}

TEST("shared workshop: what the host's game scrapped or stored of its settlement's own pieces is taken out in full; anyone else's report of a scripted piece is left standing")
{
	using UnlinkedPiece::Link;
	// (a_hostsReport, a_link, a_canScrap, a_canStore, a_scripted)
	// Junk (a tyre): switched off, whoever scrapped it.
	CHECK(OnWorldScrapped(false, Link::kThisBench, true, false, false) == WorldScrapped::kSwitchOff);
	// A friend's (or anyone's, without the rule) report of a scripted piece: left standing, as before.
	CHECK(OnWorldScrapped(false, Link::kThisBench, true, false, true) == WorldScrapped::kScripted);
	// What the game lets no player scrap: left standing. The store test is the host's piece's alone.
	CHECK(OnWorldScrapped(false, Link::kThisBench, false, false, false) == WorldScrapped::kNotScrappable);
	CHECK(OnWorldScrapped(false, Link::kThisBench, false, true, false) == WorldScrapped::kNotScrappable);
	CHECK(OnWorldScrapped(false, Link::kThisBench, false, true, true) == WorldScrapped::kNotScrappable);
	// The host's settlement's own piece: taken out in full, scripted (a crop, a bed) or not,
	CHECK(OnWorldScrapped(true, Link::kThisBench, true, false, true) == WorldScrapped::kTakeOut);
	CHECK(OnWorldScrapped(true, Link::kThisBench, true, true, false) == WorldScrapped::kTakeOut);
	CHECK(OnWorldScrapped(true, Link::kThisBench, true, true, true) == WorldScrapped::kTakeOut);
	// ...and when only the store test passes it (the host stored a crop no recipe makes: our Scrap refuses it).
	CHECK(OnWorldScrapped(true, Link::kThisBench, false, true, true) == WorldScrapped::kTakeOut);
	CHECK(OnWorldScrapped(true, Link::kThisBench, false, true, false) == WorldScrapped::kTakeOut);
	// ...but never one neither test passes (a settler linked to the workbench).
	CHECK(OnWorldScrapped(true, Link::kThisBench, false, false, false) == WorldScrapped::kNotScrappable);
	CHECK(OnWorldScrapped(true, Link::kThisBench, false, false, true) == WorldScrapped::kNotScrappable);
}

TEST("shared workshop: a scripted piece that is loose here (Sanctuary's dog house) goes when the host's game scrapped it, and stands when a friend's did")
{
	using UnlinkedPiece::Link;
	// (a_hostsReport, a_link, a_canScrap, a_canStore, a_scripted)
	CHECK(OnWorldScrapped(true, Link::kNone, true, false, true) == WorldScrapped::kTakeOut);
	CHECK(OnWorldScrapped(false, Link::kNone, true, false, true) == WorldScrapped::kScripted);
	// No script (a patio chair): switched off as junk is, whoever scrapped it.
	CHECK(OnWorldScrapped(true, Link::kNone, true, false, false) == WorldScrapped::kSwitchOff);
	CHECK(OnWorldScrapped(false, Link::kNone, true, false, false) == WorldScrapped::kSwitchOff);
	// Never what no player scraps, nor on the store test alone.
	CHECK(OnWorldScrapped(true, Link::kNone, false, true, true) == WorldScrapped::kNotScrappable);
	// Another workbench's here: the host's report names the wrong one for this game, so its scripts keep it.
	CHECK(OnWorldScrapped(true, Link::kOtherBench, true, true, true) == WorldScrapped::kScripted);
}

TEST("shared workshop: a friend's E at a workbench of the host's settlement that their game doesn't own opens workshop mode there; vanilla's refusal everywhere else")
{
	BenchUse use;
	use.byPlayer = true;
	use.workbench = true;
	use.activationBlocked = true;  // WorkshopScript.OnLoad: BlockActivation(!OwnedByPlayer)
	use.handsOver = true;
	use.hostSaysOwned = true;
	CHECK(OpensHostBench(use));  // the bug: vanilla said "clear the enemies" and opened nothing

	auto with = [&](auto a_change) {
		auto changed = use;
		a_change(changed);
		return OpensHostBench(changed);
	};
	CHECK(!with([](BenchUse& a) { a.byPlayer = false; }));            // an NPC's or a script's activation
	CHECK(!with([](BenchUse& a) { a.workbench = false; }));           // any other container
	CHECK(!with([](BenchUse& a) { a.activationBlocked = false; }));   // the engine's own activation runs: nothing to do
	CHECK(!with([](BenchUse& a) { a.ownedHere = true; }));            // our game owns it too: vanilla opens it
	CHECK(!with([](BenchUse& a) { a.handsOver = false; }));           // the rule off, no host's game, out of a session, or the host's own game
	CHECK(!with([](BenchUse& a) { a.taughtNotOwned = true; }));       // the host's game refused a build there as not its settlement
	CHECK(!with([](BenchUse& a) { a.hostSaysOwned = false; }));       // neither player owns it: vanilla's refusal
	CHECK(!with([](BenchUse& a) { a.inWorkshopMode = true; }));       // already open
}

TEST("shared workshop: workshop mode stays shut at the host's settlement for a friend the host hasn't let build, and only there")
{
	for (const bool friendsGame : { false, true }) {
		for (const bool mayBuild : { false, true }) {
			for (const bool hostSaysOwned : { false, true }) {
				CHECK(RefusesBench(BenchDoor{ friendsGame, mayBuild, hostSaysOwned }) == (friendsGame && !mayBuild && hostSaysOwned));
			}
		}
	}
	CHECK(!RefusesBench({}));
	// The right taken as a piece or a wire was on its way: said as that, the piece the friend's own, the bench still the host's.
	const auto build = Judge(Op::kBuild, Why::kNotAllowed);
	CHECK(build.outcome == Outcome::kKeepOwn);
	CHECK(!build.benchNotOwned);
	CHECK(std::string{ build.notice } == "workshop.shared.no_right_kept");
	const auto wire = Judge(Op::kWire, Why::kNotAllowed);
	CHECK(wire.outcome == Outcome::kNothing);
	CHECK(std::string{ wire.notice } == "workshop.shared.no_right");
}

// ---- A failing link, a late answer and a request asked again (specs/tla/README.md, Workshop findings 1 to 3) -------------

namespace
{
	Protocol::WorkshopRequest AskedBuild(std::uint32_t a_seq, std::uint32_t a_base = 0x0001F0A0)
	{
		Protocol::WorkshopRequest request;
		request.seq = a_seq;
		request.op = Op::kBuild;
		request.workshop = BENCH;
		request.base = a_base;
		request.position = { 100.0f, 200.0f, 300.0f };
		request.rotation = { 0.0f, 0.0f, 1.5f };
		return request;
	}

	// The host's game as WorkshopSync's OnRequest answers a build or a wire: the facts it gathers from its world (its pieces by
	// runtime id), the decision SharedWorkshop::AskedAgain makes of them, and its Served. Its game can reload (Served is
	// empty then, its pieces kept), its player can scrap or move a piece, and a deleted piece's runtime id can go to another.
	struct FakeHost
	{
		struct Piece
		{
			std::uint32_t        base = 0;
			std::uint32_t        bench = BENCH;
			std::array<float, 3> at{};
			std::array<float, 3> rotation{};
			bool                 copy = false;
		};

		struct Reply
		{
			Why           why = Why::kFailed;
			std::uint32_t piece = 0;
		};

		Served                          served;
		std::map<std::uint32_t, Piece>  world;  // what stands
		std::uint32_t                   nextPiece = 0x00101000;
		int                             builds = 0;
		Again                           last = Again::kNew;

		static bool Near(const std::array<float, 3>& a_a, const std::array<float, 3>& a_b)
		{
			const float dx = a_a[0] - a_b[0], dy = a_a[1] - a_b[1], dz = a_a[2] - a_b[2];
			return dx * dx + dy * dy + dz * dz <= 4.0f * 4.0f;  // (WorkshopSync's ADOPT_RADIUS)
		}

		Reply Ask(Protocol::WorkshopRequest a_request, std::uint32_t a_player)
		{
			a_request.playerId = a_player;  // (the server sets it)
			AgainFacts facts;
			facts.served = served.MadeFor(a_request);
			if (facts.served) {
				const auto it = world.find(*facts.served);
				facts.servedStands = it != world.end();
				facts.servedFits = facts.servedStands && (a_request.op == Op::kWire || (it->second.base == a_request.base && !it->second.copy &&
				                                                                         it->second.bench == a_request.workshop && Near(it->second.at, a_request.position)));
			} else if (a_request.op == Op::kBuild) {
				for (const auto& [id, piece] : world) {
					if (piece.base == a_request.base && !piece.copy && piece.bench == a_request.workshop && Near(piece.at, a_request.position) &&
						piece.rotation == a_request.rotation) {
						facts.atSpot = id;
						break;
					}
				}
			}
			const auto verdict = AskedAgain(a_request.op, facts);
			last = verdict.what;
			switch (verdict.what) {
			case Again::kMadeThen:
				served.Made(a_request, verdict.piece);
				return { Why::kApplied, verdict.piece };
			case Again::kGone:
				return { Why::kNoSuchPiece, 0 };
			case Again::kWait:
				return { Why::kFailed, 0 };  // (not met here: nothing is held being made)
			case Again::kNew:
				break;
			}
			++builds;
			world[++nextPiece] = Piece{ a_request.base, a_request.workshop, a_request.position, a_request.rotation };
			served.Made(a_request, nextPiece);
			return { Why::kApplied, nextPiece };
		}

		std::uint32_t Answer(const Protocol::WorkshopRequest& a_request, std::uint32_t a_player)
		{
			const auto reply = Ask(a_request, a_player);
			return reply.why == Why::kApplied ? reply.piece : 0;
		}

		// A scrap of one of its pieces asked by a friend (a copy's scrap, or a withdraw): gone, or none such.
		Why Scrap(const Protocol::WorkshopRequest& a_request) { return world.erase(a_request.target) > 0 ? Why::kApplied : Why::kNoSuchPiece; }

		void Reload() { served.Clear(); }  // a load, or the game started again: what it made stands, its memory of it is gone
	};
}

TEST("shared workshop: a build taken as refused after 15 s is still matched, once, when the host's late answer comes")
{
	Requests   requests;
	const auto t0 = Clock::time_point{} + 1h;
	const auto build = requests.Open(Op::kBuild, PIECE, BENCH, t0);
	const auto wire = requests.Open(Op::kWire, 0, BENCH, t0);
	REQUIRE(build && wire);
	requests.Asked(*build, AskedBuild(*build));
	requests.Asked(*wire, Protocol::WorkshopRequest{ .seq = *wire, .op = Op::kWire, .workshop = BENCH });
	CHECK(requests.Expire(t0 + ANSWER_WAIT).size() == 2);  // both taken as refused: the build is kept as ours (KeepOwn)
	CHECK(!requests.Take(*build));                         // no longer open: before, the late answer was dropped here
	CHECK(requests.Late() == 1);                           // the build is remembered; a wire's late answer needs nothing
	const auto late = requests.TakeLate(*build);
	REQUIRE(late);
	CHECK(late->piece == PIECE);
	CHECK(late->bench == BENCH);
	CHECK(!requests.TakeLate(*build));  // once
	CHECK(!requests.TakeLate(*wire));
	// One never sent (kept back for its components: no request as asked) or dropped at a save is not remembered.
	const auto held = requests.Open(Op::kBuild, OTHER, BENCH, t0);
	REQUIRE(held);
	CHECK(requests.Expire(t0 + ANSWER_WAIT).size() == 1);
	CHECK(!requests.TakeLate(*held));
	// At most MAX_LATE, the oldest forgotten first.
	std::vector<std::uint32_t> seqs;
	for (std::size_t i = 0; i < MAX_LATE + 2; ++i) {
		const auto seq = requests.Open(Op::kBuild, PIECE + 16 + static_cast<std::uint32_t>(i), BENCH, t0);
		REQUIRE(seq);
		requests.Asked(*seq, AskedBuild(*seq));
		seqs.push_back(*seq);
	}
	requests.Expire(t0 + ANSWER_WAIT);
	CHECK(requests.Late() == MAX_LATE);
	CHECK(!requests.TakeLate(seqs[0]));
	CHECK(!requests.TakeLate(seqs[1]));
	CHECK(requests.TakeLate(seqs.back()));
	requests.Clear();
	CHECK(requests.Late() == 0);
}

TEST("shared workshop: a link failure keeps a sent build and wire open, asked again as they were after the welcome; what loses nothing goes")
{
	Requests   requests;
	const auto t0 = Clock::time_point{} + 1h;
	const auto build = requests.Open(Op::kBuild, PIECE, BENCH, t0);
	const auto wire = requests.Open(Op::kWire, 0, BENCH, t0);
	const auto scrap = requests.Open(Op::kScrap, OTHER, BENCH, t0);
	const auto held = requests.Open(Op::kBuild, WIRE, BENCH, t0);  // kept back for its components: never sent
	REQUIRE(build && wire && scrap && held);
	const auto asked = AskedBuild(*build);
	requests.Asked(*build, asked);
	requests.Asked(*wire, Protocol::WorkshopRequest{ .seq = *wire, .op = Op::kWire, .workshop = BENCH, .wireFrom = 1, .wireTo = 2 });

	const auto loss = requests.LinkLost([](std::uint32_t) { return true; });
	CHECK(loss.kept == 2);
	CHECK(loss.forgotten == 1);
	REQUIRE(loss.dropBuilds.size() == 1);  // its piece goes, as before
	CHECK(loss.dropBuilds[0].piece == WIRE);
	CHECK(requests.IsPending(PIECE));  // the piece stays, still waiting: never dropped as the link went (before, it was)
	CHECK(!requests.IsPending(OTHER));
	CHECK(requests.Pieces() == std::vector<std::uint32_t>{ PIECE });  // leaving for good still takes it

	// While the game is out nothing expires (no frames in a session); after the welcome both go again, unchanged, once.
	const auto again = requests.Resend(t0 + 40s);
	REQUIRE(again.size() == 2);
	CHECK(again[0].first == *build);
	CHECK(again[0].second == asked);
	CHECK(again[1].first == *wire);
	CHECK(again[1].second.wireTo == 2);
	CHECK(requests.Resend(t0 + 41s).empty());
	CHECK(requests.Expire(t0 + 40s + ANSWER_WAIT - 1ms).empty());  // the wait starts again at the resend
	CHECK(requests.Take(*build));
}

TEST("shared workshop: a link failure asks again a build taken as refused whose piece is still ours, as reported; it stays ours at a save and as we leave")
{
	Requests   requests;
	const auto t0 = Clock::time_point{} + 1h;
	const auto kept = requests.Open(Op::kBuild, PIECE, BENCH, t0);
	const auto changed = requests.Open(Op::kBuild, OTHER, BENCH, t0);
	REQUIRE(kept && changed);
	requests.Asked(*kept, AskedBuild(*kept));
	requests.Asked(*changed, AskedBuild(*changed));
	CHECK(requests.Expire(t0 + ANSWER_WAIT).size() == 2);  // both kept as ours and reported (into a link that had failed unnoticed)

	// The failure noticed: the one still standing as kept is asked again; the one the player scrapped since stays as it is.
	const auto loss = requests.LinkLost([](std::uint32_t a_piece) { return a_piece == PIECE; });
	CHECK(loss.reasked == 1);
	CHECK(requests.Late() == 0);
	CHECK(requests.IsPending(PIECE));
	CHECK(requests.IsReported(PIECE));  // in the book as ours: a scrap of it meanwhile is reported
	CHECK(!requests.IsPending(OTHER));
	CHECK(requests.Pieces().empty());      // ours: leaving never deletes it ...
	CHECK(requests.DropBuilds().empty());  // ... nor does a save
	const auto again = requests.Resend(t0 + 30s);
	REQUIRE(again.size() == 1);
	CHECK(again[0].first == *kept);
	const auto answered = requests.Take(*kept);
	REQUIRE(answered);
	CHECK(answered->reported);  // adopted, our own report of it is withdrawn
	// Unanswered again, it is remembered again for a late answer.
	const auto twice = requests.Open(Op::kBuild, WIRE, BENCH, t0);
	REQUIRE(twice);
	requests.Asked(*twice, AskedBuild(*twice));
	requests.Expire(t0 + ANSWER_WAIT);
	requests.LinkLost([](std::uint32_t) { return true; });
	requests.Resend(t0 + 30s);
	CHECK(requests.Expire(t0 + 30s + ANSWER_WAIT).size() == 1);
	const auto lateAgain = requests.TakeLate(*twice);
	REQUIRE(lateAgain);
	CHECK(lateAgain->reported);
}

TEST("shared workshop: a scrap, a store, a move and a repair asked as the link fails are kept, and asked again once the session's building says their pieces stand as they did")
{
	Requests   requests;
	const auto t0 = Clock::time_point{} + 1h;
	const auto ask = [&](std::uint8_t a_op, std::uint32_t a_piece, std::uint32_t a_target) {
		const auto seq = requests.Open(a_op, a_piece, BENCH, t0);
		REQUIRE(seq);
		requests.Asked(*seq, Protocol::WorkshopRequest{ .seq = *seq, .op = a_op, .workshop = BENCH, .target = a_target });
		return *seq;
	};
	const auto scrap = ask(Op::kScrap, PIECE, 0xFF000A01);
	const auto store = ask(Op::kStore, 0x0001A2B3, 0x0001A2B3);  // the settlement's own piece: every game's
	const auto move = ask(Op::kMove, OTHER, 0xFF000A02);
	const auto repair = ask(Op::kRepair, WIRE, 0xFF000A03);

	const auto loss = requests.LinkLost([](std::uint32_t) { return true; });
	CHECK(loss.kept == 4);
	CHECK(loss.forgotten == 0);
	CHECK(!requests.IsPending(PIECE));  // our copy went with the link: its id may be another's
	CHECK(requests.IsPending(0x0001A2B3));

	CHECK(requests.Resend(t0 + 40s).empty());  // not before the session's building is in
	CHECK(requests.Expire(t0 + 40s + ANSWER_WAIT).empty());
	std::size_t dropped = 0;
	const auto  again = requests.ResendChecked(
        t0 + 60s, [&](const Pending& a_pending) { return a_pending.asked->target != 0xFF000A02; }, dropped);
	REQUIRE(again.size() == 3);
	CHECK(again[0].first == scrap);
	CHECK(again[1].first == store);
	CHECK(again[2].first == repair);
	CHECK(again[0].second.target == 0xFF000A01);
	CHECK(dropped == 1);
	CHECK(!requests.Find(move));  // the host's piece went elsewhere meanwhile: that stands
	CHECK(requests.ResendChecked(t0 + 61s, [](const Pending&) { return true; }, dropped).empty());  // once
	CHECK(requests.Expire(t0 + 60s + ANSWER_WAIT - 1ms).empty());
	CHECK(requests.Expire(t0 + 60s + ANSWER_WAIT).size() == 3);
}

TEST("shared workshop: edits kept through a link failure are forgotten with another session, or after too long; a build is not")
{
	Requests   requests;
	const auto t0 = Clock::time_point{} + 1h;
	const auto build = requests.Open(Op::kBuild, PIECE, BENCH, t0);
	const auto scrap = requests.Open(Op::kScrap, OTHER, BENCH, t0);
	REQUIRE(build && scrap);
	requests.Asked(*build, AskedBuild(*build));
	requests.Asked(*scrap, Protocol::WorkshopRequest{ .seq = *scrap, .op = Op::kScrap, .workshop = BENCH, .target = 0xFF000A01 });
	requests.LinkLost([](std::uint32_t) { return true; });
	CHECK(requests.ForgetChecked() == 1);
	CHECK(!requests.Find(*scrap));
	CHECK(requests.Resend(t0 + 40s).size() == 1);
}

TEST("shared workshop: an edit the host's game has run is answered again as it went, never run twice")
{
	Served                    served;
	Protocol::WorkshopRequest scrap{ .playerId = 2, .seq = 9, .op = Op::kScrap, .workshop = BENCH, .target = 0xFF000A01 };
	CHECK(!served.AnswerFor(scrap));
	served.Ran(scrap, Why::kApplied, scrap.target);
	const auto answer = served.AnswerFor(scrap);
	REQUIRE(answer);
	CHECK(answer->why == Why::kApplied);
	CHECK(answer->piece == 0xFF000A01u);
	auto failed = scrap;
	failed.seq = 10;
	failed.op = Op::kRepair;
	served.Ran(failed, Why::kFailed, 0);
	REQUIRE(served.AnswerFor(failed));
	CHECK(served.AnswerFor(failed)->why == Why::kFailed);
	auto other = scrap;
	other.target = 0xFF000A02;  // the friend's game started anew: the same number, another request
	CHECK(!served.AnswerFor(other));
}

TEST("shared workshop: the host's game answers a request it made again with the same piece, never making it twice")
{
	Served served;
	auto   request = AskedBuild(7);
	request.playerId = 2;
	CHECK(!served.MadeFor(request));
	served.Made(request, 0x00101001);
	CHECK(served.MadeFor(request) == 0x00101001u);
	auto otherPlayer = request;
	otherPlayer.playerId = 3;
	CHECK(!served.MadeFor(otherPlayer));
	auto restarted = request;  // the friend's game started anew: its number 7 is another request
	restarted.position[0] += 64.0f;
	CHECK(!served.MadeFor(restarted));
	served.Made(request, 0);  // nothing made: nothing kept (a refusal is judged again)
	CHECK(served.MadeFor(request) == 0x00101001u);
	for (std::uint32_t seq = 100; seq < 100 + Served::MAX_SERVED; ++seq) {
		auto more = AskedBuild(seq);
		more.playerId = 2;
		served.Made(more, seq);
	}
	CHECK(served.Size() == Served::MAX_SERVED);
	CHECK(!served.MadeFor(request));  // the oldest went
	served.Clear();
	CHECK(served.Size() == 0);
}

TEST("shared workshop: a build asked again that the host made and has scrapped since: ours goes")
{
	const auto gone = Judge(Op::kBuild, Why::kNoSuchPiece);
	CHECK(gone.outcome == Outcome::kDrop);
	CHECK(!gone.benchNotOwned);
	CHECK(Judge(Op::kWire, Why::kNoSuchPiece).outcome == Outcome::kNothing);  // a wire's own refusal, as before
}

TEST("shared workshop: neither a lost request, a lost answer nor a late one leaves a piece missing or made twice")
{
	const auto t0 = Clock::time_point{} + 1h;
	constexpr std::uint32_t FRIEND = 2;
	// The request lost with the link (finding 2): asked again after the welcome, built once.
	{
		Requests requests;
		FakeHost host;
		const auto seq = requests.Open(Op::kBuild, PIECE, BENCH, t0);
		REQUIRE(seq);
		requests.Asked(*seq, AskedBuild(*seq));
		requests.LinkLost([](std::uint32_t) { return false; });
		for (const auto& [number, request] : requests.Resend(t0 + 25s)) {
			CHECK(host.Answer(request, FRIEND) != 0);
			CHECK(requests.Take(number));
		}
		CHECK(host.builds == 1);
		CHECK(requests.Size() == 0);
	}
	// The host built it and its answer was lost with the link: asked again, answered again with the same piece.
	{
		Requests requests;
		FakeHost host;
		const auto seq = requests.Open(Op::kBuild, PIECE, BENCH, t0);
		REQUIRE(seq);
		requests.Asked(*seq, AskedBuild(*seq));
		const auto first = host.Answer(AskedBuild(*seq), FRIEND);  // its answer never arrives
		requests.LinkLost([](std::uint32_t) { return false; });
		const auto again = requests.Resend(t0 + 25s);
		REQUIRE(again.size() == 1);
		CHECK(host.Answer(again[0].second, FRIEND) == first);
		CHECK(host.builds == 1);
	}
	// The host slower than 15 s (finding 1): its answer matched late; the same with the link failing too (finding 3).
	for (const bool failsToo : { false, true }) {
		Requests requests;
		FakeHost host;
		const auto seq = requests.Open(Op::kBuild, PIECE, BENCH, t0);
		REQUIRE(seq);
		requests.Asked(*seq, AskedBuild(*seq));
		CHECK(requests.Expire(t0 + ANSWER_WAIT).size() == 1);  // kept as ours, reported
		const auto made = host.Answer(AskedBuild(*seq), FRIEND);
		if (!failsToo) {
			const auto late = requests.TakeLate(*seq);
			REQUIRE(late);  // adopted as the copy of `made`, our report withdrawn
			CHECK(made != 0);
		} else {
			requests.LinkLost([](std::uint32_t a_piece) { return a_piece == PIECE; });
			const auto again = requests.Resend(t0 + 40s);
			REQUIRE(again.size() == 1);
			CHECK(host.Answer(again[0].second, FRIEND) == made);
			const auto answered = requests.Take(again[0].first);
			REQUIRE(answered);
			CHECK(answered->reported);
		}
		CHECK(host.builds == 1);
	}
}

TEST("shared workshop: what the host's game answers a build or wire asked of it (AskedAgain)")
{
	CHECK(AskedAgain(Op::kBuild, { .beingMade = true, .served = 5u, .servedStands = true, .servedFits = true }).what == Again::kWait);
	const auto then = AskedAgain(Op::kBuild, { .served = 5u, .servedStands = true, .servedFits = true });
	CHECK(then.what == Again::kMadeThen);
	CHECK(then.piece == 5u);
	CHECK(AskedAgain(Op::kBuild, { .served = 5u, .servedStands = true, .servedFits = false }).what == Again::kGone);  // its id another piece's now
	CHECK(AskedAgain(Op::kBuild, { .served = 5u }).what == Again::kGone);                                           // scrapped or stored
	CHECK(AskedAgain(Op::kWire, { .served = 6u }).what == Again::kGone);
	const auto spot = AskedAgain(Op::kBuild, { .atSpot = 9u });
	CHECK(spot.what == Again::kMadeThen);
	CHECK(spot.piece == 9u);
	CHECK(AskedAgain(Op::kWire, { .atSpot = 9u }).what == Again::kNew);  // (a wire has no spot of its own)
	CHECK(AskedAgain(Op::kBuild, {}).what == Again::kNew);
}

TEST("shared workshop: a build asked again after the host's game reloaded or started again is answered with the piece made then, never made twice")
{
	FakeHost   host;
	const auto request = AskedBuild(41);
	const auto first = host.Answer(request, 2);  // its answer lost
	REQUIRE(first != 0);
	host.Reload();
	const auto again = host.Ask(request, 2);
	CHECK(again.why == Why::kApplied);
	CHECK(again.piece == first);
	CHECK(host.last == Again::kMadeThen);
	CHECK(host.builds == 1);
	// Another object at that spot, the same one turned, or a copy of a friend's there is no answer: made.
	CHECK(host.Answer(AskedBuild(42, 0x0001F0A1), 2) != first);
	auto turned = AskedBuild(43);
	turned.rotation[2] = 0.5f;
	CHECK(host.Answer(turned, 2) != first);
	CHECK(host.builds == 3);
	FakeHost copies;
	copies.world[0x00102000] = FakeHost::Piece{ .base = 0x0001F0A0, .at = { 100.0f, 200.0f, 300.0f }, .rotation = { 0.0f, 0.0f, 1.5f }, .copy = true };
	CHECK(copies.Answer(AskedBuild(44), 2) != 0x00102000u);
	CHECK(copies.builds == 1);
}

TEST("shared workshop: a build asked again whose piece's runtime id went to another piece, or whose piece was moved, is answered as gone, never as that piece")
{
	const auto request = AskedBuild(7);
	{
		FakeHost   host;
		const auto made = host.Answer(request, 2);
		REQUIRE(made != 0);
		host.world.erase(made);                                                                   // scrapped by the host's player
		host.world[made] = FakeHost::Piece{ .base = 0x0002ABCD, .at = { 900.0f, 900.0f, 0.0f } };  // its id another piece's now
		const auto reply = host.Ask(request, 2);
		CHECK(reply.why == Why::kNoSuchPiece);
		CHECK(reply.piece == 0);
		CHECK(host.last == Again::kGone);
		CHECK(host.builds == 1);
		CHECK(Judge(Op::kBuild, reply.why).outcome == Outcome::kDrop);  // the friend's piece goes, as the host's did
	}
	{
		FakeHost   host;  // the same object under the id, elsewhere: moved by the host's player, or another piece of it
		const auto made = host.Answer(request, 2);
		host.world[made].at[0] += 300.0f;
		CHECK(host.Ask(request, 2).why == Why::kNoSuchPiece);
		CHECK(host.builds == 1);
	}
	{
		FakeHost   host;  // scrapped, nothing under the id
		const auto made = host.Answer(request, 2);
		host.world.erase(made);
		CHECK(host.Ask(request, 2).why == Why::kNoSuchPiece);
		CHECK(host.builds == 1);
	}
}

TEST("shared workshop: a friend's game numbers its requests from anywhere each time it starts, so the host's memory of its last game's numbers is not met")
{
	for (int i = 0; i < 16; ++i) {
		CHECK(Requests::FirstNumber() < (1u << 30));
	}
	const auto t0 = Clock::time_point{} + 1h;
	FakeHost   host;
	Requests   before{ 0 };  // the friend's first game (numbered from 1 here, to show the worst case)
	const auto first = before.Open(Op::kBuild, PIECE, BENCH, t0);
	REQUIRE(first);
	const auto made = host.Answer(AskedBuild(*first), 2);
	Requests   after;  // the friend's game started again, the same player: a build of another object at the same spot
	const auto next = after.Open(Op::kBuild, OTHER, BENCH, t0);
	REQUIRE(next);
	CHECK(*next != *first);  // (one start in 2^30 meets it)
	CHECK(host.Answer(AskedBuild(*next, 0x0001F0A1), 2) != made);
	CHECK(host.builds == 2);
}

TEST("shared workshop: a build kept as ours is matched by the host's late answer however late, and asked again after a link failure however long ago it was kept")
{
	const auto t0 = Clock::time_point{} + 1h;
	Requests   requests;
	const auto seq = requests.Open(Op::kBuild, PIECE, BENCH, t0);
	REQUIRE(seq);
	requests.Asked(*seq, AskedBuild(*seq));
	requests.Expire(t0 + ANSWER_WAIT);
	requests.Expire(t0 + 10h);  // (no age forgets it: only MAX_LATE does)
	CHECK(requests.Late() == 1);
	CHECK(requests.LinkLost([](std::uint32_t) { return true; }).reasked == 1);
	REQUIRE(requests.Resend(t0 + 10h).size() == 1);
	CHECK(requests.Expire(t0 + 10h + ANSWER_WAIT).size() == 1);
	CHECK(requests.TakeLate(*seq));
}

TEST("shared workshop: a piece kept as ours counts as changed once it was moved, turned, wired or built on since")
{
	const WorkshopMove::Transform at{ { 100.0f, 200.0f, 300.0f }, { 0.0f, 0.0f, 1.5f }, 1.0f };
	const KeptAs                  kept{ at, false, false, false };
	CHECK(!ChangedSinceKept(kept, at, false, false, false));
	auto moved = at;
	moved.position[0] += 10.0f;
	CHECK(ChangedSinceKept(kept, moved, false, false, false));
	auto turned = at;
	turned.rotation[2] += 0.5f;
	CHECK(ChangedSinceKept(kept, turned, false, false, false));
	CHECK(ChangedSinceKept(kept, at, true, false, false));  // on a grid now
	CHECK(ChangedSinceKept(kept, at, false, true, false));  // wired now
	CHECK(ChangedSinceKept(kept, at, false, false, true));  // a piece snapped onto it now
	const KeptAs asPlaced{ at, true, false, true };         // snapped to a powered piece, and onto, as it was placed: as kept
	CHECK(!ChangedSinceKept(asPlaced, at, true, false, true));
	CHECK(ChangedSinceKept(asPlaced, at, true, true, true));
}

TEST("shared workshop: the host's piece made for a build kept as ours: ours adopted as it was, the host's asked to go if ours changed, nothing if ours is gone")
{
	CHECK(OnHostsMade(KeptNow::kAsKept) == HostsMade::kAdopt);
	CHECK(OnHostsMade(KeptNow::kChanged) == HostsMade::kWithdraw);
	CHECK(OnHostsMade(KeptNow::kGone) == HostsMade::kNothing);
	CHECK(Withdrawn(Why::kApplied));
	CHECK(Withdrawn(Why::kNoSuchPiece));  // gone already: as good
	for (const auto why : { Why::kNotAllowed, Why::kPieceBusy, Why::kNoAnswer, Why::kHostAway, Why::kFailed }) {
		CHECK(!Withdrawn(why));  // both stand, said
	}
}

TEST("shared workshop: the host's piece is asked to go as a scrap of it, naming no piece of ours as waiting, kept through a link failure")
{
	const auto t0 = Clock::time_point{} + 1h;
	Requests   requests;
	const auto seq = requests.OpenWithdraw(PIECE, 0x00101234, BENCH, t0);
	REQUIRE(seq);
	const auto open = requests.Find(*seq);
	REQUIRE(open);
	CHECK(open->op == Op::kScrap);
	CHECK(open->withdrawFor == PIECE);
	REQUIRE(open->asked);
	CHECK(open->asked->op == Op::kScrap);
	CHECK(open->asked->seq == *seq);
	CHECK(open->asked->workshop == BENCH);
	CHECK(open->asked->target == 0x00101234u);
	CHECK(!requests.IsPending(PIECE));  // ours stays free to move, wire or scrap
	CHECK(requests.Pieces().empty());   // and nothing of ours goes at a save or as we leave
	CHECK(requests.LinkLost([](std::uint32_t) { return true; }).kept == 1);
	const auto again = requests.Resend(t0 + 30s);
	REQUIRE(again.size() == 1);
	CHECK(again[0].first == *seq);
	CHECK(again[0].second.target == 0x00101234u);
	const auto expired = requests.Expire(t0 + 30s + ANSWER_WAIT);
	REQUIRE(expired.size() == 1);
	CHECK(expired[0].second.withdrawFor == PIECE);  // unanswered: told apart from a player's own scrap (no notice), both stand
	CHECK(requests.Late() == 0);
}

TEST("shared workshop: a build kept as ours and changed since, which the host's game made after all, stands once: the host's piece goes")
{
	const auto t0 = Clock::time_point{} + 1h;
	for (const bool linkFails : { false, true }) {
		Requests requests;
		FakeHost host;
		const auto seq = requests.Open(Op::kBuild, PIECE, BENCH, t0);
		REQUIRE(seq);
		requests.Asked(*seq, AskedBuild(*seq));
		requests.Expire(t0 + ANSWER_WAIT);  // kept as ours, reported; then the player moves it
		const auto made = host.Answer(AskedBuild(*seq), 2);
		REQUIRE(made != 0);
		std::optional<Pending> ours;
		if (!linkFails) {
			ours = requests.TakeLate(*seq);  // the late answer
		} else {
			REQUIRE(requests.LinkLost([](std::uint32_t) { return true; }).reasked == 1);  // changed, still ours: asked again
			const auto again = requests.Resend(t0 + 40s);
			REQUIRE(again.size() == 1);
			CHECK(host.Answer(again[0].second, 2) == made);
			ours = requests.Take(again[0].first);
		}
		REQUIRE(ours);
		REQUIRE(OnHostsMade(KeptNow::kChanged) == HostsMade::kWithdraw);
		const auto withdraw = requests.OpenWithdraw(ours->piece, made, ours->bench, t0 + 41s);
		REQUIRE(withdraw);
		const auto reply = host.Scrap(*requests.Find(*withdraw)->asked);
		CHECK(Withdrawn(reply));
		CHECK(requests.Take(*withdraw));
		CHECK(host.world.empty());  // the server keeps ours alone
		CHECK(Withdrawn(host.Scrap(Protocol::WorkshopRequest{ .op = Op::kScrap, .workshop = BENCH, .target = made })));  // asked again: gone already
	}
}

TEST("shared workshop: a request is refused when its asker isn't at that settlement, whatever the op, after the settlement's own refusals")
{
	Facts facts;
	facts.benchKnown = facts.hostOwned = facts.benchLoaded = facts.benchOpened = true;
	facts.objectKnown = facts.buildable = facts.inReach = true;
	facts.endsKnown = facts.endsAtBench = facts.endsTakeWire = true;
	facts.editAllowed = facts.targetKnown = facts.targetAtBench = facts.targetScrappable = facts.targetStorable = facts.targetLoaded = true;
	for (const auto op : { Op::kBuild, Op::kWire, Op::kScrap, Op::kStore }) {
		CHECK(!Refusal(op, facts));
	}
	facts.askerAway = true;
	for (const auto op : { Op::kBuild, Op::kWire, Op::kScrap, Op::kStore }) {
		CHECK(Refusal(op, facts) == Why::kOutOfReach);
	}
	// The settlement's own refusals say more and come first (the host not there, the workshop never opened).
	facts.benchOpened = false;
	CHECK(Refusal(Op::kBuild, facts) == Why::kBenchUnopened);
	facts.benchLoaded = false;
	CHECK(Refusal(Op::kScrap, facts) == Why::kBenchNotLoaded);
}

TEST("shared workshop: the asker is at the settlement within PRESENCE_REACH of its workbench; unknown, far off or a broken position is away")
{
	const std::array<float, 3> bench{ 1000.0f, -2000.0f, 50.0f };
	CHECK(AskerNear(std::array{ 1000.0f, -2000.0f, 50.0f }, bench));
	CHECK(AskerNear(std::array{ 1000.0f + 6000.0f, -2000.0f - 5000.0f, 300.0f }, bench));  // across a big settlement's build area
	CHECK(AskerNear(std::array{ 1000.0f + PRESENCE_REACH, -2000.0f, 50.0f }, bench));
	CHECK(!AskerNear(std::array{ 1000.0f + PRESENCE_REACH + 1.0f, -2000.0f, 50.0f }, bench));
	CHECK(!AskerNear(std::array{ 90000.0f, 90000.0f, 0.0f }, bench));  // across the map
	CHECK(!AskerNear(std::nullopt, bench));                            // another cell or worldspace, or no state yet
	CHECK(!AskerNear(std::array{ std::nanf(""), -2000.0f, 50.0f }, bench));
}

TEST("shared workshop: a build at a settlement whose budget is spent is refused as over budget, after the build's own refusals")
{
	CHECK(!BudgetFull(100, 10, 1000, 100));
	CHECK(BudgetFull(1000, 10, 1000, 100));  // triangles at the maximum
	CHECK(BudgetFull(100, 100, 1000, 100));  // draws at the maximum
	CHECK(BudgetFull(2000, 10, 1000, 100));  // past it (a piece of the host's own, put down as the bar filled)
	CHECK(!BudgetFull(5000, 500, 0, 0));     // no maximum read: not judged

	Facts facts;
	facts.benchKnown = facts.hostOwned = facts.benchLoaded = facts.benchOpened = true;
	facts.objectKnown = facts.buildable = facts.inReach = true;
	facts.budgetFull = true;
	CHECK(Refusal(Protocol::WorkshopRequestOp::kBuild, facts) == Why::kOverBudget);
	facts.inReach = false;
	CHECK(Refusal(Protocol::WorkshopRequestOp::kBuild, facts) == Why::kOutOfReach);
	// A refused build stays the friend's own piece, as any refusal leaves it.
	CHECK(Judge(Protocol::WorkshopRequestOp::kBuild, Why::kOverBudget).outcome == Outcome::kKeepOwn);
}

TEST("shared workshop: a piece placed under the ID of one scrapped before its answer is a build of its own, and that answer isn't its")
{
	constexpr std::uint32_t FIRST = 0x00100007;  // the handles of the two pieces, one ID
	constexpr std::uint32_t SECOND = 0x00200007;
	Requests                requests{ 0 };
	const auto              t0 = Clock::time_point{} + 1h;
	const auto              a = requests.Open(Op::kBuild, PIECE, BENCH, t0, FIRST);
	const auto              other = requests.Open(Op::kBuild, OTHER, BENCH, t0, FIRST);
	const auto              wire = requests.Open(Op::kWire, 0, BENCH, t0);
	REQUIRE(a && other && wire);
	CHECK(requests.Replaced(PIECE, FIRST) == 0);  // its own placed event once more
	CHECK(requests.IsPending(PIECE));
	CHECK(requests.Replaced(PIECE, SECOND) == 1);
	CHECK(!requests.IsPending(PIECE));  // the new one is asked of the host
	CHECK(requests.IsPending(OTHER));
	CHECK(requests.Replaced(0, SECOND) == 0);  // a wire names no piece
	const auto b = requests.Open(Op::kBuild, PIECE, BENCH, t0, SECOND);
	REQUIRE(b);
	CHECK(requests.IsPending(PIECE));
	CHECK(requests.Replaced(PIECE, SECOND) == 0);
	// A save drops the new one alone; the old one's answer is still matched, and is for a piece that is gone.
	const auto dropped = requests.DropBuilds();
	CHECK(std::ranges::count(dropped, PIECE, &Pending::piece) == 1);
	const auto answered = requests.Take(*a);
	REQUIRE(answered);
	CHECK(answered->dropped);
	CHECK(answered->handle == FIRST);
}

TEST("shared workshop: the host's answer is for the piece it was asked for, not for what has its ID since")
{
	Pending pending;
	pending.piece = PIECE;
	pending.handle = 0x00100007;
	CHECK(StillThat(pending, 0x00100007, false));
	CHECK(!StillThat(pending, 0x00200007, false));  // the next thing's preview, a creature
	CHECK(StillThat(pending, 0x00200007, true));    // its cell unloaded and loaded again meanwhile
	CHECK(!StillThat(pending, 0, true));            // gone
	pending.handle = 0;
	CHECK(StillThat(pending, 0x00200007, false));  // not known: by its ID, as before
}

TEST("shared workshop: a friend's scrap or store of a scripted piece no workbench has is asked of the host, as a linked one's is")
{
	WorldPiece dogHouse;
	dogHouse.plugin = true;
	dogHouse.handsOver = true;
	dogHouse.hostRuns = true;
	dogHouse.editAllowed = true;
	CHECK(OnWorldAccept(dogHouse) == WorldAccept::kEngine);  // no script, or one the host wouldn't take in: junk, as before
	dogHouse.loose = true;
	CHECK(OnWorldAccept(dogHouse) == WorldAccept::kAsk);
	dogHouse.pending = true;
	CHECK(OnWorldAccept(dogHouse) == WorldAccept::kRefusePending);
	dogHouse.pending = false;
	dogHouse.editAllowed = false;
	CHECK(OnWorldAccept(dogHouse) == WorldAccept::kRefuseEditOff);
	dogHouse.editAllowed = true;
	dogHouse.hostRuns = false;  // a settlement of the friend's own world
	CHECK(OnWorldAccept(dogHouse) == WorldAccept::kEngine);
	// The host's scrap of it, reported, takes it out for the friend.
	CHECK(OnWorldScrapped(true, UnlinkedPiece::Link::kNone, true, false, true) == WorldScrapped::kTakeOut);
}

TEST("shared workshop: two friends who scrap the same scripted loose piece get one scrap, and a refusal leaves it standing")
{
	Facts facts;
	facts.benchKnown = facts.benchLoaded = facts.benchOpened = facts.hostOwned = facts.editAllowed = true;
	facts.targetKnown = facts.targetAtBench = facts.targetScrappable = facts.targetLoaded = true;
	CHECK(!Refusal(Op::kScrap, facts));  // the first: the host's engine scraps it, its materials into the workbench
	facts.targetKnown = false;           // which leaves it switched off, so the second is refused and yields nothing
	const auto second = Refusal(Op::kScrap, facts);
	REQUIRE(second);
	CHECK(*second == Why::kNoSuchPiece);
	for (const auto op : { Op::kScrap, Op::kStore }) {
		for (const auto why : { Why::kNoSuchPiece, Why::kNotAllowed, Why::kPieceBusy, Why::kFailed, Why::kNoAnswer }) {
			CHECK(Judge(op, why).outcome == Outcome::kNothing);  // nothing is done to the friend's own
			CHECK(Judge(op, why).notice != nullptr);
		}
	}
}

TEST("shared workshop: a piece that waited is changed only by something of ours for good standing on it")
{
	CHECK(!ChangedWhileWaiting({}));
	const std::array theirs{ StackedChild{ .copy = true }, StackedChild{ .waits = true } };
	CHECK(!ChangedWhileWaiting(theirs));
	const std::array ours{ StackedChild{ .waits = true }, StackedChild{} };
	CHECK(ChangedWhileWaiting(ours));
}

TEST("shared workshop: a piece made for one build is not the piece of another like it")
{
	Served                    served;
	Protocol::WorkshopRequest first{ .seq = 5, .op = Protocol::WorkshopRequestOp::kBuild, .workshop = 1, .base = 2 };
	first.playerId = 3;
	auto                      second = first;
	second.seq = 6;
	served.Made(first, 0xFF000100);
	CHECK(served.GaveToAnother(0xFF000100, second));
	CHECK(!served.GaveToAnother(0xFF000100, first));
	CHECK(!served.GaveToAnother(0xFF000101, second));
	auto move = first;
	move.op = Protocol::WorkshopRequestOp::kMove;
	move.seq = 7;
	served.Ran(move, Protocol::WorkshopAnswer::Why::kApplied, 0xFF000102);
	CHECK(!served.GaveToAnother(0xFF000102, second));  // moved for somebody, not made for them
}
