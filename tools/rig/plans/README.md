# Rig test plans

A pull request's rig test, written once so it runs again on the rig with nobody at the keyboard:

```bash
bash tools/rig/runplan.sh 917                 # tools/rig/plans/917.plan, with PR 917's CI build
bash tools/rig/runplan.sh 917 --build         # start build.yml for the PR's head first if it has no build yet
bash tools/rig/runplan.sh --check tools/rig/plans/*.plan   # read the plans and say what each would do; touches nothing
bash tools/rig/runplan.sh selftest            # the log checks on made-up logs, and runs ended and killed with stand-ins
```

`runplan.sh` runs on the PC that hosts the rig. It:

1. downloads the build;
2. takes the rig (`rigq.sh take`);
3. backs up the ini, session and save files (`backup.sh save`) and hashes the `Fallout4*.ini` files;
4. turns the host's dev channel on;
5. installs the build on both machines and checks its sha256 there;
6. starts and joins both games in the plan's cell;
7. runs the plan.

Whatever happens, even a failure or Ctrl-C, it then:

1. stops both games;
2. puts the release back (default the newest in `releases.lock`, from `$STAGE/releases/<version>/`) and checks its hashes on both machines;
3. restores the backup and checks it;
4. frees the rig;
5. prints about 20 lines: the verdict, each step's count, the restore, and each failure with the log lines around it.

Everything else is in the run folder under `$STAGE/checks/plan-<name>-<time>`:

- `results.tsv`;
- `summary-full.txt`;
- each step's log window;
- `notes.txt` (the `report` lines);
- a `timeline-<host|vm>.txt` per `timeline` line, which holds every line naming a reference, grouped by its id.

The exit code is 0 for PASS, 1 for FAIL, 2 when the run could not start, and 3 for RIG (the rig, not the mod, stopped a check).

## The format

One directive a line. `#` starts a comment line. Words are split on blanks; `'...'` is one word taken as it is (`''` inside
it is one `'`), so a regex goes in single quotes. Any line may end with `-- <label>`, the name the summary gives it: the rest of the line, taken as it is (apostrophes and all).
A `$NAME` (or `${NAME}`) in a line is the value a `set` or `log` line before it gave; reading the plan refuses a name
nothing gives first. A `run` script finds the run folder in `$PLAN_OUT`.
Regexes are extended (gawk). `who` is `host` or `vm`. Log checks and `report` also take `both`.

### Header (before the first step)

| line | meaning |
|---|---|
| `title <text>` | what the plan tests |
| `pr <n>` | the build: the newest successful `build.yml` run of that PR's head commit. `runplan.sh <plan> --pr <m>` runs the plan on PR m's build instead (a batch PR that merges several fixes); `--run <id>` on a `build.yml` run's build, `--release <version>` on a locked release (the regression gate). Only the repository owner's own PRs: one opened by anyone else, or from a fork, is refused |
| `cell <cell>` | where both games are loaded and joined (default `SanctuaryExt`) |
| `restore <version>` | the release put back afterwards: `latest` (the default) is the newest release in `releases.lock` |
| `testmod` | both games run with the repository's own test plugin ([tools/rig/testmod](../testmod/README.md)), put in and taken out by the run |
| `hostini <key> <value>` | a setting in the host's F4Multiplayer.ini for this run, for one only a new session reads. Set before the games start, put back byte for byte however the run ends (see "A bot in the session") |
| `newsession` | the host starts a new session. Without it the host goes on with its saved one, which holds the quests, deaths and containers of earlier runs: the players catch up on those as they join. For a plan whose quests must be untouched. The saved session comes back after the run |
| `trace <probe> [probe ...]` | engine calls recorded beside the light set, with their rows in order (see "The engine trace"). `trace off`: none for this plan |
| `timeline <who> <regex>` | at the end, the run's lines matching it, grouped by every `FFxxxxxx` id they name |

### Steps

