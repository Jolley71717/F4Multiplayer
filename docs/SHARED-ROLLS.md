# Shared rolls: one leveled NPC for the whole session

Protocol 57, session file layout 41. Code: `src/game/SharedRoll.h` (pure, tested in `tests/SharedRollTests.cpp`),
`src/game/RollHook.cpp` (the engine side), `common/SessionLevel.h`, `common/server/ServerNpcs.cpp` (rolls and level kept),
`src/game/Spawns.cpp` (`PlaceCopy`). Probes for the rig: `tools/rollprobes.ps1`.

**Not tested in a game yet.** Every address below was found by reading the 1.11.240 executable, not by running it.

## The problem

Fallout 4 builds a leveled NPC (a raider placed from a leveled list, a bloatfly, a ghoul) the first time a game needs
it. It rolls the list and the legendary chance at that game's player's level, with that game's dice. Five players
walking into one place made five rolls, so each game had its own raiders: one game had a legendary where another
had a plain one, or a Veteran where another had a Psycho. Protocol 50 had the game that runs an NPC report its roll,
and the others wrote that roll on their copy. But the report came seconds after every other game had already built
its own, and a built NPC can't safely be rebuilt mid-fight, so the roll only took at the next cell load. A spawn's
copy (a random encounter, an ambush) was placed from the leveled base and rolled again. A scripted scene that places
its NPCs at runtime in each game, with 5 players, became 10 raiders where 2 belonged.

## What every game does now

Every game builds the NPC the same way the first time. It doesn't wait for anyone's report. In order of preference:

1. **A spawn's copy.** `Spawns::PlaceCopy` arms the owner's roll on its own thread (`RollHook::Placement`) around
   `CreateReferenceAtLocation`. The resolver then builds our copy as that roll. `net status` shows
   `copiesRolled=consumed/armed`; one that is armed and not consumed is logged.
2. **The session's roll of a plugin's NPC.** The server keeps it for the session's life, not only while someone runs
   the NPC. It goes when the NPC dies. It is saved in the session file and sent to a joiner with the welcome, 16 to a
   packet (`kNpcIdentities`, 179). Rolls from our own game's reports are kept too, while the session has none. A roll
   is used only when the NPC it was placed as matches ours and each template is an NPC in our game. Otherwise the
   engine's roll stands (`rollsNotWhole=`).
3. **The session's pick.** This is `SharedRoll::Pick`: the engine's resolver over the game's own data, with our dice.
   The seed is the session id, the reference's key and an ordinal (a plugin's reference: its life, below):
   - A plugin's reference is keyed by its plugin's file name (any case) and its id within the plugin, so the key is
     the same whatever the load order.
   - A runtime reference (FF) is keyed by the NPC it was placed as, its cell or worldspace, its spot on a 256-unit grid,
     and the how-many-th of the same at that spot within 10 s.
   - The lists are read at the session's NPC level.

   It is made only when the session has a level and the rule isn't `own`.

   **The lists must match.** The pick reads each game's own leveled lists. Two games whose lists differ (a plugin one
   of them lacks, or entries a script added in one game only) can pick differently. The runner's report then corrects
   the copy at the next load, and `rollsDiffer=` counts it.

**A new life is a new roll.** Each accepted death of a plugin's NPC is a new life: the server counts the deaths
(`kRollLives`, 178), tells every game, the runner's too, and keeps the count in the session file. A joiner gets the
counts with the welcome, before the rolls. A game drops its stored roll of an NPC whose count changed, and its next
roll (the cell reset) is seeded with the new count. So a respawned raider is rolled anew, the same in every game,
legendary or not.

