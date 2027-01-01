// What a friend had scrapped of a settlement's own things (common/ClearedJunk.h, src/game/ClearedAway.h): the wire, the books,
// which references a game may hide, and a real server.

#include "ServerFixture.h"

#include "ClearedJunk.h"
#include "FormTranslate.h"

#include "game/ClearedAway.h"
#include "game/PutAway.h"

using namespace TestServer;

namespace
{
	using ClearedAway::Verdict;
	using ClearedJunk::Book;
	using ClearedJunk::Teller;
	using Pieces = std::vector<std::uint32_t>;
	using Told = std::vector<Protocol::ClearedPieces>;

	constexpr std::uint64_t HOST = 0x11;
	constexpr std::uint32_t WORLD = 0x0000003C;
	constexpr std::uint32_t SANCTUARY = 0x000250FE;
	constexpr std::uint32_t RED_ROCKET = 0x000250FF;
	constexpr std::uint32_t TREE = 0x00031001, WRECK = 0x00031002, HEAP = 0x00031003;

	const Protocol::OwnSettlement SANCTUARYS{ SANCTUARY, 0, WORLD, 1000.0f, 2000.0f, 0.0f };

	Server::Options Hosted(bool a_shared = true)
	{
		Server::Options options;
		options.hostIdentity = HOST;
		options.rules.sharedWorkshop = a_shared;
		return options;
	}

	void At(Fixture& a_f, PeerId a_peer, float a_x)
	{
		StandAt(a_f, a_peer, 0, WORLD, a_x, 2000.0f, 0.0f);
		Sync(a_f, a_peer);
	}

	void Owns(Fixture& a_f, PeerId a_peer, std::vector<Protocol::OwnSettlement> a_owned)
	{
		a_f.fake->Deliver(a_peer, Protocol::Encode(Protocol::OwnSettlements{ std::move(a_owned) }));
		Sync(a_f, a_peer);
	}

	void Tells(Fixture& a_f, PeerId a_peer, bool a_cleared, Pieces a_pieces, std::uint32_t a_bench = SANCTUARY)
	{
		a_f.fake->Deliver(a_peer, Protocol::Encode(Protocol::ClearedPieces{ a_bench, a_cleared, std::move(a_pieces) }));
		Sync(a_f, a_peer);
	}

	Told Heard(const std::vector<std::vector<std::uint8_t>>& a_packets)
	{
		return Decoded(a_packets, MT::kClearedPieces, [](auto a_data) { return Protocol::DecodeClearedPieces(a_data); });
	}

	Pieces Row(std::uint32_t a_first, std::size_t a_count)
	{
		Pieces out;
		for (std::size_t i = 0; i < a_count; ++i) {
			out.push_back(a_first + static_cast<std::uint32_t>(i));
		}
		return out;
	}

	constexpr ClearedAway::Facts Junk()
	{
		ClearedAway::Facts facts;
		facts.ownPiece = true;
		facts.standing = true;
		facts.kind = true;
		facts.scrappable = true;
		facts.inArea = true;
		return facts;
	}

	template <class Change>
	constexpr Verdict With(Change a_change)
	{
		auto facts = Junk();
		a_change(facts);
		return ClearedAway::Judge(facts);
	}
}

