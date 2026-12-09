--------------------------- MODULE ItemPickupGen ---------------------------
(***************************************************************************)
(* Test vectors for the real server, from ItemPickup's behaviours          *)
(* (README.md, "Model-driven tests of the code").                          *)
(*                                                                          *)
(* ItemPickup's Next as it is, plus a history of the server's steps: what  *)
(* it read from whom, the book after it, and what each game was sent. A    *)
(* step is the server's when it read the head of a game's link or stopped  *)
(* hearing a game; every other step leaves the history alone. TLC's        *)
(* simulation prints the history of each behaviour once it ends (nothing   *)
(* is enabled, or GenLen server steps); tools/tla/vectors.py turns         *)
(* the printed histories into the replay file tests/ItemPickupReplay*.cpp  *)
(* reads, which drives the real DropStore and the real Server with them.   *)
(***************************************************************************)
EXTENDS ItemPickup

CONSTANT GenLen   \* a behaviour's history is printed at this many server steps, if it hasn't ended before

VARIABLE hist

genVars == <<vars, hist>>

None == Msg("none", 0, NoP, {}, {})

\* What game q was sent in this step (a server step only appends to s2c).
Sent(q) == SubSeq(s2c'[q], Len(s2c[q]) + 1, Len(s2c'[q]))

Entry(a, g, m) ==
    [a |-> a, g |-> g, m |-> m,
     sIn |-> sIn,                                   \* before the step: whom the server has welcomed
     reach |-> [q \in Players |-> Reaches(q)'],     \* after the step: whose game hears what the server sent in it
     book |-> sBook', taker |-> sTaker', owner |-> dOwner',
     sent |-> [q \in Players |-> Sent(q)]]

\* The server's step of this transition, if it is one (TRUE when it isn't: hist stays).
Record ==
    IF \E g \in Players : sIn[g] /\ ~sIn'[g]
       THEN LET g == CHOOSE g \in Players : sIn[g] /\ ~sIn'[g]
            IN hist' = Append(hist, Entry("leave", g, None))
    ELSE IF \E g \in Players : c2s[g] # << >> /\ c2s'[g] = Tail(c2s[g])
       THEN LET g == CHOOSE g \in Players : c2s[g] # << >> /\ c2s'[g] = Tail(c2s[g])
                m == Head(c2s[g])
            IN hist' = Append(hist, Entry(IF ~sIn[g] /\ m.t # "hello" THEN "ignore" ELSE m.t, g, m))
    ELSE UNCHANGED hist

GenInit == Init /\ hist = << >>
GenNext == Len(hist) < GenLen /\ Next /\ Record
GenSpec == GenInit /\ [][GenNext]_genVars

\* An invariant that is always TRUE: it prints the history at the end of a behaviour (TLC's -simulate).
ShowHistory == ~ENABLED GenNext => PrintT(<<"VECTOR", hist>>)

\* Only behaviours that reach the server: one with no server step says nothing.
ShowIfAny == hist # << >> => ShowHistory
=============================================================================