**A body a quest's globals roll is the engine's.** Curie's leveled base (LCharCurie) is a use-all list of her robot
list and her synth list, each with a chance-none global (COMCurieIsSynth, COMCurieIsRobot). Her quest's 300 sets
those globals and resets her actor, and the engine builds her again: the synth. A stored roll would force the robot
back, and the pick reads the globals' lists as plain ones, so she is left to the engine's own roll in every game
(`SharedRoll::RolledByGlobals`; `rollsByGlobals=` counts her builds). No roll of her is stored (`RollHook::Learn`),
reported (NpcSync's `SendOwnedRolls`, `NpcRoll::Rolled`), kept by the server (`handleNpcIdentity` drops her report, and
a load of an older session file leaves her entry out) or corrected onto a mirrored copy (`NpcRoll::Book::Learn` keeps
none of her, so `CheckRolls` never writes a report's templates on her): the server's store kept the first runner's
report of her robot body until she died, and a game that joined after her 300 wrote it back onto its synth Curie.
Before her new body every game forgets what it kept of her old one (`RollHook::Renew`, `rollsRenewed=`). Every game
sets the globals alike before the reset, so every game builds the same body; a friend who never met her (her body is
left alone there) sees a robot copy while the owner's is synth.

**The legendary draw has its own dice**, seeded with the NPC's seed and the level its lists would be read at as a
legendary. The template slots roll the same whether or not the NPC can be legendary, and the draw is not one number
for every level.

Each build is logged for a session's first 32, for example
`RollHook: 0001F0B1 built as the session's pick of 0001A000 ...`. Counters are in `net status` (`rolls` on the dev
console): `sessionRolls rollsForced rollsPlaced rollsPicked rollsMissed rollsNoZone rollsCellZone rollsNotWhole
rollsUnconsumed rollsStray rollLevels rollsPrewritten rollsDiffer rollFaults rollsByGlobals rollsRenewed npcLevel npcLevelRule`. `rollsNoZone=` counts picks
made for an NPC with no encounter zone at all (the pick then reads the lists at the session's level). `rollsCellZone=`
counts picks that read the cell's own zone while the engine's own read gave another, because the cell's loaded copy
of its zone wasn't made yet (below, "The zone"). `rolls show <ref>` gives the roll the session has for a ref, and
`rolls pick <ref>` gives what the pick would be now.

**Pre-write.** A session roll that arrives for a reference in memory that is not loaded is written onto it straight
away (`Rolls::Apply`, 8 a frame on the main thread). It takes at the next cell load. The reference must have no 3D,
its cell must not be attached, and it must already be leveled.

**The report becomes a check.** The runner's report still goes out. A copy's roll that differs from the runner's is
logged once per NPC (`NpcSync: X differs from player N's roll of it`) and counted (`rollsDiffer=`). With one roll per
session this count should stay at 0. Protocol 50's write-after on the next load is kept as the fallback.

## The session's NPC level (`sNpcLevel`)

The host's rule, in `[Host]` `sNpcLevel` (the dedicated server takes `--npc-level`):

- `average` (the default): the mean of the levels of the players in the session now, rounded to the nearest, with a
  half rounded up (10 and 11 give 11). It is worked out again whenever a player joins (once their first status
  arrives), leaves or levels up, so it can go down. With nobody in the session it keeps its last value. A dedicated
  server works it out the same way.
- `highest`: the highest level any player has had in the session. It never goes down, so a late joiner new to the game
  meets the same raiders as the others did earlier. It is kept in the session file, so a level one player should not
  have had (a console command, say) stays the session's. The host starts it again by hosting the session once with
  `own` (no level is kept then) and setting `highest` back: it is then the highest of the players who are there. The
  level stops at 1000, the most a roll can hold, whatever a status says.
- `host`: the host's level, whoever else is there. It is kept while the host is away. A dedicated server has no host
  game, so it uses `highest`.
- `own`: there is no session level, and each game rolls at its own player's level, as before. Session rolls and spawn
  rolls still apply. Only the pick is off.

A roll already made keeps its level whatever the session's level does later. The session's roll of a plugin NPC is
kept for the session's life, so only NPCs built after a change are picked at the new level. Two games that build the
same not-yet-rolled NPC around the moment the level changes can pick at different levels. That is the same race as a
level-up under `highest`, and the runner's report still corrects it at the next load.

The server works the level out from the players' statuses, sends it in `kSessionWorld` (177) whenever it changes and
right after each welcome, and keeps it in the session file. The rule travels in the welcome as a byte after the
limits.

Players see the difference: under `average` a level-5 player walking with a level-30 friend meets level-18 raiders
(17.5, rounded up). That is the cost of seeing the same NPC. `own` is there for a host who would rather not.

## The session's legendary chance (`sLegendaryDifficulty`)

Fallout 4 multiplies an NPC's legendary chance by a factor that depends on the game's difficulty
(`GetLegendaryMults`, ID 2209078). Each player picks their own difficulty, so before this rule two games on different
difficulties could disagree on whether the same raider was legendary. This is the host's rule `sLegendaryDifficulty`
(the dedicated server takes `--legendary-difficulty`), the byte after `sNpcLevel` in the welcome:

- `average` (the default): the mean of the multipliers of the games in the session now, rounded to the nearest
  thousandth with a half up. It follows joins, leaves and difficulty changes, as `average` does for the level.
- `host`: the host game's multiplier, kept while the host is away. A dedicated server has no host game, so it uses
  `average`.
- `own`: each game uses its own difficulty's multiplier, as before.

**What is averaged: the multipliers, not the difficulty steps.** Each game reports its difficulty (`RE::DifficultyLevel`,
0 Very Easy to 6 Survival) and the multiplier the engine gives it, in thousandths (`PlayerStatus::difficulty` and
`legendaryMult`). The server averages the multipliers. Averaging the steps was ruled out because they are not evenly
spaced (CommonLib names 5 the old Survival and 6 the one players pick), so a rounded step average could land on a step no
player picked, and the server cannot turn a step into a multiplier without the game's data. The difficulty is
reported for the logs.

The server sends the multiplier in `kSessionWorld` with the level (0 means each game uses its own) and keeps it in the
session file. A game's pick uses it in place of its own difficulty's. Only the legendary chance changes: each player's
difficulty still sets the damage they deal and take.

`bSharedRolls = false` in F4Multiplayer.ini turns the hooks off: every game rolls its own NPCs again, and protocol 50's
report and write-after still apply. It is a kill switch and is not in the shipped ini.

## How the engine does it (1.11.240, by Address Library ID)

| What | ID | Offset | Confidence |
|---|---|---|---|
| TESActorBaseData's leveled-actor resolver | 2192884 | +309B10 | high |
| its call of `IsLeveledCreatureResolved(ref)` | (resolver +0xCB) | | high |
| `TESObjectREFR::IsLeveledCreatureResolved` | 2202656 | +5639E0 | high |
| TESNPC's `TESActorBaseData::CopyFromTemplateForms` | 2207448 | +6580A0 | high |
| ... its slot in `VTABLE::TESNPC[1]` (the TESActorBaseData at +0x68) | 1220548 | slot 7 | high |
| `TESObjectREFR::SetLeveledCreature` (resolver +0x607 calls it) | | +563A10 | high |
| `TESObjectREFR::GetEncounterZone` | 2202627 | +562950 | high |
| `ExtraDataList`'s `ExtraEncounterZone` (type 0x70, +0x18) | 2190356 | +285A40 | high |
| a cell's zone from its own data (not `LOADED_CELL_DATA`'s copy) | 2200243 | +4C9480 | high |
| the default encounter zone | 4798032 | | medium |
| `BGSEncounterZone` level for the player | 2199472 | +494EC0 | high |
| ... its scale above the minimum: `mulss xmm1, [rip+disp]` at +0x4A | | | medium (bytes checked at install) |
| `ExtraDataList::GetLevCreaModifier(float*, int*)` | 2190331 | +284C90 | high |
| the game's difficulty | 2233056 | +D6D600 | high |
| `GetLegendaryMults(difficulty, float* chanceMult, float* countMult)` | 2209078 | +6CEEA0 | medium |
| `CalculateCurrentFormListForRef` | 2193260 | | high |
| the actor's level for the list (`GetCalcLevel(ref, useModifier)`) | 2202630 | | high |

**The resolver.** `void Resolve(TESActorBaseData* original /* npc+0x68 */, TESObjectREFR* ref, bool skipInit)`, Microsoft
x64 (rcx, rdx, r8b). At +0xCB it calls `IsLeveledCreatureResolved(ref)` and returns at once on true. After that call
it has no early return before the build. So a decision armed in hook 1 is always consumed by hook 2 on the same
thread. A decision still armed at the next resolve on that thread is dropped and counted
(`rollsUnconsumed=`, which should stay at 0).

**What runs between the two.** From +0xCB to the build's `CopyFromTemplateForms` at +0x5C6 the resolver calls the
ref's `IsDead` (vfunc 0x600), the difficulty and the legendary multipliers, the leveled-list read for each slot
(+317DE0, +30B560, +316BF0), the scrap heap, and, when the ref has 3D, the ref's vfunc 0x460 and 0x440 (its 3D let
go) and, for an actor, +C85D70. Then `CreateFormOfType(NPC_)` and the new NPC's copy of the original (TESNPC vfunc
0x1B0, +650FE0, whose `TESActorBaseData` part, +309090, copies `baseTemplateForm` and all 13 `templateForms` as they
are). The direct calls alone reach about 4,000 functions within six calls, with over 100 virtual calls through slot 7
of some vtable among them, and one direct path leads back into the resolver (vfunc 0x440 of a plain ref, +50C8D0, to
+C62710, which calls the resolver). So another NPC's `CopyFromTemplateForms` on the same thread before the resolver's
own can't be ruled out from the code, and the held decision is keyed to its owner (`RollPairing.h`):
- **The call.** The resolver keeps its 13 templates at rbp-0x20, and rbp is 0x100 above rsp at its +0xCB call, so
  the array is 0xE8 above the slot that call pushed its return address into, which hook 1 reads
  (`_AddressOfReturnAddress`). Hook 2 gets that array as its second argument. The resolver's prologue and its
  `lea rdx, [rbp-0x20]` at +0x5BF are checked at install; if either differs, this part isn't checked.
