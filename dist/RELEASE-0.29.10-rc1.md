A test build of 0.29.10, a patch release that joins 0.29.x games. Install a crash logger (Buffout 4 or Addictol) before testing, or a crash leaves nothing to read. Report with the plugin log (F4Multiplayer.log in Documents\My Games\Fallout4\F4SE, or F4Multiplayer.1.log if you restarted the game since) and the crash log; the first lines of the plugin log name the build. The plugin log names players as `player N` and leaves Steam ids and addresses out; crash logs and screenshots can still hold names.

## 0.29.10

Players on 0.29.x can play together. Hosts should update first.

## Security

- A friend running a modified copy of the mod can no longer hand out huge amounts of XP, complete quests or pick terminal options for everyone else, or push a dedicated server's clock far ahead.
- A friend running a modified copy can no longer flood a settlement with copies of their building, or scrap and move a settlement's own pieces from the other side of the map.
- A friend running a modified copy can no longer duplicate items by taking them from a container someone else built.
- A friend running a modified copy can no longer set off explosions, open locks or remove weapons and armor in your game from wherever they are.
- Another player can no longer take your companion away from you.

## Fixes

- A friend's character no longer stutters and lurches at ledges and edges. It moves along smoothly the way your friend does.
- A friend's character no longer slides around with its arms out after a jump or while running on flat ground. It runs again right away and plays a real jump when your friend jumps.
- Sending a settler with the settlement menu no longer moves an NPC that belongs to another player's game.

## Changes

- Friends now share XP only from kills that everyone's game counts as shared.
- A friend's own building at one settlement is shared up to 4000 pieces. Anything past that stays in their game only. Dedicated server hosts can raise it with --max-share.
