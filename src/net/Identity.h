#pragma once

// A random number that stays the same for one Steam account on this PC (kept in
// Documents\My Games\Fallout4\F4SE\F4Multiplayer_player.id; a second account's in F4Multiplayer_player2.id and so on,
// see net/IdentityFile.h), so the server recognises a player
// who reconnects and gives them their old player ID back. It only says "the same person as
// before" within one hosting session; 64 random bits, so it can't be guessed, and over Steam the
// session keeps it for the account that first used it (common/IdentityBinding.h).
namespace Identity
{
	// Documents\My Games\Fallout4\F4SE, where this mod keeps its per-player files.
	[[nodiscard]] std::optional<std::filesystem::path> DataFolder();

	// a_account: the Steam account this game plays on, 0 without Steam. The same number for it all through a run of the
	// game, even where the file can't be read or written. Main thread.
	[[nodiscard]] std::uint64_t Get(std::uint64_t a_account);
}
