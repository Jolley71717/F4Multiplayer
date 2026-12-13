# Old-gen (Fallout 4 1.10.163) support: scope

State on this branch, December 2026. The mod does **not** run on old-gen: `Startup` still refuses any game but 1.11.240
with its box and log line. Nothing here was tested in a game, on either version.

## What the branch holds

- The groundwork of draft PR #228, re-applied onto current `main`: CommonLibF4 from the Dear-Modding fork (one DLL, one
  Address Library number per runtime), `Runtime::Feature` (a part turns itself off, with one log line, on a game it has
  no addresses for), and a frame thread for old F4SE, which has no permanent task.
- `tools/oldgen`, a matcher that maps the plugin's addresses from 1.11.240 to 1.10.163, and a snapshot of its result
  (`map.tsv`, `sites-found.tsv`, `slots-found.tsv`).

**Not done:** the matched numbers are not written into the source. Only the IDs PR #228 converted have an old-gen slot;
218 of the 290 `REL::ID`s in `src` still have one number.

## Addresses

613 Address Library IDs are in play: 329 named in the plugin's source, 29 vtables it names, and 255 of CommonLibF4's
found in the built DLL.

| | (a) already known | (b) matched by the tool | (c) by hand | total |
|---|---|---|---|---|
| plugin's own | 46 | 255 | 28 | 329 |
| CommonLibF4 | 255 | 0 | 0 | 255 |
| vtables | 28 | 1 | 0 | 29 |
| **all** | **329** | **256** | **28** | **613** |

- (a) is CommonLibF4's old-gen number, or the same ID in old-gen's Address Library.
- (b): 223 high confidence, 33 medium. **84 of the matched functions differ in size or number of calls**, so the old
  function may behave differently.
- (b) is a candidate, not a checked address. Each needs a read of the old code before a hook or call uses it.

Besides IDs:

- **Hook and patch sites** (an offset inside a function): 126. The tool placed 106; 95 of those look the same in old-gen
  and 11 call something else. 20 were not placed. All need reading.
- **Vtable slots** used by number: 16, of which 14 hold the matched function at the same slot and 2 were not matched.

## How good the matching is

Old-gen was built with Visual C++ 2012 and 1.11.240 with a much newer compiler, so the bytes differ a lot.

| method | plugin and CommonLibF4 target functions mapped | right, on 1,680 independent pairs |
|---|---|---|
| byte signatures alone | 236 of 483 (48.9%) | 93.3% |
| signatures, then the call graph | 461 of 483 (95.4%) | 96.3% (high confidence 98.4%, low 39%) |

The independent pairs are CommonLibF4's own old-gen and 1.11.240 numbers, which the tool never uses as seeds. They are
library functions, so treat the figures as a guide for the plugin's own. Low-confidence matches are counted in (c).

## What would start turned off on old-gen

Today: everything (refused at load).

The game cannot simply be let in with what is known now: the addresses added since PR #228 are not gated, and the first
use of one would close the game. After the (b) numbers are read, written in and gated, the parts that still have a
leftover would start off:

| part | what is missing |
|---|---|
| Settlements (`WorkshopSync`) | 10 IDs (conveyor belts, budget, scrap check, current workshop, caravan, command and move keywords); 5 sites |
| Shared loot (`ItemRollHook`, `RollHook`) | 4 IDs; 14 sites |
| Power armor and furniture (`Equipment`) | 2 IDs |
| Downed and revive (`Downed`) | 2 IDs; their 2 sites |
| VATS skipping friends (`VatsTargets`) | 2 IDs; 2 sites |
| Quit from workshop mode (`ExitInventory`) | 2 IDs; 2 sites |
| Friendly fire from hazards (`FriendBlasts`) | 1 ID; 2 sites |
| Texture wait fix (`TextureWait`) | 1 ID; 2 function lengths |
| Friend's face (`Face`) | 1 ID; 1 site |
| Dialogue reset (`Dialogue`) | 1 ID |
| Settlement storage (`Storage`) | 1 keyword |
| Developer probe (`SyncAnimProbe`) | 1 ID; 1 site |

`SaveGuard` has no leftover, which matters: old-gen must not host or join a session until it is in.

## Not checked

- **Struct layouts.** Comparing CommonLibF4's old-gen era headers with today's shows moved members in `ActorValueInfo`,
  `BSTimer`, `GameVM`, `UI` and `BGSComponent`, and size changes in `HitData`, `TESHitEvent` and
  `BGSDefaultObjectManager`. None is confirmed in the old code, and offsets the plugin reads by hand are unchecked.
- **The library switch on 1.11.240.** Its own pull request (967) carries it. Enum values and changed library code
  were compared there; that found a frame-timer field the new library renamed and a dialogue-manager address it
  corrected, both kept at what has run. Class layouts, virtual table order and a game test are still to do.
- **Old F4SE (0.6.23)** was not downloaded or run.
- The `addrcheck` tool checks 1.11.240 only.

## Effort for the rest

Estimates, in model tokens, from the counts above. The last line is the least certain.

| step | tokens | model |
|---|---|---|
| Write the numbers into the source, gate every part, tests | 1–1.5M | routine |
| Decompile the old-gen targets; read and confirm the 256 matches (84 carefully) | 2–3M | strong |
| Reverse the 28 leftover IDs and 31 unplaced or different sites | 3–5M | strongest |
| Read the other 95 sites, the struct layouts and hand offsets | 1.5–2M | strong |
| First run on old-gen: crashes and behaviour that differs | 3–10M | strongest |
| **Total** | **about 11–22M** | |

After that, every new hook or engine call has to be read and tested on two games.

## Needed from the maintainer

1. A go or no-go for the full port.
2. Old-gen F4SE 0.6.23.
3. An old-gen install on a test machine, and a way to run two players (one Steam account cannot run the game twice).
4. Whether to keep copies of the Dear-Modding library repos under the project's account: that fork has force-pushed,
   which would lose a pinned commit.

## Order of work

1. Finish comparing layouts for the new library commit, and test 1.11.240 in game.
2. Merge the library switch on its own, so later work does not drift from `main` again.
3. Write in (a) and (b), gated; old-gen stays refused.
4. Read the matches and reverse the leftovers, one part at a time.
5. Let old-gen in behind a developer setting; then test.
