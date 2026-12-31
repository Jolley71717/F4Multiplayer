# Flash UI

The plan for the multiplayer menu. How it's built and what was learned about the game's menus is in [UI.md](UI.md).

## One menu, one movie

Every page below is a page of `F4MPMenu` and `MPMenu.swf`: the same menu, input and lifetime in every session state. A
second movie is only for something non-modal with a life of its own, such as a HUD party strip or a hosting badge.

The pages stay in `src/game/UiPages.cpp`, which already builds them from `Session::GetStatus()` and hands each to one
function, `Show(body, buttons)`. That function gets a second output, the Flash panel:

- The movie takes a whole page: `SetPage(serial, body, rows, hints, keepRow, framed, players, header, markdown)`. Its list scrolls, so `More` goes away
  from lists.
- A page's one line of status goes across the top, with room kept for it, so rows start at the same place on every page. Rows
  take the full width, or the left 2/3 with what the chosen row does in the right 1/3 on pages that say so.
- Long text: a faint frame whose right side is one line, with a handle on its left, sized to the part shown. Lists: the game's
  double chevrons where there is more above or below, and Up and Down stop at the ends. The wheel over the text, or Up and Down
  on a page with no rows to move between, scroll the text; the gamepad's bumpers (`LShoulder`, `RShoulder`) page it on any page.
