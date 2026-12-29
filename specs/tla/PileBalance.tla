---------------------------- MODULE PileBalance ----------------------------
(* The one pile when each world keeps its own balance with it (README.md, "Folding"): PileFold.tla's fourth way, with what that
   model leaves out. Two friends share one container of the host's; every message takes its time; either side loads a save, or
   loses its link, while messages are on their way; the pile is switched off and on (the host's server starts again).

   What each has. A friend's world: the stash in their own copy, how much of it is in the pile by this world's account (out),
   how much of that it could not give (owed), and what is sent and not answered (sent). The host's world: the chest, how much of
   it came from the pile (net) and how many others took (took). The server: the same, as they are now. No change is read from the
   log again: a world that joins or loads asks, and the answer (sync) has the sums; what differs is done in one go.

   Not here: takes undone by a load, shortfalls and views (SharedStorage.tla), entries leaving the log one by one (PileFold.tla:
   here nothing reads one). Somebody else's takes (Take) never come back.

   Rules, each with a config that leaves it out:
     "skip"     a world that asked leaves live changes out until its answer: the answer has them.
     "answer"   what comes for a world loaded away since is not this one's: it waits for its own answer.
     "return"   what was sent and not answered as a world asks, or is saved, is in its stash again.
     "retell"   a share handed over pays what the world owed, in the server's book too.
     "ownpays"  what a world owes comes out of its own player's share, then what is nobody's; the rest is logged, never another's.
     "later"    what was logged as not paid is paid by that player's next stash.
     "ack"      a share is handed over once the host's game has taken it out.
     "past"     a save without a balance, of a world that had one (an older version wrote it), gets it from the server, by how
                far in the session's changes the save is; not nothing. *)
EXTENDS Integers, Sequences, FiniteSets

CONSTANTS Friends, Loaders, HostLoads, Rules, Stash0, Found0, Base0, Uses,
          MaxSaves, MaxLoads, MaxDrops, MaxMerges, MaxSwitches, OldSaves, MaxWire

OneEach == [g \in Friends |-> 1]

VARIABLES srv, f, h, up, down, hup, hdown, on, x, saves, hsaves, n, odd
vars == <<srv, f, h, up, down, hup, hdown, on, x, saves, hsaves, n, odd>>

Min(a, b) == IF a < b THEN a ELSE b
Max(a, b) == IF a > b THEN a ELSE b
Rule(r) == r \in Rules
RECURSIVE Total(_, _)
Total(F, S) == IF S = {} THEN 0 ELSE LET g == CHOOSE g \in S : TRUE IN F[g] + Total(F, S \ {g})
RECURSIVE Wire(_, _)
Wire(q, t) == IF q = << >> THEN 0 ELSE (IF Head(q).t = t THEN Head(q).d ELSE 0) + Wire(Tail(q), t)
Everything == Base0 + Total(Stash0, Friends) + Found0 * Cardinality(Friends)

M(t, d) == [t |-> t, d |-> d, out |-> 0]

\* ---- a friend's world ----
Goes(w, d) == LET t == Min(w.stash, d) IN [w EXCEPT !.stash = @ - t, !.owed = @ + d - t, !.out = @ + d]
Comes(w, d) == LET o == Min(w.owed, Max(0, w.out - d)) IN [w EXCEPT !.stash = @ + d - (w.owed - o), !.owed = o, !.out = @ - d]
Back(w) == IF Rule("return") THEN [w EXCEPT !.stash = @ + w.sent, !.sent = 0] ELSE w
Synced(w, m) ==
    LET a == [Back(w) EXCEPT !.asked = FALSE]
        v == IF a.lost THEN [a EXCEPT !.lost = FALSE, !.out = IF Rule("past") THEN a.was ELSE 0] ELSE a
    IN IF m.out > v.out THEN Goes(v, m.out - v.out) ELSE IF m.out < v.out THEN Comes(v, v.out - m.out) ELSE v

\* ---- the server ----
\* A world owes z by now (whatever was told before): the difference comes out of the pile, or goes back in.
Owed(s, g, z) ==
    LET told == s.made[g] + s.nob[g] + s.other[g] + s.logged[g]
        more == Max(0, z - told)
        less == Max(0, told - z)
        a == Min(s.share[g], more)
        free == s.held - Total(s.share, Friends)
        b == Min(free, more - a)
        \* (without "ownpays": whoever has a share)
        o == CHOOSE q \in Friends : q # g \/ Cardinality(Friends) = 1
        c == IF Rule("ownpays") \/ o = g THEN 0 ELSE Min(s.share[o], more - a - b)
        l == Min(s.logged[g], less)
        rc == Min(s.other[g], less - l)
        ra == Min(s.made[g], less - l - rc)
        rb == less - l - rc - ra
        t == IF c > 0 \/ rc > 0 THEN [s.share EXCEPT ![g] = @ - a + ra, ![o] = @ - c + rc] ELSE [s.share EXCEPT ![g] = @ - a + ra]
        d == ra + rb + rc - a - b - c
    IN [s EXCEPT !.share = t, !.made[g] = @ + a - ra, !.nob[g] = @ + b - rb, !.other[g] = @ + c - rc, !.logged[g] = @ + (more - a - b - c) - l,
                 !.held = @ + d, !.net = @ + d]
ToHost(d) == IF d = 0 THEN hdown ELSE IF srv.hin THEN Append(hdown, M("move", d)) ELSE hdown

NoSave == [stash |-> 0, ground |-> 0, out |-> 0, owed |-> 0, was |-> 0, lost |-> FALSE]
Init ==
    /\ srv = [share |-> [g \in Friends |-> 0], out |-> [g \in Friends |-> 0], made |-> [g \in Friends |-> 0], nob |-> [g \in Friends |-> 0],
              other |-> [g \in Friends |-> 0], logged |-> [g \in Friends |-> 0], pend |-> [g \in Friends |-> 0], settled |-> [g \in Friends |-> TRUE], q |-> [g \in Friends |-> 0],
              in |-> [g \in Friends |-> TRUE], hin |-> TRUE, held |-> Base0, net |-> 0]
    /\ f = [g \in Friends |-> [stash |-> Stash0[g], ground |-> Found0, out |-> 0, owed |-> 0, sent |-> 0, was |-> 0, lost |-> FALSE, asked |-> FALSE, conn |-> TRUE, q |-> 0]]
    /\ h = [chest |-> Base0, net |-> 0, took |-> 0, asked |-> FALSE]
    /\ up = [g \in Friends |-> << >>] /\ down = [g \in Friends |-> << >>]
    /\ hup = << >> /\ hdown = << >>
    /\ on = TRUE /\ x = 0
    /\ saves = [g \in Friends |-> {[stash |-> Stash0[g], ground |-> Found0, out |-> 0, owed |-> 0, was |-> 0, lost |-> FALSE]}]  \* from before the pile
    /\ hsaves = {[chest |-> Base0, net |-> 0, took |-> 0]}
    /\ n = [saves |-> 0, loads |-> 0, drops |-> 0, merges |-> 0, switches |-> 0]
    /\ odd = FALSE

\* ---- the friends' games ----
Find(g) == /\ f[g].ground > 0 /\ f' = [f EXCEPT ![g].ground = @ - 1, ![g].stash = @ + 1]
           /\ UNCHANGED <<srv, h, up, down, hup, hdown, on, x, saves, hsaves, n, odd>>
Merge(g) ==
    /\ on /\ n.merges < MaxMerges /\ f[g].conn /\ ~f[g].asked /\ f[g].stash > 0 /\ f[g].sent = 0 /\ Len(up[g]) < MaxWire
    /\ f' = [f EXCEPT ![g].stash = 0, ![g].sent = f[g].stash]
    /\ up' = [up EXCEPT ![g] = Append(@, M("merge", f[g].stash))]
    /\ n' = [n EXCEPT !.merges = @ + 1]
    /\ UNCHANGED <<srv, h, down, hup, hdown, on, x, saves, hsaves, odd>>
\* What a stash on its way does as its answer comes: it is out of the stash, or (saved, or put back, since) goes now.
Hears(g) ==
    /\ down[g] # << >>
    /\ LET m == Head(down[g])
           w == f[g]
           old == Rule("answer") /\ m.t = "sync" /\ m.d # w.q  \* the answer to a request before the last one
           skip == w.asked /\ Rule("skip")
           s == Min(w.sent, m.d)
           v == CASE m.t = "sync" -> IF old THEN w ELSE Synced(w, m)
                  [] m.t = "merged" -> IF skip THEN w ELSE LET a == Goes([w EXCEPT !.sent = @ - s], m.d - s) IN [a EXCEPT !.out = w.out + m.d]
                  [] m.t = "refused" -> IF skip THEN w ELSE [w EXCEPT !.sent = @ - s, !.stash = @ + s]
                  [] m.t = "give" -> IF skip THEN w ELSE Comes(w, m.d)
           tell == m.t = "sync" /\ ~old
       IN /\ f' = [f EXCEPT ![g] = v]
          /\ up' = IF tell THEN [up EXCEPT ![g] = Append(@, [t |-> "owes", d |-> v.owed, out |-> w.q])] ELSE up
    /\ down' = [down EXCEPT ![g] = Tail(@)]
    /\ UNCHANGED <<srv, h, hup, hdown, on, x, saves, hsaves, n, odd>>
Ask(g, w) == /\ f' = [f EXCEPT ![g] = [w EXCEPT !.asked = w.conn, !.q = @ + 1]]
             /\ up' = IF w.conn THEN [up EXCEPT ![g] = Append(@, M("ask", w.q + 1))] ELSE up

\* A save has the stash with what is on its way in it; the game that goes on still waits for its answer.
Save(g) ==
    /\ g \in Loaders /\ n.saves < MaxSaves
    /\ LET w == Back(f[g])
           s == [stash |-> w.stash, ground |-> w.ground, out |-> w.out, owed |-> w.owed, was |-> w.was, lost |-> w.lost]
           \* an older version loads it and saves it again: it knows of no balance
           old == [s EXCEPT !.out = 0, !.owed = 0, !.was = s.out, !.lost = TRUE]
       IN /\ ~w.lost
          /\ \E y \in (IF OldSaves THEN {s, old} ELSE {s}) : y \notin saves[g] /\ saves' = [saves EXCEPT ![g] = @ \cup {y}]
    /\ n' = [n EXCEPT !.saves = @ + 1]
    /\ UNCHANGED <<srv, f, h, up, down, hup, hdown, on, x, hsaves, odd>>
Load(g) ==
    /\ g \in Loaders /\ n.loads < MaxLoads /\ Len(up[g]) < MaxWire
    /\ \E s \in saves[g] :
         /\ Ask(g, [stash |-> s.stash, ground |-> s.ground, out |-> s.out, owed |-> s.owed, sent |-> 0, was |-> s.was, lost |-> s.lost, asked |-> FALSE, conn |-> f[g].conn, q |-> f[g].q])
         /\ odd' = (odd \/ s.lost)
    /\ n' = [n EXCEPT !.loads = @ + 1]
    /\ UNCHANGED <<srv, h, down, hup, hdown, on, x, saves, hsaves>>
Drop(g) ==
    /\ n.drops < MaxDrops /\ f[g].conn
    /\ f' = [f EXCEPT ![g].conn = FALSE, ![g].asked = FALSE]
    /\ up' = [up EXCEPT ![g] = << >>] /\ down' = [down EXCEPT ![g] = << >>]
    /\ srv' = [srv EXCEPT !.in[g] = FALSE, !.settled[g] = FALSE]
    /\ n' = [n EXCEPT !.drops = @ + 1]
    /\ UNCHANGED <<h, hup, hdown, on, x, saves, hsaves, odd>>
Join(g) ==
    /\ ~f[g].conn /\ Ask(g, [f[g] EXCEPT !.conn = TRUE])
    /\ UNCHANGED <<srv, h, down, hup, hdown, on, x, saves, hsaves, n, odd>>

\* ---- the server ----
Reads(g) ==
    /\ up[g] # << >>
    /\ LET m == Head(up[g]) IN
         CASE m.t = "ask" ->
                /\ srv' = [srv EXCEPT !.in[g] = TRUE, !.settled[g] = FALSE, !.q[g] = m.d]
                /\ down' = [down EXCEPT ![g] = Append(@, [t |-> "sync", d |-> m.d, out |-> srv.out[g]])]
                /\ UNCHANGED hdown
           [] m.t = "owes" ->
                /\ srv' = IF m.out # srv.q[g] THEN srv ELSE [Owed(srv, g, IF Rule("retell") THEN Min(m.d, Max(0, srv.out[g])) ELSE m.d) EXCEPT !.settled[g] = TRUE]
                /\ hdown' = ToHost(srv'.held - srv.held)
                /\ UNCHANGED down
           [] m.t = "merge" ->
                IF on /\ srv.settled[g]
                THEN LET pay == IF Rule("later") THEN Min(srv.logged[g], m.d) ELSE 0
                     IN
                     /\ srv' = [srv EXCEPT !.share[g] = @ + m.d - pay, !.held = @ + m.d - pay, !.net = @ + m.d - pay, !.out[g] = @ + m.d,
                                           !.logged[g] = @ - pay, !.made[g] = @ + pay]
                     /\ hdown' = ToHost(m.d - pay) /\ down' = [down EXCEPT ![g] = Append(@, M("merged", m.d))]
                ELSE /\ down' = [down EXCEPT ![g] = Append(@, M("refused", m.d))] /\ UNCHANGED <<srv, hdown>>
    /\ up' = [up EXCEPT ![g] = Tail(@)]
    /\ UNCHANGED <<f, h, hup, on, x, saves, hsaves, n, odd>>
