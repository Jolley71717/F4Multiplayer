#include "game/FriendBot.h"

#include "Config.h"
#include "game/Downed.h"
#include "game/EngineRefs.h"
#include "game/Equipment.h"
#include "game/FriendBotPlan.h"
#include "game/GameStop.h"
#include "game/Hotkeys.h"
#include "game/Hud.h"
#include "game/OpenMenus.h"
#include "game/PackageRelease.h"
#include "game/PadPlan.h"
#include "game/Party.h"
#include "game/PlayAlongPlan.h"
#include "game/RemotePlayers.h"
#include "game/SaveGuard.h"
#include "game/TextureFlush.h"
#include "game/VirtualPad.h"

#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <intrin.h>
#include <thread>
#include <utility>

namespace FriendBot
{
	namespace
	{
		using Clock = FriendBotPlan::Clock;
		using Plan = FriendBotPlan::Bot;

		// ---- the engine's packages, as it makes them for the player itself ----
		//
		// Read from Fallout4.exe 1.11.240 (the Address Library ids; offsets from the image base):
		//  - Game.SetPlayerAIDriven is a native (+112A010) that jumps to PlayerCharacter::SetAIControlledPackage
		//    (+D6F180, CommonLibF4's). On, it switches the player's MovementControllerNPC (Actor+318) to the AI (+DC8540) and
		//    sets aiControlledPackage; off, it switches it back (+DC85E0).
		//  - +D55460 (2232897) walks the player through a door (PlayerCharacter::walkThroughDoor, +D30): the same switch,
		//    then a Travel package made on the spot (CreatePackageByType(6), packFlags |= 6), a location near the door
		//    (a PackageLocation made on the stack, its type 0 "near a reference" and the door, copied in by
		//    TESPackage::SetLocation), a target (a PackageTarget made on the stack, copied in by TESPackage::SetTarget), and
		//    Actor::PutCreatedPackage(package, false, true, false).
		//  - +CF0EB0 (2231555, AIProcess) makes a Follow package the same way: CreatePackageByType(1), the procedure set
		//    (+758B20), and the target's type 0 "a specific reference" with the actor to follow (its handle).
		//  - Actor::InitiateDoNothingPackage (+C69BF0) is the same call shape for DoNothing.
		// The bot makes its packages exactly so: Follow (or Travel) with the host's stand-in as the target and the place
		// near it as the location; Travel near a door for a load door.
		constexpr REL::ID CREATE_PACKAGE{ 2211661 };    // TESPackage* CreatePackageByType(PACKAGE_PROCEDURE_TYPE) +757DB0
		constexpr REL::ID SET_PROCEDURE{ 2211680 };     // TESPackage::SetProcedureType(type) +758B20
		constexpr REL::ID SET_LOCATION{ 2211681 };      // TESPackage::SetLocation(const PackageLocation&) +759030
		constexpr REL::ID SET_TARGET{ 2211683 };        // TESPackage::SetTarget(const PackageTarget&) +759410
		constexpr REL::ID LOCATION_CTOR{ 2211912 };     // PackageLocation::PackageLocation() +764980
		constexpr REL::ID LOCATION_DTOR{ 2211914 };     // PackageLocation::~PackageLocation() +764A80
		constexpr REL::ID LOCATION_SET_TYPE{ 2211916 }; // PackageLocation::SetType(type) +764AB0
		constexpr REL::ID LOCATION_SET_REF{ 2211923 };  // PackageLocation::SetNearReference(ref) +764CC0
		constexpr REL::ID TARGET_CTOR{ 2211947 };       // PackageTarget::PackageTarget() +767410
		constexpr REL::ID TARGET_DTOR{ 2716753 };       // PackageTarget::~PackageTarget() +767590
		constexpr REL::ID TARGET_SET_TYPE{ 2211959 };   // PackageTarget::SetType(type) +7677D0
		constexpr REL::ID TARGET_SET_REF{ 2211960 };    // PackageTarget::SetSpecificRef(ref) +767850
		// The clear Puppets uses for a made package (AIProcess::ClearCurrentDataforProcess, ClearCurrentPackage).
		constexpr REL::ID CLEAR_PACKAGE_DATA{ 2232435 };
		constexpr REL::ID CLEAR_CURRENT_PACKAGE{ 2231582 };

		constexpr std::int32_t PROCEDURE_FOLLOW = 1;  // RE::PTYPE::kFollow
		constexpr std::int32_t PROCEDURE_TRAVEL = 6;  // RE::PTYPE::kTravel
		constexpr std::uint32_t MADE_FLAGS = 6;        // packFlags the engine's own player and follow packages get
		constexpr std::int32_t LOCATION_NEAR_REF = 0;
		constexpr std::int32_t TARGET_SPECIFIC_REF = 0;

		// The stack objects the engine copies from: a PackageLocation is 0x20 bytes (a vtable, its type at +8, its
		// reference's handle at +18), a PackageTarget 0x18 (its type at +0, the handle at +8). Room to spare.
		struct alignas(16) Scratch
		{
			std::array<std::byte, 0x40> bytes{};
		};

		// Play-along's follow distance and speed (PlayAlongPlan.h), on the package itself, so the engine keeps them:
		//  - PackageLocation::SetRadius (+764B50, id 2211917) writes the location's radius (+0xC), for every location type but
		//    those that have none; the Travel procedure's update (BGSProcedureTravelExecState, +7478E0, id 2211366) is done once
		//    the actor is at the location (TESPackage::IsActorAtLocation, vtable 0x4A), so the player stops that far from the
		//    leader. A radius of 0 leaves the location as the engine makes it.
		//  - PACKAGE_DATA::maxSpeed (TESPackage+0x26, the engine's setter +759990, id 2211699): the preferred speed (walk 0,
		//    jog 1, run 2; a new package's is 2, TESPackage::InitializeData +7599A0), copied into the running package's data
		//    (+CEA9B0, id 2231448) for the movement. -1 leaves it as made.
		constexpr REL::ID LOCATION_SET_RADIUS{ 2211917 };  // PackageLocation::SetRadius(radius) +764B50

		// ---- the speed: applied to the player by the bot, as Travel applies it to anyone else ----
		//
		// The package's maxSpeed never reaches the player by itself (1.11.240):
		//  - The Travel procedure's update (+7478E0, id 2211366) sets its actor's speed just before each path request through
		//    +7494F0 (id 2211370), which returns at once for the player singleton. For anyone else it turns the running
		//    package's preferred speed (ActorPackage+0x2B, when its modifiedPackageFlag has 0x2000) into moveMode bits
		//    (+CEB110, id 2231460: walk 0 -> 0x40, jog 1 -> 0x1000, run 2 -> 0x80, fast walk 3 -> 0x2000; the rest of the
		//    bits kept) and calls +D017A0 (id 2231849) with them. The package update +D18B90 (id 2232104) skips the player
		//    the same way.
		//  - +D017A0 (AIProcess*, Actor*, moveMode, usePackageSpeed) writes the moveMode (+CEB280, id 2231463) and puts the
		//    speed level it gives (+C71180, id 2229870: 0x80 -> 2.0, 0x1000 -> 1.5, 0x2000 -> 1.25, else 1.0, between the
		//    movement type's walk and run) into the actor's current path request's MovementParameters (+0x1C), which is
		//    what the path follower goes by. The 1.5 and 1.25 levels also hang on a movement-type flag (+1D8 bit 17) not
		//    traced here: the run (2.0) is the one this was written for; jog's pace is unproven until a rig pace check.
		//  - Without it the player's path request takes its speed level only when it is made (+C9C030 -> +DC3500, id
		//    2234327, from +C71180), from the moveMode PlayerControls writes every frame (+DDC640, id 2234818: 0xA0 or 0x60
		//    plus the direction while moving, the gait bit run when PlayerControlsData::running or a gamepad, and no gait
		//    bit at all while standing). Read so, a request made as the bot sets off, standing, holds level 1.0, a walk, while
		//    the actor's DoUpdatePathingRequest (+CB22D0, id 2230524) moves its goal along with the leader without a new
		//    level. Live: the bots went at 95 to 101 u/s whatever the package said, with the run toggle on (0xA6) or off
		//    (0x66): a later moveMode does not reach the path follower.
		//  - PlayerControls keeps running while the player is AI-driven this way: its handlers stop for 0xDFE bit 0 or
		//    0xDFD bit 7 (+DDBE50, id 2234814, by +D70440 and +D703A0), and SetAIControlledPackage (+D6F180) sets 0xDFE
		//    bit 1. So the run toggle still flips PlayerControlsData::running (+DE09B0, id 2234891), to no effect on the pace.
		// So the bot makes the call Travel makes for an NPC, each frame it drives a follow: the moveMode +CEB110 gives for
		// the chosen speed, to +D017A0. Nothing of the person's own is changed: the moveMode is PlayerControls' again next
		// frame, and the MovementParameters belong to the path request, which goes with the package.
		constexpr REL::ID SPEED_TO_MOVE_MODE{ 2231460 };  // ActorState: moveMode bits for a package speed +CEB110
		constexpr REL::ID SET_MOVEMENT_SPEED{ 2231849 };  // AIProcess: moveMode and the path request's speed +D017A0

