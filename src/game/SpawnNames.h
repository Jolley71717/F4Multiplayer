#pragma once

#include "Protocol.h"

#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>

// The dev channel's `copyof <spawnId>` and `spawnof <ref>`: an NPC a game made at runtime has a different reference in
// every game, and the session names it by its spawn id (Spawns.h). These two turn one into the other in the game asked,
// so a rig plan finds the friend's copy of the host's spawn without reading the "Spawns: sharing" log line (which
// Spawns.cpp stops writing after its first lines of a session). Kept free of the game so it can be tested; DevCommands.cpp
// asks Spawns and NpcSync and hands the facts here.
namespace SpawnNames
{
	// A reference or spawn id as the dev channel takes one: hex, with or without 0x, nothing after it.
	[[nodiscard]] inline std::optional<std::uint32_t> ParseId(std::string_view a_text)
	{
		while (!a_text.empty() && a_text.front() == ' ') {
			a_text.remove_prefix(1);
		}
		while (!a_text.empty() && a_text.back() == ' ') {
			a_text.remove_suffix(1);
		}
		if (a_text.starts_with("0x") || a_text.starts_with("0X")) {
			a_text.remove_prefix(2);
		}
		if (a_text.empty() || a_text.size() > 8) {
			return std::nullopt;
		}
		std::uint32_t value = 0;
		for (const char c : a_text) {
			const int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
			if (digit < 0) {
				return std::nullopt;
			}
			value = value << 4 | static_cast<std::uint32_t>(digit);
		}
		return value;
	}

	// What our game knows of one spawn: our reference under it (0: none here), whether that one is our own (our game made
	// it and runs it for good) or our copy of a friend's, and the player who runs it now (NpcSync's owner, 0: nobody yet).
	struct Known
	{
		std::uint32_t spawn{ 0 };
		std::uint32_t ref{ 0 };
		bool          own{ false };
		std::uint32_t owner{ 0 };
	};

	// The reply both commands give for a spawn our game has: `ref=<ours> spawn=<id> kind=own|copy owner=<player>`.
	[[nodiscard]] inline std::string Describe(const Known& a_known)
	{
		return std::format("ref={:08X} spawn={:08X} kind={} owner={}", a_known.ref, a_known.spawn, a_known.own ? "own" : "copy", a_known.owner);
	}

	// copyof <spawnId>: our reference under that spawn id. a_known.ref 0: none here (yet).
	[[nodiscard]] inline std::string CopyOfReply(std::string_view a_args, auto a_lookUp)
	{
		const auto id = ParseId(a_args);
		if (!id) {
			return "error: usage: copyof <spawnIdHex>";
		}
		if (!Protocol::IsSpawnRef(*id)) {
			return std::format("error: {:08X} is no spawn id (one is FF......; a placed NPC has the same id in every game)", *id);
		}
		const Known known = a_lookUp(*id);
		if (known.ref == 0) {
			return std::format("error: no NPC here under spawn {:08X}", *id);
		}
		return Describe(known);
	}

	// spawnof <ref>: the spawn id our reference goes by. a_known.spawn 0: none (not shared, or no runtime NPC).
	[[nodiscard]] inline std::string SpawnOfReply(std::string_view a_args, auto a_lookUp)
	{
		const auto ref = ParseId(a_args);
		if (!ref || *ref == 0) {
			return "error: usage: spawnof <refHex>";
		}
		if (Protocol::IsShareableRef(*ref)) {
			return std::format("error: {:08X} is from a plugin file: the session names it so in every game", *ref);
		}
		const Known known = a_lookUp(*ref);
		if (known.spawn == 0) {
			return std::format("error: {:08X} goes by no spawn id here (not shared, or not yet)", *ref);
		}
		return Describe(known);
	}
}
