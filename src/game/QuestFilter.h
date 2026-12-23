#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <utility>

// Which of the game's quests a session shares, by what the game's files say about each one: the type it
// is filed under, whether it has objectives, and the name its designers gave it. Kept free of the game so
// it can be tested; QuestSync reads these off TESQuest.
namespace QuestFilter
{
	// A quest as the filter sees it.
	struct Quest
	{
		std::uint32_t    formId = 0;
		std::int8_t      type = 0;               // QUEST_DATA::questType
		bool             hasObjectives = false;  // it has objectives at all, shown or not
		std::string_view editorId;               // the designers' name for it (TESQuest::formEditorID)
	};

	// QUEST_DATA::questType values that are shared: main quest, the four factions, side quests
	// and DLC quests. 0 is "none" (internal quests) and 6 is "miscellaneous" (radiant/ambient).
	inline bool IsSharedType(std::int8_t a_type)
	{
		return a_type > 0 && a_type != 6;
	}

	// The factions' last quests, which the game files under no type (0, like its internal quests). They
	// are shared with the rest of the story when the host shares it; their stages award achievements.
	// Fallout4.esm: Inst305 "Powering Up", BoS302 "Blind Betrayal", BoS304 "Ad Victoriam".
	inline constexpr std::array<std::uint32_t, 3> STORY_FINALES{ 0x000A274B, 0x000B9F9D, 0x00173ED9 };

	inline bool IsFinale(const Quest& a_quest)
	{
		return a_quest.type == 0 && std::ranges::find(STORY_FINALES, a_quest.formId) != STORY_FINALES.end();
	}

	// An editor id without the add-on's prefix an add-on's files give theirs: DLCnn or DLCnn_ (DLC03DialogueFarHarbor,
	// DLC04_DialogueNukaTown, DLC01RESceneKMK02). One with no such prefix as it is.
	inline std::string_view WithoutAddOnPrefix(std::string_view a_editorId)
	{
		if (a_editorId.starts_with("DLC")) {
			auto        rest = a_editorId.substr(3);
			std::size_t digits = 0;
			while (digits < rest.size() && std::isdigit(static_cast<unsigned char>(rest[digits]))) {
				++digits;
			}
			if (digits > 0) {
				rest.remove_prefix(digits);
				if (rest.starts_with("_")) {
					rest.remove_prefix(1);
				}
				return rest;
			}
		}
		return a_editorId;
	}

	// Whether this is a name the game gives its dialogue quests: Dialogue<Place> (DialogueDiamondCity,
	// DialogueGoodneighbor, DialogueDiamondCityEntrance), after the add-on's prefix in an add-on's files
	// (DLC03DialogueFarHarbor, DLC04_DialogueNukaTown).
	inline bool IsDialogueName(std::string_view a_editorId)
	{
		return WithoutAddOnPrefix(a_editorId).starts_with("Dialogue");
	}

	// A dialogue quest: what a place's people say and the scenes they play, which the game files under no
	// type (0) with no objectives (nothing of it is ever in the Pip-Boy), and names Dialogue<Place>. Some
	// of their stages change the world on the story's way: Diamond City's entrance scene (Piper and Danny
	// Sullivan at the intercom, DialogueDiamondCityEntrance) opens the city's gate at its 32, and without
	// it a friend's gate stays shut where the host's opened. So they are shared with the rest of the story
	// when the host shares it. With no objective ever shown, such a quest counts as started once it is
	// running or has stages done, its stages aren't steps in order (only one done here is past), and once
	// it ran and stopped it is over (see QuestSync). The game's other quests under no type stay its own:
	// its random encounters, companions' talks, tutorials and dungeons are each game's, or run in the
	// background with nothing to show for them.
	// A few of the game's dialogue quests are filed under a shared type instead (DialogueConcordArea, a main quest;
	// BoSDialoguePoliceStation, a Brotherhood quest: Haylen and Rhys's scenes at the Cambridge Police Station, which
	// decide what Danse has to say there). The type shares them, but they have no objective that is ever shown, so a game
	// that only has them running never counted them as started and their stages were never reported: in 0.23.1 the
	// friend's game played the scene on the host's Haylen and Rhys, stopped at its 30 while the host's reached 40, and
	// Danse had nothing to say to the friend (GitHub issue 638). Such a quest names Dialogue after an add-on's prefix and
	// at most a short faction prefix (BoS), and has no objectives.
	inline bool IsTypedDialogueName(std::string_view a_editorId)
	{
		const auto name = WithoutAddOnPrefix(a_editorId);
		const auto at = name.find("Dialogue");
		if (at == std::string_view::npos || at > 4) {
			return false;
		}
		return std::ranges::all_of(name.substr(0, at), [](char a_char) { return std::isalpha(static_cast<unsigned char>(a_char)) != 0; });
	}

	inline bool IsDialogue(const Quest& a_quest)
	{
		if (a_quest.hasObjectives) {
			return false;
		}
		return a_quest.type == 0 ? IsDialogueName(a_quest.editorId) : IsSharedType(a_quest.type) && IsTypedDialogueName(a_quest.editorId);
	}

	// A quest by the file it comes from (StageRules::File: 0 Fallout4.esm, 1 DLCCoast.esm, 2 DLCRobot.esm, 3
	// DLCNukaWorld.esm) and its form ID there, load index masked off (an add-on's is the player's load order's).
	struct Local
	{
		std::uint8_t  file;
		std::uint32_t quest;
	};

