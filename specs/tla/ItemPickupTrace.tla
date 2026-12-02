--------------------------- MODULE ItemPickupTrace ---------------------------
(***************************************************************************)
(* Does a real run fit ItemPickup? (README.md, "Checking a real run")      *)
(*                                                                          *)
(* tools/tla/logtrace.py reads the "[tla]" lines of a run's logs (each      *)
(* game's plugin log and the server's) and writes ItemPickupTraceLog.tla:   *)
(* one sequence of events per process (TrLog[0] the server's, TrLog[g]     *)
(* game g's), each event with its time. A behaviour here is one of         *)
(* ItemPickup's in which every step either takes the next event of one     *)
(* process, and is the ItemPickup action that event names with the effect  *)
(* it says, or is one of the steps no log shows (Silent). Processes are    *)
(* interleaved as TLC likes, within Tol ms of the logs' clocks: an event   *)
(* may come before another process's only if it is at most Tol ms later.   *)
(* The links (ItemPickup's c2s and s2c) do the rest: a message is read     *)
(* only after it was sent, in order.                                        *)
(*                                                                          *)
(* TLC's answer (logtrace.py says it in words):                             *)
(*   - TraceDone violated: every event of every log was matched: the run   *)
(*     fits the model, and ItemPickup's invariants held all along it (an   *)
(*     invariant violated first is a dupe or a loss the model judges so).  *)
(*   - no error: no behaviour of the model matches the logs to the end;    *)
(*     logtrace.py finds the longest matched prefix and names the first    *)
(*     event that doesn't fit.                                              *)
(***************************************************************************)
EXTENDS ItemPickup, ItemPickupTraceLog

CONSTANTS
    Tol,      \* how far apart (ms) the logs' clocks may be
    Upto      \* events of each log to match (logtrace.py lowers it to find the first that doesn't fit)

VARIABLE lc   \* lc[p]: the next event of process p's log (0: the server, g: game g)

Procs == DOMAIN TrLog
Ev(p) == TrLog[p][lc[p]]
Pending(p) == lc[p] <= Len(TrLog[p]) /\ lc[p] <= Upto[p]

\* p's next event may go now: no other process has a pending event more than Tol ms before it.
\* (IF, not \/: TLC tries both sides of a disjunction in a step, so Ev(q) would be read past the end of q's log)
InTime(p) == \A q \in Procs \ {p} : IF Pending(q) THEN Ev(q).ts + Tol >= Ev(p).ts ELSE TRUE

Taker(x) == IF x = 0 THEN NoP ELSE x

-----------------------------------------------------------------------------
(* ---- a game's event (src/game/Drops.cpp, src/net/Session.cpp: "[tla] g ...") ---- *)

GameStep(g, e) ==
    CASE e.e = "hello"     -> Rejoin(g)
      [] e.e = "welcome"   -> RecvWelcome(g) /\ cState[g] = "joining" /\ made[g] = e.a /\ took[g] = e.b
      [] e.e = "drop"      -> DropItem(g, e.i) /\ nextD = e.n
      [] e.e = "report"    -> ReportDrop(g, e.n)
      \* picked up again before it was reported (or scrapped, which the model has as a pickup)
      [] e.e = "unreported" -> e.n \in pend[g] \ pendRep[g] /\ LocalPickup(g, dItem[e.n])
      [] e.e = "claim"     -> Claim(g, e.n) \/ ClaimAgain(g, e.n)
      \* a press that picks the copy up claims it unless a claim is waiting (a retry then is outside the model)
      [] e.e = "unblocked" -> UnblockedPickup(g, e.n) /\ (e.r = "claim") = (e.n \notin claims[g])
      [] e.e = "took"      -> taking[g] = e.n /\ FinishTake(g)
      [] e.e = "takefail"  -> taking[g] = e.n /\ FailTake(g)
      [] e.e = "placed"    -> /\ s2c[g] # << >> /\ Head(s2c[g]) = MDropPlaced(e.n)
                              /\ RecvPlaced(g)
                              /\ IF e.r = "swapped" THEN e.n \in made'[g] \ made[g]
                                 ELSE IF e.r = "kept" THEN e.n \in pend[g] /\ e.n \notin made'[g]
                                 ELSE e.n \notin pend[g]   \* "lying": someone else's, or ours heard again
      [] e.e = "gone"      -> /\ s2c[g] # << >> /\ Head(s2c[g]) = MGone(e.n, Taker(e.p))
                              /\ RecvGone(g)
                              /\ e.r = "started" => taking'[g] = e.n
                              /\ e.r = "giveback" => taking'[g] # e.n
      [] e.e = "list"      -> s2c[g] # << >> /\ Head(s2c[g]) = MList(e.a) /\ RecvList(g)
      [] e.e = "reset"     -> /\ ClientDrop(g)
                              /\ e.r = "none" => taking[g] = 0
                              /\ e.r = "took" => taking[g] = e.n /\ e.n \in took'[g]
                              /\ e.r = "failed" => taking[g] = e.n /\ e.n \notin took'[g]
      [] OTHER             -> FALSE

(* ---- the server's event (common/Server.cpp: "[tla] s ...") ---- *)

SrvStep(e) ==
    LET g == e.p IN
    CASE e.e = "hello"    -> SrvHello(g)
      [] e.e = "leave"    -> ServerDrop(g)
      [] e.e = "report"   -> /\ c2s[g] # << >> /\ Head(c2s[g]) = MReport(e.n)
                             /\ (e.r = "added") = (sBook[e.n] = "none")
                             /\ SrvReport(g)
      [] e.e = "take"     -> /\ c2s[g] # << >> /\ Head(c2s[g]) = MTake(e.n)
                             /\ (e.r = "granted") = (sBook[e.n] = "lying")
                             /\ SrvClaim(g)
      [] e.e = "placed"   -> /\ c2s[g] # << >> /\ Head(c2s[g]) = MPlacedC(e.n)
                             /\ (e.r = "laid") = (sBook[e.n] = "offer" /\ dOwner[e.n] = g)
                             /\ SrvPlaced(g)
      [] e.e = "kept"     -> /\ c2s[g] # << >> /\ Head(c2s[g]) = MKept(e.n)
                             /\ (e.r = "kept") = (sBook[e.n] = "offer" /\ dOwner[e.n] = g)
                             /\ SrvKept(g)
      [] e.e = "giveback" -> /\ c2s[g] # << >> /\ Head(c2s[g]) = MGiveBack(e.n)
                             /\ (e.r = "laid") = (sBook[e.n] = "taken" /\ sTaker[e.n] = g)
                             /\ SrvGiveBack(g)
      [] e.e = "record"   -> /\ c2s[g] # << >> /\ Head(c2s[g]) = MRecord(e.a, e.b)
                             /\ SrvRecord(g)
      [] OTHER            -> FALSE

\* The steps no log shows: the engine's pickups, our player picking up an ordinary item in their own world (one that
\* forgets a drop not yet reported is logged, "unreported"), copies placed (by range), and a packet from a player the
\* server no longer has (each handler's `welcomed` check returns before its line).
\* Lost on the closed connection: what the server sent a game between that game dropping its link and the server
\* reading its new hello went down the old connection (README.md, "A note on the link model": ItemPickup's Reaches
\* lacks this, so its server delivers those to the rejoined game ahead of the welcome). Anything in a joining game's
\* link ahead of the welcome is such a message: ClientDrop empties the link, and SrvHello puts the welcome after them.
Stale(g) ==
    /\ cState[g] = "joining"
    /\ s2c[g] # << >>
    /\ Head(s2c[g]).t # "welcome"
    /\ s2c' = [s2c EXCEPT ![g] = Tail(@)]
    /\ UNCHANGED <<world, client, drops, server, c2s, counts>>

Silent ==
    \/ \E g \in Players, i \in Items :
          \/ LocalPickup(g, i) /\ ~\E n \in pend[g] \ pendRep[g] : dItem[n] = i
          \/ LimboArrive(g, i)
    \/ \E g \in Players, n \in DropIds : PlaceCopy(g, n)
    \/ \E g \in Players : EngineTake(g) \/ EngineLate(g) \/ EngineLateArrive(g) \/ SrvIgnore(g) \/ Stale(g)

-----------------------------------------------------------------------------
\* The model's state before the logs begin: no game in the session yet, each item in its first giver's inventory.
TraceInit ==
    /\ inv = [g \in Players |-> [i \in Items |-> IF TrOwner[i] = g THEN 1 ELSE 0]]
    /\ gnd = [g \in Players |-> [i \in Items |-> 0]]
    /\ limbo = [g \in Players |-> [i \in Items |-> 0]]
    /\ cState = [g \in Players |-> "out"]
    /\ pend = [g \in Players |-> {}]
    /\ pendRep = [g \in Players |-> {}]
    /\ lyingV = [g \in Players |-> {}]
    /\ copies = [g \in Players |-> {}]
    /\ claims = [g \in Players |-> {}]
    /\ unconf = [g \in Players |-> {}]
    /\ picked = [g \in Players |-> {}]
    /\ taking = [g \in Players |-> 0]
    /\ takeSt = [g \in Players |-> "none"]
    /\ made = [g \in Players |-> {}]
    /\ took = [g \in Players |-> {}]
    /\ nextD = 1
    /\ dItem = [n \in DropIds |-> NoItem]
    /\ dOwner = [n \in DropIds |-> NoP]
    /\ sIn = [g \in Players |-> FALSE]
    /\ sBook = [n \in DropIds |-> "none"]
    /\ sTaker = [n \in DropIds |-> NoP]
    /\ c2s = [g \in Players |-> << >>]
    /\ s2c = [g \in Players |-> << >>]
    /\ nClaims = 0
    /\ nDisc = 0
    /\ lc = [p \in Procs |-> 1]

TraceNext ==
    \/ \E p \in Procs :
          /\ Pending(p)
          /\ InTime(p)
          /\ IF p = 0 THEN SrvStep(Ev(p)) ELSE GameStep(p, Ev(p))
          /\ lc' = [lc EXCEPT ![p] = @ + 1]
    \/ Silent /\ UNCHANGED lc

TraceSpec == TraceInit /\ [][TraceNext]_<<vars, lc>>

AllDone == \A p \in Procs : ~Pending(p)

\* Violated once every event (up to Upto) is matched: the run fits.
TraceDone == ~AllDone

\* Where a run that fits may end: no item keepable in two games, and none in two places (or in none) at rest. Steps
\* no log shows may follow the last event (an engine pickup landing, say).
CleanEnd ==
    /\ \A i \in Items : Held(i) <= 1
    /\ NoDupeAtRest
    /\ NoLossAtRest

\* Violated once the logs are matched and the end is clean. Not violated, while TraceDone is: every behaviour of the
\* model that fits the run ends in a dupe or a loss.
NoCleanEnd == ~(AllDone /\ CleanEnd)

\* How far the logs are matched, for the trace TLC prints.
Matched == [p \in Procs |-> lc[p] - 1]
=============================================================================