TEST("cleared pieces: the message goes on the wire and back, and nothing else decodes")
{
	const auto wire = [](Protocol::ClearedPieces a_msg) { return Protocol::DecodeClearedPieces(Protocol::Encode(a_msg)); };
	const Protocol::ClearedPieces gone{ SANCTUARY, true, { TREE, WRECK } };
	const Protocol::ClearedPieces stands{ SANCTUARY, false, { TREE } };
	CHECK(wire(gone) == gone);
	CHECK(wire(stands) == stands);
	CHECK(!wire({ SANCTUARY, true, {} }));
	CHECK(!wire({ SANCTUARY, true, { WRECK, TREE } }));
	CHECK(!wire({ SANCTUARY, true, { TREE, TREE } }));
	CHECK(!wire({ SANCTUARY, true, { SANCTUARY } }));    // the workbench itself
	CHECK(!wire({ SANCTUARY, true, { 0xFF000801 } }));  // made at run time
	CHECK(!wire({ 0xFF000801, true, { TREE } }));
	CHECK(!wire({ 0, true, { TREE } }));
	auto odd = Protocol::Encode(gone);
	odd.push_back(0);
	CHECK(!Protocol::DecodeClearedPieces(odd));
	const auto full = Row(TREE, Protocol::MAX_CLEARED_PIECES);
	const auto back = wire({ SANCTUARY, true, full });
	REQUIRE(back);
	CHECK(back->pieces == full);
}

TEST("cleared pieces: what the other side can't name is left out, and a message left with nothing is dropped")
{
	// Ours: A.esp is load index 01. The session's: 02, and it has no B.esp.
	const FormIds::Mapper mapper({ "Fallout4.esm", "A.esp", "B.esp" }, { "Fallout4.esm", "C.esp", "A.esp" });
	const auto            sent = [&](std::uint32_t a_bench, Pieces a_pieces) {
		return Protocol::DecodeClearedPieces(
			FormTranslate::Translate(Protocol::Encode(Protocol::ClearedPieces{ a_bench, true, std::move(a_pieces) }), mapper, FormTranslate::Way::kToSession).packet);
	};
	const auto some = sent(SANCTUARY, { TREE, 0x01000800, 0x02000800 });
	REQUIRE(some);
	CHECK((some->pieces == Pieces{ TREE, 0x02000800 }));
	CHECK(!sent(SANCTUARY, { 0x02000800 }));
	CHECK(!sent(0x02000900, { TREE }));
}

TEST("cleared pieces: a book passes on what is news, and forgets a settlement whole")
{
	Book book;
	CHECK((book.Take({ SANCTUARY, true, { TREE, WRECK } }) == Protocol::ClearedPieces{ SANCTUARY, true, { TREE, WRECK } }));
	CHECK((book.Take({ SANCTUARY, true, { TREE, HEAP } }) == Protocol::ClearedPieces{ SANCTUARY, true, { HEAP } }));
	CHECK(!book.Take({ SANCTUARY, true, { TREE } }));
	CHECK(!book.Take({ RED_ROCKET, false, { TREE } }));
	CHECK((book.Take({ SANCTUARY, false, { TREE, 0x00039999 } }) == Protocol::ClearedPieces{ SANCTUARY, false, { TREE } }));
	CHECK(!book.Has(SANCTUARY, TREE));
	CHECK(book.Has(SANCTUARY, WRECK));
	CHECK(book.Take({ RED_ROCKET, true, { TREE } }));
	CHECK((book.Messages() == Told{ { SANCTUARY, true, { WRECK, HEAP } }, { RED_ROCKET, true, { TREE } } }));
	CHECK((book.Benches() == Pieces{ SANCTUARY, RED_ROCKET }));
	book.ForgetAt(SANCTUARY);
	CHECK(book.At(SANCTUARY) == nullptr);
	CHECK(book.Size() == 1);
	CHECK(book.Take({ RED_ROCKET, false, { TREE } }));
	CHECK(book.Benches().empty());
	CHECK(book.Size() == 0);
}

