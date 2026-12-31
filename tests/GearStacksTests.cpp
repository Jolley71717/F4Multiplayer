// Which gun moved, which stack to take one from, and what a game and the session call them (src/game/GearStacks.h).

#include "Test.h"

#include "GearTable.h"
#include "Protocol.h"
#include "game/GearStacks.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace
{
	using GearStacks::Change;
	using GearStacks::Compare;
	using GearStacks::EntryOf;
	using GearStacks::Names;
	using GearStacks::Part;
	using GearStacks::Pick;
	using GearStacks::Shareable;
	using GearStacks::Stack;
	using GearStacks::TakenByNpcs;
	using Protocol::GearNumbers;

	constexpr std::uint32_t RIFLE = 0x0000'463F;
	constexpr std::uint32_t PISTOL = 0x0000'4822;
	constexpr std::uint32_t SCOPE = 0x0001'0001;
	constexpr std::uint32_t STOCK = 0x0001'0002;
	constexpr std::uint32_t RUNTIME = 0xFF00'0801;

	Stack Rifle(std::int32_t a_count, std::vector<Protocol::ItemMod> a_mods = {}, float a_health = 0.8f)
	{
		return { .base = RIFLE, .count = a_count, .mods = std::move(a_mods), .health = a_health, .name = {} };
	}
	Stack Scoped(std::int32_t a_count) { return Rifle(a_count, { { SCOPE, 0, 1 } }); }
	Stack Stocked(std::int32_t a_count) { return Rifle(a_count, { { STOCK, 1, 1 } }); }

	Stack Named(std::string a_name)
	{
		auto stack = Rifle(1);
		stack.name = std::move(a_name);
		return stack;
	}

	Stack Quests(Stack a_stack)
	{
		a_stack.quest = true;
		return a_stack;
	}

	Change Of(const Stack& a_stack, std::int64_t a_count, bool a_shareable = true) { return { EntryOf(a_stack), a_shareable, a_count }; }

	// What the server makes of a game's names, and what it tells back: over the wire both ways, with the server's own table.
	struct Session
	{
		GearTable::Table table;
		GearTable::Names names;

		GearNumbers Hear(const std::vector<Protocol::GearNames>& a_packets)
		{
			GearNumbers told;
			for (const auto& packet : a_packets) {
				const auto read = Protocol::DecodeGearNames(Protocol::Encode(packet));
				REQUIRE(read);
				REQUIRE(read->first == names.Size() + 1);  // the server takes no other
				for (const auto& entry : read->entries) {
					const auto before = table.Size();
					const auto number = table.Number(entry);
					REQUIRE(names.Add(number));
					if (table.Size() != before) {
						told.entries.push_back({ number, entry });
					}
				}
			}
			const auto read = Protocol::DecodeGearNumbers(Protocol::Encode(told));
			REQUIRE(read);
			return *read;
		}
	};
}

// ---- which gun moved ---------------------------------------------------------------------------------------

TEST("gear stacks: two rifles of one base with different mods, one taken: that one is told")
{
	const auto moved = Compare({ Scoped(1), Stocked(1) }, { Scoped(1) }, RIFLE, -1);
	CHECK(moved.agrees);
	CHECK((moved.changes == std::vector{ Of(Stocked(1), -1) }));
	const auto put = Compare({ Scoped(1) }, { Stocked(1), Scoped(1) }, RIFLE, 1);
	CHECK(put.agrees);
	CHECK((put.changes == std::vector{ Of(Stocked(1), 1) }));
}

TEST("gear stacks: two rifles that differ only in their condition, one taken: that one is told")
{
	const auto moved = Compare({ Rifle(1, {}, 0.8f), Rifle(1, {}, 0.79f) }, { Rifle(1, {}, 0.8f) }, RIFLE, -1);
	CHECK(moved.agrees);
	CHECK((moved.changes == std::vector{ Of(Rifle(1, {}, 0.79f), -1) }));
}

TEST("gear stacks: no condition isn't a full one")
{
	const auto none = Rifle(1, {}, -1.0f);
	const auto full = Rifle(1, {}, 1.0f);
	CHECK(EntryOf(none).percent == -1);
	CHECK(EntryOf(full).percent == 100);
	const auto moved = Compare({ none, full }, { full }, RIFLE, -1);
	CHECK(moved.agrees);
	CHECK((moved.changes == std::vector{ Of(none, -1) }));
	CHECK((Pick({ none, full }, EntryOf(full), 1) == std::vector<Part>{ { 1, 1 } }));
	CHECK((Pick({ full, none }, EntryOf(none), 1) == std::vector<Part>{ { 1, 1 } }));
}

