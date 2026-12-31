#pragma once

#include "Protocol.h"
#include "game/SavedIds.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <format>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

// Radiant quests: the ones the game hands out again and again, each time picking its own targets (the
// settlement that asks, the place to clear, the person kidnapped) by the aliases' conditions. Each game
// picks its own, so a stage of one player's run means nothing in another's: the "clear the raiders" stage
// of a friend's run at Corvega would finish yours at Tenpines Bluff. So a radiant is shared by its run:
// when one player's game starts one, the friends' games start the same quest with the same fills (the
// same settlement, place and people), and only then do its stages go between them, under that run's name.
// A fill one game can't match (an NPC made at runtime that isn't shared, a reference that isn't there)
// leaves that run each player's own, said in the log, so neither game's quest is broken.
//
// Which radiants are shared (RADIANTS, by file and form ID there: Fallout4.esm's, and Far Harbor's and Nuka-World's that can be): every one whose targets are the game's own
// references and locations (a settlement, a dungeon, its people, bosses and map marker, a container), with items
// the quest makes (a locket, a holotape, a tracker) made in each game for its own player. The Minutemen's
// settlement requests, Preston's requests from settlements the player has (but their attacks), the Brotherhood's,
// the Institute's and the Railroad's jobs, and Diamond City's wanted posters. The jobs whose targets or helpers are
// NPCs the quest makes at runtime (a courser, a patrol, a captive, a synth, an assault's defenders, the Brotherhood's
// squire and scribe, the Minutemen's synth boss and refugees) are shared by their run too, with those actors the run's owner's
// (Entry::spawned): one game's runtime NPCs are in its friends' games already, as copies (Spawns), placed while both
// players stand near them, and a friend's game puts its copies into the quest's aliases in place of the second set its
// own start made. Preston's "defend the settlement" jobs and Far Harbor's two settlement attacks are attacks
// (Entry::attack): shared only from the game that hosts the session, whose attackers are the only ones; a friend's game holds its own attack back. Left alone, each
// player's own: a vertibird flown by a scene. The Castle's siege is the session host's, as the settlement attacks are
// (common/AttackBook.h, SIEGES: src/game/SettlementAttacks.cpp), not a run shared here. Those stay unshared even
// when the story is (before, a friend's stage started them here with this game's own targets). Kept free of the game
// so it can be tested; RadiantSync reads the quests.
namespace RadiantRules
{
	enum class Share : std::uint8_t
	{
		kNotRadiant,  // not one of the game's radiants: QuestFilter decides
		kShared,      // shared by its run, with the same fills
		kLeftAlone,   // a radiant each player keeps for themselves
	};

	struct Entry
	{
		std::uint8_t     file;    // StageRules::File: 0 Fallout4.esm, 1 DLCCoast.esm, 2 DLCRobot.esm, 3 DLCNukaWorld.esm
		std::uint32_t    quest;   // its form ID in that file (no load index: an add-on's is the player's load order's)
		std::string_view editorId;
		Share            share;
		// A run of it here that this player hasn't been given (no objective shown) may be stopped for a friend's with
		// other targets: the faction's own scripts start these whenever they can (the Institute's when the player joins,
		// the Railroad's at HQ, the Brotherhood's as their giver speaks), so a friend's game nearly always holds one of
		// its own. Only where stopping it before it is given changes nothing else: nothing counted, enabled or hidden
		// by its start, no stage run as it stops, and a quest that can run again (not "run once").
		bool replace = false;
		// Its actors are made at runtime (aliases its start creates: a courser, a patrol, a captive), so no game has the
		// other's. The run's owner's stand in every game: its fills name them by their spawn ids once they are shared, sent
		// again as that changes, and a friend's game forces its copies of them into those aliases as they are placed
		// (ReferenceAlias.ForceRefTo), removing its own of the quest as they come (RadiantSync, Spawns: as a followed
		// encounter's, EncounterRunBook.h). Its stages go by the run as any shared radiant's.
		bool spawned = false;
		// A settlement attack Preston hands out ("defend the settlement": WorkshopAttackScript): the attack is the host's.
		// Only the game that hosts the session shares its run (Begins); a friend's own run of it stays the friend's, as
		// before. In a friend's game that shares the host's run, its own attack never starts (HoldsAttack): its attackers
		// stay disabled where its start made them, and the host's, copies there (Spawns), are the attack.
		bool attack = false;
		// Started by the story manager at a death (its KILL event: the victim, the killer and the place in its aliases),
		// shown to no one first: a run of it is shared as soon as it runs (Handed), not once an objective shows. The run's
		// victim is its needed reference alias filled from the event (Victims): a friend's game starts the run only once
		// that NPC is dead there or the session has told it so (KillJoins), never for one alive in its world. The killer,
		// a player in the owner's game, is this game's player in a friend's (a player in a fill stands for the player:
		// Protocol::PLAYER_REF_ID), so the quest's own script reads "killed by the player" in every game alike.
		bool kill = false;
		// Its actors are placed by its script (PlaceActorAtMe at its markers) and forced into aliases that make nothing
		// themselves (Nuka-World's cache jobs: DLC04_RQ_QuestScript.SpawnAliasesIfNeeded), not made by an alias that creates
		// its reference. An actor made at runtime that one of its aliases holds counts as the quest's own all the same
		// (Spawns: shared calm as a spawned radiant's once the job is given, removed in a friend's game that follows the
		// owner's run, and removed with a run this mod stops). Only with spawned.
		bool placed = false;
		// A quest mod's job, by the host's plan (docs/MOD-QUEST-SHARING.md): in no list here, so file names none. Shared as soon as
		// it runs, since nothing is known of when its player is given it. Its fills are only those the plan names
		// (PluginPicks), all of which a friend's game must take (PlannedFill), and a player in one is each game's own.
		bool planned = false;
	};
	inline constexpr std::uint8_t NO_FILE = 0xFF;  // a planned job's Entry::file

	// The radiants by file and form ID (tools/questscan.cs reads them; their aliases were read the same way). Fallout4.esm's first.
	inline constexpr std::array RADIANTS{
		// The Minutemen's "a settlement needs our help": the settlement (its workshop), the place nearest it and
		// who lives there. Its 400 gives the reward (MinRecruitQuestScript.FinishQuest: MinRadiantReward to the
		// player, the settlement the player's), set once in each game.
		Entry{ 0, 0x11B36E, "MinRecruit00", Share::kShared },  // raiders (Oberland Station, Tenpines Bluff or another)
		Entry{ 0, 0x098136, "MinRecruit01", Share::kShared },  // raider troubles
		Entry{ 0, 0x099848, "MinRecruit02", Share::kShared },  // kidnapping (its 90, paying the ransom, is never set from a friend: StageRules)
		Entry{ 0, 0x157CA5, "MinRecruit04", Share::kShared },  // clear a place
		Entry{ 0, 0x186642, "MinRecruit07", Share::kShared },  // ghoul problem
		Entry{ 0, 0x106F05, "MinRecruit03", Share::kShared },  // Abernathy Farm's locket: the satellite station's container (the locket made in each game's)
		Entry{ 0, 0x15F03F, "MinRecruit05", Share::kShared },  // a hostile settlement to take, and its bosses
		Entry{ 0, 0x15F040, "MinRecruit06", Share::kShared },
		// A synth boss made at runtime at its dungeon's boss (its 200 the boss dead, its 400 the reward): the owner's
		// stands in every game, as the Brotherhood's squire does (Entry::spawned).
		Entry{ 0, 0x157577, "MinRecruit08", Share::kShared, false, true },
		// Refugees made at runtime (a collection its start creates, two to five of them enabled at random, the rest
		// deleted, and their spokesman), who are to settle the hostile settlement the player clears, becoming its settlers
		// at its 400 (WorkshopParent's AddActorToWorkshopPUBLIC on each living one of its own collection; the settlement
		// the player's: SetOwnedByPlayer). The owner's stand in every game (Entry::spawned): the spokesman's alias is forced
		// onto the friend's copy, and the friend's own refugees are removed as the owner's come, so a friend's 400 adds
		// none of its own (the collection can't be forced: the owner's are the owner's settlers, the copies a friend sees).
		// Its 400 is set once in each game, the reward each player's own. Started by Preston's story event, as the synth
		// boss's: never started again here (NOT_RESTARTED).
		Entry{ 0, 0x164167, "MinRecruit09", Share::kShared, false, true },
		// Preston's requests from the player's own settlements.
		Entry{ 0, 0x03DF95, "MinRadiantOwned02", Share::kShared },               // raiders
		Entry{ 0, 0x03E0C1, "MinRadiantOwned03ChangeLocOnly", Share::kShared },  // kidnapping
		Entry{ 0, 0x161D1D, "MinRadiantOwned06ChangeLocOnly", Share::kShared },  // building up a settlement (built in every game)
		Entry{ 0, 0x162F44, "MinRadiantOwned07ChangeLocOnly", Share::kShared },  // a settlement's generator, a dungeon's part for it
		Entry{ 0, 0x109D73, "MinRadiantOwned10ChangeLocOnly", Share::kShared },  // a synth among the settlers (one recruited at runtime: each player's own)
		// Preston's "defend the settlement" (Entry::attack): the settlement from the event, its attackers made at runtime
		// at its attack marker (a collection, disabled until WorkshopAttackScript.StartAttack enables them at its 130). One
		// game's attackers are in its friends' games already, as the copies of any NPC made at runtime (Spawns); a friend's
		// game starting the same attack would send a second wave of its own. So only the host's run is shared, and a
		// friend's game that shares it never starts its own attack (its 130, and its 300, which rolls the attack's damage
		// when the settlement isn't loaded, never taken: UNTAKEN; the attack's clock held: ATTACK_*). The attack's end and
		// the player's arrival that starts its clock are the host's to report (OWNER_STAGES). These aren't the random
		// attacks the session's host books for everyone (WorkshopRaiderAttack and the others): those aren't radiants here.
		Entry{ 0, 0x0A1412, "MinRadiantOwned01", Share::kShared, false, false, true },  // raiders
		Entry{ 0, 0x05E51F, "MinRadiantOwned09ChangeLocOnly", Share::kShared, false, false, true },
		Entry{ 0, 0x160409, "MinRadiantOwned05", Share::kShared, false, false, true },  // super mutants
		Entry{ 0, 0x186A08, "MinRadiantOwned08", Share::kShared, false, false, true },  // gunners
		Entry{ 0, 0x0E477F, "MinRadiantOwned04_BOS", Share::kShared, false, false, true },
		Entry{ 0, 0x1533A9, "MinRadiantOwned11", Share::kShared, false, false, true },  // synths (WorkshopSynthAttackScript)
		// Far Harbor's two settlement attacks (DLC03:WorkshopRadiantOwnedDefendScript, which extends MinRecruitQuestScript,
		// with a WorkshopAttackScript of theirs): the same stages, clock and Workshop alias as Preston's, so the same rule.
		// 01's attackers keep coming on a timer from its 130 to its 200 (DLC03:WorkshopTimedAttackScript): only where the
		// attack started, the host's game. 03 then has the player follow the settlement's spokesman to the trappers'
		// dungeon (405-450): the spokesman made a teammate (415) is the owner's escort, its scene (418) the owner's too.
		Entry{ 1, 0x00EB4C, "DLC03WorkshopRadiantOwned01", Share::kShared, false, false, true },  // fog condensers broken, then an attack
		Entry{ 1, 0x039953, "DLC03WorkshopRadiantOwned03", Share::kShared, false, false, true },  // trappers, then their dungeon
		// The Castle's siege: scripted waves from a holding cell (its _Attackers quest fills each wave), vertibirds and
		// Preston's lines, started by its starter at a story event. Not shared by its run: the session's host decides it
		// as the settlement attacks (common/AttackBook.h, SIEGES): a friend's game holds its own fight back while the
		// host's is on and sets its own end stage when the host's is won. Its starter and its waves' helper run in each
		// game for its own run; the waves are the host's runtime actors, copies in a friend's game.
		Entry{ 0, 0x0BDB04, "MinDefendCastle", Share::kLeftAlone },
		Entry{ 0, 0x176328, "MinDefendCastleRadiantStarter", Share::kLeftAlone },
		Entry{ 0, 0x22FD6E, "MinDefendCastle_Attackers", Share::kLeftAlone },
		// The Brotherhood's. Their giver's line sets their 10 (it starts them), the player taking the job their 20, and
		// the reward is their 50: an item, and BoS200's stage for the job done (shared with the story too, set once). The
		// 0 is the developers' shortcut (it makes the player a member and moves them to the giver): never taken (UNTAKEN).
		// The squire's and the scribe's jobs (Entry::spawned) make the one who walks with the player at the airport as the
		// job is taken (their 20 and 30 enable them, their 25 and 40 make them follow: FollowerFollow, no teammate): the
		// owner's walks with the owner in every game (a copy is a puppet, its packages idle), and the alias of a friend's
		// game is forced onto its copy; the friend's own is removed as it loads. They go home (their 45 and 65 disable
		// them) as the owner reaches the Prydwen, not a friend: OWNER_STAGES. A dungeon's clearing (BoSR03's 30, from the
		// location's event in each game) and the turn-ins are the stages any shared job has. Learning Curve left hollow (the
		// scribe gone with its owner) is stopped and left to Quinlan, who offers it only while it isn't running
		// (NOT_RESTARTED); Leading by Example is started again as the Railroad's are, and Kells offers it at its 5.
		Entry{ 0, 0x064EC7, "BoSR01", Share::kShared, true },  // Cleansing the Commonwealth: a dungeon by the player's level, its bosses
		Entry{ 0, 0x0C30DC, "BosR02", Share::kShared, true },  // Quartermastery: a dungeon, the tech in its boss's container (made in each game)
		Entry{ 0, 0x09A687, "BoSR01PostHello", Share::kLeftAlone },  // dialogue only
		Entry{ 0, 0x0C8675, "BoSR03", Share::kShared, true, true },  // Leading by Example: a dungeon by the player's level; the squire made at the airport walks with the owner
		Entry{ 0, 0x0CF3E2, "BoSR04", Share::kShared, true, true },  // Learning Curve: a dungeon by the player's level; the scribe made at the airport walks with the owner, the data read by the owner's
		Entry{ 0, 0x0CF3E3, "BoSR04_AO_Scribe", Share::kLeftAlone },  // the story event of the scribe reading the data (its 10 and 20 only set Learning Curve's 50 and 60, which go by that run); it fires where the scribe's AI runs, the owner's game
		Entry{ 0, 0x0D1EB2, "BoSR05", Share::kShared, true },  // Feeding the Troops: a settlement (its happiness changed in every game)
		// The Institute's: all five start when the player joins (Inst301) and wait at their 5 or 10 until their giver hands
		// one out (its 100); each pays at its turn-in (10 or 20, and 1000). Appropriation and Reclamation (Entry::spawned)
		// make their actors at the start: the assault's defenders at its site's markers (enabled from its 10, so they stand
		// at the site, as its enemies, from the moment the player joins; its 200 starts the assault, acting on its link
		// aliases); the synth at its dungeon's marker, disabled and restrained until the job is taken (its 100). The owner's
		// stand in every game once the job is given (Spawns::OwnedRadiantOf shares them from its take, not its offer), the
		// item each makes (the tech, the recall code) is each game's own, as Hypothesis's data is. No objective of
		// Appropriation points at a defender (its 100 at the site and the item, its 200 at the giver), so it is never hollow:
		// a friend left without the owner finds the site empty, but the item is in its container in each game (the 150 puts
		// it there) and the job goes on by it.
		Entry{ 0, 0x0F7933, "InstR01", Share::kShared, true },  // Pest Control: a dungeon and its bosses
		Entry{ 0, 0x0EB268, "InstR02", Share::kShared, true },  // Hypothesis: a dungeon, its boss, the data on it (made in each game)
		Entry{ 0, 0x0F0D8C, "InstR05", Share::kShared, true },  // Political Leanings: the same NPC and marker in every game
		Entry{ 0, 0x0E8D19, "InstR01_OLD", Share::kLeftAlone },  // not used by the game
		Entry{ 0, 0x0EC1E9, "InstR03_OLD", Share::kLeftAlone },
		Entry{ 0, 0x0EDCEF, "InstR03NEW", Share::kShared, true, true },  // Appropriation: an assault at a site picked by conditions, its defenders made at the site's markers; the item made in each game
		Entry{ 0, 0x0EDE28, "InstR04", Share::kShared, true, true },     // Reclamation: a dungeon, the synth to bring back made at its marker (talked to by the owner); the recall code made in each game
		// The Railroad's. Their HQ and each other's stages start them whenever they can (Butcher's Bill's 100 offers Mercer
		// Safehouse, whose 300 offers Jackpot and Concierge), and most count the job as on offer (RRQuestsAvailable, counted
		// off as the job is taken): one stopped for a friend's run before it was taken is counted off as it stops (OFFERS).
		// Butcher's Bill and its second part run once, and Randolph Safehouse's offer hides the place's enemies until it is
		// taken: those are never stopped (a game holding its own run of one keeps it).
		Entry{ 0, 0x0B1F1D, "RRR01a", Share::kShared },        // Butcher's Bill: a dead drop by its conditions
		Entry{ 0, 0x0B1F1C, "RRR01b", Share::kShared },        // Butcher's Bill 2: a place; the dead captive and what is on them made in each game
		Entry{ 0, 0x0B3E82, "RRR02a", Share::kShared, true },  // Concierge: a place, its people (nothing counted at its start)
		Entry{ 0, 0x0B926B, "RRR03", Share::kShared, true },   // Jackpot: a place and its door; the tracker made in each game
		Entry{ 0, 0x0B26C2, "RRR04", Share::kShared, true },   // Mercer Safehouse: a settlement to build up (built in every game)
		Entry{ 0, 0x0B926A, "RRR05", Share::kShared, true },   // Weathervane: a high point; the MILA made in each game; offered again when done
		Entry{ 0, 0x1845F7, "RRR06", Share::kShared },         // Randolph Safehouse: a dead drop and a place, its bosses
		// PAM's, Desdemona's and Carrington's jobs whose actors are made at runtime (Entry::spawned): the place is picked by
		// conditions and forced as any; the actors made there are the owner's, their copies forced into a friend's aliases.
		// All four are offered at their 50 (counted) and taken at their 100 (To the Mattresses at its 75), so one stopped on
		// offer is counted off (OFFERS).
		Entry{ 0, 0x186C79, "RRR07", Share::kShared, true, true },  // Variable Removal: a courser made at the place
		Entry{ 0, 0x13A33D, "RRR08", Share::kShared, true, true },  // To the Mattresses: the gang's boss made at the place (which one, each game's RRR08DisplayNumber)
		Entry{ 0, 0x145F1A, "RRR09", Share::kShared, true, true },  // Lost Soul: the captive made at the place (its care package made in each game)
		Entry{ 0, 0x14A34A, "RRR10", Share::kShared, true, true },  // A Clean Equation: the patrol made at its start (its collection filled from them)
		Entry{ 0, 0x150577, "RRR11", Share::kLeftAlone },           // High Ground: a vertibird and its crew made at runtime, flown by a scene (QuestActors pairs no vertibird either)
		// Diamond City's wanted posters (misc quests): a dungeon and its bosses, the poster's note made in each game. All
		// three start with the game and run once, so a game whose own poster names another dungeon keeps its own.
		Entry{ 0, 0x14182C, "FFDiamondCityWanted01", Share::kShared },
		Entry{ 0, 0x18127D, "FFDiamondCityWanted04", Share::kShared },
		Entry{ 0, 0x181280, "FFDiamondCityWanted07", Share::kShared },
		// Fly Fishing (misc, runs once; Diamond City's giver hands it out by a line of dialogue): its Dungeon by conditions,
		// the bloatfly made at the dungeon's edge marker as it starts, and the gland made in the bloatfly, which its 15 (the
		// bloatfly dying) enables and adds to it. Shared by its run with the owner's bloatfly standing in every game
		// (Entry::spawned: the friend's own is removed as the owner's copy comes), so both players hunt the one bloatfly at
		// the one dungeon; the gland is each game's own, put in that game's copy by its own 15. Its 100 (the gland handed
		// in) is a plain stage set once in each game, as the wanted posters' payment is: each game's script pays its own
		// player the reward once and takes that player's gland, if they hold one (the player who handed it in has none
		// left; a friend who looted their own loses that one). A friend's own run with another dungeon is kept (replace
		// stays false: it runs once, so a stopped run of it could never be offered again), and it is never started again
		// here (NOT_RESTARTED): only the giver's line starts it.
		Entry{ 0, 0x02C59B, "FFDiamondCity05", Share::kShared, false, true },  // a bloatfly made at the dungeon, its gland made in it
		// Diamond City Blues' (MS13) deaths (misc, run once, Entry::kill): MS13KillActorNode starts one when Henry Cooke,
		// Nelson Latimer or Paul Pembroke dies, by anyone's hand, once MS13 has reached them: the victim (needed), the
		// killer and the place (both optional) from the KILL event, the rest unique actors. Each quest's Startup reads the
		// killer (the player, an enemy of theirs, or Paul) and MS13's stages to set how the death is looked into (Colette's,
		// Malcolm's, Darcy's), and its later stages pay a reward (each game's own, once) or take caps (StageRules kPays).
		// Before, no friend's game could start the owner's: the victim comes only from the event, which a friend's game
		// never has (its copy dies by the session's word, or not at all while unloaded). Now the owner's run is shared with
		// its fills, the victim forced into the friend's alias and the killer read as the friend's own player.
		Entry{ 0, 0x08C106, "MS13CookeDies", Share::kShared, false, false, false, true },   // Colette looks into Cooke's death
		Entry{ 0, 0x082579, "MS13NelsonDies", Share::kShared, false, false, false, true },  // Malcolm looks into Nelson's death; his men may come after the player
		Entry{ 0, 0x08806F, "MS13PaulDies", Share::kShared, false, false, false, true },    // Darcy mourns Paul; Marowski's photo
		// The add-ons' radiants and the story manager's side quests that were each player's own (QuestFilter::PER_GAME,
		// which said these four could be shared by their run): every alias is filled by its conditions, from the start's
		// event or is the game's own reference, and what the quest makes at runtime (the settlement's two created
		// aliases) is each game's own, left as kDerived. Each is handed out by a conversation or an event in one game, so a
		// friend's own run of it with other targets is not stopped (replace stays false). Left in PER_GAME, as not shared by
		// a run: Nuka-World's four raids (DLC04RaidCoerce among them: their 20 takes the settlement from the player;
		// tools/questscan.ps1 -Safe reports a shared radiant's stage that does). Nuka-World's gang jobs, on a boss or a
		// troublemaker and on a cache, are below (RAIDER_JOBS).
		Entry{ 0, 0x026340, "DN121", Share::kShared },                        // Saugus Ironworks: the settlement from the event; 2 aliases made at runtime
		Entry{ 0, 0x0482CD, "DN151", Share::kShared },                        // Weston Water Treatment: the settlement from the event (its 500 places something at runtime)
		Entry{ 1, 0x00EB51, "DLC03WorkshopRadiantOwned02", Share::kShared },  // Far Harbor: a settlement's request
		Entry{ 1, 0x040A86, "DLC03WorkshopRadiantOwned04", Share::kShared },
		// Automatron's Rogue Robot jobs (DLC01:DLC01RadiantQuestScript, which extends REScript): the giver's story event (Ada
		// or the Mechanist hands them out: DLC01MQ03's StartRadiantQuest) rolls one of them, its trigger box (TRIGGER) and
		// markers by conditions from the player given it, and
		// its start makes the robot, its victims or its gang (Entry::spawned): the owner's stand in every game, the
		// friend's own removed as they come, and the Enemies, Raiders and RaiderBots collections (which can't be forced)
		// go the same way. Their 200 counts the job towards Headhunting in each game (TRIGGERED, below: one run per
		// trigger, so no game counts two). Never started again here: only the giver's event starts them
		// (NOT_RESTARTED). The fifth assault, the Brotherhood's, also makes a vertibird, its pilot and gunner and two more
		// soldiers at a start marker by conditions (VertibirdStartLocation, 78), all disabled; its 30 (the player near the
		// box) enables the vertibird and starts DLC01MQPostQuestRadiantAssault05VertibirdScene, which sets its 15 (the
		// passengers enabled) and 16 as it flies them in; its 40 (the robots dead) sends the bird home
		// (REVertibirdLandAirport). Unlike High Ground's (RRR11, left alone) no player ever sits in it, so it is one more
		// actor the start makes: the owner's bird and crew stand in every game as its soldiers do (Entry::spawned). A
		// friend's own, made by its start of the run, is removed as any actor of a followed run is once it loads
		// (Spawns' FollowedRadiantOf: one its own scene flies in, after its 30 there, too), and a friend's game's copy of
		// the owner's is a puppet whose AI is off, so no scene there flies the owner's bird. Its 15 and 16 are the owner's
		// flight's (OWNER_STAGES, UNTAKEN): never set by the owner's in a friend's game, where they would enable only that
		// game's own passengers at the start marker, nor reported from it. Read in DLCRobot.esm and its fragment
		// (QF_DLC01MQPostQuestRadiantAs_0100AF51) for 1.11.240.
		Entry{ 2, 0x003E8A, "DLC01MQPostQuestRadiantAssault01", Share::kShared, false, true },      // a robot and the five settlers it attacks
		Entry{ 2, 0x003E8F, "DLC01MQPostQuestRadiantScene01", Share::kShared, false, true },        // a robot and its enemies
		Entry{ 2, 0x003E90, "DLC01MQPostQuestRadiantTravel01", Share::kShared, false, true },       // a travelling robot
		Entry{ 2, 0x008508, "DLC01MQPostQuestRadiantTravel02", Share::kShared, false, true },       // a robot, raiders and raider bots
		Entry{ 2, 0x00AF4C, "DLC01MQPostQuestRadiantAssault04_Inst", Share::kShared, false, true },  // robots and the Institute's synths
		Entry{ 2, 0x00AF4D, "DLC01MQPostQuestRadiantAssault02", Share::kShared, false, true },      // three robots and five settlers
		Entry{ 2, 0x00AF50, "DLC01MQPostQuestRadiantAssault03_Min", Share::kShared, false, true },  // robots and the Minutemen
		Entry{ 2, 0x00AF51, "DLC01MQPostQuestRadiantAssault05_BOS", Share::kShared, false, true },  // robots and the Brotherhood, flown in by vertibird
		Entry{ 2, 0x00D5FC, "DLC01MQPostQuestRadiantScene02", Share::kShared, false, true },        // a robot and its enemies by a dungeon
		// Nuka-World's gang jobs on one person (DLC04:DLC04_RQ_QuestScript; a raider's, RAIDER_JOBS): DLC04_RQ_Manager sends
		// DLC04_RQ_Start with the giver (Mags, Nisha or Mason) as a giver comes near, and the story manager rolls one job;
		// its 0 fills the rest (the reason and the target's faction are each game's, for its lines only). The job waits
		// for the player at the giver, untaken, until its 10 (taken: objective 10 shown; the 9, turned down, stops it and the
		// giver rolls another), so a friend's own untaken one is stopped for the owner's (replace: its OnQuestShutdown frees
		// the giver's slot, nothing else). The rival boss is the boss placed at a place picked by conditions, the same in
		// every game; the troublemaker is made at runtime at a marker there (Entry::spawned: the owner's stands in every
		// game), its sex rolled in each game. Its 100 (the target dead or collared, by either player: the friend's game
		// lets its player collar its copy too, its OnQuestInit allows it) sets the giver's affinity stages in each game; its
		// 150 pays the reward in each game (RewardPlayer, a levelled list), the chooser's outcome for both. Never started
		// again here (NOT_RESTARTED): the giver is filled from the event, and the giver rolls a new one as it comes near.
		Entry{ 3, 0x017F46, "DLC04_RQ_KillRivalBoss", Share::kShared, true },             // a place's boss to kill
		Entry{ 3, 0x0322DA, "DLC04_RQ_KillTroubleMaker", Share::kShared, true, true },    // a troublemaker made at a place, to kill
		Entry{ 3, 0x032A66, "DLC04_RQ_CollarTroubleMaker", Share::kShared, true, true },  // a troublemaker made at a place, to collar
		Entry{ 3, 0x04BD3C, "DLC04_RQ_CollarRivalBoss", Share::kShared, true },           // a place's boss to collar
		// Nuka-World's gang jobs on a cache (the same script and givers, RAIDER_JOBS): its 0 picks a random encounter's
		// trigger by conditions (TRIGGER, with the cache's container and markers linked near it) and places the cache's
		// attackers and defenders at its markers by script (DLC04_RQ_QuestScript.SpawnAliasesIfNeeded: PlaceActorAtMe,
		// forced into aliases that make nothing: Entry::placed), the friendly side the giver's gang, the enemy side a faction
		// association rolled in each game (EnemyCrimeFaction: the crime faction of one of the enemies placed). Its 10 (the
		// job taken) turns the trigger off (RETriggerScript.QuestStarted) and puts the cache's item in the container; its 11
		// (the assault begun) turns EnemyCrimeFaction on the player (MakeEnemyCrimeFactionAngry); its 150 pays the reward
		// (RewardPlayer) in each game, the chooser's outcome for both; its 255 deletes what it placed, resets the container
		// and arms the trigger again (ReArmTrigger). Shared as the spawned radiants are, with the owner's actors standing in
		// every game, and as a trigger family (CACHE_JOBS: one run per trigger, 255 before any stop of ours). The owner's
		// EnemyCrimeFaction goes with the run (Protocol::RadiantStart::enemyFaction) and is written into a friend's script
		// before its 11 is set there (FACTION_*), so its 11 turns the same faction on its player. A friend's own untaken job
		// at its giver is replaced (stopped through its 255, so what its 0 placed goes too). Never started again here.
		Entry{ 3, 0x01B170, "DLC04_RQ_StealCache", Share::kShared, true, true, false, false, true },   // a cache to take from its defenders
		Entry{ 3, 0x02191C, "DLC04_RQ_DefendCache", Share::kShared, true, true, false, false, true },  // a cache to hold against its attackers
	};

