#pragma once

#include "Protocol.h"
#include "StoryWire.h"
#include "game/RadiantRules.h"
#include "game/SavedIds.h"

#include <chrono>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace Encounters
{
	struct AliasForce;
}

// Radiant quests (the Minutemen's, the Brotherhood's, the Institute's, the Railroad's and Diamond City's wanted posters,
// but those with NPCs made at runtime), shared by their run (RadiantRules has which and why): when this player's game
// hands one out in a session that shares the story, the
// friends' games start the same quest with the same settlement or dungeon, and from then on its stages go between them
// under that run's name (not as QuestSync's stages, which name only the quest: a second run of it would be the
// first's). A friend's game that runs the quest with other targets, not yet given to its player, stops that run for
// this one where it may (RadiantRules::Replaces; a Railroad job stopped so is counted off the jobs on offer at HQ, as
// its take would have: RadiantRules::OFFERS). Each game sets each stage of a run once, so the reward (the quest's
// own stage) is paid once in each. A run whose fills a game can't match stays each player's own there, said in the
// log. Main thread only; QuestSync calls it.
namespace RadiantSync
{
	// Whether the session can share radiants now: bSharedRadiants and bSyncQuests on, and the story shared.
	[[nodiscard]] bool Enabled();

	// The radiant a quest is, by the game file that made it and its form ID there (RadiantRules::RADIANTS), whatever load
	// order this game has: nothing for a quest that is none, or from a mod. The runtime form ID overloads look the quest up.
	[[nodiscard]] const RadiantRules::Entry* EntryOf(const RE::TESQuest* a_quest);
	[[nodiscard]] const RadiantRules::Entry* EntryOf(std::uint32_t a_questId);
	[[nodiscard]] RadiantRules::Share        ShareOf(const RE::TESQuest* a_quest);
	[[nodiscard]] RadiantRules::Share        ShareOf(std::uint32_t a_questId);
	[[nodiscard]] bool                       IsRadiant(const RE::TESQuest* a_quest);
	[[nodiscard]] bool                       IsRadiant(std::uint32_t a_questId);

	// For the developer's commands (`radiantstart`): starts a radiant here in the story manager's place, with the
	// aliases its event fills (a_ref: the settlement's workshop, the quest giver; a_location: any location the event gives,
	// 0 for none) forced for the start and put back after, and a_aliases (alias ID, form) named by the caller too. It is
	// then this game's own run, shared like any (Frame). SettlementAttacks starts its mirror of the host's attack so too
	// (a_who names the caller in the log). The start is the game's own (QuestStart), made and over before this returns;
	// the reply begins "ok:" (it runs), "wait:" (its last run here is still being shut down: ask again shortly) or
	// "error:" (not started, and why; nothing of it is left). The quest's scripts get no story event, so what they
	// would read from one (an attack's strength) isn't set. a_loosen: aliases that may go empty when the game can't fill
	// them (a followed encounter's alias the owner filled with what this game can't name): a start that fails only on a
	// fill is asked once more with those of them that must fill made optional (RadiantRules::LoosenOnRetry), put back after.
	std::string StartWithEvent(RE::TESQuest* a_quest, std::uint32_t a_ref, std::uint32_t a_location, std::span<const std::pair<std::uint32_t, std::uint32_t>> a_aliases,
		std::string_view a_who = "the developer's start", std::span<const std::uint32_t> a_loosen = {});

	// What fills a quest's reference and location aliases in our game, as the friends' games name it (a plugin's form as
	// it is, our runtime NPC by the spawn id it is shared under or as one the session doesn't share, the player left
	// out): what a run is shared with (EncounterRuns.h shares encounters' runs so).
	std::vector<Protocol::RadiantFill> FillsHere(RE::TESQuest* a_quest);

	// ---- for a quest mod's story, by the host's plan (StoryHandOver) ----

	// The planned quests shared here now that run again and again: shared by their runs from now on, as the base game's
	// jobs are (StoryQuest::kRepeats). A run of one left out now is each game's own from here.
	void SetPlanned(const std::vector<Protocol::StoryQuest>& a_jobs);

