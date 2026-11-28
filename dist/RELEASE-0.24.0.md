0.24.0. Everyone in a session needs it: it can't play with 0.23.x. Install it over 0.23.2.

From this version on, players can play together whenever their first two version numbers match: any 0.24 can join any other 0.24, whatever the last number. If they don't match, the game tells you both versions and who needs to update.

Fixed:

- **Crashes with gun mods like WARS.** A weapon whose shot the mod couldn't match to a projectile could crash the game when an NPC fired it. Every shot now gets a projectile.
- **Two rare crashes in combat and when a friend joins.** One happened in the host's game, in the animation system, as a friend joined. The other happened when the game ran its own combat logic on the copy of the other player. Both are guarded against now.
- **A container you build in a shared settlement holds the same loot for both of you.** Before, each game had its own crate, so what one player put in the other never saw. Now a put or a take shows in both games. When a crate is scrapped, or when the friend leaves, the friend gets back only what they put in, never the host's items.
- **No leftover pieces after loading an older save in a session.** If the friend loaded an older save while in the host's settlement (after a death, say), pieces the host had since scrapped or moved could stay behind in the friend's game, like a floating lamp. They're now removed once the host's building has come in.
- **The Castle's siege is fought once, together.** Each game used to run its own siege, so both players saw two sets of attackers, and the friend's siege could start on its own. Now the host's siege is the one both players fight. When the host's side wins, the quest moves on in the friend's game too, with its own reward.
- **Synth infiltrator attacks on a settlement** are now handled like the other settlement attacks: the host's game decides them, so they don't happen twice.
- **The Minutemen's refugees job** is now shared, so both players should get the same refugees rather than a set each. This one hasn't been tested in a game yet: tell us if the friend ends up with extra settlers.

Under the hood: a test tool for the rig drives a second player along behind the first, so whole quests can be tested with two players.

This build is identical to 0.24.0-rc1 (its log names rc1).
