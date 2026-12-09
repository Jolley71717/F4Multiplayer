A test build of 0.27.0. Everyone in a session needs it: it can't play with 0.26.x. Install it over 0.26.1.

Fixed:

- **Loot is the same in every game.** Chests, bodies and NPCs' inventories now roll the same random loot for every player, so what one of you sees in a container is what the other sees too. It rolls again when the area respawns, the same for everyone.
- **A killed NPC's weapon stays in its body for everyone.** When an NPC died, its gun could fall out in one player's game and stay in the body in the other's, so it could be looted twice. Now it goes back into the body in every game, without bringing extra ammo with it.
- **NPCs carry the same gear in every game.** A friend's copy of an NPC now wears and carries what the NPC rolled in the owner's game, instead of different clothes, accessories or weapons.
- **Wiring a pylon in a shared settlement works for friends.** A friend's wire to a pylon now powers the lights in its range in both games, and a second wire to the same spot is recognised as one.
- **No forward run when a friend backs away after standing still.** A friend who stood still for a moment, or stood up from a crouch, and then backed away could show a short forward run first. Now their character backs away straight away.
- **Fast loading leaves your vsync alone.** After a loading screen the mod only turns back on the vsync it turned off itself, so a vsync setting from your game or another mod stays as you set it.
- **A burning NPC's health stays the same in every game.** An NPC standing in a fire set by the other player's Molotov could slowly lose health in one game only, a few points over a minute. Now that game gives the health back like any other damage it shouldn't have taken.

New:

- **Every setting in F1 › Settings.** All the settings players can change are now in the menu, grouped on pages, so you no longer need to edit the ini file for them. Each one says whether it applies at once, at the next session or at the next start.
- A freeze report in the log now says whether the mod was involved at all, which makes reports easier to sort out.
- The log now notes the game speed and vsync every 5 minutes. If your game seems to speed up over time, please send the log with a bug report.

Known:

- A host's game speeding up over a long session is still being looked into.
- A corpse can still lie in a different spot in each game after it's knocked around.
