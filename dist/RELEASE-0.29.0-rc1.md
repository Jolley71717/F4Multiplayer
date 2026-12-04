A test build of 0.29.0, a release with a change to how games talk to each other. Install a crash logger (Buffout 4 or Addictol) before testing, or a crash leaves nothing to read. Report with the plugin log (F4Multiplayer.log in Documents\My Games\Fallout4\F4SE, or F4Multiplayer.1.log if you restarted the game since) and the crash log; the first lines of the plugin log name the build.

## 0.29.0

Everyone in a session needs 0.29.0: it can't join 0.28.x.

Fixes
- Kills by a friend's companion, settler or other NPC no longer count as that friend's own kill. Only the friend's own blows and their companion's give them the kill, as in the base game, and quests that check who made the kill see the right killer.
- A protected or essential NPC knocked down in one game now lies down in the other games too, instead of standing up and fighting there, and gets up with it.
- After a short connection drop, two players who rolled the same random encounter no longer both keep their own copy of it: one run gives way to the other, as when nobody drops.
- Borrowed power armor no longer stays on after the loan ends while its owner is still in the game (a connection drop, or the owner loading a save). The borrower is taken out of it, so there is one frame and one wearer in every game, and the "owner left" message only shows when the owner really left.