- **About**, the main page's last row: the mod's name and version, and `dist/about.txt` (English).
- **Controls**, on the main page: the plugin's keys, changed by pressing the row and then the key. They take effect at once and
  go to the ini. Each key is in a column on its row, `W)`, as the game's own Controls page has it. A key another bind has, or
  that the game or menus need, is refused and the status line says why. A key the game has a control on (E, W, or R
  in workshop mode: read from its control map with the player's own remappings, `GameKeys.h`) is taken, and the status line
  says it will do both. A control used only in menus counts for the voice key alone, the one of ours read there, and the
  game's debug views count for none. The log says once at start which of our keys the game uses too, or that none is.
- The panel stays open between pages. The main thread queues a page and the panel applies it in `AdvanceMovie` (Flash
  objects are written only in a menu's own update). A press carries the page's serial, so a stale one is dropped.
- Esc, Tab and the gamepad's B go back a page. The main page redraws when its status changes.
- `UiPages::Press` and `Describe` work on the panel too, so the rig scripts it and reads the log, without screenshots.
- While the panel is open, the Multiplayer row under it dims as the game's own do with a submenu open.
- The menu key (F1) opens the panel in the middle of the screen, and closes it from any page. The Multiplayer entry opens it
  beside the main menu's list. The message box stays as the fallback if the movie doesn't load.

## Developer HUD

`bDeveloperHud`, a row of the menu's About page, and `iKeyDevHud` (F11; F12 is Steam's screenshot key): live numbers in the top right corner while a game is loaded, for testing and bug reports. `ui/DevHud` and `src/game/UiDevHud.cpp` are the second movie: a menu of the game's UI that doesn't pause, take input or show a cursor. The main thread gathers the text four times a second and the menu writes it in its own update. It is drawn in the HUD color it is told, not through the game's renderer, in `$DebugTextFont` (Consolas in every language's font config, where the terminals' font changes in Chinese and Japanese) so its columns line up.

```
JOINED 127.0.0.1:7779 (ping 9ms) – F4MP v0.44.0
Sanctuary Hills 0000DD60 (-80352, 89600)
3 (me)               0.0s  @talking
1 (host)      12m    0.1s
5             8m     1.4s  @pipboy
6             away   6.0s  @crafting
[60 fps – 16.7/33ms – 3 hitches (12s ago) – f4mp 0.12/0.40ms]
```

The link and why it isn't up yet (`dedicated`: the server has no host player), the mod's version (which names the protocol); where you are; a row for each player, yourself first, behind their compass marker (`f4mp/ui/Marker.as`, as the menu's player list draws it): how far (`away`: another cell or worldspace, `??`: somewhere your game doesn't have), how long since their last state came (yours: since the server was last heard; amber past 1 s, red past 5 s), and the menu they are in by the protocol's name (`Protocol::MenuKind::Name`); then frames, hitches since the last load, and the mod's own time per frame (median and 99th percentile). English only, whatever the game's language: the columns stay aligned and the words are the logs'. Addresses are masked and players are their numbers, as it goes into screenshots. `devhud [on|off]` on the dev channel reads it, on one line, and turns it on or off for the run.

So far: the link and why it isn't up yet, ping, players and how far away, frame rate and times, the mod's cost, and where you are. The dev channel's counters could follow.

## Push-to-talk HUD

`bTalkHud`, on by default. `ui/TalkHud` and `src/game/UiTalkHud.cpp`: while the player transmits, a microphone at about (907, 658) on the 1280x720 stage, between the crit meter and the fatigue head; in power armor at (871, 658), its HUD's meters being elsewhere, and in that HUD's color (as the panel opened there); under the pause menu, the usual place and color. Its inner bracket lights with speech and its outer one when loud; the microphone itself stays solid. Hosting with nobody there yet, the talk key still records and meters, sending nothing, so the icon can be tried alone. The level comes from decoding our own voice pieces (`VoiceLevel.h`). Its thresholds are guesses until set from real values: the log has each press's level. Friends who are talking could follow.

**Voice**, a page of Settings. With voice chat off, its other rows are greyed out. Beside voice chat, open mic, range and spoken lines it has voice volume, the talk icon, the output device, and in the panel a mic test that plays you back and shows your level, sending nothing to anyone. The microphone itself is chosen in Steam's settings, since its voice calls take no device.

## Ping marks

`ui/PingHud` and `src/game/UiPingHud.cpp`, a menu like the push-to-talk HUD's: an icon where each ping is (an arrow, white or gold for loot; a red cross for an enemy; two green chevrons for going there, as in SkyrimCoop), with its distance under it in the pinger's color. Out of view it waits at the edge of the screen with a pointer the way to turn. Opened with the first ping, and kept for the session. See DESIGN.md, Pings.

## Main menu → Multiplayer

```
MAIN MENU
  Continue · New · Load · [Multiplayer] · Settings · … · Quit
                               │
                               ▼
              ┌────────── MULTIPLAYER ──────────┐
              │  Host a game                    │
              │  Join a game                    │
              │  Settings                       │
              │  Back                           │
              └──┬──────────────┬───────────┬───┘
                 │              │           └─► your own settings (voice, keys,
                 │              │               compass, fast loading…)
                 ▼              ▼
   HOST                          JOIN
   ① Session options             ① Friends hosting now (names)
      password · max players        [Direct connect…]  ← text field: address, password
      shared/own story ·         ② Your game: Continue · Load · New
      friendly fire · revive        (the game's own; New plays Vault 111 alone,
      rules                         joins on leaving it)
   ② Your game: Continue ·                     │
      Load · New (the game's own)              ▼
        │                        loads save → in world → connects
        ▼                        ③ Mods differ? → compare page → [Join anyway] / [Leave]
   loads save → in world →       welcome → HUD: "Joined Friend A's game"
   server + Steam lobby up
   HUD: "Hosting — invite
   from the pause menu"
```

- **The game's own load screen, no picker of ours.** Host sets hosting to start after the load, and `Tracker::Check`
  already waits for the world and the end of the opening. Still to confirm: that the game's load panel can be opened
  this way. A character and save picker can come later if this feels wrong.
- **Friends' rows are names at first.** `ScanFriends` gives a name and a lobby, and the mod list only comes after
  connecting. Later the lobby can publish a mod hash, player count and lock state, for rows like
  `Friend A  2/4  mods ✓  🔒`, without changing the game protocol.
- **A Steam invite** accepted at the main menu goes to JOIN step ②.

## Pause menu → Multiplayer

The page depends on the session state, with no reload in any of them:

```
PAUSE MENU  … · [Multiplayer] · Settings · …
                     │
   ┌─────────────┬───┴──────────┬──────────────────┬──────────────┐
   ▼ DORMANT     ▼ HOST WAITING ▼ JOINING          ▼ HOSTING      ▼ JOINED
   Host this     Waiting for    Connecting to      Status: lobby, Party
     game          the world,     Friend A,          players, lock Compare mods
     → options     or out of      retrying         Party (name,   Leave
     → [Start]     Vault 111    Refused: why         health,      Settings
   Join a friend Cancel         Cancel               place, ping)
     → list →    Settings       Settings           Invite friends
     "Join as                                        (Steam overlay)
     Nora?"                                        Host controls
     → compare                                       kick · ban ·
     mods                                            lock · password
   Settings                                        Session options
                                                   Stop hosting
                                                   Settings
```

- **Join from the pause menu** joins as the character being played, after asking, as session changes get saved into
  that character. It has the same mod compare step as the main menu's route.
- **Settings** are personal and can be changed in any state. **Session options** are host rules, passed to the server
  when hosting starts: chosen before hosting, and read-only while hosting unless a rule is confirmed to apply live.
  Today Session options is a row of Settings (`UiSettingsRows`, four pages of rules), changeable in any state, and its rules apply from the next
  session hosted; the step before hosting is still to build.
- **A Steam invite** accepted in the world asks first, as for a menu join. While hosting, it also says accepting stops
  the session.

## Session state behind both

```
                 Host (either menu) / bHost opt-in
   ┌─────────┐ ──────────► ┌──────────────┐ in the world, ┌─────────┐
   │ DORMANT │             │ HOST WAITING │ out of the    │ HOSTING │
   │(default)│ ◄────────── └──────────────┘ opening ────► └─────────┘
   └─────────┘   Cancel                                        │ ▲ loads of the same
     ▲ ▲ ◄───────────────────────────────────────────────────┘ └ character: stays
     │ │    Stop hosting · other character · quit to main menu · quit game
     │ │
     │ │  Leave · kicked/banned · other character · quit to main menu
     │ └─────────────────────────────────────────────┐
     │ Join (menu, invite, direct)                   │
     ▼                                               │
   ┌─────────┐  connected + welcome   ┌────────┐ ────┘
   │ JOINING │ ─────────────────────► │ JOINED │
   └─────────┘ ◄───────────────────── └────────┘
     retries every 5 s while   dropped: reconnect (intent kept)
     in the world; Cancel
     leaves. Refused: the page
     says why

   Always, even DORMANT: tidy co-op leftovers on load (stand-ins, frame copies, ghosts)
   Launch: always DORMANT, unless bHost / sServerAddress opt-ins are set
```

Where this differs from the code today:

- **Host lasts this launch only.** `Menu::Host` writes `bHost = true` once our own game is welcomed by its server
  (never before: a start that crashed used to leave it on, and every launch hosted again), so the next launch hosts
  again. `bHost` becomes only the ini's opt-in. A launch after a start that never got going (its marker,
  `net/HostStart.h`) turns `bHost` off today.