	// The radiant filed under a quest's file and its form ID there (no load index).
	inline const Entry* Find(std::uint8_t a_file, std::uint32_t a_quest)
	{
		const auto it = std::ranges::find_if(RADIANTS, [&](const Entry& a_entry) { return a_entry.file == a_file && a_entry.quest == a_quest; });
		return it != RADIANTS.end() ? &*it : nullptr;
	}

	inline Share ShareOf(std::uint8_t a_file, std::uint32_t a_quest)
	{
		const auto entry = Find(a_file, a_quest);
		return entry ? entry->share : Share::kNotRadiant;
	}

	inline bool IsRadiant(std::uint8_t a_file, std::uint32_t a_quest)
	{
		return ShareOf(a_file, a_quest) != Share::kNotRadiant;
	}


	// Whether some radiant has this form ID in some file: a cheap test before the quest's file is looked up.
	inline bool MayBeRadiant(std::uint32_t a_quest)
	{
		return std::ranges::any_of(RADIANTS, [&](const Entry& a_entry) { return a_entry.quest == a_quest; });
	}

	// OfferOf, LeavesCounted and Replaces(std::uint32_t, ...) below are keyed by a quest's runtime form ID, as RadiantSync
	// holds it. All their rows are Fallout4.esm's, whose load index is 00 in every load order (it is the master), so there
	// the runtime ID is the local one; an add-on's quest has a runtime ID above 0x00FFFFFF and matches none of them.
	// RadiantSync calls Replaces by the radiant's row (Replaces(const Entry&, ...)), which holds for every file. Takes and Reports
	// name the quest by its file and its form ID there (their rows hold Far Harbor's attacks too).

	// Stages of a shared radiant never taken from a friend: the developers' shortcuts, which a player never reaches
	// (BoSR01's, BosR02's, BoSR03's, BoSR04's and BoSR05's 0 make the player a member of the Brotherhood, set its
	// story's stages, BoSR03's and BoSR04's the main quest's too (MQ206's 1200 and 2000), and move them to their giver;
	// InstR03NEW's 0 puts the player in the Institute's faction and its marker on their map). Their startup stage is
	// another (BoSR03's 5, InstR03NEW's 10; BoSR04 has none, Quinlan's line sets its 10), so the 0 is set only from the
	// console or by a mod, and then only in its own game. StageRules lists the Brotherhood's as moving the player.
	// InstR04's 0 only sets its 5, as InstR01's, InstR02's and InstR05's do: taken.
	// Preston's attacks' 130 and 300 (Entry::attack): their 130 starts the attack (WorkshopAttackScript.StartAttack
	// enables this game's own attackers, or kills them all where its start had no story event to size the attack); their
	// 300 resolves it, rolling the settlement's damage (CheckResolveAttack) unless the attackers are dead here or the
	// settlement is loaded. A friend's game has the host's attack instead: the end of it comes as the host's 200 (the
	// attackers dead), 310 (failed) or 400 (the reward). Far Harbor's two (DLC03WorkshopRadiantOwned01 and 03) are the same
	// script family (DLC03:WorkshopRadiantOwnedDefendScript extends MinRecruitQuestScript, and a WorkshopAttackScript of
	// theirs, DLC03:WorkshopTimedAttackScript for 01, starts the attack): their 130 and 300 too. 03 then sends the player
	// to the trappers' dungeon with the settlement's spokesman: its 415 makes the spokesman the player's teammate
	// (SetPlayerTeammate: the escort) and its 418 starts the spokesman's scene at the dungeon, each game's own, as the
	// Brotherhood's escorts are their owner's alone. Automatron's Brotherhood assault's 15 and 16 are set by its vertibird's
	// scene as the owner's bird flies in (15 enables its pilot, gunner and the two soldiers it carries, TryToEnable on
	// their aliases): in a friend's game following the run those aliases hold its own, or the owner's copies, and its own
	// passengers enabled by the owner's flight would stand at the start marker as a second crew. Rows by file and form ID
	// there (file 0, Fallout4.esm, unless named: an add-on's runtime form ID carries its load index, so RadiantSync looks
	// its rows up by file).
	struct Untaken
	{
		std::uint32_t quest;
		std::uint16_t stage;
		std::uint8_t  file = 0;  // StageRules::File, as Entry::file
	};
	inline constexpr std::array UNTAKEN{
		Untaken{ 0x00064EC7, 0 },  // BoSR01
		Untaken{ 0x000C30DC, 0 },  // BosR02
		Untaken{ 0x000C8675, 0 },  // BoSR03
		Untaken{ 0x000CF3E2, 0 },  // BoSR04
		Untaken{ 0x000D1EB2, 0 },  // BoSR05
		Untaken{ 0x000EDCEF, 0 },  // InstR03NEW
		Untaken{ 0x000A1412, 130 },  // MinRadiantOwned01
		Untaken{ 0x000A1412, 300 },
		Untaken{ 0x0005E51F, 130 },  // MinRadiantOwned09ChangeLocOnly
		Untaken{ 0x0005E51F, 300 },
		Untaken{ 0x00160409, 130 },  // MinRadiantOwned05
		Untaken{ 0x00160409, 300 },
		Untaken{ 0x00186A08, 130 },  // MinRadiantOwned08
		Untaken{ 0x00186A08, 300 },
		Untaken{ 0x000E477F, 130 },  // MinRadiantOwned04_BOS
		Untaken{ 0x000E477F, 300 },
		Untaken{ 0x001533A9, 130 },  // MinRadiantOwned11
		Untaken{ 0x001533A9, 300 },
		Untaken{ 0x00EB4C, 130, 1 },  // DLC03WorkshopRadiantOwned01 (Far Harbor)
		Untaken{ 0x00EB4C, 300, 1 },
		Untaken{ 0x039953, 130, 1 },  // DLC03WorkshopRadiantOwned03 (Far Harbor)
		Untaken{ 0x039953, 300, 1 },
		Untaken{ 0x039953, 415, 1 },  // the spokesman made the player's teammate: the owner's escort
		Untaken{ 0x039953, 418, 1 },  // the spokesman's scene at the trappers' dungeon
		Untaken{ 0x00AF51, 15, 2 },   // DLC01MQPostQuestRadiantAssault05_BOS: the passengers enabled by the owner's flight
		Untaken{ 0x00AF51, 16, 2 },   // the owner's flight's next phase
	};

	// Whether a friend's stage of a shared radiant is set here, by the quest's file and its form ID there.
	inline bool Takes(std::uint8_t a_file, std::uint32_t a_quest, std::uint16_t a_stage)
	{
		return std::ranges::none_of(UNTAKEN, [&](const Untaken& a_untaken) { return a_untaken.file == a_file && a_untaken.quest == a_quest && a_untaken.stage == a_stage; });
	}

	// The same for a Fallout4.esm quest (its runtime form ID is its form ID there).
	inline bool Takes(std::uint32_t a_quest, std::uint16_t a_stage)
	{
		return Takes(0, a_quest, a_stage);
	}

	// Stages of a shared radiant with actors made at runtime (Entry::spawned) that only the run's owner reports: a
	// friend's game sets its own as its player does what sets it, and takes the owner's, but never passes its own on.
	// The Brotherhood's escorts go home (BoSR03's 45 and BoSR04's 65 disable the squire and the scribe) when the player
	// who walks with them, the owner, is back on the Prydwen: a friend home first would send the owner's escort away
	// mid-job. This protects only the owner's game: the friend's own 45 or 65 (set as the friend enters the Prydwen after
	// the dungeon, by BoSR03PlayerScript and BoSR04PlayerScript) disables what the friend's alias holds, its copy of
	// the owner's escort, so the friend stops seeing the escort from then on until the owner's own 45 or 65 comes. And
	// the turn-ins (BoSR03's 50, BoSR04's 70) go by the run as any stage: a friend who turns the job in first completes
	// and stops the owner's too, and the owner's escort, a temporary reference the quest made, goes with it mid-walk.
	// Either player's turn-in ends the job.
	// Preston's attacks (Entry::attack, their run always the host's): the player's arrival (70, MinRadiantOwned01Script's
	// CheckLocation, which starts the attack's clock), the attackers dead (200), the settlers dead (290) and the attack
	// failed (310: the settlers dead, or the settlement's damage too high) are the host's, where the attack is. A friend's
	// game sets its own as they happen there (its settlers, its settlement's damage), but its arrival never starts the
	// host's attack while the host is away, and its own count never ends the host's. The reward (400) is either player's
	// turn-in, as any job's. Far Harbor's two settlement attacks the same (their rows by file: Untaken::file).
	// Nuka-World's cache jobs' 255 (the clean-up: DeleteSpawnedReferences, the container's Reset, the trigger armed again)
	// is the owner's: REScript's own clean-up check sets it (its StopStage) once every actor its aliases registered is dead
	// or unloaded there, and a friend's game, whose aliases hold copies of the owner's actors, unloaded as its player goes
	// elsewhere, would end the owner's job mid-fight: the owner's actors deleted, the cache emptied. A friend's 255 ends
	// the friend's own copy of the job alone (its copies deleted there, its trigger armed again); the owner's ends both.
	// Automatron's Brotherhood assault's 15 and 16 (UNTAKEN, above): a friend's game whose own scene flew its own bird
	// before the owner's copies came (its player near the box first) never sets the owner's passengers out early.
	inline constexpr std::array OWNER_STAGES{
		Untaken{ 0x000C8675, 45 },  // BoSR03
		Untaken{ 0x000CF3E2, 65 },  // BoSR04
		Untaken{ 0x000A1412, 70 },  // MinRadiantOwned01
		Untaken{ 0x000A1412, 200 },
		Untaken{ 0x000A1412, 290 },
		Untaken{ 0x000A1412, 310 },
		Untaken{ 0x0005E51F, 70 },  // MinRadiantOwned09ChangeLocOnly
		Untaken{ 0x0005E51F, 200 },
		Untaken{ 0x0005E51F, 290 },
		Untaken{ 0x0005E51F, 310 },
		Untaken{ 0x00160409, 70 },  // MinRadiantOwned05
		Untaken{ 0x00160409, 200 },
		Untaken{ 0x00160409, 290 },
		Untaken{ 0x00160409, 310 },
		Untaken{ 0x00186A08, 70 },  // MinRadiantOwned08
		Untaken{ 0x00186A08, 200 },
		Untaken{ 0x00186A08, 290 },
		Untaken{ 0x00186A08, 310 },
		Untaken{ 0x000E477F, 70 },  // MinRadiantOwned04_BOS
		Untaken{ 0x000E477F, 200 },
		Untaken{ 0x000E477F, 290 },
		Untaken{ 0x000E477F, 310 },
		Untaken{ 0x001533A9, 70 },  // MinRadiantOwned11
		Untaken{ 0x001533A9, 200 },
		Untaken{ 0x001533A9, 290 },
		Untaken{ 0x001533A9, 310 },
		Untaken{ 0x00EB4C, 70, 1 },  // DLC03WorkshopRadiantOwned01 (Far Harbor: its CheckLocation sets 70 and starts the clock, as MinRadiantOwned01Script's)
		Untaken{ 0x00EB4C, 200, 1 },
		Untaken{ 0x00EB4C, 290, 1 },
		Untaken{ 0x00EB4C, 310, 1 },
		Untaken{ 0x039953, 70, 1 },  // DLC03WorkshopRadiantOwned03 (Far Harbor: the same)
		Untaken{ 0x039953, 200, 1 },
		Untaken{ 0x039953, 290, 1 },
		Untaken{ 0x039953, 310, 1 },
		Untaken{ 0x01B170, 255, 3 },  // DLC04_RQ_StealCache (Nuka-World)
		Untaken{ 0x02191C, 255, 3 },  // DLC04_RQ_DefendCache (Nuka-World)
		Untaken{ 0x00AF51, 15, 2 },  // DLC01MQPostQuestRadiantAssault05_BOS: the owner's flight
		Untaken{ 0x00AF51, 16, 2 },
	};

	// Whether a stage of a run shared here is reported to the friends: every stage of our own run, and of a friend's run
	// every stage but OWNER_STAGES' (a_ours: the run is this game's). By the quest's file and its form ID there.
	inline bool Reports(std::uint8_t a_file, std::uint32_t a_quest, std::uint16_t a_stage, bool a_ours)
	{
		return a_ours || std::ranges::none_of(OWNER_STAGES, [&](const Untaken& a_stage_) { return a_stage_.file == a_file && a_stage_.quest == a_quest && a_stage_.stage == a_stage; });
	}

	// The same for a Fallout4.esm quest (its runtime form ID is its form ID there).
	inline bool Reports(std::uint32_t a_quest, std::uint16_t a_stage, bool a_ours)
	{
		return Reports(0, a_quest, a_stage, a_ours);
	}

	// Shared radiants this game never starts again itself (RadiantSync::RestartOwn: `startquest`, after its own run was
	// stopped for a friend's that then didn't start here, or as hollow): their giver offers the job only while the quest
	// isn't running, so one started by hand would never be offered or taken again, blocked for good. Learning Curve
	// (BoSR04) has no start-up stage, and Quinlan's line that sets its 10 is conditioned on the quest not running (the
	// lines that take it need its 10): stopped, it is offered afresh; started again, it would run with no stage, mute.
	// Leading by Example (BoSR03) is started again: its start-up stage is 5, and Kells' greeting that offers it is
	// conditioned on its stage being 5 (the same state his own line leaves it in). The Institute's start when the player
	// joins and wait at their 5 or 10 for the giver, and the Railroad's are offered at their 50 by their own start.
	// The Minutemen's synth boss and refugee jobs (MinRecruit08 and 09) are started by Preston's story event (MinutemenCentralQuest's, which
	// turns his intro on), which can't start a quest that runs: one started by hand has no event and would sit mute until
	// its shutdown days run out, Preston offering none of its kind meanwhile; its dialogue is conditioned on its 20 not
	// being done. Preston's attacks are started by the same event, but are never run again here: never stopped for a
	// friend's run (Entry::replace) and never hollow (no actor of theirs is followed: Entry::spawned).
	// Automatron's Rogue Robot jobs (TRIGGERED) are started by the giver's story event alone (DLC01MQ03's, with no
	// reference or location: TRIGGER is picked by its conditions), and the player asks the giver for the next. Fly
	// Fishing (FFDiamondCity05) runs once and only its giver's line starts it: a run of it started by hand would hand out
	// no job, and one stopped could never be given again.
	// By file and form ID there, as RADIANTS: an add-on's form ID is no Fallout4.esm quest's.
	struct Filed
	{
		std::uint8_t  file;
		std::uint32_t quest;  // a form ID there (FACTION_REFUSED's are factions)

		bool operator==(const Filed&) const = default;
	};
	inline constexpr std::array NOT_RESTARTED{
		Filed{ 0, 0x02C59B },  // FFDiamondCity05: runs once, started by its giver's line alone
		Filed{ 0, 0x0CF3E2 },  // BoSR04
		Filed{ 0, 0x157577 },  // MinRecruit08
		Filed{ 0, 0x164167 },  // MinRecruit09
		Filed{ 2, 0x003E8A },  // DLC01MQPostQuestRadiantAssault01
		Filed{ 2, 0x003E8F },  // DLC01MQPostQuestRadiantScene01
		Filed{ 2, 0x003E90 },  // DLC01MQPostQuestRadiantTravel01
		Filed{ 2, 0x008508 },  // DLC01MQPostQuestRadiantTravel02
		Filed{ 2, 0x00AF4C },  // DLC01MQPostQuestRadiantAssault04_Inst
		Filed{ 2, 0x00AF4D },  // DLC01MQPostQuestRadiantAssault02
		Filed{ 2, 0x00AF50 },  // DLC01MQPostQuestRadiantAssault03_Min
		Filed{ 2, 0x00AF51 },  // DLC01MQPostQuestRadiantAssault05_BOS
		Filed{ 2, 0x00D5FC },  // DLC01MQPostQuestRadiantScene02
		Filed{ 3, 0x017F46 },  // DLC04_RQ_KillRivalBoss: the giver from the event, which rolls a new one as it comes near
		Filed{ 3, 0x0322DA },  // DLC04_RQ_KillTroubleMaker
		Filed{ 3, 0x032A66 },  // DLC04_RQ_CollarTroubleMaker
		Filed{ 3, 0x04BD3C },  // DLC04_RQ_CollarRivalBoss
		Filed{ 3, 0x01B170 },  // DLC04_RQ_StealCache: the giver from the event, as the gang jobs above
		Filed{ 3, 0x02191C },  // DLC04_RQ_DefendCache
	};

	// Whether this game's own run of the quest (its file and form ID there), stopped, is started again by this game
	// (false: left to its giver or its trigger).
	inline bool Restarts(std::uint8_t a_file, std::uint32_t a_quest)
	{
		return std::ranges::none_of(NOT_RESTARTED, [&](const Filed& a_filed) { return a_filed.file == a_file && a_filed.quest == a_quest; });
	}

	// Nuka-World's gang jobs (above) are a raider's: DLC04_RQ_Manager runs in every save with Nuka-World, and the givers
	// roll a job as they come near whatever the player did, but only a raider is handed one. A friend's game takes the
	// owner's run only where its own player is on the raiders' path too: the Overboss (DLC04MQ04's 10, set as DLC04MQ03
	// crowns the player) and not thrown out since (DLC04PlayerKickedOut, 1 once the gangs turn on the player:
	// DLC04KickOutHandlerScript). Anywhere else the job would be handed to a player the gangs don't serve, or shoot.
	// By file and form ID there, as RADIANTS.
	inline constexpr std::array RAIDER_JOBS{
		Filed{ 3, 0x017F46 },  // DLC04_RQ_KillRivalBoss
		Filed{ 3, 0x0322DA },  // DLC04_RQ_KillTroubleMaker
		Filed{ 3, 0x032A66 },  // DLC04_RQ_CollarTroubleMaker
		Filed{ 3, 0x04BD3C },  // DLC04_RQ_CollarRivalBoss
		Filed{ 3, 0x01B170 },  // DLC04_RQ_StealCache: the same givers
		Filed{ 3, 0x02191C },  // DLC04_RQ_DefendCache
	};
	inline constexpr std::uint8_t  RAIDER_FILE = 3;           // DLCNukaWorld.esm
	inline constexpr std::uint32_t RAIDER_QUEST = 0x000804;   // DLC04MQ04
	inline constexpr std::uint16_t RAIDER_STAGE = 10;         // the player made Overboss
	inline constexpr std::uint32_t KICKED_OUT = 0x00CCC1;     // DLC04PlayerKickedOut, a global

	inline bool IsRaiderJob(std::uint8_t a_file, std::uint32_t a_quest)
	{
		return std::ranges::any_of(RAIDER_JOBS, [&](const Filed& a_filed) { return a_filed.file == a_file && a_filed.quest == a_quest; });
	}

	// Whether this game's player is on the raiders' path (RAIDER_JOBS): Overboss, and not thrown out since.
	inline bool OnRaiderPath(bool a_overboss, float a_kickedOut)
	{
		return a_overboss && a_kickedOut == 0.0f;
	}

	// ---- A cache job's enemy faction (Protocol::RadiantStart::enemyFaction) -----------------------------
	//
	// A cache job's 0 rolls the enemy side's faction association in each game (DLC04_RQ_ManagerScript.PickFactionAssociation:
	// at random among those that aren't Nuka-World's gangs) and keeps the crime faction of an enemy it placed in its script's
	// EnemyCrimeFaction; its 11 turns that faction on the player (MakeEnemyCrimeFactionAngry: SetPlayerEnemy). The owner's
	// enemies stand in every game, so the faction they fight for is the owner's: the owner's game sends it with the run, and
	// a friend's game that shares the run writes it into its own script (FACTION_SCRIPT, FACTION_VARIABLE) for as long as it
	// shares it, so its 11 turns the same faction on its player: the chooser's outcome for both, as a faction's outcome is.
	// Its own 0 rolls again as the run starts there (the start-up stage, queued by the start, writes the variable more than
	// once as it places its enemies), so a friend's 11 (FACTION_STAGES) is held until the variable has held the owner's
	// faction for FACTION_SETTLE with its 0 done (FactionReady), or FACTION_LIMIT at most (then set all the same, warned): a
	// run joined after its 11 comes with its 0 and 11 at once. The friend's own roll never wins in a run it follows: a run
	// sent with no faction (the owner's variable empty: plain raiders, whose crime faction is none; or one this game can't
	// name, left out on the way), or with one this game doesn't take (TakesFaction), writes None into the friend's variable
	// (FactionTarget), so its 11 turns nobody on its player, as the owner's 11 turned nobody on theirs. The rig saw it
	// (2026-12-10): the host's raiders with no faction, the friend's own roll the Brotherhood, its attackers removed, and
	// its 11 would have turned the Brotherhood on the friend's player for good.
	inline constexpr std::string_view FACTION_SCRIPT = "DLC04:DLC04_RQ_QuestScript";
	inline constexpr std::string_view FACTION_VARIABLE = "EnemyCrimeFaction";
	inline constexpr std::uint16_t    FACTION_ROLLED = 0;  // the cache jobs' start-up stage, which rolls it
	inline constexpr auto             FACTION_SETTLE = std::chrono::seconds{ 5 };
	inline constexpr auto             FACTION_LIMIT = std::chrono::seconds{ 30 };
	inline constexpr std::array       FACTION_STAGES{
		Untaken{ 0x01B170, 11, 3 },  // DLC04_RQ_StealCache: MakeEnemyCrimeFactionAngry
		Untaken{ 0x02191C, 11, 3 },  // DLC04_RQ_DefendCache
	};

	// Whether the quest's run carries its owner's enemy faction (the cache jobs), by its file and form ID there.
	inline bool SendsFaction(std::uint8_t a_file, std::uint32_t a_quest)
	{
		return std::ranges::any_of(FACTION_STAGES, [&](const Untaken& a_row) { return a_row.file == a_file && a_row.quest == a_quest; });
	}

	// Whether a friend's stage of the run reads the enemy faction (held until it is the owner's here: FactionReady).
	inline bool ReadsFaction(std::uint8_t a_file, std::uint32_t a_quest, std::uint16_t a_stage)
	{
		return std::ranges::any_of(FACTION_STAGES, [&](const Untaken& a_row) { return a_row.file == a_file && a_row.quest == a_quest && a_row.stage == a_stage; });
	}

	// Whether this game's script holds the owner's faction steadily: its start-up stage done (a_rolled), the variable the
	// owner's now (a_matches), and unchanged since this game last found it otherwise (and wrote it) for FACTION_SETTLE
	// (a_steady).
	inline bool FactionReady(bool a_rolled, bool a_matches, std::chrono::steady_clock::duration a_steady)
	{
		return a_rolled && a_matches && a_steady >= FACTION_SETTLE;
	}

	// Whether a friend's held faction stage is set now: the faction is ready, or it has waited FACTION_LIMIT.
	inline bool FactionStageDue(bool a_ready, std::chrono::steady_clock::duration a_waited)
	{
		return a_ready || a_waited >= FACTION_LIMIT;
	}

	// The factions a friend's run never names here, whatever it sends: SetPlayerEnemy on one is for good in this player's
	// save. The player's own and its companions', the four factions of the main story, and Nuka-World's three gangs (the
	// enemy side is rolled with ShouldIgnoreGangs; the gang a raider sides with is the friendly side). By file and form ID
	// there (Fallout4.esm 1.11.240, DLCNukaWorld.esm).
	inline constexpr std::array FACTION_REFUSED{
		Filed{ 0, 0x01C21C },  // PlayerFaction
		Filed{ 0, 0x023C01 },  // CurrentCompanionFaction
		Filed{ 0, 0x0A1B85 },  // HasBeenCompanionFaction
		Filed{ 0, 0x106C30 },  // PlayerAllyFaction (the friendly side's: SpawnAliasesIfNeeded adds it)
		Filed{ 0, 0x068043 },  // MinutemenFaction
		Filed{ 0, 0x0994F6 },  // RailroadFaction
		Filed{ 0, 0x05DE41 },  // BrotherhoodofSteelFaction
		Filed{ 0, 0x05E558 },  // InstituteFaction
		Filed{ 3, 0x00F438 },  // DLC04GangDisciplesFaction
		Filed{ 3, 0x00F439 },  // DLC04GangOperatorsFaction
		Filed{ 3, 0x00F43A },  // DLC04GangPackFaction
	};

