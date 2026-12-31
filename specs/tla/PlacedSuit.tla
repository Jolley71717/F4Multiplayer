----------------------------- MODULE PlacedSuit -----------------------------
(***************************************************************************)
(* One power armor frame a plugin placed, which every game has its own     *)
(* reference of, and which any player may hold as their own suit           *)
(* (common/FrameUseBook.h, common/server/ServerNpcs.cpp's useFrames,       *)
(* src/game/ParkedSuits.cpp, src/game/FrameShare.h's Double,               *)
(* src/game/Spawns.cpp's PlacedSuit). The server keeps who used it last,   *)
(* and that player's game runs it. That game tells the others that the     *)
(* frame is its player's suit (the pieces' message, reliable) and where it *)
(* stands (states, which may come first, late or not at all). Everyone     *)
(* else shows a copy there and leaves their own reference alone. It is not *)
(* drawn only while such a copy stands on it and nobody there ever touched *)
(* it. No state of another game ever moves our own reference.              *)
(* A frame no player ever used, which the host's game saw an NPC walk off  *)
(* in, is nobody's suit: that game says where it stands (reliable, by the  *)
(* server, kept for a joiner), and the others' own untouched one goes      *)
(* there. A player's use, before or after, takes the word back for good.   *)
(*                                                                         *)
(* Not modelled: loans (FrameLoan.tla), the takeover cooldown, more than   *)
(* one frame, the pieces themselves (Kit is the look: whose they are).     *)
(***************************************************************************)
EXTENDS Integers, Sequences, FiniteSets, TLC

CONSTANTS
    Games,       \* the games in the session
    Start,       \* Start \subseteq Games: those whose save holds the frame as their player's suit, away from home
    Follows,     \* TRUE: ours follows a state whose frame we were not told is a suit (as first written); FALSE: it never moves
    MaxUses,     \* uses in all
    MaxMoves,    \* times a player parks their suit somewhere else
    MaxLoss,     \* states that never arrive
    Host,        \* whose world the NPCs' frames are
    MaxNpc       \* times an NPC walks off in the host's world's frame

Nobody == "nobody"
Home == 0
Spots == {Home, 1, 2}
None == [st |-> "none"]

VARIABLES
    owner,     \* the server: who runs the frame
    book,      \* book[g]: g's player calls it theirs
    at,        \* at[g]: where g's own reference stands
    touched,   \* touched[g]: g's player ever used it (its inventory changed, in the book)
    knows,     \* knows[g]: who g's game thinks runs the frame
    word,      \* word[g]: whose suit g was told it is
    copy,      \* copy[g]: where g's copy of the friend's suit stands, or -1
    chan,      \* chan[g]: reliable messages to g, in order
    states,    \* states[g]: states under way to g
    told,      \* told[g]: g told the others it is its player's suit since it runs it
    uses, moves, loss,
    movedBy,   \* games whose own reference another game's state moved
    used,      \* the server: a player ever used the frame, by its book or by a save's word
    npcWord,   \* the server: where an NPC left it, or -1
    left,      \* left[g]: where g was told an NPC left it and g's own has not gone yet, or -1
    saw,       \* the host's game saw an NPC in it
    npcs,      \* times that happened
    npcSpots,  \* the spots an NPC left it at
    wrong      \* games whose touched reference went where an NPC left theirs

vars == <<owner, book, at, touched, knows, word, copy, chan, states, told, uses, moves, loss, movedBy, used, npcWord, left, saw, npcs, npcSpots, wrong>>
npcVars == <<used, npcWord, left, saw, npcs, npcSpots, wrong>>

Others(g) == Games \ {g}
ToOthers(c, g, m) == [h \in Games |-> IF h = g THEN c[h] ELSE Append(c[h], m)]
ToAll(c, m) == [h \in Games |-> Append(c[h], m)]

Init ==
    /\ owner = Nobody
    /\ book = [g \in Games |-> g \in Start]
    /\ at \in {f \in [Games -> Spots] : \A g \in Games : (g \notin Start) => f[g] = Home}
    /\ touched = [g \in Games |-> g \in Start]
    /\ knows = [g \in Games |-> Nobody]
    /\ word = [g \in Games |-> Nobody]
    /\ copy = [g \in Games |-> -1]
    /\ chan = [g \in Games |-> <<>>]
    /\ states = [g \in Games |-> {}]
    /\ told = [g \in Games |-> FALSE]
    /\ uses = 0 /\ moves = 0 /\ loss = 0
    /\ movedBy = {}
    /\ used = (Start # {}) /\ npcWord = -1
    /\ left = [g \in Games |-> -1]
    /\ saw = FALSE /\ npcs = 0 /\ npcSpots = {} /\ wrong = {}

\* g's player gets into their own reference of it: theirs, and the server hands it to their game (kFrameUsed, live).
Use(g) ==
    /\ uses < MaxUses
    /\ uses' = uses + 1
    /\ book' = [book EXCEPT ![g] = TRUE]
    /\ touched' = [touched EXCEPT ![g] = TRUE]
    /\ used' = TRUE /\ npcWord' = -1
    /\ LET c == IF npcWord # -1 THEN ToAll(chan, [t |-> "over"]) ELSE chan IN
       IF owner = g
       THEN chan' = c /\ UNCHANGED owner
       ELSE /\ owner' = g
            /\ chan' = ToAll(c, [t |-> "owner", who |-> g])
    /\ UNCHANGED <<at, knows, word, copy, states, told, moves, loss, movedBy, left, saw, npcs, npcSpots, wrong>>

\* g's player leaves it at another spot of their world.
Park(g, s) ==
    /\ moves < MaxMoves /\ book[g] /\ at[g] # s
    /\ moves' = moves + 1
    /\ at' = [at EXCEPT ![g] = s]
    /\ UNCHANGED <<owner, book, touched, knows, word, copy, chan, states, told, uses, loss, movedBy, npcVars>>

\* The host's game may run any frame it has loaded, its player's or not (NpcSync's scan): the world's frame, shared.
Claim(g) ==
    /\ owner = Nobody
    /\ owner' = g
    /\ chan' = ToAll(chan, [t |-> "owner", who |-> g])
    /\ UNCHANGED <<book, at, touched, knows, word, copy, states, told, uses, moves, loss, movedBy, npcVars>>

\* The game that runs it says it is its player's suit (ParkedSuits::SendKits; the server drops it from anyone else).
Tell(g) ==
    /\ knows[g] = g /\ book[g] /\ ~told[g]
    /\ told' = [told EXCEPT ![g] = TRUE]
    /\ chan' = IF owner = g THEN ToOthers(chan, g, [t |-> "suit", who |-> g]) ELSE chan
    /\ UNCHANGED <<owner, book, at, touched, knows, word, copy, states, uses, moves, loss, movedBy, npcVars>>

\* ...and where it stands. The server passes a state on only from the one who runs it, after the owner's word is sent.
State(g) ==
    /\ knows[g] = g /\ owner = g
    /\ \E h \in Others(g) : [who |-> g, at |-> at[g]] \notin states[h]
    /\ states' = [h \in Games |-> IF h = g THEN states[h] ELSE {[who |-> g, at |-> at[g]]}]  \* a newer one replaces an older
    /\ UNCHANGED <<owner, book, at, touched, knows, word, copy, chan, told, uses, moves, loss, movedBy, npcVars>>

Hear(g) ==
    /\ chan[g] # <<>>
    /\ LET m == Head(chan[g]) IN
       /\ chan' = [chan EXCEPT ![g] = Tail(@)]
       /\ IF m.t = "owner"
          THEN /\ knows' = [knows EXCEPT ![g] = m.who]
               /\ told' = [told EXCEPT ![g] = IF m.who = g THEN FALSE ELSE @]
               /\ copy' = [copy EXCEPT ![g] = IF m.who = word[g] THEN @ ELSE -1]
               /\ UNCHANGED <<word, left>>
          ELSE IF m.t \in {"left", "over"}
          THEN /\ left' = [left EXCEPT ![g] = IF m.t = "left" THEN m.at ELSE -1]
               /\ UNCHANGED <<knows, told, copy, word>>
          ELSE /\ word' = [word EXCEPT ![g] = m.who]
               /\ copy' = [copy EXCEPT ![g] = IF m.who = word[g] THEN @ ELSE -1]
               /\ left' = [left EXCEPT ![g] = -1]
               /\ UNCHANGED <<knows, told>>
    /\ UNCHANGED <<owner, book, at, touched, states, uses, moves, loss, movedBy, used, npcWord, saw, npcs, npcSpots, wrong>>

\* ParkedSuits::TakesState, then nothing more.
Apply(g) ==
    /\ \E s \in states[g] :
       /\ states' = [states EXCEPT ![g] = @ \ {s}]
       /\ IF s.who # knows[g]
          THEN UNCHANGED <<at, copy, movedBy>>  \* not from who runs it by our book: dropped
          ELSE IF word[g] = s.who
          THEN /\ copy' = [copy EXCEPT ![g] = s.at]
               /\ UNCHANGED <<at, movedBy>>
          ELSE IF book[g] \/ ~Follows
          THEN UNCHANGED <<at, copy, movedBy>>
          ELSE /\ at' = [at EXCEPT ![g] = s.at]
               /\ movedBy' = IF at[g] # s.at THEN movedBy \cup {g} ELSE movedBy
               /\ UNCHANGED copy
    /\ UNCHANGED <<owner, book, touched, knows, word, chan, told, uses, moves, loss, npcVars>>

Lose(g) ==
    /\ loss < MaxLoss /\ states[g] # {}
    /\ loss' = loss + 1
    /\ states' = [states EXCEPT ![g] = {}]
    /\ UNCHANGED <<owner, book, at, touched, knows, word, copy, chan, told, uses, moves, movedBy, npcVars>>

\* An NPC of the host's world walks off in the frame and leaves it at s.
NpcWalk(s) ==
    /\ npcs < MaxNpc /\ ~book[Host] /\ at[Host] # s
    /\ npcs' = npcs + 1 /\ saw' = TRUE
    /\ npcSpots' = npcSpots \cup {s}
    /\ at' = [at EXCEPT ![Host] = s]
    /\ UNCHANGED <<owner, book, touched, knows, word, copy, chan, states, told, uses, moves, loss, movedBy, used, npcWord, left, wrong>>

\* ParkedSuits::SendLeft, and the server's handleFrameKit: dropped once a player ever used the frame.
NpcSay ==
    /\ saw /\ knows[Host] = Host /\ owner = Host /\ ~book[Host] /\ ~used /\ npcWord # at[Host]
    /\ npcWord' = at[Host]
    /\ chan' = ToOthers(chan, Host, [t |-> "left", at |-> at[Host]])
    /\ UNCHANGED <<owner, book, at, touched, knows, word, copy, states, told, uses, moves, loss, movedBy, used, left, saw, npcs, npcSpots, wrong>>

\* ParkedSuits::FollowLeft: at any time after the word, only while ours is untouched.
Follow(g) ==
    /\ left[g] # -1 /\ g # Host /\ ~touched[g] /\ ~book[g]
    /\ at' = [at EXCEPT ![g] = left[g]]
    /\ wrong' = IF touched[g] THEN wrong \cup {g} ELSE wrong
    /\ left' = [left EXCEPT ![g] = -1]
    /\ UNCHANGED <<owner, book, touched, knows, word, copy, chan, states, told, uses, moves, loss, movedBy, used, npcWord, saw, npcs, npcSpots>>

Next == NpcSay \/ (\E s \in Spots : NpcWalk(s)) \/ \E g \in Games :
    \/ Use(g) \/ Claim(g) \/ Tell(g) \/ State(g) \/ Hear(g) \/ Apply(g) \/ Lose(g) \/ Follow(g)
    \/ \E s \in Spots : Park(g, s)

\* What must still happen once the players are done has weak fairness.
Spec == Init /\ [][Next]_vars /\ WF_vars(NpcSay) /\ (\A g \in Games : WF_vars(Follow(g))) /\ \A g \in Games : WF_vars(Tell(g)) /\ WF_vars(State(g)) /\ WF_vars(Hear(g)) /\ SF_vars(Apply(g))

Hidden(g) == copy[g] # -1 /\ copy[g] = at[g] /\ ~touched[g]

TypeOK ==
    /\ owner \in Games \cup {Nobody}
    /\ at \in [Games -> Spots]
    /\ copy \in [Games -> Spots \cup {-1}]

\* Our own reference, touched here or not, never moves by a friend's state alone.
NeverMoved == movedBy = {}
\* A player's suit never moves by an NPC's word either: neither one a player here touched, nor ours to where a player left theirs.
SuitNeverMoved == /\ wrong = {}
                  /\ \A g \in Games \ {Host} : ~touched[g] => at[g] \in {Home} \cup npcSpots
\* Our player's suit is always drawn.
OwnSuitDrawn == \A g \in Games : book[g] => ~Hidden(g)
\* A frame not drawn has a copy in its place: nobody looks at an empty spot.
HiddenHasCopy == \A g \in Games : Hidden(g) => copy[g] = at[g] /\ word[g] # Nobody

\* In the end, whoever does not run it sees the suit of the one who does, where it stands.
Settled == \A g \in Games : (owner \in Games /\ g # owner /\ book[owner]) => copy[g] = at[owner]
EndsRight == <>[]Settled
\* ... and where an NPC left a frame nobody ever used, everyone's stands.
NpcEndsRight == <>[]((saw /\ ~used /\ owner = Host) => \A g \in Games : at[g] = at[Host])
=============================================================================
