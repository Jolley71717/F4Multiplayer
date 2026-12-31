------------------------------- MODULE NpcBlow -------------------------------
(***************************************************************************)
(* Who runs an NPC, and who deals a blow on it: one plugin NPC, run by one  *)
(* game at a time (the server's owner table), a copy of it in every other  *)
(* game. A player's hit on a copy is numbered damage the server routes to  *)
(* the runner, held there while it can't be taken off and answered once    *)
(* (applied, or refused and given back to the hitter's copy). A grenade     *)
(* goes off in the thrower's game, is reported, and goes off once in every  *)
(* other game, each dealing its blow only on what it runs: a copy it could  *)
(* kill is made a ghost for a moment (BlastShield). A death is reported by  *)
(* the game it happened in; the server keeps the first it believes (the     *)
(* runner's, or a fighter's), ends the ownership and tells the others,      *)
(* whose games kill their copies with the console.                          *)
(*                                                                          *)
(* The owner changes by a hit's takeover claim or by a release (the runner  *)
(* left the NPC's area through a loading screen) and the next claim. One    *)
(* NPC, one hit, one grenade.                                               *)
(*                                                                          *)
(* README.md maps every variable and action to the code (file:line).        *)
(***************************************************************************)
EXTENDS Naturals, Sequences, FiniteSets, TLC

CONSTANTS
    Games,         \* the games of the session (model values)
    Runner,        \* the game that runs the NPC at the start
    Host,          \* the host's game: never told a death again (Server.cpp remindDead); NoP on a dedicated server
    NoP,           \* nobody (a model value)
    Throwers,      \* games whose player may throw the grenade (one throw in a run)
    Hitters,       \* games whose player may hit the NPC (one hit in a run)
    Claimers,      \* games that offer to run the NPC when nobody does
    Loaders,       \* games whose player may go through a loading screen and come out away from the NPC (one in a run)
    MaxHp,         \* the NPC's health, in blows of a hit
    GrenadeDmg,    \* what the grenade takes off, in the same blows
    Takeover,      \* TRUE: a hit's claim may take the NPC over (the 5 s cooldown since its grant has passed at the start)
    Wear,          \* TRUE: the runner's own world may take a blow off the NPC once (an NPC's or a companion's blow, a burn)
    Fixes          \* suggested fixes (README): a subset of {"ghostwait", "handoffhit", "handover", "lastword", "lateblast"} ("ghostwait": PR 795); {} is main

NoHp == MaxHp + 1   \* "no health shared yet" (HealthShare's first report)

VARIABLES
    \* ---- each game's world and books
    inWorld,  \* inWorld[g]: out of a loading screen (WorldSync::CanApply); a game in one handles nothing
    near,     \* near[g]: the NPC is loaded in g's world (FALSE once g's player came out of the loading screen elsewhere)
    view,     \* view[g]: who g's table says runs the NPC (NpcSync owners), NoP: nobody
    letGo,    \* letGo[g]: g released it (NpcSync letGoAt: DamageHold's letGo)
    hp,       \* hp[g]: the NPC's health in g's world (the runner's: the NPC's; a copy's: the last report less its hits in flight)
    dead,     \* dead[g]: it lies dead in g's world
    ghost,    \* ghost[g]: "off", "on" (BlastShield: a ghost of ours), "ending" (setghost 0 sent: it reads off a frame later)
    known,    \* known[g]: g's ledger has it dead (SessionDeaths::Ledger)
    mine,     \* mine[g]: ... from g's own report (Ledger::Reported)
    held,     \* held[g]: a reported death waits to be applied (WorldSync reports.Hold)
    shared,   \* shared[g]: the health g last shared while running it (HealthShare), NoHp: none yet
    flight,   \* flight[g]: g's hit's damage is in flight, unanswered (CopyHealth Entry::inFlight)
    dHeld,    \* dHeld[g]: g holds a friend's damage (DamageHold::Book)
    offered,  \* offered[g]: g's offer to run it is unanswered (NpcClaims)
    \* ---- the blows (bookkeeping for the invariants)
    hitBy,    \* who hit it (NoP: no hit yet)
    thrown,   \* the grenade was thrown
    struck,   \* the blows struck while the session had it alive: a subset of {"hit", "grenade"}
    refused,  \* the hit's damage was refused and given back
    excused,  \* the grenade came to the runner as it was away through a loading screen (DESIGN.md's known limit)
    leftTo,   \* the game the thrower's copy left the grenade's blow to (its runner as the thrower knew), NoP: none
    answers,  \* answers the hitter got for its damage
    dmgSent,  \* the hit's damage was sent (the hit was on a copy)
    loads,    \* loading screens so far
    booked,   \* booked[g]: g's hit on an NPC nobody ran as g knew, kept for whoever runs it next (fix "handoffhit")
    \* ---- the server
    sOwner,   \* actorOwners: who runs it (NoP: nobody)
    sDead,    \* deadActors has it
    sFight,   \* players noted fighting it (noteFighting, noteRan), within deathGrace for the whole run
    routed,   \* routedDamage: the game the hit's damage went to (NoP: none)
    hops,     \* ... and how often it was sent on
    cool,     \* the takeover cooldown runs (Server.cpp:3514: 5 s from a grant or the runner's own hit's claim, longer than a run)
    sHp,      \* the health last passed on from the runner (npcHealths), MaxHp at the start
    sTally,   \* the runner applied the hitter's damage since that health (fix "handover": HandOverBlows::Book)
    hoFrom,   \* the game a takeover took it from (fix "handover"), NoP: none
    hoHp,     \* ... and its health as the new runner's copy had it then, lowered by each stale report converted
    \* ---- the runner's own blow, and the old runner's last word (fix "lastword")
    worn,     \* the runner's own world took its blow off the NPC (Wear)
    wFrom,    \* wFrom[g]: the game g's hit took the NPC over from, whose last word g waits for (HandOverWord), NoP: none
    wBase,    \* wBase[g]: g's health as it took it over, plus g's hit that old runner never took off
    sFrom,    \* the game the last takeover took it from: its report goes to the new runner alone (TakeoverWord), NoP: none
    late,     \* late[g]: g's grenade went off at its copy while g's hit (and its claim) was on its way: the old runner
              \* hears the owners before the blast's report and never deals it (CopyHealth's ownersBlow after a hit sent)
    heard,    \* heard[g]: the runner's last health report g's copy took (CopyHealth's lastReport)
    \* ---- links (reliable, in order, one each way per game)
    c2s, s2c

game  == <<inWorld, near, view, letGo, hp, dead, ghost, known, mine, held, shared, flight, dHeld, offered>>
blows == <<hitBy, thrown, struck, refused, excused, leftTo, answers, dmgSent, loads, booked>>
srv   == <<sOwner, sDead, sFight, routed, hops, cool, sHp, sTally, hoFrom, hoHp>>
lw    == <<worn, wFrom, wBase, sFrom>>
cw    == <<late, heard>>
vars  == <<game, blows, srv, lw, cw, c2s, s2c>>

-----------------------------------------------------------------------------
\* t: the type; p: a player; w: a reason or answer; h: a health
Msg(t, p, w, h) == [t |-> t, p |-> p, w |-> w, h |-> h]
MClaim(w)    == Msg("claim", NoP, w, 0)     \* kClaimActors: w "hit" (kInteract) or "offer" (kUnowned)
MRelease     == Msg("release", NoP, "", 0)  \* kReleaseActors
MDamage      == Msg("damage", NoP, "", 0)   \* kReportDamage, numbered
MAnswer(w)   == Msg("answer", NoP, w, 0)    \* kReportDamageAnswer / kDamageAnswer: "applied", "yours", "dead", "notrunner", "nobody", "held"
MHealth(h)   == Msg("health", NoP, "", h)   \* kReportHealth / kActorHealth
MDeath       == Msg("death", NoP, "", 0)    \* kReportDeath
MBlast       == Msg("blast", NoP, "", 0)    \* kReportExplosion / kExplosion
MOwners(p)   == Msg("owners", p, "", 0)     \* kActorOwners
MDamaged(p)  == Msg("damaged", p, "", 0)    \* kActorDamaged: p's hit
MDied        == Msg("died", NoP, "", 0)     \* kActorDied
MDamageU(h)  == Msg("damageu", NoP, "", h)  \* kReportDamage, not numbered (seq 0): h blows (fix "handoffhit")
MDamagedU(h) == Msg("damagedu", NoP, "", h) \* kActorDamaged, not numbered: h blows (fixes "handoffhit", "handover")
MWord(p, h)  == Msg("word", p, "", h)       \* kActorHealth to the new runner alone: p's report after p's NPC was taken over (fix "lastword")

Send(g, ms) == [c2s EXCEPT ![g] = @ \o ms]
\* What the server sends: to one game, to all, to all but one.
To(q, ms) == [s2c EXCEPT ![q] = @ \o ms]
ToAll(ms) == [q \in Games |-> s2c[q] \o ms]
ToOthers(g, ms) == [q \in Games |-> IF q = g THEN s2c[q] ELSE s2c[q] \o ms]

Copy(g) == view[g] \notin {g, NoP}
Max0(n) == IF n > 0 THEN n ELSE 0
Struck(b) == IF sDead THEN struck ELSE struck \cup {b}

-----------------------------------------------------------------------------
Init ==
    /\ inWorld = [g \in Games |-> TRUE]
    /\ near = [g \in Games |-> TRUE]
    /\ view = [g \in Games |-> Runner]
    /\ letGo = [g \in Games |-> FALSE]
    /\ hp = [g \in Games |-> MaxHp]
    /\ dead = [g \in Games |-> FALSE]
    /\ ghost = [g \in Games |-> "off"]
    /\ known = [g \in Games |-> FALSE]
    /\ mine = [g \in Games |-> FALSE]
    /\ held = [g \in Games |-> FALSE]
    /\ shared = [g \in Games |-> IF g = Runner THEN MaxHp ELSE NoHp]
    /\ flight = [g \in Games |-> FALSE]
    /\ dHeld = [g \in Games |-> FALSE]
    /\ offered = [g \in Games |-> FALSE]
    /\ hitBy = NoP /\ thrown = FALSE /\ struck = {} /\ refused = FALSE /\ excused = FALSE /\ leftTo = NoP
    /\ answers = 0 /\ dmgSent = FALSE /\ loads = 0 /\ booked = [g \in Games |-> FALSE]
    /\ sOwner = Runner /\ sDead = FALSE /\ sFight = {} /\ routed = NoP /\ hops = 0 /\ cool = ~Takeover
    /\ sHp = (IF Runner = NoP THEN NoHp ELSE MaxHp) /\ sTally = FALSE /\ hoFrom = NoP /\ hoHp = MaxHp
    /\ worn = FALSE /\ wFrom = [g \in Games |-> NoP] /\ wBase = [g \in Games |-> 0] /\ sFrom = NoP
    /\ late = [g \in Games |-> FALSE] /\ heard = [g \in Games |-> MaxHp]
    /\ c2s = [g \in Games |-> << >>]
    /\ s2c = [g \in Games |-> << >>]

-----------------------------------------------------------------------------
(* ---- a death in g's own world ---- *)

\* The NPC dies in g's world by a blow there: known dead, reported (WorldSync ReportFalling/ReportDeaths). A kill by our
\* player claims it first (KilledByUs -> NpcSync::OnLocalInteraction), so the server notes us fighting it.
DiesHere(g) ==
    /\ dead' = [dead EXCEPT ![g] = TRUE]
    /\ known' = [known EXCEPT ![g] = TRUE]
    /\ mine' = [mine EXCEPT ![g] = TRUE]

-----------------------------------------------------------------------------
(* ---- the players ---- *)

\* g's player hits the NPC (WorldSync HitWatcher -> CopyWatch, NpcSync::OnLocalInteraction). Never a ghost: shots pass a
\* ghost by (BlastShield.h:22-23). On the NPC g runs, or one nobody runs as g knows, the blow is real here, and the claim
\* keeps (or asks for) it. On a copy the drop is kept and sent as numbered damage after the takeover claim (CopyHealth.h:
\* 33-40, Server.cpp's claim ahead of the damage); a lethal blow on a copy is not given back (CopyHealth.h:25), its death
\* reported with it.
Hit(g) ==
    /\ g \in Hitters /\ hitBy = NoP
    /\ inWorld[g] /\ near[g] /\ ~dead[g] /\ ghost[g] = "off"
    /\ hitBy' = g
    /\ struck' = Struck("hit")
    /\ hp' = [hp EXCEPT ![g] = @ - 1]
    /\ LET dies == hp[g] = 1 IN
       IF Copy(g)
          THEN /\ flight' = [flight EXCEPT ![g] = TRUE]
               /\ dmgSent' = TRUE
               /\ c2s' = Send(g, <<MClaim("hit"), MDamage>> \o (IF dies THEN <<MDeath>> ELSE << >>))
               /\ IF dies THEN DiesHere(g) ELSE UNCHANGED <<dead, known, mine>>
          ELSE /\ c2s' = Send(g, <<MClaim("hit")>> \o (IF dies THEN <<MDeath>> ELSE << >>))
               /\ IF dies THEN DiesHere(g) ELSE UNCHANGED <<dead, known, mine>>
               /\ UNCHANGED <<flight, dmgSent>>
    /\ booked' = IF "handoffhit" \in Fixes /\ view[g] = NoP /\ hp[g] > 1 THEN [booked EXCEPT ![g] = TRUE] ELSE booked
    /\ UNCHANGED <<inWorld, near, view, letGo, ghost, held, shared, dHeld, offered, thrown, refused, excused, leftTo, answers,
                   loads, srv, s2c>>

\* g's player's grenade goes off beside the NPC in g's world, and is reported (WeaponFire's throw watch, RemoteEdits::
\* ReportGate). On what g runs (or nobody does) its blow is real, and our player's hit claims it (CopyHealth::After,
\* CopyHealth.h:365-377 -> NpcSync::OnLocalInteraction, WorldSync.cpp:3586-3601). On a copy it is the owner's to deal
\* (CopyHealth::OwnersToDeal, blastThere): not sent as our damage, and the drop is given back only by the runner's next
\* health report (HealthToSet sets the copy to the runner's word, CopyWatch's "ours, but a throw's: its own game deals it"
\* leaves the engine's drop on the copy until then: the rig, 2026-12-04). One that kills the copy at once is not given back
\* (CopyHealth.h:25), its death reported as our kill (a claim first). (Up to 2026-12-05 the model gave the drop back at
\* once; the rig's takeovers showed the copy still had it when its claim took the NPC over.)
Throw(g) ==
    /\ g \in Throwers /\ ~thrown
    /\ inWorld[g] /\ near[g]
    /\ thrown' = TRUE
    /\ struck' = Struck("grenade")
    /\ LET dies == ~dead[g] /\ ghost[g] = "off" /\ hp[g] <= GrenadeDmg
           real == ~dead[g] /\ ghost[g] = "off" /\ ~Copy(g)
           kept == ~dead[g] /\ ghost[g] = "off"
       IN /\ hp' = IF kept THEN [hp EXCEPT ![g] = Max0(@ - GrenadeDmg)] ELSE hp
          /\ c2s' = Send(g, <<MBlast>> \o (IF dies THEN <<MClaim("hit"), MDeath>> ELSE IF real THEN <<MClaim("hit")>> ELSE << >>))
          /\ IF dies THEN DiesHere(g) ELSE UNCHANGED <<dead, known, mine>>
          \* The drop kept on a copy after our hit's claim went out (CopyHealth: ownersBlow later than a hit in flight).
          /\ late' = IF Copy(g) /\ kept /\ flight[g] THEN [late EXCEPT ![g] = TRUE] ELSE late
          /\ UNCHANGED heard
    /\ leftTo' = IF Copy(g) THEN view[g] ELSE NoP
    /\ UNCHANGED <<inWorld, near, view, letGo, ghost, held, shared, flight, dHeld, offered, hitBy, refused, excused,
                   answers, dmgSent, loads, booked, srv, s2c>>

\* A blow in the runner's own world that no player struck (Wear): an NPC's or a companion's, a burn. Only the runner's
\* game deals it; the copies follow its health reports (ShareHealth, at most every HealthShare::THROTTLE: here, any time
\* later or never, as the owners message may come first). One that kills is reported as any death there.
WearBlow(g) ==
    /\ Wear /\ ~worn
    /\ view[g] = g /\ inWorld[g] /\ near[g] /\ ~dead[g] /\ ~known[g] /\ ghost[g] = "off"
    /\ worn' = TRUE
    /\ struck' = Struck("wear")
    /\ hp' = [hp EXCEPT ![g] = @ - 1]
    /\ IF hp[g] = 1
          THEN /\ DiesHere(g)
               /\ c2s' = Send(g, <<MDeath>>)
          ELSE UNCHANGED <<dead, known, mine, c2s>>
    /\ UNCHANGED <<inWorld, near, view, letGo, ghost, held, shared, flight, dHeld, offered, hitBy, thrown, refused, excused,
                   leftTo, answers, dmgSent, loads, booked, srv, wFrom, wBase, sFrom, s2c>>

\* g's player goes through a door (a loading screen): g handles nothing until it is over, and comes out away from the NPC.
\* The runner leaving with another game's blast still on its way to it: DESIGN.md's known limit ("an NPC whose game is in
\* a loading screen when the report comes takes no blow from it"), excused (bookkeeping only), whether the report then
\* finds it in the loading screen or released (SrvBlast excuses one the server forwards while the runner is away).
BlastOnWay(g) == (\E q \in Games \ {g} : \E i \in 1..Len(c2s[q]) : c2s[q][i].t = "blast")
                 \/ (\E i \in 1..Len(s2c[g]) : s2c[g][i].t = "blast")
Load(g) ==
    /\ g \in Loaders /\ loads = 0
    /\ inWorld[g] /\ near[g]
    /\ loads' = 1
    /\ inWorld' = [inWorld EXCEPT ![g] = FALSE]
    /\ excused' = (excused \/ (view[g] = g /\ BlastOnWay(g)))
    /\ UNCHANGED <<near, view, letGo, hp, dead, ghost, known, mine, held, shared, flight, dHeld, offered,
                   hitBy, thrown, struck, refused, leftTo, answers, dmgSent, booked, srv, c2s, s2c>>

EndLoad(g) ==
    /\ ~inWorld[g]
    /\ inWorld' = [inWorld EXCEPT ![g] = TRUE]
    /\ near' = [near EXCEPT ![g] = FALSE]
    /\ ghost' = [ghost EXCEPT ![g] = "off"]  \* unloaded: the ledger takes it off when it loads again
    /\ UNCHANGED <<view, letGo, hp, dead, known, mine, held, shared, flight, dHeld, offered, blows, srv, c2s, s2c>>

-----------------------------------------------------------------------------
(* ---- each game's own steps ---- *)

\* The NPC g runs is not loaded in g's world: released (NpcSync, the owned NPCs not loaded: 873-893; not one dying,
\* NpcHold), and forgotten here at once (letGoAt).
CanRelease(g) == inWorld[g] /\ view[g] = g /\ ~near[g]
\* Fixes "handover" and "lastword": the game that stops running it reports the health it has not shared yet
\* (HealthShare::Book::Final: WorldSync::BeforeOwners on a takeover, WorldSync::LastWords ahead of NpcSync's release).
FinalShare(g) == ("handover" \in Fixes \/ "lastword" \in Fixes) /\ view[g] = g /\ ~dead[g] /\ ~known[g] /\ hp[g] # shared[g]
Release(g) ==
    /\ CanRelease(g)
    /\ view' = [view EXCEPT ![g] = NoP]
    /\ letGo' = [letGo EXCEPT ![g] = TRUE]
    /\ shared' = [shared EXCEPT ![g] = NoHp]
    \* Fix "handover": what it lost since its last share goes out first, read before it unloaded (HealthShare::Book's
    \* latest reading, WorldSync::ShareLast), and is passed on to the copies: the next runner's starts from it.
    /\ c2s' = Send(g, (IF FinalShare(g) THEN <<MHealth(hp[g])>> ELSE << >>) \o <<MRelease>>)
    /\ UNCHANGED <<inWorld, near, hp, dead, ghost, known, mine, held, flight, dHeld, offered, blows, srv, s2c>>

\* Nobody runs it as g knows, it stands loaded here, and g's ledger doesn't have it dead (SessionDeaths::MayClaim): g
\* offers to run it (NpcSync, NpcClaims::Book::Offer).
CanOffer(g) == g \in Claimers /\ inWorld[g] /\ near[g] /\ view[g] = NoP /\ ~dead[g] /\ ~known[g] /\ ~offered[g]
Offer(g) ==
    /\ CanOffer(g)
    /\ offered' = [offered EXCEPT ![g] = TRUE]
    /\ c2s' = Send(g, <<MClaim("offer")>>)
    /\ UNCHANGED <<inWorld, near, view, letGo, hp, dead, ghost, known, mine, held, shared, flight, dHeld, blows, srv, s2c>>

\* The health of the NPC g runs, when it changed since the session last heard it (WorldSync ShareHealth: only those we
\* run, alive, not known dead).
CanShare(g) == inWorld[g] /\ near[g] /\ view[g] = g /\ ~dead[g] /\ ~known[g] /\ hp[g] # shared[g]
ShareHealth(g) ==
    /\ CanShare(g)
    /\ shared' = [shared EXCEPT ![g] = hp[g]]
    /\ c2s' = Send(g, <<MHealth(hp[g])>>)
    /\ UNCHANGED <<inWorld, near, view, letGo, hp, dead, ghost, known, mine, held, flight, dHeld, offered, blows, srv, s2c>>

\* A ghost of ours comes off: BlastShield::HOLD (1 s and 10 frames) is over and setghost 0 is sent (WeaponFire Frame ->
\* Unshield); it reads off a frame later.
GhostEnds(g) ==
    /\ inWorld[g] /\ ghost[g] = "on"
    /\ ghost' = [ghost EXCEPT ![g] = "ending"]
    /\ UNCHANGED <<inWorld, near, view, letGo, hp, dead, known, mine, held, shared, flight, dHeld, offered, blows, srv, c2s, s2c>>

GhostLands(g) ==
    /\ inWorld[g] /\ ghost[g] = "ending"
    /\ ghost' = [ghost EXCEPT ![g] = "off"]
    /\ UNCHANGED <<inWorld, near, view, letGo, hp, dead, known, mine, held, shared, flight, dHeld, offered, blows, srv, c2s, s2c>>

\* The console's kill for a reported death (WorldSync TryKill, 462-578). Not loaded here: held, killed when it loads. A
\* ghost of ours: on main the kill is made and passes for applied, but a ghost is no actor a kill lands on: knocked down,
\* it gets up alive (PR 795, the rig at Drumlin Diner). Fix "ghostwait" (PR 795: CopyKill::WaitsForGhost, WeaponFire::
\* GhostOfOurs): the death waits, held, and the ghost is taken off (EndShield).
TryKill(g) ==
    IF ~near[g] THEN /\ held' = [held EXCEPT ![g] = TRUE]
                     /\ UNCHANGED <<dead, ghost>>
    ELSE IF dead[g] THEN /\ held' = [held EXCEPT ![g] = FALSE]
                         /\ UNCHANGED <<dead, ghost>>
    ELSE IF ghost[g] # "off"
         THEN IF "ghostwait" \in Fixes
                 THEN /\ held' = [held EXCEPT ![g] = TRUE]
                      /\ ghost' = [ghost EXCEPT ![g] = IF @ = "on" THEN "ending" ELSE @]
                      /\ UNCHANGED dead
                 ELSE /\ held' = [held EXCEPT ![g] = FALSE]   \* "killed", knocked down only
                      /\ UNCHANGED <<dead, ghost>>
    ELSE /\ dead' = [dead EXCEPT ![g] = TRUE]
         /\ held' = [held EXCEPT ![g] = FALSE]
         /\ UNCHANGED ghost

\* A held death tried again (WorldSync's sweep of `reports`).
CanRetryDeath(g) == inWorld[g] /\ held[g] /\ near[g] /\ ~(ghost[g] # "off" /\ "ghostwait" \in Fixes)
RetryDeath(g) ==
    /\ CanRetryDeath(g)
    /\ TryKill(g)
    /\ UNCHANGED <<inWorld, near, view, letGo, hp, known, mine, shared, flight, dHeld, offered, blows, srv, c2s, s2c>>

\* A friend's damage: taken off, held, or refused (DamageHold::Decide, DamageHold.h:82-112; WorldSync TakeDamage 2723).
\* Taken off the NPC we run, it can kill it: that death names the friend and is reported (NpcHold CreditOf).
Decide(g) ==
    IF dead[g] \/ known[g] THEN "dead"
    ELSE IF Copy(g) THEN "notrunner"
    ELSE IF view[g] = NoP THEN (IF letGo[g] THEN "notrunner" ELSE "hold")
    ELSE IF ~near[g] THEN "hold"
    ELSE "applied"

TakeDamage(g) ==
    LET d == Decide(g) IN
    /\ dHeld' = [dHeld EXCEPT ![g] = d = "hold"]
    /\ IF d = "applied"
          THEN /\ hp' = [hp EXCEPT ![g] = @ - 1]
               /\ IF hp[g] = 1
                     THEN /\ DiesHere(g)
                          /\ c2s' = Send(g, <<MAnswer(d), MDeath>>)
                     ELSE /\ UNCHANGED <<dead, known, mine>>
                          /\ c2s' = Send(g, <<MAnswer(d)>>)
          ELSE /\ UNCHANGED <<hp, dead, known, mine>>
               /\ c2s' = IF d = "hold" THEN c2s ELSE Send(g, <<MAnswer(d)>>)

CanRetryDamage(g) == inWorld[g] /\ dHeld[g] /\ Decide(g) # "hold"
RetryDamage(g) ==
    /\ CanRetryDamage(g)
    /\ TakeDamage(g)
    /\ UNCHANGED <<inWorld, near, view, letGo, ghost, held, shared, flight, offered, blows, srv, s2c>>

\* Held for DamageHold::HOLD (15 s in the world): refused as held too long.
ExpireDamage(g) ==
    /\ inWorld[g] /\ dHeld[g]
    /\ dHeld' = [dHeld EXCEPT ![g] = FALSE]
    /\ c2s' = Send(g, <<MAnswer("held")>>)
    /\ UNCHANGED <<inWorld, near, view, letGo, hp, dead, ghost, known, mine, held, shared, flight, offered, blows, srv, s2c>>

\* Our own report of its death not taken: another game still runs it NOT_TAKEN_AFTER (5 s) on (SessionDeaths StillRun,
\* WorldSync 860-885): forgotten as dead here. 5 s is far longer than a round trip: the report has reached the server, and
\* what the server sent back is heard first (Session.cpp's receive comes ahead of WorldSync's sweep, once a second).
CanStillRun(g) == inWorld[g] /\ known[g] /\ mine[g] /\ Copy(g) /\ s2c[g] = << >> /\ \A i \in 1..Len(c2s[g]) : c2s[g][i].t # "death"
StillRun(g) ==
    /\ CanStillRun(g)
    /\ known' = [known EXCEPT ![g] = FALSE]
    /\ mine' = [mine EXCEPT ![g] = FALSE]
    /\ held' = [held EXCEPT ![g] = FALSE]
    /\ UNCHANGED <<inWorld, near, view, letGo, hp, dead, ghost, shared, flight, dHeld, offered, blows, srv, c2s, s2c>>

\* A copy that lies dead here while its runner's game has it alive (its states say so) is raised (WorldSync RaiseCopies),
\* to the health it stands at there.
CanRaise(g) == inWorld[g] /\ near[g] /\ dead[g] /\ ~known[g] /\ Copy(g) /\ ~dead[view[g]]
Raise(g) ==
    /\ CanRaise(g)
    /\ dead' = [dead EXCEPT ![g] = FALSE]
    /\ hp' = [hp EXCEPT ![g] = hp[view[g]]]
    /\ UNCHANGED <<inWorld, near, view, letGo, ghost, known, mine, held, shared, flight, dHeld, offered, blows, srv, c2s, s2c>>

-----------------------------------------------------------------------------
(* ---- the server ---- *)

SrvHead(g) == Head(c2s[g])
SrvPop(g) == c2s' = [c2s EXCEPT ![g] = Tail(@)]
SrvBusy(g, t) == c2s[g] # << >> /\ SrvHead(g).t = t

\* A grant: the owners to everyone (sendOwners(changed, 0)); the old runner noted fighting it (noteRan); the cooldown
\* starts (`since`, 3521).
Grant(g) ==
    /\ sOwner' = g
    /\ cool' = TRUE
    /\ sFight' = IF sOwner # NoP THEN sFight \cup {sOwner} ELSE sFight
    /\ s2c' = ToAll(<<MOwners(g)>>)
    \* HandOverBlows::Book::HandedOver: a takeover from a runner whose health the server has (npcHealths) keeps that
    \* health, less what the old runner took off of the new runner's own hits since (those stand on its copy already).
    /\ sTally' = FALSE
    /\ IF sOwner \notin {NoP, g} /\ sHp # NoHp
          THEN /\ hoFrom' = sOwner
               /\ hoHp' = Max0(sHp - (IF sTally /\ g = hitBy THEN 1 ELSE 0))
          ELSE /\ hoFrom' = NoP
               /\ UNCHANGED hoHp
    \* Fix "lastword" (TakeoverWord::Book::Granted): a takeover from a runner: its next reports go to the new runner alone.
    /\ sFrom' = IF "lastword" \in Fixes /\ sOwner \notin {NoP, g} THEN sOwner ELSE NoP
    /\ UNCHANGED sHp

\* kClaimActors (handleClaims, Server.cpp:3391-3533). A hit's claim notes the player fighting it (3487). The dead are
\* claimed by nobody: a joiner's offer is answered with the death again once it has kept offering for aliveAgainGrace
\* (remindDead 2374-2433: never the host's game, and never at a lone hit's claim). Nobody runs it: granted. Another runs
\* it: a hit takes it over past the cooldown (3514), else the claimer is told who runs it (3528-3532). The runner's own
\* hit's claim starts the cooldown again (3505-3509).
SrvClaim(g) ==
    /\ SrvBusy(g, "claim")
    /\ SrvPop(g)
    /\ LET r == SrvHead(g).w
           fight == IF r = "hit" THEN sFight \cup {g} ELSE sFight IN
       IF sDead
          THEN /\ s2c' = IF r = "offer" /\ g # Host THEN To(g, <<MDied>>) ELSE s2c
               /\ UNCHANGED <<sOwner, sFight, cool, sHp, sTally, hoFrom, hoHp, sFrom>>
       ELSE IF sOwner = g
          THEN /\ sFight' = fight
               /\ cool' = (cool \/ r = "hit")
               /\ UNCHANGED <<sOwner, s2c, sHp, sTally, hoFrom, hoHp, sFrom>>
       ELSE IF sOwner = NoP \/ (r = "hit" /\ ~cool)
          THEN Grant(g)
       ELSE /\ sFight' = fight
            /\ s2c' = To(g, <<MOwners(sOwner)>>)
            /\ UNCHANGED <<sOwner, cool, sHp, sTally, hoFrom, hoHp, sFrom>>
    /\ UNCHANGED <<game, blows, sDead, routed, hops, worn, wFrom, wBase>>

\* kReleaseActors (handleRelease 4132-4156): only from the runner; noted fighting it; nobody's, told to everyone.
SrvRelease(g) ==
    /\ SrvBusy(g, "release")
    /\ SrvPop(g)
    /\ IF sOwner = g
          THEN /\ sOwner' = NoP
               /\ sFight' = sFight \cup {g}
               /\ s2c' = ToAll(<<MOwners(NoP)>>)
               /\ sHp' = NoHp   \* npcHealths.Forget: its next runner reports its own
          ELSE UNCHANGED <<sOwner, sFight, s2c, sHp>>
    /\ UNCHANGED <<game, blows, sDead, routed, hops, cool, sTally, hoFrom, hoHp>>

\* kReportDamage (handleHealth 2650-2727): dead for the session, nobody runs it, or the sender runs it now: answered at
\* once; else sent on to the runner on record (routedDamage).
SrvDamage(g) ==
    /\ SrvBusy(g, "damage")
    /\ SrvPop(g)
    /\ sFight' = sFight \cup {g}
    /\ IF sDead THEN /\ s2c' = To(g, <<MAnswer("dead")>>)
                     /\ UNCHANGED <<routed, hops>>
       ELSE IF sOwner = NoP THEN /\ s2c' = To(g, <<MAnswer("nobody")>>)
                                 /\ UNCHANGED <<routed, hops>>
       ELSE IF sOwner = g THEN /\ s2c' = To(g, <<MAnswer("yours")>>)
                               /\ UNCHANGED <<routed, hops>>
       ELSE /\ routed' = sOwner
            /\ hops' = 0
            /\ s2c' = To(sOwner, <<MDamaged(g)>>)
    /\ UNCHANGED <<game, blows, sOwner, sDead, cool, sHp, sTally, hoFrom, hoHp>>

\* kReportDamage not numbered (fix "handoffhit"): sent on to the runner on record, if another game; never answered.
SrvDamageU(g) ==
    /\ SrvBusy(g, "damageu")
    /\ SrvPop(g)
    /\ sFight' = sFight \cup {g}
    /\ s2c' = IF ~sDead /\ sOwner \notin {NoP, g} THEN To(sOwner, <<MDamagedU(SrvHead(g).h)>>) ELSE s2c
    /\ UNCHANGED <<game, blows, sOwner, sDead, routed, hops, cool, sHp, sTally, hoFrom, hoHp>>

\* kReportDamageAnswer (handleDamageAnswer 2756-2817): only from the game it went to. A refusal from a game that no longer
\* runs it, or a "not the runner", is judged by who runs it now: dead, sent on to the runner on record (MAX_HOPS 2),
\* nobody, or the hitter itself.
SrvAnswer(g) ==
    /\ SrvBusy(g, "answer")
    /\ SrvPop(g)
    /\ IF routed # g
          THEN UNCHANGED <<s2c, routed, hops>>
          ELSE LET w == SrvHead(g).w IN
               IF w # "applied" /\ (w = "notrunner" \/ sOwner # g) /\ ~sDead /\ sOwner \notin {NoP, g, hitBy} /\ hops < 2
                  THEN /\ routed' = sOwner
                       /\ hops' = hops + 1
                       /\ s2c' = To(sOwner, <<MDamaged(hitBy)>>)
                  ELSE LET out == IF w = "applied" \/ ~(w = "notrunner" \/ sOwner # g) THEN w
                                  ELSE IF sDead THEN "dead"
                                  ELSE IF sOwner = NoP THEN "nobody"
                                  ELSE IF sOwner = hitBy THEN "yours"
                                  ELSE IF sOwner # g THEN "nobody"
                                  ELSE w IN
                       /\ routed' = NoP
                       /\ s2c' = To(hitBy, <<MAnswer(out)>>)
                       /\ UNCHANGED hops
    \* HandOverBlows::Book::Applied: the runner took the hitter's damage off since the health it last shared; the old runner
    \* took the new runner's off after the takeover: the converted health is lowered by it.
    /\ LET applied == routed = g /\ SrvHead(g).w = "applied" IN
       /\ sTally' = (sTally \/ (applied /\ sOwner = g))
       /\ hoHp' = IF applied /\ hoFrom = g /\ sOwner = hitBy THEN Max0(hoHp - 1) ELSE hoHp
    /\ UNCHANGED <<game, blows, sOwner, sDead, sFight, cool, sHp, hoFrom>>

\* kReportHealth (handleHealth 2729-2745): dropped for the dead, and from any game but the runner on record (stale);
\* passed on to the others.
SrvHealth(g) ==
    /\ SrvBusy(g, "health")
    /\ SrvPop(g)
    /\ LET h == SrvHead(g).h
           stale == ~sDead /\ sOwner \notin {NoP, g}
           convert == stale /\ "handover" \in Fixes /\ hoFrom = g
           word == stale /\ "lastword" \in Fixes /\ sFrom = g IN
       \* Fix "handover" (HandOverBlows::Book::Stale): a stale report from the game a takeover took it from is what it
       \* took off since: sent to the runner as damage, not numbered.
       \* Fix "lastword" (TakeoverWord::Book::Forward, Server.cpp's handleHealth): a stale report from the game a takeover
       \* took it from goes to the new runner alone, as that game's last word.
       /\ s2c' = IF sDead THEN s2c
                 ELSE IF word THEN To(sOwner, <<MWord(g, h)>>)
                 ELSE IF stale THEN (IF convert /\ hoHp > h THEN To(sOwner, <<MDamagedU(hoHp - h)>>) ELSE s2c)
                 ELSE ToOthers(g, <<MHealth(h)>>)
       /\ hoHp' = IF convert /\ h < hoHp THEN h ELSE hoHp
       /\ sHp' = IF ~sDead /\ sOwner = g THEN h ELSE sHp
       /\ sTally' = IF ~sDead /\ sOwner = g THEN FALSE ELSE sTally
    /\ UNCHANGED <<game, blows, sOwner, sDead, sFight, routed, hops, cool, hoFrom>>

\* kReportDeath (handleDeath 2497-2629): dead already: no news (2511). From a game that doesn't run it and wasn't fighting
\* it: dropped (2555-2570). Else dead for the session, its ownership ended and told to everyone (2613-2615), then the
\* death to everyone else (2622).
SrvDeath(g) ==
    /\ SrvBusy(g, "death")
    /\ SrvPop(g)
    /\ IF sDead \/ (sOwner \notin {NoP, g} /\ g \notin sFight)
          THEN UNCHANGED <<sDead, sOwner, s2c>>
          ELSE /\ sDead' = TRUE
               /\ sOwner' = NoP
               /\ s2c' = IF sOwner # NoP
                            THEN [q \in Games |-> s2c[q] \o <<MOwners(NoP)>> \o (IF q = g THEN << >> ELSE <<MDied>>)]
                            ELSE ToOthers(g, <<MDied>>)
    /\ UNCHANGED <<game, blows, sFight, routed, hops, cool, sHp, sTally, hoFrom, hoHp>>

\* kReportExplosion (handleExplosion 4822-4865): to everyone else, reliable. When the runner on record, or the game the
\* thrower left the blow to, is away through a loading screen (on it, or out of it elsewhere, released or not), its blow
\* is DESIGN.md's known limit ("an NPC whose game is in a loading screen when the report comes takes no blow from it"):
\* excused (bookkeeping only).
SrvBlast(g) ==
    /\ SrvBusy(g, "blast")
    /\ SrvPop(g)
    /\ s2c' = ToOthers(g, <<MBlast>>)
    /\ excused' = (excused \/ ("grenade" \in struck /\ \E q \in {sOwner, leftTo} \ {NoP, g} : ~(inWorld[q] /\ near[q])))
    /\ UNCHANGED <<game, hitBy, thrown, struck, refused, leftTo, answers, dmgSent, loads, booked, srv>>

-----------------------------------------------------------------------------
(* ---- a game hears the server (Session.cpp's receive, in the world) ---- *)

Hears(g, t) == inWorld[g] /\ s2c[g] # << >> /\ Head(s2c[g]).t = t
Pop(g) == s2c' = [s2c EXCEPT ![g] = Tail(@)]
Got(g) == Head(s2c[g])

\* kActorOwners (NpcSync::ApplyOwners 2604-2688, WorldSync::OnActorOwners 3413-3437). A ghost of ours whose NPC is no
\* longer another game's comes off (StopMirroring -> WeaponFire::EndShield; WeaponFire Frame 2274-2281). A game named
\* runner means it lives: a death we know of from another game's word is forgotten (SessionDeaths OnOwned; one our own
\* game reported a moment ago is kept, OWNED_CROSSING).
RecvOwners(g) ==
    /\ Hears(g, "owners")
    /\ Pop(g)
    /\ LET p == Got(g).p IN
       /\ view' = [view EXCEPT ![g] = p]
       /\ offered' = [offered EXCEPT ![g] = FALSE]
       /\ shared' = [shared EXCEPT ![g] = NoHp]
       /\ ghost' = [ghost EXCEPT ![g] = IF @ = "on" /\ p \in {g, NoP} THEN "ending" ELSE @]
       /\ IF p # NoP /\ known[g] /\ ~mine[g]
             THEN /\ known' = [known EXCEPT ![g] = FALSE]
                  /\ held' = [held EXCEPT ![g] = FALSE]
             ELSE UNCHANGED <<known, held>>
       \* Fix "handoffhit": a hit booked while nobody ran it goes to the game named now as damage, not numbered (ours: it
       \* was real here; WorldSync::OnOwnersChanged, UnrunBlows::Book). Dead here meanwhile: its death was reported with it.
       \* Fix "handover": the NPC we ran, now another's: its health not shared yet goes out (WorldSync::ShareLast); the
       \* server turns it into damage for the new runner (HandOverBlows::Book).
       /\ LET sendHit == booked[g] /\ p \notin {NoP, g} /\ ~dead[g]
              final == p # g /\ FinalShare(g) IN
          /\ booked' = IF booked[g] /\ p # NoP THEN [booked EXCEPT ![g] = FALSE] ELSE booked
          /\ c2s' = Send(g, (IF final THEN <<MHealth(hp[g])>> ELSE << >>) \o (IF sendHit THEN <<MDamageU(1)>> ELSE << >>))
       \* Fix "lastword" (WorldSync::BeforeOwners, HandOverWord::Book::TookOver): ours now, taken over from the game our
       \* table named: our health now and our hit's damage still unanswered (CopyWatch::OnWay), for that game's last word.
       \* A grenade's drop our copy kept after our claim went out (late) is none that game dealt: then its last report
       \* here, if higher (CopyWatch::WordBeforeLateBlow).
       /\ IF "lastword" \in Fixes /\ p = g /\ view[g] \notin {g, NoP} /\ near[g] /\ ~dead[g] /\ ~known[g]
             THEN LET own == hp[g] + (IF flight[g] THEN 1 ELSE 0) IN
                  /\ wFrom' = [wFrom EXCEPT ![g] = view[g]]
                  /\ wBase' = [wBase EXCEPT ![g] = IF late[g] /\ flight[g] /\ heard[g] > own THEN heard[g] ELSE own]
             ELSE /\ wFrom' = [wFrom EXCEPT ![g] = NoP]
                  /\ UNCHANGED wBase
    \* Our claim is answered (granted, or refused with the owners): a blast of ours after it is late no longer.
    /\ late' = [late EXCEPT ![g] = FALSE]
    /\ UNCHANGED <<inWorld, near, letGo, hp, dead, mine, dHeld, flight, hitBy, thrown, struck, refused, excused, leftTo, answers,
                   dmgSent, loads, srv, worn, sFrom, heard>>

\* kActorDamaged not numbered (fixes "handoffhit", "handover"): taken off the NPC we run (WorldSync TakeDamage with seq
\* 0: no answer), and its death reported; anywhere else it is lost.
RecvDamagedU(g) ==
    /\ Hears(g, "damagedu")
    /\ Pop(g)
    /\ LET d == Got(g).h IN
       IF Decide(g) = "applied"
          THEN /\ hp' = [hp EXCEPT ![g] = Max0(@ - d)]
               /\ IF hp[g] <= d
                     THEN /\ DiesHere(g)
                          /\ c2s' = Send(g, <<MDeath>>)
                     ELSE UNCHANGED <<dead, known, mine, c2s>>
          ELSE UNCHANGED <<hp, dead, known, mine, c2s>>
    /\ UNCHANGED <<inWorld, near, view, letGo, ghost, held, shared, flight, dHeld, offered, blows, srv>>

\* kActorDamaged: a friend's hit on the NPC (WorldSync::ApplyRemoteDamage 3333 -> TakeDamage).
RecvDamaged(g) ==
    /\ Hears(g, "damaged")
    /\ Pop(g)
    /\ TakeDamage(g)
    /\ UNCHANGED <<inWorld, near, view, letGo, ghost, held, shared, flight, offered, blows, srv>>

\* kDamageAnswer (CopyWatch::Answered 500-536): applied, or the NPC ours now: the drop stands. Refused: given back to
\* the copy (or owed to it while it is dead or unloaded).
RecvAnswer(g) ==
    /\ Hears(g, "answer")
    /\ Pop(g)
    /\ answers' = answers + 1
    /\ flight' = [flight EXCEPT ![g] = FALSE]
    /\ LET w == Got(g).w
           keep == w \in {"applied", "yours"} \/ view[g] = g
           give == ~keep /\ ~dead[g] IN   \* (dead here, it is owed and never seen alive again: the drop stands)
       /\ refused' = (refused \/ give)
       /\ hp' = IF give /\ near[g] /\ hp[g] < MaxHp THEN [hp EXCEPT ![g] = @ + 1] ELSE hp
       \* Fix "lastword" (HandOverWord::Book::Applied): taken off by the old runner, the hit is in its last word.
       /\ wBase' = IF w = "applied" /\ wFrom[g] # NoP THEN [wBase EXCEPT ![g] = Max0(@ - 1)] ELSE wBase
    /\ UNCHANGED <<inWorld, near, view, letGo, dead, ghost, known, mine, held, shared, dHeld, offered,
                   hitBy, thrown, struck, excused, leftTo, dmgSent, loads, booked, srv, c2s, worn, wFrom, sFrom>>

\* Fix "lastword": the old runner's word on the NPC our hit took over from it (WorldSync::TakeOldRunnersWord,
\* HandOverWord::Book::Word). What it says beyond our health as we took it over (and our hit it never took off) is taken
\* off, and can kill it (reported); it never raises ours. Anywhere else, or from another game, it is dropped.
RecvWord(g) ==
    /\ Hears(g, "word")
    /\ Pop(g)
    /\ LET h == Got(g).h
           d == wBase[g] - h
           take == view[g] = g /\ wFrom[g] = Got(g).p /\ near[g] /\ ~dead[g] /\ ~known[g] /\ wBase[g] > h IN
       IF take
          THEN /\ hp' = [hp EXCEPT ![g] = Max0(@ - d)]
               /\ wBase' = [wBase EXCEPT ![g] = h]
               /\ IF hp[g] <= d
                     THEN /\ DiesHere(g)
                          /\ c2s' = Send(g, <<MDeath>>)
                     ELSE UNCHANGED <<dead, known, mine, c2s>>
          ELSE UNCHANGED <<hp, dead, known, mine, c2s, wBase>>
    /\ UNCHANGED <<inWorld, near, view, letGo, ghost, held, shared, flight, dHeld, offered, blows, srv, worn, wFrom, sFrom>>

\* kActorHealth on a copy (WorldSync's health apply, CopyWatch::HealthToSet): the runner's word less our hits in flight
\* (CopyHealth.h:36-38). Dropped for one we know dead (DropHealth) and for one we run. Suggested fix "lateblast" (not in
\* the code; README finding 5): our grenade's drop, kept on the copy after our hit's claim went out, stays off until the
\* owners answer the claim (the runner deals the blast only if it refused it, and its reports after that have it).
RecvHealth(g) ==
    /\ Hears(g, "health")
    /\ Pop(g)
    /\ LET h == Got(g).h - (IF flight[g] THEN 1 ELSE 0) - (IF "lateblast" \in Fixes /\ late[g] THEN GrenadeDmg ELSE 0)
           takes == Copy(g) /\ near[g] /\ ~dead[g] /\ ~known[g] IN
       /\ hp' = IF takes THEN [hp EXCEPT ![g] = IF h >= 1 THEN h ELSE 1] ELSE hp
       /\ heard' = IF takes THEN [heard EXCEPT ![g] = Got(g).h] ELSE heard
       /\ UNCHANGED late
    /\ UNCHANGED <<inWorld, near, view, letGo, dead, ghost, known, mine, held, shared, flight, dHeld, offered, blows, srv, c2s>>

\* kActorDied (Session.cpp:772-781 -> WorldSync::ApplyRemoteDeath 3162, TakeDeath 580-610): news: known dead, and the
\* kill (TryKill), held if it can't be made yet. Known already: the session's reminder kills a copy alive here after all,
\* unless its death is held.
RecvDied(g) ==
    /\ Hears(g, "died")
    /\ Pop(g)
    /\ IF ~known[g]
          THEN /\ known' = [known EXCEPT ![g] = TRUE]
               /\ TryKill(g)
          ELSE /\ UNCHANGED known
               /\ IF ~held[g] /\ near[g] /\ ~dead[g] THEN TryKill(g) ELSE UNCHANGED <<held, dead, ghost>>
    /\ UNCHANGED <<inWorld, near, view, letGo, hp, mine, shared, flight, dHeld, offered, blows, srv, c2s>>

\* kExplosion (Session.cpp:716-719 -> WeaponFire::ApplyExplosion 2493-2556). Not loaded here (our player went elsewhere):
\* not set off near it, no blow (SrvBlast excuses the runner's). On what we run (or nobody does) the blow is real, and can kill it (reported,
\* no kill of ours). A copy is made a ghost of ours (ShieldNear 1971-2040: every copy it could kill, BlastShield::Lethal;
\* with these numbers every one), so it takes nothing.
RecvBlast(g) ==
    /\ Hears(g, "blast")
    /\ Pop(g)
    /\ IF ~near[g] \/ dead[g]
          THEN UNCHANGED <<hp, dead, known, mine, ghost, c2s>>
       ELSE IF Copy(g)
          THEN /\ ghost' = [ghost EXCEPT ![g] = "on"]
               /\ UNCHANGED <<hp, dead, known, mine, c2s>>
       ELSE IF ghost[g] # "off"
          THEN UNCHANGED <<hp, dead, known, mine, ghost, c2s>>   \* a ghost still: it passes it by
       ELSE /\ hp' = [hp EXCEPT ![g] = Max0(@ - GrenadeDmg)]
            /\ IF hp[g] <= GrenadeDmg
                  THEN /\ DiesHere(g)
                       /\ c2s' = Send(g, <<MDeath>>)
                  ELSE UNCHANGED <<dead, known, mine, c2s>>
            /\ UNCHANGED ghost
    /\ UNCHANGED <<inWorld, near, view, letGo, held, shared, flight, dHeld, offered, blows, srv>>

-----------------------------------------------------------------------------
Next ==
    \E g \in Games :
        \/ /\ \/ Hit(g) \/ Load(g) \/ EndLoad(g)
              \/ Release(g) \/ Offer(g) \/ ShareHealth(g) \/ GhostEnds(g) \/ GhostLands(g)
              \/ RetryDeath(g) \/ RetryDamage(g) \/ ExpireDamage(g) \/ StillRun(g) \/ Raise(g)
              \/ SrvRelease(g) \/ SrvDamage(g) \/ SrvDamageU(g) \/ RecvDamagedU(g) \/ SrvAnswer(g) \/ SrvHealth(g) \/ SrvDeath(g) \/ SrvBlast(g)
              \/ RecvDamaged(g) \/ RecvDied(g) \/ RecvBlast(g)
           /\ UNCHANGED <<lw, cw>>
        \/ /\ \/ WearBlow(g) \/ SrvClaim(g) \/ RecvAnswer(g) \/ RecvWord(g)
           /\ UNCHANGED cw
        \/ RecvOwners(g)
        \/ /\ \/ Throw(g) \/ RecvHealth(g)
           /\ UNCHANGED lw

Spec == Init /\ [][Next]_vars

-----------------------------------------------------------------------------
(* ---- properties ---- *)

TypeOK ==
    /\ \A g \in Games :
        /\ inWorld[g] \in BOOLEAN /\ near[g] \in BOOLEAN /\ view[g] \in Games \cup {NoP}
        /\ hp[g] \in 0..MaxHp /\ dead[g] \in BOOLEAN /\ ghost[g] \in {"off", "on", "ending"}
        /\ shared[g] \in 0..NoHp
    /\ sOwner \in Games \cup {NoP} /\ routed \in Games \cup {NoP}
    /\ struck \subseteq {"hit", "grenade", "wear"} /\ answers \in 0..2
    /\ \A g \in Games : wFrom[g] \in Games \cup {NoP} /\ wBase[g] \in 0..NoHp
    /\ sFrom \in Games \cup {NoP} /\ worn \in BOOLEAN
    /\ \A g \in Games : late[g] \in BOOLEAN /\ heard[g] \in 0..NoHp

\* Nothing is left to happen but the players' own moves: every message handled, no loading screen, no ghost, nothing held
\* that could go on, no game with something to release, offer, share, forget or raise.
Quiescent ==
    /\ routed = NoP
    /\ \A g \in Games :
        /\ c2s[g] = << >> /\ s2c[g] = << >>
        /\ inWorld[g] /\ ghost[g] = "off" /\ ~dHeld[g]
        /\ ~CanRetryDeath(g) /\ ~CanRelease(g) /\ ~CanOffer(g) /\ ~CanShare(g) /\ ~CanStillRun(g) /\ ~CanRaise(g)

\* At rest no game runs the NPC but the one the server names, and every game's table names that one.
OneRunnerAtRest == Quiescent => \A g \in Games : view[g] = g => sOwner = g
OwnersAgreeAtRest == Quiescent => \A g \in Games : view[g] = sOwner

\* Dead in every game or in none, as the session has it. A game where it isn't loaded has it dead when its ledger does
\* (its kill waits for it to load).
DeadIn(g) == IF near[g] THEN dead[g] ELSE known[g]
AliveAgreeAtRest == Quiescent => \A g \in Games : DeadIn(g) = sDead

\* Every blow struck is dealt exactly once, or refused and given back: at rest the NPC's health in the game that runs it
\* is its health less the blows the session took, and it is dead for the session exactly when they took it all. A grenade
\* whose report came to its runner away through a loading screen (DESIGN.md's known limit) may be lost: it is owed at
\* most, not at least (another game may still have dealt it, on an NPC nobody ran as it knew). The runner's own blow
\* (Wear) is owed as a hit is.
HitOwed == (IF "hit" \in struck /\ ~refused THEN 1 ELSE 0) + (IF "wear" \in struck THEN 1 ELSE 0)
OwedLeast == HitOwed + (IF "grenade" \in struck /\ ~excused THEN GrenadeDmg ELSE 0)
OwedMost == HitOwed + (IF "grenade" \in struck THEN GrenadeDmg ELSE 0)
BlowOnceAtRest ==
    Quiescent =>
        IF OwedLeast >= MaxHp THEN sDead
        ELSE IF sDead THEN OwedMost >= MaxHp
        ELSE sOwner # NoP => hp[sOwner] \in {MaxHp - OwedLeast, MaxHp - OwedMost}

\* Every numbered damage is answered once: never twice, and at rest once.
DamageAnsweredOnce == answers <= 1 /\ (Quiescent => (dmgSent => answers = 1))
=============================================================================
