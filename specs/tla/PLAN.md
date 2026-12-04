# Plan: which sync protocols to model next

An inventory of the mod's sync protocols against the specs in this folder (origin/main, 2026-12-03), ranked by what a
model could find, and the first five specs it proposes. `EncounterRuns.tla`, `NpcBlow.tla`, `FrameLoan.tla` and
`WorkshopMoves.tla` are the first four of them (README.md).

Read: specs/tla/README.md, specs/tla/models.txt, docs/DESIGN.md (all section openings, the NPC, spawn, encounter,
explosion, frame-loan, companion, terminal, reward, conversation, storage parts), common/Protocol.h's message list,
common/StorageBook.h, common/ObjectMovers.h, src/game/DamageHold.h, Equipment.cpp/GearPlan.h (power armor rule),
bot/main.cpp (F4MPBot's options).

How the counts were made (all approximate, read them as relative sizes):
- "merges": `git log --first-parent origin/main -- <files>` (merges and direct commits on main touching the files),
  "fix": of those, the `Merge fix/...` or `hotfix/...` ones.

Rig reach, once for all rows: two real games (host PC + the Hyper-V VM), on the hosted server or `F4MPServer.exe`;
`net drop` for a link failure, NtSuspendProcess on a game or the server for a stall/bunching, `dcfast.sh both` for
simultaneous presses. A third/fourth player exists only as `F4MPBot.exe`, a protocol-level fake that can claim an NPC
(`--own`), report health/kills/loot/pickups/doors/quest stages/talk claims, shoot, rejoin (`--rejoin-loop`), but cannot
roll encounters, spawn NPCs, borrow frames, view storage, build or move workshop pieces. So "3-4 players" findings are
rig-testable only where the bot speaks the messages involved.

## Already modelled (9 specs)

| Spec | Covers | What it leaves out that matters below |
|---|---|---|
| ItemPickup (+Gen, Trace) | dropped-item giving: offer, swap, claims, grants, takes, give-backs, link failures, records | gifts in containers, loads, 3rd game |
| LoosePickup | first-picker of a placed item | per-player loot, plants, quest items |
| JoinSync | join/rejoin catch-up of numbered container changes, owed world states, server restart from session file | saves/loads, other tables in the session file (owners, rolls, spawns, storage owners, workshop store) |
| ContainerDoor | two players at one container; door state relay and refusals | 3 players (open: three players racing for one item can still double it) |
| QuestStage | stage poll/outbox, server list, apply queue, script-reaction window, joiner progress | radiants, kEach/host-timer/hostile-hold rules, follow offer, rewards, terminals |
| KillLoot | one runner + copies, first death report, kill XP once, shared loot stack takes | ownership changes, explosions, damage held/answered, copy-kill path, spawn rules, 3+ games |
| Workshop | one friend build at the host's settlement: request, answer, 15 s keep-own, server book, own-pieces audit | moves, scraps after keep, wires/power, damage, settlers, restarts, 3rd game, joiner |
| WeaponFire | a replayed shot's hold/inert/neutral launch on one watcher | explosions' ownership (separate rules), throws |
| SavePath | saves with stand-ins kept through them, 1-4 players, threads, session file | frame loans, ghosts, spawn copies kept through saves |

## Inventory of sync systems with a protocol

Columns: files / TLA+ cover / what a model would check / bug history / 3-4 players / rig.

### 1. NPC ownership (who runs an NPC's AI) and hand-offs
- Files: src/game/NpcSync.cpp, NpcClaims.h, NpcHold.h, HandOffClaim.h, FriendlyHandOff.h, PauseHandOff.h, NpcPlace.h; common/Server.cpp (actorOwners, takeoverCooldown).
- Cover: none (KillLoot fixes one runner for good).
- Model: owner unloads while a friend's hit-takeover claim is in flight; a menu-pause hand-off (5 s) races a hit claim and the 5 s cooldown; kActorOwners lost on a reconnect leaves two games running the AI or none; a dying NPC held 15 s (NpcHold) while the owner leaves.
- Bugs: 74 merges / 30 fix. History has a P0 (an NPC handed over mid-fight survived the killing blow).
- 3-4 players: yes. Release goes to "the next player who has it loaded": with two candidates, ordering differs per game.
- Rig: yes for two games; F4MPBot `--own`/`--talk` can be a third claimer.

### 2. Damage, health and kills on copies (incl. explosions' blows)
- Files: src/game/CopyHealth.h, DamageHold.h, HealthShare.h, CopyKill.h, DeathReports.h, SessionDeaths.h, BlastShield.h, CopyWatch.cpp, RemoteEdits.h, FriendBlasts.cpp, KillFeed.h; common/NpcHealths.h; Server.cpp (death acceptance, 10 s grace, explosion relay budget).
- Cover: partly. KillLoot has the first death report and XP; nothing models numbered damage (kReportDamage -> kActorDamaged -> kDamageAnswer, held up to 15 s, refused when "another game runs it"), nor the explosion rule "each game deals blows on its own NPCs; a blow on a copy is given back".
- Model: a friend's grenade reaches the owner's game while ownership moves to a third game, so every game gives the blow back and nobody deals it (the NPC lives on everywhere but where the thrower's copy died); owner on a loading screen when the blast report comes ("takes no blow"); two hits in the same instant (SYNCED.md admits one can be lost); death report from a player the server doesn't count as fighting it.
- Bugs: health/damage 23 merges / 14 fix, explosions 39 / 16, kills 14 / 7. Today's Nexus report: a grenade kill of Wolfgang at Drumlin Diner not reaching the others; open: a protected NPC killed in the host's game alive nearby in a friend's; a knocked-down copy standing up and fighting.
- 3-4 players: yes, central: thrower, runner and watcher are three different games in a 4-player group; the 2-machine rig always has thrower = runner or watcher = runner.
- Rig: two games partly (host grenade injection is allowed); a third role needs F4MPBot (`--own` to take the NPC away mid-throw, `--health`/`--kill`), which cannot throw.

### 3. Spawns and random encounters (who runs a runtime NPC, which encounter wins a spot)
- Files: src/game/Spawns.cpp, SpawnBook.h, Encounters.h, EncounterRuns.cpp, EncounterRunBook.h, QuestActors.h (twins), SettlerSpawns.h; Server.cpp (spawn grants, limits 32/128).
- Cover: none.
- Model: the encounter give-way rule: every game numbers spawn messages in the server's order and the later run within COLLIDE_RANGE (3000 u) and STOP_WINDOW (20 s) stops, "so exactly one stops". With three runs in a chain (A near B, B near C, A not near C), with positions each game sees differently, with a stop held while a player is in a conversation past the 20 s window, with a joiner whose order comes from a world state, or a link failure losing a kSpawned, the games can disagree: two runs stay, OwnMadeNpcAt withholds the copy near a game's own actor, and each player sees different NPCs. Also: grant refused past limits (asks again in 10 s), spawn's owner leaves (spawn over, copies left as corpses), a restarted game re-creating a finished fight's quest creatures alive (open soak bug).
- Bugs: 44 merges / 28 fix. Open: random encounters still show different NPCs per player in a 4-player session (today's Nexus report).
- 3-4 players: yes, the decision is pairwise and the report is from four players. The rig can't roll three encounters.
- Rig: two games only (two players crossing one trigger, `dcfast`, a conversation to hold the stop, `net drop` during the window). Three-way chains: model only.

### 4. NPC identity and rolled gear
- Files: src/game/NpcRoll.h, Rolls.cpp, SharedRoll.h, RollHook.cpp, RollPairing.h, RolledGear.h, GearPlan.h, Equipment.cpp; Server.cpp (session roll, kRollLives).
- Cover: none.
- Model: the session roll is the first runner's report, dropped when the NPC dies or nobody runs it; a spawn's copy waits 2 s for the roll then is placed from its base; a hand-off between report and placement. A small model; most of the rest is the engine's leveled resolution.
- Bugs: 13 merges / 6 fix; a few open gear differences.
- 3-4 players: yes (each non-runner decides alone).
- The Atom Cat report (a rifle in one game, a shotgun in another) is probably not a race: `Equipment::MayDressRolled` (Equipment.cpp ~1300) and `GearPlan::Equip` (GearPlan.h:28) leave an NPC in a power armor frame alone, so its weapon is each game's own roll. A code check, not a model.
- Rig: yes (gearcmp.sh).

### 5. Power armor frames: sharing and loans
- Files: src/game/FrameLoans.cpp, FrameLoan.h, FrameShare.h, FriendFrame.h, MirrorFrames.h; Server.cpp (one loan per frame and per borrower).
- Cover: none (SavePath leaves frame loans out).
- Model: borrow ask -> owner's lend with kit -> server confirm (15 s, late confirm still taken) -> get in within 60 s -> return with conditions; ends on either leaving, the spawn ending, the borrower loading. Check: a kit piece in two places or none, two wearers, the frame at two spots, the owner's own core taken.
- Bugs: 18 merges / 11 fix; three P0s in its history (kit lost at every return, empty frame after lend, a loaded save sharing the lent copy) and two P1s; frames duplicating in Sanctuary (Nexus P1).
- 3-4 players: yes: two borrowers ask for one frame; a third game's copy of the frame while it is lent.
- Rig: yes for owner + one borrower (`net drop`, a save/load); not two borrowers.

### 6. Shared storage (the host's containers have one true copy)
- Files: src/game/Storage.cpp, StorageView.h; common/StorageBook.h; Server.cpp.
- Cover: none (Workshop leaves it out; unit tests only).
- Model: keeper listings with asOf, numbered friend moves, stale on the keeper's load/hello/leave, viewers, refusals, shortfall give-backs, settle after a friend's load, late moves after a lost link. Check no dupe/no loss of a counted item across true copy and inventories.
- Bugs: 14 merges / 9 fix; a P1 in the pre-rc review fixes (items and shared storage).
- 3-4 players: yes: two friends viewing one container take the last item.
- Rig: host + one friend (suspend the host's game to make a listing stale, `net drop`).

### 7. Shared workshop beyond one build: moves, scraps, wires, power, settler jobs
- Files: src/game/WorkshopSync.cpp, SharedWorkshop.h, WorkshopMove.h, WorkshopInbox.h, WorkshopAudit.h, PutAway.h, SettlerRequests.h, SettlerTransfers.h, WorkshopPower.h, WorkshopDamage.h, ResourceMirror.h; common/WorkshopStore.h, SettlerRoster.h, BenchNumbersBook.h.
- Cover: partly (Workshop.tla: one build, two games).
- Model: two movers of one host piece and the server keeping every mover's move (a joiner gets an older one: open P2 from today's rig); a piece scrapped after being kept as the friend's returning with the host's late answer (open); extra copies after the host restarts without saving (open); a move across a cell edge refused; settler job requests.
- Bugs: WorkshopSync etc. 62 merges / 30 fix (shared with builds); several open (wires, scraps, moves).
- 3-4 players: yes (two friends at the host's settlement, a joiner).
- Rig: two games; the joiner case by a rejoin.

### 8. Radiant quests shared by run
- Files: src/game/RadiantSync.cpp, RadiantRules.h (+ Spawns for runtime actors).
- Cover: none (QuestStage models stages, not a run's start with forced aliases).
- Model: first start wins, others start with forced fills; the run's owner reloads or leaves; Minutemen job asked by the wrong number of games (open: three cases).
- Bugs: 17 merges / 5 fix; open: Minutemen jobs asked by the wrong number of games.
- 3-4 players: yes (who asks for the next job).
- Rig: two games.

### 9. Companions (one owner each)
- Files: src/game/Companions.cpp, CompanionRules.h; common/CompanionBook.h.
- Cover: none.
- Model: first recruit report owns; the second game's quiet dismissal retried 3 times; owner leaves -> held, then free; a recruit between the alias read and the queued dismissal.
- Bugs: 4 merges / 1 fix; reported bugs mostly engine/scene.
- 3-4 players: yes (three players with Dogmeat).
- Rig: two games.

### 10. One conversation per NPC (TalkOwner)
- Files: src/game/TalkOwner.h, NpcSync.cpp, Dialogue.cpp, Conversations.cpp.
- Cover: none. Decided by each game from friends' statuses (every 2 s, stale after 8 s), no server arbitration.
- Model: two players open the menu inside one status interval: both keep it, or both are refused; a stale status; three players.
- Bugs: 12 merges / 7 fix (with scenes); several open stuck-conversation bugs.
- 3-4 players: yes.
- Rig: yes; F4MPBot `--talk` is a third claimer.

### 11. Settlement attacks
- Files: src/game/SettlementAttacks.cpp; common/AttackBook.h. Host-authoritative phases, a friend's attack at a host settlement suppressed.
- Cover: none. Model: phases lost on a link failure, host leaving mid-attack, joiner gets live attacks, a friend's own roll at an unloaded host settlement.
- Bugs: 6 merges / 4 fix. Rig: yes.

### 12. Quest rewards and quest completion
- Files: src/game/QuestRewards.cpp, RewardLines.h; common/RewardBook.h; Party (kReportQuestDone).
- Cover: none. Model: each player gets each reward once: captured reward relayed with a server id, a game that loads or rejoins, a reward given twice (once by its own stage, once by the relay).
- Bugs: 4 merges / 1 fix. Rig: yes.

### 13. Terminal choices
- Files: src/game/TerminalSync.cpp, TerminalRules.h. Latest-per-row with 10-minute life; joiner told.
- Cover: none. Model: two players at two terminals in one quarter-second; joiner gets a stale choice. Small.
- Bugs: 1 merge / 1 fix. Rig: yes.

### 14. Moved objects (grab, throw, rest)
- Files: src/game/MovedObjects.cpp, ObjectShare.h; common/ObjectMovers.h. First grab wins, hold timeout, flight/settled windows.
- Cover: none. Model: two grabs at once, a hand-over mid-flight, a rest refused and answered with the mover's.
- Bugs: 11 merges / 8 fix. Rig: yes.

### 15. Downed and revive
- Files: src/game/Downed.cpp, DownRules.h; Party.cpp. Downed in status, kRevive -> kRevived, bleed-out timer.
- Cover: none. Model: help-up crossing the bleed-out, a helper's link failing, two helpers. Mostly engine (most bugs were the engine's death path in memories).
- Bugs: 31 merges / 20 fix. Rig: yes (bot `--downed`/`--revive`).

### 16. Session file, server/host restart and the other session tables
- Files: common/SessionFile.h, Server.cpp; every book kept in the file (owners, rolls, spawns, storage owners, workshop store, rewards).
- Cover: partly (JoinSync: container log; SavePath: the file vs the save).
- Model: what each book reads back after a restart without a write; stale copies after a host restart (closed P2 history), re-created quest creatures on a rejoin (open).
- Bugs: 21 merges / 7 fix. Rig: yes (end the host's game, restart).

### 17. Simple first-report or last-writer sets (low value for TLA+)
Destructibles and traps (Destructibles.cpp, Traps.cpp: first report kept, a take replaces), map markers, activations, weapon racks (full lists from the owner), time/weather and VATS time scales (host-authoritative, TimeScaleBook), session rules and level (host's), faces/equipment of players (latest per player), pings, voice, lines. Each is a set union or a host's value: LoosePickup's shape. Bugs few (destruct/trap 5 merges, racks 5, markers a few). Model only if one of them grows a claim.

### 18. Join admission (password challenge, approval wait, kick/ban, version check) and the plugin table
- Files: common/JoinGuard.h, JoinProof.*, VersionCheck.h, FormIds.h, FormTranslate.h.
- Cover: none (JoinSync models the catch-up after the welcome only). Admission is a small handshake; the plugin table grows mid-session on one ordered channel. Bugs: auth 1 merge; FormIds 25 / 9 fix, mostly mapping. Low.

### 19. Gifts through containers (off by default)
- Files: src/game/Gifts.cpp, GiftBook.h. Cover: none (ItemPickup leaves gifts out). Same shape as ItemPickup with offers that survive the giver leaving. Bugs: 3 / 1. Low until it is on by default.

## Out of TLA+'s reach (engine-only, no protocol around it)
- Faces, LooksMenu, stand-in drawing, gait/animation/interpolation (MirrorClock, MotionDrive): rendering and timing, not message order.
- The engine's leveled rolls, and how a copy is dressed from its own lists (RolledGear's local apply; the power-armor skip above is a code rule).
- Hit effects, perks, criticals, kill moves, burnt/dismembered bodies (open "only in the hitter's/killer's game" bugs): engine effects not sent at all; a missing message, not an ordering.
- The kill-blast crash guard (KillBlast.h), Havok/NaN guards, frame/hang/crash watches, HUD and menus, VATS targeting.
- Voice and spoken-line playback (the relay is trivial; the bugs are playback).

## Ranking of uncovered or partly covered systems

Score = bug history (fix merges and reported bugs) x player impact (soft-lock/dupe/P1, Nexus) x what a model can find
(interleavings and many-game decisions rather than engine behaviour). H/M/L each.

| Rank | System | Bugs | Impact | Model finds | 3-4 players | Note |
|---|---|---|---|---|---|---|
| 1 | Spawns and random encounters (3) | H | H (today's 4-player Nexus report, 1.0) | H (pairwise give-way across N games) | essential | rig can't make three runs |
| 2 | Ownership + damage + explosion blows + kills (1, 2) | H | H (Wolfgang report, P0 history) | H | essential | one spec; KillLoot's death part reused |
| 3 | Power armor frame loans (5) | M | H (three P0s) | H (conservation) | two borrowers | small state |
| 4 | Shared workshop moves/scraps/restart (7) | H | M-H (4 open, today's rig) | H | two movers + joiner | extends Workshop.tla |
| 5 | Shared storage (6) | M | H (dupe/wipe of a player's stash) | H | two viewers | StorageBook is game-free: replay tests come cheap |
| 6 | Radiant runs (8) | M | M | M | yes | could reuse spec 1's run order |
| 7 | One conversation per NPC (10) | M | M (stuck talks) | M | yes | tiny model |
| 8 | Session tables after restart (16) | M | M | M | no | extends JoinSync |
| 9 | Moved objects (14) | M | L | M | some | small |
| 10 | Companions (9) | L-M | M | L-M | yes | mostly engine bugs |
| 11 | NPC identity rolls (4) | M | M | L-M | yes | Atom Cat is the power-armor skip, not a race |
| 12 | Downed/revive (15) | M | M | L | no | mostly engine |
| 13 | Rewards (12), attacks (11), terminals (13) | L | L-M | L-M | little | small once-per-player models |
| 14 | Admission, plugin table, gifts, sets (17-19) | L | L | L | no | |

## The first five specs

### 1. EncounterRuns.tla: which run holds a spot, in every game
- Scope: each game may roll an encounter at a trigger; the server grants its spawns in arrival order and relays kSpawned/kActorOwners in that order; each game numbers what it hears, books our run for a stop when a friend's earlier run's spot (or where its actor now stands, as this game sees it) is within range and inside the 20 s window, unless held by a conversation; stops remove its actors; copies placed or withheld (OwnMadeNpcAt same-encounter rule); a joiner or rejoiner gets the spawns from the world state; spawns end when the owner leaves.
- Bounds: 3 games (one config with 4), 3 runs at spots in a chain (A~B, B~C, not A~C), 1 actor per run, positions abstracted to "near/not near as seen by game g" (a nondeterministic per-game view), 1 link failure or 1 rejoin, 1 conversation hold, window as a boolean that can close.
- Invariants: OneRunPerSpotAtRest (no two live runs whose spots collide), SameRunsEverywhereAtRest (every game shows exactly the live runs' actors, own or copy, near its player), NoDoubleAtSpot (no own actor plus a copy of the same encounter), NoEmptySpot (a spot where some run started is not left with none because each gave way to the other), OrderAgree (games number grants alike).

### 2. NpcBlow.tla: who runs an NPC, and who deals a blow on it
- Scope: the server's owner table (first claim, release on unload, takeover by hit with the 5 s cooldown, menu-pause hand-off, NpcHold until the death report), kActorOwners to each game over failing links; a friend's hit as numbered damage held up to 15 s and answered (applied/refused, health given back on refusal); an explosion report set off once in every game, each dealing blows only on what it thinks it runs, copies ghosted (BlastShield); the death report and the server's acceptance (runner or a fighter within the grace); a loading screen.
- Bounds: 3 games (thrower, runner, watcher; a 4th as a second claimer in one config), 1 NPC, health 2 blows, 1 hit + 1 grenade, 1 ownership change, 1 link failure, 1 loading screen.
- Invariants: OneRunnerAtRest, SomeRunnerAtRest (when loaded somewhere), OwnersAgreeAtRest, BlowDealtOnce (every blow taken off exactly once, or refused and given back to the striker's copy), AliveAgreeAtRest (dead in every game or in none), DamageAnsweredOnce.

### 3. FrameLoan.tla: lending a parked power armor frame
- Scope: borrow ask, owner's lend with kit, server confirm with the 15 s owner fallback and the late confirm, get in within 60 s or a save, wear, get out and return with conditions, frame move to the return spot; ends on either leaving, the spawn ending, the borrower loading a save; frame hidden while worn.
- Bounds: owner + 2 borrowers + server, 1 frame, kit of 2 pieces + 1 core, 1 link failure, 1 load, 1 save.
- Invariants: KitConservedAtRest (each piece and the core in exactly one place), OneWearer, OneLoanPerFrame, FrameOnePlaceAtRest, OwnersCoreKept, LoanEndsAtRest (no loan open with nobody in it after the ends above).
- Done (README.md: FrameLoan): 2 and 3 games, a 4-game simulation; the kit as one piece (conditions, the core apart and the moves to the return spot left out); the invariants as OneWearerAtRest, FrameOnceAtRest, LoanHeldAtRest, HolderAgreeAtRest, ShownAgainAtRest, KitAtRest.

### 4. WorkshopMoves.tla (or Workshop.tla extended): moves, scraps and restarts at the host's settlement
- Scope: friends' moves and scraps of the host's pieces as requests, the host's answers, the server's book of pieces and moves, the late answer after a keep-own and a scrap, a host restart without saving, a joiner's catch-up of moved pre-placed pieces.
- Bounds: host + 2 friends (one joins late), 1 pre-placed piece + 1 built piece, 3 moves, 1 scrap, 1 late answer, 1 host restart.
- Invariants: OnePieceAtRest (no piece twice in any game), SameSpotAtRest (every game's piece at the session's last move), ScrappedStaysAtRest, JoinerGetsLatest, BookMatchesHost.
- Done (README.md: WorkshopMoves): a separate spec, 2 and 3 games and a 4-game simulation; one piece of the world and one the host built, moves, scraps and the rule's requests, a joiner, link failures, loads and loading screens (a host restart, wires and the late answer after a keep-own left out: the last is `Workshop.tla`'s); the invariants as SameAtRest, LatestAtRest, JoinerGetsLatestAtRest, NoTwiceAtRest, OneMoveKept, ScrapStays, NoSettleLoop.

### 5. SharedStorage.tla: the host's true copy and friends' views
- Scope: the keeper's listings (asOf), numbered friend moves checked against the book, viewers open/close, stale on the keeper's load/hello/leave with refusals, shortfall give-back, a friend's load settled in the true copy, late moves after a lost link; the session file's owners.
- Bounds: host + 2 friends, 1 container, 1 item kind count 2, 3 moves, 1 keeper load, 1 friend load, 1 link failure.
- Invariants: NoDupeAtRest, NoLossAtRest (count conserved over the true copy and inventories), ViewsAgreeAtRest, RefusedUndone. StorageBook.h is game-free, so a Gen spec and replay vectors (as ItemPickup has) come almost free.
- Done (README.md: SharedStorage): 2 and 3 games and a 4-game simulation; one container and one item kind, moves of one item, C claimed from the start (claims, budgets, builds and a server restart left out); the invariants as NoDupeAtRest, NoUncountedDupeAtRest (beyond what the code counts in usedUp and its log), NoLossAtRest, ViewsAgreeAtRest, RefusedUndone. No Gen spec: the model's server is mostly Server.cpp's glue around the book, so vectors replayed through StorageBook alone would add little.

Next after these: radiant runs (reuse spec 1's order), TalkOwner (a day's work), session tables after a restart (extend JoinSync).