	// What fills those aliases of a running quest here, named as the friends' games name it (FillsHere); our player is each
	// game's own. Empty: this game's aliases can't be read.
	std::vector<Protocol::RadiantFill> PicksHere(RE::TESQuest* a_quest, std::span<const Protocol::StoryPick> a_picks);
	// A friend's fill as this game's form, none if it isn't here (now).
	std::optional<std::uint32_t> PickHere(const Protocol::RadiantFill& a_fill);
	// Whether the quest can't start with this alias empty: it isn't optional.
	bool MustFill(RE::TESQuest* a_quest, std::uint32_t a_alias);
	// Starts a quest with these fills (PickHere's) forced on its definitions, their conditions lifted for the start since the game
	// that picked has judged them, and put back after. a_fromPlace: those not loaded here, which the game takes from the friend's
	// place itself (PickInPlace, PlacePick). Empty: it runs. Else why not, and nothing of it is left.
	std::string StartWithPicks(RE::TESQuest* a_quest, std::span<const Protocol::RadiantFill> a_fills, std::span<const Protocol::RadiantFill> a_fromPlace);
	// Whether a friend's pick that isn't loaded here can be taken from its place. a_fills: all of the friend's, the place among them.
	RadiantRules::InPlace PickInPlace(RE::TESQuest* a_quest, std::span<const Protocol::RadiantFill> a_fills, const Protocol::RadiantFill& a_fill);

	// This player's id in the session (the welcome's).
	void SetLocalPlayer(std::uint32_t a_id);
	// Welcomed into a_session (after SetLocalPlayer and the story's sharing are set): the runs this world shared in it
	// (a save's record, or those kept when the player left it) are shared again as they were.
	void OnWelcome(std::uint64_t a_session);

	// A friend's game started a run; their stages of it.
	void OnStart(const Protocol::RadiantStart& a_start);
	void OnStage(const Protocol::RadiantStage& a_stage);

	// Someone joined: our runs going now are sent again, for them (the others' games ignore runs they know), and the
	// stages done here under every run shared here (one who came back knows a run only as it was when they left).
	void OnPlayerJoined();
	// A friend's game loaded a save: it knows our runs only as its save had them (its record), or not at all, so ours
	// going are sent again, and the stages done here under every run shared here. One it finished before the load is never
	// started there again (RadiantRules::Book keeps them, and its record).
	void OnPlayerReloaded(std::uint32_t a_playerId);

	// Whether this radiant's run here is shared with friends now (its friends' stages are set here).
	[[nodiscard]] bool Shares(std::uint32_t a_quest);

	// Whether a friend's run of this radiant has come and is to start here (TheirRun.h: a stage whose script starts the radiant
	// waits for it).
	[[nodiscard]] bool Coming(std::uint32_t a_quest);

	// Whether a friend's run of this radiant, just started here, still waits to have what its stages read written into its
	// script (RadiantRules::ScriptsOwed): its stages wait with it (QuestSync).
	[[nodiscard]] bool ScriptOwed(std::uint32_t a_quest);

	// Whether this game holds back its own run of a Preston's attack (Entry::attack, the host's run shared here) at the
	// settlement whose workbench is a_workshop: the host's attack is there, so a roll of this game's own there gives way
	// (SettlementAttacks), even before (or without) the host's game's word on the settlement.
	[[nodiscard]] bool HeldAttackAt(std::uint32_t a_workshop);

	// Whether the run of this radiant shared here is a friend's whose actors are made at runtime and theirs
	// (RadiantRules::Entry::spawned): our game's own actors made for the quest are not what stands there (Spawns removes
	// them as they come), and our copies of theirs are forced into its aliases as they are placed (Frame). Followed until
	// the quest stops here, the owner leaves or loads a save, or the session ends; a quest left hollow by that (an
	// objective shown, nothing standing to do it to) is run again as our own after a while (RadiantRules::HollowJob).
	[[nodiscard]] bool FollowsActors(std::uint32_t a_quest);

	// A friend left the session: their runs we follow with their actors are followed no more (their copies go with them).
	void OnPlayerLeft(std::uint32_t a_playerId);

	// Whether the run of this radiant shared here is our own and its actors are made at runtime (Entry::spawned): the
	// actors our game made for it stand in every game, so Spawns shares them calm as well as fighting (a squire, a scribe,
	// a restrained synth are never hostile), as an encounter's actors are shared.
	[[nodiscard]] bool SharesActors(std::uint32_t a_quest);

	// Whether a friend's spawn is an actor of a run we follow with the owner's actors (its fills name it): our copy of it
	// is placed whatever its base (a unique one too, as an encounter's named character is), to be forced into the alias.
	[[nodiscard]] bool FollowsSpawn(std::uint32_t a_spawn);