	// Side quests the game files under a shared type that each game fills its own way, as a radiant: the story manager
	// starts them (the quest's own event, ENAM, or a story manager quest node) and at least one of their aliases is
	// filled by its conditions or from that event: the settlement that asks, the place to clear, the caches, the rival
	// boss. Each game picks its own, so a friend's stage of one means nothing here, and set here it started the quest with
	// this game's own targets (up to 0.11.0). So they are never shared by their quest: each player's own, as the radiants
	// that src/game/RadiantRules.h leaves alone (it decides the radiants it lists, by file and form ID). Generated by
	// tools/questscan.ps1 -PerGame from the game's files: the shared-type quests with objectives the story manager starts
	// with such aliases, but RadiantRules.h's. Sorted by file and form ID.
	// Four of the quests it once listed are RadiantRules's now, shared by their run (RadiantSync) as the Minutemen's
	// settlement requests: by their aliases, those filled with the game's own references and locations only (no actor
	// made at runtime): DN121 and DN151 (Saugus Ironworks and Weston Water Treatment, the settlement that asked from the
	// event), and DLC03WorkshopRadiantOwned02 and 04. Nuka-World's gang jobs on one person (Kill and Collar Rival Boss, Kill and
	// Collar Troublemaker) are RadiantRules's too, a raider's only (RadiantRules::RAIDER_JOBS). Kept: the cache jobs
	// (StealCache, DefendCache) make their attackers and defenders at runtime, roll the enemy faction in each game (its 11
	// turns that one on the player) and turn a random encounter's trigger off and on; the raids take the raided settlement
	// from the player at their 20 (all four, SetOwnedByPlayer(False)) and set their gang up only from the story event's
	// value (OnStoryScript), which a run started with forced fills never has. Nine more are RadiantRules's since:
	// Automatron's Rogue Robot jobs, shared by their run with the owner's robots standing in every game (Entry::spawned)
	// and one run per trigger (RadiantRules::TRIGGERED), the Brotherhood's robot assault the last of them (its vertibird,
	// pilot and gunner the owner's too, as its soldiers are). The others make NPCs at runtime (the raids' raiders and
	// defenders), as the attacks RadiantRules leaves alone. Far Harbor's other two settlement requests
	// (DLC03WorkshopRadiantOwned01 and 03) are RadiantRules's since too: settlement attacks, shared from the session's host
	// only (Entry::attack).
	inline constexpr Local PER_GAME[] = {
		{ 3, 0x00DB37 },  // DLC04RaidWipeOut: event SCPT; aliases 1 by conditions, 2 from the event, 8 made at runtime
		{ 3, 0x014352 },  // DLC04RaidChaseOff: event SCPT; aliases 3 by conditions, 2 from the event, 3 made at runtime
		{ 3, 0x016E18 },  // DLC04RaidSubdue: event SCPT; aliases 2 by conditions, 2 from the event, 8 made at runtime
		{ 3, 0x019088 },  // DLC04RaidCoerce: event SCPT; its 20 takes the raided settlement from the player (SetOwnedByPlayer(False), DLC04MQ04 130): a friend's game must not lose theirs for the host's raid
		{ 3, 0x01B170 },  // DLC04_RQ_StealCache: event SCPT; its 0 makes the attackers and defenders at runtime and rolls the enemy gang in each game, its 11 SetPlayerEnemy's that gang
		{ 3, 0x02191C },  // DLC04_RQ_DefendCache: event SCPT; the same: spawns made and the enemy gang rolled in each game
	};

	inline bool IsPerGame(std::uint8_t a_file, std::uint32_t a_quest)
	{
		return std::ranges::binary_search(PER_GAME, std::pair{ a_file, a_quest }, {}, [](const Local& a_local) { return std::pair{ a_local.file, a_local.quest }; });
	}

	// Quests SAFE leaves out whatever the rule it is made by (below) says: a backstop. Six are quests the rule passes that
	// are each player's all the same (tools/questscan.ps1 -Safe prints them as "denied:": HC_Manager, CZ_Arena and the
	// four DLC04 bookkeeping quests). The other three the rule leaves out by itself: MQ101 and DogmeatQuest for a stage
	// (empties the inventory, AllowCompanion), the Last Plank's room for running again with each rent; they stay here in
	// case the rule changes.
	inline constexpr Local DENIED[] = {
		{ 0, 0x00080E },  // HC_Manager: survival mode's, each game's difficulty
		{ 0, 0x01ED86 },  // MQ101: the opening, War Never Changes (every player's own; StageRules::IsOpening)
		{ 0, 0x020748 },  // CZ_Arena: the Combat Zone's fight, its fighters filled by its script in each game
		{ 0, 0x06DFAF },  // DogmeatQuest: each player's own dog (the shared MQ105 410 runs its 1 and 4, his recruit, in each game; its other stages are his dialogue's recruits and dismissals and his bark triggers)
		{ 1, 0x04DE89 },  // DLC03DiallogueLastPlankRental: the Last Plank's room in Far Harbor, rented and slept in by each player: its 1 shows "sleep in the bed", its 100 (the bed used) hides it and stops it; the room is paid for in the renter's game, and each rent runs it again (repeatable)
		{ 3, 0x032A4A },  // DLC04MQ04_RaiderOutpostTracker: each game's own raider outposts, their perks, the achievement
		{ 3, 0x03C5A7 },  // DLC04PowerTracker: Nuka-World's park power, kept by each game's scripts
		{ 3, 0x0447E8 },  // DLC04ParkPopulationHandler: who stands in the parks, each game's
		{ 3, 0x044993 },  // DLC04CollectVassalIncomeMiscQuest: a player's tribute from their raided settlements
	};

	// Quests flagged neither run-once nor start-enabled (TESQuest::data.flags) that the rule below takes as run-once all the
	// same: the repeatable flag is all that keeps them out of SAFE, and the game starts each from one place that does not
	// start it again, or a second run there is nothing but its own stage (no actor or item made at runtime travels). Each
	// read in the game's files (tools/questscan.ps1 -Safe prints them with their verdict), with what starts it. QuestActors'
	// gate takes them as run-once too (QuestActors::Quest::runsOnce: a second run's alias would be the first's on the wire).
	// tools/questscan.cs reads this table. Sorted by file and form ID.
	inline constexpr Local RUNS_ONCE[] = {
		{ 0, 0x028657 },  // MS01MiscObj, Wasteland Refrigerator: MS01 10 starts it (or a caravan trader's tip, RETravelKMK08 40 and RETravelKMK12), MS01 100 or 1000 stops it; one objective, no alias made at runtime
		{ 0, 0x0704F4 },  // MS01MiscObjSold, Save From Bullet: only MS01 70 starts it (MS01 starts with the game and runs once there), its 20 (set by MS01 900) stops it; one objective, no alias made at runtime
		{ 0, 0x0ADCE7 },  // DN053, Virgil's Lab act III: started by DN053_ChangeLocation (run once: the lab's first entry, in The Glowing Sea) or by MQ206 1200 setting its 20 (the story's, once); a second run (Virgil killed before MQ206 1200, which stopped it at 255) is its own 10 and 20 alone, nothing made at runtime
		{ 0, 0x0C5093 },  // DN019JoinCult, Join the Cult: only DN019 10 starts it (DN019 starts with the game and runs once), and nothing stops it; nothing made at runtime
		{ 0, 0x0FCB15 },  // DN143, Vault 75: only the vault's entry trigger starts it (DefaultRefOnTriggerEnter: its 100, then the trigger deletes itself), and nothing stops it (800 completes it); what its aliases make are the four ID cards in its key holders' inventories
	};