\* A friend's share goes out: they leave (any time here), or the pile is off.
Out(g) ==
    /\ srv.share[g] > 0 /\ srv.pend[g] = 0 /\ srv.settled[g] /\ srv.in[g] /\ srv.hin
    /\ LET s == [srv EXCEPT !.share[g] = 0, !.held = @ - srv.share[g], !.net = @ - srv.share[g], !.pend[g] = srv.share[g]]
       IN /\ srv' = s
          /\ hdown' = Append(hdown, [t |-> "back", d |-> -srv.share[g], out |-> g])
    /\ UNCHANGED <<f, h, up, down, hup, on, x, saves, hsaves, n, odd>>
\* A world owes no more than is out by its account: the server knows both, so it needs no message (retell).
Told(s, g) == s.made[g] + s.nob[g] + s.other[g] + s.logged[g]
Give(g, s) == LET t == [s EXCEPT !.pend[g] = 0, !.out[g] = @ - s.pend[g]]
              IN IF Rule("retell") /\ t.settled[g] THEN Owed(t, g, Min(Told(t, g), Max(0, t.out[g]))) ELSE t
HandOver(g) ==
    /\ hup # << >> /\ Head(hup).t = "done" /\ Head(hup).out = g
    /\ srv' = Give(g, srv)
    /\ hdown' = ToHost(srv'.held - srv.held)
    /\ down' = IF srv.pend[g] > 0 /\ srv.in[g] THEN [down EXCEPT ![g] = Append(@, M("give", srv.pend[g]))] ELSE down
    /\ hup' = Tail(hup)
    /\ UNCHANGED <<f, h, up, on, x, saves, hsaves, n, odd>>
