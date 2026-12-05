A test build of 0.29.2, a patch release that joins 0.29.x games. Install a crash logger (Buffout 4 or Addictol) before testing, or a crash leaves nothing to read. Report with the plugin log (F4Multiplayer.log in Documents\My Games\Fallout4\F4SE, or F4Multiplayer.1.log if you restarted the game since) and the crash log; the first lines of the plugin log name the build.

## 0.29.2

Players on 0.29.x can play together, but the save crash fix only helps the players who have updated.

Fixes
- Fixed a crash after a save in a session, most often the autosave of a fast travel from the Pip-Boy map, or when loading a save made after one. The mod kept the friend's NPCs and items around through the save, and when the game unloaded the area you left during the loading screen, it could leave behind a link to an NPC or item that no longer existed. The mod now cleans that up after the save.
- Crash reports now say more about what was in the game's memory at the crash, and whether that memory was already damaged, so crashes we can't reproduce are easier to track down.