	// The crime faction each of the RQ manager's enemy associations puts in its job's EnemyCrimeFaction. The job's 0 places
	// the association's AssociatedLeveledActor (or ...Boss) and reads GetCrimeFaction of what it placed; it never reads the
	// association's AssociatedFaction. So the variable holds the crime faction of the association's actors, which is
	// another faction than the association's own, or none. By file and form ID there, from DLCNukaWorld.esm's
	// DLC04_RQ_Manager FactionAssociations and the CRIF of every actor its DLC04_RQ_Lvl* lists reach (Fallout4.esm
	// 1.11.240, DLCNukaWorld.esm; the rig saw the same three, 2026-12-10). The raiders', Gunners' and super mutants' have
	// none (their jobs send none).
	struct FactionCrime
	{
		Filed association;  // AssociatedFaction
		Filed crime;        // its actors' crime faction
	};

	inline constexpr std::array FACTION_CRIMES{
		FactionCrime{ Filed{ 0, 0x068043 }, Filed{ 0, 0x068043 } },  // MinutemenFaction: MinutemenFaction (refused)
		FactionCrime{ Filed{ 0, 0x05DE41 }, Filed{ 0, 0x05DE41 } },  // BrotherhoodofSteelFaction: BrotherhoodofSteelFaction (refused)
		FactionCrime{ Filed{ 0, 0x0994F6 }, Filed{ 0, 0x0BDAAA } },  // RailroadFaction: CrimeRailroadHQ
		FactionCrime{ Filed{ 0, 0x05E558 }, Filed{ 0, 0x24903B } },  // InstituteFaction: CrimeInstituteExterior
	};

	// Whether a friend's enemy faction is written here: a faction of an official file (a_local: its file and form ID there;
	// none for a mod's, or no faction), never one of FACTION_REFUSED, and the crime faction (FACTION_CRIMES) of one of
	// the RQ manager's enemy associations in this game (a_associations: the AssociatedFaction of each of
	// DLC04_RQ_ManagerScript's FactionAssociations that is no Nuka-World gang, by file and form ID; empty when it couldn't
	// be read, and then none is taken). One not taken is written as None (FactionTarget), never left to this game's own roll.
	inline bool TakesFaction(std::optional<Filed> a_local, std::span<const Filed> a_associations)
	{
		return a_local && !std::ranges::contains(FACTION_REFUSED, *a_local) && std::ranges::any_of(FACTION_CRIMES, [&](const FactionCrime& a_row) {
			return a_row.crime == *a_local && std::ranges::contains(a_associations, a_row.association);
		});
	}

	// What a friend's game writes into its script for the owner's faction it follows (a_sent: the run's, 0 for none): the
	// owner's where this game takes it (a_taken: TakesFaction), else None (0). Never this game's own roll.
	inline std::uint32_t FactionTarget(std::uint32_t a_sent, bool a_taken)
	{
		return a_sent != 0 && a_taken ? a_sent : 0u;
	}

	// What a friend's game does each frame (twice a second) with a want's target (FactionTarget) where its variable holds
	// a_here (0: None): writes it back whenever anything else is there (its own stage 0 rolling again too), for as long
	// as the variable exists (a_variable; without it the want is unwritable: the script has none, nothing reads one). A
	// faction it can't make a script object for (a_object false) is written as None instead (fellBack: the target becomes
	// None for good), never left to this game's own roll.
	struct FactionWrite
	{
		bool          unwritable = false;
		bool          write = false;  // a_here isn't value: write it
		std::uint32_t value = 0;      // what the variable must hold
		bool          fellBack = false;
	};

	inline FactionWrite FactionWriteOf(std::uint32_t a_here, std::uint32_t a_target, bool a_variable, bool a_object)
	{
		if (!a_variable) {
			return FactionWrite{ true, false, 0, false };
		}
		const bool fellBack = a_target != 0 && !a_object;
		const auto value = fellBack ? 0u : a_target;
		return FactionWrite{ false, a_here != value, value, fellBack };
	}

	// What becomes of a friend's held faction stage (FactionBook::Hold): due once the value holds steadily (a_ready:
	// FactionReady) or at FACTION_LIMIT (FactionStageDue); set at the limit without it, the value is written once more
	// first (rewrite), so the stage reads the owner's faction or None, not a roll of this game's own.
	struct FactionRelease
	{
		bool due = false;
		bool rewrite = false;
	};

	inline FactionRelease FactionReleaseOf(bool a_ready, std::chrono::steady_clock::duration a_waited)
	{
		const bool due = FactionStageDue(a_ready, a_waited);
		return FactionRelease{ due, due && !a_ready };
	}

	// Whether the owner sends its run again for its faction (RadiantSync's ResendChangedFills): what its variable holds
	// now (a_now) isn't what its start sent (a_sent: none before it was sent). A start sent before the job's 0 rolled it
	// went out as none; sent again, a friend's game writes the real one (FactionBook::Heard takes it afresh).
	inline bool ResendsFaction(std::optional<std::uint32_t> a_sent, std::uint32_t a_now)
	{
		return a_sent && *a_sent != a_now;
	}

	// The stage of a cache job that reads the enemy faction (its 11: MakeEnemyCrimeFactionAngry), by file and form ID.
	inline std::optional<std::uint16_t> FactionStageOf(std::uint8_t a_file, std::uint32_t a_quest)
	{
		const auto row = std::ranges::find_if(FACTION_STAGES, [&](const Untaken& a_row) { return a_row.file == a_file && a_row.quest == a_quest; });
		return row != FACTION_STAGES.end() ? std::optional<std::uint16_t>{ row->stage } : std::nullopt;
	}

	// Whether a friend's game warns that its stage reading the faction (FactionStageOf) ran with something other than
	// what it follows (a_target): the stage is done now (a_done) and wasn't at the last look (a_wasDone), and the
	// variable held otherwise then (a_before) or does now (a_here). Never on the first look (a_before none): a stage done by
	// then ran before this game followed the run (in a save loaded inside it, or as our own run). Its own script sets it as its
	// player comes to the cache, without waiting for the hold: while its own 0 still places its enemies it may read a
	// roll of this game's own (a known limit, docs/DESIGN.md).
	inline bool FactionMisread(bool a_done, bool a_wasDone, std::optional<std::uint32_t> a_before, std::uint32_t a_here, std::uint32_t a_target)
	{
		return a_done && !a_wasDone && a_before && (*a_before != a_target || a_here != a_target);
	}

	// A stage done here is reported as the run's owner's (a_ours: the run is this game's) only while this game doesn't
	// follow a friend's run of it (a_followsTheirs: ours gave way to theirs, RadiantSync::FollowsRun): a run of ours that
	// gave way reports none of the owner's stages (OWNER_STAGES: a cache job's clean-up), which would end the owner's job.
	inline bool ReportsAsOwner(bool a_ours, bool a_followsTheirs)
	{
		return a_ours && !a_followsTheirs;
	}

	// Whether the quest made the actor an alias of it holds: an alias that creates its reference (a_createdAlias), or any
	// alias of a quest whose script places its actors (Entry::placed: a_placed) holding one made at runtime (a_spawnRef).
	// Spawns (ForCreators, GatherRunActors) and RadiantSync (CreatedStanding) alike.
	inline bool MadeByQuest(bool a_createdAlias, bool a_placed, bool a_spawnRef)
	{
		return a_createdAlias || (a_placed && a_spawnRef);
	}

	// The radiants this game starts again itself (RestartOwn: Entry::replace or Entry::spawned, and Restarts), each read
	// with no story event (ENAM) and no alias filled from one (ALFE): Fallout4.esm 1.11.240. RestartOwn starts them
	// through the game's own start with no event, which can't fill an alias that must fill from the event (the start
	// would be refused, and the run lost): none of these has one. A row added to RADIANTS that is started again must be
	// read so and listed here (tests/RadiantRulesTests.cpp checks it), or kept from it (NOT_RESTARTED). RadiantSync warns
	// if a quest it starts again has one all the same (another plugin's edit). Sorted.
	inline constexpr std::array RESTARTED_WITHOUT_EVENT{
		0x00064EC7u,  // BoSR01
		0x000B26C2u,  // RRR04
		0x000B3E82u,  // RRR02a
		0x000B926Au,  // RRR05
		0x000B926Bu,  // RRR03
		0x000C30DCu,  // BosR02
		0x000C8675u,  // BoSR03
		0x000D1EB2u,  // BoSR05
		0x000EB268u,  // InstR02
		0x000EDCEFu,  // InstR03NEW
		0x000EDE28u,  // InstR04
		0x000F0D8Cu,  // InstR05
		0x000F7933u,  // InstR01
		0x0013A33Du,  // RRR08
		0x00145F1Au,  // RRR09
		0x0014A34Au,  // RRR10
		0x00186C79u,  // RRR07
	};

	// ---- Radiants a trigger rolls (Automatron's Rogue Robot jobs) ----------------------------------
	//
	// A job is handed out by the giver (Ada or the Mechanist: their line runs DLC01MQ03's StartRadiantQuest, a story event
	// with no reference or location), and the story manager picks one of the Rogue Robot jobs in that player's game, its
	// trigger box by conditions (alias 1, TRIGGER: an RETrigger box of its kind over 5000 units from that player, the same
	// placed reference in every game; the boxes are placed disabled) and its markers linked near it. The box is turned Off
	// by the job's 10 (RETriggerScript.QuestStarted) and On again by its 1000 (ReArmTrigger); a player walking into an On
	// box sends the box's own event, the base game's random encounters, not these. Two players each given a job (or one
	// given it in each game) can roll the same box, most often for two different jobs, at the same markers: a friend's
	// game would run its own and the owner's it follows, two sets of robots, and count two jobs towards Headhunting (each
	// 200's CompleteRadiantQuest: DLC01MQ03Count + 1). So one run per trigger (JudgeClash): where a
	// friend's run of one of these comes with the trigger of a run of ours, one of the two gives way, the same one in
	// both games.
	//   - Ours not handed out yet (no objective shown: our Begin hasn't sent it, so the friend's game knows nothing of
	//     ours) gives way to theirs, which was.
	//   - Both handed out (sent at about the same time, each before the other's came): the run of the player with the
	//     lower id in the session stands. Both games know both runs, so they decide alike, and exactly one gives way.
	//   - A run its player is in (ENGAGED: the assault begun as they came near, their part taken, the job done) never gives
	//     way; theirs is then declined here, each player's own (two sets, both in a fight, as two random encounters met).
	//   - A friend's run here of the same player as the new one is their older run, which their game no longer has: it
	//     gives way (ClashFacts::sameOwner, JudgeClash), shared again where the targets are the same.
	// The time from the quest's start says nothing here (Encounters' STOP_WINDOW): the job starts far from its box and
	// robot (the box is picked over 5000 units from the player). Its stages say how far the player is in.
	// Ours that gives way to another quest of the family is cleaned up first (STOP_REARM), then stopped with every actor
	// its aliases made (Spawns::StopQuestRun); to the same quest, it is followed as any spawned radiant (its actors removed
	// as the owner's come). Either way the one run left counts once in each game, the chooser's outcome for both.
	inline constexpr std::uint8_t           TRIGGERED_FILE = 2;  // DLCRobot.esm
	inline constexpr std::array<std::uint32_t, 9> TRIGGERED{
		0x003E8A,  // DLC01MQPostQuestRadiantAssault01
		0x003E8F,  // DLC01MQPostQuestRadiantScene01
		0x003E90,  // DLC01MQPostQuestRadiantTravel01
		0x008508,  // DLC01MQPostQuestRadiantTravel02
		0x00AF4C,  // DLC01MQPostQuestRadiantAssault04_Inst
		0x00AF4D,  // DLC01MQPostQuestRadiantAssault02
		0x00AF50,  // DLC01MQPostQuestRadiantAssault03_Min
		0x00AF51,  // DLC01MQPostQuestRadiantAssault05_BOS
		0x00D5FC,  // DLC01MQPostQuestRadiantScene02
	};
	inline constexpr std::uint32_t TRIGGER_ALIAS = 1;  // TRIGGER, in all nine (DLCRobot.esm 1.11.240)
	// Stages that say the player is in the job: 30 the assault begun (the player near: REScript's distance check), 35
	// the player took part (an assault's 40 puts its settlers in REDialogueRescued only where 35 is done), 40 and 50 the
	// assault over, 200 the job done, 500 its end.
	inline constexpr std::array<std::uint16_t, 6> ENGAGED{ 30, 35, 40, 50, 200, 500 };
	// 1000 cleans the job up and arms its trigger again (CleanupAssault, ReArmTrigger(TRIGGER)): nothing of the game's own
	// that the scans read sets it, so a run stopped by this mod (given way, or left hollow in a friend's game whose owner
	// left) is given it first, or its trigger would never roll a job there again. Its fragment reads the TRIGGER alias,
	// which the stop clears, so the stop waits STOP_REARM_WAIT for the fragment to have run.
	inline constexpr std::uint16_t STOP_REARM = 1000;
	inline constexpr auto          STOP_REARM_WAIT = std::chrono::seconds{ 2 };
	// DLC01PlayerOnRadiant (a global of DLCRobot.esm): 1 from a job's 20 (handed out) to its 500, which the story manager
	// reads before it rolls another. A run stopped before its 500 here would leave it at 1, and no Rogue Robot job would
	// roll in that game again: set back to 0 as it stops.
	inline constexpr std::uint32_t ON_RADIANT_GLOBAL = 0x002E14;
	inline constexpr std::uint16_t ON_RADIANT_CLEARED = 500;

	// Nuka-World's gang jobs on a cache (DLC04_RQ_StealCache, DLC04_RQ_DefendCache; RADIANTS) are the same shape: TRIGGER
	// (alias 1 in both) is a random encounter's trigger (an RETrigger box, GetIsID 0002E507), picked by conditions as the
	// job is rolled at its giver, the cache's container and markers linked near it. Their 10 (the job taken) turns it Off
	// (RETriggerScript.QuestStarted), their 255 On again (ReArmTrigger, with DeleteSpawnedReferences and the container's
	// Reset). Two players given cache jobs at one trigger would fight two sets of the cache's enemies there, and a friend's
	// game would count both jobs. So the same rules: one run per trigger (JudgeClash), and a run this mod stops is given its
	// 255 first where its 10 turned the trigger off (TriggerFamily::off). They hold no global (no DLC01PlayerOnRadiant).
	// Engaged: 11 the assault begun (the player near the cache), 40 and 50 the assault over (CompleteAssault), 100 the
	// cache's objectives done, 150 the reward.
	inline constexpr std::uint8_t                 CACHE_FILE = 3;  // DLCNukaWorld.esm
	inline constexpr std::array<std::uint32_t, 2> CACHE_JOBS{
		0x01B170,  // DLC04_RQ_StealCache
		0x02191C,  // DLC04_RQ_DefendCache
	};
	inline constexpr std::array<std::uint16_t, 5> CACHE_ENGAGED{ 11, 40, 50, 100, 150 };
	inline constexpr std::uint16_t                CACHE_OFF = 10;
	inline constexpr std::uint16_t                CACHE_REARM = 255;
	inline constexpr std::uint16_t                CACHE_PAID = 150;  // RewardPlayer

	// A family of radiants a trigger rolls: its quests, the stages that say its player is in a run (ENGAGED), the stage
	// that cleans a run up and arms its trigger again (STOP_REARM), the stage that turns the trigger off (0: it is off from
	// the start, so a run this mod stops is always given its rearm stage first), and whether its runs hold
	// DLC01PlayerOnRadiant (Automatron's alone).
	inline constexpr std::uint16_t NO_STAGE = 0xFFFF;
	struct TriggerFamily
	{
		std::uint8_t                   file = 0;
		std::span<const std::uint32_t> quests;
		std::span<const std::uint16_t> engaged;
		std::uint16_t                  rearm = 0;
		std::uint16_t                  off = NO_STAGE;
		bool                           onRadiant = false;
		bool                           rearmShutsDown = false;  // the rearm stage is the quest's shutdown stage (StopsAtShutdown)
		std::uint16_t                  paid = NO_STAGE;        // the stage that pays the reward (PaidAlready)
	};
	inline constexpr std::array TRIGGER_FAMILIES{
		TriggerFamily{ TRIGGERED_FILE, TRIGGERED, ENGAGED, STOP_REARM, NO_STAGE, true, false },  // Automatron's Rogue Robot jobs: 10 is their start-up stage
		TriggerFamily{ CACHE_FILE, CACHE_JOBS, CACHE_ENGAGED, CACHE_REARM, CACHE_OFF, false, true, CACHE_PAID },
	};

	// The family of a quest (its file and form ID there), or null.
	inline const TriggerFamily* FamilyOf(std::uint8_t a_file, std::uint32_t a_quest)
	{
		const auto it = std::ranges::find_if(TRIGGER_FAMILIES, [&](const TriggerFamily& a_family) {
			return a_family.file == a_file && std::ranges::find(a_family.quests, a_quest) != a_family.quests.end();
		});
		return it != TRIGGER_FAMILIES.end() ? &*it : nullptr;
	}

	inline bool IsTriggered(std::uint8_t a_file, std::uint32_t a_quest)
	{
		return FamilyOf(a_file, a_quest) != nullptr;
	}

	// Whether a friend's game stops its copy of a run now: the cache jobs' 255 is their shutdown stage (INDX flag 0x04), which
	// the game runs as the quest stops, never set by any of their scripts (only 9, a refusal, and 250, a failure, call Stop;
	// their REScript stops nothing, StopQuestWhenAliasesUnloaded and ...Dead both false). So the owner's 255 says their quest
	// stopped. Set here as a stage it runs its fragments (the clean-up, the trigger armed again) but leaves the quest running,
	// its giver counted busy (DLC04_RQ_CountActiveQuests) and the next run of the quest turned down here (it runs already):
	// stopped too (rig, 2026-12-10: both games at 255, running, for minutes). Only a run this game follows (a_followsTheirs:
	// RadiantSync::FollowsRun), its family's rearm stage done here (a_done), the quest still running; our own run is left to
	// the game, as before (a job finished at its 150 keeps running in the base game too: nothing stops it there).
	inline bool StopsAtShutdown(const TriggerFamily& a_family, bool a_followsTheirs, std::span<const std::uint16_t> a_done, bool a_running)
	{
		return a_family.rearmShutsDown && a_followsTheirs && a_running && std::ranges::contains(a_done, a_family.rearm);
	}

	// The trigger a run's fills name (the friend's form, as their RadiantStart sends it), or 0.
	inline std::uint32_t TriggerOf(std::span<const Protocol::RadiantFill> a_fills)
	{
		const auto it = std::ranges::find_if(a_fills, [](const Protocol::RadiantFill& a_fill) { return a_fill.alias == TRIGGER_ALIAS && a_fill.kind == 0; });
		return it != a_fills.end() ? it->form : 0u;
	}

	// Whether our player is in a run by its stages done here (a_engaged: its family's, ENGAGED for Automatron's).
	inline bool Engaged(std::span<const std::uint16_t> a_engaged, std::span<const std::uint16_t> a_done)
	{
		return std::ranges::any_of(a_done, [&](std::uint16_t a_stage) { return std::ranges::find(a_engaged, a_stage) != a_engaged.end(); });
	}

	inline bool Engaged(std::span<const std::uint16_t> a_done)
	{
		return Engaged(ENGAGED, a_done);
	}

	// What becomes of a friend's run of the family that comes where a run of the family already runs here.
	enum class Clash : std::uint8_t
	{
		kNone,    // not at the same trigger: both run, as before
		kKept,    // the run here stands: theirs is declined here, each player's own
		kYields,  // ours gives way: stopped (another quest) or followed (the same), theirs shared here
	};

	// The run of the family running here at the trigger of a friend's that came.
	struct ClashFacts
	{
		bool          sameTrigger = false;  // its TRIGGER holds the friend's trigger
		bool          ours = false;         // this game's own run (not a friend's we follow, nor one starting here)
		bool          given = false;        // handed out here and sent (our Begin: book.Shares, OursRun)
		bool          engaged = false;      // Engaged(its stages done here)
		bool          sameOwner = false;    // a friend's run (followed, or starting here) of the same player as the new one
		bool          sameQuest = false;    // the same quest as the new one
		std::uint32_t self = 0;             // our player's id in the session
		std::uint32_t theirs = 0;           // the friend's run's origin
	};

	// A run here that is the same player's as their new one is that player's older run at the trigger, which their game no
	// longer has (it loaded a save from before the job was handed out, and the trigger rolled it again under a new number):
	// it gives way, engaged or not (its player's job is the new one now). The same quest with the same targets is then
	// shared again, as any run shared again under a new number (kCompare); with other markers, or another quest of the
	// family (the trigger rolled another job this time), the old one is stopped before theirs starts here, its trigger
	// armed again first, rather than run on until it is found hollow while theirs is declined.
	inline Clash JudgeClash(const ClashFacts& a_facts)
	{
		if (!a_facts.sameTrigger) {
			return Clash::kNone;
		}
		if (a_facts.sameOwner) {
			return Clash::kYields;
		}
		if (!a_facts.ours || a_facts.engaged) {
			return Clash::kKept;
		}
		if (!a_facts.given) {
			return Clash::kYields;
		}
		return a_facts.theirs < a_facts.self ? Clash::kYields : Clash::kKept;
	}

	// What this game does to its run of the family before stopping it: 1000 where it isn't done, and the global set back
	// where 500 isn't done (a_done: its stages done here).
	struct StopSteps
	{
		bool rearm = false;
		bool clearOnRadiant = false;
	};

	inline StopSteps StopStepsOf(std::span<const std::uint16_t> a_done)
	{
		const auto done = [&](std::uint16_t a_stage) { return std::ranges::find(a_done, a_stage) != a_done.end(); };
		return { !done(STOP_REARM), !done(ON_RADIANT_CLEARED) };
	}

	// The same for a run of any family: its rearm stage where it isn't done and its trigger is off (its off stage done, or
	// off from the start: TriggerFamily::off NO_STAGE), and the global set back only for a family that holds it. A cache job
	// stopped untaken (no 10: its trigger never turned off) gets no 255, which would reset the cache's container for
	// nothing; what its 0 placed is removed with the stop (Spawns, Entry::placed).
	inline StopSteps StopStepsOf(const TriggerFamily& a_family, std::span<const std::uint16_t> a_done)
	{
		const auto done = [&](std::uint16_t a_stage) { return std::ranges::find(a_done, a_stage) != a_done.end(); };
		const bool off = a_family.off == NO_STAGE || done(a_family.off);
		return { off && !done(a_family.rearm), a_family.onRadiant && !done(ON_RADIANT_CLEARED) };
	}

	// Whether a run of the family holds DLC01PlayerOnRadiant at 1 here: handed out (20) and not ended (500). Another run
	// of the family that does (the friend's run ours gave way to, its 20 taken here) keeps it at 1 as ours stops.
	inline constexpr std::uint16_t ON_RADIANT_SET = 20;
	inline bool HoldsOnRadiant(std::span<const std::uint16_t> a_done)
	{
		const auto done = [&](std::uint16_t a_stage) { return std::ranges::find(a_done, a_stage) != a_done.end(); };
		return done(ON_RADIANT_SET) && !done(ON_RADIANT_CLEARED);
	}

	// The same for a run of any family: never one whose family holds no global (a cache job's 20 is no hand-out).
	inline bool HoldsOnRadiant(const TriggerFamily& a_family, std::span<const std::uint16_t> a_done)
	{
		return a_family.onRadiant && HoldsOnRadiant(a_done);
	}

	// The quests that set and clear DLC01PlayerOnRadiant (their 20 and 500): Automatron's family, the Brotherhood's assault among
	// them since it is shared by its run too.
	inline bool SetsOnRadiant(std::uint8_t a_file, std::uint32_t a_quest)
	{
		const auto family = FamilyOf(a_file, a_quest);
		return family && family->onRadiant;
	}

	// ---- A run of the family this mod stops (RadiantSync's TriggerStop) ---------------------------------
	//
	// Step by step, each Frame: it settles first (STOP_SETTLE_WAIT: a run just started here has its start-up stage 10
	// queued, whose QuestStarted switches the trigger off, and the 1000 set before it ran would race it on another script
	// thread and leave the trigger off); then its 1000 (STOP_REARM: the trigger armed again) where it isn't done; then
	// STOP_REARM_WAIT for that fragment to have read the TRIGGER alias; then the stop. In a session (Spawns' Frame runs:
	// welcomed, in the world) the stop is booked with Spawns, which removes every actor its aliases made, loaded or not,
	// before the quest's stop; booked again every STOP_BOOK_WAIT while the quest still runs (a session's end, or a load,
	// drops Spawns' booked stops); and stopped by the console (stopquest: the quest's own clean-up deletes what its aliases
	// made) STOP_DIRECT_WAIT after the first booking if it still runs. Out of a session (the hollow sweep of a friend's job
	// whose owner quit, or of a save loaded alone) Spawns' Frame doesn't run: stopped by the console at once. A quest still
	// running STOP_GIVE_UP_WAIT after the console's stop is let be (warned): the job runs on as the player's own, its own
	// 500 clears DLC01PlayerOnRadiant. The stop is kept, and the run guarded (never handed out, never judged at its
	// trigger), until the quest has actually stopped or the stop is given up, STOP_LONGEST at most. One that stops by
	// itself first (an assault's own 1000 completes it) has the actors its aliases held, read while it ran (its stop
	// clears the aliases, and CleanupAssault only clears the script's own references to them), removed all the same; one
	// that stops before its 1000 (in the settle: the player's resetquest, the game's own stop) has its trigger armed again
	// directly (RETriggerScript.ReArmTrigger, what the 1000 calls). Only once it is over is DLC01PlayerOnRadiant set back,
	// and a friend's run waiting at the same trigger (or of the same quest) started (StartWaits).
	inline constexpr auto STOP_SETTLE_WAIT = std::chrono::seconds{ 2 };
	inline constexpr auto STOP_BOOK_WAIT = std::chrono::seconds{ 3 };
	inline constexpr auto STOP_DIRECT_WAIT = std::chrono::seconds{ 9 };
	inline constexpr auto STOP_GIVE_UP_WAIT = std::chrono::seconds{ 6 };
	inline constexpr auto STOP_LONGEST = STOP_SETTLE_WAIT + STOP_REARM_WAIT + STOP_DIRECT_WAIT + STOP_GIVE_UP_WAIT;