`step <name>` starts a step. The log checks after it read that step's window: each game's plugin log since the step began.
At the step's end, each game's new lines are also checked for `[E]` lines, asserts and hangs (`assert.sh log_check`).
`final`, the last step if there is one, reads the whole run's log instead.

| line | what it does |
|---|---|
| `dc <who> <command...>` | a dev-channel command; its reply is what `expect reply` reads |
| `need <who> <command> <regex> [rejoin]` | the reply must match. With `rejoin`, the VM joins again once if it doesn't. Unmet, the rest of the step is not run (RIG) |
| `run <script> [args...]` | a script under `tools/rig`; its output goes to the run folder, and its exit code is what `expect exit` reads |
| `run maptravel.sh <host\|vm> <markerRefHex> <regex on the name>` | fast travel as a player does it: the Pip-Boy's world map with the pad, the cursor on that marker, A, and Yes when the game asks. Exit 0 when the player stands beside the place. The marker must be on that player's map, and nobody fast travels from indoors or with enemies near |
| `run mapaway.sh <host\|vm> <markerRefHex> <regex on the name>` | the same where enemies may be near: when the game refuses, the player walks a stretch towards the marker and the map is tried again, up to four times |
| `run meet.sh <host\|vm> <refHex> [tries]` | goes to a person who may be walking about, and looks at and answers whoever speaks up on the way until they are done |
| `run greet.sh <host\|vm> <refHex> [seconds]` | starts a talk with a person who may be walking about: waits that long (40 s; 0 is not at all) near them for them to speak, then runs up and presses A until their talk is open; the log says who spoke first |
| `walk <who> <x> <y> [speed] [radius] [timeout] [soft]` | real movement with `walkto.sh`. If it gets stuck, it takes a 500-unit side step and tries again, twice. Never arriving stops the step (RIG); with `soft` it is a WARN and the step goes on from where the player stopped |
| `travelto <who> <refHex\|$NAME> [radius] [timeout] [soft]` | a long walk by itself with `travelto.sh`, on the engine's own pathing, fighting on the way. 200 units and 600 s unless told, up to 3600 s. The reference must be in the same cell or worldspace: go to the load door first, then use it. A miss counts as in `walk` |
| `walkrel <who> <from> <distance> <bearing> [radius] [soft]` | the same, to a point that far from `<from>`'s player. Bearing 0 is +y, 90 is +x |
| `talk <who> pick <regex> [seconds]` | a real answer in a conversation, with the pad. Waits up to that long (60) until the dialogue menu takes one, reads the answers off the menu, presses the button of the one whose text matches (in any case) and checks that the talk went on. Answers the game hides because the speaker is out of view are brought back by turning to them. Not offered, or two that match, is RIG and says what was offered. Never asked, or a press not taken, is a FAIL |
| `talk <who> over [seconds]` | waits until that player is out of the conversation |
| `agree <questHex> [seconds [except=<stage,stage>]]` | both games have the same stages of that quest done, the same objectives, and no stage waiting, within that long (20). Says what differs. `except` names stages that are each player's own |
| `fight <who> <radius> [seconds] [soft]` | the player shoots the enemies within the radius with the pad's trigger, and walks up to those behind a wall, until nobody is left for 4 s (120 s at most). One neither in sight nor fighting is left alone and named. One that still stands after 60 s is passed over and named. Somebody left, or nobody to fight at all, is RIG. With `soft` nobody to fight is fine and somebody left is a WARN |
| `bot start <name> [--flag value ...]` | one more player in the host's session, played by F4MPBot. See "A bot in the session" |
| `bot stop <name>` | that bot leaves |
| `wait <seconds>` | waits |
| `waitfor <who> <regex> <seconds>` | waits for a new line matching the regex. Each `waitfor` looks past the line the last one found. Never coming is a FAIL and stops the step |
| `window <who> after <regex>` | narrows that game's window to the lines after the first match. `window <who> reset` widens it again |
| `coc <who> <cell>` | the console's `coc`, then waits until that game is in the game again |
| `load <who> <save>` | the console's `load` of a save, the window in front first. The load must begin: the mod's own line `Save: loading` comes in that game's log within 12 s, else it is sent once more. The message box the game puts up for a save made by console while a mod is loaded is answered with Enter. Never begun, or not back in the game after, is RIG and the rest of the step is not run |
| `aim <who> <ref> [tries]` | turns the player to face a reference (a form id, a `$NAME`, or `'name:<text>'`, the nearest loaded one whose name holds it) with the dev channel's `aimat`, the camera on the middle of its 3D, then asks `crosshair <ref>` whether a press would activate it. Each try (default 6) aims a little off the middle. Never on it is RIG: the plan aims wrong, and the rest of the step is not run |
| `press <who> <ref> <command...>` | a press (`pad button a`, `key 45 100`) made only when `crosshair <ref>` says the crosshair is on that reference. Else it is refused, RIG, naming what the crosshair is on (`aimed at 000022CB door 'Door', not 00002F25 npc 'Nick Valentine'`), and the rest of the step is not run. The press's reply is what `expect reply` reads |
| `report <who> <regex>` | never fails: how many lines match and the first of them, in the summary's notes |
| `repeat <n>` ... `endrepeat` | the lines between, n times (inside one step) |

