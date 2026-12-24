# The in-game menu

Press **F1** while playing (no menu or console open) for the multiplayer menu. Nexus users asked
for a way to host, join and change settings without editing the ini or using the Steam overlay;
this is it. The key is `iKeyMenu` in `F4Multiplayer.ini` (a Windows virtual-key code in hex;
`70` = F1, `0` turns it off). F1 is not bound by Fallout 4 itself; if another mod uses it, change
the key.

The key opens the mod's own menu in the middle of the screen, and the MULTIPLAYER entry in the game's main and pause menus
opens it beside their list (see [UI.md](UI.md)). This page is about what its pages do, and the message box they fall back to
if its movie won't load.

## What it's made of

The pages are built in [src/game/UiPages.cpp](../src/game/UiPages.cpp), and shown in the panel ([UI.md](UI.md)) when its movie loads:
every row on one scrolling page, and the players in a list at the right of the main page. Choosing a player opens their page.

If the movie is missing or won't load, the same pages show in the engine's own message box instead: the "Are you sure you want to
quit?" dialog (`MessageBoxMenu`), created through `MessageMenuManager::Create` with our header, body text and up to **four buttons**.
Each page is one box; pressing a button closes it, and on the next frame its action runs and usually opens the next page. Longer
lists get a `More (1/3)` button. This is only a fallback, kept while the panel is new, and is to go in a later version once the panel
has been fully adopted. Everything that exists only for it in `UiPages.cpp` (`inPanel`'s other branch, the paging, `MAX_BUTTONS`) goes
with it.

## Pages

**Main.** The first line is the session: not in one, connecting to (or refused by) a host, in a
host's game with the ping, or hosting (through Steam with the lobby open, or on a UDP port). Then
who is with you, one line each as the F6 player list shows them, and, when the host changed the rules
for going down, a line saying them ("Host's rules: revive limit 3 per fight, 30 s to bleed out"). Buttons
depend on the state:

| State | Buttons |
|---|---|
| Not in a session | Host a session, Join a friend, Settings, Close |
| Joining or joined | Leave, Join someone else, Settings, Close |
| Hosting | Invite friends (Steam lobby open), Host controls, Stop hosting, Settings, Close (with More) |

- *Host a session* starts the session server in your game, as `bHost = true` does at startup, with
  the transport and settings from the ini, and connects your game to it. Once your own game is
  welcomed by that server it writes `bHost = true` to the ini, so the next time the game starts it
  hosts again; never before, so a start that crashes doesn't host again at every launch
  (`net/HostStart.h`). *Stop hosting* writes `bHost = false`. If the port can't be bound, the main
  page says so.
- A start (the menu's or `bHost`'s at world load) leaves `F4Multiplayer_hosting.txt` beside the
  sessions until our game is welcomed or the start ends without a crash. A launch that finds it turns
  `bHost` off and says so ("hosting didn't finish starting last time"); so does one after an older
  version's crash with `bHost` on and nobody else in the session (its crash report says). A friend's
  invite or Join Game refused while `bHost` is on names the way out: *Stop hosting* in the menu, or
  `bHost = false`.
- *Invite friends* opens the Steam overlay's invite dialog for your lobby (what the overlay's
  "Invite to Game" does).
- *Stop hosting* disconnects everyone and closes the lobby.
- *Leave* disconnects from the host and leaves their Steam lobby; the game stops reconnecting.
- *Compare mods (N)* comes first, once the host's mod list has come and yours differs from it (N:
  the plugins only one of you has; plugins the host lets differ count only where they move another
  plugin's form IDs, so a join they alone differ in has none). With it the
  main page has more buttons than a box holds, so they turn over with *More*.

**Host controls** (hosting only). The first lines say whether the session is open or locked, the
password (as your ini has it) or that there is none, and how many players are banned. Buttons:

- *Kick or ban (N)* lists everyone else in the session; pressing a name gives *Kick* and *Ban*.
  A kicked player is dropped with "Multiplayer: the host removed you from the session" and their
  game stops reconnecting; they can join again. A banned one hears "the host banned you", and every
  later join is refused with "The host has banned you from this session". The HUD says what was
  done ("Sam was kicked"), or why not (the player left meanwhile; no Steam account known, so they
  were kicked instead; the ban list could not be saved).
