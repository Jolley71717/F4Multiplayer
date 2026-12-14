#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

// What the trace asks of whoever loads it (docs/ENGINE-TRACE.md, "Extracting it as its own mod"): memory for its stubs,
// and a place for its lines and its rows. The multiplayer plugin's adapter (src/game/EngineTrace.cpp) is one host; a
// plugin of the trace's own would be another, with its own log. Called on the main thread only.
namespace Trace
{
	class Host
	{
	public:
		virtual ~Host() = default;

		// a_size bytes of executable memory within a rel32 jump (2 GB) of the game's code, for the probes' stubs; 0 when
		// there is none. Asked once.
		virtual std::uintptr_t StubMemory(std::size_t a_size) = 0;

		virtual void Info(std::string_view a_line) = 0;
		virtual void Warn(std::string_view a_line) = 0;
		virtual void Flush() = 0;

		// The ring's rows as a file named a_name beside the log, a line each; false when it can't be written.
		virtual bool WriteRows(std::string_view a_name, std::span<const std::string> a_lines) = 0;
	};
}
