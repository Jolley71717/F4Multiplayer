#pragma once

#include "Protocol.h"
#include "game/RemoteEdits.h"
#include "game/ShotAim.h"

#include <functional>
#include <optional>
#include <span>

// Weapon shots: the local player's and those of NPCs we run are reported, so other players see
// the shooter's firing animation. Only the animation is replayed (no projectile, no damage):
// damage already reaches everyone through health sync.
namespace WeaponFire
{
	// A grenade a stand-in throws of its own (a replayed throw's: WeaponFire.cpp) is ended by setting this bit in
	// Projectile::flags: it never goes off, and the engine frees it and drops it from the HUD's grenade marker. Disabled
	// and deleted instead, three of a stand-in's kept a marker on the friend's screen for good (2026-10-15). In the test a
	// live grenade's 0x18104 became 0x2018104, and it was gone with no explosion within 5 s, three tries out of three.
	inline constexpr std::uint64_t PROJECTILE_ENDED = 1ull << 25;

	// Hooks the player's animation events. Call every frame; does nothing once hooked.
	void Install();

	// Hooks NPCs' animation events (all NPCs share the hook), using any loaded NPC.
	void InstallForNpcs(RE::Actor* a_npc);

	// Shots (and swings or punches) by the local player since the last call, one entry each: where the player aimed as
	// a gunshot left (ShotAim::Sent, caught at its "WeaponFire"; a swing or a punch has none), the gunshots first (Taken::fires).
	// A gun's bash is left out (AttackKind::ReportsAsShot): friends would replay it as a gunshot. Main thread.
	[[nodiscard]] ShotAim::Taken TakeShots();

	// NPCs (form IDs) that fired since the last call, one entry per shot, a gun's bash left out as for
	// TakeShots. Includes NPCs we don't run; the caller filters. Main thread.
	[[nodiscard]] std::vector<std::uint32_t> TakeNpcShots();

	// The sound the game picked for the actor's gun when it was equipped (a keyword sound mapping's
	// form ID: the gun's mods decide it, an automatic receiver or a suppressor), or 0. Sent with
	// every shot as Shot::sound.
	[[nodiscard]] std::uint32_t ShotSound(RE::Actor* a_actor);

	// What the actor's gun fires (a projectile record's form ID: the gun's mods and its ammunition decide it), or 0.
	// Sent with every gunshot of our player's as Shot::projectile; 0 for a record our game made at runtime (ShotAim::ProjectileToSend).
	[[nodiscard]] std::uint32_t ShotProjectile(RE::Actor* a_actor);

	// Plays a firing animation on a stand-in or mirrored NPC (if its weapon is out), with the
	// shooter's gun sound (their ShotSound; 0 = the one this game picked for the stand-in's gun).
	// A gun that is put away is still heard, without the animation; a swing waits for the weapon to
	// be out (AttackKind::ReplayShot). A player's shot says where they aimed as it left and what their gun fires
	// (a_aim, a_projectile: Protocol::Shot's; none and 0 for an NPC's): a stand-in's launch within ShotAim::EXPECT_FOR
	// goes where the shot says, and its plain trail is made from the shooter's record when that is another plain one
	// (ShotAim::UsesSentRecord).
	void PlayShot(RE::Actor* a_actor, std::uint32_t a_sound, const ShotAim::Sent& a_aim = {}, std::uint32_t a_projectile = 0);

	// Replays a reload or aiming (a ShotAction other than a shot) on a stand-in or mirrored NPC.
	void PlayAction(RE::Actor* a_actor, std::uint8_t a_action);

	// Reloads and aiming by the local player, and by NPCs (form ID, action), since the last call.
	[[nodiscard]] std::vector<std::uint8_t> TakeActions();

	// Something the local player did by hotkey (an emote) that others should see.
	void QueueAction(std::uint8_t a_action);

	// The idle an emote action plays (editor ID), or nullptr.
	const char* EmoteIdleName(std::uint8_t a_action);
	[[nodiscard]] std::vector<std::pair<std::uint32_t, std::uint8_t>> TakeNpcActions();

	// The explosions our player and the NPCs our game runs set off, for the others to set off too, once (docs/DESIGN.md,
	// "Who sets off an explosion"). Frame() scans while a watch is armed: ArmExplosionWatch() after a throw (a_thrower: our
	// player as PLAYER_REF_ID, or the NPC; one with no owner named is taken for the throw's then), ArmShotWatch() after a
	// shot that may go off (a missile, a shell, an explosive bullet: one the shooter is named the owner of; Frame asks
	// each gun of ours that fired). A destructible object's own (its stage's) goes with its wreck instead.
	void ArmExplosionWatch(std::uint32_t a_thrower);
	void ArmShotWatch();

