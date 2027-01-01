## 0.48.0-rc1

This is a test build. If something breaks, please report it on GitHub.

Everyone in a session needs 0.48.x, so update together. A 0.47 game and a 0.48 game can't join each other, and a dedicated server needs 0.48.x too.

## New

- **Weapons and armor in shared storage.** If the host has shared storage on, guns and armor in those containers are now there for everybody too, with their mods, their name and their condition. The host can turn that part off with "Weapons and armor too" in Session options.
- **You decide who may use a container.** Open one of your shared containers, close it, and the F1 menu offers "Who can use". Choose everyone, only some friends, or only you. A friend who isn't allowed is told so.
- **A friend's settlement shows its real numbers.** Food, water, power, beds, defense and happiness are now the friend's own, for everybody in the session. You also see what their settlers work on. What the friend had scrapped there no longer stands inside their buildings.
- **Nuka-World's jobs to steal or defend a supply cache are played together.** It's one cache and one fight, and each of you gets paid. The enemies you make on such a job are only the enemies of whoever took it.
- **Pressure plates go off for everyone.** When one of you steps on a plate, it and the trap it's wired to go off in every game. If somebody disarms it, it's gone for all of you, and only they get the parts and the XP. Thanks to the contributor who made it.

## Fixes

- **Big waves of enemies from other mods should no longer be partly invisible to a friend.** Up to 96 enemies at once are now shared from one game, the nearest first. It was 32 before.
- **Your shots still count as yours after you load a save in a session.** The game stopped telling the mod who fired, so it had to guess.
- **You see the notices while you're down,** also the one that says a friend can help you up. Thanks to the contributor who made it.
- **The camera no longer looks up from under the ground** when you're down on a slope. Thanks to the contributor who made it.
- **Somebody waiting to join shows up in the host's menu while it's open.** Thanks to the contributor who made it.
- **Wires a friend strings in your settlement are as thin as your own.** Thanks to the contributor who made it.
- **A talk with a settlement's doctor plays to its end** for a friend.
- **Two friends can no longer talk to the same recruited settler at once.**
- **Vault 88's quests go by what the host built,** also in a friend's game.
- **A quest creature killed while your connection was down stays dead** for a friend who joins later.
- **If the game drops you out of the world, you're taken back to your last good spot.** This happened once in our tests, on a long walk.

[Code signing policy](https://github.com/Jolley71717/F4Multiplayer#code-signing-policy)
