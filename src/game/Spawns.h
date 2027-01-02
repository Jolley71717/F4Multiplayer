#pragma once

#include "Protocol.h"
#include "game/UnseenAttacker.h"

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// NPCs a game makes at runtime (a random encounter's raiders, an ambush), shared between games (SpawnBook.h): ours go
// to the server under spawn ids and our game runs them; friends' are placed here as copies, which NpcSync mirrors.
// Power armor frames a game made at runtime are shared the same way (FrameShare::SharesMade): a friend's is a copy
// of its frame here with copies of the pieces their game says it holds (FrameKit.h), standing where their game has it
// while that is in our sight, and moved by their states.
// Every id NpcSync and the wire use for one is its spawn id; LocalOf and IdOf turn it into our game's own NPC and back.
// Main thread only.
namespace Spawns
{
	// NpcSync's scan found a runtime NPC loaded (alive or dead): the spawn id our game shares it under (0: none). One our
	// game made that is ours to share (fighting, or hostile to our player; a random encounter's actor calm or not,
	// Encounters.h; a settler of a settlement our game runs for the session, calm or not, SettlerSpawns.h) and not shared
	// yet is reported (TakeOutgoing). Our run of an encounter that started where a friend's
	// already ran is stopped here instead, as its first actor is seen, and its actors are removed (Frame). Our copies of
	// friends' spawns are not ours: 0.
	std::uint32_t Share(RE::Actor* a_actor);

	// A runtime NPC our game does not share (yet), no copy of a friend's; and how many more of a fight's our game may share
	// now (SpawnPlaces::Group::kFight). For the scan's order (WaveOrder.h).
	[[nodiscard]] bool        Unshared(std::uint32_t a_local);
	[[nodiscard]] std::size_t FreePlaces();

	// NpcSync's walk found a power armor frame our game made (a_share: FrameShare::SharesMade says it is ours to share
	// now): the spawn id it goes by once the server granted it, which keeps it ours (0: not shared, or not granted yet).
	// One not shared yet is reported (TakeOutgoing), while a frame's place is free (SpawnPlaces.h). One
	// that is no longer ours to share gets 0, and NpcSync lets it go.
	std::uint32_t ShareFrame(RE::TESObjectREFR* a_frame, bool a_share);

	// Whether our copy of a frame a_owner's game made stands where their status says they left their frame parked
	// (a_parked, within a_radius): it stands for that frame, and RemotePlayers places no parked copy of its own there.
	[[nodiscard]] bool FrameCopyAt(std::uint32_t a_owner, const Protocol::ParkedFrame& a_parked, float a_radius);
	// That copy, or none.
	[[nodiscard]] RE::NiPointer<RE::TESObjectREFR> FrameCopyOf(std::uint32_t a_owner, const Protocol::ParkedFrame& a_parked, float a_radius);

	// The friend whose frame (one their game made and shares) our reference a_local is a copy of, 0 if it is no copy of a
	// friend's frame (see FriendFrame).
	[[nodiscard]] std::uint32_t FrameCopyOwnerOf(std::uint32_t a_local);

	// What became of a friend's NPC here, for a hit by one that is not to be seen (UnseenAttacker.h).
	[[nodiscard]] UnseenAttacker::Copy CopyState(std::uint32_t a_id);

	// A report of ours (kReportSpawn) could not be sent, the session having no name for what it names (a_base: for the NPC
	// itself): its place goes to another. And the session's plugins changed, so it may have one now.
	void Unsent(const Protocol::Spawn& a_report, bool a_base);
	void PluginsChanged();

	// Our NPC under a spawn id: our own, or our copy of a friend's (0: none).
	[[nodiscard]] std::uint32_t LocalOf(std::uint32_t a_id);

	// The spawn id of one of our runtime NPCs: our own shared one, or our copy of a friend's (0: none).
	[[nodiscard]] std::uint32_t IdOf(std::uint32_t a_local);

	// The spawn id our own NPC is shared under (not a copy's), 0 if none.
	[[nodiscard]] std::uint32_t OwnIdOf(std::uint32_t a_local);

