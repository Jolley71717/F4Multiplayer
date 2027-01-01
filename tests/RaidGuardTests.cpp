// What our game does with the settlers of somebody else's raid (src/game/RaidGuard.h).

#include "Test.h"

#include "game/RaidGuard.h"

#include <cstdint>
#include <map>
#include <vector>

namespace
{
	using RaidGuard::Book;
	using RaidGuard::Do;

	constexpr std::uint32_t HOST = 1, BOB = 2, CAROL = 3;
	constexpr std::uint32_t BENCH = 0x000250FE;
	constexpr std::uint32_t ANNA = 0x00010001, BORIS = 0x00010002, CLEO = 0x00010003;

	const RaidBook::Raid HOSTS{ .bench = BENCH, .raider = HOST, .settlers = { ANNA, BORIS } };
	const RaidBook::Raid BOBS{ .bench = BENCH, .raider = BOB, .settlers = { ANNA, CLEO } };
}

TEST("raid guard: the settlers of another's raid are shielded, and one that dies in it is hidden, not killed, also after the raid")
{
	Book book;
	book.Raids({ HOSTS }, BOB);
	CHECK(book.Judge(ANNA) == Do::kShield);
	CHECK(book.Judge(CLEO) == Do::kLeave);
	CHECK(!book.Died(ANNA, { HOST }, BOB));
	CHECK((book.All() == std::map<std::uint32_t, Do>{ { ANNA, Do::kHide }, { BORIS, Do::kShield } }));
	book.Raids({}, BOB);
	CHECK((book.All() == std::map<std::uint32_t, Do>{ { ANNA, Do::kHide } }));
	CHECK(book.Spares(ANNA));
	CHECK(!book.Spares(BORIS));
	book.Clear();
	CHECK(book.All().empty());
}

TEST("raid guard: our own raid's settlers are ours to run while it is underway, another's never")
{
	Book book;
	book.Raids({ HOSTS, BOBS }, BOB);
	CHECK(book.Ours(ANNA));  // both raid there
	CHECK(book.Ours(CLEO));
	CHECK(!book.Ours(BORIS));
	book.Raids({ HOSTS }, BOB);
	CHECK(!book.Ours(ANNA));
	CHECK(!book.Ours(CLEO));
}

TEST("raid guard: a joiner's game told only of the dead hides them")
{
	Book book;
	CHECK(!book.Died(ANNA, { HOST }, CAROL));
	CHECK(book.Judge(ANNA) == Do::kHide);
	CHECK(book.Died(BORIS, {}, CAROL));  // everybody's
	CHECK(book.Judge(BORIS) == Do::kLeave);
}

TEST("raid guard: our own raid is ours to fight, also where another raids the same settlers and has killed one")
{
	Book book;
	book.Raids({ HOSTS, BOBS }, BOB);
	CHECK(book.Judge(ANNA) == Do::kLeave);
	CHECK(book.Judge(BORIS) == Do::kShield);
	CHECK(book.Died(ANNA, { HOST, BOB }, BOB));  // on both lists: dead for us too
	Book later;
	CHECK(!later.Died(ANNA, { HOST }, BOB));
	later.Raids({ BOBS }, BOB);
	CHECK(later.Judge(ANNA) == Do::kLeave);  // our player raids there now: it is shown again
	later.Raids({}, BOB);
	CHECK(later.Judge(ANNA) == Do::kHide);
	CHECK(!later.Died(ANNA, { HOST, BOB }, BOB));  // our raid is over: our world knows whether she died in it
	CHECK(later.Judge(ANNA) == Do::kLeave);
}

TEST("raid guard: an ordinary death of a settler another raids kills nobody while the raid lasts, and does after it")
{
	Book book;
	book.Raids({ HOSTS }, BOB);
	CHECK(!book.Died(ANNA, {}, BOB));
	CHECK(book.Judge(ANNA) == Do::kShield);  // not hidden: it died in no raid
	book.Raids({}, BOB);
	CHECK(book.Died(ANNA, {}, BOB));
}

TEST("raid guard: alive in the raider's world again, it is shown")
{
	Book book;
	CHECK(!book.Died(ANNA, { HOST }, BOB));
	CHECK(book.Alive(ANNA));
	CHECK(!book.Alive(ANNA));
	CHECK(book.Judge(ANNA) == Do::kLeave);
}
