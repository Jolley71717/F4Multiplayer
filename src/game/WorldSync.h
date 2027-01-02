#pragma once

#include "Protocol.h"

#include "game/FoundDead.h"
#include "game/LootScope.h"
#include "game/SavedIds.h"

#include <map>
#include <optional>
#include <set>
#include <span>
#include <utility>
#include <vector>

namespace LootSync
{
	class Loot;
	struct Pending;
}

// Shared world state: things that happen in one player's world are replayed in everyone's.
// Actor deaths and health, container contents, picked-up items, doors and locks (and the stages that open the doors
// only a quest's script opens: ScriptDoors; and the security gates run by the game's two-state script: SharedGates),
// and (through QuestSync) quest stages. Also forwards NPC hits on remote players' stand-ins. Main thread only.
//
// Remote changes are applied only while the player is in the world (not during loading screens
// or at the main menu) and to loaded references; anything else waits until it can be applied.
namespace WorldSync
{
	// Registers game event sinks. Call once game data is loaded.
	void Install();

	// The server welcomed us (the session's side of it goes through SessionSteps). a_perPlayerLoot: the host's
	// bPerPlayerLoot (Protocol::SessionRules::perPlayerLoot), which our game plays by whatever our own ini says.
	void OnWelcome(bool a_friendlyFire, bool a_perPlayerLoot, std::uint32_t a_hostId, bool a_sameSession);
	// The host changed the session's per-player loot rule as it runs (kSessionRules): played by from the next move.
	void OnRules(bool a_perPlayerLoot);
	// Our game left the session (Session's SwitchServer: we left, stopped hosting, or join another host), not a moment
	// disconnected: its per-player loot rule no longer holds, so a move made before the next session's welcome (while
	// loading into another host's) isn't judged by it (LootSync::SessionRule).
	void OnSessionLeft();
	// The host turned friendly fire on or off as the session runs (kSessionRules): the next hit is judged by it. False: it was so.
	bool OnFriendlyFire(bool a_on);
	// The host's friendly fire rule (bFriendlyFire), as the welcome said or the host changed it since. Any thread.
	[[nodiscard]] bool FriendlyFire();

	// The loot engine: which of the session's container changes our world holds (or waits to), and our IDs in
	// it (kept in the save). Session moves it through loads, hellos and welcomes with SessionSteps.
	[[nodiscard]] LootSync::Loot& Loot();

	// For shared storage (Storage): what LootScope reads of a holder; what a container holds of the session's things (the
	// shared stacks); the host's listing of a container (none while the ledger is still asking); and a packet sent in
	// order with the loot's.
	[[nodiscard]] LootScope::HolderFacts                  HolderFactsOf(std::uint32_t a_ref);
	[[nodiscard]] std::map<std::uint32_t, std::int64_t>   SharedIn(std::uint32_t a_container);
	[[nodiscard]] std::optional<std::map<std::uint32_t, std::int64_t>> GearIn(std::uint32_t a_container);  // (LootSync::World::Gear)
	[[nodiscard]] std::set<std::uint32_t>                 AliasedIn(std::uint32_t a_container);
	// Whether the session shares a_item held in a_container (LootScope's kShared for a take of it, its quest alias aside).
	[[nodiscard]] bool                                    Shares(std::uint32_t a_container, std::uint32_t a_item);
	[[nodiscard]] std::optional<Protocol::StorageListing> StorageListing(std::uint32_t a_container);
	// The one pile (Storage): a container of the host's world put right by the session's count, and how far our world has the
	// session's container changes.
	void                                                  CorrectStorage(const Protocol::ContainerChange& a_change);
	[[nodiscard]] Protocol::PileDone                      StorageDone();
	void                                                  QueueEvent(std::vector<std::uint8_t> a_packet);

	// Another player's game reported a death, or the server replays one it knows (no player named): killed
	// here once loaded, the corpse put where it fell for them and pushed by their stand-in if theirs was the
	// kill. With everyone on their own story, a unique or essential character dies here only if the reporter
	// was there to see it (DeathReports).
	void ApplyRemoteDeath(const Protocol::ActorDeath& a_death);

