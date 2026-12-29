#include "game/InertShots.h"
#include "Runtime.h"

#include "game/Equipment.h"
#include "game/HookChain.h"
#include "game/InertImpact.h"
#include "game/InertShot.h"
#include "game/MuzzleFlash.h"
#include "game/Puppets.h"
#include "game/SaveGuard.h"
#include "game/ShotAim.h"
#include "game/WeaponFire.h"
#include "game/WorldSync.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <mutex>
#include <optional>
#include <thread>
#include <unordered_map>
#include <vector>

namespace InertShots
{
	namespace
	{
		// Projectile::Launch(ProjectileHandle& out, const ProjectileLaunchData&): fills out with the projectile it made
		// (nothing when none was) and returns &out. The engine's own code, after the hook's jump (InertShot::Continuation).
		using LaunchFn = RE::ProjectileHandle* (*)(RE::ProjectileHandle*, RE::ProjectileLaunchData*);
		LaunchFn          continuation = nullptr;
		std::atomic<bool> installed{ false };
		std::thread::id   mainThread;

		std::atomic<std::uint32_t> launches{ 0 };  // every launch the engine made since the hook went in
		std::atomic<std::uint32_t> swapped{ 0 };   // ... a stand-in's or a copy's, made from the inert copy of the record
		std::atomic<std::uint32_t> trails{ 0 };    // ... of those, a stand-in's plain bullet or beam (InertShot::IsPlainTrail): friends see it fly
		std::atomic<std::uint32_t> trailsLogged{ 0 };
		std::atomic<std::uint32_t> trailsTraced{ 0 };  // ... of those, made a tracer by the engine (InertShot::PROJECTILE_TRACER on the projectile)
		std::atomic<int>           launchLog{ 0 };     // dev `launchlog <n>`: the next n launches of anyone's are written out in full (LaunchHook)
		// Where LaunchInner says what it did to a launch, set only while LaunchHook logs one: a plain pointer, so nothing is
		// formatted when launchlog is off and no thread-local object with a destructor is left on the engine's threads.
		thread_local std::string*  ourNote = nullptr;
		std::atomic<bool>          forceTracer{ false };  // dev `trails tracer always`: a trail is launched with the tracer flag set
		std::atomic<InertShot::Mode> directMode{ InertShot::Mode::kGraph };  // dev `trails mode`: when a trail is launched by us (Launch)
		std::atomic<std::uint32_t>   trailsDirect{ 0 };                      // ... trails launched by us, not by the firing animation (each pellet)
		std::atomic<std::uint32_t>   trailsDirectNone{ 0 };                  // ... `always` shots of ours that made nothing (the graph's own fire was held)
		std::atomic<std::uint32_t>   directRefused{ 0 };                     // ... direct launches refused: a gun that must not fly so, or the hook's guard
		// Set while Launch calls the hook: the launch is ours, of data we filled (already aimed), and may only fly as a trail.
		// Taken (and cleared) as the hook begins, so a launch the engine makes from inside ours is not taken for ours.
		thread_local bool direct = false;
		// Set by LaunchInner while LaunchHook logs a launch that is a stand-in's trail: whose it is, "engine" or "direct" (a
		// string literal, so nothing is left to destroy on the engine's threads).
		thread_local const char* trailKind = nullptr;
		std::atomic<std::uint32_t> refused{ 0 };   // ... that got no copy (none could be made): nothing launched
		std::atomic<std::uint32_t> offMain{ 0 };   // ... swapped or refused on a thread other than the main one
		std::atomic<std::uint32_t> logged{ 0 };
		std::atomic<std::uint32_t> spawnedSwapped{ 0 };  // ... unowned children of a relayed explosion, swapped (ExpectSpawned)
		std::uint32_t              endedStale = 0;       // live shots ended by Frame: stale, or in a cell no longer attached
		std::uint32_t              endedForSave = 0;     // ... ended before a save or a load
		std::uint32_t              handedToLoad = 0;     // ... handed to a load, which freed them
		std::atomic<std::uint32_t> refusedFull{ 0 };   // launches refused for want of room in the live list
		std::uint32_t              dropped = 0;          // ... let go of: the engine deleted them (they hit something)
		std::uint32_t              droppedEarlyLogged = 0;
		std::uint32_t              aliveLogged = 0;
		std::atomic<std::uint32_t> unownedLogged{ 0 };
		std::atomic<std::uint32_t> leftLogged{ 0 };
		std::atomic<std::uint32_t> causedWatched{ 0 };  // launches by no actor for our player (its actor cause) that armed the shot watch
		std::atomic<std::uint32_t> causedLogged{ 0 };
		std::uint32_t              expectLogged = 0;

		// Whether a launch by no actor is our player's shot by its actor cause (InertShot::WatchesCausedLaunch: the
		// Minutemen's artillery shell, whose shooter's script names Game.GetPlayer()). The shooter's GetActorCause (slot
		// 102, +562C60, ID 2202634) is what Projectile::Launch (+E421E0) reads for the projectile; its first word is the
		// actor's handle (InertShot::ActorCauseLayout). Any thread: Launch runs on the script threads too.
		bool CausedByOurPlayer(RE::TESObjectREFR* a_shooter, bool a_shooterIsActor, bool a_goesOff)
		{
			if (!a_shooter || a_shooterIsActor || !a_goesOff) {
				return false;
			}
			const auto cause = reinterpret_cast<const InertShot::ActorCauseLayout*>(a_shooter->GetActorCause());
			auto       player = RE::PlayerCharacter::GetPlayerHandle();
			return cause && InertShot::WatchesCausedLaunch(a_shooterIsActor, a_goesOff, cause->actor, player ? player.get_handle() : 0u);
		}

		using Clock = std::chrono::steady_clock;

		// Every inert shot in flight (InertShot.h, "what becomes of an inert shot"): its handle and when it was launched.
		// Pushed by the launch hook on whatever thread it runs; read and ended on the main thread (Frame, BeforeSaveOrLoad).
		struct Live
		{
			RE::ProjectileHandle handle;  // the engine's own, from the launch
			Clock::time_point    launched;
			InertImpact::Listing flying;  // its listing on the Flying list, if it has one (ListFlying): taken off once the shot is gone
		};
		std::mutex            liveLock;
		std::vector<Live>     live;  // under liveLock
		constexpr std::size_t MAX_LIVE = 64;

		// The spawn record of a relayed explosion placed just now (ExpectSpawned), for the window its children are launched in.
		std::mutex         spawnLock;
		RE::BGSProjectile* expectedSpawn = nullptr;  // under spawnLock
		Clock::time_point  expectedAt{};             // under spawnLock

		// Ends an inert shot now, the way a projectile that hit something ends: disabled, deleted, and its record dropped
		// at once (SaveGuard::ExcludeOurs), so no save writes it and no load is left it. Main thread.
		void End(RE::TESObjectREFR* a_ref)
		{
			a_ref->Disable();
			a_ref->SetDelete(true);
			SaveGuard::ExcludeOurs(a_ref);
		}

		std::vector<Live> TakeLive()
		{
			std::scoped_lock l{ liveLock };
			return std::exchange(live, {});
		}

		void Keep(const Live& a_live)
		{
			std::scoped_lock l{ liveLock };
			live.push_back(a_live);
		}

		// Whether there is room to keep one more: a launch with none is refused (as the hold), so no inert shot flies untracked.
		bool HasRoom()
		{
			std::scoped_lock l{ liveLock };
			return live.size() < MAX_LIVE;
		}

		// The inert copies, one per projectile record, never freed (forms live as long as the game, as MuzzleFlash's art
		// objects do). The engine gives each a runtime form ID (FF...), kept in no save: a projectile of one caught in a save
		// loads as nothing. Each is a few hundred bytes. Plain records (friends' trails: every caliber, laser variant and modded
		// round a friend fires takes one) may fill all but COPIES_FOR_BLASTS, kept for records that go off, so a long session
		// of many guns never leaves friends' missiles held for want of a copy (`inertRefused=` counts any launch refused so).
		// The records friends' shots name have room of their own (InertShot::CopyRoom, `sentCopies=`), made on the main
		// thread only (Expect), so a friend's game can never take the room the stand-ins' own guns need.
		std::mutex                                                copyLock;
		std::unordered_map<RE::BGSProjectile*, RE::BGSProjectile*> copies;      // under copyLock
		std::size_t                                               sentCopies = 0;  // of copies, those made for a record a shot named; under copyLock
		// Of copies, those of a plain record (one that goes off nowhere): a stand-in's trail's base, which passes through
		// bodies (InertImpact.h). Added under copyLock, read with none by the impact check on the engine's threads.
		InertImpact::Trails<InertShot::MAX_COPIES + InertShot::MAX_SENT_COPIES> trailCopies;

