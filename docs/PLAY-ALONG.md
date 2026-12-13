# Play-along: a person plays as a client, two bots come along

Most sync is tested by scripts on the rig, but some of it only a person can judge: whether a friend's stand-in walks,
runs and swims like a person, whether a fight looks right, whether a quest's stages, NPCs, lines and rewards arrive as
they should. Play-along lets one person check that on a **client's** game, the side most players are on, with two other
games in the session playing along: the host's game on one PC and a joiner on the VM. Both are bots. They follow the
person around the world, through doors and into quests, fight what the person fights, and write a marker into every
log whenever the person sees something worth a second look.

It is test tooling for the dev channel (`bDevChannel = true`), never a player's feature: nothing of it runs, and no key
of it is read, in a game without the dev channel. The code is `src/game/PlayAlongPlan.h` (what it decides, unit tested),
`src/game/PlayAlong.cpp` (the commands, the patrol, the marks) and the friend bot (`src/game/FriendBotPlan.h`,
`FriendBot.cpp`), which does the following.

## The session

| Game | Machine | Who plays | Dev channel |
|---|---|---|---|
| Host | PC A (the rig's host PC) | a bot: `follow` the person | on |
| Joiner 1 | the VM | a bot: `follow` the person | on |
| Joiner 2 | the person's PC | the person, by hand | on (for `mark`; it needs nothing else) |

1. Put the same build on all three games (the rig's rules for which DLL may go on the rig hold as ever). Set
   `bDevChannel = true` in each game's `F4Multiplayer.ini`. On the person's game, add the hotkeys by hand (they are in no
   shipped ini), on keys nothing else uses, for example `iKeyMark = 6B` (numpad +) and, for the
   movement mode, `iKeyMoveMode = 6D` (numpad -).
2. Host a session on PC A; join it from the VM, then from the person's PC. Each game's player list says which player
   number the person is (`player N`; the bots' dev channel answers `status` and `net` with it too).
3. On each bot: `follow N` (N the person's number; walking only, add `travel` to let it teleport where no walk reaches
   the person), and `assist on` if it should fight. From the rig's tools that is
   `dc host "follow 3"`, `dc vm "follow 3"`, `dc host "assist on"` (tools/rig/env.sh), or `tools/devctl.ps1 "follow 3"`
   on the machine itself.
4. Play. Press the mark key whenever something looks wrong (or right, to compare later). `follow off` on a bot stops it.

A bot also stops by itself, and lets go of its player, when the person leaves the session or it ends. It lets go for a
load, a save, a menu, a conversation, and while its own player is down or dead, and drives again once that is over.

## The commands (dev channel)

- `follow <player N | N> [travel] [follow]`: follow that player, walking only unless `travel` is given (below). `follow off`
  stops it and says what still drives the player (the friend bot of `friendbot on`, a patrol), if anything;
  `follow` alone gives the state (the friend bot's status line with `along=on assist= speed= stuck= travel=on|off
  travels=`).
  - **How it moves.** The engine's own AI movement, as it moves a companion or an NPC: the player is AI-driven
    (`Game.SetPlayerAIDriven`, PlayerCharacter::SetAIControlledPackage) and given a package the engine makes for the
    player itself, a Travel package to the leader's stand-in, made again as the leader moves. The engine's Travel
    procedure asks for a path on the navmesh and the actor's path follower walks it (stairs, doors in the way, around
    obstacles). `follow N follow` uses the engine's Follow procedure instead, which crashed a friend's game once a
    stand-in went (FriendBotPlan.h); it is there to look into that, not to play on. Without `travel`, never a teleport:
    what moves the player is the game's movement.
  - **Distance and speed.** The package's location radius is the follow distance (200 units; 350 behind a leader in power
    armor), so the engine itself stops the player that far off. The speed is chosen by how far behind the bot is: walk
    near, jog from 300, run from 450, and run whenever the leader runs (not sneaking) and the bot is past the follow
    distance. The engine never applies a package's speed to the player (its Travel procedure skips the player), so the bot
    puts the speed on the player's path itself each frame, with the engine's own call; the person's run toggle is left
    alone. The engine's packages have no sprint.
  - **Doors.** When the leader's state names another cell, the bot walks to where it last saw them, picks the load door
    there that leads where they went and activates it, as E does. A door locked to the bot (no key to it in its
    pockets) is never picked. A door it gets no nearer to in 30 s (no path there), or one that does not take it
    through after 3 tries, is given up on and not picked again in that place: the bot looks for another.
  - **Fast travel, out of range.** Where the leader can't be walked to (no door leads where they went, the door does not
    take the bot through, or the leader's stand-in is out of the loaded area), the bot pauses, lets go of its player and
    logs why (`paused: ... (walking only: ...)`). It follows again by itself once a walk reaches the leader: their
    stand-in near again, or a door to where they are found. Where the leader was never seen (the bot came here without
    them, say on a `walkto` errand), it looks for a load door here that leads exactly where they are, the nearest to it,
    and walks through; it pauses only when there is none. Without `travel`, a leader two or more places away from such a
    spot (no door here leads straight to them) is an honest pause: the bot says so and waits.
  - **The mod's travel, only when asked: `follow N travel`.** This is a teleport, not movement: the mod's own travel
    to a friend, the teleport key's hold (Party::TeleportTo, its checks and all), used in the cases above (out of range
    after 8 s, no door after 2 s, including where the leader was never seen) and when the stuck moves fail. With it, a
    door the bot can't reach (30 s no nearer) means a travel at once, not the next door; and where the leader was never
    seen, a door to them more than 1500 units off means a travel rather than the walk. At most 3 travels in any 5
    minutes, 20 s apart, however often the leader is reached between; past that the bot pauses as without it until the
    oldest is 5 minutes old. Two stuck or door travels in a row, each needed again within 2 minutes, gained nothing: no
    more travels in that follow (30 s kept up beside the leader clears that count). A travel the mod refuses is not counted. A lasting
    refusal (Survival) means the bot walks only for the rest of that follow, the reason in its pause line. Any other
    refusal (the leader in a memory, a menu or a scene) is tried again 20 s later.
    A stuck with the leader more than 150 units above or below (another floor) travels without counting toward either
    limit, at most 10 times in a follow. After a travel lands, a bot left off the navmesh (on a wreck or a
    rock where the leader stood) is put on its nearest point within 256 units, as the engine's own
    MoveToNearestNavmeshLocation does (never after the person playing took over), and it is not judged stuck for 6 s
    from the landing.
    Leave it off for any run whose movement is being measured (the rig's rules count only real movement), and say in the
    report that it was on.
  - **A path the engine can't find.** The bot reads the engine's own path state for its package. When the search to
    the leader fails (twice in 4 s, or held), or a partial path ends with the leader still beyond the gap, it aims at
    the navmesh's nearest point under the leader instead (a marker of the session's, never saved), if that point is
    within 256 units of them, until it gets there, the leader moves off, or 15 s pass (the package's routine renewal
    leaves it be). The status line shows our position, whether we and the leader stand on the navmesh, the path state
    and these aims.
  - **Power armor, vertibirds.** In power armor: followed on foot from further off. In the air for more than 2.5 s (a
    vertibird): the bot stays near on the ground below, 1200 units measured flat, and does not count itself stuck.
  - **Stuck.** Only more than 150 units past the follow distance, and judged by the bot's own body: under 48
    units of flat ground gained over a 4 s window (a bot walking while the leader outpaces it is not stuck, nor one at
    its stop distance, and a jump's rise is no ground). Then four moves with the virtual pad (the buttons the game's
    control map gives them), each a 4 s window apart: a sidestep left, right, left, right on open ground; a jump in place
    of the first and third only where the way ahead is blocked low and clear above (rays that see the world's geometry,
    never a body, so not the bot's own in power armor or with a weapon out). Then, with `follow N travel`, the mod's
    travel to the leader; without, a 10 s pause, and again.
- `assist on|off`: with `follow`, fight on the leader's side. The target is what the leader aims at (their weapon out,
  within 8 degrees of their aim), else what attacks the leader, else what attacks the bot; the bot starts no fight of its
  own. It draws its weapon (the engine's own draw, as the ready-weapon key's hold does it), aims with the virtual pad's
  right stick and fires with its right trigger, in bursts (a semi-automatic weapon fires once a pull). Off (the
  default): the bot fights nothing.
- `patrol <course>`: walk a recorded course in a loop, for the movement comparison: watch the bot's stand-in on the
  person's game against how the bot moves. The course is walked with the virtual pad (the game's own input, the same
  stick a player pushes), leg by leg: `walk`, `run`, `sprint` (the pad's sprint button), `jump` (a jump just before the
  point) or `swim` (pushed on through water). A leg stuck for 5 s gets a jump; stuck again, the point is skipped.
  - `patrol record [leg]` adds where the bot's player stands, reached by that leg (walk by default); `patrol save <name>`
    keeps the course; `patrol clear` empties the draft; `patrol list` lists the courses; `patrol off` stops.
  - The courses are in `Data/F4SE/Plugins/F4Multiplayer-patrol.txt`, beside the ini, one point a line; copy the file to
    the other bot to walk the same course there. A course is in one cell or worldspace, and stops when the bot leaves it.
  - Why the pad and not a package: a package needs a reference to walk to at every point (one placed at run time would
    go into the saves), and no package jumps on cue. Follow uses the package.
- `mark [note]`: write a mark (below). The mark key does the same with no note.

## The hotkeys (dev channel, off unless set)

- `iKeyMark` (a Windows virtual-key code in hex, as the other hotkeys): a mark, with a HUD note "MARK n written".
- `iKeyMoveMode`: switches the stand-ins' engine movement mode on and off (`puppetdrive move on|off`, called by name;
  the HUD says "Stand-in engine movement: on/off", or "not in this build" on a build without that mode).

Both are read like the other hotkeys: with the game's window in front, no menu or console open, and no Alt, Ctrl or Win
held.

## Marks, and finding them afterwards

A mark is one log line in every game of the session at once:

```
PlayAlong: MARK 4 by player 3 (ours) note="stand-in slid on the stairs" time=2026-12-12 20:31:05.123Z at=(...) cell=... world=... | player 1: standIn=(...) dist=310 reported=(...) drift=12 | player 2: ... | quests: 0001F25E=30 ... | session: link=joined id=3 hosting=false players=3 follow=off assist=off patrol=off
```

The game that marks writes `(ours)` and asks the others (a small message; the server passes it on), which write the
same mark with `(theirs)` and their own view: where everyone is in their game, each friend's stand-in against where that
friend last said they were (`drift`), the running quests' stages, and the session. `time` is UTC, so the three logs line
up whatever the machines' clocks' zones. A game without the dev channel ignores the message; a game or server from
before it drops it unread (its id is new, and nothing in the session waits for it).

Afterwards, find every mark in the three logs (`Documents\My Games\Fallout4\F4SE\F4Multiplayer.log` on each machine, the
VM's through the rig's tools):

```
rg "MARK " F4Multiplayer.log
rg "MARK 4 by player 3" host.log vm.log client.log
```

The lines just before a mark in each log are what each game was doing at that moment.

## What the bots can't do

- Talk: a bot neither starts nor answers a conversation; the person does the talking (the bots' games get the lines and
  stages as any friend's game does). A conversation on a bot's own game pauses it.
- Pick up, loot, trade, build, or press anything but a load door: they only follow, fight and walk courses.
- Sprint while following (the engine's packages walk, jog or run), or follow into the air: in a vertibird the bot stays
  on the ground below.
- Follow a script's move of the leader that leaves no door behind it, except with `follow N travel` (the mod's travel,
  which a quest scene, a memory or survival difficulty refuse, as for any player).
- Swim after the leader where the navmesh gives no path through the water: it waits on the shore (or, with `travel`,
  travels).
- Get unstuck everywhere: after the moves above it pauses and tries again, and logs `stuck`.
- Read a person's mind: assist fights what the leader aims at or what attacks them; an enemy the leader ignores and that
  ignores both is left alone.
