# Driving the game from outside: the dev channel

Most of this mod was tested without anyone touching the keyboard. A small control channel built
into the plugin lets test scripts read the game's state and act on it. Fake players (the bot) and
a few Windows tools for screenshots and sound fill in the rest. This page explains how it works and
what it can and can't do.

## What it can do

The channel controls the game rather than the controller: it doesn't walk the character with WASD
(`tools/input.ps1` covers simple input, see below). It can do almost anything the console or the
game's own code can:

- **Move the player:** `setpos 14 x y z` teleports the character, and `console coc SanctuaryExt`
  loads a cell.
- `breakpos nan|gone` makes our player's position no number, or has the game let our player go as at a position with no cell, once. They are then out of
  the world, and in a session the plugin takes them back to their last good spot (src/game/PlayerOutOfWorld.h).
- `rideseat 00000014 out` takes our own player out of a vertibird at once.
- `rideseat <rider> <bird> <seat> [engine|fixed]` puts a friend's stand-in (or another puppet) in a vertibird's seat (gunner,
  pilot, copilot, passenger, slot1, slot2) as Rides does. With one reference it says where the rider sits by the engine and how
  far it was drawn from its seat over every frame (mean, worst, frames over a unit off). `reset` starts that count again and
  `out` lets it out.
- **Run any console command:** `console tgm` (god mode), `console save f4mptest`,
  `console 000AE12F.removeallitems player` (loot a container), `console startquest 0001F25E`.
- **Read state:** `status`, `pos`, `openstate <ref>` (a reference's open state: none, open, opening, closed or closing; whether its 3D is loaded, and its bound, which moves when a gear door opens though its state stays closed), `enablechain <ref>` (what switching the reference on would take, as a friend's game running it asks: the verdict and plan EnableParents gives, nothing switched; and for an enable parent the first 64 references it switches, `kids=id:on|off[:npc][:dead]+...`, `?` for a handle that names nothing here; the plan's text last), `refinfo <ref>` (position, health, cell, its form flags and its ExtraFlags word, `extraFlags=`, which holds Papyrus's BlockActivation as bit 0, value 1, on 1.11.240), `gap <ref|spawn> <ref|spawn>` or `gap <ref|spawn> <x> <y>` (how far apart two references stand, in 3D, or a reference from a point in x and y, and whether the two are in one cell or worldspace, `gap=<units> sameSpace=<bool> a=<id> at=(<x>,<y>,<z>) b=<id|point>`, at= where the first stands; a spawn id the session knows names our own spawn or our copy of a friend's, so a plan can name a copy by the id in its owner's log), `sharehold on|off` (our game offers no new spawn while on, so a rig can have a creature nobody shared), `sharewhy <ref>` (why one of our runtime NPCs is or is not shared as a spawn: `gate=` the first of the spawn rules' returns it takes now, `offered` when none; `high=` whether it is in high process, the only actors the scan looks at, and its process `level=`; the facts each rule reads, the encounter, radiant and settler ones and the led creature's, `ledFails=` the first fact that keeps it from walking with an NPC, `none` when it does; nothing changed), `npcname <ref> [text|-]` (the name an NPC shows, and whether a player gave it, `named=`; with a text it is named by the call the robot workbench's window makes, for plans, as that window isn't driven, and `-` takes the name off), `standin <actor>` (how an actor is drawn, for a stand-in a friend cannot see: its 3D loaded or not, culled, its fade, flags, how many of its children are drawn and culled, its face node, its cell against the player's with the cell's state, its process level, whose stand-in it is), `puppetvoice [0-3]` (how stand-ins are kept from speaking the settler's own lines, StandInVoice.h: 1 the "can speak" flag cleared each frame, 2 a line the engine has one saying ended as it is seen, 3 both, the default; and the count of their own lines found and ended), `puppetdrive [place|glide] [direction drawn|sent] [engine let|hold|all|air] [clock wall|frame] [vertical path|glide] [move on|off]` (how every puppet's update moves it along its path, Puppets::Drive: put on it every frame, as up to 0.29, or glided along it, the default, MotionDrive.h; where a gliding person's legs' Direction comes from: the way it is drawn going, the default, or the one its owner's game sent; and whether the engine's own walk of a puppet we place, forward along its heading between our updates, is let through, as up to 0.29, held across the ground, `hold`, held up and down too, `all` (its fall then does not drop it under the arc we put it on), or held up and down only while its friend is in the air by their states and 150 ms after, `air` (its footing on our ground kept on the ground), the default, StandInMove.h; and gliding, whether each step is taken on the time its update runs, `clock wall`, the default, or on the engine frame timer's, `clock frame`, and whether its height is its path's, `vertical path`, the default, or glided with the rest, `vertical glide`; and `move on` moves a live gliding puppet with the engine's own movement step and character controller instead of putting it on its path every frame, its swim started and stopped by the engine's own call, `move off` the default, EngineDrive.h; with it on, steps are on the time the update runs whatever the clock; the reply counts the engine's movement calls on puppets held and let through, and the move mode's counts since the last `move on` or `move off`, for all puppets and for each: frames moved, still (a second step in one frame), not taken, again (its movement call skipped), calls from the loop over the high actors, corrected, snapped by cause, placed for the air, the graph or a body the engine holds still, the worst error of the frames moved and of the snaps apart, and swim starts and stops performed and refused), `standindraw [off|once|hold|fade]` (culls the 3D of every friend's stand-in near us, once each or every frame, or with `fade` fades it out every frame as a fade spot does, counted within 800 units; `off` keeps each friend's hourly budget of fresh stand-ins; to see what is done for a friend who is near and not shown, StandInDraw.h: with `once` the rebuild brings it back, with `hold` it is placed again, placed plain, then left; with no argument the mode and the counts), `count <container> <item>`,
  `aim <actor>` (its pitch, the point its weapon aim turns toward, the pitch a mirrored NPC's
  owner's copy aims at, and the aim modifier's graph variables), `quests [name]`, `aliasforce <questHex> <alias> <refHex>` (that reference into a running quest's alias), `radiantstart <questHex> <refHex|-> [locationHex|-] [alias=formHex ...]` (the pairs anywhere; the forced definitions are put back once the quest runs or after 10 s) (starts a radiant quest as the story manager's event would, its event-filled aliases forced to that workshop or quest giver, for the rig), `queststart <questHex>` (starts a quest through the engine's own start, which the console's `startquest` refuses for every quest the story manager starts from an event, a change-location quest included; its aliases fill with no event, for the rig), `actors`, `containers`, `paframes [radius]` (each power armor frame near the player, and whether the game would let the player into it, and why not: tilted, or its seat still taken; then what else holds the player off it without a word: kept out by the session as a friend's copy, its activation blocked, disabled, no 3D, the Activate input off in a named layer, input blocked, the player busy in furniture; with its flags word, its owner and whether getting in is a theft; and last the player's own state: sit state, the furniture they occupy, the frame worn or left last, the Activate input), `paused`, `timescale` (the game's time multiplier and timer, VATS, the menus' pause count, the UI's timer and the game hour, then `fastLoad:` vsync now (the renderer's present interval, 0 = none) and the screen's refresh rate, and what fast loading found and did: `foundOff=`, `othersFirst=`, `vsyncOffAgain=`; `vatsTime:` ends with `multiplierWrites=` and `vsync=`), `vsync [0-4]` (the same `fastLoad:` part; with a number, sets the renderer's present interval as another mod would, 0 = no vsync, for the rig's `vsync_other_mod` check), `vatstime [pretend on|off]` (who in the session is in VATS, each friend's time multiplier, the host's group VATS speed and whether its slow motion is on; `pretend on` counts our player as in VATS for the report and the group's slow motion without the game's VATS, `pretend off` ends it), `vatstargets [skip on|off | companions on|off]` (how often a stand-in and a friend's companion were left out, then `menu targets N:` the VATS menu's own targets while it is open, `closed` while it is not (what VATS shows and cycles through, each reference as form ID@distance from the player with "(friend)" for a stand-in, "(friend's companion)" for a friend's companion and "(current)" for VATS's current target), then `potential targets N:` the gather's scratch list (empty between frames), then the friends' companions the hook knows, always; `skip on|off` sets bVatsSkipsFriends for this run, `companions on|off` bVatsSkipsFriendsCompanions), `menuclock on [seconds] | off` (logs those clocks, Main's flags and how far the nearest NPC moved, each frame for 2 s or the given seconds after any menu opens or closes: what stops the world under a menu), `rules [cut on|off]` (the session's rules from the welcome, and the down state; cut on: for this run a get-up's camera goes to its view at once, with no transition, see DESIGN.md's downed camera) and `net status`, which prints every
  multiplayer counter: hits taken and ignored, NPCs owned and handed off, quests caught up,
  sounds played, and so on. `mods` says what is known of the host's mods (`mods ask` asks again), and
  `mods forms [formHex]` shows our load order against the session's plugin table, what was skipped
  either way, and a form ID in both numberings.
