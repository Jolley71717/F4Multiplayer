---------------------------- MODULE ContainerDoor ----------------------------
(***************************************************************************)
(* Two players at the same container, and at the same door, at once.        *)
(*                                                                          *)
(* Container (an ordinary one: not shared storage, not per-player loot):    *)
(* every game has its own copy. A take or a put is the engine's, at once,   *)
(* in the mover's copy; the game reports it after (kReportContainer), and   *)
(* the server numbers it and tells the others, whose games make the same    *)
(* move in their copies (src/game/LootSync.h TryApply). Nobody asks first.  *)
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
    Fixes            \* suggested fixes (README): a subset of {"recheck"}; {} is the code as it is

VARIABLES
    \* ---- container: each game's copy and its player
    cnt,      \* cnt[g]: how many the container holds in g's world
    inv,      \* inv[g]: how many g's player carries
    nMoves,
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

vars == <<cnt, inv, nMoves, door, heard, lastSent, held, sDoor, nToggles, nRepeats, c2s, s2c>>

Other(g) == CHOOSE q \in Players : q # g
Max0(n) == IF n < 0 THEN 0 ELSE n

Msg(t, d, p) == [t |-> t, d |-> d, p |-> p]
MMove(d)        == Msg("move", d, None)       \* kReportContainer: d = -1 a take, +1 a put
MChanged(d, p)  == Msg("changed", d, p)       \* kContainerChanged: p's move, numbered
MReport(s)      == Msg("report", s, None)     \* kReportRefState
MLiveDoor(s, p) == Msg("door", s, p)          \* kRefStateChanged naming its reporter p
MDoorState(s)   == Msg("door", s, None)       \* kRefStateChanged naming nobody (the answer; a world state's entry)

Send(chan, g, m) == [chan EXCEPT ![g] = Append(@, m)]

Init ==
    /\ cnt = [g \in Players |-> Items]
    /\ inv = [g \in Players |-> 0]
    /\ nMoves = 0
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

\* Our player takes one from the container, or puts one in: the engine, in our copy, at once. The move is reported
\* (WorldSync.cpp ContainerWatcher 1150-1171 -> ReportMoves 1672-1686).
Take(g) ==
    /\ g \in Movers /\ nMoves < MaxMoves /\ cnt[g] > 0
    /\ nMoves' = nMoves + 1
    /\ cnt' = [cnt EXCEPT ![g] = @ - 1]
    /\ inv' = [inv EXCEPT ![g] = @ + 1]
    /\ c2s' = Send(c2s, g, MMove(-1))
    /\ UNCHANGED <<door, heard, lastSent, held, sDoor, nToggles, nRepeats, s2c>>

Put(g) ==
    /\ g \in Movers /\ nMoves < MaxMoves /\ inv[g] > 0
    /\ nMoves' = nMoves + 1
    /\ cnt' = [cnt EXCEPT ![g] = @ + 1]
    /\ inv' = [inv EXCEPT ![g] = @ - 1]
    /\ c2s' = Send(c2s, g, MMove(1))
    /\ UNCHANGED <<door, heard, lastSent, held, sDoor, nToggles, nRepeats, s2c>>

\* The server numbers the move and sends it to every other game (Server.cpp takeContainerChange 2799-2958; an ordinary
\* container: kNotStorage, 2879; the mover's own echo is skipped there, ContainerLedger.h:386-399).
SrvMove(g) ==
    /\ c2s[g] # << >>
    /\ Head(c2s[g]).t = "move"
    /\ c2s' = [c2s EXCEPT ![g] = Tail(@)]
    /\ s2c' = Send(s2c, Other(g), MChanged(Head(c2s[g]).d, g))
    /\ UNCHANGED <<cnt, inv, nMoves, door, heard, lastSent, held, sDoor, nToggles, nRepeats>>

\* A friend's numbered move goes into our copy (LootSync::TryApply 921-1003 -> a_world.Apply: the engine's removeitem
\* or additem; removeitem takes no more than there is).
RecvChanged(g) ==
    /\ s2c[g] # << >>
    /\ Head(s2c[g]).t = "changed"
    /\ s2c' = [s2c EXCEPT ![g] = Tail(@)]
    /\ cnt' = [cnt EXCEPT ![g] = Max0(@ + Head(s2c[g]).d)]
    /\ UNCHANGED <<inv, nMoves, door, heard, lastSent, held, sDoor, nToggles, nRepeats, c2s>>

-----------------------------------------------------------------------------
(* Door *)

\* Our player opens or shuts the door (the engine).
Toggle(g) ==
    /\ g \in Togglers /\ nToggles < MaxToggles
    /\ nToggles' = nToggles + 1
    /\ door' = [door EXCEPT ![g] = 1 - @]
    /\ UNCHANGED <<cnt, inv, nMoves, heard, lastSent, held, sDoor, nRepeats, c2s, s2c>>

\* The watcher reads the door (every 500 ms: WorldSync.cpp LookAt 2265-2330, DoorShare::OnLook 350-370): a change from
\* what it last said or took is reported, and is what we last heard of it (DoorShare::Book::Sent, WorldSync.cpp:2313).
\* Our player is taken to be near the door and the reports unpaced (a far or paced change waits, by design, and goes when
\* it may).
Look(g) ==
    /\ door[g] # lastSent[g]
    /\ lastSent' = [lastSent EXCEPT ![g] = door[g]]
    /\ heard' = [heard EXCEPT ![g] = door[g]]
    /\ c2s' = Send(c2s, g, MReport(door[g]))
    /\ UNCHANGED <<cnt, inv, nMoves, door, held, sDoor, nToggles, nRepeats, s2c>>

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
    /\ UNCHANGED <<cnt, inv, nMoves, door, heard, lastSent, held, nToggles, nRepeats>>

\* A world state repeats the door's state (a game asking again for a missing container change gets the whole world
\* state; a rejoin or a load too: Server.cpp sendWorldState 1324-1356, refStates).
SrvRepeat(g) ==
    /\ sDoor # None /\ nRepeats < MaxRepeats
    /\ nRepeats' = nRepeats + 1
    /\ s2c' = Send(s2c, g, MDoorState(sDoor))
    /\ UNCHANGED <<cnt, inv, nMoves, door, heard, lastSent, held, sDoor, nToggles, c2s>>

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
    /\ UNCHANGED <<cnt, inv, nMoves, sDoor, nToggles, nRepeats, c2s>>

\* (Fix "recheck") the friend's stand-in is near the door now: the kept report is taken.
Recheck(g) ==
    /\ held[g] # None
    /\ heard' = [heard EXCEPT ![g] = held[g]]
    /\ held' = [held EXCEPT ![g] = None]
    /\ Apply(g, held[g])
    /\ UNCHANGED <<cnt, inv, nMoves, sDoor, nToggles, nRepeats, c2s, s2c>>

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
