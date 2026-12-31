# For authors of quest mods

F4Multiplayer can share your mod's story between players. You don't need to do anything for it, and your mod needs no
dependency on ours. It is on by default and works for every mod (`bShareModQuests`, the host's switch, in beta). A host can
leave your mod out with `sQuestModsLeftOut`.

## What it does by itself

It reads your quests' records and compiled scripts in the host's game. From those it works out which quests are a story,
which stages move the player or take their controls, and which turn a faction on them. When a mission moves one player, the
others are warned and brought along.

A friend who joins late gets the stages your quest already did, in order. Their game runs each stage's script, but leaves out
what would move them, fade or tint their screen or take their controls, for as long as that script runs. The next stage waits
for the script to end, a minute at most.

A quest counts as a story when it has an objective, has a journal entry or a conversation the player answers in, and runs
once. A repeatable job with an objective is shared too, run by run, with the places and people it picked. Trackers, radios and
random encounters are left out. Tick "Run Once" on a quest that is meant to run once.

Every player needs the same version of your mod. A quest that differs in a player's files, and one whose
stages start or set it, isn't shared with that player, either way, and they are told so by name. The rest of the mod stays shared.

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
`hostile`, `not-hostile` and `any-order`. Say `only-doer` for a stage whose script should do its work in one game alone, such as
a payment taken by a function the stage starts on a timer. The other words of the format are read, logged as not supported yet, and ignored.
All of them are in [COOP-RULES.md](COOP-RULES.md).

A line with a mistake is left out and the rest still counts. Look for `StoryShare:` in the host's `F4Multiplayer.log`: it
names each such line, each quest that is shared, and each stage it couldn't read.

## What makes a quest easy to share

- Keep a choice in a stage. A choice kept only in a script variable or a global stays in the game of the player who made it.
- Move the player from a stage's, a scene's or a line's own script. A timer that a stage starts runs in every game, so each
  player's own timer moves them. But a timer that only one player's game starts leaves the others behind, and a friend who
  joins late isn't kept out of what a timer does.
- Take caps in a stage's own script. Then only the player who did the stage pays. The caps a scene or a timer takes are taken
  from everyone. Any other item is taken from each player who has it.
- A loop that waits for something to load (`Is3DLoaded`) is told that it has, once it has asked a few times, in the game of a
  friend who joined late and was never taken there. A loop on anything else that only happens where the others are doesn't end
  for them, so give it a way out.
- Call functions directly. A function called by a name worked out at run time, or a custom event, can't be followed ahead.
- In a rules file, name a scene by its id (`scene:0x00539F`). The game often reads a quest's scenes only when the quest
  starts, and until then a scene can't be found by its editor id.
- Name stages with plain numbers in scripts. A stage number worked out at run time can't be read ahead.
