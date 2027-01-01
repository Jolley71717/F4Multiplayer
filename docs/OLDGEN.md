# Old Fallout 4 (1.10.163): experimental

A first, small part of the mod can load on 1.10.163. It is off by default and unsupported. Its first
three runs on a real 1.10.163 install were on December 26. With commit `40291c58b9` it loaded under F4SE 0.6.23 and joined a
server, the stand-in walked, a save and a reload with it in view worked, and the game quit cleanly. With `c830cbcf31` the
menu opened, joined an address typed, pasted and chosen by mouse, closed in all three ways and went through a load while
open. The crosshair gave the friend's name, and the game quit cleanly again. With `bd84d70f03` the stand-in wore
the clothes it was given and held its pistol, whole, out and away in turns, and both came off again. One stand-in was there
after a load, the player's own inventory had not changed, it offered no talk, and other people in the world still talked.

Since then these have passed in a game too: hosting from the menu, the Steam join between two 1.10.163 games, crouching, the
gear, a stand-in going away, quicksave and load, and E at a stand-in. Enemies' shared deaths and health passed in two real 1.10.163
games on December 27 with commit `256e96acb5`: kills, partial damage, saves, loads and leaving, with no crash in 50 minutes. Still open with two real players are the second PC as
host, a joining player who walks or fights as the other one sees them, and leaving through the menu.

On every other game nothing of this runs. The plugin asks F4SE once which game it is in, and goes on as before. The versions
the mod itself runs in, and its check of the game's code, are in [HOOKS.md](HOOKS.md) ("Other game versions"). To that check
1.10.163 stays a refused version, and `GameVersions::OLD_GAME` names it for this core.

## What works on 1.10.163, what is off

