----------------------------- MODULE GiftIntake -----------------------------
(***************************************************************************)
(* A design, not code yet: weapons and armor join the one pile of shared   *)
(* storage (SharedStorage.tla), and a gift that lies in such a container    *)
(* (common/DropStore.h: an item that is in nobody's world, only in the      *)
(* session) has to become one of the container's own things.                *)
(*                                                                          *)
(* One container C in the host's world, one weapon. Its giver puts it in C  *)
(* as a gift; a friend may take the gift before it is taken in; then it is  *)
(* in the pile, and friends take it and put it back by numbered changes.    *)
(* Every game may save and load.                                            *)
(*                                                                          *)
(* Two ways to take it in (Rules):                                          *)
(*   "numbered"  the server numbers a change at C, "one more", and the      *)
(*               gift's entry says it is in the pile. The host's game does  *)
(*               the change as any other, and again after a load.           *)
(*   without it  the host's game claims the gift as a player does, puts it  *)
(*               in C and notes in its save that it took it.                *)
(*   "withdraw"  a giver's (or an earlier taker's) older save, which has    *)
(*               the weapon still, has it taken out of the pile, as it is   *)
(*               withdrawn today while it lies there.                       *)
(*                                                                          *)
(* A friend's own exchange with the server is one step here: what can go    *)
(* wrong on that link is SharedStorage.tla's and ItemPickup.tla's. The      *)
(* host's is not: its world runs behind the session's log.                  *)
(***************************************************************************)
EXTENDS Integers, Sequences, FiniteSets, TLC

CONSTANTS
    Friends, Giver,   \* the friends' games; who holds the weapon at first (one of them)
    H, NoP,           \* the host; nobody
    Loaders,          \* who may save and load (H too)
    MaxMoves, MaxSaves, MaxLoads,
    Rules

Rule(r) == r \in Rules

VARIABLES
    hC, hNext, hTook, hSave,  \* the host's world: how many C holds, the first change it lacks, (claimed) it took the gift
    hListed, hAsking,
    f,        \* each friend: inv, gave (their world gave the gift), took (it took it), save
    gift,     \* the server's entry: "none" (not given yet), "lying", "pile", "kept" (back in its giver's world), or who took it
    log, held, fresh,
    rev,      \* numbered changes of a friend's their loads undid
    counted,  \* what the server knows two worlds have (logged)
    c2s, s2c, \* the host's link
    nMoves, nSaves, nLoads

hvars == <<hC, hNext, hTook, hSave, hListed, hAsking>>
svars == <<gift, log, held, fresh, rev, counted>>
nvars == <<nMoves, nSaves, nLoads>>
vars  == <<hvars, f, svars, c2s, s2c, nvars>>

World(i, g, t) == [inv |-> i, gave |-> g, took |-> t, next |-> 0, lacks |-> {}]
Init ==
    /\ hC = 0 /\ hNext = 0 /\ hTook = FALSE /\ hSave = [c |-> 0, next |-> 0, took |-> FALSE]
    /\ hListed = TRUE /\ hAsking = FALSE
    /\ f = [g \in Friends |-> LET w == World(IF g = Giver THEN 1 ELSE 0, FALSE, FALSE) IN [inv |-> w.inv, gave |-> FALSE, took |-> FALSE, save |-> w]]
    /\ gift = "none" /\ log = << >> /\ held = 0 /\ fresh = TRUE /\ rev = {} /\ counted = 0
    /\ c2s = << >> /\ s2c = << >> /\ nMoves = 0 /\ nSaves = 0 /\ nLoads = 0

M(t, i, d, a) == [t |-> t, i |-> i, d |-> d, a |-> a]

\* The server's state through one step: numbered changes, one at a time.
S0 == [log |-> log, held |-> held, q |-> s2c, rev |-> rev, counted |-> counted, gift |-> gift]
Numb(S, p, d) == [S EXCEPT !.log = Append(@, [p |-> p, d |-> d]), !.held = IF fresh THEN @ + d ELSE @,
                           !.q = Append(@, M("chg", Len(S.log), d, 0))]
\* One taken out of the pile for a world that has it already; the pile no longer has it: two worlds do (counted).
\* (With C not listed the server can't tell: a load waits for the listing, Settle's rule in the model's GLoad.)
Out(S) == IF S.held > 0 THEN Numb(S, NoP, -1) ELSE [S EXCEPT !.counted = @ + 1]
Commit(S) == /\ log' = S.log /\ held' = S.held /\ s2c' = S.q /\ rev' = S.rev /\ counted' = S.counted /\ gift' = S.gift

-----------------------------------------------------------------------------
(* ---- the friends ---- *)

Give ==
    /\ gift = "none" /\ f[Giver].inv = 1 /\ ~f[Giver].gave
    /\ f' = [f EXCEPT ![Giver].inv = 0, ![Giver].gave = TRUE]
    /\ gift' = "lying"
    /\ UNCHANGED <<hvars, log, held, fresh, rev, counted, c2s, s2c, nvars>>

\* The gift taken as today, before it is taken in.
TakeGift(g) ==
    /\ gift = "lying" /\ nMoves < MaxMoves
    /\ f' = [f EXCEPT ![g].inv = @ + 1, ![g].took = TRUE]
    /\ gift' = g /\ nMoves' = nMoves + 1
    /\ UNCHANGED <<hvars, log, held, fresh, rev, counted, c2s, s2c, nSaves, nLoads>>

\* From and into the pile.
Move(g, d) ==
    /\ fresh /\ nMoves < MaxMoves
    /\ IF d < 0 THEN held > 0 ELSE f[g].inv > 0
    /\ Commit(Numb(S0, g, d))
    /\ f' = [f EXCEPT ![g].inv = @ - d]
    /\ nMoves' = nMoves + 1
    /\ UNCHANGED <<hvars, fresh, c2s, nSaves, nLoads>>

GSave(g) ==
    /\ g \in Loaders /\ nSaves < MaxSaves
    /\ f' = [f EXCEPT ![g].save = [inv |-> f[g].inv, gave |-> f[g].gave, took |-> f[g].took, next |-> Len(log),
                                         lacks |-> {i \in rev : log[i + 1].p = g}]]  \* (the co-save's own list)
    /\ nSaves' = nSaves + 1
    /\ UNCHANGED <<hvars, svars, c2s, s2c, nMoves, nLoads>>

\* A friend's load: their record settles the gift (DropStore::Reconcile), then their numbered changes their world lacks are
\* undone, and those it has again are done again (StorageBook::Settle); what adds goes first.
RECURSIVE Each(_, _, _)
Each(Op(_, _), S, is) == IF is = {} THEN S ELSE LET i == CHOOSE i \in is : \A x \in is : i <= x IN Each(Op, Op(S, i), is \ {i})
GLoad(g) ==
    /\ g \in Loaders /\ nLoads < MaxLoads /\ fresh
    /\ LET s   == f[g].save
           has == (g = Giver /\ ~s.gave) \/ s.took   \* that world has the weapon by the gift, or had it from it
           G1  == IF g = Giver /\ ~s.gave /\ gift # "kept" /\ gift # "none"
                    THEN CASE gift = "lying" -> [S0 EXCEPT !.gift = "kept"]
                           [] gift = "pile"  -> IF Rule("withdraw") THEN [Out(S0) EXCEPT !.gift = "kept"] ELSE S0
                           [] OTHER          -> [S0 EXCEPT !.counted = @ + (IF gift = g THEN 0 ELSE 1), !.gift = "kept"]
                  ELSE IF g = Giver /\ s.gave /\ ~s.took /\ gift = "kept" THEN [S0 EXCEPT !.gift = "lying"]
                  ELSE IF gift = g /\ ~s.took THEN [S0 EXCEPT !.gift = "lying"]
                  ELSE IF s.took /\ gift = "lying" THEN [S0 EXCEPT !.gift = g]
                  ELSE IF s.took /\ gift = "pile" THEN (IF Rule("withdraw") THEN [Out(S0) EXCEPT !.gift = g] ELSE S0)
                  ELSE IF s.took /\ gift # g THEN [S0 EXCEPT !.counted = @ + 1]
                  ELSE S0
           mine  == {i \in 0..(Len(log) - 1) : log[i + 1].p = g}
           undo  == {i \in mine : (i >= s.next \/ i \in s.lacks) /\ i \notin rev}
           redo  == {i \in mine : i < s.next /\ i \notin s.lacks /\ i \in rev}
           Add(S, i) == [Numb(S, NoP, 1) EXCEPT !.rev = IF i \in undo THEN @ \cup {i} ELSE @ \ {i}]
           Sub(S, i) == [Out(S) EXCEPT !.rev = IF i \in undo THEN @ \cup {i} ELSE @ \ {i}]
           adds  == {i \in undo : log[i + 1].d < 0} \cup {i \in redo : log[i + 1].d > 0}
           subs  == (undo \cup redo) \ adds
       IN Commit(Each(Sub, Each(Add, G1, adds), subs))
    /\ f' = [f EXCEPT ![g].inv = f[g].save.inv, ![g].gave = f[g].save.gave, ![g].took = f[g].save.took]
    /\ nLoads' = nLoads + 1
    /\ UNCHANGED <<hvars, fresh, c2s, nMoves, nSaves>>

-----------------------------------------------------------------------------
(* ---- taking it in ---- *)

SrvIntake ==
    /\ Rule("numbered") /\ gift = "lying"  \* (the listing may be stale: the next one counts it)
    /\ Commit([Numb(S0, NoP, 1) EXCEPT !.gift = "pile"])
    /\ UNCHANGED <<hvars, f, fresh, c2s, nvars>>

\* The host's game claims it: granted if it still lies there.
SrvGrant ==
    /\ ~Rule("numbered") /\ gift = "lying" /\ fresh
    /\ gift' = H /\ s2c' = Append(s2c, M("grant", 0, 0, 0))
    /\ UNCHANGED <<hvars, f, log, held, fresh, rev, counted, c2s, nvars>>

-----------------------------------------------------------------------------
(* ---- the host's game ---- *)

HostRecv ==
    /\ s2c # << >>
    /\ LET m == Head(s2c) IN
       CASE m.t = "grant" /\ ~hAsking ->  \* (one from before a load is no claim of this world's: left, and its record says so)
              /\ hC' = hC + 1 /\ hTook' = TRUE /\ hListed' = FALSE
              /\ UNCHANGED <<hNext, hAsking, c2s>>
         [] m.t = "chg" /\ m.i = hNext ->
              /\ hNext' = hNext + 1
              /\ IF hC + m.d < 0 THEN hC' = 0 /\ hListed' = FALSE /\ c2s' = Append(c2s, M("short", m.i, 0, 0))
                                 ELSE hC' = hC + m.d /\ UNCHANGED <<hListed, c2s>>
              /\ UNCHANGED <<hTook, hAsking>>
         [] m.t = "caught" -> hAsking' = FALSE /\ UNCHANGED <<hC, hNext, hTook, hListed, c2s>>
         [] OTHER -> UNCHANGED <<hC, hNext, hTook, hListed, hAsking, c2s>>
    /\ s2c' = Tail(s2c)
    /\ UNCHANGED <<hSave, f, svars, nvars>>

HostList ==
    /\ ~hListed /\ ~hAsking
    /\ hListed' = TRUE /\ c2s' = Append(c2s, M("list", hNext, hC, 0))
    /\ UNCHANGED <<hC, hNext, hTook, hSave, hAsking, f, svars, s2c, nvars>>

HostSave ==
    /\ H \in Loaders /\ nSaves < MaxSaves
    /\ hSave' = [c |-> hC, next |-> hNext, took |-> hTook] /\ nSaves' = nSaves + 1
    /\ UNCHANGED <<hC, hNext, hTook, hListed, hAsking, f, svars, c2s, s2c, nMoves, nLoads>>

HostLoad ==
    /\ H \in Loaders /\ nLoads < MaxLoads
    /\ hC' = hSave.c /\ hNext' = hSave.next /\ hTook' = hSave.took /\ hListed' = FALSE /\ hAsking' = TRUE
    /\ c2s' = Append(c2s, M("req", hSave.next, 0, IF hSave.took THEN 1 ELSE 0)) /\ nLoads' = nLoads + 1
    /\ UNCHANGED <<hSave, f, svars, s2c, nMoves, nSaves>>

RECURSIVE SumD(_, _)
SumD(l, from) == IF from >= Len(l) THEN 0 ELSE l[from + 1].d + SumD(l, from + 1)
SrvRecv ==
    /\ c2s # << >>
    /\ c2s' = Tail(c2s)
    /\ LET m == Head(c2s) IN
       CASE m.t = "list" ->
              /\ LET h == m.d + SumD(log, m.i) IN held' = IF h < 0 THEN 0 ELSE h
              /\ fresh' = ~(\E k \in 2..Len(c2s) : c2s[k].t = "req")
              /\ UNCHANGED <<f, gift, log, rev, counted, s2c>>
         [] m.t = "req" ->
              /\ fresh' = FALSE /\ held' = 0
              /\ s2c' = s2c \o [k \in 1..(Len(log) - m.i) |-> M("chg", m.i + k - 1, log[m.i + k].d, 0)] \o << M("caught", 0, 0, 0) >>
              /\ gift' = IF gift = H /\ m.a = 0 THEN "lying" ELSE gift  \* its record: that world didn't take it
              /\ UNCHANGED <<f, log, rev, counted>>
         [] m.t = "short" ->
              \* What the take never had goes back out of the taker's hands, if it is there still.
              LET e == log[m.i + 1] IN
              /\ log' = [log EXCEPT ![m.i + 1].d = 0]
              /\ held' = IF fresh THEN held + 1 ELSE held
              /\ IF e.p \in Friends /\ f[e.p].inv > 0 THEN f' = [f EXCEPT ![e.p].inv = @ - 1] /\ UNCHANGED counted
                                                      ELSE counted' = counted + 1 /\ UNCHANGED f
              /\ UNCHANGED <<gift, fresh, rev, s2c>>
    /\ UNCHANGED <<hvars, nvars>>

Next ==
    \/ Give \/ SrvIntake \/ SrvGrant \/ HostRecv \/ HostList \/ HostSave \/ HostLoad \/ SrvRecv
    \/ \E g \in Friends : TakeGift(g) \/ Move(g, -1) \/ Move(g, 1) \/ GSave(g) \/ GLoad(g)

Spec == Init /\ [][Next]_vars

-----------------------------------------------------------------------------
RECURSIVE Sum(_)
Sum(G) == IF G = {} THEN 0 ELSE LET g == CHOOSE g \in G : TRUE IN f[g].inv + Sum(G \ {g})
Total == hC + Sum(Friends) + (IF gift = "lying" THEN 1 ELSE 0)
Rest == c2s = << >> /\ s2c = << >> /\ hListed /\ ~hAsking /\ fresh
NoLossAtRest == Rest => Total >= 1
NoUncountedDupeAtRest == Rest => Total <= 1 + counted
\* With only the host loading, nobody's world has a weapon the session doesn't know of: nothing may be doubled at all.
NoDupeAtRest == Rest => Total <= 1
BookAtRest == Rest => held = hC
\* What the server counts as doubled really was used by another: with nobody moving anything, nothing is.
NothingCounted == nMoves = 0 => counted = 0
=============================================================================
