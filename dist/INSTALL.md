# F4Multiplayer: install and play

Four players by default; the host can allow more (`iMaxPlayers`, see [Settings](#settings)). Everyone needs:

- Fallout 4 **1.11.240**. The older versions 1.11.169, 1.11.191 and 1.11.221 are **experimental**, and only 1.11.191 has been played with two players (see [Older versions of the game](#older-versions-of-the-game)). The mod checks the game's version at start-up, not the store it came from. It is built and tested on the Steam version, and Steam brings invites, *Join Game*, the friends list and voice chat; without Steam you can still host and join by address (see [Playing without Steam](#playing-without-steam))
- Windows, or Linux / Steam Deck through Proton (see [Linux and Steam Deck](#linux-and-steam-deck): start the game through Steam there)
- [F4SE 0.7.9](https://www.nexusmods.com/fallout4/mods/42147?tab=files): copy `f4se_loader.exe` and `f4se_1_11_240.dll` next to `Fallout4.exe`
- [Address Library for F4SE Plugins](https://www.nexusmods.com/fallout4/mods/47327?tab=files) (1.11.240 file)
- This mod: install the zip with Vortex or Mod Organizer 2 (or extract it into `Fallout 4\Data`: both its `F4SE` and `Interface` folders)
- Ideally **the same mods** as everyone else, in any order: what comes from a mod only one of you has (its NPCs, items, quests) is left out in the other game

**Everyone must use the same version of this mod.** Back up your saves (or start a fresh one)
before playing; this is an alpha.

Always start the game with F4SE (`f4se_loader.exe`, or your mod manager's F4SE launcher).

The mod checks this at start-up. With a game version the mod does not know (the old-gen 1.10.163, a newer patch), or with a cut-off Address Library file, a box says what is wrong and the mod is off for that launch. Without the Address Library's file for 1.11.240 (`version-1-11-240-0.bin` in `Data\F4SE\Plugins`, deployed by your mod manager), F4SE itself says so before the mod loads ("address library needs to be updated") and turns the mod off. Either way F4SE may then ask whether to go on: choose the answer that keeps playing, and the game starts without the mod. When the mod loads, the first lines of `F4Multiplayer.log` always name the game version, the F4SE version, the Address Library file and whether Steam is running.

## Older versions of the game

The mod is built for and tested in Fallout 4 1.11.240. It does not run in 1.10.980 and 1.10.984 yet. There it only compares the game's code with what it needs, writes the result to `F4Multiplayer.log` and stays off. It also loads in 1.11.169, 1.11.191 and 1.11.221, as an experiment. Two players have played a short test in 1.11.191. **The other two have only had a short test alone.** Back up your saves first.

- Install the F4SE made for your version of the game (its DLL has the version in its name, `f4se_1_11_191.dll` for 1.11.191) and the Address Library's file for that version.
- When the game starts, the mod compares the game's code with what it needs. What is missing or different is turned off, and when it is something the mod can't do without, a box says so and the mod is off for that launch.
- After a save loads, a notice says that this version is experimental. `F4Multiplayer.log` lists what is off, in the lines that begin with `Engine check:` and `Hook sites:`. Please send that log with any report.
- Everyone in a session needs the same version of the game. A player with another one can't join, and is told which version the session plays.

## Other mods

To share a mod's content, everyone needs the same version of that mod. What comes from a mod only one of you has is left out in the other game. These are the mods we know about so far:

- **[America Rising 2](https://www.nexusmods.com/fallout4/mods/75767)** works in our tests. We played its first missions and a few later ones together, not the whole story.
- **Fallout 34** works in two-player co-op, tested by a player on 1.11.240. Its Fallout 3 and New Vegas quests and dialogue may not be shared yet ([#855](https://github.com/Jolley71717/F4Multiplayer/issues/855)).
- **[Workshop Plus](https://www.nexusmods.com/fallout4/mods/35005)** works from F4Multiplayer 0.40.3 on. On older versions, flying in workshop mode crashes the game in a session.
- **[Sim Settlements 2](https://www.nexusmods.com/fallout4/mods/47976)** partly works. Friends see the plots, but many buildings are still incomplete on their screen.
- **[New Equipment Overhaul (NEO)](https://www.nexusmods.com/fallout4/mods/65761)** has a known problem. Friends may see your character without armor.
- **[Fusion Vehicles](https://www.nexusmods.com/fallout4/mods/112130)** has a known problem. You can drive, but the vehicle is invisible.
- **Fallout: London** doesn't work yet, because it needs Fallout 4 1.10.163.

## Linux and Steam Deck

F4SE and this mod run under Proton, and a Linux player can play with Windows players (the same mods, in any order, as above).
What matters is that **Steam starts the game**: Steam puts its overlay into a game only when Steam itself launches it.
Started any other way (a mod manager running `f4se_loader.exe` straight in the Proton prefix, a "non-Steam game"
shortcut), Shift+Tab, *Invite to Game* and the F1 menu's invite do nothing, and the game may not reach Steam at all
(then only joining by address works: see [Playing without Steam](#playing-without-steam)).

1. Install F4SE, the Address Library and this mod into the game folder as on Windows
   (`steamapps/common/Fallout 4`, with `Data/F4SE/Plugins/F4Multiplayer.dll`, the
   `F4Multiplayer` folder and the Address Library's `version-1-11-240-0.bin` side by side), and
   `Data/Interface/F4Multiplayer/MPMenu.swf` (without it the F1 menu is a plain message box).
2. Make Steam's Play button start F4SE. Either:
   - Steam > Fallout 4 > Properties > General > **Launch Options**:
     `bash -c 'exec "${@/Fallout4Launcher.exe/f4se_loader.exe}"' -- %command%`
   - or the loader as the game: rename `Fallout4Launcher.exe` to `Fallout4Launcher.exe.bak`, then copy
     `f4se_loader.exe` to `Fallout4Launcher.exe`. A game update can put the launcher back: do it again then.
3. Start Fallout 4 from Steam (Library, Play). In Amethyst or another Linux mod manager, pick its *Steam* launch (or
   deploy, then press Play in Steam), not a direct start of `f4se_loader.exe`.
4. In the game, Shift+Tab should open Steam's overlay, and F1 the multiplayer menu.

Use **Proton 9 or later** (or Proton Experimental). With older ones, Wine's DirectInput can keep the keyboard from
the mod, so F1 and the other hotkeys do nothing.

`WINEDLLOVERRIDES` is not needed for F4SE or this mod. Only a mod that puts its own Windows DLL next to
`Fallout4.exe` (an ENB's or ReShade's `d3d11.dll` / `dxgi.dll`, a preloader's `winhttp.dll` or `version.dll`) needs one,
for that DLL: `WINEDLLOVERRIDES="dxgi=n,b" bash -c 'exec "${@/Fallout4Launcher.exe/f4se_loader.exe}"' -- %command%`.

Linux file names are case sensitive. Wine looks past case on its own, but if a mod manager made a second folder that
differs only in case (`Data/f4se/plugins` beside `Data/F4SE/Plugins`, as real folders rather than links to one
folder), Wine may only look in one of them: keep all of F4SE's plugins in one.

The logs are inside the game's Proton prefix:
`steamapps/compatdata/377160/pfx/drive_c/`, then the `steamuser` folder in its `users` folder, then `Documents/My Games/Fallout4/F4SE/F4Multiplayer.log`
(under `~/.local/share/Steam/`, or `~/.var/app/com.valvesoftware.Steam/.local/share/Steam/` for Steam's Flatpak, or the
Steam library folder the game is installed in). F4SE's own `f4se.log` is beside it: it says whether
`F4Multiplayer.dll` loaded. The mod's log starts with lines saying what it runs on and how the game was started:
"Launch: this game was not started by Steam" means the overlay is missing (see step 2), and "Steam is not available
to the mod" says why invites and Join Game are off. The saved session and the other per-player files are in that
same folder.

## Settings

Edit `Data\F4SE\Plugins\F4Multiplayer.ini`. The mod writes the file the first time the game starts with it, with
every setting at its default and a note on each (so it is not in the zip, and updating the mod never replaces it:
your settings stay, and settings a new version adds are appended at the end at their defaults). In Vortex or Mod
Organizer 2 the file is where the game's `Data\F4SE\Plugins` folder is for them (Vortex: the game's own folder; MO2:
its `overwrite` folder). The file is read when the game starts: change it, then restart the game. Most settings can
instead be changed in the game, in the F1 menu's *Settings*: a change there is saved to the file and applies at once,
unless the menu says it waits for your next session, the next start of the game or (the host's rules) the next
session you host. See [In the F1 menu](#in-the-f1-menu) for which are there.

If the mod can't write in `Data\F4SE\Plugins` (the folder or the file is read-only, or Windows keeps the game's
folder from being written to), it still runs: every setting the file lacks, or all of them when there is no file, is
at its built-in default, nothing you change in the F1 menu is kept for the next start, and `F4Multiplayer.log` says
why ("could not be written"). Make the folder writable, or create `F4Multiplayer.ini` there yourself (an empty file
will do) and start the game again. Save the file as UTF-8 or plain text: one saved as UTF-16 (older Notepads call it
"Unicode") is not read and is left as it is, and the log says so. The same goes for a file another program has open
in a way that keeps the mod from reading it (some editors, a virus scan or a cloud sync in the middle of its work):
the mod never writes to a settings file it could not read, so a switch changed in the F1 menu at that moment holds
until you close the game and is not saved, and the log says so ("can't be read right now").

Updating from 0.21.0 or earlier with a mod manager: those versions had the file in the zip, so the manager counts it
as the old version's and removes it with that version. Copy your `F4Multiplayer.ini` somewhere first and put it back
in `Data\F4SE\Plugins` after the update. From this version on there is nothing to do.

One player hosts:

```ini
bHost = true
```

The host's game starts hosting once it is in the world (not at the main menu, and for a new
character not until it is out of Vault 111). Friends who try to join earlier are told the host isn't
in the game yet, and their game tries again by itself.

Everyone else keeps the defaults, apart from the settings of their own (see [Your own settings](#your-own-settings)).
Players are named after the character they play (`sPlayerName = character`;
your Steam name stands in until a new character has a name). Set `sPlayerName` to a name of your own, or leave it
empty to use your Steam name. The name is sent when your game connects.

The mod's messages and its F1 menu follow the language the game is set to (English, Russian, Spanish,
German, French, Italian, Polish, Brazilian Portuguese, Japanese, Simplified and Traditional Chinese). Set `sLanguage` in
`F4Multiplayer.ini` to pick another (`en-gb` is English with UK spelling; `uk` or `ua` is Ukrainian, which the game
itself doesn't have). The texts are in
`Data\F4SE\Plugins\F4Multiplayer\lang`, one file per language; each file's first line says whether it is a first machine
translation or has been reviewed against the game's own terminology. Those files are the mod's: every update brings
its own, so a change made in them is gone after the next update. To correct a language or add one, put your texts in a
file of your own beside the mod's log, `Documents\My Games\Fallout4\F4SE\F4Multiplayer_lang_<code>.txt` (for Russian,
`F4Multiplayer_lang_ru.txt`; for a language the mod doesn't have, pick a short code and set `sLanguage` to it): the same
`key = text` lines, only the ones you change (copy them from the mod's file and edit the text after each `=`, keeping the
`{placeholders}`). Your texts go over the mod's, no update touches the file, and the mod's page is glad to have it.
Russian and Ukrainian show on a game in any
language: the game's fonts have Cyrillic letters, Ukrainian's і, ї, є and ґ included. Japanese and Chinese need the game itself in that language: an
English game has no font for them and shows boxes instead (a friend's name written in them shows as boxes too). Arabic is not shipped: the game has no Arabic font and does not shape right-to-left text, so it waits for a font mod to be proven (a reviewed file is ready in the repository).

Friends join through Steam: no ports, IP addresses or VPNs (joining by an address you type is described below). Only Steam friends of the host (or players the host invites)
can join. Optionally set the same `sPassword` for everyone.

Between two players who aren't Steam friends (a friend of a friend can join too), the traffic always goes through Steam's
relays, so neither sees the other's IP address. Between Steam friends, Steam may connect the two PCs directly, as each
player's own Steam settings allow, and then they can see each other's address. To hide yours from everyone, turn on
*Force Steam relay* (F1, *Settings*, *Game*, or `bForceSteamRelay`): all your Steam connections go through the relays,
whether you join or host. It can be slower. Joining or hosting by address, without Steam, always shows the address.

Without Steam, the host's game hosts on a UDP port instead and friends join by its address: see [Playing without Steam](#playing-without-steam).

Friends may have other mods than you, or the same ones in another order: the mod matches what you
share by plugin file name, so a reorder changes nothing. What comes from a mod only one of you has (an
NPC, an item, a quest, a settlement piece) is left out in the other game, and the joiner is told which
mods differ (F1, *Compare mods*). To share a mod's content, everyone needs that mod. Two versions of one
mod count as the same mod, so keep those the same. The host can list cosmetic plugins (textures, sounds,
UI) in `sIgnoredPlugins` (comma-separated) so the joiner is not told about them.

### In the F1 menu

F1, *Settings* has a page for each group of your own settings, and *Session options* (a row of it) a page for each
group of the host's rules. Each row shows its value: a row with two values flips when you choose it, one with more
opens the list of its values. A value written in the ini by hand that the menu doesn't offer is shown as it is, until
you pick another.

- *Friends you see*: `bFriendFaces` (from your next session), `bGrenadeInHand`, `bFriendShotTrails`,
  `bCompassMarkers`, `bFriendsOnMap`, `bFriendsOnMapNames`, `fFriendsOnMapScale`.
- *Voice*: `bVoiceChat`, `bVoiceOpenMic`, `fVoiceRange`, `bSpokenLines`.
- *Playing together*: `bVatsSkipsFriends`, `bVatsSkipsFriendsCompanions`, `bLendPowerArmor`,
  `bPutAwayOwnSettlements`, `bPutAwayWalkThrough` (from your next session), `bHideTutorials`.
- *Sharing*: `bSyncQuests`, `bSharedRadiants`, `bShareMap`, `bSyncTime`, `fXpShare`.
- *Game*: `bFastLoading`, `bRunInBackground`, `bForceSteamRelay` (from your next session), `sPlayerName` (your character's name or your Steam name, from your
  next session; a name of your own is written in the ini), `sLanguage` (from the next start of the game).
- *Password*: `sPassword`. The hotkeys are on the main page's *Keybinds*.
- *Session options*, which count at once in the session you host, but for the ones marked *: *Session and story* (`iMaxPlayers`, `bSaveSession`, `sStory`*,
  `sQuests`*, `bShareModQuests`*, `bSaveOnDown`), *Combat and enemies* (`bFriendlyFire`, `bRealTimeVats`, `bGroupVatsSlowdown`, `fGroupVatsSpeed`,
  `sNpcLevel`, `sLegendaryDifficulty`, `iGroupDifficulty`, `iCatchUpXp`, `bCreatureKillMoves`), *Down and revive* (`bRevive`,
  `iBleedOutSeconds`, `fReviveSeconds`, `iReviveHealth`, `iMaxRevives`, `iReviveWindowMinutes`,
  `iReviveCooldownSeconds`, `bReviveOutOfCombat`, `bDownedCrawl`, `bGroupRestart`) and *Loot and settlements*
  (`bPerPlayerLoot`*, `bContainerGifts`*, `bSharedStorage`*, `bSharedWorkshop`*, `bSharedWorkshopEdit`,
  `bShareGuestBuilds`, `bSharedRadio`, `sWhoBuilds`, `bSharedAttacks`). Those marked count from the next session you host. Anyone can set them, for a session they host; in
  a friend's session the page says the friend's are the ones in play.
- *Host a session* sets `bHost` once hosting has started (your own game is in the session), and *Stop hosting*
  clears it; *Host controls* sets `bDirectJoin` and `sAllowedAddresses`.

Only in the ini: `sTransport`, `iPort` and `sServerAddress` (the menu's *Join by address* needs none of them),
`sIgnoredPlugins`, `sQuestModsLeftOut`, `iPuppetBaseForm` and `iMyAppearance` (plugin names and form ids, typed rather than chosen),
`iFastLoadingSeconds`, `bPingHintShown` and `bMoreQuestsAsked` (kept by the mod itself), and the ones for the mod's developers and bug reports (`bMenuIcons`, `bMenuBadges`,
`bSharedRolls`, `bChainHooks`, `iHangSeconds`, `bHangDump`, `bCrashReport`, `sLogLevel`, `bDevChannel`, `iDevChannelPort`).

### Host settings

These count only in the host's `F4Multiplayer.ini`. A guest's own value of them is not used: the game takes the
host's when it joins, so there is nothing for a guest to set. The two exceptions are `sPassword` (a guest joining a Steam friend proves
theirs as the password to join) and `iPort` (a guest joining without Steam connects on their own `iPort`, unless
`sServerAddress` names a port). The ini is read once, when the game starts: after editing it by hand, restart the
game before you host. A change in the F1 menu's *Session options* is saved at once but counts from the next time you
host: choose *Stop hosting*, then *Host a session* again.

- `iMaxPlayers` (4): how many players can be in the session at once, the host included. More is allowed, but each
  extra player adds traffic and NPC work for the host, and sessions of more than two players have been tested
  less. A guest who comes when it is full is turned away.
- `sPassword` (empty): if set, a guest must know it to join. A Steam friend has the same password in their own
  `sPassword` (the F1 menu's Settings > Password sets it too); a friend joining by address types it when the menu asks.
  The host can type, make up or remove it while hosting. It is never sent as typed: a guest's game proves it.
- `iPort` (7779): the UDP port the host's game listens on. Guests only need it when they join without Steam.
- `sAllowedAddresses` (empty): the only addresses that can join by address (over UDP: a LAN, a VPN or a forwarded
  port), IPv4 addresses or ranges split by commas, like `203.0.113.7, 198.51.100.0/24`. Empty, every address can.
  Steam friends and the host's own PC are never kept out. Home internet addresses can change, so a friend who suddenly
  can't join may need their new one added. The F1 menu's *Host controls*, *Allowed addresses* edits it while you host,
  for the next connection at once (players already in stay).
- `bFriendlyFire` (false): on, players can hurt each other with weapons. Off, only enemies hurt a player. The host can change it while playing, and everyone is told.
- `sStory` (shared): `shared`, the main story and the faction quests move along for everyone. `own`, each guest plays
  them in their own game. Side quests are shared either way. See [What is shared](#what-is-shared).
- `bShareModQuests` (true): in beta. With `sStory = shared`, Vault 88's quests (Vault-Tec Workshop) and the
  stories of quest mods are shared too. Every player needs the same version of the mod. One whose files differ
  plays the quests that differ alone and is told which on screen, and so is one who doesn't have the mod. On a dedicated
  server, the first player with it on decides. A mission that takes a player somewhere takes everyone along after a
  warning, wherever they are. The game's own quests are shared as they are without it. Mod authors
  can add a small text file for what can't be read off their scripts (`docs/COOP-RULES.md` in the repository).
- `sQuests` (safe): with `sStory = shared`, `safe` shares more quests with the story: the misc quests and Far Harbor's
  and Nuka-World's own quests that play out the same in every game (Diamond City's and Goodneighbor's errands, the
  "talk to" pointers, Nuka-World's park quests), and the places' own quests that show no objective (a dungeon's
  events, the Castle's waves, the Prydwen's arrival). Whoever moves one on moves everyone along, and a joiner is caught
  up on the host's. Quests whose targets each game picks or that start one, repeatable quests, companions' quests,
  quests that turn a faction hostile or change who owns a settlement, survival mode's and your dog's, and quests that
  teleport you or your companion or deal with your own gear or rank stay each player's own. Your companion may still
  react to what a shared quest does, as to the story's quests, and a quest's reward item is given in each game.
  `story` shares the story's quests only. It was the default before 0.44.0. A settings file
  from then keeps it, and the next time you host you are asked once whether to share more.
  The F1 menu's *More quests* switch sets it. The dedicated server takes `--story-quests` for `story`.
- `sQuestModsLeftOut` (empty): with `bShareModQuests`, the quest mods to leave out, comma-separated plugin names. Each
  player keeps their own story of them. The host's, from the next session hosted.
- `sIgnoredPlugins` (empty): plugins, comma-separated, that guests may have different. A guest is not told about
  them when their mods differ from the host's.
- `bSaveSession` (true): the host's game keeps the shared world on disk and carries on with it next time that
  character hosts. Guests see no difference, but a guest who joins later catches up on what is kept. Turned on while you
  host, all of the session so far is saved at once. If an earlier session of that character was kept, its file is renamed
  to end in `.earlier` (then `.earlier2` and so on), and you can rename it back to carry on with it. Turned off while you
  host, nothing more is written and the file stays as it was last saved.
- `bShareGuestBuilds` (false): off, what a guest built in their own save before joining does not come into the host's
  world: only building done during the session is shared. With `bSharedWorkshop` on, a settlement that a guest owns and the
  host doesn't is shown to everyone all the same. On, a guest's earlier settlement building comes into the
  host's world too. Two saves with different building at the same settlement then show both. It can be
  turned on and off while you host. Turned off, what has come in already stays; only earlier building not yet shared is
  kept out.
- `bSharedWorkshop` (true): at a settlement the host owns, what a guest builds or wires in workshop mode is made by the
  host's game as one of the host's own pieces: on the host's power grid, counted in the host's settlement, kept in the
  host's save and not the guest's. Guests there see the host's figures on the workshop bar and the host's settlers.
  The host must be near the settlement; otherwise a guest's piece stays their own, as with this off. Nobody moves
  another player's pieces yet. Not on a dedicated server (there is no host's game).
- `bSharedWorkshopEdit` (true): with `bSharedWorkshop`, guests may also scrap, store and repair the host's pieces at
  the host's settlements (the scrap goes into the host's workbench, which also pays for a repair), give the host's
  settlers jobs, and set up supply lines (with the host's Local Leader) or send settlers to another of the host's
  settlements. The host's game does each of these. Off: guests build and wire there, nothing more.
- `sWhoBuilds` (everyone): with `bSharedWorkshop`, who may build at the host's settlements: `everyone`, `chosen` (only
  the guests the host chooses on *Host controls* > *Who can build*) or `host` (nobody else). A guest who may not is told so
  at the workbench, and workshop mode doesn't open there for them; one already building is taken out of it. The guests
  chosen are kept with the session. Changed in the menu while hosting, it counts at once.
- `bSharedAttacks` (true): an attack on one of the host's settlements is the host's alone. Guests see it on their HUD
  as it begins and ends and fight the host's attackers when they are there, and their own game never starts an attack
  of its own there or rolls its damage. Off: each game keeps its own settlement attacks.
- `bSharedStorage` (true since 0.45.0; a settings file from before is turned on once, as you next host, and stays off if you
  turn it off in the F1 menu after that): a container in a home or a settlement (one a player owns, or one in a
  settlement they own) has one copy for everyone, the host's. A guest who opens theirs sees what is in the host's, and
  what one player takes is gone for everyone. Ammo, aid and junk are shared this way, and weapons and armor with
  `bSharedStorageGear`; keys and notes stay in each player's own copy. Off, each player keeps their own copy, and
  loot taken from one is taken from the others' copies too.
  - A container becomes shared once the host has been near it in the session. Until then it works as with this off.
  - The host's workbenches: a settlement's workbench is shared too when the host owns the settlement. Junk either of
    you scraps or puts in it is there for both of you in workshop mode and at that settlement's chemistry, cooking,
    weapons, armor and power armor stations, and a build or a craft uses it up once. Each game's daily food and water
    stay its own, weapons and armor are shared only with `bSharedStorageGear`, and the host's supply
    lines feed only the host's builds (a guest's own supply lines feed theirs from their own stash). The robot workbench isn't covered yet. When the host
    is away or has just loaded a save, a guest builds from their own materials until the workbench is shared again
    (a notice says so).
  - A guest's own stash: the ammo, aid and junk a guest had in their own copy of a container before it was shared
    go into the host's the first time the guest looks into it, for everyone to use. The session counts how much each
    of you put in. What is left of yours comes back to your own copy when you leave, when the host stops the session,
    or when the host turns this setting off.
  - Turning it on in a session you played with 0.9.x: what a guest put into one of the host's containers back then is
    still in the guest's own copy (their stash, out of reach as above), so it leaves the host's copy the first time the
    host comes near that container. Chests at a shared base can look emptier than before. Nothing is lost: what
    guests put in waits in their own copy, and what the host put in stays.
  - Loading a save: a guest who loads an earlier save has nothing taken from them or given to them. The host's copy
    is put right instead, to match what the guest's loaded game did. A move a guest made as their connection dropped
    is sent again when they rejoin.
  - After the host loads a save, a guest's menu on a shared container closes with a notice until the host comes near
    it again. A take that loses a race to another player's take is undone: the guest gets nothing, and the item stays
    in the container.
  - The host can turn it on and off as you play. Off, each player has their own copy of those containers again and gets back
    what is left of theirs. On again, everyone's things go into the host's as they next look into it. A session that has used this setting can't be opened by an
    older version of the mod.
  A session on the dedicated server (`F4MPServer.exe`) has no host's game to keep the copy, so it never shares storage.
  - Who may use a container: open it, close it, and press F1. *Who can use ...* on the main page lets everyone, only the
    guests you choose, or nobody else use it, at once. A guest who may not gets back what they still have in it. It is
    kept with the session. A workbench has no such page: *Who can build* is for that.
- `bSharedRadio` (true; the menu's *Everyone hears the same radio*): a station plays the same song and the same DJ line, at the
  same place, for every player who listens to it, on the Pip-Boy or on a radio near them. Someone who tunes in later hears
  the song from where it is. One listener's game leads: the host's if the host listens, else whoever has listened longest.
  Off, every game plays its own radio. The dedicated server has it on too, and takes `--no-shared-radio`.
  - Distress signals and the broadcasts of a job stay each player's own. So does a station that offers jobs
    (Radio Freedom) for a player with `bSyncQuests` or `bSharedRadiants` off, or in a session that doesn't share the story.
  - The radio on a friend's Pip-Boy is heard from where they stand, quieter with distance, for the three nearest friends. A
    station you already hear yourself isn't doubled.
  - An audio holotape a friend plays is heard from where they stand too, at half its volume while you play one yourself. It shows no
    subtitle, and you don't get the tape or anything it starts.
  - A DJ line that a friend's game leads shows no subtitle yet.
  - A song or line that one player's game doesn't have (from a mod, say) is silent there until the next.
- `bSharedStorageGear` (true): with `bSharedStorage`, weapons and armor are in those containers for everyone too, each
  with its mods, name and condition. Your own in your copy of a container go in as you first open it, and are yours
  again when you leave the session, as far as nobody took them. Turned on in the menu while hosting, it counts at
  once; turned off, from the next time you start hosting: guests then get theirs back, and yours stay in the container.
- `bContainerGifts` (true; the menu's *Share weapons and armor in containers*): a weapon or a piece of armor a player
  puts in a container gives it to the others. Any container works except a workbench, a vendor's and a companion's,
  including the containers players build at a settlement (the builder's own and every friend's copy of it). The item
  then shows in that container for every player who opens it, and the first who takes it has it. Off, what a player
  puts in a container stays in their own copy of it: drop an item to give it instead.
  - A built container that is moved keeps its gifts. One that is scrapped, or stored, leaves them lying on the ground
    where it stood, for anyone to pick up.
  - A session with a gift in a built container can't be opened by a version of the mod older than 0.30.0.
  - Taking a gift: it goes into your inventory a moment after you press Take, once the session says you were first.
    If a friend was first, you get nothing and a notice says so. Until someone takes it, its giver can take it back
    the same way.
  - Each item is given on its own: putting in three guns gives three gifts. Mods, a legendary effect, a name and a
    power armor piece's condition go with it. An item with a mod from a plugin a friend lacks doesn't show for them.
    Quest items and items made by a mod at runtime are not given (a notice says so once).
  - In a container that `bSharedStorageGear` shares, a weapon or a piece of armor is simply there for everyone. This is
    for every other container, and for all of them with that off.
  - Loading a save: a friend who loads a save from before taking a gift has it back in the container for everyone.
    A giver who loads a save from before putting the item in has it back in their own copy, and it is gone for the
    others. The one case not put right: a giver who loads a save from before putting it in, after a friend took it,
    has it too (both have it; the host's log counts it). A mod that moves items out of containers by itself (an
    auto-sorter, say) can make one more of a gift the same way; the gift then stops showing for that player until
    they load a save or rejoin, and each time it shows again such a mod can do it again.
  - A connection that drops while a take is on its way loses nothing: the item is in the container again after you
    rejoin, or in your inventory if the session says you took it. A giver whose connection drops just as
    the item is given finds it given once they rejoin (until then nobody can take it), or still in the container if
    it never reached the session. The dedicated server has it on too, and takes `--no-container-gifts` to turn it off. Once a gift has been
    given in a session, an older version of the mod can't open that session any more, even after the gift is taken.
- `bPerPlayerLoot` (false): on, every player loots on their own, so each finds the full loot (the same loot: a chest
  or a body starts with the same things in every game). What anyone takes from or
  puts into a chest or a corpse, and the loose items and plants they pick up, stays in their own game, and friends'
  moves there don't reach it. Containers a player built always stay shared. Homes' and settlements' containers stay
  shared only with `bSharedStorage` on (the host's game keeps them for everyone, from when it has loaded them); with it
  off they are each player's own too. Gifts, quests, doors, terminals, locks and kills still sync. It is the host's
  rule for the whole session: a guest's own setting is not used, so everyone plays by one loot model and nobody's loot
  drifts from the rest. The F1 menu's Session options switch sets it, and joiners are told when it is on. Switched on
  for a session you played without it, anything already put into a chest or a corpse and shared then stays in every
  player's copy, and each of you can take it, so those items can be had twice. Turned off again later, what was left
  out meanwhile isn't brought back: each game keeps the loot it has. The dedicated server takes it as
  `--per-player-loot`.
- The rules for going down: `bRevive` (true), `iBleedOutSeconds` (45), `fReviveSeconds` (2.0), `iReviveHealth` (30),
  `iMaxRevives` (0, no limit), `iReviveWindowMinutes` (0, per fight), `iReviveCooldownSeconds` (0),
  `bReviveOutOfCombat` (false), `bDownedCrawl` (false), `bGroupRestart` (true) and `bSaveOnDown` (false). Guests play by the host's. See
  [Going down](#going-down).
- `sNpcLevel` (average): the level every game builds leveled enemies at (raiders, ghouls, bloatflies, legendaries),
  so you all meet the same ones. `average` is the average level of the players in the session now (it changes as
  players join, leave and level up), `highest` is the highest level anyone in the session has reached, `host` is the
  host's, and `own` lets each game use its own player's level, as before (you may then see different enemies). An
  enemy keeps the level it was built at, in your save too. The dedicated server takes it as `--npc-level`.
- `iCatchUpXp` (10): catch-up XP. A player below the average level of the players in the session earns this percent
  more XP for each of their own kills for each level they are behind (at most double), until the levels meet; a
  player above it gets this percent less of friends' kill XP for each level ahead, never less of their own. 0 is off.
  At 10, five levels behind means half as much again. The dedicated server takes it as `--catch-up-xp`.
- `iGroupDifficulty` (0): enemies are this percent tougher for each player in the session beyond the first: everyone's
  hits take that much less off them, and what enemies do to you is unchanged. At 50, two players meet enemies half as
  tough again, four players enemies two and a half times as tough. Every player in the session counts, however far
  away they are; companions' and turrets' damage is not scaled, nor is friendly fire. The dedicated server takes it
  as `--group-difficulty`.
- `bCreatureKillMoves` (true): when a creature's blow would put a player down anyway, its kill move can play on them,
  and everyone sees it. The player goes down as the move ends, and friends can help them up as ever. The dedicated
  server has it on too, and takes `--no-creature-kill-moves` to turn it off.
- `sLegendaryDifficulty` (average): whose difficulty sets the chance of a legendary enemy. `average` uses the average
  of the players in the session now, `host` the host's, and `own` each game's own (one of you may then see a
  legendary where another sees a plain one). Your own difficulty still sets the damage you deal and take. The
  dedicated server takes it as `--legendary-difficulty`.
- `bRealTimeVats` (true): in a session VATS runs at full speed for everyone. False keeps the game's slow motion for
  everyone. See [VATS in real time](#vats-in-real-time).
- `bGroupVatsSlowdown` (false) and `fGroupVatsSpeed` (0.3): while anyone is in VATS, everyone's game slows down
  together to that speed. See [VATS in real time](#vats-in-real-time).

Also host controls, not settings: the host can lock the session, kick and ban from the F1 menu (see
[Host controls](#host-controls)).

### Your own settings

These change only your own game. Set them as you like; friends don't need the same.

- `sPlayerName` (character): the name others see. See above.
- `sLanguage` (empty, the game's language): the language of the mod's messages and menu.
- `iKeyMenu`, `iKeyPlayerList`, `iKeyTeleport`, `iKeyPing`, `iKeyWhere`, `iKeyChat`, `iKeyTogether`, `iKeyEmotePoint`, `iKeyEmoteCheer`,
  `iKeyEmoteClap`, `iKeyDevHud` and `iKeyVoice`: your hotkeys. See [Hotkeys](#hotkeys).
- `bDeveloperHud` (false): live numbers at the top right of the screen, for testing and bug reports: the
  connection, each player's distance and how fresh their position is, frame rate and where you are. Also a row
  of the menu's About page, and F11.
- `bVoiceChat` (true), `bVoiceOpenMic` (false) and `fVoiceRange` (60): your voice chat. See [Voice chat](#voice-chat).
  `fVoiceRange` is how far away you can still hear a friend (0: you hear everyone, wherever they are). It changes
  only what you hear, not how far your voice carries to friends.
- `iVoiceVolume` (100) and `sVoiceOutput` (empty, the system's default): how loud friends are, in percent, and the
  device they play on. `bTalkHud` (true): a microphone on the HUD while you talk. All three are on the menu's Voice page (Settings > Voice).
- `iFriendRadioVolume` (50): how loud the radios and holotapes on friends' Pip-Boys are for you, in percent (0: you hear none). On the menu's Voice page.
- `bSpokenLines` (true): hear what's said near you in a friend's game.
- `bCompassMarkers` (true): friends' markers on your compass, with an arrow for a friend above or below you.
- `bFriendFaces` (true): friends' stand-ins wear their own face. Off, they all have the settler's face.
- `bGrenadeInHand` (true): a friend's grenade is seen in their stand-in's hand as they throw.
- `bFriendShotTrails` (true): a friend's bullets (with their tracers) and laser beams are seen in flight from their
  stand-in. They do no damage. Off, you see only the muzzle flash and hear the shot, as before.
- `bVatsSkipsFriends` (true): VATS never targets a friend's stand-in, so it locks on to the enemies around them.
  Off, a friend standing in front can be picked like anyone else.
- `bVatsSkipsFriendsCompanions` (true): VATS never targets a friend's companion (Dogmeat, Codsworth, Ada or any other
  that follows a friend), unless it is hostile to you. Off, VATS can pick one like any other character. Your own
  companion is never a VATS target either way.
- `iMyAppearance` (0) and `iPuppetBaseForm` (the female settler): which character friends see for you, and which one
  you see for friends who haven't picked one. Friends see only the two settlers.
- `bShareMap` (true): locations friends discover show on your map, and yours show on theirs.
- `bLendPowerArmor` (true): friends may borrow a power armor frame your game made (one you found or looted) once it
  stands parked. They press E on it to ask and again to get in, wear your pieces and fusion core, and it comes back
  to you where they get out, worn as they left it. The pieces stay yours. Off, nobody borrows your frames.
- `bSyncTime` (true): you follow the host's time of day and weather. If the host turns it off, nobody follows.
- `fXpShare` (0.5): the share of a friend's kill XP you get.
- `bSyncQuests` (true): turn it off and your game leaves the shared quests: nothing comes to you, nothing goes out.
- `bSharedRadiants` (true): needs `bSyncQuests` and the shared story. Everyone in the session needs it on for the
  repeatable jobs to match.
- `bHideTutorials` (true): the game's tutorial hints stay hidden in a session.
- `bRunInBackground` (true): your game keeps running when you alt-tab, while you are in a session or from the moment
  you start hosting or accept a join (so the main menu and the load before it go on too).
- `bForceSteamRelay` (false): on, all your Steam connections go through Steam's relays, joining and hosting, so no other
  player can see your IP address. It can be slower. Off, that holds only with players who aren't your Steam friends. It
  counts from your next session, and not for joins by address.
- `bFastLoading` (true) and `iFastLoadingSeconds` (20): faster loading screens.
- `sTransport` (auto), `sServerAddress` (empty), `bDirectJoin` (false) and `bHost`: how you join or host. See
  [Joining by address](#joining-by-address-without-steam-friends-on-a-lan-or-over-a-vpn).

`bPingHintShown` is the mod's own note that the hint about the ping key was shown; `false` shows it once more.

The rest (`bMenuIcons`, `iHangSeconds`, `bHangDump`, `sLogLevel`, `bDevChannel`, `iDevChannelPort`) is for the
mod's developers and bug reports: leave them alone unless you are asked to change one.

## Playing

If your Steam status hides what you play ("private" game details), friends can't see you in a game: invite them from the overlay instead of waiting for Join Game, or set your game details to visible for friends while hosting.

1. Everyone starts the game **with F4SE** and loads a save.
2. The host invites friends: open the Steam overlay (Shift+Tab), go to Friends, right-click a
   friend and pick **Invite to Game**. The friend accepts the invite in their Steam overlay.

   Or the friend joins on their own: in the Steam overlay or friends list, right-click the host
   and pick **Join Game**.
3. You'll see "Multiplayer: connected" and "<name> joined" messages.
4. Players appear to each other when they are in the same interior, or near each other outside
   (within about 100 meters). See [How friends appear](#how-friends-appear).

Accept invites and use Join Game **while the game is already running with F4SE**. If Steam starts
Fallout 4 for you from an invite, it starts without F4SE and the mod doesn't load: close it, start
the game with F4SE, then join again.

### Host controls

The host's F1 menu has **Host controls**: kick a player (they are dropped and told the host removed
them; they can join again), ban one (kicked, and refused every later join with "The host has banned
you from this session"), lift bans, lock the session (nobody new can join; those in it stay, and a player
whose game crashes or whose connection drops can rejoin, but not one who was kicked or banned) and unlock it, and make up or remove the
password. A new password is shown on the page and saved to your `sPassword`; friends put the same
in theirs. Bans are kept by Steam account and by the game's own player id in `Documents\My Games\Fallout4\F4SE\F4Multiplayer.bans`,
so they survive restarts; the file holds salted hashes, never names or Steam IDs, and the log calls a
banned player by a short alias (`~3fa2c1`). Deleting the file lifts every ban. Only the host can do
any of this: the server refuses the commands from anyone else.

*Allowed addresses* shows how many addresses may join by address ("every address" when there is no list), and opens a page that lists them masked (*Show the addresses (hold)* shows them whole), adds one (*Add an address*, typed like `203.0.113.7` or a range like `198.51.100.0/24`), takes one off when you choose it, and turns the list off. The first address you add turns the list on: from then on only the addresses on it, this PC and Steam friends can join, and anyone else is dropped as they connect, before the password or your OK. It is saved to `sAllowedAddresses` and holds for the next connection at once; players already in stay.

### Joining by address (without Steam friends, on a LAN or over a VPN)

Steam is still the easy way. Joining by address is for friends who can't use Steam's friends list, who are on the same network, or who play without Steam (see [Playing without Steam](#playing-without-steam)).

**A host with Steam** hosts as usual, then opens the F1 menu, *Host controls*, and turns on *Join by address*. The mod makes up a password if you have none, and shows the address friends type (for example `192.168.1.20:7779`). Turn it off the same way: friends who joined through Steam stay, friends who joined by address are dropped.

**A host without Steam** has nothing to turn on: *Host a session* opens the UDP port at once, and the menu says "Hosting on UDP port 7779 (no Steam: friends join by address)". No password is made up for you, so set one (F1, *Settings*, *Password*, or *Host controls*, *Password* while hosting). The menu doesn't show your address here: on Windows, `ipconfig` in a command prompt shows it (the *IPv4 Address* line), and Tailscale shows its own.

**A friend** opens the F1 menu, *Join a friend*, *Join by address*, types or pastes the host's address (`:7779` is only needed if the host changed `iPort`) and chooses *Join*. The first try is refused for the password, and the menu offers *Type the host's password*: what the friend types there is kept only for that address until the game closes. Their own *Password* setting is theirs for hosting and for Steam friends' sessions, and is never offered to a server joined by address. The password is never sent as typed. Addresses are hidden on screen except while you type them, and the menu keeps the last few you joined.

**The host lets each friend in by hand.** When a friend joins, the host's menu shows *Waiting to join* under *Host controls*. Choose *Let in* or *Turn away*. The friend waits up to a minute. After a wrong password the same address has to wait before it can try again, a little longer each time, and up to ten minutes after ten wrong ones in a row. The first try with nothing typed yet doesn't count, and a wrong password is never tried again on its own: the menu asks for it again. A friend joining by address whom the host bans is also refused from that address until the server stops (the host quits, or F4MPServer.exe is closed), whatever their game calls itself.

**Firewall and router.** The host's PC must accept UDP port 7779 coming in; Windows asks the first time, allow it. On the same network the host's local address (like `192.168.1.20`) is all a friend needs. Over the internet the host has to forward UDP 7779 on their router and give out their public address, which also tells friends where they live: a VPN such as Tailscale is simpler and safer (everyone installs it, and the host gives out their Tailscale address). Free web tunnels such as Cloudflare's don't carry UDP, so they don't work. A tunnel service that hands friends to the host's PC from the PC itself (some game tunnels do) makes them all look like one address: they still prove the password and wait for the host, but a ban or too many wrong passwords from one of them holds for all of them.

**Only your friends' addresses.** A forwarded port can be reached by anyone on the internet. To let only your friends try, add their public addresses under *Host controls*, *Allowed addresses* (or in `sAllowedAddresses`): everyone else is dropped as they connect, and their game says the host lets in only the addresses on its list. Home addresses can change, so if a friend suddenly can't join, ask for their address again.

**The connection is encrypted.** From 0.36.0 on, everything a game and the host (or a dedicated server) send each other by address is encrypted, so someone who only listens on the way can't read it, the host's own game included. **Set a password for the session:** it is what tells your game that it really is the host who answers. The host's side has to prove it knows the password you typed, and nobody in between can then read or change anything. If it can't, or doesn't ask for the password at all, your game doesn't join and says so; if the host has taken the password off, join again without typing one. Without a password, nothing tells your game who answered: someone who can get in between could pose as the host. Both sides need 0.36.0 or newer; an older copy is told which version to update to. It doesn't hide who you are talking to: joining by address still shows your address to the host and the host's to you, as any direct connection does. Steam connections are encrypted by Steam, as before.

Everyone in the session needs the same version of the mod.

**By hand in the ini.** A friend can put the host's address in `sServerAddress` in their `F4Multiplayer.ini` instead of typing it: their game joins it once a save is loaded, and *Join a friend* offers it too. The plain message-box menu (without `MPMenu.swf`) can't type, so there this or a recent address is the way. A host who has Steam but wants to host on the UDP port alone, with no Steam lobby, sets `sTransport = enet`. A dedicated server is joined the same way, by address.

Each player keeps their own save, character and inventory.

### Playing without Steam

The mod runs without Steam. When the game can't reach Steam (the Steam client isn't running, or the game has no `steam_api64.dll`), the mod hosts and joins over UDP by address instead, with no setting to change: `sTransport = auto`, the default, picks Steam when the game has it and UDP otherwise. The log says which ("Session: transport 'auto' -> udp").

- **Hosting:** F1, *Host a session*, as with Steam. The game listens on UDP port 7779 (`iPort`) on all of the PC's network addresses, so Windows may ask to let Fallout 4 through its firewall: allow it. See *A host without Steam* above for the password and the address.
- **Joining:** F1, *Join a friend*, *Join by address*, then the host's address. The page says Steam isn't available, so it lists no friends.
- **The same as with Steam:** an encrypted connection (0.36.0 or newer on both sides, see *The connection is encrypted* above), the password (never sent as typed), letting each friend in by hand from *Host controls*, refusing too many wrong passwords, kicks, bans (kept by the game's own player id when there is no Steam account), locking the session, and everything that is shared in the game.
- **Off without Steam:** invites and *Join Game*, the friends list on *Join a friend*, Steam's relays (friends reach the host's address directly, so the network rules under *Firewall and router* above apply), voice chat (it is Steam's), and the Steam name: players are named after their character or `sPlayerName`, and "Vault Dweller" stands in where the Steam name would.

At start-up the mod checks the game's version (1.11.240, or one of the [experimental ones](#older-versions-of-the-game)) and the Address Library file for it, not the store the game came from; a game without Steam only gets a line in the log saying Steam's features are off. The mod is built and tested on the Steam version; a copy from another store at 1.11.240 is not refused by the mod, but we have not tested one.

### Hotkeys

| Key | What it does |
|---|---|
| F1 | Multiplayer menu (also the MULTIPLAYER entry in the game's main and pause menus): host a session, join a friend who's hosting, see who's in the session, and switch friendly fire, shared story, voice chat, spoken lines, compass markers and fast loading (saved to the ini). See `docs/MENU.md` |
| F6 | Player list: where everyone is, how far and which way, their health and level |
| F7 | Teleport to a friend: tap to choose who, then hold for a second to go there. While you're down: hold to give up |
| F8 | Ping what you are looking at: an enemy, an item lying there, a friend, or the spot under your crosshair. **Tap** for "Look here" ("Loot" on an item lying there), **tap twice** for "Enemy here", **hold** for "Going here". For 15 seconds you and your friends see an icon there (a white arrow, gold for loot; a red cross for an enemy; two green chevrons for where you're going) with how far it is in your marker's color, held at the edge of the screen while it is out of view, a ring on the compass, and a line naming it ("Enemy here: Raider (23 m NE)"). An enemy you ping is the same one in every game. A new ping replaces your last, one a second at most; a tap with your crosshair on your own mark takes it away. A mouse button works too: pick it in the F1 menu under Controls |
| F2, F3, F4 | Emotes: point, cheer, clap. Your friends see your stand-in do it. Not in power armor: they slid the view sideways there, so the key says so and does nothing |
| Y | Text chat. Opens a box to type a line to everybody in the session, with the last lines above it. Enter sends, Esc closes and keeps what you typed. A friend's line shows at the top left. The game goes on while you type. `bTextChat = false` turns it off. Letters your keyboard makes with an input window (Chinese, Japanese) or with an accent key first can be pasted with Ctrl+V |
| H | Hugs, high fives and holding hands. **Tap** to ask the friend you are looking at for a hug, **hold** for a list with a hug, a high five, holding hands and the emotes. Under **More emotes** you can salute, nod, shake your head, boo, strike a victory pose, sit on the ground, do push-ups, kneel and pray, put your hands up or cower. A pose lasts until you move or tap H. Your friend sees who asks, and taps H for yes. A hug ends as soon as either of you walks, is hit or taps H. Holding hands, you can both walk around, and a tap lets go. Not in power armor or in a fight. Pick another key in the F1 menu under Controls |
| F10 | Where are my friends: a line each with their distance and direction ("Sam: 240 m NE"), or the place they are in when it is elsewhere |
| F11 | Developer HUD on or off (`bDeveloperHud`): live numbers at the top right, for testing and bug reports. A screenshot of it says your version, the connection and how each player's game is doing. It does nothing while another of these keys is F11 too (an ini from before 0.8.5 has the clap there) |

Change them in `F4Multiplayer.ini` (`iKeyPlayerList`, `iKeyTeleport`, `iKeyPing`, `iKeyWhere`, `iKeyChat`, `iKeyTogether`, `iKeyEmotePoint`, `iKeyEmoteCheer`, `iKeyEmoteClap`, `iKeyDevHud`). They don't
work while a menu or the console is open.

### Voice chat

Hold the mouse's back side button to talk (`iKeyVoice`; set `bVoiceOpenMic = true` to talk without
a key). You hear a friend at full volume within 8 meters, fading out by 60 meters (`fVoiceRange`;
0 = you hear everyone, wherever they are). It is Steam's voice chat, with the microphone chosen in Steam > Settings > Voice, so it is off in a game without Steam.

While you talk, a microphone shows on the HUD, its brackets lighting with your level (`bTalkHud`). The menu's
Voice page (F1, Settings > Voice) has voice chat, open mic, the talk icon, voice volume, range, the device friends play on, and a mic
test that plays you back and shows your level, sending nothing to friends.

### Going down

With friends in the session, a hit that would kill you knocks you down instead. A friend who stands
next to you for 2 seconds helps you up (with 30% health). When a friend goes down, holding F7 takes
you to them. If nobody comes within 45 seconds, or you hold F7, you die as usual. The host can turn this off
with `bRevive = false`.

When everybody is down or dead at once, nobody can help any more: it ends after 2 seconds instead of the whole time, and
each game loads its last save.

The host can make it harder (their ini sets it for everyone; a joiner's own settings aren't used):
the time to bleed out (`iBleedOutSeconds`), to help up (`fReviveSeconds`), the health you get up with
(`iReviveHealth`), how many times each player can be helped up per fight or per so many minutes
(`iMaxRevives`, `iReviveWindowMinutes`), a time after getting up when a lethal hit kills
(`iReviveCooldownSeconds`), and helping only out of a fight (`bReviveOutOfCombat`). When the host has
changed any of these, joiners are told the rules as they join, and the F1 menu shows them. The HUD
tells you how many revives you have left. The dedicated server takes the same rules as options (`--bleed-out`,
`--revive-seconds`, `--revive-health`, `--max-revives`, `--revive-window`, `--revive-cooldown`,
`--revive-out-of-combat`, `--no-revive`, `--downed-crawl`, `--no-group-restart`, `--save-on-down`).

The host can also let downed players crawl (`bDownedCrawl = true`; experimental, off by default):
while down, forward and back crawl slowly and left and right turn you, so you can reach a friend or
cover before you bleed out. Walls, ledges and steep ground stop you, and so does a friend right next
to you, so their help isn't broken. Your friends see you drag yourself along the ground.

The whole group starts again together (`bGroupRestart`, on by default, the host's choice). When everybody
is down, you all get up again a few seconds later at the last safe spot you walked through, with no enemies or
traps close by. Nobody dies and no save is loaded. If a gate or a wall has shut behind you, you get up on your
side of it. After three times in a row within a few minutes, the next one is a death as usual.
With `bGroupRestart = false` everybody bleeds out as usual.

Dying, in a session or alone, makes the game load your last save, so you lose what you did since it; the HUD
says so as you go down. Teleporting to a friend with F7 makes an autosave when you land, as a door or fast
travel would, if the game's own "Save on travel" setting is on (Settings > Gameplay). The host can also have
everyone's game make an autosave as they go down (`bSaveOnDown = true`, off by default; server:
`--save-on-down`), so bleeding out takes you back only to that moment. Neither saves in Survival, and neither
saves within a minute of another save. You can't save while you're down, in any way (quicksave, the pause menu, the
console, the game's own autosaves): a save made then would stand you back up when a bleed-out loads it. Only the
host's `bSaveOnDown` autosave is made as you go down.

### VATS in real time

In a session VATS runs at full speed instead of slowing the world almost to a stop, as in Fallout 76,
so your friends don't see you stand still while they fight. On Jet (or the like) VATS keeps its slow
motion. The host can keep the game's own slow motion for everyone with `bRealTimeVats = false` (server:
`--slow-vats`). Or the host can slow everyone down together while anyone is in VATS, the one in VATS
included, so everyone sees the same slow motion: `bGroupVatsSlowdown = true`, at `fGroupVatsSpeed` (0.3,
Jet's speed, unless set; server: `--group-vats 0.3`). The game's tutorial hints stay hidden in a session (`bHideTutorials`, your own setting).
The Pip-Boy and the other menus still pause your own game, as before (the session goes on for your
friends).

## How friends appear

Each of you plays in your own game, with your own save. A friend is shown in your game by a stand-in: a
character your game places where your friend is, and moves as they move.

- **Where:** wherever they are, once you are in the same interior or near each other outside. They are not a
  settler and don't join a settlement. Walk away and the stand-in goes; come back and it is there again. The F6
  list says where every friend is, and your compass marks friends in the same interior as you, or outside in the
  same land (the Commonwealth, Far Harbor, Nuka-World), however far. The Pip-Boy's world map shows each friend in
  that land with their name, in their compass color and shape (a friend indoors at the door out, faded), and the
  local map shows friends on it. Your own arrow is drawn over friends' marks, so you can still tell which way you
  face with a friend beside you; `fFriendsOnMapScale` (1.0) sets how big their marks and names are.
- **How they look:** their own face, hair, skin, face paint and sculpting, their sex and body shape (and their
  LooksMenu body sliders if you both have LooksMenu). If another mod has changed the part of the game that builds
  faces, friends keep a settler's face instead (the log says so).
- **What they wear:** the armor and weapons from their own save, with the mods on each one. Nothing of it is in
  your game: you can't loot it, and their inventory, caps and perks stay theirs.
- **What you see them do:** walk, run, sneak and jump, aim, shoot (with the gun's sound and muzzle flash),
  reload, swing, punch, throw grenades, climb into power armor and park it, emote (F2, F3, F4), and turn on their
  Pip-Boy light. Their name is over their head when you look at them, with their health when they're hurt.
- **What they can do in your world:** enemies see them and fight them, and a hit on their stand-in reaches the real
  friend. Their kills, loot, doors and quest steps reach your game as described below. Pressing E on them does
  nothing: you can't talk to, trade with or give things to a stand-in (drop an item near them instead: see Giving items below).
- **Their companion:** it walks with them in your game too, but it stays their companion: its affinity, its romance
  and what it carries are kept in each game apart. Dogmeat has one owner like any companion: if you both recruit him, the second player's recruit is dismissed with a notice.

The session never changes your own character for a friend: nothing it does on a friend's behalf gives you, takes
from you or puts on you any item, and a friend paying for something in a conversation doesn't charge you.

## What is shared

- **Players:** position, walking/running/sneaking/jumping, your armor and weapon (drawn or
  holstered), shooting, reloading, aiming, swinging a melee weapon or punching, your Pip-Boy light, and your name when someone looks at you (with your health when you're
  hurt). Messages tell everyone when a player kills something, dies, completes a quest, joins or
  leaves.
- **Time and weather:** everyone follows the host's time of day and weather (`bSyncTime`).
- **Map:** a location one player discovers appears on everyone's map, ready for fast travel
  (`bShareMap`).
- **XP:** you get half the XP for your friends' kills (`fXpShare`).
- **NPCs and combat:** each NPC is run by one player's game and the others copy it, so everyone sees
  the same raider in the same place. Its weapon and armor are copied from that game too, so a
  raider carries the same gun on every screen. Enemies a friend's game spawned (random encounters,
  ambushes) are there in your game too, and your hits on them stick. Enemies can attack any player, and the damage reaches that
  player. Killing or hurting an NPC counts for everyone. Players can't hurt each other unless the
  host sets `bFriendlyFire = true`, with one exception: a friend's grenade or Fat Man shell that lands
  at your feet hurts you, because in your game it is what kills the enemies beside you.
- **World:** deaths, loot taken from or put into containers and bodies, items picked up off the
  ground, doors opened/closed and locks picked. Not a settlement's workbench or your own companion:
  each game keeps its own, so junk a friend puts in the workbench is not in yours to build with, and
  what a friend gives your companion stays with the companion in their game.
  With the host's `bSharedStorage` on, a home's and a settlement's containers, and the workbench of a settlement
  the host owns, have one copy for everyone, the host's (see [Host settings](#host-settings)).
- **Cars, barrels and other things that blow up:** a car, an explosive barrel, a fuel tank or a gas pump one of you
  shoots goes off in every game, once, and stays wrecked in every game: a friend who arrives later, or a reload, finds
  the burnt-out hulk, and it can't blow up a second time. A mine one of you shoots goes off for everyone too.
- **Giving items:** drop it from your Pip-Boy near your friend and they pick it up; it moves from
  your game to theirs, with its mods, legendary effect and name, and only one of you can take it.
  Weapons and armor put in a container, one you built too, are given to whoever takes them first (the host's
  `bContainerGifts`, on unless they turn it off: see [Host settings](#host-settings)). Keys, notes,
  holotapes, bobbleheads, magazines and quest items can't be given (each player collects their own).
  Items left lying about are kept with the host's session.
- **Quests:** when a side quest moves forward in one game, it moves forward in the others (never
  backwards). A friend who hasn't started that quest has it started for them, so everyone sees the
  same gates open and the same people move on. When you join, your game is caught up on the host's
  side quests the same way (what you did before joining stays yours and isn't sent). A quest you
  failed or that stopped in your game is never started over. A step that
  would move you (a teleport, a fade to black, your controls taken away) only happens while you're
  with the friend who did it, and you never pay a friend's bribe or payment (caps, a Stimpak) out of
  your own pockets. Catching up waits while you're in a fight. Turn this off with
  `bSyncQuests = false` if a quest misbehaves.
- **The story:** the main story and the faction quests move along together. When any player moves
  the story forward, everyone else is fast-forwarded to the same point, one stage after another, so
  each stage runs in every game as it did in the first, achievements included (the game only awards
  them without mods), and goes into each player's save when they save. Scenes can play out where you
  aren't, and a friend's faction choices become yours. A story step that has to move you to go on
  (the Institute's teleporter) comes after a 10-second warning, and not during a fight; once it has
  begun it finishes even if the connection drops, so you are never left without your controls.
  Nothing else of a session's story reaches your game once you have left it.
- **Radiant quests:** with the shared story, when one of you gets one of these repeatable jobs,
  everyone's game starts the same job for the same place:
  - the Minutemen's settlement requests (raiders, kidnappers, ghouls, a place to clear, a hostile
    settlement to take, Abernathy Farm's locket) and Preston's requests from your settlements
    (building them up, a generator, a synth among the settlers);
  - Preston's jobs to defend a settlement, from the host only: the host's job is shared (its
    attackers come to your game as everyone's enemies do), and your game, once it takes it, holds
    back an attack of its own there; a guest's own job of that kind stays theirs, attack and all;
  - the Brotherhood's Cleansing the Commonwealth, Quartermastery and Feeding the Troops;
  - the Institute's Pest Control, Hypothesis and Political Leanings;
  - the Railroad's Butcher's Bill, Concierge, Jackpot, Mercer Safehouse, Weathervane and Randolph
    Safehouse;
  - Diamond City's wanted posters.

  Finishing it finishes it for everyone, and each of you gets the reward once. If your game was
  holding the same job for another place and you hadn't taken it yet, it is swapped for your
  friend's. A job your game can't match (it needs someone your game doesn't have, or you already took
  your own) stays the other player's own, and the log says why. The jobs whose enemies or helpers the
  game makes on the spot stay each player's own: the Castle's defense (your friend's attackers come to
  your game anyway, as everyone's enemies do), the refugees and High Ground. The jobs that give you someone to escort, rescue or
  kill (a squire, a scribe, a courser, a patrol, a synth boss, a captive) are shared.
  Turn this off with `bSharedRadiants = false`.
- **Your own story instead:** the host can set `sStory = own` so everyone plays the main story and
  the faction quests in their own game, getting a notice when a friend finishes a story quest. Play
  it side by side: kills count for everyone, and each of you talks to the characters yourself. A
  story character that a friend's game says died where they were nowhere near, or that a friend's
  game switches on, stays as your own story has it. So does one you both saw die, once you load a
  save from before it died: your save decides. A side quest then never moves your story on
  (Sanctuary doesn't make you a Minuteman because a friend joined them).
- **Locked story areas:** with `sStory = own`, doors that a main-story stage opens (Fort Hagen's
  elevator, the Institute relay, Mass Fusion's reactor) open for each player at their own stage. A
  friend who is further along walks through; you are refused until you get there yourself. With the
  default shared story you all reach those stages together. Side-quest doors (the Museum of Freedom, Vault 81, Cabot House)
  open for everyone once each has the quest, since side quests are shared. Doors you unlock with a
  key, a bobby pin or a terminal open for your friends too.
- **Factions with separate stories:** your NPCs are shared, so if one of you is at war with a
  faction the other has joined, that faction's people are hostile to both of you where you stand
  together.
- **A new character:** play the opening up to leaving Vault 111 on your own; you can be connected
  meanwhile. Nothing from the session touches it, and what your friends did is applied once you're out.
  Using an alternate-start mod: see [Alternate-start mods](#alternate-start-mods).
- Players who join later catch up on everything that already happened this session. So does anyone
  who loads a save or dies and reloads.

For the closest shared world, start from similar saves (for example, everyone at the same point in
the story). Things that were already different between your saves before the session stay different.

With the shared story (the default), make big story choices together. Quest progress only moves forward, so if
one player sides with one faction and another player with a rival one, both games get both results.
If an earlier version left your main story stuck after Unlikely Valentine (Getting a Clue never
started), join a shared-story session once: it starts Getting a Clue for you. On your own, open the
console and type `setstage 229E6 10`.

What happens in a session is saved into your game when you save. Use a separate save for co-op if you
want to keep your solo playthrough untouched.

The host's game also keeps the shared world on disk (`bSaveSession`, on by default), one file per
character: `Documents\My Games\Fallout4\F4SE\F4Multiplayer.<character>.session`. The next time
they host that character, the session carries on where it stopped, whatever mods they have then (a
session saved by 0.8.11 or older carries on only with the same load order). Hosting
another character (a solo playthrough, or a new one) hosts that character's own session, and the
co-op character's is kept for later. If the shared world has moved on since the save the host loaded,
the game asks as hosting starts whether to carry on or to go back to how it was at that save. To be
asked, stop hosting, load the save and host again. A load in the middle of hosting carries on without
a question, and a notice tells you so once if the shared world has moved on since that save. If the world goes
back while a friend plays on, a message in their game asks them to load a save of theirs from before that point when
something can't be put back without it. A joined friend who loads a save of another character leaves the session. Delete a character's file to start its session over. The save before the last one is
kept beside it (`.bak`): if the file is ever damaged, the host carries on from that, and the damaged
file is kept as `.corrupt`.

Coming from 0.8.5 or earlier: the old `F4Multiplayer.session` becomes the session of the first
character that hosts with a save played in that session. A character with no such save starts a
fresh session and leaves the old file where it is. To give the old session to a character by hand,
quit the game and rename `F4Multiplayer.session` to the file name the game's log names for that
character (`F4Multiplayer.log`: "this character starts its own in F4Multiplayer.<character>.session"),
replacing that character's file if it has one. Going back to an older version starts that
version's session afresh.

## How your stories can differ

You play in one shared world, but each of you keeps your own save. What the session shares is the same in every
game while you play together. The rest stays as each save has it.

The same for everyone:

- The NPCs and enemies around you, and who is dead.
- Loot in containers and on bodies (ammo, chems, food, junk), doors and locks, buttons and terminals.
- Side quests: whoever moves one on moves everyone along, and a joiner is caught up on the host's.
- The map, what is built in settlements, the time of day and the weather.

Each player's own, always:

- Your character: level, SPECIAL, perks, caps, inventory, weapons and armor.
- Companions and romance: each game keeps its own affinity.
- Keys, notes, holotapes, bobbleheads and magazines: each of you collects your own.
- A settlement's workbench storage (unless the host's `bSharedStorage` shares it, as it does by default), vendors, survival needs. A radio station
  plays the same for everyone who listens to it (the host's `bSharedRadio`), but who listens to what is each player's own.
- Misc quests (if the host sets `sQuests = story`), and the radiant quests not listed above (the Castle's defense,
  for example).
- Attacks on a settlement a friend owns: each game runs its own (attacks on the host's settlements are the host's,
  `bSharedAttacks`).

The main story and the factions follow the host's `sStory` setting:

- **Shared (the default):** one story for everyone, starting from the host's. When you join, your game is brought
  to the host's point, one step after another. From then on, whoever moves the story on moves everyone along, with
  that player's choices. Nothing goes backwards: where you were already further than the host, you stay there, and
  what you did before joining isn't sent to the others. Make the big choices together: if two of you side with
  rival factions, both games get both results.
- **Own (`sStory = own`):** each of you plays the main story and the factions in your own game, at your own pace,
  with your own choices. Say you blew up the Institute and your friend hasn't: it is a crater in your game and still
  stands in theirs. You can still walk round their Boston with them, and story characters you meet there are shared
  like any NPC. But a story character a friend killed while you weren't there stays alive in your game, and doors
  that a story step opens open for each of you at your own step. If you are at war with a faction your friend has
  joined, its people are hostile to you both where you stand together.

What carries over:

- What happens in a session goes into your save when you save. Nothing resets or goes back: progress only moves
  forward.
- The host's PC keeps the shared world between sessions, so dead NPCs stay dead next time.
- Whatever was already different between your saves before the session stays different. For the closest world,
  start from saves at a similar point in the story, or each make a new character.

## New characters and alternate starts

A new character plays the opening on their own, up to leaving Vault 111. While a player is in the pre-war Sanctuary
or in Vault 111 and has not yet done "Exit Vault 111", the session leaves their game alone: no shared NPCs, quests,
time, weather or damage, and no teleports to or from them. What friends did meanwhile is applied once they are out.
A host's game starts hosting only once it is out.

### Alternate-start mods

No alternate-start mod has been tried with this mod yet. This is what its code says should happen; reports are
welcome.

- The mod knows the opening only by those two places, the pre-war Sanctuary and Vault 111. A start that wakes you in
  Vault 111 counts as the opening until you leave the vault (or the start marks "Exit Vault 111" done). A start anywhere else (a room of the mod's own, or out
  in the Commonwealth) doesn't: the session shares your world from the first moment, with time, weather and NPCs.
  If the start has scenes of its own, a friend's game could run their NPCs or change the time under them. So play
  the mod's start through before you host or join.
- A host's session is filed under the character, and the game gives a character its ID when its name is confirmed.
  If your start has you make your character somewhere else than the pre-war Sanctuary, name your character and save
  before you host or join. Otherwise hosting may start over with a fresh session once you have your name, and a
  friend who joined before naming theirs may be told "you loaded another character" the next time they load a save.
- With the shared story, the host's and your friends' main-story progress may be brought into your game even if
  your start skipped the main quest (the session starts a quest you haven't, unless your start stopped it). If your character is meant to have a story of their own, ask the host for `sStory = own`.
- Everyone needs the alternate-start mod installed to share its start (what comes from a mod only one player has
  is left out in the other games).

## Dedicated server (optional)

`F4Multiplayer\F4MPServer.exe [--port 7779] [--max-players 4] [--password X] [--friendly-fire] [--own-story] [--story-quests]` runs a server
without playing (over UDP only). Everyone, including you, then joins by address, from the F1 menu or with
`sServerAddress` in the ini (see [Joining by address](#joining-by-address-without-steam-friends-on-a-lan-or-over-a-vpn)).
Its connections are encrypted as a host's are, so players and the server all need 0.36.0 or newer.

Its console takes commands while it runs: `players` lists who is in (by number), `kick <n>` and
`ban <n>` remove one, `bans` lists the bans and `unban <n>`, `unban ~alias` or `unban all` lifts
them, `lock` and `unlock` close and open the session to new players, `password <text>` sets the
password (`password -` removes it, `password` says whether one is set) and `help` lists them;
Ctrl+C stops the server. `--ban-file PATH` keeps the bans in a file so they outlive the server;
without it they last until it stops. `--allowed-addresses 203.0.113.7,198.51.100.0/24` lets only those addresses join
(IPv4 addresses and ranges; this PC always can), and at the console `allowed` lists them masked, `allow <address or range>`
adds one, `disallow <n>` (or the address) takes one off and `allow all` lets every address join again. The session's
clock is the lowest-numbered player's; `clock <n>` gives it to player n while they are in, `clock auto` gives it back. The
others' clocks follow its sleeps and waits at once up to a week of game time; past that they catch up a day every ten
real minutes, so their sky runs fast for a while. Changes at the console last until the
server stops.

## Known limitations (early version)

- Friends' faces haven't been tried with LooksMenu or with a heavily sculpted character yet; reports welcome.
- Keys, notes, holotapes, bobbleheads, magazines and quest items can't be given to a friend, and a weapon or armor put
  in a container is given only with the host's `bContainerGifts` on (the default): otherwise drop it near them.
- If you and a friend hit the same enemy in the same instant, one of the two hits can be lost.
- Misc quests (holotapes, notes, "talk to" errands, but Diamond City's wanted posters, and those the host's `sQuests = safe`
  shares) and radiant quests other than those listed under "Radiant quests" are not shared, nor are attacks on a friend's own settlements: each game runs its own (attacks on the host's settlements are the host's, `bSharedAttacks`).
- Vault 114's gear door and security gates opened from a terminal or card reader open for everyone. Other doors
  a quest script opens may still open only for the player who opened them.
- NPCs killed in a session come back when their area resets in the host's game. On a dedicated server
  there is no host's game, so they stay dead for that session.
- Workshop building is shared one way per object, except at the host's settlements with `bSharedWorkshop` (see [Host settings](#host-settings)): elsewhere, what a friend builds appears in your game as a plain copy you can't scrap, wire or assign settlers to (they can, on their side). A friend's lights and machines light up and run as their game powers them, once they have been to that settlement in the session; wiring or snapping to a friend's pieces doesn't cross games. Only things the workshop can build are copied, and no container that comes with things in it. What you keep in a copy of a friend's container comes to your inventory when the copy goes (they scrap it, or the session ends).
- If you load a save while in a session, a piece a friend moved or scrapped between that save and now stays where your save had it until the next session (the rest of their building comes back as it is now).
- Each NPC is run by one player's game. One run by the other player's game walks with it but doesn't play its work, sitting or idle animations or greet you (talking to it works); a friendly NPC passes to your game when you stand next to it and the other player is well away. Settlers you recruit run separately in each game, except at the host's settlements with `bSharedWorkshop`, where friends see the host's.

## Uninstalling

Back up your saves first. Once the mod is gone, F4SE leaves the mod's part of the `.f4se` file beside each save unread.

- **With a mod manager.** Remove the mod in Vortex or Mod Organizer 2.
- **By hand.** Delete these from `Fallout 4\Data`.
  - `F4SE\Plugins\F4Multiplayer.dll`
  - the `F4SE\Plugins\F4Multiplayer` folder (texts, About page, release notes)
  - the `Interface\F4Multiplayer` folder (the multiplayer menu)
  - the `F4Multiplayer` folder (this guide, the bug report script and the dedicated server), if you extracted it there
- **Files the mod wrote (optional).** In `Fallout 4\Data\F4SE\Plugins`, delete `F4Multiplayer.ini` (your settings),
  `F4Multiplayer_recent.txt` (addresses you joined) and `F4Multiplayer_hosting.txt`, if there. In
  `Documents\My Games\Fallout4\F4SE`, delete the `F4Multiplayer*` logs, crash reports and bug reports. A mod manager may
  have put the first three in its overwrite folder instead.

The mod changes no Windows settings and installs nothing outside these folders.

## Problems

- "Connection to the host is unstable": nothing has come back from the host for 4 seconds. It
  usually recovers ("connection restored"); after 20 seconds you're disconnected and the mod keeps
  trying to reconnect.

- Bug reports: attach one file, `F4Multiplayer-report-<date>_<time>.txt`, from
  `Documents\My Games\Fallout4\F4SE`. It holds this launch's log and the one before, the mod's newest
  crash and hang reports, a crash logger's newest crash log and F4SE's log, with Steam names, Steam IDs, IP
  addresses and your Windows user name and folder taken out (never a `.dmp`). The F1 menu's *About*
  page has *Write a bug report*; after a crash the mod writes one at the next start by itself, and
  after a hang right away (a note on screen names the file). For a game that won't start, or never
  reaches the menu: right-click `F4Multiplayer-report.ps1` in the mod's `F4Multiplayer` folder >
  *Run with PowerShell*. If Windows says the file is blocked, right-click it > *Properties* > tick
  *Unblock* > *OK*, and run it again. The script can't know the Steam names of the players and friends
  your game saw: look for them in the file before you post it. It is plain text: read it in Notepad
  first. When F4SE couldn't load the mod, the script also says so and why.
- A bug that shows in one game often has its cause in another's. While you play together, *About* also has *Write one
  with friends' logs*: yours is written at once, and each friend is asked in their own game (a note on screen, and a row
  at the top of their F1 menu). Only a friend who picks *Send* there sends theirs, each time anew: the same kind of file,
  with the same things taken out before it leaves their game and their list of mods in it. A copy of exactly what was
  sent is saved beside their own `F4Multiplayer.log` (`...-sent.txt`), and *Stop sending* on their menu ends it. It comes
  a little at a time while you all play, and lands beside your report as `...-player<number>.txt`: attach them all. Read
  them before you post them, as your own.
- F4SE says "F4Multiplayer.dll couldn't load plugin" when the game starts (or `f4se.log` in
  `Documents\My Games\Fallout4\F4SE` has that line): Windows refused to load the mod's file, so the mod
  never ran and wrote no log of its own. The usual causes, most likely first:
  - An antivirus blocked or quarantined the file. Look in its quarantine or protection history, restore
    `F4Multiplayer.dll` and allow it, then reinstall the mod.
  - A mod manager left a broken or missing file. Reinstall the mod. With Vortex, keep its staging folder
    on the same drive as the game (Vortex > Settings > Mods).
  - With older versions of the mod (0.28 and before): the PC has no recent Microsoft Visual C++ runtime.
    Update the mod (newer versions need none), or install Microsoft's latest "Visual C++ Redistributable
    for Visual Studio 2015-2022" (x64).

  The bug report script (above) reads `f4se.log` and says which of these it looks like.
- Logs: `Documents\My Games\Fallout4\F4SE\F4Multiplayer.log`, and the last three launches' as
  `F4Multiplayer.1.log` (the one before) to `.3.log`. They name other players as `player N`, Steam
  accounts by a short alias such as `~3fa2c1`, and mask IP addresses. Crash logs, hang `.dmp` files,
  screenshots and logs from older versions can still hold names: the bug report file (above) takes
  them out of the logs and crash logs. `sLogLevel = debug` adds more detail when you are asked for it.
- "Your mods differ from the host's (N): see F1" (joined and told so): the multiplayer menu's *Compare mods* page lists every plugin you are missing and every one only you have (the log has them too); you can play, but what comes from those is left out in the other game. Plugins in another place in your load order are listed as nothing to change. Plugins the host lets differ (`sIgnoredPlugins`) are listed only where they move another plugin. To share a mod's content, install or disable yours to match, then restart the game: it loads mods only when it starts. "You just asked the host; try again in a few seconds": *Ask the host again* works once in five seconds.
- "The host has F4Multiplayer 0.22 and you have 0.23.1" (or "a newer / an older F4Multiplayer than your ..."): everyone needs the same version of this mod. The message says who is behind: that player updates to the latest from the Nexus Files tab and removes or disables the old copy (in the mod manager, or in `Data\F4SE\Plugins`).
- No "Invite to Game" or "Join Game" in Steam: the host must have started the game with F4SE and
  `bHost = true`; check the host's log for a "Steam: hosting lobby" line.
- An invite arrives but accepting it (or Join Game) does nothing, and F1 and the hotkeys do nothing
  in your game: the mod didn't load there. Start the game with F4SE (see [Playing](#playing)), then
  look in `Documents\My Games\Fallout4\F4SE\f4se.log`: it says whether `F4Multiplayer.dll` loaded and,
  if not, why (most often a game version other than 1.11.240, or a missing Address Library, which F4SE names as
  "address library needs to be updated"). If F1
  works but accepting the invite still does nothing, close any other Bethesda game that is running
  (Fallout 76, even minimized, can take the join), then restart Steam and try again.
- "you're hosting, so you can't join friends": pick *Stop hosting* in the F1 menu first; only the host
  sets `bHost = true`.
- "The host isn't in the game yet": the host's game is at the main menu, loading, or in Vault 111's
  opening. Your game keeps trying and joins once the host is in.
- "you loaded another character": the session belongs to the character you played it with. Load
  that character's save (and join again, if you're a friend).
- "the host is in another session now": your game lost its connection and, trying again, found the
  host playing another character (or a fresh session). It leaves rather than mix that session into
  your save; join again from the menu if you want to play in it.
- "this game is set to host ... so it can't join friends": `bHost` is on, so this game can't join
  friends. Pick *Stop hosting* in the F1 menu (or set `bHost = false` in `F4Multiplayer.ini`) first.
- "hosting didn't finish starting last time" or "the game crashed last time while hosting": the
  game closed while hosting was starting (or crashed while you hosted alone, with an older version),
  so the mod turned `bHost` off rather than host again at every start. Pick *Host a session* in the
  F1 menu to host; it is remembered for the next start once your own game is in the session.

---

Fallout 4 is a trademark of Bethesda Softworks LLC. F4Multiplayer is a free fan-made mod, not affiliated with or endorsed by Bethesda Softworks or ZeniMax Media.
