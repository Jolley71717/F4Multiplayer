---------------------------- MODULE SharedStorage ----------------------------
(***************************************************************************)
(* Shared storage: the host's container has one true copy, friends see    *)
(* views of it (src/game/StorageView.h, src/game/Storage.cpp,              *)
(* src/game/LootSync.h, src/game/ContainerLedger.h, common/StorageBook.h,  *)
(* common/Server.cpp).                                                      *)
(*                                                                          *)
(* One container C at the host's home, claimed by the host's game (the     *)
(* session file's owner table: since = 0), holding N of one item the      *)
(* session shares. The host's game lists what C holds (asOf: the first     *)
(* numbered change its world lacks) and applies friends' moves as they     *)
(* come numbered, finding a shortfall when C holds less than a take. A     *)
(* friend's game shows the server's book in its copy of C while its menu   *)
(* is open (a view); its takes and puts there are reported, each kept on   *)
(* its way (a flight) until it comes back numbered or refused. The server  *)
(* checks each against the book (StorageBook::Check), numbers it or        *)
(* refuses it, and sends every game each numbered change. A keeper's load  *)
(* makes its listing stale; a friend's load or rejoin is settled after its *)
(* catch-up: its numbered moves its world lacks are undone in the true     *)
(* copy (StorageBook::Settle), and its moves the session never numbered go *)
(* through late. Items are counts of one item kind; every move is one item *)
(* (as the server's own checks are by item and count, two moves of one     *)
(* sign look alike to the code that matches answers to moves, as here).    *)
(*                                                                          *)
(* README.md ("SharedStorage") maps each action to the code (file:line).   *)
(***************************************************************************)
EXTENDS Integers, Sequences, FiniteSets, TLC

CONSTANTS
    H,               \* the host's game: C's keeper (its link is the hosted server's loopback: it never fails)
    Friends,         \* the friends' games
    NoP,             \* nobody (player 0: a change the server makes, a settle's or a claim's)
    N,               \* how many of the item C holds at first
    Movers,          \* friends whose player takes and puts at their copy of C
    HostMoves,       \* TRUE: the host's player takes and puts at C too
    Loaders,         \* friends whose game may save and load
    KeeperLoads,     \* TRUE: the host's game may save and load
    Droppers,        \* friends whose link may fail (and who rejoin)
    MaxMoves,        \* players' takes and puts in all
    MaxViews,        \* friends' menus opened on C in all
    MaxSaves,        \* saves in all
    MaxLoads,        \* loads in all (friends' and the keeper's)
    MaxDisconnects,  \* link failures in all
    MaxDrops,        \* refusals past the refusals' budget (takeContainerChange: not answered at all)
    Fixes            \* suggested fixes (README.md): a subset of {"recount", "signed"}, and those the code has: {"takeout",
                     \* "bookback"} (finding 1), {"refresh"} (2), {"relist"} (3), {"resend"} (4), {"loaded"} (5) and {"ownonly",
                     \* "unpay"} (7). With none of them it is the code before the fixes

Players == {H} \cup Friends
NOTYET  == -1     \* StorageView::NOT_YET: a view's contents haven't come
NONUM   == -1     \* Protocol::STORAGE_NOT_NUMBERED

Min(a, b) == IF a < b THEN a ELSE b
Max(a, b) == IF a > b THEN a ELSE b

RECURSIVE FoldSeq(_, _, _)
FoldSeq(F(_, _), acc, s) == IF s = << >> THEN acc ELSE FoldSeq(F, F(acc, Head(s)), Tail(s))

RECURSIVE SumF(_, _)
SumF(f, S) == IF S = {} THEN 0 ELSE LET x == CHOOSE x \in S : TRUE IN f[x] + SumF(f, S \ {x})

\* The first position in s whose element satisfies P (0: none).
FirstIdx(s, P(_)) ==
    IF \E k \in 1..Len(s) : P(s[k]) THEN CHOOSE k \in 1..Len(s) : P(s[k]) /\ \A j \in 1..(k - 1) : ~P(s[j]) ELSE 0
Without(s, k) == SubSeq(s, 1, k - 1) \o SubSeq(s, k + 1, Len(s))
Sorted(S) == CHOOSE s \in [1..Cardinality(S) -> S] : \A a, b \in 1..Cardinality(S) : a < b => s[a] < s[b]

\* StorageBook's Move: a put adds, a take takes what is there.
MoveH(h, d) == IF d > 0 THEN h + d ELSE h - Min(h, -d)
\* The book's count (and a view's, fix "recount"). Fix "signed": a take the book lacks is counted all the same (the count
\* goes below 0), and a shortfall gives back what the take never had, so the book follows the true copy's order of
\* moves rather than the log's (the keeper's own moves are in its world before they are numbered).
BookMove(h, d) == IF "signed" \in Fixes THEN h + d ELSE MoveH(h, d)
\* What a view's contents say the book holds (a listing's stacks: none below 1; fix "signed": the count as it is).
Shown(h) == IF "signed" \in Fixes THEN h ELSE Max(0, h)

\* Messages: one shape for all. t: the type; i: a change's number; p: its player; d: its count (> 0 a put, < 0 a take);
\* w: (a ghost) the world of the mover's game it was made in; a, b: numbers; r: a refusal's reason; ls, sq: a set, a
\* sequence.
Msg(t, i, p, d, w, a, b, r, ls, sq) == [t |-> t, i |-> i, p |-> p, d |-> d, w |-> w, a |-> a, b |-> b, r |-> r, ls |-> ls, sq |-> sq]
\* game -> server
MoveM(d, w)      == Msg("move", 0, NoP, d, w, 0, 0, "", {}, << >>)        \* kReportContainer
ListM(asOf, h)   == Msg("list", 0, NoP, 0, 0, asOf, h, "", {}, << >>)     \* kReportStorage
ViewM(open)      == Msg("view", 0, NoP, 0, 0, IF open THEN 1 ELSE 0, 0, "", {}, << >>)  \* kStorageView
ShortM(i, miss)  == Msg("short", i, NoP, 0, 0, miss, 0, "", {}, << >>)    \* kReportStorageShort
SettleM(asked, nx, lf, lacking, late) == Msg("settle", lf, NoP, 0, 0, asked, nx, "", lacking, late)  \* kStorageSettle
ReqM(from)       == Msg("req", 0, NoP, 0, 0, from, 0, "", {}, << >>)      \* kRequestWorldState (a load)
HelloM(from)     == Msg("hello", 0, NoP, 0, 0, from, 0, "", {}, << >>)
\* server -> game
Chg(i, p, d, w)  == Msg("chg", i, p, d, w, 0, 0, "", {}, << >>)           \* a numbered container change
Contents(asOf, h) == Msg("contents", 0, NoP, 0, 0, asOf, h, "", {}, << >>) \* kStorageContents
Ref(d, i, r, w)  == Msg("ref", i, NoP, d, w, 0, 0, r, {}, << >>)          \* kStorageRefusal of a move (or a shortfall)
CloseM           == Msg("close", 0, NoP, 0, 0, 0, 0, "", {}, << >>)       \* kStorageRefusal, item 0: the view closed
WelcomeM         == Msg("welcome", 0, NoP, 0, 0, 0, 0, "", {}, << >>)     \* kWelcome, then the owner table
WorldM(from, cs) == Msg("world", 0, NoP, 0, 0, from, 0, "", {}, cs)       \* a world state's container changes
CaughtM(asked)   == Msg("caught", 0, NoP, 0, 0, asked, 0, "", {}, << >>)  \* kStorageCaughtUp

NoSave == [inv |-> 0, own |-> 0, next |-> 0, un |-> << >>, lacks |-> {}, lacksFrom |-> 0, gave |-> {}]
Fix(x) == x \in Fixes

VARIABLES
    \* ---- the host's game
    hc,         \* what C holds in the host's world (the true copy)
    hinv,       \* the host's player's inventory
    hNext,      \* the host's ledger: the first numbered change its world lacks
    hListed,    \* C listed since the host's world last loaded (Side::listed)
    hAsking,    \* the host's ledger asks the server for a world state (no listing meanwhile)
    hSave,      \* the host's save: [c, inv, next]
    \* ---- each friend's game: a record (FInit)
    fr,
    \* ---- links
    c2s, s2c,
    \* ---- the server
    log,        \* the session's numbered container changes at C: [p, d, w]
    fresh,      \* the book's listing of C is fresh
    held,       \* what the book holds of the item (while fresh)
    viewers,    \* friends whose view of C the book has
    lastViewed, \* friends whose view of C the book opened this server run (C is the one they viewed last): their late
                \* moves go through there
    rev,        \* friends' numbered moves the true copy undid: index -> [p, c] (c: what the undoing did)
    shorts,     \* numbered takes a shortfall was answered for: index -> [p, d] (whose, what was missing)
    sIn,        \* the server has the game welcomed
    settled,    \* the friend's game has settled its storage moves since its world last loaded (storageSettled)
    wAsked,     \* the world states the friend asked for on this connection (worldAsked)
    logged,     \* (a ghost) items the server logs it could not take back: a shortfall of a taker who is away ("they
                \* keep it") or of a change by nobody, what a settle found the true copy lacked (handleStorageShort,
                \* handleStorageSettle's shortfall lines)
    \* ---- bounds
    nMoves, nViews, nSaves, nLoads, nDisc, nDrops

hostVars  == <<hc, hinv, hNext, hListed, hAsking, hSave>>
srvVars   == <<log, fresh, held, viewers, lastViewed, rev, shorts, sIn, settled, wAsked, logged>>
boundVars == <<nMoves, nViews, nSaves, nLoads, nDisc, nDrops>>
vars      == <<hostVars, fr, c2s, s2c, srvVars, boundVars>>

\* A friend's game. inv: their player's inventory; own: their own stash in their copy (set aside while it shows the
\* true copy); copy: what their copy shows of the session's item while viewing; vopen, vfrom: the view (Side::View),
\* the first numbered change its contents lack; flights: their moves on their way (Side::flights: d, st the settle flag,
\* rs restored from a save, w a ghost); reports: the ledger's reports (Receiver::reports: d, w the world it was made in);
\* numbered: their numbered takes (index, count); lacks, lacksFrom: their numbered moves their world lacks; settling,
\* asked: Side::settling, the requests made on this connection (LootSync::Asked); next: the ledger's next number; rule:
\* Side::rule (the owner table known); conn: "in", "joining" (hello sent), "out"; wld: the world (a load makes another);
\* save: the save and its co-save record; lost: (a ghost) a refusal of a move made in this world was never undone;
\* used: (a ghost) what a take back found our player no longer had (Client::Apply's usedUp, kept for the log).
\* base: the ledger's next number as the world was loaded; gave: our numbered takes whose shortfall this world gave back
\* (fix "loaded"); puts: our puts since, [o, n] (when, how many are left to go by), ord: how many moves we made (fix
\* "takeout").
FInit == [inv |-> 0, own |-> 0, copy |-> 0, tc |-> 0, vopen |-> FALSE, vfrom |-> NOTYET, flights |-> << >>, reports |-> << >>,
          numbered |-> {}, lacks |-> {}, lacksFrom |-> 0, settling |-> FALSE, asked |-> 1, next |-> 0, rule |-> TRUE,
          conn |-> "in", wld |-> 0, save |-> NoSave, lost |-> FALSE, used |-> 0, snd |-> << >>,
          base |-> 0, gave |-> {}, puts |-> << >>, ord |-> 0]

Init ==
    /\ hc = N /\ hinv = 0 /\ hNext = 0 /\ hListed = TRUE /\ hAsking = FALSE
    /\ hSave = [c |-> N, inv |-> 0, next |-> 0]
    /\ fr = [g \in Friends |-> FInit]
    /\ c2s = [g \in Players |-> << >>]
    /\ s2c = [g \in Players |-> << >>]
    \* the session is under way: the host's game listed C (claimed before, kept since change 0), everyone settled
    /\ log = << >> /\ fresh = TRUE /\ held = N /\ viewers = {} /\ lastViewed = {}
    /\ rev = [x \in {} |-> 0] /\ shorts = [x \in {} |-> 0] /\ logged = 0
    /\ sIn = [g \in Players |-> TRUE] /\ settled = [g \in Players |-> TRUE] /\ wAsked = [g \in Players |-> 1]
    /\ nMoves = 0 /\ nViews = 0 /\ nSaves = 0 /\ nLoads = 0 /\ nDisc = 0 /\ nDrops = 0

Send(g, m) == c2s' = [c2s EXCEPT ![g] = Append(@, m)]
SendAll(g, ms) == c2s' = [c2s EXCEPT ![g] = @ \o ms]

-----------------------------------------------------------------------------
(* ---- the host's game (Storage.cpp's scan and Short; LootSync's TryApply for kUs) ---- *)

\* The host's player takes from or puts in C (its own move: reported, always numbered, StorageBook::Check kKeeper).
HostMove(d) ==
    /\ HostMoves /\ nMoves < MaxMoves
    /\ IF d < 0 THEN hc >= 1 ELSE hinv >= 1
    /\ hc' = hc + d /\ hinv' = hinv - d
    /\ Send(H, MoveM(d, 0))
    /\ nMoves' = nMoves + 1
    \* Fix "relist": C is listed again after a put of the host's own (the put may follow a take the book lacked).
    /\ hListed' = IF Fix("relist") /\ d > 0 THEN FALSE ELSE hListed
    /\ UNCHANGED <<hNext, hAsking, hSave, fr, s2c, srvVars, nViews, nSaves, nLoads, nDisc, nDrops>>

\* The scan lists C (Storage.cpp:870-914; LootSync::Listing: nothing while the ledger asks, asOf its next number).
HostList ==
    /\ ~hListed /\ ~hAsking
    /\ hListed' = TRUE
    /\ Send(H, ListM(hNext, hc))
    /\ UNCHANGED <<hc, hinv, hNext, hAsking, hSave, fr, s2c, srvVars, boundVars>>

\* A numbered change, in order (ContainerLedger: our own never go into the world; LootSync::TryApply 975-1060 for the
\* rest). A take C holds less of is a shortfall (LootSync.h:1055-1059 -> Storage::Short 1453: kReportStorageShort, and C
\* listed again). A change with count 0 (a take a shortfall emptied) is not valid: nothing applied.
HApply(acc, c) ==
    IF c.i # acc.next THEN acc
    ELSE LET a1 == [acc EXCEPT !.next = @ + 1]
         IN IF c.p = H \/ c.d = 0 THEN a1
            ELSE IF c.d < 0 /\ a1.hc < -c.d
                 THEN [a1 EXCEPT !.hc = 0, !.listed = FALSE, !.snd = Append(@, ShortM(c.i, -c.d - a1.hc))]
                 ELSE [a1 EXCEPT !.hc = @ + c.d]

HostRecv ==
    /\ s2c[H] # << >>
    /\ LET m   == Head(s2c[H])
           a0  == [hc |-> hc, next |-> hNext, listed |-> hListed, snd |-> << >>]
           res == CASE m.t = "chg"   -> HApply(a0, m)
                    [] m.t = "world" -> FoldSeq(HApply, a0, m.sq)
                    [] OTHER         -> a0
       IN /\ hc' = res.hc /\ hNext' = res.next /\ hListed' = res.listed
          /\ hAsking' = IF m.t = "world" THEN FALSE ELSE hAsking
          /\ SendAll(H, res.snd)
    /\ s2c' = [s2c EXCEPT ![H] = Tail(@)]
    /\ UNCHANGED <<hinv, hSave, fr, srvVars, boundVars>>

HostSave ==
    /\ KeeperLoads /\ nSaves < MaxSaves
    /\ hSave' = [c |-> hc, inv |-> hinv, next |-> hNext]
    /\ nSaves' = nSaves + 1
    /\ UNCHANGED <<hc, hinv, hNext, hListed, hAsking, fr, c2s, s2c, srvVars, nMoves, nViews, nLoads, nDisc, nDrops>>

\* The host's game loads its save: C and its player are the save's; it asks for what its world lacks (kLoad), and lists
\* C again once that has come (Side::UnlistAll).
HostLoad ==
    /\ KeeperLoads /\ nLoads < MaxLoads
    /\ hc' = hSave.c /\ hinv' = hSave.inv /\ hNext' = hSave.next
    /\ hListed' = FALSE /\ hAsking' = TRUE
    /\ Send(H, ReqM(hSave.next))
    /\ nLoads' = nLoads + 1
    /\ UNCHANGED <<hSave, fr, s2c, srvVars, nMoves, nViews, nSaves, nDisc, nDrops>>

-----------------------------------------------------------------------------
(* ---- a friend's game (StorageView::Side and Client; LootSync's report and SkipStorage) ---- *)

Shows(f) == f.vopen
\* Side::Refresh and Apply's StorageView sent again (StorageView.h:431-439, 1620-1622).
Refresh(f) == IF f.vopen /\ f.vfrom # NOTYET THEN [f EXCEPT !.vfrom = NOTYET, !.snd = Append(@, ViewM(TRUE))] ELSE f
\* engine.ChangePlayer: a take out of the player takes no more than they hold (the rest is usedUp, for the log).
PlayerBy(f, d) == [f EXCEPT !.inv = IF d < 0 THEN @ - Min(@, -d) ELSE @ + d,
                            !.used = IF d < 0 THEN @ + (-d - Min(f.inv, -d)) ELSE @]
\* Fix "takeout": what a take back finds our player no longer has, and that they put back into C after that take (made as
\* move o), is taken out of C again by a take of ours that nobody gets (not
\* while our moves are settling). With the menu closed the view is opened for it and closed again.
PaidBy(f, was, o) ==
    LET lack == f.used - was
        S    == {k \in 1..Len(f.puts) : f.puts[k].o > o}
        sum  == SumF([k \in S |-> f.puts[k].n], S)
        n    == Min(lack, sum)
        \* the oldest such puts pay first
        Left(k) == LET b == SumF([j \in {x \in S : x < k} |-> f.puts[j].n], {x \in S : x < k})
                   IN IF k \in S THEN f.puts[k].n - Min(f.puts[k].n, Max(0, n - b)) ELSE f.puts[k].n
        ps   == SelectSeq([k \in 1..Len(f.puts) |-> [f.puts[k] EXCEPT !.n = Left(k)]], LAMBDA x : x.n > 0)
    IN IF ~Fix("takeout") \/ n = 0 \/ f.settling THEN f
       ELSE [f EXCEPT !.used = @ - n, !.puts = ps, !.ord = @ + 1,
                      !.copy = IF f.vopen THEN Max(0, @ - n) ELSE @,
                      !.flights = Append(@, [d |-> -n, st |-> FALSE, rs |-> FALSE, w |-> f.wld, o |-> f.ord + 1]),
                      !.reports = Append(@, [d |-> -n, w |-> f.wld]),
                      !.snd = @ \o (IF f.vopen THEN << MoveM(-n, f.wld) >> ELSE << ViewM(TRUE), MoveM(-n, f.wld), ViewM(FALSE) >>)]
\* Side::Back + Client::Apply: a refused move undone (StorageView.h:740-744, 1579-1627).
BackF(f, d, o) == Refresh(PaidBy([PlayerBy(f, d) EXCEPT !.copy = IF Shows(f) THEN Max(0, @ - d) ELSE @], f.used, o))
\* Side::Unflown + Client::UndoUnflown (606-613, 1253-1273): our copy's own stash gets the move back.
Unflown(f, d) == [PlayerBy(f, d) EXCEPT !.own = Max(0, @ - d)]

\* Side::Own (StorageView.h:517-560), with Receiver::Deliver's lacking (ContainerLedger.h:468-490: MadeIn finds the
\* first report like it, and forgets it and those before it).
OwnF(f, c, catchUp) ==
    LET k       == FirstIdx(f.reports, LAMBDA r : r.d = c.d)
        lacking == IF k > 0 THEN f.reports[k].w # f.wld ELSE catchUp
        j       == FirstIdx(f.flights, LAMBDA x : x.d = c.d)
        sm      == FirstIdx(f.flights, LAMBDA x : x.rs /\ x.d < c.d)
        ord     == IF j > 0 THEN f.flights[j].o ELSE IF sm > 0 THEN f.flights[sm].o ELSE 0
        \* Fix "ownonly": a take our world lacks isn't kept for a shortfall: our player never got it.
        keep    == ~Fix("ownonly") \/ j > 0 \/ sm > 0 \/ ~lacking
        f1      == [f EXCEPT !.reports = IF k > 0 THEN SubSeq(@, k + 1, Len(@)) ELSE @,
                             !.numbered = IF c.d < 0 /\ keep THEN {x \in @ : x.i # c.i} \cup {[i |-> c.i, d |-> c.d, o |-> ord]} ELSE @,
                             !.gave = IF Fix("loaded") /\ j = 0 /\ (c.d = 0 \/ (c.d < 0 /\ sm > 0)) THEN @ \cup {c.i} ELSE @]
    IN IF j > 0
         THEN [f1 EXCEPT !.flights = Without(@, j),
                         !.copy = IF f1.vopen /\ f1.vfrom # NOTYET /\ c.i < f1.vfrom THEN Max(0, @ - c.d) ELSE @]
       ELSE IF c.d <= 0 /\ sm > 0
         THEN Refresh(PlayerBy([f1 EXCEPT !.flights = Without(@, sm)], f1.flights[sm].d - c.d))
       ELSE IF c.d = 0 THEN f1
       ELSE IF lacking /\ c.i >= f1.lacksFrom /\ c.i \notin f1.lacks THEN [f1 EXCEPT !.lacks = @ \cup {c.i}]
       ELSE f1

\* A numbered change at C reaches a friend's game, in order (ContainerLedger: a number had already is left; one past the
\* next waits for the world state its game asked for, which carries it). Ours: OwnStorage (LootSync.h:645-654). Another's:
\* into our copy only while it shows the true copy, from the first change its contents lack (LootSync::SkipStorage 926-940).
\* (tc, fix "recount": the true copy's count as the view was told it, from its contents on.)
DeliverF(g, f, c, catchUp) ==
    IF c.i # f.next THEN f
    ELSE LET f0 == [f EXCEPT !.next = @ + 1]
             f1 == IF f0.vopen /\ f0.vfrom # NOTYET /\ c.i >= f0.vfrom THEN [f0 EXCEPT !.tc = BookMove(@, c.d)] ELSE f0
         IN IF c.p = g THEN OwnF(f1, c, catchUp)
            ELSE IF f1.vopen /\ f1.vfrom # NOTYET /\ c.i >= f1.vfrom /\ c.d # 0
              \* Fix "refresh": a take that finds our copy short of it has the view's contents sent again.
              THEN IF Fix("refresh") /\ f1.copy + c.d < 0 THEN Refresh([f1 EXCEPT !.copy = 0]) ELSE [f1 EXCEPT !.copy = Max(0, @ + c.d)]
            ELSE f1

FlightSum(f) == FoldSeq(LAMBDA s, x : s + x.d, 0, f.flights)
\* Fix "recount": the view shows what the server says the true copy holds with our moves on their way, after every
\* answer and change (Side keeps the count; Client reconciles the copy to it, as OnContents does), so another's change
\* that finds our copy short of what our own unanswered take already took is not lost.
Recount(f) == IF "recount" \in Fixes /\ f.vopen /\ f.vfrom # NOTYET THEN [f EXCEPT !.copy = Max(0, f.tc + FlightSum(f))] ELSE f

\* Side::CaughtUp (StorageView.h:301-322): the settle, once the world state answers our last request.
CaughtUpF(f, asked) ==
    IF ~(f.rule /\ f.settling /\ asked = f.asked) THEN f
    ELSE LET ls   == {l \in f.lacks : l < f.next}
             lf   == Min(f.lacksFrom, f.next)
             late == SelectSeq(f.flights, LAMBDA x : x.st)
         IN [f EXCEPT !.settling = FALSE, !.lacks = ls, !.lacksFrom = lf,
                      !.flights = [k \in 1..Len(@) |-> [@[k] EXCEPT !.st = FALSE]],
                      !.snd = Append(@, SettleM(asked, f.next, lf, {l \in ls : l >= lf},
                                               [k \in 1..Len(late) |-> [d |-> late[k].d, w |-> late[k].w]]))]

\* Client::OnRefused (StorageView.h:1114-1156) with Side::Refused (564-601).
RefusedF(f, m) ==
    IF m.r = "short"
      THEN LET e == {x \in f.numbered : x.i = m.i}
               \* Fix "loaded": a take numbered before the save we loaded was made is in our world, unless the save says it
               \* lacks it; the server says what of it was missing. Given back once in a world (gave, kept with a save).
               has == IF e # {} THEN m.d < 0 /\ m.d >= (CHOOSE x \in e : TRUE).d
                      ELSE Fix("loaded") /\ m.i < f.base /\ m.i >= f.lacksFrom /\ m.i \notin f.lacks
               o  == IF e # {} THEN (CHOOSE x \in e : TRUE).o ELSE 0
               g1 == [f EXCEPT !.numbered = @ \ e, !.gave = IF Fix("loaded") THEN @ \cup {m.i} ELSE @]
           IN IF has /\ m.i \notin f.gave THEN Refresh(PaidBy(PlayerBy(g1, m.d), f.used, o))
              ELSE [f EXCEPT !.lost = @ \/ (m.w = f.wld /\ m.i \notin f.gave /\ ~Fix("resend"))]
    ELSE LET j == FirstIdx(f.flights, LAMBDA x : x.d = m.d)
         IN IF j > 0 THEN BackF([f EXCEPT !.flights = Without(@, j), !.puts = SelectSeq(@, LAMBDA x : x.o # f.flights[j].o)], m.d, f.flights[j].o)
            ELSE IF m.r \in {"notviewing", "closed"}
              \* engine.Reported -> LootSync::Unreport (Storage.cpp:364): a report like it, made in the world we have now
              THEN LET k  == FirstIdx(f.reports, LAMBDA r : r.d = m.d)
                       f1 == [f EXCEPT !.reports = IF k > 0 THEN Without(@, k) ELSE @]
                   IN IF k > 0 /\ f.reports[k].w = f.wld THEN Unflown(f1, m.d) ELSE [f1 EXCEPT !.lost = @ \/ m.w = f.wld]
            ELSE [f EXCEPT !.lost = @ \/ m.w = f.wld]

FRecv(g) ==
    /\ s2c[g] # << >>
    /\ LET m  == Head(s2c[g])
           f  == fr[g]
           D(a, c) == DeliverF(g, a, c, TRUE)
           f2 == CASE m.t = "welcome" ->
                        \* Client::OnWelcome -> Side::OnWelcome (223-243): the same session, our flights stay; Asked
                        [f EXCEPT !.rule = TRUE, !.conn = "in", !.settling = TRUE, !.asked = 1,
                                  !.flights = [k \in 1..Len(@) |-> [@[k] EXCEPT !.st = TRUE]]]
                   [] m.t = "chg"      -> DeliverF(g, f, m, FALSE)
                   [] m.t = "world"    -> FoldSeq(D, f, m.sq)
                   [] m.t = "caught"   -> CaughtUpF(f, m.a)
                   [] m.t = "contents" ->
                        \* Client::OnContents, Side::Contents (475-493): what the server holds, with our moves on their way
                        IF ~f.vopen THEN f
                        ELSE [f EXCEPT !.copy = Max(0, m.b + FlightSum(f)), !.vfrom = m.a, !.tc = m.b]
                   [] m.t = "close"    -> IF f.vopen THEN [f EXCEPT !.vopen = FALSE, !.vfrom = NOTYET, !.copy = 0] ELSE f
                   [] m.t = "ref"      -> RefusedF(f, m)
       IN /\ fr' = [fr EXCEPT ![g] = [Recount(f2) EXCEPT !.snd = << >>]]
          /\ SendAll(g, f2.snd)
    /\ s2c' = [s2c EXCEPT ![g] = Tail(@)]
    /\ UNCHANGED <<hostVars, srvVars, boundVars>>

\* The friend's menu opens on C (Client::Open 1020-1040, OpenView 1630-1649): their own stash set aside, the view asked.
\* While their moves are settling the menu closes at once (nothing changes).
FOpen(g) ==
    /\ nViews < MaxViews
    /\ fr[g].conn = "in" /\ fr[g].rule /\ ~fr[g].vopen /\ ~fr[g].settling
    /\ fr' = [fr EXCEPT ![g].vopen = TRUE, ![g].vfrom = NOTYET, ![g].copy = 0]
    /\ Send(g, ViewM(TRUE))
    /\ nViews' = nViews + 1
    /\ UNCHANGED <<hostVars, s2c, srvVars, nMoves, nSaves, nLoads, nDisc, nDrops>>

\* EndView (1662-1684): the session's things leave the copy, the stash comes back, the server is told.
EndView(f) == [f EXCEPT !.vopen = FALSE, !.vfrom = NOTYET, !.copy = 0]

FClose(g) ==
    /\ fr[g].vopen
    /\ fr' = [fr EXCEPT ![g] = EndView(@)]
    /\ Send(g, ViewM(FALSE))
    /\ UNCHANGED <<hostVars, s2c, srvVars, boundVars>>

\* Our player takes from (d < 0) or puts into (d > 0) our copy while it shows the true copy: reported (LootSync 330-345,
\* Client::Reporting -> Side::Reported: a flight; Receiver::Reported: a report of this world).
FMove(g, d) ==
    /\ g \in Movers /\ nMoves < MaxMoves
    /\ fr[g].conn = "in" /\ fr[g].vopen
    /\ IF d < 0 THEN fr[g].copy >= 1 ELSE fr[g].inv >= 1
    /\ fr' = [fr EXCEPT ![g].copy = @ + d, ![g].inv = @ - d,
                        ![g].ord = IF Fix("takeout") THEN @ + 1 ELSE @,
                        ![g].puts = IF Fix("takeout") /\ d > 0 THEN Append(@, [o |-> fr[g].ord + 1, n |-> d]) ELSE @,
                        ![g].flights = Append(@, [d |-> d, st |-> FALSE, rs |-> FALSE, w |-> fr[g].wld,
                                                  o |-> IF Fix("takeout") THEN fr[g].ord + 1 ELSE 0]),
                        ![g].reports = Append(@, [d |-> d, w |-> fr[g].wld])]
    /\ Send(g, MoveM(d, fr[g].wld))
    /\ nMoves' = nMoves + 1
    /\ UNCHANGED <<hostVars, s2c, srvVars, nViews, nSaves, nLoads, nDisc, nDrops>>

\* A save (Client::BeforeSaveOrLoad: the view ends first; the co-save record: Storage.cpp:1130-1151).
FSave(g) ==
    /\ g \in Loaders /\ nSaves < MaxSaves /\ fr[g].conn # "joining"
    /\ LET f == IF fr[g].vopen THEN EndView(fr[g]) ELSE fr[g]
       IN fr' = [fr EXCEPT ![g] = [f EXCEPT !.save = [inv |-> f.inv, own |-> f.own, next |-> f.next,
                                                    un |-> [k \in 1..Len(f.flights) |-> [d |-> f.flights[k].d, w |-> f.flights[k].w]],
                                                    lacks |-> f.lacks, lacksFrom |-> f.lacksFrom, gave |-> f.gave]]]
    /\ c2s' = [c2s EXCEPT ![g] = IF fr[g].vopen /\ fr[g].conn = "in" THEN Append(@, ViewM(FALSE)) ELSE @]
    /\ nSaves' = nSaves + 1
    /\ UNCHANGED <<hostVars, s2c, srvVars, nMoves, nViews, nLoads, nDisc, nDrops>>

\* A load (Client::OnLoad -> Side::OnLoad 262-283; Receiver::Load: the ledger from the save's number, another world).
\* Connected, the game asks for what its world lacks (kLoad).
FLoad(g) ==
    /\ g \in Loaders /\ nLoads < MaxLoads /\ fr[g].conn # "joining"
    /\ LET f0 == fr[g]
           s  == f0.save
           f  == [f0 EXCEPT !.vopen = FALSE, !.vfrom = NOTYET, !.copy = 0, !.inv = s.inv, !.own = s.own, !.next = s.next,
                            !.wld = @ + 1,
                            !.flights = [k \in 1..Len(s.un) |-> [d |-> s.un[k].d, st |-> TRUE, rs |-> TRUE, w |-> s.un[k].w,
                                                                 o |-> IF Fix("takeout") THEN k ELSE 0]],
                            !.base = IF Fix("loaded") THEN s.next ELSE 0, !.gave = s.gave,
                            !.ord = IF Fix("takeout") THEN Len(s.un) ELSE 0,
                            !.puts = IF Fix("takeout") THEN SelectSeq([k \in 1..Len(s.un) |-> [o |-> k, n |-> s.un[k].d]], LAMBDA x : x.n > 0) ELSE << >>,
                            !.numbered = {}, !.lacks = {l \in s.lacks : l >= s.lacksFrom}, !.lacksFrom = s.lacksFrom,
                            !.settling = TRUE, !.asked = IF f0.conn = "in" THEN @ + 1 ELSE @]
       IN /\ fr' = [fr EXCEPT ![g] = f]
          /\ c2s' = [c2s EXCEPT ![g] = IF f0.conn = "in"
                                          THEN @ \o (IF f0.vopen THEN << ViewM(FALSE) >> ELSE << >>) \o << ReqM(s.next) >>
                                          ELSE @]
    /\ nLoads' = nLoads + 1
    /\ UNCHANGED <<hostVars, s2c, srvVars, nMoves, nViews, nSaves, nDisc, nDrops>>

\* The link fails: what was on it is lost both ways. The server lets the player go (onLeave: StorageBook::Left); their
\* game ends its views and keeps its flights on their way (Client::OnDisconnected 903-911, Side::OnDisconnected 247-257).
FDisconnect(g) ==
    /\ g \in Droppers /\ nDisc < MaxDisconnects /\ fr[g].conn = "in"
    /\ fr' = [fr EXCEPT ![g] = [EndView(@) EXCEPT !.conn = "out", !.rule = FALSE,
                                                   !.flights = [k \in 1..Len(@) |-> [@[k] EXCEPT !.st = TRUE]]]]
    /\ c2s' = [c2s EXCEPT ![g] = << >>]
    /\ s2c' = [s2c EXCEPT ![g] = << >>]
    /\ sIn' = [sIn EXCEPT ![g] = FALSE]
    /\ viewers' = viewers \ {g}
    /\ nDisc' = nDisc + 1
    /\ UNCHANGED <<hostVars, log, fresh, held, lastViewed, rev, shorts, settled, wAsked, logged, nMoves, nViews, nSaves, nLoads, nDrops>>

FRejoin(g) ==
    /\ fr[g].conn = "out"
    /\ fr' = [fr EXCEPT ![g].conn = "joining"]
    /\ Send(g, HelloM(fr[g].next))
    /\ UNCHANGED <<hostVars, s2c, srvVars, boundVars>>

-----------------------------------------------------------------------------
(* ---- the server (common/Server.cpp, common/StorageBook.h) ---- *)

\* Its state through one message: the log, the book's count, the reversals, what each game is sent.
\* A numbered change goes to every game welcomed (takeContainerChange 2962-2984, StorageBook::Numbered 323-330).
Bc(S, m) == [S EXCEPT !.q = [x \in Players |-> IF sIn[x] THEN Append(S.q[x], m) ELSE S.q[x]]]
Numb(S, p, d, w) ==
    Bc([S EXCEPT !.log = Append(@, [p |-> p, d |-> d, w |-> w]), !.held = IF fresh THEN BookMove(@, d) ELSE @],
       Chg(Len(S.log), p, d, w))
To(S, g, m) == [S EXCEPT !.q[g] = Append(@, m)]
S0 == [log |-> log, held |-> held, rev |-> rev, q |-> s2c, logged |-> logged]

\* StorageBook::Settle (352-392), committed.
SettleOne(g, S, x) ==
    LET i  == x.i
        mv == S.log[i + 1]
        rv == i \in DOMAIN S.rev
        ok == mv.p = g /\ mv.d # 0 /\ ((~x.has /\ ~rv) \/ (x.has /\ rv))
        c0 == IF x.has THEN -(S.rev[i].c) ELSE -mv.d
        c  == IF c0 < 0 /\ fresh THEN -Min(-c0, Max(0, S.held)) ELSE c0
        r  == S.rev
        r1 == IF x.has THEN [y \in DOMAIN r \ {i} |-> r[y]]
              ELSE [y \in DOMAIN r \cup {i} |-> IF y = i THEN [p |-> g, c |-> c] ELSE r[y]]
        S1 == [S EXCEPT !.rev = r1, !.logged = @ + (c - c0)]
    IN IF ~ok THEN S ELSE IF c = 0 THEN S1 ELSE Numb(S1, NoP, c, 0)

\* A late move (takeContainerChange with a_late; StorageBook::Check 287-298): at the container they viewed last, any take
\* or put goes through, whatever the book holds.
LateOne(g, S, mv) ==
    IF g \in lastViewed THEN Numb(S, g, mv.d, mv.w) ELSE To(S, g, Ref(mv.d, NONUM, "notviewing", mv.w))

\* handleStorageSettle (Server.cpp:3220-3320).
SrvSettle(g, m) ==
    LET to      == Min(m.b, Len(log))
        from    == Min(m.i, to)
        lacking == {x \in m.ls : x >= from /\ x < to}
        redo    == {x \in DOMAIN rev : x >= from /\ x < to /\ rev[x].p = g /\ x \notin lacking}
        L       == Sorted(lacking)
        R       == Sorted(redo)
        W       == [k \in 1..Len(L) |-> [i |-> L[k], has |-> FALSE]] \o [k \in 1..Len(R) |-> [i |-> R[k], has |-> TRUE]]
        Adds(x) == (log[x.i + 1].d < 0) # x.has
        Work    == SelectSeq(W, Adds) \o SelectSeq(W, LAMBDA x : ~Adds(x))
        St(S, x) == SettleOne(g, S, x)
        Lt(S, mv) == LateOne(g, S, mv)
    IN FoldSeq(Lt, FoldSeq(St, S0, Work), m.sq)

\* A friend's move (takeContainerChange 2824-2985 with StorageBook::Check 299-318). Refused: kStorageRefusal, or past
\* the refusals' budget no answer at all.
Verdict(g, m) ==
    IF ~settled[g] \/ ~fresh THEN "closed"
    ELSE IF g \notin viewers THEN "notviewing"
    ELSE IF m.d < 0 /\ held < -m.d THEN "notheld"
    ELSE "accept"

\* handleReportStorage (3015-3080) with StorageBook::List (107-150): the listing, and the friends' changes its world lacked
\* (from asOf, not the keeper's own) on top. The viewers are sent what it holds now.
ListHeld(m) == FoldSeq(LAMBDA h, e : IF e.p # H THEN BookMove(h, e.d) ELSE h, m.b, SubSeq(log, m.a + 1, Len(log)))

\* Fixes "resend" (a rejoin) and "loaded" (a load): the shortfalls of a player's takes that the world asking has numbered
\* are said again; their game knows which of them it gave back.
Again(g, from, on) ==
    LET S == {i \in DOMAIN shorts : on /\ shorts[i].p = g /\ i < from}
        q == Sorted(S)
    IN [k \in 1..Len(q) |-> Ref(-shorts[q[k]].d, q[k], "short", log[q[k] + 1].w)]

WorldOf(from) == [k \in 1..(Len(log) - Min(from, Len(log))) |-> LET i == from + k - 1 IN [i |-> i, p |-> log[i + 1].p, d |-> log[i + 1].d, w |-> log[i + 1].w]]

SrvRecv(g) ==
    /\ c2s[g] # << >>
    /\ LET m == Head(c2s[g]) IN
       /\ c2s' = [c2s EXCEPT ![g] = Tail(@)]
       /\ CASE ~sIn[g] /\ m.t # "hello" ->
                 UNCHANGED <<s2c, srvVars, nDrops>>
            [] m.t = "move" /\ g = H ->
                 LET S == Numb(S0, H, m.d, 0) IN
                 /\ log' = S.log /\ held' = S.held /\ s2c' = S.q
                 /\ UNCHANGED <<fresh, viewers, lastViewed, rev, shorts, sIn, settled, wAsked, logged, nDrops>>
            [] m.t = "move" ->
                 LET v == Verdict(g, m) IN
                 IF v = "accept"
                   THEN LET S == Numb(S0, g, m.d, m.w) IN
                        /\ log' = S.log /\ held' = S.held /\ s2c' = S.q
                        /\ UNCHANGED <<fresh, viewers, lastViewed, rev, shorts, sIn, settled, wAsked, logged, nDrops>>
                   ELSE \/ /\ s2c' = [s2c EXCEPT ![g] = Append(@, Ref(m.d, NONUM, v, m.w))]
                           /\ UNCHANGED <<srvVars, nDrops>>
                        \/ /\ nDrops < MaxDrops   \* past the refusals' budget: no answer (2851-2858)
                           /\ nDrops' = nDrops + 1
                           /\ UNCHANGED <<s2c, srvVars>>
            [] m.t = "list" ->
                 LET h == ListHeld(m) IN
                 /\ fresh' = TRUE /\ held' = h
                 /\ s2c' = [x \in Players |-> IF x \in viewers THEN Append(s2c[x], Contents(Len(log), Shown(h))) ELSE s2c[x]]
                 /\ UNCHANGED <<log, viewers, lastViewed, rev, shorts, sIn, settled, wAsked, logged, nDrops>>
            [] m.t = "view" /\ m.a = 0 ->
                 /\ viewers' = viewers \ {g}
                 /\ UNCHANGED <<s2c, log, fresh, held, lastViewed, rev, shorts, sIn, settled, wAsked, logged, nDrops>>
            [] m.t = "view" ->
                 \* handleViewStorage (3144-3180) with StorageBook::Open (467-490)
                 IF settled[g] /\ fresh
                   THEN /\ viewers' = viewers \cup {g} /\ lastViewed' = lastViewed \cup {g}
                        /\ s2c' = [s2c EXCEPT ![g] = Append(@, Contents(Len(log), Shown(held)))]
                        /\ UNCHANGED <<log, fresh, held, rev, shorts, sIn, settled, wAsked, logged, nDrops>>
                   ELSE /\ s2c' = [s2c EXCEPT ![g] = Append(@, CloseM)]
                        /\ UNCHANGED <<srvVars, nDrops>>
            [] m.t = "short" ->
                 \* handleStorageShort (3183-3210) with StorageBook::Short (445-462)
                 LET e  == log[m.i + 1]
                     ok == m.i \notin DOMAIN shorts /\ e.p # H /\ e.d < 0 /\ m.a > 0 /\ m.a <= -e.d
                 IN IF ~ok THEN UNCHANGED <<s2c, srvVars, nDrops>>
                    ELSE LET \* Fix "bookback": what the take never had is in the book again at once, not only as C is listed again.
                             \* Fix "unpay": a take the true copy has undone already gave back what it never had: that much
                             \* goes out again (what the book holds of it; the rest is logged).
                             rv   == Fix("unpay") /\ m.i \in DOMAIN rev
                             n    == IF ~rv THEN 0 ELSE IF fresh THEN Min(m.a, Max(0, held + (IF Fix("bookback") THEN m.a ELSE 0))) ELSE m.a
                             S1   == [S0 EXCEPT !.log = IF e.p = NoP THEN @ ELSE [@ EXCEPT ![m.i + 1].d = @ + m.a],
                                                !.held = IF ("signed" \in Fixes \/ Fix("bookback")) /\ fresh THEN @ + m.a ELSE @,
                                                !.rev = IF rv THEN [@ EXCEPT ![m.i].c = @ - m.a] ELSE @,
                                                !.q = IF e.p # NoP /\ sIn[e.p] THEN [@ EXCEPT ![e.p] = Append(@, Ref(-m.a, m.i, "short", e.w))] ELSE @,
                                                !.logged = @ + (IF e.p = NoP \/ (~sIn[e.p] /\ ~Fix("resend")) THEN m.a ELSE 0)
                                                             + (IF rv THEN m.a - n ELSE 0)]
                             S2   == IF n > 0 THEN Numb(S1, NoP, -n, 0) ELSE S1
                         IN /\ shorts' = [x \in DOMAIN shorts \cup {m.i} |-> IF x = m.i THEN [p |-> e.p, d |-> m.a] ELSE shorts[x]]
                            /\ log' = S2.log /\ held' = S2.held /\ rev' = S2.rev /\ s2c' = S2.q /\ logged' = S2.logged
                            /\ UNCHANGED <<fresh, viewers, lastViewed, sIn, settled, wAsked, nDrops>>
            [] m.t = "settle" ->
                 IF ~(~settled[g] /\ m.a = wAsked[g]) THEN UNCHANGED <<s2c, srvVars, nDrops>>
                 ELSE LET S == SrvSettle(g, m) IN
                      /\ log' = S.log /\ held' = S.held /\ rev' = S.rev /\ s2c' = S.q /\ logged' = S.logged
                      /\ settled' = [settled EXCEPT ![g] = TRUE]
                      /\ UNCHANGED <<fresh, viewers, lastViewed, shorts, sIn, wAsked, nDrops>>
            [] m.t = "req" ->
                 \* handleWorldRequest (5225-5250): the player's own views close; a keeper's listing goes stale
                 \* (StorageBook::Stale: its viewers told); their storage moves wait for a settle; the world state.
                 LET closed == IF g = H THEN viewers ELSE viewers \cap {g}
                 IN /\ fresh' = IF g = H THEN FALSE ELSE fresh
                    /\ held' = IF g = H THEN 0 ELSE held
                    /\ viewers' = viewers \ closed
                    /\ wAsked' = [wAsked EXCEPT ![g] = @ + 1]
                    /\ settled' = [settled EXCEPT ![g] = FALSE]
                    /\ s2c' = [x \in Players |-> (IF x \in closed THEN Append(s2c[x], CloseM) ELSE s2c[x])
                                                 \o (IF x = g THEN << WorldM(m.a, WorldOf(m.a)), CaughtM(wAsked[g] + 1) >> \o Again(g, m.a, Fix("loaded")) ELSE << >>)]
                    /\ UNCHANGED <<log, lastViewed, rev, shorts, sIn, logged, nDrops>>
            [] m.t = "hello" ->
                 \* handleHello (1837-2101) and the world state it is owed
                 /\ sIn' = [sIn EXCEPT ![g] = TRUE]
                 /\ wAsked' = [wAsked EXCEPT ![g] = 1]
                 /\ settled' = [settled EXCEPT ![g] = FALSE]
                 /\ s2c' = [s2c EXCEPT ![g] = @ \o << WelcomeM, WorldM(m.a, WorldOf(m.a)), CaughtM(1) >> \o Again(g, m.a, Fix("resend"))]
                 /\ UNCHANGED <<log, fresh, held, viewers, lastViewed, rev, shorts, logged, nDrops>>
    /\ UNCHANGED <<hostVars, fr, nMoves, nViews, nSaves, nLoads, nDisc>>

-----------------------------------------------------------------------------
Next ==
    \/ HostMove(-1) \/ HostMove(1) \/ HostList \/ HostRecv \/ HostSave \/ HostLoad
    \/ \E g \in Friends :
          \/ FRecv(g) \/ FOpen(g) \/ FClose(g) \/ FMove(g, -1) \/ FMove(g, 1) \/ FSave(g) \/ FLoad(g)
          \/ FDisconnect(g) \/ FRejoin(g)
    \/ \E g \in Players : SrvRecv(g)

Spec == Init /\ [][Next]_vars

-----------------------------------------------------------------------------
(* ---- what must hold ---- *)

\* Every item of the kind: the true copy, the players' inventories, the friends' own stashes in their copies.
Total == hc + hinv + SumF([g \in Friends |-> fr[g].inv + fr[g].own], Friends)

\* At rest: nothing on its way, every game in the session and caught up, every move answered, every friend settled, the
\* host's world listed.
Rest ==
    /\ \A g \in Players : c2s[g] = << >> /\ s2c[g] = << >>
    /\ ~hAsking /\ hListed /\ hNext = Len(log)
    /\ \A g \in Friends : fr[g].conn = "in" /\ fr[g].flights = << >> /\ ~fr[g].settling /\ settled[g] /\ fr[g].next = Len(log)

NoDupeAtRest == Rest => Total <= N
\* Dupes the code doesn't count are bugs of another kind: what a take back found the player no longer had is counted
\* (usedUp, in the game's log), and so is what the server logs it could not take back (logged).
Counted == logged + SumF([g \in Friends |-> fr[g].used], Friends)
NoUncountedDupeAtRest == Rest => Total <= N + Counted
NoLossAtRest == Rest => Total >= N

\* The book holds what the host's world does, and every friend's open view is the book's and shows it. (The book may
\* keep a viewer whose game has no view: an answer to an earlier open closed a later one, or a refresh came after the
\* server closed the view. Nothing comes of it: their game sends no move there without a view.)
ViewsAgreeAtRest ==
    Rest => /\ fresh /\ held = hc
            /\ \A g \in Friends : fr[g].vopen => g \in viewers /\ fr[g].vfrom # NOTYET /\ fr[g].copy = hc

\* A refusal of a move a friend's game made in the world it has now is undone there (a flight, or Unflown).
RefusedUndone == \A g \in Friends : ~fr[g].lost

TypeOK ==
    /\ hc \in Nat /\ hinv \in Nat /\ held \in Int
    /\ \A g \in Friends : fr[g].inv \in Nat /\ fr[g].copy \in Nat /\ fr[g].own \in Nat
=============================================================================