	inline bool IsRunsOnce(std::uint8_t a_file, std::uint32_t a_quest)
	{
		return std::ranges::binary_search(RUNS_ONCE, std::pair{ a_file, a_quest }, {}, [](const Local& a_local) { return std::pair{ a_local.file, a_local.quest }; });
	}

	// Quests no session shares by their type that the host's sQuests = safe shares with the story
	// (Protocol::QuestRule::kSafe; only with sStory = shared too): misc quests (type 6: Diamond City's and
	// Goodneighbor's errands, the pointers to a quest's giver) and quests under no type with objectives (Far Harbor's
	// and Nuka-World's own stories, Nuka-World's main line DLC04MQ03 among them) that a friend's stage can be set on
	// here as it is, by a rule read off the game's files: a quest of the game's masters with objectives that is no
	// radiant (RadiantRules.h), no PER_GAME and no companion's by its name; runs once or is started with the game (or is
	// in RUNS_ONCE);
	// whose every alias is fixed (a forced reference or location, a unique actor, another quest's alias, one its
	// scripts fill, or made at or found from one of those: none filled from the story manager's event or by its
	// conditions, so it is the same in every game); and none of whose stages does any of these, in its own fragment, a
	// script function it calls (its quest's script through kmyQuest, a parent's, a script a property or local is typed
	// with) or a stage of a quest no session shares by its type that it sets or starts, followed as -Moves follows
	// them: names a companion's affinity (an argument named *Affinity* or CA_*, a call named *Affinity*); calls
	// SetCompanion, DismissCompanion, AddToPlayerFaction, SetAvailableToBeCompanion, SetPlayerTeammate, AllowCompanion,
	// DisallowCompanion, ClearCompanion, ReleaseCompanion or Dogmeat's, or sets a stage of a companion's quest; calls
	// SetEnemy, SetAlly or SetPlayerEnemy, or puts an actor in or out of a PlayerEnemy or PlayerAlly faction; calls
	// SetOwnedByPlayer (a settlement's owner); calls RemoveAllItems or UnequipAll on the player; sends a story event
	// (the story manager starts quests from it with each game's own picks); starts a quest each game runs its own way
	// (a radiant, PER_GAME, a repeatable quest or one with an alias each game fills), by Start or by setting a stage of
	// one the game doesn't start itself: a friend's game would start it there, unshared (DLC04DialogueRaiderBossOperators
	// is left out so; tools/questscan.cs ALLOW_STARTS lets one such start through, each with why: DN054's Atom Cats radio
	// station, each game's own as every radio station is; DN123's Skylanes assault, shared by its run while DN123 is,
	// Encounters::DRIVERS). A fixed, run-once quest it
	// starts runs in the friend's game as the friend plays it. A stage 0 that is a developer's quickstart is not read
	// (MS07's, BoSM04Postquest's): no start-up stage, its fragment moves the player to a marker, and nothing in the
	// game's files sets it (no script that holds the quest, nor one of its own, its aliases' or a fragment whose owning
	// quest it may be, sets its 0 or lets it out of reach; no scene sets it; none reads it by its form ID), so only a
	// console sets it; StageRules' kDebug row never sets it from a friend's game. What it does not see: a scene a stage
	// starts, a timer or event a script waits for, a call through a variable whose type has no script (an ObjectReference property's attached script), a quest matched by
	// no property name, anything else a script changes (MQ00MamaMurphy 700 kills her with KillEssential: a death every
	// game shares anyway). A shared quest's stage it sets is not followed: that stage reaches a friend's game as the
	// story's, SAFE or not. Less DENIED. And, by the maintainer's choice, the quests whose stages turn a faction hostile
	// or friendly, make the player a faction's enemy or give or take a settlement (tools/questscan.cs ALLOW_OUTCOMES,
	// each with why: DN036's Egret Tours Marina, DN049's robot shops, Far Harbor's settlements S01, S02 and FF01, the
	// Institute's Acadia quest, DLC03_ADV017, the Nucleus's talks, Kiddie Kingdom, Nuka-Town's traders, Far Harbor's
	// endings and kick-outs: the Nucleus's nuke and the wind farm's handlers, the Children of Atom's kick-out, the Atom
	// fight's stop and Acadia's defence; Nuka-World's Safari Adventure and the raiders' kick-out, which also turns Gage
	// on the player when he was a companion, ALLOW_KICKOUTS; and since 2026-11-11 Combat Zone, the end of The Big Dig,
	// Harvey and the Hubologists): one player's outcome is both players', as the shared story's kick-outs already are,
	// and with sQuests = story each keeps their own. The chooser decides for both. For those the rule lets such a stage
	// through (and what a settlement's own workshop scripts do once it is given or gains a settler, and someone made
	// available as a companion: Cait, Hancock) and holds for everything else; a stage of theirs that turns a faction on
	// the player is StageRules' HOSTILE's, held while any of that faction is near this player and never skipped. Their
	// stages that move or charge the player are StageRules' as the story's are (the Hubologists' sessions each player
	// has alone are kOwn there); an item a stage gives is given in each game, as for
	// every shared quest. A stage with a StageRules kPays or kEach row is not judged: a payment is skipped whole in a
	// friend's game (FFDiamondCity08 100, Sheffield's Nuka-Cola and its affinity event) and a companion's owner's stage
	// is marked done there without its script (MQ202NickPostSurgery 90); AllowCompanion with neither
	// MakeCompanionIfNoneCurrently nor ForceCompanion only lets the actor be recruited again (no companion change:
	// MQ202NickPostSurgery 100, MS07c's 290-305, BoS302's 255); and MQ202NickPostSurgery 100's affinity conditions
	// (Valentine_AffinityCondition_HatredAllowed, Valentine_MurderToggle) are left unjudged by hand (tools/questscan.cs
	// SKIPPED_BY_HAND): the story's MQ204 200 sets them in every game through its 95 anyway. Generated by tools/questscan.ps1
	// -Safe from the game's files (and DENIED, PER_GAME, RadiantRules.h and StageRules.h), which lists what it found in each
	// quest it left out for a stage. Sorted by file and form ID. The quests the rule passes but for their objectives are
	// SILENT's (below).
	inline constexpr Local SAFE[] = {
		{ 0, 0x02074B },  // CZ
		{ 0, 0x02125F },  // FFDiamondCity03
		{ 0, 0x0229FC },  // MS07
		{ 0, 0x0254B7 },  // DN154
		{ 0, 0x028657 },  // MS01MiscObj
		{ 0, 0x04542B },  // DN049
		{ 0, 0x048516 },  // DN054
		{ 0, 0x04ACE8 },  // CZMisc
		{ 0, 0x04F623 },  // FFDiamondCity01Misc
		{ 0, 0x0502AC },  // FFDiamondCity08
		{ 0, 0x0684D0 },  // DN123
		{ 0, 0x0704F4 },  // MS01MiscObjSold
		{ 0, 0x0747C9 },  // MS16MiscObj
		{ 0, 0x084E40 },  // MS13MarowskiRevenge
		{ 0, 0x087304 },  // BoSM01Pointer
		{ 0, 0x08FCED },  // DN036
		{ 0, 0x099E5D },  // Vault81Tour
		{ 0, 0x09AC24 },  // MS19MiscSeeForsythe
		{ 0, 0x09F09F },  // FFDiamondCity07FIN
		{ 0, 0x0A07F3 },  // ReconScopeQuest
		{ 0, 0x0AD463 },  // Min01Misc
		{ 0, 0x0ADCE7 },  // DN053
		{ 0, 0x0C44D7 },  // FFDiamondCity11
		{ 0, 0x0C5093 },  // DN019JoinCult
		{ 0, 0x0E9914 },  // DN070
		{ 0, 0x0EBE71 },  // MQ00MamaMurphy
		{ 0, 0x0EC4D9 },  // MS09MiscParsons
		{ 0, 0x0F491A },  // MS09MiscJackReward
		{ 0, 0x0FAC86 },  // MQ202NickPostSurgery
		{ 0, 0x0FCB15 },  // DN143
		{ 0, 0x1073CE },  // DN138
		{ 0, 0x10CB94 },  // FFGoodneighbor03
		{ 0, 0x10D5A7 },  // FFGoodneighbor04
		{ 0, 0x10E695 },  // DN036_Post
		{ 0, 0x1120DE },  // FFGoodneighbor05
		{ 0, 0x1160B3 },  // FFGoodneighbor06
		{ 0, 0x12221F },  // FFBunkerHill03
		{ 0, 0x122220 },  // FFBunkerHill01
		{ 0, 0x122221 },  // FFBunkerHill02
		{ 0, 0x1243D6 },  // DN083_Barney
		{ 0, 0x1323AB },  // FFGoodneighbor07
		{ 0, 0x1338B9 },  // V81_04
		{ 0, 0x14191C },  // FFDiamondCity02
		{ 0, 0x142434 },  // FFDiamondCity04
		{ 0, 0x1437DB },  // FFDiamondCityWantedPosterMisc
		{ 0, 0x143A15 },  // MS17MiscCovenant
		{ 0, 0x144F6E },  // BoS100MiscCambridge
		{ 0, 0x145722 },  // BoSM04Postquest
		{ 0, 0x1488F7 },  // MS19MiscVault81
		{ 0, 0x148BAC },  // MS10MiscTrinityTower
		{ 0, 0x14B718 },  // MS05MiscSalem
		{ 0, 0x14CE61 },  // MS11MiscCharleston
		{ 0, 0x14CE64 },  // DN079MiscObj
		{ 0, 0x18F961 },  // MS02MiscObjective
		{ 0, 0x1B2B08 },  // BoSFFMaster
		{ 0, 0x1DA041 },  // DNMessageInABottleQuest
		{ 0, 0x219B92 },  // DN120Misc
		{ 0, 0x224D29 },  // MS14Misc
		{ 0, 0x2269A9 },  // BoSStoragePointer
		{ 1, 0x004C8E },  // DLC03CoA_DialogueNucleus
		{ 1, 0x00A990 },  // DLC03FarHarborFF03a
		{ 1, 0x00A991 },  // DLC03FarHarborS01
		{ 1, 0x00A992 },  // DLC03FarHarborM01
		{ 1, 0x00AEC3 },  // DLC03FarHarborS02
		{ 1, 0x00AEC4 },  // DLC03FarHarborFF03b
		{ 1, 0x013F38 },  // DLC03Acadia_Institute_Misc
		{ 1, 0x013F3A },  // DLC03Acadia_Institute
		{ 1, 0x0140FC },  // DLC03KyeDialogue
		{ 1, 0x02039A },  // DLC03FarHarborFF03c
		{ 1, 0x0203CC },  // DLC03Acadia_RR
		{ 1, 0x02399F },  // DLC03FarHarborS03
		{ 1, 0x023ACA },  // DLC03FarHarborFF02
		{ 1, 0x023ACB },  // DLC03FarHarborFF01
		{ 1, 0x02C687 },  // DLC03_ADV017
		{ 1, 0x030CBC },  // DLC03CoA_FFNucleus01_Misc
		{ 1, 0x03389A },  // DLC03_V118_Intro
		{ 1, 0x036761 },  // DLC03_V118_MiscObjectives
		{ 1, 0x038A72 },  // DLC03MQ06a_HCSynthQuest
		{ 1, 0x03A446 },  // DLC03MQElliePostQuest
		{ 1, 0x040AF0 },  // DLC03MQ06_PlayerExitWindFarm
		{ 1, 0x040B06 },  // DLC03MQNickPostQuest
		{ 1, 0x0423AA },  // DLC03Acadia_BoS_Misc
		{ 1, 0x045F87 },  // DLC03FarHarborFF03a_Misc
		{ 1, 0x045F88 },  // DLC03FarHarborFF01_Misc
		{ 1, 0x046022 },  // DLC03FarHarborFF03b_Misc
		{ 1, 0x048644 },  // DLC03FarHarborS03_Misc
		{ 1, 0x048645 },  // DLC03FarHarborFF03c_Misc
		{ 1, 0x048C0E },  // DLC03FarHarborS02_Misc
		{ 1, 0x048C0F },  // DLC03FarHarborS01_Misc
		{ 1, 0x04B129 },  // DLC03_V118_Quest2
		{ 1, 0x04B1B8 },  // DLC03CoA_FFNucleus03_Misc
		{ 1, 0x04B1B9 },  // DLC03CoA_AtomM02_Misc
		{ 1, 0x04D2F5 },  // DLC03PostQuestTreasureDig
		{ 1, 0x04DA97 },  // DLCMQ04RewardMisc
		{ 1, 0x04DF30 },  // DLC03VisitLongFellowsCabin
		{ 1, 0x04E779 },  // DLC03FarHarborM03
		{ 1, 0x04E77A },  // DLC03FarHarborM02
		{ 2, 0x00AEDD },  // DLC01DialogueQuest
		{ 3, 0x000803 },  // DLC04MQ03
		{ 3, 0x000805 },  // DLC04MQ05
		{ 3, 0x000806 },  // DLC04MS01
		{ 3, 0x00CBD0 },  // DLC04DialogueHubologists
		{ 3, 0x01AABF },  // DLC04DialogueSettlement
		{ 3, 0x01E34B },  // DLC04GZMiscObjective
		{ 3, 0x0243A5 },  // DLC04DialogueHarvey
		{ 3, 0x025AE6 },  // DLC04MQ04MasonSceneQuest
		{ 3, 0x0260E2 },  // DLC04SafariAdventureQuest
		{ 3, 0x026169 },  // DLC04MQ04DixieSceneQuest
		{ 3, 0x027704 },  // DLC04RaiderKickout
		{ 3, 0x02B019 },  // DLC04MS01MiscObjectiveHolder
		{ 3, 0x0337CC },  // DLC04PrestonWipeOutRaiders
		{ 3, 0x03684E },  // DLC04_BottlingPlantMAIN
		{ 3, 0x03684F },  // DLC04_KiddieKingdomMain
		{ 3, 0x03AC61 },  // DLC04SettlementFF02
		{ 3, 0x03C5FA },  // DLC04FF01MiscObjectiveHolder
		{ 3, 0x04990A },  // DLC04MQ05Cleanup
		{ 3, 0x051012 },  // DLC04ShankMiscObjective
	};

