## 0.47.0-rc1

This is a test build. If something breaks, please report it on GitHub.

Everyone in a session needs 0.47.x, so update together. A 0.46 game and a 0.47 game can't join each other, and a dedicated server needs 0.47.x too.

## New

- **Everybody sees the settlement a friend built in their own game.** When a friend owns a settlement that the host doesn't, the others now see all of it as soon as that friend joins. It stays standing for the rest of the session, also after the friend leaves, and nothing of it ends up in the others' saves. Only the friend can build and scrap there for now.
- **Everybody sees the settlers a friend recruited there too,** while that friend is in the session. Only the friend can trade with them, and nobody else can give them jobs yet.
- **Friends see the brahmin and other animals at the host's settlements.** Before, they only showed up during a fight.
- **A power armor that stands in the world can be yours and your friend's at the same time.** If each of you had made the same suit your own, one of you used to lose its place and its pieces to the other. Now each keeps their own, and you see your friend's where they left it.

## Fixes

- **Your own settlement no longer fills up with settlers while you play in a friend's world.** With a recruitment beacon on, a new one could arrive every day, far past the limit. Settlers you already got that way stay.
- **Your own robots and turrets no longer stand beside the host's** at a settlement you both own. They are put away for the session and come back after it.
- **A settler of yours that had dropped its weapon keeps it** when it is put away for a session.
- **Something you store in the very moment a friend scraps the container is no longer lost.** It goes to the workbench with the rest.
- **What an NPC takes from shared storage no longer comes off a friend's share.**
- **A rare freeze while the game blended two animations should be gone.**

[Code signing policy](https://github.com/Jolley71717/F4Multiplayer#code-signing-policy)
