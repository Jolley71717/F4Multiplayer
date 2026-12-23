// The biped slots two worn pieces want equally, and when a change put on a friend's stand-in would leave one of them to
// another piece than their owner's game shows (game/BipedTies.h).

#include "Test.h"

#include "game/BipedTies.h"

namespace
{
	using namespace BipedTies;

	constexpr std::uint32_t Slot(int a_slot)
	{
		return std::uint32_t{ 1 } << (a_slot - FIRST_SLOT);
	}

	// The base game's own case: the uniform's gloves take the ring's slot too, all at priority 0.
	constexpr std::uint32_t UNIFORM = 0x00148B86;
	constexpr std::uint32_t RING = 0x0008925C;
	constexpr std::uint32_t HAT = 0x000F4D22;
	constexpr std::uint32_t OTHER_UNIFORM = 0x002223E3;

	Piece Uniform(std::uint32_t a_item = UNIFORM, std::uint32_t a_gloves = 0x0020DCDA)
	{
		return { a_item, Slot(33) | Slot(34) | Slot(35), { { a_item + 1, Slot(33), 0 }, { a_gloves, Slot(34) | Slot(35) | Slot(51), 0 } } };
	}

	Piece Ring(std::uint8_t a_priority = 0)
	{
		return { RING, Slot(51), { { 0x0008925B, Slot(51), a_priority } } };
	}

	Piece Hat()
	{
		return { HAT, Slot(30), { { HAT + 1, Slot(30), 0 } } };
	}
}

TEST("biped ties: two pieces whose addons want a slot equally are a tie, in the order they are worn")
{
	const auto ties = Find({ Uniform(), Hat(), Ring() });
	REQUIRE(ties.size() == 1);
	CHECK(ties[0].slot == 51);
	CHECK((ties[0].claims == std::vector<Claim>{ { UNIFORM, 0x0020DCDA }, { RING, 0x0008925B } }));
	CHECK(Find({ Ring(), Uniform() })[0].claims.front().item == RING);
}

TEST("biped ties: a higher priority, an addon two pieces share, or a piece's own two addons are no tie")
{
	CHECK(Find({ Uniform(), Ring(1) }).empty());
	CHECK(Find({ Ring(1), Uniform() }).empty());
	CHECK(Find({ { 1, Slot(33), { { 9, Slot(36), 0 } } }, { 2, Slot(41), { { 9, Slot(36), 0 } } } }).empty());
	CHECK(Find({ { 1, Slot(33), { { 8, Slot(36), 0 }, { 9, Slot(36), 0 } } } }).empty());
	CHECK(Find({}).empty());
	// A third piece above two equal ones settles it.
	CHECK(Find({ { 1, Slot(33), { { 7, Slot(36), 0 } } }, { 2, Slot(41), { { 8, Slot(36), 0 } } }, { 3, Slot(42), { { 9, Slot(36), 5 } } } }).empty());
}

TEST("biped ties: a change that puts a piece on ahead of the one that holds its slot needs a fresh dressing")
{
	const std::vector pieces{ Uniform(), Ring() };
	// The owner's uniform comes first; the stand-in has the ring on, or just carries it before the uniform.
	CHECK(OrderLost({ UNIFORM, RING }, pieces, { RING }, { RING }, {}));
	CHECK(OrderLost({ UNIFORM, RING }, pieces, { RING }, { UNIFORM, RING }, {}));
	CHECK(OrderLost({ UNIFORM, RING }, pieces, {}, { RING }, {}));
	// The uniform's copy given again goes behind the ring.
	CHECK(OrderLost({ UNIFORM, RING }, pieces, { UNIFORM, RING }, { UNIFORM, RING }, { UNIFORM }));
}

