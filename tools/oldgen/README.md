# Old-gen address matcher

Sorts the engine addresses the plugin uses into: already known on Fallout 4 1.10.163, matched by this tool, and left to
reverse by hand. The result and what it means are in [docs/OLDGEN.md](../../docs/OLDGEN.md).

## Running it

You need your own copies of both games' `Fallout4.exe` and their Address Library files. None of them belongs in this
repository. The Steam 1.10.163 exe has its code encrypted by Steam's wrapper, and the tool needs a copy with the code
decoded; there is no tool for that here, and it says so if given the wrapped one.

Build the plugin first (the tool reads which CommonLibF4 IDs the DLL holds), then:

```powershell
powershell -ExecutionPolicy Bypass -File tools/oldgen/run.ps1 -OldExe <decoded 1.10.163 exe> -OldBin <version-1-10-163-0.bin>
```

It takes under a minute and writes `map.tsv`, `sites.tsv`, `slots.tsv` and `report.txt` to `%TEMP%\f4mp-oldgen`. They
hold IDs, offsets, names and counts, nothing of either game.

## Files

| file | what |
|---|---|
| `Pe.cs` | reads an exe: sections, functions, a small x64 decoder |
| `Match.cs` | the inventory of IDs, the two matching methods, the accuracy figures |
| `sites.tsv` | input: the plugin's hook and patch sites. Add a row with each new hook |
| `slots.tsv` | input: the vtable slots the plugin uses by number |
| `map.tsv`, `sites-found.tsv`, `slots-found.tsv` | a snapshot of the result |
| `read.tsv` | the addresses someone read in both games' code and found to do the same |
| `combat.tsv` | what shared enemies and combat between players use of the engine, by source file, and what of it was read |
| `vtables.pl` | writes every virtual table of an exe as text, from its RTTI (run on both games, it pairs functions by class and slot) |

## How it matches

1. **Signatures.** A function's bytes with branch targets and RIP-relative displacements blanked: the whole function,
   its first instructions, or runs of instructions inside it, found once only in the old exe.
2. **Call graph.** Starting from those, from IDs both Address Libraries share, from strings one function uses and from
   RTTI vtables: what a matched pair calls, takes the address of and is called by, aligned in order, round after round.
3. **Globals and sites** are read off the aligned instructions of matched functions.

`map.tsv`'s `how` column says why each was matched. A match is a candidate: read the old function before using it.
