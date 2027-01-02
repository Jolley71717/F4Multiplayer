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
    Fixes,           \* suggested fixes (README.md): a subset of {"recount", "signed"}, and those the code has: {"takeout",
                     \* "bookback"} (finding 1), {"refresh"} (2), {"relist"} (3), {"resend"} (4), {"loaded"} (5) and {"ownonly",
                     \* "unpay"} (7). With none of them it is the code before the fixes
    \* ---- the pile (README.md, "SharedStorage: one pile with shares"): the design of a change, not code yet
    Pile,            \* TRUE: friends' own stashes are merged into C, and the book counts each player's share
    Own0,            \* how many of the item each friend's own copy of C holds at first
    Ground,          \* how many lie about in each friend's own world at first, to be found
    Twins,           \* friends whose save comes from the host's (or the host's from theirs): their stash is C's own loot again
    Leavers,         \* friends who may leave the session (and come back)
    MaxLeaves,       \* leavings, a friend
    MaxSwitches,     \* times the host turns shared storage off or on
    Loot,            \* how many of C's N are nobody's share (loot the game put there); the rest is the host's
    MaxStops,        \* times the host stops the session (and starts it again)
    PileRules        \* the pile's rules in force: AllPileRules but for a planted fault

\* once: a merge the loaded world lacks is done again in that world, not undone in the pile. rest: what of it that world
\* can't give is undone in the pile. related: a related save's stash is not merged. giveback: a refused merge goes back to
\* the stash. ack: a share is handed out only once the host's game has taken it out of C. giveonce: ... and only once.
\* replay: a share handed out is handed out again to a world that lacks it. ownfirst: a take uses the taker's share first.
\* hostwaits: after a load the host's player can't use C until their game has caught up. lastword: a leaving friend is let go
\* only once the host's game has done all their takes and any shortfall of one is told.
\* nobodyfirst: a take uses what is nobody's share before anybody's. largest: with the taker's own share used up, the largest
\* one left pays, item by item. shareback: a take undone by a load goes back to the shares it used. handout: a host who stops
\* has the shares handed out first. filekept: shares not handed out by then wait in the session file. pendingkept: ... and
\* so does which shares are numbered out of C and not handed over yet. shortnoted: a share out of C, or a take, that comes out
\* short was used by a take numbered before it that found no share left: whose it was is noted there, for a load that undoes it.
\* repay: a put first gives back what the player's takes used of others' shares, or of nobody's. nothird: what a load undoes
\* of a put is paid by nobody but whose share it was, who used it, and what is nobody's; the rest is written off (logged).
\* userpays: who used it pays, if they have a share.
AllPileRules == {"once", "rest", "related", "giveback", "ack", "giveonce", "replay", "ownfirst", "hostwaits", "lastword",
                 "nobodyfirst", "largest", "shareback", "handout", "filekept", "pendingkept", "shortnoted", "repay", "nothird", "userpays"}
Rule(r) == r \in PileRules

