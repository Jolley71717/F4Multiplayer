#pragma once

#include "game/FrameShare.h"
#include "game/RemoteEdits.h"

#include "Protocol.h"

// Shared NPC AI. Each NPC is run by one player's game (its owner, assigned by the server); the
// other players' games turn its AI off and copy its movement. Main thread only.
// Power armor frames standing in the world are shared the same way (FrameShare.h): their owner (whoever last used one,
// else the host) tells where it stands, and the other games move their own reference of it there. One our game made at
// runtime is shared as a spawn instead (FrameShare::SharesMade, Spawns): the other games place a copy of it.
namespace NpcSync
{
	struct Outgoing
	{
		std::vector<std::uint8_t> data;
		bool                      reliable;
	};

	// Our player ID once welcomed, 0 otherwise.
	void SetLocalPlayer(std::uint32_t a_id);
	// Let into a session (Welcome::sessionId): the same as before, or another.
	void OnWelcome(std::uint64_t a_sessionId);
	[[nodiscard]] std::uint32_t LocalPlayer();

	void ApplyOwners(const std::vector<Protocol::ActorOwner>& a_owners);
	void ApplyStates(const std::vector<Protocol::ActorState>& a_states);

	// Whether the actor is our own current companion (it follows us, whoever runs it elsewhere).
	[[nodiscard]] bool IsOurCompanion(RE::Actor* a_actor);

	// Whether the actor is our copy of a living settler the host's game made: what a player here puts in it never reaches the host's
	// settler and goes with the copy, and what it wears is lent (CompanionGear.h), so the trade window moves nothing (Equipment).
	[[nodiscard]] bool HostsSettlerHere(RE::Actor* a_actor);

	// Whether our game runs this NPC.
	[[nodiscard]] bool RunsLocally(std::uint32_t a_refId);

	// Plugin NPCs our copy of lies dead while its runner's game sent a state of it in the last NpcPlace::LOST_AFTER: alive
	// there (a runner sends none for one dead or dying), with when the last came (CopyRevive::HEARD_NOW). WorldSync raises
	// those copies (CopyRevive.h).
	struct Heard
	{
		std::uint32_t                         refId = 0;
		std::chrono::steady_clock::time_point at{};
	};
	[[nodiscard]] std::vector<Heard> HeardDead();

	// An NPC of ours lying dead as ash here, in a loaded cell: an energy weapon's kill leaves the actor with no 3D (disabled or
	// not: the rig, 2026-12-09, found one not), a glowing pile in its place (ExtraAshPileRef). Its copy has no body to mirror,
	// so it is heard dead (HeardDead) by this rather than by being loaded, and raised (WorldSync's RaiseCopies).
	[[nodiscard]] bool IsAshed(RE::Actor* a_actor);

	// The NPC the player is talking to (0 = none).
	[[nodiscard]] std::uint32_t TalkingTo();

	// The NPC in our conversation when it is ours and the engine's own speaker (0: none): what our status tells friends
	// (PlayerStatus::talkingTo). One conversation per NPC: whoever starts first owns it (TalkOwner).
	[[nodiscard]] std::uint32_t TalkClaimed();

	// A friend's status named the NPC they talk to (0: none), or the friend left.
	void OnPeerTalk(std::uint32_t a_player, std::uint32_t a_talkingTo);
	void OnPeerGone(std::uint32_t a_player);
	// Whether a friend is in a conversation with this NPC (by its session id), as their status last said.
	[[nodiscard]] bool FriendTalksTo(std::uint32_t a_sessionId);

	// The NPC fired in its owner's world: play the firing animation on our copy, with the sound of the
	// owner's copy's gun (Shot::sound).
	void ApplyShot(std::uint32_t a_refId, std::uint32_t a_sound);

	// A mirrored NPC's owner reported it reloading or aiming: replay it.
	void ApplyAction(std::uint32_t a_refId, std::uint8_t a_action);

	// What an NPC wears and holds in its owner's world: dress our copy the same.
	void ApplyEquipment(const Protocol::NpcEquipment& a_equipment);

	// The name the session has for an NPC (common/NpcNames.h): our copy shows it while we mirror it.
	void ApplyName(const Protocol::NpcName& a_name);

	// The furniture an NPC sits in in its owner's game, or none (NpcSeatRules.h): our copy is put in the same.
	void ApplySeat(const Protocol::NpcSeat& a_seat);

