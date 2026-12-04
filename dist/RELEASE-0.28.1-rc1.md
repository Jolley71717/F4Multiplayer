A test build of 0.28.1, a patch of fixes. Install a crash logger (Buffout 4 or Addictol) before testing, or a crash leaves nothing to read. Report with the plugin log (F4Multiplayer.log in Documents\My Games\Fallout4\F4SE, or F4Multiplayer.1.log if you restarted the game since) and the crash log; the first lines of the plugin log name the build.

## 0.28.1

Fixes, no changes to how games talk to each other: 0.28.1 joins 0.28.0 and the other way round.

- The plugin now loads on PCs without a recent Visual C++ runtime installed (F4SE said "F4Multiplayer.dll couldn't load plugin"). It carries its own runtime now, and so does the dedicated server.
- An NPC killed by a grenade or other explosion now dies for every player. Before, it could stay alive in the other players' games (Wolfgang at Drumlin Diner).
- Moving a piece a settlement comes with (the Chemistry Bench at Sanctuary, say) into the next cell now shows for every player, and a player joining later sees the latest move.
- A friend's build at the host's settlement no longer goes missing or stands twice when the connection drops or the host answers slowly. The piece stays and is asked for again after the reconnect.
- Items you pick up or move while your connection is down are no longer duplicated in a friend's game. They are sent once you're back in the same session. A door a friend opens right after joining or loading in now opens in your game too.
- An item you pick up from a friend's drop is no longer given back to the ground after a moment.
- A friend who holsters or draws while sneak-walking now walks on, instead of sliding along in one pose for a second or two.
- A friend's shots no longer land on people in your game when the game runs out of room for their stand-in copies; they pass through as they should.
