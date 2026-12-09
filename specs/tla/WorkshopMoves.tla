---------------------------- MODULE WorkshopMoves ----------------------------
(***************************************************************************)
(* Moving, scrapping and storing settlement pieces, 2 to 4 games           *)
(* (src/game/WorkshopSync.cpp, WorkshopApply.h, WorkshopInbox.h,           *)
(* WorkshopCells.h, WorkshopSettle.h, SharedMove.h, SharedWorkshop.h,      *)
(* common/WorkshopStore.h, common/Server.cpp).                             *)
(*                                                                          *)
(* Two pieces. P came with the settlement: a reference a plugin placed,    *)
(* the same in every game. Whoever moves it in workshop mode moves their   *)
(* own reference and reports it (kReportWorkshopItem, placed, under their  *)
(* player id); every other game moves its own P there when the report's    *)
(* turn comes, into the next cell too since PR 790, or files it until the  *)
(* spot's cell (and P's own) is attached here. A scrap (or a store) of P    *)
(* is reported the same way and takes P out of every world; under the      *)
(* shared-workshop rule a friend's scrap of it is asked of the host's game, *)
(* which scraps its own and reports that. Q is a piece the host built      *)
(* before the session: the host's game moves and scraps it, and the other  *)
(* games show a copy that follows its reports (made again in the next cell *)
(* when it goes there, the old copy deleted once its cell is attached).   *)
(* Under the rule a friend asks the host's game to move or scrap Q.        *)
(*                                                                          *)
(* The server keeps the last move of each piece (since PR 790, one move of *)
(* P whoever made it) and every scrap of P, relays each report to the      *)
(* others, and sends a joiner (and a game that loaded a save) what it      *)
(* keeps, all but what is kept under that player's own id. A game's own    *)
(* move of P is watched for 15 s and reported again if P stands elsewhere  *)
(* (WorkshopSettle).                                                       *)
(*                                                                          *)
(* Spots are abstract, each in an exterior cell: o and x in cell 1, y in   *)
(* cell 2 (next to 1), z in cell 3 (next to 2, not to 1; Layout "far").   *)
(* A game's attached cells change as its player walks in (Attach) or goes  *)
(* through a door (a loading screen: nothing read, every cell detached).  *)
(* P's reference is in memory where its cell is attached (it is not        *)
(* persistent). Time is abstract: the settle watch ends once everything    *)
(* sent has been read (15 s with a quick link), or at any moment with Slow.*)
(* README.md maps every variable and action to the code (file:line).       *)
(***************************************************************************)
EXTENDS Naturals, Sequences, FiniteSets, TLC

CONSTANTS
    Games,           \* the games (model values)
    H,               \* the host's game (its link is the hosted server's loopback: it never fails)
    Joiners,         \* games not in the session at first, which join later (a fresh save: P at o, no copy of Q)
    Away,            \* games whose player starts away from the settlement (no cell attached)
    Movers,          \* games whose player moves P in workshop mode
    Scrappers,       \* games whose player scraps P (and Q: the host's own, or asked of it under the rule)
    FriendMovers,    \* friends whose player moves their copy of Q under the rule (asked of the host: kMove)
    Droppers,        \* games whose link may fail (and rejoin)
    Loaders,         \* games that may load a save made before the session (P at o, Q where the host built it)
    WithQ,           \* TRUE: the host's built piece Q is in the model
    HostMovesQ,      \* TRUE: the host's player moves Q
    Shared,          \* TRUE: the shared-workshop rule (a friend's scrap of P or Q, a move of Q, is asked of the host)
    Layout,          \* "near": spots o, x (cell 1), y (cell 2); "far": and z (cell 3, two cells from o)
    Slow,            \* TRUE: a link may stall past the settle watch's 15 s, and past a request's ANSWER_WAIT
    Fixes,           \* suggested fixes (README): a subset of {"echo", "settle", "resend", "byref", "inline", "arrive", "ownworld",
                     \* "seen"}
    MaxMoves,        \* moves of P in all
    MaxScraps,       \* scraps of P or Q (or asks of one) in all
    MaxQMoves,       \* the host's moves of Q
    MaxAsks,         \* friends' moves of their copy of Q
    MaxDisconnects,  \* link failures in all
    MaxLoads,        \* loads in all
    MaxLoadings,     \* loading screens in all
    MaxSettles       \* the settle watch's reports again, in all (a bound: past it the watch stays, and no rest is reached)

ASSUME Cardinality(FriendMovers) <= 1 /\ H \notin FriendMovers

Friends == Games \ {H}
Pieces  == IF WithQ THEN {"P", "Q"} ELSE {"P"}
Spots   == IF Layout = "far" THEN {"o", "x", "y", "z"} ELSE {"o", "x", "y"}
CellOf(s) == CASE s = "o" -> 1 [] s = "x" -> 1 [] s = "y" -> 2 [] s = "z" -> 3
Cells   == {CellOf(s) : s \in Spots}
\* WorkshopCells::Waiting::Near (WorkshopCells.h:95-109): the cell and the eight around it.
Near(c) == {d \in Cells : d + 1 >= c /\ d <= c + 1}
Home    == "o"      \* where P stands in every save, and where the host's save has Q
QHome   == "x"

\* A report: whose (the key's player), which piece, placed/moved or scrapped, where, and (a ghost) st: of P, whether it is
\* a settle watch's report again; of Q, whether the host's game made the move for a friend's request (FriendMovers holds
\* one game at most: the one that asked).
NoItem == [k |-> H, p |-> "P", op |-> "none", s |-> Home, st |-> FALSE]
Item(g, p, op, s, st) == [k |-> g, p |-> p, op |-> op, s |-> s, st |-> st]
\* Messages: one shape for all.
M(t, it, f, ok, items) == [t |-> t, it |-> it, f |-> f, ok |-> ok, items |-> items]
Rep(it)      == M("rep", it, H, FALSE, << >>)      \* kReportWorkshopItem
Relay(it)    == M("item", it, H, FALSE, << >>)     \* kWorkshopItem
SReq(p)      == M("sreq", [NoItem EXCEPT !.p = p], H, FALSE, << >>)   \* kReportWorkshopRequest kScrap (or kStore)
MReq(s)      == M("mreq", [NoItem EXCEPT !.p = "Q", !.s = s], H, FALSE, << >>)  \* ... kMove
Ans(f, ok)   == M("ans", NoItem, f, ok, << >>)     \* kReportWorkshopAnswer / kWorkshopAnswer to a move
MHello       == M("hello", NoItem, H, FALSE, << >>)
MWorld       == M("world", NoItem, H, FALSE, << >>)  \* kRequestWorldState after a load
Welcome(its) == M("welcome", NoItem, H, FALSE, its)
Batch(its)   == M("batch", NoItem, H, FALSE, its)    \* the session's building after a load (sendWorkshop)
NoReq        == [on |-> FALSE, from |-> Home, to |-> Home, moved |-> FALSE, mine |-> FALSE]

SetToSeq(S) == CHOOSE f \in [1..Cardinality(S) -> S] : \A i, j \in 1..Cardinality(S) : i # j => f[i] # f[j]

VARIABLES
    \* ---- each game g
    pos,        \* pos[g][p]: where piece p stands in g's world ("gone": scrapped, or no copy of Q)
    grave,      \* grave[g]: spots of old copies of Q deleted while their cell was not attached (the graveyard)
    att,        \* att[g]: the cells attached in g's game
    loading,    \* loading[g]: on a loading screen
    queue,      \* queue[g]: reports in line (WorkshopInbox's queue), oldest first
    waiting,    \* waiting[g]: reports filed until a cell attaches (WorkshopCells::Waiting): an item, w (its cell), r (by reference)
    watch,      \* watch[g]: the settle watch of P (WorkshopSettle::Watch): "off", or the spot last reported
    cause,      \* cause[g]: (ghost) the last friend's report that moved P here was a settle watch's report again
    freq,       \* freq[g]: a friend's move of its copy of Q asked of the host (SharedMove): from, to; a report of Q applied
                \* since moved the copy elsewhere (the last one); the host's report of the move it made for us came
    lostRep,    \* lostRep[g]: (fix "resend") our last report of P that never reached the server
    goneSince,  \* goneSince[g]: (ghost) P was scrapped in g's world since its last load
    \* ---- links
    sIn,        \* sIn[g]: the server has g welcomed
    cState,     \* cState[g]: g's link: "in", "joining", "out"
    c2s, s2c,   \* each game's link, both ways
    \* ---- the server
    bMoves,     \* WorkshopStore built: [k, p, s], one per key (k, p)
    bScraps,    \* WorkshopStore scraps: [k, p, s] (P only)
    srvWord,    \* (ghost) the server's last word on each piece: a spot, or "gone" (a scrap is for good)
    \* ---- ghosts and bounds
    loop,       \* a settle watch's report again answered a friend's report again
    nMoves, nScraps, nQMoves, nAsks, nDisc, nLoads, nLoadings, nSettle

gvars  == <<pos, grave, att, loading, queue, waiting, watch, cause, freq, lostRep, goneSince>>
net    == <<sIn, cState, c2s, s2c>>
srv    == <<bMoves, bScraps, srvWord>>
bounds == <<loop, nMoves, nScraps, nQMoves, nAsks, nDisc, nLoads, nLoadings, nSettle>>
vars   == <<gvars, net, srv, bounds>>

HelloPending(g) == \E j \in 1..Len(c2s[g]) : c2s[g][j].t = "hello"
\* What the server sends g reaches it (a hello not yet read: down the closed connection, lost).
Reaches(g) == sIn[g] /\ cState[g] # "out" /\ ~HelloPending(g)
\* What g's game sends reaches the server (TakeOutgoing(welcomed): dropped while not welcomed; into a link the server
\* dropped: lost).
Sent(g) == cState[g] = "in" /\ sIn[g]

-----------------------------------------------------------------------------
Init ==
    /\ pos = [g \in Games |-> [p \in Pieces |-> IF p = "P" THEN Home ELSE IF g \in Joiners THEN "gone" ELSE QHome]]
    /\ grave = [g \in Games |-> {}]
    /\ att = [g \in Games |-> IF g \in Away THEN {} ELSE Cells]
    /\ loading = [g \in Games |-> FALSE]
    /\ queue = [g \in Games |-> << >>]
    /\ waiting = [g \in Games |-> {}]
    /\ watch = [g \in Games |-> "off"]
    /\ cause = [g \in Games |-> FALSE]
    /\ freq = [g \in Games |-> NoReq]
    /\ lostRep = [g \in Games |-> NoItem]
    /\ goneSince = [g \in Games |-> FALSE]
    /\ sIn = [g \in Games |-> g \notin Joiners]
    /\ cState = [g \in Games |-> IF g \in Joiners THEN "out" ELSE "in"]
    /\ c2s = [g \in Games |-> << >>]
    /\ s2c = [g \in Games |-> << >>]
    \* the host's walk reported Q at the session's start (BuiltWalk), so every game in it has its copy
    /\ bMoves = IF WithQ THEN {[k |-> H, p |-> "Q", s |-> QHome]} ELSE {}
    /\ bScraps = {}
    /\ srvWord = [p \in Pieces |-> IF p = "P" THEN Home ELSE QHome]
    /\ loop = FALSE
    /\ nMoves = 0 /\ nScraps = 0 /\ nQMoves = 0 /\ nAsks = 0 /\ nDisc = 0 /\ nLoads = 0 /\ nLoadings = 0 /\ nSettle = 0

-----------------------------------------------------------------------------
(* ---- what a game does with a report ---- *)

\* Our own report (Push, WorkshopSync.cpp:434; TakeOutgoing 10592: dropped while not welcomed). Fix "resend": one of P
\* that never reached the server is kept, and sent after the next welcome (LinkOutbox for the workshop's own reports).
SendOwn(g, it) ==
    /\ c2s' = [c2s EXCEPT ![g] = IF Sent(g) THEN Append(@, Rep(it)) ELSE @]
    /\ lostRep' = [lostRep EXCEPT ![g] = IF "resend" \notin Fixes \/ it.p # "P" THEN @ ELSE IF Sent(g) THEN NoItem ELSE it]

\* OursNewer (WorkshopSync.cpp:794-801, WorkshopApply::ForgetOlderOf with no key kept, WorkshopApply.h:416-428): our
\* player's move of P drops friends' moves of it in line or waiting for their cell; our scrap drops anything of it.
DropsOlder(w, it) == w.p = "P" /\ (it.op = "scrap" \/ w.op = "move")
OursNewer(g, it) ==
    /\ queue' = [queue EXCEPT ![g] = SelectSeq(@, LAMBDA m : ~DropsOlder(m, it))]
    /\ waiting' = [waiting EXCEPT ![g] = {w \in @ : ~DropsOlder(w, it)}]

\* A report waiting under another key is older than it (ForgetOlderOf with its key kept: a piece of the world only; a
\* newer move drops moves, a newer scrap anything).
Older(w, it) == it.p = "P" /\ w.p = "P" /\ <<w.k, w.p>> # <<it.k, it.p>> /\ (it.op = "scrap" \/ w.op = "move")
SameKey(w, it) == <<w.k, w.p>> = <<it.k, it.p>>

\* Inbox::Arrive (WorkshopInbox.h:30-34): what waits under the same key goes, the report goes in line. Fix "arrive": what
\* waits of the same piece of the world under another key and is older goes too, as Apply's ForgetOlderOf does (fix
\* "inline", in ApplyRes, is its twin for a report still in line).
Arrived(g, its) ==
    {w \in waiting[g] : \A i \in 1..Len(its) : ~SameKey(w, its[i]) /\ ~("arrive" \in Fixes /\ Older(w, its[i]))}

\* The report's turn come: WorkshopApply::Apply (WorkshopApply.h:434-459) and Place (263-378), against the game
\* (EngineWorld, WorkshopSync.cpp:2052-2152). What waited under its key, and what waits of the same piece of the world under
\* another key that is older, goes. A scrap of Q takes the copy away (its cell not attached: the graveyard deletes it
\* once it is, WorkshopSync.cpp:1463); a scrap of P takes ours out once its reference is in memory (TryScrapWorldRef
\* 1950-2040), else it waits, for its cell and for the reference (byRef). A move waits until the spot's cell is attached
\* (Loaded 2057-2061); Q's copy follows it, made again if it went to another cell (Follow, kRecreate); P is ours moved,
\* into the next cell too (MoveAcross 1077-1100) once our P is in memory (OwnLoaded 2104), and refused if ours is gone
\* (OwnPiece 2109-2120, ownRefused). A move filed waits for the spot's cell only (fix "byref": for P's reference too).
\* Fix "inline": a report is not filed while a newer one that would forget it is still in line behind it.
InLineNewer(g, it) == \E i \in 2..Len(queue[g]) : SameKey(it, queue[g][i]) \/ Older(it, queue[g][i])
ApplyRes(g, it) ==
    LET ws  == {w \in waiting[g] : ~SameKey(w, it) /\ ~Older(w, it)}
        cur == pos[g][it.p]
        W1(c, byref) == [k |-> it.k, p |-> it.p, op |-> it.op, s |-> it.s, st |-> it.st, w |-> c, r |-> byref]
        W(c, byref) == IF "inline" \in Fixes /\ InLineNewer(g, it) THEN {} ELSE {W1(c, byref)}
        gr  == IF cur # "gone" /\ CellOf(cur) \notin att[g] THEN grave[g] \cup {cur} ELSE grave[g]
    IN CASE it.op = "scrap" /\ it.p = "Q" ->
              [to |-> "gone", grave |-> gr, wait |-> ws]
         [] it.op = "scrap" /\ (cur = "gone" \/ CellOf(cur) \in att[g]) ->
              [to |-> "gone", grave |-> grave[g], wait |-> ws]
         [] it.op = "scrap" ->
              [to |-> cur, grave |-> grave[g], wait |-> ws \cup W(CellOf(it.s), TRUE)]
         [] CellOf(it.s) \notin att[g] ->
              [to |-> cur, grave |-> grave[g], wait |-> ws \cup W(CellOf(it.s), it.p = "P" /\ "byref" \in Fixes)]
         [] it.p = "Q" ->
              [to |-> it.s, grave |-> gr, wait |-> ws]
         [] cur = "gone" ->
              [to |-> "gone", grave |-> grave[g], wait |-> ws]
         [] CellOf(cur) \notin att[g] ->
              [to |-> cur, grave |-> grave[g], wait |-> ws \cup W(CellOf(it.s), "byref" \in Fixes)]
         [] OTHER ->
              [to |-> it.s, grave |-> grave[g], wait |-> ws]

\* The settle watch is not told (fix "settle": a friend's report that moves our P is where it stands now, for the watch).
ApplyEffects(g, it) ==
    LET res   == ApplyRes(g, it)
        moved == it.p = "P" /\ res.to # pos[g]["P"]
    IN /\ pos' = [pos EXCEPT ![g][it.p] = res.to]
       /\ grave' = [grave EXCEPT ![g] = res.grave]
       /\ waiting' = [waiting EXCEPT ![g] = res.wait]
       /\ cause' = [cause EXCEPT ![g] = IF moved THEN it.st ELSE @]
       /\ watch' = [watch EXCEPT ![g] = IF moved /\ @ # "off" /\ "settle" \in Fixes
                                           THEN (IF res.to = "gone" THEN "off" ELSE res.to) ELSE @]
       /\ goneSince' = [goneSince EXCEPT ![g] = @ \/ (it.p = "P" /\ res.to = "gone")]
       \* (a report of Q while we wait for our move's answer: the one the host made for us puts our copy where our player put
       \* it down, exactly; any other one somewhere else, as positions go)
       /\ freq' = [freq EXCEPT ![g] = IF @.on /\ it.p = "Q" THEN [@ EXCEPT !.moved = ~it.st, !.mine = @ \/ it.st]
                                      ELSE @]

ToItem(w) == [k |-> w.k, p |-> w.p, op |-> w.op, s |-> w.s, st |-> w.st]

-----------------------------------------------------------------------------
(* ---- a player in workshop mode ---- *)

CanPlay(g) == ~loading[g]

\* Our player moves P (the engine's own move: OnMoved WorkshopSync.cpp:815-826 -> ReportRef 556, SettleLater 615,
\* OursNewer 794). P and the spot are where our player is (their cells attached). Whatever the link's state: a move while
\* out of the session is the engine's, its report dropped.
PlayerMove(g, s) ==
    LET cur == pos[g]["P"]
        it  == Item(g, "P", "move", s, FALSE)
    IN /\ g \in Movers /\ nMoves < MaxMoves /\ CanPlay(g)
       /\ cur # "gone" /\ s # cur /\ CellOf(cur) \in att[g] /\ CellOf(s) \in att[g]
       /\ nMoves' = nMoves + 1
       /\ pos' = [pos EXCEPT ![g]["P"] = s]
       /\ SendOwn(g, it)
       /\ OursNewer(g, it)
       /\ watch' = [watch EXCEPT ![g] = s]
       /\ cause' = [cause EXCEPT ![g] = FALSE]
       /\ UNCHANGED <<grave, att, loading, freq, goneSince, sIn, cState, s2c, srv, loop, nScraps, nQMoves, nAsks, nDisc, nLoads, nLoadings,
                      nSettle>>

\* Our own scrap of a piece (OnDestroyed WorkshopSync.cpp:828-857 -> ReportRef; OursNewer for a piece of the world).
OwnScrap(g, p) ==
    LET it == Item(g, p, "scrap", pos[g][p], FALSE)
    IN /\ pos' = [pos EXCEPT ![g][p] = "gone"]
       /\ SendOwn(g, it)
       /\ IF p = "P" THEN OursNewer(g, it) ELSE UNCHANGED <<queue, waiting>>
       /\ goneSince' = [goneSince EXCEPT ![g] = @ \/ p = "P"]
       \* the watch's next look finds it gone (TransformOf none: WorkshopSettle.h:66-69)
       /\ watch' = [watch EXCEPT ![g] = IF p = "P" THEN "off" ELSE @]

\* Our player scraps (or stores) P. Under the rule, a friend's in the session is asked of the host (WorldAccept 5990,
\* SharedWorkshop::OnWorldAccept, AskWorld 5962-5988): nothing is scrapped here. Otherwise the engine's own.
PlayerScrap(g) ==
    LET cur == pos[g]["P"]
    IN /\ g \in Scrappers /\ nScraps < MaxScraps /\ CanPlay(g)
       /\ cur # "gone" /\ CellOf(cur) \in att[g]
       /\ nScraps' = nScraps + 1
       /\ IF Shared /\ g # H /\ cState[g] = "in"
             THEN /\ c2s' = [c2s EXCEPT ![g] = IF sIn[g] THEN Append(@, SReq("P")) ELSE @]
                  /\ UNCHANGED <<pos, queue, waiting, watch, lostRep, goneSince>>
             ELSE OwnScrap(g, "P")
       /\ UNCHANGED <<grave, att, loading, cause, freq, sIn, cState, s2c, srv, loop, nMoves, nQMoves, nAsks, nDisc, nLoads, nLoadings, nSettle>>

\* The host's player scraps Q; a friend's player asks it under the rule (OnScrapKey, kAsk: SharedWorkshop.h:673-685).
PlayerScrapQ(g) ==
    LET cur == pos[g]["Q"]
    IN /\ WithQ /\ g \in Scrappers /\ nScraps < MaxScraps /\ CanPlay(g)
       /\ cur # "gone" /\ CellOf(cur) \in att[g]
       /\ g = H \/ (Shared /\ cState[g] = "in")
       /\ nScraps' = nScraps + 1
       /\ IF g = H
             THEN OwnScrap(H, "Q")
             ELSE /\ c2s' = [c2s EXCEPT ![g] = IF sIn[g] THEN Append(@, SReq("Q")) ELSE @]
                  /\ UNCHANGED <<pos, queue, waiting, watch, lostRep, goneSince>>
       /\ UNCHANGED <<grave, att, loading, cause, freq, sIn, cState, s2c, srv, loop, nMoves, nQMoves, nAsks, nDisc, nLoads, nLoadings, nSettle>>

\* The host's player moves Q (OnMoved -> ReportRef): across a cell's edge too.
HostMoveQ(s) ==
    LET cur == pos[H]["Q"]
    IN /\ WithQ /\ HostMovesQ /\ nQMoves < MaxQMoves /\ CanPlay(H)
       /\ cur # "gone" /\ s # cur /\ CellOf(cur) \in att[H] /\ CellOf(s) \in att[H]
       /\ nQMoves' = nQMoves + 1
       /\ pos' = [pos EXCEPT ![H]["Q"] = s]
       /\ SendOwn(H, Item(H, "Q", "move", s, FALSE))
       /\ UNCHANGED <<grave, att, loading, queue, waiting, watch, cause, freq, goneSince, sIn, cState, s2c, srv, loop,
                      nMoves, nScraps, nAsks, nDisc, nLoads, nLoadings, nSettle>>

\* A friend's player picks up their copy of Q and puts it down elsewhere in its cell (GrabKeyOnCopy 4936-4990, GrabLetGo
\* 6163-6215, SharedMove::OnDrop: a drop in another cell is put back without asking): the copy stands there, and the move
\* is asked of the host (AskMove 6101-6122). One at a time (kRefusePending). The grab and the drop are one step here.
FriendAsk(g, s) ==
    LET cur == pos[g]["Q"]
    IN /\ WithQ /\ Shared /\ g \in FriendMovers /\ nAsks < MaxAsks /\ CanPlay(g) /\ cState[g] = "in"
       /\ ~freq[g].on /\ cur # "gone" /\ s # cur /\ CellOf(s) = CellOf(cur) /\ CellOf(cur) \in att[g]
       /\ nAsks' = nAsks + 1
       /\ pos' = [pos EXCEPT ![g]["Q"] = s]
       /\ freq' = [freq EXCEPT ![g] = [on |-> TRUE, from |-> cur, to |-> s, moved |-> FALSE, mine |-> FALSE]]
       /\ c2s' = [c2s EXCEPT ![g] = IF sIn[g] THEN Append(@, MReq(s)) ELSE @]
       /\ UNCHANGED <<grave, att, loading, queue, waiting, watch, cause, lostRep, goneSince, sIn, cState, s2c, srv, loop,
                      nMoves, nScraps, nQMoves, nDisc, nLoads, nLoadings, nSettle>>

