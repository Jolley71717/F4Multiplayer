#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// A compiled Papyrus script (.pex, Fallout 4's format) read into its objects and functions: the C++ twin of
// tools/questscan.cs's GearScan.Pex, which the quest classifier (QuestClassifier.h) walks as questscan's walk does. The
// format is public (the game's own compiler writes it); nothing of the game is needed to read it. Game-free, so it is
// tested on its own (tests/QuestClassifierTests.cpp).
//
// What it reads is views into one string table the Script owns, never copies: a string the file names a thousand times
// (an argument of three bytes can name one of 65,535) is held once, so a script takes memory in step with its file's size
// (a few times it, at most), however it was made. A Script can be moved but not copied, as its views point into itself.
namespace Pex
{
	// One instruction: its opcode (OPS) and its arguments, each written as questscan writes it: an identifier as it is,
	// a string in double quotes, an integer in decimal, a float as .NET Framework's float.ToString() writes it (seven
	// significant digits: 0.5, 1E-05), True or False, None. A call (callmethod, callparent, callstatic) has its fixed
	// arguments, then the ones it passes (their count is not kept).
	struct Instr
	{
		std::uint8_t                  op = 0;
		std::vector<std::string_view> args;
	};

	// A function of a script object, in one of its states ("" the empty state): its parameters in order and every
	// parameter's and local's type by name (parameters first, in the order the file lists them), and its code. A
	// property's getter and setter are read past but not kept, as questscan does.
	struct Function
	{
		std::string_view                                           object;
		std::string_view                                           state;
		std::string_view                                           name;
		std::vector<std::string_view>                              params;
		std::vector<std::pair<std::string_view, std::string_view>> types;
		std::vector<Instr>                                         code;
	};

	// A script object: the script it extends ("" none), its variables' and properties' types by name, and what the file gives its
	// whole-number variables to begin with (not one with no value there, nor one a property's getter or setter names).
	struct Object
	{
		std::string_view                                           name;
		std::string_view                                           parent;
		std::vector<std::pair<std::string_view, std::string_view>> types;
		std::vector<std::pair<std::string_view, std::string_view>> numbers;
	};

	struct Script
	{
		Script() = default;
		Script(Script&&) = default;
		Script& operator=(Script&&) = default;
		Script(const Script&) = delete;
		Script& operator=(const Script&) = delete;

		std::vector<Object>   objects;
		std::vector<Function> functions;  // every object's, in every state, in the file's order
		std::size_t           fileSize = 0;

		// what the views point into: the file's string table, each string quoted once it is used as a string value, and
		// the numbers' text (a deque, so what was written stays where it is)
		std::vector<std::string>                strings;
		std::vector<std::optional<std::string>> quoted;
		std::deque<std::string>                 numbers;
	};

	inline constexpr std::array<std::string_view, 47> OPS = { "nop", "iadd", "fadd", "isub", "fsub", "imul", "fmul", "idiv", "fdiv", "imod", "not", "ineg", "fneg", "assign", "cast",
		"cmp_eq", "cmp_lt", "cmp_le", "cmp_gt", "cmp_ge", "jmp", "jmpt", "jmpf", "callmethod", "callparent", "callstatic", "return", "strcat", "propget", "propset",
		"array_create", "array_length", "array_getelement", "array_setelement", "array_findelement", "array_rfindelement", "is", "struct_create", "struct_get",
		"struct_set", "array_findstruct", "array_rfindstruct", "array_add", "array_insert", "array_removelast", "array_remove", "array_clear" };

	// The fixed arguments of each opcode (a call's passed ones follow them).
	inline constexpr std::array<std::uint8_t, 47> ARGS = { 0, 3, 3, 3, 3, 3, 3, 3, 3, 3, 2, 2, 2, 2, 2, 3, 3, 3, 3, 3, 1, 2, 2, 3, 2, 3, 1, 3, 3, 3, 2, 2, 3, 3, 4, 4, 3, 1, 3,
		3, 5, 5, 3, 3, 1, 3, 1 };

	inline constexpr std::uint8_t kIAdd = 1, kFAdd = 2, kSumsFirst = 1, kComparesLast = 19, kPropSet = 29;
	inline constexpr std::uint8_t kNot = 10, kAssign = 13, kCast = 14, kCmpEq = 15, kJmp = 20, kJmpT = 21, kJmpF = 22, kCallMethod = 23, kCallParent = 24,
								  kCallStatic = 25, kReturn = 26, kPropGet = 28, kArrayGet = 32, kArrayFind = 34, kArrayRFind = 35, kArrayFindStruct = 40, kArrayRFindStruct = 41;

	// The script in a_bytes, or nothing (a_error says why): not a .pex, cut short, or a value or opcode the format
	// doesn't have.
	std::optional<Script> Read(std::span<const std::byte> a_bytes, std::string* a_error = nullptr);

	// A float as .NET Framework's float.ToString() writes it (invariant digits): what questscan's reader gives.
	std::string FloatText(float a_value);
}