		void ApplySpeed(RE::PlayerCharacter* a_player, PlayAlongPlan::Speed a_speed)
		{
			const auto process = a_player ? a_player->currentProcess : nullptr;
			if (!process || !process->high) {
				return;  // (+D017A0 returns at once without the high process data too, AIProcess+0x10)
			}
			static REL::Relocation<std::uint16_t (*)(RE::ActorState*, std::int8_t)>               moveMode{ SPEED_TO_MOVE_MODE };
			static REL::Relocation<void (*)(RE::AIProcess*, RE::Actor*, std::int32_t, bool)> setSpeed{ SET_MOVEMENT_SPEED };
			const auto bits = moveMode(static_cast<RE::ActorState*>(a_player), static_cast<std::int8_t>(a_speed));
			setSpeed(process, a_player, bits, false);
		}

		// After the mod's travel lands the bot where the leader stood (Party: their position, +10 up), which is often off the
		// navmesh: on a wreck, a rock, a rail, or inside the leader's own stand-in. A path request from there finds no start
		// on the navmesh, the package gets no path, and the bot stands still: the live rig's "stuck" 2 s after a landing,
		// four times in a row. So the bot is moved to the nearest navmesh point, as the engine's own
		// ObjectReference.MoveToNearestNavmeshLocation does it (its functor +11501D0, ID 2253333):
		//  - +794610 (ID 2212578, the navmesh info map at data ID 4796010, the BSPathingLocation, the reference): the
		//    reference's position as a BSPathingLocation (+1DF0210 fills it: point, the navmesh info held at +0x20, no
		//    triangle yet);
		//  - +1DF33B0 (ID 2300685): a FindTriangleForLocationTraversableFilter, traversable triangles only (flags 1), 0 above,
		//    64 below (the float at data ID 4585357 the native passes: movss xmm3 at its call, read from the exe as 64.0);
		//  - +1DF1210 (ID 2300658, location, filter): finds the triangle and moves the location's point onto it; false: no
		//    navmesh here, and the native says "No Navmesh found, object not moved";
		//  - +1DF0410 (ID 2300638): the location's destructor (lets go of the navmesh info it holds).
		// The native then moves the reference to the point (+1181020, ID 2254251); here SetPosition, as Party's travel does.
		constexpr REL::ID NAVMESH_INFO_MAP{ 4796010 };
		constexpr REL::ID PATHING_LOCATION_OF{ 2212578 };
		constexpr REL::ID TRAVERSABLE_FILTER{ 2300685 };
		constexpr REL::ID FIND_TRIANGLE{ 2300658 };
		constexpr REL::ID PATHING_LOCATION_DTOR{ 2300638 };
		constexpr float   NAVMESH_FILTER_BELOW = 64.0f;
		constexpr float   SNAP_FLAT = 24.0f;  // farther than this off the navmesh (flat), or SNAP_UP above it: moved
		constexpr float   SNAP_UP = 48.0f;
		constexpr float   SNAP_MAX = 256.0f;  // a landing's nearest point farther (flat) than this: not moved there (Landed)

		// FindTriangleForLocationTraversableFilter (RTTI name; vtable +289B590), as +1DF33B0 (ID 2300685) builds it and its
		// test +1DF33E0 (ID 2300686) reads it. Mirrored in tools/engine-audit/types/F4MPTypes.h.
		struct TraversableFilter
		{
			void*        vftable;      // 00
			float        maxAbove;     // 08 movss [rcx+8], xmm2 (FLT_MAX with flags bit 8)
			float        maxBelow;     // 0C movss [rcx+0xC], xmm3
			std::uint8_t flags;        // 10 mov [rcx+0x10], dl; read against the triangle's flags by +1DF33E0
			std::byte    pad11[7];     // 11
		};
		static_assert(sizeof(TraversableFilter) == 0x18);
		static_assert(offsetof(TraversableFilter, maxAbove) == 0x08);
		static_assert(offsetof(TraversableFilter, maxBelow) == 0x0C);
		static_assert(offsetof(TraversableFilter, flags) == 0x10);

		std::optional<RE::NiPoint3> NearestNavmeshPoint(RE::TESObjectREFR* a_ref)
		{
			static REL::Relocation<void**> map{ NAVMESH_INFO_MAP };
			if (!a_ref || !*map.get()) {
				return std::nullopt;
			}
			static REL::Relocation<void* (*)(void*, void*, RE::TESObjectREFR*)> locationOf{ PATHING_LOCATION_OF };
			static REL::Relocation<void* (*)(void*, std::uint8_t, float, float)> makeFilter{ TRAVERSABLE_FILTER };
			static REL::Relocation<bool (*)(void*, void*)>                       findTriangle{ FIND_TRIANGLE };
			static REL::Relocation<void (*)(void*)>                              destroy{ PATHING_LOCATION_DTOR };
			alignas(16) std::array<std::byte, sizeof(RE::BSPathingLocation) + 8> location{};  // as the native's 0x38 on its stack
			TraversableFilter filter{};
			locationOf(*map.get(), location.data(), a_ref);
			makeFilter(&filter, 1, 0.0f, NAVMESH_FILTER_BELOW);
			const bool found = findTriangle(location.data(), &filter);
			RE::NiPoint3 point;
			std::memcpy(&point, location.data(), sizeof(point));  // BSPathingLocation::location, +0x00
			destroy(location.data());
			if (!found || !std::isfinite(point.x) || !std::isfinite(point.y) || !std::isfinite(point.z)) {
				return std::nullopt;
			}
			return point;
		}

		// Where a reference stands against the navmesh, for the status line: "on", "off(F/U)" (F flat and U up from the
		// nearest point), or "none" (no navmesh found within the filter's 64 below it).
		std::string NavmeshTag(RE::TESObjectREFR* a_ref)
		{
			if (!a_ref) {
				return "-";
			}
			const auto point = NearestNavmeshPoint(a_ref);
			if (!point) {
				return "none";
			}
			const auto& at = a_ref->data.location;
			const float flat = std::hypot(point->x - at.x, point->y - at.y);
			const float up = at.z - point->z;
			return flat <= SNAP_FLAT && std::abs(up) <= SNAP_UP ? std::string{ "on" } : std::format("off({:.0f}/{:.0f})", flat, up);
		}

		// The engine's path state for an actor (PlayAlongPlan::PathState), by the Actor-level readers of its movement path
		// arbiter. Each goes through the actor's ActorMover (+C9AF00, ID 2230241: Actor::actorMover, +0x308, or its mount's),
		// the movement controller of the actor that holds (+C9AB20, ID 2230234: +0x318), and queries the arbiter's interface,
		// reading its state under the arbiter's lock (PlayAlongPlan::PathState says which):
		//  - +C9C7D0 (ID 2230273, via +DC29F0, slot +0x60): state 2, a path followed;
		//  - +C9C830 (ID 2230276, via +DC2870, slot +0x58): state 1 or 2;
		//  - +C9C890 (ID 2230279, CommonLib's Actor::IsPathValid, via +DC2470, slot +0x48): state 0 with the request there,
		//    which the Travel procedure's update (+7478E0, ID 2211366) treats as a failure (drops its request and asks again);
		//  - +C9C7F0 (ID 2230274, Actor::IsPathingComplete, via +DC24F0, slot +0x50): state 3 (and true with no arbiter).
		// CommonLib's Actor::IsPathing binds +DC2870 (ID 2234312), which takes the ActorMover, not the actor: the
		// actor's own is +C9C830, used here.
		constexpr REL::ID PATH_FOLLOWING{ 2230273 };
		constexpr REL::ID PATH_PATHING{ 2230276 };
		constexpr REL::ID PATH_IDLE_WITH_REQUEST{ 2230279 };
		constexpr REL::ID PATH_COMPLETE{ 2230274 };

		PlayAlongPlan::PathState PathStateOf(RE::Actor* a_actor)
		{
			using State = PlayAlongPlan::PathState;
			static REL::Relocation<bool (*)(RE::Actor*)> following{ PATH_FOLLOWING };
			static REL::Relocation<bool (*)(RE::Actor*)> pathing{ PATH_PATHING };
			static REL::Relocation<bool (*)(RE::Actor*)> idleWithRequest{ PATH_IDLE_WITH_REQUEST };
			static REL::Relocation<bool (*)(RE::Actor*)> complete{ PATH_COMPLETE };
			// Each reader reads through the ActorMover (+C9AF00 gives Actor::actorMover, +0x308, or the mount's) without a check.
			if (!a_actor || !a_actor->currentProcess || !a_actor->actorMover) {
				return State::kNone;
			}
			if (following(a_actor)) {
				return State::kFollowing;
			}
			if (pathing(a_actor)) {
				return State::kSearching;
			}
			if (idleWithRequest(a_actor)) {
				return State::kFailed;
			}
			return complete(a_actor) ? State::kDone : State::kNone;
		}

