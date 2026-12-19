# What else should be synced: a survey (2026-10-07)

What a player sees of a friend today: position and movement, sneaking, jumping, weapon drawn,
armor and weapons, gunshots (animation and sound), name and health, their face and body shape,
going down and being helped up, where they are on the map, what they said (subtitles) and their
voice. Of the world: NPCs' positions, gear, deaths and health; loot, pickups, doors, locks; side
quests; map discoveries; time and weather.

Candidates, by how often a player would notice the gap in a normal session:

| # | Gap | Noticed when | Effort | Verdict |
|---|---|---|---|---|
| 1 | Melee swings and punches | Any melee fight; the friend just stands there | done (protocol 21): the stand-in performs the engine's attack action | done |
| 2 | Reloading, aiming down sights | Every firefight; the stand-in never reloads or aims | done (protocol 22): "reloadStateEnter" and "sightedStateEnter/Exit" are reported; the stand-in takes "reloadStart" and the engine's ActionSighted/ActionSightedRelease | done |
| 3 | Power armor | A friend in power armor is a settler in a vault suit | done (protocol 25, 2026-10-09; reworked for protocol 27): the status carries the frame's base, and its reference when every game has that frame; the stand-in wears the pieces while the friend is in it, with a hidden frame copy kept under it that stands where they get out (the engine never puts an NPC into a frame it activates), and the hearer hides its own copy of a shared frame while the friend wears theirs | done |
| 4 | Death animations and ragdolls of shared NPCs | Every kill: the copy drops flat instead of flying | done (2026-10-09): the killer's stand-in pushes the corpse (pushactoraway) after the kill, measured 100 units on the other side | done |
| 5 | Companions following the right player | Dogmeat follows nobody in your game | ownership follows the companion faction (verified); a mirror whose owner's copy went far outdoors is now brought over instead of left behind (2026-10-09); following itself is the owner's game's job and could not be driven from the console: to watch in a real session | partly |
| 6 | Emotes (wave, point, sit) | Only if we add keys for them | small | later |
| 7 | Facial expression, head tracking (looking at who talks) | Conversations feel flat | small-medium | later |
| 8 | Workshop building | Any settlement work: a friend's walls are missing | placed, moved and scrapped objects are copied (protocol 22) | partly |
| 9 | Misc/radiant quests | Settlement requests differ per game | shared by their run (protocol 45, src/game/RadiantSync.cpp): every radiant whose targets are the game's own references and locations, with any item it makes made in each game: the Minutemen's settlement requests (MinRecruit00-08, MinRadiantOwned02/03/06/07/10; MinRecruit08's synth boss made at runtime is the owner's), Preston's settlement attacks (MinRadiantOwned01/04_BOS/05/08/09/11: only the host's run is shared, and a friend's game holds its own attack back so the host's attackers are the only ones), the Brotherhood's BoSR01, BosR02, BoSR03, BoSR04 and BoSR05, the Institute's InstR01, InstR02, InstR03NEW, InstR04 and InstR05, the Railroad's RRR01a/b, RRR02a-06 and RRR07-10 (the courser, boss, captive, patrol, squire, scribe, synth and defenders made at runtime are the owner's, shared calm too, their copies forced into a friend's aliases), Diamond City's wanted posters (FFDiamondCityWanted01/04/07, misc quests), and the add-ons' and Fallout4.esm's story-manager requests with only the game's own targets, found by their file and form ID there (DN121, DN151 and Far Harbor's DLC03WorkshopRadiantOwned02 and 04). The friends' games start the same quest with the same settlement or dungeon, forced into its aliases, then take its stages under that run's name, each once, so the reward is paid once in each game; a run of it a friend's game holds with other targets, not yet given to its player, is stopped for it where that changes nothing else (RadiantRules::Replaces: not the Minutemen's, nor what runs once or hides enemies at its offer; a Railroad job stopped on offer is counted off RRQuestsAvailable, RadiantRules::OFFERS); a fill a game can't match leaves that run each player's own (logged). The radiants whose enemies or helpers are made at runtime stay per game: a friend's own settlement attack and the Castle's siege (their attackers come to friends' games as spawn copies), MinRecruit09, RRR11, FFDiamondCity05; so do the random encounters' treasure hunts, tutorials and the other misc entries | partly |
| 10 | Pip-Boy light | Night play: the friend's light is invisible | done (protocol 22): a light follows the stand-in while their light is on | done |
| 11 | Crouch-sneak attack crits, VATS slow-mo for others | Rare; VATS can't be shared sensibly | n/a | no |
| 12 | Grenades and mines | A friend's thrown grenade doesn't exist in your game | done (protocol 25, 2026-10-09): the throw plays on the stand-in, and every explosion the thrower's game sees in the next 8 s is set off at the same spot in the others (a projectile cannot be launched for a stand-in) | done |

| 13 | Fast travel with a friend | Each player can fast travel alone today; the other sees them vanish and reappear. To verify both ways, and consider "travel together" (the friend gets a prompt) | small to verify; medium for travel-together | verify next |
| 14 | Workshop building shared | The big one: a friend's walls, turrets and crops don't exist in your game | first step done (protocol 22): what a player places, moves or scraps is copied into the others' games (plain copies: not scrappable or powerable by them); the rest is planned in docs/WORKSHOP-POWER.md | partly |
| 15 | Buttons, switches, levers | A friend presses the button; your door, elevator or light does nothing (Nexus report on 0.7.0) | done (0.7.2, 2026-10-10): an activator a player uses is reported and the others activate the same reference; since 0.8.6-rc4 their stand-in presses it, not their own player (a sink's drink gave the receiver rads), and with no stand-in there it isn't pressed. Verified both ways at the Vault 81 elevator call buttons before rc4, when our own player pressed it; the stand-in's press isn't verified in a game yet, and an activator whose script answers only the player may not respond to it | done, to verify again |
| 16 | Ghost grenades | The stand-in really threw the grenade the equipment sync gave it: a second grenade near the stand-in | done (0.7.2): projectiles a stand-in shoots within 2 s of a replayed throw are disabled and deleted | done |
| 17 | Terminal-linked locks and doors | A terminal that unlocks a safe or door: the other game keeps it locked | done (0.7.0 code, verified 0.7.2 on 2026-10-10 both ways with the Super-Duper Mart storage terminal and its safe); the watch on a used object now lasts five minutes, since hacking and menus took longer than the old minute | done |

Next up, in order: 1, 2, 10, 13. Then 14 (building), 3 and 12 for fights, 5 for companions.

## Second pass: locked areas, keys and story gates (2026-10-09)

The question: how does a locked mission area work when two people play together: doors that lock and
unlock, keys and keycards, terminals, elevators, scenes that gate a door. What the mod does today, by
case, and where the holes are.

**What exists.** Doors and locks a player *activates* are watched for a while and their open/lock state
is sent to the others (`WorldSync`: "pendingDoors"), so a door you unlock with a key or a bobby pin
opens in your friend's game too. Per player ("everyone takes their own"): keys, paper notes, holotapes,
bobbleheads, magazines, all weapons and armor, vendors and caps, what companions and settlers carry (any living NPC's inventory),
settlement workbench storage, power armor frames. Shared: ammo, chems, food, junk and other loot in
containers and on corpses (`LootScope`, the same rule on both ends). A personal pickup is not removed
from the friend's world, they get their own copy. Side quests share stages
(`QuestSync`): when you move a side quest on, the friend's game is set to the same stage once they have
the quest, and the quest's own script does the unlocking there (a door that opens at stage 30 opens in
both games). The main story and the faction quests are per player unless the host sets
`sStory = shared` (INSTALL.md): with "own", each of you walks the main quest yourself.

| Case | Example | Today | Gap |
|---|---|---|---|
| Door with a key you both can pick up | Kellogg's house (key from Valentine's case is quest-given; the Mayor's key in Diamond City) | key-holder opens it, the open/unlock is sent, friend walks through | none |
| Key given only in dialogue, to one player | Vault 81 (Overseer), Covenant, many settlement houses | only the speaker has the key; the door still opens for the friend when the speaker opens it | the friend cannot re-lock or open it alone; fine for co-op |
| Door unlocked by a terminal in the same room | Fort Hagen, Mass Fusion, National Guard armory, Vault 75 | the terminal's lock state is sent (it was activated) but the *linked door* was never activated, so its unlock is not sent | done (2026-10-09): a used reference's linked refs are watched too |
| Door that opens at a side-quest stage | Museum of Freedom (Preston), Vault 81, Cabot House, Covenant | stage is shared, both scripts unlock it | none once the friend has the quest; before that they are refused by the door until their own stage arrives |
| Door a dungeon quest's stage opens, from a console only the player can use | Vault 114's gear door at Park Street station (DN142's 50, from its console) | the console's script answers only the player (a friend's stand-in pressing it does nothing) and the dungeon quest isn't shared, so the door opened only in the game of whoever pulled the lever (2026-10-19) | done (2026-10-19, to verify in a game): listed stages that only open the way are shared (`ScriptDoors`), set in the friend's game once the door is loaded there, a late joiner's too. Other dungeon stages that open doors also start scenes or move NPCs, and stay each game's: docs/script-doors-survey.md read the whole game and found no other stage that only opens the way; gates a terminal or card reader opens (activators, about 125) are the bigger gap |
| Security gate opened from a terminal, an ID card reader or a button | Wilson Atomatoys HQ, Malden Drainage, The Switchboard, Fort Hagen, Greenetech Genetics (about 80 terminal gates and the gates behind card readers) | the gate is an activator run by the game's two-state script (`Default2StateActivator`), whose open state wasn't shared; the terminal's menu and the reader (player only) ran only in the game of whoever used them, so the friend's gate stayed shut (2026-10-19) | done (2026-10-19, `SharedGates`; verified in two games at Wilson Atomatoys HQ, its mainframe terminal's gate and its card-reader gate, both ways, a friend who arrived after the gate opened finding it open, and each player walking through): a gate that runs that script and no other has its open state shared as a door's, kept in the world state for late joiners, and applied through the script (`SetOpenNoWait`), so the collision goes with the animation. Gates whose script extends it (they set stages, sound klaxons) and Mass Fusion's are left as they were. A lever or button pressed while the friend was away is still not pressed again later in their game: those toggle, with effects of their own; where what they drive is a gate or a door, its state reaches the friend |
| Door gated by a main-story stage, `sStory = own` | Fort Hagen's elevator, Institute relay, Prydwen docking, Mass Fusion's reactor | each player must reach that stage themselves; a friend ahead of you walks through, you are refused | by design; `shared` lifts it. Worth saying plainly in INSTALL.md with these examples |
| Scene that must play before the door opens | Diamond City gate (Piper), Goodneighbor's Hancock scene, Vault 81's intercom | the scene runs in the game of whoever starts it; the stage it sets is shared; the friend's door opens when their stage arrives | a friend standing next to you sees the scene's NPCs act (they are owned by the talker's game); from 0.8.7 they also hear the lines, the recording played as a plain sound at their copy of the speaker (`bSpokenLines`, on; no Say, so nobody is held in dialogue). Before that the console's Say on their copy voiced them from 0.6.3 to 0.8.6-rc2, and only with `bExperimentalVoiceLines` in 0.8.6 (it could leave the player held in dialogue) |
| Elevators (load doors) and interior transitions | any vault, Fort Hagen | load doors are per player; NPC ownership follows whoever is in the cell | none |
| Scripted transport | Vertibird, the Prydwen, the Institute relay, Vault 111's elevator | the rider is teleported by their own game; the friend sees them vanish and reappear elsewhere | a "come with me" for scripted transport is not possible; fast travel to a friend is (party teleport) |
| Timed sequences and traps | reactor countdowns, laser tripwires, turrets | run in each game; damage only from things that exist in yours | none for a 2-player co-op; turrets are world refs so both see them |
| Hand-in quest items | "bring X to Y" quests | the hander-in finishes the stage, the friend's quest advances with the stage; their copy of the item stays in their bag | cosmetic |
| Lockpick and hacking minigames | all | each player's own minigame; the result (lock state) is sent | none |
| Terminal-controlled things that are not doors | turret shutdown, spotlights, Protectron release | the terminal state is sent; what it drives is not | same gap as the linked door |

**Other things a session will meet, not yet covered** (beyond the table above and the first pass):

- Grenades, mines, Molotovs (first pass #12): a friend's throw does not exist in your game. Shared projectile spawn, medium.
- Death animations and ragdolls of shared NPCs (first pass #4).
- Power armor on the stand-in (first pass #3): done 2026-10-09; the stand-in shows the full piece set (verified 2026-10-10 with T-45). A Nexus report of it "displayed incorrectly" is open (needs a screenshot).
- Companions: each follows its owner; the friend's game runs it as a mirror. To verify on video.
- Vertibird signal grenades and the Vertibird itself: the rider is on their own; the friend sees the stand-in ride in the sky, legs still (in their copy of the bird when it is shared, as a fighting one is), instead of walking through the air (1.0); with both aboard the same quest flight each game tries to seat the other in a free seat of its own copy, and stands them beside its player when the game refuses. Riding one bird together is not built.
- Settlement attacks: the random ones on the host's settlements, Fallout4.esm's and the add-ons' (Far Harbor's trappers, Automatron's robots, Nuka-World's Minutemen and Brotherhood on the raider outposts), are the host's, mirrored in friends' games and never resolved there (DESIGN.md, "Settlement attacks"); Preston's "Defend X" jobs and the Castle's defence per game, their attackers seen in friends' games as spawn copies; the other radiants, every faction's, are shared by their run (`bSharedRadiants`).
- Trading with vendors, caps, crafting: per player, by design. A vendor's chest, moves while the barter menu is open, settlement workbench storage and power armor frames are never shared (`LootScope`), so selling to a vendor leaves the friend's vendor with the same caps and stock.
- Sleeping and waiting: the world clock is shared (clock owner), so one player sleeping moves time for both.
- Faction hostility after story choices: with `own` stories, one player can be an Institute ally while the other is at war with it; their NPCs are shared, so the friend's enemies attack you in their cell. Say so in INSTALL.md.
- Addiction, radiation, survival mode needs: per player.
- Pip-Boy radio, holotapes, perks, SPECIAL: per player.

**Order to take them on:** terminal-linked doors and nearby lock changes (small, and it is the one that
strands a friend behind a door), INSTALL.md wording for story gates and factions (small), grenades
(medium), ragdolls (medium).
