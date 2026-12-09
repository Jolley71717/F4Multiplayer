----------------------------- MODULE WeaponFire -----------------------------
(***************************************************************************)
(* A friend's shot replayed on the watcher's game, and what becomes of the  *)
(* stand-in's own fire (src/game/WeaponFire.cpp PlayShot, ShotReplayOf,    *)
(* ArmReplayedFire, ForgetReplayedFire, HoldsReplayedFire; AttackKind.h     *)
(* ShotReplay, HoldsOwnFire; InertShots.cpp's Projectile::Launch hook;      *)
(* docs/DESIGN.md "Weapon fire").                                           *)
(*                                                                          *)
(* A shot arrives and is replayed: the replay decides what the actor's own  *)
(* fire comes to (held, launched inert, or the engine's as before), arms    *)
(* the hold for a held one or forgets it for any other, then asks the graph *)
(* for "attackStart", which it may take or refuse. A taken attack makes the *)
(* actor's graph send its own "WeaponFire" (one, or two for a burst) a      *)
(* little later, on the animation threads. That fire is kept from the      *)
(* engine when the actor's hold is armed and its replay is no older than    *)
(* HOLD_FIRE_FOR (1.5 s). A fire that is not held makes the engine launch   *)
(* the actor's gun's projectile, which the hook swaps for an inert copy (a  *)
(* stand-in's plain bullet or beam, anyone's shot that goes off), or, with  *)
(* no copy to be had, launches neutral (the engine's record, blast and      *)
(* damage taken off), or leaves as the engine's own.                        *)
(*                                                                          *)
(* The actors are friends' stand-ins and copies of NPCs other games run     *)
(* (both puppets, one hold map, one hook). Time is in ticks of HOLD_FIRE_FOR.*)
(* README.md maps every variable and action to the code (file:line).        *)
(***************************************************************************)
EXTENDS Naturals, Sequences, FiniteSets, TLC

CONSTANTS
    StandIns,      \* friends' stand-ins (model values)
    Copies,        \* copies of NPCs another game runs (model values)
    StandInGuns,   \* the guns a stand-in may hold, by what they fire (Records below)
    CopyGuns,      \* ... and a copy
    HookAt,        \* InertShots::Installed in this run: a subset of BOOLEAN, one picked at start
    RoomAt,        \* an inert copy of the record can be had (copy room, the live list): a subset of BOOLEAN
    TrailsAt,      \* bFriendShotTrails at start: a subset of BOOLEAN
    Toggle,        \* TRUE: `trails on|off` can be toggled mid-run (mid-burst)
    Equips,        \* TRUE: an actor's gun can change mid-run
    Late,          \* TRUE: a taken attack's "WeaponFire" can come later than HOLD_FIRE_FOR after its replay
    MaxShots,      \* replays in a run
    MaxFires,      \* "WeaponFire"s one taken attack can send (2: a two-round burst)
    MaxTime,       \* ticks in a run
    Fixes          \* suggested fixes (README): a subset of {"sticky", "passneutral"}; {} is the code

Actors == StandIns \cup Copies

\* What a gun fires (its projectile record, BGSProjectile flags):
\*   "plain"     a bullet or a beam, not hitscan, no explosion (every game gun's; AttackKind::IsPlainTrail)
\*   "plainEnch" the same, from a gun with an enchantment that lands on a hit (AttackKind::EnchantmentOnHit)
\*   "hitscan"   a bullet or a beam with the hitscan flag (none of the game's own; a mod's)
\*   "blast"     one that goes off (a missile, a shell, an explosive round: InertShot::GoesOff)
\*   "stream"    neither flies straight nor goes off (a flamer, a cryolator, a harpoon)
Records == {"plain", "plainEnch", "hitscan", "blast", "stream"}
Bullets == {"plain", "plainEnch", "hitscan"}

HOLD == 1        \* HOLD_FIRE_FOR, in ticks
NoArm == 99      \* the actor has no entry in fireReplays

VARIABLES
    hook,      \* InertShots::Installed (set once at start)
    room,      \* an inert copy of the actor's record can be had (set once at start)
    trails,    \* shotTrailsOn (bFriendShotTrails, dev `trails`)
    now,       \* the time, in ticks
    gun,       \* gun[a]: what a's gun fires (Records)
    drawn,     \* drawn[a]: a's gun is out (GetWeaponMagicDrawn)
    armed,     \* armed[a]: when a's hold was last armed (fireReplays[a]); NoArm: none
    pend,      \* pend[a]: a's taken attacks' fires not sent yet, in order: [dec |-> the replay's decision, by |-> the
               \* tick by which it comes]
    shots,     \* replays so far
    launches   \* what each fire came to: [who, gun, out ("held", "inert", "neutral", "real"), dec]

vars == <<hook, room, trails, now, gun, drawn, armed, pend, shots, launches>>

GunsOf(a) == IF a \in StandIns THEN StandInGuns ELSE CopyGuns

-----------------------------------------------------------------------------
(* ---- the decisions, as the code makes them ---- *)

\* What the actor's own fire of a replayed shot comes to (AttackKind::ShotReplay through ShotReplayOf, read for the
\* actor's gun as the shot is replayed): "held", "inert" (launched from an inert copy) or "fired" (the engine's own).
Decide(a) ==
    LET g == gun[a] IN
    IF g = "blast" THEN (IF hook THEN "inert" ELSE "held")
    ELSE IF a \in Copies THEN "fired"
    ELSE CASE g = "plain"     -> IF hook /\ trails THEN "inert" ELSE "held"
           [] g = "plainEnch" -> "held"
           [] g = "hitscan"   -> "held"
           [] g = "stream"    -> "fired"

\* HoldsReplayedFire: the actor's hold is armed and its replay is no older than HOLD_FIRE_FOR (AttackKind::HoldsOwnFire).
\* Fix "sticky": no time limit, the hold stands until the actor's next replay decides otherwise.
Holds(a) == armed[a] # NoArm /\ ("sticky" \in Fixes \/ now - armed[a] <= HOLD)

\* What a fire the hold let through comes to in Projectile::Launch (InertShots LaunchInner): swapped for the inert copy when
\* InertShot::Swaps says so and a copy can be had, else launched neutral (LaunchNeutral: the engine's record, its blast
\* and its damage taken off, never an empty handle: the engine's weapon fire reads it unchecked); the engine's own
\* record otherwise, and always without the hook.
Swaps(a, g) == g = "blast" \/ (a \in StandIns /\ g \in {"plain", "plainEnch"})
Launch(a) ==
    IF hook /\ Swaps(a, gun[a]) THEN (IF room THEN "inert" ELSE "neutral") ELSE "real"

-----------------------------------------------------------------------------
Init ==
    /\ hook \in HookAt
    /\ room \in RoomAt
    /\ trails \in TrailsAt
    /\ now = 0
    /\ gun \in [Actors -> Records] /\ \A a \in Actors : gun[a] \in GunsOf(a)
    /\ drawn = [a \in Actors |-> TRUE]
    /\ armed = [a \in Actors |-> NoArm]
    /\ pend = [a \in Actors |-> << >>]
    /\ shots = 0
    /\ launches = {}

\* A friend's shot (or their NPC's) reaches us and is replayed on a (PlayShot). With the gun put away only its sound is
\* played (AttackKind::ReplayShot kSoundOnly): no hold armed or forgotten, no attack. Otherwise the decision (Decide), the
\* hold armed for a held one or forgotten for any other, before the graph is told; then "attackStart", which the graph
\* takes or refuses (a new attack while the last one plays: the second round of a burst, an automatic's next; the retry
\* after bAnimationDriven is one more chance of a take). A taken attack's fires (1..MaxFires) come later (Fire).
Replay(a) ==
    /\ shots < MaxShots
    /\ shots' = shots + 1
    /\ IF ~drawn[a]
         THEN UNCHANGED <<armed, pend>>
         ELSE LET d == Decide(a)
                  by == now + (IF Late THEN HOLD + 1 ELSE HOLD) IN
              /\ armed' = [armed EXCEPT ![a] = IF d = "held" THEN now ELSE NoArm]
              /\ \/ UNCHANGED pend                                   \* refused
                 \/ \E n \in 1..MaxFires :                           \* taken
                        pend' = [pend EXCEPT ![a] = @ \o [i \in 1..n |-> [dec |-> d, by |-> by]]]
    /\ UNCHANGED <<hook, room, trails, now, gun, drawn, launches>>

\* The actor's graph sends "WeaponFire" for its oldest taken attack (OnActorAnimationEvent): kept from the engine when the
\* hold says so, else the engine fires the gun the actor holds now and the hook decides what flies.
Fire(a) ==
    /\ pend[a] # << >>
    /\ LET f == Head(pend[a])
           out == IF Holds(a) THEN "held" ELSE Launch(a) IN
       launches' = launches \cup {[who |-> a, gun |-> gun[a], out |-> out, dec |-> f.dec]}
    /\ pend' = [pend EXCEPT ![a] = Tail(@)]
    /\ UNCHANGED <<hook, room, trails, now, gun, drawn, armed, shots>>

\* Time passes; a taken attack's fire comes by its tick.
Tick ==
    /\ now < MaxTime
    /\ \A a \in Actors : \A i \in 1..Len(pend[a]) : pend[a][i].by > now
    /\ now' = now + 1
    /\ UNCHANGED <<hook, room, trails, gun, drawn, armed, pend, shots, launches>>

\* `trails on|off` (dev) or the ini key read again: shotTrailsOn. Only the replay reads it; the hook does not.
ToggleTrails ==
    /\ Toggle
    /\ trails' = ~trails
    /\ UNCHANGED <<hook, room, now, gun, drawn, armed, pend, shots, launches>>

\* The friend (or the NPC) changes guns: the stand-in is given the new one and, as after every equipment change,
\* holsters and draws again (DESIGN.md "Weapon fire"), which ends the attack it was playing.
Equip(a) ==
    /\ Equips
    /\ \E g \in GunsOf(a) \ {gun[a]} : gun' = [gun EXCEPT ![a] = g]
    /\ drawn' = [drawn EXCEPT ![a] = FALSE]
    /\ pend' = [pend EXCEPT ![a] = << >>]
    /\ UNCHANGED <<hook, room, trails, now, armed, shots, launches>>

Draw(a) ==
    /\ ~drawn[a]
    /\ drawn' = [drawn EXCEPT ![a] = TRUE]
    /\ UNCHANGED <<hook, room, trails, now, gun, armed, pend, shots, launches>>

Next ==
    \/ Tick \/ ToggleTrails
    \/ \E a \in Actors : Replay(a) \/ Fire(a) \/ Equip(a) \/ Draw(a)

Spec == Init /\ [][Next]_vars

-----------------------------------------------------------------------------
(* ---- properties ---- *)

Outs == {"held", "inert", "neutral", "real"}

TypeOK ==
    /\ hook \in BOOLEAN /\ room \in BOOLEAN /\ trails \in BOOLEAN
    /\ now \in 0..MaxTime /\ shots \in 0..MaxShots
    /\ \A a \in Actors : gun[a] \in GunsOf(a) /\ drawn[a] \in BOOLEAN /\ (armed[a] = NoArm \/ armed[a] \in 0..MaxTime)
    /\ \A l \in launches : l.who \in Actors /\ l.gun \in Records /\ l.out \in Outs /\ l.dec \in {"held", "inert", "fired"}

\* A launch that can hit whoever it reaches: the engine's own record, or a neutral one (its damage is zeroed, but only an
\* inert copy's impact on an actor is refused, InertImpact; fix "passneutral" refuses a stand-in's neutral one's too). An
\* inert copy of a plain record passes through bodies.
CanHit(out) == out = "real" \/ (out = "neutral" /\ "passneutral" \notin Fixes)

\* No stand-in's fire escapes both the hold and the inert swap as the engine's own bullet or beam.
NoRealBullet == \A l \in launches : l.who \in StandIns /\ l.gun \in Bullets => l.out # "real"
\* No stand-in's bullet or beam can hit anyone (a hit, a reaction, damage): a friend's hits come as their game's report.
NoStandInHit == \A l \in launches : l.who \in StandIns /\ l.gun \in Bullets => ~CanHit(l.out)
\* No stand-in's or copy's shot that goes off leaves with its blast: the blast is the shooter's game's report, once.
NoDoubleBlast == \A l \in launches : l.gun = "blast" => l.out # "real"
\* Every fire of a taken attack whose replay decided "held" is held (checked where the trails stay as they started).
HeldMatchesTaken == \A l \in launches : l.dec = "held" => l.out = "held"
\* A stand-in's plain bullet or beam that the hold lets through is swapped inert, which the watcher's `trails=` counts
\* (InertShots LaunchInner, `++trails` for every swapped trail, the trails on or off): with `trails=` still, none escaped.
UnheldIsCounted == \A l \in launches : l.who \in StandIns /\ l.gun \in {"plain", "plainEnch"} /\ l.out # "held" => l.out = "inert"
=============================================================================
