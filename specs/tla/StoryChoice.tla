---------------------------- MODULE StoryChoice ----------------------------
(***************************************************************************)
(* Two players choose against each other at the same moment (QuestSync).    *)
(*                                                                          *)
(* One quest with two stages that shut each other out (this side, or that   *)
(* one): Low and High, by their numbers. In one game the talk or the button *)
(* that sets the one is gone once the other is set. Between games nothing   *)
(* says so: each reports the stage its own player set, the server keeps and *)
(* relays every stage (common/server/ServerQuests.cpp, handleQuestStage),   *)
(* and a game takes a friend's stage unless the quest is at or past its     *)
(* number here (src/game/QuestSync.cpp, IsSettled) or is over here          *)
(* (StageLog::Finished). QuestStage.tla has only stages done in a row.      *)
(*                                                                          *)
(* What must hold: at rest every game has the same one of the two           *)
(* (SameChoiceAtRest).                                                      *)
(*                                                                          *)
(* As the code is (Rule = "none") it does not. The shortest run, 9 steps    *)
(* with nobody joining (StoryChoice_Today.cfg):                             *)
(*   1-2.  Player 1 sets Low and player 2 sets High, neither having heard   *)
(*         of the other's. Each one's script runs in their own game.        *)
(*   3-4.  Both games report their stage.                                   *)
(*   5-6.  The server keeps both and passes each on to the others.          *)
(*   7-9.  The games hear them. Player 2's stands at High and drops Low as  *)
(*         passed: it has High alone. Player 1's stands at Low, takes High  *)
(*         for the next step and sets it: both scripts have run there.      *)
(* Where the scripts end the quest (Ends, StoryChoice_TodayEnds.cfg), each  *)
(* game drops the friend's: one has Low, the other High, for good.          *)
(*                                                                          *)
(* The rules tried here (Rule), none of them in the code:                   *)
(*   "refuse"    the server keeps the first of the two and drops the other. *)
(*               Not enough: the refused player's game keeps its own.       *)
(*   "takeback"  "refuse", and a game that has the other one of the two     *)
(*               gives it up for the one the server sends, whatever their   *)
(*               numbers, even where the quest is over. Every game ends     *)
(*               with the same one.                                         *)
(*   "ask"       a game asks before it sets one of the two: the server says *)
(*               yes to the first, and the others get the first one's.      *)
(*               Every game ends with the same one, and only its script ran.*)
(*                                                                          *)
(* What "takeback" cannot do: the refused player's script HAS run           *)
(* (OneScriptAtRest fails, StoryChoice_TakeBackScripts.cfg). The mod could  *)
(* unmark the stage, show the objectives again and write a faction's        *)
(* relations back. It can't take back safely: other quests the script       *)
(* started, stopped, failed or completed, with their own scripts; people it *)
(* killed or who were killed in the fight it began; items, caps and XP      *)
(* given or taken, and spent since; achievements; a scene already seen; a   *)
(* save made in between. So for a choice of that kind only "ask" makes the  *)
(* games the same; "takeback" makes them agree on the stage.                *)
(* What "ask" costs isn't modelled: the script waits for the server's       *)
(* answer, and somebody must decide what happens if none comes.             *)
(*                                                                          *)
(* Left out: failing links, loads and saves; a joiner whose own save has    *)
(* made the choice before (its progress stays its own today, finding 3 of   *)
(* QuestStage); stages between or after the two; the holds that keep a      *)
(* friend's stage waiting (a fight, a talk), which only make the moment     *)
(* longer: the two needn't be set in the same second, only before the       *)
(* other's stage is set here.                                               *)
(***************************************************************************)
EXTENDS Naturals, Sequences, FiniteSets, TLC

CONSTANTS
    Players,  \* the games of the session (model values)
    Joiners,  \* those that join late, with a save from before the choice
    Rule,     \* "none" (the code), "refuse", "takeback" or "ask"
    Ends      \* TRUE: either stage's script ends the quest, so nothing more is set in that game

Low  == 1
High == 2
Choices == {Low, High}
None == 0

VARIABLES
    done,     \* done[g]: which of the two are done in g's quest
    ran,      \* ran[g]: whose scripts ran in g's world (never taken back)
    unsaid,   \* unsaid[g]: the stage g's own player set, not yet reported ("ask": not yet asked for)
    asking,   \* asking[g]: g's player wants a stage and the server hasn't answered ("ask" only)
    waiting,  \* waiting[g]: friends' stages queued to set here (StageLog::Queue)
    inS,      \* inS[g]: g is in the session
    list,     \* the session's stages, as the server keeps them
    c2s, s2c  \* reliable links, in order; one player's against another's in any order

vars == <<done, ran, unsaid, asking, waiting, inS, list, c2s, s2c>>

Msg(t, S) == [t |-> t, S |-> S]
MaxOf(S) == IF S = {} THEN None ELSE CHOOSE x \in S : \A y \in S : y <= x
MinOf(S) == CHOOSE x \in S : \A y \in S : x <= y

Over(g) == Ends /\ done[g] # {}
\* Whether g has no use for a friend's stage: passed by number, done, or the quest is over. With "takeback" only once done.
Settled(g, s) == IF Rule = "takeback" THEN s \in done[g] ELSE s <= MaxOf(done[g]) \/ Over(g)

Init ==
    /\ done = [g \in Players |-> {}]
    /\ ran = [g \in Players |-> {}]
    /\ unsaid = [g \in Players |-> None]
    /\ asking = [g \in Players |-> FALSE]
    /\ waiting = [g \in Players |-> {}]
    /\ inS = [g \in Players |-> g \notin Joiners]
    /\ list = {}
    /\ c2s = [g \in Players |-> << >>]
    /\ s2c = [g \in Players |-> << >>]

\* The player chooses, their game having neither of the two. A friend's may be on its way or waiting here.
Choose(g, s) ==
    /\ inS[g] /\ done[g] = {} /\ ~asking[g]
    /\ unsaid' = [unsaid EXCEPT ![g] = s]
    /\ IF Rule = "ask"
          THEN asking' = [asking EXCEPT ![g] = TRUE] /\ UNCHANGED <<done, ran>>
          ELSE /\ done' = [done EXCEPT ![g] = {s}]
               /\ ran' = [ran EXCEPT ![g] = @ \cup {s}]
               /\ UNCHANGED asking
    /\ UNCHANGED <<waiting, inS, list, c2s, s2c>>

\* The poll sees it and the report goes out (or the question).
Report(g) ==
    /\ unsaid[g] # None
    /\ c2s' = [c2s EXCEPT ![g] = Append(@, Msg("report", {unsaid[g]}))]
    /\ unsaid' = [unsaid EXCEPT ![g] = None]
    /\ UNCHANGED <<done, ran, asking, waiting, inS, list, s2c>>

\* The server: a stage it has is dropped, a new one kept and told to the others. With a rule, only the first of the two;
\* with "ask" the asker hears of it too, as the yes.
Server(g) ==
    /\ c2s[g] # << >>
    /\ c2s' = [c2s EXCEPT ![g] = Tail(@)]
    /\ LET S == Head(c2s[g]).S
       IN IF S \subseteq list \/ (Rule # "none" /\ list # {})
             THEN UNCHANGED <<list, s2c>>
             ELSE /\ list' = list \cup S
                  /\ s2c' = [q \in Players |-> IF inS[q] /\ (q # g \/ Rule = "ask") THEN Append(s2c[q], Msg("stage", S)) ELSE s2c[q]]
    /\ UNCHANGED <<done, ran, unsaid, asking, waiting, inS>>

\* A late player: the session's list comes with the welcome.
Join(g) ==
    /\ ~inS[g]
    /\ inS' = [inS EXCEPT ![g] = TRUE]
    /\ s2c' = [s2c EXCEPT ![g] = Append(@, Msg("world", list))]
    /\ UNCHANGED <<done, ran, unsaid, asking, waiting, list, c2s>>

\* A friend's stage, or the list: queued unless settled here (QuestSync's Queue).
Hear(g) ==
    /\ s2c[g] # << >>
    /\ s2c' = [s2c EXCEPT ![g] = Tail(@)]
    /\ waiting' = [waiting EXCEPT ![g] = @ \cup {s \in Head(s2c[g]).S : ~Settled(g, s)}]
    /\ UNCHANGED <<done, ran, unsaid, asking, inS, list, c2s>>

\* The queue's poll: the lowest waiting stage is set with its script, or dropped if it is settled by now. "takeback": the
\* other one is unmarked, its script having run. "ask": what the player wanted is answered by it, their own or a friend's.
SetNext(g) ==
    /\ waiting[g] # {}
    /\ LET s == MinOf(waiting[g])
       IN /\ waiting' = [waiting EXCEPT ![g] = @ \ {s}]
          /\ IF Settled(g, s)
                THEN UNCHANGED <<done, ran, asking, unsaid>>
                ELSE /\ done' = [done EXCEPT ![g] = IF Rule = "takeback" THEN {s} ELSE @ \cup {s}]
                     /\ ran' = [ran EXCEPT ![g] = @ \cup {s}]
                     /\ asking' = [asking EXCEPT ![g] = FALSE]
                     /\ unsaid' = [unsaid EXCEPT ![g] = IF Rule = "ask" THEN None ELSE @]
    /\ UNCHANGED <<inS, list, c2s, s2c>>

Next ==
    \E g \in Players :
        \/ \E s \in Choices : Choose(g, s)
        \/ Report(g) \/ Server(g) \/ Join(g) \/ Hear(g) \/ SetNext(g)

Spec == Init /\ [][Next]_vars

-----------------------------------------------------------------------------
TypeOK ==
    /\ \A g \in Players : done[g] \subseteq Choices /\ ran[g] \subseteq Choices /\ waiting[g] \subseteq Choices /\ done[g] \subseteq ran[g]
    /\ \A g \in Players : unsaid[g] \in Choices \cup {None}
    /\ list \subseteq Choices

\* Nothing on its way, waiting or unsaid.
AtRest == \A g \in Players : c2s[g] = << >> /\ s2c[g] = << >> /\ waiting[g] = {} /\ unsaid[g] = None

InSession == {g \in Players : inS[g]}

\* The goal: once somebody has chosen, every game in the session has the same one of the two, and only that one.
SameChoiceAtRest ==
    (AtRest /\ \E g \in Players : ran[g] # {} \/ asking[g]) => \E c \in Choices : \A g \in InSession : done[g] = {c}

\* The other one's script ran in no game.
OneScriptAtRest == AtRest => \A g \in InSession : ran[g] = done[g]
=============================================================================
