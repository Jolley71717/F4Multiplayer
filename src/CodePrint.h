#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

// A fingerprint of a function's machine code that stays the same when only addresses moved, so the plugin can tell in a
// running game whether a function is the one it was written against (EngineCheck.h). Two builds of the same source by the
// same compiler differ in the distances to other functions and to global data, which are left out. What stays in is
// the instructions, the registers, the constants and the offsets into structures, so a structure whose fields moved shows.
//
// Decode is a length decoder for the x64 code a compiler makes. It refuses what it does not know rather than guess.
// Pure, so it is unit tested (and run over the whole of 1.11.240 where the game is, tests/EngineIdsTests.cpp).
namespace CodePrint
{
	struct Instruction
	{
		std::size_t length = 0;
		std::size_t dispAt = 0;       // where its 4-byte displacement or branch distance is, 0 for none
		bool        relative = false;  // that is counted from the instruction's end (rip-relative data, a call, a jump)
		bool        branch = false;    // a call or jump with a 4-byte distance (relative too)
	};

	namespace Detail
	{
		// Whether an opcode of the one-byte map is followed by a ModRM byte.
		constexpr bool HasModRM(std::uint8_t a_op)
		{
			if (a_op < 0x40) {
				return (a_op & 7) < 4;
			}
			return a_op == 0x63 || a_op == 0x69 || a_op == 0x6B || (a_op >= 0x80 && a_op <= 0x8F) || a_op == 0xC0 || a_op == 0xC1 || a_op == 0xC6 || a_op == 0xC7 ||
			       (a_op >= 0xD0 && a_op <= 0xD3) || (a_op >= 0xD8 && a_op <= 0xDF) || a_op == 0xF6 || a_op == 0xF7 || a_op == 0xFE || a_op == 0xFF;
		}

		// The same for the 0F map.
		constexpr bool HasModRM0F(std::uint8_t a_op)
		{
			return !((a_op >= 0x05 && a_op <= 0x09) || a_op == 0x0B || a_op == 0x0E || (a_op >= 0x30 && a_op <= 0x37) || a_op == 0x77 || (a_op >= 0x80 && a_op <= 0x8F) ||
					 (a_op >= 0xA0 && a_op <= 0xA2) || (a_op >= 0xA8 && a_op <= 0xAA) || (a_op >= 0xC8 && a_op <= 0xCF));
		}

		// An opcode of the 0F map with a one-byte constant after its operand.
		constexpr bool HasByte0F(std::uint8_t a_op)
		{
			return (a_op >= 0x70 && a_op <= 0x73) || a_op == 0xA4 || a_op == 0xAC || a_op == 0xBA || a_op == 0xC2 || (a_op >= 0xC4 && a_op <= 0xC6);
		}

		// Opcodes that do not exist in 64-bit code (or that no compiler makes), so what is read is not code.
		constexpr bool Unknown(std::uint8_t a_op)
		{
			return (a_op < 0x40 && (a_op & 7) >= 6) || (a_op >= 0x60 && a_op <= 0x62) || a_op == 0x82 || a_op == 0x9A || a_op == 0xCE || (a_op >= 0xD4 && a_op <= 0xD6) || a_op == 0xEA;
		}
	}

