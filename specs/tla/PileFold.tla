------------------------------ MODULE PileFold ------------------------------
(* May the one pile's entries leave the session's log? (README.md, "Shared storage: one pile", "Folding".)

   A friend's stash goes into the host's chest as a numbered merge; their share comes back as a numbered back (out of the chest)
   and a give (into their stash). Every world that lacks one of them does it again as it is loaded, so the entries stay in the
   log for as long as a save that lacks one may be loaded. This model asks when an entry can go. One friend, the host, and
   somebody else who takes from the chest and never loads (their takes are ordinary loot and stay in the log); one kind of item;
   any save ever made can be loaded at any time. The link is atomic: SharedStorage.tla has what goes wrong on the way.

   Fold = "none"     nothing leaves the log.
          "triple"   a merge, its back and its give, all of it handed back, leave together ("they add up to nothing").
          "known"    the same, but only while no save the games know of was made between them.
          "balance"  any of the pile's entries leaves as soon as the games here have it. Each world keeps, with its save, how much
                     of its stash is in the pile by its own account (out), the host's how much of its chest came from it (net),
                     and the server the same two as they are now: a loaded world does the difference, whatever the log has. *)
EXTENDS Integers, Sequences, FiniteSets

CONSTANTS Fold, Copies, MaxSaves, MaxLoads, MaxMerges, Stash0, Found0, Base0, Uses

VARIABLES log, srv, f, h, x, fsaves, hsaves, hidden, n
vars == <<log, srv, f, h, x, fsaves, hsaves, hidden, n>>

Min(a, b) == IF a < b THEN a ELSE b
Max(a, b) == IF a > b THEN a ELSE b
Total == Stash0 + Found0 + Base0
InChest(e) == IF e.gone THEN 0 ELSE CASE e.k = "merge" -> e.n [] e.k = "back" -> -e.n [] e.k = "fix" -> e.n [] e.k = "take" -> -e.n [] OTHER -> 0
RECURSIVE Sum(_, _, _)
\* What the changes from i on do to the chest (pile: the pile's alone).
Sum(l, i, pile) == IF i > Len(l) THEN 0 ELSE (IF pile /\ l[i].k = "take" THEN 0 ELSE InChest(l[i])) + Sum(l, i + 1, pile)

\* ---- the friend's world ----
\* d of the stash goes in again: what it lacks is owed.
Goes(w, d) == LET t == Min(w.stash, d) IN [w EXCEPT !.stash = @ - t, !.owed = @ + d - t, !.out = @ + d]
\* d comes back. With "balance" what was owed of it is paid first: the stash never gave that much.
Comes(w, d) == LET o == IF Fold = "balance" THEN Min(w.owed, Max(0, w.out - d)) ELSE w.owed
               IN [w EXCEPT !.stash = @ + d - (w.owed - o), !.owed = o, !.out = @ - d]
RECURSIVE Again(_, _)
Again(w, i) ==
    IF i > Len(log) THEN [w EXCEPT !.next = i]
    ELSE LET e == log[i] IN
         Again(IF e.gone THEN w ELSE IF e.k = "merge" THEN Goes(w, e.n) ELSE IF e.k = "give" THEN Comes(w, e.n) ELSE w, i + 1)
\* A loaded world has the session's changes since: one by one from the log, or ("balance") the difference in one go. (Some from
\* the log and the rest as a difference would be wrong: a merge done again before the give that filled the stash finds it short.)
Caught(w) ==
    IF Fold # "balance" THEN Again(w, w.next)
    ELSE LET v == [w EXCEPT !.next = Len(log) + 1]
         IN IF srv.out > w.out THEN Goes(v, srv.out - w.out) ELSE IF srv.out < w.out THEN Comes(v, w.out - srv.out) ELSE v

