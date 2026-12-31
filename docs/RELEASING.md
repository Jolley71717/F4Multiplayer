# Releasing

Builds go to GitHub freely and to Nexus rarely, as settled versions in batches, when the maintainer
decides. Until 0.7.1 every Nexus upload was quarantined and needed a support email; 0.8.7, the first
without the dedicated server's `F4MPServer.exe` (that stays on GitHub), passed the scan on its own.

## Release candidates

A version is first published as a GitHub pre-release tagged `vX.Y.Z-rcN`. Players who want the fixes
early can run it and say whether it holds. In this order:

1. Write `dist/RELEASE-X.Y.Z-rcN.md` and commit it: the rc's commit carries its notes. For a new
   version's first rc, `set_version` in `xmake.lua` is bumped to X.Y.Z in the same commit. The notes
   become the release page, so they end with the line
   `[Code signing policy](https://github.com/Jolley71717/F4Multiplayer#code-signing-policy)` (SignPath
   Foundation's terms). `tools/package.ps1` refuses an rc whose notes lack it, and `tools/promote.ps1`
   refuses a release's `dist/RELEASE-X.Y.Z.md` without it.
2. Package that commit on GitHub, with the Package workflow (`.github/workflows/package.yml`, owner only):
   `gh workflow run package.yml -f ref=<commit> -f label=rcN` (or Actions > Package > Run workflow; it runs
   only from main, the default). The ref must be on `main`; a tag `vX.Y.Z-rcN` works too, and must then match
   the label and `set_version`. On GitHub's machines it compiles the menu movies in `ui/` from source, if there
   are any, with the pinned Flex compiler under the pinned Amazon Corretto (the pins are in
   `.github/scripts/vet.py`; hashes and signature are checked first), then runs
   `tools/package.ps1 -Label rcN` on that commit with no build cache, the zip and the unit tests on two machines
   side by side (`-Part`); the zip is handed out only after the tests have passed. The run's artifact
   `F4Multiplayer-X.Y.Z-rcN-<commit>` holds what `dist/out/` would; put it there:
   `gh run download <run id> -n F4Multiplayer-X.Y.Z-rcN-<commit> -D dist/out`. The soak and `promote.ps1`
   then work on exactly those files. The artifact is kept 90 days; the `.pdb` in it is needed for crash logs
   long after, so keep `dist/out/symbols/`. `-f trial=true` packages with any label and uncommitted notes, for
   trying the workflow out (`-AllowDirty`: the build calls itself `<commit>-dirty` and can't be promoted).

   `tools/package.ps1 -Label rcN` on this PC is the fallback and does the same. It refuses uncommitted
   changes to tracked files, notes that are not committed, and notes in `dist/` for a version newer than
   X.Y.Z-rcN (other than X.Y.Z's own, which are written alongside its rcs): those mean `set_version` was not
   bumped. It builds every target with Visual Studio 2022, runs the unit tests (and stops if one fails),
   checks that nothing in the zip names the machine or its user, and writes to `dist/out/`:
   - `F4Multiplayer-X.Y.Z-rcN.zip`, laid out like a Data folder;
   - `F4Multiplayer-X.Y.Z-rcN.manifest.txt`: the commit, the build label, the DLL's SHA-256;
   - `symbols/F4Multiplayer-X.Y.Z-rcN-<commit>.pdb`, for reading crash logs from exactly this build.
     It never goes on a release (it is full of build paths).

   The menu movies (`ui/<Name>/<Name>.as`) go into the zip's `Interface/F4Multiplayer/`, compiled from
   source: `-Movies <folder>` names the folder they were compiled into (the workflow does that); without it
   they are read from `dist/movies/`, where `tools/flash/build.ps1` builds them, and a movie git tracks
   is refused. With no `ui/`, there are none. The workflows clear the build dates mxmlc writes into a movie
   (its compile time and its Metadata date), so the same sources make the same bytes: the manifest's
   `movies_sha256` line can be checked against a `vet.yml` report on that commit. A movie built on this PC
   keeps its dates and hashes differently.

   The plugin's log then says `F4Multiplayer build rcN <commit>` near its top: that is how a log
   names the build it came from. An untracked file under `src`, `common`, `bot` or `tests` counts as
   uncommitted (xmake would compile it in). `-AllowDirty` packages uncommitted work for trying things
   out; such a build calls itself `<commit>-dirty` and can't be promoted, and with `-Label` it needs
   `-OutDir`, so it never replaces a real rc's zip in `dist/out/`.
3. Tag the commit the manifest names: `git tag vX.Y.Z-rcN <commit>`. The tag follows the artifact.
4. `gh release create vX.Y.Z-rcN dist/out/F4Multiplayer-X.Y.Z-rcN.zip --prerelease --title X.Y.Z-rcN
   --notes-file dist/RELEASE-X.Y.Z-rcN.md`.

A published release can't be changed (GitHub's release immutability, on since 2026-12-21, rcs included): its files and its tag
are fixed, and a tag name can't be used again. So check the zips before `gh release create`, give it every file in that one
command, and never `gh release upload` afterwards. An rc that turns out bad is followed by the next rcN, never replaced. The
notes can still be edited.

Gate for an rc, every time, on the packaged zip installed on both machines (not a plain build DLL):

1. the unit tests pass (`tools/package.ps1` runs them; `xmake build` builds them with everything else);
2. the standing set passes once on the rig in both directions (host to joiner and joiner to host): movement
   trace, Corvega combat with NPC tracing, terminals, loot and the safe, grenades, a friend's plain bullet and laser beam launched inert (the `trails` step), a workshop piece, the host's
   workbench shared with a take across a supply line, container loot, a door, an item dropped and picked up, a
   player downed and helped up, power armor in motion, the cell churn with a save reload, a VM restart and rejoin,
   fuzz on the host;
3. no new crash log on either machine during it;
4. on both machines, `Select-String -Path F4Multiplayer*.log -Pattern (Get-Content ~/.f4mp-private-patterns)`
   in `Documents\My Games\Fallout4\F4SE` finds nothing from this rc's sessions, and neither do
   `-Pattern '7656\d{13}'` nor an IP address other than 127.0.0.1.

`tools/rig/smoke.sh` is steps 2 to 4 with a verdict, in about 30 minutes: the standing set above, each number checked
against a threshold (movement lag and error, NPC tracks, health agreement, grenade counts, power armor, the safe,
reconnect, `perf`), the plugin log's new `[E]` lines and assertion text, the privacy scan of the new lines, and the crash
logs; its exit code is the number of failed checks. A check the rig could not make (the two machines' clocks could not
line a trace up: the VM's clock offset could not be read over ssh, or a clock was set between a reading and the trace) is
a rig fault, listed as RIG and never a failure of the mod: a soak
that made and passed that check in another round still passes, and one that never made it ends `VERDICT: RIG` with a
non-zero exit, to be run again. A set-up walk that never arrives, or a press seen never to reach the game's window, is a
rig fault the same way. Before each loop step a state guard (`tools/rig/state.sh`) checks both players: out of power
armor, up, nothing open, a normal camera, god mode on. It puts a wrong state right the way a player would (keys, the
pad's buttons, a friend's walk to help a downed player up) and lists each fix as HEAL; getting a player out of power armor
by the console, when no press does, is the one fix that is not a player's action, and it says so. A state only the mod
could have caused is never healed quietly: a player found down through god mode or dead, or an E that reached the game
and left a player in power armor, is a FAIL, and a message box found open is a WARN. A step that met a rig fault has its
results from that fault on set aside (listed as VOID with what they were), the guard runs again and the step runs once
more, so its checks are still made. A heal or a re-run never erases evidence of a failure of the mod: what the step
recorded before the fault stands, a clock fault sets nothing else aside, a check that fails in both attempts stays a
FAIL, and a PASS verdict names any failures it set aside. A press or a walk counts as the rig's only on a shown rig
cause (the press never reached the game, a menu was open, the other player stood in the way). A state the guard can't
put right, or a rig fault in both attempts, is a RIGFAULT: those checks were not made, and the run ends `VERDICT: RIG`,
never PASS. Three more things are the rig's and are listed as RIG, never FAIL, each kept narrow so
that it can't hide a fault of the mod. A step's own set-up that could not be made is the step not run, not the step
failed. The step says so itself where it checks it (`setup_fault`, `rig_setup`), never by the check's name, and only for
one game's own state after a console command or the rig's input: an ini value, a console stage or placement read back in
the game it was typed in, an item given, a walk, an aim. What the mod carried to the other game (the friend's stand-in, a
copy of a built piece, a shared quest stage, a rejoin, the mod's own counters) is a check named "precondition:" and a
FAIL; in `hits.sh` a shooter none of whose shots reached a copy in the whole run, while the runners' own shots landed,
has its "shot reaches" set-up faults made FAILs again. A check that read a dev command its game took and gave no answer
to (`rig fault (channel)`, with the command) was not made: only a check that read that very command, within 35 s. The
command is never sent twice, a game that can't be reached at all is not this (it may have crashed), and a check of the
other game, or one made after the game answered again, is a FAIL. The crash logs, the plugin log's errors and assertion
text, the privacy scan and a hang in the mod's code are never taken as the rig's, and neither a hang nor a step's re-run
sets them aside; a game that crashed, or that hung in a way not known to be the rig's, has its channel faults turned back
into FAILs. And a game the plugin's hang watch logged as standing still has the failures of the checks that read that
game while it stood still set aside as `rig fault (hang)` only when nothing of the mod is in what the watch logged and the
watch says it read the main thread's stack to its base (it copies at most 64 KB of it and logs how much it read; a plugin
from before it said that is taken as not), with fewer return addresses than the most it logs, a known place, every
busy thread's stack read to its base too, and the hang's lines whole (down to its last line, so not read while being
written). A check of the other game, or one that made no dev call of its own (a log or file
check recorded right after a check of the hung game is one), stays a FAIL. Even
then a hang the mod causes from a thread that isn't busy (a lock of the mod's the main thread waits on) leaves nothing of
the mod on that stack, which is why a set-aside hang makes the run `VERDICT: RIG` and names its checks to be run again,
never a PASS. The main thread in the mod's code is a FAIL; the mod elsewhere on the stack, or a stack that can't be
judged, is a WARN, and the failures stand. A FAIL that follows a set-up fault in the same section stays a FAIL, and the
summary says it may follow from the set-up. So a FAIL is the mod's.
The steps for what players do together (bench, loot, doors, drops,
downed) walk the players with the dev channel's virtual pad (the walking is real movement, never a position set) and press
its buttons for the takes, the door and the Pip-Boy; entering workshop mode, building and dropping an item use dev commands
(`workshop enter`, `storage build`, `dropitem`), not a player's keys; the console only
places them at Sanctuary (Concord for the loot), stocks the items, makes Sanctuary and Abernathy Farm the host's for
the supply line, and injects the damage that downs a player. Each asserts the two games agree: the workbench counts
after each build (nothing taken twice), the container's copy after a take, the door's state, the drop listed and placed
for the other player and gone from both once taken, and the downed player helped up with the rules' health, a normal
camera and a working Pip-Boy. The bench step needs `bSharedStorage = true` (the default) in the host's `F4Multiplayer.ini` (back the
ini and the session files up with `backup.sh` first: the containers of a settlement the host owns stay its storage in
the session file); without it, it fails saying so. The questactors step (a shared quest's created creatures paired
across games: Gun Run's mirelurks at Salem, then a silent quest's, both scenes reached by console placement and walked
into) needs `sQuests = safe` there too, and fails saying so without it. The deathdrop step, once a run after the loop,
kills up to two of Diamond City's guards with the console in the game that runs them, for the rest of the run. `tools/rig/hits.sh` is the health check: both players shoot the
same NPCs, and the two games' health must agree, never rise, and survive a pause menu. Both need the rig held
(`tools/rig/guard.sh`) and leave no test-placed workshop pieces in the save (`tools/rig/cleanup.sh`).
`tools/rig/backup.sh` saves and restores the ini and session files on both machines. Nothing about a person or a
machine is in the repository: the rig's own folder holds `rig.conf` (see `tools/rig/env.sh`).

A rig run lost a VM save twice in a week: a fast-travel autosave, then the game's timed autosave (made when the Pip-Boy
opens once `fAutosaveEveryXMins` has passed), took the Autosave slot of an older save, and no copy existed. So
`backup.sh save` also copies the slots the game writes on its own, every `Autosave*` and `Quicksave*` (.fos and .f4se)
in each machine's Saves folder (`HOST_SAVES`, `VM_SAVES` in `env.sh`), with a hash list, and lists every save there by
name, size and time (all of them, since a slot's rotation deletes the oldest). `backup.sh check` names each save that is
new, changed or missing against that list; a changed or missing save is a failure the run reports. `backup.sh restore`
puts back the VM's missing or changed slot files and moves any new VM autosave into `C:\F4MP\rig-<name>-saves` on the
VM; it never deletes a save. The host's Saves folder is the user's own: the rig only copies from it and reports what
differs there, and never writes, moves or deletes anything in it. `bash tools/rig/backup.sh selftest` checks the
comparison with no game.

Every run also turns the game's own autosaves off in both games' memory, right after each game is up and before any
menu opens: `fAutosaveEveryXMins:SaveGame` to 99999 and `bSaveOnTravel`, `bSaveOnWait`, `bSaveOnRest` and
`bSaveOnPause` (`[MAIN]`) to 0, by console `setini` (`rig_autosave_off` in `env.sh`; each is sent by its bare name
too, since the game's Prefs collection keys `bSaveOnTravel` with no section). Nothing is written to an ini file. The
start helpers do it, so no script has to remember: `rig_start` (`guard.sh`) at the start of `smoke.sh`, `hits.sh`,
`trace.sh run` and `cleanup.sh run`; `repro/lib.sh` as a repro script sources it (`repro_autosave_off`); and
`steps.sh` after each restart or `rig.sh join` (`_autosave_off_after`). A setting the dev channel refuses stops the
run (a set-up fault inside a step, VOID for a repro). The dev channel reads no ini setting back; the plugin logs the
`bSaveOnTravel` it reads at each teleport ("Save: the game's travel autosave setting is ..."), and `backup.sh check`
is the proof. That line matters: the plugin itself asks for an autosave after a teleport, a console `coc` included,
while it reads that setting as on (`src/game/AutoSave.cpp`). Fast travel and load-door steps stay off the rig until a run proves that no save changes: a console
`setini` of `bSaveOnTravel:MAIN` did not stop the fast-travel autosave on the VM.

The bug repros in `tools/rig/repro` (one script a bug, ending in `REPRO: YES`, `NO` or `VOID`) share
`tools/rig/repro/lib.sh`, which ends a run that is testing nothing as VOID (never a pass, exit 2) instead of letting it
hold the rig for minutes. `scene_live <label> <seconds> <check...>` is the scene gate: the run names what must happen
early for it to mean anything (an NPC in combat with the friend's stand-in, the friend hit, the player's cell changed
after a door), and when the check has not succeeded in time the run ends at once, saying which precondition failed,
with the last 20 lines of both games' plugin logs. `idle_watch <regex> <seconds>` is an opt-in watchdog: when no line
matching the regex comes into either game's plugin log for that long, the run ends as VOID (stalled), with the same
tails (`idle_watch off` before a stretch that is meant to be quiet). Every run has a time cap (`run_cap <seconds>`,
an hour by default; a script that runs longer sets its own, about twice its longest good run; an exported
`REPRO_CAP` wins over both), VOID past it. `on_end <command...>` names an end step (god mode off, a log level
back, a spawned NPC removed); end steps run once however the run ends, a walk left going is stopped, and rig.lock is
never touched, so its holder frees it as after any run. A script uses `on_end` rather than a trap of its own. Examples:
`friend-map.sh` (the interior's cell change), `standin-settler-lines.sh` (the raider fighting the stand-in) and
`nuka-ant-swarm.sh` (the idle watch). `bash tools/rig/repro/watch-selftest.sh` tests all of it against fake logs,
with no game and no VM.

Before the rig run, `tools/addrcheck.ps1` (Windows PowerShell, read-only, the game is not started) resolves every
Address Library ID the plugin names against the installed `version-1-11-240-0.bin` and checks the game code the
plugin relies on by hand (the call from Main::Run into the message loop, the engine's message pump the frame
check looks for, the save anchor, the HUD menu's update slot). A FAILED line means the game or the Address
Library changed, or an ID in `src/` is wrong: look at it before going further.

## Promotion to the release

The release is the rc that held, not a new build. How long the rc is tested depends on the release:

- A **patch release** (`X.Y.Z` with Z above 0: fixes only, the same protocol and session layout as the release before
  it) is promoted on its gate alone. The gate already runs the end steps (the VM's restart and rejoin, fuzz, the
  cleanup and the end checks), so a passing gate on the rc's zip is its verdict, written as below with `run=gate`.
- A **minor or major release** (new features, a new protocol or session layout) gets the gate on the rc's zip and, once, every
  rig plan for what the release changes. A plan may have run on an earlier build when nothing it touches has changed since.
- **After a change to an rc**, the next rc gets the gate again and the plans for what the change touches, not the rest. A change
  to what everything shares (the protocol, the server, the session file) counts as touching all of it.
- **What depends on timing** (threads, loading, joining as something happens) is not proven by one good run. It gets a test
  that forces the order, or a plan that repeats just that.

The maintainer decided this on 2026-12-23: what a change didn't touch is confirmed once. Before that a minor release got a
second full round, and until 2026-12-21 a 90-minute soak. A long run is not the proof that a release works. The
long soaks caught real bugs only in 0.8.8, 0.10.0 and 0.14.0; since they became rounds of the gate they found nothing that the gate had not already found.

The certainty comes from the unit tests and the TLA+ models (`specs/tla`). A bug that a rig run or a player finds means
one of them was missing: its fix comes with the unit test or the model that would have caught it, and the pull request
names it. Example: 0.33.0-rc1's gate found a stand-in stuck climbing into power armor, and #1087 came with a test of the
state it hung in.

- Which number to raise: a change to the wire protocol or to the session file's layout is always a **minor** (or
  major) version. Players join each other when their major.minor is the same, whatever the patch, so a patch release
  must never change either: if `main` holds such a change, the next release is X.Y.0 (a fix that can't wait
  goes out from a short-lived branch off the last tag). The release bumps `set_version` and `F4MP_VERSION` in `xmake.lua` together (a test checks they
  match); there is no protocol number to raise.

A second round of the gate's loop is still there for a look at timing or memory. It runs on the rc's zip:
`SMOKE_ZIP=dist/out/F4Multiplayer-X.Y.Z-rcN.zip tools/rig/smoke.sh --soak 20`. `--soak` takes minutes and starts rounds
until they are up, and a round takes 25 to 40 minutes, so 20 gives one whole round. A round is the whole standing set's
loop (movement through the cell churn, every step with its checks, both directions where a step has two). Then come the
end steps once: the VM's game is restarted and rejoins, fuzz, the cleanup of test pieces, and the end checks of the
crash logs, the plugin logs' new errors and the privacy scan. A failure names its round. The memory's growth from the first combat to each
churn's end (the host's working set, the VM game's private bytes: Windows trims the VM's working set) is printed and warned on, not failed. The soak used to be cell churn alone (and before 0.11.0 a 3-hour loop
that asserted only that both games were alive), then 90 minutes of rounds until 0.33.0. When it
exits 0 with no crash on either machine, it held.

When the gate and the plans above have passed and no report against the rc points at a regression, the verdict goes in
`dist/out/soak-verdict.txt` (the name is from the days of the soak):

```
commit=<the rc's commit, as in its manifest>
dll_sha256=<the SHA-256 of the DLL the gate ran on>
verdict=PASS
```

(other lines, such as the start, the end, the run's output folder and crash logs, are kept but not read). Then:

1. `tools/promote.ps1 -Rc vX.Y.Z-rcN`. It refuses unless the rc's zip matches its manifest, the tag
   `vX.Y.Z-rcN` is the manifest's commit, the rc was not packaged with `-AllowDirty`, and the verdict
   is a PASS for that commit and that DLL. It writes `F4Multiplayer-X.Y.Z.zip` (and `-nexus.zip`,
   without the dedicated server) holding the rc's files byte for byte, but for the About page's notes
   (`release-notes.md`, the rc's own in the rc), which become `dist/RELEASE-X.Y.Z.md`: write those notes
   first, it refuses without them. Then their manifest and the
   `.pdb` under the release's name. Only `promote.ps1` makes a release zip; skipping the test that the
   release's kind needs (the gate for a patch, the gate and its plans otherwise) means publishing by hand, as a
   deliberate and visible choice.
2. Run the commands it prints: tag the rc's commit `vX.Y.Z`, push the tag, and create the GitHub
   release with `dist/RELEASE-X.Y.Z.md` as the notes (say there that the build is identical to rcN:
   its log still names `rcN`). Both zips go on the release. Commit those notes to the branch afterwards,
   and fast-forward `main`.
3. Nexus, only when the maintainer decides: write the changelog in `dist/NEXUS-X.Y.Z.txt` (one line per
   entry) and merge it to `main`, or leave it out for no changelog. The workflow reads it from `main` first and
   from the tag only when `main` doesn't have it, so a changelog corrected after the rc still counts. Then
   `gh workflow run nexus-upload.yml -f tag=vX.Y.Z` (or Actions > Upload to Nexus > Run workflow).
   The workflow takes `F4Multiplayer-X.Y.Z-nexus.zip` from the GitHub release, refuses one holding
   `F4MPServer.exe`, and uploads it as the new version of the main file through Nexus's own
   `Nexus-Mods/upload-action`: the old version archived, the mod's version set to match. It needs the
   repository secret `NEXUSMODS_API_KEY`, the maintainer's personal API key from
   https://www.nexusmods.com/settings/api-keys. Nexus still scans the upload before it can be downloaded.

## Closing shipped issues

A GitHub issue closes when its fix has shipped in a final release (`vX.Y.Z`, never an rc), not when the fix
merges. `tools/close-shipped-issues.ps1 -Tag vX.Y.Z` does it (a dry run; `-Apply` comments and closes):

- A fix PR is a merged PR whose title or body says "Fix for", "Fixes", "Fixed", "Closes" or "Resolves" and then
  `#N`. A bare mention is not a fix.
- An open issue is closed when a fix PR's merge commit is an ancestor of the tag and no fix PR for it is still
  open. A PR merged into another branch counts once main, and so the tag, holds it. An issue whose fix shipped in an
  earlier final tag but is still open is closed too, naming the first final tag that holds it.
- The comment names the version ("Fixed in X.Y.Z (GitHub and Nexus). Please update, and reopen this or file a new
  report if it still happens.") and the issue closes as completed. The text is `$CommentTemplate` at the top of the
  script. The run ends with a summary of what it closed and what it skipped, and why.

`tools/promote.ps1` runs it with `-Apply` at its end, but only once the GitHub release exists; it prints the commands
that publish the release, so run `tools\close-shipped-issues.ps1 -Tag vX.Y.Z -Apply` after them if promote warned that
the release was not published yet. `-NoIssueClose` skips the step; a failure in it only warns.

So PRs should link their issue with "Fix for #N". GitHub does not auto-close on that wording, so the issue stays open
until the release ships. "Fixes #N" (and "Closes", "Resolves") closes the issue at the merge into main, which is too
early.

## One branch

Everything goes to `main`, changes to the protocol (`common/Protocol.h`) and the session file (`common/SessionFile.h`)
included. A release that holds one is a minor version (above). The `next-1.0` branch that held them is retired since
2026-12-21: nothing is merged into it, and it holds nothing `main` lacks.

## Notes for testers (put in every rc's notes)

(After these, every rc's and release's notes end with the code signing policy line, step 1 above.)

- Install a crash logger (Buffout 4 or Addictol) before testing, or a crash leaves nothing to read.
- Report with the plugin log (`Documents\My Games\Fallout4\F4SE\F4Multiplayer.log`, or
  `F4Multiplayer.1.log` if you restarted the game since) and the crash log; the first lines of the
  plugin log name the build. The plugin log names players as `player N` and leaves Steam ids and
  addresses out; crash logs and screenshots can still hold names.
