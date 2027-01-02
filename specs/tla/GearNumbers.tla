---------------------------- MODULE GearNumbers ----------------------------
(***************************************************************************)
(* A design, not code yet: weapons and armor in the one pile of shared     *)
(* storage. What tells two guns of one base apart (their mods, name and    *)
(* condition: a class) is too long to go in every change, so a class gets  *)
(* a number, and SharedStorage.tla's rules hold for a number as they do    *)
(* for an item. This model is about the numbers alone: does everybody mean *)
(* the same gun by one?                                                     *)
(*                                                                          *)
(* A game names a class with a number of its own before it uses it         *)
(* (nobody waits for an answer); the server maps that to the session's     *)
(* number, a place in its table, and tells a game a number's class before  *)
(* the first message to it that has the number. The host's container C     *)
(* holds one gun of class x, the friend has one of class y; the friend     *)
(* takes and puts at a view. Links fail, the session stops and starts      *)
(* again from its file, the host's game loads a save, the friend's access  *)
(* goes and comes.                                                          *)
(*                                                                          *)
(* Rules (each left out in a planted fault):                                *)
(*   perlink   a game's own numbers hold for one connection: both sides     *)
(*             start anew after it.                                         *)
(*   rename    a move sent again after a lost link is named anew (what      *)
(*             waits, in memory or in a save, is kept by its class, never   *)
(*             by a number).                                                *)
(*   told      a number's class is told before the number is used.          *)
(*   retold    ... again on each connection, and                            *)
(*   regained  ... to one whose access came back.                           *)
(*   filekept  the table is in the session's file, with the log.            *)
(*   full      with the table full a put is refused and goes back.          *)
(*                                                                          *)
(* Left out: two moves' order against others' (SharedStorage.tla), a        *)
(* friend's load (their waiting moves come back as after a lost link).      *)
(***************************************************************************)
EXTENDS Integers, Sequences, FiniteSets, TLC

CONSTANTS X, Y, MaxTable, MaxMoves, MaxDrops, MaxStops, MaxLoads, MaxAccess, Rules
Classes == {X, Y}
Rule(r) == r \in Rules
None == [k \in {} |-> X]

VARIABLES
    h,     \* the host's game: c (C by class), next, save, listed, asking, name (its own numbers, a sequence of classes), known
    a,     \* the friend's: inv by class, view (None: closed), next, name, known, fl (moves on their way), conn
    t,     \* the server's table: a sequence of classes
    s,     \* the server: log, book (number -> count), fresh, map (each game's own numbers -> the session's, a sequence), told
           \* (each game: numbers told), may (the friend's access), views
    up,    \* links up: the friend's
    c2s, s2c, n

vars == <<h, a, t, s, up, c2s, s2c, n>>
G == {"h", "a"}
Only(c) == [x \in Classes |-> IF x = c THEN 1 ELSE 0]

Init ==
    /\ h = [c |-> Only(X), next |-> 0, save |-> [c |-> Only(X), next |-> 0], listed |-> FALSE, asking |-> FALSE, name |-> << >>, known |-> None]
    /\ a = [inv |-> Only(Y), view |-> None, next |-> 0, name |-> << >>, known |-> None, fl |-> << >>, conn |-> "in"]
    /\ t = << >>
    /\ s = [log |-> << >>, book |-> None, fresh |-> FALSE, map |-> [g \in G |-> << >>], told |-> [g \in G |-> {}], may |-> TRUE, view |-> FALSE]
    /\ up = TRUE /\ c2s = [g \in G |-> << >>] /\ s2c = [g \in G |-> << >>]
    /\ n = [moves |-> 0, drops |-> 0, stops |-> 0, loads |-> 0, acc |-> 0]

Idx(seq, c) == IF \E k \in 1..Len(seq) : seq[k] = c THEN CHOOSE k \in 1..Len(seq) : seq[k] = c /\ \A j \in 1..(k - 1) : seq[j] # c ELSE 0
Get(f, k) == IF k \in DOMAIN f THEN f[k] ELSE 0
With(f, k, v) == [x \in DOMAIN f \cup {k} |-> IF x = k THEN v ELSE f[x]]

\* a game names what it hasn't yet: its names after it, and the messages before the use
NameAll(name, cs) == LET new == SelectSeq(<<X, Y>>, LAMBDA c : Idx(name, c) = 0 /\ Idx(cs, c) > 0) IN [name |-> name \o new, msgs |-> [k \in 1..Len(new) |-> [t |-> "name", c |-> new[k]]]]

-----------------------------------------------------------------------------
(* ---- the server ---- *)

\* what g must be told before it is sent the numbers ns
Tell(S, g, ns) ==
    LET new == {k \in ns : k > 0 /\ k <= Len(t) /\ k \notin S.told[g]}
        q   == SelectSeq([k \in 1..Len(t) |-> [t |-> "entry", k |-> k, c |-> t[k]]], LAMBDA m : m.k \in new)
    IN [S EXCEPT !.told[g] = @ \cup new, !.q[g] = @ \o (IF Rule("told") THEN q ELSE << >>)]
Put1(S, g, m) == [S EXCEPT !.q[g] = Append(@, m)]
Commit(S) == /\ s' = [k \in DOMAIN s |-> S[k]] /\ s2c' = S.q
S0 == [log |-> s.log, book |-> s.book, fresh |-> s.fresh, map |-> s.map, told |-> s.told, may |-> s.may, view |-> s.view, q |-> s2c]
\* A change to g: with nothing in it for a friend without access, but for their own.
ChgTo(S, g, i) ==
    LET e == S.log[i + 1]
        blank == g = "a" /\ ~S.may /\ e.p # "a"
    IN IF g = "a" /\ ~up THEN S
       ELSE Put1(IF blank THEN S ELSE Tell(S, g, {e.k}), g, [t |-> "chg", i |-> i, k |-> IF blank THEN 0 ELSE e.k, d |-> IF blank THEN 0 ELSE e.d, p |-> e.p])
RECURSIVE World(_, _, _)
World(S, g, from) == IF from >= Len(S.log) THEN Put1(S, g, [t |-> "caught"]) ELSE World(ChgTo(S, g, from), g, from + 1)

SrvRecv(g) ==
    /\ c2s[g] # << >>
    /\ c2s' = [c2s EXCEPT ![g] = Tail(@)]
    /\ LET m == Head(c2s[g]) IN
       CASE m.t = "name" ->
              LET k == Idx(t, m.c) IN
              /\ t' = IF k = 0 /\ Len(t) < MaxTable THEN Append(t, m.c) ELSE t
              \* (full: 0, no number; the planted fault takes the first of the same base)
              /\ s' = [s EXCEPT !.map[g] = Append(@, IF k > 0 THEN k ELSE IF Len(t) < MaxTable THEN Len(t) + 1 ELSE IF Rule("full") THEN 0 ELSE 1)]
              /\ UNCHANGED s2c
         [] m.t = "list" ->
              \* the listing, and the friend's changes its world lacked
              LET num(k) == IF k <= Len(s.map["h"]) THEN s.map["h"][k] ELSE 0
                  cnt(k) == LET S == {j \in 1..Len(m.cs) : num(m.cs[j].k) = k} IN IF S = {} THEN 0 ELSE m.cs[CHOOSE j \in S : TRUE].n
                  late(k) == {i \in (m.i + 1)..Len(s.log) : s.log[i].k = k}
                  RECURSIVE sum(_)
                  sum(S) == IF S = {} THEN 0 ELSE LET i == CHOOSE i \in S : TRUE IN s.log[i].d + sum(S \ {i})
              IN /\ s' = [s EXCEPT !.book = [k \in 1..Len(t) |-> cnt(k) + sum(late(k))], !.fresh = TRUE]
                 /\ UNCHANGED <<t, s2c>>
         [] m.t = "view" ->
              /\ IF s.fresh /\ s.may /\ m.on
                   THEN Commit(Put1([Tell(S0, g, {k \in DOMAIN s.book : s.book[k] > 0}) EXCEPT !.view = TRUE], g, [t |-> "contents", b |-> s.book]))
                   ELSE Commit(IF m.on THEN Put1(S0, g, [t |-> "close"]) ELSE [S0 EXCEPT !.view = FALSE])
              /\ UNCHANGED t
         [] m.t = "move" ->
              LET k  == IF m.k <= Len(s.map[g]) THEN s.map[g][m.k] ELSE 0
                  ok == k > 0 /\ s.fresh /\ s.may /\ (s.view \/ m.late) /\ (m.d > 0 \/ Get(s.book, k) > 0)
                  S1 == [S0 EXCEPT !.log = Append(@, [p |-> g, k |-> k, d |-> m.d]), !.book = With(@, k, Get(@, k) + m.d)]
              IN /\ Commit(IF ok THEN ChgTo(ChgTo(S1, "h", Len(s.log)), "a", Len(s.log)) ELSE Put1(S0, g, [t |-> "ref", d |-> m.d, k |-> m.k]))
                 /\ UNCHANGED t
         [] m.t = "hello" ->
              LET S1 == [S0 EXCEPT !.map[g] = IF Rule("perlink") THEN << >> ELSE @, !.told[g] = IF Rule("retold") THEN {} ELSE @]
              IN Commit(World(S1, g, m.i)) /\ UNCHANGED t
         [] m.t = "req" ->
              /\ Commit(World([S0 EXCEPT !.fresh = FALSE, !.view = FALSE, !.q["a"] = IF s.view /\ up THEN Append(@, [t |-> "close"]) ELSE @], g, m.i))
              /\ UNCHANGED t
    /\ UNCHANGED <<h, a, up, n>>

Access ==
    /\ n.acc < MaxAccess /\ n' = [n EXCEPT !.acc = @ + 1]
    /\ s' = [s EXCEPT !.may = ~@, !.view = FALSE, !.told["a"] = IF ~s.may /\ ~Rule("regained") THEN 1..Len(t) ELSE @]
    /\ s2c' = IF s.view /\ up THEN [s2c EXCEPT !["a"] = Append(@, [t |-> "close"])] ELSE s2c
    /\ UNCHANGED <<h, a, t, up, c2s>>

\* The link fails, or the session stops and starts from its file (the log, the table): then the host's game says hello too.
NoLink(q) == [q EXCEPT !["a"] = << >>]
AOut == [a EXCEPT !.view = None, !.conn = "out", !.known = None, !.name = << >>]
Drop ==
    /\ up /\ n.drops < MaxDrops /\ n' = [n EXCEPT !.drops = @ + 1]
    /\ up' = FALSE /\ a' = AOut
    /\ c2s' = NoLink(c2s) /\ s2c' = NoLink(s2c) /\ s' = [s EXCEPT !.view = FALSE]
    /\ UNCHANGED <<h, t>>
Stop ==
    /\ n.stops < MaxStops /\ n' = [n EXCEPT !.stops = @ + 1]
    /\ up' = FALSE /\ a' = AOut
    /\ t' = IF Rule("filekept") THEN t ELSE << >>
    /\ s' = [s EXCEPT !.view = FALSE, !.fresh = FALSE, !.book = None]
    /\ h' = [h EXCEPT !.listed = FALSE, !.asking = TRUE, !.name = << >>, !.known = None]
    /\ c2s' = [g \in G |-> IF g = "h" THEN << [t |-> "hello", i |-> h.next] >> ELSE << >>] /\ s2c' = [g \in G |-> << >>]

-----------------------------------------------------------------------------
(* ---- the games ---- *)

HRecv ==
    /\ s2c["h"] # << >> /\ s2c' = [s2c EXCEPT !["h"] = Tail(@)]
    /\ LET m == Head(s2c["h"]) IN
       h' = CASE m.t = "entry" -> [h EXCEPT !.known = With(@, m.k, m.c)]
              [] m.t = "caught" -> [h EXCEPT !.asking = FALSE]
              [] m.t = "chg" /\ m.i = h.next ->
                    IF m.k \notin DOMAIN h.known THEN [h EXCEPT !.next = @ + 1]  \* a gun it can't know: nothing done
                    ELSE LET c == h.known[m.k] IN [h EXCEPT !.next = @ + 1, !.c[c] = IF @ + m.d < 0 THEN 0 ELSE @ + m.d]
              [] OTHER -> h
    /\ UNCHANGED <<a, t, s, up, c2s, n>>
HList ==
    /\ ~h.listed /\ ~h.asking
    /\ LET has == SelectSeq(<<X, Y>>, LAMBDA c : h.c[c] > 0)
           nm  == NameAll(h.name, has)
       IN /\ h' = [h EXCEPT !.listed = TRUE, !.name = nm.name]
          /\ c2s' = [c2s EXCEPT !["h"] = @ \o nm.msgs \o << [t |-> "list", i |-> h.next, cs |-> [k \in 1..Len(has) |-> [k |-> Idx(nm.name, has[k]), n |-> h.c[has[k]]]]] >>]
    /\ UNCHANGED <<a, t, s, up, s2c, n>>
HSave == n.loads < MaxLoads /\ h.save.next # h.next /\ h' = [h EXCEPT !.save = [c |-> h.c, next |-> h.next]] /\ UNCHANGED <<a, t, s, up, c2s, s2c, n>>
HLoad ==
    /\ n.loads < MaxLoads /\ n' = [n EXCEPT !.loads = @ + 1]
    /\ h' = [h EXCEPT !.c = h.save.c, !.next = h.save.next, !.listed = FALSE, !.asking = TRUE]
    /\ c2s' = [c2s EXCEPT !["h"] = Append(@, [t |-> "req", i |-> h.save.next])]
    /\ UNCHANGED <<a, t, s, up, s2c>>

\* The friend's.
AView(on) ==
    /\ up /\ a.conn = "in" /\ a.fl = << >> /\ (IF on THEN a.view = None ELSE a.view # None)
    /\ on => c2s["a"] = << >> /\ s2c["a"] = << >> /\ n.moves < MaxMoves  \* (a bound)
    /\ a' = [a EXCEPT !.view = None]
    /\ c2s' = [c2s EXCEPT !["a"] = Append(@, [t |-> "view", on |-> on])]
    /\ UNCHANGED <<h, t, s, up, s2c, n>>
AMove(c, d) ==
    /\ up /\ a.conn = "in" /\ a.view # None /\ n.moves < MaxMoves /\ n' = [n EXCEPT !.moves = @ + 1]
    /\ IF d < 0 THEN a.view[c] > 0 ELSE a.inv[c] > 0
    /\ LET nm == NameAll(a.name, <<c>>) IN
       /\ a' = [a EXCEPT !.view[c] = @ + d, !.inv[c] = @ - d, !.name = nm.name, !.fl = Append(@, [c |-> c, d |-> d, k |-> Idx(nm.name, c)])]
       /\ c2s' = [c2s EXCEPT !["a"] = @ \o nm.msgs \o << [t |-> "move", k |-> Idx(nm.name, c), d |-> d, late |-> FALSE] >>]
    /\ UNCHANGED <<h, t, s, up, s2c>>
Rejoin ==
    /\ ~up /\ up' = TRUE /\ a' = [a EXCEPT !.conn = "joining"]
    /\ c2s' = [c2s EXCEPT !["a"] = << [t |-> "hello", i |-> a.next] >>]
    /\ UNCHANGED <<h, t, s, s2c, n>>
\* the first of a's moves on their way like this one, gone
Off(fl, c, d) == LET S == {k \in 1..Len(fl) : fl[k].c = c /\ fl[k].d = d} IN
                 IF S = {} THEN fl ELSE LET k == CHOOSE k \in S : \A j \in S : k <= j IN SubSeq(fl, 1, k - 1) \o SubSeq(fl, k + 1, Len(fl))
ARecv ==
    /\ s2c["a"] # << >> /\ s2c' = [s2c EXCEPT !["a"] = Tail(@)]
    /\ LET m == Head(s2c["a"]) IN
       CASE m.t = "entry" -> a' = [a EXCEPT !.known = With(@, m.k, m.c)] /\ UNCHANGED c2s
         [] m.t = "chg" ->
              /\ a' = [a EXCEPT !.next = m.i + 1, !.fl = IF m.p = "a" /\ m.k \in DOMAIN a.known THEN Off(@, a.known[m.k], m.d) ELSE @]
              /\ UNCHANGED c2s
         [] m.t = "contents" ->
              /\ a' = [a EXCEPT !.view = [c \in Classes |-> LET K == {k \in DOMAIN m.b \cap DOMAIN a.known : a.known[k] = c} IN IF K = {} THEN 0 ELSE m.b[CHOOSE k \in K : TRUE]]]
              /\ UNCHANGED c2s
         [] m.t = "close" -> a' = [a EXCEPT !.view = None] /\ UNCHANGED c2s
         [] m.t = "ref" ->
              LET c == IF m.k <= Len(a.name) THEN a.name[m.k] ELSE X IN
              /\ a' = [a EXCEPT !.fl = Off(@, c, m.d), !.inv[c] = @ + m.d, !.view = IF a.view = None THEN @ ELSE [@ EXCEPT ![c] = @ - m.d]]
              /\ UNCHANGED c2s
         [] m.t = "caught" ->
              \* What the session never numbered goes again, named anew.
              LET nm == NameAll(a.name, [k \in 1..Len(a.fl) |-> a.fl[k].c])
                  num(k) == IF Rule("rename") THEN Idx(nm.name, a.fl[k].c) ELSE a.fl[k].k  \* (the planted fault: the number it had)
              IN
              /\ a' = [a EXCEPT !.conn = "in", !.name = nm.name]
              /\ c2s' = [c2s EXCEPT !["a"] = @ \o nm.msgs \o [k \in 1..Len(a.fl) |-> [t |-> "move", k |-> num(k), d |-> a.fl[k].d, late |-> TRUE]]]
    /\ UNCHANGED <<h, t, s, up, n>>

Next ==
    \/ \E g \in G : SrvRecv(g)
    \/ Access \/ Drop \/ Stop \/ HRecv \/ HList \/ HSave \/ HLoad \/ Rejoin \/ ARecv
    \/ AView(TRUE) \/ AView(FALSE) \/ \E c \in Classes : AMove(c, -1) \/ AMove(c, 1)
Spec == Init /\ [][Next]_vars

-----------------------------------------------------------------------------
Rest == /\ \A g \in G : c2s[g] = << >> /\ s2c[g] = << >>
        /\ up /\ a.conn = "in" /\ h.listed /\ ~h.asking /\ a.fl = << >>
\* One gun of each class there is, whatever happened: none became another, none is lost or doubled.
EachClassKept == Rest => \A c \in Classes : h.c[c] + a.inv[c] = 1
\* The book holds what C does, class by class (what has no number is the host's alone).
BookAtRest == Rest /\ s.fresh => \A k \in 1..Len(t) : Get(s.book, k) = h.c[t[k]]
\* Nobody takes a number for another class than the server does, and the friend's open view shows all C has that has a number.
SameNames == /\ \A k \in DOMAIN h.known : k <= Len(t) /\ t[k] = h.known[k]
             /\ up /\ a.conn = "in" => \A k \in DOMAIN a.known : k <= Len(t) /\ t[k] = a.known[k]
ViewAtRest == Rest /\ a.view # None => \A k \in 1..Len(t) : a.view[t[k]] = h.c[t[k]]
\* Every move is answered in the end: with the links quiet nothing waits.
Answered == (\A g \in G : c2s[g] = << >> /\ s2c[g] = << >>) /\ up /\ a.conn = "in" => a.fl = << >>
\* The friend without access is told no class but those they named themselves.
NothingTold == [][~s'.may => \A k \in (Len(s2c["a"]) + 1)..Len(s2c'["a"]) :
                    s2c'["a"][k].t = "entry" => \E j \in 1..Len(s'.log) : s'.log[j].p = "a" /\ s'.log[j].k = s2c'["a"][k].k]_vars
=============================================================================
