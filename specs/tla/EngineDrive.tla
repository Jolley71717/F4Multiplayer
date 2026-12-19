----------------------------- MODULE EngineDrive -----------------------------
(***************************************************************************)
(* One stand-in the engine's own movement step moves (puppetdrive move on: *)
(* src/game/EngineDrive.h, Puppets::MoveStepHook), frame by frame, its     *)
(* friend running along their path at a steady V the whole time. Each      *)
(* frame (Frame), in the game's order for the actor:                       *)
(*                                                                         *)
(*  0. the graph's own updates over the frame's time: a stop it took plays *)
(*     out, then it stands;                                                *)
(*  1. the frame's dt: a normal frame, or a hitch of h ticks; where the    *)
(*     movement step finds the body: behind its path by what the last step *)
(*     left (rest), plus the path's run over a hitch (V h), plus a unit of *)
(*     noise either way, or anywhere after a push (a wall, a teleport:     *)
(*     Pushes); and whether its body is new (a rebuilt 3D: Freshes);       *)
(*  2. the movement step (Puppets::MoveStepHook, ahead of +C66910, ID      *)
(*     2229759): EngineDrive::Arrival, then EngineDrive::Plan, decide a    *)
(*     snap or a step (Rule). A snap puts the body on its path as the mode *)
(*     off does: Actor::SetPosition(pos, true) (+C60B50, ID 2229706), then *)
(*     the controller's step cache cleared (+1894D10, ID 2278188). A step  *)
(*     moves it by the path's velocity times dt plus a capped catch-up;    *)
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
(* "moveStart" taken again.                                                *)
(*                                                                         *)
(* The graph: "loco" (a locomotion state), "stopping" (a stop it took,     *)
(* playing out: it refuses "moveStart", MoveSync.h), "idle" (standing: it  *)
(* takes "moveStart" and refuses "moveStop"). The start the engine queues  *)
(* as the speed comes back up, the frame after a dip, falls in the stop    *)
(* and is refused.                                                         *)
(*                                                                         *)
(* Rules. "today": the shipped EngineDrive.h on feat/standin-engine-move:  *)
(* Arrival snaps a new body (kFresh) whatever its offset and a body        *)
(* further off than jump (kJump); Plan's dt > maxFrame check (line 189,    *)
(* kStall) comes before its offset checks, which judge the raw offset.     *)
(* "pr973": EngineDrive.h on fix/standin-fade-out (PR 973) at 274677f566:  *)
(* Arrival judges the raw offset (kJump past jump, kFresh for a new body   *)
(* past jump or the snap distances); Plan clamps a stall's dt to maxFrame  *)
(* and snaps no more for it, and judges far off by the offset the path's   *)
(* velocity over the gap (at most hitchLead) does not account for; every   *)
(* snap of these kinds waits SNAP_GAP after the last. "ideal": an          *)
(* idealised rule, no code's: every check judges the offset the path's run *)
(* over the gap does not account for, no stall snap, and a hitch's step is *)
(* the velocity times the whole dt.                                        *)
(*                                                                         *)
(* Properties. NoSnapInReach (invariant): a body within snapXY across and  *)
(* snapZ up or down, once its path's run over the frame's gap is taken     *)
(* off, is never snapped, whatever dt. NoHitchSnap (invariant): a hitch    *)
(* alone never snaps a tracking body: Tracking is in reach, or out of      *)
(* reach only by a hitch's lag from a tracking frame with no push since.   *)
(* NoSnapBurst (invariant): no two snaps of a tracking body within         *)
(* BurstGap frames. LocoHeld (temporal, the frames weakly fair): a body    *)
(* tracking from some frame on has its graph in locomotion from some frame *)
(* on: no endless snap -> stop -> refused start -> resync loop. Under      *)
(* "ideal" a tracking body is never snapped, so LocoHeld holds there by    *)
(* construction: what the model checks is that nothing else keeps the      *)
(* graph out.                                                              *)
(*                                                                         *)
(* Units. Distance: one is 16 u (snapXY 128 = 8, snapZ 160 = 10, jump 256  *)
(* = 16). Ticks of dt: one is 1/25 s (maxFrame 0.25 s ~ 6, hitchLead 1 s = *)
(* 25), V 400 u/s = 1 unit a tick; a normal frame's own run (6 u) rounds   *)
(* to nothing and its catch-up to one unit; a hitch's capped catch-up      *)
(* (catchUpMax times maxFrame, 60 u) to CatchHitch = 3, rounded down, so   *)
(* the model errs toward the leftover. The timers count frames, a hitch    *)
(* counting HitchFrames of them. Nothing here is the game's code: each     *)
(* +RVA and ID says where a fact was read.                                 *)
(***************************************************************************)
EXTENDS Naturals

CONSTANTS
    Rule,         \* "today" (the shipped rule), "pr973" (fix/standin-fade-out) or "ideal" (idealised)
    Hitches,      \* the hitch lengths a frame may have, in ticks (each over MaxFrame); {}: none
    HitchSpacing, \* at least this many normal frames between two hitches (0: any frame may be one)
    Pushes,       \* TRUE: something may put the body anywhere off its path (a wall, a teleport, a travel)
    Freshes,      \* TRUE: the body may be new (its 3D rebuilt, a new character controller)
    V,            \* the path's speed, units a tick
    MaxFrame,     \* Tuning::maxFrame in ticks
    HitchLead,    \* Tuning::hitchLead in ticks (pr973)
    CatchHitch,   \* the most a step over MaxFrame catches up beyond the velocity's run (catchUpMax times maxFrame)
    SnapXY,       \* Tuning::snapXY: further off across the ground than this, Plan snaps (kFar)
    SnapZ,        \* Tuning::snapZ: further off up or down than this, Plan snaps (kFarUp)
    Jump,         \* Tuning::jump: further off than this either way, Arrival snaps (kJump)
    MaxOff,       \* the farthest a body is found off its path, either way (> Jump)
    SnapGap,      \* EngineDrive::SNAP_GAP in frames (pr973)
    HitchFrames,  \* how many frames' time a hitch is, for the timers
    Resync,       \* MoveSync::RESYNC in frames: how often "moveStart" is told again
    StopFrames,   \* frames a stop the graph took plays out before it stands
    BurstGap      \* NoSnapBurst's N

ASSUME Rule \in {"today", "pr973", "ideal"}
ASSUME Hitches \subseteq Nat /\ \A h \in Hitches : h > MaxFrame
ASSUME HitchSpacing \in Nat /\ Pushes \in BOOLEAN /\ Freshes \in BOOLEAN
ASSUME V \in Nat /\ MaxFrame \in Nat /\ HitchLead \in Nat /\ CatchHitch \in Nat
ASSUME SnapXY \in Nat /\ SnapZ \in Nat /\ Jump \in Nat /\ SnapXY < Jump /\ SnapZ < Jump /\ MaxOff > Jump
ASSUME SnapGap \in Nat /\ HitchFrames \in Nat \ {0} /\ Resync \in Nat \ {0} /\ StopFrames \in Nat \ {0} /\ BurstGap \in Nat \ {0}

VARIABLES
    hitch,      \* the frame's hitch in ticks (0: a normal frame)
    calm,       \* normal frames since the last hitch, capped at HitchSpacing
    pushed,     \* the frame's body was pushed (Pushes)
    fresh,      \* the frame's body was new (Freshes)
    offXY,      \* how far behind its path the movement step found the body, across the ground
    offZ,       \* ... and up or down
    beyondXY,   \* offXY less the path's run over the frame's gap (at most HitchLead): what that run doesn't account for
    restXY,     \* what the frame's step left of offXY (0 after a snap)
    restZ,      \* ... of offZ
    snap,       \* the frame's snap: "none", "stall", "far", "farUp", "jump", "fresh"
    snapAge,    \* frames since the last snap, capped at SnapGap (pr973's MaySnap)
    tracked,    \* the body tracks its path this frame (Tracking, below)
    gap,        \* frames from the last snap of a tracking body to this frame's snap (BurstGap + 1: none to count)
    since,      \* frames since the last snap of a tracking body, capped at BurstGap + 1
    told,       \* MoveSync's moving: what our update last told the graph
    resyncIn,   \* frames until MoveSync's next resync is due (0: due)
    speedLow,   \* the Speed channel's last value is under its threshold (+DF3710's param_1[0])
    acted,      \* this frame's tell: "resent" (our resync's moveStart taken), else the queued action performed ("stop",
                \* "start") or refused ("stopRefused", "startRefused"), or "none"
    graph,      \* "loco", "stopping", "idle"
    stopLeft    \* frames left of the stop the graph is playing out

vars == << hitch, calm, pushed, fresh, offXY, offZ, beyondXY, restXY, restZ, snap, snapAge, tracked, gap, since, told,
           resyncIn, speedLow, acted, graph, stopLeft >>

Offs == 0..MaxOff
Snaps == {"none", "stall", "far", "farUp", "jump", "fresh"}
Graphs == {"loco", "stopping", "idle"}

Min(a, b) == IF a < b THEN a ELSE b
Max(a, b) == IF a > b THEN a ELSE b
Dist(a, b) == IF a > b THEN a - b ELSE b - a
Cap(v) == Min(MaxOff, v)

\* Within the snap distances, the path's run over the gap taken off: what NoSnapInReach calls in reach.
InReach(bxy, z) == bxy <= SnapXY /\ z <= SnapZ

\* The path's run over a frame's gap the far checks take off (pr973's lead: the velocity times the gap, at most
\* hitchLead), and what is left: EngineDrive.h (fix/standin-fade-out) Plan's farXY = min(error, |off - lead|).
Lead(h) == V * Min(h, HitchLead)
Beyond(x, h) == Min(x, Dist(x, Lead(h)))

\* The snap, Arrival then Plan, by Rule. x, z: the offset found; b: Beyond(x, h); h: the hitch (0: none); new: a new
\* body; mayWait: pr973's MaySnap says wait (a snap less than SNAP_GAP ago).
Decide(x, z, b, h, new, mayWait) ==
    CASE Rule = "today" ->
            \* EngineDrive.h (feat/standin-engine-move) Arrival:136, Plan:179; the stall check at line 189.
            IF new THEN "fresh"
            ELSE IF x > Jump \/ z > Jump THEN "jump"
            ELSE IF h > MaxFrame THEN "stall"
            ELSE IF x > SnapXY THEN "far"
            ELSE IF z > SnapZ THEN "farUp"
            ELSE "none"
      [] Rule = "pr973" ->
            \* EngineDrive.h (fix/standin-fade-out at 274677f566) Arrival:146 on the raw offset; Waits/MaySnap:170 for
            \* every kind here (kSpace, which never waits, is left out); Plan:206 with a_maySnap, the stall clamped.
            LET arr == IF x > Jump \/ z > Jump THEN (IF new THEN "fresh" ELSE "jump")
                       ELSE IF new /\ (x > SnapXY \/ z > SnapZ) THEN "fresh"
                       ELSE "none"
            IN  IF mayWait THEN "none"
                ELSE IF arr # "none" THEN arr
                ELSE IF b > SnapXY THEN "far"
                ELSE IF z > SnapZ THEN "farUp"
                ELSE "none"
      [] OTHER ->
            \* The idealised rule: every check on what the path's run over the gap doesn't account for.
            IF b > Jump \/ z > Jump THEN (IF new THEN "fresh" ELSE "jump")
            ELSE IF new /\ (b > SnapXY \/ z > SnapZ) THEN "fresh"
            ELSE IF b > SnapXY THEN "far"
            ELSE IF z > SnapZ THEN "farUp"
            ELSE "none"

\* How far a step with no snap brings the body up toward its path, beyond the frame's own run: a normal frame catches up
\* a unit; a hitch's step is the velocity times its dt, clamped to MaxFrame (pr973; today's snaps instead) or the whole
\* dt (ideal), plus CatchHitch.
Stepped(h) ==
    IF h = 0 THEN 1
    ELSE IF Rule = "ideal" THEN V * h + CatchHitch
    ELSE V * Min(h, MaxFrame) + CatchHitch

\* What a graph does with "moveStart" (ours, or the engine's ActionMoveStart 0x5E): only a standing graph takes it.
TakesStart(g) == g = "idle"
\* ... with "moveStop" (ours, or ActionMoveStop 0x5F): only a locomotion state takes it (MoveSync.h's header).
TakesStop(g) == g = "loco"

TypeOK ==
    /\ hitch \in {0} \cup Hitches /\ calm \in 0..HitchSpacing
    /\ pushed \in BOOLEAN /\ fresh \in BOOLEAN
    /\ offXY \in Offs /\ offZ \in Offs /\ beyondXY \in Offs /\ restXY \in Offs /\ restZ \in Offs
    /\ snap \in Snaps /\ snapAge \in 0..SnapGap
    /\ tracked \in BOOLEAN
    /\ gap \in 1..(BurstGap + 1) /\ since \in 0..(BurstGap + 1)
    /\ told \in BOOLEAN /\ resyncIn \in 0..Resync /\ speedLow \in BOOLEAN
    /\ acted \in {"none", "resent", "stop", "start", "stopRefused", "startRefused"}
    /\ graph \in Graphs /\ stopLeft \in 0..StopFrames

\* Its friend has just set off: the stand-in stands on its path, nothing told yet, the channel last read standing.
Init ==
    /\ hitch = 0 /\ calm = HitchSpacing /\ pushed = FALSE /\ fresh = FALSE
    /\ offXY = 0 /\ offZ = 0 /\ beyondXY = 0 /\ restXY = 0 /\ restZ = 0
    /\ snap = "none" /\ snapAge = SnapGap
    /\ tracked = TRUE
    /\ gap = BurstGap + 1 /\ since = BurstGap + 1
    /\ told = FALSE /\ resyncIn = 0 /\ speedLow = TRUE
    /\ acted = "none" /\ graph = "idle" /\ stopLeft = 0

\* One frame, in the order the game runs it for the actor. h: the hitch (0: none); push, new: a push, a new body;
\* x, z: where the movement step finds the body; dip: on a snap's frame, whether the speed the poll reads falls under its
\* threshold (the header: "Why the graph can leave locomotion on a snap").
Frame ==
    \E h \in {0} \cup (IF calm >= HitchSpacing THEN Hitches ELSE {}),
       push \in (IF Pushes THEN BOOLEAN ELSE {FALSE}),
       new \in (IF Freshes THEN BOOLEAN ELSE {FALSE}) :
    \E x \in (IF push THEN {Cap(Lead(h) + t) : t \in {0, SnapXY + 1, Jump + 1}} ELSE {Cap(Max(0, restXY + V * h + n - 1)) : n \in 0..2}),
       z \in (IF push THEN {0, SnapZ + 1, Jump + 1} ELSE {Cap(Max(0, restZ + n - 1)) : n \in 0..2}),
       dip \in BOOLEAN :
        LET elapsed == IF h > 0 THEN HitchFrames ELSE 1
            \* 0. The graph's own updates over the frame's time.
            stop0   == IF graph = "stopping" /\ stopLeft > elapsed THEN stopLeft - elapsed ELSE 0
            g0      == IF graph = "stopping" /\ stop0 = 0 THEN "idle" ELSE graph
            \* 1-2. The movement step: the snap, or the step.
            b       == Beyond(x, h)
            age     == Min(snapAge + elapsed, SnapGap)
            s       == Decide(x, z, b, h, new, Rule = "pr973" /\ age < SnapGap)
            snapped == s # "none"
            low     == snapped /\ dip
            \* Tracking: in reach, or out of it only by a hitch's lag from a tracking frame, nothing pushed since.
            track   == InReach(b, z) \/ (~push /\ tracked)
            \* 3. MoveSync::Drive (MoveSync.h:93), the friend's speed over START all along. Not told yet: a start; refused
            \* with the resync due, a stop then a start (a graph that walks already takes the stop). Told: every RESYNC,
            \* "moveStart" (kStillMoving) again, which only a graph out of step with us (standing) takes.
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
        /\ hitch' = h
        /\ calm' = IF h > 0 THEN 0 ELSE Min(calm + 1, HitchSpacing)
        /\ pushed' = push /\ fresh' = new
        /\ offXY' = x /\ offZ' = z /\ beyondXY' = b
        /\ restXY' = IF snapped THEN 0 ELSE Max(0, x - Stepped(h))
        /\ restZ' = IF snapped THEN 0 ELSE Max(0, z - 1)
        /\ snap' = s
        /\ snapAge' = IF snapped THEN 0 ELSE age
        /\ tracked' = track
        /\ gap' = IF snapped /\ track THEN Min(since + 1, BurstGap + 1) ELSE BurstGap + 1
        /\ since' = IF snapped /\ track THEN 0 ELSE Min(since + 1, BurstGap + 1)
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
\* (1) A body within the snap distances (the path's run over the gap taken off) is never snapped, whatever dt.
NoSnapInReach == snap # "none" => ~InReach(beyondXY, offZ)

\* (1') A hitch alone never snaps a tracking body.
NoHitchSnap == snap # "none" => ~tracked

\* (3) No two snaps of a tracking body within BurstGap frames.
NoSnapBurst == (snap # "none" /\ tracked) => gap > BurstGap

\* (2) A body that tracks its path from some frame on holds a locomotion state from some frame on.
LocoHeld == (<>[]tracked) => <>[](graph = "loco")
=============================================================================
