# Agent Instructions

## Project rules (every agent, every tool)

These are the maintainer's standing wishes. They hold for Claude Code, Codex, cloud sessions, API harnesses and
subagents alike, and a task brief can narrow them but never loosen them. When a task seems to need breaking one, stop
and ask.

### Changes and merges

- Work on a branch, open a pull request against `main`, never push to `main` directly. A PR that is reviewed (below)
  and tested may be merged without asking the maintainer: keep things moving. Releases still follow the rc-and-test
  rule below.
- Every PR gets a code review at its current head before it merges: a PR comment starting "Code review at <sha>" and
  the `reviewed` label. New commits remove the label (`.github/workflows/review-label.yml`); review again.
- Every outside PR, and every `needs-vetting` PR, merges only with `vetted` at its head and a "Vetted at `<that head>`"
  comment from the label workflow (CONTRIBUTING.md, "Binaries and new dependencies"). Only the "Trusted: report" job's
  summary of a vet counts; the untrusted jobs' summaries can say anything. An outside PR's code is never built or run
  on the maintainer's PC or the rig before it is vetted and reviewed, and never with `build.yml`.
- Merge locally (`git merge --no-ff origin/<branch>`, then push `main`), not with `gh pr merge`.
- Say how a change was tested. "Not tested in a game" is a fine answer when it's true; never imply a game test that
  didn't happen.
- A fresh worktree needs `git submodule update --init --recursive` before it builds.
- Whoever makes a git worktree removes it once its branch is merged (`git worktree remove <path>`, then
  `git branch -d <branch>`). Each holds a ~2 GB build; leftovers once filled 112 GB. Never remove one with
  uncommitted changes, untracked source files or unmerged commits: report it instead.

### Testing

- Cheapest proof first: read the game's code, then a unit test or a model, then the fast lane (docs/FASTLANE.md, one real
  game), and two real games only when it matters what the other player sees (docs/TWO-PLAYER-TESTING.md).
- Test once, by impact. What a change didn't touch gets no test of its own, a small change gets one test of that part, a
  new feature is played once in a real game. Changed code that could lose gear, hurt a save, leave a player stuck or crash
  the game is always proven once.
- A test that fails through its own fault is mended or dropped, never run again until it passes. A fault of timing gets a
  test that forces the order, not many repeats.
- Settlement pieces are placed through the real build menu, and quests that turn on a conversation are proven by playing it.

### Releases (docs/RELEASING.md)

- A GitHub pre-release `vX.Y.Z-rcN` first, then the test docs/RELEASING.md sets for that rc's zip (the zip's DLL, not
  a rebuild): the gate, and for a minor or major release each rig plan for what it changes, once. Then
  `tools/promote.ps1 -Rc vX.Y.Z-rcN`. Never publish a release whose rc hasn't passed that test.
- Release notes go to the maintainer before anything is published. Notes are for players: no issue-tracker ids or
  internal tooling.
- Every release whose rc passed its test goes to GitHub and Nexus both, without waiting for the maintainer's go. Nexus
  uploads only through `gh workflow run nexus-upload.yml -f tag=vX.Y.Z`, never by hand, right after the GitHub
  release. The Nexus zip never holds `F4MPServer.exe`.

### Secrets, privacy and other people

- Never read, print, log, store or ask for a secret: `NEXUSMODS_API_KEY` (a repository secret the maintainer sets),
  `APISWARM_API_KEY`, tokens, passwords.
- No real names, handles, emails, Windows usernames, Steam ids or IP addresses in commits, PRs, comments, logs or
  docs. Players in logs are `player N`.
- Never post, reply or message anyone (Nexus, GitHub issues of other projects, Discord, email) on the maintainer's
  behalf without their approval of that exact text.
- Never copy code, assets or data from a project without a GPL-compatible license. In particular, never use anything
  from Commonwealth Online (no license): comparing features is fine, reading its code to reuse is not.
