#pragma once

#include "game/SneakKey.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>

// The head of the game's BSInputEnableManager (Fallout4.exe 1.11.240), what is on and off for the player's input:
//   +110 the lock of the cached and forced masks (owner thread, then count at +114)
//   +118 cached user events, +11C cached other events: the layers in use ANDed together (+166AB60, ID 2268269)
//   +120 forced user events, +124 forced other events (Game.ForceEnablePlayerControls: +1668E20, ID 2268250, and +1668F20)
//   +128 the lock of the layers (owner thread, then count at +12C), taken before the first one wherever both are held
//   +130 the layers' masks, +148 who holds them, +160 their names
//
// CommonLibF4's class says the same in its comments, but compiles otherwise: its singleton base is empty and its locks need
// only 4-byte alignment, so everything from +110 to +12F sits 4 bytes too low there, until the first array is aligned to 8
// again. A mask read through it is its neighbour, and its layerLock lies over the forced other events and the owner of
// the game's own lock. So those are never read or locked through it, only through InputLayers.h (which asserts both).
//
// No game calls, unit tested.
namespace InputLayers
{
	struct Lock
	{
		std::uint32_t owner = 0;  // the thread holding it, 0 for none
		std::uint32_t count = 0;
	};

	struct Masks
	{
		std::uint32_t cachedUser = ~0u;
		std::uint32_t cachedOther = ~0u;
		std::uint32_t forcedUser = 0;
		std::uint32_t forcedOther = 0;

		// The game's own check of a user event (+1668C20, ID 2268248).
		[[nodiscard]] constexpr bool Lets(std::uint32_t a_event) const { return SneakKey::EventEnabled(cachedUser, forcedUser, a_event); }
	};

	struct ManagerHead
	{
		std::byte      sources[0x108];  // 000 its three event sources
		std::uint64_t  singleton;       // 108 the empty singleton base, and the padding after it
		Lock           cacheLock;       // 110
		Masks          masks;           // 118
		Lock           layerLock;       // 128
	};
	static_assert(offsetof(ManagerHead, cacheLock) == 0x110);
	static_assert(offsetof(ManagerHead, masks) + offsetof(Masks, cachedUser) == 0x118);
	static_assert(offsetof(ManagerHead, masks) + offsetof(Masks, cachedOther) == 0x11C);
	static_assert(offsetof(ManagerHead, masks) + offsetof(Masks, forcedUser) == 0x120);
	static_assert(offsetof(ManagerHead, masks) + offsetof(Masks, forcedOther) == 0x124);
	static_assert(offsetof(ManagerHead, layerLock) == 0x128);
	static_assert(sizeof(ManagerHead) == 0x130);

	// The masks of the manager at a_manager.
	[[nodiscard]] inline Masks MasksOf(const void* a_manager)
	{
		Masks masks;
		std::memcpy(&masks, static_cast<const std::byte*>(a_manager) + offsetof(ManagerHead, masks), sizeof(masks));
		return masks;
	}

	// Whether the masks read are the ones the game goes by. The cached ones are always the layers in use ANDed together, but
	// for the moment between a layer's last holder letting go and the game's next rebuild (+166AD20, ID 2268272). So only the
	// same difference at LOOKS looks in a row, seconds apart, is one. Said once: a wrong offset stays wrong.
	class DriftWatch
	{
	public:
		static constexpr int LOOKS = 3;

		struct Look
		{
			std::uint32_t cachedUser = ~0u, cachedOther = ~0u;  // as read
			std::uint32_t layersUser = ~0u, layersOther = ~0u;  // the layers in use ANDed together
			bool          readLets = true, gameLets = true;     // whether the player may move, by the masks read and by the game's check

			bool operator==(const Look&) const = default;
			[[nodiscard]] constexpr bool Differs() const { return cachedUser != layersUser || cachedOther != layersOther || readLets != gameLets; }
		};

		// Whether to say so now.
		bool Saw(const Look& a_look)
		{
			if (!a_look.Differs()) {
				last.reset();
				return false;
			}
			looks = last == a_look ? looks + 1 : 1;
			last = a_look;
			if (looks < LOOKS || told) {
				return false;
			}
			told = true;
			return true;
		}

	private:
		std::optional<Look> last;
		int                 looks = 0;
		bool                told = false;
	};
}
