----------------------------- MODULE ItemPickup -----------------------------
(***************************************************************************)
(* Giving an item by dropping it, and a friend picking it up (Drops).       *)
(*                                                                          *)
(* The server decides who gets a dropped item (common/DropStore.h); every   *)
(* game keeps its own world (src/game/Drops.cpp). A drop is offered to its  *)
(* giver alone, swapped for a blocked copy there, confirmed (kPlaced), then *)
(* lies in the session; a press on a copy only claims it (kClaimDrop        *)
(* kTake); the first claim is granted (kDropGone naming the taker) and only *)
(* then does the taker's game pick its copy up. Links drop and come back;   *)
(* each game's record (kDropRecord) is reconciled after every welcome.      *)
(*                                                                          *)
(* README.md maps every variable and action to the code (file:line).        *)
(***************************************************************************)
EXTENDS Naturals, Sequences, FiniteSets, TLC

CONSTANTS
    Players,         \* the games of the session (model values)
    Items,           \* the items that can be given (model values)
    MaxDrops,        \* drops reported in a run (each gets its own nonce / drop id)
    MaxClaims,       \* kClaimDrop kTake messages sent in a run (claims and retries)
    MaxDisconnects,  \* link failures in a run (one per episode, whichever side notices first)
    Fragile,         \* players whose link can fail (the host's own game is on loopback)
    Givers,          \* players who drop items in a run (Players; fewer rules a finding out without changing the code)
    Unblocked,       \* TRUE: a copy's activation block can fail, so a press picks it up
    LateEngine,      \* TRUE: the engine's pickup can leave a copy "gone from the world, not yet in the inventory"
    NoP,             \* no player (a model value)
    NoItem,          \* no item (a model value)
    PerOwner,        \* the server's cap on one player's drops lying or offered (DropStore::Limits::perOwner, 256)
    Fixes            \* suggested fixes to model (README): a subset of
                     \* {"offers", "takequeue", "unblocked", "late", "evict"}; {} is the code as it is

DropIds == 1..MaxDrops

VARIABLES
    \* ---- each game's world: what its player could keep
    inv,      \* inv[g][i]: how many of item i are in player g's inventory
    gnd,      \* gnd[g][i]: how many lie as ordinary (unblocked, real) items in g's world
    limbo,    \* limbo[g][i]: picked up by the engine, not arrived in the inventory yet (LateEngine)
    \* ---- each game's Drops state (src/game/Drops.cpp)
    cState,   \* "in" (welcomed), "joining" (hello sent) or "out" (no link)
    pend,     \* our drops reported or settling (Drops.cpp Pending), by drop id
    pendRep,  \* ... of those, the ones reported (kReportDrop sent)
    lyingV,   \* what lies in the session, as our game heard it (Drops.cpp `lying`)
    copies,   \* blocked copies placed in our world, by drop id
    claims,   \* claims waiting for an answer (DropBook::Claims)
    unconf,   \* our swapped drops not yet heard of as lying (DropBook::Unconfirmed)
    picked,   \* copies our player picked up past their block (Drops.cpp pickedUnblocked)
    taking,   \* the take being finished (Drops.cpp `taking`; 0: none)
    takeSt,   \* "none", "activated" (asked of the engine), "arrived" (in the inventory), "late"
    made,     \* our record: our drops whose item left our world (DropBook::Record made)
    took,     \* our record: drops our world took in (DropBook::Record taken)
    \* ---- drop identities (the nonce and the server's drop id are one-to-one: one id stands for both)
    nextD, dItem, dOwner,
    \* ---- the server (common/Server.cpp, common/DropStore.h)
    sIn,      \* sIn[g]: the server has g welcomed
    sBook,    \* sBook[n]: "none", "offer", "lying" or "taken"
    sTaker,   \* sTaker[n]: the taker the book names (NoP: none)
    \* ---- reliable, ordered links (one each way per player)
    c2s, s2c,
    \* ---- bounds
    nClaims, nDisc

world  == <<inv, gnd, limbo>>
client == <<cState, pend, pendRep, lyingV, copies, claims, unconf, picked, taking, takeSt, made, took>>
drops  == <<nextD, dItem, dOwner>>
server == <<sIn, sBook, sTaker>>
net    == <<c2s, s2c>>
counts == <<nClaims, nDisc>>
vars   == <<world, client, drops, server, net, counts>>

-----------------------------------------------------------------------------
(* Messages: one shape for all, so sequences of them compare cleanly. *)
Msg(t, n, p, a, b) == [t |-> t, n |-> n, p |-> p, a |-> a, b |-> b]
MReport(n)   == Msg("report", n, NoP, {}, {})      \* kReportDrop
MPlacedC(n)  == Msg("placed", n, NoP, {}, {})      \* kClaimDrop kPlaced
MKept(n)     == Msg("kept", n, NoP, {}, {})        \* kClaimDrop kKept
MTake(n)     == Msg("take", n, NoP, {}, {})        \* kClaimDrop kTake
MGiveBack(n) == Msg("giveback", n, NoP, {}, {})    \* kClaimDrop kGiveBack
MHello       == Msg("hello", 0, NoP, {}, {})       \* kHello (a new or a repeated one)
MRecord(m,k) == Msg("record", 0, NoP, m, k)        \* kDropRecord (made, taken)
MWelcome     == Msg("welcome", 0, NoP, {}, {})     \* kWelcome
MDropPlaced(n) == Msg("dplaced", n, NoP, {}, {})   \* kDropPlaced (an offer, or a drop lying there)
MGone(n, p)  == Msg("gone", n, p, {}, {})          \* kDropGone (taker p; NoP: back with its owner)
MList(s)     == Msg("list", 0, NoP, s, {})         \* kDropList
MRefused(n)  == Msg("refused", n, NoP, {}, {})     \* kDropPlaced with no drop id: not kept (a cap reached)

\* A sorted sequence of a finite set of numbers (so several messages go out in a fixed order).
RECURSIVE SeqOf(_)
SeqOf(S) == IF S = {} THEN << >>
            ELSE LET x == CHOOSE x \in S : \A y \in S : x <= y
                 IN <<x>> \o SeqOf(S \ {x})

MapSeq(s, F(_)) == [j \in 1..Len(s) |-> F(s[j])]

RECURSIVE SumP(_, _)
SumP(f, S) == IF S = {} THEN 0
              ELSE LET p == CHOOSE p \in S : TRUE IN f[p] + SumP(f, S \ {p})

\* The client sends: lost when the server no longer has this player (each handler's `welcomed` check, Server.cpp:3638, 3687).
SendC(g, ms) == IF sIn[g] THEN [c2s EXCEPT ![g] = @ \o ms] ELSE c2s

\* The server sends to q: only while q is welcomed there (Server.cpp:1073-1079); lost if q's game has no link, and lost
\* after q's game dropped its link and until the server reads q's new hello: what the server sends then goes down the
\* connection q's game closed (README.md, "A note on the link model").
HelloPending(q) == \E j \in 1..Len(c2s[q]) : c2s[q][j].t = "hello"
Reaches(q) == sIn[q] /\ cState[q] # "out" /\ ~HelloPending(q)
ToAll(chan, ms, except) == [q \in Players |-> IF Reaches(q) /\ q # except THEN chan[q] \o ms ELSE chan[q]]
ToOne(chan, q, ms) == IF Reaches(q) THEN [chan EXCEPT ![q] = @ \o ms] ELSE chan

Inc(f, g, i, d) == [f EXCEPT ![g][i] = @ + d]
Dec(f, g, i) == [f EXCEPT ![g][i] = @ - 1]

-----------------------------------------------------------------------------
Init ==
    /\ \E own \in [Items -> Players] :
          inv = [g \in Players |-> [i \in Items |-> IF own[i] = g THEN 1 ELSE 0]]
    /\ gnd = [g \in Players |-> [i \in Items |-> 0]]
    /\ limbo = [g \in Players |-> [i \in Items |-> 0]]
    /\ cState = [g \in Players |-> "in"]
    /\ pend = [g \in Players |-> {}]
    /\ pendRep = [g \in Players |-> {}]
    /\ lyingV = [g \in Players |-> {}]
    /\ copies = [g \in Players |-> {}]
    /\ claims = [g \in Players |-> {}]
    /\ unconf = [g \in Players |-> {}]
    /\ picked = [g \in Players |-> {}]
    /\ taking = [g \in Players |-> 0]
    /\ takeSt = [g \in Players |-> "none"]
    /\ made = [g \in Players |-> {}]
    /\ took = [g \in Players |-> {}]
    /\ nextD = 1
    /\ dItem = [n \in DropIds |-> NoItem]
    /\ dOwner = [n \in DropIds |-> NoP]
    /\ sIn = [g \in Players |-> TRUE]
    /\ sBook = [n \in DropIds |-> "none"]
    /\ sTaker = [n \in DropIds |-> NoP]
    /\ c2s = [g \in Players |-> << >>]
    /\ s2c = [g \in Players |-> << >>]
    /\ nClaims = 0
    /\ nDisc = 0

-----------------------------------------------------------------------------
(* ---- the player, in their own world ---- *)

\* Our player drops an item from the Pip-Boy in a session (Drops.cpp NoticeDrops 745-802).
DropItem(g, i) ==
    /\ g \in Givers
    /\ cState[g] = "in"
    \* (a copy picked up past its block is not dropped before its answer: TakeBack failing is left out)
    /\ inv[g][i] >= 1 + Cardinality({n \in picked[g] : dItem[n] = i})
    /\ nextD <= MaxDrops
    /\ ~\E n \in pend[g] : dItem[n] = i
    /\ inv' = Dec(inv, g, i)
    /\ gnd' = Inc(gnd, g, i, 1)
    /\ dItem' = [dItem EXCEPT ![nextD] = i]
    /\ dOwner' = [dOwner EXCEPT ![nextD] = g]
    /\ pend' = [pend EXCEPT ![g] = @ \cup {nextD}]
    /\ nextD' = nextD + 1
    /\ UNCHANGED <<limbo, cState, pendRep, lyingV, copies, claims, unconf, picked, taking, takeSt, made, took, server, net, counts>>

\* It came to rest: reported (Drops.cpp SettleDrops 814-851).
ReportDrop(g, n) ==
    /\ cState[g] = "in"
    /\ n \in pend[g] \ pendRep[g]
    /\ gnd[g][dItem[n]] >= 1
    \* never more drops awaiting the server's answer than its cap on one player's (MAX_PENDING, 32, against 256): its
    \* offers alone never fill the cap
    /\ Cardinality(pendRep[g]) < PerOwner
    /\ pendRep' = [pendRep EXCEPT ![g] = @ \cup {n}]
    /\ c2s' = SendC(g, <<MReport(n)>>)
    /\ UNCHANGED <<world, cState, pend, lyingV, copies, claims, unconf, picked, taking, takeSt, made, took, drops, server, s2c, counts>>

\* Our player picks up an ordinary item lying in their own world (any time, in a session or not). A drop of it
\* not yet reported is forgotten (SettleDrops: "picked up again ... before it was reported", Drops.cpp:821-823).
LocalPickup(g, i) ==
    /\ gnd[g][i] >= 1
    /\ gnd' = Dec(gnd, g, i)
    /\ inv' = Inc(inv, g, i, 1)
    /\ pend' = [pend EXCEPT ![g] = @ \ {n \in @ \ pendRep[g] : dItem[n] = i}]
    /\ UNCHANGED <<limbo, cState, pendRep, lyingV, copies, claims, unconf, picked, taking, takeSt, made, took, drops, server, net, counts>>

\* A copy is placed in our world for what lies there (Drops.cpp PlaceCopies 590-646; range left out).
PlaceCopy(g, n) ==
    /\ cState[g] = "in"
    /\ n \in lyingV[g] \ copies[g]
    /\ taking[g] # n
    /\ n \notin picked[g]
    /\ copies' = [copies EXCEPT ![g] = @ \cup {n}]
    /\ UNCHANGED <<world, cState, pend, pendRep, lyingV, claims, unconf, picked, taking, takeSt, made, took, drops, server, net, counts>>

\* Our player presses Take on a copy: a claim, one per item until answered (Drops.cpp:1042-1045, DropBook::Claims).
Claim(g, n) ==
    /\ cState[g] = "in"
    /\ n \in copies[g]
    /\ n \notin claims[g]
    /\ nClaims < MaxClaims
    /\ claims' = [claims EXCEPT ![g] = @ \cup {n}]
    /\ c2s' = SendC(g, <<MTake(n)>>)
    /\ nClaims' = nClaims + 1
    /\ UNCHANGED <<world, cState, pend, pendRep, lyingV, copies, unconf, picked, taking, takeSt, made, took, drops, server, s2c, nDisc>>

\* ... and again once CLAIM_RETRY (5 s) has passed with no answer (DropBook.h:234-246).
ClaimAgain(g, n) ==
    /\ cState[g] = "in"
    /\ n \in copies[g]
    /\ n \in claims[g]
    /\ nClaims < MaxClaims
    /\ c2s' = SendC(g, <<MTake(n)>>)
    /\ nClaims' = nClaims + 1
    /\ UNCHANGED <<world, client, drops, server, s2c, nDisc>>

\* The copy's block hadn't taken: the press picks it up, and it is claimed like any take (Drops.cpp:1033-1045).
UnblockedPickup(g, n) ==
    /\ Unblocked
    /\ cState[g] = "in"
    /\ n \in copies[g]
    /\ n \in claims[g] \/ nClaims < MaxClaims
    /\ copies' = [copies EXCEPT ![g] = @ \ {n}]
    /\ inv' = Inc(inv, g, dItem[n], 1)
    /\ picked' = [picked EXCEPT ![g] = @ \cup {n}]
    /\ IF n \in claims[g]
          THEN UNCHANGED <<claims, c2s, nClaims>>
          ELSE /\ claims' = [claims EXCEPT ![g] = @ \cup {n}]
               /\ c2s' = SendC(g, <<MTake(n)>>)
               /\ nClaims' = nClaims + 1
    /\ UNCHANGED <<gnd, limbo, cState, pend, pendRep, lyingV, unconf, taking, takeSt, made, took, drops, server, s2c, nDisc>>

\* The engine's pickup of the copy being taken lands in the inventory (asked by StartTake, Drops.cpp:861-878).
EngineTake(g) ==
    /\ takeSt[g] = "activated"
    /\ inv' = Inc(inv, g, dItem[taking[g]], 1)
    /\ takeSt' = [takeSt EXCEPT ![g] = "arrived"]
    /\ UNCHANGED <<gnd, limbo, cState, pend, pendRep, lyingV, copies, claims, unconf, picked, taking, made, took, drops, server, net, counts>>

\* ... or the copy leaves the world a while before it reaches the inventory (Drops.cpp:927-928 "gone from the world,
\* but not (yet) to us").
EngineLate(g) ==
    /\ LateEngine
    /\ takeSt[g] = "activated"
    /\ takeSt' = [takeSt EXCEPT ![g] = "late"]
    /\ UNCHANGED <<world, cState, pend, pendRep, lyingV, copies, claims, unconf, picked, taking, made, took, drops, server, net, counts>>

EngineLateArrive(g) ==
    /\ takeSt[g] = "late"
    /\ inv' = Inc(inv, g, dItem[taking[g]], 1)
    /\ takeSt' = [takeSt EXCEPT ![g] = "arrived"]
    /\ UNCHANGED <<gnd, limbo, cState, pend, pendRep, lyingV, copies, claims, unconf, picked, taking, made, took, drops, server, net, counts>>

\* An engine pickup that was dropped from `taking` still lands later.
LimboArrive(g, i) ==
    /\ limbo[g][i] >= 1
    /\ limbo' = Dec(limbo, g, i)
    /\ inv' = Inc(inv, g, i, 1)
    /\ UNCHANGED <<gnd, client, drops, server, net, counts>>

\* FinishTake sees the take done: recorded (Drops.cpp:910-917, RecordTake 886-899).
FinishTake(g) ==
    /\ cState[g] = "in"
    /\ takeSt[g] = "arrived"
    /\ took' = [took EXCEPT ![g] = @ \cup {taking[g]}]
    /\ taking' = [taking EXCEPT ![g] = 0]
    /\ takeSt' = [takeSt EXCEPT ![g] = "none"]
    /\ UNCHANGED <<world, cState, pend, pendRep, lyingV, copies, claims, unconf, picked, made, drops, server, net, counts>>

\* ... or gives up after TAKE_TRIES (Drops.cpp:937-940, FailTake 901-908): the copy goes if it still lies, kGiveBack.
\* One already on its way to the inventory still arrives (limbo). Fix "late": a copy that left the world is waited for,
\* never given back.
FailTake(g) ==
    /\ cState[g] = "in"
    /\ takeSt[g] \in IF "late" \in Fixes THEN {"activated"} ELSE {"activated", "late"}
    /\ limbo' = IF takeSt[g] = "late" THEN Inc(limbo, g, dItem[taking[g]], 1) ELSE limbo
    /\ c2s' = SendC(g, <<MGiveBack(taking[g])>>)
    /\ taking' = [taking EXCEPT ![g] = 0]
    /\ takeSt' = [takeSt EXCEPT ![g] = "none"]
    /\ UNCHANGED <<inv, gnd, cState, pend, pendRep, lyingV, copies, claims, unconf, picked, made, took, drops, server, s2c, counts>>

-----------------------------------------------------------------------------
(* ---- our game hears the server (src/net/Session.cpp:907-927 -> Drops.cpp) ---- *)

Hears(g) == cState[g] # "out" /\ s2c[g] # << >>

\* kWelcome: welcomed; our record goes to the server (Session.cpp:518-541, Drops::OnWelcome 1534-1547).
RecvWelcome(g) ==
    /\ Hears(g)
    /\ Head(s2c[g]).t = "welcome"
    /\ s2c' = [s2c EXCEPT ![g] = Tail(@)]
    /\ IF cState[g] = "joining"
          THEN /\ cState' = [cState EXCEPT ![g] = "in"]
               /\ c2s' = SendC(g, <<MRecord(made[g], took[g])>>)
          ELSE UNCHANGED <<cState, c2s>>   \* one welcome per connection (Session.cpp:519-520)
    /\ UNCHANGED <<world, pend, pendRep, lyingV, copies, claims, unconf, picked, taking, takeSt, made, took, drops, server, counts>>

\* kDropPlaced (Drops::OnPlaced, Drops.cpp:1335-1394). Our own pending drop: swapped for a copy (kPlaced) if it
\* still lies, else kept (kKept). Anything else: it lies there now.
RecvPlaced(g) ==
    /\ Hears(g)
    /\ Head(s2c[g]).t = "dplaced"
    /\ LET n == Head(s2c[g]).n
           i == dItem[n]
           mine == dOwner[n] = g /\ cState[g] = "in" /\ n \in pend[g]   \* localId != 0 only once welcomed
       IN /\ s2c' = [s2c EXCEPT ![g] = Tail(@)]
          /\ IF mine
                THEN /\ pend' = [pend EXCEPT ![g] = @ \ {n}]
                     /\ pendRep' = [pendRep EXCEPT ![g] = @ \ {n}]
                     /\ IF gnd[g][i] >= 1
                           THEN /\ gnd' = Dec(gnd, g, i)
                                /\ made' = [made EXCEPT ![g] = @ \cup {n}]
                                /\ c2s' = SendC(g, <<MPlacedC(n)>>)
                                /\ unconf' = [unconf EXCEPT ![g] = @ \cup {n}]
                                /\ lyingV' = [lyingV EXCEPT ![g] = @ \cup {n}]
                           ELSE /\ c2s' = SendC(g, <<MKept(n)>>)
                                /\ UNCHANGED <<gnd, made, unconf, lyingV>>
                ELSE /\ lyingV' = [lyingV EXCEPT ![g] = @ \cup {n}]
                     /\ unconf' = [unconf EXCEPT ![g] = @ \ {n}]
                     /\ UNCHANGED <<gnd, made, pend, pendRep, c2s>>
    /\ UNCHANGED <<inv, limbo, cState, copies, claims, picked, taking, takeSt, took, drops, server, counts>>

\* kDropPlaced with no drop id (Drops::OnPlaced): not kept by the server; the item stays on our ground, ours alone.
RecvRefused(g) ==
    /\ Hears(g)
    /\ Head(s2c[g]).t = "refused"
    /\ LET n == Head(s2c[g]).n IN
          /\ s2c' = [s2c EXCEPT ![g] = Tail(@)]
          /\ IF dOwner[n] = g /\ cState[g] = "in" /\ n \in pend[g]
                THEN /\ pend' = [pend EXCEPT ![g] = @ \ {n}]
                     /\ pendRep' = [pendRep EXCEPT ![g] = @ \ {n}]
                ELSE UNCHANGED <<pend, pendRep>>
    /\ UNCHANGED <<world, cState, lyingV, copies, claims, unconf, picked, taking, takeSt, made, took, drops, server, c2s, counts>>

\* kDropGone (Drops::OnGone, Drops.cpp:1396-1480).
RecvGone(g) ==
    /\ Hears(g)
    /\ Head(s2c[g]).t = "gone"
    \* Fix "takequeue": a grant that would start a take while another is being finished waits for it.
    /\ "takequeue" \in Fixes =>
          LET n == Head(s2c[g]).n
          IN ~(Head(s2c[g]).p = g /\ cState[g] = "in" /\ n \notin picked[g] /\ n \in claims[g]
               /\ taking[g] \notin {0, n})
    /\ LET n == Head(s2c[g]).n
           p == Head(s2c[g]).p
           i == dItem[n]
           ours == n \in claims[g]
           wasLying == n \in lyingV[g]
       IN /\ s2c' = [s2c EXCEPT ![g] = Tail(@)]
          /\ unconf' = [unconf EXCEPT ![g] = @ \ {n}]
          /\ lyingV' = [lyingV EXCEPT ![g] = @ \ {n}]
          /\ claims' = [claims EXCEPT ![g] = @ \ {n}]
          /\ IF p = g /\ cState[g] = "in"
                THEN \* granted to us
                     IF n \in picked[g]
                        THEN /\ picked' = [picked EXCEPT ![g] = @ \ {n}]
                             /\ took' = [took EXCEPT ![g] = @ \cup {n}]
                             /\ UNCHANGED <<inv, limbo, copies, taking, takeSt, c2s>>
                     ELSE IF taking[g] = n
                        THEN UNCHANGED <<inv, limbo, copies, picked, taking, takeSt, took, c2s>>
                     ELSE IF ~ours
                        THEN /\ copies' = [copies EXCEPT ![g] = @ \ {n}]
                             /\ c2s' = IF n \in took[g] THEN c2s ELSE SendC(g, <<MGiveBack(n)>>)
                             /\ UNCHANGED <<inv, limbo, picked, taking, takeSt, took>>
                     ELSE IF n \in copies[g] /\ wasLying
                        THEN \* StartTake (Drops.cpp:861-878): `taking` is overwritten whatever it held.
                             /\ copies' = [copies EXCEPT ![g] = @ \ {n}]
                             /\ taking' = [taking EXCEPT ![g] = n]
                             /\ takeSt' = [takeSt EXCEPT ![g] = "activated"]
                             /\ \* the take it replaced, if any, is never finished nor given back:
                                IF taking[g] # 0 /\ takeSt[g] = "arrived"
                                   THEN UNCHANGED <<inv, limbo>>      \* already in the inventory, never recorded
                                ELSE IF taking[g] # 0 /\ takeSt[g] \in {"activated", "late"}
                                   THEN \/ /\ limbo' = Inc(limbo, g, dItem[taking[g]], 1)  \* the engine still delivers it
                                           /\ UNCHANGED inv
                                        \/ UNCHANGED <<inv, limbo>>   \* or the orphaned copy just lies there, blocked
                                ELSE UNCHANGED <<inv, limbo>>
                             /\ UNCHANGED <<picked, took, c2s>>
                     ELSE \* our copy went meanwhile: it lies there again for anyone
                          /\ copies' = [copies EXCEPT ![g] = @ \ {n}]
                          /\ c2s' = SendC(g, <<MGiveBack(n)>>)
                          /\ UNCHANGED <<inv, limbo, picked, taking, takeSt, took>>
                ELSE \* someone else's now, or back with its owner: our copy goes, and the item if we picked it up
                     /\ copies' = [copies EXCEPT ![g] = @ \ {n}]
                     /\ IF n \in picked[g]
                           THEN /\ picked' = [picked EXCEPT ![g] = @ \ {n}]
                                /\ inv' = IF inv[g][i] >= 1 THEN Dec(inv, g, i) ELSE inv  \* TakeBack (else dupRisk)
                           ELSE UNCHANGED <<picked, inv>>
                     /\ UNCHANGED <<limbo, taking, takeSt, took, c2s>>
    /\ UNCHANGED <<gnd, cState, pend, pendRep, made, drops, server, counts>>

\* kDropList (Drops::OnList, Drops.cpp:1482-1500): what lies there replaces our view; copies of the rest go.
RecvList(g) ==
    /\ Hears(g)
    /\ Head(s2c[g]).t = "list"
    /\ LET s == Head(s2c[g]).a
       IN /\ s2c' = [s2c EXCEPT ![g] = Tail(@)]
          /\ unconf' = [unconf EXCEPT ![g] = @ \ s]
          /\ copies' = [copies EXCEPT ![g] = @ \ (lyingV[g] \ s)]
          /\ lyingV' = [lyingV EXCEPT ![g] = s]
    /\ UNCHANGED <<world, cState, pend, pendRep, claims, picked, taking, takeSt, made, took, drops, server, c2s, counts>>

-----------------------------------------------------------------------------
(* ---- the server hears a game (Server.cpp handleReportDrop 3637-3684, handleClaimDrop 3686-3722,
         answerDropRecord 3724-3767, welcome 5206-5225) ---- *)

SrvHead(g) == Head(c2s[g])
SrvTake(g) == c2s' = [c2s EXCEPT ![g] = Tail(@)]

\* A packet from a player the server no longer has welcomed is ignored (each handler's `welcomed` check).
SrvIgnore(g) ==
    /\ c2s[g] # << >>
    /\ ~sIn[g]
    /\ SrvHead(g).t # "hello"
    /\ SrvTake(g)
    /\ UNCHANGED <<world, client, drops, server, s2c, counts>>

\* What leaving does to the book: a loose drop's offers go (DropStore::DropOffers). Fix "offers": they wait for the
\* giver's next record instead, as a gift's do.
LeaveOffers(g) ==
    IF "offers" \in Fixes THEN sBook
    ELSE [n \in DropIds |-> IF sBook[n] = "offer" /\ dOwner[n] = g THEN "none" ELSE sBook[n]]

\* kHello: a hello again on a welcomed connection leaves first (DropOffers), then the welcome. The welcome reaches the
\* game only if it is still on the connection that hello came on (no later hello of it waits behind this one).
SrvHello(g) ==
    /\ c2s[g] # << >>
    /\ SrvHead(g).t = "hello"
    /\ SrvTake(g)
    /\ sBook' = LeaveOffers(g)
    /\ sIn' = [sIn EXCEPT ![g] = TRUE]
    /\ s2c' = IF cState[g] # "out" /\ ~\E j \in 2..Len(c2s[g]) : c2s[g][j].t = "hello"
                 THEN [s2c EXCEPT ![g] = Append(@, MWelcome)] ELSE s2c
    /\ UNCHANGED <<world, client, drops, sTaker, counts>>

\* kReportDrop: DropStore::Add, an offer to the giver alone.
SrvReport(g) ==
    /\ c2s[g] # << >>
    /\ sIn[g]
    /\ SrvHead(g).t = "report"
    /\ SrvTake(g)
    /\ LET n == SrvHead(g).n
           \* what g has lying there or offered (DropStore::LyingOf), against the cap (kOwnerFull)
           mine == {m \in DropIds : dOwner[m] = g /\ sBook[m] \in {"offer", "lying"}}
           old  == {m \in mine : sBook[m] = "lying"}
           oldest == CHOOSE m \in old : \A x \in old : m <= x
       IN
          CASE sBook[n] = "none" /\ Cardinality(mine) < PerOwner ->
                  /\ sBook' = [sBook EXCEPT ![n] = "offer"]
                  /\ s2c' = ToOne(s2c, g, <<MDropPlaced(n)>>)
            \* Fix "evict": at the cap, the owner's oldest drop lying there makes way (gone for everyone, its copies
            \* with it), and the new one is kept.
            [] sBook[n] = "none" /\ "evict" \in Fixes /\ old # {} ->
                  /\ sBook' = [sBook EXCEPT ![n] = "offer", ![oldest] = "evicted"]
                  /\ s2c' = [q \in Players |-> IF Reaches(q)
                                                THEN s2c[q] \o <<MGone(oldest, NoP)>> \o (IF q = g THEN <<MDropPlaced(n)>> ELSE << >>)
                                                ELSE s2c[q]]
            \* The code: refused (Server.cpp handleReportDrop, kOwnerFull): kDropPlaced with no drop id, to its owner.
            [] sBook[n] = "none" ->
                  /\ sBook' = [sBook EXCEPT ![n] = "refused"]
                  /\ s2c' = ToOne(s2c, g, <<MRefused(n)>>)
            [] sBook[n] \in {"offer", "lying"} ->     \* kRepeat: the one kept is the answer
                  /\ s2c' = ToOne(s2c, g, <<MDropPlaced(n)>>)
                  /\ UNCHANGED sBook
            [] OTHER -> UNCHANGED <<sBook, s2c>>
    /\ UNCHANGED <<world, client, drops, sIn, sTaker, counts>>

\* kClaimDrop kPlaced: DropStore::Confirm, then told to everyone (the giver too).
SrvPlaced(g) ==
    /\ c2s[g] # << >>
    /\ sIn[g]
    /\ SrvHead(g).t = "placed"
    /\ SrvTake(g)
    /\ LET n == SrvHead(g).n IN
          IF sBook[n] = "offer" /\ dOwner[n] = g
             THEN /\ sBook' = [sBook EXCEPT ![n] = "lying"]
                  /\ s2c' = ToAll(s2c, <<MDropPlaced(n)>>, NoP)
             ELSE UNCHANGED <<sBook, s2c>>
    /\ UNCHANGED <<world, client, drops, sIn, sTaker, counts>>

\* kClaimDrop kKept: DropStore::Keep.
SrvKept(g) ==
    /\ c2s[g] # << >>
    /\ sIn[g]
    /\ SrvHead(g).t = "kept"
    /\ SrvTake(g)
    /\ LET n == SrvHead(g).n IN
          sBook' = IF sBook[n] = "offer" /\ dOwner[n] = g THEN [sBook EXCEPT ![n] = "none"] ELSE sBook
    /\ UNCHANGED <<world, client, drops, sIn, sTaker, s2c, counts>>

\* kClaimDrop kTake: DropStore::Take grants the first claim; a later one hears who has it.
SrvClaim(g) ==
    /\ c2s[g] # << >>
    /\ sIn[g]
    /\ SrvHead(g).t = "take"
    /\ SrvTake(g)
    /\ LET n == SrvHead(g).n IN
          IF sBook[n] = "lying"
             THEN /\ sBook' = [sBook EXCEPT ![n] = "taken"]
                  /\ sTaker' = [sTaker EXCEPT ![n] = g]
                  /\ s2c' = ToAll(s2c, <<MGone(n, g)>>, NoP)
             ELSE /\ s2c' = ToOne(s2c, g, <<MGone(n, IF sBook[n] = "taken" THEN sTaker[n] ELSE NoP)>>)
                  /\ UNCHANGED <<sBook, sTaker>>
    /\ UNCHANGED <<world, client, drops, sIn, counts>>

\* kClaimDrop kGiveBack: DropStore::GiveBack lays it down again for everyone.
SrvGiveBack(g) ==
    /\ c2s[g] # << >>
    /\ sIn[g]
    /\ SrvHead(g).t = "giveback"
    /\ SrvTake(g)
    /\ LET n == SrvHead(g).n IN
          IF sBook[n] = "taken" /\ sTaker[n] = g
             THEN /\ sBook' = [sBook EXCEPT ![n] = "lying"]
                  /\ sTaker' = [sTaker EXCEPT ![n] = NoP]
                  /\ s2c' = ToAll(s2c, <<MDropPlaced(n)>>, NoP)
             ELSE UNCHANGED <<sBook, sTaker, s2c>>
    /\ UNCHANGED <<world, client, drops, sIn, counts>>

\* kDropRecord: DropStore::Reconcile (DropStore.h:190-252), then what lies there (kDropList) to the sender.
SrvRecord(g) ==
    /\ c2s[g] # << >>
    /\ sIn[g]
    /\ SrvHead(g).t = "record"
    /\ SrvTake(g)
    /\ LET m == SrvHead(g).a
           k == SrvHead(g).b
           holds(n) == n \in k \/ (dOwner[n] = g /\ n \notin m)
           confirmed == {n \in DropIds : sBook[n] = "offer" /\ dOwner[n] = g /\ n \in m}
           unoffered == {n \in DropIds : sBook[n] = "offer" /\ dOwner[n] = g /\ n \notin m}
           withdrawn == {n \in DropIds : sBook[n] = "lying" /\ holds(n)}
           returned  == {n \in DropIds : sBook[n] = "taken" /\ sTaker[n] = g /\ ~holds(n)}
           book2 == [n \in DropIds |->
                       CASE n \in confirmed -> "lying"
                         [] n \in unoffered -> "none"
                         [] n \in withdrawn -> "taken"
                         [] n \in returned  -> "lying"
                         [] OTHER -> sBook[n]]
           wMsgs == MapSeq(SeqOf(withdrawn), LAMBDA n : MGone(n, IF n \in k THEN g ELSE NoP))
           rMsgs == MapSeq(SeqOf(returned), LAMBDA n : MDropPlaced(n))
           cMsgs == MapSeq(SeqOf(confirmed), LAMBDA n : MDropPlaced(n))
           uMsgs == MapSeq(SeqOf(unoffered), LAMBDA n : MGone(n, NoP))
           listNow == {n \in DropIds : book2[n] = "lying"}
       IN /\ sBook' = book2
          /\ sTaker' = [n \in DropIds |->
                          CASE n \in withdrawn -> g
                            [] n \in returned -> NoP
                            [] OTHER -> sTaker[n]]
          /\ s2c' = [q \in Players |->
                       IF ~Reaches(q) THEN s2c[q]
                       ELSE s2c[q] \o wMsgs \o rMsgs
                                   \o (IF q # g THEN cMsgs ELSE << >>)
                                   \o (IF q = g THEN uMsgs \o <<MList(listNow)>> ELSE << >>)]
    /\ UNCHANGED <<world, client, drops, sIn, counts>>

-----------------------------------------------------------------------------
(* ---- links ---- *)

\* Our game's link goes (its own 20 s timeout, or the host's goodbye): src/net/Session.cpp OnDisconnected 1223 ->
\* Drops::Reset (Drops.cpp:1671-1686): our unconfirmed drops come back to our world (GiveBackUnconfirmed 712-727),
\* copies go and a take not finished is settled (DiscardCopies 1556-1589; the kGiveBack it queues is cleared with
\* `outgoing`), everything else but the record is forgotten (OnGameLoaded 1591-1621). What the server had sent and we
\* hadn't read is lost; what we had sent may still reach it while it has us. A failure the server noticed first is the
\* same one (not counted again); a rejoin that fails too is one more (without that, a game could rejoin and fail for ever,
\* each time with one more hello on its way, and the model would have no end).
ClientDrop(g) ==
    /\ g \in Fragile
    /\ cState[g] \in {"in", "joining"}
    /\ LET another == sIn[g] \/ cState[g] = "joining"
       IN /\ another => nDisc < MaxDisconnects
          /\ nDisc' = IF another THEN nDisc + 1 ELSE nDisc
    /\ LET \* Fix "offers": nothing is given back; the record says the item left, and the server keeps the offer.
           back(i) == IF "offers" \in Fixes THEN 0 ELSE Cardinality({n \in unconf[g] : dItem[n] = i})
           \* Fix "unblocked": a copy picked up past its block and not yet granted goes out of the inventory again.
           out(i) == IF "unblocked" \in Fixes THEN Cardinality({n \in picked[g] : dItem[n] = i}) ELSE 0
           t == taking[g]
           \* Fix "late": a take whose copy left the world counts as taken (it is on its way to the inventory).
           done == t # 0 /\ (takeSt[g] = "arrived" \/ ("late" \in Fixes /\ takeSt[g] = "late"))
       IN /\ gnd' = [gnd EXCEPT ![g] = [i \in Items |-> @[i] + back(i)]]
          /\ inv' = [inv EXCEPT ![g] = [i \in Items |-> @[i] - out(i)]]
          /\ made' = IF "offers" \in Fixes THEN made ELSE [made EXCEPT ![g] = @ \ unconf[g]]
          /\ took' = IF done THEN [took EXCEPT ![g] = @ \cup {t}] ELSE took
          /\ limbo' = IF t # 0 /\ takeSt[g] = "late" THEN Inc(limbo, g, dItem[t], 1) ELSE limbo
    /\ cState' = [cState EXCEPT ![g] = "out"]
    /\ pend' = [pend EXCEPT ![g] = {}]
    /\ pendRep' = [pendRep EXCEPT ![g] = {}]
    /\ lyingV' = [lyingV EXCEPT ![g] = {}]
    /\ copies' = [copies EXCEPT ![g] = {}]
    /\ claims' = [claims EXCEPT ![g] = {}]
    /\ unconf' = [unconf EXCEPT ![g] = {}]
    /\ picked' = [picked EXCEPT ![g] = {}]
    /\ taking' = [taking EXCEPT ![g] = 0]
    /\ takeSt' = [takeSt EXCEPT ![g] = "none"]
    /\ s2c' = [s2c EXCEPT ![g] = << >>]
    /\ UNCHANGED <<drops, server, c2s, nClaims>>

\* The server stops hearing a player (its 20 s timeout): leave (Server.cpp:1785 DropOffers, DropStore.h:159-162).
\* What that player had sent and the server hadn't read is lost.
ServerDrop(g) ==
    /\ g \in Fragile
    /\ sIn[g]
    /\ cState[g] = "in" => nDisc < MaxDisconnects
    /\ nDisc' = IF cState[g] = "in" THEN nDisc + 1 ELSE nDisc
    /\ sIn' = [sIn EXCEPT ![g] = FALSE]
    /\ sBook' = LeaveOffers(g)
    /\ c2s' = [c2s EXCEPT ![g] = << >>]
    /\ UNCHANGED <<world, client, drops, sTaker, s2c, nClaims>>

\* Our game connects again and says hello (Steam keeps one connection per friend, so a hello reaching a server that
\* still has us comes after what we sent before: Server.cpp:5206-5225).
Rejoin(g) ==
    /\ cState[g] = "out"
    /\ cState' = [cState EXCEPT ![g] = "joining"]
    /\ c2s' = [c2s EXCEPT ![g] = Append(@, MHello)]
    /\ UNCHANGED <<world, pend, pendRep, lyingV, copies, claims, unconf, picked, taking, takeSt, made, took, drops, server, s2c, counts>>

-----------------------------------------------------------------------------
Next ==
    \/ \E g \in Players, i \in Items : DropItem(g, i) \/ LocalPickup(g, i) \/ LimboArrive(g, i)
    \/ \E g \in Players, n \in DropIds :
          ReportDrop(g, n) \/ PlaceCopy(g, n) \/ Claim(g, n) \/ ClaimAgain(g, n) \/ UnblockedPickup(g, n)
    \/ \E g \in Players :
          \/ EngineTake(g) \/ EngineLate(g) \/ EngineLateArrive(g) \/ FinishTake(g) \/ FailTake(g)
          \/ RecvWelcome(g) \/ RecvPlaced(g) \/ RecvRefused(g) \/ RecvGone(g) \/ RecvList(g)
          \/ SrvIgnore(g) \/ SrvHello(g) \/ SrvReport(g) \/ SrvPlaced(g) \/ SrvKept(g) \/ SrvClaim(g)
          \/ SrvGiveBack(g) \/ SrvRecord(g)
          \/ ClientDrop(g) \/ ServerDrop(g) \/ Rejoin(g)

Spec == Init /\ [][Next]_vars

-----------------------------------------------------------------------------
(* ---- properties ---- *)

TypeOK ==
    /\ \A g \in Players, i \in Items : inv[g][i] \in 0..3 /\ gnd[g][i] \in 0..3 /\ limbo[g][i] \in 0..3
    /\ cState \in [Players -> {"in", "joining", "out"}]
    /\ takeSt \in [Players -> {"none", "activated", "arrived", "late"}]
    /\ \A g \in Players : taking[g] \in {0} \cup DropIds
    /\ sBook \in [DropIds -> {"none", "offer", "lying", "taken", "refused", "evicted"}]
    /\ nextD \in 1..(MaxDrops + 1)

\* What a player could keep of item i in their own game: in the inventory, lying loose and unblocked in their world,
\* or on its way to the inventory. A blocked copy is not keepable: only a grant lets the game take it.
Keep(g, i) == inv[g][i] + gnd[g][i] + limbo[g][i]
              + (IF taking[g] # 0 /\ dItem[taking[g]] = i /\ takeSt[g] = "late" THEN 1 ELSE 0)
Held(i) == SumP([g \in Players |-> Keep(g, i)], Players)
\* The item lies in the session for anyone to claim.
Lying(i) == Cardinality({n \in DropIds : dItem[n] = i /\ sBook[n] = "lying"})

\* Nothing left to happen on its own: everyone in the session on both ends, no message in flight, no take or drop
\* half done. (A player who never comes back is left out: rejoining is always possible, and changes nothing below.)
Quiescent ==
    \A g \in Players :
        /\ cState[g] = "in" /\ sIn[g]
        /\ c2s[g] = << >> /\ s2c[g] = << >>
        /\ taking[g] = 0 /\ pend[g] = {}
        /\ \A i \in Items : limbo[g][i] = 0

\* The main properties, judged at rest: every item is in exactly one place a player could keep it, or lies in the
\* session for anyone to take.
NoDupeAtRest == Quiescent => \A i \in Items : Held(i) + Lying(i) <= 1
\* (a drop the cap made way for, fix "evict", is gone by design: the oldest of a player's drops nobody took)
Evicted(i) == Cardinality({n \in DropIds : dItem[n] = i /\ sBook[n] = "evicted"})
NoLossAtRest == Quiescent => \A i \in Items : Held(i) + Lying(i) + Evicted(i) >= 1

\* A drop is the session's: at rest nothing its player dropped lies on their ground alone, unseen by the others (an item
\* on the ground that was never given is a refused drop: the server's cap, PerOwner).
GivenAtRest == Quiescent => \A g \in Players, i \in Items : gnd[g][i] = 0

\* Views converge: at rest every game's idea of what lies there is the server's.
ViewsAgreeAtRest == Quiescent => \A g \in Players : lyingV[g] = {n \in DropIds : sBook[n] = "lying"}

\* Stricter, any state: never keepable in two places at once (transients included).
NoDupeEver == \A i \in Items : Held(i) <= 1

\* Players are interchangeable only when Fragile and Givers treat them alike (both all of Players); items always are.
Symmetry == Permutations(Players) \cup Permutations(Items)
ItemSymmetry == Permutations(Items)
=============================================================================
