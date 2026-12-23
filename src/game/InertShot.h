#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include "game/AttackKind.h"

// A friend's or a mirrored NPC's shot that would go off (a missile, a mini nuke, a grenade launcher's shell, a
// cannonball, an Explosive round, a beam with a blast) flies in our game for everyone to see, and goes off nowhere: it
// is launched from a copy of its projectile record with no explosion, no force and nothing to pin or pick up, so the
// engine never has a blast to set off. The blast comes once, as the shooter's game's report (docs/DESIGN.md, "Who sets
// off an explosion"). The decisions, free of the game, are here (unit tested); InertShots.cpp puts them to the engine.
//
// Where: the engine makes every projectile in Projectile::Launch (Address Library ID 2236958, +E421E0 in 1.11.240),
// which takes a ProjectileLaunchData (the projectile record, the shooter, the gun, the ammunition, the aim) and builds
// the projectile class the record's motion type says, each class's constructor reading the record (its explosion, its
// speed, its model). The whole function is ours to see first: a jump at its entry to InertShots' hook, which swaps the
// record for the inert copy when the shooter is a stand-in or a copy and the record goes off, then goes on to the
// engine's own code through a few bytes of ours (Continuation) that do what the jump overwrote. Nothing of the
// projectile exists before the swap, so no frame is left for it to land in (a point-blank missile, a beam) before it
// was made harmless: that was the double blast of defusing it a frame after launch.
namespace InertShot
{
	// Projectile::Launch, and the bytes it begins with: mov [rsp+8],rcx (its first argument spilled), one instruction of
	// the jump's five bytes, moved whole into the continuation. The hook goes in only where the game has these bytes.
	inline constexpr std::uint32_t LAUNCH_ID = 2236958;
	inline constexpr std::array<std::uint8_t, 5> ENTRY_BYTES{ 0x48, 0x89, 0x4C, 0x24, 0x08 };
	inline constexpr std::size_t JUMP_SIZE = 5;

	// What of the projectile record (BGSProjectile::BGSProjectileFlags) the copy loses: its blast (and the alternate
	// trigger of one), pinning limbs (a harpoon's, a railway spike's), being picked up again, and a mine's switch.
	inline constexpr std::uint32_t FLAG_EXPLOSION = 0x2;
	inline constexpr std::uint32_t FLAG_EXPLOSION_ALT_TRIGGER = 0x4;
	inline constexpr std::uint32_t FLAG_CAN_TURN_OFF = 0x20;
	inline constexpr std::uint32_t FLAG_CAN_PICKUP = 0x40;
	inline constexpr std::uint32_t FLAG_PINS_LIMBS = 0x100;
	inline constexpr std::uint32_t FLAGS_TAKEN = FLAG_EXPLOSION | FLAG_EXPLOSION_ALT_TRIGGER | FLAG_CAN_TURN_OFF | FLAG_CAN_PICKUP | FLAG_PINS_LIMBS;

	// The made projectile's own flag (Projectile::flags) for a tracer: Projectile::Launch sets it when the launch data
	// asks for one (ProjectileLaunchData::tracer, which no engine caller seen sets) or, otherwise, when the shooter's
	// tracer count comes round to the record's tracerFrequency (an actor with a high process: its count, kept per actor;
	// any other shooter: one chance in tracerFrequency). Read from 1.11.240's Launch (+E421E0, the 0x10 bit set at +E42632/
	// +E42673/+E426F1). Frequency 0: never a tracer (a 10mm round shows no trail in anyone's game).
	inline constexpr std::uint64_t PROJECTILE_TRACER = 0x10;

	constexpr std::uint32_t InertFlags(std::uint32_t a_flags)
	{
		return a_flags & ~FLAGS_TAKEN;
	}

	// Whether a projectile record's shot goes off: it names an explosion, or has the explosion flag (the same test
	// WeaponFire::ShotGoesOff makes of the gun's record, the shooter's game watching for the blast by it).
	constexpr bool GoesOff(std::uint32_t a_flags, bool a_namesExplosion)
	{
		return a_namesExplosion || (a_flags & FLAG_EXPLOSION) != 0;
	}

