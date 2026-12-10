----------------------------- MODULE FrameLoan -----------------------------
(***************************************************************************)
(* Power armor frames lent between games (src/game/FrameLoan.h,            *)
(* src/game/FrameLoans.cpp, common/Server.cpp). The owner's game made the  *)
(* frame and shares it as a spawn: every other game places a copy of it.   *)
(* A friend presses E on their copy: their game asks the server, which     *)
(* passes the ask to the owner's game alone when nobody else holds or asks *)
(* for that frame and the friend has no other. The owner's game lends it   *)
(* (offered: its own player is kept out of the frame) with its kit; the    *)
(* server grants the loan to everyone. The borrower's game fills its copy  *)
(* with copies of the kit and lets its player in; while they wear it their *)
(* status names the frame by its spawn id, and every other game hides its  *)
(* own reference of it (the owner's real frame, the others' copies). As    *)
(* they get out the kit copies are gathered and the frame is given back:   *)
(* the loan ends for everyone. A loan also ends with no return: the        *)
(* borrower gives it back unworn (60 s, a save), the borrower or the owner *)
(* leaves, the owner's game lets the frame's spawn go (its player got in,  *)
(* a load), the borrower loads a save. A borrower still in the frame then  *)
(* wears on, "ownerless": the suit and the kit copies go as they get out.  *)
(* An offer the server never confirms is forgotten after 15 s (LEND_WAIT), *)
(* an ask the owner never answers after 10 s (ASK_TIMEOUT), and a confirm  *)
(* that comes after the offer was forgotten is taken all the same.         *)
(*                                                                          *)
(* One frame, owned by the game Owner. Time is abstract: the time-outs are *)
(* steps that may come at any moment while what they wait for is not on    *)
(* its way, or at any moment with Slow (a link or the server stalled).     *)
(* The kit is one piece: its copy in a borrower's world is in their copy   *)
(* of the frame, on their player, or put somewhere ("gone"), which is      *)
(* forfeit at the loan's end if it was seen while worn. Saves keep a       *)
(* snapshot of a game's world; a load puts it back (one save, one load).   *)
(* README.md maps every variable and action to the code (file:line).      *)
(***************************************************************************)
EXTENDS Integers, Sequences, FiniteSets, TLC

CONSTANTS
    O, B1, B2, B3,   \* the games (model values): O owns the frame
    Others,          \* the other games in the session (a subset of {B1, B2, B3})
    Borrowers,       \* of Others, those whose player presses E on their copy of the frame
    Stashers,        \* of Borrowers, those whose player may put a lent piece somewhere while in the frame
    Droppers,        \* the games whose link may fail (and rejoin)
    Loaders,         \* the games that may save and load a save
    Slow,            \* TRUE: a link or the server may stall past ASK_TIMEOUT (10 s) and LEND_WAIT (15 s)
    Fixes,           \* suggested fixes (README): a subset of {"sendout", "toldagain", "keeplent"}; {} is main
    MaxAsks,         \* presses that ask, in all
    MaxUses,         \* times the owner's player gets into their own frame
    MaxDrops,        \* link failures in all
    MaxLoads,        \* loads in all (and as many saves)
    MaxLoadings,     \* loading screens in all (a door: no message read, no frame run)
    MaxWalks         \* times the owner's player goes far enough from their frame that its cell unloads

Owner == O
Games == {O} \cup Others
NoGame == 0

VARIABLES
    \* ---- the server
    sIn,        \* sIn[g]: the server has g welcomed
    spawn,      \* the frame's spawn id the server holds (spawns), 0 for none; a new id at each share
    nextSid,    \* the next spawn id the server grants
    loan,       \* loans: [st |-> "none" | "asked" | "granted", b |-> borrower, s |-> spawn id] (one frame: one entry)
    \* ---- links
    cState,     \* cState[g]: g's link: "in", "joining", "out"
    c2s, s2c,   \* each game's link, both ways
    \* ---- the owner's game
    oShare,     \* the spawn id our frame is shared under (Spawns' ours): 0 none, -1 reported, not granted yet
    oIn,        \* our player is in our frame
    oLent,      \* FrameLoans' lent: [st |-> "none" | "offered" | "granted", b, s]: our player is kept out unless "none"
    \* ---- each other game b, as a borrower (FrameLoans' borrowed)
    stage,      \* stage[b]: "none", "asked", "lent" (the kit in our copy), "worn", "out" (got out, EXIT_SETTLE)
    bSid,       \* bSid[b]: the spawn id asked for or lent (borrowed.spawnId); 0 once Reset lets the session go
    ownerless,  \* ownerless[b]: the loan ended under our player: the suit goes as they get out
    kit,        \* kit[b]: the lent piece's copy in our world: "none", "copy" (in our copy of the frame), "player" (on our
                \* player: the engine moves it there as they get in), "gone" (put somewhere: a chest, a vendor, the floor)
    held,       \* held[b]: the piece was seen while our player was in the frame (FrameLoan::Hold): forfeit if not found
    stash,      \* stash[b]: copies put somewhere and still there (in our world)
    forfeit,    \* forfeit[b]: forfeited tags (FrameLoan::Forfeit): each stands for one copy left behind
    cleanup,    \* cleanup[b]: "in": a save made in the frame was loaded; our player is in that copy until sent out
    \* ---- every game g
    know,       \* know[g]: the frame's spawn id our Spawns holds (a copy placed), 0 for none (not the owner's)
    lentTo,     \* lentTo[g]: FrameLoans' lentTo: [b, s] heard in kFrameLent, until kFrameReturned for s
    seen,       \* seen[g][p]: p's latest status as g has it: 0 not in this frame, -1 in a suit of it not named by its
                \* spawn id, s > 0 wearing it named by spawn id s (g hides its own of s)
    loading,    \* loading[g]: g is on a loading screen
    saved,      \* saved[g]: g's save: [worn, kit, held, stash, forfeit] (worn: made in the frame)
    \* ---- the owner's game, fix "keeplent"
    oHeld,      \* our frame is held persistent (FrameLoans' heldFrames): from the offer until let go (HoldLetGo)
    \* ---- what went wrong
    lostToWalk, \* the server ended a granted loan because the owner's player walked away from the frame (OwnerWalk)
    \* ---- bounds
    nAsks, nUses, nDrops, nLoads, nSaves, nLoadings, nWalks

srv == <<sIn, spawn, nextSid, loan>>
own == <<oShare, oIn, oLent>>
bor == <<stage, bSid, ownerless, kit, held, stash, forfeit, cleanup>>
walk == <<lostToWalk, nWalks, oHeld>>
vars == <<sIn, spawn, nextSid, loan, cState, c2s, s2c, oShare, oIn, oLent, stage, bSid, ownerless, kit, held, stash,
          forfeit, cleanup, know, lentTo, seen, loading, saved, nAsks, nUses, nDrops, nLoads, nSaves, nLoadings,
          lostToWalk, nWalks, oHeld>>

NoLoan == [st |-> "none", b |-> NoGame, s |-> 0]
NoLent == [b |-> NoGame, s |-> 0]
Snap0 == [worn |-> FALSE, kit |-> "none", held |-> FALSE, stash |-> 0, forfeit |-> 0]

\* ---- messages, game to server
MBorrow(s)      == [t |-> "borrow", s |-> s]                          \* kBorrowFrame
MLend(b, s, ok) == [t |-> "lend", b |-> b, s |-> s, ok |-> ok]        \* kLendFrame (ok: no refusal)
MReturn(s, e)   == [t |-> "return", s |-> s, e |-> e]                 \* kReturnFrame (e: ended, unworn)
MReport         == [t |-> "report"]                                   \* kReportSpawn
MRelease(s)     == [t |-> "release", s |-> s, w |-> FALSE]            \* kReleaseActors
MWalkRelease(s) == [t |-> "release", s |-> s, w |-> TRUE]             \* the same, the frame freed with its cell
MWorld          == [t |-> "world"]                                    \* the world asked for after a load
MHello          == [t |-> "hello"]
\* ---- server to game
MAsked(b, s)        == [t |-> "asked", b |-> b, s |-> s]              \* kLoanAsked
MLent(b, s, ok)     == [t |-> "lent", b |-> b, s |-> s, ok |-> ok]    \* kFrameLent (ok: no refusal)
MReturned(b, s, e)  == [t |-> "returned", b |-> b, s |-> s, e |-> e]  \* kFrameReturned (e: ended)
MSpawned(s)         == [t |-> "spawned", s |-> s]                     \* kSpawned
MGone(s)            == [t |-> "gone", s |-> s]                        \* kActorOwners, nobody
MGrant(s)           == [t |-> "grant", s |-> s]                       \* kActorOwners, ours
MLeft(p)            == [t |-> "left", p |-> p]                        \* kPlayerLeft
MWelcome            == [t |-> "welcome"]

\* ---- links (as EncounterRuns.tla: a hello not yet read means the old connection is gone)
HelloPending(g) == \E j \in 1..Len(c2s[g]) : c2s[g][j].t = "hello"
Reaches(g) == sIn[g] /\ cState[g] # "out" /\ ~HelloPending(g)
InSess(g) == cState[g] = "in" /\ sIn[g]
\* A game sends only while welcomed (Session's SendOut of each module's outgoing: `if (welcomed)`).
Send(g, ms) == IF cState[g] = "in" /\ sIn[g] THEN c2s[g] \o ms ELSE c2s[g]
Hears(g) == cState[g] # "out" /\ s2c[g] # << >> /\ ~loading[g]

\* What the server sends, per game, in one step; delivered to every game it reaches but skip.
None == [k \in Games |-> << >>]
Cat(f, h) == [k \in Games |-> f[k] \o h[k]]
Only(g, ms) == [k \in Games |-> IF k = g THEN ms ELSE << >>]
AllBut(g, ms) == [k \in Games |-> IF k # g THEN ms ELSE << >>]
All(ms) == [k \in Games |-> ms]
Deliver(f, skip) == [k \in Games |-> IF Reaches(k) /\ k # skip THEN s2c[k] \o f[k] ELSE s2c[k]]


\* Time abstraction. A player's step (getting in) and a time-out take seconds; with a quick link (~Slow) every word sent
\* before it has been read by then: the server has read all a welcomed game sent, and every game not on a loading screen
\* has read all the server sent it (Session's Poll runs before FrameLoans::Frame each frame: Session.cpp:1708, 2072).
Settled ==
    \A g \in Games : /\ sIn[g] => c2s[g] = << >>
                     /\ (cState[g] # "out" /\ ~loading[g]) => s2c[g] = << >>
Quick == Slow \/ Settled

-----------------------------------------------------------------------------
(* ---- what each game shows ---- *)

\* Our player is in a suit of this frame: the owner in theirs; a borrower in the copy lent to them (named or ownerless),
\* or in the copy a loaded save was made in, until the clean-up sends them out.
OwnIn(g) == IF g = Owner THEN oIn ELSE stage[g] = "worn" \/ cleanup[g] = "in"

\* Our status (Party's SampleStatus, Party.cpp:640-690): in power armor, and the frame named by its spawn id while it is
\* lent to us and not ownerless (FrameLoans::WornSpawnOf, FrameLoans.cpp:1204-1209); any other suit by our own reference,
\* which no other game resolves to its copy of the frame.
StatusOf(g) ==
    IF g = Owner THEN (IF oIn THEN -1 ELSE 0)
    ELSE IF stage[g] = "worn" THEN (IF ownerless[g] \/ bSid[g] = 0 THEN -1 ELSE bSid[g])
    ELSE IF cleanup[g] = "in" THEN -1
    ELSE 0

\* RemotePlayers' frame hide (UpdateOriginal, RemotePlayers.cpp:965-1075): a friend's status names the frame by its spawn
\* id, which resolves here to our own reference of it (Spawns::LocalOf): the owner's real frame (left alone while our
\* player is in it: ArmorFrames::ChooseLentOriginal's kInUse), or our copy.
Hidden(g) ==
    IF g = Owner THEN oShare > 0 /\ ~oIn /\ \E p \in Games : p # g /\ seen[g][p] = oShare
    ELSE know[g] # 0 /\ \E p \in Games : p # g /\ seen[g][p] = know[g]

\* The frame stands here, drawn: the owner's (not worn, not hidden); a copy of the spawn (not hidden, and not the copy our
\* player wears on loan, which the engine disables).
Standing(g) ==
    IF g = Owner THEN ~oIn /\ ~Hidden(g)
    ELSE know[g] # 0 /\ ~Hidden(g) /\ ~(stage[g] = "worn" /\ ~ownerless[g] /\ bSid[g] = know[g])

\* Suits of this frame g shows: standing, plus our player in one, plus each friend whose status has them in one (their
\* stand-in in a frame copy).
Shown(g) == (IF Standing(g) THEN 1 ELSE 0) +
            Cardinality({p \in Games : (p = g /\ OwnIn(g)) \/ (p # g /\ seen[g][p] # 0)})

-----------------------------------------------------------------------------
Init ==
    /\ sIn = [g \in Games |-> TRUE]
    /\ spawn = 0 /\ nextSid = 1 /\ loan = NoLoan
    /\ cState = [g \in Games |-> "in"]
    /\ c2s = [g \in Games |-> << >>]
    /\ s2c = [g \in Games |-> << >>]
    /\ oShare = 0 /\ oIn = FALSE /\ oLent = NoLoan
    /\ stage = [g \in Games |-> "none"]
    /\ bSid = [g \in Games |-> 0]
    /\ ownerless = [g \in Games |-> FALSE]
    /\ kit = [g \in Games |-> "none"]
    /\ held = [g \in Games |-> FALSE]
    /\ stash = [g \in Games |-> 0]
    /\ forfeit = [g \in Games |-> 0]
    /\ cleanup = [g \in Games |-> "none"]
    /\ know = [g \in Games |-> 0]
    /\ lentTo = [g \in Games |-> NoLent]
    /\ seen = [g \in Games |-> [p \in Games |-> 0]]
    /\ loading = [g \in Games |-> FALSE]
    /\ saved = [g \in Games |-> Snap0]
    /\ nAsks = 0 /\ nUses = 0 /\ nDrops = 0 /\ nLoads = 0 /\ nSaves = 0 /\ nLoadings = 0
    /\ lostToWalk = FALSE /\ nWalks = 0 /\ oHeld = FALSE

-----------------------------------------------------------------------------
(* ---- the borrower's loan ends (FrameLoans.cpp Finish, 686-808) ---- *)

\* The lent piece is gathered from our copy and from our player and removed; one seen while worn and not found (put
\* somewhere) is forfeit (FrameLoan::Forfeits, 737-748). The kReturnFrame to send (a_send, not ownerless: 749-771).
FinishMsg(b, send, ended) == IF send /\ ~ownerless[b] /\ bSid[b] # 0 THEN <<MReturn(bSid[b], ended)>> ELSE << >>
FinishVars(b) ==
    /\ forfeit' = [forfeit EXCEPT ![b] = IF kit[b] = "gone" /\ held[b] THEN @ + 1 ELSE @]
    /\ kit' = [kit EXCEPT ![b] = "none"]
    /\ stage' = [stage EXCEPT ![b] = "none"]
    /\ bSid' = [bSid EXCEPT ![b] = 0]
    /\ ownerless' = [ownerless EXCEPT ![b] = FALSE]
    /\ held' = [held EXCEPT ![b] = FALSE]

-----------------------------------------------------------------------------
(* ---- the borrower's game ---- *)

\* Our player presses E on our copy (KeepOut -> Press, FrameLoans.cpp:1278-1331, FrameLoan::ChoosePress): asked when no loan
\* or ask of ours is under way and kFrameLent named nobody else for it; sends kBorrowFrame (1303-1312). A hidden copy (a
\* friend wears it) has no collision and is not drawn: not pressed.
Press(b) ==
    /\ b \in Borrowers /\ nAsks < MaxAsks
    /\ InSess(b) /\ ~loading[b] /\ ~OwnIn(b)
    /\ stage[b] = "none" /\ cleanup[b] = "none"
    /\ know[b] # 0 /\ ~Hidden(b)
    /\ ~(lentTo[b].s = know[b] /\ lentTo[b].b \notin {NoGame, b})
    /\ stage' = [stage EXCEPT ![b] = "asked"]
    /\ bSid' = [bSid EXCEPT ![b] = know[b]]
    /\ c2s' = [c2s EXCEPT ![b] = Send(b, <<MBorrow(know[b])>>)]
    /\ nAsks' = nAsks + 1
    /\ UNCHANGED <<srv, cState, s2c, own, ownerless, kit, held, stash, forfeit, cleanup, know, lentTo, seen, loading,
                   saved, nUses, nDrops, nLoads, nSaves, nLoadings, walk>>

\* ASK_TIMEOUT (FrameLoan.h:78; FrameLoans.cpp Frame 1638-1648): the ask is given up and the server told (kReturnFrame,
\* ended). Ten seconds: every word sent before it has been read (Quick): the owner's game is on a loading screen, or the
\* answer was lost.
AskGiveUp(b) ==
    /\ stage[b] = "asked" /\ ~loading[b]
    /\ Quick
    /\ c2s' = [c2s EXCEPT ![b] = Send(b, <<MReturn(bSid[b], TRUE)>>)]
    /\ stage' = [stage EXCEPT ![b] = "none"]
    /\ bSid' = [bSid EXCEPT ![b] = 0]
    /\ UNCHANGED <<srv, cState, s2c, own, ownerless, kit, held, stash, forfeit, cleanup, know, lentTo, seen, loading,
                   saved, nAsks, nUses, nDrops, nLoads, nSaves, nLoadings, walk>>

\* Our player gets into the copy lent to us (the frame gate lets them: FrameLoans::KeepOut 1334-1347), or back into it
\* within EXIT_SETTLE. FrameLoan::NextStep kWorn (FrameLoan.h:122-124, 133-134; FrameLoans.cpp 1649-1665): the lent
\* items are looked for (ConfirmHeld) as the engine moves the pieces onto our player.
\* Getting in takes seconds (Quick).
GetIn(b) ==
    /\ ~loading[b] /\ Quick
    /\ \/ stage[b] = "lent" /\ know[b] = bSid[b]
       \/ stage[b] = "out"
    /\ stage' = [stage EXCEPT ![b] = "worn"]
    /\ held' = [held EXCEPT ![b] = @ \/ kit[b] \in {"copy", "player"}]
    /\ kit' = [kit EXCEPT ![b] = IF @ = "copy" THEN "player" ELSE @]
    /\ UNCHANGED <<srv, cState, c2s, s2c, own, bSid, ownerless, stash, forfeit, cleanup, know, lentTo, seen, loading,
                   saved, nAsks, nUses, nDrops, nLoads, nSaves, nLoadings, walk>>

\* Out of it (NextStep kOut, FrameLoan.h:130-131): the engine moves the pieces back into the frame.
GetOut(b) ==
    /\ stage[b] = "worn" /\ ~loading[b]
    /\ stage' = [stage EXCEPT ![b] = "out"]
    /\ kit' = [kit EXCEPT ![b] = IF @ = "player" THEN "copy" ELSE @]
    /\ UNCHANGED <<srv, cState, c2s, s2c, own, bSid, ownerless, held, stash, forfeit, cleanup, know, lentTo, seen,
                   loading, saved, nAsks, nUses, nDrops, nLoads, nSaves, nLoadings, walk>>

\* Out for EXIT_SETTLE (NextStep kReturn, FrameLoan.h:132-139): Finish(true, false) (FrameLoans.cpp:1670-1672): the return
\* with where the frame stands and what came back.
Return(b) ==
    /\ stage[b] = "out" /\ ~loading[b]
    /\ c2s' = [c2s EXCEPT ![b] = Send(b, FinishMsg(b, TRUE, FALSE))]
    /\ FinishVars(b)
    /\ UNCHANGED <<srv, cState, s2c, own, stash, cleanup, know, lentTo, seen, loading, saved, nAsks, nUses, nDrops,
                   nLoads, nSaves, nLoadings, walk>>

\* Lent and never got into within ENTER_TIMEOUT, or our copy went (NextStep kReturn from kLent, FrameLoan.h:122-129):
\* given back unworn, Finish(true, true).
EnterTimeout(b) ==
    /\ stage[b] = "lent" /\ ~loading[b]
    /\ c2s' = [c2s EXCEPT ![b] = Send(b, FinishMsg(b, TRUE, TRUE))]
    /\ FinishVars(b)
    /\ UNCHANGED <<srv, cState, s2c, own, stash, cleanup, know, lentTo, seen, loading, saved, nAsks, nUses, nDrops,
                   nLoads, nSaves, nLoadings, walk>>

\* Our player puts the lent piece somewhere while in the frame or just out of it (a power armor station, a chest, a
\* vendor; a core used up): our game no longer finds it at the return.
Stash(b) ==
    /\ b \in Stashers /\ stash[b] = 0 /\ ~loading[b]
    /\ stage[b] \in {"worn", "out"} /\ kit[b] \in {"player", "copy"}
    /\ kit' = [kit EXCEPT ![b] = "gone"]
    /\ stash' = [stash EXCEPT ![b] = @ + 1]
    /\ UNCHANGED <<srv, cState, c2s, s2c, own, stage, bSid, ownerless, held, forfeit, cleanup, know, lentTo, seen,
                   loading, saved, nAsks, nUses, nDrops, nLoads, nSaves, nLoadings, walk>>

\* After the load of a save made in the frame (FrameLoans::OnGameLoaded 1821-1859, RunCleanup 1066-1143): our player is
\* sent out of that copy, which goes with the lent piece; one not found is forfeit (1132-1135).
Cleanup(b) ==
    /\ cleanup[b] = "in" /\ ~loading[b]
    /\ forfeit' = [forfeit EXCEPT ![b] = IF kit[b] = "gone" /\ held[b] THEN @ + 1 ELSE @]
    /\ kit' = [kit EXCEPT ![b] = "none"]
    /\ held' = [held EXCEPT ![b] = FALSE]
    /\ cleanup' = [cleanup EXCEPT ![b] = "none"]
    /\ UNCHANGED <<srv, cState, c2s, s2c, own, stage, bSid, ownerless, stash, know, lentTo, seen, loading, saved,
                   nAsks, nUses, nDrops, nLoads, nSaves, nLoadings, walk>>

\* Fix "sendout": a game in a session wearing an ownerless suit whose owner is in that session sends its player out of it
\* (as the clean-up after a load does: SendOut, FrameLoans.cpp:1089), and the suit and the kit copy go as they get out.
SendOut(b) ==
    /\ "sendout" \in Fixes
    /\ stage[b] = "worn" /\ ownerless[b] /\ ~loading[b]
    /\ InSess(b) /\ InSess(Owner)
    /\ stage' = [stage EXCEPT ![b] = "out"]
    /\ kit' = [kit EXCEPT ![b] = IF @ = "player" THEN "copy" ELSE @]
    /\ UNCHANGED <<srv, cState, c2s, s2c, own, bSid, ownerless, held, stash, forfeit, cleanup, know, lentTo, seen,
                   loading, saved, nAsks, nUses, nDrops, nLoads, nSaves, nLoadings, walk>>

-----------------------------------------------------------------------------
(* ---- the owner's game ---- *)

\* Our frame, not worn, is offered as a spawn (NpcSync's frame walk: FrameShare::SharesMade, FrameShare.h:199-208, a lent
\* one too; Spawns' kReportSpawn).
OwnerShare ==
    /\ InSess(Owner) /\ ~loading[Owner]
    /\ oShare = 0 /\ ~oIn
    /\ oShare' = -1
    /\ c2s' = [c2s EXCEPT ![Owner] = Send(Owner, <<MReport>>)]
    /\ UNCHANGED <<srv, cState, s2c, oIn, oLent, bor, know, lentTo, seen, loading, saved, nAsks, nUses, nDrops, nLoads,
                   nSaves, nLoadings, walk>>

\* Our player in our frame: it is shared no more (SharesMade: wornHere, FrameShare.h:204); its spawn is released at
\* the next scan (kReleaseActors), its copies go.
OwnerUnshare ==
    /\ oIn /\ oShare > 0 /\ ~loading[Owner]
    /\ oShare' = 0
    /\ c2s' = [c2s EXCEPT ![Owner] = Send(Owner, <<MRelease(oShare)>>)]
    /\ UNCHANGED <<srv, cState, s2c, oIn, oLent, bor, know, lentTo, seen, loading, saved, nAsks, nUses, nDrops, nLoads,
                   nSaves, nLoadings, walk>>

\* Our player gets into our frame: not while it is lent or offered (RemotePlayers::KeepOutOfFrame, RemotePlayers.cpp
\* 3204-3221, LentOutTo at 3215; the gate's word, FriendFrame::Kept), nor while it is hidden (a friend wears it).
OwnerGetIn ==
    /\ nUses < MaxUses /\ ~oIn /\ ~loading[Owner] /\ Quick
    /\ oLent.st = "none" /\ ~Hidden(Owner)
    /\ oIn' = TRUE
    /\ nUses' = nUses + 1
    /\ UNCHANGED <<srv, cState, c2s, s2c, oShare, oLent, bor, know, lentTo, seen, loading, saved, nAsks, nDrops, nLoads,
                   nSaves, nLoadings, walk>>

OwnerGetOut ==
    /\ oIn /\ ~loading[Owner]
    /\ oIn' = FALSE
    /\ UNCHANGED <<srv, cState, c2s, s2c, oShare, oLent, bor, know, lentTo, seen, loading, saved, nAsks, nUses, nDrops,
                   nLoads, nSaves, nLoadings, walk>>

\* Our player goes far enough away (on foot, or a fast travel) that the cell our frame stands in unloads. A frame our game
\* made at runtime is not persistent: the engine frees it with its cell, so the frame walk finds it no more (NpcSync's
\* ShareMade: MadeFrameRef finds nothing, FrameShare::SharesMade's found), its spawn is let go (kReleaseActors) and the
\* server ends its loan (endLoansOfGoneSpawns): the friend wearing it is sent out (the lender at Bunker Hill, 0.29.10).
\* Coming back, the cell loads again and the frame is shared afresh (OwnerShare). Fix "keeplent": our game holds a frame
\* it lends persistent (FrameLoan::ChooseHold, Equipment::HoldFrame) from the offer (oHeld) until it is let go
\* (HoldLetGo), so its cell unloading frees it no more and nothing is let go while it is held.
OwnerWalk ==
    /\ nWalks < MaxWalks /\ InSess(Owner) /\ ~loading[Owner]
    /\ oShare > 0 /\ ~oIn
    /\ ~("keeplent" \in Fixes /\ (oHeld \/ oLent.st # "none"))
    /\ oShare' = 0
    /\ c2s' = [c2s EXCEPT ![Owner] = Send(Owner, <<MWalkRelease(oShare)>>)]
    /\ nWalks' = nWalks + 1
    /\ UNCHANGED <<srv, cState, s2c, oIn, oLent, bor, know, lentTo, seen, loading, saved, nAsks, nUses, nDrops, nLoads,
                   nSaves, nLoadings, lostToWalk, oHeld>>

\* Fix "keeplent": the held frame is let go (FrameLoans' UpdateHeld) once it is neither offered nor lent and an offer of
\* it given up is HOLD_AFTER_OFFER (2 min) old (FrameLoan::ChooseHold): long past any word still on its way, so Settled
\* (whatever Slow says: no stall of the model's lasts two minutes). The code waits for its 3D too, which only holds longer.
HoldLetGo ==
    /\ "keeplent" \in Fixes /\ oHeld /\ oLent.st = "none" /\ ~loading[Owner]
    /\ Settled
    /\ oHeld' = FALSE
    /\ UNCHANGED <<srv, cState, c2s, s2c, own, bor, know, lentTo, seen, loading, saved, nAsks, nUses, nDrops, nLoads,
                   nSaves, nLoadings, lostToWalk, nWalks>>

\* LEND_WAIT (FrameLoans.cpp:118, 1698-1705): our offer never confirmed is forgotten; our frame is ours again. Fifteen
\* seconds (Quick). With "keeplent" it stays held (oHeld) for HOLD_AFTER_OFFER: the server may grant it late.
LendExpire ==
    /\ oLent.st = "offered" /\ ~loading[Owner]
    /\ Quick
    /\ oLent' = NoLoan
    /\ UNCHANGED <<srv, cState, c2s, s2c, oShare, oIn, bor, know, lentTo, seen, loading, saved, nAsks, nUses, nDrops,
                   nLoads, nSaves, nLoadings, walk>>

-----------------------------------------------------------------------------
(* ---- every game: what it hears (Session.cpp:694, 876-888, and Spawns) ---- *)

RecvWelcome(g) ==
    /\ Hears(g) /\ Head(s2c[g]).t = "welcome"
    /\ cState' = [cState EXCEPT ![g] = "in"]
    /\ s2c' = [s2c EXCEPT ![g] = Tail(@)]
    /\ UNCHANGED <<srv, c2s, own, bor, know, lentTo, seen, loading, saved, nAsks, nUses, nDrops, nLoads, nSaves,
                   nLoadings, walk>>

\* kSpawned: a copy of the frame is placed (Spawns::Add; SpawnBook::Theirs::DecideFrame).
RecvSpawned(g) ==
    /\ Hears(g) /\ Head(s2c[g]).t = "spawned"
    /\ know' = [know EXCEPT ![g] = Head(s2c[g]).s]
    /\ s2c' = [s2c EXCEPT ![g] = Tail(@)]
    /\ UNCHANGED <<srv, cState, c2s, own, bor, lentTo, seen, loading, saved, nAsks, nUses, nDrops, nLoads, nSaves,
                   nLoadings, walk>>

\* kActorOwners, nobody: the spawn is over, its copy goes (Spawns::OnOwners). The copy our player wears is held
\* (FrameLoans::LentToUs, Spawns.cpp:1688): it is no copy of the spawn's from now on.
RecvGone(g) ==
    /\ Hears(g) /\ Head(s2c[g]).t = "gone"
    /\ know' = [know EXCEPT ![g] = IF @ = Head(s2c[g]).s THEN 0 ELSE @]
    /\ s2c' = [s2c EXCEPT ![g] = Tail(@)]
    /\ UNCHANGED <<srv, cState, c2s, own, bor, lentTo, seen, loading, saved, nAsks, nUses, nDrops, nLoads, nSaves,
                   nLoadings, walk>>

\* kActorOwners, ours: our frame's spawn id.
RecvGrant(g) ==
    /\ Hears(g) /\ Head(s2c[g]).t = "grant"
    /\ oShare' = IF oShare = -1 THEN Head(s2c[g]).s ELSE oShare
    /\ s2c' = [s2c EXCEPT ![g] = Tail(@)]
    /\ UNCHANGED <<srv, cState, c2s, oIn, oLent, bor, know, lentTo, seen, loading, saved, nAsks, nUses, nDrops, nLoads,
                   nSaves, nLoadings, walk>>

\* kLoanAsked (FrameLoans::OnLoanAsked, FrameLoans.cpp:1412-1436): lent (offered, with the kit) when the spawn is our frame,
\* here, nobody in it, and not lent or offered already (FrameLoan::ChooseLend, FrameLoan.h:396-408); else refused.
RecvAsked(g) ==
    /\ Hears(g) /\ Head(s2c[g]).t = "asked"
    /\ LET m == Head(s2c[g])
           ok == oShare = m.s /\ ~oIn /\ ~(oLent.st # "none" /\ oLent.s = m.s)
       IN /\ oLent' = IF ok THEN [st |-> "offered", b |-> m.b, s |-> m.s] ELSE oLent
          /\ c2s' = [c2s EXCEPT ![g] = Send(g, <<MLend(m.b, m.s, ok)>>)]
          /\ oHeld' = (oHeld \/ ("keeplent" \in Fixes /\ ok))
    /\ s2c' = [s2c EXCEPT ![g] = Tail(@)]
    /\ UNCHANGED <<srv, cState, oShare, oIn, bor, know, lentTo, seen, loading, saved, nAsks, nUses, nDrops, nLoads,
                   nSaves, nLoadings, lostToWalk, nWalks>>

\* kFrameLent (FrameLoans::OnFrameLent, FrameLoans.cpp:1438-1585). Everyone notes who holds it (1442-1444). The owner's
\* offer is confirmed (1473-1478); one forgotten after LEND_WAIT is taken up all the same while the frame is still ours
\* and shared under that spawn (the late confirm, 1450-1471). The borrower: a refusal ends its ask (1485-1493); a word
\* on a spawn it holds already is "told again" and ignored (1495-1497); a lend it no longer asks for, or whose copy is
\* gone, is given back (1498-1510); else the kit goes into its copy (1511-1584). Fix "toldagain": an ownerless suit of
\* that spawn is no loan held: such a word is given back too.
OwnerLent(m) ==
    IF ~m.ok THEN UNCHANGED oLent
    ELSE IF oLent.st # "none" /\ oLent.s = m.s
         THEN oLent' = [oLent EXCEPT !.st = "granted"]
         ELSE IF oShare = m.s
              THEN oLent' = [st |-> "granted", b |-> m.b, s |-> m.s]
              ELSE UNCHANGED oLent

BorrowerLent(g, m) ==
    LET askedFor == stage[g] = "asked" /\ bSid[g] = m.s IN
    CASE ~m.ok ->
            /\ IF askedFor THEN /\ stage' = [stage EXCEPT ![g] = "none"] /\ bSid' = [bSid EXCEPT ![g] = 0]
                           ELSE UNCHANGED <<stage, bSid>>
            /\ UNCHANGED <<c2s, kit>>
      [] bSid[g] = m.s /\ stage[g] # "none" /\ ~askedFor /\ ~("toldagain" \in Fixes /\ ownerless[g]) ->
            UNCHANGED <<c2s, stage, bSid, kit>>
      [] ~askedFor \/ know[g] # m.s ->
            /\ c2s' = [c2s EXCEPT ![g] = Send(g, <<MReturn(m.s, TRUE)>>)]
            /\ IF askedFor THEN /\ stage' = [stage EXCEPT ![g] = "none"] /\ bSid' = [bSid EXCEPT ![g] = 0]
                           ELSE UNCHANGED <<stage, bSid>>
            /\ UNCHANGED kit
      [] OTHER ->
            /\ stage' = [stage EXCEPT ![g] = "lent"]
            /\ kit' = [kit EXCEPT ![g] = "copy"]
            /\ UNCHANGED <<c2s, bSid>>

RecvLent(g) ==
    /\ Hears(g) /\ Head(s2c[g]).t = "lent"
    /\ LET m == Head(s2c[g]) IN
       /\ lentTo' = IF m.ok THEN [lentTo EXCEPT ![g] = [b |-> m.b, s |-> m.s]] ELSE lentTo
       /\ IF g = Owner
          THEN OwnerLent(m) /\ UNCHANGED <<c2s, stage, bSid, kit>>
          ELSE IF m.b = g
               THEN BorrowerLent(g, m) /\ UNCHANGED oLent
               ELSE UNCHANGED <<c2s, oLent, stage, bSid, kit>>
    \* "keeplent": the late confirm holds the frame again (UpdateHeld holds every frame lent).
    /\ oHeld' = (oHeld \/ ("keeplent" \in Fixes /\ g = Owner /\ oLent'.st # "none"))
    /\ s2c' = [s2c EXCEPT ![g] = Tail(@)]
    /\ UNCHANGED <<srv, cState, oShare, oIn, ownerless, held, stash, forfeit, cleanup, know, seen, loading, saved,
                   nAsks, nUses, nDrops, nLoads, nSaves, nLoadings, lostToWalk, nWalks>>

\* kFrameReturned (FrameLoans::OnFrameReturned, FrameLoans.cpp:1587-1624). Everyone forgets who held it (1590). The owner's
\* loan of that spawn is over (OnReturnedToUs 962-999: found by spawn id alone). The borrower, on an ended loan of its
\* spawn (the server ended it: 1602-1623): an ask is forgotten, an unworn loan given back without a word, and a worn one
\* goes on ownerless.
RecvReturned(g) ==
    /\ Hears(g) /\ Head(s2c[g]).t = "returned"
    /\ LET m == Head(s2c[g]) IN
       /\ lentTo' = IF lentTo[g].s = m.s THEN [lentTo EXCEPT ![g] = NoLent] ELSE lentTo
       /\ IF g = Owner
          THEN /\ oLent' = IF oLent.st # "none" /\ oLent.s = m.s THEN NoLoan ELSE oLent
               /\ UNCHANGED bor
          ELSE /\ UNCHANGED oLent
               /\ IF m.b = g /\ bSid[g] = m.s /\ m.e
                  THEN CASE stage[g] = "asked" ->
                              /\ stage' = [stage EXCEPT ![g] = "none"] /\ bSid' = [bSid EXCEPT ![g] = 0]
                              /\ UNCHANGED <<ownerless, kit, held, forfeit>>
                         [] stage[g] = "lent" -> FinishVars(g)
                         [] stage[g] \in {"worn", "out"} ->
                              /\ ownerless' = [ownerless EXCEPT ![g] = TRUE]
                              /\ UNCHANGED <<stage, bSid, kit, held, forfeit>>
                         [] OTHER -> UNCHANGED <<stage, bSid, ownerless, kit, held, forfeit>>
                  ELSE UNCHANGED <<stage, bSid, ownerless, kit, held, forfeit>>
               /\ UNCHANGED <<stash, cleanup>>
    /\ s2c' = [s2c EXCEPT ![g] = Tail(@)]
    /\ UNCHANGED <<srv, cState, c2s, oShare, oIn, know, seen, loading, saved, nAsks, nUses, nDrops, nLoads, nSaves,
                   nLoadings, walk>>

\* kPlayerLeft: their stand-in goes, and with it any hide of theirs (RemotePlayers' ShowOriginal).
RecvLeft(g) ==
    /\ Hears(g) /\ Head(s2c[g]).t = "left"
    /\ seen' = [seen EXCEPT ![g][Head(s2c[g]).p] = 0]
    /\ s2c' = [s2c EXCEPT ![g] = Tail(@)]
    /\ UNCHANGED <<srv, cState, c2s, own, bor, know, lentTo, loading, saved, nAsks, nUses, nDrops, nLoads, nSaves,
                   nLoadings, walk>>

\* A status (sent several times a second, the latest kept): every friend's view of p is p's now.
Status(p) ==
    /\ InSess(p) /\ ~loading[p]
    /\ LET v == StatusOf(p)
           to == {g \in Games : g # p /\ InSess(g) /\ ~loading[g]}
       IN /\ \E g \in to : seen[g][p] # v
          /\ seen' = [g \in Games |-> IF g \in to THEN [seen[g] EXCEPT ![p] = v] ELSE seen[g]]
    /\ UNCHANGED <<srv, cState, c2s, s2c, own, bor, know, lentTo, loading, saved, nAsks, nUses, nDrops, nLoads, nSaves,
                   nLoadings, walk>>

-----------------------------------------------------------------------------
(* ---- saves, loads and loading screens ---- *)

\* A save (src/main.cpp:660-675): an unworn loan is given back first (EndUnwornBeforeSave, FrameLoans.cpp:1394-1400), then
\* the world is saved: the copy our player wears with them in it (Spawns.cpp:2834, KeepsThroughSave) and the LOAN record
\* (BeforeSave 1363-1392: the lent items seen while worn, this world's forfeits).
Save(g) ==
    /\ g \in Loaders /\ nSaves < MaxLoads /\ ~loading[g]
    /\ nSaves' = nSaves + 1
    /\ IF g = Owner
       THEN /\ saved' = [saved EXCEPT ![g] = [Snap0 EXCEPT !.worn = oIn]]
            /\ UNCHANGED <<c2s, bor>>
       ELSE IF stage[g] = "lent"
            THEN /\ c2s' = [c2s EXCEPT ![g] = Send(g, FinishMsg(g, TRUE, TRUE))]
                 /\ FinishVars(g)
                 /\ saved' = [saved EXCEPT ![g] = [worn |-> cleanup[g] = "in", kit |-> "none", held |-> FALSE,
                                                   stash |-> stash[g], forfeit |-> forfeit[g]]]
                 /\ UNCHANGED <<stash, cleanup>>
            ELSE /\ saved' = [saved EXCEPT ![g] = [worn |-> stage[g] \in {"worn", "out"} \/ cleanup[g] = "in",
                                                   kit |-> kit[g], held |-> held[g], stash |-> stash[g],
                                                   forfeit |-> forfeit[g]]]
                 /\ UNCHANGED <<c2s, bor>>
    /\ UNCHANGED <<srv, cState, s2c, own, know, lentTo, seen, loading, nAsks, nUses, nDrops, nLoads, nLoadings, walk>>

\* A load (Session::OnGameLoaded, Session.cpp:2213-2230): the world is the save's. The owner's game lets its spawns go
\* (Spawns::OnGameLoaded, Spawns.cpp:2918-2971) and forgets its loans (FrameLoans::OnGameLoaded 1821-1832); the
\* borrower's forgets its loan (no return), and its next world request ends it at the server (Server.cpp:5250-5252);
\* a save made in the frame is cleaned up (Cleanup).
Load(g) ==
    /\ g \in Loaders /\ nLoads < MaxLoads /\ ~loading[g]
    /\ nLoads' = nLoads + 1
    /\ IF g = Owner
       THEN /\ oShare # -1
            /\ oIn' = saved[g].worn
            /\ oLent' = NoLoan
            /\ oShare' = 0
            /\ c2s' = IF oShare > 0 THEN [c2s EXCEPT ![g] = Send(g, <<MRelease(oShare)>>)] ELSE c2s
            /\ UNCHANGED bor
       ELSE /\ stage' = [stage EXCEPT ![g] = "none"]
            /\ bSid' = [bSid EXCEPT ![g] = 0]
            /\ ownerless' = [ownerless EXCEPT ![g] = FALSE]
            /\ kit' = [kit EXCEPT ![g] = saved[g].kit]
            /\ held' = [held EXCEPT ![g] = saved[g].held]
            /\ stash' = [stash EXCEPT ![g] = saved[g].stash]
            /\ forfeit' = [forfeit EXCEPT ![g] = saved[g].forfeit]
            /\ cleanup' = [cleanup EXCEPT ![g] = IF saved[g].worn THEN "in" ELSE "none"]
            /\ c2s' = [c2s EXCEPT ![g] = Send(g, <<MWorld>>)]
            /\ UNCHANGED own
    \* The load forgets what our game held (FrameLoans::BeforeLoad): the loaded world's frame is the save's.
    /\ oHeld' = IF g = Owner THEN FALSE ELSE oHeld
    /\ UNCHANGED <<srv, cState, s2c, know, lentTo, seen, loading, saved, nAsks, nUses, nDrops, nSaves, nLoadings,
                   lostToWalk, nWalks>>

\* A loading screen (a door): nothing is read, no frame runs, the player does nothing, until it ends.
LoadingStart(g) ==
    /\ ~loading[g] /\ nLoadings < MaxLoadings
    /\ loading' = [loading EXCEPT ![g] = TRUE]
    /\ nLoadings' = nLoadings + 1
    /\ UNCHANGED <<srv, cState, c2s, s2c, own, bor, know, lentTo, seen, saved, nAsks, nUses, nDrops, nLoads, nSaves, walk>>
LoadingEnd(g) ==
    /\ loading[g]
    /\ loading' = [loading EXCEPT ![g] = FALSE]
    /\ UNCHANGED <<srv, cState, c2s, s2c, own, bor, know, lentTo, seen, saved, nAsks, nUses, nDrops, nLoads, nSaves,
                   nLoadings, walk>>

-----------------------------------------------------------------------------
(* ---- the server ---- *)

\* endLoans (Server.cpp:1672-1690): a lent one ends with kFrameReturned (ended) to everyone; one only asked for with a
\* refusal to whoever asked and its end to the owner (tellAskOver 1664-1668).
EndF(ends) ==
    IF loan.st = "none" \/ ~ends THEN None
    ELSE IF loan.st = "granted" THEN All(<<MReturned(loan.b, loan.s, TRUE)>>)
    ELSE Cat(Only(loan.b, <<MLent(loan.b, loan.s, FALSE)>>), Only(Owner, <<MReturned(loan.b, loan.s, TRUE)>>))
LoanAfter(ends) == IF loan.st # "none" /\ ends THEN NoLoan ELSE loan

Reads(g, t) == c2s[g] # << >> /\ sIn[g] /\ Head(c2s[g]).t = t

\* kBorrowFrame (handleBorrow, Server.cpp:4418-4454): passed on to the owner's game when the spawn is theirs and they are
\* here, nobody else holds or asks for it and the asker has no other; told again to its holder; else refused.
SrvBorrow(b) ==
    /\ Reads(b, "borrow")
    /\ LET s == Head(c2s[b]).s
           ownerOk == spawn = s /\ s # 0 /\ Reaches(Owner)
           another == loan.st # "none" /\ loan.s # s /\ loan.b = b
           heldOther == loan.st # "none" /\ loan.s = s /\ loan.b # b
       IN CASE ~ownerOk \/ another \/ heldOther ->
                 /\ s2c' = Deliver(Only(b, <<MLent(b, s, FALSE)>>), NoGame) /\ UNCHANGED loan
            [] loan.st = "granted" ->
                 /\ s2c' = Deliver(Only(b, <<MLent(b, s, TRUE)>>), NoGame) /\ UNCHANGED loan
            [] OTHER ->
                 /\ loan' = [st |-> "asked", b |-> b, s |-> s]
                 /\ s2c' = Deliver(Only(Owner, <<MAsked(b, s)>>), NoGame)
    /\ c2s' = [c2s EXCEPT ![b] = Tail(@)]
    /\ UNCHANGED <<sIn, spawn, nextSid, cState, own, bor, know, lentTo, seen, loading, saved, nAsks, nUses, nDrops,
                   nLoads, nSaves, nLoadings, walk>>

\* kLendFrame (handleLend 4461-4494): only an answer to the ask passed on, for a spawn still the owner's. A refusal goes
\* to the asker; a lend to an asker gone ends at once; else granted, kFrameLent to everyone.
SrvLend(g) ==
    /\ Reads(g, "lend")
    /\ LET m == Head(c2s[g])
           valid == g = Owner /\ loan.st = "asked" /\ loan.b = m.b /\ loan.s = m.s /\ spawn = m.s
       IN CASE ~valid -> UNCHANGED <<loan, s2c>>
            [] ~m.ok ->
                 /\ loan' = NoLoan
                 /\ s2c' = Deliver(Only(m.b, <<MLent(m.b, m.s, FALSE)>>), NoGame)
            [] ~Reaches(m.b) ->
                 /\ loan' = NoLoan
                 /\ s2c' = Deliver(All(<<MReturned(m.b, m.s, TRUE)>>), NoGame)
            [] OTHER ->
                 /\ loan' = [loan EXCEPT !.st = "granted"]
                 /\ s2c' = Deliver(All(<<MLent(m.b, m.s, TRUE)>>), NoGame)
    /\ c2s' = [c2s EXCEPT ![g] = Tail(@)]
    /\ UNCHANGED <<sIn, spawn, nextSid, cState, own, bor, know, lentTo, seen, loading, saved, nAsks, nUses, nDrops,
                   nLoads, nSaves, nLoadings, walk>>

\* kReturnFrame (handleReturn 4500-4546): only the holder's (or asker's) word; an ask taken back is told to the owner
\* alone (tellAskOver), a loan's end to everyone.
SrvReturn(b) ==
    /\ Reads(b, "return")
    /\ LET m == Head(c2s[b]) IN
       CASE loan.st = "none" \/ loan.s # m.s \/ loan.b # b -> UNCHANGED <<loan, s2c>>
         [] loan.st = "asked" ->
              /\ loan' = NoLoan
              /\ s2c' = Deliver(Only(Owner, <<MReturned(b, m.s, TRUE)>>), NoGame)
         [] OTHER ->
              /\ loan' = NoLoan
              /\ s2c' = Deliver(All(<<MReturned(b, m.s, m.e)>>), NoGame)
    /\ c2s' = [c2s EXCEPT ![b] = Tail(@)]
    /\ UNCHANGED <<sIn, spawn, nextSid, cState, own, bor, know, lentTo, seen, loading, saved, nAsks, nUses, nDrops,
                   nLoads, nSaves, nLoadings, walk>>

\* kReportSpawn (handleSpawn 4344-4413): a new spawn id, kSpawned to the others, kActorOwners to all.
SrvReport(g) ==
    /\ Reads(g, "report")
    /\ spawn' = nextSid
    /\ nextSid' = nextSid + 1
    /\ s2c' = Deliver([k \in Games |-> IF k = g THEN <<MGrant(nextSid)>> ELSE <<MSpawned(nextSid)>>], NoGame)
    /\ c2s' = [c2s EXCEPT ![g] = Tail(@)]
    /\ UNCHANGED <<sIn, loan, cState, own, bor, know, lentTo, seen, loading, saved, nAsks, nUses, nDrops, nLoads, nSaves,
                   nLoadings, walk>>

\* kReleaseActors (handleRelease 4132-4157): the spawn erased, kActorOwners nobody, and its loans end
\* (endLoansOfGoneSpawns 1692-1694, at 4156). One let go because the frame was freed with its cell (OwnerWalk) that ends
\* a granted loan is noted (lostToWalk).
SrvRelease(g) ==
    /\ Reads(g, "release")
    /\ LET m == Head(c2s[g])
           s == m.s
           gone == spawn = s /\ s # 0
           ends == gone /\ loan.s = s
       IN /\ spawn' = IF gone THEN 0 ELSE spawn
          /\ loan' = LoanAfter(ends)
          /\ s2c' = Deliver(Cat(IF gone THEN AllBut(g, <<MGone(s)>>) ELSE None, EndF(ends)), NoGame)
          /\ lostToWalk' = (lostToWalk \/ (ends /\ loan.st = "granted" /\ m.w))
    /\ c2s' = [c2s EXCEPT ![g] = Tail(@)]
    /\ UNCHANGED <<sIn, nextSid, cState, own, bor, know, lentTo, seen, loading, saved, nAsks, nUses, nDrops, nLoads,
                   nSaves, nLoadings, nWalks, oHeld>>

\* The world asked for after a load (handleActorStates, Server.cpp:5250-5252): a frame lent to the loader goes back.
SrvWorld(g) ==
    /\ Reads(g, "world")
    /\ LET ends == loan.b = g IN
       /\ loan' = LoanAfter(ends)
       /\ s2c' = Deliver(EndF(ends), NoGame)
    /\ c2s' = [c2s EXCEPT ![g] = Tail(@)]
    /\ UNCHANGED <<sIn, spawn, nextSid, cState, own, bor, know, lentTo, seen, loading, saved, nAsks, nUses, nDrops,
                   nLoads, nSaves, nLoadings, walk>>

\* kHello: the welcome, the spawns held now (Server.cpp:2142-2147) and the frames lent out now (2148-2153). Read once the
\* server has let the old connection go.
SrvHello(g) ==
    /\ c2s[g] # << >> /\ Head(c2s[g]).t = "hello" /\ ~sIn[g]
    /\ c2s' = [c2s EXCEPT ![g] = Tail(@)]
    /\ sIn' = [sIn EXCEPT ![g] = TRUE]
    /\ s2c' = IF cState[g] # "out"
              THEN [s2c EXCEPT ![g] = @ \o <<MWelcome>>
                                         \o (IF spawn # 0 /\ g # Owner THEN <<MSpawned(spawn)>> ELSE << >>)
                                         \o (IF loan.st = "granted" THEN <<MLent(loan.b, loan.s, TRUE)>> ELSE << >>)]
              ELSE s2c
    /\ UNCHANGED <<spawn, nextSid, loan, cState, own, bor, know, lentTo, seen, loading, saved, nAsks, nUses, nDrops,
                   nLoads, nSaves, nLoadings, walk>>

-----------------------------------------------------------------------------
(* ---- links ---- *)

\* The server stops hearing g (leave, Server.cpp:1761-1807): kPlayerLeft to the others (1768), its spawns released
\* (releaseAll 1556-1585, 1775), its loans end, lent to it or of its frame (1806-1807).
ServerDrop(g) ==
    /\ g \in Droppers /\ sIn[g]
    /\ LET new == ~(cState[g] = "out" \/ HelloPending(g))
       IN /\ new => nDrops < MaxDrops
          /\ nDrops' = IF new THEN nDrops + 1 ELSE nDrops
    /\ LET gone == g = Owner /\ spawn # 0
           ends == loan.b = g \/ g = Owner
           f == Cat(Cat(AllBut(g, <<MLeft(g)>>), IF gone THEN AllBut(g, <<MGone(spawn)>>) ELSE None), EndF(ends))
       IN /\ s2c' = Deliver(f, g)
          /\ spawn' = IF gone THEN 0 ELSE spawn
          /\ loan' = LoanAfter(ends)
    /\ sIn' = [sIn EXCEPT ![g] = FALSE]
    /\ c2s' = [c2s EXCEPT ![g] = SelectSeq(@, LAMBDA m : m.t = "hello")]
    /\ UNCHANGED <<nextSid, cState, own, bor, know, lentTo, seen, loading, saved, nAsks, nUses, nLoads, nSaves,
                   nLoadings, walk>>

\* g notices its link gone (Session.cpp:1261-1262): FrameLoans::Reset (FrameLoans.cpp:1861-1892): every game's word on
\* loans and lenders goes, our frames' offers and loans too; a loan worn goes on, ownerless, its spawn id let go; an
\* unworn one is given back without a word (Finish(false, true)); an ask is forgotten. Then Spawns::Reset (2973-3023:
\* the copies go, ours are forgotten) and RemotePlayers::RemoveAll (the stand-ins and their hides).
ClientDrop(g) ==
    /\ g \in Droppers /\ cState[g] \in {"in", "joining"}
    /\ LET another == sIn[g] \/ cState[g] = "joining"
       IN /\ another => nDrops < MaxDrops
          /\ nDrops' = IF another THEN nDrops + 1 ELSE nDrops
    /\ cState' = [cState EXCEPT ![g] = "out"]
    /\ s2c' = [s2c EXCEPT ![g] = << >>]
    /\ c2s' = [c2s EXCEPT ![g] = SelectSeq(@, LAMBDA m : m.t # "hello")]
    /\ know' = [know EXCEPT ![g] = 0]
    /\ lentTo' = [lentTo EXCEPT ![g] = NoLent]
    /\ seen' = [seen EXCEPT ![g] = [p \in Games |-> 0]]
    /\ IF g = Owner
       THEN /\ oLent' = NoLoan /\ oShare' = 0
            /\ UNCHANGED <<oIn, bor>>
       ELSE /\ UNCHANGED own
            /\ CASE stage[g] \in {"worn", "out"} ->
                      /\ ownerless' = [ownerless EXCEPT ![g] = TRUE]
                      /\ bSid' = [bSid EXCEPT ![g] = 0]
                      /\ UNCHANGED <<stage, kit, held, forfeit>>
                 [] stage[g] = "lent" -> FinishVars(g)
                 [] stage[g] = "asked" ->
                      /\ stage' = [stage EXCEPT ![g] = "none"] /\ bSid' = [bSid EXCEPT ![g] = 0]
                      /\ UNCHANGED <<ownerless, kit, held, forfeit>>
                 [] OTHER -> UNCHANGED <<stage, bSid, ownerless, kit, held, forfeit>>
            /\ UNCHANGED <<stash, cleanup>>
    /\ UNCHANGED <<srv, loading, saved, nAsks, nUses, nLoads, nSaves, nLoadings, walk>>

Rejoin(g) ==
    /\ cState[g] = "out"
    /\ cState' = [cState EXCEPT ![g] = "joining"]
    /\ c2s' = [c2s EXCEPT ![g] = @ \o <<MHello>>]
    /\ UNCHANGED <<srv, s2c, own, bor, know, lentTo, seen, loading, saved, nAsks, nUses, nDrops, nLoads, nSaves,
                   nLoadings, walk>>

-----------------------------------------------------------------------------
Next ==
    \/ OwnerShare \/ OwnerUnshare \/ OwnerGetIn \/ OwnerGetOut \/ LendExpire \/ OwnerWalk \/ HoldLetGo
    \/ \E b \in Others :
          \/ Press(b) \/ AskGiveUp(b) \/ GetIn(b) \/ GetOut(b) \/ Return(b) \/ EnterTimeout(b) \/ Stash(b)
          \/ Cleanup(b) \/ SendOut(b) \/ SrvBorrow(b) \/ SrvReturn(b)
    \/ \E g \in Games :
          \/ RecvWelcome(g) \/ RecvSpawned(g) \/ RecvGone(g) \/ RecvGrant(g) \/ RecvAsked(g) \/ RecvLent(g)
          \/ RecvReturned(g) \/ RecvLeft(g) \/ Status(g)
          \/ Save(g) \/ Load(g) \/ LoadingStart(g) \/ LoadingEnd(g)
          \/ SrvLend(g) \/ SrvReport(g) \/ SrvRelease(g) \/ SrvWorld(g) \/ SrvHello(g)
          \/ ServerDrop(g) \/ ClientDrop(g) \/ Rejoin(g)

Spec == Init /\ [][Next]_vars

-----------------------------------------------------------------------------
(* ---- properties ---- *)

TypeOK ==
    /\ loan.st \in {"none", "asked", "granted"}
    /\ oLent.st \in {"none", "offered", "granted"}
    /\ \A g \in Games : stage[g] \in {"none", "asked", "lent", "worn", "out"}
    /\ \A g \in Games : kit[g] \in {"none", "copy", "player", "gone"}
    /\ \A g \in Games : cState[g] \in {"in", "joining", "out"}
    /\ lostToWalk \in BOOLEAN
    /\ oHeld \in BOOLEAN
    \* one frame: a loan is always of its live spawn (endLoansOfGoneSpawns), so one entry stands for the server's map
    /\ loan.st # "none" => (loan.s = spawn /\ spawn # 0)

Holder == IF loan.st = "granted" THEN loan.b ELSE NoGame

\* Everyone in, nothing in flight, no loading screen, every status heard, every loan decided for good (no ask, no offer,
\* nobody lent and not in, nobody just out of it, no clean-up after a load waiting), the owner's frame shared when it is
\* not worn, and (fix "sendout") nobody left in an ownerless suit.
Quiescent ==
    /\ \A g \in Games : InSess(g) /\ c2s[g] = << >> /\ s2c[g] = << >> /\ ~loading[g]
    /\ \A g, p \in Games : g # p => seen[g][p] = StatusOf(p)
    /\ \A b \in Others : stage[b] \in {"none", "worn"} /\ cleanup[b] = "none"
    /\ oLent.st # "offered"
    /\ (oIn => oShare = 0) /\ (~oIn => oShare > 0)
    /\ ("sendout" \in Fixes => \A b \in Others : ~(stage[b] = "worn" /\ ownerless[b]))

\* A loan is never ended because its owner's player walked away from the frame: only the borrower, a load, a player
\* leaving or the owner's own use of it end one. Checked at every state, not only at rest.
NoLoanLostToWalk == ~lostToWalk

\* At most one player is in a suit of the frame.
OneWearerAtRest == Quiescent => Cardinality({p \in Games : OwnIn(p)}) <= 1

\* Every game shows the frame once: standing, or worn by one player.
FrameOnceAtRest == Quiescent => \A g \in Games : Shown(g) = 1

\* A loan the server holds is held: its borrower wears the frame (not ownerless), and nobody else is kept from it.
LoanHeldAtRest == Quiescent => (Holder # NoGame => stage[Holder] = "worn" /\ ~ownerless[Holder] /\ bSid[Holder] = loan.s)

\* Every game agrees who holds it: each game's word on it, the owner's loan, and who wears it on loan.
HolderAgreeAtRest ==
    Quiescent =>
        /\ \A g \in Others : lentTo[g].b = Holder
        /\ (oLent.st = "granted") = (Holder # NoGame)
        /\ Holder # NoGame => oLent.b = Holder
        /\ \A b \in Others : (stage[b] = "worn" /\ ~ownerless[b]) => b = Holder

\* A hidden frame or copy is shown again once the loan ends: hidden only while its holder wears it.
ShownAgainAtRest ==
    Quiescent => \A g \in Games : Hidden(g) => (Holder # NoGame /\ stage[Holder] = "worn" /\ ~ownerless[Holder])

\* No copy of the kit is left in a borrower's world but one forfeit (FrameLoan.h:262-270): a copy only while a suit is
\* worn, and every copy put somewhere stands for a forfeit (or will, as the worn loan it was put away in ends).
KitAtRest ==
    Quiescent => \A b \in Others : /\ kit[b] # "none" => stage[b] = "worn"
                                   /\ stash[b] <= forfeit[b] + (IF kit[b] = "gone" /\ held[b] THEN 1 ELSE 0)
=============================================================================