### Checks

| check | passes when |
|---|---|
| `expect <who> has <re>` | a line matches |
| `expect <who> none <re>` | no line matches |
| `expect <who> count <re> <op> <n>` | the count of matching lines compares (`== != < <= > >=`) |
| `expect <who> order <re> <re> [...]` | lines match each regex, in that order |
| `expect <who> before <a> <b>` | an `a` line comes before the first `b` line, if there is one |
| `expect <who> within <s> <a> <b>` | every `a` line is followed within s seconds by a `b` line. `\1` in `b` is `a`'s first group, taken literally (a stand-in's id). The gaps are said |
| `expect <who> spacing <re> <min> <max>` | consecutive matching lines are min to max seconds apart (two lines or more) |
| `expect <who> quiet <a> <b>` | no `b` line between two consecutive `a` lines (two `a` lines or more) |
| `expect <who> rising <re>` | the number in the first group never goes down |
| `expect <who> each <a> <b>` | every id in `a`'s first group has a later line matching `b`, with `\1` as that id |
| `expect <who> counter <name>[/1\|/2] <op> <n>` | the `name=` value in `net status` now (`/1` is the part before a `/`) |
| `expect trace <who> <probe> <op> <n>` | how often the engine called that function in this step. Judged as the step ends, on the whole step |
| `expect trace <who> order <a> <b> [same]` | in each frame where both ran, `a`'s first call came before `b`'s (`same`: for the same actor). No frame with both is a FAIL |
| `expect reply <re>` | the last `dc` reply matches |
| `expect exit <n>` | the last `run` ended with that code |
| `expect bot:<name> has\|none\|count\|order ...` | the same checks on what that bot printed since its last start |

Every log check fails on an empty window. A check that read nothing never passes. A failed log check is the mod's (FAIL) and
keeps the log lines that show why. The summary prints them for the first three failures; the rest are in `ctx/` in the run
folder. A dev command that got no answer is the rig's (RIG), as everywhere in `assert.sh`.

#### The engine trace

Every plan records which engine functions ran, so a run shows what was called and not only what the log says
(`enginetrace.sh`). In both games a light set of [probes](../../../docs/ENGINE-TRACE.md) goes in: 3D built and dropped, actors
disabled and killed, quest stages and console lines, none that runs every frame. The counts are cleared before each step and kept after it, in the
run folder:

- `step-<step>-calls-<who>.txt`: each function's calls, threads and frames;
- `step-<step>-trace-<who>.csv`: the calls in order;
- `frames.tsv`: each step's frame times, with the trace or without.

A probe another plugin holds, or one the tested build doesn't know, is a WARN that names it. A check on such a probe is
the rig's (RIG), as is one on a game that was started again in the step: neither proves that nothing was called.
A `--release` run is without the trace, which patches the game (`--trace` turns it on); so is the regression gate.
`--no-trace` turns it off for any run.

