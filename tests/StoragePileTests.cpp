// The one pile's book of shares (common/StoragePile.h), by itself: who pays for a take, what a load undoes, what goes out and
// waits. Each rule of specs/tla/README.md ("Rules the design needs") has a test named after it, here or, where it takes games
// and a server, in StoragePileGameTests.cpp.

#include "Test.h"

#include "SessionFile.h"
#include "StoragePile.h"
#include "game/StorageRecord.h"

#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace
{
	using StoragePile::Shares;

	constexpr std::uint32_t NOBODY = StoragePile::NOBODY;
	constexpr std::uint32_t HOST = 1;
	constexpr std::uint32_t FRIEND = 2;
	constexpr std::uint32_t OTHER = 3;
	constexpr std::uint32_t THIRD = 4;
	constexpr std::uint32_t CHEST = 0x0001'2345;
	constexpr std::uint32_t BOX = 0x0001'2346;
	constexpr std::uint32_t STIMPAK = 0x0002'3736;
	constexpr std::uint32_t WATER = 0x0004'835D;

	// The session's log, what the chest holds of each item (as StorageBook has it: never below nothing) and the book, moved together.
	struct Pile
	{
		std::vector<Protocol::IndexedContainerChange>                     log;
		std::map<std::pair<std::uint32_t, std::uint32_t>, std::int64_t> held;
		StoragePile::Book                                                 book;

		explicit Pile(std::map<std::uint32_t, std::int64_t> a_holds = {}, bool a_hostUsed = false)
		{
			book.SetLog(0, 60000, 20000);
			List(std::move(a_holds), a_hostUsed);
		}

		void List(const std::map<std::uint32_t, std::int64_t>& a_holds, bool a_hostUsed = false, std::uint32_t a_container = CHEST)
		{
			std::erase_if(held, [&](const auto& a_entry) { return a_entry.first.first == a_container; });
			for (const auto& [item, count] : a_holds) {
				held[{ a_container, item }] = count;
			}
			book.Listed(a_container, a_holds, HOST, a_hostUsed);
		}

		std::uint32_t Number(std::uint32_t a_player, std::uint32_t a_item, std::int32_t a_count)
		{
			const auto index = static_cast<std::uint32_t>(log.size());
			log.push_back({ index, a_player, { CHEST, a_item, a_count } });
			auto& has = held[{ CHEST, a_item }];
			has = (std::max)(has + a_count, std::int64_t{ 0 });
			book.SetLog(log.size(), 60000, 20000);
			return index;
		}
		// An NPC in the host's game takes a_count, and tells: how many of them were friends'. Then what is to be put back goes in.
		std::int64_t NpcTakes(std::int64_t a_count, std::uint32_t a_item = STIMPAK)
		{
			auto& has = held[{ CHEST, a_item }];
			has = (std::max)(has - a_count, std::int64_t{ 0 });
			return book.OthersTook(CHEST, a_item, a_count);
		}
		std::int64_t PutBack()
		{
			std::int64_t all = 0;
			for (const auto& change : book.ToPutBack()) {
				Number(0, change.item, change.count);
				book.PutBack(change, Held(change.item));
				all += change.count;
			}
			return all;
		}

		std::int64_t Held(std::uint32_t a_item) { return held[{ CHEST, a_item }]; }

		std::uint32_t Move(std::uint32_t a_player, std::int32_t a_count, std::uint32_t a_item = STIMPAK)
		{
			const auto index = Number(a_player, a_item, a_count);
			book.Moved(a_player, log[index].change, index, Held(a_item));
			return index;
		}
		std::uint32_t Merge(std::uint32_t a_player, std::int32_t a_count, std::uint32_t a_item = STIMPAK)
		{
			const auto index = Number(0, a_item, a_count);
			book.Merged(index, a_player, log[index].change, Held(a_item));
			return index;
		}
		std::uint32_t Out(std::uint32_t a_player, std::int32_t a_count, std::uint32_t a_item = STIMPAK)
		{
			const auto index = Number(0, a_item, -a_count);
			book.Out(index, a_player, log[index].change, Held(a_item));
			return index;
		}

		// The host's game found the chest a_missing short of change a_index.
		void Short(std::uint32_t a_index, std::int32_t a_missing)
		{
			held[{ CHEST, log[a_index].change.item }] += a_missing;
			book.Short(a_index, a_missing, false, Held(log[a_index].change.item), log);
			log[a_index].change.count += a_missing;
		}

		// A friend's own move undone for their loaded world, and done again.
		std::int64_t UndoPut(std::uint32_t a_index)
		{
			const auto put = log[a_index];
			const auto paid = book.PutUndone(put.playerId, a_index, put.change, put.change.count);
			if (paid != 0) {
				Number(0, put.change.item, -static_cast<std::int32_t>(paid));
				book.Fitted(log.back().change, Held(put.change.item));
			}
			return paid;
		}
		void RedoPut(std::uint32_t a_index, std::int32_t a_count)
		{
			const auto put = log[a_index];
			Number(0, put.change.item, a_count);
			book.PutRedone(put.playerId, a_index, put.change, a_count);
			book.Fitted(log.back().change, Held(put.change.item));
		}
		void UndoTake(std::uint32_t a_index)
		{
			const auto take = log[a_index];
			Number(0, take.change.item, -take.change.count);
			book.TakeUndone(take.playerId, a_index, take.change, -take.change.count);
			book.Fitted(log.back().change, Held(take.change.item));
		}
		std::pair<std::int32_t, std::int64_t> Debt(std::uint32_t a_player, std::int32_t a_owed, std::uint32_t a_item = STIMPAK)
		{
			std::int64_t unpaid = 0;
			const auto   count = book.Debt(a_player, CHEST, a_item, a_owed, unpaid);
			if (count != 0) {
				Number(0, a_item, count);
				book.Fitted(log.back().change, Held(log.back().change.item));
			}
			return { count, unpaid };
		}

		// Every share out that the host's game has done is handed over, and what may leave the log does. How many numbers did.
		std::size_t HandOver(std::uint32_t a_item = STIMPAK)
		{
			std::size_t blanked = 0;
			for (const auto& share : book.Done(static_cast<std::uint32_t>(log.size()), log)) {
				book.Given(Number(0, a_item, 0), share);
				for (const auto index : book.Folded(share, log)) {
					log[index] = Protocol::Blank(index);
					++blanked;
				}
			}
			return blanked;
		}

		Shares At(std::uint32_t a_item = STIMPAK) const { return book.SharesAt(CHEST, a_item); }
	};
}

