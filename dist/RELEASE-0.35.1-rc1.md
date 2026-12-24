## 0.35.1-rc1

0.35.0 and 0.35.1 games can join each other, but each player needs 0.35.1 to get these fixes in their own game.

This is a test build. If something breaks, please report it on GitHub.

## Privacy

- **New setting: Force Steam relay** (F1, *Settings*, *Game*). With it on, your game connects only through Steam's relay servers, so the other players' games never learn your IP address. It can be slower, it's off by default, and it counts from the next session.
- If the host and a joining player aren't Steam friends, both games now always use the relays.
- Between Steam friends with the setting off, Steam still chooses the way, and friends may be able to see each other's address. Our install guide used to say that nobody ever could. That was wrong, and it's corrected.
- Joining by address doesn't go through Steam, so the setting doesn't change it.

## Fixes

Talking
- When you talk to somebody your friend's game is running, your first press now opens the talk. It used to take a second one.

Combat
- A mine that has lain for a while now goes off in everyone's game. Before, only the game of the player who laid it had the blast.
- A hurt enemy no longer heals when it switches from fighting your friend to fighting you.

Joining
- You're now told when a friend's game can't be joined because it has ended or is full. Before, nothing happened.
- If the host's game crashes, your game now leaves its Steam lobby, so nobody can join a game that is gone. You can go on playing.

[Code signing policy](https://github.com/Jolley71717/F4Multiplayer#code-signing-policy)