		// A stand-in's plain bullet or beam that flew from no trail's copy (InertImpact::Lists: a neutral launch, a copy of a
		// record that goes off): the projectile itself, which passes through bodies all the same. Read with no lock by the
		// impact check. Every one listed is kept in live and taken off when it is gone (Frame, BeforeSave; a load clears
		// all), by its own listing (InertImpact::Listing), so the engine's next projectile at the same address and form id,
		// made before the gone one is seen gone, keeps its own listing; its life is only the guard against a missed one.
		InertImpact::Flying<MAX_LIVE> flyingTrails{ InertShot::MAX_LIFE };
		std::atomic<std::uint32_t>    flyingListed{ 0 };   // projectiles put on it
		std::atomic<std::uint32_t>    flyingEvicted{ 0 };  // ... of those, still flying when a newer one took their slot (they hit again)

		// The guns whose shots pass through our player with friendly fire off (InertImpact::ListsGun, GunPasses): a stand-in's spike, harpoon, syringe or stream.
		InertImpact::Flying<InertImpact::MAX_GUNS> standInGuns{ InertImpact::GUN_LIFE };

		std::chrono::milliseconds SinceEpoch(Clock::time_point a_at)
		{
			return std::chrono::duration_cast<std::chrono::milliseconds>(a_at.time_since_epoch());
		}

		// A projectile as the Flying list knows it (InertImpact::Flyer): its address, form id, shooter's handle and base. Only
		// plain reads of the projectile: asked on the engine's job threads too.
		InertImpact::Flyer FlyerOf(RE::Projectile* a_projectile)
		{
			return { .projectile = a_projectile, .id = a_projectile->GetFormID(), .shooter = a_projectile->shooter.get_handle(), .base = a_projectile->GetObjectReference() };
		}

		// Puts what a launch made (a_out) on the Flying list when InertImpact::Lists says so: a stand-in's (a_standIn) launch of
		// a plain bullet or beam (a_record, the stand-in's own gun's) whose base is no trail's copy (a_madeFrom: what it was
		// made from). The listing it made (none: nothing listed), which Keep holds to take it off once the shot is gone.
		InertImpact::Listing ListFlying(RE::ProjectileHandle* a_out, bool a_standIn, const RE::BGSProjectile* a_record, const RE::BGSProjectile* a_madeFrom)
		{
			if (!a_out || !a_record) {
				return {};
			}
			const bool plain = InertShot::IsPlainTrail(a_record->data.flags) && !InertShot::GoesOff(a_record->data.flags, a_record->data.explosionType != nullptr);
			if (!InertImpact::Lists(a_standIn, plain, trailCopies.Contains(static_cast<const RE::TESBoundObject*>(a_madeFrom)))) {
				return {};
			}
			const RE::NiPointer<RE::Projectile> made = a_out->get();
			const auto                          projectile = made.get();
			if (!projectile) {
				return {};
			}
			const auto added = flyingTrails.Add(FlyerOf(projectile), SinceEpoch(Clock::now()));
			if (added.evicted) {
				flyingEvicted.fetch_add(1, std::memory_order_relaxed);
			}
			flyingListed.fetch_add(1, std::memory_order_relaxed);
			return added.listing;
		}

		// A kept shot is gone (the engine deleted it, or we ended it or handed it to a load): its own listing off the Flying
		// list. A newer shot the engine made at its address and form id meanwhile was listed anew and stays listed.
		void Gone(const Live& a_live)
		{
			if (a_live.flying) {
				flyingTrails.Forget(a_live.flying);
			}
		}

		// Whose room a copy is made in, if one is to be made: a stand-in's own gun's record's, a record a friend's shot named
		// (Expect, main thread), or none (only one there already is looked up).
		enum class Room
		{
			kOwn,
			kSent,
			kNone,
		};

		// The record's copy, made now if there is none: the same motion, speed, range, model, light, sounds and impact
		// look, with no explosion (its proximity and timer gone with it), no force on what it hits, and nothing to pin or
		// pick up (InertShot::InertFlags). Null when the engine made no form or the copies are full (InertShot::CopyRoom).
		RE::BGSProjectile* CopyOf(RE::BGSProjectile* a_base, Room a_room = Room::kOwn)
		{
			std::scoped_lock l{ copyLock };
			if (const auto it = copies.find(a_base); it != copies.end()) {
				return it->second;
			}
			const bool goesOff = InertShot::GoesOff(a_base->data.flags, a_base->data.explosionType != nullptr);
			if (a_room == Room::kNone || !InertShot::CopyRoom(a_room == Room::kSent, goesOff, copies.size() - sentCopies, sentCopies)) {
				return nullptr;
			}
			const auto factory = RE::IFormFactory::GetFormFactories()[std::to_underlying(RE::ENUM_FORM_ID::kPROJ)];
			const auto form = factory ? factory->DoCreate() : nullptr;
			const auto copy = form ? form->As<RE::BGSProjectile>() : nullptr;
			if (!copy) {
				REX::WARN("InertShots: no projectile record could be made for the inert copy of {:08X}", a_base->GetFormID());
				return nullptr;
			}
			copy->data = a_base->data;
			copy->data.flags = InertShot::InertFlags(a_base->data.flags);
			copy->data.explosionType = nullptr;
			copy->data.explosionProximity = 0.0f;
			copy->data.explosionTimer = 0.0f;
			copy->data.force = 0.0f;
			copy->SetModel(a_base->GetModel());
			copy->muzzleFlashModel.SetModel(a_base->muzzleFlashModel.GetModel());
			copy->soundLevel = a_base->soundLevel;
			copy->boundData = a_base->boundData;
			copies.emplace(a_base, copy);
			sentCopies += a_room == Room::kSent;
			if (!goesOff) {
				trailCopies.Add(static_cast<RE::TESBoundObject*>(copy));  // a trail's base, as a projectile names it: it passes through bodies (InertImpact.h)
			}
			REX::INFO("InertShots: the inert copy of projectile {:08X} ('{}', flags {:X}, explosion {:08X}) made{}: flags {:X}, no explosion, no force", a_base->GetFormID(),
				a_base->GetModel() ? a_base->GetModel() : "", a_base->data.flags, a_base->data.explosionType ? a_base->data.explosionType->GetFormID() : 0,
				a_room == Room::kSent ? " for a friend's shot that named it" : "", copy->data.flags);
			return copy;
		}

		std::atomic<std::uint32_t> standInsAimed{ 0 };  // stand-ins' launches of the engine's own record given their friend's aim
		std::atomic<std::uint32_t> aimedLogged{ 0 };
		std::atomic<std::uint32_t> shotAims{ 0 };         // stand-ins' launches aimed by their shot's own aim (Expect)
		std::atomic<std::uint32_t> sentRecords{ 0 };      // ... made from their shooter's record, not the stand-in's own gun's
		std::atomic<std::uint32_t> sentRecordsLeft{ 0 };  // replayed shots that named another record, left with the stand-in's own
		std::atomic<std::uint32_t> sentCopiesFull{ 0 };   // ... of those, the ones left so for want of room for its copy (sentCopies=)
		std::atomic<std::uint32_t> sentLogged{ 0 };

		// What a player's replayed shot says of its stand-in's launches (Expect), by the stand-in's form id: written on the
		// main thread, read by the hook on whatever thread the launch comes on.
		struct Expected
		{
			std::optional<InertShot::Angles> aim;             // where the shot was aimed; none: the stand-in's own
			RE::BGSProjectile*               own = nullptr;   // what the stand-in's gun fired as the shot was replayed
			RE::BGSProjectile*               sent = nullptr;  // the shooter's record, launched in place of own; null: own
			Clock::time_point                at;
		};
		std::mutex                                  expectLock;
		std::unordered_map<std::uint32_t, Expected> expected;  // under expectLock
		constexpr std::size_t                       MAX_EXPECTED = 32;  // stand-ins that fired within ShotAim::EXPECT_FOR: a handful

		// What the stand-in's replayed shot of just now says of a launch of its, while it is fresh (ShotAim::Fresh).
		std::optional<Expected> ExpectedOf(const RE::Actor* a_standIn)
		{
			std::scoped_lock l{ expectLock };
			const auto       it = expected.find(a_standIn->GetFormID());
			if (it == expected.end() || !ShotAim::Fresh(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - it->second.at))) {
				return std::nullopt;
			}
			return it->second;
		}

		// What of a launch's data steers it, kept to be put back once the engine has read it (it is the caller's own).
		struct Steer
		{
			float              zAngle;
			float              xAngle;
			RE::TESObjectREFR* homingTarget;
			bool               autoAim;
			bool               alwaysHit;
			InertShot::Angles  aimed;   // what it was given instead
			bool               byShot;  // ... the shot's own aim as it left (Expect), not the stand-in's as the updates gave it
		};