- **What shows on a body:** `biped [actorHex]` (read only, the player unless given) prints `order=` the armor worn in the
  inventory's order, then `slots:` with each filled armor slot (30 to 61) as `slot=item/addon/model` (`none` for no model,
  item 00000000 for the naked skin), then `ties:` the slots two or more worn pieces want equally, with who holds each. The
  same slots on a player and on their stand-in in a friend's game mean both show the same.
- **A gun as its 3D is put together:** `gunparts <actorHex>` (read only) lists every node and shape under the
  actor's Weapon node (third person, our player's too) with where it sits in that node's own frame, so the same
  gun with the same mods reads the same on its owner and on their stand-in in a friend's game, whatever either
  actor's place, heading or size. `tools/rig/repro/standin-gun-parts.sh` compares the two by part name. A
  holstered gun is not shown by the game, and its moving parts (bolt, magazine, releases) rest elsewhere on a
  stand-in until it is drawn: compare drawn guns.
- **Find enemies:** `enemies [radius]` lists the actors near the player that are hostile to it, or
  fighting a player, nearest first: whether the player can see each one (`los`), what it fights as a
  session player number (`targetPlayer`, the same in every game, where a friend's stand-in has another
  form ID in each), and who runs it (`owner`, `here`; a copy of an NPC another game runs fights nothing
  here, so ask that game). An enemy made at runtime (`made=true`: a random encounter, a spawned enemy)
  has another form ID in each game: `enemies like <base|any> <x> <y> [within]` finds this game's actor
  of that base at that spot. Made for a test script playing a co-op follower.
- **Start a fight:** `spawnenemies <base> <n> <radius>` sets n NPCs of an NPC base form (`findnpc`
  finds one) evenly round the player at that radius (256 to 4000 units; 128 indoors), the first straight
  ahead, all facing the player and a little above the ground where each stands (outdoors, found with the
  engine's own pick; indoors the player's floor), so they drop onto it. At most 16 are placed (more
  asked are capped); a unique character or a friend's stand-in is refused. The answer is `placed=<n>
  asked=<n> base=<base> '<name>' radius=<r> ids=<ref>,<ref>...`, and `remove <ref>` deletes one again.
  They are made at runtime like a random encounter's raiders, so in a session the hostile ones are shared
  as one is (`made=true` in `enemies`). Indoors a wide ring can put them inside a wall: use a small radius.
- **Friends' shot trails:** `trails on|off|status` (and the experiment `trails tracer always|engine`, which sets the launch data's tracer flag on those launches so every one is a tracer; the engine otherwise makes every Nth one of an actor's a tracer, N the record's tracer frequency) turns the launch of a stand-in's plain bullet or beam (inert, no damage, aimed as its friend aimed) on or off for this session; it follows `bFriendShotTrails` at every start. Off, those shots are held as before. `net status` shows `firesInert=`, `trails=` (launches swapped), `trailTracers=` (of those, how many the engine made tracers: only a tracer has a trail or a beam drawn), `trailsHeld=` and `trailsHeldGun=` (held because one of the gun's enchantments lands on a hit, or its record is hitscan), `shotAims=` (launches aimed by the shot's own aim, sent with it since protocol 77), `sentRecords=` and `sentRecordsLeft=` (swapped launches made from the shooter's own projectile record, and the shots that named another record but were left with the stand-in's gun's: an id that names no projectile record of this game's, no bullet, missile or beam, or no room for its copy), `sentCopies=n/64` and `sentCopiesFull=` (the inert copies made for records friends' shots named, which have room of their own, and the shots left with the stand-in's gun's record because that room was full); with the trails off none of `shotAims=`, `sentRecords=` or `sentRecordsLeft=` moves, and `puppetHits=` (a stand-in's hits on any actor, which should stay 0), and `trailPassThrough=` (a trail's impacts on an actor refused, so it flew on through the body: `unhooked` when the four calls weren't where 1.11.240 has them), `neutralLaunched=` (launches flown as the engine's record with blast and damage taken off for want of an inert copy), `neutralListed=` (of a stand-in's plain bullets and beams flown from no trail's copy, those put on the list that has them pass through bodies too; `neutralListFull=` the ones still flying when a newer one took their slot) and `neutralPassThrough=` (their impacts on an actor refused); `proj <actorHex>` shows the actor's gun's record, whether its inert copy exists and whether the gun carries an enchantment that lands on a hit (`enchantedOnHit=`, the reason for `trailsHeldGun=` where trails would hit) and how many shots a second the engine says it fires (`shotsPerSecond=`; `proj 00000014` is our own player's gun). `trails mode graph|refused|always` (an experiment, `graph` at every start, not yet tried in a game) picks who launches the trail: `graph` is the stand-in's firing animation alone; `refused` has the plugin launch it for a replay the animation graph refused (the later rounds of automatic fire, which otherwise fly for nobody); `always` has the plugin launch every one and holds the animation's own fire. `trailsDirect=` counts the trails the plugin launched (each pellet, counted as `trails=` counts them, so `trails=` less `trailsDirect=` is the graph's own), `trailsDirectNone=` the shots in `always` (and only there: the animation's own fire was held) for which the plugin made none, and `trailsDirectRefused=` the direct launches refused, once a shot before any is made (the trails off, no plain bullet or beam, or a gun whose enchantment lands on a hit) or once a pellet by the launch hook's guard (a launch of the plugin's that turns out to be no stand-in's plain trail: a shotgun's adds one for each pellet).
- **Launch readout:** `launchlog [n]` (default 20, at most 200; `launchlog 0` stops) writes the next n projectile launches of anyone's (our player's, an NPC's, a stand-in's) to the plugin log as `launchlog #k:` lines: every field of the engine's `ProjectileLaunchData` as its caller filled it and the record's numbers, what the inert hook did with it, then the projectile made (its class, flags with `tracer=`, damage, its 3D and whether that is culled; a beam's cast and length) and the same again over its first frames until it is gone. A stand-in's trail gets one more line, `launchlog #k trail=engine:` (the firing animation's launch) or `trail=direct:` (the plugin's), with the launch data's fields the plugin fills by hand and the made projectile's `muzzleArt=`, `light=`, `tracer=` and damage, to be compared field by field. Read-only.
- **Engine trace:** `enginetrace on [probe,...|all]`, `off`, `dump`, `clear`, `list`, `only <formid>|players|all`, `ring <probe,...|all|default|none>`, `order <a> <b> [same]`, `between <span> <probe,...>`: counts and orders calls to a compiled-in list of engine functions while the game runs, so a rig plan proves what the game ran ([ENGINE-TRACE.md](ENGINE-TRACE.md)). Nothing is patched before `on`; `dump` writes a line per probe to the log and the ordered rows to `F4Multiplayer_enginetrace.csv` beside it. The rig's ini key `sEngineTrace` (with `bDevChannel=1`) does `on` at the first frame. `order` and `between` end in `verdict=pass|fail|empty|unproven`.
- **Steam's queue for each player:** `steam buffer <KB>` sets how much Steam lets wait for one player (512 KB by itself) and
  `steam buffer default` puts that back; it lasts until the game closes. Set small (32) on the host before anyone joins,
  Steam refuses messages in an ordinary world too, and they wait on our side. `net status` shows
  `steamWaits=[<player> now= most= largest= full= state= steam=#<number> up=<seconds>s]` in each game for whom it sends to: bytes waiting on our side now, the
  most that ever did, the largest message and how often Steam was full, then Steam's own
  connection as of the last second: its state (3: connected) and number (another number is another connection), and how long
  ours has been up (or `ended`). Choose more than `largest=`: Steam refuses a
  message larger than its queue even when nothing waits, so it and all after it would wait for good.