TEST("storage pile: what the host's chest held is the host's share if they have used it, else nobody's; what is listed later over the shares is nobody's")
{
	Pile used{ { { STIMPAK, 5 } }, true };
	CHECK((used.At() == Shares{ { HOST, 5 } }));
	Pile untouched{ { { STIMPAK, 5 } } };
	CHECK((untouched.At() == Shares{ { NOBODY, 5 } }));
	untouched.Merge(FRIEND, 2);
	untouched.List({ { STIMPAK, 9 } }, true);  // listed again: the host used it since, what is over is still nobody's
	CHECK((untouched.At() == Shares{ { NOBODY, 7 }, { FRIEND, 2 } }));
	untouched.List({ { STIMPAK, 1 } });  // what is lacking: nobody's first, then the host's, then the largest
	CHECK((untouched.At() == Shares{ { FRIEND, 1 } }));
}

TEST("storage pile: rule once: a world that has the merge done again leaves the pile as it is")
{
	Pile pile;
	pile.Merge(FRIEND, 3);
	CHECK((pile.book.Totals(FRIEND, false) == std::vector<Protocol::PileTotals::Entry>{ { CHEST, STIMPAK, 3 } }));
	CHECK((pile.book.Totals(HOST, true) == std::vector<Protocol::PileTotals::Entry>{ { CHEST, STIMPAK, 3 } }));
	CHECK(pile.book.Totals(OTHER, false).empty());
	CHECK(!pile.book.DebtDiffers(FRIEND, CHEST, STIMPAK, 0));
	CHECK((pile.Debt(FRIEND, 0) == std::pair<std::int32_t, std::int64_t>{ 0, 0 }));
	CHECK((pile.At() == Shares{ { FRIEND, 3 } }));
	CHECK(pile.log.size() == 1);
}

TEST("storage pile: rule rest: what a loaded world can't give again is undone once, and done again when a later save can")
{
	Pile pile;
	using Paid = std::pair<std::int32_t, std::int64_t>;
	pile.Merge(FRIEND, 3);
	CHECK((pile.Debt(FRIEND, 2) == Paid{ -2, 0 }));
	CHECK((pile.At() == Shares{ { FRIEND, 1 } }));
	CHECK((pile.Debt(FRIEND, 2) == Paid{ 0, 0 }));  // the same save again: nothing more
	CHECK((pile.Debt(FRIEND, 1) == Paid{ 1, 0 }));
	CHECK((pile.Debt(FRIEND, 0) == Paid{ 1, 0 }));
	CHECK((pile.At() == Shares{ { FRIEND, 3 } }));
	// Somebody used them: what nobody has a share to pay for is written off, and said.
	pile.Move(OTHER, -3);
	CHECK((pile.Debt(FRIEND, 2) == Paid{ 0, 2 }));
	CHECK((pile.Debt(FRIEND, 0) == Paid{ 0, -2 }));
	// Never more than is out by that world's count.
	Pile most;
	most.Merge(FRIEND, 1);
	CHECK((most.Debt(FRIEND, 50) == Paid{ -1, 0 }));
	CHECK(most.At().empty());
	CHECK((most.Debt(OTHER, 50) == Paid{ 0, 0 }));
}

TEST("storage pile: rule ownpays: what a loaded world owes comes from its own player's share, then nobody's, never from another's")
{
	using Paid = std::pair<std::int32_t, std::int64_t>;
	Pile pile{ { { STIMPAK, 1 } }, false };
	pile.Merge(FRIEND, 4);
	pile.Merge(OTHER, 9);
	pile.Move(OTHER, -4);  // nobody's one, then three of their own
	pile.Out(FRIEND, 3);
	CHECK((pile.At() == Shares{ { FRIEND, 1 }, { OTHER, 6 } }));
	CHECK((pile.Debt(FRIEND, 4) == Paid{ -1, 3 }));  // and three are noted
	CHECK((pile.At() == Shares{ { OTHER, 6 } }));
	CHECK(pile.Held(STIMPAK) == 6);
	Pile nobodys{ { { STIMPAK, 2 } }, false };
	nobodys.Merge(FRIEND, 1);
	nobodys.Merge(OTHER, 1);
	nobodys.Merge(FRIEND, 1);
	nobodys.Out(FRIEND, 1);
	CHECK((nobodys.Debt(FRIEND, 2) == Paid{ -2, 0 }));
	CHECK((nobodys.At() == Shares{ { StoragePile::NOBODY, 1 }, { OTHER, 1 } }));
	CHECK((nobodys.Debt(FRIEND, 0) == Paid{ 2, 0 }));
	CHECK((nobodys.At() == Shares{ { StoragePile::NOBODY, 2 }, { FRIEND, 1 }, { OTHER, 1 } }));
}

TEST("storage pile: rule later: what nobody could pay for is paid by that player's own next stash")
{
	Pile pile;
	pile.Merge(FRIEND, 3);
	pile.Move(OTHER, -3);
	CHECK(pile.Debt(FRIEND, 2).second == 2);
	pile.Merge(FRIEND, 5);
	std::int64_t unpaid = 0;
	CHECK(pile.book.Debt(FRIEND, CHEST, STIMPAK, unpaid) == -2);
	CHECK(unpaid == -2);
	CHECK((pile.At() == Shares{ { FRIEND, 3 } }));
	CHECK(pile.book.Debt(FRIEND, CHEST, STIMPAK, unpaid) == 0);  // once
	CHECK(unpaid == 0);
}