\* (without "ack": at once)
HandOverEarly(g) ==
    /\ ~Rule("ack") /\ srv.pend[g] > 0
    /\ srv' = Give(g, srv)
    /\ down' = IF srv.in[g] THEN [down EXCEPT ![g] = Append(@, M("give", srv.pend[g]))] ELSE down
    /\ hdown' = ToHost(srv'.held - srv.held)
    /\ UNCHANGED <<f, h, up, hup, on, x, saves, hsaves, n, odd>>
HostAsks ==
    /\ hup # << >> /\ Head(hup).t = "ask"
    /\ srv' = [srv EXCEPT !.hin = TRUE]
    /\ hdown' = Append(hdown, [t |-> "sync", d |-> srv.net, out |-> [took |-> x, pend |-> {g \in Friends : srv.pend[g] > 0}]])
    /\ hup' = Tail(hup)
    /\ UNCHANGED <<f, h, up, down, on, x, saves, hsaves, n, odd>>
Take ==
    /\ x < Uses /\ srv.held > 0 /\ srv.hin
    /\ LET free == srv.held - Total(srv.share, Friends)
           who == CHOOSE g \in Friends : \A q \in Friends : srv.share[g] >= srv.share[q]
       IN srv' = [srv EXCEPT !.held = @ - 1, !.share[who] = IF free > 0 THEN @ ELSE @ - 1]
    /\ x' = x + 1 /\ hdown' = Append(hdown, M("take", -1))
    /\ UNCHANGED <<f, h, up, down, hup, on, saves, hsaves, n, odd>>

