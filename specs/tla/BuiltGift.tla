------------------------------ MODULE BuiltGift ------------------------------
(***************************************************************************)
(* A gift (a weapon or armor given by putting it in a container) in a      *)
(* container a player built, and the piece going while the gift is in it.  *)
(*                                                                          *)
(* The builder's game has the piece; each friend's game has a copy of it.   *)
(* The session names it by its key (builder and the builder's reference),  *)
(* so one gift lies in the piece and in every copy. A put is reported, the *)
(* server offers it back, the giver's game swaps its item for a copy and   *)
(* confirms (kPlaced): it lies there for everyone. A copy shows only while *)
(* a player's menu is open on the container; taking it is a claim the      *)
(* server answers (the first take wins). The builder scraps the piece (or  *)
(* stores it, or it is lost from their world): the server relays it and    *)
(* each friend's copy goes, its contents to the workbench.                 *)
(*                                                                          *)
(* Fixes (switches, as the code has them since the change that added gifts *)
(* in built containers):                                                    *)
(*   "loosen"    the server lays a gift whose container is gone loose      *)
(*               where it stood (DropStore::Loosen; giftsHolderGone and    *)
(*               laidDrops in Server.cpp), the same drop, Drops' from then *)
(*               on; without it the gift stays at a container nobody has.  *)
(*   "handover"  a game hearing that a gift it knew lies loose lets go of  *)
(*               it (GiftBook::Client::Placed), and keeps it only while    *)
(*               its own take of it waits for the answer (Gifts::Claiming, *)
(*               Session.cpp kDropPlaced); without it Gifts keeps the gift *)
(*               and Drops places a loose copy as well.                     *)
(*   "closeview" a game whose copy of the piece goes closes its view first *)
(*               (Gifts::ContainerGoing), so no copy of a gift goes to the *)
(*               workbench with the container's own contents.               *)
(*                                                                          *)
(* README.md maps the variables and actions to the code.                   *)
(***************************************************************************)
EXTENDS Naturals, Sequences, FiniteSets, TLC

CONSTANTS
    Players,   \* the games of the session (model values)
    Builder,   \* the player who built the container (in Players)
    Givers,    \* who may hold the one weapon at the start and put it in (a subset of Players)
    Scraps,    \* TRUE: the builder may scrap the piece (once)
    Fixes,     \* a subset of {"loosen", "handover", "closeview"}
    NoP        \* no player (a model value)

VARIABLES
    copyUp,    \* copyUp[g]: g's world has the piece (the builder's) or its copy of it (a friend's)
    view,      \* view[g]: g's menu is open on it
    copies,    \* copies[g]: g's copy of the gift shown in the open container (0 or 1)
    inChest,   \* inChest[g]: g's own item put in the container, not yet swapped for a copy (0 or 1)
    real,      \* real[g]: items g's player holds (inventory or workbench)
    gLying,    \* gLying[g]: Gifts in g's game knows the gift lies in the container (lying)
    gClaim,    \* gClaim[g]: Gifts' take of it waits for the answer (claims; held back from the inventory)
    dLoose,    \* dLoose[g]: Drops placed a loose copy of it in g's world
    dClaim,    \* dClaim[g]: Drops' take of the loose copy waits for the answer
    srvUp,     \* the server's book has the piece (WorkshopStore::HolderStands)
    book,      \* the server's drop: "none", "offer", "lying" (in the container), "loose", "taken"
    taker,     \* who took it (NoP: nobody)
    put,       \* the one put happened
    scrapped,  \* the builder scrapped the piece
    c2s, s2c   \* reliable, ordered links

vars == <<copyUp, view, copies, inChest, real, gLying, gClaim, dLoose, dClaim, srvUp, book, taker, put, scrapped, c2s, s2c>>

Friends == Players \ {Builder}

M(t) == [t |-> t, who |-> NoP]
MGone(p) == [t |-> "gone", who |-> p]   \* kDropGone naming the taker: the grant, to the taker

RECURSIVE SumP(_, _)
SumP(f, S) == IF S = {} THEN 0 ELSE LET p == CHOOSE p \in S : TRUE IN f[p] + SumP(f, S \ {p})

ToAll(msg)    == [q \in Players |-> Append(s2c[q], msg)]
ToOthers(g, msg) == [q \in Players |-> IF q = g THEN s2c[q] ELSE Append(s2c[q], msg)]

Init ==
    /\ copyUp = [g \in Players |-> TRUE]
    /\ view = [g \in Players |-> FALSE]
    /\ copies = [g \in Players |-> 0]
    /\ inChest = [g \in Players |-> 0]
    /\ \E w \in Givers : real = [g \in Players |-> IF g = w THEN 1 ELSE 0]  \* the one weapon, with one of the givers
    /\ gLying = [g \in Players |-> FALSE]
    /\ gClaim = [g \in Players |-> FALSE]
    /\ dLoose = [g \in Players |-> FALSE]
    /\ dClaim = [g \in Players |-> FALSE]
    /\ srvUp = TRUE
    /\ book = "none"
    /\ taker = NoP
    /\ put = FALSE
    /\ scrapped = FALSE
    /\ c2s = [g \in Players |-> << >>]
    /\ s2c = [g \in Players |-> << >>]

\* ---- the games ------------------------------------------------------------------------------------------------

\* Our player opens the container (GiftBook Open: the copies of the gifts lying in it but one our take waits for).
Open(g) ==
    /\ copyUp[g] /\ ~view[g]
    /\ view' = [view EXCEPT ![g] = TRUE]
    /\ copies' = [copies EXCEPT ![g] = IF gLying[g] /\ ~gClaim[g] THEN 1 ELSE 0]
    /\ UNCHANGED <<copyUp, inChest, real, gLying, gClaim, dLoose, dClaim, srvUp, book, taker, put, scrapped, c2s, s2c>>

\* ... and closes it: the copies leave the container (GiftBook Close).
Close(g) ==
    /\ view[g]
    /\ view' = [view EXCEPT ![g] = FALSE]
    /\ copies' = [copies EXCEPT ![g] = 0]
    /\ UNCHANGED <<copyUp, inChest, real, gLying, gClaim, dLoose, dClaim, srvUp, book, taker, put, scrapped, c2s, s2c>>

\* A giver puts the weapon in: reported (GiftBook NewGift; ItemOf names the container by the piece's key).
Put(g) ==
    /\ g \in Givers /\ ~put
    /\ view[g] /\ real[g] >= 1
    /\ put' = TRUE
    /\ real' = [real EXCEPT ![g] = @ - 1]
    /\ inChest' = [inChest EXCEPT ![g] = 1]
    /\ c2s' = [c2s EXCEPT ![g] = Append(@, M("report"))]
    /\ UNCHANGED <<copyUp, view, copies, gLying, gClaim, dLoose, dClaim, srvUp, book, taker, scrapped, s2c>>

\* Our player takes our copy of the gift: held back from the inventory, claimed (GiftBook Taken).
TakeCopy(g) ==
    /\ view[g] /\ copies[g] = 1
    /\ copies' = [copies EXCEPT ![g] = 0]
    /\ gClaim' = [gClaim EXCEPT ![g] = TRUE]
    /\ c2s' = [c2s EXCEPT ![g] = Append(@, M("take"))]
    /\ UNCHANGED <<copyUp, view, inChest, real, gLying, dLoose, dClaim, srvUp, book, taker, put, scrapped, s2c>>

\* Our player picks up the loose copy: held back, claimed (Drops).
PickLoose(g) ==
    /\ dLoose[g] /\ ~dClaim[g]
    /\ dLoose' = [dLoose EXCEPT ![g] = FALSE]
    /\ dClaim' = [dClaim EXCEPT ![g] = TRUE]
    /\ c2s' = [c2s EXCEPT ![g] = Append(@, M("take"))]
    /\ UNCHANGED <<copyUp, view, copies, inChest, real, gLying, gClaim, srvUp, book, taker, put, scrapped, s2c>>

\* A take whose answer hasn't come is asked again (CLAIM_RETRY; Drops' likewise): only the answer settles it.
RetryClaim(g) ==
    /\ gClaim[g] \/ dClaim[g]
    /\ c2s[g] = << >> /\ s2c[g] = << >>
    /\ c2s' = [c2s EXCEPT ![g] = Append(@, M("take"))]
    /\ UNCHANGED <<copyUp, view, copies, inChest, real, gLying, gClaim, dLoose, dClaim, srvUp, book, taker, put, scrapped, s2c>>

\* The builder scraps the piece (not from inside its menu): what it holds goes to the workbench (the engine's scrap),
\* and the scrap is reported. A store, or the piece lost from the builder's world, is the same to the gifts.
Scrap ==
    /\ Scraps /\ ~scrapped
    /\ copyUp[Builder] /\ ~view[Builder]
    /\ scrapped' = TRUE
    /\ copyUp' = [copyUp EXCEPT ![Builder] = FALSE]
    /\ real' = [real EXCEPT ![Builder] = @ + inChest[Builder] + copies[Builder]]
    /\ inChest' = [inChest EXCEPT ![Builder] = 0]
    /\ c2s' = [c2s EXCEPT ![Builder] = Append(@, M("scrap"))]
    /\ UNCHANGED <<view, copies, gLying, gClaim, dLoose, dClaim, srvUp, book, taker, put, s2c>>

\* The offer of our put (GiftBook Swap): the item still in the container becomes our copy of the gift (viewing) or
\* leaves it (not viewing), confirmed with kPlaced; gone (our player took it back, or the container went): kKept.
RecvOffer(g) ==
    /\ s2c[g] # << >> /\ Head(s2c[g]).t = "offer"
    /\ s2c' = [s2c EXCEPT ![g] = Tail(@)]
    /\ IF inChest[g] = 1 /\ copyUp[g]
          THEN /\ inChest' = [inChest EXCEPT ![g] = 0]
               /\ copies' = IF view[g] THEN [copies EXCEPT ![g] = 1] ELSE copies
               /\ gLying' = [gLying EXCEPT ![g] = TRUE]
               /\ c2s' = [c2s EXCEPT ![g] = Append(@, M("placed"))]
          ELSE /\ c2s' = [c2s EXCEPT ![g] = Append(@, M("kept"))]
               /\ UNCHANGED <<inChest, copies, gLying>>
    /\ UNCHANGED <<copyUp, view, real, gClaim, dLoose, dClaim, srvUp, book, taker, put, scrapped>>

\* The gift lies in the container (kDropPlaced with its holder): Gifts' (GiftBook Placed), shown if our menu is open.
RecvLie(g) ==
    /\ s2c[g] # << >> /\ Head(s2c[g]).t = "lie"
    /\ s2c' = [s2c EXCEPT ![g] = Tail(@)]
    /\ gLying' = [gLying EXCEPT ![g] = TRUE]
    /\ copies' = IF view[g] /\ ~gClaim[g] THEN [copies EXCEPT ![g] = 1] ELSE copies
    /\ UNCHANGED <<copyUp, view, inChest, real, gClaim, dLoose, dClaim, srvUp, book, taker, put, scrapped, c2s>>

\* The gift lies loose (kDropPlaced with no holder). With "handover", Gifts lets go of one it knew (its copy leaves
\* our view) and keeps it only while its take waits; Drops places the loose copy otherwise. Without it, Gifts ignores a
\* loose drop and Drops places it (Session.cpp kDropPlaced).
RecvLoose(g) ==
    /\ s2c[g] # << >> /\ Head(s2c[g]).t = "loose"
    /\ s2c' = [s2c EXCEPT ![g] = Tail(@)]
    /\ IF "handover" \in Fixes
          THEN /\ copies' = IF gLying[g] THEN [copies EXCEPT ![g] = 0] ELSE copies
               /\ gLying' = [gLying EXCEPT ![g] = FALSE]
               /\ dLoose' = IF gClaim[g] THEN dLoose ELSE [dLoose EXCEPT ![g] = TRUE]
          ELSE /\ dLoose' = [dLoose EXCEPT ![g] = TRUE]
               /\ UNCHANGED <<copies, gLying>>
    /\ UNCHANGED <<copyUp, view, inChest, real, gClaim, dClaim, srvUp, book, taker, put, scrapped, c2s>>

\* The drop is gone (kDropGone naming its taker): Gifts' if it knows it (GiftBook Gone: lying, claimed or shown), else
\* Drops'. A take of ours it names us the taker of is granted: the item held back is our player's.
RecvGone(g) ==
    /\ s2c[g] # << >> /\ Head(s2c[g]).t = "gone"
    /\ s2c' = [s2c EXCEPT ![g] = Tail(@)]
    /\ LET who == Head(s2c[g]).who IN
          IF gLying[g] \/ gClaim[g] \/ copies[g] > 0
             THEN /\ copies' = [copies EXCEPT ![g] = 0]
                  /\ gLying' = [gLying EXCEPT ![g] = FALSE]
                  /\ gClaim' = [gClaim EXCEPT ![g] = FALSE]
                  /\ real' = IF gClaim[g] /\ who = g THEN [real EXCEPT ![g] = @ + 1] ELSE real
                  /\ UNCHANGED <<dLoose, dClaim>>
             ELSE /\ dLoose' = [dLoose EXCEPT ![g] = FALSE]
                  /\ dClaim' = [dClaim EXCEPT ![g] = FALSE]
                  /\ real' = IF dClaim[g] /\ who = g THEN [real EXCEPT ![g] = @ + 1] ELSE real
                  /\ UNCHANGED <<copies, gLying, gClaim>>
    /\ UNCHANGED <<copyUp, view, inChest, srvUp, book, taker, put, scrapped, c2s>>

\* A friend hears of the scrap (WorkshopSync): with "closeview" our view closes first (Gifts::ContainerGoing); then our
\* copy of the piece goes, and what it holds goes to the workbench (removeallitems), a copy of a gift shown in it too.
RecvScrapped(g) ==
    /\ s2c[g] # << >> /\ Head(s2c[g]).t = "scrapped"
    /\ s2c' = [s2c EXCEPT ![g] = Tail(@)]
    /\ LET shown == IF "closeview" \in Fixes THEN 0 ELSE copies[g] IN
          real' = [real EXCEPT ![g] = @ + inChest[g] + shown]
    /\ copyUp' = [copyUp EXCEPT ![g] = FALSE]
    /\ view' = [view EXCEPT ![g] = FALSE]
    /\ copies' = [copies EXCEPT ![g] = 0]
    /\ inChest' = [inChest EXCEPT ![g] = 0]
    /\ UNCHANGED <<gLying, gClaim, dLoose, dClaim, srvUp, book, taker, put, scrapped, c2s>>

\* A refused report (kDropPlaced with no drop ID): the giver's game keeps the item where it is.
RecvRefused(g) ==
    /\ s2c[g] # << >> /\ Head(s2c[g]).t = "refused"
    /\ s2c' = [s2c EXCEPT ![g] = Tail(@)]
    /\ UNCHANGED <<copyUp, view, copies, inChest, real, gLying, gClaim, dLoose, dClaim, srvUp, book, taker, put, scrapped, c2s>>

\* ---- the server ---------------------------------------------------------------------------------------------

\* A report (handleReportDrop): kept as an offer to its giver while the piece stands in the book (HolderStands),
\* refused otherwise.
SrvReport(g) ==
    /\ c2s[g] # << >> /\ Head(c2s[g]).t = "report"
    /\ c2s' = [c2s EXCEPT ![g] = Tail(@)]
    /\ IF srvUp
          THEN /\ book' = "offer"
               /\ s2c' = [s2c EXCEPT ![g] = Append(@, M("offer"))]
          ELSE /\ s2c' = [s2c EXCEPT ![g] = Append(@, M("refused"))]
               /\ UNCHANGED book
    /\ UNCHANGED <<copyUp, view, copies, inChest, real, gLying, gClaim, dLoose, dClaim, srvUp, taker, put, scrapped>>

\* kPlaced (handleClaimDrop, Confirm): it lies in the container for everyone; with "loosen", loose if the piece went
\* while it was offered (laidDrops).
SrvPlaced(g) ==
    /\ c2s[g] # << >> /\ Head(c2s[g]).t = "placed"
    /\ c2s' = [c2s EXCEPT ![g] = Tail(@)]
    /\ IF book # "offer"
          THEN UNCHANGED <<book, s2c>>
          ELSE IF srvUp \/ "loosen" \notin Fixes
                  THEN /\ book' = "lying"
                       /\ s2c' = ToAll(M("lie"))
                  ELSE /\ book' = "loose"
                       /\ s2c' = ToAll(M("loose"))
    /\ UNCHANGED <<copyUp, view, copies, inChest, real, gLying, gClaim, dLoose, dClaim, srvUp, taker, put, scrapped>>

\* kKept: the offer never lay anywhere.
SrvKept(g) ==
    /\ c2s[g] # << >> /\ Head(c2s[g]).t = "kept"
    /\ c2s' = [c2s EXCEPT ![g] = Tail(@)]
    /\ book' = IF book = "offer" THEN "none" ELSE book
    /\ UNCHANGED <<copyUp, view, copies, inChest, real, gLying, gClaim, dLoose, dClaim, srvUp, taker, put, scrapped, s2c>>

\* kTake (DropStore::Take): the first take of a drop that lies (in a container or loose) wins, and everyone hears who
\* took it; any other take hears who has it.
SrvTake(g) ==
    /\ c2s[g] # << >> /\ Head(c2s[g]).t = "take"
    /\ c2s' = [c2s EXCEPT ![g] = Tail(@)]
    /\ IF book \in {"lying", "loose"}
          THEN /\ book' = "taken"
               /\ taker' = g
               /\ s2c' = ToAll(MGone(g))
          ELSE /\ s2c' = [s2c EXCEPT ![g] = Append(@, MGone(taker))]
               /\ UNCHANGED <<book, taker>>
    /\ UNCHANGED <<copyUp, view, copies, inChest, real, gLying, gClaim, dLoose, dClaim, srvUp, put, scrapped>>

\* The builder's scrap (handleWorkshopItem): relayed to the friends, the piece out of the book; with "loosen", a gift
\* lying in it falls loose where it stood (giftsHolderGone, DropStore::Loosen; an offer is left to its kPlaced).
SrvScrap(g) ==
    /\ c2s[g] # << >> /\ Head(c2s[g]).t = "scrap"
    /\ c2s' = [c2s EXCEPT ![g] = Tail(@)]
    /\ srvUp' = FALSE
    /\ LET relayed == ToOthers(g, M("scrapped")) IN
          IF book = "lying" /\ "loosen" \in Fixes
             THEN /\ book' = "loose"
                  /\ s2c' = [q \in Players |-> Append(relayed[q], M("loose"))]
             ELSE /\ s2c' = relayed
                  /\ UNCHANGED book
    /\ UNCHANGED <<copyUp, view, copies, inChest, real, gLying, gClaim, dLoose, dClaim, taker, put, scrapped>>

Next ==
    \/ Scrap
    \/ \E g \in Players :
          \/ Open(g) \/ Close(g) \/ Put(g) \/ TakeCopy(g) \/ PickLoose(g) \/ RetryClaim(g)
          \/ RecvOffer(g) \/ RecvLie(g) \/ RecvLoose(g) \/ RecvGone(g) \/ RecvScrapped(g) \/ RecvRefused(g)
          \/ SrvReport(g) \/ SrvPlaced(g) \/ SrvKept(g) \/ SrvTake(g) \/ SrvScrap(g)

Spec == Init /\ [][Next]_vars

Quiescent ==
    \A g \in Players : c2s[g] = << >> /\ s2c[g] = << >> /\ ~gClaim[g] /\ ~dClaim[g]

\* The weapon, counted once wherever it really is: in a player's inventory or workbench, in its giver's container
\* before the swap, or with the server (lying in the container or loose).
Units == SumP(real, Players) + SumP(inChest, Players) + (IF book \in {"lying", "loose"} THEN 1 ELSE 0)

\* At rest there is one weapon at most, and a drop that lies nowhere shows in no game (no copy in a container that
\* stands, no loose copy).
NoDupeAtRest ==
    Quiescent =>
        /\ Units <= 1
        /\ book \notin {"lying", "loose"} => \A g \in Players : copies[g] = 0 /\ ~dLoose[g] /\ ~(gLying[g] /\ copyUp[g])

\* ... and one at least, where a player can get it: a gift lies in a container that stands, a loose drop in every game.
NoLossAtRest ==
    Quiescent =>
        /\ Units >= 1
        /\ book = "lying" => srvUp
        /\ book = "loose" => \A g \in Players : dLoose[g]

TypeOK ==
    /\ book \in {"none", "offer", "lying", "loose", "taken"}
    /\ taker \in Players \cup {NoP}
    /\ \A g \in Players : copies[g] \in {0, 1} /\ inChest[g] \in {0, 1} /\ real[g] \in 0..3
=============================================================================
