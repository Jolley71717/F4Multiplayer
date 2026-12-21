# The quest classifier

Some quest stages can't simply be repeated in the other player's game. One moves the player, one turns a faction hostile,
one waits before it goes on. For the base game and its story DLC, hand-checked tables say which stages do that
(`src/game/StageRules.h`). A quest from a mod has no table. The classifier reads the quest itself and works the same facts out.

**It is in shadow mode. It writes what it finds to the log and changes nothing in play.** It is off by default
(`bQuestClassifierShadow`, or *[beta] Quest classifier* in the menu).

## What it does

Once, at the first game loaded with the switch on (or at once with the dev command `questverdicts run`):

1. On the main thread it reads every quest from the game's memory: its stages, the script and function the game runs for
   each stage, what the scripts' properties hold, and every scene and dialogue line.
2. On a second thread it reads the compiled scripts those can reach, through the game's own file loader.
3. For each stage it follows the script code: the functions it calls, the stages and quests it sets, the scenes it starts.
4. It logs one line for each stage of each shared quest that isn't the base game's or a story DLC's. With the developer
   channel on, it also judges the base game's quests and counts how it does against the hand tables.

The code: `src/game/QuestClassifierGame.cpp` reads the game, `common/QuestReading.cpp` reads the scripts,
`common/QuestClassifier.cpp` judges stages and `common/SceneClassifier.cpp` judges scenes. The engine details are in
[DESIGN.md](DESIGN.md).

## What it can tell

- That a stage moves the player or takes their controls, and through which call.
- How long the stage's own script waits.
- Which factions it turns on the player, and whether every run does so or only some (`maybe`).
- For a scene, whether the player speaks in it and which stages it sets. For a stage, whether talking sets it.
- `unknown`, with the reason, when something on the way can't be read or named. That is never "no effect".

## What it can't tell

- **Payments, developer quickstarts, companion quests, choices, traps.** Nothing here derives them yet. A stage logged as
  "no effect found" may still take caps.
- A stage number or a quest worked out while the game runs, or a faction picked from a list by number.
- What a script on a quest's alias holds. Those properties are not read.
- Why a mod's quest isn't shared at all. Quests of type "none" and "miscellaneous" are not shared, whatever this says. The
  log now names them (`not shared by its type`), as that may be the real answer when each player has to do a quest alone.

## How good it is

Measured without a game. `tools/questfacts.cs` reads an installed game's plugins into the same shape the game's memory gives,
and a test runs the plugin's own reader and judge on it (`tests/QuestClassifierGameShapeTests.cpp`). The model can be trusted
this far: given what the first version read, it repeats every count that version logged in a real game on 2026-12-12.

345 shared base-game and DLC quests, 5,768 stages, against the hand tables:

| Effect | First version | Now | Not found | Found, but not in the tables |
|---|---|---|---|---|
| Moves the player | 0 of 201 | 182 of 201 | 19 | 4 |
| Turns a faction hostile (rows) | 0 of 232 | 217 of 232 | 15 | see below |
| Waits, same as the table | 128 of 419 | 332 of 421 | 89 differ | |

- **The first version's fault.** It looked for a stage's script among the scripts attached to the quest. The game keeps
  stage scripts in a table of its own and never attaches them, so every stage looked empty.
- **Moves not found (19).** Things the script reading doesn't count as a move, such as a cryopod, an elevator button, a
  companion teleported in or an activation inside a scene.
- **Moves not in the tables (4).** Three are a quest's test stages. One is a line of dialogue that takes the controls.
- **Hostile rows not found (15).** All are factions picked from a list by number.
- **Hostile rows not in the tables.** 145 are marked `maybe`, about 100 of them for one Minutemen function that acts only at some points of
  the story, and the tables leave it out on purpose. Of the rows every run makes, 153 are in the tables and 21 are not.
  20 of the 21 are developer quickstarts (a stage 0 the game never runs, and the log says so), which leaves one.
- **Waits that differ (89).** Most are the table's: tuned by hand to cover a scene or another stage, which the stage's own
  script doesn't show. Five have no wait in the tables, and one is half a second longer than the table's. None is a known
  wrong reading, but a derived wait can be too short.
- **Unknown: about 250 stages (4 %)**, nearly all because a stage number is worked out as the game runs.

Talking: 2,435 of these stages are set by a scene or a line. 111 of them have a hand row, and 20 of those take a payment. So "set by
talking" alone is not enough to share a stage, while payments can't be told.
Of 2,363 scenes, 294 are unknown, most often because who speaks can't be told.

On a quest without tables, the Creation *Echoes of the Past*, the first version found nothing. It now finds that stage 50
turns the Creation's Enclave faction hostile, and nothing unknown. That is one quest: it doesn't show how well big mods go.

## From shadow mode to being used

Each step waits for the one before it. Hand tables always win, and base-game quests never use a derived answer.

1. **Shadow mode in a real game.** Run `tools\fastlane.ps1 questclassifier`. It passes when the moves and hostile rows found are
   close to the table above. The first game run found none, so this is the step that proves the fix.
2. **Shadow mode on a big mod list.** Load a save with the mods and read the log. It passes when the reading ends within its
   limits, there is no stutter worth noticing at the first load, and quitting while it works is clean. The `unknown` and `not shared by its type`
   lines show what the mod needs.
3. **Both games agree.** Log one number for each plugin's answers and compare the two games' logs. Not written yet. It passes when the two
   numbers are the same on both games for a whole session.
4. **Hostile factions, those every run makes.** The first to switch on, for mod quests only. It uses the hold the hand rows use, and a wrong
   one delays a stage and loses nothing. Test: a small test plugin of our own with one such stage, and *Echoes of the Past* stage 50, with two players.
5. **Moves, as "warn, then set".** Never as a skip: a skipped move can stop a mod's quest for good. Test: the test plugin's stage that moves the player, with the
   other player near and far.
6. **Payments and quickstarts.** Derive them first (a take of caps from the player, a stage nothing in play sets), measure them here,
   then allow a skip only for those. Test: the same table with a row for each, and no wrong skip on the base game.
7. **Stages set by talking.** Only after 6. Test: a mod quest where both players had to talk to everyone, before and after.

For a mod that isn't installed here, steps 2 and 7 need its plugin files (`.esm`, `.esp`, `.esl`) and its scripts (the
`<plugin> - Main.ba2`, or the loose `Data\Scripts\*.pex`). Textures, meshes and voices aren't needed. A log from a player who has
the mod, with shadow mode and the developer channel on, does as well for step 2.
