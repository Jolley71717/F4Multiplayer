------------------------------- MODULE NpcGear -------------------------------
(***************************************************************************)
(* An NPC's gear in every game: the owner's game runs the NPC and reports  *)
(* what it holds (kReportNpcEquipment with its rolled gear and its frame), *)
(* each other game holds a copy with its own roll and dresses it to the    *)
(* owner's report (NpcSync::DressRolled, Equipment::WearRolled,            *)
(* RolledGear::Make), then puts it in or out of a frame copy as the owner's *)
(* (MirrorFrames::Want). A dressed copy is looked at again every 2 s and   *)
(* dressed again when it no longer matches (NpcSync::CheckRolled).         *)
(*                                                                          *)
(* One NPC. Its gear is two parts: the weapon in its hands (w) and the     *)
(* armor it carries under a frame (a). A frame's own pieces are left out:  *)
(* they are the frame's, never dressed.                                    *)
(*                                                                          *)
(* README.md maps every variable and action to the code (file:line).        *)
(***************************************************************************)
EXTENDS Naturals, Sequences, FiniteSets, TLC

CONSTANTS
    Copies,       \* the games holding a copy of the NPC (model values); the owner's game is apart
    Weapons,      \* the weapons the NPC's leveled lists can roll (model values)
    Armors,       \* the armor its lists can roll (model values)
    OwnerFrame,   \* TRUE: the owner's NPC may get into and out of a frame
    CopyFrame,    \* TRUE: a copy's own game may have it in a frame of its own (an NPC placed in power armor)
    MaxMoves,     \* the owner's NPC's weapon swaps and frame moves, at most
    MaxLoads,     \* loads of each copy, at most (a load may roll its gear afresh: a cell's reset)
    FixFrame,     \* TRUE: the fix: a copy in a frame is dressed in what it holds in its hands
    None          \* no report (a model value)

VARIABLES
    ownW, ownA, ownIn,  \* the owner's NPC: its weapon, its armor, in a frame
    moves,
    sent,               \* sentGear: the last report sent, or None
    net,                \* net[g]: the owner's reports on their way to g (the server relays each to every game)
    known,              \* knownRolled[g]: the last report g has, or None
    loaded, nLoads,
    w, a,               \* the copy's weapon and armor
    frame,              \* "none", "own" (its own game's frame), "copy" (a copy of the owner's, MirrorFrames)
    pending,            \* wearLater: its dressing waits for the engine (ReadyForItems), RetryWears does it
    watched             \* rolledWatch: a dressing was done, CheckRolled looks again

vars == <<ownW, ownA, ownIn, moves, sent, net, known, loaded, nLoads, w, a, frame, pending, watched>>

Report(wp, ap, f) == [w |-> wp, a |-> ap, frame |-> f]
Reports == [w : Weapons, a : Armors, frame : BOOLEAN]

TypeOK ==
    /\ ownW \in Weapons /\ ownA \in Armors /\ ownIn \in BOOLEAN
    /\ sent \in Reports \cup {None}
    /\ \A g \in Copies : known[g] \in Reports \cup {None} /\ frame[g] \in {"none", "own", "copy"}
    /\ \A g \in Copies : loaded[g] => w[g] \in Weapons /\ a[g] \in Armors

Init ==
    /\ ownW \in Weapons
    /\ ownA \in Armors
    /\ ownIn \in IF OwnerFrame THEN BOOLEAN ELSE {FALSE}
    /\ moves = 0
    /\ sent = None
    /\ net = [g \in Copies |-> << >>]
    /\ known = [g \in Copies |-> None]
    /\ loaded = [g \in Copies |-> FALSE]
    /\ nLoads = [g \in Copies |-> 0]
    /\ w = [g \in Copies |-> None]  \* rolled as it loads
    /\ a = [g \in Copies |-> None]
    /\ frame = [g \in Copies |-> "none"]
    /\ pending = [g \in Copies |-> FALSE]
    /\ watched = [g \in Copies |-> FALSE]

\* Equipment::MayDressRolled (Equipment.cpp 1298-1301): a living copy with its owner's rolled gear, and, before the fix,
\* out of a frame (!InPowerArmor). RolledGear's rule (Make): it is given and taken what its own lists roll; both parts are.
MayDress(g) == known[g] # None /\ (frame[g] = "none" \/ FixFrame)

\* What a dressing makes of the copy (WearRolled; RolledCheck plans the same). Out of a frame: its weapon and its armor.
\* With the fix, in a frame: its weapon only (PlanRolled's wearable: what goes in its hands); its armor is left as it is.
\* Not MayDress: GearPlan's Wear, which only equips what the copy carries, and nothing in a frame (GearPlan.h Equip): the
\* copy carries its own roll, so nothing changes.
DressedW(g) == IF MayDress(g) THEN known[g].w ELSE w[g]
DressedA(g) == IF MayDress(g) /\ frame[g] = "none" THEN known[g].a ELSE a[g]
Differs(g) == MayDress(g) /\ (DressedW(g) # w[g] \/ DressedA(g) # a[g])

\* MirrorFrames::Want, after the dressing (NpcSync.cpp ApplyEquipment 3149-3154, the registration 2645-2649): into a
\* frame copy when the owner's is in one, out of our copy when it is out; a frame of the copy's own game is left alone.
FrameAfter(g, r) ==
    IF r.frame /\ frame[g] = "none" THEN "copy"
    ELSE IF ~r.frame /\ frame[g] = "copy" THEN "none"
    ELSE frame[g]

\* The owner's NPC changes its weapon (draws another it carries, picks one up) or gets into or out of a frame.
OwnerSwap(v) ==
    /\ moves < MaxMoves
    /\ v # ownW
    /\ ownW' = v
    /\ moves' = moves + 1
    /\ UNCHANGED <<ownA, ownIn, sent, net, known, loaded, nLoads, w, a, frame, pending, watched>>

OwnerFrameMove ==
    /\ OwnerFrame
    /\ moves < MaxMoves
    /\ ownIn' = ~ownIn
    /\ moves' = moves + 1
    /\ UNCHANGED <<ownW, ownA, sent, net, known, loaded, nLoads, w, a, frame, pending, watched>>

\* SendOwnedGear (NpcSync.cpp 1165-1222): every second, a report when it differs from the last one sent.
OwnerSend ==
    LET r == Report(ownW, ownA, ownIn) IN
    /\ r # sent
    /\ sent' = r
    /\ net' = [g \in Copies |-> Append(net[g], r)]
    /\ UNCHANGED <<ownW, ownA, ownIn, moves, known, loaded, nLoads, w, a, frame, pending, watched>>

\* The owner's report arrives (ApplyEquipment 3106-3154): kept, and a loaded copy dressed, then put in or out of a frame.
\* The dressing is done now, or (the engine not ready for item work: a new 3D) later through wearLater (WearOrLater
\* 1357-1369), after the frame. Done: watched from then on (DressRolled 1349-1352, only when WearRolled was ready).
Recv(g) ==
    /\ net[g] # << >>
    /\ LET r == Head(net[g]) IN
       /\ net' = [net EXCEPT ![g] = Tail(@)]
       /\ known' = [known EXCEPT ![g] = r]
       /\ IF loaded[g]
             THEN \* the dressing reads the new report: evaluated with known' = r
                  LET may == frame[g] = "none" \/ FixFrame
                      nw == IF may THEN r.w ELSE w[g]
                      na == IF may /\ frame[g] = "none" THEN r.a ELSE a[g]
                  IN \/ /\ w' = [w EXCEPT ![g] = nw]
                        /\ a' = [a EXCEPT ![g] = na]
                        /\ watched' = [watched EXCEPT ![g] = @ \/ may]
                        /\ pending' = [pending EXCEPT ![g] = FALSE]
                        /\ frame' = [frame EXCEPT ![g] = FrameAfter(g, r)]
                     \/ /\ pending' = [pending EXCEPT ![g] = TRUE]
                        /\ frame' = [frame EXCEPT ![g] = FrameAfter(g, r)]
                        /\ UNCHANGED <<w, a, watched>>
             ELSE UNCHANGED <<w, a, frame, pending, watched>>
    /\ UNCHANGED <<ownW, ownA, ownIn, moves, sent, loaded, nLoads>>

\* The copy loads (its cell, or a cell's reset): its own game's roll, and an NPC placed in power armor is in its own
\* frame as it loads, before the mirror registers it. The registration dresses it from the last report (2645-2649).
Load(g) ==
    /\ ~loaded[g]
    /\ nLoads[g] < MaxLoads
    /\ loaded' = [loaded EXCEPT ![g] = TRUE]
    /\ nLoads' = [nLoads EXCEPT ![g] = @ + 1]
    /\ \E vw \in Weapons, va \in Armors, f \in IF CopyFrame THEN {"none", "own"} ELSE {"none"} :
          LET may == known[g] # None /\ (f = "none" \/ FixFrame)
              nw == IF may THEN known[g].w ELSE vw
              na == IF may /\ f = "none" THEN known[g].a ELSE va
              nf == IF known[g] = None THEN f
                    ELSE IF known[g].frame /\ f = "none" THEN "copy" ELSE f
          IN \/ /\ w' = [w EXCEPT ![g] = nw]
                /\ a' = [a EXCEPT ![g] = na]
                /\ watched' = [watched EXCEPT ![g] = may]
                /\ pending' = [pending EXCEPT ![g] = FALSE]
                /\ frame' = [frame EXCEPT ![g] = nf]
             \/ /\ known[g] # None
                /\ w' = [w EXCEPT ![g] = vw]
                /\ a' = [a EXCEPT ![g] = va]
                /\ watched' = [watched EXCEPT ![g] = FALSE]
                /\ pending' = [pending EXCEPT ![g] = TRUE]
                /\ frame' = [frame EXCEPT ![g] = nf]
    /\ UNCHANGED <<ownW, ownA, ownIn, moves, sent, net, known>>

\* Its cell unloads: no longer dressed or looked at (RetryWears 1388-1392, CheckRolled 1431-1434 let it go).
Unload(g) ==
    /\ loaded[g]
    /\ loaded' = [loaded EXCEPT ![g] = FALSE]
    /\ frame' = [frame EXCEPT ![g] = "none"]
    /\ pending' = [pending EXCEPT ![g] = FALSE]
    /\ watched' = [watched EXCEPT ![g] = FALSE]
    /\ UNCHANGED <<ownW, ownA, ownIn, moves, sent, net, known, nLoads, w, a>>

\* A copy in a frame of its own game's gets out (its frame broken, its AI's own exit).
CopyLeavesFrame(g) ==
    /\ loaded[g]
    /\ frame[g] = "own"
    /\ frame' = [frame EXCEPT ![g] = "none"]
    /\ UNCHANGED <<ownW, ownA, ownIn, moves, sent, net, known, loaded, nLoads, w, a, pending, watched>>

\* RetryWears (1371-1402): the waiting dressing, once the engine is ready.
Retry(g) ==
    /\ loaded[g]
    /\ pending[g]
    /\ w' = [w EXCEPT ![g] = DressedW(g)]
    /\ a' = [a EXCEPT ![g] = DressedA(g)]
    /\ watched' = [watched EXCEPT ![g] = @ \/ MayDress(g)]
    /\ pending' = [pending EXCEPT ![g] = FALSE]
    /\ UNCHANGED <<ownW, ownA, ownIn, moves, sent, net, known, loaded, nLoads, frame>>

\* CheckRolled (1408-1470): a watched copy that no longer matches (RolledCheck: nullopt when it may not be dressed) is
\* dressed again through wearLater.
Check(g) ==
    /\ loaded[g]
    /\ watched[g]
    /\ ~pending[g]
    /\ Differs(g)
    /\ pending' = [pending EXCEPT ![g] = TRUE]
    /\ UNCHANGED <<ownW, ownA, ownIn, moves, sent, net, known, loaded, nLoads, w, a, frame, watched>>

Next ==
    \/ \E v \in Weapons : OwnerSwap(v)
    \/ OwnerFrameMove
    \/ OwnerSend
    \/ \E g \in Copies : Recv(g) \/ Load(g) \/ Unload(g) \/ CopyLeavesFrame(g) \/ Retry(g) \/ Check(g)

Spec == Init /\ [][Next]_vars

\* At rest: every report sent and taken, every copy loaded and its dressing done, and none a look would dress again.
AtRest ==
    /\ sent = Report(ownW, ownA, ownIn)
    /\ \A g \in Copies :
          /\ net[g] = << >>
          /\ loaded[g]
          /\ ~pending[g]
          /\ ~(watched[g] /\ Differs(g))

\* At rest every copy holds the owner's weapon, and one out of a frame carries the owner's armor.
SameAtRest ==
    AtRest => \A g \in Copies : w[g] = ownW /\ (frame[g] = "none" => a[g] = ownA)

Symmetry == Permutations(Copies) \cup Permutations(Weapons) \cup Permutations(Armors)
==============================================================================