	struct StopFacts
	{
		bool running = false;        // the quest still runs here
		bool needsRearm = false;     // its 1000 isn't done (StopStepsOf)
		bool rearmed = false;        // its 1000 was set by this stop (or its trigger armed again directly)
		bool rearmDue = false;       // STOP_SETTLE_WAIT is over
		bool stopDue = false;        // STOP_REARM_WAIT after the 1000 (or the settle, with no 1000 to set) is over
		bool stopBooked = false;     // Spawns::StopQuestRun was asked
		bool booksHere = false;      // Spawns stops what is booked (its Frame runs: in a session, welcomed, in the world)
		bool rebookDue = false;      // STOP_BOOK_WAIT since the last booking
		bool directDue = false;      // STOP_DIRECT_WAIT since the first booking
		bool stoppedDirect = false;  // the console's stopquest was given
		bool giveUpDue = false;      // STOP_GIVE_UP_WAIT since the console's stop
	};

	enum class StopStep : std::uint8_t
	{
		kWait,          // nothing yet: kept, the run guarded
		kRearm,         // its 1000 now
		kRearmTrigger,  // it stopped before its 1000: its trigger armed again directly (RETriggerScript.ReArmTrigger)
		kStop,          // its stop booked (again) with Spawns now (its actors removed first, loaded or not)
		kStopNow,       // stopped by the console now (out of a session, or the booked stop never came)
		kSweep,         // it stopped without our stop (its own 1000 completed it): the actors read while it ran removed; then over
		kOver,          // stopped by our stop: over (the global set back if nothing else holds it, the entry gone)
		kGiveUp,        // it still runs after the console's stop: let be (warned), the entry gone, the global its own
	};

	inline StopStep NextStopStep(const StopFacts& a_facts)
	{
		if (a_facts.needsRearm && !a_facts.rearmed) {
			if (!a_facts.running) {
				return StopStep::kRearmTrigger;
			}
			return a_facts.rearmDue ? StopStep::kRearm : StopStep::kWait;
		}
		if (!a_facts.stopDue) {
			return StopStep::kWait;
		}
		if (a_facts.running) {
			if (a_facts.stoppedDirect) {
				return a_facts.giveUpDue ? StopStep::kGiveUp : StopStep::kWait;
			}
			if (!a_facts.booksHere || (a_facts.stopBooked && a_facts.directDue)) {
				return StopStep::kStopNow;
			}
			return !a_facts.stopBooked || a_facts.rebookDue ? StopStep::kStop : StopStep::kWait;
		}
		return a_facts.stopBooked || a_facts.stoppedDirect ? StopStep::kOver : StopStep::kSweep;
	}

	// Whether a stop sets DLC01PlayerOnRadiant back as it ends at a_end (a_clearOnRadiant: StopStepsOf said so; whether
	// another job holds it is asked apart): once the quest has stopped (kOver, kSweep), and when the stop is given up (the
	// quest still runs after the console's stop) unless what runs on is the player's own job handed out here
	// (a_playersOwn: our run, its 20 done), whose own 500 sets it back. A friend's run left running (followed, left hollow,
	// started here with other markers, a same player's older run) is no job of this player's: the global left at 1 would
	// keep the giver from handing out any Rogue Robot job in this save again.
	constexpr bool ClearsOnRadiant(StopStep a_end, bool a_clearOnRadiant, bool a_playersOwn)
	{
		if (!a_clearOnRadiant) {
			return false;
		}
		switch (a_end) {
		case StopStep::kOver:
		case StopStep::kSweep:
			return true;
		case StopStep::kGiveUp:
			return !a_playersOwn;
		default:
			return false;
		}
	}

	// A run of the family this mod is stopping: its quest, and the trigger its TRIGGER held as the stop began (the stop
	// clears the alias).
	struct TriggerStopAt
	{
		std::uint32_t quest = 0;
		std::uint32_t trigger = 0;
	};

	// Whether a friend's run (a_quest, its trigger here a_trigger, 0 for none) waits before this game starts it: the game's
	// own stop of a run of its quest still under way (a_stopUnderWay), or a stop of ours of a run of the family of the same
	// quest or at the same trigger not over yet. Their start's stage 10 switches the trigger off; started while ours is still
	// stopping, ours' 1000 (the trigger on) would race it, and ours' end would set DLC01PlayerOnRadiant back after their 20
	// set it.
	inline bool StartWaits(bool a_stopUnderWay, std::uint32_t a_quest, std::uint32_t a_trigger, std::span<const TriggerStopAt> a_stops)
	{
		return a_stopUnderWay || std::ranges::any_of(a_stops, [&](const TriggerStopAt& a_stop) {
			return a_stop.quest == a_quest || (a_trigger != 0 && a_stop.trigger == a_trigger);
		});
	}

	// How a shared radiant's run is stopped by this mod (given way, started here with other markers, or left hollow): the
	// family's through TriggerStop (its trigger armed again and its made actors removed), the others' by the console's
	// stopquest.
	inline bool StopsByTrigger(std::uint8_t a_file, std::uint32_t a_quest)
	{
		return IsTriggered(a_file, a_quest);
	}

	// ---- The run's owner's stages in a friend's game (StageRules kEach rows of a shared radiant) -----------
	//
	// A shared radiant's stage whose script is the run's owner's (the scenes' and travellers' 20: the hand-out, with the
	// owner's companion's affinity event; the assaults' 40: the rescued settlers' "come live at my settlement" and the
	// watch for one joining a settlement) must never run its script in a friend's game that follows the run, however it
	// comes to be set there: the friend's copy of the robot speaks first, or the friend's copies of the attackers die
	// there first and its own script sets the 40. So the friend's game holds them: each is marked done there as the run is
	// followed (Holds: its own script's SetStage then does nothing, as the Castle's siege is held), never reported to the
	// owner (ReportsStage), and when the owner's comes it is set without its script, its EACH acts alone (SetsHeld), once no
	// earlier stage of the run waits in the queue, or HELD_DUE_LIMIT after it came (HeldDue), so the stages go in their
	// order. A game whose own run gave way to a friend's of the same quest with the same targets follows theirs too (it
	// owns a run of it and follows the other): it holds them as any follower. The job still counts once in each game: the
	// 200 is a plain stage, the owner's taken once with its script (an assault's 40 sets 200 only in the owner's game).
	// Whether this game follows a friend's run of the quest for the holds: followed (their actors standing for its own) and
	// shared, and not this game's own run, unless ours gave way to theirs of the same quest with the same targets
	// (a_gaveWay: both runs in the book, theirs followed).
	inline bool FollowsTheirs(bool a_followed, bool a_shared, bool a_ours, bool a_gaveWay)
	{
		return a_followed && a_shared && (!a_ours || a_gaveWay);
	}

	inline bool Holds(bool a_follows, bool a_ownersStage, bool a_doneHere)
	{
		return a_follows && a_ownersStage && !a_doneHere;
	}

	// Whether a stage done here is reported under the run: an owner's stage only by the owner's game, a_owner (its own run,
	// not one it follows: a game whose run gave way to a friend's and follows it is no owner), never by a follower's (held,
	// or set by its play before the run was followed).
	inline bool ReportsStage(bool a_owner, bool a_ownersStage)
	{
		return a_owner || !a_ownersStage;
	}

	// Whether the owner's stage that came is set here without its script (the acts alone, by RadiantSync rather than the
	// queue, which drops a stage done here): this game follows the run and the stage reads done (held).
	inline bool SetsHeld(bool a_follows, bool a_ownersStage, bool a_doneHere)
	{
		return a_follows && a_ownersStage && a_doneHere;
	}

	// Whether a held stage of the owner's that came is set now (a_waited since it came): none of the run's earlier stages
	// still waits in QuestSync's queue, or it has waited HELD_DUE_LIMIT (an earlier stage that waits for ever, a scene or a
	// menu holding the queue, never keeps the owner's from being set; RadiantSync logs it).
	inline constexpr auto HELD_DUE_LIMIT = std::chrono::seconds{ 20 };
	inline bool HeldDue(std::uint16_t a_stage, std::span<const std::uint16_t> a_waiting, std::chrono::steady_clock::duration a_waited = {})
	{
		return a_waited >= HELD_DUE_LIMIT || std::ranges::none_of(a_waiting, [&](std::uint16_t a_waits) { return a_waits < a_stage; });
	}

	// What an owner's stage leaves here once it has really been set (its script in the owner's game, or the owner's set here
	// with its EACH acts, SetHeldStage): the objective its EACH acts show (the scenes' and travellers' 20: 100), or the
	// stage its script sets at once (the assaults' 40: their 200). A held stage marked done here leaves neither, and a held
	// mark is written into the save (QuestStageLayout::MarkDone sets the stage's done bit): a save made while following, then
	// loaded alone or with the run no longer followed, would keep the owner's stage done with nothing of it, so the player's
	// own play could never set it (their own robots killed, the 40 does nothing, no 200: the job stuck, DLC01PlayerOnRadiant
	// at 1). a_shows: the objective the stage's EACH acts show (kShow), if any.
	struct HeldTrace
	{
		std::uint16_t objective = 0;  // shown by the stage (0: none)
		std::uint16_t sets = 0;       // set by its script at once (0: none)
	};
	inline constexpr std::uint16_t RESCUE_STAGE = 40;  // the assaults' 40 (the attackers dead), which sets ...
	inline constexpr std::uint16_t JOB_COUNTED = 200;  // ... their 200 (CompleteRadiantQuest)
	inline HeldTrace TraceOf(std::uint16_t a_stage, std::optional<std::uint16_t> a_shows)
	{
		if (a_shows && *a_shows != 0) {
			return { .objective = *a_shows };
		}
		if (a_stage == RESCUE_STAGE) {
			return { .sets = JOB_COUNTED };
		}
		return {};
	}

	// Whether an owner's stage done here is a held mark left over (its trace missing): to be let go (its done bit cleared)
	// where the run isn't followed (after a load, the run followed no more), and taken among the holds where it is (so it is
	// let go once the run isn't). A stage with no trace known is never cleared. a_done: the quest's stages done here;
	// a_shown: its objectives shown (displayed or completed).
	inline bool HeldLeftover(const HeldTrace& a_trace, std::span<const std::uint16_t> a_done, std::span<const std::uint16_t> a_shown)
	{
		if (a_trace.objective != 0) {
			return std::ranges::find(a_shown, a_trace.objective) == a_shown.end();
		}
		if (a_trace.sets != 0) {
			return std::ranges::find(a_done, a_trace.sets) == a_done.end();
		}
		return false;
	}

	// How long after a load the leftover held marks are looked for (HeldLeftover): a save can hold a stage's fragment on its
	// Papyrus stack, which sets the trace (the 40's SetStage 200) a moment after the load.
	inline constexpr auto HELD_REPAIR_WAIT = std::chrono::seconds{ 5 };

	// ---- Preston's attacks (Entry::attack) --------------------------------------------------------

	// Whether this game shares its own run of a radiant once it is handed out here: every shared one, but an attack only
	// from the game that hosts the session (a_hosting), whose attack is the only one. A friend's own attack stays the
	// friend's, as every attack was before; on a dedicated server no game hosts, and none is shared.
	inline bool Begins(const Entry& a_entry, bool a_hosting)
	{
		return a_entry.share == Share::kShared && (!a_entry.attack || a_hosting);
	}

	// Whether our run of it counts as handed out here, to be shared (Begins): its player has been given it (an objective
	// shown, a_shown: QuestSync::PlayerStarted), or it is a death's (Entry::kill), which shows nothing at first and is the
	// death's from the moment it runs.
	inline bool Handed(const Entry& a_entry, bool a_shown)
	{
		return a_shown || a_entry.kill || a_entry.planned;
	}

	// Whether a run's fills name a player (ours, or a friend's stand-in here) as the player (Protocol::PLAYER_REF_ID):
	// only a death's, whose killer each game reads as its own player. Every other run leaves a player out, as before:
	// an older game refuses a start naming one, and an encounter's run would read the player as a target near ours.
	inline bool SendsPlayers(const Entry& a_entry)
	{
		return a_entry.kill || a_entry.planned;
	}

	// Whether a friend's run of a radiant, sent here, may be shared here: not an attack while this game hosts (only the
	// host's attack is shared; a game that sends one while this one hosts is out of step).
	inline bool Joins(const Entry& a_entry, bool a_hosting)
	{
		return !a_entry.attack || !a_hosting;
	}

	// Whether this game holds its own attack of a quest back: an attack whose run shared here is a friend's (the host's:
	// a_ours false), while the quest runs here. Out of the session (the run no longer shared) it is let go.
	inline bool HoldsAttack(const Entry* a_entry, bool a_shared, bool a_ours, bool a_running)
	{
		return a_entry && a_entry->attack && a_shared && !a_ours && a_running;
	}

	// How (WorkshopAttackScript, which every one of them has, MinRadiantOwned11's as WorkshopSynthAttackScript): its
	// TryToStartAttack, called by its own timer (ID 0, started for an hour as the player arrives, ATTACK_ARRIVED) and by
	// the quest's 120 (the settlement's defences built, a stage taken from the host), sets the attack's start (130) only
	// while its PlayerIsWaiting is false (ShouldStartAttack), and otherwise starts the timer again. So in a friend's game
	// PlayerIsWaiting is held true, and the timer is pushed out further than any wait reaches every ATTACK_TIMER_EVERY:
	// a timer due during a wait fires as it ends, with the wait's end (OnPlayerWaitStop, setting it false) in a race.
	// Nothing else starts it; the attack's damage roll (CheckResolveAttack, at 300) and StopQuestWhenAliasesUnloaded
	// (set at 130) come after it.
	inline constexpr std::string_view ATTACK_SCRIPT = "WorkshopAttackScript";
	inline constexpr std::string_view ATTACK_WAITING = "PlayerIsWaiting";
	inline constexpr std::int32_t     ATTACK_TIMER = 0;
	inline constexpr float            ATTACK_TIMER_HELD = 48.0f;  // game hours: a wait is at most 24
	inline constexpr auto             ATTACK_TIMER_EVERY = std::chrono::seconds{ 10 };
	inline constexpr float            ATTACK_TIMER_RESUMED = 1.0f;  // game hours, as CheckLocation starts it
	inline constexpr std::uint16_t    ATTACK_ARRIVED = 70;           // MinRadiantOwned01Script.CheckLocation
	inline constexpr std::uint16_t    ATTACK_DEFENDED = 120;         // the settlement's defences built
	inline constexpr std::uint16_t    ATTACK_STARTED = 130;          // WorkshopAttackScript's attackStartStage, in all six
	inline constexpr std::uint16_t    ATTACK_WON = 200;              // the attackers dead
	inline constexpr std::uint16_t    ATTACK_SETTLERS_DEAD = 290;
	inline constexpr std::uint16_t    ATTACK_RESOLVED = 300;         // the settlement's damage rolled (CheckResolveAttack)
	inline constexpr std::uint16_t    ATTACK_FAILED = 310;
	inline constexpr std::uint32_t    ATTACK_WORKSHOP_ALIAS = 9;     // Workshop: the settlement's workbench, in all six

	// The Minutemen's settlement jobs (MinRecruitQuestScript and the scripts extending it) keep whether the settlement
	// was the player's as the job began: startsOwned, set by their OnStoryScript from the workbench in their Workshop
	// alias (its actor owner is the player's NPC). The handler does nothing else with it, and no function of the script
	// reads it: the recruitment jobs' stage fragments do (MinRecruit00 to 08; tools/questscan.ps1 -StoryEvents lists the
	// readers), each as its stage is set, none at start-up (their start-up stage 10 only calls Startup):
	//   the timeout: the stages a job is offered and taken at (20, 80, 100) call SetTimeOutStatus(true) only for an
	//     owned settlement, and the script's DailyUpdate fails the job after timeoutDays only where that ran;
	//   the refusal (90; MinRecruit02's 85): an owned settlement's happiness modifier is lowered by 10;
	//   the success (400): an owned settlement's happiness modifier is raised by 10, another's set to 0.
	// A friend's run is started here with no story event, so the handler never runs and it stayed false in a settlement
	// this player owns: it is set as the handler would have, from this game's own workbench, once the start has reset the
	// script (ScriptsOwed) and before the stages of the run are set here (their fragments run here as each is set). What else the
	// handler sets comes from the event's own values, which this game never saw. The jobs for a settlement that is the
	// player's already (MinRadiantOwned*, whose scripts extend this one) get the write too, and nothing reads it there.
	// Far Harbor's two (DLC03:WorkshopRadiantOwnedScript) set it in their handler as well, and nothing reads it either:
	// not written for them.
	// How the job was given is one of those values: the owner's game sends it with the run (INTRO_*, below).
	inline constexpr std::array<std::string_view, 1> OWNED_SCRIPTS{ "MinRecruitQuestScript" };
	inline constexpr std::string_view                OWNED_VARIABLE = "startsOwned";
	inline constexpr std::string_view                OWNED_WORKSHOP = "Workshop";  // the script's ReferenceAlias property
	inline constexpr std::uint32_t                   PLAYER_NPC = 0x00000007;      // Game.GetPlayer().GetActorBase()

	// The handler's own test, on the form that owns the workbench (0: nobody, or no actor). A faction's ownership
	// (PlayerFaction's too) is not the player's here, as it isn't in the handler (GetActorOwner gives no faction).
	inline constexpr bool StartsOwned(std::uint32_t a_owner)
	{
		return a_owner == PLAYER_NPC;
	}

	// How the job was given, which the same handler keeps from the story event's first value (MinRecruitQuestScript and
	// the scripts extending it): PrestonIntroOn (1: Preston offers the job) or RadioIntroOn (2: Radio Freedom sends the
	// player). PrestonIntroOn is read by the job's daily update (a job not taken yet is shut down after its days unless
	// Preston is to offer it), by its end (FinishQuest: Preston's next job is asked for, of a player under level 10) and
	// by the Minutemen's count of jobs to hand in to him; nothing reads RadioIntroOn. A friend's game never saw the
	// event, so both stayed false there: the friend's copy of a job Preston had still to offer shut itself down. The
	// owner's game sends them with the run (Protocol::RadiantStart::intro) and the friend's game sets them in its own
	// script: as the run starts there, before its stages, and when a run it shares is sent again. The handler runs
	// after the quest is seen started and its run sent, so the owner's game reads its script again (IntroSent) and
	// sends the run again once one is set.
	//
	// Preston's is held in a friend's game only while the job is neither taken nor over there (IntroTaken), which is
	// all the daily update reads it for. Held to the end, every game of the session would ask for Preston's next job
	// (each runs the end's fragment itself) and count the job as one to hand in to its own Preston: only the owner's
	// game asks, and the friends get that job as any run of the owner's. So a friend's game remembers what it set
	// itself (IntroSet: not what its own handler set, where its own run was joined), clears Preston's as the job is
	// taken or ends there, before the stage that does it is set, and clears all it set once the run is shared there no
	// more with the job untaken (the session over, another server, a save loaded alone): the copy then shuts down after
	// its days, as a job Preston never offered does. What it set is kept in the save (Saved::intros). Whether Preston
	// was the player's companion then (PrestonWasCompanion, read by no script) is each game's own and is not sent.
	inline constexpr std::string_view INTRO_SCRIPT = "MinRecruitQuestScript";
	inline constexpr std::string_view INTRO_PRESTON = "PrestonIntroOn";
	inline constexpr std::string_view INTRO_RADIO = "RadioIntroOn";
	inline constexpr auto             INTRO_READ_EVERY = std::chrono::seconds(2);

	// The script's stages (whole-number properties, each quest's own) at which the job is taken (activeStage) or over
	// (successStage, failureStage). MinRecruitQuestScript's own are 20 (the job given: in the player's list, its timeout
	// started), 200 (the job's targets dealt with) and 300 (failed); of the recruitment jobs only MinRecruit02 changes
	// one (failureStage 250). FinishQuest, which asks for Preston's next job, is called by their 400 (set by the help
	// agreed, 100, or a stage after it, each of which sets 20 first) and by their failure stage (questscan reads the
	// properties and the stages' fragments; 1.11.240).
	inline constexpr std::array<std::string_view, 3> INTRO_STAGES{ "activeStage", "successStage", "failureStage" };
	using IntroStages = std::array<std::int32_t, 3>;

	// Whether the job is taken or over: one of the stages is one of the three. Only those: the settlement's refusal of
	// the help (90; MinRecruit02's 85) neither ends the job nor asks for the next one. Its fragment sets 20 as its first
	// call, then lowers the settlement's happiness, starts the timeout without resetting it and makes the settlers
	// disappointed; the job goes on, to be helped later or to fail at its timeout. So it counts as taken as its own 20
	// is set, and Preston's offer is cleared there by then (the take came first) or within the poll. A stage the
	// script leaves at 0 or below is none.
	inline bool IntroTaken(const IntroStages& a_marks, std::span<const std::uint16_t> a_stages)
	{
		return std::ranges::any_of(a_stages, [&](std::uint16_t a_stage) {
			return std::ranges::any_of(a_marks, [&](std::int32_t a_mark) { return a_mark > 0 && a_mark == static_cast<std::int32_t>(a_stage); });
		});
	}

	// Whether the three can tell when the job is taken or over: each a stage above 0. A script that leaves one at 0 or
	// below would never clear Preston's offer at it, so it is not set, as where they can't be read.
	inline bool IntroMarksUsable(const IntroStages& a_marks)
	{
		return std::ranges::all_of(a_marks, [](std::int32_t a_mark) { return a_mark > 0; });
	}

	inline constexpr std::uint8_t Intro(bool a_preston, bool a_radio)
	{
		return static_cast<std::uint8_t>((a_preston ? Protocol::RADIANT_INTRO_PRESTON : 0) | (a_radio ? Protocol::RADIANT_INTRO_RADIO : 0));
	}

	// Those of the owner's that a friend's game sets in its own script: the ones it doesn't hold already, and Preston's
	// only for a job neither taken nor over there (a_taken: IntroTaken of the stages done there and of those about to
	// be set there with the run).
	inline constexpr std::uint8_t IntroToSet(std::uint8_t a_theirs, std::uint8_t a_ours, bool a_taken = false)
	{
		return static_cast<std::uint8_t>(a_theirs & ~a_ours & (a_taken ? Protocol::RADIANT_INTRO_RADIO : Protocol::RADIANT_INTRO_MASK));
	}

	// For the log.
	inline constexpr std::string_view IntroText(std::uint8_t a_intro)
	{
		switch (a_intro & Protocol::RADIANT_INTRO_MASK) {
		case Protocol::RADIANT_INTRO_PRESTON:
			return "Preston";
		case Protocol::RADIANT_INTRO_RADIO:
			return "Radio Freedom";
		case Protocol::RADIANT_INTRO_MASK:
			return "Preston and Radio Freedom";
		default:
			return "neither Preston nor Radio Freedom";
		}
	}

	// What a friend's game set of how a job was given, with the script's three stages as read then: a save's.
	struct IntroKept
	{
		std::uint32_t quest = 0;
		std::uint8_t  set = 0;
		IntroStages   marks{};

		bool operator==(const IntroKept&) const = default;
	};
	inline constexpr std::size_t MAX_SAVED_INTROS = 32;  // the Minutemen's settlement jobs are fewer

	// What this game set itself of how friends' jobs were given, by quest: what it clears again, and nothing else (what
	// its own handler set is its own).
	class IntroSet
	{
	public:
		void Set(std::uint32_t a_quest, std::uint8_t a_bits, const IntroStages& a_marks)
		{
			const auto bits = static_cast<std::uint8_t>(a_bits & Protocol::RADIANT_INTRO_MASK);
			if (bits == 0) {
				return;
			}
			auto& entry = kept[a_quest];
			entry.set = static_cast<std::uint8_t>(entry.set | bits);
			entry.marks = a_marks;
		}

		// The job is taken or over here (one of a_stages is one of its three): Preston's is to be cleared if this game
		// set it (returned), and the quest is remembered no more (Radio Freedom's stays as set: nothing reads it).
		[[nodiscard]] std::uint8_t Taken(std::uint32_t a_quest, std::span<const std::uint16_t> a_stages)
		{
			const auto it = kept.find(a_quest);
			if (it == kept.end() || !IntroTaken(it->second.marks, a_stages)) {
				return 0;
			}
			const auto clear = static_cast<std::uint8_t>(it->second.set & Protocol::RADIANT_INTRO_PRESTON);
			kept.erase(it);
			return clear;
		}

		// The run is shared here no more with the job untaken: all this game set is to be cleared (returned).
		[[nodiscard]] std::uint8_t Release(std::uint32_t a_quest)
		{
			const auto it = kept.find(a_quest);
			if (it == kept.end()) {
				return 0;
			}
			const auto clear = it->second.set;
			kept.erase(it);
			return clear;
		}

		// The quest stopped: its script starts anew with its next run.
		void Forget(std::uint32_t a_quest) { kept.erase(a_quest); }
		void Clear() { kept.clear(); }

		[[nodiscard]] std::uint8_t Of(std::uint32_t a_quest) const
		{
			const auto it = kept.find(a_quest);
			return it == kept.end() ? std::uint8_t{ 0 } : it->second.set;
		}

		[[nodiscard]] bool        Empty() const { return kept.empty(); }
		[[nodiscard]] std::size_t Size() const { return kept.size(); }

		[[nodiscard]] std::vector<std::uint32_t> Quests() const
		{
			std::vector<std::uint32_t> out;
			out.reserve(kept.size());
			for (const auto& item : kept) {
				out.push_back(item.first);
			}
			return out;
		}

		[[nodiscard]] std::vector<IntroKept> Save() const
		{
			std::vector<IntroKept> out;
			for (const auto& [quest, entry] : kept) {
				if (out.size() >= MAX_SAVED_INTROS) {
					break;
				}
				out.push_back(IntroKept{ quest, entry.set, entry.marks });
			}
			return out;
		}

		// A loaded world's: its scripts hold what its record says, and nothing of the world before it.
		void Load(std::span<const IntroKept> a_saved)
		{
			kept.clear();
			for (const auto& saved : a_saved) {
				Set(saved.quest, saved.set, saved.marks);
			}
		}

	private:
		struct Entry
		{
			std::uint8_t set = 0;
			IntroStages  marks{};
		};
		std::map<std::uint32_t, Entry> kept;
	};

	// Our runs of such quests, each with how it was given as last sent: those sent with nothing so far are read again
	// every INTRO_READ_EVERY (Due), and a run whose script says otherwise by then is sent again (Changed, then Sent).
	// Once one is set nothing is read any more: the handler runs once.
	class IntroSent
	{
	public:
		using Time = std::chrono::steady_clock::time_point;

		void Sent(std::uint32_t a_quest, std::uint8_t a_intro) { sent[a_quest] = a_intro; }
		void Forget(std::uint32_t a_quest) { sent.erase(a_quest); }

		void Clear()
		{
			sent.clear();
			next = {};
		}

		[[nodiscard]] std::vector<std::uint32_t> Due(Time a_now)
		{
			std::vector<std::uint32_t> out;
			if (a_now < next) {
				return out;
			}
			next = a_now + INTRO_READ_EVERY;
			for (const auto& [quest, intro] : sent) {
				if (intro == 0) {
					out.push_back(quest);
				}
			}
			return out;
		}

