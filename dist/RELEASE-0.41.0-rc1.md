## 0.41.0-rc1

This is a test build. If something breaks, please report it on GitHub.

Everyone in a session needs 0.41.x, so update together. A 0.40 game and a 0.41 game can't join each other, and a dedicated server needs 0.41.x too.

## Fixes

- **The Institute's synths no longer attack a friend whose player has joined the Institute.** The game that ran a synth spared its own player and attacked the friend, who saw a friendly synth shooting at them. It could happen inside the Institute and wherever its synths teleport in. Friends now count as members of the same factions as their player, and stop when their player leaves one.
- **Vault 81's door opens for everyone.** When one player talked at the intercom, the friend's game opened a second copy of the talk and kept its own door shut. If your friend's save already has the door shut after that talk, it opens by itself a few seconds after they come near.
- **Ada and other robots no longer blink or disappear for friends after losing a part in a fight.** Changing several parts at a robot workbench now reaches friends as one change.
- **A possible crash when a friend changes clothes, armor or weapons.** The game could still be drawing a piece that had just been taken off.

[Code signing policy](https://github.com/Jolley71717/F4Multiplayer#code-signing-policy)
