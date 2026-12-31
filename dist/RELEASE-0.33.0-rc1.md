A test build of 0.33.0. It can't join 0.32 games. Install a crash logger (Buffout 4 or Addictol) before testing, or a crash leaves nothing to read. Report with the plugin log (F4Multiplayer.log in Documents\My Games\Fallout4\F4SE, or F4Multiplayer.1.log if you restarted the game since) and the crash log; the first lines of the plugin log name the build. The plugin log names players as `player N` and leaves Steam ids and addresses out; crash logs and screenshots can still hold names.

## 0.33.0

Everyone in a session needs 0.33.x, so update together. A 0.32 game and a 0.33 game can't join each other, and a dedicated server needs 0.33.x too.

## New

Voice chat page and talk icon
- Settings has a Voice page now. It has voice chat, open mic, how far away you hear friends, voice volume, the talk icon and the output device friends play on. With voice chat off, the other options are greyed out.
- A mic test plays your own voice back and shows your level. Your friends don't hear any of it.
- A microphone shows on your HUD while you transmit, and it lights up with your voice. It works in power armor too. You can turn it off on the Voice page.

This one was made by a player who sent it in on GitHub. Thank you!

## Fixes

Power armor
- A friend now climbs into their power armor and out of it on your screen, with the game's own animations. The suit used to appear on them all at once.
- A power armor frame placed during play shows the pieces you put on it in your friend's game. Before, your friend saw a bare frame, or no frame at all. When you take a piece off, it goes from your friend's screen too.

Loading screens
- When a friend goes through a door, fast travels or loads a save, the people and creatures around them wait for them to come back. They used to start walking off after a few seconds, companions told to wait included. Your friend's character also leaves at once instead of standing frozen at the door.

Companions
- If a companion you ask to join is already with a friend, the companion you had comes back to you. You used to end up with nobody.
- A companion you told to wait stays yours when you walk away. A friend's game nearby could take them over and they'd wander off.

Settlements
- Playing at a friend's settlement no longer leaves invisible leftovers from their furniture in your save. A few more used to pile up every session.

[Code signing policy](https://github.com/Jolley71717/F4Multiplayer#code-signing-policy)