TEST("gear stacks: a gun that differs only in its template is the same thing")
{
	auto other = Scoped(1);
	other.templateIndex = 3;
	const auto swapped = Compare({ Scoped(1) }, { other }, RIFLE, 0);
	CHECK(swapped.agrees);
	CHECK(swapped.changes.empty());
	const auto moved = Compare({ Scoped(1), other }, { other }, RIFLE, -1);
	CHECK(moved.agrees);
	REQUIRE(moved.changes.size() == 1);
	CHECK(moved.changes[0].count == -1);
	CHECK((Pick({ other }, EntryOf(Scoped(1)), 1) == std::vector<Part>{ { 0, 1 } }));
}

TEST("gear stacks: stacks that merge, split or change places as one is taken don't matter")
{
	const auto merged = Compare({ Scoped(2), Stocked(1), Scoped(3) }, { Stocked(1), Scoped(4) }, RIFLE, -1);
	CHECK(merged.agrees);
	CHECK((merged.changes == std::vector{ Of(Scoped(1), -1) }));
	const auto split = Compare({ Scoped(5) }, { Scoped(1), Scoped(2) }, RIFLE, -2);
	CHECK(split.agrees);
	CHECK((split.changes == std::vector{ Of(Scoped(1), -2) }));
}

TEST("gear stacks: one move of several classes is told whole")
{
	const auto moved = Compare({ Scoped(2), Stocked(1) }, {}, RIFLE, -3);
	CHECK(moved.agrees);
	REQUIRE(moved.changes.size() == 2);
	CHECK(std::ranges::contains(moved.changes, Of(Scoped(1), -2)));
	CHECK(std::ranges::contains(moved.changes, Of(Stocked(1), -1)));
}

TEST("gear stacks: lists that don't show the event's move are said not to, and what they show is told")
{
	// two takes in one frame, asked about one
	const auto two = Compare({ Scoped(1), Stocked(1) }, {}, RIFLE, -1);
	CHECK(!two.agrees);
	CHECK(two.changes.size() == 2);
	// nothing changed, but one is said to be gone
	const auto none = Compare({ Scoped(1) }, { Scoped(1) }, RIFLE, -1);
	CHECK(!none.agrees);
	CHECK(none.changes.empty());
	// the other way than the event says
	CHECK(!Compare({ Scoped(1) }, {}, RIFLE, 1).agrees);
}

TEST("gear stacks: a take beside a swap adds up, and is still not one move")
{
	// one of two left, and another came for the second: -2 and 1 is the event's -1
	const auto swap = Compare({ Scoped(2) }, { Stocked(1) }, RIFLE, -1);
	CHECK(!swap.agrees);
	CHECK(swap.changes.size() == 2);
	// a gun that wore as it lay
	const auto wore = Compare({ Rifle(1, {}, 0.8f) }, { Rifle(1, {}, 0.5f) }, RIFLE, 0);
	CHECK(!wore.agrees);
	CHECK(wore.changes.size() == 2);
}

TEST("gear stacks: only the base asked about counts, and an empty stack doesn't")
{
	auto pistol = Scoped(1);
	pistol.base = PISTOL;
	const auto moved = Compare({ Scoped(1), pistol, Stocked(0) }, { Stocked(-1) }, RIFLE, -1);
	CHECK(moved.agrees);
	CHECK((moved.changes == std::vector{ Of(Scoped(1), -1) }));
}

TEST("gear stacks: one that can't be shared, beside the same gun that can, is told apart")
{
	const auto taken = Compare({ Quests(Scoped(1)), Scoped(1) }, { Scoped(1) }, RIFLE, -1);
	CHECK(taken.agrees);
	CHECK((taken.changes == std::vector{ Of(Scoped(1), -1, false) }));
	const auto shared = Compare({ Quests(Scoped(1)), Scoped(1) }, { Quests(Scoped(1)) }, RIFLE, -1);
	CHECK(shared.agrees);
	CHECK((shared.changes == std::vector{ Of(Scoped(1), -1, true) }));
}

