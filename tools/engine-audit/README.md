# Engine audit

Checks, in the game's own code, every engine address the plugin's source names. It is the check of "what we believe
the game does" that unit tests can't make and a rig run makes only for what it happens to touch.

It runs on a maintainer's PC with the game installed, never in CI: the game's executable is not ours to upload.

## What it checks

For every `REL::ID` in `src/` and `common/`:

- that the Address Library has it, and, for code, that it is a function's start (the executable's unwind table), not
  the middle of one;
- that a `+XXXXXX` in the comment beside it is where the Address Library puts it;
- for a function: its parameter count, each vtable it sits in (class and slot, from the executable's RTTI), what it
  calls (by Address Library ID), the text it uses and how many places call it;
- for data: whether it is a vtable, and of which class.

And every hook site: an offset constant (`constexpr ... NAME = 0x..`) that lands on a call or a jump inside a function
named in the same file, or a `NAME.address() + 0x..`: the instruction there, what it calls, and whether that matches
the `+XXXXXX` in the offset's comment.

## Output

In `-Out` (default `%USERPROFILE%\tools\engine-audit-out`):

- `facts.txt`: one block per ID: where it is, what the source says of it, what the game's code shows. Deterministic,
  so a diff between two runs shows what moved: after a game update (run it with the new Address Library), or after a
  source change. Kept locally, not committed (it names the game's internals, nothing secret, but it belongs with the
  game, not the repository).
- `flags.txt`: what looks wrong (an ID missing from the library, an ID inside a function, a comment's address that
  disagrees). The run exits 1 when it lists anything.
- `decomp/<id>.c`: each function the source names, decompiled, for reading next to the comment that describes it.
  This is the game's code: read it, never copy it into the repository.

## Running it

Needs Ghidra 12.2 and JDK 25 (Ghidra's own requirement), both portable, in `%USERPROFILE%\tools`:

```powershell
powershell -ExecutionPolicy Bypass -File tools/engine-audit/run.ps1 -Repo C:\path\to\a\checkout
```

The first run imports `Fallout4.exe` into a Ghidra project (a few minutes, no auto-analysis); later runs open it
read-only. Options: `-Ghidra`, `-Jdk`, `-Project`, `-Game`, `-Out`.

Two Windows traps it works around: Ghidra's `analyzeHeadless.bat` fails on a path with parentheses
(`Program Files (x86)`), so the game's files are passed by their 8.3 short names; and an app that redirects `%APPDATA%`
breaks Ghidra's OSGi cache, so set `application.settingsdir`, `application.cachedir` and `java.io.tmpdir` to a folder
of your own in Ghidra's `support/launch.properties`.

## What it can't check

Whether a function does what its comment says. The facts file puts each comment beside the function's calls, text and
callers, and `decomp/` holds its code, so that question is one read per function, made once and again only for what a
later run's diff shows changed.
