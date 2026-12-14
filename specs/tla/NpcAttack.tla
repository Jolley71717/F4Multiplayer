------------------------------ MODULE NpcAttack ------------------------------
(***************************************************************************)
(* An NPC's blows on the players: one plugin NPC that fights both players  *)
(* of a two-game session. Every game has its own copy of it. A copy whose  *)
(* game runs it, or nobody does as its game knows, or one let go to its    *)
(* own AI (its runner's states silent for LOST_AFTER) acts: its own AI     *)
(* fights, and its blows deal damage. A copy another game runs is a        *)
(* puppet, its outgoing damage multiplied by zero (Puppets): it hurts      *)
(* nobody. An acting copy's blow on its own game's player lands there at   *)
(* once; on the friend's stand-in it is passed on as a PlayerHit, which    *)
(* the server sends to that friend, whose game takes it off their player's *)
(* health.                                                                 *)
(*                                                                          *)
(* The NPC attacks in rounds (ticks): in one round each acting copy may    *)
(* strike each player once (its own game's, or the stand-in). A player     *)
(* should take one blow a round from the NPC, never two: the invariant is  *)
(* NoDoubleHit. Who runs it changes by a claim (an offer when nobody runs  *)
(* it, or a hit's takeover) and a release; a link may stall, and a copy    *)
(* whose runner's states stall is let go to its own AI.                    *)
(*                                                                          *)
(* README.md maps every variable and action to the code (file:line).       *)
(***************************************************************************)
EXTENDS Naturals, Sequences, FiniteSets, TLC

CONSTANTS
    Games,       \* the two games (model values); each has one player
    Runner,      \* the game that runs the NPC at the start, or NoP
    NoP,         \* nobody (a model value)
    Claimers,    \* games that may claim the NPC (an offer, or a hit's takeover): one claim each in a run
    Releasers,   \* games that may release it while they run it (a loading screen, a hand-off): one each
    Stallers,    \* games whose link from the server may stall for longer than LOST_AFTER: once each
    Takeover,    \* TRUE: a claim on an NPC another game runs is granted (its cooldown has passed)
    MaxTick,     \* attack rounds in a run: 0..MaxTick
    Fixes        \* a subset of {"runsonly", "actshere", "server"}; {} is main

ASSUME Runner \in Games \cup {NoP}

VARIABLES
    sOwner,      \* the server's owner table (actorOwners)
    view,        \* view[g]: who g's table says runs it (NpcSync owners)
    silent,      \* silent[g]: g's copy has had no state from its runner for LOST_AFTER: let go to its own AI
    stalled,     \* stalled[g]: nothing from the server reaches g for now
    up,          \* up[g]: g's messages to the server, in order
    down,        \* down[g]: the server's messages to g, in order
    tick,        \* the attack round
    struck,      \* struck: the <<copy's game, player>> pairs that struck this round
    taken,       \* taken[p][t]: blows of round t taken off p's health
    made,        \* made[p][t]: blows of round t made on p (on the player or the stand-in) by any acting copy
    changed,     \* the rounds in which some game's copy started or stopped acting
    claimed, released, stalls  \* games that claimed, released, stalled (one each)

vars == << sOwner, view, silent, stalled, up, down, tick, struck, taken, made, changed, claimed, released, stalls >>

Ticks == 0..MaxTick
Owners == Games \cup {NoP}

\* A copy acts (its own AI, real damage: NpcSync's UpdateMirrors does not mirror it) when its game runs it, nobody
\* does, or its runner's states have been silent for LOST_AFTER (NpcPlace::LostWhy kSilent, WhileSilent kRelease).
Acts(g) == view[g] \in {g, NoP} \/ silent[g]

Msgs == [type : {"claim", "release"}] \cup [type : {"hit"}, victim : Games, t : Ticks, graced : BOOLEAN]
DownMsgs == [type : {"owners"}, owner : Owners] \cup [type : {"damaged"}, t : Ticks, from : Games, graced : BOOLEAN]

TypeOK ==
    /\ sOwner \in Owners
    /\ view \in [Games -> Owners]
    /\ silent \in [Games -> BOOLEAN]
    /\ stalled \in [Games -> BOOLEAN]
    /\ tick \in Ticks
    /\ struck \subseteq Games \X Games
    /\ taken \in [Games -> [Ticks -> Nat]]
    /\ made \in [Games -> [Ticks -> Nat]]
    /\ changed \subseteq Ticks

Init ==
    /\ sOwner = Runner
    /\ view = [g \in Games |-> Runner]
    /\ silent = [g \in Games |-> FALSE]
    /\ stalled = [g \in Games |-> FALSE]
    /\ up = [g \in Games |-> << >>]
    /\ down = [g \in Games |-> << >>]
    /\ tick = 0
    /\ struck = {}
    /\ taken = [p \in Games |-> [t \in Ticks |-> 0]]
    /\ made = [p \in Games |-> [t \in Ticks |-> 0]]
    /\ changed = {}
    /\ claimed = {} /\ released = {} /\ stalls = {}

\* Fix "actshere": a copy that stops acting here forgets the friends' PlayerHits made while it acted: every one on its
\* way to g then is dropped on arrival (the code: those that come within ACTED_GRACE of the copy becoming a puppet again,
\* which outlasts a hit's trip: the model's assumption for time).
Grace(g, u, d) ==
    IF "actshere" \in Fixes
    THEN << [h \in Games |-> [i \in 1..Len(u[h]) |->
                IF u[h][i].type = "hit" /\ u[h][i].victim = g THEN [u[h][i] EXCEPT !.graced = TRUE] ELSE u[h][i]]],
            [h \in Games |-> IF h # g THEN d[h] ELSE [i \in 1..Len(d[h]) |->
                IF d[h][i].type = "damaged" THEN [d[h][i] EXCEPT !.graced = TRUE] ELSE d[h][i]]] >>
    ELSE << u, d >>

\* ---- the NPC's blows

\* An acting copy in g strikes player p: g's own player (the engine takes it off at once), or p's stand-in in g
\* (WorldSync HitWatcher -> Frame's newStandInHits -> kPlayerHit, WorldSync.cpp:1222-1233, 3810-3835). Main passes on
\* every stand-in hit by a plugin NPC; fix "runsonly" only one by an NPC g's game runs.
Strike(g, p) ==
    /\ Acts(g)
    /\ << g, p >> \notin struck
    /\ struck' = struck \cup {<< g, p >>}
    /\ made' = [made EXCEPT ![p][tick] = @ + 1]
    /\ IF p = g
       THEN /\ taken' = [taken EXCEPT ![p][tick] = @ + 1]
            /\ UNCHANGED up
       ELSE /\ UNCHANGED taken
            /\ IF "runsonly" \notin Fixes \/ view[g] = g
               THEN up' = [up EXCEPT ![g] = Append(@, [type |-> "hit", victim |-> p, t |-> tick, graced |-> FALSE])]
               ELSE UNCHANGED up
    /\ UNCHANGED << sOwner, view, silent, stalled, down, tick, claimed, released, stalls, changed >>

NextTick ==
    /\ tick < MaxTick
    /\ tick' = tick + 1
    /\ struck' = {}
    /\ UNCHANGED << sOwner, view, silent, stalled, up, down, taken, made, claimed, released, stalls, changed >>

\* ---- who runs it

\* An offer when nobody runs it (NpcSync's scan, NpcClaims::Book::Offer), or a hit's takeover claim on a copy
\* (NpcSync::OnLocalInteraction): sent; g's table changes only with the server's answer.
Claim(g) ==
    /\ g \in Claimers \ claimed
    /\ view[g] # g
    /\ claimed' = claimed \cup {g}
    /\ up' = [up EXCEPT ![g] = Append(@, [type |-> "claim"])]
    /\ UNCHANGED << sOwner, view, silent, stalled, down, tick, struck, taken, made, released, stalls, changed >>

\* The runner lets it go (NpcSync.cpp: not loaded after a loading screen, a hand-off to a nearer friend).
Release(g) ==
    /\ g \in Releasers \ released
    /\ view[g] = g
    /\ released' = released \cup {g}
    /\ up' = [up EXCEPT ![g] = Append(@, [type |-> "release"])]
    /\ UNCHANGED << sOwner, view, silent, stalled, down, tick, struck, taken, made, claimed, stalls, changed >>

\* ---- the server

Broadcast(d, m) == [h \in Games |-> Append(d[h], m)]

\* handleClaims (Server.cpp): granted when nobody runs it, or past the takeover cooldown; refused otherwise (the
\* claimer is told the owner again). handleRelease: the owner's release lets it go.
SrvRecv(g) ==
    /\ up[g] # << >>
    /\ LET m == Head(up[g]) IN
       /\ up' = [up EXCEPT ![g] = Tail(@)]
       /\ CASE m.type = "claim" ->
                 IF sOwner = NoP \/ (sOwner # g /\ Takeover)
                 THEN /\ sOwner' = g
                      /\ down' = Broadcast(down, [type |-> "owners", owner |-> g])
                 ELSE /\ UNCHANGED sOwner
                      /\ down' = [down EXCEPT ![g] = Append(@, [type |-> "owners", owner |-> sOwner])]
            [] m.type = "release" ->
                 IF sOwner = g
                 THEN /\ sOwner' = NoP
                      /\ down' = Broadcast(down, [type |-> "owners", owner |-> NoP])
                 ELSE UNCHANGED << sOwner, down >>
            \* handlePlayerHit (Server.cpp:4617-4665): a plugin NPC's hit is passed on whoever runs it; fix "server" passes
            \* on only one from its runner's game.
            [] m.type = "hit" ->
                 /\ UNCHANGED sOwner
                 /\ IF "server" \notin Fixes \/ sOwner = g
                    THEN down' = [down EXCEPT ![m.victim] = Append(@, [type |-> "damaged", t |-> m.t, from |-> g, graced |-> m.graced])]
                    ELSE UNCHANGED down
    /\ UNCHANGED << view, silent, stalled, tick, struck, taken, made, claimed, released, stalls, changed >>

\* ---- each game

\* NpcSync::ApplyOwners: the table changes; a copy now another game's is mirrored (a puppet: UpdateMirrors registers it),
\* one now ours or nobody's is let go to its own AI (StopMirroring).
RecvOwners(g) ==
    /\ ~stalled[g]
    /\ down[g] # << >>
    /\ Head(down[g]).type = "owners"
    /\ LET o == Head(down[g]).owner
           d1 == [down EXCEPT ![g] = Tail(@)]
           acts == o \in {g, NoP} \/ silent[g]
           stops == Acts(g) /\ ~acts
           gr == IF stops THEN Grace(g, up, d1) ELSE << up, d1 >>
       IN /\ view' = [view EXCEPT ![g] = o]
          /\ up' = gr[1]
          /\ down' = gr[2]
          /\ changed' = IF acts # Acts(g) THEN changed \cup {tick} ELSE changed
    /\ UNCHANGED << sOwner, silent, stalled, tick, struck, taken, made, claimed, released, stalls >>

\* Session::ApplyDamageToPlayer (Session.cpp:390-435): main takes every NPC's hit whose copy is here (PlayerHits::Judge
\* kTake); fix "actshere" ignores one by an NPC whose copy acts here (its own blows reach our player here), and one made
\* while it did (graced).
RecvDamaged(g) ==
    /\ ~stalled[g]
    /\ down[g] # << >>
    /\ Head(down[g]).type = "damaged"
    /\ LET m == Head(down[g]) IN
       /\ down' = [down EXCEPT ![g] = Tail(@)]
       /\ IF "actshere" \in Fixes /\ (Acts(g) \/ m.graced)
          THEN UNCHANGED taken
          ELSE taken' = [taken EXCEPT ![g][m.t] = @ + 1]
    /\ UNCHANGED << sOwner, view, silent, stalled, up, tick, struck, made, claimed, released, stalls, changed >>

\* The server's messages to g stall (a bad connection); the runner's states with them.
Stall(g) ==
    /\ g \in Stallers \ stalls
    /\ stalls' = stalls \cup {g}
    /\ stalled' = [stalled EXCEPT ![g] = TRUE]
    /\ UNCHANGED << sOwner, view, silent, up, down, tick, struck, taken, made, claimed, released, changed >>

\* LOST_AFTER of silence from the runner (NpcPlace::LostWhy kSilent; in a fight WhileSilent says kRelease): g's copy is
\* let go to its own AI.
GoSilent(g) ==
    /\ stalled[g]
    /\ view[g] \notin {g, NoP}
    /\ ~silent[g]
    /\ silent' = [silent EXCEPT ![g] = TRUE]
    /\ changed' = changed \cup {tick}
    /\ UNCHANGED << sOwner, view, stalled, up, down, tick, struck, taken, made, claimed, released, stalls >>

Unstall(g) ==
    /\ stalled[g]
    /\ stalled' = [stalled EXCEPT ![g] = FALSE]
    /\ UNCHANGED << sOwner, view, silent, up, down, tick, struck, taken, made, claimed, released, stalls, changed >>

\* The runner's states come again (they travel apart from the reliable messages, so before or after the PlayerHits held
\* with them): the copy is mirrored again.
Resume(g) ==
    /\ ~stalled[g]
    /\ silent[g]
    /\ silent' = [silent EXCEPT ![g] = FALSE]
    /\ LET stops == view[g] \notin {g, NoP}
           gr == IF stops THEN Grace(g, up, down) ELSE << up, down >>
       IN /\ up' = gr[1]
          /\ down' = gr[2]
          /\ changed' = IF stops THEN changed \cup {tick} ELSE changed
    /\ UNCHANGED << sOwner, view, stalled, tick, struck, taken, made, claimed, released, stalls >>

Next ==
    \/ \E g \in Games, p \in Games : Strike(g, p)
    \/ NextTick
    \/ \E g \in Games :
        \/ Claim(g) \/ Release(g) \/ SrvRecv(g) \/ RecvOwners(g) \/ RecvDamaged(g)
        \/ Stall(g) \/ GoSilent(g) \/ Unstall(g) \/ Resume(g)

Spec == Init /\ [][Next]_vars

\* ---- invariants

\* No player takes two blows of one round from the NPC: once from their own game's copy and once more from the friend's.
\* A round in which a copy started or stopped acting is left out: the two games' AIs strike at their own moments, so
\* around a change one AI's blow and the other's can fall in one round (one extra blow a change, never a stream of them).
\* Nothing tells a game when a friend's blow was struck (no time on the wire): the model's rounds stand for that.
NoDoubleHit == \A p \in Games, t \in Ticks : t \notin changed => taken[p][t] <= 1

AtRest == \A g \in Games : up[g] = << >> /\ down[g] = << >> /\ ~stalled[g] /\ ~silent[g]

\* At rest, every round in which the NPC struck at a player cost them a blow (for the calm models: one runner, no stall).
NoLossAtRest == AtRest => \A p \in Games, t \in Ticks : made[p][t] > 0 => taken[p][t] >= 1

=============================================================================
