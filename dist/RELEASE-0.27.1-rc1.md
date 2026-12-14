A test build of 0.27.1, the patch for crashes when saving.

Install a crash logger (Buffout 4 or Addictol) before testing, or a crash leaves nothing to read. Report with the plugin log (F4Multiplayer.log in Documents\My Games\Fallout4\F4SE, or F4Multiplayer.1.log if you restarted the game since) and the crash log; the first lines of the plugin log name the build.

F4Multiplayer 0.27.1

A patch for crashes when saving. It plays with 0.27.0: a mix of 0.27.0 and 0.27.1 in one session is fine.

**Fixes**
- Fixed a likely cause of the host's game crashing on quicksaves and autosaves during a session. An object the mod keeps through a save is now held until the game has finished with it, and the save steps over a broken entry instead of crashing on it.
- If you still crash when saving, please send your logs through the GitHub bug form: F4Multiplayer.log from Documents\My Games\Fallout4\F4SE, and any crash log, from both games if you can. The log now says more about each save.