TEST("cleared pieces: a book keeps so many at a settlement and in all, and a joiner's messages hold no more than one may")
{
	const auto fill = [](Book& a_book, std::uint32_t a_bench, std::size_t a_count) {
		for (std::size_t at = 0; at < a_count; at += Protocol::MAX_CLEARED_PIECES) {
			a_book.Take({ a_bench, true, Row(TREE + static_cast<std::uint32_t>(at), (std::min)(Protocol::MAX_CLEARED_PIECES, a_count - at)) });
		}
	};
	Book book;
	fill(book, SANCTUARY, ClearedJunk::MAX_AT);
	CHECK(!book.Full());
	const auto messages = book.Messages();
	CHECK(messages.size() == ClearedJunk::MAX_AT / Protocol::MAX_CLEARED_PIECES);
	Book joiner;
	for (const auto& message : messages) {
		const auto got = Protocol::DecodeClearedPieces(Protocol::Encode(message, MT::kClearedPieces));
		REQUIRE(got);
		joiner.Take(*got);
	}
	CHECK(joiner.Messages() == messages);
	CHECK(!book.Take({ SANCTUARY, true, { 0x000FFFF0 } }));
	CHECK(book.Full());
	CHECK(book.Take({ SANCTUARY, false, { TREE } }));
	CHECK(book.Take({ SANCTUARY, true, { 0x000FFFF0 } }));  // room again

	Book whole;
	for (std::uint32_t bench = 1; bench <= ClearedJunk::MAX_ALL / ClearedJunk::MAX_AT; ++bench) {
		fill(whole, bench, ClearedJunk::MAX_AT);
	}
	CHECK(whole.Size() == ClearedJunk::MAX_ALL);
	CHECK(!whole.Take({ RED_ROCKET, true, { TREE } }));
	CHECK(whole.At(RED_ROCKET) == nullptr);
	CHECK(whole.Full());
}

TEST("cleared pieces: the runner's game tells what the session doesn't know, once, and what stands again after a load")
{
	Book   known;
	Teller teller;
	teller.Saw(known, SANCTUARY, WRECK, true);
	teller.Saw(known, SANCTUARY, TREE, true);
	teller.Saw(known, SANCTUARY, HEAP, false);  // stands, as everybody has it
	CHECK(teller.Waiting() == 2);
	CHECK((teller.Next(known) == Protocol::ClearedPieces{ SANCTUARY, true, { TREE, WRECK } }));
	CHECK(!teller.Next(known));
	teller.Saw(known, SANCTUARY, TREE, true);  // its cell looked over again
	CHECK(!teller.Next(known));

	// An older save of theirs: the tree stands in it, the heap is gone.
	teller.Saw(known, SANCTUARY, TREE, false);
	teller.Saw(known, SANCTUARY, HEAP, true);
	Told told;
	while (auto message = teller.Next(known)) {
		told.push_back(*message);
	}
	CHECK((told == Told{ { SANCTUARY, false, { TREE } }, { SANCTUARY, true, { HEAP } } }));
	CHECK((known.Messages() == Told{ { SANCTUARY, true, { WRECK, HEAP } } }));

	// Seen the other way before it was told: nothing to tell.
	teller.Saw(known, SANCTUARY, TREE, true);
	teller.Saw(known, SANCTUARY, TREE, false);
	CHECK(teller.Waiting() == 0);
	CHECK(!teller.Next(known));

	// Another runs it before it was told.
	teller.Saw(known, SANCTUARY, TREE, true);
	teller.ForgetAt(SANCTUARY);
	CHECK(!teller.Next(known));

	for (const auto piece : Row(TREE, Protocol::MAX_CLEARED_PIECES + 1)) {
		teller.Saw(known, RED_ROCKET, piece, true);
	}
	const auto first = teller.Next(known);
	const auto second = teller.Next(known);
	REQUIRE(first && second);
	CHECK(first->pieces.size() == Protocol::MAX_CLEARED_PIECES);
	CHECK(second->pieces.size() == 1);
	CHECK(!teller.Next(known));
}

