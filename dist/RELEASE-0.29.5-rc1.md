A test build of 0.29.5, a patch release that joins 0.29.x games. Install a crash logger (Buffout 4 or Addictol) before testing, or a crash leaves nothing to read. Report with the plugin log (F4Multiplayer.log in Documents\My Games\Fallout4\F4SE, or F4Multiplayer.1.log if you restarted the game since) and the crash log; the first lines of the plugin log name the build. The plugin log names players as `player N` and leaves Steam ids and addresses out; crash logs and screenshots can still hold names.

## 0.29.5

Players on 0.29.x can play together. Most of the new checks run in the host's game, so hosts and dedicated servers should update first, and each player's update protects their own game too.

## Security

This update protects your game from a player whose copy of the mod was changed to cheat or to cause trouble. If you only play with friends you trust nothing changes for you, but please update anyway. If you join sessions with people you don't know, or run a dedicated server, update before your next session.

Before this update, a changed game in your session could do the following, and now it can't.
- Empty the ammo, aid and junk from the boxes at your settlements. A friend can now only take back what was put in a box since your game last loaded. If a friend takes something that was already there before that, your game keeps its own copy too.
- Give every player any items or a huge amount of XP through a made-up quest reward. A reward is now shared only when it matches a quest stage that player's game really reached, in amounts a real turn-in gives.
- Put any object into your world as a dropped item or a weapon on a rack, including things that aren't items at all. A drop or a rack weapon now has to be a real item, and a drop has to come from near the player who dropped it.
- Hurt or kill you from anywhere on the map, help up someone who wasn't down, or kill NPCs nowhere near them. Hits, help-ups and NPC deaths now only count from a game that is near them.
- Flood the host's settlement with build and scrap requests, or build at a settlement the friend wasn't at. A friend's workshop requests are now paced, and only count at the settlement they're at.
- Turn a settler's store against you by giving it a raider faction. A store now keeps only a faction that fights nobody.

Until everyone in your session has updated, play only with people you trust.