	// The spawn our copy is of (not our own NPC's), 0 if it is no copy of ours. Our quest's own creature paired with a
	// friend's spawn from the same alias (QuestActors.h) counts as our copy of it: mirrored, its roll and factions theirs
	// (it is never deleted, and saved as our game's: unpaired before every save).
	[[nodiscard]] std::uint32_t CopyIdOf(std::uint32_t a_local);

	// A friend's game shares one (kSpawned).
	void Add(const Protocol::Spawn& a_spawn);

	// Who runs NPCs now (kActorOwners): answers to our reports, and the end of spawns (an owner of 0).
	void OnOwners(const std::vector<Protocol::ActorOwner>& a_owners);

	// Its owner's state (NpcSync): where our copy is placed.
	void OnState(const Protocol::ActorState& a_state);

	// A state of a plugin's NPC a_owner's game runs that our game has no reference of (NpcSync found none under its id):
	// a temporary reference a quest of theirs took out of a cell we have not loaded (SpawnBook::AbsentBase). It is booked
	// as a friend's spawn is, under its own id, and our copy of it placed and mirrored as theirs is; the state moves it.
	// False when nothing names what to place it from.
	bool Absent(const Protocol::ActorState& a_state, std::uint32_t a_owner);

	// Whether a_id, a plugin's reference, is a friend's NPC our game has no reference of, booked by Absent: our copy of it
	// stands in for it (Spawns::LocalOf names it). Never ours to run: what our player hits is a copy, no NPC of ours.
	[[nodiscard]] bool IsAbsent(std::uint32_t a_id);

	// A friend's own suit that a plugin placed (ParkedSuits): a copy of it stands where their game has it, as of a frame their
	// game made, booked under the reference's id. Ours of that id is left alone (FrameShare::Double). a_state: their word of it.
	enum class Suit
	{
		kNone,   // the book took none
		kKnown,
		kNew,    // booked now: its pieces are to be told (OnFrameKit)
	};
	Suit               PlacedSuit(const Protocol::ActorState& a_state, std::uint32_t a_owner, std::uint32_t a_base);
	void               DropPlacedSuit(std::uint32_t a_id);  // no friend's suit any more: its copy goes
	[[nodiscard]] bool IsPlacedSuit(std::uint32_t a_id);

	struct SuitCopy
	{
		std::uint32_t       id = 0;     // the placed frame's
		std::uint32_t       owner = 0;  // whose suit it is
		RE::ObjectRefHandle handle;     // our copy
	};
	[[nodiscard]] std::vector<SuitCopy> SuitCopies();

	// Whether a friend's spawn a_id is known here, alive and still theirs, so a copy of it is placed or may be about to
	// be (Conversations holds its line for the copy a moment). False for one over, or none known.
	[[nodiscard]] bool Expects(std::uint32_t a_id);

	// A friend's frame was given back from a loan (kFrameReturned with a place: FrameLoan::ChoosePlace), or our player
	// gives one back (FrameLoans, as the return goes): it stands where its borrower got out of it from now on, in every
	// game, and our copy is placed there, not where the owner's frame stood as it was lent (SpawnBook::RETURN_HOLD).
	// False when it says no place, or we know no such spawn.
	bool GivenBack(const Protocol::FrameReturn& a_return);

	// The pieces on a frame a friend's game made and shares (kFrameKit, FrameKit.h): our copy of it shows them, from now
	// or as soon as nobody is in it. A kit of a spawn we know nothing of is dropped (the server sends the spawn first).
	void OnFrameKit(const Protocol::FrameKit& a_kit);

	// A spawn died in another game (kActorDied): our copy, or our own NPC (a friend's believed kill), is killed here.
	void ApplyDeath(const Protocol::ActorDeath& a_death);

	// Whether our runtime NPC a_local was killed here for another game's report (ApplyDeath), its death event not yet come.
	[[nodiscard]] bool KilledHere(std::uint32_t a_local);

	// One of our runtime NPCs died here: the spawn id to report its death under (0: none, or one we were told of).
	// a_reported: its death was reported as it began to fall, seconds before (the server may have ended its spawn since).
	std::uint32_t OnLocalDeath(std::uint32_t a_local, bool a_reported);

