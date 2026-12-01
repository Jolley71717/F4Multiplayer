#include "game/BodyMoves.h"

#include "MainThread.h"
#include "game/BodyShare.h"
#include "game/Equipment.h"
#include "game/HavokNan.h"
#include "game/Hud.h"
#include "game/NpcSync.h"
#include "game/Puppets.h"
#include "game/RemoteEdits.h"
#include "game/SessionDeaths.h"
#include "game/Spawns.h"
#include "game/WorldSync.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <format>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace BodyMoves
{
	namespace
	{
		using namespace std::literals;
		using Clock = BodyShare::Clock;
		using BodyShare::Pose;
		using BodyShare::Vec3;

		static_assert(BodyShare::MOVE_RANGE == RemoteEdits::CORPSE_MOVE_RANGE);

		constexpr std::uint32_t NO_BODY = 0x7FFFFFFF;  // hknpBodyId's invalid value
		constexpr std::size_t   MAX_WATCHES = 64;      // deaths watched at once (a grenade into a crowd)
		constexpr auto          SCAN_EVERY = 250ms;    // the knock scan and the waiting rests
		constexpr auto          WATCH_EVERY = 100ms;   // the deaths watched (a grenade's dozen corpses: one skeleton walk each a look)
		constexpr float         SCAN_RADIUS = 1500.0f;
		constexpr std::size_t   MAX_SCANNED = 64;
		constexpr auto          DEAD_FOR = 1s;         // a corpse is laid only once dead here this long, its 3D unchanged
		constexpr std::size_t   MAX_READY = 512;
		constexpr std::size_t   LOGGED = 20;           // lines of each kind, then counted only

		std::mutex lock;  // everything below: OnHit comes off the main thread

		std::vector<std::vector<std::uint8_t>> outgoing;
		BodyShare::Receiver                    receiver;
		BodyShare::CorpseLinks                 links;
		BodyShare::Knocks                      knocks;
		std::vector<std::uint32_t>             hits;  // our player's hits on corpses since the last frame (our references)
		Clock::time_point                      nextScan{};
		Clock::time_point                      nextWatch{};
		std::uint32_t                          sequence = 0;

		struct Watch
		{
			std::uint32_t        local = 0;
			std::uint32_t        id = 0;
			BodyShare::RestWatch watch;
		};
		std::vector<Watch> watches;

		// When each corpse was first seen dead here with the 3D it has (the pointer is compared, never followed).
		struct Ready
		{
			const void*       root = nullptr;
			Clock::time_point since{};
		};
		std::unordered_map<std::uint32_t, Ready> ready;

		struct Counts
		{
			std::uint32_t deathRestsSent = 0, knockRestsSent = 0, restsHeard = 0, holdsHeard = 0, letGosHeard = 0, afterHand = 0;
			std::uint32_t laid = 0, already = 0, far = 0, failed = 0, watchesLost = 0, held = 0, rigid = 0, notDynamic = 0;
			std::uint32_t leftOut = 0;  // reads of a corpse with bodies that are not its ragdoll's (a held weapon's), left out
		} counts;
		std::uint32_t                     logged = 0;
		std::unordered_set<std::uint32_t> leftOutLogged;  // the corpses that line was said for

		void Log(const std::string& a_line)
		{
			if (logged < LOGGED * 4) {
				++logged;
				REX::INFO("BodyMoves: {}", a_line);
			}
		}

		// ---- a corpse's bone bodies ----

		std::uint32_t Raw(const RE::hknpBodyId& a_id)
		{
			std::uint32_t raw = 0;
			std::memcpy(&raw, &a_id, sizeof(raw));
			return raw;
		}

		RE::hknpBodyId IdOf(std::uint32_t a_raw)
		{
			RE::hknpBodyId id{};
			std::memcpy(&id, &a_raw, sizeof(a_raw));
			return id;
		}

		struct Bone
		{
			RE::bhkNPCollisionObject* collision = nullptr;
			std::uint32_t             id = NO_BODY;
			std::uint32_t             hash = 0;
			const RE::hknpBody*       body = nullptr;
			std::int32_t              parent = -1;  // the nearest bone above it with a body, by index in the list
		};

		// Every node under a_root with a physics body, depth first, first child first (as the probes list them: the first
		// is the root, COM), each with the nearest bone above it that has one. At most HavokNan::NODE_LIMIT nodes walked.
		std::vector<Bone> BonesOf(RE::NiAVObject* a_root)
		{
			std::vector<Bone>                                      out;
			std::vector<std::pair<RE::NiAVObject*, std::int32_t>> stack;  // a node, and the bone above it
			if (a_root) {
				stack.emplace_back(a_root, -1);
			}
			std::size_t walked = 0;
			while (!stack.empty() && walked++ < HavokNan::NODE_LIMIT) {
				const auto [node, above] = stack.back();
				stack.pop_back();
				auto       below = above;
				const auto object = node->collisionObject.get();
				if (const auto collision = object ? object->IsbhkNPCollisionObject() : nullptr) {
					RE::hknpBodyId id{};
					collision->GetBodyId(id);
					const char* name = node->name.c_str();
					below = static_cast<std::int32_t>(out.size());
					out.push_back({ collision, Raw(id), Protocol::BoneHash(name ? std::string_view{ name } : std::string_view{}), collision->GetBody(), above });
				}
				if (const auto parent = node->IsNode()) {
					for (auto i = parent->children.size(); i > 0; --i) {
						if (const auto child = parent->children[static_cast<std::uint32_t>(i - 1)].get()) {
							stack.emplace_back(child, below);
						}
					}
				}
			}
			return out;
		}

		std::uint32_t FlagsOf(const RE::hknpBody* a_body)
		{
			std::uint32_t flags = 0;
			std::memcpy(&flags, &a_body->m_flags, sizeof(flags));
			return flags;
		}

		struct Physics
		{
			RE::bhkWorld*    world = nullptr;
			RE::hknpBSWorld* np = nullptr;
		};

		Physics PhysicsOf(RE::TESObjectREFR* a_ref)
		{
			const auto cell = a_ref ? a_ref->GetParentCell() : nullptr;
			const auto world = cell ? cell->GetbhkWorld() : nullptr;
			return { world, world ? world->m_worldNP.get() : nullptr };
		}

		// One bone body's transform as GetTransform gives it, and in what units (the rig: Havok's; checked each time against
		// the body's own place, so a build that gives game units is still read right, and one that gives neither is left
		// alone).
		struct Read
		{
			std::array<float, 16> raw{};
			bool                  havok = true;
			BodyShare::BonePose   pose;  // game units
		};

		std::optional<Read> ReadBone(const Bone& a_bone)
		{
			if (!a_bone.body || !a_bone.collision) {
				return std::nullopt;
			}
			alignas(16) RE::hkTransformf t{};
			if (!a_bone.collision->GetTransform(t)) {
				return std::nullopt;
			}
			Read out;
			std::memcpy(out.raw.data(), &t, sizeof(out.raw));
			const auto&  b = a_bone.body->m_transform.m_translation;
			const Vec3   read{ out.raw[12], out.raw[13], out.raw[14] };
			const Vec3   body{ b.x, b.y, b.z };
			const float  tolerance = 0.01f * std::max(1.0f, BodyShare::Length(body));
			if (BodyShare::Distance(read, body) <= tolerance) {
				out.havok = true;
			} else if (BodyShare::Distance(read, BodyShare::Scale(body, RE::HK_TO_BS_SCALE)) <= tolerance * RE::HK_TO_BS_SCALE) {
				out.havok = false;
			} else {
				return std::nullopt;
			}
			const auto& f = out.raw;
			out.pose.bone = a_bone.hash;
			out.pose.parent = a_bone.parent;
			out.pose.pose.rotation = BodyShare::FromColumns({ Vec3{ f[0], f[1], f[2] }, Vec3{ f[4], f[5], f[6] }, Vec3{ f[8], f[9], f[10] } });
			out.pose.pose.position = out.havok ? BodyShare::Scale(read, RE::HK_TO_BS_SCALE) : read;
			if (!BodyShare::Finite(out.pose.pose)) {
				return std::nullopt;
			}
			return out;
		}

		// A transform in the units a_read was given in, for a pose in game units.
		std::array<float, 16> Written(const Read& a_read, const Pose& a_pose)
		{
			auto       out = a_read.raw;
			const auto cols = BodyShare::ToColumns(a_pose.rotation);
			for (std::size_t c = 0; c < 3; ++c) {
				out[c * 4 + 0] = cols[c][0];
				out[c * 4 + 1] = cols[c][1];
				out[c * 4 + 2] = cols[c][2];
			}
			const auto at = a_read.havok ? BodyShare::Scale(a_pose.position, RE::BS_TO_HK_SCALE) : a_pose.position;
			out[12] = at[0];
			out[13] = at[1];
			out[14] = at[2];
			return out;
		}

		bool SetTo(const Bone& a_bone, const std::array<float, 16>& a_f)
		{
			alignas(16) RE::hkTransformf t{};
			std::memcpy(&t, a_f.data(), sizeof(a_f));
			return a_bone.collision->SetTransform(t);
		}

		// ---- which corpses ----

		RE::Actor* LookupActor(std::uint32_t a_local)
		{
			return a_local != 0 ? RE::TESForm::GetFormByID<RE::Actor>(a_local) : nullptr;
		}

		std::uint32_t OurHeld()
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto ref = player ? player->grabbedObject.get() : RE::NiPointer<RE::TESObjectREFR>{};
			return ref ? ref->GetFormID() : 0;
		}

		// A corpse we may read and lay: dead here (not dying, not one that gets up), loaded with its 3D in an attached cell
		// that has a physics world, not our player, a stand-in, in a frame, or a copy held for a friend's quest run, and every
		// bone body in the world. The bones, or nothing.
		std::optional<std::vector<Bone>> BodyOf(RE::Actor* a_actor, Physics& a_physics)
		{
			if (!a_actor || a_actor->IsPlayerRef() || Puppets::IsPuppet(a_actor) || a_actor->IsDisabled() || a_actor->IsDeleted()) {
				return std::nullopt;
			}
			if (!a_actor->IsDead(false) || static_cast<std::int32_t>(static_cast<RE::ActorState&>(*a_actor).lifeState) != SessionDeaths::LIFE_DEAD) {
				return std::nullopt;
			}
			const auto cell = a_actor->GetParentCell();
			const auto root = a_actor->Get3D();
			if (!root || !cell || !cell->IsAttached() || Equipment::InPowerArmor(a_actor) || Spawns::HeldForRun(a_actor)) {
				return std::nullopt;
			}
			a_physics = PhysicsOf(a_actor);
			if (!a_physics.world || !a_physics.np) {
				return std::nullopt;
			}
			const auto bones = BonesOf(root);
			if (bones.empty()) {
				return std::nullopt;
			}
			// The ragdoll is the root's physics system, whole and dynamic (a keyframed body is an animation's: the death's
			// still playing; a static one a fixture's), and any other dynamic body in the world. The rest are left out: the
			// weapon in a dead raider's hand has bodies that are never in the world, and refused every armed corpse
			// (BodyShare::PickRagdoll).
			std::vector<BodyShare::BodyMember> members;
			members.reserve(bones.size());
			for (const auto& bone : bones) {
				const bool in = bone.body && bone.collision && bone.id != NO_BODY && a_physics.world->IsBodyAdded(IdOf(bone.id));
				members.push_back({ .inWorld = in, .system = bone.collision ? static_cast<const void*>(bone.collision->system.get()) : nullptr,
					.flags = bone.body ? FlagsOf(bone.body) : 0, .parent = bone.parent });
			}
			const auto pick = BodyShare::PickRagdoll(members);
			if (pick.what == BodyShare::Ragdoll::kNotDynamic) {
				++counts.notDynamic;
			}
			if (pick.what != BodyShare::Ragdoll::kReady) {
				return std::nullopt;
			}
			std::vector<Bone> kept;
			kept.reserve(pick.kept.size());
			for (std::size_t i = 0; i < pick.kept.size(); ++i) {
				auto bone = bones[pick.kept[i]];
				bone.parent = pick.parents[i];
				kept.push_back(bone);
			}
			if (pick.leftOut != 0) {
				++counts.leftOut;
				if (leftOutLogged.size() < LOGGED && leftOutLogged.insert(a_actor->GetFormID()).second) {
					Log(std::format("{:08X}: {} of its {} bodies are not its ragdoll's (not in the world: a held weapon's, an item's) and are left out",
						a_actor->GetFormID(), pick.leftOut, bones.size()));
				}
			}
			return kept;
		}

		std::optional<std::vector<Read>> ReadAll(const std::vector<Bone>& a_bones)
		{
			std::vector<Read> out;
			out.reserve(a_bones.size());
			for (const auto& bone : a_bones) {
				auto read = ReadBone(bone);
				if (!read || (!out.empty() && read->havok != out.front().havok)) {
					return std::nullopt;
				}
				out.push_back(*read);
			}
			return out;
		}

		std::vector<BodyShare::BonePose> PosesOf(const std::vector<Read>& a_reads)
		{
			std::vector<BodyShare::BonePose> out;
			out.reserve(a_reads.size());
			for (const auto& read : a_reads) {
				out.push_back(read.pose);
			}
			return out;
		}

		void SpaceOf(RE::Actor* a_actor, std::uint32_t& a_cell, std::uint32_t& a_worldspace)
		{
			const auto cell = a_actor->GetParentCell();
			a_cell = a_worldspace = 0;
			if (cell && cell->IsInterior()) {
				a_cell = cell->GetFormID();
			} else if (cell && cell->worldSpace) {
				a_worldspace = cell->worldSpace->GetFormID();
			}
		}

		// The wire's name for our corpse a_local: a plugin's reference's own id, or a spawn's linked id (with its base).
		struct Named
		{
			std::uint32_t id = 0;
			std::uint32_t base = 0;
		};

		std::optional<Named> NameOf(std::uint32_t a_local)
		{
			if (Protocol::IsShareableRef(a_local)) {
				return Named{ a_local, 0 };
			}
			if (const auto id = links.IdOf(a_local)) {
				return Named{ id, links.Find(id)->base };
			}
			return std::nullopt;
		}

		// Our reference for the wire's body, or 0.
		std::uint32_t LocalOf(const Protocol::BodyRest& a_rest)
		{
			if (!Protocol::IsSpawnRef(a_rest.refId)) {
				return a_rest.refId;
			}
			const auto link = links.Find(a_rest.refId);
			return link && link->base == a_rest.base ? link->local : 0;
		}

		// ---- saying how ours lies ----

		bool SendRest(RE::Actor* a_actor, const Named& a_name, std::uint8_t a_kind, const std::vector<Read>& a_reads)
		{
			Protocol::BodyRest rest;
			rest.refId = a_name.id;
			rest.base = a_name.base;
			rest.kind = a_kind;
			rest.sequence = ++sequence;
			SpaceOf(a_actor, rest.cell, rest.worldspace);
			if ((rest.cell == 0) == (rest.worldspace == 0)) {
				return false;
			}
			const auto poses = PosesOf(a_reads);
			if (!BodyShare::FillPose(rest, poses)) {
				return false;
			}
			outgoing.push_back(Protocol::Encode(rest, Protocol::MessageType::kReportBodyRest));
			return true;
		}

		void WatchDeaths(Clock::time_point a_now)
		{
			const auto held = OurHeld();
			std::erase_if(watches, [&](Watch& a_watch) {
				const auto actor = LookupActor(a_watch.local);
				Physics    physics;
				const auto bones = actor && a_watch.local != held ? BodyOf(actor, physics) : std::nullopt;
				const auto reads = bones ? ReadAll(*bones) : std::nullopt;
				if (!reads) {
					// Dying still, or unloaded mid-fall: waits (dying), else lost once the window would be over.
					if (a_now - a_watch.watch.Start() >= BodyShare::DEATH_FALL + BodyShare::REST_GIVE_UP) {
						++counts.watchesLost;
						Log(std::format("{:08X}'s death was never said: its corpse was not read in {} s ({})", a_watch.id,
							std::chrono::duration_cast<std::chrono::seconds>(BodyShare::DEATH_FALL + BodyShare::REST_GIVE_UP).count(),
							!actor ? "not loaded" : a_watch.local == held ? "our player holds it" : !bones ? "no ragdoll whole in the world, or not dead here" : "a bone body unreadable"));
						return true;
					}
					return false;
				}
				if (!a_watch.watch.Look(reads->front().pose.pose, a_now)) {
					return false;
				}
				const auto name = Protocol::IsShareableRef(a_watch.id) ? std::optional{ Named{ a_watch.id, 0 } } : NameOf(a_watch.local);
				if (name && name->id == a_watch.id && SendRest(actor, *name, Protocol::BodyRestKind::kDeath, *reads)) {
					++counts.deathRestsSent;
					knocks.Placed(a_watch.local, a_now);  // where it lies now is said: its settling is no knock
				} else {
					++counts.watchesLost;
				}
				return true;
			});
		}

		// ---- knocks ----

		void ScanKnocks(Clock::time_point a_now)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto tes = RE::TES::GetSingleton();
			if (!player || !tes || !player->GetParentCell()) {
				return;
			}
			const auto  held = OurHeld();
			const Vec3  us{ player->data.location.x, player->data.location.y, player->data.location.z };
			std::vector<BodyShare::Knocks::Look> looks;
			std::vector<RE::NiPointer<RE::TESObjectREFR>> found;
			tes->ForEachReferenceInRange(player->data.location, SCAN_RADIUS, [&](RE::TESObjectREFR* a_ref) {
				if (found.size() >= MAX_SCANNED) {
					return RE::BSContainer::ForEachResult::kStop;
				}
				const auto actor = a_ref ? a_ref->As<RE::Actor>() : nullptr;
				if (actor && actor->IsDead(false) && !actor->IsPlayerRef() && !Puppets::IsPuppet(actor) && a_ref->Get3D()) {
					found.emplace_back(a_ref);
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
			for (const auto& ref : found) {
				const auto local = ref->GetFormID();
				const auto actor = ref->As<RE::Actor>();
				Physics    physics;
				const auto bones = BodyOf(actor, physics);
				if (!bones) {
					continue;
				}
				const auto root = ReadBone(bones->front());
				if (!root) {
					continue;
				}
				const bool watched = std::ranges::any_of(watches, [&](const Watch& a_watch) { return a_watch.local == local; });
				looks.push_back({ .local = local, .root = root->pose.pose, .near = local == held || BodyShare::Near(us, root->pose.pose.position), .busy = watched || !NameOf(local) });
			}
			for (const auto local : knocks.Scan(looks, a_now)) {
				const auto actor = LookupActor(local);
				Physics    physics;
				const auto bones = BodyOf(actor, physics);
				const auto reads = bones ? ReadAll(*bones) : std::nullopt;
				const auto name = NameOf(local);
				if (reads && name && SendRest(actor, *name, Protocol::BodyRestKind::kRest, *reads)) {
					++counts.knockRestsSent;
				}
			}
		}

		// ---- laying ours as a friend's lies ----

		enum class Laid : std::uint8_t
		{
			kDone,    // laid, or lies so already
			kNotYet,  // not loaded, not dead here long enough: waits
			kNever,   // not one body (another space, too far, another skeleton) or it can't be: dropped
		};

		Laid Lay(const Protocol::BodyRest& a_rest, Clock::time_point a_now)
		{
			const auto local = LocalOf(a_rest);
			if (local == 0) {
				return Protocol::IsSpawnRef(a_rest.refId) ? Laid::kNotYet : Laid::kNever;  // a spawn's link may come with its death
			}
			const auto actor = LookupActor(local);
			if (!actor) {
				return Laid::kNotYet;
			}
			if (local == OurHeld()) {
				++counts.held;
				return Laid::kNever;  // our player has it: theirs to say
			}
			Physics    physics;
			const auto bones = BodyOf(actor, physics);
			if (!bones) {
				ready.erase(local);
				return Laid::kNotYet;
			}
			// Dead here a second, with the same 3D: the death's fall and our own kill are over.
			const void* root = actor->Get3D();
			auto        it = ready.find(local);
			if (it == ready.end() || it->second.root != root) {
				if (ready.size() >= MAX_READY) {
					ready.clear();
				}
				ready[local] = { root, a_now };
				return Laid::kNotYet;
			}
			if (a_now - it->second.since < DEAD_FOR) {
				return Laid::kNotYet;
			}
			std::uint32_t cell = 0, worldspace = 0;
			SpaceOf(actor, cell, worldspace);
			if (cell != a_rest.cell || worldspace != a_rest.worldspace) {
				return Laid::kNever;
			}
			const auto reads = ReadAll(*bones);
			if (!reads) {
				return Laid::kNotYet;
			}
			const auto plan = BodyShare::PlanPlacement(PosesOf(*reads), a_rest);
			switch (plan.what) {
			case BodyShare::Placement::kAlready:
				++counts.already;
				knocks.Placed(local, a_now);
				return Laid::kDone;
			case BodyShare::Placement::kFar:
				++counts.far;
				Log(std::format("{:08X}'s rest from player {} is {:.0f} units from ours: not one body, left alone", a_rest.refId, a_rest.playerId, plan.apart));
				return Laid::kNever;
			case BodyShare::Placement::kNoRoot:
			case BodyShare::Placement::kBad:
				++counts.failed;
				Log(std::format("{:08X}'s rest from player {} can't be laid here ({})", a_rest.refId, a_rest.playerId,
					plan.what == BodyShare::Placement::kNoRoot ? "our corpse has no bone its root names" : "a pose that is not finite"));
				return Laid::kNever;
			case BodyShare::Placement::kMove:
				break;
			}
			for (const auto& target : plan.targets) {
				if (!Protocol::InWorld(target.position[0]) || !Protocol::InWorld(target.position[1]) || !Protocol::InWorld(target.position[2])) {
					++counts.failed;
					return Laid::kNever;
				}
			}
			// The first body alone first, and read back: where SetTransform put it must be where it was told (as the probes
			// checked), else it goes back and nothing else is moved.
			const auto& first = (*reads)[0];
			SetTo((*bones)[0], Written(first, plan.targets[0]));
			{
				const auto& b = (*bones)[0].body->m_transform.m_translation;
				const Vec3  landed{ b.x, b.y, b.z };  // the body's own place: Havok units
				const auto  want = BodyShare::Scale(plan.targets[0].position, RE::BS_TO_HK_SCALE);
				if (!BodyShare::Finite(landed) || BodyShare::Distance(landed, want) > 0.01f * std::max(1.0f, BodyShare::Length(want))) {
					SetTo((*bones)[0], first.raw);
					++counts.failed;
					Log(std::format("{:08X}: its first bone body did not land where it was told; put back, nothing moved", a_rest.refId));
					return Laid::kNever;
				}
			}
			bool setAll = true;
			for (std::size_t i = 1; i < bones->size(); ++i) {
				setAll = SetTo((*bones)[i], Written((*reads)[i], plan.targets[i])) && setAll;
			}
			if (!setAll) {
				// Half a pose pulls the ragdoll's joints apart: every body goes back where it was.
				for (std::size_t i = 0; i < bones->size(); ++i) {
					SetTo((*bones)[i], (*reads)[i].raw);
				}
				++counts.failed;
				Log(std::format("{:08X}: a bone body refused its place; all put back, nothing moved", a_rest.refId));
				return Laid::kNever;
			}
			for (const auto& bone : *bones) {
				const auto id = IdOf(bone.id);
				physics.np->SetBodyVelocity(id, RE::hkVector4f{}, RE::hkVector4f{});
				physics.np->ActivateBody(id);
			}
			++counts.laid;
			counts.rigid += plan.rigid ? 1 : 0;
			knocks.Placed(local, a_now);
			Log(std::format("{:08X} laid as player {}'s {} has it: {:.0f} units and {:.2f} rad from ours, {} bones ({} named{})", a_rest.refId, a_rest.playerId,
				a_rest.kind == Protocol::BodyRestKind::kDeath ? "fall" : "move", plan.apart, plan.turn, bones->size(), plan.named,
				plan.rigid ? "; not our skeleton's pose, moved rigidly" : ""));
			return Laid::kDone;
		}

		void LayWaiting(Clock::time_point a_now)
		{
			for (const auto ref : receiver.Refs()) {
				const auto rest = receiver.Find(ref);
				if (!rest) {
					continue;
				}
				const auto copy = *rest;
				if (Lay(copy, a_now) != Laid::kNotYet) {
					receiver.Erase(ref);
				}
			}
		}
	}

	void Frame(bool a_welcomed)
	{
		std::scoped_lock l{ lock };
		if (!a_welcomed) {
			watches.clear();
			hits.clear();
			return;
		}
		if (Hud::LoadingScreenUp() || !WorldSync::InWorld()) {
			return;
		}
		MainThread::Assert("BodyMoves::Frame");
		const auto now = Clock::now();
		for (const auto local : hits) {
			knocks.Hit(local, now);
		}
		hits.clear();
		if (now >= nextWatch) {
			nextWatch = now + WATCH_EVERY;
			WatchDeaths(now);
		}
		if (now < nextScan) {
			return;
		}
		nextScan = now + SCAN_EVERY;
		LayWaiting(now);
		ScanKnocks(now);
	}

	std::vector<std::vector<std::uint8_t>> TakeOutgoing()
	{
		std::scoped_lock l{ lock };
		return std::exchange(outgoing, {});
	}

	void WatchDeath(std::uint32_t a_local, std::uint32_t a_id)
	{
		std::scoped_lock l{ lock };
		if (a_local == 0 || a_id == 0) {
			return;
		}
		if (Protocol::IsSpawnRef(a_id)) {
			links.Add(a_id, a_local, Spawns::BaseOf(a_id));
			if (!links.Find(a_id)) {
				return;  // no base known: the others could not tell this corpse from a later spawn's
			}
		}
		std::erase_if(watches, [&](const Watch& a_watch) { return a_watch.local == a_local; });
		if (watches.size() >= MAX_WATCHES) {
			++counts.watchesLost;
			return;
		}
		watches.push_back({ a_local, a_id, BodyShare::RestWatch{ Clock::now(), BodyShare::DEATH_FALL } });
		knocks.Forget(a_local);
	}

	void Link(std::uint32_t a_id, std::uint32_t a_local, std::uint32_t a_base)
	{
		std::scoped_lock l{ lock };
		links.Add(a_id, a_local, a_base);
	}

	void OnHeld(const Protocol::BodyHold&)
	{
		std::scoped_lock l{ lock };
		++counts.holdsHeard;  // a friend's live drag: drawn by a later change
	}

	void OnRested(const Protocol::BodyRest& a_rest)
	{
		std::scoped_lock l{ lock };
		++counts.restsHeard;
		switch (receiver.Hear(a_rest)) {
		case BodyShare::Receiver::Heard::kLetGo:
			++counts.letGosHeard;  // its rest follows
			return;
		case BodyShare::Receiver::Heard::kAfterHand:
			++counts.afterHand;
			return;
		case BodyShare::Receiver::Heard::kTaken:
			break;
		}
		// A death we still hold (not loaded here yet, or being judged) kills our copy where theirs lies.
		if (!Protocol::IsSpawnRef(a_rest.refId)) {
			WorldSync::OnCorpseRest(a_rest.refId, a_rest.position[0], a_rest.position[1], a_rest.position[2]);
		}
		nextScan = {};  // tried at the next frame
	}

	void OnHit(std::uint32_t a_local)
	{
		std::scoped_lock l{ lock };
		if (hits.size() < 64) {
			hits.push_back(a_local);
		}
	}

	void OnPlayerLeft(std::uint32_t)
	{
		// Their rests waiting still say how their game left each body: laid as they come.
	}

	void Forget(std::uint32_t a_id)
	{
		std::scoped_lock l{ lock };
		receiver.Forget(a_id);
		if (Protocol::IsSpawnRef(a_id)) {
			if (const auto link = links.Find(a_id)) {
				std::erase_if(watches, [&](const Watch& a_watch) { return a_watch.local == link->local; });
			}
			links.Forget(a_id);
		} else {
			std::erase_if(watches, [&](const Watch& a_watch) { return a_watch.local == a_id; });
		}
	}

	void Reset()
	{
		std::scoped_lock l{ lock };
		outgoing.clear();
		receiver.Clear();
		links.Clear();
		knocks.Clear();
		hits.clear();
		watches.clear();
		ready.clear();
		nextScan = {};
		nextWatch = {};
	}

	std::string Status()
	{
		std::scoped_lock l{ lock };
		const auto& c = counts;
		return std::format("bodyRests={}/{} bodyKnocks={} bodyPosed={}/{}/{} bodyFar={} bodyWaiting={} bodyWatches={} bodyLost={} bodyLinks={} bodyHolds={} bodyLetGos={} bodyAfterHand={} bodyHeld={} bodyRigid={} bodyNotDynamic={} bodyLeftOut={}",
			c.deathRestsSent, c.restsHeard, c.knockRestsSent, c.laid, c.already, c.failed, c.far, receiver.Waiting(), watches.size(), c.watchesLost, links.Size(), c.holdsHeard,
			c.letGosHeard, c.afterHand, c.held, c.rigid, c.notDynamic, c.leftOut);
	}
}
