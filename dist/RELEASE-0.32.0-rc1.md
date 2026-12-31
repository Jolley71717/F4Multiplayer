A test build of 0.32.0, a release with new features and a change to how games talk to each other. Install a crash logger (Buffout 4 or Addictol) before testing, or a crash leaves nothing to read. Report with the plugin log (F4Multiplayer.log in Documents\My Games\Fallout4\F4SE, or F4Multiplayer.1.log if you restarted the game since) and the crash log; the first lines of the plugin log name the build. The plugin log names players as `player N` and leaves Steam ids and addresses out; crash logs and screenshots can still hold names.

## 0.32.0

Players need 0.32.x to play together, and a dedicated server needs 0.32.x too. A 0.31 game and a 0.32 game can't join each other, so everyone in a session updates together.

## Crash fixes

- The host's game no longer crashes when a quest blows up something in a place you haven't been to yet. With RobCo Battlezone this could crash the host at every load.
- A friend who kept fading out in a crowded place, such as the Diamond City market, was rebuilt on your screen over and over. One player's game crashed right after that. It no longer happens over and over, which should stop the crash too, but we haven't proven that was the cause.

## Security

The server now checks more of what a joiner's game tells it, so a tampered game can do less to your session.

- Map markers from a joiner are checked and limited to the pace of normal play, so one joiner can no longer fill in everyone's map.
- A joiner can't take over an NPC that is far away from them.
- A pickup now says who took the item and where. Your game no longer removes a weapon or armor from your world when the friend who took it was nowhere near it.

## New

- Kill moves are shared. You see your friend's kill animation, and the enemy dies when it ends.
- Container gifts are on by default, and they work in containers you built at a settlement too. Put a weapon or a piece of armor in, and a friend can take it out. If you'd rather keep your containers to yourself, the host can set `bContainerGifts = false`.
- The weather follows the host, radiation storms included, when you're outside in the same weather region.
- Two beta switches in the Multiplayer settings, both off. "New movement for other players" moves friends and their NPCs with the game's own walking, so they handle steps and slopes better. "Quest classifier" only writes to the log for now.

## Fixes

Companions and NPCs
- A friend's companion that a quest scene was holding somewhere else now shows up beside your friend. Piper could be missing for a whole session this way.
- A friend's companion stays beside them while their game is paused. It used to wander off after a minute.
- An enemy that was an ash pile in your save but alive in your friend's game now stands up in yours. Before, it could hit you while you couldn't see it.
- An NPC that comes back to life in your game has the health it has in your friend's game.
- A spawned NPC that died in your friend's game no longer stays standing in yours when your game runs slowly.
- Friends' voice lines play even when one of your mods changes that line.
- A friend lands where they really are after a fast travel or a door, instead of standing somewhere else on your screen.
- A friend who walks backwards in first person with their weapon away now turns round and walks on your screen. Their legs used to run forward while they slid back.

Saves and being down
- You can't save while you're down or dead, so a save can't be used to get up for free or load you back in dead. The host's `bSaveOnDown` autosave still works.

Items and XP
- Something you drop right before a fast travel or a door now reaches your friends.
- Only the XP from a kill is shared as kill XP. Picking a lock just after a fight no longer counts.
- Rewards an NPC gives you in conversation are shared with friends too.

Power armor
- A lent frame keeps its fusion core, including the one found in frames out in the world, and your own cores stay yours when you give it back.
- A lent frame is no longer taken from your friend when you walk away.

Settlements
- At the host's settlements only the host's settlers are there during the session. Recruits your own game made at the same place are put away while you play, and they're back when you leave.

Menu
- The bug report dialog says where the report is, and the About and Join by address pages are easier to read.
