----------------------------- MODULE PileReplay -----------------------------
(* What may leave the session's log (README.md, "Folding"): one item in one shared container, as the host's game replays the
   log after loading a save. Friends' stashes go in (in) and come back (back), others' items go in and out (put, take), all in
   one log. A friend's round in the pile, their latest entries back to where stash and share come to nothing, is folded as the
   share goes out: its entries count for nothing from then on. The host's save keeps how much of the chest came from the pile (net).

   A replay takes the save's chest, does every entry since that is still in the log, then what its own net and the session's
   differ. No take may find the chest short on the way: the taker would lose what they have.
     "untaken"  a round is folded only if nothing was taken out of the container's item during it, by whom ever.
     "net"      the save keeps its net, and what differs is done after the replay. *)
EXTENDS Integers, Sequences, FiniteSets
CONSTANTS Friends, Base0, MaxLog, MaxIn, Rules
VARIABLES log, chest, net, share, used, saves
vars == <<log, chest, net, share, used, saves>>
Rule(r) == r \in Rules
E(k, w, d) == [k |-> k, w |-> w, d |-> d, on |-> TRUE]
Init == /\ log = << >> /\ chest = Base0 /\ net = 0 /\ share = [g \in Friends |-> 0] /\ used = share
        /\ saves = {[at |-> 0, chest |-> Base0, net |-> 0]}
Add(e) == log' = Append(log, e) /\ chest' = chest + e.d
In(g) == \E d \in 1..MaxIn : Add(E("in", g, d)) /\ share' = [share EXCEPT ![g] = @ + d] /\ net' = net + d /\ UNCHANGED used
\* A put is nobody's from then on, or pays back a share that was used, or is a friend's own and their share.
Put == /\ Add(E("put", 0, 1)) /\ UNCHANGED net
       /\ \/ UNCHANGED <<share, used>>
          \/ \E g \in Friends : share' = [share EXCEPT ![g] = @ + 1] /\ UNCHANGED used
          \/ \E g \in Friends : used[g] > 0 /\ share' = [share EXCEPT ![g] = @ + 1] /\ used' = [used EXCEPT ![g] = @ - 1]
Shares == LET RECURSIVE T(_)
              T(S) == IF S = {} THEN 0 ELSE LET g == CHOOSE g \in S : TRUE IN share[g] + T(S \ {g})
          IN T(Friends)
Take == /\ chest > 0 /\ Add(E("take", 0, -1)) /\ UNCHANGED net
        /\ IF chest > Shares THEN UNCHANGED <<share, used>>
           ELSE \E g \in Friends : share[g] > 0 /\ share' = [share EXCEPT ![g] = @ - 1] /\ used' = [used EXCEPT ![g] = @ + 1]
\* The latest of g's entries, back to where they come to nothing: a round. None: 0.
RECURSIVE Round(_, _, _, _)
Round(l, g, i, sum) == IF i = 0 THEN 0
                       ELSE IF ~(l[i].on /\ l[i].w = g) THEN Round(l, g, i - 1, sum)
                       ELSE IF sum + l[i].d = 0 THEN i ELSE Round(l, g, i - 1, sum + l[i].d)
Fold(l, g) ==
    LET first == Round(l, g, Len(l), 0)
        taken == \E i \in 1..Len(l) : i > first /\ l[i].k = "take"
    IN IF first > 0 /\ (~taken \/ ~Rule("untaken"))
       THEN [i \in 1..Len(l) |-> IF i >= first /\ l[i].on /\ l[i].w = g THEN [l[i] EXCEPT !.on = FALSE] ELSE l[i]] ELSE l
Back(g) == /\ share[g] > 0
           /\ log' = Fold(Append(log, E("back", g, -share[g])), g)
           /\ chest' = chest - share[g] /\ net' = net - share[g] /\ share' = [share EXCEPT ![g] = 0] /\ UNCHANGED used
Save == /\ saves' = saves \cup {[at |-> Len(log), chest |-> chest, net |-> net]} /\ UNCHANGED <<log, chest, net, share, used>>
Next == \/ Len(log) < MaxLog /\ UNCHANGED saves /\ (Put \/ Take \/ \E g \in Friends : In(g) \/ Back(g))
        \/ Save
Spec == Init /\ [][Next]_vars

\* The replay of a save: what the chest holds after each entry, the lowest before the difference, and at the end.
RECURSIVE Replay(_, _, _, _)
Replay(i, c, n, low) ==
    IF i > Len(log) THEN [chest |-> c, net |-> n, low |-> low]
    ELSE LET e == log[i]
             d == IF e.on THEN e.d ELSE 0
         IN Replay(i + 1, c + d, IF e.w \in Friends THEN n + d ELSE n, IF c + d < low THEN c + d ELSE low)
Ran(s) == Replay(s.at + 1, s.chest, s.net, s.chest)
NeverShort == \A s \in saves : Ran(s).low >= 0
SameChest == \A s \in saves : LET r == Ran(s) IN chest = (IF Rule("net") THEN r.chest + (net - r.net) ELSE r.chest)
=============================================================================
