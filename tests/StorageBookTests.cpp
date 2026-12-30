// The server's book of shared storage: who keeps a home's or a settlement's container, what it holds, and whether a
// friend's take or put at their copy may go through. Whatever the book can't check is refused.

#include "Test.h"

#include "StorageBook.h"

namespace
{
	using StorageBook::Book;
	using StorageBook::Listed;
	using StorageBook::Verdict;
	using StorageBook::Viewed;

	constexpr std::uint32_t HOST = 1;
	constexpr std::uint32_t FRIEND = 2;
	constexpr std::uint32_t OTHER = 3;
	constexpr std::uint32_t CHEST = 0x0001'2345;
	constexpr std::uint32_t BOX = 0x0001'2346;
	constexpr std::uint32_t STIMPAK = 0x0002'3736;
	constexpr std::uint32_t WATER = 0x0004'835D;

	Protocol::StorageListing Listing(std::uint32_t a_container, std::uint32_t a_asOf, std::vector<Protocol::StorageStack> a_stacks)
	{
		return { a_container, a_asOf, std::move(a_stacks) };
	}

	Protocol::ContainerChange Take(std::uint32_t a_item, std::int32_t a_count, std::uint32_t a_container = CHEST)
	{
		return { a_container, a_item, -a_count };
	}

	Protocol::ContainerChange Put(std::uint32_t a_item, std::int32_t a_count, std::uint32_t a_container = CHEST)
	{
		return { a_container, a_item, a_count };
	}

	// A session's numbered changes, as the server keeps them.
	struct Log
	{
		std::vector<Protocol::IndexedContainerChange> changes;

		Protocol::IndexedContainerChange Add(std::uint32_t a_player, const Protocol::ContainerChange& a_change)
		{
			changes.push_back({ static_cast<std::uint32_t>(changes.size()), a_player, a_change });
			return changes.back();
		}

		[[nodiscard]] std::uint32_t Next() const { return static_cast<std::uint32_t>(changes.size()); }
	};

	// The host lists a chest of 5 stimpaks, and a friend opens it.
	Book Opened(Log& a_log)
	{
		Book book;
		CHECK(book.List(HOST, true, Listing(CHEST, a_log.Next(), { { STIMPAK, 5 } }), a_log.changes) == Listed::kClaimed);
		CHECK(book.Open(FRIEND, CHEST, a_log.Next()).kind == Viewed::Kind::kShown);
		return book;
	}
}

TEST("storage book: only the host's game claims a container, and a claim lists what it holds")
{
	Log  log;
	Book book;
	bool changed = false;
	CHECK(book.List(FRIEND, false, Listing(CHEST, 0, { { STIMPAK, 5 } }), log.changes, &changed) == Listed::kNotHost);
	CHECK(!changed);
	CHECK(!book.KeeperOf(CHEST));
	CHECK(book.List(HOST, true, Listing(CHEST, 0, { { STIMPAK, 5 }, { WATER, 2 } }), log.changes, &changed) == Listed::kClaimed);
	CHECK(changed);
	CHECK(book.KeeperOf(CHEST) == HOST);
	CHECK(book.Held(CHEST, STIMPAK) == 5);
	CHECK(book.Held(CHEST, WATER) == 2);
	CHECK(book.List(HOST, true, Listing(CHEST, 0, { { STIMPAK, 4 } }), log.changes, &changed) == Listed::kTaken);
	CHECK(!changed);  // listed again: the same owner, nothing for the games to hear
	CHECK(book.Held(CHEST, STIMPAK) == 4);
	CHECK(book.Held(CHEST, WATER) == 0);  // a listing is the whole of it
}

TEST("storage book: a container nobody keeps is an ordinary one, and the keeper's own moves always go through")
{
	Log  log;
	Book book;
	CHECK(book.Check(FRIEND, Take(STIMPAK, 1)) == Verdict::kNotStorage);
	book.List(HOST, true, Listing(CHEST, 0, {}), log.changes);
	CHECK(book.Check(HOST, Take(STIMPAK, 99)) == Verdict::kKeeper);
	CHECK(book.Check(HOST, { CHEST, Protocol::CONTAINER_EMPTIED, 0 }) == Verdict::kKeeper);
	CHECK(book.Check(FRIEND, Take(STIMPAK, 1, BOX)) == Verdict::kNotStorage);
}

TEST("storage book: a friend's move counts only while their menu is open on it")
{
	Log  log;
	Book book;
	book.List(HOST, true, Listing(CHEST, 0, { { STIMPAK, 5 } }), log.changes);
	CHECK(book.Check(FRIEND, Take(STIMPAK, 1)) == Verdict::kNotViewing);  // their copy's own old contents: theirs, not the chest's
	CHECK(book.Check(FRIEND, Put(WATER, 1)) == Verdict::kNotViewing);
	const auto shown = book.Open(FRIEND, CHEST, 7);
	CHECK(shown.kind == Viewed::Kind::kShown);
	CHECK(shown.contents == Listing(CHEST, 7, { { STIMPAK, 5 } }));
	CHECK(book.Check(FRIEND, Take(STIMPAK, 1)) == Verdict::kAccept);
	CHECK(book.Check(OTHER, Take(STIMPAK, 1)) == Verdict::kNotViewing);
	book.Close(FRIEND, CHEST);
	CHECK(book.Check(FRIEND, Take(STIMPAK, 1)) == Verdict::kNotViewing);
}