TEST("cleared away: a game hides only what it would let its own player scrap there, and nothing that moves or holds something")
{
	CHECK(ClearedAway::Judge(Junk()) == Verdict::kHide);
	CHECK(ClearedAway::Judge({}) == Verdict::kNotOurs);
	CHECK(With([](auto& a_f) { a_f.ownPiece = false; }) == Verdict::kNotOurs);  // built, or a copy
	CHECK(With([](auto& a_f) { a_f.actor = true; }) == Verdict::kNotOurs);
	CHECK(With([](auto& a_f) { a_f.standing = false; }) == Verdict::kGone);
	CHECK(With([](auto& a_f) { a_f.inArea = false; }) == Verdict::kElsewhere);
	CHECK(With([](auto& a_f) { a_f.kind = false; }) == Verdict::kNotJunk);
	CHECK(With([](auto& a_f) { a_f.scrappable = false; }) == Verdict::kNotJunk);
	CHECK(With([](auto& a_f) { a_f.quest = true; }) == Verdict::kNotJunk);
	CHECK(With([](auto& a_f) { a_f.switched = true; }) == Verdict::kNotJunk);
	CHECK(With([](auto& a_f) { a_f.scripted = true; }) == Verdict::kNotJunk);
	CHECK(With([](auto& a_f) { a_f.holdsItems = true; }) == Verdict::kHoldsItems);
	CHECK(With([](auto& a_f) { a_f.movable = true; }) == Verdict::kMovable);
	CHECK(With([](auto& a_f) { a_f.combined = true; }) == Verdict::kCombined);  // part of the cell's one mesh: hiding its own 3D shows no change
	for (std::uint8_t i = 0; i < static_cast<std::uint8_t>(Verdict::kCount); ++i) {
		CHECK(std::string_view{ ClearedAway::NameOf(static_cast<Verdict>(i)) } != "?");
	}
}

TEST("cleared away: a body is still when it is fixed or keyframed, whatever else it is")
{
	CHECK(!ClearedAway::Moves(0x1));
	CHECK(!ClearedAway::Moves(0x4));
	CHECK(!ClearedAway::Moves(0x4001));
	CHECK(ClearedAway::Moves(0x2));
	CHECK(ClearedAway::Moves(0xA));  // dynamic and awake
	CHECK(ClearedAway::Moves(0));
}

TEST("cleared away: pieces that wait for their bodies never keep the ones after them from being hidden")
{
	using ClearedAway::Judging;
	constexpr std::size_t   PER_FRAME = 48;
	constexpr auto          FRAME = std::chrono::milliseconds(50);
	constexpr std::uint32_t WAITING = 3000;  // more than a second's frames have turns for
	Judging                 judging;
	auto                    now = Judging::Clock::time_point{} + std::chrono::hours(1);
	std::uint32_t           asked = 0;
	bool                    made = false;
	// One frame over all of them, the one that can be hidden last; whether the look came to its end.
	const auto frame = [&](std::uint32_t a_waiting, bool& a_hidden) {
		judging.Begin(now, PER_FRAME);
		std::uint32_t before = asked;
		for (std::uint32_t piece = 1; piece <= a_waiting + 1; ++piece) {
			const bool last = piece > a_waiting;
			const auto verdict = judging.Of(
				piece, 0x1000 + piece, [&] { ++asked; return last || made ? Verdict::kHide : Verdict::kWaits; }, [] { return true; });
			CHECK(asked - before <= PER_FRAME);
			if (!verdict) {
				return false;
			}
			a_hidden = a_hidden || (last && *verdict == Verdict::kHide);
		}
		judging.End();
		return true;
	};
	const auto look = [&](std::uint32_t a_waiting) {
		bool hidden = false;
		for (std::uint32_t frames = 1; frames <= a_waiting / PER_FRAME + 2; ++frames, now += FRAME) {
			if (frame(a_waiting, hidden)) {
				return hidden;
			}
		}
		return false;
	};
	for (const auto waiting : { 47u, 48u, 49u, 200u, WAITING }) {
		judging.Clear();
		CHECK(look(waiting));
	}

	// Within the second nobody is asked again; past it each is, and hidden once its bodies are made.
	judging.Clear();
	CHECK(look(60));
	const auto once = asked;
	CHECK(look(60));
	CHECK(asked == once);
	made = true;
	now += Judging::WAIT;
	CHECK(look(60));
	CHECK(asked == once + 60);
	CHECK(judging.Counts()[static_cast<std::size_t>(Verdict::kHide)] == 61);
}