	// A quest run of ours another part of the plugin gives way (SettlementAttacks: a roll of our own at the host's
	// settlement): stopped from Frame as an encounter that gave way is (stopquest), every actor its aliases made removed
	// first, loaded or not, so none is shared on as a fight's spawn. a_actorsOnly: its actors removed, the quest left
	// running (a mirror of the host's attack whose own timer began it: its attackers are not the host's).
	void StopQuestRun(std::uint32_t a_quest, bool a_actorsOnly = false);

	// Whether a stop booked with StopQuestRun is carried out now: Frame runs it (called while welcomed in a session), in the
	// world, with our player's id known. A session's end (Reset) and a load (Rebaseline) drop the stops booked. Main thread.
	[[nodiscard]] bool StopsBooked();

	// The actors a stop of the quest's run would remove now (StopQuestRun: its created aliases' and the loaded ones they
	// made), by their handles: read while it runs, for a run that may stop without our stop and clear its aliases first
	// (RadiantSync's TriggerStop: an assault's own 1000 completes it). Handles, not form IDs: the game hands a deleted
	// actor's FF form ID to the next reference it makes, and a removal by that ID would take an actor of something else.
	[[nodiscard]] std::vector<RE::ObjectRefHandle> RunActors(std::uint32_t a_quest);

	// Those actors (RunActors, read earlier) removed from Frame as a stopped run's are: a friend's copy and our companion
	// left alone, as StopQuestRun leaves them.
	void RemoveRunActors(std::uint32_t a_quest, const std::vector<RE::ObjectRefHandle>& a_actors);

	// Random encounters (Encounters.h), for their runs shared (EncounterRuns.h): whether a quest is an encounter in our
	// game's files; whether our run of one stands for good (Encounters::Book::Stands; nothing when the book knows no run
	// of it: none of its actors seen alive); whether ours is giving way (stopped lately, or within its window still);
	// whether a_player's game still shares a live actor of their run of it.
	[[nodiscard]] bool                IsEncounter(const RE::TESQuest* a_quest);
	[[nodiscard]] std::optional<bool> EncounterStands(std::uint32_t a_quest);
	[[nodiscard]] bool                EncounterGivingWay(std::uint32_t a_quest);
	[[nodiscard]] bool                TheirEncounterLive(std::uint32_t a_player, std::uint32_t a_quest);

	// Our copy of a friend's spawn as a run's alias can take it: the copy placed now (0: none yet), and whether the spawn
	// is over (dead, let go of, or unknown here), so no copy is to be waited for.
	struct CopyHere
	{
		std::uint32_t local = 0;
		bool          over = false;
	};
	[[nodiscard]] CopyHere CopyFor(std::uint32_t a_id);

	// Whether a_id is a friend's settler spawn (SpawnKind::kSettler, the host's settlers: a beacon's recruit among them) we
	// hold a copy of or wait for. Its gear is what a player gave it, never a roll to put right (NpcSync, RolledGear).
	[[nodiscard]] bool IsSettlerCopy(std::uint32_t a_id);

	// Our copies of friends' companions made at run time (MadeCompanions.h: a built robot), by their ids here. Main thread.
	[[nodiscard]] std::vector<std::uint32_t> CompanionCopies();

	// Whether an NPC is of the companions' kind (MadeCompanions::Is): our companion, one that was, or one that can be by its
	// record. Only such a one is given a name another player typed (NpcSync). Main thread.
	[[nodiscard]] bool IsCompanionKind(RE::Actor* a_actor);

	// An NPC hit our player (WorldSync's hit watch; any thread): if it is an actor of an encounter run of ours, the run
	// stands from now on (Encounters::Book::OursHurt), seen to on the next Frame.
	void OnPlayerHitBy(std::uint32_t a_local);

	// Our own actor a_local, made by a_quest's own start (one of its aliases that creates its reference holds it) whose run
	// we follow with the owner's actors (an encounter's, or a radiant's with actors made at runtime), still held by an
	// alias that is being forced onto our copy of theirs: removed as a follower's are (loaded or not). Nothing for a copy,
	// our companion, an NPC that is no runtime one, or one the quest's start didn't make (its conditions filled the alias
	// with another quest's actor, or a settler: left as it is, `followKept=`).
	void RemoveFollowedActor(std::uint32_t a_local, std::uint32_t a_quest);

