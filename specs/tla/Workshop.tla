------------------------------ MODULE Workshop ------------------------------
(***************************************************************************)
(* The host-owned shared settlement (bSharedWorkshop): a friend's build at  *)
(* one of the host's settlements is a numbered request the host's game      *)
(* performs on its own pieces (src/game/WorkshopSync.cpp HandOver,          *)
(* OnRequest, MakeRequests; SharedWorkshop.h Requests). Its answer turns    *)
(* the friend's piece into their copy of the host's (Adopt); no answer in   *)
(* ANSWER_WAIT (15 s) is taken as a refusal, and the friend keeps the piece *)
(* as their own and reports it (KeepOwn). Every game places a copy of what  *)
(* the others report, unless a piece of its own of the same object stands   *)
(* at the spot (WorkshopApply.h OursAt). The server keeps every reported    *)
(* piece (common/WorkshopStore.h) and relays the requests and answers       *)
(* (common/Server.cpp). A friend's pieces at the host's settlement are the  *)
(* host's, so a friend's save keeps none of them.                           *)
(*                                                                          *)
(* One spot: the friend builds one piece there; the host may scrap its own. *)
(* Two games: the host's (loopback, never fails) and the friend's.          *)
(* README.md maps every variable and action to the code (file:line).        *)
(***************************************************************************)
EXTENDS Naturals, Sequences, FiniteSets, TLC

CONSTANTS
    H, F,            \* the host's game and the friend's (model values)
    MaxDisconnects,  \* failures of the friend's link
    Slow,            \* TRUE: the host's answer can take longer than ANSWER_WAIT with the link up (a busy host)
    Silent,          \* TRUE: the link can fail unnoticed past ANSWER_WAIT (its 20 s timeout is longer than the 15 s)
    Fixes            \* suggested fixes (README): a subset of {"late", "resend", "reask"}; {} is the code

Players == {H, F}

VARIABLES
    \* ---- the friend's game
    fPiece,   \* the friend's own piece: "none", "pending" (asked of the host), "kept" (its own, KeepOwn), "adopted" (now its
              \* copy of the host's piece)
    fCopyH,   \* the friend's world has a copy of the host's piece
    fReq,     \* the request: "none", "open" (SharedWorkshop::Requests pending), "expired" (taken as refused)
    fRep,     \* the friend reported its piece as its own (KeepOwn) and has not withdrawn that report
    \* ---- the host's game
    hPiece,   \* the host's piece: "none", "making" (created, its 3D awaited: `making`), "built"
    hCopyF,   \* the host's world has a copy of the friend's own piece
    \* ---- the server
    book,     \* the pieces the server keeps at the spot, by builder (WorkshopStore built): a subset of {H, F}
    sIn,      \* the server has the friend welcomed
    cState,   \* the friend's link: "in", "joining", "out"
    c2s, s2c, \* the friend's link, both ways
    h2s, s2h, \* the host's (loopback, ordered, never fails)
    \* ---- ghosts and bounds
    asked,    \* the friend built (asked once in a run)
    scrapped, \* the host scrapped its piece
    nDisc

fstate == <<fPiece, fCopyH, fReq, fRep>>
hstate == <<hPiece, hCopyF>>
net    == <<c2s, s2c, h2s, s2h>>
vars   == <<fstate, hstate, book, sIn, cState, net, asked, scrapped, nDisc>>

Msg(t, p) == [t |-> t, p |-> p]
MReq      == Msg("req", F)        \* kReportWorkshopRequest / kWorkshopRequest (kBuild)
MAns      == Msg("ans", "made")   \* kReportWorkshopAnswer / kWorkshopAnswer (kApplied)
MAnsGone  == Msg("ans", "gone")   \* ... kNoSuchPiece to a build asked again that the host made and scrapped since
MItem(b)  == Msg("item", b)       \* kReportWorkshopItem / kWorkshopItem kPlaced, builder b
MGone(b)  == Msg("gone", b)       \* kReportWorkshopItem kScrapped (or kReportWorkshopGone), builder b
MHello    == Msg("hello", F)
MWelcome(b) == Msg("welcome", b)  \* kWelcome and the pieces of the others (sendWorkshop: the host's, if b holds H) ...
MOwn(b)   == Msg("own", b)        \* ... and the friend's own the server keeps (sendOwnWorkshop, kOwnWorkshopItems)

HelloPending == \E j \in 1..Len(c2s) : c2s[j].t = "hello"
ReachesF == sIn /\ cState # "out" /\ ~HelloPending
SendF(ms) == IF sIn THEN c2s \o ms ELSE c2s
ToF(ms) == IF ReachesF THEN s2c \o ms ELSE s2c

-----------------------------------------------------------------------------
Init ==
    /\ fPiece = "none" /\ fCopyH = FALSE /\ fReq = "none" /\ fRep = FALSE
    /\ hPiece = "none" /\ hCopyF = FALSE
    /\ book = {}
    /\ sIn = TRUE /\ cState = "in"
    /\ c2s = << >> /\ s2c = << >> /\ h2s = << >> /\ s2h = << >>
    /\ asked = FALSE /\ scrapped = FALSE /\ nDisc = 0

-----------------------------------------------------------------------------
(* ---- the friend's game ---- *)

\* The friend places a piece at the host's settlement: it stands in their world, and the host's game is asked to make it
\* its own (OnPlaced WorkshopSync.cpp:786-796 -> HandOver 5573-5665, Requests::Open SharedWorkshop.h:139).
FBuild ==
    /\ ~asked /\ cState = "in" /\ fPiece = "none"
    /\ asked' = TRUE
    /\ fPiece' = "pending" /\ fReq' = "open"
    /\ c2s' = SendF(<<MReq>>)
    /\ UNCHANGED <<fCopyH, fRep, hstate, book, sIn, cState, s2c, h2s, s2h, scrapped, nDisc>>

\* No answer in ANSWER_WAIT (Requests::Expire, SharedWorkshop.h:174; WARN at WorkshopSync.cpp:7456): taken as refused, so
\* the piece is the friend's own and reported as theirs (KeepOwn 5441-5452). Late when the host is slow (Slow) or the link
\* is failing unnoticed (Silent: its 20 s timeout is longer than the 15 s).
FExpire ==
    /\ fReq = "open" /\ cState = "in"
    /\ Slow \/ (Silent /\ ~sIn)
    /\ fReq' = "expired"
    /\ fPiece' = IF fPiece = "pending" THEN "kept" ELSE fPiece
    /\ fRep' = IF fPiece = "pending" THEN TRUE ELSE fRep
    /\ c2s' = IF fPiece = "pending" THEN SendF(<<MItem(F)>>) ELSE c2s
    /\ UNCHANGED <<fCopyH, hstate, book, sIn, cState, s2c, h2s, s2h, asked, scrapped, nDisc>>

FHears == cState # "out" /\ s2c # << >>
FPop == s2c' = Tail(s2c)

\* kWorkshopAnswer (OnAnswer 8123-8129: an answer to no open request is counted and dropped; Answered 5524-5569 -> Adopt
\* 5397-5438). Fix "late": a kApplied to a request taken as refused adopts all the same (Requests::TakeLate). With fixes
\* "late" or "reask", a piece that stops being the friend's own (adopted, or gone with the host's: Outcome::kDrop) has the
\* friend's own report of it withdrawn (a scrap of theirs, sent while the piece is still theirs to report).
FRecvAns ==
    /\ FHears /\ Head(s2c).t = "ans"
    /\ FPop
    /\ LET made     == Head(s2c).p = "made"
           withdraw == fRep /\ {"late", "reask"} \cap Fixes # {}
       IN CASE fReq = "open" ->
                 /\ fReq' = "none"
                 /\ fPiece' = IF fPiece = "pending" THEN (IF made THEN "adopted" ELSE "none") ELSE fPiece
                 /\ fRep' = IF withdraw THEN FALSE ELSE fRep
                 /\ c2s' = IF withdraw THEN SendF(<<MGone(F)>>) ELSE c2s
            [] fReq = "expired" /\ "late" \in Fixes /\ fPiece = "kept" /\ made ->
                 /\ fReq' = "none"
                 /\ fPiece' = "adopted"
                 /\ fRep' = FALSE
                 /\ c2s' = SendF(<<MGone(F)>>)
            [] OTHER -> UNCHANGED <<fReq, fPiece, fRep, c2s>>
    /\ fCopyH' = IF fPiece' = "adopted" THEN FALSE ELSE fCopyH   \* (one copy of the host's piece: the adopted one)
    /\ UNCHANGED <<hstate, book, sIn, cState, h2s, s2h, asked, scrapped, nDisc>>

\* kWorkshopItem from the host (Session.cpp:976-985 -> Apply 10320 -> ApplyNow 3538 -> WorkshopApply::Place 261-330): no
\* copy where a piece of ours stands at the spot (OursAt, WorkshopApply.h:321-328; WorkshopSync.cpp:1647-1652), nor a
\* second copy of the same piece.
FRecvItem ==
    /\ FHears /\ Head(s2c).t = "item"
    /\ FPop
    /\ fCopyH' = IF fPiece = "none" THEN TRUE ELSE fCopyH
    /\ UNCHANGED <<fPiece, fReq, fRep, hstate, book, sIn, cState, c2s, h2s, s2h, asked, scrapped, nDisc>>

\* The host's piece scrapped: the copy goes (WorkshopApply::Apply kScrapped -> Discard, WorkshopApply.h:407-419); an
\* adopted piece is that copy.
FRecvGone ==
    /\ FHears /\ Head(s2c).t = "gone"
    /\ FPop
    /\ fCopyH' = FALSE
    /\ fPiece' = IF fPiece = "adopted" THEN "none" ELSE fPiece
    /\ UNCHANGED <<fReq, fRep, hstate, book, sIn, cState, c2s, h2s, s2h, asked, scrapped, nDisc>>

\* kWelcome and the pieces of the others (Server.cpp sendWorkshop 1429-1450, at 2216), placed as any (OursAt). Fix
\* "resend": a build still open is asked again (ResendAfterFailure, Requests::Resend), as it was and under its number.
FRecvWelcome ==
    /\ FHears /\ Head(s2c).t = "welcome"
    /\ FPop
    /\ cState' = "in"
    /\ fCopyH' = IF H \in Head(s2c).p /\ fPiece = "none" THEN TRUE ELSE fCopyH
    /\ c2s' = IF "resend" \in Fixes /\ fReq = "open" THEN SendF(<<MReq>>) ELSE c2s
    /\ UNCHANGED <<fPiece, fReq, fRep, hstate, book, sIn, h2s, s2h, asked, scrapped, nDisc>>

\* kOwnWorkshopItems (sendOwnWorkshop 1451, owed after the drop record, 3727-3779): those our world no longer has are
\* reported gone (kReportWorkshopGone -> WorkshopStore::Gone, Server.cpp:3592-3620; WorkshopAudit.h:16-24, AuditOwn via
\* Session.cpp:988-992): a piece of ours that stands (kept, or waiting: WorkshopAudit's kStands) is not. A piece our world
\* has that the list lacks is not looked for.
FRecvOwn ==
    /\ FHears /\ Head(s2c).t = "own"
    /\ FPop
    /\ c2s' = IF F \in Head(s2c).p /\ fPiece \in {"none", "adopted"} THEN SendF(<<MGone(F)>>) ELSE c2s
    /\ UNCHANGED <<fstate, hstate, book, sIn, cState, h2s, s2h, asked, scrapped, nDisc>>

-----------------------------------------------------------------------------
(* ---- the host's game ---- *)

HHears == s2h # << >>
HPop == s2h' = Tail(s2h)

\* kWorkshopRequest (OnRequest 8061-8121): judged (SharedWorkshop::Refusal, all passed here) and created; MakeRequests
\* (7281-7347) finishes it once its 3D is there. A request asked again (fix "resend") that is being made is answered once
\* made; one made already is answered again with its piece (SharedWorkshop::Served), or, scrapped since, as gone.
HRecvReq ==
    /\ HHears /\ Head(s2h).t = "req"
    /\ HPop
    /\ CASE hPiece = "none" /\ ~scrapped -> /\ hPiece' = "making" /\ UNCHANGED h2s
         [] hPiece = "built" -> /\ h2s' = h2s \o <<MAns>> /\ UNCHANGED hPiece
         [] hPiece = "none" /\ scrapped /\ "resend" \in Fixes -> /\ h2s' = h2s \o <<MAnsGone>> /\ UNCHANGED hPiece
         [] OTHER -> UNCHANGED <<hPiece, h2s>>
    /\ UNCHANGED <<fstate, hCopyF, book, sIn, cState, c2s, s2c, asked, scrapped, nDisc>>

\* The piece finished (FinishPiece, then Answer kApplied 6186-6189); its ItemPlacedEvent reports it as the host's
\* (ReportRef 552). The two go out in either order.
HFinish ==
    /\ hPiece = "making"
    /\ hPiece' = "built"
    /\ \/ h2s' = h2s \o <<MAns, MItem(H)>>
       \/ h2s' = h2s \o <<MItem(H), MAns>>
    /\ UNCHANGED <<fstate, hCopyF, book, sIn, cState, c2s, s2c, s2h, asked, scrapped, nDisc>>

\* The friend's own piece reported: a copy here unless a piece of ours stands at the spot (OursAt).
HRecvItem ==
    /\ HHears /\ Head(s2h).t = "item"
    /\ HPop
    /\ hCopyF' = IF hPiece # "built" THEN TRUE ELSE hCopyF
    /\ UNCHANGED <<fstate, hPiece, book, sIn, cState, c2s, s2c, h2s, asked, scrapped, nDisc>>

HRecvGone ==
    /\ HHears /\ Head(s2h).t = "gone"
    /\ HPop
    /\ hCopyF' = FALSE
    /\ UNCHANGED <<fstate, hPiece, book, sIn, cState, c2s, s2c, h2s, asked, scrapped, nDisc>>

\* The host scraps its piece in workshop mode (OnDestroyed 810-827: reported kScrapped).
HScrap ==
    /\ hPiece = "built"
    /\ hPiece' = "none" /\ scrapped' = TRUE
    /\ h2s' = h2s \o <<MGone(H)>>
    /\ UNCHANGED <<fstate, hCopyF, book, sIn, cState, c2s, s2c, s2h, asked, nDisc>>

-----------------------------------------------------------------------------
(* ---- the server ---- *)

\* From the host's game: an answer goes to the friend if they are still there (handleWorkshopAnswer 3905-3920: else
\* dropped); a piece kept (WorkshopStore::Report, WorkshopStore.h:78-122) and relayed (handleWorkshopItem 3536-3587); a
\* scrap erases it and is relayed if it erased something (WorkshopStore.h:111).
SrvFromH ==
    /\ h2s # << >>
    /\ h2s' = Tail(h2s)
    /\ LET m == Head(h2s) IN
          CASE m.t = "ans" -> /\ s2c' = ToF(<<m>>) /\ UNCHANGED book
            [] m.t = "item" -> /\ book' = book \cup {H} /\ s2c' = ToF(<<m>>)
            [] m.t = "gone" -> /\ book' = book \ {H} /\ s2c' = IF H \in book THEN ToF(<<m>>) ELSE s2c
    /\ UNCHANGED <<fstate, hstate, sIn, cState, c2s, s2h, asked, scrapped, nDisc>>

\* From the friend's game: a request goes to the host's game alone (handleWorkshopRequest 3874-3901); the friend's own
\* piece kept and relayed; a scrap or a gone erases it.
SrvFromF ==
    /\ c2s # << >> /\ sIn /\ Head(c2s).t # "hello"
    /\ c2s' = Tail(c2s)
    /\ LET m == Head(c2s) IN
          CASE m.t = "req" -> /\ s2h' = s2h \o <<m>> /\ UNCHANGED book
            [] m.t = "item" -> /\ book' = book \cup {F} /\ s2h' = s2h \o <<m>>
            [] m.t = "gone" -> /\ book' = book \ {F} /\ s2h' = IF F \in book THEN s2h \o <<m>> ELSE s2h
    /\ UNCHANGED <<fstate, hstate, sIn, cState, s2c, h2s, asked, scrapped, nDisc>>

SrvIgnore ==
    /\ c2s # << >> /\ ~sIn /\ Head(c2s).t # "hello"
    /\ c2s' = Tail(c2s)
    /\ UNCHANGED <<fstate, hstate, book, sIn, cState, s2c, h2s, s2h, asked, scrapped, nDisc>>

\* kHello: the welcome with the others' pieces, then the friend's own (Server.cpp welcome 5206-5225, sendWorkshop at 2216,
\* sendOwnWorkshop after the record 3727-3779). Leaving changes nothing of the book (leave 1737-1793).
SrvHello ==
    /\ c2s # << >> /\ Head(c2s).t = "hello"
    /\ c2s' = Tail(c2s)
    /\ sIn' = TRUE
    /\ s2c' = IF cState # "out" THEN s2c \o <<MWelcome(book \cap {H}), MOwn(book \cap {F})>> ELSE s2c
    /\ UNCHANGED <<fstate, hstate, book, cState, h2s, s2h, asked, scrapped, nDisc>>

-----------------------------------------------------------------------------
(* ---- the friend's link ---- *)

\* The friend's game notices the link gone (Session.cpp OnDisconnected -> WorkshopSync::Reset 10394-10402: every copy
\* removed, WorkshopApply::RemoveAll 446; ResetShared 7546-7575: a build still waiting goes, DropPending 7488-7503, the
\* requests are forgotten; a kept piece stays standing). Fix "resend" (Requests::LinkLost): a waiting build stays, its
\* request open, asked again after the welcome. Fix "reask" (with "resend"): a piece kept because its request expired, and
\* still standing as kept (StillKept), waits again too, asked anew under its number and still reported as the friend's own
\* until the answer comes, since its own report or the host's answer may have been lost with the link.
ClientDrop ==
    /\ cState \in {"in", "joining"}
    /\ LET another == sIn \/ cState = "joining"
       IN /\ another => nDisc < MaxDisconnects
          /\ nDisc' = IF another THEN nDisc + 1 ELSE nDisc
    /\ cState' = "out"
    /\ fCopyH' = FALSE
    /\ IF "resend" \in Fixes /\ "reask" \in Fixes /\ fReq = "expired" /\ fPiece = "kept"
          THEN /\ fPiece' = "pending"
               /\ fReq' = "open"
       ELSE IF "resend" \in Fixes /\ fReq = "open"
          THEN /\ fPiece' = fPiece
               /\ UNCHANGED fReq
          ELSE /\ fPiece' = IF fPiece \in {"pending", "adopted"} THEN "none" ELSE fPiece
               /\ fReq' = "none"
    /\ s2c' = << >>
    \* a hello not yet read goes with its connection: no welcome to it reaches the next one
    /\ c2s' =SelectSeq(c2s, LAMBDA m : m.t # "hello")
    /\ UNCHANGED <<fRep, hstate, book, sIn, h2s, s2h, asked, scrapped>>

ServerDrop ==
    /\ sIn
    /\ cState # "out" => nDisc < MaxDisconnects
    /\ nDisc' = IF cState # "out" THEN nDisc + 1 ELSE nDisc
    /\ sIn' = FALSE
    /\ c2s' = << >>
    /\ UNCHANGED <<fstate, hstate, book, cState, s2c, h2s, s2h, asked, scrapped>>

Rejoin ==
    /\ cState = "out"
    /\ cState' = "joining"
    /\ c2s' = c2s \o <<MHello>>
    /\ UNCHANGED <<fstate, hstate, book, sIn, s2c, h2s, s2h, asked, scrapped, nDisc>>

-----------------------------------------------------------------------------
Next ==
    \/ FBuild \/ FExpire \/ FRecvAns \/ FRecvItem \/ FRecvGone \/ FRecvWelcome \/ FRecvOwn
    \/ HRecvReq \/ HFinish \/ HRecvItem \/ HRecvGone \/ HScrap
    \/ SrvFromH \/ SrvFromF \/ SrvIgnore \/ SrvHello
    \/ ClientDrop \/ ServerDrop \/ Rejoin

Spec == Init /\ [][Next]_vars

-----------------------------------------------------------------------------
(* ---- properties ---- *)

TypeOK ==
    /\ fPiece \in {"none", "pending", "kept", "adopted"}
    /\ fReq \in {"none", "open", "expired"}
    /\ fRep \in BOOLEAN
    /\ hPiece \in {"none", "making", "built"}
    /\ book \subseteq Players
    /\ cState \in {"in", "joining", "out"}

\* What stands at the spot in each world.
ObjF == (IF fPiece \in {"pending", "kept", "adopted"} THEN 1 ELSE 0) + (IF fCopyH THEN 1 ELSE 0)
ObjH == (IF hPiece = "built" THEN 1 ELSE 0) + (IF hCopyF THEN 1 ELSE 0)

Quiescent ==
    /\ cState = "in" /\ sIn
    /\ c2s = << >> /\ s2c = << >> /\ h2s = << >> /\ s2h = << >>
    /\ hPiece # "making" /\ fReq # "open"

\* The piece exists once in the host's settlement: once in each world, once in the server's book.
OnceAtRest == Quiescent => ObjF <= 1 /\ ObjH <= 1 /\ Cardinality(book) <= 1
\* Both worlds show the same, and the book says what they show.
AgreeAtRest == Quiescent => ObjF = ObjH /\ (book # {} <=> ObjH = 1)
\* A piece built and not scrapped stands at the host's settlement.
NoLossAtRest == Quiescent => (asked /\ ~scrapped => ObjH = 1)
=============================================================================