		RE::TESPackage* MakePackage(std::int32_t a_procedure, RE::TESObjectREFR* a_near, RE::Actor* a_target, float a_radius = 0.0f, std::int8_t a_speed = -1)
		{
			static REL::Relocation<RE::TESPackage* (*)(std::int32_t)>                 create{ CREATE_PACKAGE };
			static REL::Relocation<void (*)(RE::TESPackage*, std::int32_t)>           setProcedure{ SET_PROCEDURE };
			static REL::Relocation<void (*)(RE::TESPackage*, const void*)>            setLocation{ SET_LOCATION };
			static REL::Relocation<void (*)(RE::TESPackage*, const void*)>            setTarget{ SET_TARGET };
			static REL::Relocation<void* (*)(void*)>                                   locationCtor{ LOCATION_CTOR };
			static REL::Relocation<void (*)(void*)>                                    locationDtor{ LOCATION_DTOR };
			static REL::Relocation<void (*)(void*, std::int32_t)>                     locationType{ LOCATION_SET_TYPE };
			static REL::Relocation<void (*)(void*, RE::TESObjectREFR*)>               locationRef{ LOCATION_SET_REF };
			static REL::Relocation<void* (*)(void*)>                                   targetCtor{ TARGET_CTOR };
			static REL::Relocation<void (*)(void*)>                                    targetDtor{ TARGET_DTOR };
			static REL::Relocation<void (*)(void*, std::int32_t)>                     targetType{ TARGET_SET_TYPE };
			static REL::Relocation<void (*)(void*, RE::TESObjectREFR*)>               targetRef{ TARGET_SET_REF };

			const auto package = create(a_procedure);
			if (!package) {
				return nullptr;
			}
			if (a_procedure == PROCEDURE_FOLLOW) {
				setProcedure(package, a_procedure);  // as AIProcess's own Follow package (+CF0F61)
			}
			package->data.packFlags |= MADE_FLAGS;
			Scratch location;
			locationCtor(location.bytes.data());
			locationType(location.bytes.data(), LOCATION_NEAR_REF);
			locationRef(location.bytes.data(), a_near);
			if (a_radius > 0.0f) {
				static REL::Relocation<void (*)(void*, std::uint32_t)> locationRadius{ LOCATION_SET_RADIUS };
				locationRadius(location.bytes.data(), static_cast<std::uint32_t>(a_radius));
			}
			if (a_speed >= 0) {
				package->data.maxSpeed = a_speed;
			}
			setLocation(package, location.bytes.data());
			locationDtor(location.bytes.data());
			Scratch target;
			targetCtor(target.bytes.data());
			if (a_target) {
				targetType(target.bytes.data(), TARGET_SPECIFIC_REF);
				targetRef(target.bytes.data(), a_target);
			}
			setTarget(package, target.bytes.data());
			targetDtor(target.bytes.data());
			return package;
		}

		// ---- the bot ----

		Plan                                bot;
		std::atomic<bool>                   aiDriven{ false };       // we set the player AI-driven and have not let go (the hook reads it off the main thread)
		std::uint32_t                       madePackage = 0;         // the form id of the package we gave the player
		std::uint32_t                       drivenTarget = 0;        // the package's target (the host's stand-in), or 0
		std::uint32_t                       drivenNear = 0;          // the reference the package's place is near
		std::optional<FriendBotPlan::Door>  pendingDoor;             // the door PickDoor found, for the next frame's Facts
		std::optional<std::uint32_t>        target;                  // the enemy picked, looked for every TARGET_EVERY
		Clock::time_point                   nextTargetLook{};
		Clock::time_point                   nextStatus{};
		std::string                         lastLine = "none yet";
		std::uint32_t                       packagesMade = 0;
		std::uint32_t                       doorsUsed = 0;
		std::uint32_t                       aimFrames = 0;
		std::uint32_t                       fireFrames = 0;
		std::uint32_t                       engineLetGoes = 0;       // let go because the engine asked (a save, the Pip-Boy key)
		std::thread::id                     mainThread;

		// Play-along (PlayAlongPlan.h): the follow's distance and speed, stuck moves, and fighting on the leader's side.
		bool                                assist = false;          // `assist on`: fight what the leader fights (else no fights at all)
		PlayAlongPlan::KeepSettings         keep;
		PlayAlongPlan::Speed                speed = PlayAlongPlan::Speed::kWalk;
		PlayAlongPlan::Airborne             airborne;
		PlayAlongPlan::Unstick              unstick;
		PlayAlongPlan::Burst                burst;
		Clock::time_point                   padBusyUntil{};          // a stuck move holds the pad: Release leaves it alone until then
		bool                                travelLanding = false;   // the mod's travel to the leader made: waiting for Party to say it landed
		float                               lastBehind = 0.0f;       // the status line: the distance the speed was chosen by, the gap, the leader running
		float                               lastGap = 0.0f;
		bool                                lastLeaderRuns = false;
		// The path to the leader failing (PlayAlongPlan::PathWatch): the package aimed at the navmesh point under them instead,
		// a marker of ours placed there (PlacePoint), let go of as the session's other copies are (RemotePlayers::Discard).
		PlayAlongPlan::PathWatch            pathWatch;
		PlayAlongPlan::PathState            lastPath = PlayAlongPlan::PathState::kNone;
		RE::ObjectRefHandle                 pointMarker;
		Clock::time_point                   pointPlacedAt{};
		std::optional<Clock::time_point>    aimingSince;             // the package aims at the point, since
		RE::NiPoint3                        aimPoint;
		std::uint32_t                       pointAims = 0;
		std::uint32_t                       pointMisses = 0;         // the path failed and no point under the leader would do
		Clock::time_point                   nextDraw{};
		std::uint32_t                       draws = 0;
		constexpr auto                      DRAW_EVERY = std::chrono::milliseconds(1500);
		constexpr auto                      STUCK_HOLD = std::chrono::milliseconds(900);   // a stuck move's time off the package
		constexpr auto                      GIVE_UP_HOLD = std::chrono::seconds(10);

		constexpr auto TARGET_EVERY = std::chrono::milliseconds(250);
		constexpr auto STATUS_EVERY = std::chrono::seconds(5);
		constexpr float EYE_HEIGHT = 120.0f;   // the player's eyes above their feet (DevCommands' turnto)
		constexpr float CHEST_HEIGHT = 60.0f;  // what is aimed at above the target's feet

		void Log(std::string a_line)
		{
			if (a_line.empty()) {
				return;
			}
			REX::INFO("FriendBot: {}", a_line);
			lastLine = std::move(a_line);
		}

		FriendBotPlan::Place PlaceOf(const RE::TESObjectCELL* a_cell)
		{
			if (!a_cell) {
				return {};
			}
			if (a_cell->IsInterior()) {
				return { a_cell->GetFormID(), 0 };
			}
			return { 0, a_cell->worldSpace ? a_cell->worldSpace->GetFormID() : 0 };
		}

		FriendBotPlan::Point PointOf(const RE::NiPoint3& a_at)
		{
			return { a_at.x, a_at.y, a_at.z };
		}

		RE::TESObjectCELL* CellOf(const RE::TESObjectREFR& a_ref)
		{
			const auto cell = a_ref.GetParentCell();
			return cell ? cell : a_ref.GetSaveParentCell();
		}

		// The player we follow: the one asked for, or the other player with the lowest id (the host in a game of two).
		std::optional<RemotePlayers::Info> Host()
		{
			std::optional<RemotePlayers::Info> found;
			for (auto& info : RemotePlayers::List()) {
				if (bot.Player() != 0 ? info.id == bot.Player() : (!found || info.id < found->id)) {
					found = std::move(info);
				}
			}
			return found;
		}

		RE::Actor* LiveActor(RE::Actor* a_actor)
		{
			return a_actor && !a_actor->IsDeleted() && !a_actor->IsDisabled() && a_actor->Get3D() && a_actor->GetParentCell() ? a_actor : nullptr;
		}

		// A menu that stops the game (GameStop: the UI's menu count) or takes the player's hands (OpenMenus).
		bool MenuTakesControl()
		{
			using M = OpenMenus::Menu;
			return GameStop::Now() || OpenMenus::AnyOpen({ M::kConsole, M::kDialogue, M::kLooks, M::kPause, M::kPipboy, M::kPowerArmorMod, M::kVats, M::kWorkshop,
										  M::kBarter, M::kBook, M::kContainer, M::kCooking, M::kExamine, M::kHolotape, M::kLevelUp, M::kLockpicking, M::kMessageBox,
										  M::kSitWait, M::kSleepWait, M::kTerminal, M::kTerminalHolotape, M::kCaravan, M::kRobotMod, M::kMultiplayer });
		}

		bool Loading()
		{
			return Hud::LoadingScreenUp() || OpenMenus::Open(OpenMenus::Menu::kFader);
		}

		// Drops the package we gave the player, as Puppets drops a mirror's do-nothing package (the engine's own clear),
		// if it is still the current one.
		void DropMadePackage(RE::PlayerCharacter* a_player)
		{
			const auto process = a_player ? a_player->currentProcess : nullptr;
			const auto package = process ? process->currentPackage.package : nullptr;
			if (!package || madePackage == 0 || package->GetFormID() != madePackage || !PackageRelease::IsMadeForm(madePackage)) {
				madePackage = 0;
				return;
			}
			static REL::Relocation<void (*)(RE::AIProcess*, RE::Actor*)>  clearData{ CLEAR_PACKAGE_DATA };
			static REL::Relocation<void (*)(RE::AIProcess*, RE::Actor&)> clearPackage{ CLEAR_CURRENT_PACKAGE };
			a_player->EndInterruptPackage(false);
			if (process->currentPackage.package == package) {
				clearData(process, a_player);
				clearPackage(process, *a_player);
			}
			madePackage = 0;
		}

		void DropPoint();

		void Release(std::string_view a_why)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (aiDriven && player) {
				player->SetAIControlledPackage(false);
				DropMadePackage(player);
				REX::INFO("FriendBot: let go of the player ({})", a_why);
			}
			aiDriven = false;
			DropPoint();  // a package aimed at it is gone with the rest; the next failed path places one anew
			drivenTarget = 0;
			drivenNear = 0;
			if (Clock::now() >= padBusyUntil) {
				VirtualPad::LetGoAim();  // (a stuck move pressing the pad is left to finish)
			}
		}

