#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_set>
#include <utility>
#include <vector>

// What some quest stages' scripts do, for setting another player's stages here. Kept free of the
// game so it can be tested.
namespace StageRules
{
	using Clock = std::chrono::steady_clock;

	// What a stage's script does (or a stage it sets, a few levels down, in its own quest or another).
	inline constexpr std::uint8_t kMoves = 1 << 0;   // moves the player (MoveTo, a door it makes them use), fades the screen out, takes away their controls,
	                                                 // or teleports their companion or Dogmeat along with them (FollowersScript.TryToTeleportCompanion, MQ302RRScript.TeleportFollowers, X6-88 moved to the relay)
	inline constexpr std::uint8_t kBridge = 1 << 1;  // ... and starts another shared quest or awards an achievement: needed all the same
	inline constexpr std::uint8_t kPays = 1 << 2;    // takes caps or ordinary items (not quest items) from the player: a bribe, a payment
	inline constexpr std::uint8_t kStory = 1 << 3;   // a side quest's stage that moves the main story or a faction's on
	inline constexpr std::uint8_t kFree = 1 << 4;    // a purchase whose price is a global its script reads: set with that price at 0 (PRICES)
	inline constexpr std::uint8_t kHostile = 1 << 5;  // turns a faction on the player (HOSTILE): it waits until none of that faction is near, never skipped; with kMoves too, the follow offer says "fighting"
	inline constexpr std::uint8_t kDebug = 1 << 6;    // a developer's quickstart, which only the console sets (IsDebug): never shared, neither reported nor set from a friend's, and what its script sets is not reported either (QUICKSTART_SETS);
	                                                  // a quickstart stage 0 is no start-up stage, not run as its quest starts (StartRule, Starting)
	inline constexpr std::uint8_t kEach = 1 << 7;     // a companion's quest: its script is the owner's (recruits, affinity, perks); a friend's game does only its EACH acts
	                                                  // (objectives, the world) and marks it done without running it. Bit 7: bit 6 is kDebug's; the byte is full.
	                                                  // Also a SAFE quest's stages with no companion and no driver, run only by the chooser's game (the
	                                                  // cult's office scene and strip: DN019JoinCult); a mirror of one makes its HOSTILE calls itself
	// What a stage does to its own player alone (the Hubologists' rads and extraction chair, their rank's global and bonus
	// spells, the objective that tracks them): never set from a friend's, as a payment isn't. The same bit as kPays (the
	// byte has no free one across the open changes); its own name so the rows say what they are, and OWN_STAGES (below)
	// names each one, so a row with the bit can be told for what it is (IsOwn; WhySkipped's log line).
	// And what harms the player who chose it: the submarine's warhead set off on the player (MS02 7) and Tinker Tom's
	// injection (DialogueRailroad 250). tools/questscan.ps1 -Harms lists every stage that places something on the player,
	// kills or hurts them or casts on them, for a look at each new game version.
	inline constexpr std::uint8_t kOwn = kPays;

	// The game files the rules are for (where a quest's form comes from). The values are tools/questscan.cs's indexes
	// (GearScan.MASTERS), not the game's load order.
	enum class File : std::uint8_t
	{
		kFallout4,
		kCoast,      // DLCCoast.esm, Far Harbor
		kRobot,      // DLCRobot.esm, Automatron
		kNukaWorld,  // DLCNukaWorld.esm
	};

	struct Rule
	{
		std::uint8_t  file;   // File
		std::uint32_t quest;  // form ID in its file
		std::uint16_t stage;
		std::uint8_t  flags;
		std::uint8_t  wait;  // tenths of a second its script waits after the stage is done (Utility.Wait, the player's MoveTo)
	};

	// Generated from the quest fragment scripts (Fallout4 - Misc.ba2, DLCCoast - Main.ba2), disassembled
	// and scanned for what each stage does to the player, following the stages each one sets. Only the
	// shared quests' stages that do one of these things, or wait. The bribes and payments were traced to
	// their items by hand (caps, a Stimpak, fusion cores, Jet, whiskey; quest items are left out: they
	// came from the quest). Story is only flagged in Fallout4.esm: Far Harbor files its own story as
	// side quests and main quests both. Sorted by file, quest and stage.
	// The dialogue quests (shared with the story since, see QuestFilter::IsDialogue) were scanned again for what their
	// stages take from the player (tools/questscan.ps1): five pay or sell, and two more, Home Plate's purchase
	// (DialogueDiamondCity 64 and 300), through the stage they set (kFree: see SHARED_REACHES_PAYS). What that scan sees: a
	// quest's own Fragment_Stage_ functions calling RemoveItem, RemoveAllItems, SellItem, RemoveItemByComponent, UnequipItem,
	// UnequipItemSlot or UnequipAll directly on Game.GetPlayer() or a PlayerRef property. In those it found no shared
	// quest's stage taking weapons, armor or the Pip-Boy, unequipping them, or emptying the inventory (RemoveAllItems is
	// only in MQ101, the opening, and DN019JoinCult, both misc quests, never shared). What it does not see: a call made
	// through the quest's own script (kmyQuest) or another script a fragment calls, through an alias that holds the
	// player (Alias_Player.GetRef()) or a variable it does not follow; a scene's, a dialogue line's or any other script's
	// that a stage starts; nor that a shared stage sets a stage of another quest, whose own taking is listed under that
	// quest (a misc one reads as never shared). So it is no proof that no shared stage does; OwnGear guards the local
	// player's gear from what the session itself does, not from what a stage's own scripts do once it is set.
	// kMoves is checked against tools/questscan.ps1 -Moves, which follows what the first scan did not: a call into the
	// quest's own script (kmyQuest.StartQuest) or any other script, a few calls deep, with a branch on a literal argument
	// followed one way (ControlToggle(1) gives the controls back), a stage of ANY quest a stage sets or starts, shared
	// or not, with that quest's start-up stages, and a scene a stage starts (Start() or ForceStart() on a Scene), into
	// every fragment of the scene and the stages its phases set. Dangerous Minds' lounger (MQ202 300) does nothing to the player itself:
	// it sets MQ203 10, whose MQ203Script.StartQuest fades out and moves the player into Kellogg's memory, and a joiner
	// catching up a friend's story was sent there (up to 0.10.1). Every stage it lists has kMoves here. MQ203's 0 and
	// MQ204's 0, debug stages (no start-up flag: never set in a game played through) that set MQ202 300 and MQ203 1000,
	// had no row once, as Starting() judged every stage that starts their quest by its 0 and no stage of MQ204 (The
	// Glowing Sea) would have been caught up; they are kDebug rows now, which StartRule never gives as a quest's start.
	// Automatron's and Nuka-World's rows (files 2 and 3) are tools/questscan.ps1 -Rules's output (the same scans, and a
	// wait of each fragment's literal Utility.Wait plus 2 s for each MoveTo of the player), its payments checked by hand:
	// Nuka-World's raids' 90 (DLC04RaidChaseOff, DLC04RaidCoerce: the settlement's caps) and DLC04MS02 500 (the space
	// suits and helmets unequipped and taken); the robot's head DLC01MQ04 200 and the drink DLC04DryRockGulch 218 take
	// are quest items, read from an alias. Most of their moves are the developers' quickstarts (stages 0-4, MoveTo a
	// debug marker), never set in a game played through: kDebug rows (below); DLC04MQ01 1000 sets DLC04MQ01Gauntlet 2500,
	// which walks the player through the Nuka-World station's stairwell door. Their other stage 0s that move the player
	// (DLC01MQ01's and DLC04MS02's: no start-up stage, a quickstart by their notes) are kDebug rows too; they had no row
	// once, and one typed at a console was set at a friend's. None is a bridge: an add-on's quests start here when the
	// player goes there.
	// The quests the host's sQuests = safe shares (QuestFilter::SAFE) have their rows from tools/questscan.ps1 -Safe -Rules
	// -Files 0,1,2,3, the same scans, their payments checked by hand: caps, a fern flower and a Nuka-Cola Quartz are
	// kPays; what a stage takes that is the quest's own (Far Harbor's fog condenser modules and its mirelurk carapaces
	// for Brooks, FFGoodneighbor03's HalluciGen gas canister) is not, as for the story's quest items. Most of their
	// moves are quickstarts too (DLC04MQ03 0-5, DLC04MS01 550: kDebug); the others (DN070 5 into the treasure's cave,
	// DLC03PostQuestTreasureDig 200's fade) move a joiner only along with the friend who did them. Their stage 0s that
	// move the player and are no start-up stage are kDebug where the scan proves them a developer's quickstart (nothing
	// in the game's files sets them: SafeScan.QuickStart in tools/questscan.cs; DN154, MS07, BoSM04Postquest, whose 0
	// sets the repeatable DN053 and BoS301's stages, and SILENT's MS05BTapes), never set from a friend's game. That
	// proof reads every script that can reach the quest: one that holds it in a property as its value, as an array's
	// element, in a struct's member, as one of its aliases (GetOwningQuest) or as a form list that lists it; what such a
	// script reads out of the property is taken for the quest, so where the scan can't tell which element it is the
	// stage 0 is judged as any other, not called a quickstart. The
	// objective-less quests it shares too (QuestFilter::SILENT) have theirs from the same scan: a few waits, two
	// quickstarts (DLC03MQ02Fight 5 and DLC04Grandchester 0, kDebug; so are DLC03MQ02Fight's 0, no start-up stage, which had
	// no row once, and the 1 that its 0 and 5 set), and
	// Grandchester's pre-war money and ticket, kPays. The pump regulators the Children of Atom's pump takes
	// (DLC03CoA_FFNucleus03_PumpHandler 20 and 30) are the quest's own, as the fog condenser modules: no row. What
	// their stages give (caps from a fight's prize or a reward) both players get, as a shared quest's reward.
	// SAFE's quests shared for their outcomes (tools/questscan.cs ALLOW_OUTCOMES: a faction's hostility, a settlement)
	// come from the same scan. A stage that turns a faction on the player (SetPlayerEnemy, SetEnemy with the player's
	// faction and neither side made neutral, someone put in a PlayerEnemy faction; itself or through what it calls and
	// sets: SafeScan.Hostile) is no row here but HOSTILE's (tools/questscan.ps1 -Hostile), theirs and every other shared
	// quest's alike: a friend's waits until none of that faction is near, and is never skipped (up to 0.16.1 these 18, DN036
	// 500, DN049's x49, the Nucleus's 70, Acadia's 200, Far Harbor S02 210 and Kiddie Kingdom's 600, 700 and 740, were
	// kMoves|kHostile rows, set only beside the friend who did it, else offered and then skipped, while the story's own
	// hostile stages had no row and reached a far friend at once). A kMoves row whose stage is HOSTILE's too and that is
	// judged (5 of them, no kBridge: MS17 465/467/470 into the Covenant's fight, InstMassFusion 30 the Brotherhood's
	// kick-out and InstKickOut 100; the others, such as BoSM02 2-9 and BoSM04
	// 2-4 into the airport's ghouls, RR304 20, Kiddie Kingdom's 6 and the Mechanist's lair's 8, are kDebug quickstarts, never judged) moves the player too: the hold first,
	// then the move's rules, and the offer to go with the friend says they are fighting; not gone with, the stage isn't set
	// (it would move them) but the faction it turns on the player is turned on them here all the same (Verdict::kHostileOnly,
	// HostileCall). Far Harbor's endings are HOSTILE's the same way: the nuke's 100 (the Children of Atom, through the
	// kick-out's 700 it sets; its row here is the wait the scan read), the wind farm's 50 (Far Harbor's town; its 5, a
	// DisablePlayerControls, is kMoves), the kick-out's 700 and Acadia's defence 100; and Nuka-World's raider kick-out 20
	// (the gangs, and Gage when he was a companion) and Power Play's 8 (the snubbed gang, which its script picks from the
	// DLC04EnemyGang the stage carries, CARRIES: a row for each of the three gangs, held for the one the carried value
	// names, HOSTILE_WHEN; its quickstarts 0-3, kMoves | kDebug, have none). Their payments: DN049 711's pre-war money and DLC04DialogueSettlement 110's bloodworm meat, kPays.
	// The add-ons' other faction outcomes, Combat Zone's and the end of The Big Dig's (2026-11-11) bring the developers'
	// quickstarts of CZ (1) and the Mechanist's lair (DLC01Lair 3-9; kDebug, never shared), a few waits, and the Hubologists' rows: their
	// donations (30-37) are kPays, and every other stage of theirs but 200 (turning them on the player, HOSTILE's) is kOwn,
	// read by hand: the rads cast on the player in the extraction chair (20-27), the donation's objective (40, 41, 100) and
	// the rank's global and bonus spells (50-57; 50 gives the robes too), each player's own sessions with them. The scan
	// writes them as it writes the rest (tools/questscan.cs RuleScan's OWN, the by-hand list: -Rules gives them kOwn
	// though the stage neither moves, takes nor waits, and -Own gives OWN_STAGES).
	// The objective-less quests that teleport the player or their companion (SILENT since 0.17: RRAct3Pickup,
	// InstituteTeleportEffects, DN136_Attack, DNPrime_BoS304, MQ302Post, read in their fragments and the scripts these
	// call) have their rows from the same scan, with the moves it cannot see given kMoves by hand: a companion or
	// Dogmeat teleported along (FollowersScript.TryToTeleportCompanion and TryToTeleportDogmeat in DN136_Attack 10's
	// Brotherhood branch, X6-88 moved to the relay in InstituteTeleportEffects 10), and the Institute's teleporter reached
	// through MQ206Min or MQ206BoS 1500 (RRAct3Pickup 1 and 2, as that row). The same by hand for the story's own
	// MQ302BoS 300 (it sets DN136_Attack 10) and MQ302RR 330 (MQ302RRScript.TeleportFollowers): up to 0.16.1 a far
	// friend's companion and Dogmeat were teleported into the Institute with the chooser, with no offer. And for the
	// pulse charge planted: MQ302 600 sets the faction's MQ302BoS 600, MQ302Min 1600 or MQ302RR 600 in every game, and
	// each starts that faction's charge-planted scene (MQ302BoS_Maxson_ChargePlanted 00112E46,
	// MQ302Min_Preston_ChargePlanted 0011386A, MQ302RR_Desdemona_ChargePlanted 00113870), whose end fragment teleports
	// the leader out, the player's companion and Dogmeat into the Institute (the faction quest script's TeleportFollowers)
	// and, 5 s on, the player to the relay marker (Game.GetPlayer().MoveTo): the four are kMoves, none a bridge (everything
	// after them comes from the host). By hand before 0.19, when the scan did not follow a scene's Start into the scene's
	// fragments; it does now (MoveScan's Scenes in tools/questscan.cs), and their waits are still the scene's lines, read
	// by hand (the scan reads a stage's own fragment's waits). The other stages it found that start such a scene, kMoves
	// since: MQ202 200 (the scene MQ202_010_MemoryLounger, a phase of which sets the lounger's 300) and the 170 that
	// sets it; MS19 8 (MS19ForsytheSamples sets 60, which takes the controls); MQ101TVStation 100 (MQ101TV_004_Interruption
	// sets 150, the pre-war opening); Inst307 80 (Inst307LibertyPrimeOnlineScene sets 85, which goes on to 99's move to
	// the Institute), the 70 that sets it and the airport battle's Inst307Fight 400 that sets the 70. Whether a scene
	// gets to that phase in a game whose player is elsewhere (a phase may wait for the player or for an actor that is
	// not loaded) the scan cannot tell, so a stage that starts one counts as moving the player: set beside the friend
	// who did it, else offered and then skipped, as the rest of kMoves. The scenes that move the player and that no
	// stage starts by its script (begun by a line of dialogue, a package or another scene, in the game of the player who
	// is there) are listed by -Moves after the stages: what they set is a row here already.
	// DNPrime_BoS304's rows are waits (its moves are Prime's and the synths'), MQ302Post has none (it moves the faction
	// leaders home after the ending; its 10 sets the ending's Institute kick-out, MQ302Min 2000, in the game that sets it,
	// so it has that stage's HOSTILE and DISMISSES rows, conditional both: no hold and no line).
	// The companions' quests shared as side quests (QuestFilter::COMPANION_QUESTS: Curie's, MacCready's) have theirs from
	// tools/questscan.ps1 -Companion, which lists every stage of theirs with what its fragment does, checked by hand. The
	// quest starts in the game of the player the companion is with (its owner, CompanionBook) and the affinity is theirs:
	// a stage whose script recruits or dismisses, allows or disallows the companion, changes their affinity or its
	// globals, gives them perks, keywords or factions, or starts a scene on aliases such a stage changed, is kEach. A
	// friend's game does only what EACH lists for it (the objectives, the world's changes, the quest's XP and its
	// completion) and marks it done without running its script; the game that drives the quest (DriveOf: the owner's, by
	// the mark its own scripts left in its save) sets it with its script. The rest are set as any shared stage: their
	// script runs in both games (an objective, a map marker, Mass Pike's gunners, Med-Tek's password).
	// The other companions' quests, shared by their type (Nick's MS07c, Cait's COMCaitQuest, Danse's BoS302) or as SAFE's
	// (MQ202NickPostSurgery), have kEach rows from the same scan (its -Quests) for what would recruit or dismiss a
	// friend's companion there: a quickstart's SetCompanion, Cait's chair (DisallowCompanion, whose DismissCompanion would
	// take her from a friend she followed) and AllowCompanion with MakeCompanionIfNoneCurrently or ForceCompanion
	// (FollowersScript: SetCompanion to whoever runs it; Cait's 255, MQ202NickPostSurgery's 90). AllowCompanion(actor,
	// False, False) only takes the actor out of DisallowedCompanionFaction and DisallowCompanion's DismissCompanion returns
	// unless the actor is the current companion: in a friend's game, where the companion is the owner's (NpcSync's copy,
	// nobody's there), those touch that copy alone, so MS07c's 210 (Nick runs to Eddie's bunker: its Eddie, triggers and
	// raiders are the world's) and 290-305, BoS302's 255 (Danse allowed again, the Brotherhood's ending) and
	// MQ202NickPostSurgery's 95 and 100 (allowed again; his affinity conditions, which the story's MQ204 200 sets in every
	// game through them anyway) run in both games as before. The affinity events those send (SendAffinityEvent) go to the
	// game's current companion, who isn't that companion in a friend's game. A kEach stage must be one no shared stage's
	// script sets (SHARED_SETS_EACH, from the scan): a plain shared stage that set one would run it with its script in a
	// friend's game, and the fresh-stage rule would then take that game for the quest's driver. That is why MS07cPostQuest
	// (Nick after Long Time Coming) stays unshared: MS07c's 305 sets its 5 in every game, so a friend's game would drive it,
	// and the owner's 20 (COMNick 80: SetCompanion) would recruit a second Nick there and dismiss that player's companion.
	// DogmeatQuest stays DENIED (QuestFilter.h: the shared MQ105 410 runs its 1 and 4 in each game, and marking them done
	// from a friend's first would leave that game's player without the dog), and ComX688 is X6-88's own recruit, dismissal
	// and affinity talks, each player's as every COM<Name> quest.
	// The developers' quickstarts on the way to a faction's kick-out (Mass Fusion's DN084 1-9 and BoS303 0-3; the airport
	// battle's Inst307Fight 0-8; The Nuclear Option's MQ302 0-3 and MQ302RR 10, MQ206 0 and the story helper's MQ00 10,
	// 30, 40, 50 and 60; the Minutemen's Min301 0-1 and MinDestBoS 0; the Railroad's RR303 1-4 and RR304 1, 2, 20, 25-27
	// and 30: each jumps the player to a later point of the quest or sets what play would have set by then, a faction's
	// kick-out included, and the game never sets one in play: only the console does; Inst307Fight's 0 and 1 and RR304's 1
	// are the ones the others go through, and play starts those quests at Inst307Fight 10 and RR304 100) are kDebug rows,
	// by hand in the scan (RuleScan's DEBUG in tools/questscan.cs, which says why for each; tools/questscan.ps1 -NeverSet
	// lists every stage that nothing the scan can see sets from play, with the designers' own notes on them, which is
	// where these were found): never shared, see IsDebug, and neither is what they set, see QUICKSTART_SETS. So are the
	// other quests' quickstarts that set a stage a friend's game would be sent (162 stages: the
	// Brotherhood's own quests' BoS100 to BoS305 and BoSM00 to BoSM04, the story's MQ105 0, MQ106, MQ202 to MQ204, the Railroad's
	// RR101, RR201, RR301 and RRM02, the Institute's, the add-ons' main quests, MS07c 190, MS16 89, MS05B 252 and 253,
	// DLC04MS01 550 and more), each with a designer's note naming it a debug, test or quick start; Nuka-World's
	// DLC04Grandchester 0, a move only, by its note "Quickstart"; the quickstarts of the quests shared since those were
	// listed (Combat Zone's 1, RRAct3Pickup 1-2, DLC03MQ00 10, DLC03CoA_DialogueNucleusEntrance 3, DLC03AtomM01_CombatStop 1,
	// the Mechanist's lair's DLC01Lair 3-9, Power Play's DLC04MQ05 0-3); and the SAFE and SILENT quests' stage 0s the scan
	// proves nothing sets from play (MS07, BoSM04Postquest, DN154, MS05BTapes: SafeScan.QuickStart): 184 kDebug rows
	// that far. And the developers' stages that only move the player, each by its note a debug teleport, warp, shortcut
	// or quickstart (MS07c 219 and 263, MS16 149, BoSM01 2-9, DLC03CoA_DialogueNucleus 1; the stage 0s that are no
	// start-up stage of BoS100Fight, BoSM01Postquest, DLC01MQ01, DLC04MS02, DLC01Lair and DLC03MQ02Fight; and the last
	// two's 1, the set-up only their quickstarts set): as plain kMoves rows they were reported, and a friend beside the
	// player who typed one was offered the trip to a debug marker; the four stage 0s with no row were set at a friend's
	// with no offer. 204 kDebug rows in all, and DN053 0 since Virgil's lab is SAFE's (by hand: the scan can't rule out that
	// CustomItemQuest's struct sets it, and leaves it out as a stage 0 that is no start-up stage): 205. A kDebug stage is not its quest's start-up stage, and no stage
	// that starts the quest is judged by it (StartRule). Left unmarked: DN070 5 (the rig's follow step sets it at the host's
	// console as a friend's stage that moves the player), DLC03MQ04_01 1 (a quickstart by its note, but the way into
	// DiMA's memories by its script: a SOLO way in, never set from a friend's), BoSM04Postquest 2 ("Warp to Dr. Li", no word of debug), the noted stages that neither
	// move the player nor set a stage a friend's game would be sent (a test of their own quest: the same small thing in
	// both games) and the -NeverSet stages with no such note; they are shared as their rows above say.
	inline constexpr Rule RULES[] = {
		{ 0, 0x003648, 64, kFree, 0 },   // DialogueDiamondCity: Home Plate bought from Geneva (sets FFDiamondCity02 10: its price, the key, the house)
		{ 0, 0x003648, 70, kPays, 0 },   // DialogueDiamondCity: the World Series bat sold for caps
		{ 0, 0x003648, 300, kFree, 0 },  // DialogueDiamondCity: Home Plate bought from the mayor (sets FFDiamondCity02 10 too)
		{ 0, 0x019955, 210, kPays, 0 },  // DialogueBunkerHill: 10 caps
		{ 0, 0x01CB51, 0, kMoves | kDebug, 40 },  // MS07a: MoveTo pPlayerDebugMarker [a quickstart]
		{ 0, 0x01CB51, 17, 0, 15 },
		{ 0, 0x01CB51, 18, 0, 5 },
		{ 0, 0x01CB51, 20, 0, 5 },
		{ 0, 0x01CB51, 27, 0, 30 },
		{ 0, 0x01CB51, 70, 0, 3 },
		{ 0, 0x01CB51, 120, 0, 10 },
		{ 0, 0x01CB51, 140, 0, 15 },
		{ 0, 0x01CB51, 200, 0, 10 },
		{ 0, 0x01CB51, 210, 0, 10 },
		{ 0, 0x01CC2A, 0, 0, 30 },  // MQ102 (below 10 the opening's: never shared, see IsOpening)
		{ 0, 0x01CC2A, 4, kMoves, 0 },  // the Pip-Boy's image-space effect
		{ 0, 0x01CC2A, 6, 0, 10 },
		{ 0, 0x01CC2A, 7, kMoves, 3 },
		{ 0, 0x01ED62, 40, kMoves, 0 },  // DialogueVault111 (the opening's: never shared, see IsOpening): into the cryopod
		{ 0, 0x02074B, 1, kMoves | kDebug, 20 },  // CZ (Combat Zone): the developers' quickstart, MoveTo CZDebugMarker [a quickstart]
		{ 0, 0x02074B, 200, 0, 10 },
		{ 0, 0x02074B, 250, 0, 20 },
		{ 0, 0x02074B, 265, 0, 2 },
		{ 0, 0x02125F, 30, kPays, 0 },  // FFDiamondCity03: a fern flower
		{ 0, 0x0229E6, 0, kMoves | kDebug, 20 },  // MQ105: MoveTo MQ105PlayerStartMarker [a quickstart]
		{ 0, 0x0229E6, 177, kPays, 0 },
		{ 0, 0x0229E7, 0, kMoves | kDebug, 40 },  // MQ106: MoveTo MQ106TestPlayerMarker [a quickstart]
		{ 0, 0x0229E7, 900, 0, 20 },
		{ 0, 0x0229E8, 0, kMoves | kBridge, 40 },  // MQ201
		{ 0, 0x0229E9, 0, kDebug, 0 },  // MQ202 [a quickstart]
		{ 0, 0x0229E9, 160, kMoves, 0 },  // MQ202
		{ 0, 0x0229E9, 170, kMoves, 0 },  // sets 200
		{ 0, 0x0229E9, 200, kMoves, 0 },  // starts the scene MQ202_010_MemoryLounger, a phase of which sets 300
		{ 0, 0x0229E9, 300, kMoves, 100 },  // the lounger: sets MQ203 10, whose script fades out and moves the player into Kellogg's memory
		{ 0, 0x0229EA, 0, kMoves | kDebug, 0 },  // MQ203: FadeOutGame (by MQ202 300) [a quickstart]
		{ 0, 0x0229EA, 1, kMoves | kDebug, 0 },  // FadeOutGame (by 10) [a quickstart]
		{ 0, 0x0229EA, 2, kMoves | kDebug, 0 },  // FadeOutGame (by 10) [a quickstart]
		{ 0, 0x0229EA, 3, kMoves | kDebug, 0 },  // FadeOutGame (by 10) [a quickstart]
		{ 0, 0x0229EA, 4, kMoves | kDebug, 0 },  // FadeOutGame (by 10) [a quickstart]
		{ 0, 0x0229EA, 5, kMoves | kDebug, 0 },  // FadeOutGame (by 10) [a quickstart]
		{ 0, 0x0229EA, 6, kMoves | kDebug, 0 },  // FadeOutGame (by 10) [a quickstart]
		{ 0, 0x0229EA, 7, kMoves | kDebug, 0 },  // FadeOutGame (by 10) [a quickstart]
		{ 0, 0x0229EA, 8, kMoves | kDebug, 0 },  // FadeOutGame (by 10) [a quickstart]
		{ 0, 0x0229EA, 10, kMoves, 100 },  // MQ203Script.StartQuest: into the memory
		{ 0, 0x0229EA, 100, 0, 0 },  // starts Amari's voice-over scene, which sets 120 (a SOLO row only: no move)
		{ 0, 0x0229EA, 120, 0, 0 },  // IntroDone: the memory's paused look (PausedImod) on the screen (a SOLO row only: no move)
		{ 0, 0x0229EA, 1000, kMoves, 111 },  // MQ203Script.FinishQuest: out of it, back on the lounger
		{ 0, 0x0229EC, 5, 0, 10 },  // MQ207
		{ 0, 0x0229EC, 10, 0, 1 },
		{ 0, 0x0229EC, 190, kMoves, 60 },
		{ 0, 0x0229EC, 200, 0, 10 },
		{ 0, 0x0229EE, 0, kDebug, 0 },  // MQ302 [a quickstart]
		{ 0, 0x0229EE, 1, kDebug, 0 },  // [a quickstart]
		{ 0, 0x0229EE, 2, kDebug, 0 },  // [a quickstart]
		{ 0, 0x0229EE, 3, kDebug, 0 },  // [a quickstart]
		{ 0, 0x0229EE, 300, 0, 20 },
		{ 0, 0x0229EE, 600, kMoves, 20 },  // MQ302: the pulse charge planted: sets the faction's MQ302BoS 600, MQ302Min 1600 or MQ302RR 600, whose charge-planted scene ends with the player's companion and Dogmeat teleported into the Institute and the player moved to the relay marker
		{ 0, 0x0229EE, 700, 0, 30 },
		{ 0, 0x0229EE, 750, kMoves, 80 },
		{ 0, 0x0229EE, 800, 0, 20 },
		{ 0, 0x0229EE, 850, kMoves | kBridge, 250 },  // fades to black for the ending
		{ 0, 0x0229EE, 855, kMoves | kBridge, 1 },  // the ending's slides
		{ 0, 0x0229F6, 0, kMoves, 20 },  // MS01
		{ 0, 0x0229F6, 1050, 0, 50 },
		{ 0, 0x0229F7, 7, kOwn, 0 },  // MS02, each player's own: its script places the submarine's nuclear blast on the player (EXPL 0019C0D7: damage 100000, radius 19000, through walls)
		{ 0, 0x0229F7, 17, kOwn, 0 },  // MS02Script.Freeze takes the controls with that blast, and nothing in the game ever calls its UnFreeze
		{ 0, 0x0229FC, 0, kDebug, 0 },  // MS07: a developer's quickstart (MoveTo TestMQ201PlayerMarker)
		{ 0, 0x0229FC, 50, 0, 10 },
		{ 0, 0x0229FC, 99, 0, 30 },
		{ 0, 0x0229FD, 35, kMoves, 75 },  // MS07b
		{ 0, 0x0229FD, 37, kMoves, 45 },
		{ 0, 0x0229FE, 0, kDebug | kEach, 0 },  // MS07c (Nick's Long Time Coming): the quickstarts, each SetCompanion(Nick) with his affinity at 999 and a MoveTo, none a start-up stage: never shared (MoveTo pPlayerTestMarker)
		{ 0, 0x0229FE, 1, kDebug | kEach, 0 },  // MoveTo pAudioTestMarker [a quickstart]
		{ 0, 0x0229FE, 190, kDebug | kEach, 0 },  // MoveTo pBunkerEntranceTestMarkerPlayer [a quickstart]
		{ 0, 0x0229FE, 217, 0, 10 },
		{ 0, 0x0229FE, 219, kMoves | kDebug, 20 },  // MoveTo pAudioTestMarker [a quickstart]
		{ 0, 0x0229FE, 220, kMoves, 3 },
		{ 0, 0x0229FE, 230, kMoves, 10 },
		{ 0, 0x0229FE, 250, 0, 20 },
		{ 0, 0x0229FE, 263, kMoves | kDebug, 20 },  // MoveTo pPlayerGraveTeleportMarker [a quickstart]
		{ 0, 0x022A00, 1275, 0, 5 },  // MS09
		{ 0, 0x022A00, 1290, 0, 20 },
		{ 0, 0x022A00, 1295, 0, 20 },
		{ 0, 0x022A00, 1330, 0, 20 },
		{ 0, 0x022A00, 1340, 0, 20 },
		{ 0, 0x022A02, 521, 0, 5 },  // MS11
		{ 0, 0x022A02, 522, 0, 5 },
		{ 0, 0x022A02, 523, 0, 10 },
		{ 0, 0x022A02, 524, 0, 5 },
		{ 0, 0x022A02, 525, 0, 10 },
		{ 0, 0x022A02, 526, 0, 5 },
		{ 0, 0x022A02, 775, 0, 20 },
		{ 0, 0x022A02, 900, 0, 30 },
		{ 0, 0x022A02, 930, 0, 31 },
		{ 0, 0x022A02, 975, 0, 30 },
		{ 0, 0x022A02, 1000, 0, 30 },
		{ 0, 0x022A04, 805, kPays, 0 },  // MS13
		{ 0, 0x022A07, 1, kMoves | kDebug, 20 },  // MS16: MoveTo PlayerStartSpot [a quickstart]
		{ 0, 0x022A07, 59, kMoves | kDebug, 50 },  // MoveTo temp29 [a quickstart]
		{ 0, 0x022A07, 70, 0, 10 },
		{ 0, 0x022A07, 89, kDebug, 20 },  // [a quickstart]
		{ 0, 0x022A07, 149, kMoves | kDebug, 30 },  // MoveTo temp50 [a quickstart]
		{ 0, 0x022A07, 199, kMoves, 30 },
		{ 0, 0x022A07, 260, 0, 5 },
		{ 0, 0x022A08, 0, 0, 5 },  // MS17
		{ 0, 0x022A08, 150, kMoves, 0 },
		{ 0, 0x022A08, 175, kMoves, 0 },
		{ 0, 0x022A08, 204, kMoves, 0 },
		{ 0, 0x022A08, 315, 0, 10 },
		{ 0, 0x022A08, 331, 0, 10 },
		{ 0, 0x022A08, 350, kMoves, 0 },
		{ 0, 0x022A08, 450, 0, 10 },
		{ 0, 0x022A08, 465, kMoves, 10 },
		{ 0, 0x022A08, 467, kMoves, 10 },
		{ 0, 0x022A08, 470, kMoves, 10 },
		{ 0, 0x022A0A, 8, kMoves, 0 },  // MS19: starts the scene MS19ForsytheSamples, which sets 60
		{ 0, 0x022A0A, 60, kMoves, 0 },  // MS19Script.Freeze takes the controls
		{ 0, 0x0254B7, 0, kDebug, 0 },  // DN154: a developer's quickstart (MoveTo DN154_QuickstartMarker)
		{ 0, 0x026340, 1, kMoves, 20 },  // DN121
		{ 0, 0x026340, 2, kMoves, 20 },
		{ 0, 0x026340, 3, kMoves | kBridge, 20 },
		{ 0, 0x026340, 4, kMoves | kBridge, 20 },
		{ 0, 0x026340, 454, 0, 10 },
		{ 0, 0x027411, 0, kEach, 0 },  // COMMacCreadyQuest (EACH): the quickstart, MoveTo Goodneighbor's start marker, then 30 (the hire's caps): none of it here
		{ 0, 0x027411, 30, kPays, 0 },  // the hire: 250 caps (and SetAvailableToBeCompanion, COMMacCready 80, FFGoodneighbor06 100); any of 30/40/50 done marks the game that drives his quest (DRIVERS)
		{ 0, 0x027411, 40, kPays, 0 },  // 200 caps
		{ 0, 0x027411, 50, kPays, 0 },  // 100 caps
		{ 0, 0x027411, 120, kEach, 0 },  // his affinity's global, the hire's caps given back
		{ 0, 0x027411, 255, kEach, 0 },  // his affinity's global, the cure taken (a quest item); completes and stops the quest (a mirror doesn't stop it: EACH)
		{ 0, 0x027556, 442, 0, 1 },  // MS04
		{ 0, 0x027556, 445, 0, 1 },
		{ 0, 0x027556, 1230, 0, 1 },
		{ 0, 0x0284BC, 40, 0, 30 },  // DN015
		{ 0, 0x02B759, 16, 0, 30 },  // DN058
		{ 0, 0x02BF20, 0, kDebug, 0 },  // BoS200 [a quickstart]
		{ 0, 0x02BF21, 0, kMoves | kBridge, 40 },  // BoS201
		{ 0, 0x02BF21, 1, kMoves | kDebug, 40 },  // BoS201: MoveTo BoS201DanseRoofMarker [a quickstart]
		{ 0, 0x02BF21, 2, kMoves | kDebug, 40 },  // MoveTo BoS201QuickStartPostMarker [a quickstart]
		{ 0, 0x02BF21, 3, kMoves | kDebug, 40 },  // MoveTo BoSPlayerPrydwenMarker [a quickstart]
		{ 0, 0x02BF21, 4, kMoves | kDebug, 40 },  // MoveTo BoSPlayerPrydwenMarker [a quickstart]
		{ 0, 0x02BF21, 10, 0, 120 },
		{ 0, 0x02BF21, 35, kMoves | kDebug, 20 },  // MoveTo BoS201QuickStartPostMarker [a quickstart]
		{ 0, 0x02BF21, 45, kMoves, 0 },
		{ 0, 0x02BF21, 140, 0, 10 },
		{ 0, 0x02C8CB, 200, 0, 1 },  // RR302
		{ 0, 0x02C8CB, 10100, 0, 1 },
		{ 0, 0x02C8CB, 10800, 0, 1 },
		{ 0, 0x033527, 3, kPays, 0 },  // V81_03
		{ 0, 0x033527, 550, kPays, 0 },
		{ 0, 0x03A457, 0, 0, 10 },  // Min02
		{ 0, 0x03E0C1, 90, kPays, 0 },  // MinRadiantOwned03ChangeLocOnly
		{ 0, 0x03F244, 5, kPays, 0 },    // DialogueVault81: 5 caps
		{ 0, 0x03F244, 645, kPays, 0 },  // DialogueVault81: 25 fertilizer sold
		{ 0, 0x043275, 1, kMoves | kDebug, 1 },  // RR303: DisablePlayerControls (by RR101 600) [a quickstart]
		{ 0, 0x043275, 2, kDebug, 1 },  // [a quickstart]
		{ 0, 0x043275, 3, kDebug, 0 },  // [a quickstart]
		{ 0, 0x043275, 4, kDebug, 0 },  // [a quickstart]
		{ 0, 0x043275, 110, 0, 10 },
		{ 0, 0x043275, 200, 0, 1 },
		{ 0, 0x043275, 800, kMoves, 0 },
		{ 0, 0x043275, 900, 0, 100 },
		{ 0, 0x043275, 910, 0, 100 },
		{ 0, 0x043275, 1100, 0, 30 },
		{ 0, 0x043275, 1150, 0, 100 },
		{ 0, 0x043275, 11200, 0, 100 },
		{ 0, 0x04402C, 0, kMoves | kDebug, 20 },  // BoSM02: MoveTo BoSMQuickstartMarker [a quickstart]
		{ 0, 0x04402C, 1, kDebug, 0 },  // [a quickstart]
		{ 0, 0x04402C, 2, kMoves | kDebug, 20 },  // MoveTo BoSM02SupplyDepotQuickstartMarker [a quickstart]
		{ 0, 0x04402C, 3, kMoves | kDebug, 20 },  // MoveTo BoSM02SupplyDepotQuickstartMarker [a quickstart]
		{ 0, 0x04402C, 4, kMoves | kDebug, 20 },  // MoveTo BoSM02PrydwenBerthsQuickstartMarker [a quickstart]
		{ 0, 0x04402C, 5, kMoves | kDebug, 20 },  // MoveTo temp14 [a quickstart]
		{ 0, 0x04402C, 6, kMoves | kDebug, 20 },  // MoveTo BoSM02SupplyDepotQuickstartMarker [a quickstart]
		{ 0, 0x04402C, 7, kMoves | kDebug, 20 },  // MoveTo DN165_BostonAirportRuinsCOCMarker [a quickstart]
		{ 0, 0x04402C, 8, kMoves | kDebug, 20 },  // MoveTo BoSM02ConfrontationQuickstartMarker [a quickstart]
		{ 0, 0x04402C, 9, kMoves | kDebug, 20 },  // MoveTo BoSMQuickstartMarker [a quickstart]
		{ 0, 0x04402C, 150, 0, 60 },
		{ 0, 0x04402C, 210, kMoves, 0 },
		{ 0, 0x04542B, 711, kPays, 0 },  // DN049: RemoveItem(PrewarMoney x5000); its x49 stages, each shop's robots turned on the player, are HOSTILE's
		{ 0, 0x04542B, 856, 0, 50 },
		{ 0, 0x0459D2, 0, 0, 1 },  // RR101
		{ 0, 0x0459D2, 5, kDebug, 0 },  // [a quickstart]
		{ 0, 0x0459D2, 6, kDebug, 0 },  // [a quickstart]
		{ 0, 0x0459D2, 600, kMoves, 40 },
		{ 0, 0x0459D2, 710, 0, 3 },
		{ 0, 0x0498B5, 0, kMoves | kDebug, 20 },  // InstM01_OLD: MoveTo InstM03Playtest1 [a quickstart]
		{ 0, 0x0498B5, 35, kPays, 0 },   // 500 caps, as InstM01's 35
		{ 0, 0x0502AC, 100, kPays, 0 },  // FFDiamondCity08: the Nuka-Cola given to Sheffield (and its affinity event): a payment, never a friend's (SAFE, by hand with the companions' quests)
		{ 0, 0x0537FC, 0, kMoves | kDebug, 40 },  // BoS201B: MoveTo BoS201BStart [a quickstart]
		{ 0, 0x0537FF, 0, kMoves | kBridge, 60 },  // BoS202
		{ 0, 0x0537FF, 1, kMoves | kDebug, 40 },  // BoS202: MoveTo BoS202IntStart [a quickstart]
		{ 0, 0x0537FF, 2, kMoves | kDebug, 40 },  // MoveTo BoS202PilotStartMarker [a quickstart]
		{ 0, 0x0537FF, 30, kOwn, 0 },  // each player's own: the vertibird's passenger made a ghost, without fast travel, until their own flight ends
		{ 0, 0x0537FF, 50, kMoves, 0 },
		{ 0, 0x055BE4, 0, kDebug, 0 },  // MinVsInst [a quickstart]
		{ 0, 0x055BE4, 1, kDebug, 0 },  // [a quickstart]
		{ 0, 0x055BE4, 1500, 0, 10 },  // MinVsInst
		{ 0, 0x05BC93, 1, kDebug, 0 },  // [a quickstart]
		{ 0, 0x05BC93, 250, kOwn, 0 },  // DialogueRailroad, each player's own: Tinker Tom's injection takes nine tenths of the player's health
		{ 0, 0x05DDAB, 0, kMoves | kDebug, 20 },  // BoS100: MoveTo BoS00Start [a quickstart]
		{ 0, 0x05DEE4, 0, kStory, 0 },  // Min01
		{ 0, 0x05DEE4, 1, kStory, 0 },
		{ 0, 0x05DEE4, 20, kStory, 0 },
		{ 0, 0x05DEE4, 215, kStory, 0 },
		{ 0, 0x05DEE4, 220, kStory, 0 },
		{ 0, 0x05DEE4, 1500, kStory, 0 },
		{ 0, 0x05DEE4, 2000, kStory, 0 },
		{ 0, 0x05DEE4, 2010, kStory, 0 },
		{ 0, 0x05DEE4, 2100, kStory, 0 },  // Stop(): with 1500 and 2000 left out, the quest would end unfinished
		{ 0, 0x05FD90, 410, 0, 10 },  // RRM01
		{ 0, 0x064C66, 177, 0, 30 },  // DN009_MQ205
		{ 0, 0x064C66, 190, 0, 30 },
		{ 0, 0x064EC7, 0, kMoves | kBridge, 20 },  // BoSR01
		{ 0, 0x068D7B, 0, kMoves | kDebug, 20 },  // BoS100Fight: MoveTo CambridgePDMapMarkerHeadingRef [a quickstart]
		{ 0, 0x06B500, 0, kMoves | kDebug, 0 },  // MQ204: FadeOutGame (by MQ203 1000) [a quickstart]
		{ 0, 0x06D646, 1, kMoves | kDebug, 20 },  // DN084: MoveTo DN084_BoS303QuickstartMarker [a quickstart]
		{ 0, 0x06D646, 2, kMoves | kDebug, 20 },  // MoveTo temp21 (by InstMassFusion 30) [a quickstart]
		{ 0, 0x06D646, 3, kMoves | kDebug, 60 },  // MoveTo DN084_DescentQuickstartMarker [a quickstart]
		{ 0, 0x06D646, 4, kMoves | kDebug, 60 },  // MoveTo DN084_DescentQuickstartMarker [a quickstart]
		{ 0, 0x06D646, 5, kMoves | kDebug, 20 },  // MoveTo DN084_LabQuickstartMarker [a quickstart]
		{ 0, 0x06D646, 6, kMoves | kDebug, 20 },  // MoveTo DN084_LabQuickstartMarker [a quickstart]
		{ 0, 0x06D646, 7, kMoves | kDebug, 20 },  // MoveTo DN084_FinalBattleQuickstartMarker [a quickstart]
		{ 0, 0x06D646, 8, kMoves | kDebug, 20 },  // MoveTo DN084_FinalBattleQuickstartMarker [a quickstart]
		{ 0, 0x06D646, 9, kMoves | kDebug, 0 },  // MoveTo DN084_DescentQuickstartMarker (by 3) [a quickstart]
		{ 0, 0x06D646, 225, 0, 45 },
		{ 0, 0x06D646, 230, 0, 45 },
		{ 0, 0x06D646, 242, 0, 20 },
		{ 0, 0x06D646, 260, 0, 30 },
		{ 0, 0x06D646, 350, 0, 42 },
		{ 0, 0x06D646, 360, 0, 30 },
		{ 0, 0x06D646, 370, 0, 20 },
		{ 0, 0x06D646, 372, 0, 15 },
		{ 0, 0x06D646, 375, 0, 10 },
		{ 0, 0x06D646, 377, 0, 20 },
		{ 0, 0x06D646, 379, 0, 10 },
		{ 0, 0x06D646, 382, 0, 20 },
		{ 0, 0x06D646, 395, 0, 38 },
		{ 0, 0x06F5C1, 0, kMoves | kDebug, 20 },  // BoS101: MoveTo BoS101PlayerStartMarker [a quickstart]
		{ 0, 0x06F5C1, 1, kMoves | kDebug, 20 },  // MoveTo BoS01PlayerDebugStart [a quickstart]
		{ 0, 0x06F5C1, 2, kMoves | kDebug, 20 },  // MoveTo BoS101QSPlayerMarker [a quickstart]
		{ 0, 0x06FA37, 222, 0, 1 },  // RR102
		{ 0, 0x06FA37, 250, 0, 10 },
		{ 0, 0x06FA37, 700, 0, 50 },
		{ 0, 0x06FA37, 725, 0, 10 },
		{ 0, 0x07CC61, 10, kDebug, 0 },  // RR301 [a quickstart]
		{ 0, 0x07CC61, 100, 0, 1 },  // RR301
		{ 0, 0x07CC61, 200, 0, 10 },
		{ 0, 0x07CC61, 210, 0, 20 },
		{ 0, 0x082579, 250, kPays, 0 },  // MS13NelsonDies: 2000 caps (a radiant's run: RadiantRules::Entry::kill)
		{ 0, 0x084E40, 400, kPays, 0 },  // MS13MarowskiRevenge: caps
		{ 0, 0x08806F, 310, kPays, 0 },  // MS13PaulDies: caps to Darcy (a radiant's run: RadiantRules::Entry::kill)
		{ 0, 0x0986C7, 0, kMoves | kDebug, 20 },  // InstM01: MoveTo InstM03Playtest1 [a quickstart]
		{ 0, 0x0986C7, 35, kPays, 0 },
		{ 0, 0x099848, 90, kPays, 0 },  // MinRecruit02
		{ 0, 0x09F09F, 15, 0, 20 },  // FFDiamondCity07FIN
		{ 0, 0x09FF4E, 0, kMoves | kBridge, 60 },  // BoS203
		{ 0, 0x0A274B, 0, kDebug, 0 },  // Inst305 [a quickstart]
		{ 0, 0x0A274B, 10, kMoves, 0 },
		{ 0, 0x0A274B, 60, 0, 50 },
		{ 0, 0x0A8257, 0, kMoves | kDebug, 20 },  // InstM02: MoveTo InstM04Playtest1 [a quickstart]
		{ 0, 0x0A8BAF, 5, kDebug, 10 },  // RRM02 [a quickstart]
		{ 0, 0x0A8BAF, 75, 0, 3 },
		{ 0, 0x0A8BAF, 100, 0, 8 },
		{ 0, 0x0A8BAF, 400, 0, 40 },
		{ 0, 0x0AA778, 0, 0, 10 },  // Min03
		{ 0, 0x0AA778, 400, 0, 10 },
		{ 0, 0x0ABF55, 500, 0, 30 },  // DN029FirstWave
		{ 0, 0x0AC7B3, 0, kDebug, 0 },  // Inst306 [a quickstart]
		{ 0, 0x0AC7B3, 20, 0, 50 },  // Inst306
		{ 0, 0x0ADCA6, 0, 0, 20 },  // DN029SecondWaveA
		{ 0, 0x0ADCE5, 0, kMoves | kDebug, 20 },  // BoSM04: MoveTo BoSMQuickstartMarker [a quickstart]
		{ 0, 0x0ADCE5, 1, kDebug, 0 },  // [a quickstart]
		{ 0, 0x0ADCE5, 2, kMoves | kDebug, 20 },  // MoveTo BoSM04VirgilQuickstartMarker [a quickstart]
		{ 0, 0x0ADCE5, 3, kMoves | kDebug, 20 },  // MoveTo BoSM04VirgilQuickstartMarker [a quickstart]
		{ 0, 0x0ADCE5, 4, kMoves | kDebug, 20 },  // MoveTo BoSMQuickstartMarker [a quickstart]
		{ 0, 0x0ADCE7, 0, kDebug, 0 },  // DN053: MoveTo MQ204VirgilInteriorMarkerRef, Virgil and the player (no start-up stage; nothing the scan follows sets it but, maybe, CustomItemQuest's struct) [a quickstart, by hand]
		{ 0, 0x0AE44C, 200, 0, 10 },  // DN029SecondWaveB
		{ 0, 0x0AE44C, 500, 0, 30 },
		{ 0, 0x0AE51C, 0, kMoves | kBridge, 60 },  // BoS301
		{ 0, 0x0AE51C, 1, kMoves | kBridge, 60 },
		{ 0, 0x0AE51C, 2, kMoves | kBridge, 90 },
		{ 0, 0x0AE51C, 3, kMoves | kBridge, 90 },
		{ 0, 0x0AE51C, 4, kMoves | kBridge, 90 },
		{ 0, 0x0AE51C, 65, 0, 50 },
		{ 0, 0x0AE51C, 75, 0, 50 },
		{ 0, 0x0AE51C, 76, 0, 50 },
		{ 0, 0x0AE51C, 90, 0, 50 },
		{ 0, 0x0B1752, 0, kDebug, 0 },  // MQ206 [a quickstart]
		{ 0, 0x0B1752, 40, 0, 10 },  // MQ206
		{ 0, 0x0B1752, 500, kMoves | kBridge, 1 },
		{ 0, 0x0B1752, 1000, kMoves | kBridge, 40 },  // the teleporter: the only way into the Institute
		{ 0, 0x0B1752, 1050, 0, 20 },
		{ 0, 0x0B1D79, 0, kMoves | kDebug, 0 },  // BoSM01: MoveTo BoSM01_WarpPoliceStation (by 2) [a quickstart]
		{ 0, 0x0B1D79, 1, kMoves | kDebug, 20 },  // MoveTo BoSMQuickstartMarker [a quickstart]
		{ 0, 0x0B1D79, 2, kMoves | kDebug, 20 },  // MoveTo BoSM01_WarpPoliceStation [a quickstart]
		{ 0, 0x0B1D79, 3, kMoves | kDebug, 20 },  // MoveTo BoSM01_WarpVarham [a quickstart]
		{ 0, 0x0B1D79, 4, kMoves | kDebug, 20 },  // MoveTo BoSM01_WarpAstlin [a quickstart]
		{ 0, 0x0B1D79, 5, kMoves | kDebug, 20 },  // MoveTo BoSM01_WarpFaris [a quickstart]
		{ 0, 0x0B1D79, 6, kMoves | kDebug, 20 },  // MoveTo BoSM01_WarpBrandis [a quickstart]
		{ 0, 0x0B1D79, 7, kMoves | kDebug, 20 },  // MoveTo BoSM01_WarpPoliceStation [a quickstart]
		{ 0, 0x0B1D79, 8, kMoves | kDebug, 20 },  // MoveTo BoSMQuickstartMarker [a quickstart]
		{ 0, 0x0B1D79, 9, kMoves | kDebug, 20 },  // MoveTo BoSM01_WarpPrydwen [a quickstart]
		{ 0, 0x0B1F1C, 0, 0, 1 },  // RRR01b
		{ 0, 0x0B26BC, 1400, kMoves | kBridge, 1 },  // MQ206RR
		{ 0, 0x0B26BC, 1500, kMoves | kBridge, 40 },
		{ 0, 0x0B26BD, 1400, kMoves | kBridge, 1 },  // MQ206BoS
		{ 0, 0x0B26BD, 1500, kMoves | kBridge, 40 },
		{ 0, 0x0B26BE, 1400, kMoves | kBridge, 1 },  // MQ206Min
		{ 0, 0x0B26BE, 1500, kMoves | kBridge, 40 },
		{ 0, 0x0B26C2, 300, 0, 1 },  // RRR04
		{ 0, 0x0B2D47, 0, kMoves | kDebug, 20 },  // InstM03: MoveTo InstM03Playtest1 [a quickstart]
		{ 0, 0x0B2D48, 5, kDebug, 0 },  // RR201 [a quickstart]
		{ 0, 0x0B2D48, 10, kDebug, 0 },  // [a quickstart]
		{ 0, 0x0B2D48, 15, kDebug, 0 },  // [a quickstart]
		{ 0, 0x0B2D48, 20, kDebug, 0 },  // [a quickstart]
		{ 0, 0x0B2D48, 25, kDebug, 0 },  // [a quickstart]
		{ 0, 0x0B2D48, 125, 0, 1 },  // RR201
		{ 0, 0x0B2D48, 1050, 0, 1 },
		{ 0, 0x0B3562, 0, kMoves | kDebug, 20 },  // BoSM01Postquest: MoveTo temp2 [a quickstart]
		{ 0, 0x0B8464, 15, 0, 20 },  // V81_00_Intro
		{ 0, 0x0B8464, 400, kPays, 0 },
		{ 0, 0x0B9F9D, 0, kMoves | kDebug, 40 },  // BoS302: MoveTo BoS302PlayerMarker [a quickstart]
		{ 0, 0x0B9F9D, 1, kMoves | kDebug, 40 },  // MoveTo BoS302PlayerBunkerGo [a quickstart]
		{ 0, 0x0B9F9D, 2, kMoves | kDebug, 40 },  // MoveTo BoS302PlayerBunkerExitGo [a quickstart]
		{ 0, 0x0B9F9D, 155, 0, 100 },
		{ 0, 0x0BA4F2, 100, kMoves, 0 },  // MQ101TVStation: starts the scene MQ101TV_004_Interruption, which sets 150
		{ 0, 0x0BA4F2, 150, kMoves | kPays, 0 },  // sets a stage of MQ101, the pre-war opening, whose start-up stage takes the controls and empties the inventory (RemoveAllItems)
		{ 0, 0x0BA4F2, 200, kMoves | kPays, 0 },
		{ 0, 0x0BACFF, 0, kMoves, 20 },  // Inst307
		{ 0, 0x0BACFF, 30, 0, 50 },
		{ 0, 0x0BACFF, 35, kMoves, 60 },
		{ 0, 0x0BACFF, 40, 0, 20 },
		{ 0, 0x0BACFF, 70, kMoves, 0 },  // sets 80
		{ 0, 0x0BACFF, 80, kMoves, 0 },  // starts the scene Inst307LibertyPrimeOnlineScene, which sets 85, and that 90 and 99: MoveTo the Institute
		{ 0, 0x0BACFF, 85, kMoves, 118 },
		{ 0, 0x0BACFF, 90, kMoves, 118 },
		{ 0, 0x0BACFF, 99, kMoves, 60 },
		{ 0, 0x0BACFF, 100, 0, 150 },
		{ 0, 0x0BAD00, 30, kMoves | kBridge, 0 },  // Inst308: the ending's slides
		{ 0, 0x0BAD00, 40, kMoves, 20 },
		{ 0, 0x0BDB04, 0, 0, 10 },  // MinDefendCastle
		{ 0, 0x0C30DC, 0, kMoves | kBridge, 20 },  // BosR02
		{ 0, 0x0C3309, 91, kMoves | kPays, 0 },  // MQ101SanctuaryHills: the same
		{ 0, 0x0C3309, 500, kMoves | kPays, 0 },
		{ 0, 0x0C5093, 400, kEach, 0 },  // DN019JoinCult: the leader's office scene (StartOfficeScene), the chooser's [by hand]
		{ 0, 0x0C5093, 500, kEach, 0 },  // the cult turned on the player (HOSTILE: turned here all the same) and the office scene; EACH: objective 10 [by hand]
		{ 0, 0x0C5093, 600, kEach, 0 },  // everything the player carries given to the leader (RemoveAllItems) and the office scene: the chooser's alone [by hand]
		{ 0, 0x0C5093, 700, kPays, 0 },  // 500 caps paid to Thomas for the door [by hand]
		{ 0, 0x0C5093, 710, kEach, 0 },  // Thomas threatened: sets 720, which sets 400 (the office scene) [by hand]
		{ 0, 0x0C5093, 720, kEach, 0 },  // sets 400 (the office scene) [by hand]
		{ 0, 0x0C8675, 0, kMoves | kBridge, 60 },  // BoSR03
		{ 0, 0x0C9B0B, 10, kDebug, 0 },  // MQ00 [a quickstart]
		{ 0, 0x0C9B0B, 30, kDebug, 0 },  // [a quickstart]
		{ 0, 0x0C9B0B, 40, kDebug, 0 },  // [a quickstart]
		{ 0, 0x0C9B0B, 50, kMoves | kDebug, 0 },  // DisablePlayerControls (by mq00script.EndGameBinks) [a quickstart]
		{ 0, 0x0C9B0B, 60, kMoves | kDebug, 1 },  // DisablePlayerControls (by mq00script.EndGameBinks) [a quickstart]
		{ 0, 0x0CF3E2, 0, kMoves | kBridge, 60 },  // BoSR04
		{ 0, 0x0D1EB2, 0, kMoves | kBridge, 60 },  // BoSR05
		{ 0, 0x0DDFDB, 0, kDebug, 0 },  // Min301 [a quickstart]
		{ 0, 0x0DDFDB, 1, kDebug, 0 },  // [a quickstart]
		{ 0, 0x0DFB3C, 0, kDebug, 0 },  // MinDestBoS [a quickstart]
		{ 0, 0x0E2058, 30, 0, 20 },  // Inst301
		{ 0, 0x0E2058, 45, 0, 3 },
		{ 0, 0x0E9914, 5, kMoves, 20 },  // DN070: MoveTo DN070_TreasuresEntry
		{ 0, 0x0E9914, 90, 0, 5 },
		{ 0, 0x0E9914, 95, 0, 20 },
		{ 0, 0x0E9914, 105, 0, 25 },
		{ 0, 0x0EBE71, 700, 0, 30 },  // MQ00MamaMurphy
		{ 0, 0x0FAC86, 90, kEach, 0 },  // MQ202NickPostSurgery (SAFE): AllowCompanion(Nick, True, True), which recruits him to whoever runs it; then its own 100 (allowed again, his affinity conditions, the objective, Stop: plain, as its 95)
		{ 0, 0x0FDC8C, 0, kMoves | kDebug, 50 },  // BoS303: MoveTo BoS303QSMarker [a quickstart]
		{ 0, 0x0FDC8C, 1, kMoves | kDebug, 50 },  // MoveTo DN084_BoS303QuickstartMarker [a quickstart]
		{ 0, 0x0FDC8C, 2, kMoves | kDebug, 30 },  // MoveTo DN084_DescentQuickstartMarker (by DN084 3) [a quickstart]
		{ 0, 0x0FDC8C, 3, kMoves | kDebug, 50 },  // MoveTo BoS303Start [a quickstart]
		{ 0, 0x0FDC8C, 40, 0, 30 },
		{ 0, 0x0FDC8C, 200, 0, 30 },
		{ 0, 0x0FDC8C, 210, 0, 30 },
		{ 0, 0x0FDC8C, 220, 0, 30 },
		{ 0, 0x0FF3C2, 600, 0, 130 },  // DN011
		{ 0, 0x1073CE, 700, 0, 20 },  // DN138
		{ 0, 0x107A1C, 0, kMoves | kDebug, 50 },  // BoS302B: MoveTo BoS302BStartMarker [a quickstart]
		{ 0, 0x108EC0, 30, kMoves, 0 },  // FFGoodneighbor01: the player sat in the memory lounger, controls taken (SOLO, as all of the memory's)
		{ 0, 0x108EC0, 40, kMoves, 110 },  // the Memory Den's sequence (FFGoodneighbor01MemorySequence 10: fades out, into the memory)
		{ 0, 0x108EC0, 45, 0, 0 },  // in the memory: gives back what 30 took (a SOLO row only: no move)
		{ 0, 0x108EC0, 60, kMoves, 0 },  // out of it: the wake-up scene, whose phases set 70 and 80 (by hand, as 70: the scan doesn't see its Activate as a move)
		{ 0, 0x108EC0, 70, kMoves, 0 },  // Activate the den's lounger by the player (out of it, or into it)
		{ 0, 0x108EC0, 80, kMoves, 0 },  // stops FFGoodneighbor01MemorySequence, sets 70
		{ 0, 0x108EC0, 100, kStory, 0 },
		{ 0, 0x10B9D7, 200, 0, 40 },  // DN116
		{ 0, 0x10B9D7, 300, 0, 80 },
		{ 0, 0x10C64A, 350, 0, 20 },  // MQ302Min
		{ 0, 0x10C64A, 360, 0, 62 },
		{ 0, 0x10C64A, 400, 0, 35 },
		{ 0, 0x10C64A, 1600, kMoves, 200 },  // MQ302Min: the charge planted: starts the scene MQ302Min_Preston_ChargePlanted (0011386A), whose end (SF_MQ302Min_Preston_ChargePl_0011386A.Fragment_End) teleports the player's companion and Dogmeat into the Institute (MQ302MinQuestScript.TeleportFollowers) and, 5 s on, the player to the relay marker (the wait by hand: the scene's lines)
		{ 0, 0x10C64B, 300, kMoves, 20 },  // MQ302BoS: the Brotherhood in the Institute: sets DN136_Attack 10, which teleports the player's companion and Dogmeat in with them (by hand: the scan sees only the player's moves)
		{ 0, 0x10C64B, 600, kMoves, 200 },  // MQ302BoS: the charge planted: the scene MQ302BoS_Maxson_ChargePlanted (00112E46), whose end teleports the companion and Dogmeat in (MQ302BoSQuestScript.TeleportFollowers) and the player to the relay marker (the wait by hand, as MQ302Min 1600's)
		{ 0, 0x10C64C, 10, kDebug, 0 },  // MQ302RR [a quickstart]
		{ 0, 0x10C64C, 330, kMoves, 52 },  // MQ302RR: the Railroad relayed in: MQ302RRScript.TeleportFollowers brings the player's companion and Dogmeat (by hand, as above)
		{ 0, 0x10C64C, 600, kMoves, 200 },  // MQ302RR: the charge planted: the scene MQ302RR_Desdemona_ChargePlanted (00113870), whose end teleports the companion and Dogmeat in (MQ302RRQuestScript.TeleportFollowers) and the player to the relay marker (the wait by hand, as MQ302Min 1600's)
		{ 0, 0x10C64C, 700, 0, 10 },
		{ 0, 0x121D0C, 10, kMoves, 20 },  // DN136_Attack (SILENT): the Institute attack's set-up; the Brotherhood's route teleports the player's companion and Dogmeat to its start marker (FollowersScript.TryToTeleportCompanion, by hand: not the player's move); the Minutemen's and the Railroad's move only their own soldiers
		{ 0, 0x122221, 400, 0, 1 },  // FFBunkerHill02
		{ 0, 0x1323AB, 10, 0, 5 },  // FFGoodneighbor07 (the end of The Big Dig)
		{ 0, 0x134297, 0, kMoves | kBridge, 20 },  // MQ106Investigations
		{ 0, 0x136329, 0, kMoves | kBridge, 40 },  // Min207
		{ 0, 0x14191C, 10, kFree, 0 },  // FFDiamondCity02: Home Plate's price, its key and the house
		{ 0, 0x142EDC, 0, kMoves | kDebug, 20 },  // BoSM00: MoveTo BoSMQuickstartMarker [a quickstart]
		{ 0, 0x142FD3, 1, kMoves | kDebug, 0 },  // RR304: DisablePlayerControls (by RR303 1) [a quickstart]
		{ 0, 0x142FD3, 2, kDebug, 0 },  // [a quickstart]
		{ 0, 0x142FD3, 20, kMoves | kDebug, 20 },  // MoveTo temp8 [a quickstart]
		{ 0, 0x142FD3, 25, kMoves | kDebug, 30 },  // MoveTo pBoS201DanseRoofMarker [a quickstart]
		{ 0, 0x142FD3, 26, kDebug, 0 },  // [a quickstart]
		{ 0, 0x142FD3, 27, kDebug, 0 },  // [a quickstart]
		{ 0, 0x142FD3, 30, kMoves | kDebug, 25 },  // MoveTo pRR303PrydwenMarker [a quickstart]
		{ 0, 0x142FD3, 100, 0, 1 },
		{ 0, 0x142FD3, 800, 0, 1 },
		{ 0, 0x142FD3, 1200, 0, 100 },
		{ 0, 0x145722, 0, kDebug, 0 },  // BoSM04Postquest: a developer's quickstart (MoveTo BoS301IngramGantryMarker)
		{ 0, 0x145722, 2, kMoves, 20 },  // MoveTo BoS301IngramGantryMarker
		{ 0, 0x14B717, 25, 0, 5 },  // MS05B
		{ 0, 0x14B717, 125, 0, 25 },
		{ 0, 0x14B717, 157, 0, 10 },
		{ 0, 0x14B717, 252, kMoves | kDebug, 20 },  // MoveTo pDeliveryBranchTestMarker [a quickstart]
		{ 0, 0x14B717, 253, kMoves | kDebug, 20 },  // MoveTo pReturnBranchTestMarker [a quickstart]
		{ 0, 0x14B717, 275, 0, 5 },
		{ 0, 0x14B717, 500, 0, 10 },
		{ 0, 0x15BD39, 30, kMoves, 80 },  // InstMassFusion
		{ 0, 0x15BD39, 40, 0, 20 },
		{ 0, 0x16454E, 1, kEach, 0 },  // COMCurieQuest (EACH): the quickstart, Followers 60 and her affinity
		{ 0, 0x16454E, 5, kEach, 0 },  // the quickstart that sets 100-700 (each reaches a friend as the owner's own)
		{ 0, 0x16454E, 200, kEach, 0 },  // ClearCompanion, DisallowCompanion, the 24-hour timer that sets 300
		{ 0, 0x16454E, 300, kEach, 0 },  // the new body: her robot body's things, aliases, affinity carried over; the world's half is EACH's
		{ 0, 0x16454E, 400, kEach, 0 },  // the operation's scene, on the aliases 300 changed in the owner's game only
		{ 0, 0x16454E, 500, kEach, 0 },  // the robot body killed (EACH), the stimpak keyword on her
		{ 0, 0x16454E, 600, kEach, 0 },  // COMCurie 50, her companion keywords and faction, her affinity's global, the quest's XP (EACH)
		{ 0, 0x16454E, 620, kStory, 0 },  // sets the Railroad's RR101 110 when its own 320 was done
		{ 0, 0x1666C5, 0, kMoves | kDebug, 40 },  // COMCaitQuest (Benign Intervention): MoveTo COMCaitQuestStart [a quickstart], no companion call
		{ 0, 0x1666C5, 60, kEach, 0 },  // DisallowCompanion(Cait): dismissed for the chair, in DisallowedCompanionFaction until 255 (the mark of the driving game); her chair scene is the owner's
		{ 0, 0x1666C5, 255, kEach, 0 },  // AllowCompanion(Cait, True, False), which recruits her to whoever runs it with no companion; her affinity's and chem conditions; the quest's completion (EACH)
		{ 0, 0x16854F, 0, kDebug, 0 },  // MS05BTapes: a developer's quickstart (MoveTo pPlayerTestMarker)
		{ 0, 0x16D036, 100, kMoves, 60 },  // InstKickOut
		{ 0, 0x173ED9, 0, kMoves | kDebug, 50 },  // BoS304: MoveTo BoS304Start [a quickstart]
		{ 0, 0x173ED9, 1, kMoves | kDebug, 50 },  // MoveTo BoS304QuickStart [a quickstart]
		{ 0, 0x173ED9, 2, kDebug, 20 },  // [a quickstart]
		{ 0, 0x173ED9, 40, 0, 70 },
		{ 0, 0x173ED9, 45, 0, 10 },
		{ 0, 0x173ED9, 57, 0, 10 },
		{ 0, 0x173ED9, 255, 0, 20 },
		{ 0, 0x174029, 0, kMoves | kDebug, 40 },  // Inst307Fight: MoveTo Inst307PlayerAirportMarkerRef [a quickstart]
		{ 0, 0x174029, 1, kMoves | kDebug, 0 },  // MoveTo temp30 (by Inst307 35) [a quickstart]
		{ 0, 0x174029, 2, kMoves | kDebug, 20 },  // MoveTo Inst307Fight_QuickstartTerminalEntrance [a quickstart]
		{ 0, 0x174029, 3, kMoves | kDebug, 20 },  // MoveTo Inst307Fight_QuickstartJammer1 [a quickstart]
		{ 0, 0x174029, 4, kMoves | kDebug, 20 },  // MoveTo Inst307Fight_QuickstartJammer2 [a quickstart]
		{ 0, 0x174029, 5, kMoves | kDebug, 20 },  // MoveTo Inst307Fight_QuickstartJammer3 [a quickstart]
		{ 0, 0x174029, 6, kMoves | kDebug, 20 },  // MoveTo Inst307Fight_QuickstartPhase2 [a quickstart]
		{ 0, 0x174029, 7, kMoves | kDebug, 20 },  // MoveTo Inst307Fight_QuickstartPhase3 [a quickstart]
		{ 0, 0x174029, 8, kMoves | kDebug, 20 },  // MoveTo Inst307Fight_QuickstartFrontEntrance [a quickstart]
		{ 0, 0x174029, 400, kMoves, 0 },  // sets Inst307 70, and that its 80, which starts the scene Inst307LibertyPrimeOnlineScene (see Inst307 80)
		{ 0, 0x1764DF, 40, kPays, 0 },  // FFDiamondCity10
		{ 0, 0x176E24, 25, 0, 25 },  // DNPrime_BoS304 (SILENT): Liberty Prime's march; its moves are Prime's and the synths' (teleported to the courtyard and the bridges), never the player's
		{ 0, 0x176E24, 30, 0, 10 },
		{ 0, 0x176E24, 35, 0, 30 },
		{ 0, 0x176E24, 100, 0, 50 },
		{ 0, 0x176E24, 310, 0, 20 },
		{ 0, 0x176E24, 330, 0, 20 },
		{ 0, 0x176E24, 350, 0, 10 },
		{ 0, 0x176E24, 505, 0, 150 },
		{ 0, 0x17CA39, 10, kMoves | kBridge, 60 },  // Inst307ChangeLocation
		{ 0, 0x182EAE, 0, kDebug, 20 },  // BoS305 [a quickstart]
		{ 0, 0x1851A0, 10, 0, 20 },  // BoSEnable
		{ 0, 0x1851A0, 20, 0, 50 },
		{ 0, 0x185E58, 1, kMoves | kDebug, 40 },  // RRAct3Pickup (SILENT): developer quickstarts (kDebug: "Debug: Supported MM", "... BoS"), never set in a game played through: into the Institute by MQ206Min 1500 (MQ206 1000, the teleporter: by hand, as that row), the player put in the Institute's faction
		{ 0, 0x185E58, 2, kMoves | kDebug, 40 },  // the same by MQ206BoS 1500 [a quickstart]
		{ 0, 0x1870D0, 0, 0, 40 },  // UFOCrashQuest
		{ 0, 0x1870D0, 5, 0, 40 },
		{ 0, 0x1ED4FA, 10, kMoves, 0 },  // InstituteTeleportEffects (SILENT): the player arrived in the Institute; X6-88, when he is the companion, is moved to the relay beside them (by hand: a companion's move)
		{ 0, 0x219B92, 0, kDebug, 0 },  // DN120Misc [a quickstart]
		{ 1, 0x001B3E, 10, kDebug, 0 },  // DLC03MQ00 [a quickstart]
		{ 1, 0x001B3F, 500, 0, 10 },  // DLC03MQ01
		{ 1, 0x001B40, 0, kMoves | kBridge, 20 },  // DLC03MQ02
		{ 1, 0x001B40, 480, kPays, 0 },
		{ 1, 0x001B41, 210, kMoves, 40 },  // DLC03MQ03
		{ 1, 0x001B41, 220, kMoves, 60 },
		{ 1, 0x001B42, 1, kMoves | kDebug, 20 },  // DLC03MQ04: MoveTo temp3 [a quickstart]
		{ 1, 0x001B43, 200, kMoves, 55 },  // DLC03MQ05
		{ 1, 0x001B44, 1, kDebug, 20 },  // DLC03MQ06 [a quickstart]
		{ 1, 0x001B44, 2, kDebug, 20 },  // [a quickstart]
		{ 1, 0x001B44, 3, kDebug, 20 },  // [a quickstart]
		{ 1, 0x001B44, 120, 0, 40 },
		{ 1, 0x001B44, 190, 0, 80 },
		{ 1, 0x004C8E, 1, kMoves | kDebug, 20 },  // DLC03CoA_DialogueNucleus: MoveTo DebugMarker [a quickstart] (its 70, the Children of Atom's kick-out, is HOSTILE's)
		{ 1, 0x004C8F, 3, kDebug, 0 },  // DLC03CoA_DialogueNucleusEntrance [a quickstart]
		{ 1, 0x004C8F, 10, 0, 10 },
		{ 1, 0x005BD7, 90, kPays, 0 },   // DLC03DialogueFarHarbor: the charge card sold for caps
		{ 1, 0x00A990, 0, kDebug, 0 },  // DLC03FarHarborFF03a [a quickstart]
		{ 1, 0x00A991, 0, kDebug, 0 },  // DLC03FarHarborS01 [a quickstart]
		{ 1, 0x00AEC3, 0, kDebug, 0 },  // DLC03FarHarborS02 [a quickstart]
		{ 1, 0x00AFB1, 0, kMoves | kDebug, 20 },  // DLC03AtomM01: MoveTo DebugMarker [a quickstart]
		{ 1, 0x00AFB1, 70, 0, 5 },
		{ 1, 0x01055C, 30, 0, 45 },  // DLC03CoA_FFNucleus01
		{ 1, 0x013F3A, 250, 0, 6 },  // DLC03Acadia_Institute (its 200, Acadia turned on the player, is HOSTILE's)
		{ 1, 0x013F3A, 460, 0, 32 },
		{ 1, 0x015366, 100, 0, 35 },  // DLC03MQ06_NukeHandling: a wait (the Children of Atom turned on the player through DLC03CoA_Kickout 700: HOSTILE)
		{ 1, 0x01AC2B, 5, kMoves, 80 },  // DLC03MQ06_WindFarmHandling: DisablePlayerControls
		{ 1, 0x01CBFA, 1, kMoves, 50 },  // DLC03MQ04_01: into DiMA's memories (MQ04Script.EnterVR)
		{ 1, 0x01E3FE, 350, kMoves, 50 },  // DLC03MQ04_05: out of them
		{ 1, 0x02127F, 1, kMoves | kDebug, 75 },  // DLC03MQ06a: MoveTo DebugMarker [a quickstart]
		{ 1, 0x02127F, 200, kMoves, 95 },
		{ 1, 0x02127F, 255, 0, 15 },
		{ 1, 0x02127F, 760, 0, 40 },
		{ 1, 0x023ACA, 210, 0, 50 },  // DLC03FarHarborFF02: takes a fog condenser module, the quest's own item
		{ 1, 0x023ACA, 220, 0, 50 },
		{ 1, 0x023ACA, 230, 0, 50 },
		{ 1, 0x0247B3, 45, 0, 5 },  // DLC03AtomM01_EncounterHandler
		{ 1, 0x0247B3, 50, 0, 5 },
		{ 1, 0x03389A, 15, 0, 20 },  // DLC03_V118_Intro
		{ 1, 0x036763, 548, kMoves, 82 },  // DLC03_V118_Quest: the date (faded out, moved to it)
		{ 1, 0x040AF0, 100, 0, 60 },  // DLC03MQ06_PlayerExitWindFarm
		{ 1, 0x040AF0, 200, 0, 10 },
		{ 1, 0x043822, 0, kMoves | kDebug, 20 },  // DLC03MQ02Fight: MoveTo DLC03MQ02Fight_PlayerQuickstartMarker [a quickstart]
		{ 1, 0x043822, 1, kDebug, 0 },  // [a quickstart]
		{ 1, 0x043822, 5, kMoves | kDebug, 20 },  // MoveTo DLC03MQ02Fight_PlayerQuickstartMarker2 [a quickstart]
		{ 1, 0x04B129, 0, kDebug, 0 },  // DLC03_V118_Quest2 [a quickstart]
		{ 1, 0x04D2F5, 200, kMoves, 60 },  // DLC03PostQuestTreasureDig: FadeOutGame
		{ 1, 0x05D37B, 1, kDebug, 0 },  // DLC03AtomM01_CombatStop [a quickstart]
		{ 2, 0x000801, 0, kMoves | kDebug, 20 },  // DLC01MQ02: MoveTo CodsworthTalkMarker [a quickstart]
		{ 2, 0x000806, 0, kMoves | kDebug, 20 },  // DLC01MQ01: MoveTo CodsworthTalkMarker [a quickstart]
		{ 2, 0x0008BB, 0, kMoves | kDebug, 20 },  // DLC01Lair, the developers' quickstarts: MoveTo DLC01Lair01_QuickstartEntranceMarker [a quickstart]
		{ 2, 0x0008BB, 1, kDebug, 0 },  // [a quickstart]
		{ 2, 0x0008BB, 3, kMoves | kDebug, 20 },  // MoveTo DLC01Lair01_QuickstartFacilityEntranceMarker [a quickstart]
		{ 2, 0x0008BB, 4, kMoves | kDebug, 20 },  // MoveTo DLC01Lair01_QuickstartProductionEntranceMarker [a quickstart]
		{ 2, 0x0008BB, 5, kMoves | kDebug, 20 },  // MoveTo DLC01Lair01_QuickstartBypassMarker [a quickstart]
		{ 2, 0x0008BB, 6, kMoves | kDebug, 20 },  // MoveTo DLC01Lair_QuickstartMechanistBattle [a quickstart]
		{ 2, 0x0008BB, 7, kMoves | kDebug, 20 },  // MoveTo DLC01Lair_QuickstartMechanistBattle [a quickstart]
		{ 2, 0x0008BB, 8, kMoves | kDebug, 20 },  // MoveTo DLC01Lair_QuickstartMechanistBattle [a quickstart]
		{ 2, 0x0008BB, 9, kMoves | kDebug, 20 },  // MoveTo DLC01Lair_MBattle_SparkRestorePowerPoint [a quickstart]
		{ 2, 0x0008BB, 100, 0, 12 },
		{ 2, 0x0008BB, 200, 0, 70 },
		{ 2, 0x0008BB, 210, 0, 20 },
		{ 2, 0x0008BB, 290, 0, 15 },
		{ 2, 0x0008BB, 480, 0, 10 },
		{ 2, 0x0008BB, 1000, 0, 45 },
		{ 2, 0x0008BB, 1150, 0, 20 },
		{ 2, 0x0008BB, 1350, 0, 20 },
		{ 2, 0x0008BB, 1499, 0, 20 },
		{ 2, 0x0010F5, 0, kMoves | kDebug, 40 },  // DLC01MQ05: MoveTo CodsworthTalkMarker [a quickstart]
		{ 2, 0x002833, 0, kMoves | kDebug, 20 },  // DLC01MQ04: MoveTo CodsworthTalkMarker [a quickstart]
		{ 2, 0x002833, 1, kMoves | kDebug, 20 },  // MoveTo CodsworthTalkMarker [a quickstart]
		{ 2, 0x002833, 2, kMoves | kDebug, 20 },  // MoveTo DLC01MQ04HagenStart [a quickstart]
		{ 2, 0x002833, 3, kMoves | kDebug, 20 },  // MoveTo CodsworthTalkMarker [a quickstart]
		// Automatron's Rogue Robot jobs, shared by their run (RadiantRules::TRIGGERED; tools/questscan.ps1 -Companion
		// -Quests DLC01MQPostQuestRadiant, checked by hand). Their 20 hands the job out: the robot's or its victim's first
		// line, the objective shown and DLC01PlayerOnRadiant set (EACH's acts); the scenes' and travellers' 20 also sends
		// the current companion's affinity event, the owner's companion's alone (kEach). The assaults' 40 (the attackers
		// dead) gives the five rescued settlers of the first two the "come live at my settlement" line and watches for
		// one of them joining a settlement (REDialogueRescued, RegisterForWorkshopAddActor): the owner's settlers, copies
		// in a friend's game, which must never become the friend's (kEach, no acts; its 200, which counts the job, comes
		// from the owner's). The Brotherhood's assault's 40 sets its 200 and sends the owner's vertibird home
		// (REVertibirdLandAirport): the owner's too. The 200 of each is plain: CompleteRadiantQuest counts the job once in
		// every game.
		{ 2, 0x003E8A, 40, kEach, 0 },  // DLC01MQPostQuestRadiantAssault01
		{ 2, 0x003E8F, 20, kEach, 0 },  // DLC01MQPostQuestRadiantScene01
		{ 2, 0x003E90, 20, kEach, 0 },  // DLC01MQPostQuestRadiantTravel01
		{ 2, 0x008508, 20, kEach, 0 },  // DLC01MQPostQuestRadiantTravel02
		{ 2, 0x00AF4C, 40, kEach, 0 },  // DLC01MQPostQuestRadiantAssault04_Inst
		{ 2, 0x00AF4D, 40, kEach, 0 },  // DLC01MQPostQuestRadiantAssault02
		{ 2, 0x00AF50, 40, kEach, 0 },  // DLC01MQPostQuestRadiantAssault03_Min
		{ 2, 0x00AF51, 40, kEach, 0 },  // DLC01MQPostQuestRadiantAssault05_BOS
		{ 2, 0x00D5FC, 20, kEach, 0 },  // DLC01MQPostQuestRadiantScene02
		{ 3, 0x000801, 0, kMoves | kDebug, 20 },  // DLC04MQ01: MoveTo DLC04MQ01StartRef [a quickstart]
		{ 3, 0x000801, 1, kMoves | kDebug, 0 },  // MoveTo DLC04MQ01Gauntlet_QuickstartColaCarsEntrance (by DLC04MQ01Gauntlet 5) [a quickstart]
		{ 3, 0x000801, 2, kMoves | kDebug, 0 },  // MoveTo DLC04MQ01Gauntlet_QuickstartLockerRoomEntrance (by DLC04MQ01Gauntlet 6) [a quickstart]
		{ 3, 0x000801, 3, kMoves | kDebug, 0 },  // MoveTo DLC04MQ01Gauntlet_QuickstartPostfight (by DLC04MQ01Gauntlet 9) [a quickstart]
		{ 3, 0x000801, 217, 0, 20 },
		{ 3, 0x000801, 1000, kMoves, 0 },  // DLC04MQ01Gauntlet 2500: the player through DLC04NukaStationStairwellDoorChain
		{ 3, 0x000802, 0, kMoves | kDebug, 20 },  // DLC04MQ02: MoveTo DLC04MQ02StartMarkerRef [a quickstart]
		{ 3, 0x000803, 0, kMoves | kDebug, 20 },  // DLC04MQ03: MoveTo DLC04MQ03Start [a quickstart]
		{ 3, 0x000803, 1, kMoves | kDebug, 20 },  // MoveTo DLC04GZFlagPoleMarkerRef [a quickstart]
		{ 3, 0x000803, 2, kMoves | kDebug, 20 },  // MoveTo DLC04DRGFlagPoleMarkerRef [a quickstart]
		{ 3, 0x000803, 3, kMoves | kDebug, 20 },  // MoveTo DLC04KKFlagPoleMarkerRef [a quickstart]
		{ 3, 0x000803, 4, kMoves | kDebug, 20 },  // MoveTo DLC04SAFlagPoleMarkerRef [a quickstart]
		{ 3, 0x000803, 5, kMoves | kDebug, 20 },  // MoveTo DLC04BPFlagPoleMarkerRef [a quickstart]
		{ 3, 0x000804, 1, kMoves | kDebug, 20 },  // DLC04MQ04: MoveTo PlayerDebugMarker [a quickstart]
		{ 3, 0x000804, 2, kMoves | kDebug, 20 },  // MoveTo PlayerDebugMarker (by 1) [a quickstart]
		{ 3, 0x000804, 3, kMoves | kDebug, 100 },  // MoveTo PlayerDebugMarker [a quickstart]
		{ 3, 0x000804, 4, kMoves | kDebug, 20 },  // MoveTo PlayerDebugMarker [a quickstart]
		{ 3, 0x000804, 500, 0, 50 },
		{ 3, 0x000805, 0, kMoves | kDebug, 20 },  // DLC04MQ05 (Power Play, SAFE's for its outcome; its gang globals carried: CARRIES): its quickstarts, MoveTo DLC04MQ05Start, then 5 and 8 (8, the snubbed gang turned on the player, is HOSTILE's) [a quickstart]
		{ 3, 0x000805, 1, kMoves | kDebug, 20 },  // MoveTo DLC04MQ05Start [a quickstart]
		{ 3, 0x000805, 2, kMoves | kDebug, 20 },  // MoveTo DLC04MQ05Start [a quickstart]
		{ 3, 0x000805, 3, kMoves | kDebug, 20 },  // MoveTo DLC04MQ05PPTest [a quickstart]
		{ 3, 0x000806, 75, kPays, 0 },  // DLC04MS01: a Nuka-Cola Quartz
		{ 3, 0x000806, 400, 0, 50 },
		{ 3, 0x000806, 450, 0, 20 },
		{ 3, 0x000806, 475, 0, 10 },
		{ 3, 0x000806, 500, 0, 10 },
		{ 3, 0x000806, 550, kMoves | kDebug, 20 },  // MoveTo DLC04MS01PT3 [a quickstart]
		{ 3, 0x000806, 755, 0, 30 },
		{ 3, 0x000807, 0, kMoves | kDebug, 20 },  // DLC04MS02: MoveTo DLC04MS02Start [a quickstart]
		{ 3, 0x000807, 500, kPays, 0 },  // the space suits and helmets unequipped and taken (RemoveItem x5 each)
		{ 3, 0x000808, 0, kMoves | kDebug, 20 },  // DLC04Grandchester: MoveTo DLC04_MS03_Start [a quickstart]
		{ 3, 0x000808, 1, 0, 1 },
		{ 3, 0x000808, 2, 0, 1 },
		{ 3, 0x000808, 3, 0, 1 },
		{ 3, 0x000808, 100, kPays, 0 },  // pre-war money x65
		{ 3, 0x000808, 120, kPays, 0 },  // its ticket
		{ 3, 0x00CBD0, 20, kOwn, 0 },  // DLC04DialogueHubologists, each player's own sessions (kOwn; its 200, the Hubologists turned on the player, is HOSTILE's): the rads cast on the player in the extraction chair
		{ 3, 0x00CBD0, 21, kOwn, 0 },
		{ 3, 0x00CBD0, 22, kOwn, 0 },
		{ 3, 0x00CBD0, 23, kOwn, 0 },
		{ 3, 0x00CBD0, 24, kOwn, 0 },
		{ 3, 0x00CBD0, 25, kOwn, 0 },
		{ 3, 0x00CBD0, 26, kOwn, 0 },
		{ 3, 0x00CBD0, 27, kOwn, 0 },
		{ 3, 0x00CBD0, 30, kPays, 0 },  // the donations: caps x50
		{ 3, 0x00CBD0, 31, kPays, 0 },  // x100
		{ 3, 0x00CBD0, 32, kPays, 0 },  // x250
		{ 3, 0x00CBD0, 33, kPays, 0 },  // x500
		{ 3, 0x00CBD0, 34, kPays, 0 },  // x1000
		{ 3, 0x00CBD0, 35, kPays, 0 },  // x2500
		{ 3, 0x00CBD0, 36, kPays, 0 },  // x5000
		{ 3, 0x00CBD0, 37, kPays, 0 },  // x10000
		{ 3, 0x00CBD0, 40, kOwn, 0 },  // the donation's objective shown
		{ 3, 0x00CBD0, 41, kOwn, 0 },
		{ 3, 0x00CBD0, 50, kOwn, 0 },  // the rank's global and its bonus spell (50 the robes too), the objective completed
		{ 3, 0x00CBD0, 51, kOwn, 0 },
		{ 3, 0x00CBD0, 52, kOwn, 0 },
		{ 3, 0x00CBD0, 53, kOwn, 0 },
		{ 3, 0x00CBD0, 54, kOwn, 0 },
		{ 3, 0x00CBD0, 55, kOwn, 0 },
		{ 3, 0x00CBD0, 56, kOwn, 0 },
		{ 3, 0x00CBD0, 57, kOwn, 0 },
		{ 3, 0x00CBD0, 100, kOwn, 0 },  // the objective failed
		{ 3, 0x014352, 90, kPays, 0 },  // DLC04RaidChaseOff: caps
		{ 3, 0x016E18, 95, 0, 10 },     // DLC04RaidSubdue
		{ 3, 0x019088, 90, kPays, 0 },  // DLC04RaidCoerce: caps
		{ 3, 0x01AABF, 110, kPays, 0 },  // DLC04DialogueSettlement: RemoveItem(DLC04_MeatBloodworm x10)
		{ 3, 0x0295C8, 50, 0, 100 },  // DLC04GZBattlezone
		{ 3, 0x0295C8, 60, 0, 20 },
		{ 3, 0x03684F, 6, kMoves | kDebug, 50 },  // DLC04_KiddieKingdomMain: MoveTo temp6 [a quickstart]
		{ 3, 0x03684F, 791, 0, 5 },
	};

	// How many stages of the quests a friend's stage is set on (shared by their type, the finales, the dialogue quests,
	// QuestFilter::SAFE's and SILENT's, the radiants shared by their run; not PER_GAME) that are no kPays row themselves
	// set, through their fragments and the script functions those call, a few levels down and in their own quest or another, shared or
	// not, a stage with a kPays row or, of a quest no friend's stage is set on, one whose fragment takes any item from the
	// player (its takes were never read for kPays rows), or take caps or empty the inventory themselves. A friend's game never sets a stage
	// that pays, but one of these runs its fragment here when the friend's is set, and the stage it sets pays in this game:
	// DialogueDiamondCity 64 and 300, Home Plate bought from Geneva or the mayor, set FFDiamondCity02 10, which takes the
	// price and gives the key and the house, so up to 0.13.1 a friend's purchase was paid for again by every player in the
	// session who had the caps. They are kFree rows now (PRICES): set here with the price at 0, so every player has the key
	// and the house and only the buyer pays. A kFree stage is not walked (its price is waived here), but one reached from
	// another stage counts as a payment, as a kPays one does. tools/questscan.ps1 -Safe walks every such stage that way and
	// prints the count last, as this line (tests/StageRulesTests.cpp checks it is 0). The scan does list
	// MS13MarowskiRevenge 380, which sets its own 400 (the caps), and does not count it: 400 takes them only if 380 is not
	// done (a GetStageDone branch the scan does not follow), and it is set from 380. Paste the scan's line here when it
	// changes; a count above 0 is a payment a friend's stage would make here.
	inline constexpr std::size_t SHARED_REACHES_PAYS = 0;

	// The shared stages (of every quest a friend's stage is set on: the story's, the side quests', SAFE's, SILENT's, the
	// companions') that aren't kEach themselves and set, in their own fragment or through the functions and stages it
	// reaches, a kEach stage of a quest with a driver (DRIVERS): tools/questscan.ps1 -Safe walks them and prints the count
	// as this line (tests/StageRulesTests.cpp checks it is 0). Such a stage would run the owner's stage with its script in a
	// friend's game, and the fresh-stage rule (QuestSync's drivenHere) would then take that game for the driver: MS07c 305
	// sets MS07cPostQuest 5 that way, so that quest stays unshared, and MQ204 200 sets MQ202NickPostSurgery 95, so its 95
	// and 100 are plain.
	inline constexpr std::size_t SHARED_SETS_EACH = 0;

	// The purchases a friend's stage makes here for free (kFree): what a friend bought, every player in the session has, and
	// only the buyer pays. The script that sells it reads its price from a global (FFDiamondCity02 10: RemoveItem(Caps001,
	// ServiceCostBuyHouse.GetValueInt()), then the key, the doors' and the house's owner, its map marker), so the global is
	// 0 here while that script runs: from just before the stage is set until what is bought (the key, given right after
	// the RemoveItem) is in the player's inventory, or PRICE_TIMEOUT of play if it never comes. A purchase already made
	// here (its bought stage done) is set as it is: its script's SetStage does nothing. Form IDs in the quest's own file.
	struct Price
	{
		std::uint8_t  file;         // File
		std::uint32_t quest;        // the friend's stage
		std::uint16_t stage;
		std::uint32_t global;       // the price, read by the script that takes it
		std::uint32_t boughtQuest;  // the stage whose script takes the price and gives what is bought
		std::uint16_t boughtStage;
		std::uint32_t given;        // given by that script after it takes the price
	};
	inline constexpr Price PRICES[] = {
		{ 0, 0x003648, 64, 0x0D35FA, 0x14191C, 10, 0x141946 },   // DialogueDiamondCity, Geneva: ServiceCostBuyHouse, FFDiamondCity02 10, DmndPlayerHouseKey
		{ 0, 0x003648, 300, 0x0D35FA, 0x14191C, 10, 0x141946 },  // DialogueDiamondCity, the mayor: the same
		{ 0, 0x14191C, 10, 0x0D35FA, 0x14191C, 10, 0x141946 },   // FFDiamondCity02 itself (shared with sQuests = safe)
	};
	// How long a waived price stays 0 at most, in play (time paused or loading doesn't count: no script runs then). The script
	// that takes it normally runs within a second of the stage, but Papyrus runs it from a queue, which a heavily scripted
	// game can leave minutes behind: a price put back before the script runs would make the friend pay in full. The cost of
	// a long window is small: only this player's own purchase is free meanwhile, and no save or load holds the price at 0
	// (PriceWaiver).
	inline constexpr auto PRICE_TIMEOUT = std::chrono::minutes(5);

	inline const Price* FindPrice(File a_file, std::uint32_t a_quest, std::uint16_t a_stage)
	{
		const auto it = std::ranges::find_if(PRICES, [&](const Price& a_price) {
			return a_price.file == static_cast<std::uint8_t>(a_file) && a_price.quest == a_quest && a_price.stage == a_stage;
		});
		return it != std::end(PRICES) ? &*it : nullptr;
	}

	// Whether a waived price goes back: what was bought has been given (the script is past its RemoveItem), or it has been
	// waived PRICE_TIMEOUT of play (the script never ran: the quest could not start here).
	inline bool PriceBack(bool a_given, Clock::duration a_played)
	{
		return a_given || a_played >= PRICE_TIMEOUT;
	}

	// The one price waived now, and when it goes back (game-free: QuestSync does what each call says to the global, and
	// tests/StageRulesTests.cpp walks the calls). The rule it keeps: a waiver is never dropped without its price put back, so
	// no save holds a global at 0. Each way a waiver ends (End) returns what to put back, and so does a save (BeforeSave),
	// which leaves the waiver on:
	//   given / timed out  Poll: what was bought is in the inventory, or PRICE_TIMEOUT of play went by
	//   a save             BeforeSave: back for the save; the next Poll holds it at 0 again
	//   a load begins      End: the loaded world has the value its save had, and nothing sets it to 0 after, though the
	//                      frame hold lets frames run in a load longer than its limit
	//   the main menu      Poll sees another main menu than the one at Begin (quit to the menu, then a new game, whose
	//                      kNewGame has no message before it); and End, after a load or a new game, as a last resort
	class PriceWaiver
	{
	public:
		struct Waived
		{
			std::uint32_t   global = 0;
			float           value = 0.0f;       // the global's own value, to put back
			std::uint32_t   given = 0;          // what the script gives after it takes the price
			std::uint32_t   givenBefore = 0;    // how many of it the player had when the waiver began
			std::uint32_t   quest = 0;          // the stage that began it (for the log)
			std::uint16_t   stage = 0;
			std::uint32_t   mainMenus = 0;      // the main menus opened by then (OpenMenus::MainMenus)
			Clock::duration played{};
		};

		enum class Do
		{
			kNothing,  // no waiver
			kHold,     // the global stays 0 (the caller sets it again if a save put it back)
			kRestore,  // the global gets its value back (Waived::value) and the waiver is over
		};
		enum class Why
		{
			kNone,
			kGiven,
			kTimeout,
			kMainMenu,
		};
		struct Polled
		{
			Do     what = Do::kNothing;
			Why    why = Why::kNone;
			Waived waived;  // as it was, for the log and the restore
		};

		[[nodiscard]] bool On() const { return waived.has_value(); }
		[[nodiscard]] const std::optional<Waived>& Current() const { return waived; }

		// A friend's purchase is being set: its price goes to 0 (the caller does it, whatever this returns true for). One
		// waiver at a time, of one global: another stage of the same purchase extends it (the window starts over, the
		// first value is kept); a purchase with another price is refused (false: its stage isn't set) rather than zero a
		// global that would never be put back.
		bool Begin(const Waived& a_new, Clock::time_point a_now)
		{
			if (waived) {
				if (waived->global != a_new.global) {
					return false;
				}
				waived->played = {};
			} else {
				waived = a_new;
				waived->played = {};
			}
			polled = a_now;
			return true;
		}

		// Each poll: a_paused is true while the game is paused or loading (no time played), a_given whether what was bought
		// has come, a_mainMenus the main menus opened so far.
		Polled Poll(Clock::time_point a_now, bool a_paused, bool a_given, std::uint32_t a_mainMenus)
		{
			if (!waived) {
				return {};
			}
			if (!a_paused) {
				waived->played += a_now - polled;
			}
			polled = a_now;
			Polled result{ Do::kHold, Why::kNone, *waived };
			if (a_mainMenus != waived->mainMenus) {
				result.what = Do::kRestore;
				result.why = Why::kMainMenu;
			} else if (PriceBack(a_given, waived->played)) {
				result.what = Do::kRestore;
				result.why = a_given ? Why::kGiven : Why::kTimeout;
			}
			if (result.what == Do::kRestore) {
				waived.reset();
			}
			return result;
		}

		// A save is coming: the value to put back for it, the waiver left on.
		[[nodiscard]] std::optional<Waived> BeforeSave() const { return waived; }

		// A load begins, or the world is loaded or new (nothing may be left on across it): the value to put back, the waiver
		// over.
		std::optional<Waived> End()
		{
			return std::exchange(waived, std::nullopt);
		}

	private:
		std::optional<Waived> waived;
		Clock::time_point     polled{};
	};

	// Stages whose script takes the player's controls away until a later stage gives them back. They
	// are only set once that stage is coming too (waiting here, or done), so the player is never left
	// without controls: in MQ206 "Molecular Level", 500 takes them at the teleporter and 1200 gives them
	// back in the Institute (1000 between them is the teleport itself, which is why 500 is a bridge
	// too: it starts MQ207, and nothing else does in normal play). Until the release is coming, only
	// the lock's own quest waits (see Verdict::kQuestWaits): a release that never comes (the friend's
	// game crashed in the teleport) mustn't hold up every other quest. The faction versions' 1400 set
	// MQ206's 500.
	struct Lock
	{
		std::uint8_t  file;
		std::uint32_t quest;
		std::uint16_t stage;
		std::uint32_t releaseQuest;
		std::uint16_t releaseStage;
	};
	inline constexpr Lock LOCKS[] = {
		{ 0, 0x0B1752, 500, 0x0B1752, 1200 },   // MQ206
		{ 0, 0x0B26BC, 1400, 0x0B1752, 1200 },  // MQ206RR
		{ 0, 0x0B26BD, 1400, 0x0B1752, 1200 },  // MQ206BoS
		{ 0, 0x0B26BE, 1400, 0x0B1752, 1200 },  // MQ206Min
	};

	// Stages outside LOCKS whose script takes the player's controls (their movement) or makes them a ghost, each with the
	// later stage of its quest whose script gives the same back. The giving stage is never skipped nor offered where the
	// taking one is done, live or caught up (Situation::gives). None of the five moves the player, though four are kMoves rows: two move
	// other people (MS07c 230, DLC03MQ03 220) and two only give back (MS17 175, BoS202 50).
	// The controls are given back by the game itself when no friend's stage will (HeldControls.h). `scene`: the scene that
	// sets the giving stage as it ends, left to while it plays here (0: none). Written by tools/questscan.ps1 -HoldRows,
	// which also names every such stage that nothing gives back; what else takes the controls is named there with what
	// gives them back (LOCKS, the memories of SOLO, the player's own rides and arrivals). Sorted by file, quest and stage.
	struct HoldRow
	{
		std::uint8_t  file;
		std::uint32_t quest;
		std::uint16_t takes;
		std::uint16_t gives;
		bool          controls;  // the movement; false: a ghost, which a player doesn't notice and no clock ends
		std::uint32_t scene;
	};
	inline constexpr HoldRow HOLDS[] = {
		{ 0, 0x0229FE, 220, 230, true, 0x000000 },  // MS07c: the controls
		{ 0, 0x022A08, 150, 175, true, 0x03705C },  // MS17: the controls
		{ 0, 0x022A0A, 60, 70, true, 0x02AB29 },  // MS19: the controls
		{ 0, 0x0537FF, 30, 50, false, 0x000000 },  // BoS202: a ghost
		{ 1, 0x001B41, 210, 220, true, 0x028F14 },  // DLC03MQ03: the controls
	};

	// The row whose taking stage this is (its index in HOLDS), or whose giving stage.
	[[nodiscard]] constexpr std::optional<std::size_t> HoldTaking(File a_file, std::uint32_t a_quest, std::uint16_t a_stage)
	{
		for (std::size_t i = 0; i < std::size(HOLDS); ++i) {
			if (HOLDS[i].file == static_cast<std::uint8_t>(a_file) && HOLDS[i].quest == a_quest && HOLDS[i].takes == a_stage) {
				return i;
			}
		}
		return std::nullopt;
	}
	[[nodiscard]] constexpr const HoldRow* HoldGiving(File a_file, std::uint32_t a_quest, std::uint16_t a_stage)
	{
		for (const auto& row : HOLDS) {
			if (row.file == static_cast<std::uint8_t>(a_file) && row.quest == a_quest && row.gives == a_stage) {
				return &row;
			}
		}
		return nullptr;
	}

	// A memory is the lounger's player's alone. Dangerous Minds' way into Kellogg's memory: MQ202 160 sits the player in
	// the memory lounger and takes their controls (MQ202EnableLayer), 170 sets 200, whose scene (MQ202_010_MemoryLounger)
	// sets 300, which sets MQ203 10, whose MQ203Script.StartQuest takes the Pip-Boy, weapons and talk away
	// (MQ203Script.EnableLayer, kept in the save), puts the HUD in memory mode and moves the player into the memory; only
	// MQ203 1000 (FinishQuest) gives that back and brings them out, onto the lounger. Each was a kMoves row: set beside the
	// friend who did it, offered to a far one. A friend beside the lounger was pulled into the memory with them (Nexus,
	// 0.16.0), and their own game's memory then ran on the lounger player's stages, not their walk; their way out, 1000,
	// is set only beside that player too (the far player in a memory's own cell never is: offered, then skipped), and
	// caught up from the session after a load it is skipped for good. The player was left in the memory without a Pip-Boy,
	// weapons or talk, save after save. So none of these is ever set from a friend's game, near, far or offered: the friend
	// gets what the far friend always got (the rest of MQ202 and MQ203, MQ204 on, Nick's talk, SKIPPED_STARTS). The way
	// out (inside*) is set in a game that is in the memory (its way in done here, by the player's own lounger or a
	// version before this), whatever else: live or caught up, near or far; it brings the player out onto the lounger and
	// gives the controls back. In a game that isn't, it is skipped as the way in is (it would sit the player on the
	// lounger, play the memory's exit and set MQ204 10, which comes from the friend's game anyway). Two of the memory's own
	// stages are the lounger player's too (own): StartQuest sets 100, which starts Amari's voice-over scene, which sets 120,
	// whose IntroDone pauses the first memory with its look (MQ203Script.PauseMemoryScenes(MemoryA, true, true): Apply
	// PausedImod, the blur). Only PauseMemoryScenes(.., false, true), when the player walks into a memory's trigger
	// (StartMemory), and the way out (FinishQuest) remove it. Shared, they ran in the friend's game too, which never walks the
	// memory nor runs its way out (skipped, above): the friend's screen stayed blurred for good (Nexus, 2026-12). So neither is
	// set from a friend's game; MQ203 starts there at its 20 instead (tools/questscan.ps1 -Imods: every shared stage that puts
	// an image-space effect on the screen; of the memories' only these two hold one that the way out takes off, and
	// tests/StageRulesTests.cpp checks each of the list against these rows). Sorted by file, quest and stage.
	//
	// The Memory Den's own memory (FFGoodneighbor01, Irma's lounger, before Nick is found) is the same pattern with its way
	// out unshared. 30 (the player sits down: the lounger's alias, DefaultAliasOnActivate) takes the movement, the menus and
	// activation (the quest's myEnableLayer), sits the player in the lounger, sets FFGoodneighbor01MemorySequence 5 and
	// starts the lounger scene, which sets 40; 40 sets MemorySequence 10, whose StartQuest takes the fighting and the menus
	// (its own EnableLayer), fades out and moves the player through the den's magic door into the memory (MQ203KelloggsBrain,
	// the cell of Kellogg's memory: MEMORY_PLACES), and sets its 15, which sets 45 (30's controls given back: myEnableLayer
	// None) and starts Amari's voice-over scene. That scene sets MemorySequence 85, whose FinishQuest is the way out: back
	// through the door onto the den's lounger, then 60, the wake-up scene, whose phases set 70 (the den's lounger activated
	// by the player: out of it) and 80 (stops MemorySequence). MemorySequence is no shared quest, so the way out runs in
	// whichever game went in, on its own clock; but 30, 40, 70 and 80 were kMoves rows (set beside the friend who did them)
	// and 45 and 60 none: a friend beside the lounger was sat in and taken in with them, and the lounger player's 60 (set in
	// every game) then started the wake-up scene in the friend's game, whose 80 stops the friend's MemorySequence before its
	// own way out (left in the memory's state: invisible, the HUD in memory mode, the menus taken), and whose 70 sits them on
	// the den's lounger. And a game that had any of them from a friend has them done: a stage is set once, so that game's own
	// visit later ran without them (45 done: 30's movement never given back, in the memory; 60 or 80 done: MemorySequence
	// never stopped). So all six are the memory's alone (own, for 45 to 80: neither a way in nor out), never set from a
	// friend's game; each game's sequence sets them as its own player goes through it. The friend keeps the lounger and can
	// sit in it themselves until Irma's 100 (shared: the story's MQ103 30) stops the quest; MEMORY_WAITS holds a friend's
	// other FFGoodneighbor01 stages meanwhile.
	//
	// DiMA's memories (Far Harbor's DLC03MQ04_01 to _05) take their player in by a terminal (DLC03MQ04VREnterTerminal's
	// fragments call DLC03:MQ04Script.EnterVR on the memory's quest) and from one memory to the next by a trigger in the
	// memory (MQ04MemoryBankTriggerScript: MoveToNextMemory): neither is a stage, so neither is ever set from a friend's
	// game. A memory's start stage (100, which EnterVR sets) moves nobody. The one stage whose script goes in is
	// DLC03MQ04_01 1, EnterVR(True) on the first memory, which nothing in the game's files sets (tools/questscan.ps1 -NeverSet:
	// a quickstart, by its note): a SOLO way in, so a friend's console can't pull anyone in. The way out, DLC03MQ04_05 350
	// (the last memory's data complete scene), calls EnterVR(False), which does nothing where the memory's own VRActive is
	// false (the player isn't in that memory) and brings out a player who is: it stays a kMoves row, set beside the friend
	// who did it (who is out of the memory then, beside a player who isn't in it), and in a game whose player is in a memory
	// it waits until they are out (kMemoryWaits), where their own scene sets their own 350. Leaving the workshop mode in a
	// memory asks to exit it too (OnWorkshopMode: EnterVR(False, True)), each game its own.
	struct Solo
	{
		std::uint8_t  file;
		std::uint32_t quest;
		std::uint16_t stage;
		std::uint32_t insideQuest;  // a way out: the stage that took the player in, done here when they are inside (0: a way in)
		std::uint16_t insideStage;
		std::uint32_t doorQuest;    // a way out: the first stage of the player's own way in, done here once they sat down (0: none)
		std::uint16_t doorStage;
		bool          own = false;  // neither a way in nor out: a stage of the memory's own that its own scripts set as its player goes through it
	};
	inline constexpr Solo SOLO[] = {
		{ 0, 0x0229E9, 160, 0, 0, 0, 0 },                    // MQ202: the player sat in the memory lounger, controls taken
		{ 0, 0x0229E9, 170, 0, 0, 0, 0 },                    // sets 200
		{ 0, 0x0229E9, 200, 0, 0, 0, 0 },                    // starts the scene MQ202_010_MemoryLounger, a phase of which sets 300
		{ 0, 0x0229E9, 300, 0, 0, 0, 0 },                    // the lounger: sets MQ203 10 (and starts Nick's talk after the memory)
		{ 0, 0x0229EA, 10, 0, 0, 0, 0 },                     // MQ203Script.StartQuest: into Kellogg's memory, the Pip-Boy, weapons and talk taken
		{ 0, 0x0229EA, 100, 0, 0, 0, 0, true },              // (StartQuest) Amari's voice-over scene: sets 120
		{ 0, 0x0229EA, 120, 0, 0, 0, 0, true },              // IntroDone: PauseMemoryScenes(MemoryA, true, true) puts PausedImod on the screen
		{ 0, 0x0229EA, 1000, 0x0229EA, 10, 0x0229E9, 160 },  // MQ203Script.FinishQuest: out of it onto the lounger, all given back
		{ 0, 0x108EC0, 30, 0, 0, 0, 0 },                     // FFGoodneighbor01: the player sat in the den's lounger, controls taken, the lounger scene (sets 40)
		{ 0, 0x108EC0, 40, 0, 0, 0, 0 },                     // MemorySequence 10: into the memory
		{ 0, 0x108EC0, 45, 0, 0, 0, 0, true },               // (MemorySequence 15) 30's controls given back
		{ 0, 0x108EC0, 60, 0, 0, 0, 0, true },               // (MemorySequence 85, the way out) the wake-up scene: sets 70 and 80
		{ 0, 0x108EC0, 70, 0, 0, 0, 0, true },               // out of the den's lounger
		{ 0, 0x108EC0, 80, 0, 0, 0, 0, true },               // stops MemorySequence
		{ 1, 0x01CBFA, 1, 0, 0, 0, 0 },                      // DLC03MQ04_01: EnterVR(True), into DiMA's first memory (a quickstart: nothing in play sets it)
	};

	[[nodiscard]] constexpr const Solo* FindSolo(File a_file, std::uint32_t a_quest, std::uint16_t a_stage)
	{
		for (const auto& row : SOLO) {
			if (row.file == static_cast<std::uint8_t>(a_file) && row.quest == a_quest && row.stage == a_stage) {
				return &row;
			}
		}
		return nullptr;
	}

	[[nodiscard]] constexpr const Solo* FindSolo(const Rule* a_rule)
	{
		return a_rule ? FindSolo(static_cast<File>(a_rule->file), a_rule->quest, a_rule->stage) : nullptr;
	}

	// A quest whose friend's stages wait while this player goes through its memory: the memory's quest runs here. The
	// Memory Den's FFGoodneighbor01MemorySequence runs from the player's sitting down (FFGoodneighbor01 30 sets its 5) to
	// their getting up after the memory (80 stops it), and its way out (85) sets FFGoodneighbor01 60. A friend's 100 (Irma
	// pointing to Nick: the story's MQ103 30) stops FFGoodneighbor01, and a quest stopped under a memory that sets its stages
	// on the way out is not a state the game was made for; its 85 (Irma's refund) is no part of the memory either. So a
	// friend's stages of the quest wait while the sequence runs here, and are set once the player is out (the quest waits,
	// other quests go on). Where it never ran (the friend's game: 30 is SOLO) nothing waits.
	struct MemoryWait
	{
		std::uint8_t  file;
		std::uint32_t quest;   // the quest whose friend's stages wait
		std::uint32_t memory;  // the memory's quest, in the same file: running here, its player is in the memory
	};
	inline constexpr MemoryWait MEMORY_WAITS[] = {
		{ 0, 0x108EC0, 0x065E67 },  // FFGoodneighbor01, while FFGoodneighbor01MemorySequence runs
	};

	[[nodiscard]] constexpr const MemoryWait* FindMemoryWait(File a_file, std::uint32_t a_quest)
	{
		for (const auto& row : MEMORY_WAITS) {
			if (row.file == static_cast<std::uint8_t>(a_file) && row.quest == a_quest) {
				return &row;
			}
		}
		return nullptr;
	}

	// The places a memory puts its player in, read from the masters (tools/questscan.ps1 -Function for the scripts' moves;
	// each marker's cell from the plugin's records): Kellogg's memory (MQ203Script.StartQuest's markers) and the Memory
	// Den's (MemorySequence's door, MQ105MemoryDenMagicDoor, leads to MQ105MagicDoortoMemoryDen) are both the interior cell
	// MQ203KelloggsBrain; DiMA's memories (EnterVR's VRPlayerStartMarkerAlias, DLC03MQ04VRStartMarker01 to 05) are the
	// worldspace DLC03VRWorldspace. While the player is in one, a friend's stage that moves them waits (kMemoryWaits: it
	// would take them out with what the memory took still taken, or start what follows the memory under it), and the
	// teleport key neither takes them out nor takes another player in (Party: a memory is its player's alone, and one
	// taken out of it can't finish it). A worldspace row matches every cell of it.
	struct MemoryPlace
	{
		std::uint8_t  file;
		std::uint32_t form;  // the cell's or worldspace's form ID in its file
		bool          worldspace;
	};
	inline constexpr MemoryPlace MEMORY_PLACES[] = {
		{ 0, 0x0D393F, false },  // MQ203KelloggsBrain: Kellogg's memory, and the Memory Den's (the Vault 111 memory)
		{ 1, 0x004EA4, true },   // DLC03VRWorldspace: DiMA's memories
	};

	// Whether a place is a memory's: an interior cell (a_cellFile, a_cell: its file and form ID in it), or an exterior one
	// of a worldspace (a_worldFile, a_world). A file that is none of the masters' (nullopt) matches nothing.
	[[nodiscard]] constexpr bool IsMemoryPlace(std::optional<File> a_cellFile, std::uint32_t a_cell, std::optional<File> a_worldFile, std::uint32_t a_world)
	{
		for (const auto& row : MEMORY_PLACES) {
			const auto file = row.worldspace ? a_worldFile : a_cellFile;
			const auto form = row.worldspace ? a_world : a_cell;
			if (file && static_cast<std::uint8_t>(*file) == row.file && (form & 0x00FFFFFF) == row.form) {
				return true;
			}
		}
		return false;
	}

	// A way out skipped in a game whose player isn't in the memory still ends the memory's quest there. A friend's game
	// never sets the way in (MQ203 10), but the friend's first stage of it after 10 starts the quest there (live 100, which
	// MQ203Script.StartQuest sets about 4 s before its 20, so 20 is passed as behind it; caught up, 20), and the rest of
	// its stages show the memory's objectives; with its way out skipped, nothing would end it, and the Pip-Boy would keep
	// the memory's objectives for good (as it did for a far friend up to 0.18). So there the way out is marked done without
	// its script (no lounger, no move, no exit scene: QuestStageLayout::MarkDone, its log entries in the journal), the
	// objectives still shown completed and the quest completed, as the friend's own game does with it. Only where the quest
	// runs (one that never started here is left alone) and the stage isn't done yet (a load or a rejoin finds it done and
	// leaves it). It closes an old save's lingering quest too: the session's catch-up gives the way out again.
	// Only where both reads were made (the way in's quest and the door's found here): a game whose reads failed might be
	// one whose player is in the memory, and closing there would leave them in it for good, the way out done (the memory's
	// own end and the console's setstage both do nothing then). Not where the door is done and the way in not: the player
	// sat in their own lounger and is on the way in (its scene sets the way in seconds later); closing there would take
	// them in with the way out done. Both cases keep the quest running here, with the console's setstage as a way out.
	struct MemoryHere
	{
		bool read = false;      // the way in's quest and the door's were found here
		bool inside = false;    // the way in is done here
		bool doorDone = false;  // the door is done here: the player sat in their own lounger
		bool running = false;   // the way out's quest runs here
		bool doneHere = false;  // the way out is done here already
	};
	[[nodiscard]] constexpr bool ClosesOutside(const Solo* a_row, const MemoryHere& a_here)
	{
		return a_row && a_row->insideQuest && a_here.read && !a_here.inside && !a_here.doorDone && a_here.running && !a_here.doneHere;
	}

	// The close also shuts the door: MQ202 160 marked done without its script, where MQ202 runs. Its lounger (MQ202's alias
	// PlayerMemoryLounger, DefaultAliasOnActivate: StageToSet 160, preReqStage 155, no turn-off stage) otherwise still sets
	// 160 when this player lies on it, until MQ202 stops (320, by MQ204 15: the other player's talk with Amari after the
	// memory), and 160's chain (170, 200, the scene, 300) sets MQ203 10 and takes them into a memory whose way out is done
	// already: no exit, no console way out. With 160 done, TryToSetStage does nothing, and the lounger's activation stays
	// blocked (MQ202 155's BlockActivation), as in a game whose player did the memory themselves. Where MQ202 doesn't run, its
	// alias scripts don't either, and the lounger takes nobody in. If the door can't be marked, nothing is closed.
	[[nodiscard]] constexpr bool ShutsDoor(const Solo* a_row, bool a_doorRunning, bool a_doorDone)
	{
		return a_row && a_row->doorQuest && a_doorRunning && !a_doorDone;
	}

	// The objectives such a close completes: the ones shown and not done (QUEST_OBJECTIVE_STATE kDisplayed, 1), by index.
	inline constexpr std::int8_t OBJECTIVE_SHOWN = 1;
	struct ObjectiveState
	{
		std::uint16_t index;
		std::int8_t   state;
	};
	[[nodiscard]] inline std::vector<std::uint16_t> OpenObjectives(std::span<const ObjectiveState> a_objectives)
	{
		std::vector<std::uint16_t> open;
		for (const auto& objective : a_objectives) {
			if (objective.state == OBJECTIVE_SHOWN && std::ranges::find(open, objective.index) == open.end()) {
				open.push_back(objective.index);
			}
		}
		return open;
	}

	// Story quests that show no objective while their player is in them, which this player's own play led to. Kellogg's
	// memory, MQ203, has no objectives at all (MQ202 300, the lounger, sets its 10), and MQ204 shows its first only at 15 (the
	// talk with Amari), after its 10 (the memory's way out, MQ203 1000, sets it: her wake-up scene) and its 5 (that scene's
	// end, which stops MQ203 at its 1100; in a friend's game, taken after 10 by SETS_AFTER). Such a quest counts as started
	// here (QuestSync's SessionStarted: its stages reported live and in the host's baseline, and a friend's set without
	// starting it again) where it runs or has stages done and its row's way in is done here (ChainStarted). That way in is
	// a SOLO one, never set from a friend's game, so it is done here only by this player's own lounger (or an older version's pull): in a friend's game the quest is never
	// theirs, and its first friend's stage starts it there for the session, as any quest's. Without this no MQ203 stage was
	// ever reported, live or in the baseline (an objective-less quest of a shared type counted as started only by an
	// objective shown), so the memory's way out (1000) never reached a friend: the close of a game whose player isn't in the
	// memory (ClosesOutside) never ran, and a friend left in it by an older version never came out at the next join. A table,
	// not a rule for every objective-less quest of a shared type: those include DiMA's memories (DLC03MQ04_01 to _05), the
	// Institute's teleport (MQ206BoS, MQ206Min, MQ206RR), MQ00 and the factions' background starters, whose stages were
	// never reported and were never read for a friend's game. Each row's way in is in its quest's file. Sorted by file and
	// quest.
	//
	// The memory's own stages (a row's stages up to memoryTo) are its player's alone the other way too: a game whose way in
	// isn't done never reports one that it did by itself (OthersMemory). There the quest runs only because a friend's stage
	// started it, and its stages' scripts start that game's own copies of the memory's scenes (MQ203 140
	// InitializeAllScenes, the walk's MakeMemoryVisible; MQ204 10 Amari's wake-up scene; up to 0.29.8 MQ203 100 Amari's
	// voice-over and 120 IntroDone too, SOLO since: 120 left the memory's paused look on that game's screen).
	// They run with nobody in them and set the memory's next stages on their own clock. A rig run had a friend's game set
	// MQ203 120 about 9 s after the host's 100, and 320, 420 and 520 about 4 s after the host's 300, 400 and 500: past the
	// 3 s in which a stage counts as a script's reaction to a friend's, so they were reported, and the lounger player's game
	// set 120, 140 and 320 ahead of its own walk, opening the next memory before its player got there. MQ204's 5 (the
	// wake-up scene's end) can come the same way, and MQ203 1100, which 5's script sets. None of them is that game's own
	// play: its player is outside, and its way in, a SOLO stage, is never set from a friend's game. MQ204's later stages
	// (15, the talk with Amari, on) are each player's own play, reported as any quest's.
	struct ChainStart
	{
		std::uint8_t  file;
		std::uint32_t quest;
		std::uint32_t wayInQuest;  // a SOLO way in that leads to it: done here only by this player's own play
		std::uint16_t wayInStage;
		std::uint16_t memoryTo;  // its stages up to this one are the memory's: never reported from a game whose way in isn't done
	};
	inline constexpr ChainStart CHAIN_STARTS[] = {
		{ 0, 0x0229EA, 0x0229E9, 300, 0xFFFF },  // MQ203: MQ202 300 (the lounger) sets its 10, into the memory; no objectives; all of it the memory
		{ 0, 0x06B500, 0x0229EA, 10, 10 },       // MQ204: the way out (MQ203 1000, where the player went in at MQ203 10) sets its 10; objectives from 15
	};

	[[nodiscard]] constexpr const ChainStart* FindChainStart(File a_file, std::uint32_t a_quest)
	{
		for (const auto& row : CHAIN_STARTS) {
			if (row.file == static_cast<std::uint8_t>(a_file) && row.quest == a_quest) {
				return &row;
			}
		}
		return nullptr;
	}

	// Whether a quest with a CHAIN_STARTS row counts as started here: its way in is done here (this player went in), and it
	// runs or has stages done (MQ203 stopped by its 1100 still has them: the host's baseline carries them).
	[[nodiscard]] constexpr bool ChainStarted(const ChainStart* a_row, bool a_wayInDone, bool a_running, bool a_anyDone)
	{
		return a_row && a_wayInDone && (a_running || a_anyDone);
	}

	// Whether a stage done in this game by itself (not set from a friend's) is one of the memory's (a CHAIN_STARTS row's, up
	// to its memoryTo) in a game whose player didn't go in (the row's way in isn't done here): never reported, live, held as
	// done before the quest was started, or set by a mirror's timer (QuestSync). The friends' stages of it are still set
	// here, so a friend outside gets the walk, the way out (the close), MQ203 1100 and MQ204 10 and 5. A rule on what each
	// game reports, not a timing window: the friend's copies of the scenes end whenever they end. A game whose player is in
	// the memory (its own lounger, or an older version's pull) reports them as before.
	[[nodiscard]] constexpr bool OthersMemory(const ChainStart* a_row, std::uint16_t a_stage, bool a_wayInDone)
	{
		return a_row && !a_wayInDone && a_stage <= a_row->memoryTo;
	}

	// Story quests that begin with a stage that shows no objective, and which count as started here once that stage is done
	// (QuestSync's SessionStarted), whoever did it. Shadow of Steel's 5 (BoS201), the Prydwen's arrival: the terminal on Fort
	// Hagen's roof sets it, and its first objective comes with 10, seconds later at the end of the announcement, or only once
	// the player has met the Brotherhood (BoS201QuestScript::FlyoverStuff). Until then its 5 was held as done before the
	// quest was started, so a friend was told of the arrival late or never (rig, 2026-12-30: ScriptDoors::Flight). What 5's
	// script does is meant for any progress with the Brotherhood: the terminal is the main story's, and the script asks how
	// far the player is (BoS200, BoSM01, DN165's 11) before each thing that depends on it. Sanctuary's 20 (Min01), the end of
	// the talk in Concord: only its 1000 shows an objective, and that comes with Sturges's talk (250). A player who said yes to
	// Preston first had 2000, the Minutemen's general, and no friend was told (rig, 2026-12-31). Sorted by file and quest.
	struct StageStart
	{
		std::uint8_t  file;
		std::uint32_t quest;
		std::uint16_t stage;
	};
	inline constexpr StageStart STAGE_STARTS[] = {
		{ 0, 0x02BF21, 5 },   // BoS201: the Prydwen arrives
		{ 0, 0x05DEE4, 20 },  // Min01: Preston's people leave for Sanctuary
	};

	[[nodiscard]] constexpr const StageStart* FindStageStart(File a_file, std::uint32_t a_quest)
	{
		for (const auto& row : STAGE_STARTS) {
			if (row.file == static_cast<std::uint8_t>(a_file) && row.quest == a_quest) {
				return &row;
			}
		}
		return nullptr;
	}

	inline std::optional<File> FileOf(std::string_view a_name)
	{
		const auto is = [&](std::string_view a_file) {
			return std::ranges::equal(a_name, a_file, [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); });
		};
		if (is("Fallout4.esm")) {
			return File::kFallout4;
		}
		if (is("DLCCoast.esm")) {
			return File::kCoast;
		}
		if (is("DLCRobot.esm")) {
			return File::kRobot;
		}
		if (is("DLCNukaWorld.esm")) {
			return File::kNukaWorld;
		}
		return std::nullopt;
	}

	// The game file a StageRules::File names, as the load order lists it (tools/questscan.cs MASTERS: Fallout4.esm,
	// DLCCoast.esm, DLCRobot.esm, DLCNukaWorld.esm). The inverse of FileOf.
	inline constexpr std::string_view FileName(File a_file)
	{
		switch (a_file) {
		case File::kCoast:
			return "DLCCoast.esm";
		case File::kRobot:
			return "DLCRobot.esm";
		case File::kNukaWorld:
			return "DLCNukaWorld.esm";
		default:
			return "Fallout4.esm";
		}
	}

	inline const Rule* Find(File a_file, std::uint32_t a_quest, std::uint16_t a_stage)
	{
		const auto key = std::tuple{ static_cast<std::uint8_t>(a_file), a_quest, a_stage };
		const auto it = std::ranges::lower_bound(RULES, key, {}, [](const Rule& a_rule) { return std::tuple{ a_rule.file, a_rule.quest, a_rule.stage }; });
		return it != std::end(RULES) && std::tuple{ it->file, it->quest, it->stage } == key ? &*it : nullptr;
	}

	// The opening's quests in Fallout4.esm (see Story::InOpening): MQ102 "Out of Time" until the player first steps
	// out of Vault 111 (its 10, set by the trigger outside the vault's lift), and the vault's dialogue quest, whose
	// stages put the player in the cryopod (40), play the vault's scenes, open the vault door (95), give the last
	// look in the mirror (98), start the ride up (100, set by the lift's script, which then fades the screen to black
	// and leaves it so until the trigger at the top fades it back in) and greet the player outside (110). Every player
	// goes through these in their own game, in their own order (a dialogue quest's stages aren't in order: each game
	// has a different set), and set from a friend's anywhere else they pull the player back into the pod or start the
	// vault's scenes around them. Never reported, never set from a friend's.
	inline constexpr std::uint32_t MQ102 = 0x01CC2A;
	inline constexpr std::uint16_t MQ102_OUT_OF_THE_VAULT = 10;
	inline constexpr std::uint32_t DIALOGUE_VAULT111 = 0x01ED62;

	inline bool IsOpening(File a_file, std::uint32_t a_quest, std::uint16_t a_stage)
	{
		if (a_file != File::kFallout4) {
			return false;
		}
		return (a_quest == MQ102 && a_stage < MQ102_OUT_OF_THE_VAULT) || a_quest == DIALOGUE_VAULT111;
	}

	// A developer's quickstart (a kDebug row): a stage the game never sets in play, only the console does, which jumps the
	// player to a later point of its quest and sets what play would have set by then (DN084 2: the relay to Mass Fusion's
	// roof and the Brotherhood's kick-out with it). Not a player's progress and nobody's choice: never reported, left out
	// of the host's baseline, and dropped when a friend's comes all the same (an older version's report, a session file
	// that has one), as the opening's stages are; one that reached the queue is skipped (Judge). What such a stage did in
	// the game that set it is that game's own too: the stages its script set there are not reported either, while the
	// quickstart is done in that game (QUICKSTART_SETS, below, which says exactly which and what is still reported).
	inline bool IsDebug(File a_file, std::uint32_t a_quest, std::uint16_t a_stage)
	{
		const auto rule = Find(a_file, a_quest, a_stage);
		return rule && (rule->flags & kDebug);
	}

	// The stages that are each player's own: the kOwn rows of RULES, named here because kOwn is kPays's bit and a row's
	// flags alone can't say which of the two it is (tools/questscan.ps1 -Own, from RuleScan's OWN in tools/questscan.cs,
	// the list read by hand that gives the rows their kOwn too). Every row here has a RULES row whose only flag is that
	// bit, and no payment is here (tests/StageRulesTests.cpp). Sorted by file, quest and stage.
	struct OwnStage
	{
		std::uint8_t  file;
		std::uint32_t quest;
		std::uint16_t stage;
	};
	inline constexpr OwnStage OWN_STAGES[] = {
		{ 0, 0x0229F7, 7 },  // MS02: a nuclear blast placed on the player, the submarine's warhead set off by their own choice
		{ 0, 0x0229F7, 17 },  // the controls taken with that blast, which nothing in the game gives back
		{ 0, 0x0537FF, 30 },  // BoS202: the vertibird's passenger made a ghost, without fast travel, until their own flight ends
		{ 0, 0x05BC93, 250 },  // DialogueRailroad: nine tenths of the player's health taken, their own injection
		{ 3, 0x00CBD0, 20 }, { 3, 0x00CBD0, 21 }, { 3, 0x00CBD0, 22 }, { 3, 0x00CBD0, 23 }, { 3, 0x00CBD0, 24 }, { 3, 0x00CBD0, 25 }, { 3, 0x00CBD0, 26 }, { 3, 0x00CBD0, 27 },  // DLC04DialogueHubologists: the rads cast on the player in the extraction chair
		{ 3, 0x00CBD0, 40 }, { 3, 0x00CBD0, 41 },  // the donation's objective shown
		{ 3, 0x00CBD0, 50 }, { 3, 0x00CBD0, 51 }, { 3, 0x00CBD0, 52 }, { 3, 0x00CBD0, 53 }, { 3, 0x00CBD0, 54 }, { 3, 0x00CBD0, 55 }, { 3, 0x00CBD0, 56 }, { 3, 0x00CBD0, 57 },  // the rank's global and its bonus spell (50 the robes too), the objective completed
		{ 3, 0x00CBD0, 100 },  // the objective failed
	};

	[[nodiscard]] constexpr bool IsOwn(File a_file, std::uint32_t a_quest, std::uint16_t a_stage)
	{
		for (const auto& own : OWN_STAGES) {
			if (own.file == static_cast<std::uint8_t>(a_file) && own.quest == a_quest && own.stage == a_stage) {
				return true;
			}
		}
		return false;
	}

	// Whether a row is a payment, something handed in that QuestRewards may share with the friends (their games mark such a
	// stage done). An own stage has the same bit and is none: marked done in a friend's game, their own choice would be gone.
	[[nodiscard]] constexpr bool IsPayment(const Rule& a_rule)
	{
		return (a_rule.flags & kPays) != 0 && !IsOwn(static_cast<File>(a_rule.file), a_rule.quest, a_rule.stage);
	}

	// Why a stage Judge skipped is not set, for the log ("QuestSync: not setting <quest> stage <n>: <this>"). A payment
	// says (kPays) and a player's own stage says (kOwn), each only its own: the rig's check that a stage is each player's
	// own reads the second, and must not pass on a payment's skip. A stage with no row (a_rule null) is skipped only for
	// moving the player.
	[[nodiscard]] constexpr const char* WhySkipped(const Rule* a_rule)
	{
		const std::uint8_t flags = a_rule ? a_rule->flags : std::uint8_t{ 0 };
		if (flags & kDebug) {
			return "it is a developer's quickstart, which only the console sets";
		}
		if (const auto solo = FindSolo(a_rule)) {
			return solo->insideQuest ? "it brings the player out of a memory, and this player isn't in it (SOLO)" :
			       solo->own         ? "it is part of a memory, which is the lounger's player's alone, set by each game's own as its player goes through it (SOLO)" :
			                           "it takes the player into a memory, which is the lounger's player's alone (SOLO)";
		}
		if (flags & kPays) {
			return IsOwn(static_cast<File>(a_rule->file), a_rule->quest, a_rule->stage) ? "it is what that player does alone, each player's own (kOwn)" :
			                                                                               "it takes caps or items from the player (kPays)";
		}
		if (flags & kStory) {
			return "it moves the main story or a faction's on, and the story isn't shared";
		}
		return "it moves the player, who isn't with the friend who did it";
	}

	// What a developer's quickstart sets in the game where the console set it. A console quickstart is the typing player's
	// own, and so is everything its script did there: the stages it set, itself or through the stages it sets, the
	// functions it calls and the quests it starts (their start-up stages), as far down as that goes. While a quickstart
	// (byQuest's byStage) is done in a game, that game reports none of the stages its rows name, live
	// or in the host's baseline (QuestSync.cpp: SetByQuickstart), so no friend is kicked out of a faction or moved on
	// through a quest on the strength of a stage nobody played: DN084 2, 4, 6 and 8 set BoSKickOut 30 (and 2 InstMassFusion
	// 30, whose own script sets BoSKickOut 20); DN084 1, 3, 5, 7 and 9 set BoS303 30, which makes the Institute the
	// player's enemy and, for a player in the Institute, starts its kick-out, as BoS303 1 and 2 do (2 sets DN084 3 as
	// well); Inst307Fight 0 to 8 set BoSKickOut 20, through its 1, and so do RR304 20, 25 and 30, through its 1 and RR303
	// 1; MQ302 2, Min301 0 and 1 and MinDestBoS 0 start the Institute's kick-out too; and the Brotherhood's own
	// quickstarts (BoS101 0 to BoSM04 4) set its questline done up to their point, in a friend's game too if they were
	// sent. Every kDebug row's set is here (6195 rows), but for Mass Fusion's two side markers (last point). Exactly what
	// that covers:
	//  - It goes by the quickstart's stage being done in the game, which the save keeps, not by when it was set: the
	//    rows' stages are left out of every later baseline from that save too. So a stage of the rows that play set in
	//    that game (before the console did; or later, where the script had not: next point) is not reported from it
	//    either. What the session already holds stays in it.
	//  - The rows are every stage the script can set, both sides of each branch that the game's state decides, so more
	//    than one run of it sets (DN084 3 to 9 have InstMassFusion's 40 to 70 beside BoS303's, where the script sets one
	//    quest's, by the side the quickstart took; BoS303 30 starts InstKickOut only for a player who is in the Institute).
	//  - Only what the scan follows from the scripts: a SetStage with a literal stage, a Start, or a Stop (the quest's shutdown
	//    stages: MQ103 1000 and MQ104 1000 under MS07 0), on a quest it can name (the script's own, the quest a property
	//    holds in the quest's record, one named by the property or by its script).
	//    Not followed, and so reported as any other stage when the game sets it: a stage that is no literal (the
	//    companions' affinity thresholds, under both kick-outs), and whatever is set later by something the script only
	//    starts or waits for: a scene, a timer, an event, a line of dialogue, a terminal. tools/questscan.ps1 -Quickstarts
	//    lists each call it did not follow.
	//  - Quest stages, and the "quest completed" line of a quest whose current stage is one of them. What the script did
	//    to the world of the game that ran it (who it killed, enabled or moved, a faction now that player's enemy) is that
	//    game's state, and the other sync systems carry it as they carry any.
	//  - What is played on from there is play, and is reported: DN084 2 at the console and then the building fought
	//    through sends DN084's and InstMassFusion's later stages. A friend's game sets them without the ones left out;
	//    docs/DESIGN.md ("A console quickstart is the typing player's own") says what that does there.
	//  - Not Mass Fusion's side markers, DN084 11 (the Brotherhood's) and 12 (the Institute's): they have no rows, by hand
	//    in the scan (QuickstartScan.SideMarker), and so are reported from the game that typed the quickstart as any stage
	//    is. The quest's real stages choose the side by them ("11, else": DN084 20, 270, 315, 350, 410, 420, 450; "11, else
	//    if 12": 50, 200, 210), so a friend's game without them took the Institute's side beside a player who took the
	//    Brotherhood's, or neither. Their own scripts run no kick-out and move nobody: 11 enables the Brotherhood's part of
	//    the roof, 12 the Institute's and sets DialogueInstitute 20, as in any session where play reaches them.
	// Generated with tools/questscan.ps1 -Quickstarts (QuickstartScan and MoveScan.Sets in tools/questscan.cs). Sorted by
	// file, quest and stage, then the quickstart's file, quest and stage: one row for each quickstart that sets the stage.
	struct QuickstartSet
	{
		std::uint8_t  file;      // File: the quest's whose stage a quickstart's script sets
		std::uint32_t quest;
		std::uint16_t stage;
		std::uint8_t  byFile;    // File: the quickstart's quest's
		std::uint32_t byQuest;
		std::uint16_t byStage;   // the quickstart: that quest's stage, a kDebug row
	};
	inline constexpr QuickstartSet QUICKSTART_SETS[] = {
		{ 0, 0x003648, 170, 0, 0x0229FC, 0 },  // DialogueDiamondCity 170 <- MS07 0
		{ 0, 0x003648, 170, 0, 0x0229FE, 0 },  // DialogueDiamondCity 170 <- MS07c 0
		{ 0, 0x003648, 170, 0, 0x0229FE, 1 },  // DialogueDiamondCity 170 <- MS07c 1
		{ 0, 0x003648, 170, 0, 0x0229FE, 190 },  // DialogueDiamondCity 170 <- MS07c 190
		{ 0, 0x003648, 600, 0, 0x0229FC, 0 },  // DialogueDiamondCity 600 <- MS07 0
		{ 0, 0x003648, 600, 0, 0x0229FE, 0 },  // DialogueDiamondCity 600 <- MS07c 0
		{ 0, 0x003648, 600, 0, 0x0229FE, 1 },  // DialogueDiamondCity 600 <- MS07c 1
		{ 0, 0x003648, 600, 0, 0x0229FE, 190 },  // DialogueDiamondCity 600 <- MS07c 190
		{ 0, 0x0179F3, 100, 0, 0x0229EE, 2 },  // DialogueConcordArea 100 <- MQ302 2
		{ 0, 0x0179F3, 100, 0, 0x0DDFDB, 0 },  // DialogueConcordArea 100 <- Min301 0
		{ 0, 0x0179F3, 100, 0, 0x0DDFDB, 1 },  // DialogueConcordArea 100 <- Min301 1
		{ 0, 0x0179F3, 100, 0, 0x0DFB3C, 0 },  // DialogueConcordArea 100 <- MinDestBoS 0
		{ 0, 0x0179F3, 200, 0, 0x0229EE, 2 },  // DialogueConcordArea 200 <- MQ302 2
		{ 0, 0x0179F3, 200, 0, 0x0DDFDB, 0 },  // DialogueConcordArea 200 <- Min301 0
		{ 0, 0x0179F3, 200, 0, 0x0DDFDB, 1 },  // DialogueConcordArea 200 <- Min301 1
		{ 0, 0x0179F3, 200, 0, 0x0DFB3C, 0 },  // DialogueConcordArea 200 <- MinDestBoS 0
		{ 0, 0x0190BC, 0, 0, 0x0229E6, 0 },  // DialogueDiamondCityEntrance 0 <- MQ105 0
		{ 0, 0x0190BC, 0, 0, 0x0229E7, 0 },  // DialogueDiamondCityEntrance 0 <- MQ106 0
		{ 0, 0x0190BC, 0, 0, 0x0459D2, 6 },  // DialogueDiamondCityEntrance 0 <- RR101 6
		{ 0, 0x0190BC, 23, 0, 0x0229E6, 0 },  // DialogueDiamondCityEntrance 23 <- MQ105 0
		{ 0, 0x0190BC, 23, 0, 0x0229E7, 0 },  // DialogueDiamondCityEntrance 23 <- MQ106 0
		{ 0, 0x0190BC, 23, 0, 0x0459D2, 6 },  // DialogueDiamondCityEntrance 23 <- RR101 6
		{ 0, 0x0190BC, 25, 0, 0x0229E6, 0 },  // DialogueDiamondCityEntrance 25 <- MQ105 0
		{ 0, 0x0190BC, 25, 0, 0x0229E7, 0 },  // DialogueDiamondCityEntrance 25 <- MQ106 0
		{ 0, 0x0190BC, 25, 0, 0x0459D2, 6 },  // DialogueDiamondCityEntrance 25 <- RR101 6
		{ 0, 0x0190BC, 30, 0, 0x0229E6, 0 },  // DialogueDiamondCityEntrance 30 <- MQ105 0
		{ 0, 0x0190BC, 30, 0, 0x0229E7, 0 },  // DialogueDiamondCityEntrance 30 <- MQ106 0
		{ 0, 0x0190BC, 30, 0, 0x0459D2, 6 },  // DialogueDiamondCityEntrance 30 <- RR101 6
		{ 0, 0x0190BC, 50, 0, 0x0229E6, 0 },  // DialogueDiamondCityEntrance 50 <- MQ105 0
		{ 0, 0x0190BC, 50, 0, 0x0229E7, 0 },  // DialogueDiamondCityEntrance 50 <- MQ106 0
		{ 0, 0x0190BC, 52, 0, 0x0229E6, 0 },  // DialogueDiamondCityEntrance 52 <- MQ105 0
		{ 0, 0x0190BC, 55, 0, 0x0229E6, 0 },  // DialogueDiamondCityEntrance 55 <- MQ105 0
		{ 0, 0x0190BC, 1000, 0, 0x0229E6, 0 },  // DialogueDiamondCityEntrance 1000 <- MQ105 0
		{ 0, 0x0190BC, 1000, 0, 0x0229E7, 0 },  // DialogueDiamondCityEntrance 1000 <- MQ106 0
		{ 0, 0x01CB51, 10, 0, 0x01CB51, 0 },  // MS07a 10 <- MS07a 0
		{ 0, 0x01CB51, 15, 0, 0x01CB51, 0 },  // MS07a 15 <- MS07a 0
		{ 0, 0x01CC2A, 10, 2, 0x000801, 0 },  // MQ102 10 <- DLC01MQ02 0
		{ 0, 0x01CC2A, 10, 2, 0x0010F5, 0 },  // MQ102 10 <- DLC01MQ05 0
		{ 0, 0x01CC2A, 10, 2, 0x002833, 0 },  // MQ102 10 <- DLC01MQ04 0
		{ 0, 0x01CC2A, 10, 2, 0x002833, 1 },  // MQ102 10 <- DLC01MQ04 1
		{ 0, 0x01CC2A, 10, 2, 0x002833, 2 },  // MQ102 10 <- DLC01MQ04 2
		{ 0, 0x01CC2A, 10, 2, 0x002833, 3 },  // MQ102 10 <- DLC01MQ04 3
		{ 0, 0x01CC2A, 15, 0, 0x04402C, 0 },  // MQ102 15 <- BoSM02 0
		{ 0, 0x01CC2A, 15, 0, 0x04402C, 1 },  // MQ102 15 <- BoSM02 1
		{ 0, 0x01CC2A, 15, 0, 0x04402C, 2 },  // MQ102 15 <- BoSM02 2
		{ 0, 0x01CC2A, 15, 0, 0x04402C, 3 },  // MQ102 15 <- BoSM02 3
		{ 0, 0x01CC2A, 15, 0, 0x04402C, 4 },  // MQ102 15 <- BoSM02 4
		{ 0, 0x01CC2A, 15, 0, 0x04402C, 5 },  // MQ102 15 <- BoSM02 5
		{ 0, 0x01CC2A, 15, 0, 0x04402C, 6 },  // MQ102 15 <- BoSM02 6
		{ 0, 0x01CC2A, 15, 0, 0x04402C, 7 },  // MQ102 15 <- BoSM02 7
		{ 0, 0x01CC2A, 15, 0, 0x04402C, 8 },  // MQ102 15 <- BoSM02 8
		{ 0, 0x01CC2A, 15, 0, 0x04402C, 9 },  // MQ102 15 <- BoSM02 9
		{ 0, 0x01CC2A, 15, 0, 0x0ADCE5, 0 },  // MQ102 15 <- BoSM04 0
		{ 0, 0x01CC2A, 15, 0, 0x0ADCE5, 1 },  // MQ102 15 <- BoSM04 1
		{ 0, 0x01CC2A, 15, 0, 0x0ADCE5, 2 },  // MQ102 15 <- BoSM04 2
		{ 0, 0x01CC2A, 15, 0, 0x0ADCE5, 3 },  // MQ102 15 <- BoSM04 3
		{ 0, 0x01CC2A, 15, 0, 0x0ADCE5, 4 },  // MQ102 15 <- BoSM04 4
		{ 0, 0x01CC2A, 15, 0, 0x0B1D79, 0 },  // MQ102 15 <- BoSM01 0
		{ 0, 0x01CC2A, 15, 0, 0x0B1D79, 1 },  // MQ102 15 <- BoSM01 1
		{ 0, 0x01CC2A, 15, 0, 0x142EDC, 0 },  // MQ102 15 <- BoSM00 0
		{ 0, 0x01CC2A, 15, 2, 0x000801, 0 },  // MQ102 15 <- DLC01MQ02 0
		{ 0, 0x01CC2A, 15, 2, 0x0010F5, 0 },  // MQ102 15 <- DLC01MQ05 0
		{ 0, 0x01CC2A, 15, 2, 0x002833, 0 },  // MQ102 15 <- DLC01MQ04 0
		{ 0, 0x01CC2A, 15, 2, 0x002833, 1 },  // MQ102 15 <- DLC01MQ04 1
		{ 0, 0x01CC2A, 15, 2, 0x002833, 2 },  // MQ102 15 <- DLC01MQ04 2
		{ 0, 0x01CC2A, 15, 2, 0x002833, 3 },  // MQ102 15 <- DLC01MQ04 3
		{ 0, 0x01CC2A, 20, 2, 0x000801, 0 },  // MQ102 20 <- DLC01MQ02 0
		{ 0, 0x01CC2A, 20, 2, 0x0010F5, 0 },  // MQ102 20 <- DLC01MQ05 0
		{ 0, 0x01CC2A, 20, 2, 0x002833, 0 },  // MQ102 20 <- DLC01MQ04 0
		{ 0, 0x01CC2A, 20, 2, 0x002833, 1 },  // MQ102 20 <- DLC01MQ04 1
		{ 0, 0x01CC2A, 20, 2, 0x002833, 2 },  // MQ102 20 <- DLC01MQ04 2
		{ 0, 0x01CC2A, 20, 2, 0x002833, 3 },  // MQ102 20 <- DLC01MQ04 3
		{ 0, 0x01CC2A, 50, 2, 0x0010F5, 0 },  // MQ102 50 <- DLC01MQ05 0
		{ 0, 0x01CC2A, 55, 0, 0x0229EE, 2 },  // MQ102 55 <- MQ302 2
		{ 0, 0x01CC2A, 55, 0, 0x0DDFDB, 0 },  // MQ102 55 <- Min301 0
		{ 0, 0x01CC2A, 55, 0, 0x0DDFDB, 1 },  // MQ102 55 <- Min301 1
		{ 0, 0x01CC2A, 55, 0, 0x0DFB3C, 0 },  // MQ102 55 <- MinDestBoS 0
		{ 0, 0x01CC2A, 61, 0, 0x0229EE, 2 },  // MQ102 61 <- MQ302 2
		{ 0, 0x01CC2A, 61, 0, 0x0DDFDB, 0 },  // MQ102 61 <- Min301 0
		{ 0, 0x01CC2A, 61, 0, 0x0DDFDB, 1 },  // MQ102 61 <- Min301 1
		{ 0, 0x01CC2A, 61, 0, 0x0DFB3C, 0 },  // MQ102 61 <- MinDestBoS 0
		{ 0, 0x01CC2A, 85, 0, 0x0229EE, 2 },  // MQ102 85 <- MQ302 2
		{ 0, 0x01CC2A, 85, 0, 0x0DDFDB, 0 },  // MQ102 85 <- Min301 0
		{ 0, 0x01CC2A, 85, 0, 0x0DDFDB, 1 },  // MQ102 85 <- Min301 1
		{ 0, 0x01CC2A, 85, 0, 0x0DFB3C, 0 },  // MQ102 85 <- MinDestBoS 0
		{ 0, 0x01CC2A, 90, 0, 0x0229EE, 2 },  // MQ102 90 <- MQ302 2
		{ 0, 0x01CC2A, 90, 0, 0x0DDFDB, 0 },  // MQ102 90 <- Min301 0
		{ 0, 0x01CC2A, 90, 0, 0x0DDFDB, 1 },  // MQ102 90 <- Min301 1
		{ 0, 0x01CC2A, 90, 0, 0x0DFB3C, 0 },  // MQ102 90 <- MinDestBoS 0
		{ 0, 0x01CC2A, 100, 0, 0x0229EE, 2 },  // MQ102 100 <- MQ302 2
		{ 0, 0x01CC2A, 100, 0, 0x0DDFDB, 0 },  // MQ102 100 <- Min301 0
		{ 0, 0x01CC2A, 100, 0, 0x0DDFDB, 1 },  // MQ102 100 <- Min301 1
		{ 0, 0x01CC2A, 100, 0, 0x0DFB3C, 0 },  // MQ102 100 <- MinDestBoS 0
		{ 0, 0x01CC2A, 130, 0, 0x0229EE, 2 },  // MQ102 130 <- MQ302 2
		{ 0, 0x01CC2A, 130, 0, 0x0DDFDB, 0 },  // MQ102 130 <- Min301 0
		{ 0, 0x01CC2A, 130, 0, 0x0DDFDB, 1 },  // MQ102 130 <- Min301 1
		{ 0, 0x01CC2A, 130, 0, 0x0DFB3C, 0 },  // MQ102 130 <- MinDestBoS 0
		{ 0, 0x01CC2A, 140, 0, 0x0229EE, 2 },  // MQ102 140 <- MQ302 2
		{ 0, 0x01CC2A, 140, 0, 0x0DDFDB, 0 },  // MQ102 140 <- Min301 0
		{ 0, 0x01CC2A, 140, 0, 0x0DDFDB, 1 },  // MQ102 140 <- Min301 1
		{ 0, 0x01CC2A, 140, 0, 0x0DFB3C, 0 },  // MQ102 140 <- MinDestBoS 0
		{ 0, 0x01CC2A, 150, 0, 0x0229EE, 2 },  // MQ102 150 <- MQ302 2
		{ 0, 0x01CC2A, 150, 0, 0x0DDFDB, 0 },  // MQ102 150 <- Min301 0
		{ 0, 0x01CC2A, 150, 0, 0x0DDFDB, 1 },  // MQ102 150 <- Min301 1
		{ 0, 0x01CC2A, 150, 0, 0x0DFB3C, 0 },  // MQ102 150 <- MinDestBoS 0
		{ 0, 0x01CC2A, 200, 0, 0x0229EE, 2 },  // MQ102 200 <- MQ302 2
		{ 0, 0x01CC2A, 200, 0, 0x0DDFDB, 0 },  // MQ102 200 <- Min301 0
		{ 0, 0x01CC2A, 200, 0, 0x0DDFDB, 1 },  // MQ102 200 <- Min301 1
		{ 0, 0x01CC2A, 200, 0, 0x0DFB3C, 0 },  // MQ102 200 <- MinDestBoS 0
		{ 0, 0x01CC2A, 1000, 0, 0x0229EE, 2 },  // MQ102 1000 <- MQ302 2
		{ 0, 0x01CC2A, 1000, 0, 0x0DDFDB, 0 },  // MQ102 1000 <- Min301 0
		{ 0, 0x01CC2A, 1000, 0, 0x0DDFDB, 1 },  // MQ102 1000 <- Min301 1
		{ 0, 0x01CC2A, 1000, 0, 0x0DFB3C, 0 },  // MQ102 1000 <- MinDestBoS 0
		{ 0, 0x01D806, 1, 0, 0x0229EE, 2 },  // DN092 1 <- MQ302 2
		{ 0, 0x01D806, 1, 0, 0x0DDFDB, 0 },  // DN092 1 <- Min301 0
		{ 0, 0x01D806, 1, 0, 0x0DDFDB, 1 },  // DN092 1 <- Min301 1
		{ 0, 0x01D806, 1, 0, 0x0DFB3C, 0 },  // DN092 1 <- MinDestBoS 0
		{ 0, 0x01D806, 60, 0, 0x0229EE, 2 },  // DN092 60 <- MQ302 2
		{ 0, 0x01D806, 60, 0, 0x0DDFDB, 0 },  // DN092 60 <- Min301 0
		{ 0, 0x01D806, 60, 0, 0x0DDFDB, 1 },  // DN092 60 <- Min301 1
		{ 0, 0x01D806, 60, 0, 0x0DFB3C, 0 },  // DN092 60 <- MinDestBoS 0
		{ 0, 0x01D806, 100, 0, 0x0229EE, 2 },  // DN092 100 <- MQ302 2
		{ 0, 0x01D806, 100, 0, 0x0DDFDB, 0 },  // DN092 100 <- Min301 0
		{ 0, 0x01D806, 100, 0, 0x0DDFDB, 1 },  // DN092 100 <- Min301 1
		{ 0, 0x01D806, 100, 0, 0x0DFB3C, 0 },  // DN092 100 <- MinDestBoS 0
		{ 0, 0x01E5E7, 20, 0, 0x0FDC8C, 0 },  // BoSDansePostGame 20 <- BoS303 0
		{ 0, 0x01E5E7, 20, 0, 0x0FDC8C, 1 },  // BoSDansePostGame 20 <- BoS303 1
		{ 0, 0x01E5E7, 20, 0, 0x0FDC8C, 2 },  // BoSDansePostGame 20 <- BoS303 2
		{ 0, 0x01E5E7, 20, 0, 0x0FDC8C, 3 },  // BoSDansePostGame 20 <- BoS303 3
		{ 0, 0x01E5E7, 20, 0, 0x107A1C, 0 },  // BoSDansePostGame 20 <- BoS302B 0
		{ 0, 0x01E5E7, 20, 0, 0x173ED9, 0 },  // BoSDansePostGame 20 <- BoS304 0
		{ 0, 0x01E5E7, 20, 0, 0x173ED9, 1 },  // BoSDansePostGame 20 <- BoS304 1
		{ 0, 0x01E5E7, 20, 0, 0x173ED9, 2 },  // BoSDansePostGame 20 <- BoS304 2
		{ 0, 0x01E64E, 5, 0, 0x0229EE, 2 },  // DialogueCodsworthPostWar 5 <- MQ302 2
		{ 0, 0x01E64E, 5, 0, 0x0DDFDB, 0 },  // DialogueCodsworthPostWar 5 <- Min301 0
		{ 0, 0x01E64E, 5, 0, 0x0DDFDB, 1 },  // DialogueCodsworthPostWar 5 <- Min301 1
		{ 0, 0x01E64E, 5, 0, 0x0DFB3C, 0 },  // DialogueCodsworthPostWar 5 <- MinDestBoS 0
		{ 0, 0x01E64E, 10, 2, 0x0010F5, 0 },  // DialogueCodsworthPostWar 10 <- DLC01MQ05 0
		{ 0, 0x01E64E, 35, 2, 0x0010F5, 0 },  // DialogueCodsworthPostWar 35 <- DLC01MQ05 0
		{ 0, 0x01E64E, 40, 2, 0x0010F5, 0 },  // DialogueCodsworthPostWar 40 <- DLC01MQ05 0
		{ 0, 0x01E64E, 200, 2, 0x0010F5, 0 },  // DialogueCodsworthPostWar 200 <- DLC01MQ05 0
		{ 0, 0x01E64E, 250, 2, 0x0010F5, 0 },  // DialogueCodsworthPostWar 250 <- DLC01MQ05 0
		{ 0, 0x01ED62, 110, 2, 0x000801, 0 },  // DialogueVault111 110 <- DLC01MQ02 0
		{ 0, 0x01ED62, 110, 2, 0x0010F5, 0 },  // DialogueVault111 110 <- DLC01MQ05 0
		{ 0, 0x01ED62, 110, 2, 0x002833, 0 },  // DialogueVault111 110 <- DLC01MQ04 0
		{ 0, 0x01ED62, 110, 2, 0x002833, 1 },  // DialogueVault111 110 <- DLC01MQ04 1
		{ 0, 0x01ED62, 110, 2, 0x002833, 2 },  // DialogueVault111 110 <- DLC01MQ04 2
		{ 0, 0x01ED62, 110, 2, 0x002833, 3 },  // DialogueVault111 110 <- DLC01MQ04 3
		{ 0, 0x01F25E, 10, 0, 0x0229FC, 0 },  // MQ104 10 <- MS07 0
		{ 0, 0x01F25E, 10, 0, 0x0229FE, 0 },  // MQ104 10 <- MS07c 0
		{ 0, 0x01F25E, 10, 0, 0x0229FE, 1 },  // MQ104 10 <- MS07c 1
		{ 0, 0x01F25E, 10, 0, 0x0229FE, 190 },  // MQ104 10 <- MS07c 190
		{ 0, 0x01F25E, 110, 0, 0x0229E6, 0 },  // MQ104 110 <- MQ105 0
		{ 0, 0x01F25E, 120, 0, 0x0229E6, 0 },  // MQ104 120 <- MQ105 0
		{ 0, 0x01F25E, 1000, 0, 0x0229FC, 0 },  // MQ104 1000 <- MS07 0
		{ 0, 0x01F25E, 1000, 0, 0x0229FE, 0 },  // MQ104 1000 <- MS07c 0
		{ 0, 0x01F25E, 1000, 0, 0x0229FE, 1 },  // MQ104 1000 <- MS07c 1
		{ 0, 0x01F25E, 1000, 0, 0x0229FE, 190 },  // MQ104 1000 <- MS07c 190
		{ 0, 0x0229E5, 10, 0, 0x0229E6, 0 },  // MQ103 10 <- MQ105 0
		{ 0, 0x0229E5, 10, 0, 0x0229E7, 0 },  // MQ103 10 <- MQ106 0
		{ 0, 0x0229E5, 10, 0, 0x0229EE, 2 },  // MQ103 10 <- MQ302 2
		{ 0, 0x0229E5, 10, 0, 0x0459D2, 6 },  // MQ103 10 <- RR101 6
		{ 0, 0x0229E5, 10, 0, 0x0DDFDB, 0 },  // MQ103 10 <- Min301 0
		{ 0, 0x0229E5, 10, 0, 0x0DDFDB, 1 },  // MQ103 10 <- Min301 1
		{ 0, 0x0229E5, 10, 0, 0x0DFB3C, 0 },  // MQ103 10 <- MinDestBoS 0
		{ 0, 0x0229E5, 20, 0, 0x0229E6, 0 },  // MQ103 20 <- MQ105 0
		{ 0, 0x0229E5, 20, 0, 0x0229FC, 0 },  // MQ103 20 <- MS07 0
		{ 0, 0x0229E5, 20, 0, 0x0229FE, 0 },  // MQ103 20 <- MS07c 0
		{ 0, 0x0229E5, 20, 0, 0x0229FE, 1 },  // MQ103 20 <- MS07c 1
		{ 0, 0x0229E5, 20, 0, 0x0229FE, 190 },  // MQ103 20 <- MS07c 190
		{ 0, 0x0229E5, 30, 0, 0x0229E6, 0 },  // MQ103 30 <- MQ105 0
		{ 0, 0x0229E5, 30, 0, 0x0229FC, 0 },  // MQ103 30 <- MS07 0
		{ 0, 0x0229E5, 30, 0, 0x0229FE, 0 },  // MQ103 30 <- MS07c 0
		{ 0, 0x0229E5, 30, 0, 0x0229FE, 1 },  // MQ103 30 <- MS07c 1
		{ 0, 0x0229E5, 30, 0, 0x0229FE, 190 },  // MQ103 30 <- MS07c 190
		{ 0, 0x0229E5, 100, 0, 0x0229FC, 0 },  // MQ103 100 <- MS07 0
		{ 0, 0x0229E5, 100, 0, 0x0229FE, 0 },  // MQ103 100 <- MS07c 0
		{ 0, 0x0229E5, 100, 0, 0x0229FE, 1 },  // MQ103 100 <- MS07c 1
		{ 0, 0x0229E5, 100, 0, 0x0229FE, 190 },  // MQ103 100 <- MS07c 190
		{ 0, 0x0229E5, 1000, 0, 0x0229FC, 0 },  // MQ103 1000 <- MS07 0
		{ 0, 0x0229E5, 1000, 0, 0x0229FE, 0 },  // MQ103 1000 <- MS07c 0
		{ 0, 0x0229E5, 1000, 0, 0x0229FE, 1 },  // MQ103 1000 <- MS07c 1
		{ 0, 0x0229E5, 1000, 0, 0x0229FE, 190 },  // MQ103 1000 <- MS07c 190
		{ 0, 0x0229E6, 310, 0, 0x0229E7, 0 },  // MQ105 310 <- MQ106 0
		{ 0, 0x0229E6, 320, 0, 0x0229E7, 0 },  // MQ105 320 <- MQ106 0
		{ 0, 0x0229E6, 410, 0, 0x0229E7, 0 },  // MQ105 410 <- MQ106 0
		{ 0, 0x0229E6, 410, 1, 0x001B3E, 10 },  // MQ105 410 <- DLC03MQ00 10
		{ 0, 0x0229E6, 510, 0, 0x0229E7, 0 },  // MQ105 510 <- MQ106 0
		{ 0, 0x0229E6, 510, 1, 0x001B3E, 10 },  // MQ105 510 <- DLC03MQ00 10
		{ 0, 0x0229E6, 1000, 0, 0x0229E7, 0 },  // MQ105 1000 <- MQ106 0
		{ 0, 0x0229E6, 1000, 1, 0x001B3E, 10 },  // MQ105 1000 <- DLC03MQ00 10
		{ 0, 0x0229E7, 10, 0, 0x0229E7, 0 },  // MQ106 10 <- MQ106 0
		{ 0, 0x0229E7, 10, 1, 0x001B3E, 10 },  // MQ106 10 <- DLC03MQ00 10
		{ 0, 0x0229E7, 2000, 0, 0x0229E9, 0 },  // MQ106 2000 <- MQ202 0
		{ 0, 0x0229E7, 2000, 0, 0x0229EA, 0 },  // MQ106 2000 <- MQ203 0
		{ 0, 0x0229E8, 150, 0, 0x0229E9, 0 },  // MQ201 150 <- MQ202 0
		{ 0, 0x0229E8, 150, 0, 0x0229EA, 0 },  // MQ201 150 <- MQ203 0
		{ 0, 0x0229E9, 10, 0, 0x0229E9, 0 },  // MQ202 10 <- MQ202 0
		{ 0, 0x0229E9, 10, 0, 0x0229EA, 0 },  // MQ202 10 <- MQ203 0
		{ 0, 0x0229E9, 300, 0, 0x0229EA, 0 },  // MQ202 300 <- MQ203 0
		{ 0, 0x0229E9, 310, 0, 0x0229EA, 0 },  // MQ202 310 <- MQ203 0
		{ 0, 0x0229E9, 310, 0, 0x0229EA, 1 },  // MQ202 310 <- MQ203 1
		{ 0, 0x0229E9, 310, 0, 0x0229EA, 2 },  // MQ202 310 <- MQ203 2
		{ 0, 0x0229E9, 310, 0, 0x0229EA, 3 },  // MQ202 310 <- MQ203 3
		{ 0, 0x0229E9, 310, 0, 0x0229EA, 4 },  // MQ202 310 <- MQ203 4
		{ 0, 0x0229E9, 310, 0, 0x0229EA, 5 },  // MQ202 310 <- MQ203 5
		{ 0, 0x0229E9, 310, 0, 0x0229EA, 6 },  // MQ202 310 <- MQ203 6
		{ 0, 0x0229E9, 310, 0, 0x0229EA, 7 },  // MQ202 310 <- MQ203 7
		{ 0, 0x0229E9, 310, 0, 0x0229EA, 8 },  // MQ202 310 <- MQ203 8
		{ 0, 0x0229EA, 10, 0, 0x0229EA, 0 },  // MQ203 10 <- MQ203 0
		{ 0, 0x0229EA, 10, 0, 0x0229EA, 1 },  // MQ203 10 <- MQ203 1
		{ 0, 0x0229EA, 10, 0, 0x0229EA, 2 },  // MQ203 10 <- MQ203 2
		{ 0, 0x0229EA, 10, 0, 0x0229EA, 3 },  // MQ203 10 <- MQ203 3
		{ 0, 0x0229EA, 10, 0, 0x0229EA, 4 },  // MQ203 10 <- MQ203 4
		{ 0, 0x0229EA, 10, 0, 0x0229EA, 5 },  // MQ203 10 <- MQ203 5
		{ 0, 0x0229EA, 10, 0, 0x0229EA, 6 },  // MQ203 10 <- MQ203 6
		{ 0, 0x0229EA, 10, 0, 0x0229EA, 7 },  // MQ203 10 <- MQ203 7
		{ 0, 0x0229EA, 10, 0, 0x0229EA, 8 },  // MQ203 10 <- MQ203 8
		{ 0, 0x0229EA, 20, 0, 0x0229EA, 0 },  // MQ203 20 <- MQ203 0
		{ 0, 0x0229EA, 20, 0, 0x0229EA, 1 },  // MQ203 20 <- MQ203 1
		{ 0, 0x0229EA, 20, 0, 0x0229EA, 2 },  // MQ203 20 <- MQ203 2
		{ 0, 0x0229EA, 20, 0, 0x0229EA, 3 },  // MQ203 20 <- MQ203 3
		{ 0, 0x0229EA, 20, 0, 0x0229EA, 4 },  // MQ203 20 <- MQ203 4
		{ 0, 0x0229EA, 20, 0, 0x0229EA, 5 },  // MQ203 20 <- MQ203 5
		{ 0, 0x0229EA, 20, 0, 0x0229EA, 6 },  // MQ203 20 <- MQ203 6
		{ 0, 0x0229EA, 20, 0, 0x0229EA, 7 },  // MQ203 20 <- MQ203 7
		{ 0, 0x0229EA, 20, 0, 0x0229EA, 8 },  // MQ203 20 <- MQ203 8
		{ 0, 0x0229EA, 100, 0, 0x0229EA, 0 },  // MQ203 100 <- MQ203 0
		{ 0, 0x0229EA, 100, 0, 0x0229EA, 1 },  // MQ203 100 <- MQ203 1
		{ 0, 0x0229EA, 100, 0, 0x0229EA, 2 },  // MQ203 100 <- MQ203 2
		{ 0, 0x0229EA, 100, 0, 0x0229EA, 3 },  // MQ203 100 <- MQ203 3
		{ 0, 0x0229EA, 100, 0, 0x0229EA, 4 },  // MQ203 100 <- MQ203 4
		{ 0, 0x0229EA, 100, 0, 0x0229EA, 5 },  // MQ203 100 <- MQ203 5
		{ 0, 0x0229EA, 100, 0, 0x0229EA, 6 },  // MQ203 100 <- MQ203 6
		{ 0, 0x0229EA, 100, 0, 0x0229EA, 7 },  // MQ203 100 <- MQ203 7
		{ 0, 0x0229EA, 100, 0, 0x0229EA, 8 },  // MQ203 100 <- MQ203 8
		{ 0, 0x0229EA, 200, 0, 0x0229EA, 2 },  // MQ203 200 <- MQ203 2
		{ 0, 0x0229EA, 200, 0, 0x0229EA, 3 },  // MQ203 200 <- MQ203 3
		{ 0, 0x0229EA, 200, 0, 0x0229EA, 4 },  // MQ203 200 <- MQ203 4
		{ 0, 0x0229EA, 200, 0, 0x0229EA, 5 },  // MQ203 200 <- MQ203 5
		{ 0, 0x0229EA, 200, 0, 0x0229EA, 6 },  // MQ203 200 <- MQ203 6
		{ 0, 0x0229EA, 200, 0, 0x0229EA, 7 },  // MQ203 200 <- MQ203 7
		{ 0, 0x0229EA, 200, 0, 0x0229EA, 8 },  // MQ203 200 <- MQ203 8
		{ 0, 0x0229EA, 220, 0, 0x0229EA, 2 },  // MQ203 220 <- MQ203 2
		{ 0, 0x0229EA, 300, 0, 0x0229EA, 3 },  // MQ203 300 <- MQ203 3
		{ 0, 0x0229EA, 300, 0, 0x0229EA, 4 },  // MQ203 300 <- MQ203 4
		{ 0, 0x0229EA, 300, 0, 0x0229EA, 5 },  // MQ203 300 <- MQ203 5
		{ 0, 0x0229EA, 300, 0, 0x0229EA, 6 },  // MQ203 300 <- MQ203 6
		{ 0, 0x0229EA, 300, 0, 0x0229EA, 7 },  // MQ203 300 <- MQ203 7
		{ 0, 0x0229EA, 300, 0, 0x0229EA, 8 },  // MQ203 300 <- MQ203 8
		{ 0, 0x0229EA, 320, 0, 0x0229EA, 3 },  // MQ203 320 <- MQ203 3
		{ 0, 0x0229EA, 400, 0, 0x0229EA, 4 },  // MQ203 400 <- MQ203 4
		{ 0, 0x0229EA, 400, 0, 0x0229EA, 5 },  // MQ203 400 <- MQ203 5
		{ 0, 0x0229EA, 400, 0, 0x0229EA, 6 },  // MQ203 400 <- MQ203 6
		{ 0, 0x0229EA, 400, 0, 0x0229EA, 7 },  // MQ203 400 <- MQ203 7
		{ 0, 0x0229EA, 400, 0, 0x0229EA, 8 },  // MQ203 400 <- MQ203 8
		{ 0, 0x0229EA, 420, 0, 0x0229EA, 4 },  // MQ203 420 <- MQ203 4
		{ 0, 0x0229EA, 500, 0, 0x0229EA, 5 },  // MQ203 500 <- MQ203 5
		{ 0, 0x0229EA, 500, 0, 0x0229EA, 6 },  // MQ203 500 <- MQ203 6
		{ 0, 0x0229EA, 500, 0, 0x0229EA, 7 },  // MQ203 500 <- MQ203 7
		{ 0, 0x0229EA, 500, 0, 0x0229EA, 8 },  // MQ203 500 <- MQ203 8
		{ 0, 0x0229EA, 520, 0, 0x0229EA, 5 },  // MQ203 520 <- MQ203 5
		{ 0, 0x0229EA, 600, 0, 0x0229EA, 6 },  // MQ203 600 <- MQ203 6
		{ 0, 0x0229EA, 600, 0, 0x0229EA, 7 },  // MQ203 600 <- MQ203 7
		{ 0, 0x0229EA, 600, 0, 0x0229EA, 8 },  // MQ203 600 <- MQ203 8
		{ 0, 0x0229EA, 620, 0, 0x0229EA, 6 },  // MQ203 620 <- MQ203 6
		{ 0, 0x0229EA, 700, 0, 0x0229EA, 7 },  // MQ203 700 <- MQ203 7
		{ 0, 0x0229EA, 700, 0, 0x0229EA, 8 },  // MQ203 700 <- MQ203 8
		{ 0, 0x0229EA, 720, 0, 0x0229EA, 7 },  // MQ203 720 <- MQ203 7
		{ 0, 0x0229EA, 720, 0, 0x0229EA, 8 },  // MQ203 720 <- MQ203 8
		{ 0, 0x0229EA, 1000, 0, 0x0229EA, 1 },  // MQ203 1000 <- MQ203 1
		{ 0, 0x0229EA, 1000, 0, 0x0229EA, 2 },  // MQ203 1000 <- MQ203 2
		{ 0, 0x0229EA, 1000, 0, 0x0229EA, 3 },  // MQ203 1000 <- MQ203 3
		{ 0, 0x0229EA, 1000, 0, 0x0229EA, 4 },  // MQ203 1000 <- MQ203 4
		{ 0, 0x0229EA, 1000, 0, 0x0229EA, 5 },  // MQ203 1000 <- MQ203 5
		{ 0, 0x0229EA, 1000, 0, 0x0229EA, 6 },  // MQ203 1000 <- MQ203 6
		{ 0, 0x0229EA, 1000, 0, 0x0229EA, 7 },  // MQ203 1000 <- MQ203 7
		{ 0, 0x0229EA, 1000, 0, 0x0229EA, 8 },  // MQ203 1000 <- MQ203 8
		{ 0, 0x0229EA, 1000, 0, 0x06B500, 0 },  // MQ203 1000 <- MQ204 0
		{ 0, 0x0229EB, 10, 0, 0x0229EE, 0 },  // MQ205 10 <- MQ302 0
		{ 0, 0x0229EB, 10, 0, 0x0229EE, 1 },  // MQ205 10 <- MQ302 1
		{ 0, 0x0229EB, 10, 0, 0x0229EE, 2 },  // MQ205 10 <- MQ302 2
		{ 0, 0x0229EB, 10, 0, 0x0229EE, 3 },  // MQ205 10 <- MQ302 3
		{ 0, 0x0229EB, 10, 0, 0x0B1752, 0 },  // MQ205 10 <- MQ206 0
		{ 0, 0x0229EB, 10, 0, 0x0DDFDB, 0 },  // MQ205 10 <- Min301 0
		{ 0, 0x0229EB, 10, 0, 0x0DDFDB, 1 },  // MQ205 10 <- Min301 1
		{ 0, 0x0229EB, 10, 0, 0x0DFB3C, 0 },  // MQ205 10 <- MinDestBoS 0
		{ 0, 0x0229EB, 100, 0, 0x0229EE, 0 },  // MQ205 100 <- MQ302 0
		{ 0, 0x0229EB, 100, 0, 0x0229EE, 1 },  // MQ205 100 <- MQ302 1
		{ 0, 0x0229EB, 100, 0, 0x0229EE, 2 },  // MQ205 100 <- MQ302 2
		{ 0, 0x0229EB, 100, 0, 0x0229EE, 3 },  // MQ205 100 <- MQ302 3
		{ 0, 0x0229EB, 100, 0, 0x0B1752, 0 },  // MQ205 100 <- MQ206 0
		{ 0, 0x0229EB, 100, 0, 0x0DDFDB, 0 },  // MQ205 100 <- Min301 0
		{ 0, 0x0229EB, 100, 0, 0x0DDFDB, 1 },  // MQ205 100 <- Min301 1
		{ 0, 0x0229EB, 100, 0, 0x0DFB3C, 0 },  // MQ205 100 <- MinDestBoS 0
		{ 0, 0x0229EC, 0, 0, 0x0229EE, 2 },  // MQ207 0 <- MQ302 2
		{ 0, 0x0229EC, 0, 0, 0x0DDFDB, 0 },  // MQ207 0 <- Min301 0
		{ 0, 0x0229EC, 0, 0, 0x0DDFDB, 1 },  // MQ207 0 <- Min301 1
		{ 0, 0x0229EC, 0, 0, 0x0DFB3C, 0 },  // MQ207 0 <- MinDestBoS 0
		{ 0, 0x0229EC, 180, 0, 0x0229EE, 2 },  // MQ207 180 <- MQ302 2
		{ 0, 0x0229EC, 180, 0, 0x0DDFDB, 0 },  // MQ207 180 <- Min301 0
		{ 0, 0x0229EC, 180, 0, 0x0DDFDB, 1 },  // MQ207 180 <- Min301 1
		{ 0, 0x0229EC, 180, 0, 0x0DFB3C, 0 },  // MQ207 180 <- MinDestBoS 0
		{ 0, 0x0229EC, 200, 0, 0x0229EE, 2 },  // MQ207 200 <- MQ302 2
		{ 0, 0x0229EC, 200, 0, 0x0DDFDB, 0 },  // MQ207 200 <- Min301 0
		{ 0, 0x0229EC, 200, 0, 0x0DDFDB, 1 },  // MQ207 200 <- Min301 1
		{ 0, 0x0229EC, 200, 0, 0x0DFB3C, 0 },  // MQ207 200 <- MinDestBoS 0
		{ 0, 0x0229EE, 10, 0, 0x0229EE, 0 },  // MQ302 10 <- MQ302 0
		{ 0, 0x0229EE, 10, 0, 0x0229EE, 1 },  // MQ302 10 <- MQ302 1
		{ 0, 0x0229EE, 10, 0, 0x0229EE, 2 },  // MQ302 10 <- MQ302 2
		{ 0, 0x0229EE, 10, 0, 0x0229EE, 3 },  // MQ302 10 <- MQ302 3
		{ 0, 0x0229EE, 10, 0, 0x0C9B0B, 50 },  // MQ302 10 <- MQ00 50
		{ 0, 0x0229EE, 10, 0, 0x0C9B0B, 60 },  // MQ302 10 <- MQ00 60
		{ 0, 0x0229EE, 10, 0, 0x0DFB3C, 0 },  // MQ302 10 <- MinDestBoS 0
		{ 0, 0x0229EE, 10, 0, 0x10C64C, 10 },  // MQ302 10 <- MQ302RR 10
		{ 0, 0x0229EE, 100, 0, 0x0229EE, 0 },  // MQ302 100 <- MQ302 0
		{ 0, 0x0229EE, 100, 0, 0x0229EE, 1 },  // MQ302 100 <- MQ302 1
		{ 0, 0x0229EE, 100, 0, 0x0229EE, 2 },  // MQ302 100 <- MQ302 2
		{ 0, 0x0229EE, 100, 0, 0x0229EE, 3 },  // MQ302 100 <- MQ302 3
		{ 0, 0x0229EE, 100, 0, 0x0C9B0B, 50 },  // MQ302 100 <- MQ00 50
		{ 0, 0x0229EE, 100, 0, 0x0C9B0B, 60 },  // MQ302 100 <- MQ00 60
		{ 0, 0x0229EE, 100, 0, 0x0DFB3C, 0 },  // MQ302 100 <- MinDestBoS 0
		{ 0, 0x0229EE, 100, 0, 0x10C64C, 10 },  // MQ302 100 <- MQ302RR 10
		{ 0, 0x0229EE, 900, 0, 0x0C9B0B, 50 },  // MQ302 900 <- MQ00 50
		{ 0, 0x0229EE, 900, 0, 0x0C9B0B, 60 },  // MQ302 900 <- MQ00 60
		{ 0, 0x0229EE, 1000, 0, 0x0DFB3C, 0 },  // MQ302 1000 <- MinDestBoS 0
		{ 0, 0x0229FC, 2, 0, 0x0229FE, 0 },  // MS07 2 <- MS07c 0
		{ 0, 0x0229FC, 90, 0, 0x0229FE, 0 },  // MS07 90 <- MS07c 0
		{ 0, 0x0229FC, 1000, 0, 0x0229FE, 0 },  // MS07 1000 <- MS07c 0
		{ 0, 0x0229FE, 2, 0, 0x0229FE, 0 },  // MS07c 2 <- MS07c 0
		{ 0, 0x0229FE, 10, 0, 0x0229FE, 190 },  // MS07c 10 <- MS07c 190
		{ 0, 0x0229FE, 11, 0, 0x0229FE, 190 },  // MS07c 11 <- MS07c 190
		{ 0, 0x0229FE, 200, 0, 0x0229FE, 190 },  // MS07c 200 <- MS07c 190
		{ 0, 0x0229FE, 210, 0, 0x0229FE, 1 },  // MS07c 210 <- MS07c 1
		{ 0, 0x0229FE, 214, 0, 0x0229FE, 1 },  // MS07c 214 <- MS07c 1
		{ 0, 0x0229FE, 217, 0, 0x0229FE, 1 },  // MS07c 217 <- MS07c 1
		{ 0, 0x022A07, 10, 0, 0x022A07, 1 },  // MS16 10 <- MS16 1
		{ 0, 0x022A07, 60, 0, 0x022A07, 59 },  // MS16 60 <- MS16 59
		{ 0, 0x022A07, 65, 0, 0x022A07, 59 },  // MS16 65 <- MS16 59
		{ 0, 0x022A07, 95, 0, 0x022A07, 89 },  // MS16 95 <- MS16 89
		{ 0, 0x022A07, 100, 0, 0x022A07, 89 },  // MS16 100 <- MS16 89
		{ 0, 0x022A08, 180, 0, 0x0DFB3C, 0 },  // MS17 180 <- MinDestBoS 0
		{ 0, 0x022A08, 765, 0, 0x0DFB3C, 0 },  // MS17 765 <- MinDestBoS 0
		{ 0, 0x022A08, 770, 0, 0x0DFB3C, 0 },  // MS17 770 <- MinDestBoS 0
		{ 0, 0x022A08, 900, 0, 0x0DFB3C, 0 },  // MS17 900 <- MinDestBoS 0
		{ 0, 0x023802, 3, 0, 0x0229E6, 0 },  // DialogueDiamondCityMayorWallSpeech 3 <- MQ105 0
		{ 0, 0x023802, 3, 0, 0x0229E7, 0 },  // DialogueDiamondCityMayorWallSpeech 3 <- MQ106 0
		{ 0, 0x023802, 100, 0, 0x0229E6, 0 },  // DialogueDiamondCityMayorWallSpeech 100 <- MQ105 0
		{ 0, 0x023802, 100, 0, 0x0229E7, 0 },  // DialogueDiamondCityMayorWallSpeech 100 <- MQ106 0
		{ 0, 0x0254B7, 10, 0, 0x0254B7, 0 },  // DN154 10 <- DN154 0
		{ 0, 0x02AFE9, 10, 0, 0x0FDC8C, 0 },  // BoSPAMPostGame 10 <- BoS303 0
		{ 0, 0x02AFE9, 10, 0, 0x0FDC8C, 1 },  // BoSPAMPostGame 10 <- BoS303 1
		{ 0, 0x02AFE9, 10, 0, 0x0FDC8C, 2 },  // BoSPAMPostGame 10 <- BoS303 2
		{ 0, 0x02AFE9, 10, 0, 0x0FDC8C, 3 },  // BoSPAMPostGame 10 <- BoS303 3
		{ 0, 0x02AFE9, 10, 0, 0x173ED9, 0 },  // BoSPAMPostGame 10 <- BoS304 0
		{ 0, 0x02AFE9, 10, 0, 0x173ED9, 1 },  // BoSPAMPostGame 10 <- BoS304 1
		{ 0, 0x02AFE9, 10, 0, 0x173ED9, 2 },  // BoSPAMPostGame 10 <- BoS304 2
		{ 0, 0x02B4E9, 10, 0, 0x0229EE, 2 },  // Inst303 10 <- MQ302 2
		{ 0, 0x02B4E9, 10, 0, 0x043275, 1 },  // Inst303 10 <- RR303 1
		{ 0, 0x02B4E9, 10, 0, 0x06D646, 1 },  // Inst303 10 <- DN084 1
		{ 0, 0x02B4E9, 10, 0, 0x06D646, 2 },  // Inst303 10 <- DN084 2
		{ 0, 0x02B4E9, 10, 0, 0x06D646, 3 },  // Inst303 10 <- DN084 3
		{ 0, 0x02B4E9, 10, 0, 0x06D646, 4 },  // Inst303 10 <- DN084 4
		{ 0, 0x02B4E9, 10, 0, 0x06D646, 5 },  // Inst303 10 <- DN084 5
		{ 0, 0x02B4E9, 10, 0, 0x06D646, 6 },  // Inst303 10 <- DN084 6
		{ 0, 0x02B4E9, 10, 0, 0x06D646, 7 },  // Inst303 10 <- DN084 7
		{ 0, 0x02B4E9, 10, 0, 0x06D646, 8 },  // Inst303 10 <- DN084 8
		{ 0, 0x02B4E9, 10, 0, 0x06D646, 9 },  // Inst303 10 <- DN084 9
		{ 0, 0x02B4E9, 10, 0, 0x0DDFDB, 0 },  // Inst303 10 <- Min301 0
		{ 0, 0x02B4E9, 10, 0, 0x0DDFDB, 1 },  // Inst303 10 <- Min301 1
		{ 0, 0x02B4E9, 10, 0, 0x0DFB3C, 0 },  // Inst303 10 <- MinDestBoS 0
		{ 0, 0x02B4E9, 10, 0, 0x0FDC8C, 1 },  // Inst303 10 <- BoS303 1
		{ 0, 0x02B4E9, 10, 0, 0x0FDC8C, 2 },  // Inst303 10 <- BoS303 2
		{ 0, 0x02B4E9, 10, 0, 0x142FD3, 1 },  // Inst303 10 <- RR304 1
		{ 0, 0x02B4E9, 10, 0, 0x142FD3, 20 },  // Inst303 10 <- RR304 20
		{ 0, 0x02B4E9, 10, 0, 0x142FD3, 25 },  // Inst303 10 <- RR304 25
		{ 0, 0x02B4E9, 10, 0, 0x142FD3, 30 },  // Inst303 10 <- RR304 30
		{ 0, 0x02B4E9, 10, 0, 0x173ED9, 0 },  // Inst303 10 <- BoS304 0
		{ 0, 0x02B4E9, 10, 0, 0x173ED9, 1 },  // Inst303 10 <- BoS304 1
		{ 0, 0x02B4E9, 10, 0, 0x173ED9, 2 },  // Inst303 10 <- BoS304 2
		{ 0, 0x02B4E9, 10, 0, 0x174029, 0 },  // Inst303 10 <- Inst307Fight 0
		{ 0, 0x02B4E9, 10, 0, 0x174029, 1 },  // Inst303 10 <- Inst307Fight 1
		{ 0, 0x02B4E9, 10, 0, 0x174029, 2 },  // Inst303 10 <- Inst307Fight 2
		{ 0, 0x02B4E9, 10, 0, 0x174029, 3 },  // Inst303 10 <- Inst307Fight 3
		{ 0, 0x02B4E9, 10, 0, 0x174029, 4 },  // Inst303 10 <- Inst307Fight 4
		{ 0, 0x02B4E9, 10, 0, 0x174029, 5 },  // Inst303 10 <- Inst307Fight 5
		{ 0, 0x02B4E9, 10, 0, 0x174029, 6 },  // Inst303 10 <- Inst307Fight 6
		{ 0, 0x02B4E9, 10, 0, 0x174029, 7 },  // Inst303 10 <- Inst307Fight 7
		{ 0, 0x02B4E9, 10, 0, 0x174029, 8 },  // Inst303 10 <- Inst307Fight 8
		{ 0, 0x02B4E9, 1500, 0, 0x0229EE, 2 },  // Inst303 1500 <- MQ302 2
		{ 0, 0x02B4E9, 1500, 0, 0x043275, 1 },  // Inst303 1500 <- RR303 1
		{ 0, 0x02B4E9, 1500, 0, 0x06D646, 1 },  // Inst303 1500 <- DN084 1
		{ 0, 0x02B4E9, 1500, 0, 0x06D646, 2 },  // Inst303 1500 <- DN084 2
		{ 0, 0x02B4E9, 1500, 0, 0x06D646, 3 },  // Inst303 1500 <- DN084 3
		{ 0, 0x02B4E9, 1500, 0, 0x06D646, 4 },  // Inst303 1500 <- DN084 4
		{ 0, 0x02B4E9, 1500, 0, 0x06D646, 5 },  // Inst303 1500 <- DN084 5
		{ 0, 0x02B4E9, 1500, 0, 0x06D646, 6 },  // Inst303 1500 <- DN084 6
		{ 0, 0x02B4E9, 1500, 0, 0x06D646, 7 },  // Inst303 1500 <- DN084 7
		{ 0, 0x02B4E9, 1500, 0, 0x06D646, 8 },  // Inst303 1500 <- DN084 8
		{ 0, 0x02B4E9, 1500, 0, 0x06D646, 9 },  // Inst303 1500 <- DN084 9
		{ 0, 0x02B4E9, 1500, 0, 0x0DDFDB, 0 },  // Inst303 1500 <- Min301 0
		{ 0, 0x02B4E9, 1500, 0, 0x0DDFDB, 1 },  // Inst303 1500 <- Min301 1
		{ 0, 0x02B4E9, 1500, 0, 0x0DFB3C, 0 },  // Inst303 1500 <- MinDestBoS 0
		{ 0, 0x02B4E9, 1500, 0, 0x0FDC8C, 1 },  // Inst303 1500 <- BoS303 1
		{ 0, 0x02B4E9, 1500, 0, 0x0FDC8C, 2 },  // Inst303 1500 <- BoS303 2
		{ 0, 0x02B4E9, 1500, 0, 0x142FD3, 1 },  // Inst303 1500 <- RR304 1
		{ 0, 0x02B4E9, 1500, 0, 0x142FD3, 20 },  // Inst303 1500 <- RR304 20
		{ 0, 0x02B4E9, 1500, 0, 0x142FD3, 25 },  // Inst303 1500 <- RR304 25
		{ 0, 0x02B4E9, 1500, 0, 0x142FD3, 30 },  // Inst303 1500 <- RR304 30
		{ 0, 0x02B4E9, 1500, 0, 0x173ED9, 0 },  // Inst303 1500 <- BoS304 0
		{ 0, 0x02B4E9, 1500, 0, 0x173ED9, 1 },  // Inst303 1500 <- BoS304 1
		{ 0, 0x02B4E9, 1500, 0, 0x173ED9, 2 },  // Inst303 1500 <- BoS304 2
		{ 0, 0x02B4E9, 1500, 0, 0x174029, 0 },  // Inst303 1500 <- Inst307Fight 0
		{ 0, 0x02B4E9, 1500, 0, 0x174029, 1 },  // Inst303 1500 <- Inst307Fight 1
		{ 0, 0x02B4E9, 1500, 0, 0x174029, 2 },  // Inst303 1500 <- Inst307Fight 2
		{ 0, 0x02B4E9, 1500, 0, 0x174029, 3 },  // Inst303 1500 <- Inst307Fight 3
		{ 0, 0x02B4E9, 1500, 0, 0x174029, 4 },  // Inst303 1500 <- Inst307Fight 4
		{ 0, 0x02B4E9, 1500, 0, 0x174029, 5 },  // Inst303 1500 <- Inst307Fight 5
		{ 0, 0x02B4E9, 1500, 0, 0x174029, 6 },  // Inst303 1500 <- Inst307Fight 6
		{ 0, 0x02B4E9, 1500, 0, 0x174029, 7 },  // Inst303 1500 <- Inst307Fight 7
		{ 0, 0x02B4E9, 1500, 0, 0x174029, 8 },  // Inst303 1500 <- Inst307Fight 8
		{ 0, 0x02BF20, 10, 0, 0x02BF20, 0 },  // BoS200 10 <- BoS200 0
		{ 0, 0x02BF20, 10, 0, 0x02BF21, 1 },  // BoS200 10 <- BoS201 1
		{ 0, 0x02BF20, 10, 0, 0x02BF21, 2 },  // BoS200 10 <- BoS201 2
		{ 0, 0x02BF20, 10, 0, 0x02BF21, 3 },  // BoS200 10 <- BoS201 3
		{ 0, 0x02BF20, 10, 0, 0x02BF21, 4 },  // BoS200 10 <- BoS201 4
		{ 0, 0x02BF20, 10, 0, 0x04402C, 0 },  // BoS200 10 <- BoSM02 0
		{ 0, 0x02BF20, 10, 0, 0x04402C, 1 },  // BoS200 10 <- BoSM02 1
		{ 0, 0x02BF20, 10, 0, 0x04402C, 2 },  // BoS200 10 <- BoSM02 2
		{ 0, 0x02BF20, 10, 0, 0x04402C, 3 },  // BoS200 10 <- BoSM02 3
		{ 0, 0x02BF20, 10, 0, 0x04402C, 4 },  // BoS200 10 <- BoSM02 4
		{ 0, 0x02BF20, 10, 0, 0x04402C, 5 },  // BoS200 10 <- BoSM02 5
		{ 0, 0x02BF20, 10, 0, 0x04402C, 6 },  // BoS200 10 <- BoSM02 6
		{ 0, 0x02BF20, 10, 0, 0x04402C, 7 },  // BoS200 10 <- BoSM02 7
		{ 0, 0x02BF20, 10, 0, 0x04402C, 8 },  // BoS200 10 <- BoSM02 8
		{ 0, 0x02BF20, 10, 0, 0x04402C, 9 },  // BoS200 10 <- BoSM02 9
		{ 0, 0x02BF20, 10, 0, 0x0537FC, 0 },  // BoS200 10 <- BoS201B 0
		{ 0, 0x02BF20, 10, 0, 0x0537FF, 1 },  // BoS200 10 <- BoS202 1
		{ 0, 0x02BF20, 10, 0, 0x0537FF, 2 },  // BoS200 10 <- BoS202 2
		{ 0, 0x02BF20, 10, 0, 0x0ADCE5, 0 },  // BoS200 10 <- BoSM04 0
		{ 0, 0x02BF20, 10, 0, 0x0ADCE5, 1 },  // BoS200 10 <- BoSM04 1
		{ 0, 0x02BF20, 10, 0, 0x0ADCE5, 2 },  // BoS200 10 <- BoSM04 2
		{ 0, 0x02BF20, 10, 0, 0x0ADCE5, 3 },  // BoS200 10 <- BoSM04 3
		{ 0, 0x02BF20, 10, 0, 0x0ADCE5, 4 },  // BoS200 10 <- BoSM04 4
		{ 0, 0x02BF20, 10, 0, 0x0B1D79, 0 },  // BoS200 10 <- BoSM01 0
		{ 0, 0x02BF20, 10, 0, 0x0B1D79, 1 },  // BoS200 10 <- BoSM01 1
		{ 0, 0x02BF20, 10, 0, 0x0B9F9D, 0 },  // BoS200 10 <- BoS302 0
		{ 0, 0x02BF20, 10, 0, 0x0B9F9D, 1 },  // BoS200 10 <- BoS302 1
		{ 0, 0x02BF20, 10, 0, 0x0B9F9D, 2 },  // BoS200 10 <- BoS302 2
		{ 0, 0x02BF20, 10, 0, 0x0FDC8C, 0 },  // BoS200 10 <- BoS303 0
		{ 0, 0x02BF20, 10, 0, 0x0FDC8C, 1 },  // BoS200 10 <- BoS303 1
		{ 0, 0x02BF20, 10, 0, 0x0FDC8C, 2 },  // BoS200 10 <- BoS303 2
		{ 0, 0x02BF20, 10, 0, 0x0FDC8C, 3 },  // BoS200 10 <- BoS303 3
		{ 0, 0x02BF20, 10, 0, 0x107A1C, 0 },  // BoS200 10 <- BoS302B 0
		{ 0, 0x02BF20, 10, 0, 0x142EDC, 0 },  // BoS200 10 <- BoSM00 0
		{ 0, 0x02BF20, 10, 0, 0x173ED9, 0 },  // BoS200 10 <- BoS304 0
		{ 0, 0x02BF20, 10, 0, 0x173ED9, 1 },  // BoS200 10 <- BoS304 1
		{ 0, 0x02BF20, 10, 0, 0x173ED9, 2 },  // BoS200 10 <- BoS304 2
		{ 0, 0x02BF20, 20, 0, 0x04402C, 0 },  // BoS200 20 <- BoSM02 0
		{ 0, 0x02BF20, 20, 0, 0x04402C, 1 },  // BoS200 20 <- BoSM02 1
		{ 0, 0x02BF20, 20, 0, 0x04402C, 2 },  // BoS200 20 <- BoSM02 2
		{ 0, 0x02BF20, 20, 0, 0x04402C, 3 },  // BoS200 20 <- BoSM02 3
		{ 0, 0x02BF20, 20, 0, 0x04402C, 4 },  // BoS200 20 <- BoSM02 4
		{ 0, 0x02BF20, 20, 0, 0x04402C, 5 },  // BoS200 20 <- BoSM02 5
		{ 0, 0x02BF20, 20, 0, 0x04402C, 6 },  // BoS200 20 <- BoSM02 6
		{ 0, 0x02BF20, 20, 0, 0x04402C, 7 },  // BoS200 20 <- BoSM02 7
		{ 0, 0x02BF20, 20, 0, 0x04402C, 8 },  // BoS200 20 <- BoSM02 8
		{ 0, 0x02BF20, 20, 0, 0x04402C, 9 },  // BoS200 20 <- BoSM02 9
		{ 0, 0x02BF20, 20, 0, 0x0ADCE5, 0 },  // BoS200 20 <- BoSM04 0
		{ 0, 0x02BF20, 20, 0, 0x0ADCE5, 1 },  // BoS200 20 <- BoSM04 1
		{ 0, 0x02BF20, 20, 0, 0x0ADCE5, 2 },  // BoS200 20 <- BoSM04 2
		{ 0, 0x02BF20, 20, 0, 0x0ADCE5, 3 },  // BoS200 20 <- BoSM04 3
		{ 0, 0x02BF20, 20, 0, 0x0ADCE5, 4 },  // BoS200 20 <- BoSM04 4
		{ 0, 0x02BF20, 20, 0, 0x0B1D79, 0 },  // BoS200 20 <- BoSM01 0
		{ 0, 0x02BF20, 20, 0, 0x0B1D79, 1 },  // BoS200 20 <- BoSM01 1
		{ 0, 0x02BF20, 40, 0, 0x04402C, 0 },  // BoS200 40 <- BoSM02 0
		{ 0, 0x02BF20, 40, 0, 0x04402C, 1 },  // BoS200 40 <- BoSM02 1
		{ 0, 0x02BF20, 40, 0, 0x04402C, 2 },  // BoS200 40 <- BoSM02 2
		{ 0, 0x02BF20, 40, 0, 0x04402C, 3 },  // BoS200 40 <- BoSM02 3
		{ 0, 0x02BF20, 40, 0, 0x04402C, 4 },  // BoS200 40 <- BoSM02 4
		{ 0, 0x02BF20, 40, 0, 0x04402C, 5 },  // BoS200 40 <- BoSM02 5
		{ 0, 0x02BF20, 40, 0, 0x04402C, 6 },  // BoS200 40 <- BoSM02 6
		{ 0, 0x02BF20, 40, 0, 0x04402C, 7 },  // BoS200 40 <- BoSM02 7
		{ 0, 0x02BF20, 40, 0, 0x04402C, 8 },  // BoS200 40 <- BoSM02 8
		{ 0, 0x02BF20, 40, 0, 0x04402C, 9 },  // BoS200 40 <- BoSM02 9
		{ 0, 0x02BF20, 40, 0, 0x0ADCE5, 0 },  // BoS200 40 <- BoSM04 0
		{ 0, 0x02BF20, 40, 0, 0x0ADCE5, 1 },  // BoS200 40 <- BoSM04 1
		{ 0, 0x02BF20, 40, 0, 0x0ADCE5, 2 },  // BoS200 40 <- BoSM04 2
		{ 0, 0x02BF20, 40, 0, 0x0ADCE5, 3 },  // BoS200 40 <- BoSM04 3
		{ 0, 0x02BF20, 40, 0, 0x0ADCE5, 4 },  // BoS200 40 <- BoSM04 4
		{ 0, 0x02BF20, 40, 0, 0x0B1D79, 0 },  // BoS200 40 <- BoSM01 0
		{ 0, 0x02BF20, 40, 0, 0x0B1D79, 1 },  // BoS200 40 <- BoSM01 1
		{ 0, 0x02BF20, 40, 0, 0x142EDC, 0 },  // BoS200 40 <- BoSM00 0
		{ 0, 0x02BF20, 200, 0, 0x04402C, 0 },  // BoS200 200 <- BoSM02 0
		{ 0, 0x02BF20, 200, 0, 0x04402C, 1 },  // BoS200 200 <- BoSM02 1
		{ 0, 0x02BF20, 200, 0, 0x04402C, 2 },  // BoS200 200 <- BoSM02 2
		{ 0, 0x02BF20, 200, 0, 0x04402C, 3 },  // BoS200 200 <- BoSM02 3
		{ 0, 0x02BF20, 200, 0, 0x04402C, 4 },  // BoS200 200 <- BoSM02 4
		{ 0, 0x02BF20, 200, 0, 0x04402C, 5 },  // BoS200 200 <- BoSM02 5
		{ 0, 0x02BF20, 200, 0, 0x04402C, 6 },  // BoS200 200 <- BoSM02 6
		{ 0, 0x02BF20, 200, 0, 0x04402C, 7 },  // BoS200 200 <- BoSM02 7
		{ 0, 0x02BF20, 200, 0, 0x04402C, 8 },  // BoS200 200 <- BoSM02 8
		{ 0, 0x02BF20, 200, 0, 0x04402C, 9 },  // BoS200 200 <- BoSM02 9
		{ 0, 0x02BF20, 200, 0, 0x0ADCE5, 0 },  // BoS200 200 <- BoSM04 0
		{ 0, 0x02BF20, 200, 0, 0x0ADCE5, 1 },  // BoS200 200 <- BoSM04 1
		{ 0, 0x02BF20, 200, 0, 0x0ADCE5, 2 },  // BoS200 200 <- BoSM04 2
		{ 0, 0x02BF20, 200, 0, 0x0ADCE5, 3 },  // BoS200 200 <- BoSM04 3
		{ 0, 0x02BF20, 200, 0, 0x0ADCE5, 4 },  // BoS200 200 <- BoSM04 4
		{ 0, 0x02BF20, 200, 0, 0x0B1D79, 0 },  // BoS200 200 <- BoSM01 0
		{ 0, 0x02BF20, 200, 0, 0x0B1D79, 1 },  // BoS200 200 <- BoSM01 1
		{ 0, 0x02BF20, 255, 0, 0x02BF21, 1 },  // BoS200 255 <- BoS201 1
		{ 0, 0x02BF20, 255, 0, 0x02BF21, 2 },  // BoS200 255 <- BoS201 2
		{ 0, 0x02BF20, 255, 0, 0x02BF21, 3 },  // BoS200 255 <- BoS201 3
		{ 0, 0x02BF20, 255, 0, 0x02BF21, 4 },  // BoS200 255 <- BoS201 4
		{ 0, 0x02BF20, 255, 0, 0x04402C, 0 },  // BoS200 255 <- BoSM02 0
		{ 0, 0x02BF20, 255, 0, 0x04402C, 1 },  // BoS200 255 <- BoSM02 1
		{ 0, 0x02BF20, 255, 0, 0x04402C, 2 },  // BoS200 255 <- BoSM02 2
		{ 0, 0x02BF20, 255, 0, 0x04402C, 3 },  // BoS200 255 <- BoSM02 3
		{ 0, 0x02BF20, 255, 0, 0x04402C, 4 },  // BoS200 255 <- BoSM02 4
		{ 0, 0x02BF20, 255, 0, 0x04402C, 5 },  // BoS200 255 <- BoSM02 5
		{ 0, 0x02BF20, 255, 0, 0x04402C, 6 },  // BoS200 255 <- BoSM02 6
		{ 0, 0x02BF20, 255, 0, 0x04402C, 7 },  // BoS200 255 <- BoSM02 7
		{ 0, 0x02BF20, 255, 0, 0x04402C, 8 },  // BoS200 255 <- BoSM02 8
		{ 0, 0x02BF20, 255, 0, 0x04402C, 9 },  // BoS200 255 <- BoSM02 9
		{ 0, 0x02BF20, 255, 0, 0x0537FC, 0 },  // BoS200 255 <- BoS201B 0
		{ 0, 0x02BF20, 255, 0, 0x0537FF, 1 },  // BoS200 255 <- BoS202 1
		{ 0, 0x02BF20, 255, 0, 0x0537FF, 2 },  // BoS200 255 <- BoS202 2
		{ 0, 0x02BF20, 255, 0, 0x0ADCE5, 0 },  // BoS200 255 <- BoSM04 0
		{ 0, 0x02BF20, 255, 0, 0x0ADCE5, 1 },  // BoS200 255 <- BoSM04 1
		{ 0, 0x02BF20, 255, 0, 0x0ADCE5, 2 },  // BoS200 255 <- BoSM04 2
		{ 0, 0x02BF20, 255, 0, 0x0ADCE5, 3 },  // BoS200 255 <- BoSM04 3
		{ 0, 0x02BF20, 255, 0, 0x0ADCE5, 4 },  // BoS200 255 <- BoSM04 4
		{ 0, 0x02BF20, 255, 0, 0x0B1D79, 1 },  // BoS200 255 <- BoSM01 1
		{ 0, 0x02BF20, 255, 0, 0x0B9F9D, 0 },  // BoS200 255 <- BoS302 0
		{ 0, 0x02BF20, 255, 0, 0x0B9F9D, 1 },  // BoS200 255 <- BoS302 1
		{ 0, 0x02BF20, 255, 0, 0x0B9F9D, 2 },  // BoS200 255 <- BoS302 2
		{ 0, 0x02BF20, 255, 0, 0x0FDC8C, 0 },  // BoS200 255 <- BoS303 0
		{ 0, 0x02BF20, 255, 0, 0x0FDC8C, 1 },  // BoS200 255 <- BoS303 1
		{ 0, 0x02BF20, 255, 0, 0x0FDC8C, 2 },  // BoS200 255 <- BoS303 2
		{ 0, 0x02BF20, 255, 0, 0x0FDC8C, 3 },  // BoS200 255 <- BoS303 3
		{ 0, 0x02BF20, 255, 0, 0x107A1C, 0 },  // BoS200 255 <- BoS302B 0
		{ 0, 0x02BF20, 255, 0, 0x142EDC, 0 },  // BoS200 255 <- BoSM00 0
		{ 0, 0x02BF20, 255, 0, 0x173ED9, 0 },  // BoS200 255 <- BoS304 0
		{ 0, 0x02BF20, 255, 0, 0x173ED9, 1 },  // BoS200 255 <- BoS304 1
		{ 0, 0x02BF20, 255, 0, 0x173ED9, 2 },  // BoS200 255 <- BoS304 2
		{ 0, 0x02BF20, 355, 0, 0x0229EE, 2 },  // BoS200 355 <- MQ302 2
		{ 0, 0x02BF20, 355, 0, 0x043275, 1 },  // BoS200 355 <- RR303 1
		{ 0, 0x02BF20, 355, 0, 0x06D646, 2 },  // BoS200 355 <- DN084 2
		{ 0, 0x02BF20, 355, 0, 0x06D646, 4 },  // BoS200 355 <- DN084 4
		{ 0, 0x02BF20, 355, 0, 0x06D646, 6 },  // BoS200 355 <- DN084 6
		{ 0, 0x02BF20, 355, 0, 0x06D646, 8 },  // BoS200 355 <- DN084 8
		{ 0, 0x02BF20, 355, 0, 0x142FD3, 1 },  // BoS200 355 <- RR304 1
		{ 0, 0x02BF20, 355, 0, 0x142FD3, 20 },  // BoS200 355 <- RR304 20
		{ 0, 0x02BF20, 355, 0, 0x142FD3, 25 },  // BoS200 355 <- RR304 25
		{ 0, 0x02BF20, 355, 0, 0x142FD3, 30 },  // BoS200 355 <- RR304 30
		{ 0, 0x02BF20, 355, 0, 0x174029, 0 },  // BoS200 355 <- Inst307Fight 0
		{ 0, 0x02BF20, 355, 0, 0x174029, 1 },  // BoS200 355 <- Inst307Fight 1
		{ 0, 0x02BF20, 355, 0, 0x174029, 2 },  // BoS200 355 <- Inst307Fight 2
		{ 0, 0x02BF20, 355, 0, 0x174029, 3 },  // BoS200 355 <- Inst307Fight 3
		{ 0, 0x02BF20, 355, 0, 0x174029, 4 },  // BoS200 355 <- Inst307Fight 4
		{ 0, 0x02BF20, 355, 0, 0x174029, 5 },  // BoS200 355 <- Inst307Fight 5
		{ 0, 0x02BF20, 355, 0, 0x174029, 6 },  // BoS200 355 <- Inst307Fight 6
		{ 0, 0x02BF20, 355, 0, 0x174029, 7 },  // BoS200 355 <- Inst307Fight 7
		{ 0, 0x02BF20, 355, 0, 0x174029, 8 },  // BoS200 355 <- Inst307Fight 8
		{ 0, 0x02BF21, 10, 0, 0x02BF21, 1 },  // BoS201 10 <- BoS201 1
		{ 0, 0x02BF21, 10, 0, 0x02BF21, 2 },  // BoS201 10 <- BoS201 2
		{ 0, 0x02BF21, 10, 0, 0x02BF21, 3 },  // BoS201 10 <- BoS201 3
		{ 0, 0x02BF21, 10, 0, 0x02BF21, 4 },  // BoS201 10 <- BoS201 4
		{ 0, 0x02BF21, 20, 0, 0x02BF21, 1 },  // BoS201 20 <- BoS201 1
		{ 0, 0x02BF21, 20, 0, 0x02BF21, 2 },  // BoS201 20 <- BoS201 2
		{ 0, 0x02BF21, 20, 0, 0x02BF21, 3 },  // BoS201 20 <- BoS201 3
		{ 0, 0x02BF21, 20, 0, 0x02BF21, 4 },  // BoS201 20 <- BoS201 4
		{ 0, 0x02BF21, 20, 0, 0x04402C, 0 },  // BoS201 20 <- BoSM02 0
		{ 0, 0x02BF21, 20, 0, 0x04402C, 1 },  // BoS201 20 <- BoSM02 1
		{ 0, 0x02BF21, 20, 0, 0x04402C, 2 },  // BoS201 20 <- BoSM02 2
		{ 0, 0x02BF21, 20, 0, 0x04402C, 3 },  // BoS201 20 <- BoSM02 3
		{ 0, 0x02BF21, 20, 0, 0x04402C, 4 },  // BoS201 20 <- BoSM02 4
		{ 0, 0x02BF21, 20, 0, 0x04402C, 5 },  // BoS201 20 <- BoSM02 5
		{ 0, 0x02BF21, 20, 0, 0x04402C, 6 },  // BoS201 20 <- BoSM02 6
		{ 0, 0x02BF21, 20, 0, 0x04402C, 7 },  // BoS201 20 <- BoSM02 7
		{ 0, 0x02BF21, 20, 0, 0x04402C, 8 },  // BoS201 20 <- BoSM02 8
		{ 0, 0x02BF21, 20, 0, 0x04402C, 9 },  // BoS201 20 <- BoSM02 9
		{ 0, 0x02BF21, 20, 0, 0x0ADCE5, 0 },  // BoS201 20 <- BoSM04 0
		{ 0, 0x02BF21, 20, 0, 0x0ADCE5, 1 },  // BoS201 20 <- BoSM04 1
		{ 0, 0x02BF21, 20, 0, 0x0ADCE5, 2 },  // BoS201 20 <- BoSM04 2
		{ 0, 0x02BF21, 20, 0, 0x0ADCE5, 3 },  // BoS201 20 <- BoSM04 3
		{ 0, 0x02BF21, 20, 0, 0x0ADCE5, 4 },  // BoS201 20 <- BoSM04 4
		{ 0, 0x02BF21, 20, 0, 0x0B1D79, 0 },  // BoS201 20 <- BoSM01 0
		{ 0, 0x02BF21, 20, 0, 0x0B1D79, 1 },  // BoS201 20 <- BoSM01 1
		{ 0, 0x02BF21, 30, 0, 0x02BF21, 1 },  // BoS201 30 <- BoS201 1
		{ 0, 0x02BF21, 30, 0, 0x02BF21, 2 },  // BoS201 30 <- BoS201 2
		{ 0, 0x02BF21, 30, 0, 0x02BF21, 3 },  // BoS201 30 <- BoS201 3
		{ 0, 0x02BF21, 30, 0, 0x02BF21, 4 },  // BoS201 30 <- BoS201 4
		{ 0, 0x02BF21, 45, 0, 0x02BF21, 2 },  // BoS201 45 <- BoS201 2
		{ 0, 0x02BF21, 45, 0, 0x02BF21, 3 },  // BoS201 45 <- BoS201 3
		{ 0, 0x02BF21, 45, 0, 0x02BF21, 4 },  // BoS201 45 <- BoS201 4
		{ 0, 0x02BF21, 80, 0, 0x02BF21, 2 },  // BoS201 80 <- BoS201 2
		{ 0, 0x02BF21, 80, 0, 0x02BF21, 3 },  // BoS201 80 <- BoS201 3
		{ 0, 0x02BF21, 80, 0, 0x02BF21, 4 },  // BoS201 80 <- BoS201 4
		{ 0, 0x02BF21, 90, 0, 0x02BF21, 2 },  // BoS201 90 <- BoS201 2
		{ 0, 0x02BF21, 90, 0, 0x02BF21, 3 },  // BoS201 90 <- BoS201 3
		{ 0, 0x02BF21, 90, 0, 0x02BF21, 4 },  // BoS201 90 <- BoS201 4
		{ 0, 0x02BF21, 90, 0, 0x02BF21, 35 },  // BoS201 90 <- BoS201 35
		{ 0, 0x02BF21, 100, 0, 0x02BF21, 3 },  // BoS201 100 <- BoS201 3
		{ 0, 0x02BF21, 100, 0, 0x02BF21, 4 },  // BoS201 100 <- BoS201 4
		{ 0, 0x02BF21, 110, 0, 0x02BF21, 3 },  // BoS201 110 <- BoS201 3
		{ 0, 0x02BF21, 110, 0, 0x02BF21, 4 },  // BoS201 110 <- BoS201 4
		{ 0, 0x02BF21, 115, 0, 0x02BF21, 3 },  // BoS201 115 <- BoS201 3
		{ 0, 0x02BF21, 115, 0, 0x02BF21, 4 },  // BoS201 115 <- BoS201 4
		{ 0, 0x02BF21, 120, 0, 0x02BF21, 3 },  // BoS201 120 <- BoS201 3
		{ 0, 0x02BF21, 120, 0, 0x02BF21, 4 },  // BoS201 120 <- BoS201 4
		{ 0, 0x02BF21, 130, 0, 0x02BF21, 4 },  // BoS201 130 <- BoS201 4
		{ 0, 0x02BF21, 140, 0, 0x02BF21, 4 },  // BoS201 140 <- BoS201 4
		{ 0, 0x02BF21, 150, 0, 0x02BF21, 4 },  // BoS201 150 <- BoS201 4
		{ 0, 0x02BF21, 150, 0, 0x0537FC, 0 },  // BoS201 150 <- BoS201B 0
		{ 0, 0x02BF21, 150, 0, 0x0537FF, 1 },  // BoS201 150 <- BoS202 1
		{ 0, 0x02BF21, 150, 0, 0x0537FF, 2 },  // BoS201 150 <- BoS202 2
		{ 0, 0x02BF21, 150, 0, 0x0B9F9D, 0 },  // BoS201 150 <- BoS302 0
		{ 0, 0x02BF21, 150, 0, 0x0B9F9D, 1 },  // BoS201 150 <- BoS302 1
		{ 0, 0x02BF21, 150, 0, 0x0B9F9D, 2 },  // BoS201 150 <- BoS302 2
		{ 0, 0x02BF21, 150, 0, 0x0FDC8C, 0 },  // BoS201 150 <- BoS303 0
		{ 0, 0x02BF21, 150, 0, 0x0FDC8C, 1 },  // BoS201 150 <- BoS303 1
		{ 0, 0x02BF21, 150, 0, 0x0FDC8C, 2 },  // BoS201 150 <- BoS303 2
		{ 0, 0x02BF21, 150, 0, 0x0FDC8C, 3 },  // BoS201 150 <- BoS303 3
		{ 0, 0x02BF21, 150, 0, 0x107A1C, 0 },  // BoS201 150 <- BoS302B 0
		{ 0, 0x02BF21, 150, 0, 0x173ED9, 0 },  // BoS201 150 <- BoS304 0
		{ 0, 0x02BF21, 150, 0, 0x173ED9, 1 },  // BoS201 150 <- BoS304 1
		{ 0, 0x02BF21, 150, 0, 0x173ED9, 2 },  // BoS201 150 <- BoS304 2
		{ 0, 0x02BF21, 170, 0, 0x04402C, 0 },  // BoS201 170 <- BoSM02 0
		{ 0, 0x02BF21, 170, 0, 0x04402C, 1 },  // BoS201 170 <- BoSM02 1
		{ 0, 0x02BF21, 170, 0, 0x04402C, 2 },  // BoS201 170 <- BoSM02 2
		{ 0, 0x02BF21, 170, 0, 0x04402C, 3 },  // BoS201 170 <- BoSM02 3
		{ 0, 0x02BF21, 170, 0, 0x04402C, 4 },  // BoS201 170 <- BoSM02 4
		{ 0, 0x02BF21, 170, 0, 0x04402C, 5 },  // BoS201 170 <- BoSM02 5
		{ 0, 0x02BF21, 170, 0, 0x04402C, 6 },  // BoS201 170 <- BoSM02 6
		{ 0, 0x02BF21, 170, 0, 0x04402C, 7 },  // BoS201 170 <- BoSM02 7
		{ 0, 0x02BF21, 170, 0, 0x04402C, 8 },  // BoS201 170 <- BoSM02 8
		{ 0, 0x02BF21, 170, 0, 0x04402C, 9 },  // BoS201 170 <- BoSM02 9
		{ 0, 0x02BF21, 170, 0, 0x0ADCE5, 0 },  // BoS201 170 <- BoSM04 0
		{ 0, 0x02BF21, 170, 0, 0x0ADCE5, 1 },  // BoS201 170 <- BoSM04 1
		{ 0, 0x02BF21, 170, 0, 0x0ADCE5, 2 },  // BoS201 170 <- BoSM04 2
		{ 0, 0x02BF21, 170, 0, 0x0ADCE5, 3 },  // BoS201 170 <- BoSM04 3
		{ 0, 0x02BF21, 170, 0, 0x0ADCE5, 4 },  // BoS201 170 <- BoSM04 4
		{ 0, 0x02BF21, 170, 0, 0x0B1D79, 1 },  // BoS201 170 <- BoSM01 1
		{ 0, 0x02BF21, 255, 0, 0x04402C, 0 },  // BoS201 255 <- BoSM02 0
		{ 0, 0x02BF21, 255, 0, 0x04402C, 1 },  // BoS201 255 <- BoSM02 1
		{ 0, 0x02BF21, 255, 0, 0x04402C, 2 },  // BoS201 255 <- BoSM02 2
		{ 0, 0x02BF21, 255, 0, 0x04402C, 3 },  // BoS201 255 <- BoSM02 3
		{ 0, 0x02BF21, 255, 0, 0x04402C, 4 },  // BoS201 255 <- BoSM02 4
		{ 0, 0x02BF21, 255, 0, 0x04402C, 5 },  // BoS201 255 <- BoSM02 5
		{ 0, 0x02BF21, 255, 0, 0x04402C, 6 },  // BoS201 255 <- BoSM02 6
		{ 0, 0x02BF21, 255, 0, 0x04402C, 7 },  // BoS201 255 <- BoSM02 7
		{ 0, 0x02BF21, 255, 0, 0x04402C, 8 },  // BoS201 255 <- BoSM02 8
		{ 0, 0x02BF21, 255, 0, 0x04402C, 9 },  // BoS201 255 <- BoSM02 9
		{ 0, 0x02BF21, 255, 0, 0x0537FC, 0 },  // BoS201 255 <- BoS201B 0
		{ 0, 0x02BF21, 255, 0, 0x0537FF, 1 },  // BoS201 255 <- BoS202 1
		{ 0, 0x02BF21, 255, 0, 0x0537FF, 2 },  // BoS201 255 <- BoS202 2
		{ 0, 0x02BF21, 255, 0, 0x0ADCE5, 0 },  // BoS201 255 <- BoSM04 0
		{ 0, 0x02BF21, 255, 0, 0x0ADCE5, 1 },  // BoS201 255 <- BoSM04 1
		{ 0, 0x02BF21, 255, 0, 0x0ADCE5, 2 },  // BoS201 255 <- BoSM04 2
		{ 0, 0x02BF21, 255, 0, 0x0ADCE5, 3 },  // BoS201 255 <- BoSM04 3
		{ 0, 0x02BF21, 255, 0, 0x0ADCE5, 4 },  // BoS201 255 <- BoSM04 4
		{ 0, 0x02BF21, 255, 0, 0x0B1D79, 1 },  // BoS201 255 <- BoSM01 1
		{ 0, 0x02BF21, 255, 0, 0x0B9F9D, 0 },  // BoS201 255 <- BoS302 0
		{ 0, 0x02BF21, 255, 0, 0x0B9F9D, 1 },  // BoS201 255 <- BoS302 1
		{ 0, 0x02BF21, 255, 0, 0x0B9F9D, 2 },  // BoS201 255 <- BoS302 2
		{ 0, 0x02BF21, 255, 0, 0x0FDC8C, 0 },  // BoS201 255 <- BoS303 0
		{ 0, 0x02BF21, 255, 0, 0x0FDC8C, 1 },  // BoS201 255 <- BoS303 1
		{ 0, 0x02BF21, 255, 0, 0x0FDC8C, 2 },  // BoS201 255 <- BoS303 2
		{ 0, 0x02BF21, 255, 0, 0x0FDC8C, 3 },  // BoS201 255 <- BoS303 3
		{ 0, 0x02BF21, 255, 0, 0x107A1C, 0 },  // BoS201 255 <- BoS302B 0
		{ 0, 0x02BF21, 255, 0, 0x142EDC, 0 },  // BoS201 255 <- BoSM00 0
		{ 0, 0x02BF21, 255, 0, 0x173ED9, 0 },  // BoS201 255 <- BoS304 0
		{ 0, 0x02BF21, 255, 0, 0x173ED9, 1 },  // BoS201 255 <- BoS304 1
		{ 0, 0x02BF21, 255, 0, 0x173ED9, 2 },  // BoS201 255 <- BoS304 2
		{ 0, 0x02BF21, 355, 0, 0x0229EE, 2 },  // BoS201 355 <- MQ302 2
		{ 0, 0x02BF21, 355, 0, 0x043275, 1 },  // BoS201 355 <- RR303 1
		{ 0, 0x02BF21, 355, 0, 0x06D646, 2 },  // BoS201 355 <- DN084 2
		{ 0, 0x02BF21, 355, 0, 0x06D646, 4 },  // BoS201 355 <- DN084 4
		{ 0, 0x02BF21, 355, 0, 0x06D646, 6 },  // BoS201 355 <- DN084 6
		{ 0, 0x02BF21, 355, 0, 0x06D646, 8 },  // BoS201 355 <- DN084 8
		{ 0, 0x02BF21, 355, 0, 0x142FD3, 1 },  // BoS201 355 <- RR304 1
		{ 0, 0x02BF21, 355, 0, 0x142FD3, 20 },  // BoS201 355 <- RR304 20
		{ 0, 0x02BF21, 355, 0, 0x142FD3, 25 },  // BoS201 355 <- RR304 25
		{ 0, 0x02BF21, 355, 0, 0x142FD3, 30 },  // BoS201 355 <- RR304 30
		{ 0, 0x02BF21, 355, 0, 0x174029, 0 },  // BoS201 355 <- Inst307Fight 0
		{ 0, 0x02BF21, 355, 0, 0x174029, 1 },  // BoS201 355 <- Inst307Fight 1
		{ 0, 0x02BF21, 355, 0, 0x174029, 2 },  // BoS201 355 <- Inst307Fight 2
		{ 0, 0x02BF21, 355, 0, 0x174029, 3 },  // BoS201 355 <- Inst307Fight 3
		{ 0, 0x02BF21, 355, 0, 0x174029, 4 },  // BoS201 355 <- Inst307Fight 4
		{ 0, 0x02BF21, 355, 0, 0x174029, 5 },  // BoS201 355 <- Inst307Fight 5
		{ 0, 0x02BF21, 355, 0, 0x174029, 6 },  // BoS201 355 <- Inst307Fight 6
		{ 0, 0x02BF21, 355, 0, 0x174029, 7 },  // BoS201 355 <- Inst307Fight 7
		{ 0, 0x02BF21, 355, 0, 0x174029, 8 },  // BoS201 355 <- Inst307Fight 8
		{ 0, 0x02C8CB, 0, 0, 0x043275, 1 },  // RR302 0 <- RR303 1
		{ 0, 0x02C8CB, 0, 0, 0x043275, 2 },  // RR302 0 <- RR303 2
		{ 0, 0x02C8CB, 0, 0, 0x0DFB3C, 0 },  // RR302 0 <- MinDestBoS 0
		{ 0, 0x02C8CB, 0, 0, 0x142FD3, 1 },  // RR302 0 <- RR304 1
		{ 0, 0x02C8CB, 0, 0, 0x142FD3, 20 },  // RR302 0 <- RR304 20
		{ 0, 0x02C8CB, 0, 0, 0x142FD3, 25 },  // RR302 0 <- RR304 25
		{ 0, 0x02C8CB, 0, 0, 0x142FD3, 27 },  // RR302 0 <- RR304 27
		{ 0, 0x02C8CB, 0, 0, 0x142FD3, 30 },  // RR302 0 <- RR304 30
		{ 0, 0x02C8CB, 100, 0, 0x142FD3, 20 },  // RR302 100 <- RR304 20
		{ 0, 0x02C8CB, 100, 0, 0x142FD3, 25 },  // RR302 100 <- RR304 25
		{ 0, 0x02C8CB, 200, 0, 0x142FD3, 20 },  // RR302 200 <- RR304 20
		{ 0, 0x02C8CB, 200, 0, 0x142FD3, 25 },  // RR302 200 <- RR304 25
		{ 0, 0x02C8CB, 200, 0, 0x142FD3, 27 },  // RR302 200 <- RR304 27
		{ 0, 0x02C8CB, 200, 0, 0x142FD3, 30 },  // RR302 200 <- RR304 30
		{ 0, 0x02C8CB, 500, 0, 0x142FD3, 25 },  // RR302 500 <- RR304 25
		{ 0, 0x02C8CB, 10100, 0, 0x043275, 1 },  // RR302 10100 <- RR303 1
		{ 0, 0x02C8CB, 10100, 0, 0x142FD3, 1 },  // RR302 10100 <- RR304 1
		{ 0, 0x02C8CB, 10100, 0, 0x142FD3, 20 },  // RR302 10100 <- RR304 20
		{ 0, 0x02C8CB, 10100, 0, 0x142FD3, 25 },  // RR302 10100 <- RR304 25
		{ 0, 0x02C8CB, 10100, 0, 0x142FD3, 30 },  // RR302 10100 <- RR304 30
		{ 0, 0x02C8CB, 10200, 0, 0x142FD3, 20 },  // RR302 10200 <- RR304 20
		{ 0, 0x02C8CB, 10200, 0, 0x142FD3, 25 },  // RR302 10200 <- RR304 25
		{ 0, 0x02C8CB, 10300, 0, 0x142FD3, 20 },  // RR302 10300 <- RR304 20
		{ 0, 0x02C8CB, 10300, 0, 0x142FD3, 25 },  // RR302 10300 <- RR304 25
		{ 0, 0x02C8CB, 10400, 0, 0x142FD3, 20 },  // RR302 10400 <- RR304 20
		{ 0, 0x02C8CB, 10400, 0, 0x142FD3, 25 },  // RR302 10400 <- RR304 25
		{ 0, 0x02C8CB, 10500, 0, 0x142FD3, 20 },  // RR302 10500 <- RR304 20
		{ 0, 0x02C8CB, 10500, 0, 0x142FD3, 25 },  // RR302 10500 <- RR304 25
		{ 0, 0x02C8CB, 10600, 0, 0x142FD3, 20 },  // RR302 10600 <- RR304 20
		{ 0, 0x02C8CB, 10600, 0, 0x142FD3, 25 },  // RR302 10600 <- RR304 25
		{ 0, 0x02C8CB, 10700, 0, 0x142FD3, 20 },  // RR302 10700 <- RR304 20
		{ 0, 0x02C8CB, 10700, 0, 0x142FD3, 25 },  // RR302 10700 <- RR304 25
		{ 0, 0x02C8CB, 10800, 0, 0x142FD3, 20 },  // RR302 10800 <- RR304 20
		{ 0, 0x02C8CB, 10800, 0, 0x142FD3, 25 },  // RR302 10800 <- RR304 25
		{ 0, 0x02C8CB, 10800, 0, 0x142FD3, 27 },  // RR302 10800 <- RR304 27
		{ 0, 0x02C8CB, 10800, 0, 0x142FD3, 30 },  // RR302 10800 <- RR304 30
		{ 0, 0x02C8CB, 10900, 0, 0x142FD3, 25 },  // RR302 10900 <- RR304 25
		{ 0, 0x02C8CB, 20000, 0, 0x0DFB3C, 0 },  // RR302 20000 <- MinDestBoS 0
		{ 0, 0x03A457, 0, 0, 0x0229EE, 2 },  // Min02 0 <- MQ302 2
		{ 0, 0x03A457, 0, 0, 0x0DDFDB, 0 },  // Min02 0 <- Min301 0
		{ 0, 0x03A457, 0, 0, 0x0DDFDB, 1 },  // Min02 0 <- Min301 1
		{ 0, 0x03A457, 0, 0, 0x0DFB3C, 0 },  // Min02 0 <- MinDestBoS 0
		{ 0, 0x03A457, 10, 0, 0x0229EE, 2 },  // Min02 10 <- MQ302 2
		{ 0, 0x03A457, 10, 0, 0x0DDFDB, 0 },  // Min02 10 <- Min301 0
		{ 0, 0x03A457, 10, 0, 0x0DDFDB, 1 },  // Min02 10 <- Min301 1
		{ 0, 0x03A457, 10, 0, 0x0DFB3C, 0 },  // Min02 10 <- MinDestBoS 0
		{ 0, 0x03A457, 20, 0, 0x0229EE, 2 },  // Min02 20 <- MQ302 2
		{ 0, 0x03A457, 20, 0, 0x0DDFDB, 0 },  // Min02 20 <- Min301 0
		{ 0, 0x03A457, 20, 0, 0x0DDFDB, 1 },  // Min02 20 <- Min301 1
		{ 0, 0x03A457, 20, 0, 0x0DFB3C, 0 },  // Min02 20 <- MinDestBoS 0
		{ 0, 0x03A457, 50, 0, 0x0229EE, 2 },  // Min02 50 <- MQ302 2
		{ 0, 0x03A457, 50, 0, 0x0DDFDB, 0 },  // Min02 50 <- Min301 0
		{ 0, 0x03A457, 50, 0, 0x0DDFDB, 1 },  // Min02 50 <- Min301 1
		{ 0, 0x03A457, 50, 0, 0x0DFB3C, 0 },  // Min02 50 <- MinDestBoS 0
		{ 0, 0x03A457, 500, 0, 0x0229EE, 2 },  // Min02 500 <- MQ302 2
		{ 0, 0x03A457, 500, 0, 0x0DDFDB, 0 },  // Min02 500 <- Min301 0
		{ 0, 0x03A457, 500, 0, 0x0DDFDB, 1 },  // Min02 500 <- Min301 1
		{ 0, 0x03A457, 500, 0, 0x0DFB3C, 0 },  // Min02 500 <- MinDestBoS 0
		{ 0, 0x03A457, 520, 0, 0x0229EE, 2 },  // Min02 520 <- MQ302 2
		{ 0, 0x03A457, 520, 0, 0x0DDFDB, 0 },  // Min02 520 <- Min301 0
		{ 0, 0x03A457, 520, 0, 0x0DDFDB, 1 },  // Min02 520 <- Min301 1
		{ 0, 0x03A457, 520, 0, 0x0DFB3C, 0 },  // Min02 520 <- MinDestBoS 0
		{ 0, 0x03A457, 570, 0, 0x0229EE, 2 },  // Min02 570 <- MQ302 2
		{ 0, 0x03A457, 570, 0, 0x0DDFDB, 0 },  // Min02 570 <- Min301 0
		{ 0, 0x03A457, 570, 0, 0x0DDFDB, 1 },  // Min02 570 <- Min301 1
		{ 0, 0x03A457, 570, 0, 0x0DFB3C, 0 },  // Min02 570 <- MinDestBoS 0
		{ 0, 0x03A457, 600, 0, 0x0229EE, 2 },  // Min02 600 <- MQ302 2
		{ 0, 0x03A457, 600, 0, 0x0DDFDB, 0 },  // Min02 600 <- Min301 0
		{ 0, 0x03A457, 600, 0, 0x0DDFDB, 1 },  // Min02 600 <- Min301 1
		{ 0, 0x03A457, 600, 0, 0x0DFB3C, 0 },  // Min02 600 <- MinDestBoS 0
		{ 0, 0x03A457, 1000, 0, 0x0229EE, 2 },  // Min02 1000 <- MQ302 2
		{ 0, 0x03A457, 1000, 0, 0x0DDFDB, 0 },  // Min02 1000 <- Min301 0
		{ 0, 0x03A457, 1000, 0, 0x0DDFDB, 1 },  // Min02 1000 <- Min301 1
		{ 0, 0x03A457, 1000, 0, 0x0DFB3C, 0 },  // Min02 1000 <- MinDestBoS 0
		{ 0, 0x0423D5, 0, 0, 0x0537FF, 1 },  // DN046 0 <- BoS202 1
		{ 0, 0x0423D5, 0, 0, 0x0537FF, 2 },  // DN046 0 <- BoS202 2
		{ 0, 0x0423D5, 50, 0, 0x0537FF, 1 },  // DN046 50 <- BoS202 1
		{ 0, 0x0423D5, 50, 0, 0x0537FF, 2 },  // DN046 50 <- BoS202 2
		{ 0, 0x043275, 0, 0, 0x043275, 1 },  // RR303 0 <- RR303 1
		{ 0, 0x043275, 0, 0, 0x043275, 2 },  // RR303 0 <- RR303 2
		{ 0, 0x043275, 0, 0, 0x043275, 3 },  // RR303 0 <- RR303 3
		{ 0, 0x043275, 0, 0, 0x043275, 4 },  // RR303 0 <- RR303 4
		{ 0, 0x043275, 0, 0, 0x0DFB3C, 0 },  // RR303 0 <- MinDestBoS 0
		{ 0, 0x043275, 0, 0, 0x142FD3, 1 },  // RR303 0 <- RR304 1
		{ 0, 0x043275, 0, 0, 0x142FD3, 20 },  // RR303 0 <- RR304 20
		{ 0, 0x043275, 0, 0, 0x142FD3, 25 },  // RR303 0 <- RR304 25
		{ 0, 0x043275, 0, 0, 0x142FD3, 27 },  // RR303 0 <- RR304 27
		{ 0, 0x043275, 0, 0, 0x142FD3, 30 },  // RR303 0 <- RR304 30
		{ 0, 0x043275, 50, 0, 0x043275, 1 },  // RR303 50 <- RR303 1
		{ 0, 0x043275, 50, 0, 0x142FD3, 1 },  // RR303 50 <- RR304 1
		{ 0, 0x043275, 50, 0, 0x142FD3, 20 },  // RR303 50 <- RR304 20
		{ 0, 0x043275, 50, 0, 0x142FD3, 25 },  // RR303 50 <- RR304 25
		{ 0, 0x043275, 50, 0, 0x142FD3, 30 },  // RR303 50 <- RR304 30
		{ 0, 0x043275, 100, 0, 0x142FD3, 20 },  // RR303 100 <- RR304 20
		{ 0, 0x043275, 100, 0, 0x142FD3, 25 },  // RR303 100 <- RR304 25
		{ 0, 0x043275, 400, 0, 0x142FD3, 25 },  // RR303 400 <- RR304 25
		{ 0, 0x043275, 725, 0, 0x142FD3, 30 },  // RR303 725 <- RR304 30
		{ 0, 0x043275, 750, 0, 0x142FD3, 27 },  // RR303 750 <- RR304 27
		{ 0, 0x043275, 750, 0, 0x142FD3, 30 },  // RR303 750 <- RR304 30
		{ 0, 0x043275, 800, 0, 0x142FD3, 30 },  // RR303 800 <- RR304 30
		{ 0, 0x043275, 803, 0, 0x142FD3, 30 },  // RR303 803 <- RR304 30
		{ 0, 0x043275, 900, 0, 0x142FD3, 30 },  // RR303 900 <- RR304 30
		{ 0, 0x043275, 901, 0, 0x142FD3, 30 },  // RR303 901 <- RR304 30
		{ 0, 0x043275, 903, 0, 0x142FD3, 30 },  // RR303 903 <- RR304 30
		{ 0, 0x043275, 1100, 0, 0x043275, 2 },  // RR303 1100 <- RR303 2
		{ 0, 0x043275, 1400, 0, 0x0DFB3C, 0 },  // RR303 1400 <- MinDestBoS 0
		{ 0, 0x043275, 1500, 0, 0x0DFB3C, 0 },  // RR303 1500 <- MinDestBoS 0
		{ 0, 0x043275, 10100, 0, 0x043275, 1 },  // RR303 10100 <- RR303 1
		{ 0, 0x043275, 10100, 0, 0x142FD3, 1 },  // RR303 10100 <- RR304 1
		{ 0, 0x043275, 10100, 0, 0x142FD3, 20 },  // RR303 10100 <- RR304 20
		{ 0, 0x043275, 10100, 0, 0x142FD3, 25 },  // RR303 10100 <- RR304 25
		{ 0, 0x043275, 10100, 0, 0x142FD3, 30 },  // RR303 10100 <- RR304 30
		{ 0, 0x043275, 10200, 0, 0x142FD3, 20 },  // RR303 10200 <- RR304 20
		{ 0, 0x043275, 10200, 0, 0x142FD3, 25 },  // RR303 10200 <- RR304 25
		{ 0, 0x043275, 10300, 0, 0x142FD3, 20 },  // RR303 10300 <- RR304 20
		{ 0, 0x043275, 10300, 0, 0x142FD3, 25 },  // RR303 10300 <- RR304 25
		{ 0, 0x043275, 10400, 0, 0x142FD3, 20 },  // RR303 10400 <- RR304 20
		{ 0, 0x043275, 10400, 0, 0x142FD3, 25 },  // RR303 10400 <- RR304 25
		{ 0, 0x043275, 10500, 0, 0x142FD3, 20 },  // RR303 10500 <- RR304 20
		{ 0, 0x043275, 10500, 0, 0x142FD3, 25 },  // RR303 10500 <- RR304 25
		{ 0, 0x043275, 10600, 0, 0x142FD3, 20 },  // RR303 10600 <- RR304 20
		{ 0, 0x043275, 10600, 0, 0x142FD3, 25 },  // RR303 10600 <- RR304 25
		{ 0, 0x043275, 11100, 0, 0x142FD3, 27 },  // RR303 11100 <- RR304 27
		{ 0, 0x043275, 11200, 0, 0x142FD3, 30 },  // RR303 11200 <- RR304 30
		{ 0, 0x043275, 20000, 0, 0x0DFB3C, 0 },  // RR303 20000 <- MinDestBoS 0
		{ 0, 0x04402C, 10, 0, 0x043275, 1 },  // BoSM02 10 <- RR303 1
		{ 0, 0x04402C, 10, 0, 0x04402C, 0 },  // BoSM02 10 <- BoSM02 0
		{ 0, 0x04402C, 10, 0, 0x04402C, 1 },  // BoSM02 10 <- BoSM02 1
		{ 0, 0x04402C, 10, 0, 0x04402C, 2 },  // BoSM02 10 <- BoSM02 2
		{ 0, 0x04402C, 10, 0, 0x04402C, 3 },  // BoSM02 10 <- BoSM02 3
		{ 0, 0x04402C, 10, 0, 0x04402C, 4 },  // BoSM02 10 <- BoSM02 4
		{ 0, 0x04402C, 10, 0, 0x04402C, 5 },  // BoSM02 10 <- BoSM02 5
		{ 0, 0x04402C, 10, 0, 0x04402C, 6 },  // BoSM02 10 <- BoSM02 6
		{ 0, 0x04402C, 10, 0, 0x04402C, 7 },  // BoSM02 10 <- BoSM02 7
		{ 0, 0x04402C, 10, 0, 0x04402C, 8 },  // BoSM02 10 <- BoSM02 8
		{ 0, 0x04402C, 10, 0, 0x04402C, 9 },  // BoSM02 10 <- BoSM02 9
		{ 0, 0x04402C, 10, 0, 0x06D646, 2 },  // BoSM02 10 <- DN084 2
		{ 0, 0x04402C, 10, 0, 0x06D646, 4 },  // BoSM02 10 <- DN084 4
		{ 0, 0x04402C, 10, 0, 0x06D646, 6 },  // BoSM02 10 <- DN084 6
		{ 0, 0x04402C, 10, 0, 0x06D646, 8 },  // BoSM02 10 <- DN084 8
		{ 0, 0x04402C, 10, 0, 0x0ADCE5, 0 },  // BoSM02 10 <- BoSM04 0
		{ 0, 0x04402C, 10, 0, 0x0ADCE5, 1 },  // BoSM02 10 <- BoSM04 1
		{ 0, 0x04402C, 10, 0, 0x0ADCE5, 2 },  // BoSM02 10 <- BoSM04 2
		{ 0, 0x04402C, 10, 0, 0x0ADCE5, 3 },  // BoSM02 10 <- BoSM04 3
		{ 0, 0x04402C, 10, 0, 0x0ADCE5, 4 },  // BoSM02 10 <- BoSM04 4
		{ 0, 0x04402C, 10, 0, 0x142FD3, 1 },  // BoSM02 10 <- RR304 1
		{ 0, 0x04402C, 10, 0, 0x142FD3, 20 },  // BoSM02 10 <- RR304 20
		{ 0, 0x04402C, 10, 0, 0x142FD3, 25 },  // BoSM02 10 <- RR304 25
		{ 0, 0x04402C, 10, 0, 0x142FD3, 30 },  // BoSM02 10 <- RR304 30
		{ 0, 0x04402C, 10, 0, 0x174029, 0 },  // BoSM02 10 <- Inst307Fight 0
		{ 0, 0x04402C, 10, 0, 0x174029, 1 },  // BoSM02 10 <- Inst307Fight 1
		{ 0, 0x04402C, 10, 0, 0x174029, 2 },  // BoSM02 10 <- Inst307Fight 2
		{ 0, 0x04402C, 10, 0, 0x174029, 3 },  // BoSM02 10 <- Inst307Fight 3
		{ 0, 0x04402C, 10, 0, 0x174029, 4 },  // BoSM02 10 <- Inst307Fight 4
		{ 0, 0x04402C, 10, 0, 0x174029, 5 },  // BoSM02 10 <- Inst307Fight 5
		{ 0, 0x04402C, 10, 0, 0x174029, 6 },  // BoSM02 10 <- Inst307Fight 6
		{ 0, 0x04402C, 10, 0, 0x174029, 7 },  // BoSM02 10 <- Inst307Fight 7
		{ 0, 0x04402C, 10, 0, 0x174029, 8 },  // BoSM02 10 <- Inst307Fight 8
		{ 0, 0x04402C, 11, 0, 0x043275, 1 },  // BoSM02 11 <- RR303 1
		{ 0, 0x04402C, 11, 0, 0x06D646, 2 },  // BoSM02 11 <- DN084 2
		{ 0, 0x04402C, 11, 0, 0x06D646, 4 },  // BoSM02 11 <- DN084 4
		{ 0, 0x04402C, 11, 0, 0x06D646, 6 },  // BoSM02 11 <- DN084 6
		{ 0, 0x04402C, 11, 0, 0x06D646, 8 },  // BoSM02 11 <- DN084 8
		{ 0, 0x04402C, 11, 0, 0x142FD3, 1 },  // BoSM02 11 <- RR304 1
		{ 0, 0x04402C, 11, 0, 0x142FD3, 20 },  // BoSM02 11 <- RR304 20
		{ 0, 0x04402C, 11, 0, 0x142FD3, 25 },  // BoSM02 11 <- RR304 25
		{ 0, 0x04402C, 11, 0, 0x142FD3, 30 },  // BoSM02 11 <- RR304 30
		{ 0, 0x04402C, 11, 0, 0x174029, 0 },  // BoSM02 11 <- Inst307Fight 0
		{ 0, 0x04402C, 11, 0, 0x174029, 1 },  // BoSM02 11 <- Inst307Fight 1
		{ 0, 0x04402C, 11, 0, 0x174029, 2 },  // BoSM02 11 <- Inst307Fight 2
		{ 0, 0x04402C, 11, 0, 0x174029, 3 },  // BoSM02 11 <- Inst307Fight 3
		{ 0, 0x04402C, 11, 0, 0x174029, 4 },  // BoSM02 11 <- Inst307Fight 4
		{ 0, 0x04402C, 11, 0, 0x174029, 5 },  // BoSM02 11 <- Inst307Fight 5
		{ 0, 0x04402C, 11, 0, 0x174029, 6 },  // BoSM02 11 <- Inst307Fight 6
		{ 0, 0x04402C, 11, 0, 0x174029, 7 },  // BoSM02 11 <- Inst307Fight 7
		{ 0, 0x04402C, 11, 0, 0x174029, 8 },  // BoSM02 11 <- Inst307Fight 8
		{ 0, 0x04402C, 12, 0, 0x0ADCE5, 0 },  // BoSM02 12 <- BoSM04 0
		{ 0, 0x04402C, 12, 0, 0x0ADCE5, 1 },  // BoSM02 12 <- BoSM04 1
		{ 0, 0x04402C, 12, 0, 0x0ADCE5, 2 },  // BoSM02 12 <- BoSM04 2
		{ 0, 0x04402C, 12, 0, 0x0ADCE5, 3 },  // BoSM02 12 <- BoSM04 3
		{ 0, 0x04402C, 12, 0, 0x0ADCE5, 4 },  // BoSM02 12 <- BoSM04 4
		{ 0, 0x04402C, 30, 0, 0x04402C, 2 },  // BoSM02 30 <- BoSM02 2
		{ 0, 0x04402C, 30, 0, 0x04402C, 3 },  // BoSM02 30 <- BoSM02 3
		{ 0, 0x04402C, 30, 0, 0x04402C, 4 },  // BoSM02 30 <- BoSM02 4
		{ 0, 0x04402C, 30, 0, 0x04402C, 5 },  // BoSM02 30 <- BoSM02 5
		{ 0, 0x04402C, 30, 0, 0x04402C, 6 },  // BoSM02 30 <- BoSM02 6
		{ 0, 0x04402C, 30, 0, 0x04402C, 7 },  // BoSM02 30 <- BoSM02 7
		{ 0, 0x04402C, 30, 0, 0x04402C, 8 },  // BoSM02 30 <- BoSM02 8
		{ 0, 0x04402C, 30, 0, 0x04402C, 9 },  // BoSM02 30 <- BoSM02 9
		{ 0, 0x04402C, 30, 0, 0x0ADCE5, 0 },  // BoSM02 30 <- BoSM04 0
		{ 0, 0x04402C, 30, 0, 0x0ADCE5, 1 },  // BoSM02 30 <- BoSM04 1
		{ 0, 0x04402C, 30, 0, 0x0ADCE5, 2 },  // BoSM02 30 <- BoSM04 2
		{ 0, 0x04402C, 30, 0, 0x0ADCE5, 3 },  // BoSM02 30 <- BoSM04 3
		{ 0, 0x04402C, 30, 0, 0x0ADCE5, 4 },  // BoSM02 30 <- BoSM04 4
		{ 0, 0x04402C, 50, 0, 0x04402C, 3 },  // BoSM02 50 <- BoSM02 3
		{ 0, 0x04402C, 50, 0, 0x04402C, 4 },  // BoSM02 50 <- BoSM02 4
		{ 0, 0x04402C, 50, 0, 0x04402C, 5 },  // BoSM02 50 <- BoSM02 5
		{ 0, 0x04402C, 50, 0, 0x04402C, 6 },  // BoSM02 50 <- BoSM02 6
		{ 0, 0x04402C, 50, 0, 0x04402C, 7 },  // BoSM02 50 <- BoSM02 7
		{ 0, 0x04402C, 50, 0, 0x04402C, 8 },  // BoSM02 50 <- BoSM02 8
		{ 0, 0x04402C, 50, 0, 0x04402C, 9 },  // BoSM02 50 <- BoSM02 9
		{ 0, 0x04402C, 59, 0, 0x04402C, 4 },  // BoSM02 59 <- BoSM02 4
		{ 0, 0x04402C, 59, 0, 0x04402C, 5 },  // BoSM02 59 <- BoSM02 5
		{ 0, 0x04402C, 59, 0, 0x04402C, 6 },  // BoSM02 59 <- BoSM02 6
		{ 0, 0x04402C, 59, 0, 0x04402C, 7 },  // BoSM02 59 <- BoSM02 7
		{ 0, 0x04402C, 59, 0, 0x04402C, 8 },  // BoSM02 59 <- BoSM02 8
		{ 0, 0x04402C, 59, 0, 0x04402C, 9 },  // BoSM02 59 <- BoSM02 9
		{ 0, 0x04402C, 69, 0, 0x04402C, 4 },  // BoSM02 69 <- BoSM02 4
		{ 0, 0x04402C, 69, 0, 0x04402C, 5 },  // BoSM02 69 <- BoSM02 5
		{ 0, 0x04402C, 69, 0, 0x04402C, 6 },  // BoSM02 69 <- BoSM02 6
		{ 0, 0x04402C, 69, 0, 0x04402C, 7 },  // BoSM02 69 <- BoSM02 7
		{ 0, 0x04402C, 69, 0, 0x04402C, 8 },  // BoSM02 69 <- BoSM02 8
		{ 0, 0x04402C, 69, 0, 0x04402C, 9 },  // BoSM02 69 <- BoSM02 9
		{ 0, 0x04402C, 70, 0, 0x04402C, 4 },  // BoSM02 70 <- BoSM02 4
		{ 0, 0x04402C, 70, 0, 0x04402C, 5 },  // BoSM02 70 <- BoSM02 5
		{ 0, 0x04402C, 70, 0, 0x04402C, 6 },  // BoSM02 70 <- BoSM02 6
		{ 0, 0x04402C, 70, 0, 0x04402C, 7 },  // BoSM02 70 <- BoSM02 7
		{ 0, 0x04402C, 70, 0, 0x04402C, 8 },  // BoSM02 70 <- BoSM02 8
		{ 0, 0x04402C, 70, 0, 0x04402C, 9 },  // BoSM02 70 <- BoSM02 9
		{ 0, 0x04402C, 75, 0, 0x04402C, 4 },  // BoSM02 75 <- BoSM02 4
		{ 0, 0x04402C, 75, 0, 0x04402C, 5 },  // BoSM02 75 <- BoSM02 5
		{ 0, 0x04402C, 75, 0, 0x04402C, 6 },  // BoSM02 75 <- BoSM02 6
		{ 0, 0x04402C, 75, 0, 0x04402C, 7 },  // BoSM02 75 <- BoSM02 7
		{ 0, 0x04402C, 75, 0, 0x04402C, 8 },  // BoSM02 75 <- BoSM02 8
		{ 0, 0x04402C, 75, 0, 0x04402C, 9 },  // BoSM02 75 <- BoSM02 9
		{ 0, 0x04402C, 90, 0, 0x04402C, 5 },  // BoSM02 90 <- BoSM02 5
		{ 0, 0x04402C, 90, 0, 0x04402C, 6 },  // BoSM02 90 <- BoSM02 6
		{ 0, 0x04402C, 90, 0, 0x04402C, 7 },  // BoSM02 90 <- BoSM02 7
		{ 0, 0x04402C, 90, 0, 0x04402C, 8 },  // BoSM02 90 <- BoSM02 8
		{ 0, 0x04402C, 90, 0, 0x04402C, 9 },  // BoSM02 90 <- BoSM02 9
		{ 0, 0x04402C, 150, 0, 0x04402C, 6 },  // BoSM02 150 <- BoSM02 6
		{ 0, 0x04402C, 150, 0, 0x04402C, 7 },  // BoSM02 150 <- BoSM02 7
		{ 0, 0x04402C, 150, 0, 0x04402C, 8 },  // BoSM02 150 <- BoSM02 8
		{ 0, 0x04402C, 150, 0, 0x04402C, 9 },  // BoSM02 150 <- BoSM02 9
		{ 0, 0x04402C, 155, 0, 0x04402C, 7 },  // BoSM02 155 <- BoSM02 7
		{ 0, 0x04402C, 155, 0, 0x04402C, 8 },  // BoSM02 155 <- BoSM02 8
		{ 0, 0x04402C, 155, 0, 0x04402C, 9 },  // BoSM02 155 <- BoSM02 9
		{ 0, 0x04402C, 159, 0, 0x04402C, 7 },  // BoSM02 159 <- BoSM02 7
		{ 0, 0x04402C, 159, 0, 0x04402C, 8 },  // BoSM02 159 <- BoSM02 8
		{ 0, 0x04402C, 159, 0, 0x04402C, 9 },  // BoSM02 159 <- BoSM02 9
		{ 0, 0x04402C, 160, 0, 0x04402C, 7 },  // BoSM02 160 <- BoSM02 7
		{ 0, 0x04402C, 160, 0, 0x04402C, 8 },  // BoSM02 160 <- BoSM02 8
		{ 0, 0x04402C, 160, 0, 0x04402C, 9 },  // BoSM02 160 <- BoSM02 9
		{ 0, 0x04402C, 199, 0, 0x04402C, 7 },  // BoSM02 199 <- BoSM02 7
		{ 0, 0x04402C, 199, 0, 0x04402C, 8 },  // BoSM02 199 <- BoSM02 8
		{ 0, 0x04402C, 199, 0, 0x04402C, 9 },  // BoSM02 199 <- BoSM02 9
		{ 0, 0x04402C, 200, 0, 0x04402C, 8 },  // BoSM02 200 <- BoSM02 8
		{ 0, 0x04402C, 200, 0, 0x04402C, 9 },  // BoSM02 200 <- BoSM02 9
		{ 0, 0x04402C, 210, 0, 0x04402C, 8 },  // BoSM02 210 <- BoSM02 8
		{ 0, 0x04402C, 210, 0, 0x04402C, 9 },  // BoSM02 210 <- BoSM02 9
		{ 0, 0x04402C, 220, 0, 0x04402C, 8 },  // BoSM02 220 <- BoSM02 8
		{ 0, 0x04402C, 220, 0, 0x04402C, 9 },  // BoSM02 220 <- BoSM02 9
		{ 0, 0x04402C, 350, 0, 0x04402C, 9 },  // BoSM02 350 <- BoSM02 9
		{ 0, 0x04402C, 351, 0, 0x04402C, 9 },  // BoSM02 351 <- BoSM02 9
		{ 0, 0x04402C, 430, 0, 0x0ADCE5, 0 },  // BoSM02 430 <- BoSM04 0
		{ 0, 0x04402C, 430, 0, 0x0ADCE5, 1 },  // BoSM02 430 <- BoSM04 1
		{ 0, 0x04402C, 430, 0, 0x0ADCE5, 2 },  // BoSM02 430 <- BoSM04 2
		{ 0, 0x04402C, 430, 0, 0x0ADCE5, 3 },  // BoSM02 430 <- BoSM04 3
		{ 0, 0x04402C, 430, 0, 0x0ADCE5, 4 },  // BoSM02 430 <- BoSM04 4
		{ 0, 0x04402C, 499, 0, 0x043275, 1 },  // BoSM02 499 <- RR303 1
		{ 0, 0x04402C, 499, 0, 0x06D646, 2 },  // BoSM02 499 <- DN084 2
		{ 0, 0x04402C, 499, 0, 0x06D646, 4 },  // BoSM02 499 <- DN084 4
		{ 0, 0x04402C, 499, 0, 0x06D646, 6 },  // BoSM02 499 <- DN084 6
		{ 0, 0x04402C, 499, 0, 0x06D646, 8 },  // BoSM02 499 <- DN084 8
		{ 0, 0x04402C, 499, 0, 0x142FD3, 1 },  // BoSM02 499 <- RR304 1
		{ 0, 0x04402C, 499, 0, 0x142FD3, 20 },  // BoSM02 499 <- RR304 20
		{ 0, 0x04402C, 499, 0, 0x142FD3, 25 },  // BoSM02 499 <- RR304 25
		{ 0, 0x04402C, 499, 0, 0x142FD3, 30 },  // BoSM02 499 <- RR304 30
		{ 0, 0x04402C, 499, 0, 0x174029, 0 },  // BoSM02 499 <- Inst307Fight 0
		{ 0, 0x04402C, 499, 0, 0x174029, 1 },  // BoSM02 499 <- Inst307Fight 1
		{ 0, 0x04402C, 499, 0, 0x174029, 2 },  // BoSM02 499 <- Inst307Fight 2
		{ 0, 0x04402C, 499, 0, 0x174029, 3 },  // BoSM02 499 <- Inst307Fight 3
		{ 0, 0x04402C, 499, 0, 0x174029, 4 },  // BoSM02 499 <- Inst307Fight 4
		{ 0, 0x04402C, 499, 0, 0x174029, 5 },  // BoSM02 499 <- Inst307Fight 5
		{ 0, 0x04402C, 499, 0, 0x174029, 6 },  // BoSM02 499 <- Inst307Fight 6
		{ 0, 0x04402C, 499, 0, 0x174029, 7 },  // BoSM02 499 <- Inst307Fight 7
		{ 0, 0x04402C, 499, 0, 0x174029, 8 },  // BoSM02 499 <- Inst307Fight 8
		{ 0, 0x04402C, 500, 0, 0x043275, 1 },  // BoSM02 500 <- RR303 1
		{ 0, 0x04402C, 500, 0, 0x06D646, 2 },  // BoSM02 500 <- DN084 2
		{ 0, 0x04402C, 500, 0, 0x06D646, 4 },  // BoSM02 500 <- DN084 4
		{ 0, 0x04402C, 500, 0, 0x06D646, 6 },  // BoSM02 500 <- DN084 6
		{ 0, 0x04402C, 500, 0, 0x06D646, 8 },  // BoSM02 500 <- DN084 8
		{ 0, 0x04402C, 500, 0, 0x142FD3, 1 },  // BoSM02 500 <- RR304 1
		{ 0, 0x04402C, 500, 0, 0x142FD3, 20 },  // BoSM02 500 <- RR304 20
		{ 0, 0x04402C, 500, 0, 0x142FD3, 25 },  // BoSM02 500 <- RR304 25
		{ 0, 0x04402C, 500, 0, 0x142FD3, 30 },  // BoSM02 500 <- RR304 30
		{ 0, 0x04402C, 500, 0, 0x174029, 0 },  // BoSM02 500 <- Inst307Fight 0
		{ 0, 0x04402C, 500, 0, 0x174029, 1 },  // BoSM02 500 <- Inst307Fight 1
		{ 0, 0x04402C, 500, 0, 0x174029, 2 },  // BoSM02 500 <- Inst307Fight 2
		{ 0, 0x04402C, 500, 0, 0x174029, 3 },  // BoSM02 500 <- Inst307Fight 3
		{ 0, 0x04402C, 500, 0, 0x174029, 4 },  // BoSM02 500 <- Inst307Fight 4
		{ 0, 0x04402C, 500, 0, 0x174029, 5 },  // BoSM02 500 <- Inst307Fight 5
		{ 0, 0x04402C, 500, 0, 0x174029, 6 },  // BoSM02 500 <- Inst307Fight 6
		{ 0, 0x04402C, 500, 0, 0x174029, 7 },  // BoSM02 500 <- Inst307Fight 7
		{ 0, 0x04402C, 500, 0, 0x174029, 8 },  // BoSM02 500 <- Inst307Fight 8
		{ 0, 0x0456E8, 10, 0, 0x0229E6, 0 },  // FFDiamondCity07 10 <- MQ105 0
		{ 0, 0x0456E8, 17, 0, 0x0229E9, 0 },  // FFDiamondCity07 17 <- MQ202 0
		{ 0, 0x0456E8, 17, 0, 0x0229EA, 0 },  // FFDiamondCity07 17 <- MQ203 0
		{ 0, 0x0459D2, 50, 0, 0x0459D2, 6 },  // RR101 50 <- RR101 6
		{ 0, 0x0459D2, 600, 0, 0x043275, 1 },  // RR101 600 <- RR303 1
		{ 0, 0x0459D2, 600, 0, 0x142FD3, 1 },  // RR101 600 <- RR304 1
		{ 0, 0x0459D2, 600, 0, 0x142FD3, 20 },  // RR101 600 <- RR304 20
		{ 0, 0x0459D2, 600, 0, 0x142FD3, 25 },  // RR101 600 <- RR304 25
		{ 0, 0x0459D2, 600, 0, 0x142FD3, 30 },  // RR101 600 <- RR304 30
		{ 0, 0x0459D2, 615, 0, 0x043275, 1 },  // RR101 615 <- RR303 1
		{ 0, 0x0459D2, 615, 0, 0x142FD3, 1 },  // RR101 615 <- RR304 1
		{ 0, 0x0459D2, 615, 0, 0x142FD3, 20 },  // RR101 615 <- RR304 20
		{ 0, 0x0459D2, 615, 0, 0x142FD3, 25 },  // RR101 615 <- RR304 25
		{ 0, 0x0459D2, 615, 0, 0x142FD3, 30 },  // RR101 615 <- RR304 30
		{ 0, 0x0459D2, 1100, 0, 0x043275, 1 },  // RR101 1100 <- RR303 1
		{ 0, 0x0459D2, 1100, 0, 0x07CC61, 10 },  // RR101 1100 <- RR301 10
		{ 0, 0x0459D2, 1100, 0, 0x142FD3, 1 },  // RR101 1100 <- RR304 1
		{ 0, 0x0459D2, 1100, 0, 0x142FD3, 20 },  // RR101 1100 <- RR304 20
		{ 0, 0x0459D2, 1100, 0, 0x142FD3, 25 },  // RR101 1100 <- RR304 25
		{ 0, 0x0459D2, 1100, 0, 0x142FD3, 30 },  // RR101 1100 <- RR304 30
		{ 0, 0x0459D2, 1200, 0, 0x043275, 1 },  // RR101 1200 <- RR303 1
		{ 0, 0x0459D2, 1200, 0, 0x0459D2, 5 },  // RR101 1200 <- RR101 5
		{ 0, 0x0459D2, 1200, 0, 0x07CC61, 10 },  // RR101 1200 <- RR301 10
		{ 0, 0x0459D2, 1200, 0, 0x142FD3, 1 },  // RR101 1200 <- RR304 1
		{ 0, 0x0459D2, 1200, 0, 0x142FD3, 20 },  // RR101 1200 <- RR304 20
		{ 0, 0x0459D2, 1200, 0, 0x142FD3, 25 },  // RR101 1200 <- RR304 25
		{ 0, 0x0459D2, 1200, 0, 0x142FD3, 30 },  // RR101 1200 <- RR304 30
		{ 0, 0x0498B5, 5, 0, 0x0498B5, 0 },  // InstM01_OLD 5 <- InstM01_OLD 0
		{ 0, 0x04AF6C, 10, 0, 0x02BF21, 1 },  // BoS201Radio 10 <- BoS201 1
		{ 0, 0x04AF6C, 10, 0, 0x02BF21, 2 },  // BoS201Radio 10 <- BoS201 2
		{ 0, 0x04AF6C, 10, 0, 0x02BF21, 3 },  // BoS201Radio 10 <- BoS201 3
		{ 0, 0x04AF6C, 10, 0, 0x02BF21, 4 },  // BoS201Radio 10 <- BoS201 4
		{ 0, 0x0537FC, 10, 0, 0x04402C, 0 },  // BoS201B 10 <- BoSM02 0
		{ 0, 0x0537FC, 10, 0, 0x04402C, 1 },  // BoS201B 10 <- BoSM02 1
		{ 0, 0x0537FC, 10, 0, 0x04402C, 2 },  // BoS201B 10 <- BoSM02 2
		{ 0, 0x0537FC, 10, 0, 0x04402C, 3 },  // BoS201B 10 <- BoSM02 3
		{ 0, 0x0537FC, 10, 0, 0x04402C, 4 },  // BoS201B 10 <- BoSM02 4
		{ 0, 0x0537FC, 10, 0, 0x04402C, 5 },  // BoS201B 10 <- BoSM02 5
		{ 0, 0x0537FC, 10, 0, 0x04402C, 6 },  // BoS201B 10 <- BoSM02 6
		{ 0, 0x0537FC, 10, 0, 0x04402C, 7 },  // BoS201B 10 <- BoSM02 7
		{ 0, 0x0537FC, 10, 0, 0x04402C, 8 },  // BoS201B 10 <- BoSM02 8
		{ 0, 0x0537FC, 10, 0, 0x04402C, 9 },  // BoS201B 10 <- BoSM02 9
		{ 0, 0x0537FC, 10, 0, 0x0537FC, 0 },  // BoS201B 10 <- BoS201B 0
		{ 0, 0x0537FC, 10, 0, 0x0537FF, 1 },  // BoS201B 10 <- BoS202 1
		{ 0, 0x0537FC, 10, 0, 0x0537FF, 2 },  // BoS201B 10 <- BoS202 2
		{ 0, 0x0537FC, 10, 0, 0x0ADCE5, 0 },  // BoS201B 10 <- BoSM04 0
		{ 0, 0x0537FC, 10, 0, 0x0ADCE5, 1 },  // BoS201B 10 <- BoSM04 1
		{ 0, 0x0537FC, 10, 0, 0x0ADCE5, 2 },  // BoS201B 10 <- BoSM04 2
		{ 0, 0x0537FC, 10, 0, 0x0ADCE5, 3 },  // BoS201B 10 <- BoSM04 3
		{ 0, 0x0537FC, 10, 0, 0x0ADCE5, 4 },  // BoS201B 10 <- BoSM04 4
		{ 0, 0x0537FC, 10, 0, 0x0B1D79, 1 },  // BoS201B 10 <- BoSM01 1
		{ 0, 0x0537FC, 10, 0, 0x0B9F9D, 0 },  // BoS201B 10 <- BoS302 0
		{ 0, 0x0537FC, 10, 0, 0x0B9F9D, 1 },  // BoS201B 10 <- BoS302 1
		{ 0, 0x0537FC, 10, 0, 0x0B9F9D, 2 },  // BoS201B 10 <- BoS302 2
		{ 0, 0x0537FC, 10, 0, 0x0FDC8C, 0 },  // BoS201B 10 <- BoS303 0
		{ 0, 0x0537FC, 10, 0, 0x0FDC8C, 1 },  // BoS201B 10 <- BoS303 1
		{ 0, 0x0537FC, 10, 0, 0x0FDC8C, 2 },  // BoS201B 10 <- BoS303 2
		{ 0, 0x0537FC, 10, 0, 0x0FDC8C, 3 },  // BoS201B 10 <- BoS303 3
		{ 0, 0x0537FC, 10, 0, 0x107A1C, 0 },  // BoS201B 10 <- BoS302B 0
		{ 0, 0x0537FC, 10, 0, 0x142EDC, 0 },  // BoS201B 10 <- BoSM00 0
		{ 0, 0x0537FC, 10, 0, 0x173ED9, 0 },  // BoS201B 10 <- BoS304 0
		{ 0, 0x0537FC, 10, 0, 0x173ED9, 1 },  // BoS201B 10 <- BoS304 1
		{ 0, 0x0537FC, 10, 0, 0x173ED9, 2 },  // BoS201B 10 <- BoS304 2
		{ 0, 0x0537FC, 255, 0, 0x0537FF, 1 },  // BoS201B 255 <- BoS202 1
		{ 0, 0x0537FC, 255, 0, 0x0537FF, 2 },  // BoS201B 255 <- BoS202 2
		{ 0, 0x0537FC, 255, 0, 0x0B9F9D, 0 },  // BoS201B 255 <- BoS302 0
		{ 0, 0x0537FC, 255, 0, 0x0B9F9D, 1 },  // BoS201B 255 <- BoS302 1
		{ 0, 0x0537FC, 255, 0, 0x0B9F9D, 2 },  // BoS201B 255 <- BoS302 2
		{ 0, 0x0537FC, 255, 0, 0x0FDC8C, 0 },  // BoS201B 255 <- BoS303 0
		{ 0, 0x0537FC, 255, 0, 0x0FDC8C, 1 },  // BoS201B 255 <- BoS303 1
		{ 0, 0x0537FC, 255, 0, 0x0FDC8C, 2 },  // BoS201B 255 <- BoS303 2
		{ 0, 0x0537FC, 255, 0, 0x0FDC8C, 3 },  // BoS201B 255 <- BoS303 3
		{ 0, 0x0537FC, 255, 0, 0x107A1C, 0 },  // BoS201B 255 <- BoS302B 0
		{ 0, 0x0537FC, 255, 0, 0x173ED9, 0 },  // BoS201B 255 <- BoS304 0
		{ 0, 0x0537FC, 255, 0, 0x173ED9, 1 },  // BoS201B 255 <- BoS304 1
		{ 0, 0x0537FC, 255, 0, 0x173ED9, 2 },  // BoS201B 255 <- BoS304 2
		{ 0, 0x0537FC, 355, 0, 0x0229EE, 2 },  // BoS201B 355 <- MQ302 2
		{ 0, 0x0537FC, 355, 0, 0x043275, 1 },  // BoS201B 355 <- RR303 1
		{ 0, 0x0537FC, 355, 0, 0x06D646, 2 },  // BoS201B 355 <- DN084 2
		{ 0, 0x0537FC, 355, 0, 0x06D646, 4 },  // BoS201B 355 <- DN084 4
		{ 0, 0x0537FC, 355, 0, 0x06D646, 6 },  // BoS201B 355 <- DN084 6
		{ 0, 0x0537FC, 355, 0, 0x06D646, 8 },  // BoS201B 355 <- DN084 8
		{ 0, 0x0537FC, 355, 0, 0x142FD3, 1 },  // BoS201B 355 <- RR304 1
		{ 0, 0x0537FC, 355, 0, 0x142FD3, 20 },  // BoS201B 355 <- RR304 20
		{ 0, 0x0537FC, 355, 0, 0x142FD3, 25 },  // BoS201B 355 <- RR304 25
		{ 0, 0x0537FC, 355, 0, 0x142FD3, 30 },  // BoS201B 355 <- RR304 30
		{ 0, 0x0537FC, 355, 0, 0x174029, 0 },  // BoS201B 355 <- Inst307Fight 0
		{ 0, 0x0537FC, 355, 0, 0x174029, 1 },  // BoS201B 355 <- Inst307Fight 1
		{ 0, 0x0537FC, 355, 0, 0x174029, 2 },  // BoS201B 355 <- Inst307Fight 2
		{ 0, 0x0537FC, 355, 0, 0x174029, 3 },  // BoS201B 355 <- Inst307Fight 3
		{ 0, 0x0537FC, 355, 0, 0x174029, 4 },  // BoS201B 355 <- Inst307Fight 4
		{ 0, 0x0537FC, 355, 0, 0x174029, 5 },  // BoS201B 355 <- Inst307Fight 5
		{ 0, 0x0537FC, 355, 0, 0x174029, 6 },  // BoS201B 355 <- Inst307Fight 6
		{ 0, 0x0537FC, 355, 0, 0x174029, 7 },  // BoS201B 355 <- Inst307Fight 7
		{ 0, 0x0537FC, 355, 0, 0x174029, 8 },  // BoS201B 355 <- Inst307Fight 8
		{ 0, 0x0537FF, 5, 0, 0x0229EE, 2 },  // BoS202 5 <- MQ302 2
		{ 0, 0x0537FF, 5, 0, 0x043275, 1 },  // BoS202 5 <- RR303 1
		{ 0, 0x0537FF, 5, 0, 0x04402C, 0 },  // BoS202 5 <- BoSM02 0
		{ 0, 0x0537FF, 5, 0, 0x04402C, 1 },  // BoS202 5 <- BoSM02 1
		{ 0, 0x0537FF, 5, 0, 0x04402C, 2 },  // BoS202 5 <- BoSM02 2
		{ 0, 0x0537FF, 5, 0, 0x04402C, 3 },  // BoS202 5 <- BoSM02 3
		{ 0, 0x0537FF, 5, 0, 0x04402C, 4 },  // BoS202 5 <- BoSM02 4
		{ 0, 0x0537FF, 5, 0, 0x04402C, 5 },  // BoS202 5 <- BoSM02 5
		{ 0, 0x0537FF, 5, 0, 0x04402C, 6 },  // BoS202 5 <- BoSM02 6
		{ 0, 0x0537FF, 5, 0, 0x04402C, 7 },  // BoS202 5 <- BoSM02 7
		{ 0, 0x0537FF, 5, 0, 0x04402C, 8 },  // BoS202 5 <- BoSM02 8
		{ 0, 0x0537FF, 5, 0, 0x04402C, 9 },  // BoS202 5 <- BoSM02 9
		{ 0, 0x0537FF, 5, 0, 0x0537FF, 1 },  // BoS202 5 <- BoS202 1
		{ 0, 0x0537FF, 5, 0, 0x0537FF, 2 },  // BoS202 5 <- BoS202 2
		{ 0, 0x0537FF, 5, 0, 0x06D646, 2 },  // BoS202 5 <- DN084 2
		{ 0, 0x0537FF, 5, 0, 0x06D646, 4 },  // BoS202 5 <- DN084 4
		{ 0, 0x0537FF, 5, 0, 0x06D646, 6 },  // BoS202 5 <- DN084 6
		{ 0, 0x0537FF, 5, 0, 0x06D646, 8 },  // BoS202 5 <- DN084 8
		{ 0, 0x0537FF, 5, 0, 0x0ADCE5, 0 },  // BoS202 5 <- BoSM04 0
		{ 0, 0x0537FF, 5, 0, 0x0ADCE5, 1 },  // BoS202 5 <- BoSM04 1
		{ 0, 0x0537FF, 5, 0, 0x0ADCE5, 2 },  // BoS202 5 <- BoSM04 2
		{ 0, 0x0537FF, 5, 0, 0x0ADCE5, 3 },  // BoS202 5 <- BoSM04 3
		{ 0, 0x0537FF, 5, 0, 0x0ADCE5, 4 },  // BoS202 5 <- BoSM04 4
		{ 0, 0x0537FF, 5, 0, 0x0B1D79, 1 },  // BoS202 5 <- BoSM01 1
		{ 0, 0x0537FF, 5, 0, 0x0B9F9D, 0 },  // BoS202 5 <- BoS302 0
		{ 0, 0x0537FF, 5, 0, 0x0B9F9D, 1 },  // BoS202 5 <- BoS302 1
		{ 0, 0x0537FF, 5, 0, 0x0B9F9D, 2 },  // BoS202 5 <- BoS302 2
		{ 0, 0x0537FF, 5, 0, 0x0FDC8C, 0 },  // BoS202 5 <- BoS303 0
		{ 0, 0x0537FF, 5, 0, 0x0FDC8C, 1 },  // BoS202 5 <- BoS303 1
		{ 0, 0x0537FF, 5, 0, 0x0FDC8C, 2 },  // BoS202 5 <- BoS303 2
		{ 0, 0x0537FF, 5, 0, 0x0FDC8C, 3 },  // BoS202 5 <- BoS303 3
		{ 0, 0x0537FF, 5, 0, 0x107A1C, 0 },  // BoS202 5 <- BoS302B 0
		{ 0, 0x0537FF, 5, 0, 0x142EDC, 0 },  // BoS202 5 <- BoSM00 0
		{ 0, 0x0537FF, 5, 0, 0x142FD3, 1 },  // BoS202 5 <- RR304 1
		{ 0, 0x0537FF, 5, 0, 0x142FD3, 20 },  // BoS202 5 <- RR304 20
		{ 0, 0x0537FF, 5, 0, 0x142FD3, 25 },  // BoS202 5 <- RR304 25
		{ 0, 0x0537FF, 5, 0, 0x142FD3, 30 },  // BoS202 5 <- RR304 30
		{ 0, 0x0537FF, 5, 0, 0x173ED9, 0 },  // BoS202 5 <- BoS304 0
		{ 0, 0x0537FF, 5, 0, 0x173ED9, 1 },  // BoS202 5 <- BoS304 1
		{ 0, 0x0537FF, 5, 0, 0x173ED9, 2 },  // BoS202 5 <- BoS304 2
		{ 0, 0x0537FF, 5, 0, 0x174029, 0 },  // BoS202 5 <- Inst307Fight 0
		{ 0, 0x0537FF, 5, 0, 0x174029, 1 },  // BoS202 5 <- Inst307Fight 1
		{ 0, 0x0537FF, 5, 0, 0x174029, 2 },  // BoS202 5 <- Inst307Fight 2
		{ 0, 0x0537FF, 5, 0, 0x174029, 3 },  // BoS202 5 <- Inst307Fight 3
		{ 0, 0x0537FF, 5, 0, 0x174029, 4 },  // BoS202 5 <- Inst307Fight 4
		{ 0, 0x0537FF, 5, 0, 0x174029, 5 },  // BoS202 5 <- Inst307Fight 5
		{ 0, 0x0537FF, 5, 0, 0x174029, 6 },  // BoS202 5 <- Inst307Fight 6
		{ 0, 0x0537FF, 5, 0, 0x174029, 7 },  // BoS202 5 <- Inst307Fight 7
		{ 0, 0x0537FF, 5, 0, 0x174029, 8 },  // BoS202 5 <- Inst307Fight 8
		{ 0, 0x0537FF, 10, 0, 0x0537FF, 1 },  // BoS202 10 <- BoS202 1
		{ 0, 0x0537FF, 10, 0, 0x0537FF, 2 },  // BoS202 10 <- BoS202 2
		{ 0, 0x0537FF, 10, 0, 0x0B9F9D, 0 },  // BoS202 10 <- BoS302 0
		{ 0, 0x0537FF, 10, 0, 0x0B9F9D, 1 },  // BoS202 10 <- BoS302 1
		{ 0, 0x0537FF, 10, 0, 0x0B9F9D, 2 },  // BoS202 10 <- BoS302 2
		{ 0, 0x0537FF, 10, 0, 0x0FDC8C, 0 },  // BoS202 10 <- BoS303 0
		{ 0, 0x0537FF, 10, 0, 0x0FDC8C, 1 },  // BoS202 10 <- BoS303 1
		{ 0, 0x0537FF, 10, 0, 0x0FDC8C, 2 },  // BoS202 10 <- BoS303 2
		{ 0, 0x0537FF, 10, 0, 0x0FDC8C, 3 },  // BoS202 10 <- BoS303 3
		{ 0, 0x0537FF, 10, 0, 0x107A1C, 0 },  // BoS202 10 <- BoS302B 0
		{ 0, 0x0537FF, 10, 0, 0x173ED9, 0 },  // BoS202 10 <- BoS304 0
		{ 0, 0x0537FF, 10, 0, 0x173ED9, 1 },  // BoS202 10 <- BoS304 1
		{ 0, 0x0537FF, 10, 0, 0x173ED9, 2 },  // BoS202 10 <- BoS304 2
		{ 0, 0x0537FF, 20, 0, 0x0537FF, 1 },  // BoS202 20 <- BoS202 1
		{ 0, 0x0537FF, 20, 0, 0x0537FF, 2 },  // BoS202 20 <- BoS202 2
		{ 0, 0x0537FF, 30, 0, 0x0537FF, 1 },  // BoS202 30 <- BoS202 1
		{ 0, 0x0537FF, 40, 0, 0x0537FF, 1 },  // BoS202 40 <- BoS202 1
		{ 0, 0x0537FF, 60, 0, 0x0537FF, 1 },  // BoS202 60 <- BoS202 1
		{ 0, 0x0537FF, 70, 0, 0x0537FF, 1 },  // BoS202 70 <- BoS202 1
		{ 0, 0x0537FF, 75, 0, 0x0537FF, 1 },  // BoS202 75 <- BoS202 1
		{ 0, 0x0537FF, 100, 0, 0x0537FF, 1 },  // BoS202 100 <- BoS202 1
		{ 0, 0x0537FF, 255, 0, 0x04402C, 0 },  // BoS202 255 <- BoSM02 0
		{ 0, 0x0537FF, 255, 0, 0x04402C, 1 },  // BoS202 255 <- BoSM02 1
		{ 0, 0x0537FF, 255, 0, 0x04402C, 2 },  // BoS202 255 <- BoSM02 2
		{ 0, 0x0537FF, 255, 0, 0x04402C, 3 },  // BoS202 255 <- BoSM02 3
		{ 0, 0x0537FF, 255, 0, 0x04402C, 4 },  // BoS202 255 <- BoSM02 4
		{ 0, 0x0537FF, 255, 0, 0x04402C, 5 },  // BoS202 255 <- BoSM02 5
		{ 0, 0x0537FF, 255, 0, 0x04402C, 6 },  // BoS202 255 <- BoSM02 6
		{ 0, 0x0537FF, 255, 0, 0x04402C, 7 },  // BoS202 255 <- BoSM02 7
		{ 0, 0x0537FF, 255, 0, 0x04402C, 8 },  // BoS202 255 <- BoSM02 8
		{ 0, 0x0537FF, 255, 0, 0x04402C, 9 },  // BoS202 255 <- BoSM02 9
		{ 0, 0x0537FF, 255, 0, 0x0ADCE5, 0 },  // BoS202 255 <- BoSM04 0
		{ 0, 0x0537FF, 255, 0, 0x0ADCE5, 1 },  // BoS202 255 <- BoSM04 1
		{ 0, 0x0537FF, 255, 0, 0x0ADCE5, 2 },  // BoS202 255 <- BoSM04 2
		{ 0, 0x0537FF, 255, 0, 0x0ADCE5, 3 },  // BoS202 255 <- BoSM04 3
		{ 0, 0x0537FF, 255, 0, 0x0ADCE5, 4 },  // BoS202 255 <- BoSM04 4
		{ 0, 0x0537FF, 255, 0, 0x0B1D79, 1 },  // BoS202 255 <- BoSM01 1
		{ 0, 0x0537FF, 255, 0, 0x0B9F9D, 0 },  // BoS202 255 <- BoS302 0
		{ 0, 0x0537FF, 255, 0, 0x0B9F9D, 1 },  // BoS202 255 <- BoS302 1
		{ 0, 0x0537FF, 255, 0, 0x0B9F9D, 2 },  // BoS202 255 <- BoS302 2
		{ 0, 0x0537FF, 255, 0, 0x0FDC8C, 0 },  // BoS202 255 <- BoS303 0
		{ 0, 0x0537FF, 255, 0, 0x0FDC8C, 1 },  // BoS202 255 <- BoS303 1
		{ 0, 0x0537FF, 255, 0, 0x0FDC8C, 2 },  // BoS202 255 <- BoS303 2
		{ 0, 0x0537FF, 255, 0, 0x0FDC8C, 3 },  // BoS202 255 <- BoS303 3
		{ 0, 0x0537FF, 255, 0, 0x107A1C, 0 },  // BoS202 255 <- BoS302B 0
		{ 0, 0x0537FF, 255, 0, 0x142EDC, 0 },  // BoS202 255 <- BoSM00 0
		{ 0, 0x0537FF, 255, 0, 0x173ED9, 0 },  // BoS202 255 <- BoS304 0
		{ 0, 0x0537FF, 255, 0, 0x173ED9, 1 },  // BoS202 255 <- BoS304 1
		{ 0, 0x0537FF, 255, 0, 0x173ED9, 2 },  // BoS202 255 <- BoS304 2
		{ 0, 0x0537FF, 300, 0, 0x0B9F9D, 0 },  // BoS202 300 <- BoS302 0
		{ 0, 0x0537FF, 300, 0, 0x0B9F9D, 1 },  // BoS202 300 <- BoS302 1
		{ 0, 0x0537FF, 300, 0, 0x0B9F9D, 2 },  // BoS202 300 <- BoS302 2
		{ 0, 0x0537FF, 300, 0, 0x0FDC8C, 0 },  // BoS202 300 <- BoS303 0
		{ 0, 0x0537FF, 300, 0, 0x0FDC8C, 1 },  // BoS202 300 <- BoS303 1
		{ 0, 0x0537FF, 300, 0, 0x0FDC8C, 2 },  // BoS202 300 <- BoS303 2
		{ 0, 0x0537FF, 300, 0, 0x0FDC8C, 3 },  // BoS202 300 <- BoS303 3
		{ 0, 0x0537FF, 300, 0, 0x107A1C, 0 },  // BoS202 300 <- BoS302B 0
		{ 0, 0x0537FF, 300, 0, 0x173ED9, 0 },  // BoS202 300 <- BoS304 0
		{ 0, 0x0537FF, 300, 0, 0x173ED9, 1 },  // BoS202 300 <- BoS304 1
		{ 0, 0x0537FF, 300, 0, 0x173ED9, 2 },  // BoS202 300 <- BoS304 2
		{ 0, 0x0537FF, 355, 0, 0x0229EE, 2 },  // BoS202 355 <- MQ302 2
		{ 0, 0x0537FF, 355, 0, 0x043275, 1 },  // BoS202 355 <- RR303 1
		{ 0, 0x0537FF, 355, 0, 0x06D646, 2 },  // BoS202 355 <- DN084 2
		{ 0, 0x0537FF, 355, 0, 0x06D646, 4 },  // BoS202 355 <- DN084 4
		{ 0, 0x0537FF, 355, 0, 0x06D646, 6 },  // BoS202 355 <- DN084 6
		{ 0, 0x0537FF, 355, 0, 0x06D646, 8 },  // BoS202 355 <- DN084 8
		{ 0, 0x0537FF, 355, 0, 0x142FD3, 1 },  // BoS202 355 <- RR304 1
		{ 0, 0x0537FF, 355, 0, 0x142FD3, 20 },  // BoS202 355 <- RR304 20
		{ 0, 0x0537FF, 355, 0, 0x142FD3, 25 },  // BoS202 355 <- RR304 25
		{ 0, 0x0537FF, 355, 0, 0x142FD3, 30 },  // BoS202 355 <- RR304 30
		{ 0, 0x0537FF, 355, 0, 0x174029, 0 },  // BoS202 355 <- Inst307Fight 0
		{ 0, 0x0537FF, 355, 0, 0x174029, 1 },  // BoS202 355 <- Inst307Fight 1
		{ 0, 0x0537FF, 355, 0, 0x174029, 2 },  // BoS202 355 <- Inst307Fight 2
		{ 0, 0x0537FF, 355, 0, 0x174029, 3 },  // BoS202 355 <- Inst307Fight 3
		{ 0, 0x0537FF, 355, 0, 0x174029, 4 },  // BoS202 355 <- Inst307Fight 4
		{ 0, 0x0537FF, 355, 0, 0x174029, 5 },  // BoS202 355 <- Inst307Fight 5
		{ 0, 0x0537FF, 355, 0, 0x174029, 6 },  // BoS202 355 <- Inst307Fight 6
		{ 0, 0x0537FF, 355, 0, 0x174029, 7 },  // BoS202 355 <- Inst307Fight 7
		{ 0, 0x0537FF, 355, 0, 0x174029, 8 },  // BoS202 355 <- Inst307Fight 8
		{ 0, 0x055BE4, 10, 0, 0x055BE4, 0 },  // MinVsInst 10 <- MinVsInst 0
		{ 0, 0x055BE4, 10, 0, 0x055BE4, 1 },  // MinVsInst 10 <- MinVsInst 1
		{ 0, 0x055BE4, 1500, 0, 0x0229EE, 2 },  // MinVsInst 1500 <- MQ302 2
		{ 0, 0x055BE4, 1500, 0, 0x043275, 1 },  // MinVsInst 1500 <- RR303 1
		{ 0, 0x055BE4, 1500, 0, 0x06D646, 1 },  // MinVsInst 1500 <- DN084 1
		{ 0, 0x055BE4, 1500, 0, 0x06D646, 2 },  // MinVsInst 1500 <- DN084 2
		{ 0, 0x055BE4, 1500, 0, 0x06D646, 3 },  // MinVsInst 1500 <- DN084 3
		{ 0, 0x055BE4, 1500, 0, 0x06D646, 4 },  // MinVsInst 1500 <- DN084 4
		{ 0, 0x055BE4, 1500, 0, 0x06D646, 5 },  // MinVsInst 1500 <- DN084 5
		{ 0, 0x055BE4, 1500, 0, 0x06D646, 6 },  // MinVsInst 1500 <- DN084 6
		{ 0, 0x055BE4, 1500, 0, 0x06D646, 7 },  // MinVsInst 1500 <- DN084 7
		{ 0, 0x055BE4, 1500, 0, 0x06D646, 8 },  // MinVsInst 1500 <- DN084 8
		{ 0, 0x055BE4, 1500, 0, 0x06D646, 9 },  // MinVsInst 1500 <- DN084 9
		{ 0, 0x055BE4, 1500, 0, 0x0DDFDB, 0 },  // MinVsInst 1500 <- Min301 0
		{ 0, 0x055BE4, 1500, 0, 0x0DDFDB, 1 },  // MinVsInst 1500 <- Min301 1
		{ 0, 0x055BE4, 1500, 0, 0x0DFB3C, 0 },  // MinVsInst 1500 <- MinDestBoS 0
		{ 0, 0x055BE4, 1500, 0, 0x0FDC8C, 1 },  // MinVsInst 1500 <- BoS303 1
		{ 0, 0x055BE4, 1500, 0, 0x0FDC8C, 2 },  // MinVsInst 1500 <- BoS303 2
		{ 0, 0x055BE4, 1500, 0, 0x142FD3, 1 },  // MinVsInst 1500 <- RR304 1
		{ 0, 0x055BE4, 1500, 0, 0x142FD3, 20 },  // MinVsInst 1500 <- RR304 20
		{ 0, 0x055BE4, 1500, 0, 0x142FD3, 25 },  // MinVsInst 1500 <- RR304 25
		{ 0, 0x055BE4, 1500, 0, 0x142FD3, 30 },  // MinVsInst 1500 <- RR304 30
		{ 0, 0x055BE4, 1500, 0, 0x173ED9, 0 },  // MinVsInst 1500 <- BoS304 0
		{ 0, 0x055BE4, 1500, 0, 0x173ED9, 1 },  // MinVsInst 1500 <- BoS304 1
		{ 0, 0x055BE4, 1500, 0, 0x173ED9, 2 },  // MinVsInst 1500 <- BoS304 2
		{ 0, 0x055BE4, 1500, 0, 0x174029, 0 },  // MinVsInst 1500 <- Inst307Fight 0
		{ 0, 0x055BE4, 1500, 0, 0x174029, 1 },  // MinVsInst 1500 <- Inst307Fight 1
		{ 0, 0x055BE4, 1500, 0, 0x174029, 2 },  // MinVsInst 1500 <- Inst307Fight 2
		{ 0, 0x055BE4, 1500, 0, 0x174029, 3 },  // MinVsInst 1500 <- Inst307Fight 3
		{ 0, 0x055BE4, 1500, 0, 0x174029, 4 },  // MinVsInst 1500 <- Inst307Fight 4
		{ 0, 0x055BE4, 1500, 0, 0x174029, 5 },  // MinVsInst 1500 <- Inst307Fight 5
		{ 0, 0x055BE4, 1500, 0, 0x174029, 6 },  // MinVsInst 1500 <- Inst307Fight 6
		{ 0, 0x055BE4, 1500, 0, 0x174029, 7 },  // MinVsInst 1500 <- Inst307Fight 7
		{ 0, 0x055BE4, 1500, 0, 0x174029, 8 },  // MinVsInst 1500 <- Inst307Fight 8
		{ 0, 0x05BC93, 700, 0, 0x0229EE, 0 },  // DialogueRailroad 700 <- MQ302 0
		{ 0, 0x05BC93, 700, 0, 0x0229EE, 1 },  // DialogueRailroad 700 <- MQ302 1
		{ 0, 0x05BC93, 700, 0, 0x0229EE, 2 },  // DialogueRailroad 700 <- MQ302 2
		{ 0, 0x05BC93, 700, 0, 0x0229EE, 3 },  // DialogueRailroad 700 <- MQ302 3
		{ 0, 0x05BC93, 700, 0, 0x0B1752, 0 },  // DialogueRailroad 700 <- MQ206 0
		{ 0, 0x05BC93, 700, 0, 0x0DDFDB, 0 },  // DialogueRailroad 700 <- Min301 0
		{ 0, 0x05BC93, 700, 0, 0x0DDFDB, 1 },  // DialogueRailroad 700 <- Min301 1
		{ 0, 0x05BC93, 700, 0, 0x0DFB3C, 0 },  // DialogueRailroad 700 <- MinDestBoS 0
		{ 0, 0x05DDAB, 40, 0, 0x02BF20, 0 },  // BoS100 40 <- BoS200 0
		{ 0, 0x05DDAB, 40, 0, 0x02BF21, 1 },  // BoS100 40 <- BoS201 1
		{ 0, 0x05DDAB, 40, 0, 0x02BF21, 2 },  // BoS100 40 <- BoS201 2
		{ 0, 0x05DDAB, 40, 0, 0x02BF21, 3 },  // BoS100 40 <- BoS201 3
		{ 0, 0x05DDAB, 40, 0, 0x02BF21, 4 },  // BoS100 40 <- BoS201 4
		{ 0, 0x05DDAB, 40, 0, 0x04402C, 0 },  // BoS100 40 <- BoSM02 0
		{ 0, 0x05DDAB, 40, 0, 0x04402C, 1 },  // BoS100 40 <- BoSM02 1
		{ 0, 0x05DDAB, 40, 0, 0x04402C, 2 },  // BoS100 40 <- BoSM02 2
		{ 0, 0x05DDAB, 40, 0, 0x04402C, 3 },  // BoS100 40 <- BoSM02 3
		{ 0, 0x05DDAB, 40, 0, 0x04402C, 4 },  // BoS100 40 <- BoSM02 4
		{ 0, 0x05DDAB, 40, 0, 0x04402C, 5 },  // BoS100 40 <- BoSM02 5
		{ 0, 0x05DDAB, 40, 0, 0x04402C, 6 },  // BoS100 40 <- BoSM02 6
		{ 0, 0x05DDAB, 40, 0, 0x04402C, 7 },  // BoS100 40 <- BoSM02 7
		{ 0, 0x05DDAB, 40, 0, 0x04402C, 8 },  // BoS100 40 <- BoSM02 8
		{ 0, 0x05DDAB, 40, 0, 0x04402C, 9 },  // BoS100 40 <- BoSM02 9
		{ 0, 0x05DDAB, 40, 0, 0x0537FC, 0 },  // BoS100 40 <- BoS201B 0
		{ 0, 0x05DDAB, 40, 0, 0x0537FF, 1 },  // BoS100 40 <- BoS202 1
		{ 0, 0x05DDAB, 40, 0, 0x0537FF, 2 },  // BoS100 40 <- BoS202 2
		{ 0, 0x05DDAB, 40, 0, 0x05DDAB, 0 },  // BoS100 40 <- BoS100 0
		{ 0, 0x05DDAB, 40, 0, 0x06F5C1, 0 },  // BoS100 40 <- BoS101 0
		{ 0, 0x05DDAB, 40, 0, 0x06F5C1, 1 },  // BoS100 40 <- BoS101 1
		{ 0, 0x05DDAB, 40, 0, 0x06F5C1, 2 },  // BoS100 40 <- BoS101 2
		{ 0, 0x05DDAB, 40, 0, 0x0ADCE5, 0 },  // BoS100 40 <- BoSM04 0
		{ 0, 0x05DDAB, 40, 0, 0x0ADCE5, 1 },  // BoS100 40 <- BoSM04 1
		{ 0, 0x05DDAB, 40, 0, 0x0ADCE5, 2 },  // BoS100 40 <- BoSM04 2
		{ 0, 0x05DDAB, 40, 0, 0x0ADCE5, 3 },  // BoS100 40 <- BoSM04 3
		{ 0, 0x05DDAB, 40, 0, 0x0ADCE5, 4 },  // BoS100 40 <- BoSM04 4
		{ 0, 0x05DDAB, 40, 0, 0x0B1D79, 0 },  // BoS100 40 <- BoSM01 0
		{ 0, 0x05DDAB, 40, 0, 0x0B1D79, 1 },  // BoS100 40 <- BoSM01 1
		{ 0, 0x05DDAB, 40, 0, 0x0B9F9D, 0 },  // BoS100 40 <- BoS302 0
		{ 0, 0x05DDAB, 40, 0, 0x0B9F9D, 1 },  // BoS100 40 <- BoS302 1
		{ 0, 0x05DDAB, 40, 0, 0x0B9F9D, 2 },  // BoS100 40 <- BoS302 2
		{ 0, 0x05DDAB, 40, 0, 0x0FDC8C, 0 },  // BoS100 40 <- BoS303 0
		{ 0, 0x05DDAB, 40, 0, 0x0FDC8C, 1 },  // BoS100 40 <- BoS303 1
		{ 0, 0x05DDAB, 40, 0, 0x0FDC8C, 2 },  // BoS100 40 <- BoS303 2
		{ 0, 0x05DDAB, 40, 0, 0x0FDC8C, 3 },  // BoS100 40 <- BoS303 3
		{ 0, 0x05DDAB, 40, 0, 0x107A1C, 0 },  // BoS100 40 <- BoS302B 0
		{ 0, 0x05DDAB, 40, 0, 0x142EDC, 0 },  // BoS100 40 <- BoSM00 0
		{ 0, 0x05DDAB, 40, 0, 0x173ED9, 0 },  // BoS100 40 <- BoS304 0
		{ 0, 0x05DDAB, 40, 0, 0x173ED9, 1 },  // BoS100 40 <- BoS304 1
		{ 0, 0x05DDAB, 40, 0, 0x173ED9, 2 },  // BoS100 40 <- BoS304 2
		{ 0, 0x05DDAB, 255, 0, 0x02BF20, 0 },  // BoS100 255 <- BoS200 0
		{ 0, 0x05DDAB, 255, 0, 0x02BF21, 1 },  // BoS100 255 <- BoS201 1
		{ 0, 0x05DDAB, 255, 0, 0x02BF21, 2 },  // BoS100 255 <- BoS201 2
		{ 0, 0x05DDAB, 255, 0, 0x02BF21, 3 },  // BoS100 255 <- BoS201 3
		{ 0, 0x05DDAB, 255, 0, 0x02BF21, 4 },  // BoS100 255 <- BoS201 4
		{ 0, 0x05DDAB, 255, 0, 0x04402C, 0 },  // BoS100 255 <- BoSM02 0
		{ 0, 0x05DDAB, 255, 0, 0x04402C, 1 },  // BoS100 255 <- BoSM02 1
		{ 0, 0x05DDAB, 255, 0, 0x04402C, 2 },  // BoS100 255 <- BoSM02 2
		{ 0, 0x05DDAB, 255, 0, 0x04402C, 3 },  // BoS100 255 <- BoSM02 3
		{ 0, 0x05DDAB, 255, 0, 0x04402C, 4 },  // BoS100 255 <- BoSM02 4
		{ 0, 0x05DDAB, 255, 0, 0x04402C, 5 },  // BoS100 255 <- BoSM02 5
		{ 0, 0x05DDAB, 255, 0, 0x04402C, 6 },  // BoS100 255 <- BoSM02 6
		{ 0, 0x05DDAB, 255, 0, 0x04402C, 7 },  // BoS100 255 <- BoSM02 7
		{ 0, 0x05DDAB, 255, 0, 0x04402C, 8 },  // BoS100 255 <- BoSM02 8
		{ 0, 0x05DDAB, 255, 0, 0x04402C, 9 },  // BoS100 255 <- BoSM02 9
		{ 0, 0x05DDAB, 255, 0, 0x0537FC, 0 },  // BoS100 255 <- BoS201B 0
		{ 0, 0x05DDAB, 255, 0, 0x0537FF, 1 },  // BoS100 255 <- BoS202 1
		{ 0, 0x05DDAB, 255, 0, 0x0537FF, 2 },  // BoS100 255 <- BoS202 2
		{ 0, 0x05DDAB, 255, 0, 0x06F5C1, 0 },  // BoS100 255 <- BoS101 0
		{ 0, 0x05DDAB, 255, 0, 0x06F5C1, 1 },  // BoS100 255 <- BoS101 1
		{ 0, 0x05DDAB, 255, 0, 0x06F5C1, 2 },  // BoS100 255 <- BoS101 2
		{ 0, 0x05DDAB, 255, 0, 0x0ADCE5, 0 },  // BoS100 255 <- BoSM04 0
		{ 0, 0x05DDAB, 255, 0, 0x0ADCE5, 1 },  // BoS100 255 <- BoSM04 1
		{ 0, 0x05DDAB, 255, 0, 0x0ADCE5, 2 },  // BoS100 255 <- BoSM04 2
		{ 0, 0x05DDAB, 255, 0, 0x0ADCE5, 3 },  // BoS100 255 <- BoSM04 3
		{ 0, 0x05DDAB, 255, 0, 0x0ADCE5, 4 },  // BoS100 255 <- BoSM04 4
		{ 0, 0x05DDAB, 255, 0, 0x0B1D79, 0 },  // BoS100 255 <- BoSM01 0
		{ 0, 0x05DDAB, 255, 0, 0x0B1D79, 1 },  // BoS100 255 <- BoSM01 1
		{ 0, 0x05DDAB, 255, 0, 0x0B9F9D, 0 },  // BoS100 255 <- BoS302 0
		{ 0, 0x05DDAB, 255, 0, 0x0B9F9D, 1 },  // BoS100 255 <- BoS302 1
		{ 0, 0x05DDAB, 255, 0, 0x0B9F9D, 2 },  // BoS100 255 <- BoS302 2
		{ 0, 0x05DDAB, 255, 0, 0x0FDC8C, 0 },  // BoS100 255 <- BoS303 0
		{ 0, 0x05DDAB, 255, 0, 0x0FDC8C, 1 },  // BoS100 255 <- BoS303 1
		{ 0, 0x05DDAB, 255, 0, 0x0FDC8C, 2 },  // BoS100 255 <- BoS303 2
		{ 0, 0x05DDAB, 255, 0, 0x0FDC8C, 3 },  // BoS100 255 <- BoS303 3
		{ 0, 0x05DDAB, 255, 0, 0x107A1C, 0 },  // BoS100 255 <- BoS302B 0
		{ 0, 0x05DDAB, 255, 0, 0x142EDC, 0 },  // BoS100 255 <- BoSM00 0
		{ 0, 0x05DDAB, 255, 0, 0x173ED9, 0 },  // BoS100 255 <- BoS304 0
		{ 0, 0x05DDAB, 255, 0, 0x173ED9, 1 },  // BoS100 255 <- BoS304 1
		{ 0, 0x05DDAB, 255, 0, 0x173ED9, 2 },  // BoS100 255 <- BoS304 2
		{ 0, 0x05DDAB, 355, 0, 0x0229EE, 2 },  // BoS100 355 <- MQ302 2
		{ 0, 0x05DDAB, 355, 0, 0x043275, 1 },  // BoS100 355 <- RR303 1
		{ 0, 0x05DDAB, 355, 0, 0x06D646, 2 },  // BoS100 355 <- DN084 2
		{ 0, 0x05DDAB, 355, 0, 0x06D646, 4 },  // BoS100 355 <- DN084 4
		{ 0, 0x05DDAB, 355, 0, 0x06D646, 6 },  // BoS100 355 <- DN084 6
		{ 0, 0x05DDAB, 355, 0, 0x06D646, 8 },  // BoS100 355 <- DN084 8
		{ 0, 0x05DDAB, 355, 0, 0x142FD3, 1 },  // BoS100 355 <- RR304 1
		{ 0, 0x05DDAB, 355, 0, 0x142FD3, 20 },  // BoS100 355 <- RR304 20
		{ 0, 0x05DDAB, 355, 0, 0x142FD3, 25 },  // BoS100 355 <- RR304 25
		{ 0, 0x05DDAB, 355, 0, 0x142FD3, 30 },  // BoS100 355 <- RR304 30
		{ 0, 0x05DDAB, 355, 0, 0x174029, 0 },  // BoS100 355 <- Inst307Fight 0
		{ 0, 0x05DDAB, 355, 0, 0x174029, 1 },  // BoS100 355 <- Inst307Fight 1
		{ 0, 0x05DDAB, 355, 0, 0x174029, 2 },  // BoS100 355 <- Inst307Fight 2
		{ 0, 0x05DDAB, 355, 0, 0x174029, 3 },  // BoS100 355 <- Inst307Fight 3
		{ 0, 0x05DDAB, 355, 0, 0x174029, 4 },  // BoS100 355 <- Inst307Fight 4
		{ 0, 0x05DDAB, 355, 0, 0x174029, 5 },  // BoS100 355 <- Inst307Fight 5
		{ 0, 0x05DDAB, 355, 0, 0x174029, 6 },  // BoS100 355 <- Inst307Fight 6
		{ 0, 0x05DDAB, 355, 0, 0x174029, 7 },  // BoS100 355 <- Inst307Fight 7
		{ 0, 0x05DDAB, 355, 0, 0x174029, 8 },  // BoS100 355 <- Inst307Fight 8
		{ 0, 0x05DEE4, 0, 0, 0x0229EE, 2 },  // Min01 0 <- MQ302 2
		{ 0, 0x05DEE4, 0, 0, 0x0DDFDB, 0 },  // Min01 0 <- Min301 0
		{ 0, 0x05DEE4, 0, 0, 0x0DDFDB, 1 },  // Min01 0 <- Min301 1
		{ 0, 0x05DEE4, 0, 0, 0x0DFB3C, 0 },  // Min01 0 <- MinDestBoS 0
		{ 0, 0x05DEE4, 10, 0, 0x0229EE, 2 },  // Min01 10 <- MQ302 2
		{ 0, 0x05DEE4, 10, 0, 0x0DDFDB, 0 },  // Min01 10 <- Min301 0
		{ 0, 0x05DEE4, 10, 0, 0x0DDFDB, 1 },  // Min01 10 <- Min301 1
		{ 0, 0x05DEE4, 10, 0, 0x0DFB3C, 0 },  // Min01 10 <- MinDestBoS 0
		{ 0, 0x05DEE4, 50, 0, 0x0229EE, 2 },  // Min01 50 <- MQ302 2
		{ 0, 0x05DEE4, 50, 0, 0x0DDFDB, 0 },  // Min01 50 <- Min301 0
		{ 0, 0x05DEE4, 50, 0, 0x0DDFDB, 1 },  // Min01 50 <- Min301 1
		{ 0, 0x05DEE4, 50, 0, 0x0DFB3C, 0 },  // Min01 50 <- MinDestBoS 0
		{ 0, 0x05DEE4, 100, 0, 0x0229EE, 2 },  // Min01 100 <- MQ302 2
		{ 0, 0x05DEE4, 100, 0, 0x0DDFDB, 0 },  // Min01 100 <- Min301 0
		{ 0, 0x05DEE4, 100, 0, 0x0DDFDB, 1 },  // Min01 100 <- Min301 1
		{ 0, 0x05DEE4, 100, 0, 0x0DFB3C, 0 },  // Min01 100 <- MinDestBoS 0
		{ 0, 0x05DEE4, 110, 0, 0x0229EE, 2 },  // Min01 110 <- MQ302 2
		{ 0, 0x05DEE4, 110, 0, 0x0DDFDB, 0 },  // Min01 110 <- Min301 0
		{ 0, 0x05DEE4, 110, 0, 0x0DDFDB, 1 },  // Min01 110 <- Min301 1
		{ 0, 0x05DEE4, 110, 0, 0x0DFB3C, 0 },  // Min01 110 <- MinDestBoS 0
		{ 0, 0x05DEE4, 200, 0, 0x0229EE, 2 },  // Min01 200 <- MQ302 2
		{ 0, 0x05DEE4, 200, 0, 0x0DDFDB, 0 },  // Min01 200 <- Min301 0
		{ 0, 0x05DEE4, 200, 0, 0x0DDFDB, 1 },  // Min01 200 <- Min301 1
		{ 0, 0x05DEE4, 200, 0, 0x0DFB3C, 0 },  // Min01 200 <- MinDestBoS 0
		{ 0, 0x05DEE4, 250, 0, 0x0229EE, 2 },  // Min01 250 <- MQ302 2
		{ 0, 0x05DEE4, 250, 0, 0x0DDFDB, 0 },  // Min01 250 <- Min301 0
		{ 0, 0x05DEE4, 250, 0, 0x0DDFDB, 1 },  // Min01 250 <- Min301 1
		{ 0, 0x05DEE4, 250, 0, 0x0DFB3C, 0 },  // Min01 250 <- MinDestBoS 0
		{ 0, 0x05DEE4, 1000, 0, 0x0229EE, 2 },  // Min01 1000 <- MQ302 2
		{ 0, 0x05DEE4, 1000, 0, 0x0DDFDB, 0 },  // Min01 1000 <- Min301 0
		{ 0, 0x05DEE4, 1000, 0, 0x0DDFDB, 1 },  // Min01 1000 <- Min301 1
		{ 0, 0x05DEE4, 1000, 0, 0x0DFB3C, 0 },  // Min01 1000 <- MinDestBoS 0
		{ 0, 0x05DEE4, 2000, 0, 0x0229EE, 2 },  // Min01 2000 <- MQ302 2
		{ 0, 0x05DEE4, 2000, 0, 0x0DDFDB, 0 },  // Min01 2000 <- Min301 0
		{ 0, 0x05DEE4, 2000, 0, 0x0DDFDB, 1 },  // Min01 2000 <- Min301 1
		{ 0, 0x05DEE4, 2000, 0, 0x0DFB3C, 0 },  // Min01 2000 <- MinDestBoS 0
		{ 0, 0x05DEE4, 2100, 0, 0x0229EE, 2 },  // Min01 2100 <- MQ302 2
		{ 0, 0x05DEE4, 2100, 0, 0x0DDFDB, 0 },  // Min01 2100 <- Min301 0
		{ 0, 0x05DEE4, 2100, 0, 0x0DDFDB, 1 },  // Min01 2100 <- Min301 1
		{ 0, 0x05DEE4, 2100, 0, 0x0DFB3C, 0 },  // Min01 2100 <- MinDestBoS 0
		{ 0, 0x05E63E, 20, 0, 0x06D646, 2 },  // DialogueInstitute 20 <- DN084 2
		{ 0, 0x05E63E, 20, 0, 0x06D646, 4 },  // DialogueInstitute 20 <- DN084 4
		{ 0, 0x05E63E, 20, 0, 0x06D646, 6 },  // DialogueInstitute 20 <- DN084 6
		{ 0, 0x05E63E, 20, 0, 0x06D646, 8 },  // DialogueInstitute 20 <- DN084 8
		{ 0, 0x05FD90, 0, 0, 0x0229EE, 3 },  // RRM01 0 <- MQ302 3
		{ 0, 0x05FD90, 0, 0, 0x043275, 1 },  // RRM01 0 <- RR303 1
		{ 0, 0x05FD90, 0, 0, 0x05BC93, 1 },  // RRM01 0 <- DialogueRailroad 1
		{ 0, 0x05FD90, 0, 0, 0x07CC61, 10 },  // RRM01 0 <- RR301 10
		{ 0, 0x05FD90, 0, 0, 0x0DFB3C, 0 },  // RRM01 0 <- MinDestBoS 0
		{ 0, 0x05FD90, 0, 0, 0x142FD3, 1 },  // RRM01 0 <- RR304 1
		{ 0, 0x05FD90, 0, 0, 0x142FD3, 20 },  // RRM01 0 <- RR304 20
		{ 0, 0x05FD90, 0, 0, 0x142FD3, 25 },  // RRM01 0 <- RR304 25
		{ 0, 0x05FD90, 0, 0, 0x142FD3, 30 },  // RRM01 0 <- RR304 30
		{ 0, 0x05FD90, 50, 0, 0x0229EE, 3 },  // RRM01 50 <- MQ302 3
		{ 0, 0x05FD90, 50, 0, 0x043275, 1 },  // RRM01 50 <- RR303 1
		{ 0, 0x05FD90, 50, 0, 0x07CC61, 10 },  // RRM01 50 <- RR301 10
		{ 0, 0x05FD90, 50, 0, 0x142FD3, 1 },  // RRM01 50 <- RR304 1
		{ 0, 0x05FD90, 50, 0, 0x142FD3, 20 },  // RRM01 50 <- RR304 20
		{ 0, 0x05FD90, 50, 0, 0x142FD3, 25 },  // RRM01 50 <- RR304 25
		{ 0, 0x05FD90, 50, 0, 0x142FD3, 30 },  // RRM01 50 <- RR304 30
		{ 0, 0x05FD90, 800, 0, 0x05BC93, 1 },  // RRM01 800 <- DialogueRailroad 1
		{ 0, 0x05FD90, 8900, 0, 0x05BC93, 1 },  // RRM01 8900 <- DialogueRailroad 1
		{ 0, 0x05FD90, 8900, 0, 0x0DFB3C, 0 },  // RRM01 8900 <- MinDestBoS 0
		{ 0, 0x05FD90, 9000, 0, 0x0DFB3C, 0 },  // RRM01 9000 <- MinDestBoS 0
		{ 0, 0x068D7B, 1, 0, 0x02BF20, 0 },  // BoS100Fight 1 <- BoS200 0
		{ 0, 0x068D7B, 1, 0, 0x02BF21, 1 },  // BoS100Fight 1 <- BoS201 1
		{ 0, 0x068D7B, 1, 0, 0x02BF21, 2 },  // BoS100Fight 1 <- BoS201 2
		{ 0, 0x068D7B, 1, 0, 0x02BF21, 3 },  // BoS100Fight 1 <- BoS201 3
		{ 0, 0x068D7B, 1, 0, 0x02BF21, 4 },  // BoS100Fight 1 <- BoS201 4
		{ 0, 0x068D7B, 1, 0, 0x04402C, 0 },  // BoS100Fight 1 <- BoSM02 0
		{ 0, 0x068D7B, 1, 0, 0x04402C, 1 },  // BoS100Fight 1 <- BoSM02 1
		{ 0, 0x068D7B, 1, 0, 0x04402C, 2 },  // BoS100Fight 1 <- BoSM02 2
		{ 0, 0x068D7B, 1, 0, 0x04402C, 3 },  // BoS100Fight 1 <- BoSM02 3
		{ 0, 0x068D7B, 1, 0, 0x04402C, 4 },  // BoS100Fight 1 <- BoSM02 4
		{ 0, 0x068D7B, 1, 0, 0x04402C, 5 },  // BoS100Fight 1 <- BoSM02 5
		{ 0, 0x068D7B, 1, 0, 0x04402C, 6 },  // BoS100Fight 1 <- BoSM02 6
		{ 0, 0x068D7B, 1, 0, 0x04402C, 7 },  // BoS100Fight 1 <- BoSM02 7
		{ 0, 0x068D7B, 1, 0, 0x04402C, 8 },  // BoS100Fight 1 <- BoSM02 8
		{ 0, 0x068D7B, 1, 0, 0x04402C, 9 },  // BoS100Fight 1 <- BoSM02 9
		{ 0, 0x068D7B, 1, 0, 0x0537FC, 0 },  // BoS100Fight 1 <- BoS201B 0
		{ 0, 0x068D7B, 1, 0, 0x0537FF, 1 },  // BoS100Fight 1 <- BoS202 1
		{ 0, 0x068D7B, 1, 0, 0x0537FF, 2 },  // BoS100Fight 1 <- BoS202 2
		{ 0, 0x068D7B, 1, 0, 0x06F5C1, 0 },  // BoS100Fight 1 <- BoS101 0
		{ 0, 0x068D7B, 1, 0, 0x06F5C1, 1 },  // BoS100Fight 1 <- BoS101 1
		{ 0, 0x068D7B, 1, 0, 0x06F5C1, 2 },  // BoS100Fight 1 <- BoS101 2
		{ 0, 0x068D7B, 1, 0, 0x0ADCE5, 0 },  // BoS100Fight 1 <- BoSM04 0
		{ 0, 0x068D7B, 1, 0, 0x0ADCE5, 1 },  // BoS100Fight 1 <- BoSM04 1
		{ 0, 0x068D7B, 1, 0, 0x0ADCE5, 2 },  // BoS100Fight 1 <- BoSM04 2
		{ 0, 0x068D7B, 1, 0, 0x0ADCE5, 3 },  // BoS100Fight 1 <- BoSM04 3
		{ 0, 0x068D7B, 1, 0, 0x0ADCE5, 4 },  // BoS100Fight 1 <- BoSM04 4
		{ 0, 0x068D7B, 1, 0, 0x0B1D79, 0 },  // BoS100Fight 1 <- BoSM01 0
		{ 0, 0x068D7B, 1, 0, 0x0B1D79, 1 },  // BoS100Fight 1 <- BoSM01 1
		{ 0, 0x068D7B, 1, 0, 0x0B9F9D, 0 },  // BoS100Fight 1 <- BoS302 0
		{ 0, 0x068D7B, 1, 0, 0x0B9F9D, 1 },  // BoS100Fight 1 <- BoS302 1
		{ 0, 0x068D7B, 1, 0, 0x0B9F9D, 2 },  // BoS100Fight 1 <- BoS302 2
		{ 0, 0x068D7B, 1, 0, 0x0FDC8C, 0 },  // BoS100Fight 1 <- BoS303 0
		{ 0, 0x068D7B, 1, 0, 0x0FDC8C, 1 },  // BoS100Fight 1 <- BoS303 1
		{ 0, 0x068D7B, 1, 0, 0x0FDC8C, 2 },  // BoS100Fight 1 <- BoS303 2
		{ 0, 0x068D7B, 1, 0, 0x0FDC8C, 3 },  // BoS100Fight 1 <- BoS303 3
		{ 0, 0x068D7B, 1, 0, 0x107A1C, 0 },  // BoS100Fight 1 <- BoS302B 0
		{ 0, 0x068D7B, 1, 0, 0x142EDC, 0 },  // BoS100Fight 1 <- BoSM00 0
		{ 0, 0x068D7B, 1, 0, 0x173ED9, 0 },  // BoS100Fight 1 <- BoS304 0
		{ 0, 0x068D7B, 1, 0, 0x173ED9, 1 },  // BoS100Fight 1 <- BoS304 1
		{ 0, 0x068D7B, 1, 0, 0x173ED9, 2 },  // BoS100Fight 1 <- BoS304 2
		{ 0, 0x068D7B, 2, 0, 0x04402C, 0 },  // BoS100Fight 2 <- BoSM02 0
		{ 0, 0x068D7B, 2, 0, 0x04402C, 1 },  // BoS100Fight 2 <- BoSM02 1
		{ 0, 0x068D7B, 2, 0, 0x04402C, 2 },  // BoS100Fight 2 <- BoSM02 2
		{ 0, 0x068D7B, 2, 0, 0x04402C, 3 },  // BoS100Fight 2 <- BoSM02 3
		{ 0, 0x068D7B, 2, 0, 0x04402C, 4 },  // BoS100Fight 2 <- BoSM02 4
		{ 0, 0x068D7B, 2, 0, 0x04402C, 5 },  // BoS100Fight 2 <- BoSM02 5
		{ 0, 0x068D7B, 2, 0, 0x04402C, 6 },  // BoS100Fight 2 <- BoSM02 6
		{ 0, 0x068D7B, 2, 0, 0x04402C, 7 },  // BoS100Fight 2 <- BoSM02 7
		{ 0, 0x068D7B, 2, 0, 0x04402C, 8 },  // BoS100Fight 2 <- BoSM02 8
		{ 0, 0x068D7B, 2, 0, 0x04402C, 9 },  // BoS100Fight 2 <- BoSM02 9
		{ 0, 0x068D7B, 2, 0, 0x0ADCE5, 0 },  // BoS100Fight 2 <- BoSM04 0
		{ 0, 0x068D7B, 2, 0, 0x0ADCE5, 1 },  // BoS100Fight 2 <- BoSM04 1
		{ 0, 0x068D7B, 2, 0, 0x0ADCE5, 2 },  // BoS100Fight 2 <- BoSM04 2
		{ 0, 0x068D7B, 2, 0, 0x0ADCE5, 3 },  // BoS100Fight 2 <- BoSM04 3
		{ 0, 0x068D7B, 2, 0, 0x0ADCE5, 4 },  // BoS100Fight 2 <- BoSM04 4
		{ 0, 0x068D7B, 2, 0, 0x0B1D79, 0 },  // BoS100Fight 2 <- BoSM01 0
		{ 0, 0x068D7B, 2, 0, 0x0B1D79, 1 },  // BoS100Fight 2 <- BoSM01 1
		{ 0, 0x068D7B, 2, 0, 0x142EDC, 0 },  // BoS100Fight 2 <- BoSM00 0
		{ 0, 0x068D7B, 10, 0, 0x05DDAB, 0 },  // BoS100Fight 10 <- BoS100 0
		{ 0, 0x068D7B, 20, 0, 0x02BF20, 0 },  // BoS100Fight 20 <- BoS200 0
		{ 0, 0x068D7B, 20, 0, 0x02BF21, 1 },  // BoS100Fight 20 <- BoS201 1
		{ 0, 0x068D7B, 20, 0, 0x02BF21, 2 },  // BoS100Fight 20 <- BoS201 2
		{ 0, 0x068D7B, 20, 0, 0x02BF21, 3 },  // BoS100Fight 20 <- BoS201 3
		{ 0, 0x068D7B, 20, 0, 0x02BF21, 4 },  // BoS100Fight 20 <- BoS201 4
		{ 0, 0x068D7B, 20, 0, 0x04402C, 0 },  // BoS100Fight 20 <- BoSM02 0
		{ 0, 0x068D7B, 20, 0, 0x04402C, 1 },  // BoS100Fight 20 <- BoSM02 1
		{ 0, 0x068D7B, 20, 0, 0x04402C, 2 },  // BoS100Fight 20 <- BoSM02 2
		{ 0, 0x068D7B, 20, 0, 0x04402C, 3 },  // BoS100Fight 20 <- BoSM02 3
		{ 0, 0x068D7B, 20, 0, 0x04402C, 4 },  // BoS100Fight 20 <- BoSM02 4
		{ 0, 0x068D7B, 20, 0, 0x04402C, 5 },  // BoS100Fight 20 <- BoSM02 5
		{ 0, 0x068D7B, 20, 0, 0x04402C, 6 },  // BoS100Fight 20 <- BoSM02 6
		{ 0, 0x068D7B, 20, 0, 0x04402C, 7 },  // BoS100Fight 20 <- BoSM02 7
		{ 0, 0x068D7B, 20, 0, 0x04402C, 8 },  // BoS100Fight 20 <- BoSM02 8
		{ 0, 0x068D7B, 20, 0, 0x04402C, 9 },  // BoS100Fight 20 <- BoSM02 9
		{ 0, 0x068D7B, 20, 0, 0x0537FC, 0 },  // BoS100Fight 20 <- BoS201B 0
		{ 0, 0x068D7B, 20, 0, 0x0537FF, 1 },  // BoS100Fight 20 <- BoS202 1
		{ 0, 0x068D7B, 20, 0, 0x0537FF, 2 },  // BoS100Fight 20 <- BoS202 2
		{ 0, 0x068D7B, 20, 0, 0x06F5C1, 0 },  // BoS100Fight 20 <- BoS101 0
		{ 0, 0x068D7B, 20, 0, 0x06F5C1, 1 },  // BoS100Fight 20 <- BoS101 1
		{ 0, 0x068D7B, 20, 0, 0x06F5C1, 2 },  // BoS100Fight 20 <- BoS101 2
		{ 0, 0x068D7B, 20, 0, 0x0ADCE5, 0 },  // BoS100Fight 20 <- BoSM04 0
		{ 0, 0x068D7B, 20, 0, 0x0ADCE5, 1 },  // BoS100Fight 20 <- BoSM04 1
		{ 0, 0x068D7B, 20, 0, 0x0ADCE5, 2 },  // BoS100Fight 20 <- BoSM04 2
		{ 0, 0x068D7B, 20, 0, 0x0ADCE5, 3 },  // BoS100Fight 20 <- BoSM04 3
		{ 0, 0x068D7B, 20, 0, 0x0ADCE5, 4 },  // BoS100Fight 20 <- BoSM04 4
		{ 0, 0x068D7B, 20, 0, 0x0B1D79, 0 },  // BoS100Fight 20 <- BoSM01 0
		{ 0, 0x068D7B, 20, 0, 0x0B1D79, 1 },  // BoS100Fight 20 <- BoSM01 1
		{ 0, 0x068D7B, 20, 0, 0x0B9F9D, 0 },  // BoS100Fight 20 <- BoS302 0
		{ 0, 0x068D7B, 20, 0, 0x0B9F9D, 1 },  // BoS100Fight 20 <- BoS302 1
		{ 0, 0x068D7B, 20, 0, 0x0B9F9D, 2 },  // BoS100Fight 20 <- BoS302 2
		{ 0, 0x068D7B, 20, 0, 0x0FDC8C, 0 },  // BoS100Fight 20 <- BoS303 0
		{ 0, 0x068D7B, 20, 0, 0x0FDC8C, 1 },  // BoS100Fight 20 <- BoS303 1
		{ 0, 0x068D7B, 20, 0, 0x0FDC8C, 2 },  // BoS100Fight 20 <- BoS303 2
		{ 0, 0x068D7B, 20, 0, 0x0FDC8C, 3 },  // BoS100Fight 20 <- BoS303 3
		{ 0, 0x068D7B, 20, 0, 0x107A1C, 0 },  // BoS100Fight 20 <- BoS302B 0
		{ 0, 0x068D7B, 20, 0, 0x142EDC, 0 },  // BoS100Fight 20 <- BoSM00 0
		{ 0, 0x068D7B, 20, 0, 0x173ED9, 0 },  // BoS100Fight 20 <- BoS304 0
		{ 0, 0x068D7B, 20, 0, 0x173ED9, 1 },  // BoS100Fight 20 <- BoS304 1
		{ 0, 0x068D7B, 20, 0, 0x173ED9, 2 },  // BoS100Fight 20 <- BoS304 2
		{ 0, 0x068D7B, 90, 0, 0x02BF20, 0 },  // BoS100Fight 90 <- BoS200 0
		{ 0, 0x068D7B, 90, 0, 0x02BF21, 1 },  // BoS100Fight 90 <- BoS201 1
		{ 0, 0x068D7B, 90, 0, 0x02BF21, 2 },  // BoS100Fight 90 <- BoS201 2
		{ 0, 0x068D7B, 90, 0, 0x02BF21, 3 },  // BoS100Fight 90 <- BoS201 3
		{ 0, 0x068D7B, 90, 0, 0x02BF21, 4 },  // BoS100Fight 90 <- BoS201 4
		{ 0, 0x068D7B, 90, 0, 0x04402C, 0 },  // BoS100Fight 90 <- BoSM02 0
		{ 0, 0x068D7B, 90, 0, 0x04402C, 1 },  // BoS100Fight 90 <- BoSM02 1
		{ 0, 0x068D7B, 90, 0, 0x04402C, 2 },  // BoS100Fight 90 <- BoSM02 2
		{ 0, 0x068D7B, 90, 0, 0x04402C, 3 },  // BoS100Fight 90 <- BoSM02 3
		{ 0, 0x068D7B, 90, 0, 0x04402C, 4 },  // BoS100Fight 90 <- BoSM02 4
		{ 0, 0x068D7B, 90, 0, 0x04402C, 5 },  // BoS100Fight 90 <- BoSM02 5
		{ 0, 0x068D7B, 90, 0, 0x04402C, 6 },  // BoS100Fight 90 <- BoSM02 6
		{ 0, 0x068D7B, 90, 0, 0x04402C, 7 },  // BoS100Fight 90 <- BoSM02 7
		{ 0, 0x068D7B, 90, 0, 0x04402C, 8 },  // BoS100Fight 90 <- BoSM02 8
		{ 0, 0x068D7B, 90, 0, 0x04402C, 9 },  // BoS100Fight 90 <- BoSM02 9
		{ 0, 0x068D7B, 90, 0, 0x0537FC, 0 },  // BoS100Fight 90 <- BoS201B 0
		{ 0, 0x068D7B, 90, 0, 0x0537FF, 1 },  // BoS100Fight 90 <- BoS202 1
		{ 0, 0x068D7B, 90, 0, 0x0537FF, 2 },  // BoS100Fight 90 <- BoS202 2
		{ 0, 0x068D7B, 90, 0, 0x06F5C1, 0 },  // BoS100Fight 90 <- BoS101 0
		{ 0, 0x068D7B, 90, 0, 0x06F5C1, 1 },  // BoS100Fight 90 <- BoS101 1
		{ 0, 0x068D7B, 90, 0, 0x06F5C1, 2 },  // BoS100Fight 90 <- BoS101 2
		{ 0, 0x068D7B, 90, 0, 0x0ADCE5, 0 },  // BoS100Fight 90 <- BoSM04 0
		{ 0, 0x068D7B, 90, 0, 0x0ADCE5, 1 },  // BoS100Fight 90 <- BoSM04 1
		{ 0, 0x068D7B, 90, 0, 0x0ADCE5, 2 },  // BoS100Fight 90 <- BoSM04 2
		{ 0, 0x068D7B, 90, 0, 0x0ADCE5, 3 },  // BoS100Fight 90 <- BoSM04 3
		{ 0, 0x068D7B, 90, 0, 0x0ADCE5, 4 },  // BoS100Fight 90 <- BoSM04 4
		{ 0, 0x068D7B, 90, 0, 0x0B1D79, 0 },  // BoS100Fight 90 <- BoSM01 0
		{ 0, 0x068D7B, 90, 0, 0x0B1D79, 1 },  // BoS100Fight 90 <- BoSM01 1
		{ 0, 0x068D7B, 90, 0, 0x0B9F9D, 0 },  // BoS100Fight 90 <- BoS302 0
		{ 0, 0x068D7B, 90, 0, 0x0B9F9D, 1 },  // BoS100Fight 90 <- BoS302 1
		{ 0, 0x068D7B, 90, 0, 0x0B9F9D, 2 },  // BoS100Fight 90 <- BoS302 2
		{ 0, 0x068D7B, 90, 0, 0x0FDC8C, 0 },  // BoS100Fight 90 <- BoS303 0
		{ 0, 0x068D7B, 90, 0, 0x0FDC8C, 1 },  // BoS100Fight 90 <- BoS303 1
		{ 0, 0x068D7B, 90, 0, 0x0FDC8C, 2 },  // BoS100Fight 90 <- BoS303 2
		{ 0, 0x068D7B, 90, 0, 0x0FDC8C, 3 },  // BoS100Fight 90 <- BoS303 3
		{ 0, 0x068D7B, 90, 0, 0x107A1C, 0 },  // BoS100Fight 90 <- BoS302B 0
		{ 0, 0x068D7B, 90, 0, 0x142EDC, 0 },  // BoS100Fight 90 <- BoSM00 0
		{ 0, 0x068D7B, 90, 0, 0x173ED9, 0 },  // BoS100Fight 90 <- BoS304 0
		{ 0, 0x068D7B, 90, 0, 0x173ED9, 1 },  // BoS100Fight 90 <- BoS304 1
		{ 0, 0x068D7B, 90, 0, 0x173ED9, 2 },  // BoS100Fight 90 <- BoS304 2
		{ 0, 0x068D7B, 99, 0, 0x02BF20, 0 },  // BoS100Fight 99 <- BoS200 0
		{ 0, 0x068D7B, 99, 0, 0x02BF21, 1 },  // BoS100Fight 99 <- BoS201 1
		{ 0, 0x068D7B, 99, 0, 0x02BF21, 2 },  // BoS100Fight 99 <- BoS201 2
		{ 0, 0x068D7B, 99, 0, 0x02BF21, 3 },  // BoS100Fight 99 <- BoS201 3
		{ 0, 0x068D7B, 99, 0, 0x02BF21, 4 },  // BoS100Fight 99 <- BoS201 4
		{ 0, 0x068D7B, 99, 0, 0x04402C, 0 },  // BoS100Fight 99 <- BoSM02 0
		{ 0, 0x068D7B, 99, 0, 0x04402C, 1 },  // BoS100Fight 99 <- BoSM02 1
		{ 0, 0x068D7B, 99, 0, 0x04402C, 2 },  // BoS100Fight 99 <- BoSM02 2
		{ 0, 0x068D7B, 99, 0, 0x04402C, 3 },  // BoS100Fight 99 <- BoSM02 3
		{ 0, 0x068D7B, 99, 0, 0x04402C, 4 },  // BoS100Fight 99 <- BoSM02 4
		{ 0, 0x068D7B, 99, 0, 0x04402C, 5 },  // BoS100Fight 99 <- BoSM02 5
		{ 0, 0x068D7B, 99, 0, 0x04402C, 6 },  // BoS100Fight 99 <- BoSM02 6
		{ 0, 0x068D7B, 99, 0, 0x04402C, 7 },  // BoS100Fight 99 <- BoSM02 7
		{ 0, 0x068D7B, 99, 0, 0x04402C, 8 },  // BoS100Fight 99 <- BoSM02 8
		{ 0, 0x068D7B, 99, 0, 0x04402C, 9 },  // BoS100Fight 99 <- BoSM02 9
		{ 0, 0x068D7B, 99, 0, 0x0537FC, 0 },  // BoS100Fight 99 <- BoS201B 0
		{ 0, 0x068D7B, 99, 0, 0x0537FF, 1 },  // BoS100Fight 99 <- BoS202 1
		{ 0, 0x068D7B, 99, 0, 0x0537FF, 2 },  // BoS100Fight 99 <- BoS202 2
		{ 0, 0x068D7B, 99, 0, 0x06F5C1, 0 },  // BoS100Fight 99 <- BoS101 0
		{ 0, 0x068D7B, 99, 0, 0x06F5C1, 1 },  // BoS100Fight 99 <- BoS101 1
		{ 0, 0x068D7B, 99, 0, 0x06F5C1, 2 },  // BoS100Fight 99 <- BoS101 2
		{ 0, 0x068D7B, 99, 0, 0x0ADCE5, 0 },  // BoS100Fight 99 <- BoSM04 0
		{ 0, 0x068D7B, 99, 0, 0x0ADCE5, 1 },  // BoS100Fight 99 <- BoSM04 1
		{ 0, 0x068D7B, 99, 0, 0x0ADCE5, 2 },  // BoS100Fight 99 <- BoSM04 2
		{ 0, 0x068D7B, 99, 0, 0x0ADCE5, 3 },  // BoS100Fight 99 <- BoSM04 3
		{ 0, 0x068D7B, 99, 0, 0x0ADCE5, 4 },  // BoS100Fight 99 <- BoSM04 4
		{ 0, 0x068D7B, 99, 0, 0x0B1D79, 0 },  // BoS100Fight 99 <- BoSM01 0
		{ 0, 0x068D7B, 99, 0, 0x0B1D79, 1 },  // BoS100Fight 99 <- BoSM01 1
		{ 0, 0x068D7B, 99, 0, 0x0B9F9D, 0 },  // BoS100Fight 99 <- BoS302 0
		{ 0, 0x068D7B, 99, 0, 0x0B9F9D, 1 },  // BoS100Fight 99 <- BoS302 1
		{ 0, 0x068D7B, 99, 0, 0x0B9F9D, 2 },  // BoS100Fight 99 <- BoS302 2
		{ 0, 0x068D7B, 99, 0, 0x0FDC8C, 0 },  // BoS100Fight 99 <- BoS303 0
		{ 0, 0x068D7B, 99, 0, 0x0FDC8C, 1 },  // BoS100Fight 99 <- BoS303 1
		{ 0, 0x068D7B, 99, 0, 0x0FDC8C, 2 },  // BoS100Fight 99 <- BoS303 2
		{ 0, 0x068D7B, 99, 0, 0x0FDC8C, 3 },  // BoS100Fight 99 <- BoS303 3
		{ 0, 0x068D7B, 99, 0, 0x107A1C, 0 },  // BoS100Fight 99 <- BoS302B 0
		{ 0, 0x068D7B, 99, 0, 0x142EDC, 0 },  // BoS100Fight 99 <- BoSM00 0
		{ 0, 0x068D7B, 99, 0, 0x173ED9, 0 },  // BoS100Fight 99 <- BoS304 0
		{ 0, 0x068D7B, 99, 0, 0x173ED9, 1 },  // BoS100Fight 99 <- BoS304 1
		{ 0, 0x068D7B, 99, 0, 0x173ED9, 2 },  // BoS100Fight 99 <- BoS304 2
		{ 0, 0x068D7B, 100, 0, 0x02BF20, 0 },  // BoS100Fight 100 <- BoS200 0
		{ 0, 0x068D7B, 100, 0, 0x02BF21, 1 },  // BoS100Fight 100 <- BoS201 1
		{ 0, 0x068D7B, 100, 0, 0x02BF21, 2 },  // BoS100Fight 100 <- BoS201 2
		{ 0, 0x068D7B, 100, 0, 0x02BF21, 3 },  // BoS100Fight 100 <- BoS201 3
		{ 0, 0x068D7B, 100, 0, 0x02BF21, 4 },  // BoS100Fight 100 <- BoS201 4
		{ 0, 0x068D7B, 100, 0, 0x04402C, 0 },  // BoS100Fight 100 <- BoSM02 0
		{ 0, 0x068D7B, 100, 0, 0x04402C, 1 },  // BoS100Fight 100 <- BoSM02 1
		{ 0, 0x068D7B, 100, 0, 0x04402C, 2 },  // BoS100Fight 100 <- BoSM02 2
		{ 0, 0x068D7B, 100, 0, 0x04402C, 3 },  // BoS100Fight 100 <- BoSM02 3
		{ 0, 0x068D7B, 100, 0, 0x04402C, 4 },  // BoS100Fight 100 <- BoSM02 4
		{ 0, 0x068D7B, 100, 0, 0x04402C, 5 },  // BoS100Fight 100 <- BoSM02 5
		{ 0, 0x068D7B, 100, 0, 0x04402C, 6 },  // BoS100Fight 100 <- BoSM02 6
		{ 0, 0x068D7B, 100, 0, 0x04402C, 7 },  // BoS100Fight 100 <- BoSM02 7
		{ 0, 0x068D7B, 100, 0, 0x04402C, 8 },  // BoS100Fight 100 <- BoSM02 8
		{ 0, 0x068D7B, 100, 0, 0x04402C, 9 },  // BoS100Fight 100 <- BoSM02 9
		{ 0, 0x068D7B, 100, 0, 0x0537FC, 0 },  // BoS100Fight 100 <- BoS201B 0
		{ 0, 0x068D7B, 100, 0, 0x0537FF, 1 },  // BoS100Fight 100 <- BoS202 1
		{ 0, 0x068D7B, 100, 0, 0x0537FF, 2 },  // BoS100Fight 100 <- BoS202 2
		{ 0, 0x068D7B, 100, 0, 0x06F5C1, 0 },  // BoS100Fight 100 <- BoS101 0
		{ 0, 0x068D7B, 100, 0, 0x06F5C1, 1 },  // BoS100Fight 100 <- BoS101 1
		{ 0, 0x068D7B, 100, 0, 0x06F5C1, 2 },  // BoS100Fight 100 <- BoS101 2
		{ 0, 0x068D7B, 100, 0, 0x0ADCE5, 0 },  // BoS100Fight 100 <- BoSM04 0
		{ 0, 0x068D7B, 100, 0, 0x0ADCE5, 1 },  // BoS100Fight 100 <- BoSM04 1
		{ 0, 0x068D7B, 100, 0, 0x0ADCE5, 2 },  // BoS100Fight 100 <- BoSM04 2
		{ 0, 0x068D7B, 100, 0, 0x0ADCE5, 3 },  // BoS100Fight 100 <- BoSM04 3
		{ 0, 0x068D7B, 100, 0, 0x0ADCE5, 4 },  // BoS100Fight 100 <- BoSM04 4
		{ 0, 0x068D7B, 100, 0, 0x0B1D79, 0 },  // BoS100Fight 100 <- BoSM01 0
		{ 0, 0x068D7B, 100, 0, 0x0B1D79, 1 },  // BoS100Fight 100 <- BoSM01 1
		{ 0, 0x068D7B, 100, 0, 0x0B9F9D, 0 },  // BoS100Fight 100 <- BoS302 0
		{ 0, 0x068D7B, 100, 0, 0x0B9F9D, 1 },  // BoS100Fight 100 <- BoS302 1
		{ 0, 0x068D7B, 100, 0, 0x0B9F9D, 2 },  // BoS100Fight 100 <- BoS302 2
		{ 0, 0x068D7B, 100, 0, 0x0FDC8C, 0 },  // BoS100Fight 100 <- BoS303 0
		{ 0, 0x068D7B, 100, 0, 0x0FDC8C, 1 },  // BoS100Fight 100 <- BoS303 1
		{ 0, 0x068D7B, 100, 0, 0x0FDC8C, 2 },  // BoS100Fight 100 <- BoS303 2
		{ 0, 0x068D7B, 100, 0, 0x0FDC8C, 3 },  // BoS100Fight 100 <- BoS303 3
		{ 0, 0x068D7B, 100, 0, 0x107A1C, 0 },  // BoS100Fight 100 <- BoS302B 0
		{ 0, 0x068D7B, 100, 0, 0x142EDC, 0 },  // BoS100Fight 100 <- BoSM00 0
		{ 0, 0x068D7B, 100, 0, 0x173ED9, 0 },  // BoS100Fight 100 <- BoS304 0
		{ 0, 0x068D7B, 100, 0, 0x173ED9, 1 },  // BoS100Fight 100 <- BoS304 1
		{ 0, 0x068D7B, 100, 0, 0x173ED9, 2 },  // BoS100Fight 100 <- BoS304 2
		{ 0, 0x068D7B, 255, 0, 0x02BF20, 0 },  // BoS100Fight 255 <- BoS200 0
		{ 0, 0x068D7B, 255, 0, 0x02BF21, 1 },  // BoS100Fight 255 <- BoS201 1
		{ 0, 0x068D7B, 255, 0, 0x02BF21, 2 },  // BoS100Fight 255 <- BoS201 2
		{ 0, 0x068D7B, 255, 0, 0x02BF21, 3 },  // BoS100Fight 255 <- BoS201 3
		{ 0, 0x068D7B, 255, 0, 0x02BF21, 4 },  // BoS100Fight 255 <- BoS201 4
		{ 0, 0x068D7B, 255, 0, 0x04402C, 0 },  // BoS100Fight 255 <- BoSM02 0
		{ 0, 0x068D7B, 255, 0, 0x04402C, 1 },  // BoS100Fight 255 <- BoSM02 1
		{ 0, 0x068D7B, 255, 0, 0x04402C, 2 },  // BoS100Fight 255 <- BoSM02 2
		{ 0, 0x068D7B, 255, 0, 0x04402C, 3 },  // BoS100Fight 255 <- BoSM02 3
		{ 0, 0x068D7B, 255, 0, 0x04402C, 4 },  // BoS100Fight 255 <- BoSM02 4
		{ 0, 0x068D7B, 255, 0, 0x04402C, 5 },  // BoS100Fight 255 <- BoSM02 5
		{ 0, 0x068D7B, 255, 0, 0x04402C, 6 },  // BoS100Fight 255 <- BoSM02 6
		{ 0, 0x068D7B, 255, 0, 0x04402C, 7 },  // BoS100Fight 255 <- BoSM02 7
		{ 0, 0x068D7B, 255, 0, 0x04402C, 8 },  // BoS100Fight 255 <- BoSM02 8
		{ 0, 0x068D7B, 255, 0, 0x04402C, 9 },  // BoS100Fight 255 <- BoSM02 9
		{ 0, 0x068D7B, 255, 0, 0x0537FC, 0 },  // BoS100Fight 255 <- BoS201B 0
		{ 0, 0x068D7B, 255, 0, 0x0537FF, 1 },  // BoS100Fight 255 <- BoS202 1
		{ 0, 0x068D7B, 255, 0, 0x0537FF, 2 },  // BoS100Fight 255 <- BoS202 2
		{ 0, 0x068D7B, 255, 0, 0x06F5C1, 0 },  // BoS100Fight 255 <- BoS101 0
		{ 0, 0x068D7B, 255, 0, 0x06F5C1, 1 },  // BoS100Fight 255 <- BoS101 1
		{ 0, 0x068D7B, 255, 0, 0x06F5C1, 2 },  // BoS100Fight 255 <- BoS101 2
		{ 0, 0x068D7B, 255, 0, 0x0ADCE5, 0 },  // BoS100Fight 255 <- BoSM04 0
		{ 0, 0x068D7B, 255, 0, 0x0ADCE5, 1 },  // BoS100Fight 255 <- BoSM04 1
		{ 0, 0x068D7B, 255, 0, 0x0ADCE5, 2 },  // BoS100Fight 255 <- BoSM04 2
		{ 0, 0x068D7B, 255, 0, 0x0ADCE5, 3 },  // BoS100Fight 255 <- BoSM04 3
		{ 0, 0x068D7B, 255, 0, 0x0ADCE5, 4 },  // BoS100Fight 255 <- BoSM04 4
		{ 0, 0x068D7B, 255, 0, 0x0B1D79, 0 },  // BoS100Fight 255 <- BoSM01 0
		{ 0, 0x068D7B, 255, 0, 0x0B1D79, 1 },  // BoS100Fight 255 <- BoSM01 1
		{ 0, 0x068D7B, 255, 0, 0x0B9F9D, 0 },  // BoS100Fight 255 <- BoS302 0
		{ 0, 0x068D7B, 255, 0, 0x0B9F9D, 1 },  // BoS100Fight 255 <- BoS302 1
		{ 0, 0x068D7B, 255, 0, 0x0B9F9D, 2 },  // BoS100Fight 255 <- BoS302 2
		{ 0, 0x068D7B, 255, 0, 0x0DFB3C, 0 },  // BoS100Fight 255 <- MinDestBoS 0
		{ 0, 0x068D7B, 255, 0, 0x0FDC8C, 0 },  // BoS100Fight 255 <- BoS303 0
		{ 0, 0x068D7B, 255, 0, 0x0FDC8C, 1 },  // BoS100Fight 255 <- BoS303 1
		{ 0, 0x068D7B, 255, 0, 0x0FDC8C, 2 },  // BoS100Fight 255 <- BoS303 2
		{ 0, 0x068D7B, 255, 0, 0x0FDC8C, 3 },  // BoS100Fight 255 <- BoS303 3
		{ 0, 0x068D7B, 255, 0, 0x107A1C, 0 },  // BoS100Fight 255 <- BoS302B 0
		{ 0, 0x068D7B, 255, 0, 0x142EDC, 0 },  // BoS100Fight 255 <- BoSM00 0
		{ 0, 0x068D7B, 255, 0, 0x142FD3, 20 },  // BoS100Fight 255 <- RR304 20
		{ 0, 0x068D7B, 255, 0, 0x142FD3, 25 },  // BoS100Fight 255 <- RR304 25
		{ 0, 0x068D7B, 255, 0, 0x173ED9, 0 },  // BoS100Fight 255 <- BoS304 0
		{ 0, 0x068D7B, 255, 0, 0x173ED9, 1 },  // BoS100Fight 255 <- BoS304 1
		{ 0, 0x068D7B, 255, 0, 0x173ED9, 2 },  // BoS100Fight 255 <- BoS304 2
		{ 0, 0x06B500, 10, 0, 0x0229EA, 1 },  // MQ204 10 <- MQ203 1
		{ 0, 0x06B500, 10, 0, 0x0229EA, 2 },  // MQ204 10 <- MQ203 2
		{ 0, 0x06B500, 10, 0, 0x0229EA, 3 },  // MQ204 10 <- MQ203 3
		{ 0, 0x06B500, 10, 0, 0x0229EA, 4 },  // MQ204 10 <- MQ203 4
		{ 0, 0x06B500, 10, 0, 0x0229EA, 5 },  // MQ204 10 <- MQ203 5
		{ 0, 0x06B500, 10, 0, 0x0229EA, 6 },  // MQ204 10 <- MQ203 6
		{ 0, 0x06B500, 10, 0, 0x0229EA, 7 },  // MQ204 10 <- MQ203 7
		{ 0, 0x06B500, 10, 0, 0x0229EA, 8 },  // MQ204 10 <- MQ203 8
		{ 0, 0x06B500, 10, 0, 0x06B500, 0 },  // MQ204 10 <- MQ204 0
		{ 0, 0x06D41F, 500, 0, 0x0229E9, 0 },  // MQ201Piper 500 <- MQ202 0
		{ 0, 0x06D41F, 500, 0, 0x0229EA, 0 },  // MQ201Piper 500 <- MQ203 0
		{ 0, 0x06D646, 0, 0, 0x06D646, 1 },  // DN084 0 <- DN084 1
		{ 0, 0x06D646, 0, 0, 0x06D646, 2 },  // DN084 0 <- DN084 2
		{ 0, 0x06D646, 0, 0, 0x06D646, 3 },  // DN084 0 <- DN084 3
		{ 0, 0x06D646, 0, 0, 0x06D646, 4 },  // DN084 0 <- DN084 4
		{ 0, 0x06D646, 0, 0, 0x06D646, 5 },  // DN084 0 <- DN084 5
		{ 0, 0x06D646, 0, 0, 0x06D646, 6 },  // DN084 0 <- DN084 6
		{ 0, 0x06D646, 0, 0, 0x06D646, 7 },  // DN084 0 <- DN084 7
		{ 0, 0x06D646, 0, 0, 0x06D646, 8 },  // DN084 0 <- DN084 8
		{ 0, 0x06D646, 0, 0, 0x06D646, 9 },  // DN084 0 <- DN084 9
		{ 0, 0x06D646, 0, 0, 0x0FDC8C, 2 },  // DN084 0 <- BoS303 2
		{ 0, 0x06D646, 10, 0, 0x0229EE, 2 },  // DN084 10 <- MQ302 2
		{ 0, 0x06D646, 10, 0, 0x043275, 1 },  // DN084 10 <- RR303 1
		{ 0, 0x06D646, 10, 0, 0x06D646, 1 },  // DN084 10 <- DN084 1
		{ 0, 0x06D646, 10, 0, 0x06D646, 2 },  // DN084 10 <- DN084 2
		{ 0, 0x06D646, 10, 0, 0x06D646, 3 },  // DN084 10 <- DN084 3
		{ 0, 0x06D646, 10, 0, 0x06D646, 4 },  // DN084 10 <- DN084 4
		{ 0, 0x06D646, 10, 0, 0x06D646, 5 },  // DN084 10 <- DN084 5
		{ 0, 0x06D646, 10, 0, 0x06D646, 6 },  // DN084 10 <- DN084 6
		{ 0, 0x06D646, 10, 0, 0x06D646, 7 },  // DN084 10 <- DN084 7
		{ 0, 0x06D646, 10, 0, 0x06D646, 8 },  // DN084 10 <- DN084 8
		{ 0, 0x06D646, 10, 0, 0x06D646, 9 },  // DN084 10 <- DN084 9
		{ 0, 0x06D646, 10, 0, 0x0DDFDB, 0 },  // DN084 10 <- Min301 0
		{ 0, 0x06D646, 10, 0, 0x0DDFDB, 1 },  // DN084 10 <- Min301 1
		{ 0, 0x06D646, 10, 0, 0x0DFB3C, 0 },  // DN084 10 <- MinDestBoS 0
		{ 0, 0x06D646, 10, 0, 0x0FDC8C, 1 },  // DN084 10 <- BoS303 1
		{ 0, 0x06D646, 10, 0, 0x0FDC8C, 2 },  // DN084 10 <- BoS303 2
		{ 0, 0x06D646, 10, 0, 0x0FDC8C, 3 },  // DN084 10 <- BoS303 3
		{ 0, 0x06D646, 10, 0, 0x142FD3, 1 },  // DN084 10 <- RR304 1
		{ 0, 0x06D646, 10, 0, 0x142FD3, 20 },  // DN084 10 <- RR304 20
		{ 0, 0x06D646, 10, 0, 0x142FD3, 25 },  // DN084 10 <- RR304 25
		{ 0, 0x06D646, 10, 0, 0x142FD3, 30 },  // DN084 10 <- RR304 30
		{ 0, 0x06D646, 10, 0, 0x173ED9, 0 },  // DN084 10 <- BoS304 0
		{ 0, 0x06D646, 10, 0, 0x173ED9, 1 },  // DN084 10 <- BoS304 1
		{ 0, 0x06D646, 10, 0, 0x173ED9, 2 },  // DN084 10 <- BoS304 2
		{ 0, 0x06D646, 10, 0, 0x174029, 0 },  // DN084 10 <- Inst307Fight 0
		{ 0, 0x06D646, 10, 0, 0x174029, 1 },  // DN084 10 <- Inst307Fight 1
		{ 0, 0x06D646, 10, 0, 0x174029, 2 },  // DN084 10 <- Inst307Fight 2
		{ 0, 0x06D646, 10, 0, 0x174029, 3 },  // DN084 10 <- Inst307Fight 3
		{ 0, 0x06D646, 10, 0, 0x174029, 4 },  // DN084 10 <- Inst307Fight 4
		{ 0, 0x06D646, 10, 0, 0x174029, 5 },  // DN084 10 <- Inst307Fight 5
		{ 0, 0x06D646, 10, 0, 0x174029, 6 },  // DN084 10 <- Inst307Fight 6
		{ 0, 0x06D646, 10, 0, 0x174029, 7 },  // DN084 10 <- Inst307Fight 7
		{ 0, 0x06D646, 10, 0, 0x174029, 8 },  // DN084 10 <- Inst307Fight 8
		{ 0, 0x06D646, 13, 0, 0x043275, 1 },  // DN084 13 <- RR303 1
		{ 0, 0x06D646, 13, 0, 0x06D646, 2 },  // DN084 13 <- DN084 2
		{ 0, 0x06D646, 13, 0, 0x06D646, 4 },  // DN084 13 <- DN084 4
		{ 0, 0x06D646, 13, 0, 0x06D646, 6 },  // DN084 13 <- DN084 6
		{ 0, 0x06D646, 13, 0, 0x06D646, 8 },  // DN084 13 <- DN084 8
		{ 0, 0x06D646, 13, 0, 0x142FD3, 1 },  // DN084 13 <- RR304 1
		{ 0, 0x06D646, 13, 0, 0x142FD3, 20 },  // DN084 13 <- RR304 20
		{ 0, 0x06D646, 13, 0, 0x142FD3, 25 },  // DN084 13 <- RR304 25
		{ 0, 0x06D646, 13, 0, 0x142FD3, 30 },  // DN084 13 <- RR304 30
		{ 0, 0x06D646, 13, 0, 0x174029, 0 },  // DN084 13 <- Inst307Fight 0
		{ 0, 0x06D646, 13, 0, 0x174029, 1 },  // DN084 13 <- Inst307Fight 1
		{ 0, 0x06D646, 13, 0, 0x174029, 2 },  // DN084 13 <- Inst307Fight 2
		{ 0, 0x06D646, 13, 0, 0x174029, 3 },  // DN084 13 <- Inst307Fight 3
		{ 0, 0x06D646, 13, 0, 0x174029, 4 },  // DN084 13 <- Inst307Fight 4
		{ 0, 0x06D646, 13, 0, 0x174029, 5 },  // DN084 13 <- Inst307Fight 5
		{ 0, 0x06D646, 13, 0, 0x174029, 6 },  // DN084 13 <- Inst307Fight 6
		{ 0, 0x06D646, 13, 0, 0x174029, 7 },  // DN084 13 <- Inst307Fight 7
		{ 0, 0x06D646, 13, 0, 0x174029, 8 },  // DN084 13 <- Inst307Fight 8
		{ 0, 0x06D646, 14, 0, 0x0229EE, 2 },  // DN084 14 <- MQ302 2
		{ 0, 0x06D646, 14, 0, 0x043275, 1 },  // DN084 14 <- RR303 1
		{ 0, 0x06D646, 14, 0, 0x06D646, 1 },  // DN084 14 <- DN084 1
		{ 0, 0x06D646, 14, 0, 0x06D646, 2 },  // DN084 14 <- DN084 2
		{ 0, 0x06D646, 14, 0, 0x06D646, 3 },  // DN084 14 <- DN084 3
		{ 0, 0x06D646, 14, 0, 0x06D646, 4 },  // DN084 14 <- DN084 4
		{ 0, 0x06D646, 14, 0, 0x06D646, 5 },  // DN084 14 <- DN084 5
		{ 0, 0x06D646, 14, 0, 0x06D646, 6 },  // DN084 14 <- DN084 6
		{ 0, 0x06D646, 14, 0, 0x06D646, 7 },  // DN084 14 <- DN084 7
		{ 0, 0x06D646, 14, 0, 0x06D646, 8 },  // DN084 14 <- DN084 8
		{ 0, 0x06D646, 14, 0, 0x06D646, 9 },  // DN084 14 <- DN084 9
		{ 0, 0x06D646, 14, 0, 0x0DDFDB, 0 },  // DN084 14 <- Min301 0
		{ 0, 0x06D646, 14, 0, 0x0DDFDB, 1 },  // DN084 14 <- Min301 1
		{ 0, 0x06D646, 14, 0, 0x0DFB3C, 0 },  // DN084 14 <- MinDestBoS 0
		{ 0, 0x06D646, 14, 0, 0x0FDC8C, 1 },  // DN084 14 <- BoS303 1
		{ 0, 0x06D646, 14, 0, 0x0FDC8C, 2 },  // DN084 14 <- BoS303 2
		{ 0, 0x06D646, 14, 0, 0x142FD3, 1 },  // DN084 14 <- RR304 1
		{ 0, 0x06D646, 14, 0, 0x142FD3, 20 },  // DN084 14 <- RR304 20
		{ 0, 0x06D646, 14, 0, 0x142FD3, 25 },  // DN084 14 <- RR304 25
		{ 0, 0x06D646, 14, 0, 0x142FD3, 30 },  // DN084 14 <- RR304 30
		{ 0, 0x06D646, 14, 0, 0x173ED9, 0 },  // DN084 14 <- BoS304 0
		{ 0, 0x06D646, 14, 0, 0x173ED9, 1 },  // DN084 14 <- BoS304 1
		{ 0, 0x06D646, 14, 0, 0x173ED9, 2 },  // DN084 14 <- BoS304 2
		{ 0, 0x06D646, 14, 0, 0x174029, 0 },  // DN084 14 <- Inst307Fight 0
		{ 0, 0x06D646, 14, 0, 0x174029, 1 },  // DN084 14 <- Inst307Fight 1
		{ 0, 0x06D646, 14, 0, 0x174029, 2 },  // DN084 14 <- Inst307Fight 2
		{ 0, 0x06D646, 14, 0, 0x174029, 3 },  // DN084 14 <- Inst307Fight 3
		{ 0, 0x06D646, 14, 0, 0x174029, 4 },  // DN084 14 <- Inst307Fight 4
		{ 0, 0x06D646, 14, 0, 0x174029, 5 },  // DN084 14 <- Inst307Fight 5
		{ 0, 0x06D646, 14, 0, 0x174029, 6 },  // DN084 14 <- Inst307Fight 6
		{ 0, 0x06D646, 14, 0, 0x174029, 7 },  // DN084 14 <- Inst307Fight 7
		{ 0, 0x06D646, 14, 0, 0x174029, 8 },  // DN084 14 <- Inst307Fight 8
		{ 0, 0x06D646, 20, 0, 0x06D646, 3 },  // DN084 20 <- DN084 3
		{ 0, 0x06D646, 20, 0, 0x06D646, 4 },  // DN084 20 <- DN084 4
		{ 0, 0x06D646, 20, 0, 0x06D646, 5 },  // DN084 20 <- DN084 5
		{ 0, 0x06D646, 20, 0, 0x06D646, 6 },  // DN084 20 <- DN084 6
		{ 0, 0x06D646, 20, 0, 0x06D646, 7 },  // DN084 20 <- DN084 7
		{ 0, 0x06D646, 20, 0, 0x06D646, 8 },  // DN084 20 <- DN084 8
		{ 0, 0x06D646, 20, 0, 0x06D646, 9 },  // DN084 20 <- DN084 9
		{ 0, 0x06D646, 20, 0, 0x0FDC8C, 2 },  // DN084 20 <- BoS303 2
		{ 0, 0x06D646, 100, 0, 0x06D646, 3 },  // DN084 100 <- DN084 3
		{ 0, 0x06D646, 100, 0, 0x06D646, 4 },  // DN084 100 <- DN084 4
		{ 0, 0x06D646, 100, 0, 0x06D646, 5 },  // DN084 100 <- DN084 5
		{ 0, 0x06D646, 100, 0, 0x06D646, 6 },  // DN084 100 <- DN084 6
		{ 0, 0x06D646, 100, 0, 0x06D646, 7 },  // DN084 100 <- DN084 7
		{ 0, 0x06D646, 100, 0, 0x06D646, 8 },  // DN084 100 <- DN084 8
		{ 0, 0x06D646, 100, 0, 0x06D646, 9 },  // DN084 100 <- DN084 9
		{ 0, 0x06D646, 100, 0, 0x0FDC8C, 2 },  // DN084 100 <- BoS303 2
		{ 0, 0x06D646, 110, 0, 0x06D646, 3 },  // DN084 110 <- DN084 3
		{ 0, 0x06D646, 110, 0, 0x06D646, 4 },  // DN084 110 <- DN084 4
		{ 0, 0x06D646, 110, 0, 0x06D646, 5 },  // DN084 110 <- DN084 5
		{ 0, 0x06D646, 110, 0, 0x06D646, 6 },  // DN084 110 <- DN084 6
		{ 0, 0x06D646, 110, 0, 0x06D646, 7 },  // DN084 110 <- DN084 7
		{ 0, 0x06D646, 110, 0, 0x06D646, 8 },  // DN084 110 <- DN084 8
		{ 0, 0x06D646, 110, 0, 0x06D646, 9 },  // DN084 110 <- DN084 9
		{ 0, 0x06D646, 110, 0, 0x0FDC8C, 2 },  // DN084 110 <- BoS303 2
		{ 0, 0x06D646, 120, 0, 0x06D646, 3 },  // DN084 120 <- DN084 3
		{ 0, 0x06D646, 120, 0, 0x06D646, 4 },  // DN084 120 <- DN084 4
		{ 0, 0x06D646, 120, 0, 0x06D646, 5 },  // DN084 120 <- DN084 5
		{ 0, 0x06D646, 120, 0, 0x06D646, 6 },  // DN084 120 <- DN084 6
		{ 0, 0x06D646, 120, 0, 0x06D646, 7 },  // DN084 120 <- DN084 7
		{ 0, 0x06D646, 120, 0, 0x06D646, 8 },  // DN084 120 <- DN084 8
		{ 0, 0x06D646, 120, 0, 0x06D646, 9 },  // DN084 120 <- DN084 9
		{ 0, 0x06D646, 120, 0, 0x0FDC8C, 2 },  // DN084 120 <- BoS303 2
		{ 0, 0x06D646, 200, 0, 0x06D646, 4 },  // DN084 200 <- DN084 4
		{ 0, 0x06D646, 200, 0, 0x06D646, 5 },  // DN084 200 <- DN084 5
		{ 0, 0x06D646, 200, 0, 0x06D646, 6 },  // DN084 200 <- DN084 6
		{ 0, 0x06D646, 200, 0, 0x06D646, 7 },  // DN084 200 <- DN084 7
		{ 0, 0x06D646, 200, 0, 0x06D646, 8 },  // DN084 200 <- DN084 8
		{ 0, 0x06D646, 220, 0, 0x06D646, 5 },  // DN084 220 <- DN084 5
		{ 0, 0x06D646, 220, 0, 0x06D646, 6 },  // DN084 220 <- DN084 6
		{ 0, 0x06D646, 220, 0, 0x06D646, 7 },  // DN084 220 <- DN084 7
		{ 0, 0x06D646, 220, 0, 0x06D646, 8 },  // DN084 220 <- DN084 8
		{ 0, 0x06D646, 229, 0, 0x06D646, 4 },  // DN084 229 <- DN084 4
		{ 0, 0x06D646, 260, 0, 0x06D646, 5 },  // DN084 260 <- DN084 5
		{ 0, 0x06D646, 260, 0, 0x06D646, 6 },  // DN084 260 <- DN084 6
		{ 0, 0x06D646, 260, 0, 0x06D646, 7 },  // DN084 260 <- DN084 7
		{ 0, 0x06D646, 260, 0, 0x06D646, 8 },  // DN084 260 <- DN084 8
		{ 0, 0x06D646, 280, 0, 0x06D646, 5 },  // DN084 280 <- DN084 5
		{ 0, 0x06D646, 280, 0, 0x06D646, 6 },  // DN084 280 <- DN084 6
		{ 0, 0x06D646, 280, 0, 0x06D646, 7 },  // DN084 280 <- DN084 7
		{ 0, 0x06D646, 280, 0, 0x06D646, 8 },  // DN084 280 <- DN084 8
		{ 0, 0x06D646, 290, 0, 0x06D646, 7 },  // DN084 290 <- DN084 7
		{ 0, 0x06D646, 290, 0, 0x06D646, 8 },  // DN084 290 <- DN084 8
		{ 0, 0x06D646, 300, 0, 0x06D646, 7 },  // DN084 300 <- DN084 7
		{ 0, 0x06D646, 300, 0, 0x06D646, 8 },  // DN084 300 <- DN084 8
		{ 0, 0x06D646, 310, 0, 0x06D646, 7 },  // DN084 310 <- DN084 7
		{ 0, 0x06D646, 310, 0, 0x06D646, 8 },  // DN084 310 <- DN084 8
		{ 0, 0x06D646, 320, 0, 0x06D646, 7 },  // DN084 320 <- DN084 7
		{ 0, 0x06D646, 320, 0, 0x06D646, 8 },  // DN084 320 <- DN084 8
		{ 0, 0x06D646, 360, 0, 0x06D646, 7 },  // DN084 360 <- DN084 7
		{ 0, 0x06D646, 360, 0, 0x06D646, 8 },  // DN084 360 <- DN084 8
		{ 0, 0x06D646, 370, 0, 0x06D646, 7 },  // DN084 370 <- DN084 7
		{ 0, 0x06D646, 370, 0, 0x06D646, 8 },  // DN084 370 <- DN084 8
		{ 0, 0x06D646, 372, 0, 0x06D646, 7 },  // DN084 372 <- DN084 7
		{ 0, 0x06D646, 372, 0, 0x06D646, 8 },  // DN084 372 <- DN084 8
		{ 0, 0x06D646, 390, 0, 0x06D646, 7 },  // DN084 390 <- DN084 7
		{ 0, 0x06D646, 390, 0, 0x06D646, 8 },  // DN084 390 <- DN084 8
		{ 0, 0x06D646, 391, 0, 0x06D646, 7 },  // DN084 391 <- DN084 7
		{ 0, 0x06D646, 391, 0, 0x06D646, 8 },  // DN084 391 <- DN084 8
		{ 0, 0x06D646, 399, 0, 0x06D646, 7 },  // DN084 399 <- DN084 7
		{ 0, 0x06D646, 399, 0, 0x06D646, 8 },  // DN084 399 <- DN084 8
		{ 0, 0x06F08A, 10, 0, 0x02BF20, 0 },  // DN130 10 <- BoS200 0
		{ 0, 0x06F08A, 10, 0, 0x02BF21, 1 },  // DN130 10 <- BoS201 1
		{ 0, 0x06F08A, 10, 0, 0x02BF21, 2 },  // DN130 10 <- BoS201 2
		{ 0, 0x06F08A, 10, 0, 0x02BF21, 3 },  // DN130 10 <- BoS201 3
		{ 0, 0x06F08A, 10, 0, 0x02BF21, 4 },  // DN130 10 <- BoS201 4
		{ 0, 0x06F08A, 10, 0, 0x043275, 1 },  // DN130 10 <- RR303 1
		{ 0, 0x06F08A, 10, 0, 0x04402C, 0 },  // DN130 10 <- BoSM02 0
		{ 0, 0x06F08A, 10, 0, 0x04402C, 1 },  // DN130 10 <- BoSM02 1
		{ 0, 0x06F08A, 10, 0, 0x04402C, 2 },  // DN130 10 <- BoSM02 2
		{ 0, 0x06F08A, 10, 0, 0x04402C, 3 },  // DN130 10 <- BoSM02 3
		{ 0, 0x06F08A, 10, 0, 0x04402C, 4 },  // DN130 10 <- BoSM02 4
		{ 0, 0x06F08A, 10, 0, 0x04402C, 5 },  // DN130 10 <- BoSM02 5
		{ 0, 0x06F08A, 10, 0, 0x04402C, 6 },  // DN130 10 <- BoSM02 6
		{ 0, 0x06F08A, 10, 0, 0x04402C, 7 },  // DN130 10 <- BoSM02 7
		{ 0, 0x06F08A, 10, 0, 0x04402C, 8 },  // DN130 10 <- BoSM02 8
		{ 0, 0x06F08A, 10, 0, 0x04402C, 9 },  // DN130 10 <- BoSM02 9
		{ 0, 0x06F08A, 10, 0, 0x0537FC, 0 },  // DN130 10 <- BoS201B 0
		{ 0, 0x06F08A, 10, 0, 0x0537FF, 1 },  // DN130 10 <- BoS202 1
		{ 0, 0x06F08A, 10, 0, 0x0537FF, 2 },  // DN130 10 <- BoS202 2
		{ 0, 0x06F08A, 10, 0, 0x06D646, 2 },  // DN130 10 <- DN084 2
		{ 0, 0x06F08A, 10, 0, 0x06D646, 4 },  // DN130 10 <- DN084 4
		{ 0, 0x06F08A, 10, 0, 0x06D646, 6 },  // DN130 10 <- DN084 6
		{ 0, 0x06F08A, 10, 0, 0x06D646, 8 },  // DN130 10 <- DN084 8
		{ 0, 0x06F08A, 10, 0, 0x06F5C1, 0 },  // DN130 10 <- BoS101 0
		{ 0, 0x06F08A, 10, 0, 0x06F5C1, 1 },  // DN130 10 <- BoS101 1
		{ 0, 0x06F08A, 10, 0, 0x06F5C1, 2 },  // DN130 10 <- BoS101 2
		{ 0, 0x06F08A, 10, 0, 0x0ADCE5, 0 },  // DN130 10 <- BoSM04 0
		{ 0, 0x06F08A, 10, 0, 0x0ADCE5, 1 },  // DN130 10 <- BoSM04 1
		{ 0, 0x06F08A, 10, 0, 0x0ADCE5, 2 },  // DN130 10 <- BoSM04 2
		{ 0, 0x06F08A, 10, 0, 0x0ADCE5, 3 },  // DN130 10 <- BoSM04 3
		{ 0, 0x06F08A, 10, 0, 0x0ADCE5, 4 },  // DN130 10 <- BoSM04 4
		{ 0, 0x06F08A, 10, 0, 0x0B1D79, 0 },  // DN130 10 <- BoSM01 0
		{ 0, 0x06F08A, 10, 0, 0x0B1D79, 1 },  // DN130 10 <- BoSM01 1
		{ 0, 0x06F08A, 10, 0, 0x0B9F9D, 0 },  // DN130 10 <- BoS302 0
		{ 0, 0x06F08A, 10, 0, 0x0B9F9D, 1 },  // DN130 10 <- BoS302 1
		{ 0, 0x06F08A, 10, 0, 0x0B9F9D, 2 },  // DN130 10 <- BoS302 2
		{ 0, 0x06F08A, 10, 0, 0x0DFB3C, 0 },  // DN130 10 <- MinDestBoS 0
		{ 0, 0x06F08A, 10, 0, 0x0FDC8C, 0 },  // DN130 10 <- BoS303 0
		{ 0, 0x06F08A, 10, 0, 0x0FDC8C, 1 },  // DN130 10 <- BoS303 1
		{ 0, 0x06F08A, 10, 0, 0x0FDC8C, 2 },  // DN130 10 <- BoS303 2
		{ 0, 0x06F08A, 10, 0, 0x0FDC8C, 3 },  // DN130 10 <- BoS303 3
		{ 0, 0x06F08A, 10, 0, 0x107A1C, 0 },  // DN130 10 <- BoS302B 0
		{ 0, 0x06F08A, 10, 0, 0x142EDC, 0 },  // DN130 10 <- BoSM00 0
		{ 0, 0x06F08A, 10, 0, 0x142FD3, 1 },  // DN130 10 <- RR304 1
		{ 0, 0x06F08A, 10, 0, 0x142FD3, 20 },  // DN130 10 <- RR304 20
		{ 0, 0x06F08A, 10, 0, 0x142FD3, 25 },  // DN130 10 <- RR304 25
		{ 0, 0x06F08A, 10, 0, 0x142FD3, 30 },  // DN130 10 <- RR304 30
		{ 0, 0x06F08A, 10, 0, 0x173ED9, 0 },  // DN130 10 <- BoS304 0
		{ 0, 0x06F08A, 10, 0, 0x173ED9, 1 },  // DN130 10 <- BoS304 1
		{ 0, 0x06F08A, 10, 0, 0x173ED9, 2 },  // DN130 10 <- BoS304 2
		{ 0, 0x06F08A, 10, 0, 0x174029, 0 },  // DN130 10 <- Inst307Fight 0
		{ 0, 0x06F08A, 10, 0, 0x174029, 1 },  // DN130 10 <- Inst307Fight 1
		{ 0, 0x06F08A, 10, 0, 0x174029, 2 },  // DN130 10 <- Inst307Fight 2
		{ 0, 0x06F08A, 10, 0, 0x174029, 3 },  // DN130 10 <- Inst307Fight 3
		{ 0, 0x06F08A, 10, 0, 0x174029, 4 },  // DN130 10 <- Inst307Fight 4
		{ 0, 0x06F08A, 10, 0, 0x174029, 5 },  // DN130 10 <- Inst307Fight 5
		{ 0, 0x06F08A, 10, 0, 0x174029, 6 },  // DN130 10 <- Inst307Fight 6
		{ 0, 0x06F08A, 10, 0, 0x174029, 7 },  // DN130 10 <- Inst307Fight 7
		{ 0, 0x06F08A, 10, 0, 0x174029, 8 },  // DN130 10 <- Inst307Fight 8
		{ 0, 0x06F08A, 11, 0, 0x043275, 1 },  // DN130 11 <- RR303 1
		{ 0, 0x06F08A, 11, 0, 0x06D646, 2 },  // DN130 11 <- DN084 2
		{ 0, 0x06F08A, 11, 0, 0x06D646, 4 },  // DN130 11 <- DN084 4
		{ 0, 0x06F08A, 11, 0, 0x06D646, 6 },  // DN130 11 <- DN084 6
		{ 0, 0x06F08A, 11, 0, 0x06D646, 8 },  // DN130 11 <- DN084 8
		{ 0, 0x06F08A, 11, 0, 0x142FD3, 1 },  // DN130 11 <- RR304 1
		{ 0, 0x06F08A, 11, 0, 0x142FD3, 20 },  // DN130 11 <- RR304 20
		{ 0, 0x06F08A, 11, 0, 0x142FD3, 25 },  // DN130 11 <- RR304 25
		{ 0, 0x06F08A, 11, 0, 0x142FD3, 30 },  // DN130 11 <- RR304 30
		{ 0, 0x06F08A, 11, 0, 0x174029, 0 },  // DN130 11 <- Inst307Fight 0
		{ 0, 0x06F08A, 11, 0, 0x174029, 1 },  // DN130 11 <- Inst307Fight 1
		{ 0, 0x06F08A, 11, 0, 0x174029, 2 },  // DN130 11 <- Inst307Fight 2
		{ 0, 0x06F08A, 11, 0, 0x174029, 3 },  // DN130 11 <- Inst307Fight 3
		{ 0, 0x06F08A, 11, 0, 0x174029, 4 },  // DN130 11 <- Inst307Fight 4
		{ 0, 0x06F08A, 11, 0, 0x174029, 5 },  // DN130 11 <- Inst307Fight 5
		{ 0, 0x06F08A, 11, 0, 0x174029, 6 },  // DN130 11 <- Inst307Fight 6
		{ 0, 0x06F08A, 11, 0, 0x174029, 7 },  // DN130 11 <- Inst307Fight 7
		{ 0, 0x06F08A, 11, 0, 0x174029, 8 },  // DN130 11 <- Inst307Fight 8
		{ 0, 0x06F08A, 20, 0, 0x02BF20, 0 },  // DN130 20 <- BoS200 0
		{ 0, 0x06F08A, 20, 0, 0x02BF21, 1 },  // DN130 20 <- BoS201 1
		{ 0, 0x06F08A, 20, 0, 0x02BF21, 2 },  // DN130 20 <- BoS201 2
		{ 0, 0x06F08A, 20, 0, 0x02BF21, 3 },  // DN130 20 <- BoS201 3
		{ 0, 0x06F08A, 20, 0, 0x02BF21, 4 },  // DN130 20 <- BoS201 4
		{ 0, 0x06F08A, 20, 0, 0x04402C, 0 },  // DN130 20 <- BoSM02 0
		{ 0, 0x06F08A, 20, 0, 0x04402C, 1 },  // DN130 20 <- BoSM02 1
		{ 0, 0x06F08A, 20, 0, 0x04402C, 2 },  // DN130 20 <- BoSM02 2
		{ 0, 0x06F08A, 20, 0, 0x04402C, 3 },  // DN130 20 <- BoSM02 3
		{ 0, 0x06F08A, 20, 0, 0x04402C, 4 },  // DN130 20 <- BoSM02 4
		{ 0, 0x06F08A, 20, 0, 0x04402C, 5 },  // DN130 20 <- BoSM02 5
		{ 0, 0x06F08A, 20, 0, 0x04402C, 6 },  // DN130 20 <- BoSM02 6
		{ 0, 0x06F08A, 20, 0, 0x04402C, 7 },  // DN130 20 <- BoSM02 7
		{ 0, 0x06F08A, 20, 0, 0x04402C, 8 },  // DN130 20 <- BoSM02 8
		{ 0, 0x06F08A, 20, 0, 0x04402C, 9 },  // DN130 20 <- BoSM02 9
		{ 0, 0x06F08A, 20, 0, 0x0537FC, 0 },  // DN130 20 <- BoS201B 0
		{ 0, 0x06F08A, 20, 0, 0x0537FF, 1 },  // DN130 20 <- BoS202 1
		{ 0, 0x06F08A, 20, 0, 0x0537FF, 2 },  // DN130 20 <- BoS202 2
		{ 0, 0x06F08A, 20, 0, 0x06F5C1, 0 },  // DN130 20 <- BoS101 0
		{ 0, 0x06F08A, 20, 0, 0x06F5C1, 1 },  // DN130 20 <- BoS101 1
		{ 0, 0x06F08A, 20, 0, 0x06F5C1, 2 },  // DN130 20 <- BoS101 2
		{ 0, 0x06F08A, 20, 0, 0x0ADCE5, 0 },  // DN130 20 <- BoSM04 0
		{ 0, 0x06F08A, 20, 0, 0x0ADCE5, 1 },  // DN130 20 <- BoSM04 1
		{ 0, 0x06F08A, 20, 0, 0x0ADCE5, 2 },  // DN130 20 <- BoSM04 2
		{ 0, 0x06F08A, 20, 0, 0x0ADCE5, 3 },  // DN130 20 <- BoSM04 3
		{ 0, 0x06F08A, 20, 0, 0x0ADCE5, 4 },  // DN130 20 <- BoSM04 4
		{ 0, 0x06F08A, 20, 0, 0x0B1D79, 0 },  // DN130 20 <- BoSM01 0
		{ 0, 0x06F08A, 20, 0, 0x0B1D79, 1 },  // DN130 20 <- BoSM01 1
		{ 0, 0x06F08A, 20, 0, 0x0B9F9D, 0 },  // DN130 20 <- BoS302 0
		{ 0, 0x06F08A, 20, 0, 0x0B9F9D, 1 },  // DN130 20 <- BoS302 1
		{ 0, 0x06F08A, 20, 0, 0x0B9F9D, 2 },  // DN130 20 <- BoS302 2
		{ 0, 0x06F08A, 20, 0, 0x0DFB3C, 0 },  // DN130 20 <- MinDestBoS 0
		{ 0, 0x06F08A, 20, 0, 0x0FDC8C, 0 },  // DN130 20 <- BoS303 0
		{ 0, 0x06F08A, 20, 0, 0x0FDC8C, 1 },  // DN130 20 <- BoS303 1
		{ 0, 0x06F08A, 20, 0, 0x0FDC8C, 2 },  // DN130 20 <- BoS303 2
		{ 0, 0x06F08A, 20, 0, 0x0FDC8C, 3 },  // DN130 20 <- BoS303 3
		{ 0, 0x06F08A, 20, 0, 0x107A1C, 0 },  // DN130 20 <- BoS302B 0
		{ 0, 0x06F08A, 20, 0, 0x142EDC, 0 },  // DN130 20 <- BoSM00 0
		{ 0, 0x06F08A, 20, 0, 0x142FD3, 20 },  // DN130 20 <- RR304 20
		{ 0, 0x06F08A, 20, 0, 0x142FD3, 25 },  // DN130 20 <- RR304 25
		{ 0, 0x06F08A, 20, 0, 0x173ED9, 0 },  // DN130 20 <- BoS304 0
		{ 0, 0x06F08A, 20, 0, 0x173ED9, 1 },  // DN130 20 <- BoS304 1
		{ 0, 0x06F08A, 20, 0, 0x173ED9, 2 },  // DN130 20 <- BoS304 2
		{ 0, 0x06F08A, 30, 0, 0x02BF20, 0 },  // DN130 30 <- BoS200 0
		{ 0, 0x06F08A, 30, 0, 0x02BF21, 3 },  // DN130 30 <- BoS201 3
		{ 0, 0x06F08A, 30, 0, 0x02BF21, 4 },  // DN130 30 <- BoS201 4
		{ 0, 0x06F08A, 30, 0, 0x0ADCE5, 0 },  // DN130 30 <- BoSM04 0
		{ 0, 0x06F08A, 30, 0, 0x0ADCE5, 1 },  // DN130 30 <- BoSM04 1
		{ 0, 0x06F08A, 30, 0, 0x0ADCE5, 2 },  // DN130 30 <- BoSM04 2
		{ 0, 0x06F08A, 30, 0, 0x0ADCE5, 3 },  // DN130 30 <- BoSM04 3
		{ 0, 0x06F08A, 30, 0, 0x0ADCE5, 4 },  // DN130 30 <- BoSM04 4
		{ 0, 0x06F08A, 30, 0, 0x0DFB3C, 0 },  // DN130 30 <- MinDestBoS 0
		{ 0, 0x06F08A, 30, 0, 0x142FD3, 20 },  // DN130 30 <- RR304 20
		{ 0, 0x06F08A, 30, 0, 0x142FD3, 25 },  // DN130 30 <- RR304 25
		{ 0, 0x06F08A, 40, 0, 0x02BF21, 3 },  // DN130 40 <- BoS201 3
		{ 0, 0x06F08A, 40, 0, 0x02BF21, 4 },  // DN130 40 <- BoS201 4
		{ 0, 0x06F08A, 40, 0, 0x0ADCE5, 0 },  // DN130 40 <- BoSM04 0
		{ 0, 0x06F08A, 40, 0, 0x0ADCE5, 1 },  // DN130 40 <- BoSM04 1
		{ 0, 0x06F08A, 40, 0, 0x0ADCE5, 2 },  // DN130 40 <- BoSM04 2
		{ 0, 0x06F08A, 40, 0, 0x0ADCE5, 3 },  // DN130 40 <- BoSM04 3
		{ 0, 0x06F08A, 40, 0, 0x0ADCE5, 4 },  // DN130 40 <- BoSM04 4
		{ 0, 0x06F08A, 40, 0, 0x0DFB3C, 0 },  // DN130 40 <- MinDestBoS 0
		{ 0, 0x06F08A, 40, 0, 0x142FD3, 20 },  // DN130 40 <- RR304 20
		{ 0, 0x06F08A, 40, 0, 0x142FD3, 25 },  // DN130 40 <- RR304 25
		{ 0, 0x06F08A, 50, 0, 0x02BF21, 3 },  // DN130 50 <- BoS201 3
		{ 0, 0x06F08A, 50, 0, 0x02BF21, 4 },  // DN130 50 <- BoS201 4
		{ 0, 0x06F08A, 50, 0, 0x0ADCE5, 0 },  // DN130 50 <- BoSM04 0
		{ 0, 0x06F08A, 50, 0, 0x0ADCE5, 1 },  // DN130 50 <- BoSM04 1
		{ 0, 0x06F08A, 50, 0, 0x0ADCE5, 2 },  // DN130 50 <- BoSM04 2
		{ 0, 0x06F08A, 50, 0, 0x0ADCE5, 3 },  // DN130 50 <- BoSM04 3
		{ 0, 0x06F08A, 50, 0, 0x0ADCE5, 4 },  // DN130 50 <- BoSM04 4
		{ 0, 0x06F08A, 50, 0, 0x0DFB3C, 0 },  // DN130 50 <- MinDestBoS 0
		{ 0, 0x06F08A, 50, 0, 0x142FD3, 20 },  // DN130 50 <- RR304 20
		{ 0, 0x06F08A, 50, 0, 0x142FD3, 25 },  // DN130 50 <- RR304 25
		{ 0, 0x06F08A, 60, 0, 0x02BF21, 3 },  // DN130 60 <- BoS201 3
		{ 0, 0x06F08A, 60, 0, 0x02BF21, 4 },  // DN130 60 <- BoS201 4
		{ 0, 0x06F08A, 60, 0, 0x0ADCE5, 0 },  // DN130 60 <- BoSM04 0
		{ 0, 0x06F08A, 60, 0, 0x0ADCE5, 1 },  // DN130 60 <- BoSM04 1
		{ 0, 0x06F08A, 60, 0, 0x0ADCE5, 2 },  // DN130 60 <- BoSM04 2
		{ 0, 0x06F08A, 60, 0, 0x0ADCE5, 3 },  // DN130 60 <- BoSM04 3
		{ 0, 0x06F08A, 60, 0, 0x0ADCE5, 4 },  // DN130 60 <- BoSM04 4
		{ 0, 0x06F08A, 60, 0, 0x0DFB3C, 0 },  // DN130 60 <- MinDestBoS 0
		{ 0, 0x06F08A, 60, 0, 0x142FD3, 20 },  // DN130 60 <- RR304 20
		{ 0, 0x06F08A, 60, 0, 0x142FD3, 25 },  // DN130 60 <- RR304 25
		{ 0, 0x06F08A, 80, 0, 0x0DFB3C, 0 },  // DN130 80 <- MinDestBoS 0
		{ 0, 0x06F08A, 80, 0, 0x142FD3, 20 },  // DN130 80 <- RR304 20
		{ 0, 0x06F08A, 80, 0, 0x142FD3, 25 },  // DN130 80 <- RR304 25
		{ 0, 0x06F08A, 90, 0, 0x0DFB3C, 0 },  // DN130 90 <- MinDestBoS 0
		{ 0, 0x06F08A, 255, 0, 0x0DFB3C, 0 },  // DN130 255 <- MinDestBoS 0
		{ 0, 0x06F102, 255, 0, 0x043275, 1 },  // BoS100Radio 255 <- RR303 1
		{ 0, 0x06F102, 255, 0, 0x06D646, 2 },  // BoS100Radio 255 <- DN084 2
		{ 0, 0x06F102, 255, 0, 0x06D646, 4 },  // BoS100Radio 255 <- DN084 4
		{ 0, 0x06F102, 255, 0, 0x06D646, 6 },  // BoS100Radio 255 <- DN084 6
		{ 0, 0x06F102, 255, 0, 0x06D646, 8 },  // BoS100Radio 255 <- DN084 8
		{ 0, 0x06F102, 255, 0, 0x142FD3, 1 },  // BoS100Radio 255 <- RR304 1
		{ 0, 0x06F102, 255, 0, 0x142FD3, 20 },  // BoS100Radio 255 <- RR304 20
		{ 0, 0x06F102, 255, 0, 0x142FD3, 25 },  // BoS100Radio 255 <- RR304 25
		{ 0, 0x06F102, 255, 0, 0x142FD3, 30 },  // BoS100Radio 255 <- RR304 30
		{ 0, 0x06F102, 255, 0, 0x174029, 0 },  // BoS100Radio 255 <- Inst307Fight 0
		{ 0, 0x06F102, 255, 0, 0x174029, 1 },  // BoS100Radio 255 <- Inst307Fight 1
		{ 0, 0x06F102, 255, 0, 0x174029, 2 },  // BoS100Radio 255 <- Inst307Fight 2
		{ 0, 0x06F102, 255, 0, 0x174029, 3 },  // BoS100Radio 255 <- Inst307Fight 3
		{ 0, 0x06F102, 255, 0, 0x174029, 4 },  // BoS100Radio 255 <- Inst307Fight 4
		{ 0, 0x06F102, 255, 0, 0x174029, 5 },  // BoS100Radio 255 <- Inst307Fight 5
		{ 0, 0x06F102, 255, 0, 0x174029, 6 },  // BoS100Radio 255 <- Inst307Fight 6
		{ 0, 0x06F102, 255, 0, 0x174029, 7 },  // BoS100Radio 255 <- Inst307Fight 7
		{ 0, 0x06F102, 255, 0, 0x174029, 8 },  // BoS100Radio 255 <- Inst307Fight 8
		{ 0, 0x06F5BB, 10, 0, 0x02BF20, 0 },  // BoSDialoguePoliceStation 10 <- BoS200 0
		{ 0, 0x06F5BB, 10, 0, 0x02BF21, 1 },  // BoSDialoguePoliceStation 10 <- BoS201 1
		{ 0, 0x06F5BB, 10, 0, 0x02BF21, 2 },  // BoSDialoguePoliceStation 10 <- BoS201 2
		{ 0, 0x06F5BB, 10, 0, 0x02BF21, 3 },  // BoSDialoguePoliceStation 10 <- BoS201 3
		{ 0, 0x06F5BB, 10, 0, 0x02BF21, 4 },  // BoSDialoguePoliceStation 10 <- BoS201 4
		{ 0, 0x06F5BB, 10, 0, 0x04402C, 0 },  // BoSDialoguePoliceStation 10 <- BoSM02 0
		{ 0, 0x06F5BB, 10, 0, 0x04402C, 1 },  // BoSDialoguePoliceStation 10 <- BoSM02 1
		{ 0, 0x06F5BB, 10, 0, 0x04402C, 2 },  // BoSDialoguePoliceStation 10 <- BoSM02 2
		{ 0, 0x06F5BB, 10, 0, 0x04402C, 3 },  // BoSDialoguePoliceStation 10 <- BoSM02 3
		{ 0, 0x06F5BB, 10, 0, 0x04402C, 4 },  // BoSDialoguePoliceStation 10 <- BoSM02 4
		{ 0, 0x06F5BB, 10, 0, 0x04402C, 5 },  // BoSDialoguePoliceStation 10 <- BoSM02 5
		{ 0, 0x06F5BB, 10, 0, 0x04402C, 6 },  // BoSDialoguePoliceStation 10 <- BoSM02 6
		{ 0, 0x06F5BB, 10, 0, 0x04402C, 7 },  // BoSDialoguePoliceStation 10 <- BoSM02 7
		{ 0, 0x06F5BB, 10, 0, 0x04402C, 8 },  // BoSDialoguePoliceStation 10 <- BoSM02 8
		{ 0, 0x06F5BB, 10, 0, 0x04402C, 9 },  // BoSDialoguePoliceStation 10 <- BoSM02 9
		{ 0, 0x06F5BB, 10, 0, 0x0537FC, 0 },  // BoSDialoguePoliceStation 10 <- BoS201B 0
		{ 0, 0x06F5BB, 10, 0, 0x0537FF, 1 },  // BoSDialoguePoliceStation 10 <- BoS202 1
		{ 0, 0x06F5BB, 10, 0, 0x0537FF, 2 },  // BoSDialoguePoliceStation 10 <- BoS202 2
		{ 0, 0x06F5BB, 10, 0, 0x06F5C1, 0 },  // BoSDialoguePoliceStation 10 <- BoS101 0
		{ 0, 0x06F5BB, 10, 0, 0x06F5C1, 1 },  // BoSDialoguePoliceStation 10 <- BoS101 1
		{ 0, 0x06F5BB, 10, 0, 0x06F5C1, 2 },  // BoSDialoguePoliceStation 10 <- BoS101 2
		{ 0, 0x06F5BB, 10, 0, 0x0ADCE5, 0 },  // BoSDialoguePoliceStation 10 <- BoSM04 0
		{ 0, 0x06F5BB, 10, 0, 0x0ADCE5, 1 },  // BoSDialoguePoliceStation 10 <- BoSM04 1
		{ 0, 0x06F5BB, 10, 0, 0x0ADCE5, 2 },  // BoSDialoguePoliceStation 10 <- BoSM04 2
		{ 0, 0x06F5BB, 10, 0, 0x0ADCE5, 3 },  // BoSDialoguePoliceStation 10 <- BoSM04 3
		{ 0, 0x06F5BB, 10, 0, 0x0ADCE5, 4 },  // BoSDialoguePoliceStation 10 <- BoSM04 4
		{ 0, 0x06F5BB, 10, 0, 0x0B1D79, 0 },  // BoSDialoguePoliceStation 10 <- BoSM01 0
		{ 0, 0x06F5BB, 10, 0, 0x0B1D79, 1 },  // BoSDialoguePoliceStation 10 <- BoSM01 1
		{ 0, 0x06F5BB, 10, 0, 0x0B9F9D, 0 },  // BoSDialoguePoliceStation 10 <- BoS302 0
		{ 0, 0x06F5BB, 10, 0, 0x0B9F9D, 1 },  // BoSDialoguePoliceStation 10 <- BoS302 1
		{ 0, 0x06F5BB, 10, 0, 0x0B9F9D, 2 },  // BoSDialoguePoliceStation 10 <- BoS302 2
		{ 0, 0x06F5BB, 10, 0, 0x0FDC8C, 0 },  // BoSDialoguePoliceStation 10 <- BoS303 0
		{ 0, 0x06F5BB, 10, 0, 0x0FDC8C, 1 },  // BoSDialoguePoliceStation 10 <- BoS303 1
		{ 0, 0x06F5BB, 10, 0, 0x0FDC8C, 2 },  // BoSDialoguePoliceStation 10 <- BoS303 2
		{ 0, 0x06F5BB, 10, 0, 0x0FDC8C, 3 },  // BoSDialoguePoliceStation 10 <- BoS303 3
		{ 0, 0x06F5BB, 10, 0, 0x107A1C, 0 },  // BoSDialoguePoliceStation 10 <- BoS302B 0
		{ 0, 0x06F5BB, 10, 0, 0x142EDC, 0 },  // BoSDialoguePoliceStation 10 <- BoSM00 0
		{ 0, 0x06F5BB, 10, 0, 0x173ED9, 0 },  // BoSDialoguePoliceStation 10 <- BoS304 0
		{ 0, 0x06F5BB, 10, 0, 0x173ED9, 1 },  // BoSDialoguePoliceStation 10 <- BoS304 1
		{ 0, 0x06F5BB, 10, 0, 0x173ED9, 2 },  // BoSDialoguePoliceStation 10 <- BoS304 2
		{ 0, 0x06F5BB, 40, 0, 0x02BF21, 1 },  // BoSDialoguePoliceStation 40 <- BoS201 1
		{ 0, 0x06F5BB, 40, 0, 0x02BF21, 2 },  // BoSDialoguePoliceStation 40 <- BoS201 2
		{ 0, 0x06F5BB, 40, 0, 0x02BF21, 3 },  // BoSDialoguePoliceStation 40 <- BoS201 3
		{ 0, 0x06F5BB, 40, 0, 0x02BF21, 4 },  // BoSDialoguePoliceStation 40 <- BoS201 4
		{ 0, 0x06F5BB, 40, 0, 0x04402C, 0 },  // BoSDialoguePoliceStation 40 <- BoSM02 0
		{ 0, 0x06F5BB, 40, 0, 0x04402C, 1 },  // BoSDialoguePoliceStation 40 <- BoSM02 1
		{ 0, 0x06F5BB, 40, 0, 0x04402C, 2 },  // BoSDialoguePoliceStation 40 <- BoSM02 2
		{ 0, 0x06F5BB, 40, 0, 0x04402C, 3 },  // BoSDialoguePoliceStation 40 <- BoSM02 3
		{ 0, 0x06F5BB, 40, 0, 0x04402C, 4 },  // BoSDialoguePoliceStation 40 <- BoSM02 4
		{ 0, 0x06F5BB, 40, 0, 0x04402C, 5 },  // BoSDialoguePoliceStation 40 <- BoSM02 5
		{ 0, 0x06F5BB, 40, 0, 0x04402C, 6 },  // BoSDialoguePoliceStation 40 <- BoSM02 6
		{ 0, 0x06F5BB, 40, 0, 0x04402C, 7 },  // BoSDialoguePoliceStation 40 <- BoSM02 7
		{ 0, 0x06F5BB, 40, 0, 0x04402C, 8 },  // BoSDialoguePoliceStation 40 <- BoSM02 8
		{ 0, 0x06F5BB, 40, 0, 0x04402C, 9 },  // BoSDialoguePoliceStation 40 <- BoSM02 9
		{ 0, 0x06F5BB, 40, 0, 0x0537FC, 0 },  // BoSDialoguePoliceStation 40 <- BoS201B 0
		{ 0, 0x06F5BB, 40, 0, 0x0537FF, 1 },  // BoSDialoguePoliceStation 40 <- BoS202 1
		{ 0, 0x06F5BB, 40, 0, 0x0537FF, 2 },  // BoSDialoguePoliceStation 40 <- BoS202 2
		{ 0, 0x06F5BB, 40, 0, 0x06F5C1, 2 },  // BoSDialoguePoliceStation 40 <- BoS101 2
		{ 0, 0x06F5BB, 40, 0, 0x0B1D79, 0 },  // BoSDialoguePoliceStation 40 <- BoSM01 0
		{ 0, 0x06F5BB, 40, 0, 0x0B1D79, 1 },  // BoSDialoguePoliceStation 40 <- BoSM01 1
		{ 0, 0x06F5BB, 40, 0, 0x0B9F9D, 0 },  // BoSDialoguePoliceStation 40 <- BoS302 0
		{ 0, 0x06F5BB, 40, 0, 0x0B9F9D, 1 },  // BoSDialoguePoliceStation 40 <- BoS302 1
		{ 0, 0x06F5BB, 40, 0, 0x0B9F9D, 2 },  // BoSDialoguePoliceStation 40 <- BoS302 2
		{ 0, 0x06F5BB, 40, 0, 0x0FDC8C, 0 },  // BoSDialoguePoliceStation 40 <- BoS303 0
		{ 0, 0x06F5BB, 40, 0, 0x0FDC8C, 1 },  // BoSDialoguePoliceStation 40 <- BoS303 1
		{ 0, 0x06F5BB, 40, 0, 0x0FDC8C, 2 },  // BoSDialoguePoliceStation 40 <- BoS303 2
		{ 0, 0x06F5BB, 40, 0, 0x0FDC8C, 3 },  // BoSDialoguePoliceStation 40 <- BoS303 3
		{ 0, 0x06F5BB, 40, 0, 0x107A1C, 0 },  // BoSDialoguePoliceStation 40 <- BoS302B 0
		{ 0, 0x06F5BB, 40, 0, 0x142EDC, 0 },  // BoSDialoguePoliceStation 40 <- BoSM00 0
		{ 0, 0x06F5BB, 40, 0, 0x173ED9, 0 },  // BoSDialoguePoliceStation 40 <- BoS304 0
		{ 0, 0x06F5BB, 40, 0, 0x173ED9, 1 },  // BoSDialoguePoliceStation 40 <- BoS304 1
		{ 0, 0x06F5BB, 40, 0, 0x173ED9, 2 },  // BoSDialoguePoliceStation 40 <- BoS304 2
		{ 0, 0x06F5BB, 355, 0, 0x043275, 1 },  // BoSDialoguePoliceStation 355 <- RR303 1
		{ 0, 0x06F5BB, 355, 0, 0x06D646, 2 },  // BoSDialoguePoliceStation 355 <- DN084 2
		{ 0, 0x06F5BB, 355, 0, 0x06D646, 4 },  // BoSDialoguePoliceStation 355 <- DN084 4
		{ 0, 0x06F5BB, 355, 0, 0x06D646, 6 },  // BoSDialoguePoliceStation 355 <- DN084 6
		{ 0, 0x06F5BB, 355, 0, 0x06D646, 8 },  // BoSDialoguePoliceStation 355 <- DN084 8
		{ 0, 0x06F5BB, 355, 0, 0x142FD3, 1 },  // BoSDialoguePoliceStation 355 <- RR304 1
		{ 0, 0x06F5BB, 355, 0, 0x142FD3, 20 },  // BoSDialoguePoliceStation 355 <- RR304 20
		{ 0, 0x06F5BB, 355, 0, 0x142FD3, 25 },  // BoSDialoguePoliceStation 355 <- RR304 25
		{ 0, 0x06F5BB, 355, 0, 0x142FD3, 30 },  // BoSDialoguePoliceStation 355 <- RR304 30
		{ 0, 0x06F5BB, 355, 0, 0x174029, 0 },  // BoSDialoguePoliceStation 355 <- Inst307Fight 0
		{ 0, 0x06F5BB, 355, 0, 0x174029, 1 },  // BoSDialoguePoliceStation 355 <- Inst307Fight 1
		{ 0, 0x06F5BB, 355, 0, 0x174029, 2 },  // BoSDialoguePoliceStation 355 <- Inst307Fight 2
		{ 0, 0x06F5BB, 355, 0, 0x174029, 3 },  // BoSDialoguePoliceStation 355 <- Inst307Fight 3
		{ 0, 0x06F5BB, 355, 0, 0x174029, 4 },  // BoSDialoguePoliceStation 355 <- Inst307Fight 4
		{ 0, 0x06F5BB, 355, 0, 0x174029, 5 },  // BoSDialoguePoliceStation 355 <- Inst307Fight 5
		{ 0, 0x06F5BB, 355, 0, 0x174029, 6 },  // BoSDialoguePoliceStation 355 <- Inst307Fight 6
		{ 0, 0x06F5BB, 355, 0, 0x174029, 7 },  // BoSDialoguePoliceStation 355 <- Inst307Fight 7
		{ 0, 0x06F5BB, 355, 0, 0x174029, 8 },  // BoSDialoguePoliceStation 355 <- Inst307Fight 8
		{ 0, 0x06F5C1, 10, 0, 0x02BF20, 0 },  // BoS101 10 <- BoS200 0
		{ 0, 0x06F5C1, 10, 0, 0x02BF21, 1 },  // BoS101 10 <- BoS201 1
		{ 0, 0x06F5C1, 10, 0, 0x02BF21, 2 },  // BoS101 10 <- BoS201 2
		{ 0, 0x06F5C1, 10, 0, 0x02BF21, 3 },  // BoS101 10 <- BoS201 3
		{ 0, 0x06F5C1, 10, 0, 0x02BF21, 4 },  // BoS101 10 <- BoS201 4
		{ 0, 0x06F5C1, 10, 0, 0x04402C, 0 },  // BoS101 10 <- BoSM02 0
		{ 0, 0x06F5C1, 10, 0, 0x04402C, 1 },  // BoS101 10 <- BoSM02 1
		{ 0, 0x06F5C1, 10, 0, 0x04402C, 2 },  // BoS101 10 <- BoSM02 2
		{ 0, 0x06F5C1, 10, 0, 0x04402C, 3 },  // BoS101 10 <- BoSM02 3
		{ 0, 0x06F5C1, 10, 0, 0x04402C, 4 },  // BoS101 10 <- BoSM02 4
		{ 0, 0x06F5C1, 10, 0, 0x04402C, 5 },  // BoS101 10 <- BoSM02 5
		{ 0, 0x06F5C1, 10, 0, 0x04402C, 6 },  // BoS101 10 <- BoSM02 6
		{ 0, 0x06F5C1, 10, 0, 0x04402C, 7 },  // BoS101 10 <- BoSM02 7
		{ 0, 0x06F5C1, 10, 0, 0x04402C, 8 },  // BoS101 10 <- BoSM02 8
		{ 0, 0x06F5C1, 10, 0, 0x04402C, 9 },  // BoS101 10 <- BoSM02 9
		{ 0, 0x06F5C1, 10, 0, 0x0537FC, 0 },  // BoS101 10 <- BoS201B 0
		{ 0, 0x06F5C1, 10, 0, 0x0537FF, 1 },  // BoS101 10 <- BoS202 1
		{ 0, 0x06F5C1, 10, 0, 0x0537FF, 2 },  // BoS101 10 <- BoS202 2
		{ 0, 0x06F5C1, 10, 0, 0x06F5C1, 0 },  // BoS101 10 <- BoS101 0
		{ 0, 0x06F5C1, 10, 0, 0x06F5C1, 1 },  // BoS101 10 <- BoS101 1
		{ 0, 0x06F5C1, 10, 0, 0x06F5C1, 2 },  // BoS101 10 <- BoS101 2
		{ 0, 0x06F5C1, 10, 0, 0x0ADCE5, 0 },  // BoS101 10 <- BoSM04 0
		{ 0, 0x06F5C1, 10, 0, 0x0ADCE5, 1 },  // BoS101 10 <- BoSM04 1
		{ 0, 0x06F5C1, 10, 0, 0x0ADCE5, 2 },  // BoS101 10 <- BoSM04 2
		{ 0, 0x06F5C1, 10, 0, 0x0ADCE5, 3 },  // BoS101 10 <- BoSM04 3
		{ 0, 0x06F5C1, 10, 0, 0x0ADCE5, 4 },  // BoS101 10 <- BoSM04 4
		{ 0, 0x06F5C1, 10, 0, 0x0B1D79, 0 },  // BoS101 10 <- BoSM01 0
		{ 0, 0x06F5C1, 10, 0, 0x0B1D79, 1 },  // BoS101 10 <- BoSM01 1
		{ 0, 0x06F5C1, 10, 0, 0x0B9F9D, 0 },  // BoS101 10 <- BoS302 0
		{ 0, 0x06F5C1, 10, 0, 0x0B9F9D, 1 },  // BoS101 10 <- BoS302 1
		{ 0, 0x06F5C1, 10, 0, 0x0B9F9D, 2 },  // BoS101 10 <- BoS302 2
		{ 0, 0x06F5C1, 10, 0, 0x0FDC8C, 0 },  // BoS101 10 <- BoS303 0
		{ 0, 0x06F5C1, 10, 0, 0x0FDC8C, 1 },  // BoS101 10 <- BoS303 1
		{ 0, 0x06F5C1, 10, 0, 0x0FDC8C, 2 },  // BoS101 10 <- BoS303 2
		{ 0, 0x06F5C1, 10, 0, 0x0FDC8C, 3 },  // BoS101 10 <- BoS303 3
		{ 0, 0x06F5C1, 10, 0, 0x107A1C, 0 },  // BoS101 10 <- BoS302B 0
		{ 0, 0x06F5C1, 10, 0, 0x142EDC, 0 },  // BoS101 10 <- BoSM00 0
		{ 0, 0x06F5C1, 10, 0, 0x173ED9, 0 },  // BoS101 10 <- BoS304 0
		{ 0, 0x06F5C1, 10, 0, 0x173ED9, 1 },  // BoS101 10 <- BoS304 1
		{ 0, 0x06F5C1, 10, 0, 0x173ED9, 2 },  // BoS101 10 <- BoS304 2
		{ 0, 0x06F5C1, 20, 0, 0x06F5C1, 1 },  // BoS101 20 <- BoS101 1
		{ 0, 0x06F5C1, 30, 0, 0x06F5C1, 1 },  // BoS101 30 <- BoS101 1
		{ 0, 0x06F5C1, 30, 0, 0x06F5C1, 2 },  // BoS101 30 <- BoS101 2
		{ 0, 0x06F5C1, 40, 0, 0x06F5C1, 2 },  // BoS101 40 <- BoS101 2
		{ 0, 0x06F5C1, 50, 0, 0x06F5C1, 2 },  // BoS101 50 <- BoS101 2
		{ 0, 0x06F5C1, 60, 0, 0x06F5C1, 2 },  // BoS101 60 <- BoS101 2
		{ 0, 0x06F5C1, 70, 0, 0x06F5C1, 2 },  // BoS101 70 <- BoS101 2
		{ 0, 0x06F5C1, 80, 0, 0x06F5C1, 2 },  // BoS101 80 <- BoS101 2
		{ 0, 0x06F5C1, 90, 0, 0x06F5C1, 2 },  // BoS101 90 <- BoS101 2
		{ 0, 0x06F5C1, 100, 0, 0x06F5C1, 2 },  // BoS101 100 <- BoS101 2
		{ 0, 0x06F5C1, 110, 0, 0x06F5C1, 2 },  // BoS101 110 <- BoS101 2
		{ 0, 0x06F5C1, 120, 0, 0x06F5C1, 2 },  // BoS101 120 <- BoS101 2
		{ 0, 0x06F5C1, 130, 0, 0x06F5C1, 2 },  // BoS101 130 <- BoS101 2
		{ 0, 0x06F5C1, 140, 0, 0x06F5C1, 2 },  // BoS101 140 <- BoS101 2
		{ 0, 0x06F5C1, 150, 0, 0x06F5C1, 2 },  // BoS101 150 <- BoS101 2
		{ 0, 0x06F5C1, 160, 0, 0x06F5C1, 2 },  // BoS101 160 <- BoS101 2
		{ 0, 0x06F5C1, 170, 0, 0x06F5C1, 2 },  // BoS101 170 <- BoS101 2
		{ 0, 0x06F5C1, 180, 0, 0x06F5C1, 2 },  // BoS101 180 <- BoS101 2
		{ 0, 0x06F5C1, 190, 0, 0x06F5C1, 2 },  // BoS101 190 <- BoS101 2
		{ 0, 0x06F5C1, 200, 0, 0x06F5C1, 2 },  // BoS101 200 <- BoS101 2
		{ 0, 0x06F5C1, 205, 0, 0x06F5C1, 2 },  // BoS101 205 <- BoS101 2
		{ 0, 0x06F5C1, 320, 0, 0x02BF20, 0 },  // BoS101 320 <- BoS200 0
		{ 0, 0x06F5C1, 455, 0, 0x02BF20, 0 },  // BoS101 455 <- BoS200 0
		{ 0, 0x06F5C1, 555, 0, 0x02BF21, 1 },  // BoS101 555 <- BoS201 1
		{ 0, 0x06F5C1, 555, 0, 0x02BF21, 2 },  // BoS101 555 <- BoS201 2
		{ 0, 0x06F5C1, 555, 0, 0x02BF21, 3 },  // BoS101 555 <- BoS201 3
		{ 0, 0x06F5C1, 555, 0, 0x02BF21, 4 },  // BoS101 555 <- BoS201 4
		{ 0, 0x06F5C1, 555, 0, 0x04402C, 0 },  // BoS101 555 <- BoSM02 0
		{ 0, 0x06F5C1, 555, 0, 0x04402C, 1 },  // BoS101 555 <- BoSM02 1
		{ 0, 0x06F5C1, 555, 0, 0x04402C, 2 },  // BoS101 555 <- BoSM02 2
		{ 0, 0x06F5C1, 555, 0, 0x04402C, 3 },  // BoS101 555 <- BoSM02 3
		{ 0, 0x06F5C1, 555, 0, 0x04402C, 4 },  // BoS101 555 <- BoSM02 4
		{ 0, 0x06F5C1, 555, 0, 0x04402C, 5 },  // BoS101 555 <- BoSM02 5
		{ 0, 0x06F5C1, 555, 0, 0x04402C, 6 },  // BoS101 555 <- BoSM02 6
		{ 0, 0x06F5C1, 555, 0, 0x04402C, 7 },  // BoS101 555 <- BoSM02 7
		{ 0, 0x06F5C1, 555, 0, 0x04402C, 8 },  // BoS101 555 <- BoSM02 8
		{ 0, 0x06F5C1, 555, 0, 0x04402C, 9 },  // BoS101 555 <- BoSM02 9
		{ 0, 0x06F5C1, 555, 0, 0x0537FC, 0 },  // BoS101 555 <- BoS201B 0
		{ 0, 0x06F5C1, 555, 0, 0x0537FF, 1 },  // BoS101 555 <- BoS202 1
		{ 0, 0x06F5C1, 555, 0, 0x0537FF, 2 },  // BoS101 555 <- BoS202 2
		{ 0, 0x06F5C1, 555, 0, 0x0B1D79, 0 },  // BoS101 555 <- BoSM01 0
		{ 0, 0x06F5C1, 555, 0, 0x0B1D79, 1 },  // BoS101 555 <- BoSM01 1
		{ 0, 0x06F5C1, 555, 0, 0x0B9F9D, 0 },  // BoS101 555 <- BoS302 0
		{ 0, 0x06F5C1, 555, 0, 0x0B9F9D, 1 },  // BoS101 555 <- BoS302 1
		{ 0, 0x06F5C1, 555, 0, 0x0B9F9D, 2 },  // BoS101 555 <- BoS302 2
		{ 0, 0x06F5C1, 555, 0, 0x0FDC8C, 0 },  // BoS101 555 <- BoS303 0
		{ 0, 0x06F5C1, 555, 0, 0x0FDC8C, 1 },  // BoS101 555 <- BoS303 1
		{ 0, 0x06F5C1, 555, 0, 0x0FDC8C, 2 },  // BoS101 555 <- BoS303 2
		{ 0, 0x06F5C1, 555, 0, 0x0FDC8C, 3 },  // BoS101 555 <- BoS303 3
		{ 0, 0x06F5C1, 555, 0, 0x107A1C, 0 },  // BoS101 555 <- BoS302B 0
		{ 0, 0x06F5C1, 555, 0, 0x142EDC, 0 },  // BoS101 555 <- BoSM00 0
		{ 0, 0x06F5C1, 555, 0, 0x173ED9, 0 },  // BoS101 555 <- BoS304 0
		{ 0, 0x06F5C1, 555, 0, 0x173ED9, 1 },  // BoS101 555 <- BoS304 1
		{ 0, 0x06F5C1, 555, 0, 0x173ED9, 2 },  // BoS101 555 <- BoS304 2
		{ 0, 0x06F5C1, 655, 0, 0x0229EE, 2 },  // BoS101 655 <- MQ302 2
		{ 0, 0x06F5C1, 655, 0, 0x043275, 1 },  // BoS101 655 <- RR303 1
		{ 0, 0x06F5C1, 655, 0, 0x06D646, 2 },  // BoS101 655 <- DN084 2
		{ 0, 0x06F5C1, 655, 0, 0x06D646, 4 },  // BoS101 655 <- DN084 4
		{ 0, 0x06F5C1, 655, 0, 0x06D646, 6 },  // BoS101 655 <- DN084 6
		{ 0, 0x06F5C1, 655, 0, 0x06D646, 8 },  // BoS101 655 <- DN084 8
		{ 0, 0x06F5C1, 655, 0, 0x142FD3, 1 },  // BoS101 655 <- RR304 1
		{ 0, 0x06F5C1, 655, 0, 0x142FD3, 20 },  // BoS101 655 <- RR304 20
		{ 0, 0x06F5C1, 655, 0, 0x142FD3, 25 },  // BoS101 655 <- RR304 25
		{ 0, 0x06F5C1, 655, 0, 0x142FD3, 30 },  // BoS101 655 <- RR304 30
		{ 0, 0x06F5C1, 655, 0, 0x174029, 0 },  // BoS101 655 <- Inst307Fight 0
		{ 0, 0x06F5C1, 655, 0, 0x174029, 1 },  // BoS101 655 <- Inst307Fight 1
		{ 0, 0x06F5C1, 655, 0, 0x174029, 2 },  // BoS101 655 <- Inst307Fight 2
		{ 0, 0x06F5C1, 655, 0, 0x174029, 3 },  // BoS101 655 <- Inst307Fight 3
		{ 0, 0x06F5C1, 655, 0, 0x174029, 4 },  // BoS101 655 <- Inst307Fight 4
		{ 0, 0x06F5C1, 655, 0, 0x174029, 5 },  // BoS101 655 <- Inst307Fight 5
		{ 0, 0x06F5C1, 655, 0, 0x174029, 6 },  // BoS101 655 <- Inst307Fight 6
		{ 0, 0x06F5C1, 655, 0, 0x174029, 7 },  // BoS101 655 <- Inst307Fight 7
		{ 0, 0x06F5C1, 655, 0, 0x174029, 8 },  // BoS101 655 <- Inst307Fight 8
		{ 0, 0x06FA37, 1, 0, 0x0229EE, 3 },  // RR102 1 <- MQ302 3
		{ 0, 0x06FA37, 1, 0, 0x043275, 1 },  // RR102 1 <- RR303 1
		{ 0, 0x06FA37, 1, 0, 0x07CC61, 10 },  // RR102 1 <- RR301 10
		{ 0, 0x06FA37, 1, 0, 0x0DFB3C, 0 },  // RR102 1 <- MinDestBoS 0
		{ 0, 0x06FA37, 1, 0, 0x142FD3, 1 },  // RR102 1 <- RR304 1
		{ 0, 0x06FA37, 1, 0, 0x142FD3, 20 },  // RR102 1 <- RR304 20
		{ 0, 0x06FA37, 1, 0, 0x142FD3, 25 },  // RR102 1 <- RR304 25
		{ 0, 0x06FA37, 1, 0, 0x142FD3, 30 },  // RR102 1 <- RR304 30
		{ 0, 0x06FA37, 50, 0, 0x043275, 1 },  // RR102 50 <- RR303 1
		{ 0, 0x06FA37, 50, 0, 0x07CC61, 10 },  // RR102 50 <- RR301 10
		{ 0, 0x06FA37, 50, 0, 0x142FD3, 1 },  // RR102 50 <- RR304 1
		{ 0, 0x06FA37, 50, 0, 0x142FD3, 20 },  // RR102 50 <- RR304 20
		{ 0, 0x06FA37, 50, 0, 0x142FD3, 25 },  // RR102 50 <- RR304 25
		{ 0, 0x06FA37, 50, 0, 0x142FD3, 30 },  // RR102 50 <- RR304 30
		{ 0, 0x06FA37, 800, 0, 0x0229EE, 3 },  // RR102 800 <- MQ302 3
		{ 0, 0x06FA37, 800, 0, 0x043275, 1 },  // RR102 800 <- RR303 1
		{ 0, 0x06FA37, 800, 0, 0x07CC61, 10 },  // RR102 800 <- RR301 10
		{ 0, 0x06FA37, 800, 0, 0x142FD3, 1 },  // RR102 800 <- RR304 1
		{ 0, 0x06FA37, 800, 0, 0x142FD3, 20 },  // RR102 800 <- RR304 20
		{ 0, 0x06FA37, 800, 0, 0x142FD3, 25 },  // RR102 800 <- RR304 25
		{ 0, 0x06FA37, 800, 0, 0x142FD3, 30 },  // RR102 800 <- RR304 30
		{ 0, 0x06FA37, 900, 0, 0x0229EE, 3 },  // RR102 900 <- MQ302 3
		{ 0, 0x06FA37, 900, 0, 0x043275, 1 },  // RR102 900 <- RR303 1
		{ 0, 0x06FA37, 900, 0, 0x07CC61, 10 },  // RR102 900 <- RR301 10
		{ 0, 0x06FA37, 900, 0, 0x142FD3, 1 },  // RR102 900 <- RR304 1
		{ 0, 0x06FA37, 900, 0, 0x142FD3, 20 },  // RR102 900 <- RR304 20
		{ 0, 0x06FA37, 900, 0, 0x142FD3, 25 },  // RR102 900 <- RR304 25
		{ 0, 0x06FA37, 900, 0, 0x142FD3, 30 },  // RR102 900 <- RR304 30
		{ 0, 0x06FA37, 1000, 0, 0x07CC61, 10 },  // RR102 1000 <- RR301 10
		{ 0, 0x06FA37, 1100, 0, 0x0DFB3C, 0 },  // RR102 1100 <- MinDestBoS 0
		{ 0, 0x0747C9, 10, 0, 0x022A07, 1 },  // MS16MiscObj 10 <- MS16 1
		{ 0, 0x07CC61, 0, 0, 0x043275, 1 },  // RR301 0 <- RR303 1
		{ 0, 0x07CC61, 0, 0, 0x07CC61, 10 },  // RR301 0 <- RR301 10
		{ 0, 0x07CC61, 0, 0, 0x0DFB3C, 0 },  // RR301 0 <- MinDestBoS 0
		{ 0, 0x07CC61, 0, 0, 0x142FD3, 1 },  // RR301 0 <- RR304 1
		{ 0, 0x07CC61, 0, 0, 0x142FD3, 20 },  // RR301 0 <- RR304 20
		{ 0, 0x07CC61, 0, 0, 0x142FD3, 25 },  // RR301 0 <- RR304 25
		{ 0, 0x07CC61, 0, 0, 0x142FD3, 30 },  // RR301 0 <- RR304 30
		{ 0, 0x07CC61, 50, 0, 0x07CC61, 10 },  // RR301 50 <- RR301 10
		{ 0, 0x07CC61, 9000, 0, 0x043275, 1 },  // RR301 9000 <- RR303 1
		{ 0, 0x07CC61, 9000, 0, 0x0DFB3C, 0 },  // RR301 9000 <- MinDestBoS 0
		{ 0, 0x07CC61, 9000, 0, 0x142FD3, 1 },  // RR301 9000 <- RR304 1
		{ 0, 0x07CC61, 9000, 0, 0x142FD3, 20 },  // RR301 9000 <- RR304 20
		{ 0, 0x07CC61, 9000, 0, 0x142FD3, 25 },  // RR301 9000 <- RR304 25
		{ 0, 0x07CC61, 9000, 0, 0x142FD3, 30 },  // RR301 9000 <- RR304 30
		{ 0, 0x08672B, 10, 0, 0x06F5C1, 0 },  // BoS101ArcJet 10 <- BoS101 0
		{ 0, 0x08672B, 10, 0, 0x06F5C1, 1 },  // BoS101ArcJet 10 <- BoS101 1
		{ 0, 0x08672B, 10, 0, 0x06F5C1, 2 },  // BoS101ArcJet 10 <- BoS101 2
		{ 0, 0x087304, 10, 0, 0x043275, 1 },  // BoSM01Pointer 10 <- RR303 1
		{ 0, 0x087304, 10, 0, 0x04402C, 0 },  // BoSM01Pointer 10 <- BoSM02 0
		{ 0, 0x087304, 10, 0, 0x04402C, 1 },  // BoSM01Pointer 10 <- BoSM02 1
		{ 0, 0x087304, 10, 0, 0x04402C, 2 },  // BoSM01Pointer 10 <- BoSM02 2
		{ 0, 0x087304, 10, 0, 0x04402C, 3 },  // BoSM01Pointer 10 <- BoSM02 3
		{ 0, 0x087304, 10, 0, 0x04402C, 4 },  // BoSM01Pointer 10 <- BoSM02 4
		{ 0, 0x087304, 10, 0, 0x04402C, 5 },  // BoSM01Pointer 10 <- BoSM02 5
		{ 0, 0x087304, 10, 0, 0x04402C, 6 },  // BoSM01Pointer 10 <- BoSM02 6
		{ 0, 0x087304, 10, 0, 0x04402C, 7 },  // BoSM01Pointer 10 <- BoSM02 7
		{ 0, 0x087304, 10, 0, 0x04402C, 8 },  // BoSM01Pointer 10 <- BoSM02 8
		{ 0, 0x087304, 10, 0, 0x04402C, 9 },  // BoSM01Pointer 10 <- BoSM02 9
		{ 0, 0x087304, 10, 0, 0x06D646, 2 },  // BoSM01Pointer 10 <- DN084 2
		{ 0, 0x087304, 10, 0, 0x06D646, 4 },  // BoSM01Pointer 10 <- DN084 4
		{ 0, 0x087304, 10, 0, 0x06D646, 6 },  // BoSM01Pointer 10 <- DN084 6
		{ 0, 0x087304, 10, 0, 0x06D646, 8 },  // BoSM01Pointer 10 <- DN084 8
		{ 0, 0x087304, 10, 0, 0x0ADCE5, 0 },  // BoSM01Pointer 10 <- BoSM04 0
		{ 0, 0x087304, 10, 0, 0x0ADCE5, 1 },  // BoSM01Pointer 10 <- BoSM04 1
		{ 0, 0x087304, 10, 0, 0x0ADCE5, 2 },  // BoSM01Pointer 10 <- BoSM04 2
		{ 0, 0x087304, 10, 0, 0x0ADCE5, 3 },  // BoSM01Pointer 10 <- BoSM04 3
		{ 0, 0x087304, 10, 0, 0x0ADCE5, 4 },  // BoSM01Pointer 10 <- BoSM04 4
		{ 0, 0x087304, 10, 0, 0x0B1D79, 0 },  // BoSM01Pointer 10 <- BoSM01 0
		{ 0, 0x087304, 10, 0, 0x142FD3, 1 },  // BoSM01Pointer 10 <- RR304 1
		{ 0, 0x087304, 10, 0, 0x142FD3, 20 },  // BoSM01Pointer 10 <- RR304 20
		{ 0, 0x087304, 10, 0, 0x142FD3, 25 },  // BoSM01Pointer 10 <- RR304 25
		{ 0, 0x087304, 10, 0, 0x142FD3, 30 },  // BoSM01Pointer 10 <- RR304 30
		{ 0, 0x087304, 10, 0, 0x174029, 0 },  // BoSM01Pointer 10 <- Inst307Fight 0
		{ 0, 0x087304, 10, 0, 0x174029, 1 },  // BoSM01Pointer 10 <- Inst307Fight 1
		{ 0, 0x087304, 10, 0, 0x174029, 2 },  // BoSM01Pointer 10 <- Inst307Fight 2
		{ 0, 0x087304, 10, 0, 0x174029, 3 },  // BoSM01Pointer 10 <- Inst307Fight 3
		{ 0, 0x087304, 10, 0, 0x174029, 4 },  // BoSM01Pointer 10 <- Inst307Fight 4
		{ 0, 0x087304, 10, 0, 0x174029, 5 },  // BoSM01Pointer 10 <- Inst307Fight 5
		{ 0, 0x087304, 10, 0, 0x174029, 6 },  // BoSM01Pointer 10 <- Inst307Fight 6
		{ 0, 0x087304, 10, 0, 0x174029, 7 },  // BoSM01Pointer 10 <- Inst307Fight 7
		{ 0, 0x087304, 10, 0, 0x174029, 8 },  // BoSM01Pointer 10 <- Inst307Fight 8
		{ 0, 0x087304, 11, 0, 0x043275, 1 },  // BoSM01Pointer 11 <- RR303 1
		{ 0, 0x087304, 11, 0, 0x06D646, 2 },  // BoSM01Pointer 11 <- DN084 2
		{ 0, 0x087304, 11, 0, 0x06D646, 4 },  // BoSM01Pointer 11 <- DN084 4
		{ 0, 0x087304, 11, 0, 0x06D646, 6 },  // BoSM01Pointer 11 <- DN084 6
		{ 0, 0x087304, 11, 0, 0x06D646, 8 },  // BoSM01Pointer 11 <- DN084 8
		{ 0, 0x087304, 11, 0, 0x142FD3, 1 },  // BoSM01Pointer 11 <- RR304 1
		{ 0, 0x087304, 11, 0, 0x142FD3, 20 },  // BoSM01Pointer 11 <- RR304 20
		{ 0, 0x087304, 11, 0, 0x142FD3, 25 },  // BoSM01Pointer 11 <- RR304 25
		{ 0, 0x087304, 11, 0, 0x142FD3, 30 },  // BoSM01Pointer 11 <- RR304 30
		{ 0, 0x087304, 11, 0, 0x174029, 0 },  // BoSM01Pointer 11 <- Inst307Fight 0
		{ 0, 0x087304, 11, 0, 0x174029, 1 },  // BoSM01Pointer 11 <- Inst307Fight 1
		{ 0, 0x087304, 11, 0, 0x174029, 2 },  // BoSM01Pointer 11 <- Inst307Fight 2
		{ 0, 0x087304, 11, 0, 0x174029, 3 },  // BoSM01Pointer 11 <- Inst307Fight 3
		{ 0, 0x087304, 11, 0, 0x174029, 4 },  // BoSM01Pointer 11 <- Inst307Fight 4
		{ 0, 0x087304, 11, 0, 0x174029, 5 },  // BoSM01Pointer 11 <- Inst307Fight 5
		{ 0, 0x087304, 11, 0, 0x174029, 6 },  // BoSM01Pointer 11 <- Inst307Fight 6
		{ 0, 0x087304, 11, 0, 0x174029, 7 },  // BoSM01Pointer 11 <- Inst307Fight 7
		{ 0, 0x087304, 11, 0, 0x174029, 8 },  // BoSM01Pointer 11 <- Inst307Fight 8
		{ 0, 0x087304, 20, 0, 0x04402C, 0 },  // BoSM01Pointer 20 <- BoSM02 0
		{ 0, 0x087304, 20, 0, 0x04402C, 1 },  // BoSM01Pointer 20 <- BoSM02 1
		{ 0, 0x087304, 20, 0, 0x04402C, 2 },  // BoSM01Pointer 20 <- BoSM02 2
		{ 0, 0x087304, 20, 0, 0x04402C, 3 },  // BoSM01Pointer 20 <- BoSM02 3
		{ 0, 0x087304, 20, 0, 0x04402C, 4 },  // BoSM01Pointer 20 <- BoSM02 4
		{ 0, 0x087304, 20, 0, 0x04402C, 5 },  // BoSM01Pointer 20 <- BoSM02 5
		{ 0, 0x087304, 20, 0, 0x04402C, 6 },  // BoSM01Pointer 20 <- BoSM02 6
		{ 0, 0x087304, 20, 0, 0x04402C, 7 },  // BoSM01Pointer 20 <- BoSM02 7
		{ 0, 0x087304, 20, 0, 0x04402C, 8 },  // BoSM01Pointer 20 <- BoSM02 8
		{ 0, 0x087304, 20, 0, 0x04402C, 9 },  // BoSM01Pointer 20 <- BoSM02 9
		{ 0, 0x087304, 20, 0, 0x0ADCE5, 0 },  // BoSM01Pointer 20 <- BoSM04 0
		{ 0, 0x087304, 20, 0, 0x0ADCE5, 1 },  // BoSM01Pointer 20 <- BoSM04 1
		{ 0, 0x087304, 20, 0, 0x0ADCE5, 2 },  // BoSM01Pointer 20 <- BoSM04 2
		{ 0, 0x087304, 20, 0, 0x0ADCE5, 3 },  // BoSM01Pointer 20 <- BoSM04 3
		{ 0, 0x087304, 20, 0, 0x0ADCE5, 4 },  // BoSM01Pointer 20 <- BoSM04 4
		{ 0, 0x087304, 255, 0, 0x043275, 1 },  // BoSM01Pointer 255 <- RR303 1
		{ 0, 0x087304, 255, 0, 0x04402C, 0 },  // BoSM01Pointer 255 <- BoSM02 0
		{ 0, 0x087304, 255, 0, 0x04402C, 1 },  // BoSM01Pointer 255 <- BoSM02 1
		{ 0, 0x087304, 255, 0, 0x04402C, 2 },  // BoSM01Pointer 255 <- BoSM02 2
		{ 0, 0x087304, 255, 0, 0x04402C, 3 },  // BoSM01Pointer 255 <- BoSM02 3
		{ 0, 0x087304, 255, 0, 0x04402C, 4 },  // BoSM01Pointer 255 <- BoSM02 4
		{ 0, 0x087304, 255, 0, 0x04402C, 5 },  // BoSM01Pointer 255 <- BoSM02 5
		{ 0, 0x087304, 255, 0, 0x04402C, 6 },  // BoSM01Pointer 255 <- BoSM02 6
		{ 0, 0x087304, 255, 0, 0x04402C, 7 },  // BoSM01Pointer 255 <- BoSM02 7
		{ 0, 0x087304, 255, 0, 0x04402C, 8 },  // BoSM01Pointer 255 <- BoSM02 8
		{ 0, 0x087304, 255, 0, 0x04402C, 9 },  // BoSM01Pointer 255 <- BoSM02 9
		{ 0, 0x087304, 255, 0, 0x06D646, 2 },  // BoSM01Pointer 255 <- DN084 2
		{ 0, 0x087304, 255, 0, 0x06D646, 4 },  // BoSM01Pointer 255 <- DN084 4
		{ 0, 0x087304, 255, 0, 0x06D646, 6 },  // BoSM01Pointer 255 <- DN084 6
		{ 0, 0x087304, 255, 0, 0x06D646, 8 },  // BoSM01Pointer 255 <- DN084 8
		{ 0, 0x087304, 255, 0, 0x0ADCE5, 0 },  // BoSM01Pointer 255 <- BoSM04 0
		{ 0, 0x087304, 255, 0, 0x0ADCE5, 1 },  // BoSM01Pointer 255 <- BoSM04 1
		{ 0, 0x087304, 255, 0, 0x0ADCE5, 2 },  // BoSM01Pointer 255 <- BoSM04 2
		{ 0, 0x087304, 255, 0, 0x0ADCE5, 3 },  // BoSM01Pointer 255 <- BoSM04 3
		{ 0, 0x087304, 255, 0, 0x0ADCE5, 4 },  // BoSM01Pointer 255 <- BoSM04 4
		{ 0, 0x087304, 255, 0, 0x142FD3, 1 },  // BoSM01Pointer 255 <- RR304 1
		{ 0, 0x087304, 255, 0, 0x142FD3, 20 },  // BoSM01Pointer 255 <- RR304 20
		{ 0, 0x087304, 255, 0, 0x142FD3, 25 },  // BoSM01Pointer 255 <- RR304 25
		{ 0, 0x087304, 255, 0, 0x142FD3, 30 },  // BoSM01Pointer 255 <- RR304 30
		{ 0, 0x087304, 255, 0, 0x174029, 0 },  // BoSM01Pointer 255 <- Inst307Fight 0
		{ 0, 0x087304, 255, 0, 0x174029, 1 },  // BoSM01Pointer 255 <- Inst307Fight 1
		{ 0, 0x087304, 255, 0, 0x174029, 2 },  // BoSM01Pointer 255 <- Inst307Fight 2
		{ 0, 0x087304, 255, 0, 0x174029, 3 },  // BoSM01Pointer 255 <- Inst307Fight 3
		{ 0, 0x087304, 255, 0, 0x174029, 4 },  // BoSM01Pointer 255 <- Inst307Fight 4
		{ 0, 0x087304, 255, 0, 0x174029, 5 },  // BoSM01Pointer 255 <- Inst307Fight 5
		{ 0, 0x087304, 255, 0, 0x174029, 6 },  // BoSM01Pointer 255 <- Inst307Fight 6
		{ 0, 0x087304, 255, 0, 0x174029, 7 },  // BoSM01Pointer 255 <- Inst307Fight 7
		{ 0, 0x087304, 255, 0, 0x174029, 8 },  // BoSM01Pointer 255 <- Inst307Fight 8
		{ 0, 0x0986C7, 5, 0, 0x0229EE, 0 },  // InstM01 5 <- MQ302 0
		{ 0, 0x0986C7, 5, 0, 0x0229EE, 1 },  // InstM01 5 <- MQ302 1
		{ 0, 0x0986C7, 5, 0, 0x0229EE, 2 },  // InstM01 5 <- MQ302 2
		{ 0, 0x0986C7, 5, 0, 0x0229EE, 3 },  // InstM01 5 <- MQ302 3
		{ 0, 0x0986C7, 5, 0, 0x043275, 1 },  // InstM01 5 <- RR303 1
		{ 0, 0x0986C7, 5, 0, 0x06D646, 1 },  // InstM01 5 <- DN084 1
		{ 0, 0x0986C7, 5, 0, 0x06D646, 2 },  // InstM01 5 <- DN084 2
		{ 0, 0x0986C7, 5, 0, 0x06D646, 3 },  // InstM01 5 <- DN084 3
		{ 0, 0x0986C7, 5, 0, 0x06D646, 4 },  // InstM01 5 <- DN084 4
		{ 0, 0x0986C7, 5, 0, 0x06D646, 5 },  // InstM01 5 <- DN084 5
		{ 0, 0x0986C7, 5, 0, 0x06D646, 6 },  // InstM01 5 <- DN084 6
		{ 0, 0x0986C7, 5, 0, 0x06D646, 7 },  // InstM01 5 <- DN084 7
		{ 0, 0x0986C7, 5, 0, 0x06D646, 8 },  // InstM01 5 <- DN084 8
		{ 0, 0x0986C7, 5, 0, 0x06D646, 9 },  // InstM01 5 <- DN084 9
		{ 0, 0x0986C7, 5, 0, 0x0986C7, 0 },  // InstM01 5 <- InstM01 0
		{ 0, 0x0986C7, 5, 0, 0x0C9B0B, 50 },  // InstM01 5 <- MQ00 50
		{ 0, 0x0986C7, 5, 0, 0x0C9B0B, 60 },  // InstM01 5 <- MQ00 60
		{ 0, 0x0986C7, 5, 0, 0x0DDFDB, 0 },  // InstM01 5 <- Min301 0
		{ 0, 0x0986C7, 5, 0, 0x0DDFDB, 1 },  // InstM01 5 <- Min301 1
		{ 0, 0x0986C7, 5, 0, 0x0DFB3C, 0 },  // InstM01 5 <- MinDestBoS 0
		{ 0, 0x0986C7, 5, 0, 0x0FDC8C, 1 },  // InstM01 5 <- BoS303 1
		{ 0, 0x0986C7, 5, 0, 0x0FDC8C, 2 },  // InstM01 5 <- BoS303 2
		{ 0, 0x0986C7, 5, 0, 0x10C64C, 10 },  // InstM01 5 <- MQ302RR 10
		{ 0, 0x0986C7, 5, 0, 0x142FD3, 1 },  // InstM01 5 <- RR304 1
		{ 0, 0x0986C7, 5, 0, 0x142FD3, 20 },  // InstM01 5 <- RR304 20
		{ 0, 0x0986C7, 5, 0, 0x142FD3, 25 },  // InstM01 5 <- RR304 25
		{ 0, 0x0986C7, 5, 0, 0x142FD3, 30 },  // InstM01 5 <- RR304 30
		{ 0, 0x0986C7, 5, 0, 0x173ED9, 0 },  // InstM01 5 <- BoS304 0
		{ 0, 0x0986C7, 5, 0, 0x173ED9, 1 },  // InstM01 5 <- BoS304 1
		{ 0, 0x0986C7, 5, 0, 0x173ED9, 2 },  // InstM01 5 <- BoS304 2
		{ 0, 0x0986C7, 5, 0, 0x174029, 0 },  // InstM01 5 <- Inst307Fight 0
		{ 0, 0x0986C7, 5, 0, 0x174029, 1 },  // InstM01 5 <- Inst307Fight 1
		{ 0, 0x0986C7, 5, 0, 0x174029, 2 },  // InstM01 5 <- Inst307Fight 2
		{ 0, 0x0986C7, 5, 0, 0x174029, 3 },  // InstM01 5 <- Inst307Fight 3
		{ 0, 0x0986C7, 5, 0, 0x174029, 4 },  // InstM01 5 <- Inst307Fight 4
		{ 0, 0x0986C7, 5, 0, 0x174029, 5 },  // InstM01 5 <- Inst307Fight 5
		{ 0, 0x0986C7, 5, 0, 0x174029, 6 },  // InstM01 5 <- Inst307Fight 6
		{ 0, 0x0986C7, 5, 0, 0x174029, 7 },  // InstM01 5 <- Inst307Fight 7
		{ 0, 0x0986C7, 5, 0, 0x174029, 8 },  // InstM01 5 <- Inst307Fight 8
		{ 0, 0x0986C7, 1500, 0, 0x0229EE, 0 },  // InstM01 1500 <- MQ302 0
		{ 0, 0x0986C7, 1500, 0, 0x0229EE, 1 },  // InstM01 1500 <- MQ302 1
		{ 0, 0x0986C7, 1500, 0, 0x0229EE, 2 },  // InstM01 1500 <- MQ302 2
		{ 0, 0x0986C7, 1500, 0, 0x0229EE, 3 },  // InstM01 1500 <- MQ302 3
		{ 0, 0x0986C7, 1500, 0, 0x043275, 1 },  // InstM01 1500 <- RR303 1
		{ 0, 0x0986C7, 1500, 0, 0x06D646, 1 },  // InstM01 1500 <- DN084 1
		{ 0, 0x0986C7, 1500, 0, 0x06D646, 2 },  // InstM01 1500 <- DN084 2
		{ 0, 0x0986C7, 1500, 0, 0x06D646, 3 },  // InstM01 1500 <- DN084 3
		{ 0, 0x0986C7, 1500, 0, 0x06D646, 4 },  // InstM01 1500 <- DN084 4
		{ 0, 0x0986C7, 1500, 0, 0x06D646, 5 },  // InstM01 1500 <- DN084 5
		{ 0, 0x0986C7, 1500, 0, 0x06D646, 6 },  // InstM01 1500 <- DN084 6
		{ 0, 0x0986C7, 1500, 0, 0x06D646, 7 },  // InstM01 1500 <- DN084 7
		{ 0, 0x0986C7, 1500, 0, 0x06D646, 8 },  // InstM01 1500 <- DN084 8
		{ 0, 0x0986C7, 1500, 0, 0x06D646, 9 },  // InstM01 1500 <- DN084 9
		{ 0, 0x0986C7, 1500, 0, 0x0C9B0B, 50 },  // InstM01 1500 <- MQ00 50
		{ 0, 0x0986C7, 1500, 0, 0x0C9B0B, 60 },  // InstM01 1500 <- MQ00 60
		{ 0, 0x0986C7, 1500, 0, 0x0DDFDB, 0 },  // InstM01 1500 <- Min301 0
		{ 0, 0x0986C7, 1500, 0, 0x0DDFDB, 1 },  // InstM01 1500 <- Min301 1
		{ 0, 0x0986C7, 1500, 0, 0x0DFB3C, 0 },  // InstM01 1500 <- MinDestBoS 0
		{ 0, 0x0986C7, 1500, 0, 0x0FDC8C, 1 },  // InstM01 1500 <- BoS303 1
		{ 0, 0x0986C7, 1500, 0, 0x0FDC8C, 2 },  // InstM01 1500 <- BoS303 2
		{ 0, 0x0986C7, 1500, 0, 0x10C64C, 10 },  // InstM01 1500 <- MQ302RR 10
		{ 0, 0x0986C7, 1500, 0, 0x142FD3, 1 },  // InstM01 1500 <- RR304 1
		{ 0, 0x0986C7, 1500, 0, 0x142FD3, 20 },  // InstM01 1500 <- RR304 20
		{ 0, 0x0986C7, 1500, 0, 0x142FD3, 25 },  // InstM01 1500 <- RR304 25
		{ 0, 0x0986C7, 1500, 0, 0x142FD3, 30 },  // InstM01 1500 <- RR304 30
		{ 0, 0x0986C7, 1500, 0, 0x173ED9, 0 },  // InstM01 1500 <- BoS304 0
		{ 0, 0x0986C7, 1500, 0, 0x173ED9, 1 },  // InstM01 1500 <- BoS304 1
		{ 0, 0x0986C7, 1500, 0, 0x173ED9, 2 },  // InstM01 1500 <- BoS304 2
		{ 0, 0x0986C7, 1500, 0, 0x174029, 0 },  // InstM01 1500 <- Inst307Fight 0
		{ 0, 0x0986C7, 1500, 0, 0x174029, 1 },  // InstM01 1500 <- Inst307Fight 1
		{ 0, 0x0986C7, 1500, 0, 0x174029, 2 },  // InstM01 1500 <- Inst307Fight 2
		{ 0, 0x0986C7, 1500, 0, 0x174029, 3 },  // InstM01 1500 <- Inst307Fight 3
		{ 0, 0x0986C7, 1500, 0, 0x174029, 4 },  // InstM01 1500 <- Inst307Fight 4
		{ 0, 0x0986C7, 1500, 0, 0x174029, 5 },  // InstM01 1500 <- Inst307Fight 5
		{ 0, 0x0986C7, 1500, 0, 0x174029, 6 },  // InstM01 1500 <- Inst307Fight 6
		{ 0, 0x0986C7, 1500, 0, 0x174029, 7 },  // InstM01 1500 <- Inst307Fight 7
		{ 0, 0x0986C7, 1500, 0, 0x174029, 8 },  // InstM01 1500 <- Inst307Fight 8
		{ 0, 0x09FF4E, 10, 0, 0x04402C, 0 },  // BoS203 10 <- BoSM02 0
		{ 0, 0x09FF4E, 10, 0, 0x04402C, 1 },  // BoS203 10 <- BoSM02 1
		{ 0, 0x09FF4E, 10, 0, 0x04402C, 2 },  // BoS203 10 <- BoSM02 2
		{ 0, 0x09FF4E, 10, 0, 0x04402C, 3 },  // BoS203 10 <- BoSM02 3
		{ 0, 0x09FF4E, 10, 0, 0x04402C, 4 },  // BoS203 10 <- BoSM02 4
		{ 0, 0x09FF4E, 10, 0, 0x04402C, 5 },  // BoS203 10 <- BoSM02 5
		{ 0, 0x09FF4E, 10, 0, 0x04402C, 6 },  // BoS203 10 <- BoSM02 6
		{ 0, 0x09FF4E, 10, 0, 0x04402C, 7 },  // BoS203 10 <- BoSM02 7
		{ 0, 0x09FF4E, 10, 0, 0x04402C, 8 },  // BoS203 10 <- BoSM02 8
		{ 0, 0x09FF4E, 10, 0, 0x04402C, 9 },  // BoS203 10 <- BoSM02 9
		{ 0, 0x09FF4E, 10, 0, 0x0ADCE5, 0 },  // BoS203 10 <- BoSM04 0
		{ 0, 0x09FF4E, 10, 0, 0x0ADCE5, 1 },  // BoS203 10 <- BoSM04 1
		{ 0, 0x09FF4E, 10, 0, 0x0ADCE5, 2 },  // BoS203 10 <- BoSM04 2
		{ 0, 0x09FF4E, 10, 0, 0x0ADCE5, 3 },  // BoS203 10 <- BoSM04 3
		{ 0, 0x09FF4E, 10, 0, 0x0ADCE5, 4 },  // BoS203 10 <- BoSM04 4
		{ 0, 0x09FF4E, 10, 0, 0x0B1D79, 1 },  // BoS203 10 <- BoSM01 1
		{ 0, 0x09FF4E, 10, 0, 0x0B9F9D, 0 },  // BoS203 10 <- BoS302 0
		{ 0, 0x09FF4E, 10, 0, 0x0B9F9D, 1 },  // BoS203 10 <- BoS302 1
		{ 0, 0x09FF4E, 10, 0, 0x0B9F9D, 2 },  // BoS203 10 <- BoS302 2
		{ 0, 0x09FF4E, 10, 0, 0x0FDC8C, 0 },  // BoS203 10 <- BoS303 0
		{ 0, 0x09FF4E, 10, 0, 0x0FDC8C, 1 },  // BoS203 10 <- BoS303 1
		{ 0, 0x09FF4E, 10, 0, 0x0FDC8C, 2 },  // BoS203 10 <- BoS303 2
		{ 0, 0x09FF4E, 10, 0, 0x0FDC8C, 3 },  // BoS203 10 <- BoS303 3
		{ 0, 0x09FF4E, 10, 0, 0x107A1C, 0 },  // BoS203 10 <- BoS302B 0
		{ 0, 0x09FF4E, 10, 0, 0x142EDC, 0 },  // BoS203 10 <- BoSM00 0
		{ 0, 0x09FF4E, 10, 0, 0x173ED9, 0 },  // BoS203 10 <- BoS304 0
		{ 0, 0x09FF4E, 10, 0, 0x173ED9, 1 },  // BoS203 10 <- BoS304 1
		{ 0, 0x09FF4E, 10, 0, 0x173ED9, 2 },  // BoS203 10 <- BoS304 2
		{ 0, 0x09FF4E, 255, 0, 0x0B9F9D, 0 },  // BoS203 255 <- BoS302 0
		{ 0, 0x09FF4E, 255, 0, 0x0B9F9D, 1 },  // BoS203 255 <- BoS302 1
		{ 0, 0x09FF4E, 255, 0, 0x0B9F9D, 2 },  // BoS203 255 <- BoS302 2
		{ 0, 0x09FF4E, 255, 0, 0x0FDC8C, 0 },  // BoS203 255 <- BoS303 0
		{ 0, 0x09FF4E, 255, 0, 0x0FDC8C, 1 },  // BoS203 255 <- BoS303 1
		{ 0, 0x09FF4E, 255, 0, 0x0FDC8C, 2 },  // BoS203 255 <- BoS303 2
		{ 0, 0x09FF4E, 255, 0, 0x0FDC8C, 3 },  // BoS203 255 <- BoS303 3
		{ 0, 0x09FF4E, 255, 0, 0x107A1C, 0 },  // BoS203 255 <- BoS302B 0
		{ 0, 0x09FF4E, 255, 0, 0x145722, 0 },  // BoS203 255 <- BoSM04Postquest 0
		{ 0, 0x09FF4E, 255, 0, 0x173ED9, 0 },  // BoS203 255 <- BoS304 0
		{ 0, 0x09FF4E, 255, 0, 0x173ED9, 1 },  // BoS203 255 <- BoS304 1
		{ 0, 0x09FF4E, 255, 0, 0x173ED9, 2 },  // BoS203 255 <- BoS304 2
		{ 0, 0x09FF4E, 355, 0, 0x0229EE, 2 },  // BoS203 355 <- MQ302 2
		{ 0, 0x09FF4E, 355, 0, 0x043275, 1 },  // BoS203 355 <- RR303 1
		{ 0, 0x09FF4E, 355, 0, 0x06D646, 2 },  // BoS203 355 <- DN084 2
		{ 0, 0x09FF4E, 355, 0, 0x06D646, 4 },  // BoS203 355 <- DN084 4
		{ 0, 0x09FF4E, 355, 0, 0x06D646, 6 },  // BoS203 355 <- DN084 6
		{ 0, 0x09FF4E, 355, 0, 0x06D646, 8 },  // BoS203 355 <- DN084 8
		{ 0, 0x09FF4E, 355, 0, 0x142FD3, 1 },  // BoS203 355 <- RR304 1
		{ 0, 0x09FF4E, 355, 0, 0x142FD3, 20 },  // BoS203 355 <- RR304 20
		{ 0, 0x09FF4E, 355, 0, 0x142FD3, 25 },  // BoS203 355 <- RR304 25
		{ 0, 0x09FF4E, 355, 0, 0x142FD3, 30 },  // BoS203 355 <- RR304 30
		{ 0, 0x09FF4E, 355, 0, 0x174029, 0 },  // BoS203 355 <- Inst307Fight 0
		{ 0, 0x09FF4E, 355, 0, 0x174029, 1 },  // BoS203 355 <- Inst307Fight 1
		{ 0, 0x09FF4E, 355, 0, 0x174029, 2 },  // BoS203 355 <- Inst307Fight 2
		{ 0, 0x09FF4E, 355, 0, 0x174029, 3 },  // BoS203 355 <- Inst307Fight 3
		{ 0, 0x09FF4E, 355, 0, 0x174029, 4 },  // BoS203 355 <- Inst307Fight 4
		{ 0, 0x09FF4E, 355, 0, 0x174029, 5 },  // BoS203 355 <- Inst307Fight 5
		{ 0, 0x09FF4E, 355, 0, 0x174029, 6 },  // BoS203 355 <- Inst307Fight 6
		{ 0, 0x09FF4E, 355, 0, 0x174029, 7 },  // BoS203 355 <- Inst307Fight 7
		{ 0, 0x09FF4E, 355, 0, 0x174029, 8 },  // BoS203 355 <- Inst307Fight 8
		{ 0, 0x0A274B, 10, 0, 0x0229EE, 2 },  // Inst305 10 <- MQ302 2
		{ 0, 0x0A274B, 10, 0, 0x043275, 1 },  // Inst305 10 <- RR303 1
		{ 0, 0x0A274B, 10, 0, 0x06D646, 1 },  // Inst305 10 <- DN084 1
		{ 0, 0x0A274B, 10, 0, 0x06D646, 2 },  // Inst305 10 <- DN084 2
		{ 0, 0x0A274B, 10, 0, 0x06D646, 3 },  // Inst305 10 <- DN084 3
		{ 0, 0x0A274B, 10, 0, 0x06D646, 4 },  // Inst305 10 <- DN084 4
		{ 0, 0x0A274B, 10, 0, 0x06D646, 5 },  // Inst305 10 <- DN084 5
		{ 0, 0x0A274B, 10, 0, 0x06D646, 6 },  // Inst305 10 <- DN084 6
		{ 0, 0x0A274B, 10, 0, 0x06D646, 7 },  // Inst305 10 <- DN084 7
		{ 0, 0x0A274B, 10, 0, 0x06D646, 8 },  // Inst305 10 <- DN084 8
		{ 0, 0x0A274B, 10, 0, 0x06D646, 9 },  // Inst305 10 <- DN084 9
		{ 0, 0x0A274B, 10, 0, 0x0A274B, 0 },  // Inst305 10 <- Inst305 0
		{ 0, 0x0A274B, 10, 0, 0x0DDFDB, 0 },  // Inst305 10 <- Min301 0
		{ 0, 0x0A274B, 10, 0, 0x0DDFDB, 1 },  // Inst305 10 <- Min301 1
		{ 0, 0x0A274B, 10, 0, 0x0DFB3C, 0 },  // Inst305 10 <- MinDestBoS 0
		{ 0, 0x0A274B, 10, 0, 0x0FDC8C, 1 },  // Inst305 10 <- BoS303 1
		{ 0, 0x0A274B, 10, 0, 0x0FDC8C, 2 },  // Inst305 10 <- BoS303 2
		{ 0, 0x0A274B, 10, 0, 0x142FD3, 1 },  // Inst305 10 <- RR304 1
		{ 0, 0x0A274B, 10, 0, 0x142FD3, 20 },  // Inst305 10 <- RR304 20
		{ 0, 0x0A274B, 10, 0, 0x142FD3, 25 },  // Inst305 10 <- RR304 25
		{ 0, 0x0A274B, 10, 0, 0x142FD3, 30 },  // Inst305 10 <- RR304 30
		{ 0, 0x0A274B, 10, 0, 0x173ED9, 0 },  // Inst305 10 <- BoS304 0
		{ 0, 0x0A274B, 10, 0, 0x173ED9, 1 },  // Inst305 10 <- BoS304 1
		{ 0, 0x0A274B, 10, 0, 0x173ED9, 2 },  // Inst305 10 <- BoS304 2
		{ 0, 0x0A274B, 10, 0, 0x174029, 0 },  // Inst305 10 <- Inst307Fight 0
		{ 0, 0x0A274B, 10, 0, 0x174029, 1 },  // Inst305 10 <- Inst307Fight 1
		{ 0, 0x0A274B, 10, 0, 0x174029, 2 },  // Inst305 10 <- Inst307Fight 2
		{ 0, 0x0A274B, 10, 0, 0x174029, 3 },  // Inst305 10 <- Inst307Fight 3
		{ 0, 0x0A274B, 10, 0, 0x174029, 4 },  // Inst305 10 <- Inst307Fight 4
		{ 0, 0x0A274B, 10, 0, 0x174029, 5 },  // Inst305 10 <- Inst307Fight 5
		{ 0, 0x0A274B, 10, 0, 0x174029, 6 },  // Inst305 10 <- Inst307Fight 6
		{ 0, 0x0A274B, 10, 0, 0x174029, 7 },  // Inst305 10 <- Inst307Fight 7
		{ 0, 0x0A274B, 10, 0, 0x174029, 8 },  // Inst305 10 <- Inst307Fight 8
		{ 0, 0x0A274B, 1500, 0, 0x0229EE, 2 },  // Inst305 1500 <- MQ302 2
		{ 0, 0x0A274B, 1500, 0, 0x043275, 1 },  // Inst305 1500 <- RR303 1
		{ 0, 0x0A274B, 1500, 0, 0x06D646, 1 },  // Inst305 1500 <- DN084 1
		{ 0, 0x0A274B, 1500, 0, 0x06D646, 2 },  // Inst305 1500 <- DN084 2
		{ 0, 0x0A274B, 1500, 0, 0x06D646, 3 },  // Inst305 1500 <- DN084 3
		{ 0, 0x0A274B, 1500, 0, 0x06D646, 4 },  // Inst305 1500 <- DN084 4
		{ 0, 0x0A274B, 1500, 0, 0x06D646, 5 },  // Inst305 1500 <- DN084 5
		{ 0, 0x0A274B, 1500, 0, 0x06D646, 6 },  // Inst305 1500 <- DN084 6
		{ 0, 0x0A274B, 1500, 0, 0x06D646, 7 },  // Inst305 1500 <- DN084 7
		{ 0, 0x0A274B, 1500, 0, 0x06D646, 8 },  // Inst305 1500 <- DN084 8
		{ 0, 0x0A274B, 1500, 0, 0x06D646, 9 },  // Inst305 1500 <- DN084 9
		{ 0, 0x0A274B, 1500, 0, 0x0DDFDB, 0 },  // Inst305 1500 <- Min301 0
		{ 0, 0x0A274B, 1500, 0, 0x0DDFDB, 1 },  // Inst305 1500 <- Min301 1
		{ 0, 0x0A274B, 1500, 0, 0x0DFB3C, 0 },  // Inst305 1500 <- MinDestBoS 0
		{ 0, 0x0A274B, 1500, 0, 0x0FDC8C, 1 },  // Inst305 1500 <- BoS303 1
		{ 0, 0x0A274B, 1500, 0, 0x0FDC8C, 2 },  // Inst305 1500 <- BoS303 2
		{ 0, 0x0A274B, 1500, 0, 0x142FD3, 1 },  // Inst305 1500 <- RR304 1
		{ 0, 0x0A274B, 1500, 0, 0x142FD3, 20 },  // Inst305 1500 <- RR304 20
		{ 0, 0x0A274B, 1500, 0, 0x142FD3, 25 },  // Inst305 1500 <- RR304 25
		{ 0, 0x0A274B, 1500, 0, 0x142FD3, 30 },  // Inst305 1500 <- RR304 30
		{ 0, 0x0A274B, 1500, 0, 0x173ED9, 0 },  // Inst305 1500 <- BoS304 0
		{ 0, 0x0A274B, 1500, 0, 0x173ED9, 1 },  // Inst305 1500 <- BoS304 1
		{ 0, 0x0A274B, 1500, 0, 0x173ED9, 2 },  // Inst305 1500 <- BoS304 2
		{ 0, 0x0A274B, 1500, 0, 0x174029, 0 },  // Inst305 1500 <- Inst307Fight 0
		{ 0, 0x0A274B, 1500, 0, 0x174029, 1 },  // Inst305 1500 <- Inst307Fight 1
		{ 0, 0x0A274B, 1500, 0, 0x174029, 2 },  // Inst305 1500 <- Inst307Fight 2
		{ 0, 0x0A274B, 1500, 0, 0x174029, 3 },  // Inst305 1500 <- Inst307Fight 3
		{ 0, 0x0A274B, 1500, 0, 0x174029, 4 },  // Inst305 1500 <- Inst307Fight 4
		{ 0, 0x0A274B, 1500, 0, 0x174029, 5 },  // Inst305 1500 <- Inst307Fight 5
		{ 0, 0x0A274B, 1500, 0, 0x174029, 6 },  // Inst305 1500 <- Inst307Fight 6
		{ 0, 0x0A274B, 1500, 0, 0x174029, 7 },  // Inst305 1500 <- Inst307Fight 7
		{ 0, 0x0A274B, 1500, 0, 0x174029, 8 },  // Inst305 1500 <- Inst307Fight 8
		{ 0, 0x0A8257, 2500, 0, 0x0229EE, 0 },  // InstM02 2500 <- MQ302 0
		{ 0, 0x0A8257, 2500, 0, 0x0229EE, 1 },  // InstM02 2500 <- MQ302 1
		{ 0, 0x0A8257, 2500, 0, 0x0229EE, 2 },  // InstM02 2500 <- MQ302 2
		{ 0, 0x0A8257, 2500, 0, 0x0229EE, 3 },  // InstM02 2500 <- MQ302 3
		{ 0, 0x0A8257, 2500, 0, 0x043275, 1 },  // InstM02 2500 <- RR303 1
		{ 0, 0x0A8257, 2500, 0, 0x06D646, 1 },  // InstM02 2500 <- DN084 1
		{ 0, 0x0A8257, 2500, 0, 0x06D646, 2 },  // InstM02 2500 <- DN084 2
		{ 0, 0x0A8257, 2500, 0, 0x06D646, 3 },  // InstM02 2500 <- DN084 3
		{ 0, 0x0A8257, 2500, 0, 0x06D646, 4 },  // InstM02 2500 <- DN084 4
		{ 0, 0x0A8257, 2500, 0, 0x06D646, 5 },  // InstM02 2500 <- DN084 5
		{ 0, 0x0A8257, 2500, 0, 0x06D646, 6 },  // InstM02 2500 <- DN084 6
		{ 0, 0x0A8257, 2500, 0, 0x06D646, 7 },  // InstM02 2500 <- DN084 7
		{ 0, 0x0A8257, 2500, 0, 0x06D646, 8 },  // InstM02 2500 <- DN084 8
		{ 0, 0x0A8257, 2500, 0, 0x06D646, 9 },  // InstM02 2500 <- DN084 9
		{ 0, 0x0A8257, 2500, 0, 0x0C9B0B, 50 },  // InstM02 2500 <- MQ00 50
		{ 0, 0x0A8257, 2500, 0, 0x0C9B0B, 60 },  // InstM02 2500 <- MQ00 60
		{ 0, 0x0A8257, 2500, 0, 0x0DDFDB, 0 },  // InstM02 2500 <- Min301 0
		{ 0, 0x0A8257, 2500, 0, 0x0DDFDB, 1 },  // InstM02 2500 <- Min301 1
		{ 0, 0x0A8257, 2500, 0, 0x0DFB3C, 0 },  // InstM02 2500 <- MinDestBoS 0
		{ 0, 0x0A8257, 2500, 0, 0x0FDC8C, 1 },  // InstM02 2500 <- BoS303 1
		{ 0, 0x0A8257, 2500, 0, 0x0FDC8C, 2 },  // InstM02 2500 <- BoS303 2
		{ 0, 0x0A8257, 2500, 0, 0x10C64C, 10 },  // InstM02 2500 <- MQ302RR 10
		{ 0, 0x0A8257, 2500, 0, 0x142FD3, 1 },  // InstM02 2500 <- RR304 1
		{ 0, 0x0A8257, 2500, 0, 0x142FD3, 20 },  // InstM02 2500 <- RR304 20
		{ 0, 0x0A8257, 2500, 0, 0x142FD3, 25 },  // InstM02 2500 <- RR304 25
		{ 0, 0x0A8257, 2500, 0, 0x142FD3, 30 },  // InstM02 2500 <- RR304 30
		{ 0, 0x0A8257, 2500, 0, 0x173ED9, 0 },  // InstM02 2500 <- BoS304 0
		{ 0, 0x0A8257, 2500, 0, 0x173ED9, 1 },  // InstM02 2500 <- BoS304 1
		{ 0, 0x0A8257, 2500, 0, 0x173ED9, 2 },  // InstM02 2500 <- BoS304 2
		{ 0, 0x0A8257, 2500, 0, 0x174029, 0 },  // InstM02 2500 <- Inst307Fight 0
		{ 0, 0x0A8257, 2500, 0, 0x174029, 1 },  // InstM02 2500 <- Inst307Fight 1
		{ 0, 0x0A8257, 2500, 0, 0x174029, 2 },  // InstM02 2500 <- Inst307Fight 2
		{ 0, 0x0A8257, 2500, 0, 0x174029, 3 },  // InstM02 2500 <- Inst307Fight 3
		{ 0, 0x0A8257, 2500, 0, 0x174029, 4 },  // InstM02 2500 <- Inst307Fight 4
		{ 0, 0x0A8257, 2500, 0, 0x174029, 5 },  // InstM02 2500 <- Inst307Fight 5
		{ 0, 0x0A8257, 2500, 0, 0x174029, 6 },  // InstM02 2500 <- Inst307Fight 6
		{ 0, 0x0A8257, 2500, 0, 0x174029, 7 },  // InstM02 2500 <- Inst307Fight 7
		{ 0, 0x0A8257, 2500, 0, 0x174029, 8 },  // InstM02 2500 <- Inst307Fight 8
		{ 0, 0x0A8258, 10, 0, 0x0229EE, 2 },  // Inst302 10 <- MQ302 2
		{ 0, 0x0A8258, 10, 0, 0x043275, 1 },  // Inst302 10 <- RR303 1
		{ 0, 0x0A8258, 10, 0, 0x06D646, 1 },  // Inst302 10 <- DN084 1
		{ 0, 0x0A8258, 10, 0, 0x06D646, 2 },  // Inst302 10 <- DN084 2
		{ 0, 0x0A8258, 10, 0, 0x06D646, 3 },  // Inst302 10 <- DN084 3
		{ 0, 0x0A8258, 10, 0, 0x06D646, 4 },  // Inst302 10 <- DN084 4
		{ 0, 0x0A8258, 10, 0, 0x06D646, 5 },  // Inst302 10 <- DN084 5
		{ 0, 0x0A8258, 10, 0, 0x06D646, 6 },  // Inst302 10 <- DN084 6
		{ 0, 0x0A8258, 10, 0, 0x06D646, 7 },  // Inst302 10 <- DN084 7
		{ 0, 0x0A8258, 10, 0, 0x06D646, 8 },  // Inst302 10 <- DN084 8
		{ 0, 0x0A8258, 10, 0, 0x06D646, 9 },  // Inst302 10 <- DN084 9
		{ 0, 0x0A8258, 10, 0, 0x0A8257, 0 },  // Inst302 10 <- InstM02 0
		{ 0, 0x0A8258, 10, 0, 0x0DDFDB, 0 },  // Inst302 10 <- Min301 0
		{ 0, 0x0A8258, 10, 0, 0x0DDFDB, 1 },  // Inst302 10 <- Min301 1
		{ 0, 0x0A8258, 10, 0, 0x0DFB3C, 0 },  // Inst302 10 <- MinDestBoS 0
		{ 0, 0x0A8258, 10, 0, 0x0FDC8C, 1 },  // Inst302 10 <- BoS303 1
		{ 0, 0x0A8258, 10, 0, 0x0FDC8C, 2 },  // Inst302 10 <- BoS303 2
		{ 0, 0x0A8258, 10, 0, 0x142FD3, 1 },  // Inst302 10 <- RR304 1
		{ 0, 0x0A8258, 10, 0, 0x142FD3, 20 },  // Inst302 10 <- RR304 20
		{ 0, 0x0A8258, 10, 0, 0x142FD3, 25 },  // Inst302 10 <- RR304 25
		{ 0, 0x0A8258, 10, 0, 0x142FD3, 30 },  // Inst302 10 <- RR304 30
		{ 0, 0x0A8258, 10, 0, 0x173ED9, 0 },  // Inst302 10 <- BoS304 0
		{ 0, 0x0A8258, 10, 0, 0x173ED9, 1 },  // Inst302 10 <- BoS304 1
		{ 0, 0x0A8258, 10, 0, 0x173ED9, 2 },  // Inst302 10 <- BoS304 2
		{ 0, 0x0A8258, 10, 0, 0x174029, 0 },  // Inst302 10 <- Inst307Fight 0
		{ 0, 0x0A8258, 10, 0, 0x174029, 1 },  // Inst302 10 <- Inst307Fight 1
		{ 0, 0x0A8258, 10, 0, 0x174029, 2 },  // Inst302 10 <- Inst307Fight 2
		{ 0, 0x0A8258, 10, 0, 0x174029, 3 },  // Inst302 10 <- Inst307Fight 3
		{ 0, 0x0A8258, 10, 0, 0x174029, 4 },  // Inst302 10 <- Inst307Fight 4
		{ 0, 0x0A8258, 10, 0, 0x174029, 5 },  // Inst302 10 <- Inst307Fight 5
		{ 0, 0x0A8258, 10, 0, 0x174029, 6 },  // Inst302 10 <- Inst307Fight 6
		{ 0, 0x0A8258, 10, 0, 0x174029, 7 },  // Inst302 10 <- Inst307Fight 7
		{ 0, 0x0A8258, 10, 0, 0x174029, 8 },  // Inst302 10 <- Inst307Fight 8
		{ 0, 0x0A8258, 1500, 0, 0x0229EE, 2 },  // Inst302 1500 <- MQ302 2
		{ 0, 0x0A8258, 1500, 0, 0x043275, 1 },  // Inst302 1500 <- RR303 1
		{ 0, 0x0A8258, 1500, 0, 0x06D646, 1 },  // Inst302 1500 <- DN084 1
		{ 0, 0x0A8258, 1500, 0, 0x06D646, 2 },  // Inst302 1500 <- DN084 2
		{ 0, 0x0A8258, 1500, 0, 0x06D646, 3 },  // Inst302 1500 <- DN084 3
		{ 0, 0x0A8258, 1500, 0, 0x06D646, 4 },  // Inst302 1500 <- DN084 4
		{ 0, 0x0A8258, 1500, 0, 0x06D646, 5 },  // Inst302 1500 <- DN084 5
		{ 0, 0x0A8258, 1500, 0, 0x06D646, 6 },  // Inst302 1500 <- DN084 6
		{ 0, 0x0A8258, 1500, 0, 0x06D646, 7 },  // Inst302 1500 <- DN084 7
		{ 0, 0x0A8258, 1500, 0, 0x06D646, 8 },  // Inst302 1500 <- DN084 8
		{ 0, 0x0A8258, 1500, 0, 0x06D646, 9 },  // Inst302 1500 <- DN084 9
		{ 0, 0x0A8258, 1500, 0, 0x0DDFDB, 0 },  // Inst302 1500 <- Min301 0
		{ 0, 0x0A8258, 1500, 0, 0x0DDFDB, 1 },  // Inst302 1500 <- Min301 1
		{ 0, 0x0A8258, 1500, 0, 0x0DFB3C, 0 },  // Inst302 1500 <- MinDestBoS 0
		{ 0, 0x0A8258, 1500, 0, 0x0FDC8C, 1 },  // Inst302 1500 <- BoS303 1
		{ 0, 0x0A8258, 1500, 0, 0x0FDC8C, 2 },  // Inst302 1500 <- BoS303 2
		{ 0, 0x0A8258, 1500, 0, 0x142FD3, 1 },  // Inst302 1500 <- RR304 1
		{ 0, 0x0A8258, 1500, 0, 0x142FD3, 20 },  // Inst302 1500 <- RR304 20
		{ 0, 0x0A8258, 1500, 0, 0x142FD3, 25 },  // Inst302 1500 <- RR304 25
		{ 0, 0x0A8258, 1500, 0, 0x142FD3, 30 },  // Inst302 1500 <- RR304 30
		{ 0, 0x0A8258, 1500, 0, 0x173ED9, 0 },  // Inst302 1500 <- BoS304 0
		{ 0, 0x0A8258, 1500, 0, 0x173ED9, 1 },  // Inst302 1500 <- BoS304 1
		{ 0, 0x0A8258, 1500, 0, 0x173ED9, 2 },  // Inst302 1500 <- BoS304 2
		{ 0, 0x0A8258, 1500, 0, 0x174029, 0 },  // Inst302 1500 <- Inst307Fight 0
		{ 0, 0x0A8258, 1500, 0, 0x174029, 1 },  // Inst302 1500 <- Inst307Fight 1
		{ 0, 0x0A8258, 1500, 0, 0x174029, 2 },  // Inst302 1500 <- Inst307Fight 2
		{ 0, 0x0A8258, 1500, 0, 0x174029, 3 },  // Inst302 1500 <- Inst307Fight 3
		{ 0, 0x0A8258, 1500, 0, 0x174029, 4 },  // Inst302 1500 <- Inst307Fight 4
		{ 0, 0x0A8258, 1500, 0, 0x174029, 5 },  // Inst302 1500 <- Inst307Fight 5
		{ 0, 0x0A8258, 1500, 0, 0x174029, 6 },  // Inst302 1500 <- Inst307Fight 6
		{ 0, 0x0A8258, 1500, 0, 0x174029, 7 },  // Inst302 1500 <- Inst307Fight 7
		{ 0, 0x0A8258, 1500, 0, 0x174029, 8 },  // Inst302 1500 <- Inst307Fight 8
		{ 0, 0x0A8BAF, 0, 0, 0x0A8BAF, 5 },  // RRM02 0 <- RRM02 5
		{ 0, 0x0A8BAF, 0, 0, 0x0DFB3C, 0 },  // RRM02 0 <- MinDestBoS 0
		{ 0, 0x0A8BAF, 50, 0, 0x0A8BAF, 5 },  // RRM02 50 <- RRM02 5
		{ 0, 0x0A8BAF, 8990, 0, 0x0DFB3C, 0 },  // RRM02 8990 <- MinDestBoS 0
		{ 0, 0x0A8BAF, 9000, 0, 0x0DFB3C, 0 },  // RRM02 9000 <- MinDestBoS 0
		{ 0, 0x0AA778, 0, 0, 0x0229EE, 2 },  // Min03 0 <- MQ302 2
		{ 0, 0x0AA778, 0, 0, 0x0DDFDB, 0 },  // Min03 0 <- Min301 0
		{ 0, 0x0AA778, 0, 0, 0x0DDFDB, 1 },  // Min03 0 <- Min301 1
		{ 0, 0x0AA778, 0, 0, 0x0DFB3C, 0 },  // Min03 0 <- MinDestBoS 0
		{ 0, 0x0AA778, 5, 0, 0x0229EE, 2 },  // Min03 5 <- MQ302 2
		{ 0, 0x0AA778, 5, 0, 0x0DDFDB, 0 },  // Min03 5 <- Min301 0
		{ 0, 0x0AA778, 5, 0, 0x0DDFDB, 1 },  // Min03 5 <- Min301 1
		{ 0, 0x0AA778, 5, 0, 0x0DFB3C, 0 },  // Min03 5 <- MinDestBoS 0
		{ 0, 0x0AA778, 10, 0, 0x0229EE, 2 },  // Min03 10 <- MQ302 2
		{ 0, 0x0AA778, 10, 0, 0x0DDFDB, 0 },  // Min03 10 <- Min301 0
		{ 0, 0x0AA778, 10, 0, 0x0DDFDB, 1 },  // Min03 10 <- Min301 1
		{ 0, 0x0AA778, 10, 0, 0x0DFB3C, 0 },  // Min03 10 <- MinDestBoS 0
		{ 0, 0x0AA778, 20, 0, 0x0229EE, 2 },  // Min03 20 <- MQ302 2
		{ 0, 0x0AA778, 20, 0, 0x0DDFDB, 0 },  // Min03 20 <- Min301 0
		{ 0, 0x0AA778, 20, 0, 0x0DDFDB, 1 },  // Min03 20 <- Min301 1
		{ 0, 0x0AA778, 20, 0, 0x0DFB3C, 0 },  // Min03 20 <- MinDestBoS 0
		{ 0, 0x0AA778, 50, 0, 0x0229EE, 2 },  // Min03 50 <- MQ302 2
		{ 0, 0x0AA778, 50, 0, 0x0DDFDB, 0 },  // Min03 50 <- Min301 0
		{ 0, 0x0AA778, 50, 0, 0x0DDFDB, 1 },  // Min03 50 <- Min301 1
		{ 0, 0x0AA778, 50, 0, 0x0DFB3C, 0 },  // Min03 50 <- MinDestBoS 0
		{ 0, 0x0AA778, 150, 0, 0x0229EE, 2 },  // Min03 150 <- MQ302 2
		{ 0, 0x0AA778, 150, 0, 0x0DDFDB, 0 },  // Min03 150 <- Min301 0
		{ 0, 0x0AA778, 150, 0, 0x0DDFDB, 1 },  // Min03 150 <- Min301 1
		{ 0, 0x0AA778, 150, 0, 0x0DFB3C, 0 },  // Min03 150 <- MinDestBoS 0
		{ 0, 0x0AA778, 550, 0, 0x0229EE, 2 },  // Min03 550 <- MQ302 2
		{ 0, 0x0AA778, 550, 0, 0x0DDFDB, 0 },  // Min03 550 <- Min301 0
		{ 0, 0x0AA778, 550, 0, 0x0DDFDB, 1 },  // Min03 550 <- Min301 1
		{ 0, 0x0AA778, 550, 0, 0x0DFB3C, 0 },  // Min03 550 <- MinDestBoS 0
		{ 0, 0x0AA778, 560, 0, 0x0229EE, 2 },  // Min03 560 <- MQ302 2
		{ 0, 0x0AA778, 560, 0, 0x0DDFDB, 0 },  // Min03 560 <- Min301 0
		{ 0, 0x0AA778, 560, 0, 0x0DDFDB, 1 },  // Min03 560 <- Min301 1
		{ 0, 0x0AA778, 560, 0, 0x0DFB3C, 0 },  // Min03 560 <- MinDestBoS 0
		{ 0, 0x0AA778, 570, 0, 0x0229EE, 2 },  // Min03 570 <- MQ302 2
		{ 0, 0x0AA778, 570, 0, 0x0DDFDB, 0 },  // Min03 570 <- Min301 0
		{ 0, 0x0AA778, 570, 0, 0x0DDFDB, 1 },  // Min03 570 <- Min301 1
		{ 0, 0x0AA778, 570, 0, 0x0DFB3C, 0 },  // Min03 570 <- MinDestBoS 0
		{ 0, 0x0AC7B3, 10, 0, 0x0AC7B3, 0 },  // Inst306 10 <- Inst306 0
		{ 0, 0x0AC7B3, 1500, 0, 0x0229EE, 0 },  // Inst306 1500 <- MQ302 0
		{ 0, 0x0AC7B3, 1500, 0, 0x0229EE, 1 },  // Inst306 1500 <- MQ302 1
		{ 0, 0x0AC7B3, 1500, 0, 0x0229EE, 2 },  // Inst306 1500 <- MQ302 2
		{ 0, 0x0AC7B3, 1500, 0, 0x0229EE, 3 },  // Inst306 1500 <- MQ302 3
		{ 0, 0x0AC7B3, 1500, 0, 0x043275, 1 },  // Inst306 1500 <- RR303 1
		{ 0, 0x0AC7B3, 1500, 0, 0x06D646, 1 },  // Inst306 1500 <- DN084 1
		{ 0, 0x0AC7B3, 1500, 0, 0x06D646, 2 },  // Inst306 1500 <- DN084 2
		{ 0, 0x0AC7B3, 1500, 0, 0x06D646, 3 },  // Inst306 1500 <- DN084 3
		{ 0, 0x0AC7B3, 1500, 0, 0x06D646, 4 },  // Inst306 1500 <- DN084 4
		{ 0, 0x0AC7B3, 1500, 0, 0x06D646, 5 },  // Inst306 1500 <- DN084 5
		{ 0, 0x0AC7B3, 1500, 0, 0x06D646, 6 },  // Inst306 1500 <- DN084 6
		{ 0, 0x0AC7B3, 1500, 0, 0x06D646, 7 },  // Inst306 1500 <- DN084 7
		{ 0, 0x0AC7B3, 1500, 0, 0x06D646, 8 },  // Inst306 1500 <- DN084 8
		{ 0, 0x0AC7B3, 1500, 0, 0x06D646, 9 },  // Inst306 1500 <- DN084 9
		{ 0, 0x0AC7B3, 1500, 0, 0x0C9B0B, 50 },  // Inst306 1500 <- MQ00 50
		{ 0, 0x0AC7B3, 1500, 0, 0x0C9B0B, 60 },  // Inst306 1500 <- MQ00 60
		{ 0, 0x0AC7B3, 1500, 0, 0x0DDFDB, 0 },  // Inst306 1500 <- Min301 0
		{ 0, 0x0AC7B3, 1500, 0, 0x0DDFDB, 1 },  // Inst306 1500 <- Min301 1
		{ 0, 0x0AC7B3, 1500, 0, 0x0DFB3C, 0 },  // Inst306 1500 <- MinDestBoS 0
		{ 0, 0x0AC7B3, 1500, 0, 0x0FDC8C, 1 },  // Inst306 1500 <- BoS303 1
		{ 0, 0x0AC7B3, 1500, 0, 0x0FDC8C, 2 },  // Inst306 1500 <- BoS303 2
		{ 0, 0x0AC7B3, 1500, 0, 0x10C64C, 10 },  // Inst306 1500 <- MQ302RR 10
		{ 0, 0x0AC7B3, 1500, 0, 0x142FD3, 1 },  // Inst306 1500 <- RR304 1
		{ 0, 0x0AC7B3, 1500, 0, 0x142FD3, 20 },  // Inst306 1500 <- RR304 20
		{ 0, 0x0AC7B3, 1500, 0, 0x142FD3, 25 },  // Inst306 1500 <- RR304 25
		{ 0, 0x0AC7B3, 1500, 0, 0x142FD3, 30 },  // Inst306 1500 <- RR304 30
		{ 0, 0x0AC7B3, 1500, 0, 0x173ED9, 0 },  // Inst306 1500 <- BoS304 0
		{ 0, 0x0AC7B3, 1500, 0, 0x173ED9, 1 },  // Inst306 1500 <- BoS304 1
		{ 0, 0x0AC7B3, 1500, 0, 0x173ED9, 2 },  // Inst306 1500 <- BoS304 2
		{ 0, 0x0AC7B3, 1500, 0, 0x174029, 0 },  // Inst306 1500 <- Inst307Fight 0
		{ 0, 0x0AC7B3, 1500, 0, 0x174029, 1 },  // Inst306 1500 <- Inst307Fight 1
		{ 0, 0x0AC7B3, 1500, 0, 0x174029, 2 },  // Inst306 1500 <- Inst307Fight 2
		{ 0, 0x0AC7B3, 1500, 0, 0x174029, 3 },  // Inst306 1500 <- Inst307Fight 3
		{ 0, 0x0AC7B3, 1500, 0, 0x174029, 4 },  // Inst306 1500 <- Inst307Fight 4
		{ 0, 0x0AC7B3, 1500, 0, 0x174029, 5 },  // Inst306 1500 <- Inst307Fight 5
		{ 0, 0x0AC7B3, 1500, 0, 0x174029, 6 },  // Inst306 1500 <- Inst307Fight 6
		{ 0, 0x0AC7B3, 1500, 0, 0x174029, 7 },  // Inst306 1500 <- Inst307Fight 7
		{ 0, 0x0AC7B3, 1500, 0, 0x174029, 8 },  // Inst306 1500 <- Inst307Fight 8
		{ 0, 0x0AD463, 100, 0, 0x0229EE, 2 },  // Min01Misc 100 <- MQ302 2
		{ 0, 0x0AD463, 100, 0, 0x0DDFDB, 0 },  // Min01Misc 100 <- Min301 0
		{ 0, 0x0AD463, 100, 0, 0x0DDFDB, 1 },  // Min01Misc 100 <- Min301 1
		{ 0, 0x0AD463, 100, 0, 0x0DFB3C, 0 },  // Min01Misc 100 <- MinDestBoS 0
		{ 0, 0x0ADCE5, 10, 0, 0x043275, 1 },  // BoSM04 10 <- RR303 1
		{ 0, 0x0ADCE5, 10, 0, 0x06D646, 2 },  // BoSM04 10 <- DN084 2
		{ 0, 0x0ADCE5, 10, 0, 0x06D646, 4 },  // BoSM04 10 <- DN084 4
		{ 0, 0x0ADCE5, 10, 0, 0x06D646, 6 },  // BoSM04 10 <- DN084 6
		{ 0, 0x0ADCE5, 10, 0, 0x06D646, 8 },  // BoSM04 10 <- DN084 8
		{ 0, 0x0ADCE5, 10, 0, 0x0ADCE5, 0 },  // BoSM04 10 <- BoSM04 0
		{ 0, 0x0ADCE5, 10, 0, 0x0ADCE5, 1 },  // BoSM04 10 <- BoSM04 1
		{ 0, 0x0ADCE5, 10, 0, 0x0ADCE5, 2 },  // BoSM04 10 <- BoSM04 2
		{ 0, 0x0ADCE5, 10, 0, 0x0ADCE5, 3 },  // BoSM04 10 <- BoSM04 3
		{ 0, 0x0ADCE5, 10, 0, 0x0ADCE5, 4 },  // BoSM04 10 <- BoSM04 4
		{ 0, 0x0ADCE5, 10, 0, 0x142FD3, 1 },  // BoSM04 10 <- RR304 1
		{ 0, 0x0ADCE5, 10, 0, 0x142FD3, 20 },  // BoSM04 10 <- RR304 20
		{ 0, 0x0ADCE5, 10, 0, 0x142FD3, 25 },  // BoSM04 10 <- RR304 25
		{ 0, 0x0ADCE5, 10, 0, 0x142FD3, 30 },  // BoSM04 10 <- RR304 30
		{ 0, 0x0ADCE5, 10, 0, 0x145722, 0 },  // BoSM04 10 <- BoSM04Postquest 0
		{ 0, 0x0ADCE5, 10, 0, 0x174029, 0 },  // BoSM04 10 <- Inst307Fight 0
		{ 0, 0x0ADCE5, 10, 0, 0x174029, 1 },  // BoSM04 10 <- Inst307Fight 1
		{ 0, 0x0ADCE5, 10, 0, 0x174029, 2 },  // BoSM04 10 <- Inst307Fight 2
		{ 0, 0x0ADCE5, 10, 0, 0x174029, 3 },  // BoSM04 10 <- Inst307Fight 3
		{ 0, 0x0ADCE5, 10, 0, 0x174029, 4 },  // BoSM04 10 <- Inst307Fight 4
		{ 0, 0x0ADCE5, 10, 0, 0x174029, 5 },  // BoSM04 10 <- Inst307Fight 5
		{ 0, 0x0ADCE5, 10, 0, 0x174029, 6 },  // BoSM04 10 <- Inst307Fight 6
		{ 0, 0x0ADCE5, 10, 0, 0x174029, 7 },  // BoSM04 10 <- Inst307Fight 7
		{ 0, 0x0ADCE5, 10, 0, 0x174029, 8 },  // BoSM04 10 <- Inst307Fight 8
		{ 0, 0x0ADCE5, 11, 0, 0x043275, 1 },  // BoSM04 11 <- RR303 1
		{ 0, 0x0ADCE5, 11, 0, 0x06D646, 2 },  // BoSM04 11 <- DN084 2
		{ 0, 0x0ADCE5, 11, 0, 0x06D646, 4 },  // BoSM04 11 <- DN084 4
		{ 0, 0x0ADCE5, 11, 0, 0x06D646, 6 },  // BoSM04 11 <- DN084 6
		{ 0, 0x0ADCE5, 11, 0, 0x06D646, 8 },  // BoSM04 11 <- DN084 8
		{ 0, 0x0ADCE5, 11, 0, 0x142FD3, 1 },  // BoSM04 11 <- RR304 1
		{ 0, 0x0ADCE5, 11, 0, 0x142FD3, 20 },  // BoSM04 11 <- RR304 20
		{ 0, 0x0ADCE5, 11, 0, 0x142FD3, 25 },  // BoSM04 11 <- RR304 25
		{ 0, 0x0ADCE5, 11, 0, 0x142FD3, 30 },  // BoSM04 11 <- RR304 30
		{ 0, 0x0ADCE5, 11, 0, 0x174029, 0 },  // BoSM04 11 <- Inst307Fight 0
		{ 0, 0x0ADCE5, 11, 0, 0x174029, 1 },  // BoSM04 11 <- Inst307Fight 1
		{ 0, 0x0ADCE5, 11, 0, 0x174029, 2 },  // BoSM04 11 <- Inst307Fight 2
		{ 0, 0x0ADCE5, 11, 0, 0x174029, 3 },  // BoSM04 11 <- Inst307Fight 3
		{ 0, 0x0ADCE5, 11, 0, 0x174029, 4 },  // BoSM04 11 <- Inst307Fight 4
		{ 0, 0x0ADCE5, 11, 0, 0x174029, 5 },  // BoSM04 11 <- Inst307Fight 5
		{ 0, 0x0ADCE5, 11, 0, 0x174029, 6 },  // BoSM04 11 <- Inst307Fight 6
		{ 0, 0x0ADCE5, 11, 0, 0x174029, 7 },  // BoSM04 11 <- Inst307Fight 7
		{ 0, 0x0ADCE5, 11, 0, 0x174029, 8 },  // BoSM04 11 <- Inst307Fight 8
		{ 0, 0x0ADCE5, 254, 0, 0x043275, 1 },  // BoSM04 254 <- RR303 1
		{ 0, 0x0ADCE5, 254, 0, 0x06D646, 2 },  // BoSM04 254 <- DN084 2
		{ 0, 0x0ADCE5, 254, 0, 0x06D646, 4 },  // BoSM04 254 <- DN084 4
		{ 0, 0x0ADCE5, 254, 0, 0x06D646, 6 },  // BoSM04 254 <- DN084 6
		{ 0, 0x0ADCE5, 254, 0, 0x06D646, 8 },  // BoSM04 254 <- DN084 8
		{ 0, 0x0ADCE5, 254, 0, 0x142FD3, 1 },  // BoSM04 254 <- RR304 1
		{ 0, 0x0ADCE5, 254, 0, 0x142FD3, 20 },  // BoSM04 254 <- RR304 20
		{ 0, 0x0ADCE5, 254, 0, 0x142FD3, 25 },  // BoSM04 254 <- RR304 25
		{ 0, 0x0ADCE5, 254, 0, 0x142FD3, 30 },  // BoSM04 254 <- RR304 30
		{ 0, 0x0ADCE5, 254, 0, 0x174029, 0 },  // BoSM04 254 <- Inst307Fight 0
		{ 0, 0x0ADCE5, 254, 0, 0x174029, 1 },  // BoSM04 254 <- Inst307Fight 1
		{ 0, 0x0ADCE5, 254, 0, 0x174029, 2 },  // BoSM04 254 <- Inst307Fight 2
		{ 0, 0x0ADCE5, 254, 0, 0x174029, 3 },  // BoSM04 254 <- Inst307Fight 3
		{ 0, 0x0ADCE5, 254, 0, 0x174029, 4 },  // BoSM04 254 <- Inst307Fight 4
		{ 0, 0x0ADCE5, 254, 0, 0x174029, 5 },  // BoSM04 254 <- Inst307Fight 5
		{ 0, 0x0ADCE5, 254, 0, 0x174029, 6 },  // BoSM04 254 <- Inst307Fight 6
		{ 0, 0x0ADCE5, 254, 0, 0x174029, 7 },  // BoSM04 254 <- Inst307Fight 7
		{ 0, 0x0ADCE5, 254, 0, 0x174029, 8 },  // BoSM04 254 <- Inst307Fight 8
		{ 0, 0x0ADCE5, 255, 0, 0x043275, 1 },  // BoSM04 255 <- RR303 1
		{ 0, 0x0ADCE5, 255, 0, 0x06D646, 2 },  // BoSM04 255 <- DN084 2
		{ 0, 0x0ADCE5, 255, 0, 0x06D646, 4 },  // BoSM04 255 <- DN084 4
		{ 0, 0x0ADCE5, 255, 0, 0x06D646, 6 },  // BoSM04 255 <- DN084 6
		{ 0, 0x0ADCE5, 255, 0, 0x06D646, 8 },  // BoSM04 255 <- DN084 8
		{ 0, 0x0ADCE5, 255, 0, 0x142FD3, 1 },  // BoSM04 255 <- RR304 1
		{ 0, 0x0ADCE5, 255, 0, 0x142FD3, 20 },  // BoSM04 255 <- RR304 20
		{ 0, 0x0ADCE5, 255, 0, 0x142FD3, 25 },  // BoSM04 255 <- RR304 25
		{ 0, 0x0ADCE5, 255, 0, 0x142FD3, 30 },  // BoSM04 255 <- RR304 30
		{ 0, 0x0ADCE5, 255, 0, 0x174029, 0 },  // BoSM04 255 <- Inst307Fight 0
		{ 0, 0x0ADCE5, 255, 0, 0x174029, 1 },  // BoSM04 255 <- Inst307Fight 1
		{ 0, 0x0ADCE5, 255, 0, 0x174029, 2 },  // BoSM04 255 <- Inst307Fight 2
		{ 0, 0x0ADCE5, 255, 0, 0x174029, 3 },  // BoSM04 255 <- Inst307Fight 3
		{ 0, 0x0ADCE5, 255, 0, 0x174029, 4 },  // BoSM04 255 <- Inst307Fight 4
		{ 0, 0x0ADCE5, 255, 0, 0x174029, 5 },  // BoSM04 255 <- Inst307Fight 5
		{ 0, 0x0ADCE5, 255, 0, 0x174029, 6 },  // BoSM04 255 <- Inst307Fight 6
		{ 0, 0x0ADCE5, 255, 0, 0x174029, 7 },  // BoSM04 255 <- Inst307Fight 7
		{ 0, 0x0ADCE5, 255, 0, 0x174029, 8 },  // BoSM04 255 <- Inst307Fight 8
		{ 0, 0x0ADCE7, 10, 0, 0x043275, 1 },  // DN053 10 <- RR303 1
		{ 0, 0x0ADCE7, 10, 0, 0x06D646, 2 },  // DN053 10 <- DN084 2
		{ 0, 0x0ADCE7, 10, 0, 0x06D646, 4 },  // DN053 10 <- DN084 4
		{ 0, 0x0ADCE7, 10, 0, 0x06D646, 6 },  // DN053 10 <- DN084 6
		{ 0, 0x0ADCE7, 10, 0, 0x06D646, 8 },  // DN053 10 <- DN084 8
		{ 0, 0x0ADCE7, 10, 0, 0x0ADCE5, 0 },  // DN053 10 <- BoSM04 0
		{ 0, 0x0ADCE7, 10, 0, 0x0ADCE5, 1 },  // DN053 10 <- BoSM04 1
		{ 0, 0x0ADCE7, 10, 0, 0x0ADCE5, 2 },  // DN053 10 <- BoSM04 2
		{ 0, 0x0ADCE7, 10, 0, 0x0ADCE5, 3 },  // DN053 10 <- BoSM04 3
		{ 0, 0x0ADCE7, 10, 0, 0x0ADCE5, 4 },  // DN053 10 <- BoSM04 4
		{ 0, 0x0ADCE7, 10, 0, 0x142FD3, 1 },  // DN053 10 <- RR304 1
		{ 0, 0x0ADCE7, 10, 0, 0x142FD3, 20 },  // DN053 10 <- RR304 20
		{ 0, 0x0ADCE7, 10, 0, 0x142FD3, 25 },  // DN053 10 <- RR304 25
		{ 0, 0x0ADCE7, 10, 0, 0x142FD3, 30 },  // DN053 10 <- RR304 30
		{ 0, 0x0ADCE7, 10, 0, 0x145722, 0 },  // DN053 10 <- BoSM04Postquest 0
		{ 0, 0x0ADCE7, 10, 0, 0x174029, 0 },  // DN053 10 <- Inst307Fight 0
		{ 0, 0x0ADCE7, 10, 0, 0x174029, 1 },  // DN053 10 <- Inst307Fight 1
		{ 0, 0x0ADCE7, 10, 0, 0x174029, 2 },  // DN053 10 <- Inst307Fight 2
		{ 0, 0x0ADCE7, 10, 0, 0x174029, 3 },  // DN053 10 <- Inst307Fight 3
		{ 0, 0x0ADCE7, 10, 0, 0x174029, 4 },  // DN053 10 <- Inst307Fight 4
		{ 0, 0x0ADCE7, 10, 0, 0x174029, 5 },  // DN053 10 <- Inst307Fight 5
		{ 0, 0x0ADCE7, 10, 0, 0x174029, 6 },  // DN053 10 <- Inst307Fight 6
		{ 0, 0x0ADCE7, 10, 0, 0x174029, 7 },  // DN053 10 <- Inst307Fight 7
		{ 0, 0x0ADCE7, 10, 0, 0x174029, 8 },  // DN053 10 <- Inst307Fight 8
		{ 0, 0x0ADCE7, 20, 0, 0x0ADCE5, 0 },  // DN053 20 <- BoSM04 0
		{ 0, 0x0ADCE7, 20, 0, 0x0ADCE5, 1 },  // DN053 20 <- BoSM04 1
		{ 0, 0x0ADCE7, 20, 0, 0x0ADCE5, 2 },  // DN053 20 <- BoSM04 2
		{ 0, 0x0ADCE7, 20, 0, 0x0ADCE5, 3 },  // DN053 20 <- BoSM04 3
		{ 0, 0x0ADCE7, 20, 0, 0x0ADCE5, 4 },  // DN053 20 <- BoSM04 4
		{ 0, 0x0ADCE7, 31, 0, 0x145722, 0 },  // DN053 31 <- BoSM04Postquest 0
		{ 0, 0x0ADCE7, 50, 0, 0x145722, 0 },  // DN053 50 <- BoSM04Postquest 0
		{ 0, 0x0ADCE7, 51, 0, 0x145722, 0 },  // DN053 51 <- BoSM04Postquest 0
		{ 0, 0x0ADCE7, 52, 0, 0x145722, 0 },  // DN053 52 <- BoSM04Postquest 0
		{ 0, 0x0ADCE7, 55, 0, 0x145722, 0 },  // DN053 55 <- BoSM04Postquest 0
		{ 0, 0x0ADCE7, 60, 0, 0x145722, 0 },  // DN053 60 <- BoSM04Postquest 0
		{ 0, 0x0ADCE7, 61, 0, 0x145722, 0 },  // DN053 61 <- BoSM04Postquest 0
		{ 0, 0x0ADCE7, 62, 0, 0x145722, 0 },  // DN053 62 <- BoSM04Postquest 0
		{ 0, 0x0ADCE7, 63, 0, 0x145722, 0 },  // DN053 63 <- BoSM04Postquest 0
		{ 0, 0x0ADCE7, 64, 0, 0x145722, 0 },  // DN053 64 <- BoSM04Postquest 0
		{ 0, 0x0ADCE7, 65, 0, 0x145722, 0 },  // DN053 65 <- BoSM04Postquest 0
		{ 0, 0x0ADCE7, 66, 0, 0x145722, 0 },  // DN053 66 <- BoSM04Postquest 0
		{ 0, 0x0ADCE7, 255, 0, 0x043275, 1 },  // DN053 255 <- RR303 1
		{ 0, 0x0ADCE7, 255, 0, 0x06D646, 2 },  // DN053 255 <- DN084 2
		{ 0, 0x0ADCE7, 255, 0, 0x06D646, 4 },  // DN053 255 <- DN084 4
		{ 0, 0x0ADCE7, 255, 0, 0x06D646, 6 },  // DN053 255 <- DN084 6
		{ 0, 0x0ADCE7, 255, 0, 0x06D646, 8 },  // DN053 255 <- DN084 8
		{ 0, 0x0ADCE7, 255, 0, 0x142FD3, 1 },  // DN053 255 <- RR304 1
		{ 0, 0x0ADCE7, 255, 0, 0x142FD3, 20 },  // DN053 255 <- RR304 20
		{ 0, 0x0ADCE7, 255, 0, 0x142FD3, 25 },  // DN053 255 <- RR304 25
		{ 0, 0x0ADCE7, 255, 0, 0x142FD3, 30 },  // DN053 255 <- RR304 30
		{ 0, 0x0ADCE7, 255, 0, 0x174029, 0 },  // DN053 255 <- Inst307Fight 0
		{ 0, 0x0ADCE7, 255, 0, 0x174029, 1 },  // DN053 255 <- Inst307Fight 1
		{ 0, 0x0ADCE7, 255, 0, 0x174029, 2 },  // DN053 255 <- Inst307Fight 2
		{ 0, 0x0ADCE7, 255, 0, 0x174029, 3 },  // DN053 255 <- Inst307Fight 3
		{ 0, 0x0ADCE7, 255, 0, 0x174029, 4 },  // DN053 255 <- Inst307Fight 4
		{ 0, 0x0ADCE7, 255, 0, 0x174029, 5 },  // DN053 255 <- Inst307Fight 5
		{ 0, 0x0ADCE7, 255, 0, 0x174029, 6 },  // DN053 255 <- Inst307Fight 6
		{ 0, 0x0ADCE7, 255, 0, 0x174029, 7 },  // DN053 255 <- Inst307Fight 7
		{ 0, 0x0ADCE7, 255, 0, 0x174029, 8 },  // DN053 255 <- Inst307Fight 8
		{ 0, 0x0AE51C, 10, 0, 0x0B9F9D, 0 },  // BoS301 10 <- BoS302 0
		{ 0, 0x0AE51C, 10, 0, 0x0B9F9D, 1 },  // BoS301 10 <- BoS302 1
		{ 0, 0x0AE51C, 10, 0, 0x0B9F9D, 2 },  // BoS301 10 <- BoS302 2
		{ 0, 0x0AE51C, 10, 0, 0x0FDC8C, 0 },  // BoS301 10 <- BoS303 0
		{ 0, 0x0AE51C, 10, 0, 0x0FDC8C, 1 },  // BoS301 10 <- BoS303 1
		{ 0, 0x0AE51C, 10, 0, 0x0FDC8C, 2 },  // BoS301 10 <- BoS303 2
		{ 0, 0x0AE51C, 10, 0, 0x0FDC8C, 3 },  // BoS301 10 <- BoS303 3
		{ 0, 0x0AE51C, 10, 0, 0x107A1C, 0 },  // BoS301 10 <- BoS302B 0
		{ 0, 0x0AE51C, 10, 0, 0x145722, 0 },  // BoS301 10 <- BoSM04Postquest 0
		{ 0, 0x0AE51C, 10, 0, 0x173ED9, 0 },  // BoS301 10 <- BoS304 0
		{ 0, 0x0AE51C, 10, 0, 0x173ED9, 1 },  // BoS301 10 <- BoS304 1
		{ 0, 0x0AE51C, 10, 0, 0x173ED9, 2 },  // BoS301 10 <- BoS304 2
		{ 0, 0x0AE51C, 20, 0, 0x0B9F9D, 0 },  // BoS301 20 <- BoS302 0
		{ 0, 0x0AE51C, 20, 0, 0x0B9F9D, 1 },  // BoS301 20 <- BoS302 1
		{ 0, 0x0AE51C, 20, 0, 0x0B9F9D, 2 },  // BoS301 20 <- BoS302 2
		{ 0, 0x0AE51C, 20, 0, 0x0FDC8C, 0 },  // BoS301 20 <- BoS303 0
		{ 0, 0x0AE51C, 20, 0, 0x0FDC8C, 1 },  // BoS301 20 <- BoS303 1
		{ 0, 0x0AE51C, 20, 0, 0x0FDC8C, 2 },  // BoS301 20 <- BoS303 2
		{ 0, 0x0AE51C, 20, 0, 0x0FDC8C, 3 },  // BoS301 20 <- BoS303 3
		{ 0, 0x0AE51C, 20, 0, 0x107A1C, 0 },  // BoS301 20 <- BoS302B 0
		{ 0, 0x0AE51C, 20, 0, 0x173ED9, 0 },  // BoS301 20 <- BoS304 0
		{ 0, 0x0AE51C, 20, 0, 0x173ED9, 1 },  // BoS301 20 <- BoS304 1
		{ 0, 0x0AE51C, 20, 0, 0x173ED9, 2 },  // BoS301 20 <- BoS304 2
		{ 0, 0x0AE51C, 90, 0, 0x0ADCE5, 0 },  // BoS301 90 <- BoSM04 0
		{ 0, 0x0AE51C, 90, 0, 0x0ADCE5, 1 },  // BoS301 90 <- BoSM04 1
		{ 0, 0x0AE51C, 90, 0, 0x0ADCE5, 2 },  // BoS301 90 <- BoSM04 2
		{ 0, 0x0AE51C, 90, 0, 0x0ADCE5, 3 },  // BoS301 90 <- BoSM04 3
		{ 0, 0x0AE51C, 90, 0, 0x0ADCE5, 4 },  // BoS301 90 <- BoSM04 4
		{ 0, 0x0AE51C, 90, 0, 0x145722, 0 },  // BoS301 90 <- BoSM04Postquest 0
		{ 0, 0x0AE51C, 255, 0, 0x0B9F9D, 0 },  // BoS301 255 <- BoS302 0
		{ 0, 0x0AE51C, 255, 0, 0x0B9F9D, 1 },  // BoS301 255 <- BoS302 1
		{ 0, 0x0AE51C, 255, 0, 0x0B9F9D, 2 },  // BoS301 255 <- BoS302 2
		{ 0, 0x0AE51C, 255, 0, 0x0FDC8C, 0 },  // BoS301 255 <- BoS303 0
		{ 0, 0x0AE51C, 255, 0, 0x0FDC8C, 1 },  // BoS301 255 <- BoS303 1
		{ 0, 0x0AE51C, 255, 0, 0x0FDC8C, 2 },  // BoS301 255 <- BoS303 2
		{ 0, 0x0AE51C, 255, 0, 0x0FDC8C, 3 },  // BoS301 255 <- BoS303 3
		{ 0, 0x0AE51C, 255, 0, 0x107A1C, 0 },  // BoS301 255 <- BoS302B 0
		{ 0, 0x0AE51C, 255, 0, 0x145722, 0 },  // BoS301 255 <- BoSM04Postquest 0
		{ 0, 0x0AE51C, 255, 0, 0x173ED9, 0 },  // BoS301 255 <- BoS304 0
		{ 0, 0x0AE51C, 255, 0, 0x173ED9, 1 },  // BoS301 255 <- BoS304 1
		{ 0, 0x0AE51C, 255, 0, 0x173ED9, 2 },  // BoS301 255 <- BoS304 2
		{ 0, 0x0AE51C, 355, 0, 0x0229EE, 2 },  // BoS301 355 <- MQ302 2
		{ 0, 0x0AE51C, 355, 0, 0x043275, 1 },  // BoS301 355 <- RR303 1
		{ 0, 0x0AE51C, 355, 0, 0x06D646, 2 },  // BoS301 355 <- DN084 2
		{ 0, 0x0AE51C, 355, 0, 0x06D646, 4 },  // BoS301 355 <- DN084 4
		{ 0, 0x0AE51C, 355, 0, 0x06D646, 6 },  // BoS301 355 <- DN084 6
		{ 0, 0x0AE51C, 355, 0, 0x06D646, 8 },  // BoS301 355 <- DN084 8
		{ 0, 0x0AE51C, 355, 0, 0x142FD3, 1 },  // BoS301 355 <- RR304 1
		{ 0, 0x0AE51C, 355, 0, 0x142FD3, 20 },  // BoS301 355 <- RR304 20
		{ 0, 0x0AE51C, 355, 0, 0x142FD3, 25 },  // BoS301 355 <- RR304 25
		{ 0, 0x0AE51C, 355, 0, 0x142FD3, 30 },  // BoS301 355 <- RR304 30
		{ 0, 0x0AE51C, 355, 0, 0x174029, 0 },  // BoS301 355 <- Inst307Fight 0
		{ 0, 0x0AE51C, 355, 0, 0x174029, 1 },  // BoS301 355 <- Inst307Fight 1
		{ 0, 0x0AE51C, 355, 0, 0x174029, 2 },  // BoS301 355 <- Inst307Fight 2
		{ 0, 0x0AE51C, 355, 0, 0x174029, 3 },  // BoS301 355 <- Inst307Fight 3
		{ 0, 0x0AE51C, 355, 0, 0x174029, 4 },  // BoS301 355 <- Inst307Fight 4
		{ 0, 0x0AE51C, 355, 0, 0x174029, 5 },  // BoS301 355 <- Inst307Fight 5
		{ 0, 0x0AE51C, 355, 0, 0x174029, 6 },  // BoS301 355 <- Inst307Fight 6
		{ 0, 0x0AE51C, 355, 0, 0x174029, 7 },  // BoS301 355 <- Inst307Fight 7
		{ 0, 0x0AE51C, 355, 0, 0x174029, 8 },  // BoS301 355 <- Inst307Fight 8
		{ 0, 0x0B1752, 10, 0, 0x0229EE, 0 },  // MQ206 10 <- MQ302 0
		{ 0, 0x0B1752, 10, 0, 0x0229EE, 1 },  // MQ206 10 <- MQ302 1
		{ 0, 0x0B1752, 10, 0, 0x0229EE, 2 },  // MQ206 10 <- MQ302 2
		{ 0, 0x0B1752, 10, 0, 0x0229EE, 3 },  // MQ206 10 <- MQ302 3
		{ 0, 0x0B1752, 10, 0, 0x0B1752, 0 },  // MQ206 10 <- MQ206 0
		{ 0, 0x0B1752, 10, 0, 0x0DDFDB, 0 },  // MQ206 10 <- Min301 0
		{ 0, 0x0B1752, 10, 0, 0x0DDFDB, 1 },  // MQ206 10 <- Min301 1
		{ 0, 0x0B1752, 10, 0, 0x0DFB3C, 0 },  // MQ206 10 <- MinDestBoS 0
		{ 0, 0x0B1752, 100, 0, 0x0229EE, 0 },  // MQ206 100 <- MQ302 0
		{ 0, 0x0B1752, 100, 0, 0x0229EE, 1 },  // MQ206 100 <- MQ302 1
		{ 0, 0x0B1752, 100, 0, 0x0229EE, 2 },  // MQ206 100 <- MQ302 2
		{ 0, 0x0B1752, 100, 0, 0x0229EE, 3 },  // MQ206 100 <- MQ302 3
		{ 0, 0x0B1752, 100, 0, 0x0DDFDB, 0 },  // MQ206 100 <- Min301 0
		{ 0, 0x0B1752, 100, 0, 0x0DDFDB, 1 },  // MQ206 100 <- Min301 1
		{ 0, 0x0B1752, 100, 0, 0x0DFB3C, 0 },  // MQ206 100 <- MinDestBoS 0
		{ 0, 0x0B1752, 200, 0, 0x0229EE, 0 },  // MQ206 200 <- MQ302 0
		{ 0, 0x0B1752, 200, 0, 0x0229EE, 1 },  // MQ206 200 <- MQ302 1
		{ 0, 0x0B1752, 200, 0, 0x0229EE, 2 },  // MQ206 200 <- MQ302 2
		{ 0, 0x0B1752, 200, 0, 0x0229EE, 3 },  // MQ206 200 <- MQ302 3
		{ 0, 0x0B1752, 200, 0, 0x0DDFDB, 0 },  // MQ206 200 <- Min301 0
		{ 0, 0x0B1752, 200, 0, 0x0DDFDB, 1 },  // MQ206 200 <- Min301 1
		{ 0, 0x0B1752, 200, 0, 0x0DFB3C, 0 },  // MQ206 200 <- MinDestBoS 0
		{ 0, 0x0B1752, 300, 0, 0x0229EE, 1 },  // MQ206 300 <- MQ302 1
		{ 0, 0x0B1752, 300, 0, 0x0229EE, 2 },  // MQ206 300 <- MQ302 2
		{ 0, 0x0B1752, 300, 0, 0x0229EE, 3 },  // MQ206 300 <- MQ302 3
		{ 0, 0x0B1752, 300, 0, 0x0DDFDB, 0 },  // MQ206 300 <- Min301 0
		{ 0, 0x0B1752, 300, 0, 0x0DDFDB, 1 },  // MQ206 300 <- Min301 1
		{ 0, 0x0B1752, 300, 0, 0x0DFB3C, 0 },  // MQ206 300 <- MinDestBoS 0
		{ 0, 0x0B1752, 320, 0, 0x0229EE, 1 },  // MQ206 320 <- MQ302 1
		{ 0, 0x0B1752, 320, 0, 0x0229EE, 3 },  // MQ206 320 <- MQ302 3
		{ 0, 0x0B1752, 375, 0, 0x0229EE, 1 },  // MQ206 375 <- MQ302 1
		{ 0, 0x0B1752, 375, 0, 0x0229EE, 3 },  // MQ206 375 <- MQ302 3
		{ 0, 0x0B1752, 600, 0, 0x0B2D48, 5 },  // MQ206 600 <- RR201 5
		{ 0, 0x0B1752, 600, 0, 0x0B2D48, 10 },  // MQ206 600 <- RR201 10
		{ 0, 0x0B1752, 600, 0, 0x0B2D48, 15 },  // MQ206 600 <- RR201 15
		{ 0, 0x0B1752, 600, 0, 0x0B2D48, 20 },  // MQ206 600 <- RR201 20
		{ 0, 0x0B1752, 600, 0, 0x0B2D48, 25 },  // MQ206 600 <- RR201 25
		{ 0, 0x0B1752, 600, 0, 0x185E58, 1 },  // MQ206 600 <- RRAct3Pickup 1
		{ 0, 0x0B1752, 600, 0, 0x185E58, 2 },  // MQ206 600 <- RRAct3Pickup 2
		{ 0, 0x0B1752, 1000, 0, 0x185E58, 1 },  // MQ206 1000 <- RRAct3Pickup 1
		{ 0, 0x0B1752, 1000, 0, 0x185E58, 2 },  // MQ206 1000 <- RRAct3Pickup 2
		{ 0, 0x0B1752, 1200, 0, 0x0ADCE5, 0 },  // MQ206 1200 <- BoSM04 0
		{ 0, 0x0B1752, 1200, 0, 0x0ADCE5, 1 },  // MQ206 1200 <- BoSM04 1
		{ 0, 0x0B1752, 1200, 0, 0x0ADCE5, 2 },  // MQ206 1200 <- BoSM04 2
		{ 0, 0x0B1752, 1200, 0, 0x0ADCE5, 3 },  // MQ206 1200 <- BoSM04 3
		{ 0, 0x0B1752, 1200, 0, 0x0ADCE5, 4 },  // MQ206 1200 <- BoSM04 4
		{ 0, 0x0B1752, 2000, 0, 0x0229EE, 2 },  // MQ206 2000 <- MQ302 2
		{ 0, 0x0B1752, 2000, 0, 0x0ADCE5, 0 },  // MQ206 2000 <- BoSM04 0
		{ 0, 0x0B1752, 2000, 0, 0x0ADCE5, 1 },  // MQ206 2000 <- BoSM04 1
		{ 0, 0x0B1752, 2000, 0, 0x0ADCE5, 2 },  // MQ206 2000 <- BoSM04 2
		{ 0, 0x0B1752, 2000, 0, 0x0ADCE5, 3 },  // MQ206 2000 <- BoSM04 3
		{ 0, 0x0B1752, 2000, 0, 0x0ADCE5, 4 },  // MQ206 2000 <- BoSM04 4
		{ 0, 0x0B1752, 2000, 0, 0x0DDFDB, 0 },  // MQ206 2000 <- Min301 0
		{ 0, 0x0B1752, 2000, 0, 0x0DDFDB, 1 },  // MQ206 2000 <- Min301 1
		{ 0, 0x0B1752, 2000, 0, 0x0DFB3C, 0 },  // MQ206 2000 <- MinDestBoS 0
		{ 0, 0x0B1D79, 10, 0, 0x0229EE, 2 },  // BoSM01 10 <- MQ302 2
		{ 0, 0x0B1D79, 10, 0, 0x043275, 1 },  // BoSM01 10 <- RR303 1
		{ 0, 0x0B1D79, 10, 0, 0x04402C, 0 },  // BoSM01 10 <- BoSM02 0
		{ 0, 0x0B1D79, 10, 0, 0x04402C, 1 },  // BoSM01 10 <- BoSM02 1
		{ 0, 0x0B1D79, 10, 0, 0x04402C, 2 },  // BoSM01 10 <- BoSM02 2
		{ 0, 0x0B1D79, 10, 0, 0x04402C, 3 },  // BoSM01 10 <- BoSM02 3
		{ 0, 0x0B1D79, 10, 0, 0x04402C, 4 },  // BoSM01 10 <- BoSM02 4
		{ 0, 0x0B1D79, 10, 0, 0x04402C, 5 },  // BoSM01 10 <- BoSM02 5
		{ 0, 0x0B1D79, 10, 0, 0x04402C, 6 },  // BoSM01 10 <- BoSM02 6
		{ 0, 0x0B1D79, 10, 0, 0x04402C, 7 },  // BoSM01 10 <- BoSM02 7
		{ 0, 0x0B1D79, 10, 0, 0x04402C, 8 },  // BoSM01 10 <- BoSM02 8
		{ 0, 0x0B1D79, 10, 0, 0x04402C, 9 },  // BoSM01 10 <- BoSM02 9
		{ 0, 0x0B1D79, 10, 0, 0x06D646, 2 },  // BoSM01 10 <- DN084 2
		{ 0, 0x0B1D79, 10, 0, 0x06D646, 4 },  // BoSM01 10 <- DN084 4
		{ 0, 0x0B1D79, 10, 0, 0x06D646, 6 },  // BoSM01 10 <- DN084 6
		{ 0, 0x0B1D79, 10, 0, 0x06D646, 8 },  // BoSM01 10 <- DN084 8
		{ 0, 0x0B1D79, 10, 0, 0x0ADCE5, 0 },  // BoSM01 10 <- BoSM04 0
		{ 0, 0x0B1D79, 10, 0, 0x0ADCE5, 1 },  // BoSM01 10 <- BoSM04 1
		{ 0, 0x0B1D79, 10, 0, 0x0ADCE5, 2 },  // BoSM01 10 <- BoSM04 2
		{ 0, 0x0B1D79, 10, 0, 0x0ADCE5, 3 },  // BoSM01 10 <- BoSM04 3
		{ 0, 0x0B1D79, 10, 0, 0x0ADCE5, 4 },  // BoSM01 10 <- BoSM04 4
		{ 0, 0x0B1D79, 10, 0, 0x0B1D79, 0 },  // BoSM01 10 <- BoSM01 0
		{ 0, 0x0B1D79, 10, 0, 0x0B1D79, 1 },  // BoSM01 10 <- BoSM01 1
		{ 0, 0x0B1D79, 10, 0, 0x0B1D79, 2 },  // BoSM01 10 <- BoSM01 2
		{ 0, 0x0B1D79, 10, 0, 0x0B1D79, 3 },  // BoSM01 10 <- BoSM01 3
		{ 0, 0x0B1D79, 10, 0, 0x0B1D79, 4 },  // BoSM01 10 <- BoSM01 4
		{ 0, 0x0B1D79, 10, 0, 0x0B1D79, 5 },  // BoSM01 10 <- BoSM01 5
		{ 0, 0x0B1D79, 10, 0, 0x0B1D79, 6 },  // BoSM01 10 <- BoSM01 6
		{ 0, 0x0B1D79, 10, 0, 0x0B1D79, 7 },  // BoSM01 10 <- BoSM01 7
		{ 0, 0x0B1D79, 10, 0, 0x0B1D79, 8 },  // BoSM01 10 <- BoSM01 8
		{ 0, 0x0B1D79, 10, 0, 0x0B1D79, 9 },  // BoSM01 10 <- BoSM01 9
		{ 0, 0x0B1D79, 10, 0, 0x0B9F9D, 0 },  // BoSM01 10 <- BoS302 0
		{ 0, 0x0B1D79, 10, 0, 0x0B9F9D, 1 },  // BoSM01 10 <- BoS302 1
		{ 0, 0x0B1D79, 10, 0, 0x0B9F9D, 2 },  // BoSM01 10 <- BoS302 2
		{ 0, 0x0B1D79, 10, 0, 0x0FDC8C, 0 },  // BoSM01 10 <- BoS303 0
		{ 0, 0x0B1D79, 10, 0, 0x0FDC8C, 1 },  // BoSM01 10 <- BoS303 1
		{ 0, 0x0B1D79, 10, 0, 0x0FDC8C, 2 },  // BoSM01 10 <- BoS303 2
		{ 0, 0x0B1D79, 10, 0, 0x0FDC8C, 3 },  // BoSM01 10 <- BoS303 3
		{ 0, 0x0B1D79, 10, 0, 0x107A1C, 0 },  // BoSM01 10 <- BoS302B 0
		{ 0, 0x0B1D79, 10, 0, 0x142EDC, 0 },  // BoSM01 10 <- BoSM00 0
		{ 0, 0x0B1D79, 10, 0, 0x142FD3, 1 },  // BoSM01 10 <- RR304 1
		{ 0, 0x0B1D79, 10, 0, 0x142FD3, 20 },  // BoSM01 10 <- RR304 20
		{ 0, 0x0B1D79, 10, 0, 0x142FD3, 25 },  // BoSM01 10 <- RR304 25
		{ 0, 0x0B1D79, 10, 0, 0x142FD3, 30 },  // BoSM01 10 <- RR304 30
		{ 0, 0x0B1D79, 10, 0, 0x173ED9, 0 },  // BoSM01 10 <- BoS304 0
		{ 0, 0x0B1D79, 10, 0, 0x173ED9, 1 },  // BoSM01 10 <- BoS304 1
		{ 0, 0x0B1D79, 10, 0, 0x173ED9, 2 },  // BoSM01 10 <- BoS304 2
		{ 0, 0x0B1D79, 10, 0, 0x174029, 0 },  // BoSM01 10 <- Inst307Fight 0
		{ 0, 0x0B1D79, 10, 0, 0x174029, 1 },  // BoSM01 10 <- Inst307Fight 1
		{ 0, 0x0B1D79, 10, 0, 0x174029, 2 },  // BoSM01 10 <- Inst307Fight 2
		{ 0, 0x0B1D79, 10, 0, 0x174029, 3 },  // BoSM01 10 <- Inst307Fight 3
		{ 0, 0x0B1D79, 10, 0, 0x174029, 4 },  // BoSM01 10 <- Inst307Fight 4
		{ 0, 0x0B1D79, 10, 0, 0x174029, 5 },  // BoSM01 10 <- Inst307Fight 5
		{ 0, 0x0B1D79, 10, 0, 0x174029, 6 },  // BoSM01 10 <- Inst307Fight 6
		{ 0, 0x0B1D79, 10, 0, 0x174029, 7 },  // BoSM01 10 <- Inst307Fight 7
		{ 0, 0x0B1D79, 10, 0, 0x174029, 8 },  // BoSM01 10 <- Inst307Fight 8
		{ 0, 0x0B1D79, 10, 2, 0x000801, 0 },  // BoSM01 10 <- DLC01MQ02 0
		{ 0, 0x0B1D79, 10, 2, 0x0010F5, 0 },  // BoSM01 10 <- DLC01MQ05 0
		{ 0, 0x0B1D79, 10, 2, 0x002833, 0 },  // BoSM01 10 <- DLC01MQ04 0
		{ 0, 0x0B1D79, 10, 2, 0x002833, 1 },  // BoSM01 10 <- DLC01MQ04 1
		{ 0, 0x0B1D79, 10, 2, 0x002833, 2 },  // BoSM01 10 <- DLC01MQ04 2
		{ 0, 0x0B1D79, 10, 2, 0x002833, 3 },  // BoSM01 10 <- DLC01MQ04 3
		{ 0, 0x0B1D79, 11, 0, 0x043275, 1 },  // BoSM01 11 <- RR303 1
		{ 0, 0x0B1D79, 11, 0, 0x06D646, 2 },  // BoSM01 11 <- DN084 2
		{ 0, 0x0B1D79, 11, 0, 0x06D646, 4 },  // BoSM01 11 <- DN084 4
		{ 0, 0x0B1D79, 11, 0, 0x06D646, 6 },  // BoSM01 11 <- DN084 6
		{ 0, 0x0B1D79, 11, 0, 0x06D646, 8 },  // BoSM01 11 <- DN084 8
		{ 0, 0x0B1D79, 11, 0, 0x142FD3, 1 },  // BoSM01 11 <- RR304 1
		{ 0, 0x0B1D79, 11, 0, 0x142FD3, 20 },  // BoSM01 11 <- RR304 20
		{ 0, 0x0B1D79, 11, 0, 0x142FD3, 25 },  // BoSM01 11 <- RR304 25
		{ 0, 0x0B1D79, 11, 0, 0x142FD3, 30 },  // BoSM01 11 <- RR304 30
		{ 0, 0x0B1D79, 11, 0, 0x174029, 0 },  // BoSM01 11 <- Inst307Fight 0
		{ 0, 0x0B1D79, 11, 0, 0x174029, 1 },  // BoSM01 11 <- Inst307Fight 1
		{ 0, 0x0B1D79, 11, 0, 0x174029, 2 },  // BoSM01 11 <- Inst307Fight 2
		{ 0, 0x0B1D79, 11, 0, 0x174029, 3 },  // BoSM01 11 <- Inst307Fight 3
		{ 0, 0x0B1D79, 11, 0, 0x174029, 4 },  // BoSM01 11 <- Inst307Fight 4
		{ 0, 0x0B1D79, 11, 0, 0x174029, 5 },  // BoSM01 11 <- Inst307Fight 5
		{ 0, 0x0B1D79, 11, 0, 0x174029, 6 },  // BoSM01 11 <- Inst307Fight 6
		{ 0, 0x0B1D79, 11, 0, 0x174029, 7 },  // BoSM01 11 <- Inst307Fight 7
		{ 0, 0x0B1D79, 11, 0, 0x174029, 8 },  // BoSM01 11 <- Inst307Fight 8
		{ 0, 0x0B1D79, 12, 0, 0x0229EE, 2 },  // BoSM01 12 <- MQ302 2
		{ 0, 0x0B1D79, 12, 0, 0x043275, 1 },  // BoSM01 12 <- RR303 1
		{ 0, 0x0B1D79, 12, 0, 0x06D646, 2 },  // BoSM01 12 <- DN084 2
		{ 0, 0x0B1D79, 12, 0, 0x06D646, 4 },  // BoSM01 12 <- DN084 4
		{ 0, 0x0B1D79, 12, 0, 0x06D646, 6 },  // BoSM01 12 <- DN084 6
		{ 0, 0x0B1D79, 12, 0, 0x06D646, 8 },  // BoSM01 12 <- DN084 8
		{ 0, 0x0B1D79, 12, 0, 0x142FD3, 1 },  // BoSM01 12 <- RR304 1
		{ 0, 0x0B1D79, 12, 0, 0x142FD3, 20 },  // BoSM01 12 <- RR304 20
		{ 0, 0x0B1D79, 12, 0, 0x142FD3, 25 },  // BoSM01 12 <- RR304 25
		{ 0, 0x0B1D79, 12, 0, 0x142FD3, 30 },  // BoSM01 12 <- RR304 30
		{ 0, 0x0B1D79, 12, 0, 0x174029, 0 },  // BoSM01 12 <- Inst307Fight 0
		{ 0, 0x0B1D79, 12, 0, 0x174029, 1 },  // BoSM01 12 <- Inst307Fight 1
		{ 0, 0x0B1D79, 12, 0, 0x174029, 2 },  // BoSM01 12 <- Inst307Fight 2
		{ 0, 0x0B1D79, 12, 0, 0x174029, 3 },  // BoSM01 12 <- Inst307Fight 3
		{ 0, 0x0B1D79, 12, 0, 0x174029, 4 },  // BoSM01 12 <- Inst307Fight 4
		{ 0, 0x0B1D79, 12, 0, 0x174029, 5 },  // BoSM01 12 <- Inst307Fight 5
		{ 0, 0x0B1D79, 12, 0, 0x174029, 6 },  // BoSM01 12 <- Inst307Fight 6
		{ 0, 0x0B1D79, 12, 0, 0x174029, 7 },  // BoSM01 12 <- Inst307Fight 7
		{ 0, 0x0B1D79, 12, 0, 0x174029, 8 },  // BoSM01 12 <- Inst307Fight 8
		{ 0, 0x0B1D79, 13, 0, 0x0229EE, 2 },  // BoSM01 13 <- MQ302 2
		{ 0, 0x0B1D79, 14, 0, 0x0B9F9D, 1 },  // BoSM01 14 <- BoS302 1
		{ 0, 0x0B1D79, 14, 0, 0x0B9F9D, 2 },  // BoSM01 14 <- BoS302 2
		{ 0, 0x0B1D79, 30, 0, 0x04402C, 0 },  // BoSM01 30 <- BoSM02 0
		{ 0, 0x0B1D79, 30, 0, 0x04402C, 1 },  // BoSM01 30 <- BoSM02 1
		{ 0, 0x0B1D79, 30, 0, 0x04402C, 2 },  // BoSM01 30 <- BoSM02 2
		{ 0, 0x0B1D79, 30, 0, 0x04402C, 3 },  // BoSM01 30 <- BoSM02 3
		{ 0, 0x0B1D79, 30, 0, 0x04402C, 4 },  // BoSM01 30 <- BoSM02 4
		{ 0, 0x0B1D79, 30, 0, 0x04402C, 5 },  // BoSM01 30 <- BoSM02 5
		{ 0, 0x0B1D79, 30, 0, 0x04402C, 6 },  // BoSM01 30 <- BoSM02 6
		{ 0, 0x0B1D79, 30, 0, 0x04402C, 7 },  // BoSM01 30 <- BoSM02 7
		{ 0, 0x0B1D79, 30, 0, 0x04402C, 8 },  // BoSM01 30 <- BoSM02 8
		{ 0, 0x0B1D79, 30, 0, 0x04402C, 9 },  // BoSM01 30 <- BoSM02 9
		{ 0, 0x0B1D79, 30, 0, 0x0ADCE5, 0 },  // BoSM01 30 <- BoSM04 0
		{ 0, 0x0B1D79, 30, 0, 0x0ADCE5, 1 },  // BoSM01 30 <- BoSM04 1
		{ 0, 0x0B1D79, 30, 0, 0x0ADCE5, 2 },  // BoSM01 30 <- BoSM04 2
		{ 0, 0x0B1D79, 30, 0, 0x0ADCE5, 3 },  // BoSM01 30 <- BoSM04 3
		{ 0, 0x0B1D79, 30, 0, 0x0ADCE5, 4 },  // BoSM01 30 <- BoSM04 4
		{ 0, 0x0B1D79, 200, 0, 0x04402C, 0 },  // BoSM01 200 <- BoSM02 0
		{ 0, 0x0B1D79, 200, 0, 0x04402C, 1 },  // BoSM01 200 <- BoSM02 1
		{ 0, 0x0B1D79, 200, 0, 0x04402C, 2 },  // BoSM01 200 <- BoSM02 2
		{ 0, 0x0B1D79, 200, 0, 0x04402C, 3 },  // BoSM01 200 <- BoSM02 3
		{ 0, 0x0B1D79, 200, 0, 0x04402C, 4 },  // BoSM01 200 <- BoSM02 4
		{ 0, 0x0B1D79, 200, 0, 0x04402C, 5 },  // BoSM01 200 <- BoSM02 5
		{ 0, 0x0B1D79, 200, 0, 0x04402C, 6 },  // BoSM01 200 <- BoSM02 6
		{ 0, 0x0B1D79, 200, 0, 0x04402C, 7 },  // BoSM01 200 <- BoSM02 7
		{ 0, 0x0B1D79, 200, 0, 0x04402C, 8 },  // BoSM01 200 <- BoSM02 8
		{ 0, 0x0B1D79, 200, 0, 0x04402C, 9 },  // BoSM01 200 <- BoSM02 9
		{ 0, 0x0B1D79, 200, 0, 0x0ADCE5, 0 },  // BoSM01 200 <- BoSM04 0
		{ 0, 0x0B1D79, 200, 0, 0x0ADCE5, 1 },  // BoSM01 200 <- BoSM04 1
		{ 0, 0x0B1D79, 200, 0, 0x0ADCE5, 2 },  // BoSM01 200 <- BoSM04 2
		{ 0, 0x0B1D79, 200, 0, 0x0ADCE5, 3 },  // BoSM01 200 <- BoSM04 3
		{ 0, 0x0B1D79, 200, 0, 0x0ADCE5, 4 },  // BoSM01 200 <- BoSM04 4
		{ 0, 0x0B1D79, 255, 0, 0x04402C, 0 },  // BoSM01 255 <- BoSM02 0
		{ 0, 0x0B1D79, 255, 0, 0x04402C, 1 },  // BoSM01 255 <- BoSM02 1
		{ 0, 0x0B1D79, 255, 0, 0x04402C, 2 },  // BoSM01 255 <- BoSM02 2
		{ 0, 0x0B1D79, 255, 0, 0x04402C, 3 },  // BoSM01 255 <- BoSM02 3
		{ 0, 0x0B1D79, 255, 0, 0x04402C, 4 },  // BoSM01 255 <- BoSM02 4
		{ 0, 0x0B1D79, 255, 0, 0x04402C, 5 },  // BoSM01 255 <- BoSM02 5
		{ 0, 0x0B1D79, 255, 0, 0x04402C, 6 },  // BoSM01 255 <- BoSM02 6
		{ 0, 0x0B1D79, 255, 0, 0x04402C, 7 },  // BoSM01 255 <- BoSM02 7
		{ 0, 0x0B1D79, 255, 0, 0x04402C, 8 },  // BoSM01 255 <- BoSM02 8
		{ 0, 0x0B1D79, 255, 0, 0x04402C, 9 },  // BoSM01 255 <- BoSM02 9
		{ 0, 0x0B26BC, 1000, 0, 0x0229EE, 3 },  // MQ206RR 1000 <- MQ302 3
		{ 0, 0x0B26BC, 1050, 0, 0x0229EE, 3 },  // MQ206RR 1050 <- MQ302 3
		{ 0, 0x0B26BC, 1100, 0, 0x0229EE, 3 },  // MQ206RR 1100 <- MQ302 3
		{ 0, 0x0B26BD, 1000, 0, 0x0229EE, 1 },  // MQ206BoS 1000 <- MQ302 1
		{ 0, 0x0B26BD, 1050, 0, 0x0229EE, 1 },  // MQ206BoS 1050 <- MQ302 1
		{ 0, 0x0B26BD, 1100, 0, 0x0229EE, 1 },  // MQ206BoS 1100 <- MQ302 1
		{ 0, 0x0B26BD, 1375, 0, 0x185E58, 2 },  // MQ206BoS 1375 <- RRAct3Pickup 2
		{ 0, 0x0B26BD, 1500, 0, 0x185E58, 2 },  // MQ206BoS 1500 <- RRAct3Pickup 2
		{ 0, 0x0B26BE, 1000, 0, 0x0229EE, 2 },  // MQ206Min 1000 <- MQ302 2
		{ 0, 0x0B26BE, 1000, 0, 0x0DDFDB, 0 },  // MQ206Min 1000 <- Min301 0
		{ 0, 0x0B26BE, 1000, 0, 0x0DDFDB, 1 },  // MQ206Min 1000 <- Min301 1
		{ 0, 0x0B26BE, 1000, 0, 0x0DFB3C, 0 },  // MQ206Min 1000 <- MinDestBoS 0
		{ 0, 0x0B26BE, 1350, 0, 0x185E58, 1 },  // MQ206Min 1350 <- RRAct3Pickup 1
		{ 0, 0x0B26BE, 1450, 0, 0x0229EE, 2 },  // MQ206Min 1450 <- MQ302 2
		{ 0, 0x0B26BE, 1450, 0, 0x0DDFDB, 0 },  // MQ206Min 1450 <- Min301 0
		{ 0, 0x0B26BE, 1450, 0, 0x0DDFDB, 1 },  // MQ206Min 1450 <- Min301 1
		{ 0, 0x0B26BE, 1450, 0, 0x0DFB3C, 0 },  // MQ206Min 1450 <- MinDestBoS 0
		{ 0, 0x0B26BE, 1500, 0, 0x185E58, 1 },  // MQ206Min 1500 <- RRAct3Pickup 1
		{ 0, 0x0B2D47, 5, 0, 0x0229EE, 0 },  // InstM03 5 <- MQ302 0
		{ 0, 0x0B2D47, 5, 0, 0x0229EE, 1 },  // InstM03 5 <- MQ302 1
		{ 0, 0x0B2D47, 5, 0, 0x0229EE, 2 },  // InstM03 5 <- MQ302 2
		{ 0, 0x0B2D47, 5, 0, 0x0229EE, 3 },  // InstM03 5 <- MQ302 3
		{ 0, 0x0B2D47, 5, 0, 0x043275, 1 },  // InstM03 5 <- RR303 1
		{ 0, 0x0B2D47, 5, 0, 0x06D646, 1 },  // InstM03 5 <- DN084 1
		{ 0, 0x0B2D47, 5, 0, 0x06D646, 2 },  // InstM03 5 <- DN084 2
		{ 0, 0x0B2D47, 5, 0, 0x06D646, 3 },  // InstM03 5 <- DN084 3
		{ 0, 0x0B2D47, 5, 0, 0x06D646, 4 },  // InstM03 5 <- DN084 4
		{ 0, 0x0B2D47, 5, 0, 0x06D646, 5 },  // InstM03 5 <- DN084 5
		{ 0, 0x0B2D47, 5, 0, 0x06D646, 6 },  // InstM03 5 <- DN084 6
		{ 0, 0x0B2D47, 5, 0, 0x06D646, 7 },  // InstM03 5 <- DN084 7
		{ 0, 0x0B2D47, 5, 0, 0x06D646, 8 },  // InstM03 5 <- DN084 8
		{ 0, 0x0B2D47, 5, 0, 0x06D646, 9 },  // InstM03 5 <- DN084 9
		{ 0, 0x0B2D47, 5, 0, 0x0B2D47, 0 },  // InstM03 5 <- InstM03 0
		{ 0, 0x0B2D47, 5, 0, 0x0C9B0B, 50 },  // InstM03 5 <- MQ00 50
		{ 0, 0x0B2D47, 5, 0, 0x0C9B0B, 60 },  // InstM03 5 <- MQ00 60
		{ 0, 0x0B2D47, 5, 0, 0x0DDFDB, 0 },  // InstM03 5 <- Min301 0
		{ 0, 0x0B2D47, 5, 0, 0x0DDFDB, 1 },  // InstM03 5 <- Min301 1
		{ 0, 0x0B2D47, 5, 0, 0x0DFB3C, 0 },  // InstM03 5 <- MinDestBoS 0
		{ 0, 0x0B2D47, 5, 0, 0x0FDC8C, 1 },  // InstM03 5 <- BoS303 1
		{ 0, 0x0B2D47, 5, 0, 0x0FDC8C, 2 },  // InstM03 5 <- BoS303 2
		{ 0, 0x0B2D47, 5, 0, 0x10C64C, 10 },  // InstM03 5 <- MQ302RR 10
		{ 0, 0x0B2D47, 5, 0, 0x142FD3, 1 },  // InstM03 5 <- RR304 1
		{ 0, 0x0B2D47, 5, 0, 0x142FD3, 20 },  // InstM03 5 <- RR304 20
		{ 0, 0x0B2D47, 5, 0, 0x142FD3, 25 },  // InstM03 5 <- RR304 25
		{ 0, 0x0B2D47, 5, 0, 0x142FD3, 30 },  // InstM03 5 <- RR304 30
		{ 0, 0x0B2D47, 5, 0, 0x173ED9, 0 },  // InstM03 5 <- BoS304 0
		{ 0, 0x0B2D47, 5, 0, 0x173ED9, 1 },  // InstM03 5 <- BoS304 1
		{ 0, 0x0B2D47, 5, 0, 0x173ED9, 2 },  // InstM03 5 <- BoS304 2
		{ 0, 0x0B2D47, 5, 0, 0x174029, 0 },  // InstM03 5 <- Inst307Fight 0
		{ 0, 0x0B2D47, 5, 0, 0x174029, 1 },  // InstM03 5 <- Inst307Fight 1
		{ 0, 0x0B2D47, 5, 0, 0x174029, 2 },  // InstM03 5 <- Inst307Fight 2
		{ 0, 0x0B2D47, 5, 0, 0x174029, 3 },  // InstM03 5 <- Inst307Fight 3
		{ 0, 0x0B2D47, 5, 0, 0x174029, 4 },  // InstM03 5 <- Inst307Fight 4
		{ 0, 0x0B2D47, 5, 0, 0x174029, 5 },  // InstM03 5 <- Inst307Fight 5
		{ 0, 0x0B2D47, 5, 0, 0x174029, 6 },  // InstM03 5 <- Inst307Fight 6
		{ 0, 0x0B2D47, 5, 0, 0x174029, 7 },  // InstM03 5 <- Inst307Fight 7
		{ 0, 0x0B2D47, 5, 0, 0x174029, 8 },  // InstM03 5 <- Inst307Fight 8
		{ 0, 0x0B2D47, 100, 0, 0x0B2D47, 0 },  // InstM03 100 <- InstM03 0
		{ 0, 0x0B2D47, 2500, 0, 0x0229EE, 0 },  // InstM03 2500 <- MQ302 0
		{ 0, 0x0B2D47, 2500, 0, 0x0229EE, 1 },  // InstM03 2500 <- MQ302 1
		{ 0, 0x0B2D47, 2500, 0, 0x0229EE, 2 },  // InstM03 2500 <- MQ302 2
		{ 0, 0x0B2D47, 2500, 0, 0x0229EE, 3 },  // InstM03 2500 <- MQ302 3
		{ 0, 0x0B2D47, 2500, 0, 0x043275, 1 },  // InstM03 2500 <- RR303 1
		{ 0, 0x0B2D47, 2500, 0, 0x06D646, 1 },  // InstM03 2500 <- DN084 1
		{ 0, 0x0B2D47, 2500, 0, 0x06D646, 2 },  // InstM03 2500 <- DN084 2
		{ 0, 0x0B2D47, 2500, 0, 0x06D646, 3 },  // InstM03 2500 <- DN084 3
		{ 0, 0x0B2D47, 2500, 0, 0x06D646, 4 },  // InstM03 2500 <- DN084 4
		{ 0, 0x0B2D47, 2500, 0, 0x06D646, 5 },  // InstM03 2500 <- DN084 5
		{ 0, 0x0B2D47, 2500, 0, 0x06D646, 6 },  // InstM03 2500 <- DN084 6
		{ 0, 0x0B2D47, 2500, 0, 0x06D646, 7 },  // InstM03 2500 <- DN084 7
		{ 0, 0x0B2D47, 2500, 0, 0x06D646, 8 },  // InstM03 2500 <- DN084 8
		{ 0, 0x0B2D47, 2500, 0, 0x06D646, 9 },  // InstM03 2500 <- DN084 9
		{ 0, 0x0B2D47, 2500, 0, 0x0C9B0B, 50 },  // InstM03 2500 <- MQ00 50
		{ 0, 0x0B2D47, 2500, 0, 0x0C9B0B, 60 },  // InstM03 2500 <- MQ00 60
		{ 0, 0x0B2D47, 2500, 0, 0x0DDFDB, 0 },  // InstM03 2500 <- Min301 0
		{ 0, 0x0B2D47, 2500, 0, 0x0DDFDB, 1 },  // InstM03 2500 <- Min301 1
		{ 0, 0x0B2D47, 2500, 0, 0x0DFB3C, 0 },  // InstM03 2500 <- MinDestBoS 0
		{ 0, 0x0B2D47, 2500, 0, 0x0FDC8C, 1 },  // InstM03 2500 <- BoS303 1
		{ 0, 0x0B2D47, 2500, 0, 0x0FDC8C, 2 },  // InstM03 2500 <- BoS303 2
		{ 0, 0x0B2D47, 2500, 0, 0x10C64C, 10 },  // InstM03 2500 <- MQ302RR 10
		{ 0, 0x0B2D47, 2500, 0, 0x142FD3, 1 },  // InstM03 2500 <- RR304 1
		{ 0, 0x0B2D47, 2500, 0, 0x142FD3, 20 },  // InstM03 2500 <- RR304 20
		{ 0, 0x0B2D47, 2500, 0, 0x142FD3, 25 },  // InstM03 2500 <- RR304 25
		{ 0, 0x0B2D47, 2500, 0, 0x142FD3, 30 },  // InstM03 2500 <- RR304 30
		{ 0, 0x0B2D47, 2500, 0, 0x173ED9, 0 },  // InstM03 2500 <- BoS304 0
		{ 0, 0x0B2D47, 2500, 0, 0x173ED9, 1 },  // InstM03 2500 <- BoS304 1
		{ 0, 0x0B2D47, 2500, 0, 0x173ED9, 2 },  // InstM03 2500 <- BoS304 2
		{ 0, 0x0B2D47, 2500, 0, 0x174029, 0 },  // InstM03 2500 <- Inst307Fight 0
		{ 0, 0x0B2D47, 2500, 0, 0x174029, 1 },  // InstM03 2500 <- Inst307Fight 1
		{ 0, 0x0B2D47, 2500, 0, 0x174029, 2 },  // InstM03 2500 <- Inst307Fight 2
		{ 0, 0x0B2D47, 2500, 0, 0x174029, 3 },  // InstM03 2500 <- Inst307Fight 3
		{ 0, 0x0B2D47, 2500, 0, 0x174029, 4 },  // InstM03 2500 <- Inst307Fight 4
		{ 0, 0x0B2D47, 2500, 0, 0x174029, 5 },  // InstM03 2500 <- Inst307Fight 5
		{ 0, 0x0B2D47, 2500, 0, 0x174029, 6 },  // InstM03 2500 <- Inst307Fight 6
		{ 0, 0x0B2D47, 2500, 0, 0x174029, 7 },  // InstM03 2500 <- Inst307Fight 7
		{ 0, 0x0B2D47, 2500, 0, 0x174029, 8 },  // InstM03 2500 <- Inst307Fight 8
		{ 0, 0x0B2D48, 0, 0, 0x043275, 1 },  // RR201 0 <- RR303 1
		{ 0, 0x0B2D48, 0, 0, 0x0B2D48, 5 },  // RR201 0 <- RR201 5
		{ 0, 0x0B2D48, 0, 0, 0x0B2D48, 10 },  // RR201 0 <- RR201 10
		{ 0, 0x0B2D48, 0, 0, 0x0B2D48, 15 },  // RR201 0 <- RR201 15
		{ 0, 0x0B2D48, 0, 0, 0x0B2D48, 20 },  // RR201 0 <- RR201 20
		{ 0, 0x0B2D48, 0, 0, 0x0B2D48, 25 },  // RR201 0 <- RR201 25
		{ 0, 0x0B2D48, 0, 0, 0x0DFB3C, 0 },  // RR201 0 <- MinDestBoS 0
		{ 0, 0x0B2D48, 0, 0, 0x142FD3, 1 },  // RR201 0 <- RR304 1
		{ 0, 0x0B2D48, 0, 0, 0x142FD3, 20 },  // RR201 0 <- RR304 20
		{ 0, 0x0B2D48, 0, 0, 0x142FD3, 25 },  // RR201 0 <- RR304 25
		{ 0, 0x0B2D48, 0, 0, 0x142FD3, 30 },  // RR201 0 <- RR304 30
		{ 0, 0x0B2D48, 100, 0, 0x0B2D48, 5 },  // RR201 100 <- RR201 5
		{ 0, 0x0B2D48, 100, 0, 0x0B2D48, 10 },  // RR201 100 <- RR201 10
		{ 0, 0x0B2D48, 100, 0, 0x0B2D48, 15 },  // RR201 100 <- RR201 15
		{ 0, 0x0B2D48, 100, 0, 0x0B2D48, 20 },  // RR201 100 <- RR201 20
		{ 0, 0x0B2D48, 100, 0, 0x0B2D48, 25 },  // RR201 100 <- RR201 25
		{ 0, 0x0B2D48, 150, 0, 0x0B2D48, 10 },  // RR201 150 <- RR201 10
		{ 0, 0x0B2D48, 150, 0, 0x0B2D48, 15 },  // RR201 150 <- RR201 15
		{ 0, 0x0B2D48, 150, 0, 0x0B2D48, 20 },  // RR201 150 <- RR201 20
		{ 0, 0x0B2D48, 150, 0, 0x0B2D48, 25 },  // RR201 150 <- RR201 25
		{ 0, 0x0B2D48, 200, 0, 0x0B2D48, 10 },  // RR201 200 <- RR201 10
		{ 0, 0x0B2D48, 200, 0, 0x0B2D48, 15 },  // RR201 200 <- RR201 15
		{ 0, 0x0B2D48, 200, 0, 0x0B2D48, 20 },  // RR201 200 <- RR201 20
		{ 0, 0x0B2D48, 200, 0, 0x0B2D48, 25 },  // RR201 200 <- RR201 25
		{ 0, 0x0B2D48, 300, 0, 0x0B2D48, 15 },  // RR201 300 <- RR201 15
		{ 0, 0x0B2D48, 300, 0, 0x0B2D48, 20 },  // RR201 300 <- RR201 20
		{ 0, 0x0B2D48, 300, 0, 0x0B2D48, 25 },  // RR201 300 <- RR201 25
		{ 0, 0x0B2D48, 350, 0, 0x0B2D48, 20 },  // RR201 350 <- RR201 20
		{ 0, 0x0B2D48, 350, 0, 0x0B2D48, 25 },  // RR201 350 <- RR201 25
		{ 0, 0x0B2D48, 375, 0, 0x0B2D48, 20 },  // RR201 375 <- RR201 20
		{ 0, 0x0B2D48, 375, 0, 0x0B2D48, 25 },  // RR201 375 <- RR201 25
		{ 0, 0x0B2D48, 400, 0, 0x0B2D48, 25 },  // RR201 400 <- RR201 25
		{ 0, 0x0B2D48, 410, 0, 0x0B2D48, 25 },  // RR201 410 <- RR201 25
		{ 0, 0x0B2D48, 425, 0, 0x0B2D48, 25 },  // RR201 425 <- RR201 25
		{ 0, 0x0B2D48, 450, 0, 0x0B2D48, 25 },  // RR201 450 <- RR201 25
		{ 0, 0x0B2D48, 500, 0, 0x0B2D48, 25 },  // RR201 500 <- RR201 25
		{ 0, 0x0B2D48, 550, 0, 0x0B2D48, 25 },  // RR201 550 <- RR201 25
		{ 0, 0x0B2D48, 1000, 0, 0x0B2D48, 15 },  // RR201 1000 <- RR201 15
		{ 0, 0x0B2D48, 1000, 0, 0x0B2D48, 20 },  // RR201 1000 <- RR201 20
		{ 0, 0x0B2D48, 1000, 0, 0x0B2D48, 25 },  // RR201 1000 <- RR201 25
		{ 0, 0x0B2D48, 1050, 0, 0x043275, 1 },  // RR201 1050 <- RR303 1
		{ 0, 0x0B2D48, 1050, 0, 0x142FD3, 1 },  // RR201 1050 <- RR304 1
		{ 0, 0x0B2D48, 1050, 0, 0x142FD3, 20 },  // RR201 1050 <- RR304 20
		{ 0, 0x0B2D48, 1050, 0, 0x142FD3, 25 },  // RR201 1050 <- RR304 25
		{ 0, 0x0B2D48, 1050, 0, 0x142FD3, 30 },  // RR201 1050 <- RR304 30
		{ 0, 0x0B2D48, 1100, 0, 0x142FD3, 20 },  // RR201 1100 <- RR304 20
		{ 0, 0x0B2D48, 1100, 0, 0x142FD3, 25 },  // RR201 1100 <- RR304 25
		{ 0, 0x0B2D48, 2100, 0, 0x142FD3, 20 },  // RR201 2100 <- RR304 20
		{ 0, 0x0B2D48, 2100, 0, 0x142FD3, 25 },  // RR201 2100 <- RR304 25
		{ 0, 0x0B2D48, 9000, 0, 0x0DFB3C, 0 },  // RR201 9000 <- MinDestBoS 0
		{ 0, 0x0B3562, 10, 0, 0x043275, 1 },  // BoSM01Postquest 10 <- RR303 1
		{ 0, 0x0B3562, 10, 0, 0x06D646, 2 },  // BoSM01Postquest 10 <- DN084 2
		{ 0, 0x0B3562, 10, 0, 0x06D646, 4 },  // BoSM01Postquest 10 <- DN084 4
		{ 0, 0x0B3562, 10, 0, 0x06D646, 6 },  // BoSM01Postquest 10 <- DN084 6
		{ 0, 0x0B3562, 10, 0, 0x06D646, 8 },  // BoSM01Postquest 10 <- DN084 8
		{ 0, 0x0B3562, 10, 0, 0x0B3562, 0 },  // BoSM01Postquest 10 <- BoSM01Postquest 0
		{ 0, 0x0B3562, 10, 0, 0x142FD3, 1 },  // BoSM01Postquest 10 <- RR304 1
		{ 0, 0x0B3562, 10, 0, 0x142FD3, 20 },  // BoSM01Postquest 10 <- RR304 20
		{ 0, 0x0B3562, 10, 0, 0x142FD3, 25 },  // BoSM01Postquest 10 <- RR304 25
		{ 0, 0x0B3562, 10, 0, 0x142FD3, 30 },  // BoSM01Postquest 10 <- RR304 30
		{ 0, 0x0B3562, 10, 0, 0x174029, 0 },  // BoSM01Postquest 10 <- Inst307Fight 0
		{ 0, 0x0B3562, 10, 0, 0x174029, 1 },  // BoSM01Postquest 10 <- Inst307Fight 1
		{ 0, 0x0B3562, 10, 0, 0x174029, 2 },  // BoSM01Postquest 10 <- Inst307Fight 2
		{ 0, 0x0B3562, 10, 0, 0x174029, 3 },  // BoSM01Postquest 10 <- Inst307Fight 3
		{ 0, 0x0B3562, 10, 0, 0x174029, 4 },  // BoSM01Postquest 10 <- Inst307Fight 4
		{ 0, 0x0B3562, 10, 0, 0x174029, 5 },  // BoSM01Postquest 10 <- Inst307Fight 5
		{ 0, 0x0B3562, 10, 0, 0x174029, 6 },  // BoSM01Postquest 10 <- Inst307Fight 6
		{ 0, 0x0B3562, 10, 0, 0x174029, 7 },  // BoSM01Postquest 10 <- Inst307Fight 7
		{ 0, 0x0B3562, 10, 0, 0x174029, 8 },  // BoSM01Postquest 10 <- Inst307Fight 8
		{ 0, 0x0B3562, 11, 0, 0x043275, 1 },  // BoSM01Postquest 11 <- RR303 1
		{ 0, 0x0B3562, 11, 0, 0x06D646, 2 },  // BoSM01Postquest 11 <- DN084 2
		{ 0, 0x0B3562, 11, 0, 0x06D646, 4 },  // BoSM01Postquest 11 <- DN084 4
		{ 0, 0x0B3562, 11, 0, 0x06D646, 6 },  // BoSM01Postquest 11 <- DN084 6
		{ 0, 0x0B3562, 11, 0, 0x06D646, 8 },  // BoSM01Postquest 11 <- DN084 8
		{ 0, 0x0B3562, 11, 0, 0x142FD3, 1 },  // BoSM01Postquest 11 <- RR304 1
		{ 0, 0x0B3562, 11, 0, 0x142FD3, 20 },  // BoSM01Postquest 11 <- RR304 20
		{ 0, 0x0B3562, 11, 0, 0x142FD3, 25 },  // BoSM01Postquest 11 <- RR304 25
		{ 0, 0x0B3562, 11, 0, 0x142FD3, 30 },  // BoSM01Postquest 11 <- RR304 30
		{ 0, 0x0B3562, 11, 0, 0x174029, 0 },  // BoSM01Postquest 11 <- Inst307Fight 0
		{ 0, 0x0B3562, 11, 0, 0x174029, 1 },  // BoSM01Postquest 11 <- Inst307Fight 1
		{ 0, 0x0B3562, 11, 0, 0x174029, 2 },  // BoSM01Postquest 11 <- Inst307Fight 2
		{ 0, 0x0B3562, 11, 0, 0x174029, 3 },  // BoSM01Postquest 11 <- Inst307Fight 3
		{ 0, 0x0B3562, 11, 0, 0x174029, 4 },  // BoSM01Postquest 11 <- Inst307Fight 4
		{ 0, 0x0B3562, 11, 0, 0x174029, 5 },  // BoSM01Postquest 11 <- Inst307Fight 5
		{ 0, 0x0B3562, 11, 0, 0x174029, 6 },  // BoSM01Postquest 11 <- Inst307Fight 6
		{ 0, 0x0B3562, 11, 0, 0x174029, 7 },  // BoSM01Postquest 11 <- Inst307Fight 7
		{ 0, 0x0B3562, 11, 0, 0x174029, 8 },  // BoSM01Postquest 11 <- Inst307Fight 8
		{ 0, 0x0B3562, 15, 0, 0x043275, 1 },  // BoSM01Postquest 15 <- RR303 1
		{ 0, 0x0B3562, 15, 0, 0x06D646, 2 },  // BoSM01Postquest 15 <- DN084 2
		{ 0, 0x0B3562, 15, 0, 0x06D646, 4 },  // BoSM01Postquest 15 <- DN084 4
		{ 0, 0x0B3562, 15, 0, 0x06D646, 6 },  // BoSM01Postquest 15 <- DN084 6
		{ 0, 0x0B3562, 15, 0, 0x06D646, 8 },  // BoSM01Postquest 15 <- DN084 8
		{ 0, 0x0B3562, 15, 0, 0x142FD3, 1 },  // BoSM01Postquest 15 <- RR304 1
		{ 0, 0x0B3562, 15, 0, 0x142FD3, 20 },  // BoSM01Postquest 15 <- RR304 20
		{ 0, 0x0B3562, 15, 0, 0x142FD3, 25 },  // BoSM01Postquest 15 <- RR304 25
		{ 0, 0x0B3562, 15, 0, 0x142FD3, 30 },  // BoSM01Postquest 15 <- RR304 30
		{ 0, 0x0B3562, 15, 0, 0x174029, 0 },  // BoSM01Postquest 15 <- Inst307Fight 0
		{ 0, 0x0B3562, 15, 0, 0x174029, 1 },  // BoSM01Postquest 15 <- Inst307Fight 1
		{ 0, 0x0B3562, 15, 0, 0x174029, 2 },  // BoSM01Postquest 15 <- Inst307Fight 2
		{ 0, 0x0B3562, 15, 0, 0x174029, 3 },  // BoSM01Postquest 15 <- Inst307Fight 3
		{ 0, 0x0B3562, 15, 0, 0x174029, 4 },  // BoSM01Postquest 15 <- Inst307Fight 4
		{ 0, 0x0B3562, 15, 0, 0x174029, 5 },  // BoSM01Postquest 15 <- Inst307Fight 5
		{ 0, 0x0B3562, 15, 0, 0x174029, 6 },  // BoSM01Postquest 15 <- Inst307Fight 6
		{ 0, 0x0B3562, 15, 0, 0x174029, 7 },  // BoSM01Postquest 15 <- Inst307Fight 7
		{ 0, 0x0B3562, 15, 0, 0x174029, 8 },  // BoSM01Postquest 15 <- Inst307Fight 8
		{ 0, 0x0B3562, 19, 0, 0x043275, 1 },  // BoSM01Postquest 19 <- RR303 1
		{ 0, 0x0B3562, 19, 0, 0x06D646, 2 },  // BoSM01Postquest 19 <- DN084 2
		{ 0, 0x0B3562, 19, 0, 0x06D646, 4 },  // BoSM01Postquest 19 <- DN084 4
		{ 0, 0x0B3562, 19, 0, 0x06D646, 6 },  // BoSM01Postquest 19 <- DN084 6
		{ 0, 0x0B3562, 19, 0, 0x06D646, 8 },  // BoSM01Postquest 19 <- DN084 8
		{ 0, 0x0B3562, 19, 0, 0x142FD3, 1 },  // BoSM01Postquest 19 <- RR304 1
		{ 0, 0x0B3562, 19, 0, 0x142FD3, 20 },  // BoSM01Postquest 19 <- RR304 20
		{ 0, 0x0B3562, 19, 0, 0x142FD3, 25 },  // BoSM01Postquest 19 <- RR304 25
		{ 0, 0x0B3562, 19, 0, 0x142FD3, 30 },  // BoSM01Postquest 19 <- RR304 30
		{ 0, 0x0B3562, 19, 0, 0x174029, 0 },  // BoSM01Postquest 19 <- Inst307Fight 0
		{ 0, 0x0B3562, 19, 0, 0x174029, 1 },  // BoSM01Postquest 19 <- Inst307Fight 1
		{ 0, 0x0B3562, 19, 0, 0x174029, 2 },  // BoSM01Postquest 19 <- Inst307Fight 2
		{ 0, 0x0B3562, 19, 0, 0x174029, 3 },  // BoSM01Postquest 19 <- Inst307Fight 3
		{ 0, 0x0B3562, 19, 0, 0x174029, 4 },  // BoSM01Postquest 19 <- Inst307Fight 4
		{ 0, 0x0B3562, 19, 0, 0x174029, 5 },  // BoSM01Postquest 19 <- Inst307Fight 5
		{ 0, 0x0B3562, 19, 0, 0x174029, 6 },  // BoSM01Postquest 19 <- Inst307Fight 6
		{ 0, 0x0B3562, 19, 0, 0x174029, 7 },  // BoSM01Postquest 19 <- Inst307Fight 7
		{ 0, 0x0B3562, 19, 0, 0x174029, 8 },  // BoSM01Postquest 19 <- Inst307Fight 8
		{ 0, 0x0B9F9D, 10, 0, 0x0B9F9D, 0 },  // BoS302 10 <- BoS302 0
		{ 0, 0x0B9F9D, 10, 0, 0x0B9F9D, 1 },  // BoS302 10 <- BoS302 1
		{ 0, 0x0B9F9D, 10, 0, 0x0B9F9D, 2 },  // BoS302 10 <- BoS302 2
		{ 0, 0x0B9F9D, 10, 0, 0x0FDC8C, 0 },  // BoS302 10 <- BoS303 0
		{ 0, 0x0B9F9D, 10, 0, 0x0FDC8C, 1 },  // BoS302 10 <- BoS303 1
		{ 0, 0x0B9F9D, 10, 0, 0x0FDC8C, 2 },  // BoS302 10 <- BoS303 2
		{ 0, 0x0B9F9D, 10, 0, 0x0FDC8C, 3 },  // BoS302 10 <- BoS303 3
		{ 0, 0x0B9F9D, 10, 0, 0x107A1C, 0 },  // BoS302 10 <- BoS302B 0
		{ 0, 0x0B9F9D, 10, 0, 0x145722, 0 },  // BoS302 10 <- BoSM04Postquest 0
		{ 0, 0x0B9F9D, 10, 0, 0x173ED9, 0 },  // BoS302 10 <- BoS304 0
		{ 0, 0x0B9F9D, 10, 0, 0x173ED9, 1 },  // BoS302 10 <- BoS304 1
		{ 0, 0x0B9F9D, 10, 0, 0x173ED9, 2 },  // BoS302 10 <- BoS304 2
		{ 0, 0x0B9F9D, 20, 0, 0x0B9F9D, 1 },  // BoS302 20 <- BoS302 1
		{ 0, 0x0B9F9D, 20, 0, 0x0B9F9D, 2 },  // BoS302 20 <- BoS302 2
		{ 0, 0x0B9F9D, 30, 0, 0x0B9F9D, 1 },  // BoS302 30 <- BoS302 1
		{ 0, 0x0B9F9D, 30, 0, 0x0B9F9D, 2 },  // BoS302 30 <- BoS302 2
		{ 0, 0x0B9F9D, 40, 0, 0x0B9F9D, 1 },  // BoS302 40 <- BoS302 1
		{ 0, 0x0B9F9D, 40, 0, 0x0B9F9D, 2 },  // BoS302 40 <- BoS302 2
		{ 0, 0x0B9F9D, 50, 0, 0x0B9F9D, 1 },  // BoS302 50 <- BoS302 1
		{ 0, 0x0B9F9D, 50, 0, 0x0B9F9D, 2 },  // BoS302 50 <- BoS302 2
		{ 0, 0x0B9F9D, 60, 0, 0x0B9F9D, 1 },  // BoS302 60 <- BoS302 1
		{ 0, 0x0B9F9D, 60, 0, 0x0B9F9D, 2 },  // BoS302 60 <- BoS302 2
		{ 0, 0x0B9F9D, 70, 0, 0x0B9F9D, 2 },  // BoS302 70 <- BoS302 2
		{ 0, 0x0B9F9D, 85, 0, 0x0229EE, 2 },  // BoS302 85 <- MQ302 2
		{ 0, 0x0B9F9D, 90, 0, 0x0229EE, 2 },  // BoS302 90 <- MQ302 2
		{ 0, 0x0B9F9D, 120, 0, 0x0B9F9D, 2 },  // BoS302 120 <- BoS302 2
		{ 0, 0x0B9F9D, 255, 0, 0x0FDC8C, 0 },  // BoS302 255 <- BoS303 0
		{ 0, 0x0B9F9D, 255, 0, 0x0FDC8C, 1 },  // BoS302 255 <- BoS303 1
		{ 0, 0x0B9F9D, 255, 0, 0x0FDC8C, 2 },  // BoS302 255 <- BoS303 2
		{ 0, 0x0B9F9D, 255, 0, 0x0FDC8C, 3 },  // BoS302 255 <- BoS303 3
		{ 0, 0x0B9F9D, 255, 0, 0x107A1C, 0 },  // BoS302 255 <- BoS302B 0
		{ 0, 0x0B9F9D, 255, 0, 0x173ED9, 0 },  // BoS302 255 <- BoS304 0
		{ 0, 0x0B9F9D, 255, 0, 0x173ED9, 1 },  // BoS302 255 <- BoS304 1
		{ 0, 0x0B9F9D, 255, 0, 0x173ED9, 2 },  // BoS302 255 <- BoS304 2
		{ 0, 0x0B9F9D, 355, 0, 0x0229EE, 2 },  // BoS302 355 <- MQ302 2
		{ 0, 0x0B9F9D, 355, 0, 0x043275, 1 },  // BoS302 355 <- RR303 1
		{ 0, 0x0B9F9D, 355, 0, 0x06D646, 2 },  // BoS302 355 <- DN084 2
		{ 0, 0x0B9F9D, 355, 0, 0x06D646, 4 },  // BoS302 355 <- DN084 4
		{ 0, 0x0B9F9D, 355, 0, 0x06D646, 6 },  // BoS302 355 <- DN084 6
		{ 0, 0x0B9F9D, 355, 0, 0x06D646, 8 },  // BoS302 355 <- DN084 8
		{ 0, 0x0B9F9D, 355, 0, 0x142FD3, 1 },  // BoS302 355 <- RR304 1
		{ 0, 0x0B9F9D, 355, 0, 0x142FD3, 20 },  // BoS302 355 <- RR304 20
		{ 0, 0x0B9F9D, 355, 0, 0x142FD3, 25 },  // BoS302 355 <- RR304 25
		{ 0, 0x0B9F9D, 355, 0, 0x142FD3, 30 },  // BoS302 355 <- RR304 30
		{ 0, 0x0B9F9D, 355, 0, 0x174029, 0 },  // BoS302 355 <- Inst307Fight 0
		{ 0, 0x0B9F9D, 355, 0, 0x174029, 1 },  // BoS302 355 <- Inst307Fight 1
		{ 0, 0x0B9F9D, 355, 0, 0x174029, 2 },  // BoS302 355 <- Inst307Fight 2
		{ 0, 0x0B9F9D, 355, 0, 0x174029, 3 },  // BoS302 355 <- Inst307Fight 3
		{ 0, 0x0B9F9D, 355, 0, 0x174029, 4 },  // BoS302 355 <- Inst307Fight 4
		{ 0, 0x0B9F9D, 355, 0, 0x174029, 5 },  // BoS302 355 <- Inst307Fight 5
		{ 0, 0x0B9F9D, 355, 0, 0x174029, 6 },  // BoS302 355 <- Inst307Fight 6
		{ 0, 0x0B9F9D, 355, 0, 0x174029, 7 },  // BoS302 355 <- Inst307Fight 7
		{ 0, 0x0B9F9D, 355, 0, 0x174029, 8 },  // BoS302 355 <- Inst307Fight 8
		{ 0, 0x0BACE9, 10, 0, 0x0229EE, 2 },  // BoSM01DistressSignals 10 <- MQ302 2
		{ 0, 0x0BACE9, 10, 0, 0x043275, 1 },  // BoSM01DistressSignals 10 <- RR303 1
		{ 0, 0x0BACE9, 10, 0, 0x04402C, 0 },  // BoSM01DistressSignals 10 <- BoSM02 0
		{ 0, 0x0BACE9, 10, 0, 0x04402C, 1 },  // BoSM01DistressSignals 10 <- BoSM02 1
		{ 0, 0x0BACE9, 10, 0, 0x04402C, 2 },  // BoSM01DistressSignals 10 <- BoSM02 2
		{ 0, 0x0BACE9, 10, 0, 0x04402C, 3 },  // BoSM01DistressSignals 10 <- BoSM02 3
		{ 0, 0x0BACE9, 10, 0, 0x04402C, 4 },  // BoSM01DistressSignals 10 <- BoSM02 4
		{ 0, 0x0BACE9, 10, 0, 0x04402C, 5 },  // BoSM01DistressSignals 10 <- BoSM02 5
		{ 0, 0x0BACE9, 10, 0, 0x04402C, 6 },  // BoSM01DistressSignals 10 <- BoSM02 6
		{ 0, 0x0BACE9, 10, 0, 0x04402C, 7 },  // BoSM01DistressSignals 10 <- BoSM02 7
		{ 0, 0x0BACE9, 10, 0, 0x04402C, 8 },  // BoSM01DistressSignals 10 <- BoSM02 8
		{ 0, 0x0BACE9, 10, 0, 0x04402C, 9 },  // BoSM01DistressSignals 10 <- BoSM02 9
		{ 0, 0x0BACE9, 10, 0, 0x06D646, 2 },  // BoSM01DistressSignals 10 <- DN084 2
		{ 0, 0x0BACE9, 10, 0, 0x06D646, 4 },  // BoSM01DistressSignals 10 <- DN084 4
		{ 0, 0x0BACE9, 10, 0, 0x06D646, 6 },  // BoSM01DistressSignals 10 <- DN084 6
		{ 0, 0x0BACE9, 10, 0, 0x06D646, 8 },  // BoSM01DistressSignals 10 <- DN084 8
		{ 0, 0x0BACE9, 10, 0, 0x0ADCE5, 0 },  // BoSM01DistressSignals 10 <- BoSM04 0
		{ 0, 0x0BACE9, 10, 0, 0x0ADCE5, 1 },  // BoSM01DistressSignals 10 <- BoSM04 1
		{ 0, 0x0BACE9, 10, 0, 0x0ADCE5, 2 },  // BoSM01DistressSignals 10 <- BoSM04 2
		{ 0, 0x0BACE9, 10, 0, 0x0ADCE5, 3 },  // BoSM01DistressSignals 10 <- BoSM04 3
		{ 0, 0x0BACE9, 10, 0, 0x0ADCE5, 4 },  // BoSM01DistressSignals 10 <- BoSM04 4
		{ 0, 0x0BACE9, 10, 0, 0x0B1D79, 0 },  // BoSM01DistressSignals 10 <- BoSM01 0
		{ 0, 0x0BACE9, 10, 0, 0x0B1D79, 1 },  // BoSM01DistressSignals 10 <- BoSM01 1
		{ 0, 0x0BACE9, 10, 0, 0x0B1D79, 2 },  // BoSM01DistressSignals 10 <- BoSM01 2
		{ 0, 0x0BACE9, 10, 0, 0x0B1D79, 3 },  // BoSM01DistressSignals 10 <- BoSM01 3
		{ 0, 0x0BACE9, 10, 0, 0x0B1D79, 4 },  // BoSM01DistressSignals 10 <- BoSM01 4
		{ 0, 0x0BACE9, 10, 0, 0x0B1D79, 5 },  // BoSM01DistressSignals 10 <- BoSM01 5
		{ 0, 0x0BACE9, 10, 0, 0x0B1D79, 6 },  // BoSM01DistressSignals 10 <- BoSM01 6
		{ 0, 0x0BACE9, 10, 0, 0x0B1D79, 7 },  // BoSM01DistressSignals 10 <- BoSM01 7
		{ 0, 0x0BACE9, 10, 0, 0x0B1D79, 8 },  // BoSM01DistressSignals 10 <- BoSM01 8
		{ 0, 0x0BACE9, 10, 0, 0x0B1D79, 9 },  // BoSM01DistressSignals 10 <- BoSM01 9
		{ 0, 0x0BACE9, 10, 0, 0x0B9F9D, 0 },  // BoSM01DistressSignals 10 <- BoS302 0
		{ 0, 0x0BACE9, 10, 0, 0x0B9F9D, 1 },  // BoSM01DistressSignals 10 <- BoS302 1
		{ 0, 0x0BACE9, 10, 0, 0x0B9F9D, 2 },  // BoSM01DistressSignals 10 <- BoS302 2
		{ 0, 0x0BACE9, 10, 0, 0x0FDC8C, 0 },  // BoSM01DistressSignals 10 <- BoS303 0
		{ 0, 0x0BACE9, 10, 0, 0x0FDC8C, 1 },  // BoSM01DistressSignals 10 <- BoS303 1
		{ 0, 0x0BACE9, 10, 0, 0x0FDC8C, 2 },  // BoSM01DistressSignals 10 <- BoS303 2
		{ 0, 0x0BACE9, 10, 0, 0x0FDC8C, 3 },  // BoSM01DistressSignals 10 <- BoS303 3
		{ 0, 0x0BACE9, 10, 0, 0x107A1C, 0 },  // BoSM01DistressSignals 10 <- BoS302B 0
		{ 0, 0x0BACE9, 10, 0, 0x142EDC, 0 },  // BoSM01DistressSignals 10 <- BoSM00 0
		{ 0, 0x0BACE9, 10, 0, 0x142FD3, 1 },  // BoSM01DistressSignals 10 <- RR304 1
		{ 0, 0x0BACE9, 10, 0, 0x142FD3, 20 },  // BoSM01DistressSignals 10 <- RR304 20
		{ 0, 0x0BACE9, 10, 0, 0x142FD3, 25 },  // BoSM01DistressSignals 10 <- RR304 25
		{ 0, 0x0BACE9, 10, 0, 0x142FD3, 30 },  // BoSM01DistressSignals 10 <- RR304 30
		{ 0, 0x0BACE9, 10, 0, 0x173ED9, 0 },  // BoSM01DistressSignals 10 <- BoS304 0
		{ 0, 0x0BACE9, 10, 0, 0x173ED9, 1 },  // BoSM01DistressSignals 10 <- BoS304 1
		{ 0, 0x0BACE9, 10, 0, 0x173ED9, 2 },  // BoSM01DistressSignals 10 <- BoS304 2
		{ 0, 0x0BACE9, 10, 0, 0x174029, 0 },  // BoSM01DistressSignals 10 <- Inst307Fight 0
		{ 0, 0x0BACE9, 10, 0, 0x174029, 1 },  // BoSM01DistressSignals 10 <- Inst307Fight 1
		{ 0, 0x0BACE9, 10, 0, 0x174029, 2 },  // BoSM01DistressSignals 10 <- Inst307Fight 2
		{ 0, 0x0BACE9, 10, 0, 0x174029, 3 },  // BoSM01DistressSignals 10 <- Inst307Fight 3
		{ 0, 0x0BACE9, 10, 0, 0x174029, 4 },  // BoSM01DistressSignals 10 <- Inst307Fight 4
		{ 0, 0x0BACE9, 10, 0, 0x174029, 5 },  // BoSM01DistressSignals 10 <- Inst307Fight 5
		{ 0, 0x0BACE9, 10, 0, 0x174029, 6 },  // BoSM01DistressSignals 10 <- Inst307Fight 6
		{ 0, 0x0BACE9, 10, 0, 0x174029, 7 },  // BoSM01DistressSignals 10 <- Inst307Fight 7
		{ 0, 0x0BACE9, 10, 0, 0x174029, 8 },  // BoSM01DistressSignals 10 <- Inst307Fight 8
		{ 0, 0x0BACE9, 10, 2, 0x000801, 0 },  // BoSM01DistressSignals 10 <- DLC01MQ02 0
		{ 0, 0x0BACE9, 10, 2, 0x0010F5, 0 },  // BoSM01DistressSignals 10 <- DLC01MQ05 0
		{ 0, 0x0BACE9, 10, 2, 0x002833, 0 },  // BoSM01DistressSignals 10 <- DLC01MQ04 0
		{ 0, 0x0BACE9, 10, 2, 0x002833, 1 },  // BoSM01DistressSignals 10 <- DLC01MQ04 1
		{ 0, 0x0BACE9, 10, 2, 0x002833, 2 },  // BoSM01DistressSignals 10 <- DLC01MQ04 2
		{ 0, 0x0BACE9, 10, 2, 0x002833, 3 },  // BoSM01DistressSignals 10 <- DLC01MQ04 3
		{ 0, 0x0BACFF, 10, 0, 0x174029, 0 },  // Inst307 10 <- Inst307Fight 0
		{ 0, 0x0BACFF, 10, 0, 0x174029, 1 },  // Inst307 10 <- Inst307Fight 1
		{ 0, 0x0BACFF, 10, 0, 0x174029, 2 },  // Inst307 10 <- Inst307Fight 2
		{ 0, 0x0BACFF, 10, 0, 0x174029, 3 },  // Inst307 10 <- Inst307Fight 3
		{ 0, 0x0BACFF, 10, 0, 0x174029, 4 },  // Inst307 10 <- Inst307Fight 4
		{ 0, 0x0BACFF, 10, 0, 0x174029, 5 },  // Inst307 10 <- Inst307Fight 5
		{ 0, 0x0BACFF, 10, 0, 0x174029, 6 },  // Inst307 10 <- Inst307Fight 6
		{ 0, 0x0BACFF, 10, 0, 0x174029, 7 },  // Inst307 10 <- Inst307Fight 7
		{ 0, 0x0BACFF, 10, 0, 0x174029, 8 },  // Inst307 10 <- Inst307Fight 8
		{ 0, 0x0BACFF, 15, 0, 0x174029, 0 },  // Inst307 15 <- Inst307Fight 0
		{ 0, 0x0BACFF, 15, 0, 0x174029, 1 },  // Inst307 15 <- Inst307Fight 1
		{ 0, 0x0BACFF, 15, 0, 0x174029, 2 },  // Inst307 15 <- Inst307Fight 2
		{ 0, 0x0BACFF, 15, 0, 0x174029, 3 },  // Inst307 15 <- Inst307Fight 3
		{ 0, 0x0BACFF, 15, 0, 0x174029, 4 },  // Inst307 15 <- Inst307Fight 4
		{ 0, 0x0BACFF, 15, 0, 0x174029, 5 },  // Inst307 15 <- Inst307Fight 5
		{ 0, 0x0BACFF, 15, 0, 0x174029, 6 },  // Inst307 15 <- Inst307Fight 6
		{ 0, 0x0BACFF, 15, 0, 0x174029, 7 },  // Inst307 15 <- Inst307Fight 7
		{ 0, 0x0BACFF, 15, 0, 0x174029, 8 },  // Inst307 15 <- Inst307Fight 8
		{ 0, 0x0BACFF, 30, 0, 0x174029, 0 },  // Inst307 30 <- Inst307Fight 0
		{ 0, 0x0BACFF, 30, 0, 0x174029, 1 },  // Inst307 30 <- Inst307Fight 1
		{ 0, 0x0BACFF, 30, 0, 0x174029, 2 },  // Inst307 30 <- Inst307Fight 2
		{ 0, 0x0BACFF, 30, 0, 0x174029, 3 },  // Inst307 30 <- Inst307Fight 3
		{ 0, 0x0BACFF, 30, 0, 0x174029, 4 },  // Inst307 30 <- Inst307Fight 4
		{ 0, 0x0BACFF, 30, 0, 0x174029, 5 },  // Inst307 30 <- Inst307Fight 5
		{ 0, 0x0BACFF, 30, 0, 0x174029, 6 },  // Inst307 30 <- Inst307Fight 6
		{ 0, 0x0BACFF, 30, 0, 0x174029, 7 },  // Inst307 30 <- Inst307Fight 7
		{ 0, 0x0BACFF, 30, 0, 0x174029, 8 },  // Inst307 30 <- Inst307Fight 8
		{ 0, 0x0BACFF, 35, 0, 0x174029, 0 },  // Inst307 35 <- Inst307Fight 0
		{ 0, 0x0BACFF, 35, 0, 0x174029, 1 },  // Inst307 35 <- Inst307Fight 1
		{ 0, 0x0BACFF, 35, 0, 0x174029, 2 },  // Inst307 35 <- Inst307Fight 2
		{ 0, 0x0BACFF, 35, 0, 0x174029, 3 },  // Inst307 35 <- Inst307Fight 3
		{ 0, 0x0BACFF, 35, 0, 0x174029, 4 },  // Inst307 35 <- Inst307Fight 4
		{ 0, 0x0BACFF, 35, 0, 0x174029, 5 },  // Inst307 35 <- Inst307Fight 5
		{ 0, 0x0BACFF, 35, 0, 0x174029, 6 },  // Inst307 35 <- Inst307Fight 6
		{ 0, 0x0BACFF, 35, 0, 0x174029, 7 },  // Inst307 35 <- Inst307Fight 7
		{ 0, 0x0BACFF, 35, 0, 0x174029, 8 },  // Inst307 35 <- Inst307Fight 8
		{ 0, 0x0BACFF, 36, 0, 0x174029, 0 },  // Inst307 36 <- Inst307Fight 0
		{ 0, 0x0BACFF, 36, 0, 0x174029, 1 },  // Inst307 36 <- Inst307Fight 1
		{ 0, 0x0BACFF, 36, 0, 0x174029, 2 },  // Inst307 36 <- Inst307Fight 2
		{ 0, 0x0BACFF, 36, 0, 0x174029, 3 },  // Inst307 36 <- Inst307Fight 3
		{ 0, 0x0BACFF, 36, 0, 0x174029, 4 },  // Inst307 36 <- Inst307Fight 4
		{ 0, 0x0BACFF, 36, 0, 0x174029, 5 },  // Inst307 36 <- Inst307Fight 5
		{ 0, 0x0BACFF, 36, 0, 0x174029, 6 },  // Inst307 36 <- Inst307Fight 6
		{ 0, 0x0BACFF, 36, 0, 0x174029, 7 },  // Inst307 36 <- Inst307Fight 7
		{ 0, 0x0BACFF, 36, 0, 0x174029, 8 },  // Inst307 36 <- Inst307Fight 8
		{ 0, 0x0BACFF, 37, 0, 0x174029, 6 },  // Inst307 37 <- Inst307Fight 6
		{ 0, 0x0BACFF, 37, 0, 0x174029, 7 },  // Inst307 37 <- Inst307Fight 7
		{ 0, 0x0BACFF, 38, 0, 0x174029, 6 },  // Inst307 38 <- Inst307Fight 6
		{ 0, 0x0BACFF, 38, 0, 0x174029, 7 },  // Inst307 38 <- Inst307Fight 7
		{ 0, 0x0BACFF, 39, 0, 0x174029, 6 },  // Inst307 39 <- Inst307Fight 6
		{ 0, 0x0BACFF, 39, 0, 0x174029, 7 },  // Inst307 39 <- Inst307Fight 7
		{ 0, 0x0BACFF, 60, 0, 0x174029, 6 },  // Inst307 60 <- Inst307Fight 6
		{ 0, 0x0BACFF, 60, 0, 0x174029, 7 },  // Inst307 60 <- Inst307Fight 7
		{ 0, 0x0BACFF, 1500, 0, 0x0229EE, 2 },  // Inst307 1500 <- MQ302 2
		{ 0, 0x0BACFF, 1500, 0, 0x043275, 1 },  // Inst307 1500 <- RR303 1
		{ 0, 0x0BACFF, 1500, 0, 0x06D646, 1 },  // Inst307 1500 <- DN084 1
		{ 0, 0x0BACFF, 1500, 0, 0x06D646, 2 },  // Inst307 1500 <- DN084 2
		{ 0, 0x0BACFF, 1500, 0, 0x06D646, 3 },  // Inst307 1500 <- DN084 3
		{ 0, 0x0BACFF, 1500, 0, 0x06D646, 4 },  // Inst307 1500 <- DN084 4
		{ 0, 0x0BACFF, 1500, 0, 0x06D646, 5 },  // Inst307 1500 <- DN084 5
		{ 0, 0x0BACFF, 1500, 0, 0x06D646, 6 },  // Inst307 1500 <- DN084 6
		{ 0, 0x0BACFF, 1500, 0, 0x06D646, 7 },  // Inst307 1500 <- DN084 7
		{ 0, 0x0BACFF, 1500, 0, 0x06D646, 8 },  // Inst307 1500 <- DN084 8
		{ 0, 0x0BACFF, 1500, 0, 0x06D646, 9 },  // Inst307 1500 <- DN084 9
		{ 0, 0x0BACFF, 1500, 0, 0x0DDFDB, 0 },  // Inst307 1500 <- Min301 0
		{ 0, 0x0BACFF, 1500, 0, 0x0DDFDB, 1 },  // Inst307 1500 <- Min301 1
		{ 0, 0x0BACFF, 1500, 0, 0x0DFB3C, 0 },  // Inst307 1500 <- MinDestBoS 0
		{ 0, 0x0BACFF, 1500, 0, 0x0FDC8C, 1 },  // Inst307 1500 <- BoS303 1
		{ 0, 0x0BACFF, 1500, 0, 0x0FDC8C, 2 },  // Inst307 1500 <- BoS303 2
		{ 0, 0x0BACFF, 1500, 0, 0x142FD3, 1 },  // Inst307 1500 <- RR304 1
		{ 0, 0x0BACFF, 1500, 0, 0x142FD3, 20 },  // Inst307 1500 <- RR304 20
		{ 0, 0x0BACFF, 1500, 0, 0x142FD3, 25 },  // Inst307 1500 <- RR304 25
		{ 0, 0x0BACFF, 1500, 0, 0x142FD3, 30 },  // Inst307 1500 <- RR304 30
		{ 0, 0x0BACFF, 1500, 0, 0x173ED9, 0 },  // Inst307 1500 <- BoS304 0
		{ 0, 0x0BACFF, 1500, 0, 0x173ED9, 1 },  // Inst307 1500 <- BoS304 1
		{ 0, 0x0BACFF, 1500, 0, 0x173ED9, 2 },  // Inst307 1500 <- BoS304 2
		{ 0, 0x0BACFF, 1500, 0, 0x174029, 0 },  // Inst307 1500 <- Inst307Fight 0
		{ 0, 0x0BACFF, 1500, 0, 0x174029, 1 },  // Inst307 1500 <- Inst307Fight 1
		{ 0, 0x0BACFF, 1500, 0, 0x174029, 2 },  // Inst307 1500 <- Inst307Fight 2
		{ 0, 0x0BACFF, 1500, 0, 0x174029, 3 },  // Inst307 1500 <- Inst307Fight 3
		{ 0, 0x0BACFF, 1500, 0, 0x174029, 4 },  // Inst307 1500 <- Inst307Fight 4
		{ 0, 0x0BACFF, 1500, 0, 0x174029, 5 },  // Inst307 1500 <- Inst307Fight 5
		{ 0, 0x0BACFF, 1500, 0, 0x174029, 6 },  // Inst307 1500 <- Inst307Fight 6
		{ 0, 0x0BACFF, 1500, 0, 0x174029, 7 },  // Inst307 1500 <- Inst307Fight 7
		{ 0, 0x0BACFF, 1500, 0, 0x174029, 8 },  // Inst307 1500 <- Inst307Fight 8
		{ 0, 0x0BAD00, 40, 0, 0x0C9B0B, 50 },  // Inst308 40 <- MQ00 50
		{ 0, 0x0BAD00, 40, 0, 0x0C9B0B, 60 },  // Inst308 40 <- MQ00 60
		{ 0, 0x0BAD00, 50, 0, 0x0C9B0B, 50 },  // Inst308 50 <- MQ00 50
		{ 0, 0x0BAD00, 50, 0, 0x0C9B0B, 60 },  // Inst308 50 <- MQ00 60
		{ 0, 0x0BAD00, 200, 0, 0x0C9B0B, 50 },  // Inst308 200 <- MQ00 50
		{ 0, 0x0BAD00, 200, 0, 0x0C9B0B, 60 },  // Inst308 200 <- MQ00 60
		{ 0, 0x0BDC04, 10, 0, 0x0ADCE5, 0 },  // BoSM02Postquest 10 <- BoSM04 0
		{ 0, 0x0BDC04, 10, 0, 0x0ADCE5, 1 },  // BoSM02Postquest 10 <- BoSM04 1
		{ 0, 0x0BDC04, 10, 0, 0x0ADCE5, 2 },  // BoSM02Postquest 10 <- BoSM04 2
		{ 0, 0x0BDC04, 10, 0, 0x0ADCE5, 3 },  // BoSM02Postquest 10 <- BoSM04 3
		{ 0, 0x0BDC04, 10, 0, 0x0ADCE5, 4 },  // BoSM02Postquest 10 <- BoSM04 4
		{ 0, 0x0BDC04, 20, 0, 0x0ADCE5, 0 },  // BoSM02Postquest 20 <- BoSM04 0
		{ 0, 0x0BDC04, 20, 0, 0x0ADCE5, 1 },  // BoSM02Postquest 20 <- BoSM04 1
		{ 0, 0x0BDC04, 20, 0, 0x0ADCE5, 2 },  // BoSM02Postquest 20 <- BoSM04 2
		{ 0, 0x0BDC04, 20, 0, 0x0ADCE5, 3 },  // BoSM02Postquest 20 <- BoSM04 3
		{ 0, 0x0BDC04, 20, 0, 0x0ADCE5, 4 },  // BoSM02Postquest 20 <- BoSM04 4
		{ 0, 0x0BDC04, 30, 0, 0x0ADCE5, 0 },  // BoSM02Postquest 30 <- BoSM04 0
		{ 0, 0x0BDC04, 30, 0, 0x0ADCE5, 1 },  // BoSM02Postquest 30 <- BoSM04 1
		{ 0, 0x0BDC04, 30, 0, 0x0ADCE5, 2 },  // BoSM02Postquest 30 <- BoSM04 2
		{ 0, 0x0BDC04, 30, 0, 0x0ADCE5, 3 },  // BoSM02Postquest 30 <- BoSM04 3
		{ 0, 0x0BDC04, 30, 0, 0x0ADCE5, 4 },  // BoSM02Postquest 30 <- BoSM04 4
		{ 0, 0x0BDC04, 40, 0, 0x0DFB3C, 0 },  // BoSM02Postquest 40 <- MinDestBoS 0
		{ 0, 0x0BDC04, 40, 0, 0x142FD3, 20 },  // BoSM02Postquest 40 <- RR304 20
		{ 0, 0x0BDC04, 40, 0, 0x142FD3, 25 },  // BoSM02Postquest 40 <- RR304 25
		{ 0, 0x0BDC04, 50, 0, 0x0DFB3C, 0 },  // BoSM02Postquest 50 <- MinDestBoS 0
		{ 0, 0x0DDFDB, 10, 0, 0x0229EE, 2 },  // Min301 10 <- MQ302 2
		{ 0, 0x0DDFDB, 10, 0, 0x043275, 1 },  // Min301 10 <- RR303 1
		{ 0, 0x0DDFDB, 10, 0, 0x06D646, 2 },  // Min301 10 <- DN084 2
		{ 0, 0x0DDFDB, 10, 0, 0x06D646, 4 },  // Min301 10 <- DN084 4
		{ 0, 0x0DDFDB, 10, 0, 0x06D646, 6 },  // Min301 10 <- DN084 6
		{ 0, 0x0DDFDB, 10, 0, 0x06D646, 8 },  // Min301 10 <- DN084 8
		{ 0, 0x0DDFDB, 10, 0, 0x0DDFDB, 0 },  // Min301 10 <- Min301 0
		{ 0, 0x0DDFDB, 10, 0, 0x0DDFDB, 1 },  // Min301 10 <- Min301 1
		{ 0, 0x0DDFDB, 10, 0, 0x0DFB3C, 0 },  // Min301 10 <- MinDestBoS 0
		{ 0, 0x0DDFDB, 10, 0, 0x142FD3, 1 },  // Min301 10 <- RR304 1
		{ 0, 0x0DDFDB, 10, 0, 0x142FD3, 20 },  // Min301 10 <- RR304 20
		{ 0, 0x0DDFDB, 10, 0, 0x142FD3, 25 },  // Min301 10 <- RR304 25
		{ 0, 0x0DDFDB, 10, 0, 0x142FD3, 30 },  // Min301 10 <- RR304 30
		{ 0, 0x0DDFDB, 10, 0, 0x173ED9, 0 },  // Min301 10 <- BoS304 0
		{ 0, 0x0DDFDB, 10, 0, 0x173ED9, 1 },  // Min301 10 <- BoS304 1
		{ 0, 0x0DDFDB, 10, 0, 0x173ED9, 2 },  // Min301 10 <- BoS304 2
		{ 0, 0x0DDFDB, 10, 0, 0x174029, 0 },  // Min301 10 <- Inst307Fight 0
		{ 0, 0x0DDFDB, 10, 0, 0x174029, 1 },  // Min301 10 <- Inst307Fight 1
		{ 0, 0x0DDFDB, 10, 0, 0x174029, 2 },  // Min301 10 <- Inst307Fight 2
		{ 0, 0x0DDFDB, 10, 0, 0x174029, 3 },  // Min301 10 <- Inst307Fight 3
		{ 0, 0x0DDFDB, 10, 0, 0x174029, 4 },  // Min301 10 <- Inst307Fight 4
		{ 0, 0x0DDFDB, 10, 0, 0x174029, 5 },  // Min301 10 <- Inst307Fight 5
		{ 0, 0x0DDFDB, 10, 0, 0x174029, 6 },  // Min301 10 <- Inst307Fight 6
		{ 0, 0x0DDFDB, 10, 0, 0x174029, 7 },  // Min301 10 <- Inst307Fight 7
		{ 0, 0x0DDFDB, 10, 0, 0x174029, 8 },  // Min301 10 <- Inst307Fight 8
		{ 0, 0x0DDFDB, 100, 0, 0x0DFB3C, 0 },  // Min301 100 <- MinDestBoS 0
		{ 0, 0x0DFB3C, 10, 0, 0x0229EE, 2 },  // MinDestBoS 10 <- MQ302 2
		{ 0, 0x0DFB3C, 10, 0, 0x043275, 1 },  // MinDestBoS 10 <- RR303 1
		{ 0, 0x0DFB3C, 10, 0, 0x06D646, 2 },  // MinDestBoS 10 <- DN084 2
		{ 0, 0x0DFB3C, 10, 0, 0x06D646, 4 },  // MinDestBoS 10 <- DN084 4
		{ 0, 0x0DFB3C, 10, 0, 0x06D646, 6 },  // MinDestBoS 10 <- DN084 6
		{ 0, 0x0DFB3C, 10, 0, 0x06D646, 8 },  // MinDestBoS 10 <- DN084 8
		{ 0, 0x0DFB3C, 10, 0, 0x0DDFDB, 0 },  // MinDestBoS 10 <- Min301 0
		{ 0, 0x0DFB3C, 10, 0, 0x0DDFDB, 1 },  // MinDestBoS 10 <- Min301 1
		{ 0, 0x0DFB3C, 10, 0, 0x0DFB3C, 0 },  // MinDestBoS 10 <- MinDestBoS 0
		{ 0, 0x0DFB3C, 10, 0, 0x142FD3, 1 },  // MinDestBoS 10 <- RR304 1
		{ 0, 0x0DFB3C, 10, 0, 0x142FD3, 20 },  // MinDestBoS 10 <- RR304 20
		{ 0, 0x0DFB3C, 10, 0, 0x142FD3, 25 },  // MinDestBoS 10 <- RR304 25
		{ 0, 0x0DFB3C, 10, 0, 0x142FD3, 30 },  // MinDestBoS 10 <- RR304 30
		{ 0, 0x0DFB3C, 10, 0, 0x173ED9, 0 },  // MinDestBoS 10 <- BoS304 0
		{ 0, 0x0DFB3C, 10, 0, 0x173ED9, 1 },  // MinDestBoS 10 <- BoS304 1
		{ 0, 0x0DFB3C, 10, 0, 0x173ED9, 2 },  // MinDestBoS 10 <- BoS304 2
		{ 0, 0x0DFB3C, 10, 0, 0x174029, 0 },  // MinDestBoS 10 <- Inst307Fight 0
		{ 0, 0x0DFB3C, 10, 0, 0x174029, 1 },  // MinDestBoS 10 <- Inst307Fight 1
		{ 0, 0x0DFB3C, 10, 0, 0x174029, 2 },  // MinDestBoS 10 <- Inst307Fight 2
		{ 0, 0x0DFB3C, 10, 0, 0x174029, 3 },  // MinDestBoS 10 <- Inst307Fight 3
		{ 0, 0x0DFB3C, 10, 0, 0x174029, 4 },  // MinDestBoS 10 <- Inst307Fight 4
		{ 0, 0x0DFB3C, 10, 0, 0x174029, 5 },  // MinDestBoS 10 <- Inst307Fight 5
		{ 0, 0x0DFB3C, 10, 0, 0x174029, 6 },  // MinDestBoS 10 <- Inst307Fight 6
		{ 0, 0x0DFB3C, 10, 0, 0x174029, 7 },  // MinDestBoS 10 <- Inst307Fight 7
		{ 0, 0x0DFB3C, 10, 0, 0x174029, 8 },  // MinDestBoS 10 <- Inst307Fight 8
		{ 0, 0x0E2058, 5, 0, 0x0229EE, 2 },  // Inst301 5 <- MQ302 2
		{ 0, 0x0E2058, 5, 0, 0x043275, 1 },  // Inst301 5 <- RR303 1
		{ 0, 0x0E2058, 5, 0, 0x06D646, 1 },  // Inst301 5 <- DN084 1
		{ 0, 0x0E2058, 5, 0, 0x06D646, 2 },  // Inst301 5 <- DN084 2
		{ 0, 0x0E2058, 5, 0, 0x06D646, 3 },  // Inst301 5 <- DN084 3
		{ 0, 0x0E2058, 5, 0, 0x06D646, 4 },  // Inst301 5 <- DN084 4
		{ 0, 0x0E2058, 5, 0, 0x06D646, 5 },  // Inst301 5 <- DN084 5
		{ 0, 0x0E2058, 5, 0, 0x06D646, 6 },  // Inst301 5 <- DN084 6
		{ 0, 0x0E2058, 5, 0, 0x06D646, 7 },  // Inst301 5 <- DN084 7
		{ 0, 0x0E2058, 5, 0, 0x06D646, 8 },  // Inst301 5 <- DN084 8
		{ 0, 0x0E2058, 5, 0, 0x06D646, 9 },  // Inst301 5 <- DN084 9
		{ 0, 0x0E2058, 5, 0, 0x0DDFDB, 0 },  // Inst301 5 <- Min301 0
		{ 0, 0x0E2058, 5, 0, 0x0DDFDB, 1 },  // Inst301 5 <- Min301 1
		{ 0, 0x0E2058, 5, 0, 0x0DFB3C, 0 },  // Inst301 5 <- MinDestBoS 0
		{ 0, 0x0E2058, 5, 0, 0x0FDC8C, 1 },  // Inst301 5 <- BoS303 1
		{ 0, 0x0E2058, 5, 0, 0x0FDC8C, 2 },  // Inst301 5 <- BoS303 2
		{ 0, 0x0E2058, 5, 0, 0x142FD3, 1 },  // Inst301 5 <- RR304 1
		{ 0, 0x0E2058, 5, 0, 0x142FD3, 20 },  // Inst301 5 <- RR304 20
		{ 0, 0x0E2058, 5, 0, 0x142FD3, 25 },  // Inst301 5 <- RR304 25
		{ 0, 0x0E2058, 5, 0, 0x142FD3, 30 },  // Inst301 5 <- RR304 30
		{ 0, 0x0E2058, 5, 0, 0x173ED9, 0 },  // Inst301 5 <- BoS304 0
		{ 0, 0x0E2058, 5, 0, 0x173ED9, 1 },  // Inst301 5 <- BoS304 1
		{ 0, 0x0E2058, 5, 0, 0x173ED9, 2 },  // Inst301 5 <- BoS304 2
		{ 0, 0x0E2058, 5, 0, 0x174029, 0 },  // Inst301 5 <- Inst307Fight 0
		{ 0, 0x0E2058, 5, 0, 0x174029, 1 },  // Inst301 5 <- Inst307Fight 1
		{ 0, 0x0E2058, 5, 0, 0x174029, 2 },  // Inst301 5 <- Inst307Fight 2
		{ 0, 0x0E2058, 5, 0, 0x174029, 3 },  // Inst301 5 <- Inst307Fight 3
		{ 0, 0x0E2058, 5, 0, 0x174029, 4 },  // Inst301 5 <- Inst307Fight 4
		{ 0, 0x0E2058, 5, 0, 0x174029, 5 },  // Inst301 5 <- Inst307Fight 5
		{ 0, 0x0E2058, 5, 0, 0x174029, 6 },  // Inst301 5 <- Inst307Fight 6
		{ 0, 0x0E2058, 5, 0, 0x174029, 7 },  // Inst301 5 <- Inst307Fight 7
		{ 0, 0x0E2058, 5, 0, 0x174029, 8 },  // Inst301 5 <- Inst307Fight 8
		{ 0, 0x0E2058, 1500, 0, 0x0229EE, 2 },  // Inst301 1500 <- MQ302 2
		{ 0, 0x0E2058, 1500, 0, 0x043275, 1 },  // Inst301 1500 <- RR303 1
		{ 0, 0x0E2058, 1500, 0, 0x06D646, 1 },  // Inst301 1500 <- DN084 1
		{ 0, 0x0E2058, 1500, 0, 0x06D646, 2 },  // Inst301 1500 <- DN084 2
		{ 0, 0x0E2058, 1500, 0, 0x06D646, 3 },  // Inst301 1500 <- DN084 3
		{ 0, 0x0E2058, 1500, 0, 0x06D646, 4 },  // Inst301 1500 <- DN084 4
		{ 0, 0x0E2058, 1500, 0, 0x06D646, 5 },  // Inst301 1500 <- DN084 5
		{ 0, 0x0E2058, 1500, 0, 0x06D646, 6 },  // Inst301 1500 <- DN084 6
		{ 0, 0x0E2058, 1500, 0, 0x06D646, 7 },  // Inst301 1500 <- DN084 7
		{ 0, 0x0E2058, 1500, 0, 0x06D646, 8 },  // Inst301 1500 <- DN084 8
		{ 0, 0x0E2058, 1500, 0, 0x06D646, 9 },  // Inst301 1500 <- DN084 9
		{ 0, 0x0E2058, 1500, 0, 0x0DDFDB, 0 },  // Inst301 1500 <- Min301 0
		{ 0, 0x0E2058, 1500, 0, 0x0DDFDB, 1 },  // Inst301 1500 <- Min301 1
		{ 0, 0x0E2058, 1500, 0, 0x0DFB3C, 0 },  // Inst301 1500 <- MinDestBoS 0
		{ 0, 0x0E2058, 1500, 0, 0x0FDC8C, 1 },  // Inst301 1500 <- BoS303 1
		{ 0, 0x0E2058, 1500, 0, 0x0FDC8C, 2 },  // Inst301 1500 <- BoS303 2
		{ 0, 0x0E2058, 1500, 0, 0x142FD3, 1 },  // Inst301 1500 <- RR304 1
		{ 0, 0x0E2058, 1500, 0, 0x142FD3, 20 },  // Inst301 1500 <- RR304 20
		{ 0, 0x0E2058, 1500, 0, 0x142FD3, 25 },  // Inst301 1500 <- RR304 25
		{ 0, 0x0E2058, 1500, 0, 0x142FD3, 30 },  // Inst301 1500 <- RR304 30
		{ 0, 0x0E2058, 1500, 0, 0x173ED9, 0 },  // Inst301 1500 <- BoS304 0
		{ 0, 0x0E2058, 1500, 0, 0x173ED9, 1 },  // Inst301 1500 <- BoS304 1
		{ 0, 0x0E2058, 1500, 0, 0x173ED9, 2 },  // Inst301 1500 <- BoS304 2
		{ 0, 0x0E2058, 1500, 0, 0x174029, 0 },  // Inst301 1500 <- Inst307Fight 0
		{ 0, 0x0E2058, 1500, 0, 0x174029, 1 },  // Inst301 1500 <- Inst307Fight 1
		{ 0, 0x0E2058, 1500, 0, 0x174029, 2 },  // Inst301 1500 <- Inst307Fight 2
		{ 0, 0x0E2058, 1500, 0, 0x174029, 3 },  // Inst301 1500 <- Inst307Fight 3
		{ 0, 0x0E2058, 1500, 0, 0x174029, 4 },  // Inst301 1500 <- Inst307Fight 4
		{ 0, 0x0E2058, 1500, 0, 0x174029, 5 },  // Inst301 1500 <- Inst307Fight 5
		{ 0, 0x0E2058, 1500, 0, 0x174029, 6 },  // Inst301 1500 <- Inst307Fight 6
		{ 0, 0x0E2058, 1500, 0, 0x174029, 7 },  // Inst301 1500 <- Inst307Fight 7
		{ 0, 0x0E2058, 1500, 0, 0x174029, 8 },  // Inst301 1500 <- Inst307Fight 8
		{ 0, 0x0EBE71, 10, 0, 0x0229EE, 2 },  // MQ00MamaMurphy 10 <- MQ302 2
		{ 0, 0x0EBE71, 10, 0, 0x0DDFDB, 0 },  // MQ00MamaMurphy 10 <- Min301 0
		{ 0, 0x0EBE71, 10, 0, 0x0DDFDB, 1 },  // MQ00MamaMurphy 10 <- Min301 1
		{ 0, 0x0EBE71, 10, 0, 0x0DFB3C, 0 },  // MQ00MamaMurphy 10 <- MinDestBoS 0
		{ 0, 0x0F8D39, 10, 0, 0x06D646, 7 },  // DN084_BoS303Battle 10 <- DN084 7
		{ 0, 0x0F8D39, 10, 0, 0x06D646, 8 },  // DN084_BoS303Battle 10 <- DN084 8
		{ 0, 0x0F8D3A, 10, 0, 0x06D646, 7 },  // DN084_Inst303Battle 10 <- DN084 7
		{ 0, 0x0F8D3A, 10, 0, 0x06D646, 8 },  // DN084_Inst303Battle 10 <- DN084 8
		{ 0, 0x0FAC86, 10, 0, 0x0229EA, 0 },  // MQ202NickPostSurgery 10 <- MQ203 0
		{ 0, 0x0FAC86, 100, 0, 0x0229FE, 0 },  // MQ202NickPostSurgery 100 <- MS07c 0
		{ 0, 0x0FAC86, 100, 0, 0x0229FE, 1 },  // MQ202NickPostSurgery 100 <- MS07c 1
		{ 0, 0x0FAC86, 100, 0, 0x0229FE, 190 },  // MQ202NickPostSurgery 100 <- MS07c 190
		{ 0, 0x0FDC8C, 10, 0, 0x06D646, 1 },  // BoS303 10 <- DN084 1
		{ 0, 0x0FDC8C, 10, 0, 0x06D646, 3 },  // BoS303 10 <- DN084 3
		{ 0, 0x0FDC8C, 10, 0, 0x06D646, 5 },  // BoS303 10 <- DN084 5
		{ 0, 0x0FDC8C, 10, 0, 0x06D646, 7 },  // BoS303 10 <- DN084 7
		{ 0, 0x0FDC8C, 10, 0, 0x06D646, 9 },  // BoS303 10 <- DN084 9
		{ 0, 0x0FDC8C, 10, 0, 0x0FDC8C, 0 },  // BoS303 10 <- BoS303 0
		{ 0, 0x0FDC8C, 10, 0, 0x0FDC8C, 1 },  // BoS303 10 <- BoS303 1
		{ 0, 0x0FDC8C, 10, 0, 0x0FDC8C, 2 },  // BoS303 10 <- BoS303 2
		{ 0, 0x0FDC8C, 10, 0, 0x0FDC8C, 3 },  // BoS303 10 <- BoS303 3
		{ 0, 0x0FDC8C, 10, 0, 0x173ED9, 0 },  // BoS303 10 <- BoS304 0
		{ 0, 0x0FDC8C, 10, 0, 0x173ED9, 1 },  // BoS303 10 <- BoS304 1
		{ 0, 0x0FDC8C, 10, 0, 0x173ED9, 2 },  // BoS303 10 <- BoS304 2
		{ 0, 0x0FDC8C, 15, 0, 0x06D646, 1 },  // BoS303 15 <- DN084 1
		{ 0, 0x0FDC8C, 15, 0, 0x06D646, 3 },  // BoS303 15 <- DN084 3
		{ 0, 0x0FDC8C, 15, 0, 0x06D646, 5 },  // BoS303 15 <- DN084 5
		{ 0, 0x0FDC8C, 15, 0, 0x06D646, 7 },  // BoS303 15 <- DN084 7
		{ 0, 0x0FDC8C, 15, 0, 0x06D646, 9 },  // BoS303 15 <- DN084 9
		{ 0, 0x0FDC8C, 15, 0, 0x0FDC8C, 1 },  // BoS303 15 <- BoS303 1
		{ 0, 0x0FDC8C, 15, 0, 0x0FDC8C, 2 },  // BoS303 15 <- BoS303 2
		{ 0, 0x0FDC8C, 15, 0, 0x0FDC8C, 3 },  // BoS303 15 <- BoS303 3
		{ 0, 0x0FDC8C, 20, 0, 0x06D646, 1 },  // BoS303 20 <- DN084 1
		{ 0, 0x0FDC8C, 20, 0, 0x06D646, 3 },  // BoS303 20 <- DN084 3
		{ 0, 0x0FDC8C, 20, 0, 0x06D646, 5 },  // BoS303 20 <- DN084 5
		{ 0, 0x0FDC8C, 20, 0, 0x06D646, 7 },  // BoS303 20 <- DN084 7
		{ 0, 0x0FDC8C, 20, 0, 0x06D646, 9 },  // BoS303 20 <- DN084 9
		{ 0, 0x0FDC8C, 20, 0, 0x0FDC8C, 1 },  // BoS303 20 <- BoS303 1
		{ 0, 0x0FDC8C, 20, 0, 0x0FDC8C, 2 },  // BoS303 20 <- BoS303 2
		{ 0, 0x0FDC8C, 20, 0, 0x0FDC8C, 3 },  // BoS303 20 <- BoS303 3
		{ 0, 0x0FDC8C, 30, 0, 0x06D646, 1 },  // BoS303 30 <- DN084 1
		{ 0, 0x0FDC8C, 30, 0, 0x06D646, 3 },  // BoS303 30 <- DN084 3
		{ 0, 0x0FDC8C, 30, 0, 0x06D646, 5 },  // BoS303 30 <- DN084 5
		{ 0, 0x0FDC8C, 30, 0, 0x06D646, 7 },  // BoS303 30 <- DN084 7
		{ 0, 0x0FDC8C, 30, 0, 0x06D646, 9 },  // BoS303 30 <- DN084 9
		{ 0, 0x0FDC8C, 30, 0, 0x0FDC8C, 1 },  // BoS303 30 <- BoS303 1
		{ 0, 0x0FDC8C, 30, 0, 0x0FDC8C, 2 },  // BoS303 30 <- BoS303 2
		{ 0, 0x0FDC8C, 35, 0, 0x06D646, 1 },  // BoS303 35 <- DN084 1
		{ 0, 0x0FDC8C, 35, 0, 0x06D646, 3 },  // BoS303 35 <- DN084 3
		{ 0, 0x0FDC8C, 35, 0, 0x06D646, 5 },  // BoS303 35 <- DN084 5
		{ 0, 0x0FDC8C, 35, 0, 0x06D646, 7 },  // BoS303 35 <- DN084 7
		{ 0, 0x0FDC8C, 35, 0, 0x06D646, 9 },  // BoS303 35 <- DN084 9
		{ 0, 0x0FDC8C, 35, 0, 0x0FDC8C, 1 },  // BoS303 35 <- BoS303 1
		{ 0, 0x0FDC8C, 35, 0, 0x0FDC8C, 2 },  // BoS303 35 <- BoS303 2
		{ 0, 0x0FDC8C, 40, 0, 0x06D646, 3 },  // BoS303 40 <- DN084 3
		{ 0, 0x0FDC8C, 40, 0, 0x06D646, 4 },  // BoS303 40 <- DN084 4
		{ 0, 0x0FDC8C, 40, 0, 0x06D646, 5 },  // BoS303 40 <- DN084 5
		{ 0, 0x0FDC8C, 40, 0, 0x06D646, 6 },  // BoS303 40 <- DN084 6
		{ 0, 0x0FDC8C, 40, 0, 0x06D646, 7 },  // BoS303 40 <- DN084 7
		{ 0, 0x0FDC8C, 40, 0, 0x06D646, 8 },  // BoS303 40 <- DN084 8
		{ 0, 0x0FDC8C, 40, 0, 0x06D646, 9 },  // BoS303 40 <- DN084 9
		{ 0, 0x0FDC8C, 40, 0, 0x0FDC8C, 1 },  // BoS303 40 <- BoS303 1
		{ 0, 0x0FDC8C, 40, 0, 0x0FDC8C, 2 },  // BoS303 40 <- BoS303 2
		{ 0, 0x0FDC8C, 50, 0, 0x06D646, 3 },  // BoS303 50 <- DN084 3
		{ 0, 0x0FDC8C, 50, 0, 0x06D646, 4 },  // BoS303 50 <- DN084 4
		{ 0, 0x0FDC8C, 50, 0, 0x06D646, 5 },  // BoS303 50 <- DN084 5
		{ 0, 0x0FDC8C, 50, 0, 0x06D646, 6 },  // BoS303 50 <- DN084 6
		{ 0, 0x0FDC8C, 50, 0, 0x06D646, 7 },  // BoS303 50 <- DN084 7
		{ 0, 0x0FDC8C, 50, 0, 0x06D646, 8 },  // BoS303 50 <- DN084 8
		{ 0, 0x0FDC8C, 50, 0, 0x06D646, 9 },  // BoS303 50 <- DN084 9
		{ 0, 0x0FDC8C, 50, 0, 0x0FDC8C, 2 },  // BoS303 50 <- BoS303 2
		{ 0, 0x0FDC8C, 60, 0, 0x06D646, 3 },  // BoS303 60 <- DN084 3
		{ 0, 0x0FDC8C, 60, 0, 0x06D646, 4 },  // BoS303 60 <- DN084 4
		{ 0, 0x0FDC8C, 60, 0, 0x06D646, 5 },  // BoS303 60 <- DN084 5
		{ 0, 0x0FDC8C, 60, 0, 0x06D646, 6 },  // BoS303 60 <- DN084 6
		{ 0, 0x0FDC8C, 60, 0, 0x06D646, 7 },  // BoS303 60 <- DN084 7
		{ 0, 0x0FDC8C, 60, 0, 0x06D646, 8 },  // BoS303 60 <- DN084 8
		{ 0, 0x0FDC8C, 60, 0, 0x06D646, 9 },  // BoS303 60 <- DN084 9
		{ 0, 0x0FDC8C, 60, 0, 0x0FDC8C, 2 },  // BoS303 60 <- BoS303 2
		{ 0, 0x0FDC8C, 70, 0, 0x06D646, 3 },  // BoS303 70 <- DN084 3
		{ 0, 0x0FDC8C, 70, 0, 0x06D646, 4 },  // BoS303 70 <- DN084 4
		{ 0, 0x0FDC8C, 70, 0, 0x06D646, 5 },  // BoS303 70 <- DN084 5
		{ 0, 0x0FDC8C, 70, 0, 0x06D646, 6 },  // BoS303 70 <- DN084 6
		{ 0, 0x0FDC8C, 70, 0, 0x06D646, 7 },  // BoS303 70 <- DN084 7
		{ 0, 0x0FDC8C, 70, 0, 0x06D646, 8 },  // BoS303 70 <- DN084 8
		{ 0, 0x0FDC8C, 70, 0, 0x06D646, 9 },  // BoS303 70 <- DN084 9
		{ 0, 0x0FDC8C, 70, 0, 0x0FDC8C, 2 },  // BoS303 70 <- BoS303 2
		{ 0, 0x0FDC8C, 80, 0, 0x06D646, 5 },  // BoS303 80 <- DN084 5
		{ 0, 0x0FDC8C, 80, 0, 0x06D646, 7 },  // BoS303 80 <- DN084 7
		{ 0, 0x0FDC8C, 90, 0, 0x06D646, 4 },  // BoS303 90 <- DN084 4
		{ 0, 0x0FDC8C, 90, 0, 0x06D646, 5 },  // BoS303 90 <- DN084 5
		{ 0, 0x0FDC8C, 90, 0, 0x06D646, 7 },  // BoS303 90 <- DN084 7
		{ 0, 0x0FDC8C, 100, 0, 0x06D646, 5 },  // BoS303 100 <- DN084 5
		{ 0, 0x0FDC8C, 100, 0, 0x06D646, 6 },  // BoS303 100 <- DN084 6
		{ 0, 0x0FDC8C, 100, 0, 0x06D646, 7 },  // BoS303 100 <- DN084 7
		{ 0, 0x0FDC8C, 100, 0, 0x06D646, 8 },  // BoS303 100 <- DN084 8
		{ 0, 0x0FDC8C, 120, 0, 0x06D646, 7 },  // BoS303 120 <- DN084 7
		{ 0, 0x0FDC8C, 120, 0, 0x06D646, 8 },  // BoS303 120 <- DN084 8
		{ 0, 0x0FDC8C, 130, 0, 0x06D646, 7 },  // BoS303 130 <- DN084 7
		{ 0, 0x0FDC8C, 140, 0, 0x06D646, 7 },  // BoS303 140 <- DN084 7
		{ 0, 0x0FDC8C, 150, 0, 0x06D646, 7 },  // BoS303 150 <- DN084 7
		{ 0, 0x0FDC8C, 150, 0, 0x06D646, 8 },  // BoS303 150 <- DN084 8
		{ 0, 0x0FDC8C, 160, 0, 0x06D646, 7 },  // BoS303 160 <- DN084 7
		{ 0, 0x0FDC8C, 160, 0, 0x06D646, 8 },  // BoS303 160 <- DN084 8
		{ 0, 0x0FDC8C, 170, 0, 0x06D646, 7 },  // BoS303 170 <- DN084 7
		{ 0, 0x0FDC8C, 250, 0, 0x0229EE, 2 },  // BoS303 250 <- MQ302 2
		{ 0, 0x0FDC8C, 250, 0, 0x043275, 1 },  // BoS303 250 <- RR303 1
		{ 0, 0x0FDC8C, 250, 0, 0x06D646, 2 },  // BoS303 250 <- DN084 2
		{ 0, 0x0FDC8C, 250, 0, 0x06D646, 4 },  // BoS303 250 <- DN084 4
		{ 0, 0x0FDC8C, 250, 0, 0x06D646, 6 },  // BoS303 250 <- DN084 6
		{ 0, 0x0FDC8C, 250, 0, 0x06D646, 8 },  // BoS303 250 <- DN084 8
		{ 0, 0x0FDC8C, 250, 0, 0x142FD3, 1 },  // BoS303 250 <- RR304 1
		{ 0, 0x0FDC8C, 250, 0, 0x142FD3, 20 },  // BoS303 250 <- RR304 20
		{ 0, 0x0FDC8C, 250, 0, 0x142FD3, 25 },  // BoS303 250 <- RR304 25
		{ 0, 0x0FDC8C, 250, 0, 0x142FD3, 30 },  // BoS303 250 <- RR304 30
		{ 0, 0x0FDC8C, 250, 0, 0x173ED9, 0 },  // BoS303 250 <- BoS304 0
		{ 0, 0x0FDC8C, 250, 0, 0x173ED9, 1 },  // BoS303 250 <- BoS304 1
		{ 0, 0x0FDC8C, 250, 0, 0x173ED9, 2 },  // BoS303 250 <- BoS304 2
		{ 0, 0x0FDC8C, 250, 0, 0x174029, 0 },  // BoS303 250 <- Inst307Fight 0
		{ 0, 0x0FDC8C, 250, 0, 0x174029, 1 },  // BoS303 250 <- Inst307Fight 1
		{ 0, 0x0FDC8C, 250, 0, 0x174029, 2 },  // BoS303 250 <- Inst307Fight 2
		{ 0, 0x0FDC8C, 250, 0, 0x174029, 3 },  // BoS303 250 <- Inst307Fight 3
		{ 0, 0x0FDC8C, 250, 0, 0x174029, 4 },  // BoS303 250 <- Inst307Fight 4
		{ 0, 0x0FDC8C, 250, 0, 0x174029, 5 },  // BoS303 250 <- Inst307Fight 5
		{ 0, 0x0FDC8C, 250, 0, 0x174029, 6 },  // BoS303 250 <- Inst307Fight 6
		{ 0, 0x0FDC8C, 250, 0, 0x174029, 7 },  // BoS303 250 <- Inst307Fight 7
		{ 0, 0x0FDC8C, 250, 0, 0x174029, 8 },  // BoS303 250 <- Inst307Fight 8
		{ 0, 0x0FDC8C, 255, 0, 0x173ED9, 0 },  // BoS303 255 <- BoS304 0
		{ 0, 0x0FDC8C, 255, 0, 0x173ED9, 1 },  // BoS303 255 <- BoS304 1
		{ 0, 0x0FDC8C, 255, 0, 0x173ED9, 2 },  // BoS303 255 <- BoS304 2
		{ 0, 0x0FDC8C, 355, 0, 0x0229EE, 2 },  // BoS303 355 <- MQ302 2
		{ 0, 0x0FDC8C, 355, 0, 0x043275, 1 },  // BoS303 355 <- RR303 1
		{ 0, 0x0FDC8C, 355, 0, 0x06D646, 2 },  // BoS303 355 <- DN084 2
		{ 0, 0x0FDC8C, 355, 0, 0x06D646, 4 },  // BoS303 355 <- DN084 4
		{ 0, 0x0FDC8C, 355, 0, 0x06D646, 6 },  // BoS303 355 <- DN084 6
		{ 0, 0x0FDC8C, 355, 0, 0x06D646, 8 },  // BoS303 355 <- DN084 8
		{ 0, 0x0FDC8C, 355, 0, 0x142FD3, 1 },  // BoS303 355 <- RR304 1
		{ 0, 0x0FDC8C, 355, 0, 0x142FD3, 20 },  // BoS303 355 <- RR304 20
		{ 0, 0x0FDC8C, 355, 0, 0x142FD3, 25 },  // BoS303 355 <- RR304 25
		{ 0, 0x0FDC8C, 355, 0, 0x142FD3, 30 },  // BoS303 355 <- RR304 30
		{ 0, 0x0FDC8C, 355, 0, 0x174029, 0 },  // BoS303 355 <- Inst307Fight 0
		{ 0, 0x0FDC8C, 355, 0, 0x174029, 1 },  // BoS303 355 <- Inst307Fight 1
		{ 0, 0x0FDC8C, 355, 0, 0x174029, 2 },  // BoS303 355 <- Inst307Fight 2
		{ 0, 0x0FDC8C, 355, 0, 0x174029, 3 },  // BoS303 355 <- Inst307Fight 3
		{ 0, 0x0FDC8C, 355, 0, 0x174029, 4 },  // BoS303 355 <- Inst307Fight 4
		{ 0, 0x0FDC8C, 355, 0, 0x174029, 5 },  // BoS303 355 <- Inst307Fight 5
		{ 0, 0x0FDC8C, 355, 0, 0x174029, 6 },  // BoS303 355 <- Inst307Fight 6
		{ 0, 0x0FDC8C, 355, 0, 0x174029, 7 },  // BoS303 355 <- Inst307Fight 7
		{ 0, 0x0FDC8C, 355, 0, 0x174029, 8 },  // BoS303 355 <- Inst307Fight 8
		{ 0, 0x107A1C, 10, 0, 0x0FDC8C, 0 },  // BoS302B 10 <- BoS303 0
		{ 0, 0x107A1C, 10, 0, 0x0FDC8C, 1 },  // BoS302B 10 <- BoS303 1
		{ 0, 0x107A1C, 10, 0, 0x0FDC8C, 2 },  // BoS302B 10 <- BoS303 2
		{ 0, 0x107A1C, 10, 0, 0x0FDC8C, 3 },  // BoS302B 10 <- BoS303 3
		{ 0, 0x107A1C, 10, 0, 0x107A1C, 0 },  // BoS302B 10 <- BoS302B 0
		{ 0, 0x107A1C, 10, 0, 0x173ED9, 0 },  // BoS302B 10 <- BoS304 0
		{ 0, 0x107A1C, 10, 0, 0x173ED9, 1 },  // BoS302B 10 <- BoS304 1
		{ 0, 0x107A1C, 10, 0, 0x173ED9, 2 },  // BoS302B 10 <- BoS304 2
		{ 0, 0x107A1C, 255, 0, 0x0FDC8C, 0 },  // BoS302B 255 <- BoS303 0
		{ 0, 0x107A1C, 255, 0, 0x0FDC8C, 1 },  // BoS302B 255 <- BoS303 1
		{ 0, 0x107A1C, 255, 0, 0x0FDC8C, 2 },  // BoS302B 255 <- BoS303 2
		{ 0, 0x107A1C, 255, 0, 0x0FDC8C, 3 },  // BoS302B 255 <- BoS303 3
		{ 0, 0x107A1C, 255, 0, 0x173ED9, 0 },  // BoS302B 255 <- BoS304 0
		{ 0, 0x107A1C, 255, 0, 0x173ED9, 1 },  // BoS302B 255 <- BoS304 1
		{ 0, 0x107A1C, 255, 0, 0x173ED9, 2 },  // BoS302B 255 <- BoS304 2
		{ 0, 0x107A1C, 355, 0, 0x0229EE, 2 },  // BoS302B 355 <- MQ302 2
		{ 0, 0x107A1C, 355, 0, 0x043275, 1 },  // BoS302B 355 <- RR303 1
		{ 0, 0x107A1C, 355, 0, 0x06D646, 2 },  // BoS302B 355 <- DN084 2
		{ 0, 0x107A1C, 355, 0, 0x06D646, 4 },  // BoS302B 355 <- DN084 4
		{ 0, 0x107A1C, 355, 0, 0x06D646, 6 },  // BoS302B 355 <- DN084 6
		{ 0, 0x107A1C, 355, 0, 0x06D646, 8 },  // BoS302B 355 <- DN084 8
		{ 0, 0x107A1C, 355, 0, 0x142FD3, 1 },  // BoS302B 355 <- RR304 1
		{ 0, 0x107A1C, 355, 0, 0x142FD3, 20 },  // BoS302B 355 <- RR304 20
		{ 0, 0x107A1C, 355, 0, 0x142FD3, 25 },  // BoS302B 355 <- RR304 25
		{ 0, 0x107A1C, 355, 0, 0x142FD3, 30 },  // BoS302B 355 <- RR304 30
		{ 0, 0x107A1C, 355, 0, 0x174029, 0 },  // BoS302B 355 <- Inst307Fight 0
		{ 0, 0x107A1C, 355, 0, 0x174029, 1 },  // BoS302B 355 <- Inst307Fight 1
		{ 0, 0x107A1C, 355, 0, 0x174029, 2 },  // BoS302B 355 <- Inst307Fight 2
		{ 0, 0x107A1C, 355, 0, 0x174029, 3 },  // BoS302B 355 <- Inst307Fight 3
		{ 0, 0x107A1C, 355, 0, 0x174029, 4 },  // BoS302B 355 <- Inst307Fight 4
		{ 0, 0x107A1C, 355, 0, 0x174029, 5 },  // BoS302B 355 <- Inst307Fight 5
		{ 0, 0x107A1C, 355, 0, 0x174029, 6 },  // BoS302B 355 <- Inst307Fight 6
		{ 0, 0x107A1C, 355, 0, 0x174029, 7 },  // BoS302B 355 <- Inst307Fight 7
		{ 0, 0x107A1C, 355, 0, 0x174029, 8 },  // BoS302B 355 <- Inst307Fight 8
		{ 0, 0x108EC0, 1000, 0, 0x0229E9, 0 },  // FFGoodneighbor01 1000 <- MQ202 0
		{ 0, 0x108EC0, 1000, 0, 0x0229EA, 0 },  // FFGoodneighbor01 1000 <- MQ203 0
		{ 0, 0x108EC0, 1000, 0, 0x0229EE, 0 },  // FFGoodneighbor01 1000 <- MQ302 0
		{ 0, 0x108EC0, 1000, 0, 0x0229EE, 1 },  // FFGoodneighbor01 1000 <- MQ302 1
		{ 0, 0x108EC0, 1000, 0, 0x0229EE, 2 },  // FFGoodneighbor01 1000 <- MQ302 2
		{ 0, 0x108EC0, 1000, 0, 0x0229EE, 3 },  // FFGoodneighbor01 1000 <- MQ302 3
		{ 0, 0x108EC0, 1000, 0, 0x0B1752, 0 },  // FFGoodneighbor01 1000 <- MQ206 0
		{ 0, 0x108EC0, 1000, 0, 0x0DDFDB, 0 },  // FFGoodneighbor01 1000 <- Min301 0
		{ 0, 0x108EC0, 1000, 0, 0x0DDFDB, 1 },  // FFGoodneighbor01 1000 <- Min301 1
		{ 0, 0x108EC0, 1000, 0, 0x0DFB3C, 0 },  // FFGoodneighbor01 1000 <- MinDestBoS 0
		{ 0, 0x10C64A, 10, 0, 0x0229EE, 2 },  // MQ302Min 10 <- MQ302 2
		{ 0, 0x10C64A, 1900, 0, 0x0C9B0B, 50 },  // MQ302Min 1900 <- MQ00 50
		{ 0, 0x10C64A, 1900, 0, 0x0C9B0B, 60 },  // MQ302Min 1900 <- MQ00 60
		{ 0, 0x10C64B, 1, 0, 0x0229EE, 1 },  // MQ302BoS 1 <- MQ302 1
		{ 0, 0x10C64B, 1, 0, 0x0C9B0B, 50 },  // MQ302BoS 1 <- MQ00 50
		{ 0, 0x10C64B, 1, 0, 0x0C9B0B, 60 },  // MQ302BoS 1 <- MQ00 60
		{ 0, 0x10C64B, 900, 0, 0x0C9B0B, 50 },  // MQ302BoS 900 <- MQ00 50
		{ 0, 0x10C64B, 900, 0, 0x0C9B0B, 60 },  // MQ302BoS 900 <- MQ00 60
		{ 0, 0x10C64C, 100, 0, 0x0229EE, 3 },  // MQ302RR 100 <- MQ302 3
		{ 0, 0x10C64C, 100, 0, 0x10C64C, 10 },  // MQ302RR 100 <- MQ302RR 10
		{ 0, 0x10C64C, 900, 0, 0x0C9B0B, 50 },  // MQ302RR 900 <- MQ00 50
		{ 0, 0x10C64C, 900, 0, 0x0C9B0B, 60 },  // MQ302RR 900 <- MQ00 60
		{ 0, 0x10C64C, 9000, 0, 0x0229EE, 2 },  // MQ302RR 9000 <- MQ302 2
		{ 0, 0x10C64C, 9000, 0, 0x043275, 1 },  // MQ302RR 9000 <- RR303 1
		{ 0, 0x10C64C, 9000, 0, 0x06D646, 1 },  // MQ302RR 9000 <- DN084 1
		{ 0, 0x10C64C, 9000, 0, 0x06D646, 2 },  // MQ302RR 9000 <- DN084 2
		{ 0, 0x10C64C, 9000, 0, 0x06D646, 3 },  // MQ302RR 9000 <- DN084 3
		{ 0, 0x10C64C, 9000, 0, 0x06D646, 4 },  // MQ302RR 9000 <- DN084 4
		{ 0, 0x10C64C, 9000, 0, 0x06D646, 5 },  // MQ302RR 9000 <- DN084 5
		{ 0, 0x10C64C, 9000, 0, 0x06D646, 6 },  // MQ302RR 9000 <- DN084 6
		{ 0, 0x10C64C, 9000, 0, 0x06D646, 7 },  // MQ302RR 9000 <- DN084 7
		{ 0, 0x10C64C, 9000, 0, 0x06D646, 8 },  // MQ302RR 9000 <- DN084 8
		{ 0, 0x10C64C, 9000, 0, 0x06D646, 9 },  // MQ302RR 9000 <- DN084 9
		{ 0, 0x10C64C, 9000, 0, 0x0DDFDB, 0 },  // MQ302RR 9000 <- Min301 0
		{ 0, 0x10C64C, 9000, 0, 0x0DDFDB, 1 },  // MQ302RR 9000 <- Min301 1
		{ 0, 0x10C64C, 9000, 0, 0x0DFB3C, 0 },  // MQ302RR 9000 <- MinDestBoS 0
		{ 0, 0x10C64C, 9000, 0, 0x0FDC8C, 1 },  // MQ302RR 9000 <- BoS303 1
		{ 0, 0x10C64C, 9000, 0, 0x0FDC8C, 2 },  // MQ302RR 9000 <- BoS303 2
		{ 0, 0x10C64C, 9000, 0, 0x142FD3, 1 },  // MQ302RR 9000 <- RR304 1
		{ 0, 0x10C64C, 9000, 0, 0x142FD3, 20 },  // MQ302RR 9000 <- RR304 20
		{ 0, 0x10C64C, 9000, 0, 0x142FD3, 25 },  // MQ302RR 9000 <- RR304 25
		{ 0, 0x10C64C, 9000, 0, 0x142FD3, 30 },  // MQ302RR 9000 <- RR304 30
		{ 0, 0x10C64C, 9000, 0, 0x173ED9, 0 },  // MQ302RR 9000 <- BoS304 0
		{ 0, 0x10C64C, 9000, 0, 0x173ED9, 1 },  // MQ302RR 9000 <- BoS304 1
		{ 0, 0x10C64C, 9000, 0, 0x173ED9, 2 },  // MQ302RR 9000 <- BoS304 2
		{ 0, 0x10C64C, 9000, 0, 0x174029, 0 },  // MQ302RR 9000 <- Inst307Fight 0
		{ 0, 0x10C64C, 9000, 0, 0x174029, 1 },  // MQ302RR 9000 <- Inst307Fight 1
		{ 0, 0x10C64C, 9000, 0, 0x174029, 2 },  // MQ302RR 9000 <- Inst307Fight 2
		{ 0, 0x10C64C, 9000, 0, 0x174029, 3 },  // MQ302RR 9000 <- Inst307Fight 3
		{ 0, 0x10C64C, 9000, 0, 0x174029, 4 },  // MQ302RR 9000 <- Inst307Fight 4
		{ 0, 0x10C64C, 9000, 0, 0x174029, 5 },  // MQ302RR 9000 <- Inst307Fight 5
		{ 0, 0x10C64C, 9000, 0, 0x174029, 6 },  // MQ302RR 9000 <- Inst307Fight 6
		{ 0, 0x10C64C, 9000, 0, 0x174029, 7 },  // MQ302RR 9000 <- Inst307Fight 7
		{ 0, 0x10C64C, 9000, 0, 0x174029, 8 },  // MQ302RR 9000 <- Inst307Fight 8
		{ 0, 0x112D10, 10, 0, 0x043275, 1 },  // DN165 10 <- RR303 1
		{ 0, 0x112D10, 10, 0, 0x04402C, 0 },  // DN165 10 <- BoSM02 0
		{ 0, 0x112D10, 10, 0, 0x04402C, 1 },  // DN165 10 <- BoSM02 1
		{ 0, 0x112D10, 10, 0, 0x04402C, 2 },  // DN165 10 <- BoSM02 2
		{ 0, 0x112D10, 10, 0, 0x04402C, 3 },  // DN165 10 <- BoSM02 3
		{ 0, 0x112D10, 10, 0, 0x04402C, 4 },  // DN165 10 <- BoSM02 4
		{ 0, 0x112D10, 10, 0, 0x04402C, 5 },  // DN165 10 <- BoSM02 5
		{ 0, 0x112D10, 10, 0, 0x04402C, 6 },  // DN165 10 <- BoSM02 6
		{ 0, 0x112D10, 10, 0, 0x04402C, 7 },  // DN165 10 <- BoSM02 7
		{ 0, 0x112D10, 10, 0, 0x04402C, 8 },  // DN165 10 <- BoSM02 8
		{ 0, 0x112D10, 10, 0, 0x04402C, 9 },  // DN165 10 <- BoSM02 9
		{ 0, 0x112D10, 10, 0, 0x06D646, 2 },  // DN165 10 <- DN084 2
		{ 0, 0x112D10, 10, 0, 0x06D646, 4 },  // DN165 10 <- DN084 4
		{ 0, 0x112D10, 10, 0, 0x06D646, 6 },  // DN165 10 <- DN084 6
		{ 0, 0x112D10, 10, 0, 0x06D646, 8 },  // DN165 10 <- DN084 8
		{ 0, 0x112D10, 10, 0, 0x0ADCE5, 0 },  // DN165 10 <- BoSM04 0
		{ 0, 0x112D10, 10, 0, 0x0ADCE5, 1 },  // DN165 10 <- BoSM04 1
		{ 0, 0x112D10, 10, 0, 0x0ADCE5, 2 },  // DN165 10 <- BoSM04 2
		{ 0, 0x112D10, 10, 0, 0x0ADCE5, 3 },  // DN165 10 <- BoSM04 3
		{ 0, 0x112D10, 10, 0, 0x0ADCE5, 4 },  // DN165 10 <- BoSM04 4
		{ 0, 0x112D10, 10, 0, 0x142FD3, 1 },  // DN165 10 <- RR304 1
		{ 0, 0x112D10, 10, 0, 0x142FD3, 20 },  // DN165 10 <- RR304 20
		{ 0, 0x112D10, 10, 0, 0x142FD3, 25 },  // DN165 10 <- RR304 25
		{ 0, 0x112D10, 10, 0, 0x142FD3, 30 },  // DN165 10 <- RR304 30
		{ 0, 0x112D10, 10, 0, 0x174029, 0 },  // DN165 10 <- Inst307Fight 0
		{ 0, 0x112D10, 10, 0, 0x174029, 1 },  // DN165 10 <- Inst307Fight 1
		{ 0, 0x112D10, 10, 0, 0x174029, 2 },  // DN165 10 <- Inst307Fight 2
		{ 0, 0x112D10, 10, 0, 0x174029, 3 },  // DN165 10 <- Inst307Fight 3
		{ 0, 0x112D10, 10, 0, 0x174029, 4 },  // DN165 10 <- Inst307Fight 4
		{ 0, 0x112D10, 10, 0, 0x174029, 5 },  // DN165 10 <- Inst307Fight 5
		{ 0, 0x112D10, 10, 0, 0x174029, 6 },  // DN165 10 <- Inst307Fight 6
		{ 0, 0x112D10, 10, 0, 0x174029, 7 },  // DN165 10 <- Inst307Fight 7
		{ 0, 0x112D10, 10, 0, 0x174029, 8 },  // DN165 10 <- Inst307Fight 8
		{ 0, 0x112D10, 11, 0, 0x043275, 1 },  // DN165 11 <- RR303 1
		{ 0, 0x112D10, 11, 0, 0x06D646, 2 },  // DN165 11 <- DN084 2
		{ 0, 0x112D10, 11, 0, 0x06D646, 4 },  // DN165 11 <- DN084 4
		{ 0, 0x112D10, 11, 0, 0x06D646, 6 },  // DN165 11 <- DN084 6
		{ 0, 0x112D10, 11, 0, 0x06D646, 8 },  // DN165 11 <- DN084 8
		{ 0, 0x112D10, 11, 0, 0x142FD3, 1 },  // DN165 11 <- RR304 1
		{ 0, 0x112D10, 11, 0, 0x142FD3, 20 },  // DN165 11 <- RR304 20
		{ 0, 0x112D10, 11, 0, 0x142FD3, 25 },  // DN165 11 <- RR304 25
		{ 0, 0x112D10, 11, 0, 0x142FD3, 30 },  // DN165 11 <- RR304 30
		{ 0, 0x112D10, 11, 0, 0x174029, 0 },  // DN165 11 <- Inst307Fight 0
		{ 0, 0x112D10, 11, 0, 0x174029, 1 },  // DN165 11 <- Inst307Fight 1
		{ 0, 0x112D10, 11, 0, 0x174029, 2 },  // DN165 11 <- Inst307Fight 2
		{ 0, 0x112D10, 11, 0, 0x174029, 3 },  // DN165 11 <- Inst307Fight 3
		{ 0, 0x112D10, 11, 0, 0x174029, 4 },  // DN165 11 <- Inst307Fight 4
		{ 0, 0x112D10, 11, 0, 0x174029, 5 },  // DN165 11 <- Inst307Fight 5
		{ 0, 0x112D10, 11, 0, 0x174029, 6 },  // DN165 11 <- Inst307Fight 6
		{ 0, 0x112D10, 11, 0, 0x174029, 7 },  // DN165 11 <- Inst307Fight 7
		{ 0, 0x112D10, 11, 0, 0x174029, 8 },  // DN165 11 <- Inst307Fight 8
		{ 0, 0x112D10, 30, 0, 0x043275, 1 },  // DN165 30 <- RR303 1
		{ 0, 0x112D10, 30, 0, 0x04402C, 0 },  // DN165 30 <- BoSM02 0
		{ 0, 0x112D10, 30, 0, 0x04402C, 1 },  // DN165 30 <- BoSM02 1
		{ 0, 0x112D10, 30, 0, 0x04402C, 2 },  // DN165 30 <- BoSM02 2
		{ 0, 0x112D10, 30, 0, 0x04402C, 3 },  // DN165 30 <- BoSM02 3
		{ 0, 0x112D10, 30, 0, 0x04402C, 4 },  // DN165 30 <- BoSM02 4
		{ 0, 0x112D10, 30, 0, 0x04402C, 5 },  // DN165 30 <- BoSM02 5
		{ 0, 0x112D10, 30, 0, 0x04402C, 6 },  // DN165 30 <- BoSM02 6
		{ 0, 0x112D10, 30, 0, 0x04402C, 7 },  // DN165 30 <- BoSM02 7
		{ 0, 0x112D10, 30, 0, 0x04402C, 8 },  // DN165 30 <- BoSM02 8
		{ 0, 0x112D10, 30, 0, 0x04402C, 9 },  // DN165 30 <- BoSM02 9
		{ 0, 0x112D10, 30, 0, 0x06D646, 2 },  // DN165 30 <- DN084 2
		{ 0, 0x112D10, 30, 0, 0x06D646, 4 },  // DN165 30 <- DN084 4
		{ 0, 0x112D10, 30, 0, 0x06D646, 6 },  // DN165 30 <- DN084 6
		{ 0, 0x112D10, 30, 0, 0x06D646, 8 },  // DN165 30 <- DN084 8
		{ 0, 0x112D10, 30, 0, 0x0ADCE5, 0 },  // DN165 30 <- BoSM04 0
		{ 0, 0x112D10, 30, 0, 0x0ADCE5, 1 },  // DN165 30 <- BoSM04 1
		{ 0, 0x112D10, 30, 0, 0x0ADCE5, 2 },  // DN165 30 <- BoSM04 2
		{ 0, 0x112D10, 30, 0, 0x0ADCE5, 3 },  // DN165 30 <- BoSM04 3
		{ 0, 0x112D10, 30, 0, 0x0ADCE5, 4 },  // DN165 30 <- BoSM04 4
		{ 0, 0x112D10, 30, 0, 0x142FD3, 1 },  // DN165 30 <- RR304 1
		{ 0, 0x112D10, 30, 0, 0x142FD3, 20 },  // DN165 30 <- RR304 20
		{ 0, 0x112D10, 30, 0, 0x142FD3, 25 },  // DN165 30 <- RR304 25
		{ 0, 0x112D10, 30, 0, 0x142FD3, 30 },  // DN165 30 <- RR304 30
		{ 0, 0x112D10, 30, 0, 0x174029, 0 },  // DN165 30 <- Inst307Fight 0
		{ 0, 0x112D10, 30, 0, 0x174029, 1 },  // DN165 30 <- Inst307Fight 1
		{ 0, 0x112D10, 30, 0, 0x174029, 2 },  // DN165 30 <- Inst307Fight 2
		{ 0, 0x112D10, 30, 0, 0x174029, 3 },  // DN165 30 <- Inst307Fight 3
		{ 0, 0x112D10, 30, 0, 0x174029, 4 },  // DN165 30 <- Inst307Fight 4
		{ 0, 0x112D10, 30, 0, 0x174029, 5 },  // DN165 30 <- Inst307Fight 5
		{ 0, 0x112D10, 30, 0, 0x174029, 6 },  // DN165 30 <- Inst307Fight 6
		{ 0, 0x112D10, 30, 0, 0x174029, 7 },  // DN165 30 <- Inst307Fight 7
		{ 0, 0x112D10, 30, 0, 0x174029, 8 },  // DN165 30 <- Inst307Fight 8
		{ 0, 0x128CFB, 255, 0, 0x0B9F9D, 0 },  // BoS202LinkMQ 255 <- BoS302 0
		{ 0, 0x128CFB, 255, 0, 0x0B9F9D, 1 },  // BoS202LinkMQ 255 <- BoS302 1
		{ 0, 0x128CFB, 255, 0, 0x0B9F9D, 2 },  // BoS202LinkMQ 255 <- BoS302 2
		{ 0, 0x128CFB, 255, 0, 0x0FDC8C, 0 },  // BoS202LinkMQ 255 <- BoS303 0
		{ 0, 0x128CFB, 255, 0, 0x0FDC8C, 1 },  // BoS202LinkMQ 255 <- BoS303 1
		{ 0, 0x128CFB, 255, 0, 0x0FDC8C, 2 },  // BoS202LinkMQ 255 <- BoS303 2
		{ 0, 0x128CFB, 255, 0, 0x0FDC8C, 3 },  // BoS202LinkMQ 255 <- BoS303 3
		{ 0, 0x128CFB, 255, 0, 0x107A1C, 0 },  // BoS202LinkMQ 255 <- BoS302B 0
		{ 0, 0x128CFB, 255, 0, 0x173ED9, 0 },  // BoS202LinkMQ 255 <- BoS304 0
		{ 0, 0x128CFB, 255, 0, 0x173ED9, 1 },  // BoS202LinkMQ 255 <- BoS304 1
		{ 0, 0x128CFB, 255, 0, 0x173ED9, 2 },  // BoS202LinkMQ 255 <- BoS304 2
		{ 0, 0x128CFB, 355, 0, 0x0229EE, 2 },  // BoS202LinkMQ 355 <- MQ302 2
		{ 0, 0x134297, 1, 0, 0x0229E7, 0 },  // MQ106Investigations 1 <- MQ106 0
		{ 0, 0x134297, 1, 1, 0x001B3E, 10 },  // MQ106Investigations 1 <- DLC03MQ00 10
		{ 0, 0x136329, 5, 0, 0x0229EE, 2 },  // Min207 5 <- MQ302 2
		{ 0, 0x136329, 5, 0, 0x043275, 1 },  // Min207 5 <- RR303 1
		{ 0, 0x136329, 5, 0, 0x06D646, 2 },  // Min207 5 <- DN084 2
		{ 0, 0x136329, 5, 0, 0x06D646, 4 },  // Min207 5 <- DN084 4
		{ 0, 0x136329, 5, 0, 0x06D646, 6 },  // Min207 5 <- DN084 6
		{ 0, 0x136329, 5, 0, 0x06D646, 8 },  // Min207 5 <- DN084 8
		{ 0, 0x136329, 5, 0, 0x0DDFDB, 0 },  // Min207 5 <- Min301 0
		{ 0, 0x136329, 5, 0, 0x0DDFDB, 1 },  // Min207 5 <- Min301 1
		{ 0, 0x136329, 5, 0, 0x0DFB3C, 0 },  // Min207 5 <- MinDestBoS 0
		{ 0, 0x136329, 5, 0, 0x142FD3, 1 },  // Min207 5 <- RR304 1
		{ 0, 0x136329, 5, 0, 0x142FD3, 20 },  // Min207 5 <- RR304 20
		{ 0, 0x136329, 5, 0, 0x142FD3, 25 },  // Min207 5 <- RR304 25
		{ 0, 0x136329, 5, 0, 0x142FD3, 30 },  // Min207 5 <- RR304 30
		{ 0, 0x136329, 5, 0, 0x173ED9, 0 },  // Min207 5 <- BoS304 0
		{ 0, 0x136329, 5, 0, 0x173ED9, 1 },  // Min207 5 <- BoS304 1
		{ 0, 0x136329, 5, 0, 0x173ED9, 2 },  // Min207 5 <- BoS304 2
		{ 0, 0x136329, 5, 0, 0x174029, 0 },  // Min207 5 <- Inst307Fight 0
		{ 0, 0x136329, 5, 0, 0x174029, 1 },  // Min207 5 <- Inst307Fight 1
		{ 0, 0x136329, 5, 0, 0x174029, 2 },  // Min207 5 <- Inst307Fight 2
		{ 0, 0x136329, 5, 0, 0x174029, 3 },  // Min207 5 <- Inst307Fight 3
		{ 0, 0x136329, 5, 0, 0x174029, 4 },  // Min207 5 <- Inst307Fight 4
		{ 0, 0x136329, 5, 0, 0x174029, 5 },  // Min207 5 <- Inst307Fight 5
		{ 0, 0x136329, 5, 0, 0x174029, 6 },  // Min207 5 <- Inst307Fight 6
		{ 0, 0x136329, 5, 0, 0x174029, 7 },  // Min207 5 <- Inst307Fight 7
		{ 0, 0x136329, 5, 0, 0x174029, 8 },  // Min207 5 <- Inst307Fight 8
		{ 0, 0x136329, 10, 0, 0x0229EE, 2 },  // Min207 10 <- MQ302 2
		{ 0, 0x136329, 10, 0, 0x0DDFDB, 0 },  // Min207 10 <- Min301 0
		{ 0, 0x136329, 10, 0, 0x0DDFDB, 1 },  // Min207 10 <- Min301 1
		{ 0, 0x136329, 10, 0, 0x0DFB3C, 0 },  // Min207 10 <- MinDestBoS 0
		{ 0, 0x136329, 10, 0, 0x185E58, 1 },  // Min207 10 <- RRAct3Pickup 1
		{ 0, 0x136329, 20, 0, 0x0229EE, 2 },  // Min207 20 <- MQ302 2
		{ 0, 0x136329, 20, 0, 0x043275, 1 },  // Min207 20 <- RR303 1
		{ 0, 0x136329, 20, 0, 0x06D646, 2 },  // Min207 20 <- DN084 2
		{ 0, 0x136329, 20, 0, 0x06D646, 4 },  // Min207 20 <- DN084 4
		{ 0, 0x136329, 20, 0, 0x06D646, 6 },  // Min207 20 <- DN084 6
		{ 0, 0x136329, 20, 0, 0x06D646, 8 },  // Min207 20 <- DN084 8
		{ 0, 0x136329, 20, 0, 0x0DDFDB, 0 },  // Min207 20 <- Min301 0
		{ 0, 0x136329, 20, 0, 0x0DDFDB, 1 },  // Min207 20 <- Min301 1
		{ 0, 0x136329, 20, 0, 0x0DFB3C, 0 },  // Min207 20 <- MinDestBoS 0
		{ 0, 0x136329, 20, 0, 0x142FD3, 1 },  // Min207 20 <- RR304 1
		{ 0, 0x136329, 20, 0, 0x142FD3, 20 },  // Min207 20 <- RR304 20
		{ 0, 0x136329, 20, 0, 0x142FD3, 25 },  // Min207 20 <- RR304 25
		{ 0, 0x136329, 20, 0, 0x142FD3, 30 },  // Min207 20 <- RR304 30
		{ 0, 0x136329, 20, 0, 0x173ED9, 0 },  // Min207 20 <- BoS304 0
		{ 0, 0x136329, 20, 0, 0x173ED9, 1 },  // Min207 20 <- BoS304 1
		{ 0, 0x136329, 20, 0, 0x173ED9, 2 },  // Min207 20 <- BoS304 2
		{ 0, 0x136329, 20, 0, 0x174029, 0 },  // Min207 20 <- Inst307Fight 0
		{ 0, 0x136329, 20, 0, 0x174029, 1 },  // Min207 20 <- Inst307Fight 1
		{ 0, 0x136329, 20, 0, 0x174029, 2 },  // Min207 20 <- Inst307Fight 2
		{ 0, 0x136329, 20, 0, 0x174029, 3 },  // Min207 20 <- Inst307Fight 3
		{ 0, 0x136329, 20, 0, 0x174029, 4 },  // Min207 20 <- Inst307Fight 4
		{ 0, 0x136329, 20, 0, 0x174029, 5 },  // Min207 20 <- Inst307Fight 5
		{ 0, 0x136329, 20, 0, 0x174029, 6 },  // Min207 20 <- Inst307Fight 6
		{ 0, 0x136329, 20, 0, 0x174029, 7 },  // Min207 20 <- Inst307Fight 7
		{ 0, 0x136329, 20, 0, 0x174029, 8 },  // Min207 20 <- Inst307Fight 8
		{ 0, 0x136329, 100, 0, 0x0229EE, 2 },  // Min207 100 <- MQ302 2
		{ 0, 0x136329, 100, 0, 0x043275, 1 },  // Min207 100 <- RR303 1
		{ 0, 0x136329, 100, 0, 0x06D646, 2 },  // Min207 100 <- DN084 2
		{ 0, 0x136329, 100, 0, 0x06D646, 4 },  // Min207 100 <- DN084 4
		{ 0, 0x136329, 100, 0, 0x06D646, 6 },  // Min207 100 <- DN084 6
		{ 0, 0x136329, 100, 0, 0x06D646, 8 },  // Min207 100 <- DN084 8
		{ 0, 0x136329, 100, 0, 0x0DDFDB, 0 },  // Min207 100 <- Min301 0
		{ 0, 0x136329, 100, 0, 0x0DDFDB, 1 },  // Min207 100 <- Min301 1
		{ 0, 0x136329, 100, 0, 0x0DFB3C, 0 },  // Min207 100 <- MinDestBoS 0
		{ 0, 0x136329, 100, 0, 0x142FD3, 1 },  // Min207 100 <- RR304 1
		{ 0, 0x136329, 100, 0, 0x142FD3, 20 },  // Min207 100 <- RR304 20
		{ 0, 0x136329, 100, 0, 0x142FD3, 25 },  // Min207 100 <- RR304 25
		{ 0, 0x136329, 100, 0, 0x142FD3, 30 },  // Min207 100 <- RR304 30
		{ 0, 0x136329, 100, 0, 0x173ED9, 0 },  // Min207 100 <- BoS304 0
		{ 0, 0x136329, 100, 0, 0x173ED9, 1 },  // Min207 100 <- BoS304 1
		{ 0, 0x136329, 100, 0, 0x173ED9, 2 },  // Min207 100 <- BoS304 2
		{ 0, 0x136329, 100, 0, 0x174029, 0 },  // Min207 100 <- Inst307Fight 0
		{ 0, 0x136329, 100, 0, 0x174029, 1 },  // Min207 100 <- Inst307Fight 1
		{ 0, 0x136329, 100, 0, 0x174029, 2 },  // Min207 100 <- Inst307Fight 2
		{ 0, 0x136329, 100, 0, 0x174029, 3 },  // Min207 100 <- Inst307Fight 3
		{ 0, 0x136329, 100, 0, 0x174029, 4 },  // Min207 100 <- Inst307Fight 4
		{ 0, 0x136329, 100, 0, 0x174029, 5 },  // Min207 100 <- Inst307Fight 5
		{ 0, 0x136329, 100, 0, 0x174029, 6 },  // Min207 100 <- Inst307Fight 6
		{ 0, 0x136329, 100, 0, 0x174029, 7 },  // Min207 100 <- Inst307Fight 7
		{ 0, 0x136329, 100, 0, 0x174029, 8 },  // Min207 100 <- Inst307Fight 8
		{ 0, 0x136329, 200, 0, 0x0DDFDB, 1 },  // Min207 200 <- Min301 1
		{ 0, 0x136329, 200, 0, 0x0DFB3C, 0 },  // Min207 200 <- MinDestBoS 0
		{ 0, 0x13C640, 10, 0, 0x185E58, 2 },  // BoS204 10 <- RRAct3Pickup 2
		{ 0, 0x13C640, 255, 0, 0x0B9F9D, 0 },  // BoS204 255 <- BoS302 0
		{ 0, 0x13C640, 255, 0, 0x0B9F9D, 1 },  // BoS204 255 <- BoS302 1
		{ 0, 0x13C640, 255, 0, 0x0B9F9D, 2 },  // BoS204 255 <- BoS302 2
		{ 0, 0x13C640, 255, 0, 0x0FDC8C, 0 },  // BoS204 255 <- BoS303 0
		{ 0, 0x13C640, 255, 0, 0x0FDC8C, 1 },  // BoS204 255 <- BoS303 1
		{ 0, 0x13C640, 255, 0, 0x0FDC8C, 2 },  // BoS204 255 <- BoS303 2
		{ 0, 0x13C640, 255, 0, 0x0FDC8C, 3 },  // BoS204 255 <- BoS303 3
		{ 0, 0x13C640, 255, 0, 0x107A1C, 0 },  // BoS204 255 <- BoS302B 0
		{ 0, 0x13C640, 255, 0, 0x173ED9, 0 },  // BoS204 255 <- BoS304 0
		{ 0, 0x13C640, 255, 0, 0x173ED9, 1 },  // BoS204 255 <- BoS304 1
		{ 0, 0x13C640, 255, 0, 0x173ED9, 2 },  // BoS204 255 <- BoS304 2
		{ 0, 0x13C640, 355, 0, 0x0229EE, 2 },  // BoS204 355 <- MQ302 2
		{ 0, 0x13C640, 355, 0, 0x043275, 1 },  // BoS204 355 <- RR303 1
		{ 0, 0x13C640, 355, 0, 0x06D646, 2 },  // BoS204 355 <- DN084 2
		{ 0, 0x13C640, 355, 0, 0x06D646, 4 },  // BoS204 355 <- DN084 4
		{ 0, 0x13C640, 355, 0, 0x06D646, 6 },  // BoS204 355 <- DN084 6
		{ 0, 0x13C640, 355, 0, 0x06D646, 8 },  // BoS204 355 <- DN084 8
		{ 0, 0x13C640, 355, 0, 0x142FD3, 1 },  // BoS204 355 <- RR304 1
		{ 0, 0x13C640, 355, 0, 0x142FD3, 20 },  // BoS204 355 <- RR304 20
		{ 0, 0x13C640, 355, 0, 0x142FD3, 25 },  // BoS204 355 <- RR304 25
		{ 0, 0x13C640, 355, 0, 0x142FD3, 30 },  // BoS204 355 <- RR304 30
		{ 0, 0x13C640, 355, 0, 0x174029, 0 },  // BoS204 355 <- Inst307Fight 0
		{ 0, 0x13C640, 355, 0, 0x174029, 1 },  // BoS204 355 <- Inst307Fight 1
		{ 0, 0x13C640, 355, 0, 0x174029, 2 },  // BoS204 355 <- Inst307Fight 2
		{ 0, 0x13C640, 355, 0, 0x174029, 3 },  // BoS204 355 <- Inst307Fight 3
		{ 0, 0x13C640, 355, 0, 0x174029, 4 },  // BoS204 355 <- Inst307Fight 4
		{ 0, 0x13C640, 355, 0, 0x174029, 5 },  // BoS204 355 <- Inst307Fight 5
		{ 0, 0x13C640, 355, 0, 0x174029, 6 },  // BoS204 355 <- Inst307Fight 6
		{ 0, 0x13C640, 355, 0, 0x174029, 7 },  // BoS204 355 <- Inst307Fight 7
		{ 0, 0x13C640, 355, 0, 0x174029, 8 },  // BoS204 355 <- Inst307Fight 8
		{ 0, 0x142EDC, 10, 0, 0x043275, 1 },  // BoSM00 10 <- RR303 1
		{ 0, 0x142EDC, 10, 0, 0x04402C, 0 },  // BoSM00 10 <- BoSM02 0
		{ 0, 0x142EDC, 10, 0, 0x04402C, 1 },  // BoSM00 10 <- BoSM02 1
		{ 0, 0x142EDC, 10, 0, 0x04402C, 2 },  // BoSM00 10 <- BoSM02 2
		{ 0, 0x142EDC, 10, 0, 0x04402C, 3 },  // BoSM00 10 <- BoSM02 3
		{ 0, 0x142EDC, 10, 0, 0x04402C, 4 },  // BoSM00 10 <- BoSM02 4
		{ 0, 0x142EDC, 10, 0, 0x04402C, 5 },  // BoSM00 10 <- BoSM02 5
		{ 0, 0x142EDC, 10, 0, 0x04402C, 6 },  // BoSM00 10 <- BoSM02 6
		{ 0, 0x142EDC, 10, 0, 0x04402C, 7 },  // BoSM00 10 <- BoSM02 7
		{ 0, 0x142EDC, 10, 0, 0x04402C, 8 },  // BoSM00 10 <- BoSM02 8
		{ 0, 0x142EDC, 10, 0, 0x04402C, 9 },  // BoSM00 10 <- BoSM02 9
		{ 0, 0x142EDC, 10, 0, 0x06D646, 2 },  // BoSM00 10 <- DN084 2
		{ 0, 0x142EDC, 10, 0, 0x06D646, 4 },  // BoSM00 10 <- DN084 4
		{ 0, 0x142EDC, 10, 0, 0x06D646, 6 },  // BoSM00 10 <- DN084 6
		{ 0, 0x142EDC, 10, 0, 0x06D646, 8 },  // BoSM00 10 <- DN084 8
		{ 0, 0x142EDC, 10, 0, 0x0ADCE5, 0 },  // BoSM00 10 <- BoSM04 0
		{ 0, 0x142EDC, 10, 0, 0x0ADCE5, 1 },  // BoSM00 10 <- BoSM04 1
		{ 0, 0x142EDC, 10, 0, 0x0ADCE5, 2 },  // BoSM00 10 <- BoSM04 2
		{ 0, 0x142EDC, 10, 0, 0x0ADCE5, 3 },  // BoSM00 10 <- BoSM04 3
		{ 0, 0x142EDC, 10, 0, 0x0ADCE5, 4 },  // BoSM00 10 <- BoSM04 4
		{ 0, 0x142EDC, 10, 0, 0x0B1D79, 1 },  // BoSM00 10 <- BoSM01 1
		{ 0, 0x142EDC, 10, 0, 0x0B9F9D, 0 },  // BoSM00 10 <- BoS302 0
		{ 0, 0x142EDC, 10, 0, 0x0B9F9D, 1 },  // BoSM00 10 <- BoS302 1
		{ 0, 0x142EDC, 10, 0, 0x0B9F9D, 2 },  // BoSM00 10 <- BoS302 2
		{ 0, 0x142EDC, 10, 0, 0x0FDC8C, 0 },  // BoSM00 10 <- BoS303 0
		{ 0, 0x142EDC, 10, 0, 0x0FDC8C, 1 },  // BoSM00 10 <- BoS303 1
		{ 0, 0x142EDC, 10, 0, 0x0FDC8C, 2 },  // BoSM00 10 <- BoS303 2
		{ 0, 0x142EDC, 10, 0, 0x0FDC8C, 3 },  // BoSM00 10 <- BoS303 3
		{ 0, 0x142EDC, 10, 0, 0x107A1C, 0 },  // BoSM00 10 <- BoS302B 0
		{ 0, 0x142EDC, 10, 0, 0x142EDC, 0 },  // BoSM00 10 <- BoSM00 0
		{ 0, 0x142EDC, 10, 0, 0x142FD3, 1 },  // BoSM00 10 <- RR304 1
		{ 0, 0x142EDC, 10, 0, 0x142FD3, 20 },  // BoSM00 10 <- RR304 20
		{ 0, 0x142EDC, 10, 0, 0x142FD3, 25 },  // BoSM00 10 <- RR304 25
		{ 0, 0x142EDC, 10, 0, 0x142FD3, 30 },  // BoSM00 10 <- RR304 30
		{ 0, 0x142EDC, 10, 0, 0x173ED9, 0 },  // BoSM00 10 <- BoS304 0
		{ 0, 0x142EDC, 10, 0, 0x173ED9, 1 },  // BoSM00 10 <- BoS304 1
		{ 0, 0x142EDC, 10, 0, 0x173ED9, 2 },  // BoSM00 10 <- BoS304 2
		{ 0, 0x142EDC, 10, 0, 0x174029, 0 },  // BoSM00 10 <- Inst307Fight 0
		{ 0, 0x142EDC, 10, 0, 0x174029, 1 },  // BoSM00 10 <- Inst307Fight 1
		{ 0, 0x142EDC, 10, 0, 0x174029, 2 },  // BoSM00 10 <- Inst307Fight 2
		{ 0, 0x142EDC, 10, 0, 0x174029, 3 },  // BoSM00 10 <- Inst307Fight 3
		{ 0, 0x142EDC, 10, 0, 0x174029, 4 },  // BoSM00 10 <- Inst307Fight 4
		{ 0, 0x142EDC, 10, 0, 0x174029, 5 },  // BoSM00 10 <- Inst307Fight 5
		{ 0, 0x142EDC, 10, 0, 0x174029, 6 },  // BoSM00 10 <- Inst307Fight 6
		{ 0, 0x142EDC, 10, 0, 0x174029, 7 },  // BoSM00 10 <- Inst307Fight 7
		{ 0, 0x142EDC, 10, 0, 0x174029, 8 },  // BoSM00 10 <- Inst307Fight 8
		{ 0, 0x142EDC, 11, 0, 0x043275, 1 },  // BoSM00 11 <- RR303 1
		{ 0, 0x142EDC, 11, 0, 0x06D646, 2 },  // BoSM00 11 <- DN084 2
		{ 0, 0x142EDC, 11, 0, 0x06D646, 4 },  // BoSM00 11 <- DN084 4
		{ 0, 0x142EDC, 11, 0, 0x06D646, 6 },  // BoSM00 11 <- DN084 6
		{ 0, 0x142EDC, 11, 0, 0x06D646, 8 },  // BoSM00 11 <- DN084 8
		{ 0, 0x142EDC, 11, 0, 0x142FD3, 1 },  // BoSM00 11 <- RR304 1
		{ 0, 0x142EDC, 11, 0, 0x142FD3, 20 },  // BoSM00 11 <- RR304 20
		{ 0, 0x142EDC, 11, 0, 0x142FD3, 25 },  // BoSM00 11 <- RR304 25
		{ 0, 0x142EDC, 11, 0, 0x142FD3, 30 },  // BoSM00 11 <- RR304 30
		{ 0, 0x142EDC, 11, 0, 0x174029, 0 },  // BoSM00 11 <- Inst307Fight 0
		{ 0, 0x142EDC, 11, 0, 0x174029, 1 },  // BoSM00 11 <- Inst307Fight 1
		{ 0, 0x142EDC, 11, 0, 0x174029, 2 },  // BoSM00 11 <- Inst307Fight 2
		{ 0, 0x142EDC, 11, 0, 0x174029, 3 },  // BoSM00 11 <- Inst307Fight 3
		{ 0, 0x142EDC, 11, 0, 0x174029, 4 },  // BoSM00 11 <- Inst307Fight 4
		{ 0, 0x142EDC, 11, 0, 0x174029, 5 },  // BoSM00 11 <- Inst307Fight 5
		{ 0, 0x142EDC, 11, 0, 0x174029, 6 },  // BoSM00 11 <- Inst307Fight 6
		{ 0, 0x142EDC, 11, 0, 0x174029, 7 },  // BoSM00 11 <- Inst307Fight 7
		{ 0, 0x142EDC, 11, 0, 0x174029, 8 },  // BoSM00 11 <- Inst307Fight 8
		{ 0, 0x142EDC, 20, 0, 0x0ADCE5, 0 },  // BoSM00 20 <- BoSM04 0
		{ 0, 0x142EDC, 20, 0, 0x0ADCE5, 1 },  // BoSM00 20 <- BoSM04 1
		{ 0, 0x142EDC, 20, 0, 0x0ADCE5, 2 },  // BoSM00 20 <- BoSM04 2
		{ 0, 0x142EDC, 20, 0, 0x0ADCE5, 3 },  // BoSM00 20 <- BoSM04 3
		{ 0, 0x142EDC, 20, 0, 0x0ADCE5, 4 },  // BoSM00 20 <- BoSM04 4
		{ 0, 0x142EDC, 255, 0, 0x043275, 1 },  // BoSM00 255 <- RR303 1
		{ 0, 0x142EDC, 255, 0, 0x06D646, 2 },  // BoSM00 255 <- DN084 2
		{ 0, 0x142EDC, 255, 0, 0x06D646, 4 },  // BoSM00 255 <- DN084 4
		{ 0, 0x142EDC, 255, 0, 0x06D646, 6 },  // BoSM00 255 <- DN084 6
		{ 0, 0x142EDC, 255, 0, 0x06D646, 8 },  // BoSM00 255 <- DN084 8
		{ 0, 0x142EDC, 255, 0, 0x142FD3, 1 },  // BoSM00 255 <- RR304 1
		{ 0, 0x142EDC, 255, 0, 0x142FD3, 20 },  // BoSM00 255 <- RR304 20
		{ 0, 0x142EDC, 255, 0, 0x142FD3, 25 },  // BoSM00 255 <- RR304 25
		{ 0, 0x142EDC, 255, 0, 0x142FD3, 30 },  // BoSM00 255 <- RR304 30
		{ 0, 0x142EDC, 255, 0, 0x174029, 0 },  // BoSM00 255 <- Inst307Fight 0
		{ 0, 0x142EDC, 255, 0, 0x174029, 1 },  // BoSM00 255 <- Inst307Fight 1
		{ 0, 0x142EDC, 255, 0, 0x174029, 2 },  // BoSM00 255 <- Inst307Fight 2
		{ 0, 0x142EDC, 255, 0, 0x174029, 3 },  // BoSM00 255 <- Inst307Fight 3
		{ 0, 0x142EDC, 255, 0, 0x174029, 4 },  // BoSM00 255 <- Inst307Fight 4
		{ 0, 0x142EDC, 255, 0, 0x174029, 5 },  // BoSM00 255 <- Inst307Fight 5
		{ 0, 0x142EDC, 255, 0, 0x174029, 6 },  // BoSM00 255 <- Inst307Fight 6
		{ 0, 0x142EDC, 255, 0, 0x174029, 7 },  // BoSM00 255 <- Inst307Fight 7
		{ 0, 0x142EDC, 255, 0, 0x174029, 8 },  // BoSM00 255 <- Inst307Fight 8
		{ 0, 0x142FD3, 0, 0, 0x043275, 1 },  // RR304 0 <- RR303 1
		{ 0, 0x142FD3, 0, 0, 0x043275, 2 },  // RR304 0 <- RR303 2
		{ 0, 0x142FD3, 0, 0, 0x0DFB3C, 0 },  // RR304 0 <- MinDestBoS 0
		{ 0, 0x142FD3, 0, 0, 0x142FD3, 1 },  // RR304 0 <- RR304 1
		{ 0, 0x142FD3, 0, 0, 0x142FD3, 2 },  // RR304 0 <- RR304 2
		{ 0, 0x142FD3, 0, 0, 0x142FD3, 20 },  // RR304 0 <- RR304 20
		{ 0, 0x142FD3, 0, 0, 0x142FD3, 25 },  // RR304 0 <- RR304 25
		{ 0, 0x142FD3, 0, 0, 0x142FD3, 26 },  // RR304 0 <- RR304 26
		{ 0, 0x142FD3, 0, 0, 0x142FD3, 27 },  // RR304 0 <- RR304 27
		{ 0, 0x142FD3, 0, 0, 0x142FD3, 30 },  // RR304 0 <- RR304 30
		{ 0, 0x142FD3, 100, 0, 0x043275, 1 },  // RR304 100 <- RR303 1
		{ 0, 0x142FD3, 100, 0, 0x142FD3, 1 },  // RR304 100 <- RR304 1
		{ 0, 0x142FD3, 100, 0, 0x142FD3, 20 },  // RR304 100 <- RR304 20
		{ 0, 0x142FD3, 100, 0, 0x142FD3, 25 },  // RR304 100 <- RR304 25
		{ 0, 0x142FD3, 100, 0, 0x142FD3, 30 },  // RR304 100 <- RR304 30
		{ 0, 0x142FD3, 200, 0, 0x142FD3, 20 },  // RR304 200 <- RR304 20
		{ 0, 0x142FD3, 200, 0, 0x142FD3, 25 },  // RR304 200 <- RR304 25
		{ 0, 0x142FD3, 300, 0, 0x142FD3, 20 },  // RR304 300 <- RR304 20
		{ 0, 0x142FD3, 300, 0, 0x142FD3, 25 },  // RR304 300 <- RR304 25
		{ 0, 0x142FD3, 400, 0, 0x142FD3, 20 },  // RR304 400 <- RR304 20
		{ 0, 0x142FD3, 400, 0, 0x142FD3, 25 },  // RR304 400 <- RR304 25
		{ 0, 0x142FD3, 500, 0, 0x142FD3, 20 },  // RR304 500 <- RR304 20
		{ 0, 0x142FD3, 500, 0, 0x142FD3, 25 },  // RR304 500 <- RR304 25
		{ 0, 0x142FD3, 600, 0, 0x142FD3, 20 },  // RR304 600 <- RR304 20
		{ 0, 0x142FD3, 600, 0, 0x142FD3, 25 },  // RR304 600 <- RR304 25
		{ 0, 0x142FD3, 700, 0, 0x142FD3, 20 },  // RR304 700 <- RR304 20
		{ 0, 0x142FD3, 700, 0, 0x142FD3, 25 },  // RR304 700 <- RR304 25
		{ 0, 0x142FD3, 800, 0, 0x142FD3, 20 },  // RR304 800 <- RR304 20
		{ 0, 0x142FD3, 800, 0, 0x142FD3, 25 },  // RR304 800 <- RR304 25
		{ 0, 0x142FD3, 800, 0, 0x142FD3, 30 },  // RR304 800 <- RR304 30
		{ 0, 0x142FD3, 900, 0, 0x142FD3, 25 },  // RR304 900 <- RR304 25
		{ 0, 0x142FD3, 1200, 0, 0x142FD3, 30 },  // RR304 1200 <- RR304 30
		{ 0, 0x142FD3, 1400, 0, 0x043275, 2 },  // RR304 1400 <- RR303 2
		{ 0, 0x142FD3, 1600, 0, 0x0DFB3C, 0 },  // RR304 1600 <- MinDestBoS 0
		{ 0, 0x145528, 10, 0, 0x0229EE, 2 },  // BoSM01DanseOverrides 10 <- MQ302 2
		{ 0, 0x145528, 10, 0, 0x043275, 1 },  // BoSM01DanseOverrides 10 <- RR303 1
		{ 0, 0x145528, 10, 0, 0x04402C, 0 },  // BoSM01DanseOverrides 10 <- BoSM02 0
		{ 0, 0x145528, 10, 0, 0x04402C, 1 },  // BoSM01DanseOverrides 10 <- BoSM02 1
		{ 0, 0x145528, 10, 0, 0x04402C, 2 },  // BoSM01DanseOverrides 10 <- BoSM02 2
		{ 0, 0x145528, 10, 0, 0x04402C, 3 },  // BoSM01DanseOverrides 10 <- BoSM02 3
		{ 0, 0x145528, 10, 0, 0x04402C, 4 },  // BoSM01DanseOverrides 10 <- BoSM02 4
		{ 0, 0x145528, 10, 0, 0x04402C, 5 },  // BoSM01DanseOverrides 10 <- BoSM02 5
		{ 0, 0x145528, 10, 0, 0x04402C, 6 },  // BoSM01DanseOverrides 10 <- BoSM02 6
		{ 0, 0x145528, 10, 0, 0x04402C, 7 },  // BoSM01DanseOverrides 10 <- BoSM02 7
		{ 0, 0x145528, 10, 0, 0x04402C, 8 },  // BoSM01DanseOverrides 10 <- BoSM02 8
		{ 0, 0x145528, 10, 0, 0x04402C, 9 },  // BoSM01DanseOverrides 10 <- BoSM02 9
		{ 0, 0x145528, 10, 0, 0x06D646, 2 },  // BoSM01DanseOverrides 10 <- DN084 2
		{ 0, 0x145528, 10, 0, 0x06D646, 4 },  // BoSM01DanseOverrides 10 <- DN084 4
		{ 0, 0x145528, 10, 0, 0x06D646, 6 },  // BoSM01DanseOverrides 10 <- DN084 6
		{ 0, 0x145528, 10, 0, 0x06D646, 8 },  // BoSM01DanseOverrides 10 <- DN084 8
		{ 0, 0x145528, 10, 0, 0x0ADCE5, 0 },  // BoSM01DanseOverrides 10 <- BoSM04 0
		{ 0, 0x145528, 10, 0, 0x0ADCE5, 1 },  // BoSM01DanseOverrides 10 <- BoSM04 1
		{ 0, 0x145528, 10, 0, 0x0ADCE5, 2 },  // BoSM01DanseOverrides 10 <- BoSM04 2
		{ 0, 0x145528, 10, 0, 0x0ADCE5, 3 },  // BoSM01DanseOverrides 10 <- BoSM04 3
		{ 0, 0x145528, 10, 0, 0x0ADCE5, 4 },  // BoSM01DanseOverrides 10 <- BoSM04 4
		{ 0, 0x145528, 10, 0, 0x0B1D79, 0 },  // BoSM01DanseOverrides 10 <- BoSM01 0
		{ 0, 0x145528, 10, 0, 0x0B1D79, 1 },  // BoSM01DanseOverrides 10 <- BoSM01 1
		{ 0, 0x145528, 10, 0, 0x0B1D79, 2 },  // BoSM01DanseOverrides 10 <- BoSM01 2
		{ 0, 0x145528, 10, 0, 0x0B1D79, 3 },  // BoSM01DanseOverrides 10 <- BoSM01 3
		{ 0, 0x145528, 10, 0, 0x0B1D79, 4 },  // BoSM01DanseOverrides 10 <- BoSM01 4
		{ 0, 0x145528, 10, 0, 0x0B1D79, 5 },  // BoSM01DanseOverrides 10 <- BoSM01 5
		{ 0, 0x145528, 10, 0, 0x0B1D79, 6 },  // BoSM01DanseOverrides 10 <- BoSM01 6
		{ 0, 0x145528, 10, 0, 0x0B1D79, 7 },  // BoSM01DanseOverrides 10 <- BoSM01 7
		{ 0, 0x145528, 10, 0, 0x0B1D79, 8 },  // BoSM01DanseOverrides 10 <- BoSM01 8
		{ 0, 0x145528, 10, 0, 0x0B1D79, 9 },  // BoSM01DanseOverrides 10 <- BoSM01 9
		{ 0, 0x145528, 10, 0, 0x0B9F9D, 0 },  // BoSM01DanseOverrides 10 <- BoS302 0
		{ 0, 0x145528, 10, 0, 0x0B9F9D, 1 },  // BoSM01DanseOverrides 10 <- BoS302 1
		{ 0, 0x145528, 10, 0, 0x0B9F9D, 2 },  // BoSM01DanseOverrides 10 <- BoS302 2
		{ 0, 0x145528, 10, 0, 0x0FDC8C, 0 },  // BoSM01DanseOverrides 10 <- BoS303 0
		{ 0, 0x145528, 10, 0, 0x0FDC8C, 1 },  // BoSM01DanseOverrides 10 <- BoS303 1
		{ 0, 0x145528, 10, 0, 0x0FDC8C, 2 },  // BoSM01DanseOverrides 10 <- BoS303 2
		{ 0, 0x145528, 10, 0, 0x0FDC8C, 3 },  // BoSM01DanseOverrides 10 <- BoS303 3
		{ 0, 0x145528, 10, 0, 0x107A1C, 0 },  // BoSM01DanseOverrides 10 <- BoS302B 0
		{ 0, 0x145528, 10, 0, 0x142EDC, 0 },  // BoSM01DanseOverrides 10 <- BoSM00 0
		{ 0, 0x145528, 10, 0, 0x142FD3, 1 },  // BoSM01DanseOverrides 10 <- RR304 1
		{ 0, 0x145528, 10, 0, 0x142FD3, 20 },  // BoSM01DanseOverrides 10 <- RR304 20
		{ 0, 0x145528, 10, 0, 0x142FD3, 25 },  // BoSM01DanseOverrides 10 <- RR304 25
		{ 0, 0x145528, 10, 0, 0x142FD3, 30 },  // BoSM01DanseOverrides 10 <- RR304 30
		{ 0, 0x145528, 10, 0, 0x173ED9, 0 },  // BoSM01DanseOverrides 10 <- BoS304 0
		{ 0, 0x145528, 10, 0, 0x173ED9, 1 },  // BoSM01DanseOverrides 10 <- BoS304 1
		{ 0, 0x145528, 10, 0, 0x173ED9, 2 },  // BoSM01DanseOverrides 10 <- BoS304 2
		{ 0, 0x145528, 10, 0, 0x174029, 0 },  // BoSM01DanseOverrides 10 <- Inst307Fight 0
		{ 0, 0x145528, 10, 0, 0x174029, 1 },  // BoSM01DanseOverrides 10 <- Inst307Fight 1
		{ 0, 0x145528, 10, 0, 0x174029, 2 },  // BoSM01DanseOverrides 10 <- Inst307Fight 2
		{ 0, 0x145528, 10, 0, 0x174029, 3 },  // BoSM01DanseOverrides 10 <- Inst307Fight 3
		{ 0, 0x145528, 10, 0, 0x174029, 4 },  // BoSM01DanseOverrides 10 <- Inst307Fight 4
		{ 0, 0x145528, 10, 0, 0x174029, 5 },  // BoSM01DanseOverrides 10 <- Inst307Fight 5
		{ 0, 0x145528, 10, 0, 0x174029, 6 },  // BoSM01DanseOverrides 10 <- Inst307Fight 6
		{ 0, 0x145528, 10, 0, 0x174029, 7 },  // BoSM01DanseOverrides 10 <- Inst307Fight 7
		{ 0, 0x145528, 10, 0, 0x174029, 8 },  // BoSM01DanseOverrides 10 <- Inst307Fight 8
		{ 0, 0x145528, 10, 2, 0x000801, 0 },  // BoSM01DanseOverrides 10 <- DLC01MQ02 0
		{ 0, 0x145528, 10, 2, 0x0010F5, 0 },  // BoSM01DanseOverrides 10 <- DLC01MQ05 0
		{ 0, 0x145528, 10, 2, 0x002833, 0 },  // BoSM01DanseOverrides 10 <- DLC01MQ04 0
		{ 0, 0x145528, 10, 2, 0x002833, 1 },  // BoSM01DanseOverrides 10 <- DLC01MQ04 1
		{ 0, 0x145528, 10, 2, 0x002833, 2 },  // BoSM01DanseOverrides 10 <- DLC01MQ04 2
		{ 0, 0x145528, 10, 2, 0x002833, 3 },  // BoSM01DanseOverrides 10 <- DLC01MQ04 3
		{ 0, 0x145528, 255, 0, 0x04402C, 0 },  // BoSM01DanseOverrides 255 <- BoSM02 0
		{ 0, 0x145528, 255, 0, 0x04402C, 1 },  // BoSM01DanseOverrides 255 <- BoSM02 1
		{ 0, 0x145528, 255, 0, 0x04402C, 2 },  // BoSM01DanseOverrides 255 <- BoSM02 2
		{ 0, 0x145528, 255, 0, 0x04402C, 3 },  // BoSM01DanseOverrides 255 <- BoSM02 3
		{ 0, 0x145528, 255, 0, 0x04402C, 4 },  // BoSM01DanseOverrides 255 <- BoSM02 4
		{ 0, 0x145528, 255, 0, 0x04402C, 5 },  // BoSM01DanseOverrides 255 <- BoSM02 5
		{ 0, 0x145528, 255, 0, 0x04402C, 6 },  // BoSM01DanseOverrides 255 <- BoSM02 6
		{ 0, 0x145528, 255, 0, 0x04402C, 7 },  // BoSM01DanseOverrides 255 <- BoSM02 7
		{ 0, 0x145528, 255, 0, 0x04402C, 8 },  // BoSM01DanseOverrides 255 <- BoSM02 8
		{ 0, 0x145528, 255, 0, 0x04402C, 9 },  // BoSM01DanseOverrides 255 <- BoSM02 9
		{ 0, 0x145528, 255, 0, 0x0ADCE5, 0 },  // BoSM01DanseOverrides 255 <- BoSM04 0
		{ 0, 0x145528, 255, 0, 0x0ADCE5, 1 },  // BoSM01DanseOverrides 255 <- BoSM04 1
		{ 0, 0x145528, 255, 0, 0x0ADCE5, 2 },  // BoSM01DanseOverrides 255 <- BoSM04 2
		{ 0, 0x145528, 255, 0, 0x0ADCE5, 3 },  // BoSM01DanseOverrides 255 <- BoSM04 3
		{ 0, 0x145528, 255, 0, 0x0ADCE5, 4 },  // BoSM01DanseOverrides 255 <- BoSM04 4
		{ 0, 0x145722, 1, 0, 0x145722, 0 },  // BoSM04Postquest 1 <- BoSM04Postquest 0
		{ 0, 0x145722, 10, 0, 0x043275, 1 },  // BoSM04Postquest 10 <- RR303 1
		{ 0, 0x145722, 10, 0, 0x06D646, 2 },  // BoSM04Postquest 10 <- DN084 2
		{ 0, 0x145722, 10, 0, 0x06D646, 4 },  // BoSM04Postquest 10 <- DN084 4
		{ 0, 0x145722, 10, 0, 0x06D646, 6 },  // BoSM04Postquest 10 <- DN084 6
		{ 0, 0x145722, 10, 0, 0x06D646, 8 },  // BoSM04Postquest 10 <- DN084 8
		{ 0, 0x145722, 10, 0, 0x142FD3, 1 },  // BoSM04Postquest 10 <- RR304 1
		{ 0, 0x145722, 10, 0, 0x142FD3, 20 },  // BoSM04Postquest 10 <- RR304 20
		{ 0, 0x145722, 10, 0, 0x142FD3, 25 },  // BoSM04Postquest 10 <- RR304 25
		{ 0, 0x145722, 10, 0, 0x142FD3, 30 },  // BoSM04Postquest 10 <- RR304 30
		{ 0, 0x145722, 10, 0, 0x145722, 0 },  // BoSM04Postquest 10 <- BoSM04Postquest 0
		{ 0, 0x145722, 10, 0, 0x174029, 0 },  // BoSM04Postquest 10 <- Inst307Fight 0
		{ 0, 0x145722, 10, 0, 0x174029, 1 },  // BoSM04Postquest 10 <- Inst307Fight 1
		{ 0, 0x145722, 10, 0, 0x174029, 2 },  // BoSM04Postquest 10 <- Inst307Fight 2
		{ 0, 0x145722, 10, 0, 0x174029, 3 },  // BoSM04Postquest 10 <- Inst307Fight 3
		{ 0, 0x145722, 10, 0, 0x174029, 4 },  // BoSM04Postquest 10 <- Inst307Fight 4
		{ 0, 0x145722, 10, 0, 0x174029, 5 },  // BoSM04Postquest 10 <- Inst307Fight 5
		{ 0, 0x145722, 10, 0, 0x174029, 6 },  // BoSM04Postquest 10 <- Inst307Fight 6
		{ 0, 0x145722, 10, 0, 0x174029, 7 },  // BoSM04Postquest 10 <- Inst307Fight 7
		{ 0, 0x145722, 10, 0, 0x174029, 8 },  // BoSM04Postquest 10 <- Inst307Fight 8
		{ 0, 0x145722, 11, 0, 0x043275, 1 },  // BoSM04Postquest 11 <- RR303 1
		{ 0, 0x145722, 11, 0, 0x06D646, 2 },  // BoSM04Postquest 11 <- DN084 2
		{ 0, 0x145722, 11, 0, 0x06D646, 4 },  // BoSM04Postquest 11 <- DN084 4
		{ 0, 0x145722, 11, 0, 0x06D646, 6 },  // BoSM04Postquest 11 <- DN084 6
		{ 0, 0x145722, 11, 0, 0x06D646, 8 },  // BoSM04Postquest 11 <- DN084 8
		{ 0, 0x145722, 11, 0, 0x142FD3, 1 },  // BoSM04Postquest 11 <- RR304 1
		{ 0, 0x145722, 11, 0, 0x142FD3, 20 },  // BoSM04Postquest 11 <- RR304 20
		{ 0, 0x145722, 11, 0, 0x142FD3, 25 },  // BoSM04Postquest 11 <- RR304 25
		{ 0, 0x145722, 11, 0, 0x142FD3, 30 },  // BoSM04Postquest 11 <- RR304 30
		{ 0, 0x145722, 11, 0, 0x174029, 0 },  // BoSM04Postquest 11 <- Inst307Fight 0
		{ 0, 0x145722, 11, 0, 0x174029, 1 },  // BoSM04Postquest 11 <- Inst307Fight 1
		{ 0, 0x145722, 11, 0, 0x174029, 2 },  // BoSM04Postquest 11 <- Inst307Fight 2
		{ 0, 0x145722, 11, 0, 0x174029, 3 },  // BoSM04Postquest 11 <- Inst307Fight 3
		{ 0, 0x145722, 11, 0, 0x174029, 4 },  // BoSM04Postquest 11 <- Inst307Fight 4
		{ 0, 0x145722, 11, 0, 0x174029, 5 },  // BoSM04Postquest 11 <- Inst307Fight 5
		{ 0, 0x145722, 11, 0, 0x174029, 6 },  // BoSM04Postquest 11 <- Inst307Fight 6
		{ 0, 0x145722, 11, 0, 0x174029, 7 },  // BoSM04Postquest 11 <- Inst307Fight 7
		{ 0, 0x145722, 11, 0, 0x174029, 8 },  // BoSM04Postquest 11 <- Inst307Fight 8
		{ 0, 0x145722, 15, 0, 0x145722, 0 },  // BoSM04Postquest 15 <- BoSM04Postquest 0
		{ 0, 0x145722, 16, 0, 0x145722, 0 },  // BoSM04Postquest 16 <- BoSM04Postquest 0
		{ 0, 0x145722, 255, 0, 0x043275, 1 },  // BoSM04Postquest 255 <- RR303 1
		{ 0, 0x145722, 255, 0, 0x06D646, 2 },  // BoSM04Postquest 255 <- DN084 2
		{ 0, 0x145722, 255, 0, 0x06D646, 4 },  // BoSM04Postquest 255 <- DN084 4
		{ 0, 0x145722, 255, 0, 0x06D646, 6 },  // BoSM04Postquest 255 <- DN084 6
		{ 0, 0x145722, 255, 0, 0x06D646, 8 },  // BoSM04Postquest 255 <- DN084 8
		{ 0, 0x145722, 255, 0, 0x142FD3, 1 },  // BoSM04Postquest 255 <- RR304 1
		{ 0, 0x145722, 255, 0, 0x142FD3, 20 },  // BoSM04Postquest 255 <- RR304 20
		{ 0, 0x145722, 255, 0, 0x142FD3, 25 },  // BoSM04Postquest 255 <- RR304 25
		{ 0, 0x145722, 255, 0, 0x142FD3, 30 },  // BoSM04Postquest 255 <- RR304 30
		{ 0, 0x145722, 255, 0, 0x174029, 0 },  // BoSM04Postquest 255 <- Inst307Fight 0
		{ 0, 0x145722, 255, 0, 0x174029, 1 },  // BoSM04Postquest 255 <- Inst307Fight 1
		{ 0, 0x145722, 255, 0, 0x174029, 2 },  // BoSM04Postquest 255 <- Inst307Fight 2
		{ 0, 0x145722, 255, 0, 0x174029, 3 },  // BoSM04Postquest 255 <- Inst307Fight 3
		{ 0, 0x145722, 255, 0, 0x174029, 4 },  // BoSM04Postquest 255 <- Inst307Fight 4
		{ 0, 0x145722, 255, 0, 0x174029, 5 },  // BoSM04Postquest 255 <- Inst307Fight 5
		{ 0, 0x145722, 255, 0, 0x174029, 6 },  // BoSM04Postquest 255 <- Inst307Fight 6
		{ 0, 0x145722, 255, 0, 0x174029, 7 },  // BoSM04Postquest 255 <- Inst307Fight 7
		{ 0, 0x145722, 255, 0, 0x174029, 8 },  // BoSM04Postquest 255 <- Inst307Fight 8
		{ 0, 0x14B717, 5, 0, 0x14B717, 252 },  // MS05B 5 <- MS05B 252
		{ 0, 0x14B717, 5, 0, 0x14B717, 253 },  // MS05B 5 <- MS05B 253
		{ 0, 0x14B717, 7, 0, 0x14B717, 252 },  // MS05B 7 <- MS05B 252
		{ 0, 0x14B717, 7, 0, 0x14B717, 253 },  // MS05B 7 <- MS05B 253
		{ 0, 0x14B717, 150, 0, 0x14B717, 252 },  // MS05B 150 <- MS05B 252
		{ 0, 0x14B717, 150, 0, 0x14B717, 253 },  // MS05B 150 <- MS05B 253
		{ 0, 0x14B717, 250, 0, 0x14B717, 252 },  // MS05B 250 <- MS05B 252
		{ 0, 0x14B717, 250, 0, 0x14B717, 253 },  // MS05B 250 <- MS05B 253
		{ 0, 0x14B717, 254, 0, 0x14B717, 252 },  // MS05B 254 <- MS05B 252
		{ 0, 0x14B717, 254, 0, 0x14B717, 253 },  // MS05B 254 <- MS05B 253
		{ 0, 0x14B718, 200, 0, 0x14B717, 252 },  // MS05MiscSalem 200 <- MS05B 252
		{ 0, 0x14B718, 200, 0, 0x14B717, 253 },  // MS05MiscSalem 200 <- MS05B 253
		{ 0, 0x14B718, 500, 0, 0x14B717, 252 },  // MS05MiscSalem 500 <- MS05B 252
		{ 0, 0x14B718, 500, 0, 0x14B717, 253 },  // MS05MiscSalem 500 <- MS05B 253
		{ 0, 0x15056E, 10, 0, 0x0C9B0B, 50 },  // Inst308Post 10 <- MQ00 50
		{ 0, 0x15056E, 10, 0, 0x0C9B0B, 60 },  // Inst308Post 10 <- MQ00 60
		{ 0, 0x152BFD, 40, 0, 0x0C9B0B, 50 },  // DialogueInstituteShaunKid 40 <- MQ00 50
		{ 0, 0x152BFD, 40, 0, 0x0C9B0B, 60 },  // DialogueInstituteShaunKid 40 <- MQ00 60
		{ 0, 0x152BFD, 40, 0, 0x0DFB3C, 0 },  // DialogueInstituteShaunKid 40 <- MinDestBoS 0
		{ 0, 0x154AD1, 10, 0, 0x0229EE, 1 },  // MQ206OptionalObjectives 10 <- MQ302 1
		{ 0, 0x154AD1, 10, 0, 0x0229EE, 3 },  // MQ206OptionalObjectives 10 <- MQ302 3
		{ 0, 0x15BD39, 5, 0, 0x0229EE, 2 },  // InstMassFusion 5 <- MQ302 2
		{ 0, 0x15BD39, 5, 0, 0x043275, 1 },  // InstMassFusion 5 <- RR303 1
		{ 0, 0x15BD39, 5, 0, 0x06D646, 1 },  // InstMassFusion 5 <- DN084 1
		{ 0, 0x15BD39, 5, 0, 0x06D646, 2 },  // InstMassFusion 5 <- DN084 2
		{ 0, 0x15BD39, 5, 0, 0x06D646, 3 },  // InstMassFusion 5 <- DN084 3
		{ 0, 0x15BD39, 5, 0, 0x06D646, 4 },  // InstMassFusion 5 <- DN084 4
		{ 0, 0x15BD39, 5, 0, 0x06D646, 5 },  // InstMassFusion 5 <- DN084 5
		{ 0, 0x15BD39, 5, 0, 0x06D646, 6 },  // InstMassFusion 5 <- DN084 6
		{ 0, 0x15BD39, 5, 0, 0x06D646, 7 },  // InstMassFusion 5 <- DN084 7
		{ 0, 0x15BD39, 5, 0, 0x06D646, 8 },  // InstMassFusion 5 <- DN084 8
		{ 0, 0x15BD39, 5, 0, 0x06D646, 9 },  // InstMassFusion 5 <- DN084 9
		{ 0, 0x15BD39, 5, 0, 0x0DDFDB, 0 },  // InstMassFusion 5 <- Min301 0
		{ 0, 0x15BD39, 5, 0, 0x0DDFDB, 1 },  // InstMassFusion 5 <- Min301 1
		{ 0, 0x15BD39, 5, 0, 0x0DFB3C, 0 },  // InstMassFusion 5 <- MinDestBoS 0
		{ 0, 0x15BD39, 5, 0, 0x0FDC8C, 1 },  // InstMassFusion 5 <- BoS303 1
		{ 0, 0x15BD39, 5, 0, 0x0FDC8C, 2 },  // InstMassFusion 5 <- BoS303 2
		{ 0, 0x15BD39, 5, 0, 0x0FDC8C, 3 },  // InstMassFusion 5 <- BoS303 3
		{ 0, 0x15BD39, 5, 0, 0x142FD3, 1 },  // InstMassFusion 5 <- RR304 1
		{ 0, 0x15BD39, 5, 0, 0x142FD3, 20 },  // InstMassFusion 5 <- RR304 20
		{ 0, 0x15BD39, 5, 0, 0x142FD3, 25 },  // InstMassFusion 5 <- RR304 25
		{ 0, 0x15BD39, 5, 0, 0x142FD3, 30 },  // InstMassFusion 5 <- RR304 30
		{ 0, 0x15BD39, 5, 0, 0x173ED9, 0 },  // InstMassFusion 5 <- BoS304 0
		{ 0, 0x15BD39, 5, 0, 0x173ED9, 1 },  // InstMassFusion 5 <- BoS304 1
		{ 0, 0x15BD39, 5, 0, 0x173ED9, 2 },  // InstMassFusion 5 <- BoS304 2
		{ 0, 0x15BD39, 5, 0, 0x174029, 0 },  // InstMassFusion 5 <- Inst307Fight 0
		{ 0, 0x15BD39, 5, 0, 0x174029, 1 },  // InstMassFusion 5 <- Inst307Fight 1
		{ 0, 0x15BD39, 5, 0, 0x174029, 2 },  // InstMassFusion 5 <- Inst307Fight 2
		{ 0, 0x15BD39, 5, 0, 0x174029, 3 },  // InstMassFusion 5 <- Inst307Fight 3
		{ 0, 0x15BD39, 5, 0, 0x174029, 4 },  // InstMassFusion 5 <- Inst307Fight 4
		{ 0, 0x15BD39, 5, 0, 0x174029, 5 },  // InstMassFusion 5 <- Inst307Fight 5
		{ 0, 0x15BD39, 5, 0, 0x174029, 6 },  // InstMassFusion 5 <- Inst307Fight 6
		{ 0, 0x15BD39, 5, 0, 0x174029, 7 },  // InstMassFusion 5 <- Inst307Fight 7
		{ 0, 0x15BD39, 5, 0, 0x174029, 8 },  // InstMassFusion 5 <- Inst307Fight 8
		{ 0, 0x15BD39, 10, 0, 0x0229EE, 2 },  // InstMassFusion 10 <- MQ302 2
		{ 0, 0x15BD39, 10, 0, 0x043275, 1 },  // InstMassFusion 10 <- RR303 1
		{ 0, 0x15BD39, 10, 0, 0x06D646, 1 },  // InstMassFusion 10 <- DN084 1
		{ 0, 0x15BD39, 10, 0, 0x06D646, 2 },  // InstMassFusion 10 <- DN084 2
		{ 0, 0x15BD39, 10, 0, 0x06D646, 3 },  // InstMassFusion 10 <- DN084 3
		{ 0, 0x15BD39, 10, 0, 0x06D646, 4 },  // InstMassFusion 10 <- DN084 4
		{ 0, 0x15BD39, 10, 0, 0x06D646, 5 },  // InstMassFusion 10 <- DN084 5
		{ 0, 0x15BD39, 10, 0, 0x06D646, 6 },  // InstMassFusion 10 <- DN084 6
		{ 0, 0x15BD39, 10, 0, 0x06D646, 7 },  // InstMassFusion 10 <- DN084 7
		{ 0, 0x15BD39, 10, 0, 0x06D646, 8 },  // InstMassFusion 10 <- DN084 8
		{ 0, 0x15BD39, 10, 0, 0x06D646, 9 },  // InstMassFusion 10 <- DN084 9
		{ 0, 0x15BD39, 10, 0, 0x0DDFDB, 0 },  // InstMassFusion 10 <- Min301 0
		{ 0, 0x15BD39, 10, 0, 0x0DDFDB, 1 },  // InstMassFusion 10 <- Min301 1
		{ 0, 0x15BD39, 10, 0, 0x0DFB3C, 0 },  // InstMassFusion 10 <- MinDestBoS 0
		{ 0, 0x15BD39, 10, 0, 0x0FDC8C, 1 },  // InstMassFusion 10 <- BoS303 1
		{ 0, 0x15BD39, 10, 0, 0x0FDC8C, 2 },  // InstMassFusion 10 <- BoS303 2
		{ 0, 0x15BD39, 10, 0, 0x0FDC8C, 3 },  // InstMassFusion 10 <- BoS303 3
		{ 0, 0x15BD39, 10, 0, 0x142FD3, 1 },  // InstMassFusion 10 <- RR304 1
		{ 0, 0x15BD39, 10, 0, 0x142FD3, 20 },  // InstMassFusion 10 <- RR304 20
		{ 0, 0x15BD39, 10, 0, 0x142FD3, 25 },  // InstMassFusion 10 <- RR304 25
		{ 0, 0x15BD39, 10, 0, 0x142FD3, 30 },  // InstMassFusion 10 <- RR304 30
		{ 0, 0x15BD39, 10, 0, 0x173ED9, 0 },  // InstMassFusion 10 <- BoS304 0
		{ 0, 0x15BD39, 10, 0, 0x173ED9, 1 },  // InstMassFusion 10 <- BoS304 1
		{ 0, 0x15BD39, 10, 0, 0x173ED9, 2 },  // InstMassFusion 10 <- BoS304 2
		{ 0, 0x15BD39, 10, 0, 0x174029, 0 },  // InstMassFusion 10 <- Inst307Fight 0
		{ 0, 0x15BD39, 10, 0, 0x174029, 1 },  // InstMassFusion 10 <- Inst307Fight 1
		{ 0, 0x15BD39, 10, 0, 0x174029, 2 },  // InstMassFusion 10 <- Inst307Fight 2
		{ 0, 0x15BD39, 10, 0, 0x174029, 3 },  // InstMassFusion 10 <- Inst307Fight 3
		{ 0, 0x15BD39, 10, 0, 0x174029, 4 },  // InstMassFusion 10 <- Inst307Fight 4
		{ 0, 0x15BD39, 10, 0, 0x174029, 5 },  // InstMassFusion 10 <- Inst307Fight 5
		{ 0, 0x15BD39, 10, 0, 0x174029, 6 },  // InstMassFusion 10 <- Inst307Fight 6
		{ 0, 0x15BD39, 10, 0, 0x174029, 7 },  // InstMassFusion 10 <- Inst307Fight 7
		{ 0, 0x15BD39, 10, 0, 0x174029, 8 },  // InstMassFusion 10 <- Inst307Fight 8
		{ 0, 0x15BD39, 15, 0, 0x06D646, 2 },  // InstMassFusion 15 <- DN084 2
		{ 0, 0x15BD39, 15, 0, 0x06D646, 4 },  // InstMassFusion 15 <- DN084 4
		{ 0, 0x15BD39, 15, 0, 0x06D646, 6 },  // InstMassFusion 15 <- DN084 6
		{ 0, 0x15BD39, 15, 0, 0x06D646, 8 },  // InstMassFusion 15 <- DN084 8
		{ 0, 0x15BD39, 20, 0, 0x06D646, 2 },  // InstMassFusion 20 <- DN084 2
		{ 0, 0x15BD39, 20, 0, 0x06D646, 4 },  // InstMassFusion 20 <- DN084 4
		{ 0, 0x15BD39, 20, 0, 0x06D646, 6 },  // InstMassFusion 20 <- DN084 6
		{ 0, 0x15BD39, 20, 0, 0x06D646, 8 },  // InstMassFusion 20 <- DN084 8
		{ 0, 0x15BD39, 30, 0, 0x06D646, 2 },  // InstMassFusion 30 <- DN084 2
		{ 0, 0x15BD39, 40, 0, 0x06D646, 2 },  // InstMassFusion 40 <- DN084 2
		{ 0, 0x15BD39, 40, 0, 0x06D646, 3 },  // InstMassFusion 40 <- DN084 3
		{ 0, 0x15BD39, 40, 0, 0x06D646, 4 },  // InstMassFusion 40 <- DN084 4
		{ 0, 0x15BD39, 40, 0, 0x06D646, 5 },  // InstMassFusion 40 <- DN084 5
		{ 0, 0x15BD39, 40, 0, 0x06D646, 6 },  // InstMassFusion 40 <- DN084 6
		{ 0, 0x15BD39, 40, 0, 0x06D646, 7 },  // InstMassFusion 40 <- DN084 7
		{ 0, 0x15BD39, 40, 0, 0x06D646, 8 },  // InstMassFusion 40 <- DN084 8
		{ 0, 0x15BD39, 40, 0, 0x06D646, 9 },  // InstMassFusion 40 <- DN084 9
		{ 0, 0x15BD39, 40, 0, 0x0FDC8C, 2 },  // InstMassFusion 40 <- BoS303 2
		{ 0, 0x15BD39, 50, 0, 0x06D646, 3 },  // InstMassFusion 50 <- DN084 3
		{ 0, 0x15BD39, 50, 0, 0x06D646, 4 },  // InstMassFusion 50 <- DN084 4
		{ 0, 0x15BD39, 50, 0, 0x06D646, 5 },  // InstMassFusion 50 <- DN084 5
		{ 0, 0x15BD39, 50, 0, 0x06D646, 6 },  // InstMassFusion 50 <- DN084 6
		{ 0, 0x15BD39, 50, 0, 0x06D646, 7 },  // InstMassFusion 50 <- DN084 7
		{ 0, 0x15BD39, 50, 0, 0x06D646, 8 },  // InstMassFusion 50 <- DN084 8
		{ 0, 0x15BD39, 50, 0, 0x06D646, 9 },  // InstMassFusion 50 <- DN084 9
		{ 0, 0x15BD39, 50, 0, 0x0FDC8C, 2 },  // InstMassFusion 50 <- BoS303 2
		{ 0, 0x15BD39, 60, 0, 0x06D646, 3 },  // InstMassFusion 60 <- DN084 3
		{ 0, 0x15BD39, 60, 0, 0x06D646, 4 },  // InstMassFusion 60 <- DN084 4
		{ 0, 0x15BD39, 60, 0, 0x06D646, 5 },  // InstMassFusion 60 <- DN084 5
		{ 0, 0x15BD39, 60, 0, 0x06D646, 6 },  // InstMassFusion 60 <- DN084 6
		{ 0, 0x15BD39, 60, 0, 0x06D646, 7 },  // InstMassFusion 60 <- DN084 7
		{ 0, 0x15BD39, 60, 0, 0x06D646, 8 },  // InstMassFusion 60 <- DN084 8
		{ 0, 0x15BD39, 60, 0, 0x06D646, 9 },  // InstMassFusion 60 <- DN084 9
		{ 0, 0x15BD39, 60, 0, 0x0FDC8C, 2 },  // InstMassFusion 60 <- BoS303 2
		{ 0, 0x15BD39, 70, 0, 0x06D646, 3 },  // InstMassFusion 70 <- DN084 3
		{ 0, 0x15BD39, 70, 0, 0x06D646, 4 },  // InstMassFusion 70 <- DN084 4
		{ 0, 0x15BD39, 70, 0, 0x06D646, 5 },  // InstMassFusion 70 <- DN084 5
		{ 0, 0x15BD39, 70, 0, 0x06D646, 6 },  // InstMassFusion 70 <- DN084 6
		{ 0, 0x15BD39, 70, 0, 0x06D646, 7 },  // InstMassFusion 70 <- DN084 7
		{ 0, 0x15BD39, 70, 0, 0x06D646, 8 },  // InstMassFusion 70 <- DN084 8
		{ 0, 0x15BD39, 70, 0, 0x06D646, 9 },  // InstMassFusion 70 <- DN084 9
		{ 0, 0x15BD39, 70, 0, 0x0FDC8C, 2 },  // InstMassFusion 70 <- BoS303 2
		{ 0, 0x15BD39, 80, 0, 0x06D646, 6 },  // InstMassFusion 80 <- DN084 6
		{ 0, 0x15BD39, 80, 0, 0x06D646, 8 },  // InstMassFusion 80 <- DN084 8
		{ 0, 0x15BD39, 90, 0, 0x06D646, 4 },  // InstMassFusion 90 <- DN084 4
		{ 0, 0x15BD39, 90, 0, 0x06D646, 6 },  // InstMassFusion 90 <- DN084 6
		{ 0, 0x15BD39, 90, 0, 0x06D646, 8 },  // InstMassFusion 90 <- DN084 8
		{ 0, 0x15BD39, 100, 0, 0x06D646, 5 },  // InstMassFusion 100 <- DN084 5
		{ 0, 0x15BD39, 100, 0, 0x06D646, 6 },  // InstMassFusion 100 <- DN084 6
		{ 0, 0x15BD39, 100, 0, 0x06D646, 7 },  // InstMassFusion 100 <- DN084 7
		{ 0, 0x15BD39, 100, 0, 0x06D646, 8 },  // InstMassFusion 100 <- DN084 8
		{ 0, 0x15BD39, 120, 0, 0x06D646, 7 },  // InstMassFusion 120 <- DN084 7
		{ 0, 0x15BD39, 120, 0, 0x06D646, 8 },  // InstMassFusion 120 <- DN084 8
		{ 0, 0x15BD39, 130, 0, 0x06D646, 8 },  // InstMassFusion 130 <- DN084 8
		{ 0, 0x15BD39, 140, 0, 0x06D646, 8 },  // InstMassFusion 140 <- DN084 8
		{ 0, 0x15BD39, 150, 0, 0x06D646, 7 },  // InstMassFusion 150 <- DN084 7
		{ 0, 0x15BD39, 150, 0, 0x06D646, 8 },  // InstMassFusion 150 <- DN084 8
		{ 0, 0x15BD39, 160, 0, 0x06D646, 7 },  // InstMassFusion 160 <- DN084 7
		{ 0, 0x15BD39, 160, 0, 0x06D646, 8 },  // InstMassFusion 160 <- DN084 8
		{ 0, 0x15BD39, 170, 0, 0x06D646, 8 },  // InstMassFusion 170 <- DN084 8
		{ 0, 0x15BD39, 1500, 0, 0x0229EE, 2 },  // InstMassFusion 1500 <- MQ302 2
		{ 0, 0x15BD39, 1500, 0, 0x043275, 1 },  // InstMassFusion 1500 <- RR303 1
		{ 0, 0x15BD39, 1500, 0, 0x06D646, 1 },  // InstMassFusion 1500 <- DN084 1
		{ 0, 0x15BD39, 1500, 0, 0x06D646, 2 },  // InstMassFusion 1500 <- DN084 2
		{ 0, 0x15BD39, 1500, 0, 0x06D646, 3 },  // InstMassFusion 1500 <- DN084 3
		{ 0, 0x15BD39, 1500, 0, 0x06D646, 4 },  // InstMassFusion 1500 <- DN084 4
		{ 0, 0x15BD39, 1500, 0, 0x06D646, 5 },  // InstMassFusion 1500 <- DN084 5
		{ 0, 0x15BD39, 1500, 0, 0x06D646, 6 },  // InstMassFusion 1500 <- DN084 6
		{ 0, 0x15BD39, 1500, 0, 0x06D646, 7 },  // InstMassFusion 1500 <- DN084 7
		{ 0, 0x15BD39, 1500, 0, 0x06D646, 8 },  // InstMassFusion 1500 <- DN084 8
		{ 0, 0x15BD39, 1500, 0, 0x06D646, 9 },  // InstMassFusion 1500 <- DN084 9
		{ 0, 0x15BD39, 1500, 0, 0x0DDFDB, 0 },  // InstMassFusion 1500 <- Min301 0
		{ 0, 0x15BD39, 1500, 0, 0x0DDFDB, 1 },  // InstMassFusion 1500 <- Min301 1
		{ 0, 0x15BD39, 1500, 0, 0x0DFB3C, 0 },  // InstMassFusion 1500 <- MinDestBoS 0
		{ 0, 0x15BD39, 1500, 0, 0x0FDC8C, 1 },  // InstMassFusion 1500 <- BoS303 1
		{ 0, 0x15BD39, 1500, 0, 0x0FDC8C, 2 },  // InstMassFusion 1500 <- BoS303 2
		{ 0, 0x15BD39, 1500, 0, 0x142FD3, 1 },  // InstMassFusion 1500 <- RR304 1
		{ 0, 0x15BD39, 1500, 0, 0x142FD3, 20 },  // InstMassFusion 1500 <- RR304 20
		{ 0, 0x15BD39, 1500, 0, 0x142FD3, 25 },  // InstMassFusion 1500 <- RR304 25
		{ 0, 0x15BD39, 1500, 0, 0x142FD3, 30 },  // InstMassFusion 1500 <- RR304 30
		{ 0, 0x15BD39, 1500, 0, 0x173ED9, 0 },  // InstMassFusion 1500 <- BoS304 0
		{ 0, 0x15BD39, 1500, 0, 0x173ED9, 1 },  // InstMassFusion 1500 <- BoS304 1
		{ 0, 0x15BD39, 1500, 0, 0x173ED9, 2 },  // InstMassFusion 1500 <- BoS304 2
		{ 0, 0x15BD39, 1500, 0, 0x174029, 0 },  // InstMassFusion 1500 <- Inst307Fight 0
		{ 0, 0x15BD39, 1500, 0, 0x174029, 1 },  // InstMassFusion 1500 <- Inst307Fight 1
		{ 0, 0x15BD39, 1500, 0, 0x174029, 2 },  // InstMassFusion 1500 <- Inst307Fight 2
		{ 0, 0x15BD39, 1500, 0, 0x174029, 3 },  // InstMassFusion 1500 <- Inst307Fight 3
		{ 0, 0x15BD39, 1500, 0, 0x174029, 4 },  // InstMassFusion 1500 <- Inst307Fight 4
		{ 0, 0x15BD39, 1500, 0, 0x174029, 5 },  // InstMassFusion 1500 <- Inst307Fight 5
		{ 0, 0x15BD39, 1500, 0, 0x174029, 6 },  // InstMassFusion 1500 <- Inst307Fight 6
		{ 0, 0x15BD39, 1500, 0, 0x174029, 7 },  // InstMassFusion 1500 <- Inst307Fight 7
		{ 0, 0x15BD39, 1500, 0, 0x174029, 8 },  // InstMassFusion 1500 <- Inst307Fight 8
		{ 0, 0x16426D, 10, 0, 0x0229EE, 2 },  // BoSKickOutSoft 10 <- MQ302 2
		{ 0, 0x16426D, 255, 0, 0x0229EE, 2 },  // BoSKickOutSoft 255 <- MQ302 2
		{ 0, 0x1666C5, 10, 0, 0x1666C5, 0 },  // COMCaitQuest 10 <- COMCaitQuest 0
		{ 0, 0x16C207, 50, 0, 0x0229EE, 3 },  // RRKickOut 50 <- MQ302 3
		{ 0, 0x16C207, 50, 0, 0x043275, 1 },  // RRKickOut 50 <- RR303 1
		{ 0, 0x16C207, 50, 0, 0x07CC61, 10 },  // RRKickOut 50 <- RR301 10
		{ 0, 0x16C207, 50, 0, 0x142FD3, 1 },  // RRKickOut 50 <- RR304 1
		{ 0, 0x16C207, 50, 0, 0x142FD3, 20 },  // RRKickOut 50 <- RR304 20
		{ 0, 0x16C207, 50, 0, 0x142FD3, 25 },  // RRKickOut 50 <- RR304 25
		{ 0, 0x16C207, 50, 0, 0x142FD3, 30 },  // RRKickOut 50 <- RR304 30
		{ 0, 0x16C207, 300, 0, 0x0DFB3C, 0 },  // RRKickOut 300 <- MinDestBoS 0
		{ 0, 0x16D036, 0, 0, 0x0229EE, 2 },  // InstKickOut 0 <- MQ302 2
		{ 0, 0x16D036, 0, 0, 0x043275, 1 },  // InstKickOut 0 <- RR303 1
		{ 0, 0x16D036, 0, 0, 0x06D646, 1 },  // InstKickOut 0 <- DN084 1
		{ 0, 0x16D036, 0, 0, 0x06D646, 2 },  // InstKickOut 0 <- DN084 2
		{ 0, 0x16D036, 0, 0, 0x06D646, 3 },  // InstKickOut 0 <- DN084 3
		{ 0, 0x16D036, 0, 0, 0x06D646, 4 },  // InstKickOut 0 <- DN084 4
		{ 0, 0x16D036, 0, 0, 0x06D646, 5 },  // InstKickOut 0 <- DN084 5
		{ 0, 0x16D036, 0, 0, 0x06D646, 6 },  // InstKickOut 0 <- DN084 6
		{ 0, 0x16D036, 0, 0, 0x06D646, 7 },  // InstKickOut 0 <- DN084 7
		{ 0, 0x16D036, 0, 0, 0x06D646, 8 },  // InstKickOut 0 <- DN084 8
		{ 0, 0x16D036, 0, 0, 0x06D646, 9 },  // InstKickOut 0 <- DN084 9
		{ 0, 0x16D036, 0, 0, 0x0DDFDB, 0 },  // InstKickOut 0 <- Min301 0
		{ 0, 0x16D036, 0, 0, 0x0DDFDB, 1 },  // InstKickOut 0 <- Min301 1
		{ 0, 0x16D036, 0, 0, 0x0DFB3C, 0 },  // InstKickOut 0 <- MinDestBoS 0
		{ 0, 0x16D036, 0, 0, 0x0FDC8C, 1 },  // InstKickOut 0 <- BoS303 1
		{ 0, 0x16D036, 0, 0, 0x0FDC8C, 2 },  // InstKickOut 0 <- BoS303 2
		{ 0, 0x16D036, 0, 0, 0x142FD3, 1 },  // InstKickOut 0 <- RR304 1
		{ 0, 0x16D036, 0, 0, 0x142FD3, 20 },  // InstKickOut 0 <- RR304 20
		{ 0, 0x16D036, 0, 0, 0x142FD3, 25 },  // InstKickOut 0 <- RR304 25
		{ 0, 0x16D036, 0, 0, 0x142FD3, 30 },  // InstKickOut 0 <- RR304 30
		{ 0, 0x16D036, 0, 0, 0x173ED9, 0 },  // InstKickOut 0 <- BoS304 0
		{ 0, 0x16D036, 0, 0, 0x173ED9, 1 },  // InstKickOut 0 <- BoS304 1
		{ 0, 0x16D036, 0, 0, 0x173ED9, 2 },  // InstKickOut 0 <- BoS304 2
		{ 0, 0x16D036, 0, 0, 0x174029, 0 },  // InstKickOut 0 <- Inst307Fight 0
		{ 0, 0x16D036, 0, 0, 0x174029, 1 },  // InstKickOut 0 <- Inst307Fight 1
		{ 0, 0x16D036, 0, 0, 0x174029, 2 },  // InstKickOut 0 <- Inst307Fight 2
		{ 0, 0x16D036, 0, 0, 0x174029, 3 },  // InstKickOut 0 <- Inst307Fight 3
		{ 0, 0x16D036, 0, 0, 0x174029, 4 },  // InstKickOut 0 <- Inst307Fight 4
		{ 0, 0x16D036, 0, 0, 0x174029, 5 },  // InstKickOut 0 <- Inst307Fight 5
		{ 0, 0x16D036, 0, 0, 0x174029, 6 },  // InstKickOut 0 <- Inst307Fight 6
		{ 0, 0x16D036, 0, 0, 0x174029, 7 },  // InstKickOut 0 <- Inst307Fight 7
		{ 0, 0x16D036, 0, 0, 0x174029, 8 },  // InstKickOut 0 <- Inst307Fight 8
		{ 0, 0x16D036, 10, 0, 0x0229EE, 2 },  // InstKickOut 10 <- MQ302 2
		{ 0, 0x16D036, 10, 0, 0x043275, 1 },  // InstKickOut 10 <- RR303 1
		{ 0, 0x16D036, 10, 0, 0x06D646, 1 },  // InstKickOut 10 <- DN084 1
		{ 0, 0x16D036, 10, 0, 0x06D646, 2 },  // InstKickOut 10 <- DN084 2
		{ 0, 0x16D036, 10, 0, 0x06D646, 3 },  // InstKickOut 10 <- DN084 3
		{ 0, 0x16D036, 10, 0, 0x06D646, 4 },  // InstKickOut 10 <- DN084 4
		{ 0, 0x16D036, 10, 0, 0x06D646, 5 },  // InstKickOut 10 <- DN084 5
		{ 0, 0x16D036, 10, 0, 0x06D646, 6 },  // InstKickOut 10 <- DN084 6
		{ 0, 0x16D036, 10, 0, 0x06D646, 7 },  // InstKickOut 10 <- DN084 7
		{ 0, 0x16D036, 10, 0, 0x06D646, 8 },  // InstKickOut 10 <- DN084 8
		{ 0, 0x16D036, 10, 0, 0x06D646, 9 },  // InstKickOut 10 <- DN084 9
		{ 0, 0x16D036, 10, 0, 0x0DDFDB, 0 },  // InstKickOut 10 <- Min301 0
		{ 0, 0x16D036, 10, 0, 0x0DDFDB, 1 },  // InstKickOut 10 <- Min301 1
		{ 0, 0x16D036, 10, 0, 0x0DFB3C, 0 },  // InstKickOut 10 <- MinDestBoS 0
		{ 0, 0x16D036, 10, 0, 0x0FDC8C, 1 },  // InstKickOut 10 <- BoS303 1
		{ 0, 0x16D036, 10, 0, 0x0FDC8C, 2 },  // InstKickOut 10 <- BoS303 2
		{ 0, 0x16D036, 10, 0, 0x142FD3, 1 },  // InstKickOut 10 <- RR304 1
		{ 0, 0x16D036, 10, 0, 0x142FD3, 20 },  // InstKickOut 10 <- RR304 20
		{ 0, 0x16D036, 10, 0, 0x142FD3, 25 },  // InstKickOut 10 <- RR304 25
		{ 0, 0x16D036, 10, 0, 0x142FD3, 30 },  // InstKickOut 10 <- RR304 30
		{ 0, 0x16D036, 10, 0, 0x173ED9, 0 },  // InstKickOut 10 <- BoS304 0
		{ 0, 0x16D036, 10, 0, 0x173ED9, 1 },  // InstKickOut 10 <- BoS304 1
		{ 0, 0x16D036, 10, 0, 0x173ED9, 2 },  // InstKickOut 10 <- BoS304 2
		{ 0, 0x16D036, 10, 0, 0x174029, 0 },  // InstKickOut 10 <- Inst307Fight 0
		{ 0, 0x16D036, 10, 0, 0x174029, 1 },  // InstKickOut 10 <- Inst307Fight 1
		{ 0, 0x16D036, 10, 0, 0x174029, 2 },  // InstKickOut 10 <- Inst307Fight 2
		{ 0, 0x16D036, 10, 0, 0x174029, 3 },  // InstKickOut 10 <- Inst307Fight 3
		{ 0, 0x16D036, 10, 0, 0x174029, 4 },  // InstKickOut 10 <- Inst307Fight 4
		{ 0, 0x16D036, 10, 0, 0x174029, 5 },  // InstKickOut 10 <- Inst307Fight 5
		{ 0, 0x16D036, 10, 0, 0x174029, 6 },  // InstKickOut 10 <- Inst307Fight 6
		{ 0, 0x16D036, 10, 0, 0x174029, 7 },  // InstKickOut 10 <- Inst307Fight 7
		{ 0, 0x16D036, 10, 0, 0x174029, 8 },  // InstKickOut 10 <- Inst307Fight 8
		{ 0, 0x16D036, 20, 0, 0x0229EE, 2 },  // InstKickOut 20 <- MQ302 2
		{ 0, 0x16D036, 20, 0, 0x043275, 1 },  // InstKickOut 20 <- RR303 1
		{ 0, 0x16D036, 20, 0, 0x06D646, 1 },  // InstKickOut 20 <- DN084 1
		{ 0, 0x16D036, 20, 0, 0x06D646, 2 },  // InstKickOut 20 <- DN084 2
		{ 0, 0x16D036, 20, 0, 0x06D646, 3 },  // InstKickOut 20 <- DN084 3
		{ 0, 0x16D036, 20, 0, 0x06D646, 4 },  // InstKickOut 20 <- DN084 4
		{ 0, 0x16D036, 20, 0, 0x06D646, 5 },  // InstKickOut 20 <- DN084 5
		{ 0, 0x16D036, 20, 0, 0x06D646, 6 },  // InstKickOut 20 <- DN084 6
		{ 0, 0x16D036, 20, 0, 0x06D646, 7 },  // InstKickOut 20 <- DN084 7
		{ 0, 0x16D036, 20, 0, 0x06D646, 8 },  // InstKickOut 20 <- DN084 8
		{ 0, 0x16D036, 20, 0, 0x06D646, 9 },  // InstKickOut 20 <- DN084 9
		{ 0, 0x16D036, 20, 0, 0x0DDFDB, 0 },  // InstKickOut 20 <- Min301 0
		{ 0, 0x16D036, 20, 0, 0x0DDFDB, 1 },  // InstKickOut 20 <- Min301 1
		{ 0, 0x16D036, 20, 0, 0x0DFB3C, 0 },  // InstKickOut 20 <- MinDestBoS 0
		{ 0, 0x16D036, 20, 0, 0x0FDC8C, 1 },  // InstKickOut 20 <- BoS303 1
		{ 0, 0x16D036, 20, 0, 0x0FDC8C, 2 },  // InstKickOut 20 <- BoS303 2
		{ 0, 0x16D036, 20, 0, 0x142FD3, 1 },  // InstKickOut 20 <- RR304 1
		{ 0, 0x16D036, 20, 0, 0x142FD3, 20 },  // InstKickOut 20 <- RR304 20
		{ 0, 0x16D036, 20, 0, 0x142FD3, 25 },  // InstKickOut 20 <- RR304 25
		{ 0, 0x16D036, 20, 0, 0x142FD3, 30 },  // InstKickOut 20 <- RR304 30
		{ 0, 0x16D036, 20, 0, 0x173ED9, 0 },  // InstKickOut 20 <- BoS304 0
		{ 0, 0x16D036, 20, 0, 0x173ED9, 1 },  // InstKickOut 20 <- BoS304 1
		{ 0, 0x16D036, 20, 0, 0x173ED9, 2 },  // InstKickOut 20 <- BoS304 2
		{ 0, 0x16D036, 20, 0, 0x174029, 0 },  // InstKickOut 20 <- Inst307Fight 0
		{ 0, 0x16D036, 20, 0, 0x174029, 1 },  // InstKickOut 20 <- Inst307Fight 1
		{ 0, 0x16D036, 20, 0, 0x174029, 2 },  // InstKickOut 20 <- Inst307Fight 2
		{ 0, 0x16D036, 20, 0, 0x174029, 3 },  // InstKickOut 20 <- Inst307Fight 3
		{ 0, 0x16D036, 20, 0, 0x174029, 4 },  // InstKickOut 20 <- Inst307Fight 4
		{ 0, 0x16D036, 20, 0, 0x174029, 5 },  // InstKickOut 20 <- Inst307Fight 5
		{ 0, 0x16D036, 20, 0, 0x174029, 6 },  // InstKickOut 20 <- Inst307Fight 6
		{ 0, 0x16D036, 20, 0, 0x174029, 7 },  // InstKickOut 20 <- Inst307Fight 7
		{ 0, 0x16D036, 20, 0, 0x174029, 8 },  // InstKickOut 20 <- Inst307Fight 8
		{ 0, 0x16D036, 200, 0, 0x0229EE, 2 },  // InstKickOut 200 <- MQ302 2
		{ 0, 0x16D036, 200, 0, 0x043275, 1 },  // InstKickOut 200 <- RR303 1
		{ 0, 0x16D036, 200, 0, 0x06D646, 2 },  // InstKickOut 200 <- DN084 2
		{ 0, 0x16D036, 200, 0, 0x06D646, 4 },  // InstKickOut 200 <- DN084 4
		{ 0, 0x16D036, 200, 0, 0x06D646, 6 },  // InstKickOut 200 <- DN084 6
		{ 0, 0x16D036, 200, 0, 0x06D646, 8 },  // InstKickOut 200 <- DN084 8
		{ 0, 0x16D036, 200, 0, 0x0DDFDB, 0 },  // InstKickOut 200 <- Min301 0
		{ 0, 0x16D036, 200, 0, 0x0DDFDB, 1 },  // InstKickOut 200 <- Min301 1
		{ 0, 0x16D036, 200, 0, 0x0DFB3C, 0 },  // InstKickOut 200 <- MinDestBoS 0
		{ 0, 0x16D036, 200, 0, 0x142FD3, 1 },  // InstKickOut 200 <- RR304 1
		{ 0, 0x16D036, 200, 0, 0x142FD3, 20 },  // InstKickOut 200 <- RR304 20
		{ 0, 0x16D036, 200, 0, 0x142FD3, 25 },  // InstKickOut 200 <- RR304 25
		{ 0, 0x16D036, 200, 0, 0x142FD3, 30 },  // InstKickOut 200 <- RR304 30
		{ 0, 0x16D036, 200, 0, 0x173ED9, 0 },  // InstKickOut 200 <- BoS304 0
		{ 0, 0x16D036, 200, 0, 0x173ED9, 1 },  // InstKickOut 200 <- BoS304 1
		{ 0, 0x16D036, 200, 0, 0x173ED9, 2 },  // InstKickOut 200 <- BoS304 2
		{ 0, 0x16D036, 200, 0, 0x174029, 0 },  // InstKickOut 200 <- Inst307Fight 0
		{ 0, 0x16D036, 200, 0, 0x174029, 1 },  // InstKickOut 200 <- Inst307Fight 1
		{ 0, 0x16D036, 200, 0, 0x174029, 2 },  // InstKickOut 200 <- Inst307Fight 2
		{ 0, 0x16D036, 200, 0, 0x174029, 3 },  // InstKickOut 200 <- Inst307Fight 3
		{ 0, 0x16D036, 200, 0, 0x174029, 4 },  // InstKickOut 200 <- Inst307Fight 4
		{ 0, 0x16D036, 200, 0, 0x174029, 5 },  // InstKickOut 200 <- Inst307Fight 5
		{ 0, 0x16D036, 200, 0, 0x174029, 6 },  // InstKickOut 200 <- Inst307Fight 6
		{ 0, 0x16D036, 200, 0, 0x174029, 7 },  // InstKickOut 200 <- Inst307Fight 7
		{ 0, 0x16D036, 200, 0, 0x174029, 8 },  // InstKickOut 200 <- Inst307Fight 8
		{ 0, 0x16FF04, 10, 0, 0x0229EE, 3 },  // BoSKickOut 10 <- MQ302 3
		{ 0, 0x16FF04, 10, 0, 0x02BF21, 1 },  // BoSKickOut 10 <- BoS201 1
		{ 0, 0x16FF04, 10, 0, 0x02BF21, 2 },  // BoSKickOut 10 <- BoS201 2
		{ 0, 0x16FF04, 10, 0, 0x02BF21, 3 },  // BoSKickOut 10 <- BoS201 3
		{ 0, 0x16FF04, 10, 0, 0x02BF21, 4 },  // BoSKickOut 10 <- BoS201 4
		{ 0, 0x16FF04, 10, 0, 0x04402C, 0 },  // BoSKickOut 10 <- BoSM02 0
		{ 0, 0x16FF04, 10, 0, 0x04402C, 1 },  // BoSKickOut 10 <- BoSM02 1
		{ 0, 0x16FF04, 10, 0, 0x04402C, 2 },  // BoSKickOut 10 <- BoSM02 2
		{ 0, 0x16FF04, 10, 0, 0x04402C, 3 },  // BoSKickOut 10 <- BoSM02 3
		{ 0, 0x16FF04, 10, 0, 0x04402C, 4 },  // BoSKickOut 10 <- BoSM02 4
		{ 0, 0x16FF04, 10, 0, 0x04402C, 5 },  // BoSKickOut 10 <- BoSM02 5
		{ 0, 0x16FF04, 10, 0, 0x04402C, 6 },  // BoSKickOut 10 <- BoSM02 6
		{ 0, 0x16FF04, 10, 0, 0x04402C, 7 },  // BoSKickOut 10 <- BoSM02 7
		{ 0, 0x16FF04, 10, 0, 0x04402C, 8 },  // BoSKickOut 10 <- BoSM02 8
		{ 0, 0x16FF04, 10, 0, 0x04402C, 9 },  // BoSKickOut 10 <- BoSM02 9
		{ 0, 0x16FF04, 10, 0, 0x0537FC, 0 },  // BoSKickOut 10 <- BoS201B 0
		{ 0, 0x16FF04, 10, 0, 0x0537FF, 1 },  // BoSKickOut 10 <- BoS202 1
		{ 0, 0x16FF04, 10, 0, 0x0537FF, 2 },  // BoSKickOut 10 <- BoS202 2
		{ 0, 0x16FF04, 10, 0, 0x06D646, 1 },  // BoSKickOut 10 <- DN084 1
		{ 0, 0x16FF04, 10, 0, 0x06D646, 3 },  // BoSKickOut 10 <- DN084 3
		{ 0, 0x16FF04, 10, 0, 0x06D646, 5 },  // BoSKickOut 10 <- DN084 5
		{ 0, 0x16FF04, 10, 0, 0x06D646, 7 },  // BoSKickOut 10 <- DN084 7
		{ 0, 0x16FF04, 10, 0, 0x06D646, 9 },  // BoSKickOut 10 <- DN084 9
		{ 0, 0x16FF04, 10, 0, 0x0ADCE5, 0 },  // BoSKickOut 10 <- BoSM04 0
		{ 0, 0x16FF04, 10, 0, 0x0ADCE5, 1 },  // BoSKickOut 10 <- BoSM04 1
		{ 0, 0x16FF04, 10, 0, 0x0ADCE5, 2 },  // BoSKickOut 10 <- BoSM04 2
		{ 0, 0x16FF04, 10, 0, 0x0ADCE5, 3 },  // BoSKickOut 10 <- BoSM04 3
		{ 0, 0x16FF04, 10, 0, 0x0ADCE5, 4 },  // BoSKickOut 10 <- BoSM04 4
		{ 0, 0x16FF04, 10, 0, 0x0B1D79, 0 },  // BoSKickOut 10 <- BoSM01 0
		{ 0, 0x16FF04, 10, 0, 0x0B1D79, 1 },  // BoSKickOut 10 <- BoSM01 1
		{ 0, 0x16FF04, 10, 0, 0x0B9F9D, 0 },  // BoSKickOut 10 <- BoS302 0
		{ 0, 0x16FF04, 10, 0, 0x0B9F9D, 1 },  // BoSKickOut 10 <- BoS302 1
		{ 0, 0x16FF04, 10, 0, 0x0B9F9D, 2 },  // BoSKickOut 10 <- BoS302 2
		{ 0, 0x16FF04, 10, 0, 0x0FDC8C, 0 },  // BoSKickOut 10 <- BoS303 0
		{ 0, 0x16FF04, 10, 0, 0x0FDC8C, 1 },  // BoSKickOut 10 <- BoS303 1
		{ 0, 0x16FF04, 10, 0, 0x0FDC8C, 2 },  // BoSKickOut 10 <- BoS303 2
		{ 0, 0x16FF04, 10, 0, 0x0FDC8C, 3 },  // BoSKickOut 10 <- BoS303 3
		{ 0, 0x16FF04, 10, 0, 0x107A1C, 0 },  // BoSKickOut 10 <- BoS302B 0
		{ 0, 0x16FF04, 10, 0, 0x10C64C, 10 },  // BoSKickOut 10 <- MQ302RR 10
		{ 0, 0x16FF04, 10, 0, 0x142EDC, 0 },  // BoSKickOut 10 <- BoSM00 0
		{ 0, 0x16FF04, 10, 0, 0x173ED9, 0 },  // BoSKickOut 10 <- BoS304 0
		{ 0, 0x16FF04, 10, 0, 0x173ED9, 1 },  // BoSKickOut 10 <- BoS304 1
		{ 0, 0x16FF04, 10, 0, 0x173ED9, 2 },  // BoSKickOut 10 <- BoS304 2
		{ 0, 0x16FF04, 20, 0, 0x043275, 1 },  // BoSKickOut 20 <- RR303 1
		{ 0, 0x16FF04, 20, 0, 0x06D646, 2 },  // BoSKickOut 20 <- DN084 2
		{ 0, 0x16FF04, 20, 0, 0x142FD3, 1 },  // BoSKickOut 20 <- RR304 1
		{ 0, 0x16FF04, 20, 0, 0x142FD3, 20 },  // BoSKickOut 20 <- RR304 20
		{ 0, 0x16FF04, 20, 0, 0x142FD3, 25 },  // BoSKickOut 20 <- RR304 25
		{ 0, 0x16FF04, 20, 0, 0x142FD3, 30 },  // BoSKickOut 20 <- RR304 30
		{ 0, 0x16FF04, 20, 0, 0x174029, 0 },  // BoSKickOut 20 <- Inst307Fight 0
		{ 0, 0x16FF04, 20, 0, 0x174029, 1 },  // BoSKickOut 20 <- Inst307Fight 1
		{ 0, 0x16FF04, 20, 0, 0x174029, 2 },  // BoSKickOut 20 <- Inst307Fight 2
		{ 0, 0x16FF04, 20, 0, 0x174029, 3 },  // BoSKickOut 20 <- Inst307Fight 3
		{ 0, 0x16FF04, 20, 0, 0x174029, 4 },  // BoSKickOut 20 <- Inst307Fight 4
		{ 0, 0x16FF04, 20, 0, 0x174029, 5 },  // BoSKickOut 20 <- Inst307Fight 5
		{ 0, 0x16FF04, 20, 0, 0x174029, 6 },  // BoSKickOut 20 <- Inst307Fight 6
		{ 0, 0x16FF04, 20, 0, 0x174029, 7 },  // BoSKickOut 20 <- Inst307Fight 7
		{ 0, 0x16FF04, 20, 0, 0x174029, 8 },  // BoSKickOut 20 <- Inst307Fight 8
		{ 0, 0x16FF04, 30, 0, 0x06D646, 2 },  // BoSKickOut 30 <- DN084 2
		{ 0, 0x16FF04, 30, 0, 0x06D646, 4 },  // BoSKickOut 30 <- DN084 4
		{ 0, 0x16FF04, 30, 0, 0x06D646, 6 },  // BoSKickOut 30 <- DN084 6
		{ 0, 0x16FF04, 30, 0, 0x06D646, 8 },  // BoSKickOut 30 <- DN084 8
		{ 0, 0x16FF04, 255, 0, 0x043275, 1 },  // BoSKickOut 255 <- RR303 1
		{ 0, 0x16FF04, 255, 0, 0x06D646, 2 },  // BoSKickOut 255 <- DN084 2
		{ 0, 0x16FF04, 255, 0, 0x06D646, 4 },  // BoSKickOut 255 <- DN084 4
		{ 0, 0x16FF04, 255, 0, 0x06D646, 6 },  // BoSKickOut 255 <- DN084 6
		{ 0, 0x16FF04, 255, 0, 0x06D646, 8 },  // BoSKickOut 255 <- DN084 8
		{ 0, 0x16FF04, 255, 0, 0x142FD3, 1 },  // BoSKickOut 255 <- RR304 1
		{ 0, 0x16FF04, 255, 0, 0x142FD3, 20 },  // BoSKickOut 255 <- RR304 20
		{ 0, 0x16FF04, 255, 0, 0x142FD3, 25 },  // BoSKickOut 255 <- RR304 25
		{ 0, 0x16FF04, 255, 0, 0x142FD3, 30 },  // BoSKickOut 255 <- RR304 30
		{ 0, 0x16FF04, 255, 0, 0x174029, 0 },  // BoSKickOut 255 <- Inst307Fight 0
		{ 0, 0x16FF04, 255, 0, 0x174029, 1 },  // BoSKickOut 255 <- Inst307Fight 1
		{ 0, 0x16FF04, 255, 0, 0x174029, 2 },  // BoSKickOut 255 <- Inst307Fight 2
		{ 0, 0x16FF04, 255, 0, 0x174029, 3 },  // BoSKickOut 255 <- Inst307Fight 3
		{ 0, 0x16FF04, 255, 0, 0x174029, 4 },  // BoSKickOut 255 <- Inst307Fight 4
		{ 0, 0x16FF04, 255, 0, 0x174029, 5 },  // BoSKickOut 255 <- Inst307Fight 5
		{ 0, 0x16FF04, 255, 0, 0x174029, 6 },  // BoSKickOut 255 <- Inst307Fight 6
		{ 0, 0x16FF04, 255, 0, 0x174029, 7 },  // BoSKickOut 255 <- Inst307Fight 7
		{ 0, 0x16FF04, 255, 0, 0x174029, 8 },  // BoSKickOut 255 <- Inst307Fight 8
		{ 0, 0x173ED9, 10, 0, 0x173ED9, 0 },  // BoS304 10 <- BoS304 0
		{ 0, 0x173ED9, 10, 0, 0x173ED9, 1 },  // BoS304 10 <- BoS304 1
		{ 0, 0x173ED9, 10, 0, 0x173ED9, 2 },  // BoS304 10 <- BoS304 2
		{ 0, 0x173ED9, 20, 0, 0x0FDC8C, 0 },  // BoS304 20 <- BoS303 0
		{ 0, 0x173ED9, 20, 0, 0x0FDC8C, 1 },  // BoS304 20 <- BoS303 1
		{ 0, 0x173ED9, 20, 0, 0x0FDC8C, 2 },  // BoS304 20 <- BoS303 2
		{ 0, 0x173ED9, 20, 0, 0x0FDC8C, 3 },  // BoS304 20 <- BoS303 3
		{ 0, 0x173ED9, 20, 0, 0x173ED9, 0 },  // BoS304 20 <- BoS304 0
		{ 0, 0x173ED9, 20, 0, 0x173ED9, 1 },  // BoS304 20 <- BoS304 1
		{ 0, 0x173ED9, 20, 0, 0x173ED9, 2 },  // BoS304 20 <- BoS304 2
		{ 0, 0x173ED9, 25, 0, 0x173ED9, 1 },  // BoS304 25 <- BoS304 1
		{ 0, 0x173ED9, 25, 0, 0x173ED9, 2 },  // BoS304 25 <- BoS304 2
		{ 0, 0x173ED9, 30, 0, 0x173ED9, 1 },  // BoS304 30 <- BoS304 1
		{ 0, 0x173ED9, 30, 0, 0x173ED9, 2 },  // BoS304 30 <- BoS304 2
		{ 0, 0x173ED9, 40, 0, 0x173ED9, 2 },  // BoS304 40 <- BoS304 2
		{ 0, 0x173ED9, 45, 0, 0x173ED9, 2 },  // BoS304 45 <- BoS304 2
		{ 0, 0x173ED9, 50, 0, 0x173ED9, 2 },  // BoS304 50 <- BoS304 2
		{ 0, 0x173ED9, 55, 0, 0x173ED9, 2 },  // BoS304 55 <- BoS304 2
		{ 0, 0x173ED9, 59, 0, 0x0229EE, 2 },  // BoS304 59 <- MQ302 2
		{ 0, 0x173ED9, 59, 0, 0x043275, 1 },  // BoS304 59 <- RR303 1
		{ 0, 0x173ED9, 59, 0, 0x06D646, 2 },  // BoS304 59 <- DN084 2
		{ 0, 0x173ED9, 59, 0, 0x06D646, 4 },  // BoS304 59 <- DN084 4
		{ 0, 0x173ED9, 59, 0, 0x06D646, 6 },  // BoS304 59 <- DN084 6
		{ 0, 0x173ED9, 59, 0, 0x06D646, 8 },  // BoS304 59 <- DN084 8
		{ 0, 0x173ED9, 59, 0, 0x142FD3, 1 },  // BoS304 59 <- RR304 1
		{ 0, 0x173ED9, 59, 0, 0x142FD3, 20 },  // BoS304 59 <- RR304 20
		{ 0, 0x173ED9, 59, 0, 0x142FD3, 25 },  // BoS304 59 <- RR304 25
		{ 0, 0x173ED9, 59, 0, 0x142FD3, 30 },  // BoS304 59 <- RR304 30
		{ 0, 0x173ED9, 59, 0, 0x174029, 0 },  // BoS304 59 <- Inst307Fight 0
		{ 0, 0x173ED9, 59, 0, 0x174029, 1 },  // BoS304 59 <- Inst307Fight 1
		{ 0, 0x173ED9, 59, 0, 0x174029, 2 },  // BoS304 59 <- Inst307Fight 2
		{ 0, 0x173ED9, 59, 0, 0x174029, 3 },  // BoS304 59 <- Inst307Fight 3
		{ 0, 0x173ED9, 59, 0, 0x174029, 4 },  // BoS304 59 <- Inst307Fight 4
		{ 0, 0x173ED9, 59, 0, 0x174029, 5 },  // BoS304 59 <- Inst307Fight 5
		{ 0, 0x173ED9, 59, 0, 0x174029, 6 },  // BoS304 59 <- Inst307Fight 6
		{ 0, 0x173ED9, 59, 0, 0x174029, 7 },  // BoS304 59 <- Inst307Fight 7
		{ 0, 0x173ED9, 59, 0, 0x174029, 8 },  // BoS304 59 <- Inst307Fight 8
		{ 0, 0x173ED9, 355, 0, 0x0229EE, 2 },  // BoS304 355 <- MQ302 2
		{ 0, 0x173ED9, 355, 0, 0x043275, 1 },  // BoS304 355 <- RR303 1
		{ 0, 0x173ED9, 355, 0, 0x06D646, 2 },  // BoS304 355 <- DN084 2
		{ 0, 0x173ED9, 355, 0, 0x06D646, 4 },  // BoS304 355 <- DN084 4
		{ 0, 0x173ED9, 355, 0, 0x06D646, 6 },  // BoS304 355 <- DN084 6
		{ 0, 0x173ED9, 355, 0, 0x06D646, 8 },  // BoS304 355 <- DN084 8
		{ 0, 0x173ED9, 355, 0, 0x142FD3, 1 },  // BoS304 355 <- RR304 1
		{ 0, 0x173ED9, 355, 0, 0x142FD3, 20 },  // BoS304 355 <- RR304 20
		{ 0, 0x173ED9, 355, 0, 0x142FD3, 25 },  // BoS304 355 <- RR304 25
		{ 0, 0x173ED9, 355, 0, 0x142FD3, 30 },  // BoS304 355 <- RR304 30
		{ 0, 0x173ED9, 355, 0, 0x174029, 0 },  // BoS304 355 <- Inst307Fight 0
		{ 0, 0x173ED9, 355, 0, 0x174029, 1 },  // BoS304 355 <- Inst307Fight 1
		{ 0, 0x173ED9, 355, 0, 0x174029, 2 },  // BoS304 355 <- Inst307Fight 2
		{ 0, 0x173ED9, 355, 0, 0x174029, 3 },  // BoS304 355 <- Inst307Fight 3
		{ 0, 0x173ED9, 355, 0, 0x174029, 4 },  // BoS304 355 <- Inst307Fight 4
		{ 0, 0x173ED9, 355, 0, 0x174029, 5 },  // BoS304 355 <- Inst307Fight 5
		{ 0, 0x173ED9, 355, 0, 0x174029, 6 },  // BoS304 355 <- Inst307Fight 6
		{ 0, 0x173ED9, 355, 0, 0x174029, 7 },  // BoS304 355 <- Inst307Fight 7
		{ 0, 0x173ED9, 355, 0, 0x174029, 8 },  // BoS304 355 <- Inst307Fight 8
		{ 0, 0x174029, 10, 0, 0x174029, 0 },  // Inst307Fight 10 <- Inst307Fight 0
		{ 0, 0x174029, 10, 0, 0x174029, 1 },  // Inst307Fight 10 <- Inst307Fight 1
		{ 0, 0x174029, 10, 0, 0x174029, 2 },  // Inst307Fight 10 <- Inst307Fight 2
		{ 0, 0x174029, 10, 0, 0x174029, 3 },  // Inst307Fight 10 <- Inst307Fight 3
		{ 0, 0x174029, 10, 0, 0x174029, 4 },  // Inst307Fight 10 <- Inst307Fight 4
		{ 0, 0x174029, 10, 0, 0x174029, 5 },  // Inst307Fight 10 <- Inst307Fight 5
		{ 0, 0x174029, 10, 0, 0x174029, 6 },  // Inst307Fight 10 <- Inst307Fight 6
		{ 0, 0x174029, 10, 0, 0x174029, 7 },  // Inst307Fight 10 <- Inst307Fight 7
		{ 0, 0x174029, 10, 0, 0x174029, 8 },  // Inst307Fight 10 <- Inst307Fight 8
		{ 0, 0x174029, 100, 0, 0x174029, 6 },  // Inst307Fight 100 <- Inst307Fight 6
		{ 0, 0x174029, 100, 0, 0x174029, 7 },  // Inst307Fight 100 <- Inst307Fight 7
		{ 0, 0x174029, 110, 0, 0x174029, 6 },  // Inst307Fight 110 <- Inst307Fight 6
		{ 0, 0x174029, 110, 0, 0x174029, 7 },  // Inst307Fight 110 <- Inst307Fight 7
		{ 0, 0x174029, 120, 0, 0x174029, 6 },  // Inst307Fight 120 <- Inst307Fight 6
		{ 0, 0x174029, 120, 0, 0x174029, 7 },  // Inst307Fight 120 <- Inst307Fight 7
		{ 0, 0x174029, 130, 0, 0x174029, 6 },  // Inst307Fight 130 <- Inst307Fight 6
		{ 0, 0x174029, 130, 0, 0x174029, 7 },  // Inst307Fight 130 <- Inst307Fight 7
		{ 0, 0x174029, 200, 0, 0x174029, 6 },  // Inst307Fight 200 <- Inst307Fight 6
		{ 0, 0x174029, 200, 0, 0x174029, 7 },  // Inst307Fight 200 <- Inst307Fight 7
		{ 0, 0x174029, 250, 0, 0x174029, 0 },  // Inst307Fight 250 <- Inst307Fight 0
		{ 0, 0x174029, 250, 0, 0x174029, 1 },  // Inst307Fight 250 <- Inst307Fight 1
		{ 0, 0x174029, 250, 0, 0x174029, 2 },  // Inst307Fight 250 <- Inst307Fight 2
		{ 0, 0x174029, 250, 0, 0x174029, 3 },  // Inst307Fight 250 <- Inst307Fight 3
		{ 0, 0x174029, 250, 0, 0x174029, 4 },  // Inst307Fight 250 <- Inst307Fight 4
		{ 0, 0x174029, 250, 0, 0x174029, 5 },  // Inst307Fight 250 <- Inst307Fight 5
		{ 0, 0x174029, 250, 0, 0x174029, 6 },  // Inst307Fight 250 <- Inst307Fight 6
		{ 0, 0x174029, 250, 0, 0x174029, 7 },  // Inst307Fight 250 <- Inst307Fight 7
		{ 0, 0x174029, 250, 0, 0x174029, 8 },  // Inst307Fight 250 <- Inst307Fight 8
		{ 0, 0x175F1D, 10, 0, 0x174029, 0 },  // Inst307FightVertibirds 10 <- Inst307Fight 0
		{ 0, 0x175F1D, 10, 0, 0x174029, 1 },  // Inst307FightVertibirds 10 <- Inst307Fight 1
		{ 0, 0x175F1D, 10, 0, 0x174029, 2 },  // Inst307FightVertibirds 10 <- Inst307Fight 2
		{ 0, 0x175F1D, 10, 0, 0x174029, 3 },  // Inst307FightVertibirds 10 <- Inst307Fight 3
		{ 0, 0x175F1D, 10, 0, 0x174029, 4 },  // Inst307FightVertibirds 10 <- Inst307Fight 4
		{ 0, 0x175F1D, 10, 0, 0x174029, 5 },  // Inst307FightVertibirds 10 <- Inst307Fight 5
		{ 0, 0x175F1D, 10, 0, 0x174029, 6 },  // Inst307FightVertibirds 10 <- Inst307Fight 6
		{ 0, 0x175F1D, 10, 0, 0x174029, 7 },  // Inst307FightVertibirds 10 <- Inst307Fight 7
		{ 0, 0x175F1D, 10, 0, 0x174029, 8 },  // Inst307FightVertibirds 10 <- Inst307Fight 8
		{ 0, 0x175F1D, 20, 0, 0x174029, 0 },  // Inst307FightVertibirds 20 <- Inst307Fight 0
		{ 0, 0x175F1D, 20, 0, 0x174029, 1 },  // Inst307FightVertibirds 20 <- Inst307Fight 1
		{ 0, 0x175F1D, 20, 0, 0x174029, 2 },  // Inst307FightVertibirds 20 <- Inst307Fight 2
		{ 0, 0x175F1D, 20, 0, 0x174029, 3 },  // Inst307FightVertibirds 20 <- Inst307Fight 3
		{ 0, 0x175F1D, 20, 0, 0x174029, 4 },  // Inst307FightVertibirds 20 <- Inst307Fight 4
		{ 0, 0x175F1D, 20, 0, 0x174029, 5 },  // Inst307FightVertibirds 20 <- Inst307Fight 5
		{ 0, 0x175F1D, 20, 0, 0x174029, 6 },  // Inst307FightVertibirds 20 <- Inst307Fight 6
		{ 0, 0x175F1D, 20, 0, 0x174029, 7 },  // Inst307FightVertibirds 20 <- Inst307Fight 7
		{ 0, 0x175F1D, 20, 0, 0x174029, 8 },  // Inst307FightVertibirds 20 <- Inst307Fight 8
		{ 0, 0x175F1D, 29, 0, 0x174029, 0 },  // Inst307FightVertibirds 29 <- Inst307Fight 0
		{ 0, 0x175F1D, 29, 0, 0x174029, 1 },  // Inst307FightVertibirds 29 <- Inst307Fight 1
		{ 0, 0x175F1D, 29, 0, 0x174029, 2 },  // Inst307FightVertibirds 29 <- Inst307Fight 2
		{ 0, 0x175F1D, 29, 0, 0x174029, 3 },  // Inst307FightVertibirds 29 <- Inst307Fight 3
		{ 0, 0x175F1D, 29, 0, 0x174029, 4 },  // Inst307FightVertibirds 29 <- Inst307Fight 4
		{ 0, 0x175F1D, 29, 0, 0x174029, 5 },  // Inst307FightVertibirds 29 <- Inst307Fight 5
		{ 0, 0x175F1D, 29, 0, 0x174029, 6 },  // Inst307FightVertibirds 29 <- Inst307Fight 6
		{ 0, 0x175F1D, 29, 0, 0x174029, 7 },  // Inst307FightVertibirds 29 <- Inst307Fight 7
		{ 0, 0x175F1D, 29, 0, 0x174029, 8 },  // Inst307FightVertibirds 29 <- Inst307Fight 8
		{ 0, 0x175F1D, 30, 0, 0x174029, 0 },  // Inst307FightVertibirds 30 <- Inst307Fight 0
		{ 0, 0x175F1D, 30, 0, 0x174029, 1 },  // Inst307FightVertibirds 30 <- Inst307Fight 1
		{ 0, 0x175F1D, 30, 0, 0x174029, 2 },  // Inst307FightVertibirds 30 <- Inst307Fight 2
		{ 0, 0x175F1D, 30, 0, 0x174029, 3 },  // Inst307FightVertibirds 30 <- Inst307Fight 3
		{ 0, 0x175F1D, 30, 0, 0x174029, 4 },  // Inst307FightVertibirds 30 <- Inst307Fight 4
		{ 0, 0x175F1D, 30, 0, 0x174029, 5 },  // Inst307FightVertibirds 30 <- Inst307Fight 5
		{ 0, 0x175F1D, 30, 0, 0x174029, 6 },  // Inst307FightVertibirds 30 <- Inst307Fight 6
		{ 0, 0x175F1D, 30, 0, 0x174029, 7 },  // Inst307FightVertibirds 30 <- Inst307Fight 7
		{ 0, 0x175F1D, 30, 0, 0x174029, 8 },  // Inst307FightVertibirds 30 <- Inst307Fight 8
		{ 0, 0x175F1D, 39, 0, 0x174029, 6 },  // Inst307FightVertibirds 39 <- Inst307Fight 6
		{ 0, 0x175F1D, 39, 0, 0x174029, 7 },  // Inst307FightVertibirds 39 <- Inst307Fight 7
		{ 0, 0x175F1D, 50, 0, 0x174029, 6 },  // Inst307FightVertibirds 50 <- Inst307Fight 6
		{ 0, 0x175F1D, 50, 0, 0x174029, 7 },  // Inst307FightVertibirds 50 <- Inst307Fight 7
		{ 0, 0x175F1D, 70, 0, 0x174029, 6 },  // Inst307FightVertibirds 70 <- Inst307Fight 6
		{ 0, 0x175F1D, 70, 0, 0x174029, 7 },  // Inst307FightVertibirds 70 <- Inst307Fight 7
		{ 0, 0x176E24, 10, 0, 0x173ED9, 2 },  // DNPrime_BoS304 10 <- BoS304 2
		{ 0, 0x176E24, 15, 0, 0x173ED9, 2 },  // DNPrime_BoS304 15 <- BoS304 2
		{ 0, 0x176E24, 1000, 0, 0x0229EE, 2 },  // DNPrime_BoS304 1000 <- MQ302 2
		{ 0, 0x17BEC6, 10, 0, 0x0FDC8C, 0 },  // BoS304Vertibird 10 <- BoS303 0
		{ 0, 0x17BEC6, 10, 0, 0x0FDC8C, 1 },  // BoS304Vertibird 10 <- BoS303 1
		{ 0, 0x17BEC6, 10, 0, 0x0FDC8C, 2 },  // BoS304Vertibird 10 <- BoS303 2
		{ 0, 0x17BEC6, 10, 0, 0x0FDC8C, 3 },  // BoS304Vertibird 10 <- BoS303 3
		{ 0, 0x17BEC6, 10, 0, 0x173ED9, 0 },  // BoS304Vertibird 10 <- BoS304 0
		{ 0, 0x17BEC6, 10, 0, 0x173ED9, 1 },  // BoS304Vertibird 10 <- BoS304 1
		{ 0, 0x17BEC6, 10, 0, 0x173ED9, 2 },  // BoS304Vertibird 10 <- BoS304 2
		{ 0, 0x17BEC6, 20, 0, 0x173ED9, 1 },  // BoS304Vertibird 20 <- BoS304 1
		{ 0, 0x17BEC6, 20, 0, 0x173ED9, 2 },  // BoS304Vertibird 20 <- BoS304 2
		{ 0, 0x17BEC6, 30, 0, 0x173ED9, 2 },  // BoS304Vertibird 30 <- BoS304 2
		{ 0, 0x17BEC6, 255, 0, 0x0229EE, 2 },  // BoS304Vertibird 255 <- MQ302 2
		{ 0, 0x1826BF, 255, 0, 0x02BF20, 0 },  // BoS000 255 <- BoS200 0
		{ 0, 0x1826BF, 255, 0, 0x02BF21, 1 },  // BoS000 255 <- BoS201 1
		{ 0, 0x1826BF, 255, 0, 0x02BF21, 2 },  // BoS000 255 <- BoS201 2
		{ 0, 0x1826BF, 255, 0, 0x02BF21, 3 },  // BoS000 255 <- BoS201 3
		{ 0, 0x1826BF, 255, 0, 0x02BF21, 4 },  // BoS000 255 <- BoS201 4
		{ 0, 0x1826BF, 255, 0, 0x04402C, 0 },  // BoS000 255 <- BoSM02 0
		{ 0, 0x1826BF, 255, 0, 0x04402C, 1 },  // BoS000 255 <- BoSM02 1
		{ 0, 0x1826BF, 255, 0, 0x04402C, 2 },  // BoS000 255 <- BoSM02 2
		{ 0, 0x1826BF, 255, 0, 0x04402C, 3 },  // BoS000 255 <- BoSM02 3
		{ 0, 0x1826BF, 255, 0, 0x04402C, 4 },  // BoS000 255 <- BoSM02 4
		{ 0, 0x1826BF, 255, 0, 0x04402C, 5 },  // BoS000 255 <- BoSM02 5
		{ 0, 0x1826BF, 255, 0, 0x04402C, 6 },  // BoS000 255 <- BoSM02 6
		{ 0, 0x1826BF, 255, 0, 0x04402C, 7 },  // BoS000 255 <- BoSM02 7
		{ 0, 0x1826BF, 255, 0, 0x04402C, 8 },  // BoS000 255 <- BoSM02 8
		{ 0, 0x1826BF, 255, 0, 0x04402C, 9 },  // BoS000 255 <- BoSM02 9
		{ 0, 0x1826BF, 255, 0, 0x0537FC, 0 },  // BoS000 255 <- BoS201B 0
		{ 0, 0x1826BF, 255, 0, 0x0537FF, 1 },  // BoS000 255 <- BoS202 1
		{ 0, 0x1826BF, 255, 0, 0x0537FF, 2 },  // BoS000 255 <- BoS202 2
		{ 0, 0x1826BF, 255, 0, 0x05DDAB, 0 },  // BoS000 255 <- BoS100 0
		{ 0, 0x1826BF, 255, 0, 0x06F5C1, 0 },  // BoS000 255 <- BoS101 0
		{ 0, 0x1826BF, 255, 0, 0x06F5C1, 1 },  // BoS000 255 <- BoS101 1
		{ 0, 0x1826BF, 255, 0, 0x06F5C1, 2 },  // BoS000 255 <- BoS101 2
		{ 0, 0x1826BF, 255, 0, 0x0ADCE5, 0 },  // BoS000 255 <- BoSM04 0
		{ 0, 0x1826BF, 255, 0, 0x0ADCE5, 1 },  // BoS000 255 <- BoSM04 1
		{ 0, 0x1826BF, 255, 0, 0x0ADCE5, 2 },  // BoS000 255 <- BoSM04 2
		{ 0, 0x1826BF, 255, 0, 0x0ADCE5, 3 },  // BoS000 255 <- BoSM04 3
		{ 0, 0x1826BF, 255, 0, 0x0ADCE5, 4 },  // BoS000 255 <- BoSM04 4
		{ 0, 0x1826BF, 255, 0, 0x0B1D79, 0 },  // BoS000 255 <- BoSM01 0
		{ 0, 0x1826BF, 255, 0, 0x0B1D79, 1 },  // BoS000 255 <- BoSM01 1
		{ 0, 0x1826BF, 255, 0, 0x0B9F9D, 0 },  // BoS000 255 <- BoS302 0
		{ 0, 0x1826BF, 255, 0, 0x0B9F9D, 1 },  // BoS000 255 <- BoS302 1
		{ 0, 0x1826BF, 255, 0, 0x0B9F9D, 2 },  // BoS000 255 <- BoS302 2
		{ 0, 0x1826BF, 255, 0, 0x0FDC8C, 0 },  // BoS000 255 <- BoS303 0
		{ 0, 0x1826BF, 255, 0, 0x0FDC8C, 1 },  // BoS000 255 <- BoS303 1
		{ 0, 0x1826BF, 255, 0, 0x0FDC8C, 2 },  // BoS000 255 <- BoS303 2
		{ 0, 0x1826BF, 255, 0, 0x0FDC8C, 3 },  // BoS000 255 <- BoS303 3
		{ 0, 0x1826BF, 255, 0, 0x107A1C, 0 },  // BoS000 255 <- BoS302B 0
		{ 0, 0x1826BF, 255, 0, 0x142EDC, 0 },  // BoS000 255 <- BoSM00 0
		{ 0, 0x1826BF, 255, 0, 0x173ED9, 0 },  // BoS000 255 <- BoS304 0
		{ 0, 0x1826BF, 255, 0, 0x173ED9, 1 },  // BoS000 255 <- BoS304 1
		{ 0, 0x1826BF, 255, 0, 0x173ED9, 2 },  // BoS000 255 <- BoS304 2
		{ 0, 0x1826BF, 355, 0, 0x0229EE, 2 },  // BoS000 355 <- MQ302 2
		{ 0, 0x1826BF, 355, 0, 0x043275, 1 },  // BoS000 355 <- RR303 1
		{ 0, 0x1826BF, 355, 0, 0x06D646, 2 },  // BoS000 355 <- DN084 2
		{ 0, 0x1826BF, 355, 0, 0x06D646, 4 },  // BoS000 355 <- DN084 4
		{ 0, 0x1826BF, 355, 0, 0x06D646, 6 },  // BoS000 355 <- DN084 6
		{ 0, 0x1826BF, 355, 0, 0x06D646, 8 },  // BoS000 355 <- DN084 8
		{ 0, 0x1826BF, 355, 0, 0x142FD3, 1 },  // BoS000 355 <- RR304 1
		{ 0, 0x1826BF, 355, 0, 0x142FD3, 20 },  // BoS000 355 <- RR304 20
		{ 0, 0x1826BF, 355, 0, 0x142FD3, 25 },  // BoS000 355 <- RR304 25
		{ 0, 0x1826BF, 355, 0, 0x142FD3, 30 },  // BoS000 355 <- RR304 30
		{ 0, 0x1826BF, 355, 0, 0x174029, 0 },  // BoS000 355 <- Inst307Fight 0
		{ 0, 0x1826BF, 355, 0, 0x174029, 1 },  // BoS000 355 <- Inst307Fight 1
		{ 0, 0x1826BF, 355, 0, 0x174029, 2 },  // BoS000 355 <- Inst307Fight 2
		{ 0, 0x1826BF, 355, 0, 0x174029, 3 },  // BoS000 355 <- Inst307Fight 3
		{ 0, 0x1826BF, 355, 0, 0x174029, 4 },  // BoS000 355 <- Inst307Fight 4
		{ 0, 0x1826BF, 355, 0, 0x174029, 5 },  // BoS000 355 <- Inst307Fight 5
		{ 0, 0x1826BF, 355, 0, 0x174029, 6 },  // BoS000 355 <- Inst307Fight 6
		{ 0, 0x1826BF, 355, 0, 0x174029, 7 },  // BoS000 355 <- Inst307Fight 7
		{ 0, 0x1826BF, 355, 0, 0x174029, 8 },  // BoS000 355 <- Inst307Fight 8
		{ 0, 0x182EAE, 10, 0, 0x182EAE, 0 },  // BoS305 10 <- BoS305 0
		{ 0, 0x182EAE, 355, 0, 0x043275, 1 },  // BoS305 355 <- RR303 1
		{ 0, 0x182EAE, 355, 0, 0x06D646, 2 },  // BoS305 355 <- DN084 2
		{ 0, 0x182EAE, 355, 0, 0x06D646, 4 },  // BoS305 355 <- DN084 4
		{ 0, 0x182EAE, 355, 0, 0x06D646, 6 },  // BoS305 355 <- DN084 6
		{ 0, 0x182EAE, 355, 0, 0x06D646, 8 },  // BoS305 355 <- DN084 8
		{ 0, 0x182EAE, 355, 0, 0x142FD3, 1 },  // BoS305 355 <- RR304 1
		{ 0, 0x182EAE, 355, 0, 0x142FD3, 20 },  // BoS305 355 <- RR304 20
		{ 0, 0x182EAE, 355, 0, 0x142FD3, 25 },  // BoS305 355 <- RR304 25
		{ 0, 0x182EAE, 355, 0, 0x142FD3, 30 },  // BoS305 355 <- RR304 30
		{ 0, 0x182EAE, 355, 0, 0x174029, 0 },  // BoS305 355 <- Inst307Fight 0
		{ 0, 0x182EAE, 355, 0, 0x174029, 1 },  // BoS305 355 <- Inst307Fight 1
		{ 0, 0x182EAE, 355, 0, 0x174029, 2 },  // BoS305 355 <- Inst307Fight 2
		{ 0, 0x182EAE, 355, 0, 0x174029, 3 },  // BoS305 355 <- Inst307Fight 3
		{ 0, 0x182EAE, 355, 0, 0x174029, 4 },  // BoS305 355 <- Inst307Fight 4
		{ 0, 0x182EAE, 355, 0, 0x174029, 5 },  // BoS305 355 <- Inst307Fight 5
		{ 0, 0x182EAE, 355, 0, 0x174029, 6 },  // BoS305 355 <- Inst307Fight 6
		{ 0, 0x182EAE, 355, 0, 0x174029, 7 },  // BoS305 355 <- Inst307Fight 7
		{ 0, 0x182EAE, 355, 0, 0x174029, 8 },  // BoS305 355 <- Inst307Fight 8
		{ 0, 0x1851A0, 10, 0, 0x02BF21, 1 },  // BoSEnable 10 <- BoS201 1
		{ 0, 0x1851A0, 10, 0, 0x02BF21, 2 },  // BoSEnable 10 <- BoS201 2
		{ 0, 0x1851A0, 10, 0, 0x02BF21, 3 },  // BoSEnable 10 <- BoS201 3
		{ 0, 0x1851A0, 10, 0, 0x02BF21, 4 },  // BoSEnable 10 <- BoS201 4
		{ 0, 0x1851A0, 10, 0, 0x04402C, 0 },  // BoSEnable 10 <- BoSM02 0
		{ 0, 0x1851A0, 10, 0, 0x04402C, 1 },  // BoSEnable 10 <- BoSM02 1
		{ 0, 0x1851A0, 10, 0, 0x04402C, 2 },  // BoSEnable 10 <- BoSM02 2
		{ 0, 0x1851A0, 10, 0, 0x04402C, 3 },  // BoSEnable 10 <- BoSM02 3
		{ 0, 0x1851A0, 10, 0, 0x04402C, 4 },  // BoSEnable 10 <- BoSM02 4
		{ 0, 0x1851A0, 10, 0, 0x04402C, 5 },  // BoSEnable 10 <- BoSM02 5
		{ 0, 0x1851A0, 10, 0, 0x04402C, 6 },  // BoSEnable 10 <- BoSM02 6
		{ 0, 0x1851A0, 10, 0, 0x04402C, 7 },  // BoSEnable 10 <- BoSM02 7
		{ 0, 0x1851A0, 10, 0, 0x04402C, 8 },  // BoSEnable 10 <- BoSM02 8
		{ 0, 0x1851A0, 10, 0, 0x04402C, 9 },  // BoSEnable 10 <- BoSM02 9
		{ 0, 0x1851A0, 10, 0, 0x0537FC, 0 },  // BoSEnable 10 <- BoS201B 0
		{ 0, 0x1851A0, 10, 0, 0x0537FF, 1 },  // BoSEnable 10 <- BoS202 1
		{ 0, 0x1851A0, 10, 0, 0x0537FF, 2 },  // BoSEnable 10 <- BoS202 2
		{ 0, 0x1851A0, 10, 0, 0x0ADCE5, 0 },  // BoSEnable 10 <- BoSM04 0
		{ 0, 0x1851A0, 10, 0, 0x0ADCE5, 1 },  // BoSEnable 10 <- BoSM04 1
		{ 0, 0x1851A0, 10, 0, 0x0ADCE5, 2 },  // BoSEnable 10 <- BoSM04 2
		{ 0, 0x1851A0, 10, 0, 0x0ADCE5, 3 },  // BoSEnable 10 <- BoSM04 3
		{ 0, 0x1851A0, 10, 0, 0x0ADCE5, 4 },  // BoSEnable 10 <- BoSM04 4
		{ 0, 0x1851A0, 10, 0, 0x0B1D79, 1 },  // BoSEnable 10 <- BoSM01 1
		{ 0, 0x1851A0, 10, 0, 0x0B9F9D, 0 },  // BoSEnable 10 <- BoS302 0
		{ 0, 0x1851A0, 10, 0, 0x0B9F9D, 1 },  // BoSEnable 10 <- BoS302 1
		{ 0, 0x1851A0, 10, 0, 0x0B9F9D, 2 },  // BoSEnable 10 <- BoS302 2
		{ 0, 0x1851A0, 10, 0, 0x0FDC8C, 0 },  // BoSEnable 10 <- BoS303 0
		{ 0, 0x1851A0, 10, 0, 0x0FDC8C, 1 },  // BoSEnable 10 <- BoS303 1
		{ 0, 0x1851A0, 10, 0, 0x0FDC8C, 2 },  // BoSEnable 10 <- BoS303 2
		{ 0, 0x1851A0, 10, 0, 0x0FDC8C, 3 },  // BoSEnable 10 <- BoS303 3
		{ 0, 0x1851A0, 10, 0, 0x107A1C, 0 },  // BoSEnable 10 <- BoS302B 0
		{ 0, 0x1851A0, 10, 0, 0x142EDC, 0 },  // BoSEnable 10 <- BoSM00 0
		{ 0, 0x1851A0, 10, 0, 0x142FD3, 1 },  // BoSEnable 10 <- RR304 1
		{ 0, 0x1851A0, 10, 0, 0x142FD3, 20 },  // BoSEnable 10 <- RR304 20
		{ 0, 0x1851A0, 10, 0, 0x142FD3, 25 },  // BoSEnable 10 <- RR304 25
		{ 0, 0x1851A0, 10, 0, 0x142FD3, 30 },  // BoSEnable 10 <- RR304 30
		{ 0, 0x1851A0, 10, 0, 0x173ED9, 0 },  // BoSEnable 10 <- BoS304 0
		{ 0, 0x1851A0, 10, 0, 0x173ED9, 1 },  // BoSEnable 10 <- BoS304 1
		{ 0, 0x1851A0, 10, 0, 0x173ED9, 2 },  // BoSEnable 10 <- BoS304 2
		{ 0, 0x1851A0, 10, 0, 0x174029, 0 },  // BoSEnable 10 <- Inst307Fight 0
		{ 0, 0x1851A0, 10, 0, 0x174029, 1 },  // BoSEnable 10 <- Inst307Fight 1
		{ 0, 0x1851A0, 10, 0, 0x174029, 2 },  // BoSEnable 10 <- Inst307Fight 2
		{ 0, 0x1851A0, 10, 0, 0x174029, 3 },  // BoSEnable 10 <- Inst307Fight 3
		{ 0, 0x1851A0, 10, 0, 0x174029, 4 },  // BoSEnable 10 <- Inst307Fight 4
		{ 0, 0x1851A0, 10, 0, 0x174029, 5 },  // BoSEnable 10 <- Inst307Fight 5
		{ 0, 0x1851A0, 10, 0, 0x174029, 6 },  // BoSEnable 10 <- Inst307Fight 6
		{ 0, 0x1851A0, 10, 0, 0x174029, 7 },  // BoSEnable 10 <- Inst307Fight 7
		{ 0, 0x1851A0, 10, 0, 0x174029, 8 },  // BoSEnable 10 <- Inst307Fight 8
		{ 0, 0x1851A0, 10, 0, 0x182EAE, 0 },  // BoSEnable 10 <- BoS305 0
		{ 0, 0x1851A0, 15, 0, 0x02BF21, 1 },  // BoSEnable 15 <- BoS201 1
		{ 0, 0x1851A0, 15, 0, 0x02BF21, 2 },  // BoSEnable 15 <- BoS201 2
		{ 0, 0x1851A0, 15, 0, 0x02BF21, 3 },  // BoSEnable 15 <- BoS201 3
		{ 0, 0x1851A0, 15, 0, 0x02BF21, 4 },  // BoSEnable 15 <- BoS201 4
		{ 0, 0x1851A0, 15, 0, 0x04402C, 0 },  // BoSEnable 15 <- BoSM02 0
		{ 0, 0x1851A0, 15, 0, 0x04402C, 1 },  // BoSEnable 15 <- BoSM02 1
		{ 0, 0x1851A0, 15, 0, 0x04402C, 2 },  // BoSEnable 15 <- BoSM02 2
		{ 0, 0x1851A0, 15, 0, 0x04402C, 3 },  // BoSEnable 15 <- BoSM02 3
		{ 0, 0x1851A0, 15, 0, 0x04402C, 4 },  // BoSEnable 15 <- BoSM02 4
		{ 0, 0x1851A0, 15, 0, 0x04402C, 5 },  // BoSEnable 15 <- BoSM02 5
		{ 0, 0x1851A0, 15, 0, 0x04402C, 6 },  // BoSEnable 15 <- BoSM02 6
		{ 0, 0x1851A0, 15, 0, 0x04402C, 7 },  // BoSEnable 15 <- BoSM02 7
		{ 0, 0x1851A0, 15, 0, 0x04402C, 8 },  // BoSEnable 15 <- BoSM02 8
		{ 0, 0x1851A0, 15, 0, 0x04402C, 9 },  // BoSEnable 15 <- BoSM02 9
		{ 0, 0x1851A0, 15, 0, 0x0537FC, 0 },  // BoSEnable 15 <- BoS201B 0
		{ 0, 0x1851A0, 15, 0, 0x0537FF, 1 },  // BoSEnable 15 <- BoS202 1
		{ 0, 0x1851A0, 15, 0, 0x0537FF, 2 },  // BoSEnable 15 <- BoS202 2
		{ 0, 0x1851A0, 15, 0, 0x0ADCE5, 0 },  // BoSEnable 15 <- BoSM04 0
		{ 0, 0x1851A0, 15, 0, 0x0ADCE5, 1 },  // BoSEnable 15 <- BoSM04 1
		{ 0, 0x1851A0, 15, 0, 0x0ADCE5, 2 },  // BoSEnable 15 <- BoSM04 2
		{ 0, 0x1851A0, 15, 0, 0x0ADCE5, 3 },  // BoSEnable 15 <- BoSM04 3
		{ 0, 0x1851A0, 15, 0, 0x0ADCE5, 4 },  // BoSEnable 15 <- BoSM04 4
		{ 0, 0x1851A0, 15, 0, 0x0B1D79, 1 },  // BoSEnable 15 <- BoSM01 1
		{ 0, 0x1851A0, 15, 0, 0x0B9F9D, 0 },  // BoSEnable 15 <- BoS302 0
		{ 0, 0x1851A0, 15, 0, 0x0B9F9D, 1 },  // BoSEnable 15 <- BoS302 1
		{ 0, 0x1851A0, 15, 0, 0x0B9F9D, 2 },  // BoSEnable 15 <- BoS302 2
		{ 0, 0x1851A0, 15, 0, 0x0FDC8C, 0 },  // BoSEnable 15 <- BoS303 0
		{ 0, 0x1851A0, 15, 0, 0x0FDC8C, 1 },  // BoSEnable 15 <- BoS303 1
		{ 0, 0x1851A0, 15, 0, 0x0FDC8C, 2 },  // BoSEnable 15 <- BoS303 2
		{ 0, 0x1851A0, 15, 0, 0x0FDC8C, 3 },  // BoSEnable 15 <- BoS303 3
		{ 0, 0x1851A0, 15, 0, 0x107A1C, 0 },  // BoSEnable 15 <- BoS302B 0
		{ 0, 0x1851A0, 15, 0, 0x142EDC, 0 },  // BoSEnable 15 <- BoSM00 0
		{ 0, 0x1851A0, 15, 0, 0x142FD3, 1 },  // BoSEnable 15 <- RR304 1
		{ 0, 0x1851A0, 15, 0, 0x142FD3, 20 },  // BoSEnable 15 <- RR304 20
		{ 0, 0x1851A0, 15, 0, 0x142FD3, 25 },  // BoSEnable 15 <- RR304 25
		{ 0, 0x1851A0, 15, 0, 0x142FD3, 30 },  // BoSEnable 15 <- RR304 30
		{ 0, 0x1851A0, 15, 0, 0x173ED9, 0 },  // BoSEnable 15 <- BoS304 0
		{ 0, 0x1851A0, 15, 0, 0x173ED9, 1 },  // BoSEnable 15 <- BoS304 1
		{ 0, 0x1851A0, 15, 0, 0x173ED9, 2 },  // BoSEnable 15 <- BoS304 2
		{ 0, 0x1851A0, 15, 0, 0x174029, 0 },  // BoSEnable 15 <- Inst307Fight 0
		{ 0, 0x1851A0, 15, 0, 0x174029, 1 },  // BoSEnable 15 <- Inst307Fight 1
		{ 0, 0x1851A0, 15, 0, 0x174029, 2 },  // BoSEnable 15 <- Inst307Fight 2
		{ 0, 0x1851A0, 15, 0, 0x174029, 3 },  // BoSEnable 15 <- Inst307Fight 3
		{ 0, 0x1851A0, 15, 0, 0x174029, 4 },  // BoSEnable 15 <- Inst307Fight 4
		{ 0, 0x1851A0, 15, 0, 0x174029, 5 },  // BoSEnable 15 <- Inst307Fight 5
		{ 0, 0x1851A0, 15, 0, 0x174029, 6 },  // BoSEnable 15 <- Inst307Fight 6
		{ 0, 0x1851A0, 15, 0, 0x174029, 7 },  // BoSEnable 15 <- Inst307Fight 7
		{ 0, 0x1851A0, 15, 0, 0x174029, 8 },  // BoSEnable 15 <- Inst307Fight 8
		{ 0, 0x1851A0, 15, 0, 0x182EAE, 0 },  // BoSEnable 15 <- BoS305 0
		{ 0, 0x1851A0, 20, 0, 0x0ADCE5, 0 },  // BoSEnable 20 <- BoSM04 0
		{ 0, 0x1851A0, 20, 0, 0x0ADCE5, 1 },  // BoSEnable 20 <- BoSM04 1
		{ 0, 0x1851A0, 20, 0, 0x0ADCE5, 2 },  // BoSEnable 20 <- BoSM04 2
		{ 0, 0x1851A0, 20, 0, 0x0ADCE5, 3 },  // BoSEnable 20 <- BoSM04 3
		{ 0, 0x1851A0, 20, 0, 0x0ADCE5, 4 },  // BoSEnable 20 <- BoSM04 4
		{ 0, 0x1851A0, 20, 0, 0x0B9F9D, 0 },  // BoSEnable 20 <- BoS302 0
		{ 0, 0x1851A0, 20, 0, 0x0B9F9D, 1 },  // BoSEnable 20 <- BoS302 1
		{ 0, 0x1851A0, 20, 0, 0x0B9F9D, 2 },  // BoSEnable 20 <- BoS302 2
		{ 0, 0x1851A0, 20, 0, 0x0FDC8C, 0 },  // BoSEnable 20 <- BoS303 0
		{ 0, 0x1851A0, 20, 0, 0x0FDC8C, 1 },  // BoSEnable 20 <- BoS303 1
		{ 0, 0x1851A0, 20, 0, 0x0FDC8C, 2 },  // BoSEnable 20 <- BoS303 2
		{ 0, 0x1851A0, 20, 0, 0x0FDC8C, 3 },  // BoSEnable 20 <- BoS303 3
		{ 0, 0x1851A0, 20, 0, 0x107A1C, 0 },  // BoSEnable 20 <- BoS302B 0
		{ 0, 0x1851A0, 20, 0, 0x145722, 0 },  // BoSEnable 20 <- BoSM04Postquest 0
		{ 0, 0x1851A0, 20, 0, 0x173ED9, 0 },  // BoSEnable 20 <- BoS304 0
		{ 0, 0x1851A0, 20, 0, 0x173ED9, 1 },  // BoSEnable 20 <- BoS304 1
		{ 0, 0x1851A0, 20, 0, 0x173ED9, 2 },  // BoSEnable 20 <- BoS304 2
		{ 0, 0x1851A0, 20, 0, 0x174029, 0 },  // BoSEnable 20 <- Inst307Fight 0
		{ 0, 0x1851A0, 20, 0, 0x174029, 1 },  // BoSEnable 20 <- Inst307Fight 1
		{ 0, 0x1851A0, 20, 0, 0x174029, 2 },  // BoSEnable 20 <- Inst307Fight 2
		{ 0, 0x1851A0, 20, 0, 0x174029, 3 },  // BoSEnable 20 <- Inst307Fight 3
		{ 0, 0x1851A0, 20, 0, 0x174029, 4 },  // BoSEnable 20 <- Inst307Fight 4
		{ 0, 0x1851A0, 20, 0, 0x174029, 5 },  // BoSEnable 20 <- Inst307Fight 5
		{ 0, 0x1851A0, 20, 0, 0x174029, 6 },  // BoSEnable 20 <- Inst307Fight 6
		{ 0, 0x1851A0, 20, 0, 0x174029, 7 },  // BoSEnable 20 <- Inst307Fight 7
		{ 0, 0x1851A0, 20, 0, 0x174029, 8 },  // BoSEnable 20 <- Inst307Fight 8
		{ 0, 0x1851A0, 20, 0, 0x182EAE, 0 },  // BoSEnable 20 <- BoS305 0
		{ 0, 0x1851A0, 30, 0, 0x0B9F9D, 0 },  // BoSEnable 30 <- BoS302 0
		{ 0, 0x1851A0, 30, 0, 0x0B9F9D, 1 },  // BoSEnable 30 <- BoS302 1
		{ 0, 0x1851A0, 30, 0, 0x0B9F9D, 2 },  // BoSEnable 30 <- BoS302 2
		{ 0, 0x1851A0, 30, 0, 0x0FDC8C, 0 },  // BoSEnable 30 <- BoS303 0
		{ 0, 0x1851A0, 30, 0, 0x0FDC8C, 1 },  // BoSEnable 30 <- BoS303 1
		{ 0, 0x1851A0, 30, 0, 0x0FDC8C, 2 },  // BoSEnable 30 <- BoS303 2
		{ 0, 0x1851A0, 30, 0, 0x0FDC8C, 3 },  // BoSEnable 30 <- BoS303 3
		{ 0, 0x1851A0, 30, 0, 0x173ED9, 0 },  // BoSEnable 30 <- BoS304 0
		{ 0, 0x1851A0, 30, 0, 0x173ED9, 1 },  // BoSEnable 30 <- BoS304 1
		{ 0, 0x1851A0, 30, 0, 0x173ED9, 2 },  // BoSEnable 30 <- BoS304 2
		{ 0, 0x1851A0, 30, 0, 0x174029, 0 },  // BoSEnable 30 <- Inst307Fight 0
		{ 0, 0x1851A0, 30, 0, 0x174029, 1 },  // BoSEnable 30 <- Inst307Fight 1
		{ 0, 0x1851A0, 30, 0, 0x174029, 2 },  // BoSEnable 30 <- Inst307Fight 2
		{ 0, 0x1851A0, 30, 0, 0x174029, 3 },  // BoSEnable 30 <- Inst307Fight 3
		{ 0, 0x1851A0, 30, 0, 0x174029, 4 },  // BoSEnable 30 <- Inst307Fight 4
		{ 0, 0x1851A0, 30, 0, 0x174029, 5 },  // BoSEnable 30 <- Inst307Fight 5
		{ 0, 0x1851A0, 30, 0, 0x174029, 6 },  // BoSEnable 30 <- Inst307Fight 6
		{ 0, 0x1851A0, 30, 0, 0x174029, 7 },  // BoSEnable 30 <- Inst307Fight 7
		{ 0, 0x1851A0, 30, 0, 0x174029, 8 },  // BoSEnable 30 <- Inst307Fight 8
		{ 0, 0x1851A0, 30, 0, 0x182EAE, 0 },  // BoSEnable 30 <- BoS305 0
		{ 0, 0x1851A0, 40, 0, 0x0B9F9D, 1 },  // BoSEnable 40 <- BoS302 1
		{ 0, 0x1851A0, 40, 0, 0x0B9F9D, 2 },  // BoSEnable 40 <- BoS302 2
		{ 0, 0x1851A0, 40, 0, 0x0FDC8C, 0 },  // BoSEnable 40 <- BoS303 0
		{ 0, 0x1851A0, 40, 0, 0x0FDC8C, 1 },  // BoSEnable 40 <- BoS303 1
		{ 0, 0x1851A0, 40, 0, 0x0FDC8C, 2 },  // BoSEnable 40 <- BoS303 2
		{ 0, 0x1851A0, 40, 0, 0x0FDC8C, 3 },  // BoSEnable 40 <- BoS303 3
		{ 0, 0x1851A0, 40, 0, 0x173ED9, 0 },  // BoSEnable 40 <- BoS304 0
		{ 0, 0x1851A0, 40, 0, 0x173ED9, 1 },  // BoSEnable 40 <- BoS304 1
		{ 0, 0x1851A0, 40, 0, 0x173ED9, 2 },  // BoSEnable 40 <- BoS304 2
		{ 0, 0x1851A0, 40, 0, 0x182EAE, 0 },  // BoSEnable 40 <- BoS305 0
		{ 0, 0x185E58, 0, 0, 0x0DFB3C, 0 },  // RRAct3Pickup 0 <- MinDestBoS 0
		{ 0, 0x185E58, 0, 0, 0x185E58, 1 },  // RRAct3Pickup 0 <- RRAct3Pickup 1
		{ 0, 0x185E58, 0, 0, 0x185E58, 2 },  // RRAct3Pickup 0 <- RRAct3Pickup 2
		{ 0, 0x185E58, 50, 0, 0x185E58, 1 },  // RRAct3Pickup 50 <- RRAct3Pickup 1
		{ 0, 0x185E58, 50, 0, 0x185E58, 2 },  // RRAct3Pickup 50 <- RRAct3Pickup 2
		{ 0, 0x185E58, 9000, 0, 0x0DFB3C, 0 },  // RRAct3Pickup 9000 <- MinDestBoS 0
		{ 0, 0x18788A, 255, 0, 0x043275, 1 },  // BoSM02DanseOverrides 255 <- RR303 1
		{ 0, 0x18788A, 255, 0, 0x04402C, 9 },  // BoSM02DanseOverrides 255 <- BoSM02 9
		{ 0, 0x18788A, 255, 0, 0x06D646, 2 },  // BoSM02DanseOverrides 255 <- DN084 2
		{ 0, 0x18788A, 255, 0, 0x06D646, 4 },  // BoSM02DanseOverrides 255 <- DN084 4
		{ 0, 0x18788A, 255, 0, 0x06D646, 6 },  // BoSM02DanseOverrides 255 <- DN084 6
		{ 0, 0x18788A, 255, 0, 0x06D646, 8 },  // BoSM02DanseOverrides 255 <- DN084 8
		{ 0, 0x18788A, 255, 0, 0x142FD3, 1 },  // BoSM02DanseOverrides 255 <- RR304 1
		{ 0, 0x18788A, 255, 0, 0x142FD3, 20 },  // BoSM02DanseOverrides 255 <- RR304 20
		{ 0, 0x18788A, 255, 0, 0x142FD3, 25 },  // BoSM02DanseOverrides 255 <- RR304 25
		{ 0, 0x18788A, 255, 0, 0x142FD3, 30 },  // BoSM02DanseOverrides 255 <- RR304 30
		{ 0, 0x18788A, 255, 0, 0x174029, 0 },  // BoSM02DanseOverrides 255 <- Inst307Fight 0
		{ 0, 0x18788A, 255, 0, 0x174029, 1 },  // BoSM02DanseOverrides 255 <- Inst307Fight 1
		{ 0, 0x18788A, 255, 0, 0x174029, 2 },  // BoSM02DanseOverrides 255 <- Inst307Fight 2
		{ 0, 0x18788A, 255, 0, 0x174029, 3 },  // BoSM02DanseOverrides 255 <- Inst307Fight 3
		{ 0, 0x18788A, 255, 0, 0x174029, 4 },  // BoSM02DanseOverrides 255 <- Inst307Fight 4
		{ 0, 0x18788A, 255, 0, 0x174029, 5 },  // BoSM02DanseOverrides 255 <- Inst307Fight 5
		{ 0, 0x18788A, 255, 0, 0x174029, 6 },  // BoSM02DanseOverrides 255 <- Inst307Fight 6
		{ 0, 0x18788A, 255, 0, 0x174029, 7 },  // BoSM02DanseOverrides 255 <- Inst307Fight 7
		{ 0, 0x18788A, 255, 0, 0x174029, 8 },  // BoSM02DanseOverrides 255 <- Inst307Fight 8
		{ 0, 0x1A001C, 35, 0, 0x0229EE, 2 },  // Min00 35 <- MQ302 2
		{ 0, 0x1A001C, 35, 0, 0x0DDFDB, 0 },  // Min00 35 <- Min301 0
		{ 0, 0x1A001C, 35, 0, 0x0DDFDB, 1 },  // Min00 35 <- Min301 1
		{ 0, 0x1A001C, 35, 0, 0x0DFB3C, 0 },  // Min00 35 <- MinDestBoS 0
		{ 0, 0x1A001C, 45, 0, 0x0229EE, 2 },  // Min00 45 <- MQ302 2
		{ 0, 0x1A001C, 45, 0, 0x0DDFDB, 0 },  // Min00 45 <- Min301 0
		{ 0, 0x1A001C, 45, 0, 0x0DDFDB, 1 },  // Min00 45 <- Min301 1
		{ 0, 0x1A001C, 45, 0, 0x0DFB3C, 0 },  // Min00 45 <- MinDestBoS 0
		{ 0, 0x1A001C, 47, 0, 0x0229EE, 2 },  // Min00 47 <- MQ302 2
		{ 0, 0x1A001C, 47, 0, 0x0DDFDB, 0 },  // Min00 47 <- Min301 0
		{ 0, 0x1A001C, 47, 0, 0x0DDFDB, 1 },  // Min00 47 <- Min301 1
		{ 0, 0x1A001C, 47, 0, 0x0DFB3C, 0 },  // Min00 47 <- MinDestBoS 0
		{ 0, 0x1A001C, 50, 0, 0x0229EE, 2 },  // Min00 50 <- MQ302 2
		{ 0, 0x1A001C, 50, 0, 0x0DDFDB, 0 },  // Min00 50 <- Min301 0
		{ 0, 0x1A001C, 50, 0, 0x0DDFDB, 1 },  // Min00 50 <- Min301 1
		{ 0, 0x1A001C, 50, 0, 0x0DFB3C, 0 },  // Min00 50 <- MinDestBoS 0
		{ 0, 0x1A001C, 80, 0, 0x0229EE, 2 },  // Min00 80 <- MQ302 2
		{ 0, 0x1A001C, 80, 0, 0x0DDFDB, 0 },  // Min00 80 <- Min301 0
		{ 0, 0x1A001C, 80, 0, 0x0DDFDB, 1 },  // Min00 80 <- Min301 1
		{ 0, 0x1A001C, 80, 0, 0x0DFB3C, 0 },  // Min00 80 <- MinDestBoS 0
		{ 0, 0x1A001C, 90, 0, 0x0229EE, 2 },  // Min00 90 <- MQ302 2
		{ 0, 0x1A001C, 90, 0, 0x0DDFDB, 0 },  // Min00 90 <- Min301 0
		{ 0, 0x1A001C, 90, 0, 0x0DDFDB, 1 },  // Min00 90 <- Min301 1
		{ 0, 0x1A001C, 90, 0, 0x0DFB3C, 0 },  // Min00 90 <- MinDestBoS 0
		{ 0, 0x1A001C, 200, 0, 0x0229EE, 2 },  // Min00 200 <- MQ302 2
		{ 0, 0x1A001C, 200, 0, 0x0DDFDB, 0 },  // Min00 200 <- Min301 0
		{ 0, 0x1A001C, 200, 0, 0x0DDFDB, 1 },  // Min00 200 <- Min301 1
		{ 0, 0x1A001C, 200, 0, 0x0DFB3C, 0 },  // Min00 200 <- MinDestBoS 0
		{ 0, 0x1A001C, 1000, 0, 0x0229EE, 2 },  // Min00 1000 <- MQ302 2
		{ 0, 0x1A001C, 1000, 0, 0x0DDFDB, 0 },  // Min00 1000 <- Min301 0
		{ 0, 0x1A001C, 1000, 0, 0x0DDFDB, 1 },  // Min00 1000 <- Min301 1
		{ 0, 0x1A001C, 1000, 0, 0x0DFB3C, 0 },  // Min00 1000 <- MinDestBoS 0
		{ 0, 0x1A7BD2, 10, 0, 0x0229EE, 2 },  // BoS101POI 10 <- MQ302 2
		{ 0, 0x1A7BD2, 10, 0, 0x043275, 1 },  // BoS101POI 10 <- RR303 1
		{ 0, 0x1A7BD2, 10, 0, 0x06D646, 2 },  // BoS101POI 10 <- DN084 2
		{ 0, 0x1A7BD2, 10, 0, 0x06D646, 4 },  // BoS101POI 10 <- DN084 4
		{ 0, 0x1A7BD2, 10, 0, 0x06D646, 6 },  // BoS101POI 10 <- DN084 6
		{ 0, 0x1A7BD2, 10, 0, 0x06D646, 8 },  // BoS101POI 10 <- DN084 8
		{ 0, 0x1A7BD2, 10, 0, 0x06F5C1, 1 },  // BoS101POI 10 <- BoS101 1
		{ 0, 0x1A7BD2, 10, 0, 0x142FD3, 1 },  // BoS101POI 10 <- RR304 1
		{ 0, 0x1A7BD2, 10, 0, 0x142FD3, 20 },  // BoS101POI 10 <- RR304 20
		{ 0, 0x1A7BD2, 10, 0, 0x142FD3, 25 },  // BoS101POI 10 <- RR304 25
		{ 0, 0x1A7BD2, 10, 0, 0x142FD3, 30 },  // BoS101POI 10 <- RR304 30
		{ 0, 0x1A7BD2, 10, 0, 0x174029, 0 },  // BoS101POI 10 <- Inst307Fight 0
		{ 0, 0x1A7BD2, 10, 0, 0x174029, 1 },  // BoS101POI 10 <- Inst307Fight 1
		{ 0, 0x1A7BD2, 10, 0, 0x174029, 2 },  // BoS101POI 10 <- Inst307Fight 2
		{ 0, 0x1A7BD2, 10, 0, 0x174029, 3 },  // BoS101POI 10 <- Inst307Fight 3
		{ 0, 0x1A7BD2, 10, 0, 0x174029, 4 },  // BoS101POI 10 <- Inst307Fight 4
		{ 0, 0x1A7BD2, 10, 0, 0x174029, 5 },  // BoS101POI 10 <- Inst307Fight 5
		{ 0, 0x1A7BD2, 10, 0, 0x174029, 6 },  // BoS101POI 10 <- Inst307Fight 6
		{ 0, 0x1A7BD2, 10, 0, 0x174029, 7 },  // BoS101POI 10 <- Inst307Fight 7
		{ 0, 0x1A7BD2, 10, 0, 0x174029, 8 },  // BoS101POI 10 <- Inst307Fight 8
		{ 0, 0x1A7BD2, 30, 0, 0x0229EE, 2 },  // BoS101POI 30 <- MQ302 2
		{ 0, 0x1A7BD2, 30, 0, 0x043275, 1 },  // BoS101POI 30 <- RR303 1
		{ 0, 0x1A7BD2, 30, 0, 0x06D646, 2 },  // BoS101POI 30 <- DN084 2
		{ 0, 0x1A7BD2, 30, 0, 0x06D646, 4 },  // BoS101POI 30 <- DN084 4
		{ 0, 0x1A7BD2, 30, 0, 0x06D646, 6 },  // BoS101POI 30 <- DN084 6
		{ 0, 0x1A7BD2, 30, 0, 0x06D646, 8 },  // BoS101POI 30 <- DN084 8
		{ 0, 0x1A7BD2, 30, 0, 0x06F5C1, 2 },  // BoS101POI 30 <- BoS101 2
		{ 0, 0x1A7BD2, 30, 0, 0x142FD3, 1 },  // BoS101POI 30 <- RR304 1
		{ 0, 0x1A7BD2, 30, 0, 0x142FD3, 20 },  // BoS101POI 30 <- RR304 20
		{ 0, 0x1A7BD2, 30, 0, 0x142FD3, 25 },  // BoS101POI 30 <- RR304 25
		{ 0, 0x1A7BD2, 30, 0, 0x142FD3, 30 },  // BoS101POI 30 <- RR304 30
		{ 0, 0x1A7BD2, 30, 0, 0x174029, 0 },  // BoS101POI 30 <- Inst307Fight 0
		{ 0, 0x1A7BD2, 30, 0, 0x174029, 1 },  // BoS101POI 30 <- Inst307Fight 1
		{ 0, 0x1A7BD2, 30, 0, 0x174029, 2 },  // BoS101POI 30 <- Inst307Fight 2
		{ 0, 0x1A7BD2, 30, 0, 0x174029, 3 },  // BoS101POI 30 <- Inst307Fight 3
		{ 0, 0x1A7BD2, 30, 0, 0x174029, 4 },  // BoS101POI 30 <- Inst307Fight 4
		{ 0, 0x1A7BD2, 30, 0, 0x174029, 5 },  // BoS101POI 30 <- Inst307Fight 5
		{ 0, 0x1A7BD2, 30, 0, 0x174029, 6 },  // BoS101POI 30 <- Inst307Fight 6
		{ 0, 0x1A7BD2, 30, 0, 0x174029, 7 },  // BoS101POI 30 <- Inst307Fight 7
		{ 0, 0x1A7BD2, 30, 0, 0x174029, 8 },  // BoS101POI 30 <- Inst307Fight 8
		{ 0, 0x1A7BD2, 255, 0, 0x0229EE, 2 },  // BoS101POI 255 <- MQ302 2
		{ 0, 0x1A7BD2, 255, 0, 0x043275, 1 },  // BoS101POI 255 <- RR303 1
		{ 0, 0x1A7BD2, 255, 0, 0x06D646, 2 },  // BoS101POI 255 <- DN084 2
		{ 0, 0x1A7BD2, 255, 0, 0x06D646, 4 },  // BoS101POI 255 <- DN084 4
		{ 0, 0x1A7BD2, 255, 0, 0x06D646, 6 },  // BoS101POI 255 <- DN084 6
		{ 0, 0x1A7BD2, 255, 0, 0x06D646, 8 },  // BoS101POI 255 <- DN084 8
		{ 0, 0x1A7BD2, 255, 0, 0x06F5C1, 2 },  // BoS101POI 255 <- BoS101 2
		{ 0, 0x1A7BD2, 255, 0, 0x142FD3, 1 },  // BoS101POI 255 <- RR304 1
		{ 0, 0x1A7BD2, 255, 0, 0x142FD3, 20 },  // BoS101POI 255 <- RR304 20
		{ 0, 0x1A7BD2, 255, 0, 0x142FD3, 25 },  // BoS101POI 255 <- RR304 25
		{ 0, 0x1A7BD2, 255, 0, 0x142FD3, 30 },  // BoS101POI 255 <- RR304 30
		{ 0, 0x1A7BD2, 255, 0, 0x174029, 0 },  // BoS101POI 255 <- Inst307Fight 0
		{ 0, 0x1A7BD2, 255, 0, 0x174029, 1 },  // BoS101POI 255 <- Inst307Fight 1
		{ 0, 0x1A7BD2, 255, 0, 0x174029, 2 },  // BoS101POI 255 <- Inst307Fight 2
		{ 0, 0x1A7BD2, 255, 0, 0x174029, 3 },  // BoS101POI 255 <- Inst307Fight 3
		{ 0, 0x1A7BD2, 255, 0, 0x174029, 4 },  // BoS101POI 255 <- Inst307Fight 4
		{ 0, 0x1A7BD2, 255, 0, 0x174029, 5 },  // BoS101POI 255 <- Inst307Fight 5
		{ 0, 0x1A7BD2, 255, 0, 0x174029, 6 },  // BoS101POI 255 <- Inst307Fight 6
		{ 0, 0x1A7BD2, 255, 0, 0x174029, 7 },  // BoS101POI 255 <- Inst307Fight 7
		{ 0, 0x1A7BD2, 255, 0, 0x174029, 8 },  // BoS101POI 255 <- Inst307Fight 8
		{ 0, 0x1A97F7, 1000, 0, 0x142FD3, 20 },  // REAssault_VertibirdKMK01 1000 <- RR304 20
		{ 0, 0x1A97F7, 1000, 0, 0x142FD3, 25 },  // REAssault_VertibirdKMK01 1000 <- RR304 25
		{ 0, 0x1A97F7, 1000, 0, 0x174029, 0 },  // REAssault_VertibirdKMK01 1000 <- Inst307Fight 0
		{ 0, 0x1A97F7, 1000, 0, 0x174029, 1 },  // REAssault_VertibirdKMK01 1000 <- Inst307Fight 1
		{ 0, 0x1A97F7, 1000, 0, 0x174029, 2 },  // REAssault_VertibirdKMK01 1000 <- Inst307Fight 2
		{ 0, 0x1A97F7, 1000, 0, 0x174029, 3 },  // REAssault_VertibirdKMK01 1000 <- Inst307Fight 3
		{ 0, 0x1A97F7, 1000, 0, 0x174029, 4 },  // REAssault_VertibirdKMK01 1000 <- Inst307Fight 4
		{ 0, 0x1A97F7, 1000, 0, 0x174029, 5 },  // REAssault_VertibirdKMK01 1000 <- Inst307Fight 5
		{ 0, 0x1A97F7, 1000, 0, 0x174029, 6 },  // REAssault_VertibirdKMK01 1000 <- Inst307Fight 6
		{ 0, 0x1A97F7, 1000, 0, 0x174029, 7 },  // REAssault_VertibirdKMK01 1000 <- Inst307Fight 7
		{ 0, 0x1A97F7, 1000, 0, 0x174029, 8 },  // REAssault_VertibirdKMK01 1000 <- Inst307Fight 8
		{ 0, 0x1B2B08, 355, 0, 0x043275, 1 },  // BoSFFMaster 355 <- RR303 1
		{ 0, 0x1B2B08, 355, 0, 0x06D646, 2 },  // BoSFFMaster 355 <- DN084 2
		{ 0, 0x1B2B08, 355, 0, 0x06D646, 4 },  // BoSFFMaster 355 <- DN084 4
		{ 0, 0x1B2B08, 355, 0, 0x06D646, 6 },  // BoSFFMaster 355 <- DN084 6
		{ 0, 0x1B2B08, 355, 0, 0x06D646, 8 },  // BoSFFMaster 355 <- DN084 8
		{ 0, 0x1B2B08, 355, 0, 0x142FD3, 1 },  // BoSFFMaster 355 <- RR304 1
		{ 0, 0x1B2B08, 355, 0, 0x142FD3, 20 },  // BoSFFMaster 355 <- RR304 20
		{ 0, 0x1B2B08, 355, 0, 0x142FD3, 25 },  // BoSFFMaster 355 <- RR304 25
		{ 0, 0x1B2B08, 355, 0, 0x142FD3, 30 },  // BoSFFMaster 355 <- RR304 30
		{ 0, 0x1B2B08, 355, 0, 0x174029, 0 },  // BoSFFMaster 355 <- Inst307Fight 0
		{ 0, 0x1B2B08, 355, 0, 0x174029, 1 },  // BoSFFMaster 355 <- Inst307Fight 1
		{ 0, 0x1B2B08, 355, 0, 0x174029, 2 },  // BoSFFMaster 355 <- Inst307Fight 2
		{ 0, 0x1B2B08, 355, 0, 0x174029, 3 },  // BoSFFMaster 355 <- Inst307Fight 3
		{ 0, 0x1B2B08, 355, 0, 0x174029, 4 },  // BoSFFMaster 355 <- Inst307Fight 4
		{ 0, 0x1B2B08, 355, 0, 0x174029, 5 },  // BoSFFMaster 355 <- Inst307Fight 5
		{ 0, 0x1B2B08, 355, 0, 0x174029, 6 },  // BoSFFMaster 355 <- Inst307Fight 6
		{ 0, 0x1B2B08, 355, 0, 0x174029, 7 },  // BoSFFMaster 355 <- Inst307Fight 7
		{ 0, 0x1B2B08, 355, 0, 0x174029, 8 },  // BoSFFMaster 355 <- Inst307Fight 8
		{ 0, 0x1BB216, 10, 0, 0x02BF21, 1 },  // DN165Exterior 10 <- BoS201 1
		{ 0, 0x1BB216, 10, 0, 0x02BF21, 2 },  // DN165Exterior 10 <- BoS201 2
		{ 0, 0x1BB216, 10, 0, 0x02BF21, 3 },  // DN165Exterior 10 <- BoS201 3
		{ 0, 0x1BB216, 10, 0, 0x02BF21, 4 },  // DN165Exterior 10 <- BoS201 4
		{ 0, 0x1BB216, 10, 0, 0x04402C, 0 },  // DN165Exterior 10 <- BoSM02 0
		{ 0, 0x1BB216, 10, 0, 0x04402C, 1 },  // DN165Exterior 10 <- BoSM02 1
		{ 0, 0x1BB216, 10, 0, 0x04402C, 2 },  // DN165Exterior 10 <- BoSM02 2
		{ 0, 0x1BB216, 10, 0, 0x04402C, 3 },  // DN165Exterior 10 <- BoSM02 3
		{ 0, 0x1BB216, 10, 0, 0x04402C, 4 },  // DN165Exterior 10 <- BoSM02 4
		{ 0, 0x1BB216, 10, 0, 0x04402C, 5 },  // DN165Exterior 10 <- BoSM02 5
		{ 0, 0x1BB216, 10, 0, 0x04402C, 6 },  // DN165Exterior 10 <- BoSM02 6
		{ 0, 0x1BB216, 10, 0, 0x04402C, 7 },  // DN165Exterior 10 <- BoSM02 7
		{ 0, 0x1BB216, 10, 0, 0x04402C, 8 },  // DN165Exterior 10 <- BoSM02 8
		{ 0, 0x1BB216, 10, 0, 0x04402C, 9 },  // DN165Exterior 10 <- BoSM02 9
		{ 0, 0x1BB216, 10, 0, 0x0537FC, 0 },  // DN165Exterior 10 <- BoS201B 0
		{ 0, 0x1BB216, 10, 0, 0x0537FF, 1 },  // DN165Exterior 10 <- BoS202 1
		{ 0, 0x1BB216, 10, 0, 0x0537FF, 2 },  // DN165Exterior 10 <- BoS202 2
		{ 0, 0x1BB216, 10, 0, 0x0ADCE5, 0 },  // DN165Exterior 10 <- BoSM04 0
		{ 0, 0x1BB216, 10, 0, 0x0ADCE5, 1 },  // DN165Exterior 10 <- BoSM04 1
		{ 0, 0x1BB216, 10, 0, 0x0ADCE5, 2 },  // DN165Exterior 10 <- BoSM04 2
		{ 0, 0x1BB216, 10, 0, 0x0ADCE5, 3 },  // DN165Exterior 10 <- BoSM04 3
		{ 0, 0x1BB216, 10, 0, 0x0ADCE5, 4 },  // DN165Exterior 10 <- BoSM04 4
		{ 0, 0x1BB216, 10, 0, 0x0B1D79, 1 },  // DN165Exterior 10 <- BoSM01 1
		{ 0, 0x1BB216, 10, 0, 0x0B9F9D, 0 },  // DN165Exterior 10 <- BoS302 0
		{ 0, 0x1BB216, 10, 0, 0x0B9F9D, 1 },  // DN165Exterior 10 <- BoS302 1
		{ 0, 0x1BB216, 10, 0, 0x0B9F9D, 2 },  // DN165Exterior 10 <- BoS302 2
		{ 0, 0x1BB216, 10, 0, 0x0FDC8C, 0 },  // DN165Exterior 10 <- BoS303 0
		{ 0, 0x1BB216, 10, 0, 0x0FDC8C, 1 },  // DN165Exterior 10 <- BoS303 1
		{ 0, 0x1BB216, 10, 0, 0x0FDC8C, 2 },  // DN165Exterior 10 <- BoS303 2
		{ 0, 0x1BB216, 10, 0, 0x0FDC8C, 3 },  // DN165Exterior 10 <- BoS303 3
		{ 0, 0x1BB216, 10, 0, 0x107A1C, 0 },  // DN165Exterior 10 <- BoS302B 0
		{ 0, 0x1BB216, 10, 0, 0x142EDC, 0 },  // DN165Exterior 10 <- BoSM00 0
		{ 0, 0x1BB216, 10, 0, 0x142FD3, 1 },  // DN165Exterior 10 <- RR304 1
		{ 0, 0x1BB216, 10, 0, 0x142FD3, 20 },  // DN165Exterior 10 <- RR304 20
		{ 0, 0x1BB216, 10, 0, 0x142FD3, 25 },  // DN165Exterior 10 <- RR304 25
		{ 0, 0x1BB216, 10, 0, 0x142FD3, 30 },  // DN165Exterior 10 <- RR304 30
		{ 0, 0x1BB216, 10, 0, 0x173ED9, 0 },  // DN165Exterior 10 <- BoS304 0
		{ 0, 0x1BB216, 10, 0, 0x173ED9, 1 },  // DN165Exterior 10 <- BoS304 1
		{ 0, 0x1BB216, 10, 0, 0x173ED9, 2 },  // DN165Exterior 10 <- BoS304 2
		{ 0, 0x1BB216, 10, 0, 0x174029, 0 },  // DN165Exterior 10 <- Inst307Fight 0
		{ 0, 0x1BB216, 10, 0, 0x174029, 1 },  // DN165Exterior 10 <- Inst307Fight 1
		{ 0, 0x1BB216, 10, 0, 0x174029, 2 },  // DN165Exterior 10 <- Inst307Fight 2
		{ 0, 0x1BB216, 10, 0, 0x174029, 3 },  // DN165Exterior 10 <- Inst307Fight 3
		{ 0, 0x1BB216, 10, 0, 0x174029, 4 },  // DN165Exterior 10 <- Inst307Fight 4
		{ 0, 0x1BB216, 10, 0, 0x174029, 5 },  // DN165Exterior 10 <- Inst307Fight 5
		{ 0, 0x1BB216, 10, 0, 0x174029, 6 },  // DN165Exterior 10 <- Inst307Fight 6
		{ 0, 0x1BB216, 10, 0, 0x174029, 7 },  // DN165Exterior 10 <- Inst307Fight 7
		{ 0, 0x1BB216, 10, 0, 0x174029, 8 },  // DN165Exterior 10 <- Inst307Fight 8
		{ 0, 0x1BB216, 10, 0, 0x182EAE, 0 },  // DN165Exterior 10 <- BoS305 0
		{ 0, 0x1BB216, 255, 0, 0x02BF21, 1 },  // DN165Exterior 255 <- BoS201 1
		{ 0, 0x1BB216, 255, 0, 0x02BF21, 2 },  // DN165Exterior 255 <- BoS201 2
		{ 0, 0x1BB216, 255, 0, 0x02BF21, 3 },  // DN165Exterior 255 <- BoS201 3
		{ 0, 0x1BB216, 255, 0, 0x02BF21, 4 },  // DN165Exterior 255 <- BoS201 4
		{ 0, 0x1BB216, 255, 0, 0x04402C, 0 },  // DN165Exterior 255 <- BoSM02 0
		{ 0, 0x1BB216, 255, 0, 0x04402C, 1 },  // DN165Exterior 255 <- BoSM02 1
		{ 0, 0x1BB216, 255, 0, 0x04402C, 2 },  // DN165Exterior 255 <- BoSM02 2
		{ 0, 0x1BB216, 255, 0, 0x04402C, 3 },  // DN165Exterior 255 <- BoSM02 3
		{ 0, 0x1BB216, 255, 0, 0x04402C, 4 },  // DN165Exterior 255 <- BoSM02 4
		{ 0, 0x1BB216, 255, 0, 0x04402C, 5 },  // DN165Exterior 255 <- BoSM02 5
		{ 0, 0x1BB216, 255, 0, 0x04402C, 6 },  // DN165Exterior 255 <- BoSM02 6
		{ 0, 0x1BB216, 255, 0, 0x04402C, 7 },  // DN165Exterior 255 <- BoSM02 7
		{ 0, 0x1BB216, 255, 0, 0x04402C, 8 },  // DN165Exterior 255 <- BoSM02 8
		{ 0, 0x1BB216, 255, 0, 0x04402C, 9 },  // DN165Exterior 255 <- BoSM02 9
		{ 0, 0x1BB216, 255, 0, 0x0537FC, 0 },  // DN165Exterior 255 <- BoS201B 0
		{ 0, 0x1BB216, 255, 0, 0x0537FF, 1 },  // DN165Exterior 255 <- BoS202 1
		{ 0, 0x1BB216, 255, 0, 0x0537FF, 2 },  // DN165Exterior 255 <- BoS202 2
		{ 0, 0x1BB216, 255, 0, 0x0ADCE5, 0 },  // DN165Exterior 255 <- BoSM04 0
		{ 0, 0x1BB216, 255, 0, 0x0ADCE5, 1 },  // DN165Exterior 255 <- BoSM04 1
		{ 0, 0x1BB216, 255, 0, 0x0ADCE5, 2 },  // DN165Exterior 255 <- BoSM04 2
		{ 0, 0x1BB216, 255, 0, 0x0ADCE5, 3 },  // DN165Exterior 255 <- BoSM04 3
		{ 0, 0x1BB216, 255, 0, 0x0ADCE5, 4 },  // DN165Exterior 255 <- BoSM04 4
		{ 0, 0x1BB216, 255, 0, 0x0B1D79, 1 },  // DN165Exterior 255 <- BoSM01 1
		{ 0, 0x1BB216, 255, 0, 0x0B9F9D, 0 },  // DN165Exterior 255 <- BoS302 0
		{ 0, 0x1BB216, 255, 0, 0x0B9F9D, 1 },  // DN165Exterior 255 <- BoS302 1
		{ 0, 0x1BB216, 255, 0, 0x0B9F9D, 2 },  // DN165Exterior 255 <- BoS302 2
		{ 0, 0x1BB216, 255, 0, 0x0FDC8C, 0 },  // DN165Exterior 255 <- BoS303 0
		{ 0, 0x1BB216, 255, 0, 0x0FDC8C, 1 },  // DN165Exterior 255 <- BoS303 1
		{ 0, 0x1BB216, 255, 0, 0x0FDC8C, 2 },  // DN165Exterior 255 <- BoS303 2
		{ 0, 0x1BB216, 255, 0, 0x0FDC8C, 3 },  // DN165Exterior 255 <- BoS303 3
		{ 0, 0x1BB216, 255, 0, 0x107A1C, 0 },  // DN165Exterior 255 <- BoS302B 0
		{ 0, 0x1BB216, 255, 0, 0x142EDC, 0 },  // DN165Exterior 255 <- BoSM00 0
		{ 0, 0x1BB216, 255, 0, 0x142FD3, 1 },  // DN165Exterior 255 <- RR304 1
		{ 0, 0x1BB216, 255, 0, 0x142FD3, 20 },  // DN165Exterior 255 <- RR304 20
		{ 0, 0x1BB216, 255, 0, 0x142FD3, 25 },  // DN165Exterior 255 <- RR304 25
		{ 0, 0x1BB216, 255, 0, 0x142FD3, 30 },  // DN165Exterior 255 <- RR304 30
		{ 0, 0x1BB216, 255, 0, 0x173ED9, 0 },  // DN165Exterior 255 <- BoS304 0
		{ 0, 0x1BB216, 255, 0, 0x173ED9, 1 },  // DN165Exterior 255 <- BoS304 1
		{ 0, 0x1BB216, 255, 0, 0x173ED9, 2 },  // DN165Exterior 255 <- BoS304 2
		{ 0, 0x1BB216, 255, 0, 0x174029, 0 },  // DN165Exterior 255 <- Inst307Fight 0
		{ 0, 0x1BB216, 255, 0, 0x174029, 1 },  // DN165Exterior 255 <- Inst307Fight 1
		{ 0, 0x1BB216, 255, 0, 0x174029, 2 },  // DN165Exterior 255 <- Inst307Fight 2
		{ 0, 0x1BB216, 255, 0, 0x174029, 3 },  // DN165Exterior 255 <- Inst307Fight 3
		{ 0, 0x1BB216, 255, 0, 0x174029, 4 },  // DN165Exterior 255 <- Inst307Fight 4
		{ 0, 0x1BB216, 255, 0, 0x174029, 5 },  // DN165Exterior 255 <- Inst307Fight 5
		{ 0, 0x1BB216, 255, 0, 0x174029, 6 },  // DN165Exterior 255 <- Inst307Fight 6
		{ 0, 0x1BB216, 255, 0, 0x174029, 7 },  // DN165Exterior 255 <- Inst307Fight 7
		{ 0, 0x1BB216, 255, 0, 0x174029, 8 },  // DN165Exterior 255 <- Inst307Fight 8
		{ 0, 0x1BB216, 255, 0, 0x182EAE, 0 },  // DN165Exterior 255 <- BoS305 0
		{ 0, 0x21784A, 10, 0, 0x0229EE, 2 },  // BoSPostQuest 10 <- MQ302 2
		{ 0, 0x21784A, 10, 0, 0x182EAE, 0 },  // BoSPostQuest 10 <- BoS305 0
		{ 0, 0x219B92, 10, 0, 0x219B92, 0 },  // DN120Misc 10 <- DN120Misc 0
		{ 0, 0x2269A9, 10, 0, 0x02BF21, 4 },  // BoSStoragePointer 10 <- BoS201 4
		{ 0, 0x2269A9, 10, 0, 0x0537FC, 0 },  // BoSStoragePointer 10 <- BoS201B 0
		{ 0, 0x2269A9, 10, 0, 0x0537FF, 1 },  // BoSStoragePointer 10 <- BoS202 1
		{ 0, 0x2269A9, 10, 0, 0x0537FF, 2 },  // BoSStoragePointer 10 <- BoS202 2
		{ 0, 0x2269A9, 10, 0, 0x0B9F9D, 0 },  // BoSStoragePointer 10 <- BoS302 0
		{ 0, 0x2269A9, 10, 0, 0x0B9F9D, 1 },  // BoSStoragePointer 10 <- BoS302 1
		{ 0, 0x2269A9, 10, 0, 0x0B9F9D, 2 },  // BoSStoragePointer 10 <- BoS302 2
		{ 0, 0x2269A9, 10, 0, 0x0FDC8C, 0 },  // BoSStoragePointer 10 <- BoS303 0
		{ 0, 0x2269A9, 10, 0, 0x0FDC8C, 1 },  // BoSStoragePointer 10 <- BoS303 1
		{ 0, 0x2269A9, 10, 0, 0x0FDC8C, 2 },  // BoSStoragePointer 10 <- BoS303 2
		{ 0, 0x2269A9, 10, 0, 0x0FDC8C, 3 },  // BoSStoragePointer 10 <- BoS303 3
		{ 0, 0x2269A9, 10, 0, 0x107A1C, 0 },  // BoSStoragePointer 10 <- BoS302B 0
		{ 0, 0x2269A9, 10, 0, 0x173ED9, 0 },  // BoSStoragePointer 10 <- BoS304 0
		{ 0, 0x2269A9, 10, 0, 0x173ED9, 1 },  // BoSStoragePointer 10 <- BoS304 1
		{ 0, 0x2269A9, 10, 0, 0x173ED9, 2 },  // BoSStoragePointer 10 <- BoS304 2
		{ 0, 0x2269A9, 355, 0, 0x043275, 1 },  // BoSStoragePointer 355 <- RR303 1
		{ 0, 0x2269A9, 355, 0, 0x06D646, 2 },  // BoSStoragePointer 355 <- DN084 2
		{ 0, 0x2269A9, 355, 0, 0x06D646, 4 },  // BoSStoragePointer 355 <- DN084 4
		{ 0, 0x2269A9, 355, 0, 0x06D646, 6 },  // BoSStoragePointer 355 <- DN084 6
		{ 0, 0x2269A9, 355, 0, 0x06D646, 8 },  // BoSStoragePointer 355 <- DN084 8
		{ 0, 0x2269A9, 355, 0, 0x142FD3, 1 },  // BoSStoragePointer 355 <- RR304 1
		{ 0, 0x2269A9, 355, 0, 0x142FD3, 20 },  // BoSStoragePointer 355 <- RR304 20
		{ 0, 0x2269A9, 355, 0, 0x142FD3, 25 },  // BoSStoragePointer 355 <- RR304 25
		{ 0, 0x2269A9, 355, 0, 0x142FD3, 30 },  // BoSStoragePointer 355 <- RR304 30
		{ 0, 0x2269A9, 355, 0, 0x174029, 0 },  // BoSStoragePointer 355 <- Inst307Fight 0
		{ 0, 0x2269A9, 355, 0, 0x174029, 1 },  // BoSStoragePointer 355 <- Inst307Fight 1
		{ 0, 0x2269A9, 355, 0, 0x174029, 2 },  // BoSStoragePointer 355 <- Inst307Fight 2
		{ 0, 0x2269A9, 355, 0, 0x174029, 3 },  // BoSStoragePointer 355 <- Inst307Fight 3
		{ 0, 0x2269A9, 355, 0, 0x174029, 4 },  // BoSStoragePointer 355 <- Inst307Fight 4
		{ 0, 0x2269A9, 355, 0, 0x174029, 5 },  // BoSStoragePointer 355 <- Inst307Fight 5
		{ 0, 0x2269A9, 355, 0, 0x174029, 6 },  // BoSStoragePointer 355 <- Inst307Fight 6
		{ 0, 0x2269A9, 355, 0, 0x174029, 7 },  // BoSStoragePointer 355 <- Inst307Fight 7
		{ 0, 0x2269A9, 355, 0, 0x174029, 8 },  // BoSStoragePointer 355 <- Inst307Fight 8
		{ 0, 0x22E2D7, 10, 0, 0x14B717, 252 },  // MS05BGreetPoppa 10 <- MS05B 252
		{ 0, 0x22E2D7, 10, 0, 0x14B717, 253 },  // MS05BGreetPoppa 10 <- MS05B 253
		{ 1, 0x001B40, 1, 1, 0x043822, 0 },  // DLC03MQ02 1 <- DLC03MQ02Fight 0
		{ 1, 0x001B40, 1, 1, 0x043822, 1 },  // DLC03MQ02 1 <- DLC03MQ02Fight 1
		{ 1, 0x001B40, 1, 1, 0x043822, 5 },  // DLC03MQ02 1 <- DLC03MQ02Fight 5
		{ 1, 0x001B40, 50, 1, 0x043822, 0 },  // DLC03MQ02 50 <- DLC03MQ02Fight 0
		{ 1, 0x001B40, 50, 1, 0x043822, 1 },  // DLC03MQ02 50 <- DLC03MQ02Fight 1
		{ 1, 0x001B40, 50, 1, 0x043822, 5 },  // DLC03MQ02 50 <- DLC03MQ02Fight 5
		{ 1, 0x001B40, 100, 1, 0x043822, 0 },  // DLC03MQ02 100 <- DLC03MQ02Fight 0
		{ 1, 0x001B40, 100, 1, 0x043822, 1 },  // DLC03MQ02 100 <- DLC03MQ02Fight 1
		{ 1, 0x001B40, 100, 1, 0x043822, 5 },  // DLC03MQ02 100 <- DLC03MQ02Fight 5
		{ 1, 0x001B40, 200, 1, 0x043822, 0 },  // DLC03MQ02 200 <- DLC03MQ02Fight 0
		{ 1, 0x001B40, 200, 1, 0x043822, 1 },  // DLC03MQ02 200 <- DLC03MQ02Fight 1
		{ 1, 0x001B40, 200, 1, 0x043822, 5 },  // DLC03MQ02 200 <- DLC03MQ02Fight 5
		{ 1, 0x001B40, 300, 1, 0x00A990, 0 },  // DLC03MQ02 300 <- DLC03FarHarborFF03a 0
		{ 1, 0x001B40, 700, 1, 0x001B44, 1 },  // DLC03MQ02 700 <- DLC03MQ06 1
		{ 1, 0x001B40, 700, 1, 0x001B44, 2 },  // DLC03MQ02 700 <- DLC03MQ06 2
		{ 1, 0x001B40, 700, 1, 0x001B44, 3 },  // DLC03MQ02 700 <- DLC03MQ06 3
		{ 1, 0x001B40, 800, 1, 0x001B44, 1 },  // DLC03MQ02 800 <- DLC03MQ06 1
		{ 1, 0x001B40, 800, 1, 0x001B44, 2 },  // DLC03MQ02 800 <- DLC03MQ06 2
		{ 1, 0x001B40, 800, 1, 0x001B44, 3 },  // DLC03MQ02 800 <- DLC03MQ06 3
		{ 1, 0x001B40, 800, 1, 0x02127F, 1 },  // DLC03MQ02 800 <- DLC03MQ06a 1
		{ 1, 0x001B41, 300, 1, 0x001B42, 1 },  // DLC03MQ03 300 <- DLC03MQ04 1
		{ 1, 0x001B41, 400, 1, 0x001B42, 1 },  // DLC03MQ03 400 <- DLC03MQ04 1
		{ 1, 0x001B41, 500, 1, 0x001B42, 1 },  // DLC03MQ03 500 <- DLC03MQ04 1
		{ 1, 0x001B41, 1000, 1, 0x001B42, 1 },  // DLC03MQ03 1000 <- DLC03MQ04 1
		{ 1, 0x001B42, 10, 1, 0x001B42, 1 },  // DLC03MQ04 10 <- DLC03MQ04 1
		{ 1, 0x001B42, 10, 1, 0x001B44, 1 },  // DLC03MQ04 10 <- DLC03MQ06 1
		{ 1, 0x001B42, 10, 1, 0x001B44, 2 },  // DLC03MQ04 10 <- DLC03MQ06 2
		{ 1, 0x001B42, 10, 1, 0x001B44, 3 },  // DLC03MQ04 10 <- DLC03MQ06 3
		{ 1, 0x001B42, 10, 1, 0x02127F, 1 },  // DLC03MQ04 10 <- DLC03MQ06a 1
		{ 1, 0x001B42, 20, 1, 0x001B42, 1 },  // DLC03MQ04 20 <- DLC03MQ04 1
		{ 1, 0x001B42, 160, 1, 0x02127F, 1 },  // DLC03MQ04 160 <- DLC03MQ06a 1
		{ 1, 0x001B42, 180, 1, 0x02127F, 1 },  // DLC03MQ04 180 <- DLC03MQ06a 1
		{ 1, 0x001B42, 260, 1, 0x001B44, 1 },  // DLC03MQ04 260 <- DLC03MQ06 1
		{ 1, 0x001B42, 260, 1, 0x001B44, 3 },  // DLC03MQ04 260 <- DLC03MQ06 3
		{ 1, 0x001B42, 270, 1, 0x001B44, 1 },  // DLC03MQ04 270 <- DLC03MQ06 1
		{ 1, 0x001B42, 270, 1, 0x001B44, 3 },  // DLC03MQ04 270 <- DLC03MQ06 3
		{ 1, 0x001B42, 360, 1, 0x001B44, 1 },  // DLC03MQ04 360 <- DLC03MQ06 1
		{ 1, 0x001B42, 360, 1, 0x001B44, 2 },  // DLC03MQ04 360 <- DLC03MQ06 2
		{ 1, 0x001B43, 0, 1, 0x02127F, 1 },  // DLC03MQ05 0 <- DLC03MQ06a 1
		{ 1, 0x001B43, 1, 1, 0x02127F, 1 },  // DLC03MQ05 1 <- DLC03MQ06a 1
		{ 1, 0x001B43, 50, 1, 0x02127F, 1 },  // DLC03MQ05 50 <- DLC03MQ06a 1
		{ 1, 0x001B43, 250, 1, 0x02127F, 1 },  // DLC03MQ05 250 <- DLC03MQ06a 1
		{ 1, 0x001B44, 10, 1, 0x001B44, 1 },  // DLC03MQ06 10 <- DLC03MQ06 1
		{ 1, 0x001B44, 10, 1, 0x001B44, 3 },  // DLC03MQ06 10 <- DLC03MQ06 3
		{ 1, 0x001B44, 197, 1, 0x001B44, 1 },  // DLC03MQ06 197 <- DLC03MQ06 1
		{ 1, 0x001B44, 197, 1, 0x001B44, 2 },  // DLC03MQ06 197 <- DLC03MQ06 2
		{ 1, 0x004C8E, 50, 1, 0x02127F, 1 },  // DLC03CoA_DialogueNucleus 50 <- DLC03MQ06a 1
		{ 1, 0x004C8E, 60, 1, 0x001B44, 1 },  // DLC03CoA_DialogueNucleus 60 <- DLC03MQ06 1
		{ 1, 0x004C8E, 60, 1, 0x001B44, 2 },  // DLC03CoA_DialogueNucleus 60 <- DLC03MQ06 2
		{ 1, 0x004C8E, 60, 1, 0x001B44, 3 },  // DLC03CoA_DialogueNucleus 60 <- DLC03MQ06 3
		{ 1, 0x004C8E, 60, 1, 0x02127F, 1 },  // DLC03CoA_DialogueNucleus 60 <- DLC03MQ06a 1
		{ 1, 0x004C8F, 10, 1, 0x02127F, 1 },  // DLC03CoA_DialogueNucleusEntrance 10 <- DLC03MQ06a 1
		{ 1, 0x004C8F, 15, 1, 0x001B44, 1 },  // DLC03CoA_DialogueNucleusEntrance 15 <- DLC03MQ06 1
		{ 1, 0x004C8F, 15, 1, 0x001B44, 2 },  // DLC03CoA_DialogueNucleusEntrance 15 <- DLC03MQ06 2
		{ 1, 0x004C8F, 15, 1, 0x001B44, 3 },  // DLC03CoA_DialogueNucleusEntrance 15 <- DLC03MQ06 3
		{ 1, 0x004C8F, 15, 1, 0x004C8F, 3 },  // DLC03CoA_DialogueNucleusEntrance 15 <- DLC03CoA_DialogueNucleusEntrance 3
		{ 1, 0x004C8F, 15, 1, 0x00AFB1, 0 },  // DLC03CoA_DialogueNucleusEntrance 15 <- DLC03AtomM01 0
		{ 1, 0x004C8F, 15, 1, 0x02127F, 1 },  // DLC03CoA_DialogueNucleusEntrance 15 <- DLC03MQ06a 1
		{ 1, 0x004C8F, 20, 1, 0x001B44, 1 },  // DLC03CoA_DialogueNucleusEntrance 20 <- DLC03MQ06 1
		{ 1, 0x004C8F, 20, 1, 0x001B44, 2 },  // DLC03CoA_DialogueNucleusEntrance 20 <- DLC03MQ06 2
		{ 1, 0x004C8F, 20, 1, 0x001B44, 3 },  // DLC03CoA_DialogueNucleusEntrance 20 <- DLC03MQ06 3
		{ 1, 0x004C8F, 20, 1, 0x004C8F, 3 },  // DLC03CoA_DialogueNucleusEntrance 20 <- DLC03CoA_DialogueNucleusEntrance 3
		{ 1, 0x004C8F, 20, 1, 0x00AFB1, 0 },  // DLC03CoA_DialogueNucleusEntrance 20 <- DLC03AtomM01 0
		{ 1, 0x004C8F, 20, 1, 0x02127F, 1 },  // DLC03CoA_DialogueNucleusEntrance 20 <- DLC03MQ06a 1
		{ 1, 0x004C8F, 50, 1, 0x001B44, 1 },  // DLC03CoA_DialogueNucleusEntrance 50 <- DLC03MQ06 1
		{ 1, 0x004C8F, 50, 1, 0x001B44, 2 },  // DLC03CoA_DialogueNucleusEntrance 50 <- DLC03MQ06 2
		{ 1, 0x004C8F, 50, 1, 0x001B44, 3 },  // DLC03CoA_DialogueNucleusEntrance 50 <- DLC03MQ06 3
		{ 1, 0x004C8F, 50, 1, 0x004C8F, 3 },  // DLC03CoA_DialogueNucleusEntrance 50 <- DLC03CoA_DialogueNucleusEntrance 3
		{ 1, 0x004C8F, 50, 1, 0x00AFB1, 0 },  // DLC03CoA_DialogueNucleusEntrance 50 <- DLC03AtomM01 0
		{ 1, 0x004C8F, 50, 1, 0x02127F, 1 },  // DLC03CoA_DialogueNucleusEntrance 50 <- DLC03MQ06a 1
		{ 1, 0x004C8F, 55, 1, 0x001B44, 1 },  // DLC03CoA_DialogueNucleusEntrance 55 <- DLC03MQ06 1
		{ 1, 0x004C8F, 55, 1, 0x001B44, 2 },  // DLC03CoA_DialogueNucleusEntrance 55 <- DLC03MQ06 2
		{ 1, 0x004C8F, 55, 1, 0x001B44, 3 },  // DLC03CoA_DialogueNucleusEntrance 55 <- DLC03MQ06 3
		{ 1, 0x004C8F, 55, 1, 0x004C8F, 3 },  // DLC03CoA_DialogueNucleusEntrance 55 <- DLC03CoA_DialogueNucleusEntrance 3
		{ 1, 0x004C8F, 60, 1, 0x00AFB1, 0 },  // DLC03CoA_DialogueNucleusEntrance 60 <- DLC03AtomM01 0
		{ 1, 0x004C8F, 60, 1, 0x02127F, 1 },  // DLC03CoA_DialogueNucleusEntrance 60 <- DLC03MQ06a 1
		{ 1, 0x004C8F, 100, 1, 0x001B44, 1 },  // DLC03CoA_DialogueNucleusEntrance 100 <- DLC03MQ06 1
		{ 1, 0x004C8F, 100, 1, 0x001B44, 2 },  // DLC03CoA_DialogueNucleusEntrance 100 <- DLC03MQ06 2
		{ 1, 0x004C8F, 100, 1, 0x001B44, 3 },  // DLC03CoA_DialogueNucleusEntrance 100 <- DLC03MQ06 3
		{ 1, 0x004C8F, 100, 1, 0x004C8F, 3 },  // DLC03CoA_DialogueNucleusEntrance 100 <- DLC03CoA_DialogueNucleusEntrance 3
		{ 1, 0x004C8F, 100, 1, 0x00AFB1, 0 },  // DLC03CoA_DialogueNucleusEntrance 100 <- DLC03AtomM01 0
		{ 1, 0x004C8F, 100, 1, 0x02127F, 1 },  // DLC03CoA_DialogueNucleusEntrance 100 <- DLC03MQ06a 1
		{ 1, 0x004C8F, 110, 1, 0x001B44, 1 },  // DLC03CoA_DialogueNucleusEntrance 110 <- DLC03MQ06 1
		{ 1, 0x004C8F, 110, 1, 0x001B44, 2 },  // DLC03CoA_DialogueNucleusEntrance 110 <- DLC03MQ06 2
		{ 1, 0x004C8F, 110, 1, 0x001B44, 3 },  // DLC03CoA_DialogueNucleusEntrance 110 <- DLC03MQ06 3
		{ 1, 0x004C8F, 110, 1, 0x004C8F, 3 },  // DLC03CoA_DialogueNucleusEntrance 110 <- DLC03CoA_DialogueNucleusEntrance 3
		{ 1, 0x004C8F, 110, 1, 0x00AFB1, 0 },  // DLC03CoA_DialogueNucleusEntrance 110 <- DLC03AtomM01 0
		{ 1, 0x004C8F, 110, 1, 0x02127F, 1 },  // DLC03CoA_DialogueNucleusEntrance 110 <- DLC03MQ06a 1
		{ 1, 0x004C8F, 250, 1, 0x001B44, 1 },  // DLC03CoA_DialogueNucleusEntrance 250 <- DLC03MQ06 1
		{ 1, 0x004C8F, 250, 1, 0x001B44, 2 },  // DLC03CoA_DialogueNucleusEntrance 250 <- DLC03MQ06 2
		{ 1, 0x004C8F, 250, 1, 0x001B44, 3 },  // DLC03CoA_DialogueNucleusEntrance 250 <- DLC03MQ06 3
		{ 1, 0x004C8F, 250, 1, 0x004C8F, 3 },  // DLC03CoA_DialogueNucleusEntrance 250 <- DLC03CoA_DialogueNucleusEntrance 3
		{ 1, 0x004C8F, 250, 1, 0x00AFB1, 0 },  // DLC03CoA_DialogueNucleusEntrance 250 <- DLC03AtomM01 0
		{ 1, 0x004C8F, 250, 1, 0x02127F, 1 },  // DLC03CoA_DialogueNucleusEntrance 250 <- DLC03MQ06a 1
		{ 1, 0x0052B7, 100, 1, 0x02127F, 1 },  // DLC03AcadiaDialogue 100 <- DLC03MQ06a 1
		{ 1, 0x005BD7, 300, 1, 0x001B44, 1 },  // DLC03DialogueFarHarbor 300 <- DLC03MQ06 1
		{ 1, 0x005BD7, 300, 1, 0x001B44, 2 },  // DLC03DialogueFarHarbor 300 <- DLC03MQ06 2
		{ 1, 0x005BD7, 300, 1, 0x001B44, 3 },  // DLC03DialogueFarHarbor 300 <- DLC03MQ06 3
		{ 1, 0x005BD7, 300, 1, 0x02127F, 1 },  // DLC03DialogueFarHarbor 300 <- DLC03MQ06a 1
		{ 1, 0x005BD7, 500, 1, 0x001B44, 1 },  // DLC03DialogueFarHarbor 500 <- DLC03MQ06 1
		{ 1, 0x005BD7, 500, 1, 0x001B44, 2 },  // DLC03DialogueFarHarbor 500 <- DLC03MQ06 2
		{ 1, 0x005BD7, 500, 1, 0x001B44, 3 },  // DLC03DialogueFarHarbor 500 <- DLC03MQ06 3
		{ 1, 0x005BD7, 500, 1, 0x02127F, 1 },  // DLC03DialogueFarHarbor 500 <- DLC03MQ06a 1
		{ 1, 0x00A991, 1, 1, 0x00A991, 0 },  // DLC03FarHarborS01 1 <- DLC03FarHarborS01 0
		{ 1, 0x00A991, 50, 1, 0x00A991, 0 },  // DLC03FarHarborS01 50 <- DLC03FarHarborS01 0
		{ 1, 0x00A992, 1, 1, 0x001B44, 1 },  // DLC03FarHarborM01 1 <- DLC03MQ06 1
		{ 1, 0x00A992, 1, 1, 0x001B44, 2 },  // DLC03FarHarborM01 1 <- DLC03MQ06 2
		{ 1, 0x00A992, 1, 1, 0x001B44, 3 },  // DLC03FarHarborM01 1 <- DLC03MQ06 3
		{ 1, 0x00A992, 1, 1, 0x02127F, 1 },  // DLC03FarHarborM01 1 <- DLC03MQ06a 1
		{ 1, 0x00A992, 50, 1, 0x001B44, 1 },  // DLC03FarHarborM01 50 <- DLC03MQ06 1
		{ 1, 0x00A992, 50, 1, 0x001B44, 2 },  // DLC03FarHarborM01 50 <- DLC03MQ06 2
		{ 1, 0x00A992, 50, 1, 0x001B44, 3 },  // DLC03FarHarborM01 50 <- DLC03MQ06 3
		{ 1, 0x00A992, 50, 1, 0x02127F, 1 },  // DLC03FarHarborM01 50 <- DLC03MQ06a 1
		{ 1, 0x00AEC3, 1, 1, 0x00AEC3, 0 },  // DLC03FarHarborS02 1 <- DLC03FarHarborS02 0
		{ 1, 0x00AEC3, 50, 1, 0x00AEC3, 0 },  // DLC03FarHarborS02 50 <- DLC03FarHarborS02 0
		{ 1, 0x00AEC3, 200, 1, 0x00AEC3, 0 },  // DLC03FarHarborS02 200 <- DLC03FarHarborS02 0
		{ 1, 0x00AFB1, 10, 1, 0x001B44, 1 },  // DLC03AtomM01 10 <- DLC03MQ06 1
		{ 1, 0x00AFB1, 10, 1, 0x001B44, 2 },  // DLC03AtomM01 10 <- DLC03MQ06 2
		{ 1, 0x00AFB1, 10, 1, 0x001B44, 3 },  // DLC03AtomM01 10 <- DLC03MQ06 3
		{ 1, 0x00AFB1, 10, 1, 0x004C8F, 3 },  // DLC03AtomM01 10 <- DLC03CoA_DialogueNucleusEntrance 3
		{ 1, 0x00AFB1, 10, 1, 0x00AFB1, 0 },  // DLC03AtomM01 10 <- DLC03AtomM01 0
		{ 1, 0x00AFB1, 10, 1, 0x02127F, 1 },  // DLC03AtomM01 10 <- DLC03MQ06a 1
		{ 1, 0x00AFB1, 55, 1, 0x001B44, 1 },  // DLC03AtomM01 55 <- DLC03MQ06 1
		{ 1, 0x00AFB1, 55, 1, 0x001B44, 2 },  // DLC03AtomM01 55 <- DLC03MQ06 2
		{ 1, 0x00AFB1, 55, 1, 0x001B44, 3 },  // DLC03AtomM01 55 <- DLC03MQ06 3
		{ 1, 0x00AFB1, 100, 1, 0x001B44, 1 },  // DLC03AtomM01 100 <- DLC03MQ06 1
		{ 1, 0x00AFB1, 100, 1, 0x001B44, 2 },  // DLC03AtomM01 100 <- DLC03MQ06 2
		{ 1, 0x00AFB1, 100, 1, 0x001B44, 3 },  // DLC03AtomM01 100 <- DLC03MQ06 3
		{ 1, 0x00AFB1, 150, 1, 0x001B44, 1 },  // DLC03AtomM01 150 <- DLC03MQ06 1
		{ 1, 0x00AFB1, 150, 1, 0x001B44, 2 },  // DLC03AtomM01 150 <- DLC03MQ06 2
		{ 1, 0x00AFB1, 150, 1, 0x001B44, 3 },  // DLC03AtomM01 150 <- DLC03MQ06 3
		{ 1, 0x00AFB1, 150, 1, 0x02127F, 1 },  // DLC03AtomM01 150 <- DLC03MQ06a 1
		{ 1, 0x00AFB1, 725, 1, 0x001B44, 1 },  // DLC03AtomM01 725 <- DLC03MQ06 1
		{ 1, 0x00AFB1, 725, 1, 0x001B44, 2 },  // DLC03AtomM01 725 <- DLC03MQ06 2
		{ 1, 0x00AFB1, 725, 1, 0x001B44, 3 },  // DLC03AtomM01 725 <- DLC03MQ06 3
		{ 1, 0x00AFB1, 725, 1, 0x02127F, 1 },  // DLC03AtomM01 725 <- DLC03MQ06a 1
		{ 1, 0x013F38, 10, 1, 0x001B42, 1 },  // DLC03Acadia_Institute_Misc 10 <- DLC03MQ04 1
		{ 1, 0x013F38, 10, 1, 0x02127F, 1 },  // DLC03Acadia_Institute_Misc 10 <- DLC03MQ06a 1
		{ 1, 0x013F39, 10, 1, 0x02127F, 1 },  // DLC03Acadia_BoS 10 <- DLC03MQ06a 1
		{ 1, 0x013F39, 50, 1, 0x02127F, 1 },  // DLC03Acadia_BoS 50 <- DLC03MQ06a 1
		{ 1, 0x013F39, 100, 1, 0x02127F, 1 },  // DLC03Acadia_BoS 100 <- DLC03MQ06a 1
		{ 1, 0x013F3A, 1, 1, 0x001B42, 1 },  // DLC03Acadia_Institute 1 <- DLC03MQ04 1
		{ 1, 0x013F3A, 1, 1, 0x02127F, 1 },  // DLC03Acadia_Institute 1 <- DLC03MQ06a 1
		{ 1, 0x013F3A, 10, 1, 0x02127F, 1 },  // DLC03Acadia_Institute 10 <- DLC03MQ06a 1
		{ 1, 0x013F3A, 50, 1, 0x02127F, 1 },  // DLC03Acadia_Institute 50 <- DLC03MQ06a 1
		{ 1, 0x013F3A, 100, 1, 0x02127F, 1 },  // DLC03Acadia_Institute 100 <- DLC03MQ06a 1
		{ 1, 0x015366, 5, 1, 0x001B44, 1 },  // DLC03MQ06_NukeHandling 5 <- DLC03MQ06 1
		{ 1, 0x015366, 5, 1, 0x001B44, 3 },  // DLC03MQ06_NukeHandling 5 <- DLC03MQ06 3
		{ 1, 0x015366, 7, 1, 0x001B44, 1 },  // DLC03MQ06_NukeHandling 7 <- DLC03MQ06 1
		{ 1, 0x015366, 7, 1, 0x001B44, 3 },  // DLC03MQ06_NukeHandling 7 <- DLC03MQ06 3
		{ 1, 0x01AC2B, 2, 1, 0x001B44, 1 },  // DLC03MQ06_WindFarmHandling 2 <- DLC03MQ06 1
		{ 1, 0x01AC2B, 2, 1, 0x001B44, 2 },  // DLC03MQ06_WindFarmHandling 2 <- DLC03MQ06 2
		{ 1, 0x0203CC, 1, 1, 0x001B42, 1 },  // DLC03Acadia_RR 1 <- DLC03MQ04 1
		{ 1, 0x0203CC, 1, 1, 0x02127F, 1 },  // DLC03Acadia_RR 1 <- DLC03MQ06a 1
		{ 1, 0x0203CC, 500, 1, 0x02127F, 1 },  // DLC03Acadia_RR 500 <- DLC03MQ06a 1
		{ 1, 0x020BF1, 200, 1, 0x02127F, 1 },  // DLC03DialogueDiMA 200 <- DLC03MQ06a 1
		{ 1, 0x0316F2, 502, 1, 0x04B129, 0 },  // DLC03DialogueV118 502 <- DLC03_V118_Quest2 0
		{ 1, 0x0316F2, 1300, 1, 0x04B129, 0 },  // DLC03DialogueV118 1300 <- DLC03_V118_Quest2 0
		{ 1, 0x036761, 7, 1, 0x00AEC3, 0 },  // DLC03_V118_MiscObjectives 7 <- DLC03FarHarborS02 0
		{ 1, 0x036761, 7, 1, 0x02127F, 1 },  // DLC03_V118_MiscObjectives 7 <- DLC03MQ06a 1
		{ 1, 0x036762, 1000, 1, 0x00AEC3, 0 },  // DLC03_V118_PearlAvery 1000 <- DLC03FarHarborS02 0
		{ 1, 0x036762, 1000, 1, 0x02127F, 1 },  // DLC03_V118_PearlAvery 1000 <- DLC03MQ06a 1
		{ 1, 0x0423AA, 10, 1, 0x001B42, 1 },  // DLC03Acadia_BoS_Misc 10 <- DLC03MQ04 1
		{ 1, 0x0423AA, 10, 1, 0x02127F, 1 },  // DLC03Acadia_BoS_Misc 10 <- DLC03MQ06a 1
		{ 1, 0x043822, 10, 1, 0x001B44, 1 },  // DLC03MQ02Fight 10 <- DLC03MQ06 1
		{ 1, 0x043822, 10, 1, 0x001B44, 2 },  // DLC03MQ02Fight 10 <- DLC03MQ06 2
		{ 1, 0x043822, 10, 1, 0x001B44, 3 },  // DLC03MQ02Fight 10 <- DLC03MQ06 3
		{ 1, 0x043822, 10, 1, 0x02127F, 1 },  // DLC03MQ02Fight 10 <- DLC03MQ06a 1
		{ 1, 0x043822, 10, 1, 0x043822, 0 },  // DLC03MQ02Fight 10 <- DLC03MQ02Fight 0
		{ 1, 0x043822, 10, 1, 0x043822, 1 },  // DLC03MQ02Fight 10 <- DLC03MQ02Fight 1
		{ 1, 0x043822, 10, 1, 0x043822, 5 },  // DLC03MQ02Fight 10 <- DLC03MQ02Fight 5
		{ 1, 0x043822, 20, 1, 0x043822, 0 },  // DLC03MQ02Fight 20 <- DLC03MQ02Fight 0
		{ 1, 0x043822, 20, 1, 0x043822, 1 },  // DLC03MQ02Fight 20 <- DLC03MQ02Fight 1
		{ 1, 0x043822, 20, 1, 0x043822, 5 },  // DLC03MQ02Fight 20 <- DLC03MQ02Fight 5
		{ 1, 0x043822, 90, 1, 0x043822, 5 },  // DLC03MQ02Fight 90 <- DLC03MQ02Fight 5
		{ 1, 0x043822, 1000, 1, 0x001B44, 1 },  // DLC03MQ02Fight 1000 <- DLC03MQ06 1
		{ 1, 0x043822, 1000, 1, 0x001B44, 2 },  // DLC03MQ02Fight 1000 <- DLC03MQ06 2
		{ 1, 0x043822, 1000, 1, 0x001B44, 3 },  // DLC03MQ02Fight 1000 <- DLC03MQ06 3
		{ 1, 0x043822, 1000, 1, 0x02127F, 1 },  // DLC03MQ02Fight 1000 <- DLC03MQ06a 1
		{ 1, 0x04A686, 10, 1, 0x02127F, 1 },  // DLC03MQ05AcadiaStaging 10 <- DLC03MQ06a 1
		{ 1, 0x04E779, 1, 1, 0x001B44, 1 },  // DLC03FarHarborM03 1 <- DLC03MQ06 1
		{ 1, 0x04E779, 1, 1, 0x001B44, 2 },  // DLC03FarHarborM03 1 <- DLC03MQ06 2
		{ 1, 0x04E779, 1, 1, 0x001B44, 3 },  // DLC03FarHarborM03 1 <- DLC03MQ06 3
		{ 1, 0x04E779, 1, 1, 0x02127F, 1 },  // DLC03FarHarborM03 1 <- DLC03MQ06a 1
		{ 1, 0x04E779, 300, 1, 0x001B44, 1 },  // DLC03FarHarborM03 300 <- DLC03MQ06 1
		{ 1, 0x04E779, 300, 1, 0x001B44, 2 },  // DLC03FarHarborM03 300 <- DLC03MQ06 2
		{ 1, 0x04E779, 300, 1, 0x001B44, 3 },  // DLC03FarHarborM03 300 <- DLC03MQ06 3
		{ 1, 0x04E779, 300, 1, 0x02127F, 1 },  // DLC03FarHarborM03 300 <- DLC03MQ06a 1
		{ 1, 0x04E77A, 1, 1, 0x001B44, 1 },  // DLC03FarHarborM02 1 <- DLC03MQ06 1
		{ 1, 0x04E77A, 1, 1, 0x001B44, 2 },  // DLC03FarHarborM02 1 <- DLC03MQ06 2
		{ 1, 0x04E77A, 1, 1, 0x001B44, 3 },  // DLC03FarHarborM02 1 <- DLC03MQ06 3
		{ 1, 0x04E77A, 1, 1, 0x02127F, 1 },  // DLC03FarHarborM02 1 <- DLC03MQ06a 1
		{ 1, 0x04E77A, 100, 1, 0x001B44, 1 },  // DLC03FarHarborM02 100 <- DLC03MQ06 1
		{ 1, 0x04E77A, 100, 1, 0x001B44, 2 },  // DLC03FarHarborM02 100 <- DLC03MQ06 2
		{ 1, 0x04E77A, 100, 1, 0x001B44, 3 },  // DLC03FarHarborM02 100 <- DLC03MQ06 3
		{ 1, 0x04E77A, 160, 1, 0x001B44, 1 },  // DLC03FarHarborM02 160 <- DLC03MQ06 1
		{ 1, 0x04E77A, 160, 1, 0x001B44, 2 },  // DLC03FarHarborM02 160 <- DLC03MQ06 2
		{ 1, 0x04E77A, 160, 1, 0x001B44, 3 },  // DLC03FarHarborM02 160 <- DLC03MQ06 3
		{ 1, 0x04E77A, 160, 1, 0x02127F, 1 },  // DLC03FarHarborM02 160 <- DLC03MQ06a 1
		{ 1, 0x04E77A, 200, 1, 0x001B44, 1 },  // DLC03FarHarborM02 200 <- DLC03MQ06 1
		{ 1, 0x04E77A, 200, 1, 0x001B44, 2 },  // DLC03FarHarborM02 200 <- DLC03MQ06 2
		{ 1, 0x04E77A, 200, 1, 0x001B44, 3 },  // DLC03FarHarborM02 200 <- DLC03MQ06 3
		{ 1, 0x04E77A, 200, 1, 0x02127F, 1 },  // DLC03FarHarborM02 200 <- DLC03MQ06a 1
		{ 1, 0x04E77A, 300, 1, 0x001B44, 1 },  // DLC03FarHarborM02 300 <- DLC03MQ06 1
		{ 1, 0x04E77A, 300, 1, 0x001B44, 2 },  // DLC03FarHarborM02 300 <- DLC03MQ06 2
		{ 1, 0x04E77A, 300, 1, 0x001B44, 3 },  // DLC03FarHarborM02 300 <- DLC03MQ06 3
		{ 1, 0x04E77A, 300, 1, 0x02127F, 1 },  // DLC03FarHarborM02 300 <- DLC03MQ06a 1
		{ 1, 0x04E77A, 400, 1, 0x001B44, 1 },  // DLC03FarHarborM02 400 <- DLC03MQ06 1
		{ 1, 0x04E77A, 400, 1, 0x001B44, 2 },  // DLC03FarHarborM02 400 <- DLC03MQ06 2
		{ 1, 0x04E77A, 400, 1, 0x001B44, 3 },  // DLC03FarHarborM02 400 <- DLC03MQ06 3
		{ 1, 0x04E77A, 400, 1, 0x02127F, 1 },  // DLC03FarHarborM02 400 <- DLC03MQ06a 1
		{ 1, 0x04E77A, 595, 1, 0x001B44, 1 },  // DLC03FarHarborM02 595 <- DLC03MQ06 1
		{ 1, 0x04E77A, 595, 1, 0x001B44, 2 },  // DLC03FarHarborM02 595 <- DLC03MQ06 2
		{ 1, 0x04E77A, 595, 1, 0x001B44, 3 },  // DLC03FarHarborM02 595 <- DLC03MQ06 3
		{ 1, 0x04E77A, 595, 1, 0x02127F, 1 },  // DLC03FarHarborM02 595 <- DLC03MQ06a 1
		{ 1, 0x04E77A, 600, 1, 0x001B44, 1 },  // DLC03FarHarborM02 600 <- DLC03MQ06 1
		{ 1, 0x04E77A, 600, 1, 0x001B44, 2 },  // DLC03FarHarborM02 600 <- DLC03MQ06 2
		{ 1, 0x04E77A, 600, 1, 0x001B44, 3 },  // DLC03FarHarborM02 600 <- DLC03MQ06 3
		{ 1, 0x04E77A, 600, 1, 0x02127F, 1 },  // DLC03FarHarborM02 600 <- DLC03MQ06a 1
		{ 1, 0x0500E4, 10, 1, 0x001B44, 1 },  // DLC03CoA_QuestPointers 10 <- DLC03MQ06 1
		{ 1, 0x0500E4, 10, 1, 0x001B44, 2 },  // DLC03CoA_QuestPointers 10 <- DLC03MQ06 2
		{ 1, 0x0500E4, 10, 1, 0x001B44, 3 },  // DLC03CoA_QuestPointers 10 <- DLC03MQ06 3
		{ 1, 0x0500E4, 10, 1, 0x02127F, 1 },  // DLC03CoA_QuestPointers 10 <- DLC03MQ06a 1
		{ 1, 0x0500E4, 100, 1, 0x001B44, 1 },  // DLC03CoA_QuestPointers 100 <- DLC03MQ06 1
		{ 1, 0x0500E4, 100, 1, 0x001B44, 2 },  // DLC03CoA_QuestPointers 100 <- DLC03MQ06 2
		{ 1, 0x0500E4, 100, 1, 0x001B44, 3 },  // DLC03CoA_QuestPointers 100 <- DLC03MQ06 3
		{ 1, 0x0500E4, 100, 1, 0x02127F, 1 },  // DLC03CoA_QuestPointers 100 <- DLC03MQ06a 1
		{ 1, 0x0500E4, 200, 1, 0x001B44, 1 },  // DLC03CoA_QuestPointers 200 <- DLC03MQ06 1
		{ 1, 0x0500E4, 200, 1, 0x001B44, 2 },  // DLC03CoA_QuestPointers 200 <- DLC03MQ06 2
		{ 1, 0x0500E4, 200, 1, 0x001B44, 3 },  // DLC03CoA_QuestPointers 200 <- DLC03MQ06 3
		{ 1, 0x0500E4, 200, 1, 0x02127F, 1 },  // DLC03CoA_QuestPointers 200 <- DLC03MQ06a 1
		{ 1, 0x0500E4, 230, 1, 0x001B44, 1 },  // DLC03CoA_QuestPointers 230 <- DLC03MQ06 1
		{ 1, 0x0500E4, 230, 1, 0x001B44, 2 },  // DLC03CoA_QuestPointers 230 <- DLC03MQ06 2
		{ 1, 0x0500E4, 230, 1, 0x001B44, 3 },  // DLC03CoA_QuestPointers 230 <- DLC03MQ06 3
		{ 1, 0x0500E4, 230, 1, 0x02127F, 1 },  // DLC03CoA_QuestPointers 230 <- DLC03MQ06a 1
		{ 1, 0x0500E4, 240, 1, 0x001B44, 1 },  // DLC03CoA_QuestPointers 240 <- DLC03MQ06 1
		{ 1, 0x0500E4, 240, 1, 0x001B44, 2 },  // DLC03CoA_QuestPointers 240 <- DLC03MQ06 2
		{ 1, 0x0500E4, 240, 1, 0x001B44, 3 },  // DLC03CoA_QuestPointers 240 <- DLC03MQ06 3
		{ 1, 0x0500E4, 240, 1, 0x02127F, 1 },  // DLC03CoA_QuestPointers 240 <- DLC03MQ06a 1
		{ 1, 0x0500E4, 250, 1, 0x001B44, 1 },  // DLC03CoA_QuestPointers 250 <- DLC03MQ06 1
		{ 1, 0x0500E4, 250, 1, 0x001B44, 2 },  // DLC03CoA_QuestPointers 250 <- DLC03MQ06 2
		{ 1, 0x0500E4, 250, 1, 0x001B44, 3 },  // DLC03CoA_QuestPointers 250 <- DLC03MQ06 3
		{ 1, 0x0500E4, 250, 1, 0x02127F, 1 },  // DLC03CoA_QuestPointers 250 <- DLC03MQ06a 1
		{ 1, 0x0500E4, 600, 1, 0x001B44, 1 },  // DLC03CoA_QuestPointers 600 <- DLC03MQ06 1
		{ 1, 0x0500E4, 600, 1, 0x001B44, 2 },  // DLC03CoA_QuestPointers 600 <- DLC03MQ06 2
		{ 1, 0x0500E4, 600, 1, 0x001B44, 3 },  // DLC03CoA_QuestPointers 600 <- DLC03MQ06 3
		{ 1, 0x0500E4, 600, 1, 0x02127F, 1 },  // DLC03CoA_QuestPointers 600 <- DLC03MQ06a 1
		{ 1, 0x05D37B, 10, 1, 0x001B44, 1 },  // DLC03AtomM01_CombatStop 10 <- DLC03MQ06 1
		{ 1, 0x05D37B, 10, 1, 0x001B44, 2 },  // DLC03AtomM01_CombatStop 10 <- DLC03MQ06 2
		{ 1, 0x05D37B, 10, 1, 0x001B44, 3 },  // DLC03AtomM01_CombatStop 10 <- DLC03MQ06 3
		{ 1, 0x05D37B, 10, 1, 0x02127F, 1 },  // DLC03AtomM01_CombatStop 10 <- DLC03MQ06a 1
		{ 1, 0x05D37B, 10, 1, 0x05D37B, 1 },  // DLC03AtomM01_CombatStop 10 <- DLC03AtomM01_CombatStop 1
		{ 1, 0x05D37B, 100, 1, 0x001B44, 1 },  // DLC03AtomM01_CombatStop 100 <- DLC03MQ06 1
		{ 1, 0x05D37B, 100, 1, 0x001B44, 2 },  // DLC03AtomM01_CombatStop 100 <- DLC03MQ06 2
		{ 1, 0x05D37B, 100, 1, 0x001B44, 3 },  // DLC03AtomM01_CombatStop 100 <- DLC03MQ06 3
		{ 1, 0x05D37B, 100, 1, 0x02127F, 1 },  // DLC03AtomM01_CombatStop 100 <- DLC03MQ06a 1
		{ 1, 0x05D37B, 100, 1, 0x05D37B, 1 },  // DLC03AtomM01_CombatStop 100 <- DLC03AtomM01_CombatStop 1
		{ 1, 0x05D37B, 1000, 1, 0x001B44, 1 },  // DLC03AtomM01_CombatStop 1000 <- DLC03MQ06 1
		{ 1, 0x05D37B, 1000, 1, 0x001B44, 2 },  // DLC03AtomM01_CombatStop 1000 <- DLC03MQ06 2
		{ 1, 0x05D37B, 1000, 1, 0x001B44, 3 },  // DLC03AtomM01_CombatStop 1000 <- DLC03MQ06 3
		{ 1, 0x05D37B, 1000, 1, 0x02127F, 1 },  // DLC03AtomM01_CombatStop 1000 <- DLC03MQ06a 1
		{ 1, 0x05D37B, 1000, 1, 0x05D37B, 1 },  // DLC03AtomM01_CombatStop 1000 <- DLC03AtomM01_CombatStop 1
		{ 2, 0x000801, 10, 2, 0x000801, 0 },  // DLC01MQ02 10 <- DLC01MQ02 0
		{ 2, 0x000801, 10, 2, 0x0008BB, 0 },  // DLC01MQ02 10 <- DLC01Lair 0
		{ 2, 0x000801, 10, 2, 0x0008BB, 1 },  // DLC01MQ02 10 <- DLC01Lair 1
		{ 2, 0x000801, 10, 2, 0x0008BB, 3 },  // DLC01MQ02 10 <- DLC01Lair 3
		{ 2, 0x000801, 10, 2, 0x0008BB, 4 },  // DLC01MQ02 10 <- DLC01Lair 4
		{ 2, 0x000801, 10, 2, 0x0008BB, 5 },  // DLC01MQ02 10 <- DLC01Lair 5
		{ 2, 0x000801, 10, 2, 0x0008BB, 6 },  // DLC01MQ02 10 <- DLC01Lair 6
		{ 2, 0x000801, 10, 2, 0x0008BB, 7 },  // DLC01MQ02 10 <- DLC01Lair 7
		{ 2, 0x000801, 10, 2, 0x0008BB, 8 },  // DLC01MQ02 10 <- DLC01Lair 8
		{ 2, 0x000801, 10, 2, 0x0010F5, 0 },  // DLC01MQ02 10 <- DLC01MQ05 0
		{ 2, 0x000801, 10, 2, 0x002833, 0 },  // DLC01MQ02 10 <- DLC01MQ04 0
		{ 2, 0x000801, 10, 2, 0x002833, 1 },  // DLC01MQ02 10 <- DLC01MQ04 1
		{ 2, 0x000801, 10, 2, 0x002833, 2 },  // DLC01MQ02 10 <- DLC01MQ04 2
		{ 2, 0x000801, 10, 2, 0x002833, 3 },  // DLC01MQ02 10 <- DLC01MQ04 3
		{ 2, 0x000801, 2100, 2, 0x000801, 0 },  // DLC01MQ02 2100 <- DLC01MQ02 0
		{ 2, 0x000801, 2100, 2, 0x0008BB, 0 },  // DLC01MQ02 2100 <- DLC01Lair 0
		{ 2, 0x000801, 2100, 2, 0x0008BB, 1 },  // DLC01MQ02 2100 <- DLC01Lair 1
		{ 2, 0x000801, 2100, 2, 0x0008BB, 3 },  // DLC01MQ02 2100 <- DLC01Lair 3
		{ 2, 0x000801, 2100, 2, 0x0008BB, 4 },  // DLC01MQ02 2100 <- DLC01Lair 4
		{ 2, 0x000801, 2100, 2, 0x0008BB, 5 },  // DLC01MQ02 2100 <- DLC01Lair 5
		{ 2, 0x000801, 2100, 2, 0x0008BB, 6 },  // DLC01MQ02 2100 <- DLC01Lair 6
		{ 2, 0x000801, 2100, 2, 0x0008BB, 7 },  // DLC01MQ02 2100 <- DLC01Lair 7
		{ 2, 0x000801, 2100, 2, 0x0008BB, 8 },  // DLC01MQ02 2100 <- DLC01Lair 8
		{ 2, 0x000801, 2100, 2, 0x0010F5, 0 },  // DLC01MQ02 2100 <- DLC01MQ05 0
		{ 2, 0x000801, 2100, 2, 0x002833, 0 },  // DLC01MQ02 2100 <- DLC01MQ04 0
		{ 2, 0x000801, 2100, 2, 0x002833, 1 },  // DLC01MQ02 2100 <- DLC01MQ04 1
		{ 2, 0x000801, 2100, 2, 0x002833, 2 },  // DLC01MQ02 2100 <- DLC01MQ04 2
		{ 2, 0x000801, 2100, 2, 0x002833, 3 },  // DLC01MQ02 2100 <- DLC01MQ04 3
		{ 2, 0x000801, 2200, 2, 0x0010F5, 0 },  // DLC01MQ02 2200 <- DLC01MQ05 0
		{ 2, 0x000801, 2200, 2, 0x002833, 0 },  // DLC01MQ02 2200 <- DLC01MQ04 0
		{ 2, 0x000801, 2200, 2, 0x002833, 1 },  // DLC01MQ02 2200 <- DLC01MQ04 1
		{ 2, 0x000801, 2200, 2, 0x002833, 2 },  // DLC01MQ02 2200 <- DLC01MQ04 2
		{ 2, 0x000801, 2200, 2, 0x002833, 3 },  // DLC01MQ02 2200 <- DLC01MQ04 3
		{ 2, 0x000801, 2400, 2, 0x0010F5, 0 },  // DLC01MQ02 2400 <- DLC01MQ05 0
		{ 2, 0x000801, 2400, 2, 0x002833, 0 },  // DLC01MQ02 2400 <- DLC01MQ04 0
		{ 2, 0x000801, 2400, 2, 0x002833, 1 },  // DLC01MQ02 2400 <- DLC01MQ04 1
		{ 2, 0x000801, 2400, 2, 0x002833, 2 },  // DLC01MQ02 2400 <- DLC01MQ04 2
		{ 2, 0x000801, 2400, 2, 0x002833, 3 },  // DLC01MQ02 2400 <- DLC01MQ04 3
		{ 2, 0x000801, 2500, 2, 0x0010F5, 0 },  // DLC01MQ02 2500 <- DLC01MQ05 0
		{ 2, 0x000801, 2500, 2, 0x002833, 0 },  // DLC01MQ02 2500 <- DLC01MQ04 0
		{ 2, 0x000801, 2500, 2, 0x002833, 1 },  // DLC01MQ02 2500 <- DLC01MQ04 1
		{ 2, 0x000801, 2500, 2, 0x002833, 2 },  // DLC01MQ02 2500 <- DLC01MQ04 2
		{ 2, 0x000801, 2500, 2, 0x002833, 3 },  // DLC01MQ02 2500 <- DLC01MQ04 3
		{ 2, 0x000801, 2600, 2, 0x0010F5, 0 },  // DLC01MQ02 2600 <- DLC01MQ05 0
		{ 2, 0x000801, 2600, 2, 0x002833, 0 },  // DLC01MQ02 2600 <- DLC01MQ04 0
		{ 2, 0x000801, 2600, 2, 0x002833, 1 },  // DLC01MQ02 2600 <- DLC01MQ04 1
		{ 2, 0x000801, 2600, 2, 0x002833, 2 },  // DLC01MQ02 2600 <- DLC01MQ04 2
		{ 2, 0x000801, 2600, 2, 0x002833, 3 },  // DLC01MQ02 2600 <- DLC01MQ04 3
		{ 2, 0x000801, 2800, 2, 0x0010F5, 0 },  // DLC01MQ02 2800 <- DLC01MQ05 0
		{ 2, 0x000801, 2800, 2, 0x002833, 0 },  // DLC01MQ02 2800 <- DLC01MQ04 0
		{ 2, 0x000801, 2800, 2, 0x002833, 1 },  // DLC01MQ02 2800 <- DLC01MQ04 1
		{ 2, 0x000801, 2800, 2, 0x002833, 2 },  // DLC01MQ02 2800 <- DLC01MQ04 2
		{ 2, 0x000801, 2800, 2, 0x002833, 3 },  // DLC01MQ02 2800 <- DLC01MQ04 3
		{ 2, 0x000801, 2900, 2, 0x0010F5, 0 },  // DLC01MQ02 2900 <- DLC01MQ05 0
		{ 2, 0x000801, 2900, 2, 0x002833, 0 },  // DLC01MQ02 2900 <- DLC01MQ04 0
		{ 2, 0x000801, 2900, 2, 0x002833, 1 },  // DLC01MQ02 2900 <- DLC01MQ04 1
		{ 2, 0x000801, 2900, 2, 0x002833, 2 },  // DLC01MQ02 2900 <- DLC01MQ04 2
		{ 2, 0x000801, 2900, 2, 0x002833, 3 },  // DLC01MQ02 2900 <- DLC01MQ04 3
		{ 2, 0x000801, 2950, 2, 0x0010F5, 0 },  // DLC01MQ02 2950 <- DLC01MQ05 0
		{ 2, 0x000801, 2950, 2, 0x002833, 0 },  // DLC01MQ02 2950 <- DLC01MQ04 0
		{ 2, 0x000801, 2950, 2, 0x002833, 1 },  // DLC01MQ02 2950 <- DLC01MQ04 1
		{ 2, 0x000801, 2950, 2, 0x002833, 2 },  // DLC01MQ02 2950 <- DLC01MQ04 2
		{ 2, 0x000801, 2950, 2, 0x002833, 3 },  // DLC01MQ02 2950 <- DLC01MQ04 3
		{ 2, 0x000801, 3000, 2, 0x0008BB, 0 },  // DLC01MQ02 3000 <- DLC01Lair 0
		{ 2, 0x000801, 3000, 2, 0x0008BB, 1 },  // DLC01MQ02 3000 <- DLC01Lair 1
		{ 2, 0x000801, 3000, 2, 0x0008BB, 3 },  // DLC01MQ02 3000 <- DLC01Lair 3
		{ 2, 0x000801, 3000, 2, 0x0008BB, 4 },  // DLC01MQ02 3000 <- DLC01Lair 4
		{ 2, 0x000801, 3000, 2, 0x0008BB, 5 },  // DLC01MQ02 3000 <- DLC01Lair 5
		{ 2, 0x000801, 3000, 2, 0x0008BB, 6 },  // DLC01MQ02 3000 <- DLC01Lair 6
		{ 2, 0x000801, 3000, 2, 0x0008BB, 7 },  // DLC01MQ02 3000 <- DLC01Lair 7
		{ 2, 0x000801, 3000, 2, 0x0008BB, 8 },  // DLC01MQ02 3000 <- DLC01Lair 8
		{ 2, 0x000801, 3000, 2, 0x0010F5, 0 },  // DLC01MQ02 3000 <- DLC01MQ05 0
		{ 2, 0x000801, 3000, 2, 0x002833, 0 },  // DLC01MQ02 3000 <- DLC01MQ04 0
		{ 2, 0x000801, 3000, 2, 0x002833, 1 },  // DLC01MQ02 3000 <- DLC01MQ04 1
		{ 2, 0x000801, 3000, 2, 0x002833, 2 },  // DLC01MQ02 3000 <- DLC01MQ04 2
		{ 2, 0x000801, 3000, 2, 0x002833, 3 },  // DLC01MQ02 3000 <- DLC01MQ04 3
		{ 2, 0x000806, 10, 2, 0x000801, 0 },  // DLC01MQ01 10 <- DLC01MQ02 0
		{ 2, 0x000806, 10, 2, 0x000806, 0 },  // DLC01MQ01 10 <- DLC01MQ01 0
		{ 2, 0x000806, 10, 2, 0x0008BB, 0 },  // DLC01MQ01 10 <- DLC01Lair 0
		{ 2, 0x000806, 10, 2, 0x0008BB, 1 },  // DLC01MQ01 10 <- DLC01Lair 1
		{ 2, 0x000806, 10, 2, 0x0008BB, 3 },  // DLC01MQ01 10 <- DLC01Lair 3
		{ 2, 0x000806, 10, 2, 0x0008BB, 4 },  // DLC01MQ01 10 <- DLC01Lair 4
		{ 2, 0x000806, 10, 2, 0x0008BB, 5 },  // DLC01MQ01 10 <- DLC01Lair 5
		{ 2, 0x000806, 10, 2, 0x0008BB, 6 },  // DLC01MQ01 10 <- DLC01Lair 6
		{ 2, 0x000806, 10, 2, 0x0008BB, 7 },  // DLC01MQ01 10 <- DLC01Lair 7
		{ 2, 0x000806, 10, 2, 0x0008BB, 8 },  // DLC01MQ01 10 <- DLC01Lair 8
		{ 2, 0x000806, 10, 2, 0x0010F5, 0 },  // DLC01MQ01 10 <- DLC01MQ05 0
		{ 2, 0x000806, 10, 2, 0x002833, 0 },  // DLC01MQ01 10 <- DLC01MQ04 0
		{ 2, 0x000806, 10, 2, 0x002833, 1 },  // DLC01MQ01 10 <- DLC01MQ04 1
		{ 2, 0x000806, 10, 2, 0x002833, 2 },  // DLC01MQ01 10 <- DLC01MQ04 2
		{ 2, 0x000806, 10, 2, 0x002833, 3 },  // DLC01MQ01 10 <- DLC01MQ04 3
		{ 2, 0x000806, 2100, 2, 0x000801, 0 },  // DLC01MQ01 2100 <- DLC01MQ02 0
		{ 2, 0x000806, 2100, 2, 0x000806, 0 },  // DLC01MQ01 2100 <- DLC01MQ01 0
		{ 2, 0x000806, 2100, 2, 0x0008BB, 0 },  // DLC01MQ01 2100 <- DLC01Lair 0
		{ 2, 0x000806, 2100, 2, 0x0008BB, 1 },  // DLC01MQ01 2100 <- DLC01Lair 1
		{ 2, 0x000806, 2100, 2, 0x0008BB, 3 },  // DLC01MQ01 2100 <- DLC01Lair 3
		{ 2, 0x000806, 2100, 2, 0x0008BB, 4 },  // DLC01MQ01 2100 <- DLC01Lair 4
		{ 2, 0x000806, 2100, 2, 0x0008BB, 5 },  // DLC01MQ01 2100 <- DLC01Lair 5
		{ 2, 0x000806, 2100, 2, 0x0008BB, 6 },  // DLC01MQ01 2100 <- DLC01Lair 6
		{ 2, 0x000806, 2100, 2, 0x0008BB, 7 },  // DLC01MQ01 2100 <- DLC01Lair 7
		{ 2, 0x000806, 2100, 2, 0x0008BB, 8 },  // DLC01MQ01 2100 <- DLC01Lair 8
		{ 2, 0x000806, 2100, 2, 0x0010F5, 0 },  // DLC01MQ01 2100 <- DLC01MQ05 0
		{ 2, 0x000806, 2100, 2, 0x002833, 0 },  // DLC01MQ01 2100 <- DLC01MQ04 0
		{ 2, 0x000806, 2100, 2, 0x002833, 1 },  // DLC01MQ01 2100 <- DLC01MQ04 1
		{ 2, 0x000806, 2100, 2, 0x002833, 2 },  // DLC01MQ01 2100 <- DLC01MQ04 2
		{ 2, 0x000806, 2100, 2, 0x002833, 3 },  // DLC01MQ01 2100 <- DLC01MQ04 3
		{ 2, 0x000806, 2200, 2, 0x000801, 0 },  // DLC01MQ01 2200 <- DLC01MQ02 0
		{ 2, 0x000806, 2200, 2, 0x0010F5, 0 },  // DLC01MQ01 2200 <- DLC01MQ05 0
		{ 2, 0x000806, 2200, 2, 0x002833, 0 },  // DLC01MQ01 2200 <- DLC01MQ04 0
		{ 2, 0x000806, 2200, 2, 0x002833, 1 },  // DLC01MQ01 2200 <- DLC01MQ04 1
		{ 2, 0x000806, 2200, 2, 0x002833, 2 },  // DLC01MQ01 2200 <- DLC01MQ04 2
		{ 2, 0x000806, 2200, 2, 0x002833, 3 },  // DLC01MQ01 2200 <- DLC01MQ04 3
		{ 2, 0x000806, 2300, 2, 0x000801, 0 },  // DLC01MQ01 2300 <- DLC01MQ02 0
		{ 2, 0x000806, 2300, 2, 0x0010F5, 0 },  // DLC01MQ01 2300 <- DLC01MQ05 0
		{ 2, 0x000806, 2300, 2, 0x002833, 0 },  // DLC01MQ01 2300 <- DLC01MQ04 0
		{ 2, 0x000806, 2300, 2, 0x002833, 1 },  // DLC01MQ01 2300 <- DLC01MQ04 1
		{ 2, 0x000806, 2300, 2, 0x002833, 2 },  // DLC01MQ01 2300 <- DLC01MQ04 2
		{ 2, 0x000806, 2300, 2, 0x002833, 3 },  // DLC01MQ01 2300 <- DLC01MQ04 3
		{ 2, 0x000806, 2400, 2, 0x000801, 0 },  // DLC01MQ01 2400 <- DLC01MQ02 0
		{ 2, 0x000806, 2400, 2, 0x0010F5, 0 },  // DLC01MQ01 2400 <- DLC01MQ05 0
		{ 2, 0x000806, 2400, 2, 0x002833, 0 },  // DLC01MQ01 2400 <- DLC01MQ04 0
		{ 2, 0x000806, 2400, 2, 0x002833, 1 },  // DLC01MQ01 2400 <- DLC01MQ04 1
		{ 2, 0x000806, 2400, 2, 0x002833, 2 },  // DLC01MQ01 2400 <- DLC01MQ04 2
		{ 2, 0x000806, 2400, 2, 0x002833, 3 },  // DLC01MQ01 2400 <- DLC01MQ04 3
		{ 2, 0x000806, 2430, 2, 0x000801, 0 },  // DLC01MQ01 2430 <- DLC01MQ02 0
		{ 2, 0x000806, 2430, 2, 0x0010F5, 0 },  // DLC01MQ01 2430 <- DLC01MQ05 0
		{ 2, 0x000806, 2430, 2, 0x002833, 0 },  // DLC01MQ01 2430 <- DLC01MQ04 0
		{ 2, 0x000806, 2430, 2, 0x002833, 1 },  // DLC01MQ01 2430 <- DLC01MQ04 1
		{ 2, 0x000806, 2430, 2, 0x002833, 2 },  // DLC01MQ01 2430 <- DLC01MQ04 2
		{ 2, 0x000806, 2430, 2, 0x002833, 3 },  // DLC01MQ01 2430 <- DLC01MQ04 3
		{ 2, 0x000806, 3000, 2, 0x000801, 0 },  // DLC01MQ01 3000 <- DLC01MQ02 0
		{ 2, 0x000806, 3000, 2, 0x0008BB, 0 },  // DLC01MQ01 3000 <- DLC01Lair 0
		{ 2, 0x000806, 3000, 2, 0x0008BB, 1 },  // DLC01MQ01 3000 <- DLC01Lair 1
		{ 2, 0x000806, 3000, 2, 0x0008BB, 3 },  // DLC01MQ01 3000 <- DLC01Lair 3
		{ 2, 0x000806, 3000, 2, 0x0008BB, 4 },  // DLC01MQ01 3000 <- DLC01Lair 4
		{ 2, 0x000806, 3000, 2, 0x0008BB, 5 },  // DLC01MQ01 3000 <- DLC01Lair 5
		{ 2, 0x000806, 3000, 2, 0x0008BB, 6 },  // DLC01MQ01 3000 <- DLC01Lair 6
		{ 2, 0x000806, 3000, 2, 0x0008BB, 7 },  // DLC01MQ01 3000 <- DLC01Lair 7
		{ 2, 0x000806, 3000, 2, 0x0008BB, 8 },  // DLC01MQ01 3000 <- DLC01Lair 8
		{ 2, 0x000806, 3000, 2, 0x0010F5, 0 },  // DLC01MQ01 3000 <- DLC01MQ05 0
		{ 2, 0x000806, 3000, 2, 0x002833, 0 },  // DLC01MQ01 3000 <- DLC01MQ04 0
		{ 2, 0x000806, 3000, 2, 0x002833, 1 },  // DLC01MQ01 3000 <- DLC01MQ04 1
		{ 2, 0x000806, 3000, 2, 0x002833, 2 },  // DLC01MQ01 3000 <- DLC01MQ04 2
		{ 2, 0x000806, 3000, 2, 0x002833, 3 },  // DLC01MQ01 3000 <- DLC01MQ04 3
		{ 2, 0x0008BA, 20, 2, 0x0008BB, 0 },  // DLC01MasterQuest 20 <- DLC01Lair 0
		{ 2, 0x0008BA, 20, 2, 0x0008BB, 1 },  // DLC01MasterQuest 20 <- DLC01Lair 1
		{ 2, 0x0008BA, 20, 2, 0x0008BB, 3 },  // DLC01MasterQuest 20 <- DLC01Lair 3
		{ 2, 0x0008BA, 20, 2, 0x0008BB, 4 },  // DLC01MasterQuest 20 <- DLC01Lair 4
		{ 2, 0x0008BA, 20, 2, 0x0008BB, 5 },  // DLC01MasterQuest 20 <- DLC01Lair 5
		{ 2, 0x0008BA, 20, 2, 0x0008BB, 6 },  // DLC01MasterQuest 20 <- DLC01Lair 6
		{ 2, 0x0008BA, 20, 2, 0x0008BB, 7 },  // DLC01MasterQuest 20 <- DLC01Lair 7
		{ 2, 0x0008BA, 20, 2, 0x0008BB, 8 },  // DLC01MasterQuest 20 <- DLC01Lair 8
		{ 2, 0x0008BA, 20, 2, 0x0010F5, 0 },  // DLC01MasterQuest 20 <- DLC01MQ05 0
		{ 2, 0x0008BA, 20, 2, 0x002833, 0 },  // DLC01MasterQuest 20 <- DLC01MQ04 0
		{ 2, 0x0008BA, 20, 2, 0x002833, 1 },  // DLC01MasterQuest 20 <- DLC01MQ04 1
		{ 2, 0x0008BA, 20, 2, 0x002833, 2 },  // DLC01MasterQuest 20 <- DLC01MQ04 2
		{ 2, 0x0008BA, 20, 2, 0x002833, 3 },  // DLC01MasterQuest 20 <- DLC01MQ04 3
		{ 2, 0x0008BA, 100, 2, 0x0008BB, 0 },  // DLC01MasterQuest 100 <- DLC01Lair 0
		{ 2, 0x0008BA, 100, 2, 0x0008BB, 1 },  // DLC01MasterQuest 100 <- DLC01Lair 1
		{ 2, 0x0008BA, 100, 2, 0x0008BB, 3 },  // DLC01MasterQuest 100 <- DLC01Lair 3
		{ 2, 0x0008BA, 100, 2, 0x0008BB, 4 },  // DLC01MasterQuest 100 <- DLC01Lair 4
		{ 2, 0x0008BA, 100, 2, 0x0008BB, 5 },  // DLC01MasterQuest 100 <- DLC01Lair 5
		{ 2, 0x0008BA, 100, 2, 0x0008BB, 6 },  // DLC01MasterQuest 100 <- DLC01Lair 6
		{ 2, 0x0008BA, 100, 2, 0x0008BB, 7 },  // DLC01MasterQuest 100 <- DLC01Lair 7
		{ 2, 0x0008BA, 100, 2, 0x0008BB, 8 },  // DLC01MasterQuest 100 <- DLC01Lair 8
		{ 2, 0x0008BA, 100, 2, 0x0008BB, 9 },  // DLC01MasterQuest 100 <- DLC01Lair 9
		{ 2, 0x0008BA, 320, 2, 0x000801, 0 },  // DLC01MasterQuest 320 <- DLC01MQ02 0
		{ 2, 0x0008BA, 320, 2, 0x0008BB, 0 },  // DLC01MasterQuest 320 <- DLC01Lair 0
		{ 2, 0x0008BA, 320, 2, 0x0008BB, 1 },  // DLC01MasterQuest 320 <- DLC01Lair 1
		{ 2, 0x0008BA, 320, 2, 0x0008BB, 3 },  // DLC01MasterQuest 320 <- DLC01Lair 3
		{ 2, 0x0008BA, 320, 2, 0x0008BB, 4 },  // DLC01MasterQuest 320 <- DLC01Lair 4
		{ 2, 0x0008BA, 320, 2, 0x0008BB, 5 },  // DLC01MasterQuest 320 <- DLC01Lair 5
		{ 2, 0x0008BA, 320, 2, 0x0008BB, 6 },  // DLC01MasterQuest 320 <- DLC01Lair 6
		{ 2, 0x0008BA, 320, 2, 0x0008BB, 7 },  // DLC01MasterQuest 320 <- DLC01Lair 7
		{ 2, 0x0008BA, 320, 2, 0x0008BB, 8 },  // DLC01MasterQuest 320 <- DLC01Lair 8
		{ 2, 0x0008BA, 320, 2, 0x0010F5, 0 },  // DLC01MasterQuest 320 <- DLC01MQ05 0
		{ 2, 0x0008BA, 320, 2, 0x002833, 0 },  // DLC01MasterQuest 320 <- DLC01MQ04 0
		{ 2, 0x0008BA, 320, 2, 0x002833, 1 },  // DLC01MasterQuest 320 <- DLC01MQ04 1
		{ 2, 0x0008BA, 320, 2, 0x002833, 2 },  // DLC01MasterQuest 320 <- DLC01MQ04 2
		{ 2, 0x0008BA, 320, 2, 0x002833, 3 },  // DLC01MasterQuest 320 <- DLC01MQ04 3
		{ 2, 0x0008BB, 10, 2, 0x0008BB, 0 },  // DLC01Lair 10 <- DLC01Lair 0
		{ 2, 0x0008BB, 10, 2, 0x0008BB, 1 },  // DLC01Lair 10 <- DLC01Lair 1
		{ 2, 0x0008BB, 10, 2, 0x0008BB, 3 },  // DLC01Lair 10 <- DLC01Lair 3
		{ 2, 0x0008BB, 10, 2, 0x0008BB, 4 },  // DLC01Lair 10 <- DLC01Lair 4
		{ 2, 0x0008BB, 10, 2, 0x0008BB, 5 },  // DLC01Lair 10 <- DLC01Lair 5
		{ 2, 0x0008BB, 10, 2, 0x0008BB, 6 },  // DLC01Lair 10 <- DLC01Lair 6
		{ 2, 0x0008BB, 10, 2, 0x0008BB, 7 },  // DLC01Lair 10 <- DLC01Lair 7
		{ 2, 0x0008BB, 10, 2, 0x0008BB, 8 },  // DLC01Lair 10 <- DLC01Lair 8
		{ 2, 0x0008BB, 10, 2, 0x0008BB, 9 },  // DLC01Lair 10 <- DLC01Lair 9
		{ 2, 0x0008BB, 100, 2, 0x0008BB, 6 },  // DLC01Lair 100 <- DLC01Lair 6
		{ 2, 0x0008BB, 1000, 2, 0x0008BB, 7 },  // DLC01Lair 1000 <- DLC01Lair 7
		{ 2, 0x0008BB, 1000, 2, 0x0008BB, 8 },  // DLC01Lair 1000 <- DLC01Lair 8
		{ 2, 0x0008BB, 1100, 2, 0x0008BB, 7 },  // DLC01Lair 1100 <- DLC01Lair 7
		{ 2, 0x0008BB, 1100, 2, 0x0008BB, 8 },  // DLC01Lair 1100 <- DLC01Lair 8
		{ 2, 0x0008BB, 1110, 2, 0x0008BB, 7 },  // DLC01Lair 1110 <- DLC01Lair 7
		{ 2, 0x0008BB, 1110, 2, 0x0008BB, 8 },  // DLC01Lair 1110 <- DLC01Lair 8
		{ 2, 0x0008BB, 1199, 2, 0x0008BB, 7 },  // DLC01Lair 1199 <- DLC01Lair 7
		{ 2, 0x0008BB, 1199, 2, 0x0008BB, 8 },  // DLC01Lair 1199 <- DLC01Lair 8
		{ 2, 0x0008BB, 1200, 2, 0x0008BB, 8 },  // DLC01Lair 1200 <- DLC01Lair 8
		{ 2, 0x0008BB, 1201, 2, 0x0008BB, 8 },  // DLC01Lair 1201 <- DLC01Lair 8
		{ 2, 0x0008BB, 1202, 2, 0x0008BB, 8 },  // DLC01Lair 1202 <- DLC01Lair 8
		{ 2, 0x0008BB, 1299, 2, 0x0008BB, 8 },  // DLC01Lair 1299 <- DLC01Lair 8
		{ 2, 0x0008BB, 1300, 2, 0x0008BB, 8 },  // DLC01Lair 1300 <- DLC01Lair 8
		{ 2, 0x0008BB, 1305, 2, 0x0008BB, 8 },  // DLC01Lair 1305 <- DLC01Lair 8
		{ 2, 0x0008BB, 1330, 2, 0x0008BB, 8 },  // DLC01Lair 1330 <- DLC01Lair 8
		{ 2, 0x0008BB, 1350, 2, 0x0008BB, 8 },  // DLC01Lair 1350 <- DLC01Lair 8
		{ 2, 0x0008BB, 1400, 2, 0x0008BB, 8 },  // DLC01Lair 1400 <- DLC01Lair 8
		{ 2, 0x0008BB, 1498, 2, 0x0008BB, 8 },  // DLC01Lair 1498 <- DLC01Lair 8
		{ 2, 0x0008BB, 1499, 2, 0x0008BB, 8 },  // DLC01Lair 1499 <- DLC01Lair 8
		{ 2, 0x0008BB, 1500, 2, 0x0008BB, 8 },  // DLC01Lair 1500 <- DLC01Lair 8
		{ 2, 0x0008BB, 1502, 2, 0x0008BB, 8 },  // DLC01Lair 1502 <- DLC01Lair 8
		{ 2, 0x0010F5, 10, 2, 0x0008BB, 0 },  // DLC01MQ05 10 <- DLC01Lair 0
		{ 2, 0x0010F5, 10, 2, 0x0008BB, 1 },  // DLC01MQ05 10 <- DLC01Lair 1
		{ 2, 0x0010F5, 10, 2, 0x0008BB, 3 },  // DLC01MQ05 10 <- DLC01Lair 3
		{ 2, 0x0010F5, 10, 2, 0x0008BB, 4 },  // DLC01MQ05 10 <- DLC01Lair 4
		{ 2, 0x0010F5, 10, 2, 0x0008BB, 5 },  // DLC01MQ05 10 <- DLC01Lair 5
		{ 2, 0x0010F5, 10, 2, 0x0008BB, 6 },  // DLC01MQ05 10 <- DLC01Lair 6
		{ 2, 0x0010F5, 10, 2, 0x0008BB, 7 },  // DLC01MQ05 10 <- DLC01Lair 7
		{ 2, 0x0010F5, 10, 2, 0x0008BB, 8 },  // DLC01MQ05 10 <- DLC01Lair 8
		{ 2, 0x0010F5, 10, 2, 0x0010F5, 0 },  // DLC01MQ05 10 <- DLC01MQ05 0
		{ 2, 0x0010F5, 400, 2, 0x0008BB, 0 },  // DLC01MQ05 400 <- DLC01Lair 0
		{ 2, 0x0010F5, 400, 2, 0x0008BB, 1 },  // DLC01MQ05 400 <- DLC01Lair 1
		{ 2, 0x0010F5, 400, 2, 0x0008BB, 3 },  // DLC01MQ05 400 <- DLC01Lair 3
		{ 2, 0x0010F5, 400, 2, 0x0008BB, 4 },  // DLC01MQ05 400 <- DLC01Lair 4
		{ 2, 0x0010F5, 400, 2, 0x0008BB, 5 },  // DLC01MQ05 400 <- DLC01Lair 5
		{ 2, 0x0010F5, 400, 2, 0x0008BB, 6 },  // DLC01MQ05 400 <- DLC01Lair 6
		{ 2, 0x0010F5, 400, 2, 0x0008BB, 7 },  // DLC01MQ05 400 <- DLC01Lair 7
		{ 2, 0x0010F5, 400, 2, 0x0008BB, 8 },  // DLC01MQ05 400 <- DLC01Lair 8
		{ 2, 0x0010F5, 400, 2, 0x0010F5, 0 },  // DLC01MQ05 400 <- DLC01MQ05 0
		{ 2, 0x0010F5, 500, 2, 0x0008BB, 0 },  // DLC01MQ05 500 <- DLC01Lair 0
		{ 2, 0x0010F5, 500, 2, 0x0008BB, 1 },  // DLC01MQ05 500 <- DLC01Lair 1
		{ 2, 0x0010F5, 500, 2, 0x0008BB, 3 },  // DLC01MQ05 500 <- DLC01Lair 3
		{ 2, 0x0010F5, 500, 2, 0x0008BB, 4 },  // DLC01MQ05 500 <- DLC01Lair 4
		{ 2, 0x0010F5, 500, 2, 0x0008BB, 5 },  // DLC01MQ05 500 <- DLC01Lair 5
		{ 2, 0x0010F5, 500, 2, 0x0008BB, 6 },  // DLC01MQ05 500 <- DLC01Lair 6
		{ 2, 0x0010F5, 500, 2, 0x0008BB, 7 },  // DLC01MQ05 500 <- DLC01Lair 7
		{ 2, 0x0010F5, 500, 2, 0x0008BB, 8 },  // DLC01MQ05 500 <- DLC01Lair 8
		{ 2, 0x0010F5, 500, 2, 0x0010F5, 0 },  // DLC01MQ05 500 <- DLC01MQ05 0
		{ 2, 0x0010F5, 600, 2, 0x0008BB, 0 },  // DLC01MQ05 600 <- DLC01Lair 0
		{ 2, 0x0010F5, 600, 2, 0x0008BB, 1 },  // DLC01MQ05 600 <- DLC01Lair 1
		{ 2, 0x0010F5, 600, 2, 0x0008BB, 3 },  // DLC01MQ05 600 <- DLC01Lair 3
		{ 2, 0x0010F5, 600, 2, 0x0008BB, 4 },  // DLC01MQ05 600 <- DLC01Lair 4
		{ 2, 0x0010F5, 600, 2, 0x0008BB, 5 },  // DLC01MQ05 600 <- DLC01Lair 5
		{ 2, 0x0010F5, 600, 2, 0x0008BB, 6 },  // DLC01MQ05 600 <- DLC01Lair 6
		{ 2, 0x0010F5, 600, 2, 0x0008BB, 7 },  // DLC01MQ05 600 <- DLC01Lair 7
		{ 2, 0x0010F5, 600, 2, 0x0008BB, 8 },  // DLC01MQ05 600 <- DLC01Lair 8
		{ 2, 0x0010F5, 680, 2, 0x0008BB, 8 },  // DLC01MQ05 680 <- DLC01Lair 8
		{ 2, 0x0010F5, 700, 2, 0x0008BB, 3 },  // DLC01MQ05 700 <- DLC01Lair 3
		{ 2, 0x0010F5, 700, 2, 0x0008BB, 4 },  // DLC01MQ05 700 <- DLC01Lair 4
		{ 2, 0x0010F5, 700, 2, 0x0008BB, 5 },  // DLC01MQ05 700 <- DLC01Lair 5
		{ 2, 0x0010F5, 700, 2, 0x0008BB, 6 },  // DLC01MQ05 700 <- DLC01Lair 6
		{ 2, 0x0010F5, 700, 2, 0x0008BB, 7 },  // DLC01MQ05 700 <- DLC01Lair 7
		{ 2, 0x0010F5, 700, 2, 0x0008BB, 8 },  // DLC01MQ05 700 <- DLC01Lair 8
		{ 2, 0x0010F5, 750, 2, 0x0008BB, 8 },  // DLC01MQ05 750 <- DLC01Lair 8
		{ 2, 0x0010F5, 810, 2, 0x0008BB, 7 },  // DLC01MQ05 810 <- DLC01Lair 7
		{ 2, 0x0010F5, 810, 2, 0x0008BB, 8 },  // DLC01MQ05 810 <- DLC01Lair 8
		{ 2, 0x0010F5, 850, 2, 0x0008BB, 8 },  // DLC01MQ05 850 <- DLC01Lair 8
		{ 2, 0x0010F5, 885, 2, 0x0008BB, 8 },  // DLC01MQ05 885 <- DLC01Lair 8
		{ 2, 0x0010F5, 890, 2, 0x0008BB, 8 },  // DLC01MQ05 890 <- DLC01Lair 8
		{ 2, 0x0010F5, 900, 2, 0x0008BB, 8 },  // DLC01MQ05 900 <- DLC01Lair 8
		{ 2, 0x002833, 10, 2, 0x0008BB, 0 },  // DLC01MQ04 10 <- DLC01Lair 0
		{ 2, 0x002833, 10, 2, 0x0008BB, 1 },  // DLC01MQ04 10 <- DLC01Lair 1
		{ 2, 0x002833, 10, 2, 0x0008BB, 3 },  // DLC01MQ04 10 <- DLC01Lair 3
		{ 2, 0x002833, 10, 2, 0x0008BB, 4 },  // DLC01MQ04 10 <- DLC01Lair 4
		{ 2, 0x002833, 10, 2, 0x0008BB, 5 },  // DLC01MQ04 10 <- DLC01Lair 5
		{ 2, 0x002833, 10, 2, 0x0008BB, 6 },  // DLC01MQ04 10 <- DLC01Lair 6
		{ 2, 0x002833, 10, 2, 0x0008BB, 7 },  // DLC01MQ04 10 <- DLC01Lair 7
		{ 2, 0x002833, 10, 2, 0x0008BB, 8 },  // DLC01MQ04 10 <- DLC01Lair 8
		{ 2, 0x002833, 10, 2, 0x0010F5, 0 },  // DLC01MQ04 10 <- DLC01MQ05 0
		{ 2, 0x002833, 10, 2, 0x002833, 0 },  // DLC01MQ04 10 <- DLC01MQ04 0
		{ 2, 0x002833, 10, 2, 0x002833, 1 },  // DLC01MQ04 10 <- DLC01MQ04 1
		{ 2, 0x002833, 10, 2, 0x002833, 2 },  // DLC01MQ04 10 <- DLC01MQ04 2
		{ 2, 0x002833, 10, 2, 0x002833, 3 },  // DLC01MQ04 10 <- DLC01MQ04 3
		{ 2, 0x002833, 20, 2, 0x002833, 1 },  // DLC01MQ04 20 <- DLC01MQ04 1
		{ 2, 0x002833, 20, 2, 0x002833, 2 },  // DLC01MQ04 20 <- DLC01MQ04 2
		{ 2, 0x002833, 20, 2, 0x002833, 3 },  // DLC01MQ04 20 <- DLC01MQ04 3
		{ 2, 0x002833, 50, 2, 0x002833, 2 },  // DLC01MQ04 50 <- DLC01MQ04 2
		{ 2, 0x002833, 50, 2, 0x002833, 3 },  // DLC01MQ04 50 <- DLC01MQ04 3
		{ 2, 0x002833, 100, 2, 0x0010F5, 0 },  // DLC01MQ04 100 <- DLC01MQ05 0
		{ 2, 0x002833, 100, 2, 0x002833, 1 },  // DLC01MQ04 100 <- DLC01MQ04 1
		{ 2, 0x002833, 100, 2, 0x002833, 2 },  // DLC01MQ04 100 <- DLC01MQ04 2
		{ 2, 0x002833, 100, 2, 0x002833, 3 },  // DLC01MQ04 100 <- DLC01MQ04 3
		{ 2, 0x002833, 110, 2, 0x0010F5, 0 },  // DLC01MQ04 110 <- DLC01MQ05 0
		{ 2, 0x002833, 110, 2, 0x002833, 2 },  // DLC01MQ04 110 <- DLC01MQ04 2
		{ 2, 0x002833, 110, 2, 0x002833, 3 },  // DLC01MQ04 110 <- DLC01MQ04 3
		{ 2, 0x002833, 120, 2, 0x0010F5, 0 },  // DLC01MQ04 120 <- DLC01MQ05 0
		{ 2, 0x002833, 120, 2, 0x002833, 2 },  // DLC01MQ04 120 <- DLC01MQ04 2
		{ 2, 0x002833, 120, 2, 0x002833, 3 },  // DLC01MQ04 120 <- DLC01MQ04 3
		{ 2, 0x002833, 130, 2, 0x0010F5, 0 },  // DLC01MQ04 130 <- DLC01MQ05 0
		{ 2, 0x002833, 130, 2, 0x002833, 2 },  // DLC01MQ04 130 <- DLC01MQ04 2
		{ 2, 0x002833, 130, 2, 0x002833, 3 },  // DLC01MQ04 130 <- DLC01MQ04 3
		{ 2, 0x002833, 140, 2, 0x0010F5, 0 },  // DLC01MQ04 140 <- DLC01MQ05 0
		{ 2, 0x002833, 140, 2, 0x002833, 3 },  // DLC01MQ04 140 <- DLC01MQ04 3
		{ 2, 0x002833, 145, 2, 0x0010F5, 0 },  // DLC01MQ04 145 <- DLC01MQ05 0
		{ 2, 0x002833, 150, 2, 0x0010F5, 0 },  // DLC01MQ04 150 <- DLC01MQ05 0
		{ 2, 0x002833, 150, 2, 0x002833, 3 },  // DLC01MQ04 150 <- DLC01MQ04 3
		{ 2, 0x002833, 160, 2, 0x0010F5, 0 },  // DLC01MQ04 160 <- DLC01MQ05 0
		{ 2, 0x002833, 160, 2, 0x002833, 3 },  // DLC01MQ04 160 <- DLC01MQ04 3
		{ 2, 0x002833, 180, 2, 0x0010F5, 0 },  // DLC01MQ04 180 <- DLC01MQ05 0
		{ 2, 0x002833, 180, 2, 0x002833, 3 },  // DLC01MQ04 180 <- DLC01MQ04 3
		{ 2, 0x002833, 190, 2, 0x0010F5, 0 },  // DLC01MQ04 190 <- DLC01MQ05 0
		{ 2, 0x002833, 190, 2, 0x002833, 3 },  // DLC01MQ04 190 <- DLC01MQ04 3
		{ 2, 0x002833, 200, 2, 0x0010F5, 0 },  // DLC01MQ04 200 <- DLC01MQ05 0
		{ 2, 0x002833, 255, 2, 0x0008BB, 0 },  // DLC01MQ04 255 <- DLC01Lair 0
		{ 2, 0x002833, 255, 2, 0x0008BB, 1 },  // DLC01MQ04 255 <- DLC01Lair 1
		{ 2, 0x002833, 255, 2, 0x0008BB, 3 },  // DLC01MQ04 255 <- DLC01Lair 3
		{ 2, 0x002833, 255, 2, 0x0008BB, 4 },  // DLC01MQ04 255 <- DLC01Lair 4
		{ 2, 0x002833, 255, 2, 0x0008BB, 5 },  // DLC01MQ04 255 <- DLC01Lair 5
		{ 2, 0x002833, 255, 2, 0x0008BB, 6 },  // DLC01MQ04 255 <- DLC01Lair 6
		{ 2, 0x002833, 255, 2, 0x0008BB, 7 },  // DLC01MQ04 255 <- DLC01Lair 7
		{ 2, 0x002833, 255, 2, 0x0008BB, 8 },  // DLC01MQ04 255 <- DLC01Lair 8
		{ 2, 0x002833, 255, 2, 0x0010F5, 0 },  // DLC01MQ04 255 <- DLC01MQ05 0
		{ 2, 0x003E8D, 50, 2, 0x0008BB, 8 },  // DLC01MQPostQuestRadiantParent 50 <- DLC01Lair 8
		{ 2, 0x00A162, 0, 2, 0x0010F5, 0 },  // DLC01FortHagenSatelliteArrayQuest 0 <- DLC01MQ05 0
		{ 2, 0x00A162, 0, 2, 0x002833, 2 },  // DLC01FortHagenSatelliteArrayQuest 0 <- DLC01MQ04 2
		{ 2, 0x00A162, 0, 2, 0x002833, 3 },  // DLC01FortHagenSatelliteArrayQuest 0 <- DLC01MQ04 3
		{ 2, 0x00A162, 100, 2, 0x0010F5, 0 },  // DLC01FortHagenSatelliteArrayQuest 100 <- DLC01MQ05 0
		{ 2, 0x00A162, 100, 2, 0x002833, 3 },  // DLC01FortHagenSatelliteArrayQuest 100 <- DLC01MQ04 3
		{ 2, 0x00A162, 1000, 2, 0x0010F5, 0 },  // DLC01FortHagenSatelliteArrayQuest 1000 <- DLC01MQ05 0
		{ 2, 0x00A162, 1000, 2, 0x002833, 3 },  // DLC01FortHagenSatelliteArrayQuest 1000 <- DLC01MQ04 3
		{ 2, 0x00AEDD, 50, 2, 0x0008BB, 8 },  // DLC01DialogueQuest 50 <- DLC01Lair 8
		{ 2, 0x00F8EA, 10, 2, 0x0008BB, 0 },  // DLC01MQ04Post 10 <- DLC01Lair 0
		{ 2, 0x00F8EA, 10, 2, 0x0008BB, 1 },  // DLC01MQ04Post 10 <- DLC01Lair 1
		{ 2, 0x00F8EA, 10, 2, 0x0008BB, 3 },  // DLC01MQ04Post 10 <- DLC01Lair 3
		{ 2, 0x00F8EA, 10, 2, 0x0008BB, 4 },  // DLC01MQ04Post 10 <- DLC01Lair 4
		{ 2, 0x00F8EA, 10, 2, 0x0008BB, 5 },  // DLC01MQ04Post 10 <- DLC01Lair 5
		{ 2, 0x00F8EA, 10, 2, 0x0008BB, 6 },  // DLC01MQ04Post 10 <- DLC01Lair 6
		{ 2, 0x00F8EA, 10, 2, 0x0008BB, 7 },  // DLC01MQ04Post 10 <- DLC01Lair 7
		{ 2, 0x00F8EA, 10, 2, 0x0008BB, 8 },  // DLC01MQ04Post 10 <- DLC01Lair 8
		{ 2, 0x00F8EA, 10, 2, 0x0010F5, 0 },  // DLC01MQ04Post 10 <- DLC01MQ05 0
		{ 2, 0x00FF87, 10, 2, 0x000801, 0 },  // DLC01MQ01Caravan 10 <- DLC01MQ02 0
		{ 2, 0x00FF87, 10, 2, 0x000806, 0 },  // DLC01MQ01Caravan 10 <- DLC01MQ01 0
		{ 2, 0x00FF87, 10, 2, 0x0008BB, 0 },  // DLC01MQ01Caravan 10 <- DLC01Lair 0
		{ 2, 0x00FF87, 10, 2, 0x0008BB, 1 },  // DLC01MQ01Caravan 10 <- DLC01Lair 1
		{ 2, 0x00FF87, 10, 2, 0x0008BB, 3 },  // DLC01MQ01Caravan 10 <- DLC01Lair 3
		{ 2, 0x00FF87, 10, 2, 0x0008BB, 4 },  // DLC01MQ01Caravan 10 <- DLC01Lair 4
		{ 2, 0x00FF87, 10, 2, 0x0008BB, 5 },  // DLC01MQ01Caravan 10 <- DLC01Lair 5
		{ 2, 0x00FF87, 10, 2, 0x0008BB, 6 },  // DLC01MQ01Caravan 10 <- DLC01Lair 6
		{ 2, 0x00FF87, 10, 2, 0x0008BB, 7 },  // DLC01MQ01Caravan 10 <- DLC01Lair 7
		{ 2, 0x00FF87, 10, 2, 0x0008BB, 8 },  // DLC01MQ01Caravan 10 <- DLC01Lair 8
		{ 2, 0x00FF87, 10, 2, 0x0010F5, 0 },  // DLC01MQ01Caravan 10 <- DLC01MQ05 0
		{ 2, 0x00FF87, 10, 2, 0x002833, 0 },  // DLC01MQ01Caravan 10 <- DLC01MQ04 0
		{ 2, 0x00FF87, 10, 2, 0x002833, 1 },  // DLC01MQ01Caravan 10 <- DLC01MQ04 1
		{ 2, 0x00FF87, 10, 2, 0x002833, 2 },  // DLC01MQ01Caravan 10 <- DLC01MQ04 2
		{ 2, 0x00FF87, 10, 2, 0x002833, 3 },  // DLC01MQ01Caravan 10 <- DLC01MQ04 3
		{ 2, 0x00FF87, 1000, 2, 0x0010F5, 0 },  // DLC01MQ01Caravan 1000 <- DLC01MQ05 0
		{ 2, 0x00FF87, 1000, 2, 0x002833, 0 },  // DLC01MQ01Caravan 1000 <- DLC01MQ04 0
		{ 2, 0x00FF87, 1000, 2, 0x002833, 1 },  // DLC01MQ01Caravan 1000 <- DLC01MQ04 1
		{ 2, 0x00FF87, 1000, 2, 0x002833, 2 },  // DLC01MQ01Caravan 1000 <- DLC01MQ04 2
		{ 2, 0x00FF87, 1000, 2, 0x002833, 3 },  // DLC01MQ01Caravan 1000 <- DLC01MQ04 3
		{ 3, 0x000800, 100, 3, 0x000801, 0 },  // DLC04MQ00 100 <- DLC04MQ01 0
		{ 3, 0x000800, 100, 3, 0x000801, 1 },  // DLC04MQ00 100 <- DLC04MQ01 1
		{ 3, 0x000800, 100, 3, 0x000801, 2 },  // DLC04MQ00 100 <- DLC04MQ01 2
		{ 3, 0x000800, 100, 3, 0x000801, 3 },  // DLC04MQ00 100 <- DLC04MQ01 3
		{ 3, 0x000800, 200, 3, 0x000801, 0 },  // DLC04MQ00 200 <- DLC04MQ01 0
		{ 3, 0x000800, 200, 3, 0x000801, 1 },  // DLC04MQ00 200 <- DLC04MQ01 1
		{ 3, 0x000800, 200, 3, 0x000801, 2 },  // DLC04MQ00 200 <- DLC04MQ01 2
		{ 3, 0x000800, 200, 3, 0x000801, 3 },  // DLC04MQ00 200 <- DLC04MQ01 3
		{ 3, 0x000800, 300, 3, 0x000801, 0 },  // DLC04MQ00 300 <- DLC04MQ01 0
		{ 3, 0x000800, 300, 3, 0x000801, 1 },  // DLC04MQ00 300 <- DLC04MQ01 1
		{ 3, 0x000800, 300, 3, 0x000801, 2 },  // DLC04MQ00 300 <- DLC04MQ01 2
		{ 3, 0x000800, 300, 3, 0x000801, 3 },  // DLC04MQ00 300 <- DLC04MQ01 3
		{ 3, 0x000800, 305, 3, 0x000801, 1 },  // DLC04MQ00 305 <- DLC04MQ01 1
		{ 3, 0x000800, 305, 3, 0x000801, 2 },  // DLC04MQ00 305 <- DLC04MQ01 2
		{ 3, 0x000800, 305, 3, 0x000801, 3 },  // DLC04MQ00 305 <- DLC04MQ01 3
		{ 3, 0x000800, 350, 3, 0x000801, 1 },  // DLC04MQ00 350 <- DLC04MQ01 1
		{ 3, 0x000800, 350, 3, 0x000801, 2 },  // DLC04MQ00 350 <- DLC04MQ01 2
		{ 3, 0x000800, 350, 3, 0x000801, 3 },  // DLC04MQ00 350 <- DLC04MQ01 3
		{ 3, 0x000800, 400, 3, 0x000801, 0 },  // DLC04MQ00 400 <- DLC04MQ01 0
		{ 3, 0x000800, 400, 3, 0x000801, 1 },  // DLC04MQ00 400 <- DLC04MQ01 1
		{ 3, 0x000800, 400, 3, 0x000801, 2 },  // DLC04MQ00 400 <- DLC04MQ01 2
		{ 3, 0x000800, 400, 3, 0x000801, 3 },  // DLC04MQ00 400 <- DLC04MQ01 3
		{ 3, 0x000800, 500, 3, 0x000801, 0 },  // DLC04MQ00 500 <- DLC04MQ01 0
		{ 3, 0x000800, 500, 3, 0x000801, 1 },  // DLC04MQ00 500 <- DLC04MQ01 1
		{ 3, 0x000800, 500, 3, 0x000801, 2 },  // DLC04MQ00 500 <- DLC04MQ01 2
		{ 3, 0x000800, 500, 3, 0x000801, 3 },  // DLC04MQ00 500 <- DLC04MQ01 3
		{ 3, 0x000800, 1000, 3, 0x000801, 0 },  // DLC04MQ00 1000 <- DLC04MQ01 0
		{ 3, 0x000800, 1000, 3, 0x000801, 1 },  // DLC04MQ00 1000 <- DLC04MQ01 1
		{ 3, 0x000800, 1000, 3, 0x000801, 2 },  // DLC04MQ00 1000 <- DLC04MQ01 2
		{ 3, 0x000800, 1000, 3, 0x000801, 3 },  // DLC04MQ00 1000 <- DLC04MQ01 3
		{ 3, 0x000801, 10, 3, 0x000801, 0 },  // DLC04MQ01 10 <- DLC04MQ01 0
		{ 3, 0x000801, 200, 3, 0x000801, 0 },  // DLC04MQ01 200 <- DLC04MQ01 0
		{ 3, 0x000801, 200, 3, 0x000801, 1 },  // DLC04MQ01 200 <- DLC04MQ01 1
		{ 3, 0x000801, 200, 3, 0x000801, 2 },  // DLC04MQ01 200 <- DLC04MQ01 2
		{ 3, 0x000801, 200, 3, 0x000801, 3 },  // DLC04MQ01 200 <- DLC04MQ01 3
		{ 3, 0x000801, 205, 3, 0x000801, 1 },  // DLC04MQ01 205 <- DLC04MQ01 1
		{ 3, 0x000801, 295, 3, 0x000801, 2 },  // DLC04MQ01 295 <- DLC04MQ01 2
		{ 3, 0x000801, 300, 3, 0x000801, 2 },  // DLC04MQ01 300 <- DLC04MQ01 2
		{ 3, 0x000801, 320, 3, 0x000801, 3 },  // DLC04MQ01 320 <- DLC04MQ01 3
		{ 3, 0x000801, 550, 3, 0x000801, 3 },  // DLC04MQ01 550 <- DLC04MQ01 3
		{ 3, 0x000801, 600, 3, 0x000801, 3 },  // DLC04MQ01 600 <- DLC04MQ01 3
		{ 3, 0x000801, 610, 3, 0x000801, 3 },  // DLC04MQ01 610 <- DLC04MQ01 3
		{ 3, 0x000801, 700, 3, 0x000801, 3 },  // DLC04MQ01 700 <- DLC04MQ01 3
		{ 3, 0x000801, 710, 3, 0x000801, 3 },  // DLC04MQ01 710 <- DLC04MQ01 3
		{ 3, 0x000801, 800, 3, 0x000802, 0 },  // DLC04MQ01 800 <- DLC04MQ02 0
		{ 3, 0x000801, 1000, 3, 0x000802, 0 },  // DLC04MQ01 1000 <- DLC04MQ02 0
		{ 3, 0x000801, 1000, 3, 0x000804, 1 },  // DLC04MQ01 1000 <- DLC04MQ04 1
		{ 3, 0x000801, 1000, 3, 0x000804, 2 },  // DLC04MQ01 1000 <- DLC04MQ04 2
		{ 3, 0x000801, 1000, 3, 0x000804, 3 },  // DLC04MQ01 1000 <- DLC04MQ04 3
		{ 3, 0x000801, 1000, 3, 0x000804, 4 },  // DLC04MQ01 1000 <- DLC04MQ04 4
		{ 3, 0x000802, 1, 3, 0x000802, 0 },  // DLC04MQ02 1 <- DLC04MQ02 0
		{ 3, 0x000802, 1, 3, 0x000804, 1 },  // DLC04MQ02 1 <- DLC04MQ04 1
		{ 3, 0x000802, 1, 3, 0x000804, 2 },  // DLC04MQ02 1 <- DLC04MQ04 2
		{ 3, 0x000802, 1, 3, 0x000804, 3 },  // DLC04MQ02 1 <- DLC04MQ04 3
		{ 3, 0x000802, 1, 3, 0x000804, 4 },  // DLC04MQ02 1 <- DLC04MQ04 4
		{ 3, 0x000803, 10, 3, 0x000803, 0 },  // DLC04MQ03 10 <- DLC04MQ03 0
		{ 3, 0x000803, 10, 3, 0x000803, 1 },  // DLC04MQ03 10 <- DLC04MQ03 1
		{ 3, 0x000803, 10, 3, 0x000803, 2 },  // DLC04MQ03 10 <- DLC04MQ03 2
		{ 3, 0x000803, 10, 3, 0x000803, 3 },  // DLC04MQ03 10 <- DLC04MQ03 3
		{ 3, 0x000803, 10, 3, 0x000803, 4 },  // DLC04MQ03 10 <- DLC04MQ03 4
		{ 3, 0x000803, 10, 3, 0x000803, 5 },  // DLC04MQ03 10 <- DLC04MQ03 5
		{ 3, 0x000803, 100, 3, 0x000803, 0 },  // DLC04MQ03 100 <- DLC04MQ03 0
		{ 3, 0x000803, 100, 3, 0x000803, 1 },  // DLC04MQ03 100 <- DLC04MQ03 1
		{ 3, 0x000803, 100, 3, 0x000803, 2 },  // DLC04MQ03 100 <- DLC04MQ03 2
		{ 3, 0x000803, 100, 3, 0x000803, 3 },  // DLC04MQ03 100 <- DLC04MQ03 3
		{ 3, 0x000803, 100, 3, 0x000803, 4 },  // DLC04MQ03 100 <- DLC04MQ03 4
		{ 3, 0x000803, 100, 3, 0x000803, 5 },  // DLC04MQ03 100 <- DLC04MQ03 5
		{ 3, 0x000803, 200, 3, 0x000803, 0 },  // DLC04MQ03 200 <- DLC04MQ03 0
		{ 3, 0x000803, 200, 3, 0x000803, 1 },  // DLC04MQ03 200 <- DLC04MQ03 1
		{ 3, 0x000803, 200, 3, 0x000803, 2 },  // DLC04MQ03 200 <- DLC04MQ03 2
		{ 3, 0x000803, 200, 3, 0x000803, 3 },  // DLC04MQ03 200 <- DLC04MQ03 3
		{ 3, 0x000803, 200, 3, 0x000803, 4 },  // DLC04MQ03 200 <- DLC04MQ03 4
		{ 3, 0x000803, 200, 3, 0x000803, 5 },  // DLC04MQ03 200 <- DLC04MQ03 5
		{ 3, 0x000803, 300, 3, 0x000803, 0 },  // DLC04MQ03 300 <- DLC04MQ03 0
		{ 3, 0x000803, 300, 3, 0x000803, 1 },  // DLC04MQ03 300 <- DLC04MQ03 1
		{ 3, 0x000803, 300, 3, 0x000803, 2 },  // DLC04MQ03 300 <- DLC04MQ03 2
		{ 3, 0x000803, 300, 3, 0x000803, 3 },  // DLC04MQ03 300 <- DLC04MQ03 3
		{ 3, 0x000803, 300, 3, 0x000803, 4 },  // DLC04MQ03 300 <- DLC04MQ03 4
		{ 3, 0x000803, 300, 3, 0x000803, 5 },  // DLC04MQ03 300 <- DLC04MQ03 5
		{ 3, 0x000803, 400, 3, 0x000803, 0 },  // DLC04MQ03 400 <- DLC04MQ03 0
		{ 3, 0x000803, 400, 3, 0x000803, 1 },  // DLC04MQ03 400 <- DLC04MQ03 1
		{ 3, 0x000803, 400, 3, 0x000803, 2 },  // DLC04MQ03 400 <- DLC04MQ03 2
		{ 3, 0x000803, 400, 3, 0x000803, 3 },  // DLC04MQ03 400 <- DLC04MQ03 3
		{ 3, 0x000803, 400, 3, 0x000803, 4 },  // DLC04MQ03 400 <- DLC04MQ03 4
		{ 3, 0x000803, 400, 3, 0x000803, 5 },  // DLC04MQ03 400 <- DLC04MQ03 5
		{ 3, 0x000803, 500, 3, 0x000803, 0 },  // DLC04MQ03 500 <- DLC04MQ03 0
		{ 3, 0x000803, 500, 3, 0x000803, 1 },  // DLC04MQ03 500 <- DLC04MQ03 1
		{ 3, 0x000803, 500, 3, 0x000803, 2 },  // DLC04MQ03 500 <- DLC04MQ03 2
		{ 3, 0x000803, 500, 3, 0x000803, 3 },  // DLC04MQ03 500 <- DLC04MQ03 3
		{ 3, 0x000803, 500, 3, 0x000803, 4 },  // DLC04MQ03 500 <- DLC04MQ03 4
		{ 3, 0x000803, 500, 3, 0x000803, 5 },  // DLC04MQ03 500 <- DLC04MQ03 5
		{ 3, 0x000804, 10, 3, 0x000804, 1 },  // DLC04MQ04 10 <- DLC04MQ04 1
		{ 3, 0x000804, 10, 3, 0x000804, 2 },  // DLC04MQ04 10 <- DLC04MQ04 2
		{ 3, 0x000804, 10, 3, 0x000804, 3 },  // DLC04MQ04 10 <- DLC04MQ04 3
		{ 3, 0x000804, 10, 3, 0x000804, 4 },  // DLC04MQ04 10 <- DLC04MQ04 4
		{ 3, 0x000804, 15, 3, 0x000804, 2 },  // DLC04MQ04 15 <- DLC04MQ04 2
		{ 3, 0x000804, 15, 3, 0x000804, 3 },  // DLC04MQ04 15 <- DLC04MQ04 3
		{ 3, 0x000804, 15, 3, 0x000804, 4 },  // DLC04MQ04 15 <- DLC04MQ04 4
		{ 3, 0x000804, 20, 3, 0x000804, 2 },  // DLC04MQ04 20 <- DLC04MQ04 2
		{ 3, 0x000804, 20, 3, 0x000804, 3 },  // DLC04MQ04 20 <- DLC04MQ04 3
		{ 3, 0x000804, 20, 3, 0x000804, 4 },  // DLC04MQ04 20 <- DLC04MQ04 4
		{ 3, 0x000804, 70, 3, 0x000804, 2 },  // DLC04MQ04 70 <- DLC04MQ04 2
		{ 3, 0x000804, 70, 3, 0x000804, 3 },  // DLC04MQ04 70 <- DLC04MQ04 3
		{ 3, 0x000804, 70, 3, 0x000804, 4 },  // DLC04MQ04 70 <- DLC04MQ04 4
		{ 3, 0x000804, 90, 3, 0x000804, 2 },  // DLC04MQ04 90 <- DLC04MQ04 2
		{ 3, 0x000804, 90, 3, 0x000804, 3 },  // DLC04MQ04 90 <- DLC04MQ04 3
		{ 3, 0x000804, 90, 3, 0x000804, 4 },  // DLC04MQ04 90 <- DLC04MQ04 4
		{ 3, 0x000804, 110, 3, 0x000804, 3 },  // DLC04MQ04 110 <- DLC04MQ04 3
		{ 3, 0x000804, 110, 3, 0x000804, 4 },  // DLC04MQ04 110 <- DLC04MQ04 4
		{ 3, 0x000804, 150, 3, 0x000804, 3 },  // DLC04MQ04 150 <- DLC04MQ04 3
		{ 3, 0x000804, 150, 3, 0x000804, 4 },  // DLC04MQ04 150 <- DLC04MQ04 4
		{ 3, 0x000804, 250, 3, 0x000804, 4 },  // DLC04MQ04 250 <- DLC04MQ04 4
		{ 3, 0x000805, 5, 3, 0x000805, 0 },  // DLC04MQ05 5 <- DLC04MQ05 0
		{ 3, 0x000805, 5, 3, 0x000805, 1 },  // DLC04MQ05 5 <- DLC04MQ05 1
		{ 3, 0x000805, 5, 3, 0x000805, 2 },  // DLC04MQ05 5 <- DLC04MQ05 2
		{ 3, 0x000805, 5, 3, 0x000805, 3 },  // DLC04MQ05 5 <- DLC04MQ05 3
		{ 3, 0x000805, 8, 3, 0x000805, 0 },  // DLC04MQ05 8 <- DLC04MQ05 0
		{ 3, 0x000805, 8, 3, 0x000805, 1 },  // DLC04MQ05 8 <- DLC04MQ05 1
		{ 3, 0x000805, 8, 3, 0x000805, 2 },  // DLC04MQ05 8 <- DLC04MQ05 2
		{ 3, 0x000805, 8, 3, 0x000805, 3 },  // DLC04MQ05 8 <- DLC04MQ05 3
		{ 3, 0x000805, 10, 3, 0x000805, 3 },  // DLC04MQ05 10 <- DLC04MQ05 3
		{ 3, 0x000806, 500, 3, 0x000806, 550 },  // DLC04MS01 500 <- DLC04MS01 550
		{ 3, 0x01AABF, 140, 3, 0x000804, 1 },  // DLC04DialogueSettlement 140 <- DLC04MQ04 1
		{ 3, 0x01AABF, 140, 3, 0x000804, 2 },  // DLC04DialogueSettlement 140 <- DLC04MQ04 2
		{ 3, 0x01AABF, 140, 3, 0x000804, 3 },  // DLC04DialogueSettlement 140 <- DLC04MQ04 3
		{ 3, 0x01AABF, 140, 3, 0x000804, 4 },  // DLC04DialogueSettlement 140 <- DLC04MQ04 4
		{ 3, 0x0243A5, 10, 3, 0x000802, 0 },  // DLC04DialogueHarvey 10 <- DLC04MQ02 0
		{ 3, 0x0243A5, 10, 3, 0x000804, 1 },  // DLC04DialogueHarvey 10 <- DLC04MQ04 1
		{ 3, 0x0243A5, 10, 3, 0x000804, 2 },  // DLC04DialogueHarvey 10 <- DLC04MQ04 2
		{ 3, 0x0243A5, 10, 3, 0x000804, 3 },  // DLC04DialogueHarvey 10 <- DLC04MQ04 3
		{ 3, 0x0243A5, 10, 3, 0x000804, 4 },  // DLC04DialogueHarvey 10 <- DLC04MQ04 4
		{ 3, 0x025AE6, 100, 3, 0x000805, 0 },  // DLC04MQ04MasonSceneQuest 100 <- DLC04MQ05 0
		{ 3, 0x025AE6, 100, 3, 0x000805, 1 },  // DLC04MQ04MasonSceneQuest 100 <- DLC04MQ05 1
		{ 3, 0x025AE6, 100, 3, 0x000805, 2 },  // DLC04MQ04MasonSceneQuest 100 <- DLC04MQ05 2
		{ 3, 0x025AE6, 100, 3, 0x000805, 3 },  // DLC04MQ04MasonSceneQuest 100 <- DLC04MQ05 3
		{ 3, 0x025AE6, 1510, 3, 0x000805, 0 },  // DLC04MQ04MasonSceneQuest 1510 <- DLC04MQ05 0
		{ 3, 0x025AE6, 1510, 3, 0x000805, 1 },  // DLC04MQ04MasonSceneQuest 1510 <- DLC04MQ05 1
		{ 3, 0x025AE6, 1510, 3, 0x000805, 2 },  // DLC04MQ04MasonSceneQuest 1510 <- DLC04MQ05 2
		{ 3, 0x025AE6, 1510, 3, 0x000805, 3 },  // DLC04MQ04MasonSceneQuest 1510 <- DLC04MQ05 3
		{ 3, 0x026169, 100, 3, 0x000805, 0 },  // DLC04MQ04DixieSceneQuest 100 <- DLC04MQ05 0
		{ 3, 0x026169, 100, 3, 0x000805, 1 },  // DLC04MQ04DixieSceneQuest 100 <- DLC04MQ05 1
		{ 3, 0x026169, 100, 3, 0x000805, 2 },  // DLC04MQ04DixieSceneQuest 100 <- DLC04MQ05 2
		{ 3, 0x026169, 100, 3, 0x000805, 3 },  // DLC04MQ04DixieSceneQuest 100 <- DLC04MQ05 3
		{ 3, 0x026169, 1510, 3, 0x000805, 0 },  // DLC04MQ04DixieSceneQuest 1510 <- DLC04MQ05 0
		{ 3, 0x026169, 1510, 3, 0x000805, 1 },  // DLC04MQ04DixieSceneQuest 1510 <- DLC04MQ05 1
		{ 3, 0x026169, 1510, 3, 0x000805, 2 },  // DLC04MQ04DixieSceneQuest 1510 <- DLC04MQ05 2
		{ 3, 0x026169, 1510, 3, 0x000805, 3 },  // DLC04MQ04DixieSceneQuest 1510 <- DLC04MQ05 3
		{ 3, 0x027704, 10, 3, 0x000801, 3 },  // DLC04RaiderKickout 10 <- DLC04MQ01 3
		{ 3, 0x027704, 10, 3, 0x000804, 1 },  // DLC04RaiderKickout 10 <- DLC04MQ04 1
		{ 3, 0x027704, 10, 3, 0x000804, 2 },  // DLC04RaiderKickout 10 <- DLC04MQ04 2
		{ 3, 0x027704, 10, 3, 0x000804, 3 },  // DLC04RaiderKickout 10 <- DLC04MQ04 3
		{ 3, 0x027704, 10, 3, 0x000804, 4 },  // DLC04RaiderKickout 10 <- DLC04MQ04 4
		{ 3, 0x0277CC, 10, 3, 0x000804, 1 },  // DLC04MQ04KeywordAssignment 10 <- DLC04MQ04 1
		{ 3, 0x0277CC, 10, 3, 0x000804, 2 },  // DLC04MQ04KeywordAssignment 10 <- DLC04MQ04 2
		{ 3, 0x0277CC, 10, 3, 0x000804, 3 },  // DLC04MQ04KeywordAssignment 10 <- DLC04MQ04 3
		{ 3, 0x0277CC, 10, 3, 0x000804, 4 },  // DLC04MQ04KeywordAssignment 10 <- DLC04MQ04 4
		{ 3, 0x03684F, 5, 3, 0x03684F, 6 },  // DLC04_KiddieKingdomMain 5 <- DLC04_KiddieKingdomMain 6
		{ 3, 0x03684F, 20, 3, 0x03684F, 6 },  // DLC04_KiddieKingdomMain 20 <- DLC04_KiddieKingdomMain 6
		{ 3, 0x03684F, 130, 3, 0x03684F, 6 },  // DLC04_KiddieKingdomMain 130 <- DLC04_KiddieKingdomMain 6
		{ 3, 0x03684F, 400, 3, 0x03684F, 6 },  // DLC04_KiddieKingdomMain 400 <- DLC04_KiddieKingdomMain 6
		{ 3, 0x03684F, 600, 3, 0x03684F, 6 },  // DLC04_KiddieKingdomMain 600 <- DLC04_KiddieKingdomMain 6
	};

	// Whether a stage is one that a quickstart done in this game sets (QUICKSTART_SETS). a_done(File, quest, stage) says
	// whether that stage, a quickstart's, is done here.
	template <class Done>
	[[nodiscard]] inline bool SetByQuickstart(File a_file, std::uint32_t a_quest, std::uint16_t a_stage, Done&& a_done)
	{
		const auto key = std::tuple{ static_cast<std::uint8_t>(a_file), a_quest, a_stage };
		const auto rows = std::ranges::equal_range(QUICKSTART_SETS, key, {}, [](const QuickstartSet& a_row) { return std::tuple{ a_row.file, a_row.quest, a_row.stage }; });
		return std::ranges::any_of(rows, [&](const QuickstartSet& a_row) { return a_done(static_cast<File>(a_row.byFile), a_row.byQuest, a_row.byStage); });
	}

	// Where a quest whose stages are steps in order goes on from a LOWER stage after a higher one: the higher stage's
	// script sets a lower stage of its own quest, and that one shows an objective nothing on the way closes, so the
	// quest's next steps are numbered from the lower stage up. The Detective Case Files' MS07 99 (back in Valentine's
	// office after a case) sets its 5, and the next case's 10 to 60 follow; MS02 710 ("Spoke to Captain") sets its 300
	// ("Go get warhead") and 305 and 310 follow; Nuka-World's DLC04MQ00 810 (Harvey dead, the intercom done) sets 400,
	// and 500 and 520 follow. Without a row a friend's stage below the quest's current one is taken for passed and never
	// set (QuestSync's IsSettled), and that player misses the step: its objective, its script.
	// A row is one stage that follows, not the whole stretch between the two: that also holds what came before the higher
	// stage (MS07's other case, its 65 to 98) and other ways to it that this game didn't take (MS09 1260 "Player frees
	// Lorenzo" against 1275 "Lorenzo frees himself", DLC03FarHarborM02's 390 and 490 below its 600, BoSM02's ways of
	// settling with Clarke), which stay passed. So do FFBunkerHill03's prisoners' stages below its 200, which is set only
	// once each prisoner is rescued or killed: one prisoner rescued there may be killed here. Which stages follow is read
	// by hand (NEXT in tools/questscan.cs, with why); tools/questscan.ps1 -GoesBack finds the go-backs and lists those
	// with nothing following (28 of the 41) and any not read by hand (no row). What it cannot see is said there: a lower
	// stage that play sets after a higher one with no stage's script between them has no row. Sorted by file, quest, the
	// higher stage, the lower and the one that follows.
	struct GoBack
	{
		std::uint8_t  file;   // File
		std::uint32_t quest;
		std::uint16_t from;   // the higher stage, whose script sets...
		std::uint16_t to;     // ...this lower one,
		std::uint16_t next;   // ...after which the quest goes on to this one, between the two
	};

	inline constexpr GoBack GOES_BACK[] = {
		{ 0, 0x0229E6, 510, 410, 415 },  // MQ105: 510 sets 410, then 415 follows
		{ 0, 0x0229E6, 510, 410, 420 },  // MQ105: 510 sets 410, then 420 follows
		{ 0, 0x0229E6, 510, 410, 425 },  // MQ105: 510 sets 410, then 425 follows
		{ 0, 0x0229E6, 520, 410, 415 },  // MQ105: 520 sets 410, then 415 follows
		{ 0, 0x0229E6, 520, 410, 420 },  // MQ105: 520 sets 410, then 420 follows
		{ 0, 0x0229E6, 520, 410, 425 },  // MQ105: 520 sets 410, then 425 follows
		{ 0, 0x0229F7, 710, 300, 305 },  // MS02: 710 sets 300, then 305 follows
		{ 0, 0x0229F7, 710, 300, 310 },  // MS02: 710 sets 300, then 310 follows
		{ 0, 0x0229FC, 99, 5, 10 },  // MS07: 99 sets 5, then 10 follows
		{ 0, 0x0229FC, 99, 5, 12 },  // MS07: 99 sets 5, then 12 follows
		{ 0, 0x0229FC, 99, 5, 40 },  // MS07: 99 sets 5, then 40 follows
		{ 0, 0x0229FC, 99, 5, 45 },  // MS07: 99 sets 5, then 45 follows
		{ 0, 0x0229FC, 99, 5, 50 },  // MS07: 99 sets 5, then 50 follows
		{ 0, 0x0229FC, 99, 5, 60 },  // MS07: 99 sets 5, then 60 follows
		{ 0, 0x022A00, 1330, 1300, 1320 },  // MS09: 1330 sets 1300, then 1320 follows
		{ 0, 0x022A00, 1340, 1300, 1320 },  // MS09: 1340 sets 1300, then 1320 follows
		{ 0, 0x022A02, 200, 170, 180 },  // MS11: 200 sets 170, then 180 follows
		{ 0, 0x02C8CB, 10950, 725, 800 },  // RR302: 10950 sets 725, then 800 follows
		{ 0, 0x043275, 11200, 900, 901 },  // RR303: 11200 sets 900, then 901 follows
		{ 0, 0x043275, 11200, 900, 902 },  // RR303: 11200 sets 900, then 902 follows
		{ 0, 0x043275, 11200, 900, 903 },  // RR303: 11200 sets 900, then 903 follows
		{ 0, 0x043275, 11200, 900, 905 },  // RR303: 11200 sets 900, then 905 follows
		{ 0, 0x043275, 11200, 900, 910 },  // RR303: 11200 sets 900, then 910 follows
		{ 0, 0x043275, 11200, 900, 920 },  // RR303: 11200 sets 900, then 920 follows
		{ 0, 0x043275, 11200, 900, 930 },  // RR303: 11200 sets 900, then 930 follows
		{ 0, 0x043275, 11200, 900, 940 },  // RR303: 11200 sets 900, then 940 follows
		{ 0, 0x043275, 11200, 900, 950 },  // RR303: 11200 sets 900, then 950 follows
		{ 0, 0x043275, 11200, 900, 960 },  // RR303: 11200 sets 900, then 960 follows
		{ 0, 0x043275, 11200, 900, 1000 },  // RR303: 11200 sets 900, then 1000 follows
		{ 0, 0x043275, 11200, 900, 1010 },  // RR303: 11200 sets 900, then 1010 follows
		{ 0, 0x043275, 11200, 900, 1020 },  // RR303: 11200 sets 900, then 1020 follows
		{ 0, 0x043275, 11200, 900, 1030 },  // RR303: 11200 sets 900, then 1030 follows
		{ 0, 0x043275, 11200, 900, 1050 },  // RR303: 11200 sets 900, then 1050 follows
		{ 0, 0x043275, 11200, 900, 1060 },  // RR303: 11200 sets 900, then 1060 follows
		{ 0, 0x043275, 11200, 900, 1100 },  // RR303: 11200 sets 900, then 1100 follows
		{ 0, 0x043275, 11200, 900, 1125 },  // RR303: 11200 sets 900, then 1125 follows
		{ 0, 0x043275, 11200, 900, 1150 },  // RR303: 11200 sets 900, then 1150 follows
		{ 0, 0x043275, 11200, 900, 1175 },  // RR303: 11200 sets 900, then 1175 follows
		{ 0, 0x043275, 11200, 900, 1200 },  // RR303: 11200 sets 900, then 1200 follows
		{ 0, 0x043275, 11200, 900, 1205 },  // RR303: 11200 sets 900, then 1205 follows
		{ 0, 0x043275, 11200, 900, 1250 },  // RR303: 11200 sets 900, then 1250 follows
		{ 0, 0x043275, 11200, 900, 1275 },  // RR303: 11200 sets 900, then 1275 follows
		{ 0, 0x043275, 11200, 900, 1300 },  // RR303: 11200 sets 900, then 1300 follows
		{ 0, 0x043275, 11200, 900, 1400 },  // RR303: 11200 sets 900, then 1400 follows
		{ 0, 0x0684D0, 140, 20, 50 },  // DN123: 140 sets 20, then 50 follows
		{ 0, 0x0684D0, 140, 20, 60 },  // DN123: 140 sets 20, then 60 follows
		{ 0, 0x0684D0, 140, 20, 61 },  // DN123: 140 sets 20, then 61 follows
		{ 0, 0x0684D0, 140, 20, 110 },  // DN123: 140 sets 20, then 110 follows
		{ 0, 0x0684D0, 150, 20, 110 },  // DN123: 150 sets 20, then 110 follows
		{ 0, 0x0684D0, 150, 20, 140 },  // DN123: 150 sets 20, then 140 follows
		{ 1, 0x004F2C, 300, 200, 240 },  // DLC03MQPostQuest: 300 sets 200, then 240 follows
		{ 1, 0x004F2C, 300, 200, 255 },  // DLC03MQPostQuest: 300 sets 200, then 255 follows
		{ 3, 0x000800, 810, 400, 500 },  // DLC04MQ00: 810 sets 400, then 500 follows
		{ 3, 0x000800, 810, 400, 520 },  // DLC04MQ00: 810 sets 400, then 520 follows
	};

	// Whether a_stage is one this quest goes on to after it went back in this game (GOES_BACK): a row's stage that
	// follows, whose higher stage is done here. Such a stage is settled here only once it is done here, as an unordered
	// quest's is; any other stage, and every stage in a game that never did the higher one, is judged as before (a stage
	// the quest is past is left alone). The same for a stage that comes live and one a joiner catches up on: only what
	// follows is taken, never a branch this game didn't take. a_done(stage) says whether that stage of the same quest is
	// done in this game.
	template <class Done>
	[[nodiscard]] inline bool WentBack(File a_file, std::uint32_t a_quest, std::uint16_t a_stage, Done&& a_done)
	{
		const auto key = std::pair{ static_cast<std::uint8_t>(a_file), a_quest };
		const auto rows = std::ranges::equal_range(GOES_BACK, key, {}, [](const GoBack& a_row) { return std::pair{ a_row.file, a_row.quest }; });
		return std::ranges::any_of(rows, [&](const GoBack& a_row) { return a_row.next == a_stage && a_done(a_row.from); });
	}

	// A lower stage that play sets after a higher one, with no stage's script between them: what GOES_BACK's scan says it
	// cannot see (a line of dialogue, a scene). Kellogg's memory's aftermath, MQ204: its 10 (set by the memory's way out,
	// MQ203 1000) starts Amari's wake-up scene, and the scene's last line (INFO 0006E254) sets 5. 5's script enables Virgil
	// (MQ204's alias, in the Glowing Sea; nothing else enables him), sets MQ203 1100, completes MQ202's objective 110 and
	// shows its 120: no move, no controls, no scene. In a friend's game 10 comes first, and the friend's own copy of the
	// scene is Amari talking to a lounger nobody is on there, so 5 would be passed as behind 10 and that game's Virgil
	// never enabled, in the session and in the friend's save after it. A friend's such stage is taken where the higher one
	// is done here and the stage isn't (as WentBack's), until the row's last stage is done here: MQ204 15 (the talk with
	// Amari) sets MQ202 320, which completes all of MQ202's objectives and stops it, and from there a missing 5 is
	// RepairVirgil's (FixesVirgil). In a catch-up MQ202's 320 comes before MQ204's 5: the game shows no objective on a stopped
	// quest, so 5's 120 stays as 320 left it. Not a GOES_BACK row: those are tools/questscan.ps1 -GoesBack's, each a higher stage whose script sets
	// the lower one, with the stage that follows between the two; here 10 sets nothing of the kind and the stage taken is
	// the lower one itself.
	// Automatron's Rogue Robot assaults (RadiantRules::TRIGGERED, the five with a 30): their 20 (the job handed out: objective
	// 100 shown, DLC01PlayerOnRadiant 1) comes from the giver, their 30 (the assault begun) from REScript's range check as the
	// player comes near the box. A friend's game that starts the owner's run with its player near the box sets its own 30 at
	// once, before the owner's 20 is set there, and the 20 would be passed as behind 30: no objective, the global left at 0 in
	// that game for the whole job (the rig, 2026-11-28: both players at the box). Taken until 200 (the job done: its 500
	// clears the global, and a 20 after it would leave it at 1). The scenes and the travellers have no 30.
	// Join the Cult (DN019JoinCult): the door to the amphitheater paid for (700) or threatened open (710) sets 720, whose script
	// sets 400, the leader's office scene; the leader's answer in it is 500 (the cult turned on the player) or 600 (everything
	// the player carries given to him). In a friend's game that took the 720 both would be passed as behind it (the rig,
	// 2026-12-01: the host's 600 and 500 never reached the VM). The quest never completes and neither answer is taken back, so
	// no stage ends the rows (NO_UNTIL).
	// Vault 81's intercom (V81_00_Intro): 55, which opens the gear door, is set by the end of the scene the speech choice plays,
	// whatever stage the quest is at, and nothing in the scripts or the data asks that the errand for the fusion cores (100, 200)
	// hasn't been taken on by then. A friend who caught up on the errand had that 55 passed as behind it, and the door stayed
	// shut. (300, the errand's own end, sets 55 by its script in every game.) Not seen in a game. Until 1000, which stops the quest.
	// Read by hand. Sorted by file, quest, the higher stage and the stage.
	struct SetAfter
	{
		std::uint8_t  file;   // File
		std::uint32_t quest;
		std::uint16_t after;  // the higher stage, done here, after which play sets...
		std::uint16_t stage;  // ...this lower one,
		std::uint16_t until;  // ...as long as this stage, higher than both, isn't done here
	};
	inline constexpr std::uint16_t NO_UNTIL = 0xFFFF;  // SetAfter::until: no stage ends the row (no quest stage is 0xFFFF)
	inline constexpr SetAfter SETS_AFTER[] = {
		{ 0, 0x06B500, 10, 5, 15 },  // MQ204: Amari's wake-up scene (10's) sets 5 as it ends; 15 stops MQ202
		{ 0, 0x0B8464, 100, 55, 1000 },  // V81_00_Intro: the door opened by the speech choice after the errand was taken on
		{ 0, 0x0C5093, 720, 500, NO_UNTIL },  // DN019JoinCult: the door paid for or threatened open (720 sets 400, the office scene), then
		{ 0, 0x0C5093, 720, 600, NO_UNTIL },  // the leader's answer in it: 500 (the cult turned on the player) or 600 (everything given)
		{ 2, 0x003E8A, 30, 20, 200 },  // DLC01MQPostQuestRadiantAssault01: handed out after the assault began near its box
		{ 2, 0x00AF4C, 30, 20, 200 },  // DLC01MQPostQuestRadiantAssault04_Inst
		{ 2, 0x00AF4D, 30, 20, 200 },  // DLC01MQPostQuestRadiantAssault02
		{ 2, 0x00AF50, 30, 20, 200 },  // DLC01MQPostQuestRadiantAssault03_Min
		{ 2, 0x00AF51, 30, 20, 200 },  // DLC01MQPostQuestRadiantAssault05_BOS
	};

	// Whether a_stage is one that play sets after a higher stage done in this game (SETS_AFTER), and the row's last stage
	// isn't done here yet. Settled here, then, only once it is done here (QuestSync's IsSettled). a_done(stage) says whether
	// that stage of the same quest is done in this game. Never for a quest that doesn't run here (a_running): its higher
	// stage done says it ran and stopped, and the lower stage set now would start it again with nothing of the run (an
	// assault's 20 waiting in the queue as its run was stopped here, its 1000 done: DLC01PlayerOnRadiant set to 1 by an
	// empty job). Passed then as before, behind the quest's current stage.
	template <class Done>
	[[nodiscard]] inline bool SetAfterHigher(File a_file, std::uint32_t a_quest, std::uint16_t a_stage, bool a_running, Done&& a_done)
	{
		return a_running && std::ranges::any_of(SETS_AFTER, [&](const SetAfter& a_row) {
			return a_row.file == static_cast<std::uint8_t>(a_file) && a_row.quest == a_quest && a_row.stage == a_stage && a_done(a_row.after) && !a_done(a_row.until);
		});
	}

	// A stage that is no step of its quest though it is numbered above them: somebody's death sets it, whenever it comes, and
	// the quest goes on from where it was. The game keeps a quest's highest stage as its current one (TESQuest::SetStage,
	// +66B550, ID 2207743), so a game with such a stage done says it is past everything still to come, and a friend's next
	// steps were all dropped there as passed. The U.S.S. Constitution (MS11): the scavengers' leaders, Mandy and Davies, are
	// enemies of a player who sides with the ship (its 390, 728 or 800), and either's death sets 1275 (their aliases'
	// DefaultAliasOnDeath), whose script makes the scavengers hostile and ends nothing. In every game that had it, 900 (the
	// ship made ready), 930 (the breaker), 950 (the launch) and 960 (the quest done) from another player were dropped. The
	// ship flies in the game of the player who goes on and nowhere else, and the others only read that this player completed
	// the quest (GitHub #1101 says just that). StageLog::PlayedBack takes them where the same player told both the death and
	// the steps. Where one player killed her and another went on, or a joiner's own save had the death, nothing did.
	// Read by hand: that a death sets it, that it is above the stage that completes the quest, and that its script neither
	// ends the quest nor takes another way through it. Most such stages do end theirs (a quest giver's death fails the job),
	// and a game with one of those done is past the rest. Sorted by file, quest and stage.
	struct SideStage
	{
		std::uint8_t  file;  // File
		std::uint32_t quest;
		std::uint16_t stage;
	};
	inline constexpr SideStage SIDE_STAGES[] = {
		{ 0, 0x022A02, 1275 },  // MS11: Mandy's or Davies' death
	};

	[[nodiscard]] inline bool IsSideStage(File a_file, std::uint32_t a_quest, std::uint16_t a_stage)
	{
		return std::ranges::any_of(SIDE_STAGES, [&](const SideStage& a_row) { return a_row.file == static_cast<std::uint8_t>(a_file) && a_row.quest == a_quest && a_row.stage == a_stage; });
	}

	// How far a quest is in this game, for judging whether a friend's stage is passed: its current stage, or the highest stage
	// done that is a step where the current one is a side stage (0 if none is). A quest that doesn't run here is judged by its
	// current stage as before: it ended. a_done: the stages done here.
	template <class Stages>
	[[nodiscard]] inline std::uint16_t PlaceOf(File a_file, std::uint32_t a_quest, bool a_running, std::uint16_t a_current, const Stages& a_done)
	{
		if (!a_running || !IsSideStage(a_file, a_quest, a_current)) {
			return a_current;
		}
		std::uint16_t place = 0;
		for (const std::uint16_t stage : a_done) {
			if (stage < a_current && !IsSideStage(a_file, a_quest, stage)) {
				place = (std::max)(place, stage);
			}
		}
		return place;
	}

	// Goals that can be done in any order. One stage shows several objectives at once, each is closed by a stage of its
	// own, and every one of those stages asks the same thing next, which goes on only when all are done. Nuka-World's Grand
	// Tour (DLC04MQ03) shows a flag to raise in each of five parks, its 110, 210, 310, 410 and 510 each close one and count
	// the flags, and 600 follows the fifth. A game that raised the last park's flag first stands at 510, and a friend's 110
	// was dropped there as passed: that objective stayed open and the count never came out. So a friend's stage of a row is
	// passed only where its objective isn't open any more (QuestSync's IsSettled). An objective closed here, done or failed,
	// says this game settled that goal its own way, and the friend's stage stays passed as before.
	// Generated by tools/questscan.ps1 -Safe -Goals (GoalScan in tools/questscan.cs says which goals count: endings that
	// exclude each other and steps in order get no row). Sorted by file, quest, stage and objective.
	struct OpenGoal
	{
		std::uint8_t  file;   // File
		std::uint32_t quest;
		std::uint16_t stage;      // the goal's stage, which another goal's higher one can come before,
		std::uint16_t objective;  // and the objective its script closes
	};
	inline constexpr OpenGoal OPEN_GOALS[] = {
		{ 0, 0x027556, 800, 800 },  // MS04: shown with others by 700; 900 may come first, both ask stage 950
		{ 0, 0x035D03, 20, 10 },  // FFDiamondCity06: shown with others by 10; 30 may come first, both ask stage 50
		{ 0, 0x035D03, 30, 20 },  // FFDiamondCity06: shown with others by 10; 40 may come first, both ask stage 50
		{ 0, 0x04402C, 59, 50 },  // BoSM02: shown with others by 50; 69 may come first, both ask stage 70
		{ 0, 0x0537FC, 20, 10 },  // BoS201B: shown with others by 10; 30 may come first, both ask stage 255
		{ 0, 0x0537FC, 30, 20 },  // BoS201B: shown with others by 10; 40 may come first, both ask stage 255
		{ 0, 0x0537FC, 40, 30 },  // BoS201B: shown with others by 10; 50 may come first, both ask stage 255
		{ 0, 0x0537FF, 60, 30 },  // BoS202: shown with others by 40; 70 may come first, both ask stage 100
		{ 0, 0x0537FF, 70, 40 },  // BoS202: shown with others by 40; 80 may come first, both ask stage 100
		{ 0, 0x0AA778, 550, 60 },  // Min03: shown with others by 540; 560 may come first, both ask stage 570
		{ 0, 0x1069A9, 300, 30 },  // DialogueDrumlinDiner: shown with others by 100; 310 may come first, both ask stage 100
		{ 0, 0x1069A9, 400, 20 },  // DialogueDrumlinDiner: shown with others by 200; 410 may come first, both ask stage 1000
		{ 0, 0x107A1C, 70, 50 },  // BoS302B: shown with others by 60; 80 may come first, both ask stage 140
		{ 0, 0x107A1C, 80, 60 },  // BoS302B: shown with others by 60; 90 may come first, both ask stage 140
		{ 0, 0x107A1C, 90, 70 },  // BoS302B: shown with others by 60; 100 may come first, both ask stage 140
		{ 0, 0x107A1C, 100, 80 },  // BoS302B: shown with others by 60; 120 may come first, both ask stage 140
		{ 1, 0x02127F, 100, 70 },  // DLC03MQ06a: shown with others by 70; 105 may come first, both ask stage 150
		{ 1, 0x0456D3, 20, 10 },  // DLC03AcadiaQuestPointers: shown with others by 10; 30 may come first, both ask stage 100
		{ 3, 0x000802, 200, 100 },  // DLC04MQ02: shown with others by 100; 300 may come first, both ask stage 500
		{ 3, 0x000802, 300, 110 },  // DLC04MQ02: shown with others by 100; 400 may come first, both ask stage 500
		{ 3, 0x000803, 110, 10 },  // DLC04MQ03: shown with others by 10; 210 may come first, both ask FlagCount
		{ 3, 0x000803, 110, 20 },  // DLC04MQ03: shown with others by 10; 210 may come first, both ask FlagCount
		{ 3, 0x000803, 210, 30 },  // DLC04MQ03: shown with others by 10; 310 may come first, both ask FlagCount
		{ 3, 0x000803, 210, 40 },  // DLC04MQ03: shown with others by 10; 310 may come first, both ask FlagCount
		{ 3, 0x000803, 310, 50 },  // DLC04MQ03: shown with others by 10; 410 may come first, both ask FlagCount
		{ 3, 0x000803, 310, 60 },  // DLC04MQ03: shown with others by 10; 410 may come first, both ask FlagCount
		{ 3, 0x000803, 410, 70 },  // DLC04MQ03: shown with others by 10; 510 may come first, both ask FlagCount
		{ 3, 0x000803, 410, 80 },  // DLC04MQ03: shown with others by 10; 510 may come first, both ask FlagCount
		{ 3, 0x000805, 70, 60 },  // DLC04MQ05: shown with others by 40; 75 may come first, both ask stage 80
		{ 3, 0x000806, 110, 10 },  // DLC04MS01: shown with others by 20; 115 may come first, both ask UpdateClues
		{ 3, 0x000806, 115, 60 },  // DLC04MS01: shown with others by 20; 120 may come first, both ask UpdateClues
		{ 3, 0x000806, 120, 20 },  // DLC04MS01: shown with others by 20; 130 may come first, both ask UpdateClues
		{ 3, 0x000806, 125, 20 },  // DLC04MS01: shown with others by 20; 130 may come first, both ask UpdateClues
		{ 3, 0x000806, 130, 30 },  // DLC04MS01: shown with others by 20; 140 may come first, both ask UpdateClues
		{ 3, 0x000806, 135, 30 },  // DLC04MS01: shown with others by 20; 140 may come first, both ask UpdateClues
		{ 3, 0x000806, 140, 40 },  // DLC04MS01: shown with others by 20; 150 may come first, both ask UpdateClues
		{ 3, 0x000806, 145, 40 },  // DLC04MS01: shown with others by 20; 150 may come first, both ask UpdateClues
		{ 3, 0x027704, 30, 10 },  // DLC04RaiderKickout: shown with others by 15; 40 may come first, both ask DLC04CountBoss
		{ 3, 0x027704, 40, 20 },  // DLC04RaiderKickout: shown with others by 15; 50 may come first, both ask DLC04CountBoss
		{ 3, 0x027704, 50, 30 },  // DLC04RaiderKickout: shown with others by 15; 60 may come first, both ask DLC04CountBoss
		{ 3, 0x03684E, 120, 10 },  // DLC04_BottlingPlantMAIN: shown with others by 5; 210 may come first, both ask CheckForZoneCleared
		{ 3, 0x03684E, 170, 10 },  // DLC04_BottlingPlantMAIN: shown with others by 5; 210 may come first, both ask CheckForZoneCleared
		{ 3, 0x03684F, 130, 30 },  // DLC04_KiddieKingdomMain: shown with others by 20; 400 may come first, both ask CheckForOswaldEvent
		{ 3, 0x03684F, 400, 25 },  // DLC04_KiddieKingdomMain: shown with others by 20; 600 may come first, both ask CheckForOswaldEvent
		{ 3, 0x03AC61, 110, 10 },  // DLC04SettlementFF02: shown with others by 100; 120 may come first, both ask UpdateMedallions
		{ 3, 0x03AC61, 120, 20 },  // DLC04SettlementFF02: shown with others by 100; 130 may come first, both ask UpdateMedallions
		{ 3, 0x03AC61, 130, 30 },  // DLC04SettlementFF02: shown with others by 100; 140 may come first, both ask UpdateMedallions
		{ 3, 0x03AC61, 140, 50 },  // DLC04SettlementFF02: shown with others by 100; 150 may come first, both ask UpdateMedallions
		{ 3, 0x03AC61, 150, 40 },  // DLC04SettlementFF02: shown with others by 100; 160 may come first, both ask UpdateMedallions
		{ 3, 0x03AC61, 160, 60 },  // DLC04SettlementFF02: shown with others by 100; 170 may come first, both ask UpdateMedallions

	};

	// Whether a friend's stage is a goal that is still open in this game (OPEN_GOALS): the quest runs here and an objective
	// the stage closes is shown and not closed. Not passed then, whatever the quest's current stage. Never for a quest that
	// doesn't run here, which the stage would start again. a_open(objective) says whether that objective of the quest is open.
	template <class Open>
	[[nodiscard]] inline bool IsOpenGoal(File a_file, std::uint32_t a_quest, std::uint16_t a_stage, bool a_running, Open&& a_open)
	{
		return a_running && std::ranges::any_of(OPEN_GOALS, [&](const OpenGoal& a_row) {
			return a_row.file == static_cast<std::uint8_t>(a_file) && a_row.quest == a_quest && a_row.stage == a_stage && a_open(a_row.objective);
		});
	}

	// Whether a friend's stage is a goal this game has settled its own way: every objective the stage closes (OPEN_GOALS) is
	// done or failed here. It is passed then, though the friend did it after a higher stage (StageLog::PlayedBack), which says
	// only that it comes later, not that it is still wanted here. One not shown here yet isn't closed. a_closed(objective).
	template <class Closed>
	[[nodiscard]] inline bool IsClosedGoal(File a_file, std::uint32_t a_quest, std::uint16_t a_stage, Closed&& a_closed)
	{
		bool any = false;
		for (const auto& row : OPEN_GOALS) {
			if (row.file == static_cast<std::uint8_t>(a_file) && row.quest == a_quest && row.stage == a_stage) {
				if (!a_closed(row.objective)) {
					return false;
				}
				any = true;
			}
		}
		return any;
	}

	// Whether QuestSync's RepairStory starts MQ105 "Getting a Clue" here: MQ104 "Unlikely Valentine" (Fallout4.esm) is past
	// its 210, the only stage that starts MQ105, without 210 done, and MQ105 never started (running, completed or with a
	// stage done). That is what an older version left, which set only the highest stage of a friend's quest. Not when a
	// quickstart done in this game set MQ104's current stage (SetByQuickstart; a_done as there): MS07 0 at the console
	// stops MQ104, and the stop runs its shutdown stage 1000 with no 210. That jump is the typing player's own, as the
	// rest of what the quickstart did, and no friend's game is sent the 1000 to get there either.
	template <class Done>
	[[nodiscard]] inline bool RepairsStory(std::uint16_t a_mq104Stage, bool a_mq104At210Done, bool a_mq105Started, Done&& a_done)
	{
		constexpr std::uint32_t mq104 = 0x01F25E;
		constexpr std::uint16_t startsMq105 = 210;
		return a_mq104Stage > startsMq105 && !a_mq104At210Done && !a_mq105Started && !SetByQuickstart(File::kFallout4, mq104, a_mq104Stage, std::forward<Done>(a_done));
	}

	// Virgil left disabled in a friend's save made by an older version (before SETS_AFTER). MQ204's 5 is the only thing
	// that enables him in play (DN053's 0 does too, but that is a developer's quickstart); a friend's 5 was passed there as
	// behind 10, and that game's MQ204 went on past the talk with Amari (15) and on to its end (200, Virgil's own lines in
	// the game of the player who met him), with Virgil never there. Nothing sends that 5 again once 15 is done here
	// (SETS_AFTER's row ends at 15), and an older version that set only a friend's highest stage left saves past 15 with
	// neither 10 nor 5. What QuestSync's RepairVirgil does about it, in a session sharing the story:
	// - kStage5: MQ204 is running, past the talk with Amari (a stage from 15 on done, or its current stage), and 5 not done:
	//   5 is set, as the scene would have. That is the game's own state: 5's script enables Virgil, sets MQ203 1100 (a
	//   script's SetStage doesn't start a stopped MQ203), completes MQ202's objective 110 and shows its 120 (neither on an
	//   MQ202 its 320 has stopped). Never before 15: until then this game's own scene may still be playing (its player the
	//   one in the memory), and a friend's 5 is taken after 10 by SETS_AFTER.
	// - kEnable: MQ204 has ended (completed, or its 200 done, and no longer running: the console's setstage would start it
	//   again) without 5: Virgil's reference is enabled, no stage set, while he is disabled and not dead and his cure
	//   hasn't run here (DN053 60, Virgil's serum: it disables him and enables his cured self, another reference). Those
	//   are what can become of him after MQ204: MQ206's end starts DN053, which then needs him there; DN053's 45 and the
	//   player kill him.
	// Read by hand (tools/questscan.ps1 -Companion -Quests 0:06B500 and the quests whose aliases hold Virgil: MQ205, MQ206,
	// DN053, BoSM04, BoSM04Postquest and BoSReservations; in play only DN053 60 disables him and only its 45 kills him).
	enum class VirgilFix : std::uint8_t
	{
		kNone,
		kStage5,
		kEnable,
	};
	struct VirgilState
	{
		bool          running = false;    // MQ204 running
		bool          completed = false;  // MQ204 completed
		std::uint16_t stage = 0;          // MQ204's current stage
		bool          disabled = false;   // Virgil's reference
		bool          dead = false;
		bool          cured = false;      // DN053 60 done (Virgil's cure)
	};
	inline constexpr std::uint16_t MQ204_ENABLES_VIRGIL = 5;
	inline constexpr std::uint16_t MQ204_TALK_WITH_AMARI = 15;
	inline constexpr std::uint16_t MQ204_END = 200;
	// a_done(stage): whether that stage of MQ204 is done in this game.
	template <class Done>
	[[nodiscard]] inline VirgilFix FixesVirgil(const VirgilState& a_state, Done&& a_done)
	{
		if (a_done(MQ204_ENABLES_VIRGIL)) {
			return VirgilFix::kNone;
		}
		if (a_state.completed || a_done(MQ204_END)) {
			return !a_state.running && a_state.disabled && !a_state.dead && !a_state.cured ? VirgilFix::kEnable : VirgilFix::kNone;
		}
		constexpr std::uint16_t pastTalk[] = { MQ204_TALK_WITH_AMARI, 17, 20, 50 };  // MQ204's stages from 15 to its end
		const bool past = a_state.stage >= MQ204_TALK_WITH_AMARI || std::ranges::any_of(pastTalk, [&](std::uint16_t a_stage) { return a_done(a_stage); });
		return a_state.running && past ? VirgilFix::kStage5 : VirgilFix::kNone;
	}

	inline const Lock* FindLock(File a_file, std::uint32_t a_quest, std::uint16_t a_stage)
	{
		const auto it = std::ranges::find_if(LOCKS, [&](const Lock& a_lock) {
			return a_lock.file == static_cast<std::uint8_t>(a_file) && a_lock.quest == a_quest && a_lock.stage == a_stage;
		});
		return it != std::end(LOCKS) ? &*it : nullptr;
	}

	// Stages that shut in or kill a player standing in given cells, as they do the player who set off what they end, who
	// was warned and given a countdown by an earlier stage. A friend's copy waits, its quest with it (Verdict::kTrapWaits:
	// other quests go on), while this game's player stands in one of those cells, and is set once they are out. Far
	// Harbor's nuke (DLC03MQ06_NukeHandling, shared with sQuests = safe): 100 launches it (a save, the countdown, the
	// fail-safe timers that set 140 and then 150 if nothing else has); 140 shuts and locks the Nucleus's blast doors
	// (lock level 254, activation blocked); 150 checks the player's parent cell against the Nucleus's three (its
	// DLC03Nucleus, DLC03NucleusMemoryBanks01 and DLC03NucleusSubInterior properties: DLC03Nucleus,
	// DLC03NucleusCommandCenter01 and DLC03NucleusSubInterior01) and, in one, launches the interior nuke, whose impact
	// kills the player (again on a timer until they are dead), else blows up the outside. 100 is HOSTILE's (through the
	// kick-out it sets: a far friend's waits while any Child of Atom is near and is set once none is), so for a friend far
	// away, or one joining later from a save inside, 140 and 150 can come before any countdown here has run out: sealed
	// in and killed, again on every join from that save. Held whether 100 ran
	// here or not: where it ran, its own timers set 140 and 150 on this game's countdown (the friend's copies add nothing
	// but a stage that comes early, the offer to follow taken late), and where it did not, nothing here warns the player.
	// Form IDs in the quest's file, the cells' too; 0 is none.
	struct Trap
	{
		std::uint8_t                 file;
		std::uint32_t                quest;
		std::uint16_t                stage;
		std::array<std::uint32_t, 3> cells;
	};
	inline constexpr std::array<std::uint32_t, 3> NUCLEUS_CELLS = { 0x003A6F, 0x003A99, 0x040F16 };
	inline constexpr Trap TRAPS[] = {
		{ 1, 0x015366, 140, NUCLEUS_CELLS },  // DLC03MQ06_NukeHandling: the blast doors sealed
		{ 1, 0x015366, 150, NUCLEUS_CELLS },  // the blast
	};

	inline const Trap* FindTrap(File a_file, std::uint32_t a_quest, std::uint16_t a_stage)
	{
		const auto it = std::ranges::find_if(TRAPS, [&](const Trap& a_trap) {
			return a_trap.file == static_cast<std::uint8_t>(a_file) && a_trap.quest == a_quest && a_trap.stage == a_stage;
		});
		return it != std::end(TRAPS) ? &*it : nullptr;
	}

	// Whether a friend's stage would shut in or kill this game's player where they stand: a Trap's, with the player's
	// parent cell (its file and form ID in it; none in a loading screen or the main menu) one of its cells.
	inline bool Trapped(File a_file, std::uint32_t a_quest, std::uint16_t a_stage, std::optional<File> a_cellFile, std::uint32_t a_cell)
	{
		const auto trap = FindTrap(a_file, a_quest, a_stage);
		if (!trap || !a_cellFile || static_cast<std::uint8_t>(*a_cellFile) != trap->file || a_cell == 0) {
			return false;
		}
		return std::ranges::find(trap->cells, a_cell) != trap->cells.end();
	}

	// A shared quest's stages that are a timer's of its own script: the stage whose fragment starts the timer, the one
	// its end sets, what that one sets, and the quest's shutdown stage. Goodneighbor's gate guards (FFGoodneighbor08,
	// SILENT): 25 starts a two-hour game timer (StartTimerGameTime), its end sets 200
	// (FFGoodneighbor08Script.OnTimerGameTime), 200 stops the event (300) when this game's player is away from
	// Goodneighbor, and the stop runs 1000 (the quest's shutdown stage, INDX flag 0x04 in Fallout4.esm: it runs whenever
	// any game stops the quest, so right after that game's own 300): Sammy and the new guards deleted, the gate's own
	// guards enabled again. Each game's own timer would run from its own start to its own end, and a friend's 300 would
	// end the host's event while the host is still there (why the quest was denied up to 0.16.1). The host's timer
	// decides for the session: a friend's game never reports these (its own timer's, when its own play started one:
	// ReportsTimer), 1000 included, which its own 300 ran and would delete Sammy and the guards in the host's game while
	// the host's event still runs; and no game sets another's 25, 200 or 300 (TakesTimer): a friend's game setting the
	// host's 25 would start its own timer, its 200 reads where this game's player is, and its 300 would stop the quest
	// there before the host's 1000 came, which a stopped quest drops. The host's 1000 every game takes (taken): the
	// host's event is over for the session; a friend's quest running on past it only keeps Sammy at his post. 10 (Sammy
	// at the gate) and 20 (its scene) come as any stage; each game's timer comes from 20's scene, which sets 25 in a game
	// where it plays (where it never plays, the 20 having come from elsewhere, the game sets its own 25: TIMER_STARTS,
	// below). tools/questscan.ps1 -Safe reads this table: a stage here a friend's game never sets (taken false) never
	// stops the quest early (StopsEarly).
	struct Timer
	{
		std::uint8_t  file;
		std::uint32_t quest;
		std::uint16_t stage;
		bool          taken;  // a friend's game sets the host's all the same (the shutdown stage: it is the host's event's end, not the start of a timer here)
	};
	inline constexpr Timer HOST_TIMERS[] = {
		{ 0, 0x15DE65, 25, false },   // FFGoodneighbor08: StartTimerGameTime(2) in its fragment
		{ 0, 0x15DE65, 200, false },  // the timer's end: sets 300 when this game's player is away from Goodneighbor
		{ 0, 0x15DE65, 300, false },  // the stop 200 sets
		{ 0, 0x15DE65, 1000, true },  // the shutdown stage the stop runs (the guards put back): only the host's is reported, every game takes it
	};

	inline const Timer* FindTimer(File a_file, std::uint32_t a_quest, std::uint16_t a_stage)
	{
		const auto it = std::ranges::find_if(HOST_TIMERS, [&](const Timer& a_timer) {
			return a_timer.file == static_cast<std::uint8_t>(a_file) && a_timer.quest == a_quest && a_timer.stage == a_stage;
		});
		return it != std::end(HOST_TIMERS) ? &*it : nullptr;
	}

	// Whether this game reports a stage of its own: any but a timer's, which only the host's game reports.
	inline bool ReportsTimer(bool a_hosting, const Timer* a_timer)
	{
		return a_hosting || !a_timer;
	}

	// Whether this game sets a friend's stage as far as the timers go: never a timer's start, end or stop (the host's
	// timer runs in the host's game alone; an older game's report of its own is dropped by the host too), but the
	// quest's shutdown stage, the host's event's end, yes.
	inline bool TakesTimer(const Timer* a_timer)
	{
		return !a_timer || a_timer->taken;
	}

	// A timer's start that a scene sets, set by the game itself when the scene didn't play there. FFGoodneighbor08's 20 is
	// Sammy's scene at the gate, which sets 25 (the timer's start) as it plays, only where Sammy is loaded. When the 20 came
	// to a game far from Goodneighbor (a friend's play started the event, a catch-up brought it, a save was made between
	// the two), the scene never plays there, no timer runs, and nothing ever ends the event: Sammy and the new guards stay at
	// that game's gate for good, a run-once quest stuck. So every game, the host's or a friend's, in a session or not, sets
	// its own 25 once the quest has run `within` of play with 20 done and 25 not (the scene had its time). In the host's
	// game that is the host's timer, which ends the event for the session (25 reported by the host; 200, 300 and 1000 as
	// HOST_TIMERS says); in a friend's game its own timer, whose stages it never reports (ReportsTimer), so it ends that
	// game's event alone, as the host's 1000 would. Not once the event is over there (its shutdown stage, `ends`, done: a
	// joiner who caught up 10, 20 and the host's 1000 keeps only Sammy at his post, and starts no timer of its own). Judged
	// by the quest's state alone, whoever set 20: nothing to remember across a load or the session's end. Out of a session
	// and with quest sharing off it runs too (a save stuck so in a session ends its event); where the scene plays but runs
	// past 30 s, it only starts that game's own two-hour timer a little early. Hand-made.
	struct TimerStart
	{
		std::uint8_t         file;
		std::uint32_t        quest;
		std::uint16_t        after;   // the stage whose scene sets `sets`
		std::uint16_t        sets;    // the timer's start (a HOST_TIMERS stage)
		std::uint16_t        ends;    // the quest's shutdown stage: done, the event is over here and no timer is started
		std::chrono::seconds within;  // how long, in play, the scene has to set it first
	};
	inline constexpr TimerStart TIMER_STARTS[] = {
		{ 0, 0x15DE65, 20, 25, 1000, std::chrono::seconds(30) },  // FFGoodneighbor08: Sammy's scene at the gate sets 25; 1000 its shutdown stage
	};

	inline const TimerStart* FindTimerStart(File a_file, std::uint32_t a_quest, std::uint16_t a_after)
	{
		const auto it = std::ranges::find_if(TIMER_STARTS, [&](const TimerStart& a_row) {
			return a_row.file == static_cast<std::uint8_t>(a_file) && a_row.quest == a_quest && a_row.after == a_after;
		});
		return it != std::end(TIMER_STARTS) ? &*it : nullptr;
	}

	// Whether the game sets the timer's start itself now: the quest runs, the scene's stage is done, the start and the
	// shutdown stage aren't (the scene didn't set it; the event isn't over here), and the quest has run `within` of play
	// since (a_played).
	constexpr bool TimerKick(const TimerStart& a_row, bool a_running, bool a_afterDone, bool a_setsDone, bool a_endsDone, Clock::duration a_played)
	{
		return a_running && a_afterDone && !a_setsDone && !a_endsDone && a_played >= a_row.within;
	}

	// Stages whose own script sets a stage of another shared quest (directly, or through a stage of its own quest it
	// sets): DialogueCodsworthPostWar's 50, the talk with Codsworth in Sanctuary, sets Out of Time's 30 and starts his
	// search, its 200 sets Out of Time's 50; Out of Time's 40, the search over, sets Codsworth's 100. Set here ahead of
	// the other quest's stages that came before it, such a stage moves that quest past them, and they are then dropped
	// as already behind it (StageLog::Queue: a quest's stages only move forward): their scripts never run here, and the
	// objectives they show and complete are left as they were. So one is only set once its quest's stages are the
	// oldest still waiting (StageLog::Queue::Poll). Generated with tools/questscan.ps1 -SetsOther from the quest
	// fragment scripts of Fallout4.esm, DLCCoast.esm, DLCRobot.esm and DLCNukaWorld.esm: a fragment's SetStage on a
	// quest property other than its own quest, kept if that property names a shared quest or a quest it can't be
	// matched to (its name isn't the quest's). With the quests the host's sQuests = safe shares taken for shared
	// (QuestFilter::SAFE; tools/questscan.ps1 -Safe -SetsOther): theirs, and the shared quests' stages that set one of
	// theirs (MS19's that move MS19MiscSeeForsythe on, Far Harbor's main quest's that move its own side quests), and
	// the same for the objective-less ones it shares (QuestFilter::SILENT: MS11's that start the Castle's waves, MQ106
	// 900's BoSEnable 10, the Prydwen's arrival). In a session that doesn't share them, an extra row only holds its
	// stage until what came before it is set. Sorted by file, quest and stage.
	struct Setter
	{
		std::uint8_t  file;
		std::uint32_t quest;
		std::uint16_t stage;
	};
	inline constexpr Setter SETS_ANOTHER[] = {
		{ 0, 0x003648, 5 }, { 0, 0x003648, 17 }, { 0, 0x003648, 64 }, { 0, 0x003648, 170 }, { 0, 0x003648, 300 }, { 0, 0x003648, 500 }, { 0, 0x003648, 600 },  // DialogueDiamondCity
		{ 0, 0x0179F3, 5 }, { 0, 0x0179F3, 50 }, { 0, 0x0179F3, 200 },  // DialogueConcordArea
		{ 0, 0x0190BC, 0 }, { 0, 0x0190BC, 22 }, { 0, 0x0190BC, 23 }, { 0, 0x0190BC, 25 }, { 0, 0x0190BC, 30 }, { 0, 0x0190BC, 40 }, { 0, 0x0190BC, 50 },  // DialogueDiamondCityEntrance
		{ 0, 0x0190BC, 52 }, { 0, 0x0190BC, 55 }, { 0, 0x0190BC, 90 }, { 0, 0x0190BC, 200 }, { 0, 0x0190BC, 400 }, { 0, 0x0190BC, 1000 },
		{ 0, 0x01CB51, 120 }, { 0, 0x01CB51, 200 }, { 0, 0x01CB51, 210 },  // MS07a
		{ 0, 0x01CC2A, 0 }, { 0, 0x01CC2A, 8 }, { 0, 0x01CC2A, 10 }, { 0, 0x01CC2A, 34 }, { 0, 0x01CC2A, 38 }, { 0, 0x01CC2A, 40 }, { 0, 0x01CC2A, 55 },  // MQ102
		{ 0, 0x01CC2A, 65 }, { 0, 0x01CC2A, 70 }, { 0, 0x01CC2A, 75 }, { 0, 0x01CC2A, 80 }, { 0, 0x01CC2A, 85 }, { 0, 0x01CC2A, 89 }, { 0, 0x01CC2A, 90 },
		{ 0, 0x01CC2A, 100 }, { 0, 0x01CC2A, 110 }, { 0, 0x01CC2A, 115 }, { 0, 0x01CC2A, 122 }, { 0, 0x01CC2A, 123 }, { 0, 0x01CC2A, 130 }, { 0, 0x01CC2A, 140 },
		{ 0, 0x01CC2A, 150 }, { 0, 0x01CC2A, 1000 },
		{ 0, 0x01D727, 10 }, { 0, 0x01D727, 40 }, { 0, 0x01D727, 500 },  // FFDiamondCity01
		{ 0, 0x01D806, 10 }, { 0, 0x01D806, 77 }, { 0, 0x01D806, 79 },  // DN092
		{ 0, 0x01E64E, 50 }, { 0, 0x01E64E, 200 }, { 0, 0x01E64E, 275 },  // DialogueCodsworthPostWar
		{ 0, 0x01F25E, 50 }, { 0, 0x01F25E, 205 }, { 0, 0x01F25E, 210 },  // MQ104
		{ 0, 0x02074B, 300 }, { 0, 0x02074B, 500 }, { 0, 0x02074B, 510 },  // CZ
		{ 0, 0x0229E5, 100 },  // MQ103
		{ 0, 0x0229E6, 0 }, { 0, 0x0229E6, 62 }, { 0, 0x0229E6, 200 }, { 0, 0x0229E6, 600 }, { 0, 0x0229E6, 1000 },  // MQ105
		{ 0, 0x0229E7, 0 }, { 0, 0x0229E7, 10 }, { 0, 0x0229E7, 500 }, { 0, 0x0229E7, 900 }, { 0, 0x0229E7, 1000 }, { 0, 0x0229E7, 1150 }, { 0, 0x0229E7, 2000 },  // MQ106
		{ 0, 0x0229E8, 0 }, { 0, 0x0229E8, 15 }, { 0, 0x0229E8, 17 }, { 0, 0x0229E8, 100 }, { 0, 0x0229E8, 110 }, { 0, 0x0229E8, 150 },  // MQ201
		{ 0, 0x0229E9, 0 }, { 0, 0x0229E9, 300 },  // MQ202
		{ 0, 0x0229EA, 0 }, { 0, 0x0229EA, 20 },  // MQ203
		{ 0, 0x0229EB, 40 }, { 0, 0x0229EB, 100 },  // MQ205
		{ 0, 0x0229EC, 1 }, { 0, 0x0229EC, 5 }, { 0, 0x0229EC, 10 },  // MQ207
		{ 0, 0x0229EE, 0 }, { 0, 0x0229EE, 1 }, { 0, 0x0229EE, 2 }, { 0, 0x0229EE, 3 }, { 0, 0x0229EE, 300 }, { 0, 0x0229EE, 310 }, { 0, 0x0229EE, 355 },  // MQ302
		{ 0, 0x0229EE, 357 }, { 0, 0x0229EE, 360 }, { 0, 0x0229EE, 400 }, { 0, 0x0229EE, 425 }, { 0, 0x0229EE, 430 }, { 0, 0x0229EE, 460 }, { 0, 0x0229EE, 500 },
		{ 0, 0x0229EE, 600 }, { 0, 0x0229EE, 700 }, { 0, 0x0229EE, 710 }, { 0, 0x0229EE, 720 }, { 0, 0x0229EE, 730 }, { 0, 0x0229EE, 740 }, { 0, 0x0229EE, 750 },
		{ 0, 0x0229EE, 800 }, { 0, 0x0229EE, 900 }, { 0, 0x0229EE, 1000 },
		{ 0, 0x0229F6, 10 }, { 0, 0x0229F6, 60 }, { 0, 0x0229F6, 70 }, { 0, 0x0229F6, 900 },  // MS01
		{ 0, 0x0229F7, 9 }, { 0, 0x0229F7, 1000 },  // MS02
		{ 0, 0x0229FC, 0 }, { 0, 0x0229FC, 10 }, { 0, 0x0229FC, 40 },  // MS07
		{ 0, 0x0229FD, 10 }, { 0, 0x0229FD, 19 }, { 0, 0x0229FD, 20 }, { 0, 0x0229FD, 35 }, { 0, 0x0229FD, 37 }, { 0, 0x0229FD, 40 },  // MS07b
		{ 0, 0x0229FE, 0 }, { 0, 0x0229FE, 1 }, { 0, 0x0229FE, 190 }, { 0, 0x0229FE, 290 }, { 0, 0x0229FE, 300 }, { 0, 0x0229FE, 305 }, { 0, 0x0229FE, 500 },  // MS07c
		{ 0, 0x0229FE, 600 },
		{ 0, 0x022A00, 100 }, { 0, 0x022A00, 150 }, { 0, 0x022A00, 340 }, { 0, 0x022A00, 360 }, { 0, 0x022A00, 400 }, { 0, 0x022A00, 410 }, { 0, 0x022A00, 450 },  // MS09
		{ 0, 0x022A00, 480 }, { 0, 0x022A00, 500 }, { 0, 0x022A00, 555 }, { 0, 0x022A00, 560 }, { 0, 0x022A00, 600 }, { 0, 0x022A00, 640 }, { 0, 0x022A00, 650 },
		{ 0, 0x022A00, 750 }, { 0, 0x022A00, 800 }, { 0, 0x022A00, 850 },
		{ 0, 0x022A02, 170 }, { 0, 0x022A02, 200 }, { 0, 0x022A02, 775 }, { 0, 0x022A02, 1050 }, { 0, 0x022A02, 1100 },  // MS11
		{ 0, 0x022A05, 10 },  // MS14
		{ 0, 0x022A07, 1 }, { 0, 0x022A07, 20 }, { 0, 0x022A07, 59 }, { 0, 0x022A07, 89 }, { 0, 0x022A07, 199 }, { 0, 0x022A07, 200 }, { 0, 0x022A07, 230 },  // MS16
		{ 0, 0x022A07, 260 }, { 0, 0x022A07, 270 },
		{ 0, 0x022A0A, 4 }, { 0, 0x022A0A, 9 }, { 0, 0x022A0A, 35 }, { 0, 0x022A0A, 60 }, { 0, 0x022A0A, 100 }, { 0, 0x022A0A, 150 }, { 0, 0x022A0A, 400 },  // MS19
		{ 0, 0x026340, 3 }, { 0, 0x026340, 4 }, { 0, 0x026340, 30 }, { 0, 0x026340, 50 },  // DN121
		{ 0, 0x026AA0, 15 },  // DN120
		{ 0, 0x027411, 30 }, { 0, 0x027411, 40 }, { 0, 0x027411, 50 },  // COMMacCreadyQuest: FFGoodneighbor06 100 (by hand, with the companions' quests)
		{ 0, 0x02B4E9, 350 },  // Inst303
		{ 0, 0x02BF20, 0 }, { 0, 0x02BF20, 200 },  // BoS200
		{ 0, 0x02BF21, 0 }, { 0, 0x02BF21, 1 }, { 0, 0x02BF21, 2 }, { 0, 0x02BF21, 3 }, { 0, 0x02BF21, 4 }, { 0, 0x02BF21, 5 }, { 0, 0x02BF21, 10 },  // BoS201
		{ 0, 0x02BF21, 15 }, { 0, 0x02BF21, 100 }, { 0, 0x02BF21, 140 }, { 0, 0x02BF21, 150 }, { 0, 0x02BF21, 160 }, { 0, 0x02BF21, 170 }, { 0, 0x02BF21, 255 },
		{ 0, 0x02C8CB, 100 }, { 0, 0x02C8CB, 500 }, { 0, 0x02C8CB, 600 }, { 0, 0x02C8CB, 700 }, { 0, 0x02C8CB, 10700 }, { 0, 0x02C8CB, 10900 },  // RR302
		{ 0, 0x033582, 35 }, { 0, 0x033582, 40 },  // DialogueGoodneighbor
		{ 0, 0x03A457, 0 },  // Min02
		{ 0, 0x03F244, 14 }, { 0, 0x03F244, 15 }, { 0, 0x03F244, 102 }, { 0, 0x03F244, 300 }, { 0, 0x03F244, 400 },  // DialogueVault81
		{ 0, 0x043275, 1 }, { 0, 0x043275, 2 }, { 0, 0x043275, 100 }, { 0, 0x043275, 110 }, { 0, 0x043275, 200 }, { 0, 0x043275, 300 }, { 0, 0x043275, 350 },  // RR303
		{ 0, 0x043275, 1010 }, { 0, 0x043275, 1020 }, { 0, 0x043275, 1030 }, { 0, 0x043275, 1050 }, { 0, 0x043275, 1100 }, { 0, 0x043275, 1150 }, { 0, 0x043275, 1300 },
		{ 0, 0x043275, 1400 }, { 0, 0x043275, 10200 },
		{ 0, 0x04402C, 0 }, { 0, 0x04402C, 1 }, { 0, 0x04402C, 2 }, { 0, 0x04402C, 3 }, { 0, 0x04402C, 4 }, { 0, 0x04402C, 5 }, { 0, 0x04402C, 6 },  // BoSM02
		{ 0, 0x04402C, 7 }, { 0, 0x04402C, 8 }, { 0, 0x04402C, 9 }, { 0, 0x04402C, 10 }, { 0, 0x04402C, 430 },
		{ 0, 0x0456E8, 12 }, { 0, 0x0456E8, 30 },  // FFDiamondCity07
		{ 0, 0x0459D2, 800 }, { 0, 0x0459D2, 1050 }, { 0, 0x0459D2, 1100 },  // RR101
		{ 0, 0x046BB5, 255 },  // DN131
		{ 0, 0x047E90, 100 }, { 0, 0x047E90, 150 },  // MS09Intro
		{ 0, 0x04AD05, 5 }, { 0, 0x04AD05, 100 }, { 0, 0x04AD05, 150 },  // DN101
		{ 0, 0x04AF6C, 20 },  // BoS201Radio
		{ 0, 0x0503B8, 50 },  // MS09Mission01
		{ 0, 0x052392, 5 },  // DialogueInstituteReactScene1
		{ 0, 0x0537FC, 0 }, { 0, 0x0537FC, 10 }, { 0, 0x0537FC, 20 }, { 0, 0x0537FC, 30 }, { 0, 0x0537FC, 40 }, { 0, 0x0537FC, 50 }, { 0, 0x0537FC, 255 },  // BoS201B
		{ 0, 0x0537FF, 0 }, { 0, 0x0537FF, 1 }, { 0, 0x0537FF, 2 }, { 0, 0x0537FF, 20 }, { 0, 0x0537FF, 255 },  // BoS202
		{ 0, 0x05BC93, 1 }, { 0, 0x05BC93, 450 }, { 0, 0x05BC93, 475 },  // DialogueRailroad
		{ 0, 0x05DDAB, 0 }, { 0, 0x05DDAB, 10 }, { 0, 0x05DDAB, 20 }, { 0, 0x05DDAB, 30 }, { 0, 0x05DDAB, 40 }, { 0, 0x05DDAB, 50 }, { 0, 0x05DDAB, 52 },  // BoS100
		{ 0, 0x05DDAB, 55 }, { 0, 0x05DDAB, 255 }, { 0, 0x05DDAB, 275 },
		{ 0, 0x05DEE4, 0 }, { 0, 0x05DEE4, 1 }, { 0, 0x05DEE4, 20 }, { 0, 0x05DEE4, 100 }, { 0, 0x05DEE4, 220 }, { 0, 0x05DEE4, 230 }, { 0, 0x05DEE4, 250 },  // Min01
		{ 0, 0x05DEE4, 1500 }, { 0, 0x05DEE4, 2000 }, { 0, 0x05DEE4, 2010 },
		{ 0, 0x05F76C, 117 },  // DialogueBunkerHillGenericNPCs
		{ 0, 0x05FD90, 700 },  // RRM01
		{ 0, 0x064C66, 250 },  // DN009_MQ205
		{ 0, 0x064EC7, 0 }, { 0, 0x064EC7, 10 }, { 0, 0x064EC7, 40 }, { 0, 0x064EC7, 50 },  // BoSR01
		{ 0, 0x068D7B, 1 }, { 0, 0x068D7B, 2 }, { 0, 0x068D7B, 30 }, { 0, 0x068D7B, 100 },  // BoS100Fight
		{ 0, 0x06B500, 0 }, { 0, 0x06B500, 5 }, { 0, 0x06B500, 15 }, { 0, 0x06B500, 17 }, { 0, 0x06B500, 200 },  // MQ204
		{ 0, 0x06D41F, 500 },  // MQ201Piper
		{ 0, 0x06D646, 1 }, { 0, 0x06D646, 2 }, { 0, 0x06D646, 3 }, { 0, 0x06D646, 4 }, { 0, 0x06D646, 5 }, { 0, 0x06D646, 6 }, { 0, 0x06D646, 7 },  // DN084
		{ 0, 0x06D646, 8 }, { 0, 0x06D646, 9 }, { 0, 0x06D646, 12 }, { 0, 0x06D646, 15 }, { 0, 0x06D646, 20 }, { 0, 0x06D646, 100 }, { 0, 0x06D646, 110 },
		{ 0, 0x06D646, 120 }, { 0, 0x06D646, 210 }, { 0, 0x06D646, 229 }, { 0, 0x06D646, 260 }, { 0, 0x06D646, 300 }, { 0, 0x06D646, 340 }, { 0, 0x06D646, 345 },
		{ 0, 0x06D646, 350 }, { 0, 0x06D646, 360 }, { 0, 0x06D646, 369 }, { 0, 0x06D646, 395 }, { 0, 0x06D646, 410 }, { 0, 0x06D646, 420 }, { 0, 0x06D646, 450 },
		{ 0, 0x06D646, 500 },
		{ 0, 0x06F102, 5 }, { 0, 0x06F102, 10 },  // BoS100Radio
		{ 0, 0x06F5C1, 0 }, { 0, 0x06F5C1, 1 }, { 0, 0x06F5C1, 2 }, { 0, 0x06F5C1, 50 }, { 0, 0x06F5C1, 320 }, { 0, 0x06F5C1, 455 }, { 0, 0x06F5C1, 555 },  // BoS101
		{ 0, 0x06FA37, 0 }, { 0, 0x06FA37, 800 }, { 0, 0x06FA37, 1050 },  // RR102
		{ 0, 0x07CC61, 10 },  // RR301
		{ 0, 0x084E40, 380 },  // MS13MarowskiRevenge
		{ 0, 0x0980FD, 15 },  // MQ205_InstituteRadio
		{ 0, 0x099E5D, 13 },  // Vault81Tour
		{ 0, 0x09FF4E, 0 }, { 0, 0x09FF4E, 30 }, { 0, 0x09FF4E, 255 },  // BoS203
		{ 0, 0x0A274B, 200 },  // Inst305
		{ 0, 0x0A8257, 0 }, { 0, 0x0A8257, 1600 }, { 0, 0x0A8257, 1700 }, { 0, 0x0A8257, 1800 }, { 0, 0x0A8257, 2000 },  // InstM02
		{ 0, 0x0A8258, 50 }, { 0, 0x0A8258, 95 }, { 0, 0x0A8258, 200 },  // Inst302
		{ 0, 0x0AA778, 0 },  // Min03
		{ 0, 0x0ABF55, 500 },  // DN029FirstWave
		{ 0, 0x0AC7B3, 20 }, { 0, 0x0AC7B3, 25 }, { 0, 0x0AC7B3, 30 }, { 0, 0x0AC7B3, 200 },  // Inst306
		{ 0, 0x0ADCA6, 400 }, { 0, 0x0ADCA6, 450 },  // DN029SecondWaveA
		{ 0, 0x0ADCE5, 0 }, { 0, 0x0ADCE5, 1 }, { 0, 0x0ADCE5, 2 }, { 0, 0x0ADCE5, 3 }, { 0, 0x0ADCE5, 4 }, { 0, 0x0ADCE5, 11 }, { 0, 0x0ADCE5, 105 },  // BoSM04
		{ 0, 0x0ADCE5, 255 },
		{ 0, 0x0ADCE7, 63 }, { 0, 0x0ADCE7, 64 }, { 0, 0x0ADCE7, 80 }, { 0, 0x0ADCE7, 100 },  // DN053
		{ 0, 0x0AE44C, 500 }, { 0, 0x0AE44C, 1000 },  // DN029SecondWaveB
		{ 0, 0x0AE51C, 0 }, { 0, 0x0AE51C, 1 }, { 0, 0x0AE51C, 2 }, { 0, 0x0AE51C, 3 }, { 0, 0x0AE51C, 4 }, { 0, 0x0AE51C, 65 }, { 0, 0x0AE51C, 75 },  // BoS301
		{ 0, 0x0AE51C, 76 }, { 0, 0x0AE51C, 90 }, { 0, 0x0AE51C, 170 }, { 0, 0x0AE51C, 255 },
		{ 0, 0x0B1752, 0 }, { 0, 0x0B1752, 20 }, { 0, 0x0B1752, 500 }, { 0, 0x0B1752, 1050 }, { 0, 0x0B1752, 1200 },  // MQ206
		{ 0, 0x0B1D79, 0 }, { 0, 0x0B1D79, 1 }, { 0, 0x0B1D79, 30 }, { 0, 0x0B1D79, 116 }, { 0, 0x0B1D79, 119 }, { 0, 0x0B1D79, 120 }, { 0, 0x0B1D79, 145 },  // BoSM01
		{ 0, 0x0B1D79, 149 }, { 0, 0x0B1D79, 150 }, { 0, 0x0B1D79, 200 },
		{ 0, 0x0B1F1D, 100 }, { 0, 0x0B1F1D, 400 },  // RRR01a
		{ 0, 0x0B26BC, 1100 }, { 0, 0x0B26BC, 1200 }, { 0, 0x0B26BC, 1400 }, { 0, 0x0B26BC, 1475 }, { 0, 0x0B26BC, 1500 },  // MQ206RR
		{ 0, 0x0B26BD, 1100 }, { 0, 0x0B26BD, 1200 }, { 0, 0x0B26BD, 1375 }, { 0, 0x0B26BD, 1400 }, { 0, 0x0B26BD, 1500 },  // MQ206BoS
		{ 0, 0x0B26BE, 1100 }, { 0, 0x0B26BE, 1200 }, { 0, 0x0B26BE, 1350 }, { 0, 0x0B26BE, 1400 }, { 0, 0x0B26BE, 1450 }, { 0, 0x0B26BE, 1475 }, { 0, 0x0B26BE, 1500 },  // MQ206Min
		{ 0, 0x0B26C2, 300 },  // RRR04
		{ 0, 0x0B2D48, 5 }, { 0, 0x0B2D48, 10 }, { 0, 0x0B2D48, 15 }, { 0, 0x0B2D48, 20 }, { 0, 0x0B2D48, 25 }, { 0, 0x0B2D48, 100 }, { 0, 0x0B2D48, 1050 },  // RR201
		{ 0, 0x0B2D48, 8900 },
		{ 0, 0x0B8464, 500 },  // V81_00_Intro
		{ 0, 0x0B926B, 120 },  // RRR03
		{ 0, 0x0B9F9D, 0 }, { 0, 0x0B9F9D, 1 }, { 0, 0x0B9F9D, 2 }, { 0, 0x0B9F9D, 20 }, { 0, 0x0B9F9D, 180 }, { 0, 0x0B9F9D, 255 },  // BoS302
		{ 0, 0x0BACE9, 60 }, { 0, 0x0BACE9, 70 }, { 0, 0x0BACE9, 80 },  // BoSM01DistressSignals
		{ 0, 0x0BACFF, 30 }, { 0, 0x0BACFF, 85 }, { 0, 0x0BACFF, 100 }, { 0, 0x0BACFF, 200 },  // Inst307
		{ 0, 0x0BAD00, 50 }, { 0, 0x0BAD00, 200 },  // Inst308
		{ 0, 0x0BDB04, 0 }, { 0, 0x0BDB04, 15 }, { 0, 0x0BDB04, 20 }, { 0, 0x0BDB04, 40 }, { 0, 0x0BDB04, 50 }, { 0, 0x0BDB04, 100 }, { 0, 0x0BDB04, 180 },  // MinDefendCastle
		{ 0, 0x0BDB04, 200 },
		{ 0, 0x0C30DC, 0 }, { 0, 0x0C30DC, 10 }, { 0, 0x0C30DC, 40 }, { 0, 0x0C30DC, 50 },  // BosR02
		{ 0, 0x0C5093, 650 },  // DN019JoinCult
		{ 0, 0x0C8675, 0 },  // BoSR03
		{ 0, 0x0CF3E2, 0 },  // BoSR04
		{ 0, 0x0CF3E3, 10 }, { 0, 0x0CF3E3, 20 },  // BoSR04_AO_Scribe
		{ 0, 0x0D1EB2, 0 },  // BoSR05
		{ 0, 0x0DDFDB, 0 }, { 0, 0x0DDFDB, 1 }, { 0, 0x0DDFDB, 15 }, { 0, 0x0DDFDB, 30 }, { 0, 0x0DDFDB, 50 },  // Min301
		{ 0, 0x0DFB3C, 0 }, { 0, 0x0DFB3C, 500 },  // MinDestBoS
		{ 0, 0x0E2058, 300 }, { 0, 0x0E2058, 1000 },  // Inst301
		{ 0, 0x0F8D39, 200 },  // DN084_BoS303Battle
		{ 0, 0x0F8D3A, 200 },  // DN084_Inst303Battle
		{ 0, 0x0FDC8C, 0 }, { 0, 0x0FDC8C, 1 }, { 0, 0x0FDC8C, 2 }, { 0, 0x0FDC8C, 3 }, { 0, 0x0FDC8C, 30 }, { 0, 0x0FDC8C, 200 }, { 0, 0x0FDC8C, 210 },  // BoS303
		{ 0, 0x0FDC8C, 220 }, { 0, 0x0FDC8C, 255 },
		{ 0, 0x0FF3C2, 600 }, { 0, 0x0FF3C2, 1000 },  // DN011
		{ 0, 0x107A1C, 0 }, { 0, 0x107A1C, 30 }, { 0, 0x107A1C, 255 },  // BoS302B
		{ 0, 0x108EC0, 100 },  // FFGoodneighbor01
		{ 0, 0x10C64A, 10 }, { 0, 0x10C64A, 350 }, { 0, 0x10C64A, 360 }, { 0, 0x10C64A, 1910 }, { 0, 0x10C64A, 2000 },  // MQ302Min
		{ 0, 0x10C64B, 300 }, { 0, 0x10C64B, 1000 },  // MQ302BoS
		{ 0, 0x10C64C, 10 }, { 0, 0x10C64C, 325 }, { 0, 0x10C64C, 326 }, { 0, 0x10C64C, 330 }, { 0, 0x10C64C, 950 }, { 0, 0x10C64C, 1000 },  // MQ302RR
		{ 0, 0x11B36E, 475 },  // MinRecruit00
		{ 0, 0x121D0C, 350 },  // DN136_Attack: MQ302 425
		{ 0, 0x122221, 300 },  // FFBunkerHill02
		{ 0, 0x1323AB, 0 }, { 0, 0x1323AB, 90 }, { 0, 0x1323AB, 200 },  // FFGoodneighbor07
		{ 0, 0x134297, 0 },  // MQ106Investigations
		{ 0, 0x136329, 0 },  // Min207
		{ 0, 0x138442, 20 },  // CZPostQuest
		{ 0, 0x13C640, 255 },  // BoS204
		{ 0, 0x142EDC, 0 },  // BoSM00
		{ 0, 0x142FD3, 1 }, { 0, 0x142FD3, 20 }, { 0, 0x142FD3, 25 }, { 0, 0x142FD3, 27 }, { 0, 0x142FD3, 30 }, { 0, 0x142FD3, 100 }, { 0, 0x142FD3, 200 },  // RR304
		{ 0, 0x142FD3, 300 }, { 0, 0x142FD3, 400 }, { 0, 0x142FD3, 500 }, { 0, 0x142FD3, 600 }, { 0, 0x142FD3, 700 }, { 0, 0x142FD3, 800 }, { 0, 0x142FD3, 900 },
		{ 0, 0x142FD3, 950 }, { 0, 0x142FD3, 1000 }, { 0, 0x142FD3, 1100 }, { 0, 0x142FD3, 1200 }, { 0, 0x142FD3, 1300 }, { 0, 0x142FD3, 1400 }, { 0, 0x142FD3, 1500 },
		{ 0, 0x142FD3, 1600 },
		{ 0, 0x145722, 0 }, { 0, 0x145722, 1 },  // BoSM04Postquest
		{ 0, 0x146C84, 200 },  // MS10b
		{ 0, 0x14A24C, 300 },  // MS07cTapes
		{ 0, 0x14B717, 7 }, { 0, 0x14B717, 25 }, { 0, 0x14B717, 50 }, { 0, 0x14B717, 125 }, { 0, 0x14B717, 150 }, { 0, 0x14B717, 157 }, { 0, 0x14B717, 225 },  // MS05B
		{ 0, 0x14B717, 250 }, { 0, 0x14B717, 252 }, { 0, 0x14B717, 253 }, { 0, 0x14B717, 280 }, { 0, 0x14B717, 400 }, { 0, 0x14B717, 440 }, { 0, 0x14B717, 495 },
		{ 0, 0x14B717, 500 }, { 0, 0x14B717, 510 }, { 0, 0x14B717, 750 }, { 0, 0x14B717, 800 }, { 0, 0x14B717, 1100 },
		{ 0, 0x14DCFE, 20 },  // MS07bGrasshopper
		{ 0, 0x153307, 0 },  // DialogueRailroadLiamFuneral
		{ 0, 0x15BD39, 30 }, { 0, 0x15BD39, 300 },  // InstMassFusion
		{ 0, 0x162A3E, 10 },  // BoS303LL
		{ 0, 0x16454E, 620 },  // COMCurieQuest: RR101 110 (by hand, with the companions' quests)
		{ 0, 0x16854F, 9 }, { 0, 0x16854F, 10 },  // MS05BTapes
		{ 0, 0x168550, 20 }, { 0, 0x168550, 30 },  // MS05BPostQuest
		{ 0, 0x16C207, 100 }, { 0, 0x16C207, 300 },  // RRKickOut
		{ 0, 0x173ED9, 0 }, { 0, 0x173ED9, 1 }, { 0, 0x173ED9, 2 }, { 0, 0x173ED9, 10 }, { 0, 0x173ED9, 20 }, { 0, 0x173ED9, 25 }, { 0, 0x173ED9, 40 },  // BoS304
		{ 0, 0x173ED9, 50 }, { 0, 0x173ED9, 55 }, { 0, 0x173ED9, 255 },
		{ 0, 0x174029, 0 }, { 0, 0x174029, 1 }, { 0, 0x174029, 2 }, { 0, 0x174029, 3 }, { 0, 0x174029, 4 }, { 0, 0x174029, 5 }, { 0, 0x174029, 6 },  // Inst307Fight
		{ 0, 0x174029, 7 }, { 0, 0x174029, 8 }, { 0, 0x174029, 10 }, { 0, 0x174029, 110 }, { 0, 0x174029, 120 }, { 0, 0x174029, 130 }, { 0, 0x174029, 200 },
		{ 0, 0x174029, 300 }, { 0, 0x174029, 320 }, { 0, 0x174029, 350 }, { 0, 0x174029, 390 }, { 0, 0x174029, 400 }, { 0, 0x174029, 1000 },
		{ 0, 0x1761C7, 20 }, { 0, 0x1761C7, 30 }, { 0, 0x1761C7, 40 },  // DialogueDrinkingBuddy
		{ 0, 0x1764DF, 5 },  // FFDiamondCity10
		{ 0, 0x176E24, 425 }, { 0, 0x176E24, 500 }, { 0, 0x176E24, 600 }, { 0, 0x176E24, 1000 },  // DNPrime_BoS304: BoS304 60 and 70, BoS304VB 255
		{ 0, 0x17CA39, 10 },  // Inst307ChangeLocation
		{ 0, 0x17D18C, 700 },  // DialogueGoodneighborRufus
		{ 0, 0x182EAE, 0 }, { 0, 0x182EAE, 10 }, { 0, 0x182EAE, 255 },  // BoS305
		{ 0, 0x1851A0, 10 },  // BoSEnable
		{ 0, 0x185E58, 1 }, { 0, 0x185E58, 2 }, { 0, 0x185E58, 100 }, { 0, 0x185E58, 200 },  // RRAct3Pickup: MQ206Min and MQ206BoS 1500, RR201 50, 400 and 100
		{ 0, 0x19E746, 100 },  // RRAct3Lost
		{ 0, 0x1A001C, 70 }, { 0, 0x1A001C, 75 },  // Min00
		{ 0, 0x2041BC, 25 },  // DialogueDiamondCityExtra
		{ 0, 0x215CC7, 10 },  // MQ302Post: MQ302Min 2000
		{ 0, 0x225917, 10 },  // BoSPostQuestMMWon
		{ 1, 0x001B3E, 10 }, { 1, 0x001B3E, 100 },  // DLC03MQ00
		{ 1, 0x001B3F, 400 }, { 1, 0x001B3F, 500 },  // DLC03MQ01
		{ 1, 0x001B40, 0 }, { 1, 0x001B40, 1 }, { 1, 0x001B40, 200 }, { 1, 0x001B40, 210 }, { 1, 0x001B40, 220 }, { 1, 0x001B40, 400 }, { 1, 0x001B40, 600 },  // DLC03MQ02
		{ 1, 0x001B40, 650 }, { 1, 0x001B40, 700 }, { 1, 0x001B40, 800 },
		{ 1, 0x001B41, 100 }, { 1, 0x001B41, 250 }, { 1, 0x001B41, 350 }, { 1, 0x001B41, 400 }, { 1, 0x001B41, 500 }, { 1, 0x001B41, 1000 },  // DLC03MQ03
		{ 1, 0x001B42, 1 }, { 1, 0x001B42, 15 }, { 1, 0x001B42, 150 }, { 1, 0x001B42, 250 }, { 1, 0x001B42, 350 }, { 1, 0x001B42, 450 }, { 1, 0x001B42, 550 },  // DLC03MQ04
		{ 1, 0x001B42, 1000 },
		{ 1, 0x001B43, 0 }, { 1, 0x001B43, 1 }, { 1, 0x001B43, 50 }, { 1, 0x001B43, 60 }, { 1, 0x001B43, 105 }, { 1, 0x001B43, 120 }, { 1, 0x001B43, 125 },  // DLC03MQ05
		{ 1, 0x001B43, 220 }, { 1, 0x001B43, 230 }, { 1, 0x001B43, 240 }, { 1, 0x001B43, 250 }, { 1, 0x001B43, 500 }, { 1, 0x001B43, 850 }, { 1, 0x001B43, 8900 },
		{ 1, 0x001B44, 1 }, { 1, 0x001B44, 2 }, { 1, 0x001B44, 3 }, { 1, 0x001B44, 200 }, { 1, 0x001B44, 250 }, { 1, 0x001B44, 500 },  // DLC03MQ06
		{ 1, 0x004C8E, 30 }, { 1, 0x004C8E, 52 }, { 1, 0x004C8E, 55 }, { 1, 0x004C8E, 57 }, { 1, 0x004C8E, 60 }, { 1, 0x004C8E, 70 }, { 1, 0x004C8E, 75 },  // DLC03CoA_DialogueNucleus
		{ 1, 0x004C8E, 90 }, { 1, 0x004C8E, 92 }, { 1, 0x004C8E, 96 }, { 1, 0x004C8E, 97 }, { 1, 0x004C8E, 98 }, { 1, 0x004C8E, 99 }, { 1, 0x004C8E, 115 },
		{ 1, 0x004C8E, 117 }, { 1, 0x004C8E, 119 }, { 1, 0x004C8E, 120 }, { 1, 0x004C8E, 124 }, { 1, 0x004C8E, 125 }, { 1, 0x004C8E, 130 },
		{ 1, 0x004C8F, 3 }, { 1, 0x004C8F, 100 }, { 1, 0x004C8F, 150 },  // DLC03CoA_DialogueNucleusEntrance
		{ 1, 0x004F2C, 145 }, { 1, 0x004F2C, 150 },  // DLC03MQPostQuest
		{ 1, 0x005BD7, 700 }, { 1, 0x005BD7, 710 }, { 1, 0x005BD7, 720 }, { 1, 0x005BD7, 9000 },  // DLC03DialogueFarHarbor
		{ 1, 0x00A990, 0 }, { 1, 0x00A990, 100 }, { 1, 0x00A990, 250 }, { 1, 0x00A990, 290 }, { 1, 0x00A990, 300 }, { 1, 0x00A990, 375 },  // DLC03FarHarborFF03a
		{ 1, 0x00A991, 100 }, { 1, 0x00A991, 200 }, { 1, 0x00A991, 500 }, { 1, 0x00A991, 9000 },  // DLC03FarHarborS01
		{ 1, 0x00A992, 1 }, { 1, 0x00A992, 50 }, { 1, 0x00A992, 100 }, { 1, 0x00A992, 500 },  // DLC03FarHarborM01
		{ 1, 0x00AB19, 150 }, { 1, 0x00AB19, 200 }, { 1, 0x00AB19, 350 },  // DLC03FarHarborS01Defend
		{ 1, 0x00AEC3, 1 }, { 1, 0x00AEC3, 100 }, { 1, 0x00AEC3, 200 }, { 1, 0x00AEC3, 300 }, { 1, 0x00AEC3, 325 }, { 1, 0x00AEC3, 400 },  // DLC03FarHarborS02
		{ 1, 0x00AEC4, 50 }, { 1, 0x00AEC4, 100 }, { 1, 0x00AEC4, 300 }, { 1, 0x00AEC4, 350 },  // DLC03FarHarborFF03b
		{ 1, 0x00AFB1, 0 }, { 1, 0x00AFB1, 20 }, { 1, 0x00AFB1, 100 }, { 1, 0x00AFB1, 150 }, { 1, 0x00AFB1, 700 }, { 1, 0x00AFB1, 725 }, { 1, 0x00AFB1, 750 },  // DLC03AtomM01
		{ 1, 0x01055C, 10 }, { 1, 0x01055C, 200 },  // DLC03CoA_FFNucleus01
		{ 1, 0x013F39, 40 }, { 1, 0x013F39, 200 }, { 1, 0x013F39, 1000 },  // DLC03Acadia_BoS
		{ 1, 0x013F3A, 40 }, { 1, 0x013F3A, 200 }, { 1, 0x013F3A, 1000 },  // DLC03Acadia_Institute
		{ 1, 0x015366, 5 }, { 1, 0x015366, 7 }, { 1, 0x015366, 10 }, { 1, 0x015366, 15 }, { 1, 0x015366, 20 }, { 1, 0x015366, 100 }, { 1, 0x015366, 150 },  // DLC03MQ06_NukeHandling
		{ 1, 0x01536F, 600 }, { 1, 0x01536F, 700 }, { 1, 0x01536F, 750 },  // DLC03AcadiaM01
		{ 1, 0x01AC2B, 2 }, { 1, 0x01AC2B, 5 }, { 1, 0x01AC2B, 10 }, { 1, 0x01AC2B, 50 },  // DLC03MQ06_WindFarmHandling
		{ 1, 0x01B0AF, 100 }, { 1, 0x01B0AF, 700 },  // DLC03AtomM02
		{ 1, 0x01CBFA, 100 }, { 1, 0x01CBFA, 102 }, { 1, 0x01CBFA, 104 }, { 1, 0x01CBFA, 106 }, { 1, 0x01CBFA, 108 }, { 1, 0x01CBFA, 110 }, { 1, 0x01CBFA, 115 },  // DLC03MQ04_01
		{ 1, 0x01CBFA, 120 }, { 1, 0x01CBFA, 160 }, { 1, 0x01CBFA, 250 }, { 1, 0x01CBFA, 300 },
		{ 1, 0x01CBFE, 100 }, { 1, 0x01CBFE, 250 }, { 1, 0x01CBFE, 300 },  // DLC03MQ04_02
		{ 1, 0x01D165, 100 }, { 1, 0x01D165, 250 }, { 1, 0x01D165, 300 },  // DLC03MQ04_03
		{ 1, 0x01E3FE, 100 },  // DLC03MQ04_05
		{ 1, 0x01E3FF, 100 }, { 1, 0x01E3FF, 250 }, { 1, 0x01E3FF, 300 },  // DLC03MQ04_04
		{ 1, 0x02039A, 0 }, { 1, 0x02039A, 50 }, { 1, 0x02039A, 100 }, { 1, 0x02039A, 300 }, { 1, 0x02039A, 350 },  // DLC03FarHarborFF03c
		{ 1, 0x020BF1, 250 }, { 1, 0x020BF1, 650 }, { 1, 0x020BF1, 670 },  // DLC03DialogueDiMA
		{ 1, 0x02127F, 1 }, { 1, 0x02127F, 95 }, { 1, 0x02127F, 255 }, { 1, 0x02127F, 270 }, { 1, 0x02127F, 290 }, { 1, 0x02127F, 300 }, { 1, 0x02127F, 750 },  // DLC03MQ06a
		{ 1, 0x02127F, 755 }, { 1, 0x02127F, 760 }, { 1, 0x02127F, 765 }, { 1, 0x02127F, 770 }, { 1, 0x02127F, 780 }, { 1, 0x02127F, 785 }, { 1, 0x02127F, 790 },
		{ 1, 0x02127F, 1000 },
		{ 1, 0x02399F, 0 }, { 1, 0x02399F, 1 }, { 1, 0x02399F, 50 }, { 1, 0x02399F, 100 }, { 1, 0x02399F, 500 },  // DLC03FarHarborS03
		{ 1, 0x023ACA, 100 }, { 1, 0x023ACA, 400 },  // DLC03FarHarborFF02
		{ 1, 0x023ACB, 100 }, { 1, 0x023ACB, 400 },  // DLC03FarHarborFF01
		{ 1, 0x02B4FF, 20 }, { 1, 0x02B4FF, 30 },  // DLC03CoA_FFNucleus03_PumpHandler
		{ 1, 0x02B500, 10 }, { 1, 0x02B500, 30 }, { 1, 0x02B500, 50 },  // DLC03CoA_FFNucleus03
		{ 1, 0x02BBDB, 10 },  // DLC03DialogueKasumiAcadia
		{ 1, 0x02C8B3, 10 }, { 1, 0x02C8B3, 200 }, { 1, 0x02C8B3, 300 }, { 1, 0x02C8B3, 310 }, { 1, 0x02C8B3, 320 }, { 1, 0x02C8B3, 500 },  // DLC03CoA_FFNucleus02
		{ 1, 0x0316F2, 500 }, { 1, 0x0316F2, 503 }, { 1, 0x0316F2, 600 }, { 1, 0x0316F2, 650 }, { 1, 0x0316F2, 710 }, { 1, 0x0316F2, 801 }, { 1, 0x0316F2, 802 },  // DLC03DialogueV118
		{ 1, 0x0316F2, 803 }, { 1, 0x0316F2, 804 }, { 1, 0x0316F2, 805 }, { 1, 0x0316F2, 806 }, { 1, 0x0316F2, 807 }, { 1, 0x0316F2, 810 }, { 1, 0x0316F2, 820 },
		{ 1, 0x0316F2, 830 }, { 1, 0x0316F2, 900 }, { 1, 0x0316F2, 950 }, { 1, 0x0316F2, 960 }, { 1, 0x0316F2, 970 }, { 1, 0x0316F2, 1350 }, { 1, 0x0316F2, 1370 },
		{ 1, 0x0316F2, 1400 }, { 1, 0x0316F2, 1500 }, { 1, 0x0316F2, 2000 },
		{ 1, 0x0323DE, 700 },  // DLC03CoA_Kickout
		{ 1, 0x032C24, 100 }, { 1, 0x032C24, 200 },  // DLC03AcadiaDefense
		{ 1, 0x03389A, 100 }, { 1, 0x03389A, 300 },  // DLC03_V118_Intro
		{ 1, 0x034DEA, 10 },  // DLC03MQ06_WindFarmBuildingQuest
		{ 1, 0x036762, 5 },  // DLC03_V118_PearlAvery
		{ 1, 0x036763, 10 }, { 1, 0x036763, 300 }, { 1, 0x036763, 880 },  // DLC03_V118_Quest
		{ 1, 0x043822, 0 }, { 1, 0x043822, 1 }, { 1, 0x043822, 5 }, { 1, 0x043822, 41 }, { 1, 0x043822, 61 }, { 1, 0x043822, 100 },  // DLC03MQ02Fight
		{ 1, 0x04B129, 0 },  // DLC03_V118_Quest2
		{ 1, 0x04B1F6, 400 }, { 1, 0x04B1F6, 500 },  // DLC03AcadiaM03
		{ 1, 0x04B95A, 200 },  // DLC03AcadiaM04
		{ 1, 0x04E779, 1 },  // DLC03FarHarborM03
		{ 1, 0x04E77A, 150 }, { 1, 0x04E77A, 160 }, { 1, 0x04E77A, 590 }, { 1, 0x04E77A, 595 }, { 1, 0x04E77A, 600 },  // DLC03FarHarborM02
		{ 1, 0x053D16, 200 },  // DLC03Acadia_BoSVertibird
		{ 2, 0x000801, 0 }, { 2, 0x000801, 2200 }, { 2, 0x000801, 3000 },  // DLC01MQ02
		{ 2, 0x000806, 2100 }, { 2, 0x000806, 3000 },  // DLC01MQ01
		{ 2, 0x0008BB, 0 }, { 2, 0x0008BB, 1 }, { 2, 0x0008BB, 3 }, { 2, 0x0008BB, 4 }, { 2, 0x0008BB, 5 }, { 2, 0x0008BB, 6 }, { 2, 0x0008BB, 7 },  // DLC01Lair
		{ 2, 0x0008BB, 8 }, { 2, 0x0008BB, 10 }, { 2, 0x0008BB, 101 }, { 2, 0x0008BB, 280 }, { 2, 0x0008BB, 400 }, { 2, 0x0008BB, 480 }, { 2, 0x0008BB, 980 },
		{ 2, 0x0008BB, 1050 }, { 2, 0x0008BB, 1060 }, { 2, 0x0008BB, 1100 }, { 2, 0x0008BB, 1350 }, { 2, 0x0008BB, 1400 }, { 2, 0x0008BB, 1498 }, { 2, 0x0008BB, 1499 },
		{ 2, 0x0008BB, 1500 }, { 2, 0x0008BB, 1501 }, { 2, 0x0008BB, 1502 }, { 2, 0x0008BB, 2000 },
		{ 2, 0x0010F5, 0 }, { 2, 0x0010F5, 680 }, { 2, 0x0010F5, 801 }, { 2, 0x0010F5, 810 }, { 2, 0x0010F5, 880 },  // DLC01MQ05
		{ 2, 0x0010F5, 885 }, { 2, 0x0010F5, 890 }, { 2, 0x0010F5, 1000 }, { 2, 0x0010F5, 1100 },
		{ 2, 0x002833, 0 }, { 2, 0x002833, 1 }, { 2, 0x002833, 2 }, { 2, 0x002833, 3 }, { 2, 0x002833, 50 }, { 2, 0x002833, 110 }, { 2, 0x002833, 160 },  // DLC01MQ04
		{ 2, 0x002833, 190 }, { 2, 0x002833, 255 },
		{ 2, 0x00FF87, 40 }, { 2, 0x00FF87, 50 }, { 2, 0x00FF87, 100 },  // DLC01MQ01Caravan
		{ 3, 0x000800, 520 }, { 3, 0x000800, 800 }, { 3, 0x000800, 1000 },  // DLC04MQ00
		{ 3, 0x000801, 0 }, { 3, 0x000801, 1 }, { 3, 0x000801, 2 }, { 3, 0x000801, 3 }, { 3, 0x000801, 700 }, { 3, 0x000801, 1000 },  // DLC04MQ01
		{ 3, 0x000802, 0 }, { 3, 0x000802, 1000 }, { 3, 0x000802, 1500 },  // DLC04MQ02
		{ 3, 0x000803, 655 },  // DLC04MQ03
		{ 3, 0x000804, 1 }, { 3, 0x000804, 2 }, { 3, 0x000804, 3 }, { 3, 0x000804, 4 }, { 3, 0x000804, 10 }, { 3, 0x000804, 50 }, { 3, 0x000804, 300 },  // DLC04MQ04
		{ 3, 0x000804, 305 }, { 3, 0x000804, 500 },
		{ 3, 0x000805, 120 }, { 3, 0x000805, 255 },  // DLC04MQ05
		{ 3, 0x000806, 40 }, { 3, 0x000806, 60 }, { 3, 0x000806, 70 }, { 3, 0x000806, 75 }, { 3, 0x000806, 100 },  // DLC04MS01
		{ 3, 0x000807, 100 }, { 3, 0x000807, 300 }, { 3, 0x000807, 500 },  // DLC04MS02
		{ 3, 0x000808, 11 },  // DLC04Grandchester
		{ 3, 0x00DB37, 15 }, { 3, 0x00DB37, 20 }, { 3, 0x00DB37, 105 },  // DLC04RaidWipeOut
		{ 3, 0x014352, 20 },  // DLC04RaidChaseOff
		{ 3, 0x016E18, 15 }, { 3, 0x016E18, 20 }, { 3, 0x016E18, 65 }, { 3, 0x016E18, 70 }, { 3, 0x016E18, 95 }, { 3, 0x016E18, 100 },  // DLC04RaidSubdue
		{ 3, 0x019088, 20 },  // DLC04RaidCoerce
		{ 3, 0x01AABF, 47 }, { 3, 0x01AABF, 200 },  // DLC04DialogueSettlement
		{ 3, 0x01E34A, 210 }, { 3, 0x01E34A, 212 }, { 3, 0x01E34A, 300 }, { 3, 0x01E34A, 1000 }, { 3, 0x01E34A, 1500 }, { 3, 0x01E34A, 1600 }, { 3, 0x01E34A, 2000 },  // DLC04GZMainQuest
		{ 3, 0x0260E2, 117 }, { 3, 0x0260E2, 175 }, { 3, 0x0260E2, 176 }, { 3, 0x0260E2, 200 }, { 3, 0x0260E2, 250 }, { 3, 0x0260E2, 260 }, { 3, 0x0260E2, 300 },  // DLC04SafariAdventureQuest
		{ 3, 0x0260E2, 1000 }, { 3, 0x0260E2, 1500 }, { 3, 0x0260E2, 1600 }, { 3, 0x0260E2, 2000 },
		{ 3, 0x035791, 20 },  // DLC04MS01BradbertonDies
		{ 3, 0x03684E, 1000 },  // DLC04_BottlingPlantMAIN
		{ 3, 0x03684F, 780 }, { 3, 0x03684F, 795 }, { 3, 0x03684F, 800 }, { 3, 0x03684F, 820 }, { 3, 0x03684F, 1000 },  // DLC04_KiddieKingdomMain
		{ 3, 0x0431AB, 800 }, { 3, 0x0431AB, 900 }, { 3, 0x0431AB, 1000 },  // DLC04DryRockGulch
	};

	inline bool SetsAnother(File a_file, std::uint32_t a_quest, std::uint16_t a_stage)
	{
		const auto key = std::tuple{ static_cast<std::uint8_t>(a_file), a_quest, a_stage };
		return std::ranges::binary_search(SETS_ANOTHER, key, {}, [](const Setter& a_setter) { return std::tuple{ a_setter.file, a_setter.quest, a_setter.stage }; });
	}

	// What a friend's game does for a companion quest's kEach stage (or one of the chooser's, DN019JoinCult's) in place of its script: the half of it that is the
	// world's and the journal's, not the owner's companion's. Read off the stage fragments by hand
	// (tools/questscan.ps1 -Companion lists them), in the order they run.
	enum class Act : std::uint8_t
	{
		kShow,           // value: the objective shown (SetObjectiveDisplayed)
		kComplete,       // value: the objective completed (SetObjectiveCompleted)
		kGlobal,         // form: a global the world reads, set to value
		kEnable,         // the reference (alias, or form) enabled
		kKill,           // the actor (alias, or form) killed, its base made not essential first; one disabled here is left (its body never came)
		kNewBody,        // the actor (alias) given its new body, as the script does it (NewBodyRemove, NewBodyReset once it took, then NewBodyAfter BODY_WAIT later): its
		                 // items into the actor in alias items, reset (its levelled base picks its body again from the globals) and moved
		                 // to the actor in alias value, then the outfit form, its affinity and its factions as they were before the reset
		kTake,           // the item the alias holds (its base) taken from the player: a quest item the quest's end takes
		kXp,             // form: a global whose value the player is given as XP (Game.RewardPlayerXP)
		kCompleteQuest,  // the quest completed (a stage with the quest's complete flag)
	};

	inline constexpr std::int16_t NO_ALIAS = -1;

	struct Each
	{
		std::uint8_t  file;
		std::uint32_t quest;
		std::uint16_t stage;
		Act           act;
		std::int16_t  alias = NO_ALIAS;  // the quest's alias the act is on, or NO_ALIAS
		std::uint32_t form = 0;          // a form ID in the quest's file
		std::int32_t  value = 0;
		std::int16_t  items = NO_ALIAS;  // kNewBody: the alias whose actor takes the companion's items
		bool          body = false;      // part of the companion's new body: done only where it changes here (BodyOf)
	};

	// Curie's new body (COMCurieQuest 300) is the stage that changes the world in the same script that moves her affinity
	// over. Here, as the script does it: the memory lounger and its chair enabled; and where her body changes (BodyOf: a
	// world where she is out of her vault room, and not our player's companion now) the robot body she leaves
	// (FakeCurieRobot) enabled, the globals her levelled base reads (synth 100, robot 0), her items moved into the robot
	// body (RemoveAllItems, keeping their owner), her actor reset to pick the synth body and moved to Doctor Amari, and a
	// second later (the script's Utility.Wait(1)) her human outfit and her affinity and factions as they were (the reset
	// clears both; the script keeps the affinity). What the owner's script does to the aliases (Curie becomes the robot
	// body, NewCurieBody the new one), the laser gun and the affinity it carries over from the robot stay the owner's. Glory's
	// walk to the lab is the owner's NPC's own (NpcSync); the lab's door, unlocked and opened by the script, is shared as a
	// script door is. MacCready's 255 takes the cure (a quest item 165 gave in both games) and completes the quest, but
	// doesn't stop it: in a friend's game that never hired him, the hire's greeting (its 30 not done, his quest running) is
	// what lets the friend hire him in their own save later. MQ202NickPostSurgery's 90 has no acts: its own 100, which
	// allows Nick again, sets his affinity conditions, completes the objective and stops the quest, is a plain stage that
	// follows it in every game. Cait's 255 completes her quest (the complete flag) as MacCready's does his; her chair's
	// marker and her chem conditions are the owner's.
	// Sorted by file, quest and stage; a stage's acts in the order they are done.
	inline constexpr Each EACH[] = {
		{ 0, 0x027411, 120, Act::kComplete, NO_ALIAS, 0, 40 },  // COMMacCreadyQuest
		{ 0, 0x027411, 120, Act::kShow, NO_ALIAS, 0, 50 },
		{ 0, 0x027411, 255, Act::kComplete, NO_ALIAS, 0, 130 },
		{ 0, 0x027411, 255, Act::kTake, 8 },  // COMMacBCure
		{ 0, 0x027411, 255, Act::kCompleteQuest },
		// The cult (DN019JoinCult, SAFE's): the leader's office scene plays in the chooser's game alone, and what the
		// player gives him or pays Thomas is the chooser's; 500's objective is both players'.
		{ 0, 0x0C5093, 500, Act::kComplete, NO_ALIAS, 0, 10 },
		{ 0, 0x16454E, 200, Act::kComplete, NO_ALIAS, 0, 150 },  // COMCurieQuest
		{ 0, 0x16454E, 200, Act::kShow, NO_ALIAS, 0, 200 },
		{ 0, 0x16454E, 300, Act::kComplete, NO_ALIAS, 0, 200 },
		{ 0, 0x16454E, 300, Act::kShow, NO_ALIAS, 0, 300 },
		{ 0, 0x16454E, 300, Act::kEnable, NO_ALIAS, 0x17FC1C },                                 // MQ105PlayerMemoryLoungerInstantEnter
		{ 0, 0x16454E, 300, Act::kEnable, NO_ALIAS, 0x0D4C66 },                                 // MQ202PlayerChair
		{ 0, 0x16454E, 300, Act::kEnable, 7, 0, 0, NO_ALIAS, true },                            // FakeCurieRobot: the robot body she leaves
		{ 0, 0x16454E, 300, Act::kGlobal, NO_ALIAS, 0x10BD4C, 100, NO_ALIAS, true },            // COMCurieIsSynth
		{ 0, 0x16454E, 300, Act::kGlobal, NO_ALIAS, 0x1846CD, 0, NO_ALIAS, true },              // COMCurieIsRobot
		{ 0, 0x16454E, 300, Act::kNewBody, 0, 0x1E2F26, 1, 7, true },                           // Curie: items to FakeCurieRobot, to DoctorAmari, CurieHumanOutfit
		{ 0, 0x16454E, 400, Act::kComplete, NO_ALIAS, 0, 300 },
		{ 0, 0x16454E, 400, Act::kShow, NO_ALIAS, 0, 400 },
		{ 0, 0x16454E, 500, Act::kComplete, NO_ALIAS, 0, 400 },
		{ 0, 0x16454E, 500, Act::kShow, NO_ALIAS, 0, 500 },
		{ 0, 0x16454E, 500, Act::kKill, 7, 0, 0, NO_ALIAS, true },                              // FakeCurieRobot
		{ 0, 0x16454E, 600, Act::kComplete, NO_ALIAS, 0, 500 },
		{ 0, 0x16454E, 600, Act::kXp, NO_ALIAS, 0x0AEF8B },                                     // XPMiscQuestFinal
		{ 0, 0x16454E, 600, Act::kCompleteQuest },
		{ 0, 0x1666C5, 255, Act::kComplete, NO_ALIAS, 0, 50 },  // COMCaitQuest
		{ 0, 0x1666C5, 255, Act::kCompleteQuest },
		// Automatron's Rogue Robot scenes and travellers (RadiantRules::TRIGGERED): their 20 shows the job and marks the
		// player on one (DLC01PlayerOnRadiant, which keeps Ada's next job from being handed out and its 500 clears); the
		// affinity event it also sends is the owner's companion's. The assaults' 20 and every 200 are plain stages.
		{ 2, 0x003E8F, 20, Act::kShow, NO_ALIAS, 0, 100 },  // DLC01MQPostQuestRadiantScene01
		{ 2, 0x003E8F, 20, Act::kGlobal, NO_ALIAS, 0x002E14, 1 },  // DLC01PlayerOnRadiant
		{ 2, 0x003E90, 20, Act::kShow, NO_ALIAS, 0, 100 },  // DLC01MQPostQuestRadiantTravel01
		{ 2, 0x003E90, 20, Act::kGlobal, NO_ALIAS, 0x002E14, 1 },
		{ 2, 0x008508, 20, Act::kShow, NO_ALIAS, 0, 100 },  // DLC01MQPostQuestRadiantTravel02
		{ 2, 0x008508, 20, Act::kGlobal, NO_ALIAS, 0x002E14, 1 },
		{ 2, 0x00D5FC, 20, Act::kShow, NO_ALIAS, 0, 100 },  // DLC01MQPostQuestRadiantScene02
		{ 2, 0x00D5FC, 20, Act::kGlobal, NO_ALIAS, 0x002E14, 1 },
	};

	// Which game drives a companion's quest: the one whose own scripts took it on, which runs every stage of it with its
	// script, the owner's stages too (a rejoin's catch-up re-sends them all, and an owner who reloaded an older save must
	// get them with their scripts: Curie's 600 is what lets her be a companion again after her 200 disallowed it). Every
	// other game mirrors the owner's stages (kEach: marked done, EACH's acts alone). A game drives the quest when its save
	// carries the driver's mark (Marked), or when it ran one of the quest's owner's stages with its script since the last
	// load (DriveFacts::driven: that stage's script may not have left its mark yet). The mark is what only the owner's own
	// scripts leave and none of the quest's later stages clears: a stage only the driving game's own script sets (a hire a
	// friend's game never pays); or the companion in the faction the owner's stage put them in, from that stage on; or the
	// companion in an alias that starts empty and that only the owner's stage's script fills (Curie's 300 resets her actor,
	// which may take her out of the faction, and forces her into NewCurieBody). Without the mark, a game that mirrored one
	// of the quest's owner's stages goes on mirroring it, and one that hasn't drives it if the companion is our player's
	// companion now (CompanionBook: the first to recruit them).
	struct Driver
	{
		std::uint8_t                 file;
		std::uint32_t                quest;
		std::uint32_t                companion;  // the companion's reference, in the quest's file
		std::array<std::uint16_t, 3> ran{};      // stages only the driving game sets (a hire: kPays, never a friend's); any done here is the mark (0: none)
		std::uint32_t                faction = 0;  // or the companion in this faction (0: none) ...
		std::uint16_t                from = 0;     // ... with this stage done (whose script put them in it) ...
		std::uint16_t                until = 0;    // ... and, for HeldByQuest, this one not (whose script takes them out): meanwhile they are this game's player's
		std::uint16_t                moved = 0;    // or this stage done (0: none) ...
		std::int16_t                 alias = NO_ALIAS;  // ... and the companion in this alias of the quest, which only that stage's script fills
		std::uint32_t                metQuest = 0;  // the stage that frees the companion in a world (0: always free): without it, or their ever being
		std::uint16_t                metStage = 0;  // this player's companion, their new body is left as it is (BodyOf)
	};

	inline constexpr std::uint32_t HAS_BEEN_COMPANION_FACTION = 0x0A1B85;  // Fallout4.esm: a companion who ever followed this player
	inline constexpr std::uint32_t CA_AFFINITY = 0x0A1B80;                 // Fallout4.esm: the companions' affinity actor value

	inline constexpr Driver DRIVERS[] = {
		{ 0, 0x027411, 0x02A8A7, { 30, 40, 50 } },  // COMMacCreadyQuest, CompMacCreadyRef: the hire (250, 200 or 100 caps)
		// COMCurieQuest, CurieRef: DisallowedCompanionFaction from 200 (DisallowCompanion) to 600 (RemoveFromFaction); from 300
		// in NewCurieBody (alias 3, filled by no condition: 300's ForceRefTo alone, after her Reset); MS19 750 opens her room in
		// Vault 81 and takes her out of CaptiveFaction.
		{ 0, 0x16454E, 0x102249, {}, 0x075D56, 200, 600, 300, 3, 0x022A0A, 750 },
		// COMCaitQuest, CaitRef: DisallowedCompanionFaction from 60 (DisallowCompanion, for the chair) to 255 (AllowCompanion).
		{ 0, 0x1666C5, 0x079305, {}, 0x075D56, 60, 255 },
		// Nick's quest after the Memory Den, NickValentineREF: no mark of its own (MQ202 12 put him in the faction, not a stage of
		// its own); ours, driven or mirrored decides. MS07c's own kEach stages are its quickstarts: no driver, mirrored everywhere.
		{ 0, 0x0FAC86, 0x002F25 },  // MQ202NickPostSurgery
	};

	inline const Driver* DriverOf(File a_file, std::uint32_t a_quest)
	{
		const auto it = std::ranges::find_if(DRIVERS, [&](const Driver& a_driver) { return a_driver.file == static_cast<std::uint8_t>(a_file) && a_driver.quest == a_quest; });
		return it != std::end(DRIVERS) ? &*it : nullptr;
	}

	// What the save shows of the companion for the mark, read in the game.
	struct MarkFacts
	{
		bool inFaction = false;  // the companion is in the driver's faction
		bool inAlias = false;    // the driver's alias holds the companion
	};

	// Whether this save carries the driver's mark. a_done(stage): the stage is done here.
	template <class Done>
	bool Marked(const Driver& a_driver, Done&& a_done, const MarkFacts& a_facts)
	{
		for (const auto stage : a_driver.ran) {
			if (stage && a_done(stage)) {
				return true;
			}
		}
		if (a_driver.faction && a_facts.inFaction && a_done(a_driver.from)) {
			return true;
		}
		return a_driver.moved && a_driver.alias != NO_ALIAS && a_facts.inAlias && a_done(a_driver.moved);
	}

	// Whether the companion is kept this game's player's by their quest now (the driving game, between from and until: Curie
	// at the lab, dismissed and disallowed by her 200 until her 600), so no friend recruits her meanwhile (the book).
	template <class Done>
	bool HeldByQuest(const Driver& a_driver, Done&& a_done, const MarkFacts& a_facts)
	{
		return a_driver.faction && a_driver.until && a_done(a_driver.from) && !a_done(a_driver.until) && Marked(a_driver, a_done, a_facts);
	}

	// Whether one of the quest's owner's stages (kEach) is done here: with no mark and none driven here, this game has
	// mirrored the quest so far.
	template <class Done>
	bool MirroredSoFar(File a_file, std::uint32_t a_quest, Done&& a_done)
	{
		return std::ranges::any_of(RULES, [&](const Rule& a_rule) {
			return a_rule.file == static_cast<std::uint8_t>(a_file) && a_rule.quest == a_quest && (a_rule.flags & kEach) && a_done(a_rule.stage);
		});
	}

	enum class Drive : std::uint8_t
	{
		kScripts,  // the driving game: the stage is set with its script, kEach or not
		kMirror,   // a friend's: a kEach stage is marked done and only its EACH acts are done
	};

	struct DriveFacts
	{
		bool marked = false;    // the save carries the driver's mark (Marked)
		bool driven = false;    // one of the quest's kEach stages ran with its script here since the last load (set from a friend's here, or this game's own)
		bool mirrored = false;  // a kEach stage of the quest is done here (MirroredSoFar)
		bool ours = false;      // the companion is our player's companion now (our Followers alias holds them, and the server's book doesn't say another's)
	};

	inline Drive DriveOf(const DriveFacts& a_facts)
	{
		if (a_facts.marked || a_facts.driven) {
			return Drive::kScripts;  // its own scripts took it: never a stage done here without its script
		}
		if (a_facts.mirrored) {
			return Drive::kMirror;  // what the owner's stages did is not here for a script to carry on from
		}
		return a_facts.ours ? Drive::kScripts : Drive::kMirror;
	}

	// The alias moves an owner's stage's script makes, which a mirror leaves out on purpose (the alias filled is the
	// driver's mark). A game that mirrored that stage and then carries the quest on by its own play (the owner gone, the
	// friend talks to Amari: Curie's 400, 500 and 600 are set by her dialogue) drives it from there, and its later
	// stages' scripts act on those aliases: Curie's 500 gives the actor in NewCurieBody the keyword that lets the player
	// heal her with a stimpak, her 600 takes that actor out of the faction that disallows her as a companion, and both
	// found the alias empty. So that game makes the moves itself as it starts to drive the quest (Adopts, AdoptMoves):
	// from then on its save carries the driver's mark, which is then true. Curie's 300: Alias_Curie takes the robot body
	// she left (what FakeCurieRobot holds), NewCurieBody and CurieSynthName take her.
	struct AliasMove
	{
		std::uint8_t  file;
		std::uint32_t quest;
		std::uint16_t after;  // the stage whose script makes the move
		std::uint16_t until;  // a later stage whose script ends what the move was for (0: none): done, the move is left out
		std::int16_t  alias;  // the alias that takes the reference
		std::int16_t  from;   // the alias whose reference it takes, or NO_ALIAS: the driver's companion
	};

	inline constexpr AliasMove ALIAS_MOVES[] = {
		{ 0, 0x16454E, 300, 500, 0, 7 },         // COMCurieQuest: Curie <- FakeCurieRobot's (500 kills that body: a dead one isn't forced in here)
		{ 0, 0x16454E, 300, 0, 3, NO_ALIAS },    // NewCurieBody <- CurieRef
		{ 0, 0x16454E, 300, 500, 6, NO_ALIAS },  // CurieSynthName <- CurieRef (500 clears it)
	};

	// How a save shows that a mirror gave the companion her new body (the body acts of EACH, made only where BodyOf says
	// she changes): the global they set. Without it her aliases stay as they are: a robot Curie is not moved into the
	// synth's alias.
	struct NewBodyMark
	{
		std::uint8_t  file;
		std::uint32_t quest;
		std::uint32_t global;
		std::int32_t  value;
	};

	inline constexpr NewBodyMark NEW_BODY_MARKS[] = {
		{ 0, 0x16454E, 0x10BD4C, 100 },  // COMCurieIsSynth, as EACH's 300 sets it
	};

	inline const NewBodyMark* NewBodyMarkOf(File a_file, std::uint32_t a_quest)
	{
		const auto it = std::ranges::find_if(NEW_BODY_MARKS, [&](const NewBodyMark& a_row) { return a_row.file == static_cast<std::uint8_t>(a_file) && a_row.quest == a_quest; });
		return it != std::end(NEW_BODY_MARKS) ? &*it : nullptr;
	}

	// A keyword a stage's script gives the actor in an alias that only a move fills: given with the moves when that
	// stage is already done here (its script found the alias empty, or the stage was mirrored).
	struct AliasKeyword
	{
		std::uint8_t  file;
		std::uint32_t quest;
		std::uint16_t stage;
		std::int16_t  alias;
		std::uint32_t keyword;
	};

	inline constexpr AliasKeyword ALIAS_KEYWORDS[] = {
		{ 0, 0x16454E, 500, 3, 0x0AD52A },  // COMCurieQuest 500: NewCurieBody's actor gets PlayerCanStimpak
	};

	// The moves to make as this game starts to drive the quest: those whose stage was done here before this poll (not
	// one of this poll's own, a_fresh: its script ran here and makes them itself) and whose `until` stage isn't done.
	template <class Done, class Fresh>
	std::vector<AliasMove> AdoptMoves(File a_file, std::uint32_t a_quest, Done&& a_done, Fresh&& a_fresh)
	{
		std::vector<AliasMove> moves;
		for (const auto& row : ALIAS_MOVES) {
			if (row.file == static_cast<std::uint8_t>(a_file) && row.quest == a_quest && a_done(row.after) && !a_fresh(row.after) && !(row.until && a_done(row.until))) {
				moves.push_back(row);
			}
		}
		return moves;
	}

	// The keywords to give with them: those whose stage is done (one of this poll's own too: its script found no actor).
	template <class Done>
	std::vector<AliasKeyword> AdoptKeywords(File a_file, std::uint32_t a_quest, Done&& a_done)
	{
		std::vector<AliasKeyword> keywords;
		for (const auto& row : ALIAS_KEYWORDS) {
			if (row.file == static_cast<std::uint8_t>(a_file) && row.quest == a_quest && a_done(row.stage)) {
				keywords.push_back(row);
			}
		}
		return keywords;
	}

	struct AdoptFacts
	{
		bool marked = false;  // the save carries the driver's mark (Marked): the owner's own scripts made the moves
		bool body = false;    // the mirror gave her the new body here (NewBodyMark)
		bool others = false;  // another player owns the companion, or holds her after leaving (the session's book)
	};

	// Whether a game whose own play just ran one of the quest's owner's stages makes the moves: only one that mirrored
	// the quest so far and gave her the new body, and only with no other player owning her (theirs is the quest then,
	// and a hold of ours would be refused). A game that drove the quest before this poll is never asked: an adoption
	// is queued only the first time since the load that this game's own play runs one of the owner's stages
	// (QuestSync's drivenHere), and a game whose own scripts ran 300 carries the mark.
	constexpr bool Adopts(const AdoptFacts& a_facts)
	{
		return !a_facts.marked && a_facts.body && !a_facts.others;
	}

	// A game-time timer an owner's stage's script starts, whose end sets the quest's next stage: Curie's 200 starts
	// NewCurieArrivalTimer, 24 game hours, and its end sets 300. A mirror marks 200 done without its script, so no timer
	// runs there: with the owner gone for good, a friend's quest stayed at 200. So a mirror counts the game time itself,
	// from the first poll since the load that sees the quest mirrored at the timer's stage (kept in memory only: after a
	// load it counts again), and when it is up with no other player owning the companion it sets the stage as a mirror
	// does (its EACH acts, her new body) and reports it to the session as this game's own stage. An owner's game back
	// later takes it from the session and runs it with its script (it drives); its own timer then finds the stage done.
	struct MirrorTimer
	{
		std::uint8_t  file;
		std::uint32_t quest;
		std::uint16_t after;  // the stage whose script starts the timer
		std::uint16_t sets;   // the stage the timer's end sets
		float         days;   // the timer's length, in game days
	};

	inline constexpr MirrorTimer MIRROR_TIMERS[] = {
		{ 0, 0x16454E, 200, 300, 1.0f },  // COMCurieQuest: NewCurieArrivalTimer, 24 game hours
	};

	struct MirrorTimerFacts
	{
		bool mirror = false;   // this game mirrors the quest: one of its owner's stages done here, no driver's mark, none driven here
		bool running = false;  // the quest runs
		bool after = false;    // the timer's stage is done here
		bool sets = false;     // the stage it sets is done here
		bool others = false;   // another player owns the companion, or holds her after leaving (the session's book): theirs is the timer
		bool follows = false;  // she follows this game's player: a mirror leaves her body as it is then (BodyOf)
		bool busy = false;     // a new body of hers is under way here, or the game is paused, in a dialogue or in a fight
	};

	// Whether the mirror's timer counts here.
	constexpr bool MirrorCounts(const MirrorTimerFacts& a_facts)
	{
		return a_facts.mirror && a_facts.running && a_facts.after && !a_facts.sets;
	}

	// Why a timer that has run its length (a_days of game time counted) doesn't set its stage yet, for the log; none
	// when it does, or when it only waits for a quiet moment.
	enum class MirrorHold : std::uint8_t
	{
		kNone,
		kOthers,   // the companion is another player's: their game's timer sets the stage
		kFollows,  // she follows this game's player: set now, the stage would leave her in her old body for good
	};

	constexpr MirrorHold MirrorHolds(const MirrorTimer& a_row, const MirrorTimerFacts& a_facts, float a_days)
	{
		if (!MirrorCounts(a_facts) || a_days < a_row.days) {
			return MirrorHold::kNone;
		}
		return a_facts.others ? MirrorHold::kOthers : a_facts.follows ? MirrorHold::kFollows : MirrorHold::kNone;
	}

	// Whether the mirror sets the timer's stage now.
	constexpr bool MirrorDue(const MirrorTimer& a_row, const MirrorTimerFacts& a_facts, float a_days)
	{
		return MirrorCounts(a_facts) && a_days >= a_row.days && !a_facts.others && !a_facts.follows && !a_facts.busy;
	}

	// Whether a mirroring game changes the companion's body (the acts marked body). Not in a world where the companion
	// was never freed (Curie still in her Vault 81 room: a friend who never did its secret), nor while she follows our
	// player (a friend who recruited her once the owner's hold lapsed: the body she has is the one they recruited).
	enum class Body : std::uint8_t
	{
		kChange,
		kUnmet,
		kFollows,
		kNoActor,
	};

	struct BodyFacts
	{
		bool actor = false;    // the companion's reference is in this game
		bool met = false;      // the driver's metQuest stage is done here, or the companion ever followed this player
		bool follows = false;  // our Followers alias holds them
	};

	inline Body BodyOf(const BodyFacts& a_facts)
	{
		if (!a_facts.actor) {
			return Body::kNoActor;
		}
		if (!a_facts.met) {
			return Body::kUnmet;
		}
		return a_facts.follows ? Body::kFollows : Body::kChange;
	}

	// How long after the reset her outfit, affinity and factions are set (the script's Utility.Wait(1) before SetOutfit).
	inline constexpr auto BODY_WAIT = std::chrono::seconds(1);

	// A faction the reset clears: the game's change to the actor's factions (rank < 0: taken out of one its base has).
	struct FactionRank
	{
		std::uint32_t faction = 0;
		std::int8_t   rank = 0;

		bool operator==(const FactionRank&) const = default;
	};

	// The new body's first half, in two console calls a poll or more apart: her items into the body she leaves
	// (NewBodyRemove, keeping their owner), then, once the removal has taken, the reset (NewBodyReset), moved to the
	// destination (in place without one). Not in one batch: the console's removal lands a moment after the call (power
	// armor loans saw it within 0.3 s), so the reset ran first and the removal then moved the new body's default kit into
	// the robot. Nothing without the body to take the items: a reset gives her her base's inventory back, so what she
	// carried would be lost.
	inline std::string NewBodyRemove(std::uint32_t a_ref, std::uint32_t a_items)
	{
		return a_ref && a_items ? std::format("{:08X}.removeallitems {:08X} 1", a_ref, a_items) : std::string{};
	}

	inline std::string NewBodyReset(std::uint32_t a_ref, std::uint32_t a_destination)
	{
		if (!a_ref) {
			return {};
		}
		return a_destination ? std::format("{:08X}.recycleactor {:08X}", a_ref, a_destination) : std::format("{:08X}.recycleactor", a_ref);
	}

	// The play one poll adds to a wait that counts play, not the wall clock: nothing while the game is paused (a menu:
	// no console command lands then), and at most a_most for one poll (a loading screen, during which nothing is polled,
	// or a hitch, is not play: the first poll after it adds a poll's worth, not the screen's length).
	inline std::chrono::steady_clock::duration PlayedIn(std::chrono::steady_clock::duration a_gap, bool a_paused, std::chrono::steady_clock::duration a_most)
	{
		const auto none = std::chrono::steady_clock::duration::zero();
		return a_paused || a_gap <= none ? none : std::min(a_gap, a_most);
	}

	// When the reset follows the removal: once her inventory reads empty (the removal has taken); or once it holds fewer
	// stacks than as the removal was sent and as many as at the poll before (the removal has taken and left what it
	// doesn't move: an item the engine keeps on her would otherwise make every reset wait out the cap); or RESET_WAIT of
	// play after the removal at the latest (an item the engine puts back would otherwise hold her old body for good). The
	// cap counts play (PlayedIn), not the wall clock: a loading screen or an open menu right after the removal spent a
	// wall-clock cap while the removal was still queued, and the reset then ran first and her items were lost. Never in
	// the removal's own poll.
	inline constexpr auto RESET_WAIT = std::chrono::seconds(2);

	struct ResetFacts
	{
		std::uint32_t                       stacks = 0;     // the stacks of items she holds now
		std::uint32_t                       atRemoval = 0;  // ... as the removal was sent
		std::uint32_t                       last = 0;       // ... at the poll before this one (atRemoval's at the first)
		std::chrono::steady_clock::duration played{};       // play since the removal (PlayedIn)
	};

	inline bool ResetDue(const ResetFacts& a_facts)
	{
		if (a_facts.played <= std::chrono::steady_clock::duration::zero()) {
			return false;
		}
		const bool settled = a_facts.stacks < a_facts.atRemoval && a_facts.stacks == a_facts.last;
		return a_facts.stacks == 0 || settled || a_facts.played >= RESET_WAIT;
	}

	// The second half, BODY_WAIT later: the outfit, the affinity as it was (none if it couldn't be read) and the factions as
	// they were, each put back as the game had changed it.
	inline std::vector<std::string> NewBodyAfter(std::uint32_t a_ref, std::uint32_t a_outfit, std::optional<float> a_affinity, const std::vector<FactionRank>& a_factions)
	{
		std::vector<std::string> out;
		if (!a_ref) {
			return out;
		}
		if (a_outfit) {
			out.push_back(std::format("{:08X}.setoutfit {:08X}", a_ref, a_outfit));
		}
		if (a_affinity) {
			out.push_back(std::format("{:08X}.setav CA_Affinity {}", a_ref, *a_affinity));
		}
		for (const auto& faction : a_factions) {
			out.push_back(faction.rank >= 0 ? std::format("{:08X}.addtofaction {:08X} {}", a_ref, faction.faction, faction.rank) :
			                                  std::format("{:08X}.removefromfaction {:08X}", a_ref, faction.faction));
		}
		return out;
	}

	// A companion quest's kEach stage whose quest isn't running here is sent startquest each poll, and given up on (its stages
	// left out here, logged) once it has been tried EACH_START_TRIES times over EACH_START_FOR: a quest that can't start in
	// this game (its aliases can't be filled) is not sent startquest for good.
	inline constexpr int  EACH_START_TRIES = 10;
	inline constexpr auto EACH_START_FOR = std::chrono::seconds(30);

	inline bool GiveUpStart(int a_tries, std::chrono::steady_clock::duration a_since)
	{
		return a_tries >= EACH_START_TRIES && a_since >= EACH_START_FOR;
	}

	// A kEach stage's acts (none for a quickstart's: it is only marked done).
	inline std::span<const Each> EachOf(File a_file, std::uint32_t a_quest, std::uint16_t a_stage)
	{
		const auto key = std::tuple{ static_cast<std::uint8_t>(a_file), a_quest, a_stage };
		const auto proj = [](const Each& a_each) { return std::tuple{ a_each.file, a_each.quest, a_each.stage }; };
		const auto [first, last] = std::ranges::equal_range(EACH, key, {}, proj);
		return { first, last };
	}

	// Whether a stage is kEach (its own row, not its quest's start-up stage's).
	inline bool IsEach(File a_file, std::uint32_t a_quest, std::uint16_t a_stage)
	{
		const auto rule = Find(a_file, a_quest, a_stage);
		return rule && (rule->flags & kEach);
	}

	// The quest's kEach stages, ascending (RULES is sorted: one range looked up, not the whole table walked).
	inline std::vector<std::uint16_t> EachStages(File a_file, std::uint32_t a_quest)
	{
		const auto key = std::tuple{ static_cast<std::uint8_t>(a_file), a_quest };
		const auto proj = [](const Rule& a_rule) { return std::tuple{ a_rule.file, a_rule.quest }; };
		const auto [first, last] = std::ranges::equal_range(RULES, key, {}, proj);
		std::vector<std::uint16_t> out;
		for (auto it = first; it != last; ++it) {
			if (it->flags & kEach) {
				out.push_back(it->stage);
			}
		}
		return out;
	}

	// The objective a stage's EACH acts show (kShow), if any.
	inline std::optional<std::uint16_t> ShownBy(File a_file, std::uint32_t a_quest, std::uint16_t a_stage)
	{
		for (const auto& each : EachOf(a_file, a_quest, a_stage)) {
			if (each.act == Act::kShow) {
				return static_cast<std::uint16_t>(each.value);
			}
		}
		return std::nullopt;
	}

	// The console lines an act is done by, given the ids it reads resolved in this game: the quest, the reference (its
	// alias's, or form's), the form (kKill's actor base, kTake's item base), and the XP (kXp: the global's value). None for
	// one done another way (kGlobal: the global's value written; kNewBody: NewBodyRemove, NewBodyReset and NewBodyAfter) or that can't be
	// done (no reference).
	inline std::vector<std::string> Commands(const Each& a_each, std::uint32_t a_quest, std::uint32_t a_ref, std::uint32_t a_form, float a_xp = 0.0f)
	{
		switch (a_each.act) {
		case Act::kShow:
			return { std::format("setobjectivedisplayed {:08X} {} 1", a_quest, a_each.value) };
		case Act::kComplete:
			return { std::format("setobjectivecompleted {:08X} {} 1", a_quest, a_each.value) };
		case Act::kEnable:
			return a_ref ? std::vector<std::string>{ std::format("{:08X}.enable", a_ref) } : std::vector<std::string>{};
		case Act::kKill:
			if (!a_ref) {
				return {};
			}
			if (a_form) {
				return { std::format("setessential {:08X} 0", a_form), std::format("{:08X}.kill", a_ref) };
			}
			return { std::format("{:08X}.kill", a_ref) };
		case Act::kTake:
			return a_form ? std::vector<std::string>{ std::format("player.removeitem {:08X} 1", a_form) } : std::vector<std::string>{};
		case Act::kXp:
			return a_xp >= 1.0f ? std::vector<std::string>{ std::format("player.modav experience {}", static_cast<int>(a_xp)) } : std::vector<std::string>{};
		case Act::kCompleteQuest:
			return { std::format("completequest {:08X}", a_quest) };
		default:
			return {};
		}
	}

	// Stages of the shared quests that turn a faction on the player, with that faction: a kick-out, an ending, a story stage that
	// sets a place's people on the player as its fight begins. A friend's such stage (StageRules::kHostile, which QuestSync adds to
	// its rule from this table) is set live beside the friend who did it, as any stage, and otherwise waits, its quest with it, while
	// any of that faction is near this player (alive, not disabled, not the player's own companion, loaded and within HostileHold::RANGE;
	// a fight with anyone else is the capped combat hold's), and is set once
	// none is: the chooser's choice is both players', near or far, live or caught up, and it is never skipped (the maintainer's
	// rule, 2026-11-11, in place of "set only beside the friend, else offered, then skipped": a far friend's kick-out or ending
	// split the saves for good, while the story's own 300-odd hostile stages, with no row, reached them at once; most of those
	// are a quest's fight being set up, harmless far from it, and the hold costs them nothing there). Generated with
	// tools/questscan.ps1 -Hostile (HostileScan in tools/questscan.cs) from the quest fragment scripts of Fallout4.esm, DLCCoast.esm,
	// DLCRobot.esm and DLCNukaWorld.esm: every stage of every quest a friend's stage is set on (shared by its type, a finale, a
	// dialogue quest, SAFE's and SILENT's, and the jobs shared by their run, RadiantRules::Share::kShared; not PER_GAME) whose fragment, a script function it calls or a stage it sets or
	// starts calls SetPlayerEnemy, SetEnemy on the player's faction with neither side made neutral, or AddToFaction into a PlayerEnemy
	// faction (then the faction is that one: a member of it near is an enemy already); the faction the script names, resolved in
	// the VMAD of the quest whose script makes the call, and for MQ00's kick-out helper (a number into its Factions array) and the
	// Galactic Zone's start-up (every one of its enemy factions) by hand in the scan (its BY_HAND), as Power Play's 8, whose
	// script picks the snubbed gang as it runs (a row for each of the three gangs; the hold waits for the one the value the
	// stage carries names, HOSTILE_WHEN and HostileWith below, and for any of the three only when no value came).
	// A stage's first row is the first way found (DN049's x49 each turn one shop's robots); then a row for every other
	// faction the stage turns for sure, as deep as the scan walks ("[as well]", with the function that makes the call): a
	// kick-out that turns several (Nuka-World's turns the three gangs and the market's guards; the Combat Zone's 250 its
	// two factions) is held while any of them is near, not only the first. For sure: every run of the stage makes the
	// call (no branch on the way can go round it), or every run of a function that makes the first row's call makes it
	// as well ("[with the first]": the Combat Zone's 200, 240 and 243 reach 250 only on a condition, and its fragment
	// turns both factions; Vault 118's 801 to 807 its residents and its security), when the row has the first one's
	// standing; any other faction the script turns only on a condition gets no row here (the scan lists those to be
	// read by hand), for a row is a hold and, for a stage that moves the player, a call QuestSync makes itself. A first row whose way passes a script function that goes on only on a condition of the game it runs
	// in (the scan's CONDITIONAL: MinutemenCentralScript.CheckForMQAdvance, which the Minutemen's and the endings' stages
	// reach the Institute's kick-out through, and which goes on only for a player the Institute has thrown out already),
	// with no call of the stage that turns that faction for sure, is marked conditional ("[only if ... goes on]", 122 rows, most of them the settlement jobs',
	// the stages of DISMISSES' conditional rows): it is kept so the table says what the stage can reach, and it is no hold,
	// no line and no call (HostileRows leaves it out), for where its script does turn the faction, the faction was the
	// player's enemy before. An AddToFaction is only ever a stage's first row. StartCombat on the player is a passing fight, not a
	// faction's standing: no row here, but one in HOSTILE_ACTORS below, for the actor. The faction's file is its own (File), not the quest's: Far
	// Harbor's S02 210 adds Malcolm to Fallout4.esm's PlayerEnemyFaction. The call (HostileCall) is what QuestSync makes itself, through Papyrus, for
	// a stage that also moves the player (a kMoves row, no kBridge) when the player didn't go with the friend: the stage is
	// not set, the hostility is (Verdict::kHostileOnly), unless the stage stands for a faction's kick-out, which is run here
	// itself (KICKOUTS). Sorted by file, quest and stage.
	enum HostileCall : std::uint8_t
	{
		kSetEnemy,        // Faction.SetEnemy(PlayerFaction), neither side neutral: enemies both ways (or PlayerFaction.SetEnemy(the faction): the same)
		kSetPlayerEnemy,  // Faction.SetPlayerEnemy(): the faction's player-enemy flag
		kAddToFaction,    // an actor the stage's alias holds put into a PlayerEnemy faction: not made without the stage (no kMoves row is one)
	};
	struct Hostile
	{
		std::uint8_t  file;         // File: the quest's
		std::uint32_t quest;        // form ID in its file
		std::uint16_t stage;
		std::uint8_t  factionFile;  // File: the faction's
		std::uint32_t faction;      // form ID in its file
		HostileCall   call;         // how the script turns it on the player
		bool          conditional = false;  // turned only on a condition of the game the stage runs in (the scan's CONDITIONAL): no hold, no line (HostileRows)
	};
	inline constexpr Hostile HOSTILE[] = {
		{ 0, 0x01E5E7, 20, 0, 0x05DE41, kSetPlayerEnemy },  // BoSDansePostGame: SetPlayerEnemy BrotherhoodofSteelFaction (by dansepostquestboshostilityscript.MakeBoSHostile)
		{ 0, 0x02074B, 200, 0, 0x117D52, kSetEnemy },  // CZ: SetEnemy CZ_Faction PlayerFaction (by 250)
		{ 0, 0x02074B, 200, 0, 0x247303, kSetEnemy },  // SetEnemy CZ_CombatantFaction PlayerFaction (in Fragments:Quests:QF_CZ_0002074B.Fragment_Stage_0250_Item_00) [with the first]
		{ 0, 0x02074B, 240, 0, 0x117D52, kSetEnemy },  // SetEnemy CZ_Faction PlayerFaction (by 250)
		{ 0, 0x02074B, 240, 0, 0x247303, kSetEnemy },  // SetEnemy CZ_CombatantFaction PlayerFaction (in Fragments:Quests:QF_CZ_0002074B.Fragment_Stage_0250_Item_00) [with the first]
		{ 0, 0x02074B, 243, 0, 0x117D52, kSetEnemy },  // SetEnemy CZ_Faction PlayerFaction (by 250)
		{ 0, 0x02074B, 243, 0, 0x247303, kSetEnemy },  // SetEnemy CZ_CombatantFaction PlayerFaction (in Fragments:Quests:QF_CZ_0002074B.Fragment_Stage_0250_Item_00) [with the first]
		{ 0, 0x02074B, 245, 0, 0x117D52, kSetEnemy },  // SetEnemy CZ_Faction PlayerFaction (by 250)
		{ 0, 0x02074B, 245, 0, 0x247303, kSetEnemy },  // SetEnemy CZ_CombatantFaction PlayerFaction (in Fragments:Quests:QF_CZ_0002074B.Fragment_Stage_0250_Item_00) [as well]
		{ 0, 0x02074B, 247, 0, 0x117D52, kSetEnemy },  // SetEnemy CZ_Faction PlayerFaction (by 250)
		{ 0, 0x02074B, 247, 0, 0x247303, kSetEnemy },  // SetEnemy CZ_CombatantFaction PlayerFaction (in Fragments:Quests:QF_CZ_0002074B.Fragment_Stage_0250_Item_00) [as well]
		{ 0, 0x02074B, 250, 0, 0x117D52, kSetEnemy },  // SetEnemy CZ_Faction PlayerFaction
		{ 0, 0x02074B, 250, 0, 0x247303, kSetEnemy },  // SetEnemy CZ_CombatantFaction PlayerFaction (in Fragments:Quests:QF_CZ_0002074B.Fragment_Stage_0250_Item_00) [as well]
		{ 0, 0x0229EC, 5, 0, 0x05E558, kSetEnemy },  // MQ207: SetEnemy PlayerFaction temp4 (by 200) [by hand]
		{ 0, 0x0229EC, 200, 0, 0x05E558, kSetEnemy },  // SetEnemy PlayerFaction temp4 (by mq00script.MQFactionKickoutPlayer) [by hand]
		{ 0, 0x0229EE, 2, 0, 0x05E558, kSetEnemy, true },  // MQ302: SetEnemy InstituteFaction PlayerFaction (by Min301 0) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x0229EE, 400, 0, 0x05E558, kSetEnemy },  // SetEnemy PlayerFaction temp4 (by mq00script.MQFactionKickoutPlayer) [by hand]
		{ 0, 0x0229EE, 1000, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by minutemencentralscript.CheckForMQAdvance) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x0229F6, 40, 0, 0x106CA3, kSetEnemy },  // MS01: SetEnemy MS01BulletFaction PlayerFaction
		{ 0, 0x0229FE, 232, 0, 0x14BF23, kSetPlayerEnemy },  // MS07c: SetPlayerEnemy EddieFaction (by 240)
		{ 0, 0x0229FE, 234, 0, 0x14BF23, kSetPlayerEnemy },  // SetPlayerEnemy EddieFaction
		{ 0, 0x0229FE, 240, 0, 0x14BF23, kSetPlayerEnemy },  // SetPlayerEnemy EddieFaction
		{ 0, 0x022A00, 1450, 0, 0x047EBD, kSetEnemy },  // MS09: SetEnemy PlayerFaction CrimeCabotHouse
		{ 0, 0x022A02, 390, 0, 0x08C9DA, kSetEnemy },  // MS11: SetEnemy pMS11ScavengersNPCFaction pPlayerFaction
		{ 0, 0x022A02, 728, 0, 0x08C9DA, kSetEnemy },  // SetEnemy pMS11ScavengersNPCFaction pPlayerFaction
		{ 0, 0x022A02, 800, 0, 0x08C9DA, kSetEnemy },  // SetEnemy pMS11ScavengersNPCFaction pPlayerFaction
		{ 0, 0x022A02, 1050, 0, 0x08C9DB, kSetEnemy },  // SetEnemy pMS11IronsidesRobotsFaction pPlayerFaction (by 1100)
		{ 0, 0x022A02, 1100, 0, 0x08C9DB, kSetEnemy },  // SetEnemy pMS11IronsidesRobotsFaction pPlayerFaction
		{ 0, 0x022A02, 1200, 0, 0x08C9DA, kSetEnemy },  // SetEnemy pMS11ScavengersNPCFaction pPlayerFaction
		{ 0, 0x022A02, 1275, 0, 0x08C9DA, kSetEnemy },  // SetEnemy pMS11ScavengersNPCFaction pPlayerFaction
		{ 0, 0x022A02, 8990, 0, 0x08C9DB, kSetEnemy },  // SetEnemy pMS11IronsidesRobotsFaction pPlayerFaction
		{ 0, 0x022A05, 60, 0, 0x0E356E, kSetEnemy },  // MS14: SetEnemy MS14BadGuyFaction PlayerFaction
		{ 0, 0x022A07, 210, 0, 0x106C2F, kAddToFaction },  // MS16: AddToFaction pPlayerEnemyFaction
		{ 0, 0x022A07, 220, 0, 0x106C2F, kAddToFaction },  // AddToFaction pPlayerEnemyFaction
		{ 0, 0x022A08, 90, 0, 0x074794, kSetEnemy },  // MS17: SetEnemy pCovenantHQSecurityFaction pPlayerFaction
		{ 0, 0x022A08, 315, 0, 0x074794, kSetEnemy },  // SetEnemy pCovenantHQSecurityFaction pPlayerFaction
		{ 0, 0x022A08, 331, 0, 0x074794, kSetEnemy },  // SetEnemy pCovenantHQSecurityFaction pPlayerFaction (by 315)
		{ 0, 0x022A08, 420, 0, 0x0786F1, kSetEnemy },  // SetEnemy pMS17HonestDanFaction pPlayerFaction
		{ 0, 0x022A08, 450, 0, 0x074794, kSetEnemy },  // SetEnemy pCovenantHQSecurityFaction pPlayerFaction (by 315)
		{ 0, 0x022A08, 465, 0, 0x062030, kSetEnemy },  // SetEnemy pCovenantFaction pPlayerFaction (by 470)
		{ 0, 0x022A08, 465, 0, 0x074794, kSetEnemy },  // SetEnemy pCovenantHQSecurityFaction pPlayerFaction (in Fragments:Quests:QF_MS17_00022A08.Fragment_Stage_0315_Item_00) [as well]
		{ 0, 0x022A08, 467, 0, 0x062030, kSetEnemy },  // SetEnemy pCovenantFaction pPlayerFaction (by 470)
		{ 0, 0x022A08, 470, 0, 0x062030, kSetEnemy },  // SetEnemy pCovenantFaction pPlayerFaction
		{ 0, 0x022A08, 470, 0, 0x074794, kSetEnemy },  // SetEnemy pCovenantHQSecurityFaction pPlayerFaction (in Fragments:Quests:QF_MS17_00022A08.Fragment_Stage_0315_Item_00) [as well]
		{ 0, 0x022A08, 490, 0, 0x0786F1, kSetEnemy },  // SetEnemy pMS17HonestDanFaction pPlayerFaction
		{ 0, 0x022A08, 760, 0, 0x02DFEF, kAddToFaction },  // AddToFaction pREPlayerEnemy
		{ 0, 0x02633E, 0, 0, 0x19EC30, kSetEnemy },  // DN079: SetEnemy DN079_CanneryTurretFaction PlayerFaction
		{ 0, 0x02633E, 520, 0, 0x03EFAE, kSetEnemy },  // SetEnemy DN079_CanneryFaction PlayerFaction
		{ 0, 0x026340, 5, 0, 0x05E558, kSetEnemy, true },  // DN121: SetEnemy InstituteFaction PlayerFaction (by 8) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x026340, 6, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by 8) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x026340, 8, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by minrecruitquestscript.FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x026340, 430, 0, 0x02AAB5, kSetEnemy },  // SetEnemy DN121_SaugusBossRoomFaction PlayerFaction (by 450)
		{ 0, 0x026340, 450, 0, 0x02AAB5, kSetEnemy },  // SetEnemy DN121_SaugusBossRoomFaction PlayerFaction
		{ 0, 0x026340, 457, 0, 0x02AAB6, kSetEnemy },  // SetEnemy DN121_JakeFaction PlayerFaction
		{ 0, 0x026340, 498, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by 900) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x026340, 700, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by 750) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x026340, 750, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by 900) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x026340, 900, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by minrecruitquestscript.FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x027556, 435, 0, 0x128CF7, kSetEnemy },  // MS04: SetEnemy pMS04KendraFaction pPlayerFaction
		{ 0, 0x027556, 470, 0, 0x128CEF, kSetEnemy },  // SetEnemy pMS04AJFaction pPlayerFaction
		{ 0, 0x027556, 510, 0, 0x128CEA, kSetEnemy },  // SetEnemy pMS04WayneDelancyFaction pPlayerFaction
		{ 0, 0x027556, 820, 0, 0x186971, kSetEnemy },  // SetEnemy pMS04SmilingKatesPosseFaction pPlayerFaction
		{ 0, 0x027556, 1307, 0, 0x02B746, kSetEnemy },  // SetEnemy pMS04SinjinPersonalFaction pPlayerFaction (by 1310)
		{ 0, 0x027556, 1307, 0, 0x1B4590, kSetEnemy },  // SetEnemy pMS04SinjinSoloFaction pPlayerFaction (in Fragments:Quests:QF_TestMS04_00027556.Fragment_Stage_1310_Item_00) [as well]
		{ 0, 0x027556, 1310, 0, 0x02B746, kSetEnemy },  // SetEnemy pMS04SinjinPersonalFaction pPlayerFaction
		{ 0, 0x027556, 1310, 0, 0x1B4590, kSetEnemy },  // SetEnemy pMS04SinjinSoloFaction pPlayerFaction (in Fragments:Quests:QF_TestMS04_00027556.Fragment_Stage_1310_Item_00) [as well]
		{ 0, 0x027556, 1320, 0, 0x02B746, kSetEnemy },  // SetEnemy pMS04SinjinPersonalFaction pPlayerFaction (by 1310)
		{ 0, 0x027556, 1320, 0, 0x1B4590, kSetEnemy },  // SetEnemy pMS04SinjinSoloFaction pPlayerFaction (in Fragments:Quests:QF_TestMS04_00027556.Fragment_Stage_1310_Item_00) [as well]
		{ 0, 0x027556, 1340, 0, 0x02B746, kSetEnemy },  // SetEnemy pMS04SinjinPersonalFaction pPlayerFaction (by 1310)
		{ 0, 0x027556, 1340, 0, 0x1B4590, kSetEnemy },  // SetEnemy pMS04SinjinSoloFaction pPlayerFaction (in Fragments:Quests:QF_TestMS04_00027556.Fragment_Stage_1310_Item_00) [as well]
		{ 0, 0x027556, 1345, 0, 0x02B746, kSetEnemy },  // SetEnemy pMS04SinjinPersonalFaction pPlayerFaction (by 1310)
		{ 0, 0x027556, 1345, 0, 0x1B4590, kSetEnemy },  // SetEnemy pMS04SinjinSoloFaction pPlayerFaction (in Fragments:Quests:QF_TestMS04_00027556.Fragment_Stage_1310_Item_00) [as well]
		{ 0, 0x0284BC, 110, 0, 0x028FB0, kSetEnemy },  // DN015: SetEnemy DN015_RobotFaction PlayerFaction
		{ 0, 0x0284BC, 110, 0, 0x028FB4, kSetEnemy },  // SetEnemy DN015_TurretOfficeFaction PlayerFaction (in Fragments:Quests:QF_DN015_000284BC.Fragment_Stage_0110_Item_00) [as well]
		{ 0, 0x0284BC, 110, 0, 0x028FB3, kSetEnemy },  // SetEnemy DN015_TurretResearchFaction PlayerFaction (in Fragments:Quests:QF_DN015_000284BC.Fragment_Stage_0110_Item_00) [as well]
		{ 0, 0x0284BC, 250, 0, 0x028FB2, kSetEnemy },  // SetEnemy DN015_DirectorFaction PlayerFaction
		{ 0, 0x02BF21, 1, 0, 0x091895, kSetEnemy },  // BoS201: SetEnemy BoS100FeralGhoulFaction PlayerFaction (by BoS100Fight 1)
		{ 0, 0x02BF21, 2, 0, 0x091895, kSetEnemy },  // SetEnemy BoS100FeralGhoulFaction PlayerFaction (by BoS100Fight 1)
		{ 0, 0x02BF21, 3, 0, 0x091895, kSetEnemy },  // SetEnemy BoS100FeralGhoulFaction PlayerFaction (by BoS100Fight 1)
		{ 0, 0x02BF21, 4, 0, 0x091895, kSetEnemy },  // SetEnemy BoS100FeralGhoulFaction PlayerFaction (by BoS100Fight 1)
		{ 0, 0x033527, 650, 0, 0x106C2F, kAddToFaction },  // V81_03: AddToFaction PlayerEnemyFaction
		{ 0, 0x033527, 650, 0, 0x1AC40D, kSetEnemy },  // SetEnemy V81BobbyHostileFaction PlayerFaction (in Fragments:Quests:QF_V81_03_00033527.Fragment_Stage_0650_Item_00) [as well]
		{ 0, 0x03A457, 70, 0, 0x05E558, kSetEnemy, true },  // Min02: SetEnemy InstituteFaction PlayerFaction (by 500) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x03A457, 200, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by 400) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x03A457, 250, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by 200) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x03A457, 400, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by 500) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x03A457, 500, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by 520) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x03A457, 520, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by 570) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x03A457, 570, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by min02script.CheckRadioTransmitterStatus) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x03A457, 600, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by minutemencentralscript.SetProgress) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x03DF95, 100, 0, 0x05E558, kSetEnemy, true },  // MinRadiantOwned02: SetEnemy InstituteFaction PlayerFaction (by 400) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x03DF95, 300, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by MinRecruitQuestScript.FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x03DF95, 400, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by MinRecruitQuestScript.FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x03E0C1, 100, 0, 0x05E558, kSetEnemy, true },  // MinRadiantOwned03ChangeLocOnly: SetEnemy InstituteFaction PlayerFaction (by 400) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x03E0C1, 250, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by 300) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x03E0C1, 300, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by MinRecruitQuestScript.FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x03E0C1, 400, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by MinRecruitQuestScript.FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x043275, 1, 0, 0x05DE41, kSetEnemy },  // RR303: SetEnemy pBrotherhoodofSteelFaction pPlayerFaction
		{ 0, 0x043275, 100, 0, 0x19E9A6, kSetEnemy },  // SetEnemy pBoSAttackingRailroadFaction pPlayerFaction
		{ 0, 0x043275, 1000, 0, 0x05DE41, kSetEnemy },  // SetEnemy pBrotherhoodofSteelFaction pPlayerFaction
		{ 0, 0x043275, 1010, 0, 0x05DE41, kSetEnemy },  // SetEnemy pBrotherhoodofSteelFaction pPlayerFaction (by 1000)
		{ 0, 0x043275, 1020, 0, 0x05DE41, kSetEnemy },  // SetEnemy pBrotherhoodofSteelFaction pPlayerFaction (by 1000)
		{ 0, 0x043275, 1030, 0, 0x05DE41, kSetEnemy },  // SetEnemy pBrotherhoodofSteelFaction pPlayerFaction (by 1000)
		{ 0, 0x043275, 1150, 0, 0x05DE41, kSetPlayerEnemy },  // SetPlayerEnemy pBrotherhoodofSteelFaction
		{ 0, 0x043275, 10200, 0, 0x19E9A6, kSetEnemy },  // SetEnemy pBoSAttackingRailroadFaction pPlayerFaction (by 100)
		{ 0, 0x04402C, 1, 0, 0x091895, kSetEnemy },  // BoSM02: SetEnemy BoS100FeralGhoulFaction PlayerFaction (by BoS100Fight 2)
		{ 0, 0x04402C, 2, 0, 0x091895, kSetEnemy },  // SetEnemy BoS100FeralGhoulFaction PlayerFaction (by 1)
		{ 0, 0x04402C, 3, 0, 0x091895, kSetEnemy },  // SetEnemy BoS100FeralGhoulFaction PlayerFaction (by 1)
		{ 0, 0x04402C, 4, 0, 0x091895, kSetEnemy },  // SetEnemy BoS100FeralGhoulFaction PlayerFaction (by 1)
		{ 0, 0x04402C, 5, 0, 0x091895, kSetEnemy },  // SetEnemy BoS100FeralGhoulFaction PlayerFaction (by 1)
		{ 0, 0x04402C, 6, 0, 0x091895, kSetEnemy },  // SetEnemy BoS100FeralGhoulFaction PlayerFaction (by 1)
		{ 0, 0x04402C, 7, 0, 0x091895, kSetEnemy },  // SetEnemy BoS100FeralGhoulFaction PlayerFaction (by 1)
		{ 0, 0x04402C, 8, 0, 0x091895, kSetEnemy },  // SetEnemy BoS100FeralGhoulFaction PlayerFaction (by 1)
		{ 0, 0x04402C, 9, 0, 0x091895, kSetEnemy },  // SetEnemy BoS100FeralGhoulFaction PlayerFaction (by 1)
		{ 0, 0x04402C, 255, 0, 0x0BC0F7, kSetEnemy },  // SetEnemy BoSInitiateClarkeFaction PlayerFaction (by 380)
		{ 0, 0x04402C, 256, 0, 0x0BC0F7, kSetEnemy },  // SetEnemy BoSInitiateClarkeFaction PlayerFaction (by 380)
		{ 0, 0x04402C, 280, 0, 0x0BC0F7, kSetEnemy },  // SetEnemy BoSInitiateClarkeFaction PlayerFaction (by 255)
		{ 0, 0x04402C, 380, 0, 0x0BC0F7, kSetEnemy },  // SetEnemy BoSInitiateClarkeFaction PlayerFaction
		{ 0, 0x04542B, 120, 0, 0x1AC2B4, kSetEnemy },  // DN049: SetEnemy DN049MaddensChampFaction PlayerFaction
		{ 0, 0x04542B, 149, 0, 0x0E5251, kSetEnemy },  // SetEnemy DN049MaddensFaction PlayerFaction
		{ 0, 0x04542B, 149, 0, 0x1AC2B4, kSetEnemy },  // SetEnemy DN049MaddensChampFaction PlayerFaction (in Fragments:Quests:QF_DN049_0004542B.Fragment_Stage_0149_Item_00) [as well]
		{ 0, 0x04542B, 221, 0, 0x0EAC9C, kSetEnemy },  // SetEnemy DN049OutletGutsyDemoModelsFaction PlayerFaction
		{ 0, 0x04542B, 249, 0, 0x0E8D59, kSetEnemy },  // SetEnemy DN049OutletFaction PlayerFaction
		{ 0, 0x04542B, 349, 0, 0x0E8D5D, kSetEnemy },  // SetEnemy DN049DinerFaction PlayerFaction
		{ 0, 0x04542B, 449, 0, 0x0E8D4E, kSetEnemy },  // SetEnemy DN049FallonsFaction PlayerFaction
		{ 0, 0x04542B, 549, 0, 0x0E7B5C, kSetEnemy },  // SetEnemy DN049BakeryFaction PlayerFaction
		{ 0, 0x04542B, 649, 0, 0x0E7AFD, kSetEnemy },  // SetEnemy DN049SlocumFaction PlayerFaction
		{ 0, 0x04542B, 749, 0, 0x0E933D, kSetEnemy },  // SetEnemy DN049BowlingAlleyFaction PlayerFaction
		{ 0, 0x04542B, 849, 0, 0x0E990D, kSetEnemy },  // SetEnemy DN049DirectorFaction PlayerFaction
		{ 0, 0x04542B, 849, 0, 0x0FD52F, kSetEnemy },  // SetEnemy DN049SecurityFaction PlayerFaction (in Fragments:Quests:QF_DN049_0004542B.Fragment_Stage_0849_Item_00) [as well]
		{ 0, 0x0457C6, 250, 0, 0x08AF6C, kSetEnemy },  // MS13FindPhoto: SetEnemy GoodneighborMarowskiFaction PlayerFaction
		{ 0, 0x0459D2, 609, 0, 0x0994F6, kSetEnemy },  // RR101: SetEnemy pPlayerFaction pRailroadFaction
		{ 0, 0x0459D2, 1013, 0, 0x0994F6, kSetEnemy },  // SetEnemy pRailroadFaction pPlayerFaction
		{ 0, 0x0482CD, 300, 0, 0x05E558, kSetEnemy, true },  // DN151: SetEnemy InstituteFaction PlayerFaction (by minrecruitquestscript.FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x0482CD, 400, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by minrecruitquestscript.FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x04AD05, 55, 0, 0x0F17C1, kSetEnemy },  // DN101: SetEnemy DN101_RaiderFaction PlayerFaction
		{ 0, 0x04AD05, 60, 0, 0x0F17C1, kSetEnemy },  // SetEnemy DN101_RaiderFaction PlayerFaction
		{ 0, 0x0537FF, 1, 0, 0x091895, kSetEnemy },  // BoS202: SetEnemy BoS100FeralGhoulFaction PlayerFaction (by BoS100Fight 1)
		{ 0, 0x0537FF, 2, 0, 0x091895, kSetEnemy },  // SetEnemy BoS100FeralGhoulFaction PlayerFaction (by BoS100Fight 1)
		{ 0, 0x05DEE4, 220, 0, 0x05E558, kSetEnemy, true },  // Min01: SetEnemy InstituteFaction PlayerFaction (by MinRecruit00 10) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x05DEE4, 1500, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by 2010) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x05DEE4, 2000, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by minutemencentralscript.SetProgress) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x05DEE4, 2010, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by MinRecruit00 10) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x05E51F, 290, 0, 0x05E558, kSetEnemy, true },  // MinRadiantOwned09ChangeLocOnly: SetEnemy InstituteFaction PlayerFaction (by 300) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x05E51F, 300, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by 400) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x05E51F, 310, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by MinRecruitQuestScript.FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x05E51F, 400, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by MinRecruitQuestScript.FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x068D7B, 1, 0, 0x091895, kSetEnemy },  // BoS100Fight: SetEnemy BoS100FeralGhoulFaction PlayerFaction (by 99)
		{ 0, 0x068D7B, 2, 0, 0x091895, kSetEnemy },  // SetEnemy BoS100FeralGhoulFaction PlayerFaction (by 1)
		{ 0, 0x068D7B, 20, 0, 0x091895, kSetEnemy },  // SetEnemy BoS100FeralGhoulFaction PlayerFaction
		{ 0, 0x068D7B, 30, 0, 0x091895, kSetEnemy },  // SetEnemy BoS100FeralGhoulFaction PlayerFaction (by 20)
		{ 0, 0x068D7B, 99, 0, 0x091895, kSetEnemy },  // SetEnemy BoS100FeralGhoulFaction PlayerFaction (by 20)
		{ 0, 0x06D646, 1, 0, 0x05E558, kSetPlayerEnemy },  // DN084: SetPlayerEnemy InstituteFaction (by BoS303 30)
		{ 0, 0x06D646, 2, 0, 0x05DE41, kSetPlayerEnemy },  // SetPlayerEnemy BrotherhoodofSteelFaction (by InstMassFusion 30)
		{ 0, 0x06D646, 3, 0, 0x05E558, kSetPlayerEnemy },  // SetPlayerEnemy InstituteFaction (by BoS303 30)
		{ 0, 0x06D646, 4, 0, 0x05DE41, kSetPlayerEnemy },  // SetPlayerEnemy BrotherhoodofSteelFaction (by BoSKickOut 30)
		{ 0, 0x06D646, 5, 0, 0x05E558, kSetPlayerEnemy },  // SetPlayerEnemy InstituteFaction (by BoS303 30)
		{ 0, 0x06D646, 6, 0, 0x05DE41, kSetPlayerEnemy },  // SetPlayerEnemy BrotherhoodofSteelFaction (by BoSKickOut 30)
		{ 0, 0x06D646, 7, 0, 0x05E558, kSetPlayerEnemy },  // SetPlayerEnemy InstituteFaction (by BoS303 30)
		{ 0, 0x06D646, 8, 0, 0x14EED8, kSetEnemy },  // SetEnemy DN084_MassFusionLabSecurityFaction PlayerFaction (by 360)
		{ 0, 0x06D646, 8, 0, 0x05DE41, kSetPlayerEnemy },  // SetPlayerEnemy BrotherhoodofSteelFaction (in BoSKickOutScript.KickOut) [as well]
		{ 0, 0x06D646, 9, 0, 0x05E558, kSetPlayerEnemy },  // SetPlayerEnemy InstituteFaction (by 3)
		{ 0, 0x06D646, 360, 0, 0x14EED8, kSetEnemy },  // SetEnemy DN084_MassFusionLabSecurityFaction PlayerFaction (by 370)
		{ 0, 0x06D646, 370, 0, 0x14EED8, kSetEnemy },  // SetEnemy DN084_MassFusionLabSecurityFaction PlayerFaction
		{ 0, 0x06F5C1, 1, 0, 0x091895, kSetEnemy },  // BoS101: SetEnemy BoS100FeralGhoulFaction PlayerFaction (by BoS100Fight 1)
		{ 0, 0x06F5C1, 2, 0, 0x091895, kSetEnemy },  // SetEnemy BoS100FeralGhoulFaction PlayerFaction (by BoS100Fight 1)
		{ 0, 0x06F5C1, 140, 0, 0x248414, kSetPlayerEnemy },  // SetPlayerEnemy DN017_CrimeFactionArcjet
		{ 0, 0x07CC61, 210, 0, 0x10C4F4, kSetEnemy },  // RR301: SetEnemy pRR301SynthFaction pPlayerFaction
		{ 0, 0x07E1BB, 510, 0, 0x19A782, kSetEnemy },  // DN028: SetEnemy DN028_RaiderBossRoomFaction PlayerFaction
		{ 0, 0x0890B4, 300, 0, 0x074794, kSetEnemy },  // DialogueCovenant: SetEnemy pCovenantHQSecurityFaction pPlayerFaction
		{ 0, 0x0890B4, 300, 0, 0x062030, kSetEnemy },  // SetEnemy pCovenantFaction pPlayerFaction (in Fragments:Quests:QF_DialogueCovenant_000890B4.Fragment_Stage_0300_Item_00) [as well]
		{ 0, 0x08C106, 210, 0, 0x08CA6C, kSetEnemy },  // MS13CookeDies: SetEnemy MS13ColetteFaction PlayerFaction
		{ 0, 0x08FCED, 500, 0, 0x026DCF, kSetEnemy },  // DN036: SetEnemy DN036PhyllisFaction PlayerFaction
		{ 0, 0x098136, 100, 0, 0x05E558, kSetEnemy, true },  // MinRecruit01: SetEnemy InstituteFaction PlayerFaction (by 400) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x098136, 300, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by minrecruitquestscript.FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x098136, 400, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by minrecruitquestscript.FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x099848, 90, 0, 0x05E558, kSetEnemy, true },  // MinRecruit02: SetEnemy InstituteFaction PlayerFaction (by 400) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x099848, 100, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by 400) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x099848, 250, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by MinRecruitQuestScript.FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x099848, 400, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by MinRecruitQuestScript.FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x0A1412, 290, 0, 0x05E558, kSetEnemy, true },  // MinRadiantOwned01: SetEnemy InstituteFaction PlayerFaction (by 300) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x0A1412, 300, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by 400) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x0A1412, 310, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by MinRecruitQuestScript.FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x0A1412, 400, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by MinRecruitQuestScript.FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x0A8257, 750, 0, 0x106C2F, kAddToFaction },  // InstM02: AddToFaction PlayerEnemyFaction
		{ 0, 0x0A8258, 70, 0, 0x0EF224, kSetEnemy },  // Inst302: SetEnemy BunkerHillInstituteFaction PlayerFaction
		{ 0, 0x0A8258, 91, 0, 0x0EF224, kSetEnemy },  // SetEnemy BunkerHillInstituteFaction PlayerFaction
		{ 0, 0x0AA778, 980, 0, 0x05E558, kSetEnemy, true },  // Min03: SetEnemy InstituteFaction PlayerFaction (by minutemencentralscript.SetProgress) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x0AA778, 1000, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by 980) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x0ADCE5, 1, 0, 0x091895, kSetEnemy },  // BoSM04: SetEnemy BoS100FeralGhoulFaction PlayerFaction (by BoS100Fight 2)
		{ 0, 0x0ADCE5, 2, 0, 0x091895, kSetEnemy },  // SetEnemy BoS100FeralGhoulFaction PlayerFaction (by 1)
		{ 0, 0x0ADCE5, 3, 0, 0x091895, kSetEnemy },  // SetEnemy BoS100FeralGhoulFaction PlayerFaction (by 1)
		{ 0, 0x0ADCE5, 4, 0, 0x091895, kSetEnemy },  // SetEnemy BoS100FeralGhoulFaction PlayerFaction (by 1)
		{ 0, 0x0ADCE7, 90, 0, 0x0ADDF7, kSetEnemy },  // DN053: SetEnemy VirgilFaction PlayerFaction
		{ 0, 0x0ADCE7, 91, 0, 0x0ADDF7, kSetEnemy },  // SetEnemy VirgilFaction PlayerFaction (by 90)
		{ 0, 0x0AE51C, 1, 0, 0x091895, kSetEnemy },  // BoS301: SetEnemy BoS100FeralGhoulFaction PlayerFaction (by BoS100Fight 1)
		{ 0, 0x0AE51C, 2, 0, 0x091895, kSetEnemy },  // SetEnemy BoS100FeralGhoulFaction PlayerFaction (by BoS100Fight 1)
		{ 0, 0x0AE51C, 3, 0, 0x091895, kSetEnemy },  // SetEnemy BoS100FeralGhoulFaction PlayerFaction (by BoS100Fight 1)
		{ 0, 0x0AE51C, 4, 0, 0x091895, kSetEnemy },  // SetEnemy BoS100FeralGhoulFaction PlayerFaction (by BoS100Fight 1)
		{ 0, 0x0AE51C, 178, 0, 0x144047, kSetEnemy },  // SetEnemy DN166AtomFaction PlayerFaction
		{ 0, 0x0B1D79, 1, 0, 0x091895, kSetEnemy },  // BoSM01: SetEnemy BoS100FeralGhoulFaction PlayerFaction (by BoS100Fight 2)
		{ 0, 0x0B1D79, 139, 0, 0x0B3D7D, kSetEnemy },  // SetEnemy BoSM01_BrandisFaction PlayerFaction (by 140)
		{ 0, 0x0B1D79, 140, 0, 0x0B3D7D, kSetEnemy },  // SetEnemy BoSM01_BrandisFaction PlayerFaction
		{ 0, 0x0B2D48, 790, 0, 0x05E558, kSetEnemy },  // RR201: SetEnemy InstituteFaction PlayerFaction (by InstKickOut 0)
		{ 0, 0x0B9F9D, 1, 0, 0x091895, kSetEnemy },  // BoS302: SetEnemy BoS100FeralGhoulFaction PlayerFaction (by BoS100Fight 1)
		{ 0, 0x0B9F9D, 2, 0, 0x091895, kSetEnemy },  // SetEnemy BoS100FeralGhoulFaction PlayerFaction (by BoS100Fight 1)
		{ 0, 0x0B9F9D, 255, 0, 0x05DE41, kSetPlayerEnemy },  // SetPlayerEnemy BrotherhoodofSteelFaction (by BoSDansePostGame 20)
		{ 0, 0x0C5093, 500, 0, 0x0C518D, kSetEnemy },  // DN019JoinCult: SetEnemy DN019CultistFaction PlayerFaction (by dn019script.SetCultistHostility) [by editor ID]
		{ 0, 0x0C9B0B, 10, 0, 0x05DE41, kSetEnemy },  // MQ00: SetEnemy PlayerFaction temp4 (by mq00script.MQFactionKickoutPlayer) [by hand]
		{ 0, 0x0C9B0B, 30, 0, 0x0994F6, kSetEnemy },  // SetEnemy PlayerFaction temp4 (by mq00script.MQFactionKickoutPlayer) [by hand]
		{ 0, 0x0C9B0B, 40, 0, 0x05E558, kSetEnemy },  // SetEnemy PlayerFaction temp4 (by mq00script.MQFactionKickoutPlayer) [by hand]
		{ 0, 0x0DDFDB, 1, 0, 0x05E558, kSetEnemy, true },  // Min301: SetEnemy InstituteFaction PlayerFaction (by 0) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x0E2058, 40, 0, 0x0E73CA, kAddToFaction },  // Inst301: AddToFaction Inst301PlayerEnemyFaction
		{ 0, 0x0E2058, 50, 0, 0x0E73CA, kAddToFaction },  // AddToFaction Inst301PlayerEnemyFaction
		{ 0, 0x0E477F, 290, 0, 0x05E558, kSetEnemy, true },  // MinRadiantOwned04_BOS: SetEnemy InstituteFaction PlayerFaction (by 300) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x0E477F, 300, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by 400) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x0E477F, 310, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by MinRecruitQuestScript.FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x0E477F, 400, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by MinRecruitQuestScript.FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x0EF21C, 30, 0, 0x0EF225, kSetEnemy },  // Inst302Combat: SetEnemy BunkerHillBoSFaction PlayerFaction
		{ 0, 0x0FDC8C, 1, 0, 0x091895, kSetEnemy },  // BoS303: SetEnemy BoS100FeralGhoulFaction PlayerFaction (by BoS100Fight 1)
		{ 0, 0x0FDC8C, 2, 0, 0x091895, kSetEnemy },  // SetEnemy BoS100FeralGhoulFaction PlayerFaction (by BoS100Fight 1)
		{ 0, 0x0FDC8C, 3, 0, 0x091895, kSetEnemy },  // SetEnemy BoS100FeralGhoulFaction PlayerFaction (by BoS100Fight 1)
		{ 0, 0x0FDC8C, 30, 0, 0x05E558, kSetPlayerEnemy },  // SetPlayerEnemy InstituteFaction
		{ 0, 0x0FDC8C, 250, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by minutemencentralscript.CheckForMQAdvance) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x1069A9, 75, 0, 0x106C2F, kAddToFaction },  // DialogueDrumlinDiner: AddToFaction PlayerEnemyFaction (by 100)
		{ 0, 0x1069A9, 80, 0, 0x106C2F, kAddToFaction },  // AddToFaction PlayerEnemyFaction (by 200)
		{ 0, 0x1069A9, 100, 0, 0x106C2F, kAddToFaction },  // AddToFaction PlayerEnemyFaction
		{ 0, 0x1069A9, 200, 0, 0x106C2F, kAddToFaction },  // AddToFaction PlayerEnemyFaction
		{ 0, 0x1069A9, 300, 0, 0x106C2F, kAddToFaction },  // AddToFaction PlayerEnemyFaction (by 100)
		{ 0, 0x1069A9, 310, 0, 0x106C2F, kAddToFaction },  // AddToFaction PlayerEnemyFaction (by 100)
		{ 0, 0x1069A9, 400, 0, 0x106C2F, kAddToFaction },  // AddToFaction PlayerEnemyFaction (by 200)
		{ 0, 0x1069A9, 410, 0, 0x106C2F, kAddToFaction },  // AddToFaction PlayerEnemyFaction (by 200)
		{ 0, 0x106F05, 100, 0, 0x05E558, kSetEnemy, true },  // MinRecruit03: SetEnemy InstituteFaction PlayerFaction (by 400) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x106F05, 300, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by minrecruitquestscript.FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x106F05, 400, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by minrecruitquestscript.FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x107A1C, 30, 0, 0x0994F6, kSetPlayerEnemy },  // BoS302B: SetPlayerEnemy pRailroadFaction (by RRKickOut 100)
		{ 0, 0x10C64A, 1910, 0, 0x05E558, kSetEnemy, true },  // MQ302Min: SetEnemy InstituteFaction PlayerFaction (by MQ302 1000) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x10C64A, 2000, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by MQ302 1000) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x10C64B, 1000, 0, 0x05E558, kSetEnemy, true },  // MQ302BoS: SetEnemy InstituteFaction PlayerFaction (by MQ302 1000) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x10C64C, 1000, 0, 0x05E558, kSetEnemy, true },  // MQ302RR: SetEnemy InstituteFaction PlayerFaction (by MQ302 1000) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x11B36E, 10, 0, 0x05E558, kSetEnemy, true },  // MinRecruit00: SetEnemy InstituteFaction PlayerFaction (by 350) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x11B36E, 100, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by 400) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x11B36E, 300, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by minrecruitquestscript.FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x11B36E, 350, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by 400) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x11B36E, 400, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by minrecruitquestscript.FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x1323AB, 30, 0, 0x1324C9, kSetEnemy },  // FFGoodneighbor07: SetEnemy BobbiFaction PlayerFaction
		{ 0, 0x136329, 200, 0, 0x05E558, kSetEnemy, true },  // Min207: SetEnemy InstituteFaction PlayerFaction (by minutemencentralscript.CheckForMQAdvance) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x142FD3, 1, 0, 0x05DE41, kSetEnemy },  // RR304: SetEnemy pBrotherhoodofSteelFaction pPlayerFaction (by RR303 1)
		{ 0, 0x142FD3, 20, 0, 0x05DE41, kSetEnemy },  // SetEnemy pBrotherhoodofSteelFaction pPlayerFaction (by 1)
		{ 0, 0x142FD3, 20, 0, 0x19E9A6, kSetEnemy },  // SetEnemy pBoSAttackingRailroadFaction pPlayerFaction (in Fragments:Quests:QF_RR303_00043275.Fragment_Stage_0100_Item_00) [as well]
		{ 0, 0x142FD3, 25, 0, 0x05DE41, kSetEnemy },  // SetEnemy pBrotherhoodofSteelFaction pPlayerFaction (by 1)
		{ 0, 0x142FD3, 25, 0, 0x19E9A6, kSetEnemy },  // SetEnemy pBoSAttackingRailroadFaction pPlayerFaction (in Fragments:Quests:QF_RR303_00043275.Fragment_Stage_0100_Item_00) [as well]
		{ 0, 0x142FD3, 30, 0, 0x05DE41, kSetEnemy },  // SetEnemy pBrotherhoodofSteelFaction pPlayerFaction (by 1)
		{ 0, 0x142FD3, 200, 0, 0x19E9A6, kSetEnemy },  // SetEnemy pBoSAttackingRailroadFaction pPlayerFaction (by RR303 10200)
		{ 0, 0x144FCA, 20, 0, 0x14BF23, kSetEnemy },  // MS07cEddiePostQuestLines: SetEnemy EddieFaction PlayerFaction
		{ 0, 0x1533A9, 290, 0, 0x05E558, kSetEnemy, true },  // MinRadiantOwned11: SetEnemy InstituteFaction PlayerFaction (by 300) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x1533A9, 300, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by 400) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x1533A9, 310, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by MinRecruitQuestScript.FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x1533A9, 400, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by MinRecruitQuestScript.FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x157577, 50, 0, 0x05E558, kSetEnemy, true },  // MinRecruit08: SetEnemy InstituteFaction PlayerFaction (by 100) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x157577, 100, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by 400) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x157577, 200, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by 400) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x157577, 400, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by minrecruitquestscript.FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x157CA5, 100, 0, 0x05E558, kSetEnemy, true },  // MinRecruit04: SetEnemy InstituteFaction PlayerFaction (by 400) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x157CA5, 300, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by minrecruitquestscript.FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x157CA5, 400, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by minrecruitquestscript.FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x15BD39, 30, 0, 0x05DE41, kSetPlayerEnemy },  // InstMassFusion: SetPlayerEnemy BrotherhoodofSteelFaction (by BoSKickOut 20)
		{ 0, 0x15F03F, 100, 0, 0x05E558, kSetEnemy, true },  // MinRecruit05: SetEnemy InstituteFaction PlayerFaction (by 400) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x15F03F, 300, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by minrecruitquestscript.FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x15F03F, 400, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by minrecruitquestscript.FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x15F040, 100, 0, 0x05E558, kSetEnemy, true },  // MinRecruit06: SetEnemy InstituteFaction PlayerFaction (by 400) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x15F040, 300, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by minrecruitquestscript.FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x15F040, 400, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by minrecruitquestscript.FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x160409, 290, 0, 0x05E558, kSetEnemy, true },  // MinRadiantOwned05: SetEnemy InstituteFaction PlayerFaction (by 300) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x160409, 300, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by 400) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x160409, 310, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by MinRecruitQuestScript.FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x160409, 400, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by MinRecruitQuestScript.FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x161D1D, 100, 0, 0x05E558, kSetEnemy, true },  // MinRadiantOwned06ChangeLocOnly: SetEnemy InstituteFaction PlayerFaction (by 400) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x161D1D, 300, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by MinRecruitQuestScript.FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x161D1D, 400, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by MinRecruitQuestScript.FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x162F44, 100, 0, 0x05E558, kSetEnemy, true },  // MinRadiantOwned07ChangeLocOnly: SetEnemy InstituteFaction PlayerFaction (by 400) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x162F44, 300, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by MinRecruitQuestScript.FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x162F44, 400, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by MinRecruitQuestScript.FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x164167, 90, 0, 0x05E558, kSetEnemy, true },  // MinRecruit09: SetEnemy InstituteFaction PlayerFaction (by 300) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x164167, 100, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by 400) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x164167, 300, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by minrecruitquestscript.FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x164167, 400, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by minrecruitquestscript.FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x16C207, 100, 0, 0x0994F6, kSetPlayerEnemy },  // RRKickOut: SetPlayerEnemy pRailroadFaction
		{ 0, 0x16D036, 0, 0, 0x05E558, kSetEnemy },  // InstKickOut: SetEnemy InstituteFaction PlayerFaction (by instkickoutquestscript.KickOut)
		{ 0, 0x16D036, 100, 0, 0x05E558, kSetEnemy },  // SetEnemy PlayerFaction temp4 (by mq00script.MQFactionKickoutPlayer) [by hand]
		{ 0, 0x16FF04, 20, 0, 0x05DE41, kSetPlayerEnemy },  // BoSKickOut: SetPlayerEnemy BrotherhoodofSteelFaction (by boskickoutscript.KickOut)
		{ 0, 0x16FF04, 30, 0, 0x05DE41, kSetPlayerEnemy },  // SetPlayerEnemy BrotherhoodofSteelFaction (by boskickoutscript.KickOut)
		{ 0, 0x173ED9, 1, 0, 0x091895, kSetEnemy },  // BoS304: SetEnemy BoS100FeralGhoulFaction PlayerFaction (by BoS100Fight 1)
		{ 0, 0x173ED9, 2, 0, 0x091895, kSetEnemy },  // SetEnemy BoS100FeralGhoulFaction PlayerFaction (by BoS100Fight 1)
		{ 0, 0x173ED9, 255, 0, 0x05E558, kSetEnemy },  // SetEnemy InstituteFaction PlayerFaction (by InstKickOut 0)
		{ 0, 0x174029, 1, 0, 0x05DE41, kSetPlayerEnemy },  // Inst307Fight: SetPlayerEnemy BrotherhoodofSteelFaction (by BoSKickOut 20)
		{ 0, 0x174029, 2, 0, 0x05DE41, kSetPlayerEnemy },  // SetPlayerEnemy BrotherhoodofSteelFaction (by 1)
		{ 0, 0x174029, 3, 0, 0x05DE41, kSetPlayerEnemy },  // SetPlayerEnemy BrotherhoodofSteelFaction (by 1)
		{ 0, 0x174029, 4, 0, 0x05DE41, kSetPlayerEnemy },  // SetPlayerEnemy BrotherhoodofSteelFaction (by 1)
		{ 0, 0x174029, 5, 0, 0x05DE41, kSetPlayerEnemy },  // SetPlayerEnemy BrotherhoodofSteelFaction (by 1)
		{ 0, 0x174029, 6, 0, 0x05DE41, kSetPlayerEnemy },  // SetPlayerEnemy BrotherhoodofSteelFaction (by 1)
		{ 0, 0x174029, 7, 0, 0x05DE41, kSetPlayerEnemy },  // SetPlayerEnemy BrotherhoodofSteelFaction (by 1)
		{ 0, 0x174029, 8, 0, 0x05DE41, kSetPlayerEnemy },  // SetPlayerEnemy BrotherhoodofSteelFaction (by 1)
		{ 0, 0x1764DF, 150, 0, 0x106C2F, kAddToFaction },  // FFDiamondCity10: AddToFaction PlayerEnemyFaction
		{ 0, 0x1764DF, 170, 0, 0x106C2F, kAddToFaction },  // AddToFaction PlayerEnemyFaction (by 150)
		{ 0, 0x186642, 100, 0, 0x05E558, kSetEnemy, true },  // MinRecruit07: SetEnemy InstituteFaction PlayerFaction (by 400) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x186642, 300, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by minrecruitquestscript.FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x186642, 400, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by minrecruitquestscript.FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x186A08, 290, 0, 0x05E558, kSetEnemy, true },  // MinRadiantOwned08: SetEnemy InstituteFaction PlayerFaction (by 300) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x186A08, 300, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by 400) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x186A08, 310, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by MinRecruitQuestScript.FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x186A08, 400, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by MinRecruitQuestScript.FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x215CC7, 10, 0, 0x05E558, kSetEnemy, true },  // MQ302Post: SetEnemy InstituteFaction PlayerFaction (by MQ302Min 2000) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 1, 0x001B3E, 100, 1, 0x005C7E, kSetEnemy },  // DLC03MQ00: SetEnemy pPlayerFaction pDLC03SettlementFarHarborFaction (by dlc03:dcl03mq00script.DLC03KickOutOfFarHarbor)
		{ 1, 0x001B40, 570, 1, 0x01A213, kSetPlayerEnemy },  // DLC03MQ02: SetPlayerEnemy pDLC03MQ02LoneChildAtomFaction
		{ 1, 0x001B43, 800, 0, 0x106C2F, kAddToFaction },  // DLC03MQ05: AddToFaction pPlayerEnemyFaction
		{ 1, 0x001B43, 850, 1, 0x00463D, kSetEnemy },  // SetEnemy pDLC03AcadiaFaction pPlayerFaction (by DLC03AcadiaDefense 100)
		{ 1, 0x001B44, 1, 1, 0x030DC4, kSetEnemy },  // DLC03MQ06: SetEnemy DLC03ChildrenofAtomFaction_MaleEntrance PlayerFaction (by DLC03CoA_DialogueNucleusEntrance 3)
		{ 1, 0x001B44, 2, 1, 0x030DC4, kSetEnemy },  // SetEnemy DLC03ChildrenofAtomFaction_MaleEntrance PlayerFaction (by DLC03CoA_DialogueNucleusEntrance 3)
		{ 1, 0x001B44, 3, 1, 0x030DC4, kSetEnemy },  // SetEnemy DLC03ChildrenofAtomFaction_MaleEntrance PlayerFaction (by DLC03CoA_DialogueNucleusEntrance 3)
		{ 1, 0x004C8E, 70, 1, 0x004462, kSetEnemy },  // DLC03CoA_DialogueNucleus: SetEnemy DLC03ChildrenofAtomFaction PlayerFaction (by DLC03CoA_Kickout 700)
		{ 1, 0x004C8E, 70, 1, 0x05D37C, kSetEnemy },  // SetEnemy DLC03ChildrenofAtomInteriorFaction PlayerFaction (in DLC03:Fragments:Quests:QF_DLC03CoA_Kickout_010323DE.Fragment_Stage_0700_Item_00) [as well]
		{ 1, 0x004C8F, 3, 1, 0x030DC4, kSetEnemy },  // DLC03CoA_DialogueNucleusEntrance: SetEnemy DLC03ChildrenofAtomFaction_MaleEntrance PlayerFaction (by 50)
		{ 1, 0x004C8F, 10, 1, 0x030DC4, kSetEnemy },  // SetEnemy DLC03ChildrenofAtomFaction_MaleEntrance PlayerFaction (by 50)
		{ 1, 0x004C8F, 50, 1, 0x030DC4, kSetEnemy },  // SetEnemy DLC03ChildrenofAtomFaction_MaleEntrance PlayerFaction
		{ 1, 0x004C8F, 150, 1, 0x004462, kSetEnemy },  // SetEnemy DLC03ChildrenofAtomFaction PlayerFaction (by DLC03CoA_Kickout 700)
		{ 1, 0x004C8F, 150, 1, 0x05D37C, kSetEnemy },  // SetEnemy DLC03ChildrenofAtomInteriorFaction PlayerFaction (in DLC03:Fragments:Quests:QF_DLC03CoA_Kickout_010323DE.Fragment_Stage_0700_Item_00) [as well]
		{ 1, 0x005BD7, 9000, 1, 0x005C7E, kSetEnemy },  // DLC03DialogueFarHarbor: SetEnemy pDLC03SettlementFarHarborFaction pPlayerFaction
		{ 1, 0x005BD7, 9000, 1, 0x005CB3, kSetEnemy },  // SetEnemy pDLC03SettlementFarHarborGenericNPCFaction pPlayerFaction (in DLC03:Fragments:Quests:QF_DLC03DialogueFarHarbor_01005BD7.Fragment_Stage_9000_Item_00) [as well]
		{ 1, 0x00AEC3, 210, 0, 0x106C2F, kAddToFaction },  // DLC03FarHarborS02: AddToFaction pPlayerEnemyFaction
		{ 1, 0x00AFB1, 700, 1, 0x004462, kSetEnemy },  // DLC03AtomM01: SetEnemy DLC03ChildrenofAtomFaction PlayerFaction (by DLC03CoA_Kickout 700)
		{ 1, 0x00AFB1, 700, 1, 0x05D37C, kSetEnemy },  // SetEnemy DLC03ChildrenofAtomInteriorFaction PlayerFaction (in DLC03:Fragments:Quests:QF_DLC03CoA_Kickout_010323DE.Fragment_Stage_0700_Item_00) [as well]
		{ 1, 0x00EB4C, 290, 0, 0x05E558, kSetEnemy, true },  // DLC03WorkshopRadiantOwned01: SetEnemy InstituteFaction PlayerFaction (by 300) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 1, 0x00EB4C, 300, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by 400) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 1, 0x00EB4C, 310, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by DLC03:WorkshopRadiantOwnedScript.DLC03FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 1, 0x00EB4C, 400, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by DLC03:WorkshopRadiantOwnedScript.DLC03FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 1, 0x00EB51, 100, 0, 0x05E558, kSetEnemy, true },  // DLC03WorkshopRadiantOwned02: SetEnemy InstituteFaction PlayerFaction (by 400) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 1, 0x00EB51, 300, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by DLC03:WorkshopRadiantOwnedScript.DLC03FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 1, 0x00EB51, 400, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by DLC03:WorkshopRadiantOwnedScript.DLC03FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 1, 0x013F39, 200, 1, 0x00463D, kSetEnemy },  // DLC03Acadia_BoS: SetEnemy pDLC03AcadiaFaction pPlayerFaction (by DLC03AcadiaDefense 100)
		{ 1, 0x013F3A, 200, 1, 0x00463D, kSetEnemy },  // DLC03Acadia_Institute: SetEnemy pDLC03AcadiaFaction pPlayerFaction (by DLC03AcadiaDefense 100)
		{ 1, 0x015366, 100, 1, 0x004462, kSetEnemy },  // DLC03MQ06_NukeHandling: SetEnemy DLC03ChildrenofAtomFaction PlayerFaction (by DLC03CoA_Kickout 700)
		{ 1, 0x015366, 100, 1, 0x05D37C, kSetEnemy },  // SetEnemy DLC03ChildrenofAtomInteriorFaction PlayerFaction (in DLC03:Fragments:Quests:QF_DLC03CoA_Kickout_010323DE.Fragment_Stage_0700_Item_00) [with the first]
		{ 1, 0x01536F, 405, 0, 0x106C2F, kAddToFaction },  // DLC03AcadiaM01: AddToFaction PlayerEnemyFaction
		{ 1, 0x01AC2B, 50, 1, 0x005C7E, kSetEnemy },  // DLC03MQ06_WindFarmHandling: SetEnemy pPlayerFaction pDLC03SettlementFarHarborFaction (by DLC03MQ00 100)
		{ 1, 0x01B0AF, 520, 0, 0x106C2F, kAddToFaction },  // DLC03AtomM02: AddToFaction PlayerEnemyFaction
		{ 1, 0x02127F, 1, 1, 0x030DC4, kSetEnemy },  // DLC03MQ06a: SetEnemy DLC03ChildrenofAtomFaction_MaleEntrance PlayerFaction (by DLC03CoA_DialogueNucleusEntrance 10)
		{ 1, 0x02127F, 95, 1, 0x022F6D, kSetEnemy },  // SetEnemy DLC03MQ06a_ChildrenofAtomFaction PlayerFaction
		{ 1, 0x02127F, 755, 1, 0x004462, kSetEnemy },  // SetEnemy DLC03ChildrenofAtomFaction PlayerFaction (by DLC03CoA_Kickout 700)
		{ 1, 0x02127F, 755, 1, 0x05D37C, kSetEnemy },  // SetEnemy DLC03ChildrenofAtomInteriorFaction PlayerFaction (in DLC03:Fragments:Quests:QF_DLC03CoA_Kickout_010323DE.Fragment_Stage_0700_Item_00) [as well]
		{ 1, 0x02127F, 760, 1, 0x004462, kSetEnemy },  // SetEnemy DLC03ChildrenofAtomFaction PlayerFaction (by DLC03CoA_Kickout 700)
		{ 1, 0x02127F, 760, 1, 0x05D37C, kSetEnemy },  // SetEnemy DLC03ChildrenofAtomInteriorFaction PlayerFaction (in DLC03:Fragments:Quests:QF_DLC03CoA_Kickout_010323DE.Fragment_Stage_0700_Item_00) [as well]
		{ 1, 0x0316F2, 503, 1, 0x048012, kSetEnemy },  // DLC03DialogueV118: SetEnemy DLC03Vault118_CombatFaction PlayerFaction (by 710)
		{ 1, 0x0316F2, 710, 1, 0x048012, kSetEnemy },  // SetEnemy DLC03Vault118_CombatFaction PlayerFaction (by dlc03:dlc03dialoguev118script.StartConfrontationFight)
		{ 1, 0x0316F2, 801, 1, 0x020629, kSetEnemy },  // SetEnemy DLC03Vault118_ResidentFaction PlayerFaction (by 810)
		{ 1, 0x0316F2, 801, 1, 0x043AF4, kSetEnemy },  // SetEnemy DLC03Vault118_SecurityFaction PlayerFaction (in DLC03:DLC03DialogueV118Script.SetKickout) [with the first]
		{ 1, 0x0316F2, 802, 1, 0x020629, kSetEnemy },  // SetEnemy DLC03Vault118_ResidentFaction PlayerFaction (by 810)
		{ 1, 0x0316F2, 802, 1, 0x043AF4, kSetEnemy },  // SetEnemy DLC03Vault118_SecurityFaction PlayerFaction (in DLC03:DLC03DialogueV118Script.SetKickout) [with the first]
		{ 1, 0x0316F2, 803, 1, 0x020629, kSetEnemy },  // SetEnemy DLC03Vault118_ResidentFaction PlayerFaction (by 810)
		{ 1, 0x0316F2, 803, 1, 0x043AF4, kSetEnemy },  // SetEnemy DLC03Vault118_SecurityFaction PlayerFaction (in DLC03:DLC03DialogueV118Script.SetKickout) [with the first]
		{ 1, 0x0316F2, 804, 1, 0x020629, kSetEnemy },  // SetEnemy DLC03Vault118_ResidentFaction PlayerFaction (by 810)
		{ 1, 0x0316F2, 804, 1, 0x043AF4, kSetEnemy },  // SetEnemy DLC03Vault118_SecurityFaction PlayerFaction (in DLC03:DLC03DialogueV118Script.SetKickout) [with the first]
		{ 1, 0x0316F2, 805, 1, 0x020629, kSetEnemy },  // SetEnemy DLC03Vault118_ResidentFaction PlayerFaction (by 810)
		{ 1, 0x0316F2, 805, 1, 0x043AF4, kSetEnemy },  // SetEnemy DLC03Vault118_SecurityFaction PlayerFaction (in DLC03:DLC03DialogueV118Script.SetKickout) [with the first]
		{ 1, 0x0316F2, 806, 1, 0x020629, kSetEnemy },  // SetEnemy DLC03Vault118_ResidentFaction PlayerFaction (by 810)
		{ 1, 0x0316F2, 806, 1, 0x043AF4, kSetEnemy },  // SetEnemy DLC03Vault118_SecurityFaction PlayerFaction (in DLC03:DLC03DialogueV118Script.SetKickout) [with the first]
		{ 1, 0x0316F2, 807, 1, 0x020629, kSetEnemy },  // SetEnemy DLC03Vault118_ResidentFaction PlayerFaction (by 810)
		{ 1, 0x0316F2, 807, 1, 0x043AF4, kSetEnemy },  // SetEnemy DLC03Vault118_SecurityFaction PlayerFaction (in DLC03:DLC03DialogueV118Script.SetKickout) [with the first]
		{ 1, 0x0316F2, 810, 1, 0x020629, kSetEnemy },  // SetEnemy DLC03Vault118_ResidentFaction PlayerFaction (by dlc03:dlc03dialoguev118script.SetKickout)
		{ 1, 0x0316F2, 810, 1, 0x043AF4, kSetEnemy },  // SetEnemy DLC03Vault118_SecurityFaction PlayerFaction (in DLC03:DLC03DialogueV118Script.SetKickout) [as well]
		{ 1, 0x0323DE, 700, 1, 0x004462, kSetEnemy },  // DLC03CoA_Kickout: SetEnemy DLC03ChildrenofAtomFaction PlayerFaction
		{ 1, 0x0323DE, 700, 1, 0x05D37C, kSetEnemy },  // SetEnemy DLC03ChildrenofAtomInteriorFaction PlayerFaction (in DLC03:Fragments:Quests:QF_DLC03CoA_Kickout_010323DE.Fragment_Stage_0700_Item_00) [as well]
		{ 1, 0x032C24, 100, 1, 0x00463D, kSetEnemy },  // DLC03AcadiaDefense: SetEnemy pDLC03AcadiaFaction pPlayerFaction
		{ 1, 0x036763, 465, 1, 0x048012, kSetEnemy },  // DLC03_V118_Quest: SetEnemy DLC03Vault118_CombatFaction PlayerFaction (by dlc03:dlc03_v118_questscript.StartConfrontationFight)
		{ 1, 0x036763, 565, 1, 0x048012, kSetEnemy },  // SetEnemy DLC03Vault118_CombatFaction PlayerFaction (by dlc03:dlc03_v118_questscript.StartConfrontationFight)
		{ 1, 0x036763, 665, 1, 0x048012, kSetEnemy },  // SetEnemy DLC03Vault118_CombatFaction PlayerFaction (by dlc03:dlc03_v118_questscript.StartConfrontationFight)
		{ 1, 0x036763, 765, 1, 0x048012, kSetEnemy },  // SetEnemy DLC03Vault118_CombatFaction PlayerFaction (by dlc03:dlc03_v118_questscript.StartConfrontationFight)
		{ 1, 0x039953, 290, 0, 0x05E558, kSetEnemy, true },  // DLC03WorkshopRadiantOwned03: SetEnemy InstituteFaction PlayerFaction (by 300) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 1, 0x039953, 300, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by 400) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 1, 0x039953, 310, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by MinRecruitQuestScript.FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 1, 0x039953, 400, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by DLC03:WorkshopRadiantOwnedScript.DLC03FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 1, 0x040A86, 90, 0, 0x05E558, kSetEnemy, true },  // DLC03WorkshopRadiantOwned04: SetEnemy InstituteFaction PlayerFaction (by 300) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 1, 0x040A86, 100, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by 400) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 1, 0x040A86, 300, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by DLC03:WorkshopRadiantOwnedScript.DLC03FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 1, 0x040A86, 400, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by DLC03:WorkshopRadiantOwnedScript.DLC03FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 1, 0x040A87, 100, 0, 0x05E558, kSetEnemy, true },  // DLC03WorkshopRadiantOwned05: SetEnemy InstituteFaction PlayerFaction (by 400) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 1, 0x040A87, 400, 0, 0x05E558, kSetEnemy, true },  // SetEnemy InstituteFaction PlayerFaction (by DLC03:WorkshopRadiantOwnedScript.DLC03FinishQuest) [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 2, 0x0008BB, 8, 2, 0x0008B5, kSetEnemy },  // DLC01Lair: SetEnemy DLC01MechanistFaction PlayerFaction (by 1350)
		{ 2, 0x0008BB, 1350, 2, 0x0008B5, kSetEnemy },  // SetEnemy DLC01MechanistFaction PlayerFaction (by 1400)
		{ 2, 0x0008BB, 1400, 2, 0x0008B5, kSetEnemy },  // SetEnemy DLC01MechanistFaction PlayerFaction
		{ 2, 0x0010F5, 885, 2, 0x0008B5, kSetEnemy },  // DLC01MQ05: SetEnemy DLC01MechanistFaction PlayerFaction (by DLC01Lair 1400)
		{ 2, 0x0010F5, 890, 2, 0x0008B5, kSetEnemy },  // SetEnemy DLC01MechanistFaction PlayerFaction (by 885)
		{ 3, 0x000800, 347, 3, 0x037BA6, kSetEnemy },  // DLC04MQ00: SetEnemy DLC04HarveyHostileFaction PlayerFaction
		{ 3, 0x000802, 1500, 3, 0x00F438, kSetEnemy },  // DLC04MQ02: SetEnemy DLC04GangDisciplesFaction PlayerFaction (by DLC04RaiderKickout 20)
		{ 3, 0x000802, 1500, 3, 0x00F439, kSetEnemy },  // SetEnemy DLC04GangOperatorsFaction PlayerFaction (in DLC04:DLC04KOQuestScript.DLC04SendKickOut) [as well]
		{ 3, 0x000802, 1500, 3, 0x00F43A, kSetEnemy },  // SetEnemy DLC04GangPackFaction PlayerFaction (in DLC04:DLC04KOQuestScript.DLC04SendKickOut) [as well]
		{ 3, 0x000802, 1500, 3, 0x042CAA, kSetEnemy },  // SetEnemy DLC04ShankCrimeFaction PlayerFaction (in DLC04:DLC04KOQuestScript.DLC04SendKickOut) [as well]
		{ 3, 0x000805, 8, 3, 0x00F438, kSetPlayerEnemy },  // DLC04MQ05: SetPlayerEnemy DLC04GangDisciplesFaction (by dlc04:dlc04mq05questscript.DLC04GangSetup) [by hand: one of the 3 the script picks from]
		{ 3, 0x000805, 8, 3, 0x00F439, kSetPlayerEnemy },  // SetPlayerEnemy DLC04GangOperatorsFaction (by dlc04:dlc04mq05questscript.DLC04GangSetup) [by hand: one of the 3 the script picks from]
		{ 3, 0x000805, 8, 3, 0x00F43A, kSetPlayerEnemy },  // SetPlayerEnemy DLC04GangPackFaction (by dlc04:dlc04mq05questscript.DLC04GangSetup) [by hand: one of the 3 the script picks from]
		{ 3, 0x000807, 99, 3, 0x00CC95, kSetEnemy },  // DLC04MS02: SetEnemy DLC04HubologistFaction PlayerFaction
		{ 3, 0x00CBD0, 200, 3, 0x00CC95, kSetEnemy },  // DLC04DialogueHubologists: SetEnemy DLC04HubologistFaction PlayerFaction
		{ 3, 0x01E34A, 10, 3, 0x04A02F, kSetEnemy },  // DLC04GZMainQuest: SetEnemy PlayerFaction temp5 (by dlc04:dlc04gzmainquestscript.Startup) [by hand]
		{ 3, 0x01E34A, 10, 3, 0x04A030, kSetEnemy },  // SetEnemy PlayerFaction temp5 (by dlc04:dlc04gzmainquestscript.Startup) [by hand]
		{ 3, 0x01E34A, 10, 3, 0x04A02C, kSetEnemy },  // SetEnemy PlayerFaction temp5 (by dlc04:dlc04gzmainquestscript.Startup) [by hand]
		{ 3, 0x01E34A, 10, 3, 0x04A02D, kSetEnemy },  // SetEnemy PlayerFaction temp5 (by dlc04:dlc04gzmainquestscript.Startup) [by hand]
		{ 3, 0x01E34A, 10, 3, 0x04A033, kSetEnemy },  // SetEnemy PlayerFaction temp5 (by dlc04:dlc04gzmainquestscript.Startup) [by hand]
		{ 3, 0x01E34A, 10, 3, 0x04A02E, kSetEnemy },  // SetEnemy PlayerFaction temp5 (by dlc04:dlc04gzmainquestscript.Startup) [by hand]
		{ 3, 0x01E34A, 10, 3, 0x04A031, kSetEnemy },  // SetEnemy PlayerFaction temp5 (by dlc04:dlc04gzmainquestscript.Startup) [by hand]
		{ 3, 0x01E34A, 10, 3, 0x04A032, kSetEnemy },  // SetEnemy PlayerFaction temp5 (by dlc04:dlc04gzmainquestscript.Startup) [by hand]
		{ 3, 0x0243A5, 200, 3, 0x037BA6, kSetEnemy },  // DLC04DialogueHarvey: SetEnemy DLC04HarveyHostileFaction PlayerFaction
		{ 3, 0x027704, 20, 3, 0x00F438, kSetEnemy },  // DLC04RaiderKickout: SetEnemy DLC04GangDisciplesFaction PlayerFaction (by dlc04:dlc04koquestscript.DLC04SendKickOut)
		{ 3, 0x027704, 20, 3, 0x00F439, kSetEnemy },  // SetEnemy DLC04GangOperatorsFaction PlayerFaction (in DLC04:DLC04KOQuestScript.DLC04SendKickOut) [as well]
		{ 3, 0x027704, 20, 3, 0x00F43A, kSetEnemy },  // SetEnemy DLC04GangPackFaction PlayerFaction (in DLC04:DLC04KOQuestScript.DLC04SendKickOut) [as well]
		{ 3, 0x027704, 20, 3, 0x042CAA, kSetEnemy },  // SetEnemy DLC04ShankCrimeFaction PlayerFaction (in DLC04:DLC04KOQuestScript.DLC04SendKickOut) [as well]
		{ 3, 0x035790, 10, 0, 0x106C2F, kAddToFaction },  // DLC04MS01SierraAttacks: AddToFaction PlayerEnemyFaction
		{ 3, 0x03684F, 6, 3, 0x056F29, kSetEnemy },  // DLC04_KiddieKingdomMain: SetEnemy DLC04HostileGhoulFaction PlayerFaction (by 600)
		{ 3, 0x03684F, 600, 3, 0x056F29, kSetEnemy },  // SetEnemy DLC04HostileGhoulFaction PlayerFaction (by dlc04:dlc04kiddiekingdommainquestscript.TheaterFightEnd)
		{ 3, 0x03684F, 700, 3, 0x056F29, kSetEnemy },  // SetEnemy DLC04HostileGhoulFaction PlayerFaction (by dlc04:dlc04kiddiekingdommainquestscript.AddToPAQueue)
		{ 3, 0x03684F, 740, 3, 0x03E4F2, kSetEnemy },  // SetEnemy DLC04OswaldFaction PlayerFaction (by dlc04:dlc04kiddiekingdommainquestscript.StartFight)
		{ 3, 0x0431AB, 700, 0, 0x106C2F, kAddToFaction },  // DLC04DryRockGulch: AddToFaction PlayerEnemyFaction
	};

	// The HOSTILE rows of a stage (none: it turns no faction on the player), in order.
	inline std::span<const Hostile> HostileOf(File a_file, std::uint32_t a_quest, std::uint16_t a_stage)
	{
		const auto key = std::tuple{ static_cast<std::uint8_t>(a_file), a_quest, a_stage };
		const auto [first, last] = std::ranges::equal_range(HOSTILE, key, {}, [](const Hostile& a_row) { return std::tuple{ a_row.file, a_row.quest, a_row.stage }; });
		return { first, last };
	}

	// The HOSTILE rows a stage is judged by: its own, and when it starts its quest here (a_startUps: the quest's start-up
	// stages, which the game runs first, as Starting merges the RULES rows; none when it is running here already) theirs
	// first (InstKickOut 0, DN079 0: the kick-out is the start-up's). A start-up stage itself: its own rows once.
	// Conditional rows are left out, a start-up's and its own: a stage with no other is not kHostile, waits for nobody
	// and says nothing (Min207 200, Min03 980: the Institute only through the Minutemen's conditional chain).
	inline std::vector<Hostile> HostileRows(File a_file, std::uint32_t a_quest, std::uint16_t a_stage, std::span<const std::uint16_t> a_startUps)
	{
		std::vector<Hostile> rows;
		for (const auto startUp : a_startUps) {
			if (startUp != a_stage) {
				std::ranges::copy_if(HostileOf(a_file, a_quest, startUp), std::back_inserter(rows), [](const Hostile& a_row) { return !a_row.conditional; });
			}
		}
		std::ranges::copy_if(HostileOf(a_file, a_quest, a_stage), std::back_inserter(rows), [](const Hostile& a_row) { return !a_row.conditional; });
		return rows;
	}

	// The stages that turn one actor on the player with no change to a faction: the script calls StartCombat on the
	// player for an actor one of the quest's aliases holds (Safari Adventure's 195: Cito, when the talk goes wrong; Kiddie
	// Kingdom's 570, 590 and 600: Oswald), sets that actor's Aggression to 2 or more (an actor its quest keeps unaggressive
	// until the stage; 1 attacks only its enemies), or puts it into a PlayerEnemy faction (Sierra Petrovita's DLC04MS01SierraAttacks 10: HOSTILE has
	// the faction, but nobody near is in it before the stage, so that row's hold finds no one). A friend's such stage,
	// set here while this player stands beside the actor, made it attack a player who did nothing: the actor had no row
	// (StartCombat was read as a passing fight: the audit of 2026-11-10), and a stage with no faction's change went
	// through as any stage. They are held as a HOSTILE stage is (kHostile, Verdict::kHostileWaits), while the actor is
	// near this player: the maintainer's choice of 2026-11-14. The actor is named by the quest and the alias that hold it
	// (the stage's own quest's mostly; DLC01MQ05's 885 names DLC01Lair's Mechanist), read in the game as the stage is
	// judged (QuestSync's ActorNear). An alias of a quest that isn't running here is empty (Sierra's quest starts with the
	// very stage that turns her), so a row also names what its alias is filled from when that is one actor in every game
	// (fill): the reference it is forced to, or the one of its ref type at its forced location (kReference), or its
	// unique actor's NPC_ (kUnique), followed through another quest's alias it is; while the alias is empty, that actor is
	// looked for instead. A unique actor built from a leveled list (Paladin Brandis, Initiate Clarke, the Mechanist: 36
	// rows) is found by the NPC_ it was placed as, its own being its game's copy of the roll (HostileHold::IsWanted).
	// 172 of the 182 rows have one (a location's ref type counts its placed actors alone: MS16 210's first triggerman is
	// the one ghoul, beside a marker of the same ref type); the other 10 hold only while their alias is filled here: DN092
	// 76's wave raiders and DN001BADTFL 10's raiders (created as the quest runs, so not in the game before) and
	// DLC01Lair's eyebots (filled by its script).
	// From tools/questscan.ps1 -HostileActors (ActorScan in tools/questscan.cs says how the actor is followed; a call
	// some branch of the script can go round has its row too, "[on a branch]": a hold costs a wait). No row: an actor
	// the scan can't follow to one alias (a collection of references: the cannery's robots, Kiddie Kingdom's crowd; a
	// function's parameter: Vault 118's suspects; an array's entry), a developer's quickstart (never shared), and what
	// a faction's kick-out does to its companion (Danse, Gage: HOSTILE's rows and DISMISSES). No row's stage moves the
	// player (tests/HostileHoldTests.cpp). Sorted by file, quest, stage, then the holder and the alias.
	enum class ActorFill : std::uint8_t
	{
		kNone,       // the alias holds its actor only while its quest runs here
		kReference,  // a placed reference
		kUnique,     // the unique actor of an NPC_
	};
	struct HostileActor
	{
		std::uint8_t  file;        // File: the quest's
		std::uint32_t quest;       // form ID in its file
		std::uint16_t stage;
		std::uint8_t  holderFile;  // File: of the quest whose alias holds the actor
		std::uint32_t holder;      // that quest's form ID in its file
		std::uint16_t alias;       // the alias's ID in that quest
		ActorFill     fill = ActorFill::kNone;  // what the alias is filled from, looked for while it is empty here
		std::uint8_t  fillFile = 0;             // File: of the reference or the NPC_
		std::uint32_t fillId = 0;               // its form ID in that file
	};
	inline constexpr HostileActor HOSTILE_ACTORS[] = {
		{ 0, 0x01CB51, 60, 0, 0x01CB51, 0, ActorFill::kUnique, 0, 0x002CD6 },  // MS07a: SetValue Aggression 2 on its DocCrocker (in Fragments:Quests:QF_MS07a_0001CB51.Fragment_Stage_0060_Item_00)
		{ 0, 0x01CB51, 62, 0, 0x01CB51, 0, ActorFill::kUnique, 0, 0x002CD6 },  // SetValue Aggression 2 on its DocCrocker (in Fragments:Quests:QF_MS07a_0001CB51.Fragment_Stage_0062_Item_00)
		{ 0, 0x01D806, 13, 0, 0x01D806, 23, ActorFill::kReference, 0, 0x018D6B },  // DN092: StartCombat on its Ambush_Raider (in Fragments:Quests:QF_DN092_0001D806.Fragment_Stage_0013_Item_00)
		{ 0, 0x01D806, 14, 0, 0x01D806, 23, ActorFill::kReference, 0, 0x018D6B },  // StartCombat on its Ambush_Raider (in Fragments:Quests:QF_DN092_0001D806.Fragment_Stage_0013_Item_00)
		{ 0, 0x01D806, 76, 0, 0x01D806, 10 },  // StartCombat on its WaveRaider01 (in Fragments:Quests:QF_DN092_0001D806.Fragment_Stage_0076_Item_00)
		{ 0, 0x01D806, 76, 0, 0x01D806, 13 },  // StartCombat on its WaveRaider02 (in Fragments:Quests:QF_DN092_0001D806.Fragment_Stage_0076_Item_00)
		{ 0, 0x01D806, 76, 0, 0x01D806, 14 },  // StartCombat on its WaveRaider03 (in Fragments:Quests:QF_DN092_0001D806.Fragment_Stage_0076_Item_00)
		{ 0, 0x01D806, 76, 0, 0x01D806, 16 },  // StartCombat on its RaiderBoss (in Fragments:Quests:QF_DN092_0001D806.Fragment_Stage_0076_Item_00)
		{ 0, 0x01D806, 76, 0, 0x01D806, 26 },  // StartCombat on its WaveRaiderRoofLookout (in Fragments:Quests:QF_DN092_0001D806.Fragment_Stage_0076_Item_00)
		{ 0, 0x01F25E, 12, 0, 0x01F25E, 8, ActorFill::kReference, 0, 0x083AD4 },  // MQ104: SetValue Aggression 2 on its MobsterTaunter (in Fragments:Quests:QF_MQ104_0001F25E.Fragment_Stage_0012_Item_00)
		{ 0, 0x01F25E, 17, 0, 0x01F25E, 8, ActorFill::kReference, 0, 0x083AD4 },  // SetValue Aggression 2 on its MobsterTaunter (in Fragments:Quests:QF_MQ104_0001F25E.Fragment_Stage_0012_Item_00)
		{ 0, 0x01F25E, 52, 0, 0x01F25E, 15, ActorFill::kReference, 0, 0x089E36 },  // SetValue Aggression 2 on its MobsterPatroller (in Fragments:Quests:QF_MQ104_0001F25E.Fragment_Stage_0052_Item_00)
		{ 0, 0x01F25E, 52, 0, 0x01F25E, 20, ActorFill::kReference, 0, 0x0AF001 },  // SetValue Aggression 2 on its MobsterPatroller02 (in Fragments:Quests:QF_MQ104_0001F25E.Fragment_Stage_0052_Item_00)
		{ 0, 0x01F25E, 52, 0, 0x01F25E, 21, ActorFill::kReference, 0, 0x0AF002 },  // SetValue Aggression 2 on its MobsterPatroller03 (in Fragments:Quests:QF_MQ104_0001F25E.Fragment_Stage_0052_Item_00)
		{ 0, 0x01F25E, 56, 0, 0x01F25E, 15, ActorFill::kReference, 0, 0x089E36 },  // SetValue Aggression 2 on its MobsterPatroller (in Fragments:Quests:QF_MQ104_0001F25E.Fragment_Stage_0052_Item_00)
		{ 0, 0x01F25E, 56, 0, 0x01F25E, 20, ActorFill::kReference, 0, 0x0AF001 },  // SetValue Aggression 2 on its MobsterPatroller02 (in Fragments:Quests:QF_MQ104_0001F25E.Fragment_Stage_0052_Item_00)
		{ 0, 0x01F25E, 56, 0, 0x01F25E, 21, ActorFill::kReference, 0, 0x0AF002 },  // SetValue Aggression 2 on its MobsterPatroller03 (in Fragments:Quests:QF_MQ104_0001F25E.Fragment_Stage_0052_Item_00)
		{ 0, 0x01F25E, 88, 0, 0x01F25E, 11, ActorFill::kUnique, 0, 0x083FB4 },  // SetValue Aggression 2 on its SkinnyMalone (in Fragments:Quests:QF_MQ104_0001F25E.Fragment_Stage_0095_Item_00) [on a branch]
		{ 0, 0x01F25E, 88, 0, 0x01F25E, 17, ActorFill::kUnique, 0, 0x0969D9 },  // SetValue Aggression 2 on its MobsterGirl (in Fragments:Quests:QF_MQ104_0001F25E.Fragment_Stage_0096_Item_00) [on a branch]
		{ 0, 0x01F25E, 88, 0, 0x01F25E, 18, ActorFill::kReference, 0, 0x0B21EA },  // SetValue Aggression 2 on its MaloneGuard01 (in Fragments:Quests:QF_MQ104_0001F25E.Fragment_Stage_0095_Item_00) [on a branch]
		{ 0, 0x01F25E, 88, 0, 0x01F25E, 19, ActorFill::kReference, 0, 0x0B21EB },  // SetValue Aggression 2 on its MaloneGuard02 (in Fragments:Quests:QF_MQ104_0001F25E.Fragment_Stage_0095_Item_00) [on a branch]
		{ 0, 0x01F25E, 91, 0, 0x01F25E, 11, ActorFill::kUnique, 0, 0x083FB4 },  // SetValue Aggression 2 on its SkinnyMalone (in Fragments:Quests:QF_MQ104_0001F25E.Fragment_Stage_0095_Item_00) [on a branch]
		{ 0, 0x01F25E, 91, 0, 0x01F25E, 17, ActorFill::kUnique, 0, 0x0969D9 },  // SetValue Aggression 2 on its MobsterGirl (in Fragments:Quests:QF_MQ104_0001F25E.Fragment_Stage_0096_Item_00) [on a branch]
		{ 0, 0x01F25E, 91, 0, 0x01F25E, 18, ActorFill::kReference, 0, 0x0B21EA },  // SetValue Aggression 2 on its MaloneGuard01 (in Fragments:Quests:QF_MQ104_0001F25E.Fragment_Stage_0095_Item_00) [on a branch]
		{ 0, 0x01F25E, 91, 0, 0x01F25E, 19, ActorFill::kReference, 0, 0x0B21EB },  // SetValue Aggression 2 on its MaloneGuard02 (in Fragments:Quests:QF_MQ104_0001F25E.Fragment_Stage_0095_Item_00) [on a branch]
		{ 0, 0x01F25E, 92, 0, 0x01F25E, 11, ActorFill::kUnique, 0, 0x083FB4 },  // SetValue Aggression 2 on its SkinnyMalone (in Fragments:Quests:QF_MQ104_0001F25E.Fragment_Stage_0095_Item_00)
		{ 0, 0x01F25E, 92, 0, 0x01F25E, 18, ActorFill::kReference, 0, 0x0B21EA },  // SetValue Aggression 2 on its MaloneGuard01 (in Fragments:Quests:QF_MQ104_0001F25E.Fragment_Stage_0095_Item_00)
		{ 0, 0x01F25E, 92, 0, 0x01F25E, 19, ActorFill::kReference, 0, 0x0B21EB },  // SetValue Aggression 2 on its MaloneGuard02 (in Fragments:Quests:QF_MQ104_0001F25E.Fragment_Stage_0095_Item_00)
		{ 0, 0x01F25E, 93, 0, 0x01F25E, 11, ActorFill::kUnique, 0, 0x083FB4 },  // SetValue Aggression 2 on its SkinnyMalone (in Fragments:Quests:QF_MQ104_0001F25E.Fragment_Stage_0095_Item_00) [on a branch]
		{ 0, 0x01F25E, 93, 0, 0x01F25E, 17, ActorFill::kUnique, 0, 0x0969D9 },  // SetValue Aggression 2 on its MobsterGirl (in Fragments:Quests:QF_MQ104_0001F25E.Fragment_Stage_0096_Item_00)
		{ 0, 0x01F25E, 93, 0, 0x01F25E, 18, ActorFill::kReference, 0, 0x0B21EA },  // SetValue Aggression 2 on its MaloneGuard01 (in Fragments:Quests:QF_MQ104_0001F25E.Fragment_Stage_0095_Item_00) [on a branch]
		{ 0, 0x01F25E, 93, 0, 0x01F25E, 19, ActorFill::kReference, 0, 0x0B21EB },  // SetValue Aggression 2 on its MaloneGuard02 (in Fragments:Quests:QF_MQ104_0001F25E.Fragment_Stage_0095_Item_00) [on a branch]
		{ 0, 0x01F25E, 94, 0, 0x01F25E, 11, ActorFill::kUnique, 0, 0x083FB4 },  // SetValue Aggression 2 on its SkinnyMalone (in Fragments:Quests:QF_MQ104_0001F25E.Fragment_Stage_0095_Item_00) [on a branch]
		{ 0, 0x01F25E, 94, 0, 0x01F25E, 17, ActorFill::kUnique, 0, 0x0969D9 },  // SetValue Aggression 2 on its MobsterGirl (in Fragments:Quests:QF_MQ104_0001F25E.Fragment_Stage_0096_Item_00) [on a branch]
		{ 0, 0x01F25E, 94, 0, 0x01F25E, 18, ActorFill::kReference, 0, 0x0B21EA },  // SetValue Aggression 2 on its MaloneGuard01 (in Fragments:Quests:QF_MQ104_0001F25E.Fragment_Stage_0095_Item_00) [on a branch]
		{ 0, 0x01F25E, 94, 0, 0x01F25E, 19, ActorFill::kReference, 0, 0x0B21EB },  // SetValue Aggression 2 on its MaloneGuard02 (in Fragments:Quests:QF_MQ104_0001F25E.Fragment_Stage_0095_Item_00) [on a branch]
		{ 0, 0x01F25E, 95, 0, 0x01F25E, 11, ActorFill::kUnique, 0, 0x083FB4 },  // SetValue Aggression 2 on its SkinnyMalone (in Fragments:Quests:QF_MQ104_0001F25E.Fragment_Stage_0095_Item_00)
		{ 0, 0x01F25E, 95, 0, 0x01F25E, 18, ActorFill::kReference, 0, 0x0B21EA },  // SetValue Aggression 2 on its MaloneGuard01 (in Fragments:Quests:QF_MQ104_0001F25E.Fragment_Stage_0095_Item_00)
		{ 0, 0x01F25E, 95, 0, 0x01F25E, 19, ActorFill::kReference, 0, 0x0B21EB },  // SetValue Aggression 2 on its MaloneGuard02 (in Fragments:Quests:QF_MQ104_0001F25E.Fragment_Stage_0095_Item_00)
		{ 0, 0x01F25E, 96, 0, 0x01F25E, 11, ActorFill::kUnique, 0, 0x083FB4 },  // SetValue Aggression 2 on its SkinnyMalone (in Fragments:Quests:QF_MQ104_0001F25E.Fragment_Stage_0095_Item_00) [on a branch]
		{ 0, 0x01F25E, 96, 0, 0x01F25E, 17, ActorFill::kUnique, 0, 0x0969D9 },  // SetValue Aggression 2 on its MobsterGirl (in Fragments:Quests:QF_MQ104_0001F25E.Fragment_Stage_0096_Item_00)
		{ 0, 0x01F25E, 96, 0, 0x01F25E, 18, ActorFill::kReference, 0, 0x0B21EA },  // SetValue Aggression 2 on its MaloneGuard01 (in Fragments:Quests:QF_MQ104_0001F25E.Fragment_Stage_0095_Item_00) [on a branch]
		{ 0, 0x01F25E, 96, 0, 0x01F25E, 19, ActorFill::kReference, 0, 0x0B21EB },  // SetValue Aggression 2 on its MaloneGuard02 (in Fragments:Quests:QF_MQ104_0001F25E.Fragment_Stage_0095_Item_00) [on a branch]
		{ 0, 0x01F25E, 108, 0, 0x01F25E, 11, ActorFill::kUnique, 0, 0x083FB4 },  // SetValue Aggression 2 on its SkinnyMalone (in Fragments:Quests:QF_MQ104_0001F25E.Fragment_Stage_0095_Item_00)
		{ 0, 0x01F25E, 108, 0, 0x01F25E, 18, ActorFill::kReference, 0, 0x0B21EA },  // SetValue Aggression 2 on its MaloneGuard01 (in Fragments:Quests:QF_MQ104_0001F25E.Fragment_Stage_0095_Item_00)
		{ 0, 0x01F25E, 108, 0, 0x01F25E, 19, ActorFill::kReference, 0, 0x0B21EB },  // SetValue Aggression 2 on its MaloneGuard02 (in Fragments:Quests:QF_MQ104_0001F25E.Fragment_Stage_0095_Item_00)
		{ 0, 0x01F25E, 109, 0, 0x01F25E, 11, ActorFill::kUnique, 0, 0x083FB4 },  // SetValue Aggression 2 on its SkinnyMalone (in Fragments:Quests:QF_MQ104_0001F25E.Fragment_Stage_0095_Item_00) [on a branch]
		{ 0, 0x01F25E, 109, 0, 0x01F25E, 17, ActorFill::kUnique, 0, 0x0969D9 },  // SetValue Aggression 2 on its MobsterGirl (in Fragments:Quests:QF_MQ104_0001F25E.Fragment_Stage_0096_Item_00)
		{ 0, 0x01F25E, 109, 0, 0x01F25E, 18, ActorFill::kReference, 0, 0x0B21EA },  // SetValue Aggression 2 on its MaloneGuard01 (in Fragments:Quests:QF_MQ104_0001F25E.Fragment_Stage_0095_Item_00) [on a branch]
		{ 0, 0x01F25E, 109, 0, 0x01F25E, 19, ActorFill::kReference, 0, 0x0B21EB },  // SetValue Aggression 2 on its MaloneGuard02 (in Fragments:Quests:QF_MQ104_0001F25E.Fragment_Stage_0095_Item_00) [on a branch]
		{ 0, 0x01F25E, 110, 0, 0x01F25E, 11, ActorFill::kUnique, 0, 0x083FB4 },  // SetValue Aggression 2 on its SkinnyMalone (in Fragments:Quests:QF_MQ104_0001F25E.Fragment_Stage_0110_Item_00)
		{ 0, 0x01F25E, 110, 0, 0x01F25E, 18, ActorFill::kReference, 0, 0x0B21EA },  // SetValue Aggression 2 on its MaloneGuard01 (in Fragments:Quests:QF_MQ104_0001F25E.Fragment_Stage_0110_Item_00)
		{ 0, 0x01F25E, 110, 0, 0x01F25E, 19, ActorFill::kReference, 0, 0x0B21EB },  // SetValue Aggression 2 on its MaloneGuard02 (in Fragments:Quests:QF_MQ104_0001F25E.Fragment_Stage_0110_Item_00)
		{ 0, 0x02074B, 9000, 0, 0x02074B, 1, ActorFill::kUnique, 0, 0x02074C },  // CZ: StartCombat on its Tommy (in Fragments:Quests:QF_CZ_0002074B.Fragment_Stage_9000_Item_00)
		{ 0, 0x0229E7, 225, 0, 0x0229E7, 2, ActorFill::kReference, 0, 0x0CD46B },  // MQ106: SetValue Aggression 2 on its Synth1 (in Fragments:Quests:QF_MQ106_000229E7.Fragment_Stage_0225_Item_00)
		{ 0, 0x0229E7, 225, 0, 0x0229E7, 4, ActorFill::kReference, 0, 0x0CD46C },  // SetValue Aggression 2 on its Synth2 (in Fragments:Quests:QF_MQ106_000229E7.Fragment_Stage_0225_Item_00)
		{ 0, 0x0229E7, 300, 0, 0x0229E7, 0, ActorFill::kUnique, 0, 0x09BC6C },  // SetValue Aggression 2 on its Kellogg (in Fragments:Quests:QF_MQ106_000229E7.Fragment_Stage_0300_Item_00)
		{ 0, 0x0229E7, 300, 0, 0x0229E7, 2, ActorFill::kReference, 0, 0x0CD46B },  // SetValue Aggression 2 on its Synth1 (in Fragments:Quests:QF_MQ106_000229E7.Fragment_Stage_0300_Item_00)
		{ 0, 0x0229E7, 300, 0, 0x0229E7, 4, ActorFill::kReference, 0, 0x0CD46C },  // SetValue Aggression 2 on its Synth2 (in Fragments:Quests:QF_MQ106_000229E7.Fragment_Stage_0300_Item_00)
		{ 0, 0x0229E7, 900, 0, 0x0229E7, 2, ActorFill::kReference, 0, 0x0CD46B },  // SetValue Aggression 2 on its Synth1 (in Fragments:Quests:QF_MQ106_000229E7.Fragment_Stage_0900_Item_00)
		{ 0, 0x0229E7, 900, 0, 0x0229E7, 4, ActorFill::kReference, 0, 0x0CD46C },  // SetValue Aggression 2 on its Synth2 (in Fragments:Quests:QF_MQ106_000229E7.Fragment_Stage_0900_Item_00)
		{ 0, 0x0229F6, 40, 0, 0x0229F6, 2, ActorFill::kUnique, 0, 0x028DB4 },  // MS01: StartCombat on its Bullet (in Fragments:Quests:QF_MS01_000229F6.Fragment_Stage_0040_Item_00)
		{ 0, 0x0229F7, 10, 0, 0x0229F7, 2, ActorFill::kUnique, 0, 0x0327B6 },  // MS02: StartCombat on its Captain (in Fragments:Quests:QF_MS02_000229F7.Fragment_Stage_0010_Item_00)
		{ 0, 0x0229FE, 234, 0, 0x0229FE, 0, ActorFill::kUnique, 0, 0x0969C6 },  // MS07c: StartCombat on its EddieWinter (in Fragments:Quests:QF_MS07c_000229FE.Fragment_Stage_0234_Item_00)
		{ 0, 0x022A00, 1100, 0, 0x022A00, 46, ActorFill::kReference, 0, 0x0BA515 },  // MS09: StartCombat on its LorenzoRoomRaiderBoss (in Fragments:Quests:QF_MS09_00022A00.Fragment_Stage_1100_Item_00)
		{ 0, 0x022A05, 60, 0, 0x022A05, 5, ActorFill::kUnique, 0, 0x043389 },  // MS14: SetValue Aggression 2 on its Bully (in Fragments:Quests:QF_MS14_00022A05.Fragment_Stage_0060_Item_00)
		{ 0, 0x022A05, 60, 0, 0x022A05, 7, ActorFill::kUnique, 0, 0x0ED665 },  // SetValue Aggression 2 on its Bully2 (in Fragments:Quests:QF_MS14_00022A05.Fragment_Stage_0060_Item_00)
		{ 0, 0x022A07, 210, 0, 0x022A07, 15, ActorFill::kUnique, 0, 0x022616 },  // MS16: AddToFaction pPlayerEnemyFaction on its Fahrenheit (in Fragments:Quests:QF_MS16_00022A07.Fragment_Stage_0210_Item_00)
		{ 0, 0x022A07, 210, 0, 0x022A07, 72, ActorFill::kReference, 0, 0x1C8726 },  // AddToFaction pPlayerEnemyFaction on its FahrenheitTriggerman01 (in Fragments:Quests:QF_MS16_00022A07.Fragment_Stage_0210_Item_00)
		{ 0, 0x022A07, 210, 0, 0x022A07, 73, ActorFill::kReference, 0, 0x1C8725 },  // AddToFaction pPlayerEnemyFaction on its FahrenheitTriggerman02 (in Fragments:Quests:QF_MS16_00022A07.Fragment_Stage_0210_Item_00)
		{ 0, 0x022A07, 220, 0, 0x022A07, 0, ActorFill::kUnique, 0, 0x027684 },  // AddToFaction pPlayerEnemyFaction on its Bobbi (in Fragments:Quests:QF_MS16_00022A07.Fragment_Stage_0220_Item_00)
		{ 0, 0x022A08, 760, 0, 0x022A08, 6, ActorFill::kUnique, 0, 0x039FC5 },  // MS17: AddToFaction pREPlayerEnemy on its HonestDan (in Fragments:Quests:QF_MS17_00022A08.Fragment_Stage_0760_Item_00) [on a branch]
		{ 0, 0x026340, 430, 0, 0x026340, 1, ActorFill::kUnique, 0, 0x03F22D },  // DN121: StartCombat on its Jake (in Fragments:Quests:QF_DN121_00026340.Fragment_Stage_0450_Item_00) [on a branch]
		{ 0, 0x026340, 430, 0, 0x026340, 6, ActorFill::kUnique, 0, 0x131019 },  // SetValue Aggression 2 on its Slag (in Fragments:Quests:QF_DN121_00026340.Fragment_Stage_0450_Item_00) [on a branch]
		{ 0, 0x026340, 450, 0, 0x026340, 1, ActorFill::kUnique, 0, 0x03F22D },  // StartCombat on its Jake (in Fragments:Quests:QF_DN121_00026340.Fragment_Stage_0450_Item_00) [on a branch]
		{ 0, 0x026340, 450, 0, 0x026340, 6, ActorFill::kUnique, 0, 0x131019 },  // SetValue Aggression 2 on its Slag (in Fragments:Quests:QF_DN121_00026340.Fragment_Stage_0450_Item_00)
		{ 0, 0x026AA0, 40, 0, 0x026AA0, 2, ActorFill::kReference, 0, 0x026DB8 },  // DN120: SetValue Aggression 2 on its SynthBoss01 (in Fragments:Quests:QF_DN120_00026AA0.Fragment_Stage_0040_Item_00)
		{ 0, 0x0284BC, 110, 0, 0x0284BC, 1, ActorFill::kReference, 0, 0x028FAD },  // DN015: SetValue Aggression 2 on its robot (in Fragments:Quests:QF_DN015_000284BC.Fragment_Stage_0110_Item_00)
		{ 0, 0x0284BC, 250, 0, 0x0284BC, 0, ActorFill::kReference, 0, 0x028FAF },  // SetValue Aggression 2 on its Director (in Fragments:Quests:QF_DN015_000284BC.Fragment_Stage_0250_Item_00)
		{ 0, 0x033527, 650, 0, 0x033527, 0, ActorFill::kUnique, 0, 0x02A829 },  // V81_03: AddToFaction PlayerEnemyFaction on its Bobby (in Fragments:Quests:QF_V81_03_00033527.Fragment_Stage_0650_Item_00)
		{ 0, 0x03479A, 26, 0, 0x03479A, 5, ActorFill::kReference, 0, 0x0E98E7 },  // DN102: SetValue Aggression 2 on its DN102_AmnesiacEnemy (in Fragments:Quests:QF_DN102_0003479A.Fragment_Stage_0027_Item_00) [on a branch]
		{ 0, 0x03479A, 27, 0, 0x03479A, 5, ActorFill::kReference, 0, 0x0E98E7 },  // SetValue Aggression 2 on its DN102_AmnesiacEnemy (in Fragments:Quests:QF_DN102_0003479A.Fragment_Stage_0027_Item_00)
		{ 0, 0x043A4A, 10, 0, 0x043A4A, 35 },  // DN001BADTFL: SetValue Aggression 2 on its BADTFLRaider01 (in Fragments:Quests:QF_DN001BADTFL_00043A4A.Fragment_Stage_0010_Item_00)
		{ 0, 0x043A4A, 10, 0, 0x043A4A, 36 },  // SetValue Aggression 2 on its BADTFLRaider02 (in Fragments:Quests:QF_DN001BADTFL_00043A4A.Fragment_Stage_0010_Item_00)
		{ 0, 0x04402C, 255, 0, 0x04402C, 4, ActorFill::kUnique, 0, 0x0B26EE },  // BoSM02: StartCombat on its BoSClarke (in Fragments:Quests:QF_BoSM02_0004402C.Fragment_Stage_0380_Item_00)
		{ 0, 0x04402C, 256, 0, 0x04402C, 4, ActorFill::kUnique, 0, 0x0B26EE },  // StartCombat on its BoSClarke (in Fragments:Quests:QF_BoSM02_0004402C.Fragment_Stage_0380_Item_00)
		{ 0, 0x04402C, 280, 0, 0x04402C, 4, ActorFill::kUnique, 0, 0x0B26EE },  // StartCombat on its BoSClarke (in Fragments:Quests:QF_BoSM02_0004402C.Fragment_Stage_0380_Item_00) [on a branch]
		{ 0, 0x04402C, 380, 0, 0x04402C, 4, ActorFill::kUnique, 0, 0x0B26EE },  // StartCombat on its BoSClarke (in Fragments:Quests:QF_BoSM02_0004402C.Fragment_Stage_0380_Item_00)
		{ 0, 0x0457C6, 250, 0, 0x0457C6, 1, ActorFill::kUnique, 0, 0x0226E2 },  // MS13FindPhoto: StartCombat on its Marowski (in Fragments:Quests:QF_MS13FindPhoto_000457C6.Fragment_Stage_0250_Item_00)
		{ 0, 0x0498B5, 60, 0, 0x0498B5, 3, ActorFill::kUnique, 0, 0x03F238 },  // InstM01_OLD: StartCombat on its Bill (in Fragments:Quests:QF_InstM01_OLD_000498B5.Fragment_Stage_0060_Item_00)
		{ 0, 0x04AD05, 8, 0, 0x04AD05, 18, ActorFill::kReference, 0, 0x177F1B },  // DN101: SetValue Aggression 2 on its IntroRaider01 (in Fragments:Quests:QF_DN101_0004AD05.Fragment_Stage_0008_Item_00)
		{ 0, 0x04AD05, 8, 0, 0x04AD05, 19, ActorFill::kReference, 0, 0x177F1C },  // SetValue Aggression 2 on its IntroRaider02 (in Fragments:Quests:QF_DN101_0004AD05.Fragment_Stage_0008_Item_00)
		{ 0, 0x064C66, 200, 0, 0x064C66, 1, ActorFill::kUnique, 0, 0x04EFEC },  // DN009_MQ205: SetValue Aggression 2 on its courser (in Fragments:Quests:QF_DN009_MQ205_00064C66.Fragment_Stage_0200_Item_00) [on a branch]
		{ 0, 0x08C106, 210, 0, 0x08C106, 13, ActorFill::kUnique, 0, 0x002F00 },  // MS13CookeDies: StartCombat on its Colette (in Fragments:Quests:QF_MS13CookeDies_0008C106.Fragment_Stage_0210_Item_00)
		{ 0, 0x08FCED, 500, 0, 0x08FCED, 0, ActorFill::kUnique, 0, 0x0219B0 },  // DN036: SetValue Aggression 2 on its Phyllis (in Fragments:Quests:QF_DN036_New_0008FCED.Fragment_Stage_0500_Item_00)
		{ 0, 0x0986C7, 60, 0, 0x0986C7, 3, ActorFill::kUnique, 0, 0x03F238 },  // InstM01: SetValue Aggression 2 on its Bill (in Fragments:Quests:QF_InstM01_000986C7.Fragment_Stage_0060_Item_00)
		{ 0, 0x0A8257, 750, 0, 0x0A8257, 24, ActorFill::kUnique, 0, 0x1128A4 },  // InstM02: AddToFaction PlayerEnemyFaction on its Eve (in Fragments:Quests:QF_InstM02_000A8257.Fragment_Stage_0750_Item_00)
		{ 0, 0x0A8258, 91, 0, 0x0A8258, 4, ActorFill::kUnique, 0, 0x0EF222 },  // Inst302: StartCombat on its X418 (in Fragments:Quests:QF_Inst302_000A8258.Fragment_Stage_0091_Item_00)
		{ 0, 0x0AE51C, 178, 0, 0x0AE51C, 6, ActorFill::kUnique, 0, 0x0B2FD7 },  // BoS301: StartCombat on its BoS301ChildofAtom (in Fragments:Quests:QF_BoS301_000AE51C.Fragment_Stage_0178_Item_00)
		{ 0, 0x0AE51C, 178, 0, 0x0AE51C, 15, ActorFill::kReference, 0, 0x144026 },  // StartCombat on its BoS301BossTurret (in Fragments:Quests:QF_BoS301_000AE51C.Fragment_Stage_0178_Item_00)
		{ 0, 0x0AE51C, 178, 0, 0x0AE51C, 16, ActorFill::kReference, 0, 0x144049 },  // StartCombat on its BoS301BossRobot (in Fragments:Quests:QF_BoS301_000AE51C.Fragment_Stage_0178_Item_00)
		{ 0, 0x0B1D79, 139, 0, 0x0B1D79, 0, ActorFill::kUnique, 0, 0x0B1DAF },  // BoSM01: StartCombat on its BoSPaladinBrandis (in Fragments:Quests:QF_BoSM01_000B1D79.Fragment_Stage_0140_Item_00)
		{ 0, 0x0B1D79, 140, 0, 0x0B1D79, 0, ActorFill::kUnique, 0, 0x0B1DAF },  // StartCombat on its BoSPaladinBrandis (in Fragments:Quests:QF_BoSM01_000B1D79.Fragment_Stage_0140_Item_00)
		{ 0, 0x0E1AC1, 20, 0, 0x0E1AC1, 0, ActorFill::kReference, 0, 0x0E1ADE },  // DialogueGoodneighborWarehouse02: SetValue Aggression 2 on its Mobster01 (in Fragments:Quests:QF_DialogueGoodneighborWareh_000E1AC1.Fragment_Stage_0020_Item_00)
		{ 0, 0x0E2058, 40, 0, 0x0E2058, 3, ActorFill::kReference, 0, 0x0E3747 },  // Inst301: AddToFaction Inst301PlayerEnemyFaction on its SynthBoss (in Fragments:Quests:QF_Inst301_000E2058.Fragment_Stage_0040_Item_00)
		{ 0, 0x0E2058, 40, 0, 0x0E2058, 5, ActorFill::kReference, 0, 0x0E3749 },  // AddToFaction Inst301PlayerEnemyFaction on its Guard1 (in Fragments:Quests:QF_Inst301_000E2058.Fragment_Stage_0040_Item_00)
		{ 0, 0x0E2058, 40, 0, 0x0E2058, 6, ActorFill::kReference, 0, 0x0E374A },  // AddToFaction Inst301PlayerEnemyFaction on its Guard2 (in Fragments:Quests:QF_Inst301_000E2058.Fragment_Stage_0040_Item_00)
		{ 0, 0x0E2058, 50, 0, 0x0E2058, 5, ActorFill::kReference, 0, 0x0E3749 },  // AddToFaction Inst301PlayerEnemyFaction on its Guard1 (in Fragments:Quests:QF_Inst301_000E2058.Fragment_Stage_0050_Item_00)
		{ 0, 0x0E2058, 50, 0, 0x0E2058, 6, ActorFill::kReference, 0, 0x0E374A },  // AddToFaction Inst301PlayerEnemyFaction on its Guard2 (in Fragments:Quests:QF_Inst301_000E2058.Fragment_Stage_0050_Item_00)
		{ 0, 0x102255, 15, 0, 0x102255, 0, ActorFill::kReference, 0, 0x0AEFBC },  // DialogueVault114: SetValue Aggression 2 on its TriggermanHuman01 (in Fragments:Quests:QF_DialogueVault114_00102255.Fragment_Stage_0015_Item_00)
		{ 0, 0x102255, 15, 0, 0x102255, 2, ActorFill::kReference, 0, 0x0AEFBF },  // SetValue Aggression 2 on its TriggermanGhoul01 (in Fragments:Quests:QF_DialogueVault114_00102255.Fragment_Stage_0015_Item_00)
		{ 0, 0x102255, 15, 0, 0x102255, 9, ActorFill::kReference, 0, 0x0AEFC1 },  // SetValue Aggression 2 on its TriggermanHuman01B (in Fragments:Quests:QF_DialogueVault114_00102255.Fragment_Stage_0015_Item_00)
		{ 0, 0x102255, 15, 0, 0x102255, 10, ActorFill::kReference, 0, 0x204AA3 },  // SetValue Aggression 2 on its TriggermanGhoul01B (in Fragments:Quests:QF_DialogueVault114_00102255.Fragment_Stage_0015_Item_00)
		{ 0, 0x102255, 25, 0, 0x102255, 7, ActorFill::kReference, 0, 0x0AEFDF },  // SetValue Aggression 2 on its TriggermanInsideVault (in Fragments:Quests:QF_DialogueVault114_00102255.Fragment_Stage_0025_Item_00)
		{ 0, 0x102255, 35, 0, 0x102255, 5, ActorFill::kReference, 0, 0x1027A2 },  // SetValue Aggression 2 on its TriggermanHuman03 (in Fragments:Quests:QF_DialogueVault114_00102255.Fragment_Stage_0035_Item_00)
		{ 0, 0x102255, 35, 0, 0x102255, 6, ActorFill::kReference, 0, 0x1027A3 },  // SetValue Aggression 2 on its TriggermanGhoul03 (in Fragments:Quests:QF_DialogueVault114_00102255.Fragment_Stage_0035_Item_00)
		{ 0, 0x102255, 35, 0, 0x102255, 8, ActorFill::kReference, 0, 0x0AEFFE },  // SetValue Aggression 2 on its TriggermanGhoulMeleeRestrict (in Fragments:Quests:QF_DialogueVault114_00102255.Fragment_Stage_0035_Item_00)
		{ 0, 0x1069A9, 75, 0, 0x1069A9, 1, ActorFill::kUnique, 0, 0x106A04 },  // DialogueDrumlinDiner: AddToFaction PlayerEnemyFaction on its Wolfgang (in Fragments:Quests:QF_DialogueDrumlinDiner_001069A9.Fragment_Stage_0100_Item_00)
		{ 0, 0x1069A9, 75, 0, 0x1069A9, 2, ActorFill::kUnique, 0, 0x106A08 },  // AddToFaction PlayerEnemyFaction on its Simone (in Fragments:Quests:QF_DialogueDrumlinDiner_001069A9.Fragment_Stage_0100_Item_00)
		{ 0, 0x1069A9, 80, 0, 0x1069A9, 0, ActorFill::kUnique, 0, 0x1069FC },  // AddToFaction PlayerEnemyFaction on its Trudy (in Fragments:Quests:QF_DialogueDrumlinDiner_001069A9.Fragment_Stage_0200_Item_00)
		{ 0, 0x1069A9, 80, 0, 0x1069A9, 3, ActorFill::kUnique, 0, 0x1069FE },  // AddToFaction PlayerEnemyFaction on its Patrick (in Fragments:Quests:QF_DialogueDrumlinDiner_001069A9.Fragment_Stage_0200_Item_00)
		{ 0, 0x1069A9, 100, 0, 0x1069A9, 1, ActorFill::kUnique, 0, 0x106A04 },  // AddToFaction PlayerEnemyFaction on its Wolfgang (in Fragments:Quests:QF_DialogueDrumlinDiner_001069A9.Fragment_Stage_0100_Item_00)
		{ 0, 0x1069A9, 100, 0, 0x1069A9, 2, ActorFill::kUnique, 0, 0x106A08 },  // AddToFaction PlayerEnemyFaction on its Simone (in Fragments:Quests:QF_DialogueDrumlinDiner_001069A9.Fragment_Stage_0100_Item_00)
		{ 0, 0x1069A9, 200, 0, 0x1069A9, 0, ActorFill::kUnique, 0, 0x1069FC },  // AddToFaction PlayerEnemyFaction on its Trudy (in Fragments:Quests:QF_DialogueDrumlinDiner_001069A9.Fragment_Stage_0200_Item_00)
		{ 0, 0x1069A9, 200, 0, 0x1069A9, 3, ActorFill::kUnique, 0, 0x1069FE },  // AddToFaction PlayerEnemyFaction on its Patrick (in Fragments:Quests:QF_DialogueDrumlinDiner_001069A9.Fragment_Stage_0200_Item_00)
		{ 0, 0x1069A9, 300, 0, 0x1069A9, 1, ActorFill::kUnique, 0, 0x106A04 },  // AddToFaction PlayerEnemyFaction on its Wolfgang (in Fragments:Quests:QF_DialogueDrumlinDiner_001069A9.Fragment_Stage_0100_Item_00)
		{ 0, 0x1069A9, 300, 0, 0x1069A9, 2, ActorFill::kUnique, 0, 0x106A08 },  // AddToFaction PlayerEnemyFaction on its Simone (in Fragments:Quests:QF_DialogueDrumlinDiner_001069A9.Fragment_Stage_0100_Item_00)
		{ 0, 0x1069A9, 310, 0, 0x1069A9, 1, ActorFill::kUnique, 0, 0x106A04 },  // AddToFaction PlayerEnemyFaction on its Wolfgang (in Fragments:Quests:QF_DialogueDrumlinDiner_001069A9.Fragment_Stage_0100_Item_00)
		{ 0, 0x1069A9, 310, 0, 0x1069A9, 2, ActorFill::kUnique, 0, 0x106A08 },  // AddToFaction PlayerEnemyFaction on its Simone (in Fragments:Quests:QF_DialogueDrumlinDiner_001069A9.Fragment_Stage_0100_Item_00)
		{ 0, 0x1069A9, 400, 0, 0x1069A9, 0, ActorFill::kUnique, 0, 0x1069FC },  // AddToFaction PlayerEnemyFaction on its Trudy (in Fragments:Quests:QF_DialogueDrumlinDiner_001069A9.Fragment_Stage_0200_Item_00)
		{ 0, 0x1069A9, 400, 0, 0x1069A9, 3, ActorFill::kUnique, 0, 0x1069FE },  // AddToFaction PlayerEnemyFaction on its Patrick (in Fragments:Quests:QF_DialogueDrumlinDiner_001069A9.Fragment_Stage_0200_Item_00)
		{ 0, 0x1069A9, 410, 0, 0x1069A9, 0, ActorFill::kUnique, 0, 0x1069FC },  // AddToFaction PlayerEnemyFaction on its Trudy (in Fragments:Quests:QF_DialogueDrumlinDiner_001069A9.Fragment_Stage_0200_Item_00)
		{ 0, 0x1069A9, 410, 0, 0x1069A9, 3, ActorFill::kUnique, 0, 0x1069FE },  // AddToFaction PlayerEnemyFaction on its Patrick (in Fragments:Quests:QF_DialogueDrumlinDiner_001069A9.Fragment_Stage_0200_Item_00)
		{ 0, 0x1323AB, 30, 0, 0x1323AB, 14, ActorFill::kReference, 0, 0x09BD39 },  // FFGoodneighbor07: StartCombat on its BobbiTurretA (in Fragments:Quests:QF_FFGoodneighbor07_001323AB.Fragment_Stage_0030_Item_00)
		{ 0, 0x1323AB, 30, 0, 0x1323AB, 15, ActorFill::kReference, 0, 0x09BD2F },  // StartCombat on its BobbiTurretB (in Fragments:Quests:QF_FFGoodneighbor07_001323AB.Fragment_Stage_0030_Item_00)
		{ 0, 0x14B717, 280, 0, 0x14B717, 2, ActorFill::kReference, 0, 0x164494 },  // MS05B: StartCombat on its PoppaDeathclaw (in Fragments:Quests:QF_MS05B_0014B717.Fragment_Stage_0280_Item_00)
		{ 0, 0x14B717, 495, 0, 0x14B717, 2, ActorFill::kReference, 0, 0x164494 },  // StartCombat on its PoppaDeathclaw (in Fragments:Quests:QF_MS05B_0014B717.Fragment_Stage_0280_Item_00)
		{ 0, 0x168550, 20, 0, 0x168550, 0, ActorFill::kReference, 0, 0x164494 },  // MS05BPostQuest: StartCombat on its PoppaDeathchlaw (in Fragments:Quests:QF_MS05BPostQuest_00168550.Fragment_Stage_0020_Item_00)
		{ 0, 0x168550, 30, 0, 0x168550, 0, ActorFill::kReference, 0, 0x164494 },  // StartCombat on its PoppaDeathchlaw (in Fragments:Quests:QF_MS05BPostQuest_00168550.Fragment_Stage_0020_Item_00) [on a branch]
		{ 0, 0x1764DF, 150, 0, 0x1764DF, 3, ActorFill::kUnique, 0, 0x002F08 },  // FFDiamondCity10: AddToFaction PlayerEnemyFaction on its MayorMcDonough (in Fragments:Quests:QF_FFDiamondCity10_001764DF.Fragment_Stage_0150_Item_00)
		{ 0, 0x1764DF, 170, 0, 0x1764DF, 3, ActorFill::kUnique, 0, 0x002F08 },  // AddToFaction PlayerEnemyFaction on its MayorMcDonough (in Fragments:Quests:QF_FFDiamondCity10_001764DF.Fragment_Stage_0150_Item_00)
		{ 1, 0x001B43, 800, 1, 0x001B43, 21, ActorFill::kUnique, 1, 0x005C9B },  // DLC03MQ05: AddToFaction pPlayerEnemyFaction on its Brooks (in DLC03:Fragments:Quests:QF_DLC03MQ05_01001B43.Fragment_Stage_0800_Item_00)
		{ 1, 0x004C8F, 10, 1, 0x004C8F, 2, ActorFill::kUnique, 1, 0x004D03 },  // DLC03CoA_DialogueNucleusEntrance: StartCombat on its CoAMale (in DLC03:Fragments:Quests:QF_DLC03CoA_DialogueNucleusE_01004C8F.Fragment_Stage_0050_Item_00) [on a branch]
		{ 1, 0x004C8F, 50, 1, 0x004C8F, 2, ActorFill::kUnique, 1, 0x004D03 },  // StartCombat on its CoAMale (in DLC03:Fragments:Quests:QF_DLC03CoA_DialogueNucleusE_01004C8F.Fragment_Stage_0050_Item_00) [on a branch]
		{ 1, 0x00AEC3, 210, 1, 0x00AEC3, 9, ActorFill::kUnique, 1, 0x049CB8 },  // DLC03FarHarborS02: AddToFaction pPlayerEnemyFaction on its Malcolm (in DLC03:Fragments:Quests:QF_DLC03FarHarborS02_0100AEC3.Fragment_Stage_0210_Item_00)
		{ 1, 0x01536F, 405, 1, 0x01536F, 5, ActorFill::kReference, 1, 0x015664 },  // DLC03AcadiaM01: AddToFaction PlayerEnemyFaction on its SceneTrapper1 (in DLC03:Fragments:Quests:QF_DLC03AcadiaM01_0101536F.Fragment_Stage_0405_Item_00)
		{ 1, 0x01536F, 405, 1, 0x01536F, 6, ActorFill::kReference, 1, 0x015663 },  // AddToFaction PlayerEnemyFaction on its SceneTrapper2 (in DLC03:Fragments:Quests:QF_DLC03AcadiaM01_0101536F.Fragment_Stage_0405_Item_00)
		{ 1, 0x01536F, 405, 1, 0x01536F, 13, ActorFill::kReference, 1, 0x0269DE },  // AddToFaction PlayerEnemyFaction on its TrapperBoss (in DLC03:Fragments:Quests:QF_DLC03AcadiaM01_0101536F.Fragment_Stage_0405_Item_00)
		{ 1, 0x01536F, 1000, 1, 0x01536F, 5, ActorFill::kReference, 1, 0x015664 },  // SetValue Aggression 2 on its SceneTrapper1 (in DLC03:Fragments:Quests:QF_DLC03AcadiaM01_0101536F.Fragment_Stage_1000_Item_00)
		{ 1, 0x01536F, 1000, 1, 0x01536F, 6, ActorFill::kReference, 1, 0x015663 },  // SetValue Aggression 2 on its SceneTrapper2 (in DLC03:Fragments:Quests:QF_DLC03AcadiaM01_0101536F.Fragment_Stage_1000_Item_00)
		{ 1, 0x01536F, 1000, 1, 0x01536F, 13, ActorFill::kReference, 1, 0x0269DE },  // SetValue Aggression 2 on its TrapperBoss (in DLC03:Fragments:Quests:QF_DLC03AcadiaM01_0101536F.Fragment_Stage_1000_Item_00)
		{ 1, 0x01B0AF, 520, 1, 0x01B0AF, 8, ActorFill::kUnique, 1, 0x01B0BF },  // DLC03AtomM02: AddToFaction PlayerEnemyFaction on its Gwyneth (in DLC03:Fragments:Quests:QF_DLC03AtomM02_0101B0AF.Fragment_Stage_0520_Item_00)
		{ 1, 0x02127F, 95, 1, 0x02127F, 0, ActorFill::kUnique, 1, 0x004464 },  // DLC03MQ06a: StartCombat on its HighConfessor (in DLC03:Fragments:Quests:QF_DLC03MQ06a_0102127F.Fragment_Stage_0095_Item_00)
		{ 1, 0x02C687, 8, 1, 0x02C687, 0, ActorFill::kUnique, 1, 0x01C5D1 },  // DLC03_ADV017: StartCombat on its Erikson (in DLC03:Fragments:Quests:QF_DLC03_ADV017_0102C687.Fragment_Stage_0008_Item_00)
		{ 1, 0x054214, 500, 1, 0x054214, 2, ActorFill::kReference, 1, 0x01F363 },  // DLC03_ADV08: SetValue Aggression 3 on its Grun (in DLC03:Fragments:Quests:QF_DLC03_ADV08_01054214.Fragment_Stage_0500_Item_00)
		{ 2, 0x0008BB, 290, 2, 0x0008BB, 22 },  // DLC01Lair: SetValue Aggression 2 on its DLC01Lair_MechanistEyebot01 (in DLC01:Fragments:Quests:QF_DLC01Lair_010008BB.Fragment_Stage_0290_Item_00)
		{ 2, 0x0008BB, 410, 2, 0x0008BB, 40 },  // SetValue Aggression 2 on its DLC01Lair_MechanistEyebot02 (in DLC01:Fragments:Quests:QF_DLC01Lair_010008BB.Fragment_Stage_0410_Item_00)
		{ 2, 0x0008BB, 490, 2, 0x0008BB, 41 },  // SetValue Aggression 2 on its DLC01Lair_MechanistEyebot03 (in DLC01:Fragments:Quests:QF_DLC01Lair_010008BB.Fragment_Stage_0490_Item_00)
		{ 2, 0x0008BB, 1350, 2, 0x0008BB, 3, ActorFill::kUnique, 2, 0x0008B2 },  // StartCombat on its Mechanist (in DLC01:Fragments:Quests:QF_DLC01Lair_010008BB.Fragment_Stage_1400_Item_00) [on a branch]
		{ 2, 0x0008BB, 1350, 2, 0x0008BB, 4, ActorFill::kUnique, 2, 0x001DAC },  // StartCombat on its Sparks (in DLC01:Fragments:Quests:QF_DLC01Lair_010008BB.Fragment_Stage_1400_Item_00) [on a branch]
		{ 2, 0x0008BB, 1400, 2, 0x0008BB, 3, ActorFill::kUnique, 2, 0x0008B2 },  // StartCombat on its Mechanist (in DLC01:Fragments:Quests:QF_DLC01Lair_010008BB.Fragment_Stage_1400_Item_00)
		{ 2, 0x0008BB, 1400, 2, 0x0008BB, 4, ActorFill::kUnique, 2, 0x001DAC },  // StartCombat on its Sparks (in DLC01:Fragments:Quests:QF_DLC01Lair_010008BB.Fragment_Stage_1400_Item_00)
		{ 2, 0x0010F5, 885, 2, 0x0008BB, 3, ActorFill::kUnique, 2, 0x0008B2 },  // DLC01MQ05: StartCombat on DLC01Lair's Mechanist (in DLC01:Fragments:Quests:QF_DLC01Lair_010008BB.Fragment_Stage_1400_Item_00) [on a branch]
		{ 2, 0x0010F5, 885, 2, 0x0008BB, 4, ActorFill::kUnique, 2, 0x001DAC },  // StartCombat on DLC01Lair's Sparks (in DLC01:Fragments:Quests:QF_DLC01Lair_010008BB.Fragment_Stage_1400_Item_00) [on a branch]
		{ 2, 0x0010F5, 890, 2, 0x0008BB, 3, ActorFill::kUnique, 2, 0x0008B2 },  // StartCombat on DLC01Lair's Mechanist (in DLC01:Fragments:Quests:QF_DLC01Lair_010008BB.Fragment_Stage_1400_Item_00) [on a branch]
		{ 2, 0x0010F5, 890, 2, 0x0008BB, 4, ActorFill::kUnique, 2, 0x001DAC },  // StartCombat on DLC01Lair's Sparks (in DLC01:Fragments:Quests:QF_DLC01Lair_010008BB.Fragment_Stage_1400_Item_00) [on a branch]
		{ 3, 0x000800, 347, 3, 0x000800, 2, ActorFill::kUnique, 3, 0x007D59 },  // DLC04MQ00: StartCombat on its Harvey (in DLC04:Fragments:Quests:QF_DLC04MQ00_01000800.Fragment_Stage_0347_Item_00)
		{ 3, 0x000808, 50, 3, 0x000808, 1, ActorFill::kUnique, 3, 0x0145DC },  // DLC04Grandchester: StartCombat on its Protectron (in DLC04:Fragments:Quests:QF_DLC04MS03_01000808.Fragment_Stage_0050_Item_00)
		{ 3, 0x0243A5, 200, 3, 0x0243A5, 0, ActorFill::kUnique, 3, 0x007D59 },  // DLC04DialogueHarvey: StartCombat on its DLC04Harvey (in DLC04:Fragments:Quests:QF_DLC04DialogueHarvey_010243A5.Fragment_Stage_0200_Item_00)
		{ 3, 0x0260E2, 195, 3, 0x0260E2, 1, ActorFill::kUnique, 3, 0x0337CA },  // DLC04SafariAdventureQuest: StartCombat on its CitoAlias (in DLC04:Fragments:Quests:QF_DLC04SafariAdventureQuest_010260E2.Fragment_Stage_0195_Item_00)
		{ 3, 0x0295C8, 11, 3, 0x0295C8, 11, ActorFill::kReference, 3, 0x026FFC },  // DLC04GZBattlezone: SetValue Aggression 3 on its RepairShop_SentryBot (in DLC04:Fragments:Quests:QF_DLC04GZBattlezone_010295C8.Fragment_Stage_0011_Item_00)
		{ 3, 0x035790, 10, 3, 0x035790, 0, ActorFill::kUnique, 3, 0x013A43 },  // DLC04MS01SierraAttacks: AddToFaction PlayerEnemyFaction on its Sierra (in DLC04:Fragments:Quests:QF_DLC04MS01SierraAttacks_01035790.Fragment_Stage_0010_Item_00)
		{ 3, 0x03684F, 130, 3, 0x03684F, 11, ActorFill::kReference, 3, 0x03E5A1 },  // DLC04_KiddieKingdomMain: SetValue Aggression 2 on its TunnelGhoul (in DLC04:Fragments:Quests:QF_DLC04_KiddieKingdomMain_0103684F.Fragment_Stage_0130_Item_00)
		{ 3, 0x03684F, 570, 3, 0x03684F, 2, ActorFill::kUnique, 3, 0x01763B },  // StartCombat on its Oswald (in DLC04:DLC04KiddieKingdomMainQuestScript.MakeCrowdGhoulsHostile)
		{ 3, 0x03684F, 590, 3, 0x03684F, 2, ActorFill::kUnique, 3, 0x01763B },  // StartCombat on its Oswald (in DLC04:DLC04KiddieKingdomMainQuestScript.MakeCrowdGhoulsHostile)
		{ 3, 0x03684F, 600, 3, 0x03684F, 2, ActorFill::kUnique, 3, 0x01763B },  // StartCombat on its Oswald (in DLC04:DLC04KiddieKingdomMainQuestScript.MakeCrowdGhoulsHostile)
		{ 3, 0x03684F, 740, 3, 0x03684F, 2, ActorFill::kUnique, 3, 0x01763B },  // SetValue Aggression 2 on its Oswald (in DLC04:DLC04KiddieKingdomMainQuestScript.StartFight)
		{ 3, 0x0431AB, 700, 3, 0x0431AB, 3, ActorFill::kUnique, 3, 0x0431BD },  // DLC04DryRockGulch: AddToFaction PlayerEnemyFaction on its Sheriff01 (in DLC04:Fragments:Quests:QF_DLC04DryRockGulch_010431AB.Fragment_Stage_0700_Item_00)
		{ 3, 0x0431AB, 700, 3, 0x0431AB, 4, ActorFill::kUnique, 3, 0x0431BE },  // AddToFaction PlayerEnemyFaction on its Sheriff02 (in DLC04:Fragments:Quests:QF_DLC04DryRockGulch_010431AB.Fragment_Stage_0700_Item_00)
		{ 3, 0x0431AB, 700, 3, 0x0431AB, 5, ActorFill::kUnique, 3, 0x00D882 },  // AddToFaction PlayerEnemyFaction on its OneEyedIKe (in DLC04:Fragments:Quests:QF_DLC04DryRockGulch_010431AB.Fragment_Stage_0700_Item_00)
		{ 3, 0x0431AB, 700, 3, 0x0431AB, 6, ActorFill::kUnique, 3, 0x00D883 },  // AddToFaction PlayerEnemyFaction on its TheGiddyupKid (in DLC04:Fragments:Quests:QF_DLC04DryRockGulch_010431AB.Fragment_Stage_0700_Item_00)
		{ 3, 0x0431AB, 700, 3, 0x0431AB, 7, ActorFill::kUnique, 3, 0x00D884 },  // AddToFaction PlayerEnemyFaction on its DocPhosphate (in DLC04:Fragments:Quests:QF_DLC04DryRockGulch_010431AB.Fragment_Stage_0700_Item_00)
	};

	// The HOSTILE_ACTORS rows of a stage (none: it turns no actor on the player by itself), in order.
	inline std::span<const HostileActor> HostileActorsOf(File a_file, std::uint32_t a_quest, std::uint16_t a_stage)
	{
		const auto key = std::tuple{ static_cast<std::uint8_t>(a_file), a_quest, a_stage };
		const auto [first, last] = std::ranges::equal_range(HOSTILE_ACTORS, key, {}, [](const HostileActor& a_row) { return std::tuple{ a_row.file, a_row.quest, a_row.stage }; });
		return { first, last };
	}

	// The HOSTILE_ACTORS rows a stage is judged by: its own, and when it starts its quest here, its quest's start-up
	// stages' first (a_startUps, as HostileRows merges HOSTILE's). An actor two of them name is listed once.
	inline std::vector<HostileActor> HostileActorRows(File a_file, std::uint32_t a_quest, std::uint16_t a_stage, std::span<const std::uint16_t> a_startUps)
	{
		std::vector<HostileActor> rows;
		const auto add = [&](std::uint16_t a_of) {
			for (const auto& row : HostileActorsOf(a_file, a_quest, a_of)) {
				if (std::ranges::none_of(rows, [&](const HostileActor& a_have) { return a_have.holderFile == row.holderFile && a_have.holder == row.holder && a_have.alias == row.alias; })) {
					rows.push_back(row);
				}
			}
		};
		for (const auto startUp : a_startUps) {
			if (startUp != a_stage) {
				add(startUp);
			}
		}
		add(a_stage);
		return rows;
	}

	// Whether a stage with HOSTILE_ACTORS rows and these flags (its RULES row's, merged with its start-up's when it
	// starts its quest; 0: none) is kHostile for them, and so held while one of the actors is near: any but a stage
	// that moves the player and is no bridge. That one is set only beside the friend who did it (no hold is asked
	// there) or not at all, and without the stage nothing can turn its actor here (kHostileOnly makes a faction's call,
	// and an actor has none): kHostile would only change what its skip says. No row's own stage is one today.
	[[nodiscard]] inline constexpr bool ActorsHold(std::uint8_t a_flags)
	{
		return !(a_flags & kMoves) || (a_flags & kBridge);
	}

	// The two stages that move the player (kMoves, no kBridge) and are HOSTILE's as a faction's kick-out: not gone with
	// the friend (Verdict::kHostileOnly), the kick-out itself is run here in place of the row's bare call, since the kick-out
	// moves nobody and everything else it does (the faction's quests failed, the player out of the faction, its companion
	// dismissed, fast travel to its base refused) belongs here as much as the hostility. Read off the game's scripts
	// (tools/questscan.cs's reader; the maintainer's rule 2026-11-11, the review of the hold):
	//  - InstMassFusion 30 (Mass Fusion for the Institute) sets BoSKickOut 20, whose fragment is BoSKickOutScript.KickOut():
	//    PlayerBoS_KickedOut, RemoveFromFaction, SetPlayerEnemy and SetEnemy on the Brotherhood, MQ00's helper, the airport
	//    workshop unowned, the Prydwen's fast travel off, the Brotherhood's quests failed (355), Danse: COMDanse 91 and
	//    affinity -5000 when he has been a companion, else into PlayerEnemyFaction, and the kick-out message. No MoveTo and
	//    no test of where the player is: the stage's own teleport to Mass Fusion's roof is InstMassFusion 30's, not the
	//    kick-out's. So BoSKickOut 20 is run here, and InstMassFusion 30 is not.
	//  - InstKickOut 100 is the teleport out of the Institute (TeleportPlayerOutSpell, Wait 4, MoveTo the exterior marker,
	//    unconditional), which the game sets only for a player inside, after the kick-out proper: the quest's start-up
	//    stage 0, InstKickOutQuestScript.Kickout(player's location): the Institute's quests failed (1500), ComX688 91 and
	//    affinity -5000 for X6-88, RemoveFromFaction, SetEnemy on the Institute, the message; then by where the player is:
	//    inside, stage 20 (leave; the relay out sets 100), outside, stage 10 with the map marker, the relay door locked and
	//    MQ00's helper. So the quest is started here (its stage 0 judges this player's place itself) and 100 is not set;
	//    a quest already started or run here was kicked out here already, and nothing is done.
	// Mass Fusion's DN084 1-9 and BoS303 1-2, Inst307Fight's 0-8 and Rockets' Red Glare's RR304 20, 25 and 30 reach a
	// kick-out too (DN084 2, 4, 6 and 8 BoSKickOut 30; its 1, 3, 5, 7 and 9 and BoS303's the Institute's, through BoS303
	// 30; Inst307Fight's BoSKickOut 20, through its 1, which only its quickstarts set: play starts the airport battle at
	// its 10, from Inst307 30; RR304's BoSKickOut 20, through its 1 and RR303 1, which only those set: play starts
	// Rockets' Red Glare at its 100, and the Railroad's player is the Brotherhood's enemy by RR303's own stages, HOSTILE
	// rows that move nobody), but they are the developers' quickstarts, which the game never sets in play: no row here,
	// since they are never shared at all (kDebug, IsDebug; up to this they had rows, RR304 20 the last, read as the
	// quest's own start, and a quickstart set from one player's console ran a kick-out in every friend's game on the
	// strength of a stage nobody played), and the kick-out stages their scripts set in the typing player's game are not
	// reported from it either (QUICKSTART_SETS). So no mover a friend's game can send is left with a bare SetPlayerEnemy
	// (the player still in the faction, its companion still at their side): tests/HostileHoldTests.cpp checks that every
	// one has a row here. A kick-out stage done here already (a load of a save past it) is not run again.
	struct KickOut
	{
		std::uint8_t  file;   // File: the mover's quest's
		std::uint32_t quest;  // the mover: a kMoves row that is HOSTILE's
		std::uint16_t stage;
		std::uint32_t kickQuest;  // the kick-out, in the same file
		std::uint16_t kickStage;  // 0: start the quest (its start-up stage is the kick-out) rather than set a stage
	};
	inline constexpr KickOut KICKOUTS[] = {
		{ 0, 0x15BD39, 30, 0x16FF04, 20 },   // InstMassFusion 30 -> BoSKickOut 20
		{ 0, 0x16D036, 100, 0x16D036, 0 },   // InstKickOut 100 -> InstKickOut started (its 0 is the kick-out)
	};

	// The kick-out a stage runs here in place of its hostility call, or null.
	inline const KickOut* KickOutOf(File a_file, std::uint32_t a_quest, std::uint16_t a_stage)
	{
		for (const auto& row : KICKOUTS) {
			if (row.file == static_cast<std::uint8_t>(a_file) && row.quest == a_quest && row.stage == a_stage) {
				return &row;
			}
		}
		return nullptr;
	}

	// The HOSTILE stages that take the faction's own companion with them: a faction's kick-out dismisses a companion of that
	// faction who has ever followed the player, as the game has it (BoSKickOutScript.KickOut: Danse's affinity to -5000,
	// COMDanse 91, and he joins the player's enemies unless exiled already; RRKickOut 100: Deacon; InstKickOutQuestScript.Kickout:
	// X6-88), itself or through what the stage calls and sets (InstMassFusion 30 sets BoSKickOut 20; the quickstarts'
	// rows, the kDebug ones, DN084's, Inst307Fight's and the rest, are never used). A friend's such stage lands here as any
	// (the maintainer's rule, 2026-11-11: the chooser's kick-out is both players', the companion included, as in the game),
	// and the companion it dismisses is this player's loss too; the row names them (the companion quest the chain goes
	// through and its unique alias: COMDanse's Danse, COMDeacon's Deacon, ComX688's X6-88, Nuka-World's DLC04COMGage's Gage,
	// Far Harbor's Old Longfellow) so QuestSync warns the player once on the HUD, just before it lands or its kick-out is
	// run (KICKOUTS), when that companion is the one following them (Companions::Following), and never for another
	// companion or one not at their side.
	// A row is conditional when its chain passes a function that goes on only on a condition of the game it runs in (the
	// scan's CONDITIONAL: MinutemenCentralScript.CheckForMQAdvance, which every stage that moves the Minutemen on calls and
	// which starts the Institute's kick-out only when the Minutemen are the story's last way on). Such a stage dismisses
	// nobody in nearly every game, so it gives no warning and leaves the once-a-session warning unspent (DismissalWarnings):
	// a line there would be false, and would use up the one a real kick-out later needs. When its condition does hold in
	// the receiving game the companion leaves without the line; where the kick-out a friend's game ran reaches this game as
	// its own stage (InstKickOut's), that row is not conditional, and warns.
	// Generated with tools/questscan.ps1 -Hostile (its DISMISSES lines, SafeScan.StageDismisses and DismissedCompanion: a
	// HOSTILE stage whose chain reaches DismissCompanion through a companion's quest). Sorted by file, quest and stage.
	struct Dismissal
	{
		std::uint8_t  file;
		std::uint32_t quest;
		std::uint16_t stage;
		std::uint8_t  companionFile;   // File: the companion quest's
		std::uint32_t companionQuest;  // form ID in its file (COMDanse, COMDeacon, ComX688 ...)
		std::uint16_t alias;           // its unique alias: the companion
		bool          conditional;     // dismissed only on a condition of the game the stage runs in: no warning
	};
	inline constexpr Dismissal DISMISSES[] = {
		{ 0, 0x0229EE, 2, 0, 0x0BBD95, 0, true },  // MQ302: companion DismissCompanion (by Min301 0): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x0229EE, 1000, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by minutemencentralscript.CheckForMQAdvance): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x026340, 5, 0, 0x0BBD95, 0, true },  // DN121: companion DismissCompanion (by 8): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x026340, 6, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by 8): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x026340, 8, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by minrecruitquestscript.FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x026340, 498, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by 900): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x026340, 700, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by 750): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x026340, 750, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by 900): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x026340, 900, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by minrecruitquestscript.FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x03A457, 70, 0, 0x0BBD95, 0, true },  // Min02: companion DismissCompanion (by 500): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x03A457, 200, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by 400): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x03A457, 250, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by 200): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x03A457, 400, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by 500): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x03A457, 500, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by 520): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x03A457, 520, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by 570): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x03A457, 570, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by min02script.CheckRadioTransmitterStatus): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x03A457, 600, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by minutemencentralscript.SetProgress): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x03DF95, 100, 0, 0x0BBD95, 0, true },  // MinRadiantOwned02: companion DismissCompanion (by 400): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x03DF95, 300, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by MinRecruitQuestScript.FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x03DF95, 400, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by MinRecruitQuestScript.FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x03E0C1, 100, 0, 0x0BBD95, 0, true },  // MinRadiantOwned03ChangeLocOnly: companion DismissCompanion (by 400): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x03E0C1, 250, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by 300): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x03E0C1, 300, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by MinRecruitQuestScript.FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x03E0C1, 400, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by MinRecruitQuestScript.FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x043275, 1, 0, 0x0BBD97, 0, false },  // RR303: companion DismissCompanion (by BoSKickOut 20): COMDanse's Danse
		{ 0, 0x0482CD, 300, 0, 0x0BBD95, 0, true },  // DN151: companion DismissCompanion (by minrecruitquestscript.FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x0482CD, 400, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by minrecruitquestscript.FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x05DEE4, 220, 0, 0x0BBD95, 0, true },  // Min01: companion DismissCompanion (by MinRecruit00 10): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x05DEE4, 1500, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by 2010): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x05DEE4, 2000, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by minutemencentralscript.SetProgress): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x05DEE4, 2010, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by MinRecruit00 10): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x05E51F, 290, 0, 0x0BBD95, 0, true },  // MinRadiantOwned09ChangeLocOnly: companion DismissCompanion (by 300): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x05E51F, 300, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by 400): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x05E51F, 310, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by MinRecruitQuestScript.FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x05E51F, 400, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by MinRecruitQuestScript.FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x06D646, 1, 0, 0x0BBD95, 0, false },  // DN084: companion DismissCompanion (by BoS303 30): ComX688's X688
		{ 0, 0x06D646, 2, 0, 0x0BBD97, 0, false },  // companion DismissCompanion (by InstMassFusion 30): COMDanse's Danse
		{ 0, 0x06D646, 3, 0, 0x0BBD95, 0, false },  // companion DismissCompanion (by BoS303 30): ComX688's X688
		{ 0, 0x06D646, 4, 0, 0x0BBD97, 0, false },  // companion DismissCompanion (by BoSKickOut 30): COMDanse's Danse
		{ 0, 0x06D646, 5, 0, 0x0BBD95, 0, false },  // companion DismissCompanion (by BoS303 30): ComX688's X688
		{ 0, 0x06D646, 6, 0, 0x0BBD97, 0, false },  // companion DismissCompanion (by BoSKickOut 30): COMDanse's Danse
		{ 0, 0x06D646, 7, 0, 0x0BBD95, 0, false },  // companion DismissCompanion (by BoS303 30): ComX688's X688
		{ 0, 0x06D646, 8, 0, 0x0BBD97, 0, false },  // companion DismissCompanion (by BoSKickOut 30): COMDanse's Danse
		{ 0, 0x06D646, 9, 0, 0x0BBD95, 0, false },  // companion DismissCompanion (by 3): ComX688's X688
		{ 0, 0x098136, 100, 0, 0x0BBD95, 0, true },  // MinRecruit01: companion DismissCompanion (by 400): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x098136, 300, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by minrecruitquestscript.FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x098136, 400, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by minrecruitquestscript.FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x099848, 90, 0, 0x0BBD95, 0, true },  // MinRecruit02: companion DismissCompanion (by 400): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x099848, 100, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by 400): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x099848, 250, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by MinRecruitQuestScript.FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x099848, 400, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by MinRecruitQuestScript.FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x0A1412, 290, 0, 0x0BBD95, 0, true },  // MinRadiantOwned01: companion DismissCompanion (by 300): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x0A1412, 300, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by 400): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x0A1412, 310, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by MinRecruitQuestScript.FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x0A1412, 400, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by MinRecruitQuestScript.FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x0AA778, 980, 0, 0x0BBD95, 0, true },  // Min03: companion DismissCompanion (by minutemencentralscript.SetProgress): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x0AA778, 1000, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by 980): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x0B2D48, 790, 0, 0x0BBD95, 0, false },  // RR201: companion DismissCompanion (by InstKickOut 0): ComX688's X688
		{ 0, 0x0DDFDB, 1, 0, 0x0BBD95, 0, true },  // Min301: companion DismissCompanion (by 0): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x0E477F, 290, 0, 0x0BBD95, 0, true },  // MinRadiantOwned04_BOS: companion DismissCompanion (by 300): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x0E477F, 300, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by 400): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x0E477F, 310, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by MinRecruitQuestScript.FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x0E477F, 400, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by MinRecruitQuestScript.FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x0FDC8C, 1, 0, 0x0BBD95, 0, false },  // BoS303: companion DismissCompanion (by 30): ComX688's X688
		{ 0, 0x0FDC8C, 2, 0, 0x0BBD95, 0, false },  // companion DismissCompanion (by DN084 3): ComX688's X688
		{ 0, 0x0FDC8C, 30, 0, 0x0BBD95, 0, false },  // companion DismissCompanion (by InstKickOut 0): ComX688's X688
		{ 0, 0x0FDC8C, 250, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by minutemencentralscript.CheckForMQAdvance): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x106F05, 100, 0, 0x0BBD95, 0, true },  // MinRecruit03: companion DismissCompanion (by 400): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x106F05, 300, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by minrecruitquestscript.FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x106F05, 400, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by minrecruitquestscript.FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x107A1C, 30, 0, 0x0BBD9B, 0, false },  // BoS302B: companion DismissCompanion (by RRKickOut 100): COMDeacon's Deacon
		{ 0, 0x10C64A, 1910, 0, 0x0BBD95, 0, true },  // MQ302Min: companion DismissCompanion (by MQ302 1000): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x10C64A, 2000, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by MQ302 1000): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x10C64B, 1000, 0, 0x0BBD95, 0, true },  // MQ302BoS: companion DismissCompanion (by MQ302 1000): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x10C64C, 1000, 0, 0x0BBD95, 0, true },  // MQ302RR: companion DismissCompanion (by MQ302 1000): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x11B36E, 10, 0, 0x0BBD95, 0, true },  // MinRecruit00: companion DismissCompanion (by 350): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x11B36E, 100, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by 400): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x11B36E, 300, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by minrecruitquestscript.FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x11B36E, 350, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by 400): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x11B36E, 400, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by minrecruitquestscript.FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x136329, 200, 0, 0x0BBD95, 0, true },  // Min207: companion DismissCompanion (by minutemencentralscript.CheckForMQAdvance): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x142FD3, 1, 0, 0x0BBD97, 0, false },  // RR304: companion DismissCompanion (by RR303 1): COMDanse's Danse
		{ 0, 0x142FD3, 20, 0, 0x0BBD97, 0, false },  // companion DismissCompanion (by 1): COMDanse's Danse
		{ 0, 0x142FD3, 25, 0, 0x0BBD97, 0, false },  // companion DismissCompanion (by 1): COMDanse's Danse
		{ 0, 0x142FD3, 30, 0, 0x0BBD97, 0, false },  // companion DismissCompanion (by 1): COMDanse's Danse
		{ 0, 0x1533A9, 290, 0, 0x0BBD95, 0, true },  // MinRadiantOwned11: companion DismissCompanion (by 300): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x1533A9, 300, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by 400): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x1533A9, 310, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by MinRecruitQuestScript.FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x1533A9, 400, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by MinRecruitQuestScript.FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x157577, 50, 0, 0x0BBD95, 0, true },  // MinRecruit08: companion DismissCompanion (by 100): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x157577, 100, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by 400): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x157577, 200, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by 400): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x157577, 400, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by minrecruitquestscript.FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x157CA5, 100, 0, 0x0BBD95, 0, true },  // MinRecruit04: companion DismissCompanion (by 400): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x157CA5, 300, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by minrecruitquestscript.FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x157CA5, 400, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by minrecruitquestscript.FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x15BD39, 30, 0, 0x0BBD97, 0, false },  // InstMassFusion: companion DismissCompanion (by BoSKickOut 20): COMDanse's Danse
		{ 0, 0x15F03F, 100, 0, 0x0BBD95, 0, true },  // MinRecruit05: companion DismissCompanion (by 400): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x15F03F, 300, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by minrecruitquestscript.FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x15F03F, 400, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by minrecruitquestscript.FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x15F040, 100, 0, 0x0BBD95, 0, true },  // MinRecruit06: companion DismissCompanion (by 400): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x15F040, 300, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by minrecruitquestscript.FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x15F040, 400, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by minrecruitquestscript.FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x160409, 290, 0, 0x0BBD95, 0, true },  // MinRadiantOwned05: companion DismissCompanion (by 300): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x160409, 300, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by 400): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x160409, 310, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by MinRecruitQuestScript.FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x160409, 400, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by MinRecruitQuestScript.FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x161D1D, 100, 0, 0x0BBD95, 0, true },  // MinRadiantOwned06ChangeLocOnly: companion DismissCompanion (by 400): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x161D1D, 300, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by MinRecruitQuestScript.FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x161D1D, 400, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by MinRecruitQuestScript.FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x162F44, 100, 0, 0x0BBD95, 0, true },  // MinRadiantOwned07ChangeLocOnly: companion DismissCompanion (by 400): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x162F44, 300, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by MinRecruitQuestScript.FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x162F44, 400, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by MinRecruitQuestScript.FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x164167, 90, 0, 0x0BBD95, 0, true },  // MinRecruit09: companion DismissCompanion (by 300): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x164167, 100, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by 400): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x164167, 300, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by minrecruitquestscript.FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x164167, 400, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by minrecruitquestscript.FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x16C207, 100, 0, 0x0BBD9B, 0, false },  // RRKickOut: companion DismissCompanion (by COMDeacon 91): COMDeacon's Deacon
		{ 0, 0x16D036, 0, 0, 0x0BBD95, 0, false },  // InstKickOut: companion DismissCompanion (by instkickoutquestscript.KickOut): ComX688's X688
		{ 0, 0x16FF04, 20, 0, 0x0BBD97, 0, false },  // BoSKickOut: companion DismissCompanion (by boskickoutscript.KickOut): COMDanse's Danse
		{ 0, 0x16FF04, 30, 0, 0x0BBD97, 0, false },  // companion DismissCompanion (by boskickoutscript.KickOut): COMDanse's Danse
		{ 0, 0x173ED9, 255, 0, 0x0BBD95, 0, false },  // BoS304: companion DismissCompanion (by InstKickOut 0): ComX688's X688
		{ 0, 0x174029, 1, 0, 0x0BBD97, 0, false },  // Inst307Fight: companion DismissCompanion (by BoSKickOut 20): COMDanse's Danse
		{ 0, 0x174029, 2, 0, 0x0BBD97, 0, false },  // companion DismissCompanion (by 1): COMDanse's Danse
		{ 0, 0x174029, 3, 0, 0x0BBD97, 0, false },  // companion DismissCompanion (by 1): COMDanse's Danse
		{ 0, 0x174029, 4, 0, 0x0BBD97, 0, false },  // companion DismissCompanion (by 1): COMDanse's Danse
		{ 0, 0x174029, 5, 0, 0x0BBD97, 0, false },  // companion DismissCompanion (by 1): COMDanse's Danse
		{ 0, 0x174029, 6, 0, 0x0BBD97, 0, false },  // companion DismissCompanion (by 1): COMDanse's Danse
		{ 0, 0x174029, 7, 0, 0x0BBD97, 0, false },  // companion DismissCompanion (by 1): COMDanse's Danse
		{ 0, 0x174029, 8, 0, 0x0BBD97, 0, false },  // companion DismissCompanion (by 1): COMDanse's Danse
		{ 0, 0x186642, 100, 0, 0x0BBD95, 0, true },  // MinRecruit07: companion DismissCompanion (by 400): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x186642, 300, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by minrecruitquestscript.FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x186642, 400, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by minrecruitquestscript.FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x186A08, 290, 0, 0x0BBD95, 0, true },  // MinRadiantOwned08: companion DismissCompanion (by 300): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x186A08, 300, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by 400): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x186A08, 310, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by MinRecruitQuestScript.FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x186A08, 400, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by MinRecruitQuestScript.FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 0, 0x215CC7, 10, 0, 0x0BBD95, 0, true },  // MQ302Post: companion DismissCompanion (by MQ302Min 2000): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 1, 0x005BD7, 9000, 1, 0x006E55, 0, false },  // DLC03DialogueFarHarbor: companion DismissCompanion (by DLC03_COMOldLongfellow 91): DLC03_COMOldLongfellow's OldLongfellow
		{ 1, 0x00EB4C, 290, 0, 0x0BBD95, 0, true },  // DLC03WorkshopRadiantOwned01: companion DismissCompanion (by 300): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 1, 0x00EB4C, 300, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by 400): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 1, 0x00EB4C, 310, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by DLC03:WorkshopRadiantOwnedScript.DLC03FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 1, 0x00EB4C, 400, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by DLC03:WorkshopRadiantOwnedScript.DLC03FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 1, 0x00EB51, 100, 0, 0x0BBD95, 0, true },  // DLC03WorkshopRadiantOwned02: companion DismissCompanion (by 400): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 1, 0x00EB51, 300, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by DLC03:WorkshopRadiantOwnedScript.DLC03FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 1, 0x00EB51, 400, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by DLC03:WorkshopRadiantOwnedScript.DLC03FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 1, 0x039953, 290, 0, 0x0BBD95, 0, true },  // DLC03WorkshopRadiantOwned03: companion DismissCompanion (by 300): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 1, 0x039953, 300, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by 400): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 1, 0x039953, 310, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by MinRecruitQuestScript.FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 1, 0x039953, 400, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by DLC03:WorkshopRadiantOwnedScript.DLC03FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 1, 0x040A86, 90, 0, 0x0BBD95, 0, true },  // DLC03WorkshopRadiantOwned04: companion DismissCompanion (by 300): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 1, 0x040A86, 100, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by 400): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 1, 0x040A86, 300, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by DLC03:WorkshopRadiantOwnedScript.DLC03FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 1, 0x040A86, 400, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by DLC03:WorkshopRadiantOwnedScript.DLC03FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 1, 0x040A87, 100, 0, 0x0BBD95, 0, true },  // DLC03WorkshopRadiantOwned05: companion DismissCompanion (by 400): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 1, 0x040A87, 400, 0, 0x0BBD95, 0, true },  // companion DismissCompanion (by DLC03:WorkshopRadiantOwnedScript.DLC03FinishQuest): ComX688's X688 [only if MinutemenCentralScript.CheckForMQAdvance goes on]
		{ 3, 0x000802, 1500, 3, 0x027715, 0, false },  // DLC04MQ02: companion DismissCompanion (by DLC04RaiderKickout 20): DLC04COMGage's Gage
		{ 3, 0x027704, 20, 3, 0x027715, 0, false },  // DLC04RaiderKickout: companion DismissCompanion (by dlc04:dlc04koquestscript.DLC04SendKickOut): DLC04COMGage's Gage
	};

	// The companion a HOSTILE stage dismisses (DISMISSES), or null.
	inline const Dismissal* DismissalOf(File a_file, std::uint32_t a_quest, std::uint16_t a_stage)
	{
		const auto key = std::tuple{ static_cast<std::uint8_t>(a_file), a_quest, a_stage };
		const auto it = std::ranges::lower_bound(DISMISSES, key, {}, [](const Dismissal& a_row) { return std::tuple{ a_row.file, a_row.quest, a_row.stage }; });
		return it != std::end(DISMISSES) && std::tuple{ it->file, it->quest, it->stage } == key ? &*it : nullptr;
	}

	// The faction whose kick-out drops each of those companions: the one the warning names. By hand, from the kick-outs'
	// scripts (BoSKickOut, RRKickOut and InstKickOut turn their own faction on the player; Far Harbor's turn on the player
	// sends Old Longfellow away; Nuka-World's Open Season, DLC04RaiderKickout, turns the gangs on the player, the Disciples
	// the one HOSTILE names). Not the stage's HOSTILE row: a stage can turn another faction on the player on its way (Mass
	// Fusion's lab security, the airport's feral ghouls) and reach the kick-out through another quest, and the line would
	// name the wrong one. tests/HostileHoldTests.cpp checks every DISMISSES row against HOSTILE, those stages apart.
	struct CompanionFaction
	{
		std::uint8_t  companionFile;   // File: the companion quest's
		std::uint32_t companionQuest;  // form ID in its file
		std::uint8_t  factionFile;     // File: the faction's
		std::uint32_t faction;         // form ID in its file
	};
	inline constexpr CompanionFaction COMPANION_FACTIONS[] = {
		{ 0, 0x0BBD95, 0, 0x05E558 },  // ComX688: InstituteFaction
		{ 0, 0x0BBD97, 0, 0x05DE41 },  // COMDanse: BrotherhoodofSteelFaction
		{ 0, 0x0BBD9B, 0, 0x0994F6 },  // COMDeacon: RailroadFaction
		{ 1, 0x006E55, 1, 0x005C7E },  // DLC03_COMOldLongfellow: DLC03SettlementFarHarborFaction
		{ 3, 0x027715, 3, 0x00F438 },  // DLC04COMGage: DLC04GangDisciplesFaction
	};

	// The faction whose kick-out drops a row's companion (COMPANION_FACTIONS), or null: the warning then names none.
	inline const CompanionFaction* DismissalFaction(const Dismissal& a_row)
	{
		for (const auto& row : COMPANION_FACTIONS) {
			if (row.companionFile == a_row.companionFile && row.companionQuest == a_row.companionQuest) {
				return &row;
			}
		}
		return nullptr;
	}

	// The warnings of a session: one for each companion, and none for a conditional row, which doesn't spend the
	// companion's either (a false line would, and the real kick-out later in the session would land unannounced).
	class DismissalWarnings
	{
	public:
		// Whether this row's warning is due for the companion (a form ID) now; said, it is spent.
		bool Due(const Dismissal& a_row, std::uint32_t a_companion) { return !a_row.conditional && warned.insert(a_companion).second; }

		void Clear() { warned.clear(); }

	private:
		std::unordered_set<std::uint32_t> warned;
	};

	// A stage that starts its quest here (the quest isn't running: setting a stage starts it) runs the
	// quest's start-up stages first: the stages its record flags so (QUEST_STAGE_DATA's kStartUp, the INDX flag
	// the game's files set: MQ101's is its 0, MQ205's and Inst305's their 10; MQ105, MS01 and BoS201 have none, their 0s
	// are developers' shortcuts that starting the quest never runs). The stage is judged and held for what they all do.
	// Null if none does anything. A kDebug row is no start-up stage: the game doesn't run it as the quest starts, so the
	// stage is judged without it.
	// (StartRule: a quest's stage that is a developer's quickstart is no start-up stage, the game never runs it, and its
	// kDebug would have every stage that starts the quest here skipped as one: BoS303's 0, Inst307Fight's, MQ302's.)
	inline const Rule* StartRule(File a_file, std::uint32_t a_quest, std::uint16_t a_startUp)
	{
		const auto rule = Find(a_file, a_quest, a_startUp);
		return rule && !(rule->flags & kDebug) ? rule : nullptr;
	}

	inline std::optional<Rule> Starting(const Rule* a_start, const Rule* a_stage)
	{
		if (!a_start || (a_start->flags & kDebug)) {
			return a_stage ? std::optional<Rule>(*a_stage) : std::nullopt;
		}
		Rule rule = a_stage ? *a_stage : *a_start;
		if (a_stage) {
			rule.flags = static_cast<std::uint8_t>(a_start->flags | a_stage->flags);
			rule.wait = (std::max)(a_start->wait, a_stage->wait);
		}
		return rule;
	}

	// The rule a stage is judged by when it may start its quest here: its own, merged with each of a_startUps' (the
	// quest's start-up stages, as the game's quest record flags them; none when the quest is running here already).
	inline std::optional<Rule> Starting(File a_file, std::uint32_t a_quest, std::uint16_t a_stage, std::span<const std::uint16_t> a_startUps)
	{
		const auto          own = Find(a_file, a_quest, a_stage);
		std::optional<Rule> rule = own ? std::optional<Rule>(*own) : std::nullopt;
		for (const auto startUp : a_startUps) {
			if (startUp != a_stage) {
				rule = Starting(StartRule(a_file, a_quest, startUp), rule ? &*rule : nullptr);
			}
		}
		return rule;
	}

	// How long after a stage reads done its script may still be running: nothing that came after it is
	// set until then (a script that waits is overtaken otherwise).
	inline Clock::duration Hold(const Rule* a_rule)
	{
		if (!a_rule || a_rule->wait == 0) {
			return Clock::duration::zero();
		}
		return std::chrono::milliseconds(100 * a_rule->wait) + std::chrono::seconds(1);
	}

	// What to do with another player's stage when its turn comes.
	enum class Verdict
	{
		kSet,
		kSkip,   // never: it isn't the player's to have
		kLater,       // not yet; nothing that came after it is set either
		kWarn,        // not yet: tell the player first that it will move them
		kQuestWaits,  // not yet: its quest waits for the stage that frees the player; other quests go on
		kOpeningWaits,  // not yet: it moves the player, and this game is still in the opening; other quests go on
		kOffer,         // not yet: the player is offered to go with the friend who did it (the teleport key); its quest waits, other quests go on
		kTrapWaits,     // not yet: it would shut in or kill the player where they stand (TRAPS); its quest waits, other quests go on
		kHostileWaits,  // not yet: it turns a faction on the player, and some of that faction are near (HOSTILE); its quest waits, other quests go on
		kHostileOnly,   // never the stage: it moves the player, who didn't go with the friend; the faction it turns on the player is turned on them here all the same (HostileCall)
		kMemoryWaits,   // not yet: it moves the player, who is in a memory (MEMORY_PLACES); its quest waits, other quests go on
	};

	struct Situation
	{
		bool                           sharedStory = false;   // the host shares the main story and the factions'
		bool                           live = false;          // it just happened in a friend's game (not caught up from the session)
		bool                           nearFriend = false;    // the friend who did it is close by
		bool                           besideDoer = false;    // a kHostile stage that came live, however long ago: the friend who did it is close by now, and up (TalkFight::Doers)
		bool                           factionNear = false;   // a kHostile stage: one of the faction it turns on the player is near (HostileHold)
		bool                           held = false;          // caught-up stages wait now (the player is fighting; capped, QuestSync's MAX_COMBAT_HOLD)
		bool                           releaseComing = true;  // a stage that takes the controls away: the one that gives them back is coming too
		bool                           gives = false;         // it gives back what a stage done here took from the player (HOLDS)
		bool                           opening = false;       // this game is still in the opening (Story::InOpening)
		bool                           friendInOpening = false;  // a friend's is (their status): it holds nothing here
		std::optional<Clock::duration> warned;                // since the player was told a stage would move them
		bool                           followable = false;    // the friend who did it is known: the teleport key can take the player to them
		std::optional<Clock::duration> offered;               // since the player was offered to go with them (kOffer)
		bool                           trapped = false;       // it would shut in or kill the player where they stand (Trapped)
		bool                           inside = false;        // a SOLO way out: its way in is done here, the player is in the memory
		bool                           inMemory = false;      // the player stands in a memory's place (MEMORY_PLACES)
	};

	inline constexpr auto WARNING = std::chrono::seconds(10);
	// After a warning, more stages that move the player go without another one this long.
	inline constexpr auto WARNING_COVERS = std::chrono::seconds(60);
	// A friend's stage is live (they did it just now, not caught up from the session) this long after it
	// came; a stage that moves the player is set then if the friend who did it is within NEAR_FRIEND
	// (game units, about 85 m): it moves them along with that friend.
	inline constexpr auto  LIVE_FOR = std::chrono::seconds(30);
	inline constexpr float NEAR_FRIEND = 6000.0f;
	// A live stage that moves the player, the friend who did it far away: the player is offered to go with them (the
	// teleport key) this long, and it is set once they are beside the friend, as if they had been there all along.
	inline constexpr auto OFFER_FOR = std::chrono::seconds(90);

	// A friend's stage that moves the player is set while the player is with them (it moves them along,
	// as it moved the friend), and skipped otherwise, unless nothing else would start what it starts:
	// then the player is warned first, and it waits while they fight. A friend's payment is never made
	// here, and without a shared story a side quest doesn't move the player's own story on. Nothing that moves
	// the player is set while this game is in the opening: the vault's own scripts fade the screen and take the controls
	// there, and a friend's stage moving the player meanwhile breaks the scripts that give them back. A friend still in
	// the vault holds nobody else's: their own game holds them (with three or more, the others go on together).
	// A live one whose friend is far is first offered: the player can go with them (the teleport key) for OFFER_FOR,
	// and it is set once they are beside the friend. Not taken up, it goes as before: skipped, or a bridge warned and set.
	// Never offered for a stage caught up from the session (only a live one), nor while this game is in the opening.
	// One that would shut in or kill the player where they stand (TRAPS) waits until they are out, live, near or not.
	// One that turns a faction on the player (kHostile: HOSTILE) is set live beside the friend who did it, as before (they
	// are in that fight together), and otherwise waits, its quest with it, while any of that faction is near this player
	// (Situation::factionNear, HostileHold), and is set once none is: the chooser's choice is both players', caught up or
	// live, near or far, and it is never skipped (up to 0.16.1 a far friend's was offered, then skipped for good, so a
	// kick-out or an ending split the saves). A fight with anyone else holds it as it holds a caught-up stage (held: the
	// capped combat hold), live or not: nothing that starts a fight is set mid-fight. One that moves the player too
	// (kMoves, no kBridge) takes the move's path once the hold lets it through: offered live, set beside the friend; not
	// gone with (the offer run out, nobody to follow, caught up), the stage is not set, but the faction is turned on the
	// player here all the same (kHostileOnly: the chooser's choice, without the move). A developer's quickstart (kDebug) is
	// skipped before any of that, whatever else it does: it never gets this far (IsDebug), and if it did it is nobody's choice.
	// A way into a memory (SOLO) is never set from a friend's, and its way out only where the player is inside (set then,
	// whatever else: it gives back what the way in took). Any other stage that moves the player waits while they stand in
	// a memory's place (kMemoryWaits): a friend's move would take them out of it with what the memory took still taken (a
	// bridge was warned, then set), and their own way out comes from their own game. Once out it is judged as any other.
	inline Verdict Judge(const Rule* a_rule, const Situation& a_now)
	{
		const std::uint8_t flags = a_rule ? a_rule->flags : 0;
		if ((flags & (kPays | kDebug)) || ((flags & kStory) && !a_now.sharedStory)) {
			return Verdict::kSkip;
		}
		// By the rule's own stage: for a stage with no row of its own that starts its quest, Starting gives the start-up
		// stage's rule, so a SOLO start-up stage would skip it too (safe; the log then names the start-up's reason). Today
		// every SOLO row has its own rule (StageRulesTests), so the two agree with SetHere's inside read, which is by stage.
		if (const auto solo = FindSolo(a_rule)) {
			return solo->insideQuest && a_now.inside ? Verdict::kSet : Verdict::kSkip;
		}
		if ((flags & kMoves) && a_now.inMemory) {
			return Verdict::kMemoryWaits;
		}
		if (a_now.trapped) {
			return Verdict::kTrapWaits;
		}
		// A stage that turns people on the player and waited here (a talk, its people near) goes by where the friend who did
		// it is now, not by how long ago it came: beside them it is set, in the same fight, as a live one is. Not one that
		// moves the player: that goes by LIVE_FOR and its offer.
		const bool besideDoer = (flags & kHostile) && !(flags & kMoves) && a_now.besideDoer;
		const bool withFriend = (a_now.live && a_now.nearFriend) || besideDoer;
		if ((flags & kHostile) && a_now.factionNear && !withFriend) {
			return Verdict::kHostileWaits;
		}
		if ((flags & kMoves) && a_now.opening) {
			return Verdict::kOpeningWaits;
		}
		if (!a_now.releaseComing) {
			return Verdict::kQuestWaits;
		}
		// What gives the player back what a stage took here: never skipped, offered or held for a fight they can't join.
		if (a_now.gives) {
			return Verdict::kSet;
		}
		if (besideDoer) {
			return Verdict::kSet;
		}
		const bool offerOpen = a_now.offered && *a_now.offered < OFFER_FOR;
		if ((a_now.live || offerOpen) && (!(flags & kMoves) || a_now.nearFriend)) {
			return (flags & kHostile) && a_now.held && !a_now.nearFriend ? Verdict::kLater : Verdict::kSet;
		}
		if ((flags & kMoves) && a_now.followable && (offerOpen || (a_now.live && !a_now.offered))) {
			return Verdict::kOffer;
		}
		if (a_now.held) {
			return Verdict::kLater;
		}
		if (!(flags & kMoves)) {
			return Verdict::kSet;
		}
		if (!(flags & kBridge)) {
			return (flags & kHostile) ? Verdict::kHostileOnly : Verdict::kSkip;
		}
		if (!a_now.warned) {
			return Verdict::kWarn;
		}
		return *a_now.warned >= WARNING ? Verdict::kSet : Verdict::kLater;
	}

	// ---- what a mover starts besides its move ---------------------------------------------------------------------------

	// A mover that isn't set here (kSkip: caught up, or live with the friend far and the offer not taken) takes the rest of
	// its script with it. Where that is the start of a quest the move has nothing to do with, the quest is started here in
	// the stage's place: Dangerous Minds' lounger (MQ202 300) sets MQ203 10, the move into Kellogg's memory, and "sets"
	// MQ202NickPostSurgery 10, a stage that quest doesn't have, so the call only starts it (Nick's talk after the memory,
	// then its objective and his recruit stage, kEach). Skipped with the move, a joiner caught up past the lounger never
	// had that quest: with sQuests = story nothing else starts it in their game. Only a quest's start is made up for, never
	// a stage of one, and only a quest that doesn't move the player as it starts. And only where the session doesn't share
	// the quest (SkippedStartDue): with sQuests = safe Nick's talk is the session's, its owner's stages start it in every
	// game, and one started here besides could run ahead of the owner's (a far friend reaching his recruit stage first,
	// which the owner's game would then mark done without its script). By hand, one row per quest started; sorted by
	// file, quest, stage, starts (SkippedStartsOf).
	struct SkippedStart
	{
		std::uint8_t  file;    // File: the mover's quest's
		std::uint32_t quest;   // the mover: a kMoves row, no bridge
		std::uint16_t stage;
		std::uint32_t starts;  // the quest it starts besides the move, in the same file
	};
	inline constexpr SkippedStart SKIPPED_STARTS[] = {
		{ 0, 0x0229E9, 300, 0x0FAC86 },  // MQ202 300 -> MQ202NickPostSurgery started
	};

	// The quests a mover starts besides its move (none for most).
	inline std::span<const SkippedStart> SkippedStartsOf(File a_file, std::uint32_t a_quest, std::uint16_t a_stage)
	{
		const auto key = std::tuple{ static_cast<std::uint8_t>(a_file), a_quest, a_stage };
		const auto proj = [](const SkippedStart& a_row) { return std::tuple{ a_row.file, a_row.quest, a_row.stage }; };
		const auto [first, last] = std::ranges::equal_range(SKIPPED_STARTS, key, {}, proj);
		return { first, last };
	}

	// Whether a stage Judge skipped was skipped for its move (a_flags: the flags it was judged by), not as a payment, a
	// quickstart or a story stage of a story that isn't shared: those are nobody's to make up for here.
	constexpr bool SkippedForMove(std::uint8_t a_flags, bool a_sharedStory)
	{
		return (a_flags & kMoves) && !(a_flags & (kPays | kDebug)) && !((a_flags & kStory) && !a_sharedStory);
	}

	// Whether the quest a skipped mover starts is started here now: not one the session shares (a_shared: its owner's
	// stages start it here and bring what follows; started here too, this game could reach a stage of it before its
	// owner does), nor one that runs here, nor one that ran here before (a stage of it done, or completed: this player's
	// own play, or an earlier catch-up, had it already).
	constexpr bool SkippedStartDue(bool a_shared, bool a_running, bool a_ranBefore)
	{
		return !a_shared && !a_running && !a_ranBefore;
	}

	// ---- globals carried with a stage -----------------------------------------------------------------------------------

	// A stage whose script decides by globals each game keeps for itself. Nuka-World's Power Play (DLC04MQ05) picks the gang
	// that turns on the player from the three gangs' ranks (DLC04MQ05QuestScript.DLC04MakeEnemy: the rank the player snubbed,
	// 3, else the lowest combination), writes DLC04EnemyGang, and from then on its stages, the park handler's gang switch
	// (DLC04ParkPopulationHandler 10 -> DLC04PPHScript.GangSwitch: the enemy gang and the five parks' DLC04MQ03Claimed*
	// owners) and DLC04GangSetup (the enemy gang's raider settlements cleared, its faction set on the player) read it. Set
	// as it came, a friend's stage ran those scripts with the friend's own globals: the wrong gang turned hostile and the
	// wrong raider settlements lost their owner. So the stage carries the chooser's values (Protocol::QuestStage::globals:
	// the reporting game attaches its own at the time; the server keeps them with the stage for a joiner) and the receiving
	// game writes them just before it sets the stage (PlanCarry, DoCarry; QuestSync), so the script decides as it did for
	// the chooser: the chooser decides for both. Form IDs in the quest's file. Which stages read what: tools/questscan.ps1
	// -Globals -Quests '^DLC04MQ0[45]$' (the walk of each stage's fragment, the functions it calls and the stages it sets,
	// for GetValue/GetValueInt on a global property); the per-game globals among them are picked by hand, as the rows say.
	// DLC04MQ04 500 (Home Sweet Home's end, a side quest shared by its type with any sQuests) sets DLC04MQ05 5 and so runs
	// DLC04MakeEnemy in every game before a friend's MQ05 5 could arrive: it carries the ranks too, so with sQuests = story,
	// which shares MQ04 and not MQ05, the gang is the chooser's all the same and each then plays Power Play against it.
	// MQ05's quickstarts 0-3 (a rank set to 3, a MoveTo a debug marker, then 5 and 8) are never set in a game played
	// through and are kMoves rows; DLC04PostQuestFlags' 0-2 (console set-ups that write every gang global) are no shared
	// quest's. DLC04MQ05 70 and 75 read DLC04OpKills, the Operators the player killed: a count each game keeps, not a
	// choice, left alone. A stage of MQ05 is set here only once DLC04MQ04 500 is done here (needs*): before it the parks
	// are not handed out and MQ05 isn't the player's, and a friend's stage would start it with their choice nonetheless.
	inline constexpr std::size_t MAX_CARRIED = 6;
	struct Carried
	{
		std::uint8_t                           file;   // File
		std::uint32_t                          quest;  // form ID in its file
		std::uint16_t                          stage;
		std::array<std::uint32_t, MAX_CARRIED> globals;     // the globals its script reads, in its file (0: unused)
		std::uint32_t                          needsQuest;  // a stage that must be done here before it is set (0: none)
		std::uint16_t                          needsStage;
		bool                                   bare = false;  // one that came without them is set all the same, by this game's own (not kSkip)
		std::uint16_t                          zeroNeeds = 0;  // of the same quest: a 0 is said only with this stage done (Says; 0: always)
	};
	// DLCNukaWorld.esm: DLC04RankPack 00880C, DLC04RankDisciples 00880D, DLC04RankOperators 00880E, DLC04EnemyGang 00D370,
	// DLC04MQ03ClaimedGZ 03E418, DLC04MQ03ClaimedDRG 03E419, DLC04MQ03ClaimedKK 03E41A, DLC04MQ03ClaimedBP 03E41B,
	// DLC04MQ03ClaimedSA 03E41C; DLC04MQ04 000804, DLC04MQ05 000805. Sorted by file, quest and stage.
	// Institutionalized's end (MQ207 200) reads PlayerInstitute_Joined (Fallout4.esm 1E2F27): 0 with 180 done throws the player out
	// of the Institute, 1 starts what follows for a member. It is the main story, so one that came bare (an older session file's or
	// an older game's) is set as it always was. Every script that writes the 0 sets 180 first, so a 0 without it is only that
	// of a player who never spoke the line, from before SPOKEN: it says nothing, and goes unsaid.
	inline constexpr Carried CARRIES[] = {
		{ 0, 0x0229EC, 200, { 0x1E2F27 }, 0, 0, true, 180 },  // MQ207: which of its log entries run (the end of the talk with Father)
		{ 3, 0x000804, 500, { 0x00880C, 0x00880D, 0x00880E }, 0, 0 },  // DLC04MQ04: sets DLC04MQ05 5 (DLC04MakeEnemy reads the ranks)
		{ 3, 0x000805, 5, { 0x00880C, 0x00880D, 0x00880E }, 0x000804, 500 },  // DLC04MQ05: DLC04MakeEnemy picks DLC04EnemyGang from the ranks
		{ 3, 0x000805, 8, { 0x00D370, 0x03E418, 0x03E419, 0x03E41A, 0x03E41B, 0x03E41C }, 0x000804, 500 },  // GangSwitch (the parks' owners), DLC04GangSetup and DLC04PostQuestFlags 10's ZoneReset read the enemy gang and the five Claimed
		{ 3, 0x000805, 20, { 0x00D370 }, 0x000804, 500 },   // the enemy boss's scene by DLC04EnemyGang
		{ 3, 0x000805, 120, { 0x00D370 }, 0x000804, 500 },  // DLC04DialogueSettlement 600/610/620 by DLC04EnemyGang
		{ 3, 0x000805, 255, { 0x00D370 }, 0x000804, 500 },  // FinalRank, and DLC04MQ05Cleanup started (its outposts alias fills by the enemy gang)
	};

	inline const Carried* FindCarried(File a_file, std::uint32_t a_quest, std::uint16_t a_stage)
	{
		const auto key = std::tuple{ static_cast<std::uint8_t>(a_file), a_quest, a_stage };
		const auto it = std::ranges::lower_bound(CARRIES, key, {}, [](const Carried& a_row) { return std::tuple{ a_row.file, a_row.quest, a_row.stage }; });
		return it != std::end(CARRIES) && std::tuple{ it->file, it->quest, it->stage } == key ? &*it : nullptr;
	}

	// A global a dialogue line's script wrote in the game of the player who spoke, on the way to a stage. A line's script runs in
	// that game alone (a friend's plays its recording and shows its text), so a friend's game has the stage and not the global: it
	// is written there just before the stage is set. Accepting Father's offer (TopicInfo 14B03A) sets PlayerInstitute_Joined to 1,
	// the only place that does, and leads to MQ207 150. Not carried with 150: the stage can be reported before that script has run.
	struct Spoken
	{
		std::uint8_t  file;    // File
		std::uint32_t quest;   // form ID in its file
		std::uint16_t stage;
		std::uint32_t global;  // in the same file
		float         value;
	};
	inline constexpr Spoken SPOKEN[] = {
		{ 0, 0x0229EC, 150, 0x1E2F27, 1.0f },
	};

	// Whether this game's player counts as having joined the Institute though PlayerInstitute_Joined still says no: a friend took
	// Father's offer in a session before SPOKEN. Every script that takes the membership back during that quest (an Institute NPC
	// killed on the first visit) hides objective 150, the introductions, before it writes 0. So with 150 done and that objective
	// still shown, 0 can only be the line that never ran here. Once 200 is done its script has decided: left alone.
	struct Joining
	{
		bool        running = false;       // MQ207 runs
		bool        accepted = false;      // its 150 is done
		bool        ended = false;         // its 200 is done
		std::int8_t introductions = 0;     // objective 150's state (QUEST_OBJECTIVE_STATE)
		float       joined = 0.0f;         // PlayerInstitute_Joined
	};
	inline constexpr std::int8_t OBJECTIVE_DONE_SHOWN = 3;  // QUEST_OBJECTIVE_STATE kCompletedDisplayed
	constexpr bool JoinedUnmarked(const Joining& a_facts)
	{
		return a_facts.running && a_facts.accepted && !a_facts.ended && a_facts.joined == 0.0f &&
		       (a_facts.introductions == OBJECTIVE_SHOWN || a_facts.introductions == OBJECTIVE_DONE_SHOWN);
	}

	// Institutionalized's introductions (MQ207, its objective 150): the four heads of the Institute, each counted by the line that
	// ends their first talk. That line runs in the game of the player who talked alone: it marks the head as greeted and counts
	// them (DialogueInstituteQuestScript's <name>Greeted, MQ206QuestScript.UpdateIntroductions), and sets a stage of
	// DialogueInstitute, a dialogue quest and so shared. Three of the heads offer that talk only while their stage isn't done, so a
	// friend's talk closed it here with its count missing for good, and with the four split between two players neither could
	// finish. A head whose stage is done and who isn't marked was a friend's talk: marked and counted here, once.
	struct Introduction
	{
		std::uint16_t    stage;    // of DialogueInstitute
		std::string_view greeted;  // DialogueInstituteQuestScript's property, 1 once counted here
	};
	inline constexpr std::uint32_t INTRODUCED_BY = 0x05E63E;  // DialogueInstitute
	inline constexpr std::uint32_t INTRODUCED_TO = 0x0229EC;  // MQ207
	inline constexpr Introduction  INTRODUCTIONS[] = {
		{ 20, "AllieGreeted" },
		{ 25, "ClaytonGreeted" },
		{ 50, "JustinGreeted" },
		{ 65, "MadisonGreeted" },
	};
	// Whether one of them is to be counted now. Not before Father's offer is taken (150), after the quest's end (200), or while our
	// player talks: their own line, about to run, counts that head itself. Its scripts mark before they set the stage, so a talk of
	// our player's own never reads as a friend's.
	constexpr bool IntroducedByFriend(bool a_running, bool a_accepted, bool a_ended, bool a_talking, bool a_stageDone, std::int32_t a_greeted)
	{
		return a_running && a_accepted && !a_ended && !a_talking && a_stageDone && a_greeted == 0;
	}

	// A row's globals, without the unused slots.
	inline std::span<const std::uint32_t> GlobalsOf(const Carried& a_row)
	{
		std::size_t n = 0;
		while (n < a_row.globals.size() && a_row.globals[n] != 0) {
			++n;
		}
		return { a_row.globals.data(), n };
	}

	// A global's value as it came with a stage, or as it is to be written: the full form ID (the quest's file's load bits on
	// the row's), as the game has it.
	struct GlobalValue
	{
		std::uint32_t global = 0;
		float         value = 0.0f;

		bool operator==(const GlobalValue&) const = default;
	};

	// What to do with a friend's stage for the globals it carries (or should): the writes to make, in the row's order, before
	// the stage is set; or that the stage waits or is skipped instead.
	struct Carry
	{
		enum class Do : std::uint8_t
		{
			kSet,   // write `writes` in order, then set the stage
			kWait,  // not yet: the row's needs* stage isn't done here; its quest waits, judged again later
			kSkip,  // never: the stage came without a value its row names (an older session file's, or a sender whose game
			        // lacks the global): set as it came, its script would decide by this game's own
		};
		Do                       what = Do::kSet;
		std::vector<GlobalValue> writes;
		std::size_t              dropped = 0;  // values that came with it that no row here names: never written
		const char*              why = nullptr;

		bool operator==(const Carry&) const = default;
	};

	// Whether a row's stage waits here for now: the stage its row needs first (needs*) isn't done. Asked before the stage is
	// judged at all (QuestSync::SetHere, before StageRules::Judge), so no follow offer is made, and nobody teleports, for a
	// stage that then waits: the offer would be gone by the time it could be set. a_needDone: as PlanCarry's.
	inline bool CarryWaits(const Carried& a_row, bool a_needDone)
	{
		return a_row.needsQuest != 0 && !a_needDone;
	}

	// a_row: the stage's row here (none: the stage carries nothing a script here reads; whatever came is dropped). a_carried:
	// what came with the stage. a_file: the quest's load bits (the form ID & 0xFF000000), which the row's globals and the
	// values' IDs share. a_needDone: the row's needs* stage is done here (not looked at without one).
	inline Carry PlanCarry(const Carried* a_row, std::span<const GlobalValue> a_carried, std::uint32_t a_file, bool a_needDone)
	{
		Carry plan;
		if (!a_row) {
			plan.dropped = a_carried.size();
			return plan;
		}
		if (CarryWaits(*a_row, a_needDone)) {
			plan.what = Carry::Do::kWait;
			plan.why = "the stage its quest needs first isn't done here";
			return plan;
		}
		const auto named = GlobalsOf(*a_row);
		for (const auto global : named) {
			const auto id = (a_file & 0xFF000000u) | global;
			const auto it = std::ranges::find(a_carried, id, &GlobalValue::global);
			if (it == a_carried.end()) {
				if (a_row->bare) {
					continue;
				}
				plan.what = Carry::Do::kSkip;
				plan.why = "it came without a global its script reads";
				plan.writes.clear();
				return plan;
			}
			plan.writes.push_back({ id, it->value });
		}
		for (const auto& value : a_carried) {
			if (std::ranges::find(named, value.global & 0x00FFFFFFu) == named.end() || (value.global & 0xFF000000u) != (a_file & 0xFF000000u)) {
				++plan.dropped;
			}
		}
		return plan;
	}

	// The same past the quest's end: 200 was done here with the 0 that a friend's yes left, so neither of its two log entries ran
	// (0 with 180 done throws the player out, 1 starts what follows for a member) and nothing for a member ever began. Every
	// script that writes the 0 sets 180 first, so with 150 done and 180 not, the 0 can only be the line that never ran here.
	struct PastJoining
	{
		bool  accepted = false;    // its 150 is done
		bool  refused = false;     // its 180 is: a refusal, or an Institute NPC's death
		bool  ended = false;       // its 200 is. Whether it runs still says nothing: 200 completes it, but its Stop() runs only with 5 done
		float joined = 0.0f;       // PlayerInstitute_Joined
		bool  kickedOut = false;   // InstKickOut has run, or the Institute is the player's enemy
		bool  followed = false;    // one of the Institute's own quests after it has run (FOLLOWS)
		bool  against = false;     // an ending against the Institute has begun or is over (AGAINST)
	};
	enum class Missed : std::uint8_t
	{
		kNothing,
		kMark,   // the global alone
		kStart,  // and what 200 starts for a member (STARTS)
	};
	// What the global and MQ207 alone say, asked first: every poll asks, for as long as a player who refused or was thrown out
	// keeps the 0, and the rest walks the stages of a dozen quests.
	constexpr bool MayHaveMissed(bool a_accepted, bool a_refused, bool a_ended, float a_joined)
	{
		return a_joined == 0.0f && a_ended && a_accepted && !a_refused;
	}
	constexpr Missed MissedJoining(const PastJoining& a_facts)
	{
		if (!MayHaveMissed(a_facts.accepted, a_facts.refused, a_facts.ended, a_facts.joined) || a_facts.kickedOut) {
			return Missed::kNothing;
		}
		return a_facts.followed || a_facts.against ? Missed::kMark : Missed::kStart;
	}
	// Fallout4.esm. In the order 200 starts them.
	inline constexpr std::uint32_t INST_KICK_OUT = 0x16D036;
	inline constexpr std::uint32_t STARTS[] = {
		0x0E2058,  // Inst301, Synth Retention: it puts the player into the Institute's faction itself
		0x1ED4FA,  // InstituteTeleportEffects
	};
	inline constexpr std::uint32_t FOLLOWS[] = {
		0x0E2058,  // Inst301
		0x0A8258,  // Inst302
		0x02B4E9,  // Inst303
		0x15BD39,  // InstMassFusion
		0x174029,  // Inst307Fight
	};
	inline constexpr std::uint32_t AGAINST[] = {
		0x0229EE,  // MQ302, The Nuclear Option, and each faction's part of it
		0x10C64B,  // MQ302BoS
		0x10C64A,  // MQ302Min
		0x10C64C,  // MQ302RR
		0x0DDFDB,  // Min301
		0x0BDB04,  // MinDefendCastle: the Institute attacks the Castle
		0x0FDC8C,  // BoS303: it starts InstKickOut
		0x173ED9,  // BoS304: it starts MQ302
	};

	// Whether a global's value here is this game's word for the others. a_zeroDone: the row's zeroNeeds stage is done here.
	constexpr bool Says(const Carried& a_row, float a_value, bool a_zeroDone)
	{
		return a_value != 0.0f || a_row.zeroNeeds == 0 || a_zeroDone;
	}

	// The plan of a stage whose friend spoke a line on the way to it (SPOKEN): what that line wrote is written too.
	inline Carry WithSpoken(Carry a_plan, File a_file, std::uint32_t a_quest, std::uint16_t a_stage, std::uint32_t a_loadBits)
	{
		if (a_plan.what == Carry::Do::kSet) {
			for (const auto& row : SPOKEN) {
				if (row.file == static_cast<std::uint8_t>(a_file) && row.quest == a_quest && row.stage == a_stage) {
					a_plan.writes.push_back({ (a_loadBits & 0xFF000000u) | row.global, row.value });
				}
			}
		}
		return a_plan;
	}

	// Does a plan: each write in order, then the stage. Nothing for a plan that waits or skips.
	template <class Write, class Set>
	void DoCarry(const Carry& a_plan, Write a_write, Set a_set)
	{
		if (a_plan.what != Carry::Do::kSet) {
			return;
		}
		for (const auto& write : a_plan.writes) {
			a_write(write.global, write.value);
		}
		a_set();
	}

	// ---- a faction turned by a carried value ----------------------------------------------------------------------------

	// A HOSTILE stage whose script picks the faction it turns on the player by a global the stage carries (CARRIES) has a
	// HOSTILE row for each faction it can pick, and a row here for each saying which value picks it. Power Play's 8
	// (DLC04GangSetup) turns the gang DLC04EnemyGang names, 1 the Disciples, 2 the Operators, 3 the Pack (read in the
	// script: tools/questscan.ps1 -Function DLC04:DLC04MQ05QuestScript.DLC04GangSetup, its three GetValue comparisons, each
	// followed by that gang's SetPlayerEnemy), and the other two stay the player's allies. Held for all three, a friend
	// anywhere in Nuka-World waited for as long as a raider of any gang was within range, most of the place, and the HUD
	// could say the quest waited for a gang on their side. Written by hand, as CARRIES is. Each row is a HOSTILE row, and
	// its global one its stage carries (tests/StageRulesTests.cpp holds both).
	struct HostileWhen
	{
		std::uint8_t  file;         // File: the quest's
		std::uint32_t quest;        // form ID in its file
		std::uint16_t stage;
		std::uint8_t  factionFile;  // File: the faction's, as its HOSTILE row's
		std::uint32_t faction;      // form ID in its file
		std::uint32_t global;       // a global the stage carries, in the quest's file
		float         value;        // the script turns this faction when the global has this value
		bool          only = false;  // ... and none at all when it has any other
	};
	inline constexpr HostileWhen HOSTILE_WHEN[] = {
		{ 0, 0x0229EC, 200, 0, 0x05E558, 0x1E2F27, 0.0f, true },  // MQ207 200: a player who didn't join is thrown out of the Institute; a member isn't
		{ 3, 0x000805, 8, 3, 0x00F438, 0x00D370, 1.0f },  // DLC04MQ05 8: DLC04EnemyGang 1, DLC04GangDisciplesFaction
		{ 3, 0x000805, 8, 3, 0x00F439, 0x00D370, 2.0f },  // 2, DLC04GangOperatorsFaction
		{ 3, 0x000805, 8, 3, 0x00F43A, 0x00D370, 3.0f },  // 3, DLC04GangPackFaction
	};

	// The HOSTILE rows a friend's stage is held for and its landing is told by, given what came with it. a_rows: the
	// stage's (HostileRows). a_carried: the values that came with the stage, as PlanCarry's. a_file: the quest's load bits
	// (the form ID & 0xFF000000), which the globals share. A row HOSTILE_WHEN names stays only when the value that came for
	// its global is the row's; a row it doesn't name always stays. When no named row's value came (nothing came with the
	// stage, an older session file's; or a value no row is for), every row stays: the script could pick any of them, and
	// the hold waits for each, as it did before. A row that is its global's `only` one goes whenever another value came.
	inline std::vector<Hostile> HostileWith(std::vector<Hostile> a_rows, std::span<const GlobalValue> a_carried, std::uint32_t a_file)
	{
		const auto is = [](const HostileWhen& a_when, const Hostile& a_row) {
			return a_when.file == a_row.file && a_when.quest == a_row.quest && a_when.stage == a_row.stage && a_when.factionFile == a_row.factionFile &&
			       a_when.faction == a_row.faction;
		};
		const auto named = [&](const Hostile& a_row) { return std::ranges::any_of(HOSTILE_WHEN, [&](const HostileWhen& a_when) { return is(a_when, a_row); }); };
		const auto picked = [&](const Hostile& a_row) {
			return std::ranges::any_of(HOSTILE_WHEN, [&](const HostileWhen& a_when) {
				if (!is(a_when, a_row)) {
					return false;
				}
				const auto it = std::ranges::find(a_carried, (a_file & 0xFF000000u) | a_when.global, &GlobalValue::global);
				return it != a_carried.end() && it->value == a_when.value;
			});
		};
		std::erase_if(a_rows, [&](const Hostile& a_row) {
			return std::ranges::any_of(HOSTILE_WHEN, [&](const HostileWhen& a_when) {
				if (!a_when.only || !is(a_when, a_row)) {
					return false;
				}
				const auto it = std::ranges::find(a_carried, (a_file & 0xFF000000u) | a_when.global, &GlobalValue::global);
				return it != a_carried.end() && it->value != a_when.value;
			});
		});
		if (std::ranges::any_of(a_rows, picked)) {
			std::erase_if(a_rows, [&](const Hostile& a_row) { return named(a_row) && !picked(a_row); });
		}
		return a_rows;
	}
}