	// Whether a record is a plain trail: a bullet or a beam (a motion type of none, missile or beam), not hitscan (its hit
	// may be settled inside the launch, before the made projectile's damage is zeroed). Shared with
	// AttackKind::ShotReplay, which launches a stand-in's such shot inert.
	constexpr bool IsPlainTrail(std::uint32_t a_flags)
	{
		return AttackKind::IsPlainTrail(a_flags);
	}

	// Whether a launch is swapped: a stand-in's or a copy's (a_puppet), of a record that goes off; or a stand-in's
	// (a_standIn) plain bullet or beam (IsPlainTrail), so friends see a tracer or a laser fly (it is given its owner's
	// aim, Aims, and its damage is zeroed once made). Anything else is the engine's as before: our player's and our
	// NPCs' shots, a copy's plain shot (real, zero damage multiplier, its owner's game reports what it hits), a flamer's
	// stream or a railway spike from a stand-in (its bleed or burn is refused at the target, StandInEffects), a trap's.
	constexpr bool Swaps(bool a_puppet, bool a_standIn, std::uint32_t a_flags, bool a_namesExplosion)
	{
		return a_puppet && (GoesOff(a_flags, a_namesExplosion) || (a_standIn && IsPlainTrail(a_flags)));
	}

	// A rel32 from the end of an instruction at a_next to a_to, when it reaches (2 GB either way).
	constexpr std::optional<std::int32_t> Rel32(std::uintptr_t a_next, std::uintptr_t a_to)
	{
		const auto delta = static_cast<std::int64_t>(a_to) - static_cast<std::int64_t>(a_next);
		if (delta < INT32_MIN || delta > INT32_MAX) {
			return std::nullopt;
		}
		return static_cast<std::int32_t>(delta);
	}

	// Whether a_bytes, read at the function's entry, are Projectile::Launch's as 1.11.240 has it. Anything else (another
	// version, another plugin's hook) is left as it is, and the shots stay held.
	constexpr bool EntryMatches(std::span<const std::uint8_t, ENTRY_BYTES.size()> a_bytes)
	{
		for (std::size_t i = 0; i < ENTRY_BYTES.size(); ++i) {
			if (a_bytes[i] != ENTRY_BYTES[i]) {
				return false;
			}
		}
		return true;
	}

	// The continuation at a_stub: the entry's own instruction, then a jump to the engine's code after the five bytes
	// the hook's jump took (a_function + JUMP_SIZE). None when the jump doesn't reach.
	inline constexpr std::size_t CONTINUATION_SIZE = ENTRY_BYTES.size() + 5;

	constexpr std::optional<std::array<std::uint8_t, CONTINUATION_SIZE>> Continuation(std::uintptr_t a_stub, std::uintptr_t a_function)
	{
		const auto rel = Rel32(a_stub + CONTINUATION_SIZE, a_function + JUMP_SIZE);
		if (!rel) {
			return std::nullopt;
		}
		std::array<std::uint8_t, CONTINUATION_SIZE> bytes{};
		for (std::size_t i = 0; i < ENTRY_BYTES.size(); ++i) {
			bytes[i] = ENTRY_BYTES[i];
		}
		const auto raw = static_cast<std::uint32_t>(*rel);
		bytes[ENTRY_BYTES.size()] = 0xE9;
		bytes[ENTRY_BYTES.size() + 1] = static_cast<std::uint8_t>(raw);
		bytes[ENTRY_BYTES.size() + 2] = static_cast<std::uint8_t>(raw >> 8);
		bytes[ENTRY_BYTES.size() + 3] = static_cast<std::uint8_t>(raw >> 16);
		bytes[ENTRY_BYTES.size() + 4] = static_cast<std::uint8_t>(raw >> 24);
		return bytes;
	}

	// What the trampoline is asked for: the continuation, and the 14-byte branch the jump at the entry goes through.
	inline constexpr std::size_t BRANCH_STUB = 14;
	inline constexpr std::size_t TRAMPOLINE_NEEDED = CONTINUATION_SIZE + BRANCH_STUB;

