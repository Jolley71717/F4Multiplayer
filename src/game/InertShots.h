#pragma once

#include "game/InertShot.h"

#include <cstdint>
#include <optional>
#include <string>

// A stand-in's or a copy's shot that would go off flies with no blast of its own: the engine's Projectile::Launch is
// hooked at its entry, and such a launch is made from an inert copy of the projectile record (InertShot.h has the
// decisions and the bytes; docs/DESIGN.md, "Who sets off an explosion"). The shooter's game reports the blast, and
// WeaponFire::ApplyExplosion sets it off here, once. The same hook sends every launch of a stand-in's where its friend
// aimed (InertShot::Aims): a flamer's stream or a harpoon of the engine's own went at whoever the stand-in looked at.
// A player's replayed shot says where it was aimed and what it fired (Expect, ShotAim.h): its launches go by that.
namespace InertShots
{
	// Puts the hook on Projectile::Launch, at plugin load. Only where the function begins as 1.11.240 has it and the
	// trampoline has room; otherwise nothing is hooked, and such shots stay held (AttackKind::ShotReplay). Whether it is in.
	bool Install();
	[[nodiscard]] bool Installed();
	// Whether a trail's impact on an actor is refused (InertImpact.h): the four calls were found and patched. Any thread.
	[[nodiscard]] bool PassesThrough();

	// Makes the inert copy of a projectile record before a replayed shot needs it, on the main thread (the launch may
	// come on another: a copy is made there too, but this is where forms are best made). Null is fine. A record that goes off
	// is copied for anyone; a plain bullet or beam only for a stand-in (a_standIn: its shot flies, InertShot::Swaps).
	void Prepare(RE::BGSProjectile* a_base, bool a_standIn = false);

	// Dev `trails tracer always|engine`: a stand-in's plain bullet or beam is launched with the launch data's tracer flag set, which
	// makes every one a tracer (the engine otherwise makes every tracerFrequency-th one of an actor's a tracer, InertShot::PROJECTILE_TRACER).
	// Off (the engine's) by default.
	void               SetForceTracer(bool a_on);
	[[nodiscard]] bool ForceTracer();

	// A stand-in's plain bullet or beam launched by us, not by its firing animation's "WeaponFire" (WeaponFire::PlayShot asks,
	// by InertShot::LaunchDirect): from its gun's muzzle (chest height when its 3D has none), along its friend's aim, one
	// launch per pellet (a shotgun's spread round the aim), each through our own hook, so it is swapped for the inert copy,
	// its damage zeroed and it is kept track of like any other trail. Nothing is launched when the actor is no stand-in,
	// holds no gun, has no attached cell or no known aim (neither the shot's nor the stand-in's), or the hook is not in; and
	// it is refused (trailsDirectRefused=) for any gun a replay would not fly inert as a trail, whoever calls: the trails
	// off, no plain bullet or beam, or an enchantment that lands on a hit (all by the stand-in's own gun). How many were
	// launched. An `always` shot that launched none counts (trailsDirectNone=). a_aim: the shot's own aim
	// (ShotAim::AnglesOf), used in place of the stand-in's when given. a_sent: what the shooter's gun fires, launched in
	// place of the stand-in's own gun's when SentRecord says so and it goes off nowhere (ShotAim::DirectUsesSentRecord).
	// Main thread.
	std::uint32_t Launch(RE::Actor* a_standIn, const std::optional<InertShot::Angles>& a_aim = std::nullopt, RE::BGSProjectile* a_sent = nullptr);

	// The shooter's record when a stand-in's launch of a_own is made from it (ShotAim::UsesSentRecord), else null: the
	// stand-in's own gun's record is the one. Either may be null.
	[[nodiscard]] RE::BGSProjectile* SentRecord(RE::BGSProjectile* a_own, RE::BGSProjectile* a_sent);

	// A player's shot is about to be replayed on their stand-in (WeaponFire::PlayShot, before the graph is told): for
	// ShotAim::EXPECT_FOR the stand-in's launches go where the shot says it was aimed (a_aim; none: the stand-in's own, as
	// before), and a launch of a_own (what the stand-in's gun fires now) is made from the inert copy of the shooter's
	// record instead (a_sent, when SentRecord has it used; its copy is made here, in the room kept for records friends'
	// shots name, InertShot::CopyRoom: with none left, the shot goes as if it named no record, counted). a_sentUnknown:
	// the shot named an id that names no projectile record of this game's (counted with those left with the stand-in's
	// own). Each replay replaces the last one's. The shooter's record its launches are made from, or null. The caller
	// passes no aim and no record with the trails off (ShotAim::GoesByShot), which forgets the last shot's. Main thread.
	RE::BGSProjectile* Expect(RE::Actor* a_standIn, const std::optional<InertShot::Angles>& a_aim, RE::BGSProjectile* a_own, RE::BGSProjectile* a_sent, bool a_sentUnknown = false);

