A test build of 0.28.0. Everyone in a session needs 0.28.x: 0.27 games can't join 0.28 ones.

**Fixes**
- Call to Arms: Scribe Haylen, and any other protected or essential NPC, no longer dies when a friend's shots knock her down. The Brotherhood no longer turns hostile and fails the quest for everyone. If your session is already stuck, delete that character's .session file in Documents\My Games\Fallout4\F4SE and load a save from before she died.
- Two players taking the last item from a container at the same moment no longer both keep it.
- Picking up two dropped items in the same moment no longer loses one of them.
- Fixed one possible cause of a crash when saving: an object kept through a save is now held until the game is done with it. If you still crash on a save, please send your logs through the GitHub bug form.

**Quests**
- Now shared: Fly Fishing, Virgil's lab, Join the Cult, and Diamond City Blues' follow-ups when Henry Cooke, Nelson Latimer or Paul Pembroke dies (the quest starts in your friend's game too, with the same victim).
- Far Harbor: the two settlement attacks are shared as the host's attack.
- Skylanes Flight 1981 is shared when the host shares quests on the "safe" setting: both players get the same job, the same pay and the same raiders at the plane.
- Nuka-World: Kill or Collar Rival Boss and Kill or Collar Troublemaker are shared for players on the raider path. Either player can finish the job, and the reward comes once in each game. The cache jobs and raids are still each player's own.

**Other**
- The game's speed and vsync are logged every few minutes, to track down a report of the game running fast after a while. Nothing about them is changed.
- The install guide says how to host and join by address without Steam.

**For testers**
- Install a crash logger (Buffout 4 or Addictol) before testing, or a crash leaves nothing to read.
- Report with the plugin log (`Documents\My Games\Fallout4\F4SE\F4Multiplayer.log`, or `F4Multiplayer.1.log` if you restarted the game since) and the crash log; the first lines of the plugin log name the build.