Players == {H} \cup Friends
\* (access) Who may use C (README.md, "SharedStorage: who may use a container"). A model with access names these in its .cfg
\* (AccessFor <- ...); the others leave them as they are here, and everybody may.
AccessFor == {}      \* the players whose access may be taken away and given back
MaxAccess == 0       \* how often in all
\* blank: a player without access is sent the others' changes at C with nothing in them (the numbers have to come, or their ledger
\* asks for them for ever). own: ... but their own as they are. shut: their view closes and none opens, so their moves are
\* refused (one is taken only from a viewer). late: ... and those the session never numbered. handout: their share is handed to them.
\* listed: a listing made before the host's own share came out has it taken off, as a friend's take (the host's moves are in it).
AllAccessRules == {"blank", "own", "late", "shut", "handout", "listed"}
AccessRules == AllAccessRules
Acc(r) == r \in AccessRules
JustHost == {H}
JustFriends == Friends
Once == 1
Twice == 2
NoBlank == AllAccessRules \ {"blank"}
NoOwn == AllAccessRules \ {"own"}
NoLate == AllAccessRules \ {"late"}
NoShut == AllAccessRules \ {"shut"}
NoAccHandout == AllAccessRules \ {"handout"}
NoListed == AllAccessRules \ {"listed"}
Holders == Players \cup {NoP}  \* (pile) who a share can be of: NoP, nobody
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
MoveK(d, w, k)   == Msg("move", 0, NoP, d, w, 0, 0, k, {}, << >>)         \* kReportContainer (k: "merge", a stash)
MoveM(d, w)      == MoveK(d, w, "")
LeaveM           == Msg("leave", 0, NoP, 0, 0, 0, 0, "", {}, << >>)       \* (pile) the player leaves
AckM(i)          == Msg("ack", i, NoP, 0, 0, 0, 0, "", {}, << >>)         \* (pile) the host's game took a share out of C
ListM(asOf, h)   == Msg("list", 0, NoP, 0, 0, asOf, h, "", {}, << >>)     \* kReportStorage
ViewM(open)      == Msg("view", 0, NoP, 0, 0, IF open THEN 1 ELSE 0, 0, "", {}, << >>)  \* kStorageView
ShortM(i, miss)  == Msg("short", i, NoP, 0, 0, miss, 0, "", {}, << >>)    \* kReportStorageShort
SettleM(asked, nx, lf, lacking, late) == Msg("settle", lf, NoP, 0, 0, asked, nx, "", lacking, late)  \* kStorageSettle
ReqM(from)       == Msg("req", 0, NoP, 0, 0, from, 0, "", {}, << >>)      \* kRequestWorldState (a load)
HelloM(from)     == Msg("hello", 0, NoP, 0, 0, from, 0, "", {}, << >>)
\* server -> game
\* A numbered container change. k: "" a move; (pile) "merge" a stash put in, "back" a share taken out for its owner,
\* "give" that share handed to them (nothing in C changes).
Chg(i, p, d, w, k) == Msg("chg", i, p, d, w, 0, 0, k, {}, << >>)
ByeM             == Msg("bye", 0, NoP, 0, 0, 0, 0, "", {}, << >>)         \* (pile) the server lets a leaving player go
Contents(asOf, h) == Msg("contents", 0, NoP, 0, 0, asOf, h, "", {}, << >>) \* kStorageContents
RefK(d, i, r, w, k) == Msg("ref", i, NoP, d, w, IF k = "merge" THEN 1 ELSE 0, 0, r, {}, << >>)
Ref(d, i, r, w)  == RefK(d, i, r, w, "")          \* kStorageRefusal of a move (or a shortfall)
CloseM           == Msg("close", 0, NoP, 0, 0, 0, 0, "", {}, << >>)       \* kStorageRefusal, item 0: the view closed
WelcomeM         == Msg("welcome", 0, NoP, 0, 0, 0, 0, "", {}, << >>)     \* kWelcome, then the owner table
WorldM(from, cs) == Msg("world", 0, NoP, 0, 0, from, 0, "", {}, cs)       \* a world state's container changes
CaughtM(asked)   == Msg("caught", 0, NoP, 0, 0, asked, 0, "", {}, << >>)  \* kStorageCaughtUp
AccM(may)        == Msg("acc", 0, NoP, 0, 0, IF may THEN 1 ELSE 0, 0, "", {}, << >>)  \* (access) to the host's game: whether its player may use C

NoSave == [inv |-> 0, dup |-> 0, own |-> Own0, gnd |-> Ground, next |-> 0, un |-> << >>, lacks |-> {}, mz |-> {}, lacksFrom |-> 0, gave |-> {}]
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
    pile,       \* (pile) on: the rule; share: each player's share; leaving: who asked to leave; pending: shares numbered out
                \* of C and not handed over yet; debt: merge -> [want, c], what of it was undone in the pile; nsw: a bound;
                \* share has NoP too: what is nobody's; from: a player's take -> whose shares it used, a put -> whose
                \* it became; owes: what a player's takes used of another's (or nobody's), less what they gave back; paid: an undone put
                \* -> whose shares paid for it; hundo: the host's moves its
                \* loads undid; st: up, stopping, down; stops: a bound; here: (a ghost) friends in as the host stopped and not let go yet;
                \* cut: (a ghost) the time limit ended the handing out
                \* (access) acc: who may use C; nacc: a bound; hacc: what the host's game knows of its own player's access
    \* ---- bounds
    nMoves, nViews, nSaves, nLoads, nDisc, nDrops

hostVars  == <<hc, hinv, hNext, hListed, hAsking, hSave>>
srvVars   == <<log, fresh, held, viewers, lastViewed, rev, shorts, sIn, settled, wAsked, logged, pile>>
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
\* (pile) gnd: the item lying about in their world; mz: merges their world could not give again in full, [i, z];
\* leaving, leaves, left: leaving asked, how often, and gone in order with nothing loaded since;
\* dup: (a ghost) what of own is C's own loot seen again, in a related save (Twins): it counts once it is in the pile.
FInit == [gnd |-> Ground, dup |-> 0, mz |-> {}, leaving |-> FALSE, leaves |-> 0, left |-> FALSE, inv |-> 0, own |-> Own0, copy |-> 0, tc |-> 0, vopen |-> FALSE, vfrom |-> NOTYET, flights |-> << >>, reports |-> << >>,
          numbered |-> {}, lacks |-> {}, lacksFrom |-> 0, settling |-> FALSE, asked |-> 1, next |-> 0, rule |-> TRUE,
          conn |-> "in", wld |-> 0, save |-> NoSave, lost |-> FALSE, used |-> 0, snd |-> << >>,
          base |-> 0, gave |-> {}, puts |-> << >>, ord |-> 0]

Init ==
    /\ hc = N /\ hinv = 0 /\ hNext = 0 /\ hListed = TRUE /\ hAsking = FALSE
    /\ hSave = [c |-> N, inv |-> 0, next |-> 0]
    /\ fr = [g \in Friends |-> IF g \in Twins THEN [FInit EXCEPT !.dup = Own0, !.save.dup = Own0] ELSE FInit]
    /\ c2s = [g \in Players |-> << >>]
    /\ s2c = [g \in Players |-> << >>]
    \* the session is under way: the host's game listed C (claimed before, kept since change 0), everyone settled
    /\ log = << >> /\ fresh = TRUE /\ held = N /\ viewers = {} /\ lastViewed = {}
    /\ rev = [x \in {} |-> 0] /\ shorts = [x \in {} |-> 0] /\ logged = 0
    /\ pile = [on |-> TRUE, share |-> [g \in Holders |-> IF ~Pile THEN 0 ELSE IF g = H THEN N - Loot ELSE IF g = NoP THEN Loot ELSE 0], leaving |-> {}, pending |-> {},
               debt |-> [x \in {} |-> 0], nsw |-> 0, from |-> [x \in {} |-> 0], owes |-> [q \in Players |-> [x \in Holders |-> 0]],
                 paid |-> [x \in {} |-> 0], hundo |-> {}, st |-> "up", stops |-> 0, here |-> {}, cut |-> FALSE,
                 acc |-> Players, nacc |-> 0, hacc |-> TRUE]
    /\ sIn = [g \in Players |-> TRUE] /\ settled = [g \in Players |-> TRUE] /\ wAsked = [g \in Players |-> 1]
    /\ nMoves = 0 /\ nViews = 0 /\ nSaves = 0 /\ nLoads = 0 /\ nDisc = 0 /\ nDrops = 0

Send(g, m) == c2s' = [c2s EXCEPT ![g] = Append(@, m)]
SendAll(g, ms) == c2s' = [c2s EXCEPT ![g] = @ \o ms]

-----------------------------------------------------------------------------
(* ---- the host's game (Storage.cpp's scan and Short; LootSync's TryApply for kUs) ---- *)

\* The host's player takes from or puts in C (its own move: reported, always numbered, StorageBook::Check kKeeper).
HostMove(d) ==
    /\ HostMoves /\ nMoves < MaxMoves /\ (Pile /\ Rule("hostwaits") => ~hAsking)
    /\ pile.hacc \/ pile.st = "down"  \* (access: shut for the host's player too, but only in a session)
    /\ IF d < 0 THEN hc >= 1 ELSE hinv >= 1
    /\ hc' = hc + d /\ hinv' = hinv - d
    /\ IF pile.st = "down" THEN UNCHANGED c2s ELSE Send(H, MoveM(d, 0))  \* (with no session nobody is told)
    /\ nMoves' = nMoves + 1
    \* Fix "relist": C is listed again after a put of the host's own (the put may follow a take the book lacked).
    /\ hListed' = IF Fix("relist") /\ d > 0 THEN FALSE ELSE hListed
    /\ UNCHANGED <<hNext, hAsking, hSave, fr, s2c, srvVars, nViews, nSaves, nLoads, nDisc, nDrops>>

\* The scan lists C (Storage.cpp:870-914; LootSync::Listing: nothing while the ledger asks, asOf its next number).
HostList ==
    /\ ~hListed /\ ~hAsking /\ pile.st # "down"
    /\ hListed' = TRUE
    /\ Send(H, ListM(hNext, hc))
    /\ UNCHANGED <<hc, hinv, hNext, hAsking, hSave, fr, s2c, srvVars, boundVars>>

\* A numbered change, in order (ContainerLedger: our own never go into the world; LootSync::TryApply 975-1060 for the
\* rest). A take C holds less of is a shortfall (LootSync.h:1055-1059 -> Storage::Short 1453: kReportStorageShort, and C
\* listed again). A change with count 0 (a take a shortfall emptied) is not valid: nothing applied.
Num(m) == [i |-> m.i, p |-> m.p, d |-> m.d, w |-> m.w, k |-> m.r]  \* a change on its own, as a world state has it
HApply(acc, c) ==
    IF c.i # acc.next THEN acc
    ELSE LET a1 == [acc EXCEPT !.next = @ + 1]
             ack == IF c.k = "back" THEN << AckM(c.i) >> ELSE << >>
         IN \* (access) the host's own share out of C goes to the host's player, both in this one world: no ack, nothing to give.
            IF c.p = H /\ c.k = "back" THEN LET t == Min(a1.hc, -c.d) IN [a1 EXCEPT !.hc = @ - t, !.inv = @ + t, !.listed = IF t < -c.d THEN FALSE ELSE @]
            ELSE IF c.p = H \/ c.d = 0 \/ c.k = "give" THEN a1
            ELSE IF c.d < 0 /\ a1.hc < -c.d
                 THEN [a1 EXCEPT !.hc = 0, !.listed = FALSE, !.snd = @ \o << ShortM(c.i, -c.d - a1.hc) >> \o ack]
                 ELSE IF c.k = "back" THEN [a1 EXCEPT !.hc = @ + c.d, !.snd = @ \o ack]
                 ELSE [a1 EXCEPT !.hc = @ + c.d]

HostRecv ==
    /\ s2c[H] # << >>
    /\ LET m   == Head(s2c[H])
           a0  == [hc |-> hc, inv |-> hinv, next |-> hNext, listed |-> hListed, snd |-> << >>]
           res == CASE m.t = "chg"   -> HApply(a0, Num(m))
                    [] m.t = "world" -> FoldSeq(HApply, a0, m.sq)
                    [] OTHER         -> a0
       IN /\ hc' = res.hc /\ hinv' = res.inv /\ hNext' = res.next /\ hListed' = res.listed
          /\ pile' = IF m.t = "acc" THEN [pile EXCEPT !.hacc = m.a = 1] ELSE pile
          /\ hAsking' = IF m.t = "world" THEN FALSE ELSE hAsking
          /\ SendAll(H, res.snd)
    /\ s2c' = [s2c EXCEPT ![H] = Tail(@)]
    /\ UNCHANGED <<hSave, fr, log, fresh, held, viewers, lastViewed, rev, shorts, sIn, settled, wAsked, logged, boundVars>>

HostSave ==
    /\ KeeperLoads /\ pile.st # "down" /\ nSaves < MaxSaves
    /\ hSave' = [c |-> hc, inv |-> hinv, next |-> hNext]
    /\ nSaves' = nSaves + 1
    /\ UNCHANGED <<hc, hinv, hNext, hListed, hAsking, fr, c2s, s2c, srvVars, nMoves, nViews, nLoads, nDisc, nDrops>>

\* The host's game loads its save: C and its player are the save's; it asks for what its world lacks (kLoad), and lists
\* C again once that has come (Side::UnlistAll).
HostLoad ==
    /\ KeeperLoads /\ pile.st # "down" /\ nLoads < MaxLoads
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
                      !.flights = Append(@, [d |-> -n, st |-> FALSE, rs |-> FALSE, w |-> f.wld, k |-> "", o |-> f.ord + 1]),
                      !.reports = Append(@, [d |-> -n, w |-> f.wld, k |-> ""]),
                      !.snd = @ \o (IF f.vopen THEN << MoveM(-n, f.wld) >> ELSE << ViewM(TRUE), MoveM(-n, f.wld), ViewM(FALSE) >>)]
\* Side::Back + Client::Apply: a refused move undone (StorageView.h:740-744, 1579-1627).
BackF(f, d, o) == Refresh(PaidBy([PlayerBy(f, d) EXCEPT !.copy = IF Shows(f) THEN Max(0, @ - d) ELSE @], f.used, o))
\* Side::Unflown + Client::UndoUnflown (606-613, 1253-1273): our copy's own stash gets the move back.
Unflown(f, d) == [PlayerBy(f, d) EXCEPT !.own = Max(0, @ - d)]

\* Side::Own (StorageView.h:517-560), with Receiver::Deliver's lacking (ContainerLedger.h:468-490: MadeIn finds the
\* first report like it, and forgets it and those before it).
\* (pile) A merge of ours: a world loaded from before it still has the stash, so the stash goes again there and the pile
\* keeps what it has. What that world can't give (it was found or put in since that save) is told with the settle.
MergeAgain(f, c) ==
    LET t == IF Rule("once") THEN Min(f.own, c.d) ELSE 0
        z == c.d - t
    IN [f EXCEPT !.own = @ - t, !.dup = IF t > 0 THEN 0 ELSE @, !.mz = IF z > 0 /\ Rule("rest") THEN @ \cup {[i |-> c.i, z |-> z]} ELSE @]
OwnF(f, c, catchUp) ==
    LET k       == FirstIdx(f.reports, LAMBDA r : r.d = c.d /\ r.k = c.k)
        lacking == IF k > 0 THEN f.reports[k].w # f.wld ELSE catchUp
        j       == FirstIdx(f.flights, LAMBDA x : x.d = c.d /\ x.k = c.k)
        sm      == FirstIdx(f.flights, LAMBDA x : x.rs /\ x.d < c.d /\ x.k = "")
        ord     == IF j > 0 THEN f.flights[j].o ELSE IF sm > 0 THEN f.flights[sm].o ELSE 0
        \* Fix "ownonly": a take our world lacks isn't kept for a shortfall: our player never got it.
        keep    == ~Fix("ownonly") \/ j > 0 \/ sm > 0 \/ ~lacking
        f1      == [f EXCEPT !.reports = IF k > 0 THEN SubSeq(@, k + 1, Len(@)) ELSE @,
                             !.numbered = IF c.d < 0 /\ c.k = "" /\ keep THEN {x \in @ : x.i # c.i} \cup {[i |-> c.i, d |-> c.d, o |-> ord]} ELSE @,
                             !.gave = IF Fix("loaded") /\ c.k = "" /\ j = 0 /\ (c.d = 0 \/ (c.d < 0 /\ sm > 0)) THEN @ \cup {c.i} ELSE @]
    IN IF j > 0
         THEN [f1 EXCEPT !.flights = Without(@, j),
                         !.copy = IF f1.vopen /\ f1.vfrom # NOTYET /\ c.i < f1.vfrom THEN Max(0, @ - c.d) ELSE @]
       ELSE IF c.k = "merge" THEN (IF lacking THEN MergeAgain(f1, c) ELSE f1)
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
             f1 == IF f0.vopen /\ f0.vfrom # NOTYET /\ c.i >= f0.vfrom /\ c.k # "give" THEN [f0 EXCEPT !.tc = BookMove(@, c.d)] ELSE f0
         IN IF c.k = "give" THEN (IF c.p = g /\ (Rule("replay") \/ ~catchUp) THEN [f1 EXCEPT !.own = @ + c.d] ELSE f1)
            ELSE IF c.p = g /\ c.k # "back" THEN OwnF(f1, c, catchUp)
            ELSE IF f1.vopen /\ f1.vfrom # NOTYET /\ c.i >= f1.vfrom /\ c.d # 0
              \* Fix "refresh": a take that finds our copy short of it has the view's contents sent again.
              THEN IF Fix("refresh") /\ f1.copy + c.d < 0 THEN Refresh([f1 EXCEPT !.copy = 0]) ELSE [f1 EXCEPT !.copy = Max(0, @ + c.d)]
            ELSE f1

RECURSIVE SetSeq(_)
SetSeq(S) == IF S = {} THEN << >> ELSE LET x == CHOOSE x \in S : TRUE IN << x >> \o SetSeq(S \ {x})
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
         IN [f EXCEPT !.settling = FALSE, !.lacks = ls, !.lacksFrom = lf, !.mz = {x \in @ : x.i >= lf},
                      !.flights = [k \in 1..Len(@) |-> [@[k] EXCEPT !.st = FALSE]],
                      !.snd = Append(@, SettleM(asked, f.next, lf, {l \in ls : l >= lf},
                                               [k \in 1..Len(late) |-> [d |-> late[k].d, w |-> late[k].w, k |-> late[k].k]]
                                               \o SetSeq({[d |-> x.z, w |-> x.i, k |-> "debt"] : x \in {y \in f.mz : y.i >= lf}})))]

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
    ELSE LET kd == IF m.a = 1 THEN "merge" ELSE ""
             j == FirstIdx(f.flights, LAMBDA x : x.d = m.d /\ x.k = kd)
             kr == FirstIdx(f.reports, LAMBDA r : r.d = m.d /\ r.k = kd)
             \* (pile) a refused merge: the stash is the friend's own again
             Stash(a) == IF Rule("giveback") THEN [a EXCEPT !.own = @ + m.d] ELSE a
         IN IF m.a = 1
              THEN IF j > 0 THEN Refresh([Stash([f EXCEPT !.flights = Without(@, j)]) EXCEPT !.copy = IF Shows(f) THEN Max(0, @ - m.d) ELSE @,
                                              !.reports = IF kr > 0 THEN Without(@, kr) ELSE @])
                   ELSE IF kr > 0 /\ f.reports[kr].w = f.wld THEN Stash([f EXCEPT !.reports = Without(@, kr)])
                   ELSE [f EXCEPT !.lost = @ \/ m.w = f.wld]
            ELSE IF j > 0 THEN BackF([f EXCEPT !.flights = Without(@, j), !.puts = SelectSeq(@, LAMBDA x : x.o # f.flights[j].o)], m.d, f.flights[j].o)
            ELSE IF m.r \in {"notviewing", "closed"}
              \* engine.Reported -> LootSync::Unreport (Storage.cpp:364): a report like it, made in the world we have now
              THEN LET k  == FirstIdx(f.reports, LAMBDA r : r.d = m.d /\ r.k = "")
                       f1 == [f EXCEPT !.reports = IF k > 0 THEN Without(@, k) ELSE @]
                   IN IF k > 0 /\ f.reports[k].w = f.wld THEN Unflown(f1, m.d) ELSE [f1 EXCEPT !.lost = @ \/ m.w = f.wld]
            ELSE [f EXCEPT !.lost = @ \/ m.w = f.wld]

\* EndView (1662-1684): the session's things leave the copy, the stash comes back, the server is told.
EndView(f) == [f EXCEPT !.vopen = FALSE, !.vfrom = NOTYET, !.copy = 0]

\* (pile) The first contents of a view let the friend's own stash go into the pile: all of it, in one report.
Merges(g, f) == Pile /\ f.own > 0 /\ ~f.leaving /\ ~f.settling /\ (Rule("related") => g \notin Twins)

FRecv(g) ==
    /\ s2c[g] # << >>
    /\ LET m  == Head(s2c[g])
           f  == fr[g]
           D(a, c) == DeliverF(g, a, c, TRUE)
           f2 == CASE m.t = "welcome" ->
                        \* Client::OnWelcome -> Side::OnWelcome (223-243): the same session, our flights stay; Asked
                        [f EXCEPT !.rule = TRUE, !.conn = "in", !.settling = TRUE, !.asked = 1,
                                  !.flights = [k \in 1..Len(@) |-> [@[k] EXCEPT !.st = TRUE]]]
                   [] m.t = "chg"      -> DeliverF(g, f, Num(m), FALSE)
                   [] m.t = "world"    -> FoldSeq(D, f, m.sq)
                   [] m.t = "caught"   -> CaughtUpF(f, m.a)
                   [] m.t = "contents" ->
                        \* Client::OnContents, Side::Contents (475-493): what the server holds, with our moves on their way
                        IF ~f.vopen THEN f
                        ELSE LET f3 == [f EXCEPT !.copy = Max(0, m.b + FlightSum(f)), !.vfrom = m.a, !.tc = m.b]
                             IN IF Merges(g, f) THEN [f3 EXCEPT !.own = 0, !.dup = 0, !.copy = @ + f.own,
                                                             !.flights = Append(@, [d |-> f.own, st |-> FALSE, rs |-> FALSE, w |-> f.wld, k |-> "merge", o |-> 0]),
                                                             !.reports = Append(@, [d |-> f.own, w |-> f.wld, k |-> "merge"]),
                                                             !.snd = Append(@, MoveK(f.own, f.wld, "merge"))]
                                ELSE f3
                   [] m.t = "bye"      -> [EndView(f) EXCEPT !.conn = "out", !.rule = FALSE, !.leaving = FALSE, !.left = ~f.settling /\ f.flights = << >>,
                                                               !.flights = [k \in 1..Len(@) |-> [@[k] EXCEPT !.st = TRUE]]]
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
    /\ fr[g].conn = "in" /\ fr[g].rule /\ ~fr[g].vopen /\ ~fr[g].settling /\ ~fr[g].leaving
    /\ fr' = [fr EXCEPT ![g].vopen = TRUE, ![g].vfrom = NOTYET, ![g].copy = 0]
    /\ Send(g, ViewM(TRUE))
    /\ nViews' = nViews + 1
    /\ UNCHANGED <<hostVars, s2c, srvVars, nMoves, nSaves, nLoads, nDisc, nDrops>>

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
                        ![g].flights = Append(@, [d |-> d, st |-> FALSE, rs |-> FALSE, w |-> fr[g].wld, k |-> "",
                                                  o |-> IF Fix("takeout") THEN fr[g].ord + 1 ELSE 0]),
                        ![g].reports = Append(@, [d |-> d, w |-> fr[g].wld, k |-> ""])]
    /\ Send(g, MoveM(d, fr[g].wld))
    /\ nMoves' = nMoves + 1
    /\ UNCHANGED <<hostVars, s2c, srvVars, nViews, nSaves, nLoads, nDisc, nDrops>>

\* A save (Client::BeforeSaveOrLoad: the view ends first; the co-save record: Storage.cpp:1130-1151).
FSave(g) ==
    /\ g \in Loaders /\ nSaves < MaxSaves /\ fr[g].conn # "joining"
    /\ LET f == IF fr[g].vopen THEN EndView(fr[g]) ELSE fr[g]
       IN fr' = [fr EXCEPT ![g] = [f EXCEPT !.save = [inv |-> f.inv, own |-> f.own, gnd |-> f.gnd, dup |-> f.dup, mz |-> f.mz, next |-> f.next,
                                                    un |-> [k \in 1..Len(f.flights) |-> [d |-> f.flights[k].d, w |-> f.flights[k].w, k |-> f.flights[k].k]],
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
           f  == [f0 EXCEPT !.vopen = FALSE, !.vfrom = NOTYET, !.copy = 0, !.inv = s.inv, !.own = s.own, !.gnd = s.gnd, !.dup = s.dup, !.mz = {x \in s.mz : x.i >= s.lacksFrom}, !.left = FALSE, !.next = s.next,
                            !.wld = @ + 1,
                            !.flights = [k \in 1..Len(s.un) |-> [d |-> s.un[k].d, st |-> TRUE, rs |-> TRUE, w |-> s.un[k].w, k |-> s.un[k].k,
                                                                 o |-> IF Fix("takeout") THEN k ELSE 0]],
                            !.base = IF Fix("loaded") THEN s.next ELSE 0, !.gave = s.gave,
                            !.ord = IF Fix("takeout") THEN Len(s.un) ELSE 0,
                            !.puts = IF Fix("takeout") THEN SelectSeq([k \in 1..Len(s.un) |-> [o |-> k, n |-> IF s.un[k].k = "" THEN s.un[k].d ELSE 0]], LAMBDA x : x.n > 0) ELSE << >>,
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
    /\ fr' = [fr EXCEPT ![g] = [EndView(@) EXCEPT !.conn = "out", !.leaving = FALSE, !.rule = FALSE,
                                                   !.flights = [k \in 1..Len(@) |-> [@[k] EXCEPT !.st = TRUE]]]]
    /\ c2s' = [c2s EXCEPT ![g] = << >>]
    /\ s2c' = [s2c EXCEPT ![g] = << >>]
    /\ sIn' = [sIn EXCEPT ![g] = FALSE]
    /\ viewers' = viewers \ {g}
    /\ pile' = [pile EXCEPT !.leaving = @ \ {g}, !.here = @ \ {g}]
    /\ nDisc' = nDisc + 1
    /\ UNCHANGED <<hostVars, log, fresh, held, lastViewed, rev, shorts, settled, wAsked, logged, nMoves, nViews, nSaves, nLoads, nDrops>>

FRejoin(g) ==
    /\ fr[g].conn = "out" /\ pile.st = "up"
    /\ fr' = [fr EXCEPT ![g].conn = "joining", ![g].left = FALSE]
    /\ Send(g, HelloM(fr[g].next))
    /\ UNCHANGED <<hostVars, s2c, srvVars, boundVars>>

\* (pile) The player leaves: their view ends, and their game waits for their share and the server's goodbye. (One who can't
\* wait is a link that fails: the share stays in the pile until they are back.)
FLeave(g) ==
    /\ Pile /\ g \in Leavers /\ fr[g].leaves < MaxLeaves /\ fr[g].conn = "in" /\ ~fr[g].leaving /\ ~fr[g].settling
    /\ fr' = [fr EXCEPT ![g] = [(IF @.vopen THEN EndView(@) ELSE @) EXCEPT !.leaving = TRUE, !.leaves = @ + 1]]
    /\ SendAll(g, (IF fr[g].vopen THEN << ViewM(FALSE) >> ELSE << >>) \o << LeaveM >>)
    /\ UNCHANGED <<hostVars, s2c, srvVars, boundVars>>

\* (pile) Out of the session the player uses their own copy of C as their own again; and they find one lying about.
FStash(g, d) ==
    /\ Pile /\ g \in Movers \ Twins /\ nMoves < MaxMoves /\ fr[g].conn = "out"
    /\ IF d < 0 THEN fr[g].own >= 1 ELSE fr[g].inv >= 1
    /\ fr' = [fr EXCEPT ![g].own = @ + d, ![g].inv = @ - d]
    /\ nMoves' = nMoves + 1
    /\ UNCHANGED <<hostVars, c2s, s2c, srvVars, nViews, nSaves, nLoads, nDisc, nDrops>>
FFind(g) ==
    /\ Pile /\ fr[g].gnd > 0
    /\ fr' = [fr EXCEPT ![g].gnd = @ - 1, ![g].inv = @ + 1]
    /\ UNCHANGED <<hostVars, c2s, s2c, srvVars, boundVars>>

-----------------------------------------------------------------------------
(* ---- the server (common/Server.cpp, common/StorageBook.h) ---- *)

\* Its state through one message: the log, the book's count, the reversals, what each game is sent.
\* A numbered change goes to every game welcomed (takeContainerChange 2962-2984, StorageBook::Numbered 323-330).
\* (access) ... to one who may not use C with nothing in it but its number (Protocol::Blank), unless it is their own.
Hides(x, p) == Acc("blank") /\ x \in Friends /\ x \notin pile.acc /\ (p = x => ~Acc("own"))
Bc(S, m) == [S EXCEPT !.q = [x \in Players |-> IF sIn[x] THEN Append(S.q[x], IF Hides(x, m.p) THEN Chg(m.i, NoP, 0, 0, "") ELSE m) ELSE S.q[x]]]
\* (pile) The shares. n items go one by one: from those named, in turn, then from the largest share left (a tie: a set order).
AnyOrder == SetSeq(Players)
Next1(sh, pre) ==
    LET k == FirstIdx(pre, LAMBDA x : sh[x] > 0)
        b == FirstIdx(AnyOrder, LAMBDA x : sh[x] > 0 /\ (Rule("largest") => \A y \in Players : sh[y] <= sh[x]))
    IN IF k > 0 THEN pre[k] ELSE IF b > 0 THEN AnyOrder[b] ELSE NoP
RECURSIVE TakeShares(_, _, _)
TakeShares(sh, n, pre) ==
    IF n <= 0 THEN sh ELSE LET x == Next1(sh, pre) IN IF sh[x] = 0 THEN sh ELSE TakeShares([sh EXCEPT ![x] = @ - 1], n - 1, pre)
Used(old, new) == [x \in Holders |-> old[x] - new[x]]
\* n items back to whose shares they were (frm: a take's record), what is over to a_else.
RECURSIVE GiveShares(_, _, _, _)
GiveShares(sh, n, frm, else) ==
    IF n <= 0 THEN sh
    ELSE LET S == {x \in Holders : frm[x] > 0} IN
         IF S = {} THEN [sh EXCEPT ![else] = @ + n]
         ELSE LET x == CHOOSE x \in S : TRUE IN GiveShares([sh EXCEPT ![x] = @ + 1], n - 1, [frm EXCEPT ![x] = @ - 1], else)
NoShares == [x \in Holders |-> 0]
\* A player's take: nobody's things, then the taker's own share, then the largest.
TakerOrder(o) == IF ~Rule("ownfirst") THEN << NoP, H >> ELSE IF Rule("nobodyfirst") THEN << NoP, o >> ELSE << o, NoP >>
\* They add up to what the book holds. What it has over is nobody's; what it lacks was the host's game's doing (its world is
\* the only one that changes untold): nobody's things, then the host's share, then the largest.
ShareSum(sh) == SumF(sh, Holders)
FitTo(sh, h, frm) == LET n == Max(0, h) - ShareSum(sh) IN
                     IF ~Pile THEN sh ELSE IF n >= 0 THEN GiveShares(sh, n, frm, NoP) ELSE TakeShares(sh, -n, << NoP, H >>)
Fit(sh, h) == FitTo(sh, h, NoShares)
\* sh: the shares after it, before they are fitted; rec: the numbered take the record of the used shares is kept under (-1: none).
NumbS(S, p, d, w, k, sh, rec) ==
    LET h == IF fresh /\ k # "give" THEN BookMove(S.held, d) ELSE S.held
    IN Bc([S EXCEPT !.log = Append(@, [p |-> p, d |-> d, w |-> w, k |-> k]), !.held = h,
                    !.share = IF ~Pile THEN @ ELSE IF fresh THEN Fit(sh, h) ELSE sh,
                    !.from = IF ~Pile \/ rec < 0 THEN @ ELSE [y \in DOMAIN @ \cup {rec} |-> IF y = rec THEN Used(S.share, sh) ELSE @[y]]],
          Chg(Len(S.log), p, d, w, k))
\* a_o owes what rec has of others' (sign 1), or no longer does (-1).
Owe(ow, o, rec, sign) == [ow EXCEPT ![o] = [x \in Holders |-> IF x = o THEN 0 ELSE @[x] + sign * rec[x]]]
\* A move, a merge, or a share out of C (k) of o's. rec: the number a move's record is kept under.
NumbR(S, p, d, w, k, o, rec) ==
    LET sh == IF k = "give" THEN S.share
              ELSE IF d >= 0 THEN (IF k = "" /\ Rule("repay") THEN GiveShares(S.share, d, S.owes[o], o) ELSE [S.share EXCEPT ![o] = @ + d])
              ELSE TakeShares(S.share, -d, IF k = "back" THEN << o >> ELSE TakerOrder(o))
        N1 == NumbS(S, p, d, w, k, sh, -1)
    IN IF ~Pile \/ k # "" THEN N1
       ELSE LET r == IF d < 0 THEN Used(S.share, sh) ELSE Used(sh, S.share)
            IN [N1 EXCEPT !.from = [y \in DOMAIN @ \cup {rec} |-> IF y = rec THEN r ELSE @[y]],
                          !.owes = Owe(@, o, r, IF d < 0 THEN 1 ELSE -1)]
NumbK(S, p, d, w, k, o) == NumbR(S, p, d, w, k, o, Len(S.log))
Numb(S, p, d, w) == NumbK(S, p, d, w, "", p)
\* What g put in (n of it, which became cred's), taken out again, item by item: whose share it is pays, else who used it, else
\* what is nobody's. st: the shares, who owes what, and who paid; what nobody pays for stays.
RECURSIVE Unput(_, _, _, _)
Unput(st, g, cred, n) ==
    LET X == {x \in Holders : cred[x] > 0}
        x == IF X = {} THEN g ELSE CHOOSE y \in X : TRUE
        U == {q \in Players \ {x} : Rule("userpays") /\ st.ow[q][x] > 0 /\ st.sh[q] > 0}
        q == IF st.sh[x] > 0 THEN x
             ELSE IF U # {} THEN CHOOSE y \in U : TRUE
             ELSE IF st.sh[NoP] > 0 \/ Rule("nothird") THEN NoP ELSE Next1(st.sh, << >>)
        o1 == IF x = g THEN st.ow ELSE [st.ow EXCEPT ![g][x] = @ + 1]
        c1 == IF X = {} THEN cred ELSE [cred EXCEPT ![x] = @ - 1]
    IN IF n <= 0 THEN st
       ELSE IF st.sh[q] = 0 THEN Unput([st EXCEPT !.ow = o1], g, c1, n - 1)
       ELSE Unput([sh |-> [st.sh EXCEPT ![q] = @ - 1], ow |-> IF q \in U THEN [o1 EXCEPT ![q][x] = @ - 1] ELSE o1,
                   paid |-> [st.paid EXCEPT ![q] = @ + 1]], g, c1, n - 1)
\* ... and put in again: who paid has it back.
Reput(ow, g, cred, back) ==
    LET x == IF \E y \in Holders : cred[y] > 0 THEN CHOOSE y \in Holders : cred[y] > 0 ELSE g
        n == SumF(back, Holders)
        o1 == IF x = g THEN ow ELSE [ow EXCEPT ![g][x] = @ - n]
    IN [q \in Players |-> IF q = x \/ x = NoP THEN o1[q] ELSE [o1[q] EXCEPT ![x] = @ + back[q]]]
PaidOf(S, i) == IF i \in DOMAIN S.paid THEN S.paid[i] ELSE [x \in Holders |-> 0]
CredOf(S, i, g) == IF i \in DOMAIN S.from THEN S.from[i] ELSE [x \in Holders |-> IF x = g THEN S.log[i + 1].d ELSE 0]
SetPaid(S, i, v) == [S EXCEPT !.paid = [y \in DOMAIN @ \cup {i} |-> IF y = i THEN v ELSE @[y]]]
FromOf(S, i) == IF i \in DOMAIN S.from /\ Rule("shareback") THEN S.from[i] ELSE NoShares
\* A share out of C or a take (i, of e) found n short, and no share got them back: other takes used them (shortnoted).
RECURSIVE NoteShort(_, _, _, _)
NoteShort(frm, i, o, n) ==
    LET S == {j \in DOMAIN frm \ {i} : ShareSum(frm[j]) < -log[j + 1].d} IN
    IF n <= 0 \/ S = {} \/ ~Rule("shortnoted") THEN frm
    ELSE LET j == CHOOSE j \in S : \A x \in S : x >= j IN NoteShort([frm EXCEPT ![j][o] = @ + 1], i, o, n - 1)
\* The book never goes below nothing (fix "bookback" without "signed"), so what a later take used that wasn't there any more seems to
\* come back with the shortfall. It is in no share until C is listed again; whose it was is noted on that take all the same.
RECURSIVE NoteLater(_, _, _, _)
NoteLater(frm, i, o, n) ==
    LET S == {j \in DOMAIN frm : j > i /\ j \notin pile.hundo /\ ShareSum(frm[j]) < -log[j + 1].d} IN
    IF n <= 0 \/ S = {} \/ ~Rule("shortnoted") THEN frm
    ELSE LET j == CHOOSE j \in S : \A x \in S : x >= j IN NoteLater([frm EXCEPT ![j][o] = @ + 1], i, o, n - 1)
ShortOf(e, i) == IF e.k = "back" THEN e.p
                 ELSE IF i \in DOMAIN pile.from /\ (\E x \in Holders : pile.from[i][x] > 0) THEN CHOOSE x \in Holders : pile.from[i][x] > 0
                 ELSE NoP
\* Who owes what, after a short: the takes noted owe it now, the take found short (i) no longer does.
OweShort(ow, frm, new, i, n) ==
    LET D(q) == {j \in DOMAIN frm : log[j + 1].p = q /\ j # i}
        e == log[i + 1]
        a == [q \in Players |-> [x \in Holders |-> IF x = q THEN 0 ELSE ow[q][x] + SumF([j \in D(q) |-> new[j][x] - frm[j][x]], D(q))]]
    IN IF e.p = NoP \/ e.k = "back" \/ i \notin DOMAIN frm THEN a
       ELSE Owe(a, e.p, Used(GiveShares([x \in Holders |-> 0], n, frm[i], e.p), [x \in Holders |-> 0]), -1)
\* The host's load (its world lacks the changes from a_from on): its own takes since then go back to whose shares they used, its
\* puts leave its share. Once each: a second load of the same save finds them undone.
RECURSIVE UndoHost(_, _)
UndoHost(st, is) ==
    IF is = {} THEN st
    ELSE LET i == CHOOSE i \in is : \A x \in is : x <= i   \* the last first
             e == log[i + 1]
             r == IF i \in DOMAIN pile.from THEN pile.from[i] ELSE NoShares
         IN UndoHost(IF e.d < 0 THEN [sh |-> GiveShares(st.sh, -e.d, IF Rule("shareback") THEN r ELSE NoShares, H), ow |-> Owe(st.ow, H, r, -1)]
                     ELSE [sh |-> [x \in Holders |-> Max(0, st.sh[x] - r[x])], ow |-> Owe(st.ow, H, r, 1)], is \ {i})
HostsSince(from) == {i \in from..(Len(log) - 1) : log[i + 1].p = H /\ log[i + 1].k # "back" /\ i \notin pile.hundo}
To(S, g, m) == [S EXCEPT !.q[g] = Append(@, m)]
S0 == [log |-> log, held |-> held, rev |-> rev, q |-> s2c, logged |-> logged, share |-> pile.share, debt |-> pile.debt, from |-> pile.from,
       owes |-> pile.owes, paid |-> pile.paid]

\* StorageBook::Settle (352-392), committed.
SettleOne(g, S, x) ==
    LET i  == x.i
        mv == S.log[i + 1]
        rv == i \in DOMAIN S.rev
        ok == mv.p = g /\ mv.d # 0 /\ (mv.k = "" \/ ~Rule("once")) /\ ((~x.has /\ ~rv) \/ (x.has /\ rv))
        c0 == IF x.has THEN -(S.rev[i].c) ELSE -mv.d
        un == Pile /\ mv.d > 0 /\ c0 < 0      \* a put undone
        U  == Unput([sh |-> S.share, ow |-> S.owes, paid |-> NoShares], g, CredOf(S, i, g), -c0)
        c  == IF un THEN -ShareSum(U.paid) ELSE IF c0 < 0 /\ fresh THEN -Min(-c0, Max(0, S.held)) ELSE c0
        r  == S.rev
        r1 == IF x.has THEN [y \in DOMAIN r \ {i} |-> r[y]]
              ELSE [y \in DOMAIN r \cup {i} |-> IF y = i THEN [p |-> g, c |-> c] ELSE r[y]]
        S1 == [S EXCEPT !.rev = r1, !.logged = @ + (c - c0)]
    IN IF ~ok THEN S ELSE IF un THEN (IF c = 0 THEN [S1 EXCEPT !.owes = U.ow] ELSE [NumbS(SetPaid(S1, i, U.paid), NoP, c, 0, "", U.sh, -1) EXCEPT !.owes = U.ow])
       ELSE IF c = 0 THEN S1
       ELSE IF ~Pile THEN Numb(S1, NoP, c, 0)
       ELSE IF mv.d < 0 /\ c > 0  \* a take undone
            THEN [NumbS(S1, NoP, c, 0, "", GiveShares(S1.share, c, FromOf(S1, i), g), -1) EXCEPT !.owes = Owe(@, g, IF i \in DOMAIN S1.from THEN S1.from[i] ELSE NoShares, -1)]
       ELSE IF mv.d < 0 THEN NumbR(S1, NoP, c, 0, "", g, i)  \* ... done again
       ELSE [NumbS(S1, NoP, c, 0, "", GiveShares(S1.share, c, PaidOf(S1, i), g), -1) EXCEPT !.owes = Reput(@, g, CredOf(S1, i, g), PaidOf(S1, i))]

\* A late move (takeContainerChange with a_late; StorageBook::Check 287-298): at the container they viewed last, any take
\* or put goes through, whatever the book holds.
LateOne(g, S, mv) ==
    IF mv.k = "debt" THEN S
    ELSE IF g \in lastViewed /\ (Acc("late") => g \in pile.acc) THEN NumbK(S, g, mv.d, mv.w, mv.k, g) ELSE To(S, g, RefK(mv.d, NONUM, "notviewing", mv.w, mv.k))

\* (pile) What of a merge the friend's world could not give again is undone in the pile, once: z of it now, whatever it was
\* at their last settle. What the pile no longer has was used by somebody: it can't be taken back (logged).
DebtOne(g, S, i, z) ==
    LET old == IF i \in DOMAIN S.debt THEN S.debt[i] ELSE [want |-> 0, c |-> 0]
        cr  == [x \in Holders |-> IF x = g THEN z ELSE 0]
        U   == Unput([sh |-> S.share, ow |-> S.owes, paid |-> NoShares], g, cr, z - old.want)
        c   == IF z > old.want THEN old.c + ShareSum(U.paid) ELSE Min(old.c, z)
        S1  == [S EXCEPT !.debt = [y \in DOMAIN @ \cup {i} |-> IF y = i THEN [want |-> z, c |-> c] ELSE @[y]],
                         !.logged = @ + ((z - c) - (old.want - old.c))]
        pd  == PaidOf(S, i)
        \* who paid has it back, the last share that is left of it kept in the record
        nw  == GiveShares(NoShares, old.c - c, pd, g)
    IN IF z = old.want THEN S ELSE IF c = old.c THEN S1
       ELSE IF c > old.c THEN [NumbS(SetPaid(S1, i, [x \in Holders |-> pd[x] + U.paid[x]]), NoP, old.c - c, 0, "", U.sh, -1) EXCEPT !.owes = U.ow]
       ELSE [NumbS(SetPaid(S1, i, [x \in Holders |-> Max(0, pd[x] - nw[x])]), NoP, old.c - c, 0, "", [x \in Holders |-> S1.share[x] + nw[x]], -1)
             EXCEPT !.owes = Reput(@, g, cr, nw)]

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
        Merged  == {i \in from..(to - 1) : log[i + 1].p = g /\ log[i + 1].k = "merge"}
        Z(i)    == LET x == {k \in 1..Len(m.sq) : m.sq[k].k = "debt" /\ m.sq[k].w = i} IN IF x = {} THEN 0 ELSE m.sq[CHOOSE k \in x : TRUE].d
        Dt(S, i) == DebtOne(g, S, i, Z(i))
    IN FoldSeq(Lt, FoldSeq(Dt, FoldSeq(St, S0, Work), IF Pile THEN Sorted(Merged) ELSE << >>), m.sq)

\* A friend's move (takeContainerChange 2824-2985 with StorageBook::Check 299-318). Refused: kStorageRefusal, or past
\* the refusals' budget no answer at all.
Verdict(g, m) ==
    IF ~settled[g] \/ ~fresh \/ ~pile.on THEN "closed"
    ELSE IF g \notin viewers THEN "notviewing"
    ELSE IF m.d < 0 /\ held < -m.d THEN "notheld"
    ELSE "accept"

\* handleReportStorage (3015-3080) with StorageBook::List (107-150): the listing, and the friends' changes its world lacked
\* (from asOf, not the keeper's own) on top. The viewers are sent what it holds now.
ListHeld(m) == FoldSeq(LAMBDA h, e : IF (e.p # H \/ (e.k = "back" /\ Acc("listed"))) /\ e.k # "give" THEN BookMove(h, e.d) ELSE h, m.b, SubSeq(log, m.a + 1, Len(log)))

\* Fixes "resend" (a rejoin) and "loaded" (a load): the shortfalls of a player's takes that the world asking has numbered
\* are said again; their game knows which of them it gave back.
Again(g, from, on) ==
    LET S == {i \in DOMAIN shorts : on /\ shorts[i].p = g /\ i < from}
        q == Sorted(S)
    IN [k \in 1..Len(q) |-> Ref(-shorts[q[k]].d, q[k], "short", log[q[k] + 1].w)]

WorldOf(from, g) == [k \in 1..(Len(log) - Min(from, Len(log))) |-> LET i == from + k - 1 IN
                      IF Hides(g, log[i + 1].p) THEN [i |-> i, p |-> NoP, d |-> 0, w |-> 0, k |-> ""] ELSE [i |-> i, p |-> log[i + 1].p, d |-> log[i + 1].d, w |-> log[i + 1].w, k |-> log[i + 1].k]]

SrvRecv(g) ==
    /\ c2s[g] # << >>
    /\ LET m == Head(c2s[g]) IN
       /\ c2s' = [c2s EXCEPT ![g] = Tail(@)]
       /\ CASE ~sIn[g] /\ m.t # "hello" ->
                 UNCHANGED <<s2c, srvVars, nDrops>>
            [] m.t = "move" /\ g = H ->
                 LET S == Numb(S0, H, m.d, 0) IN
                 /\ log' = S.log /\ held' = S.held /\ s2c' = S.q /\ pile' = [pile EXCEPT !.share = S.share, !.from = S.from, !.owes = S.owes]
                 /\ UNCHANGED <<fresh, viewers, lastViewed, rev, shorts, sIn, settled, wAsked, logged, nDrops>>
            [] m.t = "move" ->
                 LET v == Verdict(g, m) IN
                 IF v = "accept"
                   THEN LET S == NumbK(S0, g, m.d, m.w, m.r, g) IN
                        /\ log' = S.log /\ held' = S.held /\ s2c' = S.q /\ pile' = [pile EXCEPT !.share = S.share, !.from = S.from, !.owes = S.owes]
                        /\ UNCHANGED <<fresh, viewers, lastViewed, rev, shorts, sIn, settled, wAsked, logged, nDrops>>
                   ELSE \/ /\ s2c' = [s2c EXCEPT ![g] = Append(@, RefK(m.d, NONUM, v, m.w, m.r))]
                           /\ UNCHANGED <<srvVars, nDrops>>
                        \/ /\ nDrops < MaxDrops   \* past the refusals' budget: no answer (2851-2858)
                           /\ nDrops' = nDrops + 1
                           /\ UNCHANGED <<s2c, srvVars>>
            [] m.t = "list" ->
                 LET h == ListHeld(m) IN
                 /\ fresh' = TRUE /\ held' = h /\ pile' = [pile EXCEPT !.share = Fit(@, h)]
                 /\ s2c' = [x \in Players |-> IF x \in viewers THEN Append(s2c[x], Contents(Len(log), Shown(h))) ELSE s2c[x]]
                 /\ UNCHANGED <<log, viewers, lastViewed, rev, shorts, sIn, settled, wAsked, logged, nDrops>>
            [] m.t = "view" /\ m.a = 0 ->
                 /\ viewers' = viewers \ {g}
                 /\ UNCHANGED <<s2c, log, fresh, held, lastViewed, rev, shorts, sIn, settled, wAsked, logged, pile, nDrops>>
            [] m.t = "view" ->
                 \* handleViewStorage (3144-3180) with StorageBook::Open (467-490)
                 IF settled[g] /\ fresh /\ pile.on /\ pile.st = "up" /\ (Acc("shut") => g \in pile.acc)
                   THEN /\ viewers' = viewers \cup {g} /\ lastViewed' = lastViewed \cup {g}
                        /\ s2c' = [s2c EXCEPT ![g] = Append(@, Contents(Len(log), Shown(held)))]
                        /\ UNCHANGED <<log, fresh, held, rev, shorts, sIn, settled, wAsked, logged, pile, nDrops>>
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
                             h1   == IF ("signed" \in Fixes \/ Fix("bookback")) /\ fresh THEN held + m.a ELSE held
                             n    == IF ~rv THEN 0 ELSE IF fresh THEN Min(m.a, Max(0, h1)) ELSE m.a
                             \* (pile) What came back goes to whose shares the take used. One undone already is owed no more.
                             sh   == IF Pile /\ fresh THEN FitTo(pile.share, h1, FromOf(S0, m.i)) ELSE pile.share
                             back == ShareSum(sh) - ShareSum(pile.share)
                             fr3  == IF Pile THEN NoteShort(pile.from, m.i, ShortOf(e, m.i), m.a - back) ELSE pile.from
                             fr2  == IF Pile /\ "signed" \notin Fixes THEN NoteLater(fr3, m.i, ShortOf(e, m.i), Min(back, m.a)) ELSE fr3
                             fr1  == IF rv THEN [y \in DOMAIN pile.from \ {m.i} |-> pile.from[y]] ELSE pile.from
                             gone == (e.k = "back" /\ m.i \notin pile.pending)  \* handed out already
                                     \/ (e.k # "back" /\ (e.p = NoP \/ (~sIn[e.p] /\ ~Fix("resend"))))
                             S1   == [S0 EXCEPT !.log = IF e.p = NoP THEN @ ELSE [@ EXCEPT ![m.i + 1].d = @ + m.a],
                                                !.held = h1, !.share = sh, !.from = fr2,
                                                !.owes = IF Pile THEN OweShort(@, fr1, fr2, m.i, m.a) ELSE @,
                                                !.rev = IF rv THEN [@ EXCEPT ![m.i].c = @ - m.a] ELSE @,
                                                !.q = IF e.p # NoP /\ e.k # "back" /\ sIn[e.p] THEN [@ EXCEPT ![e.p] = Append(@, Ref(-m.a, m.i, "short", e.w))] ELSE @,
                                                !.logged = @ + (IF gone THEN m.a ELSE 0) + (IF rv THEN m.a - n ELSE 0)]
                             S2   == IF n > 0 THEN NumbS(S1, NoP, -n, 0, "", TakeShares(S1.share, n, SetSeq({x \in Holders : FromOf(S0, m.i)[x] > 0}) \o << NoP, H >>), -1) ELSE S1
                         IN \* (pile) a share found short is nobody's to give back: its owner is told nothing, now or later
                            /\ shorts' = [x \in DOMAIN shorts \cup {m.i} |-> IF x = m.i THEN [p |-> IF e.k = "back" THEN NoP ELSE e.p, d |-> m.a] ELSE shorts[x]]
                            /\ log' = S2.log /\ held' = S2.held /\ rev' = S2.rev /\ s2c' = S2.q /\ logged' = S2.logged
                            /\ pile' = [pile EXCEPT !.share = S2.share, !.from = S2.from, !.owes = S2.owes]
                            /\ UNCHANGED <<fresh, viewers, lastViewed, sIn, settled, wAsked, nDrops>>
            [] m.t = "settle" ->
                 IF ~(~settled[g] /\ m.a = wAsked[g]) THEN UNCHANGED <<s2c, srvVars, nDrops>>
                 ELSE LET S == SrvSettle(g, m) IN
                      /\ log' = S.log /\ held' = S.held /\ rev' = S.rev /\ s2c' = S.q /\ logged' = S.logged
                      /\ pile' = [pile EXCEPT !.share = S.share, !.debt = S.debt, !.from = S.from, !.owes = S.owes, !.paid = S.paid]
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
                                                 \o (IF x = g THEN << WorldM(m.a, WorldOf(m.a, g)), CaughtM(wAsked[g] + 1) >> \o Again(g, m.a, Fix("loaded")) ELSE << >>)]
                    /\ pile' = IF Pile /\ g = H THEN [pile EXCEPT !.share = UndoHost([sh |-> pile.share, ow |-> pile.owes], HostsSince(m.a)).sh,
                                                                  !.owes = UndoHost([sh |-> pile.share, ow |-> pile.owes], HostsSince(m.a)).ow, !.hundo = @ \cup HostsSince(m.a)] ELSE pile
                    /\ UNCHANGED <<log, lastViewed, rev, shorts, sIn, logged, nDrops>>
            [] m.t = "hello" ->
                 \* handleHello (1837-2101) and the world state it is owed
                 /\ sIn' = [sIn EXCEPT ![g] = TRUE]
                 /\ wAsked' = [wAsked EXCEPT ![g] = 1]
                 /\ settled' = [settled EXCEPT ![g] = FALSE]
                 /\ s2c' = [s2c EXCEPT ![g] = @ \o << WelcomeM, WorldM(m.a, WorldOf(m.a, g)), CaughtM(1) >> \o Again(g, m.a, Fix("resend"))]
                 /\ UNCHANGED <<log, fresh, held, viewers, lastViewed, rev, shorts, logged, pile, nDrops>>
            [] m.t = "leave" ->
                 /\ pile' = [pile EXCEPT !.leaving = @ \cup {g}]
                 /\ UNCHANGED <<s2c, log, fresh, held, viewers, lastViewed, rev, shorts, sIn, settled, wAsked, logged, nDrops>>
            [] m.t = "ack" ->
                 \* The host's game took the share out of C: only now is it handed to its owner, as much as there was.
                 IF Rule("giveonce") /\ m.i \notin pile.pending THEN UNCHANGED <<s2c, srvVars, nDrops>>
                 ELSE LET e == log[m.i + 1]
                          S == IF e.d = 0 \/ ~Rule("ack") THEN S0 ELSE NumbK(S0, e.p, -e.d, 0, "give", e.p)
                      IN /\ log' = S.log /\ s2c' = S.q /\ pile' = [pile EXCEPT !.pending = @ \ {m.i}]
                         /\ UNCHANGED <<fresh, held, viewers, lastViewed, rev, shorts, sIn, settled, wAsked, logged, nDrops>>
    /\ UNCHANGED <<hostVars, fr, nMoves, nViews, nSaves, nLoads, nDisc>>

\* (pile) A friend who leaves, or is here with shared storage off, has a share left: it is numbered out of the pile. One who is
\* away keeps theirs in it, for the others to use, until they are back.
SrvBack(g) ==
    /\ Pile /\ fresh /\ sIn[g] /\ settled[g] /\ pile.share[g] > 0 /\ (g \in pile.leaving \/ ~pile.on \/ (Acc("handout") /\ g \notin pile.acc))
    /\ LET S1 == NumbK(S0, g, -pile.share[g], 0, "back", g)
           S  == IF Rule("ack") THEN S1 ELSE NumbK(S1, g, pile.share[g], 0, "give", g)
       IN /\ log' = S.log /\ held' = S.held /\ s2c' = S.q
          /\ pile' = [pile EXCEPT !.share = S.share, !.pending = @ \cup {Len(log)}]
    /\ UNCHANGED <<hostVars, fr, c2s, fresh, viewers, lastViewed, rev, shorts, sIn, settled, wAsked, logged, boundVars>>

SrvBye(g) ==
    /\ Pile /\ g \in pile.leaving /\ fresh /\ sIn[g] /\ settled[g] /\ pile.share[g] = 0
    /\ \A i \in pile.pending : log[i + 1].p # g
    \* (The host's game would say so as it says a share is out, AckM: here its state is read instead of one more message.)
    /\ Rule("lastword") => \A i \in 0..(Len(log) - 1) : log[i + 1].p = g /\ log[i + 1].d < 0 =>
                              /\ hNext > i
                              /\ \A k \in 1..Len(c2s[H]) : ~(c2s[H][k].t = "short" /\ c2s[H][k].i = i)
    /\ s2c' = [s2c EXCEPT ![g] = Append(@, ByeM)]
    /\ sIn' = [sIn EXCEPT ![g] = FALSE] /\ viewers' = viewers \ {g}
    /\ pile' = [pile EXCEPT !.leaving = @ \ {g}, !.here = @ \ {g}]
    /\ UNCHANGED <<hostVars, fr, c2s, log, fresh, held, lastViewed, rev, shorts, settled, wAsked, logged, boundVars>>

\* (pile) The host turns shared storage off (every view closes) or on again as the session runs.
SrvSwitch ==
    /\ Pile /\ pile.st = "up" /\ pile.nsw < MaxSwitches
    /\ pile' = [pile EXCEPT !.on = ~@, !.nsw = @ + 1]
    /\ viewers' = {}
    /\ s2c' = [x \in Players |-> IF x \in viewers THEN Append(s2c[x], CloseM) ELSE s2c[x]]
    /\ UNCHANGED <<hostVars, fr, c2s, log, fresh, held, lastViewed, rev, shorts, sIn, settled, wAsked, logged, boundVars>>

\* (pile) The host stops the session on purpose: views close, and everybody here is handed their share and let go, as if they
\* left (SrvBack, SrvBye).
SrvStop ==
    /\ Pile /\ pile.st = "up" /\ pile.stops < MaxStops
    /\ LET in == {g \in Friends : sIn[g]} IN
       pile' = [pile EXCEPT !.st = "stopping", !.stops = @ + 1, !.here = in, !.cut = FALSE, !.leaving = IF Rule("handout") THEN @ \cup in ELSE @]
    /\ viewers' = {}
    /\ s2c' = [x \in Players |-> IF x \in viewers THEN Append(s2c[x], CloseM) ELSE s2c[x]]
    /\ UNCHANGED <<hostVars, fr, c2s, log, fresh, held, lastViewed, rev, shorts, sIn, settled, wAsked, logged, boundVars>>

\* ... and it is over: all are gone, or the time limit is up (at any step). Who is still here finds their link failed. The session
\* file keeps the numbered changes and the book. What the host's own game reported is taken first (its link is in memory);
\* what it was not told yet it asks for as the session starts again.
SrvDown ==
    /\ pile.st = "stopping" /\ c2s[H] = << >>
    /\ LET hs == pile.share IN
       pile' = [pile EXCEPT !.st = "down", !.cut = pile.leaving # {} \/ pile.pending # {}, !.leaving = {},
                            !.pending = IF Rule("pendingkept") THEN @ ELSE {},
                            !.share = IF Rule("filekept") THEN @ ELSE [x \in Holders |-> IF x = NoP THEN ShareSum(hs) ELSE 0]]
    /\ fr' = [g \in Friends |-> IF fr[g].conn = "out" THEN fr[g]
                                ELSE [EndView(fr[g]) EXCEPT !.conn = "out", !.rule = FALSE, !.leaving = FALSE,
                                                            !.flights = [k \in 1..Len(@) |-> [@[k] EXCEPT !.st = TRUE]]]]
    /\ c2s' = [g \in Players |-> << >>] /\ s2c' = [g \in Players |-> << >>]
    /\ sIn' = [g \in Players |-> g = H] /\ viewers' = {} /\ fresh' = FALSE /\ held' = 0
    /\ hListed' = FALSE
    /\ UNCHANGED <<hc, hinv, hNext, hAsking, hSave, log, lastViewed, rev, shorts, settled, wAsked, logged, boundVars>>

\* The host hosts the kept session again, in the world they played on in.
SrvUp ==
    /\ pile.st = "down"
    /\ pile' = [pile EXCEPT !.st = "up"]
    /\ hAsking' = TRUE
    /\ s2c' = [s2c EXCEPT ![H] = << WorldM(hNext, WorldOf(hNext, H)) >> \o (IF H \in AccessFor THEN << AccM(H \in pile.acc) >> ELSE << >>)]
    /\ UNCHANGED <<hc, hinv, hNext, hListed, hSave, fr, c2s, log, fresh, held, viewers, lastViewed, rev, shorts, sIn, settled, wAsked, logged, boundVars>>

\* (access) C's owner takes a player's access away, or gives it back. From here on the server refuses that player's moves and
\* views; their share comes out (SrvBack, as if they left; the host's player's: SrvBackHost).
SrvAccess(x) ==
    /\ Pile /\ x \in AccessFor /\ pile.st = "up" /\ pile.nacc < MaxAccess
    /\ LET may == x \notin pile.acc IN
       /\ pile' = [pile EXCEPT !.nacc = @ + 1, !.acc = IF may THEN @ \cup {x} ELSE @ \ {x}]
       /\ IF ~may /\ x \in viewers /\ Acc("shut")
            THEN viewers' = viewers \ {x} /\ s2c' = [s2c EXCEPT ![x] = Append(@, CloseM)]
            ELSE viewers' = viewers /\ s2c' = IF x = H THEN [s2c EXCEPT ![H] = Append(@, AccM(may))] ELSE s2c
    /\ UNCHANGED <<hostVars, fr, c2s, log, fresh, held, lastViewed, rev, shorts, sIn, settled, wAsked, logged, boundVars>>

\* (access) The host's player lost access: their share comes out of C into their own hands. Both are in the host's world, so one
\* change does it, again after a load like any other.
SrvBackHost ==
    /\ Pile /\ fresh /\ pile.st = "up" /\ Acc("handout") /\ H \notin pile.acc /\ pile.share[H] > 0
    /\ LET S == NumbK(S0, H, -pile.share[H], 0, "back", H) IN
       /\ log' = S.log /\ held' = S.held /\ s2c' = S.q /\ pile' = [pile EXCEPT !.share = S.share]
    /\ UNCHANGED <<hostVars, fr, c2s, fresh, viewers, lastViewed, rev, shorts, sIn, settled, wAsked, logged, boundVars>>

-----------------------------------------------------------------------------
Next ==
    \/ HostMove(-1) \/ HostMove(1) \/ HostList \/ HostRecv \/ HostSave \/ HostLoad
    \/ \E g \in Friends :
          \/ FRecv(g) \/ FOpen(g) \/ FClose(g) \/ FMove(g, -1) \/ FMove(g, 1) \/ FSave(g) \/ FLoad(g)
          \/ FDisconnect(g) \/ FRejoin(g)
          \/ FLeave(g) \/ FStash(g, -1) \/ FStash(g, 1) \/ FFind(g) \/ SrvBack(g) \/ SrvBye(g)
    \/ SrvSwitch \/ SrvStop \/ SrvDown \/ SrvUp \/ SrvBackHost \/ \E x \in Players : SrvAccess(x)
    \/ \E g \in Players : SrvRecv(g)

Spec == Init /\ [][Next]_vars

-----------------------------------------------------------------------------
(* ---- what must hold ---- *)

\* Every item of the kind: the true copy, the players' inventories, the friends' own stashes in their copies.
Total == hc + hinv + SumF([g \in Friends |-> fr[g].inv + fr[g].gnd + fr[g].own - fr[g].dup], Friends)
Items == N + SumF([g \in Friends |-> Ground + (IF g \in Twins THEN 0 ELSE Own0)], Friends)

\* At rest: nothing on its way, every game in the session and caught up, every move answered, every friend settled, the
\* host's world listed.
Rest ==
    /\ \A g \in Players : c2s[g] = << >> /\ s2c[g] = << >>
    /\ ~hAsking /\ hListed /\ hNext = Len(log)
    /\ pile.pending = {} /\ pile.leaving = {} /\ pile.st = "up"
    /\ \A g \in Friends : \/ fr[g].conn = "out" /\ fr[g].left  \* (pile) left in order, their world as it was then
                          \/ /\ fr[g].conn = "in" /\ fr[g].flights = << >> /\ ~fr[g].settling /\ settled[g] /\ fr[g].next = Len(log)
                             /\ (Pile /\ (~pile.on \/ (Acc("handout") /\ g \notin pile.acc)) => pile.share[g] = 0)
    /\ pile.hacc = (H \in pile.acc) /\ (Acc("handout") /\ H \notin pile.acc => pile.share[H] = 0)

NoDupeAtRest == Rest => Total <= Items
\* Dupes the code doesn't count are bugs of another kind: what a take back found the player no longer had is counted
\* (usedUp, in the game's log), and so is what the server logs it could not take back (logged).
Counted == logged + SumF([g \in Friends |-> fr[g].used], Friends)
NoUncountedDupeAtRest == Rest => Total <= Items + Counted
\* (pile) The same with a friend away, whatever their world is: what a save from before they shared holds is doubled until
\* they are back and their merges are done again there.
NoDupeAway ==
    (/\ \A g \in Players : c2s[g] = << >> /\ s2c[g] = << >>
     /\ ~hAsking /\ hListed /\ pile.pending = {} /\ \A g \in Friends : fr[g].conn = "out") => Total <= Items + Counted
\* (pile) ... and with every friend here: what the host's older save doubled is taken back from a friend, or counted, once they are back.
NoDupeWithAll == (\A g \in Friends : fr[g].conn = "in") => NoUncountedDupeAtRest
NoLossAtRest == Rest => Total >= Items

\* The book holds what the host's world does, and every friend's open view is the book's and shows it. (The book may
\* keep a viewer whose game has no view: an answer to an earlier open closed a later one, or a refresh came after the
\* server closed the view. Nothing comes of it: their game sends no move there without a view.)
ViewsAgreeAtRest ==
    Rest => /\ fresh /\ held = hc
            /\ \A g \in Friends : fr[g].vopen => g \in viewers /\ fr[g].vfrom # NOTYET /\ fr[g].copy = hc

\* A refusal of a move a friend's game made in the world it has now is undone there (a flight, or Unflown).
RefusedUndone == \A g \in Friends : ~fr[g].lost

\* (pile) The shares add up to what the book holds, always, and to what C holds at rest.
SharesAddUp == Pile /\ fresh => ShareSum(pile.share) = Max(0, held)
SharesAtRest == Pile /\ Rest => ShareSum(pile.share) = hc
\* (pile) Nothing had to be written off: what could not be taken back, as somebody had used it.
NothingWrittenOff == Rest => logged = 0
\* (pile) A friend who left with nothing moved by anybody has their stash as it was.
StashComesBack == \A g \in Friends : Rest /\ fr[g].conn = "out" /\ nMoves = 0 /\ Ground = 0 /\ nLoads = 0 => fr[g].own = Own0
\* (pile) ... and one who is back, or never left, has it still: in their copy or as their share.
ClaimKept == Rest /\ nMoves = 0 /\ Ground = 0 /\ nLoads = 0 => \A g \in Friends \ Twins : fr[g].own + pile.share[g] = Own0
\* (pile) A host who stops within the time limit has handed out the share of everybody who was there.
\* (Each has none left as they are let go: SrvBye, which takes them out of pile.here. What the host puts back after that, or an
\* older save of theirs gives back, waits in the session for its owner, as for anybody away.)
HandedOut == pile.st = "down" /\ ~pile.cut => \A g \in pile.here : pile.share[g] = 0
\* (pile) A player's take: nobody's things while there are any, then their own share, then a largest one.
ShareOrder ==
    [][Pile /\ fresh /\ fresh' /\ held > 0 /\ Len(log') = Len(log) + 1 =>
         LET e  == log'[Len(log')]
             dn == {q \in Holders : pile'.share[q] < pile.share[q]}
         IN (e.k = "" /\ e.p \in Players /\ e.d = -1) =>
              IF pile.share[NoP] > 0 THEN dn = {NoP}
              ELSE IF pile.share[e.p] > 0 THEN dn = {e.p}
              ELSE \A q \in dn : \A y \in Players : pile.share[y] <= pile.share[q]]_vars
\* (pile) While there is something of nobody's for every take, a friend who moves nothing keeps exactly their share.
OthersTakesSpare == Rest /\ nMoves <= Loot /\ nLoads = 0 => \A g \in Friends \ (Movers \cup Twins) : fr[g].own + pile.share[g] = Own0
\* (pile) A take a load undoes is gone from every share. (For N = 0 and one move.)
ShareAfterLoad == Rest /\ hinv = 0 /\ (\A g \in Friends : fr[g].inv = 0) => \A g \in Friends : fr[g].own + pile.share[g] = Own0
\* (pile) What a friend's load undoes is paid by themselves, by who used it, or by whom they had given it back to.
Settles(g) == Pile /\ ~settled[g] /\ settled'[g]
Returned(g) == {g} \cup {x \in Players : pile'.owes[g][x] > pile.owes[g][x]}
LoadsSpareOthers ==
    [][\A g \in Friends : Settles(g) => \A y \in Players \ Returned(g) :
           pile'.share[y] < pile.share[y] => \E x \in Returned(g) : pile.owes[y][x] > 0]_vars
\* (pile) ... and nothing is written off while who used it has a share. (For one item kind and one undone put.)
UsersPay ==
    [][\A g \in Friends : Settles(g) /\ logged' > logged =>
           \A y \in Players \ {g} : pile'.share[y] > 0 => pile'.owes[y][g] <= 0]_vars

\* (pile) A friend's share grows only by what they put in: an item taken from another's share and put back is still that one's.
PutBackSpares == Rest /\ hinv = 0 /\ nLoads = 0 /\ Ground = 0 /\ (\A g \in Friends : fr[g].inv = 0) => \A g \in Friends \ Twins : fr[g].own + pile.share[g] = Own0

\* (access) One without access is sent nothing of what is in C: no contents, no change but their own.
Reveals(m, g) == \/ m.t = "contents"
                 \/ m.t = "chg" /\ m.p # g /\ m.d # 0
                 \/ m.t = "world" /\ \E k \in 1..Len(m.sq) : m.sq[k].p # g /\ m.sq[k].d # 0
NothingShown ==
    [][\A g \in Friends \ pile'.acc : \A k \in (Len(s2c[g]) + 1)..Len(s2c'[g]) : ~Reveals(s2c'[g][k], g)]_vars
\* (access) ... and puts in or takes out nothing.
NothingMoved ==
    [][\A g \in Friends \ pile.acc : \A i \in (Len(log) + 1)..Len(log') : ~(log'[i].p = g /\ log'[i].k \in {"", "merge"})]_vars
\* (access) What was theirs is out, as far as it was still there.
NoShareWithout == Rest => \A x \in Players \ pile.acc : (x = H \/ fr[x].conn = "in") => pile.share[x] = 0
\* (access) No move waits for ever for an answer that can't come: with nothing on its way, a game that is in and settled has none out.
AllAnswered ==
    (\A g \in Players : c2s[g] = << >> /\ s2c[g] = << >>) /\ nDrops = 0 =>
        \A g \in Friends : fr[g].conn = "in" /\ ~fr[g].settling => fr[g].flights = << >>

TypeOK ==
    /\ hc \in Nat /\ hinv \in Nat /\ held \in Int
    /\ \A g \in Friends : fr[g].inv \in Nat /\ fr[g].copy \in Nat /\ fr[g].own \in Nat
=============================================================================
