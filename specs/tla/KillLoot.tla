------------------------------ MODULE KillLoot ------------------------------
(***************************************************************************)
(* Who owns a kill and its loot: one NPC, run by one game (Runner), a copy  *)
(* of it in every other game, and one stack of shared loot in its body      *)
(* (ammo, chems, junk: LootScope's shared scope; weapons and armour are     *)
(* each game's own, LootScope.h:123-125, and so are left out).             *)
(*                                                                          *)
(* A blow kills the NPC in the striker's world: the runner's own NPC, or a  *)
(* friend's copy (a lethal blow on a copy is not given back, CopyHealth.h:  *)
(* 25), whose damage then goes to the runner. Deaths are reported, the      *)
(* server keeps the first (Server.cpp handleDeath) and every other game     *)
(* kills its reference with the console, which gives no XP. Each game's     *)
(* engine gives its own player kill XP, which Party reports for the         *)
(* friends' shares (Party.cpp TrackXp, ApplyXp). A take from a body is      *)
(* reported, numbered by the server and removed from the body in the other  *)
(* games (LootSync, Server.cpp takeContainerChange, ContainerLedger).       *)
(* Death drops (0.27.0) are each game's own and send nothing                *)
(* (DeathDrops.cpp): a body holds its loot in every game.                   *)
(*                                                                          *)
(* README.md maps every variable and action to the code (file:line).        *)
(***************************************************************************)
EXTENDS Naturals, Sequences, FiniteSets, TLC

CONSTANTS
    Players,         \* the games of the session (model values)
    Runner,          \* the game that runs the NPC
    Fighters,        \* players whose blow can kill it
    Looters,         \* players who take the loot from the body
    MaxDisconnects,  \* link failures in a run
    Fragile,         \* players whose link can fail
    NoP,             \* no player (a model value)
    Fixes            \* suggested fixes (README): a subset of {"lootcheck", "lootkeep", "xponce"}; {} is the code

VARIABLES
    \* ---- each game's world
    alive,    \* alive[g]: the NPC (the runner's, or g's copy) stands in g's world
    rHit,     \* the runner's player hit it in the runner's world (the engine's last named attacker there)
    body,     \* body[g]: the loot stack in g's copy of the body (0 or 1)
    inv,      \* inv[g]: loot stacks in g's inventory
    engXp,    \* engXp[g]: kill XP g's engine gave its player for this NPC
    xpRep,    \* xpRep[g]: that XP held to report (Party heldXp)
    shares,   \* shares[g]: friends' kill XP shares given to g's player
    lootPend, \* lootPend[g]: takes the server hasn't echoed yet, kept to send again (only the fix "lootkeep")
    ap,       \* ap[g]: container changes this game's ledger has (ContainerLedger::Ledger next)
    cState,
    \* ---- the server
    sIn, sDead, sCredit, nCredit,
    sBody,    \* the server's count of the stack in the body (only the fix "lootcheck"; the code keeps none)
    sChg,     \* the numbered container changes (Server.cpp containerChanges): who took
    c2s, s2c, nDisc

world  == <<alive, rHit, body, inv, engXp, shares>>
client == <<xpRep, lootPend, ap, cState>>
server == <<sIn, sDead, sCredit, nCredit, sBody, sChg>>
net    == <<c2s, s2c>>
vars   == <<world, client, server, net, nDisc>>

-----------------------------------------------------------------------------
Msg(t, p, l) == [t |-> t, p |-> p, l |-> l]
MDamage(p)   == Msg("damage", p, << >>)   \* kReportDamage (to the runner: kActorDamage, numbered)
MDeath(k)    == Msg("death", k, << >>)    \* kReportDeath (killerId / killed: whose kill)
MDied(k)     == Msg("died", k, << >>)     \* kActorDied
MXp(p)       == Msg("xp", p, << >>)       \* kReportXp / kPartyXp (XpGain: no NPC, no kill id)
MTake(p)     == Msg("take", p, << >>)     \* kReportContainer (a take from the body)
MChg(l)      == Msg("chg", NoP, l)        \* kContainerChanged: <<index, taker>>
MRefused     == Msg("refused", NoP, << >>)  \* fix "lootcheck": the take is refused
MHello       == Msg("hello", NoP, << >>)
\* kWelcome, then the world state: whose kill the NPC is (NoP: alive; the code's dead list says dead, the fix "xponce"
\* needs whose too), and the container changes from the ledger's next.
MWelcome(d, l) == [t |-> "welcome", p |-> d, l |-> l]

SendC(g, ms) == IF sIn[g] THEN [c2s EXCEPT ![g] = @ \o ms] ELSE c2s
HelloPending(q) == \E j \in 1..Len(c2s[q]) : c2s[q][j].t = "hello"
Reaches(q) == sIn[q] /\ cState[q] # "out" /\ ~HelloPending(q)
ToAll(ms) == [q \in Players |-> IF Reaches(q) THEN s2c[q] \o ms ELSE s2c[q]]
\* What the game sends with its world events: only while welcomed (Session.cpp SendWorldEvents 1338-1345; WorldSync::Reset
\* clears the rest at a drop, WorldSync.cpp:3741-3800). Party's XP report likewise (Session.cpp:1938-1941).
SendWelcomed(g, ms) == IF cState[g] = "in" THEN SendC(g, ms) ELSE c2s

RECURSIVE SumP(_, _)
SumP(f, S) == IF S = {} THEN 0 ELSE LET p == CHOOSE p \in S : TRUE IN f[p] + SumP(f, S \ {p})

-----------------------------------------------------------------------------
Init ==
    /\ alive = [g \in Players |-> TRUE]
    /\ rHit = FALSE
    /\ body = [g \in Players |-> 1]
    /\ inv = [g \in Players |-> 0]
    /\ engXp = [g \in Players |-> 0]
    /\ xpRep = [g \in Players |-> FALSE]
    /\ shares = [g \in Players |-> 0]
    /\ lootPend = [g \in Players |-> 0]
    /\ ap = [g \in Players |-> 0]
    /\ cState = [g \in Players |-> "in"]
    /\ sIn = [g \in Players |-> TRUE]
    /\ sDead = FALSE
    /\ sCredit = NoP
    /\ nCredit = 0
    /\ sBody = 1
    /\ sChg = << >>
    /\ c2s = [g \in Players |-> << >>]
    /\ s2c = [g \in Players |-> << >>]
    /\ nDisc = 0

-----------------------------------------------------------------------------
(* ---- blows and deaths ---- *)

\* The runner's player hits the NPC without killing it: the engine names them its last attacker.
RunnerHit ==
    /\ Runner \in Fighters
    /\ alive[Runner] /\ ~rHit
    /\ rHit' = TRUE
    /\ UNCHANGED <<alive, body, inv, engXp, shares, client, server, net, nDisc>>

\* The runner's player's blow kills it: the engine's kill XP (DeathWatcher ++playerKills, WorldSync.cpp:652; Party
\* TrackXp holds it, Party.cpp:829-834), and the death reported as theirs (ReportDeaths 1711-1752).
RunnerKill ==
    /\ Runner \in Fighters
    /\ cState[Runner] = "in"
    /\ alive[Runner]
    /\ alive' = [alive EXCEPT ![Runner] = FALSE]
    /\ engXp' = [engXp EXCEPT ![Runner] = @ + 1]
    /\ xpRep' = [xpRep EXCEPT ![Runner] = TRUE]
    /\ c2s' = SendWelcomed(Runner, <<MDeath(Runner)>>)
    /\ UNCHANGED <<rHit, body, inv, shares, lootPend, ap, cState, server, s2c, nDisc>>

\* A friend's lethal blow on their copy: not given back (CopyHealth.h:25), so the copy dies in their world by their
\* engine's hand, which gives them kill XP (WorldSync.cpp:652); the damage goes to the runner (kReportDamage) and the
\* death is reported as theirs (they fought it: Server.cpp:2530-2544).
FriendKill(g) ==
    /\ g \in Fighters \ {Runner}
    /\ cState[g] = "in"
    /\ alive[g]
    /\ alive' = [alive EXCEPT ![g] = FALSE]
    /\ engXp' = [engXp EXCEPT ![g] = @ + 1]
    /\ xpRep' = [xpRep EXCEPT ![g] = TRUE]
    /\ c2s' = SendWelcomed(g, <<MDamage(g), MDeath(g)>>)
    /\ UNCHANGED <<rHit, body, inv, shares, lootPend, ap, cState, server, s2c, nDisc>>

\* Party reports the held kill XP after XP_HOLD (Party.cpp:854-872), only while welcomed.
ReportXp(g) ==
    /\ xpRep[g]
    /\ xpRep' = [xpRep EXCEPT ![g] = FALSE]
    /\ c2s' = SendWelcomed(g, <<MXp(g)>>)
    /\ UNCHANGED <<world, lootPend, ap, cState, server, s2c, nDisc>>

-----------------------------------------------------------------------------
(* ---- loot ---- *)

\* A take from the body in g's own world (the container menu): reported while welcomed (ContainerWatcher
\* WorldSync.cpp:1147-1171, LootSync::Loot::Report LootSync.h:239-345). Fix "lootkeep": every take is kept until the
\* server's echo of it comes back (the server echoes each change to its sender too), and those still kept are sent again
\* after the next welcome.
Loot(g) ==
    /\ g \in Looters
    /\ ~alive[g]
    /\ body[g] >= 1
    /\ body' = [body EXCEPT ![g] = @ - 1]
    /\ inv' = [inv EXCEPT ![g] = @ + 1]
    /\ c2s' = SendWelcomed(g, <<MTake(g)>>)
    /\ lootPend' = IF "lootkeep" \in Fixes THEN [lootPend EXCEPT ![g] = @ + 1] ELSE lootPend
    /\ UNCHANGED <<alive, rHit, engXp, shares, xpRep, ap, cState, server, s2c, nDisc>>

-----------------------------------------------------------------------------
(* ---- the server ---- *)

SrvHead(g) == Head(c2s[g])
SrvPop(g) == c2s' = [c2s EXCEPT ![g] = Tail(@)]

SrvIgnore(g) ==
    /\ c2s[g] # << >> /\ ~sIn[g] /\ SrvHead(g).t # "hello"
    /\ SrvPop(g)
    /\ UNCHANGED <<world, client, server, s2c, nDisc>>

\* kHello: the welcome and the world state's container changes from the game's ledger (Loot::Hello LootSync.h:366-370,
\* Server.cpp giveWorldState 1409-1423, sendWorldState 1279-1365).
SrvHello(g) ==
    /\ c2s[g] # << >> /\ SrvHead(g).t = "hello"
    /\ SrvPop(g)
    /\ sIn' = [sIn EXCEPT ![g] = TRUE]
    /\ s2c' = IF cState[g] # "out"
                 THEN [s2c EXCEPT ![g] = Append(@, MWelcome(sCredit, [j \in 1..(Len(sChg) - ap[g]) |-> sChg[ap[g] + j]]))]
                 ELSE s2c
    /\ UNCHANGED <<world, client, sDead, sCredit, nCredit, sBody, sChg, nDisc>>

\* A friend's damage goes to the game that runs the NPC (protocol 56: a numbered request the runner answers).
SrvDamage(g) ==
    /\ c2s[g] # << >> /\ sIn[g] /\ SrvHead(g).t = "damage"
    /\ SrvPop(g)
    /\ s2c' = IF Reaches(Runner) THEN [s2c EXCEPT ![Runner] = Append(@, SrvHead(g))] ELSE s2c
    /\ UNCHANGED <<world, client, server, nDisc>>

\* kReportDeath (handleDeath, Server.cpp:2472-2606): the first is kept (deadActors, 2486-2506) and told to everyone
\* (kActorDied, KillerOf: the kill's credit, 2595-2597).
SrvDeath(g) ==
    /\ c2s[g] # << >> /\ sIn[g] /\ SrvHead(g).t = "death"
    /\ SrvPop(g)
    /\ IF sDead
          THEN UNCHANGED <<sDead, sCredit, nCredit, s2c>>
          ELSE /\ sDead' = TRUE
               /\ sCredit' = SrvHead(g).p
               /\ nCredit' = nCredit + 1
               /\ s2c' = ToAll(<<MDied(SrvHead(g).p)>>)
    /\ UNCHANGED <<world, client, sIn, sBody, sChg, nDisc>>

\* kReportXp (handleXp, Server.cpp:4911-4936): to everyone else, no check of what kill it is.
SrvXp(g) ==
    /\ c2s[g] # << >> /\ sIn[g] /\ SrvHead(g).t = "xp"
    /\ SrvPop(g)
    /\ s2c' = [q \in Players |-> IF Reaches(q) /\ q # g THEN Append(s2c[q], SrvHead(g)) ELSE s2c[q]]
    /\ UNCHANGED <<world, client, server, nDisc>>

\* kReportContainer (takeContainerChange, Server.cpp:2799-2960): numbered and echoed to everyone, the sender too
\* (2938-2958), with no check against what the body holds (only shared storage is checked, 2879-2912). Fix "lootcheck":
\* the server keeps the body's count and refuses a take past it.
SrvTake(g) ==
    /\ c2s[g] # << >> /\ sIn[g] /\ SrvHead(g).t = "take"
    /\ SrvPop(g)
    /\ IF "lootcheck" \in Fixes /\ sBody = 0
          THEN /\ s2c' = [s2c EXCEPT ![g] = Append(@, MRefused)]
               /\ UNCHANGED <<sBody, sChg>>
          ELSE /\ sChg' = Append(sChg, g)
               /\ sBody' = IF sBody > 0 THEN sBody - 1 ELSE 0
               /\ s2c' = ToAll(<<MChg(<<Len(sChg) + 1, g>>)>>)
    /\ UNCHANGED <<world, client, sIn, sDead, sCredit, nCredit, nDisc>>

-----------------------------------------------------------------------------
(* ---- our game hears the server ---- *)

Hears(g) == cState[g] # "out" /\ s2c[g] # << >>
Pop(g) == s2c' = [s2c EXCEPT ![g] = Tail(@)]

\* The runner applies a friend's damage (ApplyRemoteDamage, WorldSync.cpp:3266): it fells the NPC, a friend's blow
\* (FriendsBlows, NpcHold.h:126-164, 2735), so the death report names the friend (CreditOf, NpcHold.h:100-108). The engine
\* names whoever hit it before, the runner's player if they fought it (NpcHold.h:103-104), whose engine then gives them
\* kill XP as well, reported like any. Fix "xponce": a kill credited to a friend gives the runner's player no kill XP
\* (taken back, not reported).
RecvDamage(g) ==
    /\ Hears(g) /\ Head(s2c[g]).t = "damage"
    /\ Pop(g)
    /\ IF alive[g]
          THEN /\ alive' = [alive EXCEPT ![g] = FALSE]
               /\ IF rHit /\ "xponce" \notin Fixes
                     THEN /\ engXp' = [engXp EXCEPT ![g] = @ + 1]
                          /\ xpRep' = [xpRep EXCEPT ![g] = TRUE]
                     ELSE UNCHANGED <<engXp, xpRep>>
               /\ c2s' = SendWelcomed(g, <<MDeath(Head(s2c[g]).p)>>)
          ELSE UNCHANGED <<alive, engXp, xpRep, c2s>>
    /\ UNCHANGED <<rHit, body, inv, shares, lootPend, ap, cState, server, nDisc>>

\* kActorDied (Session.cpp:756-767, ApplyRemoteDeath WorldSync.cpp:3095, TakeDeath 574, TryKill 456-572): the console's
\* kill, which names no killer: no XP. Fix "xponce": kill XP follows the session's credit: a game whose player isn't the
\* credited killer takes back the kill XP its engine gave for this NPC, and doesn't report it.
RecvDied(g) ==
    /\ Hears(g) /\ Head(s2c[g]).t = "died"
    /\ Pop(g)
    /\ alive' = [alive EXCEPT ![g] = FALSE]
    /\ IF "xponce" \in Fixes /\ Head(s2c[g]).p # g
          THEN /\ engXp' = [engXp EXCEPT ![g] = 0]
               /\ xpRep' = [xpRep EXCEPT ![g] = FALSE]
          ELSE UNCHANGED <<engXp, xpRep>>
    /\ UNCHANGED <<rHit, body, inv, shares, lootPend, ap, cState, server, c2s, nDisc>>

\* kPartyXp (Party::ApplyXp, Party.cpp:1213-1239): our share of a friend's kill XP.
RecvXp(g) ==
    /\ Hears(g) /\ Head(s2c[g]).t = "xp"
    /\ Pop(g)
    /\ shares' = [shares EXCEPT ![g] = @ + 1]
    /\ UNCHANGED <<alive, rHit, body, inv, engXp, client, server, c2s, nDisc>>

\* A numbered change applied once, in order (ContainerLedger::Ledger::Offer ContainerLedger.h:85-114, Receiver::Deliver
\* skips our own, 392-414), not before the NPC is dead here (LootSync TryApply kNotYetDead, LootSync.h:921-1003), with the
\* console's removeitem, which takes only what is there (WorldSync.cpp:1615-1634).
ApplyChange(g, l) ==
    /\ ap' = [ap EXCEPT ![g] = l[1]]
    /\ body' = IF l[2] # g /\ l[1] > ap[g] THEN [body EXCEPT ![g] = IF @ > 0 THEN @ - 1 ELSE 0] ELSE body

RecvChg(g) ==
    /\ Hears(g) /\ Head(s2c[g]).t = "chg"
    /\ ~alive[g]
    /\ Pop(g)
    /\ ApplyChange(g, Head(s2c[g]).l)
    /\ lootPend' = IF Head(s2c[g]).l[2] = g /\ lootPend[g] > 0 THEN [lootPend EXCEPT ![g] = @ - 1] ELSE lootPend
    /\ UNCHANGED <<alive, rHit, inv, engXp, shares, xpRep, cState, server, c2s, nDisc>>

\* kWelcome and the world state's changes from our ledger's next (ApplyWorldState WorldSync.cpp:3191-3226,
\* Receiver::CatchUp, Ledger::OnChunk ContainerLedger.h:135-165). Fix "lootkeep": the takes kept go now.
RecvWelcome(g) ==
    /\ Hears(g) /\ Head(s2c[g]).t = "welcome"
    /\ Pop(g)
    /\ cState' = [cState EXCEPT ![g] = "in"]
    /\ alive' = IF Head(s2c[g]).p # NoP THEN [alive EXCEPT ![g] = FALSE] ELSE alive
    /\ IF "xponce" \in Fixes /\ Head(s2c[g]).p \notin {NoP, g}
          THEN /\ engXp' = [engXp EXCEPT ![g] = 0]
               /\ xpRep' = [xpRep EXCEPT ![g] = FALSE]
          ELSE UNCHANGED <<engXp, xpRep>>
    /\ LET l == Head(s2c[g]).l
           others == Cardinality({j \in 1..Len(l) : l[j] # g})
           kept == lootPend[g] - Cardinality({j \in 1..Len(l) : l[j] = g})  \* (the fix's) takes the session lacks
       IN /\ ap' = [ap EXCEPT ![g] = @ + Len(l)]
          /\ body' = [body EXCEPT ![g] = IF @ > others THEN @ - others ELSE 0]
          /\ c2s' = IF kept > 0 THEN SendC(g, [j \in 1..kept |-> MTake(g)]) ELSE c2s
          /\ lootPend' = [lootPend EXCEPT ![g] = IF kept > 0 THEN kept ELSE 0]
    /\ UNCHANGED <<rHit, inv, shares, server, nDisc>>

\* Fix "lootcheck": a refused take goes back out of the inventory (as Drops' TakeBack); the body stays as the session has it.
RecvRefused(g) ==
    /\ Hears(g) /\ Head(s2c[g]).t = "refused"
    /\ Pop(g)
    /\ inv' = [inv EXCEPT ![g] = IF @ > 0 THEN @ - 1 ELSE 0]
    /\ lootPend' = [lootPend EXCEPT ![g] = IF @ > 0 THEN @ - 1 ELSE 0]
    /\ UNCHANGED <<alive, rHit, body, engXp, shares, xpRep, ap, cState, server, c2s, nDisc>>

-----------------------------------------------------------------------------
(* ---- links (as in ItemPickup.tla) ---- *)

\* Session.cpp OnDisconnected 1223-1275: WorldSync::Reset empties the outgoing events (WorldSync.cpp:3800), Party::Reset
\* the held XP; the ledger's next is kept within the session (Receiver::OnWelcome, ContainerLedger.h:283-295).
ClientDrop(g) ==
    /\ g \in Fragile
    /\ cState[g] \in {"in", "joining"}
    /\ LET another == sIn[g] \/ cState[g] = "joining"
       IN /\ another => nDisc < MaxDisconnects
          /\ nDisc' = IF another THEN nDisc + 1 ELSE nDisc
    /\ cState' = [cState EXCEPT ![g] = "out"]
    /\ xpRep' = [xpRep EXCEPT ![g] = FALSE]
    /\ s2c' = [s2c EXCEPT ![g] = << >>]
    /\ UNCHANGED <<world, lootPend, ap, server, c2s>>

ServerDrop(g) ==
    /\ g \in Fragile
    /\ sIn[g]
    /\ cState[g] # "out" => nDisc < MaxDisconnects
    /\ nDisc' = IF cState[g] # "out" THEN nDisc + 1 ELSE nDisc
    /\ sIn' = [sIn EXCEPT ![g] = FALSE]
    /\ c2s' = [c2s EXCEPT ![g] = << >>]
    /\ UNCHANGED <<world, client, sDead, sCredit, nCredit, sBody, sChg, s2c>>

Rejoin(g) ==
    /\ cState[g] = "out"
    /\ cState' = [cState EXCEPT ![g] = "joining"]
    /\ c2s' = [c2s EXCEPT ![g] = Append(@, MHello)]
    /\ UNCHANGED <<world, xpRep, lootPend, ap, server, s2c, nDisc>>

-----------------------------------------------------------------------------
Next ==
    \/ RunnerHit \/ RunnerKill
    \/ \E g \in Players :
          \/ FriendKill(g) \/ ReportXp(g) \/ Loot(g)
          \/ SrvIgnore(g) \/ SrvHello(g) \/ SrvDamage(g) \/ SrvDeath(g) \/ SrvXp(g) \/ SrvTake(g)
          \/ RecvDamage(g) \/ RecvDied(g) \/ RecvXp(g) \/ RecvChg(g) \/ RecvWelcome(g) \/ RecvRefused(g)
          \/ ClientDrop(g) \/ ServerDrop(g) \/ Rejoin(g)

Spec == Init /\ [][Next]_vars

-----------------------------------------------------------------------------
(* ---- properties ---- *)

TypeOK ==
    /\ \A g \in Players : body[g] \in 0..1 /\ inv[g] \in 0..2 /\ engXp[g] \in 0..2 /\ shares[g] \in 0..3
    /\ cState \in [Players -> {"in", "joining", "out"}]
    /\ sCredit \in Players \cup {NoP}

Quiescent ==
    \A g \in Players :
        /\ cState[g] = "in" /\ sIn[g]
        /\ c2s[g] = << >> /\ s2c[g] = << >>
        /\ ~xpRep[g] /\ lootPend[g] = 0

\* The stack is in one place: someone's inventory, or the body (in any game whose body still has it, anyone can take it).
Places == SumP(inv, Players) + (IF \E g \in Players : body[g] >= 1 THEN 1 ELSE 0)
NoDupeAtRest == Quiescent => Places <= 1
NoLossAtRest == Quiescent => Places >= 1
\* Every game's body holds the same at rest.
BodiesAgreeAtRest == Quiescent => \A g, h \in Players : body[g] = body[h]
\* One kill, one kill's XP: at rest at most one engine gave kill XP for it.
XpOnceAtRest == Quiescent => SumP(engXp, Players) <= 1
\* The kill is credited once (the server's first death report).
CreditOnce == nCredit <= 1
=============================================================================