\* No answer in ANSWER_WAIT (Slow): taken as refused (AnsweredMove 5625-5652): the copy goes back while it still stands
\* where it was put down (StillWhereDropped: the same transform). A late answer finds nothing waiting and is dropped. The
\* host's report of the move it made for us puts the copy just there too. Fix "seen": not put back once that report came.
PutBack(g) == IF pos[g]["Q"] = "gone" \/ freq[g].moved \/ ("seen" \in Fixes /\ freq[g].mine) THEN pos[g]["Q"]
              ELSE freq[g].from
FriendExpire(g) ==
    /\ Slow /\ freq[g].on /\ cState[g] = "in" /\ ~loading[g]
    /\ pos' = [pos EXCEPT ![g]["Q"] = PutBack(g)]
    /\ freq' = [freq EXCEPT ![g] = NoReq]
    /\ UNCHANGED <<grave, att, loading, queue, waiting, watch, cause, lostRep, goneSince, net, srv, bounds>>

-----------------------------------------------------------------------------
(* ---- a game's frame ---- *)

Hears(g) == cState[g] # "out" /\ ~loading[g] /\ s2c[g] # << >>
Pop(g) == s2c' = [s2c EXCEPT ![g] = Tail(@)]

\* kWorkshopItem (Session.cpp:990-994 -> WorkshopSync::Apply 10655-10659 -> Inbox::Arrive).
RecvItem(g) ==
    /\ Hears(g) /\ Head(s2c[g]).t = "item"
    /\ Pop(g)
    /\ LET it == Head(s2c[g]).it IN
         /\ waiting' = [waiting EXCEPT ![g] = Arrived(g, <<it>>)]
         /\ queue' = [queue EXCEPT ![g] = Append(@, it)]
    /\ UNCHANGED <<pos, grave, att, loading, watch, cause, freq, lostRep, goneSince, sIn, cState, c2s, srv, bounds>>

\* kWelcome and the session's building (sendWorkshop, Server.cpp:1453-1468, at 2241), each item in line. Fix "resend":
\* our report of P that never reached the server is sent now, and is newer than what came with the welcome (OursNewer).
RecvWelcome(g) ==
    /\ Hears(g) /\ Head(s2c[g]).t = "welcome"
    /\ Pop(g)
    /\ cState' = [cState EXCEPT ![g] = "in"]
    /\ LET its    == Head(s2c[g]).items
           lost   == lostRep[g]
           resend == "resend" \in Fixes /\ lost.op # "none"
           q1     == queue[g] \o its
           w1     == Arrived(g, its)
       IN /\ queue' = [queue EXCEPT ![g] = IF resend THEN SelectSeq(q1, LAMBDA m : ~DropsOlder(m, lost)) ELSE q1]
          /\ waiting' = [waiting EXCEPT ![g] = IF resend THEN {w \in w1 : ~DropsOlder(w, lost)} ELSE w1]
          \* (into a link the server has dropped meanwhile: kept for the next welcome)
          /\ c2s' = [c2s EXCEPT ![g] = IF resend /\ sIn[g] THEN Append(@, Rep(lost)) ELSE @]
          /\ lostRep' = [lostRep EXCEPT ![g] = IF sIn[g] THEN NoItem ELSE @]
    /\ UNCHANGED <<pos, grave, att, loading, watch, cause, freq, goneSince, sIn, srv, bounds>>

\* The session's building again after a load (handleWorldRequest, Server.cpp:5225-5290, sendWorkshop).
RecvBatch(g) ==
    /\ Hears(g) /\ Head(s2c[g]).t = "batch"
    /\ Pop(g)
    /\ LET its == Head(s2c[g]).items IN
         /\ waiting' = [waiting EXCEPT ![g] = Arrived(g, its)]
         /\ queue' = [queue EXCEPT ![g] = @ \o its]
    /\ UNCHANGED <<pos, grave, att, loading, watch, cause, freq, lostRep, goneSince, sIn, cState, c2s, srv, bounds>>

\* The host's game: a friend's scrap (or store) of P or Q (OnRequest -> ServeScrap 6888-6906: SharedWorkshop::Refusal,
\* the target loaded, the engine's own scrap, whose destroyed event reports it: OnDestroyed). Refused: nothing changes
\* (the friend is told; nothing of the piece moved anywhere).
HostRecvSReq ==
    /\ Hears(H) /\ Head(s2c[H]).t = "sreq"
    /\ Pop(H)
    /\ LET p   == Head(s2c[H]).it.p
           cur == pos[H][p]
       IN IF cur # "gone" /\ CellOf(cur) \in att[H]
             THEN OwnScrap(H, p)
             ELSE UNCHANGED <<pos, c2s, lostRep, queue, waiting, goneSince, watch>>
    /\ UNCHANGED <<grave, att, loading, cause, freq, sIn, cState, srv, bounds>>

\* The host's game: a friend's move of Q (ServeMove 7234-7260, SharedMove::Refusal: the piece standing and loaded, the
\* spot in its cell): moved with the engine's steps, whose moved event reports it (MOVE_STEPS kMovedEvent), and answered.
HostRecvMReq ==
    /\ Hears(H) /\ Head(s2c[H]).t = "mreq"
    /\ Pop(H)
    /\ LET m   == Head(s2c[H])
           cur == pos[H]["Q"]
           ok  == cur # "gone" /\ CellOf(cur) \in att[H] /\ CellOf(m.it.s) = CellOf(cur)
       IN /\ pos' = [pos EXCEPT ![H]["Q"] = IF ok THEN m.it.s ELSE cur]
          /\ c2s' = [c2s EXCEPT ![H] = IF ok THEN @ \o <<Rep(Item(H, "Q", "move", m.it.s, TRUE)), Ans(m.f, TRUE)>>
                                             ELSE Append(@, Ans(m.f, FALSE))]
    /\ UNCHANGED <<grave, att, loading, queue, waiting, watch, cause, freq, lostRep, goneSince, sIn, cState, srv, bounds>>

\* The host's answer to our move (OnAnswer -> AnsweredMove 5625-5652): applied, nothing (the host's report moves the copy);
\* refused, the copy goes back while it stands where it was put down. One to nothing waiting is dropped.
RecvAns(g) ==
    /\ Hears(g) /\ Head(s2c[g]).t = "ans"
    /\ Pop(g)
    /\ pos' = [pos EXCEPT ![g]["Q"] = IF freq[g].on /\ ~Head(s2c[g]).ok THEN PutBack(g) ELSE @]
    /\ freq' = [freq EXCEPT ![g] = NoReq]
    /\ UNCHANGED <<grave, att, loading, queue, waiting, watch, cause, lostRep, goneSince, sIn, cState, c2s, srv, bounds>>

