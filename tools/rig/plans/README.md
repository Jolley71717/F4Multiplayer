# Rig test plans

A pull request's rig test, written once so it runs again on the rig with nobody at the keyboard:

```bash
bash tools/rig/runplan.sh 917                 # tools/rig/plans/917.plan, with PR 917's CI build
bash tools/rig/runplan.sh 917 --build         # start build.yml for the PR's head first if it has no build yet
bash tools/rig/runplan.sh --check tools/rig/plans/*.plan   # read the plans and say what each would do; touches nothing
bash tools/rig/runplan.sh selftest            # the log checks on made-up logs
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
| `pr <n>` | the build: the newest successful `build.yml` run of that PR's head commit. `runplan.sh <plan> --pr <m>` runs the plan on PR m's build instead (a batch PR that merges several fixes). Only the repository owner's own PRs: one opened by anyone else, or from a fork, is refused |
| `cell <cell>` | where both games are loaded and joined (default `SanctuaryExt`) |
| `restore <version>` | the release put back afterwards: `latest` (the default) is the newest release in `releases.lock` |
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
| `walk <who> <x> <y> [speed] [radius] [timeout] [soft]` | real movement with `walkto.sh`. If it gets stuck, it takes a 500-unit side step and tries again, twice. Never arriving stops the step (RIG); with `soft` it is a WARN and the step goes on from where the player stopped |
| `walkrel <who> <from> <distance> <bearing> [radius] [soft]` | the same, to a point that far from `<from>`'s player. Bearing 0 is +y, 90 is +x |
| `wait <seconds>` | waits |
| `waitfor <who> <regex> <seconds>` | waits for a new line matching the regex. Each `waitfor` looks past the line the last one found. Never coming is a FAIL and stops the step |
| `window <who> after <regex>` | narrows that game's window to the lines after the first match. `window <who> reset` widens it again |
| `coc <who> <cell>` | the console's `coc`, then waits until that game is in the game again |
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
| `expect reply <re>` | the last `dc` reply matches |
| `expect exit <n>` | the last `run` ended with that code |

Every log check fails on an empty window. A check that read nothing never passes. A failed log check is the mod's (FAIL) and
keeps the log lines that show why. The summary prints them for the first three failures; the rest are in `ctx/` in the run
folder. A dev command that got no answer is the rig's (RIG), as everywhere in `assert.sh`.

To prove which engine functions ran, how often and in what order, a plan turns the engine trace on, runs its scene, dumps
it and checks its lines (`dc host enginetrace dump`, then `expect host has 'EngineTrace: <probe> on calls=[1-9]'`), or
asks the order outright (`dc host enginetrace order <a> <b> same`, then `expect reply 'verdict=pass'`, which needs rows to judge and
none dropped or lost: `clear` right before the scene, `off` before asking). The probes, the
command and a whole example step are in [docs/ENGINE-TRACE.md](../../../docs/ENGINE-TRACE.md#in-a-rig-plan).

Known traps:

- Some `net status` counters print only once the friend has moved this session.
- A repro script's own `REPRO:` verdict can disagree with its lines. Check the lines, not the verdict.
- The host's Saves folder is the player's own: a plan never saves on the host.
- An NPC made at runtime (dev `spawn`, `spawnenemies`) has another reference in each game. Name the friend's copy with the dev
  commands, not the `Spawns: sharing` log line (written only for a session's first spawns): `set SPAWN host 'spawnof $NPC'
  'spawn=([0-9A-F]{8})'`, then `set COPY vm 'copyof $SPAWN' 'ref=([0-9A-F]{8})'` (docs/DEV-CHANNEL.md). Only a hostile spawn is
  shared; a calm one has no copy. A placed NPC has the same id in both games and needs neither.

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
