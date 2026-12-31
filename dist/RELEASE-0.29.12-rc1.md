A test build of 0.29.12, a patch release that joins 0.29.x games. Install a crash logger (Buffout 4 or Addictol) before testing, or a crash leaves nothing to read. Report with the plugin log (F4Multiplayer.log in Documents\My Games\Fallout4\F4SE, or F4Multiplayer.1.log if you restarted the game since) and the crash log; the first lines of the plugin log name the build. The plugin log names players as `player N` and leaves Steam ids and addresses out; crash logs and screenshots can still hold names.

## 0.29.12

Players on 0.29.x can play together.

## Fixes

- What a friend keeps in the host's container stays in it when the host moves the container into the next cell, instead of landing in the friend's pockets.
- After a load, a friend's stash is no longer thrown away with a leftover copy of the host's crate.
- When the host scraps a container, a friend gets back only what is theirs. Items the host's container held as well are no longer lost, and no longer doubled into the friend's pockets.
- A gift put into a container shows in an open container menu at once, without switching category.
- Nothing can be moved into or out of a container after the host scraps it, even in the moment before the menu closes.
- A wire a friend strings now has its proper shape in both games.
- The copies of the host's settlement pieces in a friend's game no longer run the pieces' scripts a second time, and a piece the host builds for a friend runs its scripts once. Weapon racks and traps a friend builds keep working.
