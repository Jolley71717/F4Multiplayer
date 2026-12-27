## 0.40.3-rc2

This is a test build. If something breaks, please report it on GitHub.

You can update one by one: 0.40.x games can play together. Everyone needs the update to get all the fixes, and the settlement and save fixes work once the host has it.

## Fixes

- **Settlements: a piece you built that still stands is no longer taken away from your friends.** The host's game could wrongly decide that a piece was gone and remove it at the friends'. We saw it with two armor racks from Contraptions. A player also reported beds, stairs and walls that vanished after about ten seconds. We could not make that happen here, so please report it if you still see it. The log now names the reason when a piece is taken away.
- **Saves: loading your newest save while the shared world has moved on now asks whether to go back too.** Before, only older saves asked. If you load a save while you are hosting, a message tells you once how to take the shared world back.
- **The Secret of Cabot House: Edward Deegan stays at Parsons once the quest has moved him there.** A friend's game could pull him back to Cabot House, and then nobody was at Parsons. If your save already has him in the wrong place, he goes back when you are somewhere else.
- **Quests: a message window that only tells you what a friend just did no longer opens for everyone.** For example, replacing a power cable on the U.S.S. Constitution stopped the game for all players. A window with a choice still opens.
- **A crash when a mod changes the player's race for a while.** Flying in workshop mode with Workshop Plus did this in a session.
- **Sim Settlements 2: a plot that a friend builds gets its foundation and power pole.** At the host's settlement, a friend's plot had its building but neither of the two. A plot that a friend built before this update stays as it is: scrap it and build it again.

## Changed

- The library that the mod uses to work with the game was updated.

[Code signing policy](https://github.com/Jolley71717/F4Multiplayer#code-signing-policy)