	// Ambush furniture (AmbushShare, the hole a creature lies in, with a graph of its own that opens as it comes out).
	// Whether a loaded reference is one, its graph loaded. What the session last said of it (true for open, none if
	// nothing). And, from the game that runs the creature, that it came out of one (a_open) or lies in one again, said
	// to the others, whose games play it on the furniture's graph. Main thread.
	[[nodiscard]] bool                IsAmbushFurniture(RE::TESObjectREFR* a_ref);
	[[nodiscard]] std::optional<bool> AmbushSaid(std::uint32_t a_furniture);
	void                              ReportAmbush(std::uint32_t a_furniture, bool a_open);

	// What makes the actor a character of a player's own story (unique, essential or protected, in a quest's alias).
	[[nodiscard]] FoundDead::Npc DescribeStory(RE::Actor* a_actor);
	// A quest of the game's own that has never run here and names the actor in an alias that needs it alive to start (a unique
	// actor or forced reference, neither optional nor allowing the dead: Automatron's caravan and its Porter and Hurtz), or null.
	// Its kill waits, and so does switching on an enable parent that switches it (EnableChain::Verdict::kStartWaits). Main thread.
	[[nodiscard]] RE::TESQuest* QuestWaitingToStart(RE::Actor* a_actor);
	void ApplyRemoteActivation(std::uint32_t a_refId, std::uint32_t a_playerId, Protocol::LiftFloor a_floor);  // another player pressed a button, switch or lever
	void ApplyWorldState(const Protocol::WorldState& a_state);
	// A session's quest stage that opens a door only that stage opens (ScriptDoors: Vault 114's gear door), live or
	// caught up: set here once the door is loaded. False for any other stage, which is QuestSync's.
	[[nodiscard]] bool ApplyScriptDoor(const Protocol::QuestStage& a_stage);
	// The game that runs the NPC said its health is a_health of its maximum, and that the maximum is a_maximum points
	// there (0: not said; kept for the log only, CopyWatch::RunnersMaximum). On one our game runs, it is the word of the
	// game our hit took it over from (the server sends no other): only what it lost there beyond our reading is taken
	// off (HandOverWord), never set.
	void ApplyRemoteHealth(std::uint32_t a_refId, float a_health, float a_maximum = 0.0f);
	// Player a_from took a_damage (a fraction of the maximum) off their copy of an NPC, their hit numbered a_seq: taken off
	// here if our game runs it (its health then goes to everyone, HealthShare), held until it can be, or refused; each
	// numbered one is answered (Protocol::DamageAnswer, DamageHold).
	// a_byKind and a_by: whose blow it was in the sender's game (Protocol::ActorHealth::byKind): their player's, or an NPC's their game runs.
	void ApplyRemoteDamage(std::uint32_t a_refId, float a_damage, std::uint32_t a_seq = 0, std::uint32_t a_from = 0, Protocol::BlowBy a_byKind = Protocol::BlowBy::kPlayer, std::uint32_t a_by = 0);
	// The answer to a damage of ours on a copy (CopyWatch): applied, or refused and given back.
	void OnDamageAnswer(const Protocol::DamageAnswer& a_answer);
	// Who runs these NPCs (as NpcSync is told). When we host, one another player's game runs that is dead
	// in ours is reported dead: our world is the session's (with everyone on their own story, not a story
	// character: FoundDead::Shared). The server gives nobody a dead NPC, so a death we hold for one that now has
	// an owner was undone (an older build's mistake, undone by the host's game): it is forgotten, our copy alive.
	void OnActorOwners(const std::vector<Protocol::ActorOwner>& a_owners);
	// The same owners message, before NpcSync takes it (its table still names who ran each NPC): one our game ran that
	// another's hit took over gets our last reading reported at once (HealthShare::Book::Final), and one our hit took over
	// from another game is booked so that game's last word on it is taken (HandOverWord).
	void BeforeOwners(const std::vector<Protocol::ActorOwner>& a_owners);
	// The NPCs (session ids) our game lets go of now (NpcSync: unloaded, handed to a nearer player): each one's last
	// reading, where the friends don't have it, as health reports to go ahead of the release (HealthShare::Book::Final).
	[[nodiscard]] std::vector<std::vector<std::uint8_t>> LastWords(const std::vector<std::uint32_t>& a_ids);
	// Whether our game may offer to run this NPC (NpcSync): not one the session has dead, nor any until the session's
	// world state has come after a load or a welcome (our game may have it alive from a save older than its death).
	// One whose cell reset since our game killed it is ours to offer again (SessionDeaths). a_essential: our game
	// keeps it essential (IsEssential), so a death the session has for it is held, not applied, and it may be offered
	// marked so (the host's game's offer undoes an older build's mistake: Server's handleClaims).
	[[nodiscard]] bool MayClaim(std::uint32_t a_refId, bool a_essential = false);
	// The game won't let it die: essential by its base, or on the reference (a quest's alias: Dogmeat's). At the
	// end of its health it goes down and gets up, so going down is never reported as a death, and a death heard
	// of for it waits until it can die here.
	[[nodiscard]] bool IsEssential(RE::Actor* a_actor);
	// Its health has no end here: a maximum that is no finite number (an NPC a script or the console made immortal with an
	// infinite health). Nothing fells it in this game, so a friend's damage on it is refused (DamageHold) and a death heard
	// of for one our game runs waits, as an essential one's does, until its health has an end again.
	[[nodiscard]] bool HealthWithoutEnd(RE::Actor* a_actor);
	// Kills it with the console's `kill` (the engine's death path: animation, ragdoll, the quests' and scripts' death
	// events), which names no killer: no experience, crime or kill of our player's. A protected one (only the player may
	// kill it) has its protection overridden on the reference for this one kill, held until the kill lands (it lies dying or
	// dead) and put back as it was then (CopyKill::Lifts); an essential one is left as the engine has it (only knocked
	// down). a_mayLift false: never lifted (a protected one is only knocked down). Main thread. True when its protection
	// was lifted.
	bool KillNamingNoKiller(RE::Actor* a_actor, bool a_mayLift = true);
	// Every protection KillNamingNoKiller lifted and still holds, put back now: before a save or a load (no save holds a
	// lift), and at the session's end. Main thread.
	void PutBackProtections();
	// Every NPC held still for a quest's start (StartHold.h) as it was: before a save or a load. One still held is made still
	// again in the next frame. Main thread.
	void PutBackHeldForStart();
	// Whether we know a_refId dead from another game's word (its report, or the session's dead list), not from our own
	// game's report: our copy of it was killed here for that word (SessionDeaths::Ledger::ToldDead).
	[[nodiscard]] bool ToldDead(std::uint32_t a_refId);
	void ApplyContainerChange(const Protocol::IndexedContainerChange& a_change);
	// How many of each item the session has in a built piece machines moved things in (LootSync::Loot::Contents). Main thread.
	void ApplyBuiltContents(const Protocol::BuiltContents& a_contents);
	// Any thread (the container menu's show, on the UI's): our player opened a_container's menu. The other players' changes
	// waiting for it go in on the main thread's next frame, as when it loads (LootSync::Loot::Opened), not at the slow
	// sweep's turn: a chest our game held without its inventory makes its roll as it is opened.
	void OnMenuShown(RE::ObjectRefHandle a_container);
	// Whether our player's container menu is open on a_refId, or on one whose handle isn't read yet (a frame after it shows).
	// Main thread. DeathDrops holds a body's put-back while it is looted: the menu lists its drop as an entry of its own.
	[[nodiscard]] bool ContainerMenuOn(std::uint32_t a_refId);
	// A friend's pickup (RemoteEdits::PickupNear judges a live one by the picker's stand-in).
	void ApplyRemotePickup(const Protocol::RefPickedUp& a_pickup);
	void ApplyRemoteRefState(const Protocol::RefState& a_state);

