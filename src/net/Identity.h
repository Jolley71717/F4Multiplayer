#pragma once

// A random number that stays the same on this PC (kept in
// Documents\My Games\Fallout4\F4SE\F4Multiplayer_player.id), so the server recognises a player
// who reconnects and gives them their old player ID back. It only says "the same person as
// before" within one hosting session; 64 random bits, so it can't be guessed, and over Steam the
// session keeps it for the account that first used it (common/IdentityBinding.h).
namespace Identity
{
	// Documents\My Games\Fallout4\F4SE, where this mod keeps its per-player files.
	[[nodiscard]] std::optional<std::filesystem::path> DataFolder();

	[[nodiscard]] std::uint64_t Get();
}
