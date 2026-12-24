#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

// A crash of the game's own while an area loads (+693B0E: a dialogue line linked to another whose form type reads CELL).
// The game turns a record's signature ("INFO") into a form type (0x4F) with one function, +312530 (ID 2193107), for every
// form it reads from a plugin file (the form's header read, +2F8EC0, ID 2192544, writes the answer into the form at
// +2F8F06) and for its other callers (17 in all). It keeps its last answer in two globals, the signature and the type, with no lock:
//
//	+312530  cmp ecx,[lastSignature]     3B 0D rel32
//	+312536  mov edx,ecx                 8B D1
//	+312538  jne +312541                 75 07
//	+31253A  mov eax,[lastType]          8B 05 rel32
//	+312540  ret                         C3
//	+312541  xor eax,eax ...             33 C0 ...   the table of 159 signatures searched, both globals written, the type last answered
//
// Two threads load forms at once (the main thread and a loader). When one compares, finds its signature, and the other
// writes its own answer before the first reads the type, the first gets the other's type: a dialogue line made as a cell.
// The game drops a link to a form of the wrong type to null, and here reads through it. Read in the game's code (1.11.240)
// from a full dump of the crash; the two threads were not caught at it.
//
// The fix makes the jne a jmp, so the table is searched every time and the globals are written but never read. The
// search keeps its answer in a register. Free of the game: tests/FormTypeLookupTests.cpp steps two threads through every
// order.
namespace FormTypeLookup
{
	inline constexpr std::uint64_t FUNCTION_ID = 2193107;

	inline constexpr std::size_t  JUMP_AT = 8;         // the jump's opcode, from the function's start
	inline constexpr std::uint8_t JUMP_IF_NEW = 0x75;  // jne: the search only when the signature isn't the last one
	inline constexpr std::uint8_t JUMP_ALWAYS = 0xEB;  // jmp: always

	// The function's start. ANY: the two globals' places, which differ with the build.
	inline constexpr std::int16_t                 ANY = -1;
	inline constexpr std::array<std::int16_t, 19> START{ 0x3B, 0x0D, ANY, ANY, ANY, ANY, 0x8B, 0xD1, JUMP_IF_NEW, 0x07, 0x8B, 0x05, ANY, ANY, ANY, ANY, 0xC3, 0x33, 0xC0 };

	// Whether the function starts as 1.11.240 has it, unpatched.
	[[nodiscard]] constexpr bool Matches(std::span<const std::uint8_t> a_bytes)
	{
		if (a_bytes.size() < START.size()) {
			return false;
		}
		for (std::size_t i = 0; i < START.size(); ++i) {
			if (START[i] != ANY && a_bytes[i] != START[i]) {
				return false;
			}
		}
		return true;
	}

	// The signatures and types the dev command asks for (a dialogue line's and a cell's, as in the crash): the letters as the
	// file has them, read as a number.
	[[nodiscard]] constexpr std::uint32_t Signature(const char (&a_letters)[5])
	{
		std::uint32_t out = 0;
		for (std::size_t i = 0; i < 4; ++i) {
			out |= static_cast<std::uint32_t>(static_cast<std::uint8_t>(a_letters[i])) << (8 * i);
		}
		return out;
	}
	inline constexpr std::uint32_t INFO = Signature("INFO");
	inline constexpr std::uint32_t CELL = Signature("CELL");
	inline constexpr std::uint32_t INFO_TYPE = 0x4F;
	inline constexpr std::uint32_t CELL_TYPE = 0x3F;

	// Whether the dev command may run its two threads: with the fix off a form read meanwhile could get a wrong type for
	// good, so only at the main menu, with no world and nothing loading.
	struct Place
	{
		bool mainMenu = false;       // the main menu is open
		bool loadingScreen = false;  // a loading screen is up
		bool inCell = false;         // the player is in a cell: a save is loaded
	};
	[[nodiscard]] constexpr bool MayRace(const Place& a_place)
	{
		return a_place.mainMenu && !a_place.loadingScreen && !a_place.inCell;
	}

	inline constexpr std::uint32_t RACE_MILLIONS = 4;       // the lookups each thread makes, if not said
	inline constexpr std::uint32_t MAX_RACE_MILLIONS = 20;  // the main thread waits for them
}