TEST("gear stacks: what can't be shared")
{
	CHECK(Shareable(Scoped(1)));
	CHECK(!Shareable(Quests(Scoped(1))));
	auto lent = Scoped(1);
	lent.lent = true;
	CHECK(!Shareable(lent));
	auto made = Scoped(1);
	made.base = RUNTIME;
	CHECK(!Shareable(made));
	CHECK(!Shareable(Rifle(1, { { RUNTIME, 0, 1 } })));
	CHECK(!Shareable(Rifle(1, { { 0, 0, 1 } })));  // no form at all
	std::vector<Protocol::ItemMod> mods(Protocol::MAX_ITEM_MODS, { SCOPE, 0, 1 });
	CHECK(Shareable(Rifle(1, mods)));
	mods.push_back({ SCOPE, 0, 1 });
	CHECK(!Shareable(Rifle(1, mods)));
}

// ---- what NPCs took ----------------------------------------------------------------------------------------

TEST("gear stacks: an NPC's take is told as the gun that is gone, and two different ones as both")
{
	const auto one = TakenByNpcs({ Scoped(2), Stocked(1) }, { Scoped(2) }, RIFLE, 1, true);
	CHECK(one.known);
	CHECK((one.taken == std::vector<Change>{ Of(Stocked(1), 1) }));
	const auto both = TakenByNpcs({ Scoped(2), Stocked(1) }, { Scoped(1) }, RIFLE, 2, true);
	CHECK(both.known);
	CHECK(both.taken.size() == 2u);
	for (const auto& change : both.taken) {
		CHECK(change.count == 1);
	}
}

TEST("gear stacks: an NPC's take isn't told when several guns could be meant, and is when there is only one kind")
{
	// The lists don't show it, or somebody else moved some of them too.
	for (const auto& take : { TakenByNpcs({ Scoped(2), Stocked(1) }, { Scoped(2), Stocked(1) }, RIFLE, 1, true), TakenByNpcs({ Scoped(1), Stocked(1) }, { Scoped(1) }, RIFLE, 1, false),
			 TakenByNpcs({ Scoped(1) }, { Stocked(1) }, RIFLE, 1, false), TakenByNpcs({ Scoped(1) }, { Quests(Scoped(1)) }, RIFLE, 1, false), TakenByNpcs({}, {}, RIFLE, 1, true),
			 TakenByNpcs({ Scoped(1) }, { Scoped(2) }, RIFLE, -1, true) }) {
		CHECK(!take.known);
		CHECK(take.taken.empty());
	}
	// All alike, whatever else moved; another base's guns don't matter.
	auto pistol = Rifle(3);
	pistol.base = PISTOL;
	const auto only = TakenByNpcs({ Scoped(3), pistol }, { Scoped(3) }, RIFLE, 2, false);
	CHECK(only.known);
	CHECK((only.taken == std::vector<Change>{ Of(Scoped(1), 2) }));
}

TEST("gear stacks: an NPC's take of a gun that can't be shared is known, and not told")
{
	for (const bool alone : { true, false }) {
		const auto take = TakenByNpcs({ Quests(Scoped(1)) }, {}, RIFLE, 1, alone);
		CHECK(take.known);
		CHECK(take.taken.empty());
	}
}

// ---- which stack to take from ------------------------------------------------------------------------------

TEST("gear stacks: a modded gun is never taken for a plain one, nor a plain one for a modded")
{
	CHECK((Pick({ Scoped(1), Rifle(1) }, EntryOf(Rifle(1)), 1) == std::vector<Part>{ { 1, 1 } }));
	CHECK(Pick({ Scoped(1) }, EntryOf(Rifle(1)), 1).empty());
	CHECK(Pick({ Rifle(1) }, EntryOf(Scoped(1)), 1).empty());
	CHECK(Pick({ Stocked(1) }, EntryOf(Scoped(1)), 1).empty());
}

TEST("gear stacks: another condition or name is never taken")
{
	CHECK(Pick({ Rifle(1, {}, 0.79f) }, EntryOf(Rifle(1, {}, 0.8f)), 1).empty());
	CHECK((Pick({ Rifle(1, {}, 0.79f), Rifle(1, {}, 0.801f) }, EntryOf(Rifle(1, {}, 0.8f)), 1) == std::vector<Part>{ { 1, 1 } }));
	CHECK(Pick({ Named("Mine") }, EntryOf(Rifle(1)), 1).empty());  // a drop with no name takes any: here it doesn't
	CHECK(Pick({ Rifle(1) }, EntryOf(Named("Mine")), 1).empty());
}