	// The instruction at the start of a_code, or nothing when it is not one this knows or a_code ends inside it.
	constexpr std::optional<Instruction> Decode(std::span<const std::uint8_t> a_code)
	{
		std::size_t at = 0;
		const auto  more = [&](std::size_t a_count) { return a_code.size() - at >= a_count; };
		bool        wide = false;   // REX.W
		bool        small = false;  // the 66 prefix, which makes a 4-byte constant a 2-byte one
		for (; more(1); ++at) {
			const auto byte = a_code[at];
			if (byte == 0x66) {
				small = true;
			} else if (byte != 0xF0 && byte != 0xF2 && byte != 0xF3 && byte != 0x2E && byte != 0x36 && byte != 0x3E && byte != 0x26 && byte != 0x64 && byte != 0x65) {
				break;
			}
		}
		if (!more(1)) {
			return std::nullopt;
		}
		if ((a_code[at] & 0xF0) == 0x40) {
			wide = (a_code[at] & 8) != 0;
			if (++at; !more(1)) {
				return std::nullopt;
			}
		}
		Instruction  out;
		bool         operand = false;
		std::size_t  constant = 0;
		std::uint8_t op = a_code[at++];
		if (op == 0xC4 || op == 0xC5) {  // VEX
			std::uint8_t map = 1;
			if (op == 0xC4) {
				if (!more(2)) {
					return std::nullopt;
				}
				map = a_code[at] & 0x1F;
				at += 2;
			} else {
				at += 1;
			}
			if (!more(1) || map < 1 || map > 3) {
				return std::nullopt;
			}
			op = a_code[at++];
			operand = !(map == 1 && op == 0x77);
			constant = map == 3 || (map == 1 && Detail::HasByte0F(op)) ? 1 : 0;
		} else if (op == 0x0F) {
			if (!more(1)) {
				return std::nullopt;
			}
			op = a_code[at++];
			if (op == 0x38 || op == 0x3A) {
				if (!more(1)) {
					return std::nullopt;
				}
				constant = op == 0x3A ? 1 : 0;
				++at;
				operand = true;
			} else if (op >= 0x80 && op <= 0x8F) {
				out.dispAt = at;
				out.relative = out.branch = true;
				at += 4;
			} else {
				operand = Detail::HasModRM0F(op);
				constant = Detail::HasByte0F(op) ? 1 : 0;
			}
		} else {
			if (Detail::Unknown(op)) {
				return std::nullopt;
			}
			const std::size_t full = small && !wide ? 2 : 4;
			operand = Detail::HasModRM(op);
			if ((op < 0x40 && (op & 7) == 4) || op == 0x6A || op == 0x6B || (op >= 0x70 && op <= 0x7F) || op == 0x80 || op == 0x83 || op == 0xA8 || (op >= 0xB0 && op <= 0xB7) || op == 0xC0 ||
				op == 0xC1 || op == 0xC6 || op == 0xCD || (op >= 0xE0 && op <= 0xE7) || op == 0xEB) {
				constant = 1;
			} else if ((op < 0x40 && (op & 7) == 5) || op == 0x68 || op == 0x69 || op == 0x81 || op == 0xA9 || op == 0xC7) {
				constant = full;
			} else if (op >= 0xB8 && op <= 0xBF) {
				constant = wide ? 8 : full;
			} else if (op >= 0xA0 && op <= 0xA3) {
				constant = 8;
			} else if (op == 0xC2 || op == 0xCA) {
				constant = 2;
			} else if (op == 0xC8) {
				constant = 3;
			} else if (op == 0xE8 || op == 0xE9) {
				out.dispAt = at;
				out.relative = out.branch = true;
				at += 4;
			} else if ((op == 0xF6 || op == 0xF7) && more(1) && (a_code[at] & 0x38) < 0x10) {
				constant = op == 0xF6 ? 1 : full;  // test with a constant, the others of the group have none
			}
		}
		if (operand) {
			if (!more(1)) {
				return std::nullopt;
			}
			const auto modrm = a_code[at++];
			const auto mod = modrm >> 6;
			auto       base = modrm & 7;
			if (mod != 3) {
				const bool sib = base == 4;
				if (sib) {
					if (!more(1)) {
						return std::nullopt;
					}
					base = a_code[at++] & 7;
				}
				if (mod == 1) {
					at += 1;
				} else if (mod == 2 || base == 5) {
					out.dispAt = at;
					out.relative = mod == 0 && !sib;
					at += 4;
				}
			}
		}
		at += constant;
		if (at > a_code.size() || at > 15) {
			return std::nullopt;
		}
		out.length = at;
		return out;
	}

	constexpr std::int32_t ReadInt(std::span<const std::uint8_t> a_code, std::size_t a_at)
	{
		return static_cast<std::int32_t>(static_cast<std::uint32_t>(a_code[a_at]) | static_cast<std::uint32_t>(a_code[a_at + 1]) << 8 | static_cast<std::uint32_t>(a_code[a_at + 2]) << 16 |
										 static_cast<std::uint32_t>(a_code[a_at + 3]) << 24);
	}

	// A displacement this large is an address in the game's image (its jump tables are read as image + offset), not a field.
	inline constexpr std::int32_t FIRST_IMAGE_OFFSET = 0x100000;

	inline constexpr std::uint64_t HASH_START = 0xCBF29CE484222325;  // FNV-1a
	constexpr std::uint64_t        Hash(std::uint64_t a_hash, std::uint8_t a_byte) { return (a_hash ^ a_byte) * 0x100000001B3; }

	// The fingerprint of a_code, a whole function, or nothing when it holds something that is not an instruction Decode
	// knows. Never 0. a_image: where in the image it is. A switch's tables lie behind the function's code, inside it for the
	// unwind table, and hold addresses, so the code is read up to the first table it names.
	constexpr std::optional<std::uint64_t> Of(std::span<const std::uint8_t> a_code, std::uint32_t a_image = 0)
	{
		auto        hash = HASH_START;
		std::size_t end = a_code.size();
		for (std::size_t at = 0; at < end;) {
			const auto one = Decode(a_code.subspan(at));
			if (!one) {
				return std::nullopt;
			}
			bool moves = false;
			if (one->dispAt != 0) {
				const auto value = ReadInt(a_code, at + one->dispAt);
				if (one->relative) {
					const auto to = static_cast<std::int64_t>(at + one->length) + value;
					moves = to < 0 || to >= static_cast<std::int64_t>(a_code.size());  // a jump inside the function stays as it is
				} else {
					moves = value >= FIRST_IMAGE_OFFSET;
					const auto table = static_cast<std::int64_t>(value) - a_image;
					if (moves && table >= static_cast<std::int64_t>(at + one->length) && table < static_cast<std::int64_t>(end)) {
						end = static_cast<std::size_t>(table);
					}
				}
			}
			for (std::size_t i = 0; i < one->length; ++i) {
				const bool left = moves && i >= one->dispAt && i < one->dispAt + 4;
				hash = Hash(hash, left ? std::uint8_t{ 0 } : a_code[at + i]);
			}
			at += one->length;
		}
		return hash == 0 ? 1 : hash;
	}
}
