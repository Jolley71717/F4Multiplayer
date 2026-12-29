#include "Test.h"

#include "game/RackGearShare.h"

#include <set>

// The armor on armor racks: a friend sees it, and nobody but the rack's builder ever has it.
using namespace std::chrono_literals;
using RackGearShare::Clock;
using RackGearShare::Dressed;
using RackGearShare::Entry;
using RackGearShare::Given;
using RackGearShare::Hear;
using RackGearShare::Heard;
using RackGearShare::Judge;
using RackGearShare::Key;
using RackGearShare::Now;
using RackGearShare::Reporter;
using RackGearShare::Stack;
using RackGearShare::Step;
using RackGearShare::Take;
using RackGearShare::Taking;
using There = Dressed::There;

namespace
{
	constexpr std::uint32_t RACK = 0xFF000900;
	constexpr std::uint32_t COPY = 0xFF000A00;
	constexpr std::uint32_t HELMET = 0x000787D9;
	constexpr std::uint32_t CHEST = 0x000787DA;
	constexpr std::uint32_t MOD_A = 0x0011E000;
	constexpr std::uint32_t MOD_B = 0x0011E001;
	const auto              START = Clock::time_point{ 1000s };

	Entry Wearing(std::uint32_t a_rack, std::vector<std::uint32_t> a_items) { return { a_rack, std::move(a_items), {} }; }
	constexpr Now GOOD{ .handle = 7, .alive = true, .shut = true, .ready = true, .wears = true };

	const auto KEEPS = [](std::uint32_t) { return false; };

	// A copy dressed in a helmet.
	void Dress(Dressed& a_book, std::uint32_t a_id, Clock::time_point a_at, std::uint32_t a_handle = 7)
	{
		a_book.Begin(a_id, { 2, RACK }, a_handle, 0x1234, Wearing(RACK, { HELMET }), a_at).given = { { HELMET, 1, {} } };
	}
}

TEST("rack gear: our racks are said as they change, and all of them when someone joins")
{
	Reporter   reporter;
	const auto look = [&](std::vector<Entry> a_racks, Clock::time_point a_at) { return reporter.Look(a_racks, KEEPS, a_at); };
	auto       out = look({ Wearing(RACK, { CHEST, HELMET, HELMET }), Wearing(RACK + 1, {}) }, START);
	REQUIRE(out.size() == 1);  // the bare one needs no word
	CHECK((out[0].items == std::vector<std::uint32_t>{ HELMET, CHEST }));
	CHECK(!reporter.Due(START));
	CHECK(reporter.Due(START + RackGearShare::LOOK_EVERY));
	CHECK(look({ Wearing(RACK, { HELMET, CHEST }) }, START + 1s).empty());  // the same, in another order
	out = look({ Wearing(RACK, { HELMET }) }, START + 2s);
	REQUIRE(out.size() == 1);
	CHECK(out[0].items.size() == 1);
	out = look({ Wearing(RACK, {}) }, START + 3s);
	REQUIRE(out.size() == 1);  // bared: that is said
	CHECK(out[0].items.empty());
	look({ Wearing(RACK, { HELMET }), Wearing(RACK + 1, { CHEST }) }, START + 4s);
	reporter.SendAll();
	CHECK(look({}, START + 5s).size() == 2);  // also those not loaded now, as they were last read
	CHECK(look({}, START + 6s).empty());
	CHECK(look({}, START + 5s + RackGearShare::SAY_ALL_EVERY).size() == 2);
}

TEST("rack gear: a rack scrapped is said no more, and there is a limit")
{
	Reporter reporter;
	std::vector<Entry> many;
	for (std::uint32_t i = 0; i < RackGearShare::MAX_RACKS + 5; ++i) {
		many.push_back(Wearing(RACK + i, { HELMET }));
	}
	CHECK(reporter.Look(many, KEEPS, START).size() == RackGearShare::MAX_RACKS);
	reporter.SendAll();
	CHECK(reporter.Look({}, [](std::uint32_t a_ref) { return a_ref != RACK; }, START + 1s).size() == 1);
	CHECK(reporter.Has(RACK));
	CHECK(!reporter.Has(RACK + 1));
}