TEST("gear stacks: more than one stack holds comes out of several, each with its count")
{
	const std::vector stacks{ Scoped(2), Stocked(9), Scoped(3) };
	CHECK((Pick(stacks, EntryOf(Scoped(1)), 4) == std::vector<Part>{ { 0, 2 }, { 2, 2 } }));
	CHECK((Pick(stacks, EntryOf(Scoped(1)), 5) == std::vector<Part>{ { 0, 2 }, { 2, 3 } }));
	CHECK((Pick(stacks, EntryOf(Scoped(1)), 2) == std::vector<Part>{ { 0, 2 } }));
	CHECK(Pick(stacks, EntryOf(Scoped(1)), 6).empty());  // too few: none, not some
	CHECK(Pick(stacks, EntryOf(Scoped(1)), 0).empty());
	CHECK(Pick(stacks, EntryOf(Scoped(1)), -1).empty());
}

TEST("gear stacks: a worn gun is taken last, one that can't be shared never")
{
	auto worn = Scoped(1);
	worn.equipped = true;
	CHECK((Pick({ worn, Scoped(1) }, EntryOf(worn), 1) == std::vector<Part>{ { 1, 1 } }));
	CHECK((Pick({ worn, Scoped(1) }, EntryOf(worn), 2) == std::vector<Part>{ { 1, 1 }, { 0, 1 } }));
	CHECK((Pick({ Quests(Scoped(1)), Scoped(1) }, EntryOf(worn), 1) == std::vector<Part>{ { 1, 1 } }));
	CHECK(Pick({ Quests(Scoped(1)), Scoped(1) }, EntryOf(worn), 2).empty());
}

// ---- what a gun is called ----------------------------------------------------------------------------------

TEST("gear stacks: our numbers are the ones the wire means, each class once, named before use")
{
	Names names;
	CHECK(names.TakeUnsent().empty());
	CHECK(names.Own(Scoped(1)) == Protocol::OwnGearItem(1));
	CHECK(names.Own(Stocked(1)) == Protocol::OwnGearItem(2));
	CHECK(names.Own(Scoped(7)) == Protocol::OwnGearItem(1));
	const auto sent = names.TakeUnsent();
	REQUIRE(sent.size() == 1);
	CHECK((sent[0] == Protocol::GearNames{ 1, { EntryOf(Scoped(1)), EntryOf(Stocked(1)) } }));
	CHECK(names.TakeUnsent().empty());
	CHECK(names.Own(Rifle(1)) == Protocol::OwnGearItem(3));
	const auto more = names.TakeUnsent();
	REQUIRE(more.size() == 1);
	CHECK((more[0] == Protocol::GearNames{ 3, { EntryOf(Rifle(1)) } }));
}

TEST("gear stacks: what can't be shared gets no number and uses none up")
{
	Names names;
	CHECK(names.Own(Quests(Scoped(1))) == 0);
	CHECK(names.Own(Rifle(1, { { RUNTIME, 0, 1 } })) == 0);
	CHECK(names.TakeUnsent().empty());
	CHECK(names.Own(Scoped(1)) == Protocol::OwnGearItem(1));
}

TEST("gear stacks: names go 64 a message, and end at 8192")
{
	Names names;
	for (std::uint32_t i = 1; i <= Protocol::MAX_GEAR_NUMBERS; ++i) {
		auto gun = Scoped(1);
		gun.base = i;
		REQUIRE(names.Own(gun) == Protocol::OwnGearItem(i));
	}
	auto more = Scoped(1);
	more.base = 0x0001'0000;
	CHECK(names.Own(more) == 0);  // it stays the player's own
	auto known = Scoped(1);
	known.base = 5;
	CHECK(names.Own(known) == Protocol::OwnGearItem(5));

	const auto    sent = names.TakeUnsent();
	std::uint32_t next = 1;
	CHECK(sent.size() == Protocol::MAX_GEAR_NUMBERS / Protocol::MAX_GEAR_PER_PACKET);
	for (const auto& packet : sent) {
		CHECK(packet.first == next);
		CHECK(packet.entries.size() == Protocol::MAX_GEAR_PER_PACKET);
		REQUIRE(Protocol::DecodeGearNames(Protocol::Encode(packet)));
		next += static_cast<std::uint32_t>(packet.entries.size());
	}
	CHECK(next == Protocol::MAX_GEAR_NUMBERS + 1);
}

