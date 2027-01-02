# TLA+ specifications

Models of the mod's sync logic, checked with TLC. They model what the code does, not what it should do: each action
names the code it stands for, and a violation is a sequence of events the code allows. A finding is a hypothesis until
it is reproduced in two games: none of the findings below has been tried in a game yet, and each comes with a recipe
for the rig.

| Spec | What it models |
| --- | --- |
| `ItemPickup.tla` | Giving an item by dropping it, and a friend picking it up: the offer, the swap for a copy, claims, grants, takes, give-backs, links that drop and come back, and the record each game sends after its welcome (`src/game/Drops.cpp`, `src/game/DropBook.h`, `common/DropStore.h`, `common/Server.cpp`). |
| `LoosePickup.tla` | Picking up a loose item a plugin placed in the world, which every game has its own copy of (`src/game/WorldSync.cpp`, `common/Server.cpp`). |
| `QuestStage.tla` | Sharing a quest's stages: each game's poll and outbox, the server's list, the queue that sets a friend's stage, the script-reaction window, a joiner's own progress, links that drop (`src/game/QuestSync.cpp`, `src/game/StageLog.h`, `common/Server.cpp`). |
| `StoryChoice.tla` | Two players choose against each other at the same moment: one quest, two stages that shut each other out, a late joiner; as the code is, and with the rules `refuse`, `takeback` and `ask`, none of them built (`src/game/QuestSync.cpp`, `common/server/ServerQuests.cpp`). |
| `KillLoot.tla` | Who owns a kill and its loot: the runner's NPC and the friends' copies, death reports and their credit, kill XP and its shares, takes from the body and the numbered container changes (`src/game/WorldSync.cpp`, `src/game/Party.cpp`, `src/game/NpcHold.h`, `src/game/LootSync.h`, `src/game/ContainerLedger.h`, `common/Server.cpp`). |
| `Workshop.tla` | A friend's build at the host's settlement in the shared-workshop mode: the request, the host's piece and answer, the friend's piece kept when no answer comes, the server's book of pieces, the own-pieces audit after a welcome (`src/game/WorkshopSync.cpp`, `src/game/SharedWorkshop.h`, `src/game/WorkshopApply.h`, `common/WorkshopStore.h`, `common/Server.cpp`). |
| `WeaponFire.tla` | A friend's shot replayed on their stand-in (or on our copy of an NPC another game runs), and what becomes of the actor's own fire: the replay's decision, the hold armed or forgotten, the graph taking or refusing the attack, the fire held, or launched inert, neutral or as the engine's own (`src/game/WeaponFire.cpp`, `src/game/AttackKind.h`, `src/game/InertShot.h`, `src/game/InertShots.cpp`). |
| `SavePath.tla` | A game's save while friends' stand-ins stand in its world, for 1 to 4 players: the refs kept through it with the engine's temporary flag, the sweep of the forms' map, the engine's write, the flag taken off, which thread runs each of them (manual saves, quicksaves, every autosave, the exit save), cells unloading and friends leaving meanwhile, and the host's session file (`src/game/SaveGuard.cpp`, `src/game/ThroughSave.h`, `src/main.cpp`, `src/game/SaveLoadHold.h`, `src/game/RemotePlayers.cpp`, `common/Server.cpp`). |
| `EncounterRuns.tla` | Random encounters, 2 to 4 games: which game's run holds a spot, by the server's order of spawn messages each game numbers alike, the later run giving way within its window unless settled, hurt or held by a conversation, and whatever its window to an earlier run of the same encounter at its spot; the copies placed or withheld where an actor of our own of the same encounter stands; link failures and the rejoin, saves loaded, reports the server refuses (`src/game/Encounters.h`, `src/game/Spawns.cpp`, `common/Server.cpp`). The plan for the specs to come is in `PLAN.md`. |
| `NpcBlow.tla` | Who runs an NPC, and who deals a blow on it: the server's owner table, takeovers and releases, a hit's numbered damage and its answer, a grenade's blow dealt by the runner's game alone (the copies given it back or made ghosts), health reports, the old runner's last word after a hand-off, a death reported and applied by the console, a loading screen (`src/game/WorldSync.cpp`, `src/game/CopyWatch.cpp`, `src/game/CopyHealth.h`, `src/game/DamageHold.h`, `src/game/WeaponFire.cpp`, `src/game/BlastShield.h`, `src/game/NpcSync.cpp`, `src/game/SessionDeaths.h`, `src/game/HealthShare.h`, `src/game/HandOverWord.h`, `common/TakeoverWord.h`, `common/Server.cpp`). |
| `NpcAttack.tla` | An NPC's blows on the players, two games: each game's copy acting (its own AI) or a puppet, the blows on a game's own player and on the friend's stand-in passed on as a PlayerHit, the server's relay, who runs it changing by claims, takeovers and releases, a stalled link and the copy let go to its own AI (`src/game/WorldSync.cpp`, `src/game/NpcSync.cpp`, `src/game/NpcPlace.h`, `src/game/Puppets.cpp`, `src/net/Session.cpp`, `src/net/PlayerHitRules.h`, `common/Server.cpp`). |
| `NpcDown.tla` | Who runs an NPC while it is down (a protected or essential NPC knocked down, a companion downed): the runner's states saying down, the server's owner table and its takeovers, offers and releases, the copies lying down with the runner's and getting up with it, the engine's own get-up, a copy down of its own (`common/Server.cpp`, `src/game/NpcSync.cpp`, `src/game/CopyDown.h`, `src/game/WorldSync.cpp`, `src/game/Puppets.cpp`). |
| `FrameLoan.tla` | Power armor frames lent between games: the ask, the owner's lend with its kit and the server's grant, the time-outs and the late confirm, the borrower getting in and out and giving it back, the frame hidden in every other game while worn, the loan's ends with no return (a leave, a link failure, the owner's game letting the spawn go, a load) and the ownerless wear after them, saves and loads with forfeits, loading screens (`src/game/FrameLoans.cpp`, `src/game/FrameLoan.h`, `src/game/FrameShare.h`, `src/game/RemotePlayers.cpp`, `src/game/Spawns.cpp`, `common/Server.cpp`). |
| `PlacedSuit.tla` | A power armor frame a plugin placed, one reference in every game, held by several players as their own suit: who used it last (the server's book), the word that it is a suit and the states that may come before it, the copy each other game shows, whose own reference is moved or not drawn (`common/FrameUseBook.h`, `common/server/ServerNpcs.cpp`, `src/game/ParkedSuits.cpp`, `src/game/FrameShare.h`, `src/game/Spawns.cpp`). |
| `TerminalSwitch.tla` | What a terminal's own script switches on in one game alone (a load elevator): the use, the word kept by the server and given to joiners, each game's buttons as they load, the global that ends the terminal's offer, players leaving and coming back, switching off again (`src/game/LoadElevators.h`). |
| `NpcLoan.tla` | An NPC one game made at runtime, lent to a friend's game while a calming perk of that friend's is on it: the ask, the loan and its return, two friends asking at once, the maker walking away, a load or a leave on either side, a death during the loan. A plan: not in the code yet (`src/game/SpawnBook.h`, `src/game/Spawns.cpp`, `common/server/ServerNpcs.cpp`). |
| `WorkshopMoves.tla` | Moving, scrapping and storing settlement pieces, 2 to 4 games: a piece the settlement came with and one the host built, each game's line of reports and what waits for a cell, moves across cells, the settle watch, the server's book sent to a joiner and after a load, the shared-workshop rule's move and scrap requests, link failures, loads and loading screens (`src/game/WorkshopSync.cpp`, `src/game/WorkshopApply.h`, `src/game/WorkshopInbox.h`, `src/game/WorkshopCells.h`, `src/game/WorkshopSettle.h`, `src/game/SharedMove.h`, `common/WorkshopStore.h`, `common/Server.cpp`). |
| `SharedStorage.tla` | Shared storage, 2 to 4 games: the host's container as the one true copy, its game's listing and shortfalls, the server's book and its checks of each move, friends' views (their copies while the menu is open), their moves on their way, refusals and take-backs, a friend's load settled in the true copy, late moves, link failures and the rejoin's catch-up, the host's load (`src/game/StorageView.h`, `src/game/Storage.cpp`, `src/game/LootSync.h`, `src/game/ContainerLedger.h`, `common/StorageBook.h`, `common/Server.cpp`). |
| `PileFold.tla` | When the one pile's changes may leave the session's log: a friend's stash in and out of the host's chest, saves of both games made at any time and loaded at any time, folding by threes or with each world's own balance (`common/StoragePile.h`) |
| `PileBalance.tla` | Each world's own count of what the one pile did in it: two friends, the host, messages on their way, loads on either side, lost links, the pile switched off and on, saves of an older version (`src/game/PileStash.h`, `common/StoragePile.h`) |
| `PileReplay.tla` | Which of the pile's entries the host's game can do without as it replays the session's log over an old save's chest (`StoragePile::Book::Folded`) |
| `BuiltGift.tla` | A gift (a weapon or armor put in a container) in a container a player built, and the piece going while the gift is in it: the put, the offer and the swap, the copies shown while a menu is open, takes of the copy and of the loose drop, the builder's scrap relayed to the friends' copies, the server laying the gift loose where the piece stood (`src/game/GiftBook.h`, `src/game/Gifts.cpp`, `src/net/Session.cpp`, `src/game/WorkshopSync.cpp`, `common/DropStore.h`, `common/WorkshopStore.h`, `common/Server.cpp`). |
| `NpcGear.tla` | An NPC's gear in every game: the owner's game reports what its NPC holds and the frame it is in, each other game's copy (its own roll) is dressed to the report and put in or out of a frame copy, the dressing that waits for the engine, the 2 s look that dresses a changed copy again, copies loaded and unloaded, an NPC placed in power armor by its own game (`src/game/NpcSync.cpp`, `src/game/Equipment.cpp`, `src/game/RolledGear.h`, `src/game/GearPlan.h`, `src/game/MirrorFrames.cpp`). |
| `CopyStash.tla` | What a friend keeps in our copy of the host's container under the shared-workshop rule, as the copy's cell attaches again with a report for it waiting: a save that held the copy or a report sent again, the cell look and the saved-copies look on their own clocks, the frame look's one-second throttle, the copy made again and the old one emptied into the player as the graveyard deletes it (`src/game/WorkshopSync.cpp`, `src/game/WorkshopApply.h`, `src/game/WorkshopInbox.h`, `src/game/SavedCopies.h`). |
| `AutoSave.tla` | The mod's own autosaves in one game, and the game's: the travel autosave after a teleport's landing (the player's own bSaveOnTravel, read from the game's settings), the one on going down with the host's bSaveOnDown, Survival, MIN_GAP, the engine's one queued autosave that a fight puts off, its take-back on going down, bleeding out and while dead, the game's own autosaves and the player's saves, deaths and the load they make (`src/game/AutoSaveRules.h`, `src/game/AutoSave.cpp`, `src/game/Party.cpp`, `src/game/TeleportRules.h`, `src/game/Downed.cpp`, `src/game/DownRules.h`). |
| `RigSaves.tla` | The rig's guard of both games' saves through a run, before and after pull request 914: the host's and the VM's Saves folders, the backup, the game's own autosaves turned off by setini as a run starts and after each restart, stray autosaves, crashes and an abort at any step, the restore and the check (`tools/rig/backup.sh`, `env.sh`, `guard.sh`, `repro/lib.sh`, `steps.sh`). |

Line numbers below are those of `main` at cda7f8c7b9.

## Running

TLC is in `tla2tools.jar` v1.7.4 (TLC 2.19), from the TLA+ project's GitHub release v1.7.4
(sha256 `936a262061c914694dfd669a543be24573c45d5aa0ff20a8b96b23d01e050e88`, 2274532 bytes). It needs Java 11 or later.

```sh
cd specs/tla
export TLA2TOOLS=/path/to/tla2tools.jar     # JAVA=/path/to/java if it isn't on the PATH
./runall.sh                                 # every model in models.txt, each checked against what it must give
./runall.sh ItemPickup_Late LoosePickup_Race  # only those
./run.sh ItemPickup ItemPickup.cfg          # one model, no expectation: TLC's output, also in traces/ItemPickup.out
TLC_WORKERS=1 JAVA_OPTS=-Xmx1g ./runall.sh ItemPickup_Calm   # a light run on a busy machine
```

Each `.cfg` is one model (bounds, switches, invariants). `models.txt` lists every model with what it must give: `pass`
(TLC explores every state and finds no error) or `violates <Invariant>` (a finding below, which must still be found) and
a time limit. `.github/workflows/tla.yml` runs them all on every pull request and push to main that touches this folder,
weekly, and by hand (`gh workflow run tla.yml -f models="ItemPickup_Late"` once it is on main); it downloads the jar
above and checks its sha256 before using it. Each spec runs in a job of its own, side by side (`tools/tla/matrix.py`
gives the jobs from `models.txt`: a job's time limit is its spec's limits added up), so the run takes as long as the
slowest spec, and a new spec adds a job, not time. A pull request runs only the specs it touches (`matrix.py --since`:
a spec's own `.tla` and `.cfg` files, or its lines of `models.txt`; the README and traces touch none, and anything else
the models read runs them all); pushes to main, the weekly run and a run by hand run every spec. A finding that stops violating fails the run: the code or the spec changed,
and this README needs updating. `tools/check-files.sh` checks that every `.cfg` is in `models.txt` and the reverse, that
each expectation names an invariant the model checks, that each spec's time limits fit in a job (350 minutes), and that the
workflow pins the jar's hash given above.

The `traces/*.out` files are TLC's output for each model (each step shows only the variables it changed), so a trace
can be read without running anything; CI keeps its own as the artifacts `tla-traces-<Spec>`.

Results (GitHub's ubuntu-24.04 runner, 4 cores; "depth" is the longest shortest path TLC explored, "steps" the
length of the trace it found):

| Model | Bounds and switches | Expected | Got | Distinct states | Depth / trace | Time |
| --- | --- | --- | --- | --- | --- | --- |
| `ItemPickup` | 2 drops, 3 claims, 1 failure | violates `NoDupeAtRest` | violates `NoDupeAtRest` | 343,604 | 19 steps | 12 s |
| `ItemPickup_Calm` | 1 drop, 3 claims, no failure | pass | pass | 4,538 | 31 | 2 s |
| `ItemPickup_TakeOverwriteDupe` | 2 drops, 3 claims, no failure | violates `NoDupeAtRest` | violates `NoDupeAtRest` | 560,316 | 34 steps | 15 s |
| `ItemPickup_TakeOverwrite` | 2 drops, 3 claims, no failure | violates `NoLossAtRest` | violates `NoLossAtRest` | 270,038 | 27 steps | 9 s |
| `ItemPickup_Unblocked` | 1 drop, 3 claims, 1 failure, `Unblocked` | violates `NoDupeAtRest` | violates `NoDupeAtRest` | 11,779 | 17 steps | 2 s |
| `ItemPickup_Late` | 1 drop, 3 claims, no failure, `LateEngine` | violates `NoDupeAtRest` | violates `NoDupeAtRest` | 3,337 | 19 steps | 2 s |
| `ItemPickup_FixOffers` | as `ItemPickup` with 1 drop, fix `offers` | pass | pass | 47,612 | 36 | 3 s |
| `ItemPickup_FixTakeQueue` | as `TakeOverwriteDupe`, fix `takequeue` | pass | pass | 542,574 | 41 | 16 s |
| `ItemPickup_FixUnblocked` | as `Unblocked`, fix `unblocked` | pass | pass | 43,312 | 36 | 3 s |
| `ItemPickup_FixLate` | as `Late`, fix `late` | pass | pass | 4,974 | 31 | 1 s |
| `ItemPickup_Cap` | 2 drops by one player, its cap 1, 2 claims, fix `takequeue` (in the code) | violates `GivenAtRest` | violates `GivenAtRest` | 573 | 12 steps | 1 s |
| `ItemPickup_FixCap` | as `Cap`, fix `evict` | pass | pass | 26,531 | 35 | 2 s |
| `ItemPickup_Fixed` | 2 drops, 3 claims, 1 failure, both switches, every fix | pass | pass | 8,449,755 | 45 | 2 min 3 s |
| `LoosePickup_Calm` | 1 picker, no failure, every report kept | pass | pass | 18 | 7 | 1 s |
| `LoosePickup_Race` | 2 pickers, no failure | violates `NoDupeAtRest` | violates `NoDupeAtRest` | 77 | 6 steps | 1 s |
| `LoosePickup_Offline` | 1 picker, 1 failure | violates `NoDupeAtRest` | violates `NoDupeAtRest` | 218 | 6 steps | 0 s |
| `LoosePickup_Budget` | 1 picker, no failure, `Budget` | violates `NoDupeAtRest` | violates `NoDupeAtRest` | 23 | 3 steps | 1 s |
| `QuestStage_Calm` | 3 stages, joiner with the host's progress, no failure | pass | pass | 4,127 | 23 | 2 s |
| `QuestStage_Drop` | 3 stages, the joiner's link fails once | violates `AgreeAtRest` | violates `AgreeAtRest` | 16,445 | 15 steps | 2 s |
| `QuestStage_Quick` | 3 stages, no failure, `Quick` | violates `AgreeAtRest` | violates `AgreeAtRest` | 2,576 | 13 steps | 1 s |
| `QuestStage_Ahead` | 3 stages, no failure, `JoinerAhead` | violates `NoGapAtRest` | violates `NoGapAtRest` | 1,129 | 13 steps | 1 s |
| `QuestStage_FixResend` | as `Drop`, fix `resend` | pass | pass | 125,003 | 30 | 3 s |
| `QuestStage_FixReaction` | as `Quick`, fix `reaction` | pass | pass | 4,354 | 23 | 2 s |
| `QuestStage_FixCarry` | as `Ahead`, fix `carry` | pass | pass | 1,286 | 19 | 1 s |
| `QuestStage_Fixed` | 4 stages, 1 failure, `Quick`, every fix | pass | pass | 1,867,213 | 37 | 14 s |
| `StoryChoice_Today` | 3 players, one joining late, the code as it is | violates `SameChoiceAtRest` | violates `SameChoiceAtRest` | 1,433 | 9 steps | 2 s |
| `StoryChoice_TodayEnds` | as `Today`, either choice ends the quest | violates `SameChoiceAtRest` | violates `SameChoiceAtRest` | 1,211 | 8 steps | 1 s |
| `StoryChoice_Refuse` | as `Today`, rule `refuse` | violates `SameChoiceAtRest` | violates `SameChoiceAtRest` | 410 | 7 steps | 1 s |
| `StoryChoice_TakeBack` | 4 players, one joining late, rule `takeback` | pass | pass | 110,963 | 21 | 2 s |
| `StoryChoice_TakeBackScripts` | 3 players, rule `takeback`, `OneScriptAtRest` too | violates `OneScriptAtRest` | violates `OneScriptAtRest` | 1,282 | 8 steps | 1 s |
| `StoryChoice_Ask` | 4 players, one joining late, rule `ask`, `OneScriptAtRest` too | pass | pass | 107,431 | 20 | 3 s |
| `KillLoot_Calm` | the runner kills, the friend loots, no failure | pass | pass | 104 | 13 | 1 s |
| `KillLoot_LootRace` | both loot, no failure | violates `NoDupeAtRest` | violates `NoDupeAtRest` | 604 | 16 steps | 1 s |
| `KillLoot_LootOffline` | the friend loots, 1 failure | violates `NoDupeAtRest` | violates `NoDupeAtRest` | 946 | 13 steps | 1 s |
| `KillLoot_XpTwice` | both fight, no failure | violates `XpOnceAtRest` | violates `XpOnceAtRest` | 816 | 15 steps | 2 s |
| `KillLoot_FixLootCheck` | as `LootRace`, fix `lootcheck` | pass | pass | 484 | 15 | 1 s |
| `KillLoot_FixLootKeep` | as `LootOffline`, fix `lootkeep` | pass | pass | 926 | 16 | 1 s |
| `KillLoot_FixXpOnce` | as `XpTwice`, fix `xponce` | pass | pass | 762 | 16 | 1 s |
| `KillLoot_Fixed` | both fight and loot, 1 failure, every fix | pass | pass | 95,270 | 25 | 2 s |
| `Workshop_Calm` | no failure, the host answers in time | pass | pass | 32 | 12 | 1 s |
| `Workshop_Slow` | no failure, `Slow` | violates `OnceAtRest` | violates `OnceAtRest` | 135 | 12 steps | 2 s |
| `Workshop_Drop` | 1 failure, noticed in time | violates `NoLossAtRest` | violates `NoLossAtRest` | 236 | 8 steps | 1 s |
| `Workshop_Unnoticed` | 1 failure, `Silent`, fix `resend` | violates `AgreeAtRest` | violates `AgreeAtRest` | 291 | 9 steps | 1 s |
| `Workshop_FixLate` | as `Slow`, fix `late` | pass | pass | 177 | 16 | 2 s |
| `Workshop_FixResend` | as `Drop`, fix `resend` | pass | pass | 525 | 19 | 2 s |
| `Workshop_FixReask` | as `Unnoticed`, fixes `resend` and `reask` | pass | pass | 927 | 21 | 2 s |
| `Workshop_Fixed` | 2 failures, `Slow`, `Silent`, every fix (the code since PR 789) | pass | pass | 24,566 | 32 | 2 s |
| `WeaponFire_Calm` | a stand-in and a copy, every gun, gun changes, the hook in or not, every fire in time | pass | pass | 3,015,180 | 17 | 40 s |
| `WeaponFire_Toggle` | as `Calm`, `Toggle` | pass | pass | 3,678,200 | 18 | 49 s |
| `WeaponFire_NoRoom` | a stand-in's plain gun, no inert copy to be had | violates `NoStandInHit` | violates `NoStandInHit` | 19 | 3 steps | 2 s |
| `WeaponFire_Late` | a stand-in's hitscan gun, `Late` | violates `NoRealBullet` | violates `NoRealBullet` | 115 | 5 steps | 1 s |
| `WeaponFire_LateNoHook` | a copy's missile launcher, no hook, `Late` | violates `NoDoubleBlast` | violates `NoDoubleBlast` | 114 | 5 steps | 1 s |
| `WeaponFire_FixPassNeutral` | as `NoRoom` with `Toggle`, fix `passneutral` | pass | pass | 8,552 | 14 | 2 s |
| `WeaponFire_FixSticky` | as `Calm` with `Late`, fix `sticky` | pass | pass | 3,795,380 | 17 | 48 s |
| `WeaponFire_Soak1202` | the 2026-12-02 soak's trails-off burst: 8 replays, 2 fires a take, `Late` | pass | pass | 38,302 | 17 | 2 s |
| `WeaponFire_Fixed` | everything at once (`Toggle`, `Late`, the copy room and the hook either way), both fixes | pass | pass | 13,863,120 | 19 | 3 min 22 s |
| `EncounterRuns_Calm` | 3 games, one trigger, different encounters | pass | pass | 768,861 | 38 | 29 s |
| `EncounterRuns_CalmSame` | 3 games, one trigger, the same encounter | pass | pass | 312,045 | 38 | 13 s |
| `EncounterRuns_Calm4` | 4 games, one trigger; simulated, 20,000 behaviours | pass | pass | 1,893,380 drawn | - | 23 s |
| `EncounterRuns_Chain` | 3 games, three triggers in a chain | violates `NoEmptySpotAtRest` | violates `NoEmptySpotAtRest` | 252,824 | 27 steps | 10 s |
| `EncounterRuns_Talk` | 2 games, one trigger, a conversation | violates `OneRunPerSpotAtRest` | violates `OneRunPerSpotAtRest` | 2,053 | 19 steps | 1 s |
| `EncounterRuns_TalkSame` | as `Talk`, the same encounter | violates `SameRunsEverywhereAtRest` | violates `SameRunsEverywhereAtRest` | 1,326 | 17 steps | 1 s |
| `EncounterRuns_TalkDouble` | as `TalkSame`, `NoDoubleAtSpotAtRest` alone | violates `NoDoubleAtSpotAtRest` | violates `NoDoubleAtSpotAtRest` | 1,501 | 18 steps | 1 s |
| `EncounterRuns_Rejoin` | 2 games, one trigger, 1 failure (the code before the fix, `Fixes = {}`) | violates `OneRunPerSpotAtRest` | violates `OneRunPerSpotAtRest` | 12,595 | 19 steps | 3 s |
| `EncounterRuns_RejoinSame` | as `Rejoin`, the same encounter | violates `SameRunsEverywhereAtRest` | violates `SameRunsEverywhereAtRest` | 7,144 | 17 steps | 2 s |
| `EncounterRuns_Fight` | 2 games, one trigger, the same fight, `Fight` | violates `SameRunsEverywhereAtRest` | violates `SameRunsEverywhereAtRest` | 624 | 15 steps | 2 s |
| `EncounterRuns_Stall` | 2 games, one trigger, `Stall` | violates `OneRunPerSpotAtRest` | violates `OneRunPerSpotAtRest` | 1,071 | 17 steps | 2 s |
| `EncounterRuns_Border` | 2 games, two near triggers, borderline | violates `OneRunPerSpotAtRest` | violates `OneRunPerSpotAtRest` | 644 | 17 steps | 2 s |
| `EncounterRuns_Unique` | 3 games, the chain's ends roll one named character's encounter, `Unique` | violates `SameRunsEverywhereAtRest` | violates `SameRunsEverywhereAtRest` | 1,314 | 21 steps | 1 s |
| `EncounterRuns_Order` | 2 games roll at one trigger, a third drops and rejoins | violates `OrderAgreeAtRest` | violates `OrderAgreeAtRest` | 43,007 | 26 steps | 3 s |
| `EncounterRuns_RejoinWatch` | as `Order`, the other invariants | pass | pass | 43,673 | 29 | 4 s |
| `EncounterRuns_FixRejoin` | as `Rejoin`, fixes `rejoin` and `contact` (in the code), `Together` | pass | pass | 19,562 | 31 | 3 s |
| `EncounterRuns_FixRejoinSame` | as `RejoinSame`, fixes `rejoin` and `contact`, `Together` | pass | pass | 13,486 | 31 | 2 s |
| `EncounterRuns_FixRejoin2` | as `FixRejoin`, player 1's link failing twice (once maybe inside the hold) | pass | pass | 59,298 | 42 | 3 s |
| `EncounterRuns_RejoinApart` | as `FixRejoin` without `Together` (finding 9) | violates `OneRunPerSpotAtRest` | violates `OneRunPerSpotAtRest` | 19,866 | 27 steps | 3 s |
| `EncounterRuns_RejoinApartSame` | as `FixRejoinSame` without `Together` (finding 9) | violates `SameRunsEverywhereAtRest` | violates `SameRunsEverywhereAtRest` | 12,835 | 25 steps | 2 s |
| `EncounterRuns_RejoinBothOut` | as `FixRejoin2`, both links failing (finding 9) | violates `OneRunPerSpotAtRest` | violates `OneRunPerSpotAtRest` | 200,587 | 30 steps | 6 s |
| `EncounterRuns_RejoinNoContact` | as `FixRejoin` without `contact`: windows run on through the silence before a failure is noticed | violates `OneRunPerSpotAtRest` | violates `OneRunPerSpotAtRest` | 13,812 | 21 steps | 3 s |
| `EncounterRuns_Load` | 2 games, one trigger, the same encounter, a loading screen, fixes `rejoin` and `contact`, `Together` (finding 5) | violates `OneRunPerSpotAtRest` | violates `OneRunPerSpotAtRest` | 1,732 | 17 steps | 2 s |
| `EncounterRuns_FixLoad` | as `Load`, fix `frames` (in the code) | pass | pass | 1,300 | 21 | 1 s |
| `EncounterRuns_FixLoad3` | 3 games, one trigger, the same encounter, a link failure (the third game's) and a loading screen, every fix; simulated, 20,000 behaviours (exhaustive locally: 56,270,150 states, depth 55, 18 min, no error) | pass | pass | 1,305,770 drawn | - | 14 s |
| `EncounterRuns_FixLoad4` | 4 games, one trigger, the same encounter, a link failure and a loading screen, every fix; simulated, 20,000 behaviours | pass | pass | 2,010,627 drawn | - | 24 s |
| `EncounterRuns_NoTalk` | as `FixTalk`, every fix but `talk` (finding 2) | violates `OneRunPerSpotAtRest` | violates `OneRunPerSpotAtRest` | 2,053 | 19 steps | 2 s |
| `EncounterRuns_FixTalk` | 2 games, one trigger, different encounters, a conversation through a window; every fix | pass | pass | 2,140 | 21 | 2 s |
| `EncounterRuns_FixTalkSame` | as `FixTalk`, the same encounter | pass | pass | 1,548 | 21 | 2 s |
| `EncounterRuns_NoSame` | as `FixFight`, every fix but `same` (finding 4) | violates `OneRunPerSpotAtRest` | violates `OneRunPerSpotAtRest` | 624 | 15 steps | 2 s |
| `EncounterRuns_FixFight` | 2 games roll the same fight at one trigger, each actor may hurt its player first; every fix | pass | pass | 1,233 | 21 | 2 s |
| `EncounterRuns_NoUnique` | as `FixUnique`, every fix but `unique` (finding 7) | violates `SameRunsEverywhereAtRest` | violates `SameRunsEverywhereAtRest` | 1,318 | 21 steps | 1 s |
| `EncounterRuns_FixUnique` | 3 games, the chain's ends roll the same named character's encounter; every fix | pass | pass | 3,517 | 25 | 2 s |
| `EncounterRuns_NoChain` | as `FixChain`, every fix but `chain` (finding 1) | violates `NoEmptySpotAtRest` | violates `NoEmptySpotAtRest` | 256,244 | 27 steps | 11 s |
| `EncounterRuns_FixChain` | 3 games, three triggers in a chain; every fix | pass | pass | 359,389 | 38 | 16 s |
| `EncounterRuns_FixChain4` | 4 games in a chain (the fourth at the middle trigger), the same encounter, a conversation; every fix; simulated, 20,000 behaviours | pass | pass | 2,037,727 drawn | - | 28 s |
| `EncounterRuns_FixChainApart4` | as `FixChain4`, different encounters; simulated, 20,000 behaviours | pass | pass | 2,053,239 drawn | - | 27 s |
| `EncounterRuns_FixRejoinApartSame` | finding 9, the same encounter; every fix | pass | pass | 15,002 | 31 | 2 s |
| `EncounterRuns_FixRejoinApart` | finding 9, different encounters, every fix: every game shows both runs (`OneRunPerSpotAtRest` not checked) | pass | pass | 20,838 | 31 | 2 s |
| `EncounterRuns_RejoinApartFixes` | as `FixRejoinApart`, `OneRunPerSpotAtRest` only: two encounters side by side stay (a protocol change, 1.0) | violates `OneRunPerSpotAtRest` | violates `OneRunPerSpotAtRest` | 19,983 | 27 steps | 2 s |
| `EncounterRuns_Save` | 2 games, one trigger, the same encounter, a save loaded; every fix but `same` (finding 10) | violates `SameRunsEverywhereAtRest` | violates `SameRunsEverywhereAtRest` | 4,861 | 16 steps | 2 s |
| `EncounterRuns_NoSettle` | as `FixSave`, every fix but `settle` (finding 10) | violates `NoEmptySpotAtRest` | violates `NoEmptySpotAtRest` | 16,670 | 22 steps | 3 s |
| `EncounterRuns_FixSave` | as `Save`, every fix | pass | pass | 14,588 | 29 | 2 s |
| `EncounterRuns_SaveApart` | as `Save`, different encounters, every fix: every game shows both runs (`OneRunPerSpotAtRest` not checked) | pass | pass | 17,630 | 28 | 3 s |
| `EncounterRuns_FixRefuse` | 2 games, one trigger, the same encounter, two reports refused; every fix | pass | pass | 1,098 | 25 | 2 s |
| `EncounterRuns_FixApart` | 2 games, one trigger, the same encounter, crossing at different times, a conversation and a loading screen; every fix | pass | pass | 6,192 | 23 | 3 s |
| `EncounterRuns_Fixed3` | 3 games, one trigger, the same encounter, crossing at different times: a fight, a conversation, a link failure, a loading screen, a save and a refusal; every fix; simulated, 20,000 behaviours | pass | pass | 1,565,127 drawn | - | 17 s |
| `EncounterRuns_Fixed3Apart` | as `Fixed3`, different encounters (`OneRunPerSpotAtRest` not checked); simulated | pass | pass | 1,667,713 drawn | - | 19 s |
| `EncounterRuns_Fixed4` | as `Fixed3`, 4 games; simulated, 20,000 behaviours | pass | pass | 2,189,658 drawn | - | 27 s |
| `EncounterRuns_SaveSpread` | as `FixSave`, the actors standing apart (`Spread`); every fix but `marks` (finding 11) | violates `OneRunPerSpotAtRest` | violates `OneRunPerSpotAtRest` | 9,650 | 18 steps | 2 s |
| `EncounterRuns_FixSaveSpread` | as `SaveSpread`, every fix | pass | pass | 20,974 | 29 | 4 s |
| `EncounterRuns_FixFightSpread` | as `FixFight`, `Spread`; every fix | pass | pass | 1,809 | 21 | 2 s |
| `EncounterRuns_Fixed3Spread` | as `Fixed3`, `Spread`; every fix; simulated, 20,000 behaviours | pass | pass | 1,594,682 drawn | - | 17 s |
| `TerminalSwitch_Two` | 2 games, 2 buttons, 2 leaves, 1 switching off | pass | pass | 230,088 | 28 | 28 s for all seven |
| `TerminalSwitch_Old` | as `Two`, a friend has it on from before | pass | pass | 88,488 | 26 | |
| `TerminalSwitch_Three` | 3 games, 1 button, 1 leave, 1 switching off | pass | pass | 435,088 | 24 | |
| `TerminalSwitch_Unshared` | 2 games, 1 button, not shared | violates `WorksAtRest` | violates `WorksAtRest` | | | |
| `TerminalSwitch_OldUntold` | 2 games, 1 button, only a use in the session told | violates `WorksAtRest` | violates `WorksAtRest` | | | |
| `TerminalSwitch_Early` | 2 games, 1 button, called while it loads | violates `LooksRight` | violates `LooksRight` | | | |
| `TerminalSwitch_GlobalFirst` | 2 games, 2 buttons, 1 leave, the global first | violates `NeverStranded` | violates `NeverStranded` | | | |
| `NpcLoan_One` | 1 friend, 3 presses, 1 unload, 1 load, 1 leave | pass | pass | 22,356,692 | 58 | 3 min 59 s |
| `NpcLoan_TwoPress` | 2 friends, 3 presses | pass | pass | 3,303,982 | 43 | 43 s |
| `NpcLoan_TwoAway` | 2 friends, 2 presses, 1 unload, 1 leave | pass | pass | 3,918,827 | 41 | 52 s |
| `NpcLoan_TwoLoad` | 2 friends, 2 presses, 1 load | pass | pass | 27,872,636 | 58 | 5 min 46 s |
| `NpcLoan_Three` | 3 friends, 2 presses | pass | pass | 3,310,036 | 38 | 1 min 9 s |
| `NpcLoan_NoLoan` | another runner's name is a refusal, as today | violates `SharedOnce` | violates `SharedOnce` | 57 | 4 steps | 0 s |
| `NpcLoan_NoGiveBack` | a runner with no effect keeps it | violates `LentForAnEffect` | violates `LentForAnEffect` | 133,986 | 13 steps | 3 s |
| `NpcLoan_NoAskAgain` | a press the NPC came back from isn't asked again | violates `CalmIsRun` | violates `CalmIsRun` | 42,270 | 14 steps | 2 s |
| `NpcLoan_NoDeath` | a death while it is unloaded at its maker is forgotten | violates `DeadAtMaker` | violates `DeadAtMaker` | 1,185 | 8 steps | 1 s |
| `NpcLoan_NoLoadEnd` | a load says only what the maker itself runs is over, as today | violates `NoGhost` | violates `NoGhost` | 1,431 | 6 steps | 1 s |
| `NpcLoan_NoGranted` | as `TwoLoad`, a loan may come before the share's grant | pass | pass | 21,909,476 | 58 | 4 min 17 s |

The `WeaponFire` rows are from a local run with 2 workers (a soak had the host). The `EncounterRuns` rows are from a local run with 2 workers (the rig was in use). The `QuestStage`, `KillLoot` and `Workshop` rows, and the counts and times of `ItemPickup_FixOffers`,
`ItemPickup_FixUnblocked` and `ItemPickup_Fixed` (since `HelloPending`, "A note on the link model"), are from a local
run (8 workers on 16 cores); the counts of a model that passes are the same anywhere, the times are not.

TLC runs with one worker per core, so the counts of a model that stops at a violation vary a little from run to run
(the trace's length does not). `ItemPickup_FixOffers` has one drop where `ItemPickup` has two, to keep it small: the
finding needs only one.

## Model-driven tests of the code

The models above are only as good as their match with the code. Two tools keep that match checked: unit tests that
replay the model's behaviours against the real code (this section), and a checker of real runs' logs (the next one).

Three specs have them. TLC simulates `<Spec>Gen.tla` (the spec's `Next`, plus a history of its steps: what each read
or sent and the state after it), and `tools/tla/vectors.py` turns each distinct behaviour into lines of
`tests/<Spec>Vectors.h`, which a replay test in F4MPTests drives through the real code:

| Spec | Replay test | Real code it drives | Compared after every step |
| --- | --- | --- | --- |
| ItemPickup | `tests/ItemPickupReplayTests.cpp` | `DropStore`; the `Server` over a fake transport | the book (`sBook`); what each game is sent |
| JoinSync | `tests/JoinSyncReplayTests.cpp` | two games' `LootSync::Loot` and its ledger (`ContainerLedger.h`); the `Server` and its session file | each game's count, waiting changes, request and world; what each game is sent |
| ContainerDoor | `tests/ContainerDoorReplayTests.cpp` | two games' `LootSync::Loot`; `DoorShare` (`OnLook`, `Book`, `Heard`); the `Server` | each copy of the container, what each player carries, each door and its watcher; what each game is sent |

Each spec's "Replay tests" section says what stands in for the game code round them, and where the model's abstraction
and the code part (steps a replay leaves out or reads differently).

```sh
export TLA2TOOLS=/path/to/tla2tools.jar
tools/tla/vectors.py ItemPickup            # rewrite tests/ItemPickupVectors.h (seed 1, 400 behaviours per model)
tools/tla/vectors.py ItemPickup --check    # exit 1 if the committed vectors aren't what the model gives now
tools/tla/vectors.py ItemPickup --traces 30000 --seed 7 --out big.txt
F4MP_TLA_VECTORS_ItemPickup=big.txt build/windows/x64/releasedbg/F4MPTests.exe "model's item pickups"
```

How it catches drift: a change to the model changes the vectors, so `tla.yml` fails (`--check`) until they are
regenerated, and then F4MPTests says whether the code still agrees; a change to the code that the model doesn't know
fails F4MPTests on the step where they part (the test prints the behaviour and the step). A disagreement is a bug in one
of the two: the failing test is its reproduction. Results so far, the committed vectors, with no
disagreement on any side: ItemPickup's 365 behaviours (2,437 server steps; before its link lost what goes to a closed
connection, 8,539 more on a local run, seed 7); JoinSync's 785 on the games (11,670 steps) and the 394 without the
world-state budget on the server (5,640 steps); ContainerDoor's 813 (10,339 steps). ContainerDoor's finding B is
among them (a friend's door report refused and never taken again): the code does what the model does there. Its
container model has fix `reorder`, which the code has since finding A was fixed: 146 of its 390 behaviours take an item
back out of a player's inventory, 23 take a put-back item out of the container again, and the code does each as the
model does.

Another spec gets the same: a `<Spec>Gen.tla` with its history, a formatter in `vectors.py`, and a replay test
(`tools/check-files.sh` checks the pieces are there and that `tla.yml` checks the vectors). The next candidates are
QuestStage's `StageLog.h`, KillLoot's `NpcHold.h`, `CopyKill.h` and `XpClaim.h`, and Workshop's game-free parts (their
sections, "Replay-testable code").

## Checking a real run

Both games and the server log a `[tla]` line for each step of `ItemPickup.tla` they take (`src/game/Drops.cpp`,
`src/net/Session.cpp`, `common/Server.cpp`: a drop, a report, a press, an answer, a take, a reset, a hello, a record),
players by number and drops by id and nonce. `tools/tla/logtrace.py` reads them, writes the run as a TLA+ module, and
has TLC look for a behaviour of the model that takes exactly those steps (`ItemPickupTrace.tla`: each step either is
the next line of one log, as the action it names with the effect it says, or is one of the steps no log shows: the
engine's pickups, copies placed, a player picking up an ordinary item). The logs' clocks may be apart by `--tol` ms
(default 1000); the order between games and the server comes from the messages.

After a rig run or a soak, with both plugin logs (the host's holds the server's lines when a game hosts; give a
dedicated server's log as well):

```sh
export TLA2TOOLS=/path/to/tla2tools.jar
tools/tla/logtrace.py host/F4Multiplayer.log vm/F4Multiplayer.log
```

- `pass: the run fits the model and ends clean (...)`: exit 0.
- `misfit: the first 20 events fit the model; event 21 doesn't: the server, host.log:1234: claim player=3 drop=12
  op=take result=granted`: exit 1. The code took a step the model has no room for: a bug, a change the model needs, or
  a line missing. Look at that line and the ones before it in each log.
- `dupe: the run fits the model, and every behaviour of the model that fits it ends with an item in two places or in
  none`: exit 1. A dupe or a loss the model explains, step by step; `--keep DIR` keeps the module, the model and TLC's
  output (`TraceDone.out` holds a behaviour that fits).

It stops at a load (the model has none) and leaves out gifts, quest items and scrapped drops; each drop is one model
item, followed by lineage. What the server sends a game between that game dropping its link and the server reading its
new hello is lost on the closed connection (`ItemPickup.tla`'s `HelloPending`, see "A note on the link model" below);
before the model had that, a run with a broadcast in that window was a false misfit at the rejoined game's welcome (the
`stale-on-rejoin` sample). `specs/tla/trace` holds four hand-written
runs that CI checks (`--samples`): one that fits, one where the server grants a drop twice (misfit), finding 3 below
(dupe), and a grant lost on a closed connection (pass).

## ItemPickup: what is modelled

Two games and a server (the dedicated server, or the one in the host's game: the host's own game is one of the players,
on a loopback link that doesn't drop, so it is a player outside `Fragile`; most models make both links fragile, which
covers every behaviour of a host too, and more). Links are Steam's reliable messages on one channel each way, which
arrive in order or not at all (`src/steam/SteamTransport.cpp:21-30`, `SEND_RELIABLE`); ENet's reliable channel orders
too. So each direction is a sequence; delay is a message staying in it while other things happen. A link that fails
loses what is still in it (see the link actions below).

One id stands for a drop's nonce (the giver's number, `DropBook::Record::made`) and its drop id (the server's,
`DropStore::Add`): there is one id per nonce, so nothing is lost by merging them.

### Variables

| Variable | Meaning | Code |
| --- | --- | --- |
| `inv[g][i]` | how many of item `i` are in player `g`'s inventory | the engine's inventory |
| `gnd[g][i]` | how many lie loose and unblocked in `g`'s world (an ordinary item: their own drop before its swap, one given back) | the engine's references |
| `limbo[g][i]` | taken by the engine's pickup, not yet in the inventory, no longer tracked | `Drops.cpp:927-928` ("gone from the world, but not (yet) to us") |
| `cState[g]` | `in` (welcomed), `joining` (hello sent) or `out` (no link) | `src/net/Session.cpp` `welcomed`, `OnDisconnected` 1223 |
| `pend[g]`, `pendRep[g]` | our drops settling / reported, until the server's answer | `Drops.cpp` `Pending` 119-132 |
| `lyingV[g]` | what lies in the session as our game heard it | `Drops.cpp` `lying` 135 |
| `copies[g]` | blocked copies placed in our world | `Drops.cpp` `copies` 147, `PlaceCopies` 590 |
| `claims[g]` | claims waiting for an answer | `DropBook::Claims` (`DropBook.h:231`) |
| `unconf[g]` | our swapped drops not yet heard of as lying | `DropBook::Unconfirmed` (`DropBook.h:512`) |
| `picked[g]` | copies picked up past a block that failed | `Drops.cpp` `pickedUnblocked` 167, 1033-1041 |
| `taking[g]`, `takeSt[g]` | the one take being finished, and how far the engine got | `Drops.cpp` `Take` 170-182, `StartTake` 861, `FinishTake` 910 |
| `made[g]`, `took[g]` | our world's record of the session's transfers | `DropBook::Record` (`DropBook.h:551`) |
| `dItem[n]`, `dOwner[n]`, `nextD` | which item drop `n` is, whose | `DroppedItem` (`Protocol.h:1370`) |
| `sIn[g]` | the server has `g` welcomed | `Server.cpp` `Player::welcomed` |
| `sBook[n]`, `sTaker[n]` | the server's book: `offer`, `lying`, `taken` (by `sTaker`) or `none` | `DropStore` `offers`/`lying`/`taken` (`DropStore.h:362-364`) |
| `c2s[g]`, `s2c[g]` | the two directions of `g`'s link | `SteamTransport.cpp`, `Net.cpp` |
| `nClaims`, `nDisc` | bounds: claims sent, link failures | - |

The constants: `Players`, `Items`, the bounds `MaxDrops`, `MaxClaims` and `MaxDisconnects`, `Fragile` (whose link can
fail), `Givers` (who drops items: fewer than everyone rules a finding out without changing what the code does), the
switches `Unblocked` (a copy's activation block can fail) and `LateEngine` (the engine's pickup can land a while after
the copy left the world), and `Fixes` (the suggested fixes to model; `{}` is the code as it is).

### Actions

| Action | Code |
| --- | --- |
| `DropItem`, `ReportDrop` | `Drops.cpp` `NoticeDrops` 745-802, `SettleDrops` 814-851 |
| `LocalPickup` (our player picks up an ordinary item in their own world) | the engine; `SettleDrops` 821-823 forgets an unreported drop |
| `PlaceCopy` | `PlaceCopies` 590-647 (range left out: a copy may simply not be placed yet) |
| `Claim`, `ClaimAgain` | `NoticeActivations` 1015-1047, `DropBook::Claims` (a press again after 5 s with no answer claims again, `DropBook.h:237-250`) |
| `UnblockedPickup` (switch `Unblocked`) | `NoticeActivations` 1033-1045 |
| `EngineTake`, `EngineLate` (switch `LateEngine`), `EngineLateArrive`, `LimboArrive` | the engine's pickup asked by `StartTake` 874-876 and `FinishTake` 924-935 |
| `FinishTake`, `FailTake` | `FinishTake` 910-941, `RecordTake` 886, `FailTake` 901 |
| `RecvWelcome` | `src/net/Session.cpp` 518-541, `Drops::OnWelcome` 1534-1547 (sends the record) |
| `RecvPlaced` | `Drops::OnPlaced` 1335-1394 (our pending drop is swapped and confirmed, or kept) |
| `RecvGone` | `Drops::OnGone` 1396-1480, `StartTake` 861-877, `TakeBack` 953 |
| `RecvList` | `Drops::OnList` 1482-1500 |
| `SrvHello` | `Server.cpp` `welcome` 5206-5225 (a hello again leaves first: `leave` 1737, `DropOffers` 1785) |
| `SrvReport` | `handleReportDrop` 3637-3684, `DropStore::Add` |
| `SrvPlaced`, `SrvKept`, `SrvClaim`, `SrvGiveBack` | `handleClaimDrop` 3686-3722, `DropStore::Confirm`, `Keep`, `Take`, `GiveBack` |
| `SrvRecord` | `answerDropRecord` 3724-3767, `DropStore::Reconcile` (`DropStore.h:190-253`) |
| `ClientDrop` | the client's 20 s timeout or the host's goodbye (`SteamTransport.cpp:286-316`) -> `Session.cpp` `OnDisconnected` 1223 -> `Drops::Reset` 1671-1686: `GiveBackUnconfirmed` 712-727, `DiscardCopies` 1556-1589, `OnGameLoaded` 1591-1621, `outgoing.clear()` 1681. What the server sent and the game hadn't read is lost; what the game sent may still reach a server that still has it. |
| `ServerDrop` | the server's 20 s timeout (`SteamTransport.cpp:177-183`) -> `leave` (`DropOffers`). What the game sent and the server hadn't read is lost. |
| `Rejoin` | a new hello. Steam keeps one connection per friend, so a hello reaching a server that still has us comes after what we sent before it (`Server.cpp:5206-5212`); with ENet the old connection's messages can be lost instead, which `ServerDrop` before `Rejoin` covers. |

A player whose link fails is out of the session until they rejoin. `MaxDisconnects` bounds the failures: one is counted
per episode, whichever end notices first, and a rejoin that fails before its welcome is one more (without that a game
could rejoin and fail for ever, each time with one more hello on its way, and the state space would have no end).

### What "one place" means

Each game has its own world, so an item the server thinks is elsewhere can still be in a game. The properties count
what a player could keep in their own game:

- in their inventory (`inv`), or on its way there (`limbo`, a `late` take);
- lying loose and unblocked in their world (`gnd`): their own drop before it was swapped, or an item given back to their
  world. They can pick it up and keep it.

A blocked copy is not something a player can keep: only a grant from the server lets their game pick it up. A drop the
server has `lying` counts as one place (`Lying(i)`): anyone may claim it, and exactly one will get it.

- `NoDupeAtRest`: once nothing is left to happen (everyone in the session at both ends, no message in flight, no take
  or drop half done: `Quiescent`), each item is kept in at most one place: `Held(i) + Lying(i) <= 1`.
- `NoLossAtRest`: ... and in at least one.
- `ViewsAgreeAtRest`: views converge: at rest every game's `lying` is the server's.
- `NoDupeEver` (in no model): never kept in two games even for a moment. It fails on harmless transients (an
  unblocked pickup taken back once the answer comes), which is why the main properties are judged at rest. A player
  who stays away is not at rest; rejoining is always possible.

### Left out

Loading a save (the record after a load works as after a welcome; a save holds a pending take's or an unblocked
pickup's state as it stood); the server's refusals past its share (`kFull`, `kOwnerFull`: the giver keeps the item);
gifts in containers (`bContainerGifts`); scrapping a copy in workshop mode; another character's world; the session file
and a server restart; copies' range, placement and block timing (a copy may simply not be placed yet); claims dropped
past `Claims::MAX_OUT` (8); `TakeBack` failing (counted as `dupRisk` in the code; the model takes the item back whenever
it is there).

## ItemPickup: findings

Each finding's model runs the code as it is (`Fixes = {}`); the traces are in `traces/`. Each finding also has a
suggested fix, modelled behind `Fixes`, and a `pass` model that runs the finding's setting with that fix on
(`ItemPickup_Fix*.cfg`); `ItemPickup_Fixed.cfg` runs all four together with both switches on (two drops, three claims,
one link failure).

### 1. A give-back while a friend takes the item (known: DESIGN.md, "Left open")

`ItemPickup.cfg`, `NoDupeAtRest`:

1. p1 drops the item; it comes to rest and is reported (`SettleDrops` 814-851). The server offers it to p1 alone
   (`handleReportDrop` 3637-3684, `DropStore::Add`).
2. p1's game swaps it for a copy: the real item is deleted, `record.Made`, `kPlaced` sent, the drop kept in
   `Unconfirmed` (`OnPlaced` 1335-1394).
3. The server reads the `kPlaced`: the drop lies in the session for everyone (`DropStore::Confirm`,
   `Server.cpp:3701-3708`), and the server tells both games.
4. p2 hears it first, places a copy, claims it and is granted it (`DropStore::Take`).
5. p1's link fails at p1's end (its 20 s timeout) before p1 has read the server's answers, which are lost.
   `Drops::Reset` gives every unconfirmed drop back to p1's world and unmakes it in the record (`GiveBackUnconfirmed`,
   `Drops.cpp:712-727`): the item lies at p1's feet again, a real one.
6. p1 rejoins. The hello on the same connection makes the server `leave` and welcome again (`Server.cpp:5206-5225`);
   p1's record lacks the drop, so the server counts `dupRisk` (`DropStore.h:245-246`) and can't undo p2's take. p2
   reads its grant and finishes the take.

At rest p1 has the item on the ground and p2 in the inventory. The link may as well fail before the server reads the
`kPlaced` (it still reads what p1 sent before), and p2 may claim after the failure: every order gives the same. DESIGN.md
already lists it.

Suggested fix (`"offers"`): treat a swapped drop as gone from the giver's world, as a gift is: no give-back on reset,
`made` kept, and the server keeps a loose offer when its giver leaves (`DropOffers` keeps it, as it does a gift's); the
giver's next record then confirms it (lying) or, if the swap never happened, withdraws it.

Rig repro (giver: the VM's game, taker: the host's): stand side by side. On the VM, drop a weapon (`dropitem <base>`, as
from the Pip-Boy) and, as soon as its log says `Drops: drop N is the session's: ... makes way for a copy` and before it
hears the drop lie there (one round trip), `net drop` on the VM (the session ends there and rejoins in about 5 s; the
server reads the kPlaced, then the goodbye). In those 5 s the host presses E on the copy at the VM's stand-in's feet. YES
when the VM's log says `may not have reached the server before we left; it is ours again`, the host's says `took drop N`,
and after the rejoin the server's log says `holds 1 items someone else holds too`, with the item in both games (on the
VM's ground or inventory, in the host's inventory). The window is one round trip, so it may take several tries; the
timing is the rig's, the sequence is the finding's.

### 2. A second grant overwrites the take being finished (new)

`ItemPickup_TakeOverwriteDupe.cfg` (dupe) and `ItemPickup_TakeOverwrite.cfg` (loss), both with no link failure.
`Drops::StartTake` (`Drops.cpp:861-877`) sets `taking = Take{...}` whatever it held. `taking` is one slot, and a take
stays in it until `FinishTake` (`Drops.cpp:910-941`) sees the item in the inventory, in that frame's `Drops::Frame` or a
later one (it checks every `TAKE_EVERY` = 250 ms, up to `TAKE_TRIES` = 4). `OnGone` only skips a grant for the drop
already being taken (`Drops.cpp:1444`), not for another. Each frame the session handles every packet that came before
`Drops::Frame` runs (`src/net/Session.cpp` `Frame`: the client's events, then `Drops::Frame` at 1965), so two grants to
the same player that arrive together (two takes pressed in quick succession and answered in the same moment, or bunched
by the network) both start a take before the first is finished, and the first is dropped:

- If the first item reached the inventory, it is never recorded (`RecordTake` 886 is not called). Trace
  (`TakeOverwriteDupe`): p1 presses Take on two copies and, 5 s later with no answer, presses the first again
  (`DropBook::Claims`, `DropBook.h:237-250`). The server grants the first; p1's engine picks it up; the second grant
  overwrites `taking`; the second take finishes. Then the server answers the repeated claim with the same grant
  (`Server.cpp:3720-3721`: someone's already, naming the taker). `OnGone` sees a grant to us that isn't `ours` (the
  claim was answered) and isn't in the record, so it sends `kGiveBack` (`Drops.cpp:1447-1459`): the item lies there
  again for everyone while p1 has it. Without the repeated claim the same happens at p1's next welcome or load: the
  record lacks the take, and `Reconcile` lays it out again (`DropStore.h:238-243`).
- If the engine hadn't finished the first pickup (why `FinishTake` tries again), nobody tries again: the copy stays in
  p1's world, blocked and no longer in `copies`, while the server says p1 took it. Trace (`TakeOverwrite`): the item ends
  in no inventory and lying nowhere, a loss (until p1 rejoins or loads, when the record, lacking it, lays it out again).

Suggested fix (`"takequeue"`): don't start a take while another is being finished: keep the grant (a queue of grants,
or keep the copy and its grant and start it once `taking` is empty), or finish and record the current take first. The
model's fix makes such a grant wait.

Rig repro (giver: the host, taker: the VM). Both grants must reach the VM's game in one frame, so the server has to
answer both claims at once: on the rig's link a grant comes back within a frame or two of its press, and the hosted
server runs on its own thread (a stall of the host's game doesn't hold it). So run the session on the dedicated server
(`F4MPServer.exe` on the host PC, both games joined to it). The host drops two different weapons a step apart
(`dropitem`, with a step of real movement between them); the VM's player walks up to them. Suspend the server's process
for 2 s (a hitch of the server, not of either game: `NtSuspendProcess`/`NtResumeProcess` from PowerShell), and while it
is suspended the VM looks at the first copy (A) and presses E, then at the second (B) and presses E. On resume the server
reads both claims in one poll and sends both grants back to back. YES when the VM's log has `took drop B` and no `took
drop A` while the VM's inventory holds A's item (the dupe shows at the next welcome: `net drop` on the VM, and after the
rejoin the server's log says `lacks 1 it was said to hold (lying there again)` and the host's `drops` lists A lying), or
when A's copy stays in the VM's world, blocked, with no `took drop A` (the loss). NO when both are taken and recorded.

### 3. A copy picked up past a failed block is kept through a link failure (new)

`ItemPickup_Unblocked.cfg` (switch `Unblocked`; one giver whose link holds, so finding 1 can't happen). When a copy's
block hadn't taken, the press picks it up and the game claims it and notes it in `pickedUnblocked`
(`Drops.cpp:1033-1045`); `OnGone` then records it (ours) or takes it back out of the inventory (someone else's,
`Drops.cpp:1465-1474`). But `Drops::Reset` clears `pickedUnblocked` (`OnGameLoaded`, `Drops.cpp:1598`) without taking
the item back or recording it. Trace: p2's drop lies in the session, p1 picks its copy up unblocked and claims it, p1's
link fails before the answer; at the rejoin p1's record lacks the take, so the item lies there for everyone (in the
trace the claim was lost with the link and the drop never left `lying`; had it been granted, `Reconcile` lays it out
again, `DropStore.h:238-243`), while p1 has it in the inventory. A load does the same (the save holds the
item, and the claim is forgotten). How often a block fails is the engine's; the code counts and warns
(`unblocked=` in `net status`, `Drops.cpp:1039-1040`).

Suggested fix (`"unblocked"`): on reset (and before a load replaces the world), take every `pickedUnblocked` item back
out of the inventory (`TakeBack`), as `OnGone` does for someone else's grant; or block saves while one is outstanding.

Rig repro: first, does a block ever fail? Look for `although its activation was blocked` in the plugin logs of soaks and
of players' reports, and for `unblocked=` above 0 in `net status`. If it never shows, step one of the trace isn't reached
in practice and the finding is moot. If it does (note where and on what item): the host drops that item, the VM presses
E on its copy and `net drop` on the VM at once (before the grant, one round trip). YES when the VM's log has the
`although its activation was blocked` warning, no `took drop N` before the drop, and after the rejoin the host's `drops`
lists N lying while the VM's inventory holds the item.

### 4. A take given up while its item is on its way (hypothesis)

`ItemPickup_Late.cfg` (switch `LateEngine`), no link failure. `FinishTake` judges a take done only when the copy has
left the world and the player's count of its base rose by the drop's count (`DropBook::JudgeTake`, `DropBook.h:161`).
If that hasn't happened after `TAKE_TRIES`, `FailTake` sends `kGiveBack` (`Drops.cpp:901-908, 937-940`), even when the
copy is already gone from the world (`Drops.cpp:927-928`, "gone from the world, but not (yet) to us"). If the item then
counts in the inventory, it is in two places. The model's version is the engine delivering late; a likelier one in play
is the count: a player who uses, drops or fires items of the same base in that second (taking ammo of the type they are
firing, a stimpak used at once) keeps the count from rising by the drop's count, so the take is judged not done and
given back though the item came.

Suggested fix (`"late"`): don't give back a take whose copy has left the world; wait for it (and record it as taken at
reset), and judge the take by the item itself (the copy's reference in the inventory, or the stack `ItemCopies` finds)
rather than by the count. The code's reason for the count, a copy whose cell unloaded, would need its own check
(the copy's reference unloaded, not taken).

In the code since (the count variant): a take whose copy left the world inside our player's own pickup of it (`Drops`'
`PickUp`, the engine's pickup running there and then: the rig's ~3500 takes were all judged in the frame that started
them) is taken whatever the count says (`DropBook::JudgeTake`'s `a_pickedUp`). The window it closes is that frame: the
take starts as the grant's packet is heard and is judged in `Drops::Frame`, and between them `WorldSync` can take items
of the same base back out of our player's inventory (a friend's container take numbered before ours, `Reordered`), or
a lost gift can. A copy that leaves the world outside our pickup (its cell unloaded, or the engine delivering late as
the model has it) is still judged by the count, so `ItemPickup_Late` still finds the model's version: the rig never saw
the engine deliver late. `takenShort=` in `net status` counts takes judged by the pickup with the count short.

Rig repro (giver: the host, taker: the VM, the count variant): the VM's player carries a 10mm pistol with a few rounds
and the host drops a stack of 10mm rounds (`dropitem 0001F276 50`) near them. The VM presses E on the copy while firing
the pistol (the fire button held, real input), so its 10mm count falls while the take is judged. YES when the
VM's log says `the take of drop N ... didn't finish (copy gone, carried X of Y before); it lies there again`, the host's
`drops` lists N lying again, and the VM's inventory holds the 50 rounds (less what it fired). NO when the take is
recorded (`took drop N`). The same with a stimpak used from the favourites within a second of pressing E on a dropped one.

### 5. One player's drops fill the server's cap: their next drops lie in their world alone (GitHub #805)

`ItemPickup_Cap.cfg`, `GivenAtRest` (switch `PerOwner`: the server's cap on one player's drops lying or offered,
`DropStore::Limits::perOwner`, 256 in the code, 1 in the model; a game never has more drops awaiting an answer than
that, `MAX_PENDING` 32). Player 1 drops an item, it is swapped for a copy and lies there for everyone; they drop
another, and the server refuses it (`kOwnerFull`: `kDropPlaced` with no drop id). Their game leaves the item on its
ground, theirs alone (`Drops::OnPlaced`), and says so once a session (`drops.not_given`). Player 2 never sees it. A
drop stays until someone takes it, with the session, so a player who sheds junk on the road and never picks it up
fills the cap in a long playthrough; from then on nothing they drop is seen by anyone else, while their friends' drops
still are. This is the report's picture, and the host's log attached to it shows it: the saved session holds 447
drops, 256 of them player 1's (the host), and each of the host's drops that day is `result=refused`
(`[tla] s report player=1 ... result=refused`, `server: 447 items dropped for others lie in the session (256 of player
1); not keeping more`), while the joiner's are placed. No race: the other traces the model has for a drop not seen
(a link failure, a claim) are not in the log.

Fixed in the code (fix `evict`, `DropStore::Add`): at a cap the oldest loose drop lying there makes way, gone for
everyone (`kDropGone`, taker 0: every game's copy goes): the owner's own at their cap, anyone's at the session's
(1024). An offer never makes way (its item is still in its dropper's world), nor a gift (in a container), so with only
those at the cap a drop is still refused. The item that made way is gone, as a dropped item left in a cell the game
resets is; it is the oldest nobody took. `ItemPickup_FixCap.cfg` passes (`NoLossAtRest` counts it as gone by design).

### Seen, and left as they are

- A player who is granted a take and whose link fails before the grant arrives has the item nowhere until they come
  back (their record lacks it, and `Reconcile` lays it out again, `DropStore.h:238-243`). One who never comes back
  leaves it `taken` by them for good. The properties are judged at rest, which a player who stays away is not.
- Dropping or using an unblocked pickup before its answer (then `TakeBack` fails and the code counts `dupRisk`,
  `Drops.cpp:1469-1472`) is not modelled.

## LoosePickup: what is modelled

Every game holds its own copy of a placed reference (`lies[g][i]`). A pickup is the engine's, at once, in the picker's
world (`has[g][i]`); WorldSync pairs it with the activation and queues `kReportPickup` (`WorldSync.cpp` `MatchPickups`
1858-1883), which goes only while welcomed and out of the opening (`src/net/Session.cpp` `SendWorldEvents` 1338-1345:
packets taken out at other times are dropped). The server keeps the first report of each reference (`handlePickup`,
`Server.cpp:3297-3311`; `picker[i]`) and relays it to the others, whose games disable their reference if it lies there
and leave one in an inventory alone (`TryApplyPickup`, `WorldSync.cpp:2548-2610`). A joiner's world state lists the
session's pickups less its own (`Server.cpp:1318-1326`). `Budget` lets the server drop a report (`allowEvent`
1175-1188, `withinShare` 1221-1236, the table's size). `Pickers` limits who picks up (one player rules the race out, to
see the other causes on their own). Invariants: at rest, an item someone carries is carried by nobody else and lies in
no game (`NoDupeAtRest`), and one nobody carries still lies everywhere (`NoLossAtRest`). The per-player loot rule
(`bPerPlayerLoot`), plants and quest items are left out.

## LoosePickup: findings

All three are dupes of the same kind: a pickup is the engine's, at once, and the report comes after, so anything that
loses or ignores the report leaves the item in the picker's inventory and in the other worlds. `LoosePickup_Calm.cfg`
(one picker, no link failure, every report kept) passes.

- A. Two pickups before either hears of the other (`LoosePickup_Race.cfg`): the server keeps the first and ignores the
  second (`handlePickup`, `Server.cpp:3302-3304`); the second picker's game leaves the one it carries alone
  (`WorldSync.cpp:2591-2593`). Both carry it. Known: DESIGN.md ("Only the first picker is kept", rare). Suggested fix:
  the server answers an ignored report to its sender, whose game takes the item back out of the inventory (as drops do
  with `TakeBack`), or offers it to the first picker. Rig repro: both players stand at one placed item and press E on it
  in the same moment (`key` to both games back to back: `dcfast.sh both`); YES when both inventories hold it.
- B. A pickup while out of the session (`LoosePickup_Offline.cfg`, one picker): the report is made but not sent
  (`SendWorldEvents`), so after the rejoin the friend's world still has the item. The window is a reconnect: the 20 s
  before the game notices the link is gone, and the time until the next welcome. Suggested fix: keep pickup reports
  made while not welcomed and send them after the next welcome in the same session (the server ignores repeats). Rig
  repro: the VM's player stands at a placed loose item (a plugin's, not one dropped this session), `net drop` on the VM,
  and in the 5 s before it rejoins presses E on the item. YES when, after the rejoin, the host's game still shows the
  item where it lay (and the host can pick it up too) while the VM's inventory holds it; the server's log has no pickup
  of it.
  Fixed (no protocol change): `Session::SendWorldEvents` keeps a pickup made while the link is down in a session and
  sends it after the next welcome into the same session, and a pickup sent within 60 s before our game noticed a link
  failure goes again then too (the server ignores repeats; `src/game/LinkOutbox.h`).
- C. A report the server drops (`LoosePickup_Budget.cfg`): `allowEvent` (500 events a second, `Server.cpp:1175-1188`),
  `withinShare` (15000 entries a player a run) and `maxWorldEntries` (`Server.cpp:3302-3304`) drop it silently. Drops are
  outside the event budget for this reason (DESIGN.md, "Reports and claims are not counted against the server's event
  budget"); pickups are not. Real play is unlikely to reach any of the three. Suggested fix: count pickups outside the
  budget too, or answer a dropped one to its sender. Repro: not on the rig (no real play reaches the limits); a server
  test as in `tests/ServerBudgetTests.cpp` ("shares: a junk flood of pickups ...") that checks what the picker's game is
  told shows it.
  Fixed in part (server only): a pickup is no longer counted against the event budget ("budget: a pickup in a second
  full of other events still reaches the friends"). The share and the full table still drop one, so the model still
  violates its invariant.

<!-- JoinSync and ContainerDoor: their own block, so other specs' sections merge around it. -->

## JoinSync and ContainerDoor

| Spec | What it models |
| --- | --- |
| `JoinSync.tla` | Joining and rejoining a session, and the session's numbered container changes: the server's log of them, live changes, world states that catch a game up (asked for at a hello or for a gap, or owed while the player's budget is spent), the session file, and a server that stops and starts again from that file (`common/Server.cpp`, `src/game/ContainerLedger.h`, `src/game/LootSync.h`, `src/game/WorldSync.cpp`, `src/net/Session.cpp`). |
| `ContainerDoor.tla` | Two players at the same ordinary container at once (each game's own copy, moves reported after the fact), and at the same door (the server's kept state, its relay naming the reporter and its answer naming nobody, `DoorShare::Book`, and a game refusing a friend's report when their stand-in is far) (`src/game/WorldSync.cpp`, `src/game/LootSync.h`, `src/game/DoorShare.h`, `common/Server.cpp`). |

Line numbers in these sections are those of `main` at c12a79fe38. As above, every finding is a hypothesis until a rig
run shows it: none has been tried in a game yet.

Results (a local run with one TLC worker, `TLC_WORKERS=1`, whose traces are the ones in `traces/`; CI runs one worker
per core, so its counts and traces can differ a little):

| Model | Bounds and switches | Expected | Got | Distinct states | Depth / trace | Time |
| --- | --- | --- | --- | --- | --- | --- |
| `JoinSync_Calm` | host makes 3 changes, 1 link failure, 1 gap ask, owed world states, no restart | pass | pass | 5,216 | 20 | 2 s |
| `JoinSync_Restart` | host makes 3, 1 server restart, no link failure | violates `NoLossAtRest` | violates `NoLossAtRest` | 1,199 | 12 steps | 1 s |
| `JoinSync_Dropped` | the joiner makes 2, 1 link failure | violates `NoDroppedAtRest` | violates `NoDroppedAtRest` | 170 | 7 steps | 1 s |
| `JoinSync_FixRestart` | as `Restart`, owed world states, fix `rewind` | pass | pass | 2,457 | 18 | 1 s |
| `JoinSync_FixDropped` | as `Dropped`, owed world states, fix `keep` | pass | pass | 1,248 | 16 | 1 s |
| `JoinSync_FixReread` | as `Restart`, owed world states, fix `reread` (the code) | pass | pass | 2,740 | 19 | 2 s |
| `JoinSync_RereadDropped` | as `FixReread`, 1 link failure | violates `NoLossAtRest` | violates `NoLossAtRest` | 24,722 | 15 steps | 3 s |
| `JoinSync_Fixed` | both make 3, 1 link failure, 1 restart, 1 gap ask, owed world states, both fixes | pass | pass | 759,833 | 26 | 38 s |
| `ContainerDoor_ContainerCalm` | one mover, 2 items, 4 moves | pass | pass | 89 | 13 | 1 s |
| `ContainerDoor_Race` | two movers, 1 item, 2 moves | violates `NoDupeAtRest` | violates `NoDupeAtRest` | 27 | 7 steps | 1 s |
| `ContainerDoor_RaceCopies` | two movers, 1 item, 3 moves | violates `CopiesAgreeAtRest` | violates `CopiesAgreeAtRest` | 91 | 10 steps | 2 s |
| `ContainerDoor_FixRace` | as `Race`, fix `reorder` (the code) | pass | pass | 32 | 7 | 1 s |
| `ContainerDoor_FixRaceCopies` | as `RaceCopies`, fix `reorder` | pass | pass | 128 | 12 | 1 s |
| `ContainerDoor_FixRaceMore` | two movers, 2 items, 4 moves, fix `reorder` | pass | pass | 1,052 | 15 | 1 s |
| `ContainerDoor_DoorCalm` | both toggle, 4 toggles, 2 repeats, no refusals | pass | pass | 40,229 | 22 | 3 s |
| `ContainerDoor_DoorRefused` | both toggle, 2 toggles, 1 repeat, `Refusals` | violates `DoorsAgreeAtRest` | violates `DoorsAgreeAtRest` | 43 | 6 steps | 2 s |
| `ContainerDoor_FixDoorRefused` | as `DoorCalm` with `Refusals`, fix `recheck` | pass | pass | 72,525 | 24 | 4 s |

A model that must find a violation checks that invariant only (with `TypeOK`): with several workers TLC reports
whichever violation it meets first, and the expectation must not depend on which.

## JoinSync: what is modelled

Every container change a game reports (`kReportContainer`) is numbered by the server in its log (`containerChanges`,
`takeContainerChange`, `Server.cpp:2936-2958`) and sent live (`kContainerChanged`) to every game that is welcomed, not
owed a world state and not waiting for its hello's answer, the reporter too (2949-2958). A game counts what its world
has (`Ledger::next`); a change that comes early waits (`ahead`) for the ones before it, one below its count is a
duplicate, and its own change, heard back, is counted and not applied again (`Receiver::Deliver`). At a hello the game
asks for every change from its count (`LootSync::Hello`); the server answers with the welcome and a world state
starting there (`containerFirstIndex`), or owes the world state while the player's budget is spent and sends it when
the budget refills. A game whose changes wait behind a gap asks again (`kRequestWorldState` `kGap`). The server writes
its log to the session file when the session changed, checked every 15 s (`Server.cpp:6046-6052`); a server that stops
without writing, and starts again, reads back a log shorter than what the games' worlds have. The answer to a request
that starts below what the game asked for and has nothing counts the game again from there (`Ledger::OnChunk`, the
"rewind", `ContainerLedger.h:135-165`).

A change is a take from or a put into a container; what counts here is that every game's world gets every change of
the session once. Each change is a distinct value (`1..MaxChanges`), so a change applied under the wrong number shows.
The host's game runs the server on loopback: its link never fails, and it restarts with the server. `Makers` says who
makes changes (the host alone keeps the restart finding apart from the other).

### Variables

| Variable | Code |
| --- | --- |
| `has[g][c]` | How many times change `c` went into game `g`'s world (the engine's containers). The maker's is 1 at once. |
| `cState[g]` | The game's session state: `"in"` welcomed (`Session.cpp` `welcomed`), `"joining"` hello sent, `"out"` no link. |
| `next[g]`, `ahead[g]`, `req[g]` | `Ledger::next`, `Ledger::ahead`, `Ledger::requested` (`ContainerLedger.h:220-222`). |
| `log` | `containerChanges` (index 1 is number 0). |
| `saved` | How much of the log the session file holds (written every `saveInterval` when changed, `Server.cpp:941`, 6046-6052). |
| `sIn[g]`, `owed[g]`, `owedFrom[g]` | `Player::welcomed`, `Player::worldStateOwed`, `Player::owedFrom`. |
| `c2s[g]`, `s2c[g]` | The reliable, ordered Steam channel each way. A link failure loses what is on it. |
| `runOf[g]`, `unacked[g]` | Only for the suggested fixes `rewind` and `keep` (below). |
| `restored`, `run`, `counted` | The server's `changesReadBack` (how many changes the file had at this start) and `countedThisRun` (the games, by `Hello::identity`, sent a world state since): fix `reread`, which the code has (finding 1); `run` also for `rewind`. |
| `maker`, `nMade`, `crashLost`, `nDisc`, `nRestarts`, `nAsks` | Bookkeeping and bounds. `crashLost`: changes a restart lost before they were written (a crash's loss, not judged). |

### Actions

| Action | Code | What it does |
| --- | --- | --- |
| `Make(g)` | `WorldSync.cpp` `ContainerWatcher` 1150-1171, `ReportMoves` 1672-1686; `Session.cpp` `SendWorldEvents` 1338-1345; `WorldSync::Reset` 3798-3800 | The change is in our world at once; the report goes only while welcomed (else dropped). The code now keeps one made while not welcomed for the next welcome into the same session (finding 2); the model is the code before that. |
| `RecvLive(g)` | `Session.cpp:784-788` -> `WorldSync::ApplyContainerChange` 3372 -> `Receiver::Live`, `ContainerLedger.h:354-359` | Offered to the ledger: applied, waits, or is a duplicate. |
| `RecvWelcome(g)` | `Session.cpp:518-541`; `Receiver::OnWelcome`, `ContainerLedger.h:283-295` | The same session: the count stays. |
| `RecvWorld(g)` | `Session.cpp:1077-1081` -> `WorldSync::ApplyWorldState` 3191-3226 -> `Receiver::CatchUp`, `ContainerLedger.h:363-373` | `OnChunk` (rewind, strays), then every change offered. Taken before the welcome too. |
| `AskGap(g)` | `WorldSync.cpp:3583-3592`, `LootSync::Due` 561 | Changes wait behind a gap: ask from our count. |
| `ClientDrop(g)` | `Session.cpp` `OnDisconnected` 1223; `LootSync::OnDisconnected` 423 | Our link goes; the count stays ("a reconnect carries on from it"). |
| `Rejoin(g)` | `LootSync::Hello` 366 -> `Receiver::Request`, `ContainerLedger.h:345-349` | A hello asking from our count. |
| `SrvReport(g)` | `Server.cpp` `handleContainer` 2962 -> `takeContainerChange` 2936-2958 | Numbered and sent live to every welcomed game not owed a world state. |
| `SrvHello(g)` | `welcome` 5206-5225 -> `handleHello` 1812-2081 (`giveWorldState`, 2081) | The welcome, then the world state from the hello's count (clamped to the log, 1339), or owed. With fix `reread` (the code): the first one after a restart for a game counting past the file goes back to the file's end (`WorldMsgs`, `sendWorldState`). |
| `SrvGap(g)` | `handleWorldRequest` 5139-5204 (`giveWorldState`, 5195) | The world state from the request's count, or owed (asking again while owed only moves where it starts, 1409-1423). |
| `SrvPayOwed(g)` | `Server.cpp:6002-6011` | The budget refilled: the owed world state goes. |
| `SrvWrite` | `Server.cpp:6046-6052` | The session file is written, the log with it. |
| `SrvRestart` | the session file read back at the server's start (logged at `Server.cpp:848`) | The server starts again from the file; the host's game is welcomed first, with a world as the file had it; every other link is gone. |
| `ServerDrop(g)` | `SteamTransport.cpp:177-183` -> `leave`, `Server.cpp:1737-1742` | The server times the link out; what the game sent and the server hadn't read is lost. |

### What "at rest" means, and the invariants

At rest (`Quiescent`) every game is welcomed at both ends, nothing is on its way, no world state is owed or asked for,
and nothing waits behind a gap. `NoDoubleApply` (always): no change goes into a world twice. `NoLossAtRest`: every
game's world has every change the session numbered. `NoDroppedAtRest`: every change made in a game is in the session's
log, unless a restart lost it before the file had it.

### Left out

- Saves and loads (the save's record of the count, `WorldSync.cpp:3840`; a load's undone moves; `DupWatch`): a game's
  count changes only as above. The host's game after a restart has a world as the file had it (its save is taken to
  match the file); a save that doesn't is the crash's loss, not modelled.
- Container scopes (per-player loot, vendors, kept weapons and armor, built containers, shared storage): every change
  is an ordinary one. A change to a container that isn't loaded waits for it (`LootSync`); here it goes in at once.
- The skip after five asks (`Ledger::Skip`), chunks (`WORLD_STATE_CHUNK` is 4000, more than any model's log), the
  hello-too-often budget (`waitingHello`, `Server.cpp:5550`), another session's id (a different session starts the
  count from 0), the event budget and share (`allowEvent`, `withinShare`), and the fuzz command.
- Dead NPCs, pickups, doors and quest stages in the world state (other specs, or `ContainerDoor` below).

## JoinSync: findings

`JoinSync_Calm.cfg` (the host makes the changes; a link failure, a gap ask and owed world states, no restart) passes:
the count, the live changes, the ledger and owed world states agree. Both findings are new.

### 1. A restarted server gives numbers a rejoining game already counted to new changes, which never reach it

`JoinSync_Restart.cfg`, `NoLossAtRest`, 12 steps (`traces/JoinSync_Restart.out`):

1. The host takes from a container: change 1, numbered #0 (`SrvReport`); the joiner applies it, its count goes to 1.
2. The host's game stops before the session file is written (`SrvRestart`, the file holds nothing): change 1 is lost to
   the session (a crash's loss; it stays in the joiner's world). The joiner's link is gone; its count stays 1
   (`LootSync::OnDisconnected`).
3. The host, back, takes from another container: change 2, numbered #0 again (`Server.cpp:2938`, the log's length).
4. The joiner says hello asking from #1 (`Rejoin`). The log has 1 entry: the world state starts at `min(1, 1)` = 1 and
   carries nothing (`Server.cpp:1339-1354`). The server's "has container changes up to" warning (1335-1337) is only for
   a count past the log's end, so it says nothing.
5. The joiner's `OnChunk` (`ContainerLedger.h:135-165`): the answer starts where it asked, so nothing is counted again.
   Change 2 (#0) never goes into the joiner's world: the container there still holds what the host took. The host has
   the item and the joiner can take it again: a dupe.

The rewind (`OnChunk`, its comment at 123-133) assumes the server's next change comes after the joiner's hello. When
the host (or another player already back) makes changes first, the joiner misses them whatever their number: as many
new changes as it was ahead give the trace above (no rewind, no warning); fewer give a rewind to past the new ones
(the `WorldSync.cpp:3206` warning, counting again from the log's end); more give a world state starting at its count,
past the new ones it lacks. A variant: changes waiting (`ahead`) from before the restart, whose numbers the new log
gives to other changes, go in under those numbers, and the real ones are dropped as duplicates. The test "loot sync:
after the host's game stops without writing its last changes, a friend's next loot still reaches the others"
(`tests/ContainerLedgerTests.cpp:372`) has the joiner say hello before the host's next take, and passes.

Suggested fix (`Fixes = {"rewind"}`, `JoinSync_FixRestart.cfg` and `JoinSync_Fixed.cfg`, pass): the server gets a run
id, new at each start, carried in the world state and live changes. A game keeps the run its count is of and sends it
with a request; the server answers a request of another run from no later than what it read back from the file. A
world state of another run than the count's starts the count again at its first index (nothing waiting from the
earlier run is kept), and a live change of another run than the count's is let go (that run's world state, still to
come, carries it). The model found three gaps in earlier versions of this fix: the run must be taken from the world
state, not the welcome; waiting changes must go; and live changes of the new run before its world state must wait.

Fixed in the code without a run id (no protocol change, server only): a server that read its session back from the file
remembers how many container changes the file had, and the games (by `Hello::identity`) it has sent a world state this
run. The first world state of this run for a game counting past the file's changes, when this run has numbered changes
of its own, is preceded by an empty one at the file's end: the game's ledger counts again from there (the existing
rewind, `ContainerLedger::Ledger::OnChunk`, an answer below what was asked that has nothing), and the world state then
brings this run's changes from there. An older game gets the same from a newer server. In the model this is fix
`reread` (`JoinSync_FixReread.cfg`, finding 1's setting with owed world states, passes), and the vector models
(`JoinSyncGen*.cfg`) have it, as the code does. Left open, both needing the run id above (a protocol change):
`JoinSync_RereadDropped.cfg` (`NoLossAtRest`, 15 steps) is a game whose link fails after its hello went and before the
answer came: the server sent the empty world state into the failing link and takes the game as counted, so the next
hello is answered from where it asks and the host's first changes of the run are lost to it; and a game already
counted this run that loads a save made in the last run, past the file's end (its load's request isn't told apart).
`JoinSync_Restart` keeps `Fixes = {}`: it is the code as it was. Test: "loot sync: after the host's game stops without
writing its last loot, its next loot made before a friend is back still reaches the friend"
(`tests/ContainerLedgerTests.cpp`).

Rig repro (real input; the host's game is ended as a crash would end it): both players stand by two containers A and
B, both loaded in both games. The host takes one item from A, and within 5 s its `Fallout4.exe` is ended
(`taskkill /F`), before the session file is written. The VM's game must not load anything: it notices the link is gone
and stays in its world. The host starts the game, loads the same save and hosts the same session (the server's log
says "loaded the saved session" with the loot changes the file had, `Server.cpp:848`). Before the VM rejoins, the host
walks to B and takes one item. Then the VM rejoins. YES: the VM opens B and the item the host took is still there (the
VM's log has no "counting again" warning, and its "session state" line, `WorldSync.cpp:3222`, starts at the count it
had). NO: B in the VM's game lacks it. (A in the VM's game lacking the first item while the host's A has it is the
crash's loss.)

### 2. A container move made while not welcomed is never numbered (the container twin of LoosePickup B)

`JoinSync_Dropped.cfg`, `NoDroppedAtRest`, 7 steps (`traces/JoinSync_Dropped.out`): the joiner's link fails
(`ClientDrop`); in the reconnect it takes from a container (`Make`): in its world at once, but `SendWorldEvents` sends
world events only while welcomed and drops the rest (`Session.cpp:1338-1345`; `WorldSync::Reset` clears the queue,
3798-3800). After the rejoin (hello, welcome, world state) the change is in nobody's world but the joiner's: the host's
copy of the container still holds the item the joiner carries. The same happens on a dead link before either end
notices: the report goes into a link the server then times out (`ServerDrop` empties `c2s`). The window is the
reconnect: up to 20 s before the game notices, and the time to the next welcome.

Suggested fix (`Fixes = {"keep"}`, `JoinSync_FixDropped.cfg` and `JoinSync_Fixed.cfg`, pass): a game keeps each move
report until it hears its own change back numbered (`Receiver::Deliver`'s own-change branch), and sends again what it
hasn't heard back after the next world state of the same session; the server doesn't number again a report it has
numbered (the model's dedup by change needs a per-game sequence number in the report).

Fixed for a move made while not welcomed (no protocol change): `Session::SendWorldEvents` keeps the player's container
moves and pickups made while the link is down in a session and sends them after the next welcome into the same session
(`src/game/LinkOutbox.h`); dropped when the player leaves, joins another session, loads a save or has been down for 5
minutes (playing alone by then). The server numbers the kept move after the world state it welcomed us with, and its
echo comes back as our own. Not fixed: a move sent into a link that had already failed, unnoticed. It can't simply go
again (the server would number it twice); that needs the per-game sequence number above, a protocol change.
`JoinSync_Dropped` keeps `Fixes = {}`: it is the code as it was.

Rig repro: the VM's player opens a container (E, real input), `net drop` on the VM, and in the ~5 s before it rejoins
takes one item from it. YES: after the rejoin the host's copy of the container still holds the item while the VM's
player carries it. NO: the host's copy lacks it.

### Log events needed

What a trace check (a log replayed against the spec's actions) would read for each action, and whether the code logs
it today.

| Action | Logged today | Needed |
| --- | --- | --- |
| `Make` | No. The status line's counters only (`Session.cpp:2221` with `WorldSync::Describe`, `WorldSync.cpp:3860`). A report dropped by `SendWorldEvents` is neither logged nor counted. | Game: container, item, count, a per-game report sequence number, and sent or dropped (not welcomed). |
| `RecvLive` | No per change; counters `applied=`, `dupChanges=`, `gap=`, `containerNext=` in the status line. | Game: number, maker's player id, container, item, count, and what became of it (applied, own, waiting, duplicate). |
| `RecvWelcome` | The session's own "connected" message (`Session.cpp:183`, `Say`). | Session id and our count at the welcome. |
| `RecvWorld` | Yes: "session state: ... {} container changes from #{} ..." (`WorldSync.cpp:3222`), the rewind (3206) and strays let go (3209). | The number it answers (our `requested`). |
| `AskGap` | Yes: "still missing container change #{} ({} waiting); asking again" (`WorldSync.cpp:3589`), giving up (3593). | Enough as it is. |
| `ClientDrop` | The session's "disconnected" message (`Session.cpp:183`). | Our count at the drop. |
| `Rejoin` | No: the hello's `containerFrom` is in no log. | Game or server: the hello's `containerFrom`. |
| `SrvReport` | No (only a storage shortfall, `Server.cpp:2942`). | Server: number, player id, container, item, count, and who it was sent to. |
| `SrvHello` | "player {} joined/came back from {}" (`Server.cpp:2228`); "{} says hello too often" (5550); "has container changes up to #{}, the session only {}" (1336, once a run). | The world state's first index and count, or that it is owed. |
| `SrvGap` | Only when owed: "player {} has asked for the world too often" (`Server.cpp:1422`). | The request's `containerFrom`, the answer's first index and count. |
| `SrvPayOwed` | "sent player {} the world they asked for" (`Server.cpp:6010`). | `owedFrom`. |
| `SrvWrite` | No (only a failed save at stop, `Server.cpp:6064`). | The log's length written. |
| `SrvRestart` | "loaded the saved session (... {} loot changes ...)" (`Server.cpp:848`). | Enough: the loot changes are the log's length read back. |
| `ServerDrop` | "player {} left" (`Server.cpp:1742`), without the reason. | Timed out or left. |

With the server's numbering logged (`SrvReport`) and the game's per-change outcome (`RecvLive`, `RecvWorld`), finding
1 shows in a log as numbers below the joiner's count, numbered after a restart and never applied in the joiner's game.

### Replay tests

`tests/JoinSyncReplayTests.cpp` replays `tests/JoinSyncVectors.h` (from `JoinSyncGen.tla`; models `JoinSyncGen.cfg`,
and `JoinSyncGen_Budget.cfg` with the world-state budget, both with fix `reread`, which the server has) twice:

- The games' steps on two games' real `LootSync::Loot` (`tests/LootGame.h`'s `Game`, its world the chest's contents):
  `Make` is a move in the world and `FlushLoot`'s report, `RecvLive` is `Live`, `RecvWelcome` `OnWelcome`, `RecvWorld`
  `CatchUp`, `AskGap` `Due` once the ledger's quiet time is over (it must ask from the model's number), `ClientDrop`
  `OnDisconnected`, `Rejoin` `Hello` (its request must be the model's). After every step each game's count, the
  changes waiting behind a gap, whether it waits for an answer, and how often each change went into its world must be
  the model's. The host's `SrvRestart` is its game loading a save that matches the session file (`LoadRecord`, the
  world as the file had it, `Hello`, `OnWelcome`).
- The server's steps on the real `Server` over a fake transport with a session file: `SrvReport`, `SrvHello` (on a new
  connection when the server had dropped the game), `SrvGap` and `ServerDrop` are the messages and the disconnect,
  `SrvWrite` is `RequestSave` (the file kept as written), `SrvRestart` a new `Fixture` on the kept file (the host's game
  welcomed back at once, in the same session). After every step each game the model's link reaches (`Reaches`) must
  have been sent what the model's server sends (welcome, live changes, world states, each change under the reporter's
  player id).

Where the model and the code part, and what the replay does about it:

- The world-state budget: the model's `SrvHello` welcomes at once and owes the world state when the budget is spent
  (`owed`, paid by `SrvPayOwed`); the real server holds the whole welcome back until its budget refills
  (`waitingHello`), and pays what it owes on its own clock, every player's at once. The server replay skips
  `JoinSyncGen_Budget`'s traces (the games' replay takes them: the ledger can't tell the two apart).
- `AskGap` asks only with no request out; the real ledger asks again after each quiet time whether or not one is out.
  The replay calls `Due` only where the model asks.
- `ClientDrop` forgets the game's request; the real ledger keeps it until the next hello asks anew. The replay compares
  the request only while the game has a link.
- `Reaches` delivers everything sent after the server read the game's hello; the real transport also loses what the
  server sent between the new connection and that read (README, "A note on the link model"). The replay compares only
  what reaches the game, which is the same in both.
- `Make` and `SendWorldEvents`' check of `welcomed` (finding 2) are game code: the replay makes the move in the world
  and drops the report, and the server hears a report only at the model's `SrvReport`.

## ContainerDoor: what is modelled

Container (an ordinary one: not shared storage, not per-player loot, not a built one). Every game has its own copy. A
take or a put is the engine's, at once, in the mover's copy; the game reports it after, and the server numbers it and
tells the others (`kNotStorage`, `Server.cpp:2879`), whose games make the same move in their copies with the engine's
`removeitem` or `additem` (`LootSync::TryApply`, `LootSync.h:921-1003`): `removeitem` takes no more than the copy holds.
Nobody asks first. One kind of item, `Items` of it at the start; numbering and gaps are `JoinSync`'s, so here every
move reaches the other game in order.

Fix `reorder` (the code since finding A's fix): the server numbers the moves (`sN`) and each game keeps its own moves
not yet back numbered (`ahead`, `ContainerLedger::Receiver::Ahead`). A friend's change that comes while some of them are
numbered after it goes in before them (`ContainerLedger::FriendBeforeOurs`): our copy goes to what the session's order
gives, a take of ours that now gets less gives the rest back out of our player's inventory, and an item our player put
back since that they had only through such a take is taken out of our copy again and reported, a take of the game's
own (`LootSync::TryApply`). The echo of each of our moves is read where the server put it in our link, so a friend's
change reads `ahead` by the numbers.

Door. Each game polls the doors near its player (`LookAt`, `WorldSync.cpp:2265-2330`, `DoorShare::OnLook`,
`DoorShare.h:350-370`) and reports a change from what it last said or took (`kReportRefState`). The server keeps the
latest state of each door (`refStates`); a report of the state it keeps is nothing; else it sends the others the state
naming the reporter, and the reporter the state naming nobody (`handleRefState`, `Server.cpp:3313-3346`). A game takes
a report naming a friend only when the friend's stand-in is near the door (`OfferRefState`, `WorldSync.cpp:3051-3092`:
within `ACTIVATION_REACH`, 1500 units, and placed); one naming nobody only when it differs from what it last heard
(`DoorShare::Book::Take`, `DoorShare.h:423-429`). A world state (a rejoin, a load, a gap's answer) repeats the server's
state naming nobody.

The two parts share nothing; each model runs one (the other's bound 0).

### Variables

| Variable | Code |
| --- | --- |
| `cnt[g]`, `inv[g]` | How many the container holds in `g`'s world, and how many `g`'s player carries. |
| `door[g]` | The door's open state in `g`'s world (1 open). |
| `heard[g]` | `DoorShare::Book`'s `known` state of the door (`None`: nothing yet). |
| `lastSent[g]` | The watcher's last state said or taken (`Watched::lastSent`; the first poll's read is its baseline, `Look::kBaseline`). |
| `sDoor` | The server's `refStates` entry for the door. |
| `held[g]` | Only for the fix "recheck": a friend's report refused here, kept. |
| `c2s[g]`, `s2c[g]` | The reliable, ordered channel each way. |
| `nMoves`, `nToggles`, `nRepeats` | Bounds. |

### Actions

| Action | Code | What it does |
| --- | --- | --- |
| `Take(g)`, `Put(g)` | `WorldSync.cpp` `ContainerWatcher` 1150-1171, `ReportMoves` 1672-1686 | One from or into our copy, at once; reported. |
| `SrvMove(g)` | `Server.cpp` `takeContainerChange` 2799-2958 | Numbered and sent to the other game (the mover's echo is skipped there, `ContainerLedger.h:392-414`). |
| `RecvChanged(g)` | `LootSync::TryApply`, `LootSync.h:921-1003` | The friend's move in our copy; a take of more than there is takes what there is. |
| `Toggle(g)` | the engine | Our player opens or shuts the door. |
| `Look(g)` | `WorldSync.cpp` `LookAt` 2265-2330 (500 ms), `DoorShare::OnLook` 350-370, `refBook.Sent` 2313 | A change from `lastSent` is reported, and is what we last heard. |
| `SrvReport(g)` | `Server.cpp` `handleRefState` 3313-3346 | The same as kept: nothing (3331-3333). Else kept, sent to the other naming the reporter (3337-3339) and to the reporter naming nobody (3345). |
| `SrvRepeat(g)` | `sendWorldState`, `Server.cpp:1329` (`refStates`) | A world state repeats the kept state, naming nobody. |
| `RecvDoor(g)` | `Session.cpp:1062-1066` -> `OfferRefState`, `WorldSync.cpp:3051-3092` (refusal 3058-3076), `DoorShare::Heard` 3080-3085, `TryApplyRefState` 2211-2214 | A named report: refused (switch `Refusals`) or taken; one naming nobody: taken only if news. |
| `Recheck(g)` | none (fix "recheck") | A kept, refused report is taken once the friend is near. |

At rest (`Quiescent`): nothing on its way, every door change said, no refused report kept. `NoDupeAtRest` and
`NoLossAtRest`: the item is in one place, counting what the players carry and each game's copy. `CopiesAgreeAtRest`:
every game's copy holds the same. `DoorsAgreeAtRest`: every game's door stands as the server keeps it.

### Left out

- Shared storage (`StorageBook`, `StorageView`): the server checks a friend's move at storage another game keeps and
  refuses what it can't back. A model of it needs the view's in-flight accounting (what was taken but not yet
  numbered); a coarse one gave false dupes. It has its own tests (`StorageBookTests`, `StorageViewTests`,
  `StorageGameTests`).
- Per-player loot, vendors, kept weapons and armor, gifts (`Gifts`), built containers, a container that isn't loaded
  (its moves wait), saves and loads.
- A door's lock, gates, invisible walls and blockers; reports held while our player is far (`kHold`) or paced
  (`Pace`): they wait by design and go when they may. The event budget (`allowEvent` drops a door report past it, as
  it does a pickup: LoosePickup C).

## ContainerDoor: findings

`ContainerDoor_ContainerCalm.cfg` (one mover) and `ContainerDoor_DoorCalm.cfg` (both players work the door, every
report taken) pass: the server's answer naming nobody settles two players working the same door at once.

### A. Two players take the last of an item from the same container before either hears the other: both keep it

`ContainerDoor_Race.cfg`, `NoDupeAtRest`, 7 steps (`traces/ContainerDoor_Race.out`): the host takes the container's
one item (its copy 0, carries 1); before the host's change reaches the friend, the friend takes it from their copy too.
Each game then applies the other's take: `removeitem` of what isn't there takes nothing. Both carry the item. With a
put in the window (`ContainerDoor_RaceCopies.cfg`, `CopiesAgreeAtRest`, 10 steps) the copies differ for good: the host
takes the item and puts it back, and before either move reaches the friend, the friend takes it from their copy. The
host's copy then loses it to the friend's take; in the friend's copy the host's take finds nothing and the host's put
adds one. The friend carries one and their copy holds one more, while the host's copy is empty.
Nothing repairs it later: a world state carries only the numbered moves, which every game applied. Shared storage is
checked by the server for this reason (`StorageBook`); ordinary containers are not. The window is the round trip
(tens to hundreds of ms); two players looting the same corpse or chest together hit it.

Fixed (fix `reorder`, in the code; `ContainerDoor_FixRace.cfg`, `ContainerDoor_FixRaceCopies.cfg` and
`ContainerDoor_FixRaceMore.cfg` pass `NoDupeAtRest`, `NoLossAtRest` and `CopiesAgreeAtRest`): a friend's change goes
in before our own moves the server numbered after it, and the game numbered second takes the item back out of its
player's inventory ("A friend took it first"). No protocol change. `Race` and `RaceCopies` keep `Fixes = {}`: they are
the code as it was, and must still find the dupe. With three players a chain is left that two can't make: a player who
put back an item they had only through a lost race, and a third who takes that item before the game's correcting take
is numbered (the randomized test in `tests/ContainerLedgerTests.cpp` sees it in a few of its three-player runs; the
copies still agree). The server keeping a count of each container and refusing a take past it (KillLoot's `lootcheck`)
would close that too, with a protocol change.

Rig repro: both players stand at one chest holding a single item, both open it (E), and take it in the same moment
(`key` to both games back to back: `dcfast.sh both`). YES: both inventories hold it and both copies of the chest are
empty. For the copies: the host takes it and puts it back while the VM takes it, all within a second. YES: a few
seconds later the VM's copy of the chest holds it and the host's is empty, while the VM's player carries one.

### B. A friend's door change refused on arrival is never taken later

`ContainerDoor_DoorRefused.cfg`, `DoorsAgreeAtRest`, 6 steps (`traces/ContainerDoor_DoorRefused.out`): the host opens
the door; its watcher reports it; the server keeps "open", answers the host (naming nobody: no news there) and tells
the friend naming the host. The friend's game refuses it: the host's stand-in is more than 1500 units from the door,
or not placed yet (`WorldSync.cpp:3058-3076`, logged at 3071). Nothing tries again: the session and the host keep it
open, the friend's game keeps it shut, until a world state repeats the server's state (a gap's answer, a rejoin, a
load). A stand-in is unplaced or behind right after a welcome (before the first player state) and after its player's
load screen, which is when a player arriving through a load door opens the first door.

Suggested fix (`Fixes = {"recheck"}`, `ContainerDoor_FixDoorRefused.cfg`, pass): a refused report is kept (the latest
per door) and taken once the reporter's stand-in is near, or dropped when a later state of that door comes.

Fixed (fix `recheck`, in the code; `ContainerDoor_FixDoorRefused.cfg` passes): the latest refused report of each door
is kept and offered again every 500 ms (`DoorShare::Refused`, `WorldSync::OfferRefState` and `Frame`), until it is
taken (the stand-in came near: "refused before, taken now"), a later state of that door is taken (a world state, or
another report), or 60 s have passed since the first refusal (a report from across the map stays refused). No
protocol change. `ContainerDoor_DoorRefused` and the replay keep the code as it was (`Fixes = {}`).

Rig repro: both players in one interior; the host's player stands by a shut door near the entrance. The VM's player
comes in through the load door and within a second of the load screen opens that door (E). YES: the host's log has
"... state from player N refused: they are ... away" for the door (`WorldSync.cpp:3071`) and the door stays shut in
the host's game (the host can't walk through) while it is open in the VM's, still after 30 s with neither touching it.
NO: it opens in the host's game.

### Log events needed

| Action | Logged today | Needed |
| --- | --- | --- |
| `Take`, `Put` | No (as `Make` above). | Game: container, item, count, sequence number. |
| `SrvMove` | No (as `SrvReport` above). | Server: number, player id, container, item, count. |
| `RecvChanged` | No per move. | Game: number, container, item, count asked, count the engine moved (a short take is the race). |
| `Toggle`, `Look` | No for an ordinary door (only invisible walls, `WorldSync.cpp:2317`). | Game: door, state reported, held or paced. |
| `SrvReport` | No. | Server: door, state, player id, kept or the same. |
| `SrvRepeat` | The world state's count of doors (`WorldSync.cpp:3222`). | Enough for a check that a repeat came. |
| `RecvDoor` | A refusal: "{:08X} (cell {:08X}) state from player {} refused: they are {} away" (`WorldSync.cpp:3071`); a lock (2194, paced) or gate (2207) applied; an open state applied only counts (`refStatesApplied`, 2213, in the status line); `Book::Take` saying no news is not logged. | Game: door, state, named player, and taken, refused or no news. |

### Replay tests

`tests/ContainerDoorReplayTests.cpp` replays `tests/ContainerDoorVectors.h` (from `ContainerDoorGen.tla`; models
`ContainerDoorGen_Container.cfg`, both players moving two of an item, and `ContainerDoorGen_Door.cfg`, both working
the door with refusals and repeated world states) on two games and the real `Server` over a fake transport. Each link's
messages are held in the test and handed over at the model's step, so the server reads them, and the games read what it
sent, in the model's order.

- Container: `Take` and `Put` are a move in the game's copy (`tests/LootGame.h`) and `FlushLoot`'s one report,
  `SrvMove` the server reading it, `RecvChanged` `LootSync::Live` putting the friend's move into our copy (a take takes
  what there is, as `removeitem` does), and the next `FlushLoot`'s report of a put-right take, if the game made one. The mover's own move comes back numbered (the model leaves it out); the test
  hands it to the mover's ledger as it comes to the front, so the count stays the server's. A take that leaves the
  container bare of the session's things is reported with its emptying (`CONTAINER_EMPTIED`; a friend's copy gives up
  what is left of what friends took, `TryEmpty`); the model has the move only, so the replay sends, numbers and hands
  over the two together.
- Door: `Look` is `DoorShare::OnLook` (our player near, reports not paced: it must say `kSend`) and `Book::Sent`;
  `SrvReport` the server reading the report; `SrvRepeat` the game asking for the world state (a gap's request), whose
  `refStates` entry is the repeat; `RecvDoor` is `WorldSync::OfferRefState` done as it does it: refused (an action of
  its own in the vectors, `refuse`: the code decides it from where the friend's stand-in is, which the test can't
  see), or `Book::Take`, whose news must be the model's, then `DoorShare::Heard` and the door set to the state.
- After every step each copy of the container, what each player carries, each door and what its watcher holds as said
  must be the model's, and each game must have been sent what the model's server sends.

`LookAt`'s polling and pacing (`DoorShare::Pace`), the distance check and `TryApplyRefState` are game code; the model
takes the player as near and the reports as unpaced, and so does the replay. Finding B's refusal is in the vectors, and
finding A's race with fix `reorder`: the code does what the model does there.

<!-- QuestStage, KillLoot and Workshop: line numbers in these sections are those of main at c12a79fe38. -->

## QuestStage: what is modelled

One quest whose stages are done in order (1, 2, 3, ...), two games: the host's (`Host`, on the loopback link, which
never fails) and a joiner's (`Joiner`, out of the session at the start, joining with its own save's progress). A stage's
script (its items, XP, doors) runs in a game when the stage is set there; `runs[g][s]` counts it. The host's game reports
its progress so far once its own server welcomes it (`QueueBaseline`, `QuestSync.cpp:3726-3737`), so the session starts
from the host's story. Links are as in ItemPickup (ordered, reliable, lost when they fail). Radiant quests' stages go by
their run (`RadiantSync`, `QuestSync.cpp:3859`), not by this path, and are left out.

### Variables

| Variable | Meaning | Code |
| --- | --- | --- |
| `done[g]` | the stages done in `g`'s world | the engine's quest data |
| `runs[g][s]` | how many times stage `s`'s script ran in `g`'s world | the engine's stage fragments |
| `known[g]` | the stages the last poll saw done | `QuestSync.cpp` `doneStages`; `NoteSetHere` adds a friend's at once |
| `recent[g]` | a friend's stage was set here less than `SCRIPT_REACTION_WINDOW` (3 s, `QuestSync.cpp:133`) ago | `remoteStageAt` (`QuestSync.cpp:3850-3851`) |
| `outbox[g]` | stages waiting to be reported | `StageLog::Outbox` (`StageLog.h:166-197`) |
| `waiting[g]` | friends' stages queued to set here | `StageLog::Queue` (`StageLog.h:458-607`) |
| `mine[g]` | stages `g`'s own play did in the session (only the fix `resend` reads it) | - |
| `cState[g]`, `sIn[g]` | as in ItemPickup | `Session.cpp`, `Server.cpp` |
| `sList` | the session's stages | `Server.cpp` `questStages` / `questStageKeys` |
| `c2s[g]`, `s2c[g]`, `nDisc` | the links, the failures so far | - |

Constants: `MaxStage`, `MaxDisconnects`, `Fragile`; the switches `Quick` (a player can do the next stage within 3 s of a
friend's stage set in their game) and `JoinerAhead` (the joiner's save is a stage ahead of the host's); `Fixes`.

### Actions

| Action | Code |
| --- | --- |
| `Play` (our player does the next stage, in or out of the session) | the engine; its script runs here |
| `Poll` | the 500 ms poll, `QuestSync.cpp:3773-3925`: `StageLog::NewlyDone` 3816, the reaction window 3850-3851 and 3865, `outgoing.Add` 3915 |
| `Tick` | `SCRIPT_REACTION_WINDOW` passing |
| `Send` | `StageLog::Outbox::Take` (`StageLog.h:166-197`), sent while welcomed (`Session.cpp:1907-1912`) |
| `SetNext` | `StageLog::Queue::Poll` (`StageLog.h:458-607`; `QuestSync.cpp:3600-3620`): the lowest waiting stage, dropped if settled here (`IsSettled`, `QuestSync.cpp:1070-1080`), else set (`SetStageHere` 1490-1515: known at once, so never reported back, and the reaction window starts) |
| `RecvWelcome` | `Session.cpp:518-541` |
| `RecvWorld` | `kWorldState`'s stages, each `Apply(stage, false)` (`WorldSync.cpp:3217-3221`), queued unless settled (`QuestSync::Queue` 3447-3464) |
| `RecvStage` | `kQuestStage`, live (`Session.cpp:794-799`, `QuestSync::Apply` 3407-3418) |
| `SrvHello`, `SrvIgnore` | `Server.cpp` `welcome` 5206-5225, `giveWorldState` 1409-1423, `sendWorldState` 1279-1365 (stages at 1362) |
| `SrvReport` | `handleQuestStage` (`Server.cpp:5041-5079`): the first report of a stage kept and relayed to the others, a repeat dropped (5050-5063) |
| `ClientDrop` | `Session.cpp` `OnDisconnected` 1223-1275 -> `QuestSync::OnSessionEnded` (3951-): the queue dropped; the outbox kept (`StageLog.h:168-176`) |
| `ServerDrop`, `Rejoin` | as in ItemPickup |

Invariants: `NoScriptTwice` (no stage's script runs twice in a game), and, at rest (`Quiescent`: everyone in at both
ends, nothing in flight, queued, in an outbox or unpolled), `AgreeAtRest` (every game at the same stage) and
`NoGapAtRest` (every stage up to a game's current one ran its script there once).

### Left out

Radiant quests (`RadiantSync`) and the actors a radiant run spawns; quests done out of order, stages that reset a quest,
objectives, globals carried with a stage (`QuestSync.cpp:1236-1251`), the story and opening rules (`Story`), quests not
started here (`StageLog::Unstarted`), the rules that skip a stage (`StageRules`), `RECONNECT_GRACE`, loading a save, more
than two games, rewards sent again (`RewardBook`).

## QuestStage: findings

Each finding's model runs the code as it is; `QuestStage_Fix*.cfg` runs its setting with its suggested fix, and
`QuestStage_Fixed.cfg` runs findings 1 and 2 together (four stages, one failure, `Quick`) with every fix. All three are
about ordinary (not radiant) shared quests.

### 1. A stage reported into a link that has failed is never reported again

`QuestStage_Drop.cfg`, `AgreeAtRest`. The joiner's hello is answered (`SrvHello`), and the server then stops hearing the
joiner (`ServerDrop`) before the joiner's game notices (its 20 s timeout). The joiner does stage 2 (`Play`); the poll
puts it in the outbox (`Poll`, `QuestSync.cpp:3915`); the welcome arrives and the outbox goes (`Send`:
`Outbox::Take` hands the stage over for good, `StageLog.h:166-197`) into the dead connection. The joiner's game then
notices (`ClientDrop`), rejoins and is welcomed with the session's list, which lacks 2. Nothing reports 2 again: the
joiner's game knows it as reported, and only the host's game sends a baseline. At rest the joiner's quest is at 2 and
the host's at 1, until someone does the next stage (then 2's script never runs in the host's game).

Suggested fix (`"resend"`): after each welcome, report again every stage the player's own play did in this session
(the server drops repeats, `Server.cpp:5050-5063`); or keep each report until the server's relay echoes it.

Fixed (fix `"resend"`, in the code, bounded): each stage report is kept for `RESEND_WINDOW` (60 s) after it goes, and
when our game notices a link failure the ones sent within that window go again after the next welcome
(`src/game/LinkOutbox.h`, `QuestSync`'s outbox; the server drops a stage it has). A report sent earlier reached a
server that still had us: each end gives up after 20 s of silence, so a report into a link the server had dropped was
sent at most 40 s before our game noticed. No protocol change. `QuestStage_Drop` keeps `Fixes = {}`: it is the code as
it was. Unit test: "stage outbox: a stage handed to a connection that had already failed is sent again after the next
welcome" (`tests/StageLogTests.cpp`).

Rig repro: the VM is the joiner, in a quest whose next stage it can do by its own play (pick up a quest item, talk to
the quest giver). Suspend the host's game process (`NtSuspendProcess` from PowerShell; the hosted server is in that
process) for 25 s; while it is suspended the VM's player does the stage. On resume the VM's game has timed out and
rejoins. YES when, after the rejoin, the host's log has no `QuestSync: set <quest> ... stage <N>` for that stage, and
`sqs <quest>` differs in the two games at rest; NO when the host sets it.

### 2. Own play within 3 s of a friend's stage is taken for that stage's script and not reported

`QuestStage_Quick.cfg`, `AgreeAtRest`. The host does stage 2; the joiner joins, its game sets 2 from the session's list
(`SetStageHere`, which starts `SCRIPT_REACTION_WINDOW`), and within 3 s the joiner's player does 3 by their own play. The
poll takes 3 for a reaction of 2's script (`reaction`, `QuestSync.cpp:3851`, skipped at 3865) and never reports it. At
rest the joiner is at 3, the host at 2. The same happens after a live stage of a friend.

Suggested fix (`"reaction"`): tell the script's reaction from the player's own play, for instance by noting what the
stage's script set during the set itself (the call that runs it) and reporting anything else; the model's fix reports
all own play.

Fixed in the code since: such a stage is held for 5 s and reported unless a friend has it by then (`StageLog::QuickSteps`).

Rig repro: a quest with two stages a player can do in quick succession (pick up two quest items lying side by side, or
an item next to the quest giver). The host does the first by its own play; the VM, standing at the second, does it as
soon as its log says `QuestSync: set <quest> ... stage <N>` (within 3 s, real input: `key` to the VM). YES when the
VM's `net status` `quests: reported=` does not rise and the host's quest stays at N; NO when the host sets N+1.

### 3. A joiner's stage ahead of the host's skips the host's stage between

`QuestStage_Ahead.cfg`, `NoGapAtRest` (`AgreeAtRest` is left out of this model: that a joiner's progress before joining
stays theirs is the design, `QuestSync.cpp:3265`). The joiner's save has stage 2 done, the host's has 1. The joiner
does 3 and reports it; the host's game queues 3 and sets it (an ordered quest's 3 is not settled at 1), and 2 is never
set there: its script (items, XP, objectives it starts) never runs in the host's game.

Suggested fix (`"carry"`): a stage's report carries the stages done before it in the reporter's game (as the session's
list carries them for a joiner), and a game sets the missing ones first, in order.

Fixed in the code since: a joiner's first report of a quest in a session goes out after the stages done below it
(`StageLog::FirstReports`), as reports of their own, so nothing changes on the wire.

Rig repro: two saves at different points of one quest: the VM's a stage ahead (a stage that adds an item or starts an
objective, so its script shows). The VM joins and does the next stage by play. YES when the host's log has
`QuestSync: set <quest> ... stage <N+1> (was <N-1>)` and the host lacks stage N's item or objective; NO when N is set
first.

### Log events needed (QuestStage)

A trace check needs, for each action, the game (`player N`), the quest's form id, the stage, and for messages the kind
and the connection's episode (a welcome count):

| Action | Line needed | Logged today |
| --- | --- | --- |
| `Play`, `Poll` | `QuestSync: <quest> stage <s> done here (own play)` or `(reaction of <s'>)` | no: only counts in `net status` (`reported=`, `QuestSync.cpp:4165`); a reaction drop is not logged |
| `Send` | `QuestSync: reported <quest> stage <s>` | no |
| `SrvReport` | `server: player N reported <quest> stage <s>: kept` / `already kept` | no (only the globals fill-in, `Server.cpp:5059`) |
| `SetNext` | `QuestSync: set <quest> stage <s> (was <cur>)` / `not setting` | yes, `QuestSync.cpp:2938` and `2584` (no reporting player: the relay would need to carry it) |
| `RecvWorld` | `WorldSync: session state: ... <n> quest stages` | yes, `WorldSync.cpp:3222` (a count, not the stages) |
| `ClientDrop`, `ServerDrop`, `Rejoin` | as in ItemPickup | `Server.cpp:1742` (`player N left`) |

### Replay-testable code (QuestStage)

`StageLog.h` is free of the game: `NewlyDone` (`Poll`), `Outbox` (`Send`, and what `ClientDrop` keeps) and `Queue`
(`RecvWorld`, `RecvStage`, `SetNext`), with `tests/StageLogTests.cpp`. A test could drive them with a TLC trace's
sequence of actions, each game's `IsSettled` replaced by the model's `Settled`. The reaction window and the poll's
filters are in `QuestSync.cpp`, in the game; the server's side (`handleQuestStage`) runs in `tests/ServerFixture.h`.

## StoryChoice: what is modelled, and what it finds

Two stages of one quest that shut each other out, set by two players before either game has heard of the other's. The
header of `StoryChoice.tla` has the run in plain words. The server keeps and relays both stages (`handleQuestStage`); a game
drops a friend's stage at or below its own number (`IsSettled`) and takes a higher one. So the player who chose the lower
one ends with both, the other with the higher alone. Where either script ends the quest, each keeps their own.

No rule is in the code. The model tries three:

- `refuse`, the server keeps the first of the two and drops the other: not enough, the refused game keeps its own.
- `takeback`, a game also gives up its own for the one the server sends: every game has the same stage, but the refused
  player's script has run (`OneScriptAtRest` fails). What it did to other quests, to people killed, to items, caps and XP, and
  what was saved since can't be taken back safely.
- `ask`, a game asks before it sets one of the two: the same stage everywhere, and only its script ran. The script waits for
  the server's answer, and what happens when none comes is not modelled.

Left out: failing links, loads and saves, and a joiner whose own save made the choice before.

## KillLoot: what is modelled

One NPC, run by one game (`Runner`); every other game has a copy. One stack of shared loot in its body (ammo, chems,
junk: `LootScope`'s shared scope; weapons and armour are each game's own, `LootScope.h:123-125`, and left out). A blow
kills the NPC in the striker's world: the runner's own, or a friend's copy (a lethal blow on a copy is not given back,
`CopyHealth.h:25`), whose damage then goes to the runner. The server keeps the first death report and tells everyone;
the other games kill their reference with the console, which gives no XP. Each engine gives its own player kill XP,
which `Party` reports for the friends' shares. A take from the body is reported, numbered by the server and taken out of
the body in the other games. Death drops (0.27.0) are each game's own and send nothing.

### Variables

| Variable | Meaning | Code |
| --- | --- | --- |
| `alive[g]` | the NPC (or `g`'s copy) stands in `g`'s world | the engine |
| `rHit` | the runner's player hit it (the engine's last attacker there) | `NpcHold.h:103-104` |
| `body[g]`, `inv[g]` | the stack in `g`'s copy of the body; stacks in `g`'s inventory | the engine |
| `engXp[g]`, `xpRep[g]` | kill XP `g`'s engine gave; held to report | `WorldSync.cpp:652`; `Party.cpp` `heldXp` (116, 829-834) |
| `shares[g]` | friends' kill XP shares given to `g` | `Party::ApplyXp` (`Party.cpp:1213-1239`) |
| `ap[g]` | container changes `g`'s ledger has | `ContainerLedger::Ledger` `next` |
| `lootPend[g]` | takes not yet echoed (fix `lootkeep` only) | - |
| `sDead`, `sCredit`, `nCredit` | the server's dead list, whose kill, how many credits | `Server.cpp` `deadActors` 2486-2506 |
| `sChg`, `sBody` | the numbered changes (who took); the body's count (fix `lootcheck` only: the code keeps none) | `containerChanges` |

Constants: `Runner`, `Fighters` (whose blow can kill), `Looters`, `Fragile`, `MaxDisconnects`, `Fixes`.

### Actions

| Action | Code |
| --- | --- |
| `RunnerHit`, `RunnerKill` | the engine; `DeathWatcher` (`WorldSync.cpp:652`), `Party` holds the XP (`Party.cpp:829-834`), `ReportDeaths` (`WorldSync.cpp:1711-1752`) |
| `FriendKill` | `CopyHealth.h:25`; the damage reported, the death reported as theirs (`Server.cpp:2530-2544`) |
| `ReportXp` | `Party.cpp:854-872`, sent while welcomed (`Session.cpp:1938-1941`) |
| `Loot` | `ContainerWatcher` (`WorldSync.cpp:1147-1171`), `LootSync::Loot::Report` (`LootSync.h:239-345`), sent while welcomed (`Session.cpp:1338-1345`) |
| `SrvDamage` | to the runner (protocol 56) |
| `SrvDeath` | `handleDeath` (`Server.cpp:2472-2606`): the first kept (2486-2506), `kActorDied` with its credit (2595-2597) |
| `SrvXp` | `handleXp` (`Server.cpp:4911-4936`): to everyone else, no check of which kill |
| `SrvTake` | `takeContainerChange` (`Server.cpp:2799-2960`): numbered, echoed to everyone (2938-2958), no check against the body (only shared storage is checked, 2879-2912) |
| `RecvDamage` | `ApplyRemoteDamage` (`WorldSync.cpp:3266`), `FriendsBlows` (`NpcHold.h:126-164`), `CreditOf` (`NpcHold.h:100-108`) |
| `RecvDied` | `Session.cpp:756-767`, `ApplyRemoteDeath` (`WorldSync.cpp:3095`), `TryKill` 456-572 |
| `RecvXp` | `Party::ApplyXp` (`Party.cpp:1213-1239`) |
| `RecvChg` | `Ledger::Offer` (`ContainerLedger.h:85-114`), `Receiver::Deliver` skips our own (392-414), not before the NPC is dead here (`LootSync.h:921-1003`), `removeitem` takes only what is there (`WorldSync.cpp:1615-1634`) |
| `RecvWelcome`, `SrvHello` | `ApplyWorldState` (`WorldSync.cpp:3191-3226`), `Ledger::OnChunk` (`ContainerLedger.h:135-165`), `Loot::Hello` (`LootSync.h:366-370`) |
| `ClientDrop` | `OnDisconnected` -> `WorldSync::Reset` empties the outgoing events (`WorldSync.cpp:3741-3800`), `Party::Reset` the held XP; the ledger is kept (`ContainerLedger.h:283-295`) |

Invariants: `CreditOnce` (one credit), and at rest `NoDupeAtRest` / `NoLossAtRest` (the stack in exactly one place: an
inventory, or the body in any game still holding it), `BodiesAgreeAtRest`, `XpOnceAtRest` (at most one engine gave
kill XP for it).

### Left out

Weapons and armour (each game's own), death drops, more than one stack, an NPC that lives again (`WorldSync.cpp:866`),
catch-up XP (`common/CatchUpXp.h`), XP claims (`XpClaim.h`), copy kills' own path (`CopyKill.h`), the spawn rules, the
server's death budget (`Server.cpp:2557`), more than two games.

## KillLoot: findings

`KillLoot_Calm.cfg` (the runner kills, the friend loots, no failure) passes; each finding has its fix model, and
`KillLoot_Fixed.cfg` runs every setting at once (both fight, both loot, one failure) with every fix.

### 1. Two players take the same stack from one body

`KillLoot_LootRace.cfg`, `NoDupeAtRest`. The runner kills the NPC and takes the stack from the body; before the
server's numbered change reaches the friend, the friend (whose copy has died by `kActorDied`) takes it too. The server
numbers both takes (`takeContainerChange` checks nothing against the body; `Server.cpp:2879-2912` checks only shared
storage) and each game's `removeitem` of the other's take finds nothing. Both inventories hold the stack. ContainerDoor finding A is the same for any container; this model adds a fix model for it. The code has fixed it since without the server (ContainerDoor's fix `reorder`, a corpse's loot included); `LootRace` is the code as it was.

Suggested fix (`"lootcheck"`): the server keeps a body's count of shared loot (as it does for shared storage) and
refuses a take past it; the refused game takes the item back out of the inventory, as `Drops` does with `TakeBack`.

Rig repro: kill an NPC carrying ammo (real gunfire). Both players stand at the body, open it (E) and take all, in the
same moment (`dcfast.sh both` sends the keys back to back). YES when both inventories gained the ammo (count before and
after) and neither body shows it; NO when one of them gets nothing.

### 2. A take while out of the session is never reported

`KillLoot_LootOffline.cfg`, `NoDupeAtRest`. The friend's link fails (noticed: `ClientDrop`); in the seconds before the
rejoin the friend takes the stack from the body. The take is not sent (`SendWorldEvents` sends only while welcomed,
`Session.cpp:1338-1345`; `WorldSync::Reset` empties what waits). After the rejoin the runner's body still holds the
stack, and the friend's inventory too. LoosePickup's finding B and JoinSync's finding 2 are the same for loose items and for containers.

Suggested fix (`"lootkeep"`): keep each take until the server's echo of it comes back, and send the ones still kept
after the next welcome in the session (the ledger knows which of its own came back).

Fixed for a take made while not welcomed, as JoinSync's finding 2 (the take is kept and sent after the next welcome:
`Session::SendWorldEvents`, `src/game/LinkOutbox.h`). A take sent into a link that had already failed is not sent
again: the server would number it twice.

Rig repro: kill an NPC carrying ammo near the VM's player. `net drop` on the VM and, in the 5 s before it rejoins, open
the body on the VM and take all. YES when, after the rejoin, the host's copy of the body still holds the ammo (the host
can take it) while the VM's inventory has it.

### 3. Two engines give kill XP for one kill

`KillLoot_XpTwice.cfg`, `XpOnceAtRest`. Both players fight the runner's NPC. The friend's lethal blow kills its copy
(not given back, `CopyHealth.h:25`): its engine gives the friend kill XP. Before the friend's damage or death reaches the
runner, the runner's player kills the NPC in the runner's world: that engine gives the runner kill XP too. The server
keeps one death and one credit (`CreditOnce` holds), but both engines' XP stand, and each is reported and shared
(`Party.cpp:854-872`; `handleXp` doesn't check which kill). A second path, the one in the trace: the runner's player
hits the NPC (`RunnerHit`), the friend's lethal blow kills its copy (`FriendKill`), and the friend's damage then fells
the runner's NPC (`RecvDamage`) while the engine's last attacker there is the runner's player (`NpcHold.h:103-104`),
whose engine gives the XP as well. TLC runs several workers, so a run can show either path.

Suggested fix (`"xponce"`): kill XP follows the session's credit: a game whose player isn't the credited killer takes
back the kill XP its engine gave for that NPC and doesn't report it (`kActorDied` and the welcome's dead list name the
killer).

Rig repro: both players shoot the same NPC (real gunfire; the host's may be injected). The host hits it first, then the
VM kills it with one shot, or both fire their killing shot together. YES when both games' logs have `Party: our kill XP`
(`Party.cpp:875`) for that kill while the kill feed (`Party.cpp:1290`) names one player.

### Log events needed (KillLoot)

| Action | Line needed (player N, NPC form id, kind, number) | Logged today |
| --- | --- | --- |
| `RunnerKill`, `FriendKill` | `<npc> died of player N's blow here` | in part: `WorldSync.cpp:1696` (a friend's blow); our own kill no |
| `ReportXp` | `our kill XP <x> ... reported`, with the NPC | yes, `Party.cpp:875` (no NPC: the line would need it) |
| `SrvDeath` | `server: death of <npc> from player N: kept (credit player K)` / `dropped` | dropped only, `Server.cpp:2539` |
| `RecvDied` | `killed <npc> (died in another player's world)` | yes, `WorldSync.cpp:570`; kill feed `Party.cpp:1290` |
| `SrvXp`, `RecvXp` | `server: player N's kill XP <x> relayed`; `+<x> XP, our share of player N's kill` | relay no; share yes, `Party.cpp:1233` |
| `Loot`, `SrvTake`, `RecvChg` | `took <count> <item> from <container>` with the change's number | no (only gaps and catch-up: `WorldSync.cpp:3209`, `3222`, `3589`) |

### Replay-testable code (KillLoot)

`ContainerLedger.h` (`Ledger`, `Receiver`: `RecvChg`, `RecvWelcome`, `ClientDrop`), `LootSync.h` with `LootScope.h`
(`Loot`: what a take reports; `tests/LootGame.h` is a stand-in game for it), `NpcHold.h` (`CreditOf`, `FriendsBlows`:
`RecvDamage`), `CopyKill.h`, `XpClaim.h` and `common/CatchUpXp.h` are free of the game, with their tests
(`ContainerLedgerTests`, `LootScopeTests`, `NpcHoldTests`, `CopyKillTests`, `XpClaimTests`, `CatchUpXpTests`). The
server's `SrvDeath`, `SrvXp` and `SrvTake` run in `tests/ServerFixture.h`. The engine's kill XP and `removeitem` are the
game's.

## Workshop: what is modelled

The host-owned shared settlement (`bSharedWorkshop`). A friend's build at one of the host's settlements is a numbered
request the host's game performs on its own pieces (`WorkshopSync.cpp` `HandOver`, `OnRequest`, `MakeRequests`;
`SharedWorkshop.h` `Requests`). Its answer makes the friend's piece their copy of the host's (`Adopt`); no answer in
`ANSWER_WAIT` (15 s, `SharedWorkshop.h:123`) is taken as a refusal, and the friend keeps the piece as their own and
reports it (`KeepOwn`). Every game places a copy of what the others report, unless a piece of its own of the same object
stands at the spot (`WorkshopApply.h` `OursAt`). The server keeps every reported piece (`common/WorkshopStore.h`) and
relays requests and answers. One spot: the friend builds one piece there, and the host may scrap its own. Two games:
the host's (loopback, never fails) and the friend's.

### Variables

| Variable | Meaning | Code |
| --- | --- | --- |
| `fPiece` | the friend's piece: `none`, `pending` (asked of the host), `kept` (their own, `KeepOwn`), `adopted` (their copy of the host's) | `SharedWorkshop::Pending`, `Adopt` |
| `fCopyH` | the friend's world has a copy of the host's piece | `WorkshopApply` copies |
| `fReq` | the request: `none`, `open`, `expired` (taken as refused) | `SharedWorkshop::Requests` |
| `fRep` | the friend reported its piece as its own (`KeepOwn`) and has not withdrawn that report | `Pending::reported`, `keptOwnPieces` |
| `hPiece` | the host's piece: `none`, `making` (its 3D awaited), `built` | `MakeRequests` (`WorkshopSync.cpp:7281-7347`) |
| `hCopyF` | the host's world has a copy of the friend's own piece | `WorkshopApply` copies |
| `book` | the pieces the server keeps at the spot, by builder | `WorkshopStore` `built` |
| `sIn`, `cState`, `c2s`, `s2c`, `nDisc` | the friend's link, as in ItemPickup | - |
| `h2s`, `s2h` | the host's loopback link | - |
| `asked`, `scrapped` | ghosts: the friend built; the host scrapped its piece | - |

Constants: `MaxDisconnects`; the switches `Slow` (the host's answer can take longer than `ANSWER_WAIT` with the link
up: a busy host) and `Silent` (the link can fail unnoticed past `ANSWER_WAIT`: the transport's timeout is 20 s,
`SteamTransport.cpp:15`); `Fixes`.

### Actions

| Action | Code |
| --- | --- |
| `FBuild` | `OnPlaced` (`WorkshopSync.cpp:786-796`) -> `HandOver` 5573-5665, `Requests::Open` (`SharedWorkshop.h:139`) |
| `FExpire` | `Requests::Expire` (`SharedWorkshop.h:174`), the WARN at `WorkshopSync.cpp:7456`, `KeepOwn` 5441-5452 |
| `FRecvAns` | `OnAnswer` (`WorkshopSync.cpp:8123-8129`: an answer to no open request is dropped; since PR 789 a late `kApplied` is matched, `Requests::TakeLate`), `Answered` 5524-5569 -> `Adopt` 5397-5438 (since PR 789 it withdraws a reported piece's report); a "gone" answer (`kNoSuchPiece`, `Outcome::kDrop`) takes the piece away |
| `FRecvItem`, `FRecvGone` | `Session.cpp:976-985` -> `Apply` 10320 -> `WorkshopApply::Place` (`WorkshopApply.h:261-330`, `OursAt` 321-328), `Discard` 407-419 |
| `FRecvWelcome` | `kWelcome` and the others' pieces (`Server.cpp` `sendWorkshop` 1429-1450) |
| `FRecvOwn` | `kOwnWorkshopItems` (`sendOwnWorkshop` 1451; `Session.cpp:988-992` -> `AuditOwn`, `WorkshopAudit.h:16-24`): pieces our world lacks are reported gone (`Server.cpp:3592-3620`); a piece our world has that the list lacks is not looked for |
| `HRecvReq` | `OnRequest` (`WorkshopSync.cpp:8061-8121`); since PR 789 a request asked again is answered from `SharedWorkshop::Served` (made already: its piece, or "gone" if scrapped since) or left to the making one |
| `HFinish` | `FinishPiece`, the answer `kApplied` (6186-6189) and the piece's report (`ReportRef` 552), in either order |
| `HRecvItem`, `HRecvGone`, `HScrap` | as `FRecvItem`; `OnDestroyed` 810-827 |
| `SrvFromH` | `handleWorkshopAnswer` (`Server.cpp:3905-3920`: dropped if the friend is gone), `handleWorkshopItem` 3536-3587, `WorkshopStore::Report` (`WorkshopStore.h:78-122`) |
| `SrvFromF` | `handleWorkshopRequest` (`Server.cpp:3874-3901`), `handleWorkshopItem` |
| `SrvHello` | `welcome` 5206-5225, `sendWorkshop` at 2216, `sendOwnWorkshop` after the record 3727-3779 |
| `ClientDrop` | `OnDisconnected` -> `WorkshopSync::Reset` (`WorkshopSync.cpp:10394-10402`: every copy removed), `ResetShared` 7546-7575: a build still waiting goes (`DropPending` 7488-7503), the requests are forgotten, a kept piece stays; since PR 789 `Requests::LinkLost` keeps sent builds open and reopens kept ones, asked again at the next frame after the welcome (`ResendAfterFailure`) |
| `ServerDrop`, `Rejoin` | as in ItemPickup; a hello not yet read when the game drops goes with its connection |

Invariants, at rest (`Quiescent`: both ends in, nothing in flight, no piece being made, no request open): `OnceAtRest`
(the piece at most once in each world and once in the server's book), `AgreeAtRest` (both worlds show the same, and the
book says what they show), `NoLossAtRest` (a piece built and not scrapped stands in the host's world).

### Left out

Refusals (`SharedWorkshop::Refusal`: every request passes here), moves, wires and power, damage, storage (the shared
pile and its last item: `StorageBook`, checked by the server and tested in `tests/StorageBookTests.cpp` and
`tests/StorageGameTests.cpp`), the audit's look timings (`WorkshopAudit::CONFIRM`), loading a save, the friend's save
(a friend's save keeps none of the host's pieces), settlers, more than one piece or spot, a third game. Also left out:
the put-away of a friend's own pieces at the host's settlements (`PutAway.h`, see finding 3), wires (asked again as builds
are since PR 789), leaving the session for good, and a game started anew (the host's memory of what it made,
`SharedWorkshop::Served`, compares the whole request, and a friend's game numbers its requests from a random start each
time it starts, so a restarted numbering is not taken for the old one; a host's game started again or reloaded answers a
build from its own piece standing at the asked spot instead), and the player's changes to a kept piece (a late answer
for a piece moved, turned, wired or built on since asks the host's piece to go rather than adopting ours: one piece
either way, the friend's instead of the host's; only a refusal of that leaves both, said).

## Workshop: findings

`Workshop_Calm.cfg` passes. Each finding has its fix model; `Workshop_Fixed.cfg` runs every setting at once (`Slow`,
`Silent`, two link failures) with every fix.

### 1. An answer later than 15 s leaves the piece twice in the server's book (fix `late` in the code since PR 789)

`Workshop_Slow.cfg`, `OnceAtRest`. The friend builds; the host's game is slow to answer, the request expires
(`WorkshopSync.cpp:7456`), and the friend keeps the piece and reports it (`KeepOwn`). Then the host's game makes the
piece and answers; the answer meets no open request and is dropped (`OnAnswer` 8123-8129). The server's book now holds
the friend's piece and the host's at one spot: each world shows its own (a copy is not placed over a piece of one's
own, `OursAt`), and a third player, or anyone after a reload, gets both. In another order (the friend's report before
the host's piece is made) the host's world shows its piece and a copy of the friend's.

Suggested fix (`"late"`): a `kApplied` for a request taken as refused still adopts the piece, and withdraws the
friend's own report of it (a scrap of their own).

Rig repro: the VM builds a piece at the host's settlement while the host's game is stalled for 16-19 s (shorter than
the 20 s timeout): suspend the host's game process, place the piece on the VM (real input in workshop mode), resume. Or,
in play, the host takes a long loading screen (fast travel) while the VM builds. YES when the VM's log has the
`got no answer in 15 s` WARN and then the host's `built for player N` line, and the server keeps two pieces at the
spot (seen after `net drop` on the VM and its rejoin: both placed in the VM's world, or the host's has a copy over its
own); NO when the VM adopts (`is the host's piece now`).

In the code since PR 789: `Requests::Expire` remembers a build it takes as refused (up to `MAX_LATE`, 64), and
`OnAnswer` matches a later answer against it (`TakeLate`, however late): a `kApplied` for a piece still kept as ours
(`KeptStateOf`) is adopted, and `Adopt` withdraws our own report of it first (a `kScrapped` of ours,
`Pending::reported`). A piece moved, turned, wired or built on since it was kept is not taken over: it stays the
friend's, and the host's piece is asked to go, a scrap of it (`WithdrawHosts`; refused, both stand, a WARN; outside the
model, see Left out). A late refusal changes nothing. `Slow` still models the
code before it (`Fixes = {}`) and must still violate; `FixLate` and `Fixed` model the code now. Proven by code trace
before the fix (the expired request erased in `Expire`, the answer dropped at `OnAnswer`'s `answersUnknown`), and the
game-free half pinned in `tests/SharedWorkshopTests.cpp`.

### 2. A build asked into a failing link vanishes (fix `resend` in the code since PR 789)

`Workshop_Drop.cfg`, `NoLossAtRest`. The friend builds; the request is lost with the link (the server stops hearing
the friend before it reads it); the friend's game notices the failure before 15 s and drops the waiting piece
(`DropPending`, `WorkshopSync.cpp:7488-7503`: the host's copy is to come "if it was built"). It wasn't: after the rejoin
no world has the piece, and the friend's materials are spent.

Suggested fix (`"resend"`): a waiting build survives the drop (the piece stays, the request open) and is asked again
after the welcome; the host's game answers again, without building twice, a request for a piece it made already.

Not fixed in the code: see finding 3.

Rig repro: suspend the host's game process; within 10 s the VM places a piece at the host's settlement and then
`net drop` on the VM (before 15 s). Resume the host after the VM's drop. YES when the VM's log has `still waiting for
the host's answer, goes`, the host's log has no request line from that player, and after the rejoin neither world has
the piece; NO when the host builds it (the request got through).

In the code since PR 789, for builds and wires both (a wire is taken off as it is asked, so a lost wire request lost
the wire and its copper): `ResetShared` no longer drops a sent build (`Requests::LinkLost`): it stays standing, its
request open, and the first frame after the welcome asks it again, unchanged and under its number
(`ResendAfterFailure`, `Requests::Resend`; a build whose piece the player scrapped while the game was out is not asked).
The host's game remembers what it made for each request (`SharedWorkshop::Served`: who asked, the number and the request
itself, so a friend's game started anew is never answered for an old number) and answers a repeated request again with
the same piece while it still stands as the same object at that bench and spot (a deleted piece's runtime id can go to
another); one being made is left to that; one made and scrapped, stored or moved since is answered `kNoSuchPiece`, and
the friend's piece goes (`Outcome::kDrop`, modelled as the "gone" answer). With no memory of it (a reload, or the host's
game started again) a build is answered with the host's own piece of that object at the asked spot, if one stands
(`SharedWorkshop::AskedAgain`). Only leaving the session for good (a server
switch: `WorkshopSync::OnSessionLeft`) drops what waits, as before. `Drop` still models the code before it.

### 3. A piece kept while the link fails unnoticed stands only in the friend's world (fix `reask` in the code since PR 789)

`Workshop_Unnoticed.cfg`, `AgreeAtRest` (with finding 2's fix on, so finding 2 doesn't show first). The server stops
hearing the friend; the friend builds, the request expires before the friend's game notices (15 s against the
transport's 20 s), and the friend keeps the piece and reports it, into the dead link. The friend's game notices, keeps
the piece, rejoins; the own-pieces list after the welcome lacks it, and the audit only looks for pieces the list has
(`WorkshopAudit.h:16-24`). At rest the piece stands in the friend's world alone, in the host's settlement.

Suggested fix (`"reask"`, with `"resend"`): at a link failure, a piece kept because its request expired waits again:
it is asked anew after the welcome, and its own report, if the server kept it, is withdrawn by the audit. The host's
game answers at once if it made the piece already, so the same fix covers finding 1 when its answer was lost with the
link.

Not fixed in the code. A failure our game notices drops every waiting build at once (`WorkshopSync::Reset`,
`ResetShared`, the same step as leaving), and a piece kept on expiry is reported once into the link (`KeepOwn`). The
fix needs the host's game to answer a request asked again for a piece it built already, which the request and answer
(`SharedWorkshop.h` `Requests`, `WorkshopSync.cpp`) don't do today: it is a change of its own, not the kept and resent
reports the other findings here now have (`src/game/LinkOutbox.h`).

Rig repro: suspend the host's game process for 25 s; while it is suspended the VM places a piece at the host's
settlement. The VM's request expires at 15 s (the WARN), its game times out at 20 s and rejoins after the resume. YES
when, after the rejoin, the piece stands in the VM's world and not in the host's (and no `built for player N` on the
host); NO when the host has it.

In the code since PR 789: at a link failure a build taken as refused whose piece still stands as ours (`KeptStateOf`) is
reopened under its number as reported (`Requests::LinkLost`) and asked again after the welcome. Its own report is
withdrawn when the answer makes it the host's (`Adopt`) or says the host's piece is gone (`Outcome::kDrop`), not by the
audit as suggested: the audit sees the piece standing (`kStands`) and leaves it. Refused again, it stays ours and is
reported again. A reasked piece is ours: a save or leaving never deletes it, and a scrap of it meanwhile is reported
(`Requests::IsReported`). The model's `FRecvOwn` now says what the audit does (gone only for a piece our world doesn't
have as ours: `none` or `adopted`), and the withdrawal is `FRecvAns`'s. `ResetShared` also cleared `keptOwnPieces`, which
the put-away of our own pieces at the host's settlements (`PutAway.h`) reads; that put-away hides only a piece a copy of
the host's covers at its spot (`PutAwayCovered`), so a kept piece with no host piece over it stays shown either way (the
rig's control run on the code before, `sharedws-link`, 2026-12-03). `keptOwnPieces` now lasts until the session is left
for good or a load. `Unnoticed` still models the code before it.

### Log events needed (Workshop)

| Action | Line needed (player N, piece and workbench form ids, request number) | Logged today |
| --- | --- | --- |
| `FBuild` | `our <piece> ... asked of the host as request <seq>` | yes, `WorkshopSync.cpp:5663` |
| `FExpire` | `request <seq> ... got no answer in 15 s: taken as refused` | yes, `WorkshopSync.cpp:7456` (WARN) |
| `FRecvAns` | `request <seq> (...): <answer>` / `adopted as our copy` | yes, `5545`, `5435` |
| `HRecvReq`, `HFinish` | `player N's request <seq> ...: <answer>`; `built for player N` | yes, `6189`, `7343` |
| `SrvFromF`, `SrvFromH` | `server: player N's request <seq> to the host` / `answer <seq> dropped (player gone)` / piece kept or erased | no (only the audit's removals, `Server.cpp:3615`) |
| `FRecvOwn` | `own pieces: <n> listed, <m> reported gone` | in part: `Server.cpp:3615` |
| `ClientDrop` | `still waiting for the host's answer, goes`; `leaving: <n> copies removed` | yes, `7502`, `10402` |
| `FRecvWelcome` (resend), `HRecvReq` again | `request <seq> (...) asked again after the link failed`; `player N's request <seq> (...) asked again: made already as <id>` | yes, since PR 789 (`ResendAfterFailure`, `OnRequest`); `wsmode`'s `link:` part counts them |
| `FRecvItem`, `HRecvItem` | `placed a copy of player N's <piece>` / `not placed: ours stands there` | no |

### Replay-testable code (Workshop)

`SharedWorkshop.h` (`Requests`: `FBuild`, `FExpire`, `FRecvAns`; `Judge`), `WorkshopApply.h` (`OursAt`, `Place`,
`Discard`: `FRecvItem`, `HRecvItem`), `WorkshopAudit.h` (`FRecvOwn`) and `common/WorkshopStore.h` (the book: `SrvFromH`,
`SrvFromF`, `SrvHello`) are free of the game, with `tests/SharedWorkshopTests.cpp`, `WorkshopApplyTests.cpp`,
`WorkshopAuditTests.cpp` and `WorkshopStoreTests.cpp`; the server's relays run in `tests/ServerFixture.h`. `HandOver`,
`Adopt`, `KeepOwn` and `MakeRequests` are in `WorkshopSync.cpp`, in the game.

### A note on the link model

`ItemPickup`, `QuestStage`, `KillLoot` and `Workshop` have `Reaches` hold only while no hello of the player waits in its
link (`HelloPending`): between a game dropping its connection and the server reading the new hello, what the server
sends goes down the closed connection and is lost. `ItemPickup` got it last; before, its server delivered those to the
rejoined game ahead of its welcome, and the log checker needed a step of its own to lose them (a run that met it was a
false misfit). With it, `ItemPickup`'s findings 1 to 4 are found as before (the same trace lengths), and its passing
models still pass with fewer states. `ItemPickup`'s `SrvHello` sends the welcome only when no later hello of the game
waits behind the one it reads (with two failures, a welcome to the first hello must not reach the second connection).

Neither delivery rule is exactly the transport. A rejoining game opens its Steam connection anew
(`SteamTransport.cpp` `SteamClient::Run`): it drops what the server sends until it hears the server's keepalive (once a
second), and only then sends its hello. While the server still has the old connection, what it sends before that
keepalive is lost, and what it sends after it and before it reads the hello reaches the new connection ahead of the
welcome: a lost prefix and a delivered rest, within about a second. `JoinSync`'s `Reaches` delivers all of it (a
game takes container changes at any time, its comment says); the four specs above lose all of it. A model
with both would let the server's sends in the window be lost or delivered, the delivered ones after the lost ones.
`Workshop.tla`'s `ClientDrop` also drops a hello the server hasn't read yet: with two failures a game can rejoin, fail
before its welcome and rejoin again, and a welcome to the first hello must not reach the second connection. `QuestStage`
and `KillLoot` run one failure, where that can't happen.

## WeaponFire: what is modelled

Line numbers in the WeaponFire sections are those of `main` at 530d0c4cd0.

A friend's shot (or the shot of an NPC their game runs) reaches the watcher's game and is replayed on the actor that
stands for the shooter there: the friend's stand-in, or our copy of the NPC. Both are puppets: one hold map
(`fireReplays`, by form id), one animation-event hook and one `Projectile::Launch` hook serve both, and neither fights
on its own (`PuppetCombat::Runs`, `Puppets.cpp:1605`), so every fire of theirs comes from a replayed attack. The replay
decides what the actor's own fire comes to (`ShotReplayOf`, `WeaponFire.cpp:176`; `AttackKind::ShotReplay`,
`AttackKind.h:136`), arms the hold for a held one or forgets it for any other, before the graph is told
(`WeaponFire.cpp:739-745`), then asks the graph for "attackStart" (`770-776`), which it takes or refuses. A taken attack
has the graph send its own "WeaponFire" a little later, once, or twice for a two-round burst. That fire is kept from the
engine when the actor's hold is armed and no older than `HOLD_FIRE_FOR`, 1.5 s (`HoldsReplayedFire` `257-279`,
called at `414`; `AttackKind::HoldsOwnFire` `AttackKind.h:60`). A fire the hold lets through has the engine launch the
gun's projectile, and the hook (`InertShots.cpp` `LaunchInner`, 283) swaps it for an inert copy when `InertShot::Swaps`
says so (`InertShot.h:77`: a stand-in's or a copy's record that goes off, a stand-in's plain bullet or beam; the hook
does not read the trails toggle), launches it neutral when no copy can be had (`LaunchNeutral` `263-281`: the engine's
record with its blast and damage taken off; an engine caller is never handed an empty projectile, which crashed games,
GitHub 554), and leaves it as the engine's own otherwise (a stand-in's sent where its friend aimed, `330-350`). An
inert copy of a plain record passes through bodies (`ValidImpactHook` `652-668`, `InertImpact.h`); nothing else does.

Time is in ticks of `HOLD_FIRE_FOR`. The guns are abstracted by what they fire: a plain bullet or beam (what every game gun that fires a bullet or a beam has;
its record), the same from a gun whose enchantment lands on a hit, a hitscan record (no game gun has one; a mod's), a record
that goes off, and a stream (a flamer, a harpoon: fired as the engine's own by design, hurting nobody at the puppet's
zero attack damage, `Puppets.cpp:1960`).

### Variables

| Variable | Meaning | Code |
| --- | --- | --- |
| `hook` | the inert launch is in (set at start) | `InertShots::Installed` |
| `room` | an inert copy of the actor's record can be had (set at start) | `CopyOf` (`InertShots.cpp:141`), `CopyRoom` (`InertShot.h`), `HasRoom` (`109`, `MAX_LIVE` 64) |
| `trails` | the trails are on | `shotTrailsOn` (`WeaponFire.cpp:150`), bFriendShotTrails, dev `trails` |
| `now` | the time, in ticks of `HOLD_FIRE_FOR` | `steady_clock` |
| `gun[a]`, `drawn[a]` | what the actor's gun fires; its gun is out | `MuzzleFlash::GunProjectile`; `GetWeaponMagicDrawn` |
| `armed[a]` | when the actor's hold was last armed (`NoArm`: none) | `fireReplays` (`WeaponFire.cpp:142-145`) |
| `pend[a]` | the fires its taken attacks still owe, each with its replay's decision and the tick it comes by | the animation graph |
| `shots` | replays so far | - |
| `launches` | what each fire came to: held, inert, neutral or the engine's own ("real"), with the replay's decision | `firesHeld=`, `trails=`/`firesInert=`, `neutralLaunched`, `firesLetGo=` |

Constants: `StandIns`, `Copies`, `StandInGuns`, `CopyGuns`, `HookAt`, `RoomAt`, `TrailsAt` (the values a run may start
with), `Toggle`, `Equips`, `Late`, `MaxShots`, `MaxFires`, `MaxTime`, `Fixes`.

### Actions

| Action | Code |
| --- | --- |
| `Replay` | `PlayShot` (`WeaponFire.cpp:689-806`): `AttackKind::ReplayShot` (gun put away: sound only, nothing armed or forgotten), `ShotReplayOf` (176-198), `ArmReplayedFire` (244-254) or `ForgetReplayedFire` (238-242) at 739-745, then `NotifyAnimationGraphImpl("attackStart")` and the retry after `bAnimationDriven` (768-776) |
| `Fire` | `OnActorAnimationEvent` (`WeaponFire.cpp:397-465`): `HoldsReplayedFire` (257-279, at 414); not held, the engine's weapon fire calls `Projectile::Launch`: `LaunchInner` (`InertShots.cpp:283-481`): `Swaps` at 312, `LaunchNeutral` (263-281) at 363-389 and 391-408 |
| `Tick` | time; a taken attack's fire comes within `HOLD_FIRE_FOR` of its replay (`Late`: later) |
| `ToggleTrails` | dev `trails on|off` (`DevCommands.cpp:2009`), `SetShotTrails` (`WeaponFire.cpp:1610`) |
| `Equip`, `Draw` | the stand-in's equipment follows its friend's; after every change it holsters and draws again (`docs/DESIGN.md`, "Weapon fire"), which ends the attack it was playing |

Invariants: `NoRealBullet` (no stand-in's bullet or beam leaves as the engine's own record: every fire is held or
swapped), `NoStandInHit` (no stand-in's bullet or beam can hit anyone: the engine's record, or a neutral one, whose
damage is zeroed but whose impact on an actor stands; a hit is a hit event, a reaction and the damage marker, with or
without damage), `NoDoubleBlast` (no stand-in's or copy's shot that goes off leaves with its blast, which is the
shooter's game's report), `HeldMatchesTaken` (every fire of a taken attack whose replay decided "held" is held; asked
where the trails stay as they started, see below), `UnheldIsCounted` (a stand-in's plain bullet or beam the hold misses is swapped inert, so the watcher's `trails=` counts it). A copy's plain shot is the engine's own by design (its owner's game
reports what it hits), and so is anyone's stream: neither is asked about.

### Left out

The direct launch (`InertShots::Launch`, dev `trails mode refused|always`, off by default: `LaunchDirect`), the aim and
the shooter's record a launch is made from (`ShotAim`, `Expect`), the muzzle flash and the sound, throws (`ThrowReplays`,
held by their own map) and swings, an unknown projectile (`a_known` false) and an enchantment that goes off (no game gun
has one), the hold map's cap (`MAX_FIRE_REPLAYS`, 64 actors armed within 1.5 s: a new one is then not armed, and none
are that many), a puppet's AI let run for a moment (`Puppets::AllowAI`, getting into power armor), a stand-in
unregistered with a fire still to come (`IsRegistered` false: the hook leaves its launch to the engine), and the impact
patch not going in (`InertShots.cpp:672-704`: then every trail hits, 0 damage, with a WARN). A fire comes from the gun the
actor holds when it comes; a gun change ends the attack (`Equip`), so a fire never comes from another gun than the one its
replay decided for. Two actors, three replays, two fires an attack.

## WeaponFire: findings

`WeaponFire_Calm.cfg` (a stand-in and a copy, every gun, gun changes, two-round bursts, refused attacks, back-to-back
replays of different kinds, the hook in or not, every fire within 1.5 s of its replay) passes all four, and
`WeaponFire_Toggle.cfg` (the trails toggled mid-burst) the three safety ones: with fires in time, the hold and the hook
between them never let a stand-in's bullet or beam fly as the engine's, and never let a blast go off twice. Each finding
below has its fix model, and `WeaponFire_Fixed.cfg` runs every setting at once with both fixes.

### 1. A stand-in's trail launched neutral can hit whoever it reaches (fix `passneutral` in the code since PR 784)

`WeaponFire_NoRoom.cfg`, `NoStandInHit`. With the trails on, a stand-in's plain bullet or beam is decided "inert"
(`AttackKind::ShotReplay` does not ask whether a copy can be had), the hold is forgotten, and the graph's fire reaches
the hook. With no inert copy of its record to be had (the room for copies of the stand-ins' and copies' own records full: 96 copies for a plain record,
`MAX_COPIES - COPIES_FOR_BLASTS`, copies never freed; or 64 inert shots in flight, `MAX_LIVE`; or the engine made nothing
from the copy) the hook launches it neutral, `LaunchNeutral` (`InertShots.cpp:263-281`): the engine's own record, its
damage zeroed. Its impact on an actor is not refused: `ValidImpactHook` (652-668) refuses only a projectile whose base is
in `trailCopies`, the inert copies of plain records, and a neutral launch's base is the engine's record. So the trail
hits with 0 damage, which is what 0.21.0 ended for trails: a hit event, a reaction, an NPC that flees, turns on the
stand-in or becomes shared, the player's hit counters (`puppetHits=`). The fire that escapes the hold (finding 2, and the
trails toggled on, below) goes the same way when there is no copy. Reachable: GitHub 554 was a friend whose mod's dozens of
rounds filled the room; after it, every new plain record of every stand-in flies neutral for the rest of the game.

Suggested fix (`"passneutral"`): a stand-in's neutral launch passes through bodies as an inert trail does: `LaunchNeutral`
puts the projectile it made (when the shooter is a stand-in and the record is a plain trail) in a small lock-free list,
and `ValidImpactHook` refuses its impacts on an actor as for a `trailCopies` base (the record can't be the key: a copy's
plain shot of the same record must still hit). With it, the decision could also hold a stand-in's plain shot when
`Prepare` could make no copy (arm the hold, no trail), so only a fire that escapes the hold is ever neutral.

In the code since PR 784, for the whole class rather than the neutral launch alone: every launch of a stand-in's plain
bullet or beam that does not fly from an inert trail copy lists the projectile itself (`InertImpact::Lists`,
`InertImpact::Flying`, 64 slots, the oldest overwritten), and `ValidImpactHook` refuses its impacts on an actor as for a
`trailCopies` base: `LaunchNeutral` at its three callers, and a swapped launch made from the copy of a record that goes
off (a friend's shot that named an Explosive round: that copy is not in `trailCopies`, a hole the model does not have,
as its `Launch` has no sent record). A projectile is known by its address, form id, shooter's handle and base, and each
listing is taken off by its own token once the shot is gone: the engine hands a freed projectile's address and form id
straight to the next it makes, often the same stand-in's next shot, before the frame sees the first gone, so neither
address nor form id is a key, and a forget by key would take the next shot's listing off. The one-frame window between a
listed shot's end and the frame that sees it is closed for everyone but the same stand-in's shot of the same record,
which passes through anyway. The model has no address reuse, so none of this is in it. A stand-in's plain record left to
the engine when it was unregistered between `IsPuppet` and `IsRegistered` (the model's "stand-in unregistered", left out)
is not listed: it is not kept, so nothing would take it off. `NoRoom` still models the code before it (`Fixes = {}`) and
must still violate; `FixPassNeutral` is the code now. The second half of the suggestion (hold a stand-in's plain shot when
`Prepare` made no copy) is not done.

Rig repro: needs a way to fill the room, which no dev command has: a test build with `MAX_COPIES` lowered to 33 (room for
one plain record), or a friend equipping that many modded calibres. Then the VM's player fires a second gun of another
plain record at the host's player (trails on, 300 u). YES when the host's `net status` shows `neutralLaunched` rising
with `puppetHitsOnUs=` or `puppetHits=` above 0; NO when the hits stay 0.

### 2. A fire that comes more than 1.5 s after its replay is not held (hypothesis)

`WeaponFire_Late.cfg`, `NoRealBullet`; `WeaponFire_LateNoHook.cfg`, `NoDoubleBlast`. The hold is a window from the
actor's last replay, not the attack's own: a taken attack whose "WeaponFire" comes later than `HOLD_FIRE_FOR` with no
replay in between (a lone shot, the last of a burst) is let through (`HoldsOwnFire`'s `a_sinceReplay <= HOLD_FIRE_FOR`).
What then flies depends on the hook: a plain bullet or beam is swapped inert all the same (harmless: it shows as a trail
with the trails off), but a stand-in's hitscan record (a mod's: `Swaps` takes no hitscan record) leaves as the engine's own
bullet (`Late`), and without the hook (another plugin's hook on `Projectile::Launch`'s entry, `EntryMatches`) every held
record does, a copy's missile with its blast, so it goes off in both games (`LateNoHook`). Not shown to happen: it needs
the graph to fire more than 1.5 s after it took "attackStart". The fires seen on the rig came at once
(`fired <n> ms after a replayed shot`, the first 20 logged); a gun with a wind-up (the Gatling laser's spin, the Gauss
rifle's charge) is where to look. Fires in time, the model passes (`Calm`).

Suggested fix (`"sticky"`): no window. A replay's decision stands until the actor's next replay makes another
(`ArmReplayedFire` keeps the entry; `HoldsReplayedFire` drops the time test; `ForgetReplayedFire` as now). A puppet never
fires on its own (`PuppetCombat`), so the only fires a sticky hold could keep are those of its own replayed attacks (and,
for a moment in power armor, its AI's, which are better held). The map's cap then evicts the oldest entry rather than
refusing a new one. The hold's bookkeeping is in `WeaponFire.cpp`'s anonymous namespace with the engine; moved to a
game-free header (say `FireHold.h`: `Arm`, `Forget`, `Holds`), it could be replay-tested against this model (below).

Rig repro: the trails off on the watcher, the VM's player fires single shots of the Gatling laser and then of the Gauss
rifle (charged) at a wall. YES when the host's log has `fired <n> ms after a replayed shot` with n above 1500, or
`firesHeld=` short of the attacks the graph took while `trails=` rises (an escaped fire swapped inert: `steps.sh`
`_trail_burst` checks exactly that); NO when every fire comes well inside 1.5 s.

### Seen, and left as they are

- The trails toggled on while a held shot's fire is still to come: the next replay decides "inert" and forgets the hold
  (`ForgetReplayedFire`, as for a pistol's shot before a flamer's), the held shot's fire is let through and the hook swaps
  it inert (it doesn't read the toggle). So `HeldMatchesTaken` fails (TLC: 5 steps, a scratch copy of `Toggle` asking
  it) and `NoRealBullet` holds: one shot flies as a trail. Toggled off, the other way, an inert shot's fire is held: one
  trail fewer. `docs/DESIGN.md` says the same of the hook. The rig's trails step toggles before its burst and reads the
  counters before it toggles back, so it never meets it.
- A late fire of a stand-in's plain record with the hook in (finding 2's timing, the game's own guns) is swapped inert:
  `HeldMatchesTaken` fails, `NoRealBullet` holds (TLC, 5 steps). `steps.sh` counts it as a failed hold.
- Over-holding: a later held replay's arm holds an earlier not-held attack's fire still to come (a trail not drawn).

### The 2026-12-02 soak's trails-off burst: no real bullet

The soak's trails step failed `10mm shot by host (trails off): held as before (firesHeld)`, 6 where it asked 7: the
host's rolled 10mm fires two rounds a click, four clicks 1.4 s apart, so 8 shots were replayed on the VM's stand-in
with the trails off there, `trailsHeld=` rose 8 and `firesHeld=` 6. Were the 2 rounds not held fired, and could one have
left as a real bullet? `WeaponFire_Soak1202.cfg` is that burst: one stand-in, its plain 10mm record, the trails off, the
hook in, the inert copy made (the trails-on bursts before it had launched the same record inert), eight replays in any
order and timing, each taken or refused, a taken one firing once or twice, and each fire as late as past the window
(`Late`, more than the burst's own timing allows). It passes `NoRealBullet`, `NoStandInHit` and `UnheldIsCounted`.

- Round 2 of a pair is decided like round 1 (held: the trails off, the same gun), so its replay re-arms the hold at its
  own time (`ArmReplayedFire`); nothing forgets it. Round 1's fire arriving after round 2's replay is held, the window
  then counted from round 2's replay, the later one. Only a non-held decision forgets the hold (the trails on, another
  gun), and the burst had none. So a fire escapes only by coming more than 1.5 s after the latest replay.
- A fire that escapes goes to `Projectile::Launch`, whose hook swaps a stand-in's plain record whatever the trails
  (`InertShot::Swaps`), and counts it: `++trails` in `LaunchInner` for every swapped trail (`UnheldIsCounted`). The
  engine's own record could fly only with no hook, or with no copy (neutral, not counted in `trails=`), and the hook and
  the copy were both there. TLC finds such an escape (a scratch copy asking `HeldMatchesTaken`: 5 steps), and it ends inert.
- The watcher's counters over the burst: `trails=` +0 (`nothing launched inert`), `inertRefusedFull=` +0,
  `puppetHits=` and `puppetHitsOnUs=` +0. With `trails=` still, no fire of the burst escaped the hold, so the 2 rounds
  fired nothing: the graph refused them (a new attack while the last played). The trails-on burst just before shows the
  same refusals: 12 shots, 10 trails. With the fires in time (`Late` off) every fire is held (`HeldMatchesTaken` passes),
  so `firesHeld=` 6 is the 6 attacks the graph took. #774 had the check ask exactly that (`_tr_held_need`), but the
  re-run's round 2 (soak-20261202-230549) had the graph take 10 of 10 replayed attacks and 9 fires held, with `trails=`
  still: a taken attack does not always fire either, so the model's "a taken one fires once or twice" is not the whole
  graph (it can fire none). The check no longer reads the takes: the rig's guns are fixed to the plain semi-automatic
  10mm and laser (one round a click), which launch or hold every shot (`steps.sh` `_tr_roll`, `_tr_need`).

What would show a real bullet, in the watcher's (the VM's) log and status: `InertShots: <stand-in>'s launch of <record>
sent where its friend aimed` (the engine's own record, and `standInsAimed=` rising), or `a launch of <record> that could not
be made inert (...) flew as the engine's` (neutral; a WARN, the first 20, and no status counter), together with
`puppetHits=` or `puppetHitsOnUs=` above 0 and, in the host's game, a hit from the stand-in. An escaped but harmless fire
shows as `trails=` rising with the trails off (and `InertShots: <stand-in>'s plain <record> ... launched as a trail`, the
first 20). The plugin logs of that run were not read for this (the soak held the rig); those are the lines to grep for.

### Log events needed (WeaponFire)

| Action | Line needed | Logged today |
| --- | --- | --- |
| `Replay` | `<actor>'s shot replayed: <held|inert|fired>, attackStart taken|refused` | in part: `firesInert=` lines, the first 20 (`WeaponFire.cpp:786-789`); the decision and the take no |
| `Fire` held | `<actor> fired <n> ms after a replayed shot; kept from the engine` | yes, the first 20 (`WeaponFire.cpp:277`) |
| `Fire` let through | `<actor> fired <n> ms after its last replay (<armed|forgotten>): not held` | no: `HoldsReplayedFire` returns false silently |
| `Fire` neutral | `a launch of <record> that could not be made inert (<why>) flew as the engine's`, and a status counter | the line yes, the first 20 (`InertShots.cpp:278`); `neutralLaunched=` is in `net status` since PR 784, with `neutralListed=` and `neutralPassThrough=` |
| `Fire` the engine's | `<actor>'s launch of <record> sent where its friend aimed` | yes, the first 20 (`InertShots.cpp:344`) |

### Replay-testable code (WeaponFire)

The decisions are free of the game and unit tested: `AttackKind::ShotReplay`, `HoldsOwnFire`, `ReplayShot`
(`tests/AttackKindTests.cpp`), `InertShot::Swaps`, `MayComeBackEmpty`, `LaunchDirect` (`tests/InertShotTests.cpp`),
`InertImpact::Refused` (`tests/InertImpactTests.cpp`). What the model checks is their bookkeeping: the hold map
(`fireReplays`, `ArmReplayedFire`, `ForgetReplayedFire`, `HoldsReplayedFire`) and the order `PlayShot` calls them in,
which live in `WeaponFire.cpp`'s anonymous namespace beside the engine calls, so no test reaches them. Moved to a game-free
header with fix `sticky`, a `WeaponFireGen.tla` and a replay test could drive it (the decision as an input, the
graph's takes and fires as steps, compared on what each fire comes to).

## SavePath: what is modelled

Line numbers in the SavePath sections are those of `main` at ad60a335f8 (PR 764, 7de19edcb8, is in it; `Code = "pre764"`
models 0.27.0 as it was before).

A game's save while friends' stand-ins stand in its world. Before the save each of ours standing in a cell is kept
through it (`SaveGuard::KeepThroughSave`, `SaveGuard.cpp:922-966`; `RemotePlayers::DespawnAll`, `RemotePlayers.cpp:2587`):
its record of changes is dropped and it carries the engine's temporary flag, `formFlags` bit 14, until the save is
written, so the engine adds no record for it and the save's write skips it (`ThroughSave.h:18-37`). Any other of ours is
taken out (disabled, its record dropped, deleted after the save). Then `SaveGuard::BeforeSave` sweeps the forms' map for
loose created references (`Sweep`, `SaveGuard.cpp:738-797`): ids picked under the map's read lock, each looked up again
after it and read through (its base, `IsDeleted`, and `Anchored`, the engine's save anchor, which calls
`TESObjectREFR::GetWorldSpace` through the vtable). The flag comes off in `TakeFlagsOff` (`SaveGuard.cpp:877-919`): at
`kPostSaveGame` (`AfterSave`), at the top of the next frame (`TakeLeftFlagsOff`), and first thing at the next save
(`SaveBegins`) and load.

The engine fact the model turns on (`ThroughSave.h:27`): `TESForm::RemoveFromDataStructures` (+312680), called from
`~TESForm`, leaves the forms' map alone for a form with bit 14. A ref freed while it has the flag stays in the map as a
dangling entry, and whatever walks the map next (the next save's sweep) calls into freed memory. GitHub #756 is that call:
`EXCEPTION_ACCESS_VIOLATION` at `call [rax+0x5F0]` (`GetWorldSpace`), `rax` a garbage vtable, from the save anchor
(`BGSSaveLoadInitialData::SaveInitialData`), from our sweep.

A second engine fact, missed until GitHub #810 (finding 6, `orphan` in the model): the engine's let-go of a created ref
(+C243E0: its cell unloading, `ReleaseForm`, a delete) runs `RemoveFromDataStructures` and then `SetFormID(0, true)`
(+3135D0) at once, whoever still holds the ref. With bit 14 the first returns at once and the second only writes 0 into
`formID`, so the entry under the old id stays, and `~TESForm`, which looks for id 0 by then, never takes it out. Our hold
only delays the free: a ref let go of while it has the flag and is held dangles once freed, flag off or not.

Threads. Which thread a save's F4SE messages come on decides almost everything here, and it is not settled:

- The code expects them on the main thread ("A save's message comes on the main thread", `main.cpp:192` and `:691`;
  DESIGN.md, "Kept through a save"). There `RunBeforeSaveOrLoad` runs our work at once (`main.cpp:199-204`), the save
  holds the main thread to `kPostSaveGame`, and `AfterSave` takes the flag off at once (`main.cpp:694-695`): no cell
  unloads while a ref has the flag. #756's first report, from our own crash handler, says the sweep crashed "on thread
  26432 (the main thread)", with F4SE's frames under ours.
- It also has a path for messages that come on another thread, as a load's do: the work is handed to the main thread,
  which takes it at the top of its next frame (`RunPosted`, `main.cpp:793`); when the main thread does not come in
  `MAIN_THREAD_WAIT`, 2 s, the message's thread takes the work back and runs it itself, beside the main thread
  (`main.cpp:222-232`, "the main thread didn't come in"); when the main thread took it but has not finished in 4 s, the
  save goes on without it ("late ..., and is still at it"). `kPostSaveGame` off the main thread posts `AfterSave`
  (`main.cpp:697`), whose flags come off at the next frame, and `RunFrame` returns before `TakeLeftFlagsOff` while a
  loading screen is up (`main.cpp:796-797`). #756's second report (a crash logger's stack) has F4SE's dispatch and our
  sweep above `Fallout4.exe+0BF96A0`, which it names `BGSSaveLoadThread::ThreadProc`: the save's own thread, unless the
  main thread runs that procedure itself.

The model takes the thread as a switch: `ThreadKinds` is the set of save kinds whose messages come off the main thread,
`SelfKinds` those whose work may fall to that thread. The findings say which reading each needs. The first step of the
rig repro below settles it.

The model: games `{Host} \cup Joiners` (N = 1..4 players). In game g the stand-in of each friend f is the ref `<<g, f>>`,
and stands for anything of ours a save keeps or takes out by the same rules (frame copies, lights, item and NPC copies:
`ThroughSave::Stays`). The engine's main thread may let go of a ref at any time it runs (its cell unloads: a friend gone
out of the loaded area, a door's or fast travel's old cells, a cell purged from the buffer), and frees it once nothing
else holds it. A friend may leave or drop at any time a frame of ours runs (or one still working as the save began). The
session part is the host's server: changes numbered, the session file written when asked (the host's `kPreSaveGame`,
`Session.cpp:2122`) or every `saveInterval` (`Server.cpp:6088-6097`), the host's process dying and starting again from
the file, each game's hello after it.

Switches: `Code` (`"pre764"`, 0.27.0; `"post764"`, main), `Kinds` (the saves made), `ThreadKinds` (the kinds whose
messages come on the save's thread), `SelfKinds` (of those, the ones whose work may fall to the save's thread),
`MainWrites` (the main thread runs on during a queued save's write), `Late` (the save goes on after 4 s without our work
done), `NoPost` (`kPostSaveGame` may never come), `Fixes`. To keep the models small, `Savers` names the games that save
(only their worlds change: another game's saves are the same model again, and games share nothing but the session), and
`Churn = FALSE` freezes the worlds for the session's models. In the model a fast travel's autosave is a door's (both
come with a loading screen and may find the main thread in the transition), and a sleep's, a wait's and the timed one
are a quicksave's (queued, no loading screen), so most models use `door` and `quick` for them.

What each N covers. N is the number of games; the host's world holds N - 1 stand-ins.

| N | How | Models |
| --- | --- | --- |
| 1 | exhaustive | `Solo`: the host alone, every kind, every switch and fix (no stand-in: nothing to keep) |
| 2 | exhaustive | every finding and fix model, `Calm`, the session's |
| 3 | exhaustive, with symmetry (the joiners are interchangeable) | `Fix764` (PR 764 with every kind and three saves), `Door3`, `Fixed3` (every fix, every switch) |
| 4 | exhaustive, with symmetry | `Door4` (finding 2 among three stand-ins) |
| 4 | simulation | `Sim4`: 10,000 behaviours of up to 150 steps, every game saving, every kind and switch, the session with a restart, every fix. `Fix764` at N = 4 run exhaustively did not finish in 10 minutes (2.3 million distinct states, the queue still growing), so N = 4 is covered by simulation |

Sessions of more than 4 players are not modelled. The refs of one world meet only in the save's steps (each kept or
taken out, each swept), never each other, so more players add more refs dropping in the same save, which N = 3 already
has two of. A simulation draws behaviours at random (`-seed 1`, a stream per worker): it passes when none of those drawn
breaks an invariant, which is evidence, not proof. As a check that it can fail, `Sim4` without the fixes finds finding 4
within its first 1,500 states.
A config's `\* TLC options:` line gives `run.sh` its simulation options, and `runall.sh` counts a simulation that ends
without an error as a pass.

Results (CI's run of the models since DespawnAll's read is two steps and fix `"workpins"` was added, its traces the ones
in `traces/`; a run elsewhere can differ a little in counts and times). N = 2 unless said; "queued" is
`ThreadKinds` = every autosave and the quicksave, "self" `SelfKinds`; a simulation's count is of the states it drew, not
distinct ones:

| Model | Bounds and switches | Expected | Got | Distinct states | Depth / trace | Time |
| --- | --- | --- | --- | --- | --- | --- |
| `SavePath_Solo` | N = 1, every kind, queued, self door, `Late`, `NoPost`, 764, every fix, 2 saves, 1 load | pass | pass | 370 | 19 | 1 s |
| `SavePath_Calm` | manual and exit saves only, 0.27.0, 3 saves, 1 load | pass | pass | 5,400 | 36 | 1 s |
| `SavePath_Quick` | 1 quicksave, queued, the main thread stopped while it is written, 0.27.0 | violates `NoDanglingForm` | violates `NoDanglingForm` | 281 | 12 steps | 1 s |
| `SavePath_QuickCrash` | as `Quick`, 2 quicksaves | violates `NoCrash` | violates `NoCrash` | 931 | 22 steps | 1 s |
| `SavePath_QuickThenManual` | as `Quick`, a quicksave and a manual save | violates `NoCrash` | violates `NoCrash` | 1,530 | 21 steps | 1 s |
| `SavePath_FreedWrite` | as `QuickCrash` | violates `NoFreedWrite` | violates `NoFreedWrite` | 470 | 15 steps | 1 s |
| `SavePath_AllOnMain` | every kind, every save on the main thread, 0.27.0, 3 saves, 1 load | pass | pass | 12,144 | 36 | 1 s |
| `SavePath_AllOnMainNoPost` | door autosaves on the main thread, `NoPost`, 0.27.0, 2 saves | violates `NoCrash` | violates `NoCrash` | 1,238 | 20 steps | 1 s |
| `SavePath_AllOnMainNoPost764` | as `AllOnMain` with `NoPost`, 764 | pass | pass | 13,992 | 37 | 1 s |
| `SavePath_Fix764` | N = 3, every kind, queued, no self, `NoPost`, 764, 3 saves, 1 load | pass | pass | 530,032 | 48 | 36 s |
| `SavePath_Door` | 1 door autosave, queued, self door, 764 | violates `NoCrash` | violates `NoCrash` | 445 | 8 steps | 1 s |
| `SavePath_Door3` | as `Door`, N = 3 | violates `NoCrash` | violates `NoCrash` | 2,133 | 8 steps | 1 s |
| `SavePath_Door4` | as `Door`, N = 4 | violates `NoCrash` | violates `NoCrash` | 6,904 | 8 steps | 2 s |
| `SavePath_DespawnRead` | as `Door`, fix `pin` | violates `NoCrash` | violates `NoCrash` | 456 | 8 steps | 1 s |
| `SavePath_SweepRead` | as `Door`, fix `workpins` | violates `NoCrash` | violates `NoCrash` | 1,128 | 12 steps | 1 s |
| `SavePath_FixPin` | as `Door`, 2 saves, fixes `pin`, `workpins` | pass | pass | 6,704 | 30 | 1 s |
| `SavePath_OffMain` | as `FixPin` | violates `FreedOnMain` | violates `FreedOnMain` | 3,158 | 17 steps | 1 s |
| `SavePath_FixMainRelease` | as `FixPin`, 1 load, fixes `pin`, `workpins`, `mainrelease`, `loadrelease` | pass | pass | 18,656 | 32 | 2 s |
| `SavePath_MainReleaseLoad` | as `FixMainRelease`, fixes `pin`, `workpins`, `mainrelease` | violates `NoHoldIntoLoad` | violates `NoHoldIntoLoad` | 3,998 | 13 steps | 1 s |
| `SavePath_Late` | 1 quicksave, queued, `Late`, 764 | violates `NoOursWritten` | violates `NoOursWritten` | 79 | 4 steps | 1 s |
| `SavePath_FixWait` | quick and door, self door, `Late`, 764, every fix, 2 saves | pass | pass | 8,534 | 30 | 1 s |
| `SavePath_Session` | both games save (quick, manual), 2 changes, 1 host restart, 1 load, frozen worlds, 764 | pass | pass | 2,355,332 | 40 | 1 min |
| `SavePath_SessionLate` | as `Session`, `HelloLate` | violates `SessionMatchesSave` | violates `SessionMatchesSave` | 4,030 | 6 steps | 1 s |
| `SavePath_Fixed3` | N = 3, every kind, queued, self door, `Late`, `NoPost`, 764, every fix, 2 saves, 1 load | pass | pass | 1,625,852 | 41 | 1 min 57 s |
| `SavePath_Travel` | 1 fast travel autosave, queued, self travel, `NoPost`, 764, fixes `pin`, `workpins`, `mainrelease`, `loadrelease`, `waitwork` | violates `NoDanglingForm` | violates `NoDanglingForm` | 2,148 | 16 steps | 1 s |
| `SavePath_FixReplay` | as `Travel`, 2 saves, 1 load, and fix `replay` | pass | pass | 18,656 | 32 | 2 s |
| `SavePath_TravelLoad` | as `Travel`, 1 load, without `NoDanglingForm` | violates `NoCrash` | violates `NoCrash` | 5,290 | 17 steps | 1 s |
| `SavePath_FixPrune` | as `TravelLoad`, and fix `prune` (not `replay`) | pass | pass | 5,496 | 21 | 1 s |
| `SavePath_PruneNoReplay` | as `FixPrune`, 2 saves | violates `NoCrash` | violates `NoCrash` | 13,205 | 22 steps | 1 s |
| `SavePath_Sim4` | N = 4, all save, all 7 kinds, self door and travel, `Late`, `NoPost`, 764, every fix, 3 saves each, 1 load, 3 changes, 1 restart; 10,000 behaviours of up to 150 steps | pass | pass | 7,405,229 drawn | - | 2 min 19 s |

`Refs` is written as a union of enumerated sets: written as a filtered set (`{r \in Games \X Games : r[1] # r[2]}`),
TLC 2.19's simulation reached states no exhaustive run reaches, with functions applied outside their domain, and reported
a violation that was not there.

### Variables

| Variable | Meaning | Code |
| --- | --- | --- |
| `life` | live, freed, or gone with its process | the ref's memory |
| `cell`, `dying` | in a loaded cell; let go of by its cell, the unload still holding it | `parentCell`; the engine's unload |
| `mod` | ours in use, taken out for the save (`grave`), deleted (`del`) | `DeleteActor`, the graveyard, `SetDelete` |
| `rec` | the engine's list of changes has a record for it | `BGSSaveLoadGame`'s change map (`SaveGuard::HasRecord`) |
| `bit` | `formFlags` bit 14 | `ThroughSave::TEMPORARY` |
| `inMap` | the forms' map has an entry for it | `TESForm::GetAllForms` |
| `junk` | freed, and its first word no longer a game vtable | `ThroughSave::GameVtable`, `LiveForm` (`SaveGuard.cpp:701`) |
| `kept`, `held` | in the book of the save under way; our strong reference (since 764) | `throughSave`, `Held()` (`SaveGuard.cpp:88`) |
| `pin`, `got` | the save's work's strong reference (fix `pin`: the sweep's, under the forms' lock; fix `workpins`: one `DespawnAll` read too); `DespawnAll` resolved the ref and is about to read it through | `SaveGuard::SaveWork`, `LookUp`, `HoldForWork`, `PinLocked`; `RemotePlayers`' `GetActor` |
| `sw` | the sweep's progress on the ref: picked under the lock, looked up again | `Sweep`'s `loose`, the second loop |
| `todo` | not yet judged by this save's `DespawnAll` | `RemotePlayers::DespawnAll` |
| `ph`, `kind` | the save's phase and kind | F4SE's `kPreSaveGame` / `kPostSaveGame`, `AutoSave::OnPreSave` |
| `worker`, `step` | who runs the pre-save work and where it is | `RunBeforeSaveOrLoad`; the steps in `main.cpp:655-679` |
| `busy` | a frame of ours that began before the save's hold is still working | `SaveLoadHold`'s working count |
| `loading` | a loading screen is up | `Hud::LoadingScreenUp` |
| `due` | the save's end came off the main thread or not at all: the next frame takes the flags off | the posted `AfterSave`, `TakeLeftFlagsOff` |
| `crashed`, `uaf` | the game called into freed memory; our code wrote into it | |
| `offMain` | a ref of ours was destroyed by our release on a thread that is not the main thread | the last `NiPointer` let go of in `TakeFlagsOff` |
| `handed`, `stale` | fix `mainrelease`: holds a save's own thread handed to the main thread; one still held as a load began | `HandedOver` (`ThroughSave::Handover`) |
| `written`, `writtenDel` | refs of ours the last save wrote; of them, written as deleted | the save's write |
| `srv`, `file`, `req` | changes numbered; in the session file; a write asked for | `Server.cpp`, `RequestSave` |
| `applied`, `saveRev` | changes a game's world holds; its last save's | the co-save's resync point (`WorldSync::SaveResyncPoint`, `WorldSync.cpp:3862`) |
| `restarts`, `atRestart`, `hello`, `missed` | host restarts; the changes the file had; a hello owed; changes lost and not told | `Server.cpp:1336` |

### Actions

| Action | Code |
| --- | --- |
| `CellDrop`, `Release` | the engine's cell unload: the ref leaves its cell, then is let go of; freed unless we hold it (`~TESForm` leaves the map entry with bit 14) |
| `Change` | `AddChange`: the engine records a change (refused with bit 14) |
| `LoadingStarts`, `LoadingEnds` | a door or fast travel without a save |
| `Frame` | `RunFrame` past the loading screen and the hold: `TakeLeftFlagsOff` (`main.cpp:808`), and what a save took out deleted |
| `Leave` | a friend leaves or drops: their stand-in deleted (`DeleteActor`, `SetDelete`) |
| `Begin(g, k)` | `kPreSaveGame` (`main.cpp:645`): `AutoSave::OnPreSave`, `BeginSaveOrLoad`; a queued save's `Post` |
| `Take` | the main thread runs the work handed over (`RunPosted`) |
| `Timeout` | the main thread didn't come in 2 s: the save's thread runs it (`main.cpp:222-232`) |
| `SaveBegins` | `SaveGuard::SaveBegins` (`SaveGuard.cpp:973`): `TakeFlagsOff` on the worker's thread |
| `Resolve`, `Keep`, `KeepDone` | `DespawnAll` / `KeepThroughSave`: the stand-in's handle resolved to a raw pointer (`GetActor`; held with fix `workpins`), then read through: kept with the flag (held first since 764), or taken out; freed in between, a crash |
| `Pick`, `Look`, `Use`, `SweepDone` | `Sweep`'s two passes, then `Anchored` (`SaveGuard.cpp:738-797`, `860-864`) |
| `Request` | `Session::OnBeforeSaveOrLoad`'s last step: `RequestSave` (`Session.cpp:2122`) |
| `Write`, `WriteEnd`, `Fail` | the engine's write (a ref with a record and no bit goes in); a failed or cancelled save writes nothing |
| `Post` | `kPostSaveGame` (`main.cpp:688-715`): `AfterSave` at once on the main thread, posted otherwise; `NoPost`: never comes |
| `Load` | a load: `TakeLeftFlagsOff` first (`SaveGuard.cpp:1108`; fix `loadrelease`: the holds handed over too), everything of ours handed to it |
| `Make`, `Apply` | a shared change made or applied by a frame |
| `FileWrite` | the server's session write (it may fail: `SaveRetry`) |
| `Restart` | the host's process dies (the sweep's crash, or any) and starts again from the file |
| `Hello` | a game's hello to the restarted server; a count past the log is told (`Server.cpp:1336`) |

### Left out

The other pre-save steps' own objects (frame loans, inert shots, ghosts, settlement pieces) beyond what `ThroughSave::
Stays` keeps with a stand-in; the graveyard's flush and deferred delete beyond "deleted after the save"; a ref taken out
for the save getting a record again (disabled and still, it does not move); the book's cap (`MAX_KEPT`) and the engine
owning the flag (`notKeptFull`); `WindowFailed` (multiplayer off: the save's thread always runs the work); a load during
a save; the order of the forms' map (the sweep sees every ref, in any order). `MainWrites`: whether the engine's main
thread goes on during a queued save's write. A ref's refcount is abstracted to who holds it: its cell's unload, our
`Held()` list, the save's work's pins. The session part keeps one count of changes per game (JoinSync models them one by one).
Thread timing is not modelled as time: "the main thread didn't come in 2 s" is a step that may happen for a `SelfKinds`
save at any point before the main thread takes the work, and "late" one that may happen while it is in it.

## SavePath: findings

`SavePath_Calm` (saves on the main thread only, the code before 764) passes every invariant: a manual save could not
crash 0.27.0 on its own. `SavePath_Fix764` (every kind, the main thread running every queued save's work, a
`kPostSaveGame` that may never come) passes every invariant: PR 764 closes the case it was written for.
`NoDeletedKeptRef` (cde33b6's class: a kept ref written as deleted) and `FlagCleared` (bit 14 is on a live ref only
while its save is under way or until the next frame after it, including a failed save and one whose `kPostSaveGame`
never comes) hold in every model.

With every save's messages on the main thread, as the code expects, `SavePath_AllOnMain` (0.27.0, every kind, three saves
and a load) passes; the one way left to finding 1 there is a save whose `kPostSaveGame` does not come
(`SavePath_AllOnMainNoPost`, below), and `SavePath_AllOnMainNoPost764` (0.28.0, every kind) passes. Findings 2 to 4 need
a save's messages, or its work, on the save's own thread (`ThreadKinds`, `SelfKinds`): they are real only if the rig's
first step below shows that thread in a save.

When can the save's thread run our work? A save's message that comes off the main thread posts the work and wakes the
main thread with a window message. The main thread runs it from its window procedure (`WindowCalls::Posted`,
`main.cpp:939`), and it does so inside the engine's own pump during a loading screen too. The save's thread runs the work
itself only in two cases: no message is pumped for 2 s (logged as a WARN, "the main thread didn't come in"), or the window
hook failed, which turns multiplayer off for the run. So finding 2 needs a gap of over 2 s in the main thread's pumping,
with cells unloading in that same gap. A main thread that is blocked waiting on the save frees nothing, and then there is
no race. #756's two reports do not settle it. Report 1, from our crash handler, has the sweep on the main thread. Report
2's stack puts the sweep under F4SE's dispatch, under `Fallout4.exe+0BF96A0`, which its crash logger names
`BGSSaveLoadThread::ThreadProc` by address, not by thread. The plugin log it quotes goes from "a save ... begins" straight
to "0 of 1 friend(s)' stand-ins stay", with no "didn't come in" between. If that log is complete there, the work ran on
the thread that loaded the plugin, which means the procedure ran on the main thread, and that report is finding 1 too.
Nothing seen so far shows the 2 s path taken in a save.

### 1. 0.27.0: a queued save's flag outlasts its hold, and a ref freed with it is a dangling entry (GitHub #756; fixed by PR 764)

`SavePath_Quick`, `NoDanglingForm` (11 steps); `SavePath_QuickCrash` and `SavePath_QuickThenManual`, `NoCrash`;
`SavePath_FreedWrite`, `NoFreedWrite`. A quicksave: the main thread runs our work (the stand-in kept, bit 14 on), goes
back to the engine, and the save is written on the save thread. `kPostSaveGame` comes there too, so `AfterSave` is posted
to the main thread; meanwhile the main thread runs on, and the stand-in's cell lets go of it (its friend walked out of
the loaded area, or a cell purge) and frees it with bit 14: its entry stays in the map. The next save, of any kind,
picks the entry in its sweep (before 764 nothing checked what it pointed at) and calls `GetWorldSpace` through freed
memory: #756's crash. Before that, the next frame's `TakeLeftFlagsOff` writes the flag into the freed memory
(`TakeBack` compares the map's entry with the book's pointer: the dangling entry is "still the same reference"), a heap
write that can crash later anywhere.

Why only autosaves and quicksaves: the window opens only when the main thread runs between the flag going on and coming
off. A save on the main thread holds it for the whole save, and `AfterSave` runs at once. A queued save frees the main
thread for its write and posts its `AfterSave`, and a door's or fast travel's loading screen keeps `RunFrame` from
reaching `TakeLeftFlagsOff` for the whole transition, which is when cells unload. The save that crashes may be a manual
one (`QuickThenManual`): the kind that matters is the kind of the save before it.

With every save on the main thread (`SavePath_AllOnMainNoPost`, `NoCrash`, 19 steps) the same crash needs a door's or
fast travel's autosave that ends without `kPostSaveGame` (a failed or cancelled write, or a message F4SE does not send):
the hold ends at its limit, the flags are left to the next frame, and the transition's loading screen keeps that frame
from coming while the old cell unloads and frees the stand-in with the flag. The next save's sweep finds its entry.

PR 764 holds each kept ref (`Held()`) until its flag is off, so no ref is freed with the flag, and the sweep passes over
an entry with no game vtable: `SavePath_Fix764` passed. It did only while the model let a held ref's let-go wait for
its free; finding 6 shows the hold is not enough on its own, and `Fix764` now runs with fix `"replay"` too.

### 2. An autosave whose work falls to the save thread: the sweep calls into a ref the main thread frees meanwhile (new, not covered by 764; needs the save thread)

`SavePath_SweepRead`, `NoCrash`, 12 steps (the sweep's own race; `SavePath_Door`'s shortest trace is now `DespawnAll`'s read, below), with the code as it was on main before the fix and the friend's leaving first deleting the stand-in, so `DespawnAll` never resolves it:

1. The stand-in's cell lets go of it (the host goes through a door; the friend stays behind): it is in no cell, the
   unload still holding it.
2. The door's autosave begins on the save thread and hands our work to the main thread, which is in the transition's
   pump and does not come in 2 s.
3. The save thread runs the work itself: `SaveBegins`, `DespawnAll` (the stand-in is in no cell, so it is not kept and
   not held: it is taken out, or passed over when its handle no longer resolves),
   then `Sweep`: under the forms' lock it picks the stand-in (loose: no parent cell), and after the lock it looks it up
   again and `LiveForm` finds a live vtable.
4. The main thread's unload lets go of it: freed (no bit, so out of the map, but our pointer is already read).
5. The sweep reads it through: `GetObjectReference`, `IsDeleted`, `Anchored` -> `GetWorldSpace` through the freed vtable.

764's `LiveForm` check is the right test at the wrong time: between it and the call the main thread runs on. The sweep
picks exactly the refs most likely to be freed in that moment, ones in no cell. This finding needs the save's thread to
run our work; if it ever does, the crash is reachable on 0.28.0 too. #756's two reports disagree on the thread (above),
and neither log has a line saying which thread ran that save's work, so which of findings 1 and 2 #756 was is not known.

Suggested fix (`"pin"`, `SavePath_FixPin` passes): the sweep holds what it examines. Under the forms' read lock, for each
loose candidate, take a strong reference only if its count is above 0 (a compare-and-swap loop on `refCount`: a ref
whose count is 0 is being destroyed and is skipped), and read it through with that reference held; let go of the
references on the main thread (`MainThread::Post`, or at once when the sweep runs there). Simpler and nearly as good: when
the save's own thread runs the work, the sweep and `DespawnAll` should not run beside the main thread at all; but the
save cannot wait for a main thread that is inside the engine's pump, so the pin is the fix. A cheaper stopgap: skip
`Anchored` when the sweep runs off the main thread (the anchor is the one virtual call; the rest reads fields, which a
freed ref answers with junk, not a crash), at the cost of a stray's anchor being guessed.

The sweep is not the only reader. `DespawnAll` reads each stand-in through the raw pointer its handle gave
(`RemotePlayers`' `GetActor`, whose strong reference goes as it returns): `KeepThroughSave`'s `Anchored`, `DeleteActor`'s
furniture, frame and AI calls. The model reads it in two steps (`Resolve`, then `Keep`), and the main thread can free it
in between, the same way. With that, `SavePath_Door`'s shortest trace (no fixes) is `DespawnAll`'s read;
`SavePath_DespawnRead` (fix `pin` alone) still crashes there, and `SavePath_SweepRead` (fix `workpins` alone, below) still
crashes in the sweep, on a stand-in its friend's leaving deleted, which `DespawnAll` never resolves. Other steps of the
save's work look refs up by id the same way (NPC mirrors and their frames, the loot flush's containers and corpses,
storage views, gifts, workbenches); the model's one stand-in stands for them.

In the code since (fixes `"pin"` and `"workpins"`, `SavePath_FixPin` passes): the save's whole pre-save work is a
`SaveGuard::SaveWork`. On its thread, `SaveGuard::LookUp(id)` takes a strong reference under the forms' read lock, only
from a count above 0 (`ThroughSave::TryPin`: a count of 0 is a ref being destroyed, passed over off the main thread and
counted `pinsRefused=`), and `HoldForWork` keeps a handle's reference (`GetActor`); the sweep pins what it picks the same
way. Every reader of the save's work that looked refs up by id uses `LookUp`. Each ref is held once per work, and all of
them until the work ends: let go of at once on the main thread, handed to it from any other, in the list `TakeFlagsOff`'s
holds go to (`HandedOver`: the main thread's next frame, a save on the main thread, or the next load's work first;
counted `readHanded=`). Outside a save's work `LookUp` is the plain look-up, so frames are as before. In the model,
`Request` (the work's end) lets go of the pins or hands them over, and `FlagsOff` on the main thread lets go of handed
ones.

### 3. With 764's holds, a save on the save thread can destroy a ref off the main thread (new, hypothesis)

`SavePath_OffMain`, `FreedOnMain`, 16 steps (found with fix `pin`; without it, finding 2 comes first). A door's autosave
keeps the stand-in (held); its end is posted, and the loading screen keeps the next frame from taking the flags off. The
stand-in's cell lets go of it (held by us alone now). A second save in the same transition (fast travel's autosave
straight after, or a quicksave pressed in the loading screen) has its work run by the save thread, whose `SaveBegins`
lets go of the holds: the last reference, so `~TESObjectREFR` runs on the save thread, beside the main thread's own work
on the cell. `keptAlive=` counts these but not the thread. Needs two saves in one loading screen, so rare; the damage of a
destructor off the main thread is not known (actor destructors touch the process lists and the cell).

Suggested fix (`"mainrelease"`, `SavePath_FixMainRelease` passes): `TakeFlagsOff` off the main thread clears the flags
but hands the `NiPointer`s to the main thread (`MainThread::Post` of the moved list) instead of letting go of them.

In the code since (fixes `mainrelease` and `loadrelease`): `TakeFlagsOff` in a save's work run on the save's own thread
(`SaveBegins`, `AfterSave`) clears the flags there but lets go of none of the holds: it moves the held list into a list
SaveGuard keeps (`HandedOver`, a `ThroughSave::Handover`: under a lock, unit tested in `tests/ThroughSaveTests.cpp`).
Whichever comes first lets go of it: the main thread's next frame (`TakeLeftFlagsOff` in `RunFrame`), a save on the main
thread, or the next load's work (`BeforeLoad`, and `TakeLeftFlagsOff` as the load's first step), before the load and
on whichever thread runs that work, as before the hand-over existed. `TakeAll` empties the list under its lock, so none
is let go of twice. Nothing is posted (`MainThread::Post`): a hold inside posted work would wait for the main thread past
a load (`RunFrame` runs the queue only in a frame that does game work, not in a loading screen or under the save's hold)
and be let go of in the load's world, past `RevertAllChanges`, the id reset and `DespawnAll`; and one still queued at a
quit would be let go of by the queue's destructor as the plugin unloads. The list's storage is never freed, so holds
still waiting as the game quits stay held. The flags still come off where they did. Each hand-over is logged ("the flags
came off on the save's own thread") and counted (`holdsPosted=` in `net status`), and each let-go of them as well ("handed
over by its thread, are let go of now"). `SavePath_OffMain` still models the code before `mainrelease`, and
`SavePath_MainReleaseLoad` (`NoHoldIntoLoad`, a load after two door saves in one loading screen, before any frame) the
first version of it, which posted the holds; `SavePath_FixMainRelease` (1 load) passes.

### 4. A save that stops waiting for a main thread still in our work is written before it is done (hypothesis)

`SavePath_Late`, `NoOursWritten`, 4 steps. The main thread took the work but is still in it after 2 s, and the save's
thread waits 2 s more and then lets the engine write (`main.cpp:224-226`: "late ..., and is still at it"). The write
may then hold stand-ins not yet kept or taken out: a stand-in written into the save comes back from it broken
(`SaveGuard.h`). Needs our pre-save work to take over 4 s on the main thread. Never seen; the log line says when.

Suggested fix (`"waitwork"`, `SavePath_FixWait` passes with every fix): once the main thread has taken the work, the
save's thread waits for it to finish, without a limit (it is our own work, and the main thread is in it, not in the
engine). The hang watch's save phase already allows 60 s.

### 5. The session file and the save

`SessionMatchesSave`: after the host's process dies (the sweep's crash is one way) and starts again from the session
file, no game holds changes the session lost without being told so. The host's save and its session file are written at
different times (the server's thread writes the file when asked at `kPreSaveGame` or every 15 s; the co-save records the
count the game holds), so they never agree exactly, and the model does not ask them to. What it asks is that a mismatch
be found on the next hello: a count past the log is told (`Server.cpp:1336`). `SavePath_Session` passes. With changes
made after the restart before every game has said hello (`HelloLate`, `SavePath_SessionLate`), it fails: a game's count
within the new log, counting changes the file lost, is taken as it is. That is JoinSync's finding 1 seen from the save
side; nothing new, and its fix there covers it.

### 6. A kept ref the engine lets go of while it has the flag dangles once freed, held or not (GitHub #810)

`SavePath_Travel`, `NoDanglingForm`, 15 steps, with every fix 0.29.0 has: a fast travel's autosave keeps the stand-in
(held, bit 14); its end never comes (`NoPost`: #810's host logged "kept through a save still had the temporary flag,
with no end of the save told"); the old cell lets go of the stand-in during the loading screen (`Release`, held: an
orphan, its id 0 and its entry left); the next frame takes the flag off and lets go of the hold, and the ref is freed
with its entry still in the map. In #810 `Puppets::Tick` found the copy under its id (`GetFormByID(id) == actor`) and
called `IsDead` into freed memory (`F4Multiplayer.dll+02375AA` in 0.29.0, `+022CFFA` in 0.27.0); the entries left over
from earlier saves were what the exit save's sweep reported ("the forms' map holds ... freed memory") and what the load
after it crashed on (`ObsoleteSaveCallback`, `AsReference` through a freed vtable). Before this, `Release` of a held ref
left the map alone and its later free took the entry out, so every model with the hold passed.

Fix (`"replay"`, `SavePath_FixReplay` passes with two saves and a load; `SaveGuard::TakeOutLetGo`): as the flags come
off, each kept ref whose id is no longer the one it was kept under (`ThroughSave::LetGoWhileKept`) is put back under
that id and given the engine's two steps again, `RemoveFromDataStructures` and `SetFormID`: out of the map, its record
dropped, its id given back. Every model that passed, and `OffMain` and `MainReleaseLoad` (whose findings it would hide
otherwise), runs with it.

Finding 7 (GitHub #829): the load calls into the entry finding 6 leaves. `SavePath_TravelLoad`, `NoCrash`, 17 steps, with
every fix 0.29.0 has: finding 6's trace (a fast travel's autosave on the save's own thread, the old cell letting go of
the kept stand-in under the flag, the next frame taking the flag off late and freeing it, its entry left), then a load.
The load looks forms up by id on its own thread and calls into what the map gives; `Load` now crashes on any entry of
ours that is freed memory read as such (`junk`). #829's joiner log is that trace step by step: the autosave of a fast
travel on thread 7968, not the main thread ("the main thread took the stand-ins out for the save"); "2 reference(s) kept
through a save still had the temporary flag, with no end of the save told; taken off now" 8 s later; the next save's
sweep found the stand-in's entry freed ("kept through save 3 of this run ... at this very address"; vtable
`42083400C40C6500`, not canonical); 94 s later the joiner loaded a save and crashed on the load's thread at
`Fallout4.exe+109A8F4`, reading `0xFFFFFFFFFFFFFFFF`: `GameScript::HandlePolicy` (vtable slot 10,
`GetHandleScriptsMovedFrom`, +109A8B0, id 2249978) looked an inventory item's container up by id (`GetFormByNumericID`,
+311B80) and called `AsReference` (`call [rdx+0x198]`) through that vtable, for the Papyrus VM (`call [rax+0x50]` on
the VM's handle policy at +212A9F0, id 2315266). A call through a non-canonical address faults with
`0xFFFFFFFFFFFFFFFF` as the address read.

`SavePath_FixReplay` (0.29.2) passes with the load reading the map: the entry is never left. Fix `"prune"`
(`SaveGuard::TakeOutBroken`, `PruneBroken`) covers the load whatever left the entry: an entry under a created id whose
form has no game vtable (and none of any module's) is taken out of the map with the engine's own removal, by every save's
sweep and as the last step before a load. `SavePath_FixPrune` (no `"replay"`) passes `NoCrash`; `SavePath_PruneNoReplay`
(two saves) shows why it is not enough alone: a freed stand-in whose first word still reads as a game vtable passes
`LiveForm`, stays in the map and is read by the next save's sweep. The models with every fix run with both.

### The autosave-only interleaving most likely behind #756, and a rig repro

Every autosave-only path the model finds goes through a door's or fast travel's loading screen, the one time the main
thread unloads cells while a save's work is pending or its flags are still on. On 0.27.0 the likeliest is finding 1: an
earlier autosave's (or quicksave's) flag outlives its hold, the transition unloads the old cell and frees the friend's
stand-in with the flag, and the next save of any kind sweeps the dangling entry, with no timing needed. If the save's
thread ever runs our work, the likeliest on 0.28.0 is finding 2: the host walks through a door (or fast travels) while a
friend's stand-in is near the edge of the loaded area or in the old cell; the door's autosave finds the main thread in
the transition's pump; after 2 s the save thread runs the pre-save work itself, and while it sweeps, the main thread
unloads the old cell and frees the stand-in (or a copy of it) the sweep has just picked.

Rig repro (both games on main's build, the host's ini with `bSaveOnTravel=1`, the friend standing still):

1. First, which thread: the host quicksaves (F5) and saves from the pause menu, then goes through a door with the friend
   beside it. Grep the host's log for `Frame: the main thread took the stand-ins out for the save (<n> ms)` (a queued
   save, the main thread came) and `Frame: the main thread didn't come in <n> ms; the save's thread takes the stand-ins
   out` (finding 2's precondition). A manual save logs neither.
2. Then the race: the friend stands just inside the host's loaded area, in the cell the host leaves; the host goes
   through a door (an interior's, both ways) 30 times, and fast travels 10 times, with the autosave on. Each time look for
   the "didn't come in" line, then `RemotePlayers: <k> of <n> friend(s)' stand-ins stay` with k < n (the stand-in
   out of its cell), and `brokenForms=` and `keptAlive=` in `net status`.
3. YES for finding 2: a crash at `GetWorldSpace` from `Anchored` on the save thread, or (more often, the window is
   short) "didn't come in" with k < n and a `brokenForms` WARN naming the stand-in's id. NO: 30 doors with "didn't come
   in" every time and nothing. If "didn't come in" never shows, finding 2 cannot happen on that machine and #756 was
   finding 1 (0.27.0 only).

### Log events needed (SavePath)

| Action | Line needed | Logged today |
| --- | --- | --- |
| `Begin` | which thread the save's message came on (`OnMainThread()`), with the save's kind | no: the "a save named ... begins" line has the name's length only |
| `Take` / `Timeout` | the main thread took it (ms), or the save thread runs it | yes (`main.cpp:218`, `228`) |
| `Keep` | each stand-in kept or not, and why (not in a cell, deleted) | in part: "<k> of <n> friend(s)' stand-ins stay" (`RemotePlayers.cpp:2607`), no reason |
| `Pick` / `Use` | the sweep's thread, and each loose ref it read through | no |
| `SaveBegins` / `TakeFlagsOff` | the thread that let go of the holds, and `keptAlive` freed there | `keptAlive` yes (`TakeFlagsOff`); a hand-over to the main thread, and its let-go, yes (`holdsPosted`) |

### Replay-testable code (SavePath)

The book is game-free and unit tested (`ThroughSave::Book`, `MayKeep`, `Stays`, `GameVtable`: `tests/ThroughSaveTests.cpp`),
and so is `SaveLoadHold` (`tests/SaveLoadHoldTests.cpp`). What the model checks lives with the engine: which thread runs
the work, the engine's unloads and frees, the sweep's reads; a replay test cannot reach it without the game. The thread
hand-over (`RunBeforeSaveOrLoad`'s post, wait, take back) could move into `SaveLoadHold` and be replay-tested against
`Begin`/`Take`/`Timeout`/`Write` with a fake clock; that is where fix `waitwork` would go.

## EncounterRuns: what is modelled

Line numbers in the EncounterRuns sections are those of `main` at b1b00ba278.

Random encounters, and which game's run holds a spot (`src/game/Encounters.h` `Book`, `src/game/Spawns.cpp`,
`common/Server.cpp`; DESIGN.md, "Spawns"). Each game rolls encounters for its own player, so two players crossing one
trigger usually roll two encounters at the same markers. A run's actor is shared as a spawn once it has stood
`SHARE_SETTLE` (3 s); the server grants it and sends the others `kSpawned` and everyone `kActorOwners`, in the order it
took the reports. Every game numbers each spawn message as it arrives (`Book::Next`: a friend's `kSpawned`, our own
grant), and a run of ours gives way (`Book::RivalOf`) to a friend's live encounter spawn within `COLLIDE_RANGE`
(3000 units) whose number is below our run's first grant, or we have none yet, while our run may still stop
(`Book::MayStop`: inside `STOP_WINDOW`, 20 s, a fight's 10 s; not settled; none of its actors has hurt our player; our
player not in a conversation or a scene; the world's runs settled). A run that gives way is stopped, its actor removed
and its spawn released; the others' copies go. Copies of friends' spawns are placed, except where an actor of our own
of the same encounter stands at the spot (`OwnMadeNpcAt`, `SpawnBook::NPC_SAME_SPOT`, 128 units), or, for a named
character, while our own game runs that encounter at all (`BaseOk`). DESIGN.md says of the rule: "both games decide
alike, so exactly one stops". The decision is made between pairs of games; the model asks what that gives with three or
four, with a conversation, a fight, a link failure or a stall in the window.

Bounds: 2 to 4 games, each rolling at most one run at its spot (`RunAt`), one actor a run (its spawn id names the
game), spots one, two near each other, or three in a chain (S1 near S2, S2 near S3, S1 not near S3: two triggers of one
kind 3000 to 6000 units apart), at most one link failure and one conversation. Positions are "near or not" per pair of
spots (`Near`), and a borderline pair (`Borderline`) may be judged either way by the later game at each look: where its
actor first stood, where the friend's was reported and where it walks to are not the same in every game. The window is a
flag that closes once the run has heard what was granted before it, and no game still has a run to stop for a rival it
is sure of (`Calm`: 20 s against `SHARE_SETTLE`'s 3 s, a link's latency and the scan's quarter second), or at any time
with `Stall`. With the fix `rejoin` (finding 3) a game's window is paused through the hold
after its rejoin (`REJOIN_HOLD`, 5 s, which ends once nothing that was in flight is, and only in contact: `HoldEnd`), and
with `contact` also while it is out of contact (`sIn` false: the code's `Book::Contact`, the last packet heard plus 2 s;
the silence before a dead link is noticed is `ServerDrop`'s one step); the code settles
instead when it was out longer than `AWAY_LIMIT` (2 minutes), which the model, with no time, leaves out.

With `Together` off the players cross the trigger at any time apart: a roll may come after the friend's run has stood
for good. A save loaded (`SaveLoad`, at most `MaxSaves`) takes our run back to where the save had it (none, or its actor
standing and not yet shared; a run that was stopped may stand again) and releases our spawns, and the first frame after
it settles what runs (`SettleLoad`). The server may refuse a report (`SrvRefuse`, at most `MaxRefusals`: its limits of
32 spawns a player, 16 calm, 128 a session); the run's actor is then offered again.

The fixes this branch adds to the code, each behind a flag in `Fixes`:

- `talk` (finding 2): a window doesn't count our player's time in a conversation or a scene (`Book::Talking`, up to
  `TALK_LIMIT`, 2 minutes a run), so a stop held by the talk is carried out as it ends.
- `same` (findings 4, 9 and 10): a run gives way to a friend's earlier run of the same encounter quest at its spot
  (`SAME_SPOT`, 1000 units: the same trigger, where each game would withhold the other's copies), whatever its window,
  settled or hurt. Only the holds (unsettled, the hold after a rejoin) put it off.
- `unique` (finding 7): for a named character, the same encounter anywhere in the place counts as at our spot.
- `chain` (finding 1): a friend's run that is itself later than another friend's run near it (`Book::Kept`, the runs
  taken in the server's order) is no rival until it has stood `CHAIN_WAIT` (5 s) more: it is to give way, ours to stay.
- `settle` (finding 10): a friend's spawn is a rival only `RIVAL_SETTLE` (1 s) after it came, so a release already on
  its way (their save loaded, or they stopped that run) lands first.
- `marks` (finding 11): "at the same trigger" is told by our run's own references, its trigger and the markers its
  aliases hold near it (`Book::OursMarked`, `Encounters::MarksOf`), against every spawn of the friend's run of it, the
  dead among them; not by where the actors of either run stand. With `Spread` (the two runs' actors farther than
  `SAME_SPOT` apart where the book compared them) the rule without it never saw the friend's run at our trigger.

### Variables

| Variable | Meaning | Code |
| --- | --- | --- |
| `own[g]` | our run: `none`, `seen` (its actor stands, not offered), `offered`, `granted`, `stopped` | `Book::ours`, `ours.Offer`, `StopEncounter` |
| `win[g]` | inside the window | `Run::firstSeen`, `WindowOf` (`Encounters.h:564-567`) |
| `settled[g]`, `hurt[g]` | never stopped: met under way, or an actor of it hurt our player | `Run::settled`, `Run::hurt` |
| `unsettled[g]` | the runs are to be settled at the first frame in a session | `settleRuns` (`Spawns.cpp:149`) |
| `held[g]` | fix `rejoin`: back from a link failure, no run of ours gives way yet | `Book::Held`, `REJOIN_HOLD` |
| `talk[g]` | our player is in a conversation or a scene | `PlayerInTalk` (`Spawns.cpp:1058-1062`) |
| `book[g][h]` | our record of h's encounter spawn: `none`, `live`, `over` | `SpawnBook::Theirs`, `Encounters::TheirsOf` |
| `num[g][h]`, `ctr[g]` | its number in our order; `num[g][g]` our run's first grant | `theirSeq`, `Run::grant`, `Book::seq` |
| `copy[g][h]` | our copy of h's actor stands | `SpawnBook::Theirs` `local` |
| `spawns` | the spawns the server holds | `spawns`, `actorOwners` (`Server.cpp:616`) |
| `sIn`, `cState`, `c2s`, `s2c`, `nDrops` | each game's link, as in Workshop | - |
| `nSaves`, `nRefusals` | saves loaded and reports refused so far | - |

Constants: `Games`, `Rollers` (who crosses a trigger), `Droppers` (whose link may fail), `RunAt`, `Near`, `Borderline`,
`SameQuest` (pairs of games that rolled the same encounter quest), the switches `Unique` (the encounter's actor is a named
character), `Spread` (two runs of the same encounter at one trigger have actors farther than `SAME_SPOT` apart where the book compares them: finding 11), `Fight` (an actor can hurt its player before the run hears of an earlier one), `Stall` and `Together` (the
players cross the trigger together: no roll once a run's window has closed), `MaxDrops`, `MaxTalks`, and `Fixes`, a
subset of {`rejoin`, `contact`, `frames`, `talk`, `same`, `unique`, `chain`, `settle`, `marks`} (all in the code), `MaxLoads`
(loading screens or stalls in all), `MaxSaves` and `MaxRefusals`. The layouts are operators in the spec (`OneSpot`, `TwoSpots`,
`ChainSpots`), set with `<-` in each `.cfg`.

### Actions

| Action | Code |
| --- | --- |
| `Roll` | the trigger's story event starts the quest; the scan sees its actor: `Book::OursSeen` (`Encounters.h:336-350`, from `Spawns.cpp:2029`) |
| `Stop` | `MayStop` and `RivalOf` (`Encounters.h:431-482`, `Spawns.cpp:2035-2040`), `StopEncounter` 1067-1075, `StopPending` 1145-1208, `RemoveActor` 1084-1103 (a shared actor is released as it goes) |
| `Offer` | the scan judged first (above), `ShareSettle::Ready` (`Spawns.cpp:2161-2165`), `ours.Offer` 2167, `kReportSpawn` |
| `WindowClose` | `STOP_WINDOW` / `FIGHT_STOP_WINDOW` (`Encounters.h:71-74`) passing |
| `Hurt` | WorldSync's hit watch -> `TakeHits` -> `Book::OursHurt` (`Spawns.cpp:1815`, `Encounters.h:364-373`) |
| `TalkStart`, `TalkEnd` | `Holds::talking` (`Spawns.cpp:2036`) |
| `Place` | `Frame`'s copy walk (`Spawns.cpp:2690-2770`): `OwnMadeNpcAt` (1616-1645, asked at 2734) and `BaseOk` (2720) withhold; one placed stays |
| `RecvSpawned` | `Session.cpp:873` -> `Spawns::Add` (`Spawns.cpp:2329-2391`), numbered at 2377 |
| `RecvOwner` | `Session.cpp:831` -> `OnOwners` (`Spawns.cpp:2393-2440`): our grant numbered and taken (2422-2425), a friend's spawn nobody runs gone (2437) |
| `RecvWelcome` | the welcome's spawns (`Server.cpp:2142-2147`, an `unordered_map`'s order), numbered as they come; then `Frame` (2640-2641) -> `SettleRunning` (1213-1245) -> `Book::Settle` (`Encounters.h:321-326`); with `rejoin` nothing is settled and the hold begins |
| `HoldEnd` | `rejoin`: `REJOIN_HOLD` over and a packet heard past it (`Book::Held`, `Spawns::Heard`) |
| `SrvReport` | `handleSpawn` (`Server.cpp:4344-4413`): kept, `kSpawned` to the others, `kActorOwners` to all (4410-4412) |
| `SrvRelease` | `handleRelease` (`Server.cpp:4132-4157`) |
| `SrvHello` | the welcome (`Server.cpp:2142-2147`); read once the old connection is gone |
| `ServerDrop` | leave -> `releaseAll` (`Server.cpp:1556-1585`): the spawn erased, nobody runs it |
| `SrvRefuse`, `RecvRefused` | `handleSpawn`'s limits (`Server.cpp`): the report refused, our run's actor offered again |
| `SaveLoad` | `Spawns::OnGameLoaded` -> `Reset`: our spawns released, copies and records gone, `settleRuns`; answers to our reports still on their way are dropped |
| `SettleLoad` | the first frame after the load: `SettleRunning` -> `Book::Settle` |
| `ClientDrop`, `Rejoin` | `Session.cpp:1262` -> `Spawns::Reset` (`Spawns.cpp:2973-3023`): copies and records gone, `Book::Clear`, `ours.Clear`, `settleRuns = true`; with `rejoin`, `Book::LeftSession` instead of `Clear`: the runs kept, settled and hurt as they were, their grants dropped |

Invariants, at rest (`Quiescent`: every game in, nothing in flight, every run shared and decided for good, nobody
talking, every copy that is to be placed placed):

- `OneRunPerSpotAtRest`: no two live runs within `COLLIDE_RANGE` of each other.
- `SameRunsEverywhereAtRest`: every game shows every live run, its own or a copy.
- `NoDoubleAtSpotAtRest`: no game shows an actor of its own beside a copy of a friend's of the same encounter at one spot.
- `NoEmptySpotAtRest`: a spot where a run started has a live run there or near it.
- `OrderAgreeAtRest`: two games that numbered the same two spawns agree which came first.

### Left out

Several actors a run (the run's grant is its first actor's; a first actor that dies early leaves the later ones
numbered after a friend's run: a variant of finding 3's kind; the fixes judge a run by its first grant and the
`same` rule by any of its actors' spots, so a run of several actors decides as one of one, and a refused actor is
`SrvRefuse`), runs that end on their own (`OursOver`, the actors shared
on plain), deaths, encounter kinds (`MayCollide`: the model's runs are all of one kind), `STOPPED_FOR` and a fresh roll
of a stopped quest, `StopDue`'s wait for the quest's start, `PLACE_RANGE`/`KEEP_RANGE` (every game is near every spot),
time (`TALK_LIMIT`: a talk longer than 2 minutes lets the window run on; `CHAIN_WAIT`: a friend's run that is to give
way does so within 5 s), a save that reorders a chain (a run that gave way coming back to stand, granted after the run
that gave way to it), runs shared by run (`EncounterRuns.cpp`,
`EncounterRunBook.h`: checkpoints, treasure hunts), leaving for good, and the server's restart.

The `marks` fix is modelled as exact: with it, "at the same trigger" is `RunAt` equality. The code measures it
(`SAME_SPOT` from our run's trigger and markers), so the model leaves out a run whose aliases hold no trigger (judged by
its actors, as without the fix, so `Spread` still applies to it), two triggers of the same quest whose markers lie within
`SAME_SPOT` of each other (counted as one), and a friend's earlier run of the quest that ended at our trigger with its
dead still on the book while its new run stands elsewhere (its dead count only within `COLLIDE_RANGE` of a live one).

## EncounterRuns: findings

`EncounterRuns_Calm.cfg` (three games, one trigger, different encounters), `EncounterRuns_CalmSame.cfg` (the same
encounter) and `EncounterRuns_Calm4.cfg` (four games, simulated) pass: at one trigger, with nothing in the way, exactly
one run stays and every game shows it. Each finding below is a hypothesis until reproduced in games. Findings 2 to 6
need two games, which the rig has; finding 1 needs three games that roll encounters, which it hasn't (F4MPBot can't
spawn NPCs). Several of them say how two players can each see their own run's NPCs where they stand, as the Nexus
report of 2026-12-03 (four players on 0.28.0) describes: findings 2, 3 and 4 with the same encounter, and 7.

Fixed in the code: findings 1, 2, 3, 4, 5, 7, 8 and 10, and finding 9 with the same encounter. With every fix in,
`EncounterRuns_Fixed3.cfg` and `EncounterRuns_Fixed4.cfg` (three and four games at one trigger, the same encounter,
crossing at different times, with a fight, a conversation, a link failure, a loading screen, a save loaded and a refused
report; simulated) end with one run at the spot and every game showing it, and `EncounterRuns_FixChain4.cfg` and
`EncounterRuns_FixChainApart4.cfg` do for four games at three triggers in a chain. What is left: two different
encounters side by side after a link failure or a save (findings 9 and 10 with different encounters), each shown in
every game (`EncounterRuns_FixRejoinApart.cfg`, `EncounterRuns_SaveApart.cfg`, `EncounterRuns_Fixed3Apart.cfg` pass;
`EncounterRuns_RejoinApartFixes.cfg` keeps the one-run-a-spot violation on purpose), and finding 6, the cost of a range.

### 1. Three triggers in a chain: the middle run's spawn stops the third, then goes itself (3 games)

`EncounterRuns_Chain.cfg`, `NoEmptySpotAtRest`. Players 1, 2 and 3 cross triggers S1, S2 and S3 at about the same
time (S1 near S2, S2 near S3, S1 not near S3). Player 1's actor is granted first; player 2's game offers its actor
before it has heard of player 1's (both stood out their 3 s together), and is granted second. Player 2's game hears
player 1's spawn, finds it earlier and near, and stops its run; its spawn is released. Player 3's game, judging its
own run at its next scan, still has player 2's spawn live (the release is behind the grant in the server's order, so it
always arrives later), finds it earlier and near, and stops too. At rest only player 1's run stands, at S1, and nothing
stands at S3, which is not near S1: player 3 crossed a trigger and their encounter vanished. With a fourth player, or
with player 3 judging after the release came, the outcome changes: each game decides with what it has heard at that
moment.

Suggested fix: give way only to a run that stands for good, or check again before the stop is carried out (at
`StopPending`) that the rival is still live; and a run stopped for a rival that then went is started again, or never
stopped before the rival's run has been granted and stood out its own window (`Book::Stands`).

Fixed in the code (fix `chain`, `Book::Kept` and `CHAIN_WAIT` in `Book::RivalOf`): each game works out from its own
book which friends' runs are kept, taking them in the server's order (every game numbers the spawn messages alike, and
the welcome now lists the spawns in the order they were granted: finding 8), each kept unless an earlier kept run of
another player collides with it. A friend's run that is not kept is to give way in its own game, so ours waits
`CHAIN_WAIT` (5 s) on it before it counts: by then it has gone (its release came) and ours stays. `EncounterRuns_FixChain.cfg`
passes and `EncounterRuns_NoChain.cfg` (every fix but `chain`) violates `NoEmptySpotAtRest`; with four games
(`EncounterRuns_FixChain4.cfg`, the same encounter, and `EncounterRuns_FixChainApart4.cfg`, different ones, both with a
conversation, simulated) every game ends with the same runs. Unit tests: `Book::Kept`'s cases and the wait.

Rig: needs three games that roll encounters; the rig's two games plus F4MPBot can't. Model only for now; a log check of
a three-player session would look for `is stopped: player N's encounter ... already runs` naming a spawn that the same
game's log then shows released (`shares ... ` then gone) within a second.

### 2. A conversation through the window keeps both runs (2 games)

`EncounterRuns_Talk.cfg` (`OneRunPerSpotAtRest`), `EncounterRuns_TalkSame.cfg` (`SameRunsEverywhereAtRest`),
`EncounterRuns_TalkDouble.cfg` (`NoDoubleAtSpotAtRest`). Two players cross one trigger; the later run's player is in a
conversation or a scene while its window passes. The stop is held (`Holds::talking`) and, past the window, never comes:
both runs stay. With different encounters both games show both (two encounters at one spot). With the same encounter
each game withholds the other's copy (`OwnMadeNpcAt`: an actor of its own of that encounter stands there), so each
player sees only their own run's NPCs, and what one kills or loots the other never sees: this is the Nexus report's
picture. And a copy placed before our own roll (we heard of the friend's run first, then our trigger rolled the same
encounter while we talked) stays beside our own actor: one game shows the encounter twice, the other once.
DESIGN.md says the first half on purpose ("past the window ours stays (its player is in it), OwnMadeNpcAt keeps
covering the same-encounter case"); the model shows what that costs the players. A scene counts: encounters whose
actors walk up and speak (a trader, the accusation of RESceneLC01) put the player in one within seconds of the roll.

Suggested fix: past the window, a held run of the same encounter at the same spot as a friend's earlier run adopts the
friend's (follows it, as EncounterRuns does for runs shared by run) instead of standing alone; or a held stop is carried
out once the conversation ends if it ends within a longer limit, and a copy placed before our own roll is withdrawn when
ours stays.

Fixed in the code (fix `talk`, `Book::Talking`, called each frame of a session from `Spawns::Frame`): our player's time in
a conversation or a scene is taken out of every window still open, as `Ran` does for a gap between frames, up to
`TALK_LIMIT` (2 minutes) a run. The stop held by the talk is carried out as the talk ends, with the window the run had as
it began. `EncounterRuns_FixTalk.cfg` and `EncounterRuns_FixTalkSame.cfg` pass; `EncounterRuns_NoTalk.cfg` (every fix
but `talk`) violates `OneRunPerSpotAtRest`. A talk longer than 2 minutes still lets the window run on (left out). With
the same encounter the `same` rule (finding 4) also stops our run once the talk ends, whatever its window.

Rig repro (two games): host and VM walk into one scene trigger together (a road trigger where traders or RESceneLC01
roll); the host crosses first. On the VM, open a dialogue at once (with the encounter's actor when it greets, or any NPC)
and hold it for 25 s. YES: the VM's log has no `is stopped` line for its run, `encounters:` in `net status` on both shows
two runs near each other, both games show both encounters; with the same encounter, `ours stands for it, no copy is
placed` on both, and the two players see different NPCs at the spot. NO: the VM's run stops when the dialogue ends.

### 3. A run rolled just before a link failure is settled on the rejoin and never gives way (2 games)

`EncounterRuns_Rejoin.cfg` (`OneRunPerSpotAtRest`), `EncounterRuns_RejoinSame.cfg` (`SameRunsEverywhereAtRest`). A link
failure clears the book and sets `settleRuns` (`Spawns::Reset`); the first frame after the welcome settles every
encounter quest running then (`SettleRunning`), meant for runs met under way after a load. A run rolled seconds before
the failure, or while out, is settled too: it never gives way. And the friend's run lost its rival when the server let
the failed game's spawn go (`releaseAll`: nobody runs it, the copies go), so it doesn't give way either; the rejoined
game's spawn comes back with a later number. Both runs stay; with the same encounter each player sees only their own.

Suggested fix: settle only runs whose quest was running before the session's first world (a load or the session's
start), and keep `Book::ours` (the runs and their first-seen times) through a link failure; the rejoined game judges its
fresh runs against the welcome's spawns, with its run's grant taken as after them.

Reproduced on the rig on 2026-12-04 (the same-encounter variant), and fixed in the code (fixes `rejoin` and `contact`,
`EncounterRuns_FixRejoin.cfg` and `EncounterRuns_FixRejoinSame.cfg` pass). A link failure keeps the book's runs
(`Book::LeftSession`): settled, hurt and first seen as they were, their grants dropped (the actors are offered afresh and
granted after the welcome's spawns), and the stops booked and not carried out undone. As the world comes up again
(`Book::Settle`), nothing is settled: a run the book doesn't know is fresh. A run's window counts only the time in
contact (fix `contact`, `Book::Contact`): up to 2 s (`CONTACT_GRACE`) past the last packet heard (`Session` hears one
every second at least, the heartbeat's answer). A failure is noticed only after 20 s of silence (`STEAM_TIMEOUT`),
as long as the longest window, so a window that ran on through it would make a run rolled just before stand on the rejoin,
and both runs would stay: `EncounterRuns_RejoinNoContact.cfg` (`rejoin` without `contact`) violates
`OneRunPerSpotAtRest`. What a run had of its window as contact was lost is what it has left once the hold is over; one
first seen after that, in the silence, has all of it, as a fresh run; one whose window ran out in contact stood (and
may have been shared as standing) and stands still. `Book::Stands` counts the same way, so no run is shared as standing
on time spent in a silence. Two things the model found on the way are part of the fix. Judged afresh, the rejoined game could
give way to a friend's spawn whose run had itself given way to ours before the failure, its release still on its way:
both stopped, nothing at the spot (`NoEmptySpotAtRest`); so no run gives way for `REJOIN_HOLD` (5 s) after the rejoin,
and the hold ends only once a packet has been heard past it (`EncounterRuns_FixRejoin2.cfg`, two failures: our link
failing again inside the hold, the timer alone would end it on what the welcome gave, a release among what never
came). A held run is still one that may give way: a friend's shared run of the same encounter waits meanwhile
(`RunBook::Judge`), not dropped as one our game runs as its own. And the hits on our player by our encounter actors are
taken as they come, in a session or out (`Spawns::IdleFrame`), so a run that hurt our player while out stands; the
handles of our encounter actors are kept through the failure (`Spawns::Reset`). Back after more than `AWAY_LIMIT` (2
minutes), or on another server (or after leaving: `Session::SwitchServer`, `Spawns::OnServerChanged`), what runs is
settled, as at a session's start. `Calm` now also waits for a game that is sure of a rival to stop (the scan looks four
times a second): a link failure is noticed only after 20 s of silence, so the server can't let a failed game go within
one scan of a friend's game becoming sure of a rival, as the model could without it. The fixed model passes with
`Together` (the two cross the trigger within a window of each other, the finding's scenario); without it, finding 9.

Rig repro (two games): host and VM cross one trigger together; within 3 s `net drop` on the VM, then rejoin. YES: after
the rejoin the VM's log has `already running as the session's world came up, settled` naming its encounter, and both
runs stand (both games show both, or each its own with the same encounter). NO: one run stops.

### 4. Two fights at one trigger, each hurting its player first, both stay (2 games)

`EncounterRuns_Fight.cfg`, `SameRunsEverywhereAtRest`. Two players roll the same fight at one trigger; a raider of each
run hits its own player before that game has heard of the other run (a fighting actor is offered at once, so the race
is the link's latency against the first shot). A run whose actor hurt its player is never stopped (`OursHurt`), so both
stay, and with the same encounter at the same markers each game withholds the other's copies: each player fights their
own raiders, and the other player's shots and kills land on raiders the shooter sees but the other doesn't. DESIGN.md
accepts two fights side by side for different encounters; the same encounter at one spot is the case the withholding was
meant to avoid.

Suggested fix: for the same encounter at the same spot, give `OursHurt` no veto over a friend's earlier run when the
copy would be withheld; or, when both stay, place the copies anyway (two raider groups is better than two private
fights).

Fixed in the code (fix `same`, `Book::RivalOf`): a friend's earlier run of the same encounter quest whose spot is within
`SAME_SPOT` (1000 units) of where one of our run's actors first stood is a rival whatever our run's window, settled or
hurt. The two games number the two spawns alike, so only the later run gives way: its raiders go and the earlier run's
copies are placed. `EncounterRuns_FixFight.cfg` passes and `EncounterRuns_NoSame.cfg` (every fix but `same`) violates
`OneRunPerSpotAtRest`. The cost: a player fighting their own raiders sees them replaced by the friend's group at the same
markers (logged: the stop line says `the same encounter at our spot`). Different encounters side by side stay as
DESIGN.md accepts.

Rig repro (two games): host and VM cross a chokepoint or assault trigger together (`dcfast.sh both` for the presses that
move them over it), both runs the same encounter (repeat until the logs show the same quest on both). YES: no `is stopped`
line on either, `ours stands for it` on both, and a kill in one game is not seen in the other.

### 5. A game stalled past the window keeps both runs (2 games)

`EncounterRuns_Stall.cfg`, `OneRunPerSpotAtRest`. The later run's game stalls (a loading screen, a hitch, a suspended
process) after its roll and before it hears of the earlier run, for longer than the window: the window passes in real
time, and when the game reads the earlier spawn its run may no longer stop. Both stay.

`EncounterRuns_Load.cfg` (`OneRunPerSpotAtRest`; fixes `rejoin` and `contact` in, `Together`, the same encounter) is
the same with the loading screen as the code has it (`loading[g]`, `LoadStart`, `LoadEnd`): while one is up the game
runs none of our frame work (`RunFrame` returns at once, `main.cpp`), the session's poll included, so it reads nothing
and scans nothing, and time passes. Fix `contact` doesn't cover it: the poll that reads the friend's spawn as the frames
come back hears a packet first (`Session.cpp`, `Spawns::Heard`), so the window has counted the whole screen by the time
the scan judges. The trace: both players cross the trigger, player 1's game goes into a loading screen (a door beside
the trigger, fast travel, a slow load under Proton) before its actor is shared, the window passes, player 2's run is
granted first; player 1's game reads it as the screen goes, and its run, past its window, stays: with the same
encounter each player sees only their own NPCs.

Fixed in the code (fix `frames`, `Encounters::Book::Ran`): a gap of more than `FRAME_GAP` (1 s) between two of our
world's frames in a session is taken out of every window still open, before the frame's scan judges (`Spawns::Share`)
and in `Spawns::Frame`; a window that had run out before the gap stays out, and the time out of a session stays
`Settle`'s (no frames are counted there). `EncounterRuns_FixLoad.cfg` passes, and with every fix in, three games
(`EncounterRuns_FixLoad3.cfg`, one link failure and one loading screen) and four (`EncounterRuns_FixLoad4.cfg`,
simulated) end with one run at the spot and every game showing it.

Rig repro (two games): host and VM cross one trigger together; suspend the VM's game for 25 s within 2 s of the roll,
resume. YES: both runs stand, no `is stopped` line on the VM.

### 6. A borderline distance is judged by the later game alone (2 games)

`EncounterRuns_Border.cfg`, `OneRunPerSpotAtRest`. Two runs at triggers about `COLLIDE_RANGE` apart: the later game
measures from where its own actor first stood to where the friend's was reported and to where it stands now, and finds
it just out of range. Both stay. The rule's own guarantee ("only the later run ever gives way, whatever each game sees")
holds; this is the cost of the range, not a race, and both games show both runs. Listed for completeness.

### 7. A named character's encounter rolled twice, a few thousand units apart: each player sees only their own (2 games; a third sees two)

`EncounterRuns_Unique.cfg`, `SameRunsEverywhereAtRest`. Players 1 and 3 roll the same encounter whose actor is a named
character (a trader, an impersonator) at two triggers more than `COLLIDE_RANGE` apart: neither gives way. A copy of a
friend's named character is not placed while our own game runs that encounter (`BaseOk` at `Spawns.cpp:2720`), anywhere,
so player 1 never sees player 3's, and player 3 never sees player 1's, though each is within `PLACE_RANGE` (6000) of
the other's. Player 2, between them, sees both: the same named character twice.

Suggested fix: withhold a named character's copy only within `COLLIDE_RANGE` of our own run's spot (where they would
stand together), and place it beyond.

Fixed in the code (fix `unique`): a friend's earlier run of the same encounter quest whose actor is a named character
(`Theirs::unique`, from `TESNPC::IsUnique`) is a rival anywhere in the same place, whatever our window, as the `same`
rule. The later run gives way, `BaseOk` no longer has a run of ours to withhold the copy for, and every game shows the
one named character. `EncounterRuns_FixUnique.cfg` passes and `EncounterRuns_NoUnique.cfg` (every fix but `unique`)
violates `SameRunsEverywhereAtRest`. The suggested fix above was not taken: placing the copy beyond our run's spot would
still show the named character twice.

Rig repro (two games): host and VM cross two triggers of one kind 3000 to 6000 units apart that rolled the same
named-character encounter (seen in the logs). YES: each game logs no copy placed for the other's actor and each player
sees only their own; the third-player half needs three games.

### 8. A rejoined game numbers the welcome's spawns in the map's order (3 games; harmless today)

`EncounterRuns_Order.cfg`, `OrderAgreeAtRest`. The welcome lists the spawns the server holds from an `unordered_map`
(`Server.cpp:2142-2147`), not in the order the server granted them, and the joiner numbers them in that order. Two
games then disagree on which of two friends' spawns came first. No decision turns on it today: the joiner's own grant
always comes after the welcome, so every spawn in it is earlier than its runs whatever their order, and its runs met
under way are settled. It would matter if the order were ever used between two friends' spawns (finding 1's suggested
fix should not use it). `EncounterRuns_RejoinWatch.cfg` checks the other invariants with only a watching third game's
link failing: they hold.

Fixed in the server, with no change to the messages: it keeps the order it granted each spawn in (`spawnOrder`), and the
welcome lists the spawns in that order. Finding 1's fix uses the order between two friends' spawns, so a joiner now
needs it. The model's welcome still sends any order (an older server); the order a joiner gets is tested in
`tests/EncounterTests.cpp` (12 spawns through the server fixture).

### 9. A run that stood before a link failure, and a friend's rolled at its spot while its game is out (2 games)

`EncounterRuns_RejoinApart.cfg` (`OneRunPerSpotAtRest`, fixes `rejoin` and `contact` in), and its same-encounter form
`EncounterRuns_RejoinApartSame.cfg` (`SameRunsEverywhereAtRest`: `FixRejoinSame` without `Together`; each player sees
only their own). Player 1's run has stood for good (its window
over) when their link fails; the server lets its spawn go (`releaseAll`), and its copy goes in player 2's game. Player
2 then crosses the same trigger and rolls: nothing of a friend's stands there, so their run is shared and granted.
Player 1 comes back, and its run's actor is offered afresh and granted after player 2's. Player 1's run may no longer
stop (its player is in it); player 2's finds player 1's spawn later than its own grant, so it doesn't either. Both stay.
Without the link failure player 2's run would have given way to player 1's spawn. The server's order is what is lost:
the order in which it granted player 1's spawn goes with the spawn.

`EncounterRuns_RejoinBothOut.cfg` (`OneRunPerSpotAtRest`, fixes in, `Together` on, two failures) is the same
loss with both links failing at once: player 1's run stood just before, player 2 rolled within its window but never
heard its spawn; both games are let go, player 2 is back first and granted first, and player 1's stood run doesn't give
way either. `EncounterRuns_FixRejoin2.cfg` (one player's link failing twice) passes.

Suggested fix: the server keeps a failed game's encounter spawns' places in its order for a while (`AWAY_LIMIT`), and
gives its rejoined game's spawns of the same run their old places; or a spawn says that its run stands for good
(a flag of `SpawnKind::kEncounter`), and a fresh run gives way to such a spawn within range whatever its number. Both
change the protocol.

Fixed in the code for the same encounter (fix `same`): player 2's run is the earlier one now, and player 1's run, of the
same quest at the same spot, gives way to it though it stood for good; every game shows player 2's.
`EncounterRuns_FixRejoinApartSame.cfg` passes. With different encounters both runs still stay, and every game shows both
(`EncounterRuns_FixRejoinApart.cfg` passes its other invariants; `EncounterRuns_RejoinApartFixes.cfg` still violates
`OneRunPerSpotAtRest`): two encounters at one spot, which DESIGN.md accepts for runs that each stood. Ending that needs
one of the protocol changes above, for 1.0.

Rig repro (two games): host and VM cross one trigger, the VM 30 s before the host, so the VM's run stands; `net drop` on
the VM just before the host crosses (the host's roll comes while the VM is out), then rejoin. YES: after the rejoin both
runs stand, no `is stopped` line in either log. NO: the host's run stops.

### 10. A save loaded with a run under way brings it back settled beside a friend's (2 games)

`EncounterRuns_Save.cfg` (`SameRunsEverywhereAtRest`; every fix but `same`). Two players cross one trigger and roll the
same encounter; player 1's run is granted first. Before player 2's game has stopped its run for it, player 2 loads a
save taken with their run's actor already standing (a quick load, or a save from just after the roll): their spawn is
released, and the first frame after the load settles what runs (`SettleRunning`), their run included. A settled run
never gives way, player 1's is the earlier and doesn't either: both stay, and with the same encounter each game
withholds the other's copy (`OwnMadeNpcAt`), so each player sees only their own NPCs. A second form: a friend's spawn
whose release is already on its way (their save loaded) stops our run, and their run, back from the save, gives way in
turn: nothing at the spot (`EncounterRuns_NoSettle.cfg`, every fix but `settle`, `NoEmptySpotAtRest`).

Fixed in the code: the `same` rule makes a settled run of the same encounter at the spot give way to the earlier one,
and `RIVAL_SETTLE` (1 s, fix `settle`) lets the release land before a friend's spawn counts. `EncounterRuns_FixSave.cfg`
passes. With different encounters both runs stay, each shown in every game (`EncounterRuns_SaveApart.cfg` passes its
other invariants), as finding 9's.

Rig repro (two games): host and VM cross one trigger together and roll the same encounter (repeat until the logs say
so); the VM's run stops. Save on the host as the encounter's actor stands, wait 30 s, load it. YES: after the load the
host's log has `already running as the session's world came up, settled` naming the encounter and no `is stopped` line;
each game shows only its own NPCs. With the fix: one of the two runs stops within a second or two of the load, and both
games show the same NPCs.

### 11. The same encounter at one trigger, its actors standing apart: neither run gives way (2 games)

`EncounterRuns_SaveSpread.cfg` (`OneRunPerSpotAtRest`; every fix but `marks`, `Spread`). The model's spot was the
trigger (`RunAt`), and its `same` rule compared triggers; the code's compared where single actors stood, our run's where
the scan first met each, the friend's where each was shared, against `SAME_SPOT` (1000 units). Found on the rig
(2026-12-05, `tools/rig/repro/encounter-same-spot.sh save`, PR 835's first fix): REAssaultSC02 at the Corvega trigger
00187334, whose CenterMarker is 1114 units from the trigger and whose ghouls and super mutants are made at markers on
opposite sides. The VM quick loaded a save with its run under way beside the host's earlier run: settled, it could give
way only by the `same` rule, its actors were met where they had walked to before the save, the host's live actors had
been shared 1300 to 1600 units from them, and the nearest had died (a dead spawn counted for nothing). Both runs stood,
and with no actor of ours within 128 units of theirs no copy was withheld: each game showed both. The trace: g1's run
is granted, g2 rolls the same encounter at the trigger, g2 loads a save with its run under way, settles it, and both
are shared and stand. Any run past its window that relies on `same` is open to it: hurt in the same fight (finding 4),
standing through a link failure (finding 9), a save (finding 10).

Fixed in the code: our run's spot for the `same` rule is its own references, read once a run from the quest's aliases
(the alias filled from the story event: RETriggerScript sends the trigger itself; then every non-actor reference the
other aliases hold within `COLLIDE_RANGE` of it, the markers), the same references in every game's run at that trigger;
the friend's run is at our trigger when any of its spawns, live or dead (not one let go of; a dead one only shared within
`COLLIDE_RANGE` of a live one, since an ended run's dead stay on the book), was shared within `SAME_SPOT` of one of them. A run with no trigger in its aliases is judged by its actors, as before.
`EncounterRuns_FixSaveSpread.cfg`, `EncounterRuns_FixFightSpread.cfg` and `EncounterRuns_Fixed3Spread.cfg` (3 games,
simulated) pass.

Rig repro: `tools/rig/repro/encounter-same-spot.sh save` (as finding 10's). YES: both games' runs stand 20 s after the
VM's quick load. With the fix: the VM's log says `stands at its trigger (...) with N marker(s) near it`, then `is
stopped: ... (the same encounter there ...)`, and the host's game shows one run.

### Log events needed (EncounterRuns)

| Action | Line needed | Logged today |
| --- | --- | --- |
| `Roll`, `OursSeen` | our run of `<quest>` first seen, at `<spot>` | no (the stop line names the quest; the first sighting is not logged) |
| `RecvSpawned`, `RecvOwner` | each spawn message's number in our order (`theirSeq`, our grant's) | no: `shares ...` and `sharing ...` lines without the number |
| `Stop` | the rival, its number and ours | in part: `is stopped: player N's encounter ... already runs <d> units from it, and was first` (no numbers) |
| `Stop` held | `held: talking` / `unsettled` / `hurt` / window over, once per run | no |
| `Place` withheld | `ours stands for it, no copy is placed` | yes (`Spawns.cpp:2737`); `BaseOk`'s refusal of a named character: no |
| `RecvWelcome` settle | `already running as the session's world came up, settled` | yes (`SettleRunning`) |
| `RecvWelcome` with `rejoin` | `back in a session ... ms after we last heard one: ... kept as they were` | yes (`SettleRunning`) |

### Replay-testable code (EncounterRuns)

`Encounters::Book` (`OursSeen`, `OursGranted`, `OursHurt`, `Stopped`, `MayStop`, `RivalOf`, `Settle`, `Clear`) is free of
the game and tested in `tests/EncounterTests.cpp`; a `EncounterRunsGen.tla` with a formatter could drive one `Book` per
game through the model's behaviours, with `Spawns::Add`/`OnOwners`'s numbering as a small harness around it. The server's
part runs in `tests/ServerFixture.h`. The copy walk, the stops and the settle are in `Spawns.cpp`, in the game.

## NpcBlow: what is modelled

Line numbers in the NpcBlow sections are those of `main` at fbd51452d4.

One plugin NPC, run by one game at a time (the server's owner table, `actorOwners`); every other game has a copy. A
player's hit on the NPC their own game runs, or on one nobody runs as their game knows, is real there, and the hit's
claim keeps it or asks for it (`NpcSync::OnLocalInteraction`, `NpcSync.cpp:2811-2845`). A hit on a copy is kept on the
copy and sent as numbered damage (`CopyHealth.h:33-40`), which the server routes to the runner (`handleHealth`,
`Server.cpp:2650-2727`), whose game takes it off, holds it, or refuses it (`DamageHold::Decide`, `DamageHold.h:82-112`)
and answers once; a refusal gives the drop back to the hitter's copy (`CopyWatch::Answered`, `CopyWatch.cpp:500-536`). A
grenade goes off in the thrower's game and is reported (`handleExplosion`, `Server.cpp:4822-4865`), then goes off once in
every other game; each deals its blow only on the NPC it runs or nobody runs. A copy the blast could kill is made a ghost
of ours for a moment (`BlastShield`, `WeaponFire::ShieldNear`, `WeaponFire.cpp:1971-2040`); one with health to spare is
given the blow back (`CopyHealth::OwnersToDeal`, `CopyHealth.h:341-351`). The runner shares its health when it changes
(`ShareHealth`, `WorldSync.cpp:983-1022`, at most every 250 ms: `HealthShare.h:44`); the server passes on only the runner's
(`Server.cpp:2729-2745`). A death is reported by the game it happened in; the server keeps the first it believes (the
runner's, or a game noted fighting it), ends the ownership, and tells the others (`handleDeath`, `Server.cpp:2497-2629`),
whose games kill their copies with the console (`TryKill`, `WorldSync.cpp:462-578`).

The owner changes by a hit's takeover claim (`handleClaims`, `Server.cpp:3391-3533`: past the 5 s cooldown, 3514), or by
a release (the runner's player went through a loading screen and the NPC is no longer loaded there:
`NpcSync.cpp:873-896`, `handleRelease` 4132-4156) and the next offer. Health is counted in blows: a hit takes 1, the
grenade `GrenadeDmg`; with `MaxHp` 2 and `GrenadeDmg` 1 every copy is one the blast could kill (`BlastShield::Lethal`, the
margin 2: `BlastShield.h:53-67`), as the model has it (`RecvBlast`). Links are reliable and in order, one each way per game.

### Variables

| Variable | Meaning | Code |
| --- | --- | --- |
| `inWorld[g]`, `near[g]` | out of a loading screen; the NPC loaded in `g`'s world | `WorldSync::CanApply` (2643); the engine |
| `view[g]` | who `g`'s table says runs it | `NpcSync` owners (`ApplyOwners`, `NpcSync.cpp:2604-2688`) |
| `letGo[g]` | `g` released it | `NpcSync` `letGoAt` |
| `hp[g]`, `dead[g]` | its health and death in `g`'s world (a copy: the last report less our hits in flight) | the engine; `CopyWatch::HealthToSet` (`CopyWatch.cpp:401-428`) |
| `ghost[g]` | `"on"`: a ghost of ours; `"ending"`: `setghost 0` sent, off a frame later | `BlastShield.h:22-23, 44, 57-60`; `WeaponFire::Unshield`, `EndShield` (`WeaponFire.cpp:2274-2296`) |
| `known[g]`, `mine[g]`, `held[g]` | `g`'s ledger has it dead; from `g`'s own report; a death waiting to be applied | `SessionDeaths::Ledger`; `WorldSync` `reports` |
| `shared[g]` | the health `g` last shared while running it | `HealthShare::Book` |
| `flight[g]`, `booked[g]` | `g`'s hit's damage in flight; a hit on a nobody's NPC kept for its next runner (fix `handoffhit` only) | `CopyHealth::Book` `inFlight` |
| `dHeld[g]`, `offered[g]` | `g` holds a friend's damage; `g`'s offer to run it unanswered | `DamageHold::Book`; `NpcClaims` |
| `sOwner`, `sDead`, `sFight` | the server's owner, dead list, players noted fighting it | `actorOwners`, `deadActors`, `noteFighting`/`noteRan` (`Server.cpp:2288, 2304`) |
| `routed`, `hops` | where the hit's damage was sent, and how often sent on | `routedDamage` (`handleDamageAnswer`, `Server.cpp:2756-2817`) |
| `cool` | the takeover cooldown runs: from a grant, or the runner's own hit's claim | `since`, `takeoverCooldown` 5 s (`Server.cpp:3508, 3514, 3521`) |
| `hitBy`, `thrown`, `struck`, `refused`, `excused`, `leftTo`, `answers`, `dmgSent`, `worn` | bookkeeping for the invariants | - |
| `wFrom[g]`, `wBase[g]` | the game `g`'s hit took the NPC over from, whose last word `g` waits for; `g`'s health then, plus `g`'s hit that game never took off (fix `lastword`) | `HandOverWord::Book` (`src/game/HandOverWord.h`) |
| `sFrom` | the game the last takeover took it from: its report goes to the new runner alone (fix `lastword`) | `TakeoverWord::Book` (`common/TakeoverWord.h`) |
| `late[g]`, `heard[g]` | `g`'s grenade went off at its copy while its hit (and the hit's claim) was on its way; the runner's last report `g`'s copy took | `CopyHealth::Book` `ownersBlow` against `inFlight`/`ourHit`, `lastReport` (`WordBeforeLateBlow`) |

Constants: `Games`, `Runner` (`NoP`: nobody runs it at the start), `Host`, `Throwers`, `Hitters`, `Claimers`, `Loaders`,
`MaxHp`, `GrenadeDmg`, `Takeover` (the takeover cooldown has passed at the start), `Wear` (the runner's own world may take
a blow off the NPC once: an NPC's or a companion's blow, a burn), `Fixes`.

### Actions

| Action | Code |
| --- | --- |
| `Hit` | `HitWatcher` -> `CopyWatch` (`CopyWatch.cpp:550-580`: our player's hit booked on anything), `NpcSync::OnLocalInteraction` (`NpcSync.cpp:2811-2845`); on a copy, the damage after the claim (`CopyHealth.h:33-40`), a lethal blow not given back (`CopyHealth.h:25`) |
| `Throw` | `WeaponFire`'s throw watch, the report; on a copy left to its runner (`CopyHealth::OwnersToDeal`) |
| `WearBlow` (when `Wear`) | a blow in the runner's world no player struck (an NPC's, a companion's, a burn): only `ShareHealth` tells the copies |
| `Load`, `EndLoad` | a loading screen (`CanApply` false), out of it away from the NPC |
| `Release` | `NpcSync.cpp:873-896` (owned NPCs not loaded) |
| `Offer` | `NpcClaims::Book::Offer`, not while the ledger has it dead (`SessionDeaths::MayClaim`, `SessionDeaths.h:225-228`) |
| `ShareHealth` | `WorldSync.cpp:983-1022` |
| `GhostEnds`, `GhostLands` | `BlastShield::HOLD` over, `Unshield`; `setghost 0` reads off a frame later |
| `TryKill` (in `RecvDied`, `RetryDeath`) | `WorldSync.cpp:462-578`: not loaded, held; a ghost of ours, on main, "killed" (knocked down only: PR 795) |
| `TakeDamage` (in `RecvDamaged`, `RetryDamage`), `ExpireDamage` | `ApplyRemoteDamage` (`WorldSync.cpp:3333`), `TakeDamage` (2723), `RetryHeldDamage` (2798), `DamageHold::Decide` |
| `StillRun` | `SessionDeaths` `StillRun` (`NOT_TAKEN_AFTER` 5 s), `RaiseCopies` (`WorldSync.cpp:860-885`) |
| `Raise` | `RaiseCopies`: a copy dead here while its runner has it alive |
| `SrvClaim`, `SrvRelease` | `handleClaims` (`Server.cpp:3391-3533`), `handleRelease` (4132-4156) |
| `SrvDamage`, `SrvAnswer` | `handleHealth`'s damage (`Server.cpp:2650-2727`), `handleDamageAnswer` (2756-2817) |
| `SrvHealth`, `SrvDeath`, `SrvBlast` | `Server.cpp:2729-2745` (a non-runner's dropped as stale), `handleDeath` (2497-2629), `handleExplosion` (4822-4865) |
| `RecvOwners` | `NpcSync::ApplyOwners`, `WorldSync::OnActorOwners` (3413-3437): a ghost of ours on an NPC no longer another game's comes off (`StopMirroring`, `NpcSync.cpp:500-502`) |
| `RecvAnswer`, `RecvHealth` | `CopyWatch::Answered`; `HealthToSet` (our hits in flight stay off: `CopyHealth.h:36-38`) |
| `RecvWord` (fix `lastword`) | `WorldSync::ApplyRemoteHealth` on an NPC we run -> `TakeOldRunnersWord`, `HandOverWord::Book::Word` |
| `RecvDied`, `RecvBlast` | `Session.cpp:772-781` -> `ApplyRemoteDeath` (`WorldSync.cpp:3162`), `TakeDeath` (580-610); `Session.cpp:716-719` -> `ApplyExplosion` (`WeaponFire.cpp:2493-2556`) |

Invariants, at rest (every message handled, no loading screen, no ghost, nothing held that could go on):
`OneRunnerAtRest` and `OwnersAgreeAtRest` (every table names the server's runner), `AliveAgreeAtRest` (dead in every
game or in none, as the session has it; a game where it isn't loaded by its ledger), `BlowOnceAtRest` (every blow struck
is dealt exactly once, or refused and given back: the runner's health is its health less the blows the session took,
and it is dead for the session exactly when they took it all), and `DamageAnsweredOnce` (always). A grenade whose report
reached its runner away through a loading screen (or out of one elsewhere, released or not) is DESIGN.md's known limit
("an NPC whose game is in a loading screen when the report comes takes no blow from it"): it may be lost.

### Left out

More than one NPC, hit or grenade in a run; fire, bleeds and other damage over time; a blow that is not lethal to a copy
(the numbers make every copy one the blast could kill); companions, spawns (`Spawns`), the host's alive-again path and
the death budget; the server's `deathGrace` (a game noted fighting stays so for the whole run); a game leaving the
session. Time is not modelled: two assumptions stand for it. The 5 s `StillRun` waits until a game's own death report
has reached the server and what the server sent back has been heard; and a hit's takeover is a switch (`Takeover`), the
cooldown having passed at the start or not, and once a grant or the runner's own hit starts it again it outlasts the run.

## NpcBlow: findings

`NpcBlow_Calm.cfg` (main: the watcher's hit on the runner's NPC, a loading screen in either game, a release) passes
every invariant. `NpcBlow_Fixed3.cfg` (three games: a thrower, the runner, a watcher with a loading screen, a hit, offers
from all) and `NpcBlow_Sim4.cfg` (four games, simulated) pass with the fixes taken (`ghostwait`, `handoffhit`,
`lastword`); `NpcBlow_SimWear3.cfg` (three games, simulated: a takeover, the runner's loading screen and its own blow)
passes with them and finding 5's suggested `lateblast`. Every finding below needs only two games.

### 1. A death that comes while the watcher's copy is a ghost only knocks it down (PR 795)

`NpcBlow_GhostKill.cfg`, `AliveAgreeAtRest`, 10 steps. The runner r throws a grenade beside its NPC; the report goes
out. In r's world the blast kills it: r reports the death. In the watcher w's world the blast's report comes first, and
w's copy, one the blast could kill, is made a ghost. The server takes r's death, sends w the owners (nobody: the ghost
starts to come off) and the death; w's console kill lands on the ghost, which the engine only knocks down, and is
counted as made (`TryKill`). The ghost comes off a frame later and the copy gets up: alive in w's world, dead for the
session, and nothing tries again. This is what the rig showed at Drumlin Diner and PR 795 fixes.

PR 795's fix (`"ghostwait"`, `NpcBlow_FixGhostKill.cfg`): a death that comes for a ghost of ours waits, held
(`CopyKill::WaitsForGhost`), the ghost is taken off (`EndShield`), and the kill is made once it reads off. It passes,
and so does every other config with it.

### 2. A hand-off loses the blows its old runner dealt and had not shared yet (no longer found: the model was wrong)

2026-12-05: not found any more. The model gave a thrower's copy its grenade's blow back at once; the code leaves the
engine's drop on the copy until the runner's next health report sets it (`CopyWatch`: "ours, but a throw's: its own game
deals it"; `CopyWatch::HealthToSet`). The rig's 8 takeovers (2026-12-04) showed it: the claim carried the blasted
figure, and both games agreed. With `Throw` corrected, `NpcBlow_Takeover` and `NpcBlow_Release` pass on main: the new
runner's copy has the blow off already. The fix suggested below would now deal it twice: `NpcBlow_HandOverDoubles.cfg`
(fix `"handover"`, MaxHp 3, 16 steps) violates `BlowOnceAtRest`, so it is not taken. What is left is narrower: a report
of the runner's from before the blast reaching the thrower after it gives the drop back, and the takeover's stale report
then loses it. It needs the runner's health to change for another reason within about 250 ms before the blast; the
two-game model with one hit and one grenade can't reach it. With the runner's own blow modelled (`Wear`) it can, and it is
finding 4, fixed by `"lastword"`.

What follows is the finding as it was first written.


`NpcBlow_Takeover.cfg` (13 steps) and `NpcBlow_Release.cfg` (17 steps), `BlowOnceAtRest`. Only the runner's game deals a
blow that is not a player's hit on a copy (a friend's grenade, and in the game also its fire, a companion's or another
NPC's hits): the other games' copies are given it back, or are ghosts for it, and follow the runner's health reports. If
the NPC changes hands before the runner's next report reaches the server, what it dealt since its last is lost:

- Takeover: the thrower t's grenade goes off at the NPC the runner r runs. t's copy is given its blow back (r's to
  deal), and t's player shoots the NPC right after. t's report and then its hit's claim reach the server in that order:
  the report goes on to r, and the claim takes the NPC over (the cooldown has passed: r's player hasn't hit it in 5 s,
  `Server.cpp:3514`). In r's world the blast comes first and r deals it, then the owners naming t: r runs it no longer,
  and its share, if it went, is dropped by the server as stale (`Server.cpp:2731-2738`, on purpose: passed on, it undid
  the new runner's hit). t runs the NPC with its own hit off only: a hit and a grenade that should have killed it leave
  it at 1.
- Release: w's grenade goes off at r's NPC (w's copy is given its blow back); r deals it, and r's player goes through a
  door before r shared it. Out of the loading screen, r releases the NPC; w offers, runs it, and has it at full health.

The takeover needs only a throw and then a shot at the same NPC by a friend whose game doesn't run it, within about a
round trip of the blast (r's share leaves r a one-way trip after the blast reached it, and up to `HealthShare`'s 250 ms
later): an ordinary moment of a fight. The release needs a loading screen within 250 ms of the blow. The blow's health
comes back; a blow that kills is not lost (its death report is taken: the old runner is noted fighting it, `noteRan`).
If r's own player throws, its blast's hit claims the NPC again (`CopyHealth::After`) and restarts the cooldown, so no
takeover follows: the model has that (`Throw`).

Suggested fix (not modelled: it needs a second numbered damage at once): the game that stops running an NPC (owners
naming another game, or its own release) sends what its NPC lost since its last share as numbered damage to the next
runner (a delta, never a health: the server drops health from a non-runner for the reason above), and a blow that comes
after it stopped running it (here the blast, dealt as the owners message waits behind it) the same way. On a release with
nobody next, the server keeps it for the next grant. `HealthShare::Book` has the last shared figure.

Rig recipe (the takeover): the host's game runs a raider near both players (the dev command `refinfo <id>` names the
host's player as `owner=` in both games), the host's player keeps out of the fight. The VM's player throws a frag grenade
at it that leaves it standing (a raider of level 10 or more) and fires a burst at it as the grenade goes off (scripted:
hold fire from 0.3 s before the fuse ends). YES when the server log has `health of <id> from player <host> not passed on:
player <VM> runs it` within a second of the explosion, or the raider's `hp=` in the VM's game a second after the hand-off
is above the host's `hp=` after the blast less the burst; NO in 20 tries without either. The release: the VM's player
throws at the host's raider and the host's player walks through a door as it goes off; YES when the raider stands at its
health before the blast in the next runner's game.

### 3. A hit on an NPC nobody runs, as another game's offer wins, is lost (fixed in the code: `UnrunBlows`)

`NpcBlow_HandOffHit.cfg`, `BlowOnceAtRest`, 11 steps. Nobody runs the NPC (it has just loaded in both games, or its
runner left). w offers to run it; t's player hits it at that moment, so t's hit is real in t's world and its claim goes
out behind w's offer. The server grants w, and refuses t's claim (w's grant is under the 5 s cooldown) and tells t
who runs it (`Server.cpp:3527-3532`). No damage was sent for a hit on an NPC nobody runs, and `CopyWatch` keeps no
health for one (its book is pruned to copies, `CopyWatch.cpp:832-836`, so `Heard` sees no drop: `CopyHealth.h:755-801`):
w's health report puts t's copy back up. The hit is lost. A lethal hit is not (its death report is taken: t was noted
fighting it).

The fix (`"handoffhit"`, `NpcBlow_FixHandOffHit.cfg`, passes; `src/game/UnrunBlows.h`, `WorldSync::OnActorOwners`): our
player's hit on an NPC nobody runs as our game knows is booked with its health before the hit, and when the owners message
names another game, what it lost here since is sent to that game as damage, not numbered (`kReportDamage` with seq 0: taken
off there, never answered, the server's routing as for any damage); named ours, it is forgotten (it was real here), named
nobody, it waits. A death here was reported with it, so a dead one sends nothing. (The model's first version sent it
numbered; the code sends it plain, and so does the model now.)

Rig recipe: both players stand by a raider neither game runs yet (`refinfo <id>` shows `owner=0`: walk into its cell
together, or have its runner's player go through a door and the other wait for the release). The VM's player fires a
single shot as the raider loads in both games. YES when the host's game was granted it (`refinfo` in the VM's game names
the host's player as `owner=` a second after the shot) and the raider's `hp=` in the VM's game goes back up to the host's
with no damage sent for that shot (`copyDamage=` unchanged in the VM's `net status`); NO when the VM's game is granted it
or the shot's damage reaches the host's game.

### 4. A hand-off loses what its old runner dealt since its last share (fixed in the code: `"lastword"`)

`NpcBlow_TakeoverWear.cfg` and `NpcBlow_ReleaseWear.cfg`, `BlowOnceAtRest` (11 and 15 steps, CI's run;
TLC was not run on the PC the fix was written on). Finding 2 as it is now: the runner's own world takes a blow off the NPC
(`Wear`: an NPC's or a companion's blow, a burn, or a friend's grenade, which only the runner's game deals), and the copies
hear it only from the runner's next health share, which `HealthShare::THROTTLE` holds back for up to 250 ms after the one
before (in a fight the runner's NPC is hurt more often than that, so the last quarter second before any hand-off is
always unshared).

- Takeover: t's hit on its copy claims the NPC; the claim reaches the server before r's share, and the share, from a game
  that no longer runs it, is dropped as stale (`Server.cpp`'s `handleHealth`). t runs the NPC with r's blow undone. The
  case the item was filed for is one of these: a report of r's from just before a grenade reaches t's copy after the
  blast's drop and sets it back up, and r's next report, the one with the blast, is the stale one.
- Release: r's player goes through a door before r shares the blow; out of the loading screen r releases the NPC, and the
  next runner runs it at its copy's health. r never shares it: after the release it no longer runs it.

The fix (`"lastword"`, `NpcBlow_FixReleaseWear.cfg` and, with finding 5's suggested `"lateblast"`, `NpcBlow_FixTakeoverWear.cfg`, pass):

- The game that stops running an NPC reports its last reading at once, whatever the throttle says, when it is not what it
  last shared (`HealthShare::Book::Final`): as the owners message names another game (`WorldSync::BeforeOwners`, before
  NpcSync takes it), and ahead of NpcSync's release (`WorldSync::LastWords`). Ahead of a release the server still has it
  running the NPC and passes the report on: the next runner's copy has it.
- After a takeover the server sends the report of the game it took the NPC from to the new runner alone, for
  `TakeoverWord::WINDOW` (2 s: `common/TakeoverWord.h`); any other stale report is dropped as before.
- The new runner booked, as the owners named it (`HandOverWord::Book::TookOver`), its NPC's health then and its own
  hits' damage the old runner had not answered as applied (`CopyWatch::OnWay`). The old runner's word says the NPC's health
  in that game, with every blow it dealt and none of the new runner's hits it never got: what it says beyond the booked
  figure is taken off the new runner's NPC (`WorldSync::TakeOldRunnersWord`), never set, never raised. A blast the new
  runner's copy already had is not dealt again (`NpcBlow_HandOverDoubles`' case, which the server-side conversion of
  finding 2 got wrong: the server can't know what the new runner's copy had).
- A grenade of the new runner's that went off at its copy after its hit's claim went out (CI's first run of
  `NpcBlow_FixTakeoverWear` found it, 18 steps): the claim reaches the server before the blast's report, so the old runner
  hears of the takeover first and never deals the blast, while the copy keeps its drop. Booked against the copy's reading,
  that drop hid as much of the old runner's own blows. Then the base is the old runner's last report the copy took, if
  higher (`CopyHealth::Book::WordBeforeLateBlow`: our throw's blow later than a hit of ours still on its way, by when the
  hit's damage was sent; a claim in the at most `SEND_EVERY` between a hit and its sending is missed, which loses the blow
  as before rather than deal a blast twice).

Unit tests: `tests/HandOverWordTests.cpp` (both books), `HealthShareTests.cpp` (`Final`, and the takeover through the real
server: the blast lost before the fix, taken off once after it; the blast the copy had, not taken twice; a grenade after
the shot's claim, which hides no fire of the runner's), `WordBeforeLateBlow`.

Rig recipe (the takeover): the host's game runs a raider near both players (the dev command `refinfo <id>` names the
host's player as `owner=` in both games), the host's player keeps out of the fight, and the host's companion fights the
raider (its blows are the runner's own, shared only by its health reports). The VM's player throws a frag grenade at it
that leaves it standing (a raider of level 10 or more) and fires a burst at it as the grenade goes off (scripted: hold fire
from 0.3 s before the fuse ends). YES (fixed) when the server log has `health of <id> from player <host>, who ran it until
it was taken over, sent to player <VM> alone` within a second of the takeover and the VM's log has `which ran <id> until our
hit took it over, has it at ...` with health taken off, or nothing beyond its own reading; the raider's `hp=` in both
games a second later agree and are at most the host's `hp=` after the blast less the burst. NO when the VM's `hp=` stands
above that. A burst whose first shot left within a round trip before the blast is the late case: the second figure of the
VM's `oldRunnerWords=` in `net status` counts it, and the same YES holds. The release: the VM's player throws at the host's raider and the host's player walks through a door as it goes
off; YES when the host's log has `stands at <n>% here, not yet reported, as our game lets it go` or the raider stands at
its health after the blast in the next runner's game.

### 5. A grenade that goes off at the thrower's copy after its shot's claim, given back by the runner's report (open)

`NpcBlow_LateBlast.cfg`, `BlowOnceAtRest` (CI's run of an earlier `NpcBlow_FixTakeoverWear`, 19 steps; found with the
runner's own blow modelled, as finding 4). t's hit claims r's NPC, and t's grenade goes off at t's copy before the owners
come back: the copy keeps the blast's drop (r's to deal). The claim reaches the server ahead of the blast's report, so r
hears of the takeover first, and the blast comes to a copy there (a ghost for it): r never deals it. Meanwhile r's health
report of its own blow, from before the takeover, lands on t's copy and sets it (`HealthToSet`: the runner's word less
our hits on their way), giving the blast's drop back. t runs the NPC without the blast in either game. It is lost with or
without `"lastword"`: nothing of r's is unshared here, and it is the copy's following of r's report that loses it.

Suggested fix (`"lateblast"`, modelled, not in the code: `NpcBlow_FixTakeoverWear` and `NpcBlow_SimWear3` pass with it):
a throw's blow of ours that came to the copy after a hit of ours on its way (`CopyHealth::Book::WordBeforeLateBlow`'s
test) stays off the copy through the runner's reports until the owners answer our claim: granted, it is ours to have
dealt; refused, the runner deals it (the server relays the blast after the refusal) and its later reports have it. The
code would need the kept drop's size (the copy's reading below the runner's last word less our hits on their way) and the
owners' answer in `CopyHealth`; it changes how every copy follows its runner, so it was left out of finding 4's fix.

Rig recipe: as finding 4's takeover with the burst's first shot within a round trip before the grenade goes off, and the
host's companion hitting the raider in that moment. YES when the raider stands a second later in both games above the
host's `hp=` after the companion's blows less the burst and the blast.

### The known limit, and the loading screen

DESIGN.md says an NPC whose game is in a loading screen when the report comes takes no blow from it. The model finds
the same blow lost when the runner came out of the loading screen elsewhere before the report, released or not; that is
the same limit, and its wording could say so ("whose runner's game is in a loading screen, or has left the NPC's area,
when the report comes"). A watcher's loading screen loses nothing (`NpcBlow_Fixed3`: its death is held until it loads,
its damage held or refused).

### Log events needed (NpcBlow)

| Action | Line needed | Logged today |
| --- | --- | --- |
| `SrvClaim` granted by a takeover | `server: <id> taken over by player <n> from player <m>` | no (each game's `owned=` in `net status` counts the NPCs it runs) |
| `SrvHealth` stale | `server: health of <id> from player <n> not passed on: player <m> runs it` | yes, one line per `DROPPED_DEATH_LOG_INTERVAL` with a count of the rest (`Server.cpp:2733-2736`) |
| `RecvOwners` with a drop not shared | `WorldSync: <id> stands at <x>% here, not yet reported, as player <n>'s hit took it over` (or `as our game lets it go`) | with fix `lastword`, one line per `LogPace` interval with a count |
| `SrvHealth` from the old runner | `server: health of <id> from player <m>, who ran it until it was taken over, sent to player <n> alone` | with fix `lastword`, one line per `DROPPED_DEATH_LOG_INTERVAL` with a count |
| `RecvWord` | `WorldSync: player <m>'s game, which ran <id> until our hit took it over, has it at <x>%: ...` | with fix `lastword`, every one |
| `Hit` on a nobody's NPC | `CopyWatch: our hit on <id>, which nobody runs` | no |
| `TryKill` on a ghost | `WorldSync: the death of <id> waits for our ghost to come off` | with PR 795 |

### Replay-testable code (NpcBlow)

`DamageHold::Decide`, `CopyHealth::Book` (`Heard`, `TakeOurs`, `Answered`), `BlastShield::Lethal` and `Shields`,
`SessionDeaths::Ledger` and `HealthShare::Book` are game-free and unit tested. What the model checks is the order they
meet in across the games and the server: a `NpcBlowGen.tla` could give a test the owners, damage, answer and health
messages one game sees, and check `CopyHealth::Book` and `HealthShare::Book` against `hp`, `shared` and `flight`.

Results (a local run with one TLC worker, `TLC_WORKERS=1 JAVA_OPTS=-Xmx2g`, while the PC was in use; its traces are the
ones in `traces/`; a simulation's count is of the states it drew):

| Model | Bounds and switches | Expected | Got | Distinct states | Depth / trace | Time |
| --- | --- | --- | --- | --- | --- | --- |
| `NpcBlow_Calm` | main, 2 games, the watcher's hit, 1 loading screen in either game | pass | pass | 445 | 21 | 1 s |
| `NpcBlow_GhostKill` | main, 2 games, the runner's lethal grenade | violates `AliveAgreeAtRest` | violates `AliveAgreeAtRest` | 36 | 10 steps | 0 s |
| `NpcBlow_FixGhostKill` | as `GhostKill`, fix `ghostwait` (PR 795) | pass | pass | 54 | 13 | 0 s |
| `NpcBlow_Takeover` | 2 games, a friend's grenade and then their hit, `Takeover`, both fixes | pass | pass | 490 | 21 | 1 s |
| `NpcBlow_Release` | 2 games, a friend's grenade, the runner's loading screen, both fixes | pass | pass | 245 | 19 | 1 s |
| `NpcBlow_HandOverDoubles` | as `Takeover`, MaxHp 3, the suggested fix `"handover"` | violates `BlowOnceAtRest` | violates `BlowOnceAtRest` | 383 | 16 steps | 1 s |
| `NpcBlow_HandOffHit` | 2 games, nobody runs it, a hit and an offer, fix `ghostwait` | violates `BlowOnceAtRest` | violates `BlowOnceAtRest` | 95 | 11 steps | 0 s |
| `NpcBlow_FixHandOffHit` | as `HandOffHit`, both fixes | pass | pass | 174 | 16 | 0 s |
| `NpcBlow_TakeoverWear` | as `Takeover`, MaxHp 4, `Wear` | violates `BlowOnceAtRest` | violates `BlowOnceAtRest` (CI) | 1,021 | 11 steps | 1 s |
| `NpcBlow_ReleaseWear` | as `Release`, MaxHp 3, `Wear` | violates `BlowOnceAtRest` | violates `BlowOnceAtRest` (CI) | 1,121 | 15 steps | 1 s |
| `NpcBlow_FixTakeoverWear` | as `TakeoverWear`, fixes `lastword` and `lateblast` | pass | pass (CI) | 3,382 | 23 | 1 s |
| `NpcBlow_FixReleaseWear` | as `ReleaseWear`, fix `lastword` | pass | pass (CI) | 1,025 | 22 | 2 s |
| `NpcBlow_LateBlast` | as `FixTakeoverWear` without `lateblast` | violates `BlowOnceAtRest` | violates `BlowOnceAtRest` (CI) | 3,440 | 19 steps | 1 s |
| `NpcBlow_Fixed3` | 3 games, 2 throwers, 2 hitters, offers from all, the watcher's loading screen, both fixes | pass | pass | 93,251 | 33 | 7 s |
| `NpcBlow_Sim4` | 4 games, as `Fixed3` with a fourth that hits, offers and may load; simulated, 200,000 runs of depth 60 | pass | pass | 6,476,510 checked | 60 | 3 min 12 s |
| `NpcBlow_SimWear3` | 3 games, a thrower, the runner (may load, its own blow), a watcher, hits from two, a takeover, every taken fix and `lateblast`; simulated, 200,000 runs of depth 60 | pass | pass (CI) | 23,892,725 drawn | 60 | 2 min 41 s |

## NpcAttack: what is modelled

One plugin NPC fighting both players of a two-game session (`specs/tla/NpcAttack.tla`). Every game has a copy of it. A
copy acts (its own AI, its blows real) where its game runs it, where nobody runs it as its game knows, and where its
runner's states have been silent for `LOST_AFTER` (3 s, `NpcPlace::LostWhy` `kSilent`; in a fight `WhileSilent` lets it
go: `NpcSync::UpdateMirrors`); anywhere else it is a puppet whose outgoing damage is multiplied by zero
(`Puppets::SetAttackDamage`) and hurts nobody. An acting copy's blow on its own game's player lands at once; on the
friend's stand-in it is read by `HitWatcher` and passed on as a `kPlayerHit` (`WorldSync.cpp`, Frame's `newStandInHits`),
which the server relays as `kPlayerDamaged` (`handlePlayerHit`) and the victim's game takes off its player's health
(`Session::ApplyDamageToPlayer`, `PlayerHits::Judge`). Who runs it changes by a claim (an offer, or a hit's takeover) and
a release; one game's link from the server may stall, and its copy is let go to its own AI. Links are reliable and in
order; the NPC's states travel apart from them (`Resume`).

The NPC strikes in rounds: in a round each acting copy may strike each player once. Time is not modelled: the rounds
stand for it. Nothing on the wire tells a game when a friend's blow was struck, so around a change of who acts the two
AIs' blows can fall in one round; `NoDoubleHit` leaves those rounds out (`changed`): one extra blow a change, never a
stream of them.

| Variable | Meaning | Code |
| --- | --- | --- |
| `sOwner`, `view[g]` | the server's owner table; `g`'s | `actorOwners`; `NpcSync` owners |
| `silent[g]`, `stalled[g]` | `g`'s copy let go while its runner is silent; nothing reaches `g` | `NpcSync::UpdateMirrors`, `StopMirroring` |
| `up[g]`, `down[g]` | the links | - |
| `tick`, `struck`, `taken`, `made`, `changed` | the round, who struck in it, blows taken off and made per player and round, rounds with a change | - |

| Action | Code |
| --- | --- |
| `Strike` | the engine's blow; `HitWatcher` -> `newStandInHits` -> `kPlayerHit` (fix `"runsonly"`: `PlayerHits::Forward`) |
| `Claim`, `Release`, `SrvRecv` | `NpcSync::OnLocalInteraction`, the scan's offers, releases; `handleClaims`, `handleRelease`, `handlePlayerHit` (fix `"server"`: `PlayerHits::FromRunner`) |
| `RecvOwners` | `NpcSync::ApplyOwners`, the mirror registered (`UpdateMirrors`) |
| `RecvDamaged` | `Session::ApplyDamageToPlayer` (fix `"actshere"`: `NpcSync::ActsHere`, `PlayerHits::kActsHere`) |
| `Stall`, `GoSilent`, `Unstall`, `Resume` | a bad connection; `LostWhy` `kSilent`; the states back, the copy mirrored again |

Invariants: `NoDoubleHit` (no player takes two blows of one round with no change in it) and, for the calm models,
`NoLossAtRest` (every round the NPC struck at a player cost them a blow).

Left out: more than one NPC and two games, explosions (an NPC's grenade goes off in every game and is not passed on:
`CopyHealth::PassedToStandIn`), spawns (only their owner's game passes their blows on, as before), the stand-in's own
range and the `kTakeUnseen` rule (an attacker not to be seen here), menus that stop a game.

## NpcAttack: findings

The Nexus report behind it (two players): enemies made the players take more damage than they should, and fights had
choppy moments. `NpcAttack_Calm` (one runner, no stall) passes. Every finding needs only two games.

### 1. While nobody runs an NPC, each player takes its blows twice

`NpcAttack_Nobody.cfg`, `NoDoubleHit`, 5 steps. Nobody runs the raider (it has just loaded in both games, or a hand-off
or a loading screen let it go). Both copies act. Game a's copy strikes a's player (taken there) and b's copy strikes a's
stand-in in b's world, passed on (`WorldSync.cpp`: any plugin NPC's hit on a stand-in, whoever runs it), relayed by the
server (no check of who runs it) and taken in a's game (`PlayerHits::Judge`: the NPC is here to see). a took the round's
blow twice. This lasts as long as nobody runs it: the first moments of every fight both players walk into, and each
hand-off (`HandOffClaim`: the runner lets go so a nearer friend's game claims it).

### 2. While the runner's states stall, the other player takes its blows twice

`NpcAttack_Stall.cfg`, `NoDoubleHit`, 9 steps. a runs the NPC. b's link stalls for more than `LOST_AFTER` (3 s): b's copy
is let go to its own AI (`NpcPlace::WhileSilent` gives `kRelease` in a fight) and fights b's player, while a's NPC
keeps striking b's stand-in; those reports wait in the link and come in a burst when it clears. b took both. That is the
"choppy moments" (copies let go, then snapped back to the runner's place) and the extra damage at once.

### 3. A takeover's news crossing: the new runner's player takes both games' blows

`NpcAttack_Takeover.cfg`, `NoDoubleHit`, 10 steps. b's hit takes a's NPC over; b hears first and runs it (its own AI),
a hears later: until then a's copy acts too, and its blows on b's stand-in are passed on. b took both. As long as one
way's latency, at every takeover (both players hitting one enemy hand it back and forth every 5 s).

### The fix (in the code)

Three parts, modelled as fixes `"runsonly"`, `"server"` and `"actshere"`, all in `src/net/PlayerHitRules.h`:

- A game passes on a blow on a friend's stand-in only from an NPC its game runs (or a spawn of its own, or its player's
  own, friendly fire): `PlayerHits::Forward`, in `WorldSync.cpp`'s Frame (`standInHitsNotOurs=` counts the others).
- The server passes on a plugin NPC's blow only from the game that runs it on its record: `PlayerHits::FromRunner`, in
  `handlePlayerHit` (logged: `a hit by <id> on a stand-in from player <n> not passed on: ...`).
- A game whose own copy of the attacker acts here ignores a friend's report of it, and for `PlayerHits::ACTED_GRACE` (1 s)
  after the copy became a puppet again: those blows were struck while ours hurt us itself (`NpcSync::ActsHere`,
  `PlayerHits::Attacker::kActsHere`). The model's assumption: the grace outlasts the trip of a blow struck before.

`NpcAttack_Fixed.cfg` (every fix; nobody runs it at the start, offers, takeovers and releases from both, stalls in both)
passes. The sender's and server's parts without the receiver's don't (`NpcAttack_FixRunsOnly.cfg`, the stall: the runner's game rightly passes its blows on, and the stalled game's copy
fights its player too). `NpcAttack_FixCalm.cfg` checks the fix loses nothing in a calm fight (`NoLossAtRest`). What the
fix gives up: a friend's blows struck just before our copy became a puppet again (a stalled link's first 3 s, a takeover
of our NPC by the friend's game) are dropped rather than taken twice. No protocol change.

Results (a local run, `TLC_WORKERS=1` for the small ones, 4 workers for `Fixed`):

| Model | Bounds and switches | Expected | Got | Distinct states | Depth / trace | Time |
| --- | --- | --- | --- | --- | --- | --- |
| `NpcAttack_Calm` | main, a runs it, 2 rounds | pass | pass | 60 | 10 | 0 s |
| `NpcAttack_Nobody` | main, nobody runs it, offers from both | violates `NoDoubleHit` | violates `NoDoubleHit` | 190 | 5 steps | 0 s |
| `NpcAttack_Stall` | main, a runs it, b's link stalls | violates `NoDoubleHit` | violates `NoDoubleHit` | 1,220 | 9 steps | 0 s |
| `NpcAttack_Takeover` | main, a runs it, b's hit takes it over | violates `NoDoubleHit` | violates `NoDoubleHit` | 1,269 | 10 steps | 0 s |
| `NpcAttack_FixRunsOnly` | as `Stall`, fixes `runsonly` and `server` | violates `NoDoubleHit` | violates `NoDoubleHit` | 1,537 | 9 steps | 0 s |
| `NpcAttack_FixCalm` | as `Calm`, 3 rounds, every fix | pass | pass | 364 | 15 | 0 s |
| `NpcAttack_Fixed` | nobody at the start, claims, takeovers, releases and stalls in both games, 2 rounds, every fix | pass | pass | 15,851,648 | 36 | 2 min 1 s |

### Rig recipe (NpcAttack)

YES/NO by the victim's health against the hits its own game logged. Host and VM at a raider camp (Corvega), god mode off,
both players' health read with the dev command before and after.

1. Nobody runs it: both games coc into the camp's cell together (the raiders load in both), the host's player stands
   back, the VM's player in the raiders' sight. YES (on main) when the VM player's health drops by more than the hits
   its own game logged on it in the first seconds (`net status`: `puppetHitsOnUs=` stays 0, the host's game sends
   PlayerHits for raiders nobody runs: its `standInHitsNotOurs=` with the fix). With the fix, the server logs no hit
   passed on from a game that doesn't run the raider.
2. A stall: the host's game runs the raiders, the VM's player fights them; the VM's link is held for 5 s (the rig's
   NetSim `drop` on the VM, or `netsh` blocking the port). YES (on main) when the VM's copies are let go
   (`fallbackWhy=silent`) and the VM's health drops by the raider's own blows there plus the burst of `kPlayerDamaged`
   when the link clears; with the fix the burst is ignored (`Session: a hit by <id> ... ignored: it is here on its own AI`).
3. A takeover: the host's game runs a raider, the VM's player shoots it (the takeover), while it shoots the VM's player.
   YES (on main) when the VM's health drops by both games' blows in the second after the takeover.

## NpcDown: what is modelled

Line numbers in the NpcDown sections are those of the fix branch (`fix/down-npc-handoff`, off `main` at cb0dfccf14).

One plugin NPC that gets up again when it goes down, run by one game at a time (`actorOwners`), with a copy in every other
game. Its runner sends its states on and on, saying down while it lies there (`NpcSync::SendOwnedStates`,
`CopyDown::SaysDown`); the server keeps only the runner's and relays them (`handleActorStates`, `Server.cpp:4575-4602`). A
mirrored copy lies down with its runner's, held there by us with no recovery of its own (`Puppets::SetNpcDown`), and gets
up with it (`MirrorDown`, `CopyDown::Decide`). A copy down of its own (a blow of our NPC's on a copy essential here, or the
old runner's own NPC once the run moved) is no mirror (`CopyDown::KeepsMirror`). The engine stands a down NPC up only in
the game that runs it, or with nobody's game running it (our hold ended): a copy's health gains are taken back (CopyWatch).

The run changes hands by a takeover claim (a hit or a talk, a companion claim: both are `"hit"` here), granted by the
server past its cooldown (taken as passed), and by the runner letting it go (unloaded there, a load, the session left;
the server's `releaseAll` for a leave) and the next offer. NpcSync never hands one down to anybody (`Scan`: the nearer,
friendly and pause hand-offs skip it) nor offers to run one down in its own world.

### Variables

`present`, `view` (NpcSync `owners`), `life` (the NPC in each world), `held` (`Puppets::IsNpcDown`), `heard` (the latest
state of the runner now: `NpcSync::HeardDead`), `sent`, `offered` (`NpcClaims`); the server's `sOwner` and `sDown`
(`Ownership::down`); history flags `cutShort` (a copy lying down for its runner's stood up as the runner changed) and
`takenDown` (a grant while the runner's state said down).

### Actions

`GoDown` (the runner's NPC knocked down), `Knocked` (a blow of a hitter's NPC knocks its standing copy down; main claims it,
as for a kill: `CopyHealth::After` with the engine's `IsDead`, `WorldSync.cpp:3778`), `EngineUp`, `SendState`, `Hit`,
`LetGo`, `Offer`, `StandOwn` (fix `"standup"`), `SrvClaim` (`handleClaims`, `Server.cpp:3409-3562`), `SrvState`,
`SrvRelease`, `RcvOwners` (`ApplyOwners` and `StopMirroring`, `NpcSync.cpp:541-591, 2676-2760`), `RcvRelay`.

The fixes: `"keep"`, no takeover while the runner's state says down (`Server.cpp:3529-3540`); `"nokill"`, a blow of our NPC
claims a copy only for a death, not a knock-down (`WorldSync.cpp:3774-3778`); `"staydown"`, a copy lying down for its
runner's stays down when the runner changes (`CopyDown::AtLetGo`, `NpcSync.cpp:565-579`); `"standup"`, a copy down of its
own while its runner's state says up is stood up (`CopyDown::DownOfItsOwn`, `WorldSync.cpp:995-1019`, `Puppets::StandUpOwnDown`).

"At rest": nothing on the wire, every runner's life sent, and no stand-up owed. `AgreeAtRest`: while a game runs it, it
is down or up alike in every game. `KeptWhileDown`: no grant while the server has the runner's state saying down.
`NoStandOnRunnerChange`: a copy lying down never gets up because its runner changed.

### Left out

The takeover cooldown (taken as passed: the bug's hit came 14 s after the last change), damage and health (`NpcBlow`),
deaths (a protected NPC the player kills while down: `NpcBlow`), the wait before a stand-up (`CopyRevive::DEAD_FOR`), a
loading screen that keeps a game (rather than letting the NPC go), spawns (never handed over).

## NpcDown: findings

Main (`NpcDown_Haylen.cfg`, `AgreeAtRest`, 9 steps): the NPC goes down in a's game; b's player hits b's copy (or b's ghoul
knocks it down) and the claim takes the run over; b's copy stands up and b runs it standing, while a's own, a copy now and
down of its own, lies on for good. The rig's run (2026-12-04, Scribe Haylen at Cambridge PD): the joiner's ghoul's blow
that took the joiner's copy down claimed her 14 s after the host's game logged "handed to nobody till it is up", and the
host's copy lay at life state 7 for 3+ minutes while she fought in the joiner's. `NpcDown_TakenDown.cfg` (`KeptWhileDown`,
6 steps): the same with the down state at the server first.

`"keep"` with `"nokill"` alone is not enough (`NpcDown_FixKeep.cfg`, `AgreeAtRest`, 2 steps): a copy knocked down of its own
lies on while its runner has it up, and a claim that reaches the server before the runner's first down state still moves
the run. `"staydown"` is needed for the handoffs that can't be avoided (`NpcDown_LetGo.cfg`, `NoStandOnRunnerChange`, 8
steps): the runner lets it go while it is down, and the copy that lay down for it was stood up. With every fix
(`NpcDown_Fixed3.cfg`: three games, two hitters, a let-go, two knock-downs) every invariant holds.

| Model | Bounds and switches | Expected | Got | Distinct states | Depth / trace | Time |
| --- | --- | --- | --- | --- | --- | --- |
| `NpcDown_Calm` | main, 2 games, down and up, no takeover | pass | pass | 55 | 14 | 0 s |
| `NpcDown_Haylen` | main, 2 games, b hits or knocks its copy down | violates `AgreeAtRest` | violates `AgreeAtRest` | 163 | 9 steps | 0 s |
| `NpcDown_TakenDown` | as `Haylen` | violates `KeptWhileDown` | violates `KeptWhileDown` | 46 | 6 steps | 0 s |
| `NpcDown_FixKeep` | as `Haylen`, fixes `keep`, `nokill` | violates `AgreeAtRest` | violates `AgreeAtRest` | 3 | 2 steps | 0 s |
| `NpcDown_LetGo` | 2 games, a lets go, fixes `keep`, `nokill`, `standup` | violates `NoStandOnRunnerChange` | violates `NoStandOnRunnerChange` | 58 | 8 steps | 0 s |
| `NpcDown_Fixed3` | 3 games, 2 hitters, a let-go, 2 knock-downs, every fix | pass | pass | 1,118,704 | 47 | 28 s |

## NpcGear: what is modelled

Line numbers in the NpcGear sections are those of `main` at 2d35fe27a4.

One NPC run by the owner's game, with a copy in each other game. Its gear is two parts: the weapon in its hands (`w`)
and the armor it carries (`a`); a frame's own pieces are left out (never dressed: `RolledGear::Make`'s `a_wearable`). Each
copy rolls its own gear as it loads (its own game's leveled lists; a save from before the session, a cell's reset), and
an NPC placed in power armor is in a frame of its own game's as it loads (`frame = "own"`), before the mirror registers it.
The owner's game reports what its NPC holds and the frame it is in whenever that changes (`SendOwnedGear`,
`NpcSync.cpp:1165-1222`); each game keeps the last report (`knownRolled`) and dresses a loaded copy to it
(`ApplyEquipment` 3106-3153, the registration 2645-2649: `WearOrLater` 1357-1369, `DressRolled` 1316-1355,
`Equipment::WearRolled`), then puts it in a frame copy when the owner's is in one, or out of our copy when it is out
(`MirrorFrames::Want`, after the dressing). A dressing waits for the engine when the copy's 3D is new (`ReadyForItems`:
`wearLater`, done by `RetryWears` 1371-1402, after the frame); one done marks the copy watched (`rolledWatch`), and the
2 s look dresses a watched copy again when it no longer matches (`CheckRolled` 1408-1470, `Equipment::RolledCheck`).
The copy carries weapons besides the one drawn, and what a dressing gave it or found it holding of the owner's is its own
from then on (`givenBook`: `RolledGear::Rollable`'s `a_given`, `Matched`): never given again (a player may have
pickpocketed it) or taken. A player may pickpocket a weapon the copy carries and hasn't drawn.

### Variables

`ownW`, `ownA`, `ownIn` (the owner's NPC), `moves` (its swaps and frame moves, bounded), `sent` (`sentGear`), `net` (the
server's relay to each game), `known` (`knownRolled`), `loaded`, `nLoads`, `w` and `a` (the copy's drawn weapon and
armor), `carry` (the weapons it carries), `given` (`givenBook`), `picks` (pickpockets, bounded), `frame` (`"none"`,
`"own"`, `"copy"`), `pending` (`wearLater`), `watched` (`rolledWatch`).

### Actions

`OwnerSwap` (the owner's NPC draws another gun), `OwnerFrameMove` (it gets in or out of a frame), `OwnerSend`, `Recv`
(the report: kept, a loaded copy dressed now or later, then `MirrorFrames::Want`), `Load` (its own roll and frame, the
registration's dressing now or later), `Unload`, `CopyLeavesFrame` (out of its own game's frame), `Retry` (`RetryWears`),
`Check` (`CheckRolled`), `Pickpocket` (a carried weapon, not the drawn one). `DW`, `DC`, `DG` are `RolledGear::Make` for
the hands (`RolledGear.h`): the owner's weapon is drawn when the copy carries it or may be given it; else it keeps its
own drawn. Its drawn weapon of its own (`given`) that the owner's no longer wears: before fix `FixKept` kept drawn, and its
slot with it (Make's `kept`: nothing of the owner's given or put on there); with it, put away in its pockets. One not its
own that the owner lacks is taken. Each dressing makes what it then holds of the owner's its own (`Matched`). `MayDress` is `Equipment::MayDressRolled` (`Equipment.cpp:1298-1301`): before the fix it says no in
a frame, and the fallback (`GearPlan::Equip`, nothing in a frame, only what the copy carries out of one) changes nothing,
as the copy carries only its own roll. Fix `FixFrame`: in a frame the copy is dressed in its hands (its weapon; its armor
left as it is), and watched, so the look dresses its armor once it is out.

"At rest": every report sent and taken, every copy loaded, no dressing waiting, and no watched copy a look would dress
again. `SameAtRest`: at rest every copy holds the owner's weapon, but one a player took from it after it was given or
matched (never given back, by design), and one out of a frame carries the owner's armor.

### Left out

Which items a copy's lists can roll (taken as all: `RolledGear::Walk`'s reach), mods, the outfit's mark and the engine
rolling an outfit again (the look's give-up after 6), throwables' counts, death and the corpse's loot (KillLoot), a
change of runner (the new runner's NPC was a dressed copy, so its report is the old one's), companions and settlers
(never dressed to a roll), the owner's NPC carrying more than its drawn weapon, armor of the copy's own (`given` is
modelled for weapons only).

## NpcGear: findings

### 1. A copy in a power armor frame is never dressed: it keeps its own roll's gun (Nexus, 0.28.0)

A report from a 4-player game: an Atom Cat in power armor had a rifle in one player's game and a double-barrel shotgun in
another's. `Equipment::MayDressRolled` says no for an actor in a frame (`!InPowerArmor`, `Equipment.cpp:1300`), and
`GearPlan::Equip` returns nothing in a frame (`GearPlan.h:37-39`), so a copy in a frame at its dressing keeps whatever its
own game rolled. It is never watched (`DressRolled` returns before the watch), and `RolledCheck` says "matches" for a
copy in a frame, so neither the 2 s look nor the rig's `gear` (`match=yes`) ever sees the difference. Three ways in, each
a trace:

- `NpcGear_OwnFrame.cfg` (`SameAtRest`, 4 steps): the copy's own game has it in its own frame as it loads (an Atom Cat at
  the garage), its own roll a shotgun; the owner's report (a rifle) comes and the copy is not dressed.
- `NpcGear_OwnerFrame.cfg` (`SameAtRest`, 5 steps): the owner's NPC is in a frame; our copy loads with its 3D new, so
  the registration's dressing waits (`wearLater`; the 2026-12-04 log in GitHub #805 shows 144,349 item-work waits in one
  evening), `MirrorFrames::Want` puts it in the frame copy meanwhile, and `RetryWears` finds it in a frame. The same
  model finds the owner's NPC drawing another gun in its frame: the copy, already in its frame copy, keeps the first.

Rolls differ between games whenever the copy's game rolled the NPC on its own: a save that visited the place before the
session (or before the session's dice), a cell's reset at another time. The rig's run of 2026-12-04 at the Atom Cats'
garage had fresh rolls in both games, which matched without a dressing, so it showed no difference.

Fixed (no protocol change): a copy in a frame is dressed in what goes in its hands (`GearPlan::InHands`: a weapon's or a
grenade's slot alone; `Equipment::PlanRolled`'s `wearable` and `GearPlan::Equip` in a frame). Its armor is the frame's
and left as it is; it is watched, so once it is out of the frame the 2 s look dresses its armor too.
`NpcGear_FixOwnFrame.cfg`, `NpcGear_FixOwnerFrame.cfg` and `NpcGear_Fixed.cfg` (2 copies, both frames, 2 owner moves, 2
loads each) pass. Rig recipe: `tools/rig/repro/atomcats-gun-swap.sh` (Johnny D., 001164F8, in a T-60 frame at the
Atom Cats' garage, the host's game running him: the host's Johnny D. given guns its lists can roll and made to draw
each; YES when the VM's copy keeps another gun). It found finding 2.

### 2. A gun its first dressing matched keeps the copy's hands for good (rig, 2026-12-05)

The rig ran the recipe above on this fix and the copy never followed: Johnny D.'s copy kept its pipe gun across about 35
guns the host's Johnny D. was given and drew, and `gear` said `match=yes` each time. Both games had rolled the same pipe
gun, so the first dressing changed nothing and made it the copy's own (`RolledGear::Matched` into `givenBook`: a
pickpocketed item is never given back). From then on `Make` read it as the copy's own (`Rollable` says no for what is in
`a_given`) worn in a slot the owner's no longer wears it in, so the slot was `kept`: the owner's new gun, which its lists
could give (`unrolled=-`), was never given or put on, and the plan was empty, so the 2 s look and `gear` said it matched.
The same holds out of a frame, and for an NPC that draws the other gun it carries (out of ammo): the copy held both,
both its own, and never drew the owner's. `NpcGear_Kept.cfg` (`SameAtRest`, 7 steps): the copy loads with the owner's
rifle (matched), the owner's NPC draws a shotgun, and the copy keeps its rifle.

Fixed: a drawn item of the copy's own (`Held::given`) that the owner's NPC no longer wears is taken off, kept in its
pockets (never taken or given), when the owner's wears something there the copy carries or may be given, or nothing
(`Make`; not one with an outfit's mark, which the engine puts back on). `NpcGear_FixKept.cfg` (pickpockets, 2 swaps, 2
loads) and every `Fix` model pass with it. `gear`'s `match=` no longer reads an empty plan alone: it also says no for a
copy that wears otherwise than the owner's NPC with no rule of `Make`'s to explain it (`RolledGear::Unexplain`,
`Equipment::RolledMatch`), so a copy holding another gun is never read as a match again.

| Model | Bounds and switches | Expected | Got | Distinct states | Depth / trace | Time |
| --- | --- | --- | --- | --- | --- | --- |
| `NpcGear_Calm` | 2 copies, no frame, 1 owner swap, 2 loads each, fix `FixKept` | pass | pass | 8,265 | 16 | 2 s |
| `NpcGear_OwnFrame` | 1 copy in its own game's frame, 1 load | violates `SameAtRest` | violates `SameAtRest` | 39 | 4 steps | 1 s |
| `NpcGear_OwnerFrame` | 1 copy, the owner's NPC in a frame, 1 owner move | violates `SameAtRest` | violates `SameAtRest` | 194 | 5 steps | 1 s |
| `NpcGear_FixOwnFrame` | as `OwnFrame`, fixes `FixFrame`, `FixKept` | pass | pass | 46 | 6 | 0 s |
| `NpcGear_FixOwnerFrame` | as `OwnerFrame`, fixes `FixFrame`, `FixKept` | pass | pass | 305 | 9 | 0 s |
| `NpcGear_Fixed` | 2 copies, both frames, 2 owner moves, 2 loads each, fixes `FixFrame`, `FixKept` | pass | pass | 691,993 | 21 | 31 s |
| `NpcGear_Kept` | 1 copy, no frame, 1 owner swap, fix `FixFrame` | violates `SameAtRest` | violates `SameAtRest` | 100 | 7 steps | 1 s |
| `NpcGear_FixKept` | as `Kept`, 2 owner swaps, 2 loads, 1 pickpocket, fixes `FixFrame`, `FixKept` | pass | pass | 631 | 13 | 0 s |

(Times on a local run, 2 workers.)

## FrameLoan: what is modelled

Line numbers in the FrameLoan sections are those of `main` at 3a742d5415.

One power armor frame, made in the owner's game O and shared there as a spawn (`FrameShare::SharesMade`,
`FrameShare.h:199-208`: not while O's player is in it); every other game places a copy of it. A friend presses E on their
copy: their game asks the server (`FrameLoans::Press`, `FrameLoans.cpp:1278-1331`), which passes the ask to O's game alone
when nobody else holds or asks for that frame and the asker has no other (`handleBorrow`, `Server.cpp:4418-4454`). O's game
lends it, "offered", its own player kept out of it (`OnLoanAsked` 1412-1436, `FrameLoan::ChooseLend`, `FrameLoan.h:396-408`;
`RemotePlayers::KeepOutOfFrame`, `RemotePlayers.cpp:3204-3221`); the server grants it to everyone (`handleLend` 4461-4494,
kFrameLent). The borrower's game fills its copy with copies of the kit and lets its player in (`OnFrameLent` 1438-1585);
while they wear it their status names the frame by its spawn id (`FrameLoans::WornSpawnOf` 1204-1209, `Party.cpp:640-690`)
and every other game hides its own of it: O's real frame, the others' copies (`RemotePlayers::UpdateOriginal`,
`RemotePlayers.cpp:965-1075`). Out of it for `EXIT_SETTLE`, the kit copies are gathered and the frame given back
(`Finish` 686-808, `handleReturn` 4500-4546, kFrameReturned to everyone).

A loan also ends with no return (`endLoans`, `Server.cpp:1672-1690`): the borrower or O leaves (`leave` 1761-1807), O's game
lets the frame's spawn go (O's player got in, a load: `handleRelease` 4132-4157, `endLoansOfGoneSpawns` 1692-1694), the
borrower loads a save (5250-5252). A borrower still in the frame then wears on "ownerless" (`OnFrameReturned` 1587-1624;
`Reset` 1861-1892 on its own link failure, with its spawn id let go): the suit and the kit copies go as they get out, and
no return is sent. The time-outs: an ask never answered is given up after `ASK_TIMEOUT` (10 s, `FrameLoan.h:78`), a lend
never got into after `ENTER_TIMEOUT` (60 s), and O's offer never confirmed is forgotten after `LEND_WAIT` (15 s,
`FrameLoans.cpp:118`, 1698-1705), a confirm that comes later still taken while the frame is shared under that spawn
(1450-1471). Saves give back an unworn loan first and keep the copy worn with its LOAN record (`src/main.cpp:660-675`,
`BeforeSave` 1363-1392); a load forgets the loan, and a save made in the frame is cleaned up (`OnGameLoaded` 1821-1859,
`RunCleanup` 1066-1143).

Time is abstract. A player's step (getting in) and a time-out take seconds: with a quick link every word sent before it has
been read by then (`Settled`: the server has read all a welcomed game sent, and each game not on a loading screen has read
all the server sent it; `Session.cpp`'s Poll, 1708, runs before `FrameLoans::Frame`, 2072). With `Slow`, a link or the
server may stall past them. Links are reliable and in order, one each way per game; a game drops and rejoins as in
`EncounterRuns.tla`.

### Variables

| Variable | Meaning | Code |
| --- | --- | --- |
| `sIn`, `cState`, `c2s`, `s2c` | the server has the game welcomed; the game's link; each link's words both ways | `Server.cpp` players; `Session` |
| `spawn`, `nextSid` | the frame's spawn id the server holds (0: none); the next id it grants | `spawns` (`handleSpawn`, `Server.cpp:4344`) |
| `loan` | the server's loan of the frame: none, asked or granted, to whom, under which spawn id | `loans` (`handleBorrow`, `handleLend`) |
| `oShare` | the spawn id O's frame is shared under (-1: reported, no grant yet) | `Spawns` ours; `FrameShare::SharesMade` |
| `oIn` | O's player is in their frame | the engine |
| `oLent` | O's game's loan of it: none, offered (kept out, `LEND_WAIT`), granted | `FrameLoans` `lent` (107-115) |
| `stage`, `bSid`, `ownerless` | a borrower's loan: none, asked, lent (kit in its copy), worn, out (`EXIT_SETTLE`); its spawn id; ended under its player | `FrameLoans` `borrowed` (38-67), `FrameLoan.h:88-94` |
| `kit`, `held` | the lent piece's copy in the borrower's world: none, in its copy, on its player, put somewhere; seen while worn | `borrowed.tags`, `FrameLoan::Hold` |
| `stash`, `forfeit` | copies put somewhere and still there; forfeited tags | `FrameLoan::Forfeit` (`FrameLoan.h:260-270`) |
| `cleanup` | a save made in the frame was loaded: the player is in that copy until sent out | `cleanup` (`RunCleanup` 1066-1143) |
| `know` | the spawn id of the copy a game placed (0: none) | `Spawns::Add` (`Spawns.cpp:2329`), `OnOwners` (2393) |
| `lentTo` | who a game heard the frame is lent to | `FrameLoans` `lentTo` (148) |
| `seen` | a friend's status as a game has it: not in this frame, in a suit of it not named by spawn id, or wearing spawn `s` | `Party.cpp:640-690`, `WornSpawnOf` |
| `loading`, `saved` | on a loading screen; a game's save | the engine; the LOAN record |
| `oHeld` | fix `keeplent`: O's game holds its frame persistent, from the offer until let go | `FrameLoans` `heldFrames` (`UpdateHeld`, `FrameLoan::ChooseHold`) |
| `lostToWalk` | the server ended a granted loan because O's player walked away from the frame (finding 3) | - |
| `nAsks`, `nUses`, `nDrops`, `nLoads`, `nSaves`, `nLoadings`, `nWalks` | bounds | - |

Constants: `Others` (the other games), `Borrowers` (those whose player presses E), `Stashers` (those whose player may put a
lent piece away), `Droppers`, `Loaders`, `Slow`, `Fixes`, and the bounds `MaxAsks`, `MaxUses` (O's player getting into
their frame), `MaxDrops`, `MaxLoads`, `MaxLoadings`, `MaxWalks` (O's player going far enough from their frame that its
cell unloads; 0 in every model but finding 3's).

### Actions

| Action | Code |
| --- | --- |
| `Press` | `KeepOut` -> `Press` (`FrameLoans.cpp:1278-1331`, `FrameLoan::ChoosePress`): kBorrowFrame |
| `AskGiveUp` | `Frame` 1638-1648, `FrameLoan::NextStep` kGiveUp (`ASK_TIMEOUT`): kReturnFrame, ended |
| `GetIn`, `GetOut`, `Return`, `EnterTimeout` | `NextStep` kWorn, kOut, kReturn (`FrameLoan.h:115-139`; `Frame` 1649-1672); `Finish` 686-808 |
| `Stash` | the player puts the lent piece in a chest, a station or a vendor, or uses a core up |
| `Cleanup` | `RunCleanup` 1066-1143 (`SendOut` 1089): a forfeit for a piece not found (1132-1135) |
| `SendOut` | fix `sendout` only; in the code `SendOutOfOwnerless` (`FrameLoan::SendsOut`), and its last resort (`FrameLoan::ForcesOut`, `Equipment::ForceOutOfPowerArmor`) for an exit the engine leaves half done: the model's step is the player out, however many tries that takes |
| `OwnerWalk` | the engine freeing a frame made at runtime with its cell; then NpcSync's `ShareMade` lets its spawn go (`MadeFrameRef` finds nothing). Fix `keeplent`: `FrameLoans`' `UpdateHeld` (`FrameLoan::ChooseHold`, `Equipment::HoldFrame`) |
| `HoldLetGo` | fix `keeplent`: `UpdateHeld` lets the frame go (`ChooseHold` kLetGo: lent no more, nothing waiting, an offer given up `HOLD_AFTER_OFFER` ago, its 3D in) |
| `OwnerShare`, `OwnerUnshare` | NpcSync's frame walk, `SharesMade` (`FrameShare.h:199-208`, `wornHere` 204): kReportSpawn, kReleaseActors |
| `OwnerGetIn`, `OwnerGetOut` | the engine, kept out while lent or offered (`KeepOutOfFrame`, `LentOutTo` at `RemotePlayers.cpp:3215`) or hidden |
| `LendExpire` | `Frame` 1698-1705 (`LEND_WAIT`) |
| `RecvSpawned`, `RecvGone`, `RecvGrant` | `Spawns::Add`, `Spawns::OnOwners` (the copy worn on loan held: `LentToUs`, `Spawns.cpp:1688`) |
| `RecvAsked` | `OnLoanAsked` 1412-1436 |
| `RecvLent` (`OwnerLent`, `BorrowerLent`) | `OnFrameLent` 1438-1585: the late confirm 1450-1471, "told again" 1495-1497, given back 1498-1510 |
| `RecvReturned` | `OnFrameReturned` 1587-1624, `OnReturnedToUs` 962-999 |
| `RecvLeft`, `Status` | `Session.cpp:694` (`RemotePlayers::Remove`); a status several times a second, the latest kept |
| `Save`, `Load` | `src/main.cpp:660-675` (`EndUnwornBeforeSave` 1394-1400, `BeforeSave` 1363-1392); `Session::OnGameLoaded` (`Session.cpp:2213-2230`), `Spawns::OnGameLoaded` (`Spawns.cpp:2918-2971`), `FrameLoans::OnGameLoaded` 1821-1859 |
| `LoadingStart`, `LoadingEnd` | a door: nothing read, no frame run |
| `SrvBorrow`, `SrvLend`, `SrvReturn` | `handleBorrow` (`Server.cpp:4418-4454`), `handleLend` (4461-4494), `handleReturn` (4500-4546, `tellAskOver` 1664-1668) |
| `SrvReport`, `SrvRelease`, `SrvWorld` | `handleSpawn` (4344); `handleRelease` (4132-4157); the world asked for after a load (5250-5252) |
| `SrvHello` | the welcome's spawns (2142-2147) and granted loans (2148-2153) |
| `ServerDrop`, `ClientDrop`, `Rejoin` | `leave` (`Server.cpp:1761-1807`: kPlayerLeft, `releaseAll`, `endLoans`); `Session.cpp:1261-1262` (`FrameLoans::Reset`, then `Spawns::Reset`, `Spawns.cpp:2973-3023`) |

Invariants, at rest (every game in the session, nothing in flight, no loading screen, every status heard, every loan
decided for good: no ask, no offer, nobody lent and not in, nobody just out of it, no clean-up waiting; O's frame shared
when it is not worn): `OneWearerAtRest` (at most one player in a suit of the frame), `FrameOnceAtRest` (every game shows
the frame once: standing, or worn by one player), `LoanHeldAtRest` (a loan the server holds is worn by its borrower, not
ownerless), `HolderAgreeAtRest` (every game agrees who holds it, O's game too), `ShownAgainAtRest` (a frame or copy is
hidden only while its holder wears it) and `KitAtRest` (a kit copy only while worn, and every copy left in a borrower's
world is a forfeit: `FrameLoan.h:260-270`). At every state: `NoLoanLostToWalk` (no granted loan is ended because O's
player walked away from the frame).

### Left out

Two frames, two kit pieces and the core apart (the kit is one piece; conditions and `PutBack`'s repair are not modelled),
the frame's moves to where it was given back (`moves`, `Spawns::GivenBack`), the engine's seating thread (`KeptOutHere`), a
server restart, a third game's own frame at the same spot (`FrameShare::SAME_SPOT`), and the owner leaving for good (the
documented end: their spawn goes with them, and the borrower wears on with nothing to show twice). The owner's player
gets in only from outside a loan; the borrower's whole kit is gathered or forfeit as one.

## FrameLoan: findings

`FrameLoan_Calm.cfg` (two games: the borrower asks twice, O's player uses the frame once, a loading screen in either game),
`FrameLoan_Calm3.cfg` (three games, two borrowers) and `FrameLoan_Save.cfg` (the borrower puts the piece away, saves and
loads, in the frame or out of it) pass every invariant on main (fix `"sendout"`, which the code has now): with a quick
link and no link failure, the loan, the hide and the kit hold. `FrameLoan_Fixed.cfg` (two games, everything at once), `FrameLoan_Fixed3.cfg` (three games) and
`FrameLoan_Sim4.cfg` (four games, simulated) pass with both suggested fixes. Both findings need only two games.

### 1. A suit worn on "ownerless" while its owner is in the session shows the frame twice (reproduced on the rig; fixed)

`FrameLoan_Drop.cfg` (21 steps), `FrameLoan_OwnerDrop.cfg` (24 steps), `FrameLoan_OwnerLoad.cfg` (22 steps), all
`FrameOnceAtRest`; `FrameLoan_Late.cfg` (`Slow`, 21 steps), `OneWearerAtRest`. Ownerless wear is meant for an owner who is
gone: their spawn went with them, so nothing else of the frame is left to show. Four ways reach it with the owner still in
the session:

- The borrower's link fails (`Drop`). O lends its frame to B, whose player gets in. B's link fails: the server notices
  first, tells O that B left and ends the loan (O's frame is no longer hidden, and O's player may get into it again); B's
  game notices, and `Reset` leaves B wearing on, ownerless, with the spawn id let go (`FrameLoans.cpp:1866-1881`). B
  rejoins: the welcome's kSpawned places a fresh copy of the frame in B's world (`LentToUs` no longer holds it: its spawn id
  was let go). B's status names no spawn id now, so O's
  game shows its own frame standing and B's stand-in in a suit beside it; B's game shows its new copy and its player in a
  suit. The frame is shown twice in both games, and O's player can get into theirs (or lend it to a third player) while B
  wears a copy with copies of its kit, until B gets out.
- The owner's link fails (`OwnerDrop`): the server ends the loan as O leaves; O rejoins and shares the frame again under a
  new spawn id, which B's game places beside the suit its player still wears.
- The owner's game loads a save (`OwnerLoad`, the documented end: its spawns are let go): O's frame is shared again after
  the load under a new id, and B's game places that copy beside the suit.
- A slow server (`Late`): O's offer is never confirmed within `LEND_WAIT`, O's player gets into their frame, and the late
  grant goes out before O's release reaches the server; B's game fills its copy and B's player gets in before the loan's
  end arrives. Two players wear one frame.

The kit is not duplicated for good (B's copies go as they get out, and one put away is forfeit), and B's player is told the
owner "left" (`party.frame_owner_left`), which is wrong for all but the last. A link failure while wearing a borrowed frame
is the likely trigger in play: a short Steam outage and an automatic rejoin are enough.

Suggested fix (`"sendout"`, `FrameLoan_FixSendOut.cfg` and `FrameLoan_FixLate.cfg`, both pass): a game whose player wears
an ownerless suit while the owner's player is in the session (after the rejoin's welcome, or at the loan's end when the
owner did not leave) sends its player out of it as the clean-up after a load does (`SendOut`, `FrameLoans.cpp:672`, 1089),
and the suit and the kit copies go as they get out. The message to the player would then say the loan ended rather than
that the owner left.

Reproduced on the rig both ways (the borrower's `net drop`, and the owner's with the roles swapped): after the rejoin the
borrower's game placed the frame's copy again beside its player still in the suit, and the owner's player got into their
frame while the borrower wore its copy. Fixed in the code as `"sendout"`: `FrameLoans::Frame` sends our player out of an
ownerless suit while its owner is in the session (`SendOutOfOwnerless`, `FrameLoan::SendsOut`: worn, ownerless, the owner
known to `RemotePlayers`, our player in it; again every `SEND_OUT_EVERY`, 3 s), copies of friends' frames are kept clear
of them meanwhile as after a load (`KeepsClear`), and the suit and the kit copies go as they get out (`Finish`, no return).
`Reset` keeps the owner's player id (the server gives a player who comes back the same id), so the send-out follows our own
rejoin; the owner's rejoin, their load and the late grant are sent out as the end or their welcome comes. The player is told
the loan is over (`party.frame_loan_over`) as they are sent out, and that the owner left (`FrameLoan::SaysOwnerLeft`) only
when the owner is gone as the server's end comes (the server sends kPlayerLeft before it ends their loans); our own
session's end tells nothing. The models that run the code as it is now have `Fixes = {"sendout"}` (`Calm`, `Calm3`,
`Save`, `Stuck`, and `FixToldAgain` with `toldagain`); `Drop`, `OwnerDrop`, `OwnerLoad` and `Late` keep `Fixes = {}`, the
code as it was, and must still find the finding.

Rig recipe (the borrower's link): the host's player parks a power armor frame of their own with a kit on it, the VM's player
borrows it (E on its copy) and gets in. `net drop` on the VM (the session ends there and rejoins in about 5 s). YES when,
after the rejoin, the VM's log has `the session ended while our player wears player <n>'s frame` and the frame's copy is
placed again (`Spawns:` placing the frame's spawn) while the VM's player is still in the suit, and the host's game shows
its frame standing beside the VM's stand-in in power armor (the host's player can get in: no `party.frame_is_lent`);
NO when the VM's game places no copy until its player is out, or the host's frame stays hidden. The owner's side: the
same with `net drop` on the host's game while the VM's player wears the frame (the hosted server is in that process, so
run the session on the dedicated server for this one), or the host loading a save made with the frame parked; YES when
the VM's player still wears the suit and the VM's game shows a second frame where the host's stands.

### 2. A loan granted after the borrower gave up its ask, and asked again, stays open with nobody in it (hypothesis)

`FrameLoan_Stuck.cfg`, `LoanHeldAtRest`, 24 steps with `"sendout"` (23 before it; `Slow`; finding 1's invariants are
left out of this config, as they were when the borrower was left in an ownerless suit). B asks for O's frame and gets no answer in 10 s (a stalled link or server), so B's
game gives the ask up (kReturnFrame, ended), and B's player presses E again: a second ask. The server reads the first ask,
O lends, and the server grants it (kFrameLent to everyone) before B's give-up reaches it; the give-up then ends that loan
(kFrameReturned, ended, to everyone), and the second ask is passed to O, lent and granted again. B's game takes the first
kFrameLent (it asks for that frame) and its player gets in before the first kFrameReturned arrives; that end makes the
suit ownerless, its spawn id kept. The second kFrameLent names the same spawn while B's stage is worn: "told again" and
ignored (`FrameLoans.cpp:1495-1497`). B's player wears on ownerless (with `"sendout"`, O being here, B's game sends them
out of it) and, as they get out, the suit goes with no return
(an ownerless loan sends none: `Finish` 749). The server and O's game hold the second loan to B: O's player is kept out of
their own frame ("lent to B") and nobody else can borrow it, until B presses E on it again and gives it back, B or O
leaves, or O's game loads.

It needs B's own link (or the server) stalled for seconds twice, around a second press: `FrameLoan_Calm.cfg`, with the
same two asks and O on a loading screen but a quick link, passes. Unlikely in play, but O's frame is kept from O.

Suggested fix (`"toldagain"`, `FrameLoan_FixToldAgain.cfg`, passes): the "told again" branch is for a loan still held;
an ownerless suit holds none, so a kFrameLent for its spawn is given back (kReturnFrame, ended) as one not asked for is
(`borrowed.spawnId == a_lending.spawnId && borrowed.stage != Stage::kNone && !askedFor && !borrowed.ownerless`).

Rig recipe: not practical today. It needs the VM's words to the server held for a few seconds while the server's to
the VM keep coming (suspending a process or cutting the VM's network holds both ways, and the two ends of the first loan
then arrive together). A dev setting that holds the VM's outgoing kReturnFrame for 5 s would do: the host's player goes
through a door (a loading screen of several seconds) as the VM's player presses E on the host's parked frame; the VM's ask
is given up after 10 s and its player presses E again at once; the host's game lends as its loading screen ends; the
VM's player gets in. YES when the server log has `player <VM> returned frame <id> to player <host> (unworn)` after the
first grant and then a second grant, and once the VM's player is out of the suit the host's player is kept out of their
frame (`party.frame_is_lent`); NO otherwise in 10 tries.

### 3. The loan ends when the owner's player walks away from the frame they lent (seen in a session; fixed as `keeplent`)

`FrameLoan_Walk.cfg`, `NoLoanLostToWalk` (main before the fix: `Fixes = {"sendout"}`, a quick link, one ask, one walk).
O lends a frame its game made at runtime (placed with the console, by a script, or left by an encounter: every frame
shared as a spawn is one), B's player gets in, and O's player walks or travels away. The cell the frame stands in unloads,
and the engine frees a reference made at runtime with its cell unless something holds it persistent. NpcSync's frame walk
finds it no more (`MadeFrameRef`), its spawn is let go (kReleaseActors), and the server ends its loan
(`endLoansOfGoneSpawns`): B's player is sent out (`"sendout"`) and the suit goes, while the owner is still in the
session and B walks on beside them. Seen in a 3-player session on 0.29.10 (two frames placed with `placeatme`, both
borrowers sent out as the lender moved on). One held persistent by something else (a quest alias) stayed.

Fix (`"keeplent"`, `FrameLoan_FixKeepLent.cfg`, passes, with every invariant at rest too): O's game holds the frame it
lends persistent from the offer until the loan is over (`FrameLoans`' `UpdateHeld`, `FrameLoan::ChooseHold`,
`Equipment::HoldFrame`, a promotion with the frame's own base as its owner), so its cell unloading frees it no more; it
is let go once the loan is over, no move or put-back waits for it and its 3D is in again. In the model, `OwnerWalk` is
then not taken while O's game holds the frame (`oHeld`: from the offer until `HoldLetGo`; finding 4).

Rig recipe: the host's player places a frame (`player.placeatme` of a frame base) and lends it; the VM's player gets in;
both walk together (or the host fast travels and the VM follows) far enough for the frame's cell to unload. YES (the bug)
when the host's log has `Spawns:` letting the frame's spawn go and the VM's player is sent out
(`party.frame_loan_over`); NO (fixed) when the host's log has `FrameLoans: our frame <id>, lent to player <n>, is held in
memory while it is lent (the engine took the hold ...)` and the loan holds until the VM's player gets out.

### 4. With a stalled link, a grant that comes after the offer was forgotten was not held (hypothesis; closed)

With `keeplent` as first written, O's game forgot an offer the server had not confirmed within `LEND_WAIT` (15 s) and let
the frame go at once; the server granted it late (the late confirm), and O's player walked away before that word reached
O's game: the loan ended as in finding 3 (found by hand, a trace of 7 steps). It needs a link or the server stalled for
15 s. Closed: a frame whose offer is given up stays held `HOLD_AFTER_OFFER` (2 minutes) more (`FrameLoan::ChooseHold`'s
`a_sinceGivenUp`), and the late confirm holds it again for its loan. In the model the hold is `oHeld`, set with the offer
and the late confirm and let go (`HoldLetGo`) only once nothing is offered or lent and nothing is in flight (`Settled`,
whatever `Slow` says: the model has no stall of two minutes). `FrameLoan_KeepLentSlow.cfg` (`Slow`, fix `"keeplent"`)
passes `NoLoanLostToWalk`.

### Seen in reading, left as they are

- `PutBack` compares a return's condition with the one the piece had as it was lent, not its condition now. If a return
  waits in `backs` (the frame's inventory not loaded) and a new kLoanAsked comes in the same frame the inventory loads
  (`Poll` runs before `FrameLoans::Frame`), the second return could raise the owner's piece's condition. Narrow and minor;
  conditions are not modelled.
- (Fixed with finding 1.) The borrower's message on an ownerless end (`party.frame_owner_left`) named the owner as gone in every case, as in
  finding 1.

### Log events needed (FrameLoan)

| Action | Line needed | Logged today |
| --- | --- | --- |
| `ClientDrop` while worn | `FrameLoans: the session ended while our player wears player <n>'s frame <id>` | yes (`FrameLoans.cpp:1874`) |
| `RecvSpawned` of a frame while an ownerless suit is worn | `Spawns: frame <id> of player <n> placed while our player wears an ownerless suit of it` | no |
| `BorrowerLent` told again | `FrameLoans: frame <id> lent to us again; told again` | no (returns without a line: 1495-1497) |
| `SrvReturn` on a granted loan by an ended word | `server: player <n> returned frame <id> to player <m> (unworn)` | yes (`Server.cpp:4542`) |
| `LendExpire` | `FrameLoans: our frame <id> offered to player <n> was never confirmed; ours again` | yes (1703) |

### Replay-testable code (FrameLoan)

`FrameLoan.h` is game-free and unit tested (`ChoosePress`, `ChooseLend`, `NextStep`, `Forfeits`, `ComposeReturn`). What
the model checks is how those decisions meet across games and the server; the "told again" test (`OnFrameLent`'s branch
order) is in `FrameLoans.cpp`, which the tests don't reach: moving that choice into `FrameLoan.h` (a `ChooseLent` from the
stage, the spawn ids, `askedFor` and `ownerless`) would let a test pin fix `toldagain`.

Results (a local run with one TLC worker, `TLC_WORKERS=1 JAVA_OPTS=-Xmx2g`, while the PC was in use, but for the two
marked CI: GitHub's runner, 4 workers; the traces in `traces/` are those runs'; a simulation's count is of the states it
drew):

| Model | Bounds and switches | Expected | Got | Distinct states | Depth / trace | Time |
| --- | --- | --- | --- | --- | --- | --- |
| `FrameLoan_Calm` | main (`sendout`), 2 games, 2 asks, the owner uses the frame once, 1 loading screen | pass | pass | 13,522 | 41 | 5 s |
| `FrameLoan_Calm3` | main (`sendout`), 3 games, 2 borrowers asking once each, the owner uses it once, 1 loading screen | pass | pass | 228,353 | 52 | 36 s |
| `FrameLoan_Save` | main (`sendout`), 2 games, the borrower puts the piece away, saves and loads | pass | pass | 7,040 | 32 | 3 s |
| `FrameLoan_Drop` | the code before `sendout`, 2 games, the borrower's link fails once | violates `FrameOnceAtRest` | violates `FrameOnceAtRest` | 503 | 21 steps | 1 s |
| `FrameLoan_OwnerDrop` | the code before `sendout`, 2 games, the owner's link fails once | violates `FrameOnceAtRest` | violates `FrameOnceAtRest` | 932 | 24 steps | 1 s |
| `FrameLoan_OwnerLoad` | the code before `sendout`, 2 games, the owner's game saves and loads once | violates `FrameOnceAtRest` | violates `FrameOnceAtRest` | 1,632 | 22 steps | 2 s |
| `FrameLoan_Late` | the code before `sendout`, 2 games, `Slow`, the owner uses the frame once | violates `OneWearerAtRest` | violates `OneWearerAtRest` | 3,226 | 21 steps | 2 s |
| `FrameLoan_FixSendOut` | 2 games, either link fails once, the owner loads once and uses the frame once, fix `sendout` | pass | pass | 219,195 | 47 | 16 s |
| `FrameLoan_FixLate` | as `Late`, fix `sendout` | pass | pass | 5,163 | 29 | 2 s |
| `FrameLoan_Stuck` | main (`sendout`), 2 games, `Slow`, 2 asks, 1 loading screen; finding 1's invariants left out | violates `LoanHeldAtRest` | violates `LoanHeldAtRest` | 5,547 | 24 steps | 3 s |
| `FrameLoan_FixToldAgain` | as `Stuck`, fixes `sendout` and `toldagain` | pass | pass | 7,304 | 31 | 4 s |
| `FrameLoan_Fixed` | 2 games, `Slow`, 2 asks, the owner uses the frame once, either link fails once, a load on each side, 1 loading screen, both fixes (CI) | pass | pass | 67,461,260 | 60 | 28 min 41 s |
| `FrameLoan_Fixed3` | 3 games, 2 borrowers asking once each, `Slow`, the owner uses the frame once, the first borrower's link fails once, 1 loading screen, both fixes (CI) | pass | pass | 134,899,992 | 60 | 73 min 37 s |
| `FrameLoan_Sim4` | 4 games, 3 borrowers, `Slow`, 3 asks, 2 link failures, 2 loads, 2 loading screens, both fixes; simulated, 20,000 runs of depth 100 | pass | pass | 1,154,368 checked | 100 | 35 s |
| `FrameLoan_Walk` | main before `keeplent` (`sendout`), 2 games, 1 ask, the owner walks away once | violates `NoLoanLostToWalk` | not run yet (no TLC on the PC that wrote it; CI runs it) | - | - | - |
| `FrameLoan_FixKeepLent` | 2 games, 2 asks, the owner uses the frame once and walks away twice, the borrower may put the piece away, fixes `sendout` and `keeplent` | pass | not run yet (CI) | - | - | - |
| `FrameLoan_KeepLentSlow` | as `Walk`, `Slow`, fixes `sendout` and `keeplent` (the hold kept after an offer given up) | pass | not run yet (CI) | - | - | - |

## WorkshopMoves: what is modelled

`WorkshopMoves.tla` models moving, scrapping and storing pieces at a settlement, 2 to 4 games, on `main` after PR 790
(line numbers in this section are those of `main` at 945f21079b). It complements `Workshop.tla`, which models a friend's
build asked of the host. Two pieces:

- P, a piece the settlement came with: a reference a plugin placed (`Protocol::IsShareableRef`), the same in every game.
  Whoever moves it in workshop mode moves their own reference and reports it (kReportWorkshopItem, placed, under their
  player id: `OnMoved`, `WorkshopSync.cpp:815-826` -> `ReportRef` 556). Every other game moves its own P there when the
  report's turn comes, into the next cell too since PR 790 (`MoveAcross` 1077-1100), or files it until the spot's cell, and
  P's own, is attached there (`EngineWorld::Loaded` 2057, `OwnLoaded` 2104). A scrap or a store is reported the same way and
  takes P out of every world (`TryScrapWorldRef` 1950-2040, filed by cell and by reference until P is in memory). Under the
  shared-workshop rule a friend's scrap of P is asked of the host's game (`AskWorld` 5962-5988, `WorldAccept` 5990), which
  scraps its own and reports that.
- Q, a piece the host built before the session: the host's game moves and scraps it, and the other games show a copy that
  follows its reports (`Follow` in its cell; made again in the next cell, the old copy deleted once its cell is attached:
  the graveyard, 1463, 1494-1510). Under the rule a friend asks the host's game to move Q (`GrabKeyOnCopy` 4936, `AskMove`
  6101-6122, `ServeMove` 7234-7260, one cell only) or to scrap it (`ServeScrap` 6888-6906); the copy stands where the friend
  put it down meanwhile and goes back if the host refuses, or no answer comes in `ANSWER_WAIT` (`AnsweredMove` 5625-5652,
  `SharedMove::StillWhereDropped`).

The server keeps the last move under each key and every scrap of P (`WorkshopStore::Report`, `WorkshopStore.h:81-133`;
since PR 790 one move of P whoever made it, `ForgetOthers` 345), relays each report to everyone but its sender
(`handleWorkshopItem`, `Server.cpp:3561-3640`), and sends a joiner, and a game that loaded a save, everything it keeps but
what is kept under that player's own id (`sendWorkshop` 1453-1468, at the welcome 2241 and after a load 6097). A game's
own move of P is looked at 0.5, 2, 5 and 15 s after its report and reported again if P stands elsewhere
(`WorkshopSettle::Watch::Check`, `WorkshopSettle.h:59-80`; `CheckSettled` 661), whoever put it there.

A game's line of reports (`WorkshopInbox`): a report arrives at the end of the line (`Arrive`, `WorkshopInbox.h:30-34`,
dropping one waiting under its key), its turn comes (`Drain`, 32 a frame or 2 ms; `ApplyNow` 3598 ->
`WorkshopApply::Apply`, `WorkshopApply.h:434-459`), and one that can't be placed waits for its cell; when a cell attaches
(looked at once a second, `Frame` 10530-10566) what waits in it and the cells around it goes to the end of the line again
(`TryPendingNear` 2157, `Waiting::Near`, `WorkshopCells.h:95-109`), then the scraps waiting for one of its references
(`TryPendingScrapsIn` 2166-2186). A report's turn drops what waits under its key, and for a piece of the world what waits
under other keys and is older (`ForgetOlderOf` 416-428: a newer move drops moves, a newer scrap anything); our own move or
scrap drops friends' reports of the piece in line and waiting (`OursNewer` 794-801).

Spots are abstract, each in an exterior cell: o and x in cell 1, y in cell 2 (next to 1), z in cell 3 (next to 2, two
cells from 1; `Layout = "far"`). P stands at o in every save, Q at x in the host's. A game's attached cells change as its
player walks in (`Attach`) or goes through a door (a loading screen: nothing read, every cell detached). Time is abstract:
the settle watch's last look comes once everything sent has been read (15 s with a quick link), or at any moment with
`Slow`, which also lets a move's answer come after `ANSWER_WAIT`. Links are reliable and in order, one each way per game; a
link fails and the game rejoins as in `FrameLoan.tla`. The model applies one report a step: two reports in line one after
the other may be applied in different frames, with a cell look between, only when the line is long (a joiner's or a load's
batch of a big settlement, more than 32 ahead of them).

### Variables

| Variable | Meaning | Code |
| --- | --- | --- |
| `pos` | where each piece stands in each game's world (`gone`: scrapped, or no copy of Q) | the engine; `copies` |
| `grave` | spots of old copies of Q deleted while their cell was not attached | `graveyard` (1463, 1494-1510) |
| `att`, `loading` | the cells attached in each game; on a loading screen | the engine; `NewlyAttachedCells` |
| `queue`, `waiting` | the line of reports; what waits for a cell (its cell, and whether it waits for P's reference too) | `WorkshopInbox::Inbox` (`queue`, `Waiting` with `byCell`, `byRef`) |
| `watch` | the settle watch of P: off, or the spot last reported | `settle` (605), `WorkshopSettle::Watch` |
| `cause`, `loop` | (ghosts) the last friend's report that moved P here was a settle watch's report again; a watch's report again answered one | - |
| `freq` | a friend's move of its copy of Q asked of the host: from, to, whether a report of Q moved the copy since, and whether the host's report of this move came | `movesWaiting` (`AskMove` 6101), `requests` |
| `lostRep` | (fix `resend`) our last report of P that never reached the server | - |
| `goneSince` | (ghost) P was scrapped in this world since its last load | - |
| `sIn`, `cState`, `c2s`, `s2c` | the server has the game welcomed; the game's link; each link's words both ways | `Server.cpp` players; `Session` |
| `bMoves`, `bScraps` | the server's book: the last move under each key, the scraps of P | `WorkshopStore` `built`, `scraps` |
| `srvWord` | (ghost) the server's last word on each piece: a spot, or gone | - |
| `nMoves`, `nScraps`, `nQMoves`, `nAsks`, `nDisc`, `nLoads`, `nLoadings`, `nSettle` | bounds | - |

Constants: `Games`, `H` (the host's game: its link is the hosted server's loopback and never fails), `Joiners` (games that
join later, with a fresh world), `Away` (games whose player starts away from the settlement), `Movers`, `Scrappers`,
`FriendMovers` (one friend at most, who moves its copy of Q under the rule), `Droppers`, `Loaders`, `WithQ`, `HostMovesQ`,
`Shared`, `Layout`, `Slow`, `Fixes`, and the bounds `MaxMoves`, `MaxScraps`, `MaxQMoves`, `MaxAsks`, `MaxDisconnects`,
`MaxLoads`, `MaxLoadings`, `MaxSettles` (the settle watch's reports again, in all).

### Actions

| Action | Code |
| --- | --- |
| `PlayerMove` | `OnMoved` (`WorkshopSync.cpp:815-826`): `ReportRef` 556 -> `Push` 434, `SettleLater` 615, `OursNewer` 794-801 |
| `PlayerScrap`, `PlayerScrapQ` | `OnDestroyed` 828-857 (`ReportRef`, `OursNewer`); under the rule `AskWorld` 5962-5988 (P) and the scrap key's ask (Q) |
| `HostMoveQ` | `OnMoved` on the host's built piece, across a cell's edge too |
| `FriendAsk`, `FriendExpire`, `RecvAns` | `GrabKeyOnCopy` 4936, `GrabLetGo` 6163-6215, `AskMove` 6101-6122; `requests.Expire` 7687-7692; `AnsweredMove` 5625-5652 |
| `HostRecvSReq`, `HostRecvMReq` | `ServeScrap` 6888-6906; `ServeMove` 7234-7260 (`SharedMove::Refusal`: one cell, the piece loaded) |
| `RecvItem`, `RecvWelcome`, `RecvBatch` | kWorkshopItem (`Session.cpp:990-1004` -> `WorkshopSync::Apply` 10655 -> `Inbox::Arrive`); the welcome's and a load's `sendWorkshop` batches |
| `ApplyHead` | `Drain` 10566 -> `ApplyNow` 3598-3611 -> `WorkshopApply::Apply` (`WorkshopApply.h:434-459`), `Place` 263-378, `ForgetOlderOf` 416-428; `EngineWorld` (2052-2152), `MoveAcross` 1077-1100, `TryScrapWorldRef` 1950-2040 |
| `Attach` | `Frame` 10530-10566: `TryPendingNear` 2157, `TryPendingScrapsIn` 2166-2186, the graveyard sweep |
| `WatchLook`, `WatchEnd` | `CheckSettled` 661 -> `WorkshopSettle::Watch::Check` (`WorkshopSettle.h:59-80`), `SettleEngine::Report` 650-659 |
| `LoadingStart`, `LoadingEnd` | a door: nothing read, no frame run |
| `Load` | `OnGameLoaded` 10831-10897 (copies and the graveyard forgotten, `ClearWalk`; the line and the settle watch kept); kRequestWorldState |
| `SrvFrom` (`SrvReport`) | `handleWorkshopItem` (`Server.cpp:3561-3640`, `WorkshopStore::Report`); `handleWorkshopRequest` 3960; `handleWorkshopAnswer` 3991; `handleWorldRequest` 5225-5290 (`sendWorkshop` 6097) |
| `SrvHello`, `SrvIgnore` | the welcome (5292, `sendWorkshop` at 2241); what a game not welcomed sends |
| `ClientDrop`, `ServerDrop`, `Rejoin` | `Session.cpp:1255-1290` -> `WorkshopSync::Reset` 10730-10790 (copies removed, the line cleared, the watch cleared 10752); `leave` (`Server.cpp:1761`); reports made while not welcomed dropped (`TakeOutgoing(false)` 10592, `Session.cpp:2024`) |

Invariants, at rest (every game in the session with a quiet link, nothing in line, no loading screen, every cell of the
settlement attached, no settle watch running, no move of Q waiting for its answer): `SameAtRest` (every game shows each
piece at the same place, or scrapped in all), `LatestAtRest` (and that place is the server's last word on it),
`JoinerGetsLatestAtRest` (the server's book says the same as its last word: what a joiner gets), `NoTwiceAtRest` (no old
copy of Q left once its cell is attached), and always `OneMoveKept` (the book keeps one move of P: `WorkshopStore.h:92-106`),
`ScrapStays` (a scrapped P is not brought back by a move that crossed the scrap: `WorkshopApply.h:407-415`) and
`NoSettleLoop` (no settle watch's report again answers a friend's report again: the watch reports where the game itself
put our piece, `WorkshopSettle.h:12-16`).

### Left out

Wires, power and resources moved with a piece, damage, settlers, a piece held in a friend's hands (`HoldBack`), blueprints
and many pieces at once (`MAX_WATCHED`), the twins of copies a save held, the own-pieces audit (`Workshop.tla`), a friend's
built pieces (they follow the same line and book as Q's copies), interiors, the walk that reports the host's scraps of the
settlement's own pieces before the session, rotation (a spot is a place and an angle), a server restart, and the host
leaving. Positions are discrete: two moves to one spot stand for two moves to places that differ, except where a model
says otherwise (the host's move made for a friend's request puts the copy exactly where the friend put it down).

## WorkshopMoves: findings

`WorkshopMoves_Calm.cfg` (two games: a friend's player moves P once, the host's player scraps it, a loading screen),
`WorkshopMoves_FarCalm.cfg` (a game away from the settlement walks in while P is moved into the next cell twice) and
`WorkshopMoves_Calm3.cfg` (three games under the rule, one a joiner: the host and a friend move Q, a friend's scrap of P
asked of the host, a loading screen; with fix `inline`) pass on main: PR 790's moves across a cell's edge, the book's one
move of P, the copies of Q made again in the next cell with the graveyard, a scrap that crossed a move, and the friend's
move and scrap requests all hold. Every finding needs only two games, but for finding 3's second form (three).
`WorkshopMoves_Fixed.cfg`, `WorkshopMoves_Fixed3.cfg` and `WorkshopMoves_Sim4.cfg` pass with every suggested fix.

### 1. A load keeps the player's own moves and scraps of the settlement's pieces undone in their world (hypothesis)

`WorkshopMoves_Load.cfg`, `SameAtRest`, 12 steps. A friend's player moves a piece the settlement came with (P, from o to
x); the server keeps the move under the friend's id and the host's game moves its P. The friend's player dies and their
game loads a save from before the move: P is back at o in their world. The load asks the server for the session's
building, which comes without anything kept under the friend's own id (`sendWorkshop`, `Server.cpp:1456`: "not what the
player built themselves"), and the own-pieces audit that sends those back (`sendOwnWorkshop` 1475, `WorkshopStore::BuiltBy`)
leaves out pieces of the world (`!Protocol::IsShareableRef`). The friend's world shows P at o, everyone else's at x, until
someone moves it again. A scrap is the same: the friend's world has the scrapped piece standing again. The host's own
moves are kept under the host's id too: a host that loads a save from before its move sees the same.

It needs two games and nothing else: a load after a death is common, and the settlement's own pieces (workbenches, beds,
the car, the chemistry station) are the ones players move first.

Suggested fix (`"ownworld"`, `WorkshopMoves_FixOwnWorld.cfg`, passes with fix `settle` too): `sendWorkshop` sends a piece of
the world kept under the player's own id as well (`PlayerOf(key) == player && !IsShareableRef(ref)` skips; a piece of the
world is one piece, whoever moved it last). With fix `ownworld` alone, `WorkshopMoves_LoadWatch.cfg` (`SameAtRest`, 18
steps) shows the settle watch still running at the load (`OnGameLoaded` doesn't clear it; `Reset` does, 10752): it finds
the loaded P at the save's spot, "elsewhere", and reports that as our move, which then crosses the batch's move. On main
without the fix, that report undoes the player's move for everyone instead (every game agrees, so no invariant here
catches it): a load within 15 s of a move puts the piece back where the save has it, in every world. Fix `settle` (finding
4) clears the watch at a load.

Rig recipe: both games at Sanctuary (`rig.sh join`), the VM's game saves by console (`save wsm-before`), then
`MOVER=vm tools/rig/repro/workshop-crosscell-move.sh` (or any carry of a pre-placed piece within its cell); after it, the
VM loads that save by console (`load wsm-before`, said so in the report). YES when, 10 s after the load, `refinfo <piece>` on the VM
gives the save's place and on the host the carried one (more than 5 units apart); NO when both give the carried place.
The scrap: the same with the VM's player scrapping a pre-placed piece (shared workshop off: the engine's own scrap).

### 2. A move or scrap made while the link is down is never reported (hypothesis)

`WorkshopMoves_Drop.cfg`, `SameAtRest`, 7 steps. A friend's player moves P and the report goes into the link just as it
fails (or the player moves P while their game is out of the session and rejoining: `TakeOutgoing(false)` drops reports
made while not welcomed, `WorkshopSync.cpp:10597`). The game rejoins and gets the welcome's building, which has nothing of
P (or an older move), and nothing sends the move again: P stands where its player put it in their world and elsewhere in
every other, for good (a later load of the friend's own save, with the move in it, keeps it so). A scrap the same way: the
piece is gone in one world, and its materials were given once.

Two games and a link failure (a short Steam outage with an automatic rejoin is enough). `Workshop.tla`'s finding 2 is the
same for a build asked of the host, fixed by PR 789's resend; a move or scrap of the settlement's own pieces is not covered.

Suggested fix (`"resend"`, `WorkshopMoves_FixResend.cfg`, passes): keep the last report of each piece of the world that
did not reach the server (made while not welcomed, or sent into a link that failed: the same `LinkOutbox` the requests
use) and send it after the next welcome, as newer than what the welcome brought (`OursNewer` over the welcome's items).

Fixed in the code (`src/game/WorkshopResend.h`, not run in a game yet), with one difference from the model's fix: a piece
someone else moved or scrapped while the link was down stays theirs, and the friend's follows it.

Rig recipe: the VM's player in workshop mode at Sanctuary, a pre-placed piece in their hands; `net drop` on the VM, and
the player puts the piece down at once (within the 5 s before the rejoin). YES when, after the rejoin's welcome, the host's
`refinfo <piece>` still gives the old place and the VM's the new one; NO when they match.

### 3. An older report retried behind a newer one undoes it (hypothesis)

`WorkshopMoves_Retry.cfg`, `SameAtRest`, 15 steps (two games): a friend's player moves P to x and then back to o. The
host's game is coming back through a door: both reports are in its line, behind a long batch. The first's turn comes while
P's cell is not attached yet, so it waits for that cell; the cell attaches before the second's turn (a cell look between
two frames of the line), and the first goes to the end of the line, behind the second. The second moves P to o and drops
what waits under its key, which is nothing now; then the first moves P to x. The host's game shows P at x, the friend's at
o, and nothing reports it again. `Inbox::Arrive` drops a waiting report under the same key, and `Apply`'s comment rests on
"a report waits only after its turn came, and one arriving later is behind it in line", which a retry breaks.

`WorkshopMoves_Reorder.cfg`, `SameAtRest`, 23 steps (three games: two friends each move P once) is the same across keys:
the first friend's move waits for its cell in the host's game, the second friend's newer move arrives behind it in line,
the cell attaches, and the older move is retried behind the newer one. `ForgetOlderOf` drops older reports of the piece
only when the newer one's turn comes, and the older one is in line by then.

It needs the two reports applied in different frames with a cell look between, which takes a long line ahead of them (a
joiner's batch, or a load's: more than 32 reports a frame), and a cell attaching in that second. A big settlement's batch
after a load is the likely case: the host goes through a door, or loads, as a friend moves a piece twice. The same holds for
a built piece's copies (two moves of Q).

Suggested fixes: `"inline"` (`WorkshopMoves_FixRetry.cfg`, passes): a report whose turn comes is not filed to wait while a
newer one that would drop it is still in line behind it (same key, or for a piece of the world one `ForgetOlderOf` would
take as newer); and `"arrive"` (`WorkshopMoves_FixArrive.cfg`, passes): `Inbox::Arrive` drops what waits of the same piece
of the world under another key and is older, as `ForgetOlderOf` does at the turn. Both are pure `WorkshopInbox` /
`WorkshopApply` changes a unit test can pin (below).

Rig recipe: hard to time by hand. A dev switch that holds the host's `Drain` for 3 s after a load would make it: the host
loads a save at Sanctuary standing just outside P's cell, the VM's player moves a pre-placed piece twice within those
3 s, and the host's player steps into the piece's cell. YES when the host's `refinfo <piece>` ends at the first spot;
NO at the second.

### 4. Two players moving the same piece at once: the settle watches answer each other, and the games can stay apart (hypothesis)

`WorkshopMoves_Cross.cfg`, `NoSettleLoop`, 15 steps; `WorkshopMoves_CrossWait.cfg`, `SameAtRest`, 16 steps;
`WorkshopMoves_CrossStall.cfg` (`Slow`), `SameAtRest`, 11 steps; all two games, with fix `inline` so that TLC finds these.
The host's player moves P to x and the friend's to y within a link's latency of each other. The server keeps y, the last
it read, and relays each to the other game only (no echo). Each game applies the other's move after its own: the host's P
goes to y, the friend's to x, and the games have swapped places. Each game's settle watch then finds its P "elsewhere" (a
friend's move counts) and reports it again as its own move: the host reports y, the friend x, and those cross the same way
and swap the two games again. With a quick link the watches go on answering each other, each report again restarting its
watch, until one watch's look misses the other's report (`Cross`). When the watch is not running as the other's move is
applied, the games stay apart for good: the friend's move had to wait for its cell (the host's player went through a door,
`CrossWait`), or the link stalled past the watch's 15 s (`CrossStall`). The host shows y and the friend x, and the server
says y.

Two games; both players need to move the same pre-placed piece within about the link's latency, which co-op builders at
one settlement do (one carries a workbench as the other nudges it). The watch's loop costs reports and swaps the piece
back and forth on screen.

Suggested fix (`"echo"` and `"settle"`, `WorkshopMoves_FixCross.cfg`, passes with `inline` and `arrive`, `Slow`): the
server relays a report of a piece of the world to its sender too (`broadcast` but not the sender, `Server.cpp:3561-3640`),
so every game applies every move in the server's order and ends where the server's last word is; and the settle watch
takes a friend's applied move of a piece as where it stands now (it watches what the engine does to our player's move, not
what friends do), and is cleared at a load (finding 1). The echo's own move comes back as a report under our key: it waits
and is retried as any other, which is why `arrive` is needed with it.

Rig recipe: both players in workshop mode at Sanctuary looking at the same pre-placed piece (each a few steps from it),
both grab it and put it down at once (`dcfast.sh both` with E pressed in the same frame on each, the drops a few metres
apart). YES when, 20 s later, `refinfo <piece>` gives two places more than 5 units apart, or either log has more than two
`stands somewhere else since it was reported` lines for it (`WorkshopSync.cpp:654`, debug level); NO when both give the
same place and the logs at most one each.

### 5. A piece moved two cells away is never moved in a game that attaches the far cell first (hypothesis)

`WorkshopMoves_Far.cfg`, `SameAtRest`, 9 steps (two games, `Layout = "far"`). The host's player carries P from o (cell 1)
over two cells' edges to z (cell 3) and puts it down. The friend's game is away from the settlement; the report comes in,
the spot's cell 3 is attached but P's own cell 1 isn't, so P can't be moved yet (`OwnLoaded`) and the report waits, filed
under cell 3 only (`WhereOf`: the spot's cell; no reference, unlike a scrap). The friend's player walks in from the far
side: cell 3 is already attached, and when cell 1 attaches, `TryPendingNear` looks at cells 0 to 2 around it, not at 3.
Nothing tries the move again until a cell next to 3 attaches anew: the friend's P stands at o.

Two games; it needs a move over two cells' edges (a big settlement whose build area spans three cells in a row) and the
other player arriving from that far side. Narrow, but it stays until they
leave and come back.

Suggested fix (`"byref"`, `WorkshopMoves_FixByRef.cfg`, passes): a move of a piece of the world that waits because our
reference is not in memory is filed by reference too, as a scrap is (`Wait(..., a_item.refId)`), so `TryPendingScrapsIn`
(which looks at the references of any cell that attaches) tries it again when P's own cell attaches.

Rig recipe: `workshop-crosscell-move.sh` with `PIECE` a pre-placed piece and an `EDGE_X` two cells away (the carry passes
two edges), `AWAY` set to a spot past the far edge for the VM's player, who then walks back to the piece's old cell. YES
when the VM's `refinfo <piece>` still gives the old place 10 s after they reach it; NO when it gives the new one.

### 6. A move of the host's piece whose answer comes after 15 s puts the copy back after the host moved it (hypothesis)

`WorkshopMoves_AskLate.cfg`, `SameAtRest`, 10 steps (two games under the rule, `Slow`). A friend's player moves their copy
of the host's built piece Q (x to o); the request goes to the host's game, which moves Q to o, reports it and answers
"applied". The report reaches the friend's game and puts the copy exactly where the friend put it down; the answer comes
after `ANSWER_WAIT` (15 s), so the request was taken as refused just before: `AnsweredMove` puts the copy back at x, as it
"still stands where our player put it" (`StillWhereDropped`, `WorkshopSync.cpp:5646`), which is also where the host's
applied move put it. The late "applied" finds no request waiting and is dropped. The friend's copy stands at x, the host's
Q at o, until the host moves it again.

Two games and a link slow enough that the host's report arrives just within 15 s and its answer just after (the two are
sent together), so narrow; the friend sees their move undone, and the host's piece is elsewhere.

Suggested fix (`"seen"`, `WorkshopMoves_FixSeen.cfg`, passes with `inline`): a move request remembers that the host's
report of a move made for it (or any report of the piece) came while it waited, and a refusal by time-out leaves such a
copy where it stands. Or a late "applied" answer to a move taken as refused re-applies the host's last report of the piece.

Rig recipe: not practical without a dev switch that delays the VM's reading of kWorkshopAnswer by 16 s while kWorkshopItem
comes through. With it: the VM's player moves a host-built piece in shared workshop mode; YES when the VM's log has
`request <n> ... got no answer in 15 s` and then `put back at`, and the host's `refinfo` gives the new place; NO otherwise.

### Seen in reading, left as they are

- A piece of the world the host moved in its own save before the session is not shared: the host's walk reports only the
  settlement's pieces it scrapped (`QueueWalks` 2691), so a friend's game shows such a piece where its own save has it.
  Not modelled (P starts at o everywhere).
- The settle watch is not cleared at a load (finding 1): on main, a load within 15 s of a move of ours reports the save's
  spot as a new move, for everyone.
- The settle watch compares exact transforms: a friend's move applied to our piece during the watch is taken as ours
  (finding 4).

### Log events needed (WorkshopMoves)

| Action | Line needed | Logged today |
| --- | --- | --- |
| `PlayerMove` | `WorkshopSync: moved <ref> ...` (`LogEvent`, with the place) | yes (`LogEvent("moved")`, 817) |
| `ApplyHead` of a friend's move of a piece of the world | `WorkshopSync: player <n>'s move of <ref> applied at <x y z>` / `filed for cell <c>` | only across cells (1094-1100) |
| `Attach` retry | `WorkshopSync: cell <c> attached: <n> reports in line again` | no |
| `WatchLook` report again | `stands somewhere else since it was reported` | yes, debug level (654); needs `INFO` for a rig run |
| `RecvWelcome`, `RecvBatch` | `WorkshopSync: <n> reports of the session's building in line` | no |
| `FriendExpire` | `request <n> ... got no answer in 15 s: taken as refused` | yes (7688) |
| `RecvAns` late | `WorkshopSync: answer to request <n> (move) came late: <why>` | no |

### Replay-testable code (WorkshopMoves)

`WorkshopInbox.h`, `WorkshopApply.h` (with a stand-in `World`), `WorkshopSettle.h` and `WorkshopStore.h` are game-free and
unit tested. Findings 3's fixes are pure inbox rules a test can pin: a line `[move A1, move A2]` under one key, A1 filed,
`Retry` of A1's cell, then the drain must leave A2 (`inline`); and `Arrive` of a newer move under another key must drop a
waiting older one (`arrive`). Finding 4's watch rule is `Watch::Check` given a friend's applied move (a `Moved` call that
updates `at`), and finding 1's server rule is `sendWorkshop`'s filter (a `WorkshopStore` test over `ForEach` with a piece of
the world under the joiner's key).

Results (a local run, `runall.sh` with 2 workers and `-Xmx4g` on 16 cores; the traces in `traces/` are those runs'; a
simulation's count is of the states it drew):

| Model | Bounds and switches | Expected | Got | Distinct states | Depth / trace | Time |
| --- | --- | --- | --- | --- | --- | --- |
| `WorkshopMoves_Calm` | main, 2 games, a friend moves P once, the host scraps it, 1 loading screen | pass | pass | 1,265 | 14 | 2 s |
| `WorkshopMoves_FarCalm` | 2 games, the friend's game away, the host moves P twice (into the next cell), 1 loading screen, fix `inline` | pass | pass | 2,209 | 15 | 3 s |
| `WorkshopMoves_Calm3` | 3 games under the rule, a joiner, the host and a friend move Q, a friend's scrap of P asked, 1 loading screen, fix `inline` | pass | pass | 368,264 | 32 | 18 s |
| `WorkshopMoves_Load` | main, 2 games, a friend moves P once and loads | violates `SameAtRest` | violates `SameAtRest` | 298 | 12 steps | 2 s |
| `WorkshopMoves_LoadWatch` | as `Load`, fixes `ownworld` and `inline` | violates `SameAtRest` | violates `SameAtRest` | 456 | 18 steps | 2 s |
| `WorkshopMoves_FixOwnWorld` | 2 games, either loads, a friend moves and scraps P, fixes `ownworld`, `settle`, `inline` | pass | pass | 1,533 | 16 | 2 s |
| `WorkshopMoves_Drop` | main, 2 games, a friend moves P once, its link fails once | violates `SameAtRest` | violates `SameAtRest` | 88 | 7 steps | 2 s |
| `WorkshopMoves_FixResend` | as `Drop` with a scrap too, fix `resend` | pass | pass | 320 | 12 | 2 s |
| `WorkshopMoves_Retry` | main, 2 games, a friend moves P twice, 1 loading screen | violates `SameAtRest` | violates `SameAtRest` | 986 | 15 steps | 2 s |
| `WorkshopMoves_FixRetry` | as `Retry`, fix `inline` | pass | pass | 894 | 14 | 2 s |
| `WorkshopMoves_Reorder` | 3 games, two friends move P once each, 1 loading screen, fixes `inline`, `echo`, `settle` | violates `SameAtRest` | violates `SameAtRest` | 160,019 | 23 steps | 10 s |
| `WorkshopMoves_FixArrive` | as `Reorder`, fix `arrive` too | pass | pass | 138,618 | 22 | 9 s |
| `WorkshopMoves_Cross` | 2 games, both move P, 1 loading screen, fix `inline` | violates `NoSettleLoop` | violates `NoSettleLoop` | 6,417 | 15 steps | 3 s |
| `WorkshopMoves_CrossWait` | as `Cross`, without `NoSettleLoop` | violates `SameAtRest` | violates `SameAtRest` | 7,378 | 16 steps | 3 s |
| `WorkshopMoves_CrossStall` | 2 games, both move P, `Slow`, fix `inline` | violates `SameAtRest` | violates `SameAtRest` | 769 | 11 steps | 3 s |
| `WorkshopMoves_FixCross` | as `Cross` with `Slow`, fixes `echo`, `settle`, `inline`, `arrive` | pass | pass | 33,454 | 18 | 4 s |
| `WorkshopMoves_Far` | main, 2 games, `Layout = "far"`, the friend's game away, the host moves P two cells | violates `SameAtRest` | violates `SameAtRest` | 151 | 9 steps | 2 s |
| `WorkshopMoves_FixByRef` | as `Far` with two moves and 1 loading screen, fixes `byref`, `inline` | pass | pass | 14,717 | 17 | 4 s |
| `WorkshopMoves_AskLate` | main, 2 games under the rule, a friend's move of Q asked, `Slow` | violates `SameAtRest` | violates `SameAtRest` | 25 | 10 steps | 2 s |
| `WorkshopMoves_FixSeen` | as `AskLate` with the host moving Q and a friend's scrap of Q asked, 1 loading screen, fixes `seen`, `inline` | pass | pass | 30,932 | 23 | 3 s |
| `WorkshopMoves_Fixed` | 2 games, both move P (2 moves), the friend's link fails once and its game loads once, `Slow`, 1 loading screen, every fix | pass | pass | 1,130,982 | 27 | 47 s |
| `WorkshopMoves_Fixed3` | 3 games, a joiner, two friends move P (2 moves), the host scraps it, 1 loading screen, every fix | pass | pass | 4,323,964 | 33 | 3 min 14 s |
| `WorkshopMoves_Sim4` | 4 games, a joiner, the rule, `Layout = "far"`, `Slow`, 3 moves of P, a scrap asked, the host moves Q and a friend asks to, 2 link failures, a load, 2 loading screens, every fix; simulated, 20,000 runs of depth 100 | pass | pass | 2,759,899 drawn | 100 | 36 s |

The whole spec takes about 6 minutes this way.

## SharedStorage: what is modelled

`SharedStorage.tla` models shared storage (the "shared storage" rule), 2 to 4 games, on `main` at 5d01b8fdc9 (the line
numbers in this section are that commit's). One container C at the host's home, claimed by the host's game (the session
file's owner table), holds N of one item the session shares; every move is one item.

- The host's world holds the true copy. Its game lists what C holds when its scan finds C unlisted (kReportStorage,
  `Storage.cpp:870-914`; `asOf` is the first numbered change its world lacks, `LootSync::Listing`), and applies friends'
  numbered moves in order (`LootSync::TryApply`, `LootSync.h:975-1073`). A take that finds C holding less is a shortfall:
  what C had goes, the rest is reported (`LootSync.h:1055-1059` -> `Storage::Short`, `Storage.cpp:1451-1460`:
  kReportStorageShort, and C unlisted, so the scan lists it again). The host's player's own moves at C are in its world at
  once and reported like any container change; the server numbers them without a check.
- The server keeps a book of C (`StorageBook`): what the listing said, with the friends' changes numbered since `asOf` on
  top (`List`, `StorageBook.h:107-150`), moved by every numbered change (`Numbered` 323-330 -> `Move` 612-631, which never
  takes below 0), and C's viewers. A friend's move is checked (`Check` 276-318): refused `closed` while the book is stale or
  the friend's moves wait for a settle, `notviewing` without a view of C, `notheld` when a take is more than the book
  holds; otherwise numbered and sent to every game (`takeContainerChange`, `Server.cpp:2824-2985`). Past the refusals'
  budget a refusal is not sent at all (2851-2858). A shortfall corrects the take's log entry to what C had and sends the
  taker a kShort refusal, or logs "they keep it" when the taker is away (`handleStorageShort` 3183-3210). The host's load
  (kRequestWorldState) makes the book stale and closes every view (`handleWorldRequest` 5225-5250); its next listing makes
  it fresh again.
- A friend's game shows the book in its copy of C while its menu is open: its own things set aside, the view asked
  (`Client::Open`, `StorageView.h:1020-1040`; `OpenView` 1630-1649), the contents shown with its moves on their way on top
  (`Side::Contents` 475-493), friends' and the host's numbered changes applied to the copy from the contents' number on
  (`LootSync::SkipStorage`, `LootSync.h:926-940`; `a_world.Apply` 1071-1073, the engine's removeitem: never below 0). Its
  player's takes and puts there are reported and kept as flights until they come back numbered (`Side::Own` 517-560) or
  refused (`Side::Refused` 564-601: `Back` 740-744 undoes the move in the player and the copy and asks for the view
  again). A kShort refusal takes back what C never had, if `Side::numbered` has the take (576-588); what the player no
  longer has is counted (`Client::Apply`, 1601-1611: `usedUp`).
- A friend's save keeps its flights and the numbered moves its world lacks (the co-save record, `Storage.cpp:1130-1151`);
  a load restores them (`Side::OnLoad` 262-283), asks for the world state, and settles: the session's numbered moves of
  theirs the loaded world lacks are undone in the true copy, those it has again are done again (`StorageBook::Settle`
  352-392: a take done again takes no more than the book holds), and the flights go through late at the container they
  viewed last, whatever the book holds (`handleStorageSettle`, `Server.cpp:3220-3320`; `Check` with `a_late`). A link
  failure ends the views; the rejoin's world state brings the numbered changes missed, then the same settle (`handleHello`
  1837-2101; `Side::OnWelcome` 223-243, `CaughtUp` 301-322).

Links are reliable and in order, one each way per game; the host's link never fails (it is the hosted server's own). A
link failure loses what is on it both ways.

### Variables

| Variable | Meaning | Code |
| --- | --- | --- |
| `hc`, `hinv` | what C holds in the host's world (the true copy); the host's player's inventory | the engine |
| `hNext`, `hListed`, `hAsking`, `hSave` | the host's ledger's next number; C listed since its world loaded; the world state asked after a load; its save | `ContainerLedger`, `Side::listed`, `Receiver` |
| `fr[g].inv`, `.own`, `.copy` | a friend's player's inventory; their own stash in their copy of C (set aside while it shows the true copy); what the copy shows | the engine, `asides` |
| `fr[g].vopen`, `.vfrom`, `.tc` | the view: open, the first numbered change its contents lack; (fix `recount`) the true copy's count from the contents on | `Side::View` |
| `fr[g].flights`, `.reports` | moves on their way (their world, and whether they were restored from a save or wait for the settle); the ledger's reports | `Side::flights`, `Receiver::reports` |
| `fr[g].numbered`, `.lacks`, `.lacksFrom` | their numbered takes (for a kShort); their numbered moves their world lacks | `Side::numbered`, `lacks`, `lacksFrom` |
| `fr[g].settling`, `.asked`, `.next`, `.conn`, `.wld`, `.save` | the settle owed; requests made on this connection; the ledger's next number; in, joining or out; the world (a load makes another); the save with its co-save record | `Side`, `LootSync::Asked`, `ContainerLedger` |
| `fr[g].lost`, `fr[g].used` | (ghosts) a refusal of a move made in this world never undone; what a take back found the player no longer had | `Client::Apply`'s `usedUp` |
| `log`, `fresh`, `held`, `viewers`, `lastViewed` | the session's numbered changes at C; the book's listing fresh; what the book holds; C's viewers; friends whose last view was C (their late moves go through there) | `containerChanges`, `StorageBook::Entry` |
| `rev`, `shorts`, `settled`, `wAsked`, `sIn` | numbered moves a settle undid; shortfalls answered; settled since the last load or rejoin; world states asked; welcomed | `StorageBook` reversals, `storageSettled`, `worldAsked` |
| `logged` | (ghost) items the server logs it could not take back: a shortfall of an away taker, what a settle found C lacked | the server's log lines |

### Actions

| Action | Code |
| --- | --- |
| `HostMove` | the host's player takes from or puts into C: in its world at once, reported (kKeeper: always numbered) |
| `HostList` | `Storage.cpp:870-914`, `LootSync::Listing` (none while the ledger asks for a world state) |
| `HostRecv` | `LootSync::TryApply` (`LootSync.h:975-1073`), the shortfall (1055-1059 -> `Storage::Short`, `Storage.cpp:1451-1460`) |
| `HostSave`, `HostLoad` | the host's save and load: C and the player as saved, the world state asked, C listed again after it (`Side::UnlistAll`) |
| `FOpen`, `FClose` | `Client::Open` (`StorageView.h:1020-1040`), `OpenView` (1630-1649), `EndView` (1662-1684) |
| `FMove` | `LootSync.h:330-345`, `Client::Reporting` -> `Side::Reported`, `Receiver::Reported` |
| `FRecv` | `Client::OnWelcome`, `Side::OnWelcome` (223-243); a numbered change (`OwnStorage`, `LootSync.h:645-654`; `Side::Own` 517-560; `SkipStorage` 926-940); `Side::Contents` (475-493); a closed view; `Client::OnRefused` (1114-1156) with `Side::Refused` (564-601), `Back` (740-744), `Unflown` (606-613), `Client::Apply` (1579-1627); `Side::CaughtUp` (301-322) |
| `FSave`, `FLoad` | `Client::BeforeSaveOrLoad`, the co-save record (`Storage.cpp:1130-1151`), `Side::OnLoad` (262-283) |
| `FDisconnect`, `FRejoin` | `Client::OnDisconnected` (903-911), `Side::OnDisconnected` (247-257); the server's `onLeave` (`StorageBook::Left`); `kHello` |
| `SrvRecv` | `takeContainerChange` (`Server.cpp:2824-2985`) with `StorageBook::Check` (276-318) and `Numbered` (323-330); `handleReportStorage` (3015-3080) with `List` (107-150); `handleViewStorage` (3144-3180) with `Open` (467-490); `handleStorageShort` (3183-3210) with `Short` (445-462); `handleStorageSettle` (3220-3320) with `Settle` (352-392); `handleWorldRequest` (5225-5250); `handleHello` (1837-2101) |

The invariants: `NoDupeAtRest` and `NoLossAtRest` (at rest, the item's count over the true copy, the players'
inventories and the friends' own stashes is N); `NoUncountedDupeAtRest` (more than N only by what the code counts: a take
back that found the player without the item, `usedUp`, and what the server logs it couldn't take back); `ViewsAgreeAtRest`
(the book is fresh and holds what the true copy does, and every open view is the book's and shows it); `RefusedUndone` (a
refused move made in the world a game has now is undone there). At rest: nothing on any link, every game welcomed, caught
up and settled, every move answered, C listed.

### Left out

One container and one item kind; each move is one item (two moves of one sign look alike to the code that matches
answers to moves, as here). C is claimed from the start (no claim, give-back or `BeforeClaim`); no budgets or shares
other than the refusal not sent past its budget; no workbench, builds or supply lines (their stash payments and asides);
no other container's moves (`Unflown` is in, for a refused move the view had ended for). The host's game never leaves and
the server never restarts (`JoinSync.tla` has the restart). A container is always reachable and stocked. A friend's save
can come at any moment it is not joining; a link failure is noticed by both ends at once. The model has no view ids: the
code has none either (see "Seen in reading").

## SharedStorage: findings

`SharedStorage_Calm.cfg` (two games, the host's player and a friend take and put, C holds two), `SharedStorage_Calm3.cfg`
(three games: two friends and the host's player), `SharedStorage_Load.cfg` (a friend saves twice and loads) and
`SharedStorage_Rejoin.cfg` (a friend saves, loads and loses their link) pass on main: the book's checks, the views, the
flights, the settle of a load and the late moves after it hold. Nothing is lost (`NoLossAtRest`, `RefusedUndone`) but in
finding 6, which needs the host's game to load twice faster than its own server answers. The findings all need C down to
its last item. Finding 1 needs two games (the host's player and a
friend) or three; the others two. `SharedStorage_FixClamps.cfg`, `SharedStorage_FixedKeeper.cfg` (the host's load),
`SharedStorage_Fixed3.cfg` (two friends, one loads), `SharedStorage_FixedDrop3.cfg` (two friends, one's link fails, a
refusal not sent) and `SharedStorage_Sim4.cfg` (four games, simulated, without the host's loads) pass with fixes `recount`
and `signed`.

The code has a fix for findings 1 to 5 and 7 now, each modelled first: the switches `takeout` and `bookback` (1), `refresh`
(2), `relist` (3), `resend` (4), `loaded` (5), `ownonly` and `unpay` (7). For each a model passes with all of them on, and a
model with that one off (`SharedStorage_No...`) still finds the fault. The models named in the findings below are the code
as it was before. `SharedStorage_FaultsKeeper.cfg` (the host's load), `SharedStorage_FaultsDropLoad.cfg` (a link failure and a
load) and `SharedStorage_FaultsMixed.cfg` (two friends and the host's player, everything at once, simulated) run them all
together. `recount` and `signed` stay suggestions: 2 and 3 were fixed in a smaller way. Finding 6 has no fix.

### 1. A take refused after its player put the item back keeps a copy (hypothesis)

`SharedStorage_Race.cfg`, `NoDupeAtRest`, 22 steps (three games); `SharedStorage_RaceHost.cfg`, 17 steps (two games).
C holds the last one. A friend takes it from their copy, and another friend (or the host's player) takes it in the same
moment; the other's take is numbered first. Before the refusal of their take comes (`notheld`), the friend puts the
item back into C: the put is numbered (the book holds 0, a put needs nothing). The refusal then takes back the item from
the friend's player, who no longer has it: `Client::Apply` takes what there is and counts the rest in `usedUp`
(`StorageView.h:1601-1611`). The friend has nothing, the other player has the item, and C has the friend's put: two of
it. `SharedStorage_RaceCounted.cfg` (`NoUncountedDupeAtRest`, three games with the host's player, passes) shows that the
code counts every such dupe in `usedUp`, and nothing else gets past.

The window is one round trip (the friend's take and put both sent before the refusal comes back); a player who moves
things in and out quickly can do it, and two players at one chest is the case shared storage is for. One item each time.

Suggested fix (not modelled): a take back that finds the player short of an item they put into C since the take was
reported takes it out of C instead, as a take of ours (what `LootSync::TryApply` already does for a reordered take,
`LootSync.h:1043-1050`); or the friend's game holds a put of an item while a take of it at that container is unanswered.

Fixed: a take back that finds the player short takes what they put into C since that take out of C again, as a take of theirs
(`Client::TakeOutAgain`, `outAgain=`), and a shortfall gives the missing count back to the book at once
(`StorageBook::Short`), since the take out needs the book to hold it. `SharedStorage_PutBack.cfg` (three games) and
`SharedStorage_PutBackHost.cfg` (two) pass; `NoTakeout` and `NoBookBack` violate `NoDupeAtRest`.

Rig recipe (two games): C a chest at the host's home with one item of a kind nobody holds; both players at it, the VM's
menu open on it. In the same moment (a scripted key on each machine), the host's player takes the item and the VM's
player takes and puts it back at once (within 100 ms). YES when afterwards C holds one, the host's player has one, and the
VM's log shows `usedUp` 1; NO when only one exists.

### 2. A friend's copy that its own unanswered take emptied doesn't take another's change (hypothesis)

`SharedStorage_CopyClamp.cfg`, `ViewsAgreeAtRest`, 16 steps (two games, fix `signed` on so finding 3 doesn't come first).
C holds the last one. The host's player takes it and puts it back; meanwhile a friend takes it from their copy (their
copy shows 0). The host's take reaches the friend's copy: the engine takes nothing (there is nothing; `LootSync.h:1071`),
then the host's put adds one. The friend's take is numbered (the book had one) and the host's world gives it the item:
C holds 0, the friend's copy shows 1. A take of that one is refused (`notheld`) and undone; the menu shows it until it is
opened again.

Cosmetic, two games. Suggested fix (`"recount"`, `SharedStorage_FixClamps.cfg`): the view keeps the true copy's count
from its contents on (`Side::Contents` already has it) and moves it with every numbered change; after each change and
answer the copy is set to that count with the moves on their way on top, as `Side::Contents` does.

Fixed, smaller: when another's take finds the copy holding less than taken, the view's contents are asked for again
(`Client::CopyShort`, `copyShorts=`). `SharedStorage_Clamp2.cfg` passes, `NoRefresh` violates `ViewsAgreeAtRest`.

Rig recipe: as finding 1, the host's player takes the item and puts it back at once while the VM's player takes it.
YES when the VM's menu shows one in C while the host's world has none (`refinfo`/`getitemcount` on the host's chest).

### 3. The keeper's own take numbered after a friend's leaves the book holding what C doesn't (hypothesis)

`SharedStorage_BookClamp.cfg`, `ViewsAgreeAtRest`, 16 steps (two games, fix `recount` on). C holds the last one. The
host's player takes it and puts it back; a friend takes it, and their take is numbered first. The book takes the
friend's take (0), then the host's take, which finds nothing (`StorageBook::Move`, `StorageBook.h:626`: never below 0;
`Server.cpp:2965` logs it), then the host's put (1). In the host's world the take and the put came before the friend's
take: C holds 0. The book holds 1, and every view shows 1, until C is listed again, which only a shortfall or a load makes
happen (`Side::Unlist` is called only by `Storage::Short`, `Storage.cpp:1456`; the comment at `StorageView.h:692`
mentions "our own menu closed", which nothing does). A friend's take of the phantom item is numbered and then taken back
by the shortfall it makes.

Low (an item shown and taken back), two games. Suggested fix (`"signed"`, `SharedStorage_FixClamps.cfg`): the book's
count may go below 0 (a take counted whole), a shortfall gives the missing count back to the book (`StorageBook::Short`),
and a view's contents carry the count as it is. A smaller fix: unlist C when the keeper's own menu on it closes, as the
comment says, so the scan lists it again.

Fixed, neither way: the host's game lists C again two seconds after its own player last put something into it
(`Side::OwnPut`). A count below 0 would stay wrong after a change nothing reports (a script's), and the menu of a build that
pays from the stash isn't C's. `SharedStorage_Clamp.cfg` passes, `NoRelist` violates `ViewsAgreeAtRest`.

### 4. A shortfall's refusal lost with the link is never sent again (hypothesis)

`SharedStorage_DropShort.cfg`, `NoUncountedDupeAtRest`, 21 steps (two games, fixes on). C holds the last one; the host's
player takes it, and a friend takes it in the same moment: the friend's take is numbered first (the host's take is on
its way), and the host's world finds C empty: a shortfall. The server corrects the take's log entry to 0 and sends the
friend's game a kShort refusal (`handleStorageShort`, `Server.cpp:3197-3209`), which is lost as the friend's link
fails. The rejoin's catch-up starts after the take (the friend's game had it), and the entry says 0 now anyway: nothing
sends the refusal again. The friend keeps the item and the host's player has it too; the server's log says "their game
is asked to give it back".

Low: a shortfall and a link failure within one round trip. Suggested fix (not modelled): the server keeps a kShort
refusal until the taker's game answers it, and sends it again after their rejoin's welcome.

Fixed: the server remembers the shortfalls it told of and tells them again after each world state that begins past the take
(`StorageBook::ShortsOf`). It remembers them while it runs: a restart of the server between the two still loses one.
`SharedStorage_Resent.cfg` passes, `NoResend` violates `NoUncountedDupeAtRest`.

Rig recipe: as finding 1 without the put back, `net drop` on the VM just as both take. YES when after the rejoin both
players have the item and the server's log has "asked to give it back" for change N with no `shortTakes` on the VM.

### 5. A load between a shortfall and its refusal keeps the item (hypothesis)

`SharedStorage_LoadShort.cfg`, `NoUncountedDupeAtRest`, 23 steps (two games, fixes on). As finding 4, but the friend's
game saves just after their take is numbered and loads that save before the kShort refusal comes. `Side::OnLoad` clears
`numbered` (`StorageView.h:268`), so the refusal finds no take to match and is dropped (`Side::Refused` 576-580:
`unmatched`). The loaded world has the item (the take came before the save), and the settle has nothing to undo. The same
when the refusal comes between the save and the load: the load gives back the item the refusal took.

Low: a save and a load within a round trip of a shortfall (a quicksave and quickload, or a death). Suggested fix (not
modelled): the co-save record keeps the shortfalls given back, and the settle after a load asks the server for the
player's shortfalls below the save's number that the loaded world has not given back.

Fixed: a shortfall told again of a take from before the loaded save is given back once in that world, and the co-save record
notes which were (`Side::GaveBack`). `SharedStorage_Loaded.cfg` passes, `NoLoaded` violates `NoUncountedDupeAtRest`.

Rig recipe: as finding 4, the VM quicksaves (F5) and quickloads (F9) at once instead of the link drop.

### 6. The host's game loading twice in quick succession loses the item a friend took (hypothesis, hardly reachable)

`SharedStorage_KeeperTwice.cfg`, `NoLossAtRest`, 25 steps (two games, fixes on; first found by `SharedStorage_Sim4` with
the host's loads in). The host's game loads a save (C holds the last one) and asks for what its world lacks; its player
takes the item; a friend's take of it is numbered, and the host's world finds C empty: a shortfall. The host's game loads
the save again before the server has answered the first load. The first load's world state then reaches the second
world, which holds the item: the friend's take goes in whole (C empty). The server takes the shortfall (sent from the
world before) as it is, corrects the take to 0 and takes the item back from the friend (`handleStorageShort`), and the
second load's world state skips the take, which the ledger has had already. The friend gave back an item the true copy
never got: one is gone.

The host's server is on the host's own machine and answers within milliseconds, while a load takes seconds, so this is
hardly reachable. Suggested fix (not modelled): the keeper's ledger takes no world state that answers an earlier request
than its last (the server already counts them for kStorageCaughtUp), or a shortfall carries the keeper's load count and
the server drops one sent before the keeper's last load. No rig recipe: the window is the host's server's reply time.

### 7. A shortfall that comes after its taker loaded a save from before the take (hypothesis)

Two games, C holds the last one. A friend saves, takes it, and loads that save; the host's player took it first in the host's
world. The settle undoes the friend's take in C (one put in by nobody), and then the shortfall of that take comes. The
friend's loaded world never made the take, but their game knew it by its number from the catch-up, and took the item back all
the same: one of the same kind they had come by since was gone. Without one, C kept what the undoing put in: one too many.

Fixed: only a take the player's world has is kept for a shortfall (`Side::Own`), and the server takes what C never gave
out of it again, as a change by nobody, no more than the book holds; doing the take again after another load takes that much
less (`StorageBook::Unpay`). `SharedStorage_Loaded.cfg` and `SharedStorage_LoadedOwn.cfg` (C holds two) pass; `NoOwnOnly`
violates `NoLossAtRest`, `NoUnpay` violates `NoUncountedDupeAtRest`. Left: when another friend has taken the item out of C
meanwhile, it stays with them, and the server logs it.

Rig recipe: C with one item. The VM saves; both take the item at once; the VM loads that save at once. YES when afterwards C
or the VM's player has one too many or, the VM's player holding one of their own before, one too few.

### Seen in reading, left as they are

- A view's answer (contents or a close) has no view id: an answer to a menu opened earlier closes, or is taken for, a
  later view. The menu closes unexpectedly; the server may keep a viewer that has no menu (nothing comes of it: no move
  is sent without a view). `ViewsAgreeAtRest` leaves the server's viewers out for this.
- A friend's load that restores a take refused after the save sends it again late, and a late move goes through whatever
  the book holds; the shortfall it makes takes it back (finding 5 aside).
- A take done again by a settle takes no more than the book holds; the rest is logged (`logged` in the model, counted in
  `NoUncountedDupeAtRest`).

### Log events needed (SharedStorage)

| Action | Line needed | Logged today |
| --- | --- | --- |
| `FRecv` of a kShort | `Storage: change <n>'s shortfall of <k> taken back (<m> no longer had)` / `unmatched` | counts only (`shortTakes`, `unmatched`, `usedUp`) |
| `FRecv` of a refusal | `Storage: <take/put> of <k> refused (<reason>), undone (<m> no longer had)` | counts only |
| `SrvRecv` `notheld` | `server: player <n>'s take of <k> from storage <c> refused: the book holds <h>` | no |
| `SrvRecv` short | `server: player <n> took ... that held less (change #<i>)` | yes (`Server.cpp:3203-3208`) |
| `SrvRecv` the keeper's take short in the book | `server: storage <c> held less of <item> than player <n> took` | yes (2968) |
| `FLoad` | `Storage: load: <n> moves on their way, <m> numbered dropped` | no |

### Replay-testable code (SharedStorage)

`StorageBook.h` is game-free and unit tested (`tests/StorageBookTests.cpp`), and `StorageView.h`'s `Side` and `Client`
run with a stand-in engine in tests. No generator spec and no replay vectors this time: the model's server is mostly
`Server.cpp`'s glue around the book (the log entry's correction, who is sent what, the refusals' budget), so vectors
replayed through `StorageBook` alone would test little the existing unit tests don't. Findings 1, 4 and 5 are game-side
rules a `StorageView` test can pin: a take refused after a put of the same item (`Client::Apply` must not leave two),
a kShort after `OnLoad`; findings 2 and 3 are `Side`/`StorageBook` count rules (`Move` below 0, `Short` giving back).

Results (a local run, `runall.sh` with 2 workers and `-Xmx2g`; the traces in `traces/` are those runs'; a simulation's
count is of the states it drew):

| Model | Bounds and switches | Expected | Got | Distinct states | Depth / trace | Time |
| --- | --- | --- | --- | --- | --- | --- |
| `SharedStorage_Calm` | main, 2 games, C holds 2, 3 moves (the host's player's too) | pass | pass | 28,322 | 27 | 3 s |
| `SharedStorage_Calm3` | main, 3 games (two friends and the host's player), C holds 2, 2 moves | pass | pass | 57,788 | 21 | 4 s |
| `SharedStorage_Load` | main, 2 games, C holds 2, 3 moves, the friend saves twice and loads once | pass | pass | 87,820 | 34 | 6 s |
| `SharedStorage_Rejoin` | main, 2 games, 2 moves, the friend saves and loads once and its link fails once | pass | pass | 31,273 | 31 | 3 s |
| `SharedStorage_Race` | main, 3 games, two friends, C holds 1, 3 moves | violates `NoDupeAtRest` | violates `NoDupeAtRest` | 32,094 | 22 steps | 3 s |
| `SharedStorage_RaceHost` | 2 games with the host's player, C holds 1, 3 moves, fixes `recount`, `signed` | violates `NoDupeAtRest` | violates `NoDupeAtRest` | 10,976 | 17 steps | 2 s |
| `SharedStorage_RaceCounted` | 3 games, two friends and the host's player, C holds 1, 3 moves, `NoUncountedDupeAtRest`, both fixes | pass | pass | 950,622 | 31 | 30 s |
| `SharedStorage_CopyClamp` | 2 games with the host's player, C holds 1, 3 moves, fix `signed` | violates `ViewsAgreeAtRest` | violates `ViewsAgreeAtRest` | 7,729 | 16 steps | 2 s |
| `SharedStorage_BookClamp` | as `CopyClamp`, fix `recount` | violates `ViewsAgreeAtRest` | violates `ViewsAgreeAtRest` | 7,691 | 16 steps | 4 s |
| `SharedStorage_FixClamps` | as `CopyClamp`, both fixes | pass | pass | 30,528 | 27 | 4 s |
| `SharedStorage_DropShort` | 2 games with the host's player, C holds 1, 3 moves, a link failure, a refusal not sent, both fixes | violates `NoUncountedDupeAtRest` | violates `NoUncountedDupeAtRest` | 63,154 | 21 steps | 6 s |
| `SharedStorage_LoadShort` | 2 games with the host's player, C holds 1, 3 moves, the friend saves and loads once, both fixes | violates `NoUncountedDupeAtRest` | violates `NoUncountedDupeAtRest` | 371,059 | 23 steps | 14 s |
| `SharedStorage_FixedKeeper` | 2 games with the host's player, 2 moves, the host's game saves and loads once, both fixes | pass | pass | 279,674 | 31 | 8 s |
| `SharedStorage_KeeperTwice` | 2 games with the host's player, C holds 1, 2 moves, the host's game loads twice, both fixes | violates `NoLossAtRest` | violates `NoLossAtRest` | 321,517 | 25 steps | 9 s |
| `SharedStorage_Fixed3` | 3 games, two friends, 3 moves, one saves and loads once, both fixes | pass | pass | 773,031 | 40 | 29 s |
| `SharedStorage_FixedDrop3` | 3 games, two friends, 3 moves, one's link fails, a refusal not sent, both fixes | pass | pass | 182,157 | 35 | 10 s |
| `SharedStorage_Sim4` | 4 games, three friends and the host's player, C holds 2, 4 moves, a friend's 2 saves and 2 loads, a link failure, a refusal not sent, both fixes, no dupe invariant; simulated, 20,000 runs of depth 80 | pass | pass | 2,338,778 drawn | 80 | 25 s |
| `SharedStorage_PutBack` | the fixes the code has (every row from here on, but as said), 3 games, two friends, C holds 1, 3 moves | pass | pass | 43,147 | 30 | 2 s |
| `SharedStorage_PutBackHost` | 2 games with the host's player, C holds 1, 3 moves | pass | pass | 14,031 | 28 | 1 s |
| `SharedStorage_NoTakeout` | as `PutBack`, without `takeout` | violates `NoDupeAtRest` | violates `NoDupeAtRest` | 33,549 | 22 steps | 2 s |
| `SharedStorage_NoBookBack` | as `PutBackHost`, without `bookback` | violates `NoDupeAtRest` | violates `NoDupeAtRest` | 12,629 | 25 steps | 3 s |
| `SharedStorage_Clamp` | 2 games with the host's player, C holds 1, 3 moves, two views | pass | pass | 80,548 | 34 | 5 s |
| `SharedStorage_Clamp2` | 3 games, two friends, C holds 1, 3 moves, two views | pass | pass | 43,147 | 30 | 4 s |
| `SharedStorage_NoRelist` | as `Clamp`, without `relist` | violates `ViewsAgreeAtRest` | violates `ViewsAgreeAtRest` | 13,788 | 18 steps | 2 s |
| `SharedStorage_NoRefresh` | as `Clamp2`, without `refresh` | violates `ViewsAgreeAtRest` | violates `ViewsAgreeAtRest` | 33,575 | 22 steps | 4 s |
| `SharedStorage_Resent` | as `Clamp`, a link failure | pass | pass | 234,995 | 41 | 11 s |
| `SharedStorage_NoResend` | as `Resent`, without `resend` | violates `NoUncountedDupeAtRest` | violates `NoUncountedDupeAtRest` | 116,550 | 21 steps | 6 s |
| `SharedStorage_Loaded` | as `Clamp`, the friend saves and loads once | pass | pass | 1,878,094 | 46 | 59 s |
| `SharedStorage_LoadedOwn` | as `Loaded`, C holds 2 | pass | pass | 1,322,215 | 38 | 37 s |
| `SharedStorage_NoLoaded` | as `Loaded`, without `loaded` | violates `NoUncountedDupeAtRest` | violates `NoUncountedDupeAtRest` | 710,086 | 23 steps | 21 s |
| `SharedStorage_NoOwnOnly` | as `LoadedOwn`, without `ownonly` | violates `NoLossAtRest` | violates `NoLossAtRest` | 1,292,815 | 31 steps | 30 s |
| `SharedStorage_NoUnpay` | as `Loaded`, without `unpay` | violates `NoUncountedDupeAtRest` | violates `NoUncountedDupeAtRest` | 838,509 | 24 steps | 20 s |
| `SharedStorage_FaultsKeeper` | as `Clamp`, the host's game saves and loads once | pass | pass | 4,746,884 | 41 | 2 min 11 s |
| `SharedStorage_FaultsDropLoad` | as `Loaded`, a link failure too | pass | pass | 7,906,511 | 53 | 3 min 50 s |
| `SharedStorage_FaultsMixed` | 3 games, two friends and the host's player, C holds 2, 5 moves, 2 saves and 2 loads, a link failure, a refusal not sent; simulated, 30,000 runs of depth 90 | pass | pass | 3,730,199 drawn | 90 | 28 s |

The whole spec takes about 12 minutes this way.

## SharedStorage: one pile with shares

With `Pile = TRUE`, `SharedStorage.tla` also models the one pile: everyone's own stash is merged into C, all use the one pile,
the book counts each player's share per item, and what is left of a share goes back to its owner's copy as they leave or the host
turns shared storage off. The messages, the checks and the loads are those above. With `Pile = FALSE` the model is what it was: the
older configs that pass have the state counts they had, and the others still show their findings. The pile's configs run with every
fix the code has (`refresh`, `relist`, `takeout`, `bookback`, `resend`, `loaded`, `ownonly`, `unpay`).

The code is `common/StoragePile.h` (the book), `common/Server.cpp` ("the one pile"), `src/game/PileStash.h` and
`StorageView::Client` ("the one pile"). It is off (`Server::Options::storagePile`) until the engine's half (`src/game/Storage.cpp`)
is written: what `StorageView::Engine` says of a game without it is that it has no part in the pile. Each rule below has a unit test
named after it (`tests/StoragePileTests.cpp`, `tests/StoragePileGameTests.cpp`).

**How it goes.** The first contents a friend's view gets let their game put its whole stash in, as one numbered change of
kind `merge`. A share goes back in two numbered changes: `back` takes it out of C in the host's game, and once that game has
done so `give` hands the friend what there was. A friend who is away keeps their share in the pile, for the others to use.

### Rules the design needs

Each is a member of `PileRules`; its planted fault is the config in brackets, which TLC catches. The design has 8, 11, 12, 13, 15,
16, 18, 19 and 20; the others are what it needs besides.

1. **once** (`PileNoOnce`): a merge is done once. A friend's world loaded from before it still has the stash: the merge is done
   again *there* (the stash goes), and the pile stays as it is. Undoing it in the pile instead, as a put is, doubles what
   somebody has used.
2. **rest** (`PileNoRest`): what that world can't give again (it was found, or put into the stash, after that save) is undone in
   the pile, once per merge, and done again if a newer save comes back. The friend's save must keep how much.
3. **related** (`PileNoRelated`): a friend whose save comes from the host's, or the host's from theirs, merges nothing; nor
   does a container neither game's player has touched (the same case to the model: the game's own loot, in both games). What they
   put in later is their share as anyone's.
4. **giveback** (`PileNoGiveBack`): a refused merge goes back to the stash, not to the player.
5. **ack** (`PileNoAck`): a share is handed out only after the host's game took it out of C, and only as much as was there.
6. **giveonce** (`PileNoGiveOnce`): once per `back`, though the host's game does it again after a load.
7. **replay** (`PileNoReplay`): a `give` is a numbered change of its own, done again in a world that lacks it (a load, a link
   that failed on the way).
8. **ownfirst** (`PileNoOwnFirst`): with nothing of nobody's left, a take uses the taker's own share first. A build pays the
   same way (it is not modelled apart).
9. **hostwaits** (`PileNoHostWaits`): after a load the host's player can't use C until their game has the session's changes. The
   loaded C still holds shares handed out since that save.
10. **lastword** (`PileNoLastWord`): a leaving friend is let go only once the host's game has done all their takes. The game must
    wait for that; one that can't is a failed link, and the share waits in the pile.

11. **nobodyfirst** (`PileNoNobody`): what no share covers goes first, before the taker's own share.
12. **largest** (`PileNoLargest`): after the taker's own, the largest share left of that item pays, the host's like any other's, a
    tie in a set order. It is looked up again for each item of a stack.
13. **shareback** (`PileNoShareBack`): the book keeps whose shares each take used, for everybody's takes. A take undone by a load
    goes back to them; one done again uses shares again, by the same order as they are then.
14. **shortnoted** (`PileNoShortNoted`): a share can come out of C short, as the host took the item in the same moment. By then
    that take is numbered and found no share left, so its record is empty. Whose it was is noted there. Without it a load that
    undoes the take gives the item to the host, and the friend who left gets nothing. It is noted also when the count seems to have
    the item back: a count never goes below nothing, so what C lacks and what a load brings back can look the same (found by
    `PileUndone` once the model had the code's fixes).
15. **handout** (`PileNoHandOut`): a host who stops has everybody's share handed out first, as if the rule were switched off.
16. **filekept** (`PileNoFileKept`): what the time limit or a failed link cuts off waits in the session file as that friend's share.
17. **pendingkept** (`PileNoPendingKept`): the file also keeps which shares are out of C and not handed over yet. Such an item is
    in no share and no copy: a file without it loses the item.

18. **repay** (`PileNoRepay`): a put first gives back what that player's takes used of others' shares or of nobody's, and only
    the rest becomes their share. The book keeps what each owes (`owes`); a load that undoes the take or the put undoes this too.
19. **nothird** (`PileNoThird`): what a friend's load undoes of a put is paid from the share it became, else by who used it, else
    from what is nobody's. No other player pays; what is left is written off, doubled (`logged`).
20. **userpays** (`PileNoUserPays`): who used it does pay if they have a share. That is rare: a take uses the taker's own share
    first and a put pays back first, so who owes has a share only when a load or a shortfall gave them one back since.

A merge that comes late with the rule off needs no rule: it goes in and is handed back.

**Can "nobody's first" hand somebody more or less than their share?** Not less: while there is something of nobody's for every
take, a friend who moves nothing keeps exactly theirs (`PileNobody3`). More, yes: who takes a thing of nobody's and puts it back
had it as their share, until **repay** gave it back to nobody. They can still take it and keep it.

### What can't be made safe

Each doubles an item; none loses one. The three that are modelled were run to the end for that (`PileUsedFoundKept`,
`PileHostOldKept`, `PileAwayKept`), within their bounds.

- **An item found since the save, shared, and used by somebody** (`PileUsedFound`). *Doubles.* The friend loads the save, the item
  lies where they found it, and the pile has none to take back. The same holds today for anything a friend puts in and loads away.
- **The host loads a save from before they put something in that a friend has used and left with** (`PileHostOld`). *Doubles.* The
  host has the item again. A friend whose own game has the take gives theirs back (the shortfall), now or as they return: the
  shortfall is told again then (fix `resend`; `PileHostOldBack` passes). It stays doubled only while they are away.
- **A friend who is away and loads a save from before they shared** (`PileAway`). *Doubles*, until they rejoin: their stash is whole
  in that world, though others have used it. It stays so if they never rejoin.
- **Which of a related save's stash is new since the two parted** (not modelled). The count alone doesn't say. Merging nothing
  neither doubles nor loses, and leaves their new things in their own copy, out of the pile. Merging the difference can double.

In the first two the server knows what it could not take back and logs it (`logged`).

### Left open for: a container only some players may use

Not modelled. A container marked for some players can't be in everyone's pile: it is a pile of its own, with its own shares, among
those who may use it. Losing access to it is leaving that one pile: the share is handed out first (rules 5 to 7 and 10), and only
then is the container closed to the player. A share that can't be handed out then waits for them, as with a failed link. Who gets
access merges nothing into it by that alone. No rule here counts on everybody using the same pile.

### To be decided

- **What the book finds over** when the host's game lists C is nobody's in the model; what it finds short is taken from nobody's,
  then from the host's share, as only the host's game changes C untold.

### What is checked, and what isn't

The shares add up to what the book holds always, and to what C holds at rest; nothing is doubled past what the code counts
(`used`, `logged`) or lost at rest; a stash nobody touched comes back whole. This section's findings 1 to 7 are fixed in the
pile's configs as in the code.

The configs that pass, all but `PileNo...` and those named under "What can't be made safe" (distinct states, time on two cores):

| config | states | time |
|---|---|---|
| `Pile3` | 1,700,743 | 2 min 14 s |
| `PileCalm` | 1,891 | 2 s |
| `PileDrop` | 24,023 | 3 s |
| `PileFound` | 1,525,719 | 1 min 27 s |
| `PileHostLoad` | 1,324,139 | 1 min 11 s |
| `PileHostOldBack` | 3,876,289 | 3 min 52 s |
| `PileHostOnly` | 1,099,396 | 59 s |
| `PileLargest` | 364,110 | 40 s |
| `PileLastWord` | 177,206 | 16 s |
| `PileLoad` | 198,943 | 11 s |
| `PileNobody`, `PileNobody3` | 185,770 and 167,993 | 24 s, 20 s |
| `PileOnce` | 129,745 | 9 s |
| `PilePutBack` | 2,567 | 2 s |
| `PileStop`, `PileStop3` | 928,842 and 3,506,786 | 1 min 7 s, 3 min 16 s |
| `PileSwitch` | 78,845 | 6 s |
| `PileTake` | 177,206 | 15 s |
| `PileTwin` | 41,541 | 5 s |
| `PileUndone`, `PileUndone3` | 26,133 and 248,183 | 5 s, 28 s |

One container, one item kind, the host's home, a server that restarts only as the host stops, and at most three
games. The time limit is any step, not a time; a crash that loses what the session file had not written yet is left out. Weapons and armor,
their mods and names, quest items, more than one container or character, and the budgets are left out. The three-game runs with
loads and switches are simulated, not exhaustive.

### Folding: may the pile's entries leave the session's log?

Every merge, back and give stays in the log, for the saves that lack one. The pile may use a third of the log (20,000 of 60,000
changes, ways back included). `PileFold.tla` asks when an entry can go; any save ever made can be loaded at any time in it.

- **Nothing goes** (`PileFold_Kept`): passes.
- **A merge, its back and its give go together, as they add up to nothing** (`PileFold_Triple`): violates `NoLoss`, 7 steps. A save
  from before all three needs none of them, nor does one from after. One made *between* them does: a friend's save made while their
  stash was in the pile has an empty stash, and the give that would fill it is gone.
- **The same, only while no save the games know of lies between them** (`PileFold_Known`): passes, but it can't be known.
  `PileFold_KnownCopied` violates `NoLoss`: a save copied out of the folder, or synced to another computer, is seen by no game of
  ours and comes back all the same. It would also seldom fold: a game that saves by itself does so while the stash is in the pile.
- **Each world keeps its own balance** (`PileFold_Balance`): passes. A friend's save says, per container and item, how much of
  their stash is in the pile by that world's account; the host's, how much of the chest came from it; and the server has both as they
  are now. A loaded world does the difference in one go and needs no entry, whatever its age. So nothing has to be known of older
  saves, and any entry can go once the games here have it.

The last is what the code does (`PileStash::Balance`, `StoragePile::Book::Tally`, `Protocol::PileTotals`). It also doubles less: a save
from before a stash went in and came back whole has nothing to do, where doing all three again could double an item found since
that save (`OnlyUsed`: now only what somebody used is, or what was noted as not paid).

**`PileBalance.tla`** is that way in full: two friends share a container, every message takes its time, either side loads any save or
loses its link while messages are on their way, and the pile is switched off and on again, with saves from before, during and
after. What must hold once everything is quiet: nothing lost (`NoLoss`), nothing doubled but what is logged (`NoDupe`, `OnlyUsed`), the
host's chest what the server says (`ChestTrue`), each world's count the server's (`Agree`), the shares within the chest
(`SharesFit`), nobody paying for another's save (`OwnPays`), and each friend's things in their world or their share (`Whole`). Its rules,
each with a config that leaves it out and fails:

- **answer** (`NoAnswer`): the counts of a world that was loaded away since are not this one's. A friend rejoins and loads an older
  save before the answer is read: without this that save, which has no count, takes the answer's for its own, and then has the changes
  it lacks on top. The counts say up to which change they go, and a world that isn't there leaves them. (Found by the random test
  below: the model numbered its answers from the start, the code's message did not.)
- **return** (`NoReturn`): a stash sent and not answered as a world asks for the session, or is saved, is in its stash again.
- **ownpays** (`NoOwnPays`): what a world owes comes from its own player's share, then from nobody's. The rest is logged.
- **later** (`NoLater`): what was only logged is paid by that player's next stash. Found by the case with two friends: an item is
  owed while the share is on its way back, and without this it stays doubled though nobody used anything.
- **retell** (`NoRetell`): a share handed over pays what the world owes, and the server's book takes that into account: a world never
  owes more than is out by its own count. The server knows both, so no message is needed.
- **past** (`NoPast`): a save without a balance is from before the pile, or an older version wrote it over one that had it. Counting
  the second from nothing loses the share. So the changes since that save go in as for any, and then the session's count becomes that
  world's own; nothing is taken or given for the difference.

Two rules of the code this model does not need: leaving live changes out while a world waits for its answer (`NoSkip` passes: a
change done early is in both counts), and handing a share over only after the host's game took it out (`NoAck` passes: the host's
count puts the chest right later). The code keeps both: views need the first, and the second is what makes a share what was really
there (**ack**).

**`PileReplay.tla`** asks what may leave the log as the host's game replays it over an old save's chest. A friend's latest entries, back to
where stash and share come to nothing, may go (`Kept`), if

- **untaken** (`NoUntaken`): nothing of that item was taken out of the container meanwhile, by whom ever. Else the replay finds the
  chest short for that take, and the taker loses what they have. A share used and paid back does it.
- **net** (`NoNet`): the save keeps its count, and the difference is done. A save from the middle of the round has the stash in its
  chest, and the entry that takes it out is gone.

So what stays in the log of the pile is at most a few entries for each ordinary take or put, which stay as well.

Not covered: everything at once. `PileBalance`'s cases take its features in pairs (two friends with loads by both, by one and the host,
with a link that fails, with a switch, with an older version's save); models.txt says what each leaves out. An entry is not left out in
`PileBalance`, nor a view, a take undone by a load, or a shortfall (`SharedStorage.tla` has those, with every entry kept). An older
version's save made in the middle of a round that has since left the log keeps the count of nothing: its share is not given back.
A test plays all of it at random against the real server and book ("two friends and the host save, load, take, put and leave at any
moment", `tests/StoragePileGameTests.cpp`).

## BuiltGift: what is modelled

One weapon, a container one player (the builder, `b`) built, and its copy in every friend's game. The session names the
piece by its key (its builder and the builder's own reference ID: `GiftBook::HolderOf`, `Protocol::DroppedItem`'s
`holderBuilder`), so one gift lies in the piece and in every copy. A giver (the builder or a friend, `Givers`) opens the
container and puts the weapon in (`Put`: `GiftBook` `NewGift`, reported as `kReportDrop`); the server keeps it as an offer
while the piece stands in its book (`SrvReport`: `handleReportDrop`, `WorkshopStore::HolderStands`) and refuses it otherwise.
The giver's game swaps its item for a copy of the gift (viewing) or takes it out (not viewing) and confirms with `kPlaced`,
or answers `kKept` when the item isn't there any more (`RecvOffer`: `GiftBook::Client::Swap`); the server lays it in the
container for everyone (`SrvPlaced`: `handleClaimDrop`, `DropStore::Confirm`). A copy shows only while a player's menu is open
on the container (`Open`, `Close`: `GiftBook` `Open`, `ShowCopies`, `Close`); taking it is a claim the server answers with
`kDropGone` naming the taker, the first take winning (`TakeCopy`, `SrvTake`, `RecvGone`: `GiftBook` `Taken`, `Gone`,
`DropStore::Take`). A take with no answer is asked again (`RetryClaim`: `CLAIM_RETRY`).

The builder scraps the piece, from outside its menu (`Scrap`; storing it, or the piece lost from the builder's world,
`handleWorkshopGone`, is the same to the gifts): what it holds goes to the builder's workbench, and the server relays the
scrap to the friends (`SrvScrap`: `handleWorkshopItem`), whose copy goes with what it holds to their workbench
(`RecvScrapped`: `WorkshopSync`, `removeallitems`). A loose drop is Drops' (`dLoose`, `PickLoose`, `dClaim`), and the client
routes each message to Gifts first, to Drops when Gifts doesn't take it (`src/net/Session.cpp`, `kDropPlaced`, `kDropGone`).

The fixes (each a switch in `Fixes`): `"loosen"`, the server lays a gift whose container is gone loose where it stood, the
same drop with no holder, when the piece goes (`giftsHolderGone`, `DropStore::Loosen`) and when an offer is confirmed after
it went (`laidDrops`); `"handover"`, a game hearing that a gift it knew lies loose lets go of it, its copy leaving the view,
and keeps it only while its own take of it waits for the answer (`GiftBook::Client::Placed` returning whether it took the
message, `Gifts::Claiming`); `"closeview"`, a game whose copy of the piece goes closes its view first, so its copies of the
gifts leave the container before its contents go to the workbench (`Gifts::ContainerGoing`, called by `WorldSync::CopyGoing`
and by `WorkshopSync` before a friend's scrap, `TakeOutHostsPiece`, `ScrapPiece` and `StorePiece`).

"At rest": nothing on the wire and no take waiting. `NoDupeAtRest`: the weapon is counted once at most (in an inventory or a
workbench, in the giver's container before the swap, or with the server lying in the container or loose), and a drop that
lies nowhere shows in no game. `NoLossAtRest`: it is counted once at least, a gift lies only in a container that stands,
and a loose one lies in every game.

### Left out

Link failures and rejoins, saves and loads, the record a game sends after its welcome (`DropStore::Reconcile`, which lays a
returned gift through `laidDrops` too), give-backs, a joiner's list (`kDropList`, filtered by `Gifts::Claiming` as
`kDropPlaced` is), a piece moved (its key doesn't change), several gifts, a put taken back before its offer, the host's rule
switched off: the unit tests cover these (`tests/GiftTests.cpp`, the "built chest" tests; `tests/DropStoreTests.cpp`;
`tests/WorkshopStoreTests.cpp`).

## BuiltGift: findings

All three are what the code would do without the fix that pairs with each (they were found while the change that added
gifts in built containers was written, and are fixed in it); `BuiltGift_Calm.cfg` (no scrap) passes without any fix.

- A. The piece goes while a gift lies in it (`BuiltGift_Scrap.cfg`, `NoLossAtRest`, 11 steps): the server's drop still lies
  in a container no game has any more, so nobody can take it. Fix `"loosen"`.
- B. A friend takes their copy of the gift as the piece goes (`BuiltGift_Loosen.cfg`, `NoDupeAtRest`, 15 steps): the server
  lays it loose, the friend's Drops places a loose copy while Gifts still waits for the take, and the grant goes to Gifts
  (it knows the drop), so the loose copy stays in the taker's world after the take. A game that took nothing has the same
  stale copy when someone else's take is granted (Gifts, still holding the gift as lying, takes the `kDropGone`). Fix
  `"handover"`.
- C. A friend's menu is open on their copy of the piece when the builder scraps it (`BuiltGift_View.cfg`, `NoDupeAtRest`,
  11 steps): the copy of the gift shown in it goes to the friend's workbench with the container's contents, while the
  server lays the gift loose. Fix `"closeview"`.

With every fix (`BuiltGift_Fixed.cfg`, two games, either the giver; `BuiltGift_Fixed3.cfg`, three games, the builder or a
friend the giver) every invariant holds. Rig recipe for each (with the fix, the right outcome; the PR's test plan): A, the
host builds a chest, the joiner puts a weapon in it, the host scraps it: the weapon lies on the ground where the chest
stood in both games, and one player can pick it up. B, the joiner opens their copy and takes the weapon while the host
scraps the chest (`dcfast.sh both`): the joiner holds it, and no copy lies on the ground in either game. C, the joiner
stands in the chest's menu while the host scraps it: the joiner's workbench doesn't gain the weapon, and it lies loose.

| Model | Bounds and switches | Expected | Got | Distinct states | Depth / trace | Time |
| --- | --- | --- | --- | --- | --- | --- |
| `BuiltGift_Calm` | 2 games, either the giver, no scrap, no fix | pass | pass | 336 | 17 | 1 s |
| `BuiltGift_Scrap` | 2 games, a scrap, fixes `handover`, `closeview` | violates `NoLossAtRest` | violates `NoLossAtRest` | 377 | 11 steps | 0 s |
| `BuiltGift_Loosen` | 2 games, a scrap, fixes `loosen`, `closeview` | violates `NoDupeAtRest` | violates `NoDupeAtRest` | 723 | 15 steps | 1 s |
| `BuiltGift_View` | 2 games, a scrap, fixes `loosen`, `handover` | violates `NoDupeAtRest` | violates `NoDupeAtRest` | 448 | 11 steps | 0 s |
| `BuiltGift_Fixed` | 2 games, either the giver, a scrap, every fix | pass | pass | 859 | 19 | 0 s |
| `BuiltGift_Fixed3` | 3 games, the builder or a friend the giver, a scrap, every fix | pass | pass | 15,876 | 25 | 1 s |

## CopyStash: what is modelled

A friend who keeps their things in a box at the host's settlement keeps them in our copy of the host's box (the
shared-workshop rule: a friend's game shows each piece the host built as a copy of its own, WorkshopSync's `Create`).
When a copy goes, `Delete` empties it into our player first (`removeallitems 00000014`): right when the piece is gone
(scrapped, the session ended), and the whole stash in the player's pockets when the piece still stands and a new copy,
empty, takes the old one's place. A player sees that as "my stashed items came into my inventory", at a moment that
looks random: the time they come back to the settlement (after sleeping somewhere else, a fast travel, a load).

None of `SharedStorage`, `JoinSync` or `ItemPickup` models this: the stash is never moved by a storage, ledger or
pickup message, but by the workshop's own copies being judged gone. So it is a spec of its own, small enough for TLC
to explore whole in a second.

One copy C, holding the player's stash. Its cell is away and a report for the piece waits for that cell
(`WorkshopInbox`'s `Pending`), in one of two ways (`Triggers`):

- `"saved"`: our world loaded a save that held C (a save made in a session writes every copy), and the session sent
  its building again after the load. C is the save's (`SavedCopies::Book`), not yet the session's.
- `"resent"`: C is the session's copy and the server sent the piece's report again (the host's game sends all its
  pieces after each of its loads; the server sends a game the whole building after each world request it makes).

Then the player comes back: the cell attaches, C's 3D loads, and three looks find it, each on a clock of its own: the
cell look (`NewlyAttachedCells`, `TryPendingNear`: the waiting report gets in line, `Drain` applies it), the
saved-copies look (`LookAtSavedCopies`), and `Live`'s look for a copy whose handle went with its cell, which waits a
second after its last miss (`LOOK_AGAIN_AFTER`). `HostScraps` lets the piece be gone in the host's world since the save
(no report claims C): that copy must still go. `Fixes` switches the suggested fixes on.

Invariants: `StashStays` (the stash stays in the copy while the piece stands) and `OneCopyAtRest` (once nothing is
left to do the piece has one copy here, and a scrapped piece none).

## CopyStash: findings

### 1. After a load, the saved-copies look removes the save's copy before the cell look lets its report in (proven by trace and code)

`CopyStash_Saved.cfg`, `StashStays`, 5 steps: the player loads a save (or the session sends the building again after
one) away from the settlement; more than `CLAIM_QUIET` (10 s) passes. They walk back; the cell attaches, the copy's 3D
loads, and the saved-copies look runs before the cell look of that second: nothing is in line, the building has been
quiet, so `SessionMayClaim` is false and the copy is removed. `Delete` empties the stash into the player; then the
report, let in by the cell look, finds no copy and makes a new one, empty.

Fix `"claim"` (`SavedCopies::Claimable`): in a session, a save's copy whose cell the cell look hasn't seen yet, or near
which a report still waits, is held (`Found::kClaimable`) like one whose cell isn't loaded. `CopyStash_FixClaim.cfg`
passes, the host's scrapped piece's copy still going once its cell was looked at.

### 2. A report sent again is applied while the frame's look still puts off looking for the copy (proven by trace and code)

`CopyStash_Resent.cfg`, `StashStays`, 7 steps: the report waits for the cell; the player comes back; `Live` missed the
copy under its ID less than a second ago (its handle went with the cell). The cell look lets the report in and `Drain`
applies it within that second: `Place` asks `StandingOf`, which finds nothing, so the copy is taken for gone,
discarded (buried: no live reference) and made again, empty. A second later the graveyard's sweep finds the old copy
and deletes it, emptying the stash into the player.

Fix `"refind"` (`World::Refind`): before `Place` takes a known copy for gone it looks for it now, whatever the throttle
put off. `CopyStash_FixRefind.cfg` passes; `CopyStash_ResentClaim.cfg` shows fix `"claim"` alone doesn't cover it.
`CopyStash_Fixed.cfg` (both triggers, the host's scraps, both fixes) passes.

### Seen in reading, left as they are

- A link failure ends the session: every copy goes, its contents to the player, and the rejoin makes the copies anew,
  empty. That is by design (the session's end must not lose the player's things), and the notice says so.
- A friend's save never keeps the host's settlement (the maintainer's rule), so a stash kept in a copy is safe only
  while the session lasts; it comes to the player when the session ends.

### Log events needed (CopyStash)

`Delete` says, for each copy emptied into the player, why it went (discarded by a report, a session's end; buried
earlier; a save's copy no session keeps), its base and cell, and how many stacks and items came to the player. A
`saved copies` count of copies held for a claim is in `HeldForClaim`.

Results (a local run, one TLC worker; the traces in `traces/` are those runs'):

| Model | Bounds and switches | Expected | Got | Distinct states | Depth / trace | Time |
| --- | --- | --- | --- | --- | --- | --- |
| `CopyStash_Saved` | trigger `saved`, no fix | violates `StashStays` | violates `StashStays` | 22 | 5 steps | 0 s |
| `CopyStash_Resent` | trigger `resent`, no fix | violates `StashStays` | violates `StashStays` | 47 | 7 steps | 0 s |
| `CopyStash_ResentClaim` | trigger `resent`, fix `claim` | violates `StashStays` | violates `StashStays` | 47 | 7 steps | 0 s |
| `CopyStash_FixClaim` | trigger `saved`, the host may have scrapped the piece, fix `claim` | pass | pass | 50 | 6 | 0 s |
| `CopyStash_FixRefind` | trigger `resent`, fix `refind` | pass | pass | 40 | 7 | 0 s |
| `CopyStash_Fixed` | both triggers, the host may have scrapped the piece, both fixes | pass | pass | 90 | 7 | 0 s |

## AutoSave: what is modelled

One game and its player, the mod's two autosaves, and everything else that saves. A death loads the newest save, so an
autosave is only as good as the moment it was made in. The mod asks the game for one (`AutoSave.cpp` `Ask`:
`QueueSaveLoadTask(kAutoSave)`) when the player lands after a teleport that is travel, if the player's own bSaveOnTravel is
on. It also asks on going down, if the host's bSaveOnDown asks for it. Never in Survival, never of a dead player, no travel
autosave of a downed one, and none within `MIN_GAP` (60 s) of the last save of any kind (`AutoSaveRules::Wanted`,
`Book::Ask`). The engine keeps one bit for a queued autosave (`BGSSaveLoadManager::queuedTasks`), shared with the game's
own autosaves, and makes it at its next chance, which a fight can put off. The mod takes that bit back when the player
goes down, when they bleed out, and every frame while they are dead (`TakeBack`).

A host and a joiner follow the same rules: AutoSave reads no role, and the host's bSaveOnDown reaches both through the
session's rules. So one game is modelled. Time is in ticks (`Gap` stands for `MIN_GAP`, `Answer` for `ANSWER_TIME`, 10 s;
the properties need only `Answer < Gap`). SaveGuard doesn't come in: every save, the mod's autosaves too, goes through the
same `kPreSaveGame` work, where SaveGuard keeps the stand-ins out of it (`SavePath.tla`).

### Variables

- `now`: the clock. `life` (`"up"`, `"down"` as `Downed::IsDown`, `"dead"`), `combat` (anything that makes the engine hold
  its queued autosave), `survival`, `rule` (`DownRules::AsksForDownSave`: bSaveOnDown, revives left, no cooldown).
- `travelMem` and `travelFile`: the player's bSaveOnTravel as the game holds it in memory (what its own fast travel follows)
  and as `Fallout4Prefs.ini` has it.
- `landing`: a teleport being landed (`TeleportRules::Landing`): `"travel"` or `"hop"`.
- `asked`, `askedAt`, `lastSave`: `Book`'s fields. `lastOurs`: when the last of the mod's autosaves began (the model's).
- `bit`: the engine's queued autosave. `bitFrom`: who asked for it, the mod (`"teleport"`, `"down"`) or the game
  (`"game"`) (the model's).
- `lastBegun`: the save that just began: an autosave or the player's own, who asked for it, the player's state, whose
  `Book::Began` took it for (what the log says), and how long after the last save and the last of the mod's it began.
- `askBad`: the mod asked for an autosave that the settings or the rules (as they are in the game) forbid.

### Actions

| Action | Code |
| --- | --- |
| `Tick`, `CombatOn`, `CombatOff` | time; a fight starting and ending |
| `SettingsMenu` | Settings > Gameplay: the game follows the new value and writes it to its Prefs ini |
| `RigSetIni` | a console `setini` (the rig's `rig_autosave_off`): memory only, the file unchanged. This assumes the bare-name `setini` reaches the value the plugin reads (the Prefs collection's); nobody has read it back, the same root as RigSaves finding 4 |
| `WentDown` | `Downed.cpp` 728, `AutoSave::OnWentDown`: `TakeBack`, then with the rule `Ask(kDown)` |
| `HelpedUp` | a friend's revive |
| `BleedOut` | `Downed.cpp` 795, `AutoSave::OnDying`: `TakeBack`, then the kill |
| `KilledOutright` | revives off, or a lethal hit in the cooldown: nothing of the mod's runs at the death |
| `DeathLoad` | the death's load of the newest save; the landing called off (`Party::OnGameLoaded`) |
| `Teleport`, `Land` | `Party.cpp` 1515-1531 and `FinishTeleport`; `Land` (1006-1046) asks for the travel autosave (`AutoSave::AfterTeleport`) when the player is up and the teleport is travel, with the setting as `SaveOnTravel` reads it (`ResolveTravel`) |
| `Frame` | `AutoSave::Frame`: `TakeBack` while dead, then `Book::Unanswered` (forgets a request after `ANSWER_TIME`; the engine's bit stays) |
| `GameAuto` | the game's own autosave: the timed one as the Pip-Boy or the pause menu opens, sleep and wait, a load door, fast travel (the same bit) |
| `PlayerSave` | a quicksave or the menu's Save: begins at once (`OnPreSave`, `Book::Began`); of a player who is down, the save gate refuses it (`AutoSave.cpp` `GateAsk`, `AutoSaveRules::SaveGate`) and nothing changes |
| `EngineSave` | the engine makes the autosave it holds, out of a fight: `OnPreSave`, `Book::Began`; of a player who is down, only the rule's own (`"down"` in `bitFrom`: `SaveHold`'s grant), any other refused and its queued task dropped |

Invariants:

- `NoForbiddenAsk`: no autosave asked for that the player's setting, Survival or the rules forbid.
- `NoSaveOfDead` and `NoTravelSaveDown`.
- `DownSaveByRule`: the only save of a downed player is the rule's own autosave. Any other, the game's autosave or the
  player's own quicksave, would be a free revive when the bleed-out loads it, since `Downed` stands a player loaded down
  back up (`Downed.cpp` 1199-1204).
- `OursApart`: the mod's autosaves are `MIN_GAP` apart.
- `GapAfterAny`: one of the mod's comes `MIN_GAP` after any save, as `AutoSaveRules.h` promises.
- `Attributed`: the log tells each save rightly.

"A deferred autosave fires once or is dropped, never twice" holds by construction: the engine has one bit, and a save
clears it. "No save while SaveGuard holds copies" doesn't apply (above).

### Left out

- Which autosave slot the engine writes, and its rotation (`RigSaves.tla` has that).
- The load itself, beyond the player standing.
- The times inside a landing (`TeleportRules::Landing`'s settle and ground checks: `tests/TeleportRulesTests.cpp`).
- The host's rule changing mid-session.
- More than one game (games don't share saves).

## AutoSave: findings

`AutoSave_Calm.cfg` passes every safety invariant. It models the code, with no player saves, the setting in the game's
collection, and a setini possible. No autosave the settings forbid is asked for, no travel autosave is made of a downed
player, none of a downed player but the rule's, and the mod's own come `MIN_GAP` apart. `NoSaveOfDead` passes there only
because the engine makes no autosave of a dead player in it (`EngineSavesDead` FALSE: `EngineSave` needs a living player
then): it says nothing of the take-back on a death, which only `AutoSave_DeadFrame` and `AutoSave_FixDeathEvent` test.
`AutoSave_CalmSaves.cfg` is Calm with a player's save: `NoForbiddenAsk`, `NoSaveOfDead` (on the same terms),
`NoTravelSaveDown`, `OursApart` and, since the save gate, `DownSaveByRule` still pass. What fails is the log and the gap
after the player's own saves (finding 1) and the engine's save in the frame of a death (finding 3). A save of a downed
player that isn't the rule's (finding 2) is fixed by the save gate.

### 1. A late autosave is logged as the game's, and the mod's can come right after the player's quicksave (proven by trace and code)

`AutoSave_Late.cfg`, `Attributed`, 4 steps:

1. `WentDown`: the player goes down with the rule on, and the mod asks for the autosave.
2. `Tick`: `ANSWER_TIME` passes before the engine makes it (in the game, a fight holds it; a downed player is nearly
   always in one).
3. `EngineSave`: the engine makes it, and `Book::Began` answers `kNone`, since the request is older than `ANSWER_TIME`.

The log then says "Save: Autosave… begins (the player's or the game's)" for the mod's own save. `OnPreSave`'s check, which
writes an error line for an autosave of ours made with the player dead (or a travel one with the player down), is skipped
for it. In the game a `Frame` comes between: it logs "made no autosave in 10 s" and `Book::Unanswered` forgets the request,
the engine's bit left set, and `Began` gives the same `kNone` (TLC finds the shorter trace first; the unit test
`AutoSave_Late's trace` replays the one with `Unanswered`). The same holds for the travel autosave.

`AutoSave_Quick.cfg`, `GapAfterAny`, 5 steps: the mod's travel autosave is held after a teleport, and the player
quicksaves within 10 s. `Began` takes the quicksave for the mod's autosave ("Quicksave0 begins (the mod's autosave after a
teleport)"). Before the save gate TLC found it with the down autosave and a quicksave while down, now refused. Seconds later the engine makes the held
one, which the log calls the game's. That breaks "none within `MIN_GAP` of the last save of any kind". Nothing is lost:
there are two saves a moment apart, and the log is wrong about both.

Fixes:

- `"attribute"`: `Began` reads the save's kind from its name (`AutoSaveRules::Label` already does) and takes only an
  autosave for the mod's, and `Unanswered` keeps the request while the engine's bit is still set.
  `AutoSave_FixAttribute.cfg` passes.
- `"settled"`: any save that begins takes back an autosave the engine still holds, since the save just made is the newest
  anyway. `AutoSave_FixSettled.cfg` passes.

Rig recipe for Late: turn the host's bSaveOnDown on, and have the joiner go down in a fight that lasts 15 s more. The log
should show "asking the game for an autosave on going down", then "made no autosave in 10 s", then "Autosave… begins (the
player's or the game's)". With the fix it says "(on going down)". For Quick: teleport (travel) into a fight and press F5
within 10 s.

### 2. Any save of a downed player but the rule's is a free revive: the player's own quicksave, or the game's autosave (fixed: the save gate)

The rule is off (no bSaveOnDown, or no revives left), so the host's rules give no revive. A save made while the player is
down loads fine: `Downed` stands a player loaded down back up (`Downed.cpp` 1199-1204). So any save made while down is a
revive the rules didn't give, as soon as the bleed-out loads it. There are two ways in.

`AutoSave_DownQuick.cfg`, `DownSaveByRule`, 3 steps (before the save gate): the player goes down and quicksaves (F5, or
the pause menu's Save). Nothing stopped it: `Downed::OnBeforeSave` clears its flags for a save made while down and
`OnAfterSave` sets them again, so the plugin expected such saves. The player bleeds out, the game loads that quicksave,
and they stand up. This one needs no help from the engine and is the likelier: a player who knows it can do it every
time they go down.

`AutoSave_DownMenu.cfg`, `DownSaveByRule`, 4 steps (before the save gate): the player goes down and opens the pause menu or the Pip-Boy (a downed
player can: `Downed.cpp` 100) after `fAutosaveEveryXMins`. The game queues its timed autosave, and the engine makes it of
the downed player. The bleed-out loads it, and they stand up. A load door or a wait can't happen while down, so the menus
are the way in. Whether the engine makes an autosave of a player in the essential-down state is not known, which is why
this part is a hypothesis.

Fixed by the save gate (the maintainer's choice: no save while down in a session but the host's bSaveOnDown autosave).
The plugin answers SaveGame's own ask of `IsSavingAllowed`, the first thing every save does: while the player is down
(`Downed::HoldsSaves`: from going down until they stand up, or until the death's load) it refuses every save but the
rule's own autosave, which `SaveHold` lets through once, granted as the rule's is asked for and taken back with it
(`AutoSaveRules::SaveGate`). A refused queued save drops its task, so the game's autosave isn't made later either. This
was the suggested fix `"downhold"`, now part of the code: `AutoSave_DownQuick` and `AutoSave_DownMenu` pass, and so does
`AutoSave_FixDownHold` (both at once, now with no fix on).

Rig recipe: turn the host's bSaveOnDown off. On the joiner, go down and press F5: "Save: a quicksave refused: the player
is down" and the HUD's "You can't save while you're down", no "Quicksave0 begins". Bleed out: the player stays dead
until the load of the last save made up. For the autosave, run `setini "fAutosaveEveryXMins:SaveGame" 1` on the joiner
and wait a minute, then go down and open the pause menu: "Save: an autosave refused: the player is down", no "Autosave… begins" while down.

### 3. Killed outright with an autosave held, the engine may make it before the plugin's next frame (hypothesis)

`AutoSave_DeadFrame.cfg`, `NoSaveOfDead`, 4 steps: an autosave is held (the game's own here, or the mod's). The player is
killed outright (revives off, or a lethal hit in the cooldown), so nothing of the mod's runs at the death. `Frame` takes
the bit back at the plugin's next frame. If the engine makes the save in the frame the player died, before that, the
death's load takes it for the newest save: the player loads dead, or a moment before death. The plugin's comments assume
the engine may do this; nobody knows that it does.

Fix `"deathevent"`: take the bit back on the player's death event (`TESDeathEvent` for the player, or the graph event the
bleed-out already reads), not a frame later. `AutoSave_FixDeathEvent.cfg` passes.

Rig recipe: turn revives off. Teleport (travel) into a fight, so the travel autosave is held, and be killed in it. The log
should say "the autosave the game held (asked for after the teleport) is taken back: the player is dead", with no
"begins" line between the death and it.

### 4. Read from Fallout4Prefs.ini, the travel setting would miss the rig's setini (corner)

`AutoSave_FileOnly.cfg`, `NoForbiddenAsk`, 4 steps: if the game's collections didn't hold bSaveOnTravel, `SaveOnTravel`
would read `Fallout4Prefs.ini`, which a console `setini` doesn't change. With the rig's guard on, the plugin would then
ask for travel autosaves that the game itself no longer makes.

Today the Prefs collection holds the setting under its bare name, and the log says so once ("Save: the game's travel
autosave setting is … (bSaveOnTravel, in its Prefs ini)"). So this is only the fallback's corner, kept as a model so that
a change to the lookup is caught. With the collection (`AutoSave_Calm.cfg`) it passes.

### Seen in reading, left as they are

- `MIN_GAP` counts from the last save that began, so a held autosave that comes late also pushes the next one back. That
  is by design.
- The mod's travel autosave and the game's own fast-travel autosave share the bit: with bSaveOnTravel on, a fast travel
  into a friend's cell may give one save, not two.

### Log events needed (AutoSave)

| Action | Line needed | Logged today |
| --- | --- | --- |
| `Ask` | `Save: asking the game for an autosave <why>` / `no autosave …` | yes (`AutoSave.cpp` 189-203) |
| `Frame` (unanswered) | `Save: the game made no autosave in 10 s for the one asked for <why> (…; queued tasks …)` | yes (291) |
| `EngineSave`, `PlayerSave` | `Save: <label> begins (<whose>)`, the label telling an autosave from a quicksave | yes (303) |
| `EngineSave` of a dead or downed player, whoever asked | `Save: an autosave begins with the player dead/down` | only for one `Began` took for ours (306) |
| `TakeBack` | `Save: the autosave the game held … is taken back: <why>` | yes (225) |
| `GameAuto` | the game's own request | no (the queue bit is set inside the engine); the "begins" line is the first sign |

### Replay-testable code (AutoSave)

`AutoSaveRules.h` has no game code in it. `tests/AutoSaveModelTests.cpp` walks the spec's actions at random (20,000
behaviours of 40 steps, fixed seed) over the real `Book`, `Wanted` and `ResolveTravel`, joined as `AutoSave.cpp` joins
them. At every step it compares the code's answers (`Ask`, `Began`, `Unanswered`, `Withdraw`) with the spec's formulas.
It checks that `AutoSave_CalmSaves`'s invariants hold (player saves on; no engine save of a dead player, as there), and
that each of findings 1, 3 and 4 is reachable under its switch alone. The save gate is joined in too, with the real
`SaveHold`: finding 2 is no longer reachable (the game's autosave and the player's save while down are refused, the
rule's own still made). Three trace tests
replay `Late` (with the `Frame` between), `Quick` and `FileOnly` step by step. They pin today's behaviour, so a fix of
finding 1 will change them. `AutoSave.cpp`'s glue (`Ask`, `TakeBack`, `Frame`, `OnWentDown`, `OnDying`, `OnPreSave`, `GateAsk`) calls
the engine and can't run in a test, so the test writes it again around the real `Book`; a comment there says it must be
kept in step.

Results (a CI run on GitHub's ubuntu-24.04 runner; the traces in `traces/` are that run's):

| Model | Bounds and switches | Expected | Got | Distinct states | Depth / trace | Time |
| --- | --- | --- | --- | --- | --- | --- |
| `AutoSave_Calm` | the code, 5 ticks, 2 teleports, 1 down, 1 death, 1 game autosave, no player save, a setini possible, no engine save of a dead player | pass | pass | 367,002 | 20 | 3 s |
| `AutoSave_CalmSaves` | as `Calm` with 1 player save; `GapAfterAny`, `Attributed` left out | pass | pass | 1,653,876 | 21 | 9 s |
| `AutoSave_Late` | the code, no player save | violates `Attributed` | violates `Attributed` | 505 | 4 steps | 0 s |
| `AutoSave_Quick` | the code, 1 player save | violates `GapAfterAny` | violates `GapAfterAny` | 2,370 | 5 steps | 0 s |
| `AutoSave_DownMenu` | the code, the game's autosave while down (finding 2, fixed by the save gate) | pass | pass | 264,812 | 20 | 2 s |
| `AutoSave_DownQuick` | the code, 1 player save (finding 2, fixed by the save gate) | pass | pass | 1,102,584 | 21 | 6 s |
| `AutoSave_DeadFrame` | the code, the engine saving in the frame of a death | violates `NoSaveOfDead` | violates `NoSaveOfDead` | 778 | 4 steps | 0 s |
| `AutoSave_FileOnly` | the setting not in the collections, a setini | violates `NoForbiddenAsk` | violates `NoForbiddenAsk` | 594 | 4 steps | 0 s |
| `AutoSave_FixAttribute` | as `Late` and `Quick`, fix `attribute` | pass | pass | 1,021,872 | 20 | 6 s |
| `AutoSave_FixSettled` | as `Quick`, fix `settled` | pass | pass | 898,252 | 21 | 5 s |
| `AutoSave_FixDownHold` | as `DownMenu` and `DownQuick` together, the code (the old fix `downhold` is the save gate) | pass | pass | 1,169,320 | 21 | 7 s |
| `AutoSave_FixDeathEvent` | as `DeadFrame`, fix `deathevent` | pass | pass | 220,788 | 20 | 2 s |
| `AutoSave_Fixed` | 6 ticks, a player save, a setini, the game's autosave while down, the engine saving at a death, every fix | pass | pass | 1,972,908 | 21 | 11 s |

## RigSaves: what is modelled

The rig's guard of both games' saves through one run: the host PC's game and the VM's, each with its Saves folder; the
operator's steps from taking the rig to the check at the end; and the games making saves of their own the whole time.
There are two procedures. `"old"` is `backup.sh` before pull request 914, which backs up the plugin's ini and the session
files only. `"pr914"` is the procedure after it:

- The backup lists every save in both folders, and copies each Autosave and Quicksave file with its sha256.
- The game's own autosaves are turned off in both games' memory (console `setini`) as each run starts and after each
  restart.
- At the end, the restore moves a new or changed VM slot file aside into `C:\F4MP\rig-<name>-saves`, and puts a missing
  or changed one back from the backup.
- The check compares both folders with the lists. The host's folder is only read.

Before the run, each folder holds its oldest Autosave (`auto0`, the file a new autosave's rotation deletes first) and the
rig's own named save of an earlier run (`rig0`: `steps.sh`'s `console save f4mpchurn`, `f4mp_sharedws` and the like). A
game may make up to two new autosaves (`auto1`, `auto2`). A file's content is a version: none, as before the run, or
written again.

### Variables

| Variable | Scripts |
| --- | --- |
| `pc` | the operator's step: lock, backup, start, run, stop, restore (list, move, put back), check; `aborted`, `refused` |
| `running`, `autoOn` | each game is up; its own autosaves are on in its memory |
| `saidOff` | `rig_autosave_off`'s "autosaves off in the … game's memory" line for that game's process |
| `pendingOff` | a game a helper started whose autosaves are still to be turned off (`_autosave_off_after`, `repro_autosave_off`) |
| `saves`, `listed`, `copy`, `bk` | each Saves folder; `saves_save`'s list (`host_saves_list`, `vm_saves_now`) and copies; its progress |
| `aside`, `seen`, `moved` | `C:\F4MP\rig-<name>-saves`; `saves_restore_vm`'s listing and what it moved |
| `made`, `gone` | each game's new autosaves; the files its own rotation deleted |
| `ini`, `bkIni`, `prefs`, `bkPrefs` | `F4Multiplayer.ini` and `Fallout4Prefs.ini`, and their copies in the backup |
| `rigWroteHost`, `checkLie` | a rig step wrote into the host's Saves folder; the check passed while a save that was there before the run is not as it was |

### Actions

| Action | Scripts |
| --- | --- |
| `Lock` | `rigq.sh take` (fix `coldbackup`: both games stopped first) |
| `BkIni`, `BkList`, `BkCopy`, `BkDone` | `backup.sh save`: the ini and session files, then `saves_save` for each machine (list, copy, hashes; "NOT usable" on a mismatch) |
| `Start` | `rig_start` (`guard.sh`): the lock, the tunnel, `rig_autosave_off both` |
| `OffAfter` | `_autosave_off_after` (`steps.sh`), `repro_autosave_off` (`repro/lib.sh`) after a game a step started |
| `RunSave` | `steps.sh`'s `step_churn` (`dc $hopper "console save f4mpchurn"`, 3034 on next-1.0; the hopper is the host half the time), the shared workshop's `console save ${SWS_SAVE}_host` (3433), and the VM's named saves |
| `RunRemove` | `steps.sh`'s encounter-fight, `_e_save_rm` (6878 on next-1.0): the save `f4mpencf` it wrote deleted with its co-save, `rm -f` in the host's Saves folder or `Remove-Item` on the VM |
| `RunIni`, `Restart`, `RunEnd` | a step's rule change in the ini; a restart helper or `rig.sh join`; the run's end |
| `Stop` | "stop both games before restore", done or forgotten (`StopFirst`) |
| `RsIni`, `RsList`, `RsMove`, `RsPut` | `backup.sh restore`: the files, then `saves_restore_vm` (with `RestoreDeletes`, a restore that deletes what PR 914's moves aside: not the script, a check of `NewKept`) |
| `Check` | `saves_check` and the ini's hashes |
| `Abort`, `Recover` | the script stopping part-way (a shell crash, Ctrl-C, a lost connection), and a restore run later |
| `GameSave` | a game's own autosave: a stray Tab or Pip-Boy after the timed interval, a load door, fast travel, a wait, the plugin's travel autosave; the rotation may delete the oldest |
| `Crash` | a game crashing or being stopped |
| `PrefsWritten` | a game writing its settings, the guard's setini among them, to `Fallout4Prefs.ini` (hypothesis) |

Invariants:

- `NoLossWithoutCopy`: no save that was there before the run is lost or written over without a byte-identical copy in
  the backup, or a copy moved aside on the VM.
- `NewKept`: a new VM autosave is moved aside, never deleted. No action of PR 914's deletes a new autosave, so under it
  this holds by construction and its pass says little. `RigSaves_RestoreDeletes.cfg` gives the restore the obvious other
  way (delete where PR 914 moves aside) to show the invariant catches it.
- `HostUntouchedByRig`: nothing of the rig's writes to or deletes from the host's Saves folder.
- `IniSafe` and `IniBack`: the plugin's ini has a copy whenever it differs, and is back byte for byte at the end.
- `PrefsSafe`: the same for `Fallout4Prefs.ini`.
- `GuardTruthful`: the guard says a game's autosaves are off only when they are.
- `CheckHonest`: the check never passes over a lost save.

### Left out

- Steam Cloud. It syncs the Saves folder and could bring a file back or take one away; the rig's games use the same
  account, so a VM save could reach the host through the cloud.
- The session files beyond the ini (they are handled as the ini is).
- What is inside a save.
- Two runs at once (`rig.lock` keeps those out).
- A host slot file written again under the same name between the listing and its copy. The host's hash is taken as the
  file is copied (`backup.sh` 142-146 in PR 914), not as it is listed: such a file would be kept as copied, with the list's
  size and time older than the copy's. The model's games only make new files (an autosave's name holds the play time) and
  `BkDone` refuses a copy that isn't the listed version, which is stricter than the script on the host. Only Quicksave0
  is rewritten in place, and only by the player's own F5.

## RigSaves: findings

`RigSaves_PR914.cfg` passes. It has stray autosaves through the run, a restart whose autosaves the guard may fail to turn
off, a crash or an abort at any step, and the games maybe still up at the restore. No save is lost without a copy, the ini
comes back, and the check never passes over a lost save (`NewKept` passes too, by construction: above). The pass assumes
no game is up with its own autosaves on as the rig is taken (`UpWithAutosaves` FALSE); finding 2 is that case. So a
`setini` that fails (`SetIniWorks` FALSE) matters there only in a game a step started again. Pull request 914 does what it says; the findings below are about what it doesn't cover.

### 1. The old procedure loses the VM's oldest autosave (proven: the case that lost a VM save)

`RigSaves_Old.cfg`, `NoLossWithoutCopy`, 3 steps: the rig is taken, and the VM's game makes an autosave of its own (a fast
travel, or the timed one as the Pip-Boy opens). Its rotation deletes the oldest Autosave, and the old backup never held a
copy of it. `RigSaves_OldCheck.cfg`, `CheckHonest`, 9 steps: the run goes on, and the old check passes, since it compares
only the ini and the session files. This is how the VM's Autosave3 was lost twice in a week. Under `RigSaves_PR914.cfg`,
the same behaviours keep a copy and the check sees the change.

### 2. A game left up with its autosaves on can lose a save before the backup copies it

`RigSaves_Early.cfg`, `NoLossWithoutCopy`, 3 steps: a game is up as the rig is taken (left by an earlier run, or started
by hand), with its own autosaves on, since nothing has turned them off yet. Between taking the rig and `saves_save`
copying the folder, a stray autosave rotates the oldest out. The window is short (the backup takes seconds), but the loss
is the same as in finding 1.

Fix `"coldbackup"`: stop both games before the backup (or run `rig_autosave_off both` before it).
`RigSaves_FixEarly.cfg` passes with every fault on.

### 3. The rig's own console saves write into the host's Saves folder, and overwrite the last run's with no copy (proven by code)

`RigSaves_HostWrite.cfg`, `HostUntouchedByRig`, 10 steps: `steps.sh`'s churn saves the hopping game with `console save
f4mpchurn`, and the hopper is the host for the second half. The shared workshop's budget cases save `${SWS_SAVE}_host` on
the host. Both write into the user's own Saves folder. The encounter-fight step goes further: after its `console save
f4mpencf` in the other game, `_e_save_rm` deletes that save and its co-save, `rm -f` in the host's Saves folder when the
host was the one saved (`RunRemove`). It deletes only the name it wrote, but it is a delete in the user's folder.

`RigSaves_RigOverwrite.cfg`, `NoLossWithoutCopy`, 10 steps: on either machine, a named save is written again in each run.
It is not a slot file, so the backup holds no copy of the last run's, and `saves_check` says CHANGED and fails every run
after the first one that made it. Nothing of the user's is lost by name (the rig chose the names). But the host's folder is
written to, and the check's failure can hide a real one.

Fix `"rignames"`: make the rig's named saves on the VM only, and count `f4mp*` saves as slots (`is_slot`), so they are
copied, moved aside and put back like autosaves (`_e_save_rm` then has nothing to do: the restore takes the new one aside
and puts the old one back). `RigSaves_FixRigNames.cfg` passes.

### 4. The guard says "off" whether its setini found the setting or not (proven by code)

`RigSaves_Guard.cfg`, `GuardTruthful`, 12 steps: a game is restarted in the run, and `_autosave_off_after` sends its
`setini` lines. The dev channel answers "ok" for any console command it ran (`DevCommands.cpp` `Console`), so a setting the
game doesn't know by that name is still reported as off. PR 914 sends each setting by section and by bare name, which
makes a miss unlikely, but nothing reads the value back. `AutoSave.tla`'s `RigSetIni` rests on the same unread step: that
the bare-name `setini` reaches the in-memory value the plugin reads.

Fix `"readback"`: after the `setini`, `getini` each setting (or have the dev channel return the console's output), and
refuse the run while one is still on. `RigSaves_FixGuard.cfg` passes. The checker below also catches this after the fact,
for the travel setting: in a plugin log, the "travel autosave setting is on" line after the guard's `setini` of it.

### 5. A game may write the guard's setini into Fallout4Prefs.ini, which isn't backed up (hypothesis)

`RigSaves_Prefs.cfg`, `PrefsSafe`, 11 steps: if a game writes its settings from memory to `Fallout4Prefs.ini` (the Settings
menu closing is the likely moment), the guard's "autosaves off" becomes the user's setting for good, and nothing puts it
back. Fix `"prefs"`: back up and restore `Fallout4Prefs.ini` along with the plugin's ini. `RigSaves_FixPrefs.cfg` passes.
Rig check: compare the hash of the VM's `Fallout4Prefs.ini` before and after a run that opened the Settings menu.

`RigSaves_Fixed.cfg` passes with every fix. It has a game up with its autosaves on, setini failing, console saves on both
machines, the games maybe up at the restore, Prefs written, and faults.

### Seen in reading, left as they are

- `repro_autosave_off up` skips a game that doesn't answer, and returns success. A repro that starts its game later relies
  on its own `repro_autosave_off` after the start, which `check-files.sh` checks is there.
- The restore moves a changed VM slot aside before putting its copy back, so the run's version is kept, as `NewKept`
  wants.

### RigSaves: checking a real run

`tools/rig/savescheck.sh <backup folder> [run output] [plugin logs]` reads what a run left behind and checks the model's
invariants on it. A check only reads and writes nothing; its self-test (`savescheck.sh selftest`, which `check-files.sh`
runs) makes a temp folder of made-up backups, removed as it exits.

- `NoLossWithoutCopy`: each slot file that `host-saves.list` and `vm-saves.list` name has its copy in the backup, with the
  listed sha256. Each save the last listing (`*-saves.check`) finds missing or changed has a copy. A save that is not a
  slot (the rig's own named saves among them) has none, and fails.
- `HostUntouchedByRig`: each save that is new, changed or missing in the host's folder is reported, and so is each save
  that a host plugin log says began and each a step says it deleted there ("the host's save f4mpencf removed").
- `NewKept`: each "saves vm: moved" line names a slot file; a line that deleted a save fails.
- `GuardTruthful`: in one plugin log, in order: the guard's `DevCommands: console setini "bSaveOnTravel…" 0`, then
  "Save: the game's travel autosave setting is on" with no `setini` of it to 1 between. That fails: the setini didn't reach
  the setting. The setting read on before the guard's line is only reported.

It exits 0 when every listed save is as it was or has its copy, 1 on a loss, a delete by the restore or a failed guard,
and 2 when the folder has no saves lists (a backup made before pull request 914).

For the check to be complete, the scripts should log:

- `*-saves.check` written after the restore, not only before it (it is, when `backup.sh check` runs after `restore`).
- Each setting `rig_autosave_off` read back (fix `readback`).
- Each step's `console save`, with its machine and save name (the churn, the shared workshop's, the VM's).

Results (a CI run on GitHub's ubuntu-24.04 runner; the traces in `traces/` are that run's):

| Model | Bounds and switches | Expected | Got | Distinct states | Depth / trace | Time |
| --- | --- | --- | --- | --- | --- | --- |
| `RigSaves_Old` | the old backup, a game up with its autosaves on | violates `NoLossWithoutCopy` | violates `NoLossWithoutCopy` | 21 | 3 steps | 2 s |
| `RigSaves_OldCheck` | the old backup and check, only `CheckHonest` checked | violates `CheckHonest` | violates `CheckHonest` | 803 | 9 steps | 1 s |
| `RigSaves_PR914` | PR 914, setini may fail, the games maybe up at the restore, a crash or abort; no game up with its autosaves on as the rig is taken | pass | pass | 3,683 | 27 | 1 s |
| `RigSaves_Early` | PR 914, a game up with its autosaves on | violates `NoLossWithoutCopy` | violates `NoLossWithoutCopy` | 21 | 3 steps | 1 s |
| `RigSaves_RigOverwrite` | PR 914, console saves on the VM | violates `NoLossWithoutCopy` | violates `NoLossWithoutCopy` | 21 | 10 steps | 1 s |
| `RigSaves_HostWrite` | PR 914, console saves (and their delete) on the host | violates `HostUntouchedByRig` | violates `HostUntouchedByRig` | 21 | 10 steps | 1 s |
| `RigSaves_Guard` | PR 914, setini may fail | violates `GuardTruthful` | violates `GuardTruthful` | 41 | 12 steps | 0 s |
| `RigSaves_Prefs` | PR 914, the game writes its Prefs ini | violates `PrefsSafe` | violates `PrefsSafe` | 25 | 11 steps | 1 s |
| `RigSaves_RestoreDeletes` | PR 914 with a restore that deletes; only `NewKept` checked | violates `NewKept` | violates `NewKept` | 571 | 17 steps | 1 s |
| `RigSaves_FixEarly` | as `Early` with faults and setini failing, fix `coldbackup` | pass | pass | 53,780 | 31 | 2 s |
| `RigSaves_FixRigNames` | console saves and their delete on both, faults, fix `rignames` | pass | pass | 3,949 | 28 | 1 s |
| `RigSaves_FixGuard` | setini failing, faults, fix `readback` | pass | pass | 1,965 | 27 | 1 s |
| `RigSaves_FixPrefs` | Prefs written, faults, fix `prefs` | pass | pass | 4,169 | 27 | 1 s |
| `RigSaves_Fixed` | everything at once, every fix | pass | pass | 232,304 | 34 | 4 s |

## PlacedSuit: what is modelled

One power armor frame a plugin placed. Every game has its own reference of it, under the same id, and each player's save may
hold it as their own suit, standing where that player left it. The last player known to have used it has it run by their game
(`FrameUseBook::Book::Told`, `ServerRun::useFrames`); that game says it is its player's suit (`ParkedSuits`' kits, reliable)
and where it stands (NPC states, which may be lost or overtake the kit). The others show a copy there (`Spawns::PlacedSuit`)
and leave their own reference where it is, not drawn only while the copy stands on it and nobody there ever touched it
(`FrameShare::Hides`). No state of another game ever moves our own reference. One word does: the host's game saw an NPC walk
off in a frame no player ever used and says where it left it (`ParkedSuits::SendLeft`, reliable, the spot in the word itself).
The server keeps that until a player uses the frame, before or after (`FrameUseBook::Book::LeftByNpc`, `Taken`), and every
other game's own untouched reference goes there (`ParkedSuits::FollowLeft`).

What must hold: our own reference never moves by a friend's state alone, touched here or not (`NeverMoved`); a player's suit
never moves by an NPC's word, nor does ours go to where a player left theirs by it (`SuitNeverMoved`); our own suit is always
drawn (`OwnSuitDrawn`); a reference not drawn has a copy in its place (`HiddenHasCopy`). In the end every game shows the
runner's suit where it stands (`EndsRight`), and a frame nobody ever used stands where the NPC left it (`NpcEndsRight`, in
`PlacedSuit_Npc.cfg`).

`PlacedSuit_Follows.cfg` is the client as first written: a state heard before the word that the frame is a suit moved our own
reference to the friend's. Now no state moves it, so a late or lost word only leaves the friend's suit undrawn for that
while; `PlacedSuit_Two.cfg`, `PlacedSuit_Both.cfg` and `PlacedSuit_Three.cfg` have that.

Not modelled: a loan of the frame (`FrameLoan.tla`), the short wait before a frame changes hands again, players who join or
leave, saves loaded.

## TerminalSwitch: what is modelled

Something a terminal's own script switches on, where no quest stage says so to anybody: the four load elevators of
`src/game/LoadElevators.h`. Each game has the buttons (on or off in their script, and how they look), whether they are
loaded, and the global that stops its terminal from offering the switch. A use in one game is told once, kept by the
server and given to whoever joins; the other games switch their own buttons on as they load. Players leave and come back,
and one may switch the elevator off again, which stays theirs. `TerminalSwitch_Two.cfg`, `TerminalSwitch_Old.cfg` and
`TerminalSwitch_Three.cfg` are the rule as it is.

Four models are the rule with one part of it taken out, each of which must break:

- `TerminalSwitch_Unshared.cfg`: nothing shares the switch. A friend at the elevator has a dead button. This is how all four
  were, and how any other terminal is whose script acts without a stage and has no rule here.
- `TerminalSwitch_OldUntold.cfg`: only a use in the session is told. Players whose games parted before the rule existed stay
  apart.
- `TerminalSwitch_Early.cfg`: a button is called while its script's first load still runs. It works and looks dead.
- `TerminalSwitch_GlobalFirst.cfg`: the global is set with the friend's word. A player who leaves before every button is on
  has a dead one, and a terminal that no longer offers to switch it on.

The model says whether a rule is sound. It cannot say that a terminal has no rule: that is read from the game's scripts
(`docs/script-doors-survey.md`).

Not modelled: how near a player has to be, the surveillance center's enabler, saves loaded during a session, a call that
does nothing and is made again.

## NpcLoan: what is modelled

A plan, not the code: a calming perk works only in the game that runs the NPC, and an NPC made at runtime is run by its maker
for good. So the friend's game asks for it as its perk's effect begins and gives it back as the effect ends. The maker stays the
maker; only who runs it changes. One NPC, its maker, one to three friends, the server, ordered channels.

Left out: what lies on the corpse (`KillLoot.tla`), movement, a save at the maker (the game stands still and nobody is told), and
two games' spawns under one id.

## NpcLoan: findings

Five rules the code needs. Each has a model without it that fails.

1. **The maker takes another runner's name for a loan, not for a refusal.** Today `SpawnBook::Ours::Answered` takes it as a refusal
   and the NPC would be shared a second time beside the first (`NoLoan`).
2. **A game told it runs the NPC with no effect of its own on it gives it back.** The effect can end while the ask is on its way
   (`NoGiveBack`).
3. **A game whose effect is still on the NPC asks again when it is back with its maker.** Otherwise the maker's game fights on
   (`NoAskAgain`).
4. **The maker keeps a death it hears of while the NPC is unloaded there**, and it is dead when it comes in again (`NoDeath`).
5. **At a load the maker says all its spawns are over, lent ones too.** Today it says so only of those it runs, and a lent one stays in the
   session with nobody's world behind it (`NoLoadEnd`).

Two things the game does already were needed for the models to pass: a refused NPC waits 10 s before it is offered again
(`REFUSED_WAIT`), and a granted spawn that isn't loaded here is released by NpcSync's scan.

`NoGranted` shows a rule that is not needed for what is modelled: that only a spawn granted to its maker before can be lent. The code
should have it all the same: another game can hold the same id, and then the other runner's name is a true refusal.