- **Another character goes dormant.** With `bHost` set, hosting restarts under the new character today.
- **Quitting to the main menu clears a menu Host.** Otherwise the next load would silently start hosting.

## Order of work

Text entry (direct connect, typed passwords) is a spike of its own and holds nothing up: generated passwords and the
ini's address cover the gap.

1. **Pause menu and guard (done).** The entry and panel work in both menus, and `StartHosting` refuses at the main menu.
2. **Flash pages (done).** The panel shows the F1 pages through the game's renderer, with Controls and About.
   Voice and the talk icon, then the developer HUD, follow in pull requests of their own.
3. **Hosting page.** The status summary and a party list with ping and health.
4. **Main menu Host and Join.** The flows above, with the session state changes. Until then Host at the main menu gives a
   popup saying a game must be loaded first.

## Still to check

Seen only under CrossOver on a Mac: the main and pause menus, and two games in a session over a direct connection (joining, and seeing each other):

- **Windows, by someone with it:** the panel through the game's renderer (it draws, the cursor and popups are over it, and its
  ground is see-through), Controls, and the `build.ps1`, `package.ps1` and `deploy.ps1` changes (each pull request gets this on the project's rig).
- **The rest of a session:** hosting and joined pages in the pause menu, the main page's live status, host controls, hosting
  from the menu's own row, and joining over Steam with an invite.
- **A gamepad, and MCM installed.**
- **Mouse buttons in Controls, and closing the panel with a menu key bound to one:** their codes in the game's input are a guess; the log says what it heard. CrossOver can't try them.
- **Translations:** the menu's new texts are machine-written.
