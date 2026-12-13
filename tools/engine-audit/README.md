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

## The full analysis, and asking it

The audit's project has no analysis (it only needs the functions the source names). For questions about the rest of the
game there is a second project with Ghidra's full auto-analysis: every function, cross-reference, the RTTI's classes.
It is made once per game version (hours: on an 8-core PC give it every thread and ~22 GB, `GHIDRA_MAXMEM=22G` and
`-max-cpu 16`), into `%USERPROFILE%\tools\ghidra-full\fo4full`:

```powershell
analyzeHeadless.bat %USERPROFILE%\tools\ghidra-full fo4full -import <Fallout4.exe by its 8.3 path> -analysisTimeoutPerFile 86400 -max-cpu 16
```

Then, once, names from what is already known (`NameGame.java`: CommonLibF4's ID tables and `decltype(&Class::Func)`
uses, its vtables, and the plugin's own constants, each with the comment beside it, so the game's code shows what the
plugin believes it does):

```powershell
powershell -ExecutionPolicy Bypass -File tools/engine-audit/ask.ps1 -Name
```

And any question, answered from it (`Ask.java`; a target is `+RVA`, `ID:<id>`, `0x<address>` or a symbol's name):

```powershell
powershell -ExecutionPolicy Bypass -File tools/engine-audit/ask.ps1 who ID:2200873             # every reference to it, with its function
powershell -ExecutionPolicy Bypass -File tools/engine-audit/ask.ps1 text SwitchFromPowerArmor  # each string holding it, and who uses it
powershell -ExecutionPolicy Bypass -File tools/engine-audit/ask.ps1 calls +98BE40              # what the function calls, in order
powershell -ExecutionPolicy Bypass -File tools/engine-audit/ask.ps1 dec +98BE40                # the function, decompiled
powershell -ExecutionPolicy Bypass -File tools/engine-audit/ask.ps1 fn Actor_AddPerk           # name, size, signature, callers, our comment
```

Before a hook or an engine call goes in, ask what the game itself does there: who else calls the function, who sets
and who clears what it touches. That is the question that found #922's cause (the exit's lock was put on the frame and
let go of from the furniture the actor occupies) in one read, after rig runs had only shown its effect.

## The whole game as text

Each `ask.ps1` question opens the project (about a minute). For searching, `DumpAll.java` writes the analyzed game
out once, on every thread, to a folder of its own (`%USERPROFILE%\tools\fo4-text`):

- `decomp/XXXX.c`: every function decompiled, by 64 KB of address, each headed `// +RVA (ID n) name`;
- `functions.tsv` (RVA, ID, name, size, the plugin's comment), `refs.tsv` (every call, jump, read, write and pointer,
  with the function it is in), `strings.tsv` (each string and the functions using it), `vtables.tsv` (each class's
  slots).

```powershell
analyzeHeadless.bat %USERPROFILE%\tools\ghidra-full fo4full -process Fallout4.exe -noanalysis -readOnly -max-cpu 16 -scriptPath tools\engine-audit -postScript DumpAll.java <Address Library .bin by its 8.3 path> %USERPROFILE%\tools\fo4-text
```

Then any question is a search: `rg "\t2D1B40\t" refs.tsv` (what reaches it), `rg "SwitchFromPowerArmor" strings.tsv`,
`rg -n "\+0x108\)" decomp` (every read of a node's flags). It is the game's code: it stays on this PC.

## What it can't check

Whether a function does what its comment says. The facts file puts each comment beside the function's calls, text and
callers, and `decomp/` holds its code, so that question is one read per function, made once and again only for what a
later run's diff shows changed.