A plan that asks more of the trace drives it itself, and the runner then leaves it alone. It turns the trace on, runs its scene, dumps
it and checks its lines (`dc host enginetrace dump`, then `expect host has 'EngineTrace: <probe> on calls=[1-9]'`), or
asks the order outright (`dc host enginetrace order <a> <b> same`, then `expect reply 'verdict=pass'`, which needs rows to judge and
none dropped or lost: `clear` right before the scene, `off` before asking). The probes, the
command and a whole example step are in [docs/ENGINE-TRACE.md](../../../docs/ENGINE-TRACE.md#in-a-rig-plan).

Known traps:

- Some `net status` counters print only once the friend has moved this session.
- A repro script's own `REPRO:` verdict can disagree with its lines. Check the lines, not the verdict.
- The host's Saves folder is the player's own: a plan never saves on the host.

### Several plans in one start

Every run starts both games fresh. Plans that don't use up the same quest can share one start:

```bash
bash tools/rig/joinplans.sh "Batch 1" 1104:early,late 1106 1104:spokesman > batch1.plan
bash tools/rig/runplan.sh batch1.plan --partner <dir> --commit <sha> --sha256 <the DLL's sha256>
```

`<plan>:<step>,<step>` takes only those steps. The step names get the plan's name in front. Between two plans both players
go back to the cell. A plan's header says which quests it uses up. A crash loses the plans after it: run those by themselves.

### A bot in the session

A bot sends the session's form numbers and doesn't translate a game's. They are the same for the base game's forms only. For an
add-on's or a mod's quest, start a bot that listens, set a stage in a game, and take the number it heard:
`log SQ bot:Ear 'quest stage: ([0-9a-f]+) 510'`, then `bot start Rig --quest $SQ:110` (three-flag.plan).

`bot start Rig --quest 00022A02:410 --quest 00022A02:310 --quest-gap 8` adds a third player. The runner starts `F4MPBot.exe`,
answers the host's "Waiting to join" question in the game's own menu, and goes on once the bot is in. A bot that never gets in,
or that ends by itself later, is a RIG and never a pass.

- The bot joins this PC's own game at 127.0.0.1 and nothing else. The hosting game listens there anyway, so no setting is changed
  and no firewall rule is needed. The content hash comes from the host's `net status`, the port from its ini, the bot's place from
  where the host stands (`--x`, `--y`, `--z`, `--cell`, `--worldspace` and `--radius` may be given instead).
- `--server`, `--password`, `--content-hash`, `--identity`, `--name`, `--seconds`, `--rejoin-loop` and `--flood` are refused in a
  plan, and so is a flag the bot doesn't have (`--check` says it too, from `bot/main.cpp` in this checkout). A session with a
  password gets no bot.
- Starting a name again stops that bot first. The same name comes back as the same player. Its output is in the run folder,
  `bot-<name>-<start>.log`.
- It needs `--partner <dir>` with an `F4MPBot.exe` in it and a line in its `BUILD.txt` with that name and the file's
  sha256: `F4MPBot.exe <sha256>`.
- The run stops only the processes it started, by process id and start time. A second process, the keeper (`held.sh`), watches the
  run. When the run is killed outright, the keeper stops its bots and puts the host's ini back. The games, the build and the rig's
  lock then stay as they were left.

## The regression gate

`tools/rig/baseline.sh` runs one plan twice on the rig: once on the last good release, then once on a candidate build. It
compares the two result tables check by check and blocks on regressions. Running and judging it needs no person and no AI.

```bash
bash tools/rig/baseline.sh run 971                  # PR 971's build against the newest release in releases.lock
bash tools/rig/baseline.sh run run:12345678901      # a build.yml run's build (a bare number of 7 digits or more is a run id)
bash tools/rig/baseline.sh run pr:971 --base v0.29.10 --plan baseline   # another base release, another plan
bash tools/rig/baseline.sh compare <dir>/base <dir>/cand   # the diff again, offline, from two saved runs: no rig, no game
```

Like `runplan.sh`, it runs on the PC that hosts the rig. A run:

1. fetches and checks both builds before it takes the rig (`runplan.sh --fetch-only`). The base release's zip is checked
   against `releases.lock` and GitHub's digest. The candidate's files are checked against the hashes its `build.yml` run
   printed, and only the repository owner's own PRs are accepted;
2. takes the rig once for both runs (`rigq.sh take baseline-<candidate>`) and frees it at the end, whatever happens;
3. runs the plan (default `plans/baseline.plan`) with the base release (`runplan.sh --release`), then with the candidate
   (`--run` or `--pr`). Both runs use `--held` and their own folder. Each run backs up and restores the inis, sessions and
   saves and puts the release back, as every `runplan.sh` run does. Both runs use the same plan, cell, placements, walks,
   fuzz seed and repro time cap (`REPRO_CAP=1200`). If the base run's put back fails, the gate stops there;
4. gathers both result tables: `runplan.sh`'s own, and those of the scripts its steps ran (`smoke.sh`'s folders, a repro
   script's `REPRO:` line). It diffs them with `baseline.awk`;
5. runs each plan step with an INCONCLUSIVE check once more on both builds, in a plan of only those steps, and judges those
   checks again from the rerun;
6. writes `$STAGE/baseline/<date>-<candidate>/report.md` and prints the verdict as its last line:
   `GATE: PASS|FAIL <n> regressions, <n> fixed, <n> inconclusive`. The exit code is 0 for PASS and 1 for anything else,
   including a gate that could not run (the GATE line says why).

The folder holds `base/` and `cand/`, each with these files:

- `run/`: the `runplan.sh` folder;
- `sub/`: the gathered script results;
- `checks.tsv` and `metrics.tsv`;
- `run.txt` and `runplan.rc`;
- `rerun/`, when there was a rerun.

Next to them are `diff.tsv` (every check and metric with its verdict), `rerun.plan` and `report.md`.

### What each verdict means

A check is one name in a step. A name recorded more than once counts as one check: FAIL if any row failed; RIG if no row
passed or warned; otherwise WARN or PASS. 8-hex-digit reference ids in a name are ignored. HEAL and VOID rows are left out, and so
are the install and put back sections.

| base → candidate | verdict | counts |
|---|---|---|
| PASS → FAIL, PASS → WARN, WARN → FAIL | REGRESSION | blocks the gate |
| not in the base → FAIL | REGRESSION | blocks the gate |
| FAIL → PASS, FAIL → WARN | FIXED | said in the verdict |
| RIG on either side, or not made by the candidate | INCONCLUSIVE | rerun once, then counted |
| FAIL → FAIL | STILL-FAILING | said, not counted |
| WARN → PASS | BETTER | said, not counted |
| not in the base → PASS, WARN or RIG | NEW | said, not counted |
| the same | SAME | listed in diff.tsv |

The metrics come from what the checks print. `baseline.tol` gives each metric's tolerance:
`<metric> <worse: up|down> <abs> <rel %>`. A candidate worse than the base by more than the larger of `abs` and `rel %` of
the base's value is a REGRESSION. A candidate exactly at the tolerance is SAME. A candidate better by more than it is
IMPROVED, which is said but not counted. A metric on one side only is MISSING, and one with no line in `baseline.tol` is
UNCHECKED.

| metric | where it comes from | tolerance |
|---|---|---|
| `lag_ms` | smoke's movement trace, each way (`movement ...: lag`) | 60 ms or 25 % |
| `jitter_p95_pct` | `standin-jitter.sh`'s drawn stand-in, step speed off its average, p95, per leg | 10 or 30 % |
| `snapBacks` | the snaps: `net status` `snapBacks=` of each game, at the end (`baseline.sh counters`) | 2 or 50 % |
| `graphResyncs` | graph out of step: `net status` `graphResyncs=` of each game, at the end | 3 or 50 % |
| `warn_per_min` | `[W]` lines of the steps' log checks, both games, per minute of steps | 2 or 50 % |
| `crash_count` | the new crash logs `runplan.sh`'s end check names | 0 |
| `frame_p50_ms`, `frame_p99_ms` | smoke's `perf after <step>` rows (frame time), each game | 0.15 / 0.5 ms or 50 % |

The gate is FAIL on any regression. It is also FAIL when no check was made on both sides, and when more than
`inconclusive_max` checks (3) are still INCONCLUSIVE after the rerun. Otherwise it is PASS. An INCONCLUSIVE check was not
compared, so read the report's list before trusting a PASS that has some. The tolerances are loose on purpose: tighten one
once a few reports show how much it moves between two runs of the same build.

`plans/baseline.plan` is the gate's default plan: join, the movement trace, the stand-in jitter course, combat, workshop,
quests, fuzz, and the VM's quick save and load. A whole run should take about 25 minutes per build; that is an estimate, not
yet timed on the rig. A plan without a `pr` line runs only with `--pr`, `--run` or `--release`.

`bash tools/rig/assert.sh selftest` tests the gathering and the diff on made-up result files, with no game and no VM. It
covers every transition, each tolerance edge, the rerun and the gate's reasons.

## What goes on the rig

Only a DLL this repository's own GitHub builds made, never a file from anywhere else.

- **A pull request's build:** `build.yml` prints the sha256 of the DLL and PDB it built in its own log (`BUILD-HASH`).
  `runplan.sh` downloads the artifact and refuses it unless both files have exactly those hashes. Then it writes them to
  `$STAGE/builds/dll.lock`. Only the repository owner's own pull requests are fetched; one from anyone else, or from a
  fork, is refused.
- **A release:** `tools/rig/releases.lock` holds each release's zip, DLL and PDB hashes. It is reviewed like any change.
  Before it takes the rig, `runplan.sh` checks the stage's zip against that line and against GitHub's own digest of the
  release asset. It checks the PDB as well.
- `rigops.sh install` and `installdir` refuse any file whose sha256 is in neither lock. So a DLL put on the rig by hand,
  downloaded from a PR, attached to an issue or built anywhere else never goes on. A local build doesn't either: push the
  branch and let `build.yml` build it.

A new release becomes the restore point by its line in `releases.lock`, which `tools/promote.ps1` writes as it makes the
release (zip, DLL and PDB hashes); commit it in a PR once the release is published. Plans put back `latest`, the newest
release the file names, so until that PR is merged the rig keeps putting back the release before: nothing breaks in
between. `runplan.sh` fetches a release zip the stage lacks from the GitHub release itself and checks it against the lock
and GitHub's digest; the PDB is never published, so `promote.ps1` copies it into the stage, and a release with no PDB
there goes back without one (said in the summary).

## Which plans a change needs

`python3 tools/rig/pick-plans.py <old commit> <new commit>` says which plans to run for a change, why, and how long they take. It
goes by a record of what each plan ran of our code (`tools/rig/plan-runs/<plan>.txt`), not by a list kept by hand. It picks the
cheapest plans in which each changed line runs once, adds any plan the change itself adds or alters or that has its number
(`--pr <number>`), and names changed code no plan runs or no record knows. A line that ran is not a line that was checked: name a plan
that checks the change with `--also <plan>`. It is advice: whoever plans the run decides.

A record comes from a test build that notes which of our code runs, used for a plan that is run anyway. It is never a release, never the gate's build, and `package.ps1` refuses it:

1. Build it with clang-cl: `xmake f -p windows -a x64 -m releasedbg --toolchain=clang-cl --runmap=y -o build/runmap`, then `xmake build F4Multiplayer` (on a Mac `--toolchain=xwin`).
2. In both games, dev `runmap clear` as the plan begins and `runmap write <name>` as it ends. The file is `F4Multiplayer_runmap_<name>.txt` in the F4SE folder; `runmap` alone counts.
3. `python3 tools/rig/pick-plans.py record <plan> --dll <the DLL, its PDB beside it> --commit <its commit> --minutes <n> <both files>`.

`python3 tools/rig/pick-plans.py selftest` checks the choosing without a game.