	// A friend's NPC died (WorldSync's death from its game): what the dressings gave our copy of it is forgotten
	// (RolledGear::Given), so the copy a cell's reset brings back with a fresh roll on the same reference is dressed afresh.
	// Its owner's last gear report may come before the death reaches our copy, so the report alone can't tell.
	void OnRemoteDeath(std::uint32_t a_refId);

	// A friend's game shares a new spawn under a_spawnId: what we knew of an older one's gear under that ID is not its.
	void ForgetSpawn(std::uint32_t a_spawnId);

	// What an NPC was rolled as in its owner's world (a leveled one's templates and level, a spawn's factions): our copy
	// is made that roll while we mirror it (NpcRoll.h).
	void ApplyIdentity(const Protocol::NpcIdentity& a_identity);

	// The roll its owner's game reported for an NPC another game runs (nothing: none came).
	[[nodiscard]] const Protocol::NpcIdentity* RollOf(std::uint32_t a_refId);
	// A plugin's NPC died in the session (kRollLives): its roll is forgotten, and what its runner's game makes of its next
	// life (a cell reset) is reported again.
	void ForgetRoll(std::uint32_t a_refId);

	// The local player hit or talked to this NPC: take it over so it reacts here.
	void OnLocalInteraction(std::uint32_t a_refId);

	// Whether the local player hit or talked to this NPC lately (NpcHold::FOUGHT).
	[[nodiscard]] bool FoughtLately(std::uint32_t a_refId);
	// Whether our game ran the NPC and let it go in the last moments (a hand-off, an unload): a friend's damage the server
	// sent us for it crossed our release (WorldSync's DamageHold facts).
	[[nodiscard]] bool LetGoLately(std::uint32_t a_refId);

	// How many NPCs that attack a settlement stand within a_radius of a_anchor, its workbench (AttackBook::IsAttacker), of all
	// those the session runs here: mirrored, a friend's spawns' copies and twins among them, or run by our game. Main thread.
	[[nodiscard]] std::size_t AttackersNear(const RE::TESObjectREFR* a_anchor, float a_radius);

	// The local player activated this reference (talking to an NPC starts this way).
	void OnActivated(std::uint32_t a_refId);

	// Claims, releases, sends owned NPCs' states and moves mirrored ones. Call every frame. a_hosting: our game's
	// server is the session's (its world is the session's: it offers to run every power armor frame standing in its
	// loaded cells, FrameShare::Offers).
	void Frame(bool a_hosting);

	// Console commands run for NPCs outside NpcSync this frame (WorldSync's kills), for `net status`.
	void CountCommands(std::uint32_t a_commands);

	std::vector<Outgoing> TakeOutgoing();

	// Gives every mirrored NPC back to its own AI (before saving, and when leaving the session). Before a save (a_save), a
	// copy of a friend's NPC kept in the world through it (SaveGuard::KeptThroughSave) stays mirrored.
	void ReleaseMirrors(bool a_save = false);

	// Lets go of one mirrored NPC (before Spawns deletes our copy of a friend's spawn); its owner's next state mirrors it
	// again if it is still there.
	void DropMirror(std::uint32_t a_refId);

	// Forget everything (on disconnect).
	void Reset();

	// A save was loaded: what was kept of the world before it goes.
	void OnGameLoaded();

	// The NPCs our game runs that are loaded here, by their session ids. Main thread; the actors are for this frame.
	[[nodiscard]] std::vector<std::pair<std::uint32_t, RE::Actor*>> RunHere();

	// Which player runs the NPC (0: nobody yet).
	std::uint32_t Owner(std::uint32_t a_refId);

	// Whether our game mirrors the NPC (by its session id) from its owner's now: its AI off, put where their game has it.
	[[nodiscard]] bool Mirrored(std::uint32_t a_refId);

	// The id the session (and every call above) knows one of our game's NPCs by: a plugin's reference is the same in
	// every game; one made at runtime goes by its spawn id (Spawns: our own shared one, or our copy of a friend's).
	// 0: never shared (the player, a stand-in, a runtime NPC of our game's own).
	[[nodiscard]] std::uint32_t SessionId(std::uint32_t a_formId);

	// Our game's NPC under an id the session uses: the reference's own form id, or our runtime NPC's for a spawn id
	// (0: none here).
	[[nodiscard]] std::uint32_t LocalRef(std::uint32_t a_sessionId);

