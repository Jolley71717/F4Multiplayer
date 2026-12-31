# The fast lane

A feature tested on one PC in about a minute, with no second game and no virtual machine. It runs:

- a local `F4MPServer` on 127.0.0.1 (a free port, a session file in a temp folder),
- the real game you already have running, as one player, driven through its dev channel,
- `F4MPBot` as the friend, the other player, doing scripted actions or playing back a recording.

A scenario is a plain text file in `tools/fastlane/*.lane`. The runner prints PASS, FAIL or SKIP for each check.

```
tools\fastlane.ps1 smoke                 # tools\fastlane\smoke.lane
tools\fastlane.ps1 path\to\other.lane    # a scenario by its path
tools\fastlane.ps1 smoke -NoGame         # the server and bot checks only
tools\fastlane.ps1 smoke -Check          # read the scenario, start nothing
```

## Before a run

1. Build: `xmake build -P .` (the runner uses `build\windows\x64\releasedbg`, or `-Mode`).
2. In `Documents\My Games\Fallout4\F4SE\F4Multiplayer.ini`, set `bDevChannel = true` and `bHost = false`. A game with
   bHost on hosts its own session and can't join another.
3. Start the game and load the save the scenario names (each says where it wants to stand). A save made at the
   scenario's spot keeps a run to about a minute.
4. Run the lane. It joins the game to its server with the dev command `net connect 127.0.0.1:<port>` and takes the
   game's content hash from `net status` for the bot, so the server lets both in. At the end it sends `net leave`.

With no game up (or `-NoGame`) every line that needs the game is SKIP, and the summary says so. The server and bot
lines still run, so a scenario can be checked for the bot's side alone.

Exit code 0 when nothing failed, 1 on a FAIL, 2 when the lane could not run. The logs (server, each bot) are kept in a
temp folder after a FAIL or with `-KeepLogs`.

A script that puts a test build in the player's game for a lane must put their own files back before anyone else starts the
game. Call `tools\fastlane-restore.ps1 -Backup <folder> -Plugins <Plugins folder> -GameId <id> -GameStarted <start time>
-OnRestored { <let go of the game> }` in its `finally`, with the process id and start time of the game the script started.
It stops that game and no other, copies the backup back until every file matches it, and only then runs `-OnRestored`.
Any other running game may be the player's own, so it waits until that one is closed before it copies. Leave both values
out when the script started no game. `tools\restart-game.ps1` closes whatever game runs, so a lane's script starts its
game itself, after checking that none runs. `tools\fastlane\restore-selftest.ps1` tries it on folders of its own.

## The format

One directive a line, the words split on blanks. `'...'` is one word (`''` inside it is one `'`). A line may end with
` -- <label>`, the name the check is printed with. `#` starts a comment line. `$NAME` is a value a `set` or `log` line
gave before, or one the runner gives: `$PORT`, `$HASH` (the content hash), `$X $Y $Z` (where the game's player stood
when the lane began), `$CELL` and `$WS` (its interior cell or worldspace, the other 0). With no game, those are
Sanctuary's.

This is meant to stay game-neutral so another project's runner can read the same files. The directives name a game
(`dev`), a fake friend (`bot`), logs, and a reference's engine state. What a dev command or a bot flag means is the
project's own.

| Directive | What it does |
|---|---|
| `title <text>` | the scenario's name. Before the first step |
| `server <args...>` | more arguments for the server. Before the first step |
| `host game` | the game hosts, for what only a host's game does (its own server, joins by address on), and the bots join it. The lane's own server stays idle. Before the first step |
| `step <name>` | starts a step. A FAIL that makes the rest meaningless (a `wait until` that never came, a refused press) stops only that step |
| `need game` | the rest of the step needs the game. Without one it is one SKIP |
| `bot <name> [--flag value ...]` | starts F4MPBot as `<name>`. The runner gives `--server`, `--name`, `--content-hash`, `--seconds 300` and the game's place unless the line names them. Starting a name again restarts it. With `host game` the lane lets it in by the menu of the game, and it must be a player in the host's game within 60 s, or the lane ends |
| `stop bot:<name>` | stops that bot |
| `gate` | if anything failed up to here, or no game is up, the lane stops, and so does a script that plays several lanes: for what the rest means nothing without |
| `dev <command>` | one dev command into the game. Its reply is what `expect reply` reads |
| `set <NAME> <dev command> <regex with a (group)>` | runs the command and keeps the group as `$NAME` |
| `log <NAME> <source> <regex with a (group)>` | the group of the last line in the step's window that matches |
| `aim <ref> [tries]` | turns the player to face the reference (`aimat`), then asks `crosshair <ref>` whether a press would hit it. Each try (default 6) aims a little off the middle. Never on it is a FAIL of the scenario's aim, not of the mod |
| `press <ref> <dev command...>` | the press only when `crosshair <ref>` says the crosshair is on that reference. Else refused, naming what it is on |
| `wait <seconds>` | waits |
| `wait until <source> <regex> <seconds>` | a PASS when a line matching it comes, a FAIL when none does in time. Each `wait until` on a source looks after the last one's find |
| `expect reply <regex>` | the last dev reply matches |
| `expect log <source> <regex>` | a line in the step's window matches |
| `expect <source> has\|none <regex>` | a line does, or none does |
| `expect <source> count <regex> <op> <n>` | how many lines match, against n (`== != < <= > >=`) |
| `expect engine <ref> <field> <op> <value> [seconds]` | the reference's engine state (below), read again each half second for up to `seconds` until it holds |
| `expect smooth <ref> <max jitter> [seconds]` | how smoothly its 3D moves over `seconds` (default 3), below |
| `expect exit bot:<name> <code>` | waits for the bot to end, with that exit code |

