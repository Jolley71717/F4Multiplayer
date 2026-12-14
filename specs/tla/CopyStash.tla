------------------------------ MODULE CopyStash ------------------------------
(***************************************************************************)
(* What a friend keeps in our copy of the host's container, as the copy's  *)
(* cell attaches again with a report for it waiting (src/game/             *)
(* WorkshopSync.cpp, WorkshopApply.h, WorkshopInbox.h, WorkshopCells.h,    *)
(* SavedCopies.h).                                                          *)
(*                                                                          *)
(* Under the shared-workshop rule a friend's game shows each piece the     *)
(* host built as a copy of its own (WorkshopSync's Create). A friend who    *)
(* keeps their things in a box at the host's settlement keeps them in our  *)
(* copy of the host's box: the session's loot there (junk, ammo, aid) is   *)
(* the piece's, in the host's game, and our copy shows it; the rest        *)
(* (weapons, armor, anything no game shares) is in our copy alone. When a  *)
(* copy goes, WorkshopSync's Delete empties it into our player first (the   *)
(* console's removeallitems 00000014): right when the piece is gone (the   *)
(* host scrapped it, the session ended), and the whole stash in our        *)
(* player's pockets when the piece still stands and a new copy, empty,     *)
(* takes the old one's place.                                               *)
(*                                                                          *)
(* One copy C, holding our player's stash (stash: "copy"). Its cell is      *)
(* away; a report for the piece waits for that cell (WorkshopInbox's        *)
(* Pending) because it came while the cell wasn't loaded. Two ways there:  *)
(*   "saved":  our world loaded a save that held C (a save made in a       *)
(*             session writes every copy); the session sent its building   *)
(*             again after the load; C is the save's, named in the save's  *)
(*             record (SavedCopies::Book), not yet the session's.          *)
(*   "resent": C is the session's copy (WorkshopSync's copies); the        *)
(*             server sent the piece's report again (the host's game sends *)
(*             all its pieces again after each of its loads, and the       *)
(*             server sends a game the whole building after each world     *)
(*             request it makes, a gap's too).                              *)
(* Then the player comes back: the cell attaches, the copy's 3D loads, and *)
(* two looks a second apart, on their own clocks, find it: the cell look   *)
(* (NewlyAttachedCells, TryPendingNear: the waiting report gets in line,   *)
(* Drain applies it) and the saved-copies look (LookAtSavedCopies). Live's *)
(* own look for a copy whose handle went with the cell waits a second after *)
(* its last miss (LOOK_AGAIN_AFTER).                                        *)
(*                                                                          *)
(* README.md maps every variable and action to the code.                   *)
(***************************************************************************)
EXTENDS Naturals, TLC

CONSTANTS
    Triggers,   \* a subset of {"saved", "resent"}: how C came to wait (above)
    HostScraps, \* TRUE: the piece may be gone in the host's world since the save ("saved" only): no report claims C
    Fixes       \* suggested fixes (README): a subset of {"claim", "refind"}; {} is the code

VARIABLES
    trigger,   \* "saved" or "resent"
    scrapped,  \* the piece is gone in the host's world (no report for it comes)
    cell,      \* C's cell: "away" or "attached"
    has3D,     \* C's 3D is loaded
    cellSeen,  \* the cell look has seen the cell attached (attachedCells holds it)
    handle,    \* C's handle names it (WorkshopSync's Copy::ref)
    missed,    \* Live looked for C under its ID less than LOOK_AGAIN_AFTER ago and found nothing: it won't look again yet
    quiet,     \* the session's building came more than CLAIM_QUIET ago (claimInputAt)
    report,    \* the piece's report: "none", "pending" (waits for the cell), "queued" (in line), "applied"
    copyIn,    \* C: "save" (the save's, unclaimed), "kept" (the session's copy), "grave" (buried, to be deleted), "none"
    newCopy,   \* a second copy was made for the piece, empty of our player's things
    stash      \* our player's own things: "copy" (in C), "pockets" (Delete emptied C into our player)

vars == <<trigger, scrapped, cell, has3D, cellSeen, handle, missed, quiet, report, copyIn, newCopy, stash>>

TypeOK ==
    /\ trigger \in {"saved", "resent"}
    /\ scrapped \in BOOLEAN
    /\ cell \in {"away", "attached"}
    /\ {has3D, cellSeen, handle, missed, quiet, newCopy} \subseteq BOOLEAN
    /\ report \in {"none", "pending", "queued", "applied"}
    /\ copyIn \in {"save", "kept", "grave", "none"}
    /\ stash \in {"copy", "pockets"}

Init ==
    /\ trigger \in Triggers
    /\ scrapped \in (IF HostScraps /\ trigger = "saved" THEN BOOLEAN ELSE {FALSE})
    /\ cell = "away"
    /\ has3D = FALSE
    /\ cellSeen = FALSE
    /\ handle = FALSE
    /\ missed \in BOOLEAN
    /\ quiet = FALSE
    \* WorkshopApply.h Place 265-267: not Loaded, so filed under its cell (WorkshopInbox.h Wait 88, WorkshopCells.h Put 54).
    /\ report = IF scrapped THEN "none" ELSE "pending"
    /\ copyIn = IF trigger = "saved" THEN "save" ELSE "kept"
    /\ newCopy = FALSE
    /\ stash = "copy"

\* The player comes back: the cell attaches. C's handle went with the cell (Live 235-257: none while its cell isn't
\* loaded); whether Live's last miss was under a second ago is the Mirror's timing (it asks four times a second).
Attach ==
    /\ cell = "away"
    /\ cell' = "attached"
    /\ missed' \in BOOLEAN
    /\ UNCHANGED <<trigger, scrapped, has3D, cellSeen, handle, quiet, report, copyIn, newCopy, stash>>

Load3D ==
    /\ cell = "attached" /\ ~has3D
    /\ has3D' = TRUE
    /\ UNCHANGED <<trigger, scrapped, cell, cellSeen, handle, missed, quiet, report, copyIn, newCopy, stash>>

\* A second passes since Live's last miss (LOOK_AGAIN_AFTER, WorkshopSync.cpp 85).
ThrottleEnds ==
    /\ missed
    /\ missed' = FALSE
    /\ UNCHANGED <<trigger, scrapped, cell, has3D, cellSeen, handle, quiet, report, copyIn, newCopy, stash>>

\* Another caller's Live (the Mirror's) looks again under C's ID and finds it: its handle is kept (Live 245-252).
Refound ==
    /\ cell = "attached" /\ ~missed /\ ~handle /\ copyIn \in {"kept", "grave"}
    /\ handle' = TRUE
    /\ UNCHANGED <<trigger, scrapped, cell, has3D, cellSeen, missed, quiet, report, copyIn, newCopy, stash>>

\* No report has come for CLAIM_QUIET (SavedCopies.h 64; claimInputAt, stamped at each report's arrival 10657).
Quiet ==
    /\ ~quiet
    /\ quiet' = TRUE
    /\ UNCHANGED <<trigger, scrapped, cell, has3D, cellSeen, handle, missed, report, copyIn, newCopy, stash>>

\* The cell look (WorkshopSync.cpp Frame 10536-10560, every CELL_LOOK_INTERVAL): the cell is new to attachedCells
\* (NewlyAttachedCells 2202-2241), so what waits near it gets in line (TryPendingNear 2157-2160, WorkshopInbox.h Retry).
CellLook ==
    /\ cell = "attached" /\ ~cellSeen
    /\ cellSeen' = TRUE
    /\ report' = IF report = "pending" THEN "queued" ELSE report
    /\ UNCHANGED <<trigger, scrapped, cell, has3D, handle, missed, quiet, copyIn, newCopy, stash>>

\* Live's look as Place reads where the copy stands (StandingOf 979-997): through its handle, or under its ID unless it
\* missed under a second ago. With fix "refind" Place's look is never put off: the cell is attached, C is in memory.
Found == handle \/ (cell = "attached" /\ (~missed \/ "refind" \in Fixes))

\* The report's turn (Drain, Frame 10562; WorkshopSync::ApplyNow, WorkshopApply.h Apply 427-449, Place 263-370).
Drain ==
    /\ report = "queued"
    /\ report' = "applied"
    /\ CASE copyIn = "kept" /\ Found ->
                \* Follow: it stands where the report puts it (WorkshopApply.h 305-309).
                UNCHANGED <<copyIn, newCopy, handle>>
         [] copyIn = "kept" ->
                \* Not found: discarded and made again (WorkshopApply.h 310-316): Discard 2097-2102 buries it
                \* (Remove 1470-1487: no live reference), and Create makes a new one, empty (WorkshopApply.h 366-369).
                /\ copyIn' = "grave"
                /\ newCopy' = TRUE
                /\ UNCHANGED handle
         [] copyIn = "save" ->
                \* FindExisting takes the save's copy over (WorkshopApply.h 352-361): the session's from now on.
                /\ copyIn' = "kept"
                /\ handle' = TRUE
                /\ UNCHANGED newCopy
         [] OTHER ->
                /\ newCopy' = TRUE
                /\ UNCHANGED <<copyIn, handle>>
    /\ UNCHANGED <<trigger, scrapped, cell, has3D, cellSeen, missed, quiet, stash>>

\* Whether the session may still claim the save's copy (SavedCopies::SessionMayClaim, SavedCopies.h 67): reports in
\* line, or the building came less than CLAIM_QUIET ago. With fix "claim" also while the cell look hasn't seen C's
\* cell, or a report still waits near it (WorkshopInbox's Pending).
MayClaim ==
    \/ report = "queued"
    \/ ~quiet
    \/ "claim" \in Fixes /\ (~cellSeen \/ report = "pending")

\* The saved-copies look (LookAtSavedCopies 1594-1608, called each frame 10572, at most once a second): C is the save's
\* (Find 1548-1569: kOurs, not one of the session's copies), the session may no longer claim it, and it is ready (its 3D
\* in: DeferredDelete::Safe): removed (SavedCopies.h Look 164-196, Remove 1576-1590), Delete emptying it into our player.
SavedLook ==
    /\ copyIn = "save" /\ cell = "attached" /\ has3D
    /\ ~MayClaim
    /\ copyIn' = "none"
    /\ stash' = "pockets"
    /\ UNCHANGED <<trigger, scrapped, cell, has3D, cellSeen, handle, missed, quiet, report, newCopy>>

\* The graveyard's sweep (SweepGraveyard 1492-1518): the buried C, found again (Live), its 3D in, is deleted (Delete
\* 1441-1458: removeallitems 00000014, then gone).
GraveSweep ==
    /\ copyIn = "grave" /\ cell = "attached" /\ has3D
    /\ handle \/ ~missed
    /\ copyIn' = "none"
    /\ stash' = "pockets"
    /\ UNCHANGED <<trigger, scrapped, cell, has3D, cellSeen, handle, missed, quiet, report, newCopy>>

Next ==
    \/ Attach \/ Load3D \/ ThrottleEnds \/ Refound \/ Quiet \/ CellLook \/ Drain \/ SavedLook \/ GraveSweep

Spec == Init /\ [][Next]_vars

\* Nothing more to do: every look has been, every report applied, the copies settled.
AtRest == ~ENABLED Next

\* Our player's own things stay in the copy for as long as the piece stands in the host's world. Emptied into the player's
\* pockets is only for a piece that is gone (the host scrapped it, or the session ended: not modelled here).
StashStays == ~scrapped => stash = "copy"

\* Once all is settled the piece has one copy here, and a piece that is gone has none: the save's copy of a piece the
\* host scrapped since does go (the fix must not keep it for ever).
OneCopyAtRest ==
    AtRest =>
        IF scrapped THEN copyIn = "none" /\ ~newCopy
                    ELSE (IF copyIn \in {"save", "kept"} THEN 1 ELSE 0) + (IF newCopy THEN 1 ELSE 0) = 1

=============================================================================
