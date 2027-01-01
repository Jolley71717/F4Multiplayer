--------------------------- MODULE TerminalSwitch ---------------------------
(***************************************************************************)
(* Something a terminal's own script switches on, with no quest stage for  *)
(* anybody to hear of: a load elevator's call buttons                      *)
(* (src/game/LoadElevators.h). The script runs in the game of the player   *)
(* at the terminal. It switches on every button of the place and sets a    *)
(* global, after which that game's terminal no longer offers the switch.   *)
(* That game tells the server once that the place is on. The server keeps  *)
(* the word, passes it on and gives it to whoever joins. Each other game   *)
(* then has its own buttons' script switch them on, as they load.          *)
(*                                                                         *)
(* Switching off again is never told. Messages are reliable until a link   *)
(* fails, and one word is all there is to say, so the order of them does   *)
(* not matter.                                                             *)
(*                                                                         *)
(* Not modelled: how near a player stands, the enabler at the surveillance *)
(* center (enabled as soon as the word is heard), saves loaded, a call     *)
(* that does nothing and is made again.                                    *)
(***************************************************************************)
EXTENDS Integers, FiniteSets

CONSTANTS
    Games,       \* the players' games
    Host,        \* the one the session is held in: it never leaves
    Buttons,     \* the place's buttons
    Before,      \* games whose player used the terminal before the session
    Shared,      \* TRUE: the place is shared; FALSE: each game keeps to itself, as before LoadElevators.h
    TellsOld,    \* TRUE: one already on is told as the game comes in; FALSE: only a use in the session is
    Settles,     \* TRUE: a button is left alone until its first load has run
    GlobalLast,  \* TRUE: the global is set once every button is on; FALSE: with the first word
    MaxLeaves,   \* times a friend leaves or loses the link
    MaxOffs      \* times a player switches it off at the terminal

VARIABLES
    on,       \* on[g][b]: the button's script has it on
    looks,    \* looks[g][b]: it looks on (its lamp and the floor display)
    cell,     \* cell[g][b]: "away", "loading" (its first load runs) or "here"
    seen,     \* seen[g][b]: its first load has run
    global,   \* global[g]: the terminal no longer offers the switch
    in,       \* in[g]: in the session
    wanted,   \* wanted[g]: g knows that the session has it on
    worked,   \* worked[g][b]: g saw the button on in this session
    used,     \* used[g]: used in this session and not told yet
    offBy,    \* offBy[g]: g's player switched it off
    up, down, \* the word under way to the server from g, and to g
    server,   \* the server has the word
    leaves, offs

vars == <<on, looks, cell, seen, global, in, wanted, worked, used, offBy, up, down, server, leaves, offs>>

All(v) == [g \in Games |-> v]
Each(v) == [b \in Buttons |-> v]

TypeOK ==
    /\ on \in [Games -> [Buttons -> BOOLEAN]] /\ looks \in [Games -> [Buttons -> BOOLEAN]]
    /\ cell \in [Games -> [Buttons -> {"away", "loading", "here"}]]
    /\ seen \in [Games -> [Buttons -> BOOLEAN]] /\ worked \in [Games -> [Buttons -> BOOLEAN]]
    /\ global \in [Games -> BOOLEAN] /\ in \in [Games -> BOOLEAN] /\ wanted \in [Games -> BOOLEAN]
    /\ used \in [Games -> BOOLEAN] /\ offBy \in [Games -> BOOLEAN]
    /\ up \in [Games -> BOOLEAN] /\ down \in [Games -> BOOLEAN] /\ server \in BOOLEAN
    /\ leaves \in 0..MaxLeaves /\ offs \in 0..MaxOffs

Init ==
    /\ on = [g \in Games |-> Each(g \in Before)]
    /\ looks = [g \in Games |-> Each(TRUE)]  \* the model's own look, until its first load plays the off one
    /\ cell = All(Each("away"))
    /\ seen = [g \in Games |-> Each(g \in Before)]
    /\ global = [g \in Games |-> g \in Before]
    /\ in = [g \in Games |-> g = Host]
    /\ wanted = All(FALSE) /\ worked = All(Each(FALSE)) /\ used = All(FALSE) /\ offBy = All(FALSE)
    /\ up = All(FALSE) /\ down = All(FALSE) /\ server = FALSE
    /\ leaves = 0 /\ offs = 0

\* The player goes near a button or away from it. Its first load (the script's OnLoad) reads whether it is off, waits
\* for the floor display, and then plays the off look.
Load(g, b) ==
    /\ cell[g][b] = "away"
    /\ cell' = [cell EXCEPT ![g][b] = IF seen[g][b] \/ on[g][b] THEN "here" ELSE "loading"]
    /\ seen' = [seen EXCEPT ![g][b] = @ \/ on[g][b]]
    /\ UNCHANGED <<on, looks, global, in, wanted, worked, used, offBy, up, down, server, leaves, offs>>

Loaded(g, b) ==
    /\ cell[g][b] = "loading"
    /\ cell' = [cell EXCEPT ![g][b] = "here"]
    /\ seen' = [seen EXCEPT ![g][b] = TRUE]
    /\ looks' = [looks EXCEPT ![g][b] = FALSE]
    /\ UNCHANGED <<on, global, in, wanted, worked, used, offBy, up, down, server, leaves, offs>>

Unload(g, b) ==
    /\ cell[g][b] = "here"
    /\ cell' = [cell EXCEPT ![g][b] = "away"]
    /\ UNCHANGED <<on, looks, seen, global, in, wanted, worked, used, offBy, up, down, server, leaves, offs>>

NoneLoading(g) == \A b \in Buttons : cell[g][b] # "loading"

\* The terminal's own script, in or out of a session.
UseTerminal(g) ==
    /\ ~global[g] /\ NoneLoading(g)
    /\ on' = [on EXCEPT ![g] = Each(TRUE)]
    /\ looks' = [looks EXCEPT ![g] = Each(TRUE)]
    /\ global' = [global EXCEPT ![g] = TRUE]
    /\ used' = [used EXCEPT ![g] = in[g]]
    /\ offBy' = [offBy EXCEPT ![g] = FALSE]
    /\ UNCHANGED <<cell, seen, in, wanted, worked, up, down, server, leaves, offs>>

\* Greenetech's terminal offers this as well. By hand, so the twice-a-second look has seen it on before.
SwitchOff(g) ==
    /\ global[g] /\ NoneLoading(g) /\ offs < MaxOffs
    /\ in[g] => \A b \in Buttons : worked[g][b]
    /\ on' = [on EXCEPT ![g] = Each(FALSE)]
    /\ looks' = [looks EXCEPT ![g] = Each(FALSE)]
    /\ global' = [global EXCEPT ![g] = FALSE]
    /\ offBy' = [offBy EXCEPT ![g] = TRUE]
    /\ offs' = offs + 1
    /\ UNCHANGED <<cell, seen, in, wanted, worked, used, up, down, server, leaves>>

\* Place::See, as WorldSync acts on it.
AnyOn(g) == \E b \in Buttons : on[g][b]
Says(g) == AnyOn(g) /\ ~wanted[g] /\ (TellsOld \/ used[g])
Calls(g) ==
    IF ~(wanted[g] \/ Says(g)) THEN {}
    ELSE {b \in Buttons : /\ cell[g][b] = "here" \/ (~Settles /\ cell[g][b] = "loading")
                          /\ ~on[g][b] /\ ~worked[g][b]}
SetsGlobal(g) ==
    /\ wanted[g] \/ Says(g)
    /\ ~global[g] /\ ~offBy[g]
    /\ GlobalLast => \A b \in Buttons : on[g][b]
NewlySeen(g) == \E b \in Buttons : on[g][b] /\ ~worked[g][b]

LookActs(g) == Shared /\ in[g] /\ (Says(g) \/ Calls(g) # {} \/ SetsGlobal(g) \/ NewlySeen(g))

Look(g) ==
    /\ LookActs(g)
    /\ up' = [up EXCEPT ![g] = @ \/ Says(g)]
    /\ wanted' = [wanted EXCEPT ![g] = @ \/ Says(g)]
    /\ used' = [used EXCEPT ![g] = @ /\ ~Says(g)]
    /\ worked' = [worked EXCEPT ![g] = [b \in Buttons |-> @[b] \/ on[g][b]]]
    /\ on' = [on EXCEPT ![g] = [b \in Buttons |-> @[b] \/ b \in Calls(g)]]
    /\ looks' = [looks EXCEPT ![g] = [b \in Buttons |-> @[b] \/ b \in Calls(g)]]
    /\ global' = [global EXCEPT ![g] = @ \/ SetsGlobal(g)]
    /\ UNCHANGED <<cell, seen, in, offBy, down, server, leaves, offs>>

ServerHears(g) ==
    /\ up[g]
    /\ up' = [up EXCEPT ![g] = FALSE]
    /\ server' = TRUE
    /\ down' = IF server THEN down ELSE [h \in Games |-> down[h] \/ (in[h] /\ h # g)]
    /\ UNCHANGED <<on, looks, cell, seen, global, in, wanted, worked, used, offBy, leaves, offs>>

Hears(g) ==
    /\ down[g]
    /\ down' = [down EXCEPT ![g] = FALSE]
    /\ wanted' = [wanted EXCEPT ![g] = TRUE]
    /\ UNCHANGED <<on, looks, cell, seen, global, in, worked, used, offBy, up, server, leaves, offs>>

\* A welcome, the first or after a lost link: the server's world state, and Place::OnWelcome.
Join(g) ==
    /\ ~in[g]
    /\ in' = [in EXCEPT ![g] = TRUE]
    /\ down' = [down EXCEPT ![g] = server]
    /\ wanted' = [wanted EXCEPT ![g] = FALSE]
    /\ worked' = [worked EXCEPT ![g] = Each(FALSE)]
    /\ UNCHANGED <<on, looks, cell, seen, global, used, offBy, up, server, leaves, offs>>

Leave(g) ==
    /\ in[g] /\ g # Host /\ leaves < MaxLeaves
    /\ leaves' = leaves + 1
    /\ in' = [in EXCEPT ![g] = FALSE]
    /\ up' = [up EXCEPT ![g] = FALSE]
    /\ down' = [down EXCEPT ![g] = FALSE]
    /\ used' = [used EXCEPT ![g] = FALSE]
    /\ UNCHANGED <<on, looks, cell, seen, global, wanted, worked, offBy, server, offs>>

Next ==
    \E g \in Games :
        \/ UseTerminal(g) \/ SwitchOff(g) \/ Look(g) \/ ServerHears(g) \/ Hears(g) \/ Join(g) \/ Leave(g)
        \/ \E b \in Buttons : Load(g, b) \/ Loaded(g, b) \/ Unload(g, b)

Spec == Init /\ [][Next]_vars

-----------------------------------------------------------------------------
\* Everyone is in, every message has arrived and no game's look has anything left to do.
AtRest ==
    /\ \A g \in Games : in[g] /\ ~up[g] /\ ~down[g] /\ ~LookActs(g)

\* Once it works for one player in the session, a button anybody stands at works for them too, unless they switched it
\* off themselves.
WorksAtRest ==
    (AtRest /\ \E g \in Games : AnyOn(g)) =>
        \A g \in Games, b \in Buttons : cell[g][b] = "here" => (on[g][b] \/ offBy[g])

\* A button that works looks as if it does.
LooksRight ==
    \A g \in Games, b \in Buttons : (cell[g][b] = "here" /\ on[g][b]) => looks[g][b]

\* A player on their own again can always have it on: a dead button never goes with a terminal that no longer offers
\* the switch.
NeverStranded ==
    \A g \in Games : (~in[g] /\ \E b \in Buttons : ~on[g][b]) => ~global[g]
=============================================================================