| part | state |
|---|---|
| The plugin loads (F4SE 0.6.23's query and load) and writes its log | on, seen in a game |
| The multiplayer menu and its key (F1): join by address, leave, who is here | on, seen in a game |
| Other players' names on their stand-ins, under the crosshair | on, seen in a game |
| The use key leaves stand-ins alone: no offer to talk, no picking of pockets | on, E at a stand-in passed in a game |
| Stand-ins' clothes and weapons, drawn and put away | on, seen in a game |
| Stand-ins crouch, and move crouched | on, passed in a game. It did not hold in the first run, and the fix did |
| Joining a server by address | on, seen in a game. A password was not tried there |
| Other players as a settler that moves, turns and walks | on, seen in a game |
| Notices on the HUD (joined, left, refused) | on |
| Saves: no stand-in is written into one | on, quicksave and load passed in a game |
| Steam invites and Join Game | on, the join between two 1.10.163 games passed. The second PC as host is open |
| Hosting from the menu, for friends who come through Steam | on, passed in a game |
| Hosting for friends who join by address | off. Run `F4MPServer.exe` |
| Stand-ins' 3D and worn parts held until the game is done with them, against a crash as they change clothes or go | on, a stand-in going away passed in a game |
| The menu's other pages (host controls, friends, mods, settings) | off, they work on parts that are off |
| The multiplayer entry in the main and pause menus | off, its hooks are not read |
| Voice chat | off, it goes over Steam |
| Stand-ins' faces, grenades, power armor | off, addresses not confirmed |
| Pings, compass, map markers | off, addresses not confirmed |
| Enemies' deaths and health, shared | on, passed in two games. Only those a plugin placed, hostile to the player, and neither essential, protected nor unique. [How](#shared-enemies-and-combat-between-players) |
| The same enemy at a leveled spot | on, not tried in a game yet. Only those a plugin placed, and only from the first time either player meets them. [How](#the-same-enemy-at-a-leveled-spot) |
| Where enemies stand and what they do, enemies made as the game runs, combat between players | off, not brought over. What they need and the order are [below](#shared-enemies-and-combat-between-players) |
| Stand-ins in their players' factions | off, addresses not confirmed |
| Robots' parts | off, addresses not confirmed |
| Shared radio stations | off, addresses not confirmed |
| Shared loot, quests, settlements, time, weather | off, not brought over |
| The mod's crash and freeze reports | off, use Buffout 4 |

The mod has no text chat on any game, only pings and voice. The log lists the same parts at start, each ON or OFF.

## How it is switched on

`bExperimentalOldGame = true` in `F4Multiplayer.ini`. The ini the mod writes does not have the line. Without it, 1.10.163
is refused with the same box as before, and the log names this file.

None of the mod's ordinary code runs on the old game. It names over 560 engine addresses, and most have no confirmed
1.10.163 number. A separate core runs instead (`src/oldgame`). It touches 17 addresses, listed with the fields and
virtual functions it uses in `src/oldgame/Engine.h`. If the installed Address Library lacks one, the core does not start.

Beside the core, `src/oldgame/Parts.h` lists the parts and the addresses each one needs. A part is on only when all of them
were read in both games' code, which a unit test holds against `tools/oldgen/read.tsv`. At start each is looked up in the
installed Address Library, and a part that lacks one stays off. The log says ON or OFF for each, with the reason.

The menu is the mod's ordinary panel (`src/game/UiPanel.cpp`), the same code as on the current game, with 52 addresses. Its
pages are its own (`src/oldgame/Menu.cpp`), because the ordinary pages, and the ordinary session under them, reach into
about fifty other parts every frame. So the ordinary start does not run on the old game yet. The core is what runs, and the
parts are added to it one at a time.

Friends' gear goes the same way. What a stand-in wears is decided by the current game's rules (`src/game/StandInGear.h`,
`src/game/DrawMatch.h`), and `src/game/Equipment.cpp` reads the inventories and dresses it there too. On the old game it
does so with the engine's own functions alone (`DressByEngine`), where the current game goes over the console. That is 23
addresses.

- Our player's gear is only read. The code that dresses refuses our player, and any reference not made at runtime.
- A stand-in is made at runtime and kept out of saves, and what it carries is part of it.
- Nobody can take that from it, because the use key does nothing on a stand-in. If that part is off, the gear is off too.
- Left out are grenades, mines and power armor. A friend in power armor is shown in whatever else they have on.
- A gun's or an armor's effects are left off the stand-in's copy, as on the current game.

One part patches the game's code, the one for [the same enemy at a leveled spot](#the-same-enemy-at-a-leveled-spot), at two
calls. The use key's part replaces two entries in the virtual table of NPC base forms, as the mod does on
1.11.240. It hooks the game's window procedure, as the mod does on 1.11.240, and works only when the
game's own message loop hands it a message, between frames.

## Steam

The old game's `steam_api64.dll` has no `ISteamNetworkingMessages`, which carries the mod's messages between players. The Steam
client that runs beside the game has it, and the old library can ask that client for it by its version name. A check in a
real 1.10.163 on December 26 showed that `SteamNetworkingMessages002` and `SteamNetworkingUtils004` both come back, that the
relay-only setting holds, and that the relay network is ready after about five seconds.

`src/steam/OldLibrary.cpp` fills the mod's ordinary Steam table that way, and the lobby, the invites and the transport are the
ones the current game uses. What differs there:

- An interface is used only after it came back for the name it was asked for, with a function at every place the mod uses. A
  missing piece turns Steam off for the run, and the log says which in one line.
- Every connection goes through Valve's relays, whatever `bForceSteamRelay` says. That is set and read back at the start, before
  hosting and before each connection. If it does not hold, there is no connection.
- The host lets in the people in its lobby and its Steam friends, as on the current game. So a friend whose connection dropped
  comes back by itself, also after the host's lobby was made anew. The server checks the game version of everyone, with or
  without the lobby.
- The lobby is marked with the game version. A lobby with another mark, or with none, which is the current game's, is left
  again and the player told why. A current game that enters an old game's lobby is refused by the server.
- Nothing lists or searches for lobbies or friends.

The host's server runs in the game. Its UDP port is on 127.0.0.1, for the host's own game, so Windows asks no firewall
question. Its session is kept in `F4Multiplayer.oldgame.session` beside the log, one for all characters, and written beside and
swapped in. Hosting starts from the menu only, `bHost` does nothing here. A session password is asked for as on the current
game, by the ini's `sPassword` on both sides.

## Old and current games never share a session

There was no way to show from the code that mixing them is safe, so they are kept apart, with no change to the protocol or
the server. The old game's hello names its game version, as that of every version but 1.11.240 does, and the server refuses a
joiner with another version than the session's. An empty server's saved session is not asked its version, so the hash
of the old game's load order also has the game's name in front, and no plugin list goes with it. `tests/OldGameTests.cpp`
runs both kinds of game against the real server.

Two things follow.

- All old games in a session need the same plugins in the same order.
- **Give the old game's server a session file of its own.** An old game that is first on an empty server starts a new
  session, and a session saved there by current games is lost.

## First test on a 1.10.163 install

What the install needs:

1. Fallout 4 **1.10.163** (`Fallout4.exe`, Properties, Details, File version 1.10.163.0). Start it with the game's own folder
   as the working folder ("Start in" of a shortcut, or `cd` there first in a script). With another one it crashes about
   5 seconds in, before the mod matters.
2. **F4SE 0.6.23**, the build for 1.10.163, from its authors' site. Start the game with `f4se_loader.exe`.
3. The Address Library's file for that game, `Data\F4SE\Plugins\version-1-10-163-0.bin`.
4. This branch's `F4Multiplayer.dll` in `Data\F4SE\Plugins`. For the menu also the mod's `Data\Interface\F4Multiplayer`
   folder (`MPMenu.swf`), from a release's zip. Without it the menu key only gives a notice.
5. `Data\F4SE\Plugins\F4Multiplayer.ini` with these lines. The missing settings are added at the first start.

   ```
   bExperimentalOldGame = true
   sServerAddress = 127.0.0.1
   iPort = 7779
   sPlayerName = Tester
   ```

6. No other mods for the first run, but for Buffout 4, whose crash log names the address of a crash.
7. `F4MPServer.exe` and `F4MPBot.exe` from the same build. The bot is a pretend player, so one PC is enough at first.
8. For the test with two players, a second PC and Steam account with the same setup and the same plugins.

Steps:

1. Copy your saves somewhere safe.
2. Run `F4MPServer.exe --session-file oldgame.session`.
3. Start the game through F4SE and stop at the main menu. Open `Documents\My Games\Fallout4\F4SE\F4Multiplayer.log`. It should
   say `EXPERIMENTAL`, `version-1-10-163-0.bin read`, the ON and OFF list, and how many plugins there are.
4. Load a save. The log should say `game work runs on the main thread, between frames`, then
   `in the session as player 1`. The HUD says you are connected.
5. The next log line starts with `a bot beside us:`. Run `F4MPBot.exe --server 127.0.0.1:7779` with what follows it. The log
   should say `player 2's stand-in is FF......`, and a settler should walk in a circle around you, its legs moving.
6. Go through a door and come back. The settler should be gone inside and there again outside.
7. Quicksave with the settler in view, then load it. There should be one settler again, not two.
   After step 6 and this one, look at the settler's legs and back: upright, and walking when the bot walks.
8. Close the server and the bot, load the save again and look for a settler that stayed. There should be none.
9. Quit to the desktop from the pause menu. The game should close, not hang.
10. The gear. Close the bot and start it again with `--radius 0 --draw 10 --wear 1EED7,4822 --wear-then 1EED7`, or with
    other armor and guns, as base form numbers. These are a vault suit and a 10mm pistol. Turn to the settler. It should wear
    just that, and about two seconds later hold the gun, out for ten seconds and away for ten. After 30 seconds the second list replaces the first. Look for a
    gun in pieces, a gun left in the air, and clicking sounds. The log should say `stand-ins' 3D is held` as it changes, and
    `all held 3D is let go of again` with `held=0` about five seconds later. Then quicksave and load with it in view. Your own inventory
    should be what it was, and the settler should be dressed again after the load.
    Press E at it, and once more while sneaking. Nothing should happen, and only its name should show.
11. Crouching. Close the bot and start it again with `--sneak 10 --speed 60`, then once more with `--draw 17 --wear 1EED7,4822`
    added. The settler should crouch for ten seconds and walk upright for ten, its legs keeping up with the ground both ways,
    with the gun away and with it out. Look for sliding, a crouch that does not end or does not hold, and a jerk every two seconds. The log has
    a line for each change and for what is told again (`stand-in FF...... crouches`), with the graph's answers. While it crouches
    the lines for `told again` should say `stance=1 forceSneak=1`.
12. The menu. In the world press F1. The panel should open in the middle of the screen, in the HUD's color, and say which
    session you are in. The world goes on under it, and your keys and mouse should not move the player. Choose Leave, then Type
    an address, type or paste `127.0.0.1:7779` and choose Join. Close it with Esc, with F1 and with Tab, once each, and check
    that the player can move, look, shoot and use E, VATS and the favourites again each time. Open it once more and go through
    a load with it open.
13. The name. Look at the settler. The crosshair should give the friend's name, not Settler.
14. Hosting, alone. Start the game through Steam. Leave the session, then choose Host a session. The log should say `hosting for
    friends who come through Steam` and then `hosting lobby`, and the menu should offer Invite friends and Stop hosting. A bot started
    against `127.0.0.1:7779` should walk beside you as before. Stop hosting, host again, then quit the game while hosting.
15. Steam with two players, on two PCs with two Steam accounts that are friends. One hosts and invites the other, who accepts.
    The host's log should say `accepted connection from`. Both should see each other for a few minutes. The one who joined leaves
    and comes back with Join Game, then has the game killed in the task manager, and the host should lose the stand-in after about 20 seconds.
    Last, a current game tries to join and should read that the versions differ.
16. By address with two players: let the server through the firewall (UDP 7779), put its address in both inis, and meet. Each player
    should see a settler where the other one is, which follows as they walk, run, back up and turn, and which wears and holds what
    they do.
17. Enemies, with two players. Save first. Go to the same few raiders, outdoors or in the same building.
    - Each player kills one. Both should lie dead for both players, though not always in the same spot.
    - Both players shoot a third a few times without killing it, then one of them finishes it. It should fall for both, and after about
      as many hits as one player alone needs.
    - Leave one more alive, quicksave on both PCs and load it on both. The dead should still be dead, and the live one alive.

    The log's lines start with `enemies:`. Look for `told the death of` once for each one killed, in one log or in both, `killed ... here,
    as the session has it dead` where the other player killed it, and `our hit #` in one log with `taken off` in the other. Lines with
    `refused` or `left alive` give their reason.

    Passed on December 27 with two real 1.10.163 games and commit `256e96acb5`, with no crash in 50 minutes. A wounded raider healed in
    the game that did not run it, and was put back about four times a second, with a line in the log each time. The line
    now comes once for each enemy.
18. The same enemy, with two players of different levels. Save first. Both logs should say `rolls: two calls patched` near the start.
    - Both join while neither is near raiders, and both logs should then say `the session's level for leveled enemies is` with the same number.
    - Go together to a place with raiders that neither save has been to. Compare a few of them. Name, looks, clothes and weapon
      should be the same for both, and so should how many hits they take.
    - In each log look for `is built as all games pick it`. The number after the first word is the enemy's, and for the same enemy
      the `roll` number should be the same in both logs. The level should be too, unless the enemy's own is a fixed one.
    - Let one player go ahead to another new place, wait a minute, then bring the second one. The same should hold there, with
      `is built as the session has it` in the second log where the first game told its own.
    - Quicksave and load on both. The enemies should be who they were.
    - Wound one and leave it alive for a minute. Its health should stay the same in both games, with one line `healed here by nothing of our player's`
      for it in one of the logs, not a stream of them.

    Lines with `left to this game's own dice` give their reason. A few are fine, all of them would not be.

If the plugin does not load at all, send `Documents\My Games\Fallout4\F4SE\f4se.log`. If the game crashes, send the
Buffout log and `F4Multiplayer.log`.

## What was checked, and how

| what | how |
|---|---|
| The core's 17 addresses, 7 virtual functions and the fields it uses | read side by side in both games' code |
| Actor, player and reference virtual tables | the same number of slots in both games, from their RTTI (`tools/oldgen/vtables.pl`) |
| The menu's 52 addresses and the name's one, their virtual functions and fields | read side by side in both games' code |
| The enemies' 6 addresses of their own, their virtual functions and fields | read side by side in both games' code |
| Enemies' deaths and health: damage of both players, hits and deaths told twice or late, older saves, one player leaving | unit tests with two pretend games on the real server |
| The leveled enemies' 12 addresses of their own, the resolver's two calls and the fields | read side by side in both games' code, and the old game's bytes at the two calls and at the zone's scale read in its machine code |
| The same enemy for two players of different levels, a roll told by the game that ran it first, a next life, one who joins late, which call belongs to which enemy, a call that leads elsewhere | unit tests, the first ones with two pretend games on the real server |
| The gear's 23 addresses and the use key's one with the two functions it stands in for, their virtual functions and fields | read side by side in both games' code |
| The crouch's events and variables | `Fallout4 - Animations.ba2`, which holds the graphs that take them, is the same file byte for byte in both games |
| The force-sneak bit and the engine's rule for it | read side by side in both games' code, with the console's SetForceSneak (+4FFC10 and +5CE250) |
| Steam's places in the two tables | read in 1.11.240's own `steam_api64.dll`, which a unit test repeats |
| The Steam functions the mod calls by name | all are among the exports of 1.10.163's `steam_api64.dll` |
| Other games' lobbies, a current game that comes without the lobby, messages let go of, the host's server and its session file | unit tests |
| Settings, session separation, placing, direction, legs, crouch, menu key and Esc | unit tests |
| 1.11.240: every engine ID the mod names itself resolves where it did | `tools/addrcheck.ps1` before and after. It does not see the library's own numbers |
| 1.11.240: the library's numbers and function bodies | both libraries compiled and compared function by function, below |
| 1.11.240: the new CommonLibF4 | below |

Not checked in a game: the second PC as host, a joining player who walks or fights as the other one sees them, leaving through
the menu with two players, a password, long sessions, and other plugins beside it.

**The crouch that did not hold.** With `c7b47c55de` the stand-in dipped into a crouch for under half a second and stood up,
and again every two seconds. The engine stood it up. On every update `Actor::Update` (+D7B020, ID 534717) compares whether an
actor sneaks with whether it is meant to, and performs ActionSneak where the two differ. Whether it sneaks is its stance,
which the graph's own event sets as it enters the crouch (+F6EA10, ID 280728, through +DB85B0, ID 400155). Whether it is meant
to is the force-sneak bit (+130, bit 30) or its package's flag, and the core had set neither. On 1.11.240 the same rule is in
+C648A0 (ID 2229751), but there the mod runs its own update for a stand-in in place of the engine's. The core now writes the
force-sneak bit every frame. The dips came from the core telling the graph `sneakStart` again every two seconds. It is told
once now. With the gun out, the events for walking upright were also told again every two seconds without the crouch's own,
which go with them on 1.11.

**The bent pose.** In the first run the stand-in looked bent in some frames, like a crouched run. The cause was the test, not
the mod. `F4MPBot` sends one fixed height, so where the ground is higher the stand-in stood below it, and the game bent its
knees to keep its feet on the ground. A real player's game sends the height they stand at. The core had meanwhile learned to
set walk or run, standing, and the playback rate, as the mod does on 1.11. That was not the cause and stays, because a graph
never picks its gait by speed (`src/game/Gait.h`).

## The library switch on 1.11.240

CommonLibF4 now comes from the Dear-Modding-FO4 fork, which knows both games. Compared between the old and new commit:

- **Class layouts and virtual tables**, as the compiler lays them out: 1,741 classes in both, 35 differ in any way. 14 of
  those are names only. The plugin uses six of the rest. `BSGraphics::State`, `NiLight`, `TESDataHandler` and `GameVM` moved
  only fields it does not read. `BSTimer` it reads by offset, as before. `BSInputEnableManager` has its cache lock at +110 where the old library had +10C. The game's code
  (+1668D20, ID 2268249) uses +110, so a developer command that reads the fields after it is now right.
- **Virtual functions:** six tables differ. In the script machine's the names changed and the slots did not. The plugin
  uses none of the other four.
- **Since then** `main` came to rely on two places where the library differs. The input layers' locks and masks sat 4 bytes too
  low in the old library, and the new one has them right (`src/game/InputLayers.cpp` asserts it). `GameVM::saveLoad` is read
  through the library's accessor. The comparison was repeated on December 26 for the 38 library names the plugin has come to
  use since the first one. None of them has another layout or another virtual table in the new library. The classes that do
  differ are the ones above, and the plugin reads none of their moved fields by the library's name. `FrameClock` and
  `GameClock` read the frame timer's mark by offset, the same field as before.
- **The version check** compares more IDs with this library, because it brings more of its own into the DLL (888, 781 before).
  One of the new ones, the console command by its number, is shorter by one command up to 1.11.191, and that difference is
  now a known one. 1.11.169, 1.11.191 and 1.11.221 still pass the check.
- **Every function was compared** on December 26, after a review found a moved address this list had missed. The plugin and the
  library were compiled against the old commit and against the new one, and each function of the library the plugin reaches was
  compared in the machine code: the library's numbers it asks for, its offsets, its constants, its virtual slots and what it
  calls. The plugin reaches 290 of the library's numbers. All 7,002 enumerators of the old library were compared too. What
  changes for our code, and what was done:
  - **Addresses the library moved** on 1.11.240: 8, and the plugin used one. `bhkPickData::GetNiAVObject` was +18789D0
    (ID 2277764) and is now +18789A0 (ID 2277763), which asks neither about the hit handed to it nor under the world's lock.
    The safe spot search now names 2277764 itself. The old game's is ID 597770 (+1D72D40), the same code.
  - **`GetWeaponMagicDrawn`** says something else while a weapon is being put away. The old library's `WEAPON_STATE` was signed, so
    the two states of a holster read as negative and "not drawn". The new one is unsigned and says "drawn". Friends would have
    seen a weapon put away later than before. The mod now asks its own `WeaponOut`, which keeps the old answer, and a test
    keeps the library's function out of the source.
  - **`ActorState::interactingState`** is unsigned now too. The mod only asks whether it is zero. Two log lines say 2 where they said -2.
  - **`ForEachResult`** has its two names swapped. The script walks use the mod's pinned numbers, and the other walks are the
    library's own loops, which go by name.
  - **`NiAVObject::Update`** calls the game's own function (+16C8570, ID 2270101) where the old library wrote it out. The game's
    makes the same two calls and first clears two fields of the update data.
  - **Script command tables** take their length from the game's code (+5BA080, ID 2204350): 818 as before, and 524 console commands
    for 523. The plugin looks up two script commands by name.
  - **Script objects, arrays and structs** the plugin lets go of last are freed on the game's heap. The old library used the plugin's.
  - **No effect here:** an actor's script type is 41 for 40, and the game makes the same handle from both (+109A4F0, ID 2249975).
    Smart pointers take the new object before they let go of the old one.

It has not been tested in a game with the new library.

## CommonLibF4 from our own fork

The library now comes from https://github.com/Jolley71717/commonlibf4, at `231b02bc`, which is level with a commit of
Dear-Modding-FO4's. It was at their `55a0e7b9` before. What lies between was read whole, 27 commits, and nothing the plugin
uses on 1.11.240 changes.

- **Class layouts.** Two classes changed, in names and types only, and the plugin uses neither. `ShadowSceneNode` names its
  wetness texture at +320 and `Precipitation` types its handle at +78. The game's own update of the rain (+6B7A30, ID 2208820)
  reads the handle at +78 and stores its texture at +320, so both are right.
- **Virtual tables.** None changed. The new classes (grass, the jetpack effect) are not used here.
- **Addresses.** 14 of the library's IDs changed, 9 of them on 1.11.240. The plugin uses none of the 9. The one changed ID it
  does use, `TESQuest::GetAliasedRef`, is new for 1.10.163 only, 688914 (+5DCF60) where it was 847223 (+5F3840), a function next to it
  in purpose. The old game's core does not call it. It is 2207810 on 1.11.240, as before, so no row of `src/EngineIds.inl` changes.
- **The script machine.** The plugin called five of its virtual functions by slot number, because the library once had
  `CreateObject`'s two overloads in the wrong order. It has them right since before `55a0e7b9`, and the other four slots are
  the game's too (`src/game/Papyrus.h`), so the plugin now calls them by name.

## Shared enemies and combat between players

The first three steps below, deaths, health and the same enemy, run on the old game. [`tools/oldgen/combat.tsv`](../tools/oldgen/combat.tsv) lists what the ordinary code
uses of the engine for it: every engine ID, hook or patch site, virtual function by slot and field, by source file, each with its
place in the old game and whether it was read. Quests, loot, settlements, power armor and robots are left out, and so is what every
part shares (locks, strings, handles, memory), which is read already.

| | in all | read in both games | placed, not read | not placed |
|---|---|---|---|---|
| Engine IDs | 165 | 41 | 121 | 3 |
| Hook and patch sites | 41 | 3 | 34 | 4 |
| Virtual functions | 24 | 10 | 13 | 1 |
| Fields | 109 | 33 | 76 | 0 |

A field counts as placed when the library has one layout for both games. By source file, an ID used by several counted in each:

| step | source (`src/game`) | what for | IDs | sites | slots | fields |
|---|---|---|---|---|---|---|
| 1 | `WorldSync`, deaths only | who died, and the same one killed here | 4 | 0 | 1 | 5 |
| 2 | `CopyWatch` | health, and hits on a copy | 3 | 0 | 2 | 12 |
| 2 | `EventTap` | the engine's hit and death events | 5 | 2 | 0 | 0 |
| 3 | `RollHook` | the same enemy out of a leveled list | 11 | 3 | 0 | 3 |
| 4 | `NpcSync` | who runs which actor, positions | 12 | 0 | 4 | 12 |
| 4 | `Puppets` | a copy held, moved and animated | 34 | 2 | 10 | 30 |
| 4 | `ConsoleQueue` | console commands (moving, killing) | 3 | 1 | 0 | 0 |
| 4 | `SaveGuard` | copies kept out of saves | 9 | 0 | 3 | 5 |
| 4 | `NpcNaming` | names | 2 | 0 | 0 | 0 |
| 5 | `WeaponFire` | shots and swings seen by the other | 17 | 0 | 1 | 10 |
| 5 | `MuzzleFlash` | their flash | 4 | 0 | 0 | 5 |
| 5 | `CombatReactions` | whom an enemy turns on | 8 | 1 | 0 | 0 |
| 5 | `InertShots` | shown shots that hurt nobody | 12 | 7 | 0 | 11 |
| 6 | `RealHits` | a player's hit on a player | 8 | 0 | 0 | 11 |
| 6 | `FriendBlasts` | blasts and fire | 7 | 9 | 0 | 7 |
| 6 | `KillBlasts` | a crash in the console's kill | 4 | 2 | 0 | 2 |
| 7 | `Spawns` | enemies the game makes as it runs | 5 | 0 | 0 | 0 |
| 8 | `CreatureKills`, `KillMoveSync`, `GrabSync` | kill moves and grabs | 24 | 3 | 2 | 2 |
| 8 | `Downed` | a player down instead of dead | 33 | 11 | 1 | 2 |

**The way: the core uses the ordinary rules, as the gear does.** The ordinary files do not run there. `NpcSync.cpp` alone includes
about 80 of our headers and works inside a session that asks quests, settlements, companions and the story every frame, so it could only
be switched on with nearly everything else. Most of the 41 sites would have to be read before the first enemy is shared, and a
wrong one crashes the game. What decides things is already free of the game and tested (`SessionDeaths.h`, `NpcClaims.h`,
`CopyDown.h`, `MirrorClock.h`, `PlayerHitRules.h`), and the server and its messages stay as they are. The core gets a small file for
each step, with only the addresses that step needs, and the current game is not touched.

The order:

1. **Shared deaths** (written). An enemy one player kills falls dead for the other.
2. **Health** (written). Damage to an enemy counts in both games, from the engine's hit event, still with no hook.
3. **The same enemy** at a leveled spot (written). The first step that patches the game's code, at two calls.
4. **Who runs an enemy, and where it stands.** One game runs it, the other holds its copy and moves it. This is the first step that
   replaces virtual functions of every NPC, and the largest. Until then each game runs its own, so the two can stand in different
   places and the body falls where each game had it.
5. **Its attacks,** and the shots of friends and enemies as the other one sees them.
6. **Players hurting players,** and blasts.
7. **Enemies the game makes as it runs.** Until then only those placed by a plugin are shared.
8. **Kill moves, grabs and being downed.**

**Deaths and health, as written.** The rules are in `src/oldgame/EnemyRules.h`, free of the game, and use the current game's own books
(`SessionDeaths.h`, `CopyHealth.h`, `CopyKill.h`, `DamageHold.h`, `HealthShare.h`, `NpcClaims.h`, `NpcHold.h`). The game side is
`src/oldgame/Enemies.cpp`. The messages and the server are unchanged.

- Each game moves its own copy. One of them runs the enemy, which here only says whose health for it counts. The first game that has it
  loaded gets it, and lets go of it after five seconds out of sight.
- What a player takes off an enemy the other game runs goes there as a numbered hit. That game takes it off once and says where the health
  stands. A hit told twice changes nothing, and one refused is given back.
- An enemy that falls is told once, with no place. One that falls because the session has it dead is not told again.
- After a load the session is asked for its dead, and nothing is claimed until they came. An enemy the session has dead is killed
  again. One it does not name stays as the save has it. A body that was dead when first seen is never told.
- Left alone, with the reason in the log, are those that are essential, protected, unique or not hostile, and those no plugin placed.

What is left out:

- Where an enemy stands and whom it fights. The bodies lie where each game had them.
- Hits of companions, turrets and traps, and fire or blasts that name no attacker, on an enemy the other game runs. That health is given back.
- Taking an enemy over from the game that runs it, and bodies already in the host's save.
- Enemies made as the game runs, such as random encounters.
- Experience for a friend's kill.
- If another plugin stops the game's hit event before it reaches ours, our player's hits on an enemy the other game runs are given back.
  A killing shot still counts, because the game names the killer.

**What deaths and health need, read in both games.** They patch nothing and replace nothing.

| what | current | old |
|---|---|---|
| `TESDeathEvent`'s source, read but not used | +531490 (ID 2201833) | +442550 (ID 1465690) |
| `TESHitEvent`'s source | +533FA0 (ID 2201886) | +444670 (ID 1411899) |
| The actor values, with the health's info at +D8 | +263440 (ID 2189587) | +6B1F0 (ID 405390) |
| The process lists, with the high actors at +40 | +30E71C0 (ID 4796160) | +58CEE98 (ID 1569706) |
| An actor's health at most, slot 02 | +CC9550 (ID 2230981) | +DF6DD0 (ID 830312) |
| Damage to it, slot 06 with modifier 2 | +CC9B40 (ID 2230986) | +DF7110 (ID 1494093) |
| Health given back, slot 08 | +CC9AB0 (ID 2230985) | +DF7080 (ID 710061) |
| The kill, which the console's kill calls | +C61800 (ID 2229715) | +D78330 (ID 1523716) |
| `Actor::GetHostileToActor` | +C7BBA0 (ID 2229968) | +D91080 (ID 1148686) |
| `Actor::CalculateEssentialProtected` | +C5B2B0 (ID 2229621) | +D71E60 (ID 1085880) |

- The hit event is sent from two places, both through its ordinary source (+52CF80 and +52D0B0, IDs 2201637 and 2201638, old +436070
  and +4361A0, IDs 708603 and 1133049), so an ordinary sink hears it and neither place needs a hook. The first gives the target at +E0 and
  the cause at +E8. The second gives the hit's data, with the attacker at +40 and the target at +44 as handles, and +100 says so. The core
  takes the two names and falls back on the handles.
- An actor value's own flags stand at another offset in the old game (+16C for +1AC). The core does not read them.
- A death is seen by the life state of each enemy, read every frame, and the killer at +384. The death event is not needed for it.
- The death event holds the dying one at +00, the killer at +08 and at +10 whether it is dead or begins to die. The kill sends it as the
  fall begins (+CA00C0, ID 2230339, and +DB27B0, ID 319011) and another function at its end (+C953C0 and +DA8870).
  The source has the library's layout, so a sink registers as on the current game.
- The kill takes the actor, the killer or none, the damage, whether to send its events and whether to ragdoll at once. It goes through
  the engine's task queue to the actor's virtual function 117. With no killer it kills neither an essential nor a protected one, only
  puts them down, by the same test in both (+C5B410, ID 2229623, and +D71FD0, ID 101434). So the core asks for the two flags first
  and leaves such a one alone.
- It does not blow up the torso, which the console's kill does afterwards. That is where the console's crashes on a body without a
  limb value, in both games, and the core stays clear of it.
- Fields, the same in both: Actor +43C bits 18 (essential) and 19 (protected), the killer +384, the life state at +130 bits 17 to 20
  (1 dying, 2 dead, 5 recycled, 7 essential and down), and the base form's flags +70 (bit 1 essential, bit 5 unique, bit 11 protected).

The test for it is step 17 [above](#first-test-on-a-110163-install), which passed.

**Healing.** The engine heals a wounded enemy by itself, in every game, on each of its updates (+CC8990, ID 2230971, and +DF6270, ID 90360).
The rate (+CC8E40, ID 2230977, and +DF66C0, ID 301180) is a hundredth of the enemy's HealRate times its health at most, and another number
goes in while it fights. So both games heal it. The healing in the game that runs it is the truth and comes over as its reports, and the
healing in the other one is taken off again. The current game does the same for a copy (`CopyWatch`), and says it once and then
counts. The core does so too now. Between two such corrections the health is off by at most about a hundredth of the
enemy's health plus a tenth of a second of healing. The engine can pause the healing of one value (+D0D2B0, ID 2232004, and +E47140, ID 1224786), which the
current game uses for an enemy just taken over in a fight. It is read, and not used here.

Open, and used nowhere:

- The body of `IsDead` (slot C0) is missing from the old game's text. The kill calls the same slot in both games, but what it answers
  was not read. The core reads the life state itself. The child test (slot 7E) is missing there too, and only the kill asks it.
- The virtual function 117 is long, and only its beginning, the test above and the event it sends were compared.
- Not placed: the update of fire and gas on the ground (ID 2236802) with its two calls, and two camera starts
  of a downed player (IDs 2248365 and 2248423) with their calls.
- `Actor`'s virtual function 9F, the animation update, stands at the same slot in both tables, but the tool could not match the two
  (+C67750, ID 2229769, and +D7DBA0, ID 530251). It has to be read before step 4.

### The same enemy at a leveled spot

A raider placed from a leveled list is rolled by each game as it first loads, at its own player's level. So two players saw two
raiders at one spot. The session already has an answer for the current game ([SHARED-ROLLS.md](SHARED-ROLLS.md)), and the core uses it as it is.
Every game picks from the session's number, the session's level, the reference and how often that one died, with the same dice
(`src/game/SharedRoll.h`), so all pick the same without asking each other. What the core adds is in `src/oldgame/RollRules.h`, free of the game, and
`src/oldgame/Rolls.cpp`. The server and its messages are unchanged.

- Each game now tells the server its player's level and difficulty, which the session's are made from.
- The game that runs an enemy tells the session what it is there, once. The other game builds that one, if it has not built its own yet.
- An NPC whose level is its player's times a number gets the level of its own that the session gives it.
- After a death the next enemy at that spot is another roll, the same in both games.
- `bSharedRolls = false` turns it off, as on the current game.

What is left out:

- An enemy that a save already has, or that was loaded before the session was joined, stays as it is. The core joins after a load,
  so the enemies around a player at that moment are that game's own.
- Enemies made as the game runs, which wait for step 7, and Curie, whom her quest rolls.
- Levels across a load. The level given to an enemy is set on the NPC the game built. What the old game makes of it when a save is loaded was not read, so there
  it may be each player's own again. Health is shared as a share of the whole, so deaths and hits still agree.
- Leveled items. What a raider carries comes from the same lists in both games, but the dice for each item are each game's own.

**Why it needs a hook.** The 13 NPCs an enemy is put together from are rolled and used inside one function, the resolver, with nothing in between
that tells anybody. The one virtual function called there (slot 7 of the NPC's base data) is not told for which reference. A reference is not in
memory before its cell loads, so it can't be written ahead of time, and one changed afterwards shows it only at its next load.

**What is patched.** Two calls in the resolver, and nothing else.

| what | current | old |
|---|---|---|
| The leveled actor's resolver | +309B10 (ID 2192884) | +148C40 (ID 382446) |
| Its call that asks whether the reference has its roll | +CB | +CE, `E8` at +148D0E |
| Whether it has | +5639E0 (ID 2202656) | +4801C0 (ID 544297) |
| Its call that builds the NPC from the 13 templates | written out in the resolver | +52B, `E8` at +14916B |
| That build | the same, with the patch place +5BF in it | +149340 (ID 472572) |

At the first call the core asks the game's own function, and if the enemy has no roll yet it decides one. At the second call it puts
those 13 NPCs into the resolver's own array and calls the game's own build. The resolver then keeps that array on the reference, as it does
with its own roll, so a save holds an ordinary leveled enemy and needs nothing of the mod.

**+5BF is not needed.** That was the one place in the resolver the tool could not find in the old game. It is where the current game loads the address
of the array of templates for the build, and the mod reads it there only to know the resolver's frame. The old game has the build as a function
of its own, which is handed the array as its second argument, so there is nothing to look for.

**Why it is safe.**

- Before anything is patched, both places have to hold a call (`E8`) that leads to the function read there, and the zone's scale has to be loaded
  by the instruction read there. If one of them differs, because of another plugin or another exe, nothing is patched, the part is off and the log says why.
- It is patched as the plugin loads, before the game has loaded any cell.
- Both hooks call the game's own function every time. Without a session, or without a decision, the game does what it always did.
- A decision is used only in the run of the resolver it was made in. The two calls push their return address to the same place on the stack, so an
  enemy built inside another one's run, or on another thread, can't take it. The NPC it was placed as has to be the same too.
- A roll that names an NPC this game lacks is not used.
- Should a read of the game's data fail, that is caught, and the part is off for the rest of the run.

**What it reads.**

| what | current | old |
|---|---|---|
| The reference's encounter zone | +562950 (ID 2202627) | +47F420 (ID 1413642) |
| The zone in its extra data | +285A40 (ID 2190356) | +901C0 (ID 1520699) |
| The cell's own zone | +4C9480 (ID 2200243) | +3B3420 (ID 710612) |
| The zone that stands for none | +31ED400 (ID 4798032) | +59D6470 (ID 1254572) |
| A zone's level for the player, with its scale at +4A in both | +494EC0 (ID 2199472) | +372D70 (ID 917456) |
| An easy or a boss placement | +284C90 (ID 2190331) | +8F5D0 (ID 1578631) |
| The difficulty | +D6D600 (ID 2233056) | +EB06B0 (ID 922962) |
| Its legendary multipliers | +6CEEA0 (ID 2209078) | +664D10 (ID 746800) |
| An actor's level | +C633E0 (ID 2229734) | +D79E90 (ID 661617) |

Read beside them, and only to understand the others: the copy from the templates (+6580A0, ID 2207448, and +5B81B0, ID 250940), the
write of the roll to the reference (+563A10, ID 2202657, and +4801F0, ID 278061, then +284F90, ID 2190339, and +8F880, ID 1457828), the
roll of a list (+317DE0, ID 2193260, and +15C590, ID 507405, then +317630, ID 2193259, and +15BDB0, ID 603811) and an NPC's level (+30A7E0, ID 2192891, and
+1497F0, ID 151866). The fields are in `src/oldgame/Parts.h`, the same in both games: a zone's bounds and flags at +31 to +33, a leveled list's entries at +18, their
count at +29 and its flags at +2B.

Whether the reference is dead is read from its life state, not asked of `IsDead`, whose body is not in the old game's text.

The test for it is step 18 [above](#first-test-on-a-110163-install).

## What is left

The matcher (`tools/oldgen`), run again on December 26 with everything `main` has gained since:

| | count |
|---|---|
| Engine IDs in play | 865: 565 named by the plugin, 264 the library's, 36 virtual tables |
| Old-gen number known, from the library or shared by both games | 399 |
| Matched by the tool, a candidate until someone reads it | 419: 382 high confidence, 37 medium. 135 differ in size or calls |
| Not matched, to find by hand | 47, of which 9 are found and read |
| **Read in both games' code and confirmed** (`tools/oldgen/read.tsv`) | **137** of today's IDs: 98 known, 30 matched, 9 by hand |
| Matched and still unread | 389 |
| By hand and still unknown | 38 |
| Hook and patch sites | 193: 145 make the same call, 7 are the same instruction, 12 look different, 29 not placed. Three are read, all in the leveled enemies' step. The old game is patched at two calls |

The version check's table has 888 rows, as it also has the types the plugin casts to and counts the library's numbers its own way.

The 38 unknown ones by what needs them:

| part | unknown |
|---|---|
| Settlements (scrapping, budget, conveyor belts, the caravan menu) and workbench storage | 11 |
| Riding (the vertibird's seats) | 3 |
| Shared leveled items | 3 |
| Radio | 3 |
| Engine trace | 2 |
| VATS targets | 1 |
| Downed players | 2 |
| Crash guards (bone strengths, cell effects, textures at exit, the Creations menu) | 5 |
| Gear, quest markers, story, autosave, synced animations, the use key, blasts, texture hand-over | 1 each |

All 30 of the tool's candidates that were read turned out right. A second check, by virtual table slot, agreed with the 17
candidates it could compare. Only the plugin's old-gen numbers in `src/oldgame/Engine.h` are used on the old game.

In order:

1. With two real players: the second PC as host, a joining player who walks and fights as the other one sees them, and leaving
   through the menu. After that a session of its own for each character.
2. The test of the same enemy at a leveled spot (step 18), then the steps after it in [shared enemies](#shared-enemies-and-combat-between-players).
3. Friends' faces.
4. Bring over one part at a time: read its addresses and layouts in both games, write its old-gen numbers in, and let it run
   there behind its `Runtime::Feature`.

Struct layouts known to differ on the old game, from the library: `BSTimer`, `UI`'s tail, `BSGraphics::State` from +A8,
`RenderTargetManager`, `BSShader`, `GameVM`, and Papyrus functors. Any part that reads one needs the library's accessors.