	// Applies pending remote changes as references load, and collects local events. Call every frame.
	// a_hosting: this game runs the session's server; its world is the session's (actors dead in it are dead for all).
	void Frame(bool a_hosting);

	// Before a save or a load: the deaths and the player's item moves since the last frame are looked at
	// now, while the world they were made in stands, and what is the session's joins what TakeOutgoing
	// returns (ahead of a load's request, so the server numbers it before answering).
	void FlushLoot();
	// Whether anything was taken from or put into a container since, not yet looked at (an NPC may act on another thread).
	[[nodiscard]] bool MovedSince(std::uint32_t a_container);

	// WorkshopSync is about to remove our copy of a container someone built: what it shows of the session's loot of the piece
	// comes out of it first (that is in the piece, in its builder's game), so only our player's own things go to their pockets.
	// False when what in it is our player's can't be known (BuiltHolders::Book::Unsure): nothing in it is to go to them.
	[[nodiscard]] bool CopyGoing(std::uint32_t a_local);

	// The server refused a move of ours at a container a player built (a StorageRefusal naming its builder: the piece is
	// gone, or the move was past a limit): it is undone, in the book of a copy and in our player's inventory, or in our own
	// piece (LootSync's BuiltRefused). Main thread.
	void OnBuiltRefused(const Protocol::StorageRefusal& a_refusal);
	// A packet we were to send that the session's numbering couldn't carry (FormTranslate dropped it): a move of ours at a
	// container a player built among them is undone the same way, as it never went. Main thread.
	void Unsent(std::span<const std::uint8_t> a_packet);
	// A packet goes to the server, as our game numbers it: the loot counts its container changes. Main thread.
	void Sent(std::span<const std::uint8_t> a_packet);
	// All our world's events so far have gone to the server. Main thread.
	void AllSent();