	inline bool IsSafe(std::uint8_t a_file, std::uint32_t a_quest)
	{
		return std::ranges::binary_search(SAFE, std::pair{ a_file, a_quest }, {}, [](const Local& a_local) { return std::pair{ a_local.file, a_local.quest }; });
	}

	// Quests the rule above passes but for their objectives, which the host's sQuests = safe shares too: a place's own
	// quest (DN035, the Vault 114 gear door's DN142, the Castle's waves DN029*), the Prydwen's arrival (BoSEnable), the
	// add-ons' fights (DLC03MQ02Fight), Far Harbor's endings and kick-outs that SAFE's outcome rule lets through (the
	// Nucleus's nuke and the wind farm's handlers, the Children of Atom's kick-out, the Atom fight's stop, Acadia's
	// defence), and the base game's kick-outs and faction outcomes, the chooser's for both
	// (tools/questscan.cs ALLOW_OUTCOMES: BoSKickOut, BoSKickOutSoft, RRKickOut, Mass Fusion's DN084 and its final
	// battles, the airport battle Inst307Fight, BoSDansePostGame, MS07cEddiePostQuestLines, DN028, DN117; their
	// stages that turn a faction on the player are StageRules::HOSTILE's, held while any of it is near, and the ones
	// that dismiss the faction's companion StageRules::DISMISSES', which take this player's own as the game's do, said once first).
	// With no objective a quest shows nothing, so one is shared as a dialogue quest
	// is (QuestSync): started here once a friend's stage of it is set, its stages taken in any order, dropped once it
	// ran and stopped. Less those that are no content both players should share, by name (tools/questscan.cs's
	// DENY_PATTERNS: the game's systems, achievements, patches, tutorials, items and holotapes it hands out, the
	// player's own state, debug quests, ambient chatter and scenes, companions', bookkeeping other quests use, random
	// encounters, workshops) or read by hand (its DENY_SILENT, each with why: a companion's affinity or greeting, the
	// player's faction rank or a faction's hostility to them, gear or tokens of the player's own, the memory lounger,
	// the Gauntlet, DN151's tracker), less those whose stage stops the quest below a stage that does more (MS07Intro's
	// 350 below its 400: a friend catching up is sent the host's stages done before the session lowest first, the game
	// keeping no order of them, and the 350 would stop it there before the 400 ran; a stage that only fails or
	// completes the objectives and stops is a stop, RRAct3Pickup's 9000; a stage a friend's game never sets,
	// StageRules::HOST_TIMERS, FFGoodneighbor08's 300, never stops it there), less the ones with no stages (nothing to
	// share), less DENIED. The quests that teleport the player or their companion are shared with StageRules rows
	// (kMoves: the follow offer, nobody moved without it): RRAct3Pickup's quickstarts into the Institute (1 and 2),
	// InstituteTeleportEffects 10 (X6-88 moved to the relay), DN136_Attack 10 (the Brotherhood's route teleports the
	// companion and Dogmeat in); DNPrime_BoS304 and MQ302Post move Prime, the synths and the faction leaders, never
	// the player. Goodneighbor's gate guards (FFGoodneighbor08) run on the host's timer: StageRules::HOST_TIMERS (its
	// 25, 200 and 300 only the host's game reports and no game takes; its 1000, the shutdown stage, only the host's
	// game reports and every game takes). The rule's start of a quest each game runs its own way leaves out the
	// change-location hooks that send a
	// Minutemen request's story event (DN121_ChangeLocation, DN151_ChangeLocation) or start the repeatable DN017
	// (DN053_ChangeLocation is in: DN053 is read as run once, RUNS_ONCE). The cult's DN019, which starts
	// DN019JoinCult, is left out: its 100 (ResetLocation) turns the cult on the player with no HOSTILE row and disables
	// its boss, each game's own. ALLOW_OUTCOMES holds here too (2026-11-11): Far Harbor's master quest DLC03MQ00 (its kick-out, 100), the
	// Nucleus's door DLC03CoA_DialogueNucleusEntrance (its guards, the Children of Atom's kick-out; its 250 stopping it
	// below its 750 read by hand: STOPS_EARLY_READ), Automatron's master quest DLC01MasterQuest (its name no reason: it
	// is no bookkeeping), the Mechanist's lair DLC01Lair and DLC01Lair_ChangeLocation, which starts it, and Sierra
	// Petrovita's attack DLC04MS01SierraAttacks; a stage of theirs that turns a faction on the player is StageRules'
	// HOSTILE's. A quest's own actors made at a marker (a "created" alias) are made in each game. Their stages that move or
	// charge the player are StageRules' as the story's are; the stages ScriptDoors works (DN142 50, BoSEnable 15) are
	// its own, with either setting. Generated by tools/questscan.ps1 -Safe, which prints them after SAFE with what it
	// denied and why. Sorted by file and form ID.
	inline constexpr Local SILENT[] = {
		{ 0, 0x01D7FD },  // DN017_Overrides
		{ 0, 0x01D806 },  // DN092
		{ 0, 0x01E5E7 },  // BoSDansePostGame
		{ 0, 0x026AA0 },  // DN120
		{ 0, 0x02AFE9 },  // BoSPAMPostGame
		{ 0, 0x02B759 },  // DN058
		{ 0, 0x03479A },  // DN102
		{ 0, 0x03C605 },  // RelayTowerQuest
		{ 0, 0x0423D5 },  // DN046
		{ 0, 0x0423D6 },  // DN046_ChangeLocation
		{ 0, 0x043A4A },  // DN001BADTFL
		{ 0, 0x045770 },  // DN050
		{ 0, 0x046BB5 },  // DN131
		{ 0, 0x054E26 },  // MS16BobbiDialogue
		{ 0, 0x05F816 },  // MS07bPostQuest
		{ 0, 0x064C66 },  // DN009_MQ205
		{ 0, 0x0684D2 },  // DN123_ChangeLocation
		{ 0, 0x069813 },  // DN080_ChangeLocation
		{ 0, 0x06D646 },  // DN084
		{ 0, 0x06F08A },  // DN130
		{ 0, 0x0724E6 },  // MS02Donny
		{ 0, 0x07E1BB },  // DN028
		{ 0, 0x082615 },  // DN117
		{ 0, 0x083C24 },  // ParkerQuinnQuest
		{ 0, 0x08651F },  // MinVsInstCleanUp
		{ 0, 0x08B80D },  // DN160
		{ 0, 0x095E76 },  // DN131_Commons
		{ 0, 0x0ABF55 },  // DN029FirstWave
		{ 0, 0x0ADCA6 },  // DN029SecondWaveA
		{ 0, 0x0AE44C },  // DN029SecondWaveB
		{ 0, 0x0AEC4E },  // DN053_ChangeLocation
		{ 0, 0x0BACBC },  // DN119Fight
		{ 0, 0x0D39B9 },  // DN024
		{ 0, 0x0D51C1 },  // DN129
		{ 0, 0x0E5593 },  // DN020
		{ 0, 0x0E75B7 },  // DN031
		{ 0, 0x0EF40C },  // DN035
		{ 0, 0x0F8D39 },  // DN084_BoS303Battle
		{ 0, 0x0F8D3A },  // DN084_Inst303Battle
		{ 0, 0x0FF3C2 },  // DN011
		{ 0, 0x1026A7 },  // DN033
		{ 0, 0x10B9D7 },  // DN116
		{ 0, 0x11132E },  // DN070_ChangeLocation
		{ 0, 0x112D0F },  // DN165_ChangeLocation
		{ 0, 0x112D10 },  // DN165
		{ 0, 0x114C74 },  // DN077
		{ 0, 0x121D0C },  // DN136_Attack
		{ 0, 0x12D059 },  // DN045
		{ 0, 0x138442 },  // CZPostQuest
		{ 0, 0x13B747 },  // DN142
		{ 0, 0x144FCA },  // MS07cEddiePostQuestLines
		{ 0, 0x145676 },  // FFDiamondCity09
		{ 0, 0x14A24C },  // MS07cTapes
		{ 0, 0x14DCFE },  // MS07bGrasshopper
		{ 0, 0x15DE65 },  // FFGoodneighbor08 (its timer's stages are the host's: StageRules::HOST_TIMERS)
		{ 0, 0x162A3E },  // BoS303LL
		{ 0, 0x16426D },  // BoSKickOutSoft
		{ 0, 0x165A54 },  // Inst305MeetingUpdate
		{ 0, 0x16854F },  // MS05BTapes
		{ 0, 0x168550 },  // MS05BPostQuest
		{ 0, 0x16C207 },  // RRKickOut
		{ 0, 0x16D8C7 },  // DN015Puzzle
		{ 0, 0x16FF04 },  // BoSKickOut
		{ 0, 0x16FF4D },  // MS07cKeypad
		{ 0, 0x174029 },  // Inst307Fight
		{ 0, 0x175F1D },  // Inst307FightVertibirds
		{ 0, 0x176E24 },  // DNPrime_BoS304
		{ 0, 0x17BEC6 },  // BoS304Vertibird
		{ 0, 0x17D863 },  // FFDiamondCityEndGame
		{ 0, 0x17F1E7 },  // BackBayPOIQuest01
		{ 0, 0x1851A0 },  // BoSEnable
		{ 0, 0x185E58 },  // RRAct3Pickup
		{ 0, 0x1870D0 },  // UFOCrashQuest
		{ 0, 0x19E063 },  // DN081_Mahkra
		{ 0, 0x1A52FE },  // DN052_GNN
		{ 0, 0x1A764A },  // DN147_WaldenPond
		{ 0, 0x1A8A0E },  // DiamondCitySuperMutantIntro
		{ 0, 0x1AB5C5 },  // DN159
		{ 0, 0x1B4BD8 },  // Fens_EvansWay
		{ 0, 0x1BB216 },  // DN165Exterior
		{ 0, 0x1D5BD8 },  // DN109
		{ 0, 0x1ED4FA },  // InstituteTeleportEffects
		{ 0, 0x215CC7 },  // MQ302Post
		{ 0, 0x21784A },  // BoSPostQuest
		{ 0, 0x21881D },  // DN068
		{ 0, 0x225917 },  // BoSPostQuestMMWon
		{ 0, 0x23E9CC },  // DN088
		{ 0, 0x246ECC },  // MS07cPostQuestTapes
		{ 1, 0x001B3E },  // DLC03MQ00
		{ 1, 0x00215E },  // DLC03MQ01ChangeLocationHandler
		{ 1, 0x004C8F },  // DLC03CoA_DialogueNucleusEntrance
		{ 1, 0x0052B7 },  // DLC03AcadiaDialogue
		{ 1, 0x01445A },  // DLC03M4Quest
		{ 1, 0x015366 },  // DLC03MQ06_NukeHandling
		{ 1, 0x01AC2B },  // DLC03MQ06_WindFarmHandling
		{ 1, 0x0247B3 },  // DLC03AtomM01_EncounterHandler
		{ 1, 0x02B4FF },  // DLC03CoA_FFNucleus03_PumpHandler
		{ 1, 0x02C8B2 },  // DLC03CoA_FFNucleusQuestObjHandler
		{ 1, 0x02E058 },  // DLC03AtomM02Post
		{ 1, 0x0323DE },  // DLC03CoA_Kickout
		{ 1, 0x032C24 },  // DLC03AcadiaDefense
		{ 1, 0x032D34 },  // DLC03_ADV011
		{ 1, 0x034DEA },  // DLC03MQ06_WindFarmBuildingQuest
		{ 1, 0x036762 },  // DLC03_V118_PearlAvery
		{ 1, 0x040A17 },  // DLC03CoA_DialogueNucleusCommandGuard
		{ 1, 0x043822 },  // DLC03MQ02Fight
		{ 1, 0x0439E7 },  // DLC03_V118_StartUp
		{ 1, 0x04A686 },  // DLC03MQ05AcadiaStaging
		{ 1, 0x04B752 },  // DLC03CoA_FFNucleus02_PostQuest
		{ 1, 0x053D16 },  // DLC03Acadia_BoSVertibird
		{ 1, 0x054214 },  // DLC03_ADV08
		{ 1, 0x056B62 },  // DLC03POIBuriedStash
		{ 1, 0x05D37B },  // DLC03AtomM01_CombatStop
		{ 1, 0x05D3E4 },  // DLC03_VimCaptainsBlendQuest
		{ 2, 0x000805 },  // DLC01MQ00
		{ 2, 0x0008BA },  // DLC01MasterQuest
		{ 2, 0x0008BB },  // DLC01Lair
		{ 2, 0x004CD5 },  // DLC01Lair_ChangeLocation
		{ 2, 0x00A162 },  // DLC01FortHagenSatelliteArrayQuest
		{ 2, 0x00AE0D },  // DLC01LairJB
		{ 2, 0x00F8EA },  // DLC01MQ04Post
		{ 2, 0x00FF87 },  // DLC01MQ01Caravan
		{ 3, 0x000808 },  // DLC04Grandchester
		{ 3, 0x01AACD },  // DLC04MQ00Gunners
		{ 3, 0x01AF09 },  // DLC04RaidSelectQuest
		{ 3, 0x0277CC },  // DLC04MQ04KeywordAssignment
		{ 3, 0x0295C8 },  // DLC04GZBattlezone
		{ 3, 0x03578F },  // DLC04MS01Post
		{ 3, 0x035790 },  // DLC04MS01SierraAttacks
		{ 3, 0x035791 },  // DLC04MS01BradbertonDies
		{ 3, 0x03C12C },  // DLC04MQ04ShankFinalSceneOfferQuest
		{ 3, 0x04430B },  // DLC04NukaSodas
		{ 3, 0x044F0A },  // DLC04NWJunkyard
		{ 3, 0x04AC08 },  // DLC04EvanQuest
		{ 3, 0x056DB1 },  // DLC04PostQuestGangDisables
	};