	// Our own actor a_local, made by a_quest's own start, in an alias of an encounter run we follow that the owner's game
	// fills with its actor (Encounters::DisableOnFollow): disabled now, though not loaded (a vertibird far off), so a save
	// of the followed run holds none of ours standing (Encounters::IsHollow); it goes once its alias is forced onto our
	// copy (RemoveFollowedActor). Main thread, once the quest's start is done. Nothing for a loaded actor, a copy, our
	// companion, or one the quest's start didn't make. True when it was disabled.
	bool DisableFollowed(std::uint32_t a_local, std::uint32_t a_quest);

	// Places and deletes copies. Every frame while in a session.
	void Frame();

	// Every frame out of a session: the hits on our player by our encounter actors are taken as they come (Frame does it
	// in a session), so a run that hurt our player while the link was down stands as we come back.
	void IdleFrame();

	// A packet of the session came (Session, as it reads one): the hold after a rejoin ends only past one
	// (Encounters::Book::Held).
	void Heard(std::chrono::steady_clock::time_point a_at);

	// We left for another server, or for none (Session::SwitchServer, after the session's end): no rejoin follows, and our
	// encounter runs met as the next session's world comes up are settled, as at a session's start.
	void OnServerChanged();

	// We were welcomed into a session: a creature of a quest's single alias is not shared until the session's list of the
	// aliases whose creature died has come (QuestAliasDeaths.h; the world state brings it). a_wentBack: how often the session
	// went back with a save of the host's (Protocol::Welcome::wentBack). a_hosting: ours is the host's game.
	void OnWelcome(std::uint64_t a_session, std::uint32_t a_wentBack, bool a_hosting);

	// The session's list of the quest aliases whose creature died (kQuestAliasDeaths): a creature of ours from one, not
	// shared yet and not from a fight going on in our world, is killed here quietly and never shared (Share).
	void OnAliasDeaths(const Protocol::QuestAliasDeaths& a_list);

	std::vector<std::vector<std::uint8_t>> TakeOutgoing();

	// Before a save or a load (a_load): our copies are deleted (no living copy is saved), and placed again afterwards while
	// we stand near. A frame copy someone is being sent out of is kept as it is, saved with the frame they wear
	// (RemotePlayers::SomeoneSentOutOf). Before a save, a copy that lies dead is not deleted: it is handed to our game as a
	// corpse, with what is on it, and saved as our game's own are (a dead one is never placed again, so deleting it took
	// what our player had not looted yet). A load takes the old world, corpses too.
	void DiscardCopies(bool a_load);

	// A loan of the frame a_id to our player is over (FrameLoans): our copy goes as any does, and is placed again where its
	// owner's game has the frame. False when we have no copy of it placed (the session ended, say).
	bool DropLentCopy(std::uint32_t a_id);

	// Our copies of friends' frames now (RemotePlayers tells the container menu's hook which our player is kept out of).
	[[nodiscard]] std::vector<RE::ObjectRefHandle> FrameCopies();

	// A save was loaded: our NPCs' ids name the loaded game's now, and our copies went before it.
	void OnGameLoaded();

	// The session ended (its link failed, or we left it), having last heard the server at a_lastHeard: copies deleted,
	// both books cleared; our encounter runs are kept (Encounters::Book::LeftSession).
	void Reset(std::chrono::steady_clock::time_point a_lastHeard);

	// For the dev channel (sharewhy <ref>): which of Share's returns our runtime NPC takes now (gate=, "offered" when none), whether
	// it is in high process (the scan offers only those), and every fact the rules read (led: LedCreatures.h, ledFails= the
	// first fact that keeps it from being led, "none" when it is). Changes nothing.
	std::string DescribeShare(std::uint32_t a_ref);

	// The dev channel's sharehold: while on, our game offers no new spawn, so a rig can have a creature nobody shared. Off
	// again when the session ends.
	void HoldNewShares(bool a_on);

	std::string Describe();
}
