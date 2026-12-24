## 0.37.0-rc1

Everyone in a session needs 0.37.x, so update together. A 0.36 game and a 0.37 game can't join each other, and a dedicated server needs 0.37.x too.

This is a test build. If something breaks, please report it on GitHub.

## New

Creatures
- **Kill moves on players.** When a creature's blow would put you down anyway, its kill move can now play on you, a Deathclaw's for example. You go down as it ends, and friends can help you up as ever. If your armor would have held, the move isn't played and the fight goes on. The host can turn this off with *Creatures' kill moves on players*. Flying creatures don't do it.
- **Grabs.** When a creature grabs and throws a player, that player's own game now plays it, and so do the friends' games. Before, you only took the hit.

Settlements
- **The host chooses who can build** at their settlements: everyone (as before), only the friends they pick, or nobody else. It's under *Who can build* on the F1 menu's *Host controls* page, and a change counts at once.
- If you keep a lot of power armor at home, your friends now see up to 64 of the suits you brought there, each with its pieces. Before, 12 were shown and the rest were missing.

Pings
- **Pings say what they mean.** Tap F8 for "Look here" ("Loot" on an item), tap twice for "Enemy here", and hold it for "Going here". You and your friends see an icon at the spot with the distance. If it's out of view, it waits at the edge of the screen and points the way. Tap your own mark to take it away.
- In third person, a ping now goes where your crosshair is. It used to go where your character was facing.
- You can put the ping on the middle or a side mouse button on the *Controls* page.

Finding each other
- A friend's marker now has a small arrow when they're above or below you, on the compass and on the Pip-Boy map.

## Fixes

- Fixed a crash the game can have when two characters are put together at the same moment. It could happen while an area loads.
- In the Mechanist's lair, doors that one player's robot opens now open for everyone, also for a friend who comes later.
- A friend's kill move now plays as they did it. Sometimes you only saw the victim fall.
- After a crash, the message that a report was saved now waits until you're in the world, and stays long enough to read.
- The F1 menu's *Controls* page now also warns you about keys that the game uses in workshop mode.

[Code signing policy](https://github.com/Jolley71717/F4Multiplayer#code-signing-policy)
