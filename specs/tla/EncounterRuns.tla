---------------------------- MODULE EncounterRuns ----------------------------
(***************************************************************************)
(* Random encounters: which game's run holds a spot (src/game/Encounters.h  *)
(* Book, src/game/Spawns.cpp, common/Server.cpp). Each game rolls           *)
(* encounters for its own player; the actor of its run is shared as a spawn *)
(* (kReportSpawn) once it has stood a moment. The server grants it, sends   *)
(* the others kSpawned and everyone kActorOwners, in the order it took the  *)
(* reports. Every game numbers each spawn message as it arrives (a friend's *)
(* kSpawned, our own grant in kActorOwners), and a run of ours gives way    *)
(* to a friend's live encounter spawn near it whose number is below our     *)
(* run's grant (or we have none yet), while our run is inside its window    *)
(* (STOP_WINDOW, 20 s; a fight's 10 s), not settled, not hurt its player,   *)
(* and our player is not in a conversation. A run that gave way is stopped  *)
(* and its actor removed; its spawn is released, and the others' copies go. *)
(* Copies of friends' spawns are placed, except where an actor of our own   *)
(* of the same encounter stands at the spot (OwnMadeNpcAt), or, for a named *)
(* character (Unique), while our own game runs that encounter at all.       *)
(*                                                                          *)
(* Each game rolls at most one run, at its spot (RunAt); one actor a run.   *)
(* Positions are "near or not": the pairs of spots within COLLIDE_RANGE     *)
(* (Near), of which some are borderline (Borderline): each judgment by the  *)
(* later game may take one either way (where its actor first stood, where   *)
(* the friend's was reported and where it walks to are not the same in     *)
(* every game). The window is a flag that closes once the run has heard     *)
(* what was granted before it (Calm), or at any time with Stall (a game     *)
(* stalled or on a loading screen past the window).                         *)
(* README.md maps every variable and action to the code (file:line).        *)
(***************************************************************************)
EXTENDS Naturals, Sequences, FiniteSets, TLC

CONSTANTS
    Games,       \* the players' games (model values)
    Rollers,     \* the games whose player crosses a trigger and rolls (the others only watch, and may drop)
    RunAt,       \* [Games -> Spots]: the spot of the trigger each game's player crosses
    Near,        \* pairs of spots ({s, t}) within COLLIDE_RANGE of each other (a spot is always near itself)
    Borderline,  \* pairs of Near the later game may judge either way, at each look
    SameQuest,   \* pairs of games ({g, h}) whose runs are the same encounter quest (both rolled the same at one trigger)
    Unique,      \* TRUE: the encounter's actor is a named character: no copy while our game runs that quest (BaseOk)
    Fight,       \* TRUE: a run's actor can hurt its player before the run hears of an earlier one (OursHurt)
    Stall,       \* TRUE: a window can close before the run has heard what was granted before it
    Droppers,    \* the games whose link may fail (and rejoin)
    MaxDrops,    \* link failures in all
    MaxTalks,    \* conversations held through a run's window (Holds::talking)
    Together,    \* TRUE: the players cross the trigger together: no roll once a run's window has closed
    MaxLoads,    \* loading screens (or stalls) in all: a game that runs no frames for a while (finding 5)
    Fixes        \* fixes (README): a subset of {"rejoin", "contact", "frames"}; "rejoin" and "contact" are in the code
                 \* (finding 3), "frames" is finding 5's

VARIABLES
    \* ---- each game g
    own,       \* own[g]: our run: "none" (not rolled), "seen" (its actor stands, not offered), "offered" (reported, no
               \* grant yet), "granted", "stopped" (gave way: removed, quest stopped)
    win,       \* win[g]: our run is inside its window (STOP_WINDOW / FIGHT_STOP_WINDOW)
    settled,   \* settled[g]: our run is settled (Book::Settle): never stopped
    hurt,      \* hurt[g]: an actor of our run hurt our player (Book::OursHurt): never stopped
    unsettled, \* unsettled[g]: settleRuns: the runs are settled at the first frame after the welcome
    talk,      \* talk[g]: our player is in a conversation or a scene (PlayerInTalk)
    book,      \* book[g][h]: our record of h's encounter spawn: "none", "live", "over" (dead, gone, released)
    num,       \* num[g][h]: its number in our order (theirSeq, Book::Next); num[g][g]: our run's first grant (Run::grant);
               \* 0 for none
    ctr,       \* ctr[g]: the last number given (Book::seq)
    copy,      \* copy[g][h]: our copy of h's actor stands
    \* ---- the server
    spawns,    \* the games whose spawn the server holds (spawns, actorOwners)
    \* ---- links
    sIn,       \* sIn[g]: the server has g welcomed
    cState,    \* cState[g]: g's link: "in", "joining", "out"
    c2s, s2c,  \* each game's link, both ways
    \* ---- bounds
    nDrops, nTalks,
    loading,   \* loading[g]: g runs no frames (a loading screen, a stall): reads nothing, scans nothing; time passes
    nLoads,
    held       \* held[g]: RejoinFix: back from a link failure, no run of ours gives way yet (Book::Held, REJOIN_HOLD)

vars == <<own, win, settled, hurt, unsettled, talk, book, num, ctr, copy, spawns, sIn, cState, c2s, s2c, nDrops, nTalks, held, loading, nLoads>>

\* ---- messages
MReport(g)    == [t |-> "report", g |-> g]          \* kReportSpawn (one actor: its spawn id names the game)
MRelease(g)   == [t |-> "release", g |-> g]         \* kReleaseActors
MHello(g)     == [t |-> "hello", g |-> g]
MSpawned(h)   == [t |-> "spawned", g |-> h]         \* kSpawned
MOwner(h, o)  == [t |-> "owner", g |-> h, o |-> o]  \* kActorOwners {h's spawn, owner o}; o = h granted, o = 0 nobody
MWelcome(seq) == [t |-> "welcome", s |-> seq]       \* kWelcome, then the spawns held now (in the map's order), then owners

Nobody == 0
\* Finding 3's fix (Encounters::Book::LeftSession, Settle): a link failure keeps the book's runs (settled, hurt, first
\* seen; not their grants), a run's window counts only the time in contact with the server (from the last packet heard
\* to the rejoin's first frame it is paused), and the rejoin's first frame settles nothing: a run rolled just before the
\* failure, or while out, is judged as fresh against the welcome's spawns. Back past AWAY_LIMIT (2 minutes; a session
\* left and another joined) the code settles what runs, as at a session's start: not modelled, as no time is.
RejoinFix == "rejoin" \in Fixes
ContactFix == "contact" \in Fixes
\* Finding 5's fix (Encounters::Book::Ran): a run's window counts only the time the game runs frames in its world. A
\* loading screen or a stall stops our frames (RunFrame returns at once while one is up), and with them the session's
\* poll, so what a friend's game sent meanwhile is read only as the frames come back; the window must not have passed
\* on its own by then.
FramesFix == "frames" \in Fixes
\* g runs frames: its scan, its copies, its link's poll.
Runs(g) == ~loading[g]
Running(g) == own[g] \in {"seen", "offered", "granted"}   \* our quest runs here, its actor stands

\* ---- geometry
Pair(g, h) == {RunAt[g], RunAt[h]}
Collides(g, h) == RunAt[g] = RunAt[h] \/ Pair(g, h) \in Near
Sure(g, h) == RunAt[g] = RunAt[h] \/ (Pair(g, h) \in Near /\ Pair(g, h) \notin Borderline)

\* ---- links (as Workshop.tla: a hello not yet read means the old connection is gone)
HelloPending(g) == \E j \in 1..Len(c2s[g]) : c2s[g][j].t = "hello"
Reaches(g) == sIn[g] /\ cState[g] # "out" /\ ~HelloPending(g)
Send(g, ms) == IF sIn[g] THEN c2s[g] \o ms ELSE c2s[g]

\* The server sends ms[g] to each game g it reaches, in one step (its broadcasts go out in the order it took reports).
SendAll(ms) == [g \in Games |-> IF Reaches(g) THEN s2c[g] \o ms[g] ELSE s2c[g]]

Perms(S) == {f \in [1..Cardinality(S) -> S] : \A i, j \in 1..Cardinality(S) : i # j => f[i] # f[j]}

-----------------------------------------------------------------------------
Init ==
    /\ own = [g \in Games |-> "none"]
    /\ win = [g \in Games |-> FALSE]
    /\ settled = [g \in Games |-> FALSE]
    /\ hurt = [g \in Games |-> FALSE]
    /\ unsettled = [g \in Games |-> FALSE]
    /\ talk = [g \in Games |-> FALSE]
    /\ book = [g \in Games |-> [h \in Games |-> "none"]]
    /\ num = [g \in Games |-> [h \in Games |-> 0]]
    /\ ctr = [g \in Games |-> 0]
    /\ copy = [g \in Games |-> [h \in Games |-> FALSE]]
    /\ spawns = {}
    /\ sIn = [g \in Games |-> TRUE]
    /\ cState = [g \in Games |-> "in"]
    /\ c2s = [g \in Games |-> << >>]
    /\ s2c = [g \in Games |-> << >>]
    /\ nDrops = 0 /\ nTalks = 0
    /\ held = [g \in Games |-> FALSE]
    /\ loading = [g \in Games |-> FALSE]
    /\ nLoads = 0

-----------------------------------------------------------------------------
(* ---- the book's judgment (Encounters.h) ---- *)

\* Book::MayStop (Encounters.h:431-438) with Holds (Spawns.cpp:2035-2036): known, not settled, not hurt, inside the
\* window, the world's runs settled (settleRuns) and our player not talking. The scan runs only in a session
\* (Spawns::Share, LocalPlayer() != 0, Spawns.cpp:1964).
MayStop(g) ==
    /\ Running(g) /\ cState[g] = "in"
    /\ win[g] /\ ~settled[g] /\ ~hurt[g] /\ ~unsettled[g] /\ ~talk[g] /\ ~held[g]

\* Book::RivalOf (Encounters.h:457-482): a live encounter spawn of a friend's whose number is below our run's first
\* grant, or our run has none yet, and near.
Earlier(g, h) == h # g /\ book[g][h] = "live" /\ (num[g][g] = 0 \/ num[g][h] < num[g][g])
SureRivals(g)  == {h \in Games : Earlier(g, h) /\ Sure(g, h)}
MaybeRivals(g) == {h \in Games : Earlier(g, h) /\ Collides(g, h)}

\* A copy is withheld: an actor of our own of the same encounter stands where theirs is (OwnMadeNpcAt, Spawns.cpp:1616-1645,
\* asked at 2734 before a copy is placed; SpawnBook::NPC_SAME_SPOT, 128 units: the same trigger's markers), or the
\* actor is a named character and our game runs that quest (BaseOk at Spawns.cpp:2720).
Withheld(g, h) == {g, h} \in SameQuest /\ Running(g) /\ (RunAt[g] = RunAt[h] \/ Unique)

-----------------------------------------------------------------------------
(* ---- each game ---- *)

\* The player crosses the trigger: the story manager starts the encounter here, its actor stands, and the scan sees it
\* (Book::OursSeen, Encounters.h:336-350, from Spawns.cpp:2029): our run, first seen now, its window open.
Roll(g) ==
    /\ g \in Rollers /\ own[g] = "none" /\ Runs(g)
    /\ Together => \A k \in Games : own[k] = "none" \/ win[k]
    /\ own' = [own EXCEPT ![g] = "seen"]
    /\ win' = [win EXCEPT ![g] = TRUE]
    /\ UNCHANGED <<settled, hurt, unsettled, talk, book, num, ctr, copy, spawns, sIn, cState, c2s, s2c, nDrops, nTalks, held, loading, nLoads>>

\* The scan finds a friend's earlier run near ours (RivalOf, Spawns.cpp:2035-2040): ours is booked for a stop
\* (StopEncounter 1067-1075, Book::Stopped 383-392) and stopped from Frame (StopPending 1145-1208: its actors removed,
\* stopquest). One shared already is released as it goes (RemoveActor 1084-1103: kReleaseActors).
Stop(g) ==
    /\ MayStop(g) /\ MaybeRivals(g) # {} /\ Runs(g)
    /\ own' = [own EXCEPT ![g] = "stopped"]
    /\ c2s' = IF own[g] \in {"offered", "granted"} THEN [c2s EXCEPT ![g] = Send(g, <<MRelease(g)>>)] ELSE c2s
    /\ UNCHANGED <<win, settled, hurt, unsettled, talk, book, num, ctr, copy, spawns, sIn, cState, s2c, nDrops, nTalks, held, loading, nLoads>>

\* The actor has stood SHARE_SETTLE (Spawns.cpp:2161-2165) and the scan, having judged first and found no rival
\* (a borderline one may be judged far), offers it (ours.Offer 2167, kReportSpawn 2180).
Offer(g) ==
    /\ own[g] = "seen" /\ cState[g] = "in" /\ ~unsettled[g] /\ Runs(g)
    /\ MayStop(g) => SureRivals(g) = {}
    /\ own' = [own EXCEPT ![g] = "offered"]
    /\ c2s' = [c2s EXCEPT ![g] = Send(g, <<MReport(g)>>)]
    /\ UNCHANGED <<win, settled, hurt, unsettled, talk, book, num, ctr, copy, spawns, sIn, cState, s2c, nDrops, nTalks, held, loading, nLoads>>

\* The window passes (STOP_WINDOW 20 s, FIGHT_STOP_WINDOW 10 s, Encounters.h:71-74). Not while the scan would still stop
\* our run for a rival it is sure of (the scan looks four times a second). Without Stall, only once every game in the
\* session has shared its run and heard what was granted, and none still has a run to stop for a rival it is sure of
\* (Calm): 20 s against SHARE_SETTLE's 3 s, a link's latency and a scan's quarter second.
Calm == \A k \in Games : (cState[k] = "in" /\ sIn[k]) =>
            (c2s[k] = << >> /\ s2c[k] = << >> /\ own[k] \notin {"seen", "offered"} /\ ~(MayStop(k) /\ SureRivals(k) # {}))
\* With RejoinFix the window passes only in contact, as the code counts it (Book::Contact: up to CONTACT_GRACE, 2 s,
\* past the last packet heard, one every second in a session): not once the server let the game go (sIn false; the
\* silence before that, with the link already dead, is ServerDrop's single step here), not while the game is out or
\* joining, and not through the hold after the rejoin. The game notices a dead link only after STEAM_TIMEOUT (20 s,
\* as long as the longest window): a guard without sIn (a window running on through that silence)
\* fails FixRejoin and FixRejoinSame: that is the fix "rejoin" without "contact" (EncounterRuns_RejoinNoContact).
WindowClose(g) ==
    /\ win[g] /\ Running(g)
    /\ RejoinFix => (cState[g] = "in" /\ ~held[g] /\ (ContactFix => sIn[g]))
    /\ ~(MayStop(g) /\ SureRivals(g) # {})
    \* a loading screen: time passes and the window with it (the code today), or not (fix "frames")
    /\ FramesFix => Runs(g)
    /\ Stall \/ Calm \/ ~Runs(g)
    /\ win' = [win EXCEPT ![g] = FALSE]
    /\ UNCHANGED <<own, settled, hurt, unsettled, talk, book, num, ctr, copy, spawns, sIn, cState, c2s, s2c, nDrops, nTalks, held, loading, nLoads>>

\* An actor of our run hits our player before we heard of an earlier run (WorldSync's hit watch -> Spawns::TakeHits ->
\* Book::OursHurt, Spawns.cpp:1815, Encounters.h:364-373): never stopped from now on.
Hurt(g) ==
    /\ Fight /\ Running(g) /\ ~hurt[g] /\ cState[g] = "in" /\ Runs(g)
    /\ ~(MayStop(g) /\ SureRivals(g) # {})
    /\ hurt' = [hurt EXCEPT ![g] = TRUE]
    /\ UNCHANGED <<own, win, settled, unsettled, talk, book, num, ctr, copy, spawns, sIn, cState, c2s, s2c, nDrops, nTalks, held, loading, nLoads>>

\* Our player in a conversation or a scene (PlayerInTalk, Spawns.cpp:1058-1062: Holds::talking), and out of it.
TalkStart(g) ==
    /\ nTalks < MaxTalks /\ ~talk[g] /\ Runs(g)
    /\ talk' = [talk EXCEPT ![g] = TRUE]
    /\ nTalks' = nTalks + 1
    /\ UNCHANGED <<own, win, settled, hurt, unsettled, book, num, ctr, copy, spawns, sIn, cState, c2s, s2c, nDrops, held, loading, nLoads>>
TalkEnd(g) ==
    /\ talk[g]
    /\ talk' = [talk EXCEPT ![g] = FALSE]
    /\ UNCHANGED <<own, win, settled, hurt, unsettled, book, num, ctr, copy, spawns, sIn, cState, c2s, s2c, nDrops, nTalks, held, loading, nLoads>>

\* A copy of a friend's live spawn is placed (Spawns.cpp Frame, SpawnBook::Theirs::Decide kPlace 2742-2770), unless
\* withheld. Looked for only as the copy is about to be placed: one placed stays (2725-2729).
Place(g, h) ==
    /\ h # g /\ cState[g] = "in" /\ Runs(g)
    /\ book[g][h] = "live" /\ ~copy[g][h] /\ ~Withheld(g, h)
    /\ copy' = [copy EXCEPT ![g][h] = TRUE]
    /\ UNCHANGED <<own, win, settled, hurt, unsettled, talk, book, num, ctr, spawns, sIn, cState, c2s, s2c, nDrops, nTalks, held, loading, nLoads>>

Hears(g) == cState[g] # "out" /\ s2c[g] # << >> /\ Runs(g)

\* kSpawned (Session.cpp:873 -> Spawns::Add 2329-2391): booked live and numbered (theirSeq, 2377).
RecvSpawned(g) ==
    /\ Hears(g) /\ Head(s2c[g]).t = "spawned"
    /\ LET h == Head(s2c[g]).g IN
       /\ book' = [book EXCEPT ![g][h] = "live"]
       /\ ctr' = [ctr EXCEPT ![g] = @ + 1]
       /\ num' = [num EXCEPT ![g][h] = ctr[g] + 1]
       /\ copy' = [copy EXCEPT ![g][h] = FALSE]
    /\ s2c' = [s2c EXCEPT ![g] = Tail(@)]
    /\ UNCHANGED <<own, win, settled, hurt, unsettled, talk, spawns, sIn, cState, c2s, nDrops, nTalks, held, loading, nLoads>>

\* kActorOwners (Session.cpp:831 -> Spawns::OnOwners 2393-2440): our grant is numbered and taken by our run
\* (Book::OursGranted, 2422-2425); a friend's spawn nobody runs is gone (theirs.Gone 2437), its copy with it.
RecvOwner(g) ==
    /\ Hears(g) /\ Head(s2c[g]).t = "owner"
    /\ LET h == Head(s2c[g]).g
           o == Head(s2c[g]).o
       IN IF h = g
          THEN IF o = g /\ own[g] = "offered"
               THEN /\ own' = [own EXCEPT ![g] = "granted"]
                    /\ ctr' = [ctr EXCEPT ![g] = @ + 1]
                    /\ num' = [num EXCEPT ![g][g] = ctr[g] + 1]
                    /\ UNCHANGED <<book, copy, held, loading, nLoads>>
               ELSE UNCHANGED <<own, ctr, num, book, copy, held, loading, nLoads>>
          ELSE IF o = Nobody /\ book[g][h] = "live"
               THEN /\ book' = [book EXCEPT ![g][h] = "over"]
                    /\ copy' = [copy EXCEPT ![g][h] = FALSE]
                    /\ UNCHANGED <<own, ctr, num, held, loading, nLoads>>
               ELSE UNCHANGED <<own, ctr, num, book, copy, held, loading, nLoads>>
    /\ s2c' = [s2c EXCEPT ![g] = Tail(@)]
    /\ UNCHANGED <<win, settled, hurt, unsettled, talk, spawns, sIn, cState, c2s, nDrops, nTalks, held, loading, nLoads>>

\* kWelcome and the spawns the server holds, in its map's order (Server.cpp:2142-2147), each booked and numbered as it
\* comes, then the owners (all granted: nothing for the book). The first in-world frame after it settles what runs
\* (Frame 2640-2641 -> SettleRunning 1213-1245 -> Book::Settle 321-326): a run of ours never stops from then on. With
\* RejoinFix the book was kept through the failure (Book::LeftSession) and settles nothing new: our run, known or begun
\* since we left, is judged as it was, fresh unless it was settled or hurt before.
RecvWelcome(g) ==
    /\ Hears(g) /\ Head(s2c[g]).t = "welcome"
    /\ LET seq == Head(s2c[g]).s
           n   == Len(seq)
       IN /\ book' = [book EXCEPT ![g] = [h \in Games |-> IF \E i \in 1..n : seq[i] = h THEN "live" ELSE @[h]]]
          /\ num' = [num EXCEPT ![g] = [h \in Games |-> IF \E i \in 1..n : seq[i] = h
                                                          THEN ctr[g] + CHOOSE i \in 1..n : seq[i] = h ELSE @[h]]]
          /\ ctr' = [ctr EXCEPT ![g] = @ + n]
    /\ cState' = [cState EXCEPT ![g] = "in"]
    /\ settled' = IF RejoinFix THEN settled ELSE [settled EXCEPT ![g] = unsettled[g] /\ Running(g)]
    /\ unsettled' = [unsettled EXCEPT ![g] = FALSE]
    /\ held' = [held EXCEPT ![g] = RejoinFix /\ unsettled[g]]
    /\ s2c' = [s2c EXCEPT ![g] = Tail(@)]
    /\ UNCHANGED <<own, win, hurt, talk, copy, spawns, sIn, c2s, nDrops, nTalks, loading, nLoads>>

\* RejoinFix: the hold after a rejoin ends (REJOIN_HOLD, 5 s): long enough for what was in flight as we came back to
\* land, a friend's release of a run that gave way to ours before the failure above all (its stop, its actors gone,
\* then kReleaseActors). Modelled as: no release on its way to the server, and no game still to hear of a spawn that
\* nobody runs any more. It ends only in contact (the code: a packet heard past its end, Book::Held): our link failing
\* again inside the hold, what the welcome gave may be stale, a friend's release among what never came.
HoldEnd(g) ==
    /\ held[g] /\ Runs(g)
    /\ sIn[g] /\ cState[g] = "in"
    /\ \A k \in Games : ~\E i \in 1..Len(c2s[k]) : c2s[k][i].t = "release"
    /\ \A k \in Games : ~\E i \in 1..Len(s2c[k]) : s2c[k][i].t = "owner" /\ s2c[k][i].o = Nobody
    /\ held' = [held EXCEPT ![g] = FALSE]
    /\ UNCHANGED <<own, win, settled, hurt, unsettled, talk, book, num, ctr, copy, spawns, sIn, cState, c2s, s2c, nDrops, nTalks, loading, nLoads>>

-----------------------------------------------------------------------------
(* ---- the server ---- *)

\* kReportSpawn (handleSpawn, Server.cpp:4344-4413): kept, kSpawned to the others, then kActorOwners to everyone, in
\* one step (4410-4412). Limits are not reached here (32 a player, 128 a session).
SrvReport(g) ==
    /\ c2s[g] # << >> /\ sIn[g] /\ Head(c2s[g]).t = "report"
    /\ c2s' = [c2s EXCEPT ![g] = Tail(@)]
    /\ spawns' = spawns \cup {g}
    /\ s2c' = SendAll([k \in Games |-> IF k = g THEN <<MOwner(g, g)>> ELSE <<MSpawned(g), MOwner(g, g)>>])
    /\ UNCHANGED <<own, win, settled, hurt, unsettled, talk, book, num, ctr, copy, sIn, cState, nDrops, nTalks, held, loading, nLoads>>

\* kReleaseActors (handleRelease 4132-4157): the spawn erased, kActorOwners nobody to everyone.
SrvRelease(g) ==
    /\ c2s[g] # << >> /\ sIn[g] /\ Head(c2s[g]).t = "release"
    /\ c2s' = [c2s EXCEPT ![g] = Tail(@)]
    /\ spawns' = spawns \ {g}
    /\ s2c' = IF g \in spawns THEN SendAll([k \in Games |-> <<MOwner(g, Nobody)>>]) ELSE s2c
    /\ UNCHANGED <<own, win, settled, hurt, unsettled, talk, book, num, ctr, copy, sIn, cState, nDrops, nTalks, held, loading, nLoads>>

\* kHello: the welcome with the spawns held now, in the map's order (an unordered_map, Server.cpp:616): any order. Read
\* once the server has let the old connection go (the game closes it as it notices the failure), so a rejoined game's
\* spawn is a new one and never answered with its old self as owner.
SrvHello(g) ==
    /\ c2s[g] # << >> /\ Head(c2s[g]).t = "hello" /\ ~sIn[g]
    /\ c2s' = [c2s EXCEPT ![g] = Tail(@)]
    /\ sIn' = [sIn EXCEPT ![g] = TRUE]
    /\ \E seq \in Perms(spawns \ {g}) :
          s2c' = IF cState[g] # "out" THEN [s2c EXCEPT ![g] = @ \o <<MWelcome(seq)>>] ELSE s2c
    /\ UNCHANGED <<own, win, settled, hurt, unsettled, talk, book, num, ctr, copy, spawns, cState, nDrops, nTalks, held, loading, nLoads>>

-----------------------------------------------------------------------------
(* ---- links ---- *)

\* The server stops hearing g (leave -> releaseAll, Server.cpp:1556-1585): its spawn erased, nobody runs it.
ServerDrop(g) ==
    /\ g \in Droppers /\ sIn[g]
    \* the same failure as the game's own when it noticed first (its hello not read yet); else a new one
    /\ LET new == ~(cState[g] = "out" \/ HelloPending(g))
       IN /\ new => nDrops < MaxDrops
          /\ nDrops' = IF new THEN nDrops + 1 ELSE nDrops
    /\ sIn' = [sIn EXCEPT ![g] = FALSE]
    /\ c2s' = [c2s EXCEPT ![g] = << >>]
    /\ spawns' = spawns \ {g}
    /\ s2c' = IF g \in spawns
              THEN [k \in Games |-> IF k # g /\ Reaches(k) THEN s2c[k] \o <<MOwner(g, Nobody)>> ELSE s2c[k]]
              ELSE s2c
    /\ UNCHANGED <<own, win, settled, hurt, unsettled, talk, book, num, ctr, copy, cState, nTalks, held, loading, nLoads>>

\* g notices its link gone (Session.cpp:1262 -> Spawns::Reset 2973-3023): every copy and record of friends' spawns goes,
\* the book is cleared (Book::Clear 534-539: runs, grants, settled, hurt), our spawns are forgotten (ours.Clear: the actor
\* is offered afresh after the welcome), and settleRuns is set. A stopped run stays stopped. With RejoinFix the book keeps
\* its runs, settled and hurt as they were, and drops only their grants (Book::LeftSession).
ClientDrop(g) ==
    /\ g \in Droppers /\ cState[g] \in {"in", "joining"} /\ Runs(g)
    /\ LET another == sIn[g] \/ cState[g] = "joining"
       IN /\ another => nDrops < MaxDrops
          /\ nDrops' = IF another THEN nDrops + 1 ELSE nDrops
    /\ cState' = [cState EXCEPT ![g] = "out"]
    /\ own' = [own EXCEPT ![g] = IF Running(g) THEN "seen" ELSE @]
    /\ settled' = IF RejoinFix THEN settled ELSE [settled EXCEPT ![g] = FALSE]
    /\ hurt' = IF RejoinFix THEN hurt ELSE [hurt EXCEPT ![g] = FALSE]
    /\ unsettled' = [unsettled EXCEPT ![g] = TRUE]
    /\ book' = [book EXCEPT ![g] = [h \in Games |-> "none"]]
    /\ num' = [num EXCEPT ![g] = [h \in Games |-> 0]]
    /\ copy' = [copy EXCEPT ![g] = [h \in Games |-> FALSE]]
    /\ s2c' = [s2c EXCEPT ![g] = << >>]
    /\ c2s' = [c2s EXCEPT ![g] = SelectSeq(@, LAMBDA m : m.t # "hello")]
    /\ held' = [held EXCEPT ![g] = FALSE]
    /\ UNCHANGED <<win, talk, ctr, spawns, sIn, nTalks, loading, nLoads>>

Rejoin(g) ==
    /\ cState[g] = "out" /\ Runs(g)
    /\ cState' = [cState EXCEPT ![g] = "joining"]
    /\ c2s' = [c2s EXCEPT ![g] = @ \o <<MHello(g)>>]
    /\ UNCHANGED <<own, win, settled, hurt, unsettled, talk, book, num, ctr, copy, spawns, sIn, s2c, nDrops, nTalks, held, loading, nLoads>>

\* A loading screen (a door, fast travel) or a stall comes up in g, and goes. A save's load is not this: it clears the
\* book and settles what runs (Spawns::OnGameLoaded), left out.
LoadStart(g) ==
    /\ Runs(g) /\ nLoads < MaxLoads
    /\ loading' = [loading EXCEPT ![g] = TRUE]
    /\ nLoads' = nLoads + 1
    /\ UNCHANGED <<own, win, settled, hurt, unsettled, talk, book, num, ctr, copy, spawns, sIn, cState, c2s, s2c, nDrops, nTalks, held>>
LoadEnd(g) ==
    /\ loading[g]
    /\ loading' = [loading EXCEPT ![g] = FALSE]
    /\ UNCHANGED <<own, win, settled, hurt, unsettled, talk, book, num, ctr, copy, spawns, sIn, cState, c2s, s2c, nDrops, nTalks, held, nLoads>>

-----------------------------------------------------------------------------
Next ==
    \E g \in Games :
        \/ Roll(g) \/ Stop(g) \/ Offer(g) \/ WindowClose(g) \/ Hurt(g) \/ TalkStart(g) \/ TalkEnd(g)
        \/ \E h \in Games : Place(g, h)
        \/ RecvSpawned(g) \/ RecvOwner(g) \/ RecvWelcome(g) \/ HoldEnd(g)
        \/ SrvReport(g) \/ SrvRelease(g) \/ SrvHello(g)
        \/ ServerDrop(g) \/ ClientDrop(g) \/ Rejoin(g)
        \/ LoadStart(g) \/ LoadEnd(g)

Spec == Init /\ [][Next]_vars

-----------------------------------------------------------------------------
(* ---- the layouts the configs use (CONSTANT RunAt <- ...): spots S1, S2, S3; games g1..g4 ---- *)
CONSTANTS g1, g2, g3, g4

\* Every game at one trigger.
OneSpot == [g \in Games |-> "S1"]
\* A chain: S1 near S2, S2 near S3, S1 not near S3 (two triggers of one kind 3000 to 6000 units apart).
ChainSpots == [g \in Games |-> CASE g = g1 -> "S1" [] g = g2 -> "S2" [] g = g3 -> "S3" [] OTHER -> "S2"]
\* Two spots near each other.
TwoSpots == [g \in Games |-> IF g = g1 THEN "S1" ELSE "S2"]
ChainNear == {{"S1", "S2"}, {"S2", "S3"}}
NoPairs == {}
NearS1S2 == {{"S1", "S2"}}
\* Runs of the same encounter quest: every pair, or none.
AllSame == {{g, h} : g, h \in Games} \ {{g} : g \in Games}

-----------------------------------------------------------------------------
(* ---- properties ---- *)

TypeOK ==
    /\ \A g \in Games : own[g] \in {"none", "seen", "offered", "granted", "stopped"}
    /\ \A g, h \in Games : book[g][h] \in {"none", "live", "over"}
    /\ spawns \subseteq Games
    /\ \A g \in Games : cState[g] \in {"in", "joining", "out"}

Live(g) == own[g] = "granted"

\* Everyone in, nothing in flight, every run decided for good (shared, its window over or never to stop), nobody
\* talking, and every copy that is to be placed placed.
Quiescent ==
    /\ \A g \in Games :
          /\ cState[g] = "in" /\ sIn[g] /\ c2s[g] = << >> /\ s2c[g] = << >>
          /\ own[g] \notin {"seen", "offered"}
          /\ ~talk[g] /\ ~held[g] /\ Runs(g)
          /\ Live(g) => (~win[g] \/ settled[g] \/ hurt[g])
    /\ ~\E g, h \in Games : ENABLED Place(g, h)

\* One run at a spot: no two live runs whose spots are within COLLIDE_RANGE.
OneRunPerSpotAtRest == Quiescent => \A g, h \in Games : g # h /\ Live(g) /\ Live(h) => ~Collides(g, h)
\* Every game shows every live run: its own, or a copy of a friend's.
SameRunsEverywhereAtRest == Quiescent => \A g, h \in Games : g # h /\ Live(h) => copy[g][h]
\* No game shows an actor of its own beside a copy of a friend's of the same encounter at the same spot.
NoDoubleAtSpotAtRest ==
    Quiescent => \A g, h \in Games : ~(g # h /\ Running(g) /\ copy[g][h] /\ {g, h} \in SameQuest /\ RunAt[g] = RunAt[h])
\* A spot where a run started is not left with none: some live run there or near it.
NoEmptySpotAtRest == Quiescent => \A g \in Games : own[g] # "none" => \E h \in Games : Live(h) /\ Collides(g, h)
\* Every game numbers the spawns (and its own grant) in the server's order: two games that both numbered two of them
\* agree which came first.
Known(g, h) == num[g][h] > 0
OrderAgreeAtRest ==
    Quiescent => \A g, k, h1, h2 \in Games :
        (h1 # h2 /\ Known(g, h1) /\ Known(g, h2) /\ Known(k, h1) /\ Known(k, h2)) =>
            ((num[g][h1] < num[g][h2]) = (num[k][h1] < num[k][h2]))
=============================================================================
