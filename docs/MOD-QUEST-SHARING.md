# Sharing the stories of quest mods

Design of `bShareModQuests` (off by default, the host's choice). It shares the stories other plugins file under no quest
type, which the session leaves alone today: America Rising 2's 29 and Vault 88's 8. How such a story is told apart is in
[QUEST-CLASSIFIER.md](QUEST-CLASSIFIER.md). What an author can say about their own quests is in
[COOP-RULES.md](COOP-RULES.md).

## Who decides

The host's game does, once, for everyone.

1. The host's game reads its quests and scripts, judges every stage of the stories it finds (about 6 s in the background),
   and lays the rules files over the result. That is the **plan**: which quests, and for each stage, scene and line that
   needs care, what kind it is.
2. The plan goes to the host's server, which checks it and sends it to every player before the quests' stages.
3. A friend's game doesn't judge anything. It checks the plan against its own files and follows it.

A dedicated server has no game to read, so it shares none of these quests.

**The same files.** The plan carries a fingerprint of each quest: its type, flags, stages, objectives, and the script files
its stages, scenes and lines run. A friend's game works out its own. A quest whose fingerprint differs isn't shared with that
friend, in either direction, and they are told by name on screen and in the log. A friend without the mod shares none of it.
The rest of the session goes on as before.

## What each kind of stage does

| Kind | A friend who is there | A friend who is elsewhere | A friend who joins later |
|---|---|---|---|
| plain | set at once, as today's stages are | the same | set in order |
| moves the player | warned 3 s ahead, then set | warned 10 s ahead, then set. The stage's own script takes them there | set, with the move left out |
| takes the controls or the screen, no move | set at once | warned 10 s ahead, brought beside the doer, then set | set, with the taking left out |
| turns a faction on the player | set at once | waits until none of that faction is near. Never skipped | the same |
| its script waits | the next stage waits as long | the same | the same |
| can't be read | set as a plain one, and logged with the reason | the same | the same |

A scene or a line can move the player too, with no stage. The doer's game sees its own script call and names the scene or
line that made it. It tells the others at once (they are warned), and again when the doer has landed (they are brought
there). Nobody is brought along by fast travel, the teleport key, a door, the console or another mod's script.

"Left out" for a late joiner means the stage's script runs, but its calls that move the player, fade the screen out or take
the controls are dropped, as a caught-up stage's achievement already is. They aren't dragged through every old scene. They
can go to their friends with the teleport key.

## When the move comes at a bad moment

A move is held, never lost. The warning says what it waits for.

| The friend is | What happens |
|---|---|
| in a conversation or their own scene | waits until it ends |
| in a menu, the Pip-Boy, a terminal, or loading | waits. The countdown stands still while the game is paused |
| in a fight | goes. A mission's end takes them out of it |
| sitting or at a workbench | stood up first, then goes |
| in power armor | goes in it. Getting in or out is finished first |
| down | waits until they are helped up or have reloaded |
| in a memory, or in the opening | waits until they are out |
| in Survival | goes. Survival forbids fast travel, and this is none |

If a new move comes while one waits, the last place wins. If the doer dies or leaves before landing, the others stay where
they are and are told. After landing, they are taken to the place itself, wherever the doer is by then.

## Choices

One choice counts for the session, whoever makes it. In America Rising 2's first quest a player joins (70), refuses (80) or
attacks (85), and that is then so in every game. Two worlds in which the same people are friends and enemies can't stay in
step. A rules file can say `own-choice` for a stage where that is wrong.

## What can go wrong

- **A stage that can't be read moves or fights after all.** It happens where the friend stands, with no warning. The log
  names each such stage when the session starts, and a rules file can say what it is. Holding it back instead would stop the
  quest for the friend. In America Rising 2 that would be 24 stages, among them the trips by ship in `AR_MQ105`.
- **A choice kept in a script, not a stage.** The friend's game doesn't have it. See the list below.
- **Two different choices in the same second.** Both reach both games. Nothing prevents that today either.
- **A move from a script's timer.** Its caller can't be told, so nobody is brought along, and the log says so.
- **The setting turned off again.** Nothing of it is in the save but the quests' own progress. Each player goes on alone from
  where they are. A stage that was still waiting is not set.

## Protocol

New messages (the plan both ways, a scene's move both ways) and one byte in the session's rules. That needs a new minor
version. The numbers 217 and 218 belong to the built machines' animations, so these are 219 to 222.
