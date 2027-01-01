#pragma once

#include <chrono>
#include <functional>
#include <vector>

#include "game/Equipment.h"
#include "game/NetSim.h"
#include "game/RemoteEdits.h"
#include "game/SavedIds.h"
#include "game/ShotAim.h"
#include "game/VehicleRules.h"

#include "Protocol.h"

#include <chrono>

// Other players in the session, shown in our world as puppet actors.
// All functions must be called from the game's main thread.
namespace RemotePlayers
{
	// a_appearance is the NPC base form the player asked to be shown as (0 = our default).
	void Add(std::uint32_t a_id, std::string a_name, std::uint32_t a_appearance = 0);
	// Their name changed (they named a new character after joining): the name tag and the player list show the new one.
	void Rename(std::uint32_t a_id, std::string a_name);
	void Remove(std::uint32_t a_id);
	void RemoveAll();

	// Feeds a state received from the server.
	void PushState(std::uint32_t a_id, const Protocol::PlayerState& a_state);
	// The server sent their state, but it names a cell or worldspace our game does not have (a DLC or mod we lack), so it
	// could not be read (FormTranslate::Result::placeless). They are somewhere we cannot reach: their last state is no
	// longer where they are, so the list, the compass, the teleport and their stand-in stop using it, until a state we can
	// read comes (PushState). Not for states that stop coming (a lagging or a lost friend: handled by the connection).
	void NoteUnplaced(std::uint32_t a_id);
	// Dev: friends' states from now on come as over a worse connection (NetSim.h); off lets in what waits.
	void SetNetSim(const NetSim::Settings& a_settings);
	[[nodiscard]] std::string DescribeNetSim();

	// What the player is wearing and holding (base forms), and the mods on those that carry any; copied onto their puppet.
	void SetEquipment(std::uint32_t a_id, std::vector<std::uint32_t> a_items, std::vector<Protocol::ItemMods> a_mods);

	// The factions the player is in: their stand-in is put in them too, and taken out of those they left (StandInFactions.h).
	void SetFactions(std::uint32_t a_id, std::vector<Protocol::FactionRank> a_factions);

	// The player's look; their stand-in is rebuilt with it.
	void SetFace(std::uint32_t a_id, Protocol::Face a_face);

	// Dev: throw away every stand-in's face copy and rebuild (after Face::SetParts).
	void RebuildFaces();

	// Their Pip-Boy light is on (from their status): a light follows their stand-in.
	void SetLight(std::uint32_t a_id, bool a_on);
	// The kind of menu they are in (Protocol::MenuKind, from their status): in the Pip-Boy their stand-in raises its own
	// (StandInPipboy), and in any menu its name tag says so and an icon hangs over it (MenuIcons). Called for each status,
	// so it also notes when their latest came (Info::statusAt).
	void SetMenu(std::uint32_t a_id, std::uint8_t a_menu);
	// Their game starts a load (kPlayerLoading, LoadingNotice.h): their stand-in is taken away at once (Update) and the
	// NPCs their game runs are held still (NpcSync, through List's loading), until one of their states numbered after the
	// notice's lastSequence comes, or LoadingNotice::LIMIT passes.
	void SetLoading(const Protocol::Loading& a_notice);
	// Their power armor state, the base form of the frame they are in and, when every game has that frame (a
	// pre-placed one), its reference (else 0); out of it, the frame they got out of last, where it stands in their world
	// (a copy is shown there). a_leaving: they climb out of it now (PlayerStatus::leavingArmor). Their stand-in climbs in and
	// out with them when it can be seen to (StandInClimb), else it is switched at once.
	void SetPowerArmor(std::uint32_t a_id, bool a_on, bool a_leaving, std::uint32_t a_frameBase, std::uint32_t a_frameRef, const std::optional<Protocol::ParkedFrame>& a_parked = std::nullopt);
	// The furniture they sit, lie or work in (a chair, a bed, a workbench, a terminal; not a power armor frame), or none:
	// their stand-in is put in our copy of it, and stood up as they get up (StandInSeat.h).
	void SetSeat(std::uint32_t a_id, const std::optional<Protocol::Seat>& a_seat);
	// How they are drawn this frame while their state says they drive a mod's vehicle (VehicleModels), in our sight or not.
	struct Driver
	{
		std::optional<VehicleRules::Drawn> drawn;
		RE::NiPointer<RE::Actor>           figure;             // their stand-in, if any
		bool                               able = false;       // it could sit in it now
		bool                               loading = false;    // their game loads (SetLoading)
		bool                               placeless = false;  // somewhere our game lacks (NoteUnplaced)
	};
	[[nodiscard]] Driver DriverOf(std::uint32_t a_id);
	// The friends who say they sit in somebody's vehicle as passengers.
	struct Passenger
	{
		std::uint32_t         id = 0;
		Protocol::VehicleRide ride;
		bool                  onIt = false;  // and their stand-in is on it, as that vehicle is shown here
	};
	[[nodiscard]] std::vector<Passenger> Passengers();
	// Dev (vehicles): the friends who ride on a vehicle, how far their stand-in is from their place on it, and how far that is from where
	// they say they are.
	[[nodiscard]] std::string DescribeRiders();
	// The stand-ins that ride on our own player's vehicle, by form: on the way onto it and off it, and through a hop, too.
	[[nodiscard]] std::vector<std::uint32_t> RidersOnOurs();
	// Those on a friend's, as it is shown here.
	[[nodiscard]] std::vector<RE::NiPointer<RE::Actor>> RidersOnFriends();
	// Every friend's stand-in there is, with its player: those in use, and those that still stand while they wait to be taken away.
	void EachStandIn(const std::function<void(std::uint32_t a_id, RE::Actor& a_actor)>& a_each);
	// The form ID of a player's stand-in, or 0 when they have none right now.
	std::uint32_t ActorIdOf(std::uint32_t a_id);