- **How fast Steam sends:** `steam rate <KB/s>` (1 to 512) sets what Steam sends to each player in a second (256 KB by
  itself), and `steam rate default` puts that back; it lasts until the game closes. At its own rate Steam empties a small queue
  within milliseconds, so `steam buffer` alone may never find it full: use both. In the source Valve publishes, a connection
  that is up goes by the new rate from its next packet on, with no new join needed; the library in Steam itself may differ.
- **Moved objects:** `objects` prints what is shared of loose objects moved by hand (the `objects:` part of `net status`), `objects grab` what the player holds (its reference, the grab type, its distance, and whether it is shared), and `objects probe <ref>` a reference's place and angles beside its 3D transform (translation, rotation matrix and XYZ Euler angles) and its physics bodies, to compare two games' copies.
- **Destructible objects:** `destruct` prints what is shared of cars, barrels and the like (the `destruct:` part of `net status`), `destruct near [radius]` the destructible objects around the player (3000 units unless given: each one's health and maximum, stages passed, destroyed, and its stages as percent with `x` an explosion, `m` a replacement model, `d` gone), and `destruct probe <ref>` one, with whether it is watched or waits to load.
- **Shared storage:** `storage` prints the `storage=` part of `net status` (owners known, the container viewed, moves on their way, whether the game is still settling after a load or a rejoin (`settling=`: no storage menu opens meanwhile, `settlingClosed=` counts those closed), the own moves its world lacks (`lacks=` kept, `lacking=` found, `lacksDropped=` past 4096), settles sent and the moves they sent late (`settles=`, `late=`), what is set aside, views, refusals, unanswered, unsent and overflowed moves, takes corrected to a shortfall, shortfalls, listings; `ownRefused=` must stay 0). The server logs "storage undid N and did again M of player P's moves" for each settle that put the true copy right. `storage keeper <ref>` says who keeps a container (ours, a friend's, or not shared storage: nobody's yet is ordinary loot) and whether this game calls it storage. `storage view <ref>` and `storage close` do what the container menu's show and close do, without the menu. `storage take <ref> <item> [count]` and `storage put <ref> <item> [count]` move items between the player and the container the way the menu does, so the move is reported as a player's; `storage count <ref> <item>` reads both counts. `storage bench [item]` shows the workbench workshop mode or a crafting menu reads, whether its view is open, who keeps it, and with an item its count in our copy of the workbench, in workshop mode's own list, in the open crafting menu's list and on the player (`localKept=` and `localUnpaid=` in `storage` count a friend's own game's changes there, kept out of the session). `storage build <item> <count>`, in workshop mode, takes the components a build would (the engine's own `Workshop::RemoveItemFromWorkshopContainers`: the workbench, its supply benches, then the player) and fills the list again, without placing anything; the scrap side is `workshop scrap <ref> [item count]...`. `storage related on|off|auto` says whether this game's world counts as made from the host's save (then nothing of its own goes into the one pile; the rig's characters have no ID, so a plan says `off`); `stashLater=` in `storage` counts the changes of its own things that wait for a container to load, `untouched=` the containers only the session changed. `storage trace [off]` logs each change at a watched workbench and what was made of it (a move of ours, or kept local). `storage gear` says whether this game's half of weapons and armor in it is on (`going home`: the host's alone, until friends have theirs back); `rules set storageGear on` on the host turns the rule on, as its menu does. `storage rule <ref> everyone|owner|chosen [+<player id>] [-<player id>]` asks the server, as the container's owner, for who may use it (the answer is in the log); `storage rule <ref>` says how it is for our player.
- **Giving a friend an item directly:** `trade` prints the `trades=` part of `net status` (the window, what is reported and not answered, what waits, and the counters; `tradeOwnRefused=` must stay 0) and how many things wait for each friend. `trade open <player id>` opens the window as E on that friend's stand-in does, `trade close` closes it as our player does (what is in it is given), and `trade back <player id>` takes back what that friend's game hasn't taken yet.
- **Gifts through a container:** `gifts` prints the `gifts=` part of `net status` (the host's `bContainerGifts` on or off, the container viewed, our copies shown in it, takes waiting for their answer, puts waiting for their offer, the gifts lying in the session, and the counters: `given=`, `kept=`, `lateOffers=`, `refused=`, `notGiven=`, `taken=`, `takenByNpc=` (copies a companion or a script took: the gift is taken, and theirs), `received=`, `takenFirst=`, `givenBack=`, `giveFailed=`, `copyMissing=`, `unplaceable=`, `notGear=`, `addUndone=`, `unsignaled=`, `unheld=`, `dupRisk=`, `loosened=` (gifts whose container went for everyone, lying loose now), `strays=` (copies whose container went out of memory with them, taken out again since / in all), `offThread=` (cells detaching off the main thread, where the view can't close), `inboxDropped=`, and `redraws=`: the times the open container menu drew its lists again after a gift's change, with each step of it: `redrawRequests=` asked, `redrawsOnFrame=` and `redrawsOnMessage=` drawn from the menu's frame or from the update message posted to it, `redrawsHeld=` frames or messages that left a request waiting for the quantity box (up when its clip is visible with an alpha above 0; it must not rise with no box up), `redrawsCleared=` requests dropped at a menu's show or hide, `requestsClosed=` requests made while no container menu was open, `menuFrames=` and `updateMessages=` what the two hooks saw; `ownRefused=` must stay 0). `gifts list` names each gift lying in the session (its base, mods, condition, name, container (a built one with its builder, as the session names the piece) and giver, and whether our copy shows and our take waits). `gifts view <ref>` and `gifts close` do what the container menu's show and close do, without the menu (a view so opened stays until `gifts close`). `gifts take <ref> <item> [count]` and `gifts put <ref> <item> [count]` move items between the player and the container the way the menu does, so the move is the player's; `gifts count <ref> <item>` reads both counts.
- **Stories of quest mods:** `stories` prints counts: the plan, its quests by state, the moves of ours and those followed
  (docs/MOD-QUEST-SHARING.md). `stories on|off` stands for the host's `bShareModQuests` in this run of the game alone, from
  the next start of hosting, and `stories ini` goes back to the file's value. Nothing is written.
