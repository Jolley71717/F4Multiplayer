# The test plugin

`F4MPTest.esp` is a small quest plugin of ours, for tests of `bShareModQuests` (docs/MOD-QUEST-SHARING.md) that need no
one's mod. It is built from this folder and never ships: `tools/package.ps1` refuses a package with any game plugin, archive
or script in it. It holds nothing of the game. It names a few records of `Fallout4.esm` by id.

```
tools\rig\testmod\build.ps1      # into build\testmod: F4MPTest.esp and "F4MPTest - Main.ba2"
```

That needs the Creation Kit's Papyrus compiler and the game's script sources. On a rig PC without them, put the two built
files in `$STAGE/testmod`. A plan with the header line `testmod` has `runplan.sh` install them on both machines and take them
off again, load order included (`testmod.sh`).

`F4MPTestStory` is filed under no quest type and runs once:

| Stage | What it does |
|---|---|
| 10 | the objective and a journal entry |
| 20, 22, 24 | moves the player to the Dugout Inn |
| 21, 23, 25, 98 | moves the player to Vault 81 |
| 50 | puts a cat of the faction `F4MPTestFoes` beside the player for 40 s |
| 60 | turns that faction on the player |
| 70, 80 | two moves in a row: the Dugout Inn, then Vault 81 |
| 90 | waits 12 to 14 s, takes the controls, holds the screen black, moves the player to the Dugout Inn, waits until it is loaded, sets 95 |
| 96 | three entries with a script each. The conditions of the first and the last fail, so the game refuses them. The second does as 90 does, and sets 97 |
| 95, 97 | gives the screen and the controls back |
| 100 | the end |

A stage lower than the one the quest is at is taken as passed, so a test sets them in rising order.

Two of its functions move the player with no stage, called from the console. `cqf F4MPTestStory RunScene` plays the scene
`F4MPTestScene`, whose script moves the player to Vault 81. `cqf F4MPTestStory RunLine` says the line of `F4MPTestTopic`, whose
script moves the player to the Third Rail. The rig plan has the line said by an object instead (`say`, topic 803 of the plugin),
which waits for no talk animation. The topic is one of a scene's kind (`SCEN`). As a custom one (`CUST`) without a dialogue branch
it lost its quest while the game loaded it (+674C50, ID 2207835), and no line of it could be said. Every custom topic of the
game's own has a branch.

Two more scenes are for a move within the loaded cells, for the plan ride-moves. `cqf F4MPTestStory Mark` takes the place where
the player stands. `RunNear` plays `F4MPTestNear`, whose script moves the player back there. `RunBoarding` puts a vertibird beside
that place and plays `F4MPTestBoarding`, whose script moves the player there and has them board it in the same go.

`cqf F4MPTestStory StartVaultQuest` starts `DLC06MQ04` of the Vault-Tec Workshop from a script, for the plan 1111.

`cqf F4MPTestStory StartPicksQuest` starts `F4MPTestPicks` from a script, for the plan 1111. That quest finds a washer, a dryer
and a chair near the player as it starts, any of those loaded, and its objective points at all three. The Dugout Inn has
several of each, so each game would find its own. Stage 10 shows the objective, 50 and 100 do nothing.

`F4MPTestChoice` has one choice: stage 20 or stage 30.

`F4MPTestGoals` shows four objectives at stage 10. Stages 20, 30 and 40 each do one of three goals, in any order, and count
it. The third counted sets 50, so 50 is done in a game that got all three once each. Stage 12 closes the fourth objective
and takes a cap from the player, so a game past it doesn't get it late.