	// Dev: the light form placed at a stand-in whose player has their Pip-Boy light on.
	void SetLightForm(std::uint32_t a_formId);

	// The game's uGridsToLoad (StandInRange), read once the game has read its ini: how far outside the engine draws
	// around our player, for what is in our sight (a stand-in, a frame).
	[[nodiscard]] int GridsToLoad();

	struct Info
	{
		std::uint32_t                        id = 0;
		std::string                          name;
		std::optional<Protocol::PlayerState> state;  // latest received; none while they are somewhere our game lacks (unreachable)
		RE::Actor*                           actor = nullptr;  // their stand-in, if spawned
		std::uint8_t                         menu = 0;         // the menu they are in (Protocol::MenuKind), from their status
		bool                                 unreachable = false;  // their latest state names a place our game does not have (NoteUnplaced)
		std::chrono::steady_clock::time_point heardAt{};          // their latest state's time on our clock (never: the epoch)
		std::chrono::steady_clock::time_point statusAt{};  // when their latest status came (SetMenu, called for each); none yet: the epoch
		bool                                 loading = false;      // their game is loading (their notice, SetLoading), until a later state of theirs
		std::uint8_t                         loadingKind = 0;      // what it loads (Protocol::LoadingKind), while loading
	};

	[[nodiscard]] std::vector<Info> List();
	// Whether anyone else is in the session (List copies them all; this is for every frame).
	[[nodiscard]] bool Any();
	// Whether player a_id is in the session (the server told us they joined, and not yet that they left).
	[[nodiscard]] bool Has(std::uint32_t a_id);
	// Whether they are in the session and on their feet, by their last health report: neither downed nor dead.
	[[nodiscard]] bool Up(std::uint32_t a_id);
	// Whether they are in power armor, as their status says.
	[[nodiscard]] bool InPowerArmor(std::uint32_t a_id);
	// Whether others are in the session and every one of them is downed or dead, wherever they are (DownRules::NobodyLeft).
	[[nodiscard]] bool NobodyLeftToHelp();

	// Where a player last said they were, if they are in our cell or worldspace; nothing otherwise.
	[[nodiscard]] std::optional<RE::NiPoint3> PositionOf(std::uint32_t a_id);
	// Where a player last said they were, if that is in a_cell's own place (the same interior cell, or the same worldspace
	// for an exterior one), whatever cell our own player is in: the position a report about something in that cell is
	// judged against. Nothing otherwise; a_why, when given, says which it was (for the log).
	[[nodiscard]] std::optional<RE::NiPoint3> PositionIn(std::uint32_t a_id, RE::TESObjectCELL* a_cell, std::string* a_why = nullptr);

	// The last state a player sent, wherever they are (nothing if none yet, they are gone, or they are somewhere our game lacks).
	[[nodiscard]] std::optional<Protocol::PlayerState> LastStateOf(std::uint32_t a_id);

	// The player's name, or "" if unknown.
	[[nodiscard]] std::string NameOf(std::uint32_t a_id);