TEST("rack gear: packets hold only so many racks")
{
	const std::vector<Entry> many(Protocol::MAX_RACK_GEAR * 2 + 1, Wearing(RACK, { HELMET }));
	const auto               chunks = RackGearShare::Chunks(many);
	REQUIRE(chunks.size() == 3);
	CHECK(chunks[0].size() == Protocol::MAX_RACK_GEAR);
	CHECK(chunks[2].size() == 1);
	CHECK(RackGearShare::Chunks({}).empty());
}

TEST("rack gear: what is said of a rack this game built is refused, whoever it is said to be from")
{
	Heard heard;
	CHECK(heard.Set(1, 1, Wearing(RACK, { HELMET }), false, false) == Hear::kOurs);  // as our own
	CHECK(heard.Set(1, 0, Wearing(RACK, { HELMET }), false, false) == Hear::kOurs);  // as nobody's
	CHECK(heard.Set(1, 2, Wearing(RACK, { HELMET }), true, false) == Hear::kOurs);   // our rack, under a friend's name
	CHECK(heard.Size() == 0);
	CHECK(heard.Set(1, 2, Wearing(RACK, { HELMET }), true, true) == Hear::kKept);  // the friend's rack has the same number: theirs
	CHECK(heard.Set(1, 2, Wearing(RACK + 1, { HELMET }), false, false) == Hear::kKept);  // before its copy stands here
	REQUIRE(heard.Of({ 2, RACK }));
	CHECK(!heard.Of({ 1, RACK }));
	CHECK(!heard.Of({ 3, RACK }));
}

TEST("rack gear: a friend's racks are kept to a limit each, and forgotten with them")
{
	Heard heard;
	for (std::uint32_t i = 0; i < RackGearShare::MAX_RACKS; ++i) {
		CHECK(heard.Set(1, 2, Wearing(RACK + i, { HELMET }), false, false) == Hear::kKept);
	}
	CHECK(heard.Set(1, 2, Wearing(RACK + RackGearShare::MAX_RACKS, { HELMET }), false, false) == Hear::kFull);
	CHECK(heard.Set(1, 2, Wearing(RACK, {}), false, false) == Hear::kKept);  // one known still changes
	CHECK(!heard.Of({ 2, RACK }));                                           // bare
	CHECK(heard.Set(1, 3, Wearing(RACK, { CHEST }), false, false) == Hear::kKept);  // another player's are their own
	heard.ForgetPlayer(2);
	CHECK(heard.Size() == 1);
	heard.Forget({ 3, RACK });
	CHECK(heard.Size() == 0);
}

TEST("rack gear: a copy is dressed only while shut, alive and settled")
{
	Dressed    book;
	const auto want = Wearing(RACK, { HELMET });
	CHECK(book.Next(COPY, GOOD, &want, START) == Step::kDress);
	CHECK(book.Next(COPY, GOOD, nullptr, START) == Step::kNone);
	auto now = GOOD;
	now.shut = false;
	CHECK(book.Next(COPY, now, &want, START) == Step::kNone);
	now = GOOD;
	now.alive = false;
	CHECK(book.Next(COPY, now, &want, START) == Step::kNone);
	now = GOOD;
	now.ready = false;
	CHECK(book.Next(COPY, now, &want, START) == Step::kNone);
}

TEST("rack gear: a dressed copy that opens is emptied, and one that dies is made again")
{
	Dressed    book;
	const auto want = Wearing(RACK, { HELMET });
	Dress(book, COPY, START);
	CHECK(book.Size() == 1);
	CHECK(book.Next(COPY, GOOD, &want, START + 5s) == Step::kNone);
	auto now = GOOD;
	now.shut = false;
	CHECK(book.Next(COPY, now, &want, START) == Step::kEmpty);
	now.ready = false;  // that waits for nothing
	CHECK(book.Next(COPY, now, &want, START) == Step::kEmpty);
	now = GOOD;
	now.alive = false;
	CHECK(book.Next(COPY, now, &want, START) == Step::kRemake);
	now = GOOD;
	now.handle = 8;  // another reference under its number
	CHECK(book.Next(COPY, now, &want, START) == Step::kEmpty);
	CHECK(book.Next(COPY, GOOD, nullptr, START) == Step::kEmpty);  // its builder bared the rack, or left
	book.Emptied(COPY);
	CHECK(book.Size() == 0);
	CHECK(book.Next(COPY, GOOD, nullptr, START + 5s) == Step::kNone);
}