	// --- what becomes of an inert shot once it exists ---
	//
	// Its base is a form that exists at runtime only, and the game saves projectile references (one in flight, or a
	// lobbed shell at rest: with its explosion, proximity and timer gone it never ends on its own). A reference whose
	// base is gone is what crashed loads before. So every inert shot is kept a handle to, and ended (disabled, deleted,
	// its record dropped: SaveGuard::ExcludeOurs) before every save and every load, when it is stale (older than any
	// shot's flight), and when the cell it is in is no longer attached (a cell unloading writes out its references).
	// The engine deletes one that hits something itself, as it does every projectile.
	inline constexpr std::chrono::milliseconds MAX_LIFE{ 12000 };  // a missile flies 3 s; a cannonball rolls a while
	inline constexpr std::chrono::milliseconds SETTLE{ 1000 };     // a cell is asked about only once the shot has settled in one

	constexpr bool Stale(std::chrono::milliseconds a_age, bool a_cellAttached)
	{
		return a_age > MAX_LIFE || (a_age > SETTLE && !a_cellAttached);
	}

	// Where an inert shot goes, and every launch of a stand-in's (Aims). The engine aims an NPC's launch at whoever it
	// looks at (on the rig a stand-in's missile went straight at our player, whichever way its friend had aimed; its plain
	// bullets hit our player the same way), so such a launch is given its angles outright, from the puppet's own heading
	// and its owner's pitch (Puppets::AimOf):
	// the launch data's zAngle is the heading as the game keeps it (radians, 0 along +y, a quarter turn along +x), and its
	// xAngle the game's angle x, which is positive looking down (AimPoint.h), so the pitch, degrees up, is turned over.
	struct Angles
	{
		float z;
		float x;

		friend constexpr bool operator==(const Angles&, const Angles&) = default;
	};

	constexpr Angles LaunchAngles(float a_heading, float a_pitchUpDegrees)
	{
		constexpr float TO_RADIANS = 3.14159265358979f / 180.0f;
		return { .z = a_heading, .x = -a_pitchUpDegrees * TO_RADIANS };
	}

	// Which launches are given their owner's aim (LaunchAngles). Every one of a stand-in's (a_standIn), not only a
	// swapped one: a flamer's or a cryolator's stream, a harpoon, a railway spike or a syringe is the engine's own launch
	// (AttackKind::ShotReplay), and the engine sent each at whoever the stand-in looked at, our player, so a friend firing
	// anywhere near us looked to be firing at us (a Nexus report); a plain bullet of a stand-in's that the hold missed
	// would go the same way. A copy's swapped launch (a_swapped) is aimed by its owner's copy's pitch. A copy's own plain
	// shot is the engine's, as before: its fight is its owner's game's, which reports what it hits.
	constexpr bool Aims(bool a_standIn, bool a_swapped)
	{
		return a_standIn || a_swapped;
	}

	// ---- A shot a script fires for our player from no actor -------------------------------------------------------
	//
	// The Minutemen's artillery (GitHub #1065): MinArtilleryScript and ArtilleryReferenceScript place an activator at the
	// strike's spot (WorkshopArtilleryStrikeProjectileShooterClose or Far), whose ArtilleryFakeProjectileScript sets its
	// actor cause to Game.GetPlayer() and has WorkshopArtilleryWeapon fire from it. Projectile::Launch (+E421E0, ID
	// 2236958) gives the shell the shooter's actor cause (the shooter's GetActorCause, TESObjectREFR slot 102: +562C60,
	// ID 2202634, the ExtraActorCause's), and the shell's explosion names that actor, our player, as its owner
	// (Explosion::GetActorOwner, +E27290, ID 2236659): WeaponFire decides it ours and reports it. But that game only looks
	// for explosions while a watch is armed (a throw, a gun of ours that fired, a hit on a destructible), and the strike
	// comes long after the smoke (0.08 game hours, then each gun turns and fires), when no watch is on: a strike reached
	// the friends' games only when a shell happened to hit a car first. A joiner's smoke, set off in the host's game too,
	// has the host's game fire the strike (the issue's host log: the shells launched there, none reported), and the
	// joiner's game fires none of its own, so the joiner never saw it. Such a launch now arms the shot watch, as a gun
	// of ours firing a shell does.