- Never permanently delete the maintainer's own files outside the repo, and never change system or security settings.

### The test rig (host PC and the Hyper-V VM)

- Only a DLL this repository's own GitHub builds made goes on the rig. That means a `build.yml` build of one of the
  maintainer's own pull requests, or a release in `tools/rig/releases.lock`. Never a file from anywhere else: not one
  uploaded or attached by someone, not a local build, not a DLL from an outside PR, even a vetted one. To test an outside
  PR on the rig, the maintainer opens it as a pull request of their own first. `tools/rig/runplan.sh` and `rigops.sh`
  check each DLL's sha256 against the hashes its build printed or `releases.lock`, and refuse any other.
- One user at a time: take and free `rig.lock`. Back up the ini and session files first and restore them byte for
  byte after; put main's build back on both machines.
- Exercise real movement. Never teleport or inject movement to make a test pass. Console placement to reach a scene
  is fine if the report says so; injecting the host's gunfire or grenades for combat tests is fine.
- Don't steer the game by screenshots (too slow and unreliable); script input and read the plugin log.
- Never run two traces or soaks at once on the same machines.

### Engine work

- Read what the game does in its own code before writing or changing a hook, an engine call, a struct offset or a
  workaround, and cite `+RVA` and the Address Library ID in comments and PRs (tools/engine-audit/README.md says how to get
  the decompiled text; it never goes in the repo or anywhere public).
- A fix that maps a game structure CommonLibF4 lacks also adds it to `tools/engine-audit/types/F4MPTypes.h` (rules in
  its header), so the typed decompile grows where the plugin works.

### Cost and scale

- Use a top model for the work here: Claude Opus, or the model of that class from another maker (OpenAI's GPT, Google's
  Gemini and so on). Small, cheap models get the game's engine wrong too often.
- One piece of work at a time: written, reviewed, tested and merged before the next one starts. One agent, not a fleet,
  unless the maintainer asks for more.

### Product constraints

- Fallout 4 only (no Fallout 76), played over Steam (not a VPN). No Vortex-specific features. The project is GPL.

### New bugs and requests go on the tracker

- Every new bug, crash or feature request, wherever it comes from (a player's Nexus or GitHub report, a rig run, a
  review, something noticed in passing), gets an issue on the maintainer's tracker (labelled with its source, for example
  `nexus-0.10.0`) the moment it is found, not at the end of the task.
- Then put it on the maintainer's tracker: set its tracker stage (0 Queued) and sync both the private tracker and the
  public status site, and move the stage as the work moves (looked into, PR, reviewed, rig-tested, merged, rc,
  shipped). The maintainer follows the work there.
- An agent that can't reach the tracker (a cloud session) lists the new bugs in its PR or hand-off so they get filed.
- Close or update the matching item when work lands; a GitHub issue that a fix covers gets a comment and is closed.

### Reporting

- Status updates are short: 2-4 lines, plain words, no tables or internals unless asked.

## Non-Interactive Shell Commands

**ALWAYS use non-interactive flags** with file operations to avoid hanging on confirmation prompts.

Shell commands like `cp`, `mv`, and `rm` may be aliased to include `-i` (interactive) mode on some systems, causing the agent to hang indefinitely waiting for y/n input.

**Use these forms instead:**
```bash
# Force overwrite without prompting
cp -f source dest           # NOT: cp source dest
mv -f source dest           # NOT: mv source dest
rm -f file                  # NOT: rm file

# For recursive operations
rm -rf directory            # NOT: rm -r directory
cp -rf source dest          # NOT: cp -r source dest
```

**Other commands that may prompt:**
- `scp` - use `-o BatchMode=yes` for non-interactive
- `ssh` - use `-o BatchMode=yes` to fail instead of prompting
- `apt-get` - use `-y` flag
- `brew` - use `HOMEBREW_NO_AUTO_UPDATE=1` env var