- **The NPC.** The ref's base NPC's `baseTemplateForm` and 13 `templateForms`, which the new NPC holds once copied
  from it (above), and nothing changes before the build.
A `CopyFromTemplateForms` that differs in either is built as the engine rolled it, logged once with both NPCs' ids
and counted (`rollsStray=`, which should stay at 0); the decision stays held for the resolver's own call.

**The legendary decision.** It is made only for a ref that is not dead (`IsDead(false)`, vfunc 0x600) and not deleted
(formFlags bit 5). A cooldown counter at +30EB498 is compared with `countMult x` a game setting, and then
`random(0,100) < legendChance->value x chanceMult` is drawn. The multipliers come from the difficulty.

**The build.** In order:
1. `CreateFormOfType(NPC_)`.
2. vfunc 0x1B0 copies the original into the new NPC.
3. `call [r8+0x38]`, that is `CopyFromTemplateForms(newNpc+0x68, templates)` at +0x5C6. The templates are the 13
   rolled slots on the stack at rbp-0x20.
4. `SetLeveledCreature(ref, ref->data.objectReference, templates)` at +0x607, which keeps the same array on the ref
   as ExtraLeveledCreature. The game saves that array and protocol 50 reports it.
5. `SetObjectReference` (vfunc 0xAA).

