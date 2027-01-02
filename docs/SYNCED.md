# What is shared in co-op

Each of you plays in your own game, with your own save. The mod keeps your games matching where it counts: the
same enemies, much of the same loot, the same quests and the host's settlements. This page lists, system by system, what is
shared between players and what isn't. It is written for version 0.21.0.

What each word means:

- **Synced:** the same in every player's game.
- **Partly:** some of it is shared; the line says what isn't.
- **Your own:** each player keeps their own, on purpose (your character, your save, your companion's affinity).
- **Not yet:** not shared today. Something we know about and may fix later.

Settings named here, such as `bSharedStorage`, are the host's, in `F4Multiplayer.ini` or the F1 menu, unless the line
says otherwise. [INSTALL.md](../dist/INSTALL.md) explains each one.

## Players

| What | Status | Details |
|---|---|---|
| Walking, running, sneaking, jumping | Synced | Friends are drawn a fraction of a second behind, so their movement stays smooth. |
| Being noticed while sneaking | Synced | Each enemy notices each player by their own perks, gear and light. A sneak attack counts if the enemy hasn't noticed you, even when it runs in a friend's game. |
| Factions joined | Synced | A friend counts as a member of the factions they joined, so the Institute's synths, for one, leave them alone in your game too. Which ones you join stays your own. |
| Face, hair, body | Synced | Their own face, sculpting and body shape. With LooksMenu on both sides, its body sliders and overlays too (not tried yet). If another mod has changed how the game builds faces, friends get a settler's face instead. |
| Armor and weapons worn | Synced | With the mods on each piece. Gear a script mod made while playing shows without that item or mod. Nothing a friend wears is in your game to loot. |
| Shooting, reloading, aiming | Synced | With the gun's own sound and muzzle flash. Friends' bullets, tracers and laser beams are seen in flight and do no damage. Many rounds of an automatic weapon show no tracer. |
| Melee swings, punches, grenade throws | Synced | |
| Gun bash (hitting with a gun's butt) | Not yet | Friends don't see it. |
| Missiles, mini nukes, explosive rounds | Synced | Seen in flight; the blast happens once in every game. |
| Name and health over their head | Synced | The name when you look at them, the health when they're hurt. F6 lists everyone's health and level. |
| Getting hit by enemies | Partly | An enemy that a friend's game runs hurts you through their game. You lose the health (scaled by your own difficulty), but your perks and legendary armor effects don't count against that hit, and it does no limb damage, radiation or stagger. |
| Going down and being helped up | Synced | A lethal hit knocks you down; a friend has 45 seconds to help you up. The host sets the rules. |
| Looking around while down | Your own | The mouse or stick turns the camera round you while you wait for help. |
| Crawling while down | Synced | The host's `bDownedCrawl`, off by default and experimental. Friends see you crawl, but in power armor you slide. |
| Everybody down | Synced | The group gets up again together at the last safe spot (the host's `bGroupRestart`, on by default). With it off, each loads their own last save. |
| Dying | Your own | Dying loads your own last save. You can't save while you're down (no quicksave, pause-menu save or autosave), so bleeding out never stands you back up on the spot. The host can have everyone autosave as they go down (`bSaveOnDown`): that one save is made. |
| Power armor | Synced | Friends see you get in and out and wear it. A frame you park stands where you left it in their game. Up to 64 frames per player that were placed during play are shared (12 until 0.36). Each shows the pieces on it in friends' games, and a piece put on or taken off follows. |
| Borrowing a friend's power armor | Partly | You can ask to borrow a friend's parked frame (their own `bLendPowerArmor`, on by default); it goes back to them where you get out. The loan ends if either of you leaves or you load a save. A piece with a mod made while playing isn't lent. |
| VATS | Partly | VATS runs in real time in a session, so friends don't stand frozen. The host can keep the game's slow motion, or slow everyone together while anyone is in VATS. VATS never picks a friend (your own `bVatsSkipsFriends`), nor a friend's companion such as Dogmeat unless it turns on you (your own `bVatsSkipsFriendsCompanions`). |
| Emotes (F2 to F4) | Synced | Point, cheer, clap. Not in power armor. |
| Ping (F8) | Synced | An enemy, an item, a friend or a spot, in the world and on everyone's compass for 15 seconds: look here, enemy here or going here. Tap a friend's mark to say you're on your way. |
| Voice chat | Synced | Steam voice, full volume up close and fading with distance. |
| Sitting and lying down | Partly | Chairs, couches, benches, stools, beds and sleeping bags show. At a workbench, a terminal, a cooking or chemistry station or a work spot, a friend just stands. In a vertibird a friend sits in a seat of it. NPCs a friend's game runs sit and lie in the same kinds of furniture. |
| Lockpicking, hacking, looting, talking, crafting | Not yet | No animation: a friend just stands there, and their tag says "[in a menu]". In the Pip-Boy their tag says "[Pip-Boy]" and they glance at their wrist now and then. |
| Pip-Boy light | Synced | |
| Level, SPECIAL, perks, caps, inventory | Your own | Nothing a friend does changes your character: no item, perk or point is taken from you or put on you for them. |
| XP | Partly | You get half the XP of a friend's kills. A player behind the group's average level earns a little more (catch-up XP, the host's `iCatchUpXp`). Quest XP comes with the quest in each game. |
| Survival needs, radiation, chems, difficulty | Your own | Jet slows only your own game. Your difficulty sets the damage you deal and take. The host picks the level enemies are built at and the chance of a legendary for everyone. |
| Teleport to a friend (F7) | Synced | Not in a conversation, a scene, furniture, a memory or Survival. In Survival it still follows a friend whom a quest just took somewhere, such as into the Institute. |
| Fast travel together | Not yet | Each of you fast travels on your own. Places one of you discovers are on everyone's map. |

## Combat and enemies

| What | Status | Details |
|---|---|---|
| The same enemies in every game | Synced | Each NPC is run by one player's game and copied in the others: the same raider in the same place, with the same health. |
| An NPC's gear | Partly | A copy wears what the NPC wears in the game that runs it when your game's copy carries the same items; otherwise it wears its own. Its body holds your game's own loot. |
| Who enemies go after | Synced | Any player. |
| Kills | Synced | Dead for everyone. The kill message names who did it. |
| Leveled enemies and legendaries | Synced | Built the same in every game, at the level the host picks (`sNpcLevel`, the group's average by default). |
| Random encounters and ambushes | Partly | Shared, fights and calm meetings alike (traders, travellers). Only the player whose game runs it can talk in it; the others see and hear it. Up to 96 such NPCs per player, 192 per session, are shared at once, the nearest first. |
| Enemy idle and work animations | Partly | An NPC run by a friend's game walks, fights, sits on chairs and lies in beds, but doesn't play its idle or work animations (hands up, cowering, hammering) in your game, or greet you. Talking to it works. |
| An enemy whose player opens a menu | Partly | Its copies stand still for a few seconds, then a friend's game nearby takes it over. |
| Creatures' kill moves on players | Synced | When a creature's blow would put a player down anyway, its kill move can play on them, and everyone sees it. They go down as it ends, and friends can help them up. The host can turn it off (`bCreatureKillMoves`). |
| Two hits at the same moment | Not yet | If you and a friend hit the same enemy in the same instant, one of the hits can be lost. |
| Explosions | Synced | Each goes off once in every game: grenades, mines, traps, cars, barrels, robots' and turrets' death blasts. |
| Limbs blown off | Not yet | Shown only in the game where it happened, for any creature. |
| Friendly fire | Synced | Off by default. The host can switch it in the F1 menu while you play, and everyone gets a message. A friend's grenade or Fat Man shell that lands at your feet hurts you even with it off. |
| Group difficulty | Synced | The host's `iGroupDifficulty` makes enemies tougher for each extra player (off by default). |

## NPCs and companions

| What | Status | Details |
|---|---|---|
| NPCs and what they do | Synced | Where they are and who they fight. A friendly NPC passes to your game when you stand next to it and the friend whose game ran it is far away. |
| NPCs in power armor | Not yet | An NPC in a power armor frame in its own game isn't put in the frame in a friend's game. |
| Conversations | Partly | A conversation plays in one game. Friends nearby see its subtitles and hear its lines (their own `bSpokenLines`). Its choices reach the others when they move a quest on. |
| Companions | Partly | One owner each: the first to recruit a companion keeps them, and a second player's recruit of the same one is dismissed with a notice. A companion walks with their owner in every game. Dogmeat too. |
| Companion affinity, romance, inventory | Your own | Each game keeps its own. |
| Robots built at a robot workbench | Partly | Each is its builder's, and friends see it with its parts and paint, following or not. A name you give it is shown to them too, up to 64 characters. Friends can't talk to it or recruit it. Up to 8 that aren't following are shown at once. |
| Vendors and trading | Your own | Each game's vendors have their own stock and caps. |
| Pickpocketing, an NPC's inventory | Your own | |
| Dead NPCs coming back | Partly | They stay dead for everyone until the host's game resets that area. On a dedicated server they stay dead for the whole session. |

## Quests and dialogue

| What | Status | Details |
|---|---|---|
| Side quests | Synced | When one of you moves a quest on, everyone moves along (never backwards). A joiner is caught up on the host's. |
| Main story and factions | Synced | By default one story for everyone. The host can let each player play the story on their own (`sStory = own`). Make big choices together: if two of you side with rival factions, both games get both results. |
| Misc quests, and Far Harbor's and Nuka-World's own stories | Partly | Shared with the host's *More quests* switch, on unless the host turns it off (about 80% of the game's quests then). Without it, each player's own. *More quests* only works with the shared story (not with `sStory = own`). |
| Quests from other mods | Partly | In beta. Shared with the shared story while the host's *Quest mods' stories* is on (the default). Everyone needs the same version of the mod, and a quest whose files differ stays that player's own, which the mod says on screen. Tried in the game with some of America Rising 2's missions. Vault-Tec Workshop's quests are shared the same way, and the vault's workbench and build areas open for everyone (not tried in a game yet). |
| Quests left out even with *More quests* | Your own | Quests whose targets each game picks, repeatable quests, quests that teleport you or deal with your own gear or rank, survival mode's and your dog's. |
| Radiant jobs | Partly | Shared with the shared story (and everyone's own `bSharedRadiants` on): the Minutemen's settlement requests and Preston's defense jobs (the host's), the Brotherhood's, the Institute's and the Railroad's repeatable jobs (those with someone to escort, rescue or kill included), Diamond City's wanted posters, Far Harbor's settlement requests. Everyone gets the same job for the same place, also those who join after its player has left. A settlement won by one of the Minutemen's jobs is given to everyone connected, each in their own save, with `bSharedWorkshop` on. Jobs for more than two players are not tried in the game yet. |
| Radiant jobs not shared yet | Not yet | The Castle's defense, the Minutemen's refugees, the Railroad's High Ground, and Nuka-World's settlement raids. |
| Quest rewards | Synced | When one of you turns a shared quest in, everyone gets the reward once. Not yet: rewards that a scene or a terminal hands out. |
| Companion quests | Partly | Curie's Emergent Behavior, MacCready's Long Road Ahead, Cait's, Nick's Long Time Coming and Danse's Blind Betrayal are shared. Each companion's recruiting and affinity are their owner's, and Dogmeat's and X6-88's quests are each player's own. |
| Memories (Kellogg's, DiMA's) | Your own | The player in the memory lounger plays it; friends are never pulled in. |
| A quest step that moves you | Partly | It happens only near the friend who did it. Farther away, you're offered to follow (hold F7). |
| A faction turning hostile | Synced | It waits until you're out of reach of that faction's people, then the HUD tells you whose choice it was. |
| Console quest shortcuts | Your own | A quest stage set from the console stays in the game of the player who typed it. |
| Quest terminals | Partly | Easy City Downs' race terminals are shared. Other terminals whose choices a quest keeps aren't yet. |
| Diamond City's synth accusation | Partly | Plays once for everyone. Only the player whose game runs it can talk to the two men. |

## World

| What | Status | Details |
|---|---|---|
| Doors | Synced | Opened, closed, locked and unlocked. A door a script or a quest opens nearby too. |
| Gates and vault doors | Partly | Security gates opened from a terminal, a card reader or a button, and the gear doors of Vaults 81, 114 and 118, open for everyone. So do the gates a quest opens in the Vim! Pop Factory's basement, General Atomics Factory and HalluciGen. Some other doors a quest script opens may still open only for the player who opened them. |
| Elevators | Partly | A friend's button press sends yours to the same floor, and a friend riding one is drawn on your own car. Trinity Tower's outside elevators have no call button, so yours waits for you if you aren't on it. A few special ones (Mass Fusion's glass elevator, mini cart lifts) still run on their own. Load elevators take each player by themselves, and the four that a terminal switches on (Greenetech Genetics, the Federal Surveillance Center, Med-Tek, Listening Post Bravo) then work for everyone. Doors that open by themselves and Pulowski shelters aren't shared. |
| Locks | Synced | A lock one of you picks, or opens with a key or a terminal, is open for everyone. |
| Terminals | Partly | What you read on a terminal is your own. What it opens or unlocks is shared. |
| Loot in containers and on bodies | Synced | Ammo, aid, food, junk and caps: what one of you takes is gone for the others. A chest and a body start with the same loot in every game (from 0.27.0; not an NPC spawned at run time, nor a chest already rolled in your save before the session). |
| Weapons and armor in homes' and settlements' containers | New, not seen in a game yet | One copy, the host's, each with its mods, name and condition (`bSharedStorageGear`, with `bSharedStorage`). Your own go in as you first look, and what is left of them comes back as you leave. |
| Who may use a container | New, not seen in a game yet | The host says it in the F1 menu for the container they opened last: everyone, friends they choose, or only them. What a friend still has in it goes back to them. |
| Weapons and armor in other containers and on bodies | Your own | Each game keeps its own. A friend's looted gun stays on your copy of the body. |
| The weapon a dying NPC drops | Synced | It goes back into the body in every game (from 0.27.0), so it is on the body for each of you, not on the ground in one game only, and the body holds the same rounds as before. |
| Keys, notes, holotapes, bobbleheads, magazines | Your own | Each of you collects your own. |
| Items lying about | Synced | Picked up by one of you, gone for all. |
| Things you pick up, carry and throw | Synced | Junk, bottles, tires and the like, and what players knock about. What a blast throws lands differently in each game. |
| Plants you pick | Synced | They grow back on each game's own schedule. |
| Buttons, switches, levers | Synced | A friend's press is made in your game by their stand-in. |
| Time of day | Synced | Everyone follows the host's clock. |
| Sleeping and waiting | Partly | The host's sleep or wait moves everyone's clock on. A friend's own sleep or wait counts in full for them, Survival included, and then their clock goes back to the host's time of day. |
| Weather | Synced | The host's, while you're outside in the same weather region as the host (the Glowing Sea, the Commonwealth, the coast's fog; where none can be read, within about 3 cells of the host): it changes when the host's does, as slowly (a radiation storm too), and your own game doesn't start other weather meanwhile. Elsewhere your own region's weather, and walking into the host's region your sky changes to its weather. |
| Cars, barrels, fuel tanks, gas pumps | Synced | Blow up once and stay wrecked in every game. Wrecks from before the session stay as each save has them. Gas canisters aren't shared yet. |
| Traps | Synced | Mines, tripwires, pressure plates, gun, grenade, flame, arc and radiation traps, IEDs, Far Harbor's bear traps: set off, disarmed or taken for everyone. The XP for disarming is the disarmer's. |
| Mines | Synced | A mine already in the world that a friend sets off beeps the whole countdown in every game. A mine picked up is gone for everyone. |
| Thrown mines, traps built in a settlement | Not yet | Each game's own. A mine a friend throws is theirs alone. |
| Areas that reset | Partly | When the host's game resets a cleared place, its enemies are back for everyone. |

## Settlements and building

At a settlement the host owns, with the host's `bSharedWorkshop` (on by default):

| What | Status | Details |
|---|---|---|
| Building | Synced | What a friend builds becomes the host's piece: on the host's power grid, counted in the host's settlement and kept in the host's save. The host must be nearby. |
| Who may build | Synced | The host's `sWhoBuilds`: everyone (the default), only friends the host chooses in the menu, or nobody else. A friend who may not build can't open the workbench there. The friends chosen are kept with the session. |
| Turrets and robots a friend builds | Not yet | They stay the friend's own pieces. |
| Scrapping, storing, repairing | Synced | Done by the host's game (`bSharedWorkshopEdit`, on by default). Scrap goes to the host's workbench, which also pays for repairs. Only fully destroyed pieces can be repaired. |
| Moving pieces | Partly | A friend can move the host's pieces, with what stands on them and their wires, while the host is at the settlement too. A piece snapped on to pass power can't be moved by a friend, nor can one be moved across the edge of a map square. |
| Snapping to another player's pieces | Not yet | |
| Wiring and power | Partly | A friend can wire the host's pieces, and scrap a wire of the host's. What the host powers that was there from the start, such as the Castle's radio transmitter, has power for everyone. A wire from a friend's own piece to a host's piece is refused. |
| Settlers' jobs | Synced | Friends can give the host's settlers a bed, a crop or a guard post. |
| Pieces with a settler | New, not seen in a game yet | The host's stores, crops, beds and guard posts no longer look unoccupied to a friend when a settler has them. The host's game must have had the settlement loaded. |
| Settlement goals (beds, food, water, defense) | Synced | Every player reads the same percent. For the Minutemen's jobs that ask for food, water or power: at the host's settlements, with the shared workshop on. |
| Supply lines and sending settlers | Synced | With the host's Local Leader. |
| Settlers and animals the host's settlements gained | Partly | Friends see them while the host's game has them loaded (up to 128 together). |
| Settlers and animals a friend's settlement gained | New, not seen in a game yet | At a settlement of theirs that the host doesn't own, everybody sees them while the friend's game has them loaded. They share the 128 places with the host's. |
| The settlement's figures | Partly | The workshop bar shows the host's food, water, power, defense, beds and happiness. The Pip-Boy's workshop list still shows your own. |
| Workbench materials | Synced | One pile at the settlements the host owns (`bSharedStorage`). The host can turn it off as you play, and each player then has their own. |
| Attacks | Synced | The host's alone (`bSharedAttacks`): one attack, fought together. A friend there while the host is away sees no attackers, and it ends off-screen. |
| What a friend builds there, in their own save | Not kept | It's the host's: it isn't kept in the friend's save. |

Anywhere else (a friend's own settlement, or with the shared workshop off):

| What | Status | Details |
|---|---|---|
| Building | Partly | What a friend builds shows in your game as a plain copy: you can't scrap, store, move or wire it, and your settlers can't work it. |
| Power | Partly | Shown, not shared: a friend's lights and machines light up as their game powers them, but their generator never powers your lamp. |
| Food, water, defense | Partly | A friend's crops, pumps, turrets and generators count in yours once you've seen them. Beds don't count in your settlement, but a quest goal for beds (Sanctuary's) counts everyone's and is met for all of you at once. Happiness, population and supply lines are each game's own. |
| Attacks | Your own | Each game runs its own. |
| Crafting stations | Partly | A chemistry, cooking, armor or weapons station uses the junk of the settlement it stands in, in your game. |
| Conveyor belts | Partly | They run or stop as their builder's game says. What rides on them isn't shared. |
| Machines (builders, hoppers, storage) | Partly | The game of whoever built one runs it. Friends can put materials in, see what it used, take what it caught in storage, and see it work. Weapons and armor it makes, and what lies on belts, stay in the builder's game. |
| Elevators you build | Partly | A friend's button press calls it, and it moves in every game. |
| Building done before the session | Partly | At a settlement the host owns, everyone sees the host's. At one a guest owns and the host doesn't, everyone sees that guest's (building there is still theirs alone). A guest's building anywhere else stays out of the host's world unless the host turns on `bShareGuestBuilds`. |
| Dedicated server | Not yet | No shared workshop: everyone builds their own pieces, and attacks are each player's own. |

## Items and trading

| What | Status | Details |
|---|---|---|
| Giving an item | Synced | Drop it from your Pip-Boy near a friend: it moves from your game to theirs with its mods, legendary effect and name, and only one of you can take it. |
| What can't be given | Not yet | Keys, notes, holotapes, books, bobbleheads, magazines, quest items, items a mod made while playing, and an item you found lying in the world and picked up before the session (or before your last load). Things you looted, bought or crafted can be given whenever you got them. |
| Giving through a container | Yes | Weapons and armor put in a container (one a player built too) are given to whoever takes them first, with the host's `bContainerGifts` (on by default). A built container scrapped while it holds one leaves it on the ground. Ammo, aid and junk in a container are shared loot anyway. |
| Caps | Yes | Hand them to a friend beside you, or put them in a container for them (caps can't be dropped). |
| Handing a friend something | New, not seen in a game yet | Press E on a friend beside you: a container window with their name opens, and what you put in it is theirs when you close it, with its mods, condition and name. Ammo, aid, junk and caps too. What can't be given stays with you. What their game hasn't taken yet can be taken back on the multiplayer menu's first page. |
| Talking to a friend's stand-in | Not yet | There is nothing to say to them, and you can't look into their inventory. |
| Weapon racks (Contraptions) | Partly | Friends see the weapons on your racks where their game has the same rack, but can't take them. |
| Armor racks (Contraptions) | New, not seen in a game yet | Friends see your armor racks and the armor on them, but only you can put it on or take it off. A rack looks bare to them until your game has had the settlement loaded, and after you leave. |
| Loading an old save after giving | Not yet | Loading a save from before you gave an item a friend has since taken leaves you both with it. |

## Pip-Boy and map

| What | Status | Details |
|---|---|---|
| Discovered locations | Synced | A place one of you discovers is on everyone's map, ready for fast travel (your own `bShareMap`). |
| Friends on the map | Synced | The world map and the local map show friends with their name. You can't fast travel to a friend there (use F7). |
| Compass | Synced | A marker in each friend's color, in the same interior or the same land. An arrow by it says they are above or below you, on the Pip-Boy's maps too. |
| Map mods | Not yet | A mod's own map page that doesn't line up with the game's map shows no friends. |
| Inventory, stats, perks, quests list | Your own | Your Pip-Boy is yours. The quests in it move with the shared quests. |
| Radio | Yes | A station plays the same song and the same DJ line at the same place for everyone who listens to it, with the host's `bSharedRadio` (on by default). Which station you listen to is your own, and so are distress signals and job broadcasts. A station that offers jobs (Radio Freedom) is shared only by players whose jobs are: with `bSyncQuests` or `bSharedRadiants` off, or with the story not shared, it stays your own. The radio on a friend's Pip-Boy is heard from where they stand, unless you already hear that station, and so is an audio holotape they play (heard only: what a tape does to quests happens in its owner's game). Not yet: a subtitle for a DJ line that a friend's game leads. |

## Saves

| What | Status | Details |
|---|---|---|
| Your save | Your own | What happens in a session goes into your save when you save. Friends' stand-ins are never saved. |
| The shared world between sessions | Synced | The host's PC keeps it: dead NPCs stay dead, buildings stand, the map stays filled in. |
| Catching up | Synced | Joining, reconnecting, loading a save or dying catches you up on what happened meanwhile. |
| The host loading an older save | Partly | When the host loads a save from the main menu, or with hosting stopped, and then hosts, they are asked whether the shared world carries on or goes back to how it was at that save. This also holds for the last save, if the shared world moved on after it. No question comes for a save made before the character first hosted, or for a load in the middle of hosting. Then the shared world carries on: something the host killed alone after that save comes back for everyone, and what a friend saw die stays dead. When the shared world goes back while a friend plays on, locks opened since are locked again in their game (a door once they come back to it), and the dead stand up once the host is near. Quests, wrecks and the like can't go back in a running game, so a message asks the friend to load a save from before that point. |
| The host's game crashing | Partly | The session carries on from the last time it was saved to disk; what came after can be lost. |
| The opening (Vault 111) | Your own | A new character plays it alone and joins the shared world on leaving the vault. |

## DLC areas

| What | Status | Details |
|---|---|---|
| Far Harbor, Nuka-World, Automatron | Synced | Their NPCs, loot, doors and traps are shared as in the Commonwealth. The map and compass show friends in the land you're in. Everyone needs the add-on. |
| Their quests | Partly | Their side quests are shared like the base game's. Far Harbor's and Nuka-World's own stories need the host's *More quests*. |
| DiMA's memories | Your own | |
| Nuka-World raider jobs | Partly | The jobs to kill or collar a rival boss or a troublemaker are shared as radiant jobs are, between players the raiders follow. So are the jobs to steal or defend a supply cache, which are not tried in the game yet; a faction the job turns hostile turns on its owner alone. Settlement raids stay each player's own. |
| The add-ons' settlement attacks | Synced | Far Harbor's, Automatron's and Nuka-World's attacks on the host's settlements and outposts are the host's, as other attacks. |
| Automatron's Mechanist lair doors | Synced | A door one player's robot opens is open for everyone, also for a player who comes or joins later. One robot is enough. While you are sealed in for the boss fight, your doors stay shut. |
| The lair's track system doors and elevator | Not yet | They work in each game on their own. |
| Workshop add-ons (Contraptions, Vault-Tec, Wasteland Workshop) | Partly | Their pieces are shared as any settlement piece. Machines, elevators and conveyor belts run in their builder's game and show in the others, but what rides on belts isn't shared, and Contraptions' baseball pitcher isn't either. |
| Mods only one player has | Not yet | What comes from a mod only one of you has (an NPC, an item, a quest, a piece) is left out in the other games. The F1 menu's *Compare mods* page names the mods that differ. |

Something here wrong, or missing? [Report a bug](https://github.com/Jolley71717/F4Multiplayer/issues/new?template=bug_report.yml)
or [propose an idea](https://github.com/Jolley71717/F4Multiplayer/issues/new?template=idea.yml).
