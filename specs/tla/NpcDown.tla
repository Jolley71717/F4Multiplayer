------------------------------- MODULE NpcDown -------------------------------
(***************************************************************************)
(* Who runs an NPC while it is down: one plugin NPC that gets up again     *)
(* (a protected or essential NPC knocked down, a companion downed), run by *)
(* one game at a time (the server's owner table), a copy of it in every    *)
(* other game. The runner sends its states, saying whether it is down      *)
(* (Protocol::ActorLife); a copy whose runner says down lies down with it, *)
(* held there by us (Puppets::SetNpcDown), and gets up with it.            *)
(*                                                                          *)
(* The run changes hands by a takeover claim (a player's hit or talk, a    *)
(* companion claim, the blow of a friend's NPC that took a copy down), by  *)
(* the runner letting it go (unloaded there, a load, the session left) and *)
(* the next offer to run it. The engine stands a down NPC up in the game   *)
(* that runs it (or that nobody's game runs: no copy), never a copy.       *)
(*                                                                          *)
(* The bug (rig, 2026-12-04): Scribe Haylen, down in the host's game,      *)
(* passed to the joiner's while still down; she stood there, and the       *)
(* host's own lay on for minutes, a copy now that nothing stood up.        *)
(*                                                                          *)
(* README.md maps every variable and action to the code.                   *)
(***************************************************************************)
EXTENDS Naturals, Sequences, FiniteSets, TLC

CONSTANTS
    Games,     \* the games of the session (model values)
    Runner,    \* the game that runs the NPC at the start
    NoP,       \* nobody (a model value)
    Hitters,   \* games whose player may hit or talk to the NPC (one takeover claim each), and whose NPCs may knock its copy down
    Leavers,   \* games that may let it go while they run it (one in a run): unloaded there, a load, the session left
    MaxDowns,  \* how often the NPC (or a copy, of its own) may be knocked down in a run
    Fixes      \* the fixes modelled (README): a subset of {"keep", "nokill", "staydown", "standup"}; {} is main at cb0dfccf14

VARIABLES
    \* ---- each game
    present,  \* present[g]: g is in the session with the NPC loaded (FALSE once g let it go by leaving)
    view,     \* view[g]: who g's table says runs it (NpcSync owners), NoP: nobody
    life,     \* life[g]: "up" or "down", the NPC in g's world (the runner's: the NPC's; a copy's: what it shows)
    held,     \* held[g]: g's copy lies down for its runner's (Puppets::IsNpcDown)
    heard,    \* heard[g]: the life the latest state of its runner now says, as g had it, "none" before any (NpcSync::HeardDead)
    sent,     \* sent[g]: the life g last sent while it ran it, "none" since it began to (SendOwnedStates sends on and on)
    offered,  \* offered[g]: g's offer to run it, nobody running it, is unanswered (NpcClaims)
    \* ---- bookkeeping
    downs,      \* knock-downs so far
    hitsLeft,   \* hitsLeft[g]: takeover claims g's player may still make
    letGos,     \* let-gos so far
    cutShort,   \* a copy lying down for its runner's was stood up as its runner changed (it got up early: no engine's get-up)
    takenDown,  \* the server gave the run to another game while its runner's state said down
    \* ---- the server
    sOwner,   \* actorOwners: who runs it (NoP: nobody)
    sDown,    \* Ownership::down: the runner's latest state said down (kept by every build; only fix "keep" refuses by it)
    \* ---- links (reliable, in order, one each way per game)
    c2s, s2c

game == <<present, view, life, held, heard, sent, offered>>
book == <<downs, hitsLeft, letGos, cutShort, takenDown>>
srv  == <<sOwner, sDown>>
vars == <<game, book, srv, c2s, s2c>>

Lives == {"up", "down"}

-----------------------------------------------------------------------------
Msg(t, w) == [t |-> t, w |-> w]
MClaim(w)  == Msg("claim", w)    \* kClaimActors: w "hit" (kInteract or kCompanion: a takeover) or "offer" (kUnowned)
MState(l)  == Msg("state", l)    \* kActorStates: its life there
MRelease   == Msg("release", "") \* kReleaseActors
MOwners(p) == Msg("owners", p)   \* kActorOwners
MRelay(l)  == Msg("relay", l)    \* kActorStatesRelay: the runner's state

Send(g, ms) == [c2s EXCEPT ![g] = @ \o ms]
To(q, ms) == [s2c EXCEPT ![q] = @ \o ms]
ToAll(ms) == [q \in Games |-> s2c[q] \o ms]
ToOthers(g, ms) == [q \in Games |-> IF q = g THEN s2c[q] ELSE s2c[q] \o ms]

Copy(g) == view[g] \notin {g, NoP}
\* A copy is mirrored while it stands, or lies down for its runner's (CopyDown::KeepsMirror); one down of its own is not.
Mirrored(g) == Copy(g) /\ (life[g] = "up" \/ held[g])
\* Down of its own while its runner's latest state says up (CopyDown::DownOfItsOwn): fix "standup" stands it up.
OwnDown(g) == present[g] /\ Copy(g) /\ life[g] = "down" /\ ~held[g] /\ heard[g] = "up"

-----------------------------------------------------------------------------
Init ==
    /\ present = [g \in Games |-> TRUE]
    /\ view = [g \in Games |-> Runner]
    /\ life = [g \in Games |-> "up"]
    /\ held = [g \in Games |-> FALSE]
    /\ heard = [g \in Games |-> IF g = Runner THEN "none" ELSE "up"]
    /\ sent = [g \in Games |-> IF g = Runner THEN "up" ELSE "none"]
    /\ offered = [g \in Games |-> FALSE]
    /\ downs = 0
    /\ hitsLeft = [g \in Games |-> IF g \in Hitters THEN 1 ELSE 0]
    /\ letGos = 0
    /\ cutShort = FALSE
    /\ takenDown = FALSE
    /\ sOwner = Runner
    /\ sDown = FALSE
    /\ c2s = [g \in Games |-> << >>]
    /\ s2c = [g \in Games |-> << >>]

-----------------------------------------------------------------------------
(* ---- the games' worlds ---- *)

\* The NPC g runs is knocked down there: a blow at the end of its health (a friend's ghoul's, the damage a friend's hit sent).
GoDown(g) ==
    /\ present[g] /\ view[g] = g /\ life[g] = "up" /\ downs < MaxDowns
    /\ life' = [life EXCEPT ![g] = "down"]
    /\ downs' = downs + 1
    /\ UNCHANGED <<present, view, held, heard, sent, offered, hitsLeft, letGos, cutShort, takenDown, srv, c2s, s2c>>

\* A blow of g's NPC (its ghoul) takes g's standing copy down here (essential or protected here: WorldSync's hit watch).
\* Main claims the NPC for it, as for a kill (CopyHealth::After, a_killed from the engine's IsDead, true for one down);
\* fix "nokill" (WorldSync's DeadHere): only a death is a kill.
Knocked(g) ==
    /\ g \in Hitters /\ present[g] /\ Copy(g) /\ life[g] = "up" /\ ~held[g] /\ downs < MaxDowns
    /\ life' = [life EXCEPT ![g] = "down"]
    /\ downs' = downs + 1
    /\ c2s' = IF "nokill" \in Fixes THEN c2s ELSE Send(g, <<MClaim("hit")>>)
    /\ UNCHANGED <<present, view, held, heard, sent, offered, hitsLeft, letGos, cutShort, takenDown, srv, s2c>>

\* The engine stands a down NPC up: in the game that runs it, or with nobody's game running it (our hold ended, its
\* recovery its own). Never a copy: one lying down for its runner's has no recovery of its own (kNoBleedoutRecovery), and
\* one down of its own has its health taken back (CopyWatch: a gain no report gave it).
EngineUp(g) ==
    /\ present[g] /\ view[g] \in {g, NoP} /\ life[g] = "down" /\ ~held[g]
    /\ life' = [life EXCEPT ![g] = "up"]
    /\ UNCHANGED <<present, view, held, heard, sent, offered, book, srv, c2s, s2c>>

-----------------------------------------------------------------------------
(* ---- what the games send ---- *)

\* The runner's states, saying down or up (NpcSync::SendOwnedStates, CopyDown::SaysDown): sent on and on; modelled as one
\* each time its life changes, and one as it begins to run it.
SendState(g) ==
    /\ present[g] /\ view[g] = g /\ sent[g] # life[g]
    /\ sent' = [sent EXCEPT ![g] = life[g]]
    /\ c2s' = Send(g, <<MState(life[g])>>)
    /\ UNCHANGED <<present, view, life, held, heard, offered, book, srv, s2c>>

\* g's player hits its copy, or talks to it (NpcSync::OnLocalInteraction): a takeover claim. A companion claim goes the
\* same way at the server.
Hit(g) ==
    /\ g \in Hitters /\ present[g] /\ Copy(g) /\ hitsLeft[g] > 0
    /\ hitsLeft' = [hitsLeft EXCEPT ![g] = @ - 1]
    /\ c2s' = Send(g, <<MClaim("hit")>>)
    /\ UNCHANGED <<game, downs, letGos, cutShort, takenDown, srv, s2c>>

\* The runner lets it go as it can't help it: the NPC unloaded there, a load, the session left (NpcSync's Scan for one no
\* longer loaded, LeaveAll; the server's releaseAll for one that left). Its game no longer has it (present FALSE). NpcSync
\* hands one down to nobody otherwise (Scan: nearer, friendly and pause hand-offs skip it).
LetGo(g) ==
    /\ g \in Leavers /\ present[g] /\ view[g] = g /\ letGos = 0
    /\ present' = [present EXCEPT ![g] = FALSE]
    /\ letGos' = 1
    /\ c2s' = Send(g, <<MRelease>>)
    /\ UNCHANGED <<view, life, held, heard, sent, offered, downs, hitsLeft, cutShort, takenDown, srv, s2c>>

\* Nobody runs it as g knows, and it stands in g's world: g offers to run it (NpcSync's Scan, NpcClaims::Book::Offer).
\* Never one down here (Scan: "claimed by nobody till it is up").
Offer(g) ==
    /\ present[g] /\ view[g] = NoP /\ life[g] = "up" /\ ~held[g] /\ ~offered[g]
    /\ offered' = [offered EXCEPT ![g] = TRUE]
    /\ c2s' = Send(g, <<MClaim("offer")>>)
    /\ UNCHANGED <<present, view, life, held, heard, sent, book, srv, s2c>>

\* Fix "standup" (WorldSync's RaiseCopies, CopyDown::DownOfItsOwn): a copy down of its own while its runner's state says
\* up is stood up (after CopyRevive::DEAD_FOR with a state within HEARD_NOW; the wait is left out), and mirrored again.
StandOwn(g) ==
    /\ "standup" \in Fixes /\ OwnDown(g)
    /\ life' = [life EXCEPT ![g] = "up"]
    /\ UNCHANGED <<present, view, held, heard, sent, offered, book, srv, c2s, s2c>>

-----------------------------------------------------------------------------
(* ---- the server ---- *)

\* A claim (handleClaims): nobody runs it, the first claim gets it; a takeover claim from a game that doesn't run it takes
\* it over (the cooldown taken as passed), except, with fix "keep", while the runner's latest state said down. A refused
\* claim is told who runs it.
SrvClaim(g) ==
    /\ c2s[g] # << >> /\ Head(c2s[g]).t = "claim"
    /\ c2s' = [c2s EXCEPT ![g] = Tail(@)]
    /\ LET w     == Head(c2s[g]).w
           grant == \/ sOwner = NoP
                    \/ /\ sOwner # g /\ w = "hit"
                       /\ ~("keep" \in Fixes /\ sDown)
       IN IF sOwner = g THEN UNCHANGED <<srv, takenDown, s2c>>
          ELSE IF grant
               THEN /\ sOwner' = g
                    /\ sDown' = FALSE  \* a new runner starts up (Ownership{})
                    /\ takenDown' = (takenDown \/ (sOwner # NoP /\ sDown))
                    /\ s2c' = ToAll(<<MOwners(g)>>)
               ELSE /\ s2c' = To(g, <<MOwners(sOwner)>>)
                    /\ UNCHANGED <<srv, takenDown>>
    /\ UNCHANGED <<game, downs, hitsLeft, letGos, cutShort>>

\* The runner's state (handleActorStates): only the runner's counts, kept (Ownership::down) and relayed to the others.
SrvState(g) ==
    /\ c2s[g] # << >> /\ Head(c2s[g]).t = "state"
    /\ c2s' = [c2s EXCEPT ![g] = Tail(@)]
    /\ IF sOwner = g
          THEN /\ sDown' = (Head(c2s[g]).w = "down")
               /\ s2c' = ToOthers(g, <<MRelay(Head(c2s[g]).w)>>)
               /\ UNCHANGED sOwner
          ELSE UNCHANGED <<srv, s2c>>
    /\ UNCHANGED <<game, book>>

\* A release (handleRelease; releaseAll for one that left): nobody runs it, and everyone is told.
SrvRelease(g) ==
    /\ c2s[g] # << >> /\ Head(c2s[g]).t = "release"
    /\ c2s' = [c2s EXCEPT ![g] = Tail(@)]
    /\ IF sOwner = g
          THEN /\ sOwner' = NoP
               /\ sDown' = FALSE
               /\ s2c' = ToAll(<<MOwners(NoP)>>)
          ELSE UNCHANGED <<srv, s2c>>
    /\ UNCHANGED <<game, book>>

-----------------------------------------------------------------------------
(* ---- what the games hear ---- *)

\* Who runs it (NpcSync::ApplyOwners). A copy lying down for its runner's, now ours to run or nobody's, stops being
\* mirrored (StopMirroring): main stands it up first; fix "staydown" (CopyDown::AtLetGo) leaves it down as it is, our hold
\* ended, for the engine to stand up. Now another game's: mirrored on (held as it is till that game's states come). The NPC
\* our game ran, now another game's, is a copy: one down here is down of its own.
RcvOwners(g) ==
    /\ s2c[g] # << >> /\ Head(s2c[g]).t = "owners"
    /\ s2c' = [s2c EXCEPT ![g] = Tail(@)]
    /\ IF ~present[g]
          THEN UNCHANGED <<game, book>>
          ELSE LET p == Head(s2c[g]).w IN
               /\ view' = [view EXCEPT ![g] = p]
               /\ offered' = [offered EXCEPT ![g] = FALSE]
               \* A stand-up needs a state of the runner's now (HEARD_NOW): none yet from a new one.
               /\ heard' = IF p # view[g] THEN [heard EXCEPT ![g] = "none"] ELSE heard
               /\ sent' = IF p = g /\ view[g] # g THEN [sent EXCEPT ![g] = "none"] ELSE sent
               /\ IF held[g] /\ p \in {g, NoP}
                     THEN /\ held' = [held EXCEPT ![g] = FALSE]
                          /\ IF "staydown" \in Fixes
                                THEN UNCHANGED <<life, cutShort>>
                                ELSE /\ life' = [life EXCEPT ![g] = "up"]
                                     /\ cutShort' = TRUE
                     ELSE UNCHANGED <<held, life, cutShort>>
               /\ UNCHANGED <<present, downs, hitsLeft, letGos, takenDown>>
    /\ UNCHANGED <<srv, c2s>>

\* The runner's state (NpcSync::ApplyStates, then UpdateMirrors' MirrorDown, CopyDown::Decide): a mirrored copy lies down
\* with it, and one lying down for it gets up with it. One down of its own is no mirror: nothing (fix "standup": StandOwn).
RcvRelay(g) ==
    /\ s2c[g] # << >> /\ Head(s2c[g]).t = "relay"
    /\ s2c' = [s2c EXCEPT ![g] = Tail(@)]
    /\ LET l == Head(s2c[g]).w IN
       IF ~present[g] \/ ~Copy(g)
          THEN UNCHANGED <<game, book>>
          ELSE /\ heard' = [heard EXCEPT ![g] = l]
               /\ CASE l = "down" /\ Mirrored(g) /\ life[g] = "up" ->
                         /\ held' = [held EXCEPT ![g] = TRUE]
                         /\ life' = [life EXCEPT ![g] = "down"]
                    [] l = "up" /\ held[g] ->
                         /\ held' = [held EXCEPT ![g] = FALSE]
                         /\ life' = [life EXCEPT ![g] = "up"]
                    [] OTHER -> UNCHANGED <<held, life>>
               /\ UNCHANGED <<present, view, sent, offered, book>>
    /\ UNCHANGED <<srv, c2s>>

-----------------------------------------------------------------------------
Next ==
    \/ \E g \in Games :
        \/ GoDown(g) \/ Knocked(g) \/ EngineUp(g)
        \/ SendState(g) \/ Hit(g) \/ LetGo(g) \/ Offer(g) \/ StandOwn(g)
        \/ SrvClaim(g) \/ SrvState(g) \/ SrvRelease(g)
        \/ RcvOwners(g) \/ RcvRelay(g)

Spec == Init /\ [][Next]_vars

-----------------------------------------------------------------------------
(* ---- invariants ---- *)

Players == Games \cup {NoP}

TypeOK ==
    /\ present \in [Games -> BOOLEAN]
    /\ view \in [Games -> Players]
    /\ life \in [Games -> Lives]
    /\ held \in [Games -> BOOLEAN]
    /\ heard \in [Games -> Lives \cup {"none"}]
    /\ sent \in [Games -> Lives \cup {"none"}]
    /\ offered \in [Games -> BOOLEAN]
    /\ sOwner \in Players
    /\ sDown \in BOOLEAN

\* Nothing on the wire, every runner's latest life sent, and no fix's step owed (a stand-up "standup" makes). The games
\* send states on and on, so a runner's unsent life is only a moment.
AtRest ==
    /\ \A g \in Games : c2s[g] = << >> /\ s2c[g] = << >>
    /\ \A g \in Games : (present[g] /\ view[g] = g) => sent[g] = life[g]
    /\ \A g \in Games : ~("standup" \in Fixes /\ OwnDown(g))

\* The bug: at rest, while a game runs it, it is down or up alike in every game that has it. On main, Haylen lay down in
\* the host's game for minutes while she stood in the joiner's, which ran her.
AgreeAtRest ==
    AtRest /\ sOwner # NoP => \A g \in Games : present[g] => life[g] = life[sOwner]

\* The run never changes hands with the server knowing the runner's NPC is down (fix "keep").
KeptWhileDown == ~takenDown

\* A copy lying down for its runner's never gets up because its runner changed: down, it stays down, and gets up as the
\* engine stands it up in the game that runs it (fix "staydown").
NoStandOnRunnerChange == ~cutShort

=============================================================================
