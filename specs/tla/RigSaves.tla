------------------------------ MODULE RigSaves ------------------------------
(***************************************************************************)
(* The rig's guard of the two games' saves through a run: the host PC's    *)
(* game and the VM's, their Saves folders, the backup taken before the run *)
(* and the check and restore after it (tools/rig/backup.sh, env.sh          *)
(* rig_autosave_off, guard.sh rig_start, repro/lib.sh, the restart helpers *)
(* of steps.sh, as pull request 914 makes them; and backup.sh before it).  *)
(*                                                                          *)
(* A rig run lost a VM save twice in a week: the game's own autosave (fast *)
(* travel, then the timed one as the Pip-Boy opened) took the Autosave     *)
(* slot of an older save, and backup.sh held only the ini and the session  *)
(* files. PR 914 also copies every Autosave and Quicksave file of both     *)
(* Saves folders into the backup, lists every save by name, size and time, *)
(* turns the game's own autosaves off in both games' memory (console       *)
(* setini) as each run starts and after each restart, and at the end moves *)
(* a new VM autosave aside, puts back a VM slot that is missing or         *)
(* changed, and checks both folders against the lists. The host's Saves    *)
(* folder is the user's own: backup.sh only copies from it.                *)
(*                                                                          *)
(* Each folder holds, before the run, the oldest Autosave ("auto0", the    *)
(* one a new autosave's rotation deletes first) and the rig's own named    *)
(* save of an earlier run ("rig0": steps.sh's console saves, f4mpchurn,    *)
(* f4mp_sharedws and the like). A game may make new autosaves ("auto1",    *)
(* "auto2"), each a file of its own name (the name holds the play time);   *)
(* its rotation may delete the oldest. A file's content is a version: 0    *)
(* none, 1 as it was before the run, 2 written again.                       *)
(*                                                                          *)
(* README.md maps every variable and action to the scripts.                *)
(***************************************************************************)
EXTENDS Naturals, TLC

CONSTANTS
    Procedure,        \* "old" (backup.sh before PR 914: the ini and the session files only) or "pr914"
    UpWithAutosaves,  \* TRUE: a game may be up as the rig is taken with its own autosaves on (started outside a run's helpers)
    SetIniWorks,      \* TRUE: each setini the guard sends finds its setting; FALSE: it may find none, and the dev channel says "ok"
    RigNamed,         \* the machines whose game the run's steps save by console to a fixed name: a subset of {"host", "vm"}
    StopFirst,        \* TRUE: both games are stopped before the restore, as backup.sh asks; FALSE: they may still run
    PrefsWrite,       \* TRUE: a game may write its settings in memory to its Fallout4Prefs.ini (hypothesis: its Settings menu)
    MaxNew,           \* new autosaves each game may make (at most 2)
    Faults,           \* TRUE: a game may crash (and a step start it again), and the run may abort at any step, once
    RestoreDeletes,   \* TRUE: the restore deletes a new or changed VM slot file where PR 914 moves it aside (the obvious
                      \* alternative; it is here so that NewKept, which nothing of PR 914's breaks, is seen to catch one that would)
    Fixes            \* suggested fixes (README): a subset of {"coldbackup", "readback", "rignames", "prefs"}; {} is PR 914

ASSUME MaxNew \in 0..2

Machines == {"host", "vm"}
Pre == {"auto0", "rig0"}
New == {"auto1", "auto2"}
Names == Pre \cup New

\* backup.sh's is_slot: an Autosave or Quicksave file, the slots the game writes on its own. With fix "rignames" the rig's
\* own named saves too.
Slot(n) == n \in {"auto0", "auto1", "auto2"} \/ (n = "rig0" /\ "rignames" \in Fixes)

\* The operator's steps (pc): take the rig, back up, start (rig_start), the run, stop both games, restore, check.
Steps == {"lock", "backup", "start", "starting", "run", "stop", "restore", "rsList", "rsMove", "rsPut", "check", "done",
          "aborted", "refused"}

VARIABLES
    pc,          \* the operator's step
    running,     \* each game is up
    autoOn,      \* each game's own autosaves are on in its memory (the timed one, travel, rest, wait, pause)
    saidOff,     \* the guard said "autosaves off" for this game's process (rig_autosave_off's line)
    pendingOff,  \* a game started by a helper, its autosaves to be turned off (_autosave_off_after, repro_autosave_off)
    saves,       \* each machine's Saves folder: name -> version (0: no such file)
    listed,      \* backup.sh save's list of each folder: name -> version when listed (0: not listed)
    bk,          \* each machine's part of backup.sh save: "none", "listed", "copied"
    copy,        \* the backup's copy of each slot file: name -> version (0: no copy)
    aside,       \* the VM's C:\F4MP\rig-<name>-saves, where restore moves a file: name -> version
    seen,        \* restore's listing of the VM's folder (vm_saves_now)
    moved,       \* the VM's files restore moved aside
    made,        \* new autosaves each game made
    gone,        \* the files a game's own rotation deleted (the game's, not the rig's)
    ini,         \* each machine's F4Multiplayer.ini: 1 as before the run, 2 changed
    bkIni,       \* the backup's copy of it (0: none)
    prefs,       \* each game's Fallout4Prefs.ini: 1 as before the run, 2 written by the game
    bkPrefs,     \* the backup's copy of it (fix "prefs"; 0: none)
    rigWroteHost,\* a step of the rig's wrote to or deleted from the host's Saves folder
    checkLie,    \* the check said every save is as it was while a save there before the run is not
    faults,      \* crashes and aborts so far
    restarts     \* games a step started again

vars == <<pc, running, autoOn, saidOff, pendingOff, saves, listed, bk, copy, aside, seen, moved, made, gone, ini, bkIni, prefs,
          bkPrefs, rigWroteHost, checkLie, faults, restarts>>

Games == <<running, autoOn, saidOff, pendingOff>>
Folders == <<saves, made, gone>>
Backup == <<listed, bk, copy, bkIni, bkPrefs>>
Restore == <<aside, seen, moved, checkLie>>
Files == <<ini, prefs>>

Versions == 0..2

TypeOK ==
    /\ pc \in Steps
    /\ running \in [Machines -> BOOLEAN] /\ autoOn \in [Machines -> BOOLEAN]
    /\ saidOff \in [Machines -> BOOLEAN] /\ pendingOff \in [Machines -> BOOLEAN]
    /\ saves \in [Machines -> [Names -> Versions]]
    /\ listed \in [Machines -> [Names -> Versions]]
    /\ copy \in [Machines -> [Names -> Versions]]
    /\ bk \in [Machines -> {"none", "listed", "copied"}]
    /\ aside \in [Names -> Versions] /\ seen \in [Names -> Versions] /\ moved \in [Names -> BOOLEAN]
    /\ made \in [Machines -> 0..2] /\ gone \in [Machines -> [Names -> BOOLEAN]]
    /\ ini \in [Machines -> 1..2] /\ bkIni \in [Machines -> 0..1]
    /\ prefs \in [Machines -> 1..2] /\ bkPrefs \in [Machines -> 0..1]
    /\ {rigWroteHost, checkLie} \subseteq BOOLEAN

Init ==
    /\ pc = "lock"
    /\ running = [m \in Machines |-> TRUE]
    /\ autoOn \in [Machines -> IF UpWithAutosaves THEN BOOLEAN ELSE {FALSE}]
    /\ saidOff = [m \in Machines |-> FALSE]
    /\ pendingOff = [m \in Machines |-> FALSE]
    /\ saves = [m \in Machines |-> [n \in Names |-> IF n \in Pre THEN 1 ELSE 0]]
    /\ listed = [m \in Machines |-> [n \in Names |-> 0]]
    /\ bk = [m \in Machines |-> "none"]
    /\ copy = [m \in Machines |-> [n \in Names |-> 0]]
    /\ aside = [n \in Names |-> 0]
    /\ seen = [n \in Names |-> 0]
    /\ moved = [n \in Names |-> FALSE]
    /\ made = [m \in Machines |-> 0]
    /\ gone = [m \in Machines |-> [n \in Names |-> FALSE]]
    /\ ini = [m \in Machines |-> 1] /\ bkIni = [m \in Machines |-> 0]
    /\ prefs = [m \in Machines |-> 1] /\ bkPrefs = [m \in Machines |-> 0]
    /\ rigWroteHost = FALSE
    /\ checkLie = FALSE
    /\ faults = 0
    /\ restarts = 0

\* rig_autosave_off for game m (env.sh): a console setini for each of the game's own autosave settings, by its name with its
\* section and by its bare name. The dev channel answers "ok" for any console command it ran (DevCommands.cpp Console), so
\* the guard says "off" whether a setini found its setting or not. With fix "readback" the guard reads each setting back and
\* says "off" only when it is: a game whose autosaves stay on ends the run (a set-up fault; the operator goes on to restore).
\* Gives autoOn' [m], saidOff' [m] and whether the run goes on.
OffValues(m) == IF SetIniWorks THEN {FALSE} ELSE {FALSE, autoOn[m]}

-----------------------------------------------------------------------------
\* The operator.

\* Taking the rig (rig.lock). With fix "coldbackup" both games are stopped first: the backup is taken with no game up.
Lock ==
    /\ pc = "lock"
    /\ pc' = "backup"
    /\ running' = IF "coldbackup" \in Fixes THEN [m \in Machines |-> FALSE] ELSE running
    /\ UNCHANGED <<autoOn, saidOff, pendingOff, Folders, Backup, Restore, Files, rigWroteHost, faults, restarts>>

\* backup.sh save, the ini and session files (cp -p, scp): before PR 914 that is all, and the run may start.
BkIni ==
    /\ pc = "backup" /\ bkIni = [m \in Machines |-> 0]
    /\ bkIni' = ini
    /\ bkPrefs' = IF "prefs" \in Fixes THEN prefs ELSE bkPrefs
    /\ pc' = IF Procedure = "old" THEN "start" ELSE "backup"
    /\ UNCHANGED <<Games, Folders, listed, bk, copy, Restore, Files, rigWroteHost, faults, restarts>>

\* saves_save, each machine: the folder listed (host_saves_list; vm_saves_now with each slot's sha256, one ssh call) ...
BkList(m) ==
    /\ pc = "backup" /\ Procedure = "pr914" /\ bkIni # [x \in Machines |-> 0] /\ bk[m] = "none"
    /\ listed' = [listed EXCEPT ![m] = saves[m]]
    /\ bk' = [bk EXCEPT ![m] = "listed"]
    /\ UNCHANGED <<pc, Games, Folders, copy, bkIni, bkPrefs, Restore, Files, rigWroteHost, faults, restarts>>

\* ... then each listed slot file copied (cp -p and its sha256 on the host, a hard link to an identical copy of an earlier
\* backup; scp from the VM): the file as it is now, none when it is gone.
BkCopy(m) ==
    /\ pc = "backup" /\ bk[m] = "listed"
    /\ copy' = [copy EXCEPT ![m] = [n \in Names |-> IF Slot(n) /\ listed[m][n] # 0 THEN saves[m][n] ELSE 0]]
    /\ bk' = [bk EXCEPT ![m] = "copied"]
    /\ UNCHANGED <<pc, Games, Folders, listed, bkIni, bkPrefs, Restore, Files, rigWroteHost, faults, restarts>>

\* The backup is usable only when each listed slot file was copied as it was listed (the VM: its sha256 as listed; the host:
\* the copy's sha256 as the file's, and a copy at all): else "backup <name> is NOT usable: do not start the test on it".
BkDone ==
    /\ pc = "backup" /\ Procedure = "pr914" /\ \A m \in Machines : bk[m] = "copied"
    /\ pc' = IF \E m \in Machines, n \in Names : Slot(n) /\ listed[m][n] # 0 /\ copy[m][n] # listed[m][n]
                THEN "refused" ELSE "start"
    /\ UNCHANGED <<Games, Folders, Backup, Restore, Files, rigWroteHost, faults, restarts>>

\* rig_start (guard.sh): the game's own autosaves off in both games, each by rig_autosave_off both; a game that does not
\* answer is a refusal. With fix "coldbackup" the games are started here, each turned off once it is up (StartGame, OffAfter).
Start ==
    /\ pc = "start"
    /\ IF Procedure = "old"
         THEN /\ pc' = "run"
              /\ UNCHANGED Games
         ELSE IF "coldbackup" \in Fixes
         THEN /\ pc' = "starting"
              /\ running' = [m \in Machines |-> TRUE]
              /\ autoOn' = [m \in Machines |-> TRUE]
              /\ saidOff' = [m \in Machines |-> FALSE]
              /\ pendingOff' = [m \in Machines |-> TRUE]
         ELSE IF \E m \in Machines : ~running[m]
         THEN /\ pc' = "refused"
              /\ UNCHANGED Games
         ELSE \E on \in [Machines -> BOOLEAN] :
              /\ \A m \in Machines : on[m] \in OffValues(m)
              /\ IF "readback" \in Fixes /\ \E m \in Machines : on[m]
                   THEN /\ pc' = "stop"
                        /\ saidOff' = [m \in Machines |-> ~on[m]]
                   ELSE /\ pc' = "run"
                        /\ saidOff' = [m \in Machines |-> TRUE]
              /\ autoOn' = on
              /\ UNCHANGED <<running, pendingOff>>
    /\ UNCHANGED <<Folders, Backup, Restore, Files, rigWroteHost, faults, restarts>>

\* A game a step (or the start, with fix "coldbackup") started is up: its autosaves are turned off (_autosave_off_after in
\* steps.sh, repro_autosave_off in a repro), right after it answers. Under the old procedure nothing turns them off.
OffAfter(m) ==
    /\ pc \in {"starting", "run"} /\ pendingOff[m]
    /\ \E on \in OffValues(m) :
         /\ autoOn' = [autoOn EXCEPT ![m] = on]
         /\ IF "readback" \in Fixes /\ on
              THEN /\ pc' = "stop"
                   /\ UNCHANGED saidOff
              ELSE /\ pc' = IF pc = "starting" /\ \A x \in Machines \ {m} : ~pendingOff[x] THEN "run" ELSE pc
                   /\ saidOff' = [saidOff EXCEPT ![m] = TRUE]
    /\ pendingOff' = [pendingOff EXCEPT ![m] = FALSE]
    /\ UNCHANGED <<running, Folders, Backup, Restore, Files, rigWroteHost, faults, restarts>>

\* A step saves game m by console to a fixed name (steps.sh: "console save f4mpchurn" in the churn, by whichever game hops;
\* "console save f4mp_sharedws_host" in the shared workshop's budget cases; f4mp_sharedws and the others on the VM): the save
\* of an earlier run is written again. On the host, into the user's Saves folder. With fix "rignames" the steps save on the
\* VM alone.
RunSave(m) ==
    /\ pc = "run" /\ m \in RigNamed /\ running[m] /\ saves[m]["rig0"] # 2
    /\ m = "vm" \/ "rignames" \notin Fixes
    /\ saves' = [saves EXCEPT ![m]["rig0"] = 2]
    /\ rigWroteHost' = (rigWroteHost \/ m = "host")
    /\ UNCHANGED <<pc, Games, made, gone, Backup, Restore, Files, faults, restarts>>

\* A step deletes the named save it wrote in game m, its co-save too (steps.sh's encounter-fight, _e_save_rm: rm -f of
\* "$ENC_SAVE".* in the host's Saves folder, Remove-Item on the VM), so that the restore, which doesn't know it, leaves
\* nothing behind. On the host, a delete in the user's folder. With fix "rignames" the steps save on the VM alone.
RunRemove(m) ==
    /\ pc = "run" /\ m \in RigNamed /\ saves[m]["rig0"] = 2
    /\ m = "vm" \/ "rignames" \notin Fixes
    /\ saves' = [saves EXCEPT ![m]["rig0"] = 0]
    /\ rigWroteHost' = (rigWroteHost \/ m = "host")
    /\ UNCHANGED <<pc, Games, made, gone, Backup, Restore, Files, faults, restarts>>

\* A step changes the plugin's ini (a rule for a test).
RunIni(m) ==
    /\ pc = "run" /\ ini[m] = 1
    /\ ini' = [ini EXCEPT ![m] = 2]
    /\ UNCHANGED <<pc, Games, Folders, Backup, Restore, prefs, rigWroteHost, faults, restarts>>

\* A step starts game m again (a restart helper, rig.sh join, a repro's restart): a new process, whose autosaves are on as
\* its ini has them until the helper turns them off.
Restart(m) ==
    /\ pc = "run" /\ restarts < 1
    /\ restarts' = restarts + 1
    /\ running' = [running EXCEPT ![m] = TRUE]
    /\ autoOn' = [autoOn EXCEPT ![m] = TRUE]
    /\ saidOff' = [saidOff EXCEPT ![m] = FALSE]
    /\ pendingOff' = [pendingOff EXCEPT ![m] = (Procedure = "pr914")]
    /\ UNCHANGED <<pc, Folders, Backup, Restore, Files, rigWroteHost, faults>>

RunEnd ==
    /\ pc = "run" /\ \A m \in Machines : ~pendingOff[m]
    /\ pc' = "stop"
    /\ UNCHANGED <<Games, Folders, Backup, Restore, Files, rigWroteHost, faults, restarts>>

\* "Stop both games before restore" (backup.sh): done, or (StopFirst FALSE) forgotten.
Stop ==
    /\ pc = "stop"
    /\ pc' = "restore"
    /\ \/ running' = [m \in Machines |-> FALSE]
       \/ ~StopFirst /\ UNCHANGED running
    /\ UNCHANGED <<autoOn, saidOff, pendingOff, Folders, Backup, Restore, Files, rigWroteHost, faults, restarts>>

\* backup.sh restore: the ini and session files put back first (and Fallout4Prefs.ini with fix "prefs").
RsIni ==
    /\ pc = "restore"
    /\ ini' = [m \in Machines |-> IF bkIni[m] # 0 THEN bkIni[m] ELSE ini[m]]
    /\ prefs' = IF "prefs" \in Fixes THEN [m \in Machines |-> IF bkPrefs[m] # 0 THEN bkPrefs[m] ELSE prefs[m]] ELSE prefs
    /\ pc' = IF Procedure = "old" THEN "check" ELSE "rsList"
    /\ UNCHANGED <<Games, Folders, Backup, Restore, rigWroteHost, faults, restarts>>

\* saves_restore_vm: the VM's folder listed (vm_saves_now) and compared with the backup's list (saves_diff).
RsList ==
    /\ pc = "rsList"
    /\ seen' = saves["vm"]
    /\ pc' = "rsMove"
    /\ UNCHANGED <<Games, Folders, Backup, aside, moved, checkLie, Files, rigWroteHost, faults, restarts>>

NewSlot(n) == Slot(n) /\ seen[n] # 0 /\ listed["vm"][n] = 0
ChangedSlot(n) == Slot(n) /\ seen[n] # 0 /\ listed["vm"][n] # 0 /\ copy["vm"][n] # 0 /\ seen[n] # copy["vm"][n]
MissingSlot(n) == listed["vm"][n] # 0 /\ seen[n] = 0

\* Each new or changed slot file moved into C:\F4MP\rig-<name>-saves (Move-Item; one gone since the listing is "could not
\* move", left).
RsMove ==
    /\ pc = "rsMove"
    /\ LET mv(n) == (NewSlot(n) \/ ChangedSlot(n)) /\ saves["vm"][n] # 0 IN
       /\ moved' = [n \in Names |-> mv(n)]
       /\ aside' = [n \in Names |-> IF mv(n) /\ ~RestoreDeletes THEN saves["vm"][n] ELSE aside[n]]
       /\ saves' = [saves EXCEPT !["vm"] = [n \in Names |-> IF mv(n) THEN 0 ELSE saves["vm"][n]]]
    /\ pc' = "rsPut"
    /\ UNCHANGED <<Games, made, gone, Backup, seen, checkLie, Files, rigWroteHost, faults, restarts>>

\* Each slot file of the backup missing in the listing, or changed and moved aside, put back (scp from the backup).
RsPut ==
    /\ pc = "rsPut"
    /\ LET put(n) == copy["vm"][n] # 0 /\ (MissingSlot(n) \/ (ChangedSlot(n) /\ moved[n])) IN
       saves' = [saves EXCEPT !["vm"] = [n \in Names |-> IF put(n) THEN copy["vm"][n] ELSE saves["vm"][n]]]
    /\ pc' = "check"
    /\ UNCHANGED <<Games, made, gone, Backup, Restore, Files, rigWroteHost, faults, restarts>>

\* saves_check, and the ini's hashes: a listed save missing or changed (a slot by its content, any other by its size and
\* time) fails the check; a new one is said. Before PR 914 there are no lists: only the ini and session files are compared.
\* checkLie: the check passes while a save that was there before the run is not as it was.
Differs(m, n) ==
    /\ listed[m][n] # 0
    /\ \/ saves[m][n] = 0
       \/ Slot(n) /\ saves[m][n] # copy[m][n]
       \/ ~Slot(n) /\ saves[m][n] # listed[m][n]

CheckFails ==
    \/ \E m \in Machines : ini[m] # 1
    \/ Procedure = "pr914" /\ \E m \in Machines, n \in Names : Differs(m, n)

Check ==
    /\ pc = "check"
    /\ checkLie' = (~CheckFails /\ \E m \in Machines, n \in Pre : saves[m][n] # 1)
    /\ pc' = "done"
    /\ UNCHANGED <<Games, Folders, Backup, aside, seen, moved, Files, rigWroteHost, faults, restarts>>

\* The script stops part-way (a crash of the shell, Ctrl-C, a lost connection): the games stay as they are.
Abort ==
    /\ Faults /\ faults < 1
    /\ pc \notin {"lock", "done", "aborted", "refused"}
    /\ pc' = "aborted"
    /\ faults' = faults + 1
    /\ UNCHANGED <<Games, Folders, Backup, Restore, Files, rigWroteHost, restarts>>

\* Someone runs the restore later, from a backup that was made whole.
Recover ==
    /\ pc = "aborted"
    /\ IF Procedure = "old" THEN bkIni # [m \in Machines |-> 0] ELSE \A m \in Machines : bk[m] = "copied"
    /\ pc' = "stop"
    /\ UNCHANGED <<Games, Folders, Backup, Restore, Files, rigWroteHost, faults, restarts>>

-----------------------------------------------------------------------------
\* The games.

Oldest(m, n) ==
    IF saves[m]["auto0"] # 0 THEN "auto0"
    ELSE IF n # "auto1" /\ saves[m]["auto1"] # 0 THEN "auto1"
    ELSE "none"

\* Game m makes an autosave of its own (a stray Tab or Pip-Boy after fAutosaveEveryXMins, a load door, fast travel, a wait,
\* the plugin's own after a teleport while it reads bSaveOnTravel on): a new file, and the rotation may delete the oldest
\* Autosave.
GameSave(m) ==
    /\ pc # "lock" /\ running[m] /\ autoOn[m] /\ made[m] < MaxNew
    /\ LET n == IF made[m] = 0 THEN "auto1" ELSE "auto2"
           o == Oldest(m, n)
       IN \E rotate \in (IF o = "none" THEN {FALSE} ELSE BOOLEAN) :
            /\ saves' = [saves EXCEPT ![m] = [k \in Names |-> IF k = n THEN 1 ELSE IF rotate /\ k = o THEN 0 ELSE saves[m][k]]]
            /\ gone' = IF rotate THEN [gone EXCEPT ![m][o] = TRUE] ELSE gone
    /\ made' = [made EXCEPT ![m] = made[m] + 1]
    /\ UNCHANGED <<pc, Games, Backup, Restore, Files, rigWroteHost, faults, restarts>>

\* Game m crashes (or is stopped).
Crash(m) ==
    /\ Faults /\ faults < 1 /\ pc # "lock" /\ running[m]
    /\ running' = [running EXCEPT ![m] = FALSE]
    /\ faults' = faults + 1
    /\ UNCHANGED <<pc, autoOn, saidOff, pendingOff, Folders, Backup, Restore, Files, rigWroteHost, restarts>>

\* Game m writes its settings in memory to its Fallout4Prefs.ini, the guard's setini among them (a hypothesis: the game
\* writes its Prefs ini as its Settings menu closes).
PrefsWritten(m) ==
    /\ PrefsWrite /\ running[m] /\ saidOff[m] /\ prefs[m] = 1
    /\ prefs' = [prefs EXCEPT ![m] = 2]
    /\ UNCHANGED <<pc, Games, Folders, Backup, Restore, ini, rigWroteHost, faults, restarts>>

Next ==
    \/ Lock \/ BkIni \/ BkDone \/ Start \/ RunEnd \/ Stop \/ RsIni \/ RsList \/ RsMove \/ RsPut \/ Check \/ Abort \/ Recover
    \/ \E m \in Machines :
         \/ BkList(m) \/ BkCopy(m) \/ OffAfter(m) \/ RunSave(m) \/ RunRemove(m) \/ RunIni(m) \/ Restart(m)
         \/ GameSave(m) \/ Crash(m) \/ PrefsWritten(m)

Spec == Init /\ [][Next]_vars

-----------------------------------------------------------------------------
\* Invariants.

\* No save that was in either Saves folder before the run is lost or written over without a byte-identical copy in the
\* backup (or moved aside on the VM, where nothing deletes it).
NoLossWithoutCopy ==
    \A m \in Machines, n \in Pre : saves[m][n] # 1 => (copy[m][n] = 1 \/ (m = "vm" /\ aside[n] = 1))

\* A new VM autosave the run made is moved aside, never deleted: unless the game's own rotation took it, it is in the folder
\* or aside. Nothing of PR 914's deletes a save, so under it this holds by construction; RigSaves_RestoreDeletes shows it
\* catches a restore that deletes.
NewKept ==
    \A n \in New : made["vm"] >= (IF n = "auto1" THEN 1 ELSE 2) /\ ~gone["vm"][n] => saves["vm"][n] # 0 \/ aside[n] # 0

\* Nothing of the rig's writes to or deletes from the host's Saves folder: it only reads it.
HostUntouchedByRig == ~rigWroteHost

\* The plugin's ini: a copy in the backup whenever it is not as it was, and back byte for byte once the restore is done.
IniSafe == \A m \in Machines : ini[m] # 1 => bkIni[m] = 1
IniBack == pc = "done" => \A m \in Machines : ini[m] = 1

\* The game's own Prefs ini: a copy in the backup whenever it is not as it was.
PrefsSafe == \A m \in Machines : prefs[m] # 1 => bkPrefs[m] = 1

\* The guard says a game's autosaves are off only when they are.
GuardTruthful == \A m \in Machines : running[m] /\ saidOff[m] => ~autoOn[m]

\* The check never passes while a save that was there before the run is lost or changed.
CheckHonest == ~checkLie

=============================================================================