Because one array feeds both the build and the extra, overwriting it in `CopyFromTemplateForms` makes the NPC, its
save and its report all ours.

**The list level.** `CalculateCurrentFormListForRef` reads the list at
`GetCalcLevel(ref, !legendary) x the ref's GetLevCreaModifier` (floored). The modifier is applied only to a plain
roll. `GetCalcLevel` uses the ref's encounter zone:
- A zone whose level is locked uses its locked level (+0x44, u16).
- Otherwise it uses the zone's level for the player. Below the minimum the result is the minimum, or the player's
  level when the zone's flag bit 1 (match PC below minimum) is set. Above it the result is
  `min + (pl - min) x scale`, capped at the maximum (+0x33, 0 for none).
- With no zone, the worldspace grid's level or the player's level is used.

**The zone.** `GetEncounterZone(ref)` takes the first of: the ref's own `ExtraEncounterZone`; its cell's zone; the
location its worldspace has at its position, and that location's zone; the worldspace's own zone. Its cell's zone
(+4C9460) is `LOADED_CELL_DATA::encounterZone` (+0x1F0) when the cell has loaded data, and otherwise worked out from
the cell's own data (+4C9480: its `ExtraEncounterZone`, its location's zone, its worldspace's zone). The engine makes
the loaded data with no zone, sets up the cell's references, and only then stores the zone (+4DC060, the store at
+4DC4DC). A reference resolved in between reads no zone or the worldspace's, at another level than the zone's. A
slower game's cells take longer, so two games that load the same cell at once can read different levels: the engine's
own roll is off in that window too. The pick reads the cell's zone from the cell's own data instead (+4C9480 directly),
which is what the loaded copy holds once it is made, so every game reads one zone whenever it builds the NPC
(`SharedRoll::ChooseZone`; `rollsCellZone=` counts the picks where that mattered).

