# F4Multiplayer design

## Overview

```
 Player A's game                Session server                    Player B's game
 (F4SE plugin)                  (in the host's game, or           (F4SE plugin)
                                 F4MPServer.exe)
 +------------------+           +------------------------+          +------------------+
 | Session          | --------> | join checks, rate      | <------- | Session          |
 |  RemotePlayers   | <-------- |   limits               | -------> |  RemotePlayers   |
 |  NpcSync         |           | relays player and NPC  |          |  NpcSync         |
 |  WorldSync       |           |   states (60 Hz tick)  |          |  WorldSync       |
 |  QuestSync       |           | keeps the session's    |          |  QuestSync       |
 |  Puppets         |           |   world state          |          |  Puppets         |
 +------------------+           +------------------------+          +------------------+
```

- **Transports:** the server talks to players through `ServerTransport` (`common/Transport.h`), the
  client through `ClientConnection` (`src/net/ClientConnection.h`). Reliable messages are ordered;
  unreliable ones carry player state (30 Hz) and NPC states (20 Hz for NPCs in combat or within 3000
  units of any player, 10 Hz for the rest). The server relays new player states every 16 ms.
  - ENet (UDP, `common/EnetTransport.cpp`) is always on. With Steam it listens on 127.0.0.1 only, for
    the host's own game. A host's allowed addresses (`sAllowedAddresses`, `--allowed-addresses`;
    `common/AddressAllowList.h`, IPv4 addresses and CIDR ranges) are checked at `ENET_EVENT_TYPE_CONNECT`: a peer
    from any other address (loopback is always allowed) is dropped with `enet_peer_disconnect_now`, its data
    `AddressAllowList::REFUSED` (a game that knows it says why and tries again in a minute), before it gets a
    peer id, so none of its packets reaches a decoder. Empty = every address. ENet here is IPv4 only.
  - Steam (`src/steam/`): `ISteamNetworkingMessages` through Valve's relays, addressed by Steam ID
    ("steam:<id>"). Data and control (1-byte keepalive/goodbye) use separate channels per
    direction (0/2 to the server, 1/3 to players). The first keepalive opens a connection, silence
    for 20 s closes it.
- **Steam:** the flat API is resolved at runtime from the game's own `steam_api64.dll` (no SDK files
  in the repo, nothing extra shipped). The host keeps a friends-only lobby and sets rich presence
  `connect`, so friends get "Invite to Game" / "Join Game". Accepting either fires
  `GameLobbyJoinRequested` / `GameRichPresenceJoinRequested`; the player joins the lobby and connects
  to its owner. The host accepts Steam sessions only from lobby members and Steam friends. Callbacks
  are registered with `SteamAPI_RegisterCallback` and dispatched by the game's own
  `SteamAPI_RunCallbacks`.
- **Server:** `common/Server.cpp`, one thread. Joining is checked for the mod's version (the same major.minor, any patch: common/VersionCheck.h), max players
  (default 4), an optional password and, for a hello without a plugin list, a load-order hash that must match the
  session's (with lists, any load order gets in: see Form IDs across load orders).
  Until its welcome a connection is read for its hello only, and a game reads only the answers to its hello (the
  challenge, the wait for the host, a refusal, the plugin table and the welcome): everything else is dropped unread on both
  sides (common/WelcomeGate.h), so a stranger who reaches a forwarded port gets to no handler but the hello's. Over UDP from
  another machine the password is proved, never sent (common/JoinProof.h: an HMAC of a fresh nonce under a PBKDF2 key of
  the password), compared in constant time, and each wrong one makes that address wait before its password is looked at
  again: 1 s, doubling, and from the tenth in a row 10 minutes after each, forgotten after an hour without one or a right one
  (common/JoinGuard.h, in memory only). The log says so when a row starts and when the long waits start, never per guess.
  An answer made from an empty password is refused but isn't a guess: it is what a game joining by address sends before its
  player typed the host's password, and what it sends trying again on its own, since it forgets a typed password the
  server called wrong (src/net/JoinPassword.h). So an honest first try, or a friend at the same address who hasn't typed
  yet, never makes anyone wait.
  The host's own game shows its server a token made for the server's run (`Server::HostToken`, 32 random bytes, in the
  hello's proof), over this machine's loopback; it is never asked for the password. The host's identity alone is not
  proof: a hello with it that doesn't show the token from this machine is refused at once, from anywhere, before
  anything is looked up or changed for it (no player ID, no connection dropped, no question to the host).
  Everyone else is challenged, Steam friends too, and the answer is made from `sPassword` for a Steam friend's server, and
  for a server joined by address only from what was typed for that address (kept in memory, never in the ini). A connection from this
  machine that isn't the host's own game (a tunnel that delivers joiners there, a bot, a second game) is a joiner by
  address with one shared source, so the challenge, the waits, the host's approval and bans hold for it. A ban of a
  joiner by address also bans their address for the server's run (sources are salted per run), since their game picks
  its own identity. A joiner other than the host's game adds at most 64 new plugins to a session's plugin table that has
  some already.
  Connections that don't say Hello within 5 s are dropped. Each player has rate budgets (60 states/s,
  60 NPC state batches/s, 500 events/s).
  What a player may cost the others over a whole run is kept apart from their connection, by Steam ID
  (over UDP, by the identity their game says hello with), so leaving and rejoining doesn't renew it: a
  bucket of three world states refilled one per 10 s (past it a hello, or the world state after a load,
  waits for the refill rather than being refused), shared XP, face changes. Each player but the host has
  a share of each session table (15000 kills, pickups, doors and quest stages, 30000 container changes,
  10000 built objects, of them at most 4000 kept at one settlement's workbench (`--max-share` scales it, 2 in 5), which every other game places as
  copies in one place; `Server::Options`; a fresh session starts them again); the log says once when a
  share is used up and when a table reaches 80% and 100%, and each game's HUD says so once a session
  at 80%.
- **Client:** `src/net/NetClient.cpp` keeps ENet (including DNS lookups) on its own thread, so the
  connection survives loading screens. `src/net/Session.cpp` runs on the game's main thread every
  frame through an F4SE permanent task.
- **Hang watch:** `src/HangWatch.cpp`, one thread. Once a second it asks Windows whether the game's
  window is "not responding" (`IsHungAppWindow`: the main thread hasn't read its messages for 5 s;
  nothing is sent to it, and a minimised game waiting for messages counts as answering). A stall of
  `iHangSeconds` (15; four times that during a save or a load, from F4SE's message before it to the
  one after, and on a loading screen; a stall seen in one of those keeps that limit and is reported
  as one, even if the save ends before the game answers) is logged once with a short report, and the
  recovery is logged too. For the report the watch suspends the main thread just long enough to read its instruction
  pointer and copy the top of its stack (system calls only: the main thread may be stopped holding
  the heap or loader lock), then resumes it and names the instruction and the return addresses it
  finds on the copy as module+offset, from `VirtualQuery` and the image's mapped file name (no
  dbghelp, no loader lock). It then times every thread of the game over half a second
  (`GetThreadTimes` on a Toolhelp thread snapshot) and looks the same way at up to four other threads
  that kept a processor at least half busy meanwhile: a main thread stuck in a wait is waiting for one
  of them (a host froze on 2026-10-11 with the main thread waiting for the physics step while a job
  thread went round an endless loop in Havok on a ragdoll whose bodies had become NaN, which only a
  full dump showed). The report says too how busy the main thread itself was, so a loop of its own
  reads differently from a wait. The report goes to the log and to `F4Multiplayer-hang-<time>.txt` next to
  it (the newest 3 kept, leftovers of an interrupted write removed at start-up); it names modules,
  never paths. A minidump (`.dmp`) is written too only with `bHangDump`: `MiniDumpWriteDump` in the
  hung process suspends every thread and then needs the loader and heap locks, so it can turn a
  freeze the game would have recovered from into a permanent one, and dbghelp may be in use by a
  crash logger. The dump holds file paths and the Windows user name; it is for sending to the
  maintainer privately, never for a public issue. The one game value the watch reads is `Main`'s
  quit flag: once the game is quitting (its shutdown reads no messages for a while) the watch stops.
  The hang watch also scans the whole copied stack (not only the 16 addresses it lists) for the plugin's own
  image and logs "mod frames: none in N return addresses (whole stack)" or "mod frame: #D of N" on each such
  line, so the rig's `hang_check` can judge a stack as deep as the log's list is long.
  The judgement is `src/HangDetector.h`, unit tested.
- **Crash report:** `src/CrashWatch.cpp`, an unhandled-exception filter put in at plugin load (`bCrashReport`), in
  front of whatever filter was there (a crash logger that loaded before the plugin) and handing the exception on to
  it, or to Windows, after. Most players have no crash logger, and a crash left nothing but a log that stops. The
  filter runs on the thread that crashed, whose heap and locks may be the broken thing, so it allocates nothing and
  takes no lock: every buffer, the folder, the log's path and the version were set aside at install, the text is
  built in a fixed buffer (`src/CrashReport.h`, unit tested), modules are named by `VirtualQuery` and the image's
  mapped file name as the hang watch does, and the files are written with `CreateFile`/`WriteFile` (the log through
  a handle of its own; its sink shares the file and flushes every line). The report says the exception and where
  (module+offset), what an access violation read or wrote, the thread (the main one or not), the phase (the hang
  watch's: play, a loading screen, a save, a load), the session (hosting or joined, how many players), how long
  the plugin had been loaded, the return addresses the hang watch's scan finds on the copied stack, and the sixteen
  general registers: a pointer into a module as module+offset, one into other committed memory above 4 GB and a value
  under 0x10000 as they are, anything else only as "not an address", "unmapped" or "memory below 4 GB" (it could be
  a few characters of a name, or an IPv4 address). It goes to `F4Multiplayer-crash-<time>.txt` next to the log (the
  newest 3 kept) and to the log's end; never a path. After both are written, `HeapValidate` checks the process heap
  and one more line says whether it is whole or damaged (a damaged heap points at a stray write elsewhere, as when
  ENet's `enet_host_create` found garbage in memory it had just zeroed, for a player in 0.29.0); not
  with a crash logger loaded (Windows may end a process whose heap it finds damaged, before the logger sees the
  exception) nor under a debugger. A stack
  overflow gets the report without the stack scan (the thread has next to no stack left to run on). A fault inside
  the report itself is caught (`__try`) and the exception goes on as it would have; one report per game. The
  filters are named by module+offset only (at plugin load the one there is `Fallout4.exe+0x22BFFB4`; once the
  game's data is loaded the game has put `Fallout4.exe+0xC3AFC0` in front). `OnDataReady` then reads which crash
  logger's DLL is in (Buffout 4, Addictol, Trainwreck) and, if something put a filter in front of ours, puts ours
  back in front so that one (the displaced filter) still gets the exception after the report. A displaced filter
  may chain back to what it found at its install, ours: that re-entry (a thread-local depth) gets no report and
  never the displaced filter again, only the install-time filter; and should that one come back too (the system's
  `UnhandledExceptionFilter` calls the current filter), the third entry goes to Windows, so the chain ends whatever
  the filters do (`CrashReport::HandOn`, unit tested with fake filters). A second thread that crashes while the
  first writes the report waits up to 5 s for it before handing on. `SetThreadStackGuarantee` keeps 64 KB of the
  main thread's stack for the report after a stack overflow. **With a crash logger loaded the report may not be
  written:** Addictol's vectored handler runs before any filter and ends the process itself (rig, every `crashtest`
  variant: its `crash-*.log`, our WARN, nothing after; the game exits in ~2 s); Buffout 4 is not tested and may do
  the same. The plugin doesn't fight that (a vectored handler of ours couldn't tell a handled exception from an
  unhandled one); the data-ready line says the logger's crash log is to be sent too, with `F4Multiplayer.log`. The
  report is for the players without one, which is most of them (the dev channel's `crashtest` crashes the game on
  purpose to test it).
- **Frame watch:** `src/main.cpp` (`RunFrameWatch`), one thread, the hang watch's complement: the
  main thread answers its window, yet no frame of ours runs. The frame chain (the F4SE task posts a
  frame message once a drawn frame, the window procedure takes it on the main thread, a frame's game
  work runs unless a gate stops it: a frame of ours already under way, the engine's own message pump,
  a loading screen, a save or load) stamps when each link last ran and how the last frame message
  ended. Once a second the watch reads the stamps: when the game is alive (it draws, or the task
  runs) and no game work has run for 15 s (120 s on a loading screen or during a save or load, which
  hold frames by design), it logs which link stopped and why, with where the main thread is (the hang
  report's look at it), again every 60 s while it lasts, and once more when game work runs again. A
  host's game once ran a quarter of an hour that way after a `coc`, its main thread spinning in the
  engine's own message pump (`PositionPlayerJob::Run`, where every frame message is put off), with
  nothing in the log. Two stops it re-arms itself, once a second: the F4SE task not running (it posts
  the frame message in its place) and the window procedure never getting the message (it hooks the
  game's window again should the engine have made a new one). The judgement is
  `src/game/FrameWatch.h`, unit tested; a loading screen the plugin has heard open is diagnosed before the F4SE task is looked at, since the task does not run through a load either. The loading-screen gate, the one gate with no end of its own,
  counts a loading screen as up for at most five minutes (`UiHold::Guard`, `src/game/UiHold.h`). A
  notice goes to the HUD (`SendHUDMessage::ShowHUDMessage`) with no sound name, a null one, as the game's
  own notices (Papyrus `Debug.Notification`, the XP and quest lines) send it. The HUD hands the name to
  `UIUtils::PlayMenuSound` as the notice shows, which looks a sound up by a hash of its editor ID: a null
  name is never looked up, but `""` was (hash 0), and matched any sound record whose editor ID was set
  empty in the player's load order. That sound played on the player and was never stopped: a looping one
  (a generator's hum, rushing water) stacked with every notice until a load (two players' reports, 0.11.2).
  With the null name a notice is silent: the HUD's update (HUDMessages) hands the name to `PlayMenuSound`
  unchecked, which returns at once for null, and the message's clip in `HUDMenu.swf` plays nothing. So
  ClickWatch (`src/game/ClickRates.h`) doesn't count notices among the sounds: a friend downed and helped
  up a few times in a row shows several in a few seconds, which it read as a repeating sound.
  `tests/NoticeSoundTests.cpp` keeps every notice on Hud.cpp's null name and every menu sound on a press.
- **Log:** `src/Log.cpp`. CommonLib's `F4SE::Init` opens `F4Multiplayer.log` and empties it; just
  before, `LogRotation::Rotate` (`src/LogRotation.h`, unit tested on real files) moves the last three
  launches' logs to `.1.log`..`.3.log` with `std::filesystem::rename` and error codes, so nothing can
  throw inside the `noexcept` Init (CommonLib's rotating sink throws on a failed rename). A file
  another program holds is not kept, and the log says so. Right after Init a sink wrapping
  CommonLib's runs every line through `Redact::Scrub` (`common/Redact.h`): a SteamID64 becomes a
  per-launch alias (`~` and six hex digits of a salted hash), an IPv4 address loses its last part.
  The server's log function does the same. That is the net; the lines themselves name players by
  ID and accounts by alias, and HUD messages (which name players) are not logged at all. `sLogLevel`
  (info or debug) sets the level; flushing is CommonLib's (every INFO line).
- **Faces:** `src/game/Face.cpp`. Each player sends their character's look once per session
  (kReportFace: head parts, hair colours, the complexion texture set, body-shape triangle, morph
  region sliders, morph sliders by ID, facial bone transforms, tint layers, body tint; the
  complexion and the keyed morph sliders since protocol 32); the server keeps the latest per player
  and tells newcomers. The receiver duplicates the stand-in's base NPC (a settler of the right sex),
  writes the look onto the copy (tint layers are rebuilt by vtable, pointing at the race's template
  entries by uniqueID; a layer whose class isn't its template's, by the template's vtable, is left out:
  FaceHeads::TintFits), takes the settler's face template off it (faceNPC and the "use traits"
  flag: with those the engine loads the settler's baked FaceGen files as the head and looks at
  nothing else) and spawns the stand-in from it. The copy is a runtime form with no FaceGen files.
  The engine asks one function, UsesPreprocessedHead (ID 2209308, +6DF3A0), whether an NPC's head is
  a prebuilt FaceGen nif or is built at runtime from its parts; it answers "runtime" only for the
  player, the chargen NPCs, the spouse and NPCs whose face a save has changed, and "prebuilt" for a
  form with no file, so for our copy it went looking for a nif there is none of and attached no head.
  `Face::Install` (at plugin load) points the six calls to it (in the head task, TESNPC's head part
  update, the FaceGen head data queue, DoOnQueueMe and the head build, twice) at our own check,
  which answers "runtime" for our copies (by address and form ID, in `FaceHeads::Copies`, lock-free
  since the loader threads ask) and passes every other NPC on to the engine's. All six must be
  calls to it as 1.11.240 has them (another plugin's patch at one, or another game version: none is
  patched, and every copy gets the settler's head). `src/game/FaceHeads.h` (game-free, tested) holds
  those rules and which pieces a copy gets; `tools/addrcheck.ps1` checks the six sites. With that,
  `bFriendFaces` is on by default (live 2026-10-18: both directions, a cell change, a save reload, a
  rebuild and a face changed in play), and the dev's `facemask` picks the pieces for an experiment.
  A changed face deletes the stand-in; it respawns with a fresh copy. Copies are never freed (forms
  can't be), and at most 512 a session get their own head (then the settler's).
  The strength the bone sculpt is drawn at (the NPC record's "facial morph intensity") is not a
  field of the NPC but a table the engine keeps by NPC (read by ID 2207416, 1 for an NPC not in it;
  written by ID 2207415). The player's record has none; the two settlers have 1.7 and 1.75 in the
  game's files, and the engine's copy of one NPC's look onto another carries it. A copy with a
  friend's bone sculpt is set to our own player's strength (theirs is the same record with the same
  files loaded, so it is not sent): with the settler's, the same sculpt is drawn that much stronger,
  and a player reported friends' faces narrower than in their own game. The "made base" log line
  says what the copy came with and what it is drawn at; `tools/addrcheck.ps1` checks the two
  functions. Not yet seen in a game.
  `src/game/FaceWatch.h` (game-free, tested) watches each stand-in placed with its own head: once
  its 3D is loaded with no face node on it for 3 s, the engine is asked to build its 3D again
  (`Actor::Reset3D`, what LooksMenu does after editing an NPC's face), once; with still no head 3 s
  later, or with our own player's face node gone 2 s while the stand-in is loaded (seen once live:
  the copy and the player seemed to share one runtime face), that friend's own head is given up
  for the session and their stand-in is placed again with the settler's face. Our own head still
  gone 2 s after that stand-in went is asked back once (`Reset3D` with the head and face flags).
  With LooksMenu (f4ee.dll) installed, the face also carries its body sliders (protocol 29; at most
  128, names up to 64 characters, values within +-2): `src/game/LooksMenu.cpp` reads the player's
  through LooksMenu's Papyrus script BodyGen (GetMorphs, then GetMorph under no keyword, both answered
  on the VM's threads; again every 15 s with no menu open) and the face waits for the first read.
  A receiver with LooksMenu sets them on each new stand-in (SetMorph; UpdateMorphs once every set is
  answered, if its 3D was built meanwhile) and removes them (RemoveAllMorphs) when the stand-in goes,
  since LooksMenu keeps them by form ID and the next runtime reference may get that ID. Without
  LooksMenu on either side nothing is called (`src/game/BodyMorphs.h` holds the rules, tested).
  Since protocol 39 the face carries LooksMenu's overlays too (tattoos, face and body paint; at most
  64, template IDs up to 128 characters, placement within +-10, tint and alpha a byte each as LooksMenu
  saves them): read in the same round as the slider names with its Papyrus script Overlays (GetAll,
  each an `Overlays#Entry` struct), added to each new stand-in (Add, one struct per overlay; Add
  refuses a template from an overlay mod the receiver lacks), laid on with Update once every add is
  answered, and removed with RemoveAll when the stand-in goes (`src/game/LooksOverlays.h`, tested).
  A LooksMenu skin override needs no LooksMenu call: LooksMenu writes it onto the base NPC (its skin
  armor, face texture set and head parts), so `Face::Read` carries the skin armor beside the head
  parts and complexion it already carried, and the copy gets it (with the body, so with or without
  the friend's own head). LooksMenu's sculpting is the vanilla face data, carried since protocol 32.
  Not carried: F4EE's node transforms, which it offers no script or plugin call for. None of this
  has been tried live: the rig has no LooksMenu (the calls follow F4EE's published source).
  Dev command `looks <playerId>` tells what was set on that friend's stand-in (sliders, overlays
  added and refused), its skin armor, and asks LooksMenu what it holds for it (GetMorphs, GetAll;
  answered into the log). Saves: the removal when a stand-in goes is itself a queued call, and a
  save keeps a stand-in in the world (or takes it out) just before it is written, so LooksMenu's own co-save data (written
  in the same save) could keep a friend's looks under the stand-in's runtime form ID, which a later
  reference in that save may get. So `BodyMorphs::StandIns` lists each ID until its RemoveAll calls
  are all answered, and the co-save record `LOOK` v1 (`src/game/LooksSave.h`, at most 512 runtime
  IDs, tested) holds those and every stand-in still being set as a save is written. The record is
  read on the load's thread and kept under a lock (`LooksSave::Loaded`), and listed only in
  `LooksMenu::OnGameLoaded`, after the removals queued before the load are dropped (frames can run
  during a load that outlasts the hold). After that, `LooksMenu::Frame` looks the listed IDs up once a second; a reference with one that is not a
  stand-in of ours gets RemoveAll (no script object made for it for its first 5 passes), then
  UpdateMorphs and Update, and the ID leaves the list once answered. A friend's stand-in placed under
  a listed ID (the likeliest reference to get one after a load) has RemoveAll queued first and its own
  sliders and overlays set only once that is answered. Then whatever its own looks leave out (no
  sliders, or no overlays) is rebuilt at once, since its 3D may have been built wearing the old ones. An ID with no reference yet stays listed, into
  the next save too. Without LooksMenu no record is written. Not yet checked against F4EE's source:
  whether its load drops entries for forms missing then (which would make most of this moot).
- **Remote players:** `src/game/RemotePlayers.cpp` spawns an NPC actor per remote player when the
  player is in the same interior or within about 9000 units outside. It renders a friend in the past
  and blends between received states. Each state carries the sender's clock (protocol 29), moved onto
  ours by the quickest trip of the last 64 states (src/game/Prediction.h, SenderClock), so states that came
  together after a stall are still drawn as far apart as they were sent. How far in the past (`delayMs`,
  at least 70, at most 250) follows the furthest past the newest state our frames of the last three
  seconds were (src/game/StateBuffer.h). When the next state is late anyway, the drawn time waits at
  the newest one, so the stand-in stands and then goes on from there rather than leaping ahead.
  How the engine's update moves a puppet along that path (`src/game/MotionDrive.h`, game-free, tested; dev `puppetdrive`,
  place until the rig has compared the two): placed, it is put where the path is every frame. A path joined from states
  whose stamps are each a few ms off the moment the sender's game had the player there has a speed of its own on every
  33 ms stretch, so a placed stand-in steps unevenly (public issue #679: 19.5% off its pace frame to frame on a LAN).
  Glided, it is moved on from where it was drawn by the path's average velocity over the next 100 ms (eased with half
  that as its time constant, so the ease's lag is the window's lead), on the engine frame's time, and what it would then
  be off the path is blended out over a quarter second, at no more than 160 units a second (400 further off than 96
  units); running, it slows rather than stepping back. It is put on the path only on its first frame, after a stall (a
  frame longer than 250 ms), in another cell, while its power armor frame switch is under way, or further off than 256
  units; let go by furniture or by its own AI, it glides on from where it stands. Its legs' Direction (a person's) and
  the engine's movement fields come from the way it is drawn going, so the legs cannot play a sideways run while the
  body goes forward (`puppetdrive direction sent` plays the sender's again). Every kind of puppet glides alike;
  a puppet's dev description (Puppets::Describe) shows `drive= gliding= driveErr= placements= legs=`.
  Either way, what is drawn is not only where we put it: between two of our updates the engine's movement controller
  walked the body on, always forward along its heading, about 1.15 times the sender's speed times
  the time since our update, and on about a quarter of the frames not at all (the rig's probe, 2026-11-29: found less
  put, +9 u a frame on average at a run, whichever way the friend went). (In each actor's job, +DB9C00, the engine's
  movement step comes first and our update last, so the walk found at an update is that frame's movement step and the
  physics after the update before; see "Engine-driven movement" below.) The body was drawn going back against its way on
  18-19% of its frames, placed or glided; glided looked worse to the eye, and its drawn step speed was off its average by
  298% against 188% placed, while the glided path we put it on was only 7% off. `puppetdrive engine hold` takes that walk
  across the ground from a puppet our update places (Actor::ApplyMovementDelta, vtable 0xAD: its vertical part, the fall
  and the footing, is kept; src/game/StandInMove.h, game-free, tested); `let`, the default up to 0.29,
  leaves it. The probe's last columns say what the engine asked and what was applied, and `tools/rig/jitter.awk`'s
  D line measures the drawn path, which is the bar of `tools/rig/repro/standin-jitter.sh`.
  With the walk held (rig, 2026-11-29: found less put 0.8 u, back-steps 0.2%), the glided body stalled on a third of its
  frames and leapt on the next: its steps were taken on the engine frame timer's time, which gives each frame the length
  of the frame before it, and the VM's frames ran 8 and 69 ms in turn, so a 69 ms step was drawn 8 ms after the last. A
  glide now steps on the time its update runs (`puppetdrive clock wall`, the default; `clock frame` is the timer's, as
  before); the D line times each drawn place by the update that put it there and weights each frame by how long it is
  shown.
  The rig passed that on the flat (D: mean 6.5%, p95 25%, no stalls, no back-steps), and a jump still looked jittery:
  with the walk held, the body dropped 6-29 u under the arc we put it on between two of our updates (the engine's fall, most
  likely the vertical part `hold` kept: the probe's new vertical columns say) and our next update lifted it back.
  `puppetdrive engine all` holds that too (its height is the
  friend's alone, in a jump, off a ledge, on stairs). Glided, the height was also rounded by the drive's averaged
  velocity (the peak 9 u under the friend's, the landing eased over 200 ms); a glide now takes its height from its path
  (`puppetdrive vertical path`, the default; `vertical glide` as before), the way across the ground still glided.
  jitter.awk's V line, given the mover's own trace too, measures the drawn height against theirs over every span they go
  up or down.
  `all` has no footing of ours, though: on the ground the engine's vertical part is the character controller keeping the
  body on our ground (a stair, a slope, a ledge's foot), and where our ground is not the friend's (a mod's object, a wreck
  in one game only, a settlement piece) the body would float or sink at their height alone. `puppetdrive engine air`
  holds the vertical part only while the friend is off the ground by their states (`kInAir`, sent by every build: a jump,
  a fall) and for 150 ms after (`StandInMove::Air`: the flags are read from the state after the drawn moment, up to 50 ms
  ahead of it, plus a long frame), and lets it through on the ground as `hold` does: the jump's arc is the friend's, the
  footing ours. A ground of ours under the friend's height (a short raycast down from where it is put) is not taken: our
  update runs on the engine's actor jobs, where a Havok pick is not known to be safe, and the controller's own vertical is
  our ground already. Glide with `air` is the default; `place` and `let` were the defaults up to 0.29, and the rig's
  film of 0.29.9 (Vault 111's platform rim, jumps and ledges) drew them as jittery as 0.25.0.
  **Engine-driven movement** (`src/game/EngineDrive.h`, game-free, tested; dev `puppetdrive move on|off`, off by default
  until the rig compares it with the glide above; players can turn it on as *[beta] New movement for other players*,
  `bEngineMovement`, on the menu's Friends you see page, which switches it at once as the dev command does and is read at
  start-up after the movement step is hooked. It is this game's own: nothing of it is sent, so friends need not match).
  Everything up to here moves a puppet against the engine: our update
  puts it, and the engine's own step fights it. The engine moves every NPC this way (1.11.240): each actor's job
  (+DB9C00, ID 2234149, queued by +DB2BA0) runs the movement step +C66160 -> +C66910 (ID 2229759) first: the movement
  controller (Actor+0x318, slot 7) gives a speed, a movement direction and a turn; +D35520 and +D355C0 write the speed and
  direction into the process (MiddleHighProcessData +0x428 and +0xC0) for the graph's channels; and
  Actor::ApplyMovementDelta (vtable 0xAD, +CAB070) turns the actor by the turn and hands the delta, in the actor's own
  frame (+y ahead, +x right: its unattached-cell branch moves the reference by M^T delta, M the heading's matrix from
  +346FA0), to Actor_Move (+C76FE0), which gives the character controller the velocity delta / dt (+1896010: kept up
  and down only in its swim state 5 and while flying; in any other state the controller's gravity and ground have the
  height) and ends by handing the controller's place to the actor's move-finish sink (+CAC7D0). Then the animation update
  (vtable 0x9F, +C67750), +C71F80, +DB2430 -> Actor::Update (vtable 0xCF, +C648A0: our UpdateHook), +CE1C40. So our
  update's Actor::SetPosition is the frame's last write, not its first; and SetPosition(pos, true) (vtable 0xCA,
  +C60B50) is the teleport path: it warps the controller, zeroes its linear velocity and the body's angular velocity,
  clears the controller's flag bit 7 and its fall start (+0x328). Done every frame, the controller never builds a
  fall, its ground state flickers, and anything reading its velocity sees a puppet standing.
  With `move on`, a live puppet our update glides (a target, not held for furniture, not lying down, not its AI's turn,
  not a dead mirror, gliding in the space it is in) has the engine's movement step run as it is, hooked at its call in
  +C66160 (+C66160+0x120, the call's bytes checked at load; a trampoline call, not the vtable, so nothing changes for any
  other actor), and only the movement call the step makes is given our step. So the movement controller still runs, and
  so do the step's writes to the process (+D35520/+D355C0 the speed and direction, +D35600/+D35640/+D35680/+D356C0/+D35700
  the rest of the rotation and its speed, +D35560 the animation speed at MiddleHighProcessData +0x42C, which
  IMovementState's slot 6, +CB1AB0, and the save, +D02F40, read), the vtable +0x928 call and +CB0EF0, as with the mode
  off. Our step is its path's velocity (the glide's, eased the same way) times the time since its last step, plus
  (1 - e^(-dt/0.2 s)) of how far the engine's body is off its path, at most 240 u/s, never back against a run; that world
  step turned into the actor's frame for its path's heading (EngineDrive::ToLocal) and given, with the turn to that
  heading, to the engine's ApplyMovementDelta in place of the controller's (our ApplyMovementDeltaHook takes it once, no
  hold applied); the legs' speed and direction written with the engine's own setters before it (Actor_Move reads the
  desired speed) and after it (its motion feedback writes over them). Actor_Move and the character controller carry the
  body, with collision, step-up, our ground and gravity and a real velocity, and our update puts it nowhere (UpdateNoAI
  still places its 3D where the engine left it). The body's error against its path is measured on every step (it is
  where the last physics left it, with no step of ours still to come); further off than 128 u across the ground or 160 u
  up or down (a wall in our game the friend's lacks, a fall through), or after a 250 ms stall, our update puts it on its
  path (the teleport path, only then), as on its first frame, after a cell change and past the glide's 256 u. Before
  that, a jump (EngineDrive::Arrival): further off than 256 u either way (a travel, a teleport), in another space, or a
  body the engine has not moved for us yet (its character controller new since its last step: its 3D came in or was
  built again) is put on its path in the hook, before the engine's step runs, reference and controller both
  (SetPosition(pos, true)), the controller's cached step cleared as the engine clears it after a warp of its own
  (+1894D10, ID 2278188), and the step makes no movement call that frame (a second call of the step in that frame is
  `again`); our update puts it there again, and after a jump or a new space its glide starts at rest (a fresh body
  starts from its path's velocity). The engine's step moves the controller, not the reference: the controller's step
  (+1896010, called by Actor_Move +C76FE0) moves it from its own position and Actor_Move's move-finish event writes where
  it got to into the reference, so a reference put far without its controller is taken back. A jump within one space
  (two states more than 256 u apart, MotionPath::JUMP) is never blended across, as a new space is not: the drawn state
  stays at the state before it until the time of the state past it, and the path ends at it (MotionPath::Ahead), so
  neither the target nor the velocity the glide eases toward runs through the ground at thousands of units a second
  over the gap between the two stamps. Snaps are counted by
  cause, `snaps=stall/far/farUp jumps=jump/space/fresh`, one line logged per snap (the first five, then every 50th).
  A puppet with no 3D or controller yet (a fresh stand-in) is not given to the engine's step at all (`placedNoBody`):
  Actor_Move returns at once with no loaded 3D. Nor does any update of the engine's run for it then, so RemotePlayers
  puts a stand-in with no 3D at its friend's spot itself, mode on or off: the engine makes its controller where the
  reference stands as the 3D comes in (+C5F600, from data.location). It stood where it was placed, a moment of its
  friend's path before their travel reached it, and its 3D came in 400 to 3400 u off, for a frame. Our update
  places it, the engine's own step run as it is, also when:
  - the step would hold it still: +C66910's branch with a process moves it by nothing while +C74250 (ID 2229912:
    ragdolled, knocked or getting up) says so, while reanimating (Actor+0x134 bit 0) or knocked down (knock state 6), and
    skips the step while sitting (sit/sleep state 3); taken wider (any knock, sit or sleep state, any life state but
    alive), `placedStill`;
  - its friend is off the ground by JumpTell's verdict below (a jump or fall told its graph by their height, and not
    landed; not their state's `kInAir`, which flips every 30-300 ms on flat ground), or taking off before JumpTell calls
    the jump at a 32 u rise: their state in the air with their path over 4 u above the body, held while the state stays
    in the air for 200 ms at most, JumpTell confirming a real jump by then (running up stairs, the path is often that
    far above the body as the state flickers), and taken again only once the state has landed (EngineDrive::Airborne; a flicker on flat ground has no such gap, a step off a ledge has the path below):
    the controller would drop the step's height, so a jump's arc is placed as today (with `engine air`), `placedAir`;
  - its graph drives it (Actor+0x43C bit 8, +C67430: the step asks the movement call nothing then), `placedGraph`, its
    legs given again after the engine's step;
  - the step made no movement call after all (`notTaken`).
  +C66160 has a third caller, a loop over the process lists' highActorHandles (+DA9EE0, run when ProcessLists+0x215 is
  set; its call at +DA9FEF) with no Actor::Update after it. Each step is stamped with its engine frame (the frame timer's
  last time), and our update takes only its own frame's. A second step in one frame (`again`) is the engine's step with
  its movement call skipped: let through, its movement controller's walk would move the body a second time, with nothing
  of ours to put it back, and a zero step would set the controller's velocity to nothing and stall the body. The calls from that loop are counted (`fromLoop`, by the return address of +C66160's caller).
  A placed frame after one the engine moved glides on from where the engine left the body (EngineDrive::HandBack), not
  from where its step was aimed. With `move on` the steps go by the time the update runs (`clock frame` is ignored), so
  an engine frame and a placed one after it are on one clock.
  For whoever merges the move-finish sink's height keeping (`StandInMove::Holds(putLast)` in that sink) with this:
  Actor_Move calls the sink inside the engine's step, before our update clears `putLast`, so the first engine-moved frame
  after a placed one would read as placed by us. Each puppet's `engineDrives` is set just before the engine's step is
  called and cleared as it returns: the sink must leave the height of such a frame alone.
  Its swim is the engine's as well: Actor::Update, which a puppet does not run (UpdateNoAI), is where the engine finds the
  water (+4CAE50, ID 2200268, the cell's water height against the actor's) and calls +CA5F90 (ID 2230399: sets or clears
  ActorState's move mode bit 0x400 and performs the swim start or stop action, returning at once when the bit already
  matches) and gives the controller the swim state (its wanted state, +0x304, 5, not in power armor; 0 as it stops,
  unless in the air). Our update copied the friend's move mode wholesale, bit 0x400 with it, so the call never found a
  change and the graph never swam (kSwimming was sent and read nowhere). With `move on` the copy carries the swim bit as
  the engine's own call last left it (each puppet's `engineSwim`, whatever the mode copied since), and +CA5F90 is called
  as the friend's swimming (their kSwimming flag, or a mirrored NPC's move mode bit) differs from it: a friend already
  swimming as the mode goes on is asked a start, and with the mode off the next update stops a swim the engine started.
  A rebuilt graph swims no swim started on the old one, so `engineSwim` is cleared with it and a start is asked again.
  +CA5F90 clears the bit before the stop action and leaves it cleared if the action is refused, and Actor::Update would
  take a non-swimmer out of the swim state on a later frame (+C656F2); no puppet runs it, so every update with the mode on
  puts a non-swimmer in the swim state back on the ground, the stop refused or none asked; one still wanting the swim
  state (+0x304 5) is given the ground, or in the air the air state (as Actor::Update gives 2 leaving the water), so a
  stop in the air, the mode's own going off included, leaves no 5 for the controller to take as it lands. Swimming, the
  step goes up and down too. The status line (`puppetdrive`, counted afresh by each `move on` or `move off`, for all
  puppets and for each) says what it did: frames moved, still (dt 0), not taken, again, calls from the loop, corrected,
  snaps by cause, placed by why, the worst error of the frames moved (across the ground and up or down) and of the snaps
  apart, and swim starts and stops performed and refused. The probe's mode column is 3 for a frame the engine moved; its
  place and heading are then the body's, its dirReal the way the body went since the update before, engApplied the
  length of the body's real step and realX realY that step in its own frame, against engAskX engAskY, the steps given
  to the movement call (jitter.awk gives its signed share along them and across them). Not looked into yet: where the physics step and its
  move-finish write fall against the actor jobs (Actor_Move's own end hands the controller's place to the sink at once),
  and whether the main thread's physics calls for moved objects (the RunDeferredHavokPhysicsCommands phase) can overlap
  that step.
  Off the ground (`src/game/JumpTell.h`): a friend's game flips its character state in and out of the air several
  times a second on flat ground, and its jump state lasts under one of our samples. Told jumpFall and jumpLand on
  each flip, a stand-in's graph never reached the landing's jumpEnd (about 1 s), and slid arms out, refusing every
  start and run event. The flips are no matter of time (a quarter of them 150 to 606 ms, the height unchanged), so what
  is told goes by height: a fall once its friend has dropped 32 units since leaving the ground by their states, a jump
  once they have risen 32 (or their state says jumping), and a landing only after one of those. Receiving side: a
  friend on any build is drawn so.
  Walk or run (public issue #703, `src/game/Gait.h`): a stand-in's gait went by its friend's moveMode bits before their
  speed, and the running bit is the friend's run toggle, not what their legs play: a gently pushed stick (or any walk
  with the toggle on) goes at a walk's pace with the bit still set, and the stand-in played the run in slow motion. A
  stand-in now walks once its friend has gone under `Gait::WALK_PACE` (150 u/s, by the speed sent and the smoothed one
  both) for `WALK_HOLD` (0.2 s) with the running bit alone, and runs again as soon as either is over `RUN_PACE` (175):
  the hold keeps a run's set-off a run (its first speeds read 70 to 190), the gap keeps a pace at the line from
  flickering the gait, and both paces sit between a walk's (90 to 135) and the slowest run seen (a sneak's, 200 to 209;
  backward 236; power armor 312). The walking and sprinting bits, and none, go as before. Receiver-side only: no
  protocol change, an older friend's game is drawn right too. jitter.awk's G line judges it on the probe's moveMode and
  gait columns (steady walk-pace frames told run at most 2%, steady run-pace frames told walk at most 1%, no flicker).
  A friend in first person (public issue #704, `src/game/BodyFacing.h`): a state carries the sender's heading and their
  graph's Direction. In third person that is the body their engine shows (weapon away it turns to run where it goes,
  weapon out it faces the aim). In first person the heading is the camera's yaw, turned at once by every flick of the
  mouse or the right stick, so the stand-in spun on the spot without a step, and ran sideways or backwards wherever the
  look was not the way. The sender now sends, in first person (aiming down the sights too), what a third-person body
  would do: weapon out, or an object held with the grab key (a box, a body), it faces the aim exactly, as a third-person
  body with its weapon out does; weapon away, it turns
  (eased, at no more than 450 a second) to run forward where it goes, except going back (more than 120 degrees off the
  look, until under 100), where it faces the look and backpedals; a sprint runs where it goes; standing with the weapon
  away it keeps its facing until the look is 45 degrees off, then turns to it. The legs' Direction is the way the
  friend goes over the ground (smoothed over 0.1 s; below 60 u/s from their graph's Direction) against the heading sent,
  continuous. Leaving first person with the weapon away and empty hands, the heading turns to the engine's at no more than
  720 degrees a second, then is the engine's again.
  Sender-side only, no protocol change: an older friend's game draws it too. The sme rows carry the heading and
  Direction sent (`sentHeading sentDir shaped`).
  The heading sent is a frame as well as a facing: the friend's game puts things relative to it. An object we carry goes
  out in our yaw's frame (`MovedObjects::Frame`, `ObjectShare::ToHolderFrame` with `data.angle.z`) and is drawn in the
  stand-in's heading (`DrawHeld`); the stand-in's arms aim along the heading and the pitch (`Puppets::Aim`); a shot or
  launch whose own aim did not come with it flies along them (`InertShots`, `Puppets::AimOf`). So with the weapon out or an
  object held the heading sent is our yaw itself (`BodyFacing::FacesLook`), one frame at both ends; turned toward the
  aim at a capped rate, or facing the way it runs with the box in its hands, the box was drawn up to 75 u off where the
  friend held it and the arms trailed every flick (review of PR 697). Gunshots, the let-go of a thrown object and its rest
  carry world angles and places of their own and need no frame. With the weapon away and empty hands only the stand-in's
  look-at point goes by the heading, so it looks where its body faces: the yaw itself is not sent, and where a friend
  looks past their body (at most 45 degrees standing) is not shown. Placed, a puppet's movement velocity for the engine
  (`pathingDesiredMovementSpeed`) goes along the heading turned by the Direction sent, the way the friend goes, not along
  the heading.
  The legs' Direction reaches a puppet's graph through its process, not through the graph (`src/game/GraphChannels.h`):
  the engine binds channels to every actor's graph that, on each animation update, write the graph's `Speed` from the
  process's `desiredSpeed` and its `Direction` from the process's movement direction (`MiddleHighProcessData::rotation.z`,
  radians against the facing, divided by a turn), over whatever was set. We set `Direction` on the graph, so every
  stand-in and mirrored NPC played Direction 0, forward, whatever its friend did: going backwards a forward run slid
  back, a strafe was a forward run sideways, in every drive and both cameras (2026-11-29, main's build filmed side-on;
  the probe's `dirRead`, the graph's Direction read back, was 0 on every moving frame of every trace since the probe
  began). The engine's root-motion mover (`Actor::ApplyMovementDelta`) writes the same two fields as its motion
  feedback, from how the body moved under the clip, so a forward clip kept itself forward. A puppet's update now gives
  its process the speed and the Direction as that angle (`Puppets::UpdateHook`), and puts them back after the engine's
  movement call writes its feedback over them (`Puppets::ApplyMovementDeltaHook`); a puppet furniture holds, one its own
  AI drives for a while, one lying down and a mirrored NPC that died keep the engine's (every update clears what was fed
  and only one that drives the legs feeds again, `StandInMove::FeedsBack`). The probe's `feedDir feedSpeed` columns are what the
  channels read.
  Fed so, a strafe came through but going back did not (the rig, the same evening): fed 0.5, the graph read back
  Direction 0 and Speed 0 on every frame of the back leg, and on the first 1.3 s of the strafe until both came through
  on the same frame. The channels keep the value they last wrote, and write it over ours, while they are held: by the
  process's `HighProcessData::freezeGraphLocomotionChannels`, which the movement controller's animation-driven agents
  set as they take over the body to walk it by its clip's root motion (the probe's `engAsked`, on exactly those
  frames), and by the graph's own `bFreezeSpeedUpdate` and `bFreezeDirectionUpdate` (`GraphChannels::SpeedHeld`,
  `DirectionHeld`, read in the engine's polls). A stand-in's graph has no `bFreezeDirectionUpdate`, so with both held
  it was the agent's flag. Taking the flag and the graph's freeze variables off every update made it worse (the rig,
  that night): Direction 0 and Speed 0 on every row, forward too, the agent setting its hold again between our update
  and the channels' poll on every frame. So `puppetlegs` (`GraphChannels::Legs`) tries the ways in one rig session:
  the process's fields only (`process`), the holds taken off as above (`thaw`), each channel's kept value and output
  set to ours so that held or not it gives the graph ours (`channel`: `Puppets::KeepChannels`), the
  graph's Speed and Direction written just after the channels ran (`post`: the actor's post-channel functor,
  `Puppets::PostChannelsHook`), the engine's ActionMoveForward/Backward/Left/Right queued as the Direction crosses, as
  the Direction poll would for a graph with an `iSyncForwardState` (a stand-in's has none: `action`), or the last three
  at once (`all`), or `post` with the graph's Forward or Backward locomotion told (`events`, the default). That last is what the
  rig's `post` traces (Direction 0.50, Speed ~233 going back, a forward run drawn) and the human graph itself showed:
  in WeaponBehavior each walk and run state machine (CombatWalk, CombatRun, their blends, sneak and relaxed copies) has
  a Forward state and a Backward state, and Forward's cyclic blend of clips by Direction holds forward, forward-right,
  right, back-right-turned-forward and forward-left, but no backpedal: no Direction plays one there. Only the
  `moveBackward` event takes the machine to Backward (whose blend holds the backpedal, back-left, left), and
  `moveForward` back; a machine entered anew starts in the state its `iSyncDirection` says. Nothing in the graphs sends
  either event, and the engine's ActionMoveBackward idles are the creatures' (brahmin, mole rat, dog...), so what tells
  our own player's graph is not read yet; `legsprobe` (`GraphProbe`, a dev command, off until started) records every
  event sent to and out of the watched graphs and every change of their locomotion variables, for the rig to compare
  ours backpedalling with a stand-in's. `events` sets a stand-in's `iSyncDirection` to 1 going back and 0 otherwise,
  and sends `runbackstart` or `runForwardStart` (what `legsprobe` saw our own player's graph get; it refused
  `moveBackward` and `moveForward`) while it moves, not in the air or crouched: going back on every update (each way into the Run, a set-off, a gait event, a landing, a draw, enters its Forward state whatever `iSyncDirection` says, and the Backward one refuses the event: `GraphChannels::TellWay`), forward as its way changes and again each second
  (`GraphChannels::BackwardFor`, the same bands with hysteresis as `action`). The probe's `frozenCh frozenEv freezeDir freezeSpeed graphDriven fwdState` columns are as each
  update began; `legs polls heldPoll chDir chSpeed queued engWay` are the mode and what the post-channel functor saw
  just after the channels ran (their hold and what they gave the graph), and the way the engine walked the body, which
  is the way the clip it played goes (read off the body's own-frame delta, +y ahead, with no heading taken off it: it
  had been taken off twice). jitter.awk's H line counts the holds and the frames read back off the Direction
  fed; its P line judges each mode. jitter.awk's L line, with the mover's trace, checks the legs the graph played (`dirRead` on the next
  row) against the friend's way, by camera: legs off the way at most 5% of the frames, going back shown back at least
  90%, a forward run sliding back at most 1%. On every trace up to this change it fails: going back, 0% shown back.
  `net status` shows the average gap between a friend's states
  (`gapMs`, about 33) and `held=a/b`: frames, out of b with the friend moving, where the next state
  was late and the stand-in stood still. More than a few percent means the delay is too short for
  that connection. `offSpot=a/b worst=w` counts frames, out of b with the friend standing still
  (their state says speed 0: one held still only by a late state is not counted), where the
  stand-in was found more than 2 units from where it was put (w the furthest): anything but 0
  means something in the engine is moving it, such as a power armor frame copy. A stand-in is put at
  its friend's spot, with one exception, only in where we draw them (their game is not told):
  a friend who stands where we do is drawn a body's room out from us, never through our own body
  (`src/game/StandInSpace.h`, `spaced=`). And our player walks through a stand-in it is held by or
  that is put inside its body: a stand-in has a body and no AI to move it out of our way, so walked
  into dead-centre it was a pillar, a friend in a doorway shut it, and friends standing close round a
  player kept them from moving at all (a group of five, 0.26.0); and one put closer to us than two
  bodies touching (their game saw us a moment late as both moved, they came onto our spot, a crowd
  shoved them in their game) pushed our body out of it, sideways and off walls and billboards. So
  once our player has pushed at a stand-in for 1.5 s (the movement input the game reads, at least
  a quarter (a slow walk on the stick), toward it within 80 degrees, two bodies touching; moving meanwhile does not count against it,
  in a crowd we are jostled), or at once when one is put into our body (closer than 0.9 bodies' room,
  36 units, which no push of ours reaches: pushing into one presses to 41.5 to 46, where a slow walk at it
  dead-centre is held for seconds; or closer than 1.3, 52 units, while we are not pushing at it, so it came to us),
  the stand-in's character controller gets the flag the
  engine's own down sets (bit 27, which lets characters through it, as a player walks through a
  downed companion), and it is taken off once we are 1.8 bodies' room (72 units) apart, never while it
  could be in our body. The stand-in stays drawn where its friend stands, and each is judged alone,
  so any number of them is the same. It replaced a step aside (0.19.0 to 0.26.0) that drew the stand-in
  a lane to the side: in a crowd or a doorway that lane was another friend or a wall, and a jostled
  player never stood still long enough for it (`src/game/StandInPass.h`, game-free, tested; `net status`
  `letThrough=`, `letThroughInside=` and `letThroughFrames=`; the log says each let-through and each end; dev
  `standinpass [on|off]` switches it, and says each friend's state). Before every load,
  all puppets are deleted so they never end up in a save file; before a save, one standing in a cell stays drawn and is kept
  out of the save all the same (see "Kept through a save" below), and the others are deleted as at a load.
  A friend who is near us and not shown (`src/game/StandInDraw.h`, game-free, tested). A player's report (0.20.1): a friend on
  the compass and acting on the world, not drawn, three times in 25-30 h; a disconnect and a reload did not bring them back, a
  restart did. The cause was not found in the code, so the whole class is watched instead of one way
  into it. The compass goes by a friend's newest state, so the watch does too, in a pass of its own after the stand-ins' pass
  (none of that pass's ways out can keep a friend from being looked at): whenever the newest state has them in our space within
  `NEAR` (2500 units) of us, no load on, and their states still come (one taken, or one that came and was refused as no newer
  than the newest held, within the 5 s after which a stand-in is taken away; a friend whose states have stopped, on their own
  loading screen after travelling away or with their game stopped, is only where they were, and is not looked at), they should
  be seen, and each way they can fail to be is named: no stand-in stands for them (with why: no state to draw from, the drawn
  state in another space or out of sight, the last one never drawn, placing failed; and with what their states were doing: how
  many are held, how long ago the newest was taken, how far behind now it is stamped, how many came since and were refused); it stands in a cell the engine does not draw; its 3D never came; its 3D is culled, faded out (counted only within
  `FADE_NEAR`, 800 units: further off the engine fades actors by the player's own setting) or scaled to nothing; its 3D is a bare
  skeleton with no body or clothes on it; it is drawn more than `ELSEWHERE` (2000 units) from where they are. One in a power
  armor frame is not looked at (ArmorFrames has its own watch). Unseen for `DRAW_WAIT` (5 s), or `LOAD_WAIT` (15 s) while its 3D
  or its cell is still on the way (the engine loads a fresh stand-in's 3D in the background: 1.0-6.6 s on the rig after fast
  travels, so 5 s took loading ones for unseen ones), and the wait starts again whenever its 3D or its cell comes or goes (a
  placement, a travel or a door, a cell coming drawn, a rebuild; a 3D that came is judged from when it came): the stand-in is
  asked to build its 3D again (`Actor::Reset3D`, as FaceWatch asks for a head), once (the engine rebuilds it under the same
  root and leaves the root's cull as it was, so one asked for a culled root has its root shown as the rebuild comes in; a
  faded-out one is only said, once:
  see the engine's actor fade below); still unseen that wait later it is placed
  again; that one, after its own wait and rebuild, is placed again plain: our default settler of their sex, without the look they picked, the ini's base, the copy of
  the base that wears their face, or their LooksMenu data, which is everything a fresh stand-in takes over from the one before
  (a reconnect alone places a fresh one with all of those, and did not help the reporter); then it is left as it is. With no
  stand-in standing there is nothing to rebuild: it is logged once with the reason, and when placing one failed the next is
  tried plain. Every step is a WARN line naming the way and what the engine shows (cell, 3D, cull, fade, scale, parts, distance,
  face copy), and so is "shown again", with the step that did it: the next report's log names the member. A plain stand-in
  stays plain for that friend until a load, a new look from them, or a reconnect, unless they move on or apart from a spot
  where fresh stand-ins were tried: a plain one placed where every stand-in fades proved nothing of their data, and one rig
  run left a friend the default settler for the rest of the session that way. Plain from a spell that ended with a plain one
  seen is kept through a move on with nothing tried since. Seen ends a spell only once seen
  `SEEN_HOLD` (3 s) without a break: a fresh stand-in fades in as it comes, and a friend standing where every stand-in then
  faded out again was seen for under a second each time, so the spell started over and a fresh one was placed every 12 s for as
  long as they stood there (six in the minute before a crash, 0.29.10, 3 players); now that takes two fresh ones, the last
  plain, then it is left. Left, it is not left for good. While they stay near that spot a fresh one is placed again every
  `RETRY_AFTER` (60 s), not rebuilt first, so each retry is one placement. Once their own position (newest state, our space)
  is more than `MOVED_ON` (600 units) from where it was as the spell began, all that was tried is forgotten, said once with the
  distance, and the next spell is anchored where they are then: the engine fades actors out at spots, so a friend who walks on
  gets a clean slate. The unseen wait runs on through it (a friend running while unseen is not given a new wait every 600
  units), and a rebuild done before it still gets its "shown again". So too once they are well apart from us (`APART`, 3000 units, beyond `NEAR` so a friend the watch acts
  on is never apart; or another space). Every fresh stand-in the watch places (placed again, plain, a retry) comes from one
  budget per friend, `FRESH_MOST` (10) in any hour, that nothing forgetting a spell refills, only a load or a new look from
  them: a friend pacing across the 600 line, or between two fade spots, would otherwise get a rebuild and a fresh stand-in or
  two on every pass, the old loop again. Over budget it is said once, then nothing until one may be placed again. Each step
  is a WARN line, those placing one with the hour's count (`fresh stand-ins this hour n/10`). Each new spell (seen again,
  moved on after something was tried, apart) begins with a rebuild of the stand-in standing, even one placed by a retry;
  rebuilds have an hourly budget of their own, the same 10, and out of it the step goes straight to a fresh stand-in. An
  invisibility effect on the friend (a
  Stealth Boy, chameleon gear) is not copied to the stand-in and not part of this. `net status`
  `unseen=said/rebuilt/placed again/plain/left/seen again unseenRetried= unseenCapped= unseenMovedOn= unseenApart=`; dev `standin <actor>` shows how any actor is drawn, and
  `standindraw once|hold|off` culls the stand-ins' 3D on purpose to see the steps (`tools/rig/repro/standin-unseen-net.sh`),
  and `standindraw fade` fades it out every frame, a fade spot's path, counted only within `FADE_NEAR` as a real one; `off`
  forgets what was tried but keeps each friend's budget.
  Before that watch looks, every stand-in is kept out of the engine's actor fade (`src/game/StandInFade.h`, tested;
  `KeepShown`). An actor is drawn at its 3D root's fade, written only by `Actor::SetAlpha` (+CDE010) from the high process's
  fade alpha, which only `AIProcess::UpdateFade` (+D0AF70) moves, from the per-frame update and only while the process is high.
  A high actor's 3D coming in starts a fade in from 0 (+C85560 calling +D0ADD0), so a fresh stand-in starts at fade 0; in a
  live session (3 players) the host's stand-in, after the party teleport brought them to us, stayed at 0 for 13 minutes,
  through a rebuild and ten fresh stand-ins, each starting the same fade. Now a stand-in in any of the engine's fades (in, out,
  teleport in, teleport out with no door waiting on it, or normal below 1) has it ended the engine's own way (+D0B410:
  alpha 1, state normal, UpdateAlpha). One normal at 1 with its 3D still faded within 800 units, with no invisibility and
  script alpha 1, gets `Actor::UpdateAlpha` (vtable 0xFB) itself, once a spell: again only after a frame that needs none
  (its 3D reached 1, it went beyond 800 units, its fade moved, it went see-through or lost its 3D). One whose process is not high, within 800 units with its
  3D faded, has the 3D's fade set to 1. A teleport out with a door waiting (HighProcessData+0x228, which UpdateFade moves
  the actor through as the fade ends) and the fades out to disable or delete are left alone. Each is a rate-limited line
  with the fade's state, alpha, last applied alpha, invisibility, script alpha and process level; `net status`
  `fades=ended/set/applied`. A faded stand-in is said once by the watch and never rebuilt or placed again: a rebuild
  queues a 3D reset and a fresh 3D starts the same fade in from 0.
  A stand-in that goes is disabled only once the engine is done with its 3D (`DeferredDelete::Settled`, tested): its root
  watched from frame to frame while it stood (`DeferredDelete::Root`), it waits until no rebuild we asked for is on its way
  (`Actor::Reset3D` queued loads the new 3D in the background while the old one is still there: having a 3D said nothing) and
  its root has stood `SETTLE` (1 s) unchanged; a 3D the engine dropped to nothing is waited for like a rebuild, and only one
  that never had a 3D goes `MAX_WAIT` (15 s) after it was placed; a 3D gone with its cell (no parent cell, or one the engine
  is letting go of or has let go of: not loaded, unloading, loaded but not attached, detaching; after a door, a coc, a fast
  travel) is not waited for, unless a rebuild of ours is on its way (nothing shows a detach cancels a queued load). A cell on
  its way in (loading, attach queued, attaching) keeps the wait. It is hidden meanwhile, and the whole wait is capped at
  `MAX_WAIT` from when it was buried (a rebuild that never comes, a 3D that keeps changing): a stand-in that goes at the cap
  with the engine not done is a WARN line of its own (`settleCapped=` in `net status`), and a rebuild's coming in is logged
  (`rebuilt 3D came in`, `rebuildsIn=`). The rebuild keeps the root: on the rig every `Reset3D` we asked for built 22-29 of
  67-69 nodes anew under the old root, so the root alone never showed it and each such stand-in waited the cap. While a
  rebuild is on its way (and `WATCH_AFTER`, 5 s, after its last change once it came) the stand-in's tree and face node are
  read each frame, on the main thread. The rebuild came once `REPLACED` (10%) of the nodes it had are gone, 10% of those it
  has are new, and its face node is new (none before and one now, or another one, the old one gone from the tree), and it
  is settled once the tree has stood `SETTLE` unchanged. Counts alone are not enough: on 67 nodes 10% is 7 gone and 7 new,
  which an outfit swap can reach, and a rebuild taken as come too soon would disable a buried stand-in with the real one
  maybe still queued, 0.29.10's pattern. The face node is the head the rebuild builds again; no gear of ours touches it. Gear
  work of ours on the stand-in (put on, taken off, a gun drawn again) is taken into what the tree is set against for
  `GEAR_QUIET` (5 s) after. Anything short of the evidence waits the cap, as before: a walk that stopped at the journal's 160
  nodes (an early addition pushes nodes off its end, which reads as nodes gone), a new face node at the old address, or a
  rebuild that came during gear work; the capped WARN says when the tree changed but the face node did not. A rebuilt tree
  that changes again after standing `SETTLE` is said (`changed again after standing`, `treeAgain=`), to measure rebuilds in
  stages. One not seen `STALE` (60 s) after it was asked is no longer waited for. A graveyard entry whose handle stops
  resolving, in play or in the flush before a save, has its id looked up (`DeferredDelete::WhenLost`, tested). It is taken
  for the one buried only when the reference there is at the address it had then and is ours, since created ids are given
  out again (the friend's next stand-in, a light of ours on the same base), and another reference under the id is never
  touched (`lostOther=`). Any friend's current stand-in, light or frame copy is another, even at the freed address on the
  same base, whatever order the frame's work runs in. An id that is the game's now comes off our books (`SaveGuard::Release`),
  so a later reference of the game's on that base given it does not pass for ours. If nothing is there, the engine unloaded it with its cell (a door, a coc, a fast travel), its 3D with
  it, and it is said (`went with its cell before we disabled it`, `goneWithCell=`). If the one buried is still there, it goes
  the graveyard's way by its id (`lostButThere=`): disabled only once `SafeToDisable` says so, so never with a rebuild of
  ours on its way, its record dropped first if it has no cell, then marked for deletion `DELETE_AFTER_DISABLE` later, so it
  cannot reach a save once the lost list lets it go. Left enabled, it would come back shown with its AI on when its cell
  loads again. In 0.29.10 a stand-in asked
  to rebuild a faded-out 3D was disabled 5 s later each time, and a job thread crashed 3 s after the sixth, walking a node of
  an actor's 3D whose vtable was gone (Fallout4.exe+0x4E5EBA: the per-reference job that updates a 3D's nodes downward,
  submitted from the actors' update). Which 3D it was could not be told, so every 3D of a friend's that the mod has the engine
  drop or rebuild (a stand-in, frame copy or light disabled; a stand-in asked to build its 3D again) is said in the log with
  the thread, its root, the root's parent and its node count (`Drop3D:` lines, `src/game/Drop3D.cpp`, stand-ins and
  lights/frame copies each with their own budget of lines; off the main thread, in the late flush before a save or load, only
  the root, its tree not walked), and kept with its nodes' addresses in a fixed ring (`src/game/Drop3DJournal.h`, tested): the crash report says whether a register at the
  crash points at one of them, which, how long before and on which thread, or that none does (`drop3d:` in `net status`).
  A stand-in disabled after a rebuild was asked has its tree set against the one it had then, node by node: all the same is a
  rebuild that did not run, none the same at the old root address one the allocator gave the old address (`rebuildsNotRun=`,
  `rebuiltSameRoot=`); the rig's verdicts (`partly built again`, 40-47 of 67-69 the same) are what the tree watch above is
  built on.
- **Puppets:** `src/game/Puppets.cpp` hooks `Actor::Update` (vtable slot 0xCF, taken from a live
  actor's vtable). For puppets it calls `UpdateNoAI` and forces position and heading. It sets
  `kMovementBlocked` and the like every frame (restoring only the bits it set on release), and
  re-applies the do-nothing package every 2 s. Puppets are keyed by pointer but checked against their
  form ID before use, so a freed actor's address is never treated as a puppet.
- **A stand-in says nothing of its own** (`src/game/StandInVoice.h`, game-free, tested). It is a settler's duplicate, and the
  engine had it speak as it has any NPC speak: its hit and pain lines as enemies hit it, hellos and idle chatter in the moments
  its own AI runs (a climb into power armor, a seat), in the settler's voice (a player's report, 0.20.1). A friend's own lines
  reach their stand-in as plain 3D sounds (Conversations::Play), which the engine's speaking state never shows, so the two are
  told apart. The mute goes by that state, not by the line: it looks at neither topic nor voice type, so it holds for every line
  the engine can start on one (attack, hit, death and bleed-out lines, detection lines, hellos and goodbyes, idle chatter,
  reactions to a bump or a theft, a scene's or a script's line) and for every base a stand-in can have (the two default
  settlers, a settler look the friend picked, the ini's `puppetBaseForm`, the copy of any of these that wears their face, the
  plain one of StandInDraw), whatever voice type the base carries; one kept a moment for our conversation or on its way out is
  still a puppet and still muted. Mirrored NPCs (the other kind of puppet) keep their voices.
  Every update of a stand-in (its own AI's too) clears its "can speak" flag (`Actor::BOOL_FLAGS::kCanSpeak`), and a
  line the engine has it saying all the same (`IsTalking`, or a voice state on its way in its high process) is ended that
  frame: its dialogue sounds stopped, its voice timers, state and subtitle cleared, so at most a frame of it is heard. The
  first 20 are logged ("has a line of its own"); `net status` `ownLines=found/ended`; dev `puppetvoice [0-3]` picks which of
  the two are on, for a rig experiment.
- **A puppet's animation runs on real time** (src/game/StandInTime.h, tested; no protocol). A puppet is placed on
  real time (its friend's path at the wall clock's pace), but the engine steps every actor's behaviour graph by the
  world's frame time: `ProcessLists::QueueActorProcesses` (ID 2234076) queues each actor with `BSTimer.delta *
  VATS::GetUpdateMult(actor)`, and the per-actor job (ID 2234149, on the job threads) calls vtable slot 0x9F
  `Actor::UpdateAnimation(delta)` (+C67750), which puts the delta in `BSAnimationUpdateData` (+0x00) for the graph,
  the biped and the NiControllers. BSTimer's `delta` has the time multiplier in it, so while our game alone ran slowed
  (Jet at about 0.3, VATS without real time at 0.04) a stand-in's legs cycled at that fraction under a body moving
  at full speed: it glided. `Puppets` hooks slot 0x9F of the same vtable as 0xCF and hands a live puppet (a friend's
  stand-in or a mirrored NPC; not a dead one, nor one AllowAI lets the AI drive) the engine's step times
  `k = realTimeDelta / delta`, the step held to 0.25 s; a paused game (delta 0) stays paused, every other actor gets
  the engine's step. The scale is the friends' rate over ours, and the friends' rate is the group's VATS slow motion
  while it is in effect (`RealTime::FriendsRate`, see "VATS and the time scale": games all slowed together give
  k = 1, the stand-in's legs stay on the slowed time) and 1 else. A friend whose game alone runs slowed (their Jet,
  their console's multiplier) is the other side: their states come spaced on the wall clock with the speeds of their
  slowed game, so at full speed here their stand-in's legs, and those of the NPCs their game runs, cycled too fast for
  the ground they covered. Since protocol 81 such a puppet goes by its owner's own rate (`Puppets::Motion::rate`, set
  each frame with its target): a stand-in by the rate its friend's game runs its own player at
  (`RealTime::PlayerRate`: the row's multiplier times the player's factor in it), a mirrored NPC by the rate of its
  owner's world (`RealTime::WorldRate`), both the common rate while that friend is in VATS or has said nothing. The
  hook looks a puppet's own rate up only while some friend's differs from the common one (`RealTime::FriendsDiffer`);
  with every game alike it is as it was. Not proven in a game: that the engine paces the one on Jet by
  `playerMagicTimeSlowdown / magicTimeSlowdown` of the world's step (read from its code), and what those two hold on
  Jet (`timescale` (dev) shows both; the log's `RealTime: our game runs slowed on its own` line says both).
  Slot 0xD0 `UpdateNoAI(float)` (+C66150), which the update hook calls, is only `UpdateActor3DPosition`
  (slot 0x12A): it ignores the float and steps no graph. Head tracking reads `BSTimer.delta` itself and stays on game
  time. `puppet` (dev) shows `animScaled=count xScale step=seconds` of all puppets and, of the one asked,
  `ownerRate= ownScaled= ownScale=`; the log line `Puppets: our game runs at x0.30, its owner's runs it at x1.00:
  ...'s animation is stepped x3.33` marks a puppet's change of scale.

## Findings (reverse engineering, runtime 1.11.240)

- `TESObjectREFR::data.location` is current for the player while moving. The 3D root's `world`
  transform is not usable right after loading.
- References created with `TESDataHandler::CreateReferenceAtLocation` need `clearStillLoadingFlag`,
  or their 3D is never shown.
- NPC AI fights forced positions. You need the Update hook, `kMovementBlocked` and
  `InitiateDoNothingPackage` together for an actor to stand still.
- `IVirtualMachine` declares overloaded virtuals. MSVC orders overloads in reverse, so calling
  `CreateObject`/`DispatchMethodCall` through CommonLibF4 hits the wrong slot (crash). Runtime-created
  actors also have no bound "Actor" script object, so Papyrus calls on them fail.
- The Settler base (0024A037) randomizes looks per spawn. Magnolia (0002268A) is consistent.
  Curie's 001846CB is her robot form.
- Loading screens are tied to presentation. Setting `presentInterval = 0` while `LoadingMenu` is open
  cuts load times substantially. The engine sets the interval itself from the screen's refresh rate (3 at 144 Hz, 2 at
  64 Hz, the rig 2026-11-30); fast loading puts back only what it took (see "The game's speed").
- `ModActorValue(kDamage, health, -x)` on the player kills them at 0 health (normal death and reload).
- `TESQuest::SetStage` doesn't start a stopped quest; the console `setstage` does.
- A hit queues the victim's reaction to its attacker (2231180, +CD6F70), run later by the task queue (2229323, at
  +0x2DAA) from two handles; a disabled reference's handle still resolves. The reaction checks the attacker's AI process but
  hands the victim's to `AIProcess::EnterCombat` unchecked, and `TESObjectREFR::Disable` deletes an actor's process at once:
  a stand-in replaced in a fight crashed the game there. `CombatReactions` (src/game/CombatReaction.h) hooks the task's call
  and skips a victim that is disabled, deleted or has no process (`reactionsSkipped=` in `net status`).
- An effect with hit-effect art refreshes it through the task queue's message 0x0F (2229195, +C46060, queued by 2226031),
  which keeps the effect as a bare pointer and takes no reference (the queue's other messages that keep an object take
  one). An actor's effects live in its AI process, which `TESObjectREFR::Disable` deletes at once: a refresh queued before
  a stand-in was replaced ran on the destroyed effect (its controller back on the base class's vtable) and the game
  aborted on a pure virtual call, twice in two tries in Nuka-World's RobCo Battlezone. `EffectTasks`
  (src/game/EffectTask.h) hooks the queue's call (2229323 at +0x92C) and skips an effect whose actor we disabled since
  (`EffectTasks::Retire` notes an actor's effects before each disable of ours) or whose controller is no longer on
  `ActiveEffectReferenceEffectController`'s vtable (`effectGuard=`, `effectsRetired=`, `effectRefreshesSkipped=` in `net status`).
- A console command (`Console_ExecuteCommand`, 2248537, +1036250) only appends to a queue, which `Main::OnIdle` (2228917)
  walks once a frame at +C34794 (`Console_RunQueuedCommands`, 2248538, +1036880), running each entry in place with the end
  read once. A console `save` or `load` runs inside that walk, and with it everything we do on a save or load, so a command
  we queued then either regrew the full queue under the running script (the crash in `OutputInfoStream::Seek`) or landed
  past the walk's end and was destroyed unrun. Every command of ours goes through `ConsoleQueue::Run`
  (src/game/ConsoleHold.h): inside the walk (marked by a hook on the +C34794 call) it is held and queued once the walk
  returns; off the main thread it is handed to it. A console `load` runs on a thread of its own while the walk pumps window
  messages (+BF98D0, +C33950), so our pre-load work runs inside the walk: what was held before a load that ended in the walk
  is dropped, not run in the save just loaded. `consoleGuard=`, `consoleHeld=`, `consoleHeldWalks=`, `consoleHeldMost=`,
  `consoleDropped=`, `consoleLoops=` (walks holding commands ten times in a row, warned of) and `consolePosted=` in
  `net status`.
- The console's `kill` (2204420, +5C03D0) kills the actor and then, when its torso part is Explodable with an absolute
  chance (BPND flags 0x08 and 0x40), reads that part's limb actor value and blasts the torso with a hit. It never checks that
  the part names a value: with none it reads through null, vanilla too. Nuka-World's flying ant swarm
  (DLC04_SwarmBodyPartData) is the game's one such body, and a death in another game lands here with that command, so a
  swarm that died in one game crashed the others. `KillBlasts` (src/game/KillBlast.h) hooks the command's test before the
  blast (the call at +0x160) and leaves the blast out for a torso with no limb value (`killBlastsSkipped=` in `net status`);
  without the hook the session's kill of such an actor is not run (`killsRefused=`). Papyrus's `Actor.Kill` and
  `KillSilent` (2251955, +1108D30) are the same code with the same unchecked read; their call of the test (+0xE4) goes
  through the same hook (`killBlastGuard=on+script`). The engine's other readers of a part's limb value test it first.
- Quitting from workshop mode crashed at the end of `Main::Shutdown`, vanilla too (once past the music check `ExitMusic`
  mends): `HandleManager::KillSDM` destroys the references still alive, among them the workshop menu's cell-less display
  copy of the workbench (CONT 000C1AEB), and `~BGSInventoryList` (2194154, at +0x87) calls
  `BGSInventoryInterface::RemoveAllAgents` with the interface's singleton (4796586), which the shutdown has deleted by
  then: a read of the agent array through null. `ExitInventory` (src/game/ExitInventory.h) hooks that one call and skips
  it while the singleton is null (`listsAfterInterface=` in `net status`).
- The `ActorState` constructor (140CEB250) clears only bits 0-7 and 9-19 of its second flags word: bits 21-31 keep
  whatever the memory held. On some runs the player starts with `inSyncAnim` (bit 21) on, and while it is on,
  `PlayerControls::PerformInputProcessing` (140DDBE50) hands no input to the player's handlers: no walking,
  looking or shooting, while menus work. A coc or new game keeps it, and a save made then keeps it too.
  `SyncAnimMark` (src/game/SyncAnimMark.cpp, StuckSyncAnim.h) clears it once at each game's start, only with
  no synced animation running at all and the player in no scene, furniture or dialogue, alive and not down.
- Kellogg's memory lounger takes the controls before it seats the player: a press on it (MQ202's alias
  PlayerMemoryLounger, `DefaultAliasOnActivate`, which fires with the lounger's activation blocked at 155) sets MQ202
  160, whose fragment makes an input layer (`MQ202EnableLayer`: movement, fighting, menus and the Pip-Boy, activation
  off), then seats the player with `lounger.Activate(player, True)`; only `MQ202PlayerScript.OnSit` goes on (170), and
  the memory's way out gives everything back. A seat that fails (the lounger taken: a friend's stand-in, before
  `StandInSeat::NEVER_SEATS`) left the player with no controls and no Pip-Boy; a save made then loads with the
  controls back (the layer does not live through a load, rig 2026-11-21) but 160 still done and 170 not, so a press
  sets nothing and that player's own way in stays shut. `MemoryLounger` (src/game/MemoryLounger.cpp, LoungerRescue.h), from
  each game's start, in a session or not: once the player has been in the world with 160 done, 170 not, the layer
  held and in no furniture for 5 s, it asks the same seat again (up to 3 times, 4 s apart; the memory then goes on
  as the press meant), and if none takes, undoes the press: the layer deleted, 160's done bit cleared and the quest's
  current stage back to the highest done below it, the lounger blocked as 155 left it with its prompt shown, Amari and
  Nick mortal again, so the next press runs 160 afresh (a later current stage the shared story set is kept). The
  same 160 with no layer (such a save loaded) is undone after 10 s in the world in no furniture, with no seat asked,
  while MQ202 runs, nothing past 170 is done and MQ203 1000 (the way out) is not done here: a 160 marked done without
  its script when a friend's memory closes here (`ShutsDoor`, with the way out) is never touched. Dev: `lounger`.

## Remote player look

- Body: a settler of the player's sex (0020A578 female / 0020A57B male) unless `iMyAppearance` is set.
  Only the two settlers, or the receiver's own `iPuppetBaseForm`, are placed: any other NPC (unique or
  not) would bring its scripts and factions along, so it is shown as the receiver's default.
- Gear: the equipped armor and weapons (base forms) are sent when they change (checked every second),
  with the mods on each equipped copy that has a `BGSObjectInstanceExtra` (OMOD form, attach index,
  rank, and the extra's item index; protocol 29). The puppet is emptied stack by stack with the
  engine's `RemoveItem`, there and then (src/game/InventoryStacks.h; the console's `removeallitems`
  empties a moment after it is called and could take the gear given right after it), a quest's item
  and a gun of theirs it has on already kept, then gets `equipitem` via the console; its frame copy is
  emptied the same way before it gets in; each item is given built with the owner's mods (a new `BGSObjectInstanceExtra` with
  `AddMod`, its `ExtraInstanceData` from `TESBoundObject::ApplyMods`, then
  `TESObjectREFR::AddInventoryItem`), or, with no mods on record, the item's default combination
  (`BGSMod::Template::Items::CreateInstanceDataForObjectAndExtra`, useDefault): the console's `additem`
  rolled the object template for the receiver's level (a stock 10mm shown with a long barrel). A
  change of mods alone replaces the stand-in's copy (`StandInGear::ChooseCopy`), its old copies taken
  out the same way, stack by stack, before the new one goes in. Items with neither
  mods nor templates still go in by `additem`.
  An armor piece goes on without the enchantments (object effects) its copy's instance data lists, the ones its mods
  add, a legendary's or a mod's own; a gun goes on without those that act on whoever holds it (a constant effect on
  the wielder: Bloodied, Nocturnal, a recon scope's marking, a plugin's own), and keeps what lands on a hit or sets off
  an explosion, which the shot replay reads (`StandInGear::PlanEffects`; taken out of the copy's own list, a list
  that is the base form's never edited, only let go of when none of it stays). Mods, look, rating, keywords and actor
  values stay (a SPECIAL legendary still raises the stand-in's SPECIAL, which acts on it alone). A friend's effects run
  in their game; on the stand-in they ran in ours, where an effect written for whoever wears the armor as "the
  player" acts on our player (a Nexus report: a stray chest and right arm piece on a player, in no Pip-Boy, whenever a
  friend's stand-in in an armor with a certain torso mod was near), and a cloak or slow time reaches past the
  stand-in. Every dressing of a stand-in (`Apply`, `WearOnStandIn`, `WearInArmor`, the frame's pieces after a
  switch-in) builds its copies in `Equipment::Give`, which leaves them off for a stand-in (`Puppets::IsPuppet`) alone:
  an NPC copy dressed as its owner's NPC (`WearRolled`) is one of this game's NPCs and keeps its legendary's effects,
  and a friend's frame lent to our player or a drop we pick up is ours to wear. An item whose record itself carries such an effect (its EITM, `TESEnchantableForm`) is said in the log
  once a session; whether the engine runs it on the stand-in is not read yet (dev `equipped <ref>` shows it). Dev
  `equipped <ref>` lists `effects=item:count[+recENCH]` for the armor and guns worn and `fromItems=ench@item` for
  what the engine runs on the actor from them. Written ahead of its rig test: not yet tested in a game.
- Weapon drawn/holstered follows the `kWeaponDrawn` state flag (`DrawWeaponMagicHands`).
- Sneaking and moving (`kSneaking`): the weapon-away sneak (MTBehavior's `MTSneakIdleLocomotion_SM`) sets off
  from its sneak idle only on `moveStartAnimated` (its `moveStart` waits on a condition that never holds), so a
  sneaking stand-in's start sends `moveStartAnimated` then `moveStart` and the graph in use takes its own
  (`MoveSync::NamesOf`, tested in SneakMoveTests). The resend every `MoveSync::RESYNC` is `moveStart` alone:
  `moveStartAnimated` is a wildcard there and would replay the set-off clip. The weapon-drawn sneak walks or runs by
  `iSyncSneakWalkRun` and `sneakWalkStart`/`sneakRunStart`; `iIsInSneak` is set every frame as
  `Actor::SetSneaking` would, so a graph rebuilt or back from a jump enters its sneaking states.
- The weapon-away sneak's Speed (`Gait::GraphSpeed`). Its walk (`MTSneakLocomotionBlend`, and the stand-to-walk
  `MT_SneakLocoEnterBlend`) blends a slow child whose clips play at 0.05 with the walk and the run, by Speed, and the
  children are synced: a little weight on the slow one slows the whole cycle to a near stop. The owner's own graph is
  fed more than the speed they report there (78.6 + 0.768 × it, measured on the rig: 99 at 27, 122.7 at 57, 199.7 at
  155), so a stand-in fed the reported speed held one crouched pose and slid, worst at a slow walk and in the 17 s
  enter clip. Puppets' post-channel write (the Speed the graph steps with: the engine's channel overwrites what is set
  before it) feeds a friend's stand-in crouched with its weapon away, out of power armor (where the line was measured),
  that same mapping from the set-off pace up (`MoveSync::START`: slowing to a stop under it, the reported speed), and
  everything else (a mirrored NPC that sneaks, power armor) the reported speed as before; `sneakwalk reported` turns it
  off to compare. The weapon-drawn sneak is fed what its owner's is, the reported speed.
- A draw or a holster while the stand-in moves sends nothing: the graph enters the other locomotion moving or
  standing as `iSyncIdleLocomotion` says, which is set every frame. A start sent again there (once at the holster,
  then while a thigh bone looked still for 0.6 s) replayed the stand-to-walk clip from standing each time: holds of
  0.6 to 2.8 s on the rig (2026-12-03), and the thigh read saw no swing on a skeleton the watcher's camera did not
  pose. Both are gone (tested in SneakMoveTests).
- A set-off out of the weapon-drawn relaxed idle (the idle flavour's `RelaxedStateStart`, a couple of seconds after a stand-in stopped with its weapon out): the graph refuses `moveStart` yet acts on it (its `ExitOnMoveStart` enters the Run on its next update). Held to be standing, the stand-in was fed Speed 0 and no gait and its way was not told until the next resync's stop found it moving: a friend backing away showed a forward run for 0.2 to 0.45 s (issue #711). So a refused set-off is tested with a stop on every frame for `MoveSync::SET_OFF_CHECK` (250 ms) from the frame after it, once per set-off, then every RESYNC as before (`puppetlegs` setOffsFound=; the log's "set off on a start it refused").
- Swimming (src/game/ActionState.h, `Puppets::DriveAnimation`). The graphs have no swim variable: the swim states
  (tread, forward, sprint, the dive) are a state machine entered by the action ActionSwimStart (0014DB5D), whose idles
  pick the event by the actor's graph and weapon (a person's `g_SwimStart_MT` or `g_SwimStart`, power armor's
  `..._PA`, a dog's and a mirelurk king's `SwimStart`), and left by ActionSwimStop (0014DB5E, `SwimStop`). The engine
  performs them as its own actor goes in and out of deep water: the water step of the actor's update (+C648A0, ID
  2229751, Actor's update slot) calls the swim setter (+CA5F90, ID 2230399), which sets or clears the move mode's bit
  0x400 (ActorState +0x08, the low 14 bits) and, only when the bit changed, performs `ActionSwimStart_DO` or
  `ActionSwimStop_DO` (default objects at +32172A8 and +32172E0) with the same action data `Actor::PerformAction`
  (+CD6C60, ID 2231177) builds. A stand-in has no AI and is put where its friend is; Puppets writes the friend's move
  mode (the swim bit with it) straight into its state, so the setter never saw a change and nothing performed the
  action: it walked, ran or stood in the water at swimming height. Now a stand-in, and the copy of an NPC another
  game runs, performs the start (by `Actor::PerformAction`, in its update, where the engine performs its own)
  as its owner's state says it swims (`kSwimming`, or the move mode's bit: an NPC's state has no flag) and the stop
  as it no longer does. Since the copy has the owner's move mode, the idles' own IsSwimming conditions hold on it.
  No graph says whether it swims, so what was asked is kept (`ActionState::Track`): a start the graph refuses (a draw,
  a landing, a get-up in the way) is made again every 0.5 s, six times, then let be until the owner's state changes;
  a graph built anew or put back in its base state is asked again; when the start is not taken at all its bare
  event is sent. The stop is performed once, as the action alone, whatever the graph answers. No transition in the
  game's behaviors takes `SwimStop` (MTBehavior.hkx and the power armor one, read for 0.29): the swim states'
  modifiers catch it (`swimStop_ForceGraphReevaluate_Mod` with the weapon away, `swimStop_EDM` with it out) and send
  `ReevaluateGraphState`, whose engine handler (+E00390, ID 2235379) performs ActionInitializeGraphToBaseState. Its
  idles enter the base state, or the swim again at once while the condition IsSwimming (+5A0A80, the actor's own
  move mode bit 0x400) holds. A graph answers only whether a transition took an event, so every stop is answered no,
  the engine's own actors' too (a rig run read the stop's six refusals as a failure). The stand-in's bit is the
  owner's by the time it is asked, so the reevaluation finds it out of the water. `puppet` shows
  `swim=<in> asks/taken/giveUps` per stand-in (a stop counts as asked, not taken). Each start and stop logs the
  stand-in's own swim bit and its graph's `iSyncSwimState` (`none` when the graph has no such variable, as no person's graph does), and the engine trace's
  `Anim_ReevaluateGraphState` counts the reevaluations. Nothing is asked of our own player.
- Name: `ExtraDataList::SetOverrideName`, and the hooked `GetActivateText` returns true for puppets so
  the HUD shows the name when you look at them (pressing E still does nothing).

## Shared NPC AI (src/game/NpcSync.cpp)

- Every loaded, living NPC from a plugin file has one owner, whose game runs its AI. The server decides:
  - nobody owns it: the first player to claim it (they have it loaded);
  - one down in its runner's game (its states say so: `ActorState::life`) stays with that game until it is up: no hit,
    talk or companion claim takes it over meanwhile (`Ownership::down`), its runner hands it to nobody, and no game
    offers to run one down in its own world. It changes hands while down only when that can't be helped (its runner
    lets it go: unloaded there, a load, the session left); the copy that lay down for it then stays down as it is in
    the game that runs it now, our hold ended, and gets up when the engine stands it up there (`CopyDown::AtLetGo`). A
    copy down of its own while its runner's states say up (the old runner's NPC, or one a blow of ours took down) is
    stood up after 3 s (`CopyDown::DownOfItsOwn`, WorldSync's `RaiseCopies`), and a blow of our NPC's that only knocks a
    copy down claims nothing (no kill). Before, Scribe Haylen, down in the host's game, was taken over by the joiner's
    ghoul's blow that took the joiner's copy down too, stood up there, and lay down in the host's game for minutes
    (`specs/tla`, `NpcDown`);
  - a player's current companion goes to that player, unless it is also another player's companion
    (then the first keeps it, so two players with Dogmeat don't trade him forever; the other's game asks
    again every 15 s rather than every 3 s, and at once when he is released: `NpcClaims`, `refusals=`);
  - a player who hits or talks to an NPC takes it over, unless it is someone's companion, or it changed hands or its
    runner claimed it again in the last 5 s (`Server::Options::takeoverCooldown`). The runner's game claims it again
    with each of its player's hits on it (2 s apart at most) as it does every 2 s while they talk to it, so two players
    shooting one raider leave it with whoever hit it first until they stop hitting it, instead of trading it every 5 s
    with its AI starting over in the taker's game each time; the other's hits reach it as damage, as any non-runner's.
    What a hit asks for is `NpcClaims::Book::OnHit`. A hit on a spawn (an NPC a friend's game made at runtime, below)
    asks nothing the server grants: what was hit is a copy placed from the spawn's template, no NPC of the friend's
    game to hand over, and the server leaves a spawn with the game that made it for good. The claim still goes, as
    often as a takeover would, so the server notes the hitter fighting it and believes their kill; their hits reach
    it as damage. The game logs once per spawn why the copy stays theirs (`spawnFights=`).
  - a player in workshop mode takes over the settlers of that workbench (`SettlerCommand`: those linked to it by
    `WorkshopItemKeyword`; four a round, every 2 s, each at most every 5 s) and claims again the ones they run, which
    are not handed off meanwhile (`commanding=`, `settlerTakeovers=`). Giving a settler a job runs on the settler's
    own AI in the commanding player's game, and a mirrored settler has none. Settlers made at runtime (most
    recruits) are no plugin NPC: at a settlement the host owns, the host's are shared as settler spawns and a friend's own
    are put away for the session (Shared workshop: "Settlers the host's game recruited" and "Our own runtime settlers at
    the host's settlements"); anywhere else every game runs its own. A job is the commanding game's own state (the crop's or
    post's owner, the settler's worker flags in Papyrus) and is not sent: the friend's game sees the settler move, not
    its job, and keeps the jobs its own player gave. On the rig (2026-11-01, Sanctuary, Codsworth as the shared settler)
    the host and the joiner each gave him a crop through workshop mode, the joiner's game taking him over first
    (`settlerTakeovers=1`).
  - any claim but the host's own game's, a runner's on its own NPC and an owner's on their companion (the server's
    companion book) is judged by where another game that runs the NPC, or ran it in the last minute, last had it (its
    states: the server's `npcSpots`): refused with the claimer more than `CLAIM_REACH` (32768 units, as a death's
    reach) from that, in the same interior cell or worldspace, or where they were before they last changed place
    within `LEFT_GRACE`, and the claimer told who runs it. A game has loaded, fights and talks to only what is around
    its player, so an honest claim is always that near; before, a claim was taken at its word. An NPC no other game has said a place for (first sight) or let go over a minute ago (it may have walked
    on unloaded) has nothing to judge a claim by, and the claim passes as before. Refusals are counted and logged at
    most every 10 s (`claim on ... refused: far from where ...`).
- The owner sends its NPCs' cell/worldspace, position, heading, speed, moveMode and weapon-drawn at
  20 Hz when they're in combat or within 3000 units of any player, else 10 Hz (unreliable). The
  others register the NPC as a `Puppets::Kind::kNpc` puppet: AI off, movement copied with
  interpolation, but it can be hurt and killed. Each copy renders 100 ms in the past when its states
  arrive at most 70 ms apart on average, else 150 ms, eased 2 ms per frame (`net status`: `fast=` NPCs
  we send at 20 Hz, `delayMs=` the range over our copies). A copy's path starts at the state it is on its way from, as a
  stand-in's does, and gliding (`puppetdrive glide`) its velocity is its path's over two of the gaps its states come at
  (50 to 200 ms, `MotionDrive::LookAheadFor`). Each state says when its owner's game sampled it
  (`ActorState::sentMs`, the owner's clock, as a player's states do), and the copy draws the states as far apart as
  they were sampled, however they arrive (`MirrorClock.h`, game-free and tested: `Prediction::SenderClock`, started
  over when the NPC changes hands). Stamped by their arrival alone, the states of an NPC whose owner halved its rate
  (it went past 3000 units from everyone, or its fight ended) were stamped up to 130 ms early for two seconds while
  the arrival clock learned the new gap, so the copy stood at each state and stepped on, and 125 ms late when the rate
  doubled again, so the copy fell that much further behind and then caught up; a state with no `sentMs` takes the
  arrival clock as before. If the owner's copy is in a
  different cell or worldspace (a companion that followed its player through a door), the local copy
  is not moved there; it runs its own AI meanwhile. The same goes outdoors when the owner's copy is more than
  a cell (4096 units) away from ours (fast travel, script moves), when no state came for 3 s (the
  owner's game is paused, loading or gone; owners send nothing while a menu pauses them), and for
  our own current companion (Dogmeat has one owner like any companion: a second player's recruit of him is dismissed with a notice). In an interior a copy follows the owner's however far
  across the cell it stands (`NpcPlace::LostWhy`): the whole cell is loaded. Held to 4096 units there, copies the host's
  game had across Corvega's assembly plant after it restarted from a save (its raiders where the save had them, the
  joiner's where the fight had left them) were never mirrored and stood still for minutes. A copy let go to its own AI walks its own way, and
  is put back where the owner has it when it is mirrored again: `net status` counts the fallbacks by reason
  (`fallbackWhy=` elsewhere/silent/far, `NpcPlace::Lost`; a copy never mirrored yet counts once too, so one left
  where it stood shows in the log), those while the owner's status named a menu that stops
  their game (`fallbacksPaused=`: their world stood still, so the copy's walk was for nothing), and the jumps of a
  body's length or more when mirrored again (`snapBacks=`, `snapMax=`), with the first few and every 50th in the log.
  Silent while the owner's status names such a menu (the Pip-Boy, the pause menu, a container, a terminal, or the
  settlement list a companion's dismissal opens, Workshop_CaravanMenu, sent as paused: their world stands still), a
  mirrored copy is instead held still where their last state put it, mirrored as before, for up
  to 60 s of silence (`NpcPlace::WhileSilent`, game-free and tested; `holds=` held/let go after all, `holdMax=`), and
  walks on from there when their states come back: no walk of its own, no jump. The hold outlasts the menu by up to
  2 s (`RESUME_GRACE`), since the status saying it closed can land before the first state. Not one in a fight here (our player
  hit it lately, it fights our player, or the engine has it in combat): a held copy can't fight back, so that one runs
  its own AI as before and jumps a little when the owner comes back. The copies a friend's game can take on are handed
  over by the owner's game after 5 s of the menu anyway (`PauseHandOff`); the hold is for the ones it keeps.
  The settlement list had no kind before, so a friend's copies of everything the dismissing player's game ran were let
  go after 3 s of it: the dismissed companion's copy beside a friend whose game had never had the companion's first
  meeting started that meeting there, a conversation of the friend's own the friend could not leave (rig, 2026-11-20:
  Codsworth's). Held still for the list, the copy starts nothing.
  Every change of hands restarts the NPC's AI in the game that takes it (from where that game's copy stood, a delay
  behind) and makes a copy of the game that had it, which jumps to the new runner's: `hands=` counts the changes and
  those within 10 s of the last (`NpcHands.h`, game-free and tested; a hit takes an NPC over, 5 s apart at most, and
  two players shooting one traded it every 5 s until the runner's own hits kept it), with the quick ones logged. `ownedBlocked=` is NPCs we run found with
  their movement blocked (a script's doing, or a copy's flag left on one; logged once each), `fightStandIns=` how many
  of ours fight a friend's stand-in, which can't be hurt or pushed aside. `mirror <ref>` ends with the engine's AI
  facts for any NPC (`ai:` process level, current package and its type, combat target, movement blocked, sit state).
- When the owner unloads the NPC (or leaves), it is released and the next player who has it loaded
  claims it. One that dies is kept until its death is reported (up to 15 s, `NpcHold`), and one our player hit
  in the last 10 s is not handed to a nearer friend. Mirrored NPCs are handed back to their own AI before saving.
  New players get the current
  owner list on join.
- Gear: each game rolls NPC gear on its own, so the owner reports what its NPCs wear when it changes
  (`ReportNpcEquipment`, owner only) and the server keeps the last report for newcomers. A copy is dressed
  from its own inventory only (`GearPlan`): it equips what it carries of the owner's items, unless that
  would take off something it wears that the owner's copy does not, and nothing is ever added or
  unequipped (the NPC is a real one of that game and goes into its saves: a settler the host dressed keeps
  the host's armor, and a corpse holds only its own roll, the weapon it dropped as it died put back: below, "What a dying
  NPC drops"). An NPC in a power armor frame is given only what goes in its hands (its weapon, a grenade:
  `GearPlan::InHands`), and power armor pieces are never put on a body. Where its roll lacks the owner's item it wears its own; the
  one thing it is given is a grenade or mine to hold for a replayed throw, which the throw spends.
- Rolled gear (0.25.0, `RolledGear.h`, game-free and tested; `Equipment::WearRolled`): the NPC's template is the
  session's (Roll, below), but its outfit's leveled lists, its inventory's lists (its weapon) and each weapon's object
  template were still each game's own: a raider spawned from a leveled base had a knife and no goggles in the host's
  game, a pool cue and goggles in the friend's (the rig), and the rule above left the copy in its own. The report now
  says the rest of what the owner's copy has (`NpcEquipment::rolledRead`: the armor and weapons it carries besides what
  it wears, and the mods on what it wears; not said for a dead one, one with nothing yet, more than the wire carries, or
  an item or mod the receiving game lacks, which FormTranslate takes off whole), and a living copy we mirror is made to
  match it in what its own game rolled: an item is touched only when the copy's own leveled sources can give it
  (`RolledGear::Walk`: its NPC, the NPC it was placed as and the roll's templates, their outfits and inventories, through
  at least one leveled list). Its rolled items the owner's copy has none of are taken out, the owner's it lacks given
  (built with the owner's mods), a worn one with other mods swapped (a gun in its hand taken away and given 300 ms later,
  as for a stand-in), and one it wears that the owner's only carries taken off. Nothing its lists can't give is given or
  taken (a unique, power armor, what a player or this game's story gave it); where the owner wears something that can't
  be had here, the copy keeps its own in that slot, and nothing of theirs for a slot its own kept item fills is given.
  What a dressing gave a copy, and what it found the copy holding of the owner's (`RolledGear::Matched`), is its own
  from then on (`RolledGear::Rollable`, `RolledGear::Given`, kept for that reference until our copy dies; a report that
  leaves the gear unsaid for a moment keeps it): never given again, taken or swapped. A living NPC's pockets are each
  player's own, so a knife given (or of its own roll), pickpocketed and given again at the next look would be a knife
  for every visit. The cost: a matched or given item stays in the copy's pockets for as long as it lives, whatever the
  owner's does with theirs. It is only taken off: worn where the owner's NPC no longer wears it (it drew another gun, or
  was disarmed), it goes in its pockets and the owner's goes on (given when its lists can give it), unless it has an
  outfit's mark (the engine would put it back on). Kept on, it held its slot for good: Johnny D.'s copy at the Atom
  Cats' garage, whose pipe gun both games had rolled, kept it through every gun the host's Johnny D. drew (rig,
  2026-12-05; specs/tla NpcGear finding 2). `gear`'s `match=` says no for a copy that wears otherwise than its owner's
  NPC with no rule to say why (`RolledGear::Unexplain`), not only when a dressing would change something. Forgotten when our copy dies (a death from the owner's game, or ours seen dead). The one exception is what an NPC spends, its throwables (a grenade, a mine, a molotov its lists can
  give): the report says how many of each the owner's copy holds (`NpcEquipment::counts`, in the 0.25.0 part of the
  wire), and our copy holds no more (`RolledGear::Plan::trim`, some of a stack taken out) and none once the owner's has
  thrown its last, given or matched or not (`Held::spent`). More is never given for a count: a pickpocketed grenade
  would come back. By design this goes for any throwable of a kind the copy's lists can give, however it came by it: a
  grenade a player slipped into the copy's pockets (a reverse pickpocket) is taken too once the owner's NPC holds none of
  that kind, as it can't be told from one of the roll. The rig's corpse held two molotovs in a friend's game that the owner's NPC had thrown.
  What the owner's NPC came by in play is not its roll and is never given (`RolledGear::Unrolled`, said as `unrolled=`
  by `gear`): the rig's raider (2026-11-29) picked up a dead gunner's laser gun, which no raider list gives, and its
  copy kept its own pipe gun in its hand by the rule above. Given, a weapon an NPC picks up would be had twice (where it
  fell in the friend's game, and on the copy), and a player's dropped gun picked up by a raider once for each player.
  This covers only items the copy's own lists can't give: a pickup its lists can roll (a raider picking up another
  raider's pipe gun) can't be told from its roll and is given like one, so if the ground item isn't synced as gone in the
  friend's game, there are two (a rig step checks it).
  The rest of a corpse (its chems, caps and other inventory an NPC's lists or death items add) is not gear and not this
  dressing's: each game rolls it for its own copy, and the loot of a shared corpse is a matter for its loot sharing.
  Never our companion, a friend's or a settler (`RolledGear::Dressable`: their gear is what a player gave them): a
  settler is one linked to a workbench here, a copy of the host's settler spawn (a beacon's recruit, which Spawns places
  with no workbench link), or any NPC in the workshop NPCs' faction (a plugin's settler at a settlement this game hasn't
  linked). The copy is dressed when it is mirrored (placed before the report came, loaded again after its cell unloaded)
  and when a new report comes. In a power armor frame too, in its hands only (`GearPlan::InHands`: its armor is the
  frame's, left as it is, and dressed once it is out, as the 2 s look sees it differ): a copy in a frame was left alone
  once, and kept its own roll's gun for good when it was in its frame before its dressing (an Atom Cat our game
  placed in power armor, or one whose dressing waited for the engine while MirrorFrames put it in the owner's frame), or
  when the owner's NPC drew another gun in its frame (a rifle in one game, a shotgun in another: specs/tla NpcGear). One the engine undoes 6 times in a row is given up on until its owner's gear changes, and
  then loses what the engine rolled on top of it last, all but its last marked item (`RolledGear::Leftovers`), so its
  corpse holds no more than the owner's. A corpse keeps what it was dressed in, so the shared loot is the owner's.
  The outfit's mark: the engine marks each item an outfit gave (`ExtraOutfitItem`, the outfit's ID on the stack) and
  rolls the outfit afresh whenever the actor holds none of them: `Actor::InitDefaultWornImpl` (1.11.240 +CA8BE0), which
  the AI runs again and again (`AIProcess::CheckforNewPackage_High` and others) and the NPC's parts as its 3D is built,
  asks `TESObjectREFR::HasOutfitItems`, and with none adds every entry of the outfit again (rolled at the actor's level)
  and puts the outfit's items on. The rig's first run (2026-11-29) took every piece of each raider copy's own roll and
  gave the owner's unmarked: a few seconds later each copy wore a new hood, leg or arm piece as well. So the owner's
  worn armor a copy is given carries the copy's outfit's mark, a dressing that would take the last marked item swaps one
  of the owner's pieces the copy holds unmarked for a marked one, and a marked piece the owner only carries is swapped
  for an unmarked one (taken off, the engine would put it on again). The gives go before the takes, marked ones first
  (`RolledGear::Order`; a swapped item's take spares the stack just given), so the copy never holds none of its outfit's
  items in between. The mark is the outfit the engine marked the copy's items with (`RolledGear::MarkOutfit`): its NPC's
  default outfit, else its inventory template's, unless its items carry another outfit's mark and none of that one's (a
  sleep outfit's mark never counts as its own, and a piece carrying it is swapped like a marked one).
  A dressing's equips and unequips are the equip manager's own (`ActorEquipManager::EquipObject` and `UnequipObject`),
  without the engine's sound and done at once rather than queued; the console's `equipitem` (only when the manager
  refuses one) played each equip's sound and landed a moment later. On the rig (2026-11-29) a friend's game played 41
  equip sounds in 10 s as 15 copies were dressed, some twice: a gunner's copy whose gun was swapped was dressed again
  300 ms later, found the armor its first dressing had put on not on yet, and put it on again. What a dressing put on is
  read as worn for 1.5 s after (`RolledGear::Landing`), so a second dressing never asks for it again.
  A dressed copy is looked at again every 2 s while
  loaded (`NpcSync`'s CheckRolled; `Equipment::RolledCheck`, read only) and dressed again when the engine changed it
  anyway, at most 6 times in a row. `net status`: `gearRolled=` dressings/taken/given/kept own/given up/found changed
  since, and `dressEquips=` the dressings' equips and unequips without the engine's sound/with it (the manager refused one); `gear <ref>` on the dev channel prints one NPC's worn and carried items under its session id, its outfit and
  the items that carry its mark, and for a copy its owner's last report and `match=yes`, what a dressing would do, or
  `unloaded` (no 3D, not dressed), its throwables' counts and its `unrolled=` items, for comparing two games
  (`tools/rig/gearcmp.sh` spawns leveled NPCs out of every faction and unaggressive in both games, so none fight, and
  compares them).
- Mods on the NPC itself (protocol 83, `ActorMods.h`, game-free and tested): a robot's parts from the robot workbench
  (Automatron: Ada's arms, legs, head, torso, armor and paint) are mods attached to the robot's own reference, not items
  it wears, so a friend saw the robot as it was before the workbench (a Nexus report on 0.16.0). The gear report now
  carries them (`NpcEquipment::actorMods`, read from the reference's `BGSObjectInstanceExtra`; not said at all when one
  was made at runtime, or when one is missing in the receiving game, `FormTranslate`). The build is the session's
  (`common/SessionBuilds.h`), as a roll is: the first runner's, kept by the server for the session's life (not saved,
  gone when the NPC dies). A later runner's different build goes no further and the session's is passed on in its place,
  so a hand-off never puts a copy that hadn't taken the session's build yet (it was fighting, or half way through a swap)
  into the first runner's own world. It is replaced by its keeper's game, by the NPC's companion owner's (their robot, as
  their player built it; a game never changes its own companion's parts), and by a runner whose game saw the build change
  while it ran the NPC (`NpcEquipment::modsChanged`: the robot workbench). A game says no mods for an NPC it took over
  with its own work on it open (`ActorMods::Say`), but keeps the build it read then (once every call of its own on it has
  been answered by the VM, however late, and a second after: `ActorMods::Calls`; a call past 10 s only lets the other
  copies' calls go on): a later one that differs is its player's change at the robot workbench, said as changed once and
  made its own work's (`Work::Mine`), so no later mirror undoes it in that world. An empty build never replaces a kept
  one (a read made before the robot's instance was there: the workbench can't make a robot with no parts). A game that
  mirrors the NPC
  attaches the parts its copy lacks first and takes off what is left after (`ObjectReference.AttachMod`, then
  `RemoveMod`; a part attached where another sits takes its place), so a copy stopped half way still has every part; one
  Papyrus call at a time, each judged as a copy's dressing (`OwnGear` kDressCopy), reading the copy again after each.
  Parts are a mod at an attach index: the same paint on two parts is two. A mod the build has at another index is not
  taken off (`RemoveMod` names no index, so it could take off the one just attached). A swap starts only while the copy
  is mirrored, loaded, alive and out of combat, and once started is finished through a fight, re-mirrors or not. The
  owner's gear is put on again when the parts land (an arm brings its weapon). It gives up after twice the changes and
  two more calls until the build changes again: a re-mirror renews the count only of work that had finished, so a copy
  mirrored again every few seconds still gives up, and stays given up on. The calls go through the copy's Actor script
  object, found and never made (making one inside the VM on a mirrored NPC has crashed the game), and looked up only
  when a call is needed: an NPC whose base has no script has none (a brahmin, whose horns and heads are mods on it,
  rolled by each game on its own). No call is tried or counted on it and nothing is given up on or warned of: the copy
  keeps its own mods (`Work::noScript`; the first of each race, a few a session, is logged with its base and race, and
  `modsNoScript=` in the status counts the NPCs seen so this session). The object is looked up again every 5 s (one
  lookup, no call) and at once at a re-mirror or a new build, and the work goes on when one is found: the VM can bind
  a robot's late, just after a load. So
  the mirror evens out robots (their bases have scripts) and any scripted NPC with mods of its own, and leaves a
  creature's variant each game's own. The copy keeps that build in its game's saves, as it keeps the session's roll.
- Power armor (`MirrorFrames.h`, game-free rules tested; `MirrorFrames.cpp`): the report also names the frame (its
  furniture base) an NPC is in in its owner's game. A friend's copy (a mirror) is put into a copy of that frame placed
  here for it (`RemotePlayers::PlaceFrameCopy`, kept out of saves as every frame copy), with the owner's pieces in it,
  which the engine's switch-in moves onto it and puts on. As the owner's copy gets out, or goes into another suit, ours
  gets out of the copy and the copy goes (buried as every copy). The game's `SwitchToPowerArmor` with None only begins
  the engine's exit (state 3) and leaves the rest to the actor's update, which a mirror never runs (Puppets swaps it for
  one without AI): the mirror stayed in, and a save kept it in the frame. So the exit's own steps are run one after another
  there and then (`Equipment::SwitchOutOfPowerArmor`, 1.11.240), as the engine runs them for an actor whose process is
  not high: the pieces back into the frame, the race and the 3D given back, no exit animation; the bad-position mark the
  finish leaves is taken off (a mirror's place is its owner's). For a high actor the engine's exit first preloads its
  own 3D's animation graphs on the background loader thread (`ExtraAnimGraphPreload`) and waits on it; running the
  transfer and the finish over that load crashed the loader thread and hung the game at a session end. So the exit is
  begun with the game's `bPreloadPAExit` off for that one call (no preload: the engine's own way for an actor that is
  not high), it is never begun or carried on while a preload of the actor's is still loading (a frame's try waits for
  the next frame, a save, a load or the session's end waits up to 1.5 s), and an exit left part-way is carried on with
  the engine's step, never by calling the transfer directly. Armor the switch-in gave that is still on it after the
  exit (a piece, a frame item) is taken back. A mirror gets out before every save and load (a step before the stand-ins'
  graveyard is flushed, so the copy is kept out of that save), as the session ends and whenever we stop mirroring it, so
  neither the frame nor the power armor state reaches a save; it goes back in once it is mirrored again. A body
  (dead, dying or knocked down) is never taken out, as the engine never takes one out: it stays in the suit as on its
  owner's game, its pieces looted off it there, and when we stop mirroring it the copy is left to the game with it
  (saved as the game's frame). An NPC killed in its owner's game goes silent there about 3 s before its death reaches
  us, so a mirror in a copy whose owner's copy goes silent is held there, still mirrored and still at its owner's last
  state, for up to 10 s of silence, and so is one the server lets go of meanwhile (it does that just before the death
  of an NPC that died in its runner's game reaches us): its death then leaves the body in the suit; its states back, it is mirrored on;
  anything else (the 10 s over, its owner gone, its cell unloaded, a save, a load, the session's end) stops mirroring it
  as any stop does. Only silence holds: an owner's copy that went through a door or ran far is alive, and ours gets out
  at once. Every stop leaves the copy while the NPC is still a mirror (before Puppets lets it go, and at a save, a load
  or the session's end before the mirrors are released), since the exit only ever takes a mirror out. One whose exit did
  not take as mirroring stops (refused, or a preload still loading after the wait), or knocked down alive at that
  moment (counted: `releasedKnocked=`), stays in it and the copy is left to the game the same way: never left in a copy
  nothing holds or saves. The switch-in makes the copy persistent, so it outlives its cell while the NPC is in it; the
  exit demotes it, and a frame whose cell is not loaded here (the friend walked off through a door and left the NPC
  behind, its exit run as its cell unloaded) is then unloaded by the engine at once: its form is freed and its record
  of changes stays under the cell, which brought it back, the owner's pieces in it, into the friend's save. A copy is
  therefore buried only while its handle still names it under the ID it was placed under; otherwise it is forgotten
  and its record dropped (`SaveGuard::Forget`, as for a friend's frame copy, `HeldCopy.h`; counted `unloaded=`), and
  so is a copy placed and not yet got into that went with its cell. Talking to a mirrored NPC in a copy (the
  conversation stops mirroring it) takes it out of the suit for the dialogue while its owner's copy stays in; it goes
  back in once it is mirrored again. Never touched:
  an NPC our game runs, a frame that is not its copy, a mirror in a frame of its own here. A frame our game lacks is not
  shown (logged once, `framesNotShown=`). `npcpa <ref>` on the dev channel says an actor's power armor state and copy.
- Roll (`NpcRoll.h`, game-free and tested; `Rolls.cpp`; protocol 50): a leveled NPC (a bloatfly, a ghoul, a raider
  placed from a leveled list) is put together by each game on its own as it first loads, its list and its legendary
  chance rolled at that game's player's level, so one game had a legendary black bloatfly where the other had a plain
  one. The engine keeps the roll on the reference (`ExtraLeveledCreature`: the NPC it was placed as and one NPC per
  template slot, traits to keywords). The owner reports it (`kReportNpcIdentity`: the slots, its level, legendary or
  not, and for a spawn its factions, never the companion's, the player's or a rescued settler's REDialogueRescued: `NpcRoll::Shared`; a copy in that one offered to join the friend's settlement) when it changes, and the server keeps the first runner's as the session's roll: a
  later runner's report is ignored while it stands, and it goes when the NPC dies and when nobody runs it; when that
  player leaves while someone else runs the NPC, it stays, as that runner's. A newcomer is told the run NPCs' rolls. The others write the owner's roll onto their copy while they
  mirror it (its `ExtraLeveledCreature` slots) and give it the owner's level, only when theirs was placed as the same
  NPC and each of the roll's NPCs is one their lists can give (`NpcRoll::Walk` over lists, templates and legendary
  templates); a roll that can't be written is tried 3 times, 5 s apart, then left as their game has it. The engine puts
  the NPC together from those slots when the copy loads, so the roll is the owner's from the copy's next load on (a cell
  left and come back to, a fast travel, a save loaded): on the rig, written ghouls were the host's once the cell loaded
  again, while `CopyFromTemplateForms`, a disable and enable and `Reset3D` left the NPC already made as it was, so a loaded copy is never rebuilt (that risks the game mid-fight): only the roll is written for its next load. Until
  then only the level is the owner's. A plugin's NPC whose base is a plugin's NPC (not leveled) is every game's own,
  and its factions are its game's story (a recruited settler), never set from another game. `net status`: `rolls=`
  sent/known/written/kept/factions set; `mirror <ref>` shows ours and theirs.
- Shared rolls (protocol 57, docs/SHARED-ROLLS.md; `SharedRoll.h`, `RollHook.cpp`): the roll above came after every
  game had built its own, so it took only at the next load. Now every game builds the NPC as the session's roll the
  first time: a hook in the engine's leveled-actor resolver gives it a friend's spawn's roll as we place our copy, the
  session's roll of a plugin's NPC (kept by the server for the session's life, in the session file, sent to a joiner),
  or the session's pick, seeded by the session and the reference and read at the session's NPC level (the host's
  `sNpcLevel`: average by default, highest, host or own) and with the session's legendary chance multiplier
  (`sLegendaryDifficulty`: the average of the games' difficulty multipliers by default, host or own). The report above is now the check (`rollsDiffer=`, which should stay at 0).
- Hits on a copy whose roll is not the owner's yet: what our hit took is reported as a fraction of the copy's maximum
  and the owner takes that fraction of its own, so the shots it takes to kill are as many as the shooter's copy needs,
  dealt through the copy's damage resistance. A copy rolled tougher than the owner's NPC (a Stalker's 30 DR against a
  Roamer's 15, a Guardian against a Watcher) takes less from each shot, and so does the NPC; one rolled weaker, more.
- A copy whose health maximum is not its NPC's (protocol 79): with the shared rolls the two are the same, but a console
  command or a mod's script can set an NPC's health in one game only, and then the same share is another amount of
  health in each game (a blow that takes 30 off a copy with 100 takes 60 off an NPC with 200). Every health report now
  carries the maximum it is a share of (`ActorHealth::maximum`; the server keeps it for a joiner, `NpcHealths`), and a
  game says in its log, once for each copy, when its copy's maximum has stood apart from it for 5 s
  (`CopyHealth::Maxima`, `copyMaxima=` now/said). Damage stays a share: sent as points, the copy's share and the
  NPC's would part after every hit and the copy would jump at the next report, the "heal on hit" of
  docs/HEALTH-SYNC.md. The fix proper is the copy taking its NPC's maximum, which needs a look in a running game first
  (which modifier moves the maximum, and whether a save keeps it).
- A copy's health is always its owner's: what it gains with no report from the owner's game is taken back once it has
  stood 100 ms (`CopyHealth::Book::Check`, `copyGains=` times/health), as a drop with no hit of ours is given back. A
  copy rolled legendary here and plain there mutated at half health and healed to full, which stood and was never
  sent: the player who hit it saw their hit heal it while the NPC stayed at half. A gain under 1 % of the maximum is
  left until it adds up; a new maximum (the owner's level set on the copy) keeps the share of it the copy stood at.
  A hurt copy that regenerates here gains about once a second for as long as it is hurt: each gain is taken back and
  counted, but the log has a copy's first, then one line every five minutes with how many more there were
  (`RollingLog::Repeats`), and at once a gain over twice the one last logged (the mutation's heal).
  What still differs until the next load: the copy's name, its mutation's look and its damage resistance.
- A drop on a copy with no hit event of ours, in the second (of the world's time, GameClock: a slowed game's second) after our player's shot or swing aimed at it (the nearest copy
  the view is on, `CopyHealth::NearestAimed`), is the shot's: sent to the owner's game as any hit's damage, not given back
  (`CopyHealth::SHOT_REACH`, `copyUnseen=`; the first logs a warning). Not with another hit on the copy in the 10 s
  before (its effect may still tick) or a blow of ours left to the owner around it. On the rig a host's shot took 24.6
  off a friend's raider and no hit event for it reached the mod: it was given back, the raider never lost a point in
  the game that ran it, and only the friend could kill it. A game whose hit events stop (another mod can stop them
  before ours) made every NPC a friend runs one its player couldn't kill. A killing shot with no event is the shot's
  too (`Book::Fell`), and a drop still being judged when the copy heals itself (a step of its own heal within 100 ms,
  as a friend's Dogmeat did every 0.7 s in a player's log) is judged before the step is taken back: before, the
  take-back swallowed the shot.
- A game whose hit events don't reach the mod at all is told apart (`CopyHealth::HitEvents`, `hitEvents=ok|missing/spells`):
  three drops in a row taken for our player's shots with no event (`copyUnseen=`), and none of our player's hit events
  between them on any NPC the session can name (`Protocol::IsActorRef`), and the log warns once a run; the first of our
  player's hit events ends it. While they are missing, a shot books every copy within 12 degrees of the view (`CopyHealth::AllAimed`: a shotgun's spread, the
  neighbour of the one aimed at), a drop on a copy that an explosion of ours reached here alone (`RemoteEdits::Seen::ours`,
  not reported) is ours, one that a blast going off in the owner's game too reached is the owner's, and another hit
  blocks taking a drop for our shot's only within 1 s of it, not 10 (a friend's grenade, whose hit naming no actor still
  came there, left every shot at that NPC healed back for 10 s). Up to now a player whose game sent no hit events still
  healed the enemies a friend ran with every pellet that strayed and every blast's splash. An explosion set off here for
  a friend (or a trap's) marks every copy it reaches as the owner's blow (`CopyWatch::FriendsBlast`), in any game: its
  hit names no actor, so before, a drop of blast and shot together was all taken for our shot's and dealt twice.
- Fix-ups: a copy that is off here while the owner's runs is switched on (`enable`), and a friend's companion
  standing near us whose copy is in a cell we have not loaded is moved here (`moveto`). Each is tried at most
  every 5 s (10 s for moving) and three times per NPC (`RetryBudget`): one a quest keeps off in our game is
  then left as it is. The tries start over once the copy is on, or here (`net status`: `gaveUp=`). A switch-on gets
  three more, quietly, each minute after its last try while the owner's copy still runs (`RetryBudget::ROUND_GAP`;
  the log says a later round only when it switches something on): what refused it may have changed (the marker's
  children loaded as our player came near). Up to 0.29.6 three tries spent early left a friend's ghoul pack off here for
  the rest of the session.
  One an enable parent switches is switched on through the parent at the top of its chain (`EnableChain.h`,
  game-free and tested; `EnableParents.h`): the engine's own `enable` returns at once for a reference with an
  enable parent ("... has enable state parent ... will be ignored"), so up to 0.10.1 such a copy stayed off for
  good. Gun Run (DN083_Barney, a misc quest, so each game runs its own) enables Salem's mirelurks, their ambush
  spots and eggs through one marker (MirelurkQuestEnabler, 000C3D6F) at its stage 30, in the game of the player who
  got there; a friend fought a mirelurk the other player could not see anywhere (a Nexus report on 0.10.1). With
  everyone on their own story, never a parent that switches a character of a story (unique, essential or in a quest's
  alias) or a reference not found here, down through the markers under it (one marker often switches a whole scene,
  characters of our own story among them; up to 0.29.6 no parent at all then, ghoul packs included), nor one the
  opposite way (that parent would have to go off). The friend's NPC running proves only
  that their chain is on, not that ours is off because our game is behind: a plugin only our game has may hide a
  vanilla NPC behind a marker that stays off, or our story may be ahead and a quest of ours switched the marker off
  again. So a parent is switched on only when every parent was made by the game's own files (Fallout4.esm and the
  official add-ons) the table below was made from (another plugin changing a vanilla link or marker, as the Unofficial
  Patch does to many, is let through and named in the log: up to 0.29.6 it was refused, and with it most ghoul packs of
  a game with the patch), no quest, scene or other script of the game's own ever turns a parent of the chain off (one
  that only its own reset script turns off, DefaultDisableRefOnLoadOrReset or defaultDisableOnResetIfLocWasCleared on
  itself, is off again at its cell's next reset whatever we do: `DisabledParents::RESETS`, 69 of them, the ghoul packs
  a trigger wakes in Boston Airport, DN024 and DN068 among them), the top is off as its plugin has it, no parent is a dead actor or deleted, and the chain's parents
  switch at most 64 references between them (Gun Run's marker: 48). The scripts that turn parents off are read from
  the game's files once and kept in a table (`DisabledParents.h`, written by `tools/questscan.ps1
  -DisabledParents`: quest stage fragments, quest, alias, reference, base object, topic, scene, package, perk and
  terminal scripts, calls followed a few deep, each judged with the property values it has where it is attached;
  aliases forced to a reference or filled with a forced location's references of a ref type, collection aliases
  turned off with DisableAll): 677 of the 1624 enable parents of Fallout4.esm, Automatron, Far Harbor and Nuka-World,
  323 of them off in their plugin. Half the quest scene markers are off in their plugin, turned on at one stage and off at a later one: the
  airport's Brotherhood (BoSAirportGuards, 0019C046: BoSEnable's stage 10 on, its stage 200 and Inst307Fight's
  stage 10 off) would come back for good, 11 soldiers and a scribe, in the game of a joiner past it the first time
  the host's game ran one. Those are left to our own story (`kStoryTurnsOff`). Gun Run's marker is only ever turned
  on. Whether the top is off as its plugin has it: the references loaded with the game's data are listed once at
  kGameDataReady, before any save, with which of them were off. One that was off then is as its plugin has it; one
  that was on then (every enable parent in Fallout4.esm is persistent, so loaded with the data) is refused whatever
  its change flags say, as our game switched it off. One not loaded with the data, a temporary one, is switched on
  only if our save records no change of its flags. A save's change of a reference's flags
  (`BGSSaveLoadGame::GetChangeFlags`, CHANGE_FORM_FLAGS) can't say whether our game switched it: the engine records
  it for a reference it only loads (`TESObjectREFR::Load` sets an in-game flag, which records it whether anything
  changed or not), and a fresh game had it on Salem's marker at Gun Run's stage 5, before any script touches it, so
  the first rig run refused every switch-on. What the table can't see is switched on all the same: a marker turned
  off through a variable set at run time, a struct, a collection element reached by index, a conditioned alias or
  one filled from a location that isn't forced, or by the console; one our story never needed to touch (our quest
  took another branch); an NPC a mod only the friend has freed of its parent; a base-game marker that a script of an
  add-on the table wasn't made from turns off; a vanilla marker or link a mod changes, or a mod's script turns off (no
  table covers a mod's scripts). The table names the files it was made from (`COVERED`), and a parent
  from any other official file (the workshop add-ons, Vault-Tec's among them, weren't installed where it was made) is
  never switched on (`kNotCovered`). The
  log line says what was switched on or why nothing, with that count, the top's change flags and its state in its
  plugin; `switchedOn=` counts tries/those through a parent. The switch-on before a friend's kill (WorldSync) goes
  the same way, and `switchedOnToKill=` counts only the ones that switched something on.
- Console commands: each one is compiled and run on the spot, so the copies taken over from their own AI are
  spread out, 8 a frame at most (the rest keep their snapshots and wait a frame), and the commands run for NPCs
  are counted (`CommandMeter`; `net status`: `cmds=` last frame/most, `busy=` frames over 32, `rereg=`,
  `released=`), with a log line for a busy frame at most every 10 s.
- An owner more than 6000 units from an NPC releases it when a friend in the same space is within
  4000 units and at most half as far (not its companion, its conversation partner or an NPC
  fighting the owner), so enemies react to the player standing next to them. The owner doesn't claim
  it back for 2 s (the friend's game, which looks four times a second, claims it) and hands the same NPC off at
  most every 30 s (`HandOffClaim.h`, game-free and tested). Each hand-off is for one player. One that comes back to
  its owner unclaimed is a strike against that player for that NPC: their game has no reference of it, only a copy
  (`Spawns::Absent`), or its story keeps it off, or its claim was only late (a hitch as a cell loads, a slow link).
  The owner can't tell which, so one strike costs nothing but the 30 s; two in a row (none where their game ran it
  in between) and it is handed off for that player neither this way nor the next for 5 min, then tried once more.
  Another player near it is still handed it. A return while that player's status names a menu that stops their game
  (the Pip-Boy, a container) is no strike, and such a player is not handed an NPC in the first place; a game that is
  loading says nothing the owner can read, which the two strikes are for. Up to 0.18 the owner waited 10 s and let
  go of it again every 30 s, so an NPC a friend's game could not run stood still a third of the time; now it stands
  2 s twice, then 2 s every 5 min. The friend's side: their copy of such an NPC is kept
  for 4 s while nobody runs it (`SpawnBook::UNRUN_GRACE`, `Theirs::Unrun`), no longer deleted at the owner of 0 and
  placed again at the next state; it runs its own AI meanwhile, as a copy does before its first state. Another
  player's game taking it, or the 4 s running out, ends it as before. `net status`: `handOffs=` handed/came back,
  `handOffsBackedOff=` NPC-and-player pairs backed off now/returns not counted for a menu, and in the spawns
  segment `unrunKept=`, `unrunEnded=`; the log: "handing ... to a nearer player (player N)", "came back to us
  unclaimed" (the first: "handed off again in 30 s at the soonest"; the second: "2 times in a row: not handed off
  for them again for 5 min"; in a menu: "not counted"), and in the friend's "which nobody ran for a moment ...: our
  copy of it is kept". Not seen in a game.
- A friendly NPC goes to a friend much sooner (`FriendlyHandOff.h`, game-free and tested): a copy runs no AI, so a
  friend beside an NPC the other game runs saw it walk but never greet them, turn to them or play its idles. Not
  hostile to the owner or (by the friend's stand-in) the friend, not in combat, not the owner's companion,
  conversation partner, one holding them, a settler they command or one they fought lately; the owner more than
  2000 units off (or in another space), a friend whose game runs within 800 units and at most a third as far. The
  facts must hold for 3 s, and the owner must have run it for 20 s, so a friend walking past or a just-taken NPC
  moves nothing; it comes back only when the owner is within 800 and the friend beyond 2000. Through the same
  release as above, and with its two strikes and 5 min for one that comes back to us unclaimed from the same friend
  (their game could not take it): that friend is passed over, another beside it is not (`TakerOf`). `net status`:
  `friendlyHandOffs=` handed/came back; the log: "handing ... to a player standing next to it".
- A game stopped by a menu (`GameStop::Now`: `UI::menuMode` above 0, the one place the plugin asks it) for 5 s
  (`PauseHandOff.h`, game-free and tested) offers to run nothing new, NPCs or frames, and releases the NPCs it runs
  that a friend can take on: a friend in the same space within 6000 units of it, whose own status names no menu
  that stops their game (Pip-Boy, pause menu, container or trade, terminal). Through the same release as above (not
  claimed back for 2 s, not let go again for 30 s, but never held back for 5 min: the stopped game claims nothing
  back while it is stopped); the friend's game claims it as nobody's. Kept: its companion,
  its conversation partner or one holding it, settlers it commands, one its player fought within 10 s (`NpcHold`;
  one dying is no candidate and is kept by the hold too), its spawns and frames. An enemy fighting the stopped
  player is let go once the fight's 10 s are over, so it fights on in the friend's world. After the menu closes
  its game copies them from the friend's (`NpcPlace::Follows`), and a hit takes one back as any takeover does. A
  quick look at the Pip-Boy (under 5 s) changes nothing; a loading screen ends the count. `net status`:
  `pauseHandOffs=`, `pausedFor=` (seconds the current stop has lasted).
- What our player puts on an NPC that lasts is held where the NPC runs (`EffectHold.h`, game-free and tested;
  `EffectWatch.cpp`): a perk's activation (Intimidation, Animal Friend and Wasteland Whisperer pacify, Robotics Expert's
  hack shuts a robot down, sets it to self-destruct, turns it on its own side or puts it under the player's command),
  the turrets and robots a terminal our player used links to (its LinkTerminalTurret, LinkTerminalProtectron and
  LinkTerminalAssaultron chains: the hacked terminal's and the hacker holotapes' shutdown, frenzy and turn to our side),
  a spell or a weapon's effect our player cast on it (the Mesmetron, the Cryolator, Iron Fist's paralysis), or an effect
  the NPC cast on itself within 5 s of our player's touch (the hacked robot's meltdown cloak is its own ability). Two
  perks fire no activation event: Robotics Expert's Hack links our player to the robot (`perkRoboticsExpertLink`) and
  opens its terminal on the Pip-Boy, so the terminal menu opening with our player linked to a robot within reach is a
  touch of it; the pacify perks' hold-up, incite and command effects and Robotics Expert's frenzy come as the NPC's own
  cast or an activator's, and only our player's perk scripts cast them in our game, so they are booked as ours. Such a state lived only in the game where it was put on: elsewhere the
  NPC is a copy with its owner's state, and the owner's NPC never had it. A player hacked a robot to self-destruct; it
  blew up in their game and stood in their friend's: their game lost the robot to the friend's while the hack's
  terminal stood on the Pip-Boy (the pause hand-off), and its death came after the server's 10 s of a fight, from a game
  that no longer ran it, and was dropped (a Nexus report on 0.29.7). Now our game takes such an NPC over and keeps it
  while the state lasts, as it keeps one our player hits or talks to: claimed every 2 s through
  `OnLocalInteraction` (a takeover, or our claim that refuses a friend's hit the takeover, and `NpcHold`'s fight, so no
  hand-off gives it away). Held for 10 s after the last touch (an activation by our player, an effect of theirs), not
  counting time a menu stops our game; while an effect booked as ours is on it (its active effects, read each scan);
  while it is unconscious or a commanded actor since our touch (Robotics Expert's shutdown is `SetUnconscious`, the
  commands `SetDoingFavor` and `SetCommandState`); and while it is no longer hostile to our player after being so at or
  since the touch (a turret the terminal turned to our side changes factions, no effect). Its death, whenever it comes, goes from the game that runs it. Not
  covered: a spawn a friend's game made, their companion, one down in their game (the server hands none over): the
  claims still note us fighting it, so its death in our game is believed, but a pacify or a shutdown stays in our game
  alone; a friend's copy shows the NPC's movement and fire, not its pose (hands up, a robot lying shut down).
  `net status`: `effectHolds=` holds begun/held now/effects booked/our player's activations of NPCs/actors touched
  through a terminal/robots touched by a Robotics Expert hack/effects begun on NPCs; the log: "holding ... while our player's touch or effect on it lasts".
- Remote players' stand-ins are in PlayerFaction, so enemies in the owner's world attack them. Hits on a
  stand-in by an NPC are forwarded to that player (`PlayerHit` -> damage to their health), naming the
  NPC. An explosion's hit is not, when the explosion goes off in their game too (one reported, a trap's,
  a death blast), nor the fire a shared throw left (`CopyHealth::PassedToStandIn`, `standInBlowsThere=`): it hurts them there, and forwarded as well it
  hurt them twice. Hits by NPCs made at runtime are sent only for one the attacker's game shares (see Spawns), under its spawn id; the victim ignores hits
  from an NPC that isn't loaded, alive and within 140 m in their world, and any while a menu pauses
  their game (`UI::menuMode`; `Main::freezeTime` stays false). The damage was resisted by the
  stand-in's copy of the victim's armor; the victim scales it by their own difficulty
  (`fDiffMultHPToPC*`, NPC hits only) and VATS (`fVATSPlayerMenuDamageMult` while targeting,
  `fVATSPlayerDamageMult` = 0.1 during playback). Not yet: the victim's perks, legendary armor
  effects, limb damage, radiation and stagger.
- Shots are shared too (see Weapon fire).
- Power armor frames standing in the world are shared the same way (`FrameShare.h`, game-free and tested), so a
  friend's suit stands on their rack in your game too, parked before the session or not. A frame is furniture
  (`TESFurniture` with the engine's power armor keyword), not an actor: the owner's game finds the ones standing in
  its loaded cells by a walk of their references every 2 s, claims them through the same claims (a plugin's frame
  reference is the same in every game; one made at runtime is shared as a spawn instead, see Spawns), keeps one it runs while
  its reference is still there (worn by its player, or in a cell since unloaded), and sends its cell/worldspace,
  position and heading as an `ActorState` once a second and at once when it moved a unit or turned a hundredth
  of a turn. Who runs one: the last player to get into or out of it in this session (a use takes it over as a hit
  takes over an NPC; the frame a player had left last as the session began counts as used), else the host's game,
  whose world is the session's, for any standing in its loaded cells; a joiner's game never offers one it has not
  used. The others move their own reference of the frame to where the owner's game has it, when that spot is in
  the area their engine draws: in place when it is loaded within 256 units, else through the console (`moveto`
  and `setpos`, three tries 10 s apart, `RetryBudget`); never one that is disabled there (their player wears it),
  fills a quest alias of theirs (the museum's suit before Concord is done), or has an actor of theirs in it.
  Nothing is mirrored (a frame has no AI) and its pieces are its own game's (loot keeps frames per player). A
  synced frame is not written off as the receiver's own suit for having been moved, or for their player's earlier
  use of it (`ArmorFrames::OriginalFacts::synced`). `net status`: `frames=` run/standing, `frameStates=`,
  `framesMoved=` in place/through the console, `frameGaveUp=`; the `mirror <ref>` dev command describes one.

## Spawns (src/game/Spawns.cpp, src/game/SpawnBook.h)

NPCs a game makes at runtime (a random encounter's raiders, an ambush, a settlement's attackers) have ids
(0xFF......) that are that game's own: in another game the same id names something else, or nothing. Playing,
the host saw mongrels where the joiner saw ghouls, and the joiner's follower fought an enemy only the joiner's
game had. So each one is shared as a spawn, run by the game that made it for good:

- The owner's NpcSync scan finds one of its runtime NPCs loaded, alive, in combat or hostile to its player (never
  a stand-in, a copy, the player or its companion), or a random encounter's actor calm or not (Encounters, below),
  and reports `kReportSpawn {spawn id, base, cell or worldspace, position, heading, quest, alias, kind}`. The spawn id is the NPC's own id first; one another game's spawn has is
  refused naming that game, and the next one asked for is spread over the runtime range (`CandidateId`). Spawn
  ids keep the 0xFF prefix (0xFE is light plugins' range), so every check of `IsShareableRef` still turns them
  away; only the messages about NPCs take them (`IsActorRef`), and each game looks its own NPC up under one.
- The base is what every game puts together the same: the first of the leveled data's templates that is a whole
  NPC (no template of its own), else the NPC it was placed as (a leveled one is rolled again by each game), else
  its own base when that is a plugin's. Without one it isn't shared. A copy is placed from the NPC the owner's game
  placed it as when that is a leveled NPC in ours too, so our engine rolls it and the owner's roll is then made ours
  (Shared NPC AI: Roll); it waits up to 2 s for the roll (`NpcRoll::IDENTITY_WAIT`), else it is placed from the base,
  and a copy placed before its roll came stays as it was placed (never swapped in front of a player). A spawn's copy keeps
  its own roll (our engine's name, legendary and damage resistance) until its next load, as any loaded copy does (Shared
  NPC AI: Roll): the roll is written for that load, never put together under it, and a spawn rarely lives that long. The copy is put in the owner's copy's
  factions and taken out of the rest (a random encounter's scavengers and a settlement's settlers get theirs from
  their quest at runtime: a copy of one template's NPC had that NPC's own, a friendly settler in one game, a hostile
  scavenger in the other); never our player's or our companion's faction.
- The server grants an id to the first game to ask (`actorOwners` names the owner; `spawns` holds the details),
  sends the others `kSpawned` and everyone the owner. A joiner is sent the spawns before who runs NPCs. Limits:
  32 a player at once, 128 in the session, a budget of 32 and 2 a second; past them the answer names nobody and
  the game asks again 10 s later. Nobody else can claim one; a claim to take one over notes the claimer as
  fighting it, and the claimer's game logs once per spawn that its copy stays the owner's (Shared NPC AI, takeovers).
  A copy that dies here is reported under its spawn id only when the death is this game's own (its death event names
  a killer, or no report of its owner's took its last health): one that fell to its owner's own report of its health
  with nobody named is dying in its owner's game, which reports it with the kill it saw (`NpcHold::ReportCopyDeath`,
  `copyDeathsLeft=`). Before, each such copy sent a death the server dropped with a log line (the reporter was not
  fighting it), or, from a player who had fought it, one the server took ahead of its owner's.
- The others place a copy (`CreateReferenceAtLocation`, kept out of saves like a stand-in) while their player is
  within 6000 units of where the owner's game has it, in the same space, and the owner's stand-in is within 8000
  of it; 2 a frame at most, 3 tries. NpcSync mirrors it under the spawn id as any NPC another game runs: states,
  gear, shots and health. None while a runtime NPC of our own stands within 128 units of where their game has it
  (`SpawnBook::NPC_SAME_SPOT`, `Facts::oursThere`: alive, no copy or stand-in, not our companion, and the same
  encounter's NPC, `SpawnBook::StandsFor`: of the spawn's base, or rolled from the same leveled list as the friend's
  roll of it; hostility alone is no match, as a raider of ours beside a friend's gunner of another encounter is not
  it): two players crossing one random encounter's trigger each rolled the encounter in their own game at the same
  markers, and each game shared its NPCs, so every raider stood twice in each game, its own and the copy of the
  friend's, on top of each other (a Nexus report on 0.10.0). `Spawns::OwnMadeNpcAt` looks only as an unplaced copy is
  about to be placed, at most once a second, and nothing is latched: once ours is gone (dead, or off fighting
  elsewhere) the copy is placed. A copy placed already stays, whatever comes to stand beside it. A host's settler
  (`SettlerSpawns.h`) is never withheld this way: a settler of our own save standing there is another person. So each
  game fights its own, as before spawns were shared; the friend's hits on theirs reach nobody here, as no copy is
  loaded. `net status`: `npcOursThere=` is one number, the copies withheld; the no-copy log names the reason.
- A living copy goes when its player leaves it 9000 units behind (placed again on coming back), when its cell
  unloads, before every load (and before a save, unless it is kept through it: "Kept through a save"), and when the
  spawn is over.
- A dead copy is a corpse, and a corpse is never deleted while the session lasts in this world: where a living copy
  would go (9000 units behind, its cell unloading, before a save, the session ending) it is handed to this game as it
  lies, with what is on it (`Spawns::LeaveCorpse`, `corpsesLeft=`). From then on it is an ordinary corpse of this
  world: saved, unloaded and brought back with its cell, and cleaned up by the engine as its own are; the session
  forgets the spawn here. Only a death the session has counts (`SpawnBook::Theirs::LeavesCorpse`: its owner's game
  sent it, or the server took the one this game reported), and only once the kill has landed here; a death of this
  game alone may still be raised. Before, a corpse went as a living copy does and, being dead, was never placed
  again: a friend's enemy's corpse, with every weapon and piece of armor our player had not taken yet (a player's
  report of looted Brotherhood armor that disappeared), was gone from our game at our next save of any kind, as its
  cell unloaded, 9000 units behind us, and at the session's end. Three cases still delete it: a load (the old world
  goes, and the loaded save holds the corpses handed over before it was written), a plugin NPC our game lacked
  whose own reference has loaded here now (its copy would lie beside it), and a corpse that a quest's alias still
  holds as the actor the quest makes (a friend's run this game follows, its alias forced onto the copy: handed
  over, it would be this game's own actor of the run, which a followed run disables or removes, and a save holding
  it would not be the hollow run a followed run's save has to be; `corpsesHeld=`). What is taken from a corpse after it was
  handed over is no longer told to the session (it is no copy any more): the shared loot left on it can then be
  taken in both games.
- Either game shares: a joiner's random encounter reaches the host as the host's reaches the joiner (nothing in the
  scan, the base pick or the placing looks at the race, the keywords or who hosts). When a friend does not see one,
  the log says why: our side logs a hostile or fighting runtime NPC it cannot report (`Spawns: ... is hostile to our
  player or fighting, but not shared`, with its race, its base and the templates the pick found none of) and counts it
  (`net status`, `spawns: ... notShared=`); the other side logs a spawn it holds no copy of for a lasting reason (`has no
  copy here`: its base is a unique NPC, placing failed, its owner's stand-in not heard or far) and counts them
  (`unplaced=base/far/owner`).
- A plugin's NPC our game has no reference of goes the same way (`Spawns::Absent`, `SpawnBook::AbsentBase`): a reference
  its plugin stores as temporary is in a game only while its cell is loaded there, and a quest can take one far from its
  cell. The random encounter RETravelKMK04 moves its Mr Gutsy (REMisterGutsy01REF, 0002F61D, a temporary reference in
  the interior REHoldingCell) onto the road beside its player; that player's game claims and runs it as any plugin NPC,
  but a friend's game beside them has no such reference (its holding cell is not loaded there), so every state of it
  came to nothing: no Mr Gutsy and no fight (a Nexus report on 0.9.2). Now a state of a plugin NPC our game lacks books
  it as a friend's spawn under the reference's own id, placed from the NPC the session's roll of it was put together
  from (the roll's first whole template, else the NPC it was placed as; one that is not leveled has no roll and gets
  no copy, said once in the log), placed, mirrored, hurt and killed as a spawn's copy is (NpcSync's ids for it name our
  copy). Our hits on it ask no takeover (the server would hand us an NPC our game cannot run); they reach it as damage.
  The copy goes when nobody runs it or another game takes it (that game's states book it afresh), and when our game
  comes to have the reference (its cell loaded here: ours is mirrored as any). `net status`: `absent=` booked/no base.
- It is over when it dies, when its owner's game lets it go (unloaded) and when its owner leaves: the server
  forgets it and names nobody as its owner, which ends it in every game. Its death is believed from its owner
  and from a player fighting their copy of it (health reported, or a takeover claim, within 10 s), never kept
  with the session's dead, and killed in the owner's game too. Its hits on a stand-in count only from its
  owner's game.
- Power armor frames a game made at runtime (0xFF......, placed by a script, a quest or an encounter rather than a plugin)
  are shared the same way (`FrameShare::SharesMade`, `SpawnBook::Theirs::DecideFrame`): the owner's frame walk (NpcSync,
  every 2 s) finds its player's own (got into or out of in the session, or left last as it began) wherever its world
  still has them, and, in the host's game only, any standing loaded (a joiner's world makes its own frames, and its
  stranger's would stand beside the host's own), and reports each as a spawn whose base is the frame's furniture; its state
  goes as a pre-placed frame's does (once a second, at once when it moved). Never one somebody is in (the engine disables
  a worn frame; the wearer's stand-in shows it), nor a copy the session placed (a friend's stand-in's, parked or shared
  frame). One that stops being shared (worn, gone, a stranger's left in a cell since unloaded) is let go, which ends
  it everywhere; it is reported again, under the same id once the book's 10 s wait is over, where it stands next. At
  most 12 frames of a game's 32 spawns, its player's own first. The others place an empty copy of the frame (as the copy a
  stand-in gets into: each game's pieces are its own loot) wherever its owner is, while the spot is in the area their
  engine draws, as a friend's parked frame is: moved in place when the owner's game has it a unit or a hundredth of a
  turn off, placed again when it is 256 units off or in another place, gone out of sight, before saves and loads, and
  when it is over. A copy somebody there gets into is theirs from then on (neither moved nor deleted). None while a frame
  of our own of that base stands within 32 units of where the owner's game has theirs (`FrameFacts::oursThere`: two
  saves with a shared past hold the same frames), and one placed goes then. A joiner is sent
  the frames shared before it came, so a friend's suit parked before the session stands there too. Never a copy an older
  version's workshop sync left in the save (`FrameShare::Ghost`: the keyword the workshop copies carry; it is cleared
  instead, see Party's power armor). `net status`:
  `framesMade=` shared/standing/our player's own, `ghostsCleared=` (npcs), `frames: ours= reported= placed= moved= taken=
  oursThere=` (spawns).
- A friend may borrow a frame another game made and parked (`FrameLoans.cpp`; the rules in `FrameLoan.h`, game-free and
  tested; the server's side in `Server.cpp`). Their press of E on its copy asks the owner's game for it (`kBorrowFrame`;
  the server keeps one loan per frame and per borrower and relays the ask as `kLoanAsked`), which says yes while its
  `bLendPowerArmor` is on and the frame stands there, loaded, with nobody in it, and sends its pieces and one fusion core
  (`kLendFrame`, at most 16, each with its mods, condition and name). The borrower's game puts copies of them, each named
  as the owner's, into its copy (held as it is while lent: `SpawnBook::FrameFacts::lent`), and the next press gets
  their player in. While they wear it their status names it by its spawn id and every game hides its own reference
  of it (the frame hide); the owner's game neither shares it nor tells it parked. While lent, the owner's frame is never
  cleared as an older version's copy (`FrameShare::Ghost`) and stands for no friend's frame at its spot
  (`FrameShare::StandsFor`), and the borrower's copy is kept whatever of their own stands where the owner's game has it
  (no `oursThere` while lent). As they get out (2 s settled, and out of power armor) the copies are gathered from the
  frame and the player and removed (one whose name did not hold is taken from the frame by its base, never a core of the
  player's own; each not found by its name is logged with what the frame and the player hold of its base), what else of the player's own the
  frame holds goes back to them (their own pieces, put on from the Pip-Boy; their cores never reach it, see below),
  their copy goes (found by its handle or, the engine having made it anew with its cell, by its id; one not found is put
  back under the save guard by its id and forgotten), and `kReturnFrame` says where it stands and each piece's condition:
  the owner's game wears its pieces down to that (never up), keeps a piece the borrower's game did not find as it is
  (a "not found" is only a find that failed, never word that the borrower kept it: taken out on it, every worn kit was
  lost at its return), and moves its frame there once the spot is in sight (`NpcSync::MoveOwnFrame`; the server keeps the
  spot within 1024 units of the borrower's last state, or it is that state). What came back waits for as long as the
  frame has no inventory here or the owner's player is in it. Every change to an inventory goes through `OwnGear`
  (`kLoan`), and Drops never gives a lent copy away. The core is a fusion core by its id, the ordinary one (00075FE4) or the no-steal one (001BBFCA) that a frame found in the world holds, each lent and given back as its own base and never turned into the other, and never other ammunition
  stored in the frame. A copy of a friend's frame holds no core until its kit is lent, and the game's own "put a fusion core in" on activating one moves one of our player's own into it (a rig run: at the first E, before any loan; the lend then emptied the copy and the core went with it, one every ask). So as our player activates such a copy their own cores are read, each stack with its charge (the activate event, `FrameLoans::OnPlayerActivated`), and what is gone from them a moment later and stands in the copy (`FrameLoan::CoresMoved`, never more than the copy holds, never a named core: the owner's lent core is named) goes back to them at its charge (`CoresToGiveBack`), tried every frame for 3 s and again just before a lend empties the copy; a core in the copy that no activate put there is never given to them, and one left as the lend empties it is reported in the log. The log carries one line for each ask, lend, entry and exit (the cores of our player and of the copy, with the power armor battery value) and, with the dev channel only, every core our own code moves with its file and line. A frame not got into within 60 s, or before a save, goes back unworn; an offer the server never
  confirms is the owner's again after 15 s, and a confirmation that comes later is taken up all the same (the kit as the
  server kept it, each piece found again by base and condition). A loan ends without a return when
  either player leaves, the spawn ends, or the borrower loads a save (`kFrameReturned` with `ended`; an ask not yet
  answered ends the same way, so the owner's game forgets it): the frame stays where it stood, and a borrower still in
  it keeps it until they get out: the copy is theirs while they wear it (all the way in, only the engine's worn frame
  names it, `FriendFrame::Ours`), never buried from under them as its owner's game shares it again or the session ends,
  and it goes with the copies once they are out. That wear is for an owner who is gone: while the owner is in the
  session (their game loaded or let the frame go, or a link failed and the borrower or the owner is back), their frame
  stands again and they may use it, so the borrower's game sends its player out (again every 3 s until they are, no copy
  of a friend's frame kept near them meanwhile) and tells them the loan is over; only a borrower whose owner is gone as
  the end comes is told the owner left (`FrameLoan::SendsOut`, `SaysOwnerLeft`; the TLA+ model's fix `sendout`). A save made in a borrowed frame keeps it and notes it in the co-save's `LOAN` record;
  loaded again, the player is sent out (again until they are), the copies go, and their own pieces and cores in the
  frame go back to them. A send-out (Papyrus `SwitchToPowerArmor(None)`) only begins the engine's exit, which the
  player's own update carries on; one left half done, or never begun, leaves the player in the suit, and their hold of E
  does nothing either (a 3-player session on 0.29.10: eight send-outs and a hold of E over 21 s). Still in 20 s after the
  first send-out (`SEND_OUT_LIMIT`), the borrower's game runs the engine's own exit steps to their end at once, as it does
  for a friend's NPC getting out of a copy (`FrameLoan::ForcesOut`, `Equipment::ForceOutOfPowerArmor`: no exit
  animation, set down where they stand, never over an anim graph preload still loading, never on a body), every 5 s,
  three times at most; the send-outs stop as the first is due, so none lands on it and none keeps the power armor state
  from settling (`FrameLoan::SendsAgain`). It waits while anything else has the player: seated in
  other furniture than the frame (a vertibird ride in the suit, where the vanilla exit refuses: forced there, the frame
  would be put at them in the air and they set down in the seat out of it), off the ground, any menu up (dialogue, VATS,
  a terminal, a lock, waiting, sleeping, a message box, the inventory ones) or a loading screen, or the power armor
  state changed in the last 3 s (an exit going on by itself); a try put off so is no try (`FrameLoan::ClearToForce`).
  Still in after the three, or 60 s after the first send-out however many ran (`TELL_STUCK_AFTER`: a state that never
  settles runs none), the player is told so once nothing else has them: after a loan ended, to save and load (`party.frame_stuck`: the clean-up
  after the load sends them out); in the clean-up after a load, to load a save made before they borrowed it
  (`party.frame_stuck_save`: loading the same save again comes back round). Each try logs the player's power armor state, the exit's preload, what is drawn within
  256 units of them and which input layers have Activate off. The engine disables every worn frame and drops its 3D
  (`disabled=true 3d=false` in those lines is the frame being worn, not a cause), and the frame gate (`KeptOutHere`,
  Equipment's furniture hook) is only on the way in: E held to get out activates no furniture and passes no gate of
  ours. The owner's game holds a frame it lends persistent from the offer until the loan is over
  (`FrameLoan::ChooseHold`, `Equipment::HoldFrame`: a promotion with the frame's own base as its owner, which the
  engine's own promotion of a worn frame, owned by the power armor race, never meets). A frame made at runtime is not
  persistent, and the engine frees it with its cell: as the lender walked or travelled away with the borrower beside
  them, the frame walk found it no more, its spawn was let go and the server ended the loan, and the borrower was sent
  out (the TLA+ model's finding 3, fix `keeplent`). Held, it stays in memory (its 3D unloaded) and shared wherever the
  lender goes; it is let go once the loan is over, no move or put-back waits for it, and its 3D is in again, so it
  unloads with its cell as before. A load forgets what is held without letting go (that world is gone); a save made while
  one is lent keeps that frame persistent in the save, which is harmless (it stays in memory, as a frame once worn does,
  and the next time that frame is lent and given back it is let go of). An offer forgotten after 15 s stays held two
  minutes more (`FrameLoan::HOLD_AFTER_OFFER`), as the server may grant it late while the lender walks away (the model's
  finding 4). Since the owner keeps every piece, a lent copy the borrower of a worn loan had put somewhere (a
  chest, a workbench, a vendor, the floor), on neither them nor the frame as the loan ended (by name, or from the frame
  by base and mods), is forfeit, one forfeit for each copy left behind, whether the loan ended with a return, without
  one, or with the clean-up after loading a save made in the frame (`FrameLoan::MAX_FORFEITS`: at most 64, the oldest
  dropped, kept with the save in the `LOAN` record, version 2; version 1 records are read with none). Drops and Gifts
  refuse it as any lent copy, and once the borrower has it on them again (taken back out, bought back) one item of its
  base and very name is removed for each forfeit, which is then spent (the same frame lent again names its copies the
  same, so never more of a name is taken than copies of it were left behind), at most once a second, only with no loan
  under way, the player alive, seated in nothing and out of power armor for 2 s, no inventory menu or loading screen
  up, and one log line for each piece removed. The by-base taking at a loan's end reads the frame alone and the forfeit
  sweep the player alone, by name, so the two never act on one piece. A reload on either side after a return is not
  re-settled: the owner loading a save made before the return has their frame as it was lent (any wear the return
  brought is undone), and the borrower's forfeits are those of the save they load. Both are the ordinary "an old save
  undoes a trade" of any move of items between worlds; Drops and Gifts re-settle from a record of each world's, and a
  loan keeps none on the owner's side. Not yet: a loan does not carry over a load, a piece no other game can name (one
  with a runtime mod) is not lent, and a forfeited piece left in a container for good, sold and not bought back, left on
  the floor, or put on a frame of the borrower's own is not caught (only what the borrower carries is looked at), nor
  one whose name did not hold (the sweep knows it by its name).
- *A quest alias's creatures (src/game/QuestActors.h, protocol 61).* A quest whose alias creates its creature at runtime
  creates one in every game that runs the quest: Gun Run (DN083_Barney) creates Salem's three mirelurks (its aliases 26,
  38 and 41, of the unique DN083_StartMirelurk). Each game's is its own runtime NPC, so a friend's was shared as a spawn
  of an NPC our game never made: no copy (its base is unique), and ours stood beside it idle, never hurt by what the
  friend shot, its quest never told of its death (stage 10 waits for all three). Now the game that shares one first
  (hostile or fighting, as any spawn: stage 5 takes them out of their intro faction) names its quest and alias with it,
  and a friend's game pairs its own creature from that alias with the spawn instead of placing a copy: `Theirs::Placed`
  books it as our copy, so NpcSync mirrors it from its owner's states, the owner's roll and factions are made its, a hit
  on it is a copy's (answered by the owner), and its death there kills ours (our alias's OnDeath counts it, so stage 10
  is reached in each game). It is never deleted, never tracked as a placed copy and never kept out of a save: before a
  save or a load, at the session's end, when our player leaves it past KEEP_RANGE, when it unloads, and when the
  owner's game lets a living one go (they left), it is only unpaired (its mirror dropped, its AI its own again), and
  ours then shares it itself if it is hostile. Unpairing also puts back the roll, level and factions NpcSync made ours
  from the owner's (read as ours was paired, made so again with Rolls::Apply: `restored=`), so a save keeps our game's
  own. Paired only while the spawn is alive, our player within PLACE_RANGE of it, ours alive, loaded and within
  PAIR_RANGE (4096) of theirs, and nobody's yet (granted to us, a puppet or a copy); while ours is in the alias, switched
  on, but not to be paired, no copy is placed beside it. One still switched off here holds nothing back: a copy of theirs
  is placed as for any spawn, and goes once ours is switched on and pairs (a quest's script can switch each game's own on
  as that game's player comes, so a friend whose game had not yet saw none of the owner's raiders). One the rules don't
  pair here (a calm NPC of a story's quest) leaves their spawn as any other's. While our player hasn't started the quest, a friend's creature gets no copy
  here (its base is unique: BaseOk), as before. Our game does not report a creature whose alias a friend's live spawn
  names (`twinsHeld=`), and the server refuses such a report from another game (naming nobody, logged). Guarded so no
  story is touched: only a quest this session shares (`QuestSync::SharesHere`: a side quest, or with the host's
  `sQuests = safe` a SAFE or SILENT one: its stages go between the games, so its creatures' deaths must too; Gun Run
  was the first, the SAFE misc quests and SILENT's objective-less ones such as DN119Fight and DN045 follow), and of
  those only one that is running here and runs once or starts with the game (kRunOnce or kStartsEnabled: never started
  twice, as a second run's alias would be the first's on the wire), is of type none, misc or side (a story's or a
  faction's creatures stay each game's own even with a shared story), no radiant and not PER_GAME;
  only an alias filled by "create reference"; and only a creature (its race lacks "allow PC dialogue": set on
  HumanRace, GhoulRace and DogmeatRace, clear on MirelurkRace), so Gun Run's Barney (alias 25), whose scenes are each
  game's, stays each game's own. A vertibird (VertibirdRace, also without "allow PC dialogue") is never paired either:
  the player sits in it, and pairing would mirror it to the owner's bird while its own flight scene still moves it, so
  a seated player could be dropped. Gun Run's stages are shared only with the host's `sQuests = safe` (DN083_Barney is
  in QuestFilter SAFE), so with `sQuests = story` its mirelurks are each game's own again. `net status`: spawns questActors: paired= pairs= unpairs= keyed= twinsHeld= restored=.
  *Enemies, of any quest's line and any race, and aliases that hold another quest's (0.21.1).* An NPC a created alias
  holds that is hostile to our player (as its game has it: `Actor::GetHostileToActor`, read on one switched on, alive and
  loaded) is paired whatever the quest's type and whatever its race: the type rule and the creature rule are for calm
  ones. And an external alias (fill type 5: it holds what another quest's alias holds; its `fillData` names that quest by
  address, checked against the game's quests before it is read, and that alias's ID) is judged by the alias its chain
  ends at (`QuestActors::KeyFill`, up to `EXTERNAL_HOPS`): one that ends at a created alias keys the NPC with the external
  alias's own quest. When Freedom Calls (Min00, a Minutemen quest, type 4, shared as a story) holds the raiders that come
  at the players in Concord's street in its aliases 17 and 19 to 22 (RaiderBoss, RaiderLookout, WaveRaider01 to 03), each
  an external alias of DN092 (The Museum of Freedom, a misc quest the session does not share: silent), whose aliases 16,
  26, 10, 13 and 14 create them, humans; each game's script switches its own on as its player comes down from the
  museum's roof. Left each game's own (DN092 not shared, Min00's aliases not created ones), both games shared theirs as
  plain spawns, each placed a copy of the friend's once the two had moved apart (`NPC_SAME_SPOT` withholds one only while
  ours stands on its spot), so each game had two raiders for each alias, and a friend's shots hurt only the raider their
  own game made: the host's raider of the alias never lost a point, the friend's quest counted kills of the friend's own
  (a Nexus report on 0.21.0, "my friend's shots just don't register"; the rig's `tools/rig/repro/quest-created-raiders.sh`,
  YES both ways on 0.21.0). Keyed with Min00's alias and paired, the alias's raider is one NPC in the session, hurt by
  both players' hits and dying in both games, so both runs of the quest count it. An enemy's scenes are its fight, which
  the game that runs it plays, as for any placed enemy of a story (Kellogg, the museum's own raiders); a calm NPC of a
  story's or a faction's quest (a giver, a companion to be) and a human of any quest that is no enemy stay each game's
  own, as before. The guards of the quest the key names hold for an enemy too (shared, running, run once or started with
  the game, the game's own files, no radiant, not PER_GAME), and a vertibird is never paired. No new wire: the spawn names
  its alias as Gun Run's do, and a game of an older build pairs nothing of a story's quest, so it places a copy of the
  spawn or withholds one as for any other (each game's own then, as before).
  *Only an alias that holds one reference (0.21.1).* A reference collection alias (`BGSRefCollectionAlias`, QType
  "RefColl") is made from `BGSRefAlias`, so a collection that creates its members reads as a created alias too, and the
  0.21.1 rcs keyed its hostile members with the collection's alias: every member named the same alias, the friend's game
  held all of its own back as twins of the first game's (`twinsHeld=`), and nothing paired them (`CandidateFor` reads one
  reference from one alias). The second game's members were shared with nobody: its player alone saw and could hurt
  them, and only its own run counted their deaths. Hit: Special Delivery (MS09Mission01's RaiderReinforcements), Boston
  After Dark (RRM01's RVRaiders and RaidersEnRoute) and the Constitution (MS11's GenericMerc and GenericScavenger), human
  enemies keyed since the enemy rule; and Far Harbor's Walk in the Park (DLC03MQ02's mirelurk waves Wave01 and Wave02),
  creatures keyed since quest creatures were first paired (protocol 61). 0.21.1 keyed no collection's members
  (`QuestActors::AliasFill`): shared as plain spawns, as in 0.21.0, each game had its own and copies of the friend's,
  doubled but seen and hit by both players.
- *Twins: every enemy a quest makes in each game, paired (src/game/QuestActors.h, 0.21.2, no new wire).* Each game runs a
  quest's scripts itself, so an enemy the quest makes is made in each game: by a created alias, by a collection that
  creates its members, by a script that places it (PlaceActorAtMe) and forces it into an alias or a collection, or by a
  script that places it into no alias at all. Each is ONE enemy in the session: our game's own is the twin of a friend's
  spawn and is paired with it (`theirs.Placed`, NpcSync mirrors theirs onto ours) rather than shared beside it. A key
  twin: their spawn names an alias that keys our NPC (`QuestActors::KeyTwin`), matched by how the alias was filled
  (`QuestActors::MatchOf`): a created single alias by the alias alone, as before; a created collection by the same NPC
  (`SpawnBook::StandsFor`), or one of its race when none of the same NPC is left (each game rolls each member on its own:
  on the rig, Special Delivery's third raider found none of its NPC to pair with), standing within `PAIR_RANGE`, the same NPC
  first, then the nearest, one to one; an alias filled with an NPC made
  elsewhere also by the spot their game shared theirs at, within `SPOT_TWIN` (512) of where our game first saw ours
  (`firstSeen`). A spot twin (`QuestActors::SpotTwin`): their spawn names no alias that keys anything here, ours is an
  enemy no other system runs (no random encounter's, radiant's, PER_GAME quest's or settlement attack's alias holds it),
  the same NPC, shared within `SPOT_TWIN` of where ours first stood, and standing within `PAIR_RANGE` of theirs. An
  enemy's quest need not be one the session shares (`sQuests = story`, `sStory = own`): pairing shares the fight, never a
  stage; any alias fill keys an enemy (the quest's other guards hold: running, once, official, no radiant, not
  PER_GAME). The key is read afresh at every scan while our NPC is not shared, and is the lowest (quest, alias) that keys
  it (`QuestActors::Canonical`), so both games name the same one. Before it is shared (`QuestActors::ReportAs`): a
  friend's live, unpaired twin holds ours back (`twinsHeld=`) to pair with it; else keyed, unless a friend's spawn names
  the key already (the server would refuse it: plain, `keyTakenPlain=`). Both shared already (one turned hostile after it
  was shared plain, two keys keyed apart, a script's raider placed in both games at once): the lower ranked lets go of
  its own (`QuestActors::Yields`: plain below keyed, then the higher player id; `yields=`), waits up to 10 s for the
  release, and pairs. Both games read the same ranks off the wire, so exactly one lets go. A game of an older build never
  lets go: at worst both are shown, as in 0.21.1. `net status`: spawns questActors gains `spotPairs= yields=
  keyTakenPlain=`. Rig: `tools/rig/repro/quest-collection-raiders.sh` (Special Delivery's reinforcements: doubled on
  0.21.1, paired with the fix, a hit either way reaching the other game) and `tools/rig/repro/script-placed-raiders.sh
  [after|together]` (a raider placed at one marker in each game, in turn or at once).
- *Random encounters shared calm (src/game/Encounters.h, protocol 63).* The game that rolled a random encounter owns it,
  and its actors are shared as spawns from the moment they stand, calm or not: a man held at gunpoint and called a
  synth (RESceneLC01, whose accusor only aims), travellers, a trader, a settler asking for help. Up to 0.13.2 a
  runtime NPC was shared only once in combat or hostile to its player, so a calm scene stood in one game alone (a
  Nexus report on 0.13.2). An encounter is a misc quest (type 6) that the story manager starts (a story manager quest
  node lists it, `BGSStoryManagerQuestNode::children`, read once: `Spawns::StoryStarts`; when no node could be read,
  the quest's event instead, `TESQuest::eventID`: the record's ENAM, a word such as the triggers' `SCPT`, which the
  running game holds as the event's index among the story manager's registered events, all ones for none:
  `Encounters::IsStoryEvent`) and whose editor id, after an add-on's `DLCnn`/`DLCnn_` prefix, is `RE`
  and a capital or an underscore (`RESceneLC01`, `RETravelKMK01`, `DLC03RESceneKMK01`; not `ReconScopeQuest`, nor
  `REParent` and the checkpoint bookkeeping, which are of other types, nor `REFactionShared` and the treasure hunts'
  reward quests, misc but started by no event): Fallout4.esm has 236 RE-named quests, 207 of them encounters, every
  actor of theirs created by an alias of the quest as it starts (780 created NPC bases, 13 of them unique), so one of
  our runtime NPCs whose alias array holds a "create reference" alias of a running encounter quest is ours to share
  (`Spawns::EncounterOf`; an alias that found an NPC of ours rather than making it, a settler, names nothing).
  The spawn names the encounter quest and the alias with its kind (`Protocol::SpawnKind::kEncounter`), which the
  server tells from a paired quest actor's (`kQuestActor`, protocol 61): an encounter quest is repeatable and every
  game's run of it is its own, so two games running `RETravelKMK01` at two ends of the map both share theirs, and
  the twin refusal is for quest actors alone. A friend's encounter spawn gets a copy as any spawn does, placed,
  mirrored (position, heading, gait, weapon drawn and aim pitch, gear, health), shot and killed with it (the accused
  killed by the quest's script dies in the owner's game, the death is the session's); its base may be a unique NPC
  (the named characters encounters create exist here only through our own run of that encounter), and it is never
  paired as a quest actor. Its lines travel too: Conversations reports a line of an NPC our game shares as a spawn
  under its spawn id (`Line::speaker`, `IsActorRef`), and the hearers resolve it to their copy (`Spawns::LocalOf`)
  and play the recording there as for any NPC a friend runs; the recording is found by the line's info id and its
  plugin even when the engine has no form for the info here (a quest's dialogue is in memory as that quest needs it:
  RESceneLC01's accusor came as text alone on the rig, his files in the archives all the while); a line that comes
  before the copy of its speaker stands with its 3D is held for it, up to 2 s (`LineHold`, game-free and tested: a copy
  just placed has a cell before its 3D, and the accusation's first line, let go as the copy was placed, ended silently
  on the rig); a creature's line (a race the player can't talk to)
  is shared only when the speaker's own game has its recording (`LineShare`, game-free and tested): a growl names a
  sound descriptor and no voice file, an eyebot's broadcast or Liberty Prime's line is recorded and goes. Each game rolls encounters for its own player (the
  `RETrigger*` references send a story event as the player enters them; `REScript` stops the quest itself on
  `REParent`'s cleanup once the player is far, which deletes its created actors), so two players crossing one trigger
  together usually roll two different encounters at the same markers, sometimes the same one. So where a friend's
  encounter already runs, ours is stopped (`stopquest`, the quest's own stop, as RadiantSync stops a radiant), its
  actors are removed (`Spawns::RemoveActor`: every one the quest's created aliases hold, loaded or not, and every
  loaded one whose alias array names the quest, alive or dead, disabled and
  deleted as our copies go and never offered; the quest's own stop deletes them only as `REScript`'s cleanup runs with
  the player far, and stopped at the spot it left a travelling group's dogs alive and a corpse standing, which were
  then shared as a fight's spawns beside the encounter that had won) and our copies of theirs are placed: one
  encounter per spot (`Encounters::Book`, game-free and tested). Who was first
  is the server's order: every spawn message that arrives (a friend's `kSpawned`, our own grant in `kActorOwners`)
  is numbered as it comes, the same order in every game since the server sends them in the order it took them. A
  friend's live encounter spawn whose spot (where it stood as it was shared), or the place it stands now, is within
  `COLLIDE_RANGE` (3000 units) of
  where one of our run's actors first stood, of a run that started within `STOP_WINDOW` (20 s, from its first actor
  seen in the scan), whose number is below our run's first grant (or our run has none yet), means theirs was first:
  ours is booked for a stop as its actor is seen, before it is offered, and stopped from Spawns' frame, outside the
  actor scan; both games decide alike, so exactly one stops (only the later run ever gives way, whatever each game
  sees of the other's positions). A friend's spawn counts only `RIVAL_SETTLE` (1 s) after it came, so a release already
  on its way (their save loaded, or they stopped that run) lands first. A friend's run that is itself later than another
  friend's run near it (three triggers in a chain: `Book::Kept` takes the friends' runs in the server's order, each kept
  unless an earlier kept run collides with it) is to give way in its own game, so ours waits `CHAIN_WAIT` (5 s) on it
  before it counts; without the wait the third run gave way to the second, which then gave way to the first, and nothing
  was left at the third trigger. The welcome lists the spawns the server holds in the order it granted them, so a joiner
  numbers them as everyone else did. An encounter's spot is its markers, and a friend's also holds where its actors walk
  to: a travelling merchant two cells on still holds the trigger he was rolled at, and the road he is on, so a second
  merchant is not rolled beside him. Never while our player is in a
  conversation or a scene, nor before the world's runs are settled (`Encounters::Holds`, from `Spawns::PlayerInTalk`:
  a stop removes every actor of the run, the speaker among them, whichever the scan is looking at; ours is judged
  again once they are done, and the time talking is not counted by the window, up to `TALK_LIMIT`, 2 minutes a run:
  `Book::Talking`). Past the window ours stays (its player is in it), except beside an earlier run of the same
  encounter: a friend's run of the same encounter quest at our trigger (one of its spawns, live or dead, shared within
  `SAME_SPOT`, 1000 units, of our run's trigger or a marker its aliases hold: `Book::OursMarked`, the same references in
  every game's run there; a dead one only within `COLLIDE_RANGE` of a live one, as an ended run's dead stay on the
  book; where the actors stand says nothing, two groups come from opposite sides; a run whose trigger
  can't be read is judged by where its actors first stood), or
  of a named character's anywhere in the place, is given way to whatever our window, settled or hurt, since each game
  would otherwise withhold the other's copies (`OwnMadeNpcAt`, and `BaseOk` for a named character) and each player see
  only their own NPCs (specs/tla EncounterRuns findings 2, 4, 7, 9, 10 and 11). The encounter quests already running on the session's first in-world
  frame, or the first after a load, are settled, never stopped (`Spawns::SettleRunning` lists them from the data
  handler, `Book::Settle`; every run seen after is fresh): they began before the book could know when, and a
  long-running encounter is not stopped partway for a friend's that came to stand beside it. A link failure is no
  load: the book keeps its runs through it (`Book::LeftSession`: their starts, settled and hurt as they were; their
  grants go, as the server lets our spawns go), and back within `AWAY_LIMIT` (2 minutes) nothing is settled: a run met
  then is fresh, and every run's window counts only the time in contact (`Book::Contact`: up to 2 s past the last
  packet heard, one a second in a session; a dead link is noticed only after 20 s, as long as the longest window). What a
  run had left as contact was lost goes on once `REJOIN_HOLD` is over: 5 s, in which no run gives way while a friend's
  release of a run that gave way to ours lands, and which ends only once a packet is heard past it. A window that ran
  out in contact stays out (the run stood, and may have been shared as standing). A held run still counts as one that may give way, so a friend's shared run of it waits meanwhile. The
  hits on our player by our encounter actors are taken as they come, out of a session too. Another server, or leaving
  the session (`Session::SwitchServer`), is no rejoin: the next session's world is met as at a session's start. A run rolled just before the failure, or while out, used to be settled on the rejoin and stay beside the
  friend's run that had lost ours as its rival (the rig, 2026-12-04; specs/tla EncounterRuns finding 3). A run kept through
  the failure, or met running as we come back, is judged once a second by the book's record of it too (`Book::Rejoined`,
  from `Spawns::CheckRuns`), not only as the scan looks at one of its living actors: one whose actors had all died before
  the failure offered nothing afresh, nothing of it was granted in the new session, and it stood beside the friend's run of
  the same encounter rolled at its spot while we were out (the rig, 2026-12-05); it gives way to that run now, its corpses
  kept, and `net status` counts it (`rejoinStops=`). A run is kept until its
  quest stops running here (checked once a second, `OursOver`), not for a time, and its actors still standing and
  shared are then shared on plain: reported again under their ids with no quest, which the server takes and sends
  again to the others (`kSpawned`), whose copies stay as they are (`Theirs::Rekind`); so no game counts an encounter
  as running at their spot (a radstag of an ended encounter once made a friend's game stop five new runs near it). A
  stopped quest is left alone for `STOPPED_FOR` (60 s) while the engine winds it down; its actors seen meanwhile are
  not offered, and removed while the quest does not run (running again, it is a fresh roll, whose actors are its
  own). A receiver takes a friend's word for the kind only when the quest named is an encounter in its own files
  (`kindsVetoed=`; else the spawn is plain here: the twin rule and the unique bases as for any), and a named character's
  copy is withheld while our own game runs that encounter. Calm actors take at most `MAX_CALM` (16) of our 32 spawns, so
  a fight's raiders are never refused for a crowd of bystanders (`calmHeld=`; one that turns hostile or joins a fight
  goes as any fight's spawn); our companion is never one. The server relays a spawn's line from the game that shares it
  alone. `net status`: `encounters: runs= shared= calm= calmHeld= received= stopped= removed= over= sharedOn= theirsOver=
  kindsVetoed= hurt= followRemoved=`.
- *Fight encounters (src/game/Encounters.h, EncounterRunBook.h, EncounterRuns.h).* Every encounter, a fight's
  as much as a scene's, is one run per trigger as above; a fight differs in two ways. A run one of whose actors is seen
  fighting or hostile to its player gives way only within `FIGHT_STOP_WINDOW` (10 s, not 20): a fight is under way at
  once, and raiders vanishing from a player's sights twenty seconds in is worse than two fights side by side. And a run
  one of whose actors has hit its player is never stopped (`Book::OursHurt`, from WorldSync's hit watch through
  `Spawns::OnPlayerHitBy`, drained on Spawns' frame): that player is in the fight, so a friend's encounter beside it
  runs too, unless it is the same encounter at the same spot: then ours gives way and the friend's raiders are placed
  where ours stood, rather than each player fighting a group the other can't see. The encounters with an objective (`Encounters::SharesRun`: the 16 checkpoints under attack, RECheckpoint01
  to 16, "help the defenders"; the treasure hunts, RETreasureHuntSC01 to 06, a corpse with a note; RESceneKMK01 and 02;
  the add-ons' like them) are also shared by their run, as a radiant is (RadiantSync, the same messages: the server
  relays `kReportRadiantStart` and `kReportRadiantStage` as it does a radiant's, keeping nothing; a game without this
  ignores them, since RadiantSync takes only the radiants it shares). Our run is sent once it stands
  (`Book::Stands`: settled, hurt, or past its window; a run with no live actor, a treasure hunt, by its time running,
  `Encounters::RunStands`) and every live, enabled actor of it is shared, loaded or not (so the fills name spawn ids,
  not actors the friend's game would make for itself; after our load none is until it is seen again): its fills as the
  friends' games name them (`RadiantSync::FillsHere`: a plugin's reference as it is, our NPC by its spawn id) and its
  stages done. It is sent again to a game that joins or reloads on the first poll that holds the same (`TakeResend`).
  A friend's game keeps it waiting (`RunBook`, game-free and tested) until its player comes near: a run that names the
  owner's actors only once a copy of one of them is placed (the owner's actors stand there, or nobody's would: its
  own are removed); one that names none, a treasure hunt, also by a reference it names within `COLLIDE_RANGE`. It then
  starts the same quest with those aliases forced (`RadiantSync::StartWithEvent`: the trigger, the places, its copies
  of the owner's attackers; a copy not placed yet is waited for `FILL_WAIT`, 5 s, then left to the game) and follows
  it: the owner's stages are set (`QuestSync::ApplyRadiant`), each stage done in either game goes to the other under
  the run once (the stages its own start set are taken as done, never sent back: the owner's game could take another
  branch of the quest from one), and its own actors of the quest (an alias the owner left unshared: a reinforcement
  still disabled there) are removed as they come (`followRemoved=`). A stage is set only while the quest runs: one
  that comes after it stopped never starts it again without its trigger (EncounterRuns and QuestSync both refuse,
  `lateStages=`). Its aliases that name the owner's actors are forced again (`ReferenceAlias.ForceRefTo`) onto a copy
  placed anew, once per copy (`refilled=`): a load deletes every copy (none is ever saved), and so does a save for one it
  cannot keep in the world, and places them again as new references, and so does our player coming back after theirs were let go. The owner's quest that stops sends its last
  stages (a final or clean-up stage that stops it within the poll, read after the stop) and then `RUN_OVER` (stage
  65535, no quest's) under the run: the friend's quest still running `RUN_END_WAIT` (5 s) later is stopped
  (`endedHere=`), or later still while one of those last stages waits in the quest queue (a combat hold), up to
  `RUN_END_LIMIT` (60 s), so a clean-up stage is set the quest's own way first; so is it when the owner leaves, and when
  the owner's game loads a save (its load clears its book without an end for its runs; what its loaded world runs is
  announced anew), and when our session ends (our copies of their actors go with it). A friend's run that stops in its
  game passes nothing on: the owner's goes on. It is dropped if the owner's game no longer shares a live actor of it, if
  its player never comes near in `LISTEN_FOR` (5 min), or if its own game runs that quest as its own (unless its own run
  is giving way: it waits for the stop; or is hollow, every actor its start created gone, as a save's of a run it
  followed: stopped for theirs once near, `hollowStopped=`, and never shared as ours); a run is followed once. A hollow
  run that nobody shares (the save loaded alone, or the owner's run over since) is stopped once it has run so for
  `HOLLOW_WAIT` (5 min) with no friend's run of the quest heard, in a session or out of one (`hollowEnded=`): nobody's
  actors will stand for it. Each force is read back `FORCE_READ_BACK` (2 s) after the VM took it
  (`RadiantSync::RefillAliases`, `Encounters::ReadBack`): the call runs a frame or so later, or to no effect (the rig,
  radiant-rr: the alias kept the friend's own removed courser after a force the VM took). An alias the VM would not
  force (`refillsFailed=`), one read back holding something else, and one that held the copy and holds another
  reference since (the quest's own script) are asked again (`refillsRetried=`, a WARN naming what it holds),
  `MAX_FORCE_TRIES` (3) asks in all for one copy, then given up on with a WARN (`refillsGivenUp=`); one read back
  holding it after more than one ask is logged (`refillsHeld=`), and `forceCalls=` counts the ForceRefTo calls the VM
  ran and cancelled. An alias emptied since it held the copy (a Clear: its target dead) is left so. Under the session's radiant sharing (`RadiantSync::Enabled`).
  `net status`: `encounterRuns: ours= waiting= following= shared= heard= started= followed= dropped= startsFailed=
  stagesSent= stagesSet= endedHere= hollowStopped= hollowEnded= refilled= refillsFailed= lateStages=`.
- *Radiants whose actors are made at runtime (src/game/RadiantRules.h `Entry::spawned`, RadiantSync).* The Railroad's
  Variable Removal, To the Mattresses, Lost Soul and A Clean Equation (RRR07 to RRR10) pick their place by conditions
  and make their courser, boss, captive or patrol there as the quest starts, so no game has another's: they were each
  player's own. They are shared by their run as the other radiants are (the same messages, the same forced start with
  the place, the same stages once each way, the same Railroad offer count, `OFFERS`), and their actors are the owner's
  as a followed encounter's are: the owner's fills name each by its spawn id once its game shares it (hostile and
  loaded as the owner comes to it; `RADIANT_UNSHARED_REF` before), and the run is sent again whenever its fills change
  (`resentFills=`), which a friend's game takes as a known run's (`Book::Answer::kTake`) and keeps as the run's fills.
  A friend's game starts the quest at once with the place (its own copy of the actor forced in only if placed already;
  otherwise its start makes its own actor for the alias), and from then on forces its copy of each of the owner's
  actors into that alias as the copy is placed (`ReferenceAlias.ForceRefTo`, the same `Encounters::RefillsOf` and
  retries as an encounter's run, `refilled=`), removing its own actor of the quest first (`Spawns::RemoveFollowedActor`)
  and any other it made for the quest as it loads (`Spawns::FollowedRadiantOf`, `followRemoved=`; only an actor the
  quest's own start made, never one its conditions filled an alias with, `followKept=`): the owner's courser is the
  one courser in both games, killed once, its death shared as any spawn's. A run sent again while its first send
  still waits its turn, or is being started, keeps the newest fills (`RadiantRules::Supersedes`) and its stages.
  A friend who goes alone finds nobody there until the owner's game has the actor loaded; the quest completes for
  both by the owner's stages either way. **Where the actor is made** (`RadiantRules::MADE_AT`, `PlacesOf`,
  `PlaceBook`; RadiantSync `AlignPlaces`): each of these quests makes its actor at a reference alias the game takes
  from the place's references (RRR07's courser at SynthBoss). That alias is forced to the owner's with the place
  where the friend's game has the owner's reference in memory as the run starts there; where it has not, the friend's
  game takes another reference of the same place and makes its own actor there (seen on the rig: the host's courser
  indoors, the friend's at a marker outdoors by the same location), so the friend's marker led to their own and a
  friend who followed it could stay farther from the owner's than a copy is placed from. For a followed run of a
  listed quest the friend's game now forces that alias onto the owner's reference once it has it in memory (its
  form: its cell need not be loaded; asked every `PLACE_ASK_EVERY`, `PLACE_ASKS` times, then left with one warning),
  and moves its own actor made at the other reference to the owner's. An actor is moved once for the job at most,
  and only one its player can't have met: the run is one this game's own start made in this play session
  (`PlaceBook::Started`; of a run followed from a save it is not known whom the player met, so nothing of it is
  moved), the actor was never loaded there since (`PlaceBook::Loaded`: it had 3D, or its cell was attached), its
  cell is not attached now, and the player is not near where it goes (`PlaceIsNear`; a player between cells counts
  as near). Its marker then leads to where the owner's actor stands, the copy is placed as its player comes near
  and takes the alias as before, its own going then. Only RRR07 is listed so far (one actor, made once, at one
  reference of the place). The other quests of the kind keep each game's actors where it made them until each is
  argued and seen on the rig: RRR08 makes seven at a boss alias the quest fills anew with each boss, RRR09 four and
  RRR10 six at one marker, MinRecruit08's boss alias may hold the place's own boss, BoSR03's squire and BoSR04's
  scribe are made as the job is taken (a player meets them there), InstR03NEW's three stand at a marker each, and
  InstR04 is RRR07's shape unseen. While the friend's game does not have the owner's reference in memory nothing is
  done but one log line (`placesWaiting=`):
  whether the game loads it with the place forced is not known. Not seen in a game. A run is followed until its
  quest stops here, its owner leaves or loads a
  save (their copies go with them, `unfollowed=`; the run stays shared, so the same run sent again when they are
  back, or from a save inside it, is followed again) or the session ends. A job that leaves hollow (an objective
  shown that points at nothing standing, and nothing standing in an alias its start created: its own actors were
  removed and the owner's copy is gone, which no save keeps either; `RadiantRules::HollowJob`, read off the quest's
  objectives and created aliases) is run again as this game's own once it has been so for `HOLLOW_JOB_WAIT` (5 min)
  with no friend's run of it followed, waiting or starting, in a session or out of one: the run is over here (the
  owner's later send of it is ignored, as a finished run's), the quest is stopped and started again, so its own
  start picks a place and makes its actors afresh and the giver offers it as a fresh job (`hollowRestarted=`; the
  player takes it again at HQ). A job on offer shows no objective and keeps its actors, and a job whose target was
  killed has that objective done, so neither is ever hollow. High Ground (RRR11) stays each player's own: its
  vertibird and crew are flown by a scene. `net status`: `radiants: ... followedActors= unfollowed= refilled=
  refillsFailed= refillsRetried= refillsHeld= refillsGivenUp= forceCalls=<ran>/<cancelled> resentFills= hollowRestarted=
  placesAsked= placesAligned= placesWaiting= placesGivenUp= placeActorsMoved=`.
- *The Institute's and the Brotherhood's (the same `Entry::spawned`).* Appropriation (InstR03NEW) makes its assault's
  defenders at its site's markers, Reclamation (InstR04) its synth at its dungeon's marker, Leading by Example (BoSR03)
  its squire and Learning Curve (BoSR04) its scribe at the airport as the job is taken. They are shared as the
  Railroad's above, with two more rules. A shared radiant's own actors are shared **calm too**, from the moment they
  stand once the job is given (`Spawns::OwnedRadiantOf`, `RadiantSync::SharesActors`: an objective shown; `radiantActors=`;
  `Spawns::Share` shares a runtime NPC otherwise only hostile or fighting), since a squire, a scribe or a restrained
  synth never fights, and a friend's copy of one is placed whatever its base (`RadiantSync::FollowsSpawn`, as an
  encounter's named character is), to be forced into the alias there. Appropriation's defenders stand at the site
  (enabled, as its enemies) from the moment the player joins the Institute, long before the giver hands the job out,
  so the gate matters there: an owner walking past the site shares nothing of a job nobody has; the squire, the scribe
  and the synth are disabled until their take anyway. The escort walks with its owner in every game: a copy is a
  puppet (its packages idle), so the quest's `FollowerFollow` on it does nothing, and no game makes a friend's copy
  its player's teammate. The escort is sent home (the squire's 45, the scribe's 65 disable it) by the owner reaching
  the Prydwen alone: a friend's game sets its own as its player does, but never reports it
  (`RadiantRules::OWNER_STAGES`, `Reports`), so a friend home first does not send the owner's escort away mid-job. That
  is all it does: the friend's own 45 or 65 disables what the friend's alias holds, its copy of the owner's escort, so
  the friend stops seeing it until the owner's own 45 or 65 comes; and the turn-ins (the squire's 50, the scribe's 70)
  go by the run as any stage, so a friend who turns the job in first completes and stops the owner's too, and the
  owner's escort, a temporary reference the quest made, goes with it mid-walk: either player's turn-in ends the job.
  The scribe's reading of the data is a story event (BoSR04_AO_Scribe) that fires where its AI runs, the owner's game;
  its stages only set Learning Curve's, which go by the run, so it is left alone. The item each job makes (the tech,
  the recall code) is each game's own, given and taken in each as the stages come; the synth is talked to by the owner
  (a copy can't be activated). Reclamation's 100 (the take), set in the friend's game too, restrains what its alias
  holds, the owner's synth's copy if it is forced by then, and nothing in the friend's game lifts that (the owner's
  conversation lifts it on the owner's): a puppet moves as the owner's game says anyway, so this should be cosmetic;
  the `radiant-inst` rig run watches for a frozen copy. A job on offer shows no objective, so the squire, the scribe
  and the synth, made disabled until the job is taken, never make one hollow. Leading by Example after its 30 (the
  dungeon cleared, the objective on the squire) and Learning Curve from its 30 (the scribe) can, when the owner goes:
  the squire's job is run again as the Railroad's are (its start-up stage is 5, and Kells offers it at its 5, the state
  his own line leaves it in); the scribe's is stopped and left to Quinlan, who offers it only while it isn't running
  (it has no start-up stage, and one started by hand would run with no stage, never offered or taken again:
  `RadiantRules::NOT_RESTARTED`, `Restarts`; the same when it was stopped for a friend's run that then didn't start).
  Appropriation is never hollow: no objective points at a defender (its 100 at the site and the item, its 200 at the
  giver). A friend left there without the owner finds the site empty (its own defenders went as they came, the owner's
  copies with the owner), but the item is in its container in each game (its 150 puts it there) and the job goes on by
  it, read off the quest's data, not seen in a game.
- *The Minutemen's (src/game/RadiantRules.h `Entry::spawned`, `Entry::attack`).* The synth boss job (MinRecruit08)
  makes its synth at its dungeon's boss as it starts: shared as the Railroad's above (the owner's synth in every game,
  forced into a friend's alias, the friend's own removed as it loads). It is started by Preston's story event, which
  can't start a quest that runs, so a hollow one is stopped and left to Preston (`NOT_RESTARTED`). Preston's
  "defend the settlement" jobs (MinRadiantOwned01, 04_BOS, 05, 08, 09ChangeLocOnly and 11) are attacks: their
  attackers are made at runtime, disabled, at the settlement's attack marker, and `WorkshopAttackScript.StartAttack`
  (their 130) enables them. One game's attackers are copies in its friends' games already (Spawns), so the attack is
  the **host's**: only the game that hosts the session shares its run (`RadiantRules::Begins`, `QuestSync::Frame`'s
  hosting flag; on a dedicated server none is shared, and a friend's own run stays the friend's, as every attack was
  before), and the host's game turns down a friend's (`Joins`). A friend's game sharing the host's run starts the quest
  with the settlement, takes its stages, and never starts its own attack: its 130 and its 300 (which rolls the
  settlement's damage, `CheckResolveAttack`, when the attackers aren't dead and the settlement isn't loaded) are never
  taken (`UNTAKEN`), and its own `TryToStartAttack` (from its attack timer, started as its player arrives, and from its
  120, the defences built, which comes from the host) is held: `RadiantSync::HoldAttacks` keeps the script's
  `PlayerIsWaiting` set (`ShouldStartAttack` then starts nothing) and pushes its timer 48 game hours out every 10 s, so
  a timer due during a wait never fires as the wait ends. Its attackers stay disabled where its start made them; the
  host's, copies there, are the attack, and their deaths come back as the host's 200. The friend's arrival (70, which
  starts the attack's clock), its own dead counts (200, 290) and its failure (310) are never reported
  (`OWNER_STAGES`): the host's attack starts when the host gets there and ends by the host's count. The reward (400)
  is either player's turn-in. Out of the session (the run no longer shared), or the quest stopped (the job turned
  in or failed), the hold is let go (`RadiantRules::LetGo`): `PlayerIsWaiting` cleared, and the hold's timer never
  left running. It is started again for an hour where the clock would be running in a game of one (the quest running,
  the player there or the defences built, the attack neither begun nor over: `ResumesAttackClock`, false once 130,
  200, 290, 300 or 310 is done, so an attack the host already ended is never fought again in the friend's game), and
  cancelled (`CancelTimerGameTime`) everywhere else: the game starts it itself as the player arrives, and one left
  pending would set 130 up to 48 game hours later, on a stopped quest too (which starts it again). An attack this
  game held is let go so whatever `PlayerIsWaiting` says (a wait that just ended cleared it); a loaded world's held
  attack where it is set (no save is made during a wait, so a set `PlayerIsWaiting` there is the hold's), and with
  quest sync off too (`RadiantSync::FrameUnsynced`). A game without the plugin can't: a save made while an attack was
  held, loaded there, keeps the hold's timer, and `PlayerIsWaiting` set until its player next waits. The host's run
  is turned down by a friend's game whose own attack of the same job at the same settlement has started already (its
  130 done, its attackers out: `JoinsRunning`), which would make two waves; each player's own then. A friend's
  run whose target (its settlement's workshop or location) another radiant of this game holds in an alias that
  reserves it can't start there (a forced alias keeps the reservations): a job of this game's own its player was never
  given (no objective shown, never sent: the story manager's own roll, such as Far Harbor's Deadliest Catch at the
  same farm) is stopped, and the friend's run started once it has (`RadiantRules::HolderYields`, `HoldersOf`,
  `holdersStopped=`); any other holder (a job its player was given, a friend's run, a story quest) keeps it, and the
  run stays each player's own. This holds for every shared radiant, not only the attacks. The friend's
  settler count is held too: its script counts its own settlers' deaths (`REScript.IncrementDeadCount` on the
  `DeadCountGroups` group whose stage is 290, sized to its own settlers at the start), and settlers its game has that
  the host's lacks could die there while the host's job goes on, failing the job in the friend's game alone (290, 300,
  310). While held, that group's size is raised by 10000 (`RadiantRules::ATTACK_SETTLERS_HELD`, through the script's
  own `AdjustDeadCounts`), and as the hold is let go lowered back (`SettlersHeldSize`; a hold let go before the VM ran
  its raise gives them back once the raise has run or been cancelled, `GiveBackSettlers`): through `AdjustDeadCounts`
  while the job runs and its attack neither began nor ended here (`SettlersRecheck`; it fails the job then if the
  player's own settlers are all dead, right for the game of one it is now), otherwise by `UpdateDeadCountGroupSize`
  alone (no stage set). A size of 10000 or more is a held one, so a save made while held gives it back on its next
  load; a game without the plugin keeps the raised size (that job can't fail by settler deaths in that save; it still
  ends by 200, the settlement lost, or its timeout). `net status`: `radiants: ... attacksHeld= attackHolds= attacksLet=
  attacksResumed= attackTimersCancelled= settlersHeld= settlersRaised= settlersLet=`; `SettlementAttacks` also treats
  a friend's own random attack at a settlement where it holds the host's job as the host's (`RadiantSync::
  HeldAttackAt`). *How this fits the
  settlement attacks the host books for
  everyone* (`SettlementAttacks`, its `AttackBook`): that book is the random attacks (the `Workshop*Attack` quests),
  which it keeps out of these jobs, and these rows keep out of its quests; both make the host's attack the only one.
  The refugees job (MinRecruit09: two to five refugees made and enabled at random, and their spokesman, who settle
  the hostile settlement the player clears and become its settlers at its 400) is shared by its run with its actors
  the owner's (Entry::spawned), as the synth boss job: the spokesman's alias is forced onto a friend's copy, and the
  friend's own refugees are removed as the owner's come, so the friend's 400 (its reward, once) adds none of its own
  (their collection can't be forced: the owner's refugees are the owner's settlers, copies in a friend's game). Started
  by Preston's story event, it is never started again here (NOT_RESTARTED). Not seen in a game: whether a friend's 400
  adds its removed refugees as settlers all the same is for the rig. The Castle's siege (MinDefendCastle) is no run
  shared here: the session's host decides it as its settlement attacks (below, "Settlement attacks"); its starter and
  its waves' helper run in each game for its own run, and the Defenders a friend's own run makes are put away at the
  host's Castle as any settler a friend's game made at run time at the host's settlements ("Our own runtime settlers at
  the host's settlements", under Shared workshop): the class MinRecruit09's removal was one case of.
  *What the jobs' story event sets.* A settlement job's script (`MinRecruitQuestScript` and those extending it)
  keeps in its `OnStoryScript` whether the settlement was the player's as the job began (`startsOwned`: the
  workbench in its `Workshop` alias is owned by the player's NPC). The handler does nothing else with it and no
  function of the script reads it; the recruitment jobs' stage fragments do (MinRecruit00 to 08), each as its stage
  is set and none at start-up (stage 10 only calls `Startup`): the stages a job is offered and taken at (20, 80,
  100) switch the job's timeout on only for an owned settlement (`SetTimeOutStatus`; the script's `DailyUpdate` then
  fails the job once `timeoutDays` have passed), the refusal (90; MinRecruit02's 85) lowers an owned settlement's
  happiness modifier by 10, and the success (400) raises it by 10 (another settlement's is set to 0). A friend's run
  is started here with no story event, so the handler never runs: right after the start, before the owner's stages
  are set here (their fragments run here as each is set), `startsOwned` is set as the handler would have, from this
  game's own workbench (`RadiantSync`'s `SetStartsOwned`, `RadiantRules::OWNED_*`; `net status`:
  `radiants: ... startsOwnedSet=`; the log says which way). Each game's timeout is its own: for a settlement the
  friend owns and the run's owner does not, only the friend's game counts the days, and the failure stage it sets
  is shared as any stage of the run is. Nothing reads `startsOwned` in the jobs for a settlement that is the
  player's already (MinRadiantOwned*, whose scripts extend this one: the write changes nothing there) nor in Far
  Harbor's two (`DLC03:WorkshopRadiantOwnedScript`: not written). `scriptvars <job> MinRecruitQuestScript
  startsOwned timeoutActive` reads both in either game. Not seen in a game.
  The handler also keeps how the job was given, from the event's first value: `PrestonIntroOn` (Preston offers it) or
  `RadioIntroOn` (Radio Freedom sends the player). `PrestonIntroOn` is read by the job's daily update (a job not taken
  yet shuts itself down after its days unless Preston is to offer it), by its end (`FinishQuest`: Preston's next job
  is asked for, of a player under level 10) and by the Minutemen's count of jobs to hand in to him; nothing reads
  `RadioIntroOn`. A friend's game never saw the event, so its copy of a job Preston had still to offer shut itself
  down. The owner's game sends both with the run (`RadiantStart::intro`, protocol 78: `RADIANT_INTRO_PRESTON`,
  `RADIANT_INTRO_RADIO`; the server only passes the byte on) and the friend's game sets them in its own script
  (`SetIntro`): as the run starts there, before its stages, and when a run it shares already is sent again. The
  handler runs after the quest is seen started and its run sent, so the owner's game reads its script again every
  two seconds while the run went out with neither (`RadiantRules::IntroSent`, `ResendChangedIntro`) and sends the
  run again once one is set; after that nothing is read. Only the owner's game asks for Preston's next job, and the
  friends get that job as any run of the owner's: each game runs the end's fragment itself, so with `PrestonIntroOn`
  held to the end every game of the session would ask (two or three next jobs for one) and count the job as one to
  hand in to its own Preston. So a friend's game holds `PrestonIntroOn` only while the job is neither taken nor over
  there, which is all the daily update reads it for. The script's own `activeStage`, `successStage` and
  `failureStage` are read with it (`RadiantRules::IntroTaken`; 20, 200 and 300 in the script, MinRecruit02's failure
  250; only those three: the settlement's refusal of the help, 90 or MinRecruit02's 85, neither ends the job nor asks
  for the next one, and its fragment sets 20 first); it is not set for a run that comes with one of them done, nor
  where the three can't be read (one warning). The friend's game remembers what it set itself (`RadiantRules::IntroSet`: not what
  its own handler set, where its own run was joined) and clears Preston's before a friend's stage that is one of the
  three is set there (`Take`), or within half a second of its own player setting one (`SweepIntros`, with QuestSync's
  poll). Once the run is shared there no more with the job untaken (the session over, another server, quest sync
  off, a save loaded out of the session) all it set is cleared with the next poll, so the copy shuts down after its
  days as a job Preston never offered does; back in the session, the owner's start sent again sets it again. What
  was set is kept in the save's record of the runs (`Saved::intros`; the record is written as version 2 only while
  there is one, and a build before this one reads such a record as damaged: it shares no run from that save).
  Limits: a run joined where each game's own Preston gave the job keeps each game's own value, so each asks for its
  own next job as two games playing alone would; with the owner gone from a session the others stay in, nobody's
  game asks for Preston's next job as the job ends; a failure the friend's own game sets before the take (its own
  timeout for a settlement the friend owns) still asks there, for a friend under level 10; and the friend's count of
  jobs to hand in to their own Preston no longer holds the copy. `PrestonWasCompanion`, which the handler takes from
  the player's own companion and no script reads, stays each game's own. `net status`: `radiants: ...
  introsWatched= introsResent= introsSet= introsKept= introsCleared= introsReleased=`; the log says who gave the
  job, what this game held, and each clear with its reason. Not seen in a game.
- Automatron's Rogue Robot jobs (the eight `DLC01MQPostQuestRadiant` quests but the Brotherhood's vertibird,
  `Assault05_BOS`, still each game's own: `RadiantRules::TRIGGERED`) are shared by their run as the other spawned
  radiants are: the giver's story event (Ada or the Mechanist: DLC01MQ03's StartRadiantQuest) starts one in the game
  whose player takes the job, its trigger box (TRIGGER: an RETrigger box of its kind over 5000 units from that player;
  the boxes are placed disabled) and markers picked by conditions; once it is handed out (20) the run goes to the
  friends, whose games start the same quest at the same trigger, every forced pick's conditions lifted (they read the
  owner's player: `RadiantRules::LiftsConditions`; kept, the box's distance from the friend's player failed every
  friend's start, seen on the rig), and follow the owner's robots (their own made actors removed). A box is turned off
  by its job's 10 (`QuestStarted`) and on by its 1000 (`ReArmTrigger`); walking into one that is on sends its own
  event, the base game's random encounters, not these. The run's owner's stages (StageRules kEach: the scenes' and
  travellers' 20, the hand-out with the owner's companion's affinity event; the assaults' 40, the five
  settlers put in `REDialogueRescued` where 35 (the player's part in it) is done, and their "live at my settlement" watch) are held in a friend's game that
  follows the run: marked done there as it follows (`RadiantRules::Holds`, as the Castle's siege is held), so its own
  script never runs them, whoever's copy speaks or dies first there; never reported to the owner
  (`RadiantRules::ReportsStage`); and when the owner's comes, set without its script, its EACH acts alone (the
  objective shown, `DLC01PlayerOnRadiant` set: `QuestSync::SetHeldStage`), once no earlier stage of the run waits in
  the queue (`RadiantRules::HeldDue`), or 20 seconds after it came whatever still waits (logged). A game whose own
  run gave way to a friend's of the same quest with the same targets follows theirs and holds the same (both runs in
  the Book). A hold is let go when the run is followed no more and the job runs on as the player's own (the owner
  left, the session ended, the run its own now). A save keeps a held mark but not the hold: after a load (5 s, for the
  save's fragments to run) an owner's stage done with nothing it leaves here (`RadiantRules::TraceOf`,
  `HeldLeftover`: the 20's objective 100 not shown, the 40's 200 not done) is held again where the run is followed
  again, else let go, so the player's own play sets it with its script. The 200 (CompleteRadiantQuest: `DLC01MQ03Count` + 1, which unlocks Headhunting) is a plain stage:
  the owner's own 40 sets it there, and each game takes each stage of a run once (Book), so the job counts once in
  each. An assault's 20 (the hand-out) is taken from the owner even where this game's own 30 came first (its player
  near the box as the run started here, which would pass the 20 as behind 30: `StageRules::SETS_AFTER`), until its 200, and only while the quest runs here (a 20 that waited past the run's stop here never starts it again). One run per trigger: jobs given in two games can pick one trigger box; the one whose job
  isn't handed out yet gives way, and where both were handed out the lower player id's stands; a run whose player is
  in it (30, 35, 40, 50, 200, 500 done) never gives way, and a second one is then each player's own
  (`RadiantRules::JudgeClash`: never both give way). A run here that is the same player's as their new one (they
  loaded a save from before the hand-out and the trigger rolled the job again under a new number) gives way to it,
  engaged or not: the same quest with the same targets is shared again, anything else (other markers, another quest
  of the family) is stopped and their new run started (`ClashFacts::sameOwner`, read from the Book by
  `RadiantRules::ClashFactsOf`). A run this mod stops (given way,
  started here with other markers, a same player's older run, or left hollow when its owner left) goes step by step
  (`RadiantRules::NextStopStep`): two seconds to settle (a run just started has its 10 queued, whose QuestStarted
  switches the trigger off and would race the 1000), its 1000 where it isn't done (CleanupAssault, ReArmTrigger: the
  trigger armed again), two seconds for that fragment to read the TRIGGER alias, then the stop with every actor its
  aliases made: booked with Spawns in a session (booked again every 3 s while it runs, as the session's end drops
  what is booked), by the console's stopquest out of one (Spawns' Frame runs only in a session) or 9 s after a
  booking that never came; still running 6 s after the console's, the stop is given up (logged): the global is left to the
  player's own job handed out here (as the stop is given up), which runs on, and set back for any other run (hollow or followed: no job of the
  player's is left on, `RadiantRules::ClearsOnRadiant`), so no save is left unable to roll a job. A quest that stops in the settle, before its
  1000, has its trigger armed directly (RETriggerScript's ReArmTrigger). It stays known (never handed out, never judged at its trigger) until the quest has actually stopped;
  one that stops by itself first (an assault's own 1000 completes it) has the actors its aliases held, read while it
  ran, removed all the same (CleanupAssault only clears the script's references to them). A friend's run at the same
  trigger or of the same quest starts here only once the stop is over (`RadiantRules::StartWaits`), and only then is
  `DLC01PlayerOnRadiant` set back to 0, unless another job holds it (the Brotherhood's vertibird job too, which sets
  and clears it from the same triggers), or no job would roll at that trigger, or at all, again. Never started again
  by this game (NOT_RESTARTED: only the giver's event rolls them). Sharing tables changed, not the protocol or the save.
  `net status`: `radiants: ... triggerYields= triggerKept= triggerStops= triggerStopped= triggerRearms=
  triggerSwept= onRadiantCleared= ownersHeld= ownersHeldNow= ownersSet= ownersOwed= ownersReleased= ownersLate=
  ownersAdopted= ownersRepaired= triggerRebooked= triggerStoppedDirect= triggerGivenUp= triggerRearmedDirect=`. Tested by unit
  tests, and on the rig (tools/rig/repro/rogue-robot.sh, an assault at Drumlin Diner, 2026-11-28): the friend starts and follows the owner's run, the count +1 in each game, the owner's 40 held, a rescued settler's copy offers nothing in the friend's game; the clash steps met only a scene artifact (both players at one box), so the give-way itself is seen in unit tests only.
- Fly Fishing (FFDiamondCity05, a misc quest that runs once; Diamond City's giver hands it out) is shared by its run
  as the spawned radiants are: its Dungeon is picked by conditions in the game whose player took it, the bloatfly is
  made at that dungeon's edge marker as it starts (Entry::spawned: the owner's stands in every game, a friend's own
  removed as the owner's copy comes), and the gland is made in the bloatfly in each game and put in that game's copy by
  its own 15 (the bloatfly dying). Its 100 (the gland handed in) is a plain stage, as the wanted posters' payment is:
  set once in each game, whose script pays its own player once and takes that player's gland if they hold one. Not a
  kPays row: RadiantSync reports a run's stages itself (RadiantSync::OnDone), which never reaches the shared rewards
  (QuestRewards::OnOwnStage), so a kPays 100 would give a friend nothing. Never replaced (it runs once: a run stopped
  here could never be given again) and never started again (NOT_RESTARTED). Not tested in a game.
- Nuka-World's gang jobs on one person (`DLC04_RQ_KillRivalBoss`, `CollarRivalBoss`, `KillTroubleMaker`,
  `CollarTroubleMaker`: `RadiantRules::RAIDER_JOBS`) are shared by their run. DLC04_RQ_Manager rolls one as a giver (Mags,
  Nisha, Mason) comes near, in every save with Nuka-World; it waits untaken at the giver until its 10 (the job taken,
  objective 10 shown), when its run goes to the friends. A friend's own untaken job is stopped for the owner's
  (`Entry::replace`, now by the radiant's row of any file: `RadiantRules::Replaces(const Entry&)`), and none is started
  again by this game (the giver comes from the event; it rolls a new one as it comes near). A friend's game takes the
  run only where its own player is on the raiders' path (`RadiantRules::OnRaiderPath`: DLC04MQ04's 10 done, the
  Overboss, and `DLC04PlayerKickedOut` 0), else it declines it with the reason in the log. The rival boss is the boss
  placed at the picked place, the same in every game; the troublemaker is made at a marker there (`Entry::spawned`: the
  owner's stands in every game, the friend's own removed). Either player may kill or collar the target (each game
  allows its collar on its own copy); the 100 sets the giver's affinity stages and the 150 pays the reward
  (`RewardPlayer`) once in each game, the chooser's outcome for both. Not yet: the cache jobs (`StealCache`,
  `DefendCache`: their enemies made at runtime by script, the enemy faction rolled in each game and turned on the
  player by their 11, a random encounter's trigger turned off and on) and the four raids (their gang set up only from
  the story event's value, their 20 taking the raided settlement from the player) stay each player's own
  (QuestFilter::PER_GAME).
- Not yet (radiants with actors made at runtime): the other families of group A of the quest audit (the add-ons');
  Automatron's Brotherhood vertibird job (`Assault05_BOS`); High Ground's vertibird; To the Mattresses shows each game its own objective text (its
  `RRR08DisplayNumber`, which boss this is, is each game's, though the stages and the boss are the owner's); a calm
  actor of a run shared before this rule (Lost Soul's captive) is shared from the moment it stands now too, as the
  Institute's synth is.
- Not yet (fight encounters): a run's quest script acts on the copies it is forced to (the checkpoint's attackers get
  their actor values and packages set in the friend's game too, where NpcSync drives them anyway); an alias collection
  can't be forced, so its members in the friend's game are its own (removed); a save in the friend's game holds the
  followed quest with its copies' aliases empty (the hollow run above).
- Skylanes Flight 1981 (DN123, misc, run once) is in SAFE: with `sQuests = safe` its two encounters, which show no
  objective and set its stages (REAssaultSC01_DN123SkylanesAssault: 40, 50, 60, 61, 140; the travel pointer
  RETravelSC01_DN123SkylanesPointer: it starts DN123, its 26-28 are the haggled pay and its 100 sets 30), are shared by
  their run (src/game/EncounterRunBook.h `Encounters::DRIVERS`), so both games take the same job, the same pay and the
  same raiders; with `story` they stay shared by their actors alone, as any encounter with no objective. GOES_BACK holds
  DN123's 140 and 150, which set 20 again before the reward and the compartment. A followed run of a driver stopped
  early (the session ends, the owner leaves, a hollow run) has its clean-up stage set first (200, 1000; `EndFirst`), which
  arms the encounter's trigger again, and is stopped 2 s later (only if that stage is still done: a run started anew
  meanwhile is left running), so the friend's own flight is never left unstartable. The two are watched in every mode,
  so a save's hollow run of one (none of its made actors left) is swept as any watched encounter's, in story mode too.
- Not yet (random encounters): two encounters both already running as the world came up (a load, a session's start)
  are both settled and run side by side until one ends on its own, their actors shared both ways; idles are not mirrored (a copy's AI is off, so hands up, cowering, sitting and the
  pointed gun's pose are not played; `AIProcess::PlayIdle` would, given a hook on the owner's `SetupSpecialIdle`);
  only the owner can take part in the encounter's dialogue (the friend sees and hears it; talking to a copy gives
  the NPC's plain greeting); XP and karma are the owner's. Diamond City's accusation (FFDiamondCity12) is a scene
  of placed actors, not an encounter: see "A town's scene over placed NPCs" below.
- Not yet (a quest alias's creatures): a death while the two aren't paired is not carried. If the owner kills theirs
  while ours is unloaded or past KEEP_RANGE, ours lives on, is shared back once hostile, and the owner's game (its own
  dead) places a live copy of it: that fight is fought again. Paired, ours takes the owner's roll and factions until it
  is unpaired; a save made while paired is made after the unpairing (DiscardCopies), so it holds ours.
- Not yet: copies are not shielded from a friend's explosion (BlastShield) or watched by CopyWatch, a copy
  carries what its own game gives it until the owner's gear report dresses it, a roll's new abilities (its spells
  slot) may take effect only once the copy loads again, and the factions an alias of the owner's quest gives are not
  read. Each game's corpse of a
  spawn carries its own loot: each player loots their own.

### A town's scene over placed NPCs (src/game/PlacedSceneRules.h, PlacedScenes.cpp)

Diamond City's synth accusation (FFDiamondCity12) is a run-once misc quest the story manager starts in each game as
that game's player comes into Diamond City: its node DiamondCitySpecialSceneNode, under ExitSettlementQuestsNode, on
the change-of-location event (CLOC), while IntroSceneDiamondCitySalon's 10 is done, MQ104's 130 and FFDiamondCity10's 5
are not, its own 10 is not, and the new location is DiamondCityLocation. (Not MQ104's fragment. The salon's intro takes
the player's first coming, so the accusation starts on a later one; a first load from the main menu is no change of
location; the console's `startquest` and `setstage` refuse a quest an event starts, and `dev queststart` starts it but
with the player already standing in the triggers they never fire. A friend's stand-in coming into Diamond City starts it
too, in a game whose own player is elsewhere: seen on the rig, 0.20.3.) Its 10 switches on Kyle
and Riley, placed temporary NPCs every game has (cell DiamondCityOrigin, initially off), makes two security guards at
markers and moves the market's crowd; two trigger boxes in the market (defaultRefOnTriggerEnter, once 10 is done) set
15 and 20 as that game's own player walks in, which start its scenes; security shoots Kyle at its 30 (or the script
kills him at its 25 if he unloads mid-scene); 300 stops the quest once that player leaves Diamond City, and its shutdown
stage 1000 deletes Kyle, Riley and the guards and puts the market's guards back. Each game used to play its own run: a
friend who came later started it again, or found Kyle dead (WorldSync switches on an NPC that is off here and died in
a friend's game, to kill it).

Now the run is the session's. The game whose claim (15 or 20, `Claim`) the server keeps first is the runner: the
server keeps the first report of a quest stage and relays only that one, never back to its sender, so a game that hears
a friend's claim knows it lost (`OnFriendStage`). Roles are read from the quest every poll (`RoleOf`), so they survive a
load: the runner's quest runs with a claim done; a follower's and a yielded game's have every stage but the shutdown
marked done (`IsMirror`; no game's own run does both its 25 and its 30), the follower's not running, the yielded one's
running.
- The runner reports its stages (`kReportQuestStage`, through QuestSync's outbox, under the story's sharing as a
  radiant's run) from its claim on, and its shutdown once the quest stopped; on a new server it sends them again, so a
  run played before the session still reaches friends who join. While the scene plays (until its 200, the crowd sent
  back) it claims Kyle and Riley as it claims a conversation's speaker (NpcSync's `holding`, never handed off); after
  that a friend who talks to Riley takes him as any NPC. It shares the guards its start made calm, as a
  shared radiant's actors (Spawns `OwnedRadiantOf`). A friend's stand-in standing `FRIEND_IN_AREA` in a trigger's area
  (`Area`: a circle the width of the box's narrower side, with a band of height for the feet) has the runner set that
  stage, as the trigger does for its own player: a following game sets none. Only while the runner's own player is in
  Diamond City: a run that a friend's stand-in started in a game whose player is elsewhere claims nothing for them (the
  town isn't loaded there, so the scene would stall at 20 and the friend would stand by a Kyle switched off). Their own
  trigger claims in their game, and that game runs it (seen on the rig before this rule).
- A game whose quest doesn't run follows: `QuestStageLayout::MarkDone` on every stage but the shutdown, no script run,
  so its triggers never fire and the story manager never starts it there (its 10 done). It shows the runner's Kyle and
  Riley as any NPC a friend's game runs (NpcSync switches on a copy that is off here while its owner's runs), and the
  runner's guards as spawns. Once the runner's run ends (300 or 1000) it switches Kyle and Riley off and keeps them off
  (WorldSync's switch-on-to-kill asks `KeepsOff`): the runner's shutdown deleted them.
- A game whose own run had started (both players came in before either claimed) yields on the friend's claim: marked
  the same way, its own guards removed for the runner's (Spawns `FollowedRadiantOf`), Kyle and Riley the runner's
  (taken over by its claims). Its run is stopped (`stopquest`, so its shutdown runs) once the runner's ends, or when the
  session ends.
- A late joiner gets the runner's stages with the session's state and follows. A catch-up's claim never takes over a run
  of ours whose claim is done; a live one does (the server kept theirs first).
- At the session's end a follower switches Kyle and Riley off (its quest never ran them; the marks stay in its save, so
  the scene doesn't play again there). A game without this ignores the stages (no shared quest) and plays its own run.
- Protocol: none changed; the stages are any quest's. `net status`: `placedScenes: roles= followed= yielded= marked=
  endsFollowed= stopped= sent= claimsForFriends=`; the log says each change of role and why.
- Not yet: a copy's idles (the crowd's cowering, Kyle's gun at Riley's head) and the head shot's dismemberment are not
  mirrored; only the runner's player can talk to Kyle and Riley; the runner's player leaving Diamond City ends the
  scene for everyone (its 300); two scenes that both started before a claim reached the other game (a race of a
  fraction of a second) leave the yielded game's scene playing over the runner's NPCs until it ends.

## Companions: one owner each (src/game/Companions.cpp, CompanionRules.h, common/CompanionBook.h)

Two games could recruit the same companion: each game's Followers quest (0x000289E4) fills its own Companion or
DogmeatCompanion alias, and on the wire the companion is one NPC, so the second game's copy was a mirror of the first's,
walking off after the other player with its own follow package fighting the mirror. Since protocol 65 the server keeps a
book of whose companion each NPC is (CompanionBook): each game reads the two aliases twice a second and reports an NPC
they hold (kReportCompanion, recruited) or let go of (not recruited); the first to report recruiting an NPC owns it, and
the answer (kCompanionOwner) names the owner to the reporter, every change to everyone, and the whole list to a joiner
after the owner table. A game told its recruit is another's dismisses its copy through the Followers script's own quiet
dismissal (FollowersScript.DismissDogmeatCompanion(ShowLocationAssignmentListIfAvailable=false, SuppressDismissMessage=true),
which with the list off and the message suppressed runs only ClearDogmeatCompanion; for the Companion slot
ClearCompanion itself, all that DismissCompanion(actor, false, true) runs after its own test, alias actor == argument:
that test fails for the actor the plugin passes, whether typed with the companion's own script or typed Actor as the
game packs a form, for a reason not yet found, while the same call by console (`cqf Followers
"FollowersScript.DismissCompanion" 0001CA7D 0 1`) clears the alias at once, so a future look starts at how our call's
argument differs from the console's; either clears the alias and the teammate flag, no scene; each call is made only
while the alias is read, on the main thread just before the call is queued, to hold our copy, and the VM's answer to
each is logged with what the alias holds then; neither call takes an argument to check by, so a companion recruited
between that read and the queued call would be the one let go: a narrow window, and recoverable, since that companion
is reported let go and can be recruited again), a second
after the word and once the player is out of the NPC's dialogue, not while the copy is dead or down, again every 10 s
while the aliases still hold it, three times, then leaves it with a warning; the HUD says "{npc} is {player}'s
companion". Nothing is read, reported or dismissed unless the game is settled (Hud::IsSettled: no save or load on, no
loading screen, settled after a load) and our player is in a cell: the aliases read in those windows can be empty for a
moment, a let-go the owner never made, which would free the companion for a friend's waiting copy. No script object is made for the actor (that has crashed the game on a mirrored NPC). The
owner's dismissal in their own dialogue (the alias empties) frees the companion for everyone, and so does a save of theirs
loaded without it: an NPC the server says is ours that the aliases don't hold at the next look is reported let go. An
owner who leaves or drops has it held for CompanionBook::HOLD (5 min) under the hello identity, so a rejoin finds it
theirs again (from a save that doesn't hold it, the same let-go frees it), and it is free after. A refused copy whose
owner lets the NPC go before the dismissal ran reports its recruit again instead. A companion her own quest keeps ours
while no alias holds her (Curie at the lab, below) is reported held the same way; refused, she has no alias to be
dismissed from, so nothing is dismissed and no notice is shown (`Verdict::kKept`, `keptRefused=`), her keep is
reported again when the other game lets her go, and an alias that takes her meanwhile is a hold of its own, reported
and dismissed as any refused recruit. Nobody overrides an owner, the host
included. The AI claims follow the book: the owner's companion claim
takes the NPC over from whoever runs it, and another game's companion claim for an NPC with an owner is a plain offer
(its save from before the dismissal, or its copy's scripts, say "it follows me"; it runs the AI only while nobody else
does). Nothing of the session is written to a save: a dismissed companion is dismissed by the game's own script, and a
save loaded with a friend's companion in the aliases is reported again at the next look and dismissed again. A robot
built at a workbench is a runtime reference of its builder's game alone, and is not reported. `net status` has
`companions: held= known= ours= refused= dismissals= dismissed= gaveUp=`, and the dev channel's `companions` lists the
aliases' contents and owners. Tested in tests/CompanionBookTests.cpp (the book, with a random five-player model),
CompanionRulesTests.cpp (the game's reports and dismissal retries) and ServerCompanionTests.cpp (against the server,
with the claims); the rig's opt-in `companions` step drives both games.

## Settlement attacks (src/game/SettlementAttacks.cpp, common/AttackBook.h)

How the game runs one (read off the scripts): WorkshopScript.DailyUpdate rolls an attack on a settlement its player
owns; WorkshopParentScript.TriggerAttack sends the WorkshopEventAttack story event with the workbench, and the story
manager starts one of the Workshop*Attack quests: thirteen in Fallout4.esm (raiders, gunners, super mutants, ferals,
mirelurks, and the creature ones) and its two synth infiltrator attacks (WorkshopSynthInfiltrator01 and 02:
WorkshopSynthAttackScript, which extends WorkshopAttackScript with the same stages and aliases; their 10 moves the
settlement's infiltrator settlers, an alias filled by conditions, into their Synths collection and their 20 turns them
hostile, so a mirror, defused before its 20, leaves them settlers and never removes them: they weren't made by its
aliases), Far Harbor's trappers, Automatron's four robot and rust-devil attacks and
Nuka-World's six on the raider outposts (the Minutemen's and the Brotherhood's), all WorkshopAttackScript and REScript
with the same aliases and stages (read off their files, none overriding the script's start and done stages;
AttackBook::ATTACKS names each by its file and ID there). Stage 10 starts a 24 game-hour timer; its end begins the attack
(stage 20: the created Attackers are enabled, and with the settlement unloaded and the player's, the "under attack"
message and objective 10). Stage 100 is set when they are dead. Stage 1000, the shutdown stage, runs
CheckResolveAttack: with 100 not done and the workbench not 3D-loaded it rolls the damage
(WorkshopParentScript.ResolveAttack: food, water, safety, power, population, and the workbench's food, water, scrap and
caps). Before this each game rolled its own attacks on its own copy of a settlement, so the host and a friend could each
fight (or lose) a different attack on the same place.

What is shared, and who decides: an attack on one of the host's settlements is the host's, and its outcome the only
one. The host's game (bSharedAttacks, on by default) reports each run of its own as it is rolled, begins, is defended
and ends (kReportSettlementAttack: workbench, quest, location, phase, outcome; a run that begins and is defended or
stops between two looks has each phase reported in order, so a friend still hears "under attack" and how it ended), with
its word on the settlement
(kReportSettlementOwner: the workbench's owner is the player, as for shared storage). The server passes them on
(kSettlementAttack, kSettlementOwner), keeps the word and the live attacks for joiners, and on the host's game leaving
tells everyone to forget them (settlement 0). The host's attackers reach a friend as any runtime NPC does (Spawns),
while the host's game has them loaded, and either player fights them with the usual ownership and hit sync.

What a friend's game does:
- It runs the host's attack as a mirror: the same quest started with the host's workbench and location forced
  (RadiantSync::StartWithEvent's forced fills). Its stage 100 is set as soon as it runs (safe: the stage's fragment only
  completes objective 10 and clears the settlement's alert), so its 1000 never rolls damage, in the friend's game or in
  any save of it, wherever the friend is. The mirror never begins on its own: its WorkshopAttackScript timer (id 0) is
  pushed out to 48 game hours, and again every 10 minutes while the host's run is on; its own attackers stay disabled,
  and if its timer began it anyway, they are removed. Objective 10 ("Defend X") is shown only while the friend's player
  and the host's attackers (live copies near the workbench) are at the settlement, hidden when either leaves, and
  completed when the host's attackers die. When the host's run ends, the mirror's timer is cancelled and the quest
  stopped a look later (a timer outliving the stop would set stage 20, which starts a stopped quest again). A friend
  elsewhere gets one notice as the attack begins and one as it ends (defended, or not defended: the host's game rolls
  damage only where its own settlement wasn't loaded, and the roll may go the settlers' way), not the game's own message
  box.
- Before every save (autosaves too), every run the host decides that hasn't stage 100 takes it. When the session ends,
  even out of the world, every mirror and every own roll at the host's settlement is closed down (stage 100, timer
  cancelled, stopped), at once or once the world is back; a mirror's start still waiting is given up (its forced fills
  put back). On every load, in a session or not, any attack quest with stage 100 done and 20 not (only a session leaves
  one so: the game's own runs reach 100 through their attackers' deaths, after 20) is stopped, its timer cancelled first.
- A roll of its own at a settlement the host's game says is the host's, or where the host's attack is, is defused the
  same way (stage 100, so its 1000 rolls nothing) and stopped, its loaded attackers removed (Spawns::StopQuestRun). An
  attack whose fight is already on around the friend's player is left to finish and stopped once they leave. A roll at
  a settlement the host's game hasn't spoken of is a question (kReportSettlementAttack, rolled), asked again every
  minute while the run goes on and the answer is "not the host's" (the host may take the settlement later, as the
  Minutemen's quests do). The server answers at once only with "the host's", said within 5 minutes; otherwise it asks the
  host's game (one question at a time per settlement, at most once in 10 s), whose answer reaches the friends who asked
  even when it is no news. Every word expires after 5 minutes, on the server and in a friend's game, and the host's game
  rereads every settlement it has spoken of every 2 s and tells a change of owner as it comes. On a dedicated server (no
  host's game) every settlement is the friend's own. With the host's game away from a hosted server there is no answer,
  and the friend's attack is kept: one is never stopped on a guess.
- A friend's own settlement (one the host doesn't own) keeps its own attacks, as before.

The add-ons' attacks are the same shape and go the same way: Automatron's merge their robots into the Attackers
collection at stage 10; Nuka-World's turn the outpost's turrets on the attackers (DLC04WorkshopParent.MakeTurretsHostile
at stage 20, Minutemen 03's at stage 10, so a mirror's outpost does the same as the host's); the Brotherhood's 02 and 03
there make a vertibird and its crew as created aliases, enabled at stages 20 and 22, which a mirror never reaches (it
goes from 10 to 100), so a friend's game flies none of its own, and the host's bird and crew reach it as any runtime
actors the host's game has loaded (as a vertibird encounter's do). An add-on a game lacks is logged once and its attacks
aren't looked for there. A friend's question about its own roll of an add-on's attack still reaches a host's game that
lacks the add-on: a roll (kRolled) whose quest the reader can't name goes with quest 0 (common/FormTranslate.h; every
later phase is dropped), since the answer needs only the workbench; a friend's game ignores a host's roll that names
none. Not in this book: Preston's "Defend X" jobs (MinRadiantOwned*: a dialogue choice, a failure
branch, affinity), shared as radiants instead, the host's run alone (RadiantRules' Entry::attack, "The Minutemen's"
under Spawns); the Castle's siege (below: the host's too, by its own steps); and VRWorkshopShared_AttackQuest (a Creation Club VR workshop's wave: no
settlement, no WorkshopAttackScript, no story-manager event). The mirror's
Attackers collection holds its own disabled actors, not the copies of the host's (CommonLibF4 doesn't expose a
collection alias's contents), so its objective follows the host's game and copies near the workbench, not its own count. A friend alone
at the settlement while the host is elsewhere sees no attackers: the host's game has them unloaded, so none are
shared, and its run resolves as the game's off-screen attack does. `net status` has `attacks: hosting= live= mirrors=
reported= answered= ownerChanges= asked= mirrorStarts= mirrorsEnded= ownDefused= ownStopped= timerPushes= closing= closedDown=
leftovers= savedDefused= siegesHeld= siegesEnded= siegesReleased= siegeTimers=`, and the dev channel's
`attacks` lists the attack quests and sieges running and what the host's game said. Tested in tests/AttackBookTests.cpp (the
rules), ServerAttackTests.cpp (against the server) and ProtocolTests.cpp; the rig's opt-in `attacks` step forces one on
the host at Sanctuary by console (with the friend there, then away, its own Sanctuary's resources and caps unchanged), a
friend's own roll there, and a friend's save made mid-mirror and loaded solo after leaving, and checks both games' logs,
lists and stages. These messages came in protocol 66.

The Castle's siege (AttackBook::SIEGES, MinDefendCastle: MinDefendCastleAttackScript and MinDefendCastleScript, read off
the game's scripts) is the host's the same way, on a quest of another shape. The story or its starter
(MinDefendCastleRadiantStarter) starts it long before its fight: its 10 makes its Defenders (created at runtime, made
the Castle's settlers) and picks its attackers; its 70 is the player arriving, which starts a 2 game-hour timer (timer
99, `startTimeOutAttack`) whose end sets 150 if 150 isn't done, and its 120 (defences built) sets 150 too. 150 is the
fight: it completes objective 20, hides 10, shows 30 ("Defend the Castle") and begins the waves (squads from a holding
cell that MinDefendCastle_Attackers fills, and the vertibird drops of its VertibirdAirDrop quests), which only run while
the Castle is loaded. 200 is the waves dead (DoBattleEnd, 98% of them): it completes 30 and starts MinDefendCastlePost,
whose scenes set 300 and 400 (the reward, MinRecruitQuestScript.FinishQuest), and 500 stops it. It never rolls damage.
The host's game reports it as an attack (kReportSettlementAttack, no new message or field): rolled while the quest runs,
underway at its 150, defended at its 200, over as it stops. A friend's game never starts the quest for the host's and
never stops its own (its Defenders are the Castle's settlers; at the host's Castle they are put away for the session, so the
host's Defenders' copies are the only ones: "Our own runtime settlers at the host's settlements" under Shared workshop): its own run, if it has one (the same point of the
story), is held while the host's run is on or the host's game has said the Castle is the host's (that holds for the
session, as a siege waits for its fight far longer than a word or a live run is kept, until the host's game says otherwise
or leaves). Held: its 150 is marked
done without its fragment (QuestStageLayout::MarkDone), so neither its timer nor its 120 begins its fight, and the
host's waves, copies of the host's runtime actors, are the only ones. Objective 30 is shown while the host's fight is
on with the friend's player and the host's attackers' copies at the Castle, hidden when either leaves. When the host's
200 comes (defended, live or told over since), the friend's game completes 20 and hides 10 as 150 would have, and sets
its own 200 with its fragment: its end stage, once, and from it its own Post scenes and its own 400 reward, once. A
siege of its own that began before the host's word is left to run (never stopped mid-fight). A hold is let go (150
cleared, and with its player arrived its timer started again, so its fight comes as the game's own) when the host's run
ended undefended and the Castle isn't the host's, and at the session's end (at once, or once the world is back); before
every save the mark is cleared (held again after), so no save holds it; and every load starts again the timer of a
siege waiting at 70 (150 and 200 not done), since a hold may have let it go by (at most 2 game hours later than the
game's own). So no player is left with a half-run siege. The VertibirdAirDrop quests are only ever started by the
fight's phases: only the host's game flies them. Tested in tests/AttackBookTests.cpp (which quests count, the host's
reports, the hold, the end once, the release); the rig's repro is tools/rig/repro/castle-siege.sh. Not seen in a game.
Not in it yet, of the same shape: Far Harbor's trapper attack on a settlement Preston hands out
(DLC03WorkshopRadiantOwned03: WorkshopAttackScript, start 130, done 200), each player's own (QuestFilter's PER_GAME)
until its stages are read for RadiantRules' Entry::attack.

## Quest terminals (src/game/TerminalRules.h, TerminalSync.cpp)

- Some quests keep what their terminals set in their script's properties, not in a stage: at Easy City Downs (DN035,
  Fallout4.esm) the race's terminals call DN035QuestScript's SetRaceState, SetRaceTargeting, SetRaceCombatInhibitors,
  SetRaceReserves and RaceSelfDestruct, each with the player's choice and True (the player directed it); each sets its
  property and, a quarter second on, UpdateRobots sets the race's factions (the robots allied with or set against the
  player, the raiders and each other), wakes the reserves, and the self-destruct (stage 35) counts down and blows the
  robots up. The robots are the plugin's, mirrored across games, but each game's factions said whom they fought: set on
  the player at one player's terminal, they stood idle in the friend's game. TerminalRules::ROWS lists those five
  properties; Protocol::TERMINAL_VALUES has each one's values and whether it is set once.
- Reading: four times a second, while the quest runs here, TerminalSync reads each row's property off the quest's bound
  script (no call into the VM). A change while our player has a terminal open (or for 2 s after it closed: the fragment's
  call lands a moment later) is ours: sent as kReportTerminalChoice. A first reading (after the quest starts or a load)
  is a baseline, and what no terminal set (a stage, the self-destruct's countdown) is never sent; a row that happens once
  (the reserves, the self-destruct) is sent as 1 when it goes from 0.
- The server checks a choice's value against its row's (DecodeTerminalChoice), passes it on to the others as its
  player's (kTerminalChoice) and keeps each row's latest with its maker and time. A joiner is told, after the welcome,
  each row's latest that is not set once (the reserves and the self-destruct are live only), is at most 10 minutes old
  (CHOICE_LIFE) and was made by a player still in the session, as that player's, with its age
  (`TerminalChoice::ageSeconds`), so the joiner's wait for it ends when the server's does. Not saved: each game's save keeps
  what its own terminals were set to.
- Applying: a friend's choice is made here by calling the row's setter with the value and True, as the terminal does
  (its announcement plays here too), only while the race is on here: the quest has run here 5 s, its stage 10 is done
  and neither 35 (the robots blew up) nor 255 (its end) is, and our player is within 8192 units of the friend who made
  it (the same cell or worldspace: at the Downs with them). Stage 10 is a start-up stage (INDX flag 0x02 in
  Fallout4.esm), run as the quest starts whether a race is on or not, so the rows set once (the reserves, the
  self-destruct) also wait for RaceState to be 0 here: 0 from the quest's start and after Start Race, 1 after Stop Race,
  so they are not made into a game whose race a player stopped. Our player must be at no terminal, and ours must differ
  (a once row only if it has not happened here). A choice that waits keeps the latest of its row and is dropped after 10
  minutes, or once the race is over here (`dropped=`). So a game far away, a later first visit, or an old save whose
  race never ran gets nothing, and the self-destruct's stage 35 is set only in a game at that race. What a friend's
  choice set here is not sent back: for 3 s (EXPECT_LIFE) a reading of that value is its call landing; past that, a call
  the script refused no longer keeps our own choice of that value from being sent. After a load, a friend's latest of a
  row (never our own: the loaded save's are its own, and never a once row) is made again under the same rules. Only with
  `bSyncQuests`. `net status`: terminals: sent= heard= made= failed= dropped=.
- Not yet (quest terminals): only DN035's terminals; another quest whose terminals set its script's state needs its
  rows. The route terminals (SetRaceRoute) have no row. Two players at terminals at once, setting the same row to
  different values, each get the other's once they step away, so the two games end up swapped; the server stamps no
  order.

## Weapon fire (src/game/WeaponFire.cpp)

- Detection: every actor gets its animation graph's events through its
  `BSTEventSink<BSAnimationGraphEvent>` base at +0x38; the graph sends "WeaponFire" once per shot
  and "weaponSwing" at the hit frame of a melee swing or punch. Both count as an attack. A gun's bash
  sends "weaponSwing" too; with a gun in hand it is not reported (`AttackKind::ReportsAsShot`): a
  receiver replays any attack of a friend holding a gun as a shot, so each bash sounded as a gunshot.
  We hook slot 1 of that vtable twice: the player's class (our shots) and the NPC class (shots by
  NPCs we run; stand-ins and mirrored NPCs use the same class and are filtered out).
- `ReportShot {refId, sound, heading, pitch, projectile}` (0 = the sender) goes to the server, which accepts NPC shots only from
  the NPC's owner and relays `ShotFired {playerId, refId, sound, heading, pitch, projectile}` unreliably (60 shots/s per player).
  A player's own shot says where they aimed as it left (`heading` in radians and `pitch` in whole degrees, caught at the
  shot's own "WeaponFire": `ShotAim::Snapshot`) and what their gun fires (`projectile`, a projectile record's form id; 0
  where the other side lacks the record). An NPC's shot, a swing or a punch and every other action carry neither (pitch
  -128, `Protocol::NO_AIM`), and the decoder refuses an aim or a projectile on anything but a shot (protocol 77).
- Replay: "attackStart" on the stand-in's or mirrored NPC's graph plays the full firing animation
  (recoil, aim pose). Nothing may be launched: damage already arrives through health sync, and real
  projectiles from stand-ins would add friendly fire and kills nobody made. The animation's own
  "WeaponFire" did launch one from a stand-in, though (seen on the rig: its round hit our player on
  every replayed shot, whichever way it faced, so each of a friend's shots showed the other player a
  hit's flash, blood and damage marker). A stand-in's "WeaponFire" within 1.5 s of a replayed shot is
  kept from the engine (`AttackKind::HoldsOwnFire`, `firesHeld=` in the status), as a replayed
  throw's release is. The engine then draws no flash of its own for it either, so a stand-in's
  replayed shot gets MuzzleFlash's. A shot that would go off (a missile, a shell, an explosive round) is the
  exception, on a stand-in and on a copy alike: it leaves the gun, launched inert (`AttackKind::ShotReplay`,
  `InertShots`, `firesInert=`; the stand-in's gun is given a few rounds first, `ammoGiven=`), so friends see it fly;
  so does a stand-in's plain bullet or beam while `bFriendShotTrails` is on (default; dev `trails on|off`): launched from an
  inert copy of its record, with no damage of its own, aimed where its friend aimed (`InertShot::Swaps`, `Aims`; `trails=`),
  launched so friends can see a tracer or a laser's beam fly (a stand-in's laser beam was seen drawn on the rig, as bright as our own; `Projectile::Launch` sets a projectile's tracer flag, 0x10, on every Nth launch of an actor's by the gun's tracer frequency and the shooter's process counter, as for our player and an NPC, and a beam without it gets no 3D: the laser is 1 in 1, the minigun 1 in 4, the 10mm 0, which draws no tracer for anyone; `trailTracers=` counts the trails made tracers, the rig step asks every laser trail to be one; the launch data's own tracer only forces one, dev `trails tracer always`; dev `launchlog` writes out a launch and its projectile); a copy's plain shot stays the engine's, and with the key off or no inert
  launch it is held as before (`trailsHeld=`). So is one from a gun with an enchantment that lands on a hit (a legendary's Wounding, Freezing, Poisoner's, a laser receiver's fire: should an inert trail ever register a hit, its bleed or poison would land on top of the friend's reported damage; `AttackKind::EnchantmentOnHit`) and one of a hitscan record (flag 0x1: its hit may be settled inside `Launch`, before the made projectile's damage is zeroed; none of the game's own guns has it) (`AttackKind::ShotReplay`, `IsPlainTrail`; `trailsHeldGun=`, the first logged). An enchantment that is a constant effect on the wielder is no such risk, and its gun's shots fly inert like any other: an armor-piercing receiver (one of the 10mm's random automatic receivers from `additem`), a recon scope, a Bloodied or Nocturnal legendary. Held, they left a friend's every shot without a trail (the "enchanted copy" rig faults of the 0.15.0, 0.15.1-rc1 and 0.16.0-rc1 soaks). On the rig none of its impacts on our player was counted as a hit and none changed its health, but a zero-damage impact could still show blood or a hit marker on
  whoever it lands on (`puppetHitsOnUs=` counts those on our player, `puppetHits=` a stand-in's hits on any actor, our player, a settler, a companion or an NPC; the rig's trails step asks both to stay 0, aimed at the watcher too; none is relayed). Its damage being zeroed was not enough: a 0-damage hit is still a hit, and a beam that reached a body (waist height, say) raised one on players and NPCs alike, the NPC fleeing or turning on the stand-in and becoming shared (seen on the rig at 300 u, the same on 0.17.1). So since 0.21.0 a trail never hits anyone: `Projectile::IsValidImpact` (ID 2237061), which every impact a projectile makes is put to first, is asked through the plugin at the four calls a bullet or a beam reaches it by (the cast-hit loop a beam's update runs, `Projectile::HandleHits` a bullet's move runs, and `BeamProjectile`'s and `MissileProjectile`'s `AddImpact`), and says no for an inert copy of a plain record's impact on an actor. That is the engine's own "nothing hit here", the one it gives for the projectile's own shooter: the trail flies on through the body to whatever is behind it (a beam is drawn to the wall behind, with its impact there), no impact is added, so no hit event, no reaction, no damage. A stand-in's missile, shell or grenade (a copy of a record that goes off) still stops at a body, where its blast is, which comes as its shooter's game's report (`src/game/InertImpact.h`; the four call sites are checked to call the function before any is patched, all or none; `trailPassThrough=` counts the impacts refused, the first logged). Written ahead of its rig test: not yet tested in a game. A stand-in's plain bullet or beam that flies from no trail's copy passes through bodies the same way: with no copy to be had (the copies' room full, GitHub 554; the live list full; nothing made from the copy) the hook launches the engine's record neutral, its blast and damage taken off (an engine caller must get a projectile back), and one may be made from the copy of a record that goes off (a friend's Explosive round). The record can't be the key (a copy's plain shot of it must still hit), so the projectile itself is listed, by its address, form id, shooter's handle and base, until it is gone or 12 s have passed (`InertImpact::Flying`, 64 at once, the oldest overwritten; each listing is taken off by its own token, as the engine hands a freed projectile's address and form id straight to its next, often the same stand-in's next shot, before the frame sees the first gone; `neutralLaunched=`, `neutralListed=`, `neutralPassThrough=`). Not yet tested in a game.
  Since protocol 77 the stand-in's launch goes by the shot itself (`ShotAim`). Its aim: for half a second after the replay (`ShotAim::EXPECT_FOR`) the stand-in's launches, the graph's own and ours alike, go where the shot says its shooter aimed as it left, and not where the position updates last had the stand-in look (a tenth of a second old and smoothed: a friend who turned and fired at once shot where they had been looking; `shotAims=`). Its record: the stand-in's copy of the gun has none of its friend's mods, so another caliber's tracer, a laser's other colour or a mod's own round flew as the stock one; a launch the hook swaps is now made from the inert copy of the shooter's record when that is another record that flies as a bullet, a missile or a beam (`ShotAim::UsesSentRecord`; `sentRecords=`, and `sentRecordsLeft=` for those left with the stand-in's own: a hitscan one, a stream, a lobbed one, an id that names no projectile record of this game's). The copy has no explosion, no force and no damage whatever the record names, so an Explosive legendary's round flies as itself and its blast still comes once, as its shooter's game's report; our own launch (`InertShots::Launch`) uses the shooter's record only when it goes off nowhere. What is held and what is launched inert are still decided by the stand-in's own gun. The copies made for records friends' shots name have room of their own, 64 for the game (`InertShot::MAX_SENT_COPIES`, `sentCopies=n/64`; made on the main thread only and, like every inert copy, never freed), apart from the stand-ins' own guns' 128 and the 32 of those kept for blasts, so a modded or hostile friend whose shots name ever new records can't leave anyone's missiles or trails with no copy; with that room full a shot goes as if it named no record (`sentCopiesFull=`, counted in `sentRecordsLeft=` too). Only a plugin file's record is sent or looked up: an id our game made at runtime (0xFF......, our own inert copies among them) names something else in every other game, so the sender sends 0 for one and the decoder refuses a shot that names one. With the trails off (`bFriendShotTrails`, dev `trails off`) none of this is used: every stand-in launch, a missile's and a stream's too, goes by the stand-in's own aim and record as before protocol 77 (`ShotAim::GoesByShot`), and `shotAims=` and `sentRecords=` stay as they are. Written ahead of its rig test: not yet tested in a game.
  `trails off` restores the replay's decision exactly (held, the hold armed, no copy made), but not the hook: a stray `WeaponFire` of a stand-in's plain bullet or beam that the hold misses (more than 1.5 s after the replay) is still swapped inert by `Projectile::Launch`'s hook (`InertShot::Swaps` doesn't read the toggle), its copy made there off the main thread, where 0.13.1 fired the engine's record owner-aimed. That is the safer of the two (no damage of its own either way), so it is left so. A replay the graph refuses launches nothing, so most of an automatic's rounds fly for nobody; for those the plugin can make the launch itself (`InertShots::Launch`, through the same hook, so it is swapped, zeroed and tracked like any other: from the gun's muzzle, or chest height when the 3D has none within 200 units, along the friend's aim, one launch per pellet spread evenly round it; `trailsDirect=`). It is off (dev `trails mode graph`) until the launch data it fills has been compared with the engine's own on the rig (dev `launchlog`): `refused` launches for refused replays only, `always` for every replayed trail with the graph's own fire held. A launch of ours that is no stand-in's plain trail is refused in the hook, never left to the engine's record;
  "Who sets off an explosion" below. A stand-in's graph can refuse "attackStart" while it says an animation drives
  it (`bAnimationDriven`) with the stand-in in no furniture and no frame (seen on the rig right after a join: every
  replayed shot sounded and flashed, none animated, nothing left the gun, for minutes); nothing of a stand-in's is
  animation-driven there (we place it), so on such a refusal the flag is cleared and the replay asked once more
  (`animDrivenCleared=`).
- A stand-in drawn before its weapon is equipped stays empty-handed with the "drawn" flag set and
  rejects attacks, so after every equipment change it holsters and draws again. The likely cause: an equip
  with the weapon out hides the weapon's bones and asks for its subgraph, and the tail of the engine's
  `Actor::Update` shows them and plays the drawn action once it has loaded; a puppet's update (the no-AI one)
  never reached that tail. It now runs it (dev `weapontail [on|off|bare]`, on by default; the status line's
  `weaponTail=weapon/default/open` counts the switches it finished, open before the call and nothing of them
  open after, and the calls that left one open); the holster-and-redraw stays until a rig run shows it is no
  longer needed. `weapontail bare` runs the tail with the holster-and-redraw off and DrawMatch's asking again
  off too (only the first ask for each state the friend's weapon changes to; a re-ask or a stalled state set
  back is skipped, the first skip logged), for that run: change weapons with the weapon drawn, then attack, and
  the stand-in should hold and fire the new weapon.
- Gunshot: the weapon's own attack sound fields are empty for vanilla guns. The game picks the
  sound when the weapon is equipped (by its keywords, which its mods add: a suppressor or an
  automatic receiver changes it) and keeps it in the equipped item's
  `EquippedWeaponData::attackSoundData`, a keyword sound mapping. The shooter's game sends that
  mapping's form ID with every shot (`sound`): a stand-in's copy of the gun is a new one of the same
  base weapon without the shooter's mods, so the mapping its own game picks can be another
  receiver's (an automatic one's looping fire for a semi-automatic pistol) or miss the suppressor.
  A replayed shot plays the shooter's mapping's descriptor, or the stand-in's own when the shooter
  sent none we know, through `BSAudioManager` as a 3D sound following the shooter. The status line's
  `theirs=` counts shots sounded with the shooter's mapping, `kssm=` is the last one played (with
  `(loop)` for a looping, automatic sound); `weapsound <actor>` shows a gun's mapping in either game.
  (Papyrus `Sound.Play` crashed the VM when called from here.)
- Muzzle flash (src/game/MuzzleFlash.cpp): the engine shows it by itself. At the first replayed shot it
  makes its own flash object on the stand-in's `EquippedWeaponData` (`muzzleFlash`: a clone of the projectile's
  muzzle flash model under the gun's ProjectileNode, and a point light) and shows it for a few frames whenever
  the graph takes "attackStart", like a real shot; no projectile is needed (checked on the rig for pistols,
  shotguns, the laser rifle, the SMG and the minigun, both ways). `muzzle watch <actor>` samples that object
  every frame. A replay the graph refuses gets no animation and so no flash: for it the flash model is applied
  at the muzzle as a temporary art effect (`ApplyArtObject` with a runtime art object of form ID 0, so a save
  that catches one loads it as nothing), forced to full fade every frame (the clone nested in the actor's 3D
  stays at fade 0 otherwise) and ended at the projectile's flash time. MuzzleFlashBook keeps one flash per
  shooter (an automatic gun's next shot keeps it up), 50 ms between two, and 12 at once. `muzzle mode always`
  shows it on every shot, to try it; the status line's `flash=` counts both, and `takenDown=` the flashes of ours taken down.

### Event tap (EventTap.cpp, EventTapRules.h)

The engine hands an event to a source's sinks in the order they registered, and any sink may return `kStop`, so a plugin whose
`TESHitEvent` sink registered before ours can keep every hit from the mod (a player's log: `hitEvents=missing`, 112 drops given back
as "no hit of ours"). Load order does not decide it. The tap is three read-only parts; it never changes, stops or reorders what
another plugin gets.

- **A send hook.** The engine builds and sends a `TESHitEvent` in two functions (1.11.240, Address Library 2201637, which takes the target,
  cause, source form, projectile and material and sets no hit data, and 2201638, which takes a `HitData`; six and one callers). Each gets
  the hit event source (2201886) and calls its `Notify` (2202308), a function only these two calls reach (found by scanning the executable for
  calls to the source's getter, then reading the two functions: the event is built on the stack and `Notify` is called with the source and the
  event's address). The calls (`+0x9D` and `+0x4E`, `E8 rel32`) go through the hook; each is checked to call that `Notify` first, and none is patched
  if either isn't (another plugin's patch, another version; logged). The hook notes the event's address, hands it to the original unchanged, and
  asks afterwards whether our sink got it (`Track`: the sinks run inside `Notify` on the sender's thread, with that same address). One our sink
  got is the sink's. One it never got (a sink ahead of ours stopped it) is handled by the hook with the very code the sink runs
  (`HitWatcher::Handle`), which reads the event and queues the work for `Frame()`: a hit is handled once, whichever way it came. The hook
  calls nothing in the game but the original and reads; with another plugin's hook already on the call, the engine's own call is refused as
  not the expected bytes and the tap stays out.
- **Our sink ahead of the plugins'.** `EventTap::PutHitSinkFirst` registers nothing itself: after `RegisterSink` it moves the sink under the
  source's own lock (`PlaceAfterLeading`; not while a notify is running) to just behind the engine's own sinks (those whose vtable is in the game's
  executable, which stand first in the list) and ahead of every other plugin's; the welcome checks it again once a session in case a plugin
  registered since. Not to the very front, which was the first try: the engine's first sink finishes the hit event (an event's cause is empty
  until it has run), and a sink of ours before it read none of the player's hits on an NPC as the player's (seen on the rig: no copy hit counted
  in either game). The hook's counts are taken before any sink and its own handling after all of them, so the same applies to a hit the
  hook handles. Only the hit sink moves: nothing says the deaths, container changes or activations of ours are stopped.
- **Diagnostics.** Once a session the sinks on the hit, death, container-changed and activate sources are listed in the log (count, module
  and the vtable's offset in it; ours marked). `net status` says `hitTap=on|counting|unhooked hitSent= hitStopped= hitDirect=`: events the
  hook saw, those of them our sink never got, and events our sink got that the hook did not send. CopyWatch's "hit events don't reach the mod"
  warning adds the cause when the hook saw hits stopped (`EventTap::CauseNote`). The shot-cone fallback (`CopyHealth::HitEvents`, `AllAimed`)
  stays for a plugin that makes hits another way, or never sends the event at all.

Dev channel: `eventtap` prints the counters and the sinks on the hit source; `eventtap starve on|off` registers a sink first that stops every hit,
`eventtap handle off` leaves what our sink never gets unhandled (as before the tap), `eventtap front off` puts our sink last (as a late registration).

### Who sets off an explosion (WeaponFire.cpp, RemoteEdits.h, CopyWatch.cpp)

One rule for every explosion: **it goes off once in every game, and each game deals its blows on its own player and
the NPCs it runs.** A blow on a copy (an NPC another game runs) is given back, since the NPC's own game deals it. A
stand-in's or a copy's shot that may go off is launched with no blast of its own (it flies, and goes off nowhere), and
a stand-in never throws a grenade: what its player set off comes as their game's report. An explosion is decided by who
set it off first (the explosion's owner), then by
its base: a trap or a destructible object claims only its own. An explosion a game can't be sure the others get is not
shared at all. That game deals every blow itself, a copy's too, reported as its hit's damage, like a gunshot's.

| Kind | Goes off in | Reported as `kExplosion` | Its blow on a copy |
|---|---|---|---|
| Thrown grenade or Molotov (our player's, or an NPC our game runs, our companion among them, one made here at runtime too) | the thrower's game; once in each other game, from the report. A replayed throw launches nothing (`HoldsReplayedRelease`) | yes, when `ReportGate` passes it; else ours alone | the NPC's own game's when reported, else the thrower's. A Molotov's fire is the NPC's game's for 20 s after its thrower's watch, if every blast of that thrower's watch was reported (`ThrowWatches`: each thrower's own) |
| Missile, mini nuke, grenade launcher's shell, cannonball, explosive bullet, a beam with a blast, a legendary Explosive round (`ShotGoesOff`: the projectile names an explosion or has the explosion flag, or one of the gun's enchantments has an effect that does, which none of the game's legendaries has; the test the shooter's game watches by) | the shooter's game; once in each other game, from the report. A stand-in's or a mirrored NPC's shot flies but goes off nowhere: it is launched from an inert copy of its projectile record (`InertShots`, `AttackKind::ShotReplay`, `firesInert=`, `inert=` launches swapped). The engine makes every projectile in `Projectile::Launch` (Address Library 2236958, +E421E0), whose entry is hooked: a stand-in's or a copy's launch of a record that goes off gets a runtime copy of the record (a runtime form ID, in no save; never freed, one per record, at most 128 of them, the last 32 kept for records that go off so friends' calibers and laser variants never crowd out a missile's: the same motion, speed, model, light and sounds; no explosion, no proximity or timer for one, no force, nothing to pin, pick up or switch off, `InertShot::InertFlags`) before the projectile class's constructor reads it, so nothing of the projectile exists that could go off, a point-blank missile and a beam included; the projectile's own explosion and damage are cleared as well once it is made. Its blast comes as the shooter's report, at the reported spot; the inert shot ends where it hits, with its impact effect and no blast. Its base is a form of this run alone, and the game saves projectile references, so every inert shot is kept a handle to and ended (disabled, deleted, its record dropped) before every save, when it is older than any flight (12 s: a lobbed shell at rest with no timer never ends on its own) and when its cell is no longer attached (`inertLive=`, `inertEnded=`; `InertShot::Stale`); before a load each is handed to the load instead (`SaveGuard::HandOver`, as a stand-in is: its record given back so the load frees it, or let go of now when it takes none; ended, it would stay in memory through the load, which frees only what has a record; `inertHanded=`). A 65th in flight at once is not launched (as the hold), so none goes untracked. A relayed explosion placed from a record that spawns projectiles (a MIRV pack's eight children, a Sentry Bot's shoulder cluster) spawns them here with no shooter: for 2 s after it is placed an unowned launch of that spawn record is swapped too (`inertSpawned=`; `InertShot::SwapsSpawned`), as the shooter's game reports the children's blasts; it is told before the explosion is placed, as the engine launches them inside the placing (on the rig a MIRV pack's five children went off twice before). The engine aims an NPC's launch at whoever it looks at (a stand-in's missile went straight at our player, whichever way its friend aimed), so a swapped launch is given its angles from the puppet's own heading and its owner's pitch (`Puppets::AimOf`, `InertShot::LaunchAngles`): it flies where the friend fired. Every other launch of a stand-in's (a flamer's or a cryolator's stream, a harpoon, a railway spike: the engine's own record, fired as before) is given the same aim, with no homing target or auto-aim left, so none goes at our player (`InertShot::Aims`, `standInsAimed=`). Where the entry isn't as 1.11.240 has it (another plugin's hook), nothing is hooked and such shots are held, as before (`firesHeld=`). One that would go off by an enchantment alone is held (there is no record to take a blast from). A stand-in's plain bullet or beam is launched the same way (`bFriendShotTrails`, `trails=`; damage zeroed, owner-aimed, so friends see the tracer or the laser; held when the key is off), where it used to be held (it hit our player); a copy's is the engine's, as before | yes, by its owner (`Explosion::GetActorOwner`: our player or an NPC of ours, seen by the 8 s watch a shot that may go off arms, `shotsWatched=`), when `ReportGate` passes it | as a throw's |
| Trap (a mine, a grenade bouquet, a tripwire's grenades) | every game whose copy of the trap is armed sets its own off (`kReportTrap`). Only one with no owner near the trap is the trap's: our grenade beside a mine is ours | never | the NPC's own game's (`Fate::kEachOwn`) |
| Car or barrel (a destructible object's own stage, by its explosion's base) | every game passes the stage once, with its blast (`kDestructions` with `explode`) | never | the NPC's own game's (`Fate::kEachOwn`) |
| An NPC's own, one another game runs | that NPC's game; once in each other game, from that game's report, wherever a player could be hit. Our copy's throw and explosive shot are held | by the NPC's own game only | the NPC's own game's (our copy's hits are nobody's) |
| A robot's or a turret's death blast, told by its explosion's base alone (`RemoteEdits::DEATH_BLASTS`, from the game data: the self-destruct its race's script sets off, a Sentry Bot's, an Assaultron's, a Robobrain's, a Mr. Handy's or Gutsy's, a Protectron's, an Eyebot's, a turret's, a Vertibird's, a Fog Crawler's, and the limbs its body part data blows apart, with no damage of their own) | every game's copy sets its own off as it dies (the NPC's game's death report kills the copies; on the rig a Sentry Bot's whole cascade went off in both games, the copy's a moment later) | never (`deathBlasts=`) | the NPC's own game's (`Fate::kEachOwn`) |
| A suicider's nuke (its script's `FatManExplosion` with no owner; a Fat Man's, the same base, names its shooter and is a missile's case) | every game's copy sets its own off: on the rig, armed and swinging at a friend's stand-in, it went off in both games, the copy's replayed swing setting off its own, and named no owner. Killed outright (a console kill) it went off in neither | never (`deathBlasts=`) | the NPC's own game's (`Fate::kEachOwn`) |
| A stand-in's | never here: its shots that may go off and its throws are held. One that goes off anyway is not reported (`standInExplosions=`) | never | nobody's: given back |

- Sure to arrive: our game sends a report only when `RemoteEdits::ReportGate` says the server passes it on: within 7000
  units of the nearest player, ours or a friend in our space (the server's 8000 less a state's age), a radius in
  (0, 1024], and a budget of 8 at once, then 3 a second (the server's 16 and 4, less two seconds of a burst bunching up
  on the way). An NPC's missile far from its own game's player but beside a friend is reported, as only the friend's
  game can deal the friend's blow: the scan looks around each friend in our space too (within 2024 units of them,
  only an explosion an actor of ours set off: `nearFriends=`), and the server passes one near the reporter or any
  other player in that space. Reports
  go reliably both ways. The server keeps no window after a shot or a throw. All joiners' explosions together have room
  for every seat's own budget at once (what another game spends can't be seen from ours), so only a client that rejoins
  as someone new runs out.
- Set off where its NPCs are: a reported explosion goes off within 6000 units of our player, or beside an NPC our game
  runs (our companion among them) within its radius and 1024 units, wherever our player is (`explosionsForOurs=`). Our
  copies of NPCs other games run that its damage could kill are made ghosts while it goes off (BlastShield; the rest
  take it and are given it back: `ghostsSpared=`). Every ghost we set is written down until the engine reads the copy as
  no ghost again, in the save's co-save too (GhostLedger, `ghostLedger=set/cleared/stuck/unstuck/fromSaves/open`,
  the `ghosts` dev command): it comes off whenever the copy is next loaded, whoever runs the NPC, with setghost 0 sent
  again at a growing gap while it stays, sixteen times at most in a run. A ghost an older save left (a plugin's NPC the
  session shares, its flag on, its base record no ghost, no quest holding it in an alias, hostile to our player, not
  ours now) is taken off once per actor per load, in a session (`ghostsRepaired=`). A copy is ghosted only when the
  explosion's record says what it deals and that could kill it (`Lethal`); one with an object effect on its record
  says nothing of its spell's damage, so every copy in reach is ghosted as before.
- Never from a fight we can't see: a report names the NPC that set it off (`source`, 0 for a player's), and a game with
  no copy of it sets nothing off (seen on the rig: a host-only Nuka-World NPC's blast went off beside a player without
  the DLC). One of a plugin that game lacks is dropped as it comes in (FormTranslate); a spawn it never placed is
  counted (`explosionsNoSource=`). A spawn's blast in the moment before its copy is placed is lost the same way.
- The objects' own: `explode` goes with a destructible object's stage whoever reports it, with no window, and a budget
  of its own of 64 at once, then 64 a second per player, far past any fight. A stage comes once in the session, near its
  reporter. A trap's spring is relayed from 16000 units.
- Which explosion dealt a blow: the one its hit names (`HitData::sourceRef`, `blastsNamed=`), else the nearest that
  reached it (`blastsNearest=`). Two that reached it and fared differently, with neither named, can't be told apart:
  the blow is taken as ours (`blastsAmbiguous=`), dealt here and reported.
- Known limits:
  - An NPC whose game is in a loading screen when the report comes takes no blow from it. A copy more than 1024 units
    from where its NPC stands in its own game can be hit by a blast the NPC's game sets off out of its reach.
    An NPC our game made at runtime and doesn't share (a companion aside) hits copies for nobody (as before). One it
    shares as a spawn and runs hits them for us, as any NPC our game runs (CopyHealth::Judge's `ourSpawn`, since
    0.14.0-rc2; a workshop's turret or robot, a friend's workshop copy and a settler recruited at runtime excepted): before, its blows on a friend's NPC were given back, and one that
    killed at once left our copy dead and the NPC alive in its own game (a quest's fight split across the games, its
    people each game's own and its creatures paired: Rotten Landfill's scavenger and molerats in a 0.14.0-rc1 soak).
  - A connection that stalls for more than about 2.7 s with the gate at its limit (an explosive minigun firing on) has
    its resent reports arrive in one go, past the server's burst of 16: the excess is dropped, and its blows on copies,
    given back, are dealt nowhere. A client that rejoins under new identities on ENet can drain the joiners' pool.
  - A modified client can set off every destructible object near the others within the stage budget (64, then 64 a
    second): the objects' own explosions are trusted to whoever passes the stage.
  - The engine gives a freed explosion's id to the next one, and a hit that names an id is matched to the oldest
    explosion of the last 3 s with it: when two share an id that fast and fared differently, the blow goes by the older.
  - A stand-in's or a copy's inert shot flies the engine's own path from here, not the shooter's: at range it lands
    beside the reported blast, and a point-blank one can leave the gun a few frames after the blast went off (the
    blast's report is reliable and the shot's replay is a frame or more behind it). It hurts nobody and sets off
    nothing, but its impact is a real one: a direct hit on our player shows the hit's blood, and what the impact's
    own effect does (a mine shot at goes off here as the engine has it) is each game's own.
  - A record that goes off whose shot isn't the gun's `GunProjectile` (the record the replay made the copy for) gets
    its copy made in the launch itself, on whatever thread the engine launches from (`inertOffMain=`); when no copy
    can be made (32 at once), nothing is launched (`inertRefused=`), as the hold.
  - An inert shot's direct hit still carries the gun's own on-hit effects (its enchantments' and its ammunition's), with
    no damage: none of the game's launchers or explosive guns has one, a modded gun may. Its impact is the engine's own,
    with no blast and no damage, so a mine in its path has nothing to go off by (a direct inert hit on a mine was not
    reached on the rig); a mine beside the friend's relayed blast goes off there, as beside a grenade's, and is shared as
    sprung (the trap row).
  - A living robot's limb blown off goes off in its runner's game alone (it has no damage of its own). A Sentry Bot's
    `RobotModExplosion` pieces (no damage) go the normal way, as a turret's shots share that base: in a throw's
    watch one can show twice.
  - An explosion with no owner that our game keeps during a throw's watch unshares every thrower's watch, so a
    reported Molotov's fire is then dealt from our copies too (a rare double fire).
  - The gate takes a friend's space and place from their last relayed state, the server from its fresher one: an NPC's
    blast beside a friend who went through a door within about a second passes our gate and is dropped by the server,
    its blows on copies dealt nowhere.
  - A client can have an explosion relayed beside any player in its space without being near them, within the
    explosion budget and each receiver's own checks (its reported position was its own word anyway).
- `net status`: `explosions=reported/set off`, `explosionsKept=` (ours, not sent), `othersExplosions=`,
  `shotsWatched=watched/checked`, `nearFriends=`, `deathBlasts=`, `standInBlowsThere=` (an explosion's hits on a friend's stand-in not passed on), `firesInert=` (a stand-in's or a copy's shots that would go off, let fly), `inert=swapped/launches` with `inertRefused=`, `inertCopies=`, `inertOffMain=`, `inertLive=`, `inertEnded=stale/atSaveOrLoad`, `inertDropped=` and `inertSpawned=` (every launch the engine made, those made inert, those refused for want of a copy, the copies, those off the main thread, the inert shots in flight now, those ended as stale or unloaded and those ended before a save or load, those the engine deleted itself, and a relayed explosion's children swapped), the blast counters above; the log names each explosion's owner and
  what became of it, and each hit on a copy names its source.

To check live: in both directions, a missile, a mini nuke, a shell, a cannonball and an Explosive round at range and point blank (seen in flight in the friend's game, `inert=` up by one there, `explosions=` up by one on each side, each game's own counters of damage once), a grenade and then a missile within 8 s, a missile into a car, a companion blowing a
car up, a grenade beside a mine, an NPC's missile at a player far from the NPC's game's player, and a Sentry Bot killed by a missile (its death blast
goes off once in each game, `deathBlasts=` up on both sides and nothing reported). Each goes off once in
each game (`explosions=` up by one on each side, `standInExplosions=0`), each NPC it hits loses its health once, the
same in both games.

## Kill moves (src/game/KillMoves.h, KillMoveSync.cpp, SyncAnimProbe.cpp; new in 0.30)

A kill move (a melee or gun-bash kill animation the engine plays on two actors at once) was its attacker's game's alone:
a friend saw the victim fall where it stood. The engine starts every paired animation (kill moves, VATS sync kills,
paired furniture enters) through one call, 0x140811860 (id 2214431), from the actor's idle start and a sibling; both call
sites are hooked (one shared trampoline stub, each byte-checked first; the hook calls the original and only reads). A new
pair is one where the start made an instance (its out byte set). The start's request holds the attacker at +08, the
victim at +10 and the paired idle at +48 (a TESIdleForm, e.g. `PairedKillPistolBash`); both actors carry the mark the
start sets, ActorState +0C bit 21, until the pair is over. Nothing else tells one: on 1.11.240 neither actor's process
data points at the idle (CommonLib's `currentIdle` and `lastIdlePlayed` and a scan of all of MiddleHighProcessData read
none, at the start and 700 ms later) and `kIsInKillMove` stays false (the rig, 2026-12-08, with the dev probe that is now
the hook's dev logging).

- The game that runs the attacker reports it (`kReportKillMove` 203, `KillMove`: 0 for its player or an NPC it runs, the
  victim's session id, the idle). Not reported: a start whose attacker is a copy (a friend's stand-in, an NPC mirrored from
  another game: that is a replay), a victim the session has no id for (a player, a stand-in, a runtime NPC never shared),
  an idle made at run time (`KillMoves::Decide`).
- The server passes it on (`kKillMove` 204) from the attacker's runner only (an NPC attacker's owner), for a victim not
  dead, with the reporter within 4096 units of where another game that ran the victim last had it (`KILL_MOVE_REACH`, as
  a death is judged), so a modified game can't play kill moves on, or hold the deaths of, NPCs across the map.
- The others play it on their copies: the idle on the attacker (`AIProcess::PlayIdle`, the victim its target), only
  with both loaded, alive and within 1024 units of each other (`KillMoves::MAX_APART`). The engine sets the mark
  only in that start (and when a save's load restores its synchronized scenes), and refuses a start on an actor already
  marked; yet copies carried it with no start of ours seen (rounds 3, 4 and 9: the joiner's stand-in all session, a
  raider 7 s after it was placed), because ActorState's constructor (+CEB250) clears flags2 only in bits 0-7 and 9-19
  and left the mark as the memory held it. Every actor built at run time could start marked, and every friend's move
  on it was dropped; the constructor's mask now clears it too (one byte, byte-checked:
  `SyncAnimMark::InstallConstructorFix`). Both copies marked: the pair
  plays here already and is taken as the replay (two marks only say each copy is in some synchronized scene; beside
  each other as a friend's kill move begins, they are taken to be in this one). One marked: the move waits up to 1.5 s
  for it to end, holding the victim's death meanwhile, then is dropped (round 4: a victim copy placed 2.5 s before kept
  a mark no start set; round 5: played past it, the engine refused it) (`KillMoves::Arrive`). Copies
  are held still meanwhile (`Puppets::Hold`), so their runners' states don't pull them out of the engine's alignment.
  PlayIdle's answer isn't trusted (it said refused once for one that played): the replay has started once the mark is
  seen on either copy, has ended once it is off both, and is let go if it never comes within 1.5 s or still runs after
  10 s (`KillMoves::Next`).
- The victim's death (its runner's report) waits while the replay plays, never more than 8 s after it came
  (`KillMoves::HoldsDeath`, in WorldSync's kill and a spawn copy's), so the kill lands at the end of the animation
  instead of cutting it. The engine kills the victim in the replaying game too, at the point in the pair its idle kills
  (the end for a gun bash, midway for a machete), naming the attacker's copy: the runner's death and this one agree, and
  a copy's death reported from it is dropped by the server (its reporter wasn't fighting it). That kill would give the
  replaying game's player the kill's XP besides their share (round 4: +8 for +3): the actor's kill (id 2230339) rewards
  the player at +102C through `Actor::RewardExperience` (id 2230428), the dying actor its target, and that call is
  hooked (byte-checked): no reward for a victim of a replay here (and every other kill's reward is how Party knows kill XP, see "Kill XP"), while it plays and 3 s after (`KillMoves::XP_GRACE`,
  a gun bash kills at its very end). Its other callers (locks, terminals, discoveries) are left be. Our player's own kill of
  a replay's victim in that time gets no engine XP either (rare; the share still pays). The kill is the friend's: the
  engine's pair kills an NPC we run naming their stand-in, and no damage of theirs comes, so a friend's kill move is
  kept as their blow on it (`NpcHold::FriendsBlows::KillMove`) and our death report names them; the server believes
  that of a player whose own kill move it relayed (it counts as fighting the victim), so their kill XP is shared (round
  5: the host got none for a joiner's kill move on an NPC the host ran). Keeping the victim from dying for the
  replay (essential through its override) stopped that for a gun bash, but broke a machete's pair, whose kill comes
  midway: the victim got up and no kill landed for 10 to 25 s (the rig, 2026-12-09).
- `net status`: `killMoves: reported= played= adopted= waited= notPlayed= noStart= tooLong= deathsHeld= xpKept= playing= waiting=`; the log names each one
  not played and why, with both copies' marks, holds and distance.
- Not yet: a kill move on a player (an NPC's on our player, another player's), which needs real hits on players;
  VATS sync kills and paired furniture enters go through the same start but aren't shared (their idles are a kill move's
  kind only when the pair kills).

## Form IDs across load orders (common/FormIds.h, common/FormTranslate.h)

Everything shared is named by form ID, and a form ID's top byte is its plugin's place in the load
order of the game that loaded it: among the full plugins (`00` to `FD`), or, after `FE`, among the
light ones (12 bits of place, 12 of form). Two games with other mods, or the same mods in another
order, give one mod's NPC two IDs. Until protocol 35 the server let in only a joiner whose load
order hashed like the session's. Since protocol 36 every form ID on the wire is in **the session's
numbering** instead, and each game translates at its edge.

- **The session's plugin table** (`kPluginTable`, `Protocol::PluginTable`) is the host's load order
  (a dedicated server's first arrival's), as hellos lay one out: the full plugins,
  `Protocol::LIGHT_PLUGINS`, the light ones. A joiner's plugins the table lacks are added after the
  rest of their kind (`FormIds::Extend`), so an ID the table gave stays what it was for everyone
  already in, and for the saved session. The server sends the table to each joiner before its
  welcome (after the `kLoadOrder` list a differing joiner is sent), and to everyone when a joiner
  makes it grow. It is capped by what IDs can name (254 full, 4096 light) and by the wire's list
  (`MAX_PLUGINS`): past that a joiner's plugin has no ID in the session.
- **The mapper** (`FormIds::Mapper`) pairs our load order (the list our hello sent) with the table,
  by plugin file name in any case. It works per plugin, so a reorder, a light plugin in another
  light place, and a plugin light in one game and full in the other (its forms past `FFF` have no
  light ID) all map. 0 and runtime forms (`FF`, which includes spawn ids) are nobody's plugin's
  and pass as they are. With the same plugins in the same places, or before the table has come, it
  is the identity, and nothing is decoded at all.
- **The edge** is `Session::SendOut` and `Session::Receive` (src/net/Session.cpp): every packet we
  send goes through `FormTranslate::Translate(kToSession)` and every packet we get through
  `kToLocal`, before `HandlePacket` reads it. So the rest of the game, the stand-ins, NpcSync,
  WorldSync, the ledgers, the dev commands, sees only its own IDs, and the server only the
  session's: the server translates nothing. The one exception is the hello, which goes out before
  the table is known: the server maps its one form ID (the appearance) from the hello's own list.
  The dev channel's `fuzz` (`InjectPacket`) is read in our own numbering, untranslated.
- **Every message type is in `Translate`'s switch**, and a type added to the enum without a case
  stops the build (C4062 made an error there; gcc's `-Wswitch`), so a new message cannot carry raw
  IDs by mistake. A test sends one of every message to the session's numbering through a mapper that
  moves every plugin, and back, and gets the same bytes (tests/FormTranslateTests.cpp).
- **What has no ID on the other side is skipped, never guessed.** A message about such a form is
  dropped (a death, a door, a shot by a mod's NPC, a friend standing in a mod's cell); an entry of a
  list is left out (one NPC of a batch of states, an item someone wears, a head part); a detail
  becomes 0, which every message reads as none (a gun's sound, the weather, a hair colour, a line's
  recording, which leaves it text only); a numbered container change keeps its number and is
  emptied (`Protocol::IsEmpty`), so the ledger's count stays the server's while it applies nothing.
  The log names each plugin once ("Session: forms: X is not in our game; what comes from it is
  skipped here"), the session line counts what was skipped either way (`skippedOut`, `skippedIn`),
  and `mods forms [formHex]` on the dev channel shows the table and an ID in both numberings.
- **Joining.** A joiner whose load order differs is let in, sent the session's list first so its
  game can name what differs (src/net/ModDiff.h): only the plugins one game has matter now (missing,
  extra); a plugin in another place is listed as nothing to change. A hello without a plugin list (a
  bot, a test tool), or a session whose first player sent none, still needs the session's hash: with
  no lists there is nothing to translate by.
- **The saved session** (SessionFile layout 33, 32 in the plugin table's own test builds) keeps the table as its first packet, so its IDs keep
  their meaning whatever the host loads next: a host who reorders or adds mods carries on with the same
  world (the new plugins are added to the table). A file of layout 29 or older, or of 30 or 31 (drops or wires alone), has no table: its IDs
  are the load order its hash names, and only a host with that one carries on (or the one older
  versions hashed without the texture pack); another starts fresh, as before.
- **What it does not do.** It cannot share what one game lacks: a mod's NPC only the host has is
  not there for a friend without the mod, and its fights, loot and quest stages are skipped for
  them. It compares names, not versions: two versions of one plugin share IDs as one plugin. Records a
  plugin *changes* in another plugin (an override of a vanilla NPC's gear) translate as that vanilla
  form, so they are shared as each game has it. Messages added by branches built before protocol 36
  need their case in `Translate` (the build says which).

## Shared world (src/game/WorldSync.cpp)

References are identified by form ID, in the session's numbering (see Form IDs across load orders above).
Never shared: runtime-created references (0xFF......) and the player (0x14), which differ per game
(runtime NPCs are shared as spawns under ids of their own: see Spawns)
(`Protocol::IsShareableRef`, checked by the server and again by every receiver). Receivers also check
form types before acting: kills only for actors, loot only between containers/NPCs and inventory
items, pickups only for loose inventory items that don't fill a quest alias.

Which loot is the session's is one rule, `LootScope::Of` (src/game/LootScope.h, game-free and tested),
run by the sender before reporting a move and by every receiver before applying one, so what an older
build reports anyway stays out. WorldSync runs it through `LootSync` (src/game/LootSync.h, game-free):
the sender's report, the receiver's check, and the changes that wait for a container or a death. The
tests play two and three games through it against a real server (tests/LootGame.h).

- Per player: keys, paper notes, holotapes, bobbleheads, magazines (`FeaturedItem`), quest items (a
  stack held in a quest alias), all weapons and armor, vendors and caps, what companions and settlers
  carry (any living NPC's inventory: trading with a companion, pickpocketing), settlement workbench
  storage (with the host's `bSharedStorage` on, a workbench of a settlement the host owns has one true copy instead:
  below), power armor frames.
- Shared: ammo, chems, food, junk and other loot in containers and on corpses.

The host's `bPerPlayerLoot` (off by default; a session rule, `SessionRules::perPlayerLoot`, in the welcome: see Session
rules) makes loot each player's own: at a holder that no game keeps for the session and no player built, no game in the
session reports its player's moves, takes and puts alike, or applies anyone else's moves or emptyings
(`LootSync::PerPlayerHolder`; counted as `perPlayer=`), and loose items and plants picked up stay in friends' worlds
(WorldSync neither reports the pickup nor applies a friend's, the session's record of them at a join included). Puts are
left out too: shared, a put could be taken back unreported and be had twice. Shared storage's containers (those the
server's owner table names, `Keeper` kUs or kFriend) and the containers players built keep syncing (their book stays the
session's), and so do gifts, which have their own claims.

`PerPlayerHolder` is the one judge, for our player's moves (`Loot::Report`) and for friends' changes (`TryApply`), and it
reads only what the session tells every game alike: who keeps the holder and whether a player built it. Nothing a game
reads of its own save decides it, not `LootScope::IsStorage` (a container or cell the player owns, one in a settlement
the player owns) nor any other holder fact: the games of a session disagree on those. The shared workshop never gives a
friend the host's settlements, and a home is bought in one save only, so Sanctuary's dressers or Home Plate's locker can
be storage in one game and a roll of loot in the other. Judged by those, the owner's put would go out and be left out by
the other game (lost), and the other's take would stay while the owner's game applied a friend's (had twice); the same
for a session hosted again, or ownership changing in the middle of one. So with the rule on and shared storage off, a
home's and a settlement's containers are each player's own too; with shared storage on they are the session's from the
moment the host's game lists them (before that nobody keeps them, and they are each player's own in every game). On the
receiving side the judging waits, as everything in `TryApply` does, until the holder is here and ready for item work
(Reachable, ReadyForItems): a change for a chest of a cell we haven't loaded waits unjudged and unread. With the rule off
nothing is read for it.

It is the host's rule, not a player's own, because a mix splits the loot: a game that keeps its loot would leave a
friend's take in its chest while the friend's game shared it with everyone else, so one player's switch would change
everyone's loot. Every game, the host's own too, plays by the welcome's value and never reads its own ini's
(`LootSync::SessionRule`: kept through a load and a moment disconnected, so a move made then is judged by the session's
rule, and let go as our game leaves the session, so a move made while loading into another host's session, before its
welcome, isn't judged by the old one's); the host's switch on Session options applies from the next session hosted, as
the other rules do, so it never changes mid-session. A change left out is done, not held: a session hosted later without
the rule brings nothing back, and what a session file holds of a chest from before the rule (or from a build that
reports anyway) is left out of a joiner's game under it. The other way does double: a put that synced into a chest or a
corpse before the rule is in every copy of it that was in the session then, and under the rule each of those players can
take it (tests/LootScopeTests.cpp, StorageGameTests.cpp).

Weapons and armor are per player because a move carries only the base form: another game would get a
plain copy, and `removeitem` could take a legendary. So a friend's looted gun stays on your copy of the
corpse. (Players give each other weapons and armor by dropping them: see Giving items; with the host's `bContainerGifts`, also by putting them in a container: see Giving through a container.) A vendor's chest is any faction's merchant container; moves while the barter menu is open, and
for a second after, are trades and never reported. A corpse is shared once the session says it died: a
change for an NPC still alive in this game waits for its kill, up to 10 minutes in the world, counted
for all of that NPC's changes together (at most 4096 changes wait; when full, one waiting for a living
NPC makes room before a friend's change for a chest not loaded yet is dropped: `pendingFull=`). A chest
waits too while this game holds it in no cell at all: one of a place we left lately stays in memory that
way (Red Rocket's desk and cabinets, seen from Diamond City), and its changes go in when we come back. A
take waits too while this game holds the chest in a cell but hasn't made its inventory yet (a place not
loaded, or still loading): it would find nothing to take, and the roll made as the place loads would still
hold what the friend took. So does a put, in order with the takes: going in first, it would make the inventory
ahead of the roll, and the takes and the emptying after it would go into that instead. A chest of a
place our game held this way makes its roll as our player opens it, so opening it counts as its load: what
waits for it goes in on the next frame after the menu opens (`Loot::Opened`, `openApplied=`), not when the 2 s
sweep comes to it, which left the whole roll in the menu for up to a second. A
change to a chest our player has open goes in at once: the container menu shows the new contents, and
taking what a friend took gets nothing (tried both ways at Red Rocket, 2026-10-18). Loose
items picked up from the world are the same placed reference in every game, so only the personal ones
stay (a loose weapon is taken from the friend's world as it is). The status line counts what each end
kept: `weaponArmor=`, `vendor=`, `barter=`, `perPlayer=`, `notYetDead=`, `unsupported=` (both ends),
`personal=` (other players' personal items left alone, pickups included, as in 0.8.5), and on the
sender `personalSent=`, `holderDropped=` and `lootSent=`.

What a dying NPC drops goes back into its body, in every game of a session (src/game/DeathDrops.cpp, the rules in
DeathDropRules.h, tests/DeathDropTests.cpp). As an NPC dies the engine drops the weapon in its hands to the ground: a new
reference made at run time, so no other game has it, listed in the dying actor's dropped-item list. Each game's copy drops
what it holds at that moment: the game that runs the NPC drops the weapon it fought with, a friend's copy the one it was
dressed in from its own roll (GearPlan never unequips), or nothing. On the rig (2026-11-30) a Diamond City guard dropped
its pipe gun in the host's game and its baton in the VM's, another dropped in one game only, and a copy killed by the
console in the game that doesn't run it (the session drops that death and raises the copy) left its weapon lying beside an
NPC alive in both. A ground weapon is only the game's it fell in, so each player could take one: a dupe. So every game
watches each NPC that dies (its own sink: WorldSync's leaves a friend's copies out) for 8 s and picks each loose drop of
its own back into the body with the engine's pickup (`Actor::PickUpObject`, which keeps the item's mods), one a sweep
through the gear rules (`OwnGear::Change::kDeathDrop`: a friend's stand-in and a mirrored copy too, never our player) and
the item-work gate below. A pickup is judged on the next sweep (the engine may finish it a frame or two late) by what the
body holds, not by its dropped-item list (the engine may take the entry out as it picks the item up): more of the drop's
base than before the first ask is put back, and never asked again, so a late pickup can't add a second one. Still lying
and not in the body, it is asked again, three times at most. Each body keeps its drops' state by the drop's handle and
forgets it with the body: the pickup frees the drop's form ID and the engine hands it out again, often to the next body's
drop. While our player has the body's loot menu open nothing is put back (the menu lists the drop as an entry of its own,
on the reference lying there), and the watch runs on until 8 s after the menu closes. Every body then holds its whole roll,
which the session rolls the same everywhere, and what is taken from it goes by the rules above (a weapon is each player's
own). Left as they lie: a drop a player took first, one a quest holds in an alias, one a plugin placed (not made at run
time), one more than 2000 units off, and the drop of a body turned to ash (the actor is disabled with no 3D, so the
item-work gate never opens; an item added to an actor with no 3D is the case the gate exists for, a crash in the engine's
queued item work, so it is not tried without a rig test). Out of a session nothing is done. No protocol change: each game
undoes its own drop. `deathDrops=` counts the drops put back, `deathDropsFailed=` the drops still lying after every
pickup asked, `deathDropsHeld=` the bodies whose put-back waited for our player's loot menu, `deathDropsAsh=` the ash
piles whose drop was left, `deathDropsWatched=` the bodies watched now; the dev command `deathdrops <ref>` lists a body's
dropped-item list and what the rules say of each entry. The rig's deathdrop
step kills Diamond City's guards in the game that runs them and checks both bodies and the ground in both games.

Until 0.27.0 each game rolled a chest's and an NPC's leveled loot on its own (the same corpse and the same chest held
different things in the two games of the rig), so a friend taking what their copy held left ours
holding its own roll. Now a plugin's holder rolls the same in every game: the engine's dice and level are the session's
while it rolls (docs/SHARED-ROLLS.md, "Leveled items"). A runtime holder (a spawn) and one rolled before the session
still differ, and so does an item only one game's mods add, which is what the marker below is for. A take that leaves a holder with nothing the session shares is followed by an
emptied marker (`Protocol::CONTAINER_EMPTIED`: the player's ref as the item, count -1, an ordinary
numbered change, so it is caught up on after a load or a join like any other; one also follows a weapon, a key or a note taken from a holder that then holds nothing the session shares, once, though that take itself is not reported): every receiver takes out
what its own copy has left of each item another player took from the holder since it was last emptied there (its roll
had more of it; the takes themselves went in before), and leaves the rest: what only its own roll put there, an item
only its own mods add, what its player put in where the session didn't see it (alone, before a join), and weapons,
armor and personal items. Taking every item thus leaves a friend's copy as taking all but one does, less the leftovers
of what was taken (a Nexus report, 2026-10-26: Take All cleared the friend's own loot; until 0.10.0 the marker took
every shared stack of the receiver's roll). Its own player's takes don't count: they say nothing of what the friend's
copy held. The items taken are kept in memory only, as the session's puts are: after a load they come back with the
catch-up of the takes, and a marker whose takes went in before the save leaves everything. It waits like any change for a holder not loaded, a holder whose inventory the game hasn't made
yet (a chest that rolls its loot as it first loads), and an NPC still alive there; a vendor's chest, a
workbench or a frame is left alone. Storage is too: what the player has made their own, a container they own or
whose cell they own (a home bought), a settlement's workbench or a piece built there, or a container in the build area
of a settlement whose workbench they own (`LootScope::IsStorage`). Not a chest that only never respawns (a dungeon's
one-off loot) nor one in a settlement nobody owns yet (the Sanctuary houses at the start): those are rolls of loot. Each game
judges its own copy: none is sent for storage, and one that comes for it (from a game where it isn't storage yet, or
from an older build) is not applied, so a friend's stash there stays. What the session put into the holder (a friend's
put at the same moment, which the server may order either side of the marker) stays too, as many of each as the
session put less what was taken of them since; a take is counted against the holder's own roll first, so a friend
who took their copy's roll of the same item before the put reached them doesn't use the put up. Once a holder's loot
respawns (it holds more of something than when it was emptied) it may be told empty again. An older build sees the player's ref as no item and leaves it.
`net status` counts `emptied=` sent/applied/stacks taken and `emptiedKept=`, the items a marker left for the session's puts.
Storage skips the marker, and puts there go between the games as anywhere else. A friend's take at what is our player's
storage here (`IsStorage`) takes from ours only what the session put there and nobody took since (`sessionPut`, ours and
friends' puts alike): the rest of our copy is our player's own stash, from their save, which the friend's copy never held, so
the take was of their copy's own things (their stash, where the home is theirs too) or a modified game's take of ours from
anywhere. (It used to take as many from ours whether ours got them from the session or not.) `net status` counts the
items left as `stashKept=`. A load forgets what the session put: a friend's take of it after that leaves ours as it is (an
item had twice, never one lost). That is so with the host's `bSharedStorage` off (the default); on, storage has one true
copy (below).

**Containers players built (0.24.0; src/game/BuiltHolders.h, game-free).** A container built in workshop mode is a
reference its builder's game made at runtime (0xFF......), and every other game has a copy of its own under another id
(WorkshopSync), so until 0.24.0 no move at one was ever reported: the host's crate and the friend's copy held different
things (GitHub #591). Now a change names a built container by its piece's key, the one the workshop copy book keeps
copies under: the builder (a player id, or a builder id: WorkshopStore) and the builder's own reference id
(`ContainerChange::builder`, written after the container only when its top byte is 0xFF, so a plugin reference's change
is the same bytes as before). The sender names its own piece with its own player id and a copy with the copy's key
(`ToWire`; a runtime reference that is neither, `LootSync::World::BuiltKeyOf`, stays unreported). The server puts its own
piece under the key the piece is kept under (`WorkshopStore::BuilderOf`), takes a copy's change only for a piece that
stands in the session (`WorkshopStore::Built`: not one scrapped or lost), and tells each game the key as it is to them
(`WorkshopStore::BuilderFor`): its own piece in the world it plays as its own player id, a piece of another of its
characters' worlds as `BUILT_ELSEWHERE`, which that game leaves alone; a joiner's world state carries the same, rewritten
for them. A piece the loot named that leaves the session, scrapped or reported lost (`kReportWorkshopGone`: its builder's
world lacks it), numbers its emptying (`CONTAINER_EMPTIED` by player 0 at that key), so a new piece given the same id
starts empty in every game's book, and the builder's game lets go of the changes still waiting for the old one
(`builtStale=`: those numbered before the emptying, checked before whether the piece is loaded).
The server keeps what the session has in each piece as it numbers the changes there (`common/BuiltStock.h`: each copy's
book, made empty and brought on change by change, a take of more than there is taking what there is, the emptying starting
it again; made again from the session file's changes as it is read). A take by anyone but the piece's builder is made at
their copy, which holds that and nothing of what the builder keeps there of their own, so a take of more is refused (and
logged once a connection) and their game undoes it: the builder's own things stay, and a friend's take that lost a race to
the builder's own take of the same things is given back instead of had twice. The host's own game is not judged so. An
emptying of a piece comes from the server alone (as it leaves the building); one a game reports is dropped.
A move at a built container the server doesn't number, for whatever reason (no such piece stands, the event budget, the
player's share, a full table, more taken than the session has there), is answered with a `kStorageRefused` naming its builder (`StorageRefusal::builder`, after
the reason, only for a runtime container), and so is one the session can't name (FormTranslate drops it: Session hands it
to `WorldSync::Unsent`). The sender's game booked the move as it went: booking only at the echo would let another
player's change, shown first, take back out of the copy what the player had just put in, and the move is made in the
game anyway, so it needs undoing either way. So `LootSync::BuiltRefused` undoes it: at a copy, the book by what booking
it moved (nothing once the piece's emptying came) and the player's inventory by what the copy showed of it, then the
copy is brought to the book again; at its own piece, a take goes back in and a put comes back out (what is still there),
now or as the piece next loads. `builtRefused=` counts them, `builtRefusedOld=` the answers for a move a load has since
undone. Past the refusals' own budget a move gets no answer and stays done in that game alone. A refused take of things
the player has used since is taken back only as far as they still have them. Shared storage keeps plugin references only: a built container is never anybody's true copy. Container
gifts (`bContainerGifts`) go through built containers too since 0.30.0, the gift's container named by the piece's key as
here (Giving through a container, "Built containers"). Weapons, armor and personal items stay per player as anywhere
else.

- *The builder's game* puts a friend's change into the piece itself, as at a plugin's chest: it waits while the piece's
  cell isn't loaded, and is dropped (`builtGone=`) when the id names no piece of its own any more. A built container has no
  roll of loot to wait for.
- *Every other game* keeps a book of each piece (`BuiltHolders::Book`): what the session put in and took out, in session
  order, clamped at nothing as `removeitem` is. A change goes into the book at once, never waiting, and into the copy if
  one stands here (`WorkshopSync::LiveCopyOf`). Every half second in the world (`Loot::ShowCopies`, `builtCaughtUp=`)
  each copy that stands here and shows other than the book is brought to it: one made again (a rejoin, the host's game
  started again, a save loaded then a join, its cell loaded again: the session's changes at the piece are in the book
  already, and no join replays them) or one that was away as a change came. Its menu opening and the next change bring
  it on too. A copy is brought on from what it was last shown, kept by the copy's own id, so what it holds that the book
  can't explain (things put in before this, a stack a mod of ours alone makes) stays. One never shown holds none of
  the book (one just made, or one a save from before this kept, which held only the player's own) and is given all of
  it; only when the book is unsure (below) is what it holds of the book taken to be the book's. A copy of a base that comes with things of its own (a
  toolbox) is emptied as it is made, there and then, stack by stack with the engine's `RemoveItem` (`WorkshopSync`'s `EmptyNow`, as
  the host's piece of a friend's build is): the console's `removeallitems` acts a moment later, so what goes in right after can go with it, the likeliest
  cause of a friend's toolbox copy that held the host's rounds and showed none as its menu opened (2026-11-28). The player's own moves
  at a copy go into the book, and into what the copy shows, as they are reported. Book and shares go into the co-save's session record
  (version 2, which also keeps each waiting change's builder; `ResyncRecord.h`), written while there is a session or
  any share, so a copy a save kept is known by what it showed then; a record with neither a book nor a waiting change at
  a built container is written as version 1, the old layout, so the save still loads in a build from before (which
  would otherwise ask for the whole session again). A new session empties the book; the shares stay.
- *A copy going* first takes out what it shows of the book (`WorldSync::CopyGoing`, `builtRescued=`): those are in the
  piece, in its builder's world, or in their workbench once they scrapped it. Only what the player kept there beyond that
  goes to their pockets (`WorkshopApply::Rescues`), so nothing is had twice. Every path goes through WorkshopSync's
  `Delete`: the session's end, the host's scrap (its emptying takes the share out of a copy standing here; one away keeps
  its share, though a new piece takes the id and a new copy is made of it), a save's leftover after the load
  (SavedCopies' quiet window, the share from the save's record), and a copy removed out of a session as its cell loads.
  When the share can't be known (the save's record didn't read, or more than 4096 copies), a copy the book doesn't follow
  gives the player nothing, with a warning in the log (`built=` counts it): a lost item rather than one had twice. A save
  from before this holds no book, and its copies held only what the player put in: those go to them as before.
- The session file holds built holders in its container changes as layout 47, written only when there is one; a file
  of an older layout that holds one is damaged. `net status` counts
  `built=sent/applied/shown/ours/gone/elsewhere/rescued/unknown/refused/refusedOld/stale` and `builtBook=pieces/copies`.
  Tested without the game (`tests/BuiltHoldersTests.cpp`, two games through the real server); the rig repro is
  `tools/rig/repro/workshop-host-builds.sh` (phase `containers`). Not yet tested in a game.

**Shared storage (0.10.0, the host's `bSharedStorage`, off by default; welcome flag bit 32).** A home's or a settlement's
container has one true copy: the host's game's. The server keeps what each such container holds (`common/StorageBook.h`)
and checks every friend's move there against it; the games' side is `src/game/StorageView.h` (game-free) and
`src/game/Storage.cpp` (the engine). All of it is tested without the game: `tests/StorageBookTests.cpp`,
`tests/StorageViewTests.cpp`, and both ends through the real server in `tests/StorageGameTests.cpp` (LootGame.h), which
counts every item across the host's chest and the players' inventories in each scenario.

- *Who keeps a container.* Only the hosting game (the server's local player) claims, by listing a container
  (`kReportStorage` 68: its shared stacks, LootScope's ammo, aid and junk, and the ledger's next number it is as of). Its
  scan lists, every 2 s and at most 16 at a time, the loaded storage containers within 8192 units of its player that are
  not a vendor's chest, nor a workbench of a settlement the host doesn't own (owned by the player or the player's
  faction), once each since the session began, its world last loaded or it last asked the
  server for changes. Nothing is listed while its ledger is still asking (the listing would miss changes). The server
  adds the friends' changes numbered after the listing's number, and tells everyone the owner (`kStorageOwners` 169).
  The design had the first claim win; the host alone is simpler and safer: a friend's game is never anybody's truth, a
  listing from another game is ignored, and a host whose ID changed (a reconnect) takes its old entries over.
- *Stale.* The host's hello, the world request it sends after a load (`WorldRequest::reason` 1) and its leaving make all
  its listings stale: the friends viewing one are told it closed (`kStorageRefused`, item 0, `kClosed`), and every move
  there is refused until the host's game lists it again. A gap asked again (reason 2) stales nothing: its world is the
  same, and nothing is settled again. After a load or a hello the host's scan lists what it listed before wherever it is,
  not only within its radius (`Side::ToRelist`), so friends at a settlement the host isn't standing in are not shut out
  until it walks back; a container its game doesn't hold in memory stays stale until the host comes near. The owners are saved with the session and come back stale. They are read and written whatever the rule: a run
  with it off keeps them as they were and never asks the book (no container has a keeper; views and shortfalls are
  ignored), so turning it on again finds each container claimed since it was, and the claim's take-back (below) never
  runs a second time over moves made while the host kept it. The session file is written as layout 38 (the owners and
  the moves the true copy undid) only when there are any, so a session that never used the rule stays readable by
  0.9.x; one that did stays at 38, and an older build can't read it, the rule off or on. Layout 37 was this branch's test builds' and is set aside: start the
  first 0.10.0 session from a fresh file.
- *Given back (0.19.0, protocol 82).* A workbench is listed only while the host's player owns its settlement, and until
  0.19.0 nothing un-listed it: a settlement the host lost in the middle of a session stayed the one shared pile until the
  host's world next loaded. Now the host's game looks every 5 s at the workbenches it keeps (`Storage.cpp`'s `ReleaseLost`;
  the owner as `OwnBench` reads it, the read the listing uses, no new engine call), and one that two looks in a row find not
  its player's (`StorageView::LostLooks`: the owner is read from afar and around a load) is given back with
  `kReleaseStorage` (198, `StorageRelease`: the container), after its own moves so far are flushed. The server takes that
  from the hosting game alone, for a container it keeps (`StorageBook::Book::Release`): the friends viewing it are told it
  closed, its supply lines are forgotten, and every game, the host's too, hears a `kStorageOwners` entry with owner 0 and
  the first change numbered after (which protocol 81 refused, so 81 is refused at the hello). Each game then forgets it
  (`StorageView::Side::Release`: no owner, not listed, no shared workbench), a friend's view ends as one the server
  closed (their own stash back, the notice once), and the workbench is each player's own again, as at a settlement the
  host never owned. The host's game keeps the pile until that word, so a friend's move numbered before it still lands in
  the true copy. What was numbered while it was kept stays done: the pile stays in the host's world. A viewer's move
  still on its way as the view closed is refused for 10 s after (`STORAGE_GIVEN_BACK_FOR`, `kClosed`: numbered it would be
  a move at a container nobody keeps, which no game applies), and their game undoes it; a build refused so is paid from
  the player's pockets, the view having closed (as when the host leaves). The book keeps the number it was given back at
  (`released`), so a claim after it (the host owns the settlement again and its scan lists the workbench) takes back out
  only what friends put in since, never the puts made into the true copy while it was kept. A container given back is
  saved with the session (layout 46: an owner entry with owner 0; a file with none stays at its older layout) and stays
  nobody's through a restart; a welcome's table names only the containers kept. Not seen in a game: tested through the
  real server (`tests/StorageGameTests.cpp`, `tests/StorageBenchTests.cpp`).
- *A friend's view.* As a friend's container menu shows a container another game keeps (the container menu's show,
  Equipment's hook), the shared stacks their copy held are set aside: taken out of the copy and kept in memory, never
  given to the player (`setAside=`), and `kViewStorage` (69) open is sent. The answer (`kStorageContents` 168: the
  stacks and the number they are as of) is shown in the copy, with the player's own moves still on their way added.
  Others' changes numbered from there go into the copy while the view lasts; before it, after it and in a copy nobody
  views, none do. At the close (the menu's close event, a save or a load, a disconnect, the session's end) the moves
  made in the menu go out first, then the session's stacks leave the copy, what was set aside goes back into it, and
  `kViewStorage` close is sent. A save is made after the close, so no save holds the session's stacks in the copy or
  misses the set-aside ones. The player's own stash in a container the host keeps is thus out of reach for the
  session (it is there again once the rule is off or they play alone): the price of never letting both it and the
  host's stacks reach the player. Weapons, armor, keys and notes never take part: they stay in each player's copy.
  When the server closes the view (stale, the host gone, the view budget), the game sends the menu's pending moves,
  takes the session's stacks out of the copy at once, asks the menu to close, and shows a notice; the set-aside
  stacks come back as it closes. The open container menu draws its lists only as it opens, so when the true copy's contents (or a
  friend's change) come into the copy it shows, the menu is asked to draw both lists again (`Equipment::RedrawContainerMenu`, once per
  frame in which the copy changed): without it a friend's Transfer at the host's workbench showed their own copy's stacks and a take
  of them moved nothing (rig, 2026-11-25).
- *Moves.* A friend's take or put at a kept container goes out as any loot, and the server refuses it (`kStorageRefused`
  170, never numbered) when there is no view, the container is stale, the take is more than it holds, or the host's game
  can't hold the item (`FormIds::Mapper` with the host's plugins, cached per player until the session's plugin table
  changes or they say hello again); one accepted but then dropped by the server's own limits (a full log, the player's share) is refused too.
  The friend's game undoes a refused move: a take comes back out of the player (what they no longer hold is counted,
  `usedUp=`: the move was never numbered, so the chest still has it), a put goes back to them, and the view asks for the contents again so the copy
  is redrawn (once per answer: no second ask while one is out). Two friends taking the last stack: the first numbered
  wins. The player change goes through OwnGear's `kStorageUndo`, which only `StorageView::Client` can make
  (`PlayerChange` has a private constructor).
- *Quest aliases.* A shared item the friend's copy holds a stack of that fills a quest alias (`Engine::Aliased`, read at
  the open) stays the player's own for the whole view: it isn't set aside, the host's stack of it isn't shown, and
  every move of it there (part of the alias stack or all of it) stays in their copy and isn't reported
  (`storageKept`). Reading the alias after each move instead would let a take of the host's plain stack beside the
  alias one pass as local (a dupe), or a take of the whole alias stack pass as the host's (a loss to the host).
- *The true copy is put right, never the player.* A friend can always move items out of their own inventory (to a
  workbench, a companion, the floor) before anything taken back from them lands; they can never touch the host's
  chest without the server. So after a load or a rejoin, a friend's own move their world lacks is undone in the true
  copy, by the server, and their inventory is left as their save has it. Three earlier rounds took the move back
  from, or gave it again to, the loading player and then forfeited what they lacked; each left a window (a delayed
  catch-up, a disconnect, a timeout's give-back) in which they could hide the items first, and the reviews duped
  through every one.
- *Settling.* Every world state a friend's game gets (a hello, a load's or a gap's `kRequestWorldState`) is followed,
  with the rule on, by `kStorageCaughtUp` (171: which of their requests it answers; the server counts them, the
  game too, the hello being 1). Once the last request's marker has come and the ledger waits for no earlier change,
  the game sends `kStorageSettle` (71): the ledger's next number, its own numbered moves at storage others keep that
  its world lacks (`lacking=`, `lacks=` kept; at most 4096, `lacksFrom` saying where the list is whole from,
  `lacksDropped=` past it), and the moves it still has on their way that the session never numbered (`late=`).
  While the ledger waits, the game tries the last marker again each frame, so a gap it gives up on settles too (no
  further world state would come); a gap request held back in the opening isn't counted. A gap asked again is no reason to settle again (the server keeps the game settled, and the game only waits for a settle after a hello or a load). Lacks numbered past where
  the log now ends (a server whose host quit before saving them rewound it) are forgotten at the settle: those
  numbers will be other moves.
  Until the settle comes the server shows the player no storage (a view is answered closed) and refuses every move
  of theirs at storage others keep (`kClosed`), and their game won't open such a container either
  (`settlingClosed=`, the menu closes with the notice): no view and no move until their moves are settled. A world
  request or a hello also closes the player's view. The server takes one settle per request, only for the last
  (a marker for an older one is ignored), and only once that world state has gone (not while it is owed).
- *What the server does with a settle.* In the log up to the settle's number, from `lacksFrom` on: each of the
  sender's own moves at a container another game keeps that their world lacks is undone once in the true copy
  (`StorageBook::Settle`, numbered as a change by nobody, player 0, which the host's game applies as any friend's
  move and every viewer's copy follows): a put becomes a take, no more than the book holds while the listing is
  fresh (all of it while stale: the host's world applies what is there); a take becomes a put. Only the sender's
  own moves: never the host's, another friend's, nobody's, or one at a container nobody keeps. No move numbered before
  the container was claimed is undone by a settle: the claim put those right (below). Each move
  is undone once until a later settle says the player's world has it after all (a newer save loaded): then the
  undoing is undone, the opposite of what it did. Changes into the true copy go first, so a put then a take of the
  same items, both lacking, never comes up short. The moves undone are kept with the session (`kStorageReversals`
  172, layout 38), so none is undone twice across a restart. The server logs "storage undid N and did again M of
  player P's moves" with the run's total, and "held N fewer" when the true copy had less than a change out of it
  needed. Each change counts against the settler's own share of the container log, as their moves do (30000 by
  default; the host's game has none): flipping their moves between two saves can't fill the log for everyone. A settle
  is all or none: its changes are planned first (before what the book holds caps them, so the count is never short),
  and if they don't all fit in the share (or the log) none is made and the player stays unsettled (no view, no move
  at storage others keep) until a later settle can; the server logs "can't all be put right (N changes". A settle
  cut part way could put a take's items back and leave the matching put's in, in the chest and the player's world at
  once. A late move goes through `takeContainerChange` as a move made at the
  container the player viewed last (this run): it needs no view, a take is numbered whatever the book holds (it was
  made against the true copy as shown; the host's world finds a shortfall, below) and a put must be holdable, and
  either goes through while the listing is stale. A late move anywhere else is refused (`kNotViewing`).
- *Unanswered moves.* Every move at a friend's storage is remembered until its number or its refusal comes (at most
  `MAX_STORAGE_MOVES_UNANSWERED`, 2 x 1024 + 256: a Take All of the largest chest twice over). One that can't be
  remembered, past that, isn't sent and is undone at once (`overflow=`); one the session's numbering can't carry
  (Session::SendOut drops it) is undone at once (`unsent=`). One with no answer in 30 s is only counted
  (`unanswered=`): nothing is given back or taken for want of an answer, because a number may still come. As the
  connection goes, every one still out stays on its way; the rejoin's catch-up numbers those the server had, and
  the settle sends the others late. A refusal still undoes a move (it was never numbered), and a `kShort` still takes
  back what the chest lacked: both answer the move itself, before it is anybody's.
- *Loads (no dupe by reload).* After a load, the catch-up brings the friend's own numbered moves made after the save's
  ledger point (ContainerLedger's own changes, the ones `ownSkipped` counts). Those at a friend's storage go to
  `StorageView::Side::Own` in order: one the loaded world has (a move still on its way from it, kept with the save) is
  matched and left; one it lacks is added to the settle's list (`lacking=`); nothing is done on the player. The
  co-save record `STOR` (v2) holds the moves the save was made with still on their way and the moves its world
  lacks, so a save made in the older world, loaded later, settles the same. A save from another session drops both.
  So a quickload neither duplicates (put, load: the chest gives the put up, the loaded player has the items) nor
  loses (take, load: the chest has the take back). This is what the original design proposed (the server undoing
  the moves against the book and the host's container), with the friend's game naming them: only it knows what its
  loaded world has.
- *What it can't cover.* Another friend takes from the chest in the window before a put is undone, so the true copy
  holds less than the put (the rest stays in the first player's world as well; the server logs "held N fewer");
  a late take the host's chest held less of whose taker moved the items away (the short takes back what they still
  hold); a save made between a move's echo and its short (the save keeps the whole take; rare, and the short's
  correction in the log still bounds what a later settle puts back); a friend whose moves never reached the server
  as the connection went who never rejoins that session (those numbered stand; a take never numbered stays in their
  world and the host's chest alike, a put never numbered is in neither, and a new session drops them); a restart of
  the server between such a move and the settle that sends it late (the last view is forgotten, so the late move is
  refused: a put goes back to the player, a take is taken back from them, and what they moved away meanwhile stays
  theirs as well); and lacking moves past 4096 since the last load (the oldest are forgotten and never undone). Also:
  - The redo side of the first gap: between a take's undo and its redo another player takes the items put back, so
    the redo takes out less ("held N fewer"); the reloading friend keeps the items and the other player has them too.
  - A short that comes after a settle undid the take (the book showed more than the host's world held, the host was
    away, and the friend loaded a save from before the take): the undo put back the whole take, the short corrects
    only the log, so the chest ends with what was missing as well. It needs an unreported change in the host's world.
  - Settle changes and claim take-backs are numbered as changes by nobody, so a restart, which counts each player's
    share from the log by who made each change, doesn't count them: each run gives a player their whole share of
    undoing and doing again. Honest players never come near it; a modified game could fill the session's log over a
    few restarts, which stops loot sharing for that session. Keeping a count per player would need the session file
    to hold it.
  - A gap the ledger gave up on (WorldSync's "gave up on container changes") hides the moves in it, so none of them
    is called lacking: the settle after it does again any of the player's undone moves in that range whether their
    world has them or not (a take done again that their world lacks loses it, a put a dupe). It needs a skipped gap
    holding one of their own undone moves.
  - A claim's take-back counts as a friend's every put by a player other than the host's game as it is now. A host
    whose identity changed (its identity file reset, a new PC) has its own earlier puts taken out of its world. And a
    numbered put the host's world never got (dropped from a full queue, or undone by an unreported change) is taken
    back all the same, out of the host's own units of that item where the listing holds them.
  - A late take refused because the player viewed another container since (an unanswered take at one, a view of
    another, then the settle): it is taken back from the player as any refusal, and what they moved away stays.
    Getting there needs a move past the budgets or a disconnect timed between two views.
  - A friend who put items into a container nobody keeps yet, and another friend whose copy took them in as loot
    and took them out (or kept them): the claim takes back only what the friends put in net, so the two worlds keep
    what loot sharing gave each, as with any shared container before the rule.
- *Budgets.* The server checks a friend's moves at a kept container (late ones too) against their own budget (a burst
  of 2304, 500 a second) before the storage check, so the check and its refusals cost nothing past it; refusals have
  a budget of the same size, and a move past both gets no answer (it stays on its way in their game, and the next
  settle sends it late). Views have a budget of 16, 8 a second; a view past it is answered closed. A settle names at
  most 4096 lacking moves and 2304 late ones. What a settle puts right counts against the settler's share of the
  container log, and what a claim takes back against the share of the friend who put most of it. A host's listing is at most 1024 stacks.
- *Shortfalls.* The host's game applies friends' takes as loot. One its container held fewer of than taken (its world
  changed unreported: a script, a load the server didn't know of yet) goes back as `kReportStorageShort` (70), the
  container is listed again, and the server sends the taker a `kShort` refusal for what was missing and corrects the
  take in its log (and the session file) to what was there, so a later settle puts back only that much: a friend
  who loads a save from before a short take has the chest get back what it gave, not what they asked for. A load that
  kept the take unanswered (the save's `STOR`) matches the corrected number to it and takes the difference back from
  the player (`corrected=`; only a move kept with a save is matched to a smaller number, so an older take never pairs
  with a newer one). A take by nobody (a settle's) the host's chest held less of stays in the log as numbered: there
  is nobody to give the rest back to, and the server logs "held N fewer". A container whose
  inventory the host's game hasn't made yet (never loaded there) is neither listed nor applied to (it waits).
- *Storage nobody keeps yet* (the host hasn't been near it since the session began) is ordinary loot while the rule is
  on, as with the rule off: moves there go between the copies. A friend's move at a container in the moment the host
  claims it can still reach the host's copy as ordinary loot (the claim race); the listing is as of a ledger number,
  so it counts in what was numbered before it. What friends put in it before the claim comes back out of the host's copy
  at the claim (`StorageBook::BeforeClaim`, numbered as takes by nobody right after the owner is told and before
  anyone views it): for each item, what the friends' moves there added net, no more than everyone's moves there
  added (the host's own takes, or others', took some) nor than the listing holds. Those items are still in the
  friends' own copies (their stash, set aside while they view the host's), or back in a world they loaded from before
  the put, so the host's copy must not hold them too: a friend who put, quickloaded and put again before the host
  came near could otherwise take them all out after it (the fourth review's loop). A put and a take of the same items
  before the claim cancel out, so nothing of the host's is taken. No move before the claim (the claim's `since`) is
  undone by a settle afterwards; the friend's game doesn't call one lacking. The server logs "claimed: N items
  friends put in it before go back out".
- *The host's workbench (protocol 60).* One pile of building materials at the host's settlements: a workbench of a
  settlement the host owns is listed like any storage (LootScope's `sharedBench`: a workbench is per player unless
  shared storage keeps it), so whatever either player scraps or stores there is there for both, and a build or a
  craft by either uses it up once. Where the engine reads components (1.11.240, by RE): workshop mode builds its list
  in a temporary container of its own (`Workshop::RefillSharedWorkshopContainer`, 2194977: empties it and copies in
  the workbench, the benches its supply lines reach and the player) as it starts and after each build or scrap; a
  crafting menu's gather (`WorkbenchMenuBase::UpdateOptimizedAutoBuildInv`, 2224955) fills `sharedContainerRef` the
  same way from the station's workbench (`GetWorkshopContainer`). A build takes each component with
  `Workshop::RemoveItemFromWorkshopContainers` (2195117: a real `RemoveItem` from the workbench, then the supply
  benches, then the player), a craft from `sharedContainers` (2224960), and a scrap or a build's leftovers are added
  to the workbench (`ScrapReference`, 2195125). Every one is an ordinary inventory change at the real workbench, so
  the view is the container menu's: nothing is linked to a workbench, placed on a grid or given to a workshop
  script, and no copy is anything but the workbench's own inventory.
  - A friend's game opens a view of the host's workbench as its workshop mode starts there (`WorkshopModeEvent`) or a
    crafting menu opens beside it (ExamineMenu, CookingMenu, PowerArmorModMenu, and Automatron's RobotModMenu, an
    ExamineMenu by RTTI with the same gather, since protocol 62: the first workbench among the menu's
    `sharedContainers`, looked for 2 s), and closes it as they end. Its stash's shared stacks are set aside, the true
    copy is shown in their place, and after each change to the copy the engine's own list is filled again (the
    refill in workshop mode, the gather on the main thread for a crafting menu), so the list is never stale. The
    engine's takes and puts at a watched workbench (not the player's own transfers, which are loot already, nor a
    friend's applied change) go out as moves while the view shows it, checked by the server as any. A view the
    server closes (the host away, stale after its load) ends at once with a notice: workshop mode and a crafting
    menu are never closed under the player; they build from their own stash meanwhile. A view refused is asked again
    after 5 s, doubling to 60 s. A save or a load ends the view and it opens again after.
  - A refused take (the host's workbench lacked it: a race, or the copy was stale) is paid by the friend: first from
    their own stash at that workbench (set aside for the view: `stashPaid=`), as their game's build would have used it,
    then from their inventory. A refused put is given to the player.
  - A build neither can pay for is taken back (the maintainer's decision: a refund and a notice, not a piece that
    stands short of paid). The friend's game can do that because it asks before anyone else has the piece: with the
    shared workshop rule on, the piece their workshop mode places at a workbench they view is asked of the host only
    once the takes for it are answered (`Storage::BuildPlaced`; WorkshopSync keeps the request back: `requestsHeld=`).
    The engine gives no link between a placed piece and its takes, so the takes at the workbenches workshop mode reads,
    the puts there (a build that uses junk breaks it down and puts the leftover parts in), and the player's own things
    the engine used up in that moment (for what the workbenches lacked) within 250 ms of the placed event, either side
    of it, are the piece's. Once none of them is unanswered: all given, or what was
    refused covered by the stash and the inventory, and the request goes out (the build is a quarter of a second and
    one round trip later in the other games); something lacking, and the piece is removed as a waiting piece is at a
    save, its request closed unasked, so no other game ever builds it. Then everything goes back where it came from:
    what the true copy gave is put back into it as a put of the friend's (their inventory, if the view has closed),
    the stash and the inventory get back what they paid, the engine's own use of their inventory is returned, the
    leftover parts go out of the pile again as a take of the friend's (out of their inventory for what the pile no
    longer shows, or if the view has closed, and for a refused put's parts given to them: the junk they came from is
    returned whole), and one notice says so (`storage.build_short`, in place of the refusals' own; `buildsTakenBack=`).
    All of a build's takes are returned before its puts are taken out, so a build that broke its junk down whole and
    then took what it needed out of the parts it put in leaves the pile as it was, whichever order the engine used.
    The take-back's own moves, and the server's answers to them, are kept apart from the next piece's (answers come in
    the order the moves were reported), so a refused take-back move is never taken for a new piece's identical take.
  - What still stands short as before, counted in `usedUp=`: a take answered only after 3 s (`buildsUnsettled=`; the
    request is never kept longer than 4 s), two pieces placed within the same 250 ms (whose the takes were can't be
    told), a piece placed within the same 250 ms as the friend's own scrap or store there, the engine's own way
    (`Storage::OwnScrap`: its yield goes into the pile just like a build's leftover parts, and taking it out with the
    build would lose the player's own scrap; also `buildsUnsettled=`), a piece wired meanwhile or held in the player's hands for the whole 3 s (`buildsKept=`), a shortfall the
    host's game finds only later (`kShort`), and a build with the shared workshop rule off (the piece is the friend's
    own report, with nothing to keep back). A save inside the wait asks at once and forgets the rest.
  - A friend's change at a watched workbench is made in our copy by Storage itself (`Storage::ApplyAtBench`, the same
    guarded change as the view's own), never by a console `additem`/`removeitem`: the console's change reached
    ContainerWatcher outside the mark that tells it from the engine's, so each game reported the other's change back
    as its own and the two fed each other (found on the rig: a put grew without end, a take ran down to a refusal).
  - Out of a session no Frame() runs, so a disconnect fills workshop mode's or the crafting menu's list again there and
    then (the view's end puts our own stash back in the copy).
  - The host's game reports its own engine and script changes at a workbench it keeps (its builds, its scraps, the
    day's production) as the keeper's own moves; it flushes its own pending loot before each listing so a move sent
    after it can't count twice.
  - A friend's own game's changes there are never the session's: what its scripts add or take (the day's food and
    water production, workshop scripts: the game's Papyrus `AddItem` and `RemoveItem` functors are hooked, vtables
    1563821 and 579181, slot 1 checked before it is written, to mark the thread) and what another container moves into
    it are kept local (`StorageView::Client::Local`): an add goes into the set-aside stash, a take is put back and
    paid from it (`localKept=`, `localUnpaid=` for a take the stash lacked). So each game's production stays out of
    the true copy, and the host's is counted once, as the host's own.
    A friend who owns the same settlement in their own save: with the shared workshop on (the default) their game puts
    none of the host's pieces' worth on its workbench there (`WorkshopNumbers::WithoutHosts`: the figures are the host's), so
    their day's production counts their own world's pieces alone. With it off, the host's pieces count in their settlement
    as any friend's do ("A friend's pieces count in your settlement"), so they produce twice: in the host's pile, and in
    the friend's own world, into the stash set aside for them. Intended: with the shared workshop off each world's
    settlement is its own, and what it makes stays in that save.
  - Weapons and armor stay per player as in any storage. A workbench the host doesn't own, or hasn't been near this
    session, stays per player. Tested without the game in `tests/StorageBenchTests.cpp`.
  - *The host's supply lines (protocol 62, src/game/SupplyLines.h).* Every one of the engine's gathers reaches a
    settlement's linked workbenches through `Workshop::AddOtherContainers` (2195029, `(list, location, excludePlayer)`):
    `BGSLocation::CollectLinkedLocations` (2199664) walks the settlement location's links of the caravan keyword
    (global 4797310; every location reachable, its own left out), each linked settlement's workbench is added from the
    workshop list (`GetWorkshopContainer`, 2195187), then the player unless excluded. It is called by
    `Workshop::CollectLinkedWorkshopContainers` (2195116, +0x178: workshop mode's list, a build's takes, the resource
    counts) and by the crafting menus' gather (2224943, +0x426). A settlement's location is the engine's
    `Workshop::FindLocation`: the workbench's current location's ancestor with keyword 4797293
    (`FindLocationWithKeyword`, 2199627). Those links are each save's own, so a friend's game used to find its own
    world's supply benches, holding its own stash. Now the host's game, every 10 s, asks its own `AddOtherContainers`
    which workbenches its lines reach from each workbench it keeps, keeps those of settlements it owns (listing any
    not listed yet, from afar: a workbench is persistent), and tells the session what changed (kReportBenchLinks 79,
    in its engine's order, the order of the engine's workshop list, which its own builds take in; at most 64; the server keeps a table only from the workbench's keeper, relays it as kBenchLinks 183 and
    sends it with the welcome after the owners, and forgets a keeper's lines, telling everyone, as its world goes
    stale or it leaves). A friend's game viewing the host's workbench views the workbenches its lines link too (each
    a view like any: its own stash set aside, the true copy shown; one a friend's game keeps or nobody keeps is left
    out). The server sends a player a burst of 48 views' contents, then 8 a second (and the session a burst of 192,
    then 32 a second), and answers one past that closed, so the first 32 links are viewed, enough for a network players
    build (the rest stay the friend's own, as their world's lines are), one opening every 250 ms, and one the server closes is tried again quietly (no notice while the workbench's own view stays) after
    5 s, doubling to 60 s until its contents come (SupplyLines::Views); and both calls to `AddOtherContainers` are hooked (one 14-byte stub, the call bytes checked first): for that
    settlement's location the list after the workbench is the host's linked workbenches in the host's order, then the
    friend's own world's other linked workbenches (their own stash, as before), then the player. So a build takes from
    them in the host's order, each take a move at that workbench the server checks; a refused one is paid from the
    friend's stash there. A linked settlement is mostly far from both players, its workbench not loaded in either game
    (LootSync's `Loaded` says no: seemingly in no cell), and every change at a workbench shared storage keeps goes in there and then all the
    same (`World::FromAfar`, Storage::WatchesBench): the host's game takes a friend's take out of its pile at once, as
    its engine's own supply-line builds and the day's production change it from afar, and the friend's view shows the
    host's changes there as they come. Before, they waited for the workbench to load, which a supply line never needs:
    the server's book had the take while the host's pile still held it, so it could be used twice (the rig). The
    host's own workshop mode or crafting menu, open at a workbench its lines link others to, is gathered again after a
    friend's change at any of those, far or near (SupplyLines::HostListChanged: its own `AddOtherContainers` asked at
    most once a frame, only when such a change came). Before, only a change at the workbench itself refilled it, so
    after a friend's take at a far link the host's list still counted what was gone (the rig: 21 shown, 18 left), and
    a host build from it took fewer components than it cost (`RemoveItemFromWorkshopContainers` takes what is there). A
    container menu opened meanwhile ends every view first. The host away closes every view and
    forgets the lines, so the friend builds with their own. `storage bench` lists the supply views (`supply=`) and, on
    the host, its own lines (`ourLine=`); `storage status` counts `supply=`, `linkedHeard=`, `linkedSent=`,
    `linkReports=`, `supplyGathers=`.
- `net status` and the dev channel's `storage` show the counts (`inFlight=`, `settling=` 1 until settled, `lacks=` kept,
  `setAside=`, `views=`, `shown=`, `refusedTakes=`, `refusedPuts=`, `shortTakes=`, `unanswered=`, `unsent=`,
  `overflow=`, `lacking=`, `lacksDropped=`, `settles=`, `late=`, `settlingClosed=`, `corrected=`, `takenBack=`,
  `usedUp=`, `givenBack=`, `closedByHost=`, `unmatched=`, `listed=`, `shorts=`, `listPutOff=`, `ownRefused=` which
  must stay 0; `bench=` the workbench viewed and how, `benches=` those known, `localKept=`, `localUnpaid=`,
  `stashPaid=`, `buildsFollowed=`, `buildsTakenBack=`, `buildsKept=`, `buildsUnsettled=`). Each kind of notice shows at
  most once every 2 s. The server's "storage undid" line carries the run's
  total.

Picked plants (flora) are harvested in every game: TESHarvestEvent's ItemHarvested, by our player, of a
shareable ref, goes out as a pickup (kReportPickup, no new message). A receiver whose ref is flora runs
`<ref>.setharvested 1` (once: one harvested already is left), never disabling it, so it grows back on its
own schedule; a joiner or a reloaded game gets it through the world state's pickups. `flora=`
sent/applied.

Activators (buttons, switches, levers, a sink) a friend presses are pressed in our game by their
stand-in, not our player, so a script that acts on whoever pressed it (rads from a sink, a teleport)
acts on the stand-in. Without the stand-in here the press is refused (`acts=` sent/applied/refused);
the door or lock it drives arrives as its state.

Which open states are shared (src/game/DoorShare.h, SharedGates.h, ScriptDoors.h; docs/script-doors-survey.md):
- a plain door a player opens, and a door whose scripts are all on `DoorShare::QUIET_SCRIPTS` (ChainedDoor's
  53 chained doors, DefaultRefOnActivate, DefaultRefEnableLinkedRefOnActivate...: scripts that act only on
  activation or on the lock, which the engine's `SetOpenState` in a friend's game doesn't raise, and never
  move the door themselves); `DoorShare::NEVER` keeps Mass Fusion's out. Not a load door's (a door to another cell,
  one with a teleport: an interior's, a Vault's, a workshop's; `DoorShare::SharesOpen`, `Facts::loadDoor`): its
  opening is its user's going through, the door swinging open as they leave and shutting behind them. Shared, a
  friend's copy played the same animation in the friend's game, and the game takes no activation of a door while it
  moves, so the friend's "Enter" was greyed out until it had run (and again as it shut): players went through one at
  a time, seconds apart, five players half a minute at a door. Now any number go through at once, each in their own
  game, and a friend's word on a load door's open state (from a game before this, live or in the world state) is not
  applied, as nothing here reads one. Its lock is still shared: one a friend picked, one a quest stage unlocks, read by
  the poll below when it has a lock (`DoorShare::Polled`). Players at a door together stand in each other's way: the
  engine's activate pick stops at the first body under the crosshair, and a friend's stand-in takes no activation
  (`Puppets`: no prompt, nothing done), so a first E often landed on the friend in front of the door, or overlapping
  our own body (a stand-in that close is walked through), and did nothing. Our E on a friend's stand-in now goes on,
  the next frame, to the door our look meant behind it: the first door whose world bound the look's ray (from the
  camera) passes through, within the engine's reach of our eye (`PressPast::DoorAlong`), activated by our player as
  their own E would (`ActivateRef`: its lock, its scripts and its teleport are the engine's). Every door, load or
  plain, whoever stands in front. The dev channel's `presspast [on|off]` switches it and counts presses on stand-ins
  and those that went on to a door;
- a plain door an NPC our game runs opens near our player (TESActivateEvent names the NPC; `NpcSync::RunsLocally`,
  not a load door, within 1200 of our player, else the friend refuses the report): watched for 30 s, so the
  friend's door opens and closes as their copy of the NPC, whose AI is off, walks through. `npcDoors=` counts them;
- a two-state gate (an activator run by Default2StateActivator, or by one of `SharedGates::CHILDREN` that extend it:
  Med-Tek's lab doors, Jamaica Plain's treasure gates), with nothing beside the script but `SharedGates::SIBLINGS`
  (scripts that act on activation only): set in a friend's game by calling that script's own `SetOpenNoWait`;
- a plain door a script opens, closes, locks or unlocks (a quest stage that unlocks the way, a trigger the player
  walks into, a script shutting a door behind them): every loaded plain door (and plain load door with a lock, for
  its lock only) is read every 500 ms
  (`DoorShare::POLL_INTERVAL`, WorldSync's `PollDoor`), whoever changed it, by a sweep that reads 32 a frame
  (`DoorShare::POLL_PER_FRAME`; `doorPollUs=` last/most per frame) from 2 s after the door loads
  (`DoorShare::LOAD_SETTLE`). The loaded doors are the game's load event's (TESObjectLoadedEvent, which names few of
  them: on the rig three of nineteen in Corvega's plant, none in Sanctuary on coming back) and those of a walk of the
  loaded cells' reference lists (the interior, or the grid's attached cells and the worldspace's persistent cell,
  where the load doors are), 256 references a frame with a second's rest between passes (`DoorShare::Walk`,
  `FIND_PER_FRAME`, `FIND_REST`, WorldSync's `FindDoors`; `doorsFound=` found by the walk / passes), so a door in a
  cell loaded later is on the list within about a second. The poll and the walk together spend about 300 us of a
  frame at most (`DoorShare::POLL_BUDGET`, `DoorShare::Budget`; not exact, as a door read or a walk chunk under way
  is finished): the poll looks at the clock every 4 doors and stops once the budget is spent, and the walk then waits
  a frame, or reads half its chunk past half the budget. A walk that waited reads 32 references the next frame even
  if the budget is spent again (`FIND_MIN`), so on a cell whose poll spends the budget every frame the doors are
  still found, only more slowly (seconds a pass instead of a fraction of one). `doorBudgetHits=` counts the frames
  that went over the budget. A door's first read, and its first after it loads again, is where it stands and is not
  reported (the save's doors would fill the world state); a change is, once our player is within 1200 of it
  (`DoorShare::REPORT_REACH`; a gate's `SharedGates::REPORT_REACH`), else kept until they are (`DoorShare::OnLook`;
  `polledDoors=` put on watch / loaded, `reportsHeld=`), and no reference is reported more than 8 times at once and
  then once every 2 s (`DoorShare::Pace`, `reportsPaced=`: a door a script flips over and over, or two games'
  scripts fighting over it). A friend's state taken is what our watcher holds as said, with ours for what it leaves
  out and no open state where we read none (`DoorShare::Heard`), so nothing goes back. A friend's live report refused as it came (their stand-in more than 1500 from the door, or
  not placed yet: right after a welcome or their loading screen) is kept, the latest of each door, and offered again every
  500 ms for up to 60 s (`DoorShare::Refused`; `refusedDoors=` kept / taken later / given up): the server kept it, and
  nothing else would bring it here again before a world state;
- a door only a quest stage opens (Vault 114's gear door): the stage is shared (ScriptDoors).
- the invisible wall in a doorway that a script takes down with the door (src/game/BlockerShare.h): a plugin's
  CollisionMarker (base 00000021) that a friend's game disabled is disabled here too, one way only (a wall put back up
  is never said or applied, so it can never shut anyone in). It rides the door machinery above as a reference's state
  (open = yes: the marker is disabled; no new message, the server's table and a joiner's world state as a door's):
  the walk lists the markers that stand (`BlockerShare::Polled`), the poll reads them while loaded and once more when
  down (no 3D then), reports the coming down once (`blockersReported=`), applies a friend's with `Disable`
  (`blockersOpened=`). Found with Grandchester Mystery Mansion (Nuka-World): DLC04Grandchester's stages 11, 13 and 18
  unlock and open a door and disable DLC04_ParlorBalconyCollisionRef, DLC04_FireplaceRoomCollisionRef and
  DLC04_UpstairsHallCollisionRef, a quest each game runs for itself (not shared with sQuests = story), so the friend's
  door was open in the host's game with its wall still up. A live report is judged against the thing's own cell (the
  sender in that cell, within 1500), not only our player's (`RemotePlayers::PositionIn`), and a refusal says why.
Not shared: elevators and their cars, load elevators, a load door's open state (its lock is), automatic doors, doors whose script answers OnOpen (an ambush,
a stage), blocks activation or opens the door itself, the Mechanist's lair doors (their controls' state is each
game's), the track system's doors, Pulowski shelters, and the story's (Vault 111, Mass Fusion).

World traps (src/game/Traps.cpp, rules in src/game/TrapRules.h; protocol 50) are spent in every game: a
mine (a placed grenade projectile, PGRE, whose projectile explodes), a tripwire (script TrapTripwire), a
tension trigger on a door or a container (TrapTrigTension), a trap proper (TrapBase and its children: a
grenade bouquet, a gun trap, an IED, a flamethrower, an electric arc, a radiation trap) and a Far Harbor
bear trap (DLC03:TrapBear). A pressure plate (TrapTrigBase) isn't: it sets itself again. Neither is a
trap made at runtime (a mine a raider threw, a trap built in a settlement), which no other game has.
There is no baseball pitcher in the base game or its DLCs (it is Contraptions Workshop's, a
workshop-built trap, runtime). Each game watches the traps loaded around its player four times a second
(found once a second within 12000 units): a scripted trap by its script's state (`Object::currentState`,
each listed script looked up by name with `FindBoundObject`, which finds one that extends it too: walking
the bound scripts with `ForEachBoundObject` showed one script of an activator that has two, which one
changing from run to run; an activator with none of them is looked at again once a second until it has
been loaded 10 s, `TrapRules::ClassFinal`), a mine
by whether it is still there (deleted, disabled or freed while its cell is attached: gone). Only a trap
seen armed, once it has settled (loaded, its player in the world, 2 s: a Far Harbor bear trap placed shut
reads open until its OnLoad shuts it), is reported: going off, disarmed, or gone (a mine our player activated in the last 3 s was
picked up: kTaken; a bear trap that snapped and then went was taken). Each kind's states, read from the
scripts on 1.11.240 (tools: the pex dump of `Fallout4 - Misc.ba2` and `DLCCoast - Main.ba2`):

| Kind | Armed | Going | Fired | Disarmed |
|---|---|---|---|---|
| tripwire | Active | Busy | Inactive | Disarmed |
| tension trigger | Waiting | Busy | triggered | Disarmed |
| trap (TrapBase) | Idle | | warn, TrapFired | Disarm |
| bear trap | Open | | Busy, Closed | Disarming |

The server keeps the first report of each trap (a take still replaces a spring or a disarm:
`Protocol::TrapSupersedes`) from a player within 16000 units of it for a spring, 1024 for a disarm or a take (done
standing at it), in the same space and where the session first had it, passes it on at once (kTraps, live),
and sends the list (kTraps, not live) to whoever joins or loads, before the world state; it is in the
session file (layout 34). A receiver does a state to its trap only while that is armed and has been
loaded, and its player in the world, 2 s (the script's OnLoad first): set off as it went (a mine's
explosion placed as a friend's is, its copies of NPCs other games run made ghosts; a tripwire's
`Trigger()`, which sets off what it is linked to; a tension trigger's `triggered`; a trap's `warn`; a bear
trap's `Disarming`, which snaps on nobody) when the report came in the last 3 s and names where ours is
(within 512 units); otherwise spent quietly through its script (Inactive, Busy and destroyed, TrapFired
and destroyed, Disarming; a mine disabled). A disarm is done as the trap's disarmed look, never its
disarm function, which gives the disarm's reward and XP to whoever's game runs it. A take disables it.
What that does in the receiver's game is in the session already, so it isn't reported back. A mine's warning
(2026-11-01, a Nexus report of mines going off at once for a joiner, without the beep): the engine starts a mine's
countdown when an actor comes within its proximity (times `fMineExteriorRadiusMult` outdoors), at the record's timer
plus `fMinesDelayMin` for our player (1.5 + 0.2 s for a frag mine, beeping all along) and at `fMinesDelayMin` alone (0.2 s)
for anyone else, a friend's stand-in among them. Measured on the rig with the probe below, both ways: the walker's mine
started its 1.7 s; the friend's copy started 0.2 s later, as the stand-in arrived, ran 0.2 s and went off 1.3 s before
the walker's, and its report set the walker's off 0.5 s into the warning: each player heard a blip and the blast came at
once in both games. So a mine whose countdown starts here with a friend's stand-in in its reach (and no other actor but
our player) is given the walker's countdown, less what it ran (`TrapRules::MineCountdown`, looked at each frame, as 0.2 s
is a few frames; `countdowns=`): on the rig both games then beeped the whole 1.7 s and went off within 0.1 to 0.2 s of
each other (whichever came first of our own countdown and the walker's report), in both directions. One an NPC may have
started (a raider, a copy of a friend's NPC, a companion in reach) keeps the engine's, as in every game. A trap's
activation is no longer pressed by the presser's stand-in (`acts=` refused): that disarmed our copy and
gave our player the XP. For 8 s after a trap went off in our game, explosions within 1500 units of it,
and any at a mine we watch, are the trap's (`Traps::Claims`): WeaponFire's explosion watch doesn't
report them as our player's, or they would go off twice. While a trap set off for a friend's goes off,
our copies near it stay ghosts (BlastShield, renewed each look). A mine picked up was not shared before:
the pickup pairing matches the activated reference's base (the mine's projectile) with the item added
(its weapon), which never match. `traps=` watched/known, `sent=`, `got=`, `live=`, `quiet=`,
`disarmed=`, `taken=`, `blasts=` (explosions left to the trap), `countdowns=` (mines a stand-in set counting, given the
walker's countdown); the dev channel's `traps` lists the watched ones, `traps <ref>` says how one was classified, and
`traps probe on|off` logs each watched mine's countdown, countdown sound and the actors near it each frame while it counts.

The Prydwen (src/game/ScriptDoors.h, with Vault 114's gear door; 2026-10-27, a Nexus report on 0.9.2 of a friend who
didn't see it arrive): its arrival is the story's. Out of Time's 130 (set when "Sanctuary" starts, Preston's talk after
the museum fight) enables a flyover effect (MQ201FXPrydFlyoverRef 0019537C, persistent, full LOD) whose script flies
the airship across the Commonwealth to Boston Airport over some minutes and at the end (or when it unloads, the player
waits or travels) sets BoSEnable's 15, which enables the airship moored at the airport (the marker BoSPrydwen
00184FD9, whose enable-parent children are the airship's parts), then disables itself. With `sStory = shared` a friend's game sets Out of Time's 130 too and plays its own flyover once its
player is outdoors; with `own` it doesn't (the stage is the story's: it also sends Preston's group off); either way a
game's moored airship appeared only when its own flight ended. So BoSEnable's 15 is shared through the session's quest
stages like the vault door's (reported by the game whose flight ends first, or by the host's at its welcome if moored
already; kept by the server for late joiners): BoSEnable is an internal start-game-enabled quest QuestSync never
shares, 15 only enables the marker, and a persistent marker is enabled from anywhere, so the friend's stage is set at
once, with no wait for loading (`Door::loaded` false), unless that game's own flyover is in the air (the effect 0019537C
enabled, with its 3D: `Door::effect`, `Look::busy`): then it waits, logged once, as the effect's script sets 15 itself at
the end of the flight or when the player waits, travels or goes indoors, and set sooner the moored airship would stand at
the airport while the flying one is still crossing (both players leaving Concord together). A friend whose story is behind sees the airship moored before
their own Brotherhood quests, as the game orders it anyway (the flyover follows Concord, long before Shadow of Steel,
which takes the airship as there; nothing in the game reads BoSEnable's 15 or the marker: the only conditions on
BoSEnable are Liberty Prime's scribes' packages, for its 20 to 40); their own flight later sets 15 again, which
BoSEnable (no repeated stages) ignores. The flyover effect itself isn't shared: its script plays once a game and never resets,
so enabled again after its flight it would hang in full LOD over the airport.

Remote changes are applied only while the player is in the world (no loading screen, not at the main
menu) and to loaded references; everything else waits and is retried.

| Feature | How |
|---|---|
| Deaths | TESDeathEvent -> ReportDeath; receivers run `<ref>.kill` when loaded. Of an NPC another game runs, the server believes the runner, the host's game about one dead in its save (found dead), and a player fighting it: one who reported its health, asked to take it over, or whose game ran it until it changed hands, within `Options::deathGrace` (10 s; the takeover itself is refused for `Options::takeoverCooldown`, 5 s, after the NPC changes hands or its runner claims it again with a hit). Our kill's death event asks to take the NPC over first (a grenade's blows name no attacker), and the host's found-dead check leaves an NPC still falling, or hit by our player lately, to its death event for up to 15 s (`NpcHold`). The runner's report can name the friend whose blow killed the NPC there (`ActorDeath::killerId`), kept only when that player was fighting it (see "Kill feed"). Others are dropped, with a log line at most every 10 s |
| Health | The game that runs an NPC reports its health (a fraction of max) after its hits and whenever it changes by anything else, at most every 250 ms (`HealthShare`: a fire, a burn, poison); receivers set their copy to it. Since protocol 79 the report also says the maximum in points, for the log alone: a copy whose own maximum stands apart is said once (`CopyHealth::Maxima`, `copyMaxima=` now/said). A hit on a copy goes as the damage it did (`kReportDamage`, protocol 40: `CopyHealth::Book::TakeOurs`), which the game that runs the NPC takes off; only it applies it. Since protocol 56 (docs/HEALTH-SYNC.md) each such damage is numbered and the server sends it to the runner alone, by its own table; the runner answers it (`DamageAnswer`: applied, or refused and why; the server answers itself for one the session has dead, nobody runs, or the sender runs), and the hitter's copy keeps the drop until the answer comes: a report raises a copy only to the runner's word less the hits still unanswered (`CopyHealth::Book::InFlight`), however long, a refused hit is given back at once and logged (`copyAnswers=`), and one never answered after two minutes as lost (`copyLost=`; the server answers for a runner that leaves). The blow that kills a copy goes as damage too (`CopyHealth::Book::Fell`, `copyFalls=` booked/sent): at least all the copy stood at, so the NPC dies in its own game. A copy only down (essential down, bleeding out) is no fall, and one killed here for another game's word (the session's console kill) none of ours. Only living copies were checked before, so a killing blow sent nothing, and the copy's own death report, at the end of its fall, came too late for the server to believe once the fall outlasted `deathGrace` (a Mr. Gutsy killed by the host's companion fell for 10 s and stood on at 6 health in the game that ran it). Up to 0.10.0 a hit was written off a second after it was sent, so one dropped anywhere on the way was healed back by the runner's next report. Before, a copy reported its own health, which healed off the NPC whatever its game had taken since the copy last heard (a Molotov's fire). A game that comes to run an NPC (a takeover, a claim, back from a load) reports its health at once, at most 16 such reports every 250 ms (`healthShared=` sent/of them first readings): a takeover's claim leaves a frame ahead of the hit's damage, which the old runner then drops, and a host back from a death's reload runs its NPCs at its save's health. The server keeps the last report of each NPC hurt in the session and sends it with the world state to a game that joins or loads (protocol 57, `NpcHealths`, see Catching up). Only a throw's blow on a copy is left to the NPC's own game (`CopyHealth::OwnersToDeal`): an explosion's exactly when that explosion goes off in the NPC's own game too: our game decides once per explosion what becomes of it (`RemoteEdits::BlastLog`: reported by a throw's watch or a destructible object's, a destructible object's own that goes with its wreck, a world trap's that every game sets off, or ours alone), and a hit judges by the explosion that reaches it (`WeaponFire::BlastAt`, deciding one the 100 ms scan hasn't looked at yet) and the owner's player's distance from it by the receiver's own rule (`RemoteEdits::DealtThere`, `copyBlasts=` there/ours). Before, the hit went by the watch alone: a missile that hit a copy over 6000 units from our player, never reported, was dealt in neither game and healed back by the owner's next report, and at the watch's edge the hit and the scan could disagree. A throwable's too but never one with a weapon in hand that is no throwable, and the fire a Molotov leaves for 20 s after. In 0.9.0, as players reported it, gun hits on copies were taken for throws (how their hit events read on this runtime is not verified yet: `CopyWatch` now logs the flags), so only the game that ran an NPC hurt it, and a melee hit, which claimed it, moved that game to the hitter. Since 0.29.0 a damage also says whose blow it was in the sender's game (`ActorHealth::byKind` and `by`, `Protocol::BlowBy`: its player's own, its player's companion's, or another NPC it runs, with that NPC's session id): a blow of an NPC that takes the last of the health kills it in the runner's game naming the runner's copy of that NPC (`Actor::KillImpl`), and the death is reported as the friend's kill only for their player's or their companion's blow (`NpcHold::CreditOf`, as `CopyHealth::Credited`), never a settler's or a ghoul's. Before, every relayed blow was the friend's player's, and a raider the friend's ghoul killed was reported as their kill. An NPC down in its runner's game (essential-down or bleeding out: a protected NPC knocked down by a non-player's blow, an essential one, a companion downed) is sent on with its states (`ActorState::life`, since 0.29.0), and its copies lie down with it and get up with it (`CopyDown`, `Puppets::SetNpcDown`: essential and no bleed-out recovery while it lies, the copy's own essential state put back after). Before, no state of a down NPC was sent, and its copies stood and fought (Scribe Haylen, down in the host's game, fought on in the joiner's). A throw's or a mine's blow is still dealt by the NPC's own game (above) and credited there as before; workshop turrets fire in every game and send nothing |
| Container loot | TESContainerChangedEvent player<->container -> resolved in the next frame on the main thread; shared moves (LootScope) -> ContainerChange; the server numbers it and echoes it to everyone, including the sender; receivers check the scope again and `removeitem`/`additem`, in order per container |
| World item pickup | TESActivateEvent (player) paired with container event old=0,new=player (its ref is 0) -> RefPickedUp, with where the item lay as it was activated (its cell or worldspace and position; a picked plant's, where it grows); the server names the picker (the sender, never the report's claim). A receiver takes a friend's pickup as live only with the picker's last state within 2048 units of our copy of the item, in its cell or worldspace (or of where their game had it, when we have no copy: `RemoteEdits::PickupNear`); one not near, or with nothing to measure, is taken as a catch-up's (no weapon or armor, `LootScope::CatchUpTakes`), as the session's record of it would be at our next load (`pickupsFar=`, logged now and then). A world state's pickups name no picker and are catch-ups as before. Receivers disable the ref, only while it is in the world (a persistent item's ref stays itself in the inventory that took it, ours too: OwnGear kTakeLoose). One the engine names an inventory for (ExtraReferenceHandles: the local player's, a container's, an NPC's) is left there and the pickup dropped; one in no cell and no inventory (being loaded or moved) stays pending and is tried again for 30 s (OwnGear::PICKUP_WAIT), then dropped |
| The player's own gear | every inventory or equipment change the session makes for a friend's game is judged where it is made (src/game/OwnGear.h, Equipment::MayChange): stand-in dressing only on a stand-in, an NPC copy's only on a mirrored NPC, a frame emptied only if this game placed it and our player isn't in it, a pickup only off the world, loot never onto a stand-in, and none of them ever onto the local player (refused, logged, counted in `net status` as ownGear ourPlayer=). The counts start again with each session's welcome; the log takes up to 100 alarming refusals (our player, what they hold, the wrong actor, someone's own frame) and, on a budget of their own, 50 benign ones (gone, in an inventory, in no cell), so a join's catch-up can't hide the first. `inventory` (dev, read only) prints the player's stack and item counts, a checksum of every stack, the Pip-Boy (worn or not), caps and what is equipped, to compare before and after a join |
| Item work waits for a settled actor | every item change the session makes to an actor (a stand-in dressed or emptied, a mirrored NPC dressed, a throwable put in a hand, a power armor switch-in) waits until the engine has the actor ready and quiet (src/game/ItemWork.h, `Equipment::ReadyForItems`): its 3D loaded and unchanged for 250 ms, its AI process made, its cell attached, and the last item work on it 200 ms behind. The engine queues work for the actor on each item change (`TaskQueueInterface::QueueInventoryItemStackUpdated`, which attaches the item's enchantment visuals) and runs it a frame or more later; a stack taken out before then (the base outfit the engine puts on a stand-in as its 3D comes in, which `Equipment::Apply` empties) is gone when the queue reaches it. A joining game crashed twice in that queue (null call in `AttachEnchantmentVisuals`, an actor of ours on the stack, once as the host's Out of Time was caught up and the stand-in dressed in the same frame its 3D came in). A change that waits is logged once for each stretch of waiting ("deferred"); a stand-in is dressed again by its own frame loop, a mirrored NPC by `NpcSync::RetryWears`. The same gate holds for a friend's loot caught up into a corpse or an NPC (`LootSync::World::ReadyForItems`, a change that waits is tried again by the loot's retry sweep, in order), the take-back of a friend's rack copy from an NPC, and a mirror's power armor give-back after its exit (`MirrorFrames`, a few frames later). The host crashed in the same queue as a friend joined (the friend's loot is applied by `removeitem` and `additem` to an actor whose cell the game holds but whose 3D has just come in or is not there) |
| Quest stages | poll each quest's done stages (`TESQuest::stages`, a stage's done bit; src/game/QuestStageLayout.h) twice a second for side quests (type 7), and the main story and faction quests (types 1-5, 8+, plus the type-0 faction finales Inst305, BoS302, BoS304, and the game's dialogue quests: type 0, no objectives, named Dialogue<Place> after any DLCnn prefix, src/game/QuestFilter.h, and the few the game files under a shared type, with no objectives and a name with Dialogue within 4 letters of its start: DialogueConcordArea (type 1) and BoSDialoguePoliceStation (type 2: Haylen and Rhys's scenes, which Danse's lines at the police station wait for; a type alone shared it but never counted it as started, so its stages were never reported and the friend's game stayed at its 30 while the host's went to 40); Diamond City's entrance scene opens the gate at DialogueDiamondCityEntrance 32) only with `sStory = shared` (Welcome::sharedStory; the value is read in any case, `Shared` too, and the log says which story the host shares: Config's "loaded" line and the server's "listening" line); never misc, never the other type-0 quests (random encounters, companions, tutorials, dungeons), unless the host sets `sQuests = safe` (default `story`; only with `sStory = shared`, whose gate those quests pass as the story's; the welcome's `SessionRules::quests`, protocol 58; F4MPServer's `--safe-quests`): then the misc and type-0 quests with objectives that src/game/QuestFilter.h SAFE holds are shared too, 117 (Fallout4.esm 59, Far Harbor 38, Automatron 1, Nuka-World 19: Diamond City's and Goodneighbor's errands, Virgil's lab (DN053) and the cult at Charles View Amphitheater (DN019JoinCult), the quest givers' pointers, Far Harbor's own quests, Nuka-World's DLC04MQ03, DLC04MS01 and Power Play with its clean-up), generated by tools/questscan.ps1 -Safe from the game's files by a rule: a quest of the game's masters with objectives, no radiant (RadiantRules.h), no PER_GAME and no companion's by its name, run once or started with the game (or read in the game's files as run once though its flags say repeatable: QuestFilter::RUNS_ONCE, the Wasteland Refrigerator's MS01MiscObj and MS01MiscObjSold, Vault 75's DN143, Virgil's lab DN053 (its start-up hook runs once, and so does the story's MQ206 1200 that sets its 20) and the cult's DN019JoinCult (only DN019 10 starts it), which QuestActors' gate takes as run-once too; Vault 75's created aliases are ID cards, not creatures, so nothing of it pairs), every alias fixed (forced, unique, another quest's, filled by its script, or made at or found from one of those; none from the story manager's event or by its conditions), and no stage that, in its own fragment, a script function it calls (its quest's script through kmyQuest, a parent's, a script a property or local is typed with) or a stage it sets or starts of a quest no friend's game is sent the stages of: not shared by its type, or a radiant or PER_GAME quest (walked as -Moves walks them, and a call through a variable typed with the script of one quest is that quest's; a shared quest's stage reaches a friend's game as the story's anyway), names a companion's affinity (an argument named *Affinity* or CA_*, a call named *Affinity*), calls SetCompanion, DismissCompanion, AddToPlayerFaction, SetAvailableToBeCompanion, SetPlayerTeammate, AllowCompanion, DisallowCompanion, ClearCompanion, ReleaseCompanion or Dogmeat's, or sets a stage of a companion's quest, calls SetEnemy, SetAlly or SetPlayerEnemy or puts an actor in or out of a PlayerEnemy or PlayerAlly faction, calls SetOwnedByPlayer, calls RemoveAllItems or UnequipAll on the player, sends a story event (SendStoryEvent: the story manager starts quests from it with each game's own picks), or starts a quest each game runs its own way, by Start or by setting a stage of one the game doesn't start itself: a radiant, PER_GAME, a repeatable quest or one with an alias each game fills (a friend's game would start it there, unshared: DN123 a Skylanes assault, DLC04DialogueRaiderBossOperators the PER_GAME DLC04RaidCoerce, both left out so; tools/questscan.cs ALLOW_STARTS lets DN054's start of the repeatable DN054Radio through, the Atom Cats' radio station, each game's own as every radio station is); a stage 0 that is a developer's quickstart is not walked (SafeScan.QuickStart: no start-up stage, its fragment moves the player to a marker, and nothing in the game's files sets it: no script that holds the quest in a property, none of its own, its aliases' or a fragment whose owning quest it may be sets its 0 or lets the quest out of reach, followed into the script functions they hand it to with the whole numbers they hand them, a property's from where the script is attached; no scene phase sets it; none reads it by its form ID), so the Detective Case Files' MS07 (whose 0 changes companions) and BoSM04Postquest (whose 0 sets the repeatable DN053) are SAFE's, and StageRules' kDebug row (theirs, DN154's and SILENT's MS05BTapes's 0) never sets such a 0 from a friend's game nor judges a quest's start by it; a fixed, run-once quest it starts runs in the friend's game as the friend plays it, its started stages walked as any (it does not see a scene a stage starts, a timer or event a script waits for, a call through a variable whose type has no script, a quest matched by no property name, or anything else a script changes: MQ00MamaMurphy 700 kills her, a death every game shares anyway); less QuestFilter::DENIED (MQ101, DogmeatQuest, HC_Manager, CZ_Arena, Nuka-World's park bookkeeping: DLC04PowerTracker, DLC04ParkPopulationHandler, DLC04CollectVassalIncomeMiscQuest and its outpost count DLC04MQ04_RaiderOutpostTracker; Far Harbor's Last Plank room, DLC03DiallogueLastPlankRental, each player's own rent; the rule leaves out MQ101, DogmeatQuest and the room, repeatable, by itself, so DENIED is a backstop for them). A stage with a StageRules kPays or kEach row is not judged (never run in a friend's game), and AllowCompanion with neither MakeCompanionIfNoneCurrently nor ForceCompanion is no companion change: so FFDiamondCity08 (Sheffield's Nuka-Cola, kPays) and MQ202NickPostSurgery (Nick's recruit at 90, kEach) are SAFE's (see Companions' quests; MS07cPostQuest stays out: StageRules::SHARED_SETS_EACH). By the maintainer's choice, the quests with objectives whose stages turn a faction hostile or friendly, make the player a faction's enemy or give or take a settlement are shared with the story when nothing else leaves them out (tools/questscan.cs ALLOW_OUTCOMES, 28: DN036, DN049, CZ (the Combat Zone) and FFGoodneighbor07 (the end of The Big Dig); Far Harbor's FarHarborS01, S02 and FF01, Acadia_Institute, ADV017 and CoA_DialogueNucleus, and its endings and kick-outs, objective-less and so SILENT's: MQ06_NukeHandling, MQ06_WindFarmHandling, CoA_Kickout, AtomM01_CombatStop, AcadiaDefense, MQ00 (its kick-out) and CoA_DialogueNucleusEntrance; Automatron's MasterQuest, Lair and Lair_ChangeLocation, SILENT's too; Nuka-World's DialogueSettlement, KiddieKingdomMain, DialogueHarvey, DialogueHubologists, the objective-less MS01SierraAttacks, SafariAdventureQuest, Open Season's RaiderKickout and DLC04MQ05, Power Play, whose guarded SetStages of the raids, the crowd manager and the Nuka-Galaxy ride's power tools/questscan.cs ALLOW_STARTS lets through, and whose clean-up DLC04MQ05Cleanup ALLOW_FILLS takes as fixed, its outposts alias filled by the carried enemy gang. Someone a stage makes available as a companion (Cait at CZ 500, Hancock at FFGoodneighbor07 80: HasBeenCompanionFaction and the message, no recruit) is so in both games; Harvey's 1000 starts the end of his roadside encounter, DLC04REObjectCT03, in each game (ALLOW_STARTS: empty and harmless where it never ran); the Hubologists' sessions, the rads in the extraction chair, the donations, the rank's bonus spells and their objective, stay each player's own: StageRules kOwn rows (kPays's bit; `OWN_STAGES` names them, from the scan's by-hand OWN list, so a skip's log line says "(kOwn)" for one and "(kPays)" for a payment), never set from a friend's, and never a shared reward (QuestRewards::OWN_SESSIONS)): one player's outcome is both players', the chooser deciding for both, and with sQuests = story each keeps their own. Three more lists let some of them through what the rule would still hold them for: ALLOW_STARTS, a quest each game runs its own way that one starts (Safari Adventure's after-quest, the Pack's arena fights, Power Play's raids), ALLOW_FILLS, a quest whose alias fills by a global that comes with the stage (Cleaning House's outposts), and ALLOW_KICKOUTS, a kick-out that turns a named companion on the player too, keyed by the kick-out and that companion's quest (the raiders' kick-out turns Gage, when he was one: DLC04RaiderKickout DLC04COMGage). Their stages that make the player an enemy (SetPlayerEnemy, SetEnemy on PlayerFaction, a PlayerEnemy faction) are StageRules::HOSTILE's, as every shared quest's: a friend's waits while any of that faction is near and is never skipped. A stage that shuts in or kills a player standing in given cells, as the countdown before it warned the chooser, waits while this game's player stands in one (StageRules::TRAPS, Verdict::kTrapWaits; its quest waits, other quests go on) and is set once they are out: the Nucleus's blast doors (DLC03MQ06_NukeHandling 140) and blast (150) in its three cells, so a friend far from the chooser, or joining later from a save inside, is not sealed in and killed before the launch (100) and its countdown, which a far friend gets only once none of the Children of Atom is near (HOSTILE's); the base game's objective-less ones (the kick-outs BoSKickOut, BoSKickOutSoft and RRKickOut, Mass Fusion's DN084 and its final battles, the airport battle Inst307Fight, BoSDansePostGame, MS07cEddiePostQuestLines, DN028, DN117's settlement) are ALLOW_OUTCOMES' too and SILENT's, with the kick-outs that dismiss the faction's companion (Danse, Deacon; the Institute's X6-88 through the story's InstKickOut) in ALLOW_KICKOUTS and StageRules::DISMISSES, and a kick-out's clean-up of each game's own quests (the vertibird rides VFT, the Brotherhood's marshalling BoSMarshal and radiants BoSR*, the RECheckpoint* encounters, the followers' descent packages DN084_Overrides and Inst307FightCompanionOverrides) let through by ALLOW_STARTS. Their stages that move the player or take from them are StageRules rows as the story's (tools/questscan.ps1 -Safe -Rules: DLC04MQ03's flag poles, DLC04MS01's Nuka-Cola Quartz, Diamond City's caps), and those that set another quest's are in SETS_ANOTHER (-Safe -SetsOther); an item one gives is given in each game, as for every shared quest; and none of their stages sets, through its fragment and the functions it calls, a stage that pays (a kPays row): -Safe walks them, and every other shared quest's stages, and StageRules::SHARED_REACHES_PAYS is 0 (MS13MarowskiRevenge 380 sets its own 400, which pays only if 380 is not done). Every game watches them whatever its session's sQuests, so what was done is known when one that shares them begins; a report of one is sent only into a session with both (StageLog::Outbox's safe mark). With them, the quests the rule passes but for their objectives (QuestFilter::SILENT, 135: Fallout4.esm 88, Far Harbor 26, Automatron 8, Nuka-World 13; a place's own quest such as DN035 or DN142, the Castle's waves DN029*, the Prydwen's arrival BoSEnable, the add-ons' fights, the base game's kick-outs and faction outcomes above; the change-location hooks that send a Minutemen request's story event, DN121_ChangeLocation and DN151_ChangeLocation, or start the repeatable DN017 are left out by the same rule; DN053_ChangeLocation is in since DN053 reads as run once, never started from a friend's stage: QuestStartRules::NOT_FROM_FRIEND, as DN123_ChangeLocation; the cult's DN019, which starts DN019JoinCult, is out: its 100 (ResetLocation) turns the cult on the player with no HOSTILE row and disables its boss, each game's own), shared as a dialogue quest is (QuestSync's Unordered: started here once running or with stages done, a stage past only once done here, dropped once it ran and stopped, never named in a notice, no "completed" report), less those tools/questscan.cs denies by name (its DENY_PATTERNS, each with a reason: the game's systems, achievements, patches and tutorials, items and holotapes it hands out, the player's own state, debug quests, ambient chatter and scenes, companions', bookkeeping other quests use, random encounters, workshops) or by hand (its DENY_SILENT, 22, each with why, read in their fragments and the scripts these call: a companion's affinity or greeting, the player's Brotherhood rank, factions' hostility to the player (Nuka-World's Galactic Zone, Vault 118's Pearl), gear or tokens of the player's own (Kent's costume upgrades, the Gauntlet, the arcade), the memory lounger, caravans, the Minutemen's bookkeeping and DN151's tracker), those whose stage stops the quest below a stage that does more (MS07Intro: its 350 stops it below its 400, which starts Nick's case files; a friend catching up is sent the host's stages done before the session lowest first, as the game keeps no order of them, so the 350 would stop it there first; a stage that only fails or completes the objectives and stops is a stop, RRAct3Pickup's 9000, and a stage a friend's game never sets, HOST_TIMERS' FFGoodneighbor08 300, never stops it there), and those with no stages. Six denied by hand up to 0.16.1 are shared since 0.17: the quests whose stages teleport the player or their companion have StageRules rows kMoves (RRAct3Pickup's 1 and 2, quickstarts into the Institute through MQ206Min/BoS 1500; InstituteTeleportEffects 10, X6-88 moved to the relay beside the player; DN136_Attack 10, the Brotherhood's route teleports the companion and Dogmeat into the Institute, with the story's own MQ302BoS 300, which sets it, and MQ302RR 330, MQ302RRScript.TeleportFollowers, kMoves by hand too: up to 0.16.1 they teleported a far friend's companion in with no offer; and the pulse charge planted, MQ302 600 and the faction's MQ302BoS 600, MQ302Min 1600 or MQ302RR 600, whose charge-planted scene's end teleports the companion and Dogmeat in and moves the player to the relay marker), DNPrime_BoS304 and MQ302Post move only Prime, the synths and the faction leaders (waits, or no RULES row; MQ302Post 10 sets the ending's Institute kick-out, MQ302Min 2000, in the game that sets it, so it is HOSTILE's and DISMISSES' as that stage is: the hostile walk follows a stage into a quest shared by its type, and a friend's waits until nobody of the Institute is near), DN136_Attack 2000's BoSMarshal and DNPrime_BoS304 15's DN035_EasyCityRadioOverrides and BoSMarshal are starts let through (tools/questscan.cs ALLOW_STARTS: every game sets them from the story's own MQ302 800 and BoS304 55 anyway), and Goodneighbor's gate guards (FFGoodneighbor08) run on the host's timer (StageRules::HOST_TIMERS, below); their stages ScriptDoors works (DN142 50, BoSEnable 15) stay its own with either setting and QuestSync never reports them. A quest's own actors made at a marker (a "created" alias) are made in each game, as before. Their rows in StageRules (a few waits, DLC03MQ02Fight's quickstart, Grandchester's pre-war money and ticket, kPays) and SETS_ANOTHER (76 more: MS11's that start the Castle's waves, MQ106 900's BoSEnable 10) come from the same scans, and the payment walk covers them: SHARED_REACHES_PAYS stays 0. What their stages give (a fight's prize, a reward's caps) both players get, as a shared quest's reward, and a companion reacts to what one does (a script on the quest, CA_QuestStage_Bump, which the scan does not read), as to the story's and SAFE's. A catch-up sets each quest's stages lowest first, so a stage that branches on another being done (DN009_MQ205's GetStageDone) sees them in that order, as a dialogue quest's do. And never the side quests the story manager starts with targets each game picks itself (src/game/QuestFilter.h PER_GAME, from tools/questscan.ps1 -PerGame: a shared-type quest with objectives started by a story manager event or quest node, with an alias filled by its conditions or from the event; 21 besides RadiantRules' radiants: Far Harbor's DLC03WorkshopRadiantOwned01 and 03, Automatron's nine DLC01MQPostQuestRadiant*, Nuka-World's four DLC04Raid* (RaidCoerce takes the raided settlement from the player) and six DLC04_RQ_* (StealCache and DefendCache make their attackers and defenders at runtime and roll the enemy gang in each game; KillRivalBoss and CollarRivalBoss wait for a check that the player took the raiders' path, tested on a raider save: DLC04_RQ_Manager runs in every save with Nuka-World); four it listed before, DN121 and DN151 and DLC03WorkshopRadiantOwned02 and 04, whose aliases are the game's own, are RadiantRules' radiants now, shared by their run and found by their file and form ID there, so an older game ignores a run of them that a newer one shares), whose stages a friend's game set here started them with this game's own targets (up to 0.11.0): each player's own, a friend's stage of one dropped with a log line once per quest (`not setting ... the story manager picks its targets in each game`), `quest` dev commands calling it "radiant (each player's own)". A dialogue quest has no objective to start it: it counts as started once running or with stages done, only a stage done here is past it (its stages aren't in order: a game at the gate has 400 without 32), and once it ran and stopped it is over (the rest of it from friends is dropped; starting it again would play it over); its name is the editor's, so no "caught up" or "completed" notice names it. A quest with stages in order that goes back is judged that way for the stages it went back below (from 0.19.0): tools/questscan.ps1 -GoesBack finds each stage whose script sets a lower stage of its own quest that shows an objective nothing on the way closes (39 in 24 quests: the Detective Case Files' MS07 99 sets its 5 for the next case, MS02 710 its 300, Getting a Clue's 510 its 410, Nuka-World's DLC04MQ00 810 its 400), and StageRules::GOES_BACK (48 rows for 11 of them) names the stages between the two that the quest goes on to afterwards, read by hand (NEXT in tools/questscan.cs; the other 28 have none, among them FFBunkerHill03's, whose 200 comes only once each prisoner is rescued or killed); in a game where that higher stage is done, a friend's such stage is past only once done here (QuestSync's WentBack; before, MS07's 10 to 60 after its 99 were dropped as passed and the friend missed the case's steps), live or caught up on, while the rest between the two, what came before the higher stage and the ways to it this game didn't take (MS09's 1260 "Player frees Lorenzo" in a game where 1275 "Lorenzo frees himself" is done, DLC03FarHarborM02's 390 and 490 below its 600), stays passed; a game that never did the higher stage judges as ever, and a lower stage that play sets after a higher one with no stage's script between them (a line of dialogue, a scene, another quest's stage) has no row and is still dropped. A quest's done stages are read out again only when their digest (how many, and a mixed sum of their indexes, read off the quest without a list: StageLog::Digest) changed, or a stage was set on it here since, not at each poll of every quest watched. Every newly done stage is reported, ascending, not just the current one: a stage whose script moves the quest on at once (MQ104 210) is never current. 5 s settle after load, only of quests the reporter has started. Receivers queue them (src/game/StageLog.h), only while in a session (dropped when it ends, except a lock's quests: those are set after leaving too, with the story the player's own again, so a teleport begun in the session finishes), skipping indexes the quest doesn't have, and `setstage` them in the order they came: per quest the lowest waiting stage above their own, the next once it reads done (5 s timeout), up to 4 per poll, once they have started the quest too: an objective has been shown (`BGSQuestObjective::state` not dormant). Running isn't enough: a new game runs many side quests in the background from the start. Until then the stage waits (another quest's stage may start it: MQ104 210 starts MQ105) without holding up other quests. In a session that wait is only for a quest the session doesn't share: a shared quest not started here is started by the first of its stages, once every stage that came before it is set and START_GRACE after the last one read done, and one that ran here and was stopped is never started (StageLog::Quest::kStart, Wait::kStopped; since 0.8.6). The host's game reports every done stage of the shared quests its player has started when its own server welcomes it, so a joiner is caught up to the host's story; a joiner's own progress from before joining is never reported. A quest is done with once completed and stopped (many complete at a stage and run on: MQ102 65). A stage reads done before Papyrus runs its fragment, so after a stage whose fragment waits (Utility.Wait, moving the player) nothing that came after it is set for that long plus 1 s. src/game/StageRules.h, generated from the QF_ fragments of Fallout4.esm, DLCCoast.esm, DLCRobot.esm and DLCNukaWorld.esm (following the stages each one sets; Automatron's and Nuka-World's rows are tools/questscan.ps1 -Rules's: DLC04MQ01 1000 walks the player through the Nuka-World station's stairwell door, the quickstarts move them, never shared: kDebug rows): stages that move the player (MoveTo, a door they are made to use, FadeOutGame, an InputEnableLayer) are set only when live (came in the last 30 s, not from the session state) and the friend who did it (the server stamps the reporter's id on kQuestStage; a WorldState carries none) is within 6000 units; a live one whose friend is farther is first offered (Verdict::kOffer: the HUD offers to go with them by the teleport key for 90 s, and it is set once the player is beside them; see The follow offer below), and not taken up it is skipped, unless they also start another shared quest or award an achievement (MQ206 500 and 1000, the MQ206 faction 1400/1500): then after a 10 s HUD warning, outside combat; MQ206 500 and the 1400s (controls off) only once 1200 (controls on) is waiting too, and until then only their own quest waits (Verdict::kQuestWaits), not what came after it. After a lock stage is set, its quest's stages go first, without a combat hold or another warning and not held up by other quests', are kept if the session ends, and 1200 is set outright once they have done nothing (none being set, no script of theirs running on) for 90 s of unpaused play (StageLog::Queue::Lock). The release is looked for before each poll of the queue: after leaving, once 1200 is done the session's other waiting stages go, so nothing past 1200 is set in the solo game, nor left for the next session. While the game is paused (`UI::menuMode`, a loading screen) nothing is set and holds and timeouts don't run down. Stages that take caps or ordinary items from the player (MQ105 177, FFDiamondCity10 40, ...), and the dialogue quests' payments and sales (DialogueBunkerHill 210, DialogueVault81 5 and 645, DialogueDiamondCity 70, DLC03DialogueFarHarbor 90), the pre-war stages that set MQ101's (MQ101TVStation 150/200, MQ101SanctuaryHills 91/500: its start-up stage empties the inventory), Nuka-World's raids' caps (DLC04RaidChaseOff 90, DLC04RaidCoerce 90) and DLC04MS02 500 (unequips and takes the space suits), are never set (tools/questscan.ps1 lists the stages whose own Fragment_Stage_ function calls RemoveItem, RemoveAllItems, SellItem, RemoveItemByComponent, UnequipItem, UnequipItemSlot or UnequipAll directly on Game.GetPlayer() or a PlayerRef property: of the shared quests only quest items, caps and chems; RemoveAllItems only in MQ101, the opening (a misc quest, never shared), and DN019JoinCult's 600 (SAFE's, its 600 kEach: a friend's game marks it done without its script, so only the player who chose it gives everything away). It does not see such calls made through the quest's script (kmyQuest), a player alias (Alias_Player.GetRef()), a scene, a dialogue line or another script a stage starts, nor a shared stage setting a stage of another quest, so it is no proof that no shared stage takes the player's gear; src/game/StageRules.h); with `sStory = own`, side-quest stages that move a story or faction quest on (Min01 220/1500/2000, FFGoodneighbor01 100) aren't either. A friend's purchase of Home Plate (DialogueDiamondCity 64 and 300, Geneva's and the mayor's, and FFDiamondCity02 10 itself, which takes the price, ServiceCostBuyHouse, and gives the key, the house and its doors' owner and map marker) is set with that price at 0 (StageRules kFree and PRICES: the global is 0 from just before the stage is set until the key is in the inventory, or 5 minutes of play (a lagging Papyrus queue can run the script late), then its own value again, and its own value before a save, when a load begins and when a main menu opens (StageRules::PriceWaiver, game-free and tested: a waiver is never dropped without its price put back), so no save holds it at 0, and a second price is not waived beside the first; one already bought here is set as it is): every player in the session has the house, only the buyer pays (up to 0.13.1 every game in the session paid the price again). A stage whose script decides by globals each game keeps for itself carries the chooser's values with it (src/game/StageRules.h CARRIES; `Protocol::QuestStage::globals`, protocol 70, kept with the stage by the server and in its session file, layout 45): Nuka-World's Power Play picks the gang that turns on the player from the three gangs' ranks (DLC04MQ05 5's DLC04MakeEnemy, which DLC04MQ04 500 sets in every game: a side quest shared by its type, so Home Sweet Home's end carries the ranks with any sQuests), and its 8 (the park handler's GangSwitch and DLC04GangSetup, which clears the enemy gang's raider settlements' owners and sets its faction on the player), 20, 120 and 255 read DLC04EnemyGang and the five parks' DLC04MQ03Claimed* owners; set as they came, a friend's stages ran those scripts with the friend's own globals and the wrong gang turned hostile. The reporting game attaches its values when it reports the stage (the baseline's as they are when the session starts); the receiving game writes them just before it sets the stage (StageRules::PlanCarry and DoCarry, game-free and tested: every write, then the stage), so the script decides as it did for the chooser. A stage of Power Play waits until DLC04MQ04 500 is done here (its quest alone waits; a friend who hands out the parks later gets them then), one that came without a global its row names (a session file from before layout 45) is not set, and a value no row here names is never written; the log says what was written before which stage (`net status`: carriedSent=, carriedSet=, carriedSkipped=, carriedDropped=, carriedWaiting=). tools/questscan.ps1 -Globals lists every global each shared stage's walk reads, by the function that reads it, with the chain to the first. DLC04MQ05 and DLC04MQ05Cleanup (its EnemyOutposts alias fills by the enemy gang: tools/questscan.cs ALLOW_FILLS) are SAFE's with it; the parks' owners themselves are set in dialogue, each game's own until those lines are shared. Caught-up stages wait during combat and 5 s after (at most 60 s), so Party doesn't take kill XP for quest XP. Never during dialogue; the player's own scene holds them back, but one of a quest with stages waiting only for 30 s. Not a scene a friend's stage started here: one of a quest a friend's stage was set on here in the last 30 s, or of the quest of such a scene that ended in the last 30 s, and not first seen with the dialogue menu open (the player started it by talking), is the session's for as long as the player is in it, a dropped connection or a load too (src/game/SceneHold.h, `QuestSync::SessionScene`; the shared quests' stage fragments start 502 scenes of their own quest and 18 of another's, those the player's own here). Codsworth's talk (DialogueCodsworthPostWar 50) starts his search of Sanctuary's houses, the scene MQ102_CodsworthSearch01 with Codsworth and the player as its actors, which only Out of Time's 40 ends (it sets his 100, whose script stops the scene): held back by that scene, the friend's stages never came, and the host had to follow Codsworth through the search themselves (up to 0.9.2). Its people aren't claimed for it either (`Dialogue::Holds`: Codsworth stays the friend's, mirrored here), and it doesn't refuse a teleport to a friend. A menu a friend's stage opens here by itself is closed again (src/game/CatchUpMenus.h): a stage that makes an NPC our companion (FollowersScript.SetCompanion, Getting a Clue's 520 with Nick) dismisses ours with the settlement list (Workshop_CaravanMenu), and one that gives our player a FeaturedItem (the Broadsider at MS11 900, Hole in the Wall's cure at its 800) shows the engine's featured-item inspection (ExamineMenu with VignetteMenu, which only Enter closed); either paused the game and the catch-up until the player answered it. Each is closed the way it takes. The inspection gets a hide message, which takes the vignette along. The list is a script's question (DismissCompanion waits on OpenWorkshopSettlementMenuEx, a latent call), and only its own answer ends the wait: hidden, it left that script suspended for good, in the save too (the new companion never joined, the old one never left), so it is never hidden (MenuMessages refuses it) but sent its own cancel, a Tab press and release handed to that menu alone (src/game/MenuInput.h: its ShouldHandleEvent and OnButtonEvent, which hand the swf's ProcessUserEvent the Cancel), as the player's Tab closes it: the swap finishes, the new companion follows and the dismissed one goes home (Escape doesn't answer it: the pause menu opens over it). Such a menu is the stage's when it opens within 30 s of a friend's stage set here and our player activated nothing (TESActivateEvent) and had no menu of their own up (a conversation, workshop mode, the Pip-Boy, a container, a terminal, a workbench, the console or the pause menu) since, nor shortly before: 5 s for the inspection, which the engine opens on the spot, 30 s for the list, which the player's own scripts (a dismissal in a conversation, a supply line) open as late as a stage's. A vignette is judged only once the inspection under it is gone, and one over an inspection left to the player is theirs too. It is closed once it has been up 0.5 s, and one still up 3 s later, or whose close couldn't be sent (the list taking no input), is left to the player (`net status`: menusSent=, menusCancelled= (lists gone after their cancel), menusHidden=, menusGaveUp=, menusLeft=; each close is logged with the stage before it and how long before it our player last acted). One "Caught up" notice for many quests. Every poll in a shared-story session, a player whose MQ104 is past 210 without 210 done and whose MQ105 never started (left so by the old highest-stage-only sync, or by catching up from its session file) gets `setstage 229E6 10`, judged by 10's own rule, as MQ104 210 sets it (no row: MQ105 has no start-up stage, so 10 runs nothing else; its 0, a move, is a console quickstart): outside combat, not in a conversation or a menu. Stage reports made while not welcomed (before the welcome, during a reconnect) are kept (the first 1024: what came first starts what came after), the story's and factions' too although Story::Shared is false while the connection is down (Session::OnDisconnected), marked so they go only if the welcome shares the story; they are sent once welcomed, at most 200 a second, oldest first (the server drops a player's events past 500 a second, all kinds together, and a stage is reported only once) (StageLog::Outbox). The server takes a stage only by the rules of "Who may move a quest on" (common/StageAuthority.h): none a game never reports, a timer's from the host's game alone, and a joiner's new stages within a budget. Ones made in no session (playing alone after leaving or stopping hosting), kept for a server the player then left for another (an invite accepted while the last host was being retried: Session::SwitchServer calls QuestSync::OnServerChanged), or kept through 5 minutes of not being welcomed (the host quit and the player plays on alone) are dropped, so a session joined later doesn't take solo progress for a friend's; loading a save drops them. Reporting doesn't settle again after a reconnect. A reconnect drops the waiting stages and what came live (OnSessionEnded): a friend's step that moves the player and was still waiting (a fight, a conversation) comes back in the WorldState as caught up, not live, and is skipped even beside that friend. Within a quest stages are set in stage order, not in the order they were done: one done after a higher one is already settled here and dropped (MQ104's 17 sets 12: 17's own script sets 12 here too). Different quests' stages go side by side, except a stage whose script sets a stage of another quest (StageRules::SETS_ANOTHER, from tools/questscan.ps1 -SetsOther: DialogueCodsworthPostWar 50 and 200 set MQ102 30 and 50, MQ102 40 sets DialogueCodsworthPostWar 100): it waits until nothing that came before it is still to be set or running on (as a quest's start does), else it moves the other quest past its stages still waiting and those are dropped as behind it; 0.9.1 lost a friend's Codsworth search (MQ102 20-25 and 36-40) that way when it was caught up all at once. Not a lock's quests. The opening's stages (MQ102 below 10, all of DialogueVault111) are never reported, baselined or set, and while this game is in the opening no stage that moves the player is set, its quest waiting (see The opening; a friend still in it holds nothing in the others' games); the endings' fades and slides (MQ302 850/855, MQ00 50/60, Inst308 30) count as moving the player. So does a stage whose script moves the player only through its quest's own script or a stage of another quest it sets or starts, shared or not (tools/questscan.ps1 -Moves follows both, and a branch on a literal argument one way): Dangerous Minds' lounger (MQ202 300) sets MQ203 10, whose MQ203Script.StartQuest fades out and moves the player into Kellogg's memory, and MQ203 1000 moves them back to the lounger; caught up from the session they sent a joiner into the memory (up to 0.10.1). The same for the Memory Den's own memory (FFGoodneighbor01 40), DiMA's memories (DLC03MQ04_01 1, DLC03MQ04_05 350), Vault 118's date (DLC03_V118_Quest 548), MS02 17 and MS19 60 (the controls frozen) and the opening's MQ101TVStation 150/200 and MQ101SanctuaryHills 91/500 (they set stages of MQ101, whose start-up stage would start the pre-war opening again). MQ203's and MQ204's stage 0, debug stages never set in a game played through, are kDebug rows (A console quickstart is the typing player's own, below), which no stage that starts their quest here is judged by (StageRules::StartRule), so The Glowing Sea is caught up. A fade the session caused that nothing fades back in is faded in after 20 s of play (see Fades). Each load logs whether the game awards achievements (`TESDataHandler::CheckModsLoaded`) and Steam's NEW_ACHIEVEMENT_n_0 list; new unlocks are logged after stages are set (src/game/Achievements.cpp). A friend's stage awards one here only when it happened live while both were in the session (the maintainer's rule): the Papyrus native Game.AddAchievement is hooked (the one function object's dispatch slot, found by name in the VM's Game script type once it is loaded and linked; its vtable pointer is pointed at a copy, no code is patched; `net status` hook=yes), and a call made from the stage fragment of a stage set here caught up (from the session's state: the welcome, a reconnect's world state; never one that came live as a kQuestStage, however long it waited here: QuestSync's cameLive) is dropped and logged (`Game.AddAchievement(n) from <fragment>: dropped`), for 5 minutes after the stage was set (src/game/AchievementGate.h, game-free: a mark can never outlive the catch-up by more; a load forgets them), every award its fragment reaches by stage sets included (src/game/AchievementStages.h, 178 rows from tools/questscan.ps1 -Safe -Achievements: the stages that award in their own fragment, the story's and the factions' milestones and the add-ons' main quests', and every award a stage reaches by stage sets alone, MQ104 205 its 210, MQ201 150 MQ106 2000, the Brotherhood quests' stage 0s BoS200 200, BoSM04 1 both BoS200 200 and MQ206 1200; an award the game makes from its own state through a script function, a companion set, a settlement's happiness, the Minutemen's count, 190 stages, stays the game's, as does the endings' MQ302 1000 when the leader's closing conversation sets it here before the friend's stage does). A stage that comes live takes away any mark an earlier catch-up left on it or on the awards it reaches, so a live award is never dropped by a mark (`unmarked=`). The hook finds nothing by Address Library id and the hooked call makes no engine call of its own but the original dispatch (the achievement's id is not read: the fragment's name says which stage). Every call is logged with its caller; the rig's opt-in `achievements` step checks both outcomes |
| Doors and locks | refs the player activated are watched for 5 min (a door an NPC our game runs opened, 30 s; every loaded plain door, quietly, while it stays loaded), and what they are linked to (a terminal's door: an entry still holding the target's form ID is looked up by it, a pointer is read guarded and taken only if the form its own ID names is itself, `LinkedRefs.h`); open/lock changes -> RefState; receivers `BGSOpenCloseForm::SetOpenState` / `REFR_LOCK::SetLocked` |

### Giving items (src/game/Drops.cpp, src/game/DropBook.h, common/DropStore.h)

Container loot can't hand a friend an item: a weapon or armor put in a chest stays in the giver's game
(above), workbench storage is each player's, and what is shared there moves by base form and count with
no one deciding who got it, so two players taking at once both get it. A dropped item is a reference
the giver's game made at runtime (0xFF......), which no other game has, so it was never reported at all.
So players give each other items by dropping them, and the server decides who has each one:

- The giver drops an item (the Pip-Boy's Drop). The container event (old = the player, new = nothing)
  names the reference it became, or, with no reference named and the Pip-Boy or the console open, it is
  the newest runtime reference of that item near the player not seen before, only when the player's count of
  that base fell by just what the events said left since the frame before and no equip event of it came
  (food eaten or a stim used in the Pip-Boy is one: `DropBook::MayScan`, `notScanned=`), and never a reference
  another system keeps (SaveGuard's, Spawns'). An item the player picked up from where a plugin placed it
  goes back into the world as that same reference (the engine keeps it with the item), not a runtime one:
  it is the drop, whether the event names it or the scan finds it, only if the player picked it up in this
  session (WorldSync's pickup report) and hasn't dropped it since (`DropBook::MayBeOurs`, `DropBook::PlacedPickups`,
  noted only while welcomed, forgotten on a load and when the session ends; `droppedPlaced=`). One picked up
  before the session is not given: a friend's world never heard of that pickup and still has the item where
  the plugin placed it. Up to 0.11.0 only runtime references were looked at, so such a drop was never given.
  On the offer it makes way by OwnGear `kOwnDrop` (a reference made here, or a plugin's with that note;
  the copies' `kDropCopy` stays limited to references this game made) and is disabled rather than deleted
  (`DropBook::HowItMakesWay`): its record is the plugin's, and a load would put a deleted or unsaved one
  back where the plugin placed it.
  Such an item dropped and not swapped (not given, refused, or dropped outside a session) lies in the dropper's world as
  the reference the session keeps as picked up, so their next welcome or load would have taken it away as a friend's
  pickup, for good (up to 0.12.0). The server keeps who picked up each item (layout 43 of its session file) and sends no
  player their own pickups in a world state: the picker's game has the item already, in an inventory or lying where they
  dropped it. A save of theirs from before the pickup has it where the plugin placed it, theirs to pick up again (a
  second pickup report of it changes nothing); two characters of one PC share a player ID, so the other character's
  world keeps it too. A file before 43 knows no picker: its pickups go to everyone, as before. Only the first picker
  is kept: two players who pick up the same item before either hears of the other's pickup, and the second drops it
  un-swapped, still lose it there (rare). And a picker who gave the item away and loads a save from before the pickup
  has it again, as with container changes (`ownSkipped`): one more copy.
  Once it has come to rest
  (`DropBook::Settled`: at least 1.5 s, then still for 0.5 s, at most 5 s) it is reported (`kReportDrop`)
  with a random number of the giver's game (the nonce), its mods and template combination (read as
  Equipment reads worn gear, so a legendary effect travels as the mod it is), a power armor piece's
  condition, a name the player gave it, and where it lies.
  A move of the giver (a fast travel, a load door, a coc) clears the cells around them, and an item lying there goes
  with its cell, out of reach until the cell loads again: a drop followed by a fast travel 166 ms later was found gone
  and never shared. So right before every move starts, and in a frame that sees a loading screen or the drop's cell no
  longer attached (only after it was seen attached: a fresh drop's cell doesn't read so in its first frames), each drop
  the server hasn't answered is reported where it lies, if it wasn't already, and its item makes way at once, while its
  cell is still there (`DropBook::SettleOf`). The server's offer then finds it gone already and confirms it
  (`DropBook::AnswerOf`); a refusal, or the session ending before the answer, gives the item back to the giver's world
  (where it lay if they are near it, else into their inventory). A drop whose reference was already gone when looked at
  stays forgotten: it can't be told from one picked up again.
  "Right before every move" is the hook `TextureWait` installs in front of `Main::OnIdle`'s call to
  `PositionPlayerJob::Run`. That call runs every frame; its job calls `PlayerCharacter::HandlePositionPlayerRequest`,
  which moves the player only when `queuedTargetLoc` or `queuedFlightLoc` is set (their `isValid`, read in 1.11.240's
  code), so the drops act only in a frame where one of them is (`DropBook::MoveStarting`). Each drop that makes way so
  logs which trigger it was: a move, a loading screen, or its cell going.
- Not given, staying on the giver's ground in their game only (said once a session): keys, notes,
  holotapes, books, bobbleheads, magazines (everyone collects their own), quest items, an item whose base
  or a mod was made at runtime (no other game has it: `DropBook::Judge`), more than one reference holds.
  Caps can't be dropped in Fallout 4: they still go through a container (shared as before).
  Worn, such an item is not shown whole either: the gear a game reports for its player leaves out an item whose
  base was made at runtime and the mods made at runtime of the others, so a friend's game shows the stand-in
  without the item, or builds it without those mods. Both the drop and the worn item say so in the giver's log
  once an item a session, with the item's name, its plugins and the ids of the mods (`Drops`' `SayRuntime`,
  `GearReport::RuntimeWorn`): weapon replacers that swap a gun by script are the reported case, and the line tells
  which of the two it is.
- The server numbers it and offers it to the giver's game alone (`kDropPlaced`), or refuses it past the
  session's share (1024 lying about or offered, 256 a player): then the giver alone hears it with no
  number, and keeps the item as an ordinary one. On the offer the giver's game swaps its item for a copy
  like everyone's, records the swap (the nonce: `made`) and says so (`kClaimDrop` kPlaced); only then does
  the server tell the other games, so nobody can take an item still in the giver's world. It tells the
  giver's game too: until that comes the drop is unconfirmed (`DropBook::Unconfirmed`, `unconfirmed=`), and
  a giver who leaves the session first (the link dropped with their kPlaced, whose offer the server forgets
  as they leave) gets the item back in their world as an ordinary one, where it lay or else in their
  inventory, and their record no longer says it left (`restored=`). A giver who
  picked the item up again before the offer came says kKept, and it never lay anywhere. An offer is never
  taken, listed or saved; one not answered goes when the giver leaves, and the giver's next record
  settles one a load overtook (its nonce in `made`: laid down; not: gone). Each game places its copy where the item
  lies while its player is within 5000 units (removed past 7000): the same base, built with the item's
  mods as Equipment builds a stand-in's (or the base's default combination for a plain one), the count,
  condition and name. A game that lacks the base or one of its mods places none (an item with a mod
  this game hasn't would be another item).
- A copy is placed disabled; its activation is blocked by script (`ObjectReference.BlockActivation`) and
  it is shown once the VM says the call has run (its stack callback); one not blocked within 5 s is
  removed and placed again (`blockLate=`). Pressing Take on it only asks the server
  (`kClaimDrop` kTake; one claim per item until answered, again after 5 s). The item lies at its giver's
  feet, so while the giver stands there the friend's crosshair finds the giver's stand-in first: a press on
  a friend's stand-in (its activate event, `standInPresses=`) claims a shown copy at its feet, within 150
  units across (a drop comes to rest 87 to 109 u in front of the giver on the rig) and 60 up or down, no farther from the presser than the stand-in plus 150 units, that
  friend's own drop first, then the nearest, never the presser's own (`DropBook::UnderStandIn`,
  `takesViaStandIn=`): the same claim as a press on the copy. Up to 0.17.0 the giver had to step back
  first. The server grants the first
  claim and tells everyone who took it (`kDropGone`): the taker's game picks its copy up as the player's
  own take (`ActivateRef` with the default processing only, which a block doesn't stop) and checks that
  the copy left the world and the count of its base rose by the drop's count (`DropBook::JudgeTake`),
  and SaveGuard lets go of the copy's id at once (`SaveGuard::Release`: the game hands it out again, often to
  the next item of that base the player drops, which would otherwise read as another system's and not be given);
  every other game removes its copy. A later claim is answered with who has it. A take the game couldn't
  finish in four tries is given back (`kGiveBack`) and lies there again for everyone; its copy goes and
  a fresh one is placed. Taking your own item back is the same claim. Nothing is ever added to the local
  player's inventory on a friend's behalf (OwnGear `kDropCopy`: only references this game made, loose in
  the world); one thing is taken from it: a copy picked up past its block (`unblocked=`) whose claim
  someone else won goes out of the player's inventory again (the stack with its mods and name;
  `takenBack=`, else `dupRisk=`).
- Reports and claims are not counted against the server's event budget (a dropped one would leave an
  item in two inventories or none); the list answering a record goes after a welcome and then at most
  every 10 s (up to ~385 KB).
- Copies are never saved: they go before every load and are placed again; before a save one lying in a cell stays, kept
  out of it ("Kept through a save"), and the others go as at a load.
  What a world holds of the transfers is the co-save record `DROP` (v1, `DropBook::Record`): per session
  (the last 8), the nonces of the drops whose item left it and the drop numbers it took in. It goes to
  the server after every welcome and after a load that stays in the session (`kDropRecord`, answered at
  most 4 a second), and the server makes the session agree with it (`DropStore::Reconcile`): what the world
  holds (an item it took, or its own drop whose nonce it lacks: a save from before the drop) is that
  player's and lies nowhere; what the book had them hold but the world lacks (a save from before the take,
  or after a drop it had withdrawn) is laid down again for everyone. Each load is judged on its own, so
  loading the wrong save first and the right one after leaves the book as the right one says.
  A loaded save without an entry for the session it is played in gets a fresh one, so the transfers
  made after the load are recorded. The answer is the list of what lies about (`kDropList`). A record of another session counts as
  empty. What lies about and who took what is kept in the session file (layout 33; 30 in the drops' own test builds), so it survives the
  host's server restarting.
- Whose world (0.10.0): only one character's saves hold what its world gave and took. Each world has a key of
  its own (`CharacterBinding::World`), kept in its saves (co-save record `CHAR` v1, 8 bytes, beside `DROP` so an
  older build reads that as before) and said last in its `kDropRecord` (`DropRecord::character`; a drop with none, from a session
  file from before, is any character's). The engine's character ID can't be it: every coc character from the main menu has 0, and a
  new game has the last character's until named. A new game gets a fresh key; a save its own, or, from before
  keys, one made from its character's ID (all that character's older saves agree); a world nothing loaded or
  started (coc from the main menu) a fresh one when first asked. The server keeps on each drop the characters
  whose worlds it left and went into (`ownerCharacter`, `takerCharacter`, never sent), and a record of another
  character's world lays down nothing an older character took, takes back nothing it gave (its drops lie on) and
  leaves its gifts' offers waiting (`DropStore::SameCharacter`). So a player who starts over doesn't get back
  what their old character took (found on the rig: a host restarting as a fresh character, 4 items became 6),
  while that character's own save from before a take still does. The characters are saved with the session
  (layout 40, once it holds a gift or any drop whose characters are known: a loose drop's taker forgotten with a
  restart would have their new character lay it down again); a drop a 39 file brought has none (as before, any
  character).
- A weapon or armor put in a container tells the player once a session that friends won't see it there
  and to drop it near them instead (not for a put in a gift's place with the host's `bContainerGifts` on: see Giving
  through a container).
- Workshop mode can scrap (or store) a loose item lying in a settlement, copies included: the player gets its
  components and the game takes the reference away. That is our world consuming the item, so it is our player's
  take (`DropBook::Scraps`; no new message). Only the workshop's destroyed event (`Drops::OnScrapped`) makes it a
  scrap: a copy merely found gone, in workshop mode or not, is taken for lost and placed again
  (`DropBook::JudgeCopy`). Its drop is claimed (`kClaimDrop` kTake), recorded as taken at once (a link lost before the
  answer is settled by the next record), never given back to our world as we leave, and not placed again; the claim
  is never refused for want of room. Granted, every friend's copy goes and no list or saved session lays it down
  again (`scrapped=`). Lost to a claim that came first, the item is that friend's, our record forgets it
  (`Record::Untook`), and what the scrap put in the workbench is taken back out of it (`scrapLost=`,
  `scrapTakenBack=`): the things that came into that workbench from nothing while workshop mode was up, within
  0.5 s of the event, each given to the nearest scrap of it in time so our player's own scraps beside it keep theirs
  (`DropBook::ScrapYields`). With nothing seen coming in, our player keeps the components (`scrapShort=`). Our own
  drop scrapped before the server offered it is gone, not swapped for a copy (`kKept`). Neither kind is reported as
  a workshop piece of ours.

Left open, counted in the log and `net status` (`drops:`): a giver who reloads a save from before a drop
a friend already took has the item again (the server can't take it back from the friend's inventory:
`dupRisk` on the server's log); a giver whose kPlaced reached the server but who left before hearing it
laid down gets the item back too, and has it twice only if a friend took it in that moment, before the
giver's next record withdraws it (`dupRisk` again); items lying
about are the host's session's, so they are gone if the host starts another session or loses the session
file; a host crash between a drop and the session file's next write (it is written at once after every
change) loses it. A world that never played the session (a new game in the same character's slot, as the
rig's `coc` from the main menu makes) has no record of it, so it is taken to hold its player's earlier
drops: those are withdrawn. The server trusts a game's record of its own world, as it does its container
record.

### Weapons on weapon racks (src/game/RackDisplays.cpp, RackShare.h; protocol 83; their racks, 84)

Contraptions Workshop's weapon rack (`DLC05:WeaponRackScript`) takes a weapon put in it, drops it into the world (a
reference made at runtime, in the rack's game alone), keyframes it at one of its nodes and links it to the rack with
`WorkshopStackedItemParentKEYWORD`. A friend saw an empty rack (a Nexus report on 0.16.0). Each game now walks the
references within 6144 units of its player every 2 s for a weapon made at runtime and linked so to a reference with the
rack script, and sends the whole list when it changes (`kReportRackWeapons`: each weapon as a drop's item, with its
place and angles; places out of the walk's sight are kept on it until our player comes back and finds them empty). The
server stamps the sender, passes it on (`kRackWeapons`) and keeps nothing; a game sends its list again when someone
joins, and every 30 s while it holds anything (a list the server's event budget dropped heals). Every other game shows
those weapons near its player as copies, and only where it has the rack that holds each in its owner's game: each entry
carries that rack's base and place (protocol 84), and a rack of that base must stand within 8 units of that place here
(the owner's own, as the shared workshop shows it at the owner's coordinates, or one of its world's). A friend's racks
in a settlement this world has built otherwise would hang weapons in mid air or in a wall (`noRack=`), and any rack
near would not do: in protocol 83 a rack within 160 units of the weapon was enough, so a rack this world lacks, set
beside one it has, showed its weapons over the floor (a rig run, two Contraptions racks 120 units apart). A rack farther
than 160 units from its own weapon is taken for no rack's. A reference found to have no rack script is asked
again a few seconds later (a rack the shared workshop has just placed may not have its script bound yet); a rack found
stays one for the load. The copies are placed disabled, shown once their activation is blocked (as a drop's copy, the
answer matched by a serial), kept out of workshop mode's reach (`WorkshopBlockInteractionKeyword`), held still with no
collision at the owner's place from the frame their bodies are made and again whenever their 3D is made anew
(`reheld=`: a new 3D at the old address is told by its first body's no-collision mark being gone, read back after the
move into place; a copy whose mark doesn't read back, or that is held again twice within a second at the same 3D, is
told by its 3D's address alone, the latter said once, `marksOff=`), never saved (they go before every load, and before a save
unless kept through it, `SaveGuard`), removed as any copy is judged (`OwnGear` kDropCopy; one it refuses stays tracked),
and not shown where our own rack shows a weapon in that slot. Nobody can take one: a rack is not a way to give an item
(a weapon in a container stays its owner's, and a drop is the way to give one), so the rack script's own weapon is never
touched and nothing is copied. A copy an inventory takes all the same, past its block, is taken back out of it
(`OwnGear` kRackCopy: the inventory the engine names, or our player's when they picked up one weapon of its kind within
reach of it in the last 2 s, from the stack that is that item, `ItemCopies::TakeOut`); one that can't be found is
counted and logged as a duplicate (`takenBack=`, `dup=`). A weapon or mod missing in a game is not shown there
(`missing=` in `racks=` of the status). A friend's list said again looks afresh only at the weapons that changed, so a
missing or no-rack line is logged once for each weapon.

### Giving through a container (0.10.0, the host's `bContainerGifts`, on by default since 0.30.0; welcome flag bit 64)

(src/game/GiftBook.h, src/game/Gifts.cpp; the server's side is the drops' own, common/DropStore.h.) With the host's
`bContainerGifts` on, a weapon or armor a player puts in a container is given, as a dropped item is: it is a drop whose
place is that container (`DroppedItem::holder`, a session reference, count 1), and the server does for it what it does
for any drop (offered to the giver alone, laid down on their kPlaced, the first claim granted, the record after each
welcome and load making the session agree). Each game shows the gifts lying in a container while its player has that
container's menu open, and only then.

- **Where, and what.** A gift's place is a container (`LootScope::Holder::kContainer`, a session reference, or a
  container a player built: below): not a settlement's workbench (each player's own), a merchant's chest or a
  companion, an actor or a power armor frame.
  Only weapons and armor, each given on its own, and never a quest item or one with a mod made at runtime
  (`DropBook::Judge`, with the drops' other refusals), nor one with more mods than the wire carries: those stay in
  the giver's copy of the container, said once a session (`gifts.not_given`). Items of one class (base, mods sorted,
  the player's own name for it, condition to the percent: `GiftBook::Class`) are the same thing; a copy and the
  player's own item of its class are told apart by count. Shared storage never carries weapons or armor (LootScope's
  `kWeaponArmor`), and the container loot never shares them, so a gift never meets their copies: with
  `bSharedStorage` on, a gun put in the host's chest is given just the same as with it off.
- **Giving.** WorldSync's event watch posts the player's moves between their inventory and a container
  (`Gifts::OnMoved`, ahead of the barter filter, so a take in a trade's last second isn't lost): only those at the
  container the view watches are kept, summed by container and item (`GiftBook::Inbox`), so a Take All of any number
  of kinds loses none (0.10.0's first cut kept 256 moves a frame, and a gift's take past them stayed unclaimed). A
  change the open container then shows (one more of a class than we knew of, with a put of its base waiting:
  `SIGNAL_KEEP`, 1 s) is reported (`kReportDrop` with its holder and a nonce); a put whose event comes late or never
  isn't (it can't be told from a script's), and stays the player's own. Nothing is read off the container before the
  inbox of moves is (every entry point drains it first). On the offer the item leaves the giver's world: taken out of
  the container, or, while the menu still shows it, left there as the giver's copy of the gift (nothing moves on
  screen; it goes as the menu closes). Then the record says it left (`made`), and kPlaced goes. A take of the
  player's own of a class whose put still waits for its offer takes that put back (latest first): its offer is kKept,
  so a like item the container held before is never given in its place. An item no longer there, or a container not
  loaded, is kKept too: it never lay anywhere. An offer that comes past 60 s (`PUT_FORGET`) or after a load is kKept
  too, unless the record says the item left. A refused one (`bContainerGifts` off on the server, the session's share
  full) stays in the giver's container.
- **Built containers (0.30.0).** A container built in workshop mode is a reference its builder's game made at runtime,
  and every other game has a copy of its own under another id (WorkshopSync), so a gift there names it as the built
  containers' loot does (above, "Containers players built"): by the piece's key, its builder and the builder's own
  reference id (`DroppedItem::holderBuilder` beside `holder`, on the wire only for a holder in the runtime range, so a
  gift in a plugin's container is the bytes it always was). The giver's game names its own piece by its own player id
  and a copy by the copy's key (`GiftBook::HolderOf`, from `WorkshopSync::BuiltContainerKey`; anything else made at
  runtime is no gift's place). The server keeps the gift under the key the piece is kept under (`builtHolderKey`), only
  at a piece that stands in the session (`WorkshopStore::HolderStands`: not another world's piece, one scrapped or lost,
  or one the session never kept, such as a guest's piece from before the session with `bShareGuestBuilds` off: those are
  refused and stay in the giver's copy), and tells each game the key as it is to them (`WorkshopStore::BuilderFor`, as a
  container change at the piece: `dropFor`, in every kDropPlaced and kDropList), so the builder's game hears its own
  piece as its own and a friend's game the key its copy is kept under. Each game matches the gifts to the container its
  menu shows by that name (`GiftBook::View::at`), so a gift lies in the builder's piece and every copy of it, wherever
  it is moved or however often the copy is made again (a rejoin, a cell loaded again), and a late joiner sees it as the
  list after its welcome comes. Every built container is one: what `WorldSync`'s holder facts call a built container
  (any workshop container base, the workbench aside).
- **A container that goes.** When the session's piece goes for everyone (its builder's scrap or store, or their world
  lacking it: `kReportWorkshopGone`) or a piece of the world that holds a gift is scrapped, its gifts fall loose where it
  stood (`DropStore::Loosen`, at the piece's last place, a little above its foot): the same drops, holder 0, told to
  every game as loose drops (`giftsHolderGone`). Each game's Gifts lets go of them (`loosened=`) and its Drops shows them
  on the ground, but for one whose take our game waits on (`Gifts::Claiming`: that claim settles it). Those taken lie
  loose if given back, and a gift laid while its container is gone (an offer confirmed late, a give-back, a record's)
  lies loose at once (`laidDrops`); a session file of a build that kept a gift at a piece since scrapped loosens it as
  it loads. Before a game's container goes or has its things moved out (its copy deleted: `WorldSync::CopyGoing`; its
  own piece scrapped or stored at a friend's request; a piece of the world a friend scrapped), its view closes first
  (`Gifts::ContainerGoing`), so no copy of a gift goes to its player's pockets or to a workbench with the rest.
- **No give-back on a link.** Unlike a loose drop's, a gift's offer survives its giver leaving and is saved in the
  session file (takerId `DROP_OFFERED`): the giver's game gives nothing back when the link goes, so only its next
  record says whether the item left its world (laid down, or the offer gone). Nothing anywhere is given back or taken
  again on a timeout alone.
- **Taking.** Fewer of a class in the container than we knew of went to the player as far as their take's events say,
  or, an event lost, as far as their own count of that class rose since the last frame (`unsignaled=`): those take a
  copy first (so it is claimed), then the player's own. A copy gone anywhere else (another mod's script handing it
  to a settler) is counted (`copyMissing=`) and that gift isn't shown again in this game until a load or a rejoin (the view's
  memory of it goes with the session's), so such a script makes one item of each gift a load or a rejoin, not one a
  frame; across saves and rejoins they add up. The taken copy is held back: taken out of the player's
  inventory at once (OwnGear `kGiftTake`, only ever our player and only for their own take), claimed (`kTake`, asked
  again every 5 s until answered, never settled by a timeout), and added to their inventory only on the grant (with
  `Took` in the record); a lost claim needs nothing undone (`gifts.taken_first`). So the side the player can't hide an
  item from (the take held back) is the one put right, never an item already in their inventory. Taking one's own
  gift back is the same claim. A grant to a take the world no longer makes (after a load) is given back
  (`kGiveBack`), and so is one that can't go into the inventory (`giveFailed=`).
- **Copies.** One item of each gift lying in the viewed container (at most 64 at once, and never more than can be
  claimed: 128 with the takes waiting), with its mods, condition and the player's name (`Drops::AddOneTo`, as the
  drops' copies are made); none of a gift whose base or mods this game lacks (`unplaceable=`), nor of one that isn't a
  single weapon or armor of this game's with plugins' mods (`GiftBook::Receivable`, `notGear=`): the server can't tell
  a gun from a box of ammo, so a modified game's "gift" of anything else would be an item no view sees, left in every
  friend's copy for good. An add that fails after putting something in all the same has it taken out again
  (`addUndone=`), a copy's and a grant's alike; a grant's then lies there again. Stacks are read one inventory entry
  per base, as the engine keeps them and as a stack's index to take one from counts them (`Drops::StacksOf`). Copies go as the menu
  closes (or is found gone for 1 s), as their gift goes, before every save and load and as the session ends: no save
  holds one. OwnGear `kGiftCopy` lets them into a container's inventory only. The engine's changes made here are kept
  out of WorldSync's watch (`Gifts::Applying`).
- **Drawn at once.** The container menu draws its two lists as it opens and after a transfer it makes itself (or as
  the player switches between them), never for an item put in or taken out from outside it: a copy added just after
  it opened (as every copy is) and a take granted or held back while it was open showed only at the player's next
  key press (rig, #180). Every add and remove Gifts makes asks the open menu to draw both lists again
  (`Equipment::RedrawContainerMenu`): the menu's own code, on the UI's thread, calls its own `UpdateList` for each
  side, as the engine does after a transfer, from whichever comes first of its frame (its vtable's AdvanceMovie,
  hooked beside its messages) and an update message posted to it through the UI's queue (the way the plugin closes
  the menu), which lands in its message hook; at most once a request. Not while the menu's quantity box is up (the
  transfer it ends in names its item by its place in the list, which a redraw can change): the request waits for the
  box to close. The vanilla movie keeps the box's clip visible and fades it to alpha 0 when it closes, so the box is up
  only while the clip is visible with an alpha above 0 (a guard on `visible` alone held a request forever on a rig).
  It fails open: a box that is missing or can't be read is no box, and the lists are drawn. A request is dropped as a menu shows or hides: it isn't owed to the next. `net status` counts each
  step (`redraws=` and the rest of `DescribeContainerRedraw`), and the log has the first few of each.
- **Reloads.** A taker's save from before the take lacks the item: their record lays it down again. A giver's save from
  before the put has it in the container: their record withdraws the gift. A giver's save from after the put lacks
  it: it lies there again. Only that character's saves: a player who starts over as a new character (or a coc one
  from the main menu) gets back none of the gifts the old one took, and the old one's gifts lie on (Giving items,
  "Whose world").
- **Saved.** A gift in a built container takes layout 48 (its builder after the holder; a file before 48 never holds
  one, and older builds can't read it). The session file takes layout 40 (39 in 0.10.0's test builds, without the drops' characters) while the server remembers any gift (a holder on a drop): one lying
  there, offered, or taken, as the server remembers the last 4096 takes (a taken gift keeps its holder: a give-back
  lays it down in its container again), or any drop whose characters it knows (every drop made since keys, loose
  ones too: see "Whose world"). So a session in which one gun was ever given or dropped is written as 40 until that many
  takes later; one where none was is written in the layout an older build reads (38 with shared storage's owners,
  else 36). An older build can't read a 40 file; 0.10.0 reads every older layout: 39's drops with no characters, those before 39 as loose ones.
- **The record's cap.** Gifts share the drops' record (`MAX_DROP_RECORD`, 4096 `made` and 4096 `taken` a session,
  the oldest forgotten), and fill it sooner: every gift given is a `made`, every take (one's own take-backs too) a
  `taken`. Past that, the record misreads its oldest: a gift given that early and never taken is withdrawn from the
  session by the giver's next record (lost), and an early take of one's own back is laid down again (twice). The
  loose drops have the same limit; left as it is for 0.10.0 (thousands of transfers in one session), and said here.
- **Off.** With the host's rule off a container no gift lies in isn't watched: no view, no reads of its inventory,
  and the event watch keeps no move (Gifts' view filter), so the setting off costs nothing.
- The "stays in your game only" hint is not said for a put in a gift's place with the rule on.
- `net status` says `gifts=` (on or off, the container viewed, copies, claims, reports waiting and the counters; `ownRefused=`
  must stay 0). The dev channel's `gifts` (`status`, `list`, `view <ref>`, `close`, `count`, `take`, `put`) drives it
  without the menu.

Tested without the game: `tests/GiftTests.cpp` drives GiftBook::Client and the drops' record (GiftGame.h) against the
real server and counts every item of each class across every world and what lies in the session, through a give and a
take, the giver's own take back, a take back before the offer (with a like item already in the container too), two
friends taking at once, a reload on either side, links that go before the grant, the claim, the kPlaced or the offer,
a late claim answered twice, a grant after a load, an offer past 60 s, others' and replayed confirms, keeps, takes and
give-backs, a forged gift of no weapon or armor, the rule off (no reads at all), the host's server stopping, the giver
away, places and items that aren't given, saves with a copy shown, a power armor piece's condition, and Take All beside
the player's own like gun. Its fake engine misbehaves as a real one might: moves whose events are lost (a Take All)
or come late, an item whose class changes as the copy is made or as it moves, adds that fail (before or after putting
the item in), and a script moving a copy out with no event; each test checks the counters of what went wrong
(`copyMissing`, `unheld`, `unsignaled`, `giveFailed`, `takenBack`, `dupRisk`, `overflow`, `notGear`, `addUndone`).
With shared storage on, the game's own storage and loot code (LootGame.h: StorageView::Client and LootSync::Loot) run
beside the gifts on the same packets, menus and moves, and are seen to move and send no weapon while the chest's
stimpaks stay the host's one true copy. The inbox is tested on its own. `tests/DropStoreTests.cpp` and
`tests/SessionFileTests.cpp` cover the saved offer and the layouts.

Left open, behind the setting (and in the install guide): a giver's save from before the put loaded after a friend
took the gift has it again, as with a dropped item (the server logs it: `dupRisk`); a gift waits in the session for
its giver's record when their link went between the offer and their kPlaced (nobody can take it until they come
back); a container that is the same reference in two games but holds a different thing (a mod changing it) shows the
gift anyway. A copy another mod's script moves out of the container is no claim: it goes as missing (`copyMissing=`),
the item stays where the script put it, and the gift still lies there for the others (one item more, at most one a
gift and a load or a rejoin; across many they add up. Keeping the memory across a rejoin to the same session is
left for later). A copy whose class changes as the player takes it (the engine dropping its name, say) can't be held
back (`unheld=`): granted, it stays with them and nothing is added; lost to a friend who was first, both have it, and
the game counts it (`dupRisk=`). Both are rig checks. The protocol needs nothing past 55: gifts add no message type,
only `DroppedItem::holder` on kReportDrop, kDropPlaced and kDropList (listed in 55's line), so a 0.10.0 build from
before this change passes the hello and can't read those messages: both rig games run the same build.

### Catching up (join, reconnect, loading a save)

The server keeps the session's world state and sends it in chunks (`WorldState`) on join and when a
player asks again (`RequestWorldState`). Kills, pickups, doors and quest stages can be applied twice
safely. Container changes can't (that would duplicate items), so:

- each session has a random ID, and container changes are numbered in session order;
- each player tracks which numbers its world contains (`containerNext`, plus the changes still waiting
  for their container to load) and stores that in the save's F4SE co-save (record `CONT`, v1);
- Hello and RequestWorldState say what the world has, and the server sends only the rest.

The receiving end is `ContainerLedger` (src/game/ContainerLedger.h, game-free and tested). Changes are
applied strictly in number order, whether they come live or in a `WorldState`: one that comes before an
earlier one waits for it (`gap=`, at most 8192; past that the newest is dropped, and `containerNext`
never jumps), a number already applied is dropped (`dupChanges=`). A gap with nothing arriving is asked
for again after 15 s, then 30 s, then every 60 s (`rerequests=`); a refused request (the server allows
3, plus one every 10 s) is covered by the next one. Should the server's log be shorter than the save
says (a host that crashed restarts from its last session file, written every 15 s), its answer to our
request starts below what we asked for and has no changes: the ledger goes back to the log's end, drops
what waited past it and logs "the server's log is shorter than our save" (`rewound=`). Only an answer to
a request we sent can do that.

After loading a save (including the reload after dying) the client forgets what it knew, reads the
save's record and asks for the session's changes again. The deaths and the player's moves from the
frame before the save or load are sent first (deaths first), so they are in that answer. So are the workshop reports still
waiting in their line (`WorkshopSync::TakeFromWorldBefore`; see "Whose world"). A save with no record of this session (made
alone, or in another session) takes this one from its first change, so the saves made from it on carry
one. Container changes carry who made them; the player's own are never replayed. Those made before the
loaded world (the save is from before them) are counted in `ownSkipped=`: replaying them would empty
the container without giving the loot back, or duplicate what they put in. Each report is remembered
with the world it was made in (counted by loads), so a move made just before a load counts whether its
echo arrives live after the load or in the catch-up. One known way to duplicate remains: put something in a
chest after saving, a friend takes it, reload: the reloaded game still carries it and the friend has it
too. `dupRisk=` counts it (our skipped deposit, then a friend's take of the same item from the same
container) until own changes are replayed as moves. A player who reconnects gets their old player ID back: Hello carries `identity`, a random
number kept in `Documents\My Games\Fallout4\F4SE\F4Multiplayer_player.id`, and the server remembers
which ID each identity had during its run (not while the old connection is still open; the client
also remembers every ID it had in the session).

Our player's pickups and container moves made while the link is down in a session (the 20 s before our game notices a
failure, and the reconnect) are seen only once, so they are kept and sent after the next welcome into the same session
(`Session::SendWorldEvents`, `src/game/LinkOutbox.h`, the outbox the quest stages use too); the server numbers a kept
move after the world state of the welcome, and its echo comes back as our own. They are dropped when the player leaves or
joins another session, loads a save, or has been down for 5 minutes (playing alone by then). A pickup and a quest stage
sent within 60 s before our game noticed a failure go again too (the server takes each once): the server may have
dropped us first, and they went into a dead link. A container move sent then isn't sent again (it would be numbered
twice); that would need a number of the game's own in the report. And a server restarted from its session file sends
a game it hasn't sent a world state this run, whose count is past what the file had, an empty world state at the
file's end first when this run has numbered changes of its own (the rewind above), then the changes from there: a
game that rejoined without loading anything still counted the last run's lost changes, whose numbers this run gave to
the host's new loot, and missed that loot. (Not covered: a game whose link fails between its hello and that answer is
taken as sent; it needs a run id in the protocol, specs/tla/README.md JoinSync finding 1.)

The health of the NPCs hurt in the session comes with the world state too (protocol 57, no new message:
`kActorHealth`, as live reports; `common/NpcHealths.h`). A game that runs an NPC reports its health only when
it changes (`HealthShare`), and the server used to pass each report on and forget it, so a game that joined,
rejoined after a crash or loaded a save had its copies of hurt NPCs at its own save's health (or a fresh
cell's) until the NPC's health next moved: the raiders were back at full health in that game, and a copy its
save had lower than the NPC could be killed early. The server now keeps the last report of each NPC from the
game that runs it, as it keeps what each wears, and sends it with every world state (on joining, after a load)
to every game but that one, whose own reading is the truth there; a copy not loaded yet takes it when it loads
(`pendingHealth`). Only NPCs hurt here: a first reading at full health (every NPC a game comes to run) is not
kept, one healed back to full is (a joiner's save may have it hurt). An NPC leaves the book when it dies, when
nobody runs it any more (released, or its game left: the next runner reports its own reading, and a cell reset
may have healed it), and with the session; at most 256 (under the client's 512 waiting reports), the oldest
healed one first. Kept server-side rather than having each runner report again when someone joins: the server
already knows who joins and who runs what, a load needs the same catch-up and tells only the server, and the
runners send nothing more (no burst of reports in every runner's game each time someone joins). A spawn's health
is not kept: a joiner places its copy some frames after hearing of it, and a report before then has nothing to
set (a spawn the joiner meets mid-fight stands at full health until its next report).

Until the session's world state has come after a welcome or a load (or 15 s have passed), the client
offers to run no NPC, and never one the session has dead (`WorldSync::MayClaim`, `SessionDeaths`): its game
can have it alive from a save older than the kill.

### Deaths that end (cell resets)

A killed NPC is dead in the session, but the game brings a cleared cell's NPCs back after days away. A
game that had an NPC dead here (it saw it die or its corpse load; a console kill that left an NPC essential in
that game standing doesn't count), learned of the death at least 10 s ago and then loads it alive takes that
as a respawn and forgets it was dead (`revived=` in `net status`), so it may offer to run it again. Only the
host's game is believed about it: its kUnowned claim on a dead NPC, at least `Options::aliveAgainGrace` (10 s)
after its last hello or world request and after the death, takes the NPC off the dead list (and out of the saved session) and gives
it to the host's game ("alive again in the host's world" in the server log); it can fight and hurt players
again. A joiner's game that has a dead NPC alive (its cell reset first, or its save is older) is told the death
again when it offers to run it, hits it or reports its hits on a stand-in, once it has gone on about the NPC for
`Options::aliveAgainGrace` (10 s: the host's game, walking into the reset camp beside it, is given that long to
bring the NPC back for everyone first) and then every `Options::remindDeadEvery` (5 s per NPC; "dropped: the
session has it dead" in the server log), and kills its copy (`WorldSync::TakeDeath`,
`killsRetried=`), so every game has it dead until the host's game brings it back; before, those reports were
dropped without a word and the joiner fought a copy alive only there. The host's game is never told again: its
offer is the revival. Whenever the server names a game that runs an NPC, every other game forgets that NPC's
death (`SessionDeaths::Ledger::OnOwned`, `corrected=`), whether its copy is alive or still a corpse; a death a game
reported itself in the last 3 s is kept, since the grant crossed the report. A death a game reported itself that the
server didn't take (from a game that wasn't fighting an NPC another game runs: its copy died of something only it saw,
a throw's blast its runner's game deals itself where the NPC doesn't stand there, a drop no hit explains) is forgotten
too once another game is still named its runner 5 s on (`Ledger::StillRun`, `NOT_TAKEN_AFTER`, `deathsNotTaken=`):
no owner message comes for it, since the runner never changed, and up to 0.16.1 the NPC stayed dead in that game for
good. A copy lying dead while its NPC lives in the runner's game (the runner's states for it still come: a runner
sends none for one dead or dying, `NpcSync::HeardDead`) and alive for the session as its game knows it is raised once
that has held for 3 s (`CopyRevive.h`, game-free and tested; WorldSync's `RaiseCopies`, the engine's
`Actor::Resurrect` with its inventory kept), at most 3 tries, 10 s apart, then left with a warning
(`copiesRaised=` tries/given up/story characters left). The raise itself waits, without spending a try, for a
runner's state less than 1 s old (`HEARD_NOW`: one heard within 3 s may be falling there right now) and for our
player's container menu on that body to close (`raisesHeld=` looks held for each). A character of a story (unique,
essential or in a quest's alias, other than a random encounter's: a friend's encounter followed here holds our copies
of its raiders in its aliases, `EncounterRuns`) is left as it lies. A copy turned to ash here (an energy weapon's kill: the actor
disabled with no 3D, a glowing pile in its place, `ExtraAshPileRef`) is heard dead by that (`NpcSync::IsAshed`: it has no body
to be loaded by, so `NpcSync::HeardDead` never had it) and raised too (`AshedCopy`, `ashRaised=`): one left disabled is
first enabled, so the engine loads its body, and raised as any other on the next try; one not disabled (as on the rig),
or still bodiless, is raised as it is, the engine putting its 3D back. Its ash pile is disabled. Before, a copy with no 3D was
never raised: on the rig a raider the joiner's save had as ash stayed unseen there while the host's game had it alive
and fighting, its hits on the joiner landing, after a cell reload too (2026-12-09, Concord). Before, the corpse lay until its own cell reset: on
the rig a friend's grenade killed three copies the friend's game still had where the host's game had them before it
restarted, while the raiders stood elsewhere in the host's game and lived on. A raised copy takes the health its runner last
told for the NPC (`RestoreHeardHealth`, `healthRestored=`): kept from every report, including those heard while the copy
lay dead (a joiner is told the health of every hurt NPC as it joins, before its own dead copies are raised), since the
runner reports again only when the NPC's health changes. Before, those were dropped, and a copy raised at the join stood
at full health for minutes while its runner had it hurt (the rig, 2026-12-09). CopyWatch's book of it goes with the raise (`CopyWatch::Raised`):
kept, the dead figure its fall booked would read the full health as a gain no report gave it and take it back to
1 health a tenth of a second on, with no report to set it right until the runner's game damaged the NPC. Hits by that
NPC on a stand-in in the runner's game reach the player even while their
copy is a corpse, on the other side of a door, not loaded or of a plugin they lack (`PlayerHits`: taken when
the reporting friend is within 20000 units, `hits: unseen=`; before, `AttackerHere` dropped every such hit and
the enemy could not hurt them at all). A dedicated server has no host's game, so nothing comes back there.
Nor does anything while the host's last world request went unanswered (refused for asking too often after a
burst of loads): its game may have the NPC alive only in the save it loaded, so the server waits for a request
it answers (the next load) before believing it again.

The host's save is the truth about the host's own kills (0.16.0, session file layout 44). The server keeps which
deaths the host's own game reported with no friend near (its kill, or an NPC found dead in its world; `hostDeaths` in
common/Server.cpp) and leaves them out of every world state it sends that game, after a hello or a load, as it leaves out a player's own
pickups; the corpse-position deaths sent ahead of the list skip them too. A save from after the kill has the corpse
anyway (the host's found-dead check reports it again, which changes nothing). A save from before it, a quickload or a
restart into an older save, has the NPC alive: nothing tells the host's game otherwise, it offers to run it, and the
revival above takes it off the session's dead list for everyone (a friend's copy that died is raised once the host's
game's states for it come, as with any revival). Before, the whole list went to the host's game after every load, so a kill
undone by a quickload was made again on every load, forever, and a cleared camp whose cell reset after a load (a
radiant quest days later) had its raiders killed on entry: the death was learned anew with each load, so the game
never took the reset for one. A death a friend's game reported still goes to the host's game, since that kill may be
in no save of the host's (a cell it never loaded); a later report of it from the host's game doesn't make it the
host's, nor does a friend's report make the host's kill a friend's. A death a friend may have seen is a shared event
and is replayed to the host's game as before (`friendNear`): a friend in the same interior cell, or outdoors in the
same worldspace within 8192 units of where it fell (of the host, for a found-dead report), or one whose game hasn't
said where it is yet. Without that, the host bleeding out mid-fight and loading the newest save, from before the
fight, brought the raiders back for everyone while the friend's copies lay as corpses that still shot at them. An
essential NPC the host's world killed (a quest's script) comes back the same way: its game's claim marks it essential,
which for any other death only undoes an older build's mistake. The host's game is known by its identity and the
local connection (`Player::local`), not its player id, so a host who rejoins under another id is still the host. Kept
in the session file as a list after the older build's deaths (`Snapshot::hostDeaths`); a session with none is still
written as layout 43 or older. A file before 44 knows no reporter, so its deaths go to every game as before (and
are still replayed after each of the host's loads, as they were). A dedicated server has no host's
game, so it keeps no such deaths: every death goes to every game, the player here longest's too. Joiners get every
death, as before: the host's world is the session's. No protocol change: nothing new on the wire.
Known limits: a quest stage the host's kill set (a radiant "kill the target") is still sent to the host's game after
the load that revives the target; a friend's loot taken from a revived NPC waits for its next death in the host's
game; and a cleared camp the friend's game cleared still has its NPCs killed on entry after a reset and a load of the
host's (that needs the reset seen in the game, not only the server's record).

### The opening (src/game/Story.cpp)

From a new game until "Exit Vault 111" (Out of Time, objective 1) is done, while the player is in the
pre-war world (`SanctuaryHillsWorld`) or Vault 111, the session leaves their world alone: its scenes
need their NPCs, doors and time of day as the game set them. Their game claims and copies no NPCs
(it releases any it ran), applies no world changes, quest stages, time or weather (they wait and are
applied once the player is out), takes no damage from friends' NPCs, gets no shared XP or map
markers, and reports nothing. They can't teleport, and nobody can teleport to them (status flag
`opening`). They still see friends who are in the same place. A mod that starts the game somewhere
else is never in those places.

A new character with no name yet counts as the opening too, wherever it is (`Story::Opening::kUnnamed`; log
`Story: in the opening (a new character with no name yet)`). The game gives a character its ID
(`BGSSaveLoadManager::currentPlayerID`) when its name is confirmed; until then a new game still has the last
character's. `CharacterBinding::Tracker` keeps it: since a New Game (`OnLoad` with a_newGame), with no load
since, and the ID still the one it had then, the character is unnamed (`Unnamed`). A change of ID that `Check`
sees with no load in between is the name being confirmed (frames are held from `kPreLoadGame` until
`Session::OnGameLoaded` has run, so a load's new ID always reaches `OnLoad` first): a joined game is bound to
the named character from then on, anywhere (log `Session: the new character is named: X -> Y`), so its own
saves load without leaving. Before, only a name confirmed in the opening was taken, and a friend who joined
before naming in an alternate start's own room was made to leave on the next load. Held as unnamed, an
alternate start (a room of the mod's own, or the Commonwealth) is left alone until named, and a host doesn't
start hosting (`host.err_opening_unnamed`): hosting opens the loaded ID's session file, which would have been
the last character's, taken in whole by the new world and written into with its kills and loot. After two
minutes held as unnamed (`kUnnamed`) outside the pre-war world and Vault 111 (`Story::InVaultPlaces`: a vanilla
start is unnamed there until the Vault-Tec form, and the mirror takes most players longer), a player set to host or join is told once per new game that the session
waits for the name, and that a save made before it has the last character's ID and would play in that
character's session (`session.unnamed_waits`). The notice offers no load as a way out: a start that never asks
for a name stays held until a save of it is loaded, and that save carries the old ID, which nothing can tell
apart, so the host would then host it under the last character's session file. Whether the game's own
character edit gives such a character a new ID is untried. Teleporting unnamed says so
(`party.cant_teleport_unnamed`), not Vault 111. A new game in Vault 111's opening of the game's own start (Out
of Time running: `Story::InVaultStart`; not the pre-war world alone, where some alternate starts make the
character at its mirror and move the player on unnamed, and an unnamed vanilla start is held there as unnamed
until the cryo pod) is not held as unnamed
(`Tracker::OnVaultOpening`): the vault holds it as it always did and lets it go when the player leaves, so a
Vault 111 start is held no longer than before even if the game gave the new ID before the new-game message
(naming would then change nothing). An alternate start that walks into the vault's places doesn't count (Out of
Time never starts there, so `Story` sees them as the opening's): unnamed, it stays held for its name there
(`Story::Opening::kUnnamed`, not `kVault`) and after it leaves. The rule is `Story::Decide`, free of the game
and tested on its own. A load's start (`kPreLoadGame`,
`Session::OnBeforeLoad`) ends the unnamed state too: should its end never come (frames go on after
SaveLoadHold's 60 s limit with no `OnLoad`), the save's ID is not taken for a name outside the opening. The dev channel is exempt:
the rig's character from `coc` at the main menu never gets a name, and its session files are its own
(`dev.`). Untried with any alternate-start mod (dist/INSTALL.md, Alternate-start mods). Only the ID's low 32 bits name the character (CharacterBinding::Character): a save's file name holds them and a letter the game loads back into the high half ('_' 0, 'M' 1 once the game has a mod's plugin), so the same character's quickload can bring another high half than the game had in memory.

## Moved objects (src/game/MovedObjects.cpp, ObjectShare.h, common/ObjectMovers.h)

A loose object a player grabs with the use key (a broom, a bottle, a tire: a plugin's reference of a junk, moveable
static, aid, ammo, book, weapon, armor, note, key or ingredient form, loaded with a body physics moves) is shared while
held, when let go of or thrown, and where it comes to rest. Never: actors and corpses, quest items (in a quest alias),
references made at runtime (dropped items, spawns, workshop builds: all 0xFF......), what SaveGuard keeps out of saves,
power armor frames, and nothing in workshop mode (WorkshopSync's).

- Held: our game polls `PlayerCharacter::grabbedObject` each frame. While it moves in the player's hands, its pose goes
  15 a second (twice a second while still) as `kReportObjectHold`, unreliable, **in the holder's frame**: an offset to
  their right, ahead and up, and its rotation turned back by the holder's heading (as a whole: a reference's angles are
  R = Rz(z) Ry(y) Rx(x), rows its axes, and carried round by a heading d it is R Rz(d), so a tilted object's x and y
  angles change as it turns; its angles are read from its 3D, which the reference lags behind while held). The
  friend's game makes its copy keyframed and collide with nothing (gravity and its own physics leave it alone, and it
  can't shove the stand-in) and draws it each frame in front of its own stand-in of the
  holder (the stand-in's smoothed place and heading), eased towards the newest hold (time constant 60 ms). So it stays
  in the stand-in's hands as they walk and turn, however far the stand-in is drawn from the holder's own place.
- Let go (dropped, or let go of while turning or walking, which flings it: the game has no throw button for a
  held object): 80 ms after the release the holder's game sends `kReportObjectRest` kLetGo, reliable, with where it left
  their hands (world place, cell or worldspace) and its launch velocity measured over those 80 ms. The friend's copy is
  physics again, put there and given that velocity, so it flies as it did. Once it lay still for 600 ms (or after
  10 s), the holder's game sends kRest with where it lies; the friend's copy is put there if its own physics settled it
  more than 1 unit or 0.02 rad away.
- One mover at a time (`ObjectMovers::Book`): the first grab wins. A friend's hold of an object someone else holds is
  refused and answered with the holder's last hold; that game turns its copy off and on again (the engine drops a grab
  whose 3D goes) and says nothing of it until its player lets go. After a let-go the rest is the thrower's to report
  for 12 s of flight and 3 s after it rested, but a friend may grab it meanwhile (handing it over). A holder who stops
  sending for 2 s, or leaves, holds it no more.
- Knocked about: four times a second our game looks at up to 256 loose objects within 1500 units. One that moved with no
  hand on it and came to rest is reported (kRest) when our player moved it (stood within 160 units of it, or hit it in
  the last 3 s: TESHitEvent), 8 at once and 3 a second at most, whether or not a friend is near (the session keeps it,
  below). What a friend's move put somewhere is quiet for 4 s (our physics settling it is not ours to report). At rest
  means it moved under a unit (and turned under 0.02 rad) from where it last moved for 0.6 s, or 15 s went by. One of
  ours that moves again within 10 s of that rest (a ball rolling on after it slowed, or still rolling when we gave up)
  is still ours and is reported again where it truly rests (`KnockWatch`'s follow-on: the same scan, nothing more looked
  at), unless a friend's move put it there, someone picked it up, or a friend's blast reached it. Rests that only the
  follow-on claimed stop after 8 in a row (`FOLLOW_ON_MAX`: a thing that swings for hours is not reported for ever), and
  the follow-on is gone once the scan has not seen the object for 3 s (a loading screen, a cell that unloaded).
  A blast flings a can far past its own reach (its radius and 128 units) and past our player's near range in the moments
  between two looks, so a blast reaches an object by where it lay before it moved as well as by where the scan first
  finds it moving, and that claim, made once when it starts moving, is held until it rests. An object something of ours
  set going that is still moving (or at rest and owed, or in its follow-on) is looked at wherever it has flown, past the 1500 units (`KnockWatch::Tracking`, at
  most 64 beyond the scan's own range a scan), until it is said or its 15 s, owed or follow-on time is up.
- A friend standing by it changes nothing: each game reports what its own player, NPCs and blasts moved and what rolled
  on from its own rests, and a rest two games claim (both players stood by the can one kicked; a friend stood in the
  pile a grenade threw about) is settled by the server: the first rest holds for 3 s (`ObjectMovers::SETTLED`), a second
  player's rest of the object within it is refused and answered with the first, to the refused game alone, so that
  game's copy goes where the session has it instead of staying where its own physics left it. A copy a friend's rest put
  down in our player's own body (or in their stand-in's, where their player is not) is pushed out by our physics to a
  place their game knows nothing of: if our player, an NPC of ours or a blast of ours is by it as it moves on from their
  place, it is ours again, whatever blast of theirs still reaches it (their throw of it ended with their rest), and is
  reported where it lies once the 4 s quiet after their place is over, past the server's 3 s, so their rest and ours
  never cross on the way, at most one such rest per object goes back per quiet and `ECHO_MAX` (3) per `ECHO_WINDOW` (120 s), so two games whose physics never agree on where it lies stop trading it. A copy that only settles on its own
  after their place, with nothing of ours by it, stays where it lies, unreported.
- Later (`ObjectMovers::Places`): the server keeps where each object came to rest last (a kRest it relayed; up to 2048,
  the one moved longest ago forgotten first; a pickup ends it; a joiner's game may add 512 new objects a run,
  `maxObjectPlacesPerPlayer`, never more whatever `--max-share` says, so made-up ones can't push out the host's), saves it with the session (layout 36, as kObjectRested
  packets) and sends it with the world state after a join or a load, as `kObjectRested` naming nobody (playerId 0). A
  game puts each where it says once the object is loaded in that space and the place is within 8000 units of its player
  (WorldSync's retry, as references load and as the player changes cell), however far from where its save had it, but
  not while anyone moves it; a friend's live rest for an object it doesn't
  have loaded waits the same way (at most 4096 waiting; a flood of those drops the rests waiting of the friend with the
  most, the flooder, never the catch-ups or anyone else's). While a place waits, our copy still lies where our save had
  it, so a friend's hold, let-go or rest of that object is judged from the waiting place as well as from our copy
  (`ObjectShare::FromWhereItLies`: their move starts where the session has it), and a move our game doesn't apply leaves
  the place waiting, or their rest when it is too far even from the place (`StillWaiting`; a hold ends the wait once it is drawn here). So a friend who loads the cell later, and every save loaded later, has the object
  where it was left. No new message (an older game takes a catch-up as a rest, if the object is loaded then). A known
  limit: a reference moved this way keeps its parent cell, as one a friend carried across a cell border does.
- Knocked about by NPCs and blasts: the same scan also reports an object that came to rest after an NPC our game runs
  stood within 200 units of it (`ObjectShare::Answers`: the session knows the NPC and the server made our player its
  owner; a copy of a friend's NPC, one nobody runs yet and a stand-in are never ours), or after an explosion of ours
  reached it (within its radius + 128, for 4 s after our scan first saw it). An explosion is ours when our player or an
  NPC we run caused it (`Explosion::GetActorOwner`); one our game set off for a friend's throw (WeaponFire's copy), a
  friend's stand-in's or another game's NPC's is theirs, and an object a blast of theirs reaches is never reported here
  whatever else moved it, so exactly one game reports each object (a trap's explosion, with no cause, nobody's), unless
  a blast of ours reached it as well: both players threw at one pile. With theirs alone deciding, each game left every
  such object to the other and no rest was said for it (the rig: 16 of 40 items apart, up to 597 units); now both games
  report it and the server keeps the first rest and answers the second game with it (`ObjectMovers::Book`, above). Same
  budget as every knock (8 at once, 3 a second), and a blast reports at most 64 objects; the rests the budget has no room
  for (a blast's, or any other of ours: one rolling on by the follow-on) wait up to 24 s for it, and one that waits is
  still ours if another can knocks it on meanwhile. The cap was 16: a grenade in a cluttered room throws 20 to 40
  objects, the ones nearest it fly furthest and rest last, so on the rig every throw said 16 to 18 rests and the pile's
  own cans, past the cap, lay hundreds of units apart in the two games. `knocksDropped=` counts rests of ours never said
  (past a blast's cap, or still waiting after 24 s). No new message: kReportObjectRest as before (`objects` in
  `net status` adds `blasts=seen/noted`).
- Moved here alone by a friend's blast: their explosion goes off in our game too, and our physics throws what it
  reaches its own way. Their game says where each object it saw move came to rest, and our copy is put there. One their
  game says nothing of did not move in theirs (a can at the blast's edge that only our copy of the explosion caught: on
  the rig one lay 76 units off for good). So an object a friend's blast (and no blast of ours) moved here is remembered
  with where it lay before (`KnockWatch`'s `back`), is still looked at past the scan's range like one of ours
  (`Tracking`, after ours), and is put back where it lay, placed and stopped as a friend's rest would put it
  (`KnockWatch::Due`, `MovedObjects`' scan; `putBack=` in `net status`'s `objects`), when all of this holds: it rests more than
  20 units from where it lay (`PUT_BACK_DISTANCE`), has rested 5 s (`PUT_BACK_AFTER`; one that rolled on waits from
  its last rest), and every friend's blast that threw it is proven and its game quiet. The proof is kept for each blast
  and is the word of one player only, the one whose game answers for the blast (`BlastBook::From`: the player whose
  report our game set the explosion off for, the stand-in's player, or the one whose game runs the NPC that threw it;
  `MovedObjects`' `NoteBlast`): that player's game said a rest, since ours started moving, for an object that this
  blast and no other of the friends' moved here (`KnockWatch::Heard`), and has said no rest of anything for 4 s
  (`PUT_BACK_QUIET`: their rests come 3 a second while any wait, so that gap is the end of them). A game that says
  nothing at all of a blast (its player too far to scan the pile, an NPC's grenade far from the game that runs it) is
  not one whose silence about one can means anything, and what that blast threw here stays where it lies. One time
  for every friend and every blast was not enough: the rests a friend said for their own grenade let what their NPC's
  grenade threw here, unreported, go back, and with three players any friend's rests did for any other's blast. Only
  a rest a game said as the object came to rest counts (a live `kRest`, with its sender): an object drawn in a
  friend's hands, a let-go, a catch-up and a rest that waited for our game to load the object prove nothing and keep
  nothing waiting, and another player's rests neither prove a blast nor hold its put-backs up. A blast nobody is known
  to answer for (a trap's, an NPC nobody runs) is never proven; an object more than one friend's blast threw goes
  back when each is proven, and never when more than 6 reached it. Their rest for it (applied here, or named
  somewhere ours could not be put: `KnockWatch::RestHeard`), a hand on it, a move of
  ours of it, 3 s out of the scan or 45 s (`PUT_BACK_GIVE_UP`) end the wait; at most 16 go back a scan, and only ones
  that scan looked at. A rest of theirs that comes after the put-back (theirs rolled on late) is applied as any other.
  Known limits: a rest their game dropped (past its blast's 64, or still waiting after 24 s) or never saw (their scan
  reaches 1500 units round their player, ours round ours) leaves our copy put back where it lay while theirs was flung;
  `knocksDropped=` in their log says when. Blasts so close together that every object is in reach of more than one (a
  cluster's children) are never proven, since no rest is word of any one of them, and neither is a blast that threw
  nothing in both games alike: what they threw here stays where it lies, as before there was a put-back. No message:
  nothing is sent for a put-back.
  A known limit: an explosion with no cause of ours, a trap's (a mine, a tripwire's grenades) or a destructible
  object's own (a car going up, a barrel), goes off in every game (TrapRules, `kDestructions`) but knocks nothing for
  anyone to report, so what it throws about lands where each game's physics puts it, and can lie apart in each.
- Bandwidth: holds 15 a second of one object while a player holds it (about 40 bytes each); rests a few a second.
  Server: 20 holds a second a player, and a rest budget of 24, 6 a second, kept across rejoining.
- HavokGuard's rules hold: every pose written is finite and in the world (`ObjectShare::Writable`), velocities are
  capped at 5000 units a second, and physics is only touched on the main thread. Before a save or a load, and when the
  session ends, every copy held still for a friend is physics again.
- `net status` has an `objects:` part (holds sent/applied, let-gos, rests, knocks, refused grabs, bad poses); the dev
  channel's `objects` prints it, `objects grab` what our player holds, `objects probe <ref>` a reference's place,
  angles, 3D transform and bodies.

The opening's own quest stages are every player's, never shared (StageRules::IsOpening): MQ102 below 10
(10 is set by the trigger at the top of the vault's lift, 12 s after it fades the screen back in) and
all of DialogueVault111, a dialogue quest whose stages aren't in order, so each game that went through
the vault has a different set of them. Set from a friend's game once the player was out, its 40
activates the vault's cryopod with the player and its 98 and 100 start the mirror and lift scenes, whose
script fades the screen to black and leaves it so until the trigger at the top fades it in. They are not
reported, not part of the host's baseline, and dropped if they come anyway (an older version's report,
a session file). While this game is in the opening, no friend's stage that moves the player is set
(Verdict::kOpeningWaits): only that quest waits. A friend still in it holds nothing here: with three or more in the
session, the others go on side by side, their stages that move the player set as ever, and the friend's own game
holds them while they are in it.

### Shared quest rewards (src/game/QuestRewards.cpp, common/RewardBook.h, src/game/RewardLines.h)

On a shared quest every player gets the full reward (caps, items, XP) when any of them turns it in. Most of it already
reaches everyone: a stage's own fragment (its `AddItem`, its `RewardPlayerXP`) and the quest XP the engine gives as a
stage completes the quest (`questCompleteXPGlobal`) run in every game the stage is set in, and QuestSync sets a friend's
stages here live and at a join's catch-up, once per game (a stage done is not set again). So that part is given once
per player with nothing added. (A scan of the four masters' fragments, 2026-11-10: about 600 `AddItem`s on the player in
stage fragments, about 45 `RewardPlayerXP`s; the stages that move the player, which wait for a friend's game to be
near, give items only in debug quickstarts.) What never reaches a friend's game:

- *A line's reward*: a dialogue line's fragment (`TIF_*`) runs only in the game of the player who heard it (Inst302's
  500 caps, MS14's caps and chems, the surgery key). tools/rewardscan.ps1 reads the masters' INFO fragments and writes
  src/game/RewardLines.h: each line that gives our player items and takes none, with the items and counts (a leveled
  caps list is "any caps"); 45 lines.
- *A turn-in stage's*: a StageRules kPays stage takes from the player (the fern flower handed in, the space suits), so
  a friend's game never sets it (they would pay) and never gives what it gives back, nor the quest XP when it completes
  the quest (FFDiamondCity03 30, V81_00_Intro 400, DLC04MS02 500, MQ105 177, V81_03 3; the sales rows too).

*Mirrored.* The game that turned it in claims what its player got (`RewardBook::Capture`): items from nowhere
(`TESContainerChangedEvent` from 0 into the player; not a pickup, which comes with an activation of the same item within
2 s, not shared storage's, a gift's, a reward given here, nor anything while a crafting, workshop, barter or container
menu is open) and the player's own XP gains outside a kill's window (`Party::TrackXp`). A line is seen while our player
or who they talk to says it (`high->greetTopic->info`, a RewardLines row of a quest `QuestSync::SharesHere`); it claims
only its row's items, up to their counts, from 1 s before it was first seen to 3 s after it was last. A kPays stage of
our own claims what is left from 1.5 s before it was seen done to 3 s after (a stage a line sets waits for that line to
close first, so neither takes the other's), and the XP only if the stage itself completes its quest. Which turn-in
stages complete their quest, and which stop it, is in RewardLines::TURN_INS, written by tools/rewardscan.ps1 for every
kPays row from the quest records' stage log entries (QSDT flag 0x01, Complete Quest) and the stage fragments (`Stop`,
`CompleteQuest` on the quest itself): FFDiamondCity03 30 completes and stops; MinRecruit02 90 (the ransom paid) does
neither, but sets 400, which sets 450, which completes the quest. Those are no kPays stages, so QuestSync sets them in
the friend's game too, where the engine gives the quest XP: claimed with 90 as well, it would come twice. The claim goes
to the server as kReportQuestReward (35); the server numbers it within its run, keeps it for that run
(`RewardBook::Ledger`, not in the session file: its layout is unchanged) and sends it as kQuestReward (146) to every
other welcomed game, with the run's id: random and non-zero, new each time the server starts. A Steam host's address
is the same when they host again, or when the server restarts from its session file, so a game that stayed up would
otherwise take the new run's rewards 1..N for the ones it had; its Receiver forgets the ids it judged when the run
changes. A game away when a reward is claimed gets it with its next welcome. One whose link died unseen is the same:
the transport calls a peer gone only after 20 s of silence, so a reward sent in the 30 s before a player's leave
(`RewardBook::UNSURE_SEND`) is not counted as theirs, and their rejoin's welcome sends it again (`Ledger::Left`; the
server logs "left within 30 s of being sent N reward(s)"); a clean leave right after a reward is the same. A game that
did get it judges it had by its id: the ids it judged are kept in its saves (co-save record `QRWD` v1: the run, a count
and the newest `MAX_KEPT` ids, `Receiver::SaveRecord`), so a game restarted from a save made after the reward has it,
and one from a save made before gives it (that world never got it). A load replaces the ids judged with the save's
(none without the record), and joining another server keeps them under their run. Items cross load orders by FormTranslate; an item made at
runtime is never claimed. Each friend's game gives it once its player is in the world and alive (`AddObjectToContainer`
under its own flag, so it is not claimed back; XP by `Party::GiveQuestXp`), and says so on the HUD (`quest.reward`).

*No double.* The server refuses the same line or stage from another player within 60 s (both turned it in, each game
gave its own) and the same player's repeat. A friend's game skips (`RewardBook::Receiver`, logged with the reason):
an id it judged already; the same line or stage it reported itself within 60 s; a stage reward whose stage is done here
(our game ran it: a friend's kPays stage is never set here, so done means our own); a line reward of a quest our player
completed before any friend's stage of it was set here (`QuestSync::FriendMoved`: they finished it on their own and got
the line's reward then). Stage fragments are not mirrored at all, so they cannot double. A friend's reward of a line or
stage our own game is still claiming (our player heard the same line a moment after the friend) waits until our claim
closes, so our report, if any, comes first and makes it a twin.

*Checked.* A reward is a game's own word about what its player got, so both ends hold it to what an honest turn-in can
be. The server (`RewardBook::Gate`, before the Ledger) refuses a line's reward with XP (a line's script hands over items
only), an item past 10000 (`MAX_COUNT`) or XP past 20000 (`MAX_XP`), a stage's reward for a stage that player's game never
reported done (an honest game reports the stage first, as it sees it, and claims the reward 3 s later; kept by the
identity their game says hello with, so a reconnect between the two doesn't lose it), the same player's same line or
stage again between 60 s and 10 minutes after (`REPEAT_GAP`; within 60 s it is the Ledger's repeat, a resend), and
rewards past a turn-in's pace (8 at once, then one a minute: `PACE_BURST`, `PACE_EVERY`). Each kind of refusal is logged
once a connection as "player N"; nobody is sent the reward. A friend's game (`RewardBook::Fit`, before the reward waits)
gives a line's reward only for a RewardLines row of that quest here, only that row's items, each up to its count (2000
for an open one, `ANY_COUNT`) and no XP, and a stage's only for a turn-in of TURN_INS here (not a kRepeats one), its items
up to 10000 each and its XP (up to 20000) only when the stage completes its quest, as `Capture` claims them. Anything
else is cut, and a reward that is no line or turn-in here, or has nothing left, is not given and its stage never marked
done (logged once per player). Every honest claim fits whole: a test feeds each RewardLines row and a completing turn-in
through `Capture` and `Fit`. What is left: a modified game can still report the turn-in stages of TURN_INS and their
rewards within those bounds, at that pace; the stage reports themselves are a game's word as before.

*Closed once given.* A friend's game that gives a turn-in stage's reward closes that turn-in, or its player could hand in
their own fern flower later and get it all again from their own stage (the maintainer's choice, 2026-11-10: every
player gets the full reward once). `QuestSync::CloseTurnIn` marks the stage done without setting it: the done bit
alone (`QuestStageLayout::MarkDone`, the quest's stages marked changed for the save), so its fragment, which would give
the reward again and take the delivery, never runs, and the engine, which doesn't run a stage done already again,
then refuses the player's own turn-in. Not `TESQuestStage::SetDone`, whose walk of the log entries would complete the
quest through the engine, with its quest XP, which the reward has already. Where the stage completes the quest
(TURN_INS) the completed flag is set directly, and where its fragment stops it, the quest is stopped (`stopquest`), so
its dialogue goes. A quest whose stages are in order also gets the stage as its current one, so a friend's earlier
stage still to come is known as passed. All of it is known as a friend's: not reported back, nor as our completion.
So the reward of a turn-in stage waits while a friend's stage of its quest still waits in QuestSync's queue (our player
in a conversation or a scene, the quest not yet started here for the session) that the closing would drop: a lower one
(the quest moved up past it), or any one when the turn-in completes or stops its quest (`RewardBook::HoldOf`,
`Hold::kEarlierStage`, logged once). Given first, the closing would drop those stages and their scripts would never run
here (the giver's DLC04MS02 space suits handed in while the friend talks to a vendor, its earlier stages still queued).
After 10 minutes of waiting (`EARLIER_STAGE_HOLD`: a stage that waits for good here, its quest stopped here before)
it is given anyway, with a WARN. Our player's own turn-in of it meanwhile makes it theirs (a twin, or the stage done
here). The closing relies on the engine not running a stage done already again, which it does for a quest with Allow
Repeated Stages (DNAM flag 0x0008), so tools/rewardscan.ps1 records that flag too (`kRepeats` in TURN_INS): no game
claims such a turn-in, and a test names each one, so a new one fails until it is looked at. The only one is DLC04MS01
75 (the Quartz goes to Sierra; the player gets nothing back).
The companions' quests (`QuestRewards::COMPANION_QUESTS`: each companion's own quest and their personal quests) are
never shared as rewards, either way, whatever their rows in the tables: a companion is each player's own. MacCready's
hire is paid at COMMacCreadyQuest 30/40/50; shared, the hirer's pickups in the window around it would go to the
friends, and closing the stage in their saves would mark the hire done there, which is how a game knows it hired him.
So no game claims a stage or line of one (his toy soldier included), and a friend's reward for one is neither given nor
closed.
The other way round (taking back what a later own turn-in gives twice) was not chosen: a stage's script takes and
gives in one go, and its items can't be told from others' afterwards.

*Away or not yet here.* The ledger knows which identities' games have each reward (the giver, everyone it was sent to);
one joining or coming back later is sent what it lacks with its welcome, once. Not covered: a player away for the
whole run of a server (the ledger is not saved), a reward given again after loading an older save (not re-given), and a
reconnect that changed servers (the old server's ids go).

*XP and catch-up XP.* A mirrored reward's XP is given with `player.modav experience` and credited as a share is
(`xpCredit`), so it is neither reported as kill XP nor topped up by catch-up XP (common/CatchUpXp.h tops up kills only).
The giver's quest XP is the quest's (TrackXp withholds kill XP when a stage changed in its window), and only XP outside a
kill's window is offered to a stage's claim.

Known limits: XP from a speech check said in the window of a turn-in stage that completes its quest counts as the
stage's (a stage that doesn't complete it claims no XP); something harvested in a stage's window too; rewards given by
scene and terminal fragments (5 and 6 in the masters) are not mirrored. A line's reward can still come twice: nothing
closes a line in a friend's game, so a friend who later hears the same line in their own game gets their own reward
as well (the 60 s twin rule covers only the same line heard together). Most reward lines are closed in practice, since
their fragment sets a stage that is mirrored and moves the dialogue on, but a line that only gives items, or one kept
from repeating only by Say Once (per game), can be heard again. A friend's turn-in reward that reaches a game before
the stages that came before it (a world state the server holds back for its rate limit, or the moment after a load,
before the session's stages arrive again) isn't held for them. The protocol
VERSION is not bumped by this change; the release that ships it does.

### The follow offer (StageRules::Verdict::kOffer, QuestSync.cpp, Party::OfferFollow)

A friend's stage that moves the player (kMoves: through the Institute's teleporter, into DN070's
cave) is set only with the friend who did it near (NEAR_FRIEND, 6000 units). A player farther
away is no longer just skipped: while the stage is live, the HUD says "<friend> is going into <quest>: hold <key> to go
with them" and the teleport key is aimed at that friend (as when a friend goes down). For OFFER_FOR (90 s) the stage's
quest waits (other quests go on; behind a bridge, everything that came after it waits, as behind its warning: MQ206's
teleporter offered, the MQ207 it starts must not run here first); the moment the player is beside the friend, by the
teleport key or on foot, it is set as it would have been live beside them, and the log says "set ... after arriving
beside player N by the teleport key" (Party::TeleportedTo, the teleport's landing) or "(came near them)". While a
teleport to that friend is on its way (Party::TeleportingTo: their cell loading) the player is not beside them yet, and
the offer's 90 s count only time it was judged: a loading screen (the queue paused: a gap of more than 2 s between two
judgements) or the teleport's flight doesn't eat them. A friend who leaves ends the offer (the log says so). Not taken up in 90 s, it goes as before: skipped, or, for a bridge (a stage nothing else would
make, MQ206's), the 10 s warning and then set anyway. Only a live stage is offered: one caught up from the session (a
joiner, a load) never is, nor one from a friend not known to this game, nor while this game is in the opening. The
teleport's own refusals stand (a conversation, a scene, furniture, Survival, a place this game lacks): when one holds at
the offer, the HUD says so on the next line, and the key works once it no longer holds, within the 90 s.

Kellogg's memory is the lounger's player's alone (StageRules::SOLO). Its way in, Dangerous Minds' MQ202 160 (the player
sat in the lounger, controls taken), 170, 200 (the lounger's scene), 300 (the lounger) and MQ203 10 (MQ203Script.StartQuest:
the Pip-Boy, weapons and talk taken, kept in the save, and the player moved into the memory), is never set from a
friend's game: not beside them, not offered, not caught up. Up to 0.18 a friend beside the lounger was pulled in; the
memory's progress in their game then came from the lounger player's stages, and their only way out, MQ203 1000
(FinishQuest), was set only beside that player as a mover (a player in the memory's cell is rarely beside them as the
stage comes; caught up after a load it was skipped for good): left in the memory without a Pip-Boy, weapons or talk,
save after save (Nexus, 0.16.0). A friend now gets what a far friend always got: the rest of MQ202 and MQ203 (no move
among them), MQ204 on from the friend's game and Nick's talk (SKIPPED_STARTS), but for MQ203 100 and 120, the memory's
own (SOLO rows with own set): 100 (set by StartQuest) starts Amari's voice-over scene, which sets 120, whose IntroDone
pauses the first memory with its look on the screen (MQ203Script.PauseMemoryScenes: Apply PausedImod, a blur). Only the
memory's walk (StartMemory, as the player steps into a memory) and its way out (FinishQuest) take it off, and neither runs
in a friend's game: up to 0.29.8 that friend's screen stayed blurred for good (Nexus, 2026-12), in every save made since too. After each load, our player in no memory's place and not inside Kellogg's (MQ203 10 done here, 1000 not), the look is taken off (LoungerRescue::PAUSED_LOOK, MemoryLounger). tools/questscan.ps1
-Imods lists every shared stage that puts an image-space effect on the screen; of the memories' (Kellogg's, the Memory
Den's, DiMA's) every one is SOLO or a quickstart but DiMA's way out, whose effect needs its player in the memory. MQ203
1000 is set in a game whose player is in the memory (MQ203 10 done there: their own lounger, or an older version's pull), live or caught up, near or far,
whatever else holds stages (the log: "setting ... this player is in the memory ..., and it brings them out and gives
back their controls"). A joiner's save left in the memory is brought out at its next join (the host's baseline carries
the host's 1000). A host's save left in the memory (pulled in by a joiner's lounger under an older version) is brought out
only while the server's session still holds the joiner's 1000 (a joiner sends no baseline): with a new or reset session
file it stays in, and the console's `setstage 229EA 1000` brings that player out. In a game that isn't in the memory it is
skipped ("it brings the player out of a memory, and this player isn't in it (SOLO)"): it would sit the player on the
lounger and play the memory's exit. There, where the friend's first stage of MQ203 after its 10 started the quest (its 20,
which MQ203Script.StartQuest sets about 4 s after its 100), the way out still ends it
(StageRules::ClosesOutside, QuestSync's CloseMemoryHere): 1000 marked done without its script, its log entries in the
journal, the objectives still shown completed and the quest completed ("closes the memory's quest here, whose player
isn't in it"), so the memory's objectives don't stay in the Pip-Boy, as they did for a far friend up to 0.18; an older
save's lingering MQ203 is closed by the next catch-up that carries 1000 (a joiner's, at its next join). The close first
shuts the door, MQ202 160 marked done the same way where MQ202 runs: the friend's own lounger (MQ202's alias
PlayerMemoryLounger, DefaultAliasOnActivate: 160 once 155 is done, no turn-off stage) still takes them in until MQ202
stops (320, by MQ204 15, the lounger player's talk with Amari after the memory), and in a memory whose way out is done
neither its end nor the console could bring them out. With 160 done the lounger does nothing, as in a game whose player
did the memory. If 160 can't be marked, nothing is closed (MQ203 stays in the Pip-Boy). Nothing is closed either where
MQ203's or MQ202's lookup failed (the player may be in the memory), nor where 160 is done and MQ203 10 not (the player
sat in their own lounger and is on the way in; "closes nothing here"): there a player who ends up in the memory gets out
at the next load's or join's catch-up, which carries the friend's 1000 again (the session still holds it, and with MQ203
10 done there it is set), or by `setstage 229EA 1000`.

The Memory Den's own memory (FFGoodneighbor01, Irma's lounger before Nick is found) is its player's alone too, with its
way out unshared. 30 (the player sits down) takes the movement, the menus and activation, sits them in the lounger and
starts the lounger scene, which sets 40: FFGoodneighbor01MemorySequence 10, whose StartQuest takes the fighting and the
menus and moves the player through the den's magic door into the memory (the cell of Kellogg's memory). Its 15 sets 45,
which gives back 30's controls; Amari's voice-over scene then sets MemorySequence 85, the way out (FinishQuest: back onto
the den's lounger), which sets 60, the wake-up scene; its phases set 70 (the player out of the lounger) and 80 (stops
MemorySequence). MemorySequence is no shared quest, so the way out runs in whichever game went in. But 30, 40, 70 and 80
were movers (set beside the friend who did them) and 45 and 60 plain: a friend beside the lounger was sat down and taken
in with them, and the lounger player's 60 started the wake-up scene in the friend's game, whose 80 stopped the friend's
sequence before its way out (left invisible, the HUD in memory mode, the menus taken). And a stage is set once: a game
that had 45, 60 or 80 from a friend ran its own visit later without them (30's movement never given back, or the
sequence never stopped). So all six are in StageRules::SOLO (30 and 40 as the way in, 45 to 80 as the memory's own),
never set from a friend's game; each game's sequence sets them for its own player, who can sit in their own lounger
until Irma's 100 (the story's MQ103 30) stops the quest. A friend's other stages of FFGoodneighbor01 (Irma's refund, 85;
her 100, which stops the quest) wait while this player's MemorySequence runs, from sitting down to getting up
(StageRules::MEMORY_WAITS; "waits: this player is going through its memory").

DiMA's memories (Far Harbor's DLC03MQ04_01 to _05) take their player in by a terminal and from one memory to the next by
a trigger in the memory, neither a stage: no friend's stage takes anyone in. The one stage whose script does,
DLC03MQ04_01 1 (EnterVR on the first memory), is a quickstart nothing in play sets; it is a SOLO way in now, so a
friend's console can't pull anyone in. The way out, DLC03MQ04_05 350, calls EnterVR(False), which does nothing where
that memory isn't the player's now and brings out a player who is in it: it stays a mover, set beside the friend who did
it (out of the memory then), and a player in a memory gets their own from their own scene.

While the player stands in a memory's place (StageRules::MEMORY_PLACES: the interior cell MQ203KelloggsBrain, Kellogg's
memory and the Memory Den's; the worldspace DLC03VRWorldspace, DiMA's), any other friend's stage that moves them waits
until they are out (Verdict::kMemoryWaits; "moves the player, who is in a memory; waiting until they are out"): it would
take them out with what the memory took still taken (a bridge was warned and then set). Kellogg's way out is still set
there. The teleport key refuses both ways: out of a memory ("Can't teleport out of a memory": its player could neither
finish it nor get back what it took) and into one ("<player> is in a memory": up to 0.20 a friend could land beside the
lounger player in Kellogg's memory without its way in), the follow offer too.

None of this works unless MQ203's stages reach the friend. MQ203 has no objectives at all, and a quest of a shared type
counted as started (its stages reported, live or in the host's baseline) only once an objective was shown, so its
stages were held as "done before the quest was started" and dropped after 60 s: no friend ever got its 1000, live or
from the baseline (a rig run of this change). MQ204's 10 and 5 were lost the same way (its first objective shows at
15). StageRules::CHAIN_STARTS names such quests with the SOLO way in that led to them: MQ203 with MQ202 300 (the
lounger, which sets its 10), MQ204 with MQ203 10 (the game whose player went in gets the way out, which sets MQ204 10).
Where that way in is done and the quest runs or has stages done, it counts as started (QuestSync's SessionStarted): its
stages are reported live and in the host's baseline (MQ203 stopped by its 1100 still has its stages), and a friend's
are set without starting it again. A SOLO way in is never set from a friend's game, so in a friend's game neither quest
is its player's own: its first friend's stage starts it there for the session, as any quest's. MQ204's 5 is done after
its 10 (Amari's wake-up scene, which 10 starts, sets it as it ends). Its script enables Virgil (in the Glowing Sea;
nothing else enables him), sets MQ203 1100, completes MQ202's objective 110 and shows its 120: no move, no controls. A
friend's game would pass it as behind 10 (as any ordered quest's lower stage), and the friend's own copy of the scene is
Amari talking to a lounger nobody is on there, so that game's Virgil would never be enabled, in the session or in the
friend's save after it. StageRules::SETS_AFTER (by hand: a lower stage that play, not a stage's script, sets after a
higher one, which GOES_BACK's scan can't see) has it taken where 10 is done and 5 isn't, until MQ204 15 is done there
(15 sets MQ202 320, which completes and stops MQ202, and 5 would show its 120 again). A catch-up from a host past 15
can still do that: MQ202's 320 comes as MQ202's own stage, ahead of MQ204's (quest by quest), and 5 is taken before
MQ204's 15, which is queued behind it. So where MQ202 is completed and its 120 reads shown, it is completed again
(StageRules::LEFT_SHOWN, QuestSync's CompleteLeftShown: "is completed here, and its objective 120 is shown again"), as
320 left the rest; 5 is still taken, for Virgil. Live it comes after 10. At a
catch-up 5 comes before 10 and starts MQ204; a stuck joiner's waits behind their 1000 (SETS_ANOTHER), whose script sets
10, and is then taken by this rule. A friend's save from an older version that is past the memory has 10 without 5 (or,
from one that set only a friend's highest stage, neither), and its Virgil stays disabled; once 15 is done there no 5 is
taken. QuestSync's RepairVirgil (StageRules::FixesVirgil, in a session sharing the story, not mid-fight, nor in a
conversation or a menu, three tries at most a session) mends it: while MQ204 runs, past the talk with Amari (a stage
from 15 on), it sets 5 as the scene would have ("setting it, which enables Virgil"; MQ203 isn't started again by 5's
SetStage, and MQ202's 120 on a finished MQ202 is completed by LEFT_SHOWN as above); never before 15, when this game's
own scene may still be playing. After MQ204's end (200, which stops it: the console's setstage would start it again),
no stage is set: Virgil's reference (0006B505) is enabled while he is disabled, not dead and not cured there (DN053 60,
Virgil's serum, disables him and enables his cured self: "enabling him"). Read by hand from the quests whose aliases
hold him (MQ205, MQ206, DN053, BoSM04, BoSM04Postquest, BoSReservations): in play only MQ204's 5 enables him, only
DN053's 60 disables him and only its 45 kills him (MQ206's end starts DN053, which needs him there). A table, not a rule for every objective-less quest of a shared type: those include
DiMA's memories, the Institute's teleport (MQ206's), MQ00 and the factions' background starters, whose stages were never
reported and have never been read for a friend's game.

The memory's stages go one way: from the game whose player went in to the others, never back. In a friend's game MQ203
runs because the friend's 100 started it, so its stages' scripts start that game's own copies of the memory's scenes
(Amari's voice-over, IntroDone, InitializeAllScenes, each memory's MakeMemoryVisible), with nobody in them, and those set
the memory's next stages on their own clock. A rig run of this change had the friend's game set 120 about 9 s after the
host's 100, and 320, 420 and 520 about 4 s after the host's 300, 400 and 500. Each came after the 3 s in which a stage
counts as a script's reaction to a friend's, so each was reported, and the lounger player's game set 120, 140 and 320 ahead
of its own walk: the next memory opened before its player got there. MQ204's 5 (the friend's copy of Amari's wake-up scene
ending first) and the MQ203 1100 its script sets would go the same way, and the host would take that 5 by SETS_AFTER in
the middle of its own scene. So a game whose CHAIN_STARTS way in isn't done never reports a stage of the memory that it did
by itself (StageRules::OthersMemory: all of MQ203, MQ204 up to 10; "not reporting ... it is the memory's, whose player isn't
this one"), live, held as done before the quest was started, or set by a mirror's timer. MQ204's later stages (15, the talk
with Amari, on) are each player's own play and are reported as any quest's. The friends' stages of the memory are set in
that game as before: the walk, the close, 1100, MQ204 10 and 5. This is a rule on the sender, not a time window, because a
friend's copies of the scenes can end any time after the lounger player's stage (or before it, in a long pause). It is not
on the receiver either: the lounger player's game can't tell a stage from a friend outside the memory from one from a
friend an older version left inside it, whose own walk counts, and the protocol carries no such flag; every game in a
session runs the same protocol, so every game applies the rule. A game whose way in (MQ202 300) is done reports its stages
as before: its player's own lounger, or an older version's pull that ran that player's own 300 (0.17.1's did, in a rig
run). A pulled-in save whose pull skipped its 300 (MQ203 10 done, MQ202 300 not) counts as outside, as ChainStarted reads
it too; that is harmless, as its way out comes from the host's 1000. The host's baseline is unchanged: a friend who hosts later
baselines the memory's quest only once the close completed it, after the lounger player's 1000.

A mover that is not set (skipped for its move: caught up, or the offer not taken up) takes the rest of its script with
it. Where that is the start of a quest the move has nothing to do with (StageRules::SKIPPED_STARTS, by hand: Dangerous
Minds' lounger, MQ202 300, also starts MQ202NickPostSurgery, Nick's talk after the memory, which nothing else starts in
a joiner's game), that quest is started here in the stage's place, unless it runs here or ran here before, and the log
says "asked the game to start ... starts it besides its move, and the stage was not set here", then, 5 s of play later,
"runs here now, started in the place of ..." or the warning "did not start here" (the game's start says nothing of how
it went; the catch-up of the next join asks again). Only a quest's start is made up for, never a stage of one, and only
of a quest that doesn't move the player as it starts. And only where the session doesn't share the quest: Nick's talk
is one of the quests sQuests = safe shares, and in such a session its owner's stages start it in every game; one started
here besides could run ahead of the owner's (a far friend reaching Nick's recruit stage first, which the owner's game
would then mark done without its script), so the log says "is shared in this session: its owner's stages bring it here"
and nothing is started. A scene of a quest started this way is the player's own (it is started only where no friend's
stage will come for it): friends' stages wait for a talk in it as for any other talk of the player's.

A stage that teleports the player's companion or Dogmeat along with them is kMoves too, by hand (the scan sees only the
player's own moves): the Institute attack's set-up (DN136_Attack 10 on the Brotherhood's route, FollowersScript.TryToTeleportCompanion
and TryToTeleportDogmeat; the story's MQ302BoS 300, which sets it, and MQ302RR 330, MQ302RRScript.TeleportFollowers) and X6-88
moved to the relay as the player arrives in the Institute (InstituteTeleportEffects 10). Up to 0.16.1 the two story stages
teleported a far friend's companion into the Institute with the chooser, with no offer; the follower catch-up brought them
back at the friend's next cell change. So is the pulse charge planted: MQ302 600 sets the faction's MQ302BoS 600, MQ302Min
1600 or MQ302RR 600 in every game, and each starts that faction's charge-planted scene (MQ302BoS_Maxson_ChargePlanted,
MQ302Min_Preston_ChargePlanted, MQ302RR_Desdemona_ChargePlanted), whose end fragment teleports the leader out, the player's
companion and Dogmeat into the Institute and, 5 s on, the player to the relay marker. The scan follows a scene a stage
starts into the scene's fragments and the stages its phases set (`tools/questscan.ps1 -Moves`; these four were kMoves by
hand before 0.19), and whether the scene gets that far where the player is elsewhere it cannot tell, so a stage that
starts such a scene is kMoves: these four, MQ202 170 and 200 (the lounger's scene sets 300), MS19 8 (Forsythe's samples
scene sets 60, the controls taken), MQ101TVStation 100, Inst307 70 and 80 (the scene sets 85, on to 99's move to the
Institute) and Inst307Fight 400, which sets Inst307 70. A far friend who declines keeps the pulse charge and
random encounters on, and DN136_Attack 1300 still reaches them. None is a bridge: what they set of the story reaches a
friend as the story's own, so not taken up they are skipped, and the dungeon's set-up is the chooser's alone until the
friend comes.

A stage that turns a faction on the player is not offered but held (next section); one that moves the player too (a
kMoves row that is HOSTILE's as well and is judged, 5 of them, no bridge: the Covenant's MS17 465/467/470, the
Brotherhood's kick-out through InstMassFusion 30 and InstKickOut 100; the quickstart DLC01Lair 8, the
airport's ghouls in BoSM02 2-9 and BoSM04 2-4, RR304 20, Kiddie Kingdom's 6, Mass
Fusion's DN084 1-9 and the airport battle's Inst307Fight 1-8 are kDebug quickstarts, never shared) is offered worded as a fight, "<friend> is fighting in
<quest>: hold <key> to join them", once the hold has let it
through, and set beside the friend; not gone with (the offer run out, nobody to follow, or caught up from the session)
the stage is not set, since it would move the player, but the faction it turns on the player is turned on them here all
the same (Verdict::kHostileOnly: the same Papyrus call the stage's script makes, Faction.SetEnemy(PlayerFaction) or
Faction.SetPlayerEnemy(), from the HOSTILE row's HostileCall, queued on the game's VM; the log says "not setting ... the
faction it turns on the player is turned on them here all the same"; a call the VM wouldn't queue, a load on, is tried
again at the next poll, the quest waiting, up to HostileHold::CALL_TRIES, and one made here this session isn't made twice).
The two of them that are a faction's kick-out run the kick-out itself instead (StageRules::KICKOUTS, read off the game's
scripts: BoSKickOut 20 for InstMassFusion 30, whose BoSKickOutScript.KickOut moves nobody and tests nothing
about where the player is, and the start of InstKickOut for InstKickOut 100, whose start-up stage is the kick-out and judges
this player's place itself, inside or out, while 100 is the teleport out for a player inside): the faction's quests
failed, the player out of the faction, its companion dismissed (Danse by COMDanse 91, X6-88 by ComX688 91), its base's
fast travel refused, as the stage's script would; a kick-out that ran here already (its stage done in this game: a load
of a save past it) is not run again. What else the other 3 do (the Covenant's fight scene) is the
stage's, not made here. The developers' quickstarts among such stages (Mass Fusion's DN084 1 to 9 and BoS303 0 to 3, the
airport battle's Inst307Fight 0 to 8, the Railroad's RR303 1 and RR304 1, 20, 25 and 30, of which RR304 20 was taken for
Rockets' Red Glare's own stage and had a KICKOUTS row before: stages only a console's setstage sets,
each of which jumps into the quest and runs a faction's
kick-out on the way) are never shared at all, and neither are the stages their scripts set in the game where they were
typed: "A console quickstart is the typing player's own", below. A stage whose hostility holds here already, by the
game's own reading (the faction's and
PlayerFaction's reactions list each other as enemies, or the faction's player-enemy flag: a rejoin's catch-up, a load of a
save past it, a stage behind one that turned the faction already), neither holds nor calls, and no HUD line says it
turned. No protocol change: the offer is each game's own reading of the live stage and the friend's position.

#### A timer's stages are the host's (StageRules::HOST_TIMERS, QuestSync)

A shared quest whose own script runs a game timer (FFGoodneighbor08, Goodneighbor's gate guards: its 25 starts a two-hour
timer, the timer's end sets 200, 200 stops the event (300) when this game's player is away from Goodneighbor, and the stop
runs 1000, the quest's shutdown stage (INDX flag 0x04 in Fallout4.esm: it runs whenever any game stops the quest), which
deletes Sammy and the new guards and enables the gate's own again) would end in the host's game by a friend's timer: a far
friend's 200 reads where the friend is, their 300 stops the quest there, and their 1000 reaches the host. The host's timer
decides for the session: a friend's game never reports 25, 200, 300 or 1000 (its own timer's, when its own play started the
quest, and the shutdown stage its own stop ran; the log says "not reporting ... a timer's stage ... which only the host's
game reports"), and no game sets a friend's 25, 200 or 300 (the host's 25 would start the friend's own timer, its 200 reads
the friend's place, and its 300 would stop the quest there before the host's 1000 came: a stopped quest drops the rest; the
log says "not setting ... a timer's stage ... the host's timer decides"). The host's 1000 every game takes (the table's
`taken`): the host's event is over for the session. 10 (Sammy at the gate) and 20 (its scene) come as any stage; a friend's
quest running on past the host's end only keeps Sammy at his post. A friend whose own game started the event first runs its
own timer to its own end in its own game, and that stays there. Each game's timer comes from 20's scene, which sets 25
where it plays. When the 20 came to a game where the scene never plays (a friend's play started the event and this player
is far from Goodneighbor, Sammy not loaded; a catch-up brought it; a save was made in between), that game would have no
timer and its run-once event would never end (Sammy and the new guards at its gate for good; nobody's 1000 reaches a game
whose host has gone, or a dedicated server's players). So every game, the host's or a friend's, in a session or not, sets
its own 25 once the quest has run 30 s of play with 20 done and 25 not (StageRules::TIMER_STARTS, TimerKick, QuestSync's
KickTimers; judged by the quest's state alone, so nothing is lost to a load or the session's end; the log says "has run
... with stage 20 done and 25 not ... setting 25 here"). In the host's game that is the host's timer, which ends the event
for the session; in a friend's game its own timer, whose stages it never reports, so it ends that game's event alone. Not
once 1000 is done there (a joiner who caught up the host's 10, 20 and 1000 starts no timer of its own). It also runs out
of a session and with quest sharing off (a save stuck so in a session ends its event); where the scene plays but runs past
30 s, it only starts that game's own two-hour timer a little early. A friend's 1000 still never ends the host's event (taking it would need the report's origin and would let a friend end the
host's event). With a dedicated server no game hosts, so no timer stage crosses and each game ends its own event.
tools/questscan.ps1 -Safe reads the table: a stage a friend's game never sets never counts as stopping the quest early
(StopsEarly).

### The hostile hold (StageRules::HOSTILE, Verdict::kHostileWaits, src/game/HostileHold.h, QuestSync.cpp)

A friend's stage that turns a faction on the player (a kick-out, an ending, a story stage that sets a place's people on
the player as its fight begins: 318 rows of 265 stages over every shared quest, generated by tools/questscan.ps1
-Hostile from the fragments that call SetPlayerEnemy, SetEnemy on the player's faction or AddToFaction into a PlayerEnemy
faction, itself or through what the stage calls and sets, with the faction resolved from the quest's VMAD, and by hand for
MQ00's kick-out helper, the Galactic Zone's start-up and Power Play's snubbed gang; a row for every faction the stage
turns for sure, that is on every run of it, so Nuka-World's kick-out, which turns the three gangs and the market's guards,
and the Combat Zone's 250, its raiders and its fighters, are held while any of them is near and not only the first the
scan met; a further faction that every run of the function turning the first row's faction turns as well has the first row's standing (the Combat Zone's 200, 240 and 243 reach 250 only on a condition, and its fragment turns both factions; Vault 118's 801 to 807 its residents and its security); any other faction a stage turns only on a condition is listed by the scan to be read by hand, and has no row;
a row whose only way to the faction passes a script function that goes on only on a condition of the game it runs in
(the scan's CONDITIONAL: MinutemenCentralScript.CheckForMQAdvance, through which 26 of the Minutemen's and the endings'
stages reach the Institute's kick-out, and which goes on only for a player the Institute has thrown out already) is
kept and marked conditional, and is no hold, no line and no call (StageRules::HostileRows leaves it out): before, a
friend's Taking Independence or Old Guns stage waited while a far player stood among Institute members who were not
their enemy, and landed with "turned on your group";
StartCombat is a passing fight, no row here: the actor has one, below) is the chooser's choice
for both players, near or far, live or caught up, and is never skipped. Live beside the friend who did it (NEAR_FRIEND) it
is set at once, as any stage: they are in that fight together. Otherwise its quest waits (StageLog::Set::kQuestWaits:
other quests go on, as behind a lock or a follow offer; a bridge, one that starts another quest (BoS100Fight's ghouls in
BoS201's 1), holds with it only the quests not started here yet and the stages that set another quest's,
StageLog::Set::kStartsWait, so the quest it starts doesn't run here first, while the quests running here go on: a player
living at the airport doesn't freeze every later quest of the friend's) while any member of that
faction is near this player (alive, not disabled, not a friend's stand-in, not following a player: the player's own
companion, by the game's CurrentCompanionFaction mark, NpcSync::IsOurCompanion: Danse, Deacon or X6-88 following the
player would hold their faction's kick-out for as long as they follow, and the kick-out's own script, run here for the
three movers that are one (above), dismisses them; or a friend's companion, by the server's word on whose the NPC is,
Companions::FollowsFriend; in the game's high process and within HostileHold::RANGE, 8192 units, two cells: one that near comes
at the player the moment the faction turns; one farther, or in a cell that isn't loaded, doesn't know), and is set once
none is. A fight with anyone else holds it only as it holds any caught-up stage (the capped combat hold, 60 s and 5 s
after: the game's combat state can stick on something out of reach), live or caught up; a member of the faction who is
fighting the player is near by distance anyway. A stage that starts its quest here is held for its quest's start-up
stage's faction too (InstKickOut 0, DN079 0), as Starting merges the start-up's RULES row. The log says "after N s of
play waiting for <faction> to be out of sight" when it lands, and only then the HUD says "<faction> turned on your group:
<friend>'s choice" (a caught-up one names no friend; a faction with no name is called by its quest's name): most of these
stages set up a fight far away, and a joiner catching up would see one line per stage otherwise. The wait counts play
only (a menu or a loading screen doesn't), is logged as it begins and every 5 minutes after, says once on the HUD after
3 minutes "<quest> is waiting: <faction> nearby", and has no end of its own: the maintainer's rule (2026-11-11) is that
the stage waits, however long, in place of the earlier "set only beside the friend, else offered and then skipped"
(2026-11-06), which split the saves for good on every far kick-out or ending while the story's own hostile stages, with no
row, reached a far friend at once. A load or a rejoin keeps nothing of the hold: the session's catch-up sends the stage
again, it is not done here, and it holds again if the faction is still near (no new persistence). The rig's step_hostile
(opt-in) sets the Nucleus's kick-out with the VM standing among the Children of Atom: the stage waits, and lands once the
VM has left. The dev channel's `near <faction> [radius]` reads the members this hold counts as near, the same way (the
rig's hostile and kickout steps assert one is near before the stage is set). Nuka-World's Power Play (DLC04MQ05 8) turns the snubbed gang on the player through a global the stage
carries (StageRules::CARRIES): which gang is known only as its script runs, so the stage has a row for each of the three
gangs' factions (the scan's BY_HAND). The value comes with the stage, so the hold and the lines about it are for the
gang it names alone (StageRules::HOSTILE_WHEN, HostileWith: DLC04EnemyGang 1 the Disciples, 2 the Operators, 3 the
Pack; the other two stay allies, and held for them too a friend anywhere in Nuka-World waited for as long as any raider
was near); for any of the three only when no such value came. Its quickstarts 0-3 (kMoves, kDebug) have
no row: never shared, as a console quickstart is.

A stage that turns one actor on the player with no faction's change is held the same way, for that actor (from 0.19.0;
StageRules::HOSTILE_ACTORS, 177 rows of 103 stages, generated by tools/questscan.ps1 -HostileActors: a StartCombat on
the player, the actor's Aggression set to 2 or more (1 attacks only its enemies), or the actor put into a PlayerEnemy faction, with the actor
followed in the script to one alias of a quest: Safari Adventure's 195, Cito when the talk goes wrong; Kiddie Kingdom's
570, 590 and 600, Oswald; Sierra Petrovita's DLC04MS01SierraAttacks 10, whose HOSTILE row names PlayerEnemyFaction,
which nobody near is in before the stage). Before, StartCombat was read as a passing fight and these stages went
through as any other: a friend's such stage, set while this player stood beside the actor, made it attack a player who
did nothing. The maintainer's choice (2026-11-14) is the hold: the stage is kHostile, and while the actor its alias
holds in this game is near this player (QuestSync's ActorNear: the same test as a faction's member, by the actor's form
ID among the game's high process) its quest waits; beside the friend who did it, it is set at once. While that alias is
empty here (its quest isn't running: Sierra's starts with the very stage that turns her), the actor looked for is the one
the row says the alias is filled from, when that is one actor in every game: the reference it is forced to, the one
reference of its ref type at its forced location, or its unique actor by its NPC_ (for one built from a leveled list,
the NPC_ it was placed as, its ExtraLeveledCreature's original: its own NPC_ is its game's copy of the roll, a runtime
form; 36 rows' 11 actors are such, Paladin Brandis, Initiate Clarke, Skinny Malone and the Mechanist among them)
(167 of the 177 rows; a location's ref type counts its placed actors alone; the other 10 are
created as their quest runs or filled by its script, and hold only while their alias is filled). The log's hold
line names the actor ("turns the actor <id> '<name>' on the player, and it is near"), the HUD's lines its name in the
faction's place. What it does not cover: an actor the scan can't follow to one alias (a collection of references:
the cannery's robots, DN120's synths, Kiddie Kingdom's crowd; a function's parameter: Vault 118's suspects; an array's
entry: the Mechanist's lair's robots), which has no row; an alias of a quest that isn't running in this game and is
filled from no one actor (above); a developer's quickstart, never shared;
and the companion a faction's kick-out turns (Danse, Gage), which is the kick-out's (DISMISSES). A stage that moves
the player and is no bridge is not made kHostile by an actor's row alone (StageRules::ActorsHold; no row's own stage
moves the player today): it is set only beside the friend, and nothing can turn its actor here without the stage.

### A ride only the player boards (src/game/OwnAction.h, QuestSync.cpp)

Shadow of Steel's first flight (GitHub #688, rig 2026-11-29): the press of E on the quest's vertibird boards it only while
BoS201 stands at 30 (BoSVBAliasBoardingScript sets BoS201BoardGo), and the flight scene waits for that global, then for
the player riding, and sets 45 as it takes off. Whoever boarded first reported 45; set in the other game a few seconds
before its player boarded, their press then set nothing and their bird stayed on the roof for good. So a friend's stage
that only this game's own boarding reaches (OwnAction::ROWS, kBoard) waits, its quest with it, while the quest here stands
where the boarding works and the ride is here: the player's own boarding then sets it here, and the friend's is dropped
as done. Nothing of its quest overtakes it (the queue sets a quest's stages in order); other quests go on. The HUD says
once that the quest waits for the player to board. The wait always ends: riding the bird for 30 s without their own scene
setting it, the quest moved past the boarding by anything else, the ride gone, 3 min of play away from the ride (another
cell or worldspace, or farther than 4096 units), the player beside the friend who did it and away from the ride (they
followed by the teleport key), or 15 min of play in all. The stage is then judged as any other: a mover no longer live
(45) is skipped, which leaves this game's quest at 30 and its own bird to board.

The flight's 90, set by its scene's end as the bird docks (Danse and the companions get out, the ghosting goes), waits
while the player rides their bird (kAboard), so the slower game's Danse doesn't step out mid-air; up to 10 min of play.
Its 80, the patrol's end, is not held: it only ends the slower game's patrol early and sends its bird to dock, which
keeps the two birds together. And a safety net for a quest that went past the boarding all the same (a wait that ended, a
save loaded past it): riding the quest's bird with the quest past the boarding and the global still 0, the global is
written as 1 (the rig's `set BoS201BoardGo to 1`), and the scene takes off, about 20 s late (it waits for Danse).

The rows: a scan of every quest's alias scripts for the boarding scripts that act only at one stage
(BoSVBAliasBoardingScript, RR303PlayerSitScript) found Shadow of Steel (30 -> 45, BoS201BoardGo), Show No Mercy (BoS202
20 -> 30, BoS202BoardGo) and Rockets' Red Glare (RR303 750 -> 800 and 1050 -> 1100, by sitting in the bird; no global).
The Vertibird Signal's rides are a misc quest, every game's own. More of the class (a shared quest's scene that waits on
the player and sets a stage) is found the same way: scenes whose phase conditions read the player (IsPlayerRiding, a
trigger, a distance) and the stages those phases or the scene's end set. No protocol change: each game decides alone.

### A scene another game's NPCs play is stopped here (src/game/ForeignScene.h, Dialogue.cpp)

A shared quest's stage runs its fragment in every game, and a scene's start conditions hold in every game the quest has
reached, so a quest NPC's conversation or forced greeting the host just finished started again in the friend's game with the
friend as its player (a Nexus report, 2026-11-25). The NPC is the host's, its copy there runs no AI, so the scene could not go
on: the engine held the friend in it (no weapons, Pip-Boy or workshop; on the rig the friend stayed in Codsworth's search scene
for as long as it was watched, after the host's own had ended), and a friend who walked up to the NPC answered a conversation
the host had had. A scene that began more than 30 s after a friend's stage was taken for the friend's own, so NpcSync claimed
its NPCs (`Dialogue::Holds`): the NPC changed hands, ran its scene package in the friend's game waiting for them, and the
host's quest never got it where it had to go.
A scene that holds our player, of a quest the session shares, whose NPCs are all run by another game (none ours, none a town
scene's of ours), with no conversation of ours open, is stopped here (`Scene.Stop`, after 1.5 s, asked again every 5 s up to
3 times) and its NPCs are not claimed meanwhile. The game that runs the NPCs plays it. Dialogue::Describe's `foreignScenes=`
counts the stops, and the log says "Dialogue: stopping scene". Not yet seen: a scene whose NPC our game runs because a friendly
hand-off gave it to us (FriendlyHandOff) and whose conditions hold here too.
Stopping a scene ends it, and its end or a phase's end fragment can set a stage of its quest, which would be reported as this
game's progress while the other game's scene still plays (`ForeignScene::Guard`, `Dialogue::StageHeldBack`): for 10 s after a stop,
a stage of that scene's quest set here is not reported (logged each), unless the other game's own stage of the quest came after the stop.
The same scene can open the dialogue menu in our game by itself, with no key pressed (the Cabot House's scene of the intercom,
Jack and Edward, GitHub #614: the friend's game opened it as they came through the door, claimed Jack and Edward as the speaker
of "its" conversation, and the quest split). So "a conversation of ours" is one our player started: the dialogue menu opened with
our player's activation of its speaker within 5 s before (`ForeignScene::Talk`, fed by `Dialogue::OnActivated` from the activation
events), judged once at the menu's opening and kept while it stays open. A menu the scene opened, with its NPCs all another
game's and none of ours in a shared quest's scene, is not ours: `Dialogue::Holds` and NpcSync's talk partner
(`Dialogue::ForeignTalk`) don't take its speaker, and after the grace it is ended with `Dialogue::End(true)` (speaker let go,
scene stopped, reset, menu hidden last) and the scene stopped; the scene may open the menu once more as it stops, and the retry
(every 5 s, 3 times) ends that one too. A conversation our E opened, a scene with an NPC our game runs (Codsworth's greeting
when our game runs him), an unshared quest's scene and the session's own scene are left alone.
The talk partner (`NpcSync::FindPartner`) is the engine's conversation speaker when the dialogue menu is open, the NPC the player
activated or the nearest one only as a fallback: a forced greeting by an NPC with another standing nearer no longer claims the
nearer one.

### One conversation per NPC (src/game/TalkOwner.h, NpcSync.cpp, Dialogue.cpp; protocol 86)

The engine opens a conversation on any NPC a player presses E on, whoever runs the NPC's AI, and `NpcPlace::StaysWithUs` gave a
talk partner its own AI in the game of the one talking, so while the host talked to Codsworth a friend could press E on their
copy of him and get a second, separate conversation: each game dropped the other's lines of him ("we are in this conversation
ourselves", `Conversations::Apply`), the two players could pick different answers, and what a line's fragment does (items, caps,
a Say Once, a stage's side effects) could happen in both games. Now whoever starts first owns the conversation.
- Each game says whom it talks to in its status: `PlayerStatus::talkingTo` (protocol 86, the NPC as a claim names it, 0 none),
  set only while the conversation is ours and the engine's own speaker (`NpcSync::TalkClaimed`; a guess from an activation or the
  nearest NPC, which `FindPartner` still falls back on, is never told, since it could keep a friend from an NPC we are not talking
  to). Friends' statuses go into `TalkOwner::Book` (`NpcSync::OnPeerTalk`, `OnPeerGone`); a status not heard for 8 s
  (`TalkOwner::STALE`; statuses come at least every 2 s) is no claim, nor is one that stops naming the NPC (their dialogue menu
  closed) or a friend who left.
- When our dialogue menu opens, and the speaker is found (`NpcSync::Frame`), `TalkOwner::Decide` asks the book. A friend's status
  names the NPC: the friend started first, and our conversation is ended (`NpcSync::Refuse`): a notice ("<NPC> is talking to
  <friend>", `talk.busy`, English in every language file until translated) and `Dialogue::End`, a Tab to the dialogue menu alone
  (its own Goodbye: `MenuInput`, never a hide message, which crashed the game), asked again every half second, and, after two seconds with no menu cancel taken (Codsworth's own talk has no Goodbye, so Tab does nothing there),
  the engine's own reset (`ResetMenu`, as a stranded conversation is ended) with the scene the speaker plays with the player stopped
  and then a hide message to the menu: the reset alone left the menu up (rig, 2026-11-26), and a hide before it crashed the game. The NPC stays a
  mirror here (talkingTo stays 0; `Dialogue::Holds` of it does not claim it while the menu closes), so our player hears the
  owner's lines as a friend nearby does (Conversations::Apply plays the lines of an NPC another game runs when we are not in the
  conversation ourselves). The log says "not talking to <id>: player N is in a conversation with it"; `net status` counts them
  (`talksRefused=` refused/forced). This is the one place every kind of conversation passes, since each opens the dialogue menu:
  E on an NPC, a forced greeting, a scene's dialogue that pulls the player in, a companion's talk, a settler's or a vendor's;
  every NPC the session shares, both directions (host first or friend first).
- Both press E in the same moment: neither status has arrived, so each game keeps its own conversation, says so in its status,
  and then hears the other's. A game whose own conversation is claimed too (`Decide` with `claimed`) keeps it only when its player
  id is the lower one, which both games compute the same way: one conversation stays, the other is ended as above, at the latest
  a status round trip later.
- The server relays the status as it does any (`handleStatus`) and keeps nothing more: the claim lives and ends with the status.
  Not covered: a quest scene one game plays that holds the other game's player without a dialogue menu (ForeignScene's case).

### Companions' quests (QuestFilter::COMPANION_QUESTS, StageRules kEach and EACH, QuestSync::SetEachHere)

Curie's Emergent Behavior (COMCurieQuest) and MacCready's Long Road Ahead (COMMacCreadyQuest) are filed under no type, so
no session shared them; they are now shared as side quests (with either sQuests, story shared or not; `stages` calls them
"companion"). The quest starts in the game of the player the companion is with, its owner by the companion book (above),
and the affinity is theirs alone. A friend's game gets the stages as any shared side quest's, but a stage whose fragment
recruits, dismisses, allows or disallows the companion, changes their affinity or its globals, gives them keywords,
perks or factions, or plays a scene on aliases such a stage changed, is kEach: a friend's game does only what EACH lists
for it (the objectives it shows and completes, the world's half, the quest's XP and its completion) through the console,
and marks the stage done without its script running (QuestStageLayout::MarkDone: the done bit and the quest's stages
change flag for the save; SetEachHere moves the quest's current stage up to it, as a set stage would).
A done stage is never set again, so its XP is given once.

The journal of a mirrored stage (QuestStageLayout::LogEntries, StageLog::LogPlan). The stage's log entries are what the
Pip-Boy tells the quest's story with, and the game writes them as it sets the stage (TESQuestStageItem::Run, which also
completes or fails the quest and sends the event that runs the stage's script, so it is not called). SetEachHere writes
the journal's half of it itself, right after the done bit: each of the stage's entries that has text and whose
conditions hold for our player here (asked as the game asks them: our player the subject, the quest and its start event
the scope) goes into the player's quest log through the game's own add, which leaves an entry already there alone, and
the quest's current instance's journal stage and entry, which the Pip-Boy reads as the quest's description, become that
entry's. Every entry that holds is logged, not only the first: the game's own walk of a set stage's entries (1.11.240,
+683340) runs every entry, each asking its own conditions, and no entry's result ends it, so a stage with a conditional
entry and then an unconditional one (RR101's 300, Inst301's 600) logs both in the game that sets it when the condition
holds, the unconditional one last. No stage marked done without its script has two texts today (the kEach rows' stages
have one at most, without conditions). The add itself gives no XP, shows no message and completes nothing (the game's
Run does those by the entry's flags; the mirror's XP and completion are EACH's acts, once each).
A completing entry that names a next quest is left out: the game's add starts that quest, and what a mirrored
stage starts is not this game's to start. The conditions are judged in this game, so an entry that turns on what only
the owner's game knows (the companion's affinity) may differ from the owner's. Both engine functions are hand-read
(their first 16 bytes are compared before the first call; a game that differs logs a warning once and leaves the
journal as it was, the stage still marked done). The log says `stage N: n of its m log entries in the journal (k
new); the quest's flags F after them` (the flags as the journal left them: a completing entry's stage reads not
completed there, the completion being EACH's act after it), and the dev command `questlog <questHex>` reads the journal
back (`entries(n)=stage:entry,... description=stage:entry journal=total`). The rig's opt-in `journal_rule` step reads
the game's own rule in the host's game (Inst301's 600 with its 400 done: both entries; RR101's 300 with its 260 not
done: the unconditional one alone).
The rest run in both games (an objective, a map marker, Mass Pike's gunners made Gunners, Med-Tek's password); the
hire's caps (MacCready's 30/40/50) are payments, never a friend's.

Which game drives (StageRules::DriveOf, QuestSync::DriveHere): the companion's owner's game runs the real scripts of a
kEach stage, every other game mirrors it, and the driving game never marks one done without its script. The driver
leaves a mark its save keeps that none of the quest's later stages clears: MacCready's is a hire stage (30, 40 or 50)
done, which a friend's game never sets; Curie's is her actor in DisallowedCompanionFaction with her 200 done (her 200
puts her in it, her 600 takes her out), or, from her 300 on, her actor in the quest's NewCurieBody alias with her 300
done. Her 300 resets her actor (`Reset`), which may take her out of the faction; NewCurieBody has no fill of its own and
only that script's `ForceRefTo` puts her there, so a mirror never has it. A stage from a friend runs its script here
when this game is marked, or when one of the quest's kEach stages ran with its script here since the last load (set
here from a friend's, or by this game's own play: drivenHere; a stage reads done before its script has run, so Curie's
200 set here reads done before its DisallowCompanion has put the mark there, and her 300, judged at once, must not be
mirrored); else it is mirrored when this game has mirrored the quest so far (one of its kEach stages done); else it
runs its script when the companion is ours now (our Followers alias holds them and the book doesn't say they are
another's); else it is mirrored. The kEach stages wait while the game settles after a load (Companions::AliasesReadable):
the Followers aliases read empty then, and a companion of ours would read as nobody's. So the owner's own autosave,
reloaded, runs its remaining stages with its own scripts (the faction before 300, NewCurieBody after: the Memory Den
autosave too), a friend's game stays a mirror once it has been one, and a friend who recruits the companion after the
owner's hold lapses and before any kEach stage reached them drives it from then on. The mark is the save's, so the rule
needs no protocol: tests/StageRulesTests.cpp plays an owner, a friend, a reload before 300 and one after it, the 200
read done before its script ran, a friend's own save and late recruits through it. `stages` shows how this game would
set a kEach stage now (`drive=scripts marked=... driven=... mirrored=... ours=...`). While the driving game holds Curie
between her 200 and her 600 (StageRules::HeldByQuest, by either mark), Companions reports her held, so the server's
book keeps her the owner's and no friend recruits her robot body meanwhile. A mirror whose quest isn't running starts
it (`startquest`) and waits; after 10 tries over 30 s it gives up and leaves that quest's kEach stages out (a WARN),
until a load or the session's end.

Curie's new body (300) is the one stage that changes the world in the same script that moves her affinity over. In a
mirror the lounger and its chair are enabled, and, where her body changes here (StageRules::BodyOf: her actor is
there, this game's player has met her, by Vault 81's 750 or by her ever having been a companion, and she isn't our
player's companion now), it is done as the script does it: the robot body she leaves (FakeCurieRobot) enabled, the
globals her levelled base reads set (synth 100, robot 0), her affinity and her factions read, her items moved into the
robot body (`removeallitems`, keeping their owner), the rolls kept of her old body forgotten (in the driving game too:
no stored roll forces the robot back; docs/SHARED-ROLLS.md), her actor reset (`recycleactor`, to Doctor Amari) so it picks the
synth body, and a second later (the script's wait) her human outfit, her affinity and her factions put back as they
were, since the reset clears them. The reset waits for the removal (a later poll, once her inventory reads empty, or
holds fewer stacks than before the removal and as many as a poll earlier, or after two seconds of play at the latest:
StageRules::ResetDue): the console's removal lands a moment after its call, and in one batch with the reset it moved
the new body's default kit into the robot. The waits count play, not the clock (StageRules::PlayedIn: nothing under a
menu that pauses the game, nothing over a loading screen): a Pip-Boy opened or a door taken right after the removal
spent a wall-clock wait with the removal still queued, and the reset then ran first and her items were lost. A save
made while the change is under way notes it in its co-save (record `BODY` v1, `src/game/BodySave.h`: the step it is
in, her reference, the body for her items, the destination, the outfit, her affinity and faction changes as read;
plugins' forms only, resolved for the load order as it loads; still noted for two seconds of play after the dressing
was sent), and the game that loads that save makes the noted step again (each is safe to make twice: its command may
not have landed before the save was written) and carries on from there (`QuestSync: ... new body was under way as the
loaded save was made: carried on from ...`, `bodiesResumed`). A save without the record loads as before. A Curie this game's player never met keeps her vault body; one following our player
is left as she is. The robot body is killed at 500 where it came. What the owner's script does to the laser gun stays the
owner's (her copy here is theirs, NpcSync; the lab door is a script door); its alias moves are made here only as this
game's own play carries the quest on (below). MacCready's 255 in a
mirror takes the cure (a quest item 165 gave in both games) and completes the quest without stopping it: in a friend's
game that never hired him, the hire's greeting (its 30 not done, his quest running) keeps him hireable in their own
save. The choices are the owner's: their stages decide for both, since a friend's game sets what it hears. Neither
quest has a stage that moves the player in a game played through (the quickstarts are kEach: nothing of them runs
here), so no follow offer comes from them. tools/questscan.ps1 -Companion lists every stage with what its fragment does
and the RULES rows, its hand calls marked; tests/StageRulesTests.cpp and QuestFilterTests.cpp check the tables and the
rules; the rig's opt-in `companion_quests` step sets the stages by console and reads the new body's affinity, items and
factions, a save and load after it, and which game drives. The dev channel's `av <actor> <avif>` and `factions <actor>`
read an actor value and an actor's faction changes; `infaction <actor> <faction>` says whether the actor is in a faction
now (the game's IsInFaction), which the changes alone don't.

A friend who carries Curie's quest on from a mirror (the owner gone and their hold lapsed, the friend talks to Amari:
her dialogue sets 400, 500 and 600) drives it from that stage on (drivenHere), and the scripts of those stages act on
aliases only the owner's 300 script fills: 500 gives the actor in NewCurieBody the keyword that lets the player heal
her with a stimpak, 600 takes that actor out of the faction that disallows her. So as that game's own play runs its
first kEach stage of a quest it had mirrored, it makes the owner's alias moves of the stages done before
(StageRules::ALIAS_MOVES, `Adopts`, `AdoptMoves`; QuestSync's AdoptAliases): Curie's alias takes the robot body she
left (what FakeCurieRobot holds) and CurieSynthName takes her, both unless 500 is done (its script kills that body and
clears the name), and NewCurieBody takes her; and where 500 is already done, she gets the stimpak keyword
(`ALIAS_KEYWORDS`). Only where the mirror gave her the new body (COMCurieIsSynth reads 100: a robot Curie is not moved
into the synth's alias), the save has no driver's mark, and no other player owns her or holds her after leaving
(Companions::FollowsFriend: the quest is theirs then). The moves go through the engine's own force
(RadiantSync::ForceAliasRefNow: TESQuest::ForceRefIntoAlias behind its guards), are read back, and are tried again for
20 polls if the engine takes none then; they wait for a new body still under way. The log says `adopted: the owner's
alias moves made here`, or why they were left; `adopted` counts them. From then on that save carries the driver's mark
(her 300 done and her in NewCurieBody), so it drives the quest after a load too, and Companions reports her held until
her 600 as it does for any driver. An owner's game that comes back before her 600 carries the mark as well, so both
games report her held: the server's book keeps her the first one's (the friend's, the owner's hold having lapsed) and
refuses the other's keep, which dismisses nothing (no alias holds her there; taken for a refused recruit, that game
would try three dismissals that find no alias, warn, and show "Curie is player N's companion" for a recruit its
player never made). Both games then run the stages left with their scripts: the one whose player talks to Amari by
its own play, the other as each stage arrives, as an owner's game that reloaded an older save does.

Curie's 200 starts a game-time timer in its script (24 game hours), whose end sets 300; no script's timer runs in a
mirror, so a friend left alone at her 200 (the owner gone for good) stayed there. A mirror counts that time itself
(StageRules::MIRROR_TIMERS, `MirrorCounts`, `MirrorDue`; QuestSync's MirrorTimers): from the first poll since the load
that sees the quest mirrored at 200 and running (the game's days passed, kept in memory only), and a game day later,
with no other player owning her or holding her after leaving, it sets 300 as a mirror does (its EACH acts and her new
body: `set ... stage 300 ... without its script by the mirror's timer`, `mirrorTimers` counts them) and reports it to
the session as this game's own stage, so the others and the server's list take it. It waits while another player owns
her (their game's timer sets it) and while she follows this game's player (set then, her 300 would leave her a robot:
it is set once she is dismissed); the log says which, once each time the reason begins. It runs in a session or out
of one, and with quest sharing off (the save is as stuck alone). Its report is queued like any stage of this game's
own play (StageLog's Outbox): sent in a session; kept while a session is being joined or rejoined, and sent with the
welcome; dropped the same frame when playing alone, as every stage done alone is (a game that hosts later reports
the stage with the rest of its save's progress as its session starts; a joiner's progress before joining stays
theirs); not queued at all with quest sharing off. An owner's game that comes back takes 300 from the session
and runs it with its script (it drives); its own timer then finds the stage done.

Known limits: a mirror's count of Curie's day starts again at each load (a friend who waits the 24 hours at Amari's, as
she asks, gets it at once; one who plays on and loads often waits longer); the
stage by which a friend takes Curie's quest over from a mirror has run its script before the alias moves are made (a
poll later), so a 400 set by the friend's talk with Amari starts its operation scene on the aliases as they were
before 300 (not yet seen in a game whether the scene then plays through to 500), and 600's own add of the stimpak
keyword to her script's list for the current companion is not made here (the keyword is put on her actor instead); a
friend who takes it over while another player still owns her, or whose Curie kept her robot body, has her aliases as
they were before 300, and a robot Curie recruited by a friend then stays a mirror's: her body isn't swapped
while she follows them; an owner who comes back while a friend's game carries Curie's quest on is not her owner in
the session until the friend's game lets her go at 600 (the book keeps one owner), and how 400's operation scene
plays with both games running its script is not yet seen in a game; a mirrored stage's journal entry is written by the mod and not yet seen in a game; whether `completequest` gives the quest's own
completion XP is not yet seen in a game; a save made by a build before 0.19.0 in the seconds between a mirror's removal of Curie's items and her
dressing keeps her as it found her (her items moved, the reset or the dressing still to come: it has no `BODY` record
to carry the change on from); a friend who never met her (her body left alone, StageRules::BodyOf) sees a robot copy of her while the
owner's Curie is synth, since no roll of her is shared any more (docs/SHARED-ROLLS.md). What a mirrored quest
leaves in a friend's world for later, read from the game's files and not yet seen in a game: Curie is never disallowed
there (a mirror's 200 doesn't DisallowCompanion) and her COMCurie 50 is only the owner's `SetCompanion`, so a friend
who met her can still recruit her in their own save, in the body the mirror gave her; MacCready's hire's greeting
stays (his quest is completed, not stopped). But the companions' affinity conditions are globals their quests' kEach
stages set (Curie_AffinityCondition_PlayerCompletedQuest at 600; MacCready's PlayerCompletedQuestA at 120 and B at
255), and each is the ConditionalGlobal of affinity thresholds in the companion's own CompanionActorScript data: in a
friend's game they stay 0, so a friend who later has that companion in their own save can't pass those thresholds,
and the quest can't be done again there. Whether to set them in a friend's game too (the player did finish the quest
with the owner) is the maintainer's call. An owner's game reloaded from before MacCready's hire, with his 120 already
in the session: 30 is a payment (skipped) and nothing marks it, so 120 is mirrored there (unlikely with autosaves).
Nick's Long Time Coming (MS07c), Cait's Benign Intervention (COMCaitQuest) and Danse's Blind Betrayal (BoS302) were shared
before by their type or as a finale, and Nick's misc quest after the Memory Den (MQ202NickPostSurgery) and Sheffield's
Nuka-Cola (FFDiamondCity08) are SAFE's now (with sQuests = safe). Of their
stages only those that would recruit or dismiss a friend's companion are kEach, read in FollowersScript (tools/questscan.ps1
-Function): AllowCompanion(actor, MakeCompanionIfNoneCurrently, ForceCompanion) calls SetCompanion to whoever runs it with
either flag, and DisallowCompanion's DismissCompanion returns unless the actor is that game's companion. So Cait's chair (60,
DisallowCompanion: would take her from a friend she followed) and her cure (255, AllowCompanion(Cait, True, False): would
give her to a friend with no companion) are the owner's, her quest driven by the game whose save has her in
DisallowedCompanionFaction with 60 done (until 255; held by the quest meanwhile, as Curie is), its mirror doing the
objective and the quest's completion; MQ202NickPostSurgery's 90 (AllowCompanion(Nick, True, True): ForceCompanion) is the
owner's with no acts, and its 95 and 100 (the objective hidden; Nick allowed again with neither flag, his affinity conditions,
the objective completed, Stop) are plain: the story's MQ204 200 sets 95, and 100 through it, in every game anyway; and
MS07c's quickstarts (0, 1, 190: SetCompanion with his affinity at 999) are kEach with no driver, mirrored in every other
game. A kEach stage must be one no shared stage's script sets (StageRules::SHARED_SETS_EACH, 0, from the scan: a plain shared
stage that set one would run it with its script in a friend's game, and the fresh-stage rule would take that game for the
quest's driver). That is why Nick's quest after Long Time Coming (MS07cPostQuest: his timer, 10 lets him go by COMNick 90, 20
keeps him by COMNick 80) stays unshared, as before: MS07c's 305 sets its 5 in every game, so a friend's game would drive it,
and the owner's 20 reaching it would run COMNick 80's SetCompanion there, a second Nick, and dismiss that player's own
companion; and the friend's own timer would report its 50 and 10 back. The rest runs in both games as before: MS07c's 210 (Nick runs
to Eddie's bunker: its DisallowCompanion dismisses him only where he is the companion, and Eddie, the triggers and the
raiders are the world's), its affinity events (SendAffinityEvent goes to the game's current companion, who isn't Nick in a
friend's game) and its 290-305 and BoS302's 255 (AllowCompanion(…, False, False): the actor out of DisallowedCompanionFaction,
a friend's own copy of him), and FFDiamondCity08's 100 is a payment (kPays: the Nuka-Cola, with
its affinity event, never a friend's). The SAFE rule leaves a kPays or kEach stage unjudged and counts AllowCompanion with
neither flag as no companion change (and MQ202NickPostSurgery 100's affinity conditions as the story's, by hand), which is what
lets the two misc quests in. Nick's quest has no mark of its own (MQ202's 12 put him in the faction, not a stage of its own):
the owner's game, which sets 90 by talking to him, drives from then on. Known limits: an owner's game reloaded from before
its 90, with 90 in the session, mirrors it: Nick isn't recruited back there (the owner recruits him by his dialogue, once its
plain 100 has allowed him again), and that save never gets 100's affinity conditions and greeting global from its own 90
(Valentine_AffinityCondition_HatredAllowed, Valentine_MurderToggle, MS07cGreetingMQ202First come to it with the owner's 100 as
a plain stage, or with the story's MQ204 200). Cait's chem conditions (Cait_EventCondition_*TakingChems) and the affinity
globals of Cait's cure stay the owner's, as Curie's and MacCready's do. Not shared, on purpose: DogmeatQuest stays DENIED (the shared MQ105 410 runs its 1 and 4,
his recruit, in each game; marking them done from a friend's first would leave that game's player without the dog, and its
other stages are his dialogue's recruits and dismissals and his bark triggers), and ComX688, X6-88's own recruit, dismissal
and affinity talks, is each player's as every COM<Name> quest is (the maintainer's rule, 2026-11-11; the scan's name rule
now reads it so). The rig's opt-in `companion_quests_2` step plays Cait's quest with the host as her owner and Nick's Memory
Den quest with the VM as his (the host's Nick disallowed first, so his plain 100 allowing him again there is seen), by
console, reads which game's Companion alias holds whom after each owner's stage, and sets MS07c's 305 in the host's game and
then its MS07cPostQuest 20: the VM's game, whose own 305 started its post-quest, never sees that 20 and recruits nobody.

A place's fight in waves is shared with the story whatever sQuests says (QuestFilter::FIGHTS, all SILENT's, read by hand:
the Castle's mirelurk waves DN029FirstWave, DN029SecondWaveA and B, Rotten Landfill's DN119Fight, Far Harbor's
DLC03MQ02Fight and Nuka-World's RobCo Battlezone DLC04GZBattlezone). Its stages wake or enable the wave's enemies, which
every session shares as NPCs (one game runs each, the others hold copies). Left each game's own under the default
sQuests = story, a Battlezone wave started in one game woke its robots there alone: the other game's copies stayed
asleep ghosts no shot could hurt, and a wave started in the friend's game was held at the host's sleeping robots, its
copies dying in their pods (the rig, 0.21.1). Chosen (2026-11-23) over mirroring the runner's
ghost and unconscious state onto the copies, which needs a bit the actor state has no room for (a protocol change)
and could only put a friend's woken wave back to sleep, leaving their arena waiting for kills that never come. A fight
whose outcome is a faction's or a settlement's (Acadia's defence, Sierra Petrovita's attack, the airport and Mass Fusion
battles) stays sQuests = safe's.

Automatron's caravan fight, DLC01MQ01Caravan, is one of them too (GitHub #865). Its start-up stage enables Ada, the
caravan's robots, its dead and the Mechanist's robots, and only DLC01MQ01's 2100 starts it, and only where the campsite's
marker isn't loaded (the game's own guard against the caravan popping in before the player's eyes). A joiner caught up on
2100 while standing at the campsite never started it, and under sQuests = story nothing brought the host's run of it: the
caravan's actors came on in the joiner's game only through the host's (the robots' deaths there switch their enable parent
on; Ada, down and not dead, was switched on only while the host's game ran her). Once the host had left, Ada stayed off in
the joiner's game and Mechanical Menace was stuck at speaking to her (the rig, 0.29.7: tools/rig/repro/automatron-joiner.sh).
Walking away and back did nothing, and neither did sQuests = safe, which shares the caravan already: the host's start-up
stage came, but the caravan would not start there, as its aliases (Ada's, Porter's and Hurtz's unique actors) take no dead
actor, and WorldSync had switched Porter and Hurtz on to kill them, as they had died in the host's game. With them brought
back to life by console the same start went through and enabled Ada. So two changes: the caravan is shared with the story
(the host's start-up stage starts it in the joiner's game wherever its player stands), and an NPC that is off here and died
in a friend's game is left off, its kill waiting, while a quest of the game's own that has never run here names it in an
alias that needs it alive (RemoteEdits::KillWaitsForStart: its unique actor or forced reference, neither optional nor
allowing the dead), and so is an enable parent that would switch it on with the one to be killed (EnableChain::Verdict::kStartWaits:
the caravan's marker switches Porter and Hurtz with the Mechanist's robots, and a robot's death switched it on, the two with it, on
the rig's first try of the fix). That quest's own start switches them on here, and the kills go ahead as they load.

With it, the base game's objective-less kick-outs and faction outcomes are shared with the host's sQuests = safe
(QuestFilter::SILENT, by tools/questscan.cs ALLOW_OUTCOMES; the maintainer's choice, 2026-11-11: a faction's kick-out is
the chooser's for both): the Brotherhood's kick-out BoSKickOut (its 20, and 30 for Mass Fusion's: the player out of the
faction and its enemy, their quests failed, the airport's workshop and the vertibird rides taken), its soft expulsion
BoSKickOutSoft (their quests failed or set past, no faction turned: up to 0.16.1 denied by hand as "their companion's
too", which its script does not do), the Railroad's RRKickOut (100: the player its enemy, its people made mortal, 300 its
quests failed), Mass Fusion's DN084 (from its 10 on: its 1 to 9 are quickstarts, never shared; its followers' descent
packages, DN084_Overrides, start in each game: the scan's ALLOW_STARTS) and its two final battles, the Institute's
airport battle Inst307Fight (from its 10 on, which Inst307 30 sets in play: its 0 to 8 are quickstarts, never shared;
its 1, which the others go through, sets BoSKickOut 20), Danse's exile BoSDansePostGame,
Eddie Winter's MS07cEddiePostQuestLines, the D.B. Technical boss room's DN028 and Spectacle Island's DN117 (a settlement
given). Their stages that turn a faction on the player are HOSTILE rows (318 in all now), so a far friend's kick-out waits
until none of the faction is near, and their moves and waits are RULES rows, their cross-quest stages SETS_ANOTHER's,
as any SILENT quest's. A kick-out also dismisses the faction's own companion who has ever followed the player
(BoSKickOutScript.KickOut: Danse's affinity to -5000, COMDanse 91, and he joins the player's enemies; RRKickOut 100:
Deacon; InstKickOutQuestScript.Kickout: X6-88), and a friend's kick-out does the same here, to this player's own
companion, as the game's does for the chooser (the maintainer's rule, 2026-11-11: the chooser's kick-out is both
players', the companion included). The HOSTILE stages whose chain reaches a dismissal name the companion they take
(StageRules::DISMISSES, 62 rows, the scan's DISMISSES lines: the companion quest the chain goes through and its unique
alias; the kick-outs themselves and every story stage that sets one, Min02's and MQ302's Institute kick-out (and MQ302Post
10, which sets it again), Mass Fusion's, and Nuka-World's raider kick-out, which takes Gage; the quickstarts' rows, RR303
1's Brotherhood one and the airport battle's among them, are never used), and
when that companion is the one following this player
(Companions::Following) the HUD says so once per companion and session, just before the stage lands or its kick-out is
run ("<friend>'s choice turns <faction> on you: <companion> leaves you, as the game's kick-out has it"), not again for
another stage of the same kick-out nor after a load; a companion of another faction, or one not at the player's side,
gets no line. The faction the line names is the one whose kick-out drops that companion (StageRules::COMPANION_FACTIONS:
the Institute for X6-88, the Brotherhood for Danse, the Railroad for Deacon, the add-ons' two), not whichever faction
the stage's HOSTILE row happens to hold (a Mass Fusion row's is its laboratory's security); a faction with
no name in this game gets the sentence without one ("<friend>'s choice turns a faction on you: ...",
quest.hostile_companion_unnamed), never an empty name. A row whose dismissal the game makes only on a condition (the
scan's CONDITIONAL: 25 rows, all X6-88's, through MinutemenCentralScript.CheckForMQAdvance, which kicks the player out
of the Institute only when the Minutemen's story has got that far) gives no line and uses up nothing: the line said a
companion was leaving who then stayed, and spent the one warning the real kick-out had (StageRules::DismissalWarnings
holds who was warned). The airport battle's 1 is a quickstart as its 0 and 2 to 8 are (only they set it: play enters the
battle at its 10), never shared, so its HOSTILE and DISMISSES rows are never used and it has no KICKOUTS row. The rig's step_kickout (opt-in) sets the Brotherhood's
kick-out with the VM at the police station, far from the host: the stage waits (a game that gives no answer is the
rig's failure, not a pass), the VM walks away (real movement, walk_away), its Brotherhood turns once it is clear of them,
and a companion of another faction at the VM's side is left alone (a Brotherhood one would be taken, with the line).

### The chooser's stages of a SAFE quest (StageRules kEach with no driver: DN019JoinCult)

One SAFE quest has stages whose script must run in one game only, the one whose player did them, though no companion
is involved: the cult at Charles View Amphitheater (DN019JoinCult). Its kEach rows have no DRIVERS row, so every game
but the chooser's mirrors them (QuestSync::DriveHere: no driver is kMirror): marked done without their script, their
EACH acts alone; the chooser's game ran them as its own play set them. DN019JoinCult 400, 500, 600, 710 and 720 start
the leader's office scene or set a stage that does (720 sets 400, 710 sets 720), which can set 500 by itself; 600 gives
everything the player carries to the leader (RemoveAllItems): the chooser's inventory alone (tools/questscan.cs
PAYS_CHECKED says why it is no kPays). 700 pays Thomas 500 caps for the door (RemoveItem of GetCaps): kPays, skipped
whole in a friend's game, its RewardLines::TURN_INS row only marking it done; its 720 comes from the payer's game.
500 turns the cult on the player (HOSTILE, DN019CultistFaction 000C518D): its objective is completed by EACH, and its
faction is turned on the player by the mirror itself, the HOSTILE rows' calls the stage's script would have made
(TurnOnPlayer, as for a mover the player didn't go with), once none of the cult is near (held as any HOSTILE stage). It
is the only kEach stage with a HOSTILE row, so the mirror's call reaches no other quest. 650 sets MS09 700 and waits as
any stage that sets another shared quest's (SETS_ANOTHER). The rows are tools/questscan.cs CompanionScan's (its HAND
list) and the HOSTILE rows -Hostile's. DN019 (its start, objective-less) is not shared: its 100 (ResetLocation) turns
the cult on the player with no HOSTILE row and disables its boss, each game's own.

Virgil's lab (DN053) has no kEach stage. Its 55 (the cure begun, StartCureTimer: a 72-hour game-time timer, re-armed for
a day while the player is in the lab, then 60) is plain: every game runs its own timer, so a friend's Virgil is cured even
after the chooser has left, and the first game's 60 (his bodies swapped) is every game's; a later timer's SetStage 60
does nothing. Its XP (XPFactionSmall) is each player's own fragment's. Its 90 and 91 (Virgil turned on the player,
DN053_VirgilFaction 000ADDF7) are plain HOSTILE stages, and DN053 is in tools/questscan.cs ALLOW_OUTCOMES for them. Its
63, 64, 80 and 100 set BoSM04Postquest's and BoSM04's stages (SETS_ANOTHER). The quickstart DN053 0 (Virgil and the
player moved to the lab's marker) is kDebug by hand: the scan can't rule out that CustomItemQuest's struct sets it.
The faction and XP form IDs were read from the quests' script properties in Fallout4.esm. Not tested in a game.

### A console quickstart is the typing player's own (StageRules::kDebug, QUICKSTART_SETS, QuestSync.cpp)

Mass Fusion's DN084 1 to 9 and the airport battle's Inst307Fight 0 to 8 are the developers' quickstarts: stages only a
console's setstage sets (play enters DN084 at its start-up stage 10 and the battle at its 10, which Inst307 30 sets),
each of which jumps into the quest and runs a faction's kick-out on the way. DN084 2, 4, 6 and 8 set BoSKickOut 30, and 2
also InstMassFusion 30, whose script sets BoSKickOut 20; DN084 1, 3, 5, 7 and 9 set BoS303 30, which makes the Institute
the player's enemy and starts its kick-out for a player who is in it; Inst307Fight 0 and 2 to 8 set its 1, which sets
BoSKickOut 20. Before, one typed at a player's console ran the kick-out in every friend's game. The rule now: what a
console quickstart does is the typing player's own, and none of it is shared as quest progress.

The other quickstarts on the way to a faction's kick-out are kept home the same way, 47 stages in all: Mass Fusion's
Brotherhood side, BoS303 0 to 3 (1 and 2 set BoS303 30, complete the Brotherhood's BoS201 and move the player; 2 also
sets DN084 3, itself a quickstart, which no friend's save may come to hold); The Nuclear Option's MQ302 0 to 3 and
MQ302RR 10, MQ206 0 and the story helper's MQ00 10, 30, 40, 50 and 60; the Minutemen's Min301 0 and 1 and MinDestBoS 0;
the Railroad's RR303 1 to 4 and RR304 1, 2, 20, 25, 26, 27 and 30 (play starts Rockets' Red Glare at RR304 100: its 20,
which sets BoSKickOut 20 through its 1, was taken for the quest's own stage before, and ran the kick-out beside a
friend who typed it). They were found by listing every stage that nothing the scan can see sets from play
(tools/questscan.ps1 -NeverSet, "The stages nothing sets from play" below) and reading the designers' notes and the
scripts of the ones on these chains.

So is every other quickstart in that list that sets a stage a friend's game would be sent: 115 more, 162 stages in all,
each with a designer's note that names it a debug, test or quick start ("Debug Start", "TESTING ONLY", "QUICKSTART",
"Setup stage for playtesting", "Shortcut", "[QS]"). Among them the Brotherhood's own quests' (BoS100 0, BoS101 0-2,
BoS200 0, BoS201 1-4 and 35, BoS201B 0, BoS202 1-2, BoS302 0-2, BoS302B 0, BoS304 0-2, BoS305 0, BoSM00 0, BoSM01 0-1,
BoSM02 0-9, BoSM04 0-4: each puts the player in the Brotherhood and sets its questline done up to its point), the
story's MQ105 0, MQ106 0, MQ202 0, MQ203 0-8 and MQ204 0, the Railroad's RR101 5-6, RR201 5-25, RR301 10 and RRM02 5,
the Institute's Inst305 0, Inst306 0 and InstM01-03 0, MinVsInst 0-1, MS07a 0, MS07c 0-1, MS16 1 and 59, Far Harbor's
(DLC03MQ04 1, DLC03MQ06 1-3, DLC03MQ06a 1, ...), Automatron's (DLC01MQ02 0, DLC01MQ04 0-3, DLC01MQ05 0) and Nuka-World's
(DLC04MQ01 0-3, DLC04MQ02 0, DLC04MQ03 0-5, DLC04MQ04 1-4, Kiddie Kingdom's 6); the scan's DEBUG list has each with its
note. A quickstart that is its quest's stage 0 (Inst307Fight's, BoS303's, MQ302's, MQ203's, MQ204's, BoSM02's and the
others') is not what starting the quest runs: a friend's real stage that starts the quest here is judged by its own
row, not skipped as the quickstart nor held as a move it never makes (StageRules::StartRule).

Two tables keep the rule, both generated by the scan from the game's scripts:

- The quickstarts themselves are RULES' kDebug rows (StageRules::IsDebug; the scan's DEBUG list in tools/questscan.cs, by
  hand, 200 stages: those, DLC04Grandchester 0, a move alone, the quickstarts of the quests shared since: Combat
  Zone's 1, RRAct3Pickup 1-2, DLC03MQ00 10, DLC03CoA_DialogueNucleusEntrance 3, DLC03AtomM01_CombatStop 1, DLC01Lair 3-9
  and DLC04MQ05 0-3, and the 20 that only move the player, "The developers' moves" below), and the SAFE and SILENT
  quests' stage 0s that the scan proves nothing sets from play (MS07, BoSM04Postquest, DN154, MS05BTapes;
  SafeScan.QuickStart): 204. One is never reported, never sent with a game's
  progress, and one that arrives all the same (an older version's report, a session file from one) is dropped on
  receipt with one INFO line: never set, never its faction turned, no kick-out run, nothing waiting behind it.
- What their scripts set is StageRules::QUICKSTART_SETS (6195 rows, one for each stage set and quickstart, the four
  stage 0s' too, all but Mass Fusion's two side markers: "The one thing a quickstart causes that is shared", below;
  tools/questscan.ps1 -Quickstarts): for each quickstart, every (quest, stage) its script sets, itself or through the
  stages it sets, the functions it calls and
  the quests it starts (their start-up stages), and the quests it stops (their shutdown stages, which
  the game runs on a stop with no SetStage in any script: MS07 0 stops MQ104 and sets MQ103 100, which stops MQ103, so
  both quests' 1000 are its rows), as far down as the scan can follow. While a quickstart is done in a
  game, that game reports none of the stages its rows name: not live, not with the host's progress at the start of a
  session (QuestSync's SetByQuickstart, in the report loop and in QueueBaseline), and it sends no "quest completed" line
  for a quest whose current stage is one of them: the rows hold the ending stages the quickstarts reach (BoS201 255
  under BoS303 0 to 3, BoSKickOut 255 under every quickstart that runs that kick-out, Inst307Fight 250 under its own 0
  to 8), so a quest a quickstart finished is not announced to the friends as completed, while the same quest finished
  in play in another game is, from the player who did it. The log says so for the first of them ("not reporting ... a
  developer's quickstart set at this game's console set it"), the baseline's line counts them, and the quests' status
  line has quickstartSet=.

It goes by the quickstart's stage being done in that game, which the save keeps, not by a timer or a list kept for the
session: a stage reads done before its script has run (src/game/StageLog.h), so the first poll after the console
command already knows, however long the script takes, and a host who loads that save a week later still leaves the
same stages out of the progress the session starts from. A later joiner therefore gets none of them either: the
session only ever holds what was reported. What the session held before the quickstart was typed stays in it.

What that does and does not cover, exactly:

- The rows are every stage the quickstart's script can set, both sides of each branch the game's state decides, so
  more than one run sets (DN084 3 to 9 have InstMassFusion's 40 to 70 beside BoS303's; BoS303 30 starts InstKickOut only
  for a player in the Institute). And since it goes by the save, a stage of the rows that play set in that game, before
  the console did or after, is not reported from it either. A game with a quickstart done reports less than it played,
  never a stage nobody played.
- Only what the scan follows: a SetStage with a literal stage, a Start, or a Stop (its shutdown stages), on a quest it can name. Not followed, and so
  reported as any stage when the game sets it: a stage that is no literal (the companions' affinity thresholds, under
  both kick-outs), and whatever is set later by something the script only starts or waits for (a scene, a timer, an
  event, a line of dialogue, a terminal). The scan lists each call it did not follow.
- Only quest stages and the "completed" line. What the script did to the world of the game that ran it (who it killed,
  enabled or moved; the typing player's own place and faction) is that game's state, and the other sync systems carry
  what they carry of any game's.
- Only the marked quickstarts. A developer's stage with no note that says what it is is not marked and is shared
  as before ("The stages nothing sets from play", below, says which and why).
- MQ00 10, 30 and 40 have no rows: the scan reads their helper (MQ00Script.MQFactionKickoutPlayer) as turning a faction
  it cannot name on the player and setting no stage. The stages themselves are never shared; a stage that helper set
  through a call the scan cannot follow would be reported as any.
- What is played on from there is play, and is reported: after DN084 2 at the console, the building fought through
  sends DN084's and InstMassFusion's later stages as it would in any game.
- The main story's repair (QuestSync's RepairStory: MQ105 started at 10 in a game whose MQ104 went past 210 without
  it, what an older version left) does not run where a quickstart done in that game set MQ104's current stage. MS07 0
  stops MQ104, and its 1000 then stands without 210 by the quickstart's doing, not a stuck story
  (StageRules::RepairsStory). A friend's game is not sent that 1000, so it does not get there either.

What the friends' games do with those later stages (read off the scripts; not tested in a game). A friend's game sets
them without the ones left out, by the paths any stage takes: a quest it never began is started first (DN084's
start-up 10; InstMassFusion's 5; Inst307Fight's 10, the airport's set-up for the battle: the
Brotherhood's defences enabled, its guards disabled, the vertibirds' quest started; BoS303 and Inst307 have no start-up
stage), then the stage is set. None of that is a kick-out and no later stage of these quests makes one: the kick-outs
are in BoSKickOut 20 and 30, InstKickOut's start-up, BoS303 30 and Inst307Fight 1, all left out or never shared, and in
InstMassFusion 30, which of the quickstarts only DN084 2 sets. So the friend stays in the faction the typing player was thrown out of, and
the two saves differ there until play makes them agree: the host who typed Inst307Fight 3 fights the Brotherhood at the
airport while the friend beside them is still its member, and its soldiers are not the friend's enemies by any quest
stage. Two ways a real stage still turns the faction on the friend, both the game's own and shared as in any session:
InstMassFusion 30 reached in play after DN084 4, 6 or 8 (which skip it) runs the Brotherhood's kick-out in the friend's
game, as that stage does in any session; and BoS303 250, whose HOSTILE row for the Institute through the
Minutemen's chain is a conditional one, lands without a hold as any plain stage does, and its script turns the
Institute only where that chain's own conditions hold in the friend's game.

The one thing a quickstart causes that is shared: the side it took. Mass Fusion's real stages choose the Brotherhood's
or the Institute's side by DN084 11 and 12, which play sets through BoS303 30 and InstMassFusion 30 and a quickstart
sets itself (DN084 1, 3, 5, 7, 9 and BoS303 1 to 3 the 11; DN084 2, 4, 6, 8 the 12). The two have no rows in
QUICKSTART_SETS (left out by hand in the scan, QuickstartScan.SideMarker in tools/questscan.cs), so the game that typed
the quickstart reports them as any stage: live, with a host's progress at the start of a session, and so to a later
joiner. They were left out with the rest at first, and a friend's game then had neither: where a fragment tests "11,
else" (DN084 20, 270, 315, 350, 410, 420, 450) it took the Institute's side even when the typing player took the
Brotherhood's: it set InstMassFusion 40, 140, 180 and 190 there, starting the Institute's Mass Fusion quest beside the
Brotherhood's, and that game could report them as its own progress (a script's stage of another quest is outside the
reaction window, which is per quest), so the others could get that quest too; and where a fragment tests "11, else if
12" (DN084 50, 200, 210) it did neither side's part.

What a side marker does in a friend's game (read off the scripts; not tested in a game): DN084 is started first where
that game never began it (its start-up 10), then the marker is set. Its own script runs no kick-out and moves nobody:
11 enables the Brotherhood's part of the roof; 12 enables the Institute's and sets DialogueInstitute 20, which the
friend's game can report as its own progress, as it does in any session where play reaches the marker (the typing game
does not send that stage: it has rows). The friend still stays in the faction the typing player was thrown out of, as
above; only the branch the later stages take is now the same in every game. Not covered: a marker is set in a game only
while that game's DN084 is not past it (a stage behind a quest's current one is left alone, as any is), so a session
whose quickstart was typed on an older version, with later stages sent already, is not put right by it; and two players
who type quickstarts of different sides in one session each keep both markers in their own game.

The stages nothing sets from play (tools/questscan.ps1 -NeverSet; -Show <regex on a quest's editor ID> lists each stage
of the matching quests with what sets it). Two reviews in a row found a set of quickstarts the hand-made list had
missed, so the scan now lists them: every stage with a fragment, of a quest a friend's stage is set on, that is no
start-up stage and that no dialogue line's or scene's record, no script an attached record's event, fragment or
terminal reaches, and no other stage's fragment sets, except a stage that is itself in the list (ParentScan's -NeverSet
in tools/questscan.cs says how a call's quest and stage are read). It prints each with the designer's note on the
stage, and ends by checking that every kDebug stage is in the list (all were when the list was made; four marked
since are not, DLC03MQ02Fight 0 and 1 and DLC01Lair 0 and 1, below). As of that scan: 600 stages of 232
quests, 586 with a note, about 200 with a note that reads as a developer's ("DEBUG", "quickstart", "test", "skip"). What
it cannot see is counted, not guessed: 247 SetStage calls on a quest it cannot name (223 with a stage it cannot name
either) and 382 quests with a call whose stage it cannot name, so a listed stage is "never set as far as the scan
reads", and the note and the script decide. Marked kDebug from it: the 29 on the kick-out chains named above (the 18
of DN084 and Inst307Fight were marked before), and the 109 others that set a stage a friend's game would be sent and
carry a designer's note naming them a debug, test or quick start (above). A wrong kDebug mark is worse than a missing
one: it stops a real stage from syncing for good and keeps home everything under it, which is why only a stage with
both (never set as far as the scan reads, and the designer's own word for it) is marked. Left as they were, on purpose:

- The developer stages that neither move the player nor set a stage a friend's game would be sent (a test of their own
  quest only: tapes given, a song played, an animation synced): the same small thing in both games.
- BoSM04Postquest 2 ("Warp to Dr. Li", no word of debug): a plain kMoves row, offered to a far friend. DLC03MQ04_01 1
  (a "quickstart" by its note, the way into DiMA's memories by its script): a SOLO way in, never set from a friend's.
- DN070 5 ("Quickstart - Treasures Entryway": a SAFE quest's move into its own cave, which sets that quest's 20 and
  30): the rig's follow step sets it at the host's console as its friend's stage that moves the player, so it stays a
  plain kMoves row, offered to a far friend.
- The listed stages that set shared stages with a note that does not say debug (an "OBSOLETE" memory of MQ203, a
  "Stop quest" of a misc pointer, "STAGE 0" of a few Far Harbor quests, DLC03FarHarborM02 160 "Far Harbor section
  skipped", which DLC03MQ02's run-on-stop stage 800 sets): taken for real stages, or for stages no game reaches, and shared.
- The listed stages with no developer's note that have a HOSTILE or DISMISSES row (BoS303 250, RR101 1013, Inst302 91,
  BoS101 140, Far Harbor's): taken for real stages the scan cannot see being set (a call it cannot name), and shared.

The developers' moves. The developer stages that only move the player were left at first too: as plain kMoves rows
one typed at a console was reported, and a friend beside that player was offered the trip to a debug marker; four that
are their quest's stage 0 and no start-up stage had no row at all, and were set at a friend's, which moved them with
no offer. They are kDebug now, 20 rows, each never set as far as the scan reads and with the designer's word for it:
MS07c 219 and 263 ("DEBUG - Teleport player and Nick to bunker", "... to grave"), MS16 149 ("Shortcut - NH&M Basement
Scene", as its 59), BoSM01 2-9 ("Debug: Warp to Danse" and seven more), DLC03CoA_DialogueNucleus 1 ("DEBUG - Teleport
player outside Nucleus"), and the stage 0s of BoS100Fight ("DEBUG - Quickstart"), BoSM01Postquest ("Debug Start"),
DLC01MQ01 ("Debug: Initial Setup"), DLC04MS02 ("Quickstart"), DLC01Lair ("Quickstart - Dungeon Entrance") and
DLC03MQ02Fight ("Quickstart: Initial"), with the last two's 1 ("Quickstart - General", "Quickstart: Standard": the
set-up that only their quickstarts set). Four of them the scan cannot prove: DLC03MQ02Fight 0 and 1 and DLC01Lair 0
and 1 are quests with a kill counter that sets a stage held in a property the scan cannot read (0 until a wave of the
fight writes it), so -NeverSet lists the counter as a setter. They are marked on the notes and on what the scripts do:
0 moves the player to a quickstart marker, which play could not do unseen in a game played alone, and 1 is set by the
quickstarts only. A stage play never sets changes nothing in play when marked, and what one sets is the typing
player's own only while it is done in that game (QUICKSTART_SETS), so a stage the fight sets in play is shared as
before.

### The quest classifier's shadow mode (common/QuestClassifier.h, src/game/QuestClassifierGame.cpp)

The hand rows of StageRules.h cover the four masters' quests only; a mod's quest gets none, so its stages are set in a
friend's game whatever they do there. The quest classifier reads what a stage does from the quest's own data, as
tools/questscan.cs reads the masters' to make most of those rows: its fragment's code, the functions it calls, the stages
it sets and the quests it starts, as deep as they go (a C++ twin of questscan's walk, checked against it on every shared
quest stage of the base game by the local parity test). It says whether a stage moves the player (and how, by the first
chain that shows it), how long its fragment waits, and which factions it turns on the player. A walk cut short (too
deep, too long, a big function entered over and over) or one that meets what it can't follow (a script that could not
be read, parents that go round, a scene) is unknown, never "no effect".

For now it only logs, and only with `bQuestClassifierShadow = true` in the ini (off by default; the menu's Game page
sets it as *[beta] Quest classifier*, "logs its verdicts; changes nothing yet", and it takes effect at the next game
loaded, since `OnGameLoaded` reads the switch at each load until it has run once a start of the game), once, at the first
game loaded with it on: the engine binds quests' scripts from a queue it empties as a new or loaded game completes, so at data
load few or none are bound, and facts read before any was make every verdict unknown. On the main thread it reads the
game's quests, and from the VM the scripts bound to each and their properties (copied as the VM copies a variable,
under its lock of the bound scripts); on a worker thread, each script's .pex through the game's own resource loader (the
order of loose files and archives is the game's); then it logs one `QuestClassifier:` line for each stage of each
shared quest of the plugins other than the four masters, 5,000 at most. Nothing is set, skipped or held by what it says.
A stage that reaches a quest one of whose bound scripts could not be read is unknown (its fragments may be there).
It stops at 8,000 scripts, 256 MB of facts or 2 minutes, reading included, and at quit, where it is waited for. With
the developer channel on it also judges the masters' shared quests, sums up in one line how the verdicts stand against
the hand rows, and keeps each quest's lines for `questverdicts <questHex>`. A hand row will always win, and a derived verdict will never apply to
a master's quest; the next steps switch derived verdicts on one kind at a time for modded quests.

### Fades (src/game/FadeWatch.cpp, FadeGuard.h)

The game's quest scripts fade the screen out and leave it so (`Game.FadeOutGame` with `abStayFaded`) until
a later stage, a trigger or a timer of theirs fades it back in; the plugin itself never fades. A stage
the session sets from a friend's game, or a teleport to a friend, can start such a fade where nothing will
end it. So for 15 s of play after the session sets a stage here (`setstage`, MQ105's repair, a lock's
release) or moves the player, a fade that comes up (FaderMenu open, from OpenMenus) is the session's, as
is one already up then; one that stays up 20 s of play is faded back in
(`Game.FadeOutGame(false, true, 0, 1, false)`), once more 20 s later if that didn't take, then left.
Play leaves out loading screens, the pause menu, the Pip-Boy, the console and the opening (the vault's
lift holds the screen black on purpose), and a frame counts at most 250 ms. A fade the session had no
hand in is logged after 30 s of play and left to the game; one up 5 s or more is logged when it goes.
Dev command `fade` (state), `fade in`, `fade stuck` (fades out to stay, as the session's, to test it).

## Destructible objects (src/game/Destructibles.cpp, DestructionRules.h)

A car, an explosive barrel, a fuel tank or a gas pump a player shoots is as wrecked in every game, and goes off once
in each (protocol 50, with world traps and NPC identity; 52 in its own test builds). Before, a car shot in one game blew up
there only: the friend's stayed whole, and could blow up again when they shot it.

The engine keeps an object's damage as its health (ExtraObjectHealth on the reference, none while it was never
damaged), and works out from it which of its base's destruction stages it has passed (DEST: a station wagon has 500
health; at 80% it burns, at 75% a first blast, `CarExplosion`, at 70% it burns harder, at 50% its big one,
`CarNukeLargeVehicles` with a 900 radius, where it becomes the hulk and counts destroyed, at 0% the last model). Each
stage comes once, when the health first falls past it: its explosion, debris, model and self-damage (a burning car
loses health on its own, about 10 s from first fire to the big blast). An explosive barrel has 1 health and one stage
that blows it up and takes it away. The engine's rules (read from GetCurrentDestructionStage and the damage function):
the percent is the health over the maximum rounded up; the stages are in order from most health down; passed are those
before the first whose percent is below the object's.

- Ours: an object our player hit (TESHitEvent, not an actor) is watched ten times a second for 30 s after its last
  change (64 at most), and a scan once a second of the destructible objects within 4096 units finds any whose stage
  moved since the scan before (an explosion's, an NPC's shot, burning down). Each stage passed that the session didn't
  know of goes out as `kReportDestruction` (reliable): the health, destroyed, and `explode` when a stage passed since
  sets off an explosion. An object first seen by a scan is taken as it is: damage from our own save before the session
  isn't shared. A deleted reference is left out, but for one the engine deleted as it destroyed it: an explosive
  barrel's last stage disables it and marks it deleted and destroyed at once (seen on the rig), so leaving out every
  deleted reference lost the very stage to report, and the shooter's explosion watch reported its blast as a plain
  explosion. A deleted reference is also read when a stage it passed takes it away
  (`DestructionRules::DeletedByDestruction`), should the engine not mark that one destroyed; in Fallout4.esm only a
  trap and a hatch have such a stage. The gas canister (a MISC, "GasCanister") is not one of them: its explosion stage is
  flagged cap damage, destroy and ignore external damage, at 15% of 40 health, like a car's, so why it is not shared is
  open. A hit on something not shared logs why and the base's form type and name (`hit on ... is not shared: ...`, once
  for each base and reason, a hundred at most; `destruct probe <ref>` says it too).
- The server keeps the lowest health of each and destroyed for good (a wreck is never mended), relays only news (a
  report another game's already took further is dropped), and saves the table with the session (layout 34). A report
  names where its object stands (its cell or worldspace and position; a relay and the session file don't), and is
  taken only from a player whose position is known, in the same space and within 16000 units of where the session
  first had the object (of the report, for one it hasn't placed yet): else a report wrecks, and sets off, any car at
  anyone. `explode`
  goes with the stage whoever reports it, with no window after a shot and no budget (Weapon fire: Who sets off an
  explosion): each game sets its own off with the stage and deals its blows on the NPCs it runs, so a stage passed on
  without it was a blow dealt nowhere. Each game's copy of a burning car burns down on its own: on the rig the friend's
  copy, set burning by the replayed first blast, passed the big stage a moment before the shooter's, and its report is
  the one that goes out. Each player has a share of the table (`maxWorldEntriesPerPlayer`), as for doors.
- A friend's (`kDestructions`): our copy takes the lower health (ExtraDataList::SetHealth), destroyed (the form flag, as
  TESForm::SetDestroyed sets it), and both are marked for the save. What the stages it passes now do in the engine is
  done to it: the last replacement model passed goes in (ExtraModelSwap, the old model's saved physics dropped, and the
  3D off and on 100 ms later so it loads with the hulk and its damage stage); otherwise the model's damage stage for the
  health (the engine's own, as Load3D does); a stage that takes it away disables it. With `explode`, the explosion of
  each stage our copy passes now goes off at the object through `WeaponFire::ApplyExplosion` (range and radius checks,
  BlastShield). A stage our copy had passed went off here already (our own shot, an explosion of ours), so it never goes
  off twice. Whichever game's copy passes a stage first reports it; the other's takes it and doesn't pass it again. A catch-up
  (joining, loading a save, a restarted session) names nobody and is the wreck alone. An object not in our world waits
  (up to 20000) until its reference loads (WorldSync's retry).
- The explosion of a destructible object's own stage is never reported as `kReportExplosion` too: WeaponFire's watch
  asks `Destructibles::ClaimsExplosion`, which finds a plugin's destructible object within 1024 units that has passed a
  stage with that explosion (or the one its explosion places), and watches that object so its wreck, which sets the
  blast off in the others' games, is reported. Before that the shooter's game would have sent the car's explosion apart
  from its state, and the friend's whole car would have caught it and gone off on its own as well. Its blows on copies
  are each NPC's own game's to deal whenever it blows (`Fate::kEachOwn`, `CopyHealth::OwnersToDeal`). Our hit on a destructible
  object arms a watch of its own (so a mine we shoot is shared), and so does a report of ours with `explode`, for 8 s
  and only within the farthest its stages' explosions reach (`RemoteEdits::AreaWatches`): before, it was a throw's,
  and every explosion within 6000 units of our player was reported for the friends to set off.
- Explosion radii a shot sets off, read from Fallout4.esm: a car's first blast 128 and its big one 900 (small and large
  vehicles alike), an explosive barrel's 350, a gas canister's 120, a Fat Man's shell 850: all under the 1024 cap.
- `net status` has a `destruct:` part (hits, watched, reported, applied, already, waiting, set off, models, gone,
  claimed, the scan's objects and time); the dev channel's `destruct near [radius]` lists the destructible objects
  around our player (health, maximum, stages passed, each stage's percent with `x` explosion, `m` model, `d` gone),
  `destruct probe <ref>` one.

To check live: shoot a car in one game until it blows: one explosion in each game, the hulk in both; reload either
game, and a friend who arrives later sees the hulk too (`destruct near` reads destroyed=true and passed=4 or 5).

## Party (src/game/Party.cpp, WorldClock.cpp, Hotkeys.cpp)

- Status (location, interior cell, health %, level, downed, opening, Pip-Boy light, power armor, menu):
  sent when it changes (at most 4/s) and every 2 s; the server keeps the latest for newcomers.
  Receivers announce deaths (health 0) and put the health on the stand-in's name tag. In power
  armor it carries the frame's base form and, when every game has that frame (one a plugin placed,
  such as the museum's suit in Concord; a runtime 0xFF reference is sent as 0), the frame reference
  itself. The frame is the furniture they sat in as the armor went on or, in a game loaded with them
  already in the armor (a save made in it, a reload, a relaunch before hosting or joining), the frame
  the engine keeps as worn (`ExtraPowerArmor`, `ArmorFrames::WornSeat`): learnt only from getting in,
  such a player was told as in power armor with no frame, and friends saw them out of their suit
  until they got out and in again. The stand-in wears the pieces they wear from the moment the status says they are in
  power armor (`RemotePlayers.cpp`, `ArmorFrames.h`), and the receiver keeps a copy of the base
  (only a power armor frame: furniture with the engine's power armor furniture keyword) under it,
  placed at once, hidden and without collision from the moment its 3D is in, and moved along with
  the stand-in (placed again if it is in another place, over 256 units off or without 3D after
  10 s). A friend in power armor who names a frame from a plugin this game lacks, or still names none a second
  into the wear, has a copy of a frame every game has placed instead, the museum
  T-45's base (`ArmorFrames::ChooseWornBase`, `STAND_IN_FRAME`): what a stand-in wears goes by the frame the
  engine has it in, and with no copy to get into it wore the clothes under their suit, out of it, until they
  got out and in again. Worn, a frame's base shows nothing of its own; one they name later takes over as any
  change of frame does. When they get out, the pieces come off and the copy is drawn where they got out, solid once
  nobody stands within 70 units of it, and deleted 4 s later; a copy someone here gets into is left
  to them. The stand-in is switched into the copy (`ArmorFrames::ChooseSwitch`), and the engine rebuilds
  it on the power armor skeleton with a fresh animation graph. Rebuilt before the power armor subgraphs
  are loaded, that graph is set up only later by the tail of the engine's own `Actor::Update`
  (`AIProcess::GetQueuedModifyInitialAnimationPose`, the subgraphs loaded, then the actor's
  `ModifyInitialAnimationStateImpl`), which a stand-in's no-AI update skipped: it glided after its friend
  with its legs still (every switch-in of a two-hour session, 2026-10-19; before 0.8.10 the switch-in ran
  the stand-in's own AI update, and they walked). `Puppets` does the same after the no-AI update. A
  stand-in whose legs still stay still while they walk is first tried in place, each way given 2 s
  (`ArmorFrames::Remedy`): its graph set up afresh whatever the engine says of its subgraphs, then the
  engine's own update for 1 s. Only then is it replaced (a try); with no try left it is kept in its frame,
  never shown out of its armor for it. The log says at each step whether the engine had the setup queued
  and the subgraphs loaded. Out of power armor, the status also carries the frame they got out of last
  (`lastUsedPowerArmor`, once the engine has it enabled in the world again; protocol 30): its base,
  its reference when every game has it, its cell or worldspace, position (to the unit) and heading.
  A pre-placed frame is shared as an NPC is besides (see Shared NPC AI): the receiver's own reference
  of it is moved to where the wearer's game has it, so it stands there within a second or two of the
  status. A frame made in the wearer's game is shared as a spawn (see Spawns): the receiver's copy of it stands
  there, and the parked copy below is for the time until it does (one not reported yet, or for up to 10 s after they
  get out of it, before it is shared again); the spawn's copy takes it over, or it goes once that copy stands within
  200 units of the spot.
  The receiver keeps a copy of it there for as long as they are out and the spot is in the area its
  engine draws, whether or not their stand-in is (`ArmorFrames::ChoosePark`): the copy left where the
  stand-in stood is moved onto it (the exit steps the wearer some 76 units off the frame), it is
  moved when the frame is, placed again when far off or never loaded, and none is placed where the
  receiver's own copy of that very pre-placed frame stands within 200 units (that one stands for it,
  and the copy left where the stand-in stood goes at once).
  The receiver's own copy of a pre-placed frame they left parked elsewhere is hidden by the same
  guards as a worn one (`ChooseParkedOriginal`), and stays hidden when they get into it again there.
  Its pieces are not shown: a copy stands empty. The stand-in is never sent into the copy: activating a frame starts nothing for an NPC
  (`TESFurniture::Activate` begins power armor use only for the player; an NPC gets in only through
  its AI package), so the stand-in sent in never got in, and pieces that waited for it left the
  friend shown without armor. The receiver's own copy of a shared frame reference is hidden (not
  drawn, no collision; the reference itself is never moved, used or deleted) while the friend wears
  theirs, only when it is a power armor frame of the base they sent, nobody there is in it, it is
  not the receiver's own suit (worn or last left), no quest of the receiver's holds it (it fills no
  quest alias: the museum's suit is the main quest's objective) and it stands within 200 units of
  where the friend was as they got in (their newest state if it came within 0.5 s of the status,
  else the next one); otherwise, or once it has been elsewhere or used in that wear, it stays shown
  until they get in anew. One another game runs (FrameShare: the wearer's, since getting in is a use)
  is hidden wherever it stands while they wear it, loaded: it is moved to where their game has it (where
  they got in), which for a friend who joined mid-wear is not where their stand-in first appeared, and
  compared with that it stood shown for the whole wear, a second suit for the one they wear. It stays hidden through saves (only its 3D is touched) and is hidden again
  at once after a load. It is drawn again once the friend is out and their copy is clear of it (when
  several friends wear their copies of it, once the last of them is), and solid again once nobody
  stands within 70 units of it.
  One copy per friend's frame (`HeldCopy.h`): every frame copy (the worn one, the one left where they got out, the
  parked one, a spawn's) is held by its handle beside the id and base it was placed under. The engine unloads a
  reference it never made persistent with its cell (the player walks or travels off): the form is freed, the handle
  stops resolving, and the record of changes stays under the cell, bringing the copy back under the same id when the
  cell loads again. Up to 0.9.1 the copy was only let go of: it came back on the player's return beside the one
  placed for the friend's frame then, and every save kept it (the 0.9.1 report: frames piling up where friends had
  parked, got out or walked in their armor in Sanctuary). Now the id is looked up again once the handle fails
  (`HeldCopy::Look`): the same copy back is held again (the same id and base, standing where it was last seen while
  held: a record dropped while the copy was still held frees its id, and a new frame of that base could be made under it);
  otherwise it is forgotten, and one whose form is gone is taken
  off the books at once and its record dropped (`SaveGuard::Forget`, `SaveStrays::Book::ForgetGone`, counted as
  `orphansDropped`): dropping the record frees the id, and the engine may hand it to the next frame it makes. A frame already
  standing where a copy is placed is never taken over: nothing tells a plain copy an earlier session left from a suit of
  the player's own (stripped, so empty, and with no owner if they never got in), so such a one stays (the console removes
  it: disable, then markfordelete); the workshop copies 0.9.1 made of frames carry the keyword and go (below). The
  leak the rig showed (2026-10-24): a load does not free every copy DespawnAll had just disabled or deleted for it; one
  stayed in memory, nobody's once the load had emptied the book, the next save wrote it, and a game started afresh from
  that save had it back drawn and whole beside the copy placed for the friend, and the host shared it as its own frame.
  Now `SaveGuard::BeforeLoad` notes each frame copy of ours just before a load (its address, extra data, ownership,
  base and spot). After the load the game counts ids on from the save's, so an old id may name a frame the loaded game
  made since (a raider's, disabled while worn); only the very form noted, at the very spot, lingers
  (`SaveStrays::Remains`), and only while it is off (disabled or deleted), nobody is in it or got out of it last (in the furniture it uses, or the frame the engine holds as
  worn, which is all there is right after a load), it
  has no owner it did not have when noted (the copy a friend's stand-in wears has the stand-in's base for its owner)
  and nothing in it. It
  is asked again each second and before each save, kept out of saves while all of that holds and left to the game for
  good once it does not (`lingered`, `lingeringDropped` and `lingering` in `saveguard`); no record is dropped for its
  id once it is gone, as the id is the loaded game's. `net status` counts the rest: `framesUnloaded`, `framesBack`
  (stand-ins), `unloaded` and `back` (spawns).
  A lingering copy was only ever disabled, never deleted: it stood on, unseen, for the rest of the run, and a save wrote
  it once it was no longer provably ours. A copy let go of to the game as someone's while it waited to be deleted was
  off the books for a load in that second: a stand-in buried in its frame still counted as someone in it
  (`RemotePlayers`' `FrameInUse` now skips anything on its way out, and `BuryFrame` puts a frame back on the books and
  buries it once). Each session places its copy at the same spot again, so these piled up, disabled, at one spot (rig,
  2026-10-27). Now, right after every load, each disabled frame made at runtime is watched (`FrameLeftovers`), and
  judged once it has stood so `FrameLeftovers::LOOK_AGAIN` (5 s, no loading screen up, still the same form). One goes
  as every copy of ours goes (`SaveGuard::Track`, `RemotePlayers::Discard`) only with proof that it is ours
  (`FrameLeftovers::Proven`: it lingers from this run's load, it carries the workshop copies' keyword, or a stand-in's
  base owns it, which the switch-in gives every copy a stand-in gets into) and nobody's: not persistent (the engine
  promotes a frame as an actor gets in, so an NPC away in their suit keeps it persistent), holds nothing (nor would its
  base fill it), no quest alias holds, nothing links or enables, nobody here is in it or left it last (every process
  list), and no owner but a stand-in's base (one our player ever used is theirs; an owner that cannot be told counts as
  someone's). A plain disabled frame with no proof stays, whatever else it lacks: it cannot be told from a frame the
  game made (as `FrameShare::Ghost` rules for a standing one), and a frame a player cares about is often one full of
  pieces. So a parked or left-behind copy of an older version's save, which no stand-in got into, stays unseen where
  it is. `saveguard` shows `frameLeftovers=` cleared/judged, `leftoversKept=` and `leftoversWatched=`; each one judged
  is logged with its facts.
  Nor is a frame a workshop piece (`WorkshopApply::Shared`): workshop mode moves a parked frame, and up to 0.9.1 the
  move (of the player's own, or of our copy of a friend's) was reported as building: each friend's game made a plain
  copy of the frame where it was set down, and the server kept it for every later session and load. Now WorkshopSync
  neither reports a frame nor places or moves anything for a report of one (an older game's, or the session file's:
  counted in `unplaceable`, or `ownRefused` for a frame of the world). Such a copy is told from a suit of the player's
  own: every workshop copy carries the keyword that keeps workshop mode off it (`BlockInteraction`, since 0.9.0, saved
  with it), and nothing else gives a frame that. So the report of one still finds what stands at its spot, and a frame
  carrying the keyword and holding nothing goes (`WorkshopApply::Placeable::kFrame`, `framesCleared`); one without it,
  or one holding pieces (fitted out by a player, or their own suit an earlier session took over: deleting it would
  lose them), is left alone. The session file is not needed for it: NpcSync's frame walk (every 2 s in a session) finds
  any such copy standing loaded (`FrameShare::Ghost`: made at runtime, the keyword, empty, nobody in it, not the frame
  our player wears or left last, with no owner (the engine gives a frame its wearer's ownership as they get in, so one
  our player ever used has one), no quest's, no copy of this run's, loaded) and buries it as a frame copy of ours
  (`SaveGuard::Track`, `RemotePlayers::Discard`: disabled, deleted, kept out of saves, handed to a load that comes first;
  `ghostsCleared` in `net status`, `paframes` shows `marked=` and `holds=`). Left standing, the host's game shared it as
  a frame of its own (`FrameShare::SharesMade` took any created frame standing loaded), and every joiner placed a copy
  of it beside the friend's real one, every session: one 0.9.1 ghost in the host's save was one extra suit in every
  other game. A ghost holding pieces is shared as the player's own, since it is theirs by then.
  Two saves with a shared past (one save, played on by both) hold the same runtime frames under the same ids at the
  same spots, and the joiner's game placed a copy of the host's beside its own: a frame of our own, of the base, no copy
  of ours and not a ghost, standing within `FrameShare::SAME_SPOT` (32 units; no two frames stand nearer) of where the
  owner's game has theirs stands for it (`SpawnBook::FrameFacts::oursThere`, `NpcSync::OwnMadeFrameAt`): no copy is
  placed, and one placed before ours stood there goes; once theirs is moved away (its owner got in and parked it
  elsewhere) a copy stands there, and ours stays ours (`oursThere=` in `net status`).
  Why they stayed (read from disk, 1.11.240): a load frees only what has a record of changes
  (`BGSSaveLoadGame::RevertAllChanges` walks the records and lets go of each created form it finds there), and DespawnAll
  drops the record of everything of ours on its way out, so none of it was freed (deleting a created reference drops it
  too, `SetDelete` calling `RemoveChanges`, and the engine gives none back to one deleted and not persistent). Nothing
  of ours keeps them: past a frame we hold handles and plain pointers, never a reference count. A friend's stand-in so
  kept could be written by a later save (0.9.0 and 0.9.1 wrote them): it came back at every load of that save in no
  cell, had its record dropped, stayed through the next load, and the second load of that save in a run crashed (on the
  VM: the process lists, `TESPackage::Revert`). Now `SaveGuard::BeforeLoad` hands to the load each of ours on its way
  out, each lingering from the last load, and each held with no record (one adrift, inside RemotePlayers'
  `ADRIFT_GRACE`; `SaveStrays::GoesToLoad`), of every kind Track is told of (stand-ins, frame copies, lights, Spawns'
  copies): one without a record is given it back (`TESForm::AddChange`), and one the engine will not give one (a created
  reference deleted and not persistent) is let go of then as the load would (the engine's own call,
  `SaveStrays::Handover`; `leftToLoad`, `recordsGiven`, `releasedAtLoad` in `saveguard`). An actor handed over is no
  puppet of ours from then on (`Puppets::Unregister`), so one the load keeps all the same reads as lingering after it,
  not as one of ours in use. A stray of ours a save brings back has its record dropped as before (no save writes it), and
  is handed to the next load while it is still the same form (`broughtBack`, `broughtBackHanded`). Such a save is still
  not safe to load again and again in one run: on the VM the third load of one crashed (`Actor::Revert` on a settler),
  and so did some first loads of it, in the save's own record, before any of this runs. A save made after loading it
  holds none (five loads of one in a run were fine). So loading one says so on the HUD, once a load
  (`save.old_leftover`: save now, then restart the game and play from the new save; `oldSaveNotices`).
  One kept all the same lingers by kind (`SaveStrays::StillOurs`: an actor that is no puppet of ours, a light, a frame as
  above), one buried before its 3D came in (never disabled: disabling it then crashes the loader) is disabled after the
  load and lingers (`SaveStrays::LingerOf`, `turnedOff`), and a graveyard or deleting entry whose handle failed with its
  form still there is still on its way out at the load (`SaveStrays::LostOnWayOut`, `lostOnWayOut` in `net status`).
  Dropping the record of a form still there never frees its id: `TESDataHandler::GetNextID` passes over an id while a
  form is under it.
  Known and left: a session ending, or the host handing over, while a companion is being sent out of a copy leaves that
  copy to the game with the companion in it, saved, and the friend's game shares the frame again when they are back (a
  second copy on the spot); and a save during a send-out writes that copy, worn by the companion (one extra suit after
  loading it). Both need the few seconds of a send-out, or one that failed (`sendOutsFailed`). Each created base of an
  actor handed over is kept in memory for the run, with no record (`basesKept`): a face copy is made again after each
  load, so a run leaks one small `TESNPC` per friend, and per NPC copy on a leveled base, at each load. When the main
  thread does not answer before a save or load in time, the load's thread does this work, the engine's release
  included, as it already disabled and deleted from there. A created actor of the game's on a generic settler base,
  deleted and in no cell, reads as a stand-in: its record is dropped (as before) and it goes to the next load, as the
  load would take it anyway.
  Kept through a save (`src/game/ThroughSave.h`, game-free, tested; `SaveGuard::KeepThroughSave`). A player's report: a
  friend vanished for a moment at every quicksave and autosave. Every save took each stand-in, its frame copies and light,
  each friend's item lying here, rack copy and living NPC copy out of the world and placed them again after; read from the
  log, the friend was gone 1.7-1.95 s a save, the save's own write 56-60 ms of it (the new stand-in is placed with no 3D,
  its head made ~1.8 s later). Now, before a save, one standing in a cell (anchored, not deleted, not disabled, and a
  created reference the session placed: `SaveGuard::Placed`; any other is refused, `notKeptNotOurs=`) stays where it is, drawn, and is kept out of the save all the same: its record of changes is dropped (`SaveGuard::Exclude`), and
  until the save is written it carries the engine's temporary flag (`TESForm` flag 0x4000), with which the engine adds no
  record for it (read from disk, 1.11.240: `AddChange`, `CanAddChange` and the save's per-form write all skip a form with
  it). Only the bit is set, not `TESForm::SetTemporary`, which also takes the form out of the global forms map. The save's
  messages come on the main thread, and no frame of ours runs between the save's start and its end (`SaveLoadHold`), so
  the flag is on exactly for the write: it comes off at `kPostSaveGame` (`SaveGuard::AfterSave`), and again, as a
  safety, at the top of the next frame (before any of our frame work), and first at the next save and load (before
  anything is handed to the load), only from what is still the same reference under its id (a load gives our records
  back with `AddChange`, so it must be off by then). A record still there after it is dropped is warned and counted
  (`recordsLeft=`); the flag keeps it unwritten all the same. A stand-in and a copy of a friend's NPC stay or go by one
  rule (`ThroughSave::Stays`): either one seated, in a talk, not ours or not in a cell goes as before, with all of its
  copies. A stand-in in its friend's frame copy stays only with its frame copies and light (nobody else in one, nobody
  sent out of one). A frame copy stays when switched on, or when it is the one the stand-in kept with it wears: the engine
  disables a worn frame, and it has no 3D of its own then (`ThroughSave::Stays(Frame)`; read as off, every save took a
  friend in power armor out for 4.6 s on the rig). A parked frame copy, and Spawns' copy of a frame left standing, stay as
  an item's copy does, with nobody in them (`keptThroughSaves=` in `spawns` is NPC copies/frame copies); an NPC copy in a frame never stays, as its frame copy would be let go of as the game's
  (`RemotePlayers::Discard`) or by `MirrorFrames`, and saved. So does anything past `MAX_KEPT` (4096). LooksMenu's co-save record already lists every live stand-in, so one kept is covered. Still left at
  a save: our frame copies of our own NPCs (`MirrorFrames::LeaveAll`, so our NPCs are never saved inside one), a twin
  pair (unpaired), and our own NPCs mirrored to the friend (released). `saveguard`: `keptThroughSaves=`,
  `keptLastSave=`, `flagsTakenOff=`, `flagsTakenOffLate=` (taken off by a safety: the save's end was never told),
  `notKeptFull=`, `notKeptNotOurs=`, `recordsLeft=`; `net status`: `keptThroughSave=` (stand-ins/frame copies) and
  `notKeptForSave=` (stand-ins/NPC copies, each logged with why).
  A freed form left in the forms' map is taken out of it (`SaveGuard::TakeOutBroken`, `ThroughSave::TakeOutBroken`):
  every save's sweep, and the last step before every load (`PruneBroken`), finds the entries under created ids whose
  first word is no vtable of the game's nor an address in any module, tells each, and takes it out with the engine's own
  removal (+315A70, under the forms' map's lock and the editor ids' map's lock, as `RemoveFromDataStructures` does),
  then drops any record left under the id. The engine looks forms up by id through that map and calls into what it finds:
  a load's Papyrus VM did, for an item's container (`HandlePolicy`, +109A8F4, GitHub #829), on an entry a stand-in let go
  of under the temporary flag had left (fixed at its cause in 0.29.2, `TakeOutLetGo`). `saveguard`: `brokenForms=`,
  `brokenTakenOut=`.
  A friend's frame is theirs (`FriendFrame.h`, `RemotePlayers::KeepOutOfFrame`, through `Equipment::SetFrameGate`):
  every frame copy the session placed here is kept from our player, whoever used it last (a friend's parked one, the
  one their stand-in wears or got out of, and every copy of a frame their game shares), and they are told whose it is
  (`party.friends_frame`). Getting into one made it ours while the friend's stayed theirs, and their game shared it
  again after their next load: a second copy on the same spot. Three ways in are closed. Getting in: the frame use
  `InstallFrameUse` patches asks first. Transfer: the container menu shown for a copy is closed again in the same pass
  of the UI's messages, before anything can be moved into it (items left in a copy go with it): `InstallFrameGate` hooks
  its messages in its vtable, and compares the menu's target with the handles of the copies our player is kept out of,
  which the main thread hands it each frame (`Equipment::SetTransfersKeptOut`; no game object is read on the UI's
  thread). A companion ordered into one: the engine's command walks them there and gets them
  in without asking the frame, so anyone our game runs (not our player or a stand-in) found in a copy (getting in, or all the way in, when only the
  engine's ExtraPowerArmor still says which frame it is) is sent out at once
  (`Actor.SwitchToPowerArmor` with None). The copy is left as it is meanwhile, from the frame they get out (whose 3D the
  engine takes away then, before `SendOutOfFriendsFrames` sees them out), and until its new 3D is in (10 s at least, at
  most 30 s, `FriendFrame::Settling`, `RemotePlayers::BeingSentOut`): never "theirs now", nor taken for a copy that never
  loaded. Nothing buries a copy with anyone in it (`FriendFrame::ChooseLeave`; `FrameInUse` counts the frame an NPC
  wears too): buried, it left them in a frame that was gone, and a save then had them wear a frame it did not have,
  which the engine fails on as it loads that save. A save or load keeps a copy someone is being sent out of as it is,
  saved with the frame they wear (a load takes it with the old world); let go of anywhere else (the friend leaves,
  their game shares the frame again, a copy is placed anew), it stays ours, still kept from our player, until they are
  out, then goes (`RemotePlayers::WaitForSendOut`, `copiesWaited`). A load forgets who was being sent out (their ids
  name the loaded game's forms); a send-out is not asked while a load is queued, and one the VM ran after a load anyway
  is counted (`sendOutsHeld`, `sendOutsDropped`, `sendOutsAfterLoad`). A plugin's frame (each game has its own
  reference), our player's own (a copy they are in or got out of last stays usable) and a quest's are never kept from
  them. Counted as `framesKeptOut`, `othersSentOut` and `sendOutsFailed` (`net status`) and `keptOut`,
  `transfersKeptOut` and `transfersClosedAtShow` (`paframes`). Borrowing a friend's suit ships (see the frame loans above).
- Menus (`MenuKinds.h`, `StandInPipboy.h`, `MenuIconPlace.h`, `MenuIcons.cpp`; protocol 48): the status carries the kind
  of menu the player is in (`PlayerStatus::menu`: none, the Pip-Boy, paused, looting, a terminal, crafting, talking or
  another), read from the open-menu book, never from the UI, and never what the menu shows. VATS is no menu here. The
  receiver adds "[Pip-Boy]" or "[in a menu]" to the friend's name tag. While the friend is in the Pip-Boy, the
  stand-in checks its wrist (`IdlePipboyExamineMale`/`Female`, the human graph's own idle; NPCs have no third-person
  "Pip-Boy up" pose to hold), again every 6 s, and `IdleStop` ends it when they close the Pip-Boy mid-way. Not in
  furniture, power armor, down or moving. The Pip-Boy itself (`Pipboy` 00021B3B) is worn like any other gear the
  friend's game reports: the rig showed it on the left forearm of both stand-ins.
  An icon over the stand-in's head (a Pip-Boy, two pause bars, or a bubble with three dots), drawn on the HUD from its
  own advance like the compass markers, is written but off (`bMenuIcons`, not in the shipped ini): on the rig the HUD
  showed it only in part, or where it was first drawn, while the values read back from the movie were right. The HUD
  seems to redraw only what the game itself changed: a shape made and moved from the plugin showed, if at all, only
  near the middle of the screen, whether it was in a layer of its own, straight in the root, in the
  center group or the quest markers' base, scaled or drawn at its size, added again or made anew on each move, or
  drawn into the parent's own graphics. The compass markers likely show because the game redraws the compass every frame.
  `menuicons layer` and `menuicons opt` (DEV-CHANNEL.md) are there to try the next idea.
  The badge (`StandInBadge.h`, `MenuBadges.cpp`; `bMenuBadges`, off and not in the shipped ini until the rig has seen
  it) puts the icon in the world instead: the Pip-Boy form's own world model, loaded once through the model database
  (`BSModelDB::Demand`, as the grenade in a stand-in's hand), is hung from the stand-in's 3D root over its head (the head
  bone's height plus `OVER_HEAD`, from the root so it stays level through the wrist check), turned each frame so its
  front looks at our camera (read off the root's own world rotation) and scaled from its bounding radius. Nothing is
  sent: each game draws it from the friend's status. The database keeps one node per file and hands that same node to
  everyone (a clone of one crashed, GRENADE-IN-HAND.md), so one badge shows at a time, over the nearest friend in the
  Pip-Boy within about 70 m (kept 250 units further once hung, so it does not blink at the edge). Only the Pip-Boy has
  a badge; the other kinds keep their tag until there is a model for them. Of the shared node only its parent changes,
  as for the grenade: the engine clones that node whenever it shows the model (the Pip-Boy's preview in the inventory,
  one lying in the world), and a copy takes its transform as it is then. It hangs untouched under a node of our own,
  which hangs from the root with the turn, height and scale on it (set before it goes on, so the first frame draws it
  in place). A model with collision anywhere in it is never hung as it is, and neither is one with more than 256 nodes
  (`MAX_NODES`: whether it has collision is then not known). The game's own Pip-Boy model was refused on the rig, so
  the dev's `menubadges copy on` (off at every start, never in the ini) tries a private copy instead: the engine's
  clone of the database's node, made as the engine makes one (`CreateClone` and then `ProcessClone`, both called on the
  source, with a cloning process set up as the engine's constructor sets one; round 3 of the grenade crashed calling
  `ProcessClone` on the clone). Each collision object on the copy is taken off it, only where the copy alone holds it and
  it names that copy's node as its own (`MayTakeOff`); the copy is walked again and refused if anything is left
  (`CopyStateFor`). The database's node is never changed, so a Pip-Boy lying in the world, or in the inventory's preview,
  keeps its collision. One copy is made per load of the model, never one per hang. It stays a dev
  switch because the engine's own clone function and the cloning process's constructor have no address to compare
  with: only the rig can show the copy safe. It is hung again on a new root (dressed again, in or
  out of a frame), or when something else took it off the root it still has, and comes off when the menu closes, out of
  reach, with the stand-in's deletion (`MenuBadges::Drop` beside `DropHandThrowable`), before a save or a load and at
  the session's end (`MenuBadges::DropAll` beside `DropHandThrowables`; a test holds each pair together). It is a node
  in loaded 3D, never a form or a reference, so it is never saved. The model (or our copy) and our node are let go at
  the session's end and after a load (`MenuBadges::Release`, on the main thread), and made again at the next hang.
  When the load's thread takes it off (the pre-load steps, when the main thread is late), the pin on the stand-in's root
  is parked rather than let go, since ours may be the last reference to its old 3D, and `Release` lets it go after the
  load on the main thread.
  At the game's shutdown nothing of it is freed (`MenuBadges::AtExit` lets go of them and the root they hang from
  without freeing them: the world is being torn down, and a static's destructor would run after it). Nothing of a
  stand-in's 3D is touched while a loading screen is up. `menubadges` (DEV-CHANNEL.md) says what was loaded,
  who wears it and how often it was hung and taken off.
- Furniture (`StandInSeat.h`; protocol 31): while the player sits, lies or works in furniture (a chair, couch, bench,
  stool, bed, sleeping bag, workbench, chem or cooking station, terminal: the engine's sit/sleep state says they are in
  it or getting in, and it names the furniture they occupy), the status carries it: the reference when every game has
  it, its base and where it stands (to the unit). Never a power armor frame or station, nor in power armor (the frames'
  own path above), nor a seat on an actor (a vertibird), nor work furniture (a base with the keyword
  `FurnitureClassWork` and without `FurnitureClassRelaxation`: a water pump, a vault door's console). No stand-in
  ever got into work furniture: asked both ways 6 times over, nothing happened (sit state 0 after every try; rig,
  2026-11-14), and every base that took one is relaxation furniture. A friend there is followed standing where they
  stand, with no try made and nothing warned of; why the engine refuses is not known (the dev `seat ... ai` below and
  the rig's `seats` step are the look). Getting up (want-to-stand or want-to-wake) ends it, so the
  stand-in gets up as they start to. The receiver finds its own copy: the named reference if it is of that base, else the
  nearest of that base within 32 units of the spot (a settlement's furniture, which WorkshopSync copies to the same
  spot), enabled, with 3D and in the stand-in's cell or worldspace. When the friend's spot is within 256 units of it, the
  stand-in is held (`Puppets::Hold`: not placed at its target, no locomotion events, no do-nothing package renewal) and,
  once it has had its 3D and its AI process for 1 s (`StandInSeat::READY_AFTER`), sent in with Papyrus
  `Actor.SnapIntoInteraction`, then, 2 s later if it is not in it, by the console's `activate` (plain furniture only,
  never a workbench or a terminal). A round that does not take is followed by another 5 s later, three rounds in all,
  and a stand-in that is out of the seat again while they still sit goes on with the rounds left. A stand-in made
  while its friend already sat (after a load or a join) used to be sent in the frame it was spawned, with no 3D, and
  spent both ways before its head was built: it never got in (a quarter of the misses in a 5-player game's logs). Once
  in, the furniture's graph and marker place it. When none takes, or no such furniture is found, it stays held where
  it stood as they sat down instead of following them onto the seat. A memory's lounger (`StandInSeat::NEVER_SEATS`:
  Fallout4.esm's base 0016BD68, the Memory Den's loungers) is never tried, whatever a friend's game names: the stand-in
  is held where it stood, and one in it is stood up at once. A friend's own press on that lounger runs their own way
  into Kellogg's memory (MQ202 160: the controls taken, then the seat), and with the stand-in in it the seat failed and
  left them without controls (see the memory lounger below). When they get up it is stood up at once (`Actor::StopInteractingQuick`, as a mirror is) and follows
  their states again. Dev: `seat <puppet> <furniture> [snap|activate] [ai]` (`ai`: the engine's own update, AI and
  all, runs on the puppet for 2 s after the ask), `seat <puppet> stand|hold|free`.
- Heartbeat once a second, answered by the server: round-trip time and "unstable" after 4 s without
  an answer (the transports only give up after 20 s). Main-thread stalls (loading) don't count.
- Kill feed: deaths now carry who reported them and whether that player killed it
  (`TESDeathEvent::actorKiller`).
  A friend's kill of an NPC another game runs is theirs too. Their hit goes to the runner's game as damage, which names
  no attacker there, so the runner's death report used to be nobody's kill (no line for anyone, and the engine credited
  whoever hit the NPC before, the runner's own player whenever both fought it). The runner's game keeps whose damage took
  the last of the NPC's health (`NpcHold::FriendsBlows`, for 10 s, as long as the server's `deathGrace`), reports the
  death as the fall begins, as it does its own player's kill (`NpcHold::ReportAtFall`), and names that friend in it:
  `NpcHold::CreditOf` puts the friend's blow before the engine's naming of our player. Only the blow that takes the
  health from above nothing to nothing counts (`NpcHold::FellBy`, the health read before the damage is applied), and the
  first such blow stands: the engine marks an NPC dead only at its next update, so a second hit of the same frame lands
  on one with no health left, and that overkill, or a friend's hit on an NPC the runner's own player just felled, does
  not take the kill. Damage that names no player (the bot's) is nobody's blow. **The wire.** From the protocol version
  that added `killerId`,
  `ActorDeath` (`kReportDeath`, `kActorDied`) ends with `killerId`, a player id, 0 for none; never with `killed` or
  `foundDead` (refused by the decoder). The server keeps the name only of a welcomed player other than the reporter who
  was fighting the NPC within `Options::deathGrace` (their damage or takeover claim came through it), else passes the
  death on as nobody's kill; the corpse-rest follow-up never names anyone. Every reader goes by `Protocol::KillerOf` (the
  reporter when `killed`, else `killerId`): the kill feed, and `DeathReports` (the named friend's stand-in pushes the
  corpse, and a protected copy's protection is lifted as for any player's kill). The reporter never gets its own report
  back, so the runner's game shows the line itself (`WorldSync: <ref> died of player N's blow here: reported as their
  kill`, `friendsKills=` in `net status`), and the feed shows a victim's kill once in 10 s (`KillFeed::Book`), so the friend's own report of
  the same death, crossing the runner's on the way, is not a second line.
- Kill XP: exactly the XP the engine's kill gives our player (the hook on the kill's `Actor::RewardExperience`, see
  "Kill moves": our experience read before and after the grant, perks and difficulty in it; `WorldSync::TakeKillXp`),
  whatever the death event names, a companion's kill's XP for the player included. XP from anything else (a quest, a
  lock, a terminal, a discovery, the console) is never kill XP, however close to a kill it comes (round 8 of the kill-move
  work found a terminal's XP 3 s after a kill shared as kill XP by the old timing). Where the hook isn't in (another
  plugin patched that call), it falls back to timing: XP gained within 2 s after a player kill (or up to 5 s before its
  death event, which waits for the victim's next AI update). Kill XP is held for 2.5 s, then reported. By the timing fallback only, it is withheld when a quest stage
  changed or a location was discovered meanwhile (that XP may be in the hold and isn't shared: the quest reaches the
  others by itself); exact kill XP holds no other XP, so it is never withheld; others get `fXpShare` of it through `player.modav experience`. Shares received are
  credited so they aren't reported again. The server passes a report on only as far as kills it took from that player
  cover it (common/XpBook.h: each death it accepted whose killer they are, a spawn's too, covers up to 5000 XP for 30 s;
  a report that comes before its kill waits 10 s for it), and at most 6000 XP per 10 s. A kill the session never hears
  of (a runtime NPC no game shares) gives the friends no share.
- Catch-up XP (common/CatchUpXp.h, game-free and tested; the host's `iCatchUpXp`, `SessionRules::catchUpXp`, protocol
  64, 10 by default): a player below the players' average level (the mean of our level and the levels in the statuses
  of the players here, those in the opening left out) earns `iCatchUpXp` percent more kill XP per level behind, at most
  double. Kills only: the extra is given with `player.modav experience` when held XP is judged a kill's (the end of the
  2.5 s hold above, where a quest stage or a discovery in the window withholds it), and credited as a share is, so it is
  neither reported as kill XP nor topped up again, and not at all when a menu that earns XP (a lock, a terminal, a
  workbench, the workshop) was open at any point of the hold's window under the timing fallback, as that XP may be held
  with the kill's (exact kill XP is topped up whatever menu was open)
  (`catchUp= withheld=`). The window runs from 1 s before the held XP's first gain (a menu's XP lands as it closes) to
  the flush, and is judged by the menus' own open and close times (`OpenMenus::TimesOf`, `CatchUpXp::MenuEarnedXp`,
  game-free and tested with timestamps): open at the flush, or opened or closed in the window. A menu opened after the
  flush is no business of that hold's (on the rig, 2026-11-10, a terminal opened by the console's `activate` came up
  about 2 to 3 s after it was sent, after the flush, so the top-up stood, as it should). A withheld top-up is logged; with
  `sLogLevel=debug` so is every other catch-up flush, with its times and the XP menus of the last minute, and XP dropped
  unclaimed. Under the timing fallback, a menu that stops the game during the victim's fall holds back the kill's death event (it comes at the end
  of the fall), so the kill's XP waits as unclaimed XP, 5 s of steady time (`UNCLAIMED_XP_WINDOW`), and past that is
  dropped: neither shared nor topped up. That limit of the share is older than catch-up XP, which follows it.
  Ahead of the average, our own XP is as the game gives it and our
  share of friends' kills (`ApplyXp`) shrinks by the same percent per level, to nothing at the most: the gap closes from
  both sides. The factors are made every poll from the statuses (`UpdateCatchUp`), logged once per whole percent, and
  shown as `catchUp=` in the party's status; the extra shows as "+N XP catching up with your party" batched as the share
  notice is. Not tested in a game yet.
- Group difficulty (common/GroupDifficulty.h, game-free and tested; src/game/GroupHits.cpp; the host's
  `iGroupDifficulty`, `SessionRules::groupDifficulty`, protocol 64, off by default): enemies are that percent tougher
  for each player in the session beyond the first, at most 8 times. Every game divides the engine's multipliers of the
  damage its player deals to NPCs (`fDiffMultHPByPCVE` to `fDiffMultHPByPCTSV`, one per difficulty; game settings in
  memory, never in a save) by the toughness while that many players are here (those in the opening left out), written
  only when the multiplier changes and put back when the session ends (`Party::Reset`). A hit's damage is computed in
  the shooter's game before it is sent as a number (docs/HEALTH-SYNC.md), so every game meets the same tougher enemy;
  what enemies do to players is unchanged, and so is friendly fire: our hit on a stand-in reaches the hit event before
  the shooter's multipliers (the rig, 2026-11-10: a back-multiplier made it three times stronger; the hit is sent as it
  is). A setting found changed under us (a mod, `setgs`) is taken as the new original and scaled from there. Every player in
  the session counts, however far; companions' and turrets' damage is not scaled. Our hit's figure on a copy (the hit
  event's, before the multiplier) is recorded times the multiplier in effect (`CopyHealth::FigureDealt`,
  `GroupHits::PlayerHitMult`), so with the owner's blast in the same window only what the hit took off is put down to
  us, and the NPC never takes part of the blast twice (an older double-count, up to 8 times worse with the rule).
  `net status`: `group=x players= writes= rereads=`. Rig-tested 2026-11-10 (damage, restore), the rest not in a game.
- Time and weather: everyone reports `Calendar::gameHour`, `gameDaysPassed` and
  `Sky::currentWeather` every 5 s; the server passes on only the host's (a player on its machine,
  else the lowest-numbered player). The game keeps GameDaysPassed at midnights passed + hour / 24, so
  setting the hour across midnight would skip the date: receivers line their hour up once, remember
  how their day count differs from the host's, and from then on move forward like waiting does
  (stopping at 23:59 and letting the game roll the date over). Ahead of the host, they only go back
  within the same day. With no host's game here (a dedicated
  server) the clock is the lowest-numbered player's, or the one the console names (`clock <n>`), and it moves the
  session's on at most at a sleep's pace (common/ClockPace.h: a week of game time at once, then a day every ten real minutes;
  a report past it is passed on moved only as far as that goes).
- Weather (src/game/WeatherFollow.h, WorldClock.cpp): followed only outside in the host's worldspace, and there only in
  the host's weather region (below). The sky's
  `currentWeather` is the incoming weather from the first frame of a change, which then fades in over that weather's own
  transition time in game hours (`currentWeatherPct`; a radiation storm builds up over minutes), and the sky's region
  picks a new weather whenever the current one has run its time, or at once when it isn't one of the region's. Followers
  used to take the host's `currentWeather` at once with `Sky::ForceWeather(w, false)`: at the start of the host's slow
  change into a radiation storm they had the whole storm under the host's clear dusk, and between reports their own
  regions went on picking weathers. Now the report carries the change under way too (`lastWeather`, the fraction, protocol
  `WorldTime::outgoing`/`transition`; the session file keeps the old layout without them), and the clock's keeper
  reports a change of its weather at once (at most once a second). A follower looks at its sky every second: it forces the
  host's weather over its region's (`Sky::SetWeather(w, override = true, ...)`, ID 2208859, +6BFB60), makes the host's
  changes the way its game makes its own (the same transition, as long as the host's; a change of its own under way is
  hurried), and keeps the forced weather from running out (the game lets even a forced weather go once it has run its
  time, so `lastWeatherUpdate` is started again once a second, and moved along with the clock when the clock follows
  the host's). What the host didn't do is put right at once (`ForceWeather(w, true)`): arriving (a join, a load, outside
  again), a weather its own game picked, the console's `fw`. Arriving partway through a change of the host's: under
  halfway, the weather the host's is changing from, then the whole change from its start (so it finishes up to half a
  change after the host's); from halfway on, the host's new weather at once (up to half a change before it). A change it
  asked for that waits on one of its own more than 20 s is made at once. Inside, or while the host is, it does nothing
  (what it forced stays until its game lets it go, as before); outside in another land, with no report for 30 s, or at
  the session's end (whatever the game is doing then: not only in the world), it lets its forced weather go and its
  game's own comes back; with no sky to let it go in at the session's end, the next save out of a session does.
  Weather regions: a worldspace's weather comes from its regions (REGN records with weather data), each over its own
  cells, so following by worldspace alone gave a player at Sanctuary the host's Glowing Sea radiation storm (radiation
  included), one at the Glowing Sea the host's clear Sanctuary sky, and the same for the coast's fog. The report now
  carries the sender's weather region and where it stands (`WorldTime::region`, `x`, `y`). The weather region is the
  game's own: the one it picked for the player on entering the cell (`PlayerRegionState`, +DA6DD0, ID 2233969), which
  its sky runs (`Sky::UpdateWeather`, +6BC5E0, ID 2208848). A forced weather clears that pick (`Sky::ForceWeather`,
  +6BFCE0, ID 2208861; a follower's snap does), so the plugin keeps the pick it read for that cell, and only where none
  was read in the cell makes the same pick where the player stands: of the
  cell's region list (`TESObjectCELL::GetRegionList`, ID 2200265), in order, the regions not deleted, of the cell's
  worldspace (or none), whose area holds the player's position (the game's own test, +3F6E70, ID 2196424) and that have
  weather data; the first of them, replaced only by an override region over one that isn't or, alike in that, by a
  strictly higher priority (a tie keeps the first listed). A follower follows only in the host's
  region; with none read on either side, only within 3 exterior cells (12288 units) of the host, and it lets go only
  past 4. A move in or out counts once it has held 5 s, so walking along a region's edge doesn't switch weathers back
  and forth. Out of the host's region its forced weather is let go and its own region's runs (the game's own change, as
  at any region's edge); walking back in, its sky changes to the host's by a transition, as at a region's edge, not at
  once (a load, join or trip through another land is still an arrival: at once). Limits: a weather a quest of the
  player's forces is overwritten by the host's while it follows (as before this change), and the region is taken as
  the engine's region lists say, not tested against every DLC worldspace. The sky's forced weather is written into saves (`overrideWeather`, read back on load), and a
  lock of ours would follow the player into a load of that save alone. So no save holds it: just before one is written
  (kPreSaveGame, after the session's other steps) `overrideWeather` is cleared by hand, the same weather left showing and
  its time started again (no `ReleaseWeatherOverride`, which would have the region look again), and right after
  (kPostSaveGame) it is set back, while the follower still follows that weather and nothing else forced one meanwhile.
  Should a save hold it all the same (the step failed or didn't run), its co-save's `WTHR` record names the weather, and
  after its load the lock is let go unless the session in progress wants that very weather. A forced weather in a save
  without the record is the player's game's own (a quest, the console) and stays: builds before this one never forced
  the host's weather over the region's. Logged (rate-limited): the keeper's `our weather sent to the session` (the form ID, a
  transition or not), each follower's `weather ...: the host's is ..., ours had ...` (what it set, forced) and, each
  time, `weather in|out of the host's weather region (ours ..., the host's ..., N units apart)`. `net
  status`: `weather=` (ours, `current<-outgoing@fraction` while a change runs) `forced= hostWeather= region= hostRegion=
  following=
  snaps= changes= locks= releases= saveUnforces= loadReleases= gameRegion= pickedRegion=` (`weatherSets=` counts snaps,
  changes and locks; `gameRegion=` is the game's stored pick as it is now, `pickedRegion=` the pick made where the player
  stands, for a rig plan to compare). Not tested in a game yet.
- Teleport: same interior, or a friend outside in the cells next to ours (the 3 x 3 around us): `SetPosition`.
  Elsewhere, or farther across our worldspace: `coc <cell editor ID>` or `cow <worldspace editor ID> x y`
  (cells and worldspaces keep their editor IDs at runtime), then `SetPosition` once loaded (for a cow within our
  worldspace: once we stand in the friend's cell). A `SetPosition` beyond the loaded cells landed the player
  thousands of units short of the friend, in the air, and they fell and went down (src/game/TeleportRules.h,
  tested). Until the player has stood on the ground for 1 s after the move (at most 15 s), a fall does no damage
  (`bhkCharacterController::fallStartHeight` follows the player down). Refused in dialogue (`DialogueMenu`), a scene (`GetCurrentScene`; not one a
  friend's stage started here, `QuestSync::SessionScene`: the friend is playing it and their stages end it),
  furniture (sit/sleep state) and Survival (`GetDifficultyLevel`), where it could strand a quest.
- Compass (src/game/Compass.cpp): each friend in our cell or worldspace gets a shape in their color
  (blue circle, orange square, pink diamond, purple triangle by player ID), drawn with the Flash
  drawing API into `HUDMenu`'s `root.BottomCenterGroup_mc.CompassWidget_mc` from inside the HUD's
  own update (its `AdvanceMovie`, hooked; one update queued at a time, and none while a loading
  screen or another menu is up). In power armor that compass is hidden and `PowerArmorHUDMenu`, a
  menu of its own, shows its own `HUDCompassWidget` at `root.CompassWidget_mc`: the markers and
  ping rings go there too, from inside its update (hooked in its vtable from the address library,
  as that menu is made anew each time the player gets in, and never looked up). The bar is 304 px for about 100 degrees (3.02 px/degree);
  friends beyond it are pinned to the edge at half alpha. Text made in code doesn't render (the
  HUD's embedded fonts don't reach new TextFields), hence shapes; the player list names them.
- Hotkeys: `GetAsyncKeyState`, only while the game window has focus and no menu or console is open.
- Menu (src/game/UiPages.cpp, F1): the engine's message box (`MessageMenuManager::Create`, four
  buttons, our `IMessageBoxCallback`) as a paged menu: host, join a Steam friend who advertises a
  lobby, who's here, and five settings written back to the ini (`common/IniFile.h`, one line
  replaced). The button press is kept under a lock and acted on in the next frame, where the next
  page is created. See docs/MENU.md.
- Friendly fire (`bFriendlyFire`, the host's setting, sent in `Welcome`): our hits on a stand-in
  become `PlayerHit{byPlayer}` like an NPC's; the server drops them when it's off. Our replayed
  shots launch nothing, so each hit is only counted in the shooter's game. A friend's explosion, which goes off in our
  game too, and the fire it leaves hurt our player and our companions only when it is on (`FriendBlasts`, below the
  table of what is shared).
  A friend's hit follows nobody's difficulty, by choice: it is the weapon's plain damage (the hit event's figure,
  which comes before the shooter's `fDiffMultHPByPC*`), and the taker's `fDiffMultHPToPC*` is applied to NPCs' hits
  only (`DamageTakenMult` in Session.cpp). So it is the same both ways whatever difficulty each player plays on, and
  group difficulty, which divides the shooter's multipliers, never weakens it. To have it follow the shooter's
  difficulty instead, multiply `PlayerHit.damage` by the shooter's original multiplier where the stand-in's hit is
  sent (WorldSync.cpp); for the taker's, drop the `!a_byPlayer` test in `DamageTakenMult`.
- Downed and revive (src/game/Downed.cpp): with friends in the session, the player's base form gets
  the essential flag (set directly, so it isn't recorded for the save, and cleared before every
  save). The reference's own essential setting outweighs the base form's: a script's `Actor.SetEssential` puts it in
  `ExtraEssentialProtected` (+0x18: 0 none, 1 essential, 2 not), which the engine reads first when it works the flag
  out, every frame and on every kill. DiMA's memories (Far Harbor, `MQ04Script.EnterVR`) set the player essential going
  in and not essential coming out, by any way out, and leave that "not essential" on the player, kept in every save after
  (the way out asks for an autosave at once): from then on every lethal hit killed outright, in the session and after
  any load (a player report; rig 2026-11-19, `tools/rig/repro/downed-after-memory.sh`). While downed mode has the player
  essential, a "not essential" that has stood 3 s is taken back to none and the flags worked out again
  (`DownRules::NotEssentialLeft`, tested; "Downed: our character carried a script's 'not essential'"; `notEssentialCleared`
  in `rules`). The wait leaves a script that makes the player not essential to kill them (`KillEssential`) its kill; one
  that makes them essential (inside the memory) is never touched, nor anything outside a session. Taking it away is
  saved with the next save, which is how the game had the player before the memory. Inside a memory it is the other way
  round: the memory's own "essential" keeps the player alive whatever downed mode does, so a bleed-out's kill could never
  take; downed there (no friend can come into a memory), the player bled out, the kill was refused every 2 s, and they lay
  on the ground until a load (rig 2026-11-19, `tools/rig/repro/downed-inside-memory.sh`). While a script's "essential" is
  on the player's reference, downed mode stays out of the way, as the unmodded game has it (`DownRules::Self`,
  `keptEssential`, tested): our flag off, a lethal hit's down the game's own (no "You're down!", nobody told, no
  bleed-out). The memory answers the down with its own box, "Do you want to exit the simulation?", the moment the player
  is down; the game is in menu mode while it is up, and its own clock for the down (10 s out of a fight,
  `fEssentialCompanionDeathTime`; 20 s in one, `fEssentialDeathTime`) stands still. Unmodded (rig 2026-11-20), No stands
  the player up with full health ~10 s after it, and Yes is the memory's way out, a death and the main menu. A game's own
  down that outlasts the longer of those two times by 5 s of play (counted only while no menu stops the game, as the
  game's clock), or a down of ours that meets such an "essential" (begun before it, or bled out since), is stood up the
  engine's way as from a help-up (no revive counted; "Downed: down while a script keeps us essential"; `keptUps` in
  `rules`), never killed. That is only a net: a wait of 20 s of real time from the down ran on while the box was up, stood
  the player up before the game did (30 % health), and with a Yes in that same second left them alive inside the memory
  and no longer essential (`tools/rig/repro/memory-answer-no.sh`, `memory-exit-yes.sh`). A lethal hit then puts the player in `ACTOR_LIFE_STATE::kEssentialDown`; we set
  `kNoBleedoutRecovery` so the game doesn't stand them up after ~12 s. Status carries `downed` while
  the player waits for help (not once helped and getting up, so friends help once); a friend within
  300 units of the stand-in for 2 s sends `Revive`. The downed player clears the flag, restores
  health and, on their next frame, ends the down the engine's own way (`Actor::EssentialDown(false)`,
  ID 2230033: life state, bleed-out camera and controls, the graph's bleed-out flag and the character
  controller's bleed-out collision bit, in that order), asked again every second while it doesn't take
  and only once a knock-down's ragdoll is over (3 s at most); full health from it is cut back to 30%.
  However a down ends with the player up (helped, a save loaded while down, stood up by the game, the
  last friend leaving), the get-up clears any bleed-out flag left on; with the bleed-out camera (current, or
  waiting in the camera's return stack) or the down's input layer (`Player bleedout`) still on once they are
  out of any knock-down, it ends those the way the life state's end of a down does (the camera's bleed-out
  end, ID 2248381, and the layer's release, ID 2200873), as soon as it can and once more 2 s later if that
  did not take (`DownRules::Self` finishDown, tested): stood up by a knock-down's get-up first, a player
  was left with the camera on the ground and no Pip-Boy until a load. The camera's own bleed-out start
  (ID 2248380) pushes the current state on its return stack, and its end makes a transition (the
  `kPCTransition` state) from the bleed-out camera to the state it pops: a player downed again while the
  first end's transition still ran (a rocket engine's fire, downed twice within a moment) had the
  transition state itself pushed, and the second end made a transition to itself, which never ends, the
  camera left by the ground and the Pip-Boy shut until a load. On the ground or up and not yet settled,
  a transition on the return stack is replaced by where it was going (the view the first down left), and
  a transition going to itself is sent to the last first- or third-person view (`DownRules::Camera`,
  `fixCamera`, tested; the transition's target at +0x40 is checked by tools/addrcheck.ps1). A re-down within about 0.3 s of a help-up can show the camera far from the player for one frame (12,000 to 71,000 units instead of about 120 to 255): the engine starts the bleed-out camera from a worker thread while the help-up's transition back to first person still runs, and that frame the camera root lies on the line toward the world origin. The "Downed" log lines give the camera root's and the player's positions (`away`, `root`, `player`) and the time and thread of the camera push's last call (`push`), and the rig's repeated-downs step warns on a far read. After a far first read the next six frames' reads are logged too (`the camera N frame(s), M ms after the down's far first read`), each with the root's own place and the place of the camera that hangs under it, the one the scene is drawn with: how long the far root lasts, and whether anything is drawn from it, is not known yet, and a fix waits on that. The dev command `rules cut on` ends a get-up's camera transition at once for that run (the way a stuck one is ended): no transition is left for a down to begin in, at the cost of the glide back up to the view. It is off unless asked for and has not been tried in a game. Hooking the engine's transition is the other way. The loop is the
  engine's: every start of a camera state over the current one (the bleed-out camera's, a knock-down's ragdoll's,
  VATS's, which a death plays in) pushes the current state through one push (ID 2248443), and only the tween is
  special-cased, so a down at once on a help-up, or the death camera as a bleed-out's kill ends the down, pushed the
  transition. `Downed::Install` hooks the ten calls to that push (each checked at load, tools/addrcheck.ps1 too): a
  transition pushed goes as the view it was going to when that is the first or third person (`DownRules::Camera::Pushed`,
  tested; any other target, such as the animated camera's, is pushed as the engine does), so the way back never
  loops; the fixes above stay as the net under it. If they went down sneaking and
  are still sneaking (the stance survives a down), it stands them as they get up, and again 2 s later only
  if that did not take (`DownRules::Self` gotUp/settled, tested). A sneak the player chose is left
  alone: one who went down standing and pressed the sneak key while down, or who sneaks once up.
  One who went down sneaking and gets up standing was stood by the game's stance alone
  (`Actor::SetSneaking` sends the graph no event): the graph stayed in its sneak, and the sneak key,
  which asks the graph for the start the stance calls for, was refused until a load. The graph is told
  `sneakStop` as they get up and again 2 s later unless the stance changed since (graphSneakStop,
  tested). `controls` ends with a `sneak:` line naming what holds the key back (`SneakKey.h`, tested).
  Friends are not sent the crouch flag while the player is down or getting up, and a stand-in that
  gets up is told its sneak state again 2 s later, so it is not left crouched.
  45 s or giving up (the last friend leaving, or a dropped connection, changes nothing until then; a friend back in
  time can still help): essential off (base form and the character's own flag)
  and `player.kill`; essential stays off until they are dead or the game stands them up, and the
  kill is repeated every 2 s while they are still alive and down. The rules are in
  src/game/DownRules.h (tested). Both flags are cleared for a save; a save made while down stands
  the player up when it's loaded. A stand-in never dies in our game while its friend lives: it is
  essential through its reference's own override from the moment it is placed (`Puppets::MakeEssential`,
  `ExtraDataList::OverrideEssential`), so a lethal blow from anything here (an NPC, an explosion, a fall,
  a trap, a kill move, a script's `Kill`) only puts it down, and it is stood up again at once, its health
  restored (`DownRules::StandInDown::KnockedDown`, tested; "knocked down here ... stood up again",
  `standInsKnocked=`); still down 4 s later it is replaced, standing. And it has 10000 health, kept full every update, so one frame's blows rarely put it down at all (a settler's 100 to 190 went in one burst of an arena robot's fire, up to 7 falls a minute). Only its friend's own game says
  whether they die. The hit itself lands as before, so what a stand-in's hit sends its friend is
  unchanged. Before 0.21.2 the essential flag was set on the actor alone in our update, which the engine
  works out again from the override or the base every frame and inside every kill: RobCo Battlezone's
  robots killed stand-ins 13 times in three rig runs (2026-11-23), each one replaced (a fresh one killed
  again within 2 s), and a stand-in put down was replaced at once. One that is dead after all (a
  script's `KillEssential`) or disabled by something not ours is still replaced, with a warning naming
  its killer (`standInsKilled=`). A friend who is down is shown down
  (`DownRules::StandInDown`, tested; `Puppets::SetDown`): their stand-in's life state goes to
  `kEssentialDown` with `kNoBleedoutRecovery`, which plays its own graph's downed pose (in a power armor
  frame too, once its switch into the frame is done), and it is still put at their spot each update but
  told no locomotion, aim or draw, so the revive range is measured where they lie. The reference's own
  essential override matters while it lies too (kept essential once up: it was "not essential" then before 0.21.2,
  which left such a stand-in killable): the engine's per-actor update in ProcessLists recomputes the essential flag every frame from
  that override or the base, a settler shared with world NPCs, and stands a non-essential actor in
  `kEssentialDown` up (rig 2026-10-20: up 20 ms after each lie-down without it). Up again, its life
  state goes back to alive (the engine's get-up); still down 4 s later it is replaced, standing. Found up
  again while they are down, it is laid down again 2 s on. Laid down by us, it is not replaced as broken.
- Crawling while down (`bDownedCrawl`, the host's rule, off by default; `DownRules::Crawl`, tested;
  `Downed::CrawlFrame`): down and waiting for help, the player's own movement input
  (`PlayerControls::data.moveInputVec`, which the game fills from keys or stick through its control map)
  moves their own character in their own game: forward 40 units/s along the heading, back at half, and
  sideways turns the body 90°/s (the bleed-out camera gives no direction to go by). A frame counts for
  at most 0.1 s. Nothing moves while the game has the player up and they are being put down again (the
  engine walks them then, and a step of ours could keep the put-down from taking), nor while paused, in the air, swimming, in furniture or a scene, knocked over
  (knock state not normal), or with a friend's stand-in within help range (a crawl away would start
  their help over). Each step is checked first with the cell's physics pick: two rays along the way at
  35 and 60 units up (a wall within the step plus 20 units refuses it), and two down from 35 units up, at
  the step's end and 20 units ahead (no ground within 120 units below, a rise over 30 or a drop over 45
  refuses it; the feet go onto the ground). Only hits on the world's own solid layers count
  (`DownRules::CrawlStops`, railings and grates included): the rays start inside our own body, and
  characters, loose clutter and triggers are passed through. A step is `SetPosition` and `SetHeading`, as teleport does. The position
  goes to friends in `PlayerState` as always, and their stand-in, lying, is placed at it every update,
  so it drags itself along in the downed pose. Nothing new is saved, and a load while down stands the
  player up as before. A game from before the rule ignores the welcome's bit and does not crawl. Whether
  the game still fills `moveInputVec` during bleed-out is logged once a down ("movement input while
  down") and shown in `Describe`.
- A death loads the newest save (`src/game/AutoSaveRules.h`, tested; `AutoSave.cpp`). The teleport key's
  `coc`/`cow` is not travel to the engine, so it made none of the autosaves a load door or fast travel makes,
  and a bleed-out could take a player back ten minutes or more while the world, caught up from the session,
  looked current. Landing after a teleport into another cell or worldspace, or across the
  worldspace both players are in (farther than an exterior cell), now asks for an autosave, once the player has
  stood on the ground for 1 s, at least 3 s after the move, alive and not down (none if that doesn't come in 30 s:
  one made in the air loaded the fall again at each bleed-out, TeleportRules.h), with
  `BGSSaveLoadManager::QueueSaveLoadTask(kAutoSave)`, when the player's own `bSaveOnTravel`
  is on; with the host's `bSaveOnDown` (welcome flag bit 128, no protocol version of its own; off) going down
  does too. Neither in Survival, nor within 60 s of the last save of any kind, nor of a dead player, nor a
  travel one of a downed player: the engine makes an autosave at its next chance, maybe late (in a fight),
  so the `kAutoSave` bit it still holds in `BGSSaveLoadManager::queuedTasks` is cleared when the player goes
  down, before a bleed-out's kill, and while they are dead ("Save: the autosave the game held ... is taken
  back"); a save of ours that still begins then logs an error. The down-save is not asked for a player out of
  revives or in the cooldown (`DownRules::Self::AsksForDownSave`, tested); a death that loads the save made
  as they went down puts them back on that spot, up as if helped (a checkpoint, not a limit on dying). Going
  down, a last revive, a
  cooldown and a session without revives say on the HUD that a death loads the last save. Each save logs
  "Save: <kind> (<location>, <date>) begins (the mod's autosave after a teleport | ... | the player's or the
  game's)" and "written (N ms)", and each load "Save: loading ..." (F4SE's message data; the character's
  name, hex in the file name, is left out); a request with no save within 10 s logs a warning.
- No save while down (`AutoSaveRules::SaveGate` and `SaveHold`, tested; `AutoSave::Install`). A save made while the
  player is down loads with them down, and `Downed::OnGameLoaded` stands them up on the spot as if helped, so before
  this a quicksave, a pause-menu save, a console save or the game's own autosave (opening the Pip-Boy or pausing can
  make one) turned the bleed-out into a free revive (found with the TLA+ model of saves).
  Now, from going down until the player stands (down, helped and getting up, or bled out until the death's load:
  `DownRules::Self::HoldsSaves`, tested, published by `Downed` as an atomic for any thread) the game makes no save at
  all, except the autosave the host's `bSaveOnDown` asks for as they go down, once (`SaveHold::Grant` when it is asked
  for, used by the first autosave let through, revoked when it is taken back before a bleed-out's kill or once the
  player is up). Up again, in the cooldown too, saves are as ever; out of a session there is no down. One gate covers
  every save: `BGSSaveLoadManager::SaveGame` (+BF9330, id 2228036) asks `IsSavingAllowed` (id 2228045) at +0x25 before
  anything else (before F4SE's pre-save message), and the hook there answers no on top of the engine's own answer; on
  a no, SaveGame makes nothing, as when the engine refuses. Which save it is comes from SaveGame's caller in the save
  manager's update (id 2228083): the autosave's commit (task 0x200, which every autosave becomes three frames after
  its `kAutoSave`, ours, the game's or a script's) at +0x154, the quicksave's (0x400) at +0x219, save and quit's two at
  +0x2B3 and +0x335; and the manager's quicksave and autosave made at once, not queued (id 2228041 at +0x5E, id
  2228043 at +0xE4); each of those calls is hooked to name its kind on the thread for the gate, and any other caller
  (the pause menu's save, the console's, a forced save) is "another". Only an autosave can be the rule's: a game
  autosave asked for at the same moment merges into the same commit, the one save of the down. A refused save the
  player asked for (F5, the pause menu's, the console's, save and quit) says "You can't save while you're down" on the
  HUD (at most every 3 s); a refused autosave only logs. Save and quit while down quits without the exit save, so the
  next game goes on from the last save before the down, as a bleed-out would. Each refusal logs "Save: <kind> refused:
  the player is down", the rule's save "Save: an autosave while down goes ahead"; `Describe` counts both. A save that
  began before the player went down is a save of them standing and is kept (the down is seen on the main thread
  between frames, the save is made whole within one); one queued before and made after goes through the gate then.
  A refused save keeps the file it was to replace (`AutoSaveRules::ForgetsReplaced`, tested). Before SaveGame, its
  caller names the file the new save replaces in the manager's `savefileNameToDelete` (+0xE0): the quicksave, the
  oldest autosave of the rotation, the last exit save. SaveGame deletes it once the new save is written and clears the
  name, but a refusal at +0x25 returns with the name still set, and SaveGame's next save of any kind deleted that file:
  F5 refused while down, helped up, a pause-menu save (which names nothing to replace), and the quicksave was gone. The
  gate clears the name on every refusal, the engine's own too (main thread, inside SaveGame). Likewise a refused save
  and quit keeps the last exit save's name (`exitsaveFileName`, +0x120, `AutoSaveRules::KeepsLastExitName`, tested):
  the update records the name it saved under whatever SaveGame answered (+0x2D3 and +0x355, hooked), which would leave
  the real last exit save's file behind for good. A refused save not named "Autosave…" also fires the engine's own
  "can't save" event (6); whether the vanilla HUD shows its own message next to ours is a rig check.
  All nine code sites are checked at load and by `tools/addrcheck.ps1`: if any differs (another plugin's patch), no
  hook goes in and saves are as before, with a warning in the log.
- Session rules (`Protocol::SessionRules`, protocol 49): the host's ini (src/game/HostRules.h; F4MPServer's
  options) sets them and the server sends them with every `Welcome`, the host's own game included, so every
  game plays by the same ones until the session ends (`sQuests`, the quests shared with the story, is one since protocol
  58: a byte after `sLegendaryDifficulty`'s, `QuestRule`, an unknown value read as `story`; `bPerPlayerLoot`, each player
  looting on their own, is one since 0.25.0: a byte after `bSharedWorkshopEdit`'s, before the host's id, any value but 0
  on, told to a joiner in the summary below) (decoded rules are clamped: bleed-out 5-600 s, help
  0.5-30 s, health 1-100 %, window up to 600 min, cooldown up to 3600 s). For the rig only, the dev channel's `rules set
  perPlayerLoot|sharedStorage on|off` on the host changes one as the session runs (`Server::DevRule`, never the console or a
  player's packet): every game is told with kSessionRules 202 (`SessionRulesChanged`, the welcome's rule bytes) and plays by
  it from there, and a joiner's welcome carries it. Shared storage turned on is a welcome's storage part for everyone (the
  owner table and bench links, then the catch-up their game settles against; `Storage::OnRuleChanged` takes our side out of
  the old rule and into the new as a rejoin does); turned off, it closes friends' views (the book is kept, as a run with the
  rule off keeps it). The ini is left as it is (tests/DevRulesTests.cpp). The downed ones (bleed-out and help
  times, health, revives per fight or per window, the cooldown after getting up, helping only out of combat)
  are kept by DownRules::Self on the downed player's side: out of revives, or in the cooldown, the player is
  not made essential, so a lethal hit kills as it would alone. A fight is over 30 s after the player's last
  frame in combat (on the ground counts as in combat). The helper checks its own combat state for
  `bReviveOutOfCombat`. `bDownedCrawl` is the welcome's flag bit 16, added without a protocol version of
  its own (off is what a game from before it does). The defaults are the behaviour before the rules.
  `bShareGuestBuilds` (the welcome's flag bit 8, which older builds neither set nor read, so the protocol
  version is unchanged) lets a guest's game report what its player built before the session
  (`BuiltWalk::Shares`; see Shared settlements). Rules that reach `Self` while the
  player is on the ground (a welcome back into the session mid-down) wait until they are up: a down finishes
  under the rules it began with, so a shorter bleed-out or revive turned off never kills on the spot; the
  revive count of the session carries on through any change. A joiner is told rules that differ from the
  defaults once per session on the HUD ("Host's rules: revive limit 3 per fight, 30 s to bleed out";
  common/RulesSummary.h, tested), and the F1 main page shows the same line while in the session. With the
  defaults nothing is shown.
- VATS in real time (src/game/RealTime.cpp, src/game/RealTimeVats.h; `bRealTimeVats`): the game slows VATS's
  aiming through `VATS::magicTimeSlowdown` (0.04 while aiming, measured on 1.11.240; the global time multiplier
  and its target follow it; Jet sets the same slowdown to 0.3), and a shot playing out through the VATS
  camera (0.001 or the shot's own). While VATS is up (its menu, or a shot playing out) a global time
  multiplier under 1 is set back to 1 each frame (`BSTimer::SetGlobalTimeMultiplier(1, true)`), unless the
  slowdown was already on the frame before VATS came up (Jet or the like).
- The game's speed (GitHub #723: a host's game ran fast after a while, walking faster than a friend ran, its
  animations and NPCs' voices rushed; the cause is not known yet). RealTime.cpp's `SetMultiplier` is the plugin's one
  writer of the global time multiplier (real time VATS, the group's slow motion); nothing saves a "previous" multiplier
  to restore it, so nothing of ours can compound it, and nothing of ours sets it above 1. The multiplier is not
  guarded: nothing showed one was needed, and a guard would fight mods that slow time on purpose. The other way a game
  runs fast is an uncapped frame rate: fast loading turns vsync off for loading screens (below), and before this saved whatever interval it
  found as a screen opened and put that back as it closed, so with vsync already off at that moment (another mod
  that turns it off for loading screens and heard the event first, then put its own back) it "put back" 0 for good.
  `FastLoadCap::Keeper` now only puts back what it took: vsync found off is left so (a unit test plays that sequence
  through the old code and shows it left vsync 0). That is the only change to what fast loading writes: nothing of
  this is a fix for #723, which was never reproduced. The rest only logs: a writer that set vsync while fast loading
  had it off is counted (`othersFirst=`, ours still put back as before), vsync turned off again within 5 s of our
  putting it back (another mod that saved our 0) is a WARN, counted (`vsyncOffAgain=`) and left as it is, and vsync
  off outside loading screens for 10 s is said once (`FastLoad: vsync is off outside loading screens`) and never
  changed. On the rig (2026-11-30, 0.26.1, a real session, the renderer read from each game's
  memory) the engine's interval was 3 on the host's 144 Hz screen and 2 on the VM's 64 Hz one, it came back after
  every loading screen (coc, two back to back, a coc inside a loading screen, both games loading at once), and the
  multiplier and its target stayed 1 through four VATS in and out: the host's own set-up never showed the speed-up.
  A line every 5 minutes (`RealTime: time: mult= target= useTarget= slowdown= vats= session= fps= vsync= refresh=
  ... multiplierWrites=`) puts both in a player's log. Rig checks: `smoke.sh --only vsync_other_mod` (the rig plays
  another mod: vsync set to 0 just before a loading screen, through the dev `vsync 0` or tools/rig/vsync.ps1 on a
  build without it, and put back while the screen is up; vsync must be the engine's after the load, and each round
  must show the screen opened on the 0 (the build's foundOff count and its log line) or it is an inconclusive FAIL;
  builds up to 0.26.1 fail, their 0 after the load proving the order) and `smoke.sh --only time_speed` (VATS, the
  pause menu over VATS, loading screens and a while of play: the multiplier is what the host's rules make it in VATS
  and 1 otherwise, and vsync the engine's; a game whose vsync was off before the test gets no vsync verdict).
- VATS and the time scale (src/game/VatsTime.h, common/TimeScaleBook.h, src/game/RealTime.cpp; kReportTimeScale 83,
  kTimeScales 138, no protocol number of their own). Each game reports whether its player is in VATS (its menu, or a
  shot playing out) and the global time multiplier it runs at, at once when VATS comes up or goes down or the game
  becomes slowed or not, else when the multiplier moved 0.02, ten times a second at most, again after each welcome, and
  again every 3 s though nothing changed (a report the server's flood cap dropped, an "out of VATS" above all, would
  else hold every game at the group's speed till that player's next change; the same word again changes nothing in the
  table, so nobody is told). The server keeps the table and sends all of it to the others on each change, and to a
  joiner after its welcome (with nobody in it yet), with the host's group VATS speed. Three cases:
  - The default (`bRealTimeVats`, no group speed): VATS slows nothing, as above; the table only says who is in VATS
    (`net status` `vatsTime:`, the log).
  - A game slowed on its own (Jet; or VATS with `bRealTimeVats = false`) keeps it to itself. Friends' stand-ins and
    the NPCs their games run go on at full speed in it, as they really move: every clock the sync runs on is the wall
    clock or the engine's real frame time (EngineClock::FrameSeconds takes BSTimer's realTimeDelta, StateBuffer and
    MirrorClock stamp by the sender's clock and draw by ours), so a slowed sender's states keep their real spacing, a
    slowed drawer still draws them a delay behind the wall clock, the buffer keeps to its 32 states, the delay does
    not grow, and nothing jumps when the multiplier changes back (tests/VatsTimeTests.cpp drives a friend through
    five seconds at 0.04). Their animation is stepped to match (src/game/StandInTime.h, "A puppet's animation runs on
    real time" above): in our slow motion their legs keep to the wall clock, and on a friend's full-speed game the
    slowed one's stand-in and NPCs have their legs slowed to the pace that game runs them at. For that a report, and
    each row of the table, ends with the pace the game's own player keeps in it (protocol 81,
    `TimeScale::playerFactor`: the engine's `VATS::playerMagicTimeSlowdown` over `VATS::magicTimeSlowdown` while a
    slowdown is on, 1 else, 1 in VATS, 100 at most; said again when it moved 0.02, ten times a second at most): Jet
    slows the world and the one who took it by amounts of their own, and the stand-in is that one. The watcher's
    rates (VatsTime::PlayerRate, WorldRate): the row's multiplier (in the group's slow motion the group's speed,
    unless the row is slower still), for the player times the factor; within 2 % of the common rate, in VATS, with a
    multiplier of 0 or with no row, the common rate. A wrong factor can only mis-pace legs, never place anyone.
  - The host's group VATS speed (`bGroupVatsSlowdown`, `fGroupVatsSpeed` 0.3; server `--group-vats SPEED`; off by
    default; at least 0.05, and 1 or more is off): while anyone in the session is in VATS, every game runs at that
    multiplier, the one in VATS included, over real time VATS (RealTimeVats::Clock's group argument; our own VATS
    counts at once, before the server's table says so). With every game at one rate, what keeps to the wall clock is
    slowed as much as all else, so friends and their NPCs look as slow as the rest. A game slower on its own outside
    VATS (Jet below the group's speed) is left so; when it ends, a game it slowed is set back to 1. While VATS is up or
    Jet's slowdown is set (the session ended in VATS, or on a gentle Jet the group slowed), that waits: the game's own
    VATS or Jet keeps the multiplier till it is over (in a session, real time VATS still sets 1 in VATS), and on the
    first frame with VATS closed and no slowdown, a game still under 1 is set to 1 (`RealTime: VATS closed and no
    slowdown left after the group's slow motion`). The group speed is not the game's VATS 0.04, which would all but stop
    the friend's own game while they play it; 0.3 is Jet's. It rides in kTimeScales, not the welcome, so the welcome's
    bytes stay as they were.
  Logged for the rig: `RealTime: reported vats=`, `RealTime: player N is in VATS` / `is out of VATS`, `RealTime: group
  VATS slow motion on at x0.30` / `off`, `RealTime: our game runs slowed on its own`, `RealTime: player N's game runs
  at a pace of its own` / `is back at the pace the other games run at`, and the server's `server: player
  N in VATS` / `out of VATS`. The dev `vatstime [pretend on|off]` shows the table (each row with its player's factor and
  the rates its stand-in and NPCs are stepped at), and `pretend on` counts our player as in VATS for the report and the
  group's slow motion without the game's VATS. `net status` `vatsTime:` ends with `ownPlayer=` (the factor we say) and
  `friendsAtOwnPace=` (friends whose rates differ from the common one).
  The windows that pair a blow with what dealt it run on the world's time, not the wall's (src/game/GameClock.h: a clock
  stepped by BSTimer's delta, the multiplier in it, once a frame on the timer's mark, run on at the frame's rate between
  frames for 250 ms at most, any thread; tests/GameClockTests.cpp): CopyHealth's SHOT_REACH, OURS_GRACE, JUDGE_AFTER
  and EFFECT_WINDOW (CopyWatch stamps hits, shots, reports and friends' blasts with it, and judges drops by it),
  WeaponFire's throw and shot watches (EXPLOSION_WATCH, THREW_LATELY) and its blast log (BlastAt's `when`, which the
  book reads too). At the group's 0.3 a missile's 0.4 s flight took 1.3 s of wall time, outside SHOT_REACH and
  OURS_GRACE, so its drop on a copy was "no hit of ours" and given back, and a frag's 3 s fuse ran 10 s, past the
  throw's 8 s watch. BlastShield keeps the wall clock and its frame count (an explosion deals its blow in its first
  frames once it is set off), as do the logs' rates, the damage send rate (SEND_EVERY) and the explosion scan's pace.
  `timescale` shows `gameClock: rate= behind= steps=`.
- VATS never targets a friend's stand-in (src/game/VatsTargets.cpp, src/game/VatsTargetRules.h; `bVatsSkipsFriends`,
  each player's own, on by default; no protocol). VATS lists, highlights and locks onto the nearest target first, which
  in a group was the stand-in of the friend in front. Every actor VATS can list or keep as a target is first asked of one
  engine function (+B16220, ID 2224729), from four calls in the VATS menu's code: the gather of potential targets from
  the process lists' high actors (+B164B0, within `fVATSMaxEngageDistance`), the check of a target reference the menu's
  other paths ask (its update, its highlights, the projectiles' gather), and the two "anything to target?" checks (the menu
  button, and the refill of an empty list, which plays `UIVATSNoTarget` with none). It already says no for a child, a
  player teammate (Actor flag 0x4000000 at +2D0: why companions are never in VATS), a ghost, the dead, a hidden 3D and a
  Stealth Boy. The four calls go through a hook (checked to call that function where 1.11.240 does, all or none
  patched) that says no for a friend's stand-in (`Puppets::IsPuppet`; a mirrored NPC stays a target) and asks the engine
  for anyone else. Engine data was looked at first and none fits: teammate also puts the stand-in in the player's team
  for the AI, perks and quest conditions; a ghost cannot be hit at all; the `VATSRestrictedTarget` keyword (what shows
  `sVATSFollowerTarget`) keeps the actor in the list, highlighted and nearest first, only refusing the attack; the form
  flag `TESForm::SetVATSTargetOverride` sets is read for destructible objects only. With only friends around VATS does not
  open. Shooting a friend without VATS is as before (friendly fire is the host's `bFriendlyFire`). `net status`:
  `vatsSkip=` on/off/unhooked, `vatsFriendsSkipped=`; the dev `vatstargets` command lists the potential targets.
- VATS never targets a friend's companion either (`bVatsSkipsFriendsCompanions`, each player's own, on by default; no
  protocol). The engine's teammate rule keeps our own companion out of VATS, but a friend's is a teammate in its
  owner's game only: in ours it is a mirrored NPC, and nearest first, Dogmeat at a friend's heel was the first target.
  Whose companion an NPC is, is the server's word (protocol 65, `Companions::FollowsFriend`: what each game's Followers
  aliases hold, Companion and DogmeatCompanion, and a companion a quest keeps, such as Curie at the lab), so every
  companion is covered alike, Dogmeat, Codsworth and Automatron's Ada included. A robot built at a robot workbench is a
  runtime reference of its builder's game that is never shared (Spawns never shares a companion), so a friend's game
  has nothing of it to leave out. The same hook says no for such an NPC unless it is hostile to our player: a few times
  a second the main thread lists the friends' companions and whether each is hostile (`VatsTargets::Frame`), and the
  hook, on whichever thread VATS asks from, reads that list. A stand-in still goes by `bVatsSkipsFriends` alone. Both
  settings are switches on the menu's Settings page and take effect at once. `net status`: `vatsSkipCompanions=`,
  `vatsCompanionsSkipped=`, `vatsFriendsCompanions=`; `vatstargets` marks one "(friend's companion)" and lists the
  hook's list; `vatstargets companions on|off` sets the setting for the run. `vatstargets` reads the VATS menu's own
  targets (VATSMenu+E8's VatsMenuObj: references at +220, the current one by +1230 through the order at +238), not
  the potential target list, which is only the gather's scratch: each update of the open menu copies what the check
  keeps into its own targets and frees the list, so between frames it is always empty.
- Tutorial hints: the game's
  `bShowTutorials:Interface`, which its help messages read each time, is held off in a session
  (Background::Switch) and put back after; its tutorial message boxes are not gated by it.
- Menus still pause: clearing `kPausesGame` as a menu is made (wrapping its `UIMenuEntry::create`) was tried
  and taken out. The UI counts `menuMode` from the flag after the menu has handled its show message
  (0x141a811bc) and again at close (0x141a80a49). Made without it, the Pip-Boy came up with a blank screen
  and would not close, and a container was still counted (`menuMode` 1). What a stopped game does to the
  session is asked of `GameStop::Now` alone (src/game/GameStop.h), the place a menu made to run in real time
  would have to be told apart; meanwhile the NPCs a stopped game runs go to friends near them after 5 s (see
  Shared NPC AI). `menuMode` itself is read in GameStop.cpp only (a test checks the source; `GameStop::MenuMode`
  for logs). What stops the world under a menu is not known yet (`Main::freezeTime` stays false;
  `BSTimer::disableCounter` or a `menuMode` test in the main loop are the candidates): the dev
  `menuclock` command (src/game/MenuClock.cpp) logs the UI's count and freeze frame, the engine's and the UI's
  timers, Main's flags, the game hour and the nearest NPC's movement each frame after a menu opens or closes, and
  tools/menumodescan.ps1 lists the game's functions that load the UI and use its +0x1E0, and the operands into
  the timer, to disassemble.
- Voice (src/game/Voice.cpp): `ISteamUser::StartVoiceRecording`/`GetVoice` (compressed) while the
  push-to-talk key is held, sent unreliably (server budget 16 KB/s per player). Receivers run
  `DecompressVoice` at 24 kHz, scale the samples by distance to the speaker's stand-in (full within
  8 m, silent beyond `fVoiceRange` or in another cell/worldspace) and queue them on one winmm
  `waveOut` device per speaker, with 80 ms of silence first when it was idle.
  `SetInGameVoiceSpeaking` tells Steam's own chat to mute the mic while we record.
- Map (src/game/MapShare.cpp): map markers are persistent references with `ExtraMapMarker`. Its
  `MapMarkerData` isn't in CommonLibF4: a TESFullName (name at +0x08), then a flags byte at +0x10
  (1 = on the map, 2 = can fast travel). We list the markers once, poll their flags every 2 s and
  report new bits. Receivers run `showmap <ref> 1` (the console records the change for the save;
  writing the byte wouldn't). The server keeps the session's markers and sends them with the world
  state (on join and after loading a save). It has no game data, so it can't tell a map marker from another
  reference (each game applies only references that are map markers there); it takes a report only from a game
  that said where it is, of references of plugins in the session's table, and a joiner's new places and flags at
  play's pace (a burst of 64, then one every 4 s, their own and all joiners' together) and at most 2048 new places a
  server run (a quarter of the session's 8192). One the session has costs nothing; the host's game has no budget.
- Friends on the Pip-Boy's maps (src/game/FriendMap.cpp, `FriendMapPlace.h`; `bFriendsOnMap`, `bFriendsOnMapNames`): no
  plugin, no quest, no reference, nothing in a save. Each friend's mark (their compass color and shape, from Compass)
  and name are drawn into the map page's own marker layer from inside the Pip-Boy menu's own update (`AdvanceMovie`,
  hooked in `PipboyMenu`'s vtable: the menu is never looked up). What the page does, read from
  `Interface/Pipboy_MapPage.swf` (in `Fallout4 - Interface.ba2`): under `root.Menu_mc` (PipboyMenu.swf's `PipboyMenu`),
  `CurrentPage` is the map page while the map is up, with `WorldMapHolder_mc` and `LocalMapHolder_mc`; each holder's
  `MarkerHolder_mc` holds its markers, and `markerArray` their data (world `x`/`y`, the `clip`, `shouldClamp` for the
  quest and player-set markers pinned to the edge). A marker goes at `normalizedToMapSpace(n)`, `n` the world spot on the
  map's axes from the corners in `DataObj` (`WorldMapNWCorner`/`NECorner`/`SWCorner`, the world map straight along x and
  y, the local map projected on its own axes), and that a scale and offset per axis from the texture's size less gutters
  the page keeps to itself (by map: the Commonwealth's, Far Harbor's, Nuka-World's; none on the local map). Panning and
  zooming move and scale the whole holder; only the markers' scale changes (`MARKER_SCALE_MIN` to `MAX` by zoom). So
  the axes are worked out as the page does, and the scale and offset fitted (least squares) to up to 24 of the page's
  own markers, each of which must be within 2 px of the fit (a stray one is left out, at most one in four); a local map
  with too few markers is taken at its texture's size, if those there agree. Nothing is drawn on a map that fits
  badly (another mod's map page). Our marks take the smallest of the sampled markers' scale times `fFriendsOnMapScale`
  (1 by default, 0.25 to 3; it was 1.6 up to 0.24.0), so they zoom as the page's do; names are 13 px (15 before). They
  are MovieClips: the page's `ClearMarkers` reads every child of the layer as a MovieClip and
  its `markerId`, and a Shape there would stop it with an error. They are put back on top when the page adds markers,
  and then our own arrow goes back over them: with a friend beside us their mark and name covered it, so which way we
  faced could not be told (a player's report on 0.24.0). The arrow is the page's own child of the layer at our spot
  (placed by the same sums as our marks, from our position or, inside, our interior's way out), within 4 px, a turned
  one before one that is not (`FriendMapPlace::OwnArrow`); its index is kept and checked first, and the whole layer is
  read again only when it no longer holds it (and, when it held none, not again for the same children and spot for a second). When
  the page draws no arrow there, nothing is moved. `friendmap` says, per map, `ownLooked=`, `own=`, `ownTop=`,
  `ownIndex=`, `ownAt=`, `ownNearest=` (the nearest friend's mark from it) and `markScale=`, and `arrowRaises=`. Our marks
  are not in `markerArray` (never selected, no fast travel), and take no mouse. The world map shows our worldspace
  (a worldspace inside another counts as its parent's, whose coordinates it shares); a friend inside is shown at
  their interior's way out, faded: the interiors' doors (persistent references with `ExtraTeleport`, read from the game's
  references when first wanted and again when an unknown interior is asked for; a far door in a cell the game has not
  loaded has no parent cell, so the cell it is saved with names its worldspace) followed through the fewest interiors to
  one leading outside, as the game shows the player there, else the world location marker of the interior's location
  (or of one above it). When we are inside, our own way out says which world map is up (or the worldspace we were last
  outside in). The local map shows friends in our interior, or outside near enough to be on it. Names are TextFields
  in `$MAIN_Font_Bold` with a dark glow. `friendmap` (dev) says what the last update read and fitted.
- Quest completion: `QUEST_DATA::flags` 0x0002. A quest that completes within 10 s of another
  player's stage was completed by them; otherwise `ReportQuestDone` names us to the others.
- Conversations (src/game/Conversations.cpp): dialogue plays in one game only. The talker re-claims
  the NPC every 2 s, so nobody takes it over mid-conversation, and if a friend runs it, their mirror
  is paused so our copy can talk. Lines are read from `HighProcessData::strVoiceSubtitle` (filled
  even with subtitles off; `voiceState` stays 0) while `IsTalking()`. The player's lines, and those of
  NPCs we run or talk to, are reported unless the speaker is in combat. Receivers show
  "Name: line" when their copy of the speaker (or the friend's stand-in) is within 20 m, isn't saying
  it already, and the same line wasn't shown in the last 5 s (at most 3 lines per 3 s).
- Friends' lines as subtitles: a line shown here goes into the game's own subtitle area, the way the game
  shows a nearby NPC's line, through the engine's `SubtitleManager` (its list of who is saying what, from
  which it shows the nearest line of the highest priority each frame, within `fMaxSubtitleDistance`, 1500
  units). Added with `SubtitleManager::AddSubtitle` (Address Library 2249542; the speaker is our copy of the
  NPC or the friend's stand-in, no INFO, normal priority, so the game names the speaker as it does its own),
  taken out with `RemoveSubtitle` (2249543, every line of that speaker; skipped while our copy is saying a
  line of its own, whose end takes them all out). It stays up as long as the recording lasts
  (src/game/SubtitleTime.h: the .fuz's XWMA packet table, `dpds`, or a .wav's data size and byte rate, read
  through `BSResource`; plus 0.5 s, at least 2.5 s, at most 30 s), or for a line with no recording as long as
  it takes to read (1.5 s + 50 ms a character, 2.5 to 12 s); whether we play the recording or not. The game's
  rules for the subtitle area, read from its code: out of a conversation a line is added and shown only with
  `bGeneralSubtitles` on; in one, only the conversation's own lines (the player's and their speaker's), with
  `bDialogueSubtitles`. So with General Subtitles off, or while the player is in a conversation
  (`MenuTopicManager::menuOpen`), a friend's line is the "Name: line" HUD notice as before. A line the engine
  no longer lists 200 ms after it was added (its speaker's own line ended and took it out) becomes that
  notice too.
- Spoken lines (0.8.7, `bSpokenLines`, on): a line goes with the recording it is (`Line.info`, the
  INFO; `Line.response`, the response number its voice file is named with; `Line.voiceType`, the
  NPC's voice type, or the default object `kPlayerVoiceMale`/`kPlayerVoiceFemale` for a player). The
  reporter takes them from the dialogue item on the speaker's process (`HighProcessData::greetTopic`)
  while its current response's text is the subtitle, or else from the last greeting's response with
  that text; a line it can't place goes as text only. The hearer builds
  `Sound\Voice\<plugin>\<voice type editor ID>\<INFO id>_<response>.fuz` (src/game/VoicePath.h; the
  info's own plugin, its id with the load-order byte 00; a shared info's (`dataInfo`) file when the
  info has none), checks the game has it (`BSResource::GetOrCreateStream`) and plays it with
  `BSAudioManager::GetSoundHandleByFile` as a 3D sound (flag 0x10, the `kDialogueOutputModel3D`
  output model) that follows the speaker's 3D: the same range and same-space test as the text, in a
  conversation or a scene or not. The flag and the extension are the engine's own: its actor voice
  calls (Address Library 2229972 and 2229973, 1.11.240) play `sound\` + the response's file through the
  same `GetSoundHandleByFile` with usage flags 0x10 (0x80 with priority 128, 0x4000 in one case), and the
  audio manager's file source skips a .fuz's `FUZE` header and lip data itself. What the engine has and a
  plain sound does not is an end: it sets the speaker's voice timer from the recording's length
  (`GetDuration`), and the line ends with it. So each friend's line's sound has a hard end
  (src/game/LineSounds.h): the recording's length plus 1 s, at least 2.5 s and at most 240 s (the game's
  longest recordings are Magnolia's songs, to 214 s; companions have lines of 35-38 s), or 15 s when the
  length can't be read. The length is read from the start of the file that plays (the .fuz, or the .wav
  or .xwm the audio manager took instead): its lip sync and the RIFF chunks before the audio
  (`SubtitleTime::HeaderBytes`), not the recording. At most 4 play at once (a fifth line
  ends the oldest); a speaker's next line ends the one before. Before this, a sound that did not end by
  itself was only ended by that speaker's next line, and one that the audio manager stopped calling
  playing was forgotten with no way to end it: a player heard a loud engine-like noise that grew with
  every friend's line. A sound still playing at its hard end, or crowded out, is logged (at most one line
  in 30 s, with how many went unlogged: "Conversations: the sound of a line from player N ... ended") and
  counted in net status
  (`sounds=`, `cutLong=`, `cutCrowded=`). Nothing goes through the dialogue system (no Say, topic, scene,
  conversation or lip sync), so nobody can be held in one. Until 0.8.6 an NPC's line was the console's
  `Say <topic>` on our copy (off by default from 0.8.6-rc4: it could leave the player held in
  dialogue); the player's own lines were never voiced.

## The multiplayer menu (src/game/UiPages.cpp, UiPanel.cpp, UiMainMenuEntry.cpp, ui/)

`UiPages.cpp` builds every page from the session's state and hands it to `Show(body, buttons)`, which draws it in our Flash
menu (F4MPMenu, compiled from `ui/`) when that is open, or in the game's message box. See docs/UI.md and docs/MENU.md.


A joiner's address is never logged or shown whole: `UiAddressEntry::Masked` for the status line, the HUD and the recent list,
`Config::ShownValue` for the settings log line, and `Session::Describe` prints `own`, `steam` or `udp` in place of it. A connection
that ends before the welcome carries a `ClientConnection::Failure` (name not found, no answer within 8 seconds), which the menu
turns into one line of help. The name lookup runs on a thread of its own so leaving or joining elsewhere never waits for it.
The recent addresses are in `F4Multiplayer_recent.txt` beside the ini.
## The settings file (src/Config.cpp, src/ConfigRead.h, common/IniFile.h, dist/F4Multiplayer.ini)

`Data\F4SE\Plugins\F4Multiplayer.ini` is the player's file, and the zip does not hold it: shipped (0.21.0 and
earlier), a mod manager or an extract over `Data` replaced the player's settings with the defaults on every update.
`dist/F4Multiplayer.ini` is compiled into the plugin instead (xmake.lua, `utils.bin2c` makes `F4Multiplayer.ini.h`).
`Config::Load` writes the file from it, byte for byte, when there is none (a new install; the F1 menu's *Host a
session* writes `bHost` into it from then on), and when there is one appends the keys it lacks (`IniFile::AddMissing`:
each at its default, with the comment lines above it in the defaults, the block above a run of keys serving every key
of the run, under one note line, in the file's own line ending), leaving every value, comment and key the file has as
it is, an older version's keys included. A key commented out in the file is a key it lacks, so it comes back at its
default below.

Who writes the file, and how. Start-up only appends: `IniFile::LoadOrCreate` opens the player's file for append and
never rewrites a byte it has, so a write that stops half way can't cost a setting the file had. The in-game menu's
save does rewrite it (`Config::Write`, a switch on the F1 menu's *Settings* page or *Host a session*;
`IniFile::SaveValue`): it reads the whole file, changes the value on every line of the one key (`IniFile::SetValue`;
the reader takes the last line of a key, so changing only the first would not hold in a file that has the key twice),
adds the key at the end when the file lacks it, and writes the file back with every other line, comment and the order
as the player had them.

The save never writes what it did not read. `IniFile::ReadText` tells a file that is not there from one that is there
and can't be read at that moment (an editor, an antivirus scan or a cloud sync holds it; something else has its name)
or that could only be read in part (a locked range ends the read early, which looks like a shorter file: the size is
checked against what was read). Taken for an empty file, either would be written back as the one changed line, or as
the part, over every setting the player had. So a file that is there and was not read whole is not written to: one log
line says so, the switch holds in memory until the game closes, and the file is as it was. Start-up goes by the same
read (the defaults are the settings for that run and nothing is appended; appending after a read in part would add the
keys past the part again, at their defaults, below the player's). Only a file that is truly not there is made by the
save, as a new install's with the value.

The file is written whole by way of a file beside it (`IniFile::WriteWhole`: `F4Multiplayer.ini.tmp`, then a rename
over the settings file), so a game that crashes or a PC that loses power during the write leaves the old file or the
new one, never half of one. **No path of a save leaves the file shorter than it was:**

- The temporary file's write comes up short (a full disk, a failing one): the temporary file is removed, the settings
  file is not touched, the save fails and the log says so. Writing in place after that would fail the same way, part
  way through the player's file.
- Nothing at all is written to a file that can't be opened for writing (read-only, or held by another program).
- Three cases write in place: a file that is a hard or symbolic link (a mod manager that deploys by links: a new file
  under the name would cut the link and the manager's copy would keep the old settings), a folder that takes no
  temporary file, and a whole temporary file that can't be renamed over the settings file (another program has the
  file open in a way that shares reading and writing but not replacing; the temporary file is removed). In place
  never empties the file first (`IniFile::WriteOver`): the new bytes go over the old ones from the start, and the file
  is cut to the new length only once they are all in, so a write that stops part way leaves the new text as far as it
  got and the old from there on, every line still there.

A temporary file an earlier save left is written over and is never read as settings.

What start-up does with a file it can't simply extend:

- A file or folder that can't be written (read-only, or a folder the game may not write to): nothing is changed, the
  settings the file lacks stay at their built-in defaults in memory, and one log line names them. With no file and no
  way to write one, every setting is at its default. A file that can't be read, or only in part, is left alone too
  (above).
- A key whose line in the defaults does not mean what leaving the key out means is appended in the form that does
  (`Config::WHEN_ABSENT`). A file without `sPlayerName` uses the Steam name, so an update appends `sPlayerName =`
  (empty: the Steam name too); only a new install gets `sPlayerName = character`. The test runs every key of the
  defaults through the reader (`Config::Read`, src/ConfigRead.h, the game-free reading `Config::Load` runs) and fails
  for a key that is appended in a form that reads unlike the missing key, or that is on the list without need.
- A cut-off last line (an append that stopped half way: no line break ends it) whose value can't be a whole one, the
  beginning of the yes/no value that would be appended (`tr`) or nothing at all for a key that is not text, counts
  as a key the file lacks: the next start appends it again, whole, and the last line of a key is the one read. The
  half line stays where it is. The beginning of a number or a name (`iPort = 77`) is not told from the player's own
  value and is left; an empty `s...` key is the player's too. A yes/no key with nothing after its `=` may as well be
  the player's own line, which reads as no: `key = false` is what is appended for it, whatever its default, so the
  repair never turns on what read as off.
- A file saved as UTF-16 (a byte order mark, or one of its first two bytes zero): UTF-8 lines appended to it would
  make it neither, and the reader takes none of it. It is left as it is, by start-up and by the menu's save, the
  defaults are the settings and the log says to save it as UTF-8.

The tests (tests/IniFileTests.cpp, tests/ConfigReadTests.cpp) hold the merge to that, run the start-up step on real
files in a temporary folder (none, an older one, a complete one, a read-only one, one that can't be read, a cut-off
one, a UTF-16 one), run the menu's save on them too (one line changed and every other byte kept, no file by the name,
a folder by the name, a hard link, a symbolic link, a write that comes up short through the temporary file and in
place, and on Windows a file another program holds open against reading and one with a locked range, both left byte
for byte, and one held so that the rename fails, written in place whole), and hold `dist/F4Multiplayer.ini` to one line per key, each of them read by
`Config::Read`.

The same holds for every file of the player's that is read and then written back: **what could not be read is not
replaced.** The player id (src/net/IdentityFile.h: a file that is there and can't be read is tried once more a quarter
of a second later, for a sync tool or a virus scan that holds it for a moment; if it still can't be read it keeps the
identity it holds, and that run of the game goes by one of its own; written over, the new one would be the player's for good and every
host's session would take them for a stranger) and the host's ban list (`BanList::Load` remembers a file it could not
read, and `Save` then leaves it alone: a ban made in that run holds until the server stops, and the log says so) go
by `IniFile::ReadText` too, each with tests on a file that can't be read. A session file was already kept this way
(`SessionFile::Recover` waits a second for a program that holds it, sets a file it can't read aside as `.corrupt` and
carries on from the backup). The player's own language file is only ever read.

The rule this follows, for every file: **the package holds nothing a player changes, and a player's files are nowhere
an update writes.** A zip is extracted over `Data` or swapped whole by a mod manager, so whatever it holds replaces
what was there. What the zip holds (the DLL, `lang\*.txt`, `about.txt`, `release-notes.md`, the menu movie, INSTALL.md,
the license, and on GitHub the server) is the mod's and is replaced on purpose; tools/package.ps1 refuses a package
with an `F4Multiplayer.ini` in it. What is the player's: the settings file (above, written by the plugin, the only file
of theirs under `Data`); their own texts for a language (`F4Multiplayer_lang_<code>.txt`, below); and the files the
plugin keeps for them, all in `Documents\My Games\Fallout4\F4SE` (`Identity::DataFolder`): the player id, each
character's session file, the ban list, the logs and the crash and hang reports. The dedicated server keeps a session
or a ban list only where `--session-file` and `--ban-file` say. One case is out of reach: updating from 0.21.0 or
earlier with a mod manager, the manager removes the ini that came in the old zip together with the old version
(INSTALL.md says to copy it first).

## Text and languages (src/Text.h, src/TextEnglish.h, dist/lang)

Everything a player reads that the plugin wrote (HUD notices, the F1 menu's pages and buttons, the server's refusals
as the joining game shows them) is a key with a text, not a literal in the code: `Text::Get(key)`, or
`Text::Format(key, { { "player", name }, { "n", 3 } })` for a text with `{named}` placeholders. A placeholder the
arguments lack stays in the text as written, so a mistake in a translation shows where it is read. The English texts
are compiled in (`TextEnglish.h`) and are the fallback for every key a language file lacks; `Text::Load` (at startup,
after `Config::Load`) picks the language (`sLanguage` in `F4Multiplayer.ini`, else the game's own `sLanguage`, read
from `Fallout4_Default.ini`, `Fallout4.ini` and `Fallout4Custom.ini` in that order, else English) and reads
`Data\F4SE\Plugins\F4Multiplayer\lang\<code>.txt` (`key = text` lines, UTF-8, `#` comments, `\n` a line break).
`Text::CodeFor` maps what the game calls its languages (`ptbr`, `cn` = Simplified, `zhhant`/`tchinese` = Traditional,
`esmx` = Latin American Spanish, its own file `es-mx`) to the file codes; Ukrainian, which the game lacks, is `uk`, and
the ini's `ua` or `ukrainian` picks it too. The files ship from `dist/lang` (tools/package.ps1, tools/deploy.ps1), so
each update replaces them: a player's own texts for a language (a correction, or a language the mod lacks) are read
from `F4Multiplayer_lang_<code>.txt` beside the log (`Text::OwnFileName`) and go over the mod's file key by key
(`Text::Overlay`), where no update or mod manager writes. The
tests (tests/TextTests.cpp) hold every English key to the literal the code showed before, every language file to the
mod's keys and each text's placeholders and to no text left as the English (key names and a few words like "Ping"
apart), `en.txt` to the built-in table, and the code to no bare English literal in a `Hud::Notify`, a page of any
`Ui*` file, a name the game shows over an actor or item (`SetOverrideName`), the HUD's own message or Steam's status
line; any literal named like a key of the table ("compass.pink_diamond", a key handed on before it is looked up) must
be one. The log, the dev channel's replies and the dedicated server stay English: they are
for people debugging, and a notice's log line is written from the English text (`Text::FormatEnglish`). The
server sends its refusals in English on the wire (any server version, and a dedicated one, sends the same text);
`Text::Reject` shows the ones this client knows in the player's language, sentence by sentence for the load order
refusal, and anything else as it came. Arabic is not shipped (the reviewed file waits in a pull request): the game ships no Arabic font and its Scaleform text
fields do not shape right-to-left text. A translation's first header line says what it is: a first machine translation
(most of them), or one reviewed against the game's own terminology in that language, with the date (German, Polish, Brazilian Portuguese; Ukrainian is a player's translation, reviewed the same way).

### Player names (src/net/NameChoice.h)

The name in the Hello comes from `NameChoice::Choose(sPlayerName, character, steam)`: a name in the ini is used as
written; `character` (the default in the shipped ini) is the player character's display name
(`PlayerCharacter::GetDisplayFullName`), else the Steam name, else "Vault Dweller"; an empty value (older ini files)
is the Steam name. The server keeps every letter and digit of every script (`common/Name.h`, `Name::Shown`: the
name is validated as UTF-8 byte by byte, what isn't UTF-8 is dropped, so are control characters, line separators,
the bidi overrides and other invisible characters, and `<` and `>` since the HUD's text fields read HTML; at most
`Name::MAX_CHARACTERS` = 32 characters, counted in code points, so a Cyrillic name keeps as many letters as a Latin
one; `Protocol::MAX_NAME_LENGTH` is 128 bytes on the wire, four per character; a name nothing is left of is
"Player N"). The client cleans the names it hears the same way before they reach the HUD, and its own the same way
before it sends it. The name is read when the Hello is sent, and looked at again once a second while in the session
and in the world (with the character check; not at the main menu, where the character's name may be gone): a hosting game
says hello again after every character change (hosting restarts and the game connects to its own server anew), a
joining game that loads another character leaves and its next join reads the new name, and a joining game that
connected before a new character was named in the opening (the character is named in the opening, after the
connect) said hello under the Steam name and sends `kRename` once the character's name differs from what it sent
(protocol 34). The server cleans it as a hello's name, keeps it for later joiners' welcomes, tells the others
(`kRenamed`, not the sender; two a second per player at most, on top of the event budget: one that comes sooner waits
on the player as `pendingName` and a newer one takes its place, so the last name a game sent is the one that stays
even when the network brings two together; the same name again goes nowhere) and logs "player N renamed", never the name. The hearers change the stand-in's name tag and the player
list's entry and show "{old} is now {new}".

Encoding: a name is UTF-8 all the way. Steam's persona name is UTF-8 (the Steamworks API speaks nothing else), the
game's strings are UTF-8 (its .STRINGS files and Scaleform's text, so the character name typed in the opening is
UTF-8 in `GetDisplayFullName`), `Protocol::Reader::Str` drops only bytes below 0x20 (every byte of a multi-byte
character is 0x80 or more), `Text::Format` copies bytes, and `ShowHUDMessage` and `ExtraDataList::SetOverrideName`
take a UTF-8 `const char*` into Scaleform; no step narrows to ASCII or to the Windows code page. What the HUD can
draw is another matter: the game's text fields use the fonts embedded in `Interface/fonts_<language>.swf` through
`Interface/fontconfig.txt`. Checked live on 2026-10-18 (two English games, names from `sPlayerName`): the
stand-in's name tag in an English game draws a Cyrillic name in full (in the font's capitals: "Нейт Волков" shows
as НЕЙТ ВОЛКОВ), and a CJK name as one box per character (内特·山本 as two boxes, the middle dot, two boxes); a
Chinese or Japanese game's own font should draw it. Emoji are in no game font. A player who wants CJK in an English
game can map a font with its glyphs in `fontconfig.txt` (a font mod).

## Settlement power (src/game/WorkshopPower.h, WorkshopSync.cpp)

A friend's piece in our game is a copy (`WorkshopSync`): a plain reference of the same object, deleted when
the session ends or its builder scraps it. Two things follow for power.

**No saved grid may name a copy.** A settlement's power grids (`Workshop::ExtraData::powerGrid`, saved with the
workbench) name their pieces by form ID. Workshop mode used to offer Attach Wire on a copy, and wiring our light
to a friend's generator put the copy on our grid, gave it power links and linked it to our workbench. Deleting
the copy left the grid naming a deleted reference, whose ID the game later hands to something else: the
classic corrupt-grid save. Three layers, outermost first:

1. *Out of reach.* Every copy, made or adopted from a save, gets the default object
   `WorkshopBlockInteractionKeyword`'s keyword (`TESObjectREFR::AddKeyword`, saved with it). Workshop mode's pick
   test skips a reference with it, so a copy can't be wired, stored, scrapped or moved (which also ends the free
   components from scrapping a friend's piece).
2. *Taken off.* An audit (`WorkshopPower::Audit`) looks for copies tied into our power: named by a grid of a
   workbench we have seen, with power links (`ExtraPowerLinks`), or linked to a workbench as a workshop item. It
   runs every 2 s in a session and before every save (`kPreSaveGame`, on the main thread before the game writes
   anything). One it finds is taken off through the game's own scrap path: `Workshop::ExtraData::RemoveItem`
   (the grid), `SplineUtils::DisconnectSpline` on each wire strung to it (our wires go with it, reported
   scrapped so the friend's copy of the wire goes too), and its workbench link cleared.
3. *Never deleted while tied in.* Every copy's removal goes through `WorkshopPower::Remove`: taken off first if
   it is tied in, and if the game still ties it in after that, it is switched off and kept, never deleted, so
   the grid's ID still names it and nothing else. Copies waiting in the graveyard count as copies for the
   audit.
4. *Buried, not just deleted.* A reference of ours that goes (a copy, a wire we strung, a piece of ours the host took
   over or never built) is switched off, marked deleted and has its record of changes dropped (`Bury`,
   `WorkshopApply::DropsRecord`, `SaveGuard::ExcludeOurs`). The engine's own delete (`TESObjectREFR::SetDelete`) drops a
   created reference's record only while it has not been written out to the cell's buffer (`BGSSaveLoadGame::RemoveChanges`
   skips a record with a buffer); one written out already, by a persistence demotion or an earlier unload of the cell, is
   left as it is, the cell's unload does not write it again, and the cell's next load makes the piece again from it: alive,
   unblocked, unlinked, under the same id. That is how a friend's deleted generator copy came back as a plain generator after
   a trip to Red Rocket and back (and piled up, one per scrap, in their save). `ClearChanges` frees a record buffered or not.
   Only for references made at runtime: a piece of the world a friend scrapped is switched off here, a change the save keeps.
   And only while not persistent: the engine's delete of a persistent created reference leaves it a record with the deleted
   flag (the load frees it, the save writes it deleted, its id stays taken), and with that dropped the next change the engine
   takes on it would make a fresh record without the flag; a persistent one keeps the engine's own record. A buried actor's
   runtime base (a templated turret's, that one actor's alone) loses its record with the actor's (`WorkshopApply::
   DropsBaseRecord`), as `SaveGuard::HandToLoad` does for a stand-in's face copy: an actor with no record stays in memory
   through a load, a created base with a record is freed by it, and the actor reads its base as it is freed some frames
   later; the load after that crashed. With neither record the load leaves both in memory, nobody's. A buried reference's id
   is handed out again once its form is gone, so whatever names it goes first: a wire of ours untied from a copy comes off
   the grids, the budget and the workbench (`Unbuild`) before it is buried, as a pending piece does. `wspower` counts them
   (`buried`, `buriedNoRecord`, `recordsKept`, `buriedPersistent`, `basesDropped`); a record the engine kept all the same is
   a WARN; `wsinfo` shows `persistent=` and `record=`.

**Our own pieces are never taken for copies.** A copy an earlier session left in the save (a crash) is adopted at
its builder's piece's spot (`FindExisting`): the same object, made at runtime, within 4 units. Two saves that share
a past (one save, played on by both) hold the same built pieces at the same spots, and the old guard (the
workshop's own extra data, which only a workbench carries) let our own pass: adopted, it was blocked from workshop
mode, unlinked from our workbench by the audit (its settler's job with it) and deleted when the session ended. A
piece linked to a workbench as its workshop item is ours and is never adopted; a friend's report of the same object
at its spot makes no copy over it (`OursAt`, `oursThere=`), and their scrap of theirs leaves ours standing. The host's game
reports what its player built before the session (`BuiltWalk`); a guest's does too only when the host sets
`bShareGuestBuilds` (a session rule, sent with the welcome; off by default, since each player keeps their own save and a
guest's solo settlement would land on top of the host's). Building done in the session is shared either way. Then a third
player can get the same piece from two friends: the second report finds the first's copy at the spot and makes none
(`WorkshopApply::TwinOf`, `twinned=`). A twin is another player's copy (one of the reporter's own is another piece of
theirs) of the same object standing just so, turned the same way (two of one object crossed at one origin are two pieces).
The report is kept with the key of the copy that stands for it (`twins=`): if that friend scraps or moves theirs, the other
friend's piece still stands in their game, and is placed then (`untwinned=`). A third player on a build before this check
still gets such a piece twice.
Friends' copies stay out of workshop mode's reach by design (above), so a friend's crop or post can't be a job for
our settlers; each player assigns jobs at their own pieces.

**A friend's crafting station reads our settlement's junk** (`CraftingWorkshop.h`). A workbench menu (chemistry,
cooking, armor, weapons) gathers what its recipes may use from the settlement the station is linked to as a workshop
item (`Workshop::GetWorkshop`: the workbench's own inventory and those its supply lines reach); with no link, only the
station's and the player's own things count. A copy is never linked (above), so crafting at a station a friend built read
only our player's inventory (a 0.10.1 report: at the host's stations only the host's own components counted). The
gather's one call to `Workshop::GetWorkshop` is patched (`WorkshopSync::InstallCrafting`, its bytes checked first): the
engine's answer stands, and a station with none that is our copy of a friend's piece reads the workbench its report
named, when that is a workbench here (each copy is noted with it as it is kept). Nothing is linked or saved. `wsstatus`
counts `craftingAtCopies=` and `craftingUnbenched=`, and the first 20 of each are logged.

**A piece its builder's world lost goes for everyone, and comes back if it has it again** (`WorkshopAudit.h`,
`WorkshopStore::BuiltBy`, `Gone` and `Tag`). The server keeps each built piece under its builder and their reference ID,
and only that builder's scrap takes it out; a game reports no scrap of a piece it lacks, and none of a copy of a
friend's. So a builder who loaded a save from before they built something (the host reloading an older save) left it in
every friend's game, sent again at every join, and nobody could scrap it (the test rig's session held six chairs that
way for days). Now the server sends each player what it keeps as their own building in the world their game plays
(`kOwnWorkshopItems`: pieces made at runtime, never the world's pieces they moved or scrapped), and their game looks for
each one (`ownLooking=` `ownFound=` `ownGone=` `ownLostLooking=` `ownBack=` in `wsstatus`). What it lacks it reports
(`kReportWorkshopGone`); the server takes those out, if what it keeps is still that object (one built since under the
same reference ID stays), off the builder's share, and tells the others to scrap their copies. Nothing else is
touched: only a builder's own game can say, so an offline player's pieces stay, and a report from one player names only
their own (the server sets its player id).

*Whose world.* The player id is the PC's (`Hello::identity`), not the character's: a friend who built with one character
and joined with another (a new game, an alt on a dedicated server) would have been asked about the first's pieces in a
world that has none of them, and every one would have gone for everyone (the rig VM's four chairs were probably that).
So each built piece keeps the character whose world built it (`WorkshopItem::character`, the server's alone, never on
the wire: the builder's `DropRecord::character` when the report came). The list goes only once the player's record after
their welcome or load has said whose world it is (the record comes after both; a world request that isn't a gap marks
the world unknown until it does), holds only that world's pieces, and a gone report is taken only for that world's.
What a player reports before their record is tagged when it comes (`Player::untagged`); a piece whose character isn't
known (an older build's, a layout 41 file's) is never asked about. So a report of the world before a load must reach the
server before the load's request for the world: the game's reports wait in a paced line (`SendPacer`, 200 a second), and
one still waiting at a load (a piece built a moment before, a blueprint) went after the request, was tagged with the
loaded world's character, looked for there, and removed for everyone (up to 0.12.0). Loading another character's save
leaves the session, which empties the line, but a world under another key the session keeps: a new game, a main-menu
`coc` world, or the same character's save from before keys (`CharacterBinding::World`). Now a load fences the line (`SendPacer::Queue::Fence`, the first
thing `WorkshopSync::OnGameLoaded` does) and the request goes behind what was fenced (`TakeFromWorldBefore`): as many as
the pacer lets go then, the rest dropped (`dropped=`, logged): for a friend the piece is missing rather than gone for
everyone, and the builder's walk, where it runs, finds it again. Only when the world changed: a load of the world the
server last heard of (`CharacterBinding::World::SameAsTold`: a death reload, a quickload, the commonest) lifts the fence
(`Unfence`) and the line goes on at its pace, since after the request its reports are tagged with that same world. Holding
the request until the line drains instead would lose nothing, but it would move the record and the rest of what follows a
load behind the backlog too.

*Reversible.* A piece reported gone is not forgotten: it is kept as lost (`WorkshopOp::kLost`, at most
`WorkshopStore::MAX_LOST`, the longest lost going first), saved with the session, and sent in the list marked lost. A lost
piece the builder's game finds standing (a later save loaded, a cell that wasn't loaded after all) it reports placed
again, and the server keeps it as built and relays it: it is back for everyone ("has ... again" in the server log).

*Sure it is gone.* "Not in our world" must mean gone, not unloaded: a built piece that isn't persistent is in memory only
while the cell it was built in is loaded, and one moved since keeps that cell (above, "keeps its parent cell"). A
reference with its ID that is something else (another object, deleted, one of our copies) is gone once a second look
says so too; a piece with no reference is gone only after three looks over 10 s while the 3x3 cells around its spot (a
wire's: around each end) have each been attached for 10 s (`CellAges`, kept from the cells the walk sees attach) and
the player stands in its workbench's build area. One in another worldspace, towns away, or of a workbench we lack (left
out of the list by FormTranslate) waits. The audit's time is that of frames in a settled world (the player in a cell,
no loading screen or load, no menu stopping the game, not the opening), not the wall clock, and nothing is looked at
otherwise. The list is forgotten at the next load, which brings it again. Rejected: the builder's full list replacing
its entries after a load. No game has its full list: what it built before the session is found as cells attach, and
only by the host (or a guest under `bShareGuestBuilds`), and the power snapshot (`Reporter::SendAll`) names powered
pieces only. Known gaps: a piece moved more than a cell from where it was built, in a build area wider than the loaded
grid, can still be taken for gone while its own cell isn't loaded; it comes back once that cell loads and the game sees
it standing.

*Two characters of one PC (0.19.0).* They share a player id and number their pieces alike (each world gives what it
builds the next free runtime ID), so a piece the second built under an ID a piece of the first's had took its place in
the store: the first's was gone for every joiner, and every game moved its copy of the first's to where the second's
stood. That is a friend who joins with two characters, any two characters on a dedicated server, or one character whose
world key changed (a new game, a save from before keys); a hosting game's session file is its character's own. Such a
piece is now kept and told apart (`WorkshopStore`): when a placed piece's ID is held, built or lost, by a piece of
another known character of that player, the server gives the reporting character a builder id (`BUILDER_BASE`, a number
per player, the player's id: no player ever has one) and keeps and relays the piece as built by it. Only that piece:
everything else the character builds stays under the player's id, so nothing changes for a PC with one character or for
pieces kept before. Later reports of it (a move, a scrap, a gone report, its power, damage and resources entries, which
the server splits off into a message of that builder's) resolve to the builder id while the piece is kept
(`BuilderOf`); the own-pieces list names it to its game as the player's, by the ID its world knows; a scrap from one
character's world never takes out another's piece. The other games need nothing new: a builder id is to them a builder
who isn't in the session, whose copies they keep as anyone's who left. No protocol or file layout change: the kept item
carries the builder id as its player and its character as before, and `Restore` rebuilds whose each builder id is from
those. Chosen over a character field on every workshop message with every game's copies keyed by it: the same result
for the others, at the price of a protocol change and a rewrite of every key in `WorkshopSync`, the power, damage and
resource mirrors. Limits: a report before the player's record said whose world it is (character 0), and one over a piece
whose character was never known, still take the place of what is kept; a power, damage or resources entry that arrives
before its piece's first report goes under the player's id and is not applied to the piece kept apart; nobody tells the
others that a builder id "left", so its copies keep the power state last told; the player's own game is still sent
nothing kept as its PC's, the other character's pieces included; and a shared-workshop answer names the host's piece by
the host's own id, so a host's piece that had to be kept apart (one character, two world keys) is not adopted as the
asker's twin.

**A friend's piece waits for its own cell.** Both searches walk only the attached cells
(`TES::ForEachReferenceInRange`), while a workbench, a persistent reference, is in memory from anywhere in its
worldspace. So a report is placed only once the exterior cell its piece stands in is attached (`SpotAttached`);
until then it waits under that cell. Placed earlier (as older versions did), from a town away, the copy went over the save's
copy (after a load away from the settlement, which forgets the copies' handles) or over a piece of ours, unseen:
two at one spot, flickering. Copies left doubled that way go when their piece is placed again (`LeftoverAt`,
`leftovers=`). Only a copy some session kept counts (it has the block keyword), never a loose reference of the same
object.

Rejected: stripping copies' links before every save and putting them back after. A save happens at any moment
(autosaves, quicksaves, the game's own on sleep and fast travel); a put-back would re-run grid code mid-session,
fire the game's power events into scripts, and would need wires that were never ours. Blocking the wire in the
first place keeps every grid our game builds made of our own pieces.

**Each builder's game says what is powered.** Cross-player wiring is not done: each player wires their own
pieces, and both games show the result.

- The builder's game tracks its own pieces with power (runtime-made workshop items of its workbenches,
  `PowerUtils::ItemIsPowerReceiver`, `ItemIsPowerConnection` or `ItemGeneratesPower`; no wires, turrets or
  copies), polls `Workshop::IsPowered` every 500 ms and sends what changed (`kReportWorkshopPower`, 255 entries a
  packet). It sends all of them when someone joins, after a load, and every 30 s (a late or lost packet heals).
- The server relays it as the sender's (`kWorkshopPower`, the event budget, sender stamped) and keeps nothing.
- A friend's game keeps what each builder says per (builder, piece) and shows it on the copy, as the game's own
  powering does: the graph event (`Powered` / `Unpowered`: a lamp's glow, a fan turning, a machine running) and, for
  a light (LIGH), its light switched (`TESObjectLIGH::SwitchLight`, which returns at once for any other form in
  1.11.240). Only two of the base game's light recipes are LIGH (the light bulb, the industrial light); the others
  (the construction light, the light box, the high-tech lights, the strobe, the fan light, the mirror ball) are
  activators lit by their graph alone (the generic workshop graphs). The game loads a copy's graph after its 3D, on
  its own, drops an event sent before then, and, once loaded, shows only its own powered workshop items as powered
  (a graph load's init, +529120): a copy's new graph starts unpowered. So a copy whose model names a graph (the
  NIF's `BGED`) isn't drawn until the graph is loaded (`WorkshopPower::Drawing`; waited for, no try spent), and a
  graph made anew counts as the copy drawn anew. Shown again whenever the copy is drawn anew (its cell loaded again,
  the copy made again, its graph made again), tried 8 times if the game doesn't take it (a loaded graph that refuses
  the event), and shown once more when that drawing has lasted 2 s, counted with the redraws (6 a minute). Through
  0.11.0 the show counted as done whenever the copy had a 3D, so a light already powered as its copy appeared (built
  in a lit camp, wired at once, a friend coming to a camp already lit) was shown before its graph was there and
  stayed dark. `graphWaits=` and `graphRefused=` in `wspower`; the first 32 shows of a session are logged
  ("friend's piece ... shown on: graph took" / "light switched"). Not through the game's own power handler: that
  fires `PowerOnEvent`/`PowerOffEvent`, and the scripts on a copy (a workshop object's, a radio beacon's) would act
  on them as if the piece were ours.
- A conveyor belt (Contraptions Workshop's belts) is neither a graph nor a light: it runs by the engine's conveyor
  on its reference (`BGSConveyorBelt::ConveyorBelt`, one of its init actions, `ExtraInitActions`; a surface velocity
  on the model's belt node), made running with its 3D when the model asks for one (+50A47B) or by a script's
  `ApplyConveyorBelt`. Whether it runs is set only by Papyrus (`ObjectReference.ConveyorBeltOn`, whose native nothing
  else in 1.11.240 calls; the power handler never touches a belt), so by the belt's own script on the power events,
  which a copy never gets: through 0.12.1 a friend's conveyor stayed as its own script left it, stopped while their
  game ran it (a 0.11.1 report). So a show also sets a copy's belt running or stopped as `ConveyorBeltOn` does (its
  native, +259120, no events), a save's hush too, and a belt its own script stopped or started again since our show
  (a copy is never powered for it) counts as a lapse and is shown again (`WorkshopPower::StillShows`, with the
  redraw cap). `beltsSwitched=` in `wspower` (`lightLapses=` counts the belts' lapses too), `belt=running|stopped` in
  `wsinfo`; the log's first shows say "belt set" for one with no graph. Not known without the DLC's files: what the
  belt's script does on its other events; a script that keeps setting it is answered at most 6 times a minute.

**A save never keeps a copy running.** A copy's graph keeps what it was told, and a save writes it: a friend's generator
shown "Powered" came back from the save running, with no session to tell it otherwise, and a copy can't be scrapped (the block
keyword), so its engine ran on in a game with no friend in it (found on the rig, after a Nexus report of a generator sound that
never stops: show a copy on, save, `net leave`, load: the sound is there and nothing stops it; with the copy
shown off before the save, a load is silent). So before every save (`WorkshopSync::BeforeSave`) each copy shown powered is
shown unpowered (`Mirror::Hush`: its lights and its graph), and once the save is over (kPostSaveGame: `AfterSave`, else
`HUSH_LIMIT` later) it is shown as its builder's game says again (a frozen copy too: it keeps what it showed). A copy its builder's game says is unpowered but that runs now (a belt its
own script started, or one whose 3D was made anew, belt running, while its builder was away and nothing showed it) is stopped
for the save too, and stays so (`HushTally::stopped`). `hushed=` in
`wspower`. Each save with a copy kept writes one line saying what the hush touched and what it let be (`WorkshopPower::HushTally`:
shown unpowered, by what the game made of it; kept, powered; still hushed, not shown yet, not drawn here, refused; and the
milliseconds it took), and `wspower` has the last one (`hushLast=<hushed>/<powered>`, `hushMsLast=`, `hushMsMax=`). The two
crash reports from 0.10.1 (a host's fixed place and fast travel; entering Sanctuary) point at this step, the only new save-time
work in 0.10.1, so the line is there for the next report. Read in 1.11.240, the two engine calls it makes are guarded:
`SwitchLight` (+454790) queues its light change by the reference's handle (the task queue's message 0x7A), never a pointer,
and the graph's notify (`BSAnimationGraphManager`, +130EED0) takes the manager's own lock and checks the graph's index
against its count. `wspower hushlog on|off` (dev) logs each copy before the hush touches it, so a crash in the middle of one
names it; the rig's `hush-probe` step (tools/rig/steps.sh) uses it.
A copy the save holds that no session keeps (a *stray*: one a save from before this wrote running, or one nobody
reports any more because its piece is gone from the friend's game, so no report adopts it) would show whatever the save kept,
in a session or out of one. So every `STRAY_SWEEP` (5 s) the loaded cells near the player are looked through
(`WorkshopPower::Strays`, `StrayEngine`) for marked references (the block keyword) made at runtime that are no copy we keep,
no piece of ours, no actor and no drop's copy, with power to show; each is shown unpowered once its 3D has been there a whole
sweep (never one the game is still setting up), and again when it is drawn anew. One a report adopts since is a copy, and the
mirror's. `strays=`, `strayHushed=` in `wspower`.

**The copies a save holds go after its load (src/game/SavedCopies.h).** A save made in a session writes every copy our game keeps
then, as it writes any reference made at run time, and so does a save made after a session whose copies were still waiting for
their cell to load to be deleted (the graveyard, which a load forgets). Loaded alone, those copies stood for good: out of workshop
mode's reach (the block keyword is saved with each), linked to no workbench, nobody's job, and no session to remove them. A player
with Sim Settlements 2 found the copy of the host's city planner's desk in their own game, a desk nobody could use or scrap. The
rule is that a friend's save keeps nothing of the host's settlement, so each save's co-save record `WSCP` (version 1) names the
copies that save may hold: each copy kept and each in the graveyard by its runtime id and base, plus the entries an earlier load
named that weren't found yet (up to 16384). After a load, out of a session, each named id is looked up once a second as its cell
loads: a reference made at run time, of that base, blocked, linked to no workbench and no drop's copy is the copy the save held,
and it goes the way a session's end removes a copy (a container's contents to the player first, off our power, deleted) once its
3D is in (`DeferredDelete::Safe`). An id that names anything else now is left alone and dropped from the list; one whose cell
hasn't loaded (it still has a record of changes, `SaveGuard::HasRecord`) waits, and is carried into the next save's record. In a
session the session's reports find those copies at their spots (`FindExisting`) and, once kept as copies, the session's own end
removes them; nothing is removed while the session's building is still coming in (a report waits in line, or one came less than
10 s ago, the session's start or a load counting as one: `SessionMayClaim`). A copy that no report has claimed after that is a piece
the host scrapped or moved since the save (a friend who loads an older save in the session, or joins with one): the scrapped
lamp's copy, a moved container's old spot. It floated in the friend's game until their session ended (GitHub #591); it goes the way
it would out of a session, once its 3D is in. A save from before this has no record: its copies stay strays until a session adopts them.
`savedCopies=`, `savedRemoved=`, `savedNotOurs=` and the rest in `wspower`. The repro `tools/rig/repro/friend-save-host-leftovers.sh`.

A container is emptied into the player's pockets only when it is a copy of ours: it carries the keyword our copies carry and is no workshop object of the player's own (`WorkshopApply::Rescues`). A thing of the same base that stands at a friend's spot with no such keyword and no link to a workbench (a mod's or the console's own container) is the player's: it is never taken over as a leftover copy, a copy is made beside it, and no session's end deletes it or empties it (rig: `tools/rig/repro/containers-on-leave.sh`; 0.21.2 took it for a copy at the host's next piece on its spot and put its contents into the friend's pockets). A copy of a container someone built first gives up what it shows of the session's loot of that piece (Shared world: Containers players built): that is in the piece, in its builder's world, so only what the player kept in it beyond that comes to their pockets.

Trade-offs:

- A real shared grid (copies as real workshop items of the receiver's workbench, the game computing power on
  both sides) would let a friend's generator light our lamp. It needs copies to be our workshop items, which is
  what made the corruption possible, and two games computing the same grid can disagree (destroyed generators,
  a piece not loaded in one of them). The mirror shows exactly what the owner's game computed.
- Pieces the settlement came with keep each game's own power (only runtime-made pieces have copies).
- A piece whose builder is away shows its last state; nothing powers or unpowers it until they come back.
- Turrets and other actors are not mirrored (their copies are actors in the player's faction, not powered pieces).

Message: `kReportWorkshopPower` 62, `kWorkshopPower` 162: playerId (u32, stamped), a count (u8, at least 1), then
per entry a reference (u32, runtime range only) and its state (u8, 0 or 1). Protocol 46.

Dev: `wsgrid [bench]` (each grid's nodes, links and powered pieces, with any copy or deleted reference it names; for
one workbench, the pieces too), `wspower` (counters), `wspower block on|off` (copies pickable again, to try the
repair), `wspower audit`, `wspower copies` (each copy and whose piece it is), `wspower show <ref> on|off`,
`wswire <from> <to>` (a wire strung as the game strings one, for the rig), `net leave` / `net stophost` (end the
session as a player would), `wsinfo <ref>` (now with `blocked=`, `powerPiece=`, `powered=`, `owner=` (a crop's or
post's assigned settler shows as its owner, the settler's base NPC), and for a copy `builder=`, `theirRef=`, `graph=` (loaded, loading or none), `lit=` (a light's) and
`theirPower=`), and `scriptvars <ref or quest> <Script> <name...>` (a bound script's state and its properties' or variables'
values, read without calling into the VM; a quest's script too, and one that extends the script named where none has that
very name: `scriptvars <crop> WorkshopObjectScript workshopID` is -1 until the
workshop's reset has run, as it does when the player enters the settlement; until then the game says "This resource is
now assigned" yet assigns nobody, so a test that loads straight into a settlement it then owns by console runs
`cqf WorkshopParent ResetWorkshop <bench>` first).

## Shared workshop (src/game/SharedWorkshop.h, WorkshopSync.cpp)

**The ask.** Two players want to build one settlement: a friend's light on the host's generator, a friend's conveyor
feeding the host's sorter. Settlement power (above) mirrors numbers across games; it can't put two players' pieces on one
grid, because there are two engines and two grids. The shared workshop (0.17.0, the host's `bSharedWorkshop`, on by
default; protocol 67, `SessionRules::sharedWorkshop`, a byte after `groupDifficulty`) makes a settlement the host owns one grid run by
one engine: *every piece anyone builds there is built in the host's game and is the host's piece*. A friend sees it as a copy,
exactly as they see any of the host's pieces today, and their workshop actions there are requests the host's game performs.
It composes with what exists: with `bSharedStorage` the components come from and go to the host's bench, the power mirror
lights the friend's copies, the resource mirror counts the host's pieces at the friend's bench, and the host's settlers work
the host's crops.

**Host-owned.** A settlement whose workbench the player's NPC or PlayerFaction owns in the host's game (what
`WorkshopScript.SetOwnedByPlayer` sets; Storage.cpp's `OwnBench`). The host's game decides per request; a friend's game
remembers a workbench refused as "not the host's" and builds there as its own from then on (`SharedWorkshop::Benches`,
cleared when the session ends). The welcome names the host's own game's player id (`Welcome::hostId`, after the session id):
the copies a friend may wire are the host's alone (another friend's copies, or two builders' pieces whose runtime ids happen
to agree, are never asked), and with none (0: a dedicated server) nothing is handed over at all, no round trip, no notice; a
server answer of "no host's game" or "the rule is off" likewise stops the asking for the session. Turrets and robots stay
their builder's own, quietly (not in phase 1).

**A friend's E at the host's workbench (0.20.2).** A friend whose own game doesn't own the settlement couldn't open workshop
mode there at all: the workbench's activation is blocked in their game (`WorkshopScript.OnLoad`: `BlockActivation(!OwnedByPlayer)`),
and its `OnActivate` runs `CheckOwnership`, which shows "You need to clear the enemies from the location" (or the "not allied"
text of a settled place) and starts no workshop. `TESObjectREFR::ActivateRef` (2201147) sends the scripts' activate event
(`TESObjectREFR_Events::SendActivate` 2201555, at +0x42B) before it reads the blocked flag (`IsActivationBlocked` 2201146);
that call is hooked (`WorkshopSync::InstallBenchUse`, its bytes checked first). When our player activates a workbench
whose activation is blocked here, which our game doesn't own (`OwnBench`), while the rule hands builds over and the host's
game names it among the settlements its player owns now (kHostSettlements; never one an answer called not the host's), the
event is kept from the scripts (`SharedWorkshop::OpensHostBench`) and workshop mode is opened at that workbench the next
frame with the engine's own `Workshop::StartWorkshop` (2195134, which reads no owner, keyword or flag). Nothing is claimed:
no ownership, script variable or activation flag of the friend's workbench is set, so their save keeps nothing of the host's
settlement (the maintainer's rule), and the scripts never see the activation (no refusal, and none of `CheckOwnership`'s own
claim of a cleared location). Everything after is the shared workshop's as at any of the host's settlements: the view of the
host's workbench, the host's figures, builds asked of the host. The engine does make its workshop data on the friend's
workbench as workshop mode first opens there (an empty grid list, saved with the bench), as any opening does. A settlement
neither player owns, one the friend's game owns too (activation not blocked: the engine's own path, unchanged), and the rule
off are vanilla's. `wsmode` counts it (`benchUse: hook= keyHook= taken= opened= late= keyOpened=`; `late`: no longer to be opened a frame later,
nothing opened). The workshop key goes the same way: its search (`Workshop::FindNearbyWorkshop` 2194879, the hold
and `StartNearbyWorkshop` after it) asks `IsActivationBlocked` at +0x3E and answers "activation blocked"; that call is hooked
too and answers "not blocked" for the same workbench (`keyOpened=`), so the key starts workshop mode there as E does.

**A build (phase 1).** The friend's workshop mode places the piece as ever (they paid for it, from the shared bench when
storage is shared). Its placed event, under the rule, becomes a numbered request instead of a report
(`kReportWorkshopRequest`, `WorkshopRequest`: the workbench, the object, where and how big), which the server sends to the
host's own game alone (`kWorkshopRequest`, the asker's id on it; against the asker's event budget). The host's game checks it in
order (`SharedWorkshop::Refusal`: the workbench is a workbench of a settlement the host owns, its cell at the spot is loaded,
the object is one workshop mode builds and the spot within the bench's reach), makes the reference where the friend's stands
(`TESDataHandler::CreateReferenceAtLocation`, the scale set), and once its 3D is there (`SharedWorkshop::Ready`; no 3D in
10 s: refused, the reference deleted; nothing of the host's workshop mode holds a finish off, building together is the point)
finishes it with the engine's "new item mode" byte 2661518 set to 0 for the steps and put back after (`NewItemScope`: the
byte is 0 only while a new piece is being placed and 1 otherwise, at idle and after a load too, as `QNewItemMode`'s "byte
== 0" and the rig's reads say; `MakeReferenceStatic` reads it at +0x133 and +0x162 and, with 0, starts the piece's scripts,
sends its loaded event and sets its power's initial state, as for any new piece). A workbench without workshop data (the
engine makes `Workshop::ExtraData` when the workshop is first opened and saves it with the bench; a settlement taken by
console has none) refuses the request as such (`kBenchUnopened`): the friend's piece stays their own, and the host is told
once per bench to open the workshop. Made by us it would be a struct of the engine's we never saw made. Then the finish runs
with the engine's own placement steps, each a plain function with explicit arguments, in the engine's order
(`SharedWorkshop::FINISH_STEPS`, `Finish`; what `Workshop::PlaceCurrentReference` 2195155 does after the ghost is confirmed,
read in 1.11.240): `Workshop::SetIsWorkshopItem(piece, true, bench)` 2194972 (the bench link, the location's special ref);
`Workshop::Budget::AddObject` 2195107; `Workshop::MakeReferenceStatic` 2195055 (the havok body into the cell's world, the 3D
under the cell, `InitScripts`, the loaded event, `PowerUtils::SetInitialState`, a turret's AI); `Workshop::SetFurnitureUsed(piece,
false)` 2195158; `Workshop::CheckSnappedPowerConnections` 2195213 with a `PlacementItemData` of our own (engine memory,
`Set` 2195643 off the 3D's connect points, `Clear` 2195555 after: a conduit or pylon snapped to a powered wall is connected);
`Workshop::ExtraData::AddItem` 2194996 (the wireless radiators); `TerminalUtils::EstablishTerminalLinks` 2195102;
`TESObjectREFR::UpdateDynamicNavmesh(true)` 2201206; `Workshop::CalculatePowerRating` 2194985 and `RecalculateResources` 2194984
on the bench; and `ItemPlacedEvent{bench, piece}` through `Workshop::QSource<ItemPlacedEvent>()` 2195289, so Papyrus registers the
piece (`OnWorkshopObjectPlaced`) and our own sink reports it as the host's piece, which every friend's game places as a copy.
Workshop mode's current-workbench static (4797241) is set to the bench for the steps and put back after (`BenchScope`),
whatever happens in between. Skipped on purpose: the cost and XP (the friend paid), `CheckStackItem` and the moving-stack
commit (moves only). Not called: 2195155 itself, which dereferences the menu tree's first node without a null check (a host that
never opened workshop mode this run has none) and charges whatever recipe the stale tree selects.

**What a friend may ask.** A friend's build costs the host nothing (the friend paid in their own workshop mode, which a
modified game skips), and a scrap or a store takes the host's piece for good, so every request, whatever its op, is held to
what a player at that settlement can ask by hand. The server (`WorkshopPace::Book`, before it sends a request on) keeps a
pace per friend for each kind (builds and wires 60 at once then 4 a second; scraps and stores, and moves, 30 then 2 a
second, each through the engine's confirmation or a grab and drop; repairs and settlers' jobs 20 then 1 a second) and
totals (builds and wires 4000 at one settlement and 20000 in all; scraps and stores 2000 and 8000, each coming back in full
over 8 hours, so a server that runs for days never stops an honest builder for good),
by the identity the friend's game says hello with. Past either it answers `kOverBudget` itself, the host's game never
hears it, and the refusal is logged once a connection as "player N": the friend's build stays their own piece, an edit
leaves the host's piece as it is. The host's game refuses any request whose asker isn't at that settlement
(`SharedWorkshop::AskerNear`: where their game last said they are, in the workbench's cell or worldspace and within 16384
units of it, `PRESENCE_REACH`; `kOutOfReach`, after the settlement's own refusals; logged once per player), builds,
wires, scraps, stores, moves, repairs and settlers' jobs alike, and a build at a settlement whose budget is spent
(`SharedWorkshop::BudgetFull`: the engine's triangles or draws at their maximum, read from the bench as `BudgetScope`
does; `kOverBudget`), as its own workshop mode would refuse the host. Honest change: the friend's game counts no copy of
the host's in its own budget, so a friend could build past the host's full bar before; that piece now stays the friend's
own. What is left: the checks go by the position the friend's game reports, and a modified game can still build at a
player's pace within the budget, for free, and scrap the host's pieces while `bSharedWorkshopEdit` is on.

The answer (`kReportWorkshopAnswer`, `WorkshopAnswer`: the number, applied with the piece's id, or refused and why; relayed
to the asker as `kWorkshopAnswer`, only from the host's own game) decides the friend's piece (`SharedWorkshop::Judge`).
Applied: it is *adopted* as the friend's copy of the host's piece, under the host's key (`Adopt`): off the friend's workshop
through the engine's own paths (`SplineUtils::DisconnectSpline` for any power links, `Workshop::ExtraData::RemoveItem` off
every grid naming it, `Workshop::Budget::RemoveObject` 2195108, the bench link cleared, the bench's power and resources
recounted), given the block keyword, kept in `copies` and noted in `madeHere`. The host's own report of the piece then finds the
copy kept, or (if it came first) found the friend's piece standing at the spot and made none (WorkshopApply's `OursAt`): either
order works. The engine's own placed event had already run Papyrus for the piece as the friend's (`OnWorkshopObjectPlaced`: a
settler assigned to a bed or a crop, the workshop's counts), which a save would keep for a reference that is the host's now:
adoption notifies the destroyed event (`Workshop::QSource<ItemDestroyedEvent>()` 2195286, what `FinishDestroyItem` notifies),
which the workshop scripts answer as for a scrap (the assignment cleared, the counts down); our own sink sees a copy by then
and reports nothing. The cost: Papyrus runs its destroy handler once per adopted piece. A piece the player is holding in
workshop mode when the answer comes (the placement item 4797235 with the active-edit byte 4797147 set: grabbed, not merely
highlighted) is adopted once put down (the engine's drop would link it to the bench and count it again), and a grab of a pending
piece is refused with a notice. Refused: the piece is reported as the
friend's own, as before the rule, with a notice saying why (`workshop.shared.*`); no answer in 15 s counts as refused ("didn't
answer in time", not "no host"). A friend's piece whose answer is still pending is not reported moved or scrapped meanwhile,
and goes when the session ends: *nothing a friend built at a host-owned settlement stays in their save* (the maintainer's
call), neither as a copy nor as a pending piece. Nor in a save made mid-way: before every save (`kPreSaveGame`) the host
finishes the pieces it has made whose 3D is there (unless it holds a piece of its own: those are refused as busy) and deletes
and refuses the rest, and a friend's pending pieces go, with the destroyed event, as on leaving. Their requests stay open,
marked dropped (`Requests::DropBuilds`; `wsmode` counts them as `dropped=`, not `pending=`), so the host's late answer is still
matched: an "applied" finds ours dropped and lets the host's copy come on its own, and a dropped piece is never adopted or
reported (its runtime id may name another reference by then).

A failing link, a late answer and a request asked again (since 0.29.0; specs/tla/README.md, Workshop findings 1 to 3). A
link failure is not leaving: a build or a wire that was sent stays open through it, its piece standing, and the first
frame after the welcome asks it again, unchanged and under its number (`Requests::LinkLost`, `Resend`;
`ResendAfterFailure`). Either the request or its answer may be what was lost, so the host's game remembers what it made
for each request (`SharedWorkshop::Served`: who asked, the number and the whole request, the last 1024) and answers one
asked again with the same piece, never making it twice; one still being made is answered once it is, and one made and
scrapped or stored since is answered `kNoSuchPiece`, on which the friend's piece goes (`Outcome::kDrop`). The piece it
remembers counts only while it still stands as the same object, at that bench, near the asked spot (a deleted piece's
runtime id can go to another); otherwise it is gone. With no memory of a build (`Served` is cleared at every load and
empty in a game started again) the host's game looks for its own piece of the same object at the asked spot, turned the
same, at that bench (`OurPieceAtSpot`), and answers with it rather than making a second (`SharedWorkshop::AskedAgain`
decides; `answeredAtSpot` counts it). A friend's game numbers its requests from a random start each time it starts
(`Requests::FirstNumber`), so the host's memory of its last game's numbers is not met. A refusal is not kept: asked
again, it is judged again. A build taken as refused after 15 s is remembered (`Requests::TakeLate`, the last
64, however late): an "applied" that comes later never leaves the piece standing twice (`SharedWorkshop::OnHostsMade`,
by `KeptStateOf`). Ours as it was kept is adopted, and `Adopt` withdraws our own report of it first (a scrap of ours).
Ours moved, turned, wired or built on since (`SharedWorkshop::ChangedSinceKept`) stays ours, reported again as it
stands, and the host's piece is asked to go instead: a scrap of it, the request a friend's scrap of a copy is
(`Requests::OpenWithdraw`, `WithdrawHosts`; no protocol change), so the player's move is not undone and their wires and
what stands on it stay on a piece of theirs. Refused (the host's game lets no friend scrap there) or unanswered, both
stand, said (a WARN, `lateLeft`). Ours scrapped or stored since leaves the host's alone. At a link failure such a piece,
still standing as ours (as kept or changed), is asked again too, as reported (its report may have gone into the dead
link, or the host's answer), and its answer is taken the same way.
Pieces kept as ours stay ours through a reconnect (`keptOwnPieces` is no longer cleared then, so the put-away never takes
them for pieces from before the session after the welcome). Only leaving the session for good (`WorkshopSync::OnSessionLeft`, at a server switch) drops what
still waits, as before. `wsmode`'s `link:` part counts what was asked again, adopted late and answered again. Rig: `sharedws-link` (the host's answers held, or lost by dev `wsmode lose`, the link dropped by dev `net drop`). The budget is taken out only for what the engine counted in: an adopted
build and a detached wire (`Budget::RemoveObject` 2195108), never a copy a wire's end was linked to (the engine's wire
placement counts the wire alone and only links the ends). And the budget's totals are workshop mode's globals, loaded from a
workbench only when workshop mode is entered there (`Workshop::Budget::Initialize` 2195106 reads the bench's maximum and
current triangles and draws into 4797248, 4797252, 4797162 and 4797163), and written back to the current workbench by
`AddObject` and `RemoveObject`: so every add or remove outside workshop mode at that bench runs in a `BudgetScope`, which saves
the four globals, loads them from the bench, sets the bench current, and restores them after (with workshop mode open at that
very bench the live totals are used as they are). A wire the host made for a friend is counted once its spline is drawn, as
the engine counts a placed wire's drawn 3D (counting it bare would put 0 in and take the real count out at a scrap): counted
only when `AddObject` added to the totals (its walk counts the 3D's drawn geometry), tried again each frame until 10 s, then
let be with a warning that describes the 3D (`wiresUncounted`). Mods
that listen for `WorkshopObjectDestroyed` (Workshop Framework, Sim Settlements) hear an adopted or dropped piece of a friend's
as scrapped; it does go from the friend's workshop, so that reading is right, and the host's piece is a placement there.

**A wire (phase 1).** Workshop mode's picks are hooked (`WorkshopSync::InstallPicks`, nine `write_call<5>` sites, each byte-checked
first, none patched unless all are as 1.11.240 has them): the general pick (2195314) and the wire pick (2195312) ask
`Workshop::IsInteractionBlocked` 2195179 at +0x4FA (the reference in rcx), and the hook answers "not blocked" for our copy of a
friend's piece at a workbench not refused as not the host's, while the rule is on here; so a copy can be the first end of a wire
(the general pick's reference: `SetPowerConnectionItem` then `CreateNewReference`) and its second end (the wire pick). The general
pick then highlights the copy as any piece (`Workshop::SetSelectedEditItem` 2195119, called every frame for whatever the crosshair
is on: the highlight, not the grab; workshop mode's placement item 4797235 is that piece at idle). The other actions on a copy
are refused at their own gates, silently where the menu's button hints ask every frame and with a notice and a count where a key
asks once: `Workshop::CanStoreRef` 2195195 as `CanStorePlacementItem` (+0x80) and `RequestStorePlacementItem` (+0x8E) ask it
(silent), and the Store key is the workshop menu's user event handler (2224981) asking `CanStorePlacementItem` 2194963 at +0xA5B
on Cancel (counted when the selected piece is a copy, said when it could be stored were it ours); `Workshop::WorkshopCanScrapRef`
2194959 as `CanScrapPlacementRef` (+0x188, silent) and `RequestScrapPlacementItem` (+0x85, the XButton's only path: counted and
said) ask it; and the grab is the same handler asking `Workshop::WorkshopCanSelectRef` 2194958 of the highlighted piece at
+0x148D on Accept, before it repairs the piece or picks it up (`UpdateActiveEdit`, the ItemGrabbedEvent): refused with a notice
(and a pending piece of ours too), while `CanSelectPlacementRef` (2194964 +0x80, the Move hint) is refused silently. The general
filter (2195585) refuses a copy (it is no workshop item of ours), so the general pick's own call of it is hooked too and admits
the copy there (the pick watch, below). The snap magnet (2195313) is not
hooked: a copy is never snapped to.

**The pick watch, and what stopped the pick.** The first rig runs of the real keys never highlighted a copy (`picksAdmitted`
stayed 0 with the copy 170 to 220 units in front of the eye), so the picks' own calls are hooked too (five more sites, each
patched only if 1.11.240's call is there, none needed for the rest): `Workshop::UpdateForegroundReferenceJob` 2194909 calling
the general pick at +0x46 (rcx its lambda, rdx the `Workshop::ContextData`, whose ray is the player's `GetEyeVector` without the
camera offset, not the camera; it runs only while workshop mode holds no new piece), the pick's sort of its cast's hits (the
collector's sort 2256236 at +0x3ED: every hit of the cast, near to far, read for the watch), its
`TESHavokUtilities::FindBodyIdRef` 2208693 at +0x469 (each hit the search reaches) and the wire pick's at the same offset, and
the general filter 2195585 at +0x511.

The pick's loop, read whole in 1.11.240: a trigger is skipped, a body with no reference that is static or terrain ends the
search, the player (the `PlayerCharacter` singleton, by address), a marker or a primitive is skipped, a door is taken as its
linked reference, and the first reference left goes to the test and the filter. In the general pick that reference ends the
search whatever they answer: highlighted if both pass, nothing highlighted if either refuses it. The rig's run at 98d80fd3
showed it: whichever way the VM looked, the search reached the player twice, a body with no reference, then the host's
stand-in, which the filter refused, and stopped (both players stand at the same map marker, so the eye is inside the stand-in).
A friend's stand-in is no player to the engine, so in play too it hid every piece behind it from workshop mode. The hits' hook
answers the player for a stand-in (`Puppets::IsPuppet`, a remote player's stand-in, not a mirrored NPC), in both picks, so the
engine passes it by exactly as it passes the player; counted (`standInsPassed`) and the first three logged. Only workshop mode's
picks see this: the stand-in is the same actor everywhere else.

A copy the test admits is refused by the filter (no workshop item of ours), so the filter's call admits it too, when the copy
belongs to the workbench workshop mode is open at (`CURRENT_WORKSHOP` 4797241, the handle the filter reads itself): the filter's
build-area test kept, so a copy of another of the host's settlements in the ray's reach is never highlighted or wired
(`filterOtherBench`, the first three logged). The used-furniture test it skips only allows a highlight: Accept, Store and Scrap on
a copy are refused at their own hooks.

Each run is kept: the ray, each hit the search reached with what the pick made of it (skipped before the test, a stand-in passed
by, blocked, admitted, refused by the filter, another bench's copy, picked), what it picked, and every hit of the cast (body id,
its reference while a piece is watched, layer, distance), so a hit the search never reached is still seen. `wsmode pick
[<ref>|off]` shows the last run and how far off the ray a watched piece's bound stands, with that piece's own bodies (id, layer,
whether it is in the cell's havok world) and whether the cast hit one (`inCast`); with a piece watched each change of what the
search reached is logged ("pick watch"), and an unchanged run every 2 s. `wsmode` counts the runs (`pickRuns`), the copies the
search reached (`pickCopyHits`), those the test refused (`pickCopyRefused`, the first three logged with each of `AdmitsCopy`'s
tests), those admitted at the filter (`filterAdmitted`) and those of another bench (`filterOtherBench`). The rig's `turnto ...
aim` aims from that same eye.

The job (2194909) calls the wire pick at +0xCC (the same lambda and context, the flag 0) every frame the placement item is a wire
(`TESObjectREFR::IsSpline`): one held, and also one only highlighted at idle, when the general pick has already run in the same
frame (the job runs the general pick only with nothing selected or its byte 430f6ee8 0, at idle; a held wire runs the wire pick
alone). Its run is watched the same way (three more sites: that call, its cast's sort at +0x3ED, and its own filter, Workshop's
wire filter 2195584 at +0x511). The wire filter, read whole in 1.11.240, passes a reference with the `workshopPowerConnection`
actor value or the power keyword 4797192 (both read from the base, so a copy of a piece that has one has it too), passes the
wire's first end (4797240) itself, and refuses a reference the bench's grids already connect to the first end; it asks nothing
of owners, workbenches or the build area, so it is watched, never overridden. A piece with neither (a light bulb, 000560DF) is no
wire end in any game, the host's own or a copy: the filter refuses it for the friend exactly as for the host. What it passes is the wire's target
(4797239), and the placement update's spline status (2195059) puts its verdict in the byte `CanPlaceItem` reads: 1 ok, 2 no
second end (or the first end itself), 3 the engine's cast along the wire met something, 6 too long, 8 the ends already wired
(`SharedWorkshop::WireStatusName`). Dev `workshop` shows it (`placeStatus`, `wireStatus`, `wireFrom`, `wireTarget`), and `wsmode
pick` the wire pick's last run (`wire run`, its `target`) and where the watched piece stands from its ray (`| wire <ref>:`); the
copies the wire filter passes and refuses are counted (`wireFilterCopyYes`, `wireFilterCopyNo`) and the first five of each logged
with its tests ("admitted copy", "refused copy": no wire end in any game, or already connected to the first end). The rig judges a wire's
second end by that, not by the general pick's ray, which is stale while the wire is held.

The Scrap key's engine path, read whole in 1.11.240: the menu's XButton (release, not in new-item mode) calls
`RequestScrapPlacementItem`, which asks `WorkshopCanScrapRef` only while the byte 4797148 is 0 (set to 1 by the placement job
2195216 after the menu's Accept on a new piece asks for it, back to 0 at the placement), and `RequestScrapRef` then always opens
ExamineConfirmMenu. `WorkshopCanScrapRef`, read whole, in its order: no base, refused; keyword 4797212, refused; a thing one carries (not a
projectile, and `TESContainer::ContainerCanHoldForm` of the base) is refused when asked with the flag, and without it unless an
armor, misc item or weapon; then the base's `inGameFormFlags` bit 0 passes it, or a MISC with components; else a thing one carries
asked without the flag passes with an object instance, and anything else is refused. The bit's only setter is
`BGSConstructibleObject::InitItemImpl`: the created object of each workshop recipe (and each member of a form list one makes).
No recipe in the game makes the wire (`BlackWireSpline01`, 0001D971, the `WorkshopSplineObject` default object), so no wire in
any game passes, a player's own included: workshop mode never scraps wires one by one, they go with an end that is scrapped or
stored. The host's wire for a friend is refused for the same reason (`failed=recipe`), not for anything of ours.
`SharedWorkshop::ScrapRefusal` mirrors the test and names the field that refused (`failed=`). Each press that reaches the test is
counted (`scrapKeys`, `scrapKeyNo`) and logged with the answer, `failed=` and the parts ("Scrap key on"); `wsmode scraptest
<ref>` asks the test directly and prints the same, and dev `workshop` shows the gate (`scrapGate`).

The engine then strings the wire on the friend's bench (`ConnectSpline`, `AddPowerLink`, `AddConnection`: the one moment the
engine adds something of the session to a friend's grid), and its placed event, in the same frame on the main thread, takes it off
again through the exact Detach path (`DetachWire`: `DisconnectSpline`, `RemoveItem` off every grid naming the wire and each copy
end, the bench links cleared, `Disable` and `SetDelete`) and sends a wire request naming the ends as the host's reference ids
(the copies' keys). No save can fall between (saves run on the main thread, and `kPreSaveGame` runs the audits first). A wire with
one end the friend's own piece and one a copy is taken off and refused (`KindOfWire`: nothing can string it in one game); one
between the friend's own pieces is theirs as ever. The host's game strings its wire as `wswire` does (`SplineUtils::ConnectSpline`,
`Workshop::ExtraData::AddConnection` 2194998, `QueueRebuildBendableSpline`; rig-proven to power) plus the steps of the engine's
own wiring that leave its grid alone: `Workshop::SetIsWorkshopItem` for the bench link, the budget counted once the
spline is drawn (so a later scrap takes out what was put in), `MakeReferenceStatic` on the wire, the bench recounted and the placed
event (`SharedWorkshop::StringWire`, `WIRE_STEPS`). `AddConnection` decides the ends' power (it merges the grids and evaluates
them at once), and no step after it may decide it again. The engine's own wiring has one more step: `Workshop::PlaceCurrentReference`
(1.11.240), for a placed spline, runs `PowerUtils::UpdateMovingWirelessItem` (2195088) on both ends right after `AddConnection`,
then the totals. The call has two halves (read statically). On a radiator (the PowerRadiation value: a pylon, a conduit) it
gathers the receivers in range it doesn't reach yet (`GatherPotentialConnectionsAroundRadiator`, `ConnectToRadiator`). Then,
only on a receiver (`ItemIsPowerReceiver`: a light, a beacon), it reads the end's wireless link again (`RemoveConnection`,
`UpdateWirelessConnection`, PowerOff/PowerOn, `SwitchLight`). The engine runs it inside workshop mode, where a wired light still
ends up lit. The host strings a friend's wire outside workshop mode: there, on a wired light no radiator reaches, the receiver
half takes it out of its grid's powered set and fires its PowerOff (the wired edge stays), and nothing turns the light back on.
The first version copied the engine's order, and on the rig the light a friend wired stayed dark on the host and on the friend's
copy while the host's grid kept both edges and said powered. So a receiver end never gets the call (`kEndWireless` is never in
`WIRE_STEPS`; `KeepsEndPower` holds the order to that; its test's fake engine encodes this reading, so it guards the order, not
the engine). A radiator end that takes no power does get it, after the connection and before the totals (`kRadiatorWireless`,
`GathersReceivers`, `GathersAfterConnect`; dev `wswire` runs the same on the host's own wire). Without it the rig's pylon check
failed twice (2026-11-24): a light placed in range of a pylon that already stood on an unpowered grid with another receiver
(there, a bulb the set-up's build left by accident) is on no grid at all, since `UpdateWirelessConnection` looks at the grids and
then only at radiators no grid holds yet; the host's own wiring connects it when the pylon is wired, and the friend's wire left it
dark in both games. `MakeReferenceStatic` runs the call as each piece is placed, which covers a light placed before its pylon,
but not one placed after the pylon was on a grid. The check now builds that case on purpose (bulb A, the pylon, bulb B) for a
friend's wire and for the host's. The wire is reported again with its shape
once drawn (the moved-wire check), and comes back to the friend as a copy drawn from its `WireShape`, unconnected, as wire copies
are today.

**The nets.** Everything above is gated by the rule: off, every path is byte for byte what it was. The three existing layers
stay (the block keyword on every copy, the 2 s and pre-save audit, Retire-never-delete), and a fourth is added for the mode
(`AuditStrays`, with the audit): no grid of the friend's may name an in-session piece of theirs the host took over or a wire taken
off (`madeHere`); one that does is a WARN and taken off again. The host's game never holds a copy at its own settlement, so its
grids never name one (unchanged). A friend who crashes mid-session leaves what any crash leaves (copies adopted or cleaned at the
next session); a request in flight is never answered. The host crashing: its save holds its own pieces; the friend's copies go
when the session ends.

**Prerequisites of phase 2 (removals become routine).** Three things read in the engine (1.11.240) before phase 2's scrap, store
and move requests:
- *A deleted copy stays deleted.* Every removal of a reference of ours buries it (Settlement power, net 4): the engine's delete
  alone left a friend's deleted generator copy to come back alive with its cell, which phase 2 would turn from a rare rig find
  into one stray per host scrap in the friend's save.
- *A store is a destroy.* `Workshop::RequestStorePlacementItem` asks yes/no, then `Workshop::DestroyItem` adds the base to the
  bench's stored list (`ExtraData::AddDeletedItem`), notifies `ItemDestroyedEvent` (our `DestroyedSink`: reported scrapped, as
  a scrap is), takes it out of the budget and deletes it. So a host's store of a runtime piece reaches the friend as a scrap
  does, and a store of a pre-placed piece (a vanilla crop, bed or pump) reaches the friend's `TryScrapWorldRef`, which leaves
  a scripted piece standing (`HasScripts`: a crop's WorkshopObjectScript counts it in that game's workshop scripts, which a
  bare disable would not tell), now said in the log with its reason. Phase 2j (below: pre-placed pieces at host-owned benches, by
  form id, through the host's world) is where the friend's game stops keeping them: the host's report of such a piece is taken out in full.
- *Turrets.* An actor placed from a templated NPC (a Machinegun Turret, 000B3036; a Heavy one, 001167A8) gets a base the
  engine makes at runtime, with `ExtraLeveledCreature` naming the original; a Laser Turret keeps its own. A piece is reported
  and known by `WorkshopApply::ReportedBase`: its own base, or the original when the engine's is a runtime one, so a friend's
  machinegun turret has a copy (an actor copy, in the player's faction) and counts in the host's defense like a laser one.
  Hand-over of turrets (built on the host from the recipe) stays out of phase 1.
  A turret or robot shared as a piece is never shared as a spawn too. Both the builder's turret and a friend's copy of it
  are actors their games made at run time, and a game shares such an NPC as a spawn once it fights (`Spawns::Share`): a
  turret that fired would have stood twice in a friend's game, the copy and a puppet beside it, and the friend's copy, firing
  back, would have gone to the builder's game as the friend's spawn. `WorkshopSync::PieceActor` (the rule is
  `BuiltWalk::PieceActor`) says which actors those are: our copy of a friend's piece (in the copies' book, marked, or
  waiting to be deleted), or our own, linked to a settlement's workbench as a workshop item, of a base workshop mode builds
  (the one it is reported under) and reported: by a game that reports what it built before the session, or placed in this
  session. `Spawns::Share` returns before anything else for those (`piecesKept=`, said once each: `Spawns: <ref> is ...:
  shared as a piece, never as a spawn`). A guest's turret from before the session that no other game holds (no
  `bShareGuestBuilds`) is an NPC as any: seen while it fights. Not seen in a game: read from the code. What it leaves as it
  was: a piece's copy is not moved or hurt by its builder's game, so a friend sees a robot where it was built.

**Dev and rig.** `wsmode [on|off|host]` forces the rule in one game (and shows the counters); `wsmode hold|serve` on the host's
game takes friends' requests without making or answering them until served, or until the session ends (the rig's save in the
pending window); `wsmode lose` makes builds and wires and never sends their answers (a lost answer; `serve` ends it); `workshop` shows what workshop mode holds (`held=`, `heldBase=`: a new piece's ghost or a grabbed piece, 0
otherwise; `newItem=`, `editing=`), what it highlights (`selected=`) and whether the ghost may be put down (`canPlace=`);
`turnto <ref> <ms> aim [dz]` points the camera at the middle of a reference's 3D, as the pick casts its ray, and
`turnto <ref> <ms> aim node <i> [dz]` at the middle of one node of it; `nodes <ref>` lists that 3D's nodes (each one's bound
and, for a node with collision, its body's layer and place: a construction light's bound is mostly its beam, its body is the
stand, so the rig aims at the bodies first); `controls workshop` lists workshop mode's
keyboard bindings as `event=vk` (the engine's keyboard mappings hold the virtual key; the events are the pad's names: Cancel
stores, XButton scraps, YButton strings a wire, Accept grabs, repairs or assigns); `wsfinish <ref> <bench>` runs
the finish steps on a console-placed piece of ours (the host's probe); `wsscrap <ref> engine` and `wsstore <ref>` run the engine's
scrap and store of a piece of ours as a friend's request would; `wsmove <ref> x y z headingDeg` moves a piece of ours as a
friend's request would, or, on a copy, puts it there and asks the host; `wsmode grab on|off` lets workshop mode pick the host's
copies up in this game (off by default); `wsstored <bench> [use <ref>]` shows a workbench's stored list, or
takes one off it; `wsgrid`, `wsinfo` and `wspower` as before. The rig check
`sharedws-power` (tools/rig/steps.sh, opt-in like `follow`) builds a generator on the host, a light from the VM, wires them from
the VM through the request path, and asserts the host's grid holds all three, the VM's copies show powered, and the VM's grids
name no copy and no runtime reference before and after an in-session save. Its pylon cases (`_sws_radiator`) put two unwired
bulbs in a host pylon's range, one before the pylon and one after, and assert both powered on the host and lit on the VM, once
for the VM's wire to the pylon (a request) and once for the host's own (`wswire`). The answer to a friend's wire the host's grid
already joins says so (`workshop.shared.wire_already`), as does one to an end that takes no wire (`wire_no_end`): a friend's
game can't see the host's grid, so its workshop mode lets a second wire be strung, and "couldn't be strung" sent a player back
to string the same wire seven times. Why that player strung it again is not known yet (#590: a generator wired to a raider
radio beacon; the first wire was strung and the beacon's copy showed powered), so each wire the host refuses or fails to string
is said in both games for the first 32: the host's `SayWireRefused` (each end as the host's game holds it: base, workbench, copy
or not, takes a wire, 3D; for one wired already, each connector joining the two on the host's grids, `SharedWorkshop::Joining`
and `WhatJoins`: a snap, gone (a stale edge), no wire, a copy, our wire not drawn yet, or our wire) and the friend's
`SayWireAnswer` (its copies of the two ends, and how many copies of the host's wires it holds, the nearest to the ends with its
distances and whether it is drawn). A standing, drawn wire of the host's between the two is reported again with that refusal
(`ReportsAgain`, `wiresReportedAgain`): a friend's game that lost its copy of it, or never drew one, gets it back; one that
holds it keeps it as it is. The two beacons wire as any receiver: the recruitment beacon (0002A193) and Nuka-World's raider radio
beacon (DLCNukaWorld 01015AA0) have the WorkshopPowerConnection keyword, so `TakesWire` passes both.

**A scrap (phase 2a).** A friend's Scrap on a copy of the host's piece goes the vanilla way up to the engine's own
confirmation, and the confirmation's Yes asks the host instead of scrapping. The gates: with the host's `bSharedWorkshopEdit`
(on by default; `SessionRules::sharedWorkshopEdit`, the welcome byte after `sharedWorkshop`) the Scrap hint and the Scrap
key's test on a copy are the engine's own (`WorkshopCanScrapRef` 2194959: a copy's base is its builder's, so a piece a recipe
makes passes), and `Workshop::RequestScrapRef` 2195194 opens the ExamineConfirmMenu with the rewards it worked out from the
piece's recipe (the friend's own perks; the host gives what its perks say, a Scrapper mismatch shows a slightly different list);
with the setting off, a copy of the host's wire (not served: `ScrapReference`'s spline branches are untried from a request),
or a scrap of that copy already asked, the key is refused with a notice (`SharedWorkshop::OnScrapKey`). A piece of the friend's
own whose build still waits for the host's answer is refused the Scrap key and the Store key too, as it is the grab
(`kRefuseOwnPending`, the grab's notice): scrapped or stored in that window it would pay the friend back (or enter the friend's
stored list) while the host's game builds its own piece, which comes back as a copy.
The Scrap key, the Store key and the menu's Accept (the grab, a repair) run on the UI's thread, not the main thread (the rig's
off-thread count, 2026-11-11; the confirmation's and the box's Yes run on the main thread): their hooks read only a view the
main thread sets every frame (`SharedWorkshop::AskedView`: the pieces something is asked of, with the op, the builds waiting to
be adopted, whether pieces are handed over, and what our grids name), the grab under its own lock, and a repair's ask is
handed to the main thread (`MainThread::Post`), which checks the copy again before asking. A request the main thread opens
marks its piece in the view at once.
On Yes, `Workshop::RequestScrapCallback::OnAccept` 2195603 calls `Workshop::ScrapReference` 2195125 at +0x107; that call is
hooked (`write_call<5>`, the tenth site of `InstallPicks`, all or none), in both games, and judges the reference as it is now,
not as it was when the key was pressed (the confirmation is modal and can stand open; `SharedWorkshop::OnScrapAccept`): one
disabled or deleted meanwhile (the host's piece, scrapped for a friend's request first; the friend's copy, taken by the host's
scrapped report) never reaches the engine's scrap (a second scrap would yield twice on the host, and on the friend put the
rewards into its bench from nothing and delete a copy outside the plugin's bookkeeping): a notice says it went already. For an
admitted copy the friend's game sends `kReportWorkshopRequest` op `kScrap` naming the host's piece (`WorkshopRequest::target`,
the copy's key) and returns without scrapping (`AskScrap`; the rest of OnAccept, the menu's "ItemScrapped" and its sound, runs
as the engine wrote it); a copy (or a reference that was one: the block-interaction keyword, the copy sets, the graveyard) no
longer admitted (the host left, the rule off, the bench learned not the host's) is refused with a notice; anything else is
the player's own piece and goes to the engine's scrap as ever. The request's piece is the copy: pending until the answer (not
asked twice, not grabbed), never dropped before a save or on leaving (`Requests::Builds` and `DropBuilds` take builds only).
The host's game checks it (`Refusal`: the workbench as for a build, then its setting (`kNotAllowed`), its own workshop mode
open at another workbench (`kHostBusy`: the engine's scrap ends by filling workshop mode's build list from the current
workbench, which the bench scope makes the piece's, so the host's menu at Red Rocket would show Sanctuary's stock and build
from it for free; refused outright, the friend presses again), the piece one of that workbench's own and no wire
(`kNoSuchPiece`), no actor and one the engine's own scrap test lets a player scrap (`WorkshopCanScrapRef`, `kNotWorkshopItem`:
a settler or a companion assigned there is linked to the bench like a piece, and a crafted request could name one; honest ones
can't, only copies have keys), its 3D in (`kBenchNotLoaded`: `FinishDestroyItem` takes a piece off the grids only then), and
not in the host's hands in workshop mode (`kPieceBusy`)) and at the next frame scraps it with the engine's own scrap, one call
(`SharedWorkshop::SCRAP_STEPS`, `ScrapPiece`): `Workshop::ScrapReference(ContextData(player), piece, nullptr)` inside the
bench scope and the budget scope. A scrap still waiting when a save starts is answered `kHostBusy`, not run inside the
pre-save hook (a Papyrus event, a deferred delete and havok there are untried; nothing is half done, the friend presses again).
Read in 1.11.240, `ScrapReference` disables the piece, notifies
`ItemScrappedEvent`, `FinishDestroyItem` 2195123 (off the current bench's grids, every wire strung to it destroyed with its own
destroyed event, snaps and stacked children cleared, the havok bodies out), the yield into the current workbench's container
(a null rewards pointer makes it work the yield out itself through `ForEachScrapRewardItem` 2195268: half the recipe's
components, floored, `fBuildableScrapCountMultBase`, more with the Scrapper perk's entry point; an empty array would give
nothing: what `wsscrap`'s old comment misread), unlinks it from the bench and its location's special refs, recounts the bench's
power and resources, `Budget::RemoveObject`, `ItemDestroyedEvent{bench, piece}` (Papyrus `OnWorkshopObjectDestroyed`; our
`DestroyedSink`, which reports the piece and its wires scrapped, so every friend's copy goes the way a host's own scrap takes
it), `DeleteWorkshopItem` 2195121 and `RefillSharedWorkshopContainer`. Without the bench scope none of the yield, the grid work or
the recount would happen (it reads workshop mode's current workbench for all of them). The answer names the piece
(`refId`); applied, the friend's game does nothing (the host's scrapped report took the copy, the engine's own UI said scrapped);
refused, the copy stands as it was, with a notice. The yield lands in the host's workbench; friends see it there only with
`bSharedStorage` on (one shared workbench pile at the host's settlements is a later step, not here). The host's dev
`wsscrap <ref> engine` is the probe. The rig check `sharedws-scrap` (opt-in): the host builds a generator
and a construction light wired to it, the VM scraps the generator's copy with the real Scrap key and the confirmation's Yes,
and asserts the host's generator and the wire gone, the host's bench up by the yield, the VM's copies of both gone, nothing
added to the VM's own stash, and the VM's grids clean after an in-session save and a solo load.

**A store.** A friend's Store (Cancel with nothing held) on a copy of the host's piece goes the same way as a scrap, up to the
engine's own yes/no box, and the box's Yes asks the host instead of storing. The gates: with the host's `bSharedWorkshopEdit` the
Store hint and the store request's own test on a copy are the engine's (`Workshop::CanStoreRef` 2195195, at both its patched
calls); with the setting off, a copy of the host's wire (not served, as a scrap of one isn't), or a scrap or store of that copy
asked already, the menu's Cancel on it is refused with a notice (`SharedWorkshop::OnStoreKey`, the Scrap key's decision;
`PendingNotice` names what waits). `Workshop::RequestStorePlacementItem`
4477212 then opens the box (`MessageMenuManager::CreateYesNoMessage` with a `Workshop::RequestStoreCallback`), whose Run (2195501,
+3B8180: only button 0, Yes, goes on) calls `Workshop::DestroyItem` 2195122 at +0xDE with the store flag (`DestroyItem(ContextData&,
NiPointer<TESObjectREFR>&, store, onlyDisconnect, quiet)`: rcx the callback's ContextData copy, rdx a local NiPointer, r8b 1, r9d 0,
[rsp+20h] 0, nothing of rax read after). That call is hooked (`write_call<5>`, the eleventh site of `InstallPicks`, all or none):
for an admitted copy the friend's game sends `kReportWorkshopRequest` op `kStore` naming the host's piece (`WorkshopRequest::target`,
as a scrap) and returns without storing (`AskStore`; the store's sound, which `DestroyItem` would have played, waits for the
host's answer; the rest of Run runs as the engine wrote it). The Yes is judged as the scrap
confirmation's is (`OnScrapAccept`, in both games): a reference gone meanwhile (the box stood open while the host's report took
the copy, or while the host's own piece went to a friend's request first) is never given to the engine, which would store a piece
from nothing into the friend's own list and delete it outside `WorkshopPower::Remove` (a notice says it went already); a copy, or a
reference that was one, no longer admitted is refused with a notice; anything else is the player's own piece, stored as ever
(`StoreAcceptHook`). The host's game checks a store as a scrap (`Refusal`: the workbench, the setting, `kHostBusy` while its own
workshop mode is open at another workbench, the piece one of that workbench's own and no wire, the engine's own test, here
`Workshop::CanStoreRef` and no actor (`kNotWorkshopItem`), its 3D in (`kBenchNotLoaded`), not held (`kPieceBusy`)), and a pending
store is refused `kHostBusy` before a save rather than run inside the save hook (no half state; the friend presses again). Then, at the next frame, the engine's own store
(`SharedWorkshop::STORE_STEPS`, `StorePiece`): `Workshop::DestroyItem(ContextData(player), piece, true, false, true)` inside the
bench scope and the budget scope, after what the engine's own Run does just before that call:
`Workshop::FindAndRemoveHolotapeFromTerminal(piece)` 2195190 (+39E560, void: nothing unless the piece's base is a terminal; then
the holotape it holds goes to the player, here the host's, as when the host stores its own terminal; without it the tape would be
deleted with the terminal; `Workshop::ScrapReference` calls it itself, so a scrap needs nothing).
Read in 1.11.240, with the store flag `DestroyItem` adds the piece's base to the current workbench's stored
list (`ExtraData::AddDeletedItem`: the build menu's "stored" count, placed again free through `UseDeletedItem` 2195009),
`FinishDestroyItem` (off the grids, the wires strung to it destroyed, snaps and stacked children, havok), a container's contents
into the workbench, unlinks it, recounts power and resources, `ItemDestroyedEvent{bench, piece}` (Papyrus; our `DestroyedSink`
reports the piece and its wires scrapped, so every friend's copy goes), `Budget::RemoveObject`, `DeleteWorkshopItem` (a created
piece deferred: the host reads the destroyed event, not the disabled flag, to call it done) and the refill. The answer names the
piece; applied, the friend's game plays the engine's store sound if its workshop mode is still open (`Judge`'s `sound`,
`UIUtils::PlayMenuSound("UIWorkshopModeItemStore")`: one an answer, counted by ClickWatch as `storeSounds`) and does nothing more
(the host's report took the copy); refused, the copy stands, with a notice and no sound. The
friend's own stored list never changes: the piece is the host's to place back, free, from its list. Dev: `wsstore <ref>` is the
host's probe (the engine's store outside workshop mode), `wsstored <bench>` lists a workbench's stored list, `wsstored <bench> use
<ref>` takes one of that reference's base off it as the engine's placement from the store does. The rig check `sharedws-store`
(opt-in): the one-way set-up, the VM stores its copy of the host's generator with the real Store key and the box's Yes, and
asserts the host's generator and wire gone, the host's stored list up by one of its base, the host's bench holding no more items
(a store yields nothing), the VM's own stored list, bench and inventory unchanged (each from a real answer of the game, before and
after: a dev command that failed fails the check), the VM's copies gone and its grids clean after
an in-session save and a solo load; then the host places the generator back from its stored list (the dev stand-in: console
placement, the finish, and the stored entry taken) and the VM gets a copy of it again.

**The settlement's own pieces (phase 2j).** A settlement comes with pieces of its own: a bed, a water pump, a row of crops,
references the game's data places, linked to the workbench as its workshop items, with the same form id in every game. They are
no copies, so the keys above left them to the engine: a friend's Store put the host's settlement's bed into the friend's own
stored list (and save), a friend's Scrap paid the friend for it, and it stood on in the host's game. At a settlement the host's
game is known to run they now follow the host's pieces. The key and the confirmation (or the store box) are the engine's own;
the Yes, hooked already for the copies, is judged once more for a reference that is no copy (`SharedWorkshop::OnWorldAccept`
over `WorldPieceOf`, on the main thread): a plugin's reference, no actor, linked to a workbench (`BenchOf`, an anchor), while
requests are handed over, at a workbench the host's game is known to run (`HostRunsBench`: no answer said it isn't the host's,
and an applied answer, the host's own word of its settlements, its settlers there, or one of its pieces standing there as a
copy says it is; `SettlerRequests::HostRuns`, as for the settlers). Such a piece is asked of the host with the ordinary request
(`AskWorld`: `kReportWorkshopRequest`, op `kScrap` or `kStore`, `target` the piece's own form id; no new message or field, a
request with a plugin's id as its target was always valid) and nothing is scrapped, stored or paid in the friend's game; with
the host's `bSharedWorkshopEdit` off, a wire, or something asked of it already, it is refused with the copies' notices. While
the answer waits the keys refuse the piece (`AskedView::PendingFor`: asked, and no copy, is the keys' `kRefuseOwnPending`; the
notice names what was asked). Anything else goes the engine's way as before the rule: the junk a settlement starts with (linked
to no workbench: scrapped by whoever gets to it and shared as a scrap of the world), a piece at a settlement the host's game is
not known to run, an actor. The host's game needs nothing new: it finds its own reference under the id, linked to its
workbench (`FactsOf`'s `targetAtBench`), and serves the scrap or the store as it serves one of a piece it built, its engine's
own tests deciding (`CanStoreRef` passes a pre-placed crop, bed or pump; a crop no recipe makes is stored, never scrapped).
Its destroyed event reports the piece scrapped to every friend, and each friend's game takes it out in full
(`TryScrapWorldRef`, `SharedWorkshop::OnWorldScrapped`): for the host's report of a piece linked here to the very workbench it
names, scripted or not, and whether our engine's scrap test or only its store test passes it, `TakeOutHostsPiece` tells the
workbench's scripts (the destroyed event, while the piece is still linked: a crop's or a bed's settler is freed and the
workshop's counts drop), takes it off the grids, the budget and the workbench (`Unbuild`; the budget and the recount only where
this game's workbench has its workshop data), and switches it off, never deletes it (a plugin's reference). A piece our player
holds in workshop mode waits until it is put down (`scrapsDeferred`). So the host's own store of a pre-placed crop takes it
from a friend's game too, where it used to stand on with "a script is on it" in the log; anyone else's report of a scripted
piece is still left standing, since only the host's game speaks for a settlement. The piece stays gone in the friend's world
and save, as scrapped junk does. Status: `worldAsked` (asked of the host), `hostsPiecesTaken` (taken out here). Not covered: a
pre-placed scripted piece the host stored or scrapped before the session (the host's walk over what was scrapped before leaves
scripted references alone, and the piece is unlinked by then), and a Move of such a piece (the engine's, as before).

**A move.** A friend's move of the host's piece is a fifth request (`WorkshopRequestOp::kMove`, protocol 72): its `target` the
host's piece as a scrap's, its position and rotation where the friend put its copy down. The host's engine moves the real piece
and the move reaches every game as that piece's ordinary moved report; no message id and no field is new. The rules are in
src/game/SharedMove.h (tests/SharedMoveTests.cpp), the engine calls in WorkshopSync.cpp. What was read (1.11.240, statically; the
call sites are in tools/addrcheck.ps1): the workshop menu's Accept runs `WorkshopCanSelectRef` 2194958 (our `SelectKeyHook`), then
`ItemNeedsRepair` 2195056 (a damaged piece's Accept is its repair, not a grab), then `Workshop::UpdateActiveEdit` 2195152, whose
grab half takes the piece off its grid and its stack, marks its furniture used (`SetFurnitureUsed(piece, true)` 2195158) and
holds it, and whose drop half puts it down: the stack link found again, `Workshop::MakeReferenceStatic` 2195055 (with the
"moving, not new" byte set: no scripts started again, no loaded event, no initial power state; it calls
`PowerUtils::UpdateMovingWirelessItem` 2195088 for the moved piece), `SetFurnitureUsed(piece, false)`, the moved event
(`Workshop::ItemMovedEvent`, its source 2195288, the one `RegisterForItemMoved` 2194932 hands out), the navmesh and the bench's
resources. Nothing read proves `SetLocationOnReference` 2201138 re-homes a reference into another exterior cell.

The first slice (power pieces, pieces something stands on and actors are refused there; phase 2k, below, lifts those refusals) is the one where nothing can be left half done. **The host's game moves for a friend only a piece that has
nothing to do with power** (no power generated, radiated, required or passed on, no connection point, no wire, not on a grid:
`IsPowerPiece`, `TiedToPower`), **that nothing stands on** (no stacked child, keyword 4797181), that is no actor, that the host's
own workshop mode does not hold or highlight, and only to a spot inside the build area, the bench's reach and the piece's own
cell. **And only a piece the host's engine says is a settlement piece that may be moved** (`SharedMove::Target`, `JudgeTarget`,
read by `TargetOf`): the friend's grab key only ever tests the friend's copy, so the host asks of its own reference, as a scrap
and a store do. It must have been built in the host's game (`Protocol::IsRuntimeRef`: a bed, a pump or a crop that came with
the settlement is refused, as a store refuses it; its move would be written into the host's save and pre-merged scenery would
keep drawing it where it was), and pass the engine's own four tests: `WorkshopCanSelectRef` 2194958 (what Accept asks before a
grab), `TESObjectREFR::CanBeMoved` 2200898 (what the grab asks at `UpdateActiveEdit`+0x6E4: true for any reference made in the
game, and for a pre-placed one by its base's kind; the engine's grab does not refuse one that fails it but marks it before moving
it, which a move for a friend never does), `WorkshopCanScrapRef` and `CanStoreRef`. Furniture someone uses or has reserved (a
settler asleep in the bed, the host in the chair: the reference's furniture markers, `Equipment::FrameUseOf`) is busy. Everything
else is a plain refusal (`SharedMove::Refusal`, in the order the host looks): the workbench and the setting as a
scrap, `kHostBusy` while the host's workshop mode is open elsewhere or holds anything, `kNoSuchPiece`, `kNotWorkshopItem` (an
actor, a piece not built in this game, one an engine test refuses), `kBenchNotLoaded` (its 3D not in), `kPieceBusy` (held,
highlighted, or furniture in use), the new `kPieceWired` and `kPieceStacked`, and `kOutOfReach` (the area,
the reach or another cell). A request's angles are bounded as its spot is (`MAX_REQUEST_ANGLE`, two turns either way: one outside
is no valid message). An admitted move runs the drop half's steps on the host's piece (`SharedMove::MOVE_STEPS`,
`MovePiece`), inside the bench scope and with the moving byte set: furniture taken, the stack link cleared (the piece no longer
stands on what it stood on), the transform (`SetLocationOnReference`, `SetAngleOnReference`, `Update3DPosition`),
`MakeReferenceStatic`, furniture freed, the moved event (Papyrus hears a move; our own `MovedSink` reports the piece to every
game as it does the host's own move), the navmesh, the bench's resources. The grab half's grid and stack work has no part: a
piece that has any is refused. The budget is untouched (a move changes none). The answer is applied only if the piece then
stands where it was asked (`Arrived`), else `kFailed`; a pending move is refused `kHostBusy` before a save, as a store is.

**The friend's side** has two entries. The dev command `wsmove <copy> x y z headingDeg` puts the copy there and asks, without
the engine's grab (never into another cell); on a piece of the game's own it is the host's probe (the same refusals, the same
steps). The real one is workshop mode's own grab, **behind a dev switch that is off by default** (`wsmode grab on|off`): off, the
Accept key on a copy is refused as it always was. On, `GrabKeyOnCopy` (`SharedMove::OnGrabKey`) lets the engine's own test and
grab take a copy the host would move (not a wire, an actor, a damaged piece, a power piece or one tied to power, one something
stands on, one with a request waiting, nor from the first key on while another grab is followed, taken by the engine yet or
not: a second key never replaces the first), and the grab is followed once a frame
(`SharedMove::Grab`, `GrabFrame`: admitted, taken when workshop mode's held reference is the copy, never taken after a second,
let go when it no longer holds it). While the copy is held, the host's reports for it wait (`HoldBack`, at most a few; released
when it is let go, so a scrap of the host's piece meanwhile takes the copy then). When it is let go, what the engine's drop or
cancel did to the copy in the friend's game is undone (`UnplaceCopy`: off the friend's bench again, its stack link
cleared, blocked again, the placed event answered with the destroyed one when it was seen), and `SharedMove::OnDrop` decides:
where it stood (a cancel, or put down in place) sends nothing; elsewhere, in its cell, the move is asked (`AskMove`: the request
remembers where the copy stood); anything else (another cell, the setting gone, a report that came meanwhile, too many requests
waiting) puts the copy back with a notice and asks nothing. The answer (`AnsweredMove`, `JudgeMove`): applied, nothing more (the
host's report is what every copy follows); refused or never answered, the copy goes back to where it stood before the grab, if
it still stands where it was put down (`StillWhereDropped`: moved since, the host's report moved it), with a notice naming why
(`workshop.shared.move_*`).

**Not covered, on purpose.** (Power pieces, pieces something stands on and actors were left out of the first slice and are phase 2k, below.) A piece with a power link that is no wire (snapped on to pass power). A moved piece is not stacked again on what it lands on (`Workshop::CheckStackItem` reads
workshop mode's placement data): it stands free. Moves across a cell's edge. A snapped neighbour is left where it is (a snap is
only where a piece was put, and the move's own transform is the friend's drop, which the friend's engine snapped). The grab
itself has not run in a game: until it has, it stays behind the switch. Known open ends of the grab, each said in the code:
Papyrus in the friend's game hears the engine's grabbed, moved and placed events for the copy; a copy deleted while the engine
holds it (the session ending, its builder leaving) is left to the engine's own cancel; a save taken while a copy is held saves
it as any copy (cleaned as every copy is on load). The rig check `sharedws-move` (opt-in, written with this change and not yet
run): the host's probe moves its sleeping bag and the VM's copy follows; a generator and a spot in another cell are refused with
their reasons and nothing moves; the VM's dev move of its copy is asked, made by the host with the steps in order and answered
applied, with benches, inventories, budgets and grids unchanged; a power piece's copy asked the same way is refused and put
back; then, with the switch on, the real Accept key picks the copy up, Cancel lets it go and asks nothing, and a carry by
turning the view and a second Accept asks the move, the host's bag ending where the VM's copy stands; last an in-session save
and a solo load on the VM (grids clean; the copy the save keeps still blocked), and a rejoin (the new copy stands where the bag was moved to). `SWS_MOVE_GRAB=0` leaves the
grab part out.


**Phase 2k: stacked, wired and actor pieces, and wires (#604).** The four things a friend could not do at the host's
settlement are now the host's game doing them for the friend; the friend's side needed only its keys let through. No new
message and no new field (protocol and session layout unchanged).

1. *A piece something stands on* (a floor under walls, a bed with a lamp on it). The host moves the piece and everything
standing on it, and on those (`StackDescendants`, linked children under the stack keyword), each with the same engine steps
(`SharedMove::CARRIED_STEPS`: no stack link cleared, because it keeps standing on the piece that carries it), to the place it
keeps relative to the moved piece (`SharedMove::Carried`: the child's offset turned by the heading's change). Refused, as a
whole and before anything moves, when more than `MAX_CARRIED` (64) stand on it, when the move would tilt the piece (only the
heading turns the stack), or when one of them is a piece the host would not move itself (`CanCarry`: the same target tests as
the piece, its 3D in, not held, not in use, not a copy or a wire, nothing snapped to it for power, and still in its cell):
`kPieceStacked`. A friend's copy carries no stack link (the protocol has none), so the friend's grab never needed a refusal for
it; the copies of the carried pieces follow through the host's moved reports as any moved piece's copy does.
2. *A power piece, or anything wired or on a grid.* For a piece a grid names or that has power links the host's steps are
`SharedMove::POWER_MOVE_STEPS`: the engine's grab, then its drop. Before it moves, each wire strung to it is taken off its ends
and the grids with the reference kept (`kPowerOut`: `Unbuild` of the wire, its ends remembered) and the piece itself is taken
off the grids (`Workshop::ExtraData::RemoveItem`, not `Unbuild`, which would unlink it from its workbench); after it stands,
the piece is on the grid again (`Workshop::ExtraData::AddItem`: its wireless links read where it stands now) and each wire is
strung again between the same two ends by the steps a friend's wire request runs (`SharedWorkshop::StringWire`), so the wire
keeps its reference (its copies keep their key and are redrawn from the report the moved-wire check sends). A piece with a power
link that is no wire (one snapped on to pass power: bound to where the pieces stand) is still refused, `kPieceWired`; that is
the part of the class not done. The friend's grab key refuses only a copy our own game finds on a grid or with power links
(`tied`, which a copy never is).
3. *A turret or another built actor.* The same steps with the actor's own placement (`Actor::SetPosition` with its character
controller, in the move's transform and again where a copy is put back) and no `MakeReferenceStatic` (an actor has no static
body to make). A settler or a companion, which are linked to the bench too, are refused by the engine's own store test as they
always were (`SharedMove::Target`; the rule no longer refuses an actor by being one).
4. *A wire.* A wire is the host's piece like any other, linked to the workbench, but the engine's scrap test refuses it (no recipe
makes it) and has no confirmation to open, so the friend's Scrap and Store keys on a copy of the host's wire ask the host at once
(`SharedWorkshop::ScrapKey::kAskWire`, `WireKeyAsk`: marked asked, then asked by the main thread once the copy is checked again),
and a scrap or a store request that names a wire is served by `RemoveWire`: the destroyed event (the workbench's scripts, and our
sink reports the wire scrapped so every copy goes), the wire off its ends' power links, the grids and the budget (`Unbuild`),
switched off and deleted, the bench counted again. A store of a wire is the same removal: there is no stored entry to make and
nothing is yielded.

The grab (`wsmode grab`) is on by default now: the rig check `sharedws-move` ran the engine's own grab on a copy (the real
Accept key, the carry by turning the view, the drop asked and applied, a cancel asking nothing) with the switch on, and
`wsmode grab off` is the dev switch that refuses it as before. The rig check `sharedws-moveclass` (opt-in) proves each of the
four on both games. Dev: `wsstack <child> <parent>` links a piece as standing on another (the rig has no placement that
stacks); `wsscrap` and `wsstore` on a copy of the host's piece ask the host.
**Phase 2 (the rest, not here).** Moves across a cell's edge, and of pieces snapped on for power (**A move.**, above, and phase 2k); a
refusal re-placing the copy from the server's kept report; repair, settler assignment and the host's settlement numbers. **Phase 3.** Items on belts and machine products shared as drops; a friend's pre-session pieces
adopted; per-workbench owners for dedicated servers.

### Our own pieces at the host's settlements are put away for the session (src/game/PutAway.h, WorkshopSync.cpp)

A friend and the host who both own Sanctuary each have their own version of it. Under the shared workshop everyone sees the host's
(its pieces are the friend's copies), so the friend's own, built before the session, would stand through them. In a friend's game,
while the shared workshop hands pieces over, each settlement the host owns (`hostSettlements`, told since 0.17.0) that is loaded has
its workshop items, and the pieces its cell holds that are linked to it, read twice a second (`PutAwayFrame`). Our own pieces from before the session in them are put away: the
scene-graph node is culled (`SetAppCulled`) and, with `bPutAwayWalkThrough`, the collision of its bodies is switched off
(`bhkWorld::EnableCollision`): the two calls `RemotePlayers` makes for a power armor frame. The collision switch is off by default:
measured on the rig, a loose object resting on a piece (a bottle cap on a generator) fell the piece's height to the floor when the
piece's collision went off, and a loose object's new place is saved, so the pieces stay solid (hidden, not walk-through) unless the
player asks for walk-through. A piece counts when `BuiltWalk::Built` says it is one our player built (not a
copy, not switched off, linked to the workbench) and it is not an actor and not one made or kept in this session (a build waiting
for the host's answer, or kept as ours because the host was away: it stands).

**Nothing saved is touched.** A piece is never disabled, deleted, moved, unlinked, given a keyword or stripped of a change record:
a culled flag and a collision switch are no part of a reference's saved state (a save writes its flags, place, links and extra
data, and the game makes the 3D and the bodies again on load). So a save made meanwhile, or a crash, holds every piece as before the
session, and nothing runs in the save hooks. A 3D made anew (a cell loaded again) is told again, by its pointer; leaving the
session, a settlement the host loses and the local switch `bPutAwayOwnSettlements` turned off show the pieces again.

A put-away piece is blocked in workshop mode's pick (`PickBlockedHook`: nothing to aim at), does not stand for the host's piece at
its spot (`OursAt`: no hole where the host's goes), and is not reported by a guest's walk (`bShareGuestBuilds`). The switch is the
friend's own, not a host rule: no protocol or session file change. The log says "put away N of our own pieces at workbench X" for
each settlement and "shown again" when they come back; the dev command `wsputaway` says the state and, with a reference and
`cull`, `collision`, `both` or `off`, hides or shows one by hand. Rig: `sharedws-putaway`.

Not covered: our own turrets and robots (actors) stand around the host's settlement in the friend's game (our own settlers made
at run time are put away, below; a plugin's settler is every game's); a loose object
resting on a put-away piece falls only with `bPutAwayWalkThrough` (freezing loose objects first is not built); the stage 2 rule (one owner per
settlement, a friend-owned settlement shown to everyone) is not here.

### Settlers at the host's settlement: a job is a request (src/game/SettlerRequests.h, common/SettlerRoster.h, WorkshopSync.cpp)

**The rule.** At a settlement the host's game runs, a friend's game assigns nothing and takes over no settler. The friend, in
workshop mode, selects a settler and gives it a bed, a crop or a guard post as in its own game; the command is kept from the
friend's game's workshop scripts and sent to the host's game as a request (`WorkshopRequestOp::kAssign`: the workbench, the
settler under its session id, the host's piece). The host's game gives the settler the job with the workshop's own script, as
its own player's command would, and the settler walks to it there; the friend sees it as it sees anything else the host's NPC
does (its normal state, NpcSync). Both players may assign. `SettlerCommand::Decide` gets the fact too: at such a settlement a
settler in the friend's workshop mode is not taken over (`kNone`), so the host's game keeps running it. The request rides on
`bSharedWorkshopEdit`: a host who lets friends edit its pieces lets them give its settlers jobs. No new setting.

**What says the host's game runs a settlement.** The friend's game has no copy of the host's workbench ownership, so it goes by
evidence (`SettlerRequests::HostRuns`, `WorkshopSync::HostRunsSettlement`): the rule hands over (a session with a host's game,
ours not the host's, `bSharedWorkshop` on), no answer has said "not the host's" for this workbench, and either an applied answer
has said it is the host's, one of the host's pieces stands there as our copy (read at most twice a second), or the host's game
named its settlers there (below). Without the hook
(below) nothing could be asked, so then the answer is no and settlers are run as before the rule. A settlement the host owns but
has built nothing at, and that no request of ours was applied at, is therefore not yet known to be the host's: its settlers are
commanded as before the rule (the friend's game takes the settler over). The first piece the host builds there, the first
applied request, or the host's game naming a settler there while it has the place loaded, changes that.

**Who the friend may command: the host's word.** Workshop mode offers Command on an actor only when the player's own game holds
it as a workshop NPC: the engine's `TESObjectREFR::IsWorkshopNPC` (id 2200856), which the general pick's filter asks, tests the
reference for one of the workshop's three allow keywords, and the menu's Command (2224973+0x3463) tests the command keyword
itself (the default object at data id 4798238, `WorkshopAllowCommand`) before `Actor::SetCommandState(true, true)`. The
workshop's scripts add those keywords to a settler in each save, so a friend whose save never made the host's settlers its own
could see them (NpcSync mirrors them) but not command them. Now the host's game says who its settlers are, and the friend's game
offers Command on those:

- The host's game (`SettlerRoster::Reporter`, every 2 s while it serves the rule): for each settlement its player owns, the
  actors it has loaded there that its own workshop mode would offer Command on (the command keyword, as the engine reads it),
  alive and enabled, linked to that workbench as one of its workshop's, not its player's current companion, under the id the
  session knows them by (a plugin's NPC, or a spawn). A settler stays named for 10 s after it was last loaded in high process
  (`SettlerRoster::GRACE`), so one at the edge of a large settlement that drops out and comes back changes nothing. It tells a
  settlement's list when it changes (`kReportSettlers`, `Protocol::BenchSettlers`: the workbench and at most 64 NPCs), an empty
  list once none are loaded there, everything again after a welcome, and "forget them all" (workbench 0) after a load.
- The server keeps the latest list per workbench (`SettlerRoster::Book`), only from the host's own game and only while
  `bSharedWorkshop` is on (outside the event budget, as the host's answers are: only a change is told, so one dropped in a flood
  stayed stale), tells the others each change (`kSettlers`), gives a joiner all of them, and forgets them all (told to
  everyone) when the host's game leaves.
- A friend's game keeps the lists. While its workshop mode is open at a settlement the host's game runs (with the give-command
  hook in), the settlers the host's game named there that our game has (NpcSync's session id to our NPC) are offered: Actor's
  `IKeywordFormBase::HasKeyword` (slot 1 of id 48089, `RE::VTABLE::Actor[6]`, a thunk at id 2200857 that takes the reference
  0x50 back) is replaced, and it answers yes for the command keyword on an offered actor when the engine says no; every other
  question, and every question while nothing is offered, gets the engine's own answer. The slot and the thunk's `add rcx, -0x50`
  are checked at load (and by `tools/addrcheck.ps1`): anything else leaves the slot alone with a warning, and Command is offered
  on the friend's own settlers only, as before. The hook reads a locked list on whatever thread the engine asks from; the main
  thread rebuilds it four times a second in workshop mode and empties it at once when workshop mode closes. Nothing is added to
  the actor, so nothing reaches the friend's save. Command is offered, and with the caravan menu's hooks in place (below) Supply
  Line and Move too (the other two keywords, 4798240 and 4798242), each a request the host's game judges. The yes answers every
  caller of HasKeyword on those actors while workshop mode is open there, not the workshop's pick alone: Papyrus and condition
  checks see it too. That is why the scope is this narrow (that workbench, workshop mode open, the actors the host named, those
  three keywords): widening it, to another keyword or outside workshop mode, needs the same limits.

Whether the friend may command a settler is the host's word; what the job does stays the host's judgement too, since every
request is checked again by the host's game (below). An actor the host named, then lost or let go, is refused there.

**The friend's side.** The engine's give-command (PlayerCharacter's, Address Library id 2233152; workshop mode's settler command
ends there too) sends the scripts' event through `TESObjectREFR_Events::SendCommandModeGiveCommand` (id 2201591) with a 5-byte
call at +0x153; everything the assignment does follows from that event in the scripts (`WorkshopNPCScript`,
`WorkshopObjectScript.ActivatedByWorkshopActor`, `WorkshopParentScript.AssignActorToObjectPUBLIC`). `WorkshopSync::InstallSettlers`
replaces that call (checked against the expected target at load, and by `tools/addrcheck.ps1`; a mismatch leaves it unpatched
with a warning, and the feature off). Read from the disassembly of 1.11.240, not run. The hook passes every command on unless
it is an assignment (`COMMAND_TYPE` 10) with a target while the rule hands over; then `SettlerRequests::OnGive` decides from
plain facts:

- not in workshop mode: the game's own (a companion's command);
- in workshop mode at a settlement not known to be the host's: the game's own, except that a settler is never given another
  player's piece (our copy of it), and our copy of another player's NPC (the host's recruit, before the settlement is known as
  the host's) is given no job at all: refused with a notice (the scripts would write the job into our save against a reference
  that isn't ours);
- a settler only our game has (not in the session's numbering): ours to assign to our own or the settlement's own pieces,
  never to a copy;
- a settler the session knows, at a settlement the host runs: never assigned here. Refused with a notice when the host's
  `bSharedWorkshopEdit` is off, when a request for that settler is still waiting, or when the piece is not the host's there
  (a piece of our own, a copy of another friend's or of another settlement's); else asked. A piece a plugin placed (a
  settlement's own bed) is asked under its own id, a copy under the host's reference.

A command kept from the scripts ends the settler's command mode a frame later (`Actor::SetCommandState(false, false)`, id
2229916, what the script's own first step reaches), looked up again by handle. The request is numbered and waits in
`SharedWorkshop::Requests` under the settler's id, so a second command for the same settler waits for the first's answer, and
it expires like any other request ("didn't answer in time"). A settler's request is no piece of the workshop keys'
(`SharedWorkshop::AskedView` leaves settler ops out): Accept on that settler (Command) goes on, and a second job is refused
where it is given, with its own notice (`assign_pending`).

**Threads.** Workshop mode's command reaches the give-command from the menu's Accept, on the UI's thread, not the main thread
(the rig's off-thread line, 2026-11-12); a command outside workshop mode (the player's activation) comes on the main thread.
On the main thread the hook decides at once, as above. On any other it can't read the requests, the session's books of NPCs or
the evidence that the host's game runs the settlement, so it reads a view the main thread sets every frame of a session
(`SettlerRequests::HookView`: whether requests are handed over, the workbench workshop mode is open at and whether the host's
game runs it, and the runtime NPCs loaded there, plus the one our player commands, each with whether the session knows it and
whether it is our copy of another player's) and the locked copy sets (whether the target is a copy). It passes the command on to
the engine at once only when every fact it can't know, and the request book's "waiting" (never known there), would give the
game's own path (`SettlerRequests::PassesNow`): a plugin's settler or a named runtime one at our own settlement, given our own
piece; anything outside workshop mode or with the rule off. Anything else (the host's settler, a copy target, a runtime settler
the view doesn't name, a workbench other than the view's) is kept from the engine and handed to the main thread
(`MainThread::Post`) with the workbench it was given at, the references held. There it is dropped if a load came between (the
load generation the repair's hand-off uses), if either reference is no longer the same form of the same base (only the piece
gone: the settler's command mode is ended, as a kept command's is), or if the host's game went meanwhile (a notice; our scripts never get a job given at the host's settlement); otherwise `OnGive` decides
as ever, and if that finds the game's own path after all (the view was a frame old, or didn't name the settler) the main
thread sends the engine's event itself (`SendCommandModeGiveCommand`, the call the hook replaced): the scripts get it a frame
later, as Papyrus gets every event some time after it is sent. So the engine's own assignment never happens for the host's
settler, and our own happens as before. `wsmode`'s settlers line counts them: `settlerPosted` (kept and handed over),
`settlerDropped` and `settlerLate` (sent to our scripts by the main thread). The rig's `sharedws-assign` and `sharedws-supply`
compare `net status offThread=` before and after the keys (MainThread::Assert's log names only a run's first off-thread call).

**The host's side.** `ServeSettler` gathers what its game finds (`SettlerRequests::Facts`) and `SettlerRequests::Refusal` picks
the first thing wrong, in this order: the workbench is not one the host owns (`not_host_owned`); the place is not loaded in the
host's game (`bench_not_loaded`: the scripts assign nothing at an unloaded settlement that the friend could see); the host's
setting is off (`not_allowed`); the settler is unknown, dead, disabled, a player's stand-in, not linked to that workbench or the
player's current companion, or not what the host's own workshop mode offers Command on (the command keyword on the actor, the
roster's test: a turret, a brahmin or anything else linked to the workbench is never handed to the script) (`no_such_settler`);
the piece is unknown, not linked to that workbench, the workbench itself, an
actor or a friend's copy (`no_such_piece`); the piece is neither a bed nor something a settler works at (`not_assignable`: the
bed resource's base value, or the keyword WorkshopWorkObject, the scripts' own two tests). With nothing wrong the host's game
runs the workshop's script through the console (`cqf WorkshopParent "WorkshopParentScript.AssignActorToObjectPUBLIC" <settler>
<piece>`), marks the settler as one its player dealt with (so its game runs it), and answers applied with the piece. The script
reports nothing back: a refusal inside the script (a settler it won't move, a job it can't hold) reads as applied, and the friend
sees the settler not go. `wsmode hold` (the dev hold on answers) is not honoured for settlers. Each request served runs a
workshop script, so the host's game serves a friend's settler requests at most four at once and two a second after
(`SettlerRequests::Pace`, per player); past that a request is refused (`failed`) without a look, counted `assignsPaced`. A
player's Command, select and Accept never come that fast; a broken or forged game's flood does.

**The answer.** `SettlerRequests::Judge` gives each reason its own notice (`workshop.shared.assign_*`); applied teaches that the
workbench is the host's, `not_host_owned` that it isn't (the friend's settlers there are its own again from then on). The
friend's game changed nothing when it asked, so a refusal has nothing to undo.

**The wire.** Protocol 76: `WorkshopRequestOp::kAssign` = 6 (not an edit: `IsEdit` false, `IsSettler` true), a `settler`
reference appended to `WorkshopRequest` (valid only on a settler op, and required there; the target must differ from it), and
two reasons at the end of `WorkshopAnswer::Why`, after `kNotDamaged` (`kNoSuchSettler`, `kNotAssignable`), and the host's settlers per settlement
(`kReportSettlers` 194 and `kSettlers` 195, `Protocol::BenchSettlers`). The settler travels in the session's numbering
(`FormTranslate`), so a settler of a plugin the other side lacks drops the request, and is left out of a list. The server
relays a request to the host's game alone, like every other workshop request.

**Not proven, and known gaps.** Nothing here was run in a game. That workshop mode's command reaches the give-command with our
copy of the host's piece highlighted is read from the code, not seen, and so is the friend's Command on a settler only the
host's game made one (the keyword answered yes on a mirror the friend's game runs no AI for). A settler the host's game made at
run time (a beacon recruit) is seen by a friend through the next section, and named by the host's game under its spawn id, so
its copy is offered Command like any of the host's settlers. Supply lines and moves to another settlement are not requests
yet: the friend's game still runs its own scripts for them, and offers them only on its own save's settlers.

**Dev and the rig.** `wsmode` ends with the settlers' line: `assignHook` (the hook installed), `assignOpen` (the workbench of
our workshop mode), `assignHostRuns`, `assignCommanded` (the actor in our player's command mode), and the counters
`assignsAsked`, `assignsNotAsked`, `assignsApplied`, `assignsRefused` (the friend's side) and `assignsServed`,
`assignsTurnedDown` (the host's), then the host's word on who may be commanded: `offerHook` (the slot hooked),
`rosterBenches` and `rosterTaken` (settlements heard of, lists taken), `rosterHere` (named at the open workbench), `offered`,
`offeredIds` (the first eight, our form ids) and `offeredYes` (the engine's questions answered yes), and the host's own
`rosterSent` and `rosterReports`. The rig check `sharedws-assign` (opt-in): Sanctuary the host's, Codsworth its settler in the
host's game only (console set-up; the VM's game does not hold him as a settler), a bed of the host's with the VM's copy; both
players walk to him, the VM in workshop mode commands Codsworth and gives it the copy with the real keys, and the check asserts
the VM's game heard him named and offers him, the request asked and nothing assigned in the VM's game (its copy's owner as it
was, and Codsworth still no settler of the VM's game), the VM's command mode ended, the host's bed owned by Codsworth, the VM's
game not having taken Codsworth over, and the VM's save clean when loaded alone. If the real Command key does not put him in the VM's command
mode the check fails there and goes on with the scripts' own call by console, so the request is still tried.

### A settler's store: its vendor faction is the friend's game's too (src/game/NpcRoll.h, Rolls.cpp, NpcSync.cpp)

**What went wrong.** A settler given a store's job (WorkshopParentScript's assignment from the store's WorkshopObjectScript,
whose `VendorType` and `VendorLevel` pick the store) is put in that store's vendor faction, in the game whose scripts ran. A
faction's `vendorData.merchantContainer` is the chest its barter menu shows: a faction per store type and level (the general
store's stand is `00062555` with its chest `001B2C15`, the armor store's another). Only the host's game ran the assignment, so
the friend's copy of the settler was in no vendor faction and its barter menu fell back to the settler's own inventory (a
0.22.2 report: the host's barter with its store's settler showed the store's stock, the friend's his own things and a few
caps; waiting, saving and loading and reassigning changed nothing). Vendors' chests stay each player's own by design (the
`vendor=` row of the kContainerChanged table: a faction's chest is trade, never shared), so the fix is the settler's faction,
not its stock: the friend barters from its own stock of that store.

**The fix.** The report of an NPC's roll (`NpcIdentity`, kReportNpcIdentity and kNpcIdentity) carries a second kind of list,
protocol 86: `kVendorFactions`, the vendor factions a plugin NPC (a settler, Codsworth) is in in the game that tells it
(`Rolls::OwnVendorFactions`: the factions with a merchant container its game says it is in, `IsInFaction`, less the ones it put
the NPC in from a report; the engine writes a store's faction into a unique NPC's own faction list, not into its reference's
changes, which `factions` lists, so there is no telling it from what its plugin gave it, and a faction the other game's copy has
from its plugin is simply in already). Every game tells it for each NPC it runs or mirrors (`NpcSync::SendVendors`, every two
seconds, when it changes, and an empty list once it told some: the settler unassigned or given another store), **whoever runs the
NPC**: the game whose scripts ran the job is the settlement owner's, and a settler a friend's game runs now would otherwise never
carry a later change. The server keeps each game's word per NPC and tells everyone the union (`settleVendor`, as the report of the
game whose word changed it, kept as the NPC's entry among the rolls while it holds something, never saved, and gone with a game
that leaves; an NPC with a roll is left to the roll's rules), a joiner with the rolls (a store given before the friend joined is
there when it joins). A spawn's own entry is still the whole list (`kFactions`: a generic settler the host recruited, whose copy
was already put in the host's factions). Each game puts its copy of the NPC in what the union has, and only the factions
with a merchant container in it that set nobody fighting (`NpcRoll::KeepVendorFactions` with `Rolls::IsVendorFaction` and `NpcRoll::KeptFromFriend`: no enemy in the faction's reactions, read as the list is learnt, and no player-is-enemy flag, so a store faction a script or a mod turned hostile is no way in either; a list naming
anything else, a raider faction that would turn a companion or a settler on us, comes only from a modified game; the rest is left out
and that player is logged once) (`NpcRoll::Decide`,
`Plan::vendor`, `NpcSync::CheckVendors`: loaded, alive, a few tries each; the console's `addtofaction`, as for a spawn's copy) and
takes it out of what it put it in once the union no longer has it, never out of one its own scripts gave it. The engine works out
which faction an NPC trades under and keeps the answer (`Actor::vendorFaction` and a timer), so a barter opened before the change
kept showing the old chest: the cache is emptied with each change (`Rolls::ForgetVendorCache`). What a game put NPCs in is taken
out as the session ends (`Rolls::UndoVendorFactions`) and, for a save made inside the session, which keeps it on the settler
(the faction is written into the NPC), after that save is loaded: the save holds a record of it (`VNDR`, `Rolls::SaveVendorRecord`,
`RemoveSavedVendorFactions`). A game that loads a save inside the session forgets the others' word, and its own was of the
world it threw away: at its world request after the load the server drops what that game said and tells it the union again
(`forgetVendorWord`), and its game tells the loaded world's afresh. A runner's roll of an NPC takes the place of a vendor list
kept for it (a leveled plugin vendor): the roll's rules hold for it. Every store type is the same list (one faction each: general, clothing, weapons, armor, drink,
clinic, bar; the three levels of a store share their type's faction, so a store's level is not in the faction or its rank and is
the stock its host's scripts put in their own copy of the chest, never told: stock is each game's own). Assignment,
reassignment and unassignment are each a change of the owning game's list, and both directions are the same code. Not covered:
a special vendor's own container (`WorkshopNPCScript.specialVendorContainerRef`), and the host's own barter, which the engine
may keep showing the previous store's chest for a while after a reassignment, as in a solo game.

**Dev and the rig.** `vendorinfo <actor> [reset]` (the cached vendor faction, the vendor factions the game says the actor is in
with their chests, what our game put it in from a friend's report; reset empties the cache), `barterinfo <actor>` (the open barter
menu's chest for that vendor, from the vendor faction the engine worked out when it opened; `menu BarterMenu hide` closes it) and `vendorsync [on|off]` (off: each game's own scripts alone, as
before 86; the rig's "before"). The opt-in rig check `sharedws-vendor` (Sanctuary the host's, Codsworth its settler, console
placement of the stores and the assignment by the workshop's own script; the barter menu opened by console, `Actor.ShowBarterMenu`):
sync off, the VM's barter shows Codsworth's own things and the host's the store's chest; sync on, the VM's Codsworth is in the host's
faction and its barter (opened before) shows the store's chest; the armor store given in its place, then both scrapped; every kind
and level in `SWS_VENDOR_STORES`, assigned and unassigned; a store given while the VM is away and found when it has rejoined; and a generic settler the host recruited (a spawn, the VM's copy under another id).

### Settlers the host's game recruited: seen by friends (src/game/SettlerSpawns.h, Spawns.cpp, WorkshopSync.cpp)

A settlement's first settlers are a plugin's references, the same in every game, and NpcSync mirrors them. A settler a
recruitment beacon brought, or one a quest moved in, is a reference the host's game made at run time: no friend's game has it,
and a runtime NPC is shared only while it fights (Spawns). So at the host's settlement a friend saw the settlers the plugin
placed and none of the ones the host recruited. Under the shared workshop's rule the host's game now shares those calm.

**Which NPC.** `WorkshopSync::SettlerBenchToShare` fills `SettlerSpawns::Facts` and `SettlerSpawns::BenchToName` decides: the
rule is in force and ours is the host's own game (`Serves`); the actor is linked as a workshop's own (the workshop item
keyword) to a settlement's workbench our player owns; that workbench is a plugin's reference (one made at run time names
nothing a friend's game has); the actor is alive, is not our player's companion (the companion handling's), carries the command keyword by the engine's
answer for the live actor (what our own workshop mode offers Command on, the roster's test: a turret, whatever its base record
says, a brahmin or any other creature the workshop holds as its own has none), and is not a robot by its live race's keyword
(Automatron's: pieces workshop mode builds, shared as the pieces are). Spawns asks for every runtime actor in high process it would otherwise
not share, after the quest-alias, encounter and radiant rules have had their say.

**The kind.** `Protocol::SpawnKind::kSettler` = 3: a `Spawn` whose `quest` field is the workbench's reference id and whose
`alias` is 0 (a decode with an alias, or with no workbench, is refused). The rule "a plain spawn names no quest, any other
kind names one" stays true, the workbench is translated like any form (`FormTranslate`), and a game that lacks it, or in which
that reference is no workbench, takes the spawn as a plain one (`SettlerSpawns::Taken`): placed as any spawn, counted as a
fight's. No new message and no welcome bytes: the settler travels in `kReportSpawn` / `kSpawned` and in the welcome's spawns.

**The limit, and why places of their own.** A game shares at most `MAX_SPAWNS_PER_PLAYER` (32) spawns, a fight's worth, and a
large settlement has twenty-odd settlers. Three ways out were weighed. A raised shared limit (64) lets a fight take a
settlement's places and the other way round, and every fight-size rule (the calm encounters' half, the frames' share, the
server's session count) is written against 32. A second book makes every reader of the book (`IdOf`, `LocalOf`, `Holds`,
`Answered`, NpcSync's session ids) look in two. So the kind has places of its own in the one book:
`MAX_SETTLER_SPAWNS_PER_PLAYER` (32) beside the 32, each entry of `SpawnBook::Ours` flagged and each kind counted against its
own maximum (`HasRoom`, `Settlers`). The server counts the same way per player and holds 32 settlers in the session beside its
128 others (`SettlerSpawns::Room`, `MAX_IN_SESSION`: one game runs the settlements), and a friend's book holds 160
(`SpawnBook::Theirs::MAX`). A full settlement takes none of a fight's places and a fight none of a settlement's.
With every settler's place taken, a further settler is not shared while calm (said once in the log, counted `settlersHeld`)
and is shared as a plain fight's spawn while it fights, as before the rule (`SettlerSpawns::OfferAs`).

**The cost.** One `Spawn` (about 45 bytes) per settler when it is first shared and in each welcome: at most about 1.5 KB more
in a welcome. The settler's states at the NPC stream's rate while the host's game has it loaded, as for a plugin's settler. Up
to 32 more actors in a friend's game at a full settlement. The server's spawn budget for a fight (a burst of 32, then two a second) is
unchanged, and settlers have one of their own beside it (`SettlerSpawns::SPAWN_BURST`, 32, then two a second): a settlement's
recruits loading as raiders attack it never spend the attackers' tokens. A settlement of twenty is shared within its burst, and
a refusal for want of a place takes no token.

**Whose word.** Only the host's own game runs a settlement, so the server takes a settler only from the host's own game
(`Player::local`) with the rule on; anyone else's report of one, and every report on a dedicated server, is passed on as a
plain spawn with a plain spawn's share. A friend's game checks the workbench again (`Spawns::Add`).

**In a friend's game.** The copy is placed and moved as any spawn's copy: not in the friend's save, run by the host's game's
states, killed when the host's game says so. Two things differ. The look that lets an NPC of our own stand for a friend's
spawn at the same spot (same base, 128 units) is skipped: a friend whose own save has a recruit there still gets the host's.
And the host's game names the settler among its settlement's settlers under its spawn id (`SettlerRoster`, the section
above): a friend's workshop mode offers Command on the copy, a job for it is asked of the host by that id, and the list is
the evidence that the host's game runs the settlement (`WorkshopSync::HostRunsSettlement`) from the first one on.

**Off switch.** The host's `bSharedWorkshop` off: nothing is a settler to share, the server demotes the kind, and what is
shared already stays until it unloads or dies.

**Limits, on purpose or not yet.** A spawn is run for good by the game that made it, so a recruit is seen only while the
host's game has it loaded and in high process: with the host elsewhere its copies go, as any spawn's. A copy is placed from
the settler's base, so a
recruit made from a leveled list can look different in a friend's game. The kind is fixed
when the NPC is first shared: a settler shared plain in a fight (no place) stays plain, and one moved to another settlement
names its first workbench until it is shared again. With the dev override forcing the mode on while the host's rule is off,
our book counts a settler where the server counts a plain spawn.

**Not proven.** Nothing here was run in a game. That a beacon's recruit carries the workshop link the moment it arrives (and
not only after the scripts' first pass) is read from the scripts, not seen; until it does the recruit is simply not shared.

**Dev and the rig.** The spawns' line of `net status` gains ` settlers: settlersOurs= settlersShared= settlersHeld=
settlersTheirs= settlersReceived= settlersVetoed= piecesKept=` (the last: turrets and robots kept out of the spawns, above). The log says `Spawns: sharing <ref> (base <base>) as <id>, our settler
of workbench <bench>` and, in a friend's game, `Spawns: player N shares <id> ..., their settler of workbench <bench>`. The
rig check `sharedws-recruit` (opt-in): Sanctuary the host's, both players walk to its workbench, the host's game makes a
settler by console (a reference of the settler's base, then `WorkshopParentScript.AddActorToWorkshopPUBLIC`: the stand-in
for a beacon's arrival). It asserts that nothing is shared before the NPC is the workshop's, that the host shares it as a
settler and the VM hears of it as one, places a living copy where the host's settler stands and takes the settlement as one
the host's game runs and offers Command on the copy, that the VM's save loaded alone holds no copy, that the VM has it again after a rejoin, and that the
copy goes when the host's settler is removed.

### Our own runtime settlers at the host's settlements are put away too (src/game/PutAway.h `Settlers`, WorkshopSync.cpp)

**What went wrong.** The section above shares the host's runtime settlers, but each friend's game still made its own at the
same settlement, and those stood beside the host's copies. Two reports, one cause: the Castle's siege held in the friend's game
(the host's run the shared one) still ran its own stage 10, which makes its Defenders at run time and makes them the Castle's
settlers, so the friend saw two sets (seen on the rig); and a recruit of the friend's own world (its own save's radio beacon at a
settlement both own) stood in the friend's game only, which the host's game never had and the host's figures never counted
(a 0.29.4 player's report: recruits of the other player's beacon not shown, not counted). MinRecruit09's refugees were the one
class done right already: the job is shared by its run and the friend's own refugees are removed as the owner's come
(`Spawns::FollowedRadiantOf`, "The Minutemen's" under Spawns).

**The decisions.**
- *Who makes the recruit*: at a settlement the host owns, the host's game, alone. Its world is the session's: its beacon, its
  daily update, its quests' stages. Each of its runtime settlers is one shared settler everywhere: a settler spawn (the section
  above) in every friend's game, named among its settlers so a friend's workshop mode commands it by request, and counted in the
  host's figures, which a friend's workshop bar shows ("The host's settlement figures").
- *A friend's game's own recruit there* (its own save's beacon, its own run of a quest stage that recruits, from before the
  session or during it): **put away for the session** (a persistent one: "No save holds one we disabled", below), not
  handed to the host. It is of the friend's own world, which the session does not play; handed over, every friend's beacon would add recruits to the host's world on top of the host's own
  roll. The other choice is the maintainer's to make (a friend's own recruit asks the host's game for one of its own, a new
  request op): not built.
- *While the host is away*: away from the settlement (in the session, elsewhere), the host's game still runs it: its runtime
  settlers stand there in its world, unloaded, and a friend's game shows them as the host's game has them loaded (a spawn's
  limit, above); the friend's own stay put away. Out of the session (the host left or never came), nothing is put away: the
  friend's world is its own, and a recruit its beacon brings there stays the friend's.
- *Leave and rejoin*: leaving shows every one of them again, standing where it was, its job and its home as its own world
  had them; back in a session they are put away again once the host's game names its settlements (every 5 s after a
  welcome). A save, in or out of a session, holds them standing (below).

**Which actor.** In a friend's game while its pieces are put away (`PutAwayActive`: the local `bPutAwayOwnSettlements`, a
friend's game in a session whose host is there and whose shared workshop is the rule), every actor our game made at run time
(0xFF......) that is linked as a workshop's own to a workbench the host's game named as its own (`hostSettlements`),
alive, with the command keyword on the live actor (a settler: what the host's game shares one by, `SettlerSpawns::BenchToName`;
a turret, a brahmin or any other creature has none), no robot (a piece), not our player's companion, and no copy of a
friend's spawn or piece and no stand-in (`PutAway::SettlerOfHost`); and of those, only a persistent reference in an
attached cell (`PutAway::SettlerEligible`: below, why). A plugin's settler is the same in every game (NpcSync runs it) and
stays. They are looked for twice a second in each host workbench's linked children and among the actors in high process
linked there.

**How.** Disabled (the reference's `Disable`): an actor's 3D culled would still think, talk, fight and be shot. Not deleted,
moved, unlinked or unassigned: its job, home and workshop link are its own world's and come back with it. One our player talks
to or commands, or one in a fight, waits for a later look (never taken out of a fight). Actor's `Disable` queues the disable
(the flag is set a moment later); a look that still sees it on gives our disable six looks (3 s) to land before asking again.
One let go before our disable landed (the session ends, its cell detaches, in that moment) stays in the book, covered by the
save and detach steps below, and is enabled as soon as the disable lands (checked before every frame's game work, in a session or
out of it). One whose disable has not landed stays listed until the next load, however long, so a late landing is still
cleared for a save and enabled. A Disable of the game's on one of our runtime actors is noted by the hook with its time; for
ten seconds, or until a look sees the flag on, that settler is neither put away nor put away again, so a game disable
queued just before ours is never claimed as ours.
Shown again (`Enable`) when its workbench stops being the host's, when it is no longer listed there as such a settler (moved,
dead, a companion now), when the session ends or the host's game goes, when the switch is turned off, and the moment it could
be unloaded (below). The world gone (a load) forgets them untouched.

**Only our own disable is undone.** One its own game's scripts switched off before we looked is never ours (we never switch
it on). For one we hold, a Disable call by anyone but us is watched where it starts: Actor's `Disable` (its vtable slot,
1.11.240's +C5D0D0, hooked: the engine's calls, and a script's or the console's on an actor not disabled yet), and, since a
script's and the console's disable read the flag first and never call it on one disabled already (seen on the rig: a script's
Disable of a put-away settler was lost and the settler stood again when the friend left), their own entry points too: the
Papyrus natives into the same flag-checking worker, `ObjectReference.Disable`, `DisableNoWait` and `DisableLinkChain`
(found by name in any case, on the type once it is linked; each native's object given its own copy of its vtable, its 0x17
slots, with `MarshallAndDispatch` wrapped, the pointer swapped atomically; set up at the first look in a session;
`DisableLinkChain` notes each reference down the chain its keyword names, as the worker walks it) and the `disable`
command's execute function. Checked again every 10 s: if another plugin has bound one of them anew or patched the command
since, the watch fails closed (`settlersScriptWatched=false`, nothing put away from then on). A
Disable of the game's on one we hold makes the disable the game's (`settlersGameDisabled=`). It is then never enabled by us
and never cleared for a save; let go, it stays as the game left it (`settlersLeftGames=`). A script of its own that enables it
again hands it back: put away again, ours (`settlersAgain=`). If the slot does not hold what 1.11.240 holds (another plugin's
hook), or the two natives or the command are not found, nothing is put away at all (`settlersReady=false` or
`settlersScriptWatched=false`, a warning): a disable we cannot tell from the game's is not ours to
make.

**No save holds one we disabled, whatever unloads.** A save writes a reference's form flags, the disabled flag among them.
Before every save (the workshop's pre-save step) the flag of each one whose disable is ours is cleared, so the save holds it
standing, and set again at the post-save message, before anything else runs (`AfterSaveSettlers`), as SaveGuard clears and
sets the temporary flag of what stands through a save. That reaches only what is in memory. A temporary reference is not kept:
when its cell unloads, what the engine keeps of it goes into the cell's stored changes (disabled flag and all), out of any
pre-save step's reach, and our handle to it dies; a save after that would hold it disabled for good. So two guards, each
enough alone:
- *Only a reference that cannot be unloaded while held is put away*: one with the persistent flag (1 << 10: a persistent
  reference stays in memory wherever it goes, its 3D alone unloads), in an attached cell. Every frame, one we hold that is no
  longer both (its quest's alias let it go, so it is temporary again; its cell detached) is let go at once, shown standing.
- *Before its cell can go*, at the cell's pre-detach event (`CellAttachDetachEvent`, kPreDetach; a cell detaches before it
  can unload, on fast travel, a door, walking out of the loaded grid), each one we hold in that cell whose disable is ours has
  its flag cleared there and then, and the next frame lets it go (`settlersDetached=`). Whatever the engine stores of it from
  then on holds it standing.
So while it is disabled by us it is persistent, in an attached cell and reachable before a save; for a save to hold it
disabled both guards would have to fail together. If the detach event cannot be watched, nothing is put away
(`settlersReady=false`). A crash, or a save loaded without the plugin, has the friend's own settlers as its own world had them.

The price: a settler that is a temporary reference is left standing, as before this change (`settlersTemporary=`, the first 16
logged: `is a temporary reference: left standing`). A beacon's recruit may be one: `WorkshopParentScript.CreateActor` places it
without forcing it persistent, so it is persistent only while an alias holds it. The Castle's Defenders are in the siege's
aliases while it runs (read from the scripts, not seen). Whether the friend's own beacon recruits are persistent is for the rig
to say; if most are not, the maintainer's option is to put temporary ones away too, with the pre-detach clear as their only
guard.

**What it fixes.** The Castle's siege: the friend's own Defenders (made at its 10, the Castle's settlers, in its aliases) are
put away as they are made, so the host's Defenders' copies are the Castle's only ones, as the host's waves are the only ones
(the siege's hold, "Settlement attacks"). A friend's own beacon recruits at the host's settlement no longer stand there, those
that are persistent. MinRecruit09's refugees made settlers at the friend's own 400 are put away by the same rule if any outlived
the follow.

**Limits.** A friend's own turrets, robots and brahmin there still stand (actors: neither the pieces' nor the settlers' rule).
Not watched: the debug console's `DisableAllActors` (a disable of ours it repeats stays ours, and is undone when we let go).
A plugin that binds Disable anew between two of the 10 s checks has its calls unwatched until the check sees it. A temporary settler of the friend's own stands (above), and so does one its quest has let go of (the Castle's Defenders after the
siege, should its aliases clear). Coming back to a settlement, one let go as its cell detached is put away again at the next
look (up to half a second standing). The friend's own world's count of that settlement (its Pip-Boy list, its own daily update)
still counts its own settlers; the workshop bar shows the host's figures. A copy of the host's runtime settler stands only
while the host's game has it loaded (the spawn rule). The Disable slot, its queue, the pre-detach event coming before every
unload, the disabled flag cleared and set around a save, and the Defenders made at the friend's own 10 being persistent, linked
and commandable as the host's are, are read from the disassembly, the scripts and the engine's data, not seen; the friend's own
siege's Post scenes after the host's 200 (Ronnie Shaw's) run with its Defenders put away, also unseen. The unit tests drive the
book's save, detach and ownership work (`PutAway::Settlers` `BeforeSave`, `AfterSave`, `Detaching`, `Drop`, `Landed`, `GameDisabled`, the same
calls `BeforeSave` and `AfterSaveSettlers` make, on a fake of the flags); that the engine writes the flags only between the two,
that the hook sees a script's Disable and that the event comes before every unload are the rig's to show.

**Dev and the rig.** `wsputaway` adds `settlersAway settlersPutAway settlersAgain settlersShown settlersWaits settlersSaved
settlersGameDisabled settlersLeftGames settlersDetached settlersGuarded settlersTemporary settlersReady settlersScriptWatched`; the log says
`our settler <ref> '<name>' (base ..) at workbench <bench> is put away for the session` (the first 16), the count per workbench
as it changes, how many were let go and why, and each cell that detaches with any of them. Rig recipes (not run; first,
the VM's `settlersReady=true`):
1. The Castle's siege with both players there (console placement to the Castle, said so): each game has one set of Defenders
   (the host's own, the VM's copies; the VM's own put away, `settlersPutAway=` the count its 10 made, `settlersTemporary=` 0
   there); then the VM leaves and its own Defenders stand again.
2. A recruit at the host's Sanctuary with the VM there: the host's game makes one (the `sharedws-recruit` stand-in: a settler's
   base placed and `AddActorToWorkshopPUBLIC`); the VM's game makes its own the same way but persistent
   (`player.cf "ObjectReference.PlaceAtMe" <base> 1 1 0 0`, then `AddActorToWorkshopPUBLIC`), which is put away within a
   second: one settler in both games, counted in the host's figures the VM's bar shows. One made with a plain `placeatme` (a
   temporary reference) is logged `left standing`.
3. A save in the VM's game while its own recruit is put away, loaded alone (out of the session): the recruit stands.
4. The VM's recruit put away, then the VM travels far (fast travel to Diamond City, or walks out until the log says the
   Sanctuary cell detached with it: `settlersDetached=` up, `settlersGuarded=` up), saves there, quits the session and loads that
   save alone, then goes back to Sanctuary: the recruit stands.
5. Two of the VM's recruits put away (`settlersScriptWatched=true`), then one disabled by a script (`console
   <ref>.cf "ObjectReference.Disable" 0`) and the other by the console (`console <ref>.disable`): `settlersGameDisabled=` up
   by 2, a `disabled by its own game too` line for each (each entry is watched on its own: `cf` reaches only the script
   natives' wrapper, `disable` only the command's hook); the VM leaves the session: both stay disabled
   (`settlersLeftGames=2`), and a save then loaded alone holds both disabled. `settlersGameDisabled=0` in every other step.

### Supply lines and moves for the host's settlers: requests too (src/game/SettlerTransfers.h, WorkshopSync.cpp)

Where a settler lives and which settlements a supply line links are the host's save's (WorkshopNPCScript, WorkshopParentScript,
the locations' links). A friend's game sending the host's settler anywhere would write it into the friend's save against a
world that isn't the session's. The maintainer's decisions: the friend sees the host's settlements in the menu, the friend's
pick is a request the host's game carries out and judges, and the Local Leader that counts is the host's (the host's game does
the work).

**The engine (1.11.240, read from the disassembly, not run).** Workshop mode's menu (2224973) offers Supply Line on the selected
actor when it carries the caravan keyword (4798240) and `Actor::GetPerkRank` (2230125, called at +0x2E54) gives our player a
rank of Local Leader (4798248); Move when it carries the move keyword (4798242) and isn't dead. Each opens the caravan menu with
its action keyword (4798244 for a supply line, 4798246 for a move). The caravan menu (`Workshop_CaravanMenu::Call`, 2225103)
lists the settlements from the engine's list of workshops (`Workshop::QAllWorkshopsArray`) through a filter (2225111, called at
+0x2F9) that keeps a workbench whose `workshopPlayerOwned` value isn't 0 (read through the workbench's `ActorValueOwner`:
TESObjectREFR's vtable 1493042, slot 1, `TESObjectREFR::GetActorValue`), that isn't the settler's own, that, for a supply
line, isn't linked to it yet (`BGSLocation::AreLocationsLinked` with the caravan link keyword 4797310), and whose workbench
carries the workshop keyword 4799854 exactly when the open one does (workshop mode passes that keyword as the list's "one of"
when the open workbench has it, else as its "none of"; its population and 2225114 tests are off for these two actions). The
pick (+0xE7) calls `TESObjectREFR_Events::SendWNPCTransferEvent` (2201647: the settler, the
location, the action keyword), and the settler's WorkshopNPCScript (`OnWorkshopNPCTransfer`) does the rest:
`AssignCaravanActorPUBLIC` for a supply line, `AddActorToWorkshopPUBLIC` for a move.

**The host's word.** The host's game tells, every 5 s when it changes, the workbench of every settlement its player owns and
its player's Local Leader rank (`kReportHostSettlements` 196 / `kHostSettlements` 197, `Protocol::HostSettlements`: at most
128 workbenches, plugins' references, ascending; none: forget them; after a load into a world where it owns none, "none" is
told once, so nobody keeps the old world's). The server keeps the latest from the host's own game
under the rule (outside the event budget, as the settlers are), gives it to a joiner, and has everyone forget it when the host's game leaves. `FormTranslate` drops a workbench
of a plugin the other side lacks.

**The friend's game.** `WorkshopSync::InstallTransfers` hooks the three calls and the value slot, each checked against
1.11.240's bytes first (and by `tools/addrcheck.ps1`), all or none: with any of them otherwise, nothing is hooked, Supply Line
and Move are not offered on the host's named settlers, and the menus show the friend's own game's settlements as before. While
workshop mode is open at a settlement the host's game runs (`hostRunsOpen`, set on the main thread four times a second):
- the perk call answers the host's rank (none until the host's game has said: Supply Line is not offered);
- inside the caravan list's filter (a thread-local flag set around the call), a workbench's `workshopPlayerOwned` reads 1 for
  a settlement the host owns and 0 for any other, the friend's own included, and 0 for the open workbench itself: that is the
  settler's own settlement as the host's game named it (Supply Line and Move are offered only on the settlers it named there,
  and it refuses any other settler and a destination that is the settler's own). The engine's filter leaves out the settler's
  own by the actor's workshop, which our copy of the host's settler lacks in our game, so without this the list held it and
  the host refused the pick (`bad_destination`; seen on the rig). Every other reader of that slot gets the engine's answer;
- the pick, for a settler the session knows, becomes a request (`WorkshopRequestOp::kSupplyLine` or `kTransfer`: the workbench,
  the settler under its session id, and the location picked in `target`), and our game's event is not sent. Our own game's
  settler there (made at run time, no session id) is refused with a notice, and so is a pick with the host's edit rule off, one
  for a settler with a request waiting, or a location our game made. At a settlement not known as the host's the game's own
  path runs, except that our copy of another player's NPC is never sent;
- a list made from the host's settlements (the filter ran while the host's game ran the settlement) is remembered until its
  pick or until workshop mode closes: if the host's game has left, or the settlement was found not to be its, by the time of
  the pick, the pick is dropped with a notice (`transfer_host_away`). Our game's event is never sent for a destination the
  host's list offered, so nothing of it reaches our save.

**The host's game** (`ServeTransfer`, paced with the jobs, `SettlerRequests::Pace`) refuses, in this order: the settlement
isn't its player's (`not_host_owned`), isn't loaded or the settler's 3D isn't (`bench_not_loaded`), edit is off
(`not_allowed`), the settler isn't a living, enabled actor linked to that workbench that its own workshop mode would offer the
action on (the caravan or move keyword on the live actor) or is its companion (`no_such_settler`), the location is no
settlement of a workbench it owns, is the settler's own, or isn't one its own menu would list from there (the workshop keyword
on one workbench and not the other) (`bad_destination`), for a supply line its player lacks Local Leader (`no_local_leader`),
or a supply line already links the two settlements in its game, either way (`already_linked`: a second provisioner on one
route would leave the route unlinked when either is later moved, while the other still walks). Otherwise it sends the
engine's event itself, as its own caravan menu would, and answers applied. The friend's game judges the answer with notices
of its own (`workshop.shared.supply_done`, `move_done`, `transfer_*`; the server's rule off reads as `transfer_off`).

**Not proven.** Nothing here was run in a game. Which thread the caravan menu's callback runs on is not known (a GFx function
handler, as the scrap confirmation's is, which the rig saw on the main thread; but workshop mode's own Accept runs on the UI's),
so its hook works on either as the give-command's does (**Threads**, above): on the main thread it decides at once; on another
it passes the pick on only when the view says it is the game's own (`SettlerTransfers::PassesNow`; a list made from the host's
settlements is always kept), else hands it to the main thread, which drops it after a load, a changed settler or location form,
or (for a list our own game made) the host's game gone, and otherwise decides with `OnPick`, sending the engine's
`SendWNPCTransferEvent` itself where that finds the game's own path. The rig check compares the off-thread count across the keys.
That the friend's menu, its own event withheld, closes as after a pick is
read (the close path follows the call whatever it did), not seen; the rig check asserts it. The friend's menu tests "already
linked" against its own world's links, so a route the host already has may be listed: the host's game refuses it
(`already_linked`).

**Dev and the rig.** `wsmode`'s settlers line gains `transferHooks transfersAsked transfersNotAsked transfersApplied
transfersRefused transfersServed transfersTurnedDown hostSettlements hostLeader hostRunsOpen listedAnswers perkAnswers
settlementsTold settlementsReports theirsKept` (below). The rig check `sharedws-supply` (opt-in, written with the feature and not run): the host
owns Sanctuary and Red Rocket with Local Leader 1 (console set-up, said so), Codsworth the host's settler at Sanctuary; both
players walk to Sanctuary's workbench; the VM in workshop mode selects Codsworth, picks Supply Line and Red Rocket with the
real keys. It asserts the VM heard the host's settlements, its list answered for the host, the pick ran on the VM's main thread
and the caravan menu closed by itself, the host's game served the supply line (a new line from Sanctuary in its game) or, when
Sanctuary had lines already, refused a second one on a linked route, the VM's game sent nothing itself, and its save is clean.

### A settlement menu our dialogue opens on another player's NPC (src/game/SettlerTransfers.h, WorkshopSync.cpp)

A friend's game runs its own dialogue on what it holds of the host's NPCs: our copy of a runtime one, the host's plugin
settler as our save has it, a friend's companion. A line that sends that NPC to a settlement would make it a settler of the
friend's save, sent to a settlement of the friend's world, while the host's game never hears of it: the rescued settler's "join my settlement" was one (fixed by leaving `REDialogueRescued` out of the roll's
factions, `NpcRoll::Shared`).

**What the records say (Fallout4.esm and the add-ons, read, not run).** Every dialogue, scene and script that sends an NPC to a
settlement does it through one Papyrus call, `WorkshopParentScript.AddActorToWorkshopPlayerChoice` or
`AddPermanentActorToWorkshopPlayerChoice`, which opens the same caravan menu as workshop mode's Move
(`OpenWorkshopSettlementMenu(Ex)`: `Workshop_CaravanMenu`, 2225103) and whose pick is the same `SendWNPCTransferEvent`
(2201647, +0xE7) with another keyword (`WorkshopAssignHome`, `WorkshopAssignHomePermanentActor`); the NPC's WorkshopNPCScript
(`OnWorkshopNPCTransfer`) does the rest. Nothing else of the game's moves an NPC to a settlement. The WorkshopParent lines
conditioned on `WorkshopNPCFaction` (000337F3) are of two kinds: those that ask the faction to be 0 (a recruit's "come live at
my settlement"), which our copies never pass because the roll gives them the faction, and a few (0010CBB0, 0010CBBA,
0010CBC0) with no script fragment and no scene, which do nothing. Taking the faction off copies would open the first kind, so
it stays. What is left: the plugins' NPCs the host's game made its settlers whom the friend's own save can still recruit (a
vendor, a rescued named NPC, a synth child), a friend's companion dismissed "to a settlement", and any add-on's line of the
same shape.

**The rule.** The caravan menu's pick, whatever its keyword, is never our game's own for another player's NPC
(`SettlerTransfers::OnPick`): our copy of another player's runtime NPC (`Spawns::CopyIdOf`), a settler the host's game names at
its settlements (`SettlerRoster`, under the shared workshop) unless it is our own player's companion, or a friend's companion
(`Companions::FollowsFriend`; `SettlerTransfers::Theirs`). Our own companion stays ours to send home: `FollowersScript.DismissCompanion`
opens the menu (`OpenWorkshopSettlementMenuEx`, or `AddPermanentActorToWorkshopPlayerChoice`) before `ClearCompanion`, so our
Followers aliases still hold it at the pick (`Companions::Ours`), and our Codsworth or Dogmeat goes where we send it even
though the host's game keeps its own at Sanctuary. The event
is not sent and the friend sees `workshop.shared.send_theirs`; workshop mode at a settlement the host's game runs asks the
host's game as before. The topic still shows (refusing the pick covers every line, an add-on's too, without a list of
INFOs to keep up), and the line's own script goes on: `AddActorToWorkshopPlayerChoice` waits for a workshop that never comes
and its callers ignore what it returns. The same hook, off the main thread, passes the pick on at once only when the view
(`HookView`, which now names those NPCs) says it is our own NPC (`PassesNow`); otherwise the main thread decides.

**Not covered.** A plugin's NPC the host's game made its settler but doesn't name (the shared workshop off, or its settlement
not loaded at the host lately) still goes where the friend's dialogue sends it, in the friend's save alone. A line's other
changes to the copy (its "new settler" flag, a command state) stay in the friend's game and touch nothing of the host's.

**Dev and the rig.** `theirsKept` on `wsmode`'s settlers line counts the picks kept, and each is logged with the NPC, the
location and why. Not run in a game; the steps are in the pull request (a friend asks the host's named settler, recruitable in
the friend's own save, to live at one of the friend's settlements: the notice shows, the settler stays where the host's game
has it in both games, and the friend's save holds no new settler).

## Settlement damage and repair (src/game/WorkshopDamage.h, WorkshopSync.cpp, Destructibles.cpp)

**The ask.** Raiders wreck the host's generator. The friend's copy of it should look wrecked too, and only then; and a
friend who walks up to it in workshop mode and presses Repair should get it repaired, in the host's game, for the
settlement's materials. Before this, each game rolled its own damage on its own copy (the destructibles sync above leaves
references made at runtime alone), so a copy could stand wrecked beside a whole original or the other way round, and Repair
on a copy was swallowed with every other edit of one.

**Whose damage it is.** A piece's damage is its builder's game's say alone. Every game reports the damage of the pieces it
built and never of a copy; in the shared settlement every piece is the host's (a friend's build there is the host's piece), so
the flow is host to friend and a friend's game never decides the damage of a host piece. With the shared rule off each
builder says its own, and the others' copies show it.

**What a piece's damage is.** Two things the engine keeps on the reference: its health (an extra that exists only once the
piece was damaged, and is dropped by a repair) and its destroyed flag (bit 23 of the form flags), which is all workshop
mode's Repair goes by (`Workshop::ItemNeedsRepair`, for anything but an actor). A crop has no destruction stages and is
only ever flagged. `Destructibles::PieceStateOf` reads both. Nothing new is saved by the builder; a friend's save made in a
session keeps its copies with their damage until its load removes them (Settlement power, "The copies a save holds").

**The builder's game says.** `WorkshopDamage::Reporter` tracks our own standing workshop items (runtime references linked
to a workbench with the workshop item keyword, no wires, actors or copies) whose base has destruction stages or that are
flagged destroyed, found by the same sweep that finds powered pieces. It reads each every 0.5 s and sends what changed, and
all of them when a player joins, after a load, and every 30 s (128 entries a packet): the server keeps none of it, so the
snapshot is what covers a friend who joined, arrived or got the copy after the damage. A piece that is scrapped, stored,
adopted or disabled drops out; one that drops out while we had said it damaged is tracked again when it is back, whatever
its state, so a repair made meanwhile is still told.

**Copies show it and nothing else.** `WorkshopDamage::Mirror` keeps the last word for each (builder, their reference), the
key the power mirror uses, so a moved piece keeps its damage. Every 0.5 s it compares each loaded copy with that word
(`PlanFor`): a copy less damaged is wrecked to it (`Destructibles::WreckPiece`: the health, the flag and the look of the
stages that health passes, with the engine calls the destructibles sync already uses, and no explosion, debris script or
report of ours), a copy more damaged is mended (`Destructibles::MendPiece`: the engine's own
`BGSDestructibleObjectForm::ClearDestruction`, what workshop mode's repair runs first), and one damaged differently is
mended and then wrecked. A copy that isn't loaded waits; the word is kept for when it is, and for a copy made later.

**A friend's own hit on a copy.** The engine has no veto for an object's damage, so a copy hit by its own game's raiders or
its own player's stray shot does take the hit, and is put back at the next look (half a second at most). That is the "never
applies damage of its own" the design asks for, done as detect-and-revert; nothing of it is reported, since a copy is never
tracked. A copy that won't take its builder's state is tried at most 6 times a minute (`MAX_SHOWS`), then left until the
word gets better: a report that says the builder's piece is repaired, no longer destroyed or less damaged starts the
copy's count again, so a copy left wrecked by the cap is mended as soon as the host repairs the piece (a lower health
does not: in an attack in both games it would mend and wreck the copy twice a second). At most 4 copies are changed a frame (`MAX_SHOWS_PER_FRAME`): an explosion
that wrecked forty copies is put back over ten frames, each look going on from the copy the last one stopped at.

**A copy its own game's damage took away.** A destruction stage can switch a piece off (its record's disable flag). The
builder's piece taken away so is no longer told (it is read only while it stands), but a copy taken away by its own game's
raiders while the builder's piece stands would be gone in the friend's game. The mirror still reads such a copy
(`Destructibles::TakenAwayByDamage`: off, its health past a stage that takes it away, not off for a model swap of ours or
for any other reason) and, once a show has mended it and the builder's word doesn't take it away too
(`WorkshopDamage::BringsBack`), switches it back on. Our engine marks a piece it takes away deleted as well when it does
that to a barrel (seen on the rig); a copy deleted so is left gone (logged once a piece, `lost=` in `wsdamage`): switching
a deleted runtime reference back on is nothing the engine is known to take. It is back when the copies are made again, at
the next load.

**Repair.** In workshop mode the Accept key on a wrecked piece is Repair. On a copy of the host's piece
(`WorkshopDamage::OnAccept`) the press is swallowed as before and, when the copy shows destroyed, sent as a
`WorkshopRequest` with the op `kRepair` and the piece named as a scrap names it (the builder's own reference). The copy can
be highlighted for that: `Workshop::CanSelectPlacementRef` (hooked) lets a wrecked copy be picked, and every other key on
it stays swallowed. One press, no cost box: the friend's game doesn't know the host's workbench, and the answer says how it
went. The host's game checks it again (`WorkshopDamage::Refusal`: the workbench is the host's and loaded and was opened
once (it has its workshop data, which the first opening makes and the save keeps), `bSharedWorkshopEdit` is on, the host
isn't in another workbench's workshop mode, the piece exists, is a piece built at that workbench (made at runtime: never one
the settlement came with), is loaded, isn't busy with another request, and is destroyed), then works out the cost as
vanilla does (each line of the piece's recipe times the game setting `fWorkshopRepairComponentMult`, 0.1, rounded down, one
at least: `RepairCost`), takes it from that workbench (`Pay`: spare components first, the thing itself, then junk that
scraps into the component, the junk with the fewest parts first, the leftover parts put back as loose items; nothing is
taken unless all of it can be) and runs the engine's own `Workshop::Repair` on the real piece. The host's reporter then
tells the mended state to every copy, the friend's included: the friend's game repairs nothing itself and pays nothing.

**Refusals**, each a notice on the friend's screen: the host's setting off (said at the press, without asking, once the
friend's game knows it, and by the host's answer otherwise), the workbench lacking the materials (`kNoMaterials`), the piece
needing no repair in the host's game (`kNotDamaged`: a stale copy, mended by the next snapshot), the piece gone, the piece
busy, the host busy (a save in progress, another workbench open), a workbench the host never opened ("the host must open
this settlement's workshop once", and the host is told so once), and anything else as "couldn't repair". A second press
while one is asked says so and asks nothing.

**Limits.**

- Only the settlement's own workbench pays: no supply lines, no host's pockets, no friend's pockets. Vanilla's own repair
  draws on supply lines too.
- Turrets and other actors are out: their health is an actor's, synced as NPCs are, and Repair on a turret copy is still
  swallowed.
- Pieces the settlement came with (plugin references) stay on the destructibles sync above, which never mends.
- Partial damage is mirrored, but only a destroyed piece can be repaired, as in vanilla's workshop mode.
- A piece whose stage takes it away, or whose cell unloads in its builder's game, isn't read until it is back; its
  copies keep the last word. A copy its own game's damage took away is brought back as above, unless that game also
  deleted it: then it is gone until the next load.
- A friend's save made in a session keeps the copies with their damage (the destroyed flag, the health, a wreck's model):
  the next session's mirror puts them right, and a solo load removes them as their cells load; a save from before the
  saved-copies record has its copies kept (strays) as wrecked as they were.
- A copy with a replacement model is off for about a tenth of a second while the model loads, as in the destructibles
  sync.
- If the engine leaves a paid piece wrecked (not seen; it would be a piece with no stages to clear) the answer is
  "failed", the log says so, and nothing is refunded.
- The recipe lookup (`Workshop::GetRecipe`) reads a map the engine fills from every recipe at the game data load
  (`Workshop::InitItemRecipeMaps`, on the load thread's MainStatus stage 2) and again at each game reset, not when
  workshop mode first runs (read statically): a host who just launched the game can price a repair.

Message: `kReportWorkshopDamage` 190, `kWorkshopDamage` 191: playerId (u32, stamped), a count (u8, 1 to 128), then per
entry a reference (u32, runtime range only), a flags byte (bit 0 destroyed, bit 1 a health follows; any other bit refuses
the packet) and, with bit 1, the health (f32, finite, 0 to 1.0e7). `WorkshopRequestOp::kRepair` is 5 (4 is a move's),
`WorkshopAnswer::Why` gains `kNoMaterials` and `kNotDamaged`. Protocol 73.

Dev: `wsdamage` (counters), `wsdamage <ref>` (a piece's health and destroyed flag as the engine has them, whether its base
has stages, and for a copy what its builder said), `wsdamage mirror on|off` (off: copies left as our own game has them, the
kill switch for the mirror), `wsdamage repairs on|off` (off: the host's game refuses friends' repairs, as with its setting
off), `wsdamage wreck <ref>` (a piece of ours flagged destroyed with its health at 0, for a test that can't shoot one down)
and `wsdamage cost <ref>` (what a piece of ours costs to repair, each line as count x component / its loose item, and
whether its workbench can pay). The rig check `sharedws-repair` (opt-in): the one-way set-up, the host's generator wrecked
(the host's injected gunfire, or the dev wreck when the generator has no stages or outlasts the magazine; the report says
which), the VM's copy wrecked within seconds; a refusal with repairs off (the real Accept key on the copy: asked, refused,
copy still wrecked, the host's bench untouched); the materials refusal when the host's bench can't pay as it stands (a
WARN that it wasn't exercised when it can), the cost then put in the bench by console; then the real repair (the host's piece and the VM's copy whole, the host's bench down by the cost, the VM's bench and inventory
unchanged); the VM shooting its own copy and the copy put back while the host's piece never changes; a VM that rejoins
after the host's piece was wrecked again sees its new copy wrecked; grids clean after an in-session save and a solo load.

## A friend's pieces count in your settlement (src/game/ResourceMirror.h, WorkshopResources.cpp, WorkshopSync.cpp)

Crops, water pumps, turrets and generators a friend built count in your settlement's food, water, defense and power,
as they do in theirs. Before, a friend's piece was a copy that counted only in its builder's game (a copy is linked to
no workbench: see "Settlement power"). It still is: this mirrors the numbers, never by linking a copy, putting one on a
grid or telling the workshop scripts of it.

**How the game counts.** A settlement's numbers are actor values on its workbench (`resourceFood`, `resourceWater`,
`resourceSafety`, `resourceBed`, `powerGenerated`, `powerRequired`). Found on the rig (2026-11-04, Sanctuary, `wsres`
dev commands), with three vanilla crops, a placed crop, water pump, bed and small generator linked to the workbench:

- The workbench's recount (`RecalculateResources`, run as pieces are built, scrapped, assigned or powered) sets each
  value's base to the sum of every linked piece's value, and its damage modifier to minus the sum of the pieces that
  can't produce now: food base 2.00, damage -2.00 (four unassigned crops at 0.5), water base 3.00 (the pump needs no
  worker), beds base 1.00 damage -1.00 (unassigned), power base 3.00. So it is the engine, not a script, that zeroes
  an unassigned crop: its `CanProduceForWorkshop` condition, summed over the pieces, gave exactly the workbench's
  numbers for every kind (`wsres sum`).
- It leaves the permanent and temporary modifiers alone: +5 food (permanent) and +3 water (temporary) came through
  the recount, a workshop mode visit and a piece placed and linked.
- The Pip-Boy's workshop data (`PipboyDataManager::workshopData`) and the workshop scripts (`GetValue`: the daily
  update's production, `GetTotalFoodRating`, `GetTotalWaterRating`, safety) read the value with both modifiers: the
  Pip-Boy said Food 5, Water 3, Defense 4, PowerGenerated 5 with modifiers of those sizes on. Beds are the
  exception: the Pip-Boy's Bed is the base alone (a temporary +1 left it at 1, a base +1 made it 2), and the daily
  update reads `GetBaseValue` for a settlement's beds as well as `GetValue`.
- Modifiers are written into the save: a save with +5 food on, +15 in memory, then a load: +5.

**What is sent.** Each game tracks its own pieces that count for anything (made at runtime, linked to one of its
workbenches as a workshop item, standing, no copy; `TrackOwnResources` every 2 s) and polls them once a second
(`ResourceMirror::Reporter`): each one's value of each kind if the engine's test says it produces now, else nothing,
as its own recount counts it. A change goes at once, all of them every 30 s and to a joiner, a piece whose cell isn't
loaded as last sent. A piece that is no longer one of ours (scrapped, or disabled, deleted or unlinked with no scrap
report, which a script may do) goes once as counting for nothing, so the friend's total leaves it out though its copy
stays. The reports go reliably; one the full send queue refuses goes again at the next poll as its piece counts then
(`Reporter::Unsent`), so a gone piece's one word, which no later snapshot names, is never lost. When the builder's own
world goes (a load in session, a death's reload, a new game, or the main menu opening: a `coc` from it starts a world
with no load or new-game message), every tracked piece that counted is forgotten and sent once as counting for nothing
(`Reporter::WorldGone`), and the pieces the new world has are found and sent again (no piece is looked for while the
main menu is open). A look can't tell a piece gone with its world from one whose cell isn't loaded (both name nothing),
so without it a friend's game counted a builder's pieces from before a new game until the builder left (seen on the rig,
2026-11-04). A reload of a save with the pieces in it takes them out of the friend's numbers for a moment, until they
are found again (up to 2 s once their cell is loaded). Per piece, not per workbench: a friend's game counts only the pieces it has a copy of, so a piece both saves hold (two saves with one past: no copy is
made, `OursAt`), another friend's twin of it, or a guest's building from before the session that the host's rules
don't share never counts twice or out of nothing.

**Caps.** One piece counts for at most `Protocol::MAX_RESOURCE_PIECE` of each kind: 10 food, 100 water, 50 defense, 10
beds, 200 power made, 50 power taken, over the biggest vanilla piece of each (the PRPS of Fallout4.esm and its DLCs: a
greenhouse planter's 2 food, an industrial water purifier's 40 water, a missile turret's 15 defense, a double bed's 2,
the interior fusebox's 100 power, the Institute's beam emitter's 20 power taken). A message whose value is no number,
negative or past 100000 is dropped; a value past its kind's cap is read as the cap, so the server relays it capped
and the friend's game keeps it so. A workbench holds at most `ResourceMirror::MAX_BENCH` from each friend, and from
all of them together: 500 food, 2000 water, 1000 defense, 200 beds, 2000 power made, 1000 taken, past what an honest
settlement reaches within the build limit (40 industrial purifiers make 1600 water). A value under 0.001 counts for
nothing.

**What is applied.** Each game sums what friends' games say, over the copies it has, at the workbench each copy was
reported at (`ResourceMirror::Tally`), and once a second makes what it has added to each workbench equal that sum
(`ResourceMirror::Applier`), on the value's temporary modifier (`WorkshopResources::AddToBench`; scripts' `ModValue`
writes the permanent one, the recount the base and damage). What it added it alone knows and takes off:

- before every save (`kPreSaveGame`, the first step and one of its own, `WorkshopSync::BeforeSaveResources`), put back
  after it (`kPostSaveGame`, or 5 s after the last hush if no word comes; a second save before the first is over keeps
  it off until both are). Taken off, it is all of what was added however small, so no remainder is saved. What
  couldn't come off (no such workbench then), or all that is on should the hush throw or not run, is written in that
  save's co-save record `RSRC` (`ResourceMirror::SaveRecord`, made fresh for each save, never an earlier one's), and a
  load takes what its record names off again;
- when the friend leaves (at once), and all of it when the session ends;
- at a load (all of it off before it), or a new game from the main menu (no word before it): what was added to the
  old world's workbenches is forgotten, and a friend's pieces count again as their copies are found after it. One clear
  for each, never both (`Applier::ForgetWorld`): after a load, only what the save's `RSRC` record names comes off (what
  the take-off before the load couldn't reach was the old world's, and the save sets the new one's); on a new game, what
  is still on a workbench of the same ID (an engine that didn't set it back), and no record is read. Neither takes a
  value off unless the workbench's temporary modifier still holds all of it, nor ever more than it holds, nor anything
  from a modifier at 0 or below (`ResourceMirror::TakeOffHeld`), so no clear of ours leaves the modifier below 0, raises
  it, or leaves a save a value it didn't hold. From a load's start to its new world's clear nothing goes on
  (`Applier::BeforeLoad`): the load's clear forgets what was on without looking, and a load longer than the save/load
  hold's 60 s lets frames run before it, which could otherwise have put values on the new world's workbenches that the
  clear forgot while they were still on, for the next save to keep. Should the session's own after-load work not run
  (an earlier step threw), the clear is done at the end of the load's message all the same, so the block never outlasts
  the load. The main menu ends a world too, and a `coc` from it starts the next with no message at all: when it is seen
  (open, or opened since the last look), what each workbench still holds of ours comes off as on a new game, the rest is
  forgotten, and nothing goes on while it is open (`Applier::MainMenu`). It is looked at before anything goes on, before
  a save's hush, before a load and as the session ends, so none of those takes the world before's values off a
  workbench that no longer holds them and leaves a save a negative one. It doesn't end a load's block or a save's hush.

  The limit: the new-game clear can't tell our value from another's on the same modifier. Should the engine set it back
  and something else (the engine, a quest's start-up script, another mod) put at least as much on before the new game's
  first frame, ours is taken out of theirs. Vanilla's workshop scripts write the permanent modifier, not this one, and a
  new game's settlements are not yet set up then, so it isn't expected; the rig's new-game check says whether a new
  game sets the modifier back at all (if it does, the take-off is never needed).

Not beds: a modifier on beds would show in the scripts' `GetValue` as beds the settlement doesn't have in the Pip-Boy
or in the daily update's count. They are sent and kept, and put on no workbench (`ResourceMirror::APPLIED`).

**A settlement's quest objectives** (src/game/WorkshopObjectives.h, QuestSync's `KeepWorkshopObjectives`). Sanctuary's
"build beds, water, food and defense" (Min01 1000, 1200, 1300, 1400) and Nuka-World's outposts (DLC04MQ04 300, 310, 320)
are counted by each game on its own workbench (`WorkshopParentScript.UpdateWorkshopObjectivesSpecific`, on every workshop
event there): the rating's `GetValue`, or `GetBaseValue` for the beds (the only objective in the game's files that reads
the base), through `Quest.ModObjectiveGlobal`, which completes the objective at its target and then sets its done stage
(1010 for the beds), a stage every game takes. Sanctuary's four go on counting after it (`rollbackObjective`), and
`ModObjectiveGlobal` takes the completion back while this game's own count is short. So a friend whose game took 1010
from the host's five beds had it completed, then built a bed of their own, and their game's count (1 of 5) reopened it,
with `bAllObjectivesComplete`, which Preston's and Sturges' wrap-up lines wait for (Nexus, 0.29.x: both players had to
build five beds). Food, water and defense read `GetValue`, which the mirror fills, so they reached the target in both
games; beds can't be mirrored (above). With the shared workshop the friend's own count at the host's settlement is 0 for
every kind, and anything that moves it (their own pieces from before, a build counted before the host's game takes it
over) reopens any of the four the same way. Nuka-World's three never roll back, but their done stage doesn't complete
them either: in a friend's game that took it they stayed shown.

The rule: the done stage decides, as the session shares it. In a session, an objective of `KEPT` (from the game's files:
tools/questscan.ps1 -WorkshopObjectives) whose done stage is done here and which reads shown and open is completed
(`setobjectivecompleted`, asked again after 10 s while still open, 3 times in a row, then one warning for the session;
one that read completed is asked for afresh at its next rollback). Whenever one more of the quest's objectives is met
here, by that completion or by a friend's done stage, Min01's script looks at its objectives again
(`Min01Script.HandleWorkshopEvent`, which sets `bAllObjectivesComplete`): a stage set from a friend runs no workshop event
here, so a friend's game that took the last done stage (1410) kept the flag false and never had Preston's wrap-up line
(rig, 2026-12-07). Whichever game's own count
gets there first meets it for everyone; nothing is added to any count, so the settlers' beds, the Pip-Boy and the daily
update stay each game's own, the reason beds aren't mirrored. Counting a friend's beds where the objective reads them
was the other way, and isn't possible without the base value, which those read too. Limits: a rollback still shows
"Build beds 1/5" for a moment before it is completed again; in a session where each game builds its own pieces, beds
count per builder (three of the host's and two of a friend's meet nothing; five of either meet it for both); out of a
session the game's own count is vanilla's again. Not kept: the objectives whose done stage completes them and that never
roll back (the attacks' defense, MinRadiantOwned06/07, RRR04, the Castle's): the stage settles those in every game; the
uncounted ones (no target global: Min03's artillery, MinRecruit06, MQ206's parts), which nothing takes back; and Far
Harbor's DLC03FarHarborS01Defend 0, whose done stage, the attack's start, its 150 sets too when the attack comes before
the defense is built. The rig repro is tools/rig/repro/sanctuary-beds.sh.

Trade-offs and limits:

- A friend's piece counts only while we have its copy (its report placed, its workbench loaded here once); copies are
  forgotten at a load and counted again once found.
- Settlers and their jobs aren't shared: a friend's crop counts in our food only when their settler works it in their
  game (their game says it produces), and our settlers can't work their crops.
- A friend's generator counts in our power numbers, not on our grid: it lights nothing of ours (see "Settlement power").
- Happiness, population and supply lines are each game's own.
- At a settlement the host owns, with the shared workshop on, a friend's game puts none of this on its own workbench:
  the figures there are the host's, shown as told (see "The host's settlement figures").
- A piece whose base was made at runtime (`ReportRef` never shares one) has no copy anywhere, so it counts only in its
  builder's game. A Machinegun Turret placed with `wsreport place` was one (its templated record gives the actor a new
  base); whether one built in workshop mode is too is not checked yet.

On the rig (2026-11-04, Sanctuary, both directions, pieces placed with `wsreport place` and linked with `wslink`):
the host's water pump (3) and small generator (3) showed in the VM's game as temporary +3 water and +3 power on its
workbench and as Water 3 and PowerGenerated 3 in its Pip-Boy; the host's unassigned crop and bed (the engine says they
don't produce) added nothing; the host scrapping the pump took the VM's water to 0 within 3 s. The VM's pump and
generator did the same in the host's game (Pip-Boy Water 6, PowerGenerated 6: its own 3 and 3, and the VM's). Saves
in session on both took the values off for the save and put them back; loading those saves in session showed them
again once the copies were found, and out of session showed none (temporary 0 for every kind). The VM leaving took the
host's to 0 at once, and the VM's own to 0 with the session.

Message: `kReportWorkshopResources` 77, `kWorkshopResources` 181: playerId (u32, stamped), a count (u8, 1 to 128), then
per entry a reference (u32, runtime range only), a mask (u8, bits 0-5: food, water, defense, beds, power made, power
taken) and a float for each bit set (finite, above 0, at most 100000). An entry with mask 0 says the piece counts for
nothing now. Protocol 59.

Dev: `wsres state` (counters, and what is on each workbench), `wsres av <ref>` (a workbench's or piece's values: value,
base, permanent, temporary, damage), `wsres sum <bench>` (its pieces as its recount sums them, beside its own values),
`wsres can <ref>` (the engine's test on a piece), `wsres pip [text]` (the Pip-Boy's workshop data), `wsres mod <ref>
<value> base|perm|temp|damage <delta>`, `wsres find <text>` (buildable objects by name).

## The host's settlement figures (src/game/WorkshopNumbers.h, common/BenchNumbersBook.h, WorkshopSync.cpp)

At a settlement the host owns, a friend sees the host's figures: power (made and in use), food, water, defense, beds,
people and happiness. The host's game is the only one that counts that settlement. Before, a friend's workshop bar
there showed what the friend's own save counts for its own copy of the settlement, with the worth of the copies of
the host's pieces put on top ("A friend's pieces count in your settlement"): never the host's settlers, crops worked
or happiness.

**What the bar reads.** Read in 1.11.240 (static only): the workshop-mode bar is filled by 2225013, which resolves the
open workbench and makes thirteen plain 5-byte calls to the engine's `Workshop::Get*(workbench)` getters (an int each):
power made, food, water, beds, safety, population, happiness, the food, water, safety and beds ratings (0, or negative:
shown red), the happiness target less the happiness (the arrow) and the power rating. It then sets the bar's Scaleform
members, only those that changed. It runs on menu events (2224975, 2224981), not every frame. (2225003, taken for the
bar in the investigation, is the selected piece's info card and is left alone.)

**The host's game** (`WorkshopNumbers::Reporter`, `NumbersFrame` in WorkshopSync.cpp), while its `bSharedWorkshop` is
on, reads once a second what its own bar would show at every settlement its player owns (the engine's list of every
workshop, data 4797403, what `Workshop::QAllWorkshopsArray` 2194992 returns; loaded or not; the same getters,
`WorkshopResources::ReadFigures`) and tells the session those whose figures differ from what it last told, all in one
message: at most one a second. After its welcome and after each load it first says "forget them all" and then tells
every one again; a settlement that is no longer its player's is told once as such. Every 30 s it tells them all again,
so a message lost to a busy second is made up for (the server passes on only what differs, so friends hear nothing of
it). With the rule off it tells "forget them all" once and reads nothing.

**The server** (`BenchNumbersBook`) takes them from the host's game alone and only with the host's `bSharedWorkshop`
on, keeps the last figures of each workbench (not in the session file), passes on what changed to the others, sends a
joiner all of them after the settlement owners, and tells everyone to forget them when the host's game leaves. A
dedicated server has no host's game: nobody's figures are anyone else's.

**A friend's game** keeps what it was told (`WorkshopNumbers::Heard`). While it holds figures for a workbench, that
settlement is the host's, and:

- its workshop bar there shows the host's figures: the bar's thirteen calls are hooked (`InstallNumbers`,
  `write_call<5>` each) and answer from the figures for that workbench (`WorkshopNumbers::Shown`: the counts as told,
  a rating as -1 where the host's bar shows the figure short and 0 otherwise, the arrow as the host's target less its
  happiness), and the engine's own getter for every other workbench;
- nothing is written to the friend's workbench. Its actor values stay its own world's, so none of the host's figures
  can reach the friend's save, and nothing the friend's game counts can write over them between the host's updates;
- the worth of the copies of the host's pieces is no longer put on that workbench (`WorkshopNumbers::WithoutHosts`
  takes the workbench out of the mirror's totals; what was on it is taken off by the mirror's own rule). The friend's
  own world's count of that settlement is then only what its own save holds, and it shows nowhere in workshop mode;
- entering workshop mode there says the figures once as a notice (`workshop.shared.figures`,
  `WorkshopNumbers::Announcer`), so they are seen even where the bar is not hooked.

With no figures (the first second after joining, the host away, the host's rule off) the friend's game shows its own
world's figures and mirrors the copies' worth as before, and says nothing.

**Safety.** The thirteen call sites are checked first (each must be a call to its getter): all thirteen or none, with
a warning and the notice alone when the game's code differs. A hook returns an int and changes nothing in the game.
The list of workshops is read with a null and size guard (above 2048 entries: a warning, no figures). Off switches: the
host's `bSharedWorkshop = 0` (nothing is told, every hook passes through) and dev `wsnumbers bar off`.

Trade-offs and limits:

- The Pip-Boy's workshop list is unchanged: it reads each workbench's actor values through the Pip-Boy's own data, and
  on a friend's game shows that game's own count for the host's settlement (now without the copies' worth). Writing
  the host's figures into the friend's workbench would change it, and would put them in reach of the friend's save
  and of the friend's own recount; not done.
- The bar is refilled only when the engine refills it (its menu's own events, not every frame): a change in the
  host's game shows on a friend's bar at its next refill, not the second it arrives. `wsnumbers` shows what is held
  at any time.
- The friend's own world's daily workshop update still runs for its own copy of that settlement, on its own values. It
  shows nowhere in workshop mode and drives nothing shared: settlement attacks are the host's alone ("Settlement
  attacks").
- The host's figures are whole numbers as its bar shows them, negatives as 0, counts capped at 65535, happiness at 100.

Message: `kReportBenchNumbers` 192 (the host's game to the server), `kBenchNumbers` 193 (to every other game): a count
(u8; 0: forget every workbench's figures; at most 64), then per entry the workbench (u32, a plugin's or the game's own
reference, never a runtime one), flags (u8: bit 0 the host's settlement; bits 1-5 the figure its bar shows short: food,
water, defense, beds, power), power made, power in use, food, water, defense, beds and people (u16 each), happiness
and the happiness it is heading for (u8 each, 0 to 100). An entry without bit 0 says the settlement is not the host's
(any more): its figures are 0 and it is forgotten. Protocol 74.

Dev: `wsnumbers [<bench>]` (this game's role, the hooks, the counters, and for that workbench or the open one: the
figures a friend's game shows or the host's game tells, whether they were told, whether the mirror is on it, and this
world's own count), `wsnumbers bar on|off` (the bar's hooks answer or pass through). The rig check `sharedws-numbers`
(opt-in; console placement and SetOwnedByPlayer): with Sanctuary the host's the VM holds the host's figures; the host
builds a generator, a machinegun turret and a bed and the VM's figures are the host's again, figure for figure, with
no mirror on the VM's workbench; the VM's workshop mode there says the notice once with the host's figures and the
bar's calls are answered; after the scraps the VM's figures are the host's once more.

## Status (2026-10-09)

Protocol VERSION 86 (86: a player's status names the NPC they are in a conversation with, `PlayerStatus::talkingTo`, a new field last on kReportStatus and kPlayerStatus, so one conversation per NPC, whoever starts first owns it, see "One conversation per NPC"; and a plugin NPC's vendor factions, `NpcIdentity::kVendorFactions`, a new flag in kReportNpcIdentity and kNpcIdentity: a settler given a store is put in its vendor faction in the other games too, see "A settler's store" under Shared workshop, no new message ids, no welcome bytes; 85 is refused at the hello; 85 (see Protocol.h); 84: each rack weapon says which rack holds it in its owner's game, `RackWeapon::rackBase`, `rackX`, `rackY` and `rackZ`, new fields at the end of each entry of kReportRackWeapons and kRackWeapons: its base and its place, so another game shows the weapon only where a rack of that base stands at that spot, see "Weapons on weapon racks", no new message ids, no welcome bytes; 83 is refused at the hello; 83: an NPC's gear report says what its own reference carries besides, `NpcEquipment::modsRead`, `actorMods`, `frame` and `modsChanged`, new fields at the end: the mods on the NPC itself (a robot's parts from the robot workbench; the first runner's build is the session's, kept by the server) and the power armor frame it is in, see "Mods on the NPC itself" under NPC gear, and the weapons a player's own weapon racks show, kReportRackWeapons 200 and kRackWeapons 201 (`RackWeapons`: the whole list each time, passed on and not kept), shown in the other games as copies nobody can take, see "Weapons on weapon racks", no welcome bytes; 82 is refused at the hello; 82: a storage container the host's game kept can be given back, the host's game says a workbench it listed is no longer storage it keeps (kReleaseStorage 198, `StorageRelease`) and the server tells every game with a kStorageOwners entry whose ownerId is 0, no welcome bytes, session file layout 46, see "Shared storage" under "Shared world"; 81 is refused at the hello; 81: a game's time scale says how its own player is paced in it, `TimeScale::playerFactor`, a float last on kReportTimeScale and on each row of kTimeScales, so a friend slowed alone has a stand-in, and NPCs, whose legs keep to the ground they cover, no new message ids, no welcome bytes, see "VATS and the time scale"; 80 is refused at the hello; 80: a death can name the player whose blow it was when that is not its reporter, `ActorDeath::killerId`, a new field at the end of kReportDeath and kActorDied, no new message ids, no welcome bytes; 79 is refused at the hello; 79: a health report carries the sender's health maximum for the NPC after the fraction, `ActorHealth::maximum`, no new message ids, no welcome bytes, see docs/HEALTH-SYNC.md; 78 is refused at the hello; 78: a radiant's start says how the job was given in its owner's game, `RadiantStart::intro`, a new byte at the end of kReportRadiantStart and kRadiantStarted, no welcome bytes; 77 is refused at the hello; 77: a shot carries where its shooter aimed as it left and which projectile their gun fires, `Shot::heading`, `pitch` and `projectile`, three new fields at the end, a player's own gunshots only, no welcome bytes, see "Weapon fire"; 76 is refused at the hello; 76: a friend's work on the host's settlers in the shared workshop, `WorkshopRequestOp` `kAssign` 6, `kSupplyLine` 7 and `kTransfer` 8 with `WorkshopRequest::settler`, the host's settlers and settlements told (kReportSettlers 194, kSettlers 195, kReportHostSettlements 196, kHostSettlements 197) and a settler made at run time shared as a spawn of its own kind (`SpawnKind::kSettler`), no welcome bytes, see "Shared workshop"; 75 is refused at the hello; 75: 72, 73 and 74 together, made side by side on separate branches (a friend's move, settlement damage and a friend's repair, the host's settlement figures), nothing of its own: `WorkshopRequestOp` `kMove` 4 and `kRepair` 5, `WorkshopAnswer` reasons `kPieceWired`, `kPieceStacked`, `kNoMaterials` and `kNotDamaged`, message ids 190 to 193; 74 is refused at the hello; 74: the host's settlement figures, kReportBenchNumbers 192 and kBenchNumbers 193, `BenchNumbers`: what each settlement the host owns shows in its workshop bar, told by the host's game on a change and at most once a second, kept by the server and told to the others and to a joiner, no welcome bytes, see "The host's settlement figures"; 73 is refused at the hello; 73: settlement damage and a friend's repair, `kReportWorkshopDamage` 190 and `kWorkshopDamage` 191, a `WorkshopRequestOp` `kRepair` (5), `WorkshopAnswer` reasons `kNoMaterials` and `kNotDamaged`, no welcome bytes, see "Settlement damage and repair"; 72 is refused at the hello; 72: a friend's move of the host's piece in the shared workshop, a fifth `WorkshopRequestOp` (`kMove` 4: its target as a scrap's, with the position and rotation its copy was put down at), `WorkshopAnswer` applied with the piece moved, or refused with the new `kPieceWired` and `kPieceStacked` or `kOutOfReach`; no new message ids, no new fields, no welcome bytes; 71 is refused at the hello; 71: a friend's store of the host's piece in the shared workshop, a fourth `WorkshopRequestOp` (build, wire, scrap, store: 0, 1, 2, 3) with its target as a scrap's, `WorkshopAnswer` applied with the piece stored, or refused with `kNotAllowed` or `kPieceBusy`, the scrap's and the store's own, and the host's `bSharedWorkshopEdit` says whether friends may scrap or store the host's pieces there, no new message ids, no welcome bytes, see "Shared workshop"; 70 is refused at the hello; 70: a quest stage carries the globals its script decides by, `QuestStage::globals` in kReportQuestStage and kQuestStage and a tail of per-stage globals in kWorldState, no new message ids, see the Quest stages row; 69 is refused at the hello; 69: VATS and time, kReportTimeScale 83 and kTimeScales 138, `TimeScale` and `TimeScales`, who is in VATS, each game's time multiplier and the host's group VATS speed, see "VATS and the time scale"; 68 is refused at the hello; 68: a friend's scrap of the host's piece in the shared workshop: the host's `bSharedWorkshopEdit` in the welcome, the byte after `sharedWorkshop`'s and before the host's id (`SessionRules::sharedWorkshopEdit`, on by default: friends may scrap the host's pieces there), a scrap as a third `WorkshopRequestOp` (build, wire, scrap: 0, 1, 2) with its target, the host's piece, last on `WorkshopRequest`, and `WorkshopAnswer` applied with the piece scrapped, or refused with `kNotAllowed` or `kPieceBusy`, the scrap's own, see "Shared workshop"; 67 is refused at the hello; 67: the shared workshop, the host's `bSharedWorkshop` in the welcome, `SessionRules::sharedWorkshop`, a byte after 64's `groupDifficulty` (on by default), the host's own game's player id in the welcome after it, the welcome's last four bytes (`Welcome::hostId`, 0 on a dedicated server), and a friend's build or wire at a settlement the host owns as a numbered request the host's game performs on its own pieces and answers, kReportWorkshopRequest 81 and kWorkshopRequest 185 (`WorkshopRequest`: the number, build or wire, the workbench, a build's object, spot, rotation and scale, a wire's two ends as the host's references) and kReportWorkshopAnswer 82 and kWorkshopAnswer 186 (`WorkshopAnswer`: the number, whose, applied with the piece made or refused and why), see "Shared workshop"; 66 is refused at the hello; 66: settlement attacks are the host's, kReportSettlementAttack 88, kReportSettlementOwner 89, kSettlementAttack 188 and kSettlementOwner 189 (`SettlementAttack`: a settlement's workbench, the attack quest, its location, phase and outcome; `SettlementOwner`: whether a settlement is the host's), see "Settlement attacks"; 65 is refused at the hello; 65: one owner per companion, kReportCompanion 80 and kCompanionOwner 184 (`CompanionReport`: an NPC the sender's Followers aliases hold now, or let go of; `CompanionOwner`: whose it is, with `CompanionState` free, owner, held for one who left, or full), see "Companions: one owner each"; 64 is refused at the hello; 64: the host's `iCatchUpXp` and `iGroupDifficulty` in the welcome, `SessionRules::catchUpXp` and `groupDifficulty`, two bytes after `sQuests`' (past 100 and 200 they are 100 and 200), see "Catch-up XP" and "Group difficulty" under Party; 63: a spawn's kind, `Spawn::kind` a byte last on kReportSpawn and kSpawned (plain, a quest actor, a random encounter's actor), see "Random encounters shared calm" under Spawns, the twin refusal for quest actors alone, and a line's speaker may be a spawn id (`Line::speaker`, `IsActorRef`), which the server takes from the game that shares the spawn alone; 62: the host's supply lines at a friend's builds, kReportBenchLinks 79 and kBenchLinks 183 (`BenchLinks`: a workbench and the workbenches the keeper's supply lines link to it), see "The host's supply lines"; 61: a spawn names the quest alias that created it, `Spawn::quest` and `alias` last on kReportSpawn and kSpawned, see "A quest alias's creatures" under Spawns, and the server refuses another game's report of an alias a live spawn names; and a player's choices at a quest's terminals, kReportTerminalChoice 78 and kTerminalChoice 182 (`TerminalChoice`: a row of src/game/TerminalRules.h, its value and the choice's age), see "Quest terminals"; 60: with bSharedStorage the host's workbenches are viewed from friends' workshop and crafting menus, no message of its own; 59: what each player's workshop pieces count for in their settlement, kReportWorkshopResources 77 and kWorkshopResources 181 (`ResourceStates`: per piece a mask and a float for each of food, water, defense, beds, power made and power taken that isn't 0), see "A friend's pieces count in your settlement"; 58: the host's `sQuests` in the welcome, `SessionRules::quests`, a byte after `sLegendaryDifficulty`'s (an unknown value is `story`): with `sStory = shared`, `safe` shares the quests src/game/QuestFilter.h SAFE holds too, see the Quest stages row; 0.11.2's 57 is refused at the hello; 57: one roll per leveled NPC for the session, docs/SHARED-ROLLS.md: the host's `sNpcLevel` and `sLegendaryDifficulty` in the welcome, a byte each after the limits, each game's difficulty and legendary multiplier last on its status, and kSessionWorld 177 with the session's NPC level and legendary multiplier; the server keeps plugin NPCs' rolls for the session's life and counts their deaths, kRollLives 178, each death a new life and a new roll; a joiner's rolls packed, kNpcIdentities 179; and, in the same number (57 was not yet released), what the session keeps as a player's own building in the world their game plays sent to them once their record after the welcome or a load says whose world it is, kOwnWorkshopItems 180 (its lost pieces marked `WorkshopOp::kLost` 2, read only there), and their game's answer naming what its world lacks, kReportWorkshopGone 76, both laid out as kWorkshopItems, see "A piece its builder's world lost goes for everyone"; session file layout 42: each built piece's character after it and the lost pieces, `EncodeKeptWorkshopItems`, written only when a session has either, a 41 file still read; 56: a hit on a copy is a numbered request answered by the game that runs the NPC, `ActorHealth::seq` and `playerId` on kReportDamage and kActorDamaged, `DamageAnswer` on kReportDamageAnswer 75 and kDamageAnswer 176, and damage sent to the runner alone, docs/HEALTH-SYNC.md; 28 adds who reported a quest stage to kQuestStage, 29 the sender's clock to player states, to NPC states their owner's graph's direction and a dog's gait, and kReportSpawn and kSpawned for NPCs made at runtime, 30 whether a claimed NPC is essential to kClaimActors and the frame a player left parked to their status, 31 a line's recording (info, response number and voice type) in place of its topic, 33 a mirrored NPC's gait, 34 kRename and kRenamed, and names of 32 UTF-8 characters, 128 bytes on the wire, 35 a hello's load order, kRequestLoadOrder and kLoadOrder; 47 the next release's branches together, which took 36 to 46 for their own test builds (44 was a trial bundle's): the session's plugin table and kPluginTable (36), items given by dropping them: kReportDrop, kClaimDrop, kDropRecord, kDropPlaced, kDropGone, kDropList (37), a power wire's shape on a workshop item (38), LooksMenu skins and overlays on the face (39), kReportDamage and kActorDamaged for damage over time (40), kReportObjectHold, kReportObjectRest, kObjectHeld and kObjectRested for loose objects moved by hand (41), the host controls kHostCommand, kRequestHostInfo, kRemoved and kHostInfo (42), pings of what is under the crosshair, kPing 56 and kPinged 156 in place of 18 and 120 (43), the Minutemen's settlement requests shared by their run: kReportRadiantStart, kReportRadiantStage, kRadiantStarted and kRadiantStage (45), and whether workshop pieces are powered: kReportWorkshopPower and kWorkshopPower, see "Settlement power" (46); 48 the menu a player is in (PlayerStatus::menu); 49 the host's session rules in the welcome (SessionRules); 50 the next release's branches together, which took 51, 52 and 54 for their own test builds: world traps, kReportTrap 64 and kTraps 164 (51), destructible objects' damage, kReportDestruction 34 and kDestructions 137, see "Destructible objects" (52), and a leveled NPC's roll and a spawn's factions, kReportNpcIdentity 67 and kNpcIdentity 167, see "Shared NPC AI" (54), and, with no test build of its own, kPlayerReloaded 160: the others told a player loaded a save, so their games send their radiant runs going again (RadiantSync)); 55 0.10.0's changes together, one number for the release: shared storage, kReportStorage 68, kViewStorage 69, kReportStorageShort 70, kStorageSettle 71, kStorageContents 168, kStorageOwners 169 (each owner with the claim's log index), kStorageRefused 170, kStorageCaughtUp 171, kStorageReversals 172 (the session file's), welcome flag bit 32 and why a world request is sent, `WorldRequest::reason` (a load or a gap asked again), last on it; gifts through a container: the container a drop lies in, `DroppedItem::holder`, and welcome flag bit 64; kPlayerHit and kPlayerDamaged may name no attacker (0) for an NPC the sender's game can't name on the wire, where such a hit was dropped before: FormTranslate keeps it, and the victim takes it when the sender is near, see "Deaths that end"; and when an NPC state was sampled on its owner's clock, ActorState::sentMs, see "Shared NPC AI"; and whose world a drop record speaks for, `DropRecord::character`, last on it; power armor lent between players, kBorrowFrame 72, kLendFrame 73, kReturnFrame 74, kLoanAsked 173, kFrameLent 174, kFrameReturned 175 and PlayerStatus flag bit 64 (lends), see Spawns; an autosave as a player goes down, the host's `bSaveOnDown`: welcome flag bit 128, the flag byte's last). The sections below record each review as it was written.

### Trust review of the 0.6.2-0.6.3 changes (2026-10-09)

What a peer can now send that it could not before, and what checks it on the way in:

- `Line.topic` (a form id with an NPC line). Server: one line per 250 ms per player on top of the event budget, decoded with the bounds-checked Reader (`AtEnd` required). Hearer: the id must resolve to a `TESTopic`, the speaker must be our own copy within 1400 units, repeats within 5 s are dropped and at most 3 lines show per 3 s; the console command is built from two integers only (`{:08X}.say {:08X}`), so no text from the wire reaches the console. Residual: a friend can make an NPC near you say any topic in the game, and topic infos may carry script fragments; that is the same trust a co-op friend already has by talking to NPCs and shooting in your world. Off unless `bExperimentalVoiceLines = true` (a line said as the hearer starts talking to that NPC can leave them held in dialogue). The old `bVoiceLines` key is ignored: the ini shipped it on from 0.6.3 to 0.8.6-rc2 and players keep their ini across updates, so reading it would have turned voicing back on for them. Since protocol 31 (0.8.7) the topic is gone and so is the Say: a line names its recording (`Line.info`, `Line.response`, `Line.voiceType`; the decoder takes info and response only together, a voice type only with them, and none from the runtime range). The hearer plays it only for the game's own infos and voice types (Official.h), from a path it builds itself (the plugin's file name and the voice type's editor ID must each be one plain folder name, src/game/VoicePath.h) and only if the game has that file; no text from the wire reaches a path, the console or a script. Residual: a friend can make you hear any of the game's own recorded lines in any of its voices near their speaker, which is no more than talking to NPCs does.
- Hotkeys: the Alt/Ctrl/Win chord check reads the local keyboard only.
- Dev commands (`turnto`, `frames`, `say`): dev channel only, which is off by default and token-protected (docs/DEV-CHANNEL.md).
- Frame-time stats: local counters, nothing on the wire.

### Who may change your world (0.8.6-rc3)

The server is a relay with budgets; it has no copy of the world to check against. So each game also
judges what a friend's game says happened in it, by its own state. The game-free rules are in
`src/game/RemoteEdits.h` (tested in `tests/RemoteEditsTests.cpp` and, end to end through the real
server, in `tests/ServerWorldTests.cpp` under "host authority").

"The host's game", on the server and in each game, means the one connection the server counted as the host: from this
machine, with the host's identity and the run's host token (see Server above). Every rule below that trusts the host's
game trusts that connection, and `Welcome::hostId` names it.

| Message | Who may send it | Server check | Receiver check | In the session file |
|---|---|---|---|---|
| `kActorDied` | the player running the actor (anyone for an actor nobody runs) | owner only; a known death is dropped; a joiner's budget of 60, 2 a second, and all joiners' of 120, 4 a second (the host's own game has none; refused or repeated deaths cost nothing; a joiner who leaves keeps theirs for when they come back as themselves, and one who comes back as someone new still shares the joiners'); from a joiner's game, only within 32768 units of where another game that ran the NPC last had it (`kActorStates`), and a corpse's place only within 32768 units of where the reporter is or was before they last changed place in the 30 s before (`DEATH_REACH`, `nearLately`); a death with no place of an NPC no other game ran has nothing to judge it by and is believed; each kind of refusal logged once a connection | a unique or essential character dies only if the reporter was, or now is, within 8192 units in the same cell or worldspace (`DeathReports`, `KillsOurCopy`), with a shared story too unless the report is the host's game's (`DeathReports::Book::Live`). A report from someone who seems nowhere near waits 2 s for their position, which can come after the death, then is refused for good. A death the session replays (on joining, after loading a save) names nobody, so in our own story its characters stay as our save has them; with a shared story it kills them (the host's world is the session's). The body is moved only within 4096 | yes, so a death the server dropped is never replayed |
| `kReportSpawn` | any game, of an NPC it made at runtime | a free spawn id only (one taken is answered with its owner); 32 a player at once, 128 in the session, a budget of 32 and 2 a second; the base must be a plugin's form and the place in the world. Nobody but its owner may claim, release, move or fire it, or hit a stand-in with it; its death is believed from the owner and a player fighting it | a copy only near our player, its owner's stand-in beside it, of a non-unique NPC that is no stand-in's base; 2 a frame, 128 at once | no: it is in no save but its owner's |
| `kExplosion` | any game, of what its player or an NPC it runs set off, only what the server is sure to pass on (`RemoteEdits::ReportGate`) | the reporter's position must be known and the explosion within 8000 units of it in 3D, or of another player in that cell or worldspace (an NPC's blast beside a friend, far from its own game's player); a joiner's own budget of 16, 4 a second (kept across rejoining, as for deaths; no window after a shot or a throw), and all joiners' together have room for every seat's at once; relayed reliably | within 6000 units of us, or beside an NPC our game runs, in our cell or worldspace, and the explosion's radius in (0, 1024] (`RemoteEdits::SetOff`). It goes off beside us and our companions too: it is what kills the enemies there in our game; with friendly fire off it hurts neither, nor does what it leaves (`FriendBlasts`, see below) | no |
| `kDestructions` | any game, of a plugin's destructible object (a car, a barrel) | the reporter's position must be known and the object within 16000 units of it, in the same space (where the session first had it, once it has: a report names where its object stands, a relay doesn't); the event budget; a plugin's reference, a health in [0, 1000000]; only news (lower health, or destroyed) is kept and relayed, and kept for good; each player's share of the table; `explode` with any news, from whoever reports it (no window, and not the explosion budget: a stage comes once), within a budget of its own of 64 at once, then 64 a second per joiner; past it the stage is relayed with nothing going off | a destructible object of ours, not an actor; only a lower health than ours is taken (a wreck is never mended); an explosion only for a stage our copy passes now, through `ApplyExplosion`'s checks; a catch-up sets nothing off | yes (layout 34) |
| `kReportTrap` | a game that has the trap loaded | its position must be known and the trap (where the session has it, once it has it) within 16000 units of it, in the same space, for a spring, 1024 for a disarm or a take; the event budget; a plugin's reference, a state of 1 to 3 and a place in the world; first kept, then only a take (after a spring or a disarm); past the session's table size or the player's share, dropped | done only to a trap of ours that is armed and settled; set off as it went only within 3 s and 512 units of where theirs was, else spent quietly | yes |
| `kActorStates` (NPCs) | the player running the actor | owner only | an NPC a friend's game runs is moved to where their game has it (from a cell we have not loaded, or after it went far) only while our copy of the friend is within 1500 units of that spot: a companion walks with them. This goes for every NPC their game runs, so a settler their game moved far from them runs its own AI here until they come; in the own story, our story's characters are not switched on by a friend's game | no |
| `kPlayerDamaged` | the game whose NPC (or player, with friendly fire) hit the victim's stand-in | a known victim, not the sender; no hit by a dead NPC, a spawn only from its owner; within 32768 units of the victim, in the same space, either of them as they are or were before they last changed place in the 30 s before (`HIT_REACH`, `nearPlayerLately`; refusals logged once a connection); at most 500 a hit and 1500 a second per reporter | taken when our copy of the NPC is here to see, or the reporter is within 20000 units; never from a reporter we can see is farther than 32768 units in our cell or worldspace, whatever the hit names (`PlayerHits::Judge`, `kFarOff`) | no |
| `kRevived` | a friend helping a downed player up | a known player, not the sender, whose last status says they are down (`PlayerStatus::downed`), and the helper within 2048 units of them in the same space (`HELP_UP_REACH`, as for hits); refusals logged once a connection | taken only from a friend whose stand-in is within 2048 units of our player in our cell or worldspace (`DownRules::HelpFromBeside`), and only while we are down: each help-up uses one of our revives | no |
| `kKillMove` | the game that runs the attacker (its player, or an NPC it runs) | the event budget; an NPC attacker only from its owner; a victim not dead, within 4096 units of the reporter where another game that ran it last had it (`KILL_MOVE_REACH`); an actor id, never the attacker, and a plugin file's idle | played only on our copies of both, loaded, alive, within 1024 units of each other and in no pair already; the victim's death waits at most 8 s for it | no |
| `kRackWeapons` | the player whose racks show the weapons | the event budget; at most 64 entries, each a dropped item's checks | a copy only of a weapon (`RackShare::Receivable`), never anything else a list names, within 6144 units of us | no |
| `kNpcIdentity` | the player running the NPC | owner only; the first runner's report stands (a later runner's is ignored) until the NPC dies, nobody runs it or that player leaves; an actor id, a level of at most 1000, slots only with the NPC it was placed as, at most 32 factions, none 0 or twice | only for our copy of an NPC another game runs, while we mirror it: a roll only when ours is leveled, was placed as the same NPC and every one of the roll's NPCs is one our lists can give; factions only on our copy of a friend's spawn, never PlayerFaction or our companion's; 3 tries; a plugin NPC's vendor list (any game's word) only the factions with a merchant container, a store's, that are nobody's enemy (`NpcRoll::KeepVendorFactions`, `NpcRoll::KeptFromFriend`), so no game puts a companion or a settler in a hostile faction | no (a plugin NPC made their roll goes into our save as it) |
| `kContainerChanged` | anyone | at most 30000 changes per player in the session; at a container a player built, a take by anyone but its builder (or the host's own game) no more than the session has there (`BuiltStock`), else refused, and no emptying from a game | a settlement's workbench and our own companion are left alone (LootScope: per player, counted in `perPlayer=`), and so are vendors' chests (`vendor=`); a friend's take at our player's own storage (a home's or a settlement's container, `IsStorage`) that no game keeps takes no more than the session put there (`stashKept=`); only an item an inventory holds is ever added; other containers follow friends, a container a player built by its piece's key (BuiltHolders) | yes |
| `kReportPickup` | any game, of an item lying in the world (or a plant) its player picked up | the event budget; a plugin's reference, once in the session (the first picker kept), at most 15000 per player; a place, when given, is an interior cell or a worldspace and a position in the world (else the report is dropped); the sender stamped as the picker (`RefPickedUp::playerId`), the place passed on as said. Not judged by distance here: a pickup kept through a lost link (LinkOutbox) comes after its picker has moved on | live only with the picker's last state within 2048 units of our copy of the item, in the same space, or of the place their game said when we have no copy (`RemoteEdits::PickupNear`); otherwise taken as a catch-up's: no weapon or armor (`pickupsFar=`). Personal and quest items stay, and per-player loot leaves every pickup alone | yes (the picker too, never sent their own) |
| `kReportStorage`, `kViewStorage`, `kReportStorageShort`, `kStorageSettle`, `kReleaseStorage` | the hosting game (a listing, a shortfall, a container given back); any game (a view, a settle) | the rule on and the event budget; a container is given back only by the server's local player and only one it keeps (anything else does nothing), and a viewer's move there in the 10 s after is refused, never numbered; a listing only from the server's local player, at most 1024 stacks, its changes added from its number on (clamped to the log); a view only of a kept container that isn't stale, at most 8 viewers each, and only from a player whose last world state is settled (else answered closed); a shortfall only for a numbered take of that container by a player (never one by nobody), answered once (and the take corrected in the log to what was there); a settle only one per world request, for the last one, once that world state has gone: it undoes in the true copy only the sender's own numbered moves at a container another game keeps, up to the log's length, each once until a later settle says their world has it (none from before the claim), a put undone no more than the book holds while fresh, numbered as a change by nobody and counted against the settler's share of the container log, all of a settle or none of it (past it the player stays unsettled); a first claim takes back out of the true copy what friends put in it before, net (no more than everyone's moves added or the listing holds); its late moves at most 2304, budgeted as moves, only at the container the player viewed last; a friend's container change at a kept container is budgeted first (2304, 500/s; refusals the same; views 16, 8/s), is refused while their settle is pending, then needs their view and must be held (and the item mappable to the host's plugins), else it is refused and never numbered | the owners only from the server; contents only for the container we view; a refusal only undoes a move of ours still on its way, or one this world reported as ordinary loot as the container was claimed (once: the report is forgotten); a `kStorageCaughtUp` only settles when it names our last request and the ledger waits for nothing; nothing is ever done on our player after a load or a rejoin | the owners and the moves undone, whatever the rule (layout 38 when there are any; owners come back stale) |
| `kReportDrop` | any game, of an item its player dropped | the giver's welcome first; a known base and count 1..32767, mods and name within the wire's caps, the place in the world; within 16384 units of where the giver is, in the same space, or was before they last changed place (a door, a load, a fast travel) in the 30 s before (`nearLately`; a giver who never said where they are is near nothing; refused to the giver only, logged once a connection); 1024 lying in the session, 256 a player (past them refused to the giver only), one report per nonce | a copy only of an item whose base and every mod this game has, and only what a drop gives (`DropBook::Receivable`: an inventory item, not a key, a note, a book or a bobblehead, never an NPC, a projectile or an explosion; `ItemCopies::InventoryObject`), within 5000 units of our player, 2 a frame; it can't be picked up without the server's grant | yes |
| `kClaimDrop` | anyone, of an item lying about | kTake: the first claim wins, the rest are told who has it; kGiveBack: only the taker | our player takes only a copy of ours, only after the grant, as their own Take; a copy scrapped in workshop mode is claimed the same way | yes |
| `kDropRecord` | each game, of its own world | at most 4 a second (the last one is answered too); another session's counts as empty; a player's own drops and takes only | | no |
| `kWorkshopItem` | anyone | caps of 20000 built and 20000 scrapped; a piece of the world itself is kept moved once, where its last mover put it (an earlier move by someone else goes, `WorkshopStore::Report`), so a joiner gets one spot | the anchor must be a workbench (`anchorRefused`); scale clamped to [0.1, 10]; a scrap must be buildable, unscripted, not a quest or enable-parent item, in the same space and in its build area: while some of the area's volumes are not loaded, a scrap outside the loaded ones waits (`scrapRefused`, `scrapDeferred`; a waiting scrap is tried again as cells near it attach, so `scrapDeferred` can stay above 0 until a player walks there); a wire's shape must be numbers, its ends within 4096 units of its middle, its slack in [0, 2] and its thickness in (0, 16] (the item is refused whole), and a wire without one is not drawn (`unplaceable`); a moved piece of the world itself moves only the receiver's own one, and only one linked to that workbench as its workshop item, of the same object, and at a settlement the receiver's player owns in their save only from the host's game, or from a friend whose stand-in is at that settlement (within 16384 units of its workbench or in its build area, now or in the 30 s before: `RemoteEdits::Trail`), judged as the live report comes, or, while the workbench's cell isn't loaded here, when it is applied, by where they were when it came (made if it still can't be judged: only a check that failed refuses one); the session's catch-up of such an edit is made unless this game refused that very edit live this session (`ownRefused`, and a scrap likewise, `scrapRefused`; `worldEditsRefused` counts both); one carried into another cell goes into that cell here too, as the mover's own drop took theirs (`Workshop::MakeReferenceStatic` hands it to `TESObjectREFR::MoveRefToNewSpace`; `WorkshopSync::MoveAcross`, `movedOwnAcross`), once that cell is attached here; a newer move of such a piece, another player's or our own player's, drops an older move of it still waiting here for its cell, and a newer scrap drops anything of it waiting, but a move never drops a scrap (`WorkshopApply::ForgetOlderOf`, `olderForgotten`); the newer move takes the place of the older mover's in the shares, whether they are connected or not | yes |
| `kWorkshopResources` | anyone, of their own pieces | the event budget; 1 to 128 entries, each a reference from the runtime range, a mask of the six kinds and a finite value above 0 and at most 100000 for each (else the message is dropped), each read as at most its kind's `MAX_RESOURCE_PIECE`; the sender stamped | counted only at the workbench of a copy we made of that player's piece (keyed by builder and their reference), never for a piece of our own or of the world; at most 8192 pieces kept; each friend's sum at a workbench, and all friends' sum, at most `MAX_BENCH`; on a workbench's temporary modifier, taken off before every save and when they leave; no beds | no |
| `kWorkshopPower` | anyone, of their own pieces | the event budget; at least one entry, each a reference from the runtime range and a state of 0 or 1; the sender stamped | shown only on a copy we made of that player's piece (keyed by builder and their reference), never on a piece of our own or of the world; at most 8192 pieces kept; shown without the game's power events, so no script of ours runs on it | no |
| `kWorkshopDamage` | anyone, of their own pieces | the event budget; 1 to 128 entries, each a reference from the runtime range, a flags byte with no unknown bit and, when it says so, a finite health of 0 to 1.0e7; the sender stamped | shown only on a copy we made of that player's piece (keyed by builder and their reference), never on a piece of our own, of the world or an actor; at most 8192 pieces kept; a copy that won't take the state is tried 6 times a minute at most; shown without an explosion, a debris script or a report of ours | no |
| `kReportObjectHold`, `kReportObjectRest` | the player moving the object (the first to grab it; after a let-go the thrower until it rests, or whoever grabs it next) | a plugin's reference only; a hold within 512 units of the holder, angles within 8 rad, finite; a rest in the world, in one cell or worldspace, at under 5000 units a second (none at rest); refused while another player holds it (`ObjectMovers`); 20 holds a second a player, a rest budget of 24 and 6 a second (kept across rejoining) | a loose object of ours (`Movable`: loose form type, physics body, no quest alias, nothing SaveGuard, Spawns or WorkshopSync places, not in workshop mode), within 8000 units of us in the same space; a hold drawn only within 2500 units of the holder's stand-in, a rest only within 4096 units of where our copy is; never one in our player's hands; every pose finite and in the world before it is written, velocities capped | no: a move is over in seconds, and each game's save keeps where its own copy lies |
| `kHello.appearance` | each player, of themselves | passed on as sent | placed only when it is one of the two settlers or our own `iPuppetBaseForm`; otherwise our default | no |
| `kReportQuestStage` | any game, of a shared quest its player moved on (the chooser decides for both); a timer's stage (src/game/StageRules.h HOST_TIMERS) the host's game alone | `StageAuthority::Judge`: none of a plugin that isn't one of the game's own, a developer's quickstart (a kDebug row), the opening's, a quest each game fills its own way (QuestFilter's per-game) or a radiant's (those go by its run); a joiner's new stages within a budget of 1024 and 2 a second (all joiners' 2048 and 4; a repeat costs nothing; the host's own game has none); refusals logged once a connection; the event budget and each player's share of the table | QuestSync's: a stage it doesn't share is dropped, a far one offered or deferred, a lock, a payment, a wait for a hostile scene, the opening held back | yes, and what a session file holds that no game reports is left out on load |
| `kReportRadiantStart`, `kReportRadiantStage` | the game whose player runs the radiant; a settlement attack's run the hosting game alone (`RadiantRules::Begins`) | a settlement attack's start or stage from any other game is refused (`StageAuthority::TakesRadiantStart`, `TakesRadiantStage`); the event budget; the sender stamped as the run's origin | RadiantSync's: the host's game declines another game's settlement attack run; a run's stages are set only for the run this game follows | no |

Hits, help-ups and deaths are judged by where each player's game says its player is: the server has nothing else.
So a game that lies about its own position too gets past those checks; what it can do then is bounded by the
budgets, and a story character it reports dead still lives in every game whose copy stands far from where it says it
is. What the server keeps of such a death is replayed with a shared story (to a joiner, after a load) until the host's
game finds the character alive and runs it (handleClaims). A death with no place, of an NPC no other game ran, is
believed from anyone: a quest's script kills NPCs that have no 3D in the reporter's game, and the server has nothing to
judge those by.

A friend's explosion is set off in our game whoever stands beside it. In our game it is the only thing
that does the damage of their throw: the stand-in's own grenade is removed, the server refuses their
reports of deaths of NPCs our game runs, and no health comes for one dead in theirs. Leaving it out near
us would leave the enemies a friend's grenade killed in their game alive and fighting in ours. A forged
one is bounded by the server (within 8000 units of the reporter, 16 at once and 4 a second for each
joiner).

Until 0.25.0 it hurt our player and our companions with friendly fire off too (GitHub #675): their
grenade at our feet, the fire their Molotov left, their cryo grenade's cold, their nuka grenade's
radiation. Now what our game sets off for a friend's own report (`WeaponFire::ApplyExplosion` from
Session, `source` 0: their player's, not an NPC's) is written down with whose it is
(`FriendBlasts::OnSetOff`), with what it leaves (src/game/FriendBlast.h, src/game/FriendBlasts.cpp):

- the explosion, and what it placed as it began (`Explosion::createdRef`, its record's placed object: a
  Molotov's `FireHazardMolotov`, a nuka grenade's second blast and the radiation that one leaves, and so
  on down the line);
- a chain explosion's next piece (the same record, nobody's, beside it as it starts);
- a fire its impact left that names no explosion (a mini nuke's flames): a hazard nobody owns, made at
  runtime, at most 3 s old, beside one of the friend's blasts of the last 2 s.

With friendly fire off none of it reaches our player or our companions (`CurrentCompanionFaction`):
`Explosion::ProcessTargets` (2236664), from its one call in the explosion's update (2236666+0x15E8),
passes by a target whose processed bit (`ExplosionTarget` +4, 0x4) is set, so the hook sets it on them
first: no damage, no object effect (a plasma or cryo grenade's), no knock-down. A hazard's update
(2236802+0x2EB/+0x2FC, and 2236821+0x135/+0x146, its apply-now) hands its spell to the high-process
actors' function (2236825, which reads only `ProcessLists::highActorHandles`) and to our player's
(2236830): for a friend's, our player's is skipped and the NPCs' is handed the list without our
companions. Everyone else takes it as before: the enemies, the copies (`BlastShield`, `CopyWatch`), the
settlers. An owned hazard (ours, an NPC's) never hurt its owner's allies anyway: the engine applies it
only to those hostile to its owner; ours from a friend's explosion is nobody's, which is why it hurt
everyone. With friendly fire on it hurts our player once, here, logged as the friend's
(`friendBlastsTaken=`): their game passes no blow of its own copy on our stand-in
(`CopyHealth::PassedToStandIn`: an explosion that goes off in both games, or the fire a shared throw
left), and the fire they own never reaches our stand-in there. An NPC's explosion (a friend's companion's
too), a world trap's and a destructible's stage (a car a friend shot) are no friend's: they hurt
everyone, as before. So does our own: our player's grenade or Molotov too close hurts our player and
our companion as in the plain game, friendly fire off or on (the engine names our player its owner, so it
is never a friend's). Every explosion that is no friend's (ours, an NPC's, a trap's, a stage's) is written
down as nobody's as the engine deals its blows, and what our game sets off for a friend's NPC, a trap or a
stage as it is set off: what such a blast placed is nobody's, and a fire or piece found by place and time
is a friend's only where no blast of nobody's covers it, so our own fire, or a raider's Molotov thrown back
beside a friend's grenade, still burns us. Every call and read is checked at load (and by `tools/addrcheck.ps1`); where one
differs (another version, another plugin's patch) that part is left out and logged, and a friend's
blast hurts everyone as before. `net status`: `friendBlasts=on+fires`, `friendBlastsKept=`,
`friendBlastsSetOff=`, `friendBlastsSpared=` (our player's or a companion's share of a blast kept from
them), `friendFiresSpared=`, `friendFiresSparedCompanions=` (a hazard's ticks), `friendLeftovers=`
(pieces and fires found by where and when they began). Limits: a world trap's fire lit within 2 s
beside a friend's blast, with no explosion of its own, is taken for theirs; the first tick of a fire before
its explosion is written down may land, and one of ours that ticks before our explosion deals its blows (a
frame or two) is judged without it.

To check live before this ships (the tests cannot reach the game):

- A friend's grenade thrown into a melee next to the other player and their companion kills the
  enemies in both games, and the first explosions in the log read a radius of about 500 (a Fat Man's
  shell under 1024) with `explosionRefusedRadius=0`.
- With friendly fire off, a friend's frag grenade, Molotov, cryo and nuka grenade at the other player's feet leave
  that player's health and their companion's where they were (the fire burning out included) while the raiders
  beside them die in both games (`friendBlastsSpared=`, `friendFiresSpared=` rise); with it on, the same grenade
  takes the health it took before 0.25.0, once (`friendBlastsTaken=` rises, and the thrower's game shows no
  `PlayerHit` for it: `standInBlowsThere=` rises there).
- Junk scrapped in one game is gone in the other, at a settlement whose build area is several
  volumes too (scripted pieces are left alone in the other game, as the host's own walk leaves them).

Not done yet: a single `Mutates(MessageType)` list the server and a CI check share, so a new message
that changes the world cannot ship without a row here.

### Who may move a quest on

A quest stage a game reports is set in every other game of the session and kept for a joiner and after a load, so the
server judges it before it keeps or passes it on (common/StageAuthority.h, tested in tests/StageAuthorityTests.cpp
and, through the real server, tests/ServerStageAuthorityTests.cpp). The server has no world to check a stage
against, so it takes only what a game in play reports and refuses what none does:

- a quest of a plugin that isn't one of the game's own (src/game/Official.h's list; the session plugin table names
  the plugin, and a session with no table counts index 00 as Fallout4.esm);
- a developer's quickstart (a kDebug row of src/game/StageRules.h): only a console sets one;
- the opening's stages (`StageRules::IsOpening`): every player's own;
- a quest each game fills its own way (`QuestFilter::IsPerGame`), and a radiant's (src/game/RadiantRules.h): its
  stages go by its run, kReportRadiantStage;
- a timer's stage (`StageRules::HOST_TIMERS`) from any game but the host's: only the host's game reports one.

Everything else of a shared quest is taken from whoever reports it first: the chooser decides for both, so the server
cannot tell a choice from a forced one. That is what each receiving game's own checks are for (a far stage offered or
deferred, a lock, a payment, the opening held back); a host who finds a friend's game moving the story by itself
removes or bans them. A forward-only rule would refuse legitimate play: quests set stages out of order, a catch-up is
sorted lowest first, and a lower stage of a quest is passed on too.

What is bounded instead is how much: a joiner's game may add 1024 new stages at once and 2 a second after that (all
joiners together twice that), which covers the 1024 a game holds unsent while it is not welcomed and a story played
at any pace, and refuses a flood of the session's whole quest table. A stage the session already has costs nothing,
and the host's own game has no budget: it reports its whole story when its server welcomes it.

A session file is judged the same way on load: stages no game in play reports (written by a version before this
rule) are left out, so they are not replayed to a joiner.

Radiants are anyone's to run, but a settlement attack is the host's (`RadiantRules::Begins`): the host's game alone
shares one, and only its game declined another's before. The server now refuses a settlement attack's start or stage
from any other game, so it is not set in the other joiners' games either.

Left as they are, each bounded by the receiver or by its own book: a quest terminal's choice (kReportTerminalChoice:
any row of src/game/TerminalRules.h, set only near its terminal and by its race state), a quest's end
(kReportQuestDone: a notice only, a quest can end without a stage), a reward (RewardBook's gate), a companion
(CompanionBook: first come, a cap a player, let go only by its owner), and a settlement's attack and owner reports
(the host's alone already).

## Prior art

- Skyrim Together Reborn (GPL-3.0): ownership, interpolation and animation sync design.
- FO4_Wrld (AGPL-3.0): Fallout 4-specific reverse engineering. Reference only.
- Fallout 76 (public sources): server authority for inventory and damage, and atomic item transfers.

## Testing tools

- `tools/restart-game.ps1`: deploy, relaunch and load into a cell.
- `tools/devctl.ps1`: dev channel (needs `bDevChannel = true`). `help` lists the commands.
- `tools/crossovermac.sh`: both of the above for the game under CrossOver on a Mac (docs/misc/MAC.md).
- Dev commands for the party: `party [list|pick|go|ping]`, `forms <type> [text]`, `edid <form>`,
  `voice [talk|loop on|off]` (record without the key; hear yourself), `markers [name]` (map
  markers and their flags), `idles <text>` (idle animations by editor ID, event or file),
  `dialogue` (the conversation the player is in), `npcvoice <actor>` (an actor's current line), `voiceline <actor> [info response voiceType [flags [priority]]]` (the recording an actor is saying as we report it, with the engine's own voice file for it; or a recording played at an actor as a friend's line is),
  `topics <npc>` / `say <ref> <topic>` (an NPC's dialogue lines; make it say one), `named <type> <text>` (forms by name, with keywords), `menu <name>
  [hide|force|cancel]` (open or close a menu, not the dialogue or the workshop menu: `workshop enter|exit`; the settlement
  list is not hidden, only cancelled: a tap of its Cancel handed to it alone),
  `paused`, `gfx <menu> <path> [depth]` / `gfxset <menu> <path>
  <member> <value>` (look at and change a menu's Flash objects, on the main thread between frames), `weapsound <actor>` (the sounds
  of an actor's equipped weapon), `playsound <sound> [flags] [ref]` (play a sound descriptor), `sounds` (every sound the audio manager holds and the reference each follows, PLAYER for one that follows
  the player: one heard wherever the player goes), `quests started` / `quests running:<type>`
  (quests the player has started; running quests of a type), `objectives <quest>` (stage and
  objectives with their state), `stages <quest>` (the stages done here and those from friends still
  waiting), `aliases <quest>` (its aliases, how each is filled and what fills it here), `global <global>` (a global's value), `enemies [radius]` / `enemies like <base|any> <x> <y>` (hostile actors near the player with
  line of sight, what they fight as a session player and who runs them; this game's actor for a spawned one
  another game listed), `spawnenemies <base> <n> <radius>` (n NPCs of a base round the player, at most 16, facing it,
  each on the ground where it stands; made at runtime, so a session shares the hostile ones as it does an ambush), `status` (cell, worldspace and location), `log level info|debug`
  (the plugin log's level until the game restarts; `sLogLevel` in the ini), `log flush`, `log path`.
- Dev commands for the menu stress loop: `menus` (the menus open and for how long, and how often each
  opened and closed, kept from their own events: no reference to a menu is taken), `input <userEvent>
  [hold=<ms>] [device=key|mouse|pad] [id=<hex>]` (a button press handed to the game's own input receivers, past
  Windows and DirectInput), `controls [context]` (the control map's input contexts and their user events),
  `workshop [enter|exit|junk|select <ref>|scrap <ref>]`, and `dialogue menu` (the dialogue menu's own state).
- `tools/menustress.sh`: workshop mode, the Pip-Boy and a conversation over and over on one game or both,
  logging whatever gets stuck (`tools/stress.ps1` runs it from PowerShell). A game thread that runs none of
  its commands for 12 s is a HANG: the loop copies the plugin's hang and frame watch lines from the log and,
  on this PC, catches the game with `tools/hangcatch.ps1 -Now`. `tools/hangcatch.ps1`: when the game stops
  answering for 10 s, a debugger writes every thread's stack and a minidump.
- `F4MPBot.exe`: a fake player that walks in a circle and can report kills, loot, pickups, doors,
  quest stages and hits, take over an NPC (`--own`), shoot (`--shoot <weapon>`, its own or the
  NPC's), report a status, ping and kill XP (`--status-health`, `--opening`, `--ping`, `--xp`), come back as the same player (`--identity`), set the session
  time (`--time`, `--weather`, `--time-step` to move it forward), complete a quest (`--quest-done`), be down or help someone up
  (`--downed`, `--revive`), hit a player as a player (`--hit-player id:damage:p`), talk (`--voice-silence`:
  valid Steam voice packets of silence) or repeat what it hears (`--voice-echo`), discover a map marker (`--marker`),
  keep claiming an NPC as if talking to it (`--talk`), report lines said by an NPC or itself (`--say`), and resume a session
  (`--session`, `--from`).
- `tools/input.ps1`: real mouse clicks and key presses in the game window (e.g. to fire).
- `tools/screenshot.ps1`: captures the screen for visual checks.
- `F4MPServer.exe`: a standalone server.
