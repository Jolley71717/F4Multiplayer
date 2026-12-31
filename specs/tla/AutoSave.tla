------------------------------ MODULE AutoSave ------------------------------
(***************************************************************************)
(* The mod's own autosaves, and the game's, in one game (src/game/          *)
(* AutoSaveRules.h, src/game/AutoSave.cpp, src/game/Party.cpp's landing,   *)
(* src/game/TeleportRules.h, src/game/Downed.cpp, src/game/DownRules.h).    *)
(*                                                                          *)
(* A death loads the newest save. The mod asks the game for an autosave    *)
(* when the player lands after a teleport that is travel (the teleport     *)
(* key's coc, cow or far SetPosition), when the player's own bSaveOnTravel *)
(* is on, and on going down with the host's bSaveOnDown (and revives left, *)
(* no cooldown: DownRules::AsksForDownSave). Never in Survival, never of a  *)
(* dead player, no travel autosave of a downed one, none within MIN_GAP of *)
(* the last save of any kind. The engine makes an autosave asked for at    *)
(* its next chance (one bit in BGSSaveLoadManager::queuedTasks, the game's  *)
(* own autosaves share it), which may be later: in a fight, say. The mod   *)
(* takes that bit back when the player goes down, bleeds out, and every    *)
(* frame while dead. While the player is down the save gate refuses every *)
(* save but the rule's own autosave (AutoSaveRules::SaveGate, AutoSave.cpp  *)
(* GateAsk, inside the engine's SaveGame).                                  *)
(*                                                                          *)
(* The game's own autosaves (the timed one on opening the Pip-Boy or the   *)
(* pause menu, sleep and wait, load doors and fast travel) and the         *)
(* player's own saves are the environment, as are fights, going down,      *)
(* deaths and the load a death makes. A host and a joiner follow the same  *)
(* rules (the host's bSaveOnDown reaches both through the session's rules; *)
(* AutoSave reads no role), so one game is modelled. Time is in ticks:     *)
(* Gap stands for MIN_GAP (60 s) and Answer for ANSWER_TIME (10 s); the    *)
(* properties need only Answer < Gap.                                       *)
(*                                                                          *)
(* SaveGuard does not apply here: every save, the mod's autosaves too,     *)
(* goes through the same kPreSaveGame work (main.cpp), where SaveGuard     *)
(* keeps the stand-ins out of it (SavePath.tla).                            *)
(*                                                                          *)
(* README.md maps every variable and action to the code.                   *)
(***************************************************************************)
EXTENDS Integers, TLC

CONSTANTS
    Gap,             \* MIN_GAP, in ticks
    Answer,          \* ANSWER_TIME, in ticks (Answer < Gap)
    MaxTime,         \* ticks in a behaviour
    MaxTeleports,    \* teleports in a behaviour
    MaxDowns,        \* times the player goes down
    MaxDeaths,       \* deaths (each followed by the load of the newest save)
    MaxGameSaves,    \* the game's own autosaves asked for
    MaxPlayerSaves,  \* the player's own saves (quicksaves, saves from the menu)
    InCollection,    \* TRUE: the game's Prefs collection holds bSaveOnTravel (its bare name), so the plugin reads the game's value
    SetIni,          \* TRUE: a console setini may turn bSaveOnTravel off in the game's memory only (the rig does)
    MenuWhileDown,   \* TRUE: the game may ask for its own autosave while the player is down (the pause menu, the Pip-Boy)
    EngineSavesDead, \* TRUE: the engine may begin an autosave it holds in the frame the player died, before the plugin's frame
    Fixes            \* suggested fixes (README): a subset of {"attribute", "settled", "deathevent"}; {} is the code (the old "downhold"
                     \* is the code now: the save gate)

ASSUME Answer < Gap

Mod == {"teleport", "down"}  \* the mod's own requests (AutoSaveRules::Why)
None == -1
Cap(d) == IF d >= Gap THEN Gap ELSE d

VARIABLES
    now,         \* the clock, in ticks
    life,        \* the player: "up", "down" (Downed::IsDown), "dead"
    combat,      \* the engine holds its queued autosave (a fight, or anything else that puts it off)
    survival,    \* Survival difficulty
    rule,        \* going down asks for the autosave (DownRules::AsksForDownSave: bSaveOnDown, revives left, no cooldown)
    travelMem,   \* the player's travel autosave setting as the game has it in memory (what its own fast travel follows)
    travelFile,  \* the same in Fallout4Prefs.ini
    landing,     \* a teleport being landed (TeleportRules::Landing): "none", "travel", "hop"
    asked,       \* the Book's request not begun yet (Book::asked): "none", "teleport", "down"
    askedAt,     \* when it was asked (Book::askedAt)
    lastSave,    \* when the last save of any kind began (Book::lastSave), None before the first
    lastOurs,    \* when the last save the mod asked for began (the model's, for OursApart), None before the first
    bit,         \* the engine's queued autosave (BGSSaveLoadManager::queuedTasks' kAutoSave bit)
    bitFrom,     \* who asked for it (the model's): a subset of {"teleport", "down", "game"}
    lastBegun,   \* the last save that began, as the model knows it (below)
    askBad,      \* the mod asked for an autosave the player's settings or the rules forbid (the model's)
    teleports, downs, deaths, gameSaves, playerSaves  \* the bounds' counters

vars == <<now, life, combat, survival, rule, travelMem, travelFile, landing, asked, askedAt, lastSave, lastOurs, bit, bitFrom,
          lastBegun, askBad, teleports, downs, deaths, gameSaves, playerSaves>>

Counters == <<teleports, downs, deaths, gameSaves, playerSaves>>
Book == <<asked, askedAt, lastSave, lastOurs, lastBegun, askBad>>
Engine == <<bit, bitFrom>>
Settings == <<survival, rule, travelMem, travelFile>>

\* A save as it began: an autosave of the engine's queue ("auto") or the player's own ("player"), who asked for it, the
\* player's state then, whose the Book took it for (Book::Began's answer, what the log says), and how long before it the
\* last save of any kind and the last of the mod's began (capped at Gap: far enough).
NoSave == [kind |-> "none", from |-> {}, life |-> "up", why |-> "none", sincePrev |-> Gap, sinceOurs |-> Gap]

TypeOK ==
    /\ now \in 0..MaxTime
    /\ life \in {"up", "down", "dead"}
    /\ {combat, survival, rule, travelMem, travelFile, bit, askBad} \subseteq BOOLEAN
    /\ landing \in {"none", "travel", "hop"}
    /\ asked \in {"none"} \cup Mod
    /\ askedAt \in 0..MaxTime
    /\ lastSave \in {None} \cup 0..MaxTime
    /\ lastOurs \in {None} \cup 0..MaxTime
    /\ bitFrom \subseteq Mod \cup {"game"}
    /\ lastBegun.kind \in {"none", "auto", "player"}

Init ==
    /\ now = 0
    /\ life = "up"
    /\ combat = FALSE
    /\ survival \in BOOLEAN
    /\ rule \in BOOLEAN
    /\ travelMem \in BOOLEAN
    /\ travelFile = travelMem
    /\ landing = "none"
    /\ asked = "none"
    /\ askedAt = 0
    /\ lastSave = None
    /\ lastOurs = None
    /\ bit = FALSE
    /\ bitFrom = {}
    /\ lastBegun = NoSave
    /\ askBad = FALSE
    /\ teleports = 0 /\ downs = 0 /\ deaths = 0 /\ gameSaves = 0 /\ playerSaves = 0

\* AutoSaveRules::Wanted (AutoSaveRules.h 84-97), on the facts AutoSave.cpp read.
Wanted(why, f) ==
    /\ ~f.survival /\ ~f.dead
    /\ IF why = "teleport" THEN f.saveOnTravel /\ ~f.down ELSE f.saveOnDown

\* Book::Ask's answer (AutoSaveRules.h 111-127), with the Book's request (a, aAt) as it is at that moment.
Result(why, f, a, aAt) ==
    IF ~Wanted(why, f) THEN "notWanted"
    ELSE IF a # "none" /\ now - aAt < Answer THEN "waiting"
    ELSE IF lastSave # None /\ now - lastSave < Gap THEN "tooSoon"
    ELSE "yes"

\* What the player's settings and the rules allow, as they are in the game (not as the plugin read them), with the player
\* in state lf.
Allowed(why, lf) == ~survival /\ IF why = "teleport" THEN travelMem /\ lf = "up" ELSE rule /\ lf = "down"

\* AutoSave.cpp's Ask (176-207): the Book's answer, and on kYes the engine asked for an autosave (QueueSaveLoadTask kAutoSave,
\* the bit). (a, aAt) the Book's request and (b, bf) the engine's queue as they are at the moment of asking; lf the player.
DoAsk(why, f, a, aAt, b, bf, lf) ==
    LET r == Result(why, f, a, aAt) IN
    /\ asked' = IF r = "yes" THEN why ELSE a
    /\ askedAt' = IF r = "yes" THEN now ELSE aAt
    /\ bit' = (b \/ r = "yes")
    /\ bitFrom' = IF r = "yes" THEN bf \cup {why} ELSE bf
    /\ askBad' = (askBad \/ (r = "yes" /\ ~Allowed(why, lf)))

\* The setting the plugin reads at a teleport (AutoSave.cpp SaveOnTravel 131-143, ResolveTravel): the game's own when its
\* collections hold it, else Fallout4Prefs.ini's.
ReadTravel == IF InCollection THEN travelMem ELSE travelFile

\* A save begins (main.cpp kPreSaveGame -> AutoSave::OnPreSave 296-308 -> Book::Began 130-139): lastSave, and whose it is.
\* With fix "attribute" an autosave the Book still awaits is the mod's whenever it begins, and the player's own save is
\* never taken for it (Began reads the save's kind from its name, AutoSaveRules::Label). Sets lastBegun, lastSave and
\* lastOurs; asked is the caller's.
Begin(kind, from) ==
    LET ours == IF "attribute" \in Fixes
                    THEN IF kind = "auto" /\ asked # "none" THEN asked ELSE "none"
                    ELSE IF asked # "none" /\ now - askedAt < Answer THEN asked ELSE "none"
    IN
    /\ lastBegun' = [kind |-> kind, from |-> from, life |-> life, why |-> ours,
                     sincePrev |-> IF lastSave = None THEN Gap ELSE Cap(now - lastSave),
                     sinceOurs |-> IF lastOurs = None THEN Gap ELSE Cap(now - lastOurs)]
    /\ lastSave' = now
    /\ lastOurs' = IF from \cap Mod # {} THEN now ELSE lastOurs

-----------------------------------------------------------------------------
\* The environment: time, fights, the player's state, the player's settings.

Tick ==
    /\ now < MaxTime
    /\ now' = now + 1
    /\ UNCHANGED <<life, combat, Settings, landing, Book, Engine, Counters>>

CombatOn ==
    /\ ~combat /\ life # "dead"
    /\ combat' = TRUE
    /\ UNCHANGED <<now, life, Settings, landing, Book, Engine, Counters>>

CombatOff ==
    /\ combat
    /\ combat' = FALSE
    /\ UNCHANGED <<now, life, Settings, landing, Book, Engine, Counters>>

\* The player changes the setting in Settings > Gameplay: the game follows it at once and writes it to its Prefs ini.
SettingsMenu ==
    /\ travelMem' = ~travelMem
    /\ travelFile' = ~travelMem
    /\ UNCHANGED <<now, life, combat, survival, rule, landing, Book, Engine, Counters>>

\* A console setini turns it off in the game's memory only (the rig's rig_autosave_off): the file still says on. This assumes
\* the setini of the bare name reaches the value the Prefs collection holds, which the plugin reads; nothing has read it back
\* yet (README, RigSaves finding 4: the same root).
RigSetIni ==
    /\ SetIni /\ travelMem
    /\ travelMem' = FALSE
    /\ UNCHANGED <<now, life, combat, survival, rule, travelFile, landing, Book, Engine, Counters>>

\* Going down (Downed.cpp 728 -> AutoSave::OnWentDown 250-258): the autosave the engine holds is taken back (TakeBack
\* 213-229: the bit off whoever asked for it, Book::Withdraw), then with the rule the one on going down is asked for.
WentDown ==
    /\ life = "up" /\ downs < MaxDowns
    /\ life' = "down"
    /\ downs' = downs + 1
    /\ IF rule
         THEN DoAsk("down", [survival |-> survival, saveOnTravel |-> FALSE, saveOnDown |-> TRUE, down |-> TRUE, dead |-> FALSE],
                    "none", askedAt, FALSE, {}, "down")
         ELSE /\ asked' = "none" /\ bit' = FALSE /\ bitFrom' = {}
              /\ UNCHANGED <<askedAt, askBad>>
    /\ UNCHANGED <<now, combat, Settings, landing, lastSave, lastOurs, lastBegun, teleports, deaths, gameSaves, playerSaves>>

HelpedUp ==
    /\ life = "down"
    /\ life' = "up"
    /\ UNCHANGED <<now, combat, Settings, landing, Book, Engine, Counters>>

\* The bleed-out (Downed.cpp 795: AutoSave::OnDying 260-263, TakeBack, then player.kill), in one step.
BleedOut ==
    /\ life = "down" /\ deaths < MaxDeaths
    /\ life' = "dead"
    /\ deaths' = deaths + 1
    /\ asked' = "none" /\ bit' = FALSE /\ bitFrom' = {}
    /\ UNCHANGED <<now, combat, Settings, landing, askedAt, lastSave, lastOurs, lastBegun, askBad, teleports, downs, gameSaves, playerSaves>>

\* Killed outright (revives off, a lethal hit in the cooldown): nothing of the mod's runs at the death; AutoSave::Frame takes
\* the held autosave back at its next frame. With fix "deathevent" the player's death event takes it back as it comes.
KilledOutright ==
    /\ life = "up" /\ deaths < MaxDeaths
    /\ life' = "dead"
    /\ deaths' = deaths + 1
    /\ IF "deathevent" \in Fixes
         THEN asked' = "none" /\ bit' = FALSE /\ bitFrom' = {}
         ELSE UNCHANGED <<asked, bit, bitFrom>>
    /\ UNCHANGED <<now, combat, Settings, landing, askedAt, lastSave, lastOurs, lastBegun, askBad, teleports, downs, gameSaves, playerSaves>>

\* The death's load of the newest save: the player is up in it; the landing is called off (Party::OnGameLoaded 1659).
DeathLoad ==
    /\ life = "dead"
    /\ life' = "up"
    /\ combat' = FALSE
    /\ landing' = "none"
    /\ UNCHANGED <<now, Settings, Book, Engine, Counters>>

-----------------------------------------------------------------------------
\* The teleport key and its landing (Party.cpp).

\* A teleport to a friend (Party.cpp 1515-1531, FinishTeleport 1083): an earlier landing is called off, a new one begins;
\* travel (AutoSaveRules::TeleportIsTravel, or the far SetPosition after a cow) or a hop. Not while down or dead (the key is
\* refused, and FinishTeleport calls the move off).
Teleport ==
    /\ life = "up" /\ teleports < MaxTeleports
    /\ teleports' = teleports + 1
    /\ landing' \in {"travel", "hop"}
    /\ UNCHANGED <<now, life, combat, Settings, Book, Engine, deaths, downs, gameSaves, playerSaves>>

\* The landing (Party.cpp Land 1006-1046, TeleportRules::Landing::Update): the player down or dead is kNoSave; standing on
\* the ground (the times are abstracted) a travel asks for the autosave (AutoSave::AfterTeleport 245-248), a hop does not.
Land ==
    /\ landing # "none"
    /\ landing' = "none"
    /\ IF life = "up" /\ landing = "travel"
         THEN DoAsk("teleport", [survival |-> survival, saveOnTravel |-> ReadTravel, saveOnDown |-> FALSE, down |-> FALSE, dead |-> FALSE],
                    asked, askedAt, bit, bitFrom, life)
         ELSE UNCHANGED <<asked, askedAt, bit, bitFrom, askBad>>
    /\ UNCHANGED <<now, life, combat, Settings, lastSave, lastOurs, lastBegun, Counters>>

-----------------------------------------------------------------------------
\* The plugin's frame (Party::Frame -> AutoSave::Frame 265-294): while the player is dead, the held autosave is taken back
\* (TakeBack); then a request not begun in ANSWER_TIME is told once and forgotten (Book::Unanswered 142-149), the engine's
\* bit left as it is. With fix "attribute" a request whose autosave the engine still holds is not forgotten.
Frame ==
    /\ LET dead == life = "dead"
           b == bit /\ ~dead
           a == IF dead THEN "none" ELSE asked
           late == a # "none" /\ now - askedAt >= Answer /\ ("attribute" \notin Fixes \/ ~b)
       IN /\ bit' = b
          /\ bitFrom' = IF dead THEN {} ELSE bitFrom
          /\ asked' = IF late THEN "none" ELSE a
    /\ UNCHANGED <<now, life, combat, Settings, landing, askedAt, lastSave, lastOurs, lastBegun, askBad, Counters>>

-----------------------------------------------------------------------------
\* The game's own saves, and the engine making the autosave it holds.

\* The game asks for an autosave of its own (the timed one as the Pip-Boy or the pause menu opens, sleep or wait, a load door
\* or fast travel): the same bit. Of a player who is down only through a menu (MenuWhileDown); the save gate refuses its
\* save then (EngineSave), unless it rides with the rule's own.
GameAuto ==
    /\ gameSaves < MaxGameSaves
    /\ \/ life = "up"
       \/ life = "down" /\ MenuWhileDown
    /\ gameSaves' = gameSaves + 1
    /\ bit' = TRUE
    /\ bitFrom' = bitFrom \cup {"game"}
    /\ UNCHANGED <<now, life, combat, Settings, landing, Book, teleports, downs, deaths, playerSaves>>

\* The player saves (a quicksave, or the menu's Save): it begins at once, beside the autosave the engine holds. Book::Began
\* forgets the request (with fix "attribute" a player's save leaves it). With fix "settled" an autosave the engine still
\* holds is taken back as any save begins: the save just made is the newest. A player who is down may try (F5, the pause
\* menu, the console): the save gate refuses it (AutoSave.cpp GateAsk: SaveGame makes nothing), and nothing else changes.
PlayerSave ==
    /\ playerSaves < MaxPlayerSaves /\ life # "dead"
    /\ playerSaves' = playerSaves + 1
    /\ IF life = "down"
         THEN UNCHANGED <<Book, Engine>>
         ELSE /\ Begin("player", {})
              /\ IF "settled" \in Fixes /\ bit
                   THEN /\ bit' = FALSE /\ bitFrom' = {}
                        /\ asked' = "none"
                   ELSE /\ UNCHANGED <<bit, bitFrom>>
                        /\ asked' = IF "attribute" \in Fixes THEN asked ELSE "none"
    /\ UNCHANGED <<now, life, combat, Settings, landing, askedAt, askBad, teleports, downs, deaths, gameSaves>>

\* The engine makes the autosave it holds, at its next chance: out of a fight. A dead player's only with EngineSavesDead (the
\* engine's own checks are not known; the plugin's comments assume it may). Of a player who is down, the save gate lets
\* through only the rule's own (AutoSave.cpp GateAsk: SaveHold's grant, given when the rule's is asked for, taken back with
\* the bit, used by the first autosave let through); any other it refuses, and the engine drops the queued task with it
\* (the save manager's update clears its tasks after a commit SaveGame refused). The Book is told nothing then.
EngineSave ==
    /\ bit /\ ~combat
    /\ life # "dead" \/ EngineSavesDead
    /\ IF life = "down" /\ "down" \notin bitFrom
         THEN UNCHANGED <<asked, askedAt, lastSave, lastOurs, lastBegun>>
         ELSE /\ Begin("auto", bitFrom)
              /\ asked' = "none"
    /\ bit' = FALSE
    /\ bitFrom' = {}
    /\ UNCHANGED <<now, life, combat, Settings, landing, askedAt, askBad, Counters>>

Next ==
    \/ Tick \/ CombatOn \/ CombatOff \/ SettingsMenu \/ RigSetIni
    \/ WentDown \/ HelpedUp \/ BleedOut \/ KilledOutright \/ DeathLoad
    \/ Teleport \/ Land \/ Frame
    \/ GameAuto \/ PlayerSave \/ EngineSave

Spec == Init /\ [][Next]_vars

-----------------------------------------------------------------------------
\* Invariants. lastBegun is the save that just began: a bad one is caught in the state it begins in.

\* The mod asks for no autosave the player's settings or the rules forbid: a travel one only with the player's travel setting
\* on (as the game has it), not in Survival, of a player up; the one on going down only with the rule, of a player down.
NoForbiddenAsk == ~askBad

\* No autosave begins of a dead player: the death's load would take it for the newest save.
NoSaveOfDead == lastBegun.kind = "auto" => lastBegun.life # "dead"

\* No travel autosave of a player who is down.
NoTravelSaveDown == "teleport" \in lastBegun.from => lastBegun.life = "up"

\* The only save of a player who is down is the rule's own autosave (bSaveOnDown with revives left): any other, the game's
\* autosave or the player's own quicksave, would stand them up when a bleed-out loads it (Downed::OnGameLoaded), the free
\* revive the rule's limits keep out.
DownSaveByRule == lastBegun.kind # "none" /\ lastBegun.life = "down" => lastBegun.kind = "auto" /\ "down" \in lastBegun.from

\* The mod's autosaves begin at least MIN_GAP apart.
OursApart == lastBegun.from \cap Mod # {} => lastBegun.sinceOurs >= Gap

\* An autosave of the mod's begins at least MIN_GAP after the last save of any kind (AutoSaveRules.h: "none within MIN_GAP
\* of the last save of any kind").
GapAfterAny == lastBegun.from \cap Mod # {} => lastBegun.sincePrev >= Gap

\* The log tells each save rightly: the mod's own as the mod's (and why), any other as the player's or the game's.
Attributed ==
    /\ (lastBegun.why # "none") = (lastBegun.from \cap Mod # {})
    /\ lastBegun.why # "none" => lastBegun.why \in lastBegun.from

=============================================================================
