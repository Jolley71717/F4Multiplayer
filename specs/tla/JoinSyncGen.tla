---------------------------- MODULE JoinSyncGen ----------------------------
(***************************************************************************)
(* Test vectors for the real code, from JoinSync's behaviours              *)
(* (README.md, "Model-driven tests of the code").                          *)
(*                                                                          *)
(* JoinSync's Next, each action with an entry in a history: the action,   *)
(* whose, the message it read or sent (a game's own), and the state after *)
(* it: each game's count, what waits, its request and what its world has; *)
(* the server's log, what the file holds, whom it has welcomed and what   *)
(* it owes; and what each game was sent in a server's step. TLC's          *)
(* simulation prints the history of each behaviour once it ends (nothing  *)
(* is enabled, or GenLen steps); tools/tla/vectors.py turns the printed    *)
(* histories into tests/JoinSyncVectors.h, which                          *)
(* tests/JoinSyncReplayTests.cpp replays on the real ledger and LootSync  *)
(* (the games' steps) and on the real Server (the server's).              *)
(*                                                                          *)
(* GenNext is Next with a history entry on each disjunct: a change to     *)
(* Next must be made here too (vectors.py --check then fails until the    *)
(* vectors are made again).                                                 *)
(***************************************************************************)
EXTENDS JoinSync

CONSTANT GenLen   \* a behaviour's history is printed at this many steps, if it hasn't ended before

VARIABLE hist

genVars == <<vars, hist>>

NoMsg == Msg("none", 0, 0, << >>, 0)

\* What game q was sent in a server's step (a server's step only appends to s2c; SrvRestart empties it: nothing sent).
Sent(q) == IF Len(s2c'[q]) >= Len(s2c[q]) THEN SubSeq(s2c'[q], Len(s2c[q]) + 1, Len(s2c'[q])) ELSE << >>

Entry(a, g, m, srv) ==
    [a |-> a, g |-> g, m |-> m,
     sIn0 |-> sIn,                                        \* before the step: whom the server had welcomed
     cState |-> cState', next |-> next', req |-> req', has |-> has',
     ahead |-> [q \in Players |-> {x[1] : x \in ahead'[q]}],
     log |-> log', saved |-> saved', owed |-> owed',
     sent |-> [q \in Players |-> IF srv THEN Sent(q) ELSE << >>],
     reach |-> [q \in Players |-> Reaches(q)']]          \* after the step: whose game hears what the server sent in it

Log(a, g, m, srv) == hist' = Append(hist, Entry(a, g, m, srv))

GenInit == Init /\ hist = << >>

GenNext ==
    /\ Len(hist) < GenLen
    /\ \/ SrvWrite /\ Log("write", Host, NoMsg, TRUE)
       \/ SrvRestart /\ Log("restart", Host, NoMsg, FALSE)
       \/ \E g \in Players :
             \/ Make(g) /\ Log("make", g, MReport(nMade + 1), FALSE)
             \/ RecvLive(g) /\ Log("live", g, Head(s2c[g]), FALSE)
             \/ RecvWelcome(g) /\ Log("welcome", g, Head(s2c[g]), FALSE)
             \/ RecvWorld(g) /\ Log("world", g, Head(s2c[g]), FALSE)
             \/ AskGap(g) /\ Log("ask", g, MGap(next[g], runOf[g]), FALSE)
             \/ ClientDrop(g) /\ Log("cdrop", g, NoMsg, FALSE)
             \/ Rejoin(g) /\ Log("rejoin", g, MHello(next[g], runOf[g]), FALSE)
             \/ SrvReport(g) /\ Log("report", g, Head(c2s[g]), TRUE)
             \/ SrvHello(g) /\ Log("hello", g, Head(c2s[g]), TRUE)
             \/ SrvGap(g) /\ Log("gap", g, Head(c2s[g]), TRUE)
             \/ SrvPayOwed(g) /\ Log("pay", g, NoMsg, TRUE)
             \/ ServerDrop(g) /\ Log("leave", g, NoMsg, TRUE)

GenSpec == GenInit /\ [][GenNext]_genVars

\* An invariant that is always TRUE: it prints the history at the end of a behaviour (TLC's -simulate).
ShowHistory == ~ENABLED GenNext => PrintT(<<"VECTOR", hist>>)
ShowIfAny == hist # << >> => ShowHistory
=============================================================================