TEST("cleared away: a piece is judged once for its 3D, again after a while when it was left standing, and forgotten once it is gone")
{
	using ClearedAway::Judging;
	Judging       judging;
	auto          now = Judging::Clock::time_point{} + std::chrono::hours(1);
	std::uint32_t asked = 0;
	Verdict       says = Verdict::kHoldsItems;
	bool          still = true;
	const auto    ask = [&](std::uintptr_t a_root) {
		judging.Begin(now, 1);
		const auto verdict = judging.Of(TREE, a_root, [&] { ++asked; return says; }, [&] { return still; });
		judging.End();
		return verdict;
	};
	CHECK(ask(1) == Verdict::kHoldsItems);
	says = Verdict::kHide;
	now += std::chrono::seconds(5);
	CHECK(ask(1) == Verdict::kHoldsItems);
	CHECK(asked == 1);
	CHECK(ask(2) == Verdict::kHide);  // its cell came again: another 3D
	now += Judging::LOOK_AGAIN;
	CHECK(ask(2) == Verdict::kHide);
	CHECK(asked == 2);  // a hidden one's bodies are not asked again
	still = false;      // a quest took hold of it
	CHECK(ask(2) == Verdict::kNotJunk);
	CHECK(asked == 2);
	judging.Begin(now, 1);
	judging.End();
	CHECK(judging.Counts() == decltype(judging.Counts()){});
}

TEST("cleared pieces: the workbench a piece is cleared at")
{
	Book book;
	book.Take({ SANCTUARY, true, { TREE } });
	book.Take({ RED_ROCKET, true, { WRECK } });
	CHECK(book.BenchOf(TREE) == SANCTUARY);
	CHECK(book.BenchOf(WRECK) == RED_ROCKET);
	CHECK(book.BenchOf(HEAP) == 0);
	book.ForgetAt(RED_ROCKET);
	CHECK(book.BenchOf(WRECK) == 0);
}

TEST("cleared away: only at a settlement another friend's game runs, in a session, with the switch on")
{
	CHECK(ClearedAway::HidesAt(true, true, 2, 1));
	CHECK(!ClearedAway::HidesAt(true, true, 1, 1));  // our own
	CHECK(!ClearedAway::HidesAt(true, true, 0, 1));  // the host's, or nobody's
	CHECK(!ClearedAway::HidesAt(false, true, 2, 1));
	CHECK(!ClearedAway::HidesAt(true, false, 2, 1));
}

TEST("cleared away: what stands again, and a settlement whose runner changed, are shown again")
{
	Book book;
	book.Take({ SANCTUARY, true, { TREE, WRECK } });
	PutAway::Away away;
	const auto    look = [&](const Pieces& a_looked) {
		away.Begin();
		for (const auto bench : a_looked) {
			if (const auto pieces = book.At(bench)) {
				for (const auto piece : *pieces) {
					away.Want(piece, bench, piece + 1u);
				}
			}
		}
		Pieces shown;
		for (const auto& release : away.End(a_looked, book.Benches())) {
			shown.push_back(release.ref);
		}
		return shown;
	};
	CHECK(look({ SANCTUARY }).empty());
	CHECK(away.Has(TREE));
	CHECK(look({}).empty());  // its cells not loaded: kept
	book.Take({ SANCTUARY, false, { TREE } });
	CHECK((look({ SANCTUARY }) == Pieces{ TREE }));
	book.ForgetAt(SANCTUARY);
	CHECK((look({}) == Pieces{ WRECK }));
	CHECK(away.Size() == 0);
}

