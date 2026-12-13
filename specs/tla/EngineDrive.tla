----------------------------- MODULE EngineDrive -----------------------------
(***************************************************************************)
(* One stand-in the engine's own movement step moves (puppetdrive move on: *)
(* src/game/EngineDrive.h, Puppets::MoveStepHook), frame by frame, its     *)
(* friend moving along their path the whole time. Each frame (Frame), in   *)
(* the game's order for the actor:                                         *)
(*                                                                         *)
(*  0. the graph's own updates over the frame's time: a stop it took plays *)
(*     out, then it stands;                                                *)
(*  1. the frame's dt, at most Tuning::maxFrame or longer (a hitch), and   *)
(*     where the movement step finds the body: off its path by some        *)
(*     distance across the ground and up or down (Found);                  *)
(*  2. the movement step (Puppets::MoveStepHook, ahead of +C66910, ID      *)
(*     2229759): EngineDrive::Arrival, then EngineDrive::Plan, decide a    *)
(*     snap or a step. A snap puts the body on its path as the mode off    *)
(*     does: Actor::SetPosition(pos, true) (+C60B50, ID 2229706), then the *)
(*     controller's step cache cleared (+1894D10, ID 2278188);             *)
(*  3. our update's DriveAnimation (MoveSync::Drive): a start while the    *)
(*     graph has not been told it moves, and every RESYNC "moveStart"      *)
(*     again, which only a standing graph takes (the log's "graph was out  *)
(*     of step with its owner's copy (moving=1); sent moveStart again");   *)
(*  4. the animation update: the Speed channel's poll (+DF3710, ID         *)
(*     2235182) reads the process's desired speed (Actor_GetDesiredSpeed   *)
(*     +CA69A0, ID 2230410 -> +D35500, ID 2232364: MiddleHighProcessData   *)
(*     +0x428) and queues the engine's ActionMoveStop (0x5F) as it falls   *)
(*     under its threshold (DAT_1429294bc) and ActionMoveStart (0x5E) as   *)
(*     it rises over it (+CFE9D0); the actor's post-channel functor        *)
(*     (Actor+0x168 slot 1, +CB3080 -> +CFEAA0) performs them.             *)
(*                                                                         *)
(* What a snap does to the body, read in the game's code. +C60B50 with its *)
(* second argument true: TESObjectREFR::SetLocationOnReference, then for   *)
(* the character controller (+D347C0): +1894C50 (ID 2278185) warps it      *)
(* (slot 0x34, SetPositionImpl), slot 0x3A (SetLinearVelocityImpl) gives   *)
(* it a zero velocity, +18806D0 (ID 2277935) a zero angular velocity, its  *)
(* flags (+0x300) lose 0x80 (the bit the move-finish sink +CAC7D0, ID      *)
(* 2230474, reads for a hard landing) and fallStartHeight (+0x328) goes to *)
(* 0. +1894D10 releases its supportBody (+0x390), bumpedBody (+0x3A0) and  *)
(* bumpedCharCollisionObject (+0x3A8) and calls slot 0x36                  *)
(* (ClearPreviousStepCachedDataImpl). So its next physics step starts at   *)
(* rest with no support it knows of, and the snap's frame makes no         *)
(* movement call of ours (Puppets: engineAsk with move false).             *)
(*                                                                         *)
(* Why the graph can leave locomotion on a snap. The movement step writes  *)
(* its movement controller's own speed into the desired speed (+C66910 ->  *)
(* +D35520, ID 2232365) before the movement call whose GiveLegs puts ours  *)
(* back; the move-finish sink performs an action of its own for a          *)
(* controller in the air (state 1 or 2) with inAirPreMove (+0x442) set and *)
(* falling. Which of these took each graph out in the live game is not     *)
(* read to the end here, so the model lets a snap's frame, and only a      *)
(* snap's, dip the speed the poll reads under its threshold, or not (dip,  *)
(* chosen freely at each snap). That is what the game of 2026-12-12        *)
(* showed: some 1200 snaps in 55 minutes, the graph out of locomotion      *)
(* after them, the body gliding with its legs still, and the resync's      *)
(* "moveStart" taken again. A frame with no snap keeps the speed: the step *)
(* is the path's velocity times dt plus a capped catch-up (Plan), whatever *)
(* dt is.                                                                  *)
(*                                                                         *)
(* The graph: "loco" (a locomotion state), "stopping" (a stop it took,     *)
(* playing out: it refuses "moveStart", MoveSync.h), "idle" (standing: it  *)
(* takes "moveStart" and refuses "moveStop"). The start the engine queues  *)
(* as the speed comes back up, the frame after a dip, falls in the stop    *)
(* and is refused.                                                         *)
(*                                                                         *)
(* Rule "today": Plan's dt > maxFrame check comes first                    *)
(* (EngineDrive.h:189, Snap::kStall), so every hitch snaps the body        *)
(* however near its path it is. Rule "fixed": a long frame snaps only past *)
(* the snap distances (the fix on fix/standin-fade-out).                   *)
(*                                                                         *)
(* Properties: NoSnapInReach (invariant): a body within snapXY across and  *)
(* snapZ up or down is never snapped, whatever the frame's dt. NoSnapBurst *)
(* (invariant): no two snaps of a tracking body within SnapGap frames.     *)
(* LocoHeld (temporal, the frames weakly fair): a body that tracks its     *)
(* path from some frame on (stays within the snap distances) has its graph *)
(* in locomotion from some frame on: no endless snap -> stop -> refused    *)
(* start -> resync loop.                                                   *)
(*                                                                         *)
(* Distances are in abstract units (one is 32 u with the defaults: snapXY  *)
(* 128 = 4, snapZ 160 = 5, jump 256 = 8). Time is in frames, a hitch       *)
(* counting HitchFrames of them for the timers. Nothing here is the game's *)
(* code: each +RVA and ID says where a fact was read.                      *)
(***************************************************************************)
EXTENDS Naturals

CONSTANTS
    Rule,         \* "today" (the shipped Plan) or "fixed"
    Hitches,      \* TRUE: a frame may be longer than maxFrame (a game hitch, a loading stall)
    HitchSpacing, \* at least this many frames of maxFrame or less between two hitches (0: any frame may be one)
    SnapXY,       \* Tuning::snapXY: further off across the ground than this, Plan snaps (kFar)
    SnapZ,        \* Tuning::snapZ: further off up or down than this, Plan snaps (kFarUp)
    Jump,         \* Tuning::jump: further off than this either way, Arrival snaps (kJump)
    MaxOff,       \* the farthest a body is found off its path, either way (> Jump, so a jump can happen)
    HitchFrames,  \* how many frames' time a hitch is, for the timers (> maxFrame: more than one RESYNC's half)
    Resync,       \* MoveSync::RESYNC in frames: how often "moveStart" is told again
    StopFrames,   \* frames a stop the graph took plays out before it stands
    SnapGap       \* NoSnapBurst's N

ASSUME Rule \in {"today", "fixed"}
ASSUME Hitches \in BOOLEAN /\ HitchSpacing \in Nat
ASSUME SnapXY \in Nat /\ SnapZ \in Nat /\ Jump \in Nat /\ SnapXY < Jump /\ SnapZ < Jump /\ MaxOff > Jump
ASSUME HitchFrames \in Nat \ {0} /\ Resync \in Nat \ {0} /\ StopFrames \in Nat \ {0} /\ SnapGap \in Nat \ {0}

VARIABLES
    offXY,      \* how far the body was off its path across the ground as the frame's movement step found it
    offZ,       \* ... and up or down
    long,       \* the frame's dt was over maxFrame
    calm,       \* frames of maxFrame or less since the last hitch, capped at HitchSpacing
    snap,       \* the frame's snap (Arrival, then Plan): "none", "stall", "far", "farUp", "jump"
    gap,        \* frames from the last snap of a tracking body to this frame's snap (SnapGap + 1: none to count)
    since,      \* frames since the last snap of a tracking body, capped at SnapGap + 1
    told,       \* MoveSync's moving: what our update last told the graph (and takes it to do)
    resyncIn,   \* frames until MoveSync's next resync is due (0: due)
    speedLow,   \* the Speed channel's last value is under its threshold (+DF3710's param_1[0])
    acted,      \* this frame's tell: "resent" (our resync's moveStart taken), else the queued action performed ("stop",
                \* "start") or refused ("stopRefused", "startRefused"), or "none"
    graph,      \* "loco", "stopping", "idle"
    stopLeft    \* frames left of the stop the graph is playing out

vars == << offXY, offZ, long, calm, snap, gap, since, told, resyncIn, speedLow, acted, graph, stopLeft >>

Offs == 0..MaxOff
Snaps == {"none", "stall", "far", "farUp", "jump"}
Graphs == {"loco", "stopping", "idle"}

\* Within the snap distances: the body tracks its path.
InReach(x, z) == x <= SnapXY /\ z <= SnapZ
Tracking == InReach(offXY, offZ)

\* EngineDrive::Arrival (EngineDrive.h:136): further off than Tuning::jump either way is a jump. (Another space and a new
\* body, kSpace and kFresh, come with a travel or a rebuilt 3D: left out, they are not frame-time.)
Arrival(x, z) == IF x > Jump \/ z > Jump THEN "jump" ELSE "none"

\* EngineDrive::Plan (EngineDrive.h:179). Today the stall check (line 189) is ahead of the offset checks; fixed, a long
\* frame is a step like any other (its velocity times dt plus the capped catch-up) unless the offset is past a snap distance.
Plan(x, z, isLong) ==
    IF Rule = "today" /\ isLong THEN "stall"
    ELSE IF x > SnapXY THEN "far"
    ELSE IF z > SnapZ THEN "farUp"
    ELSE "none"

Decide(x, z, isLong) == IF Arrival(x, z) # "none" THEN Arrival(x, z) ELSE Plan(x, z, isLong)

\* What a graph does with "moveStart" (ours, or the engine's ActionMoveStart 0x5E): only a standing graph takes it.
TakesStart(g) == g = "idle"
\* ... with "moveStop" (ours, or ActionMoveStop 0x5F): only a locomotion state takes it (MoveSync.h's header).
TakesStop(g) == g = "loco"

Min(a, b) == IF a < b THEN a ELSE b

TypeOK ==
    /\ offXY \in Offs /\ offZ \in Offs
    /\ long \in BOOLEAN
    /\ calm \in 0..HitchSpacing
    /\ snap \in Snaps
    /\ gap \in 1..(SnapGap + 1) /\ since \in 0..(SnapGap + 1)
    /\ told \in BOOLEAN
    /\ resyncIn \in 0..Resync
    /\ speedLow \in BOOLEAN
    /\ acted \in {"none", "resent", "stop", "start", "stopRefused", "startRefused"}
    /\ graph \in Graphs
    /\ stopLeft \in 0..StopFrames

\* Its friend has just set off: the stand-in stands, on its path, nothing told yet, the channel last read standing.
Init ==
    /\ offXY = 0 /\ offZ = 0
    /\ long = FALSE
    /\ calm = HitchSpacing
    /\ snap = "none"
    /\ gap = SnapGap + 1 /\ since = SnapGap + 1
    /\ told = FALSE
    /\ resyncIn = 0
    /\ speedLow = TRUE
    /\ acted = "none"
    /\ graph = "idle"
    /\ stopLeft = 0

\* Where the movement step can find the body this frame, from where the last left it (on its path, 0, after a snap):
\* the path and the body move on together, so the offset changes by at most one unit a frame, or by HitchFrames over a
\* hitch (the path moved on for that long; the body's step, the velocity times dt, catches most of it up); or a
\* teleport or travel of its friend's puts it past Tuning::jump at once (MaxOff).
Found(prev, wasPlaced, isLong) ==
    LET from  == IF wasPlaced THEN 0 ELSE prev
        reach == IF isLong THEN HitchFrames ELSE 1
    IN  {v \in Offs : v + reach >= from /\ v <= from + reach} \cup {MaxOff}

\* One frame, in the order the game runs it for the actor. isLong: dt > maxFrame; x, z: where the movement step finds
\* the body; dip: on a snap's frame, whether the speed the poll reads falls under its threshold (the header: "Why the
\* graph can leave locomotion on a snap").
Frame ==
    \E isLong \in (IF Hitches /\ calm >= HitchSpacing THEN BOOLEAN ELSE {FALSE}) :
    \E x \in Found(offXY, snap # "none", isLong), z \in Found(offZ, snap # "none", isLong), dip \in BOOLEAN :
        LET elapsed == IF isLong THEN HitchFrames ELSE 1
            \* 0. The graph's own updates over the frame's time: a stop it took plays out, then it stands.
            stop0   == IF graph = "stopping" /\ stopLeft > elapsed THEN stopLeft - elapsed ELSE 0
            g0      == IF graph = "stopping" /\ stop0 = 0 THEN "idle" ELSE graph
            \* 1-2. The movement step (Puppets::MoveStepHook): Arrival, then Plan. A snap's effect on the body (placed,
            \* the controller at rest and its step cache cleared) shows here only as the dip, and as the next frame's
            \* offsets counted from its path (Found).
            s       == Decide(x, z, isLong)
            snapped == s # "none"
            low     == snapped /\ dip
            \* 3. MoveSync::Drive (MoveSync.h:93), the friend's speed over START all along. Not told yet: a start; refused
            \* with the resync due, a stop then a start (a graph that walks already takes the stop). Told: every RESYNC,
            \* "moveStart" (kStillMoving) again, which only a graph out of step with us (standing) takes: the log's
            \* "graph was out of step with its owner's copy (moving=1); sent moveStart again" (Puppets.cpp:971).
            left    == IF resyncIn > elapsed THEN resyncIn - elapsed ELSE 0
            due     == left = 0
            setOff  == ~told /\ (TakesStart(g0) \/ (due /\ TakesStop(g0)))
            resent  == told /\ due /\ TakesStart(g0)
            g1      == IF setOff \/ resent THEN "loco" ELSE g0
            told1   == told \/ setOff
            \* 4. The Speed poll (+DF3710): under its threshold from over it queues ActionMoveStop (0x5F), over it from
            \* under ActionMoveStart (0x5E); the post-channel functor performs it on the graph step 3 left.
            queued  == IF low /\ ~speedLow THEN "stop" ELSE IF ~low /\ speedLow THEN "start" ELSE "none"
            g2      == CASE queued = "stop" /\ TakesStop(g1)   -> "stopping"
                         [] queued = "start" /\ TakesStart(g1) -> "loco"
                         [] OTHER                              -> g1
        IN
        /\ offXY' = x /\ offZ' = z
        /\ long' = isLong
        /\ calm' = IF isLong THEN 0 ELSE Min(calm + 1, HitchSpacing)
        /\ snap' = s
        /\ gap' = IF snapped /\ InReach(x, z) THEN Min(since + 1, SnapGap + 1) ELSE SnapGap + 1
        /\ since' = IF snapped /\ InReach(x, z) THEN 0 ELSE Min(since + 1, SnapGap + 1)
        /\ told' = told1
        /\ resyncIn' = IF due \/ told1 # told THEN Resync ELSE left
        /\ speedLow' = low
        /\ acted' = CASE resent                -> "resent"
                      [] queued = "none"       -> "none"
                      [] g2 # g1               -> queued
                      [] queued = "stop"       -> "stopRefused"
                      [] OTHER                 -> "startRefused"
        /\ graph' = g2
        /\ stopLeft' = IF g2 = "stopping" /\ g1 # "stopping" THEN StopFrames ELSE stop0

Next == Frame

Spec == Init /\ [][Next]_vars /\ WF_vars(Next)

-----------------------------------------------------------------------------
\* (1) A body within the snap distances is never snapped, whatever the frame's dt.
NoSnapInReach == snap # "none" => ~Tracking

\* (3) No two snaps of a tracking body within SnapGap frames.
NoSnapBurst == (snap # "none" /\ Tracking) => gap > SnapGap

\* (2) A body that tracks its path from some frame on holds a locomotion state from some frame on.
LocoHeld == (<>[]Tracking) => <>[](graph = "loco")
=============================================================================