	inline bool IsSilent(std::uint8_t a_file, std::uint32_t a_quest)
	{
		return std::ranges::binary_search(SILENT, std::pair{ a_file, a_quest }, {}, [](const Local& a_local) { return std::pair{ a_local.file, a_local.quest }; });
	}

	// SILENT's quests that are a place's fight in waves and nothing more: their stages wake or enable the wave's enemies,
	// which the session shares as it shares every NPC (one game runs each, the others hold copies of it). Left each game's
	// own (the host's sQuests = story), a wave started in one game woke its enemies there alone: the other game's copies
	// stayed asleep ghosts nobody could hurt, and a wave started there was held at the sleeping enemies' spots, its copies
	// dying where they stood (Nuka-World's RobCo Battlezone on the rig, 2026-11-22). So these are shared with the story
	// whatever sQuests says, as sQuests = safe shares them: every game wakes the same wave. Each read by hand: the Castle's
	// mirelurk waves (DN029FirstWave, DN029SecondWaveA and B), Rotten Landfill's fight (DN119Fight), Far Harbor's fight at
	// the docks (DLC03MQ02Fight, whose stages the story's DLC03MQ02 follows: shared only with the story, as here) and the
	// Battlezone's waves (DLC04GZBattlezone). And Automatron's caravan under the Mechanist's robots (DLC01MQ01Caravan, whose
	// stages the story's DLC01MQ01 follows: shared only with the story, as Far Harbor's): its start-up stage enables Ada (her
	// alias's TryToEnable), the caravan's robots, its dead and the Mechanist's robots, and DLC01MQ01's 2100 starts it only
	// where the campsite's marker isn't loaded. A friend caught up on 2100 standing at the campsite never started it: the
	// caravan's actors came on there only through the host's game (their deaths there, Ada while it ran her), and once the
	// host had gone Ada stayed off, the quest stuck at speaking to her (GitHub #865; the host's start-up stage starts it there
	// only with Porter and Hurtz alive, which WorldSync's KillWaitsForStart sees to). Not a fight whose outcome is a
	// faction's or a settlement's (Acadia's defence, Sierra Petrovita's attack, the airport and Mass Fusion battles): those
	// stay the chooser's, with sQuests = safe.
	// Sorted by file and form ID; each is in SILENT.
	inline constexpr Local FIGHTS[] = {
		{ 0, 0x0ABF55 },  // DN029FirstWave
		{ 0, 0x0ADCA6 },  // DN029SecondWaveA
		{ 0, 0x0AE44C },  // DN029SecondWaveB
		{ 0, 0x0BACBC },  // DN119Fight
		{ 1, 0x043822 },  // DLC03MQ02Fight
		{ 2, 0x00FF87 },  // DLC01MQ01Caravan
		{ 3, 0x0295C8 },  // DLC04GZBattlezone
	};

