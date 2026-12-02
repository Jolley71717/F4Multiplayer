# TLA+ specifications

Models of the mod's sync logic, checked with TLC. They model what the code does, not what it should do: each action
names the code it stands for, and a violation is a sequence of events the code allows. A finding is a hypothesis until
it is reproduced in two games: none of the findings below has been tried in a game yet, and each comes with a recipe
for the rig.

| Spec | What it models |
| --- | --- |
| `ItemPickup.tla` | Giving an item by dropping it, and a friend picking it up: the offer, the swap for a copy, claims, grants, takes, give-backs, links that drop and come back, and the record each game sends after its welcome (`src/game/Drops.cpp`, `src/game/DropBook.h`, `common/DropStore.h`, `common/Server.cpp`). |
| `LoosePickup.tla` | Picking up a loose item a plugin placed in the world, which every game has its own copy of (`src/game/WorldSync.cpp`, `common/Server.cpp`). |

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
above and checks its sha256 before using it. A finding that stops violating fails the run: the code or the spec changed,
and this README needs updating. `tools/check-files.sh` checks that every `.cfg` is in `models.txt` and the reverse, that
each expectation names an invariant the model checks, that the time limits add up to less than the job's, and that the
workflow pins the jar's hash given above.

The `traces/*.out` files are TLC's output for each model (each step shows only the variables it changed), so a trace
can be read without running anything; CI keeps its own as the artifact `tla-traces`.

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
| `ItemPickup_FixOffers` | as `ItemPickup` with 1 drop, fix `offers` | pass | pass | 81,698 | 36 | 3 s |
| `ItemPickup_FixTakeQueue` | as `TakeOverwriteDupe`, fix `takequeue` | pass | pass | 542,574 | 41 | 16 s |
| `ItemPickup_FixUnblocked` | as `Unblocked`, fix `unblocked` | pass | pass | 61,466 | 36 | 4 s |
| `ItemPickup_FixLate` | as `Late`, fix `late` | pass | pass | 4,974 | 31 | 1 s |
| `ItemPickup_Fixed` | 2 drops, 3 claims, 1 failure, both switches, every fix | pass | pass | 15,804,446 | 46 | 7 min 37 s |
| `LoosePickup_Calm` | 1 picker, no failure, every report kept | pass | pass | 18 | 7 | 1 s |
| `LoosePickup_Race` | 2 pickers, no failure | violates `NoDupeAtRest` | violates `NoDupeAtRest` | 77 | 6 steps | 1 s |
| `LoosePickup_Offline` | 1 picker, 1 failure | violates `NoDupeAtRest` | violates `NoDupeAtRest` | 218 | 6 steps | 0 s |
| `LoosePickup_Budget` | 1 picker, no failure, `Budget` | violates `NoDupeAtRest` | violates `NoDupeAtRest` | 23 | 3 steps | 1 s |

TLC runs with one worker per core, so the counts of a model that stops at a violation vary a little from run to run
(the trace's length does not). `ItemPickup_FixOffers` has one drop where `ItemPickup` has two, to keep it small: the
finding needs only one.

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

Rig repro (giver: the host, taker: the VM, the count variant): the VM's player carries a 10mm pistol with a few rounds
and the host drops a stack of 10mm rounds (`dropitem 0001F276 50`) near them. The VM presses E on the copy while firing
the pistol (the fire button held, real input), so its 10mm count falls while the take is judged. YES when the
VM's log says `the take of drop N ... didn't finish (copy gone, carried X of Y before); it lies there again`, the host's
`drops` lists N lying again, and the VM's inventory holds the 50 rounds (less what it fired). NO when the take is
recorded (`took drop N`). The same with a stimpak used from the favourites within a second of pressing E on a dropped one.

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
- C. A report the server drops (`LoosePickup_Budget.cfg`): `allowEvent` (500 events a second, `Server.cpp:1175-1188`),
  `withinShare` (15000 entries a player a run) and `maxWorldEntries` (`Server.cpp:3302-3304`) drop it silently. Drops are
  outside the event budget for this reason (DESIGN.md, "Reports and claims are not counted against the server's event
  budget"); pickups are not. Real play is unlikely to reach any of the three. Suggested fix: count pickups outside the
  budget too, or answer a dropped one to its sender. Repro: not on the rig (no real play reaches the limits); a server
  test as in `tests/ServerBudgetTests.cpp` ("shares: a junk flood of pickups ...") that checks what the picker's game is
  told shows it.
