#include "Test.h"
#include "game/FrameKit.h"

#include <limits>

// The pieces on a frame one game made at runtime, as the owner's game sends them and every other game puts them on its
// copy (game/FrameKit.h).

using Protocol::LentItem;

namespace
{
	constexpr std::uint32_t HELMET = 0x00154ABC;
	constexpr std::uint32_t LEFT_ARM = 0x00154ABD;
	constexpr std::uint32_t TORSO = 0x00154ABE;
	constexpr std::uint32_t CORE = 0x00075FE4;
	constexpr std::uint32_t PAINT = 0x0018ADA6;
	constexpr std::uint32_t LINING = 0x0018ADA7;

	FrameKit::Kit Suit()
	{
		return { LentItem{ .slot = 0, .base = HELMET, .templateIndex = 1, .mods = { { PAINT, 0, 1 }, { LINING, 0, 1 } }, .health = 0.5f },
			LentItem{ .slot = 1, .base = LEFT_ARM, .health = 1.0f },
			LentItem{ .slot = 2, .base = CORE, .health = 0.8f, .core = true } };
	}
}

TEST("frame kit: two kits show the same suit whatever their order, slots and mod order")
{
	const auto kit = Suit();
	CHECK(FrameKit::Same(kit, kit));
	auto shuffled = kit;
	std::ranges::reverse(shuffled);
	for (std::uint8_t i = 0; i < shuffled.size(); ++i) {
		shuffled[i].slot = static_cast<std::uint8_t>(5 + i);
	}
	std::ranges::reverse(shuffled[2].mods);  // the helmet, last now
	CHECK(FrameKit::Same(kit, shuffled));
	// A fraction of a percent worn off is no news, a percent is.
	auto worn = kit;
	worn[0].health = 0.501f;
	CHECK(FrameKit::Same(kit, worn));
	worn[0].health = 0.49f;
	CHECK(!FrameKit::Same(kit, worn));
}

TEST("frame kit: a piece, a mod, a name or the core changed is another suit")
{
	const auto kit = Suit();
	auto other = kit;
	other.pop_back();
	CHECK(!FrameKit::Same(kit, other));  // the core taken out
	other = kit;
	other[1].base = TORSO;
	CHECK(!FrameKit::Same(kit, other));
	other = kit;
	other[0].mods.pop_back();
	CHECK(!FrameKit::Same(kit, other));
	other = kit;
	other[0].mods[0].rank = 2;
	CHECK(!FrameKit::Same(kit, other));
	other = kit;
	other[0].templateIndex = 2;
	CHECK(!FrameKit::Same(kit, other));
	other = kit;
	other[1].name = "Named Arm";
	CHECK(!FrameKit::Same(kit, other));
	other = kit;
	other[1].core = true;
	CHECK(!FrameKit::Same(kit, other));
	// A condition that is no number compares as one below every real one, the same each time.
	other = kit;
	other[1].health = std::numeric_limits<float>::quiet_NaN();
	CHECK(!FrameKit::Same(kit, other));
	CHECK(FrameKit::Same(other, other));
}

TEST("frame kit: the owner sends the first kit, an empty one too, and then only a change")
{
	const auto kit = Suit();
	CHECK(FrameKit::Due(std::nullopt, kit));
	CHECK(FrameKit::Due(std::nullopt, {}));
	CHECK(!FrameKit::Due(kit, kit));
	CHECK(!FrameKit::Due(FrameKit::Kit{}, {}));
	auto off = kit;
	off.erase(off.begin() + 1);  // the arm taken off
	CHECK(FrameKit::Due(kit, off));
	CHECK(FrameKit::Due(kit, {}));  // every piece taken off
}

TEST("frame kit: a copy gets the pieces with their mods, never the core")
{
	const auto pieces = FrameKit::PiecesOf(Suit());
	CHECK((pieces.items == std::vector<std::uint32_t>{ HELMET, LEFT_ARM }));
	REQUIRE(pieces.mods.size() == 1);
	CHECK(pieces.mods[0].item == HELMET);
	CHECK(pieces.mods[0].templateIndex == 1);
	CHECK(pieces.mods[0].mods.size() == 2);
	CHECK(FrameKit::PiecesOf({}) == FrameKit::Pieces{});
	// Only a core: nothing goes on.
	CHECK(FrameKit::PiecesOf({ LentItem{ .slot = 0, .base = CORE, .core = true } }).items.empty());
}

TEST("frame kit: a base named twice goes on twice, with the first one's mods")
{
	FrameKit::Kit kit{ LentItem{ .slot = 0, .base = HELMET, .mods = { { PAINT, 0, 1 } } }, LentItem{ .slot = 1, .base = HELMET, .mods = { { LINING, 0, 1 } } },
		LentItem{ .slot = 2, .base = 0 } };
	const auto pieces = FrameKit::PiecesOf(kit);
	CHECK((pieces.items == std::vector<std::uint32_t>{ HELMET, HELMET }));  // the item with no base left out
	REQUIRE(pieces.mods.size() == 1);
	CHECK(pieces.mods[0].mods[0].mod == PAINT);
}

TEST("frame kit: a copy that holds those pieces already is left as it is")
{
	CHECK(FrameKit::Holds({ LEFT_ARM, HELMET }, { HELMET, LEFT_ARM }));
	CHECK(FrameKit::Holds({}, {}));
	CHECK(!FrameKit::Holds({ HELMET }, { HELMET, LEFT_ARM }));
	CHECK(!FrameKit::Holds({ HELMET, LEFT_ARM }, { HELMET }));  // a piece taken off since
	CHECK(!FrameKit::Holds({ HELMET, HELMET }, { HELMET }));
}

TEST("frame kit: the latest kit goes on a placed copy nobody is in, once")
{
	const FrameKit::CopyFacts ready{ .known = true, .there = true };
	CHECK(FrameKit::Fills(ready));
	auto facts = ready;
	facts.known = false;
	CHECK(!FrameKit::Fills(facts));  // nothing heard of its pieces
	facts = ready;
	facts.there = false;
	CHECK(!FrameKit::Fills(facts));  // no copy placed yet: it waits
	facts = ready;
	facts.lent = true;
	CHECK(!FrameKit::Fills(facts));  // the loan's own kit is on it
	facts = ready;
	facts.occupied = true;
	CHECK(!FrameKit::Fills(facts));  // a stand-in in it, or climbing in
	facts = ready;
	facts.leaving = true;
	CHECK(!FrameKit::Fills(facts));
	facts = ready;
	facts.done = true;
	CHECK(!FrameKit::Fills(facts));
}