TEST("storage book: a take of more than the chest holds, or of what it lacks, is refused, and an emptied marker never goes")
{
	Log  log;
	auto book = Opened(log);
	CHECK(book.Check(FRIEND, Take(STIMPAK, 5)) == Verdict::kAccept);
	CHECK(book.Check(FRIEND, Take(STIMPAK, 6)) == Verdict::kNotHeld);
	CHECK(book.Check(FRIEND, Take(WATER, 1)) == Verdict::kNotHeld);
	CHECK(book.Check(FRIEND, { CHEST, Protocol::CONTAINER_EMPTIED, 0 }) == Verdict::kNotHeld);
}

TEST("storage book: two friends taking the last stimpaks: the first numbered gets them, the second is refused")
{
	Log  log;
	auto book = Opened(log);
	CHECK(book.Open(OTHER, CHEST, log.Next()).kind == Viewed::Kind::kShown);
	CHECK(book.Check(FRIEND, Take(STIMPAK, 4)) == Verdict::kAccept);
	CHECK(book.Numbered(log.Add(FRIEND, Take(STIMPAK, 4))));
	CHECK(book.Held(CHEST, STIMPAK) == 1);
	CHECK(book.Check(OTHER, Take(STIMPAK, 4)) == Verdict::kNotHeld);
	CHECK(book.Check(OTHER, Take(STIMPAK, 1)) == Verdict::kAccept);
}

TEST("storage book: puts add to what the chest holds, and a put the keeper's game can't hold is refused")
{
	Log  log;
	auto book = Opened(log);
	CHECK(book.Numbered(log.Add(FRIEND, Put(WATER, 3))));
	CHECK(book.Held(CHEST, WATER) == 3);
	CHECK(book.Check(FRIEND, Take(WATER, 3)) == Verdict::kAccept);
	const auto lacksWater = [](std::uint32_t a_keeper, std::uint32_t a_item) { return !(a_keeper == HOST && a_item == WATER); };
	CHECK(book.Check(FRIEND, Put(WATER, 1), lacksWater) == Verdict::kCantHold);
	CHECK(book.Check(FRIEND, Put(STIMPAK, 1), lacksWater) == Verdict::kAccept);
	CHECK(book.Check(FRIEND, Take(WATER, 1), lacksWater) == Verdict::kAccept);  // a take needs nothing of the keeper's game
}

TEST("storage book: a listing counts the friends' moves its keeper's world hadn't had yet, and not the keeper's own")
{
	Log  log;
	auto book = Opened(log);
	const auto asOf = log.Next();
	log.Add(FRIEND, Take(STIMPAK, 2));          // numbered, but the host's world lists before applying it
	log.Add(HOST, Take(STIMPAK, 1));            // the host's own: in its listing already
	log.Add(FRIEND, Put(WATER, 1, BOX));        // another container
	log.Add(FRIEND, { CHEST, Protocol::CONTAINER_EMPTIED, 0 });
	CHECK(book.List(HOST, true, Listing(CHEST, asOf, { { STIMPAK, 4 } }), log.changes) == Listed::kTaken);
	CHECK(book.Held(CHEST, STIMPAK) == 2);
	CHECK(book.Held(CHEST, WATER) == 0);
	// a listing as of a change the server never numbered counts nothing it doesn't have
	CHECK(book.List(HOST, true, Listing(CHEST, 9999, { { STIMPAK, 4 } }), log.changes) == Listed::kTaken);
	CHECK(book.Held(CHEST, STIMPAK) == 4);
}

TEST("storage book: when the keeper's world reloads or they leave, the chest closes to friends until it is listed again")
{
	Log  log;
	auto book = Opened(log);
	CHECK(book.Open(OTHER, CHEST, log.Next()).kind == Viewed::Kind::kShown);
	const auto closed = book.Stale(HOST);
	CHECK(closed.size() == 2);
	CHECK(book.Viewers(CHEST).empty());
	CHECK(!book.Fresh(CHEST));
	CHECK(book.Check(FRIEND, Take(STIMPAK, 1)) == Verdict::kClosed);
	CHECK(book.Check(FRIEND, Put(STIMPAK, 1)) == Verdict::kClosed);
	CHECK(book.Open(FRIEND, CHEST, log.Next()).kind == Viewed::Kind::kClosed);
	CHECK(book.Viewers(CHEST).empty());
	CHECK(book.KeeperOf(CHEST) == HOST);  // still the host's: a friend's copy never becomes the true one
	book.List(HOST, true, Listing(CHEST, log.Next(), { { STIMPAK, 3 } }), log.changes);
	CHECK((book.Open(FRIEND, CHEST, log.Next()).contents.stacks == std::vector<Protocol::StorageStack>{ { STIMPAK, 3 } }));

	const auto gone = book.Left(HOST);
	CHECK(gone.size() == 1);
	CHECK(gone[0].container == CHEST);
	CHECK(gone[0].viewer == FRIEND);
	CHECK(book.Check(FRIEND, Take(STIMPAK, 1)) == Verdict::kClosed);
}