The engine adds a small variance that it cycles through.

**The hooks.**
- **Hook 1** is a `write_call<5>` on the resolver's +0xCB call, using one 14-byte trampoline stub. It calls the
  original. If the original returns false (the ref is not resolved yet) and the hooks are enabled, it decides
  (above) and arms a thread_local POD.
- **Hook 2** replaces TESNPC[1]'s slot 7, after checking that the slot holds ID 2207448's address. When a decision is
  armed for this thread and the call is its owner's (above), it overwrites `templates[0..12]` (nullptr outside the
  roll's mask) and calls the original.
  Then, for an NPC whose level is its player's times a multiplier (ACTOR_BASE_DATA `kPCLevelMult`), it sets the level
  from the roll's report or from the session's level within the NPC's calculated bounds. The owner's call clears the
  armed decision; another NPC's leaves it armed.

**Crash safety.** Both hooks check their bytes or slot at install. If either doesn't match, they are not installed,
with a warning. The game's data is read under SEH (`ReadFacts`, `Pick`), which catches access violations only. A
fault turns the hooks off for the rest of the run and is logged once. A template that isn't an NPC in our game, or
anything unexpected, leaves the engine's own roll. A session roll's slots are not checked against our NPC's template
use flags.

## Leveled items: one roll per chest and body

Code: `src/game/ItemRoll.h` (pure, tested in `tests/ItemRollTests.cpp`) and `src/game/ItemRollHook.cpp` (the engine
side). No protocol change and nothing on the wire: every game makes the same roll from what it already has.

Tested on the two-game rig (2026-11-30, `tools/rig/repro/loot-rolls.sh`, both games rolling each holder again with the
console's `resetinventory` as a respawn's stand-in): before, every chest and body judged differed between the games
(Sanctuary, Diamond City); after, every chest, NPC inventory and outfit, and a deathclaw's death items were the same,
with per-player loot on and off, and again after the host's clock moved three days on (a new epoch: new rolls, still
the same in both). The rig check `_loot_rolls` (tools/rig/steps.sh, in the terminals step) asserts it at Super Duper Mart,
for chests whose reset read a leveled list, with the seeded count rising in both games and no loot change sent.

**The problem.** A chest's contents, an NPC's inventory, its outfit and its death items come from leveled item lists
(LVLI). Each game rolled them on its own, with its own dice and its own player's level, so the same chest and the same
body held different things in each game. The shared loot (takes and puts) only moved items between two different
rolls; with `bPerPlayerLoot` each player got a full but different roll.