	// Their health in percent, shown after their name when they're hurt or down.
	void SetHealth(std::uint32_t a_id, std::uint8_t a_percent, bool a_downed);

	// The player fired: their stand-in plays the firing animation, with their gun's sound (Shot::sound), and what it
	// launches goes where they aimed as the shot left, made from what their gun fires (Shot::heading, pitch, projectile).
	void PlayShot(std::uint32_t a_id, std::uint32_t a_sound, const ShotAim::Sent& a_aim = {}, std::uint32_t a_projectile = 0);

	// Replays a reload or aiming on their stand-in, or notes their Pip-Boy light (a ShotAction).
	void PlayAction(std::uint32_t a_id, std::uint8_t a_action);

	// The player a stand-in actor belongs to, or 0.
	std::uint32_t PlayerIdFor(std::uint32_t a_actorFormId);

	// Their stand-in is kept, frozen, through a silence of theirs past StateBuffer::STALE_AFTER (StandInSilence::Silent):
	// hits on it are not passed on to them, as a paused game takes none. Main thread.
	[[nodiscard]] bool Silent(std::uint32_t a_id);

	// Whether stand-ins may be placed from this base: the default settlers, the ini's iPuppetBaseForm, and
	// the looks friends asked for this run (non-unique NPCs; a friend's look is known only once that friend
	// has joined). So SaveGuard can tell a stand-in an earlier version saved.
	[[nodiscard]] bool IsStandInBase(std::uint32_t a_base);

	// Deletes every puppet actor but keeps the players; they respawn on the next Update.
	// Used before saving and loading, and before a teleport (Party), so puppets never end up in a save file: each is
	// disabled now and marked for deletion a second later (DeferredDelete::MayDelete), its record kept out of every save
	// meanwhile (one whose cell a teleport unloads too: see Update). Never both in one frame, a teleport's neither: a
	// physics job of the frames after still handles a collision with the stand-in.
	// a_save: before a save, a stand-in that can stays in the world through it with its frame copies, light and parked
	// frame copy, drawn as it is and kept out of the save all the same (SaveGuard::KeepThroughSave): not seated, not in the
	// player's conversation, in a cell, and with no frame of theirs that someone else is in. The rest go as before.
	void DespawnAll(bool a_save = false);

	// Before a save: a copy of ours that is no actor (a friend's item, a rack weapon, a copy of a friend's frame) stays in the
	// world through it, drawn as it is and kept out of the save all the same (SaveGuard::KeepThroughSave): ours, switched on,
	// in a cell, and for a frame, with nobody else in it and nobody being sent out of it. False when it doesn't (and always for
	// an actor): the caller lets it go (Discard) as before.
	bool KeepCopyThroughSave(RE::TESObjectREFR* a_ref);