TEST("storage book: a friend leaving stops viewing, and their own containers' listings go stale")
{
	Log  log;
	auto book = Opened(log);
	CHECK(book.Left(FRIEND).empty());
	CHECK(book.Viewers(CHEST).empty());
	CHECK(book.Fresh(CHEST));
}

TEST("storage book: the keeper never views its own chest")
{
	Log  log;
	auto book = Opened(log);
	CHECK(book.Open(HOST, CHEST, 0).kind == Viewed::Kind::kOwn);
	CHECK(book.Open(FRIEND, BOX, 0).kind == Viewed::Kind::kNotStorage);
	CHECK(book.Viewers(CHEST) == std::vector<std::uint32_t>{ FRIEND });
}

TEST("storage book: a numbered take finding the chest short tells the taker once, and nothing else passes for a shortfall")
{
	Log  log;
	auto book = Opened(log);
	const auto take = log.Add(FRIEND, Take(STIMPAK, 3));
	const auto own = log.Add(HOST, Take(STIMPAK, 1));
	const auto put = log.Add(FRIEND, Put(STIMPAK, 1));
	const auto refusal = book.Short(HOST, { take.index, 2 }, log.changes);
	REQUIRE(refusal);
	CHECK(refusal->first == FRIEND);
	CHECK((refusal->second == Protocol::StorageRefusal{ CHEST, STIMPAK, -2, take.index, Protocol::StorageReason::kShort }));
	CHECK(!book.Short(HOST, { take.index, 2 }, log.changes));   // once
	CHECK(!book.Short(HOST, { own.index, 1 }, log.changes));    // the keeper's own
	CHECK(!book.Short(HOST, { put.index, 1 }, log.changes));    // a put
	CHECK(!book.Short(FRIEND, { take.index, 1 }, log.changes)); // not the keeper
	CHECK(!book.Short(HOST, { 999, 1 }, log.changes));          // never numbered
	const auto small = log.Add(FRIEND, Take(STIMPAK, 1));
	CHECK(!book.Short(HOST, { small.index, 2 }, log.changes));  // more than was taken
}

TEST("storage book: what a take found the chest short of is in its count again at once")
{
	Log  log;
	auto book = Opened(log);
	const auto take = log.Add(FRIEND, Take(STIMPAK, 5));
	CHECK(book.Numbered(take));
	CHECK(book.Held(CHEST, STIMPAK) == 0);
	REQUIRE(book.Short(HOST, { take.index, 2 }, log.changes));
	CHECK(book.Held(CHEST, STIMPAK) == 2);
	CHECK(!book.Short(HOST, { take.index, 2 }, log.changes));  // once
	CHECK(book.Held(CHEST, STIMPAK) == 2);
}

TEST("storage book: a shortfall is told again to its taker alone, and only of a take before where their catch-up begins")
{
	Log  log;
	auto book = Opened(log);
	const auto first = log.Add(FRIEND, Take(STIMPAK, 2));
	const auto others = log.Add(OTHER, Take(STIMPAK, 1));
	const auto second = log.Add(FRIEND, Take(STIMPAK, 1));
	REQUIRE(book.Short(HOST, { second.index, 1 }, log.changes));  // whichever comes first
	REQUIRE(book.Short(HOST, { others.index, 1 }, log.changes));
	REQUIRE(book.Short(HOST, { first.index, 1 }, log.changes));

	const auto of = [&](std::uint32_t a_player, std::uint32_t a_before) {
		std::vector<std::uint32_t> indices;
		for (const auto& refusal : book.ShortsOf(a_player, a_before, log.changes)) {
			CHECK(refusal.reason == Protocol::StorageReason::kShort);
			CHECK(refusal.count == -1);
			indices.push_back(refusal.index);
		}
		return indices;
	};
	CHECK((of(FRIEND, log.Next()) == std::vector<std::uint32_t>{ first.index, second.index }));
	CHECK(of(FRIEND, second.index) == std::vector<std::uint32_t>{ first.index });  // the catch-up brings the second, corrected
	CHECK(of(FRIEND, first.index).empty());
	CHECK(of(OTHER, log.Next()) == std::vector<std::uint32_t>{ others.index });
	CHECK(of(HOST, log.Next()).empty());
	CHECK(of(0, log.Next()).empty());
}