		[[nodiscard]] bool Changed(std::uint32_t a_quest, std::uint8_t a_intro) const
		{
			const auto it = sent.find(a_quest);
			return it != sent.end() && it->second != a_intro;
		}

		[[nodiscard]] std::size_t Size() const { return sent.size(); }

	private:
		std::map<std::uint32_t, std::uint8_t> sent;
		Time                                  next{};
	};

	// Whether a quest's attack is begun or over by its stages done here: this game's own start (130), or an end of it,
	// this game's own or the host's taken here (the attackers dead, the settlers dead, the damage rolled, the attack
	// failed).
	inline bool AttackBegun(std::span<const std::uint16_t> a_done)
	{
		return std::ranges::any_of(a_done, [](std::uint16_t a_stage) {
			return a_stage == ATTACK_STARTED || a_stage == ATTACK_WON || a_stage == ATTACK_SETTLERS_DEAD || a_stage == ATTACK_RESOLVED || a_stage == ATTACK_FAILED;
		});
	}

	// Whether a held attack's clock starts again as the hold ends (the session over, the quest still running here, now
	// the player's own): when it would be running in a game of one, the player arrived or the settlement's defences built,
	// and the attack neither begun nor over. Otherwise the game starts it as it would (the player arriving), and one the
	// host already defended or lost (its 200, 290 or 310 taken here, the session over before the turn-in) is never fought
	// again here.
	inline bool ResumesAttackClock(std::span<const std::uint16_t> a_done)
	{
		const auto done = [&](std::uint16_t a_stage) { return std::ranges::find(a_done, a_stage) != a_done.end(); };
		return (done(ATTACK_ARRIVED) || done(ATTACK_DEFENDED)) && !AttackBegun(a_done);
	}

	// What becomes of the attack's timer as an attack is let go (RadiantSync's LetAttackGo).
	enum class AttackClock : std::uint8_t
	{
		kLeft,       // not a held attack: nothing is touched
		kResumed,    // started again for ATTACK_TIMER_RESUMED
		kCancelled,  // cancelled (the script's CancelTimerGameTime)
	};

	// An attack no longer held (its run no longer shared here, its quest stopped, or a loaded world's): a_held, this game
	// held it until now; a_waiting, its script's PlayerIsWaiting is set; a_running, the quest runs; a_done, its stages.
	// One this game held is let go whatever PlayerIsWaiting says (a wait that just ended cleared it, the hold's timer
	// still pending); a loaded world's only where PlayerIsWaiting is set, which only a hold leaves in a save (none is
	// made during a wait). The hold's timer (ATTACK_TIMER_HELD, pushed out while it was held, in a game whose player never
	// arrived too) is never left running: started again for an hour where the clock resumes, cancelled everywhere else.
	// Left pending it would fire up to 48 game hours later with PlayerIsWaiting clear and set the attack's 130: on a job
	// turned in since (a SetStage on a stopped quest starts it again), on one the host already ended, or before the
	// player ever arrived; and a save would carry it.
	inline AttackClock LetGo(bool a_held, bool a_waiting, bool a_running, std::span<const std::uint16_t> a_done)
	{
		if (!a_held && !a_waiting) {
			return AttackClock::kLeft;
		}
		return a_running && ResumesAttackClock(a_done) ? AttackClock::kResumed : AttackClock::kCancelled;
	}

	// The job's settlers (Preston's attacks; REScript's DeadCountGroups, the group whose StageToSet is ATTACK_SETTLERS_DEAD,
	// index 1 in all six): every death of the settlement's settlers in this game counts (IncrementDeadCount), and once the
	// count reaches the group's size (this game's own SettlementNPCs at the start) the script sets 290, then 300 and 310: the
	// job failed and stopped. In a friend's game whose attack is held that count is this game's own, not the host's: its
	// settlers the host's game lacks (made in this game alone) can die there while the host's job goes on, and the two games
	// would end differently. So while the attack is held the group's size is raised by ATTACK_SETTLERS_HELD (the script's own
	// AdjustDeadCounts, which can't reach it), and as it is let go lowered back to what it was: the host's 290 is the one
	// taken. A size at or over ATTACK_SETTLERS_HELD is held (no settlement has that many), so a save made while held, loaded
	// alone, gives it back as its hold is let go.
	inline constexpr std::string_view RE_SCRIPT = "REScript";
	inline constexpr std::string_view RE_DEAD_GROUPS = "DeadCountGroups";
	inline constexpr std::int32_t     ATTACK_SETTLERS_HELD = 10000;

	[[nodiscard]] constexpr bool IsSettlersHeld(std::int32_t a_size)
	{
		return a_size >= ATTACK_SETTLERS_HELD;
	}

	// The group's size held (a_hold) or given back: raised once (a held size is left as it is), or lowered to what it was
	// (every raise taken off, however many a hold made: two raises a call apart give back the same). Never negative.
	[[nodiscard]] constexpr std::int32_t SettlersHeldSize(std::int32_t a_size, bool a_hold)
	{
		const auto size = a_size < 0 ? 0 : a_size;
		if (a_hold) {
			return IsSettlersHeld(size) ? size : size + ATTACK_SETTLERS_HELD;
		}
		return size % ATTACK_SETTLERS_HELD;
	}

	// How a held size is given back as the hold is let go: through the script's own AdjustDeadCounts (which sets 290 if this
	// game's own settlers are all dead by then: right for the game of one the job is now) only while the job runs and its
	// attack neither began nor ended here (a_done); on a stopped quest a SetStage would start it again, and on an ended
	// attack it would fail a job already won or lost, so there the size alone is written back.
	[[nodiscard]] inline bool SettlersRecheck(bool a_running, std::span<const std::uint16_t> a_done)
	{
		return a_running && !AttackBegun(a_done);
	}

	// What a hold let go does with the job's settlers. The raise is a script call the VM runs a frame or so later, so a hold
	// let go before it ran would read a size not yet raised, give nothing back, and the raise would then land for good:
	// the settlers are given back only once no raise of this game's is still queued (a_raiseQueued), and then only a held
	// size (a_sizeHeld; one the VM cancelled the raise of has nothing to give back).
	enum class SettlersGiveBack : std::uint8_t
	{
		kNothing,     // no raise queued and the size isn't held
		kNow,         // the size is held: given back now
		kAfterRaise,  // this game's raise is still queued: given back once it has run (or the VM cancelled it)
	};

	[[nodiscard]] constexpr SettlersGiveBack GiveBackSettlers(bool a_raiseQueued, bool a_sizeHeld)
	{
		if (a_raiseQueued) {
			return SettlersGiveBack::kAfterRaise;
		}
		return a_sizeHeld ? SettlersGiveBack::kNow : SettlersGiveBack::kNothing;
	}

	// Whether the host's run of a quest that runs here already with the same targets is shared here (a_done: this game's
	// stages of it): not an attack this game's own has begun. Its 130 is never taken from a friend (UNTAKEN), so one done
	// here is this game's own start: its attackers are out, the hold would hold nothing, and the host's copies would be a
	// second wave at the same settlement. Each player's own then, as every attack was before.
	inline bool JoinsRunning(const Entry& a_entry, std::span<const std::uint16_t> a_done)
	{
		return !a_entry.attack || std::ranges::find(a_done, ATTACK_STARTED) == a_done.end();
	}

	// ---- The Railroad's jobs on offer ---------------------------------------------------------------

	// RRQuestsAvailable (Fallout4.esm): the Railroad's jobs on offer at HQ, which the Drummer Boy and the others there
	// speak of. A job's offer counts one in (Mod +1) and the job taken counts it off (Mod -1), so a run stopped between
	// the two would leave it one too high for good.
	inline constexpr std::uint32_t RR_QUESTS_AVAILABLE = 0x0016C2A1;

	// When a job's offer counts it: always, or by another global's value then (one that can't change while it is on offer).
	enum class Counted : std::uint8_t
	{
		kAlways,
		kIfPositive,  // the global is above 0
		kIfZero,      // the global is 0
	};

	struct Offer
	{
		std::uint32_t quest;
		std::uint16_t offered;  // the stage that counts it in
		std::uint16_t taken;    // the stage that counts it off
		Counted       counted = Counted::kAlways;
		std::uint32_t global = 0;  // the global kIfPositive and kIfZero read
	};

	// Read off their fragments (the offer's Mod +1, the take's Mod -1, under the same condition).
	inline constexpr std::array OFFERS{
		Offer{ 0x000B926B, 50, 100, Counted::kIfPositive, 0x000E1685 },  // Jackpot: once done before (RRR03Completed)
		Offer{ 0x000B26C2, 50, 75 },                                      // Mercer Safehouse (its 100 and its 300 set 75)
		Offer{ 0x000B926A, 50, 100, Counted::kIfZero, 0x000A59AC },      // Weathervane: while no MILA is placed (RRR05MILAsPlaced)
		Offer{ 0x00186C79, 50, 100 },                                     // Variable Removal
		Offer{ 0x0013A33D, 50, 75 },                                      // To the Mattresses (its 100 sets 75)
		Offer{ 0x00145F1A, 50, 100 },                                     // Lost Soul
		Offer{ 0x0014A34A, 50, 100 },                                     // A Clean Equation
	};

	inline const Offer* OfferOf(std::uint32_t a_quest)
	{
		const auto it = std::ranges::find(OFFERS, a_quest, &Offer::quest);
		return it != OFFERS.end() ? &*it : nullptr;
	}

	// Whether this game's run of a quest, stopped now with a_done its stages done, leaves its offer counted in
	// RRQuestsAvailable (a_value: the offer's condition global now): counted in, and not off yet.
	inline bool LeavesCounted(std::uint32_t a_quest, std::span<const std::uint16_t> a_done, float a_value)
	{
		const auto offer = OfferOf(a_quest);
		if (!offer || std::ranges::find(a_done, offer->offered) == a_done.end() || std::ranges::find(a_done, offer->taken) != a_done.end()) {
			return false;
		}
		switch (offer->counted) {
		case Counted::kIfPositive:
			return a_value > 0.0f;
		case Counted::kIfZero:
			return a_value == 0.0f;
		default:
			return true;
		}
	}

	// A friend's run of a quest that runs here with other targets: whether this game's run is stopped for theirs. Only one
	// the book doesn't know (no run shared here, ours or a friend's), that this player hasn't been given (a_given: an
	// objective shown), of a quest that may be (Entry::replace) and can run again (a_runOnce: the quest's own flag).
	// By the radiant's row, of any file (RadiantSync looks it up by file: EntryOf): Nuka-World's gang jobs are replaced too.
	inline bool Replaces(const Entry& a_entry, bool a_known, bool a_given, bool a_runOnce)
	{
		return a_entry.share == Share::kShared && a_entry.replace && !a_known && !a_given && !a_runOnce;
	}

	inline bool Replaces(std::uint32_t a_quest, bool a_known, bool a_given, bool a_runOnce)
	{
		const auto entry = Find(0, a_quest);  // Fallout4.esm's only (see above)
		return entry && Replaces(*entry, a_known, a_given, a_runOnce);
	}

	// ---- Fills ------------------------------------------------------------------------------------

	enum class Kind : std::uint8_t
	{
		kRef = 0,  // a reference alias (a collection's members aren't matched: they come from the others)
		kLoc = 1,  // a location alias
	};

	// How an alias is filled when its quest starts.
	enum class Fill : std::uint8_t
	{
		kSource,    // by its conditions or the start's event: each game picks its own, so it is forced to the friend's
		kByOthers,  // pushed in by other aliases as they fill ("forced by aliases": the quest's Workshop); forced too where it can be
		kFixed,     // the same in every game: a forced reference or location, a unique actor, another quest's alias
		kDerived,   // from another alias (its location's boss, map marker), near one, or made at runtime: follows the rest; forced
		            // too where it can be (MakePlan), never a reason to fall back
	};

	// An alias as the game files it.
	// How an alias of a planned job counts: one of the plan's picks as each game's own pick, which a friend's run is
	// started with or not at all, every other as one left to this game.
	constexpr Fill PlannedFill(Fill a_fill, bool a_picked)
	{
		return a_picked ? Fill::kSource : a_fill == Fill::kFixed ? Fill::kFixed : Fill::kDerived;
	}

	struct Alias
	{
		std::uint32_t    id = 0;
		Kind             kind = Kind::kRef;
		Fill             fill = Fill::kDerived;
		bool             optional = false;
		std::string_view name;
	};

	// Aliases' flags (BGSBaseAlias::FLAGS): optional, filled by other aliases, may take a reference another quest reserves.
	inline constexpr std::uint32_t ALIAS_OPTIONAL = 1u << 1;
	inline constexpr std::uint32_t ALIAS_BY_OTHERS = 1u << 11;
	inline constexpr std::uint32_t ALIAS_ALLOW_RESERVED = 1u << 9;

	// A forced alias's flags for a friend's start: no longer filled by the others, and, only where its conditions are lifted
	// (an optional pick that follows this game's state: a settlement owned here and not there), allowed a reference another
	// quest of this game reserves. A needed alias keeps the reservations: a target a story or companion quest holds here
	// fails the start, and the run stays each player's own.
	constexpr std::uint32_t ForcedFlags(std::uint32_t a_flags, bool a_lifted)
	{
		return (a_flags & ~ALIAS_BY_OTHERS) | (a_lifted ? ALIAS_ALLOW_RESERVED : 0u);
	}

	inline constexpr std::uint32_t ALIAS_ALLOW_REUSE = 1u << 3;
	inline constexpr std::uint32_t ALIAS_ALLOW_DEAD = 1u << 4;
	inline constexpr std::uint32_t ALIAS_ALLOW_DISABLED = 1u << 7;
	inline constexpr std::uint32_t ALIAS_ALLOW_DESTROYED = 1u << 12;

	// The flags for a friend's start of an alias whose friend's pick the game takes from its place (Take, PlacePick). The place's
	// list leaves out what is dead, disabled or destroyed here (+67AD80, ID 2207884), and the fill what another alias of the same run
	// holds (+6783D0, ID 2207852). A reference forced into an alias is asked none of that (+675D60, ID 2207851, fill type 1): the
	// friend's game has judged it. So neither is this one, loaded here or not. Reservations count as for a forced one (ForcedFlags).
	constexpr std::uint32_t TakenFlags(std::uint32_t a_flags, bool a_lifted)
	{
		return (a_flags & ~ALIAS_BY_OTHERS) | ALIAS_ALLOW_REUSE | ALIAS_ALLOW_DEAD | ALIAS_ALLOW_DISABLED | ALIAS_ALLOW_DESTROYED | (a_lifted ? ALIAS_ALLOW_RESERVED : 0u);
	}

	// Whether a forced alias's own conditions are lifted for a friend's start (put back with the rest): an optional pick
	// that follows this game's state (above), and every alias forced for a Rogue Robot run (TRIGGERED: a_triggered). Those
	// are picked by conditions that read the owner's player: TRIGGER is an RETrigger box in the Commonwealth over 5000
	// units from that player as the job was handed out (GetInWorldspace, GetIsID, GetDistance, HasKeyword), the markers,
	// objects and patrol points are the ones linked near it, and the robot and its victims are made by the start (their
	// copies forced here). In the friend's game its player stands elsewhere, often at that box, so the box's own
	// conditions fail and so does the start, every time: the run stayed each player's own (the rig, 2026-11-28). The
	// owner's game has judged them; this game takes its picks as they are. Reservations are kept as for any needed alias
	// (ForcedFlags): a pick another quest of this game holds still fails the start.
	constexpr bool LiftsConditions(bool a_optional, bool a_triggered)
	{
		return a_optional || a_triggered;
	}

	// ---- Loosened on a failed start ----------------------------------------------------------------
	//
	// A friend's run whose start here failed only because the game couldn't fill an alias it needs, where that alias is
	// one this game can't force (Plan::unforced: the host's Preston defend run names the host's settler as its
	// SettlementSpokesman, pushed in from SettlementBoss or SettlementLeader, and a friend's game with no settler of its
	// own there has no boss to push in), is started once more with those aliases made optional for that start (put back
	// after, as every forced definition is): the run then runs here with them empty, its stages the owner's. Only a start
	// that fails without it is asked again, so nothing that starts now changes. The attacks' only use of the spokesman is
	// their stage 80, which checks it for None (MinRadiantOwned01, 04_BOS, 05, 08, 09 and 11, read 1.11.240).
	// RadiantSync::StartWithEvent loosens the aliases its caller names so too (EncounterRuns: a followed encounter's
	// alias the owner filled with what this game can't name).

	// An alias's flags for a loosened start: optional (may stay empty), the rest as they are.
	constexpr std::uint32_t LoosenedFlags(std::uint32_t a_flags)
	{
		return a_flags | ALIAS_OPTIONAL;
	}

	// The aliases a start that failed on a fill (QuestStart::Result::noFill) is asked again with loosened: of a_candidates
	// (Plan::unforced, or what the caller names), the quest's aliases that must fill (an optional one isn't why it failed),
	// each once, in a_candidates' order. Empty: nothing to loosen, the start isn't asked again.
	inline std::vector<std::uint32_t> LoosenOnRetry(std::span<const std::uint32_t> a_candidates, std::span<const Alias> a_aliases)
	{
		std::vector<std::uint32_t> out;
		for (const auto id : a_candidates) {
			const auto alias = std::ranges::find(a_aliases, id, &Alias::id);
			if (alias != a_aliases.end() && !alias->optional && std::ranges::find(out, id) == out.end()) {
				out.push_back(id);
			}
		}
		return out;
	}

	// Whether a start is asked again with a_loosen (LoosenOnRetry) loosened: it failed because an alias couldn't fill
	// (a_noFill), there is something to loosen, and the quest can be started now (a_startable: QuestStart::Judge says
	// kStart, as after the engine cleared what it had filled).
	constexpr bool RetriesLoosened(bool a_noFill, std::size_t a_loosen, bool a_startable)
	{
		return a_noFill && a_loosen != 0 && a_startable;
	}

	// How a reference alias is filled, by BGSRefAlias::FILL_TYPE: 0 conditions, 1 forced, 2 from another alias, 3
	// from the start's event, 4 made at runtime, 5 another quest's alias, 6 a unique actor, 7 near another alias.
	inline Fill RefFill(std::uint16_t a_fillType, std::uint32_t a_flags)
	{
		if (a_flags & ALIAS_BY_OTHERS) {
			return Fill::kByOthers;
		}
		switch (a_fillType) {
		case 0:
		case 3:
			return Fill::kSource;
		case 1:
		case 5:
		case 6:
			return Fill::kFixed;
		default:
			return Fill::kDerived;
		}
	}

	// How a location alias is filled, by its fill type (read off the game's own: 0 conditions, 1 a forced location, 2
	// from another alias, 3 from the start's event, 4 another quest's alias).
	inline Fill LocFill(std::uint16_t a_fillType, std::uint32_t a_flags)
	{
		if (a_flags & ALIAS_BY_OTHERS) {
			return Fill::kByOthers;
		}
		switch (a_fillType) {
		case 0:
		case 3:
			return Fill::kSource;
		case 1:
		case 4:
			return Fill::kFixed;
		default:
			return Fill::kDerived;
		}
	}

	// An alias forced to a fill of this game's for the start (form 0: left empty).
	struct Force
	{
		std::uint32_t alias = 0;
		Kind          kind = Kind::kRef;
		std::uint32_t form = 0;

		bool operator==(const Force&) const = default;
	};

	// How this game starts a friend's run: the aliases to force, or why it can't (fallback set: the run stays each
	// player's own).
	// A reference alias the game fills from the friend's place itself, with theirs, which isn't in memory here (PlacePick).
	struct Take
	{
		bool operator==(const Take&) const = default;

		std::uint32_t alias = 0;
		std::uint32_t form = 0;
		// Theirs or none: a pick the run stands or falls with. Of any other, theirs where the place's own list still has it free,
		// and otherwise one of the game's own choosing, as without this.
		bool          only = false;
	};

	// A friend's pick that isn't loaded here: whether the game can take it from its place all the same.
	enum class InPlace : std::uint8_t
	{
		kNoPlace,    // the alias isn't filled from a place, or from one that isn't known here
		kNotListed,  // it is, and that place hasn't the reference in its own list
		kListed,
	};

	struct Plan
	{
		std::vector<Force>         forces;
		std::string                fallback;
		// Reference aliases that follow the others whose friend's fill this game didn't have loaded at the start (a settler of a
		// settlement far away): left to the aliases they follow, and only noted if they differ once it runs (Compare).
		std::vector<std::uint32_t> unforced;
		// References that aren't in memory here, but that the friend's place has in its own list: a marker of a place this game
		// hasn't loaded. The game takes them from that list itself, as the friend's did, the very same ones. One that follows the
		// others (a place's boss, its map marker) is in unforced as well.
		std::vector<Take>          fromPlace;
		// With a fallback: whether it can never be otherwise in this game (RadiantWaits). A location and a quest's aliases are in
		// the game's files, all in memory. A reference may only not be loaded, and a place empty in the friend's game may fill.
		bool                       never = false;

		[[nodiscard]] bool Ok() const { return fallback.empty(); }
	};

	// ---- A settlement held here by a job of ours the player was never given -----------------------------
	//
	// Each game's story manager rolls its own settlement jobs, and one it rolls is often never handed out: no objective
	// shown, its player never told (Far Harbor's Deadliest Catch, a trapper attack let run to its own end). Such a run still
	// holds its settlement: its workshop and location sit in aliases that reserve them (flag 1), and a friend's run at that
	// settlement needs both in aliases that reserve them too, which a forced alias keeps (ForcedFlags). So the friend's
	// run never started here, whatever settlement job it was (the rig, 2026-12-02: the host's Far Harbor attack at Dalton
	// Farm, held in the friend's game by its own untold Deadliest Catch there). A run of ours that holds a target of
	// theirs gives way only where nothing of it was the player's: a shared radiant (RADIANTS) of this game's own, never
	// given (no objective shown, never sent), not a friend's run followed nor one starting here. It is stopped, and
	// theirs started once it has (the game rolls new jobs of its own later). Any other holder (a job the player was given,
	// a friend's run, a story or companion quest) keeps it, and theirs stays each player's own, as before.
	inline constexpr std::uint32_t ALIAS_RESERVES = 1u << 0;

	// Whether a run here holds a target of a friend's run: a reference or location it holds in an alias that reserves
	// it (a_reserved) that their run forces here (a_theirs).
	inline bool HoldsTargetOf(std::span<const Force> a_theirs, std::span<const Force> a_reserved)
	{
		return std::ranges::any_of(a_reserved, [&](const Force& a_held) {
			return a_held.form != 0 && std::ranges::any_of(a_theirs, [&](const Force& a_force) { return a_force.kind == a_held.kind && a_force.form == a_held.form; });
		});
	}

	// Whether a friend's pick forced into an alias with these flags fails where another quest here reserves it: a needed
	// alias that doesn't take a reserved one (an optional alias takes one for the start: ForcedFlags).
	constexpr bool ReservationBlocks(std::uint32_t a_flags)
	{
		return !(a_flags & ALIAS_OPTIONAL) && !(a_flags & ALIAS_ALLOW_RESERVED);
	}

	// What a run here that holds a target of a friend's run is (above).
	struct HolderFacts
	{
		bool shared = false;    // shared in the session (ours handed out and sent, or a friend's we follow)
		bool starting = false;  // a friend's run of it starting here
		bool told = false;      // its player has been given it (an objective shown: QuestSync::PlayerStarted)
	};

	// Whether it gives way to the friend's run (stopped, theirs started after): only a job of ours never given.
	constexpr bool HolderYields(const HolderFacts& a_facts)
	{
		return !a_facts.shared && !a_facts.starting && !a_facts.told;
	}

	inline const Protocol::RadiantFill* FillFor(std::span<const Protocol::RadiantFill> a_fills, const Alias& a_alias)
	{
		const auto it = std::ranges::find_if(a_fills, [&](const Protocol::RadiantFill& a_fill) { return a_fill.alias == a_alias.id && a_fill.kind == static_cast<std::uint8_t>(a_alias.kind); });
		return it != a_fills.end() ? &*it : nullptr;
	}

	inline std::string Why(const Alias& a_alias, std::uint32_t a_form)
	{
		if (a_alias.kind == Kind::kLoc) {
			return std::format("'{}' is the location {:08X}, which this game doesn't have", a_alias.name, a_form);
		}
		if (a_form == Protocol::RADIANT_UNSHARED_REF) {
			return std::format("'{}' is an NPC the friend's game made at runtime, which the session doesn't share", a_alias.name);
		}
		if (Protocol::IsSpawnRef(a_form)) {
			return std::format("'{}' is an NPC the friend's game made at runtime ({:08X}) that this game has no copy of", a_alias.name, a_form);
		}
		return std::format("'{}' is {:08X}, which this game doesn't have (or not loaded)", a_alias.name, a_form);
	}

	// The fills the friend's game picked for the aliases that each game picks for itself, as this game's: a_resolve(kind,
	// form) gives this game's form for theirs (the same plugin reference or location if it is here, our NPC under a
	// spawn id) or nothing. The ones pushed in by other aliases, or that follow from others, are forced too where they can
	// be (a settlement has two settlers with its boss's location reference type, and each game may take either; the boss is
	// then pushed into the spokesman), and otherwise left to the aliases they follow, as in the friend's game. Every fill
	// they sent must be one of this quest's aliases (their game's files and ours are the same).
	// a_listed(alias, form): whether the alias is filled from a place, and the friend's place has the reference in its own list.
	template <class Resolve, class Listed>
	Plan MakePlan(std::span<const Alias> a_aliases, std::span<const Protocol::RadiantFill> a_fills, Resolve&& a_resolve, Listed&& a_listed)
	{
		Plan plan;
		for (const auto& fill : a_fills) {
			const auto known = std::ranges::any_of(a_aliases, [&](const Alias& a_alias) { return a_alias.id == fill.alias && static_cast<std::uint8_t>(a_alias.kind) == fill.kind; });
			if (!known) {
				plan.fallback = std::format("the friend's quest has an alias {} this game's hasn't", fill.alias);
				plan.never = true;
				return plan;
			}
		}
		for (const auto& alias : a_aliases) {
			if (alias.fill == Fill::kFixed) {
				continue;
			}
			const auto          fill = FillFor(a_fills, alias);
			const std::uint32_t form = fill ? fill->form : 0;
			if (form == 0) {
				if (alias.fill != Fill::kSource) {
					continue;
				}
				if (!alias.optional) {
					plan.fallback = std::format("'{}' is empty in the friend's game", alias.name);
					return plan;
				}
				plan.forces.push_back({ alias.id, alias.kind, 0 });
				continue;
			}
			const std::optional<std::uint32_t> local = a_resolve(alias.kind, form);
			if (!local || *local == 0) {
				const bool pick = alias.fill == Fill::kSource;
				const bool listed = alias.kind == Kind::kRef && form != Protocol::RADIANT_UNSHARED_REF && !Protocol::IsSpawnRef(form) && a_listed(alias.id, form);
				if (listed) {
					plan.fromPlace.push_back({ alias.id, form, pick });
				}
				if (listed && pick) {
					continue;
				}
				if (!pick) {
					if (alias.kind == Kind::kRef) {
						plan.unforced.push_back(alias.id);
					}
					continue;
				}
				plan.fallback = Why(alias, form);
				plan.never = alias.kind == Kind::kLoc;
				return plan;
			}
			plan.forces.push_back({ alias.id, alias.kind, *local });
		}
		return plan;
	}