\* ---- the host's game ----
RECURSIVE Dones(_)
Dones(S) == IF S = {} THEN << >> ELSE LET g == CHOOSE g \in S : TRUE IN <<[t |-> "done", d |-> 0, out |-> g]>> \o Dones(S \ {g})
HostHears ==
    /\ hdown # << >>
    /\ LET m == Head(hdown)
           skip == h.asked /\ Rule("skip")
       IN CASE m.t = "sync" -> /\ h' = [chest |-> h.chest + (m.d - h.net) - (m.out.took - h.took), net |-> m.d, took |-> m.out.took, asked |-> FALSE]
                               /\ hup' = hup \o Dones(m.out.pend)
            [] m.t = "take" -> /\ h' = (IF skip THEN h ELSE [h EXCEPT !.chest = @ - 1, !.took = @ + 1]) /\ UNCHANGED hup
            [] m.t = "move" -> /\ h' = (IF skip THEN h ELSE [h EXCEPT !.chest = @ + m.d, !.net = @ + m.d]) /\ UNCHANGED hup
            [] m.t = "back" -> /\ h' = (IF skip THEN h ELSE [h EXCEPT !.chest = @ + m.d, !.net = @ + m.d])
                               /\ hup' = (IF skip THEN hup ELSE Append(hup, [t |-> "done", d |-> 0, out |-> m.out]))
    /\ hdown' = Tail(hdown)
    /\ UNCHANGED <<srv, f, up, down, on, x, saves, hsaves, n, odd>>