	// A shot of ours hit a destructible object (a mine, a car: Destructibles) that may set off an explosion other than its
	// stage's own: one within a_radius of it is reported for the next few seconds, as after a throw (no other one).
	void ArmBlastWatch(RE::TESObjectREFR* a_object, float a_radius);

	// An explosive that lies in our game alone, found by the traps' walk (a mine one of ours laid: a runtime reference,
	// no other game has it): once it lies no more, its blast is looked for and reported as after a throw, however long
	// it lay (RemoteEdits::LaidExplosives). Anything else is left be. Main thread.
	void NoteLaidExplosive(RE::TESObjectREFR* a_ref);

	// The explosion that dealt a blow on a_target just now (the one the hit names, a_source: its HitData's source
	// reference; else the nearest that reaches it), and what became of it: reported, each game's own, or ours alone
	// (RemoteEdits::Fate, RemoteEdits::BlastLog::At). One not looked at yet is decided now, as the scan would have.
	// Main thread.
	[[nodiscard]] std::optional<RemoteEdits::Seen> BlastAt(RE::TESObjectREFR* a_target, std::uint32_t a_source = 0);

	// Whether an explosion of this base is about our player, whoever set it off and however old (its reference stays for
	// seconds after it went off). Nothing when that can't be told. Main thread (net/BlastCasts.h).
	[[nodiscard]] std::optional<bool> ExplosionHere(std::uint32_t a_base);

	// Whether our game reports the explosions around our player now (a throw's watch is on, and each of its explosions so
	// far was reported), so each goes off in the friends' games too; and whether it did within THREW_LATELY, while the
	// fire a Molotov left may still burn there (CopyHealth::OwnersToDeal). The watch and THREW_LATELY are the world's seconds
	// (GameClock): a fuse or a fire runs on the game's time, slowed with it. Any thread.
	inline constexpr auto THREW_LATELY = std::chrono::seconds{ 20 };
	// Each thrower's own (a_thrower: the hit's cause, our player as PLAYER_REF_ID; 0, unknown: the last to throw), so
	// that an NPC's throw never marks our player's kept Molotov as shared.
	[[nodiscard]] bool ExplosionsShared(std::uint32_t a_thrower);
	[[nodiscard]] bool ThrewLately(std::uint32_t a_thrower);

	// Ends any replayed sound still following this actor: called before the actor is deleted, since
	// the sound follows its 3D root.
	void ReleaseSoundsOf(std::uint32_t a_actorFormId);
	[[nodiscard]] std::vector<Protocol::Explosion> TakeExplosions();
	// Sets off an explosion another player reported, if it is in our space and near enough to matter. Our copies
	// of NPCs another game runs are made ghosts while it goes off (BlastShield): their owner's game deals its damage.
	// The copies go by the session's ids (NpcSync::SessionId): our copy of a friend's spawn by its spawn id.
	// a_reported: a friend's report (Session), not a destructible's stage set off for the player who broke it: one their
	// player set off passes our player and our companions by with friendly fire off (FriendBlasts).
	void ApplyExplosion(const Protocol::Explosion& a_explosion, bool a_reported = false);

	// Whether this explosion is one our game set off for a friend's throw (ApplyExplosion) or trap (SetOffTrapExplosion):
	// theirs, never ours to report what it throws about (MovedObjects).
	[[nodiscard]] bool SetOffForFriend(RE::TESObjectREFR* a_explosion);
	// The player whose report our game set this explosion off for (ApplyExplosion): the one whose game says where what
	// it throws about comes to rest. 0 for a trap's (nobody's to report), and for one our game did not set off.
	[[nodiscard]] std::uint32_t SetOffFor(RE::TESObjectREFR* a_explosion);

	// A world mine's blast, set off here because the mine went off in a_from's game (Traps): placed as their explosion
	// would be, our copies of NPCs other games run made ghosts while it goes off, and never reported back as ours.
	void SetOffTrapExplosion(RE::BGSExplosion* a_explosion, const RE::NiPoint3& a_at, std::uint32_t a_from);

	// Our copies of NPCs other games run near a_at are made ghosts a moment (BlastShield; called again to keep them so):
	// a trap set off here for a friend's (its grenades, its shots) is their owners' to deal.
	void ShieldCopiesNear(const RE::NiPoint3& a_at, float a_radius, std::uint32_t a_from);

	// Our copy of this NPC (the session's id) stops being mirrored: a ghost of ours against a friend's explosion
	// comes off now.
	void EndShield(std::uint32_t a_refId);