	template <class Resolve>
	Plan MakePlan(std::span<const Alias> a_aliases, std::span<const Protocol::RadiantFill> a_fills, Resolve&& a_resolve)
	{
		return MakePlan(a_aliases, a_fills, a_resolve, [](std::uint32_t, std::uint32_t) { return false; });
	}

	// A fill this game has that the friend's doesn't.
	struct Mismatch
	{
		std::uint32_t    alias = 0;
		std::string_view name;
		bool             decisive = false;  // one each game picks for itself: the targets differ
		std::uint32_t    theirs = 0;        // as this game's form (0: empty)
		std::uint32_t    ours = 0;
	};

	// The friend's fill as this game's form, for an alias that holds a_ours here. A placed reference that isn't loaded can stand in
	// an alias and still not be found by its id: the game makes a stand-in with that id, which its list of forms leaves out until the
	// real one is read (PlacePickRules.h). The alias holding the very id is told first, so that it is no other target.
	template <class Resolve>
	std::optional<std::uint32_t> TheirsHere(Kind a_kind, std::uint32_t a_form, std::uint32_t a_ours, Resolve&& a_resolve)
	{
		const bool sameEverywhere = a_form != 0 && a_form != Protocol::RADIANT_UNSHARED_REF && !Protocol::IsSpawnRef(a_form);
		return sameEverywhere && a_form == a_ours ? std::optional{ a_form } : a_resolve(a_kind, a_form);
	}

	// The target that a quest's optional picks push into another alias as they fill, held the same in both games. Finch
	// Farm's Out of the Fire (DN121) and Graygarden's Troubled Waters (DN151) each file two ways to their settlement's
	// workbench, FoundWorkshop (its conditions: not owned yet, few jobs running) and EventWorkshop (the start's event, which
	// only the quest's own change-of-location start passes), and both push it into Workshop ("Force Into Alias When
	// Filled", read at the alias's load, +61F7E0, ID 2206440). Which of the two filled says how each game came to the job,
	// not where it is. So such a pick that is empty in one game, and in the other holds what an alias filled by others
	// holds in both games, is no other target. a_pick is the one that isn't empty, as this game's form.
	template <class Resolve, class Here>
	bool OnlyAnotherWayIn(std::span<const Alias> a_aliases, std::span<const Protocol::RadiantFill> a_fills, const Alias& a_alias, std::uint32_t a_pick, Resolve&& a_resolve, Here&& a_here)
	{
		if (a_alias.fill != Fill::kSource || !a_alias.optional || a_pick == 0) {
			return false;
		}
		return std::ranges::any_of(a_aliases, [&](const Alias& a_other) {
			if (a_other.kind != a_alias.kind || a_other.fill != Fill::kByOthers || a_here(a_other.kind, a_other.id) != a_pick) {
				return false;
			}
			const auto fill = FillFor(a_fills, a_other);
			if (!fill || fill->form == 0) {
				return false;
			}
			const std::optional<std::uint32_t> local = TheirsHere(a_other.kind, fill->form, a_pick, a_resolve);
			return local && *local == a_pick;
		});
	}

	// After the start, or for a quest that already runs here: the fills of this game (a_here(kind, alias), 0 when empty)
	// that differ from the friend's. Only those this game can name (a fill made at runtime in each game is each game's).
	// a_unforced: after a start, the plan's (Plan::unforced): one of them that differs while a place of the run is the
	// friend's is another settler of the same place, only noted.
	template <class Resolve, class Here>
	std::vector<Mismatch> Compare(std::span<const Alias> a_aliases, std::span<const Protocol::RadiantFill> a_fills, Resolve&& a_resolve, Here&& a_here,
		std::span<const std::uint32_t> a_unforced = {})
	{
		const bool samePlace = std::ranges::any_of(a_aliases, [&](const Alias& a_alias) {
			const auto fill = FillFor(a_fills, a_alias);
			if (a_alias.kind != Kind::kLoc || !fill || fill->form == 0) {
				return false;
			}
			const std::optional<std::uint32_t> local = a_resolve(a_alias.kind, fill->form);
			return local && *local != 0 && *local == a_here(a_alias.kind, a_alias.id);
		});
		std::vector<Mismatch> out;
		for (const auto& alias : a_aliases) {
			const auto fill = FillFor(a_fills, alias);
			if (!fill) {
				continue;
			}
			// A place is the run's target whichever way it is filled (a fill type read wrong leaves it checked).
			const bool unforced = alias.kind == Kind::kRef && alias.fill != Fill::kSource && samePlace && std::ranges::find(a_unforced, alias.id) != a_unforced.end();
			const std::uint32_t ours = a_here(alias.kind, alias.id);
			// A player in either game's fill (a death's killer: Protocol::PLAYER_REF_ID, which each game reads as its own) is
			// no target either game picks: whoever the alias holds in the other (its player, a stand-in, no one: a death the
			// session told it of names no killer), the run is the same.
			const bool player = alias.kind == Kind::kRef && (fill->form == Protocol::PLAYER_REF_ID || ours == Protocol::PLAYER_REF_ID);
			const bool picked = (alias.fill == Fill::kSource || alias.fill == Fill::kByOthers || alias.kind == Kind::kLoc) && !unforced && !player;
			std::uint32_t theirs = 0;
			if (fill->form != 0) {
				const std::optional<std::uint32_t> local = TheirsHere(alias.kind, fill->form, ours, a_resolve);
				if (!local || *local == 0) {
					if (alias.fill == Fill::kSource || alias.kind == Kind::kLoc) {
						const bool wayIn = ours == 0 && OnlyAnotherWayIn(a_aliases, a_fills, alias, fill->form, a_resolve, a_here);
						out.push_back({ alias.id, alias.name, !wayIn, fill->form, ours });
					}
					continue;
				}
				theirs = *local;
			}
			if (ours != theirs) {
				const bool wayIn = (ours == 0 || theirs == 0) && OnlyAnotherWayIn(a_aliases, a_fills, alias, ours != 0 ? ours : theirs, a_resolve, a_here);
				out.push_back({ alias.id, alias.name, picked && !wayIn, theirs, ours });
			}
		}
		return out;
	}

	inline bool SameTargets(std::span<const Mismatch> a_mismatches)
	{
		return std::ranges::none_of(a_mismatches, &Mismatch::decisive);
	}

	// ---- A death's run (Entry::kill) ----------------------------------------------------------------

	// The run's victims, as this game's references: what a_plan forces into the reference aliases that must fill from the
	// event (Fill::kSource, not optional). A death's killer is optional, its place a location.
	inline std::vector<std::uint32_t> Victims(std::span<const Alias> a_aliases, const Plan& a_plan)
	{
		std::vector<std::uint32_t> out;
		for (const auto& force : a_plan.forces) {
			const auto alias = std::ranges::find_if(a_aliases, [&](const Alias& a_alias) { return a_alias.id == force.alias && a_alias.kind == force.kind; });
			if (alias != a_aliases.end() && alias->kind == Kind::kRef && alias->fill == Fill::kSource && !alias->optional && force.form != 0) {
				out.push_back(force.form);
			}
		}
		return out;
	}

	// Whether a friend's run of a death starts here, for one victim: dead in this game (a_deadHere), or its death told by
	// the session and held until our copy is loaded (a_toldDead: WorldSync). Never for one alive here: the quest would look
	// into the death of someone standing in this player's world.
	constexpr bool KillJoins(bool a_deadHere, bool a_toldDead)
	{
		return a_deadHere || a_toldDead;
	}

	// How long a friend's run of a death whose victim lives here waits its turn before it is turned down: the session's word
	// of the death (or our copy's kill for it) may come a little after the run's start. After that it is asked again later
	// (RadiantWaits), as any start that may go another way.
	inline constexpr std::chrono::seconds VICTIM_WAIT{ 20 };

	constexpr bool VictimWaits(std::chrono::steady_clock::duration a_waited)
	{
		return a_waited < VICTIM_WAIT;
	}

	// How long after a victim that lived here when the friend's run came is seen dead before that run is started: the death
	// has this game's own story manager start the quest itself, with who killed them here. That run is then compared with
	// the friend's and shared, rather than theirs started first with the killer of their game.
	inline constexpr std::chrono::seconds OWN_DEATH_WAIT{ 5 };

	// Whether a run of a death may start here for a victim that lived here when it came. Its quest reads from the killer
	// whether the player did it: one our own player killed isn't started as somebody else's kill (Paul's, an enemy's, no one's).
	constexpr bool KillerFits(bool a_playerInTheirs, bool a_ourPlayerDidIt)
	{
		return a_playerInTheirs || !a_ourPlayerDidIt;
	}

	// Whether the friend's fills name a player as the killer: in a reference alias filled from the event that may stay
	// empty (the victim's must fill: Victims).
	inline bool PlayerKilled(std::span<const Alias> a_aliases, const Plan& a_plan)
	{
		return std::ranges::any_of(a_plan.forces, [&](const Force& a_force) {
			return a_force.kind == Kind::kRef && a_force.form == Protocol::PLAYER_REF_ID && std::ranges::any_of(a_aliases, [&](const Alias& a_alias) {
				return a_alias.id == a_force.alias && a_alias.kind == a_force.kind && a_alias.fill == Fill::kSource && a_alias.optional;
			});
		});
	}

	// ---- Runs -------------------------------------------------------------------------------------

	// One run of a radiant: the game that started it (its player id in the session) and its number there.
	struct Run
	{
		std::uint32_t origin = 0;
		std::uint32_t serial = 0;

		auto operator<=>(const Run&) const = default;
	};

	// Whether a friend's new run of a quest (a_incoming) replaces this game's copy of an older run of theirs still running
	// here. In a family whose runs end at their shutdown stage (StopsAtShutdown), a game runs one run of a quest at a time,
	// so a new run from the same game says their older one stopped there, even where its 255 hasn't been applied here yet
	// (the new start came first, as the owner's game stopped the old run and rolled the next at once). The copy here is
	// stopped (its 255 first, where due: RadiantSync's StopTriggered) and theirs started after, never turned down for
	// running here already. a_runsHere: the runs the copy here stands for (Book::RunsOf, the one followed); a_ours: this
	// game's own run of it, which is never stopped for this.
	inline bool SupersedesOld(const TriggerFamily* a_family, std::span<const Run> a_runsHere, bool a_ours, const Run& a_incoming)
	{
		return a_family && a_family->rearmShutsDown && !a_ours && std::ranges::any_of(a_runsHere, [&](const Run& a_run) {
			return a_run.origin == a_incoming.origin && a_run.serial != a_incoming.serial;
		});
	}

	// Whether a friend's new run that supersedes our copy (SupersedesOld) is turned down rather than started: the copy here
	// has its family's paying stage done (a_doneHere: the cache jobs' 150, RewardPlayer), and either the new start has it
	// done too (a_theirs: the same run sent again under a new number after their load, finished there) or the owner has
	// loaded a save that lost the record of our copy's run (a_ownerReloaded: ReloadMarks, marked by the load, cleared by
	// their re-send of the same run). That second one is their load from before the run: their trigger rolls it again
	// under a new number without its 150 when they next come to a giver, however much later, and started here their later
	// 150 would pay this player a second time. With no such load (the rig's race: their run stopped and the next rolled at
	// once; or a load whose save kept the run) a new run starts as any. The price: an owner who loads a save without the run
	// (one from after its 255) and rolls a really new run of the quest has that one run turned down here (final for that
	// run alone), never a reward paid twice.
	inline bool PaidAlready(const TriggerFamily& a_family, std::span<const std::uint16_t> a_doneHere, std::span<const std::uint16_t> a_theirs, bool a_ownerReloaded = false)
	{
		return a_family.paid != NO_STAGE && std::ranges::contains(a_doneHere, a_family.paid) && (std::ranges::contains(a_theirs, a_family.paid) || a_ownerReloaded);
	}

	// What a friend's start meeting a running copy of the quest here (Book's kCompare) is, before its targets are compared:
	// a new run superseding our copy of their older one (SupersedesOld), started after the copy stops, or turned down where
	// paid already (PaidAlready); else compared by its targets as any (kCompare). Asked first, so a next run with the same
	// fills (the same trigger, the same cache) is never joined onto the old copy.
	enum class Superseded : std::uint8_t
	{
		kNo,
		kRestart,  // the copy stopped (its 255 first, where due), theirs started after
		kPaid,     // the copy stopped, theirs turned down: its reward paid here already
	};

	inline Superseded SupersededBy(const TriggerFamily* a_family, std::span<const Run> a_runsHere, bool a_ours, const Run& a_incoming,
		std::span<const std::uint16_t> a_doneHere, std::span<const std::uint16_t> a_theirs, bool a_ownerReloaded = false)
	{
		if (!SupersedesOld(a_family, a_runsHere, a_ours, a_incoming)) {
			return Superseded::kNo;
		}
		return PaidAlready(*a_family, a_doneHere, a_theirs, a_ownerReloaded) ? Superseded::kPaid : Superseded::kRestart;
	}

	// For each copy here of a friend's run of a family that pays (TriggerFamily::paid), whether its owner has loaded a save
	// that lost the record of the run (PaidAlready): their trigger rolls it again under a new number, without its 150, as
	// they next come to a giver, however much later. An event, not a time. Every decision of what marks and what clears
	// is here, RadiantSync passing on the events:
	// - Followed: the copy stands for a run (a mark for it; another run of the quest begins a fresh one).
	// - Reloaded: the owner's load marks each copy of theirs, but for one they sent again within a_grace before the word
	//   of the load (their send from that load can come first: Followed::OwnerGone).
	// - Sent: the owner sends the same run again under its own number: their save kept its record, so no re-roll of it
	//   can come, and the mark is cleared.
	// - Ended (or Prune): the copy is over, and its mark with it.
	// - Orphaned: a marked copy that is followed no more (their load let it go), paid, and not sent again within a_grace
	//   of the load stands for a run their game no longer has. Nothing else stops it (its owner's 255 never comes, and
	//   with its objectives done it isn't hollow), and it would hold its giver busy: stopped, and its mark kept as a
	//   tomb, so the owner's next new run of the quest (the re-roll, whose later 150 would pay this player again) is
	//   turned down as it would have been with the copy running (TurnsDown). Their re-send of the old run clears it.
	class ReloadMarks
	{
	public:
		using Time = std::chrono::steady_clock::time_point;

		struct Mark
		{
			std::uint32_t quest = 0;
			Run           run;
			bool          reloaded = false;  // the owner loaded a save since the copy began, and hasn't sent the run since
			Time          reloadedAt{};      // when (the re-send window: Orphaned)
			Time          sentAt{};          // the owner's last send of the run seen here
		};

		void Followed(std::uint32_t a_quest, const Run& a_run)
		{
			const auto it = std::ranges::find(marks, a_quest, &Mark::quest);
			if (it == marks.end()) {
				marks.push_back(Mark{ a_quest, a_run });
			} else if (it->run != a_run) {
				*it = Mark{ a_quest, a_run };
			}
		}

		void Reloaded(std::uint32_t a_player, Time a_now, std::chrono::steady_clock::duration a_grace)
		{
			for (auto& mark : marks) {
				if (mark.run.origin == a_player && !(mark.sentAt != Time{} && a_now - mark.sentAt < a_grace)) {
					mark.reloaded = true;
					mark.reloadedAt = a_now;
				}
			}
		}

		void Sent(std::uint32_t a_quest, const Run& a_run, Time a_now)
		{
			if (const auto it = std::ranges::find(marks, a_quest, &Mark::quest); it != marks.end() && it->run == a_run) {
				it->reloaded = false;
				it->sentAt = a_now;
			}
			std::erase_if(tombs, [&](const Mark& a_tomb) { return a_tomb.quest == a_quest && a_tomb.run == a_run; });
		}

		void Ended(std::uint32_t a_quest) { std::erase_if(marks, [&](const Mark& a_mark) { return a_mark.quest == a_quest; }); }

		// Marks kept while a_running(quest): the copy runs here still.
		template <class Running>
		void Prune(Running&& a_running)
		{
			std::erase_if(marks, [&](const Mark& a_mark) { return !a_running(a_mark.quest); });
		}

		// Whether the copy of the quest (standing for one of a_runsHere) is a_player's, marked by their load.
		[[nodiscard]] bool ReloadedSince(std::uint32_t a_quest, std::uint32_t a_player, std::span<const Run> a_runsHere) const
		{
			const auto it = std::ranges::find(marks, a_quest, &Mark::quest);
			return it != marks.end() && it->run.origin == a_player && it->reloaded && std::ranges::contains(a_runsHere, it->run);
		}

		// Whether the copy of the quest is an orphan to stop now: marked, a_followed no more, a_paid (its family's paying
		// stage done here), and its owner's re-send window (a_grace from the load) passed.
		[[nodiscard]] bool OrphanDue(std::uint32_t a_quest, bool a_followed, bool a_paid, Time a_now, std::chrono::steady_clock::duration a_grace) const
		{
			const auto it = std::ranges::find(marks, a_quest, &Mark::quest);
			return it != marks.end() && it->reloaded && !a_followed && a_paid && a_now - it->reloadedAt >= a_grace;
		}

		// The orphan of the quest is being stopped: its mark kept as a tomb (TurnsDown), past the copy's end.
		void Orphaned(std::uint32_t a_quest)
		{
			if (const auto it = std::ranges::find(marks, a_quest, &Mark::quest); it != marks.end()) {
				std::erase_if(tombs, [&](const Mark& a_tomb) { return a_tomb.quest == a_quest; });
				tombs.push_back(*it);
				marks.erase(it);
			}
		}

		// A friend's new start of the quest where no copy runs: whether it is the re-roll of an orphan stopped here, its
		// owner's, under a new number. Turned down once; the tomb goes with it, so their run after that starts as any.
		[[nodiscard]] bool TurnsDown(std::uint32_t a_quest, const Run& a_run)
		{
			const auto it = std::ranges::find_if(tombs, [&](const Mark& a_tomb) { return a_tomb.quest == a_quest && a_tomb.run.origin == a_run.origin && a_tomb.run != a_run; });
			if (it == tombs.end()) {
				return false;
			}
			tombs.erase(it);
			return true;
		}

		[[nodiscard]] const std::vector<Mark>& Marks() const { return marks; }
		[[nodiscard]] std::size_t              Size() const { return marks.size(); }
		[[nodiscard]] std::size_t              Tombs() const { return tombs.size(); }
		void                                   Clear()
		{
			marks.clear();
			tombs.clear();
		}

	private:
		std::vector<Mark> marks;
		std::vector<Mark> tombs;  // orphans stopped here, until their owner's next start of the quest (TurnsDown)
	};
	// The stops of followed runs at their owner's shutdown stage (StopsAtShutdown), by quest AND run: a next run of the
	// quest, started here between two looks, has its own (its 255 is stopped for too), never taken for the last one's.
	class ShutStops
	{
	public:
		using Time = std::chrono::steady_clock::time_point;

		struct Stop
		{
			std::uint32_t quest = 0;
			Run           run;
			Time          since{};
			bool          direct = false;  // the console's stop given
		};

		// The stop of the quest's run, and whether it is new (booked now for the first time).
		std::pair<Stop*, bool> Mark(std::uint32_t a_quest, const Run& a_run, Time a_now)
		{
			const auto it = std::ranges::find_if(stops, [&](const Stop& a_stop) { return a_stop.quest == a_quest && a_stop.run == a_run; });
			if (it != stops.end()) {
				return { &*it, false };
			}
			return { &stops.emplace_back(Stop{ a_quest, a_run, a_now }), true };
		}

		// Stops kept while a_keep(stop): its quest still runs here for that run.
		template <class Keep>
		void Prune(Keep&& a_keep)
		{
			std::erase_if(stops, [&](const Stop& a_stop) { return !a_keep(a_stop); });
		}

		[[nodiscard]] std::size_t Size() const { return stops.size(); }
		void                      Clear() { stops.clear(); }

	private:
		std::vector<Stop> stops;
	};

	// What a friend's run of a settlement job still has to have written into this game's script (OWNED_*, INTRO_*). The
	// engine resets the scripts of a job that can run again a moment after its start (QuestStartRules::ScriptsReady), so
	// what was written right after the start was lost (the rig, 2026-11-16: startsOwned set, and false at every read after).
	// Kept by quest until the script is ready. The job's stages wait meanwhile (StageLog::Wait::kScript), since their
	// fragments read what is written here. A script that never reads ready is written all the same after SCRIPT_POLLS
	// polls with the game running, so nothing waits for good.
	inline constexpr std::uint32_t SCRIPT_POLLS = 20;  // 10 s of QuestSync's polls

	class ScriptsOwed
	{
	public:
		struct Owed
		{
			Run                        run;
			bool                       owned = false;  // startsOwned too: a run started here, not one joined
			std::uint8_t               intro = 0;      // how the job was given in its owner's game (Protocol::RadiantStart::intro)
			std::vector<std::uint16_t> stages;         // the run's stages taken here meanwhile, set after the writes
			std::uint32_t              polls = 0;
		};

		// The same run sent again adds to what is owed. Another run of the quest takes its place.
		void Owe(std::uint32_t a_quest, const Run& a_run, bool a_owned, std::uint8_t a_intro, std::span<const std::uint16_t> a_stages)
		{
			auto& entry = owed[a_quest];
			if (entry.run != a_run) {
				entry = Owed{};
				entry.run = a_run;
			}
			entry.owned = entry.owned || a_owned;
			entry.intro = static_cast<std::uint8_t>(entry.intro | a_intro);
			entry.stages.insert(entry.stages.end(), a_stages.begin(), a_stages.end());
		}

		// A stage of the run taken here while its script waits.
		void Taken(std::uint32_t a_quest, std::uint16_t a_stage)
		{
			if (const auto it = owed.find(a_quest); it != owed.end()) {
				it->second.stages.push_back(a_stage);
			}
		}

		[[nodiscard]] bool Waits(std::uint32_t a_quest) const { return owed.contains(a_quest); }

		// One poll of the quest: what is to be written now, owed no more, or nothing yet. A paused game runs no script, so
		// its polls don't count.
		[[nodiscard]] std::optional<Owed> Due(std::uint32_t a_quest, bool a_ready, bool a_paused)
		{
			const auto it = owed.find(a_quest);
			if (it == owed.end() || (!a_ready && (a_paused || ++it->second.polls < SCRIPT_POLLS))) {
				return std::nullopt;
			}
			auto out = std::move(it->second);
			owed.erase(it);
			return out;
		}

		void Forget(std::uint32_t a_quest) { owed.erase(a_quest); }
		void Clear() { owed.clear(); }

		[[nodiscard]] std::vector<std::uint32_t> Quests() const
		{
			std::vector<std::uint32_t> out;
			for (const auto& entry : owed) {
				out.push_back(entry.first);
			}
			return out;
		}

	private:
		std::map<std::uint32_t, Owed> owed;
	};

	// What this game knows of a run of the family at the trigger of a friend's new run (RadiantSync's TriggerClash), read
	// from its Book and Followed.
	struct RunAt
	{
		bool                           starting = false;  // a friend's run starting here (Book::IsStarting)
		bool                           followed = false;  // a friend's run this game follows (Followed::Follows)
		bool                           shared = false;    // Book::Shares
		std::span<const Run>           runs;              // the Book's runs of it (Book::RunsOf)
		std::span<const std::uint16_t> done;              // its stages done here
		bool                           sameQuest = false;
		std::span<const std::uint16_t> engaged = ENGAGED;  // its family's (TriggerFamily::engaged)
	};

	// The facts JudgeClash reads, for a friend's new run a_theirs at the same trigger.
	inline ClashFacts ClashFactsOf(const RunAt& a_here, std::uint32_t a_self, const Run& a_theirs)
	{
		const bool oursShared = a_here.shared && std::ranges::any_of(a_here.runs, [&](const Run& a_run) { return a_run.origin == a_self; });
		ClashFacts facts;
		facts.sameTrigger = true;
		facts.ours = !a_here.starting && !a_here.followed && (!a_here.shared || oursShared);
		facts.given = oursShared;
		facts.engaged = Engaged(a_here.engaged, a_here.done);
		facts.sameOwner = !facts.ours && !a_here.runs.empty() && a_theirs.origin != a_self &&
		                  std::ranges::all_of(a_here.runs, [&](const Run& a_run) { return a_run.origin == a_theirs.origin; });
		facts.sameQuest = a_here.sameQuest;
		facts.self = a_self;
		facts.theirs = a_theirs.origin;
		return facts;
	}

	// A cache job's enemy faction in a friend's game (FACTION_*), by quest AND run: what each friend's start said (Heard),
	// which of them is written into this game's script (Writes: only the run this game follows, shared here; never a run
	// merely heard, started, turned down or our own, nor another friend's start of the same quest that comes meanwhile),
	// and the friend's stages held until it holds there (Hold). RadiantSync keeps one and asks it every frame.
	class FactionBook
	{
	public:
		using Clock = std::chrono::steady_clock;
		using Time = Clock::time_point;

		struct Want
		{
			std::uint32_t quest = 0;
			Run           run;
			std::uint32_t faction = 0;  // the owner's, as their start sent it: 0 for none
			Time          since{};      // heard, or last found otherwise here and written
			bool          checked = false;     // TakesFaction asked (once, as it is first to be written): target set
			std::uint32_t target = 0;          // what is written here (FactionTarget): the owner's, or None
			bool          unwritable = false;  // no such variable here: nothing to write, nothing of it read here either
			bool          logged = false;
			std::optional<std::uint32_t> seen;     // the variable at the last look (FactionMisread)
			bool                         readDone = false;  // its stage reading the faction seen done (FactionMisread)
		};

		struct Hold
		{
			std::uint32_t                               quest = 0;
			Run                                         run;
			std::uint32_t                               from = 0;
			Time                                        since{};
			std::vector<std::pair<std::uint16_t, bool>> stages;  // in the order they came, each with whether it came live
		};

		// A friend's start of a quest that carries its faction (SendsFaction) heard, with the faction it names (0: none, which
		// is kept too: written as None). Kept for that run alone: another run's of the quest (the one this game follows) is
		// never touched. The same faction heard again keeps its time; another is checked and written afresh, but what this
		// game's own stage was last seen at stays (FactionMisread): one that ran before is no news.
		void Heard(std::uint32_t a_quest, const Run& a_run, std::uint32_t a_faction, Time a_now)
		{
			if (const auto want = Find(a_quest, a_run)) {
				if (want->faction != a_faction) {
					Want afresh{ a_quest, a_run, a_faction, a_now };
					afresh.seen = want->seen;
					afresh.readDone = want->readDone;
					*want = afresh;
				}
				return;
			}
			wants.push_back(Want{ a_quest, a_run, a_faction, a_now });
		}

