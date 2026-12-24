# The quest classifier

Some quest stages can't simply be repeated in the other player's game. One moves the player, one turns a faction hostile,
one waits before it goes on. For the base game and its story DLC, hand-checked tables say which stages do that
(`src/game/StageRules.h`). A quest from a mod has no table. The classifier reads the quest itself and works the same facts out.

**Two things use it.** The sharing of quest mods' stories acts on what it finds, for the quests of mods and of Vault-Tec Workshop
(`bShareModQuests`, on by default, [MOD-QUEST-SHARING.md](MOD-QUEST-SHARING.md)). The game's own quests keep their hand tables. And
a shadow mode writes every verdict to the log and changes nothing in play (`bQuestClassifierShadow`, or *[beta] Quest
classifier* in the menu, off by default).

## What it does

In shadow mode, once, at the first game loaded with the switch on (or at once with the dev command `questverdicts run`):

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
- Whether a story quest filed under no type may be shared. There is a rule for it now (below), and it only logs.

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
- **Moves not found (20).** Seven take something away or give it back without moving anyone (fast travel, the screen), two
  bring a companion in, one presses an elevator's button, one is the cryopod and three are the Memory Den's scene. The other six
  move nobody, and there the tables are wrong: `MS07c` 230 and `MS17` 204, 350, 465, 467 and 470. A friend elsewhere skips them today.
- **Moves not in the tables (4).** Three are a quest's test stages. `MS02` 900 starts a scene whose line sets 17, which has its row.
- **Hostile rows not found (15).** All are factions picked from a list by number.
- **Hostile rows not in the tables.** 145 are marked `maybe`, about 100 of them for one Minutemen function that acts only at some points of
  the story, and the tables leave it out on purpose. Of the rows every run makes, 153 are in the tables and 21 are not.
  20 of the 21 are developer quickstarts (a stage 0 the game never runs, and the log says so), which leaves one, `DN121` 450.
  Among the jobs shared by their run, `MS13CookeDies` 210 turns Colette's people on the player too. Such jobs have no hold for it today.
- **Waits that differ (89).** Most are the table's: tuned by hand to cover a scene or another stage, which the stage's own
  script doesn't show. Five have no wait in the tables, and one is half a second longer than the table's. None is a known
  wrong reading, but a derived wait can be too short, as the wait of a stage it sets isn't added.
- **Quest by quest.** The test "quest by quest" writes two files to `build/questfacts/game`, `by-quest.tsv` and
  `by-quest-differences.txt`.
- **Unknown: about 250 stages (4 %)**, nearly all because a stage number is worked out as the game runs.

Talking: 2,435 of these stages are set by a scene or a line. 111 of them have a hand row, and 20 of those take a payment. So "set by
talking" alone is not enough to share a stage, while payments can't be told.
Of 2,363 scenes, 119 are unknown.

**In the game (2026-12-21, no other mods):** hostile rows and waits came out exactly as here. Moves were 173, not 182. The game showed only about
a third of the scenes and lines the plugin files hold for these quests, and those nine moves are found through scenes. With
no scenes at all, both find 172. Why the game shows fewer is not known yet. The log now counts them for each plugin.

On a quest without tables, the Creation *Echoes of the Past*, the first version found nothing. It now finds that stage 50
turns the Creation's Enclave faction hostile, and nothing unknown. That is one quest: it doesn't show how well big mods go.

## Stories filed under no type

A session shares a quest by its type. Some stories have type "none", as the game's internal quests do, so they are not shared at
all, and each player has to do them alone. All of *America Rising 2*'s main story is like that, and all of Vault 88's.

The rule (`IsUntypedStory` in `src/game/QuestFilter.h`). A quest of type "none" is a story when all of these are true:

1. It has an objective.
2. It has a journal entry, or a scene where the player picks what to say.
3. It runs once, or it starts with the game and never repeats.

Measured on the installed game's files:

| Quests of type "none" | How many | Let in | Wrongly let in |
|---|---|---|---|
| Base game and story DLC | 1,086 | 28 | 0 (each is already shared by a hand-checked list) |
| Vault-Tec Workshop (Vault 88) | 36 | 8, its whole story | 0 |
| America Rising 2 1.1.7 | 171 | 29, its whole story | 0 found by reading their names |

It keeps out settings, trackers, radios, companions' talks, random encounters, airdrops and radiant jobs. It also leaves out five quests a
hand-checked list shares, which have neither a journal nor a conversation. It was written with these same quests in view, so the next mod is its first real test. It doesn't work for
type "miscellaneous": there it lets in quests we refuse on purpose.

A quest the rule lets in is a story. That does not make every stage of it safe to share. For those the steps below still hold.

In shadow mode the log has one line for each (`would be shared: ...`), and judges their stages as if they were. What is shared is decided by the plan
of the sharing, with the same rule.

### America Rising 2

246 quests: 171 of type "none", 65 "miscellaneous", 10 shared by their type today (four repeatable jobs and six encounters).
So none of its story is shared today. The 29 stories have 563 stages:

| | Stages |
|---|---|
| Move the player or take their controls | 35 |
| Turn a faction hostile | 13 (11 of them `maybe`) |
| Set by a talk the player takes part in | 115 |
| Set by a scene or line of others | 116 |
| Unknown | 24, half of them through one base-game companion script |

44 stages are set by a script on an alias. The classifier doesn't see who sets those, but it does judge what they do. No stage looks like a
developer's quickstart, apart from three unused stage 0s that do nothing it can see.

## From shadow mode to being used

Each step waits for the one before it. Hand tables always win, and base-game quests never use a derived answer.

1. **Shadow mode in a real game.** Done on 2026-12-21, with `tools\fastlane.ps1 questclassifier`: 10 of 10.
2. **Shadow mode on a big mod list.** Load a save with the mods and read the log. It passes when the reading ends within its
   limits, there is no stutter worth noticing at the first load, and quitting while it works is clean. The `unknown` and `not shared by its type`
   lines show what the mod needs.
3. **Both games agree.** Log one number for each plugin's answers and compare the two games' logs. Not written yet. It passes when the two
   numbers are the same on both games for a whole session.
4. **Share the stories filed under no type.** Built, on by default, not yet tested with two real games. Test: the opening of *America Rising 2* with two players, one of
   them doing the talking. Both must see the same objectives up to the first stage that takes the controls. Vault 88's first quest is the same test without a mod.
5. **Hostile factions, those every run makes.** The first to switch on, for mod quests only. It uses the hold the hand rows use, and a wrong
   one delays a stage and loses nothing. Test: a small test plugin of our own with one such stage, and *Echoes of the Past* stage 50, with two players.
6. **Moves, as "warn, then set".** Never as a skip: a skipped move can stop a mod's quest for good. Test: the test plugin's stage that moves the player, with the
   other player near and far.
7. **Payments and quickstarts.** Derive them first (a take of caps from the player, a stage nothing in play sets), measure them here,
   then allow a skip only for those. Test: the same table with a row for each, and no wrong skip on the base game.
8. **Stages set by talking.** Only after 7. Test: a mod quest where both players had to talk to everyone, before and after.

For a mod that isn't installed here, steps 2 and 4 need its plugin files (`.esm`, `.esp`, `.esl`) and its scripts (the
`<plugin> - Main.ba2`, or the loose `Data\Scripts\*.pex`). Textures, meshes and voices aren't needed. A log from a player who has
the mod, with shadow mode and the developer channel on, does as well for step 2.