- *Lock the session* / *Unlock the session*: while locked, nobody new is let in ("The session is
  locked: the host isn't letting anyone new in"; their game tries again each minute). Those in it
  stay, a game that restarts while still in the session gets back in, and so does a player who joined
  during this server run and dropped out (their game crashed, their connection broke or timed out),
  as long as they come back by the Steam account they joined with (a direct connection has none, so there by
  their game identity alone; one who joined over Steam and comes back direct, or the other way round, is
  refused). The server remembers them in
  memory only, so a restart forgets them: after one, nobody is let through the lock until they have
  joined again while it was open. A player the host kicked or banned is not taken back while it is
  locked, nor is another game of the same Steam account. The host's own game is never
  locked out. The lock isn't saved: hosting again starts open.
- *Password*: in the panel its page has *View password*, *Change password* and *Remove password*, each going through a dialog
  (`ui/shared/f4mp/ui/Dialog.as`, which popups use too). To change it the host types one and presses Enter, or chooses *Make one up* for eight letters and digits (none that look
  alike). It's written to `sPassword` in the ini and sent to the server. *Remove the password* clears both. Players already in stay.
  The log says only that the password was changed or removed, never what it is, and the keys typed aren't logged. A password holds
  printable ASCII with no spaces or `<>`, so friends on any layout can type it and the ini keeps it as written. Friends enter theirs
  under *Password* in the panel's settings. There's no typing with a gamepad, or in the message box: the box has only *New password*.
- *Banned (N)*: the bans, newest first, by name while the server that banned them still runs, and
  by a short alias (`~3fa2c1`) and date after; pressing one lifts it, and *Unban everyone* lifts all.
- *Allowed addresses: every address* or *Allowed addresses: N*: who may join by address (`sAllowedAddresses`,
  `common/AddressAllowList.h`). Its page lists the entries masked (`203.0.113.x`, `198.51.100.x/24`), whole while
  *Show the addresses (hold)* is held, as the join page's recent addresses are. *Add an address* opens a dialog like
  the address one, taking digits, dots and one `/` (Ctrl+V pastes the clipboard's first line); a bad entry says so in
  the dialog and nothing is saved. Choosing an entry takes it off; the last one, and *Let every address join*, ask
  first, since an empty list lets every address in. Each change is written to the ini and handed to our own server in
  the same process (`Server::SetAllowedAddresses`, no message on the network), which takes it on its next tick: a UDP
  connection from an address off the list is dropped as it connects, before it has a player id or any packet of
  its is read, and logged masked at most once a minute per address. This PC and Steam friends are never kept out;
  players already in stay. The message box can't type, so there the page only takes entries off and turns the list
  off. There is no "always allow this address" on a joiner's *Let in* page: the host's game never learns a joiner's
  address, and while the list is on, only addresses on it get as far as asking.

- *Anyone can find this game: On/Off* (with Steam): puts the running session on the list of games, or takes it off. Turning it on
  goes through two pages: what the list shows and who sees whose Steam account, then what a player let in can take and do. The
  name in the list is typed in a dialog of its own (`sListName`, any script's letters). It ends with the session, unless the
  ini's `bListGame` lists each one. See "Listed games" in [DESIGN.md](DESIGN.md).

Each command goes to your own server (`kHostCommand`, protocol 42) and the page after it waits for
its answer (`kHostInfo`), up to a second, so it shows what is true. The server takes these only
from the host's own game (the local connection whose identity is the host's) and refuses and logs
anyone else's ("player 2 is not the host: their host command was refused", at most once every ten
seconds per player). Bans are kept by Steam account and by the game's own identity, both as salted
hashes, in `F4Multiplayer.bans` beside the session files (`F4Multiplayer.dev.bans` with the dev
channel); the file never has a name or a Steam ID, and the log names a banned player only by their
alias. The dedicated server takes the same commands at its console (see INSTALL.md).

**Compare mods.** Your load order against the host's, by file name: *missing in your game* (the
host's plugins you lack, in the host's order), *only in your game* (yours the host lacks), and *in
another place in your load order* (plugins you both have that are out of the host's order among
their kind, or light in one game and full in the other; one moved plugin is named alone, not every
plugin it passed). Since protocol 36 the moved ones are nothing to change: form IDs are translated by
plugin name (DESIGN.md, Form IDs across load orders), and only what comes from a plugin one of you
lacks is left out. The host's `sIgnoredPlugins` come with its list and are left out as the server
leaves them out: named only where one moves another plugin's form IDs (missing, extra or out of
place before it). Ten names a page, *More* to turn. In the session, *Ask the host again* asks the
host for its list; the answer goes to the HUD whatever it says. The server answers one ask in five
seconds of the last list it sent, so the game doesn't ask sooner, and says "you just asked the host;
try again in a few seconds" instead; an ask unanswered in ten seconds is over. The host's server
sends its list (`kLoadOrder`, protocol 35) before welcoming a joiner whose list differs. A joiner hears
"your mods differ from the host's (N): see F1" once, and again only when it changes; only moved
plugins are no news. A hello without a plugin list (a bot) is still refused for a load order other
than the session's, and a refused game's HUD says the same line, at every refusal. The log has
every name (`Session: mods: ...` lines); the dev channel's `mods` says what is known and `mods ask`
asks again, and `mods forms [formHex]` shows the session's plugin table and an ID in both numberings.