TEST("storage pile: rule retell: a world owes less as its share is handed over, and the book knows it")
{
	Pile pile;
	pile.Merge(FRIEND, 3);
	pile.Out(FRIEND, 3);
	CHECK(pile.Debt(FRIEND, 2).second == 2);  // on its way back already
	pile.HandOver();
	std::int64_t unpaid = 0;
	CHECK(pile.book.Debt(FRIEND, CHEST, STIMPAK, unpaid) == 0);
	CHECK(unpaid == -2);
	CHECK(pile.book.Owes(FRIEND, CHEST, STIMPAK) == 0);
}

TEST("storage pile: a round that came to nothing leaves the log, and every world's count stays")
{
	Pile pile;
	pile.Merge(FRIEND, 3);
	pile.Merge(OTHER, 2);
	pile.Merge(FRIEND, 1);
	pile.Out(FRIEND, 4);
	CHECK(pile.HandOver() == 4);  // two stashes, the way out, the give; the other's stays
	CHECK(pile.book.Marks().size() == 1);
	CHECK(pile.book.Totals(FRIEND, false).empty());
	CHECK((pile.book.Totals(OTHER, false) == std::vector<Protocol::PileTotals::Entry>{ { CHEST, STIMPAK, 2 } }));
	CHECK((pile.book.Totals(HOST, true) == std::vector<Protocol::PileTotals::Entry>{ { CHEST, STIMPAK, 2 } }));
	// A friend's own put is their share as well: that round never comes to nothing, the one after it does.
	Pile puts;
	puts.Merge(FRIEND, 3);
	puts.Move(FRIEND, 2);
	puts.Out(FRIEND, 5);
	CHECK(puts.HandOver() == 0);
	CHECK((puts.book.Totals(FRIEND, false) == std::vector<Protocol::PileTotals::Entry>{ { CHEST, STIMPAK, -2 } }));
	puts.Merge(FRIEND, 5);
	puts.Out(FRIEND, 5);
	CHECK(puts.HandOver() == 3);
	CHECK((puts.book.Totals(FRIEND, false) == std::vector<Protocol::PileTotals::Entry>{ { CHEST, STIMPAK, -2 } }));
}

TEST("storage pile: rule untaken: a round stays in the log if anything of the item was taken out meanwhile")
{
	Pile pile;
	pile.Merge(FRIEND, 1);
	pile.Move(OTHER, -1);
	pile.Move(OTHER, 1);  // given back: the friend's again
	CHECK((pile.At() == Shares{ { FRIEND, 1 } }));
	pile.Out(FRIEND, 1);
	CHECK(pile.HandOver() == 0);  // without the stash, a host's replay would find the chest short for that take
	CHECK(pile.book.Marks().size() == 3);
	// Taken before the round, or of another item: nothing to it.
	pile.Merge(FRIEND, 1);
	pile.Merge(OTHER, 2, WATER);
	pile.Move(OTHER, -1, WATER);
	pile.Out(FRIEND, 1);
	CHECK(pile.HandOver() == 3);
}

TEST("storage pile: numbers that left the log go as one in a world state, and stay numbers")
{
	Protocol::WorldState world;
	world.containerFirstIndex = 7;
	for (std::uint32_t i = 0; i < 4000; ++i) {
		world.containerChanges.push_back(i == 0 || i == 2000 ? Protocol::IndexedContainerChange{ 7 + i, 2, { CHEST, WATER, 1 } } : Protocol::Blank(7 + i));
	}
	const auto bytes = Protocol::Encode(world);
	CHECK(bytes.size() < 200);
	const auto back = Protocol::DecodeWorldState(bytes);
	REQUIRE(back);
	CHECK(back->containerChanges == world.containerChanges);
	world.containerChanges.assign(3, Protocol::Blank(0));
	auto       more = Protocol::Encode(world);
	const auto said = std::ranges::search(more, std::vector<std::uint8_t>{ 3, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3, 0, 0, 0 });
	REQUIRE(!said.empty());
	*(said.end() - 4) = 4;  // a run past the changes there are
	CHECK(!Protocol::DecodeWorldState(more));
	*(said.end() - 4) = 0;
	CHECK(!Protocol::DecodeWorldState(more));
}

TEST("storage pile: rule ack: a share is handed out only after the host's game took it out, and only as much as was there")
{
	Pile pile;
	pile.Merge(FRIEND, 3);
	const auto back = pile.Out(FRIEND, 3);
	CHECK(pile.At().empty());
	CHECK(pile.book.Pending(FRIEND, 0, pile.log) == 1);
	CHECK(pile.book.Pending(OTHER, 0, pile.log) == 0);
	CHECK(pile.book.Done(back, pile.log).empty());  // the host's game is not that far
	pile.Short(back, 1);                            // the host took one in the same moment
	const auto out = pile.book.Done(back + 1, pile.log);
	REQUIRE(out.size() == 1);
	CHECK((out[0] == StoragePile::Book::Share{ CHEST, STIMPAK, FRIEND, 2 }));
	CHECK(!pile.book.Pending(FRIEND, 0, pile.log));
}

TEST("storage pile: rule giveonce: the host's game doing a share's way out again after a load hands nothing out again")
{
	Pile pile;
	pile.Merge(FRIEND, 3);
	const auto back = pile.Out(FRIEND, 3);
	CHECK(pile.book.Done(back + 1, pile.log).size() == 1);
	pile.book.HostLoaded(0, pile.log);
	CHECK(pile.book.Done(back + 1, pile.log).empty());
}

TEST("storage pile: rule nobodyfirst: a take uses what is nobody's before any share")
{
	Pile pile{ { { STIMPAK, 2 } } };
	pile.Merge(FRIEND, 2);
	pile.Merge(OTHER, 2);
	pile.Move(FRIEND, -2);
	CHECK((pile.At() == Shares{ { FRIEND, 2 }, { OTHER, 2 } }));
}

