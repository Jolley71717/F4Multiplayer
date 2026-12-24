## 0.35.0-rc2

Everyone in a session needs 0.35.x, so update together. A 0.34 game and a 0.35 game can't join each other, and a dedicated server needs 0.35.x too.

This is a test build. If something breaks, please report it on GitHub.

## New

Quests from other mods (beta)
- Quest mods can now be played together. When one of you moves a mod's quest on, everyone moves with it, and a mission that takes one of you somewhere takes everyone along after a warning.
- It works by itself for any quest mod, with no list of supported ones. Everyone needs the same version of the mod. If a quest's files differ, the mod says on screen which quests aren't shared with you.
- We tested it in the game with America Rising 2, on a handful of its missions and not the whole story. Vault-Tec Workshop's quests are shared the same way, but we haven't played those together yet.
- Keep a separate save for a quest mod you play together. You can turn this off in the F1 menu with *Quest mods' stories*, or leave out single mods with `sQuestModsLeftOut` in the ini.
- Mod authors can add a small text file for what can't be read from their scripts. The page for authors is [docs/QUEST-MOD-AUTHORS.md](https://github.com/Jolley71717/F4Multiplayer/blob/main/docs/QUEST-MOD-AUTHORS.md).

## Fixes

Crashes
- Fixed a rare crash in the game itself while an area loads.

Quests
- A fight you've already won stays won when a friend joins later or restarts their game. The enemies came back for them before.
- Killing someone a friend still needs for a quest, like Swan or the Gunners' leaders in Quincy, no longer stops that quest from starting for them.
- When a friend's job can't start in your game yet, the message now says it will be tried again.

Settlements
- Moving or scrapping a piece while the connection drops is no longer lost. It's sent again once you're back.
- A friend can scrap or store pieces like Sanctuary's dog house, and they're gone for everyone.
- When a friend joins during an attack on the host's settlement, their own settlers no longer show up there as a second garrison.
- A new piece is no longer mistaken for one you just scrapped.

Combat
- Bleeding and other effects from a friend's weapon no longer land twice, and they no longer hurt you when friendly fire is off.
- A new enemy is no longer mistaken for one that was just removed.
- A player who was helped up stays put until they stand, instead of sliding along the ground.

Items
- An item you drop next to another of the same kind is now always shared.

[Code signing policy](https://github.com/Jolley71717/F4Multiplayer#code-signing-policy)
