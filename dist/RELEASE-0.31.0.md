## 0.31.0

Players need 0.31.x to play together, and a dedicated server needs 0.31.x too. A 0.30 game and a 0.31 game can't join each other, so everyone in a session updates together.

## Fixes

- A character built with a big mod list now looks the same in your friend's game. Each part of a character's look had a limit that such lists passed, and whatever came after it never reached your friend. The limits are much higher now. A face sends up to 512 makeup layers (96 before) and 64 head parts (24 before). A body sends up to 512 slider values (128 before) and 256 overlays such as tattoos (64 before).
- A big settlement now shows in full in your friend's game. A workbench now tells friends about up to 512 settlers (64 before) and 256 supply lines (64 before), and a player can own up to 256 settlements (128 before).
- Items you drop no longer vanish from everyone's game when you drop a lot of them. A player can now have 1024 dropped items lying around at once (256 before). Past the old limit, your oldest drops disappeared.
- When something still passes one of these limits, the mod's log now says what was left out. Attaching that log to a bug report helps us find it.