		// The want of a run this game follows, made as none (written as None) where its start was never heard with one (a
		// save's run taken back before its start came again): the friend's own roll never stands in a run it follows.
		Want& Ensure(std::uint32_t a_quest, const Run& a_run, Time a_now)
		{
			if (const auto want = Find(a_quest, a_run)) {
				return *want;
			}
			return wants.emplace_back(Want{ a_quest, a_run, 0, a_now });
		}

		// The want written into this game's script of the quest: that of the run this game follows (a_followed: none when
		// it follows no friend's run of the quest), and only while the book shares that run here (a_shared: Book::RunsOf).
		[[nodiscard]] Want* Writes(std::uint32_t a_quest, const std::optional<Run>& a_followed, std::span<const Run> a_shared)
		{
			if (!a_followed || !std::ranges::contains(a_shared, *a_followed)) {
				return nullptr;
			}
			return Find(a_quest, *a_followed);
		}

		// Whether a friend's stage of a run shared here is held (and held now: set later, in order, by Release): behind a
		// hold of the same quest whose run the book shares with this one (a_sameInstance: Book::RunsOf, the run sent again
		// under a new number among them), or, as a stage that reads the faction (a_readsFaction) of the run this game
		// follows (a_followed), held for that run's want (made as none if its start named none: Ensure) until what it writes
		// holds here: the owner's faction or None, never this game's own roll. Not where the variable can't be written here
		// (unwritable: the script has none, so its stage reads none either).
		bool HoldStage(std::uint32_t a_quest, const Run& a_run, std::uint16_t a_stage, bool a_live, std::uint32_t a_from, bool a_readsFaction,
			bool a_followed, std::span<const Run> a_sameInstance, Time a_now)
		{
			for (auto& hold : holds) {
				if (hold.quest == a_quest && (hold.run == a_run || std::ranges::contains(a_sameInstance, hold.run))) {
					hold.stages.emplace_back(a_stage, a_live);
					return true;
				}
			}
			if (!a_readsFaction || !a_followed || Ensure(a_quest, a_run, a_now).unwritable) {
				return false;
			}
			holds.push_back(Hold{ a_quest, a_run, a_from, a_now, { { a_stage, a_live } } });
			return true;
		}

		// Wants and holds of runs no longer heard here (a_heard(quest, run): shared, starting or waiting to start) go.
		template <class Heard>
		std::vector<Hold> Forget(Heard&& a_heard)
		{
			std::erase_if(wants, [&](const Want& a_want) { return !a_heard(a_want.quest, a_want.run); });
			std::vector<Hold> dropped;
			std::erase_if(holds, [&](const Hold& a_hold) {
				if (a_heard(a_hold.quest, a_hold.run)) {
					return false;
				}
				dropped.push_back(a_hold);
				return true;
			});
			return dropped;
		}

		// The holds due now (a_due(hold)), taken out in the order they were made, to set their stages.
		template <class Due>
		std::vector<Hold> Release(Due&& a_due)
		{
			std::vector<Hold> out;
			std::erase_if(holds, [&](const Hold& a_hold) {
				if (!a_due(a_hold)) {
					return false;
				}
				out.push_back(a_hold);
				return true;
			});
			return out;
		}

		[[nodiscard]] Want* Find(std::uint32_t a_quest, const Run& a_run)
		{
			const auto it = std::ranges::find_if(wants, [&](const Want& a_want) { return a_want.quest == a_quest && a_want.run == a_run; });
			return it != wants.end() ? &*it : nullptr;
		}

		[[nodiscard]] std::span<Want> Wants() { return wants; }
		[[nodiscard]] std::size_t      HoldCount() const { return holds.size(); }

		void Clear()
		{
			wants.clear();
			holds.clear();
		}

	private:
		std::vector<Want> wants;
		std::vector<Hold> holds;
	};

	// What becomes of a friend's start here.
	enum class Answer : std::uint8_t
	{
		kIgnore,   // a run known here already, one finished or turned down here, or a start under way
		kStart,    // start the quest here with their fills
		kCompare,  // the quest runs here: share it if its fills are theirs
		kDone,     // a run with its targets finished here (shared again under another number): never started again
		kTake,     // the run is shared here already (taken back from a save, or after a reconnect): its start's stages are taken, each once
	};

	// The fills that name a run's targets, to know the run again under another number (a game that loaded a save from
	// inside it, or came back, shares it again as a new run): its locations, or where it has none its references, but
	// those no other game names (empty, made at runtime). In order, so two runs' compare equal.
	inline std::vector<Protocol::RadiantFill> TargetsOf(std::span<const Protocol::RadiantFill> a_fills)
	{
		const auto named = [](const Protocol::RadiantFill& a_fill) { return a_fill.form != 0 && (a_fill.form >> 24) != 0xFF; };
		const auto place = [](const Protocol::RadiantFill& a_fill) { return a_fill.kind == static_cast<std::uint8_t>(Kind::kLoc); };
		const bool places = std::ranges::any_of(a_fills, [&](const Protocol::RadiantFill& a_fill) { return named(a_fill) && place(a_fill); });
		std::vector<Protocol::RadiantFill> out;
		for (const auto& fill : a_fills) {
			if (named(fill) && place(fill) == places) {
				out.push_back(fill);
			}
		}
		std::ranges::sort(out, {}, [](const Protocol::RadiantFill& a_fill) { return std::tuple{ a_fill.kind, a_fill.alias, a_fill.form }; });
		return out;
	}

	// Where a game's run numbers start: a number of its own start (the seconds since 1970 then), so a game that restarts,
	// whose player the server gives back their id, never numbers a run as one of its last (its friends may still hold
	// that one, running or finished). A game makes far fewer runs than one a second.
	constexpr std::uint32_t SerialSeed(std::uint64_t a_unixSeconds)
	{
		return static_cast<std::uint32_t>(a_unixSeconds);
	}

	// What a save keeps of the book (Book::Save; the co-save's record): the session it was saved in, the runs its world
	// shares, each with its session (so a game that loads it shares its run again under the same run, which a friend who finished it
	// knows, and not as a new one), and the runs finished here in each of its last sessions (so one is never started
	// again after the game restarts, or comes back from another server). Run ids are a session's: the runs shared are
	// shared again only in that session, and a run finished is known only in its own.
	struct Saved
	{
		struct Quest
		{
			std::uint32_t                      quest = 0;
			std::vector<Run>                   runs;
			std::vector<Protocol::RadiantFill> targets;
			std::uint64_t                      session = 0;  // the session the runs are of

			bool operator==(const Quest&) const = default;
		};

		struct Finished
		{
			std::uint64_t    session = 0;
			std::vector<Run> runs;  // the most recent last

			bool operator==(const Finished&) const = default;
		};

		std::uint64_t          session = 0;  // the one it was saved in
		std::vector<Quest>     shared;
		std::vector<Finished>  finished;  // by session, the one played most recently last
		std::vector<IntroKept> intros;    // what this game set of how friends' jobs were given (IntroSet; RadiantSync's, not the book's)

		bool operator==(const Saved&) const = default;
	};

	// Whether a save's record held for its session (RadiantSync's held record: a load's, not taken in yet, or the runs
	// kept from another session) says a friend's run of the quest runs here: a run of the quest, of the session the
	// player is in now (a_session: the one welcomed into; 0 out of one), that another player started. A run of another
	// session says nothing: the player had another id there, so its origin can't be told from theirs, and a player's
	// own run is never counted as a friend's (it would be run again as this game's own when hollow, HollowClock).
	inline bool HeldFriendsRun(const Saved& a_held, std::uint32_t a_quest, std::uint32_t a_self, std::uint64_t a_session)
	{
		if (a_self == 0 || a_session == 0) {
			return false;
		}
		return std::ranges::any_of(a_held.shared, [&](const Saved::Quest& a_saved) {
			return a_saved.quest == a_quest && a_saved.session == a_session && std::ranges::any_of(a_saved.runs, [&](const Run& a_run) { return a_run.origin != a_self; });
		});
	}

	inline constexpr std::uint16_t SAVED_VERSION = 1;
	inline constexpr std::uint16_t SAVED_VERSION_INTROS = 2;  // with Saved::intros after the rest: written only when there is one
	inline constexpr std::size_t   MAX_SAVED_QUESTS = 128;    // RADIANTS has fewer (75; room for the jobs to come)
	inline constexpr std::size_t   MAX_SAVED_RUNS = 8;        // of one quest's (the latest kept)
	inline constexpr std::size_t   MAX_SAVED_FINISHED = 256;  // of one session's (the oldest forgotten)
	inline constexpr std::size_t   MAX_SAVED_SESSIONS = 4;    // the one played longest ago forgotten

	// The co-save's bytes: the version, the session, each shared quest's runs and targets, then each session's finished
	// runs; and under SAVED_VERSION_INTROS what this game set of how friends' jobs were given. A record with none of
	// those is written as SAVED_VERSION, which every build reads; one with some is read as damaged by a build before
	// SAVED_VERSION_INTROS (it shares no run from that save).
	inline std::vector<std::uint8_t> Encode(const Saved& a_saved)
	{
		std::vector<std::uint8_t> out;
		const auto                put = [&](const auto& a_value) {
			const auto* bytes = reinterpret_cast<const std::uint8_t*>(&a_value);
			out.insert(out.end(), bytes, bytes + sizeof(a_value));
		};
		const auto putRun = [&](const Run& a_run) {
			put(a_run.origin);
			put(a_run.serial);
		};
		const auto quests = (std::min)(a_saved.shared.size(), MAX_SAVED_QUESTS);
		const auto intros = (std::min)(a_saved.intros.size(), MAX_SAVED_INTROS);
		put(intros == 0 ? SAVED_VERSION : SAVED_VERSION_INTROS);
		put(a_saved.session);
		put(static_cast<std::uint8_t>(quests));
		for (std::size_t i = 0; i < quests; ++i) {
			const auto& quest = a_saved.shared[i];
			const auto  runs = (std::min)(quest.runs.size(), MAX_SAVED_RUNS);
			const auto  targets = (std::min)(quest.targets.size(), Protocol::MAX_RADIANT_FILLS);
			put(quest.quest);
			put(quest.session);
			put(static_cast<std::uint8_t>(runs));
			for (auto it = quest.runs.end() - static_cast<std::ptrdiff_t>(runs); it != quest.runs.end(); ++it) {
				putRun(*it);
			}
			put(static_cast<std::uint8_t>(targets));
			for (std::size_t j = 0; j < targets; ++j) {
				put(quest.targets[j].alias);
				put(quest.targets[j].kind);
				put(quest.targets[j].form);
			}
		}
		const auto sessions = (std::min)(a_saved.finished.size(), MAX_SAVED_SESSIONS);
		put(static_cast<std::uint8_t>(sessions));
		for (auto session = a_saved.finished.end() - static_cast<std::ptrdiff_t>(sessions); session != a_saved.finished.end(); ++session) {
			const auto finished = (std::min)(session->runs.size(), MAX_SAVED_FINISHED);
			put(session->session);
			put(static_cast<std::uint16_t>(finished));
			for (auto it = session->runs.end() - static_cast<std::ptrdiff_t>(finished); it != session->runs.end(); ++it) {
				putRun(*it);
			}
		}
		if (intros != 0) {
			put(static_cast<std::uint8_t>(intros));
			for (std::size_t i = 0; i < intros; ++i) {
				put(a_saved.intros[i].quest);
				put(a_saved.intros[i].set);
				for (const auto mark : a_saved.intros[i].marks) {
					put(mark);
				}
			}
		}
		return out;
	}

	// A save's record (nothing if it can't be read: a damaged record shares no run).
	inline std::optional<Saved> Decode(std::span<const std::uint8_t> a_bytes)
	{
		std::size_t offset = 0;
		const auto  take = [&](auto& a_value) {
			if (offset + sizeof(a_value) > a_bytes.size()) {
				return false;
			}
			std::memcpy(&a_value, a_bytes.data() + offset, sizeof(a_value));
			offset += sizeof(a_value);
			return true;
		};
		const auto takeRun = [&](Run& a_run) { return take(a_run.origin) && take(a_run.serial); };
		std::uint16_t version = 0;
		Saved         saved;
		std::uint8_t  quests = 0;
		if (!take(version) || (version != SAVED_VERSION && version != SAVED_VERSION_INTROS) || !take(saved.session) || !take(quests) || quests > MAX_SAVED_QUESTS) {
			return std::nullopt;
		}
		for (std::uint8_t i = 0; i < quests; ++i) {
			Saved::Quest quest;
			std::uint8_t runs = 0;
			if (!take(quest.quest) || !take(quest.session) || !take(runs) || runs > MAX_SAVED_RUNS) {
				return std::nullopt;
			}
			quest.runs.resize(runs);
			for (auto& run : quest.runs) {
				if (!takeRun(run)) {
					return std::nullopt;
				}
			}
			std::uint8_t targets = 0;
			if (!take(targets) || targets > Protocol::MAX_RADIANT_FILLS) {
				return std::nullopt;
			}
			quest.targets.resize(targets);
			for (auto& fill : quest.targets) {
				if (!take(fill.alias) || !take(fill.kind) || !take(fill.form)) {
					return std::nullopt;
				}
			}
			saved.shared.push_back(std::move(quest));
		}
		std::uint8_t sessions = 0;
		if (!take(sessions) || sessions > MAX_SAVED_SESSIONS) {
			return std::nullopt;
		}
		for (std::uint8_t i = 0; i < sessions; ++i) {
			Saved::Finished session;
			std::uint16_t   finished = 0;
			if (!take(session.session) || !take(finished) || finished > MAX_SAVED_FINISHED) {
				return std::nullopt;
			}
			session.runs.resize(finished);
			for (auto& run : session.runs) {
				if (!takeRun(run)) {
					return std::nullopt;
				}
			}
			saved.finished.push_back(std::move(session));
		}
		if (version == SAVED_VERSION_INTROS) {
			std::uint8_t intros = 0;
			if (!take(intros) || intros > MAX_SAVED_INTROS) {
				return std::nullopt;
			}
			saved.intros.resize(intros);
			for (auto& intro : saved.intros) {
				if (!take(intro.quest) || !take(intro.set) || !take(intro.marks[0]) || !take(intro.marks[1]) || !take(intro.marks[2])) {
					return std::nullopt;
				}
			}
		}
		if (offset != a_bytes.size()) {
			return std::nullopt;
		}
		return saved;
	}

	// The record's quests and targets as this game's IDs. A quest whose plugin is gone is left out, and so is a target:
	// the quest's alias is empty here too. In TargetsOf's order again, as the IDs' order may have changed. How many quests
	// were left out.
	inline std::size_t ToOurs(Saved& a_saved, const SavedIds::ToOurs& a_toOurs)
	{
		const auto out = SavedIds::TakeEach(a_saved.shared, [&](Saved::Quest& a_quest) { return SavedIds::Take(a_quest.quest, a_toOurs); });
		for (auto& quest : a_saved.shared) {
			SavedIds::TakeEach(quest.targets, [&](Protocol::RadiantFill& a_fill) { return SavedIds::Take(a_fill.form, a_toOurs); });
			quest.targets = TargetsOf(quest.targets);
		}
		return out + SavedIds::TakeEach(a_saved.intros, [&](IntroKept& a_intro) { return SavedIds::Take(a_intro.quest, a_toOurs); });
	}

	// A quest running in this world, for Book::Restore: its stages done, and its fills (FillsOf), which name its targets.
	struct QuestHere
	{
		std::vector<std::uint16_t>         done;
		std::vector<Protocol::RadiantFill> fills;
	};

	// The radiants' runs in this game: which run of each quest is shared here, and with it the rule that pays a run's
	// reward once in each game. The reward is the quest's own stage (MinRecruit's 400), so a game must set each stage
	// of a run at most once and never start a run it has finished: a run's start that comes again (a friend's game
	// resends its runs when someone joins; a repeated packet) is ignored once that run is known, finished or turned
	// down here, and each stage of it is taken or reported once. A stage taken from a friend is never reported back.
	// A new run of the same quest (it is handed out again) is another run, and pays again. A run is known by its id: a
	// game that loads a save from inside a run, or comes back to the session, shares it again under the same run (the
	// save's record, Save and Restore, or the one kept at the session's end), so a friend who finished it ignores it, and
	// the runs finished here are kept with the save. A run shared again under a new number all the same (a save from
	// before its share, or one made before this was kept) is known by its targets, but only for a while after a run with
	// them finished here (SAME_RUN_WINDOW): later, the same targets are a new run handed out again (kDone otherwise). A run its
	// own game saw start (RadiantStart::fresh) is new at once, whatever its targets.
	// That window is the only guard for such a save: one older than the run's share, loaded more than 15 minutes after
	// a friend finished the run (or after their game restarted, as the window isn't saved), starts it there again.
	// The runs finished here are kept through loads, sessions and servers, each known in its own session (Bind).
	class Book
	{
	public:
		using Time = std::chrono::steady_clock::time_point;

		// How long after a run finished here a run of the quest with its targets is taken for it shared again.
		static constexpr auto SAME_RUN_WINDOW = std::chrono::minutes{ 15 };

		Book() = default;
		// a_seed: where this game's run numbers start (SerialSeed).
		explicit Book(std::uint32_t a_seed) :
			serial(a_seed)
		{}

		enum class State : std::uint8_t
		{
			kStarting,  // started here with a friend's fills; not yet seen running
			kShared,
		};

		// This game started the quest in a session (the player has it): a run of ours, with the stages done so far.
		// a_fills: its fills here (FillsOf), which name its targets.
		// a_fresh: this game saw it start, so it is a new run whatever its targets.
		Run Begin(std::uint32_t a_quest, std::uint32_t a_self, std::span<const std::uint16_t> a_done, std::span<const Protocol::RadiantFill> a_fills = {}, bool a_fresh = false)
		{
			const Run run{ a_self, ++serial };
			auto&     instance = quests[a_quest];
			instance = Instance{};
			instance.state = State::kShared;
			instance.runs.push_back(run);
			instance.reported.insert(a_done.begin(), a_done.end());
			instance.targets = TargetsOf(a_fills);
			instance.fresh = a_fresh;
			return run;
		}

		// Whether the run of ours was seen to start (Begin's a_fresh), for its start sent again.
		[[nodiscard]] bool Fresh(std::uint32_t a_quest) const
		{
			const auto it = quests.find(a_quest);
			return it != quests.end() && it->second.fresh;
		}

		// a_fills: the start's. a_fresh: its game saw it start, so the same targets as a run finished here a moment ago are a new
		// run of them, not that one shared again.
		[[nodiscard]] Answer OnStart(std::uint32_t a_quest, const Run& a_run, bool a_running, std::span<const Protocol::RadiantFill> a_fills = {}, Time a_now = {}, bool a_fresh = false) const
		{
			if (FinishedRun(a_run) || refused.contains(a_run)) {
				return Answer::kIgnore;
			}
			if (const auto it = quests.find(a_quest); it != quests.end()) {
				const bool known = std::ranges::find(it->second.runs, a_run) != it->second.runs.end();
				if (known && it->second.state == State::kShared) {
					return Answer::kTake;
				}
				if (known || it->second.state == State::kStarting) {
					return Answer::kIgnore;
				}
				return Answer::kCompare;
			}
			if (a_running) {
				return Answer::kCompare;
			}
			return !a_fresh && FinishedHere(a_quest, a_fills, a_now) ? Answer::kDone : Answer::kStart;
		}

		// Whether a run of the quest with these fills' targets finished here less than SAME_RUN_WINDOW before a_now.
		[[nodiscard]] bool FinishedHere(std::uint32_t a_quest, std::span<const Protocol::RadiantFill> a_fills, Time a_now = {}) const
		{
			const auto it = done.find(a_quest);
			if (it == done.end()) {
				return false;
			}
			const auto targets = TargetsOf(a_fills);
			const auto entry = std::ranges::find(it->second, targets, &Done::targets);
			return !targets.empty() && entry != it->second.end() && a_now - entry->at < SAME_RUN_WINDOW;
		}

		// Started here from a friend's run, the stages they had done to come (a_fills: the start's).
		void Starting(std::uint32_t a_quest, const Run& a_run, std::span<const Protocol::RadiantFill> a_fills = {})
		{
			auto& instance = quests[a_quest];
			instance = Instance{};
			instance.state = State::kStarting;
			instance.runs.push_back(a_run);
			instance.targets = TargetsOf(a_fills);
		}

		// The quest runs here with the run's fills (started from it, or found running with them): the run is shared.
		// Whether it was shared here already, under another run (one shared again under a new number).
		bool Join(std::uint32_t a_quest, const Run& a_run, std::span<const Protocol::RadiantFill> a_fills = {})
		{
			auto&      instance = quests[a_quest];
			const bool again = instance.state == State::kShared && !instance.runs.empty() && std::ranges::find(instance.runs, a_run) == instance.runs.end();
			instance.state = State::kShared;
			if (std::ranges::find(instance.runs, a_run) == instance.runs.end()) {
				instance.runs.push_back(a_run);
			}
			if (instance.targets.empty()) {
				instance.targets = TargetsOf(a_fills);
			}
			return again;
		}

		// The run can't be shared here (its fills can't be matched, the start failed): each player's own. Its start is
		// ignored from now on.
		void Refuse(std::uint32_t a_quest, const Run& a_run)
		{
			refused.insert(a_run);
			Postpone(a_quest, a_run);
		}

		// A friend's run whose start here failed for now (RadiantWaits): nothing of it goes here, and the same run may be asked
		// again.
		void Postpone(std::uint32_t a_quest, const Run& a_run)
		{
			if (const auto it = quests.find(a_quest); it != quests.end() && it->second.state == State::kStarting && std::ranges::find(it->second.runs, a_run) != it->second.runs.end()) {
				quests.erase(it);
			}
		}

		// Whether the quest's run here is shared now: its stages go between the games.
		[[nodiscard]] bool Shares(std::uint32_t a_quest) const
		{
			const auto it = quests.find(a_quest);
			return it != quests.end() && it->second.state == State::kShared;
		}

		// Whether a run of the quest is known here (shared, or starting).
		[[nodiscard]] bool Knows(std::uint32_t a_quest) const
		{
			return quests.contains(a_quest);
		}

		// The runs of the quest known here (shared, or starting), empty for none.
		[[nodiscard]] std::span<const Run> RunsOf(std::uint32_t a_quest) const
		{
			const auto it = quests.find(a_quest);
			return it != quests.end() ? std::span<const Run>{ it->second.runs } : std::span<const Run>{};
		}

		[[nodiscard]] bool IsStarting(std::uint32_t a_quest) const
		{
			const auto it = quests.find(a_quest);
			return it != quests.end() && it->second.state == State::kStarting;
		}

		// A friend's stage of a run: to be set here only if that run is the one shared here and the stage is new to it.
		// A stage that comes while the run is still starting is kept for it (the caller queues it once started).
		bool Accept(std::uint32_t a_quest, const Run& a_run, std::uint16_t a_stage)
		{
			const auto it = quests.find(a_quest);
			if (it == quests.end() || std::ranges::find(it->second.runs, a_run) == it->second.runs.end()) {
				return false;
			}
			auto& instance = it->second;
			if (instance.reported.contains(a_stage) || !instance.taken.insert(a_stage).second) {
				return false;
			}
			instance.reported.insert(a_stage);  // done here because of them: never reported back
			return true;
		}

		// A stage done here by this player (not a friend's set here): the runs to report it under, once.
		std::vector<Run> Report(std::uint32_t a_quest, std::uint16_t a_stage)
		{
			const auto it = quests.find(a_quest);
			if (it == quests.end() || it->second.state != State::kShared || !it->second.reported.insert(a_stage).second) {
				return {};
			}
			return it->second.runs;
		}

		// The quest stopped here (completed, failed or timed out) at a_now: its run is over here, and never starts again.
		void Ended(std::uint32_t a_quest, Time a_now = {})
		{
			if (const auto it = quests.find(a_quest); it != quests.end()) {
				for (const auto& run : it->second.runs) {
					Finish(run, current);
				}
				NoteDone(a_quest, std::move(it->second.targets), a_now);
				quests.erase(it);
			}
		}

		// What a save keeps of the book (Saved): the runs shared now, as runs of a_session, and those finished here in the
		// last sessions.
		[[nodiscard]] Saved Save(std::uint64_t a_session) const
		{
			Saved out{ a_session, {}, {} };
			for (const auto& [quest, instance] : quests) {
				if (instance.state == State::kShared && out.shared.size() < MAX_SAVED_QUESTS) {
					out.shared.push_back({ quest, instance.runs, instance.targets, a_session });
				}
			}
			for (const auto& past : pasts) {
				if (!past.recent.empty()) {
					out.finished.push_back({ past.session, past.recent });
				}
			}
			if (out.finished.size() > MAX_SAVED_SESSIONS) {
				out.finished.erase(out.finished.begin(), out.finished.end() - MAX_SAVED_SESSIONS);
			}
			return out;
		}

		// A save's record (or the one kept when the session ended), its world here now: each run it shared is shared
		// again, if a_share and the run is of the session bound now, where its quest runs with the run's targets; one
		// whose quest runs so but that isn't shared here (another session's, or a_share false) goes to a_kept, to be kept
		// until it is over (and then finished in its session) or the player is back in its session.
		// a_here(quest): the quest in this world (QuestHere), or nothing if it doesn't run. Its stages done count as
		// reported (they went under the run when they were done, or with its start). A run whose quest doesn't run here
		// now, or runs with other targets (handed out again), is over in this world: finished here at a_now, in its
		// session, whichever it is (one finished while the player was out of the session, or on another server, must
		// never start here again when they come back). Returns the runs shared again.
		template <class Here>
		std::size_t Restore(const Saved& a_saved, Here&& a_here, bool a_share = true, Time a_now = {}, std::vector<Saved::Quest>* a_kept = nullptr)
		{
			std::size_t shared = 0;
			for (const auto& saved : a_saved.shared) {
				const std::optional<QuestHere> here = a_here(saved.quest);
				if (!here || TargetsOf(here->fills) != saved.targets) {
					for (const auto& run : saved.runs) {
						Finish(run, saved.session);
					}
					NoteDone(saved.quest, saved.targets, a_now);
					continue;
				}
				if (!a_share || saved.session != current) {
					if (a_kept) {
						a_kept->push_back(saved);
					}
					continue;
				}
				if (saved.runs.empty() || quests.contains(saved.quest)) {
					continue;
				}
				auto& instance = quests[saved.quest];
				instance.state = State::kShared;
				instance.runs = saved.runs;
				instance.reported.insert(here->done.begin(), here->done.end());
				instance.targets = saved.targets;
				++shared;
			}
			return shared;
		}

		// The runs shared here now, each with its quest (to send the stages done here under them again).
		[[nodiscard]] std::vector<std::pair<std::uint32_t, Run>> Shared() const
		{
			std::vector<std::pair<std::uint32_t, Run>> out;
			for (const auto& [quest, instance] : quests) {
				if (instance.state == State::kShared) {
					for (const auto& run : instance.runs) {
						out.emplace_back(quest, run);
					}
				}
			}
			return out;
		}