	// What every stand-in's last replayed shot said of its launches (Expect) is forgotten: at a load (BeforeLoad), at the
	// session's end and when the trails are turned off. Any thread.
	void ForgetExpected();

	// Dev `trails mode graph|refused|always`: when a replayed shot's trail is launched directly (InertShot::Mode). The graph's
	// alone by default, until the direct launch has been seen right on the rig.
	void                          SetDirectMode(InertShot::Mode a_mode);
	[[nodiscard]] InertShot::Mode DirectMode();

	// Dev `launchlog <n>`: the next n launches of anyone's (our player's, an NPC's, a stand-in's) are written to the log in full, every
	// field of the launch data as the engine filled it, what the hook did, and the projectile made, followed for its first frames.
	// Read-only. How many are still to be logged.
	void              LogLaunches(int a_count);
	[[nodiscard]] int LaunchesToLog();

	// Whether an inert copy of this record exists (dev `proj`).
	[[nodiscard]] bool HasCopy(RE::BGSProjectile* a_base);

	// Every inert shot is kept a handle to while it flies (its base exists at runtime only, and the game saves projectile
	// references: InertShot.h). Once a frame, on the main thread: those the engine has deleted are let go of, and one that
	// is stale, or settled in a cell no longer attached, is ended (disabled, deleted, its record dropped).
	void Frame();

	// Before every save, after DespawnAll: every live inert shot is ended now (disabled, deleted, its record dropped), so none
	// is written into the save. How many were ended.
	std::uint32_t BeforeSave();

	// Before every load, after DespawnAll: every live inert shot is handed to the load (SaveGuard::HandOver), given its
	// record back so the load frees it, or let go of now when it takes none. Ended instead, it would stay in memory through
	// the load, deleted and with a base of this run alone: the load frees only what has a record. How many were handed over.
	std::uint32_t BeforeLoad();

	// A relayed explosion was placed from a record that spawns projectiles (WeaponFire::ApplyExplosion): for a moment an
	// unowned launch of that spawn record is swapped for its inert copy too (InertShot::SwapsSpawned). Null is fine.
	void ExpectSpawned(RE::BGSProjectile* a_spawn);

	// Counters for `net status`: launches seen, swapped, refused (no copy to be had), copies made, launches off the
	// main thread, stand-ins' plain bullets and beams swapped (trails=), shots live now, ended (stale, unloaded, or at a save or load), spawned children swapped, stand-ins'
	// launches of their own record given their friend's aim, the trails we launched directly (trailsDirect=, Launch: each
	// pellet, counted as trails= counts them, so trails= less trailsDirect= is the graph's own), the `always` shots of ours
	// that made none (trailsDirectNone=), the direct launches refused (trailsDirectRefused=: once a shot by Launch, once a
	// pellet by the hook's guard), the launches aimed by their shot's own aim (shotAims=), and those made from the
	// shooter's record (sentRecords=) or the shots left with the stand-in's own although they named another
	// (sentRecordsLeft=: an id that names no projectile record of this game's, no bullet, missile or beam, or no room
	// for its copy), the copies made for records friends' shots named and the room for them (sentCopies=n/64), and the
	// shots left so for want of that room (sentCopiesFull=); and a trail's impacts on an actor refused, so it flew on
	// through the body (trailPassThrough=, InertImpact.h; "unhooked" when the seven calls were not where 1.11.240 has them);
	// the engine launches flown with their blast and damage taken off for want of an inert copy (neutralLaunched=: the
	// copies' room or the live list full, or nothing made from the copy), the stand-ins' plain bullets and beams among
	// them and any other of theirs made from no trail's copy, put on the list that has them pass through bodies too
	// (neutralListed=, InertImpact::Flying; neutralListFull= those still flying when a newer one took their slot), and
	// their impacts on an actor refused (neutralPassThrough=), and those of a stand-in's spike, harpoon, syringe, stream or cone on our player with
	// friendly fire off (gunsPassThrough=, InertImpact::GunPasses).
	[[nodiscard]] std::string Describe();
}