	// Whether this radiant's actors are placed by its script and forced into aliases that make nothing
	// (RadiantRules::Entry::placed: Nuka-World's cache jobs): an actor made at runtime that one of its aliases holds is
	// the quest's own, as one an alias of it created (Spawns' ForCreators, GatherRunActors). By the quest's runtime form ID.
	[[nodiscard]] bool PlacesByScript(std::uint32_t a_quest);

	// Forces our reference a_local into the quest's reference alias a_alias (ReferenceAlias.ForceRefTo, run by the script
	// VM a frame or so later). False when it could not be asked. For a followed run's aliases (here, and EncounterRuns).
	bool ForceAliasRef(RE::TESQuest* a_quest, std::uint32_t a_alias, std::uint32_t a_local);

	// The same force made at once, through the engine's own function (TESQuest::ForceRefIntoAlias, what ForceRefTo ends in)
	// and behind its guards: the reference here and not deleted, the function as read, the quest open to a force
	// (Encounters::ForceOpen). False when it was not made. For a companion quest's alias moves (QuestSync); counted with
	// the engine's forces here.
	bool ForceAliasRefNow(RE::TESQuest* a_quest, std::uint32_t a_alias, std::uint32_t a_local);

	// Empties the quest's alias at once, through the engine's own function and behind the same guards. False when it was not done:
	// also for an alias the game can't leave empty.
	bool ClearAliasNow(RE::TESQuest* a_quest, std::uint32_t a_alias);

	// What one RefillAliases call did, for the caller's counters.
	struct RefillCount
	{
		std::uint32_t asked = 0;   // asks taken (first asks by the script VM, retries by the engine's own force)
		std::uint32_t failed = 0;  // asks it would not take
	};

	// A followed run's aliases that name the owner's actors (a_fills, the run's) forced onto our copies of them as they are
	// placed (Encounters::RefillsOf), each read back once the VM has had time to run the call (Encounters::ReadBack) and
	// asked again when it doesn't hold the copy (through the engine's TESQuest::ForceRefIntoAlias on the game's thread, as
	// the console does: Encounters::ForceWayOf), up to Encounters::MAX_FORCE_TRIES asks, then given up on with a WARN; no
	// ask is made while the engine would take none (Encounters::ForceOpen: the quest stopping or starting, or its
	// references' promotion pending). Our
	// own actor of the quest an alias still holds (made by our start for it) is removed first (Spawns::RemoveFollowedActor).
	// a_who names the run in the log ("RadiantSync: player 1's run 5 of 000EDE28 'name'"). For RadiantSync's followed
	// radiants and EncounterRuns' followed encounters alike.
	RefillCount RefillAliases(RE::TESQuest* a_quest, std::span<const Protocol::RadiantFill> a_fills, std::vector<Encounters::AliasForce>& a_forced, std::string_view a_who,
		std::chrono::steady_clock::time_point a_now);

	// Stages of a radiant done here by this player (QuestSync's poll): reported under the runs shared here.
	void OnDone(const RE::TESQuest* a_quest, std::span<const std::uint16_t> a_stages);

	// Looks for runs this game starts, finishes starting friends' and ends those whose quest stopped. a_inSession: welcomed;
	// a_hosting: this game hosts the session (only its settlement attacks are shared: RadiantRules::Entry::attack).
	void Frame(bool a_inSession, bool a_hosting);
	// With quest sync off (bSyncQuests), when Frame never runs: a settlement attack this game held back (this session's,
	// before the setting was turned off, or a loaded save's) is let go, as Frame lets one go that is no longer shared.
	void FrameUnsynced();

	// The messages to send (QuestSync's outbox takes them, as the story's).
	std::vector<std::vector<std::uint8_t>> TakeOutgoing();

	// The session ended; another server; a save loaded.
	void OnSessionEnded();
	void OnServerChanged();
	void Rebaseline();

	// The co-save's record of the runs (RadiantRules::Saved): written with each save, read back with it (on the save's or
	// load's thread, frames held out), and taken by the Rebaseline after the load. Empty: none to write.
	std::vector<std::uint8_t> SaveRecord();
	void                      LoadRecord(std::span<const std::uint8_t> a_bytes, const SavedIds::ToOurs& a_toOurs);
	void                      RevertRecord();

	// For the developer's commands: a quest's aliases, their fill definitions and fills here.
	std::string DumpAliases(const RE::TESQuest* a_quest);

	std::string Describe();
}
