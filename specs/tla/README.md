# TLA+ specifications

Models of the mod's sync logic, checked with TLC. They model what the code does, not what it should do: each action
names the code it stands for, and a violation is a sequence of real events that the code allows.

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
java -XX:+UseParallelGC -cp /path/to/tla2tools.jar tlc2.TLC -workers auto -config ItemPickup.cfg ItemPickup.tla
# or, saving the output (with only the changed variables in each step) to traces/<config>.out:
TLA2TOOLS=/path/to/tla2tools.jar JAVA=java ./run.sh ItemPickup ItemPickup.cfg
```

Each `.cfg` is one model (bounds, switches, invariants). The `traces/*.out` files are the runs the findings below come
from, kept so the traces can be read without running anything.

RESULTS_TABLE

## ItemPickup: what is modelled

Two games and a server (the dedicated server, or the one in the host's game: the host's own game is one of the players,
on a loopback link that doesn't drop, so it is a player outside `Fragile`; the configs make both links fragile, which
covers every behaviour of a host too, and more). Links are Steam's reliable messages on one
channel each way, which arrive in order or not at all (`src/steam/SteamTransport.cpp:21-30`, `SEND_RELIABLE`); ENet's
reliable channel orders too. So each direction is a sequence; delay is a message staying in it while other things happen.
A link that fails loses what is still in it (see the link actions below).

One id stands for a drop's nonce (the giver's number, `DropBook::Record::made`) and its drop id (the server's,
`DropStore::Add`): there is one id per nonce, so nothing is lost by merging them.

### Variables

| Variable | Meaning | Code |
| --- | --- | --- |
| `inv[g][i]` | how many of item `i` are in player `g`'s inventory | the engine's inventory |
| `gnd[g][i]` | how many lie loose and unblocked in `g`'s world (an ordinary item: their own drop before its swap, one given back) | the engine's references |
| `limbo[g][i]` | taken by the engine's pickup, not yet in the inventory, no longer tracked | `Drops.cpp:924-929` ("gone from the world, but not (yet) to us") |
| `cState[g]` | `in` (welcomed), `joining` (hello sent), `out` (no link) | `Session.cpp` `welcomed`, `OnDisconnected` 1223 |
| `pend[g]`, `pendRep[g]` | our drops settling / reported, until the server's answer | `Drops.cpp` `Pending` 119-132 |
| `lyingV[g]` | what lies in the session as our game heard it | `Drops.cpp` `lying` 135 |
| `copies[g]` | blocked copies placed in our world | `Drops.cpp` `copies` 147, `PlaceCopies` 590 |
| `claims[g]` | claims waiting for an answer | `DropBook::Claims` (`DropBook.h:231`) |
| `unconf[g]` | our swapped drops not yet heard of as lying | `DropBook::Unconfirmed` (`DropBook.h:512`) |
| `picked[g]` | copies picked up past a block that failed | `Drops.cpp` `pickedUnblocked` 167, 1033-1037 |
| `taking[g]`, `takeSt[g]` | the one take being finished, and how far the engine got | `Drops.cpp` `Take` 170-182, `StartTake` 861, `FinishTake` 910 |
| `made[g]`, `took[g]` | our world's record of the session's transfers | `DropBook::Record` (`DropBook.h:551`) |
| `dItem[n]`, `dOwner[n]`, `nextD` | which item drop `n` is, whose | `DroppedItem` (`Protocol.h:1370`) |
| `sIn[g]` | the server has `g` welcomed | `Server.cpp` `Player::welcomed` |
| `sBook[n]`, `sTaker[n]` | the server's book: `offer`, `lying`, `taken` (by `sTaker`) or `none` | `DropStore` `offers`/`lying`/`taken` (`DropStore.h:361-364`) |
| `c2s[g]`, `s2c[g]` | the two directions of `g`'s link | `SteamTransport.cpp`, `Net.cpp` |
| `nClaims`, `nDisc` | bounds: claims sent, link failures | - |

### Actions

| Action | Code |
| --- | --- |
| `DropItem`, `ReportDrop` | `Drops.cpp` `NoticeDrops` 745-803, `SettleDrops` 814-853 |
| `LocalPickup` (our player picks up an ordinary item in their own world) | the engine; `SettleDrops` 821-823 forgets an unreported drop |
| `PlaceCopy` | `PlaceCopies` 590-646 (range left out: a copy may simply not be placed yet) |
| `Claim`, `ClaimAgain` | `NoticeActivations` 1015-1046, `DropBook::Claims` (retry after 5 s, `DropBook.h:234-246`) |
| `UnblockedPickup` (switch `Unblocked`) | `NoticeActivations` 1033-1040 |
| `EngineTake`, `EngineLate` (switch `LateEngine`), `EngineLateArrive`, `LimboArrive` | the engine's pickup asked by `StartTake` 875-877 and `FinishTake` 924-933 |
| `FinishTake`, `FailTake` | `FinishTake` 910-944, `RecordTake` 886, `FailTake` 901 |
| `RecvWelcome` | `Session.cpp` 518-541, `Drops::OnWelcome` 1534-1547 (sends the record) |
| `RecvPlaced` | `Drops::OnPlaced` 1335-1394 (our pending drop is swapped and confirmed, or kept) |
| `RecvGone` | `Drops::OnGone` 1396-1480, `StartTake` 861-878, `TakeBack` 953 |
| `RecvList` | `Drops::OnList` 1482-1500 |
| `SrvHello` | `Server.cpp` `welcome` 5206-5225 (a hello again leaves first: `leave` 1737, `DropOffers` 1785) |
| `SrvReport` | `handleReportDrop` 3637-3684, `DropStore::Add` |
| `SrvPlaced`, `SrvKept`, `SrvClaim`, `SrvGiveBack` | `handleClaimDrop` 3686-3722, `DropStore::Confirm`, `Keep`, `Take`, `GiveBack` |
| `SrvRecord` | `answerDropRecord` 3724-3767, `DropStore::Reconcile` (`DropStore.h:190-252`) |
| `ClientDrop` | the client's 20 s timeout or the host's goodbye (`SteamTransport.cpp:290-316`) -> `Session.cpp` `OnDisconnected` 1223 -> `Drops::Reset` 1671-1688: `GiveBackUnconfirmed` 712-729, `DiscardCopies` 1556-1589, `OnGameLoaded` 1591-1627, `outgoing.clear()` 1681. What the server sent and the game hadn't read is lost; what the game sent may still reach a server that still has it. |
| `ServerDrop` | the server's 20 s timeout (`SteamTransport.cpp:177-183`) -> `leave` (`DropOffers`). What the game sent and the server hadn't read is lost. |
| `Rejoin` | a new hello. Steam keeps one connection per friend, so a hello reaching a server that still has us comes after what we sent before it (`Server.cpp:5206-5212`); with ENet the old connection's messages can be lost instead, which `ServerDrop` before `Rejoin` covers. |

A player whose link fails is out of the session until they rejoin, and `MaxDisconnects` bounds the failures: one is
counted per episode, whichever end notices first.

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
- `NoDupeEver` (not in the configs): never kept in two games even for a moment. It fails on harmless transients (an
  unblocked pickup taken back once the answer comes), which is why the main properties are judged at rest. A player
  who stays away for good is not at rest; rejoining is always possible and changes nothing that matters here.

### Left out

Loading a save (the record after a load works as after a welcome; a save holds a pending take's or an unblocked
pickup's state as it stood); the server's refusals past its share (`kFull`, `kOwnerFull`: the giver keeps the item);
gifts in containers (`bContainerGifts`); scrapping a copy in workshop mode; another character's world; the session file
and a server restart; copies' range, placement and block timing (a copy may simply not be placed yet); `TakeBack`
failing (counted as `dupRisk` in the code; the model takes it back whenever the item is there).

## ItemPickup: findings

The traces are in `traces/` (each step shows only the variables it changed). "Fixes" in a `.cfg` turns on a
suggested fix (see `Fixes` in the spec), so that one finding doesn't hide the next. None of this was tried in a game:
each finding is a sequence of events the code allows, and how likely each event is says how likely the finding is.

### 1. A give-back while the friend takes it (known: DESIGN.md, "Left open")

`ItemPickup.cfg`, `NoDupeAtRest`. Two-player, one item, one link failure:

1. p1 drops the item; it comes to rest and is reported (`SettleDrops` 814-853). The server offers it to p1 alone
   (`handleReportDrop` 3637-3684, `DropStore::Add`).
2. p1's game swaps it for a copy: the real item is deleted, `record.Made`, `kPlaced` sent, the drop kept in
   `Unconfirmed` (`OnPlaced` 1335-1394).
3. p1's link fails at p1's end (its 20 s timeout). `Drops::Reset` gives every unconfirmed drop back to p1's world and
   unmakes it in the record (`GiveBackUnconfirmed`, `Drops.cpp:712-729`): the item lies at p1's feet again, a real one.
4. The server still has p1 and reads the `kPlaced` p1 sent before: the drop lies in the session for everyone
   (`DropStore::Confirm`, `Server.cpp:3701-3707`).
5. p2 places a copy, claims it and is granted it (`DropStore::Take`), and finishes the take.
6. p1 rejoins. The hello on the same connection makes the server `leave` and welcome again (`Server.cpp:5206-5225`);
   p1's record lacks the drop, so the server counts `dupRisk` (`DropStore.h:245-247`) and can't undo p2's take.

At rest: p1 has the item on the ground, p2 in the inventory. The window is the time between the server confirming the
drop and p1's record arriving, while p1 is away; DESIGN.md already lists it.

Suggested fix (`Fixes = {"offers"}`): treat a swapped drop as gone from the giver's world, as a gift is: no give-back on
reset, `made` kept, and the server keeps a loose offer when its giver leaves (`DropOffers` keeps it, as it does a
held one); the giver's next record then confirms it (lying) or, if the swap never happened, withdraws it. TLC finds no
loss or dupe from this with the other fixes on (`ItemPickup_Fixed.cfg`).

### 2. A second grant overwrites the take being finished (new)

`ItemPickup_TakeOverwrite.cfg` (loss) and `ItemPickup_TakeOverwriteDupe.cfg` (dupe, no link failure). `Drops::StartTake`
(`Drops.cpp:861-878`) sets `taking = Take{...}` whatever it held. `taking` is one slot, and a take stays in it until
`FinishTake` (`Drops.cpp:910-944`) sees the item in the inventory, which is a later frame (it checks every
`TAKE_EVERY` = 250 ms, up to `TAKE_TRIES` = 4). `OnGone` only skips a grant for the drop already being taken
(`Drops.cpp:1444`), not for another. So a player who presses Take on two copies within about a second (two items they
dropped side by side, or a pile a friend dropped) can have the second grant arrive while the first take is still in
`taking`, and the first take is dropped:

- if the first item already reached the inventory, it is never recorded (`RecordTake` 886 not called). The trace with
  no link failure (`TakeOverwriteDupe`, 34 steps): p1 presses Take on two copies and, 5 s later with no answer
  (`DropBook::Claims`, `DropBook.h:234-246`), presses the first again. The server grants the first; p1's engine picks
  it up; the second grant overwrites `taking`; the second take finishes. Then the server answers the repeated claim
  with the same grant (`Server.cpp:3715-3721`: someone's already, naming the taker). `OnGone` sees a grant to us that
  isn't `ours` (the claim was answered) and isn't in the record, so it sends `kGiveBack` (`Drops.cpp:1449-1457`): the
  item lies there again for everyone while p1 has it. Without the repeated claim, the same happens at p1's next welcome
  or load: the record lacks the take, and `Reconcile` returns it (`DropStore.h:238-243`).
- if the engine hadn't finished the first pickup (the reason `FinishTake` tries again), nobody tries again: the copy
  stays in p1's world, blocked and no longer in `copies`, while the server says p1 took it. The trace
  (`TakeOverwrite`, 27 steps) ends with the item in no inventory and lying nowhere: a loss (until p1 rejoins or loads,
  when the record, lacking it, returns it).

Suggested fix (`Fixes` `"takequeue"`): don't start a take while another is being finished: keep the grant (a queue of
grants, or keep the copy and its grant and start it once `taking` is empty), or finish and record the current take
first. The model's fix makes such a grant wait.

### 3. A copy picked up past a failed block is kept through a link failure (new)

`ItemPickup_Unblocked.cfg` (switch `Unblocked`), 15 steps. When a copy's block hadn't taken, the press picks it up and
the game claims it and notes it in `pickedUnblocked` (`Drops.cpp:1034-1040`); `OnGone` then records it (ours) or takes
it back out of the inventory (someone else's, `Drops.cpp:1465-1474`). But `Drops::Reset` clears `pickedUnblocked`
(`OnGameLoaded`, `Drops.cpp:1598`) without taking the item back or recording it. Trace: p1's drop is confirmed, p1's
own copy is picked up unblocked and claimed, the link fails before the answer; at the rejoin the record has the drop as
made and not taken, so the server lays it out for everyone (here confirming p1's offer, `Reconcile`), while p1 has it in
the inventory. The same holds for a friend's drop: the grant to them is lost with the link, their record lacks it, and
`Reconcile` returns it (`DropStore.h:238-243`). A load does the same (the save holds the item, and the claim is
forgotten). How often a block fails is the engine's; the code counts and logs the pickups (`Drops.cpp:1036`).

Suggested fix (`"unblocked"`): on reset (and before a load replaces the world), take every `pickedUnblocked` item back
out of the inventory (`TakeBack`), as `OnGone` does for someone else's grant; or block saves while one is outstanding.

### 4. A take given up while its item is on its way (hypothesis)

`ItemPickup_Late.cfg` (switch `LateEngine`), 19 steps. `FinishTake` judges a take done only when the copy has left the
world and the player's count of its base rose by the drop's count (`DropBook::JudgeTake`, `DropBook.h:161`). If that
hasn't happened after `TAKE_TRIES`, `FailTake` sends `kGiveBack` (`Drops.cpp:901-908, 936-941`), even when the copy is
already gone from the world (`Drops.cpp:927-928`, "gone from the world, but not (yet) to us"). If the item then counts
in the inventory, it is in two places. The model's version is the engine delivering late; a likelier one in play is the
count: a player who uses, drops or fires items of the same base in that second (taking ammo of the type they are firing,
a stimpak used at once) keeps the count from rising by the drop's count, so the take is judged not done and given back
though the item came. Whether either happens is the engine's and the player's; it needs a game test.

Suggested fix (`"late"`): don't give back a take whose copy has left the world; wait for it (and record it as taken at
reset), and judge the take by the item itself (the copy's reference in the inventory, or the stack `ItemCopies` finds)
rather than by the count. The code's reason for the count, a copy whose cell unloaded, would need its own check
(the copy's reference unloaded, not taken).

### What the fixes give

`ItemPickup_Fixed.cfg` turns on the four fixes and both switches: TLC finds no dupe, no loss and no view that differs
at rest. Its claim bound is 2, not 3: with 3 the run did not finish in 10 minutes.

### Seen, and left as they are

- A player who is granted a take and whose link fails before the grant arrives has the item nowhere until they come
  back (their record lacks it, and `Reconcile` returns it, `DropStore.h:238-243`). One who never comes back leaves it
  `taken` by them for good. The properties are judged at rest, which a player who stays away is not.
- Dropping or using an unblocked pickup before its answer (then `TakeBack` fails and the code counts `dupRisk`,
  `Drops.cpp:1469-1472`) is not modelled.

## LoosePickup: findings

All three are dupes of the same kind: a pickup is the engine's, at once, and the report comes after, so anything that
loses or ignores the report leaves the item in the picker's inventory and in the other worlds.

- A. Two pickups before either hears of the other (`LoosePickup_Race.cfg`, 11 steps): the server keeps the first and
  ignores the second (`handlePickup`, `Server.cpp:3301-3304`); the second picker's game leaves the one it carries alone
  (`WorldSync.cpp:2593`). Both carry it. Known: DESIGN.md ("Only the first picker is kept", rare). Suggested fix: the
  server answers an ignored report to its sender, whose game takes the item back out of the inventory (as drops do with
  `TakeBack`), or offers it to the first picker.
- B. A pickup while out of the session (`LoosePickup_Offline.cfg`, one picker, 15 steps): the report is made but not sent
  (`SendWorldEvents`, `Session.cpp:1338-1345`, takes the packets out and sends them only while welcomed, and not in the
  opening), so after the rejoin the friend's world still has the item. The window is a reconnect: the 20 s before the
  game notices the link is gone, and the time until the next welcome. Suggested fix: keep pickup reports made while not
  welcomed and send them after the next welcome in the same session (the server ignores repeats).
- C. A report the server drops (`LoosePickup_Budget.cfg`, 7 steps): `allowEvent` (500 events/s, `Server.cpp:1175-1190`),
  `withinShare` and `maxWorldEntries` (`Server.cpp:3298-3304`) drop it silently. Drops are outside the event budget for
  this reason (DESIGN.md, "Reports and claims are not counted against the server's event budget"); pickups are not.
  Suggested fix: count pickups outside the budget too, or answer a dropped one to its sender.

## LoosePickup: what is modelled

Every game holds its own copy of a placed reference (`lies[g][i]`). A pickup is the engine's, at once, in the picker's
world (`has[g][i]`); WorldSync pairs it with the activation and queues `kReportPickup` (`WorldSync.cpp` `MatchPickups`
1858-1880), which goes only while welcomed (`Session.cpp` `SendWorldEvents` 1338-1345). The server keeps the first
report of each reference (`handlePickup`, `Server.cpp:3297-3311`; `picker[i]`) and relays it to the others, whose games
disable their reference if it lies there and leave one in an inventory alone (`TryApplyPickup`, `WorldSync.cpp:2548-2610`).
A joiner's world state lists the session's pickups less its own (`Server.cpp:1318-1326`). `Budget` lets the server drop a
report (`allowEvent` 1175-1190, `withinShare`, the table's size). `Pickers` limits who picks up (one player rules the race
out, to see the other causes on their own). Invariants: at rest, an item someone carries is carried by nobody else and
lies in no game (`NoDupeAtRest`), and one nobody carries still lies everywhere (`NoLossAtRest`).
