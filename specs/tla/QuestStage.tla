----------------------------- MODULE QuestStage -----------------------------
(***************************************************************************)
(* Sharing a quest's stages between the games (QuestSync).                  *)
(*                                                                          *)
(* Each game polls its quests and reports every stage done there by its own *)
(* play (src/game/QuestSync.cpp Frame, StageLog::NewlyDone); the reports    *)
(* wait in an outbox while the link is being remade (StageLog::Outbox). The *)
(* server keeps the first report of each stage, relays it to the others    *)
(* and gives the whole list to whoever joins (common/Server.cpp             *)
(* handleQuestStage, sendWorldState). A game sets a friend's stage in order *)
(* unless the quest is already at or past it here (StageLog::Queue,         *)
(* QuestSync IsSettled), and a stage set that way is never reported back.   *)
(* The host's game reports its progress so far once its server welcomes it  *)
(* (QueueBaseline): the session starts from the host's story.               *)
(*                                                                          *)
(* One quest whose stages are done in order (1, 2, 3, ...). A stage's       *)
(* script (its items, XP, doors) runs where the stage is set: runs[g][s].   *)
(* README.md maps every variable and action to the code (file:line).        *)
(***************************************************************************)
EXTENDS Naturals, Sequences, FiniteSets, TLC

CONSTANTS
    Players,         \* the games of the session (model values)
    Host,            \* the game that runs the server (loopback link, never fails; its baseline starts the session)
    Joiner,          \* the game that arrives: out of the session at the start, joins with its own save's progress
    MaxStage,        \* the quest's stages are 1..MaxStage; stage 1 is done in every game at the start
    MaxDisconnects,  \* link failures in a run (one per episode, whichever side notices first)
    Fragile,         \* players whose link can fail
    Quick,           \* TRUE: a player can do the next stage within SCRIPT_REACTION_WINDOW (3 s) of a friend's stage set here
    JoinerAhead,     \* TRUE: the joiner's save is a stage ahead of the host's (it played on alone)
    Fixes            \* suggested fixes to model (README): a subset of {"resend", "reaction", "carry"}; {} is the code

Stages == 1..MaxStage

VARIABLES
    \* ---- each game's world
    done,     \* done[g]: the stages done in g's world
    runs,     \* runs[g][s]: how many times stage s's script ran in g's world
    \* ---- each game's QuestSync
    known,    \* known[g]: the stages the last poll saw done (doneStages; NoteSetHere adds a friend's at once)
    recent,   \* recent[g]: a friend's stage was set here less than SCRIPT_REACTION_WINDOW ago (remoteStageAt)
    outbox,   \* outbox[g]: stages to report (StageLog::Outbox)
    waiting,  \* waiting[g]: friends' stages queued to set here (StageLog::Queue)
    mine,     \* mine[g]: stages g's own play did since the session began (only for the fix "resend")
    cState,   \* "in" (welcomed), "joining" (hello sent) or "out" (no link; still in the session: rejoining)
    \* ---- the server
    sIn,      \* sIn[g]: the server has g welcomed
    sList,    \* the session's stages (Server.cpp questStages / questStageKeys)
    \* ---- reliable, ordered links
    c2s, s2c,
    nDisc

world  == <<done, runs>>
client == <<known, recent, outbox, waiting, mine, cState>>
server == <<sIn, sList>>
net    == <<c2s, s2c>>
vars   == <<world, client, server, net, nDisc>>

-----------------------------------------------------------------------------
Msg(t, s, a) == [t |-> t, s |-> s, a |-> a]
MReport(s, a) == Msg("report", s, a)   \* kReportQuestStage (a: the stages it carries, fix "carry")
MHello        == Msg("hello", 0, {})   \* kHello
MWelcome      == Msg("welcome", 0, {}) \* kWelcome
MWorld(l)     == Msg("world", 0, l)    \* kWorldState's questStages
MStage(s, a)  == Msg("stage", s, a)    \* kQuestStage

RECURSIVE SeqOf(_)
SeqOf(S) == IF S = {} THEN << >>
            ELSE LET x == CHOOSE x \in S : \A y \in S : x <= y
                 IN <<x>> \o SeqOf(S \ {x})
MapSeq(s, F(_)) == [j \in 1..Len(s) |-> F(s[j])]
Max(S) == CHOOSE x \in S : \A y \in S : y <= x

\* The quest's current stage here (an ordered quest: its highest stage done).
Cur(g) == IF done[g] = {} THEN 0 ELSE Max(done[g])
\* QuestSync IsSettled (QuestSync.cpp:1070-1080): an ordered quest's stage at or below the current one needs nothing.
Settled(g, s) == s <= Cur(g) \/ s \in done[g]

\* The save's progress at the start: stage 1, and stage 2 too for a joiner ahead.
Pre(g) == IF g = Joiner /\ JoinerAhead THEN {1, 2} ELSE {1}

SendC(g, ms) == IF sIn[g] THEN [c2s EXCEPT ![g] = @ \o ms] ELSE c2s
\* The server reaches q while it has q welcomed and q's game still has that connection: after q's game dropped it and
\* until the server reads q's new hello, what the server sends goes down the closed one and is lost.
HelloPending(q) == \E j \in 1..Len(c2s[q]) : c2s[q][j].t = "hello"
Reaches(q) == sIn[q] /\ cState[q] # "out" /\ ~HelloPending(q)

-----------------------------------------------------------------------------
Init ==
    /\ done = [g \in Players |-> Pre(g)]
    /\ runs = [g \in Players |-> [s \in Stages |-> IF s \in Pre(g) THEN 1 ELSE 0]]
    /\ known = [g \in Players |-> Pre(g)]   \* the first look is a baseline: nothing in it is reported (QuestSync.cpp:3809-3813)
    /\ recent = [g \in Players |-> FALSE]
    \* The host's game reports its progress so far once its own server has welcomed it (QueueBaseline, QuestSync.cpp:3726-3737).
    /\ outbox = [g \in Players |-> IF g = Host THEN Pre(g) ELSE {}]
    /\ waiting = [g \in Players |-> {}]
    /\ mine = [g \in Players |-> {}]
    /\ cState = [g \in Players |-> IF g = Joiner THEN "out" ELSE "in"]
    /\ sIn = [g \in Players |-> g # Joiner]
    /\ sList = {}
    /\ c2s = [g \in Players |-> << >>]
    /\ s2c = [g \in Players |-> << >>]
    /\ nDisc = 0

-----------------------------------------------------------------------------
(* ---- the player, in their own world ---- *)

\* Our player does the quest's next stage: its script runs here. In or out of the session (out, the game is rejoining:
\* its reports wait, Session.cpp:1907-1912). Without Quick, not within 3 s of a friend's stage set here.
Play(g) ==
    /\ Cur(g) + 1 \in Stages
    /\ Quick \/ ~recent[g]
    /\ LET s == Cur(g) + 1 IN
          /\ done' = [done EXCEPT ![g] = @ \cup {s}]
          /\ runs' = [runs EXCEPT ![g][s] = @ + 1]
          /\ mine' = [mine EXCEPT ![g] = @ \cup {s}]
    /\ UNCHANGED <<known, recent, outbox, waiting, cState, server, net, nDisc>>

\* The poll (every 500 ms, QuestSync.cpp:3773-3925): the stages done since the last look are fresh (StageLog::NewlyDone,
\* 3816) and reported (outgoing.Add, 3915) unless a friend's stage of the quest was set here within
\* SCRIPT_REACTION_WINDOW: then they are taken for its script's reaction (`reaction`, 3851, 3865). Fix "reaction": own
\* play is always reported.
Poll(g) ==
    /\ done[g] # known[g]
    /\ LET fresh == done[g] \ known[g]
       IN /\ known' = [known EXCEPT ![g] = done[g]]
          /\ outbox' = IF recent[g] /\ "reaction" \notin Fixes THEN outbox
                       ELSE [outbox EXCEPT ![g] = @ \cup fresh]
    /\ UNCHANGED <<world, recent, waiting, mine, cState, server, net, nDisc>>

\* SCRIPT_REACTION_WINDOW (3 s) passes.
Tick(g) ==
    /\ recent[g]
    /\ recent' = [recent EXCEPT ![g] = FALSE]
    /\ UNCHANGED <<world, known, outbox, waiting, mine, cState, server, net, nDisc>>

\* The outbox goes out while welcomed (StageLog::Outbox::Take, StageLog.h:166-197; Session.cpp:1910-1912), oldest first.
\* Fix "carry": each report carries the stages done before it here.
Send(g) ==
    /\ cState[g] = "in"
    /\ outbox[g] # {}
    /\ c2s' = SendC(g, MapSeq(SeqOf(outbox[g]),
                  LAMBDA s : MReport(s, IF "carry" \in Fixes THEN {t \in done[g] : t < s} ELSE {})))
    /\ outbox' = [outbox EXCEPT ![g] = {}]
    /\ UNCHANGED <<world, known, recent, waiting, mine, cState, sIn, sList, s2c, nDisc>>

\* The queue's poll (StageLog::Queue::Poll, StageLog.h:458-607; QuestSync.cpp:3600-3620), only in a session: the
\* lowest waiting stage is dropped if the quest is at or past it here, else set with its script (SetStageHere,
\* QuestSync.cpp:1490-1515: `setstage`, known at once so never reported back, remoteStageAt starts the reaction window).
SetNext(g) ==
    /\ cState[g] = "in"
    /\ waiting[g] # {}
    /\ LET w == CHOOSE w \in waiting[g] : \A v \in waiting[g] : w <= v
       IN /\ waiting' = [waiting EXCEPT ![g] = @ \ {w}]
          /\ IF Settled(g, w)
                THEN UNCHANGED <<done, runs, known, recent>>
                ELSE /\ done' = [done EXCEPT ![g] = @ \cup {w}]
                     /\ runs' = [runs EXCEPT ![g][w] = @ + 1]
                     /\ known' = [known EXCEPT ![g] = @ \cup {w}]
                     /\ recent' = [recent EXCEPT ![g] = TRUE]
    /\ UNCHANGED <<outbox, mine, cState, server, net, nDisc>>

-----------------------------------------------------------------------------
(* ---- our game hears the server ---- *)

Hears(g) == cState[g] # "out" /\ s2c[g] # << >>
\* QuestSync::Queue (QuestSync.cpp:3447-3464): a stage settled here is not queued.
Queued(g, S) == waiting[g] \cup {t \in S : ~Settled(g, t)}

\* kWelcome (Session.cpp:518-541). Fix "resend": the game reports again every stage its own play did in the session.
RecvWelcome(g) ==
    /\ Hears(g)
    /\ Head(s2c[g]).t = "welcome"
    /\ s2c' = [s2c EXCEPT ![g] = Tail(@)]
    /\ cState' = [cState EXCEPT ![g] = "in"]
    /\ outbox' = IF "resend" \in Fixes THEN [outbox EXCEPT ![g] = @ \cup mine[g]] ELSE outbox
    /\ UNCHANGED <<world, known, recent, waiting, mine, server, c2s, nDisc>>

\* kWorldState: the session's stages, each Apply(stage, false) (WorldSync.cpp:3217-3221).
RecvWorld(g) ==
    /\ Hears(g)
    /\ Head(s2c[g]).t = "world"
    /\ s2c' = [s2c EXCEPT ![g] = Tail(@)]
    /\ waiting' = [waiting EXCEPT ![g] = Queued(g, Head(s2c[g]).a)]
    /\ UNCHANGED <<world, known, recent, outbox, mine, cState, server, c2s, nDisc>>

\* kQuestStage, live (Session.cpp:794-799, QuestSync::Apply 3407-3418). Fix "carry": the stages it carries are queued too.
RecvStage(g) ==
    /\ Hears(g)
    /\ Head(s2c[g]).t = "stage"
    /\ s2c' = [s2c EXCEPT ![g] = Tail(@)]
    /\ waiting' = [waiting EXCEPT ![g] = Queued(g, {Head(s2c[g]).s} \cup Head(s2c[g]).a)]
    /\ UNCHANGED <<world, known, recent, outbox, mine, cState, server, c2s, nDisc>>

-----------------------------------------------------------------------------
(* ---- the server ---- *)

SrvIgnore(g) ==
    /\ c2s[g] # << >>
    /\ ~sIn[g]
    /\ Head(c2s[g]).t # "hello"
    /\ c2s' = [c2s EXCEPT ![g] = Tail(@)]
    /\ UNCHANGED <<world, client, server, s2c, nDisc>>

\* kHello: welcome, then the session's state (Server.cpp welcome 5206-5225, giveWorldState 1409-1423, sendWorldState
\* 1279-1365: the stages at 1362).
SrvHello(g) ==
    /\ c2s[g] # << >>
    /\ Head(c2s[g]).t = "hello"
    /\ c2s' = [c2s EXCEPT ![g] = Tail(@)]
    /\ sIn' = [sIn EXCEPT ![g] = TRUE]
    /\ s2c' = IF cState[g] # "out" THEN [s2c EXCEPT ![g] = @ \o <<MWelcome, MWorld(sList)>>] ELSE s2c
    /\ UNCHANGED <<world, client, sList, nDisc>>

\* kReportQuestStage (handleQuestStage, Server.cpp:5041-5079): the first report of a stage is kept and relayed to the
\* others; a repeat is dropped (5050-5063).
SrvReport(g) ==
    /\ c2s[g] # << >>
    /\ sIn[g]
    /\ Head(c2s[g]).t = "report"
    /\ c2s' = [c2s EXCEPT ![g] = Tail(@)]
    /\ LET s == Head(c2s[g]).s
           a == Head(c2s[g]).a
       IN IF s \in sList
             THEN UNCHANGED <<sList, s2c>>
             ELSE /\ sList' = sList \cup {s}
                  /\ s2c' = [q \in Players |-> IF Reaches(q) /\ q # g THEN Append(s2c[q], MStage(s, a)) ELSE s2c[q]]
    /\ UNCHANGED <<world, client, sIn, nDisc>>

-----------------------------------------------------------------------------
(* ---- links ---- *)

\* Our game's link goes (its 20 s timeout or the host's goodbye): Session.cpp OnDisconnected 1223-1275 ->
\* QuestSync::OnSessionEnded (3951-...): the waiting stages are dropped. The outbox is kept while rejoining
\* (StageLog.h:168-176; RECONNECT_GRACE left out). What the server sent and we hadn't read is lost.
ClientDrop(g) ==
    /\ g \in Fragile
    /\ cState[g] \in {"in", "joining"}
    /\ LET another == sIn[g] \/ cState[g] = "joining"
       IN /\ another => nDisc < MaxDisconnects
          /\ nDisc' = IF another THEN nDisc + 1 ELSE nDisc
    /\ cState' = [cState EXCEPT ![g] = "out"]
    /\ waiting' = [waiting EXCEPT ![g] = {}]
    /\ recent' = [recent EXCEPT ![g] = FALSE]
    /\ s2c' = [s2c EXCEPT ![g] = << >>]
    /\ UNCHANGED <<world, known, outbox, mine, server, c2s>>

\* The server stops hearing a player (its 20 s timeout): what that player sent and the server hadn't read is lost.
ServerDrop(g) ==
    /\ g \in Fragile
    /\ sIn[g]
    \* A new episode unless our game noticed first (joining counts too: a joiner's or a rejoin's own failure).
    /\ cState[g] # "out" => nDisc < MaxDisconnects
    /\ nDisc' = IF cState[g] # "out" THEN nDisc + 1 ELSE nDisc
    /\ sIn' = [sIn EXCEPT ![g] = FALSE]
    /\ c2s' = [c2s EXCEPT ![g] = << >>]
    /\ UNCHANGED <<world, client, sList, s2c>>

\* A hello: the joiner's first, or a rejoin.
Rejoin(g) ==
    /\ cState[g] = "out"
    /\ cState' = [cState EXCEPT ![g] = "joining"]
    /\ c2s' = [c2s EXCEPT ![g] = Append(@, MHello)]
    /\ UNCHANGED <<world, known, recent, outbox, waiting, mine, server, s2c, nDisc>>

-----------------------------------------------------------------------------
Next ==
    \E g \in Players :
        \/ Play(g) \/ Poll(g) \/ Tick(g) \/ Send(g) \/ SetNext(g)
        \/ RecvWelcome(g) \/ RecvWorld(g) \/ RecvStage(g)
        \/ SrvIgnore(g) \/ SrvHello(g) \/ SrvReport(g)
        \/ ClientDrop(g) \/ ServerDrop(g) \/ Rejoin(g)

Spec == Init /\ [][Next]_vars

-----------------------------------------------------------------------------
(* ---- properties ---- *)

TypeOK ==
    /\ \A g \in Players : done[g] \subseteq Stages /\ known[g] \subseteq Stages /\ waiting[g] \subseteq Stages
    /\ \A g \in Players, s \in Stages : runs[g][s] \in 0..2
    /\ cState \in [Players -> {"in", "joining", "out"}]
    /\ sList \subseteq Stages

\* Nothing left to happen on its own: everyone in the session at both ends, nothing in flight, waiting or unpolled.
Quiescent ==
    \A g \in Players :
        /\ cState[g] = "in" /\ sIn[g]
        /\ c2s[g] = << >> /\ s2c[g] = << >>
        /\ outbox[g] = {} /\ waiting[g] = {}
        /\ known[g] = done[g]

\* A stage's script (its items, rewards, XP) never runs twice in one game.
NoScriptTwice == \A g \in Players, s \in Stages : runs[g][s] <= 1
\* At rest every game has the quest at the same stage.
AgreeAtRest == Quiescent => \A g, h \in Players : Cur(g) = Cur(h)
\* At rest every stage up to the quest's current one ran its script once in every game: none was skipped.
NoGapAtRest == Quiescent => \A g \in Players : \A s \in 1..Cur(g) : runs[g][s] = 1
=============================================================================