\* ---- the server: what a world says it owes comes out of the friend's share, else of what is nobody's, else nobody pays ----
Owed(s, z) ==
    LET told == s.made + s.logged
        more == Max(0, z - told)
        less == Max(0, told - z)
        a    == Min(s.share, more)
        b    == Min(s.held - s.share, more - a)
        c    == Min(s.logged, less)
        r    == less - c
        back == Min(s.nobodys, r)   \* what was nobody's is nobody's again first
    IN [s EXCEPT !.nobodys = @ + b - back, !.share = @ - a + r - back, !.held = @ - a - b + r, !.net = @ - a - b + r, !.made = @ + a + b - r, !.logged = @ + (more - a - b) - c]
Say(k, m) == [k |-> k, n |-> m, gone |-> FALSE]
\* The host's game is here and does each change as it is numbered.
Did(w, l) == [w EXCEPT !.chest = @ + InChest(l), !.net = @ + (IF l.k = "take" THEN 0 ELSE InChest(l)), !.next = @ + 1]
Number(l) == /\ log' = Append(log, l) /\ h' = Did(h, l)

Init ==
    /\ log = << >>
    /\ srv = [share |-> 0, held |-> Base0, out |-> 0, net |-> 0, made |-> 0, nobodys |-> 0, logged |-> 0, pend |-> 0]
    /\ f = [stash |-> Stash0, ground |-> Found0, owed |-> 0, out |-> 0, next |-> 1]
    /\ h = [chest |-> Base0, net |-> 0, next |-> 1]
    /\ x = 0
    /\ fsaves = {} /\ hsaves = {} /\ hidden = {}
    /\ n = [saves |-> 0, loads |-> 0, merges |-> 0]

Merge ==
    /\ n.merges < MaxMerges /\ f.stash > 0 /\ srv.pend = 0
    /\ Number(Say("merge", f.stash))
    /\ srv' = [srv EXCEPT !.share = @ + f.stash, !.held = @ + f.stash, !.net = @ + f.stash, !.out = @ + f.stash]
    /\ f' = [f EXCEPT !.stash = 0, !.out = @ + f.stash, !.next = @ + 1]
    /\ n' = [n EXCEPT !.merges = @ + 1]
    /\ UNCHANGED <<x, fsaves, hsaves, hidden>>

Find == /\ f.ground > 0 /\ f' = [f EXCEPT !.ground = @ - 1, !.stash = @ + 1] /\ UNCHANGED <<log, srv, h, x, fsaves, hsaves, hidden, n>>

Back ==
    /\ srv.share > 0 /\ srv.pend = 0
    /\ Number(Say("back", srv.share))
    /\ srv' = [srv EXCEPT !.share = 0, !.held = @ - srv.share, !.net = @ - srv.share, !.pend = srv.share]
    /\ f' = [f EXCEPT !.next = @ + 1]
    /\ UNCHANGED <<x, fsaves, hsaves, hidden, n>>
\* What the friend's world owed and has been paid by it now, the server hears at once.
Give ==
    /\ srv.pend > 0
    /\ LET w  == Comes(f, srv.pend)
           s1 == [srv EXCEPT !.pend = 0, !.out = @ - srv.pend]
           s2 == IF w.owed = f.owed THEN s1 ELSE Owed(s1, w.owed)
           g  == Say("give", srv.pend)
           d  == s2.held - s1.held
       IN /\ srv' = s2
          /\ log' = IF d = 0 THEN Append(log, g) ELSE log \o << g, Say("fix", d) >>
          /\ h' = IF d = 0 THEN Did(h, g) ELSE Did(Did(h, g), Say("fix", d))
          /\ f' = [w EXCEPT !.next = @ + (IF d = 0 THEN 1 ELSE 2)]
    /\ UNCHANGED <<x, fsaves, hsaves, hidden, n>>

\* Somebody else takes one: of nobody's first, then of the share.
Take ==
    /\ x < Uses /\ srv.held > 0
    /\ Number(Say("take", 1))
    /\ srv' = [srv EXCEPT !.held = @ - 1, !.share = IF srv.held > srv.share THEN @ ELSE @ - 1]
    /\ x' = x + 1
    /\ f' = [f EXCEPT !.next = @ + 1]
    /\ UNCHANGED <<fsaves, hsaves, hidden, n>>