		// Gives a puppet's launch its owner's aim (InertShot::LaunchAngles), with nothing left to pull it back toward whoever
		// the engine picked: no homing target, no auto-aim, no hit made certain. What it had, to put back (PutBack); none
		// when the owner's aim isn't known, and the launch is left as the engine aimed it. a_shot: where the replayed shot
		// this launch belongs to says it was aimed (Expect), which goes before the stand-in's own (Puppets::AimOf: the
		// position updates', a tenth of a second old and smoothed).
		std::optional<Steer> AimByOwner(RE::ProjectileLaunchData* a_data, const RE::Actor* a_actor, const std::optional<InertShot::Angles>& a_shot = std::nullopt)
		{
			InertShot::Angles angles{};
			if (a_shot) {
				angles = *a_shot;
			} else if (const auto aim = Puppets::AimOf(a_actor)) {
				angles = InertShot::LaunchAngles(aim->heading, aim->pitch);
			} else {
				return std::nullopt;
			}
			const Steer given{ .zAngle = a_data->zAngle, .xAngle = a_data->xAngle, .homingTarget = a_data->homingTarget, .autoAim = a_data->autoAim, .alwaysHit = a_data->alwaysHit, .aimed = angles, .byShot = a_shot.has_value() };
			a_data->zAngle = angles.z;
			a_data->xAngle = angles.x;
			a_data->homingTarget = nullptr;
			a_data->autoAim = false;
			a_data->alwaysHit = false;
			return given;
		}

		void PutBack(RE::ProjectileLaunchData* a_data, const Steer& a_given)
		{
			a_data->zAngle = a_given.zAngle;
			a_data->xAngle = a_given.xAngle;
			a_data->homingTarget = a_given.homingTarget;
			a_data->autoAim = a_given.autoAim;
			a_data->alwaysHit = a_given.alwaysHit;
		}

		std::atomic<std::uint32_t> neutralLaunched{ 0 };  // engine launches we would have refused, flown with their blast and damage taken off instead
		std::atomic<std::uint32_t> neutralLogged{ 0 };

		// An engine caller's launch that we cannot make inert (no room for a copy, the live list full, the engine made nothing from
		// the copy): the engine's weapon fire reads the projectile it asked for unchecked and crashes on an empty handle
		// (InertShot::MayComeBackEmpty), so the engine's own record is launched, and what it made has no blast and no damage, and
		// is ended with the inert ones (Keep, over the cap: there are few of these). a_data's record is the engine's again. A
		// stand-in's (a_standIn) plain bullet or beam so launched passes through bodies as its inert trail would have
		// (ListFlying): its damage zeroed, it would still hit, and an NPC react or turn on the stand-in.
		RE::ProjectileHandle* LaunchNeutral(RE::ProjectileHandle* a_out, RE::ProjectileLaunchData* a_data, RE::BGSProjectile* a_base, const char* a_why, bool a_standIn)
		{
			a_data->projectileBase = a_base;
			const auto result = continuation(a_out, a_data);
			RE::NiPointer<RE::Projectile> made;
			if (a_out) {
				made = a_out->get();
			}
			InertImpact::Listing listed;
			if (const auto projectile = made.get()) {
				projectile->explosion = nullptr;
				projectile->damage = 0.0f;
				listed = ListFlying(a_out, a_standIn, a_base, a_base);
				if (listed) {
					// The list is short: one overwritten in it hits again. With no gun on it that hit has no effect to apply (its gun's
					// enchantments are read off the projectile there), as a trap's has none.
					projectile->weaponSource.object = nullptr;
					projectile->weaponSource.instanceData.reset();
				}
				Keep({ .handle = *a_out, .launched = Clock::now(), .flying = listed });
			}
			neutralLaunched.fetch_add(1, std::memory_order_relaxed);
			if (neutralLogged.fetch_add(1) < 20) {
				REX::WARN("InertShots: a launch of {:08X} that could not be made inert ({}) flew as the engine's, with no blast and no damage{}", a_base->GetFormID(), a_why,
					!made ? " (the engine made none)" : listed ? ", passing through bodies as a trail" : "");
			}
			return result;
		}