	inline bool IsFight(std::uint8_t a_file, std::uint32_t a_quest)
	{
		return std::ranges::binary_search(FIGHTS, std::pair{ a_file, a_quest }, {}, [](const Local& a_local) { return std::pair{ a_local.file, a_local.quest }; });
	}

	// The companions' personal quests the game files under no type that a session shares as side quests (with either
	// sQuests, story shared or not): Curie's Emergent Behavior (COMCurieQuest) and MacCready's Long Road Ahead
	// (COMMacCreadyQuest). Each starts in the game of the player the companion is with (CompanionBook: the first to
	// recruit them, held 5 minutes for one who drops) and is set in a friend's game as any shared side quest's stages
	// are, but for the stages whose script is the companion's owner's alone (StageRules kEach: the affinity, the recruit,
	// the companion's perks), of which a friend's game does only the objectives and the world's half (StageRules::EACH).
	// A friend who recruits the companion once they are free carries the quest on: its stages are then their game's own.
	// Nick's Long Time Coming (MS07c), Cait's Benign Intervention (COMCaitQuest) and Danse's Blind Betrayal (BoS302) are
	// shared by their type or as a finale, and Nick's misc quest after the Memory Den (MQ202NickPostSurgery) and Sheffield's
	// Nuka-Cola (FFDiamondCity08) as SAFE's: their stages that would recruit or dismiss a friend's companion are StageRules
	// kEach rows (or kPays) of their own, by hand with the companions' quests. Nick's quest after Long Time Coming
	// (MS07cPostQuest) stays unshared: MS07c's 305 sets its 5 in every game (StageRules::SHARED_SETS_EACH). Sorted by file
	// and form ID.
	inline constexpr Local COMPANION_QUESTS[] = {
		{ 0, 0x027411 },  // COMMacCreadyQuest
		{ 0, 0x16454E },  // COMCurieQuest
	};

