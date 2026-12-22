# For authors of quest mods

F4Multiplayer can share your mod's story between players. You don't need to do anything for it, and your mod needs no
dependency on ours. The host turns it on with `bShareModQuests` (off by default, experimental, not in a release yet).

## What it does by itself

It reads your quests' records and compiled scripts in the host's game. From those it works out which quests are a story,
which stages move the player or take their controls, and which turn a faction on them. When a mission moves one player, the
others are warned and brought along.

A quest counts as a story when it has an objective, has a journal entry or a conversation the player answers in, and runs
once. A repeatable job with an objective is shared too, run by run, with the places and people it picked. Trackers, radios and
random encounters are left out. Tick "Run Once" on a quest that is meant to run once.

Every player needs the same version of your mod. A player whose version differs plays its quests alone and is told so.

## What it can't know

Write a small text file for these, and only for these:

- a stage that looks like it moves the player and doesn't, or the other way round
- a choice that each player should make for themselves
- a quest that should be shared and isn't, or shouldn't be and is

Save it as `Data\CoopRules\YourMod.esp.txt`, with your plugin's full file name before `.txt`, and pack it with your mod:

```
coop-rules 1
game fallout4
plugin YourMod.esp

YM_Main01   120   no-move       # only bars a door
YM_Main02   70    own-choice    # each player picks a side
YM_Radio    *     dont-share
```

Your file replaces the one we ship for your mod, if there is one. Our log names each of our rules yours leaves out.

F4Multiplayer acts on these words today: `share`, `dont-share`, `own-choice`, `everyone-moves`, `only-doer`, `no-move`,
`hostile`, `not-hostile` and `any-order`. The other words of the format are read, logged as not supported yet, and ignored.
All of them are in [COOP-RULES.md](COOP-RULES.md).

A line with a mistake is left out and the rest still counts. Look for `StoryShare:` in the host's `F4Multiplayer.log`: it
names each such line, each quest that is shared, and each stage it couldn't read.

## What makes a quest easy to share

- Keep a choice in a stage. A choice kept only in a script variable or a global stays in the game of the player who made it.
- Move the player from a stage's, a scene's or a line's own script. A move from a timer can't be traced back, so the others
  stay behind.
- In a rules file, name a scene by its id (`scene:0x00539F`). The game often reads a quest's scenes only when the quest
  starts, and until then a scene can't be found by its editor id.
- Name stages with plain numbers in scripts. A stage number worked out at run time can't be read ahead.