A source is `game` (the game's F4Multiplayer.log), `server`, or `bot:<name>` (its output). A step's window is what a
source wrote after the step began. The first step's window also holds what was written as the game joined. A `<ref>` is a form id in hex, a `$NAME`, or `name:<text>` (the nearest loaded
reference whose base's name holds it; references keep no editor id at run time, so an editor id can't name one).

### Judged from the engine, logs as a fallback

`expect engine` reads the dev command `describe <ref|spawn id>`, the reference as the engine holds it, never the mod's
own bookkeeping of it: `x y z rz` (its place), `3dx 3dy 3dz` (where its 3D is drawn), `3d` (true when its 3D is
loaded), `disabled`, `deleted`, `cell`, `space` (its interior cell or worldspace), `base`, `stacks` and `items` (what its
own inventory list holds, and a power armor frame's pieces are its inventory), and for an actor its health, `dead`,
`moveMode`, `vel`, `pa` (its power armor state, 7 not in it, 2 in it, below 2 getting in, 3 to 6 getting out) and `sit` (0 not
in furniture, 1 only wanting to be, 2 getting in, 3 in it, 4 getting up). A spawn id names the game's copy of that spawn. Values compare as numbers when both are numbers,
else as text. `~` is a regex.

Write a check as `expect engine` when the engine has the answer, and as `expect log` only when it does not (a message
the mod sent or got).

`expect smooth` reads `describe` as fast as the dev channel answers and takes the farthest one reading went back
against the way the reference went over the span. A body that only goes forward is 0. It is coarse (a reading is not
one per frame). For a real measure use the engine trace and `tools/rig/jitter.awk`, which counts back-steps, stalls
and leaps frame by frame.

### A recorded friend

`bot <name> --replay <file> [--replay-loop 1] [--replay-offset 1]` has the bot send a recorded path instead of walking
a circle. The file is one sample a line (`bot/Replay.h`):

```
# ms   x       y      z     heading° speed moveMode(hex) flags(hex) direction pitch°
0      -80352  89600  7790  90       150   41            0          0         0
33     -80347  89600  7790
```

A line may stop after z. The fields it leaves out keep the line before's. The bot sends, at its own 30 Hz, the newest
sample whose time has come. `--replay-offset 1` moves the whole path so it starts at `--x --y --z`, so a path recorded
anywhere plays where the game stands.

## Scenarios

| Scenario | What it checks | Where to stand |
|---|---|---|
| `smoke` | a friend bot joins the session the game is in and leaves, seen by the server and the game | anywhere in a save |
| `frames` | power armor frames made during play show their pieces, both ways. The bot shares a frame and its kit (`--frame`, `--frame-kit`, `--frame-kit-later`), and the game's copy is judged by its engine state (`3d`, `items`). Then the game makes a frame, puts a helmet on it, and the bot must hear the spawn and the kit | outdoors with room in front, Sanctuary's street for one |
| `vertibird` | a friend rides a vertibird the game's player watches. The bot has the bird (`--ride`), boards, flies two circles and lands. The stand-in is judged by its engine state (`rideseat`: in the seat, how far off it each frame) and the bird by `expect smooth` | outdoors under open sky, Sanctuary's street for one |
| `vertibird-two` | two friends on one quest's flight, each in their own bird, whom the game's player watches. Both sit in the one bird the game has a copy of, and the second changes over once when their own bird's copy comes | outdoors under open sky, Sanctuary's street for one |
| `vertibird-full` | four players in one quest bird. The third friend has no seat with a pose left and stands on the cabin floor | the police station's roof with Shadow of Steel at 30, as for `vertibird-quest` |
| `get-up` | a player helped up while holding the stick stays put until the get-up has played, then runs | anywhere in a save, open ground ahead |
| `climb` | a friend's stand-in climbs into power armor with them and out again: a gun holstered and a grenade just equipped, unarmed, a gun drawn. The bot (`--climb IN:STAY`, `--climb-gun`, `--climb-drawn`, `--climb-grenade`, with `--frame` and `--frame-kit`) tells what a game tells, in its order and timing (`bot/ClimbArgs.h`). Judged by the stand-in's `pa` and `sit`: the entry plays within 3 s, in the suit within 15 s with its pieces, out again. A line named `set-up` that fails is the lane's fault, not the mod's | outdoors on level ground with room to the east, Sanctuary's street for one |
| `machines` | what a built ammunition plant uses, and what a script puts in a storage, reaches the friend bot | Sanctuary, the settlement yours, open ground around, all DLCs |
| `elevator` | your game's copy of a friend's elevator has its buttons, a press on one reaches the friend, and they go when it does | Sanctuary, flat open ground to the east, all DLCs |
| `friend-guns` | a friend's gun shows its beam for every shot, with a burning receiver or a legendary effect on it or without, and hits nobody in your game | anywhere in a save, unhurt |
| `friend-effects` | a friend's bleed takes an enemy's health once and their Cryolator freezes it once, on a raider your game runs, and with friendly fire off neither reaches you, by a shot or a swing | on level ground with nobody hostile about, unhurt |
| `stimpak-rads` | a Stimpak heals and leaves the radiation while a friend is in the session (GitHub #1073), after RadAway has taken the same radiation off | anywhere in a save, unhurt |
| `switch` | a friend presses the switch and the bell you built, and you can still press the switch yourself | in Sanctuary (the lane builds at its workbench) |
| `vault88` | the host's game shares Vault 88's quests with the setting on for the run: the plan is made and sent, a friend's stage of the first quest starts it here, and a resumed session catches up on such stages | anywhere in a save, DLC06MQ01 not at stage 110, no kept test session |
| `ar2` | America Rising 2: a friend's stages are done here, a third player gets the same plan, and a stage that moves the player warns first | the mod installed |
| `ar2late` | its `AR_MQ304` 110, which moves the player and waits there, done while our game was away: our player stays, with screen and controls | the mod installed, its quests not begun |
| `ar2joblate` | a job (AR_RQ02) whose 100 and 40 friends did while our game was away: it does 100 and then 40, and the first goal stays closed | the mod installed |
| `ar2job` | the same job in our game: a friend's 40 right after our player's own 100 counts | the mod installed, the job not running |
| `ar2goals` | a friend's bomb in AR_SQ02 counts while our player is in the headquarters, and a 70 of AR_MQ203 that comes too late opens nothing | the mod installed, its quests not begun |
| `lategoals` | Vault 88's DLC06MQ03 100 to 150 done while our game was away: they are done in the quest's order, not by number, and no goal that is over opens again | anywhere in a save, DLC06MQ03 not begun |
| `ar2picks` | its `AR_MQ102` and `AR_MQ104` started by a friend while our player is far from both: each turret, chest and door is the friend's own, and the objective shows at once | the mod installed, its quests not begun, our player outside those places |
| `lairdoors` | Automatron's lair doors (`src/game/LairDoors.h`) for one who joins late, for one sealed in for the boss fight, and when it is over: bots say a control is open | DLCRobot.esm at load index 01; uses up DLC01Lair and DLC01MQ05 in the game it runs in |
| `latecomer` | the same with the test plugin, a wait of unknown length, and the stage that gives the controls back. The lane's server asks our game for the plan | the test plugin (tools/rig/testmod) |
| `modjobs` | its repeatable job AR_RQ01 twice: the friends get the picks, one ends it for all, and the second run starts clean | the mod installed |
| `friendjob` | the same job started by a friend begins here with the friend's picks | the mod installed |
| `storymoves` | a mission's moves bring the player along: near, sitting, and a scene's own move. Needs the test plugin (tools/rig/testmod) |
| `questclassifier` | the quest classifier's shadow mode reads the game's own quest data, finds the moves and hostile factions the hand tables know, and applies nothing ([QUEST-CLASSIFIER.md](QUEST-CLASSIFIER.md)). Set `bQuestClassifierShadow = true` before the game starts | anywhere in a save, or the console's `coc` |

## Follow-ups

- A recorder that writes a real session's states to a `--replay` file. The engine trace (`trace start <hz> probe`) of a player
  has these columns, so this is a short converter. Not written yet.
- `describe` says whether an actor sits or is in power armor (`sit`, `pa`), not yet who sits in a given piece of furniture.
- `expect smooth` samples over the dev channel. A frame-exact version would start the engine trace for the span and
  run `jitter.awk` on it.