	// What an ActorCause holds (no RTTI: a plain counted structure). Read from its constructor (+6F7DB0, ID 2209667: the
	// actor's handle, its position then, a serial number from a global counter) and its release (+6F7F80, ID 2209669:
	// the count). Projectile::Launch makes one of an actor shooter with none (0x18 bytes). tools/engine-audit/types/
	// F4MPTypes.h mirrors it (ActorCause_F4MP).
	struct ActorCauseLayout
	{
		std::uint32_t actor;     // 00 the actor's handle (ObjectRefHandle's value; the null handle for none)
		float         at[3];     // 04 where the actor stood when the cause was made (its data.location)
		std::uint32_t serial;    // 10 from a global counter
		std::uint32_t refCount;  // 14
	};
	static_assert(offsetof(ActorCauseLayout, actor) == 0x00);
	static_assert(offsetof(ActorCauseLayout, at) == 0x04);
	static_assert(offsetof(ActorCauseLayout, serial) == 0x10);
	static_assert(offsetof(ActorCauseLayout, refCount) == 0x14);
	static_assert(sizeof(ActorCauseLayout) == 0x18);

	// Whether a launch the engine keeps as its own arms our shot watch: one that goes off (a_goesOff: GoesOff of its
	// record), by a shooter that is no actor (an actor's shots are watched by its gun already), whose actor cause names
	// our player (a_causeActor, the cause's handle; a_ourPlayer, our player's; 0 is no handle). Rules from the game's own
	// data (who the shot is for), not a list of the artillery's records: any script's shot for our player is watched.
	constexpr bool WatchesCausedLaunch(bool a_shooterIsActor, bool a_goesOff, std::uint32_t a_causeActor, std::uint32_t a_ourPlayer)
	{
		return !a_shooterIsActor && a_goesOff && a_causeActor != 0 && a_causeActor == a_ourPlayer;
	}

	// How far apart two launch directions are, in degrees (0 to 180), for the log: how far the engine's own aim of a
	// stand-in's launch was from its owner's. The direction of angles z and x is (sin z cos x, cos z cos x, -sin x), x
	// positive looking down. Nonsense in either counts as as far apart as can be.
	inline float DegreesBetween(const Angles& a_from, const Angles& a_to)
	{
		if (!std::isfinite(a_from.z) || !std::isfinite(a_from.x) || !std::isfinite(a_to.z) || !std::isfinite(a_to.x)) {
			return 180.0f;
		}
		const float dot = std::cos(a_from.x) * std::cos(a_to.x) * std::cos(a_from.z - a_to.z) + std::sin(a_from.x) * std::sin(a_to.x);
		return std::acos(std::clamp(dot, -1.0f, 1.0f)) * (180.0f / 3.14159265358979f);
	}

	// A relayed explosion placed from its record spawns that record's projectiles (a MIRV pack's children, a Sentry Bot's
	// shoulder cluster), with no shooter: real, so they went off in the receiver's game alongside the shooter's reported
	// child blasts. For a moment after one is placed, an unowned launch of its spawn record is swapped too.
	inline constexpr std::chrono::milliseconds SPAWN_WINDOW{ 2000 };

	constexpr bool SwapsSpawned(bool a_owned, bool a_expected, std::chrono::milliseconds a_sincePlaced)
	{
		return !a_owned && a_expected && a_sincePlaced >= std::chrono::milliseconds::zero() && a_sincePlaced <= SPAWN_WINDOW;
	}