		// ---- the point under the leader (PlayAlongPlan::PathWatch's fallback) ----

		constexpr std::uint32_t XMARKER = 0x0000003B;  // Fallout4.esm's XMarker (STAT): the editor's marker, never drawn in the game
		constexpr float         POINT_RADIUS = 64.0f;  // the Travel package's radius at the point

		// The marker of ours at the point is let go of (RemotePlayers::Discard: disabled once safe, then deleted, never saved).
		void DropPoint()
		{
			aimingSince.reset();
			// Taken from the member first: Discard disables it, which tells BeforeRefGoes, which may Release, which comes back
			// here; by then there is nothing left to let go of twice.
			const auto marker = std::exchange(pointMarker, RE::ObjectRefHandle{});
			if (marker.get()) {
				RemotePlayers::Discard(marker, pointPlacedAt);
			}
		}

		// A marker of ours at a_at in the player's cell (or worldspace), placed anew for each aim (the last one let go of), as
		// the session places its other copies (Drops' PlaceCopy): kept out of saves by SaveGuard (Track).
		RE::TESObjectREFR* PlacePoint(RE::TESObjectCELL* a_cell, const RE::NiPoint3& a_at)
		{
			DropPoint();
			const auto object = RE::TESForm::GetFormByID<RE::TESBoundObject>(XMARKER);
			if (!object || !a_cell) {
				return nullptr;
			}
			RE::NEW_REFR_DATA data;
			data.location = a_at;
			data.object = object;
			data.interior = a_cell->IsInterior() ? a_cell : nullptr;
			data.world = a_cell->IsInterior() ? nullptr : a_cell->worldSpace;
			data.clearStillLoadingFlag = true;
			const auto handle = EngineRefs::CreateReferenceAtLocation(data);
			const auto ref = handle.get();
			if (!ref) {
				return nullptr;
			}
			SaveGuard::Track(ref.get());
			pointMarker = handle;
			pointPlacedAt = Clock::now();
			return ref.get();
		}

