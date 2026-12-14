Players on 0.29.x can play together, but the save crash fix only helps the players who have updated.

Fixes
- Fixed a crash after a save in a session, most often the autosave of a fast travel from the Pip-Boy map, or when loading a save made after one. The mod kept the friend's NPCs and items around through the save, and when the game unloaded the area you left during the loading screen, it could leave behind a link to an NPC or item that no longer existed. The mod now cleans that up after the save.
- Crash reports now say more about what was in the game's memory at the crash, and whether that memory was already damaged, so crashes we can't reproduce are easier to track down.