	// The same for every copy, before a save or a load and when the session ends (a ghost is never saved).
	void EndAllShields();

	// Whether this actor is a ghost we set (BlastShield) still to come off, as the ledger has it: the console's setghost 0
	// lands a frame after it is sent, and a kill made on the ghost meanwhile does not land (CopyKill::WaitsForGhost).
	[[nodiscard]] bool GhostOfOurs(RE::Actor* a_actor);

	// Before a save, after EndAllShields: the console's setghost 0 lands a frame after it is sent, so the ghosts it is
	// still to take off have their flag turned off for the save itself (a ghost saved stayed one for good in the game
	// that loaded it). AfterSave, once the save is written, turns it back on and sends setghost 0 again, which the
	// console leaves alone on a flag that reads off already: from the next frame, not the save's own message. Main thread.
	void HideGhostsFromSave();
	void AfterSave();

	// Before a load, ahead of Session::OnBeforeSaveOrLoad: the shields end with no console command (the load replaces the
	// copies), and what was known of them is forgotten.
	void BeforeLoad();
	// After a load: the ghosts of ours the loaded save's record names (LoadGhostRecord) are written down again, to come
	// off as each copy loads, whoever runs the NPC (GhostLedger); and from then on an actor whose ghost looks like one of
	// ours an older save left (BlastShield::Repairs) has it taken off, once per actor per load.
	void OnGameLoaded();

	// The co-save's record of the ghosts we set and have yet to see off (GhostLedger::Encode; empty: none), written with
	// each save and read back with it on the save's or load's thread (a_resolve: F4SE's ResolveFormID, for a changed
	// load order). Reverted before a load or a new game.
	[[nodiscard]] std::vector<std::uint8_t> SaveGhostRecord();
	void                                    LoadGhostRecord(std::span<const std::uint8_t> a_bytes, const std::function<std::optional<std::uint32_t>(std::uint32_t)>& a_resolve);
	void                                    RevertGhostRecord();

	// The ledger's counts and its open entries, for the dev channel's ghosts command.
	[[nodiscard]] std::string DescribeGhosts();

	// The grenade is shown in the hand of a stand-in replaying a friend's throw, from its wind-up to its release
	// (HandThrowable.h): set from bGrenadeInHand at load, and by the dev's handthrowable on|off|model (a_modelFallback:
	// the model database's own node too, on a hand the engine gave no WeaponLeft). Main thread, but for
	// HandThrowables(), which the animation hook reads.
	void               SetHandThrowables(bool a_on, bool a_modelFallback = false);
	[[nodiscard]] bool HandThrowables();
	[[nodiscard]] bool HandModelFallback();

	// A stand-in's plain bullet or beam is launched inert, so friends see its tracer or its laser fly (AttackKind::ShotReplay,
	// InertShot::Swaps): set from bFriendShotTrails at load, and by the dev's trails on|off. Off, it is held, as before.
	// Read on the main thread.
	void               SetShotTrails(bool a_on);
	[[nodiscard]] bool ShotTrails();

	// Takes the model out of this actor's hand: called before the actor is deleted.
	void DropHandThrowable(std::uint32_t a_actorFormId);

	// ... out of every hand: before a save or a load, and when the session ends.
	void DropHandThrowables();

	// A friend's stand-in, each frame (looked at every HandThrowable::SWEEP_EVERY): the grenade the engine keeps culled in
	// its left hand between throws is culled again when it is found drawn with no throw going on. Runs whatever
	// bGrenadeInHand says. Main thread.
	void SweepHand(RE::Actor* a_standIn);

	// An NPC died in our world (its form id: a plugin's, or a runtime NPC's that may be our copy of a friend's
	// spawn): a copy that was a ghost of ours then is counted and logged (the explosion reached it).
	void NoteDeath(std::uint32_t a_refId);

	// The NPCs this game runs (their reloads and aiming are queued; other NPCs' are not ours to report).
	void SetOwnedNpcs(std::vector<std::uint32_t> a_ids);
	// Our companions no other game runs (NpcSync's scan; one made at runtime too): their throws and shots arm the watches,
	// what they set off is ours to report.
	void SetOurCompanions(std::vector<std::uint32_t> a_ids);

	// Ends the gunshot sounds that would otherwise loop (automatic weapons' fire sounds loop until
	// stopped). Call every frame.
	void Frame();

	[[nodiscard]] std::string Describe();
}

namespace WeaponFire
{
	// Test: starts (or stops) recording the player's animation events; returns what was recorded.
	std::string LogAnimationEvents(bool a_start);

	// Test: also records this NPC's events (hooks NPCs first).
	void LogActor(RE::Actor* a_actor);
}