TEST("biped ties: a change that keeps the owner's order, or has no tie in it, is put on over what is worn")
{
	const std::vector pieces{ Uniform(), Ring() };
	CHECK(!OrderLost({ UNIFORM, RING }, pieces, { UNIFORM }, { UNIFORM }, {}));
	CHECK(!OrderLost({ UNIFORM, RING }, pieces, {}, {}, {}));
	CHECK(!OrderLost({ UNIFORM, RING }, pieces, { UNIFORM, RING }, { UNIFORM, RING }, { RING }));
	// Dressed afresh once, it is in the owner's order: the next change asks for no other.
	CHECK(!OrderLost({ UNIFORM, RING, HAT }, { Uniform(), Ring(), Hat() }, { UNIFORM, RING }, { UNIFORM, RING }, {}));
	// No tie: any order will do.
	CHECK(!OrderLost({ HAT, RING }, { Hat(), Ring() }, { RING }, { RING }, {}));
	CHECK(!OrderLost({ UNIFORM, RING }, { Uniform(), Ring(1) }, { RING }, { RING }, {}));
}

TEST("biped ties: taking a copy away moves the last item into its place, as the engine does")
{
	// The hat replaced: the ring moves ahead of the uniform.
	CHECK(OrderLost({ HAT, UNIFORM, RING }, { Hat(), Uniform(), Ring() }, { HAT, UNIFORM, RING }, { HAT, UNIFORM, RING }, { HAT }));
}

TEST("biped ties: a piece that comes off holds its slot against the new one, unless the engine takes it off first")
{
	// The ring comes off for a uniform put on.
	CHECK(OrderLost({ UNIFORM }, { Uniform(), Ring() }, { RING }, { RING }, {}));
	// One uniform for another: their own slots overlap, so the old one is off before the new one is drawn.
	CHECK(!OrderLost({ OTHER_UNIFORM }, { Uniform(OTHER_UNIFORM, 0x0020DCDB), Uniform() }, { UNIFORM }, { UNIFORM }, {}));
}

TEST("biped slots: armor worn over an outfit whose slots overlap it here is left off, never the outfit")
{
	// A layering mod in the owner's game only: there the coat's own slots are 33 and 36 to 40, here they are the game's.
	constexpr std::uint32_t COAT = 0x000E2E2C;
	constexpr std::uint32_t CHEST = 0x0011D3C3;
	const auto              limbs = Slot(41) | Slot(42) | Slot(43) | Slot(44) | Slot(45);
	const Piece             coat{ COAT, Slot(33) | limbs, {} };
	const Piece             chest{ CHEST, Slot(41), {} };
	CHECK((LeftOff({ coat, chest, Hat() }) == std::vector<std::uint32_t>{ CHEST }));
	CHECK((LeftOff({ Hat(), chest, coat }) == std::vector<std::uint32_t>{ CHEST }));  // whatever the order
	// The mod in both games: everything goes on.
	const Piece layered{ COAT, Slot(33) | Slot(36) | Slot(37) | Slot(38) | Slot(39) | Slot(40), {} };
	CHECK(LeftOff({ chest, layered, Hat() }).empty());
	CHECK(LeftOff({}).empty());
	// Nothing on the body in it: the first in the owner's order stays.
	CHECK((LeftOff({ Ring(), { 5, Slot(51), {} } }) == std::vector<std::uint32_t>{ 5 }));
}

TEST("biped ties: the addons drawn are those of index 0 and of the index named, or the highest below it")
{
	const std::vector<std::uint16_t> indexes{ 0, 1, 3, 3 };
	CHECK((Drawn(indexes, 0) == std::vector<bool>{ true, false, false, false }));
	CHECK((Drawn(indexes, 1) == std::vector<bool>{ true, true, false, false }));
	CHECK((Drawn(indexes, 2) == std::vector<bool>{ true, true, false, false }));
	CHECK((Drawn(indexes, 3) == std::vector<bool>{ true, false, true, true }));
	CHECK((Drawn({ 1, 2 }, 0) == std::vector<bool>{ false, false }));  // a raider's armor without its mods draws nothing
}
