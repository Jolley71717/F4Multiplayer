## 0.44.0-rc1

This is a test build. If something breaks, please report it on GitHub.

Everyone in a session needs 0.44.x, so update together. A 0.43 game and a 0.44 game can't join each other, and a dedicated server needs 0.44.x too.

## New

- **Shared storage is now one pile for everyone.** With it on, a friend's own things in a settlement container go in with yours the first time they open it, and anybody can use them. The game remembers how much each friend put in. What is left of it goes back to them when they leave, when you stop hosting, or when you turn shared storage off.
- **The host can turn shared storage on and off while you play.** It is in the F1 menu and counts at once. It is still off by default.
- **NPCs who sit down in one player's game now sit in the others too.** They used to stand on the seat.
- **More quests is on by default.** That shares the misc quests and Far Harbor's and Nuka-World's own stories. If you host with it off, you are asked once whether to turn it on.
- **Developer HUD.** Live numbers at the top right of the screen, such as your ping, frame rate and position. It is off until you turn it on with F11 or on the menu's About page. Thanks to the contributor who made it.

## Fixes

- **A friend can use the settlement's materials at a power armor station.** This needs shared storage on, as at the other benches.
- **Settlement jobs for food, water and power show the same progress for every player.** Thanks to the contributor who sent this one in. The water job was played in a real game, the other two were not.
- **A friend's marker on the compass follows the camera in third person.**
- **Taking from a container at home could cost a friend one of their own items there.** It could happen while shared storage was off, when you both kept the same kind of item there.
- **Two players taking the last item in a shared container could end up with two of it, or with one missing.**

[Code signing policy](https://github.com/Jolley71717/F4Multiplayer#code-signing-policy)