	// Before a save: a living copy of a friend's NPC stays in the world through it by the stand-ins' rules
	// (ThroughSave::Stays, Holder::kNpcCopy): ours, switched on, in a cell, not seated, not in the player's conversation, and
	// never in a frame (the frame copy it wears would be let go of as the game's, and saved). False when it doesn't: the caller
	// takes it out as before, with its copies.
	bool KeepNpcCopyThroughSave(RE::Actor* a_actor);
	// Deletes another reference the session placed (Spawns' copies of friends' NPCs) the way stand-ins go: disabled
	// once that is safe, then deleted, and never written into a save (DespawnAll deletes what still waits).
	void Discard(RE::ObjectRefHandle a_ref, std::chrono::steady_clock::time_point a_placedAt);
	// Whether the reference is one of ours on its way out: buried (waiting to be disabled or deleted) or marked for deletion and
	// not yet let go of by the engine. Only those can outlive a load (SaveGuard::BeforeLoad).
	bool OnItsWayOut(const RE::TESObjectREFR* a_ref);
	// Places an empty copy of a power armor frame (as the one a stand-in gets into), kept out of saves: Spawns' copy of a
	// frame a friend's game made. In our player's cell (a_cell: an interior, or outside in its worldspace). Deleted with
	// Discard.
	RE::ObjectRefHandle PlaceFrameCopy(std::uint32_t a_base, RE::TESObjectCELL* a_cell, const RE::NiPoint3& a_at, float a_heading);
	// The copy we show of the frame a_owner left parked (see ArmorFrames::ChoosePark), handed over when it is of a_base,
	// stands within ArmorFrames::ORIGINAL_RADIUS of a_spot and nobody is in it: Spawns' copy of the same frame, once
	// their game shares it, takes it over rather than standing a second suit in the same spot. None otherwise.
	// The copy their stand-in left as it got out counts too.
	RE::ObjectRefHandle TakeParkedCopy(std::uint32_t a_owner, std::uint32_t a_base, const RemoteEdits::Spot& a_spot);
	// Whether a_owner's stand-in is still climbing out of its frame there, one of a_base: Spawns waits to place its copy of
	// the frame, and takes over the one left (TakeParkedCopy) once the stand-in is out.
	// Whether that friend's status has them in the frame of that id.
	[[nodiscard]] bool WearsFrame(std::uint32_t a_player, std::uint32_t a_frame);
	[[nodiscard]] bool ClimbsOutAt(std::uint32_t a_owner, std::uint32_t a_base, const RemoteEdits::Spot& a_spot);
	// Our player asks to get into this frame or opens its inventory (Equipment's frame gate), or someone else here (a_by: a
	// companion ordered into it) is found in it: whether they are kept out of it, a copy the session placed of a friend's
	// frame (see FriendFrame). The HUD tells our player whose it is. Someone else is sent out of it again (each frame:
	// Actor.SwitchToPowerArmor with None, FriendFrame::SendsOut). Getting in and the look (kEnter, kLook) are answered from what
	// the main thread put down at its last frame (FriendFrame::Kept): the engine asks them on its seating thread.
	[[nodiscard]] bool KeepOutOfFrame(RE::TESObjectREFR* a_frame, Equipment::FrameAsk a_ask, const RE::Actor* a_by);
	// Whether someone here is in this frame who is to be sent out of it, or just got out of it (its 3D being built again,
	// FriendFrame::Settling): the frame is not theirs, and Spawns' and our own frame copies are left as they are meanwhile
	// (not "it is theirs now", nor taken for a copy that never loaded).
	[[nodiscard]] bool BeingSentOut(RE::TESObjectREFR* a_frame);
	// Whether someone our game sends out of this frame copy is in it, getting in, or on their way out: nothing buries it
	// then (FriendFrame::ChooseLeave). A save keeps it as it is, saved with the frame they wear (Spawns' DiscardCopies too).
	[[nodiscard]] bool SomeoneSentOutOf(RE::TESObjectREFR* a_frame);
	// A copy a save or load coming keeps with someone being sent out of it (Spawns' DiscardCopies): noted, and after loading
	// the save made then, waited on again (the companion wears it still). BeforeSave keeps what the save kept.
	void NoteKeptThroughSave(RE::TESObjectREFR* a_frame);
	void BeforeSave();
	// The co-save's record of them: written with each save, read back with that save alone (cleared by any load or new game).
	[[nodiscard]] std::vector<std::uint8_t> SaveRecord();
	void LoadRecord(const std::vector<std::uint8_t>& a_bytes, const SavedIds::ToOurs& a_toOurs);
	void RevertRecord();
	// As a load comes (after DespawnAll): who was being sent out of a copy, and the copies just got out of, are forgotten
	// (their ids name the loaded game's forms), and a send-out call still queued in the VM is not to take effect after it.
	void BeforeLoad();
	// A save was loaded: forgets handles and runtime forms from before it.
	void OnGameLoaded();

	// Spawns, moves and despawns puppets. Call once per frame.
	void Update();


	[[nodiscard]] std::string Describe();
	// The dev's `standindraw [off|once|hold|fade]`: every stand-in's 3D culled once or every frame, or faded out every frame, so the steps for a friend near us
	// who is not shown (StandInDraw.h) can be seen on the rig; what the mode and the counts are.
	[[nodiscard]] std::string SetDrawTest(std::string_view a_mode);
	// The stand-ins on our own copy of what their players stand on (PlatformRide), for net status and the dev's `lifts`. a_afresh:
	// the counts start again.
	[[nodiscard]] std::string DescribeRides(bool a_afresh = false);
	// The dev's `standinpass [on|off]`: our player let through friends' stand-ins it is held by or that are put inside its body
	// (StandInPass.h; on by default), or never, for a test against how it was; the counts and each friend's state.
	[[nodiscard]] std::string SetPassTest(std::string_view a_mode);
	// The dev's `standinfactions`: the factions our player is in, as the others are told, and for each friend the ones they said,
	// the ones we put their stand-in in, and the ones it is in by the game.
	[[nodiscard]] std::string DescribeFactions();
}