		bool Drive(std::int32_t a_procedure, RE::TESObjectREFR* a_near, RE::Actor* a_target, std::string_view a_what, float a_radius = 0.0f, std::int8_t a_speed = -1)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (!player || !player->currentProcess || !a_near) {
				return false;
			}
			VirtualPad::LetGoAim();
			const auto package = MakePackage(a_procedure, a_near, a_target, a_radius, a_speed);
			if (!package) {
				Log(std::format("could not make a {} package", a_what));
				return false;
			}
			if (!aiDriven) {
				player->SetAIControlledPackage(true);
				aiDriven = true;
			}
			player->PutCreatedPackage(package, false, true, false);
			madePackage = package->GetFormID();
			drivenTarget = a_target ? a_target->GetFormID() : 0;
			drivenNear = a_near->GetFormID();
			++packagesMade;
			const auto current = player->currentProcess->currentPackage.package;
			if (packagesMade <= 20 || packagesMade % 50 == 0) {
				REX::INFO("FriendBot: {} package {:08X} to {:08X}{}{} (the player's current package now {:08X}, {} made)", a_what, madePackage, a_near->GetFormID(),
					a_radius > 0.0f ? std::format(" radius {:.0f}", a_radius) : std::string{}, a_speed >= 0 ? std::format(" speed {}", PlayAlongPlan::Name(static_cast<PlayAlongPlan::Speed>(a_speed))) : std::string{},
					current ? current->GetFormID() : 0, packagesMade);
			}
			return true;
		}

		// ---- the engine's questions: a save, the Pip-Boy key (FriendBotPlan.h: where it asks) ----

		constexpr REL::ID     IS_SAVING_ALLOWED{ 2228045 };  // BGSSaveLoadManager::IsSavingAllowed (+BFB3A0)
		constexpr std::size_t SAVE_ASKS = 0xF7;              // its call of GetUnderAIControl (+BFB497)
		constexpr REL::ID     PIPBOY_KEY{ 2249426 };         // PipboyHandler::HandleEvent(ButtonEvent*) (+1077010)
		constexpr std::size_t PIPBOY_ASKS = 0x9C;            // its call of GetUnderAIControl (+10770AC)
		constexpr REL::ID     UNDER_AI_CONTROL{ 2233042 };   // PlayerCharacter::GetUnderAIControl (+D6A3D0)

		using UnderAIFn = bool (*)(RE::PlayerCharacter*);
		UnderAIFn                  originalUnderAI = nullptr;
		std::uintptr_t             saveReturn = 0;  // where the save check's call returns to: the hook tells the two askers apart by it
		bool                       installed = false;
		std::atomic<std::uint32_t> askedOffMain{ 0 };  // FriendBotPlan::ASKED_* bits: asked off the main thread while driving, let go next frame
		std::atomic<std::uint32_t> offMainAsks{ 0 };   // how many times, for the status line

		// In place of GetUnderAIControl, where the save check and the Pip-Boy key ask it, while the bot drives the player
		// (FriendBotPlan::EngineAsks): on the main thread, where the bot runs, it lets go first and the engine answers as for
		// a player nobody drives; off it (the keys' handlers run in the engine's input job), the answer is "not AI-driven"
		// and the next frame lets go: the save itself is written on the main thread, which asks again before it.
		bool UnderAIHook(RE::PlayerCharacter* a_player)
		{
			const bool save = reinterpret_cast<std::uintptr_t>(_ReturnAddress()) == saveReturn;
			switch (FriendBotPlan::EngineAsks(aiDriven, std::this_thread::get_id() == mainThread)) {
			case FriendBotPlan::Ask::kEngineAnswers:
				break;
			case FriendBotPlan::Ask::kLetGoNow:
				{
					const std::string why = FriendBotPlan::AskedWhy(save ? FriendBotPlan::ASKED_SAVE : FriendBotPlan::ASKED_PIPBOY);
					Release(why);
					bot.LetGoFor(Clock::now(), FriendBotPlan::LET_GO_HOLD, why);
					target.reset();
					++engineLetGoes;
					break;
				}
			case FriendBotPlan::Ask::kNotDrivenLater:
				askedOffMain.fetch_or(save ? FriendBotPlan::ASKED_SAVE : FriendBotPlan::ASKED_PIPBOY);
				offMainAsks.fetch_add(1, std::memory_order_relaxed);
				return false;
			}
			return originalUnderAI(a_player);
		}

		bool HookAsk(const REL::ID& a_function, std::size_t a_call, const char* a_what)
		{
			const auto                  site = a_function.address() + a_call;
			std::array<std::uint8_t, 5> bytes{};
			std::memcpy(bytes.data(), reinterpret_cast<const void*>(site), bytes.size());
			if (TextureFlush::CallTarget(bytes, site) != UNDER_AI_CONTROL.address()) {
				REX::WARN("FriendBot: {} does not ask GetUnderAIControl where 1.11.240 does (another plugin's patch?); left as it is", a_what);
				return false;
			}
			const auto original = reinterpret_cast<UnderAIFn>(REL::GetTrampoline().write_call<5>(site, &UnderAIHook));
			if (!originalUnderAI) {
				originalUnderAI = original;
			}
			REX::INFO("FriendBot: {} (+{:X}+{:X}) lets the bot let go of the player first", a_what, a_function.offset(), a_call);
			return true;
		}

		// ---- the person playing takes over: the game's own keys ----

		// The keys the game binds in play (its control map's main gameplay context) that take over (FriendBotPlan::KeysToWatch).
		// Read again every KEYS_EVERY (the person may rebind them).
		std::vector<FriendBotPlan::WatchedKey> watchedKeys;
		Clock::time_point                      keysReadAt{};
		FriendBotPlan::KeyEdges                keyEdges;
		constexpr auto                         KEYS_EVERY = std::chrono::seconds(10);

		void ReadKeys()
		{
			watchedKeys.clear();
			const auto map = RE::ControlMap::GetSingleton();
			const auto context = map ? map->controlMaps[static_cast<std::size_t>(RE::UserEvents::INPUT_CONTEXT_ID::kMainGameplay)] : nullptr;
			if (!context) {
				return;
			}
			std::vector<FriendBotPlan::Binding> bindings;
			const auto add = [&](RE::INPUT_DEVICE a_device, FriendBotPlan::KeyDevice a_as) {
				for (const auto& mapping : context->deviceMappings[static_cast<std::size_t>(a_device)]) {
					const auto name = mapping.eventID.c_str();
					bindings.push_back({ name ? std::string{ name } : std::string{}, a_as, mapping.inputKey,
						static_cast<std::uint32_t>(mapping.userEventGroupFlag.underlying()) });
				}
			};
			add(RE::INPUT_DEVICE::kKeyboard, FriendBotPlan::KeyDevice::kKeyboard);
			add(RE::INPUT_DEVICE::kMouse, FriendBotPlan::KeyDevice::kMouse);
			watchedKeys = FriendBotPlan::KeysToWatch(bindings);
		}

		// The game's key the person playing pressed this frame, as "<user event> (key 0x..)", while a_watch says the bot drives
		// with no menu up; nothing otherwise.
		std::optional<std::string> KeyTakingOver(Clock::time_point a_now, bool a_watch)
		{
			if (!a_watch || !Hotkeys::GameInFront()) {
				keyEdges.Reset();
				return std::nullopt;
			}
			if (watchedKeys.empty() || a_now - keysReadAt >= KEYS_EVERY) {
				keysReadAt = a_now;
				ReadKeys();
			}
			std::vector<FriendBotPlan::KeyEdges::Key> keys;
			keys.reserve(watchedKeys.size());
			for (const auto& watched : watchedKeys) {
				keys.push_back({ watched.key, Hotkeys::Held(watched.key) });
			}
			const auto pressed = keyEdges.Poll(keys);
			if (!pressed) {
				return std::nullopt;
			}
			const auto it = std::ranges::find(watchedKeys, *pressed, &FriendBotPlan::WatchedKey::key);
			return std::format("{}, key {:#04x}", it != watchedKeys.end() ? it->userEvent : std::string{ "?" }, *pressed);
		}

		// The load door to take: the one the host took, from the load doors near where they were last seen; or, the host never
		// seen here (FriendBotPlan::Bot::Search), a load door of ours that leads where they are, the nearest to us. That
		// search covers our cell (an interior: its doors only) or the loaded area of our worldspace.
		constexpr float DOOR_SEARCH_NEAR = 4000.0f;
		constexpr float DOOR_SEARCH_HERE = 30000.0f;

		// A door locked to us: its lock (TESObjectREFR::GetLock, +5634A0, ID 2202648, the ExtraLock the door's own activate
		// text, TESObjectDOOR::GetActivateText, reads) locked, and no key to it in our inventory. Activating such a door
		// opens the lockpick menu or says it needs a key: no way through for the bot (FriendBotPlan::Door::locked).
		bool LockedToUs(RE::TESObjectREFR* a_door, RE::PlayerCharacter* a_player)
		{
			const auto lock = a_door->GetLock();
			if (!lock || !(lock->flags & std::to_underlying(RE::REFR_LOCK::Flags::kLocked))) {
				return false;
			}
			std::uint32_t count = 0;
			if (lock->key) {
				a_player->GetItemCount(count, lock->key, false);
			}
			return count == 0;
		}

		std::optional<FriendBotPlan::Door> FindDoor(const FriendBotPlan::Place& a_hostNow, const FriendBotPlan::Bot::DoorSearch& a_search)
		{
			const auto tes = RE::TES::GetSingleton();
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (!tes || !player) {
				return std::nullopt;
			}
			const auto ourCell = player->GetParentCell();
			const bool interior = ourCell && ourCell->IsInterior();
			std::vector<FriendBotPlan::Door>              doors;
			std::vector<RE::NiPointer<RE::TESObjectREFR>> doorRefs;  // doors[i]'s reference, held past the walk
			const auto&                                   from = a_search.from;
			tes->ForEachReferenceInRange(RE::NiPoint3{ from.x, from.y, from.z }, a_search.exactOnly ? DOOR_SEARCH_HERE : DOOR_SEARCH_NEAR, [&](RE::TESObjectREFR* a_ref) {
				const auto teleport = a_ref && a_ref->extraList ? a_ref->extraList->GetByType<RE::ExtraTeleport>() : nullptr;
				const auto data = teleport ? teleport->teleportData : nullptr;
				if (data && !a_ref->IsDisabled() && (!a_search.exactOnly || !interior || CellOf(*a_ref) == ourCell)) {
					const auto linked = data->linkedDoor.get();
					doors.push_back({ a_ref->GetFormID(), PointOf(a_ref->data.location), linked ? PlaceOf(CellOf(*linked)) : FriendBotPlan::Place{} });
					doorRefs.emplace_back(a_ref);
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
			// The locks and our inventory are read after the walk, not inside the engine's callback.
			for (std::size_t i = 0; i < doors.size(); ++i) {
				doors[i].locked = LockedToUs(doorRefs[i].get(), player);
			}
			const auto pick = FriendBotPlan::PickDoor(doors, a_hostNow, from, a_search.exactOnly, a_search.skip);
			const std::string_view where = a_search.exactOnly ? "here (the host never seen here)" : "near where the host was last seen";
			const auto locked = std::ranges::count_if(doors, [](const FriendBotPlan::Door& a_door) { return a_door.locked; });
			const auto counts = std::format("{} load doors {} ({} locked to us, {} given up on)", doors.size(), where, locked, a_search.skip.size());
			Log(pick ? std::format("{}; picked {:08X}", counts, doors[*pick].ref) :
			           std::format("{}; none we can take leads where they went (cell {:08X} world {:08X})", counts, a_hostNow.cell, a_hostNow.worldspace));
			return pick ? std::optional{ doors[*pick] } : std::nullopt;
		}

		// The enemy to fight (FriendBotPlan::PickTarget), from the actors the engine runs at full AI.
		std::optional<std::uint32_t> LookForTarget(RE::PlayerCharacter* a_player, RE::Actor* a_host)
		{
			const auto lists = RE::ProcessLists::GetSingleton();
			if (!lists) {
				return std::nullopt;
			}
			std::vector<FriendBotPlan::Candidate> candidates;
			const auto&                           me = a_player->data.location;
			for (const auto& handle : lists->highActorHandles) {
				const auto ptr = handle.get();
				const auto actor = ptr.get();
				if (!actor || actor == a_player || actor == a_host || RemotePlayers::PlayerIdFor(actor->GetFormID()) != 0 || !LiveActor(actor)) {
					continue;
				}
				const auto& at = actor->data.location;
				const float toUs = std::hypot(at.x - me.x, at.y - me.y, at.z - me.z);
				const float toHost = a_host ? std::hypot(at.x - a_host->data.location.x, at.y - a_host->data.location.y, at.z - a_host->data.location.z) : toUs;
				if (std::min(toUs, toHost) > FriendBotPlan::FIGHT_RANGE) {
					continue;
				}
				FriendBotPlan::Candidate c;
				c.ref = actor->GetFormID();
				c.toUs = toUs;
				c.toHost = toHost;
				c.alive = !actor->IsDead(false);
				c.hostile = c.alive && actor->GetHostileToActor(a_player);
				c.inCombat = c.hostile && actor->IsInCombat();
				if (c.inCombat) {
					bool picked = false;
					c.seen = a_player->HasLOSToTarget(actor, &picked);
				}
				candidates.push_back(c);
			}
			const auto pick = FriendBotPlan::PickTarget(candidates);
			return pick ? std::optional{ candidates[*pick].ref } : std::nullopt;
		}

		// One frame of a fight: the right stick toward the target's chest, the trigger held once on it.
		void Aim(RE::PlayerCharacter* a_player)
		{
			const auto actor = target ? SaveGuard::LookUp<RE::Actor>(*target) : nullptr;
			if (!actor || !LiveActor(actor)) {
				VirtualPad::LetGoAim();
				return;
			}
			const auto& me = a_player->data.location;
			const auto& to = actor->data.location;
			const float dx = to.x - me.x;
			const float dy = to.y - me.y;
			const float yaw = a_player->data.angle.z * PadPlan::TO_DEGREES;
			const float pitch = a_player->data.angle.x * PadPlan::TO_DEGREES;
			const float yawOff = PadPlan::AngleDiff(PadPlan::Bearing(dx, dy), yaw);
			const float pitchOff = FriendBotPlan::PitchTo((to.z + CHEST_HEIGHT) - (me.z + EYE_HEIGHT), std::hypot(dx, dy)) - pitch;
			const auto  aim = FriendBotPlan::AimAt(yawOff, pitchOff);
			bool        fire = aim.fire;
			if (bot.Along()) {
				// Play-along's assist: the weapon out first, then the trigger in bursts (a semi-automatic fires once a pull).
				// Drawing is the engine's own: the ReadyWeapon key's hold (ReadyWeaponHandler::HandleEvent +DE01D0, id 2234886,
				// vtable 2571D50 slot 8) calls the player's DrawWeaponMagicHands (vtable +0x648, slot 0xC9) with the weapon's
				// state, the call made here; the trigger is the pad's right trigger, read by the game's AttackBlockHandler
				// (HandleEvent +DDF5A0, id 2234877, vtable 2571C50 slot 8) as a player's own.
				if (!a_player->GetWeaponMagicDrawn()) {
					fire = false;
					if (const auto now = Clock::now(); now >= nextDraw) {
						nextDraw = now + DRAW_EVERY;
						a_player->DrawWeaponMagicHands(true);
						if (draws++ < 20) {
							REX::INFO("FriendBot: assist: the weapon drawn to fight {:08X}", *target);
						}
					}
				}
				fire = burst.Fire(Clock::now(), fire);
			}
			VirtualPad::HoldAim(aim.rightX, aim.rightY, fire ? 1.0f : 0.0f);
			++aimFrames;
			if (fire) {
				++fireFrames;
			}
		}

		// Play-along's assist (PlayAlongPlan::PickAssistTarget): what the leader aims at, or what attacks them, or what
		// attacks us. The leader's aim is their latest state's heading and pitch, from their stand-in's eyes; whom an actor
		// fights is its combat target (Actor::currentCombatTarget, +0x380).
		std::optional<std::uint32_t> LookForAssistTarget(RE::PlayerCharacter* a_player, RE::Actor* a_leader, const std::optional<Protocol::PlayerState>& a_state)
		{
			const auto lists = RE::ProcessLists::GetSingleton();
			if (!lists) {
				return std::nullopt;
			}
			std::vector<PlayAlongPlan::AssistCandidate> candidates;
			const auto&                                 me = a_player->data.location;
			const bool                                  aiming = a_leader && a_state && (a_state->flags & Protocol::kWeaponDrawn) != 0;
			for (const auto& handle : lists->highActorHandles) {
				const auto ptr = handle.get();
				const auto actor = ptr.get();
				if (!actor || actor == a_player || actor == a_leader || RemotePlayers::PlayerIdFor(actor->GetFormID()) != 0 || !LiveActor(actor) || actor->IsDead(false)) {
					continue;
				}
				const auto& at = actor->data.location;
				PlayAlongPlan::AssistCandidate c;
				c.ref = actor->GetFormID();
				c.toUs = std::hypot(at.x - me.x, at.y - me.y, at.z - me.z);
				c.toLeader = a_leader ? std::hypot(at.x - a_leader->data.location.x, at.y - a_leader->data.location.y, at.z - a_leader->data.location.z) : c.toUs;
				if (std::min(c.toUs, c.toLeader) > PlayAlongPlan::ASSIST_RANGE) {
					continue;
				}
				c.alive = true;
				c.hostile = actor->GetHostileToActor(a_player);
				if (!c.hostile) {
					continue;
				}
				c.inCombat = actor->IsInCombat();
				const auto fights = actor->currentCombatTarget.get();
				c.attacksLeader = a_leader && fights.get() == a_leader;
				c.attacksUs = fights.get() == a_player;
				if (aiming) {
					const auto& l = a_leader->data.location;
					c.leaderAimOff = PlayAlongPlan::AimOff({ l.x, l.y, l.z + EYE_HEIGHT }, a_state->heading, static_cast<float>(a_state->pitch), { at.x, at.y, at.z + CHEST_HEIGHT });
				}
				if (c.inCombat || c.attacksLeader || c.attacksUs) {
					bool picked = false;
					c.seen = a_player->HasLOSToTarget(actor, &picked);
				}
				candidates.push_back(c);
			}
			const auto pick = PlayAlongPlan::PickAssistTarget(candidates, aiming);
			return pick ? std::optional{ candidates[*pick].ref } : std::nullopt;
		}

		// Whether a jump could free us: the way ahead (the player's facing) blocked low and clear higher up, by the engine's
		// own pick through the cell's physics world (TESObjectCELL::Pick, as Party's ping and DevCommands' grounding use it).
		// Open ground, or a wall too high to jump: no. The rays see the world's geometry only, never a body: the pick's
		// customCollideLayers (+0xC8) is a mask of collision layers that the cell's pick (+4CAB60, ID 2200263, through the
		// world's +1876060, ID 2277718) hands the cast as an hknpBSCustomCollisionFilter when it is not 0 (the constructor,
		// +CBBB40, ID 2230668, leaves it 0: everything). The mask is the
		// engine's own for a world-only cast (+E22950, ID 2236610, sets 0x22606): static, anim static, trees, props,
		// terrain, ground. So our own capsule, our ragdoll and a drawn weapon (char controller, biped, weapon layers) are
		// never hit, in power armor or not, and the rays can start at the feet.
		constexpr float         BLOCK_FROM = 10.0f;
		constexpr float         BLOCK_REACH = 110.0f;
		constexpr float         BLOCK_LOW = 35.0f;    // a knee's height: a rock, a step, a rail
		constexpr float         BLOCK_HIGH = 110.0f;  // above what a jump clears: open there, a jump gets over
		constexpr std::uint64_t WORLD_ONLY_LAYERS = 0x22606;

		bool BlockedAheadLow(RE::PlayerCharacter* a_player)
		{
			const auto cell = a_player ? a_player->GetParentCell() : nullptr;
			if (!cell) {
				return false;
			}
			const auto& feet = a_player->data.location;
			const float dx = std::sin(a_player->data.angle.z);
			const float dy = std::cos(a_player->data.angle.z);
			const auto  hits = [&](float a_height) {
				RE::bhkPickData pick;
				pick.customCollideLayers = WORLD_ONLY_LAYERS;
				pick.SetStartEnd({ feet.x + dx * BLOCK_FROM, feet.y + dy * BLOCK_FROM, feet.z + a_height },
					{ feet.x + dx * BLOCK_REACH, feet.y + dy * BLOCK_REACH, feet.z + a_height });
				static_cast<void>(cell->Pick(pick));
				return pick.HasHit();
			};
			return hits(BLOCK_LOW) && !hits(BLOCK_HIGH);
		}

		// The mod's own way to the leader, as the teleport key's hold does it (Party::TeleportTo: its checks, then a
		// SetPosition, coc or cow to them). No stuck window runs until it has landed (Landed).
		void TravelToLeader()
		{
			pendingDoor.reset();  // a door found before is no answer once we are elsewhere
			unstick.Travelling();
			Party::TeleportTo(bot.Player());
			travelLanding = Party::TeleportLanding();  // false: refused (Party logs why), nothing to land
			if (!travelLanding) {
				bot.TravelRefused(Party::LastTeleportRefusal(), Party::LastTeleportRefusalLasts());  // counted against nothing
			}
		}

		// The travel landed: the stuck window starts from here, after Unstick::AFTER_TRAVEL, and a player left off the navmesh
		// (on a wreck or a rock where the leader stood) is put on its nearest point (NearestNavmeshPoint), only within
		// SNAP_MAX flat (a point farther may be past a wall or down on a shore), and only while the bot still has the player
		// (not after the person playing took over).
		void Landed(RE::PlayerCharacter* a_player, Clock::time_point a_now)
		{
			travelLanding = false;
			unstick.Landed(a_now);
			if (!a_player) {
				return;
			}
			const auto& at = a_player->data.location;
			if (bot.Wanted() != FriendBotPlan::State::kFollow) {
				Log(std::format("landed after the travel at ({:.0f}, {:.0f}, {:.0f}): the player is not the bot's now ({}), left where it stands", at.x, at.y, at.z,
					Name(bot.Wanted())));
				return;
			}
			const auto point = NearestNavmeshPoint(a_player);
			if (!point) {
				Log(std::format("landed after the travel at ({:.0f}, {:.0f}, {:.0f}): no navmesh found here, left where it stands", at.x, at.y, at.z));
				return;
			}
			const float flat = std::hypot(point->x - at.x, point->y - at.y);
			const float up = at.z - point->z;
			if (flat <= SNAP_FLAT && std::abs(up) <= SNAP_UP) {
				Log(std::format("landed after the travel on the navmesh ({:.0f} flat, {:.0f} up from its nearest point)", flat, up));
				return;
			}
			if (flat > SNAP_MAX) {
				Log(std::format("landed after the travel off the navmesh, its nearest point {:.0f} flat and {:.0f} down: farther than {:.0f}, left where it stands", flat, up,
					SNAP_MAX));
				return;
			}
			const RE::NiPoint3 to{ point->x, point->y, point->z + 10.0f };
			a_player->SetPosition(to, true);
			Log(std::format("landed after the travel off the navmesh ({:.0f} flat, {:.0f} up from its nearest point): moved to ({:.0f}, {:.0f}, {:.0f})", flat, up,
				to.x, to.y, to.z));
		}

		// The package to the leader, as the plan's kFollowHost gives it.
		void FollowLeader(RE::Actor* a_leader, const FriendBotPlan::Facts& a_facts)
		{
			if (a_leader) {
				Drive(bot.Package() == FriendBotPlan::Mode::kFollow ? PROCEDURE_FOLLOW : PROCEDURE_TRAVEL, a_leader, a_leader, Name(bot.Package()), a_facts.radius, a_facts.speed);
			}
		}

		// The path to the leader fails (a_why, PathWatch): the package aimed at the navmesh's nearest point under them, where
		// one is near enough to stand for them (PlayAlongPlan::PointStandsFor). Otherwise the follow goes on as it was, and
		// the stuck moves and travels deal with it.
		void AimUnderLeader(RE::PlayerCharacter* a_player, RE::Actor* a_leader, const std::string& a_why, Clock::time_point a_now, const FriendBotPlan::Facts& a_facts)
		{
			const auto  point = NearestNavmeshPoint(a_leader);
			const auto& at = a_leader->data.location;
			if (!point) {
				++pointMisses;
				Log(std::format("{}: no navmesh found under the leader at ({:.0f}, {:.0f}, {:.0f}); following them as before", a_why, at.x, at.y, at.z));
				return;
			}
			const float flat = std::hypot(point->x - at.x, point->y - at.y);
			const float below = at.z - point->z;
			if (!PlayAlongPlan::PointStandsFor(flat, below)) {
				++pointMisses;
				Log(std::format("{}: the navmesh point under the leader is {:.0f} flat and {:.0f} below them, too far to stand for them; following them as before", a_why, flat,
					below));
				return;
			}
			const auto marker = PlacePoint(a_player->GetParentCell(), *point);
			if (!marker) {
				++pointMisses;
				Log(std::format("{}: could not place a marker at the navmesh point under the leader; following them as before", a_why));
				return;
			}
			if (!Drive(PROCEDURE_TRAVEL, marker, nullptr, "point under the leader", POINT_RADIUS, a_facts.speed)) {
				DropPoint();
				return;
			}
			aimingSince = a_now;
			aimPoint = *point;
			++pointAims;
			Log(std::format("{}: aiming at the navmesh point under the leader ({:.0f}, {:.0f}, {:.0f}; {:.0f} flat and {:.0f} below them)", a_why, point->x, point->y,
				point->z, flat, below));
		}

		// Play-along's stuck moves (PlayAlongPlan::Unstick): off the package for a moment, and the pad's own jump or a step
		// to the side, the buttons the game's control map gives them (a player's own input), then the package again.
		// a_heightApart: the leader's height less ours (FriendBotPlan::FLOOR_APART: a travel to another floor is not capped).
		void StuckMove(PlayAlongPlan::Unstick::Move a_move, Clock::time_point a_now, float a_heightApart)
		{
			using Move = PlayAlongPlan::Unstick::Move;
			if (a_move == Move::kNone) {
				return;
			}
			if (a_move == Move::kGiveUp) {
				Release("stuck");
				// With follow N travel, the mod's travel to the leader (as the plan's other travels); otherwise a pause.
				const auto travel = bot.TravelWhenStuck(a_now, std::format("stuck {} times in a row", PlayAlongPlan::Unstick::MOVES), a_heightApart);
				if (travel.action == FriendBotPlan::Action::kTravelToHost) {
					Log(travel.log);
					TravelToLeader();
					return;
				}
				if (travel.action != FriendBotPlan::Action::kNone) {
					Log(travel.log);  // the last travel still landing: the plan's pause
					return;
				}
				bot.LetGoFor(a_now, GIVE_UP_HOLD, "stuck: the moves did not free us; trying again shortly");
				Log(std::format("stuck {} times in a row: paused for {} s", PlayAlongPlan::Unstick::MOVES, std::chrono::duration_cast<std::chrono::seconds>(GIVE_UP_HOLD).count()));
				return;
			}
			Release(std::format("stuck: {}", PlayAlongPlan::Name(a_move)));
			padBusyUntil = a_now + STUCK_HOLD;
			if (a_move == Move::kJump) {
				// The control map's gamepad Jump (Y, as the game ships it, when it can't be read).
				const auto button = VirtualPad::ButtonFor("Jump", 0x8000);
				VirtualPad::Command(std::format("button {} 150", PadPlan::ButtonList(button)));
			} else {
				VirtualPad::Command(std::format("stick l {} 0.2 700", a_move == Move::kSidestepLeft ? "-1" : "1"));
			}
			bot.LetGoFor(a_now, STUCK_HOLD, std::format("stuck: {}", PlayAlongPlan::Name(a_move)));
			Log(std::format("stuck (no {:.0f} units gained in {} s): {}", PlayAlongPlan::Unstick::STUCK_MOVE,
				std::chrono::duration_cast<std::chrono::seconds>(PlayAlongPlan::Unstick::STUCK_AFTER).count(), PlayAlongPlan::Name(a_move)));
		}

		std::string Status()
		{
			const auto host = Host();
			const auto player = RE::PlayerCharacter::GetSingleton();
			float      distance = -1.0f;
			if (host && host->actor && player) {
				const auto& a = host->actor->data.location;
				const auto& b = player->data.location;
				distance = std::hypot(a.x - b.x, a.y - b.y, a.z - b.z);
			}
			const auto& door = bot.DoorTaken();
			return std::format("friendbot={} state={}{} mode={} host={} hostDist={:.0f} aiDriven={} package={:08X} made={} door={} doorsUsed={} target={} aim={} fire={} letGoes={} offThreadAsks={} takeovers={} last=\"{}\"",
				Name(bot.Wanted()), Name(bot.Now()), bot.Pause().empty() ? std::string{} : std::format(" (\"{}\")", bot.Pause()), Name(bot.Package()),
				host ? std::format("{}", host->id) : std::string{ "none" }, distance, aiDriven.load(), madePackage, packagesMade,
				door ? std::format("{:08X}", door->ref) : std::string{ "none" }, doorsUsed, target ? std::format("{:08X}", *target) : std::string{ "none" }, aimFrames,
				fireFrames, engineLetGoes, offMainAsks.load(std::memory_order_relaxed), bot.Takeovers(), lastLine) +
			       (bot.Along() ? std::format(" along=on assist={} speed={} behind={:.0f} gap={:.0f} leaderRuns={} stuck={} giveUps={} travel={} travels={} draws={}", assist ? "on" : "off", PlayAlongPlan::Name(speed), lastBehind, lastGap, lastLeaderRuns,
									  unstick.Times(), unstick.GiveUps(), bot.TravelAllowed() ? "on" : "off", bot.Travels(), draws) +
									  std::format(" us=({:.0f},{:.0f},{:.0f}) nav={} leaderNav={} path={} pointAims={} pointMisses={} aimingAtPoint={}", player ? player->data.location.x : 0.0f,
										  player ? player->data.location.y : 0.0f, player ? player->data.location.z : 0.0f, NavmeshTag(player),
										  host && host->actor ? NavmeshTag(LiveActor(host->actor)) : std::string{ "-" }, PlayAlongPlan::Name(lastPath), pointAims, pointMisses, aimingSince.has_value()) :
			                      std::string{});
		}
	}

	std::string Command(std::string_view a_args)
	{
		if (!Config::Get().devChannel) {
			return "error: the friend bot is dev channel only";
		}
		auto parsed = FriendBotPlan::Parse(a_args);
		if (const auto error = std::get_if<std::string>(&parsed)) {
			return *error;
		}
		const auto& command = std::get<FriendBotPlan::Command>(parsed);
		using Kind = FriendBotPlan::Command::Kind;
		switch (command.kind) {
		case Kind::kStatus:
			return Status();
		case Kind::kOn:
			bot.SetAlong(false);  // the friend bot as it always was (play-along's follow is the dev command follow)
			Log(bot.TurnOn(command.player));
			break;
		case Kind::kOff:
			Log(bot.TurnOff());
			Release("off");
			pendingDoor.reset();
			target.reset();
			break;
		case Kind::kWait:
			Log(bot.Wait());
			break;
		case Kind::kFollow:
			Log(bot.Follow());
			break;
		case Kind::kMode:
			Log(bot.SetMode(command.mode));
			break;
		}
		return Status();
	}

	std::string Follow(std::uint32_t a_player, bool a_followProcedure, bool a_allowTravel)
	{
		if (!Config::Get().devChannel) {
			return "error: follow is dev channel only";
		}
		if (!RemotePlayers::Has(a_player)) {
			return std::format("error: player {} is not in the session", a_player);
		}
		Release("follow");
		pendingDoor.reset();
		target.reset();
		speed = PlayAlongPlan::Speed::kWalk;
		unstick.Reset();
		travelLanding = false;
		pathWatch.Reset();  // (Release let go of any point under the leader)
		Log(bot.TurnOn(a_player));
		bot.SetAlong(true, a_allowTravel);
		const auto mode = bot.SetMode(a_followProcedure ? FriendBotPlan::Mode::kFollow : FriendBotPlan::Mode::kTravel);
		Log(std::format("play-along: following player {} {} package, {} u behind, assist {}, {}", a_player,
			a_followProcedure ? "on the engine's Follow procedure (unsafe: FriendBotPlan::Mode)" : "on a Travel", keep.gap, assist ? "on" : "off",
			a_allowTravel ? std::format("the mod's travel where no walk reaches them ({} at most)", FriendBotPlan::TRAVEL_TRIES) : std::string{ "walking only" }));
		return std::format("following player {} ({}); {}", a_player, mode, Status());
	}

	void StopFollow(std::string_view a_why)
	{
		if (!bot.On() || !bot.Along()) {
			return;
		}
		Log(std::format("play-along: follow off ({})", a_why));
		bot.TurnOff();
		bot.SetAlong(false);
		Release(a_why);
		pendingDoor.reset();
		target.reset();
	}

	std::string FollowOff()
	{
		const bool following = Following();
		StopFollow("follow off");
		const std::string_view done = following ? "follow off" : "follow was not on";
		if (bot.On()) {
			// The friend bot of old (friendbot on), not play-along's follow: follow off leaves it as it is.
			return std::format("{}; the friend bot (friendbot on) still drives this player after player {}: friendbot off stops it; {}", done, bot.Player(),
				Status());
		}
		return std::format("{}; the friend bot drives nothing; {}", done, Status());
	}

	bool Following()
	{
		return bot.On() && bot.Along();
	}

	void SetAssist(bool a_on)
	{
		assist = a_on;
		target.reset();
		Log(std::format("play-along: assist {}", a_on ? "on" : "off"));
	}

	bool Assisting()
	{
		return assist;
	}

	std::string FollowStatus()
	{
		return Status();
	}

	void Install()
	{
		mainThread = std::this_thread::get_id();  // the plugin loads on the game's main thread, where Frame runs
		if (installed || !Config::Get().devChannel) {
			return;  // the bot is dev channel only: nothing of it in a player's game
		}
		constexpr std::size_t CALL_STUB = 14;  // what a write_call<5> takes of the trampoline (the two calls share it)
		if (REL::GetTrampoline().free_size() < CALL_STUB) {
			REX::WARN("FriendBot: no room for the hook ({} bytes free); while the bot drives, saves are refused and the Pip-Boy key does nothing",
				REL::GetTrampoline().free_size());
			return;
		}
		saveReturn = IS_SAVING_ALLOWED.address() + SAVE_ASKS + 5;
		const bool save = HookAsk(IS_SAVING_ALLOWED, SAVE_ASKS, "the save check");
		const bool pipboy = HookAsk(PIPBOY_KEY, PIPBOY_ASKS, "the Pip-Boy key");
		installed = save || pipboy;
	}

	void BeforeSaveOrLoad()
	{
		if (aiDriven) {
			Release("before a save or load");
		}
		bot.Renew();
		pendingDoor.reset();
		target.reset();
		DropPoint();  // our marker goes as the session's copies do: RemotePlayers::DespawnAll, after this, deletes what still waits
	}

	void BeforeRefGoes(const RE::TESObjectREFR* a_ref)
	{
		if (a_ref && FriendBotPlan::LetGoBefore(aiDriven, drivenTarget, drivenNear, a_ref->GetFormID())) {
			Release(std::format("{:08X}, which its package names, is going", a_ref->GetFormID()));
			bot.Renew();
		}
	}

	void Frame()
	{
		if (!bot.On() && !aiDriven) {
			return;
		}
		const auto now = Clock::now();
		const auto player = RE::PlayerCharacter::GetSingleton();
		const auto cell = player ? player->GetParentCell() : nullptr;

		FriendBotPlan::Facts facts;
		facts.inGame = player && cell;
		facts.loading = Loading();
		facts.menu = facts.inGame && MenuTakesControl();
		facts.dialogue = facts.inGame && RE::IsPlayerInDialogue();
		facts.down = facts.inGame && (player->IsDead(false) || Downed::IsDown());
		facts.ourPlace = PlaceOf(cell);
		if (player) {
			facts.us = PointOf(player->data.location);
		}
		RE::Actor* hostActor = nullptr;
		if (const auto host = Host()) {
			facts.hostKnown = true;
			if (const auto state = RemotePlayers::LastStateOf(host->id)) {
				facts.hostPlace = { state->cell, state->worldspace };
			}
			hostActor = LiveActor(host->actor);
			facts.hostHere = hostActor && RemotePlayers::PositionOf(host->id).has_value();
			if (facts.hostHere) {
				facts.hostActor = hostActor->GetFormID();
				facts.hostAt = PointOf(hostActor->data.location);
			}
		}
		// Play-along: the follow distance and the package's speed from how far behind we are; the leader in a frame or in the
		// air (a vertibird: their state off the ground for good) is followed on foot, from further off, measured flat.
		std::optional<Protocol::PlayerState> leaderState;
		bool                                 leaderAirborne = false;
		float                                gap = 0.0f;
		float                                behind = 0.0f;
		if (bot.Along()) {
			leaderState = bot.Player() != 0 ? RemotePlayers::LastStateOf(bot.Player()) : std::nullopt;
			leaderAirborne = airborne.Step(now, leaderState && (leaderState->flags & Protocol::kInAir) != 0);
			gap = PlayAlongPlan::GapFor(keep, hostActor && Equipment::InPowerArmor(hostActor), leaderAirborne);
			lastGap = gap;
			if (facts.hostHere) {
				const PlayAlongPlan::Point us{ facts.us.x, facts.us.y, facts.us.z };
				const PlayAlongPlan::Point leader{ facts.hostAt.x, facts.hostAt.y, facts.hostAt.z };
				behind = leaderAirborne ? PlayAlongPlan::Flat(us, leader) : PlayAlongPlan::Distance(us, leader);
				const bool leaderRuns = leaderState && PlayAlongPlan::LeaderRuns((leaderState->flags & Protocol::kRunning) != 0,
															(leaderState->flags & Protocol::kSneaking) != 0, leaderState->moveMode, leaderState->speed);
				speed = PlayAlongPlan::ChooseSpeed(behind, speed, keep, leaderRuns, gap);
				lastBehind = behind;
				lastLeaderRuns = leaderRuns;
			}
			facts.radius = gap;
			facts.speed = static_cast<std::int8_t>(speed);
		}
		if (facts.inGame && !facts.loading && now >= nextTargetLook) {
			nextTargetLook = now + TARGET_EVERY;
			if (!bot.Along()) {
				target = LookForTarget(player, facts.hostHere ? hostActor : nullptr);
			} else {
				target = assist ? LookForAssistTarget(player, facts.hostHere ? hostActor : nullptr, leaderState) : std::nullopt;
			}
		}
		facts.target = target;
		facts.door = pendingDoor;

		// The engine asked off the main thread whether the player is AI-driven (the Pip-Boy key, quick save) and was told no:
		// let go now, as the main thread's ask would have.
		if (const auto asked = askedOffMain.exchange(0)) {
			const auto why = FriendBotPlan::AskedWhy(asked);
			REX::INFO("FriendBot: the engine asked off the main thread whether the player is AI-driven ({}; {} asks so far): told no, let go now", why,
				offMainAsks.load(std::memory_order_relaxed));
			Release(why);
			bot.LetGoFor(now, FriendBotPlan::LET_GO_HOLD, why);
			target.reset();
			facts.target.reset();
			++engineLetGoes;
		}

		// One of the game's keys pressed by the person playing, while the bot drives with no menu up: the player is theirs again.
		if (const auto key = KeyTakingOver(now, bot.WatchesKeys() && facts.inGame && !facts.loading && !facts.menu && !facts.dialogue)) {
			const auto line = bot.TakeOver(*key);
			if (!line.empty()) {
				Log(line);
				Release("the player took over");
				pendingDoor.reset();
				target.reset();
			}
		}

		const auto decision = bot.Step(now, facts);
		Log(decision.log);
		using Action = FriendBotPlan::Action;
		switch (decision.action) {
		case Action::kNone:
			break;
		case Action::kRelease:
			Release(FriendBotPlan::Name(bot.Now()));
			break;
		case Action::kPickDoor:
			Release("the host went through a door");
			pendingDoor = FindDoor(facts.hostPlace, bot.Search());
			break;
		case Action::kFollowHost:
			// While the package aims at the point under the leader, the routine renewal (FriendBotPlan::TRAVEL_RENEW) leaves
			// it be (its speed reaches the path every frame, ApplySpeed); only a fresh follow (begun, a new leader) ends it.
			if (PlayAlongPlan::RenewalKeepsAim(aimingSince.has_value(), decision.fresh, aiDriven)) {
				break;
			}
			if (decision.fresh) {
				pathWatch.Reset();
			}
			FollowLeader(hostActor, facts);  // the package to the leader first, then the point let go of (DropPoint)
			DropPoint();
			break;
		case Action::kTravelToDoor:
			pendingDoor.reset();
			if (const auto& door = bot.DoorTaken()) {
				if (const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(door->ref)) {
					Drive(PROCEDURE_TRAVEL, ref, nullptr, "door travel");
				}
			}
			break;
		case Action::kUseDoor:
			Release("at the door");
			if (const auto& door = bot.DoorTaken()) {
				const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(door->ref);
				const bool done = ref && player && ref->ActivateRef(player, nullptr, 1, false, false, false);
				++doorsUsed;
				Log(std::format("activated door {:08X}: {}", door->ref, done ? "accepted" : "refused"));
			}
			break;
		case Action::kTravelToHost:
			// The mod's own way to a friend, as the teleport key's hold does it (Party::TeleportTo: its checks, then a coc or
			// cow to them; the landing is a load, which the bot waits through). A player's own travel, not the bot's.
			Release("the mod's travel to the leader");
			TravelToLeader();
			break;
		case Action::kFight:
			if (aiDriven) {
				Release("a fight");
			}
			if (player) {
				Aim(player);
			}
			break;
		}

		// Play-along: the chosen speed on the player's path, as the Travel procedure puts it on an NPC's and never on the
		// player's (ApplySpeed), each frame the bot drives the follow package.
		if (bot.Along() && aiDriven && madePackage != 0 && bot.Now() == FriendBotPlan::State::kFollow && facts.hostHere && player) {
			ApplySpeed(player, speed);
		}

		// Play-along: driven after the leader, farther than the gap and some, and our own body gaining no flat ground over
		// Unstick's window: a stuck move. Its hold lets the package go (driving false) without losing the count.
		// A travel on its way: no window until it lands (Party's "landed after the teleport"), then Landed.
		if (travelLanding && !facts.loading && !Party::TeleportLanding()) {
			Landed(player, now);
		}
		if (bot.Along()) {
			const bool driving = !travelLanding && aiDriven && bot.Now() == FriendBotPlan::State::kFollow && facts.hostHere && !leaderAirborne && player;
			const bool shouldMove = PlayAlongPlan::ShouldMove(driving, behind, gap);
			StuckMove(unstick.Step(now, { facts.us.x, facts.us.y, facts.us.z }, shouldMove, [&] { return BlockedAheadLow(player); }), now, facts.hostAt.z - facts.us.z);
			// The engine's path to the leader failing (its own state, PathStateOf, judged by PathWatch): the package aimed at
			// the navmesh point under them (AimUnderLeader) until that is reached, the leader leaves it, or POINT_FOR is up.
			const bool pathDriven = driving && madePackage != 0 && hostActor;
			lastPath = pathDriven ? PathStateOf(player) : PlayAlongPlan::PathState::kNone;
			if (!pathDriven) {
				pathWatch.Reset();
			} else if (aimingSince) {
				const auto& us = player->data.location;
				const auto& leader = hostActor->data.location;
				const float toPoint = std::hypot(us.x - aimPoint.x, us.y - aimPoint.y, us.z - aimPoint.z);
				const float leaderFrom = std::hypot(leader.x - aimPoint.x, leader.y - aimPoint.y, leader.z - aimPoint.z);
				if (const auto ends = PlayAlongPlan::PointAimEnds(now - *aimingSince, toPoint, leaderFrom); !ends.empty()) {
					Log(std::format("following the leader again: {}", ends));
					pathWatch.Reset();
					FollowLeader(hostActor, facts);
					DropPoint();
				}
			} else if (const auto why = pathWatch.Step(now, lastPath, shouldMove)) {
				AimUnderLeader(player, hostActor, *why, now, facts);
			}
		}

		if (bot.On() && now >= nextStatus) {
			nextStatus = now + STATUS_EVERY;
			REX::INFO("FriendBot: status {}", Status());
		}
	}
}
