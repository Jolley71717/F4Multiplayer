Players on 0.29.x can play together; the fixes work for each player who has updated.

Fixes
- Your stash stays in its box. A friend who loaded a save away from the host's settlement and then walked back could find everything they kept in a box there moved into their pockets. It looked random, and sleeping was often the trigger because sleeping saves the game.
- Enemies hurt you the right amount. Each hit now counts once, from the game that runs that enemy. Before, a hit could count twice or get lost when one player's game stalled for a moment.
- Random encounters look the same for everyone in 3 and 4 player sessions. Before, players could each see their own copy with different NPCs, including after a save was loaded in the middle of one or while a conversation was going.
- An NPC in power armor carries the same gun in every player's game.
- Fixed a crash while loading a save in a session after a fast travel with a friend nearby. 0.29.2 fixed what caused it and this adds a second guard so a load can't run into it at all.
- Fixed a rare crash while saving with a friend in the session.
- Some other mods hook the calls this mod makes to Windows and Steam, and a few of them break those calls. That could crash the game when hosting or joining. The mod now notices, repairs the call, puts a one-time message on screen and writes the culprit's name in its log, so you know which mod to look at.