\* A report's turn in line (Frame: inbox.Drain 10566 -> ApplyNow 3598-3611), while in the session and not loading.
ApplyHead(g) ==
    /\ cState[g] = "in" /\ ~loading[g] /\ queue[g] # << >>
    /\ ApplyEffects(g, Head(queue[g]))
    /\ queue' = [queue EXCEPT ![g] = Tail(@)]
    /\ UNCHANGED <<att, loading, lostRep, net, srv, bounds>>

\* A cell attaches (Frame's look at the attached cells, once a second, 10530-10562): what waits in it or next to it goes in
\* line again (TryPendingNear 2157-2160), then what waits for a reference the cell holds (TryPendingScrapsIn 2166-2186);
\* old copies in it are deleted (the graveyard, 1494-1510).
Attach(g, c) ==
    LET pc   == pos[g]["P"]
        near == {w \in waiting[g] : w.w \in Near(c)}
        refd == {w \in waiting[g] \ near : w.r /\ pc # "gone" /\ CellOf(pc) = c}
    IN /\ ~loading[g] /\ c \in Cells \ att[g]
       /\ att' = [att EXCEPT ![g] = @ \cup {c}]
       /\ grave' = [grave EXCEPT ![g] = {s \in @ : CellOf(s) # c}]
       /\ queue' = [queue EXCEPT ![g] = @ \o SetToSeq({ToItem(w) : w \in near}) \o SetToSeq({ToItem(w) : w \in refd})]
       /\ waiting' = [waiting EXCEPT ![g] = @ \ (near \cup refd)]
       /\ UNCHANGED <<pos, loading, watch, cause, freq, lostRep, goneSince, net, srv, bounds>>

\* The settle watch's look (CheckSettled 661-666, SettleEngine 625-659, WorkshopSettle::Watch::Check, WorkshopSettle.h:59-80):
\* P not in memory or gone, the watch ends; standing elsewhere than last reported, reported again as our move (ReportRef
\* only: no OursNewer), and watched as long again. A friend's move applied here is "elsewhere" too.
WatchLook(g) ==
    LET cur == pos[g]["P"]
    IN /\ watch[g] # "off" /\ cState[g] = "in" /\ ~loading[g]
       /\ IF cur = "gone" \/ CellOf(cur) \notin att[g]
             THEN /\ watch' = [watch EXCEPT ![g] = "off"]
                  /\ UNCHANGED <<c2s, lostRep, loop, nSettle>>
             ELSE /\ cur # watch[g] /\ nSettle < MaxSettles
                  /\ nSettle' = nSettle + 1
                  /\ loop' = (loop \/ cause[g])
                  /\ SendOwn(g, Item(g, "P", "move", cur, TRUE))
                  /\ watch' = [watch EXCEPT ![g] = cur]
       /\ UNCHANGED <<pos, grave, att, loading, queue, waiting, cause, freq, goneSince, sIn, cState, s2c, srv,
                      nMoves, nScraps, nQMoves, nAsks, nDisc, nLoads, nLoadings>>

\* 15 s with no change: the watch's last look (AFTER's last step). With a quick link everything sent by then has been read
\* (and applied); with Slow, at any moment.
Delivered == \A x \in Games : (sIn[x] => c2s[x] = << >>) /\ (~loading[x] => s2c[x] = << >> /\ queue[x] = << >>)
WatchEnd(g) ==
    /\ watch[g] # "off" /\ pos[g]["P"] = watch[g]
    /\ Slow \/ Delivered
    /\ watch' = [watch EXCEPT ![g] = "off"]
    /\ UNCHANGED <<pos, grave, att, loading, queue, waiting, cause, freq, lostRep, goneSince, net, srv, bounds>>

\* A door: a loading screen, every cell of the settlement detached (an interior), nothing read, no frame.
LoadingStart(g) ==
    /\ nLoadings < MaxLoadings /\ ~loading[g]
    /\ nLoadings' = nLoadings + 1
    /\ loading' = [loading EXCEPT ![g] = TRUE]
    /\ att' = [att EXCEPT ![g] = {}]
    /\ UNCHANGED <<pos, grave, queue, waiting, watch, cause, freq, lostRep, goneSince, net, srv,
                   loop, nMoves, nScraps, nQMoves, nAsks, nDisc, nLoads, nSettle>>

LoadingEnd(g) ==
    /\ loading[g]
    /\ loading' = [loading EXCEPT ![g] = FALSE]
    /\ UNCHANGED <<pos, grave, att, queue, waiting, watch, cause, freq, lostRep, goneSince, net, srv, bounds>>

\* A load of a save made before the session (a death's reload): P at o; a friend's game has no copy of Q, the host's has
\* Q where it built it, and its walk reports it again (OnGameLoaded 10831-10897: ClearWalk; BuiltWalk). The copies and
\* the graveyard are forgotten; what waits in line or for its cell stays; the settle watch stays (Reset clears it, 10752;
\* OnGameLoaded doesn't), and finds P where the save has it: "elsewhere". Fix "settle": the watch is cleared at a load too.
\* The game asks the server for the session's changes (kRequestWorldState). A loading screen.
Load(g) ==
    /\ g \in Loaders /\ nLoads < MaxLoads /\ ~loading[g] /\ cState[g] = "in"
    /\ nLoads' = nLoads + 1
    /\ pos' = [pos EXCEPT ![g] = [p \in Pieces |-> IF p = "P" THEN Home ELSE IF g = H THEN QHome ELSE "gone"]]
    /\ grave' = [grave EXCEPT ![g] = {}]
    /\ goneSince' = [goneSince EXCEPT ![g] = FALSE]
    /\ freq' = [freq EXCEPT ![g] = NoReq]
    /\ loading' = [loading EXCEPT ![g] = TRUE]
    /\ att' = [att EXCEPT ![g] = {}]
    /\ c2s' = [c2s EXCEPT ![g] = IF ~sIn[g] THEN @
                                  ELSE IF g = H /\ WithQ THEN @ \o <<MWorld, Rep(Item(H, "Q", "move", QHome, FALSE))>>
                                  ELSE Append(@, MWorld)]
    /\ watch' = [watch EXCEPT ![g] = IF "settle" \in Fixes THEN "off" ELSE @]
    /\ UNCHANGED <<queue, waiting, cause, lostRep, sIn, cState, s2c, srv,
                   loop, nMoves, nScraps, nQMoves, nAsks, nDisc, nLoadings, nSettle>>

-----------------------------------------------------------------------------
(* ---- the server ---- *)

\* handleWorkshopItem (Server.cpp:3561-3640) -> WorkshopStore::Report (WorkshopStore.h:81-133): a move kept under its key,
\* and (a piece of the world) every other key's move of it forgotten (ForgetOthers); a scrap of P kept, its moves
\* forgotten, unless that key's scrap is kept already (then nothing is relayed); a scrap of Q erases its move. Relayed to
\* everyone else (broadcast but the sender). Fix "echo": a report of P goes back to its sender too.
SrvReport(g, it) ==
    LET mv        == it.op = "move"
        had       == \E m \in bMoves : m.k = g /\ m.p = it.p
        scrapKept == \E x \in bScraps : x.k = g /\ x.p = it.p
        relay     == IF mv THEN TRUE ELSE IF it.p = "Q" THEN had ELSE ~scrapKept
        out       == [it EXCEPT !.k = g]
        to(x)     == relay /\ Reaches(x) /\ (x # g \/ ("echo" \in Fixes /\ it.p = "P"))
    IN /\ bMoves' = IF mv THEN {m \in bMoves : m.p # it.p \/ (it.p = "Q" /\ m.k # g)} \cup {[k |-> g, p |-> it.p, s |-> it.s]}
                    ELSE IF it.p = "Q" \/ ~scrapKept THEN {m \in bMoves : ~(m.p = it.p /\ (it.p = "P" \/ m.k = g))}
                    ELSE bMoves
       /\ bScraps' = IF ~mv /\ it.p = "P" /\ ~scrapKept THEN bScraps \cup {[k |-> g, p |-> "P", s |-> it.s]} ELSE bScraps
       /\ srvWord' = [srvWord EXCEPT ![it.p] = IF ~relay THEN @ ELSE IF mv /\ @ # "gone" THEN it.s ELSE "gone"]
       /\ s2c' = [x \in Games |-> IF to(x) THEN Append(s2c[x], Relay(out)) ELSE s2c[x]]

\* What a joiner, or a game after its load, is sent (sendWorkshop, Server.cpp:1453-1468): everything kept but under the
\* player's own id, the moves then the scraps (WorkshopStore::ForEach). Fix "ownworld": its own of a piece of the world too.
BatchFor(g) ==
    LET mine(k, p) == k = g /\ ~("ownworld" \in Fixes /\ p = "P")
        mv == {Item(m.k, m.p, "move", m.s, FALSE) : m \in {m2 \in bMoves : ~mine(m2.k, m2.p)}}
        sc == {Item(x.k, x.p, "scrap", x.s, FALSE) : x \in {x2 \in bScraps : ~mine(x2.k, x2.p)}}
    IN SetToSeq(mv) \o SetToSeq(sc)

\* A word from g: a report; a request passed to the host's game alone (handleWorkshopRequest 3960-3989); the host's answer
\* to whoever asked, if they are still there (handleWorkshopAnswer 3991-4006); a request for the world after a load.
SrvFrom(g) ==
    /\ c2s[g] # << >> /\ sIn[g] /\ Head(c2s[g]).t # "hello"
    /\ c2s' = [c2s EXCEPT ![g] = Tail(@)]
    /\ LET m == Head(c2s[g]) IN
         CASE m.t = "rep" -> SrvReport(g, m.it)
           [] m.t \in {"sreq", "mreq"} ->
                /\ s2c' = [s2c EXCEPT ![H] = Append(@, [m EXCEPT !.f = g])]
                /\ UNCHANGED srv
           [] m.t = "ans" ->
                /\ s2c' = [s2c EXCEPT ![m.f] = IF Reaches(m.f) THEN Append(@, m) ELSE @]
                /\ UNCHANGED srv
           [] m.t = "world" ->
                /\ s2c' = [s2c EXCEPT ![g] = IF Reaches(g) THEN Append(@, Batch(BatchFor(g))) ELSE @]
                /\ UNCHANGED srv
    /\ UNCHANGED <<gvars, sIn, cState, bounds>>

SrvIgnore(g) ==
    /\ c2s[g] # << >> /\ ~sIn[g] /\ Head(c2s[g]).t # "hello"
    /\ c2s' = [c2s EXCEPT ![g] = Tail(@)]
    /\ UNCHANGED <<gvars, sIn, cState, s2c, srv, bounds>>

\* kHello: the welcome with the session's building (welcome, Server.cpp:5292-, sendWorkshop at 2241).
SrvHello(g) ==
    /\ c2s[g] # << >> /\ Head(c2s[g]).t = "hello"
    /\ c2s' = [c2s EXCEPT ![g] = Tail(@)]
    /\ sIn' = [sIn EXCEPT ![g] = TRUE]
    /\ s2c' = [s2c EXCEPT ![g] = IF cState[g] # "out" THEN Append(@, Welcome(BatchFor(g))) ELSE @]
    /\ UNCHANGED <<gvars, cState, srv, bounds>>

-----------------------------------------------------------------------------
(* ---- links ---- *)

\* The game notices the link gone (Session.cpp:1255-1290 -> WorkshopSync::Reset 10730-10790): every copy removed
\* (RemoveAll: the graveyard for one whose cell is not attached), the line and what waits for cells cleared, the settle
\* watch cleared; requests forgotten. The settlement's own pieces stay where they stand in its world.
ClientDrop(g) ==
    /\ g \in Droppers /\ cState[g] \in {"in", "joining"}
    /\ LET another == sIn[g] \/ cState[g] = "joining"
       IN /\ another => nDisc < MaxDisconnects
          /\ nDisc' = IF another THEN nDisc + 1 ELSE nDisc
    /\ cState' = [cState EXCEPT ![g] = "out"]
    /\ pos' = IF WithQ THEN [pos EXCEPT ![g]["Q"] = "gone"] ELSE pos
    /\ grave' = [grave EXCEPT ![g] = IF WithQ /\ pos[g]["Q"] # "gone" /\ CellOf(pos[g]["Q"]) \notin att[g]
                                         THEN @ \cup {pos[g]["Q"]} ELSE @]
    /\ queue' = [queue EXCEPT ![g] = << >>]
    /\ waiting' = [waiting EXCEPT ![g] = {}]
    /\ watch' = [watch EXCEPT ![g] = "off"]
    /\ freq' = [freq EXCEPT ![g] = NoReq]
    /\ s2c' = [s2c EXCEPT ![g] = << >>]
    /\ c2s' = [c2s EXCEPT ![g] = SelectSeq(@, LAMBDA m : m.t # "hello")]
    /\ UNCHANGED <<att, loading, cause, lostRep, goneSince, sIn, srv, loop, nMoves, nScraps, nQMoves, nAsks, nLoads, nLoadings, nSettle>>

\* The server stops hearing g (leave, Server.cpp:1761-): the book is kept; what g sent and the server hasn't read is lost.
\* Fix "resend": the last report of P among it is kept to be sent again (unless one made since is kept: it is newer).
ServerDrop(g) ==
    /\ g \in Droppers /\ sIn[g]
    /\ cState[g] # "out" => nDisc < MaxDisconnects
    /\ nDisc' = IF cState[g] # "out" THEN nDisc + 1 ELSE nDisc
    /\ sIn' = [sIn EXCEPT ![g] = FALSE]
    /\ c2s' = [c2s EXCEPT ![g] = << >>]
    /\ LET reps == SelectSeq(c2s[g], LAMBDA m : m.t = "rep" /\ m.it.p = "P")
       IN lostRep' = [lostRep EXCEPT ![g] = IF "resend" \in Fixes /\ reps # << >> /\ @.op = "none" THEN reps[Len(reps)].it ELSE @]
    /\ UNCHANGED <<pos, grave, att, loading, queue, waiting, watch, cause, freq, goneSince, cState, s2c, srv,
                   loop, nMoves, nScraps, nQMoves, nAsks, nLoads, nLoadings, nSettle>>

Rejoin(g) ==
    /\ cState[g] = "out"
    /\ cState' = [cState EXCEPT ![g] = "joining"]
    /\ c2s' = [c2s EXCEPT ![g] = Append(@, MHello)]
    /\ UNCHANGED <<gvars, sIn, s2c, srv, bounds>>

-----------------------------------------------------------------------------
Next ==
    \/ \E g \in Games, s \in Spots : PlayerMove(g, s)
    \/ \E g \in Games : PlayerScrap(g) \/ PlayerScrapQ(g)
    \/ \E s \in Spots : HostMoveQ(s)
    \/ \E g \in Friends, s \in Spots : FriendAsk(g, s)
    \/ \E g \in Friends : FriendExpire(g) \/ RecvAns(g)
    \/ HostRecvSReq \/ HostRecvMReq
    \/ \E g \in Games : RecvItem(g) \/ RecvWelcome(g) \/ RecvBatch(g) \/ ApplyHead(g)
    \/ \E g \in Games, c \in Cells : Attach(g, c)
    \/ \E g \in Games : WatchLook(g) \/ WatchEnd(g) \/ LoadingStart(g) \/ LoadingEnd(g) \/ Load(g)
    \/ \E g \in Games : SrvFrom(g) \/ SrvIgnore(g) \/ SrvHello(g)
    \/ \E g \in Games : ClientDrop(g) \/ ServerDrop(g) \/ Rejoin(g)

Spec == Init /\ [][Next]_vars

-----------------------------------------------------------------------------
(* ---- properties ---- *)

Place == Spots \cup {"gone"}
TypeOK ==
    /\ \A g \in Games : \A p \in Pieces : pos[g][p] \in Place
    /\ \A g \in Games : watch[g] \in Spots \cup {"off"} /\ att[g] \subseteq Cells /\ grave[g] \subseteq Spots
    /\ \A g \in Games : cState[g] \in {"in", "joining", "out"}
    /\ \A g \in Games : \A w \in waiting[g] : w.w \in Cells

\* At rest: every game in the session with its link quiet, nothing in line, no loading screen, every cell of the
\* settlement attached (everyone is there), no settle watch running, no move of Q waiting for its answer. Reports filed for
\* a cell may still wait: with every cell attached, nothing brings them up again.
Quiescent ==
    \A g \in Games :
        /\ cState[g] = "in" /\ sIn[g] /\ ~loading[g] /\ att[g] = Cells
        /\ c2s[g] = << >> /\ s2c[g] = << >> /\ queue[g] = << >>
        /\ watch[g] = "off" /\ ~freq[g].on /\ grave[g] = {}

\* What the server would send a newcomer of each piece (its book, all of it): the kept scrap, the kept move, or the save's.
BookView(p) ==
    IF \E x \in bScraps : x.p = p THEN "gone"
    ELSE IF \E m \in bMoves : m.p = p THEN (CHOOSE m \in bMoves : m.p = p).s
    ELSE IF p = "P" THEN Home ELSE "gone"

\* Every game shows each piece at the same place, or scrapped in all.
SameAtRest == Quiescent => \A g1, g2 \in Games : pos[g1] = pos[g2]
\* ... and that is the server's last word on it (the last move it took, or its scrap).
LatestAtRest == Quiescent => \A g \in Games : \A p \in Pieces : pos[g][p] = srvWord[p]
\* A joiner gets the latest move: what the server keeps says the same as its last word.
JoinerGetsLatestAtRest == Quiescent => \A p \in Pieces : BookView(p) = srvWord[p]
\* No piece stands twice: no old copy of Q is left once its cell is attached (one place per piece and game otherwise, in
\* this abstraction).
NoTwiceAtRest == Quiescent => \A g \in Games : grave[g] = {}
\* WorkshopStore.h:92-106 (PR 790): a piece of the world is kept moved once, where its last mover put it.
OneMoveKept == Cardinality({m \in bMoves : m.p = "P"}) <= 1
\* WorkshopApply.h:407-415: a scrapped piece is gone for everyone; a move that crossed it doesn't bring it back.
ScrapStays == \A g \in Games : goneSince[g] => pos[g]["P"] = "gone"
\* WorkshopSettle.h:12-16: the watch reports again where the game itself ends up putting our piece. Never a report again
\* answering a friend's report again (two games' watches feeding each other).
NoSettleLoop == ~loop
=============================================================================