TEST("gear stacks: the session's number for our own gun, and back, when a friend's guns came first")
{
	Session session;
	Names   ours;
	Names   theirs;
	(void)theirs.Own(Rifle(1));
	(void)theirs.Own(Stocked(1));
	ours.Learn(session.Hear(theirs.TakeUnsent()));

	const auto own = ours.Own(Scoped(1));
	CHECK(own == Protocol::OwnGearItem(1));
	CHECK(ours.ToSession(own) == 0);  // not told yet
	session.names.Clear();            // our game's names, from here on
	ours.Learn(session.Hear(ours.TakeUnsent()));
	const auto number = ours.ToSession(own);
	CHECK(number == GearTable::FIRST + 2);
	CHECK(ours.SessionOf(EntryOf(Scoped(1))) == number);
	CHECK(ours.ToOwn(number) == own);
	REQUIRE(ours.Find(number) != nullptr);
	CHECK(*ours.Find(number) == EntryOf(Scoped(1)));

	// a friend's gun we never named has the session's number alone, and asking gives it none of ours
	CHECK(ours.SessionOf(EntryOf(Rifle(1))) == GearTable::FIRST);
	CHECK(ours.ToOwn(GearTable::FIRST) == 0);
	CHECK(ours.TakeUnsent().empty());
	CHECK(ours.Find(GearTable::FIRST + 3) == nullptr);
	CHECK(ours.ToOwn(GearTable::FIRST + 3) == 0);
	CHECK(ours.ToSession(Protocol::OwnGearItem(9)) == 0);
}

TEST("gear stacks: a friend's gun that differs from ours in its template has one number, and is the session's gun")
{
	Session session;
	Names   ours;
	auto    first = Scoped(1);
	first.templateIndex = 3;
	Names theirs;
	(void)theirs.Own(first);
	ours.Learn(session.Hear(theirs.TakeUnsent()));
	const auto own = ours.Own(Scoped(1));
	CHECK(ours.ToSession(own) == GearTable::FIRST);
	CHECK(ours.ToOwn(GearTable::FIRST) == own);
	REQUIRE(ours.Find(GearTable::FIRST) != nullptr);
	CHECK(ours.Find(GearTable::FIRST)->templateIndex == 3);
}

TEST("gear stacks: a number told again keeps what it stood for")
{
	Names names;
	names.Learn({ { { GearTable::FIRST, EntryOf(Scoped(1)) } } });
	names.Learn({ { { GearTable::FIRST, EntryOf(Stocked(1)) } } });
	REQUIRE(names.Find(GearTable::FIRST) != nullptr);
	CHECK(*names.Find(GearTable::FIRST) == EntryOf(Scoped(1)));
	CHECK(names.SessionOf(EntryOf(Stocked(1))) == 0);
}

TEST("gear stacks: a name with control characters, or one too long, is the same gun in our game and the session")
{
	// the cut comes first, as on the wire: 130 bytes with two control characters among the first 128 end up 126 long
	const std::string mixed = "\x01\n" + std::string(128, 'a');
	// a character of two bytes across the limit goes whole
	const std::string cut = std::string(127, 'b') + "\xC3\xA9";
	CHECK(EntryOf(Named("Old\tFaith\x7F" "ful")).name == "OldFaithful");
	CHECK(EntryOf(Named(mixed)).name == std::string(126, 'a'));
	CHECK(EntryOf(Named(cut)).name == std::string(127, 'b'));

	for (const auto& name : { std::string("Old\tFaith\x7F" "ful"), mixed, cut, std::string(400, 'c') }) {
		Session    session;
		Names      names;
		const auto gun = Named(name);
		const auto own = names.Own(gun);
		REQUIRE(own != 0);
		names.Learn(session.Hear(names.TakeUnsent()));
		CHECK(names.ToSession(own) == GearTable::FIRST);
		REQUIRE(names.Find(GearTable::FIRST) != nullptr);
		CHECK((Pick({ Rifle(1), gun }, *names.Find(GearTable::FIRST), 1) == std::vector<Part>{ { 1, 1 } }));
	}
	// nothing but control characters is no name
	CHECK(EntryOf(Named("\n\t")) == EntryOf(Rifle(1)));
}

TEST("gear stacks: a new hello forgets our numbers and the session's")
{
	Names names;
	(void)names.Own(Scoped(1));
	(void)names.TakeUnsent();
	(void)names.Own(Stocked(1));  // not sent yet
	names.Learn({ { { GearTable::FIRST, EntryOf(Scoped(1)) } } });
	names.Hello();
	CHECK(names.TakeUnsent().empty());
	CHECK(names.Find(GearTable::FIRST) == nullptr);
	CHECK(names.SessionOf(EntryOf(Scoped(1))) == 0);
	CHECK(names.Own(Stocked(1)) == Protocol::OwnGearItem(1));
	const auto sent = names.TakeUnsent();
	REQUIRE(sent.size() == 1);
	CHECK((sent[0] == Protocol::GearNames{ 1, { EntryOf(Stocked(1)) } }));
}
