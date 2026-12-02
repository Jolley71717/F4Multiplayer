---------------------------- MODULE ContainerDoor ----------------------------
(***************************************************************************)
(* Two players at the same container, and at the same door, at once.        *)
(*                                                                          *)
(* Container (an ordinary one: not shared storage, not per-player loot):    *)
(* every game has its own copy. A take or a put is the engine's, at once,   *)
(* in the mover's copy; the game reports it after (kReportContainer), and   *)
(* the server numbers it and tells the others, whose games make the same    *)
(* move in their copies (src/game/LootSync.h TryApply). Nobody asks first.  *)
(* Fix "reorder" (the code since the fix for finding A): a friend's change  *)
(* that comes while our own moves of the item there aren't back numbered    *)
(* goes in as the server numbered it, before them (ContainerLedger.h         *)
(* FriendBeforeOurs).                                                       *)
(*                                                                          *)
(* Door: each game reads its doors (WorldSync's watcher) and reports a      *)
(* change (kReportRefState); the server keeps the latest state of each      *)
(* (refStates), tells the others (naming the reporter) and answers the      *)
(* reporter with the state it keeps (naming nobody). A game takes a named   *)
(* report only from a player near the door; one naming nobody only when it  *)
(* differs from what the game last heard (DoorShare::Book).                  *)
(*                                                                          *)
(* The two parts share nothing; each model runs one (the other's bound 0). *)
(* README.md maps every variable and action to the code (file:line).        *)
(***************************************************************************)
EXTENDS Integers, Sequences, FiniteSets, TLC

CONSTANTS
    Players,         \* the games (model values; two)
    Movers,          \* the players who take from and put into the container
    Items,           \* how many of the item the container holds at the start (one kind of item)
    MaxMoves,        \* takes and puts in a run (0: the door part only)
    Togglers,        \* the players who open and shut the door
    MaxToggles,      \* door opens and shuts in a run (0: the container part only)
    MaxRepeats,      \* world states that repeat the door's state (a gap's request; a rejoin, a load)
    Refusals,        \* TRUE: a game may refuse a friend's door report (their stand-in far, or not placed yet)
    None,            \* no state (a model value)
    Fixes            \* fixes (README): a subset of {"recheck", "reorder"}; "reorder" is in the code, "recheck" isn't

VARIABLES
    \* ---- container: each game's copy and its player
    cnt,      \* cnt[g]: how many the container holds in g's world
    inv,      \* inv[g]: how many g's player carries
    nMoves,
    ahead,    \* (fix "reorder") ahead[g]: g's own moves not yet back numbered, oldest first (Receiver::Ahead):
              \* [d: the move, back: what of a take went back out of the inventory, mine: our player's (FALSE: a take
              \* our game made to put a reordered take right), n: the server's number, 0 while not numbered]
    sN,       \* (fix "reorder") the server's last number
    \* ---- door: each game
    door,     \* door[g]: 1 open, 0 shut, in g's world
    heard,    \* heard[g]: DoorShare::Book's state of the door (None: nothing known)
    lastSent, \* lastSent[g]: the watcher's last state said or taken (Watched::lastSent)
    held,     \* (fix "recheck") a friend's report refused here, kept to try again (None: none)
    \* ---- door: the server
    sDoor,    \* refStates' entry for the door (None: no game has reported it)
    nToggles, nRepeats,
    \* ---- reliable, ordered links
    c2s, s2c

vars == <<cnt, inv, nMoves, ahead, sN, door, heard, lastSent, held, sDoor, nToggles, nRepeats, c2s, s2c>>

Other(g) == CHOOSE q \in Players : q # g
Max0(n) == IF n < 0 THEN 0 ELSE n
Min(a, b) == IF a < b THEN a ELSE b
Reorder == "reorder" \in Fixes

Msg(t, d, p) == [t |-> t, d |-> d, p |-> p]
MMove(d)        == Msg("move", d, None)       \* kReportContainer: d = -1 a take, +1 a put
MChanged(d, p, n) == [t |-> "changed", d |-> d, p |-> p, n |-> n]   \* kContainerChanged: p's move, numbered n (0: no fix)
MReport(s)      == Msg("report", s, None)     \* kReportRefState
MLiveDoor(s, p) == Msg("door", s, p)          \* kRefStateChanged naming its reporter p
MDoorState(s)   == Msg("door", s, None)       \* kRefStateChanged naming nobody (the answer; a world state's entry)

Send(chan, g, m) == [chan EXCEPT ![g] = Append(@, m)]

Init ==
    /\ cnt = [g \in Players |-> Items]
    /\ inv = [g \in Players |-> 0]
    /\ nMoves = 0
    /\ ahead = [g \in Players |-> << >>]
    /\ sN = 0
    /\ door = [g \in Players |-> 0]
    /\ heard = [g \in Players |-> None]
    /\ lastSent = [g \in Players |-> 0]   \* the poll's first read of a loaded door is where it stands (DoorShare::OnLook kBaseline)
    /\ held = [g \in Players |-> None]
    /\ sDoor = None
    /\ nToggles = 0
    /\ nRepeats = 0
    /\ c2s = [g \in Players |-> << >>]
    /\ s2c = [g \in Players |-> << >>]

-----------------------------------------------------------------------------
(* Container *)

\* (Fix "reorder") our move, reported: ahead until it comes back numbered (Receiver::Reported).
Own(g, d) == IF Reorder THEN [ahead EXCEPT ![g] = Append(@, [d |-> d, back |-> 0, mine |-> TRUE, n |-> 0])] ELSE ahead

\* Our player takes one from the container, or puts one in: the engine, in our copy, at once. The move is reported
\* (WorldSync.cpp ContainerWatcher 1150-1171 -> ReportMoves 1672-1686).
Take(g) ==
    /\ g \in Movers /\ nMoves < MaxMoves /\ cnt[g] > 0
    /\ nMoves' = nMoves + 1
    /\ cnt' = [cnt EXCEPT ![g] = @ - 1]
    /\ inv' = [inv EXCEPT ![g] = @ + 1]
    /\ c2s' = Send(c2s, g, MMove(-1))
    /\ ahead' = Own(g, -1)
    /\ UNCHANGED <<sN, door, heard, lastSent, held, sDoor, nToggles, nRepeats, s2c>>

Put(g) ==
    /\ g \in Movers /\ nMoves < MaxMoves /\ inv[g] > 0
    /\ nMoves' = nMoves + 1
    /\ cnt' = [cnt EXCEPT ![g] = @ + 1]
    /\ inv' = [inv EXCEPT ![g] = @ - 1]
    /\ c2s' = Send(c2s, g, MMove(1))
    /\ ahead' = Own(g, 1)
    /\ UNCHANGED <<sN, door, heard, lastSent, held, sDoor, nToggles, nRepeats, s2c>>

\* The server numbers the move and sends it to every other game (Server.cpp takeContainerChange 2799-2958; an ordinary
\* container: kNotStorage, 2879; the mover's own echo is skipped there, ContainerLedger.h:386-399).
\* (Fix "reorder") the oldest of g's moves not numbered yet is the one numbered (the link keeps their order); its echo
\* comes back to g behind whatever the server sent g before it, which RecvChanged reads by the numbers.
SrvMove(g) ==
    /\ c2s[g] # << >>
    /\ Head(c2s[g]).t = "move"
    /\ c2s' = [c2s EXCEPT ![g] = Tail(@)]
    /\ sN' = IF Reorder THEN sN + 1 ELSE sN
    /\ s2c' = Send(s2c, Other(g), MChanged(Head(c2s[g]).d, g, sN'))
    /\ ahead' = IF Reorder
                 THEN LET k == CHOOSE i \in 1..Len(ahead[g]) : ahead[g][i].n = 0 /\ \A j \in 1..(i - 1) : ahead[g][j].n # 0
                      IN [ahead EXCEPT ![g][k].n = sN']
                 ELSE ahead
    /\ UNCHANGED <<cnt, inv, nMoves, door, heard, lastSent, held, sDoor, nToggles, nRepeats>>

\* (Fix "reorder") ContainerLedger::FriendBeforeOurs: our moves made again from at, the friend's change in. Each take
\* gets what is left; [at: what the container holds then, backs: each move's back, a put's 0].
RECURSIVE Replay(_, _)
Replay(at, s) ==
    IF s = << >> THEN [at |-> at, backs |-> << >>]
    ELSE LET e == Head(s)
             got == IF e.d >= 0 THEN 0 ELSE Min(-e.d, at)
             r == Replay(IF e.d >= 0 THEN at + e.d ELSE at - got, Tail(s))
         IN [at |-> r.at, backs |-> << IF e.d >= 0 THEN 0 ELSE -e.d - got >> \o r.backs]

\* What our moves in s did to our copy (a take: what it kept).
RECURSIVE Effect(_)
Effect(s) == IF s = << >> THEN 0 ELSE (IF Head(s).d < 0 THEN Head(s).d + Head(s).back ELSE Head(s).d) + Effect(Tail(s))

RECURSIVE Total(_)
Total(s) == IF s = << >> THEN 0 ELSE Head(s) + Total(Tail(s))

\* A friend's numbered move goes into our copy (LootSync::TryApply 921-1003 -> a_world.Apply: the engine's removeitem
\* or additem; removeitem takes no more than there is).
\* Fix "reorder" (LootSync::TryApply, the code now): our moves numbered after it (the echoes of those before it came
\* first, and are gone from ahead) are made again after it. Our copy goes to what that gives (the friend's change
\* clamped between 0 and itself); what our takes got less than before goes back out of our player's inventory, and
\* what came back more goes in (ChangePlayer: no more than they carry). An item our player no longer has, put back
\* here since (a put of ours ahead), is taken out of our copy again and reported: a take of ours, not our player's.
RecvChanged(g) ==
    /\ s2c[g] # << >>
    /\ Head(s2c[g]).t = "changed"
    /\ s2c' = [s2c EXCEPT ![g] = Tail(@)]
    /\ LET m == Head(s2c[g])
           live == SelectSeq(ahead[g], LAMBDA e : e.n = 0 \/ e.n > m.n)
       IN IF ~Reorder \/ live = << >>
          THEN /\ cnt' = [cnt EXCEPT ![g] = Max0(@ + m.d)]
               /\ ahead' = [ahead EXCEPT ![g] = live]
               /\ UNCHANGED <<inv, c2s>>
          ELSE LET at0 == Max0(cnt[g] - Effect(live))
                   at1 == IF m.d < 0 THEN at0 - Min(-m.d, at0) ELSE at0 + m.d
                   r == Replay(at1, live)
                   lo == Min(0, m.d)
                   hi == IF m.d > 0 THEN m.d ELSE 0
                   change == IF r.at - cnt[g] < lo THEN lo ELSE IF r.at - cnt[g] > hi THEN hi ELSE r.at - cnt[g]
                   was == Total([i \in 1..Len(live) |-> IF live[i].mine THEN live[i].back ELSE 0])
                   now == Total([i \in 1..Len(live) |-> IF live[i].mine THEN r.backs[i] ELSE 0])
                   moved == IF was >= now THEN was - now ELSE -Min(now - was, inv[g])
                   puts == Total([i \in 1..Len(live) |-> IF live[i].mine /\ live[i].d > 0 THEN live[i].d ELSE 0])
                   missing == (now - was) + moved
                   fix == IF now > was /\ missing > 0 THEN Min(Min(missing, puts), r.at) ELSE 0
                   kept == [i \in 1..Len(live) |-> [live[i] EXCEPT !.back = r.backs[i]]]
               IN /\ cnt' = [cnt EXCEPT ![g] = Max0(Max0(@ + change) - fix)]
                  /\ inv' = [inv EXCEPT ![g] = @ + moved]
                  /\ ahead' = [ahead EXCEPT ![g] = IF fix > 0 THEN Append(kept, [d |-> -fix, back |-> 0, mine |-> FALSE, n |-> 0]) ELSE kept]
                  /\ c2s' = IF fix > 0 THEN Send(c2s, g, MMove(-fix)) ELSE c2s
    /\ UNCHANGED <<nMoves, sN, door, heard, lastSent, held, sDoor, nToggles, nRepeats>>

-----------------------------------------------------------------------------
(* Door *)

\* Our player opens or shuts the door (the engine).
Toggle(g) ==
    /\ g \in Togglers /\ nToggles < MaxToggles
    /\ nToggles' = nToggles + 1
    /\ door' = [door EXCEPT ![g] = 1 - @]
    /\ UNCHANGED <<cnt, inv, nMoves, ahead, sN, heard, lastSent, held, sDoor, nRepeats, c2s, s2c>>

\* The watcher reads the door (every 500 ms: WorldSync.cpp LookAt 2265-2330, DoorShare::OnLook 350-370): a change from
\* what it last said or took is reported, and is what we last heard of it (DoorShare::Book::Sent, WorldSync.cpp:2313).
\* Our player is taken to be near the door and the reports unpaced (a far or paced change waits, by design, and goes when
\* it may).
Look(g) ==
    /\ door[g] # lastSent[g]
    /\ lastSent' = [lastSent EXCEPT ![g] = door[g]]
    /\ heard' = [heard EXCEPT ![g] = door[g]]
    /\ c2s' = Send(c2s, g, MReport(door[g]))
    /\ UNCHANGED <<cnt, inv, nMoves, ahead, sN, door, held, sDoor, nToggles, nRepeats, s2c>>

\* The server takes a door's state (Server.cpp handleRefState 3313-3346): the same as it keeps is nothing (no relay, no
\* answer, 3331-3333); else kept, sent to the others naming the reporter (3337-3339), and to the reporter naming nobody
\* (3345).
SrvReport(g) ==
    /\ c2s[g] # << >>
    /\ Head(c2s[g]).t = "report"
    /\ c2s' = [c2s EXCEPT ![g] = Tail(@)]
    /\ LET s == Head(c2s[g]).d IN
          IF sDoor = s THEN UNCHANGED <<sDoor, s2c>>
          ELSE /\ sDoor' = s
               /\ s2c' = [q \in Players |-> IF q = g THEN Append(s2c[q], MDoorState(s)) ELSE Append(s2c[q], MLiveDoor(s, g))]
    /\ UNCHANGED <<cnt, inv, nMoves, ahead, sN, door, heard, lastSent, held, nToggles, nRepeats>>

\* A world state repeats the door's state (a game asking again for a missing container change gets the whole world
\* state; a rejoin or a load too: Server.cpp sendWorldState 1324-1356, refStates).
SrvRepeat(g) ==
    /\ sDoor # None /\ nRepeats < MaxRepeats
    /\ nRepeats' = nRepeats + 1
    /\ s2c' = Send(s2c, g, MDoorState(sDoor))
    /\ UNCHANGED <<cnt, inv, nMoves, ahead, sN, door, heard, lastSent, held, sDoor, nToggles, c2s>>

\* Taking a state: what the watcher holds as said is it (DoorShare::Heard, WorldSync.cpp:3080-3085) and the door is set
\* to it (TryApplyRefState 2151-2226).
Apply(g, s) ==
    /\ lastSent' = [lastSent EXCEPT ![g] = s]
    /\ door' = [door EXCEPT ![g] = s]

\* A door's state from the server (Session.cpp kRefStateChanged 1062-1066 -> WorldSync::OfferRefState 3051-3092). One
\* naming a friend is refused when they are not near the door here (3058-3076: their stand-in more than ACTIVATION_REACH,
\* 1500, from it, or placed nowhere yet; switch Refusals), else always taken; one naming nobody only when it differs from
\* what we last heard (DoorShare::Book::Take, DoorShare.h:423-429). Fix "recheck": a refused report is kept and tried
\* again (Recheck) until it is taken or a later state replaces it.
RecvDoor(g) ==
    /\ s2c[g] # << >>
    /\ Head(s2c[g]).t = "door"
    /\ s2c' = [s2c EXCEPT ![g] = Tail(@)]
    /\ LET m == Head(s2c[g])
           news == m.p # None \/ heard[g] # m.d
       IN \/ /\ m.p # None /\ Refusals
             /\ held' = IF "recheck" \in Fixes THEN [held EXCEPT ![g] = m.d] ELSE held
             /\ UNCHANGED <<door, heard, lastSent>>
          \/ /\ heard' = [heard EXCEPT ![g] = m.d]
             /\ held' = [held EXCEPT ![g] = None]
             /\ IF news THEN Apply(g, m.d) ELSE UNCHANGED <<door, lastSent>>
    /\ UNCHANGED <<cnt, inv, nMoves, ahead, sN, sDoor, nToggles, nRepeats, c2s>>

\* (Fix "recheck") the friend's stand-in is near the door now: the kept report is taken.
Recheck(g) ==
    /\ held[g] # None
    /\ heard' = [heard EXCEPT ![g] = held[g]]
    /\ held' = [held EXCEPT ![g] = None]
    /\ Apply(g, held[g])
    /\ UNCHANGED <<cnt, inv, nMoves, ahead, sN, sDoor, nToggles, nRepeats, c2s, s2c>>

-----------------------------------------------------------------------------
Next ==
    \E g \in Players :
        \/ Take(g) \/ Put(g) \/ SrvMove(g) \/ RecvChanged(g)
        \/ Toggle(g) \/ Look(g) \/ SrvReport(g) \/ SrvRepeat(g) \/ RecvDoor(g) \/ Recheck(g)

Spec == Init /\ [][Next]_vars

TypeOK ==
    /\ \A g \in Players : cnt[g] \in Nat /\ inv[g] \in Nat /\ door[g] \in {0, 1} /\ heard[g] \in {0, 1, None}
                          /\ lastSent[g] \in {0, 1} /\ held[g] \in {0, 1, None}
    /\ sDoor \in {0, 1, None}

\* Nothing left to happen: no message on its way, every door's change said, no refused report kept.
Quiescent == \A g \in Players : c2s[g] = << >> /\ s2c[g] = << >> /\ door[g] = lastSent[g] /\ held[g] = None

SumInv == LET g1 == CHOOSE g \in Players : TRUE IN inv[g1] + inv[Other(g1)]

\* At rest the item is in one place: carried by one player, or in the container (as every game's copy has it).
NoDupeAtRest == Quiescent => \A g \in Players : SumInv + cnt[g] <= Items
NoLossAtRest == Quiescent => \A g \in Players : SumInv + cnt[g] >= Items
\* ... and every game's copy of the container holds the same.
CopiesAgreeAtRest == Quiescent => \A g \in Players : cnt[g] = cnt[Other(g)]

\* At rest every game's door stands as the session keeps it.
DoorsAgreeAtRest == Quiescent /\ sDoor # None => \A g \in Players : door[g] = sDoor
=============================================================================