TEST("rack gear: a change is put on after a moment, and one that does not hold is given up")
{
	Dressed    book;
	const auto want = Wearing(RACK, { HELMET });
	const auto other = Wearing(RACK, { CHEST });
	Dress(book, COPY, START);
	CHECK(book.Next(COPY, GOOD, &other, START + 10ms) == Step::kNone);
	CHECK(book.Next(COPY, GOOD, &other, START + RackGearShare::DRESS_GAP) == Step::kDress);
	auto now = GOOD;
	now.wears = false;
	int  dressed = 1;
	auto at = START;
	for (int i = 0; i < 10; ++i) {
		at += 2s;
		if (book.Next(COPY, now, &want, at) == Step::kDress) {
			Dress(book, COPY, at);
			++dressed;
		}
	}
	CHECK(dressed == RackGearShare::MAX_TRIES);
	CHECK(book.Next(COPY, now, &other, at + 2s) == Step::kDress);  // something else to wear: tried anew, as often
	CHECK(book.Begin(COPY, { 2, RACK }, 7, 0x1234, other, at + 2s).tries == 1);
}

TEST("rack gear: a player who has the same helmet keeps exactly theirs")
{
	const std::vector<Given> given{ { HELMET, 1, { MOD_A } } };
	// Theirs is worn: its own stack, and ours beside it.
	CHECK((Judge(given, HELMET, 1, { { 1, { MOD_A }, true }, { 1, { MOD_A } } }) == Taking{ Take::kTake, 1, 1 }));
	// Theirs lay in the same stack: one of the two goes, one stays.
	CHECK((Judge(given, HELMET, 1, { { 2, { MOD_A } } }) == Taking{ Take::kTake, 0, 1 }));
	// Theirs has other mods.
	CHECK((Judge(given, HELMET, 1, { { 1, { MOD_B } }, { 1, { MOD_A } } }) == Taking{ Take::kTake, 1, 1 }));
	CHECK((Judge(given, HELMET, 1, { { 1, {} }, { 1, { MOD_A } } }) == Taking{ Take::kTake, 1, 1 }));
}

TEST("rack gear: where it can't be told apart, nothing is taken")
{
	const std::vector<Given> given{ { HELMET, 1, { MOD_A } } };
	CHECK(Judge(given, HELMET, 1, { { 1, { MOD_A } }, { 1, { MOD_A } } }).what == Take::kUnsure);
	CHECK(Judge(given, HELMET, 1, { { 1, { MOD_A }, true } }).what == Take::kUnsure);  // only theirs, worn
	CHECK(Judge(given, HELMET, 1, { { 1, { MOD_B } } }).what == Take::kUnsure);
	CHECK(Judge(given, HELMET, 1, {}).what == Take::kUnsure);
}

TEST("rack gear: only what we gave is taken back, never more, never twice")
{
	Dressed book;
	Dress(book, COPY, START);
	const std::vector<Stack> pile{ { 5, {} } };
	CHECK(Judge(book.Find(COPY)->given, CHEST, 1, pile).what == Take::kNotOurs);
	CHECK(Judge(book.Find(COPY)->given, HELMET, 0, pile).what == Take::kNotOurs);
	const auto taking = Judge(book.Find(COPY)->given, HELMET, 5, pile);
	CHECK((taking == Taking{ Take::kTake, 0, 1 }));  // five left, one was ours
	book.TakenBack(COPY, HELMET, taking.count);
	CHECK(Judge(book.Find(COPY)->given, HELMET, 1, pile).what == Take::kNotOurs);
	// Two of ours, one of them out: one is taken, not both. Both out, and no stack holds both: nothing.
	const std::vector<Given> two{ { HELMET, 2, {} } };
	CHECK((Judge(two, HELMET, 1, pile) == Taking{ Take::kTake, 0, 1 }));
	CHECK(Judge(two, HELMET, 2, { { 1, {} } }).what == Take::kUnsure);
}

