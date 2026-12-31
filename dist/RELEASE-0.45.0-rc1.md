## 0.45.0-rc1

This is a test build. If something breaks, please report it on GitHub.

Everyone in a session needs 0.45.x, so update together. A 0.44 game and a 0.45 game can't join each other, and a dedicated server needs 0.45.x too.

## New

- **Shared storage is on by default.** Settlement containers hold one pile that everyone can use. What is left of a friend's share goes back to them when they leave. If your settings come from an older version, it is turned on once, the next time you host, and a message tells you. You can turn it off in the F1 menu while you play, and then it stays off.

## Fixes

- **The Castle's radio and artillery work for a friend too.** In "Old Guns", a friend could be left with "Power up the radio transmitter" after the host had powered it, with no radio and no way on.
- **A friend's clothes and armor keep their mods in your game.** Some lost them after a save was loaded. When two pieces want the same place on the body, you now see the one your friend sees.
- **Adding or removing mods between sessions no longer changes what is in a shared chest.** Items from a mod could show up extra or go missing once a friend's things were in the pile.
- **Containers you had already shared before 0.44 no longer double** when shared storage is turned on.
- **The log now says why the game won't save.** One host reported that saving stopped working. This doesn't fix that yet, but if it happens to you, your F4Multiplayer.log will help us find the cause.

[Code signing policy](https://github.com/Jolley71717/F4Multiplayer#code-signing-policy)
