## 0.42.0-rc1

This is a test build. If something breaks, please report it on GitHub.

Everyone in a session needs 0.42.x, so update together. A 0.41 game and a 0.42 game can't join each other, and a dedicated server needs 0.42.x too.

## New

- **Friends see the armor on your armor racks.** Only the player who built the rack can put armor on it or take it off. To friends a rack looks bare until its owner has been to that settlement in the session, and power armor on a rack doesn't show yet.

## Fixes

- **In Survival, a friend's sleep counts for as long as they slept.** Friends who joined had to sleep three or four times as long, and the first sleeps could leave them more tired.
- **The Battle of Bunker Hill can be finished when you share out the four synths.** Each game only counted the ones its own player dealt with, so the quest could get stuck. They count for everyone now.
- **A settlement's clinic heals every player.** When a friend talked to a recruited settler at the clinic, the talk closed before the first choice. Other recruited settlers whose talk closed the same way are fixed too.
- **Friends join the Institute with the player who accepts Father's offer.** The Institute's later quests didn't start for the others. A save already past that point is repaired when you load it.
- **Vault 118's door opens for everyone** once one player has talked their way in.
- **Gates that a quest opens now open for friends too** in the Vim! Pop Factory, General Atomics Factory and HalluciGen.
- **A door you unlock stays unlocked** when a friend tries it before you are back near it.
- **A settler given a new shop sells the right goods at once** for friends.

[Code signing policy](https://github.com/Jolley71717/F4Multiplayer#code-signing-policy)