TEST("rack gear: what is put into a bare copy goes back before the copy is dressed")
{
	constexpr std::uint32_t PLAYER = 0x14;
	Dressed                 book;
	RackGearShare::Moves    moves;
	moves.Watch({ COPY });  // it stands, bare
	const auto want = Wearing(RACK, { HELMET });

	// A script takes our player's helmet, the very kind the rack wears, and puts it in.
	std::uint32_t pockets = 0;
	std::uint32_t inCopy = 1;
	CHECK(moves.Note(PLAYER, COPY, HELMET, 1, 0));

	// A look: the moves first, then the dressing, which empties the copy.
	const auto look = [&](Clock::time_point a_at) {
		for (const auto& move : moves.Take()) {
			CHECK((move == RackGearShare::Move{ .copy = COPY, .other = PLAYER, .item = HELMET, .count = 1, .in = true }));
			std::vector<Stack> stacks;
			if (book.Size() != 0) {
				stacks.push_back({ 1, {}, true });  // ours, worn
			}
			stacks.push_back({ inCopy, {} });
			const auto back = RackGearShare::JudgeReturn(book.GivenOf(COPY), move.item, move.count, stacks);
			REQUIRE(back);
			CHECK(*back == stacks.size() - 1);
			--inCopy;
			++pockets;
		}
		if (book.Next(COPY, GOOD, &want, a_at) == Step::kDress) {
			CHECK(inCopy == 0);  // nothing of theirs goes with the emptying
			Dress(book, COPY, a_at);
		}
	};
	look(START);
	CHECK(book.Size() == 1);
	CHECK(pockets == 1);

	// And once it is dressed, as before: ours stays on it.
	--pockets;
	++inCopy;
	CHECK(moves.Note(PLAYER, COPY, HELMET, 1, 0));
	look(START + 5s);
	CHECK(pockets == 1);
	CHECK(book.Size() == 1);
	CHECK(moves.Take().empty());
}

TEST("rack gear: only moves at a copy that stands are noted, and only those someone made")
{
	RackGearShare::Moves moves;
	CHECK(!moves.Note(0x14, COPY, HELMET, 1, 0));
	moves.WatchToo(COPY);  // just made
	CHECK(moves.Watched() == 1);
	CHECK(moves.Note(0x14, COPY, HELMET, 1, 0));
	CHECK(!moves.Note(0x14, COPY + 1, HELMET, 1, 0));
	CHECK(moves.Note(0, COPY, HELMET, 1, 0));  // from nowhere: nobody misses it
	CHECK(moves.Note(COPY, 0, HELMET, 1, 0));  // used up
	CHECK(moves.Take().size() == 1);
	CHECK(moves.Note(COPY, 0, HELMET, 1, 0xFF000B00));  // into the world
	CHECK(!moves.Take().front().in);
	for (std::size_t i = 0; i < RackGearShare::Moves::MAX + 5; ++i) {
		moves.Note(0x14, COPY, HELMET, 1, 0);
	}
	CHECK(moves.Take().size() == RackGearShare::Moves::MAX);
	moves.Clear();
	CHECK(!moves.Note(0x14, COPY, HELMET, 1, 0));
}

TEST("rack gear: what goes back is never ours")
{
	const std::vector<Given> given{ { HELMET, 1, { MOD_A } } };
	CHECK(RackGearShare::JudgeReturn(given, HELMET, 1, { { 1, { MOD_A }, true }, { 1, { MOD_B } } }) == 1u);
	CHECK(RackGearShare::JudgeReturn(given, HELMET, 1, { { 1, { MOD_A }, true }, { 1, { MOD_A } } }) == 1u);
	// Ours came off it: the one with other mods is theirs, wherever it lies.
	CHECK(RackGearShare::JudgeReturn(given, HELMET, 1, { { 1, { MOD_A } }, { 1, { MOD_B } } }) == 1u);
	CHECK(!RackGearShare::JudgeReturn(given, HELMET, 1, { { 1, { MOD_A }, true } }));
	CHECK(!RackGearShare::JudgeReturn(given, HELMET, 2, { { 1, { MOD_B } } }));
	CHECK(!RackGearShare::JudgeReturn(given, HELMET, 0, { { 1, { MOD_B } } }));
	CHECK(RackGearShare::JudgeReturn({}, CHEST, 3, { { 3, {} } }) == 0u);
}

