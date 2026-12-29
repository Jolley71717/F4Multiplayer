// Where the game keeps what is on and off for the player's input (src/game/InputLayersLayout.h).

#include "SourceTree.h"
#include "Test.h"

#include "game/InputLayersLayout.h"

#include <array>
#include <cstring>
#include <filesystem>

namespace
{
	constexpr std::uint32_t MOVEMENT = 1u << 0;
	constexpr std::uint32_t LOOKING = 1u << 1;

	// The manager's bytes, as the game lays them out.
	struct Manager
	{
		std::array<std::byte, 0x180> bytes{};

		void Put(std::size_t a_offset, std::uint32_t a_value) { std::memcpy(bytes.data() + a_offset, &a_value, sizeof(a_value)); }
	};

	// A player held by a quest, as read in a game: the cached masks at +118 and +11C.
	Manager Held()
	{
		Manager manager;
		manager.Put(0x118, 0xFFFFFABE);
		manager.Put(0x11C, 0xFFFFFFCD);
		return manager;
	}
}

TEST("input layers: a held player reads as held, from the game's own bytes")
{
	const auto held = Held();
	const auto masks = InputLayers::MasksOf(held.bytes.data());
	CHECK(masks.cachedUser == 0xFFFFFABEu);
	CHECK(masks.cachedOther == 0xFFFFFFCDu);
	CHECK(masks.forcedUser == 0u);
	CHECK(masks.forcedOther == 0u);
	CHECK(!masks.Lets(MOVEMENT));
	CHECK(masks.Lets(LOOKING));
	// 4 bytes lower, where CommonLibF4's class has them, the lock's counter is read for the cached mask and the cached other
	// events for the forced ones: movement then always reads as on.
	std::array<std::byte, 0x184> lower{};
	std::memcpy(lower.data() + 4, held.bytes.data(), held.bytes.size());
	const auto shifted = InputLayers::MasksOf(lower.data());
	CHECK(shifted.Lets(MOVEMENT));
}

TEST("input layers: the locks' words are not masks, and a forced event wins")
{
	auto manager = Held();
	manager.Put(0x110, 0x1234);  // the masks' lock is held
	manager.Put(0x114, 1);
	manager.Put(0x128, 0x1234);  // and the layers' lock
	manager.Put(0x12C, 1);
	auto masks = InputLayers::MasksOf(manager.bytes.data());
	CHECK(!masks.Lets(MOVEMENT));
	CHECK(masks.forcedOther == 0u);
	manager.Put(0x120, MOVEMENT);
	manager.Put(0x124, 0x40);
	masks = InputLayers::MasksOf(manager.bytes.data());
	CHECK(masks.Lets(MOVEMENT));
	CHECK(masks.forcedOther == 0x40u);
}

TEST("input layers: masks that stay off the layers are told once, a moment's difference never")
{
	using Look = InputLayers::DriftWatch::Look;
	InputLayers::DriftWatch watch;
	const Look              same{ .cachedUser = 0xFFFFFABE, .layersUser = 0xFFFFFABE };
	const Look              off{ .cachedUser = 0, .layersUser = 0xFFFFFABE };
	const Look              otherOff{ .cachedUser = 0, .layersUser = 0xFFFFFFFE };
	CHECK(!watch.Saw({}));
	CHECK(!watch.Saw(same));
	// Two looks and it is right again, and two different ones: each was a layer on its way.
	CHECK(!watch.Saw(off));
	CHECK(!watch.Saw(off));
	CHECK(!watch.Saw(same));
	CHECK(!watch.Saw(off));
	CHECK(!watch.Saw(off));
	CHECK(!watch.Saw(otherOff));
	CHECK(!watch.Saw(otherOff));
	CHECK(watch.Saw(otherOff));
	CHECK(!watch.Saw(otherOff));
	CHECK(!watch.Saw(off));
}

TEST("input layers: the game's check saying otherwise is a difference too")
{
	InputLayers::DriftWatch watch;
	const InputLayers::DriftWatch::Look look{ .readLets = true, .gameLets = false };
	CHECK(!watch.Saw(look));
	CHECK(!watch.Saw(look));
	CHECK(watch.Saw(look));
}

TEST("input layers: only InputLayers takes the manager's locks")
{
	// Through the library's class a lock is taken 4 bytes too low: it guards nothing, and writes over the forced masks. New
	// code that is written beside this one (the story natives were) must read through InputLayers too.
	const auto root = SourceTree::Root();
	REQUIRE(root);
	for (const auto& entry : std::filesystem::recursive_directory_iterator{ *root / "src" }) {
		const auto name = entry.path().filename().string();
		if (!entry.is_regular_file() || (entry.path().extension() != ".cpp" && entry.path().extension() != ".h") || name.starts_with("InputLayers")) {
			continue;
		}
		const auto text = SourceTree::Read(entry.path());
		if (text.contains("BSInputEnableManager")) {
			CHECK(!text.contains("->layerLock"));
			CHECK(!text.contains("->cacheLock"));
		}
	}
}