TEST("storage book: a take undone before it was found short: what the chest never gave goes out again, and no more")
{
	Log  log;
	auto book = Opened(log);
	const auto take = log.Add(FRIEND, Take(STIMPAK, 3));
	CHECK(book.Numbered(take));
	const auto undone = book.Settle(FRIEND, take.index, false, log.changes);
	REQUIRE(undone);
	CHECK((*undone == Put(STIMPAK, 3)));
	book.Numbered(log.Add(0, *undone));
	CHECK(book.Held(CHEST, STIMPAK) == 5);

	std::int32_t owed = 7;
	CHECK(!book.Unpay(take.index + 1, 1, log.changes, owed));  // undone by nobody
	CHECK(owed == 0);
	const auto out = book.Unpay(take.index, 2, log.changes, owed);
	REQUIRE(out);
	CHECK(owed == 2);
	CHECK((*out == Take(STIMPAK, 2)));
	book.Numbered(log.Add(0, *out));

	// Others had the rest meanwhile: no more than it holds, and the caller is told how many it was.
	book.Numbered(log.Add(OTHER, Take(STIMPAK, 3)));
	CHECK(book.Held(CHEST, STIMPAK) == 0);
	CHECK(!book.Unpay(take.index, 1, log.changes, owed));
	CHECK(owed == 1);
	CHECK(!book.Unpay(take.index, 1, log.changes, owed));  // all of it has gone out
	CHECK(owed == 0);
}

TEST("storage book: what it holds never goes below nothing, and says so when a take found less")
{
	Log  log;
	auto book = Opened(log);
	CHECK(!book.Numbered(log.Add(HOST, Take(STIMPAK, 7))));
	CHECK(book.Held(CHEST, STIMPAK) == 0);
	CHECK(book.Numbered(log.Add(HOST, Put(STIMPAK, 1))));
	CHECK(book.Held(CHEST, STIMPAK) == 1);
}

TEST("storage book: a viewer is sent what it holds after each listing")
{
	Log  log;
	auto book = Opened(log);
	book.Numbered(log.Add(FRIEND, Put(WATER, 2)));
	const auto contents = book.ContentsOf(CHEST, log.Next());
	CHECK(contents == Listing(CHEST, log.Next(), { { STIMPAK, 5 }, { WATER, 2 } }));
	CHECK(book.ContentsOf(BOX, 3) == Listing(BOX, 3, {}));
}