		// This game's own runs going now (to send again to a player who joins).
		[[nodiscard]] std::vector<std::pair<std::uint32_t, Run>> Ours(std::uint32_t a_self) const
		{
			std::vector<std::pair<std::uint32_t, Run>> out;
			for (const auto& [quest, instance] : quests) {
				for (const auto& run : instance.runs) {
					if (run.origin == a_self && instance.state == State::kShared) {
						out.emplace_back(quest, run);
					}
				}
			}
			return out;
		}

		[[nodiscard]] std::vector<std::uint32_t> Quests() const
		{
			std::vector<std::uint32_t> out;
			for (const auto& [quest, instance] : quests) {
				out.push_back(quest);
			}
			return out;
		}

		[[nodiscard]] std::size_t Size() const { return quests.size(); }
		[[nodiscard]] std::size_t Finished() const
		{
			const auto* past = PastOf(current);
			return past ? past->runs.size() : 0;
		}

		// The session ended: no run is shared any more (the quests go on, each player's own). The runs finished or
		// turned down here stay known (a player keeps their id in a session when they come back), so a start sent
		// again never starts one here twice.
		void EndSession() { quests.clear(); }

		// A save loaded: the runs going are the loaded world's (its record's, Restore; each game shares its own again). Those
		// turned down here may be taken now; those finished here never start here again, nor for a while do their targets
		// (a save from before the reward would pay it twice).
		void Reloaded()
		{
			quests.clear();
			refused.clear();
		}

		// Another server: nothing of the last is going here. The runs finished in each session stay known in it (a player who
		// comes back to the first server finds them there), as do the targets finished here, and run numbers go on.
		void Clear()
		{
			quests.clear();
			refused.clear();
		}

		// The session the runs are of now (its welcome): a run finished is known in its own session only.
		void Bind(std::uint64_t a_session)
		{
			current = a_session;
			if (const auto it = std::ranges::find(pasts, a_session, &Past::session); it != pasts.end()) {
				std::rotate(it, it + 1, pasts.end());  // the one played most recently last
			} else {
				pasts.push_back(Past{ a_session, {}, {} });
			}
		}

		// A loaded save's runs finished (its record), in their sessions: known here from now on, with those known already.
		void Remember(const Saved& a_saved)
		{
			for (auto session = a_saved.finished.rbegin(); session != a_saved.finished.rend(); ++session) {
				for (const auto& run : session->runs) {
					Finish(run, session->session);
				}
			}
		}

	private:
		struct Done
		{
			std::vector<Protocol::RadiantFill> targets;
			Time                               at;  // when its run finished here
		};

		// The runs finished here in one session.
		struct Past
		{
			std::uint64_t    session = 0;
			std::set<Run>    runs;
			std::vector<Run> recent;  // the latest of them, the most recent last (saved)
		};

		[[nodiscard]] const Past* PastOf(std::uint64_t a_session) const
		{
			const auto it = std::ranges::find(pasts, a_session, &Past::session);
			return it != pasts.end() ? &*it : nullptr;
		}

		[[nodiscard]] bool FinishedRun(const Run& a_run) const
		{
			const auto* past = PastOf(current);
			return past && past->runs.contains(a_run);
		}

		// A run of a_session over here. A session not known here yet is taken for one played before the others (a save's).
		void Finish(const Run& a_run, std::uint64_t a_session)
		{
			auto it = std::ranges::find(pasts, a_session, &Past::session);
			if (it == pasts.end()) {
				it = pasts.insert(pasts.begin(), Past{ a_session, {}, {} });
			}
			if (it->runs.insert(a_run).second) {
				if (it->recent.size() >= MAX_SAVED_FINISHED) {
					it->recent.erase(it->recent.begin());
				}
				it->recent.push_back(a_run);
			}
		}

		// A run of the quest with these targets finished here at a_now (FinishedHere).
		void NoteDone(std::uint32_t a_quest, std::vector<Protocol::RadiantFill> a_targets, Time a_now)
		{
			if (a_targets.empty()) {
				return;
			}
			auto& targets = done[a_quest];
			std::erase_if(targets, [&](const Done& a_done) { return a_done.targets == a_targets; });
			if (targets.size() >= MAX_DONE) {
				targets.erase(targets.begin());
			}
			targets.push_back({ std::move(a_targets), a_now });
		}

		struct Instance
		{
			State                   state = State::kShared;
			std::vector<Run>        runs;      // the run (ours or a friend's) and any other found to have the same fills
			std::set<std::uint16_t> taken;     // friends' stages taken for it
			std::set<std::uint16_t> reported;  // stages that need no report from here (reported, sent with the start, or taken)
			std::vector<Protocol::RadiantFill> targets;  // TargetsOf its fills
			bool                    fresh = false;     // ours, seen to start
		};

		static constexpr std::size_t MAX_DONE = 32;  // targets kept for each quest, the oldest forgotten

		std::map<std::uint32_t, Instance>                                        quests;
		std::vector<Past>                                                        pasts;  // the runs finished here, by session, the one played most recently last
		std::uint64_t                                                            current = 0;  // the session bound (Bind)
		std::set<Run>                                                            refused;
		std::map<std::uint32_t, std::vector<Done>>                               done;  // the targets of runs finished here, by quest
		std::uint32_t                                                            serial = 0;
	};

	// ---- Runs whose actors are the owner's (Entry::spawned) ------------------------------------------

	// The friends' runs of quests whose actors are made at runtime, shared here and followed: the owner's actors stand
	// here through our copies of them, forced into the run's aliases as they are placed, and our own actors of the quest
	// are removed as they come (RadiantSync, Spawns). A run is followed from the moment it is shared here until its
	// quest stops here, its owner leaves or loads a save (their copies go with them: nothing of theirs stands here any
	// more; the run stays shared, so their send of the same run when they are back is followed again), or the session
	// ends. A run's fills are the owner's as last sent (sent again as an actor of theirs is shared). The quests whose
	// runs were followed here once are remembered (Once) until each stops here: only such a quest is ever run again as
	// this game's own when it is left hollow (HollowClock); a player's own run never is.
	class Followed
	{
	public:
		using Time = std::chrono::steady_clock::time_point;

		struct Entry
		{
			Run                                run;
			std::vector<Protocol::RadiantFill> fills;
			Time                               at{};  // when the run was last sent (followed, or followed again)
		};

		// The run is shared here with these fills (its start, or a newer send of it): followed from now on. True when it
		// is new here (another run of the quest, or none, was followed before): what was forced for the old one is forgotten.
		bool Follow(std::uint32_t a_quest, const Run& a_run, std::span<const Protocol::RadiantFill> a_fills, Time a_now = {})
		{
			auto&      entry = quests[a_quest];
			const bool fresh = entry.run != a_run;
			entry.run = a_run;
			entry.fills.assign(a_fills.begin(), a_fills.end());
			entry.at = a_now;
			once.insert(a_quest);
			return fresh;
		}

		[[nodiscard]] bool Follows(std::uint32_t a_quest) const { return quests.contains(a_quest); }

		// Whether a friend's run of the quest was followed here once, and the quest hasn't stopped here since (whether or
		// not it is followed now: the owner may be gone, or the session over).
		[[nodiscard]] bool Once(std::uint32_t a_quest) const { return once.contains(a_quest); }

		[[nodiscard]] const Entry* Find(std::uint32_t a_quest) const
		{
			const auto it = quests.find(a_quest);
			return it != quests.end() ? &it->second : nullptr;
		}

		[[nodiscard]] const std::map<std::uint32_t, Entry>& Entries() const { return quests; }

		// The player a_origin left the session or loaded a save: their runs are followed no more, but for one they sent
		// again within a_grace of now (their send came after the load the word is of: the server holds the word of a
		// second load within RELOAD_TOLD_EVERY of the first, and the owner's send from that load can come first; the run
		// is one they still have). The quests of those followed no more.
		std::vector<std::uint32_t> OwnerGone(std::uint32_t a_origin, Time a_now = {}, std::chrono::steady_clock::duration a_grace = {})
		{
			std::vector<std::uint32_t> out;
			for (auto it = quests.begin(); it != quests.end();) {
				if (it->second.run.origin == a_origin && !(a_grace > std::chrono::steady_clock::duration{} && a_now - it->second.at < a_grace)) {
					out.push_back(it->first);
					it = quests.erase(it);
				} else {
					++it;
				}
			}
			return out;
		}

		// The quest stopped here, or was run again as this game's own: its run, and that one was followed, are forgotten.
		void Ended(std::uint32_t a_quest)
		{
			quests.erase(a_quest);
			once.erase(a_quest);
		}

		// Nothing is followed any more (the session over, or another server): what was followed once stays known, as the
		// quests go on here.
		void Clear() { quests.clear(); }

		// Another world was loaded: nothing of this one's is known (its record says what was shared there).
		void Reset()
		{
			quests.clear();
			once.clear();
		}

		[[nodiscard]] std::size_t Size() const { return quests.size(); }

	private:
		std::map<std::uint32_t, Entry> quests;
		std::set<std::uint32_t>        once;
	};

	// ---- Where a followed run's actors are made ----------------------------------------------------
	//
	// A radiant that makes its actors at its start makes each at a reference alias: RRR07's courser at SynthBoss, which
	// the game takes from the references of the run's location. The location is forced to the owner's for a friend's
	// start, and so is that alias where the owner's reference for it is loaded here then (MakePlan). Where it is not (the
	// game keeps such a reference unloaded until a quest asks for it), the friend's game takes another reference of the
	// same location and makes its own actor there: the same job in both games, each game's courser in another building
	// (seen on the rig: the host's indoors at University Point, the friend's at a marker outdoors by the same location).
	// The friend's marker leads to their own, a copy of the owner's is placed only as the friend comes near it
	// (SpawnBook::PLACE_RANGE), and a friend who follows their marker may never do so.
	//
	// So, for a followed run, as long as it runs here: once the owner's reference is in memory here (the game has its
	// form; its cell need not be loaded), the alias is forced onto it (asked every PLACE_ASK_EVERY, PLACE_ASKS times at
	// most), and this game's own actor made at the other reference is moved to the owner's. An actor is moved once for
	// the job at most, and only one our player can't have met: the run is one this game's own start made in this play
	// session (PlaceBook::Started; of a run followed from a save it is not known whom our player met), the actor was
	// never loaded here since (PlaceBook::Loaded: it had 3D, or its cell was attached), its cell is not attached now, and
	// our player is not near where it goes (PlaceIsNear: never into our player's view). This game's marker then leads to
	// where the owner's actor stands; our copy of that is placed as our player comes near, and takes the actor's alias as
	// it always did (Encounters::RefillsOf), our own going then (Spawns::RemoveFollowedActor). While the owner's
	// reference is not in memory here nothing is done but to say so, once.
	//
	// Only the aliases listed here, each read from the game's files (tools/questscan.ps1 -Companion prints an alias's
	// "created at" and "from" aliases): an actor the quest's start makes, and the alias it is made at where the game picks
	// that one per run. One quest so far, RRR07: one actor, made once, at one reference of the place. The other quests of
	// the kind are left as they were (each game's actors where it made them) until each is argued and seen: RRR08 makes
	// seven at CurrentBoss, which the quest fills anew with each boss; RRR09 makes four and RRR10 six at one marker;
	// MinRecruit08's DungeonBoss may hold the place's boss actor, whose alias data a force would move to another actor;
	// BoSR03's squire and BoSR04's scribe are made as the job is taken, where a player meets them; InstR03NEW's three
	// stand at a marker each; InstR04 is RRR07's shape, unseen. An actor made at a unique or forced reference (RRR09's
	// and InstR04's at alias 0, InstR03NEW's 69 at 71) is in the same place in every game and is never listed.
	struct MadeAt
	{
		std::uint32_t quest = 0;  // Fallout4.esm's
		std::uint32_t actor = 0;  // the alias of an actor the start makes
		std::uint32_t at = 0;     // the alias it is made at

		bool operator==(const MadeAt&) const = default;
	};

	inline constexpr std::array MADE_AT{
		MadeAt{ 0x186C79, 5, 4 },  // RRR07: CourserTarget at SynthBoss (the location's boss)
	};

	enum class PlaceState : std::uint8_t
	{
		kSame,       // this game's alias holds the owner's reference
		kDiffers,    // it holds another (or nothing), and the owner's is in memory here
		kNotLoaded,  // it holds another, and the owner's is not in memory here: nothing to force it onto, or to move to
	};

	// An alias a followed run's actors are made at, as it is here.
	struct Place
	{
		std::uint32_t              at = 0;      // the alias
		std::uint32_t              theirs = 0;  // the owner's reference for it, a plugin's
		std::uint32_t              ours = 0;    // what this game's alias holds (0: nothing)
		PlaceState                 state = PlaceState::kSame;
		std::vector<std::uint32_t> actors;  // the aliases of the actors made at it

		bool operator==(const Place&) const = default;
	};

	// The places of a followed run (MADE_AT's, of the quest a_quest of the file a_file) that the owner's fills (a_fills,
	// as their game last sent them, in this game's load order) name by a plugin's reference: one the owner's game left
	// empty, or filled with what this game can't name (a reference made at runtime), is this game's own to pick.
	// a_here(alias): what this game's alias holds; a_inMemory(form): whether this game has that reference of a plugin's
	// in memory (its form: the cell it is in need not be loaded).
	template <class Here, class InMemory>
	std::vector<Place> PlacesOf(std::uint8_t a_file, std::uint32_t a_quest, std::span<const Protocol::RadiantFill> a_fills, Here&& a_here, InMemory&& a_inMemory)
	{
		std::vector<Place> out;
		if (a_file != 0) {
			return out;
		}
		for (const auto& row : MADE_AT) {
			if (row.quest != a_quest) {
				continue;
			}
			auto place = std::ranges::find(out, row.at, &Place::at);
			if (place == out.end()) {
				const auto fill = std::ranges::find_if(a_fills, [&](const Protocol::RadiantFill& a_fill) { return a_fill.kind == 0 && a_fill.alias == row.at; });
				if (fill == a_fills.end() || fill->form == 0 || (fill->form >> 24) == 0xFF) {
					continue;
				}
				const auto ours = a_here(row.at);
				out.push_back({ row.at, fill->form, ours, ours == fill->form ? PlaceState::kSame : a_inMemory(fill->form) ? PlaceState::kDiffers : PlaceState::kNotLoaded, {} });
				place = out.end() - 1;
			}
			place->actors.push_back(row.actor);
		}
		return out;
	}

	inline constexpr auto          PLACE_ASK_EVERY = std::chrono::seconds(5);
	inline constexpr std::uint32_t PLACE_ASKS = 3;
	// Our player this near the owner's reference, or in its room: none of ours is moved there (our copy of the owner's
	// actor is placed within SpawnBook::PLACE_RANGE, half of this, and what the game has loaded around our player
	// outdoors is well within it).
	inline constexpr float PLACE_NEAR = 12000.0f;

	// Whether our player is near the reference an actor would be moved to: in the same room (a_sameCell), or both outdoors
	// (a_outdoors) within PLACE_NEAR of it (a_distance, as the crow flies; another worldspace's reference at the same
	// numbers only holds the move back until our player walks on).
	constexpr bool PlaceIsNear(bool a_sameCell, bool a_outdoors, float a_distance)
	{
		return a_sameCell || (a_outdoors && a_distance < PLACE_NEAR);
	}

	// What was asked and moved for the followed runs' places, so each is asked a few times and told once.
	class PlaceBook
	{
	public:
		using Time = std::chrono::steady_clock::time_point;

		enum class Step : std::uint8_t
		{
			kWait,    // asked lately, or given up on
			kAsk,     // force the alias onto the owner's reference now
			kGiveUp,  // PLACE_ASKS asks and it still holds another: told once, not asked again
		};

		// The alias holds another reference than the owner's, which is in memory here.
		Step Differs(std::uint32_t a_quest, std::uint32_t a_at, std::uint32_t a_theirs, Time a_now)
		{
			auto& entry = Of(a_quest, a_at, a_theirs);
			if (entry.asks != 0 && a_now - entry.asked < PLACE_ASK_EVERY) {
				return Step::kWait;
			}
			if (entry.asks >= PLACE_ASKS) {
				return std::exchange(entry.givenUp, true) ? Step::kWait : Step::kGiveUp;
			}
			++entry.asks;
			entry.asked = a_now;
			return Step::kAsk;
		}

		// The owner's reference is not in memory here: true the first time, to say so once.
		bool NotLoaded(std::uint32_t a_quest, std::uint32_t a_at, std::uint32_t a_theirs) { return !std::exchange(Of(a_quest, a_at, a_theirs).waited, true); }

		// The alias holds the owner's reference: the asks it took, the first time it is seen so after one (0: it was this
		// game's own pick, or told already).
		std::uint32_t Same(std::uint32_t a_quest, std::uint32_t a_at, std::uint32_t a_theirs)
		{
			const auto it = places.find({ a_quest, a_at });
			if (it == places.end() || it->second.theirs != a_theirs || it->second.asks == 0 || std::exchange(it->second.held, true)) {
				return 0;
			}
			return it->second.asks;
		}

		// Whether the alias was asked onto this reference of the owner's (it was not this game's own pick: what was made
		// at the other is somewhere else).
		[[nodiscard]] bool Asked(std::uint32_t a_quest, std::uint32_t a_at, std::uint32_t a_theirs) const
		{
			const auto it = places.find({ a_quest, a_at });
			return it != places.end() && it->second.theirs == a_theirs && it->second.asks != 0;
		}

		// The run now followed is one this game's own start just made, in this play session: none of its actors was met
		// before. Only such a run's actors are ever moved (of a run followed from a save, or one the quest was running
		// for already, it is not known whom our player met).
		void Started(std::uint32_t a_quest) { started.insert(a_quest); }

		// This game's actor of the run is loaded here (it has 3D, or its cell is attached): our player may have met it,
		// so it stays where it is from now on, loaded or not.
		void Loaded(std::uint32_t a_quest, std::uint32_t a_local) { seen.emplace(a_quest, a_local); }

		// This game's actor (a_local) in the alias a_actor is to be moved to the owner's reference: true once for each,
		// whatever the owner's reference is by then (an alias the quest fills anew moves nothing a second time), and
		// only for one never loaded here in a run this game's start made.
		bool Moves(std::uint32_t a_quest, std::uint32_t a_actor, std::uint32_t a_local)
		{
			if (!started.contains(a_quest) || seen.contains({ a_quest, a_local })) {
				return false;
			}
			return moved.emplace(a_quest, a_actor, a_local).second;
		}

		// The run is followed no more (another run of the quest, its owner gone, the quest stopped here).
		void Forget(std::uint32_t a_quest)
		{
			std::erase_if(places, [&](const auto& a_entry) { return a_entry.first.first == a_quest; });
			std::erase_if(moved, [&](const auto& a_entry) { return std::get<0>(a_entry) == a_quest; });
			std::erase_if(seen, [&](const auto& a_entry) { return a_entry.first == a_quest; });
			started.erase(a_quest);
		}

		void Clear()
		{
			places.clear();
			moved.clear();
			seen.clear();
			started.clear();
		}

	private:
		struct Entry
		{
			std::uint32_t theirs = 0;
			std::uint32_t asks = 0;
			Time          asked{};
			bool          givenUp = false, waited = false, held = false;
		};

		// The entry for the alias and this reference of the owner's: a fresh one when the owner's fill changed.
		Entry& Of(std::uint32_t a_quest, std::uint32_t a_at, std::uint32_t a_theirs)
		{
			auto& entry = places[{ a_quest, a_at }];
			if (entry.theirs != a_theirs) {
				entry = Entry{ a_theirs };
			}
			return entry;
		}

		std::map<std::pair<std::uint32_t, std::uint32_t>, Entry>                             places;
		std::set<std::tuple<std::uint32_t, std::uint32_t, std::uint32_t>>                    moved;    // quest, actor alias, this game's actor
		std::set<std::pair<std::uint32_t, std::uint32_t>>                                    seen;     // quest, this game's actor: loaded here since
		std::set<std::uint32_t>                                                              started;  // quests whose followed run this game's start made
	};

	// The server tells the others of a player's load at most this often (Server::Options::reloadToldEvery), holding the
	// word of a sooner one until it is up: the owner's send of their runs from that load can come before the word of it.
	inline constexpr auto RELOAD_TOLD_EVERY = std::chrono::seconds(2);
	// A run its owner sent again within this of the word of their load is one they still have (Followed::OwnerGone).
	inline constexpr auto RELOAD_GRACE = RELOAD_TOLD_EVERY + std::chrono::seconds(1);

	// A run's start sent again (its fills changed: an actor of the owner's shared since names itself by its spawn id)
	// while an earlier send of it waits its turn here, or is being started: the newer fills replace the older, and the
	// stages it brings join those that came meanwhile (each is set once anyway, Book::Accept). True when it is the same
	// run (otherwise nothing is changed). How the job was given (intro) is kept from both: it is only ever set.
	inline bool Supersedes(Protocol::RadiantStart& a_pending, const Protocol::RadiantStart& a_newer)
	{
		if (a_pending.quest != a_newer.quest || a_pending.playerId != a_newer.playerId || a_pending.serial != a_newer.serial) {
			return false;
		}
		a_pending.fills = a_newer.fills;
		a_pending.intro |= a_newer.intro;
		if (a_newer.enemyFaction != 0) {
			a_pending.enemyFaction = a_newer.enemyFaction;  // a cache job's, read there since the first send
		}
		for (const auto stage : a_newer.stages) {
			if (std::ranges::find(a_pending.stages, stage) == a_pending.stages.end()) {
				a_pending.stages.push_back(stage);
			}
		}
		return true;
	}

	// Whether a_newer is another run of the same quest from the same friend: a_older is over, whether its end was heard or not.
	// (A game has one run of a quest at a time.)
	inline bool Replaced(const Protocol::RadiantStart& a_older, const Protocol::RadiantStart& a_newer)
	{
		return a_older.quest == a_newer.quest && a_older.playerId == a_newer.playerId && a_older.serial != a_newer.serial;
	}

	// A job whose target is gone for good (hollow, below) is run again as this game's own once it has been so this long:
	// a friend's run of it heard meanwhile (the owner back in the session, or their save loaded from inside the run)
	// is followed again instead, and nothing is lost.
	inline constexpr auto HOLLOW_JOB_WAIT = std::chrono::minutes(5);

	// What a target of an objective says of the job (ObjectiveHere): nothing when its alias isn't a reference alias of
	// the quest (a keyword, or none) or holds something that isn't an actor (a place's marker, filled by the start and
	// standing whatever became of the actors: it is the actors the job is about); else the alias is a target, standing
	// when its actor is here (enabled, not deleted; alive or dead), gone when it holds nothing or one that isn't.
	enum class Target : std::uint8_t
	{
		kNone,
		kGone,
		kStanding,
	};

	inline Target TargetOf(bool a_refAlias, bool a_held, bool a_actor, bool a_stands)
	{
		if (!a_refAlias || (a_held && !a_actor)) {
			return Target::kNone;
		}
		return a_held && a_stands ? Target::kStanding : Target::kGone;
	}

	// An objective of the quest as it is here (HollowJob): whether it is shown to the player and not done, and of the
	// aliases it points at, how many are targets (TargetOf) and how many of those stand.
	struct ObjectiveHere
	{
		bool        shown = false;
		std::size_t targets = 0;
		std::size_t standing = 0;

		void Add(Target a_target)
		{
			targets += a_target != Target::kNone ? 1 : 0;
			standing += a_target == Target::kStanding ? 1 : 0;
		}
	};

	// BGSQuestObjective::state: displayed (1), with completed (2) or failed (4) set once done. Open: shown and not done.
	inline bool ObjectiveOpen(std::int32_t a_state)
	{
		return (a_state & 1) != 0 && (a_state & 6) == 0;
	}

	// Whether a job with actors made at runtime is hollow here, its player left with an objective and nothing to do it
	// to: an open objective points at nothing that stands, and none of the actors the quest's own start made stands
	// either (a_createdStanding: an enabled one, alive or dead, in an alias the start created). Only a run that was
	// followed looks so: its own actors were removed as they came and its target alias was forced onto the owner's copy,
	// which no save keeps and which goes with the owner or the session. A job on offer shows no objective; one whose
	// target was killed has that objective done and the corpse in the alias while the next points at the giver; a run
	// of this game's own has its actor in the alias its start created, whether or not the target alias is forced yet
	// (To the Mattresses makes seven bosses and keeps the six it didn't pick disabled: those count for nothing).
	inline bool HollowJob(std::span<const ObjectiveHere> a_objectives, bool a_createdStanding)
	{
		return !a_createdStanding && std::ranges::any_of(a_objectives, [](const ObjectiveHere& a_objective) { return a_objective.shown && a_objective.targets > 0 && a_objective.standing == 0; });
	}

	// The jobs with actors made at runtime that are hollow here (HollowJob), and since when nothing has stood in for
	// each. A job's clock runs only while it is hollow with no friend's run of it followed (their actors are what
	// stands, and a followed job is often hollow: our own actors go as they come, and our copy of the owner's stands only
	// while their game has it loaded) and no friend's start of it waiting its turn or under way (it fills the aliases
	// itself), and starts over whenever one does. So a brief absence of the owner (a drop, a load, the session ending
	// and coming back) never counts the time before it: the wait is a wait for the owner's return. Our run is to be run
	// again as this game's own (the quest stopped and started again: its start picks a place and makes its actors afresh,
	// on offer at the giver as a fresh job) once a_friends (a friend's run of it was followed here: a player's own run
	// never is, whatever it looks like) and the clock reaches HOLLOW_JOB_WAIT.
	class HollowClock
	{
	public:
		using Time = std::chrono::steady_clock::time_point;

		// The quest polled: hollow or not, with a friend's run standing in or not (followed, or starting), a friend's or
		// not. True when it is to be run again now.
		bool Poll(std::uint32_t a_quest, bool a_hollow, bool a_standsIn, bool a_friends, Time a_now)
		{
			if (!a_hollow || a_standsIn || !a_friends) {
				since.erase(a_quest);
				return false;
			}
			const auto start = since.try_emplace(a_quest, a_now).first->second;
			return a_now - start >= HOLLOW_JOB_WAIT;
		}

		// How long the quest has been hollow with nothing standing in (none: it isn't, or it is still followed).
		[[nodiscard]] std::optional<std::chrono::steady_clock::duration> HollowFor(std::uint32_t a_quest, Time a_now) const
		{
			const auto it = since.find(a_quest);
			return it != since.end() ? std::optional{ a_now - it->second } : std::nullopt;
		}

		// The quest was run again (or stopped): counted from the start if it is ever hollow again.
		void Forget(std::uint32_t a_quest) { since.erase(a_quest); }

		// Another world was loaded: counted from the load.
		void Clear() { since.clear(); }

	private:
		std::map<std::uint32_t, Time> since;
	};
}