	// A put (a_count > 0) or a take (< 0) of ours at a workbench shared storage watches that the container watcher didn't
	// see (Storage made it as one of its own changes: a build taken back returns what the workbench gave it, and takes out
	// the leftover parts it put in). Reported with the frame's other moves. Any thread.
	void ReportBenchMove(std::uint32_t a_bench, std::uint32_t a_item, std::int32_t a_count);

	// A container our player built was scrapped or stored, and the engine put what it held into a_bench: a friend's move at it
	// that comes later is made there (LootSync's Scrapped). Main thread.
	void OwnPieceScrapped(std::uint32_t a_piece, std::uint32_t a_bench);

	// While one lives, what changes in a built container on this thread is our own code's work (a new piece emptied), never
	// a machine's: nothing of it is reported (MachineShare.h).
	class OwnContainerWork
	{
	public:
		OwnContainerWork();
		~OwnContainerWork();
		OwnContainerWork(const OwnContainerWork&) = delete;
		OwnContainerWork& operator=(const OwnContainerWork&) = delete;
	};

	// How many actors the player killed since the last call (any actor, shared or not).
	[[nodiscard]] std::uint32_t TakePlayerKills();

	// The engine's kill just gave our player a_xp XP (KillMoveSync's hook on the kill's reward): a kill of ours, whatever
	// the death event names. Any thread.
	void NoteKillXp(float a_xp);

	// Our player's XP from the engine's kills since the last call (NoteKillXp): Party's kill XP, exactly. Any thread.
	[[nodiscard]] float TakeKillXp();

	// A friend's kill move (player a_playerId's) began on our copy or NPC a_local: if our game runs it, its death is their
	// kill (NpcHold::FriendsBlows::KillMove; a_theirKill false for one by an NPC their game runs). Main thread.
	void NoteKillMove(std::uint32_t a_local, std::uint32_t a_playerId, bool a_theirKill);

	// Local events to send to the server since the last call (a request for container changes a gap
	// still lacks among them).
	std::vector<std::vector<std::uint8_t>> TakeOutgoing();

	// Whether the server was told of our player's raid on that workbench, in the same queue Say puts a message in: behind it.
	[[nodiscard]] bool RaidTold(std::uint32_t a_bench);
	void               Say(std::vector<std::uint8_t> a_packet);

	// Whether, since the last call, a character of a story the session had dead before our link went was heard alive in the
	// host's game and left lying dead here: the session went back to before that death (WentBack::Notice).
	[[nodiscard]] bool TakeStoryBodyLeft();

	// Forget what we know about the world (on disconnect and after loading a save). The record of
	// which container changes the world contains is kept: that belongs to the world, not the connection.
	// a_loaded: a save was loaded. Else the link failed, or an attempt to make it again did.
	void Reset(bool a_loaded);

	// Save-game record (F4SE co-save, SaveRecords.cpp): which session container changes this save contains. No bytes: none.
	[[nodiscard]] std::pair<std::vector<std::uint8_t>, std::uint32_t> SaveResyncPoint();  // and their version
	void LoadResyncPoint(std::uint32_t a_version, std::span<const std::uint8_t> a_bytes, const SavedIds::ToOurs& a_toOurs);
	void ResyncPointUnread();  // the save has one that can't be read
	void RevertResyncPoint();
	// Which of those that wait are our own player's share handed back (ShareRecord.h).
	[[nodiscard]] std::vector<std::uint8_t> SaveShares();
	void                                    LoadShares(std::span<const std::uint8_t> a_bytes);
	void                                    RevertShares();
	void                                    AddWaiting(std::uint64_t a_session, const std::vector<LootSync::Pending>& a_waiting);  // the weapons and armor among them (Storage::JoinGear)

	// True when remote changes can be applied (in the world, no loading screen).
	[[nodiscard]] bool InWorld();

	[[nodiscard]] std::string Describe();
}