**Join a friend.** Steam friends who are hosting Fallout 4 co-op right now, by name: those whose
rich presence advertises a lobby (the same "connect" string the overlay's "Join Game" uses) or who
Steam reports in a lobby of this game. Steam hands out a friend's rich presence only once it has
been asked for, so pressing *Join a friend* (or *Look again*) first asks for every online friend's
(`RequestFriendRichPresence`) and shows the page when the answers have arrived
(`FriendRichPresenceUpdate_t`), or after 1.5 seconds; the screen is empty for that moment.
Pressing a name joins their lobby, and the join carries on as an accepted invite would (you see
"joining your friend's game", then "connected"). If `sServerAddress` is set, `Join <address>`
connects to it directly (the UDP/LAN case). With nobody to list, the page says how many friends
are online and how many are in Fallout 4, so you can tell where the list
stops.

**Find a game.** Below the friends (with Steam): the games their hosts have listed, fifty at most, those that can be joined first.
Beside each stand its story, version, other mods and password, and why it can't be joined if it can't. Choosing one says that
its host is a stranger and that everyone in its Steam lobby will see your account, and *Ask to join* joins the lobby; the host
then lets you in or not. A lobby that can't be entered, a friend's too, is said on the HUD: it is gone, full or closed, or Steam
gave no answer in 20 seconds. *Look again* searches at most every 5 seconds, ten times in 5 minutes; sooner, the page shows the last
result and says how long to wait.

**Join by address.** Below the friends, the *Join by address* row opens a page with *Type an address*, up to five
recent addresses (newest first), *Show the addresses (hold)* and *Forget these addresses*. The typing dialog is the
password's (`UiAddressEntry.h` says what may be typed): Ctrl+V pastes the clipboard's first line when it is an
address, and *Join* checks the text before it connects. The address shows whole only in that box; the status line,
the HUD, the recent rows and the log show it masked (`192.0.2.x:7779`, or `(name):7779` for a host name), and the
show button reveals the recent rows while it is held (Enter or the left mouse button down; three seconds at least,
so a tap shows them too). Only an address that was joined (the host's welcome came) is remembered: in
`F4Multiplayer_recent.txt` beside the ini, never in it, and never with a password. Nothing is rejoined at the next
start. When nothing answers in 8 seconds the status line and the HUD say so once ("No answer from that address..."),
and a name that does not resolve says so; the game keeps trying every 5 seconds. A refusal for the password adds a
*Type the host's password* row that retries at once. A gamepad cannot type; the message-box fallback lists the two
most recent addresses.

A host appears on this page only if the joiner's Steam shows them as playing Fallout 4: Steam
shares rich presence and lobby membership for a friend only inside the game it sees them in. The
check is the host's own Steam profile: it must say "In-Game: Fallout 4" while they host. Two things
on the host's side decide that: how the game is started (through Steam, with F4SE set as the
launcher; a game started some other way may run with Steam unaware of it), and the profile's
"Game details" privacy, which must be Friends Only or Public. On the test rig the host's game was
started directly, and the joiner's Steam saw the host as online but not in a game
(`steam friends`: `inGame=false app=0 connect=''`), while the host's own presence was intact
(`steam`: `ownConnect='+f4mp_lobby <id>'`). The invite and "Join Game" paths still work in that
case, and the page says so. A lobby search
(`RequestLobbyList`) is not an alternative: the lobby is friends-only, and Steam leaves
friends-only lobbies out of searches.

**Settings.** Your own switches, each shown with its current value and written to the ini when
toggled (only that line changes; comments and the rest of the file stay):

| Setting | Ini key | Takes effect |
|---|---|---|
| Voice chat | `bVoiceChat` | at once |
| Spoken lines | `bSpokenLines` | the next line |
| Compass markers | `bCompassMarkers` | at once |
| Fast loading | `bFastLoading` | the next loading screen |
| Lend power armor | `bLendPowerArmor` | the next time a friend asks |
| VATS skips friends | `bVatsSkipsFriends` | the next time VATS looks for targets |
| VATS skips friends' companions | `bVatsSkipsFriendsCompanions` | the next time VATS looks for targets |
| [beta] New movement for other players | `bEngineMovement` | at once |
| [beta] Quest classifier | `bQuestClassifierShadow` | the next game loaded |

The two *[beta]* switches are experimental and off by default. *New movement for other players* (Friends you see)
has friends' characters and the NPCs mirrored from their games walk with the game's own movement step instead of
being put on their path every frame (docs/DESIGN.md, "Engine-driven movement"); it is only how your game draws
others, nothing is sent, so friends need not turn it on. *Quest classifier* (Game) is the classifier's shadow mode:
once a start of the game, at the next game loaded, it judges your other mods' quests and logs its verdicts; it
changes nothing yet.

Then, in the panel, *Password* (for hosting or joining), and *Session options*.

The *Voice* page, the first of Settings, also has *Voice volume* (`iVoiceVolume`, in steps of percent), *Talk icon* (`bTalkHud`),
*Output device* (`sVoiceOutput`, the system's default and then each device by name, a press moving to the next) and, in
the panel, *Mic test*. The mic test plays you back and shows your level above the rows, sending nothing to friends, and
stops when the page closes. With voice chat off, the page's other rows are greyed out and do nothing. The microphone
itself is the one chosen in Steam's voice settings, since Steam's voice calls take no device.

**Session options**, a row of Settings: the rules of a session you host, which everyone in it plays
by. They are kept apart from your own switches because they do nothing in someone else's session:

| Setting | Ini key | Takes effect |
|---|---|---|
| Friendly fire | `bFriendlyFire` | the next session you host (it's sent to joiners in the welcome) |
| Shared story | `sStory` (`shared`/`own`) | the next session you host |
| More quests | `sQuests` (`safe`/`story`) | the next session you host (with the story shared) |
| [beta] Quest mods' stories | `bShareModQuests` (on) | the next session you host (with the story shared) |

Spoken lines plays a friend's lines as a plain sound at your copy of the speaker; it never starts a
conversation, a Say or a scene, so it can't leave you held in dialogue the way the old
`bExperimentalVoiceLines` (no longer read) could.

## Testing it

The dev channel drives it without the keyboard: `mpmenu open` opens the panel in the middle of the screen, `mpmenu panel` beside the
main or pause menu's list, `mpmenu box` the message box; `mpmenu close` closes it. `mpmenu press <n>` presses a button of the page
showing (0 is the way back, the rows are 1 and up, then the players), `mpmenu type <text>` types in a dialog, and `mpmenu` reports the page's buttons, counters and body text
(line breaks shown as `/`; the channel's reply is a single line, as are all of these).
`hotkeys` says why a key may be doing nothing: focus, `menuMode`, the console, which chord keys
(Alt, Ctrl, Win) are down, each hotkey's code and whether it's down, and how many presses were
blocked. `steam friends` lists what Steam says about each friend (state, game, lobby, "connect"
presence); `steam refresh` asks for their presence, as the join page does. `hostctl` says what the
host's game last heard from its server: locked, password set, the number of bans and their aliases.
Things to check in a real two-game session: the menu opens in gameplay only (not in the Pip-Boy or
over the console); hosting from the menu lets a friend's "Join Game" work; the friend's game lists
the host on the join page and joining from there connects; Stop hosting disconnects the friend
cleanly; Leave stops the reconnect loop; each settings toggle changes the ini line and nothing else.