SaveF == /\ n.saves < MaxSaves /\ f \notin fsaves /\ fsaves' = fsaves \cup {f} /\ n' = [n EXCEPT !.saves = @ + 1] /\ UNCHANGED <<log, srv, f, h, x, hsaves, hidden>>
SaveH == /\ n.saves < MaxSaves /\ h \notin hsaves /\ hsaves' = hsaves \cup {h} /\ n' = [n EXCEPT !.saves = @ + 1] /\ UNCHANGED <<log, srv, f, h, x, fsaves, hidden>>
\* A save copied out of the game's folder, where no game of ours sees it. It comes back all the same.
Hide == /\ Copies /\ \E s \in (fsaves \cup hsaves) \ hidden : hidden' = hidden \cup {s}
        /\ UNCHANGED <<log, srv, f, h, x, fsaves, hsaves, n>>

LoadF ==
    /\ n.loads < MaxLoads
    /\ \E s \in fsaves :
         LET w  == Caught(s)
             s2 == Owed(srv, w.owed)
             d  == s2.held - srv.held
         IN /\ srv' = s2
            /\ IF d = 0 THEN /\ UNCHANGED <<log, h>> /\ f' = w
               ELSE /\ Number(Say("fix", d)) /\ f' = [w EXCEPT !.next = @ + 1]
    /\ n' = [n EXCEPT !.loads = @ + 1]
    /\ UNCHANGED <<x, fsaves, hsaves, hidden>>
\* The chest is as the save has it and every change since; the sum counts, not the order.
LoadH ==
    /\ n.loads < MaxLoads
    /\ \E s \in hsaves :
         LET all  == Sum(log, s.next, FALSE)
             pile == Sum(log, s.next, TRUE)
             diff == IF Fold = "balance" THEN srv.net - (s.net + pile) ELSE 0
         IN h' = [chest |-> Max(0, s.chest + all + diff), net |-> s.net + pile + diff, next |-> Len(log) + 1]
    /\ n' = [n EXCEPT !.loads = @ + 1]
    /\ UNCHANGED <<log, srv, f, x, fsaves, hsaves, hidden>>

Between(i, j) == {s \in (fsaves \cup hsaves) \ hidden : s.next > i /\ s.next <= j}
FoldThree ==
    /\ Fold \in {"triple", "known"}
    /\ \E i, j, k \in 1..Len(log) :
         /\ i < j /\ j < k
         /\ log[i].k = "merge" /\ log[j].k = "back" /\ log[k].k = "give"
         /\ ~log[i].gone /\ ~log[j].gone /\ ~log[k].gone
         /\ log[i].n = log[j].n /\ log[j].n = log[k].n
         /\ Fold = "known" => Between(i, k) = {}
         /\ log' = [log EXCEPT ![i].gone = TRUE, ![j].gone = TRUE, ![k].gone = TRUE]
    /\ UNCHANGED <<srv, f, h, x, fsaves, hsaves, hidden, n>>
FoldAny ==
    /\ Fold = "balance"
    /\ \E i \in 1..Len(log) :
         /\ ~log[i].gone /\ log[i].k # "take"
         /\ \A j \in 1..i-1 : log[j].gone \/ log[j].k = "take"   \* the oldest first
         /\ log' = [log EXCEPT ![i] = [k |-> "fold", n |-> 0, gone |-> TRUE]]
    /\ UNCHANGED <<srv, f, h, x, fsaves, hsaves, hidden, n>>

Next == Merge \/ Find \/ Back \/ Give \/ Take \/ SaveF \/ SaveH \/ Hide \/ LoadF \/ LoadH \/ FoldThree \/ FoldAny
Spec == Init /\ [][Next]_vars

\* ---- what must hold ----
Items == f.stash + f.ground + h.chest + srv.pend + x
\* The host's chest holds what the server says, in every world of theirs.
ChestTrue == h.chest = srv.held
NoLoss == Items >= Total
\* Doubled only where the server knows of it and says so.
NoDupe == Items <= Total + srv.logged
\* "balance" doubles only what somebody used: a share handed back whole is never doubled by an old save.
OnlyUsed == srv.pend = 0 => srv.logged <= x
=============================================================================