	// --- the launch made directly (a replay the graph refuses flies no bullet of its own) ---
	//
	// A stand-in's trail is the engine's own launch: the replayed "attackStart" plays the firing animation, whose
	// "WeaponFire" fires the gun, and the hook makes that launch inert. A replay the graph refuses (a new attack while
	// the last one still plays: every round after the first of a burst, most of an automatic's) fires nothing, so
	// nothing flies. For those the launch can be made by us instead, through the same hook (so it is swapped, zeroed
	// and tracked like any other): InertShots::Launch. Off (kGraph) until the launch data it fills has been compared
	// with the engine's own on the rig (dev `launchlog`); dev `trails mode graph|refused|always`.
	enum class Mode : std::uint8_t
	{
		kGraph,    // never: only the graph's own launch flies (the default)
		kRefused,  // for a replay the graph refused, which launches nothing
		kAlways,   // for every replayed shot: the graph's own fire is held, so only ours flies (a test aid)
	};

	// Whether a replayed shot's trail is launched by us. Only a stand-in's (a copy's plain shot is the engine's, real),
	// and only where the hook is in (a_inert): without it the launch would be the engine's record, with its damage.
	constexpr bool LaunchDirect(bool a_animated, bool a_standIn, bool a_inert, Mode a_mode)
	{
		if (!a_standIn || !a_inert) {
			return false;
		}
		switch (a_mode) {
		case Mode::kRefused:
			return !a_animated;
		case Mode::kAlways:
			return true;
		default:
			return false;
		}
	}

	// Why a direct launch of a stand-in's gun is refused, whoever asks (InertShots::Launch), or null when it may fly: only
	// what a replay flies inert as a trail (AttackKind::ShotReplay's kInert for a stand-in's plain shot). The trails on, a
	// plain bullet or beam that goes off nowhere, and no enchantment that lands on a hit unless trails pass through bodies
	// (a_passes, AttackKind::ShotReplay).
	constexpr const char* DirectRefusal(bool a_trailsOn, std::uint32_t a_flags, bool a_namesExplosion, bool a_enchantedOnHit, bool a_passes)
	{
		if (!a_trailsOn) {
			return "the trails are off";
		}
		if (!IsPlainTrail(a_flags) || GoesOff(a_flags, a_namesExplosion)) {
			return "no plain bullet or beam";
		}
		if (a_enchantedOnHit && !a_passes) {
			return "its gun's enchantment lands on a hit";
		}
		return nullptr;
	}

	// The inert copies (InertShots::CopyOf), one per projectile record, never freed. The stand-ins' own guns' records may
	// fill MAX_COPIES, the plain ones all but COPIES_FOR_BLASTS (kept for records that go off, so many guns' trails never
	// leave a missile held). Records a friend's shot names (Protocol::Shot::projectile, made from in place of the
	// stand-in's own: ShotAim::UsesSentRecord) have room of their own, MAX_SENT_COPIES, and never take from the others:
	// one friend whose shots name ever new records (a modded or a hostile game) cannot leave anyone's missiles or trails
	// with no copy. A record copied for either is shared by both and counted where it was made.
	inline constexpr std::size_t MAX_COPIES = 128;
	inline constexpr std::size_t COPIES_FOR_BLASTS = 32;
	inline constexpr std::size_t MAX_SENT_COPIES = 64;

	// Whether one more copy may be made: for a sent record (a_sent) while its own room has some, else for a stand-in's
	// own record that goes off (a_goesOff) or not, counting the copies made for those (a_ownCopies) and for sent records
	// (a_sentCopies) apart.
	constexpr bool CopyRoom(bool a_sent, bool a_goesOff, std::size_t a_ownCopies, std::size_t a_sentCopies)
	{
		if (a_sent) {
			return a_sentCopies < MAX_SENT_COPIES;
		}
		return a_ownCopies < (a_goesOff ? MAX_COPIES : MAX_COPIES - COPIES_FOR_BLASTS);
	}

	// What an engine caller's launch gets back. The engine's weapon fire (TESObjectWEAP::Fire, +4799B0 in 1.11.240) reads the
	// first projectile it asked for with no check that one was made (+47A297: mov ecx,[rax+0x260], rax 0), so a launch we refuse
	// by handing back an empty handle crashed both games of a player whose guns were many (a mod's of dozens of rounds took the
	// copies' room: GitHub 554). Only a launch of our own (InertShots::Launch), which looks at what it got, may come back empty;
	// an engine caller's refused launch flies the engine's record with its blast and its damage taken off.
	constexpr bool MayComeBackEmpty(bool a_ours)
	{
		return a_ours;
	}

