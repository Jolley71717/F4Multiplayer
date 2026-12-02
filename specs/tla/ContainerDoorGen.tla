--------------------------- MODULE ContainerDoorGen ---------------------------
(***************************************************************************)
(* Test vectors for the real code, from ContainerDoor's behaviours         *)
(* (README.md, "Model-driven tests of the code").                          *)
(*                                                                          *)
(* ContainerDoor's Next, each action with an entry in a history: the       *)
(* action, whose, the message it read or sent, and the state after it:     *)
(* each game's copy of the container and what its player carries, each    *)
(* game's door, what its watcher last said or took and what it last heard; *)
(* the server's door; and what each game was sent in a server's step.     *)
(* A friend's door report a game refuses is an action of its own          *)
(* ("refuse"): the code decides it from where the friend stands, which    *)
(* the replay can't see. TLC's simulation prints the history of each       *)
(* behaviour once it ends (nothing is enabled, or GenLen steps);           *)
(* tools/tla/vectors.py turns the printed histories into                   *)
(* tests/ContainerDoorVectors.h, which tests/ContainerDoorReplayTests.cpp  *)
(* replays on the real LootSync, DoorShare and Server.                     *)
(*                                                                          *)
(* GenNext is Next with a history entry on each disjunct: a change to     *)
(* Next must be made here too (vectors.py --check then fails until the    *)
(* vectors are made again). Fix "recheck" isn't in the code: no model     *)
(* here has it.                                                             *)
(***************************************************************************)
EXTENDS ContainerDoor

CONSTANT GenLen   \* a behaviour's history is printed at this many steps, if it hasn't ended before

VARIABLE hist

genVars == <<vars, hist>>

NoMsg == Msg("none", 0, None)

\* What game q was sent in a server's step (a server's step only appends to s2c).
Sent(q) == SubSeq(s2c'[q], Len(s2c[q]) + 1, Len(s2c'[q]))

Entry(a, g, m, srv) ==
    [a |-> a, g |-> g, m |-> m,
     cnt |-> cnt', inv |-> inv', door |-> door', lastSent |-> lastSent', heard |-> heard', sDoor |-> sDoor',
     sent |-> [q \in Players |-> IF srv THEN Sent(q) ELSE << >>]]

Log(a, g, m, srv) == hist' = Append(hist, Entry(a, g, m, srv))

GenInit == Init /\ hist = << >>

\* RecvDoor's two ways: the report refused (a friend's, not near the door here), or taken.
Refused(g) == Head(s2c[g]).p # None /\ Refusals /\ UNCHANGED <<door, heard, lastSent>>
Taken(g) ==
    LET m == Head(s2c[g]) IN
       /\ heard'[g] = m.d
       /\ (m.p # None \/ heard[g] # m.d) => door'[g] = m.d /\ lastSent'[g] = m.d

GenNext ==
    /\ Len(hist) < GenLen
    /\ \E g \in Players :
          \/ Take(g) /\ Log("take", g, MMove(-1), FALSE)
          \/ Put(g) /\ Log("put", g, MMove(1), FALSE)
          \/ SrvMove(g) /\ Log("move", g, Head(c2s[g]), TRUE)
          \/ RecvChanged(g) /\ Log("changed", g, Head(s2c[g]), FALSE)
          \/ Toggle(g) /\ Log("toggle", g, NoMsg, FALSE)
          \/ Look(g) /\ Log("look", g, MReport(door[g]), FALSE)
          \/ SrvReport(g) /\ Log("report", g, Head(c2s[g]), TRUE)
          \/ SrvRepeat(g) /\ Log("repeat", g, NoMsg, TRUE)
          \/ RecvDoor(g) /\ Refused(g) /\ Log("refuse", g, Head(s2c[g]), FALSE)
          \/ RecvDoor(g) /\ Taken(g) /\ Log("door", g, Head(s2c[g]), FALSE)

GenSpec == GenInit /\ [][GenNext]_genVars

\* An invariant that is always TRUE: it prints the history at the end of a behaviour (TLC's -simulate).
ShowHistory == ~ENABLED GenNext => PrintT(<<"VECTOR", hist>>)
ShowIfAny == hist # << >> => ShowHistory
=============================================================================