TEST("server cleared pieces: the runner's word alone is taken, passed on once, and a joiner gets it after the runners")
{
	Fixture f{ Hosted() };
	f.fake->SetLocal(1);
	JoinAs(f, 1, "Host", HOST);
	const auto bob = JoinAs(f, 2, "Bob", 0x22);
	JoinAs(f, 3, "Carol", 0x33);
	At(f, 1, 500000.0f);
	At(f, 2, 1000.0f);
	At(f, 3, 500000.0f);
	Owns(f, 1, {});
	Tells(f, 2, true, { TREE });  // nobody runs it yet
	Owns(f, 2, { SANCTUARYS });
	Clear(f, { 1, 2, 3 });
	Tells(f, 3, true, { TREE });              // not theirs to say
	Tells(f, 1, true, { TREE });              // nor the host's
	Tells(f, 2, true, { TREE }, RED_ROCKET);  // nor at another place
	CHECK(Heard(Received(f, 1)).empty());
	CHECK(Heard(Received(f, 2)).empty());
	Tells(f, 2, true, { TREE, WRECK });
	Tells(f, 2, true, { TREE });
	const Told told{ { SANCTUARY, true, { TREE, WRECK } } };
	CHECK(Heard(Received(f, 1)) == told);
	CHECK(Heard(Received(f, 3)) == told);
	CHECK(Heard(Received(f, 2)).empty());  // knows its own

	f.fake->Drop(2);  // what they built stands on, and so does this
	JoinAs(f, 4, "Dave", 0x44);
	const auto got = Received(f, 4);
	CHECK(Heard(got) == told);
	const auto at = [&](MT a_type) { return std::ranges::find_if(got, [&](const auto& a_packet) { return Protocol::PeekType(a_packet) == a_type; }); };
	CHECK(at(MT::kSettlementRunners) < at(MT::kClearedPieces));

	// Back, with a save in which the tree stands: their game hears what the session knows, and says so.
	CHECK(JoinAs(f, 5, "Bob", 0x22) == bob);
	CHECK(Heard(Received(f, 5)) == told);
	Clear(f, { 1 });
	Tells(f, 5, false, { TREE });
	CHECK((Heard(Received(f, 1)) == Told{ { SANCTUARY, false, { TREE } } }));
}

TEST("server cleared pieces: forgotten as the settlement's runner changes")
{
	Fixture f{ Hosted() };
	f.fake->SetLocal(1);
	JoinAs(f, 1, "Host", HOST);
	JoinAs(f, 2, "Bob", 0x22);
	At(f, 1, 500000.0f);
	At(f, 2, 500000.0f);
	Owns(f, 1, {});
	Owns(f, 2, { SANCTUARYS });
	Tells(f, 2, true, { TREE });
	Owns(f, 1, { SANCTUARYS });  // nobody stands there: the host's from now on
	Tells(f, 2, true, { WRECK });
	JoinAs(f, 3, "Carol", 0x33);
	CHECK(Heard(Received(f, 3)).empty());
}

TEST("server cleared pieces: nothing is taken with the shared workshop off")
{
	Fixture f{ Hosted(false) };
	f.fake->SetLocal(1);
	JoinAs(f, 1, "Host", HOST);
	JoinAs(f, 2, "Bob", 0x22);
	Owns(f, 1, {});
	Owns(f, 2, { SANCTUARYS });
	Clear(f, { 1 });
	Tells(f, 2, true, { TREE });
	CHECK(Heard(Received(f, 1)).empty());
}

TEST("cleared away: what isn't junk says which of the reasons it is, the script last")
{
	auto facts = Junk();
	facts.quest = facts.switched = facts.scripted = true;
	facts.scrappable = facts.kind = false;
	const auto why = [&] { return std::string_view{ ClearedAway::WhyNotJunk(facts) }; };
	CHECK(why() == "otherKind");
	facts.kind = true;
	CHECK(why() == "notScrappable");
	facts.scrappable = true;
	CHECK(why() == "quest");
	facts.quest = false;
	CHECK(why() == "switched");
	facts.switched = false;
	CHECK(why() == "scripted");
	CHECK(ClearedAway::Judge(facts) == Verdict::kNotJunk);
}