**How the engine rolls them (1.11.240).** Every roll goes through `TESLeveledList::CalculateCurrentFormList` (ID
2193259, +317630). Its dice are the engine's one global Mersenne twister (+142F4A690), drawn through eight float
wrappers (IDs 2267948, 2267950, 2267952-2267954, 2267956-2267958), each of which calls `generate_canonical<float>`
(ID 2267959, +165B6A0). The level comes from the caller: a container's own leveled entries (ID 2200959, +5045B0) are
read at the reference's calc level (ID 2202630, +562AA0: its encounter zone at our player's level), an NPC's inventory
and its death items (ID 2230799, +CBF220) at `TESActorBaseData::GetLevel` (ID 2192891, +30A7E0: our player's level
times the NPC's multiplier), and its outfit (ID 2219442, +989D90, through +98FC20) at the actor's calc level. A
reference's inventory is made or reset from its base by ID 2200961 (+504D80): a chest's first stock, `ResetInventory`
and a cell's respawn, a vendor's restock, and the leveled actor resolver's call. The integer random functions (IDs
2267949 and 2267951) use another generator, which the list code never reads.

**What every game does now.** Hooks at the calls that start a holder's roll (43 calls, ten hook functions, each call
checked to be 1.11.240's before anything is written) arm a context on that thread for the holder:

- **The seed** is the session's id, the holder's stable key (its plugin's file name and its id there, as an NPC's
  roll above: the same whatever the load order, more than 127 plugins included), what is rolled (inventory, outfit or
  death items) and the **respawn epoch**: the session's `GameDaysPassed` (the host's, from its time reports) divided by
  three, rounded down. A cell resets no sooner than the game setting `iHoursToRespawnCell` after it was left: 168 game
  hours (7 days) in Fallout4.esm, and `iHoursToRespawnCellCleared`, 480 hours (20 days), for a cleared cell. So a respawn
  always rolls in a later epoch than the roll before it (even with the setting cut to 72 hours), while two games rolling
  the same chest minutes apart nearly always share one.
- **The dice.** While a context is armed, the eight float wrappers' draws come from its stream (SplitMix64, giving
  what `generate_canonical` gives: a float in [0, 1)) instead of the twister. Outside one, nothing changes.
