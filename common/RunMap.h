#pragma once

// Which of our own code ran, for picking the rig plans a change needs. Only in a build configured with `xmake f --runmap=y`
// (F4MP_RUN_MAP): never in a release. The compiler (clang's -fsanitize-coverage=inline-bool-flag,pc-table) gives each block of
// our code a flag it sets as the block runs, and a table of where each block is. Nothing is called as the game runs.
#ifdef F4MP_RUN_MAP

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>

namespace RunMap
{
	struct Counts
	{
		std::size_t blocks = 0;  // in this build
		std::size_t ran = 0;     // since the start, or the last Clear
	};

	// None: the flags and the table don't belong together, so nothing can be said of what ran.
	[[nodiscard]] std::optional<Counts> Count();

	void Clear();

	// Every block, one a line: where it is from the module's start (hexadecimal), 1 or 0 for whether it ran, and "f" for a
	// function's first block. The first line says how many there are. An error, or empty when written.
	[[nodiscard]] std::string Write(const std::filesystem::path& a_file);
}

#endif