- **Open and close menus:** `menu PipboyMenu force`.
- **Bug report:** `report` writes the bug report the About page's button writes (`F4Multiplayer-report-<date>_<time>.txt`
  next to the log: both plugin logs, the newest crash and hang reports and a crash logger's newest crash log, scrubbed;
  src/ReportBundle.h) and answers `report=<path>`, the user's folder as `%USERPROFILE%`. A crash or hang gets one by
  itself: a hang right after its report, a crash at the next launch. `report friends` asks the others in the session for
  theirs too, as *Write one with friends' logs* does (src/net/FriendReports.h), and `report status` says how that goes:
  `ask=` ours (`idle`, `asking`, `open`, `refused`, `over`) with `player<n>=<stage>:<bytes in>/<bytes>` for each friend,
  `asked=` who asks for ours (0: nobody) and `sendingTo=` whom ours goes to. Saying yes has no command: it is the menu's.
- **Crash on purpose:** `crashtest <read|write|cpp|stack|abort|terminate> [thread]` crashes the game, to test the crash report
  (`bCrashReport`, docs/DESIGN.md): an access violation reading or writing a null pointer's field, a C++ exception
  nothing catches, a stack overflow, `abort()`, or `std::terminate` while an exception is handled (its message in the
  report: the main thread's terminate handler; with `thread`, the plain abort). `read`, `write` and `stack` crash the main thread (the channel then answers
  `error: timed out waiting for game thread`), with `thread` a plain thread of their own; `cpp` always takes a
  thread of its own (the channel's and the frame's guards would catch a throw on the main thread). Expect
  `F4Multiplayer-crash-<date>_<time>.txt` next to the log and the same text at the log's end, after the WARN line
  "crashing the game on purpose". Only through the channel, which is off for players.
- **Change the log:** `log level debug` adds the DEBUG lines (friend scans by alias, the lines
  characters say; HUD messages name players and are never logged) until the game restarts, `log
  level info` takes them out again, and `log flush` writes out what is buffered.
- **Look inside the HUD:** `gfx` reads its Flash objects, and `gfxset` changes them. The compass
  markers were found this way. Both reach into a menu's movie on the main thread between frames, like
  every other command (`gfxset` writes to it), outside the plugin's own HUD timing: not for use during
  a crash soak. `menu` opens and closes menus by message, but not the dialogue or the workshop menu: a
  conversation ends on its own, and workshop mode is `workshop enter` and `workshop exit`.
- **The ping key and its marks**: `party ping|enemy|going` does what a tap, the second tap and a hold do; `pinghud` says how
  many marks the movie shows and how many of them wait at the screen's edge. With the crosshair on a friend's mark `party ping`
  answers it; `party` lists each ping with how many are on their way (`coming=`).
- **The icons over friends in a menu** (off unless the ini has `bMenuIcons = true`; DESIGN.md, Menus):
  `menuicons` projects each friend's spot over the head as the icon would (where on the screen, how far,
  shown or not) and says what was drawn (`shown`, `made`, `writes`, `hides`). `menuicons layer <path>
  <class>` makes the icons' layer again under another object of the HUD movie (`none` puts them straight
  in it), and `menuicons opt scale|readd|remake|canvas 0|1` changes how they are written: scaled instead
  of drawn at their size, added to their parent again after each move, made anew on each move, or all
  drawn into the parent's own graphics. `net status` names each friend's menu kind and how often their
  stand-in raised and lowered its Pip-Boy (`menu= pipboyRaises= lowers=`).
- **The badge over a friend in the Pip-Boy** (off unless the ini has `bMenuBadges = true`; DESIGN.md, Menus):
  `menubadges` names the Pip-Boy's world model and whether it is used, as the database's node (no collision) or as our
  copy, or why not: no world model, did not load, collision found (and no copy asked for), the node cap reached
  (collision not known), the copy failed, or the copy still has collision. Then the model's nodes and collision
  objects (`nodes= collisions=`), the copy switch (`copy=`), copies made this run (`copies=`: one per load of the
  model, never one per hang), collision objects taken off the copy (`collisionsTaken=`), how often the model and our node were let go at a
  session's end or a load (`releases=`), and while a copy is used its
  references (`copyRefs=`: 1, or 2 while it hangs; more means something else holds it). `menubadges copy on|off` (off
  at every start) makes the next frame take the badge off and load the model again, hanging a model with collision as
  our own copy with the collision taken off it. Then its own radius, the stand-in wearing it (`wearing=`, one at a time), where it is and its scale,
  how often it was hung, taken off, hung again (on a new root, or `lost` of those: after something else took it off)
  and refused by the engine (`hangs takeOffs rehangs lost failures`), and each friend's menu, glyph and distance. The log has `MenuBadges:` lines for each hang and take-off
  (the first 40).