	// Whether our game's copy of an NPC (by its session id) runs its own AI here, so its own blows hurt our player: we run
	// it, nobody does, or it is let go while its runner is silent; or it became a puppet less than PlayerHits::ACTED_GRACE
	// ago. One let go of only for a save (ReleaseMirrors) is still the puppet it was (PlayerHits::SavedPuppets). Main thread.
	[[nodiscard]] bool ActsHere(std::uint32_t a_sessionId);

	std::string Describe();

	// Whether a spot is in the area our engine draws around our player: our interior, or outside within the cells it
	// attaches around ours. Not during a loading screen. Where a friend's frame is shown (Spawns' copies).
	[[nodiscard]] bool InSight(const RemoteEdits::Spot& a_spot);

	// Our player put something into a container our game made at runtime (the container-changed event, any thread). One
	// that is a power armor frame our game made counts as our player's own from the next scan, and is shared as a spawn
	// with its pieces (FrameKit.h), as one they got into is. A frame our player dresses without ever getting in is shown too.
	void OnPlayerPutInMade(std::uint32_t a_container);
	// The frames a plugin placed that our game runs and our player calls theirs: used this session, or ParkedSuits::Mine.
	[[nodiscard]] std::vector<std::uint32_t> OwnParkedFrames();

	// What FrameShare's rules ask of a frame of our world, and where one stands. Main thread.
	[[nodiscard]] FrameShare::Ours  FrameFacts(RE::TESObjectREFR* a_frame);
	[[nodiscard]] RemoteEdits::Spot StandsAt(const RE::TESObjectREFR* a_frame);

	// Whether an actor of ours (not our player) is in this power armor frame.
	[[nodiscard]] bool InFrame(const RE::TESObjectREFR* a_frame);

	// Our own frame (one our game made, given back from a loan: FrameLoans) moved to a_at, turned to a_heading, as a frame
	// another game runs is moved here: in place when it is loaded near, else through the console, onto a reference in the
	// cell of that spot. Only once that spot is in our sight. With no such reference loaded there it is moved onto our
	// player only if a_ontoPlayer (FrameLoan::OntoPlayer: waited for one long enough).
	enum class OwnFrameMove
	{
		kNotYet,    // the spot is not in our sight yet: asked again later
		kNoAnchor,  // in sight, but no reference loaded in its cell to move it onto, and not a_ontoPlayer: asked again later
		kLeft,      // no frame of ours to move (gone, worn, someone in it): left where it stands
		kNudged,    // moved in place: it stands there now
		kBrought,   // the console's moves issued: it stands there once they land (FrameLoan::Landed)
	};
	// a_why: for the log.
	OwnFrameMove MoveOwnFrame(RE::TESObjectREFR* a_frame, const RemoteEdits::Spot& a_at, float a_heading, bool a_ontoPlayer, const char* a_why = "given back");
	[[nodiscard]] bool Hosting();  // our server is the session's

	// Whether a frame our own game made (no copy of ours, nor one on its way out or lent to a friend), of base a_base,
	// stands within a_radius of a_spot, as the last frame walk found it standing loaded: it stands for a friend's frame
	// their game has there (FrameShare::SAME_SPOT, FrameShare::StandsFor, Spawns' copies).
	[[nodiscard]] bool OwnMadeFrameAt(std::uint32_t a_base, const RemoteEdits::Spot& a_spot, float a_radius);

	// Dev: one mirror's owner, snapshots and distance from its owner's copy (why it is or isn't puppeted); for a power
	// armor frame, who runs it and where ours stands.
	std::string DescribeMirror(std::uint32_t a_refId);

	// Dev `combat <ref> <other>`: each of the two toward the other (hostile, how well it detects it: -1000 for never), its own fight,
	// its AI process level (0: high), whether it is a puppet here, and the engine's flags.
	std::string DescribePair(RE::Actor* a_actor, RE::Actor* a_other);

	// Dev (`gear <refHex>`): an NPC's armor and weapons as our game has them, for comparing two games' copies of one NPC:
	// the session's id for it, what it wears and what else it carries of armor and weapons (sorted), the mods on what it
	// wears, and the owner's last report (mirrored NPCs) and whether our copy was dressed to its roll. a_refId: a session's
	// id (a spawn's, which names our copy here) or our own reference.
	std::string DescribeGear(std::uint32_t a_refId);
}
