A test build of 0.29.3, a patch release that joins 0.29.x games. Install a crash logger (Buffout 4 or Addictol) before testing, or a crash leaves nothing to read. Report with the plugin log (F4Multiplayer.log in Documents\My Games\Fallout4\F4SE, or F4Multiplayer.1.log if you restarted the game since) and the crash log; the first lines of the plugin log name the build.

## 0.29.3

Players on 0.29.x can play together; the fixes work for each player who has updated.

Fixes
- If the game crashed while you were starting to host, every launch after that would try to host again, and invites or Join Game from friends were refused. Now hosting is only remembered once it has really started, a launch after such a crash doesn't host on its own, and the message when a join is refused tells you how to stop hosting.
- Items one player drops now keep showing up for the others in long playthroughs. Before, once a player had 256 dropped items nobody picked up, nobody else saw their new drops. Now the oldest uncollected drop disappears to make room.
- Two players who trigger the same random encounter while one of them is on a loading screen no longer each keep their own copy of it.