	inline bool IsCompanionQuest(std::uint8_t a_file, std::uint32_t a_quest)
	{
		return std::ranges::binary_search(COMPANION_QUESTS, std::pair{ a_file, a_quest }, {}, [](const Local& a_local) { return std::pair{ a_local.file, a_local.quest }; });
	}

	// A live quest's flags (QUEST_DATA::flags) as its record has them. In memory bit 0x1 says that the quest runs (+66A910,
	// ID 2207727, sets it at a start and clears it at a stop), and the record's own 0x1, "starts with the game", is kept at
	// 0x10 (+66ED10, ID 2207785, reads it there). Read as the record's, 0x1 made a quest another one while it ran.
	inline constexpr std::uint16_t RecordFlags(std::uint16_t a_live)
	{
		constexpr std::uint16_t STARTS_WITH_GAME = 0x1, STARTS_WITH_GAME_LIVE = 0x10;
		return static_cast<std::uint16_t>((a_live & ~STARTS_WITH_GAME) | ((a_live & STARTS_WITH_GAME_LIVE) != 0 ? STARTS_WITH_GAME : 0));
	}

	// What says that a quest the game files under no type (0) is a story all the same, read off the quest itself.
	struct Untyped
	{
		std::int8_t   type = 0;
		std::uint16_t flags = 0;       // the record's (RecordFlags of a live quest's)
		std::size_t   objectives = 0;
		bool          journal = false;  // a stage of it writes in the journal (a log entry with text)
		bool          talks = false;    // a scene of it has the player pick a line
	};