TEST("storage book: owners are kept with the session and come back closed until listed")
{
	Log  log;
	auto book = Opened(log);
	book.List(HOST, true, Listing(BOX, 0, {}), log.changes);
	const auto owners = book.Owners();
	CHECK((owners == std::vector<Protocol::StorageOwner>{ { CHEST, HOST }, { BOX, HOST } }));

	Book restored;
	for (const auto& owner : owners) {
		restored.Restore(owner);
	}
	restored.Restore({ 0xFF00'0001, HOST });  // a runtime reference: never shared
	restored.Restore({ 0x0001'0000, 0 });     // nobody: one given back, not an owner
	CHECK(restored.Owners() == owners);
	CHECK(!restored.Fresh(CHEST));
	CHECK(restored.Check(FRIEND, Take(STIMPAK, 1)) == Verdict::kClosed);
	CHECK(restored.Open(FRIEND, CHEST, 0).kind == Viewed::Kind::kClosed);
	restored.Clear();
	CHECK(restored.Size() == 0);
}

TEST("storage book: a host's game on another PC takes over the old host's containers")
{
	Log  log;
	Book book;
	book.Restore({ CHEST, 41 });
	bool changed = false;
	CHECK(book.List(HOST, true, Listing(CHEST, 0, { { WATER, 1 } }), log.changes, &changed) == Listed::kTaken);
	CHECK(changed);
	CHECK(book.KeeperOf(CHEST) == HOST);
}

TEST("storage book: a full book claims no new container, but lists the ones it has")
{
	Log  log;
	Book book(1);
	CHECK(book.List(HOST, true, Listing(CHEST, 0, {}), log.changes) == Listed::kClaimed);
	CHECK(book.List(HOST, true, Listing(BOX, 0, {}), log.changes) == Listed::kFull);
	CHECK(book.List(HOST, true, Listing(CHEST, 0, { { WATER, 1 } }), log.changes) == Listed::kTaken);
	book.Restore({ BOX, HOST });
	CHECK(book.Size() == 1);
}

TEST("storage book: a put of a new item into a chest of the most stacks a listing holds is refused")
{
	Log  log;
	Book book;
	std::vector<Protocol::StorageStack> stacks;
	for (std::uint32_t i = 0; i < Protocol::MAX_STORAGE_STACKS; ++i) {
		stacks.push_back({ 0x0010'0000 + i, 1 });
	}
	book.List(HOST, true, Listing(CHEST, 0, stacks), log.changes);
	book.Open(FRIEND, CHEST, 0);
	CHECK(book.Check(FRIEND, Put(0x0010'0000, 1)) == Verdict::kAccept);
	CHECK(book.Check(FRIEND, Put(WATER, 1)) == Verdict::kCantHold);
}

TEST("storage book: a settle undoes a friend's own numbered move once, in the true copy, and does it again once their world has it")
{
	Log  log;
	auto book = Opened(log);
	const auto put = log.Add(FRIEND, Put(WATER, 3));
	CHECK(book.Numbered(put));
	const auto take = log.Add(FRIEND, Take(STIMPAK, 2));
	CHECK(book.Numbered(take));
	CHECK(book.Held(CHEST, WATER) == 3);
	CHECK(book.Held(CHEST, STIMPAK) == 3);

	// Their world lacks both: the put comes out of the true copy, the take goes back in.
	const auto unput = book.Settle(FRIEND, put.index, false, log.changes);
	REQUIRE(unput);
	CHECK((*unput == Take(WATER, 3)));
	book.Numbered(log.Add(0, *unput));
	const auto untake = book.Settle(FRIEND, take.index, false, log.changes);
	REQUIRE(untake);
	CHECK((*untake == Put(STIMPAK, 2)));
	book.Numbered(log.Add(0, *untake));
	CHECK(book.Held(CHEST, WATER) == 0);
	CHECK(book.Held(CHEST, STIMPAK) == 5);
	CHECK(book.Reversed(put.index));
	CHECK((book.ReversedOf(FRIEND, 0, log.Next()) == std::vector<std::uint32_t>{ put.index, take.index }));
	CHECK(book.ReversedOf(OTHER, 0, log.Next()).empty());

	// Once each: lacking again changes nothing.
	CHECK(!book.Settle(FRIEND, put.index, false, log.changes));
	CHECK(!book.Settle(FRIEND, take.index, false, log.changes));

	// A later save loaded has them after all: done again, as the undoing did the opposite.
	const auto reput = book.Settle(FRIEND, put.index, true, log.changes);
	REQUIRE(reput);
	CHECK((*reput == Put(WATER, 3)));
	CHECK(!book.Reversed(put.index));
	CHECK(!book.Settle(FRIEND, put.index, true, log.changes));  // has it, and nothing was undone: nothing to do
}

TEST("storage book: a settle names only the sender's own moves at storage another game keeps")
{
	Log  log;
	auto book = Opened(log);
	const auto hostTake = log.Add(HOST, Take(STIMPAK, 1));
	book.Numbered(hostTake);
	const auto otherPut = log.Add(OTHER, Put(WATER, 4));
	book.Numbered(otherPut);
	const auto box = log.Add(FRIEND, Put(WATER, 1, BOX));  // nobody keeps it
	const auto emptied = log.Add(FRIEND, Take(Protocol::CONTAINER_EMPTIED, 1));
	CHECK(!book.Settle(FRIEND, hostTake.index, false, log.changes));
	CHECK(!book.Settle(FRIEND, otherPut.index, false, log.changes));
	CHECK(!book.Settle(FRIEND, box.index, false, log.changes));
	CHECK(!book.Settle(FRIEND, emptied.index, false, log.changes));
	CHECK(!book.Settle(FRIEND, log.Next(), false, log.changes));  // past the log
	CHECK(!book.Settle(HOST, hostTake.index, false, log.changes));  // the keeper's own: its world is the truth
	CHECK(!book.Settle(0, hostTake.index, false, log.changes));
	CHECK(book.Reversals().empty());
	CHECK(book.Held(CHEST, WATER) == 4);
}

TEST("storage book: a put undone gives up no more than the chest holds while listed, all of it while stale")
{
	Log  log;
	auto book = Opened(log);
	const auto put = log.Add(FRIEND, Put(WATER, 3));
	book.Numbered(put);
	book.Numbered(log.Add(OTHER, Take(WATER, 2)));  // another friend took two meanwhile
	const auto unput = book.Settle(FRIEND, put.index, false, log.changes);
	REQUIRE(unput);
	CHECK((*unput == Take(WATER, 1)));
	book.Numbered(log.Add(0, *unput));
	CHECK(book.Held(CHEST, WATER) == 0);
	// Done again, only what the undoing took comes back.
	const auto reput = book.Settle(FRIEND, put.index, true, log.changes);
	REQUIRE(reput);
	CHECK((*reput == Put(WATER, 1)));

	Log  stale;
	auto other = Opened(stale);
	const auto put2 = stale.Add(FRIEND, Put(WATER, 3));
	other.Numbered(put2);
	other.Stale(HOST);
	const auto all = other.Settle(FRIEND, put2.index, false, stale.changes);
	REQUIRE(all);
	CHECK((*all == Take(WATER, 3)));  // the keeper's world applies what is there
}

TEST("storage book: no move made before the claim is undone by a settle; the claim takes back what friends put in, net")
{
	Log        log;
	const auto take = log.Add(FRIEND, Take(STIMPAK, 1));
	const auto put = log.Add(FRIEND, Put(WATER, 2));
	Book       book;
	CHECK(book.List(HOST, true, Listing(CHEST, log.Next(), { { STIMPAK, 4 }, { WATER, 2 } }), log.changes) == Listed::kClaimed);
	CHECK(book.Since(CHEST) == 2);
	CHECK(!book.Settle(FRIEND, take.index, false, log.changes));
	CHECK(!book.Settle(FRIEND, put.index, false, log.changes));  // the claim's to take back
	const auto unput = book.BeforeClaim(CHEST, log.changes);
	REQUIRE(unput.size() == 1);
	CHECK((unput[0].change == Take(WATER, 2)));
	CHECK(unput[0].player == FRIEND);
	CHECK(book.List(HOST, true, Listing(CHEST, log.Next(), { { STIMPAK, 4 } }), log.changes) == Listed::kTaken);  // listed again: no claim
}

TEST("storage book: what a claim takes back of several friends is each one's own, those who put the most first")
{
	Log log;
	log.Add(FRIEND, Put(STIMPAK, 3));
	log.Add(OTHER, Put(STIMPAK, 5));
	log.Add(HOST, Take(STIMPAK, 2));
	Book book;
	REQUIRE(book.List(HOST, true, Listing(CHEST, log.Next(), { { STIMPAK, 6 } }), log.changes) == Listed::kClaimed);
	const auto unput = book.BeforeClaim(CHEST, log.changes);
	REQUIRE(unput.size() == 2);
	CHECK((unput[0].change == Take(STIMPAK, 5)));
	CHECK(unput[0].player == OTHER);
	CHECK((unput[1].change == Take(STIMPAK, 1)));
	CHECK(unput[1].player == FRIEND);
}

TEST("storage book: what a claim takes back is no more than friends put in net, everyone's moves added, or the listing holds")
{
	constexpr std::uint32_t AMMO = 0x0001'F276;
	constexpr std::uint32_t JUNK = 0x0003'0000;
	Log                     log;
	log.Add(FRIEND, Put(STIMPAK, 10));  // put and taken back: nothing (the third review's pair)
	log.Add(FRIEND, Take(STIMPAK, 10));
	log.Add(FRIEND, Put(WATER, 500));  // a quickload loop's puts, three times over
	log.Add(FRIEND, Put(WATER, 500));
	log.Add(FRIEND, Put(WATER, 500));
	log.Add(OTHER, Take(WATER, 200));  // another friend took some of them: theirs now
	log.Add(FRIEND, Put(AMMO, 4));
	log.Add(HOST, Take(AMMO, 3));  // the keeper's own take of them
	log.Add(HOST, Put(JUNK, 9));    // the keeper's own put: its world's
	log.Add(OTHER, Put(JUNK, 2));
	log.Add(FRIEND, Put(JUNK, 1, BOX));  // another container
	log.Add(FRIEND, { CHEST, Protocol::CONTAINER_EMPTIED, -1 });
	Book book;
	REQUIRE(book.List(HOST, true, Listing(CHEST, log.Next(), { { WATER, 1300 }, { AMMO, 1 }, { JUNK, 1 } }), log.changes) == Listed::kClaimed);
	const auto unput = book.BeforeClaim(CHEST, log.changes);
	std::map<std::uint32_t, std::pair<std::int32_t, std::uint32_t>> got;
	for (const auto& one : unput) {
		CHECK(one.change.container == CHEST);
		got[one.change.item] = { one.change.count, one.player };
	}
	CHECK(got.size() == 3);
	CHECK((got[WATER] == std::pair<std::int32_t, std::uint32_t>{ -1300, FRIEND }));  // 1500 put, 200 taken by another
	CHECK((got[AMMO] == std::pair<std::int32_t, std::uint32_t>{ -1, FRIEND }));     // 4 put, the keeper took 3
	CHECK((got[JUNK] == std::pair<std::int32_t, std::uint32_t>{ -1, OTHER }));       // the other friend's 2, the listing holds 1
	CHECK(!got.contains(STIMPAK));
	CHECK(book.BeforeClaim(BOX, log.changes).empty());  // nobody keeps it
}

TEST("storage book: the moves undone come back from the session file, and none is undone twice after it")
{
	Log  log;
	auto book = Opened(log);
	const auto put = log.Add(FRIEND, Put(WATER, 3));
	book.Numbered(put);
	REQUIRE(book.Settle(FRIEND, put.index, false, log.changes));
	const auto saved = book.Reversals();
	REQUIRE(saved.size() == 1);
	CHECK((saved[0] == Protocol::StorageReversal{ put.index, FRIEND, -3 }));

	Book restored;
	for (const auto& owner : book.Owners()) {
		restored.Restore(owner);
	}
	restored.Restore(saved[0], log.changes.size());
	restored.Restore({ 999, FRIEND, -1 }, log.changes.size());  // past the log: not kept
	restored.Restore({ put.index, 0, -1 }, log.changes.size());  // by nobody: not a move to undo
	CHECK(restored.Reversals() == saved);
	CHECK(!restored.Settle(FRIEND, put.index, false, log.changes));
	const auto reput = restored.Settle(FRIEND, put.index, true, log.changes);
	REQUIRE(reput);
	CHECK((*reput == Put(WATER, 3)));
}

TEST("storage book: a late move needs no view, only the container the player viewed last; a late take goes through whatever it holds")
{
	Log  log;
	auto book = Opened(log);
	book.List(HOST, true, Listing(BOX, log.Next(), { { WATER, 1 } }), log.changes);
	CHECK(book.LastViewed(FRIEND) == CHEST);
	CHECK(book.LastViewed(OTHER) == std::nullopt);
	CHECK((book.CloseViews(FRIEND) == std::vector<std::uint32_t>{ CHEST }));
	CHECK(book.Viewers(CHEST).empty());
	CHECK(book.Check(FRIEND, Take(STIMPAK, 1)) == Verdict::kNotViewing);
	CHECK(book.Check(FRIEND, Take(STIMPAK, 1), {}, true) == Verdict::kAccept);
	CHECK(book.Check(FRIEND, Take(STIMPAK, 9), {}, true) == Verdict::kAccept);  // the keeper's world finds the shortfall
	CHECK(book.Check(FRIEND, Put(WATER, 1, BOX), {}, true) == Verdict::kNotViewing);  // not where they were
	CHECK(book.Check(OTHER, Put(WATER, 1), {}, true) == Verdict::kNotViewing);
	CHECK(book.Check(FRIEND, Take(Protocol::CONTAINER_EMPTIED, 1), {}, true) == Verdict::kNotHeld);
	CHECK(book.Check(FRIEND, Put(WATER, 1), [](std::uint32_t, std::uint32_t) { return false; }, true) == Verdict::kCantHold);
	book.Stale(HOST);
	CHECK(book.Check(FRIEND, Put(WATER, 1), {}, true) == Verdict::kAccept);  // the keeper's world applies it
	CHECK(book.Check(FRIEND, Put(WATER, 1)) == Verdict::kClosed);
}

TEST("storage book: a container is kept from the first change numbered after its claim, and that survives the session file")
{
	Log  log;
	log.Add(FRIEND, Take(WATER, 1, BOX));
	log.Add(FRIEND, Take(WATER, 1, BOX));
	Book book;
	CHECK(book.Since(BOX) == 0);
	CHECK(book.List(HOST, true, Listing(BOX, log.Next(), { { WATER, 3 } }), log.changes) == Listed::kClaimed);
	CHECK(book.Since(BOX) == 2);
	log.Add(FRIEND, Take(WATER, 1, BOX));
	book.List(HOST, true, Listing(BOX, log.Next(), { { WATER, 2 } }), log.changes);
	CHECK(book.Since(BOX) == 2);  // listed again: still kept from the claim
	const auto owners = book.Owners();
	CHECK(owners.size() == 1);
	CHECK(owners[0].since == 2);
	Book restored;
	restored.Restore(owners[0]);
	CHECK(restored.Since(BOX) == 2);
}

TEST("storage book: only its keeper's game gives a container back; its viewers are told and nobody keeps it after")
{
	Log  log;
	auto book = Opened(log);
	CHECK(!book.Release(FRIEND, CHEST, log.Next()));  // not its keeper
	CHECK(!book.Release(HOST, BOX, log.Next()));      // not kept
	CHECK(book.KeeperOf(CHEST) == HOST);
	CHECK(!book.ReleasedAt(CHEST));
	const auto take = log.Add(FRIEND, Take(STIMPAK, 1));
	CHECK(book.Numbered(take));

	const auto closed = book.Release(HOST, CHEST, log.Next());
	REQUIRE(closed.has_value());
	REQUIRE(closed->size() == 1);
	CHECK((*closed)[0].container == CHEST);
	CHECK((*closed)[0].viewer == FRIEND);
	CHECK(!book.KeeperOf(CHEST));
	CHECK(book.Size() == 0);
	CHECK(book.Owners().empty());
	CHECK(book.ReleasedAt(CHEST) == 1);
	CHECK((book.GivenBack() == std::vector<Protocol::StorageOwner>{ { CHEST, 0, 1 } }));
	// An ordinary container again: a move there is nobody's to check, there is nothing to view, and the friend's move
	// numbered while it was kept is never undone by a settle.
	CHECK(book.Check(FRIEND, Take(STIMPAK, 1)) == Verdict::kNotStorage);
	CHECK(book.Open(FRIEND, CHEST, log.Next()).kind == Viewed::Kind::kNotStorage);
	CHECK(!book.Settle(FRIEND, take.index, false, log.changes));
	CHECK(!book.Release(HOST, CHEST, log.Next()));  // given back already
	book.Clear();
	CHECK(book.GivenBack().empty());
}

TEST("storage book: a container claimed again after it was given back takes back only what friends put in since")
{
	Log log;
	log.Add(FRIEND, Put(WATER, 2));  // before the first claim: ordinary loot
	Book book;
	CHECK(book.List(HOST, true, Listing(CHEST, log.Next(), { { STIMPAK, 5 }, { WATER, 2 } }), log.changes) == Listed::kClaimed);
	REQUIRE(book.BeforeClaim(CHEST, log.changes).size() == 1);  // the first claim's: the 2 water
	CHECK(book.Open(FRIEND, CHEST, log.Next()).kind == Viewed::Kind::kShown);
	CHECK(book.Numbered(log.Add(FRIEND, Put(STIMPAK, 3))));  // while kept: put into the true copy
	REQUIRE(book.Release(HOST, CHEST, log.Next()).has_value());
	log.Add(FRIEND, Put(WATER, 1));  // nobody's: ordinary loot again

	bool changed = false;
	CHECK(book.List(HOST, true, Listing(CHEST, log.Next(), { { STIMPAK, 8 }, { WATER, 3 } }), log.changes, &changed) == Listed::kClaimed);
	CHECK(changed);
	CHECK(book.KeeperOf(CHEST) == HOST);
	CHECK(!book.ReleasedAt(CHEST));
	CHECK(book.GivenBack().empty());
	CHECK(book.Since(CHEST) == 3);
	// Not the 2 water from before the first claim (taken back then), nor the 3 stimpaks put into the true copy.
	const auto unput = book.BeforeClaim(CHEST, log.changes);
	REQUIRE(unput.size() == 1);
	CHECK((unput[0].change == Take(WATER, 1)));
	CHECK(unput[0].player == FRIEND);
}

TEST("storage book: what was in a friend's copy before a claim counts no take from before the container was given back, also after a restart")
{
	Log log;
	log.Add(HOST, Put(STIMPAK, 4));  // ordinary loot: in both copies
	Book book;
	CHECK(book.List(HOST, true, Listing(CHEST, log.Next(), { { STIMPAK, 4 } }), log.changes) == Listed::kClaimed);
	CHECK(book.ClaimedAgain().empty());
	log.Add(HOST, Take(STIMPAK, 4));  // from the true copy alone
	CHECK(book.Earlier(CHEST, log.changes, {}).at(STIMPAK) == 4);
	REQUIRE(book.Release(HOST, CHEST, log.Next()).has_value());
	log.Add(HOST, Put(WATER, 3));   // ordinary loot again
	log.Add(HOST, Take(WATER, 1));
	CHECK(book.List(HOST, true, Listing(CHEST, log.Next(), { { WATER, 2 } }), log.changes) == Listed::kClaimed);
	CHECK((book.ClaimedAgain() == std::vector<Protocol::StorageOwner>{ { CHEST, 0, 2 } }));

	Book restored;
	for (const auto& entries : { book.ClaimedAgain(), book.Owners(), book.GivenBack() }) {  // as the session file has them
		for (const auto& owner : entries) {
			restored.Restore(owner);
		}
	}
	CHECK(restored.KeeperOf(CHEST) == HOST);
	CHECK(restored.GivenBack().empty());
	CHECK(restored.ClaimedAgain() == book.ClaimedAgain());
	for (const auto* each : { &book, &restored }) {
		const auto earlier = each->Earlier(CHEST, log.changes, {});
		CHECK(earlier.at(STIMPAK) == 4);
		CHECK(earlier.at(WATER) == 2);
	}
}

TEST("storage book: a container given back survives the session file, and one kept again there is kept")
{
	Log  log;
	auto book = Opened(log);
	log.Add(FRIEND, Take(STIMPAK, 1));
	REQUIRE(book.Release(HOST, CHEST, log.Next()).has_value());

	Book restored;
	for (const auto& owner : book.GivenBack()) {
		restored.Restore(owner);
	}
	CHECK(!restored.KeeperOf(CHEST));
	CHECK(restored.Owners().empty());
	CHECK(restored.ReleasedAt(CHEST) == 1);
	CHECK(restored.GivenBack() == book.GivenBack());
	// Claimed after the restart: only the moves since it was given back were ordinary loot.
	log.Add(FRIEND, Put(WATER, 2));
	CHECK(restored.List(HOST, true, Listing(CHEST, log.Next(), { { STIMPAK, 4 }, { WATER, 2 } }), log.changes) == Listed::kClaimed);
	const auto unput = restored.BeforeClaim(CHEST, log.changes);
	REQUIRE(unput.size() == 1);
	CHECK((unput[0].change == Take(WATER, 2)));

	Book kept;
	kept.Restore({ CHEST, 0, 1 });
	kept.Restore({ CHEST, HOST, 4 });  // kept again since: the file names its keeper
	CHECK(kept.KeeperOf(CHEST) == HOST);
	CHECK(!kept.ReleasedAt(CHEST));
	kept.Restore({ CHEST, 0, 9 });  // an entry with no owner for one that is kept: left alone
	CHECK(kept.KeeperOf(CHEST) == HOST);
	CHECK(kept.GivenBack().empty());
	kept.Restore({ 0xFF00'0001, 0, 2 });  // a runtime reference: never shared, never remembered
	CHECK(kept.GivenBack().empty());
}
