----------------------------- MODULE LoosePickup -----------------------------
(***************************************************************************)
(* Picking up a loose item a plugin placed in the world (WorldSync).        *)
(*                                                                          *)
(* Every game has its own copy of the placed reference. A pickup is the     *)
(* engine's, at once, in the picker's world; afterwards the game reports it *)
(* (kReportPickup). The server keeps the first report of each reference     *)
(* (pickedUp) and tells the others (kRefPickedUp), whose games disable      *)
(* their copy; a joiner hears the session's pickups, less its own, in its   *)
(* world state. Nobody asks first: this is report-after-the-fact.           *)
(*                                                                          *)
(* README.md maps every variable and action to the code (file:line).        *)
(***************************************************************************)
EXTENDS Naturals, Sequences, FiniteSets, TLC

CONSTANTS
    Players,         \* the games of the session (model values)
    Items,           \* placed loose items, each in every game's world at the start (model values)
    MaxDisconnects,  \* link failures in a run
    Fragile,         \* players whose link can fail
    Budget,          \* TRUE: the server may drop a report (event budget, the player's share, a full table)
    Pickers,         \* the players who pick items up in a run (Players; one of them rules the race out)
    NoP              \* no player (a model value)

VARIABLES
    lies,     \* lies[g][i]: the placed reference lies (enabled) in g's world
    has,      \* has[g][i]: how many player g carries
    cState,   \* "in", "joining", "out"
    sIn,      \* the server has g welcomed
    picker,   \* the server's pickedUp: the first reporter of item i (NoP: none)
    c2s, s2c, \* reliable, ordered links
    nDisc

vars == <<lies, has, cState, sIn, picker, c2s, s2c, nDisc>>

MReport(i)   == [t |-> "report", i |-> i, s |-> {}]   \* kReportPickup
MPicked(i)   == [t |-> "picked", i |-> i, s |-> {}]   \* kRefPickedUp
MHello       == [t |-> "hello", i |-> NoP, s |-> {}]
MWorld(s)    == [t |-> "world", i |-> NoP, s |-> s]   \* kWelcome + world state (pickedUp less the receiver's own)

Reaches(q) == sIn[q] /\ cState[q] # "out"

RECURSIVE SumP(_, _)
SumP(f, S) == IF S = {} THEN 0 ELSE LET p == CHOOSE p \in S : TRUE IN f[p] + SumP(f, S \ {p})

Init ==
    /\ lies = [g \in Players |-> [i \in Items |-> TRUE]]
    /\ has = [g \in Players |-> [i \in Items |-> 0]]
    /\ cState = [g \in Players |-> "in"]
    /\ sIn = [g \in Players |-> TRUE]
    /\ picker = [i \in Items |-> NoP]
    /\ c2s = [g \in Players |-> << >>]
    /\ s2c = [g \in Players |-> << >>]
    /\ nDisc = 0

\* Our player picks the item up (the engine, at once). WorldSync pairs it with the activation and queues the report
\* (WorldSync.cpp MatchPickups 1862-1880); it goes only while welcomed (Session.cpp SendWorldEvents 1338-1345).
Pick(g, i) ==
    /\ g \in Pickers
    /\ lies[g][i]
    /\ lies' = [lies EXCEPT ![g][i] = FALSE]
    /\ has' = [has EXCEPT ![g][i] = @ + 1]
    /\ c2s' = IF cState[g] = "in" /\ sIn[g] THEN [c2s EXCEPT ![g] = Append(@, MReport(i))] ELSE c2s
    /\ UNCHANGED <<cState, sIn, picker, s2c, nDisc>>

\* The server keeps the first report and tells the others (Server.cpp handlePickup 3297-3311). With Budget it may
\* also drop it (allowEvent 1175-1190, withinShare, maxWorldEntries).
SrvReport(g) ==
    /\ c2s[g] # << >>
    /\ Head(c2s[g]).t = "report"
    /\ c2s' = [c2s EXCEPT ![g] = Tail(@)]
    /\ LET i == Head(c2s[g]).i IN
          IF sIn[g] /\ picker[i] = NoP
             THEN \/ /\ picker' = [picker EXCEPT ![i] = g]
                     /\ s2c' = [q \in Players |-> IF Reaches(q) /\ q # g THEN Append(s2c[q], MPicked(i)) ELSE s2c[q]]
                  \/ /\ Budget
                     /\ UNCHANGED <<picker, s2c>>
             ELSE UNCHANGED <<picker, s2c>>
    /\ UNCHANGED <<lies, has, cState, sIn, nDisc>>

\* A friend's pickup: our reference is disabled if it lies here; one in an inventory, ours too, is left alone
\* (WorldSync.cpp TryApplyPickup 2548-2610; a reference not loaded yet waits, 3040-3050).
RecvPicked(g) ==
    /\ cState[g] # "out"
    /\ s2c[g] # << >>
    /\ Head(s2c[g]).t = "picked"
    /\ s2c' = [s2c EXCEPT ![g] = Tail(@)]
    /\ lies' = [lies EXCEPT ![g][Head(s2c[g]).i] = FALSE]
    /\ UNCHANGED <<has, cState, sIn, picker, c2s, nDisc>>

\* A hello: welcomed, with the session's pickups but our own (Server.cpp 1318-1326).
SrvHello(g) ==
    /\ c2s[g] # << >>
    /\ Head(c2s[g]).t = "hello"
    /\ c2s' = [c2s EXCEPT ![g] = Tail(@)]
    /\ sIn' = [sIn EXCEPT ![g] = TRUE]
    /\ s2c' = IF cState[g] # "out"
                 THEN [s2c EXCEPT ![g] = Append(@, MWorld({i \in Items : picker[i] \notin {NoP, g}}))]
                 ELSE s2c
    /\ UNCHANGED <<lies, has, cState, picker, nDisc>>

RecvWorld(g) ==
    /\ cState[g] = "joining"
    /\ s2c[g] # << >>
    /\ Head(s2c[g]).t = "world"
    /\ s2c' = [s2c EXCEPT ![g] = Tail(@)]
    /\ cState' = [cState EXCEPT ![g] = "in"]
    /\ lies' = [lies EXCEPT ![g] = [i \in Items |-> @[i] /\ i \notin Head(s2c[g]).s]]
    /\ UNCHANGED <<has, sIn, picker, c2s, nDisc>>

\* Our game's link goes (Session.cpp OnDisconnected; WorldSync::Reset). A failure the server noticed first is the same
\* one; a rejoin that fails too is one more (as in ItemPickup: this bounds the hellos on their way).
ClientDrop(g) ==
    /\ g \in Fragile
    /\ cState[g] \in {"in", "joining"}
    /\ LET another == sIn[g] \/ cState[g] = "joining"
       IN /\ another => nDisc < MaxDisconnects
          /\ nDisc' = IF another THEN nDisc + 1 ELSE nDisc
    /\ cState' = [cState EXCEPT ![g] = "out"]
    /\ s2c' = [s2c EXCEPT ![g] = << >>]
    /\ UNCHANGED <<lies, has, sIn, picker, c2s>>

ServerDrop(g) ==
    /\ g \in Fragile
    /\ sIn[g]
    /\ cState[g] = "in" => nDisc < MaxDisconnects
    /\ nDisc' = IF cState[g] = "in" THEN nDisc + 1 ELSE nDisc
    /\ sIn' = [sIn EXCEPT ![g] = FALSE]
    /\ c2s' = [c2s EXCEPT ![g] = << >>]
    /\ UNCHANGED <<lies, has, cState, picker, s2c>>

Rejoin(g) ==
    /\ cState[g] = "out"
    /\ cState' = [cState EXCEPT ![g] = "joining"]
    /\ c2s' = [c2s EXCEPT ![g] = Append(@, MHello)]
    /\ UNCHANGED <<lies, has, sIn, picker, s2c, nDisc>>

Next ==
    \/ \E g \in Players, i \in Items : Pick(g, i)
    \/ \E g \in Players :
          SrvReport(g) \/ RecvPicked(g) \/ SrvHello(g) \/ RecvWorld(g) \/ ClientDrop(g) \/ ServerDrop(g) \/ Rejoin(g)

Spec == Init /\ [][Next]_vars

Quiescent ==
    \A g \in Players : cState[g] = "in" /\ sIn[g] /\ c2s[g] = << >> /\ s2c[g] = << >>

Carried(i) == SumP([g \in Players |-> has[g][i]], Players)

\* At rest, once someone carries an item nobody else carries it and it lies in no game for another pickup.
NoDupeAtRest == Quiescent => \A i \in Items : Carried(i) <= 1 /\ (Carried(i) = 1 => \A g \in Players : ~lies[g][i])
\* ... and an item nobody carries still lies in every game (nothing taken it away for nothing).
NoLossAtRest == Quiescent => \A i \in Items : Carried(i) = 0 => \A g \in Players : lies[g][i]

Symmetry == Permutations(Players) \cup Permutations(Items)
=============================================================================