		RE::ProjectileHandle* LaunchInner(RE::ProjectileHandle* a_out, RE::ProjectileLaunchData* a_data)
		{
			// Ours (Launch) is this launch alone: any the engine makes from inside it is its own again.
			const bool ours = std::exchange(direct, false);
			launches.fetch_add(1, std::memory_order_relaxed);
			const auto base = a_data ? a_data->projectileBase : nullptr;
			const auto shooter = a_data ? a_data->shooter : nullptr;
			const auto actor = shooter ? shooter->As<RE::Actor>() : nullptr;
			if (!base) {
				return continuation(a_out, a_data);
			}
			// A stand-in's or a copy's shot that goes off; or an unowned launch of the spawn record of a relayed explosion
			// placed just now (its children: a MIRV pack's, a Sentry Bot's cluster), which the shooter's game reports as
			// well (InertShot::SwapsSpawned).
			bool spawned = false;
			if (!actor) {
				std::scoped_lock l{ spawnLock };
				const auto since = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - expectedAt);
				spawned = expectedSpawn == base && InertShot::SwapsSpawned(false, true, since);
				if (expectedSpawn && since <= InertShot::SPAWN_WINDOW && unownedLogged++ < 20) {
					REX::INFO("InertShots: an unowned launch of {:08X} ({}) {} ms after a relayed explosion that spawns {:08X} was placed; shooter {}", base->GetFormID(),
						spawned ? "swapped" : "not the spawn record", since.count(), expectedSpawn->GetFormID(), shooter ? std::format("{:08X} (no actor)", shooter->GetFormID()) : "none");
				}
			}
			const bool standIn = actor && Puppets::IsPuppet(actor);
			// What the stand-in's replayed shot of just now says of this launch (Expect): where it was aimed, and what its
			// shooter's gun fires. Our own launch (Launch) was given both already.
			const auto expectation = standIn && !ours ? ExpectedOf(actor) : std::nullopt;
			const auto shotAim = expectation ? expectation->aim : std::nullopt;
			const bool puppets = actor && Puppets::IsRegistered(actor) && InertShot::Swaps(true, standIn, base->data.flags, base->data.explosionType != nullptr);
			// A stand-in's plain bullet or beam, swapped so friends see its trail (it goes off nowhere to begin with).
			const bool trail = puppets && !InertShot::GoesOff(base->data.flags, base->data.explosionType != nullptr);
			const bool tracer = a_data->tracer;  // as the engine had it, before the launch
			if (ours && !trail) {
				// Our own launch (Launch) of what turns out to be no stand-in's plain trail: never left to the engine, whose
				// record carries damage. Launch checks the same before it calls; this is the guard should the two ever differ.
				if (ourNote) {
					*ourNote = "refused (a direct launch of no trail)";
				}
				if (a_out) {
					a_out->reset();
				}
				if (directRefused.fetch_add(1) < 10) {
					REX::WARN("InertShots: a direct launch of {:08X} refused: no stand-in's plain bullet or beam (shooter {})", base->GetFormID(), shooter ? std::format("{:08X}", shooter->GetFormID()) : "none");
				}
				return a_out;
			}
			if (!puppets && !spawned && InertShot::Aims(standIn, false)) {
				// A stand-in's launch of its own record (a flamer's stream, a harpoon: AttackKind::ShotReplay): the engine's,
				// sent where its friend aimed rather than at whoever the engine has it look at (InertShot::Aims).
				const auto given = AimByOwner(a_data, actor, shotAim);
				if (InertImpact::ListsGun(standIn, puppets)) {
					// Before the engine makes it: a launch can settle a hit before it returns.
					standInGuns.Add(InertImpact::GunOf(actor->GetHandle().get_handle(), static_cast<const RE::TESBoundObject*>(base)), SinceEpoch(Clock::now()));
				}
				const auto result = continuation(a_out, a_data);
				if (given) {
					if (ourNote) {
						*ourNote = std::format("the engine's record, {} z={:.3f} x={:.3f}", given->byShot ? "aimed by its shot" : "owner-aimed", given->aimed.z, given->aimed.x);
					}
					const auto aimed = given->aimed;
					PutBack(a_data, *given);
					standInsAimed.fetch_add(1, std::memory_order_relaxed);
					shotAims += given->byShot;
					if (aimedLogged.fetch_add(1) < 20) {
						REX::INFO("InertShots: {:08X}'s launch of {:08X} sent where its friend aimed{} (heading {:.2f} pitch {:.2f}), {:.0f} degrees from where the engine had it go{}{}",
							actor->GetFormID(), base->GetFormID(), given->byShot ? " as the shot left" : "", aimed.z, aimed.x, InertShot::DegreesBetween({ .z = given->zAngle, .x = given->xAngle }, aimed),
							given->homingTarget ? std::format(", at {:08X}", given->homingTarget->GetFormID()) : "", given->autoAim || given->alwaysHit ? " (auto-aimed)" : "");
					}
				}
				return result;
			}
			if (!puppets && !spawned) {
				const bool goesOff = InertShot::GoesOff(base->data.flags, base->data.explosionType != nullptr);
				if (CausedByOurPlayer(shooter, actor != nullptr, goesOff)) {
					// A script's shot for our player (GitHub #1065): its blast is ours, looked for as a shell of ours is.
					WeaponFire::ArmShotWatch();
					causedWatched.fetch_add(1, std::memory_order_relaxed);
					if (causedLogged.fetch_add(1) < 20) {
						REX::INFO("InertShots: a launch of {:08X} by {:08X} (no actor) for our player (its actor cause): the shot watch is armed, so its blast is reported",
							base->GetFormID(), shooter->GetFormID());
					}
				}
				if (goesOff && leftLogged++ < 30) {
					REX::INFO("InertShots: a launch of {:08X} (goes off) left to the engine: shooter {}{}", base->GetFormID(), shooter ? std::format("{:08X}", shooter->GetFormID()) : "none",
						actor ? (actor == RE::PlayerCharacter::GetSingleton() ? " (our player)" : " (an actor)") : shooter ? " (no actor)" : "");
				}
				return continuation(a_out, a_data);
			}
			const auto shooterId = actor ? actor->GetFormID() : 0;
			const bool onMain = std::this_thread::get_id() == mainThread;
			if (!onMain) {
				++offMain;
			}
			if (!HasRoom()) {
				// The live list is full (MAX_LIVE in flight at once: near impossible, each ends on impact or by 12 s). As the hold:
				// nothing leaves the gun, so no inert shot ever flies untracked.
				++refusedFull;
				if (ourNote) {
					*ourNote = "refused (live list full)";
				}
				if (!InertShot::MayComeBackEmpty(ours)) {
					return LaunchNeutral(a_out, a_data, base, "the live list is full", standIn);
				}
				if (a_out) {
					a_out->reset();
				}
				if (logged.fetch_add(1) < 20) {
					REX::WARN("InertShots: {:08X}'s launch of {:08X} refused: {} inert shots in flight already", shooterId, base->GetFormID(), MAX_LIVE);
				}
				return a_out;
			}
			// Made from its shooter's record when the replayed shot named another than the stand-in's gun fires (Expect: only
			// while that gun fires what it did as the shot was replayed, and only when Expect had its copy made, on the main
			// thread: none is made here), and from the stand-in's own when that one's copy is not to be had.
			auto record = expectation && expectation->sent && expectation->own == base ? expectation->sent : base;
			auto copy = CopyOf(record, record != base ? Room::kNone : Room::kOwn);
			if (!copy && record != base) {
				record = base;
				copy = CopyOf(base);
			}
			const bool shooters = record != base;
			if (!copy) {
				// As the hold: nothing leaves the gun. The blast comes as the shooter's report all the same.
				++refused;
				if (ourNote) {
					*ourNote = "refused (no inert copy)";
				}
				if (!InertShot::MayComeBackEmpty(ours)) {
					return LaunchNeutral(a_out, a_data, base, "no inert copy of the record to be had", standIn);
				}
				if (a_out) {
					a_out->reset();
				}
				if (logged.fetch_add(1) < 20) {
					REX::WARN("InertShots: {:08X}'s launch of {:08X} refused: no inert copy of the record to be had", shooterId, base->GetFormID());
				}
				return a_out;
			}
			// A puppet's shot goes where its owner aimed, not at whoever the engine has it look at (InertShot::Aims).
			// Our own launch is aimed already (Launch: its friend's aim, and each pellet's place round it).
			const auto given = !ours && InertShot::Aims(standIn, puppets) ? AimByOwner(a_data, actor, shotAim) : std::nullopt;
			const bool aimed = given.has_value();
			const bool byShot = given && given->byShot;
			a_data->projectileBase = copy;
			// Dev `trails tracer always`: a trail's launch asks for a tracer, which the engine otherwise makes of every tracerFrequency-th
			// launch of the stand-in's (InertShot::PROJECTILE_TRACER).
			const bool forced = trail && forceTracer.load(std::memory_order_relaxed) && !tracer;
			if (forced) {
				a_data->tracer = true;
			}
			const auto result = continuation(a_out, a_data);
			a_data->projectileBase = base;  // the caller's own data again: nothing of ours is left for it to read
			if (forced) {
				a_data->tracer = false;
			}
			if (given) {
				PutBack(a_data, *given);
			}
			if (!InertShot::MayComeBackEmpty(ours) && (!a_out || !a_out->get())) {
				// The engine made nothing from the copy: its caller would crash on that, so the engine's own record flies instead.
				return LaunchNeutral(a_out, a_data, base, "the engine made no projectile from the copy", standIn);
			}
			++swapped;
			if (spawned) {
				++spawnedSwapped;
			}
			shotAims += byShot;
			if (shooters) {
				++sentRecords;
				if (sentLogged.fetch_add(1) < 20) {
					REX::INFO("InertShots: {:08X}'s launch of {:08X} made from its shooter's {:08X} ('{}', flags {:X}): what their gun fires", shooterId, base->GetFormID(), record->GetFormID(),
						record->GetModel() ? record->GetModel() : "", record->data.flags);
				}
			}
			RE::NiPointer<RE::Projectile> made;
			if (a_out) {
				made = a_out->get();
			}
			const auto projectile = made.get();
			if (trail) {
				++trails;
				// Counted as trails= counts, made or not, so trails= less trailsDirect= is the graph's own.
				trailsDirect += ours;
				if (ourNote) {
					trailKind = ours ? "direct" : "engine";
				}
				const bool traced = projectile && (projectile->flags & InertShot::PROJECTILE_TRACER) != 0;
				trailsTraced += traced;
				if (trailsLogged.fetch_add(1) < 20) {
					REX::INFO("InertShots: {:08X}'s plain {:08X} (flags {:X}, tracer every {}, launch data's tracer {}) launched as a trail: {}{}", shooterId, base->GetFormID(), base->data.flags, base->data.tracerFrequency, tracer ? "set" : "clear",
						!projectile ? "none made" : traced ? "a tracer" : "not a tracer", onMain ? "" : " (off the main thread)");
				}
			}
			// What the copy's record already says, said again on the projectile itself: no blast, no damage of its own.
			if (projectile) {
				projectile->explosion = nullptr;
				projectile->damage = 0.0f;
				// A stand-in's plain bullet or beam made from the copy of a record that goes off (its friend's shot named an
				// Explosive round, ShotAim::UsesSentRecord): its base is no trail's copy, so the projectile itself passes through.
				const auto listed = ListFlying(a_out, standIn, base, copy);
				Keep({ .handle = *a_out, .launched = Clock::now(), .flying = listed });
			}
			if (logged.fetch_add(1) < 20) {
				REX::INFO("InertShots: {:08X}'s {:08X} launched inert{}{}{} as projectile {:08X}{}{}", shooterId, base->GetFormID(),
					spawned ? " (a relayed explosion's child)" : "", aimed ? std::format(" aimed at heading {:.2f} pitch {:.2f}{}, {:.0f} degrees from where the engine had it go", given->aimed.z, given->aimed.x, byShot ? " (the shot's own aim)" : "", InertShot::DegreesBetween({ .z = given->zAngle, .x = given->xAngle }, given->aimed)) : "", onMain ? "" : " (off the main thread)", projectile ? projectile->GetFormID() : 0, projectile ? "" : " (none made)", trail ? ": a plain bullet or beam, seen in flight" : ": its blast comes as its shooter's game's report");
			}
			if (ourNote) {
				*ourNote = std::format("swapped for inert copy {:08X}{}{}{}", copy->GetFormID(), shooters ? std::format(" of its shooter's {:08X}", record->GetFormID()) : "",
					aimed ? std::format(", {} z={:.3f} x={:.3f}", byShot ? "aimed by its shot" : "owner-aimed", given->aimed.z, given->aimed.x) : "", forced ? ", tracer forced" : "");
				if (ours) {
					*ourNote += ", launched by us";
				}
			}
			return result;
		}

		// ---- dev `launchlog <n>`: every field of the next n launches (anyone's), and what the engine made of each ----------------------
		// Read-only: nothing here changes a launch. The launch data is written as the engine's caller filled it (before any swap of
		// ours; what the hook did is said after it), then the made projectile at once and, for its first frames, from the main thread.

		std::string FormId(const RE::TESForm* a_form)
		{
			return a_form ? std::format("{:08X}", a_form->GetFormID()) : "0";
		}

		// Who shot: our player, a stand-in (a friend's), a copy (an NPC its owner's game runs), another actor, or no actor.
		std::string ShooterKind(const RE::TESObjectREFR* a_shooter)
		{
			if (!a_shooter) {
				return "none";
			}
			const auto actor = const_cast<RE::TESObjectREFR*>(a_shooter)->As<RE::Actor>();
			const char* kind = !actor                                         ? "no actor" :
			                   actor == RE::PlayerCharacter::GetSingleton() ? "our player" :
			                   Puppets::IsPuppet(actor)                     ? "stand-in" :
			                   Puppets::IsRegistered(actor)                 ? "copy" :
			                                                                  "actor";
			return std::format("{:08X} ({})", a_shooter->GetFormID(), kind);
		}

		std::string DescribeLaunchData(const RE::ProjectileLaunchData& a_data)
		{
			const auto  base = a_data.projectileBase;
			std::string record = "none";
			if (base) {
				const auto& d = base->data;
				record = std::format("{:08X} '{}' flags={:X} tracerEvery={} speed={:.0f} range={:.0f} gravity={:.2f} fadeOut={:.2f} lifetime={:.2f} collisionRadius={:.2f} coneSpread={:.2f} light={} muzzleLight={} layer={} vats={} defaultWeapon={} decal={} soundLevel={}",
					base->GetFormID(), base->GetModel() ? base->GetModel() : "", d.flags, d.tracerFrequency, d.speed, d.range, d.gravity, d.fadeOutTime, d.lifetime, d.collisionRadius, d.coneSpread,
					FormId(d.light), FormId(d.muzzleFlashLight), FormId(d.collisionLayer), FormId(d.vatsProjectile), FormId(d.defaultWeaponSource), FormId(d.decalData), std::to_underlying(base->soundLevel.get()));
			}
			return std::format("origin=({:.1f},{:.1f},{:.1f}) normal=({:.2f},{:.2f},{:.2f}) record=[{}] shooter={} combatController={} weapon={} instance={} ammo={} equipIndex={} z={:.3f} x={:.3f} y={:.3f} homing={} cell={} spell={} castingSource={} poison={} area={} power={:.3f} scale={:.3f} coneMult={:.3f} limb={} alwaysHit={} noDamageOutsideCombat={} autoAim={} useOrigin={} defer={} tracer={} forceCone={} intentionalMiss={} allow3D={} penetrates={} ignoreNear={}",
				a_data.origin.x, a_data.origin.y, a_data.origin.z, a_data.contactNormal.x, a_data.contactNormal.y, a_data.contactNormal.z, record, ShooterKind(a_data.shooter),
				a_data.shooterCombatController ? "set" : "null", FormId(a_data.fromWeapon.object), a_data.fromWeapon.instanceData ? "set" : "null", FormId(a_data.fromAmmo), a_data.equipIndex.index,
				a_data.zAngle, a_data.xAngle, a_data.yAngle, FormId(a_data.homingTarget), FormId(a_data.parentCell), FormId(a_data.spell), std::to_underlying(a_data.castingSource), FormId(a_data.poison),
				a_data.area, a_data.power, a_data.scale, a_data.coneOfFireRadiusMult, std::to_underlying(a_data.targetLimb), a_data.alwaysHit, a_data.noDamageOutsideCombat, a_data.autoAim, a_data.useOrigin,
				a_data.deferInitialization, a_data.tracer, a_data.forceConeOfFire, a_data.intentionalMiss, a_data.allow3D, a_data.penetrates, a_data.ignoreNearCollisions);
		}

		std::string Describe3D(const RE::NiAVObject* a_3d)
		{
			if (!a_3d) {
				return "3d=none";
			}
			return std::format("3d='{}' culled={} flags={:X} fade={:.2f} worldScale={:.2f} at=({:.0f},{:.0f},{:.0f})", a_3d->name.c_str(), a_3d->GetAppCulled(), a_3d->GetFlags(), a_3d->fadeAmount,
				a_3d->world.scale, a_3d->world.translate.x, a_3d->world.translate.y, a_3d->world.translate.z);
		}

		// What the projectile struck, from its own impact list (Projectile::impacts, CommonLibF4): the reference (and its base and
		// name), the collision layer, where, and the material, at most 4. A beam that stops short shows here what stopped it. The
		// engine marks each one processed as it handles it (Projectile::ProcessImpacts, +E44930, ID 2236980) and keeps it in the list.
		std::string DescribeImpacts(RE::Projectile* a_projectile)
		{
			const auto& impacts = a_projectile->impacts;
			if (impacts.empty()) {
				return " impacts=none";
			}
			std::string out = std::format(" impacts={}:", impacts.size());
			std::size_t shown = 0;
			for (const auto& impact : impacts) {
				if (shown++ == 4) {
					out += " ...";
					break;
				}
				const auto ref = impact.collidee.get();
				const auto base = ref ? ref->GetObjectReference() : nullptr;
				out += std::format(" [{:08X} base={} '{}' layer={} at=({:.0f},{:.0f},{:.0f}) material={} processed={}]", ref ? ref->GetFormID() : 0, FormId(base),
					base ? RE::TESFullName::GetFullName(*base) : std::string_view{}, std::to_underlying(impact.collisionLayer), impact.location.x, impact.location.y, impact.location.z,
					FormId(impact.materialType), impact.processed);
			}
			return out;
		}

		std::string DescribeProjectile(RE::Projectile* a_projectile, bool a_with3D = true)
		{
			if (!a_projectile) {
				return "none made";
			}
			const auto  type = a_projectile->GetFormType();
			std::string beam;
			if (type == RE::ENUM_FORM_ID::kPBEA) {
				const auto b = static_cast<RE::BeamProjectile*>(a_projectile);
				beam = std::format(" beam: castResult={} baseModelLength={:.1f} transformSet={} queueUncull={} dealtDamage={} copiedTracer={} copiedAllow3D={}", b->castResult ? "set" : "null", b->baseModelLength,
					b->transformSet, b->queueUncull, b->dealtDamage, b->launchData.tracer, b->launchData.allow3D);
			}
			return std::format("{:08X} type={} flags={:X} tracer={} base={} at=({:.0f},{:.0f},{:.0f}) damage={:.2f} power={:.2f} range={:.0f} speedMult={:.2f} scale={:.2f} alpha={:.2f} age={:.3f} moved={:.0f} weapon={} ammo={} explosion={} light={} muzzleArt={} disabled={} deleted={} {}{}",
				a_projectile->GetFormID(), std::to_underlying(type), a_projectile->flags, (a_projectile->flags & InertShot::PROJECTILE_TRACER) != 0, FormId(a_projectile->GetObjectReference()),
				a_projectile->data.location.x, a_projectile->data.location.y, a_projectile->data.location.z, a_projectile->damage, a_projectile->power, a_projectile->range, a_projectile->speedMult,
				a_projectile->scale, a_projectile->alpha, a_projectile->age, a_projectile->distanceMoved, FormId(a_projectile->weaponSource.object), FormId(a_projectile->ammoSource), FormId(a_projectile->explosion),
				a_projectile->light ? "set" : "null", a_projectile->muzzleFlashArt ? "set" : "null", a_projectile->IsDisabled(), a_projectile->IsDeleted(), a_with3D ? Describe3D(a_projectile->Get3D()) : std::string("3d=(read next frame)"), beam) + DescribeImpacts(a_projectile);
		}

		// A stand-in's trail's launch data, as its caller filled it: what InertShots::Launch fills by hand, for an engine launch
		// and a direct one to be compared field by field (launchlog's trail= line).
		std::string TrailFields(const RE::ProjectileLaunchData& a_data)
		{
			return std::format("castingSource={} defer={} useOrigin={} allow3D={} coneMult={:.3f} power={:.3f} scale={:.3f} equipIndex={} instance={} area={} combatController={} forceCone={} tracer={} homing={} autoAim={} alwaysHit={}",
				std::to_underlying(a_data.castingSource), a_data.deferInitialization, a_data.useOrigin, a_data.allow3D, a_data.coneOfFireRadiusMult, a_data.power, a_data.scale, a_data.equipIndex.index,
				a_data.fromWeapon.instanceData ? "set" : "null", a_data.area, a_data.shooterCombatController ? "set" : "null", a_data.forceConeOfFire, a_data.tracer, FormId(a_data.homingTarget), a_data.autoAim,
				a_data.alwaysHit);
		}

		// ... and what was made of it (its damage as the hook left it).
		std::string TrailMade(RE::Projectile* a_projectile)
		{
			if (!a_projectile) {
				return "none made";
			}
			return std::format("made {:08X} muzzleArt={} light={} tracer={} damage={:.2f}", a_projectile->GetFormID(), a_projectile->muzzleFlashArt ? "set" : "null", a_projectile->light ? "set" : "null",
				(a_projectile->flags & InertShot::PROJECTILE_TRACER) != 0, a_projectile->damage);
		}

		// Projectiles of logged launches, followed for their first frames on the main thread (Frame).
		struct Followed
		{
			RE::ProjectileHandle handle;
			Clock::time_point    launched;
			std::uint32_t        ticket;
			int                  lines = 0;
		};
		std::mutex            followLock;
		std::vector<Followed> followed;  // under followLock
		std::atomic<std::uint32_t> launchTickets{ 0 };

		RE::ProjectileHandle* LaunchHook(RE::ProjectileHandle* a_out, RE::ProjectileLaunchData* a_data)
		{
			if (launchLog.load(std::memory_order_relaxed) <= 0 || launchLog.fetch_sub(1) <= 0) {
				return LaunchInner(a_out, a_data);
			}
			const auto ticket = ++launchTickets;
			const bool onMain = std::this_thread::get_id() == mainThread;
			REX::INFO("launchlog #{}: {}{}", ticket, a_data ? DescribeLaunchData(*a_data) : "no data", onMain ? "" : " (off the main thread)");
			std::string note;
			const auto  fields = a_data ? TrailFields(*a_data) : std::string();
			trailKind = nullptr;
			ourNote = &note;
			const auto result = LaunchInner(a_out, a_data);
			ourNote = nullptr;
			const auto kind = std::exchange(trailKind, nullptr);
			RE::NiPointer<RE::Projectile> made;
			if (a_out) {
				made = a_out->get();
			}
			// Its 3D is read here only on the main thread: off it the engine may still be attaching it (FollowLogged reads it next frame).
			REX::INFO("launchlog #{}: {} -> {}", ticket, note.empty() ? "the engine's own launch" : note, DescribeProjectile(made.get(), onMain));
			if (kind) {
				// A stand-in's trail, the engine's launch or ours: the fields a direct launch fills by hand, on one line, to be set
				// side by side.
				REX::INFO("launchlog #{} trail={}: {} -> {}", ticket, kind, fields, TrailMade(made.get()));
			}
			if (made) {
				std::scoped_lock l{ followLock };
				if (followed.size() < 16) {
					followed.push_back({ .handle = *a_out, .launched = Clock::now(), .ticket = ticket });
				}
			}
			return result;
		}

		// Each followed projectile at its first frames (up to 6 lines, 1.5 s), then when it is gone.
		void FollowLogged()
		{
			std::scoped_lock l{ followLock };
			const auto       now = Clock::now();
			std::erase_if(followed, [&](Followed& a_f) {
				const auto age = std::chrono::duration_cast<std::chrono::milliseconds>(now - a_f.launched).count();
				const auto ref = a_f.handle.get();
				if (!ref || ref->IsDeleted()) {
					REX::INFO("launchlog #{}: gone {} ms after its launch", a_f.ticket, age);
					return true;
				}
				if (a_f.lines < 6 && (a_f.lines < 3 || age >= 100 * (a_f.lines - 1))) {
					++a_f.lines;
					REX::INFO("launchlog #{}: at {} ms {}", a_f.ticket, age, DescribeProjectile(ref.get()));
				}
				return age > 1500;
			});
		}

		// ---- a trail passes through bodies (InertImpact.h) -------------------------------------------------------------------
		// Projectile::IsValidImpact(collidee, CFilter, projectile, hknpBodyId). CFilter and hknpBodyId are 4-byte values the
		// engine passes in edx and r9d; CommonLibF4's CFilter declares a destructor, which would have the compiler pass it by
		// address, so both are taken as the plain numbers they are.
		using ValidImpactFn = bool (*)(RE::TESObjectREFR*, std::uint32_t, RE::Projectile*, std::uint32_t);
		ValidImpactFn              originalValidImpact = nullptr;
		std::atomic<bool>          impactsInstalled{ false };
		std::atomic<std::uint32_t> passedThrough{ 0 };  // impacts of a trail on an actor refused: it flew on through the body
		std::atomic<std::uint32_t> flyingPassedThrough{ 0 };  // ... of a listed one (InertImpact::Flying), not an inert copy
		std::atomic<std::uint32_t> gunsPassedThrough{ 0 };    // ... of a stand-in's gun that fires the engine's own record (standInGuns)
		std::atomic<std::uint32_t> passedLogged{ 0 };

		// Asked on whatever thread the engine updates the projectile on (a job thread, Havok's): only the engine's own answer,
		// plain reads of the projectile and the collidee, and the copies' and the Flying lists, which take no lock. Nothing here
		// may throw.
		bool ValidImpactHook(RE::TESObjectREFR* a_collidee, std::uint32_t a_filter, RE::Projectile* a_projectile, std::uint32_t a_body)
		{
			const bool valid = originalValidImpact(a_collidee, a_filter, a_projectile, a_body);
			if (!valid || !a_collidee || !a_projectile) {
				return valid;
			}
			const bool actor = a_collidee->GetFormType() == RE::ENUM_FORM_ID::kACHR;
			if (!actor) {
				return valid;
			}
			// An inert copy of a plain record (its base), or a stand-in's plain bullet or beam that flew from none (the
			// projectile itself, InertImpact::Flying: a neutral launch).
			const bool copied = trailCopies.Contains(static_cast<const RE::TESBoundObject*>(a_projectile->GetObjectReference()));
			const bool listed = !copied && flyingTrails.Contains(FlyerOf(a_projectile), SinceEpoch(Clock::now()));
			const bool ourPlayer = a_collidee == RE::PlayerCharacter::GetSingleton();
			const bool gun = !copied && !listed && ourPlayer &&
			                 InertImpact::GunPasses(standInGuns.Contains(InertImpact::GunOf(a_projectile->shooter.get_handle(), a_projectile->GetObjectReference()), SinceEpoch(Clock::now())), ourPlayer, WorldSync::FriendlyFire());
			if (!InertImpact::Refused(valid, copied || listed || gun, actor)) {
				return valid;
			}
			(gun ? gunsPassedThrough : listed ? flyingPassedThrough : passedThrough).fetch_add(1, std::memory_order_relaxed);
			if (passedLogged.fetch_add(1, std::memory_order_relaxed) < 10) {
				const auto base = a_projectile->GetObjectReference();
				REX::INFO("InertShots: {} {:08X} ({} {:08X}) passed through actor {:08X}{} (layer {}): no hit{}", gun ? "stand-in's own-record shot" : listed ? "stand-in's plain shot" : "inert trail", a_projectile->GetFormID(),
					gun || listed ? "the engine's record" : "copy", base ? base->GetFormID() : 0, a_collidee->GetFormID(), a_collidee == RE::PlayerCharacter::GetSingleton() ? " (our player)" : "", a_filter & 0x7F,
					std::this_thread::get_id() == mainThread ? "" : " (off the main thread)");
			}
			return false;
		}

		// Patches the seven calls of IsValidImpact (InertImpact::SITES), all or none.
		void InstallImpacts()
		{
			auto& trampoline = REL::GetTrampoline();
			if (trampoline.free_size() < InertImpact::CALL_STUB) {
				REX::WARN("InertShots: no room for the impact check ({} bytes free); friends' harmless trails still hit whoever they reach (0 damage)", trampoline.free_size());
				return;
			}
			static_assert(InertImpact::IS_VALID_IMPACT == 2237061);  // the number spelled out for tools/addrcheck.ps1
			const auto                                       target = REL::ID(2237061).address();
			constexpr auto                                   count = InertImpact::SITES.size();
			std::array<std::uintptr_t, count>                at{};
			std::array<std::array<std::uint8_t, 5>, count>   bytes{};
			for (std::size_t i = 0; i < count; ++i) {
				at[i] = HookChain::Site(InertImpact::SITES[i].id, InertImpact::SITES[i].offset, target);
				std::memcpy(bytes[i].data(), reinterpret_cast<const void*>(at[i]), bytes[i].size());
			}
			// Each call may hold another plugin's hook of the function instead. When every one holds that same hook, ours goes in
			// front of it at each and calls it (the calls share one original).
			std::array<HookChain::Found, std::tuple_size_v<decltype(at)>> found{};
			for (std::size_t i = 0; i < found.size(); ++i) {
				found[i] = HookChain::AtCall(at[i], target);
			}
			const auto sites = InertImpact::Check(bytes, at, target);
			if (!HookChain::Common(found)) {
				REX::WARN("InertShots: {} of the {} calls to Projectile::IsValidImpact are not where 1.11.240 has them (another plugin's patch?); none patched, so friends' harmless trails still hit whoever they reach (0 damage)",
					sites.total - sites.calling, sites.total);
				return;
			}
			for (const auto& one : found) {
				HookChain::Note(one, "InertShots: a call of Projectile::IsValidImpact");
			}
			for (const auto site : at) {
				// The same function at each site: the first patch's answer is the original.
				const auto original = trampoline.write_call<5>(site, &ValidImpactHook);
				if (!originalValidImpact) {
					originalValidImpact = reinterpret_cast<ValidImpactFn>(original);
				}
			}
			impactsInstalled = true;
			REX::INFO("InertShots: Projectile::IsValidImpact (+{:X}, {} calls) refuses a friend's trail's impact on an actor: it flies on through the body", REL::ID(2237061).offset(), count);
		}
	}

	bool PassesThrough()
	{
		return impactsInstalled.load(std::memory_order_relaxed);
	}

	bool Install()
	{
		if (installed) {
			return true;
		}
		static_assert(InertShot::LAUNCH_ID == 2236958);  // the number spelled out for tools/addrcheck.ps1
		constexpr REL::ID LAUNCH{ 0, 0, 2236958 };  // old-gen and next-gen not read yet
		static const Runtime::Feature feature{ "InertShots", { LAUNCH } };
		if (!feature.On()) {
			return false;
		}
		const auto function = *Runtime::TryAddress(LAUNCH);
		std::array<std::uint8_t, InertShot::ENTRY_BYTES.size()> bytes{};
		std::memcpy(bytes.data(), reinterpret_cast<const void*>(function), bytes.size());
		// A hook on the function's entry replaces its first bytes and runs them again from a copy (the continuation), so it
		// can't be put in front of another plugin's entry hook the way a call's can. That one's bytes are left alone with
		// the warning below (docs/HOOKS.md). A plugin that hooks the entry after ours finds a plain jmp there, which the
		// usual detour libraries carry over, so both run.
		if (!InertShot::EntryMatches(bytes)) {
			REX::WARN("InertShots: Projectile::Launch doesn't begin as 1.11.240 has it (another plugin's hook?); friends' missiles and shells stay held, not shown in flight");
			return false;
		}
		auto& trampoline = REL::GetTrampoline();
		if (trampoline.free_size() < InertShot::TRAMPOLINE_NEEDED) {
			REX::WARN("InertShots: no room for the hook on Projectile::Launch ({} bytes free); friends' missiles and shells stay held, not shown in flight", trampoline.free_size());
			return false;
		}
		const auto stub = reinterpret_cast<std::uintptr_t>(trampoline.allocate(InertShot::CONTINUATION_SIZE));
		const auto code = InertShot::Continuation(stub, function);
		if (!code) {
			REX::WARN("InertShots: the trampoline is out of a jump's reach of Projectile::Launch; friends' missiles and shells stay held, not shown in flight");
			return false;
		}
		std::memcpy(reinterpret_cast<void*>(stub), code->data(), code->size());
		REX::W32::FlushInstructionCache(REX::W32::GetCurrentProcess(), reinterpret_cast<const void*>(stub), code->size());
		continuation = reinterpret_cast<LaunchFn>(stub);
		mainThread = std::this_thread::get_id();
		trampoline.write_jmp<5>(function, &LaunchHook);
		installed = true;
		REX::INFO("InertShots: Projectile::Launch (+{:X}) hooked: a stand-in's or a copy's shot that would go off is launched inert", function - REX::FModule::GetExecutingModule().GetBaseAddress());
		InstallImpacts();  // only with the launch hook in: with none, no trail is ever launched from a copy
		return true;
	}

	bool Installed()
	{
		return installed.load(std::memory_order_relaxed);
	}

	void Prepare(RE::BGSProjectile* a_base, bool a_standIn)
	{
		if (installed && a_base && (InertShot::GoesOff(a_base->data.flags, a_base->data.explosionType != nullptr) || (a_standIn && InertShot::IsPlainTrail(a_base->data.flags)))) {
			CopyOf(a_base);
		}
	}

	void LogLaunches(int a_count)
	{
		launchLog = std::max(a_count, 0);
	}

	int LaunchesToLog()
	{
		return std::max(launchLog.load(), 0);
	}

	void SetForceTracer(bool a_on)
	{
		forceTracer = a_on;
	}

	bool ForceTracer()
	{
		return forceTracer.load(std::memory_order_relaxed);
	}

	void SetDirectMode(InertShot::Mode a_mode)
	{
		directMode = a_mode;
	}

	InertShot::Mode DirectMode()
	{
		return directMode.load(std::memory_order_relaxed);
	}

	RE::BGSProjectile* SentRecord(RE::BGSProjectile* a_own, RE::BGSProjectile* a_sent)
	{
		if (!a_own || !a_sent) {
			return nullptr;
		}
		return ShotAim::UsesSentRecord(true, a_sent == a_own, a_own->data.flags, a_own->data.explosionType != nullptr, a_sent->data.flags) ? a_sent : nullptr;
	}

	RE::BGSProjectile* Expect(RE::Actor* a_standIn, const std::optional<InertShot::Angles>& a_aim, RE::BGSProjectile* a_own, RE::BGSProjectile* a_sent, bool a_sentUnknown)
	{
		if (!installed || !a_standIn || std::this_thread::get_id() != mainThread || !Puppets::IsPuppet(a_standIn)) {
			return nullptr;
		}
		const auto id = a_standIn->GetFormID();
		auto       sent = SentRecord(a_own, a_sent);
		// Its copy is made here on the main thread, where forms are best made (Prepare), in the room kept for records
		// friends' shots name (InertShot::CopyRoom): with none left, the shot goes as if it named no record.
		if (sent && !CopyOf(sent, Room::kSent)) {
			++sentRecordsLeft;
			if (sentCopiesFull.fetch_add(1) < 10) {
				REX::INFO("InertShots: {:08X}'s shot names {:08X}, not what its own gun fires ({:08X}): left with its own, the {} copies kept for records friends' shots name are made already", id,
					sent->GetFormID(), a_own->GetFormID(), InertShot::MAX_SENT_COPIES);
			}
			sent = nullptr;
		} else if (!sent && ((a_sent && a_own && a_sent != a_own) || a_sentUnknown) && sentRecordsLeft.fetch_add(1) < 10) {
			if (a_sent) {
				REX::INFO("InertShots: {:08X}'s shot names {:08X} (flags {:X}), not what its own gun fires ({:08X}, flags {:X}): left with its own (no bullet, missile or beam, or its own launch is the engine's)", id,
					a_sent->GetFormID(), a_sent->data.flags, a_own ? a_own->GetFormID() : 0, a_own ? a_own->data.flags : 0);
			} else {
				REX::INFO("InertShots: {:08X}'s shot names no projectile record of this game's: left with its own gun's", id);
			}
		}
		std::scoped_lock l{ expectLock };
		if (!a_aim && !sent) {
			expected.erase(id);  // nothing to say of this one: the last shot's says nothing of it either
			return nullptr;
		}
		const auto now = Clock::now();
		if (expected.size() >= MAX_EXPECTED) {
			std::erase_if(expected, [&](const auto& a_entry) { return !ShotAim::Fresh(std::chrono::duration_cast<std::chrono::milliseconds>(now - a_entry.second.at)); });
		}
		if (expected.size() < MAX_EXPECTED || expected.contains(id)) {
			expected.insert_or_assign(id, Expected{ .aim = a_aim, .own = a_own, .sent = sent, .at = now });
		}
		return sent;
	}

	void ForgetExpected()
	{
		std::scoped_lock l{ expectLock };
		expected.clear();
	}

	namespace
	{
		// A direct launch refused before any is made: the gun must not fly this way (Launch). Counted (trailsDirectRefused=).
		std::uint32_t Refuse(RE::Actor* a_standIn, RE::BGSProjectile* a_base, const char* a_why)
		{
			if (directRefused.fetch_add(1) < 10) {
				REX::WARN("InertShots: a direct launch of {:08X}'s {:08X} refused: {}", a_standIn->GetFormID(), a_base ? a_base->GetFormID() : 0, a_why);
			}
			return 0;
		}

		std::uint32_t LaunchShot(RE::Actor* a_standIn, const std::optional<InertShot::Angles>& a_aim, RE::BGSProjectile* a_sent)
		{
			if (!installed || !a_standIn || std::this_thread::get_id() != mainThread || !Puppets::IsPuppet(a_standIn)) {
				return 0;
			}
			auto       fires = MuzzleFlash::GunFires(a_standIn);
			const auto own = fires.projectile;
			const auto cell = a_standIn->GetParentCell();
			if (!fires.weapon || !own || !cell || !cell->IsAttached()) {
				return 0;
			}
			// Only what a replay flies inert as a trail, checked here and not left to the caller (InertShot::DirectRefusal): by
			// the stand-in's own gun, as the replay decides it, whatever the shooter's record.
			if (const auto why = InertShot::DirectRefusal(WeaponFire::ShotTrails(), own->data.flags, own->data.explosionType != nullptr, fires.enchanted, PassesThrough())) {
				return Refuse(a_standIn, own, why);
			}
			// The shot's own aim when it carries one, else the stand-in's as the position updates gave it.
			auto aimed = a_aim;
			if (!aimed) {
				if (const auto aim = Puppets::AimOf(a_standIn)) {
					aimed = InertShot::LaunchAngles(aim->heading, aim->pitch);
				}
			}
			if (!aimed) {
				return 0;
			}
			// The shooter's record when it is another plain one (a record that goes off is never ours to launch: the hook
			// refuses a direct launch of no trail) whose copy Expect had made (none is made for it here, in the stand-ins' room).
			const auto             sent = SentRecord(own, a_sent);
			const auto             base = sent && ShotAim::DirectUsesSentRecord(true, sent->data.flags, sent->data.explosionType != nullptr) && HasCopy(sent) ? sent : own;
			const auto&            at = a_standIn->data.location;
			const InertShot::Point feet{ .x = at.x, .y = at.y, .z = at.z };
			const auto             origin = InertShot::MuzzleOrigin(feet, fires.muzzle ? std::optional<InertShot::Point>{ { .x = fires.muzzle->x, .y = fires.muzzle->y, .z = fires.muzzle->z } } : std::nullopt);
			const auto             angles = *aimed;
			const int              pellets = InertShot::Pellets(fires.pellets);
			const float            spread = InertShot::SpreadOf(base->data.coneSpread);

			// The launch's data, every field not named here null, zero or false: among them the homing target, auto-aim, the
			// certain hit, the combat controller, the spell, the poison and the area. The casting source is the one the engine's
			// own launch of a stand-in's gun trail carries (launchlog's trail=engine lines on the rig; 0 made ours differ). The
			// weapon instance is built by the engine's own constructor and holds the instance until the data goes.
			RE::ProjectileLaunchData data{
				.origin{ origin.x, origin.y, origin.z },
				.projectileBase = base,  // the hook swaps it for its inert copy
				.shooter = a_standIn,
				.fromWeapon{ fires.weapon, fires.instance.get() },
				.fromAmmo = fires.ammo,
				.equipIndex{ fires.equipIndex },
				.parentCell = cell,
				.castingSource = static_cast<RE::MagicSystem::CastingSource>(InertShot::ENGINE_GUN_CASTING_SOURCE),
				.power = 1.0f,
				.scale = 1.0f,
				.coneOfFireRadiusMult = 1.0f,
				.targetLimb = RE::BGSBodyPartDefs::LIMB_ENUM::kNone,
				.useOrigin = true,
				.allow3D = true,
			};

			std::uint32_t made = 0;
			for (int i = 0; i < pellets; ++i) {
				const auto pellet = InertShot::PelletAngles(angles, i, pellets, spread);
				data.zAngle = pellet.z;
				data.xAngle = pellet.x;
				RE::ProjectileHandle handle;
				direct = true;  // taken by the hook as it begins
				LaunchHook(&handle, &data);
				direct = false;
				if (handle.get()) {
					++made;
				}
			}
			if (a_aim) {
				shotAims += made;
			}
			if (base != own) {
				sentRecords += made;
			}
			static std::uint32_t directLogged = 0;
			if (directLogged++ < 20) {
				const bool  fromMuzzle = fires.muzzle && origin == InertShot::Point{ .x = fires.muzzle->x, .y = fires.muzzle->y, .z = fires.muzzle->z };
				const char* stance = Equipment::InPowerArmor(a_standIn) ? "in power armor" : a_standIn->IsSneaking() ? "crouched" : "standing";
				REX::INFO("InertShots: {:08X}'s {:08X}{} launched by us: {} of {} made, from ({:.0f},{:.0f},{:.0f}){}, heading {:.2f} pitch {:.2f}{}, spread {:.1f} degrees", a_standIn->GetFormID(), base->GetFormID(),
					base != own ? std::format(" (its shooter's, for its own gun's {:08X})", own->GetFormID()) : "", made, pellets, origin.x, origin.y, origin.z,
					fromMuzzle ? std::string(" (the muzzle)") : std::format(" (chest height, {}: no muzzle to go by)", stance), angles.z, angles.x, a_aim ? " (the shot's own aim)" : "", pellets > 1 ? spread : 0.0f);
			}
			return made;
		}
	}

	std::uint32_t Launch(RE::Actor* a_standIn, const std::optional<InertShot::Angles>& a_aim, RE::BGSProjectile* a_sent)
	{
		const auto made = LaunchShot(a_standIn, a_aim, a_sent);
		// In `always` the graph's own fire was held: a shot of ours that made nothing flew for nobody.
		if (made == 0 && DirectMode() == InertShot::Mode::kAlways) {
			++trailsDirectNone;
		}
		return made;
	}

	bool HasCopy(RE::BGSProjectile* a_base)
	{
		std::scoped_lock l{ copyLock };
		return copies.contains(a_base);
	}

	void Frame()
	{
		if (!installed) {
			return;
		}
		FollowLogged();
		auto       shots = TakeLive();
		const auto now = Clock::now();
		std::erase_if(shots, [&](const Live& a_live) {
			const auto ref = a_live.handle.get();
			if (!ref || ref->IsDeleted()) {
				++dropped;
				Gone(a_live);
				if (const auto age = std::chrono::duration_cast<std::chrono::milliseconds>(now - a_live.launched); age < std::chrono::milliseconds(500) && droppedEarlyLogged++ < 10) {
					REX::INFO("InertShots: an inert shot was gone {} ms after its launch ({})", age.count(), ref ? "deleted" : "its handle no longer resolves");
				}
				return true;
			}
			const auto cell = ref->GetParentCell();
			if (aliveLogged < 4) {
				++aliveLogged;
				REX::INFO("InertShots: inert shot {:08X} alive {} ms after its launch at ({:.0f},{:.0f},{:.0f}), 3d={} cell={:08X}{}", ref->GetFormID(),
					std::chrono::duration_cast<std::chrono::milliseconds>(now - a_live.launched).count(), ref->data.location.x, ref->data.location.y, ref->data.location.z,
					ref->Get3D() != nullptr, cell ? cell->GetFormID() : 0, cell && cell->IsAttached() ? " (attached)" : "");
			}
			if (InertShot::Stale(std::chrono::duration_cast<std::chrono::milliseconds>(now - a_live.launched), cell && cell->IsAttached())) {
				End(ref.get());
				++endedStale;
				Gone(a_live);
				return true;
			}
			return false;
		});
		for (const auto& shot : shots) {
			Keep(shot);  // what the hook pushed meanwhile stays too
		}
	}

	std::uint32_t BeforeSave()
	{
		std::uint32_t ended = 0;
		for (const auto& shot : TakeLive()) {
			if (const auto ref = shot.handle.get(); ref && !ref->IsDeleted()) {
				End(ref.get());
				++ended;
			}
			Gone(shot);
		}
		if (ended) {
			endedForSave += ended;
			REX::INFO("InertShots: {} inert shot{} in flight ended before the save: none goes into it", ended, ended == 1 ? "" : "s");
		}
		return ended;
	}

	std::uint32_t BeforeLoad()
	{
		ForgetExpected();  // no stand-in of before the load fires after it
		flyingTrails.Clear();  // the load frees every projectile, the engine's own listed ones too
		standInGuns.Clear();
		std::uint32_t handed = 0;
		for (const auto& shot : TakeLive()) {
			if (const auto ref = shot.handle.get(); ref && !ref->IsDeleted()) {
				SaveGuard::HandOver(ref.get(), "an inert shot in flight");
				++handed;
			}
		}
		if (handed) {
			handedToLoad += handed;
			REX::INFO("InertShots: {} inert shot{} in flight handed to the load, which frees {}", handed, handed == 1 ? "" : "s", handed == 1 ? "it" : "them");
		}
		return handed;
	}

	void ExpectSpawned(RE::BGSProjectile* a_spawn)
	{
		if (!a_spawn) {
			return;
		}
		std::scoped_lock l{ spawnLock };
		expectedSpawn = a_spawn;
		expectedAt = Clock::now();
		if (expectLogged++ < 10) {
			REX::INFO("InertShots: a relayed explosion that spawns projectile {:08X} was placed: an unowned launch of it in the next {} ms flies inert", a_spawn->GetFormID(),
				InertShot::SPAWN_WINDOW.count());
		}
	}

	std::string Describe()
	{
		std::size_t made = 0;
		std::size_t forSent = 0;
		{
			std::scoped_lock l{ copyLock };
			made = copies.size();
			forSent = sentCopies;
		}
		std::size_t flying = 0;
		{
			std::scoped_lock l{ liveLock };
			flying = live.size();
		}
		return std::format("inert={}/{} trails={} trailTracers={} inertRefused={} inertCopies={} inertOffMain={} inertLive={} inertEnded={}/{} inertHanded={} inertDropped={} inertRefusedFull={} inertSpawned={} standInsAimed={} trailsDirect={} trailsDirectNone={} trailsDirectRefused={} shotAims={} sentRecords={} sentRecordsLeft={} sentCopies={}/{} sentCopiesFull={} trailPassThrough={} neutralLaunched={} neutralListed={} neutralListFull={} neutralPassThrough={} gunsPassThrough={} causedWatched={}", swapped.load(), launches.load(), trails.load(), trailsTraced.load(), refused.load(), made, offMain.load(),
			flying, endedStale, endedForSave, handedToLoad, dropped, refusedFull.load(), spawnedSwapped.load(), standInsAimed.load(), trailsDirect.load(), trailsDirectNone.load(), directRefused.load(), shotAims.load(), sentRecords.load(), sentRecordsLeft.load(),
			forSent, InertShot::MAX_SENT_COPIES, sentCopiesFull.load(), impactsInstalled ? std::to_string(passedThrough.load(std::memory_order_relaxed)) : std::string("unhooked"),
			neutralLaunched.load(std::memory_order_relaxed), flyingListed.load(std::memory_order_relaxed), flyingEvicted.load(std::memory_order_relaxed),
			impactsInstalled ? std::to_string(flyingPassedThrough.load(std::memory_order_relaxed)) : std::string("unhooked"), impactsInstalled ? std::to_string(gunsPassedThrough.load(std::memory_order_relaxed)) : std::string("unhooked"),
			causedWatched.load(std::memory_order_relaxed));
	}
}