	// A story filed under no type: it has an objective, it tells the player something (a journal entry, or a conversation
	// they answer in), and it isn't run again and again (run once, 0x100; or started with the game, 0x1, and not
	// repeatable, 0x8). For quests of other plugins (America Rising 2's whole main story, Vault-Tec Workshop's): of the
	// story masters' 1,086 quests of no type it takes 28, each shared today by a list here, and leaves 5 of SAFE's (no
	// journal and no conversation). It leaves out trackers, settings, radios, random encounters and radiant jobs. The
	// quest classifier's shadow mode asks (docs/QUEST-CLASSIFIER.md), and the plan of a host with bShareModQuests on.
	inline bool IsUntypedStory(const Untyped& a_quest)
	{
		constexpr std::uint16_t STARTS_WITH_GAME = 0x1, REPEATS = 0x8, RUNS_ONCE_FLAG = 0x100;
		const bool              once = (a_quest.flags & RUNS_ONCE_FLAG) != 0 || ((a_quest.flags & STARTS_WITH_GAME) != 0 && (a_quest.flags & REPEATS) == 0);
		return a_quest.type == 0 && a_quest.objectives > 0 && (a_quest.journal || a_quest.talks) && once;
	}

	// Whether a quest can run again: neither run once (0x100) nor started with the game (0x1), which runs on or never.
	inline bool RunsAgain(std::uint16_t a_flags) { return (a_flags & 0x101) == 0; }

	// Whether every run of a quest that can run again is one of its own, shared by its runs: it picks places or people anew each
	// time, or the story manager hands it out (its event, TESQuest::eventID). One without either is a story whose author left "runs
	// once" off: it is shared as a story is, and one who joins late has its stages.
	inline bool RunsByRuns(std::uint16_t a_flags, bool a_picks, bool a_fromEvent) { return RunsAgain(a_flags) && (a_picks || a_fromEvent); }

	// A repeatable job of another plugin, filed under no type (or taken as such): an objective, something told to the player, and it
	// can run again. The plan shares it by its runs, each with its own picks. America Rising 2's AR_RQ01 to 04 are such. A random
	// encounter tells the player nothing: it has at most an objective.
	inline bool IsJob(const Untyped& a_quest)
	{
		return a_quest.type == 0 && a_quest.objectives > 0 && (a_quest.journal || a_quest.talks) && RunsAgain(a_quest.flags);
	}

	// Whether the plan of a host with bShareModQuests on takes a quest of another plugin by itself: a story or a job, of no type or a
	// shared one.
	inline bool InPlan(const Untyped& a_quest)
	{
		auto untyped = a_quest;
		untyped.type = 0;
		return (a_quest.type == 0 || IsSharedType(a_quest.type)) && (IsUntypedStory(untyped) || IsJob(untyped));
	}

	// Why it doesn't (InPlan), for the log. Empty: it does, or the quest has no objective and so nothing a player would miss.
	inline std::string_view WhyNoStory(const Untyped& a_quest)
	{
		if (a_quest.objectives == 0 || InPlan(a_quest)) {
			return {};
		}
		if (a_quest.type != 0 && !IsSharedType(a_quest.type)) {
			return "it is filed as miscellaneous, as encounters and pointers to other quests are";
		}
		return a_quest.journal || a_quest.talks ? "it runs from the start of the game and repeats its stages, as one that keeps track of something does" :
		                                          "it has an objective, but no journal and no conversation";
	}

	// Quests whose progress is watched and shared: the shared types, the factions' finales and the
	// dialogue quests (the latter two with the story).
	inline bool Watched(const Quest& a_quest)
	{
		return IsSharedType(a_quest.type) || IsFinale(a_quest) || IsDialogue(a_quest);
	}
}
