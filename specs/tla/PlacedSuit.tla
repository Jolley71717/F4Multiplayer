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
(* it. A frame no player calls theirs is the world's: ours follows the     *)
(* game that runs it, but only once the word that it is a suit has had     *)
(* time to come (SUIT_WORD_WAIT).                                          *)
(*                                                                         *)
(* Not modelled: loans (FrameLoan.tla), the takeover cooldown, more than   *)
(* one frame, the pieces themselves (Kit is the look: whose they are).     *)
(***************************************************************************)
EXTENDS Integers, Sequences, FiniteSets, TLC

CONSTANTS
    Games,       \* the games in the session
    Start,       \* Start \subseteq Games: those whose save holds the frame as their player's suit, away from home
    Waits,       \* TRUE: a state with no word of a suit moves ours only after the wait; FALSE: at once (as first written)
    MaxUses,     \* uses in all
    MaxMoves,    \* times a player parks their suit somewhere else
    MaxLoss      \* states that never arrive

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
    timeUp,    \* timeUp[g]: the wait for the word is over in g's game for this runner
    uses, moves, loss,
    movedBy    \* games whose own reference a friend's suit moved

vars == <<owner, book, at, touched, knows, word, copy, chan, states, told, timeUp, uses, moves, loss, movedBy>>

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
    /\ timeUp = [g \in Games |-> FALSE]
    /\ uses = 0 /\ moves = 0 /\ loss = 0
    /\ movedBy = {}

\* g's player gets into their own reference of it: theirs, and the server hands it to their game (kFrameUsed, live).
Use(g) ==
    /\ uses < MaxUses
    /\ uses' = uses + 1
    /\ book' = [book EXCEPT ![g] = TRUE]
    /\ touched' = [touched EXCEPT ![g] = TRUE]
    /\ IF owner = g
       THEN UNCHANGED <<owner, chan>>
       ELSE /\ owner' = g
            /\ chan' = ToAll(chan, [t |-> "owner", who |-> g])
    /\ UNCHANGED <<at, knows, word, copy, states, told, timeUp, moves, loss, movedBy>>

\* g's player leaves it at another spot of their world. The word that the suit is theirs goes out as they get in, so it is
\* there before they have walked anywhere and got out (a reliable message slower than that walk is not modelled).
Park(g, s) ==
    /\ moves < MaxMoves /\ book[g] /\ at[g] # s
    /\ (owner = g /\ knows[g] = g) => (told[g] /\ \A h \in Others(g) : [t |-> "suit", who |-> g] \notin {chan[h][i] : i \in 1..Len(chan[h])})
    /\ moves' = moves + 1
    /\ at' = [at EXCEPT ![g] = s]
    /\ UNCHANGED <<owner, book, touched, knows, word, copy, chan, states, told, timeUp, uses, loss, movedBy>>

\* The host's game may run any frame it has loaded, its player's or not (NpcSync's scan): the world's frame, shared.
Claim(g) ==
    /\ owner = Nobody
    /\ owner' = g
    /\ chan' = ToAll(chan, [t |-> "owner", who |-> g])
    /\ UNCHANGED <<book, at, touched, knows, word, copy, states, told, timeUp, uses, moves, loss, movedBy>>

\* The game that runs it says it is its player's suit (ParkedSuits::SendKits; the server drops it from anyone else).
Tell(g) ==
    /\ knows[g] = g /\ book[g] /\ ~told[g]
    /\ told' = [told EXCEPT ![g] = TRUE]
    /\ chan' = IF owner = g THEN ToOthers(chan, g, [t |-> "suit", who |-> g]) ELSE chan
    /\ UNCHANGED <<owner, book, at, touched, knows, word, copy, states, timeUp, uses, moves, loss, movedBy>>

\* ...and where it stands. The server passes a state on only from the one who runs it, after the owner's word is sent.
State(g) ==
    /\ knows[g] = g /\ owner = g
    /\ \E h \in Others(g) : [who |-> g, at |-> at[g]] \notin states[h]
    /\ states' = [h \in Games |-> IF h = g THEN states[h] ELSE {[who |-> g, at |-> at[g]]}]  \* a newer one replaces an older
    /\ UNCHANGED <<owner, book, at, touched, knows, word, copy, chan, told, timeUp, uses, moves, loss, movedBy>>

Hear(g) ==
    /\ chan[g] # <<>>
    /\ LET m == Head(chan[g]) IN
       /\ chan' = [chan EXCEPT ![g] = Tail(@)]
       /\ IF m.t = "owner"
          THEN /\ knows' = [knows EXCEPT ![g] = m.who]
               /\ told' = [told EXCEPT ![g] = IF m.who = g THEN FALSE ELSE @]
               /\ timeUp' = [timeUp EXCEPT ![g] = FALSE]
               /\ copy' = [copy EXCEPT ![g] = IF m.who = word[g] THEN @ ELSE -1]
               /\ UNCHANGED word
          ELSE /\ word' = [word EXCEPT ![g] = m.who]
               /\ copy' = [copy EXCEPT ![g] = IF m.who = word[g] THEN @ ELSE -1]
               /\ UNCHANGED <<knows, told, timeUp>>
    /\ UNCHANGED <<owner, book, at, touched, states, uses, moves, loss, movedBy>>

\* SUIT_WORD_WAIT is longer than the word takes: over only once the runner has told, or has nothing to tell, and it is heard.
WaitOver(g) ==
    /\ knows[g] \in Others(g) /\ ~timeUp[g] /\ chan[g] = <<>>
    /\ owner = knows[g] /\ knows[owner] = owner
    /\ told[owner] \/ ~book[owner]
    /\ timeUp' = [timeUp EXCEPT ![g] = TRUE]
    /\ UNCHANGED <<owner, book, at, touched, knows, word, copy, chan, states, told, uses, moves, loss, movedBy>>

\* ParkedSuits::TakesState, then FrameShare::Decide.
Apply(g) ==
    /\ \E s \in states[g] :
       /\ states' = [states EXCEPT ![g] = @ \ {s}]
       /\ IF s.who # knows[g]
          THEN UNCHANGED <<at, copy, movedBy>>  \* not from who runs it by our book: dropped
          ELSE IF word[g] = s.who
          THEN /\ copy' = [copy EXCEPT ![g] = s.at]
               /\ UNCHANGED <<at, movedBy>>
          ELSE IF book[g] \/ (Waits /\ ~timeUp[g])
          THEN UNCHANGED <<at, copy, movedBy>>
          ELSE /\ at' = [at EXCEPT ![g] = s.at]
               /\ movedBy' = IF at[g] # s.at /\ book[s.who] THEN movedBy \cup {g} ELSE movedBy
               /\ UNCHANGED copy
    /\ UNCHANGED <<owner, book, touched, knows, word, chan, told, timeUp, uses, moves, loss>>

Lose(g) ==
    /\ loss < MaxLoss /\ states[g] # {}
    /\ loss' = loss + 1
    /\ states' = [states EXCEPT ![g] = {}]
    /\ UNCHANGED <<owner, book, at, touched, knows, word, copy, chan, told, timeUp, uses, moves, movedBy>>

Next == \E g \in Games :
    \/ Use(g) \/ Claim(g) \/ Tell(g) \/ State(g) \/ Hear(g) \/ WaitOver(g) \/ Apply(g) \/ Lose(g)
    \/ \E s \in Spots : Park(g, s)

\* What must still happen once the players are done.
Net == \E g \in Games : Tell(g) \/ State(g) \/ Hear(g) \/ Apply(g)
Spec == Init /\ [][Next]_vars /\ \A g \in Games : WF_vars(Tell(g)) /\ WF_vars(State(g)) /\ WF_vars(Hear(g)) /\ SF_vars(Apply(g))

Hidden(g) == copy[g] # -1 /\ copy[g] = at[g] /\ ~touched[g]

TypeOK ==
    /\ owner \in Games \cup {Nobody}
    /\ at \in [Games -> Spots]
    /\ copy \in [Games -> Spots \cup {-1}]

\* A friend's suit never moves our reference, ours or not.
NeverMoved == movedBy = {}
\* Our player's suit is always drawn.
OwnSuitDrawn == \A g \in Games : book[g] => ~Hidden(g)
\* A frame not drawn has a copy in its place: nobody looks at an empty spot.
HiddenHasCopy == \A g \in Games : Hidden(g) => copy[g] = at[g] /\ word[g] # Nobody

\* In the end, whoever does not run it sees the suit of the one who does, where it stands.
Settled == \A g \in Games : (owner \in Games /\ g # owner /\ book[owner]) => copy[g] = at[owner]
EndsRight == <>[]Settled
=============================================================================
