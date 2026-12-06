------------------------------ MODULE SavePath ------------------------------
(***************************************************************************)
(* A game's save while friends' stand-ins stand in its world: the refs of   *)
(* ours kept through the save with the engine's temporary flag (formFlags   *)
(* bit 14), the strays' sweep of the forms' map, the engine's write, the    *)
(* flag taken off again, and the session file the host's server writes     *)
(* (src/game/SaveGuard.cpp, src/game/ThroughSave.h, src/main.cpp's          *)
(* kPreSaveGame/kPostSaveGame and RunBeforeSaveOrLoad, src/game/            *)
(* SaveLoadHold.h, RemotePlayers::DespawnAll, Session::OnBeforeSaveOrLoad,  *)
(* common/Server.cpp's session save; docs/DESIGN.md "Kept through a save"). *)
(*                                                                          *)
(* 1..N games: the host's (it runs the server and its session file) and the *)
(* joiners'. Each game saves on its own; in game g, the stand-in of each    *)
(* friend f is the ref <<g, f>>, and stands for anything of ours a save     *)
(* keeps or takes out by the same rules (frame copies, lights, item and NPC *)
(* copies: ThroughSave::Stays). The engine's main thread may let go of a    *)
(* ref (its cell unloads: a friend out of the loaded area, a door's or fast *)
(* travel's old cells, a buffered cell purged), then free it; freed with    *)
(* bit 14, the engine leaves it in the forms' map (TESForm::                *)
(* RemoveFromDataStructures, +312680), a dangling entry. Let go of while it *)
(* has bit 14 but is still held (+C243E0), its id is set to 0 with the      *)
(* entry left (SetFormID, +3135D0): freed later, bit 14 off or not, the     *)
(* entry dangles all the same (GitHub #810).                                *)
(*                                                                          *)
(* Threads: a save made on the main thread (the console's, the pause        *)
(* menu's, the exit save's) holds it from kPreSaveGame to kPostSaveGame. A  *)
(* queued save (quicksave, autosaves) runs on BGSSaveLoadThread, which      *)
(* hands our pre-save work to the main thread and waits; when the main      *)
(* thread does not come in 2 s (it is in the engine's own pump of a door's  *)
(* or fast travel's transition) the save thread runs the work itself,       *)
(* beside the main thread. GitHub #756's crash stack is that case:          *)
(* BGSSaveLoadThread::ThreadProc -> F4SE -> our Sweep -> the save anchor.   *)
(* README.md maps every variable and action to the code.                    *)
(***************************************************************************)
EXTENDS Naturals, FiniteSets, TLC

CONSTANTS
    Host,          \* the host's game (a model value)
    Joiners,       \* the joiners' games (model values; a symmetry set)
    Savers,        \* the games that save in the run; only their worlds change (the others play no part but by loads)
    Kinds,         \* the save kinds the run may make (a subset of AllKinds)
    ThreadKinds,   \* kinds whose F4SE messages come on BGSSaveLoadThread, not the main thread
    SelfKinds,     \* of ThreadKinds, those whose pre-save work may fall to the save thread (main thread not in 2 s)
    MainWrites,    \* TRUE: the engine's main thread runs on while a queued save is written
    Late,          \* TRUE: the save thread may stop waiting on a main thread still in our pre-save work (4 s) and save
    NoPost,        \* TRUE: a save's kPostSaveGame may never come
    Code,          \* "pre764" (0.27.0) or "post764" (main since 7de19edcb8, 0.28.0)
    Fixes,         \* fixes (README): a subset of {"pin", "workpins", "mainrelease", "loadrelease", "waitwork", "replay", "prune"}
    MaxSaves,      \* saves per game
    MaxLoads,      \* loads per game
    MaxChanges,    \* session changes in a run (0: no session part)
    Crashes,       \* host process deaths and restarts in a run (the session part)
    HelloLate,     \* TRUE: a game may make changes after a restart before every game has said hello
    Churn          \* TRUE: cells unload and friends leave (FALSE only for the session's models, to keep them small)

AllKinds == {"manual", "quick", "door", "travel", "sleep", "timer", "exit"}
Transitions == {"door", "travel"}   \* a loading screen is up across the save and after it
Games == {Host} \cup Joiners
\* A union of enumerated sets, not {r \in Games \X Games : r[1] # r[2]}: with the filtered set, TLC 2.19's simulation
\* (-simulate) reached states no exhaustive run does, with functions applied outside their domain.
Refs == UNION {{<<g, f>> : f \in Games \ {g}} : g \in Games}
Ours(g) == {r \in Refs : r[1] = g}
OnMain(k) == k \notin ThreadKinds

VARIABLES
    \* each ref
    life,     \* "live", "freed" (its memory given back), "gone" (its game's process ended: no map any more)
    cell,     \* in a loaded cell, which holds it (parentCell set)
    dying,    \* its cell let go of it and the engine's unload still holds it: in no cell, about to be freed
    mod,      \* ours: "in" (in use), "grave" (taken out for a save: disabled, record dropped), "del" (SetDelete: no record ever again)
    rec,      \* the engine's list of changes holds a record for it
    bit,      \* formFlags bit 14 (ThroughSave::TEMPORARY)
    inMap,    \* the forms' map has an entry for it
    orphan,   \* the engine let go of it while it had bit 14 and was held (+C243E0): its id is 0, the entry under its old id left
    junk,     \* freed, and its first word no longer reads as a game vtable (ThroughSave::GameVtable false)
    kept,     \* in SaveGuard's book of the save under way (throughSave)
    held,     \* SaveGuard::Held(): our strong reference until its flag is off (post764)
    pin,      \* fix "pin": the sweep's strong reference (fix "workpins": also one DespawnAll read; the save's work's, SaveWork)
    sw,       \* the sweep's progress on it: "none", "picked" (found loose under the forms' lock), "ptr" (looked up again)
    todo,     \* not yet judged by this save's DespawnAll (KeepThroughSave or taken out)
    got,      \* DespawnAll resolved it (its handle, RemotePlayers' GetActor) and is about to read it through a raw pointer
    \* each game
    ph,       \* "play", "pre" (kPreSaveGame's work), "write" (the engine writes), "post" (kPostSaveGame), "off" (crashed or quit)
    kind,     \* the save under way, or "none"
    worker,   \* who runs the pre-save work: "main", "save" (the save thread itself), "none" (handed over, not taken yet)
    step,     \* the pre-save work's step: "posted", "begin", "keep", "pick", "look", "request", "done", "none"
    busy,     \* a frame of ours that began before the save's hold is still working (RunBeforeSaveOrLoad's "beside a frame")
    loading,  \* a loading screen is up: RunFrame returns before TakeLeftFlagsOff
    due,      \* the save's end was told off the main thread or not at all: the next frame takes the flags off
    saves, loads,
    crashed,  \* the game called into freed memory
    uaf,      \* our code wrote into freed memory (TakeFlagsOff on a dangling entry)
    offMain,  \* a ref of ours was freed (destroyed) by our release on a thread other than the main thread
    handed,   \* handed[g]: refs of ours whose holds a save's own thread handed to the main thread (fix "mainrelease")
    stale,    \* a hold of ours handed to the main thread was still held as a load began: it outlives the load
    written,  \* refs of ours the game's last save wrote
    writtenDel, \* ... of them, written as deleted
    \* the session (the host's server)
    srv,      \* changes the server has numbered
    file,     \* changes the session file holds
    req,      \* a write asked for (Server::RequestSave, at the host's kPreSaveGame)
    applied,  \* applied[g]: changes g's world holds
    saveRev,  \* saveRev[g]: changes g's last save holds (its co-save's resync point)
    restarts,
    atRestart, \* the changes the restarted server read back from the file
    hello,    \* hello[g]: g has yet to say hello to the restarted server
    missed    \* missed[g]: g holds changes the restarted session lost, and was not told (README: SessionMatchesSave)

refVars == <<life, cell, dying, mod, rec, bit, inMap, orphan, junk, kept, held, pin, sw, todo, got>>
gameVars == <<ph, kind, worker, step, busy, loading, due, saves, loads, crashed, uaf, offMain, handed, stale, written, writtenDel>>
sesVars == <<srv, file, req, applied, saveRev, restarts, atRestart, hello, missed>>
vars == <<refVars, gameVars, sesVars>>

Post764 == Code = "post764"

-----------------------------------------------------------------------------
Init ==
    /\ life = [r \in Refs |-> "live"]
    /\ cell = [r \in Refs |-> TRUE]
    /\ dying = [r \in Refs |-> FALSE]
    /\ mod = [r \in Refs |-> "in"]
    /\ rec = [r \in Refs |-> TRUE]
    /\ bit = [r \in Refs |-> FALSE]
    /\ inMap = [r \in Refs |-> TRUE]
    /\ orphan = [r \in Refs |-> FALSE]
    /\ junk = [r \in Refs |-> FALSE]
    /\ kept = [r \in Refs |-> FALSE]
    /\ held = [r \in Refs |-> FALSE]
    /\ pin = [r \in Refs |-> FALSE]
    /\ sw = [r \in Refs |-> "none"]
    /\ todo = [r \in Refs |-> FALSE]
    /\ got = [r \in Refs |-> FALSE]
    /\ ph = [g \in Games |-> "play"]
    /\ kind = [g \in Games |-> "none"]
    /\ worker = [g \in Games |-> "none"]
    /\ step = [g \in Games |-> "none"]
    /\ busy = [g \in Games |-> FALSE]
    /\ loading = [g \in Games |-> FALSE]
    /\ due = [g \in Games |-> FALSE]
    /\ saves = [g \in Games |-> 0]
    /\ loads = [g \in Games |-> 0]
    /\ crashed = [g \in Games |-> FALSE]
    /\ uaf = [g \in Games |-> FALSE]
    /\ offMain = [g \in Games |-> FALSE]
    /\ handed = [g \in Games |-> {}]
    /\ stale = [g \in Games |-> FALSE]
    /\ written = [g \in Games |-> {}]
    /\ writtenDel = [g \in Games |-> {}]
    /\ srv = 0 /\ file = 0 /\ req = FALSE
    /\ applied = [g \in Games |-> 0]
    /\ saveRev = [g \in Games |-> 0]
    /\ restarts = 0 /\ atRestart = 0
    /\ hello = [g \in Games |-> FALSE]
    /\ missed = [g \in Games |-> FALSE]

-----------------------------------------------------------------------------
(* ---- who runs ---- *)

\* The engine's main thread runs its own work (cells unloading, refs freed, changes recorded) in game g.
MainRuns(g) ==
    CASE ph[g] = "play"                              -> TRUE
      [] ph[g] = "off"                               -> FALSE
      [] OnMain(kind[g])                             -> FALSE   \* a save on the main thread holds it to the end
      [] worker[g] = "main" /\ step[g] \notin {"posted", "done"} -> FALSE   \* it runs our pre-save work
      [] ph[g] = "write"                             -> MainWrites
      [] OTHER                                       -> TRUE

\* Our pre-save work goes on (in a Late write, beside the engine's write).
InWork(g) == ph[g] \in {"pre", "write"}

\* Our frame work runs (RunFrame past its loading-screen check and the save's hold: SaveLoadHold::Frame).
FrameRuns(g) == ph[g] = "play" /\ ~loading[g]

\* A ref freed now: the engine leaves its entry in the forms' map when it has bit 14 (RemoveFromDataStructures), or
\* when the engine let go of it while it had the bit (orphan: ~TESForm looks for id 0). m and o: the map and the orphans
\* as the action leaves them before the free. What its memory's first word reads as from now on is left open (the
\* allocator's link, or still a vtable).
FreeIn(F, b, m, o) ==
    /\ life' = [x \in Refs |-> IF x \in F THEN "freed" ELSE life[x]]
    /\ inMap' = [x \in Refs |-> IF x \in F THEN m[x] /\ (b[x] \/ o[x]) ELSE m[x]]
    /\ \E J \in SUBSET F : junk' = [x \in Refs |-> IF x \in F THEN x \in J ELSE junk[x]]
FreeAll(F, b) == FreeIn(F, b, inMap, orphan)

\* Fix "replay" (SaveGuard::TakeOutLetGo): as the flags come off, each kept ref the engine let go of meanwhile (its id 0,
\* still the map's under its old id, held by us) is put back under that id and given the engine's two steps again: out
\* of the map. K: the refs whose flags come off.
Replayed(K) == IF "replay" \in Fixes THEN {r \in K : inMap[r] /\ orphan[r] /\ life[r] = "live"} ELSE {}

\* Fix "prune" (SaveGuard::TakeOutBroken, GitHub #829): the map's entries of game g's refs that are freed memory and read
\* as such (junk: LiveForm false), taken out of the map with the engine's own removal. A freed ref whose first word still
\* reads as a game vtable is not seen (NoDanglingForm still counts it). By the save's sweep (Pick) and before a load
\* (PruneBroken, the end of BeforeLoad).
Pruned(g) == IF "prune" \in Fixes THEN {r \in Ours(g) : inMap[r] /\ life[r] = "freed" /\ junk[r]} ELSE {}

\* Nothing holds it any more: no cell, no unload in progress, none of our strong references.
Unheld(r, h, p) == life[r] = "live" /\ ~cell[r] /\ ~dying[r] /\ ~h[r] /\ ~p[r]

\* SaveGuard's TakeFlagsOff (SaveBegins, AfterSave, TakeLeftFlagsOff), on the main thread or not (a_main). Every ref in
\* the book that is still the one under its id (TakeBack: the map's entry points at it, a dangling one too before 764)
\* has the flag taken off; then (post764) every one held is let go of, and one held by nothing else is freed here.
\* Fix "mainrelease": off the main thread the holds are handed to the main thread (handed: its next frame lets go of
\* them, or with fix "loadrelease" the next load, first). On the main thread every hold goes, those handed over included,
\* and so do the pins a save's work run off the main thread handed over (fix "workpins": the same list, HandedOver).
FlagsOff(g, a_main) ==
    LET K == {r \in Ours(g) : kept[r]}
        H == {r \in Ours(g) : held[r]}
        R == IF Post764 /\ (a_main \/ "mainrelease" \notin Fixes) THEN H ELSE {}
        HO == IF Post764 /\ ~a_main /\ "mainrelease" \in Fixes THEN H ELSE {}
        PH == IF a_main THEN {r \in handed[g] : pin[r]} ELSE {}
        h2 == [r \in Refs |-> IF r \in R THEN FALSE ELSE held[r]]
        p2 == [r \in Refs |-> IF r \in PH THEN FALSE ELSE pin[r]]
        D == {r \in R \cup PH : Unheld(r, h2, p2)}
        b2 == [r \in Refs |-> IF r \in K /\ inMap[r] THEN FALSE ELSE bit[r]]
        O == Replayed(K)
        m2 == [r \in Refs |-> IF r \in O THEN FALSE ELSE inMap[r]]
        o2 == [r \in Refs |-> IF r \in O THEN FALSE ELSE orphan[r]]
    IN /\ bit' = b2
       /\ kept' = [r \in Refs |-> IF r \in K THEN FALSE ELSE kept[r]]
       /\ held' = h2
       /\ pin' = p2
       /\ orphan' = o2
       /\ FreeIn(D, b2, m2, o2)
       /\ uaf' = [uaf EXCEPT ![g] = @ \/ \E r \in K : inMap[r] /\ life[r] = "freed"]
       /\ offMain' = [offMain EXCEPT ![g] = @ \/ (D # {} /\ ~a_main)]
       /\ handed' = [handed EXCEPT ![g] = (@ \ (R \cup PH)) \cup HO]
       /\ UNCHANGED stale

-----------------------------------------------------------------------------
(* ---- the engine's main thread ---- *)

\* A cell holding r unloads (or lets go of r): r is in no cell, the unload still holds it.
CellDrop(r) ==
    LET g == r[1] IN
    /\ Churn /\ g \in Savers /\ MainRuns(g) /\ life[r] = "live" /\ cell[r]
    /\ cell'= [cell EXCEPT ![r] = FALSE]
    /\ dying' = [dying EXCEPT ![r] = TRUE]
    /\ UNCHANGED <<life, mod, rec, bit, inMap, orphan, junk, kept, held, pin, sw, todo, got>>
    /\ UNCHANGED <<gameVars, sesVars>>

\* The unload lets go of r (+C243E0): freed unless we hold it. Held, with bit 14, its id is set to 0 and its entry left
\* in the map (RemoveFromDataStructures returns at once, SetFormID only writes the id): an orphan.
Release(r) ==
    LET g == r[1] IN
    /\ MainRuns(g) /\ dying[r]
    /\ dying' = [dying EXCEPT ![r] = FALSE]
    /\ IF ~held[r] /\ ~pin[r]
         THEN FreeAll({r}, bit) /\ UNCHANGED orphan
         ELSE /\ orphan' = [orphan EXCEPT ![r] = @ \/ (bit[r] /\ inMap[r])]
              /\ UNCHANGED <<life, inMap, junk>>
    /\ UNCHANGED <<cell, mod, rec, bit, kept, held, pin, sw, todo, got>>
    /\ UNCHANGED <<gameVars, sesVars>>

\* The engine records a change of a ref of ours in use (it moved): AddChange gives it a record again. Refused with bit 14;
\* never for a deleted ref that is not persistent (stand-ins are kept unpromoted). One taken out for a save is disabled
\* and stands still: left out (README, "Left out").
Change(r) ==
    LET g == r[1] IN
    /\ Churn /\ g \in Savers /\ MainRuns(g) /\ life[r] = "live" /\ cell[r] /\ mod[r] = "in" /\ ~bit[r] /\ ~rec[r]
    /\ rec' = [rec EXCEPT ![r] = TRUE]
    /\ UNCHANGED <<life, cell, dying, mod, bit, inMap, orphan, junk, kept, held, pin, sw, todo, got>>
    /\ UNCHANGED <<gameVars, sesVars>>

\* A door or fast travel without an autosave (or after one): a loading screen comes and goes.
LoadingStarts(g) ==
    /\ ph[g] = "play" /\ ~loading[g]
    /\ loading' = [loading EXCEPT ![g] = TRUE]
    /\ UNCHANGED <<refVars, ph, kind, worker, step, busy, due, saves, loads, crashed, uaf, offMain, handed, stale, written, writtenDel, sesVars>>
LoadingEnds(g) ==
    /\ ph[g] # "off" /\ loading[g]
    /\ loading' = [loading EXCEPT ![g] = FALSE]
    /\ UNCHANGED <<refVars, ph, kind, worker, step, busy, due, saves, loads, crashed, uaf, offMain, handed, stale, written, writtenDel, sesVars>>

-----------------------------------------------------------------------------
(* ---- our frame work (RunFrame) ---- *)

\* The top of a frame: TakeLeftFlagsOff (the flags a save left, its end told off the main thread or never), with the
\* holds handed over by fix "mainrelease" and the sweep's pins; then DeferredDelete deletes what a save took out.
Frame(g) ==
    LET P == {r \in Ours(g) : pin[r]}
        p2 == [r \in Refs |-> IF r \in P THEN FALSE ELSE pin[r]]
        K == {r \in Ours(g) : kept[r]}
        H == {r \in Ours(g) : held[r]}
        h2 == [r \in Refs |-> IF r \in H THEN FALSE ELSE held[r]]
        D == {r \in H \cup P : Unheld(r, h2, p2)}
        b2 == [r \in Refs |-> IF r \in K /\ inMap[r] THEN FALSE ELSE bit[r]]
        O == Replayed(K)
        m2 == [r \in Refs |-> IF r \in O THEN FALSE ELSE inMap[r]]
        o2 == [r \in Refs |-> IF r \in O THEN FALSE ELSE orphan[r]]
    IN
    /\ FrameRuns(g)
    /\ (K \cup H \cup P # {}) \/ (\E r \in Ours(g) : mod[r] = "grave")
    /\ bit' = b2
    /\ kept' = [r \in Refs |-> IF r \in K THEN FALSE ELSE kept[r]]
    /\ held' = h2
    /\ pin' = p2
    /\ orphan' = o2
    /\ FreeIn(D, b2, m2, o2)
    /\ uaf' = [uaf EXCEPT ![g] = @ \/ \E r \in K : inMap[r] /\ life[r] = "freed"]
    /\ mod' = [r \in Refs |-> IF r \in Ours(g) /\ mod[r] = "grave" THEN "del" ELSE mod[r]]
    /\ rec' = [r \in Refs |-> IF r \in Ours(g) /\ mod[r] = "grave" THEN FALSE ELSE rec[r]]  \* SetDelete drops the record
    /\ due' = [due EXCEPT ![g] = FALSE]
    /\ handed' = [handed EXCEPT ![g] = {}]
    /\ UNCHANGED <<cell, dying, sw, todo, got, ph, kind, worker, step, busy, loading, saves, loads, crashed, offMain, stale, written, writtenDel, sesVars>>

\* A friend leaves or drops (the message applied by a frame, or by one still working beside the save): their stand-in
\* is deleted (DeleteActor, then SetDelete: its record dropped). The engine frees it when its cell lets go of it.
Leave(r) ==
    LET g == r[1] IN
    /\ Churn /\ g \in Savers /\ (FrameRuns(g) \/ busy[g])
    /\ life[r] = "live" /\ mod[r] = "in"
    /\ mod' = [mod EXCEPT ![r] = "del"]
    /\ rec' = [rec EXCEPT ![r] = FALSE]
    /\ UNCHANGED <<life, cell, dying, bit, inMap, orphan, junk, kept, held, pin, sw, todo, got, gameVars, sesVars>>

\* The frame that was working as the save began ends (SaveLoadHold's working count).
FrameEnds(g) ==
    /\ busy[g]
    /\ busy' = [busy EXCEPT ![g] = FALSE]
    /\ UNCHANGED <<refVars, ph, kind, worker, step, loading, due, saves, loads, crashed, uaf, offMain, handed, stale, written, writtenDel, sesVars>>

-----------------------------------------------------------------------------
(* ---- the save ---- *)

\* kPreSaveGame: a save of kind k begins (AutoSave::OnPreSave, BeginSaveOrLoad: the hold). A door's or fast travel's
\* autosave comes with its loading screen. A save on the main thread runs our work at once (RunNow); a queued one's
\* thread hands it over (Post) while a frame of ours may still be working.
Begin(g, k) ==
    /\ ph[g] = "play" /\ g \in Savers /\ saves[g] < MaxSaves /\ k \in Kinds
    /\ k \in Transitions \/ ~loading[g]
    /\ ph' = [ph EXCEPT ![g] = "pre"]
    /\ kind' = [kind EXCEPT ![g] = k]
    /\ saves' = [saves EXCEPT ![g] = @ + 1]
    /\ loading' = [loading EXCEPT ![g] = @ \/ k \in Transitions]
    /\ worker' = [worker EXCEPT ![g] = IF OnMain(k) THEN "main" ELSE "none"]
    /\ step' = [step EXCEPT ![g] = IF OnMain(k) THEN "begin" ELSE "posted"]
    /\ \E b \in BOOLEAN : busy' = [busy EXCEPT ![g] = b /\ ~OnMain(k)]
    /\ todo' = [r \in Refs |-> IF r \in Ours(g) THEN TRUE ELSE todo[r]]
    /\ UNCHANGED <<life, cell, dying, mod, rec, bit, inMap, orphan, junk, kept, held, pin, sw, got>>
    /\ UNCHANGED <<due, loads, crashed, uaf, offMain, handed, stale, written, writtenDel, sesVars>>

\* The main thread takes the work handed over (RunFrame's RunPosted), once the frame working is done.
Take(g) ==
    /\ ph[g] = "pre" /\ step[g] = "posted" /\ ~busy[g]
    /\ worker' = [worker EXCEPT ![g] = "main"]
    /\ step' = [step EXCEPT ![g] = "begin"]
    /\ UNCHANGED <<refVars, ph, kind, busy, loading, due, saves, loads, crashed, uaf, offMain, handed, stale, written, writtenDel, sesVars>>

\* It did not come in MAIN_THREAD_WAIT: the save thread takes the work back (TakeBack) and runs it, after waiting for the
\* frame working to end at most another 2 s (it may still be working: "beside a frame still working").
Timeout(g) ==
    /\ ph[g] = "pre" /\ step[g] = "posted" /\ kind[g] \in SelfKinds
    /\ worker' = [worker EXCEPT ![g] = "save"]
    /\ step' = [step EXCEPT ![g] = "begin"]
    /\ UNCHANGED <<refVars, ph, kind, busy, loading, due, saves, loads, crashed, uaf, offMain, handed, stale, written, writtenDel, sesVars>>

\* SaveGuard::SaveBegins: what an earlier save left with the flag (its end not taken yet) comes off, on the worker's thread.
SaveBegins(g) ==
    /\ InWork(g) /\ step[g] = "begin"
    /\ FlagsOff(g, worker[g] = "main")
    /\ due' = [due EXCEPT ![g] = FALSE]
    /\ step' = [step EXCEPT ![g] = "keep"]
    /\ UNCHANGED <<cell, dying, mod, rec, sw, todo, got, ph, kind, worker, busy, loading, saves, loads, crashed, written, writtenDel, sesVars>>

\* DespawnAll (and Spawns, Drops, RackDisplays): each ref of ours is kept through the save, or taken out. Kept
\* (KeepThroughSave): there, in a cell, not deleted, ours, and staying (not seated, not talking, its frames free: left
\* open here). Before 764 the flag alone; since, held first, then the flag. Its record goes (Exclude). Taken out
\* (DeleteActor and the graveyard's flush): disabled, its record dropped, deleted after the save. One of ours in no cell
\* cannot be kept: it is taken out, or passed over (its handle no longer resolving); the sweep below finds it either way.
\* Two steps for one whose handle resolves (a live ref of ours, not deleted): Resolve gets the raw pointer (GetActor: the
\* handle's strong reference goes as it returns), then Keep reads it through (KeepThroughSave's IsCreated, Placed, cell and
\* Anchored, DeleteActor's furniture, frame and AI). Freed in between (only a main thread running beside the save's own
\* thread can free it): the game calls into freed memory. Fix "workpins" (SaveGuard::HoldForWork, LookUp): Resolve holds
\* it until the work ends.
Resolve(r) ==
    LET g == r[1] IN
    /\ InWork(g) /\ step[g] = "keep" /\ todo[r] /\ ~got[r]
    /\ life[r] = "live" /\ mod[r] = "in"
    /\ got' = [got EXCEPT ![r] = TRUE]
    /\ pin' = [pin EXCEPT ![r] = @ \/ "workpins" \in Fixes]
    /\ UNCHANGED <<life, cell, dying, mod, rec, bit, inMap, orphan, junk, kept, held, sw, todo, gameVars, sesVars>>

Keep(r) ==
    LET g == r[1]
        ok == life[r] = "live" /\ cell[r] /\ mod[r] = "in"
    IN
    /\ InWork(g) /\ step[g] = "keep" /\ todo[r]
    /\ got[r] \/ ~(life[r] = "live" /\ mod[r] = "in")
    /\ todo' = [todo EXCEPT ![r] = FALSE]
    /\ got' = [got EXCEPT ![r] = FALSE]
    /\ IF got[r] /\ life[r] = "freed"
         THEN /\ crashed' = [crashed EXCEPT ![g] = TRUE]
              /\ ph' = [ph EXCEPT ![g] = "off"]
              /\ UNCHANGED <<mod, rec, kept, bit, held>>
         ELSE /\ \/ /\ ok
                    /\ kept' = [kept EXCEPT ![r] = TRUE]
                    /\ bit' = [bit EXCEPT ![r] = TRUE]
                    /\ held' = [held EXCEPT ![r] = Post764]
                    /\ rec' = [rec EXCEPT ![r] = FALSE]
                    /\ UNCHANGED mod
                 \/ /\ ok
                    /\ mod' = [mod EXCEPT ![r] = "grave"]
                    /\ rec' = [rec EXCEPT ![r] = FALSE]
                    /\ UNCHANGED <<kept, bit, held>>
                 \/ /\ ~ok
                    /\ \/ /\ life[r] = "live" /\ mod[r] = "in"
                          /\ mod' = [mod EXCEPT ![r] = "grave"]
                          /\ rec' = [rec EXCEPT ![r] = FALSE]
                       \/ /\ rec' = [rec EXCEPT ![r] = IF life[r] = "live" /\ mod[r] # "in" THEN FALSE ELSE @]  \* the graveyard's Exclude
                          /\ UNCHANGED mod
                    /\ UNCHANGED <<kept, bit, held>>
              /\ UNCHANGED <<crashed, ph>>
    /\ UNCHANGED <<life, cell, dying, inMap, orphan, junk, pin, sw, sesVars>>
    /\ UNCHANGED <<kind, worker, step, busy, loading, due, saves, loads, uaf, offMain, handed, stale, written, writtenDel>>

KeepDone(g) ==
    /\ InWork(g) /\ step[g] = "keep" /\ \A r \in Ours(g) : ~todo[r]
    /\ step' = [step EXCEPT ![g] = "pick"]
    /\ UNCHANGED <<refVars, ph, kind, worker, busy, loading, due, saves, loads, crashed, uaf, offMain, handed, stale, written, writtenDel, sesVars>>

\* What looks loose in memory (TESObjectREFR::GetParentCell null): a live ref in no cell; a freed one (its fields read as
\* the destructor left them: no cell). Since 764 a freed one whose first word is no game vtable is passed over (LiveForm).
LooksLoose(r) ==
    IF life[r] = "live" THEN ~cell[r] ELSE ~Post764 \/ ~junk[r]

\* SaveGuard::BeforeSave's Sweep, first pass: the created ids in the forms' map that look loose, picked under its read
\* lock (no entry comes or goes meanwhile). Fix "pin": each live one is also given a strong reference there (an
\* increment only from a count above 0), released after the sweep.
Pick(g) ==
    LET P == {r \in Ours(g) : inMap[r] /\ life[r] # "gone" /\ LooksLoose(r)}
        X == Pruned(g)   \* fix "prune": the entries it found broken, taken out after the walk (TakeOutBroken)
    IN
    /\ InWork(g) /\ step[g] = "pick"
    /\ sw' = [r \in Refs |-> IF r \in P THEN "picked" ELSE IF r \in Ours(g) THEN "none" ELSE sw[r]]
    /\ pin' = [r \in Refs |-> IF r \in P /\ "pin" \in Fixes /\ life[r] = "live" THEN TRUE ELSE pin[r]]
    /\ inMap' = [r \in Refs |-> IF r \in X THEN FALSE ELSE inMap[r]]
    /\ step' = [step EXCEPT ![g] = "look"]
    /\ UNCHANGED <<life, cell, dying, mod, rec, bit, orphan, junk, kept, held, todo, got>>
    /\ UNCHANGED <<ph, kind, worker, busy, loading, due, saves, loads, crashed, uaf, offMain, handed, stale, written, writtenDel, sesVars>>

\* Second pass, after the lock is let go: GetFormByID(id) again, and since 764 LiveForm on what it gives.
Look(r) ==
    LET g == r[1]
        ok == inMap[r] /\ (life[r] = "live" \/ ~Post764 \/ ~junk[r])
    IN
    /\ InWork(g) /\ step[g] = "look" /\ sw[r] = "picked"
    /\ sw' = [sw EXCEPT ![r] = IF ok THEN "ptr" ELSE "none"]
    /\ UNCHANGED <<life, cell, dying, mod, rec, bit, inMap, orphan, junk, kept, held, pin, todo, got, gameVars, sesVars>>

\* Then each is read through: its base, IsDeleted, and Anchored (the engine's save anchor, which calls
\* TESObjectREFR::GetWorldSpace through its vtable). Freed by now: the game crashes (GitHub #756). A live one in no cell
\* that is ours has its record dropped (SaveStrays: kExclude).
Use(r) ==
    LET g == r[1] IN
    /\ InWork(g) /\ step[g] = "look" /\ sw[r] = "ptr"
    /\ sw' = [sw EXCEPT ![r] = "none"]
    /\ IF life[r] = "freed"
         THEN /\ crashed' = [crashed EXCEPT ![g] = TRUE]
              /\ ph' = [ph EXCEPT ![g] = "off"]
              /\ UNCHANGED rec
         ELSE /\ rec' = [rec EXCEPT ![r] = FALSE]
              /\ UNCHANGED <<crashed, ph>>
    /\ UNCHANGED <<life, cell, dying, mod, bit, inMap, orphan, junk, kept, held, pin, todo, got>>
    /\ UNCHANGED <<kind, worker, step, busy, loading, due, saves, loads, uaf, offMain, handed, stale, written, writtenDel, sesVars>>

\* The sweep is over. Fix "pin" alone: on the main thread its pins are let go of now; on the save thread they go to the
\* main thread's next frame (Frame). With fix "workpins" they are the work's (SaveWork), let go of as it ends (Request).
SweepDone(g) ==
    LET P == {r \in Ours(g) : pin[r]}
        p2 == [r \in Refs |-> IF r \in P THEN FALSE ELSE pin[r]]
        D == {r \in P : Unheld(r, held, p2)}
    IN
    /\ InWork(g) /\ step[g] = "look" /\ \A r \in Ours(g) : sw[r] = "none"
    /\ step' = [step EXCEPT ![g] = "request"]
    /\ IF worker[g] = "main" /\ "workpins" \notin Fixes
         THEN /\ pin' = p2
              /\ FreeAll(D, bit)
         ELSE UNCHANGED <<pin, life, inMap, junk>>
    /\ UNCHANGED <<cell, dying, mod, rec, bit, orphan, kept, held, sw, todo, got>>
    /\ UNCHANGED <<ph, kind, worker, busy, loading, due, saves, loads, crashed, uaf, offMain, handed, stale, written, writtenDel, sesVars>>

\* Session::OnBeforeSaveOrLoad's last step: the host's server is asked to write the session file (RequestSave). Then the
\* work ends (SaveWork's end). Fix "workpins": what it held as it read is let go of on the main thread now, and handed to
\* the main thread from any other (HandedOver: its next frame, a save on the main thread, or with "loadrelease" the next
\* load first).
Request(g) ==
    LET W == "workpins" \in Fixes
        P == IF W THEN {r \in Ours(g) : pin[r]} ELSE {}
        p2 == [r \in Refs |-> IF r \in P THEN FALSE ELSE pin[r]]
        D == {r \in P : Unheld(r, held, p2)}
    IN
    /\ InWork(g) /\ step[g] = "request"
    /\ step' = [step EXCEPT ![g] = "done"]
    /\ req' = (req \/ g = Host)
    /\ IF worker[g] = "main"
         THEN /\ pin' = p2
              /\ FreeAll(D, bit)
              /\ UNCHANGED handed
         ELSE /\ handed' = [handed EXCEPT ![g] = @ \cup P]
              /\ UNCHANGED <<pin, life, inMap, junk>>
    /\ UNCHANGED <<cell, dying, mod, rec, bit, orphan, kept, held, sw, todo, got>>
    /\ UNCHANGED <<ph, kind, worker, busy, loading, due, saves, loads, crashed, uaf, offMain, stale, written, writtenDel>>
    /\ UNCHANGED <<srv, file, applied, saveRev, restarts, atRestart, hello, missed>>

\* The engine writes the save: every ref of ours with a record and no bit 14 goes into it (the write skips a form with
\* the bit before it looks at anything else). It begins when our work is done, or (Late) when the save thread stopped
\* waiting for a main thread still in it (fix "waitwork": it waits for work already begun). A save that fails writes
\* nothing (WriteEnd without Write's record).
Write(g) ==
    /\ ph[g] = "pre"
    /\ \/ step[g] = "done"
       \/ /\ Late /\ "waitwork" \notin Fixes /\ ~OnMain(kind[g])
          /\ worker[g] = "main" /\ step[g] \notin {"posted", "done"}
    /\ ph' = [ph EXCEPT ![g] = "write"]
    /\ written' = [written EXCEPT ![g] = {r \in Ours(g) : life[r] = "live" /\ rec[r] /\ ~bit[r]}]
    /\ writtenDel' = [writtenDel EXCEPT ![g] = {r \in Ours(g) : life[r] = "live" /\ rec[r] /\ ~bit[r] /\ mod[r] = "del"}]
    /\ saveRev' = [saveRev EXCEPT ![g] = applied[g]]
    /\ UNCHANGED <<refVars, kind, worker, step, busy, loading, due, saves, loads, crashed, uaf, offMain, handed, stale>>
    /\ UNCHANGED <<srv, file, req, applied, restarts, atRestart, hello, missed>>

\* The write ends: anything given a record meanwhile, with no bit, is in it too. The main thread's work, if Late let the
\* write begin before it was done, must be done by now: the engine's kPostSaveGame comes after.
WriteEnd(g) ==
    /\ ph[g] = "write" /\ step[g] = "done"
    /\ ph' = [ph EXCEPT ![g] = "post"]
    /\ written' = [written EXCEPT ![g] = @ \cup {r \in Ours(g) : life[r] = "live" /\ rec[r] /\ ~bit[r]}]
    /\ writtenDel' = [writtenDel EXCEPT ![g] = @ \cup {r \in Ours(g) : life[r] = "live" /\ rec[r] /\ ~bit[r] /\ mod[r] = "del"}]
    /\ UNCHANGED <<refVars, kind, worker, step, busy, loading, due, saves, loads, crashed, uaf, offMain, handed, stale, sesVars>>

\* The save fails or is given up after kPreSaveGame: nothing is written; kPostSaveGame still comes (F4SE sends it after
\* the engine's call returns).
Fail(g) ==
    /\ ph[g] = "pre" /\ step[g] = "done"
    /\ ph' = [ph EXCEPT ![g] = "post"]
    /\ UNCHANGED <<refVars, kind, worker, step, busy, loading, due, saves, loads, crashed, uaf, offMain, handed, stale, written, writtenDel, sesVars>>

\* kPostSaveGame: on the main thread, SaveGuard::AfterSave at once; on the save thread, posted to the main thread, whose
\* next frame takes the flags off (TakeLeftFlagsOff first). With NoPost it never comes (the hold ends at its limit, and
\* the next frame takes the flags off). The hold ends (EndSaveOrLoad). The exit save ends the game.
Post(g) ==
    LET k == kind[g] IN
    /\ ph[g] = "post"
    /\ \/ /\ OnMain(k)
          /\ FlagsOff(g, TRUE)
          /\ UNCHANGED due
       \/ /\ ~OnMain(k) \/ NoPost
          /\ due' = [due EXCEPT ![g] = TRUE]
          /\ UNCHANGED <<bit, kept, held, pin, life, inMap, orphan, junk, uaf, offMain, handed, stale>>
    /\ ph' = [ph EXCEPT ![g] = IF k = "exit" THEN "off" ELSE "play"]
    /\ kind' = [kind EXCEPT ![g] = "none"]
    /\ worker' = [worker EXCEPT ![g] = "none"]
    /\ step' = [step EXCEPT ![g] = "none"]
    /\ busy' = [busy EXCEPT ![g] = FALSE]
    /\ file' = IF k = "exit" /\ g = Host /\ MaxChanges > 0 THEN srv ELSE file   \* the server's last write as it stops
    /\ UNCHANGED <<cell, dying, mod, rec, sw, todo, got, loading, saves, loads, crashed, written, writtenDel>>
    /\ UNCHANGED <<srv, req, applied, saveRev, restarts, atRestart, hello, missed>>

\* A load (a reload right after a save, a death's load): TakeLeftFlagsOff first, then everything of ours is handed to the
\* load, which frees it (the load's own thread: not counted as off the main thread). Its world is the save's.
\* The load itself looks forms up by id through the map on its own thread (GitHub #829: its Papyrus VM asks where an
\* item's scripts moved from, HandlePolicy +109A8B0, and calls AsReference, vtable +0x198, on the item's container found
\* by id; #810: its walk of the forms, ObsoleteSaveCallback, the same call). An entry of ours that is freed memory read as
\* such (junk) still in the map then: the game calls into it and crashes. With fix "prune" BeforeLoad took it out first.
\* Holds a save's thread handed to the main thread (handed) with no frame since (a loading screen, the save/load hold):
\* with fix "loadrelease" the load's TakeLeftFlagsOff lets go of them too; without it they wait for the main thread,
\* past RevertAllChanges, the id reset and DespawnAll, and are let go of in the load's world (stale).
Load(g) ==
    LET K == {r \in Ours(g) : kept[r]}
        L == {r \in Ours(g) : life[r] = "live"}
        O == Replayed(K)
        o2 == [r \in Refs |-> IF r \in O THEN FALSE ELSE orphan[r]]
        X == Pruned(g)
        Read == {r \in Ours(g) : inMap[r] /\ r \notin X /\ life[r] = "freed" /\ junk[r]}
    IN
    /\ ph[g] = "play" /\ loads[g] < MaxLoads
    /\ loads' = [loads EXCEPT ![g] = @ + 1]
    /\ bit' = [r \in Refs |-> IF r \in K /\ inMap[r] THEN FALSE ELSE bit[r]]
    /\ kept' = [r \in Refs |-> IF r \in K THEN FALSE ELSE kept[r]]
    /\ held' = [r \in Refs |-> IF r \in Ours(g) THEN FALSE ELSE held[r]]
    /\ pin' = [r \in Refs |-> IF r \in Ours(g) THEN FALSE ELSE pin[r]]
    /\ uaf' = [uaf EXCEPT ![g] = @ \/ \E r \in K : inMap[r] /\ life[r] = "freed"]
    /\ life' = [r \in Refs |-> IF r \in L THEN "freed" ELSE life[r]]
    \* An orphan's entry is under an id it no longer has: the load's let-go of it leaves the entry (+C243E0, id 0).
    /\ inMap' = [r \in Refs |-> IF r \in L THEN o2[r] ELSE inMap[r] /\ r \notin X]
    /\ orphan' = o2
    /\ crashed' = [crashed EXCEPT ![g] = @ \/ Read # {}]
    /\ ph' = [ph EXCEPT ![g] = IF Read # {} THEN "off" ELSE @]
    /\ junk' = [r \in Refs |-> IF r \in L THEN TRUE ELSE junk[r]]
    /\ cell' = [r \in Refs |-> IF r \in L THEN FALSE ELSE cell[r]]
    /\ dying' = [r \in Refs |-> IF r \in L THEN FALSE ELSE dying[r]]
    /\ due' = [due EXCEPT ![g] = FALSE]
    /\ loading' = [loading EXCEPT ![g] = FALSE]
    /\ applied' = [applied EXCEPT ![g] = IF MaxChanges > 0 THEN saveRev[g] ELSE @]
    /\ handed' = [handed EXCEPT ![g] = {}]
    /\ stale' = [stale EXCEPT ![g] = @ \/ ("loadrelease" \notin Fixes /\ handed[g] # {})]
    /\ UNCHANGED <<mod, rec, sw, todo, got, kind, worker, step, busy, saves, offMain, written, writtenDel>>
    /\ UNCHANGED <<srv, file, req, saveRev, restarts, atRestart, hello, missed>>

-----------------------------------------------------------------------------
(* ---- the session (common/Server.cpp; the host's process) ---- *)

ServerUp == ph[Host] # "off"

\* A game changes the shared world (a container take, say): the server numbers it, the game's world has it.
Make(g) ==
    /\ MaxChanges > 0 /\ ServerUp /\ FrameRuns(g) /\ srv < MaxChanges /\ applied[g] = srv /\ ~hello[g]
    /\ HelloLate \/ \A h \in Games : ~hello[h]
    /\ srv' = srv + 1
    /\ applied' = [applied EXCEPT ![g] = @ + 1]
    /\ UNCHANGED <<refVars, gameVars, file, req, saveRev, restarts, atRestart, hello, missed>>

\* A game applies the next change it is sent (by a frame: never while its save holds it).
Apply(g) ==
    /\ MaxChanges > 0 /\ ServerUp /\ FrameRuns(g) /\ applied[g] < srv /\ ~hello[g]
    /\ applied' = [applied EXCEPT ![g] = @ + 1]
    /\ UNCHANGED <<refVars, gameVars, srv, file, req, saveRev, restarts, atRestart, hello, missed>>

\* The server's thread writes the session file: asked (the host's kPreSaveGame) or changed (every saveInterval). A write
\* may fail (the file locked: SaveRetry tries later).
FileWrite ==
    /\ MaxChanges > 0 /\ ServerUp /\ (req \/ file # srv)
    /\ req' = FALSE
    /\ \/ file' = srv
       \/ UNCHANGED file
    /\ UNCHANGED <<refVars, gameVars, srv, applied, saveRev, restarts, atRestart, hello, missed>>

\* The host's process dies (a crash: the sweep's, or any) and the host starts again: the server reads the session file
\* back; the host's game loads its last save; each joiner, its link gone, stays in its world until its hello.
Restart ==
    /\ MaxChanges > 0 /\ restarts < Crashes
    /\ restarts' = restarts + 1
    /\ srv' = file
    /\ atRestart' = file
    /\ req' = FALSE
    /\ applied' = [applied EXCEPT ![Host] = saveRev[Host]]
    /\ hello' = [g \in Games |-> TRUE]
    /\ ph' = [ph EXCEPT ![Host] = "play"]
    /\ crashed' = [crashed EXCEPT ![Host] = FALSE]
    /\ kind' = [kind EXCEPT ![Host] = "none"]
    /\ worker' = [worker EXCEPT ![Host] = "none"]
    /\ step' = [step EXCEPT ![Host] = "none"]
    /\ busy' = [busy EXCEPT ![Host] = FALSE]
    /\ loading' = [loading EXCEPT ![Host] = FALSE]
    /\ due' = [due EXCEPT ![Host] = FALSE]
    \* a new process: none of the old refs, no map entry, no flag
    /\ life' = [r \in Refs |-> IF r \in Ours(Host) THEN "gone" ELSE life[r]]
    /\ inMap' = [r \in Refs |-> IF r \in Ours(Host) THEN FALSE ELSE inMap[r]]
    /\ orphan' = [r \in Refs |-> IF r \in Ours(Host) THEN FALSE ELSE orphan[r]]
    /\ cell' = [r \in Refs |-> IF r \in Ours(Host) THEN FALSE ELSE cell[r]]
    /\ dying' = [r \in Refs |-> IF r \in Ours(Host) THEN FALSE ELSE dying[r]]
    /\ bit' = [r \in Refs |-> IF r \in Ours(Host) THEN FALSE ELSE bit[r]]
    /\ kept' = [r \in Refs |-> IF r \in Ours(Host) THEN FALSE ELSE kept[r]]
    /\ held' = [r \in Refs |-> IF r \in Ours(Host) THEN FALSE ELSE held[r]]
    /\ pin' = [r \in Refs |-> IF r \in Ours(Host) THEN FALSE ELSE pin[r]]
    /\ sw' = [r \in Refs |-> IF r \in Ours(Host) THEN "none" ELSE sw[r]]
    /\ todo' = [r \in Refs |-> IF r \in Ours(Host) THEN FALSE ELSE todo[r]]
    /\ got' = [r \in Refs |-> IF r \in Ours(Host) THEN FALSE ELSE got[r]]
    /\ handed' = [handed EXCEPT ![Host] = {}]
    /\ UNCHANGED <<mod, rec, junk, saves, loads, uaf, offMain, stale, written, writtenDel, file, saveRev, missed>>

\* A game says hello to the restarted server with the count its world holds. A count past the session's log is told
\* ("has container changes up to #n, the session only m; the last ones weren't saved", Server.cpp) and counted again from
\* there; a count within the log is taken as it is.
Hello(g) ==
    /\ hello[g] /\ ServerUp /\ ph[g] = "play"
    /\ hello' = [hello EXCEPT ![g] = FALSE]
    /\ missed' = [missed EXCEPT ![g] = @ \/ (applied[g] > atRestart /\ applied[g] <= srv)]
    /\ applied' = [applied EXCEPT ![g] = IF @ > srv THEN srv ELSE @]
    /\ UNCHANGED <<refVars, gameVars, srv, file, req, saveRev, restarts, atRestart>>

-----------------------------------------------------------------------------
Next ==
    \/ \E r \in Refs : CellDrop(r) \/ Release(r) \/ Change(r) \/ Leave(r) \/ Resolve(r) \/ Keep(r) \/ Look(r) \/ Use(r)
    \/ \E g \in Games :
          \/ LoadingStarts(g) \/ LoadingEnds(g) \/ Frame(g) \/ FrameEnds(g)
          \/ \E k \in Kinds : Begin(g, k)
          \/ Take(g) \/ Timeout(g) \/ SaveBegins(g) \/ KeepDone(g) \/ Pick(g) \/ SweepDone(g) \/ Request(g)
          \/ Write(g) \/ WriteEnd(g) \/ Fail(g) \/ Post(g) \/ Load(g)
          \/ Make(g) \/ Apply(g) \/ Hello(g)
    \/ FileWrite \/ Restart

Spec == Init /\ [][Next]_vars

Symmetry == Permutations(Joiners)

-----------------------------------------------------------------------------
(* ---- properties ---- *)

TypeOK ==
    /\ \A r \in Refs :
          /\ life[r] \in {"live", "freed", "gone"} /\ mod[r] \in {"in", "grave", "del"}
          /\ sw[r] \in {"none", "picked", "ptr"}
          /\ {cell[r], dying[r], rec[r], bit[r], inMap[r], orphan[r], junk[r], kept[r], held[r], pin[r], todo[r], got[r]} \subseteq BOOLEAN
          /\ held[r] => life[r] = "live"
    /\ \A g \in Games :
          /\ ph[g] \in {"play", "pre", "write", "post", "off"} /\ kind[g] \in AllKinds \cup {"none"}
          /\ worker[g] \in {"main", "save", "none"}
          /\ step[g] \in {"posted", "begin", "keep", "pick", "look", "request", "done", "none"}
          /\ written[g] \subseteq Ours(g) /\ writtenDel[g] \subseteq written[g]
          /\ handed[g] \subseteq Ours(g) /\ stale[g] \in BOOLEAN
    /\ srv \in 0..MaxChanges /\ file \in 0..MaxChanges

\* No entry of the forms' map points at freed memory (the next sweep, or anything else walking the map, would call into it).
NoDanglingForm == \A r \in Refs : inMap[r] => life[r] = "live"
\* No game calls into freed memory from the save path (GitHub #756), nor as a load looks forms up by id (#829).
NoCrash == \A g \in Games : ~crashed[g]
\* Our code never writes into freed memory (TakeFlagsOff's flag write on a dangling entry before 764: heap damage, a
\* crash later and elsewhere).
NoFreedWrite == \A g \in Games : ~uaf[g]
\* No ref of ours is written into a save as deleted (cde33b6: one comes back from the save in no cell, and every later
\* save crashes on it).
NoDeletedKeptRef == \A g \in Games : writtenDel[g] = {}
\* Nothing of ours is written into a save at all (a stand-in written comes back from it broken: SaveGuard.h).
NoOursWritten == \A g \in Games : written[g] = {}
\* Bit 14 is on a live ref only while its save is under way, or until the next frame takes it off when the save's end
\* came off the main thread or not at all (due); and only ever on one in the book (so the next TakeFlagsOff clears it).
FlagCleared ==
    \A g \in Games : \A r \in Ours(g) :
        bit[r] /\ life[r] = "live" => kept[r] /\ (ph[g] \in {"pre", "write", "post"} \/ due[g])
\* A ref of ours is destroyed only on the main thread (or by a load), never by our release on the save thread.
FreedOnMain == \A g \in Games : ~offMain[g]
\* No hold of ours handed to the main thread outlives a load: it would be let go of in the load's world, past
\* RevertAllChanges, the id reset and DespawnAll.
NoHoldIntoLoad == \A g \in Games : ~stale[g]
\* After a restart of the host, no game holds changes the session lost without being told so (its count past the log).
SessionMatchesSave == \A g \in Games : ~missed[g]
=============================================================================