- **The piece a friend is placing** (DESIGN.md, Settlements): `placing` says how many are shown here, the copies made and
  hung this run, the objects refused (the log's `PlacingPreview:` lines say why), and for each player the object, whether
  it hangs, where, its scale and its fade (0.5; 0.25 where it can't be put down). `fadesChanged` counts the times the engine
  had changed the fade we wrote a frame before. `ours` is the piece our player holds.
- **A friend's vehicle** (DESIGN.md, a mod's vehicle that a player drives): `vehicles` says how many are shown here, the
  models held, the copies made, how often bodies were put into the physics world and found gone from it (`adds lost`), and
  for each player the vehicle they told of, whether its copy hangs, is solid and is hollow, how far its driver's stand-in is
  put from their place (`shift=`: right, ahead, up), its bodies and how many the world holds, and where it is. The log's `VehicleModels:` lines have each model's load time and why one isn't shown. The cost is
  `perf Vehicles`. `vehiclebody` reads the bodies of the mod's own vehicle that our player drives or left standing: layer,
  collision group, motion type (1 moved by physics, 2 keyframed) and mass, where it is, how it is turned and how fast it goes.
  Whoever stands on a vehicle: `vehicles` has `our player rides on`, how far each copy's solid body trails it (`trail=`), and for each friend
  who rides whose it is, how far their place on it is from where they say they are (`apart=`) and how far their stand-in is drawn from
  that place (`drawnOff=`).
  Also where the physics would have put them against where we did (`push=`: up) and how often that was left out (`kept=`).
  `strikes=` is whether our own vehicle's knock-downs of its riders are looked for, `knocksLeftOut=` and `hitsLeftOut=` how many were left out.
  At the end of `vehicles`: our own vehicle and its group (`ours:`),
  and each friend's stand-in kept off it, with the filters of its bodies (high 16 bits the group, bit 14, 0x4000, no collision).
- **Friends on the Pip-Boy's maps** (DESIGN.md, Map): `friendmap` says, for the world and the local map, how many
  markers the page has and how many were read, whether the fit came out (`used`, `worst` in pixels, `fallback` for a
  local map taken at its texture's size), its scale and offset, the page's marker scale, and the friends drawn; and
  where each friend goes in the world and on the map (friend IDs, no names), on one line: the world map's fields start
  with `w`, the local map's with `l` (`wworst=`, `lshown=`, `wpx<id>=` the pixel spot a friend was drawn at). Run it
  with the map up. `friendmap doors [cellHex]` reads the interiors' doors afresh and says how many the game holds
  and resolves, and that interior's (ours by default) way out by its doors (`byDoors`) and by its location's marker
  (`byLocation`), with its own doors and where each leads.
- **Look at a friend's factions:** `standinfactions` lists the factions our player is in as the others are told (`ours=`), and
  for each friend the ones they said (`told=`), those their stand-in was put in (`given=`) and those it is in by the game
  (`in=`), each `<faction>:<rank>`. PlayerFaction is left out; `infaction <standin> 0001C21C` asks for it.
- **See who holds our player for an enemy:** `playerenemies` lists the factions that do, in this game. Two readings compare as text.
- **Make things happen:** `say <npc> <topic>` makes an NPC speak, and `playsound <sound>` plays a
  sound. `sounds` lists the sounds playing and what each follows (PLAYER: heard wherever you go). `weapsound <actor>` shows which gunshot an actor's weapon uses, and `gs <name>` reads game
  settings such as the difficulty damage multipliers.
- **Measure the radio:** `radio` says what each station heard here plays and where in it the sound is: the station's
  transmitter, its scene and phase, the sound of a song (`now=`) or the DJ's line (`info=`, `response=`, `voiceType=`,
  `voice=`), `position=` and `length=` from the sound itself in seconds, `remaining=` by the game's own timer, and
  every radio's own place in it (`copies=<receiver's handle>@<seconds>`). `clock=` is the PC's clock to hold them
  against. `radio all` adds the stations nobody hears. `radio on|off` is the Pip-Boy's. `radio seek <seconds>` moves
  the running song (`seekall`: every radio's copy, not only the one the game goes by). `radio stations` measures every
  song and then lists what each quest puts on a station and whether that is a broadcast. `radio hold [stationHex]`
  holds a broadcast still (its radio action runs and does nothing) and `radio release <stationHex>` lets it go. On a
  held station `radio play <soundHex> <secondsLeft>` plays a song from partway, `radio line <infoHex> <response>
  <voiceTypeHex> <fromSeconds>` a DJ's line, and `ours=` says where that is. Name the station last when more are
  heard. `radio shared` says of each station in a session who leads it, what this game does (`role=`,
  `held=`) and what is heard here (`sounds=<song or info>@<seconds>`); `tools/rig/repro/radio-share.sh` compares two games.
  Its `pipboys=` counts the friends whose Pip-Boy radio is on, `playing=` the stand-ins that play it here, and `lost=` stays 0.
  `radio tape` says what of our player's holotape sounds (`own=<line>@<seconds>/<length>`) and what of friends' here (`heard=<player>:…`),
  `radio tape <noteHex>` plays an audio holotape first, as the Pip-Boy does, `radio tape list` names those with the most
  lines, and `radio tape pause` pauses it or lets it go on.
  `radio friends <outputHex>` changes how far those are heard (a sound output model), to try by ear; how loud is
  the player's `iFriendRadioVolume`. `radio watch <seconds>` writes a line to the plugin log at each change of any station, menus and loads
  included, and the count of each scene's changes at the end. `tools/rig/repro/radio-measure.sh` takes the readings
  with them.

The full list is the `COMMANDS` table at the bottom of `src/DevCommands.cpp`. DESIGN.md also
describes each one.

## How it works

1. **A listener inside the game** (`src/DevChannel.cpp`). When the plugin loads, it opens a TCP
   socket on `127.0.0.1:7790` on a background thread. That's the loopback address, so only programs
   on the same PC can reach it. Each line it receives is one command, and each reply is one line.
2. **A password for every launch.** At startup the plugin makes a random token and writes it to
   `Documents\My Games\Fallout4\F4SE\F4Multiplayer_dev.token`, readable only by your Windows user.
   A connection must send `auth <token>` first or it is dropped.
3. **Commands run with the game's frame.** Game data must not be touched from the listener's
   thread. The listener queues each command for the next frame (`MainThread::Post`) and waits up to
   12 seconds for the result (`MAIN_THREAD_TIMEOUT`: a loading screen on a slow machine holds the game
   that long). A command it stops waiting for is marked abandoned and skipped when its turn comes, so
   it never goes off late. Queued work runs on the game's main thread, from a window message the plugin
   hooks; before the window exists, or if hooking it failed (logged as an error), `RunFrame(false)`
   runs it from F4SE's frame task instead, which is a task thread, not the main thread. No command
   goes to an F4SE UI task: those run on a job thread beside the main thread's drawing, and a menu
   looked up there (as `gfx` once did) could decide which thread destroys a closing menu.
4. **Commands are plain functions** (`src/DevCommands.cpp`). Each takes the rest of the line and
   returns a string. Console commands go through the game's own console, by `ConsoleQueue::Run` (never
   `RE::Console::ExecuteCommand` directly: src/game/ConsoleHold.h says why).
   Everything else calls the game's code directly through CommonLibF4: forms, actors, menus, the
   audio manager.
5. **Off in releases.** It only starts when `bDevChannel = true` is set in `F4Multiplayer.ini`. The
   shipped ini says `false`, so players never have an open port.

## The test loop

| Step | Tool |
|---|---|
| Build | `xmake build` |
| Deploy, restart Fallout 4 through F4SE, wait for the main menu, load a cell, turn on god mode | `tools/restart-game.ps1` (CrossOver on a Mac: `tools/crossovermac.sh restart`) |
| Send commands | `tools/devctl.ps1 "<command>" ["<command>" ...]` (Mac: `tools/crossovermac.sh dev`) |
| Add other players | `F4MPBot.exe`: a fake player that joins the session and can stand somewhere, shoot, loot, talk, hit you, report quest stages or take over an NPC |
| Press a key or fire | `tools/input.ps1 -Click` / `-Key <code>`: real mouse and keyboard input sent to the game window (brings it to the front; a click goes to a point of the game's client area no other window covers, placed again just before each press, after the front is won). Nothing is sent when no point is free, the window is off every screen, the cursor won't stay on the game for a press (5 tries over about a second and a half; the refusal names each try's point, the game's window and client area, the front window and the DPI awareness), or, for a key, the game is not in front: it prints `input=refused` and exits non-zero. `-Spot` only puts the cursor there and names what covered it (process and window class), for the dev channel's `click` |
| Go through workshop mode, the Pip-Boy and a conversation for an hour | `tools/menustress.sh`, or `tools/stress.ps1` from PowerShell (see below) |
| Catch a freeze with every thread's stack | `tools/hangcatch.ps1` |
| See the screen | `tools/screenshot.ps1` |
| Hear the game | a read-only check of the game's audio session peak level, through Windows' audio meter API |
| Find out what happened | `Documents\My Games\Fallout4\F4SE\F4Multiplayer.log` and the crash logger's `crash-*.log` |

An example: checking that loot survives a reload.

```
devctl "console 000AE12F.additem 0000000F 50"   # 50 caps in a toolbox
devctl "console save f4mptest"
F4MPBot --loot 000AE12F:0000000F:-10            # a "friend" takes 10
devctl "console 000AE12F.removeallitems player" # we take the rest
devctl "console load f4mptest"                  # like reloading after death
devctl "count 000AE12F 0000000F"                # 40: the friend's 10 are gone, ours are back
```

Each feature in the roadmap was checked like this before it was committed. Fixes found this way
include a game crash in the first try at gunshot sounds, and another when loading a save while a
friend's compass marker was showing.

## Menus under stress, and hangs caught in the act

Races in menus (a workshop that deadlocked the game as it closed, a dialogue that stopped taking input, a
HUD that crashed) were found only by players: the soak walks, follows and fights. `tools/menustress.sh`
goes through the menus players race in, over and over, on one game or both at once:

```
tools/menustress.sh -m 60 -g both -n 0001CA7D    # an hour on both games, talking to Codsworth
tools\stress.ps1 -Minutes 60 -Games both         # the same from PowerShell (through Git for Windows' bash)
```

Each cycle enters workshop mode (`workshop enter`), highlights and scraps the nearest junk, leaves with
Tab; opens the Pip-Boy, turns a page and closes it; puts the NPC in front of the player, talks with E,
picks options with W and leaves with Tab. Anything that doesn't open or close in time, any menu open
over two minutes, an option that takes no input and a channel that stops answering are logged as STUCK
with the game's state, put right where the channel can, and listed in `stuck.txt`. The script's header
lists the settings (each key can be swapped for another key or for `input`).

A hung game is caught by the loop itself. The channel answers even then, with `error: timed out waiting
for game thread` after 12 s: the game thread ran none of its commands, either frozen or drawing on with no
frame of ours. That is logged as HANG with the plugin's own hang watch and frame watch lines from the
host's log (where the main thread is), and on the host `tools/hangcatch.ps1 -Now` writes every thread's
stack and a minidump into `<outDir>/hangs`. The loop then waits for the game to run commands again and
puts it back in play. `HANGCATCH=none` leaves the debugger out.

The commands it uses:

- `menus`: the menus open and for how long, and how often each opened and closed, kept from the menus'
  own open and close events. Asking the UI instead (`paused`, `GetMenuOpen`) takes a reference to the
  menu, which can change which thread destroys a closing one; the workshop menu destroyed mid-draw is
  how the game once deadlocked.
- `workshop`: workshop mode's state and the nearest workbench; `workshop enter`, `workshop exit`,
  `workshop junk` (the nearest pieces workshop mode would scrap), `workshop select <ref>` and
  `workshop scrap <ref> [item count]...` (the game's own scrap function; the components it gives the workbench are
  the pairs given, as workshop mode's scrap works them out first and hands them over).
- `input <userEvent> [hold=<ms>]`: a button press handed straight to the game's input receivers (the
  menus' and the player's controls) and released after the hold. `key` goes through Windows,
  DirectInput and the control map first. When a key does nothing, `input` with the same user event
  tells a menu that ignores input from input that never got to it. `controls` also says `movement=off`
  while a quest's script has the player's movement taken. `controls [context]` lists the
  control map's input contexts and their user events and keys.
- `syncmark [set]`: the player's synced-animation mark (on, the player gets no input) and its guard, which
  clears a mark with no synced animation behind it at each game's start. `set` turns the mark on, to make a stuck
  save: loading it must leave the player free.
- `syncanims`: paired animations (kill moves, VATS sync kills, paired enters) seen starting in this game since
  launch, with the last few: both actors, the idle each one's process says it plays, and the engine's kill-move
  mark. The log has a line for each of the first 40. The dev channel's probe only; it changes nothing.
- `armpose <actorHex> left|right <x> <y> <z>`, `armpose <actorHex> off`, `armpose`: holds the actor's hand at a place in the
  world over whatever it plays, our player's too (in third person). `off=` is how far the hand is from the place, `slip=` how
  far the engine's own hand was a frame later from where it was put (near 0: it holds). Another actor needs a puppet about.
- `crawlpose`: each downed player allowed to be shown crawling (`CrawlPose`): how much of the crawl shows (`weight=` 0 to 1), how
  far through a round it is (`phase=`), its speed in units a second, and the frames it was laid over the downed pose.
- `nopush <actorHex> on|off`: other people and the actor no longer push each other apart (the character controller's own flag). The world still
  stops them. For two who stand arm in arm.
- `gamekeys`: the letters, digits and F keys the game leaves free in play, then each other key with what it does.
- `idlefile <actorHex> <path.hkx> [once]`, `idlefile <actorHex> stop`: plays one of the game's animation files on an actor,
  our player too (in third person), over and over unless `once`, and ends it. The path begins at `Actors\`.
- `pairidle <actorHex> <idleHex> <targetHex> [untested]`: plays an idle on the actor with the target through its AI
  process, if the idle's own conditions hold; with `untested` whether or not they do, as a friend's kill move is
  replayed. Find kill moves with `idles KillMove`.
- `pairstop <actorHex> [<otherHex>]`: takes the actors out of their paired animation at once, as the engine does for one that
  dies: a grab cut off early.
- `dialogue menu`: the dialogue menu's own state: on the menu stack and uppermost, handling input,
  its option buttons shown, the input context it put up.
- `key`, `mouse` and `click` send through Windows, which hands input to whatever window is in front. They
  send only with the game's main window in front (bringing it there first, a few tries; a message box the
  game itself raises does not count as the game) and drop the input otherwise, rather than typing it into
  a console or the window someone at the PC is using. Their answer ends in `front=yes`, or
  `front=no (<window> is in front)` as the command came in, the window named by its process and window
  class (`WerFault [#32770] (kept on top)`), never its title, which can hold a person's name; `focus` asks
  for the front and answers the same, with the tally of what became of the input so far (`input: sent=
  broughtFront= dropped=` and the last one dropped, with what was in front or over the point instead). The
  loop checks `focus` before each pick: a pick that can't reach the game is logged as such, not as an
  option the menu ignored. On the VM a scheduled task (a screenshot, `input.ps1`) takes the front for a
  moment; a press sent then went nowhere, and on 2026-10-11 that was read as a dialogue that no longer took
  input.
- `click` also goes to the window under the cursor, which is not always the game even with the game in
  front: a window kept on top of every other one (a system error box from a compiler crash, 2026-11-10)
  covers part of it. So before anything is sent the cursor is put on a point of the game's client area that
  the game's main window is under, by `input.ps1 -Spot`'s rule and grid (its own point when that is one,
  else the middle, else a grid over the area), and the click is refused when no point is free, the window
  is off every screen, or, checked once more just before the press, something has come over the point
  since. A refused click is dropped and tallied like a key that could not reach the game (`focus`:
  `dropped=`, `lastDropped='click' over <what covered it>`) and logged as a warning; the `clicking ...`
  answer itself can't say so, because the check hit-tests other windows and so runs off the game thread,
  which a command never waits for. The rig's scripts check with `input.ps1 -Spot` before a run of clicks
  anyway; this covers each click in between.
- `pad`: a virtual gamepad of the game's own, for scripted movement that needs neither the window in front nor
  Windows' input (src/game/VirtualPad.h). The plugin hooks the game's XInput imports (Fallout4.exe takes
  `XInputGetState`, `XInputGetCapabilities` and `XInputSetState` from XINPUT1_3.dll, by ordinal); once a pad
  command plugs it in, pad 0 is ours and the game's own gamepad code reads it as a real pad (the game asks
  `XInputGetCapabilities` until a pad is there, then reads `XInputGetState` every frame). Each game process has its
  own, so the host's and the VM's are driven apart, and the keyboard and mouse of whoever sits at the PC are not
  touched. `pad stick l|r <x> <y> [ms]` (-1..1, y forward; held until set again, or for the time given),
  `pad button <a|b|x|y|lb|rb|back|start|ls|rs|up|down|left|right>[+...] [ms]` (a 100 ms tap by default),
  `pad trigger l|r <0-1> [ms]`, `pad off` (everything let go, still plugged in), `pad unplug`, and `pad` for its
  state: the reads per pad index, `gameSeesPad=`, `front=`, `polling=`, `muted=`. Stick values are mapped past
  XInput's dead zone along the stick's direction, so a small push still moves. With the window not in front the
  input gate (src/game/InputGate.h) turns the game's polling off; while the pad is plugged in, polling stays on for it
  and the game's keyboard and mouse skip their polls instead (`muted=true`), so keys typed into another window never
  reach the game. `pad unplug` gives the gate back its own way.
- `walkto <refHex> [speed] [radius] [timeoutS]` or `walkto <x> <y> [speed] [radius] [timeoutS]`: walks the player to
  a reference (followed as it moves) or a point with the pad's sticks, re-aimed every frame: the left stick pushes
  toward the target as the player faces, the right stick turns the player to face it, easing off near it. It ends
  arrived (within the radius, 80 by default), stuck (no 30 units gained in 4 s, after an 8 s start; a wall, or a game
  dropping the player's input) or timed out (120 s by default); `walkto` gives the walk's state or the last one's
  end, `walkto stop` stops it. Progress is logged once a second (`Pad: walkto`). A reference is a form id given as
  `0x...`, eight hex digits, or with a hex letter in it. `tools/rig/walkto.sh <host|vm> <target...>` runs one and
  waits for its end. Speed 1 runs; the stick never sets a position or a velocity, the game's own movement does.
- `travelto <refHex> [radius] [timeoutS] | stop`: the player walks to a reference by itself, however far, on the
  engine's own pathing (src/game/TripPlan.h): AI-driven on the friend bot's Travel package, so it goes around walls and
  water where `walkto` stops at them. It fights what fights it on the way (one enemy for a minute at most, then it walks on), waits in a menu, a conversation or a load,
  lets go for saves and for the person playing as the friend bot does, and ends arrived (within the radius, 200 by
  default, or standing still within 400 of it), stuck (three packages with no step taken), in no cell (the engine took the player out of the world, with no
  load on, for 10 s) or timed out (600 s by default, up to 3600). Standing still and out of the world, the log says what the player is doing. The reference must be in the player's own cell or worldspace; for another, travel to the load
  door and use it. Not while the friend bot is on. `tools/rig/travelto.sh <host|vm> <refHex>` runs one and waits for its
  end, and a plan's `travelto` step uses that.
- `friendbot on [playerId] | off | wait | follow | mode follow|travel | status`: the friend bot, test tooling for the
  rig and for one person playing a quest as two players (src/game/FriendBotPlan.h, FriendBot.cpp). In a friend's
  game it drives our player after another player's stand-in (the given player, else the other player with the lowest
  id: the host in a game of two) the way a companion moves: the player is AI-driven (as Game.SetPlayerAIDriven does)
  and given a package made at run time, as the engine makes its own for the player (a Travel package to the stand-in,
  made again as the host moves; `mode follow` gives the engine's Follow package instead, which crashed the friend's game
  once the host's stand-in went, so it is only for looking into that). When the host's state names another place, it
  picks the load door near where the host was last seen that leads there, travels to it and activates it (as E). It
  fights the nearest live hostile in combat it can see near the two of them, with the AI let go and the virtual pad
  aiming (right stick) and firing (right trigger); `wait` stands still; a menu, a conversation, a loading screen or
  being down lets go until it is over, and so does a save or load that begins (see below). Never a teleport. It logs `FriendBot:` lines
  on each change and a status line every 5 s; `friendbot` (status) gives its state, the package made, the door taken
  and the aim and fire frames. Tested on the rig with `tools/rig/repro/friendbot.sh`: it follows across an exterior, through
  exterior-to-interior load doors both ways and an interior one, fights, waits, lets go in a menu and a conversation
  and when turned off. The engine refuses every save while the player is AI-driven (its save check asks, before any
  save event) and ignores the Pip-Boy key: the bot hooks both questions and lets go first, so the console's save, the
  menus', quick save (F5), autosave and the Pip-Boy key work while it drives, and it drives again by itself 2 s later
  (or once the menu is shut); a load lets go before it. The keys' own checks run off the main thread: there the bot
  answers "not AI-driven" and lets go on the next frame, and the save itself asks again on the main thread before it is
  written. Quick load (F9) loads the newest quick save, so it needs an F5 first. Any other key the game binds in play
  (moving, E, jumping, the weapon's keys, the mouse buttons) pressed by the person playing takes over: the bot lets go
  and waits (`FriendBot: the player took over`) until `friendbot follow`. Keys whose job is a save, a load, a menu or the
  console (F5, F9, Tab, Esc, the Pip-Boy's page keys, favourites and its hotkeys, the console's) never take over. The
  press that takes over may do nothing itself if the game read it first: press it again. Status counts them
  (`letGoes=`, `offThreadAsks=`, `takeovers=`).
- `mousedev [fix]`: the game's mouse as Windows feeds it. The game reads the mouse through Raw Input
  (WM_INPUT to its window), and a game that came up behind another window was seen taking keys and never a
  click. The answer gives the raw input registrations (`raw=1:2 flags=0x0 to=game` is the mouse registered
  for the game's window), whether the window is in front and has the keyboard focus, and how many WM_INPUT
  messages the game has taken (`wmInput mouse= leftDown= keys=`): a click that raises none never reached
  the game. With the dev channel on, the plugin registers the mouse for the game's window when it isn't, or is
  registered for a window that is gone (every 2 s with the window in front, before each `focus`, `click` and `mouse`, and
  on `mousedev fix`; a live window of the game is never taken from, nor an unreadable list read as none),
  logs it, and counts it in `fixed=`.

`tools/hangcatch.ps1` can also run beside it on its own, as on the VM (which needs WinDbg too). When the game's window hasn't
answered Windows for 10 s, it attaches the console debugger without taking the game over (`cdb -pv`),
prints the texture wait's counters, writes a full-memory dump (the stacks-only minidump with `-Mini`, or when the drive
has less than `-MinFreeGB` free; the newest `-KeepDumps` are kept) and every thread's stack, and detaches; one catch per
freeze. The
plugin's own hang watch (`iHangSeconds`) reports the main thread from inside the game; this sees every
thread from outside, even when the plugin's are stuck with the rest.

## The texture wait behind a move

Every move of the player (a `coc`, a door, fast travel) ends in the engine's texture wait, on a job thread, while the
main thread pumps window messages for it; the host's hang of 2026-10-17 was that wait never ending
(docs/HANG-20261017.md). Right before the game starts a move (Main::OnIdle's call to PositionPlayerJob::Run, whoever
asked for the move), the plugin hands the streamer any texture requests the engine's per-frame walk has counted and not
yet handed over, which is what the wait would otherwise wait on forever (logged as `Texture wait: before the move,
handed the streamer ...`). `texwait` looks at it, from the channel's own thread, so it answers while the main thread is
stuck:

- `texwait` (or `texwait status`): the counters the wait loops on (`pending`, `done`, `total`), the update's stage, its
  lock (owner thread and count), how many requests the main thread's batch holds not handed over, whether the
  hand-over before a move is on, and how many moves it has handed requests over before.
- `texwait sample <s>`: reads that once a millisecond for up to 60 s and counts the moments a move would have hung in
  (pending set with requests owed).
- `texwait strand [<console command>]` (on the main thread): leaves the state the hang started from on purpose: one
  real request counted into the main thread's batch and not handed over, with `pending` set, as the walk leaves it after
  the streamer's pool ran out. A command given after it (`texwait strand coc SanctuaryExt`) runs right after, in the
  same call. The move hangs unless the hand-over before it runs. For ten seconds after, the log follows what the hang
  turns on (`Texture wait: watch +N ms: ...`: the counters, the stage, the lock's owner, whether the main thread's batch
  owes anything and whether the main thread is in the pump).
- `texwait flush off` / `on`: turns that hand-over off (to show the hang) and on again.
- `texwait unstick`: when the wait is stuck (its lock's owner in the wait, the counters saying go on), clears `pending`,
  so the wait ends the way it does after its loop; for getting a game stuck on purpose back.

With the main thread in the pump, the frame watch's report (`Frame watch: no game work has run ...`) adds the same
counters, which thread holds the lock and whether it is in the wait, and how many requests the main thread's batch,
set aside by the wait, never handed over. `tools/hangcatch.ps1` prints them too, before it writes a full-memory dump.

## Havok's angle loop and a body gone NaN

The host's hang of 2026-10-11 was a job thread spinning for ever in Havok's constraint setup, on a ragdoll whose
bodies had gone NaN (docs/HANG-20261011.md). The loop now ends on a NaN and counts it, and the main thread finds the
reference whose 3D is not finite and, when nothing else has a stake in it, disables and enables it again (logged as
`Havok NaN: ...`). `havoknan` looks at it:

- `havoknan` (or `havoknan status`), from the channel's thread (it answers while the main thread is stuck): how many
  of the loop's two copies have the detour, the NaN angles cut in all and per copy, how many looks the main thread
  made (and how many deep ones), how many deep looks in a row put nothing right (and whether it has stopped making
  them, until another space, a load or a new burst of cuts), how many references it reset, how many are waiting for
  their enable, and the last one found.
- `havoknan scan [roots]` (on the main thread): one look now, at every node of every loaded reference's 3D (`roots`:
  the root nodes only, as the 5-second look does).
- `havoknan poison <refHex> [dynamic]` (on the main thread): the dump's state made on purpose: a NaN rotation is
  written straight into every physics body under the reference's 3D (the game's own SetTransform turns a NaN down)
  and into its root node, and its physics is woken; `dynamic` first makes its bodies dynamic. On a ragdoll (a corpse,
  or the skeleton `000BDD9A` near Sanctuary: `console player.moveto 000BDD9A` first), the next step's constraint setup
  reaches the loop with a NaN: the game as it was hangs there; with the detour the cut is counted, and within a
  second the reference is reset (an actor, a persistent or quest reference, or anything of the session's is only
  logged). The reply says how many bodies read back NaN.

## The game's form type lookup

The game's own function that turns a record's signature into a form type (+312530, ID 2193107) kept its last answer where
two loading threads could mix it up, a rare crash of the game's own while an area loads (src/game/FormTypeLookup.h). The
plugin makes it search its table every time (logged as `Form types: ...` at load). `formtype` proves it:

- `formtype` (or `formtype status`): whether the fix went in.
- `formtype race off [millions]` / `formtype race on [millions]`: two threads on the game's function, one asking for INFO
  and one for CELL, 4 million times each unless said (at most 20), and how many answers were wrong, with the fix taken
  out for the run or left in. The fix is back in when the command returns. Only at the main menu, before any save is
  loaded and with nothing loading: with the fix off a form read meanwhile could be spoiled.

## Limits

- `input.ps1` can click and press single keys but can't steer, so anything that needs real play still needs a person:
  aiming, VATS, menus that only respond to clicks, voice chat with a real microphone.
- The bot is a network client, not a second copy of the game. It can't run NPCs or see the world,
  so features that need two real games, like an NPC handed to a friend, are only half-tested
  until two people play.
- Saves made by tests go into your normal Saves folder (for example `f4mptest`).
