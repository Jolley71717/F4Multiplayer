------------------------------ MODULE JoinSync ------------------------------
(***************************************************************************)
(* Joining, rejoining and the session's numbered container changes.         *)
(*                                                                          *)
(* The server numbers every container change a game reports (its log,       *)
(* common/Server.cpp containerChanges) and sends it live to every welcomed  *)
(* game, the reporter too. A game that says hello asks for the changes from *)
(* the first number its world lacks and gets them in a world state; changes *)
(* that come early wait for the ones before them, a number it has is a      *)
(* duplicate (src/game/ContainerLedger.h). A world state can be owed (the   *)
(* player's budget): no live change goes to the player meanwhile, and the   *)
(* world state, when it goes, carries them. The server writes its log to    *)
(* the session file now and then; a server that stops and starts again     *)
(* reads the log back from the file, so a game's world can be ahead of it.  *)
(*                                                                          *)
(* A change is a take from or a put into a container, made at once in the  *)
(* maker's world (the engine); what counts here is that every game's world  *)
(* gets each change of the session once.                                    *)
(*                                                                          *)
(* README.md maps every variable and action to the code (file:line).        *)
(***************************************************************************)
EXTENDS Naturals, Sequences, FiniteSets, TLC

CONSTANTS
    Players,         \* the games (model values)
    Host,            \* the host's own game: on loopback, its link never fails; it restarts with the server
    Makers,          \* the players who make container changes in a run
    MaxChanges,      \* container changes made in a run
    MaxDisconnects,  \* link failures of the other games in a run
    MaxRestarts,     \* times the server (the host's game) stops and starts again from the session file
    MaxAsks,         \* gap requests (kRequestWorldState kGap) in a run
    Budget,          \* TRUE: a world state can be owed (the player's world-state budget is spent)
    NoReq,           \* no request out (a model value)
    Fixes            \* suggested fixes (README): a subset of {"rewind", "keep", "reread"}; {} is the code before
                     \* "reread", which the code has now ({"reread"} is the code as it is, README.md)

Changes == 1..MaxChanges

VARIABLES
    \* ---- each game's world
    has,       \* has[g][c]: how many times change c went into g's world (its maker's: once, as it was made)
    \* ---- each game's session state (src/net/Session.cpp, src/game/ContainerLedger.h)
    cState,    \* "in" (welcomed), "joining" (hello sent), "out" (no link)
    next,      \* Ledger::next: the first number our world lacks
    ahead,     \* Ledger::ahead: changes that came early, as <<number, change>>
    req,       \* Ledger::requested: the number our last request asked from (NoReq: none out)
    runOf,     \* (fix "rewind") the server run our count is of
    unacked,   \* (fix "keep") our changes not yet heard back numbered
    \* ---- the server (common/Server.cpp)
    log,       \* containerChanges: the change of each number (index 1 is number 0)
    saved,     \* how much of the log the session file holds
    restored,  \* (fixes "rewind", "reread") how much of the log was read back from the file at the last start (changesReadBack)
    run,       \* (fixes "rewind", "reread") which start of the server this is
    counted,   \* (fix "reread") the games sent a world state since the server last started (countedThisRun)
    sIn,       \* Player::welcomed
    owed,      \* Player::worldStateOwed
    owedFrom,  \* Player::owedFrom
    \* ---- reliable, ordered links
    c2s, s2c,
    \* ---- bookkeeping and bounds
    maker,     \* maker[c]: who made change c (none yet: not in DOMAIN use, see Made)
    nMade, crashLost, nDisc, nRestarts, nAsks

client == <<cState, next, ahead, req, runOf, unacked>>
server == <<log, saved, restored, run, counted, sIn, owed, owedFrom>>
counts == <<maker, nMade, crashLost, nDisc, nRestarts, nAsks>>
vars == <<has, client, server, c2s, s2c, counts>>

Made == 1..nMade
Range(s) == {s[k] : k \in 1..Len(s)}
Min(a, b) == IF a < b THEN a ELSE b

-----------------------------------------------------------------------------
(* Messages *)
Msg(t, i, c, s, r) == [t |-> t, i |-> i, c |-> c, s |-> s, r |-> r]
MReport(c)      == Msg("report", 0, c, << >>, 0)        \* kReportContainer
MHello(from, r) == Msg("hello", from, 0, << >>, r)      \* kHello, its WorldRequest (containerFrom; fix: the run)
MGap(from, r)   == Msg("gap", from, 0, << >>, r)        \* kRequestWorldState kGap
MWelcome        == Msg("welcome", 0, 0, << >>, 0)       \* kWelcome
MLive(i, c)     == Msg("live", i, c, << >>, run)        \* kContainerChanged: number i is change c (fix: the run)
MWorld(f, s)    == Msg("world", f, 0, s, run)           \* kWorldState: containerFirstIndex f, the changes from it (fix: the run)

SendC(g, m) == IF sIn[g] THEN [c2s EXCEPT ![g] = Append(@, m)] ELSE c2s

\* The server reaches q while it has q welcomed and q's game has a link (a game whose link failed and that has said hello
\* again on the same Steam connection hears it before its welcome: HandlePacket takes container changes at any time).
Reaches(q) == sIn[q] /\ cState[q] # "out"

\* The numbered changes from number f on, as the world state carries them (Server.cpp sendWorldState 1279-1396, the changes 1335-1356).
WorldFrom(f) == [k \in 1..(Len(log) - f) |-> <<f + k - 1, log[f + k]>>]

\* What the server answers a request from `from` with (giveWorldState 1409-1423; the hello's, 2081; a request's, 5195).
\* Fix "rewind": a request whose count is of an earlier run starts no later than what the file gave back.
\* An owed one keeps what was asked; the log's end is taken when it is sent (WorldMsgs).
FromFor(from, r) == IF "rewind" \in Fixes /\ r # run THEN Min(from, restored) ELSE from

\* The world state asked from `asked` as the server sends it to g (sendWorldState 1279-1396): from no later than the log's
\* end. Fix "reread" (the code now): the first one a game gets since the server read its log back from the file, asked
\* from past what the file held while this run has numbered more since, goes back to the file's end: an empty one there
\* first (OnChunk counts again from it: an answer below what was asked that has nothing), then the changes from there.
\* The server can't tell whether the game took it.
Reread(g, from) == "reread" \in Fixes /\ run > 0 /\ g \notin counted /\ from > restored
WorldMsgs(g, asked) ==
    LET from == Min(asked, Len(log)) IN
    IF Reread(g, from) THEN <<MWorld(restored, << >>), MWorld(restored, WorldFrom(restored))>>
    ELSE <<MWorld(from, WorldFrom(from))>>
Counted(g) == IF "reread" \in Fixes THEN counted \cup {g} ELSE counted

-----------------------------------------------------------------------------
(* The receiving end: ContainerLedger::Ledger and Receiver, as one record st = [next, ahead, got, unacked]. *)

\* Receiver::Deliver (ContainerLedger.h:392-414): our own change never goes in (made here, it is in our world already);
\* anyone else's does. Fix "keep": our own, heard back, is acknowledged.
Deliver(g, st, c) ==
    IF maker[c] = g THEN [st EXCEPT !.unacked = @ \ {c}]
    ELSE [st EXCEPT !.got[c] = @ + 1]

RECURSIVE Release(_, _)
\* Ledger::Release (ContainerLedger.h:207-218): what waited for the number we just reached goes in, as far as it runs.
Release(g, st) ==
    IF \E a \in st.ahead : a[1] = st.next
       THEN LET a == CHOOSE a \in st.ahead : a[1] = st.next
            IN Release(g, Deliver(g, [st EXCEPT !.next = @ + 1, !.ahead = @ \ {a}], a[2]))
       ELSE st

\* Ledger::Offer (ContainerLedger.h:85-114).
Offer(g, st, e) ==
    LET i == e[1] IN
    IF i < st.next \/ \E a \in st.ahead : a[1] = i THEN st                    \* a duplicate
    ELSE IF i > st.next THEN [st EXCEPT !.ahead = @ \cup {e}]                 \* waits for the ones before it
    ELSE Release(g, Deliver(g, [st EXCEPT !.next = @ + 1], e[2]))

RECURSIVE OfferAll(_, _, _)
OfferAll(g, st, s) == IF s = << >> THEN st ELSE OfferAll(g, Offer(g, st, Head(s)), Tail(s))

\* Ledger::OnChunk (ContainerLedger.h:135-165), before the chunk's changes are offered. One chunk: WORLD_STATE_CHUNK
\* (Protocol.h:2791) is 4000, more than any model's log, so a chunk is never full and strays are let go.
\* Fix "rewind": a world state of another run of the server than our count's starts our count again where it starts
\* (Ledger::Restart): nothing waiting from the earlier run is kept.
OnChunk(st, asked, f, n, newRun) ==
    IF "rewind" \in Fixes /\ newRun THEN [st EXCEPT !.next = f, !.ahead = {}]
    ELSE IF asked = NoReq \/ f > asked THEN st
    ELSE IF f = asked THEN [st EXCEPT !.ahead = {a \in @ : a[1] < f + n}]
    ELSE IF n # 0 THEN st
    ELSE [st EXCEPT !.next = f, !.ahead = {}]

StateOf(g) == [next |-> next[g], ahead |-> ahead[g], got |-> has[g], unacked |-> unacked[g]]
Store(g, st) ==
    /\ next' = [next EXCEPT ![g] = st.next]
    /\ ahead' = [ahead EXCEPT ![g] = st.ahead]
    /\ has' = [has EXCEPT ![g] = st.got]
    /\ unacked' = [unacked EXCEPT ![g] = st.unacked]

-----------------------------------------------------------------------------
Init ==
    /\ has = [g \in Players |-> [c \in Changes |-> 0]]
    /\ cState = [g \in Players |-> "in"]
    /\ next = [g \in Players |-> 0]
    /\ ahead = [g \in Players |-> {}]
    /\ req = [g \in Players |-> NoReq]
    /\ runOf = [g \in Players |-> 0]
    /\ unacked = [g \in Players |-> {}]
    /\ log = << >>
    /\ saved = 0
    /\ restored = 0
    /\ run = 0
    /\ counted = {}
    /\ sIn = [g \in Players |-> TRUE]
    /\ owed = [g \in Players |-> FALSE]
    /\ owedFrom = [g \in Players |-> 0]
    /\ c2s = [g \in Players |-> << >>]
    /\ s2c = [g \in Players |-> << >>]
    /\ maker = [c \in Changes |-> Host]
    /\ nMade = 0
    /\ crashLost = {}
    /\ nDisc = 0
    /\ nRestarts = 0
    /\ nAsks = 0

-----------------------------------------------------------------------------
(* The games *)

\* Our player takes from or puts into a container: in our world at once (the engine). The move is reported
\* (WorldSync.cpp ContainerWatcher 1150-1171 -> ReportMoves 1672-1686 -> Queue) and goes only while we are welcomed
\* (Session.cpp SendWorldEvents 1338-1345: what is taken out at other times is dropped; WorldSync::Reset clears what
\* waits, 3798-3800). Fix "keep": every change is kept until it is heard back numbered.
Make(g) ==
    /\ g \in Makers
    /\ nMade < MaxChanges
    /\ LET c == nMade + 1 IN
          /\ nMade' = c
          /\ maker' = [maker EXCEPT ![c] = g]
          /\ has' = [has EXCEPT ![g][c] = 1]
          /\ c2s' = IF cState[g] = "in" THEN SendC(g, MReport(c)) ELSE c2s
          /\ unacked' = IF "keep" \in Fixes THEN [unacked EXCEPT ![g] = @ \cup {c}] ELSE unacked
    /\ UNCHANGED <<cState, next, ahead, req, runOf, server, s2c, crashLost, nDisc, nRestarts, nAsks>>

\* A live change (Session.cpp HandlePacket kContainerChanged 784-788 -> WorldSync::ApplyContainerChange 3372 ->
\* LootSync::Live -> Receiver::Live, ContainerLedger.h:354-359). Fix "rewind": a live change of another run than our
\* count's is let go: the world state of its run, which we have yet to get, is made after it and carries it.
RecvLive(g) ==
    /\ cState[g] # "out"
    /\ s2c[g] # << >>
    /\ Head(s2c[g]).t = "live"
    /\ s2c' = [s2c EXCEPT ![g] = Tail(@)]
    /\ IF "rewind" \in Fixes /\ Head(s2c[g]).r # runOf[g]
          THEN UNCHANGED <<has, next, ahead, unacked>>
          ELSE Store(g, Offer(g, StateOf(g), <<Head(s2c[g]).i, Head(s2c[g]).c>>))
    /\ UNCHANGED <<cState, req, runOf, server, c2s, counts>>

\* The welcome (Session.cpp 518-541; LootSync::OnWelcome -> Receiver::OnWelcome, ContainerLedger.h:283-295: the same
\* session, so the count stays).
RecvWelcome(g) ==
    /\ cState[g] = "joining"
    /\ s2c[g] # << >>
    /\ Head(s2c[g]).t = "welcome"
    /\ s2c' = [s2c EXCEPT ![g] = Tail(@)]
    /\ cState' = [cState EXCEPT ![g] = "in"]
    /\ UNCHANGED <<has, next, ahead, req, runOf, unacked, server, c2s, counts>>

\* A world state (Session.cpp kWorldState 1077-1081 -> WorldSync::ApplyWorldState 3191-3226 -> LootSync::CatchUp ->
\* Receiver::CatchUp, ContainerLedger.h:363-373: OnChunk, then every change offered). It answers our request. Taken
\* before our welcome too (HandlePacket has no check): an owed one the server still sent on the old connection.
\* Fix "rewind": our count is of the run the world state says. Fix "keep": what we made and haven't heard back goes
\* again, once the world state is in.
RecvWorld(g) ==
    /\ cState[g] # "out"
    /\ s2c[g] # << >>
    /\ Head(s2c[g]).t = "world"
    /\ LET m == Head(s2c[g])
           st == OfferAll(g, OnChunk(StateOf(g), req[g], m.i, Len(m.s), m.r # runOf[g]), m.s)
       IN /\ Store(g, st)
          /\ s2c' = [s2c EXCEPT ![g] = Tail(@)]
          /\ req' = [req EXCEPT ![g] = NoReq]
          /\ c2s' = IF "keep" \in Fixes
                       THEN [c2s EXCEPT ![g] = IF sIn[g] THEN @ \o [k \in 1..Cardinality(st.unacked) |->
                                MReport(CHOOSE c \in st.unacked : Cardinality({d \in st.unacked : d < c}) = k - 1)] ELSE @]
                       ELSE c2s
          /\ runOf' = [runOf EXCEPT ![g] = m.r]
    /\ UNCHANGED <<cState, server, counts>>

\* Changes wait behind a gap with nothing arriving: the server is asked again (WorldSync.cpp 3583-3592, LootSync::Due
\* 561-568, Ledger::Due). The skip after five asks (Ledger::Skip) is left out.
AskGap(g) ==
    /\ cState[g] = "in"
    /\ ahead[g] # {}
    /\ req[g] = NoReq
    /\ nAsks < MaxAsks
    /\ nAsks' = nAsks + 1
    /\ req' = [req EXCEPT ![g] = next[g]]
    /\ c2s' = SendC(g, MGap(next[g], runOf[g]))
    /\ UNCHANGED <<has, cState, next, ahead, runOf, unacked, server, s2c, maker, nMade, crashLost, nDisc, nRestarts>>

\* Our game's link goes (Session.cpp OnDisconnected 1223; LootSync::OnDisconnected: the count stays, "a reconnect
\* carries on from it"). What the server sent and we hadn't read is lost.
ClientDrop(g) ==
    /\ g # Host
    /\ cState[g] \in {"in", "joining"}
    /\ LET another == sIn[g] \/ cState[g] = "joining"
       IN /\ another => nDisc < MaxDisconnects
          /\ nDisc' = IF another THEN nDisc + 1 ELSE nDisc
    /\ cState' = [cState EXCEPT ![g] = "out"]
    /\ s2c' = [s2c EXCEPT ![g] = << >>]
    /\ req' = [req EXCEPT ![g] = NoReq]
    /\ UNCHANGED <<has, next, ahead, runOf, unacked, server, c2s, maker, nMade, crashLost, nRestarts, nAsks>>

\* A hello again: it asks for everything our world lacks (LootSync::Hello 366-370 -> Receiver::Request).
Rejoin(g) ==
    /\ cState[g] = "out"
    /\ cState' = [cState EXCEPT ![g] = "joining"]
    /\ req' = [req EXCEPT ![g] = next[g]]
    /\ c2s' = [c2s EXCEPT ![g] = Append(@, MHello(next[g], runOf[g]))]
    /\ UNCHANGED <<has, next, ahead, runOf, unacked, server, s2c, counts>>

-----------------------------------------------------------------------------
(* The server *)

\* A container change reported (Server.cpp handleContainer 2962 -> takeContainerChange 2936-2958): numbered, and sent
\* to every welcomed game the world state isn't owed to, the reporter too. Fix "keep": a change it has numbered
\* already is not numbered again.
SrvReport(g) ==
    /\ c2s[g] # << >>
    /\ Head(c2s[g]).t = "report"
    /\ c2s' = [c2s EXCEPT ![g] = Tail(@)]
    /\ LET c == Head(c2s[g]).c
           i == Len(log)
       IN IF sIn[g] /\ ~("keep" \in Fixes /\ c \in Range(log))
             THEN /\ log' = Append(log, c)
                  /\ s2c' = [q \in Players |-> IF Reaches(q) /\ ~owed[q] THEN Append(s2c[q], MLive(i, c)) ELSE s2c[q]]
             ELSE UNCHANGED <<log, s2c>>
    /\ UNCHANGED <<has, client, saved, restored, run, counted, sIn, owed, owedFrom, counts>>

\* The world state, now or owed (giveWorldState 1409-1423: owed when the budget is spent; asking again while it is
\* owed only moves where it starts).
Give(g, from) ==
    IF owed[g] THEN /\ owedFrom' = [owedFrom EXCEPT ![g] = Min(@, from)]
                    /\ UNCHANGED <<owed, counted>>
                    /\ s2c' = s2c
    ELSE \/ /\ s2c' = [s2c EXCEPT ![g] = @ \o WorldMsgs(g, from)]
            /\ counted' = Counted(g)
            /\ UNCHANGED <<owed, owedFrom>>
         \/ /\ Budget
            /\ owed' = [owed EXCEPT ![g] = TRUE]
            /\ owedFrom' = [owedFrom EXCEPT ![g] = from]
            /\ s2c' = s2c
            /\ UNCHANGED counted

\* A hello (welcome 5206-5225 -> handleHello 1812-2081): a hello on a connection the server still has leaves first.
\* The welcome, then the world state from where the hello asks (the same session).
SrvHello(g) ==
    /\ c2s[g] # << >>
    /\ Head(c2s[g]).t = "hello"
    /\ c2s' = [c2s EXCEPT ![g] = Tail(@)]
    /\ sIn' = [sIn EXCEPT ![g] = TRUE]
    /\ IF cState[g] = "out"
          THEN /\ s2c' = s2c  \* the welcome and world state go, and are lost with the link
               /\ counted' = Counted(g)
               /\ owed' = [owed EXCEPT ![g] = FALSE]
               /\ UNCHANGED owedFrom
          ELSE LET from == FromFor(Head(c2s[g]).i, Head(c2s[g]).r)
                   withWelcome == [s2c EXCEPT ![g] = Append(@, MWelcome)]
               IN \/ /\ s2c' = [withWelcome EXCEPT ![g] = @ \o WorldMsgs(g, from)]
                     /\ counted' = Counted(g)
                     /\ owed' = [owed EXCEPT ![g] = FALSE]
                     /\ UNCHANGED owedFrom
                  \/ /\ Budget
                     /\ s2c' = withWelcome
                     /\ owed' = [owed EXCEPT ![g] = TRUE]
                     /\ owedFrom' = [owedFrom EXCEPT ![g] = from]
                     /\ UNCHANGED counted
    /\ UNCHANGED <<has, client, log, saved, restored, run, counts>>

\* A gap request (handleWorldRequest 5139-5204).
SrvGap(g) ==
    /\ c2s[g] # << >>
    /\ Head(c2s[g]).t = "gap"
    /\ c2s' = [c2s EXCEPT ![g] = Tail(@)]
    /\ IF sIn[g] /\ cState[g] # "out"
          THEN Give(g, FromFor(Head(c2s[g]).i, Head(c2s[g]).r))
          ELSE /\ UNCHANGED <<s2c, owed, owedFrom>>
               /\ counted' = IF sIn[g] /\ ~owed[g] THEN Counted(g) ELSE counted  \* sent, and lost with the link
    /\ UNCHANGED <<has, client, log, saved, restored, run, sIn, counts>>

\* The budget refilled: the owed world state goes (the tick, Server.cpp 6002-6011).
SrvPayOwed(g) ==
    /\ owed[g]
    /\ owed' = [owed EXCEPT ![g] = FALSE]
    /\ s2c' = IF Reaches(g) THEN [s2c EXCEPT ![g] = @ \o WorldMsgs(g, owedFrom[g])] ELSE s2c
    /\ counted' = Counted(g)
    /\ UNCHANGED <<has, client, log, saved, restored, run, sIn, owedFrom, c2s, counts>>

\* The session file is written (every 15 s; the log with it).
SrvWrite ==
    /\ saved < Len(log)
    /\ saved' = Len(log)
    /\ UNCHANGED <<has, client, log, restored, run, counted, sIn, owed, owedFrom, c2s, s2c, counts>>

\* The server goes away for good and starts again from the session file (the host's game crashed or quit, and hosts
\* again): the log is what the file held; what was numbered after it, or was on its way, is lost to the session
\* (crashLost: a crash, not a sync fault). The host's own game comes back with a world as the file had it (its save
\* is taken to match the file: a simplification) and is welcomed first; every other game's link is gone.
SrvRestart ==
    /\ nRestarts < MaxRestarts
    /\ nRestarts' = nRestarts + 1
    /\ LET kept == SubSeq(log, 1, saved) IN
          /\ log' = kept
          /\ crashLost' = crashLost \cup {c \in Made : c \notin Range(kept)}
          /\ has' = [g \in Players |-> IF g = Host THEN [c \in Changes |-> IF c \in Range(kept) THEN 1 ELSE 0] ELSE has[g]]
    /\ restored' = saved
    /\ run' = run + 1
    /\ counted' = IF "reread" \in Fixes THEN {Host} ELSE {}  \* the host's game, welcomed first, counts what the file has
    /\ cState' = [g \in Players |-> IF g = Host THEN "in" ELSE "out"]
    /\ next' = [next EXCEPT ![Host] = saved]
    /\ ahead' = [ahead EXCEPT ![Host] = {}]
    /\ req' = [g \in Players |-> NoReq]
    /\ runOf' = [runOf EXCEPT ![Host] = run + 1]
    /\ unacked' = [unacked EXCEPT ![Host] = {}]
    /\ sIn' = [g \in Players |-> g = Host]
    /\ owed' = [g \in Players |-> FALSE]
    /\ c2s' = [g \in Players |-> << >>]
    /\ s2c' = [g \in Players |-> << >>]
    /\ UNCHANGED <<saved, owedFrom, maker, nMade, nDisc, nAsks>>

\* The server's timeout of a game's link (SteamTransport.cpp:177-183 -> leave): what the game sent and the server
\* hadn't read is lost.
ServerDrop(g) ==
    /\ g # Host
    /\ sIn[g]
    /\ cState[g] # "out" => nDisc < MaxDisconnects
    /\ nDisc' = IF cState[g] # "out" THEN nDisc + 1 ELSE nDisc
    /\ sIn' = [sIn EXCEPT ![g] = FALSE]
    /\ owed' = [owed EXCEPT ![g] = FALSE]
    /\ c2s' = [c2s EXCEPT ![g] = << >>]
    /\ UNCHANGED <<has, client, log, saved, restored, run, counted, owedFrom, s2c, maker, nMade, crashLost, nRestarts, nAsks>>

-----------------------------------------------------------------------------
Next ==
    \/ SrvWrite \/ SrvRestart
    \/ \E g \in Players :
          \/ Make(g) \/ RecvLive(g) \/ RecvWelcome(g) \/ RecvWorld(g) \/ AskGap(g) \/ ClientDrop(g) \/ Rejoin(g)
          \/ SrvReport(g) \/ SrvHello(g) \/ SrvGap(g) \/ SrvPayOwed(g) \/ ServerDrop(g)

Spec == Init /\ [][Next]_vars

-----------------------------------------------------------------------------
TypeOK ==
    /\ \A g \in Players : cState[g] \in {"in", "joining", "out"} /\ next[g] \in Nat /\ req[g] \in Nat \cup {NoReq}
    /\ \A g \in Players, c \in Changes : has[g][c] \in Nat
    /\ saved <= Len(log)

\* Nothing left to happen: everyone welcomed at both ends, no message on its way, no world state owed or asked for,
\* nothing waiting behind a gap.
Quiescent ==
    \A g \in Players : cState[g] = "in" /\ sIn[g] /\ c2s[g] = << >> /\ s2c[g] = << >> /\ ~owed[g] /\ req[g] = NoReq /\ ahead[g] = {}

\* No change goes into a world twice (ever, not only at rest).
NoDoubleApply == \A g \in Players, c \in Changes : has[g][c] <= 1

\* At rest every game's world has every change the session numbered.
NoLossAtRest == Quiescent => \A g \in Players, k \in 1..Len(log) : has[g][log[k]] >= 1

\* At rest every change made in a game is the session's (numbered), unless a server's restart lost it.
NoDroppedAtRest == Quiescent => \A c \in Made \ crashLost : c \in Range(log)

Symmetry == Permutations(Players \ {Host})
=============================================================================
