## 0.36.0-rc1

Everyone in a session needs 0.36.x, so update together. A 0.35 game and a 0.36 game can't join each other, and a dedicated server needs 0.36.x too.

This release also has the fixes that were in the 0.35.1 test version.

This is a test build. If something breaks, please report it on GitHub.

## New

Radio
- Everyone who listens to the same radio station now hears the same song and the same DJ line at the same moment. If you tune in late, you come in partway through the song. You still pick your own station. The host can turn this off with *Everyone hears the same radio*.
- You can hear the radio on a friend's Pip-Boy from where they stand, and it gets quieter as you walk away. Your own volume for it is *Friends' radios* on the F1 menu's Voice page, and you can set it to off.
- When a friend plays an audio holotape, you hear it from where they stand too. Listening never gives you the tape or moves your quests on.

Combat
- Enemies your friend's game is running now hit you for real. Your own armor and perks count, and your limbs can be hurt. Before, a hit from them only took a number off your health.

## Security and privacy

- **Joining by address is now encrypted.** That covers the dedicated server as well. Before this, somebody on the network between two players could read or change what their games sent. Steam sessions were already encrypted by Steam. Set a password as well. Without one the connection is still encrypted, but nothing tells a player that it is really the host who answers.
- When you join by address with a password, the server now has to prove that it knows the password too. If it can't, your game leaves and tells you.
- A returning player's character and items now belong to the Steam account that first used them in that session. Another account can't take them over with a copied file. Two Steam accounts on one PC each get their own.
- **New setting: Force Steam relay** (F1, *Settings*, *Game*). With it on, your game connects only through Steam's relay servers in Steam sessions, so the other players' games never learn your IP address there. Joining by address doesn't use it. It can be slower, it's off by default, and it counts from the next session.
- If the host and a joining player aren't Steam friends, both games now always use the relays.
- Between Steam friends with the setting off, Steam still chooses the way, and friends may be able to see each other's address. Our install guide used to say that nobody ever could. That was wrong, and it's corrected.

## Fixes

Talking
- A conversation that holds you with nothing to choose and nothing being said is now ended after a while, so you can move again.
- When you talk to somebody your friend's game is running, your first press now opens the talk. It used to take a second one.
- You can now change *Spoken lines* with voice chat turned off.

Combat
- A mine that has lain for a while now goes off in everyone's game. Before, only the game of the player who laid it had the blast.
- A hurt enemy no longer heals when it switches from fighting your friend to fighting you.

Settlements
- If you build a piece from a DLC or mod the host doesn't have, you're told right away which file is missing. It used to take 15 seconds and say nothing useful.

Joining
- You're now told when a friend's game can't be joined because it has ended or is full. Before, nothing happened.
- If the host's game crashes, your game now leaves its Steam lobby, so nobody can join a game that is gone. You can go on playing.

[Code signing policy](https://github.com/Jolley71717/F4Multiplayer#code-signing-policy)
