#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

// The sounds the audio manager holds, for the dev command sounds. A file of its own: its reads stand in __try, and clang-cl
// compiles such a file with /EHa (xmake.lua, guarded_reads), which clang 20 can't do to DevCommands.cpp (the link fails).
namespace SoundSnapshot
{
	// One sound as Take copied it: plain data, read under SEH.
	struct Row
	{
		std::uint32_t                id = 0;
		bool                         follows = false;
		char                         node[64]{};
		std::uint32_t                chain = 0;          // how many of the followed node's parents were read
		std::array<std::uintptr_t, 8> userData{};        // each one's user data, the followed node first
		std::array<std::uint32_t, 8>  formId{};          // the form ID that user data's head holds (TESForm::formID)
	};

	// Copies up to a_max sounds of the audio manager, while its thread runs: a list it changes meanwhile, or a node it
	// frees, faults here and ends the copy (what was copied stays), instead of the game. Plain data only (SEH): forms
	// are looked up by the caller, outside it.
	std::size_t Take(RE::BSAudioManager* a_audio, Row* a_rows, std::size_t a_max, bool* a_more);
}
