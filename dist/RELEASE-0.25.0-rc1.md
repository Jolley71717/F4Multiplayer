A test build of 0.25.0. Everyone in a session needs it: it can't play with 0.24.x. Install it over 0.24.0.

New:

- **Per-player loot, a host option.** With it on, every player loots on their own: chests, corpses, loose items and plants are each player's own, so both of you find a full roll of loot. Containers you build stay shared, and so do your home and settlement storage when the host's shared storage is on. The host turns it on in F1 › Session options, and it applies from the next session they host. Tip for Survival: this is the fix for meat and other food being split between you. Each player gets the full carcass.
- **One file for bug reports.** The mod now writes a single scrubbed report file (no names or ids) that you can attach to a GitHub issue, instead of hunting for several logs.
- **A plain message when the install is wrong.** If the mod's files are cut off or the game is a version the mod doesn't support, the mod now turns itself off with a box saying what to fix, instead of crashing. A missing or wrong Address Library is still reported by F4SE itself ("address library needs to be updated").
- **VATS leaves a friend's companions out** too, as it already did for the friend, unless they're hostile. It has its own setting, on by default.
- **Rogue Robot jobs (Automatron) are shared.** The friend follows the host's job instead of running a second copy of it.

Fixed:

- **A friend's game could freeze for good on a loading screen,** most often going through a load door right behind the host. Two of the game's threads could write the mod's record of who is ready to be animated at the same time and corrupt it.
- **Load doors: you can go through together.** Before, when one player opened a load door, the other's copy of the door played its opening animation and the game refused their E for a few seconds. Now any number of players go through at once. A locked door is still locked for both.
- **Friendly fire off now covers explosions.** A friend's grenade or Molotov and the fire it leaves no longer hurt you or your companions when friendly fire is off. Your own still hurt you.
- **Shadow of Steel: the second player's vertibird takes off.** The friend's boarding step no longer waits on the wrong player.
- **A built container that comes stocked** no longer gives the friend a second set of its items.
- **The Pip-Boy map:** your own arrow stays on top of friends' marks, and friends' marks are now the map's normal marker size.
- **The friend bot** (a test tool) lets go before a save, a load or the Pip-Boy key, so the person playing can take over.

Known: a friend riding a vertibird with you still shows standing beside the door gun instead of seated. That's being looked into for after 1.0.

Notes for testers:

- Install a crash logger (Buffout 4 or Addictol) before testing, or a crash leaves nothing to read.
- Report with the plugin log (`Documents\My Games\Fallout4\F4SE\F4Multiplayer.log`, or `F4Multiplayer.1.log` if you restarted the game since) and the crash log; the first lines of the plugin log name the build. The plugin log names players as `player N` and leaves Steam ids and addresses out; crash logs and screenshots can still hold names.