TEST("rack gear: a copy whose cell unloads dressed has its record dropped, and is made again")
{
	Dressed book;
	Dress(book, COPY, START);
	Dress(book, COPY + 1, START);
	Dress(book, COPY + 2, START);
	Dress(book, COPY + 3, START);
	book.Emptied(COPY + 3);  // bare as its cell went: its record holds nothing of a friend's
	std::set<std::uint32_t> dropped;
	const auto              there = [](std::uint32_t a_id) { return a_id == COPY ? There::kLoaded : a_id == COPY + 2 ? There::kDeleted : There::kUnloaded; };
	const auto              drop = [&](std::uint32_t a_id, const Dressed::Copy& a_copy) {
		CHECK((a_copy.key == Key{ 2, RACK }));
		CHECK(a_copy.base == 0x1234);
		dropped.insert(a_id);
	};
	CHECK(book.Gone(there, drop) == 1);
	CHECK((dropped == std::set{ COPY + 1 }));
	CHECK(book.Find(COPY));
	CHECK(!book.Find(COPY + 1));
	CHECK(!book.Find(COPY + 2));
	CHECK(book.Gone(there, drop) == 0);  // once
}

namespace
{
	// A world of copies, each with things on it or not, and what a save would hold.
	struct SaveWorld
	{
		std::set<std::uint32_t> worn;      // dressed, in the world
		std::set<std::uint32_t> records;   // dressed, in the record of a cell that is not loaded
		std::set<std::uint32_t> stubborn;  // the game takes nothing out of these
		std::set<std::uint32_t> remade;

		Dressed::Saved Save(Dressed& a_book)
		{
			return a_book.BeforeSave([&](std::uint32_t a_id) { return records.contains(a_id) ? There::kUnloaded : There::kLoaded; },
				[&](std::uint32_t a_id, const Dressed::Copy&) {
					records.erase(a_id);
					remade.insert(a_id);
				},
				[&](std::uint32_t a_id) {
					if (stubborn.contains(a_id)) {
						return false;
					}
					worn.erase(a_id);
					return true;
				},
				[&](std::uint32_t a_id, const Dressed::Copy&) {
					worn.erase(a_id);
					remade.insert(a_id);
				},
				START + 10s);
		}
	};
}

TEST("rack gear: a save holds no dressed copy: it is emptied first")
{
	Dressed   book;
	SaveWorld world{ .worn = { COPY } };
	Dress(book, COPY, START);
	const auto saved = world.Save(book);
	CHECK(world.worn.empty());
	CHECK(world.remade.empty());
	CHECK(saved.emptied == 1);
	const auto want = Wearing(RACK, { HELMET });
	CHECK(book.Next(COPY, GOOD, &want, START + 10s) == Step::kNone);  // not while the save is written
	book.SaveDone();
	CHECK(book.Next(COPY, GOOD, &want, START + 10s) == Step::kDress);  // and then at once
}

TEST("rack gear: a save holds no dressed copy: one the game won't empty is taken out")
{
	Dressed   book;
	SaveWorld world{ .worn = { COPY, COPY + 1 }, .stubborn = { COPY } };
	Dress(book, COPY, START);
	Dress(book, COPY + 1, START);
	const auto saved = world.Save(book);
	CHECK(world.worn.empty());
	CHECK((world.remade == std::set{ COPY }));
	CHECK(saved.takenOut == 1);
	CHECK(saved.emptied == 1);
	CHECK(book.Size() == 0);
}

TEST("rack gear: a save holds no dressed copy: nor the record of one whose cell just unloaded")
{
	Dressed   book;
	SaveWorld world{ .records = { COPY } };
	Dress(book, COPY, START);
	const auto saved = world.Save(book);
	CHECK(world.records.empty());
	CHECK((world.remade == std::set{ COPY }));
	CHECK(saved.dropped == 1);
}

TEST("rack gear: a save never told done lets the racks be dressed again after a while")
{
	Dressed   book;
	SaveWorld world;
	world.Save(book);
	const auto want = Wearing(RACK, { HELMET });
	CHECK(book.Next(COPY, GOOD, &want, START + 11s) == Step::kNone);
	CHECK(book.Next(COPY, GOOD, &want, START + 10s + RackGearShare::SAVE_QUIET) == Step::kDress);
}