- **Each list on its own.** Each list the roll reads starts from a seed of its own (the list's key and how many times
  this roll read it), and what follows it (the items' mods) from another. A list that one game's mods change, and so
  draws more or less, changes that list's items alone.
- **The level** is the session's (`sNpcLevel`): the calc level through the holder's zone (`SharedRoll::ListLevel`,
  the same zone read as an NPC's pick), and an NPC's level times its multiplier (`SharedRoll::NpcLevel`). Inside the
  list code the engine also reads its own player's level (`Actor::GetLevel`, ID 2229734, +C633E0): the pick-one helper
  (ID 2193273, +319310, at +31939B) caps the list's level at it (every call we hook asks for that cap) and feeds it to
  the epic loot reshape (+31A210), as the use-all branch of +317630 does (at +317960). Both reads are the session's
  level too (`ItemRoll::Context::PlayerLevel`), so a level-5 and a level-30 player read a list the same. With `own`,
  the dice are the session's and the level is each game's own, so a list whose entries start at different levels can
  still give different items. Under any other rule nothing is seeded until the session's level has come (it follows the
  welcome by a moment): in between a holder gets the engine's own roll, as an NPC's pick does then
  (`ItemRoll::RollLevel`; counted as `itemRollsNoLevel=`).

A nested call for the same holder and kind (the inventory's start calls its leveled entries) goes on with the same
roll; the outfit put on inside the inventory's start is a roll of its own. `net status` shows `itemRolls=` (hooked,
off, unhooked), `itemRollsSeeded=`, `itemDraws=`, `itemLists=`, `itemLevels=`, `itemPickLevels=` and
`itemUseAllLevels=` (the player's level read as the session's, at each site), `itemRollsUnkeyed=`, `itemRollsNoLevel=`
and `itemEpoch=`;
the first 16 seeded rolls of a session are logged.

**What is and isn't covered.**

- Covered: plugins' containers (a dungeon's chest, a desk, a toolbox), vendors' chests (the same stock where they
  restock in the same epoch; what each player trades stays their own), plugins' NPCs' inventories, outfits and death
  items, and a leveled NPC a plugin places (its body is the session's pick, above, and its items are rolled from it).
- A runtime reference (FF: a random encounter's NPC, a script's spawn) has no key every game shares at the moment it is
  rolled (a spawn's id is granted later), so it keeps each game's own roll. A friend's copy of a spawn takes the
  owner's worn gear from the owner's report. Containers a player built start empty anyway.
- A holder already rolled before the session (in a player's own save) keeps that roll until it respawns.
- Two games whose rolls of one holder straddle an epoch's end (every three game days) roll it differently.
- Shared storage (`bSharedStorage`) and built containers keep their own rules. With `bPerPlayerLoot`, every player
  starts each holder with the same full roll.
- No session, no key, no epoch yet (a joiner's first seconds before the host's clock reaches it), the session's NPC
  level not come yet, or any call not as 1.11.240 has it: the engine's own roll, as before. Nothing is ever emptied or
  skipped.
- A guest with `bSyncTime` off still counts epochs on the host's days (its reports are kept whatever the guest's
  setting). A host with it off sends none, so after 20 seconds each game counts its own save's days: games whose day
  counts are in different epochs roll differently, as before.
- **The 30-second clock fallback.** A guest takes the host's days only from a report less than 30 seconds old; past
  that it counts its own save's days until the next report. The host sends none while its game isn't ready (a long
  loading screen, the opening), so a guest with `bSyncTime` off whose cell loads in that time (right after a joint fast
  travel, when chests roll) can roll in its own epoch, and differently from the host, if its day count is in another.
  With `bSyncTime` on, the two counts are the same and so is the epoch.
- **A second roll of one holder within one epoch gives the same items.** The seed has nothing in it past the epoch, so
  any re-roll of the same holder within the same three game days repeats the first: a vendor that restocks more often
  than every three days restocks the same stock; a script's `Reset()` or `ResetInventory` refills the same items; a
  respawn mod or an ini that sets `iHoursToRespawnCell` under 72 hours can respawn a cell into the same epoch and the
  same loot; and reloading a save to roll a chest again while hosting (even alone: the session id is kept in the session
  file) gives it the same loot again.
- Off with `bSharedRolls = false`, as the NPC rolls.

## Where we differ from the engine, on purpose or not yet

- **A zone's locked level** comes from each game's own first visit. The pick reads the zone's bounds, not its lock, so
  two games that locked a zone at different levels still pick the same.
- **The variance** the engine cycles through is each game's own count, so the pick leaves it out.
- **The legendary cooldown** between legendaries (a per-game counter) is not kept, so a session can see two
  legendaries close together.
- **The difficulty multiplier** is the session's (`sLegendaryDifficulty`, above). With `own`, it is each game's own,
  and two games on different difficulties can pick legendary differently.
- **Chance-none and use-all lists** are read as plain lists. The one NPC whose body hangs on them (Curie) is left to the engine (above).
- **The level variance on the NPC's own level** for `kPCLevelMult` NPCs is not reproduced.

## Changes to note

- The ours-there stopgap (a friend's spawn that our own game made too) is folded in here and not shipped on its own:
  `Spawns::OwnMadeNpcAt`, `npcOursThere=`. It looks only when a friend's spawn copy is about to be placed, at most once
  a second, and only for one of ours of the same NPC or the same leveled list within 128 units. A copy already placed
  stays.
- The brief proposed carrying the roll in `NEW_REFR_DATA`. Arming a thread_local around the placement was used
  instead: it needs no knowledge of that struct's layout, and the resolver runs inside `CreateReferenceAtLocation`
  on the same thread.
- A session file with rolls, lives or a level is layout 41, which 0.10.1 can't read. A file with none of them is still
  written in the older layout, so 0.10.1 can read it.
