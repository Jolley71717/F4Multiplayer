------------------------------ MODULE NpcLoan ------------------------------
(***************************************************************************)
(* An NPC one game made at runtime (a spawn: an ambush's raider), lent to  *)
(* a friend's game while a calming perk of that friend's is on it.         *)
(*                                                                         *)
(* A spawn is run by the game that made it, its maker, for good. A calm    *)
(* works only in the game that runs the NPC, so a friend's is lost on one. *)
(* The plan: the friend's game asks for it as its perk's effect begins and *)
(* gives it back as the effect ends. The maker stays the maker (the spawn  *)
(* lives and ends with it); only who runs it changes.                      *)
(*                                                                         *)
(* One NPC, the maker and its friends, a server, and ordered channels.     *)
(* What each constant turns on is a rule the code has to have; the configs *)
(* with one of them off show what goes wrong without it.                   *)
(*                                                                         *)
(* Not here: what lies on the corpse (KillLoot.tla), movement, and a save  *)
(* at the maker (the game stands still for it, and nobody is told).        *)
(***************************************************************************)
EXTENDS Naturals, Sequences, FiniteSets, TLC

CONSTANTS
  Maker, Friends, Nobody,
  MakerKnowsLoan,  \* the maker's game takes another player as runner for a loan, not for a refusal of its own share
  GivesBack,       \* a game told it runs the NPC with no effect of its own on it gives it back
  AsksAgain,       \* a game whose effect is on the NPC asks again when it is back with its maker
  KeepsDeath,      \* the maker's game remembers the death of an NPC that is unloaded there
  LoadEndsLoan,    \* the maker's game says at a load that its spawns are over, a lent one too
  GrantedFirst,    \* and takes it for a loan only once its share was granted (not needed here: README.md, "NpcLoan")
  MaxPress, MaxUnload, MaxLoad, MaxLeave

Players == {Maker} \cup Friends
Symmetry == Permutations(Friends)

VARIABLES
  up, toS, toC,                    \* who is here; the channels to and from the server
  spawn, runner, away, deaths,     \* the server's: is it held, who runs it, is it unloaded at its maker, deaths taken
  sees, eff, dead,                 \* each game's: who runs it, is an effect of our player's on it, is it dead here
  here, shared, twice,             \* the maker's: is it loaded, does our book hold it as shared, was it shared a second time beside the first
  presses, unloads, loads, leaves,
  refused,                         \* the maker's: it was refused, or let go of it, since its last share
  reloaded                         \* whether the maker loaded: "no", "with" the NPC in the loaded world, or "without" (a save from before it was made)

server  == <<spawn, runner, away, deaths>>
games   == <<sees, eff, dead, here, shared, twice>>
budgets == <<presses, unloads, loads, leaves>>
vars    == <<up, toS, toC, server, games, budgets, refused, reloaded>>

State(s, r) == [t |-> "state", spawn |-> s, runner |-> r]
Msg(k)      == [t |-> k, spawn |-> FALSE, runner |-> Nobody]

Init ==
  /\ up = [p \in Players |-> TRUE]
  /\ toS = [p \in Players |-> <<>>] /\ toC = [p \in Players |-> <<>>]
  /\ spawn = TRUE /\ runner = Maker /\ away = FALSE /\ deaths = 0
  /\ sees = [p \in Players |-> Maker] /\ eff = [p \in Players |-> FALSE] /\ dead = [p \in Players |-> FALSE]
  /\ here = TRUE /\ shared = TRUE /\ twice = FALSE
  /\ presses = 0 /\ unloads = 0 /\ loads = 0 /\ leaves = 0 /\ refused = FALSE /\ reloaded = "no"

Tell(p, m) == toS' = [toS EXCEPT ![p] = Append(@, m)]
\* The NPC stands alive in that player's game.
Stands(p) == up[p] /\ ~dead[p] /\ (IF p = Maker THEN here ELSE sees[p] # Nobody)

-----------------------------------------------------------------------------
(* The games *)

Press(p) ==
  /\ Stands(p) /\ ~eff[p] /\ presses < MaxPress
  /\ presses' = presses + 1
  /\ eff' = [eff EXCEPT ![p] = TRUE]
  /\ IF p # Maker THEN Tell(p, Msg("ask")) ELSE UNCHANGED toS
  /\ UNCHANGED <<up, toC, server, sees, dead, here, shared, twice, unloads, loads, leaves>>

EffectEnds(p) ==
  /\ Stands(p) /\ eff[p]
  /\ eff' = [eff EXCEPT ![p] = FALSE]
  /\ IF p # Maker THEN Tell(p, Msg("back")) ELSE UNCHANGED toS
  /\ UNCHANGED <<up, toC, server, sees, dead, here, shared, twice, budgets>>

\* It dies in a game: its runner's, or one whose player fights its copy.
Dies(p) ==
  /\ Stands(p)
  /\ dead' = [dead EXCEPT ![p] = TRUE]
  /\ eff' = [eff EXCEPT ![p] = FALSE]
  /\ Tell(p, Msg("died"))
  /\ UNCHANGED <<up, toC, server, sees, here, shared, twice, budgets>>

\* The maker walks away: its cell unloads, and loads again later.
Unload ==
  /\ up[Maker] /\ here /\ unloads < MaxUnload
  /\ unloads' = unloads + 1 /\ here' = FALSE
  /\ eff' = [eff EXCEPT ![Maker] = FALSE]
  /\ IF shared THEN Tell(Maker, Msg("away")) ELSE UNCHANGED toS
  /\ UNCHANGED <<up, toC, server, sees, dead, shared, twice, presses, loads, leaves>>

Return ==
  /\ up[Maker] /\ ~here /\ reloaded # "without"
  /\ here' = TRUE
  /\ IF shared THEN Tell(Maker, Msg("here")) ELSE UNCHANGED toS
  /\ UNCHANGED <<up, toC, server, sees, eff, dead, shared, twice, budgets>>

Share ==
  /\ up[Maker] /\ here /\ ~dead[Maker] /\ ~shared
  \* SpawnBook::Ours::REFUSED_WAIT, 10 s: every word on its way has come by then. A load clears the wait.
  /\ refused => (toS[Maker] = <<>> /\ toC[Maker] = <<>>)
  /\ refused' = FALSE
  /\ shared' = TRUE
  /\ sees' = [sees EXCEPT ![Maker] = Nobody]   \* not granted yet: SpawnBook::Ours::LocalOf gives none till then
  /\ Tell(Maker, Msg("share"))
  /\ UNCHANGED <<up, toC, server, eff, dead, here, twice, budgets>>

\* A friend loads a save, or its copy goes (too far away): effect and copy are gone, and it is told afresh.
FriendLoads(f) ==
  /\ up[f] /\ loads < MaxLoad
  /\ loads' = loads + 1
  /\ sees' = [sees EXCEPT ![f] = Nobody]
  /\ eff' = [eff EXCEPT ![f] = FALSE]
  /\ dead' = [dead EXCEPT ![f] = FALSE]
  /\ Tell(f, Msg("loaded"))
  /\ UNCHANGED <<up, toC, server, here, shared, twice, presses, unloads, leaves>>

\* The maker loads a save: its book is empty, and the NPC stands in the loaded world as it stood before, never lent, or is not in it at all.
\* Today its game says so of the NPCs it runs; one that another game runs is not among them.
MakerLoads ==
  /\ up[Maker] /\ loads < MaxLoad
  /\ loads' = loads + 1 /\ reloaded' \in {"with", "without"}
  /\ here' = (reloaded' = "with") /\ shared' = FALSE
  /\ sees' = [sees EXCEPT ![Maker] = Nobody]
  /\ eff' = [eff EXCEPT ![Maker] = FALSE]
  /\ dead' = [dead EXCEPT ![Maker] = FALSE]
  /\ IF shared /\ (LoadEndsLoan \/ sees[Maker] \notin Friends) THEN Tell(Maker, Msg("over")) ELSE UNCHANGED toS
  /\ refused' = FALSE
  /\ UNCHANGED <<up, toC, server, twice, presses, unloads, leaves>>

-----------------------------------------------------------------------------
(* The server *)

All(c, m, except) == [q \in Players |-> IF up[q] /\ q # except THEN Append(c[q], m) ELSE c[q]]
One(c, p, m)      == [c EXCEPT ![p] = Append(@, m)]

Lend(f) ==
  /\ runner' = f /\ toC' = All(toC, State(TRUE, f), Nobody)
  /\ UNCHANGED <<spawn, away, deaths>>
\* The spawn is over: every copy goes.
Over(c) ==
  /\ spawn' = FALSE /\ runner' = Nobody /\ away' = FALSE
  /\ toC' = All(c, State(FALSE, Nobody), Nobody)
\* Back to its maker; one that is unloaded there is over, as any spawn its maker lets go of.
GoesBack(c) ==
  IF away THEN Over(c) /\ UNCHANGED deaths
  ELSE /\ runner' = Maker /\ toC' = All(c, State(TRUE, Maker), Nobody)
       /\ UNCHANGED <<spawn, away, deaths>>

Serve(p) ==
  /\ toS[p] # <<>>
  /\ LET m == Head(toS[p]) IN
     /\ toS' = [toS EXCEPT ![p] = Tail(@)]
     /\ CASE m.t = "ask" ->
               IF spawn /\ runner = Maker THEN Lend(p)
               ELSE toC' = One(toC, p, State(spawn, runner)) /\ UNCHANGED server
          [] m.t = "back" ->
               IF spawn /\ runner = p THEN GoesBack(toC) ELSE UNCHANGED <<server, toC>>
          [] m.t = "loaded" ->
               IF spawn /\ runner = p THEN GoesBack(toC)
               ELSE toC' = One(toC, p, State(spawn, runner)) /\ UNCHANGED server
          [] m.t = "died" ->
               IF spawn THEN Over(All(toC, Msg("died"), p)) /\ deaths' = deaths + 1
               ELSE UNCHANGED <<server, toC>>
          [] m.t = "away" ->
               IF ~spawn THEN UNCHANGED <<server, toC>>
               ELSE IF runner = Maker THEN Over(toC) /\ UNCHANGED deaths
               ELSE away' = TRUE /\ UNCHANGED <<spawn, runner, deaths, toC>>
          [] m.t = "over" ->
               IF spawn THEN Over(toC) /\ UNCHANGED deaths ELSE UNCHANGED <<server, toC>>
          [] m.t = "here" ->
               away' = FALSE /\ UNCHANGED <<spawn, runner, deaths, toC>>
          [] m.t = "share" ->
               IF spawn THEN toC' = One(toC, p, State(TRUE, runner)) /\ UNCHANGED server
               ELSE /\ spawn' = TRUE /\ runner' = Maker /\ away' = FALSE
                    /\ toC' = All(toC, State(TRUE, Maker), Nobody) /\ UNCHANGED deaths
  /\ UNCHANGED <<up, games, budgets>>

\* A player leaves, or their game crashes: what was on its way is lost.
Leave(p) ==
  /\ up[p] /\ leaves < MaxLeave
  /\ leaves' = leaves + 1
  /\ up' = [up EXCEPT ![p] = FALSE]
  /\ toS' = [toS EXCEPT ![p] = <<>>]
  /\ LET rest == [toC EXCEPT ![p] = <<>>]
         to(m) == [q \in Players |-> IF up[q] /\ q # p THEN Append(rest[q], m) ELSE rest[q]] IN
     IF spawn /\ (p = Maker \/ (runner = p /\ away))
       THEN /\ spawn' = FALSE /\ runner' = Nobody /\ away' = FALSE /\ toC' = to(State(FALSE, Nobody))
     ELSE IF spawn /\ runner = p
       THEN /\ runner' = Maker /\ toC' = to(State(TRUE, Maker)) /\ UNCHANGED <<spawn, away>>
     ELSE toC' = rest /\ UNCHANGED <<spawn, runner, away>>
  /\ UNCHANGED <<deaths, games, presses, unloads, loads>>

-----------------------------------------------------------------------------
(* What a game does with the server's word *)

HearMaker(m) ==
  \* Word of one it does not hold as granted is of a world before (Spawns::ApplyDeath finds no NPC of ours under it).
  IF (m.t = "died" /\ sees[Maker] = Nobody) \/ (m.t = "state" /\ m.spawn /\ ~shared /\ m.runner # Maker)
    THEN UNCHANGED <<sees, eff, dead, here, shared, twice, toS>>
  \* Granted one it does not hold any more: NpcSync's scan finds nothing loaded under it and releases it.
  ELSE IF m.t = "state" /\ m.spawn /\ ~shared
    THEN /\ Tell(Maker, Msg("over")) /\ UNCHANGED <<sees, eff, dead, here, shared, twice>>
  \* Another runner's name is a loan only for one granted to it before. For one it has just shared it is a refusal, or
  \* the late word of a loan from before its load.
  ELSE IF m.t = "state" /\ m.spawn /\ m.runner # Maker /\ sees[Maker] = Nobody /\ GrantedFirst
    THEN /\ shared' = FALSE /\ UNCHANGED <<sees, eff, dead, here, twice, toS>>
  ELSE IF m.t = "died"
    THEN /\ dead' = [dead EXCEPT ![Maker] = @ \/ here \/ KeepsDeath]
         /\ eff' = [eff EXCEPT ![Maker] = FALSE]
         /\ UNCHANGED <<sees, here, shared, twice, toS>>
  ELSE IF ~m.spawn
    THEN /\ shared' = FALSE /\ sees' = [sees EXCEPT ![Maker] = Nobody]
         /\ UNCHANGED <<eff, dead, here, twice, toS>>
  ELSE IF m.runner # Maker /\ ~MakerKnowsLoan
    \* SpawnBook::Ours::Answered: another player's name is a refusal, and the NPC is offered again under another id.
    THEN /\ twice' = TRUE /\ UNCHANGED <<sees, eff, dead, here, shared, toS>>
  ELSE /\ sees' = [sees EXCEPT ![Maker] = m.runner]
       /\ UNCHANGED <<eff, dead, here, shared, twice, toS>>

HearFriend(f, m) ==
  /\ UNCHANGED <<here, shared, twice>>
  /\ IF m.t = "died"
       THEN /\ dead' = [dead EXCEPT ![f] = TRUE] /\ eff' = [eff EXCEPT ![f] = FALSE]
            /\ UNCHANGED <<sees, toS>>
     ELSE IF ~m.spawn
       THEN /\ sees' = [sees EXCEPT ![f] = Nobody] /\ eff' = [eff EXCEPT ![f] = FALSE]
            /\ UNCHANGED <<dead, toS>>
     ELSE /\ sees' = [sees EXCEPT ![f] = m.runner]
          /\ UNCHANGED <<eff, dead>>
          /\ IF m.runner = f /\ ~eff[f] /\ GivesBack THEN Tell(f, Msg("back"))
             ELSE IF m.runner = Maker /\ eff[f] /\ AsksAgain THEN Tell(f, Msg("ask"))
             ELSE UNCHANGED toS

Hear(p) ==
  /\ up[p] /\ toC[p] # <<>>
  /\ toC' = [toC EXCEPT ![p] = Tail(@)]
  /\ IF p = Maker THEN HearMaker(Head(toC[p])) ELSE HearFriend(p, Head(toC[p]))
  /\ refused' = (refused \/ (p = Maker /\ shared /\ ~shared'))
  /\ UNCHANGED <<up, server, budgets>>

Others ==
  \/ \E p \in Players : Press(p) \/ EffectEnds(p) \/ Dies(p) \/ Serve(p) \/ Leave(p)
  \/ \E f \in Friends : FriendLoads(f)
  \/ Unload \/ Return

Next == \/ Others /\ UNCHANGED <<refused, reloaded>>
        \/ (Share \/ \E p \in Players : Hear(p)) /\ UNCHANGED reloaded
        \/ MakerLoads

Spec == Init /\ [][Next]_vars

-----------------------------------------------------------------------------
AtRest == /\ \A p \in Players : toS[p] = <<>> /\ toC[p] = <<>>
          /\ ~(up[Maker] /\ here /\ ~dead[Maker] /\ ~shared)   \* nothing left to share

\* The maker never shares the NPC a second time beside the first.
SharedOnce == ~twice
\* One that lives where its maker stands is run by one game that is here, and every game knows which.
OneRunner ==
  (AtRest /\ up[Maker] /\ here /\ ~dead[Maker]) =>
    /\ spawn /\ runner \in Players /\ up[runner]
    /\ \A p \in Players : (up[p] /\ ~dead[p]) => sees[p] = runner
\* A friend's game keeps it no longer than its effect lasts.
LentForAnEffect == (AtRest /\ spawn /\ runner # Maker) => eff[runner]
\* A friend's effect is never on an NPC that its maker's game runs: the maker's would fight on.
CalmIsRun == (AtRest /\ spawn /\ \E f \in Friends : up[f] /\ eff[f]) => runner # Maker
\* The session holds no NPC that its maker's game does not.
NoGhost == (AtRest /\ up[Maker] /\ spawn) => shared
\* It dies once, and is dead for its maker.
DiesOnce == reloaded = "no" => deaths <= 1
DeadAtMaker == (AtRest /\ up[Maker] /\ reloaded = "no" /\ deaths > 0) => dead[Maker]
=============================================================================
