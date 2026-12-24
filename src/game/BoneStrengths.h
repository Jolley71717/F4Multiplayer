#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <shared_mutex>
#include <utility>

namespace RE
{
	class TESNPC;
}

// The game keeps how strongly each NPC's bone sculpt is drawn ("facial morph intensity") in one table for all of them
// (+2F092B0), and nothing in it guards that table: a leveled NPC is put together on whichever job thread needs it, copying
// its template's strength in, so two of them can change it at once. One thread then follows a link the other is moving:
// EXCEPTION_ACCESS_VIOLATION at +663824, in the insert (ID 2207568), the rig, 2026-12-24.
//
// Every call the game makes of the table's three functions goes through one lock of ours: the insert, the removal, and the
// reader (TESNPC::GetFacialBoneMorphIntensity). Eight calls in five functions, all or none. None of the three calls anything
// that comes back to the table, so the lock is never asked for twice by one thread. Our own reads take it as well (Of); our
// own writes go through the game's setter, whose two calls are among the eight.
namespace BoneStrengths
{
	// Changes one at a time, reads together. The table isn't in here: free of the game, so it is tested.
	class Lock
	{
	public:
		template <class F>
		decltype(auto) Change(F&& a_do)
		{
			const std::unique_lock held{ mutex };
			return std::forward<F>(a_do)();
		}

		template <class F>
		decltype(auto) Read(F&& a_do)
		{
			const std::shared_lock held{ mutex };
			return std::forward<F>(a_do)();
		}

	private:
		std::shared_mutex mutex;
	};

	enum class Calls : std::uint8_t
	{
		kInsert,  // +6637B0, ID 2207568
		kRemove,  // +667430, ID 2207675
		kRead,    // +654E20, ID 2207416
	};

	struct Site
	{
		std::uint32_t function;  // its Address Library ID
		std::size_t   offset;    // of the call in it
		Calls         calls;
	};

	// 1.11.240. Every call of the three there is.
	inline constexpr std::array<Site, 8> SITES{ {
		{ 2207356, 0x475, Calls::kInsert },  // TESNPC's copy (+650FE0)
		{ 2207415, 0x049, Calls::kInsert },  // the setter (+654DC0)
		{ 2207356, 0x44D, Calls::kRemove },
		{ 2207415, 0x024, Calls::kRemove },
		{ 2207354, 0x2B7, Calls::kRemove },  // TESNPC's clear (+64EF50)
		{ 2207356, 0x419, Calls::kRead },
		{ 2207361, 0x3FD, Calls::kRead },  // +651E20
		{ 2207414, 0x0F7, Calls::kRead },  // +654BB0
	} };

	// At plugin load, before the game makes an NPC. Three trampoline stubs. False, said in the log, when a call isn't where
	// 1.11.240 has it: then the game is left as it is.
	bool Install();

	// An NPC's strength, 1 for one that isn't in the table.
	[[nodiscard]] float Of(RE::TESNPC& a_npc);
}
