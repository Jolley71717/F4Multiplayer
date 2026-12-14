#pragma once

#include "trace/Host.h"
#include "trace/Mark.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>

// The engine trace (docs/ENGINE-TRACE.md): which of the engine's functions the game runs, how often, on which threads and
// in what order against each other and against the plugin's own work, counted while the game runs so a fix is proved on
// the rig rather than inferred from the decompile.
//
// Self-contained: it knows the game through CommonLibF4 and its own probe table (Probes.h) only, and everything else
// through its Host and its Command. Built as its own library (xmake's F4MPTrace) so it can become a plugin of its own.
// Nothing is patched until Command("on ...") names probes, and with recording off each probe costs one byte read.
namespace Trace
{
	// At plugin load: the host, and the game's main thread (what the counts call `main`).
	void Init(Host& a_host, std::uint32_t a_mainThread);

	// The control language, on the main thread: on, off, dump, clear, list, only, ring, order, between, status. A reply
	// for the caller (the dev channel; a console of the trace's own one day).
	std::string Command(std::string_view a_args);

	// Each frame, on the main thread: the line every 10 s while recording.
	void Tick();

	// The `players` filter: whether it wants the players' form IDs, and them (ours and the stand-ins'), as the host knows them.
	[[nodiscard]] bool WantsPlayers();
	void               SetPlayers(std::span<const std::uint32_t> a_formIds);

	// An F4SE message for the trace (Mark.h): what a plugin of its own would hand from its listener.
	void OnMessage(std::uint32_t a_type, const void* a_data, std::uint32_t a_length);
}