TEST("storage pile: rule ownfirst: with nothing of nobody's left a take uses the taker's own share")
{
	Pile pile{ { { STIMPAK, 1 } } };
	pile.Merge(FRIEND, 2);
	pile.Merge(OTHER, 9);
	pile.Move(FRIEND, -3);
	CHECK((pile.At() == Shares{ { OTHER, 9 } }));
	CHECK(pile.book.Owes(FRIEND, OTHER, CHEST, STIMPAK) == 0);
	CHECK(pile.book.Owes(FRIEND, NOBODY, CHEST, STIMPAK) == 1);
}

TEST("storage pile: rule largest: after the taker's own the largest share pays, looked up again for each item, the host's like any other")
{
	Pile pile{ { { STIMPAK, 4 } }, true };
	pile.Merge(OTHER, 6);
	pile.Merge(THIRD, 5);
	pile.Move(FRIEND, -5);  // 6 5 4: one of OTHER's, then OTHER and THIRD in turn, then all three
	CHECK((pile.At() == Shares{ { HOST, 3 }, { OTHER, 3 }, { THIRD, 4 } } || pile.At() == Shares{ { HOST, 4 }, { OTHER, 3 }, { THIRD, 3 } } || pile.At() == Shares{ { HOST, 3 }, { OTHER, 4 }, { THIRD, 3 } }));
	CHECK(StoragePile::Sum(pile.At()) == 10);
	// Item by item, as the rule says it, whatever the sizes: the fast way takes the same as the slow.
	for (std::uint32_t seed = 1; seed < 400; ++seed) {
		Shares fast{ { HOST, seed % 7 }, { FRIEND, seed % 11 }, { OTHER, seed % 5 }, { THIRD, seed % 13 } };
		std::erase_if(fast, [](const auto& a_entry) { return a_entry.second == 0; });
		auto       slow = fast;
		const auto n = static_cast<std::int64_t>(seed % 17);
		StoragePile::Take(fast, n, {});
		for (std::int64_t i = 0; i < n; ++i) {
			std::uint32_t top = 0;
			for (const auto& [player, count] : slow) {
				if (StoragePile::Of(slow, top) < count) {
					top = player;
				}
			}
			if (top != 0) {
				StoragePile::Add(slow, top, -1);
			}
		}
		CHECK(fast == slow);
	}
	// A big stack is no loop over its items.
	Shares big{ { FRIEND, 2'000'000'000 }, { OTHER, 1'999'999'999 } };
	StoragePile::Take(big, 3'000'000'000, {});
	CHECK(StoragePile::Sum(big) == 999'999'999);
}

TEST("storage pile: rule shareback: a take undone goes back to whose share it used, one done again uses shares as they are then")
{
	Pile pile{ { { STIMPAK, 1 } } };
	pile.Merge(OTHER, 3);
	const auto take = pile.Move(FRIEND, -3);
	CHECK((pile.At() == Shares{ { OTHER, 1 } }));
	CHECK(pile.book.Owes(FRIEND, OTHER, CHEST, STIMPAK) == 2);
	pile.UndoTake(take);
	CHECK((pile.At() == Shares{ { NOBODY, 1 }, { OTHER, 3 } }));
	CHECK(pile.book.Owes(FRIEND, OTHER, CHEST, STIMPAK) == 0);
	pile.Merge(FRIEND, 3);
	const Protocol::ContainerChange again{ CHEST, STIMPAK, -3 };
	pile.Number(0, STIMPAK, -3);
	pile.book.Moved(FRIEND, again, take, pile.Held(STIMPAK));
	CHECK((pile.At() == Shares{ { FRIEND, 1 }, { OTHER, 3 } }));  // nobody's, then their own by now
}

TEST("storage pile: rule shareback: the host's load gives what they took since back to its owners, each take once")
{
	Pile pile;
	pile.Merge(FRIEND, 3);
	const auto take = pile.Move(HOST, -2);
	CHECK((pile.At() == Shares{ { FRIEND, 1 } }));
	pile.book.HostLoaded(take + 1, pile.log);  // a save from after it
	CHECK((pile.At() == Shares{ { FRIEND, 1 } }));
	pile.book.HostLoaded(1, pile.log);
	CHECK((pile.At() == Shares{ { FRIEND, 3 } }));
	CHECK(pile.book.Owes(HOST, FRIEND, CHEST, STIMPAK) == 0);
	pile.book.HostLoaded(1, pile.log);
	CHECK((pile.At() == Shares{ { FRIEND, 3 } }));
	// ... and what they put in leaves their share.
	pile.List({ { STIMPAK, 3 } });
	pile.Move(HOST, 4);
	CHECK((pile.At() == Shares{ { HOST, 4 }, { FRIEND, 3 } }));
	pile.book.HostLoaded(1, pile.log);
	CHECK((pile.At() == Shares{ { FRIEND, 3 } }));
}

TEST("storage pile: rule shortnoted: the host takes what is on its way back to a friend, and loads: it is the friend's again")
{
	Pile pile;
	pile.Merge(FRIEND, 1);
	const auto back = pile.Out(FRIEND, 1);
	const auto take = pile.Move(HOST, -1);  // in the same moment: numbered after it, no share left
	pile.Short(back, 1);                    // (the count has one again it doesn't hold: it never went below nothing)
	CHECK(pile.book.Done(back + 1, pile.log).empty());
	CHECK(pile.book.Owes(HOST, FRIEND, CHEST, STIMPAK) == 1);
	pile.book.HostLoaded(take, pile.log);
	pile.List({ { STIMPAK, 1 } });
	CHECK((pile.At() == Shares{ { FRIEND, 1 } }));
}

TEST("storage pile: rule repay: a put gives back what its player used of others' first, and only the rest is their share")
{
	Pile pile{ { { STIMPAK, 1 } } };
	pile.Merge(OTHER, 2);
	pile.Move(FRIEND, -3);
	CHECK(pile.At().empty());
	pile.Move(FRIEND, 5);
	CHECK((pile.At() == Shares{ { NOBODY, 1 }, { FRIEND, 2 }, { OTHER, 2 } }));
	CHECK(pile.book.Owes(FRIEND, OTHER, CHEST, STIMPAK) == 0);
	CHECK(pile.book.Owes(FRIEND, NOBODY, CHEST, STIMPAK) == 0);
}

TEST("storage pile: rule nothird: what a load undoes of a put is paid by its own share or nobody's, never by another player")
{
	Pile pile{ { { STIMPAK, 1 } } };
	pile.Merge(THIRD, 5);
	const auto put = pile.Move(FRIEND, 3);
	pile.Move(OTHER, -9);  // everything
	pile.Merge(THIRD, 5);
	CHECK(pile.UndoPut(put) == 0);  // used, and who used it has no share: written off
	CHECK((pile.At() == Shares{ { THIRD, 5 } }));

	Pile own;
	const auto mine = own.Move(FRIEND, 3);
	own.Merge(THIRD, 5);
	CHECK(own.UndoPut(mine) == 3);
	CHECK((own.At() == Shares{ { THIRD, 5 } }));
	own.RedoPut(mine, 3);
	CHECK((own.At() == Shares{ { FRIEND, 3 }, { THIRD, 5 } }));

	Pile some{ { { STIMPAK, 0 } } };
	const auto used = some.Move(FRIEND, 3);
	some.Move(OTHER, -3);
	some.List({ { STIMPAK, 2 } });  // two of nobody's since
	CHECK(some.UndoPut(used) == 2);
	CHECK(some.At().empty());
}

TEST("storage pile: rule userpays: who used an undone put pays when they have a share again")
{
	Pile pile;
	const auto put = pile.Move(FRIEND, 2);
	pile.Move(OTHER, -2);
	CHECK(pile.book.Owes(OTHER, FRIEND, CHEST, STIMPAK) == 2);
	pile.Merge(OTHER, 2);  // (a stash merged is a share, no paying back)
	pile.Merge(THIRD, 9);
	CHECK(pile.UndoPut(put) == 2);
	CHECK((pile.At() == Shares{ { THIRD, 9 } }));
	CHECK(pile.book.Owes(OTHER, FRIEND, CHEST, STIMPAK) == 0);
	pile.RedoPut(put, 2);
	CHECK((pile.At() == Shares{ { OTHER, 2 }, { THIRD, 9 } }));
	CHECK(pile.book.Owes(OTHER, FRIEND, CHEST, STIMPAK) == 2);
}

TEST("storage pile: rule pendingkept: shares, what is owed and what is out and not handed over come back from the session file")
{
	Pile pile{ { { STIMPAK, 1 } }, true };
	pile.Merge(FRIEND, 3);
	pile.Merge(OTHER, 4, WATER);
	const auto take = pile.Move(OTHER, -3);
	pile.Debt(OTHER, 1, WATER);
	const auto back = pile.Out(FRIEND, 1);
	std::vector<Protocol::PileRecord> records;
	for (const auto& [index, record] : pile.book.Records()) {
		records.push_back(record);
	}
	StoragePile::Book book;
	book.Restore(HOST, pile.book.Marks(), pile.book.Entries(), records, pile.log);
	CHECK(book.Marks() == pile.book.Marks());
	CHECK(book.Entries() == pile.book.Entries());
	CHECK(book.Records() == pile.book.Records());
	CHECK(book.Reserved() == pile.book.Reserved());
	CHECK(book.Pending(FRIEND, CHEST, pile.log) == 1);
	CHECK(book.Owes(OTHER, CHEST, WATER) == 1);
	for (const auto player : { FRIEND, OTHER, HOST }) {
		CHECK(book.Totals(player, player == HOST) == pile.book.Totals(player, player == HOST));
	}
	const auto out = book.Done(back + 1, pile.log);
	REQUIRE(out.size() == 1);
	CHECK((out[0] == StoragePile::Book::Share{ CHEST, STIMPAK, FRIEND, 1 }));
	const auto& undone = pile.log[take];
	book.TakeUndone(OTHER, take, undone.change, 3);
	CHECK((book.SharesAt(CHEST, STIMPAK) == Shares{ { HOST, 1 }, { FRIEND, 2 } }));
}

TEST("storage pile: the pile uses no more of the log than its cap, ways back included, and never what ordinary loot has left")
{
	Pile pile;
	pile.book.SetLog(0, 100, 9);
	CHECK(pile.book.MayMerge(FRIEND, CHEST, STIMPAK));  // one change now, two for its way back
	pile.Merge(FRIEND, 1);
	pile.book.SetLog(1, 100, 9);
	CHECK(pile.book.Reserved() == 2);
	pile.Merge(FRIEND, 1, WATER);
	pile.book.SetLog(2, 100, 9);
	CHECK(pile.book.MayMerge(OTHER, CHEST, STIMPAK));  // 2 marks, 4 kept, 3 more: nine
	pile.Merge(OTHER, 1);
	pile.book.SetLog(3, 100, 9);
	CHECK(!pile.book.MayMerge(THIRD, CHEST, STIMPAK));
	CHECK(!pile.book.MayMerge(FRIEND, CHEST, STIMPAK));  // more of a share they have: no new way back, but a change
	pile.book.SetLog(3, 100, 10);
	CHECK(pile.book.MayMerge(FRIEND, CHEST, STIMPAK));
	pile.book.SetLog(93, 100, 50);
	CHECK(pile.book.MayMerge(FRIEND, CHEST, STIMPAK));
	pile.book.SetLog(94, 100, 50);
	CHECK(!pile.book.MayMerge(FRIEND, CHEST, STIMPAK));
	// A put that has no room for its way back is nobody's; the way out of one that went in always has it.
	pile.Number(FRIEND, 0x0003'0000, 2);
	pile.book.SetLog(94, 100, 9);
	pile.book.Moved(FRIEND, pile.log.back().change, 3, 2);
	CHECK((pile.At(0x0003'0000) == Shares{ { NOBODY, 2 } }));
	const auto kept = pile.book.Reserved();
	const auto back = pile.Out(FRIEND, 1);
	CHECK(pile.book.Reserved() == kept - 1);
	for (const auto& share : pile.book.Done(back + 1, pile.log)) {
		pile.book.Given(pile.Number(0, STIMPAK, 0), share);
	}
	CHECK(pile.book.Reserved() == kept - 2);
}

TEST("storage pile: the shares always add up to what the chest holds, whatever is moved, merged, handed out, undone and found short")
{
	for (std::uint32_t seed = 1; seed <= 300; ++seed) {
		std::uint32_t state = seed * 2654435761u;
		const auto    next = [&](std::uint32_t a_below) { state ^= state << 13; state ^= state >> 17; state ^= state << 5; return state % a_below; };
		Pile                       pile{ { { STIMPAK, next(5) } }, next(2) == 0 };
		std::vector<std::uint32_t> puts;
		std::vector<std::uint32_t> takes;
		std::vector<std::uint32_t> undone;
		std::vector<std::uint32_t> merges;
		for (int step = 0; step < 40; ++step) {
			const auto player = 1 + next(4);
			const auto n = static_cast<std::int32_t>(1 + next(4));
			switch (next(9)) {
			case 0:
				puts.push_back(pile.Move(player, n));
				break;
			case 1:
			case 2:
				if (pile.Held(STIMPAK) >= n) {
					takes.push_back(pile.Move(player, -n));
				}
				break;
			case 3:
				if (player != HOST) {
					pile.Merge(player, n);
					merges.push_back(player);
				}
				break;
			case 4:
				for (const auto& share : pile.book.SharesOf(player)) {
					pile.Out(share.player, static_cast<std::int32_t>(share.count));
				}
				if (next(2) == 0) {
					pile.HandOver();
				}
				break;
			case 5:
				if (!puts.empty() && pile.log[puts.back()].playerId != HOST) {
					pile.UndoPut(puts.back());
					puts.pop_back();
				}
				break;
			case 6:
				if (!takes.empty() && pile.log[takes.back()].playerId != HOST) {
					pile.UndoTake(takes.back());
					takes.pop_back();
				}
				break;
			case 7:
				if (!merges.empty()) {
					pile.Debt(merges[next(static_cast<std::uint32_t>(merges.size()))], static_cast<std::int32_t>(next(5)));
				}
				break;
			default:
				if (!takes.empty() && pile.log[takes.back()].playerId != HOST) {
					pile.Short(takes.back(), 1);
					takes.pop_back();
				}
				break;
			}
			CHECK(StoragePile::Sum(pile.At()) == pile.Held(STIMPAK));
			for (const auto& [who, count] : pile.At()) {
				CHECK(count > 0);
			}
		}
	}
}

// ---- the session file and the co-save -------------------------------------------------------------------------------------

namespace
{
	// A folder of its own, gone with the test.
	struct Folder
	{
		std::filesystem::path path = std::filesystem::temp_directory_path() / ("f4mp-pile-" + std::to_string(std::random_device{}()));

		Folder() { std::filesystem::create_directories(path); }
		~Folder()
		{
			std::error_code error;
			std::filesystem::remove_all(path, error);
		}
	};

	SessionFile::Snapshot Before()
	{
		SessionFile::Snapshot snapshot;
		snapshot.sessionId = 77;
		snapshot.nextId = 4;
		snapshot.identities = { { 11, HOST }, { 12, FRIEND }, { 13, OTHER } };
		snapshot.containerChanges = { { 0, FRIEND, { CHEST, STIMPAK, 1 } } };
		snapshot.storageOwners = { { CHEST, HOST } };
		return snapshot;
	}

	// The same session once the friend's stash of three went in, and a share of one is on its way out.
	SessionFile::Snapshot With()
	{
		auto snapshot = Before();
		snapshot.containerChanges.push_back({ 1, 0, { CHEST, WATER, 3 } });
		snapshot.containerChanges.push_back({ 2, 0, { CHEST, WATER, -1 } });
		snapshot.pileMarks = { { 1, Protocol::PileKind::kMerge, FRIEND, 3 }, { 2, Protocol::PileKind::kBack, OTHER, 1 } };
		snapshot.pile = { { .container = CHEST, .item = WATER, .shares = { { FRIEND, 2 } }, .owes = { { OTHER, FRIEND, 1 } }, .out = { { FRIEND, 3 } }, .in = 2, .debts = { { FRIEND, 1, { { FRIEND, 1 } } } } } };
		snapshot.pileRecords = { { .index = 2, .flags = Protocol::PileRecord::kPending } };
		return snapshot;
	}

	// What a build that reads no layout past 60 would do with a file.
	bool OlderReads(const std::filesystem::path& a_path)
	{
		const auto layout = SessionFile::LayoutOf(a_path);
		return layout != 0 && layout < SessionFile::PILE;
	}
}

TEST("storage pile: the session file keeps shares as layout 61; one that never had any is written as before, and reads the same")
{
	const auto older = SessionFile::Encode(Before());
	std::uint16_t layout = 0;
	std::memcpy(&layout, older.data() + 4, sizeof(layout));
	CHECK(layout < SessionFile::PILE);
	const auto plain = SessionFile::Decode(older);
	REQUIRE(plain);
	CHECK(!plain->HasPile());
	CHECK(SessionFile::Encode(*plain) == older);

	const auto bytes = SessionFile::Encode(With());
	std::memcpy(&layout, bytes.data() + 4, sizeof(layout));
	CHECK(layout == SessionFile::PILE);
	const auto back = SessionFile::Decode(bytes);
	REQUIRE(back);
	CHECK((back->pileMarks == With().pileMarks && back->pile == With().pile && back->pileRecords == With().pileRecords));
	for (std::size_t size = 0; size < bytes.size(); ++size) {
		CHECK(!SessionFile::Decode(std::span{ bytes }.first(size)));
	}
	// Shares in a file that says it is of an older layout: damaged, not half read.
	auto mislabelled = bytes;
	const auto before = static_cast<std::uint16_t>(SessionFile::PILE - 1);
	std::memcpy(mislabelled.data() + 4, &before, sizeof(before));
	CHECK(!SessionFile::Decode(mislabelled));
}

TEST("storage pile: a session file whose shares can't be is refused whole")
{
	const auto refused = [](auto a_change) {
		auto snapshot = With();
		a_change(snapshot);
		return !SessionFile::Decode(SessionFile::Encode(snapshot));
	};
	CHECK(!refused([](auto&) {}));
	CHECK(refused([](auto& a_s) { a_s.pileMarks[1].index = 3; }));                                    // of a change that isn't there
	CHECK(refused([](auto& a_s) { a_s.pileMarks[0].playerId = 4; }));                                 // of a player nobody knows
	CHECK(refused([](auto& a_s) { a_s.pile[0].shares[0].playerId = 4; }));
	CHECK(refused([](auto& a_s) { a_s.pile[0].owes[0].whose = 4; }));
	CHECK(refused([](auto& a_s) { a_s.pile.push_back(a_s.pile[0]); }));                               // an item told twice
	CHECK(refused([](auto& a_s) { a_s.pile[0].access = 1; }));                                        // for some players only: a later version's
	CHECK(refused([](auto& a_s) { a_s.pileRecords[0].index = 3; }));
	CHECK(refused([](auto& a_s) { a_s.pileRecords[0].index = 1; }));                                  // on its way out, though it went in
	CHECK(refused([](auto& a_s) { a_s.pileRecords.push_back(a_s.pileRecords[0]); }));
	CHECK(refused([](auto& a_s) { a_s.pile[0].out[0].playerId = 4; }));
	CHECK(refused([](auto& a_s) { a_s.pile[0].debts[0].playerId = 4; }));
	CHECK(refused([](auto& a_s) { a_s.pile[0].debts[0].paid[0].playerId = OTHER; }));                 // another player paid
	CHECK(refused([](auto& a_s) { a_s.pile[0].debts[0].paid[0].count = 2; }));                        // more than is owed
	CHECK(refused([](auto& a_s) { a_s.pile[0].storage = false; }));                                   // shares where the book has none
	CHECK(refused([](auto& a_s) { a_s.containerChanges[2] = Protocol::Blank(2); }));                  // marked, and gone from the log
}

TEST("storage pile: no file an older version would open is left beside one with shares; the session from before them is kept apart")
{
	Folder                   folder;
	const auto               path = folder.path / "session.f4mp";
	std::vector<std::string> told;
	const auto               log = [&](const std::string& a_line) { told.push_back(a_line); };
	REQUIRE(SessionFile::Save(path, Before(), log));
	REQUIRE(SessionFile::Save(path, Before(), log));
	CHECK((OlderReads(path) && OlderReads(SessionFile::BackupOf(path))));
	CHECK(told.empty());
	REQUIRE(SessionFile::Save(path, With(), log));
	CHECK(!OlderReads(path));
	CHECK(!OlderReads(SessionFile::BackupOf(path)));
	CHECK(SessionFile::Load(path));
	CHECK(SessionFile::Load(SessionFile::BackupOf(path)));
	CHECK(OlderReads(SessionFile::BeforePileOf(path)));
	REQUIRE(told.size() == 1);
	CHECK(told[0].find("before their stashes went in") != std::string::npos);
	CHECK(told[0].find("session.f4mp.before-pile") != std::string::npos);
	REQUIRE(SessionFile::Save(path, With(), log));
	CHECK(!OlderReads(SessionFile::BackupOf(path)));
	CHECK(OlderReads(SessionFile::BeforePileOf(path)));
	CHECK(told.size() == 1);
	for (const auto& entry : std::filesystem::directory_iterator{ folder.path }) {
		const auto name = entry.path().filename().string();
		CHECK((name == "session.f4mp" || name == "session.f4mp.bak" || name == "session.f4mp.before-pile"));
	}
}

TEST("storage pile: a session left with only an older backup, or an older file and a newer backup, leaves nothing an older version would open")
{
	for (const bool backupOnly : { true, false }) {
		Folder     folder;
		const auto path = folder.path / "session.f4mp";
		if (backupOnly) {
			REQUIRE(SessionFile::Save(SessionFile::BackupOf(path), Before()));
		} else {
			REQUIRE(SessionFile::Save(path, Before()));
			REQUIRE(SessionFile::Save(SessionFile::BackupOf(path), With()));
		}
		REQUIRE(SessionFile::Save(path, With()));
		CHECK(!OlderReads(path));
		CHECK(!OlderReads(SessionFile::BackupOf(path)));
		CHECK(OlderReads(SessionFile::BeforePileOf(path)));
	}
}

TEST("storage pile: the save's record keeps a stash on its way, what is owed and what was done, and is an older one without them")
{
	StorageRecord::Record record{ .session = 7, .unanswered = {}, .lacksFrom = 3, .lacks = { 4 }, .gaveBack = { 1 } };
	CHECK(StorageRecord::VersionFor(record) == StorageRecord::VERSION_3);
	record.pile = { { { CHEST, WATER, 2 } }, { { { CHEST, WATER }, { 7, 2 } }, { { CHEST, STIMPAK }, { -4, 0 } } }, true };
	CHECK(StorageRecord::VersionFor(record) == StorageRecord::VERSION_4);
	CHECK(!record.Empty());
	const auto bytes = StorageRecord::Encode(record);
	CHECK(bytes.size() <= StorageRecord::MAX_LENGTH);
	const auto back = StorageRecord::Decode(StorageRecord::VERSION_4, bytes);
	REQUIRE(back);
	CHECK(back->pile == record.pile);
	CHECK((back->lacks == record.lacks && back->gaveBack == record.gaveBack && back->lacksFrom == 3));
	CHECK(!StorageRecord::Decode(StorageRecord::VERSION_3, bytes));
	for (std::size_t size = 0; size < bytes.size(); ++size) {
		CHECK(!StorageRecord::Decode(StorageRecord::VERSION_4, std::span{ bytes }.first(size)));
	}
	record.pile.balances.begin()->second.owed = -1;
	CHECK(!StorageRecord::Decode(StorageRecord::VERSION_4, StorageRecord::Encode(record)));
	// That this world's count is nothing is kept too: a record without it has no count at all.
	record.pile = { {}, {}, true };
	const auto none = StorageRecord::Decode(StorageRecord::VERSION_4, StorageRecord::Encode(record));
	REQUIRE(none);
	CHECK(none->pile.counted);
	record.pile = {};
	const auto older = StorageRecord::Decode(StorageRecord::VERSION_3, StorageRecord::Encode(record));
	REQUIRE(older);
	CHECK(!older->pile.counted);
}

TEST("storage pile: how far the host's game is names the takes that wait there, or stops before the first that doesn't fit")
{
	Protocol::PileDone done{ 5000, {} };
	for (std::uint32_t i = 0; i < Protocol::MAX_PILE_WAITING + 10; ++i) {
		done.waiting.push_back(2 * i);
	}
	const auto back = Protocol::DecodePileDone(Protocol::Encode(done));
	REQUIRE(back);
	CHECK(back->before == 2 * Protocol::MAX_PILE_WAITING);
	CHECK(back->waiting.size() == Protocol::MAX_PILE_WAITING);
	CHECK(!Protocol::DecodePileDone(Protocol::Encode(Protocol::PileDone{ 5, { 5 } })));
	CHECK(!Protocol::DecodePileDone(Protocol::Encode(Protocol::PileDone{ 5, { 3, 3 } })));
}

TEST("storage pile: what an NPC takes goes off nobody's, then the host's share, and what was friends' is put back")
{
	Pile pile{ { { STIMPAK, 2 } } };  // nobody's
	pile.Move(HOST, 3);
	pile.Merge(FRIEND, 4);
	pile.Merge(OTHER, 5);
	CHECK(pile.NpcTakes(1) == 0);
	CHECK(pile.At() == (Shares{ { NOBODY, 1 }, { HOST, 3 }, { FRIEND, 4 }, { OTHER, 5 } }));
	CHECK(pile.NpcTakes(3) == 0);
	CHECK(pile.At() == (Shares{ { HOST, 1 }, { FRIEND, 4 }, { OTHER, 5 } }));
	CHECK(pile.PutBack() == 0);
	CHECK(pile.NpcTakes(7) == 6);
	CHECK(pile.At() == (Shares{ { FRIEND, 4 }, { OTHER, 5 } }));
	CHECK(pile.Held(STIMPAK) == 3);
	const auto changes = pile.book.Changes();
	CHECK(pile.PutBack() == 6);
	CHECK(pile.book.Changes() != changes);  // a share that waited for it is looked for again
	CHECK(pile.Held(STIMPAK) == 9);
	CHECK(pile.At() == (Shares{ { FRIEND, 4 }, { OTHER, 5 } }));
	CHECK(pile.PutBack() == 0);  // once
	// A second take just like it is one more, and is paid like it.
	CHECK(pile.NpcTakes(6) == 6);
	CHECK(pile.PutBack() == 6);
	CHECK(pile.At() == (Shares{ { FRIEND, 4 }, { OTHER, 5 } }));
}

TEST("storage pile: an NPC's take larger than all shares puts back only what friends had, over several takes too")
{
	Pile pile;
	pile.Merge(FRIEND, 4);
	pile.Merge(OTHER, 5);
	CHECK(pile.NpcTakes(1000) == 9);
	CHECK(pile.NpcTakes(1000) == 0);
	CHECK(pile.PutBack() == 9);
	CHECK(pile.At() == (Shares{ { FRIEND, 4 }, { OTHER, 5 } }));
	CHECK(pile.NpcTakes(0) == 0);
	CHECK(pile.NpcTakes(-3) == 0);
	CHECK(pile.NpcTakes(3, WATER) == 0);  // nobody has any
	CHECK(pile.PutBack() == 0);
}

TEST("storage pile: a listing with what an NPC took still to be put back leaves the friends' shares whole")
{
	Pile pile;
	pile.Merge(FRIEND, 4);
	CHECK(pile.NpcTakes(3) == 3);
	pile.List({ { STIMPAK, 1 } });
	CHECK(pile.At() == (Shares{ { FRIEND, 4 } }));
	// Any other gap is the friend's loss, as ever, and is told.
	CHECK((pile.book.Listed(CHEST, {}, HOST, false) == std::map<std::uint32_t, std::int64_t>{ { STIMPAK, 1 } }));
	CHECK(pile.At() == (Shares{ { FRIEND, 3 } }));
	pile.held[{ CHEST, STIMPAK }] = 0;
	CHECK(pile.PutBack() == 3);
	CHECK(pile.At() == (Shares{ { FRIEND, 3 } }));
}

TEST("storage pile: a gap in a listing that is nobody's or the host's is no friend's loss, and nothing is put back for any gap")
{
	Pile pile{ { { STIMPAK, 2 } } };
	pile.Move(HOST, 3);
	pile.Merge(FRIEND, 4);
	CHECK(pile.book.Listed(CHEST, { { STIMPAK, 4 } }, HOST, false).empty());
	CHECK((pile.book.Listed(CHEST, { { STIMPAK, 1 } }, HOST, false) == std::map<std::uint32_t, std::int64_t>{ { STIMPAK, 3 } }));
	CHECK(pile.book.ToPutBack().empty());
}

TEST("storage pile: what waits to be put back as the host loads a save is put back only if the loaded chest lacks it")
{
	const auto after = [](std::int64_t a_loaded) {
		Pile pile;
		pile.Merge(FRIEND, 4);
		pile.NpcTakes(3);
		pile.book.HostLoaded(static_cast<std::uint32_t>(pile.log.size()), pile.log);
		CHECK(pile.PutBack() == 0);  // not before the chest is listed
		pile.List({ { STIMPAK, a_loaded } });
		const auto back = pile.PutBack();
		CHECK(pile.At() == (Shares{ { FRIEND, 4 } }));
		CHECK(pile.Held(STIMPAK) == 4);
		return back;
	};
	CHECK(after(4) == 0);  // a save from before the take
	CHECK(after(1) == 3);  // one from after it
}