HostSave ==
    /\ HostLoads /\ n.saves < MaxSaves /\ ~h.asked
    /\ LET s == [chest |-> h.chest, net |-> h.net, took |-> h.took] IN s \notin hsaves /\ hsaves' = hsaves \cup {s}
    /\ n' = [n EXCEPT !.saves = @ + 1]
    /\ UNCHANGED <<srv, f, h, up, down, hup, hdown, on, x, saves, odd>>
HostLoad ==
    /\ HostLoads /\ n.loads < MaxLoads
    /\ \E s \in hsaves : h' = [chest |-> s.chest, net |-> s.net, took |-> s.took, asked |-> TRUE]
    /\ hup' = Append(hup, [t |-> "ask", d |-> 0, out |-> 0])
    /\ n' = [n EXCEPT !.loads = @ + 1]
    /\ UNCHANGED <<srv, f, up, down, hdown, on, x, saves, hsaves, odd>>

\* The host starts the session again with the pile the other way: every link goes, the server's book is in its file.
Switch ==
    /\ n.switches < MaxSwitches
    /\ on' = ~on
    /\ up' = [g \in Friends |-> << >>] /\ down' = [g \in Friends |-> << >>] /\ hdown' = << >>
    /\ hup' = <<[t |-> "ask", d |-> 0, out |-> 0]>> /\ h' = [h EXCEPT !.asked = TRUE]
    /\ srv' = [srv EXCEPT !.in = [g \in Friends |-> FALSE], !.settled = [g \in Friends |-> FALSE], !.hin = FALSE]
    /\ f' = [g \in Friends |-> [f[g] EXCEPT !.conn = FALSE, !.asked = FALSE]]
    /\ n' = [n EXCEPT !.switches = @ + 1]
    /\ UNCHANGED <<x, saves, hsaves, odd>>

Next ==
    \/ \E g \in Friends : Find(g) \/ Merge(g) \/ Hears(g) \/ Save(g) \/ Load(g) \/ Drop(g) \/ Join(g) \/ Reads(g) \/ Out(g) \/ HandOver(g) \/ HandOverEarly(g)
    \/ HostAsks \/ Take \/ HostHears \/ HostSave \/ HostLoad \/ Switch
Spec == Init /\ [][Next]_vars

\* ---- what must hold: once nothing is on its way and everybody here has settled ----
Rest == /\ hup = << >> /\ hdown = << >> /\ srv.hin /\ ~h.asked
        /\ \A g \in Friends : up[g] = << >> /\ down[g] = << >> /\ f[g].conn /\ ~f[g].asked /\ srv.settled[g] /\ srv.pend[g] = 0
Owns(F(_)) == Total([g \in Friends |-> F(g)], Friends)
Items == h.chest + x + Owns(LAMBDA g : f[g].stash + f[g].ground)
Logged == Total(srv.logged, Friends)
NoLoss == Rest => Items >= Everything
NoDupe == Rest => odd \/ Items <= Everything + Logged
ChestTrue == Rest => h.chest = srv.held
Agree == Rest => \A g \in Friends : f[g].out = srv.out[g] /\ f[g].sent = 0
\* Doubled only as somebody used it, or what a world brought in twice was nobody's by then.
OnlyUsed == Rest => odd \/ Logged <= x
\* The shares are what the chest holds, less what is nobody's; and nobody pays for another's save.
SharesFit == Total(srv.share, Friends) <= srv.held /\ \A g \in Friends : srv.share[g] >= 0
OwnPays == \A g \in Friends : srv.other[g] = 0
\* A friend whose world agrees, with nothing used, has everything of theirs in their world or in their share.
Whole == Rest /\ x = 0 /\ ~odd =>
    \A g \in Friends : f[g].stash + f[g].ground + srv.share[g] >= Stash0[g] + Found0
=============================================================================