	// The casting source a direct launch's data carries (ProjectileLaunchData::castingSource): what the engine's own launch
	// of a stand-in's gun trail carries, read on the rig (launchlog's trail=engine lines: 10mm pistol, submachine gun,
	// combat shotgun, laser). CommonLibF4 declares MagicSystem::CastingSource with no values to name it by.
	inline constexpr std::int32_t ENGINE_GUN_CASTING_SOURCE = 4;

	// Where a direct launch starts: the gun's muzzle node, when it has one and it is where a held gun can be (a node
	// of a model not yet placed reads the world's origin, or nonsense); otherwise chest height above the actor's feet.
	struct Point
	{
		float x;
		float y;
		float z;

		friend constexpr bool operator==(const Point&, const Point&) = default;
	};
	inline constexpr float MUZZLE_REACH = 200.0f;  // a muzzle is within this of its actor's feet (a long rifle held up: 150)
	inline constexpr float CHEST_HEIGHT = 100.0f;

	inline Point MuzzleOrigin(const Point& a_actor, const std::optional<Point>& a_muzzle)
	{
		const Point fallback{ .x = a_actor.x, .y = a_actor.y, .z = a_actor.z + CHEST_HEIGHT };
		if (!a_muzzle || !std::isfinite(a_muzzle->x) || !std::isfinite(a_muzzle->y) || !std::isfinite(a_muzzle->z)) {
			return fallback;
		}
		const float dx = a_muzzle->x - a_actor.x;
		const float dy = a_muzzle->y - a_actor.y;
		const float dz = a_muzzle->z - a_actor.z;
		return dx * dx + dy * dy + dz * dz <= MUZZLE_REACH * MUZZLE_REACH ? *a_muzzle : fallback;
	}

	// A shotgun's pellets: the gun says how many one shot is (its ranged data's numProjectiles), and each is its own
	// launch. The first goes where the friend aimed; the rest are spread round it, evenly over a disc (a sunflower's
	// seeds: pellet i at the golden angle times i, its distance from the aim growing with the root of i), so the same
	// shot looks the same every time and no random number is needed. The spread is the record's cone when it has one
	// (capped), else a shotgun's few degrees. At most MAX_PELLETS a shot.
	inline constexpr int   MAX_PELLETS = 16;
	inline constexpr float DEFAULT_SPREAD = 3.0f;  // degrees, the disc's radius
	inline constexpr float MAX_SPREAD = 15.0f;

	constexpr int Pellets(int a_count)
	{
		return std::clamp(a_count, 1, MAX_PELLETS);
	}

	inline float SpreadOf(float a_coneDegrees)
	{
		return std::isfinite(a_coneDegrees) && a_coneDegrees > 0.0f ? std::min(a_coneDegrees, MAX_SPREAD) : DEFAULT_SPREAD;
	}

	inline Angles PelletAngles(const Angles& a_aim, int a_index, int a_count, float a_spreadDegrees)
	{
		const int count = Pellets(a_count);
		if (a_index <= 0 || a_index >= count || !std::isfinite(a_spreadDegrees) || a_spreadDegrees <= 0.0f) {
			return a_aim;
		}
		constexpr float TO_RADIANS = 3.14159265358979f / 180.0f;
		constexpr float GOLDEN_ANGLE = 2.39996323f;
		const float     radius = a_spreadDegrees * TO_RADIANS * std::sqrt(static_cast<float>(a_index) / static_cast<float>(count - 1));
		const float     around = GOLDEN_ANGLE * static_cast<float>(a_index);
		// A turn of the heading moves the shot less the steeper it is aimed (by the pitch's cosine), so the side-to-side
		// part is made up for, and the disc stays round aimed up or down (not past ten times, aimed straight up).
		const float sideways = std::max(std::cos(a_aim.x), 0.1f);
		return { .z = a_aim.z + radius * std::cos(around) / sideways, .x = a_aim.x + radius * std::sin(around) };
	}
}
