#include "game/BodyProbes.h"

#include "MainThread.h"
#include "game/BodyProbe.h"
#include "game/EffectTasks.h"
#include "game/HavokNan.h"
#include "game/Hud.h"
#include "game/Puppets.h"
#include "game/SessionDeaths.h"

#include <chrono>
#include <cstring>
#include <format>
#include <numbers>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace BodyProbes
{
	namespace
	{
		using namespace std::literals;
		using Clock = std::chrono::steady_clock;
		using BodyProbe::Vec3;

		constexpr std::size_t MAX_BONES_LISTED = 40;
		constexpr std::size_t MAX_WATCHED = 16;
		constexpr std::size_t MAX_BLASTS_KEPT = 32;

		// ---- guarded reads: engine memory whose layout the probes are finding out ----

		bool CopyGuarded(const void* a_from, void* a_to, std::size_t a_bytes)
		{
			__try {
				std::memcpy(a_to, a_from, a_bytes);
				return true;
			} __except (1) {
				return false;
			}
		}

		template <std::size_t N>
		std::optional<std::array<std::uint32_t, N>> ReadWords(const void* a_at)
		{
			std::array<std::uint32_t, N> words{};
			if (!a_at || !CopyGuarded(a_at, words.data(), sizeof(words))) {
				return std::nullopt;
			}
			return words;
		}

		void Log(const std::string& a_line)
		{
			REX::INFO("BodyProbes: {}", a_line);
		}

		std::string Done(std::string a_out)
		{
			Log(a_out);
			return a_out;
		}

		Vec3 V(const RE::NiPoint3& a_p) { return { a_p.x, a_p.y, a_p.z }; }

		std::string P(const Vec3& a_v) { return std::format("({:.1f},{:.1f},{:.1f})", a_v[0], a_v[1], a_v[2]); }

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

		RE::hknpMotionId MotionOf(std::uint32_t a_raw)
		{
			RE::hknpMotionId id{};
			std::memcpy(&id, &a_raw, sizeof(a_raw));
			return id;
		}

		// ---- a reference's bones ----

		struct Bone
		{
			RE::NiAVObject*            node = nullptr;
			RE::bhkNPCollisionObject*  collision = nullptr;
			std::string_view           name;
			std::uint32_t              id = BodyProbe::NO_BODY;
			const RE::hknpBody*        body = nullptr;
		};

		// Every node under a_root that has a physics body, depth first, first child first (a walk of at most
		// HavokNan::NODE_LIMIT nodes).
		std::vector<Bone> BonesOf(RE::NiAVObject* a_root)
		{
			std::vector<Bone>            out;
			std::vector<RE::NiAVObject*> stack;
			if (a_root) {
				stack.push_back(a_root);
			}
			std::size_t walked = 0;
			while (!stack.empty() && walked++ < HavokNan::NODE_LIMIT) {
				const auto node = stack.back();
				stack.pop_back();
				const auto object = node->collisionObject.get();
				if (const auto collision = object ? object->IsbhkNPCollisionObject() : nullptr) {
					RE::hknpBodyId id{};
					collision->GetBodyId(id);
					const char* name = node->name.c_str();
					out.push_back({ node, collision, name ? std::string_view{ name } : std::string_view{}, Raw(id), collision->GetBody() });
				}
				if (const auto parent = node->IsNode()) {
					for (auto i = parent->children.size(); i > 0; --i) {
						if (const auto child = parent->children[static_cast<std::uint32_t>(i - 1)].get()) {
							stack.push_back(child);
						}
					}
				}
			}
			return out;
		}

		Vec3 BodyPosition(const RE::hknpBody* a_body)
		{
			const auto& t = a_body->m_transform.m_translation;
			return BodyProbe::Scale(Vec3{ t.x, t.y, t.z }, RE::HK_TO_BS_SCALE);
		}

		std::uint32_t FlagsOf(const RE::hknpBody* a_body)
		{
			std::uint32_t flags = 0;
			std::memcpy(&flags, &a_body->m_flags, sizeof(flags));
			return flags;
		}

		std::uint32_t MotionIdOf(const RE::hknpBody* a_body)
		{
			std::uint32_t motion = 0;
			std::memcpy(&motion, &a_body->m_motionId, sizeof(motion));
			return motion;
		}

		RE::NiPointer<RE::TESObjectREFR> Lookup(std::uint32_t a_id)
		{
			return RE::NiPointer<RE::TESObjectREFR>{ RE::TESForm::GetFormByID<RE::TESObjectREFR>(a_id) };
		}

		std::int32_t LifeState(RE::Actor* a_actor)
		{
			return static_cast<std::int32_t>(static_cast<RE::ActorState&>(*a_actor).lifeState);
		}

		bool Loading()
		{
			return Hud::LoadingScreenUp();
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

		// A corpse a probe may move or steer: dead in our game (not dying, not one that gets up), loaded, in an attached cell
		// with a physics world, not our player or a stand-in, and not what our player holds. The reason when not.
		std::optional<std::string> WhyNotMovable(RE::TESObjectREFR* a_ref)
		{
			const auto actor = a_ref ? a_ref->As<RE::Actor>() : nullptr;
			if (!actor) {
				return "not an actor";
			}
			if (actor->IsPlayerRef() || Puppets::IsPuppet(actor)) {
				return "our player or a stand-in";
			}
			if (a_ref->IsDisabled() || a_ref->IsDeleted()) {
				return "disabled or deleted";
			}
			if (!actor->IsDead(false) || LifeState(actor) != SessionDeaths::LIFE_DEAD) {
				return std::format("not dead here (lifeState={})", LifeState(actor));
			}
			const auto cell = a_ref->GetParentCell();
			if (!a_ref->Get3D() || !cell || !cell->IsAttached()) {
				return "no 3D or its cell is not attached";
			}
			if (!PhysicsOf(a_ref).np) {
				return "no physics world";
			}
			if (Loading()) {
				return "a loading screen is up";
			}
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (player && player->grabbedObject.get().get() == a_ref) {
				return "our player holds it";
			}
			return std::nullopt;
		}

		// ---- grab ----

		std::string Grab()
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (!player) {
				return "error: no player";
			}
			const auto ref = player->grabbedObject.get();
			const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
			const auto base = ref ? ref->GetObjectReference() : nullptr;
			std::string out = std::format("grabbed={:08X} formType={} actor={} dead={} lifeState={} grabType={} distance={:.1f} weight={:.1f} springs={}", ref ? ref->GetFormID() : 0,
				base ? static_cast<int>(base->GetFormType()) : -1, actor != nullptr, actor && actor->IsDead(false), actor ? LifeState(actor) : -1,
				static_cast<int>(player->grabType.get()), player->grabDistance, player->grabObjectWeight, player->grabSprings.size());
			const auto bones = ref ? BonesOf(ref->Get3D()) : std::vector<Bone>{};
			std::vector<std::uint32_t> ids;
			for (const auto& bone : bones) {
				ids.push_back(bone.id);
			}
			out += std::format(" bodies={}", bones.size());
			const auto expectedVtable = REL::Relocation<std::uintptr_t>{ RE::VTABLE::hknpBSMouseSpringAction[0] }.address();
			const auto eye = BodyProbe::Add(V(player->data.location), Vec3{ 0.0f, 0.0f, 120.0f });
			for (std::uint32_t i = 0; i < player->grabSprings.size() && i < 2; ++i) {
				const void* spring = player->grabSprings[i];
				const auto  words = ReadWords<BodyProbe::SPRING_BYTES / 4>(spring);
				if (!words) {
					out += std::format("; spring{} {} unreadable", i, spring);
					continue;
				}
				std::uintptr_t vtable = 0;
				std::memcpy(&vtable, words->data(), sizeof(vtable));
				out += std::format("; spring{} mouseSpring={}", i, vtable == expectedVtable);
				const auto body = (*words)[BodyProbe::SPRING_BODY_OFFSET / 4];
				const auto atBody = std::ranges::find(ids, body);
				out += std::format(" body+{:02X}=b{}", BodyProbe::SPRING_BODY_OFFSET, body);
				if (atBody != ids.end()) {
					const auto& bone = bones[static_cast<std::size_t>(atBody - ids.begin())];
					out += std::format(" bone='{}' hash={:08X}", bone.name, BodyProbe::BoneHash(bone.name));
					if (bone.body) {
						out += std::format(" bonePos={}", P(BodyPosition(bone.body)));
					}
				}
				for (const auto& hit : BodyProbe::FindIds(*words, ids)) {
					if (hit.offset != BodyProbe::SPRING_BODY_OFFSET) {
						out += std::format(" alsoId+{:02X}='{}'", hit.offset, bones[hit.index].name);
					}
				}
				for (const auto& point : BodyProbe::FindPoints(*words, eye, RE::HK_TO_BS_SCALE, 600.0f)) {
					out += std::format(" point+{:02X}={}", point.offset, P(point.point));
				}
				std::array<float, 5> tail{};
				std::memcpy(tail.data(), words->data() + 0xC0 / 4, sizeof(tail));
				out += std::format(" floatsC0=[{:.3f} {:.3f} {:.3f} {:.3f} {:.3f}] words={}", tail[0], tail[1], tail[2], tail[3], tail[4], BodyProbe::HexWords(*words));
			}
			out += std::format(" player={} eye={}", P(V(player->data.location)), P(eye));
			return Done(out);
		}

		// ---- probe ----

		std::string MotionDump(const Physics& a_physics, const RE::hknpBody* a_body)
		{
			if (!a_physics.np || !a_body) {
				return "motion=none";
			}
			const auto motion = a_physics.np->AccessMotion(MotionOf(MotionIdOf(a_body)));
			const auto words = ReadWords<BodyProbe::MOTION_BYTES / 4>(motion);
			return words ? std::format("motion{}=[{}]", MotionIdOf(a_body), BodyProbe::HexWords(*words)) : std::format("motion{} unreadable", MotionIdOf(a_body));
		}

		std::string Probe(std::span<const std::string_view> a_args)
		{
			const auto id = a_args.empty() ? std::nullopt : BodyProbe::ParseRef(a_args[0]);
			if (!id) {
				return "error: usage: bodies probe <refHex> [bone]";
			}
			const auto ref = Lookup(*id);
			if (!ref) {
				return "error: no such reference";
			}
			const auto actor = ref->As<RE::Actor>();
			const auto cell = ref->GetParentCell();
			const auto root = ref->Get3D();
			const auto physics = PhysicsOf(ref.get());
			std::string out = std::format("ref={:08X} actor={} dead={} lifeState={} disabled={} deleted={} loc={} 3d={} cellAttached={} world={}", *id, actor != nullptr,
				actor && actor->IsDead(false), actor ? LifeState(actor) : -1, ref->IsDisabled(), ref->IsDeleted(), P(V(ref->data.location)), root != nullptr,
				cell && cell->IsAttached(), physics.np != nullptr);
			if (root) {
				out += std::format(" root={}", P(V(root->world.translate)));
			}
			const auto process = actor ? actor->currentProcess : nullptr;
			const auto middle = process ? process->middleHigh : nullptr;
			const auto controller = middle ? middle->charController.get() : nullptr;
			out += controller ? std::format(" charFlags={:08X} followRagdoll={}", controller->flags, (controller->flags & 0x1000) != 0) : " charController=none";
			if (const auto extra = ref->extraList ? ref->extraList->GetByType<RE::ExtraRagDolldata>() : nullptr; extra && extra->ragDollData) {
				const auto data = extra->ragDollData;
				out += std::format(" ragdollData bones={} bip01Rot={}", data->boneCount, P(V(data->bip01Rot)));
				for (std::uint32_t i = 0; i < data->boneCount && i < 6 && data->boneArray; ++i) {
					const auto& bone = data->boneArray[i];
					out += std::format(" [{} {} {}]", static_cast<int>(bone.boneID), P(V(bone.bonePos)), P(V(bone.boneRot)));
				}
			} else {
				out += " ragdollData=none";
			}
			const auto bones = BonesOf(root);
			int dynamic = 0, keyframed = 0, statics = 0, active = 0, added = 0;
			std::string list;
			const Bone* asked = nullptr;
			for (std::size_t i = 0; i < bones.size(); ++i) {
				const auto& bone = bones[i];
				const bool  in = physics.world && bone.id != BodyProbe::NO_BODY && physics.world->IsBodyAdded(IdOf(bone.id));
				added += in;
				if (!bone.body) {
					list += std::format("; #{} '{}' b{} no body", i, bone.name, bone.id);
					continue;
				}
				const auto flags = FlagsOf(bone.body);
				const auto kind = BodyProbe::MotionKind(flags);
				dynamic += kind == "dynamic";
				keyframed += kind == "keyframed";
				statics += kind == "static";
				active += BodyProbe::Active(flags);
				if (!asked && a_args.size() > 1 && BodyProbe::BoneMatches(bone.name, a_args[1])) {
					asked = &bone;
				}
				if (i < MAX_BONES_LISTED) {
					const auto at = BodyPosition(bone.body);
					list += std::format("; #{} '{}' {:08X} b{} m{} {}{}{} at={} gap={:.1f}", i, bone.name, BodyProbe::BoneHash(bone.name), bone.id, MotionIdOf(bone.body), kind,
						BodyProbe::Active(flags) ? ",active" : "", in ? "" : ",notInWorld", P(at), BodyProbe::Length(BodyProbe::Sub(at, V(bone.node->world.translate))));
				}
			}
			out += std::format(" bodies={} dynamic={} keyframed={} static={} active={} added={}", bones.size(), dynamic, keyframed, statics, active, added);
			// What units the engine's own transform read is in (mode a of `move` goes by it).
			if (!bones.empty() && bones.front().body) {
				alignas(16) RE::hkTransformf t{};
				std::array<float, 16>        f{};
				if (bones.front().collision->GetTransform(t)) {
					std::memcpy(f.data(), &t, sizeof(f));
					const auto& b = bones.front().body->m_transform.m_translation;
					const auto  units = BodyProbe::UnitsOf({ f[12], f[13], f[14] }, { b.x, b.y, b.z }, RE::HK_TO_BS_SCALE);
					out += std::format(" getTransformUnits={}", units == BodyProbe::Units::kHavok ? "havok" : (units == BodyProbe::Units::kGame ? "game" : "unknown"));
				}
			}
			const auto dumped = asked ? asked : (bones.empty() ? nullptr : &bones.front());
			if (dumped) {
				out += std::format(" dump='{}' {}", dumped->name, MotionDump(physics, dumped->body));
			}
			return Done(out + list);
		}

		// ---- move ----

		// Corpses `move ... c` turned off, for `enable`, and when. One left off is turned on again by Frame after TURNED_OFF_MAX:
		// a save made meanwhile (an autosave at a door) would keep the corpse turned off for good.
		std::unordered_map<std::uint32_t, Clock::time_point> turnedOff;
		constexpr auto                                         TURNED_OFF_MAX = 10s;

		std::string MoveBodies(RE::TESObjectREFR* a_ref, const BodyProbe::MoveArgs& a_args, const Physics& a_physics)
		{
			const auto bones = BonesOf(a_ref->Get3D());
			if (bones.empty()) {
				return "error: no bone bodies";
			}
			struct Planned
			{
				const Bone*           bone;
				std::array<float, 16> was;
				std::array<float, 16> next;
			};
			std::vector<Planned> plan;
			std::optional<BodyProbe::Units> units;
			const auto rootAt = V(a_ref->Get3D()->world.translate);
			for (const auto& bone : bones) {
				if (!bone.body || bone.id == BodyProbe::NO_BODY || !a_physics.world->IsBodyAdded(IdOf(bone.id))) {
					return std::format("error: bone '{}' has no body in the world: nothing moved", bone.name);
				}
				alignas(16) RE::hkTransformf t{};
				if (!bone.collision->GetTransform(t)) {
					return std::format("error: bone '{}': its transform can't be read: nothing moved", bone.name);
				}
				std::array<float, 16> f{};
				std::memcpy(f.data(), &t, sizeof(f));
				const auto& b = bone.body->m_transform.m_translation;
				const auto  u = BodyProbe::UnitsOf({ f[12], f[13], f[14] }, { b.x, b.y, b.z }, RE::HK_TO_BS_SCALE);
				if (u == BodyProbe::Units::kUnknown || (units && *units != u)) {
					return std::format("error: bone '{}': its transform's units are not known: nothing moved", bone.name);
				}
				units = u;
				const float          scale = u == BodyProbe::Units::kHavok ? RE::BS_TO_HK_SCALE : 1.0f;
				BodyProbe::BodyPose  pose{ { { Vec3{ f[0], f[1], f[2] }, Vec3{ f[4], f[5], f[6] }, Vec3{ f[8], f[9], f[10] } } }, { f[12], f[13], f[14] } };
				const auto           moved = BodyProbe::RigidMove(pose, BodyProbe::Scale(rootAt, scale), a_args.yawDegrees * std::numbers::pi_v<float> / 180.0f,
										BodyProbe::Scale(a_args.delta, scale));
				if (!BodyProbe::Finite(moved)) {
					return "error: the moved pose is not finite: nothing moved";
				}
				auto next = f;
				for (std::size_t c = 0; c < 3; ++c) {
					next[c * 4 + 0] = moved.rotation.cols[c][0];
					next[c * 4 + 1] = moved.rotation.cols[c][1];
					next[c * 4 + 2] = moved.rotation.cols[c][2];
				}
				next[12] = moved.position[0];
				next[13] = moved.position[1];
				next[14] = moved.position[2];
				plan.push_back({ &bone, f, next });
			}
			const auto before = bones.front().body ? BodyPosition(bones.front().body) : Vec3{};
			const auto setTo = [](const Planned& a_step, const std::array<float, 16>& a_f) {
				alignas(16) RE::hkTransformf t{};
				std::memcpy(&t, a_f.data(), sizeof(a_f));
				return a_step.bone->collision->SetTransform(t);
			};
			// The first body alone first: SetTransform may take other units than GetTransform gave (not known before the rig),
			// and a whole ragdoll put 70 times as far away would leave the world's broadphase. That body's own place (Havok
			// units) must be where it was meant to go, else it is put back and nothing else is moved.
			{
				const auto& first = plan.front();
				setTo(first, first.next);
				const auto& b = first.bone->body->m_transform.m_translation;
				const Vec3  meant{ first.next[12], first.next[13], first.next[14] };
				if (!BodyProbe::PlacedAsMeant({ b.x, b.y, b.z }, meant, *units, RE::BS_TO_HK_SCALE)) {
					const Vec3 landed{ b.x, b.y, b.z };
					setTo(first, first.was);
					return std::format("error: bone '{}' did not land where SetTransform was told, or not at once (its body at {} in Havok units, told {} in {} units): put back, nothing moved",
						first.bone->name, P(landed), P(meant), units == BodyProbe::Units::kHavok ? "havok" : "game");
				}
			}
			int set = 0;
			for (std::size_t i = 0; i < plan.size(); ++i) {
				const auto& step = plan[i];
				set += (i == 0 || setTo(step, step.next)) ? 1 : 0;
				const auto id = IdOf(step.bone->id);
				a_physics.np->SetBodyVelocity(id, RE::hkVector4f{}, RE::hkVector4f{});
				a_physics.np->ActivateBody(id);
			}
			const auto after = bones.front().body ? BodyPosition(bones.front().body) : Vec3{};
			return std::format("moved {:08X} by {} yaw={:.1f} (mode a: {} bodies, SetTransform true for {}, units={}, velocities zeroed): first bone '{}' {} -> {}; ref loc={} (read again after a "
							   "second: the reference follows the ragdoll on the next steps, if it does)",
				a_ref->GetFormID(), P(a_args.delta), a_args.yawDegrees, plan.size(), set, units == BodyProbe::Units::kHavok ? "havok" : "game", bones.front().name, P(before), P(after),
				P(V(a_ref->data.location)));
		}

		std::string Move(std::span<const std::string_view> a_args)
		{
			std::string error;
			const auto  args = BodyProbe::ParseMove(a_args, error);
			if (!args) {
				return "error: " + error;
			}
			const auto ref = Lookup(args->ref);
			if (!ref) {
				return "error: no such reference";
			}
			if (const auto why = WhyNotMovable(ref.get())) {
				return "error: not moved: " + *why;
			}
			const auto physics = PhysicsOf(ref.get());
			const auto to = BodyProbe::Add(V(ref->data.location), args->delta);
			switch (args->mode) {
			case BodyProbe::MoveMode::kBodies:
				return Done(MoveBodies(ref.get(), *args, physics));
			case BodyProbe::MoveMode::kSetPos:
				// What WorldSync::PlaceCorpse does after a kill.
				for (std::size_t i = 0; i < 3; ++i) {
					RE::Console::ExecuteCommand(std::format("{:08X}.setpos {} {:.1f}", args->ref, "xyz"[i], to[i]).c_str());
				}
				return Done(std::format("moved {:08X} by {} (mode b: three console setpos to {}; the yaw is not used): read its bones again after a second", args->ref, P(args->delta), P(to)));
			case BodyProbe::MoveMode::kRagdollData:
				{
					const auto extra = ref->extraList ? ref->extraList->GetByType<RE::ExtraRagDolldata>() : nullptr;
					const auto data = extra ? extra->ragDollData : nullptr;
					if (!data || !data->boneArray || data->boneCount == 0) {
						return "error: not moved: it has no saved pose (ExtraRagDollData: a corpse gets one when it is saved or unloaded)";
					}
					// Its bones' places: in the world when they lie by the reference (then moved with it), else relative to
					// something and left as they are.
					bool world = true;
					for (std::uint32_t i = 0; i < data->boneCount; ++i) {
						world = world && BodyProbe::Length(BodyProbe::Sub(V(data->boneArray[i].bonePos), V(ref->data.location))) < 2000.0f;
					}
					EffectTasks::Retire(ref.get());  // an actor's effects go with its AI process, which a Disable deletes (EffectTask.h)
					ref->Disable();
					turnedOff[args->ref] = Clock::now();
					if (world) {
						for (std::uint32_t i = 0; i < data->boneCount; ++i) {
							auto& p = data->boneArray[i].bonePos;
							p.x += args->delta[0];
							p.y += args->delta[1];
							p.z += args->delta[2];
						}
					}
					ref->SetLocationOnReference({ to[0], to[1], to[2] });
					return Done(std::format("moved {:08X} by {} (mode c: turned off, its place and {} saved bones {}): `bodies enable {:08X}` in a second turns it on again (else it is turned on in 10 s)", args->ref, P(args->delta),
						data->boneCount, world ? "moved with it (they lie in the world)" : "left (not in the world's frame)", args->ref));
				}
			}
			return "error: no such mode";
		}

		std::string TurnOn(std::uint32_t a_id, std::string_view a_why);

		std::string Enable(std::span<const std::string_view> a_args)
		{
			const auto id = a_args.empty() ? std::nullopt : BodyProbe::ParseRef(a_args[0]);
			if (!id) {
				return "error: usage: bodies enable <refHex>";
			}
			if (!turnedOff.contains(*id)) {
				return "error: `bodies move ... c` did not turn that one off";
			}
			return TurnOn(*id, "");
		}

		std::string TurnOn(std::uint32_t a_id, std::string_view a_why)
		{
			const auto ref = Lookup(a_id);
			turnedOff.erase(a_id);
			if (!ref || ref->IsDeleted() || !ref->IsDisabled()) {
				return Done(std::format("error: {:08X} is gone or already on{}", a_id, a_why));
			}
			ref->Enable(false);
			return Done(std::format("{:08X} turned on again{}: probe its bones in a second (the engine rebuilds it from its saved pose, if it does)", a_id, a_why));
		}

		// The corpses `move ... c` turned off that no `bodies enable` turned on in time (never under a loading screen).
		void TurnedOffFrame()
		{
			if (turnedOff.empty() || Loading()) {
				return;
			}
			const auto                 now = Clock::now();
			std::vector<std::uint32_t> due;
			for (const auto& [id, at] : turnedOff) {
				if (now - at >= TURNED_OFF_MAX) {
					due.push_back(id);
				}
			}
			for (const auto id : due) {
				(void)TurnOn(id, " (no `bodies enable` in 10 s)");
			}
		}

		// ---- letgo: the engine's own end of the grab ----

		std::string LetGo()
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (!player) {
				return "error: no player";
			}
			if (static_cast<int>(player->grabType.get()) == 0) {
				return "error: our player holds nothing";
			}
			// The numbers spelled out for tools/addrcheck.ps1, which reads REL::ID(<digits>).
			static_assert(BodyProbe::GRAB_END_IF_HELD_ID == 2233045 && BodyProbe::GRAB_END_ID == 2233050);
			const auto at = REL::ID(2233045).address();
			const auto end = REL::ID(2233050).address();
			std::array<std::uint8_t, BodyProbe::END_IF_HELD_LENGTH> bytes{};
			if (!CopyGuarded(reinterpret_cast<const void*>(at), bytes.data(), bytes.size()) || BodyProbe::EndIfHeldTarget(bytes, at) != end) {
				return "error: the let-go's code is not 1.11.240's (its test or its jump to the grab's end): not called";
			}
			const auto held = player->grabbedObject.get();
			const auto id = held ? held->GetFormID() : 0;
			using func_t = void(RE::PlayerCharacter*);
			REL::Relocation<func_t> endIfHeld{ at };
			endIfHeld(player);
			const auto after = player->grabbedObject.get();
			return Done(std::format("let go of {:08X} (the engine's end of the grab): grabbed={:08X} grabType={} springs={}", id, after ? after->GetFormID() : 0,
				static_cast<int>(player->grabType.get()), player->grabSprings.size()));
		}

		// ---- drive: one bone body steered by its velocity, frame by frame ----

		struct Drive
		{
			std::uint32_t                    ref = 0;
			std::uint32_t                    boneHash = 0;
			std::string                      boneName;
			bool                             toPoint = false;
			Vec3                             value{};
			int                              framesLeft = 0;
			int                              frame = 0;
			const RE::NiAVObject*            root = nullptr;  // compared only, never used: the 3D must stay the same
			std::optional<std::size_t>       velocityOffset;  // where the body's motion keeps its linear velocity
			Vec3                             start{}, lastSet{};
			int                              stuck = 0, checked = 0;
			Clock::time_point                last{};
		};
		std::optional<Drive> drive;

		std::optional<Vec3> MotionVector(const Physics& a_physics, const RE::hknpBody* a_body, std::size_t a_offset)
		{
			const auto motion = a_physics.np->AccessMotion(MotionOf(MotionIdOf(a_body)));
			const auto words = ReadWords<BodyProbe::MOTION_BYTES / 4>(motion);
			if (!words || a_offset + 12 > BodyProbe::MOTION_BYTES) {
				return std::nullopt;
			}
			const auto w = a_offset / 4;
			return BodyProbe::Scale(Vec3{ BodyProbe::WordFloat((*words)[w]), BodyProbe::WordFloat((*words)[w + 1]), BodyProbe::WordFloat((*words)[w + 2]) }, RE::HK_TO_BS_SCALE);
		}

		void SetVelocity(const Physics& a_physics, std::uint32_t a_id, const Vec3& a_v)
		{
			const auto           id = IdOf(a_id);
			const RE::hkVector4f v{ a_v[0] * RE::BS_TO_HK_SCALE, a_v[1] * RE::BS_TO_HK_SCALE, a_v[2] * RE::BS_TO_HK_SCALE, 0.0f };
			a_physics.np->SetBodyLinearVelocity(id, v);
			a_physics.np->ActivateBody(id);
		}

		const Bone* FindBone(const std::vector<Bone>& a_bones, std::uint32_t a_hash)
		{
			for (const auto& bone : a_bones) {
				if (BodyProbe::BoneHash(bone.name) == a_hash && bone.body) {
					return &bone;
				}
			}
			return nullptr;
		}

		std::string EndDrive(const std::string& a_why)
		{
			if (!drive) {
				return "no drive";
			}
			const auto  d = *drive;
			drive.reset();
			std::string out = std::format("drive of {:08X} '{}' ended after {} frame(s): {}; the velocity set was still there at the next frame {} of {} times", d.ref, d.boneName, d.frame, a_why,
				d.stuck, d.checked);
			const auto ref = Lookup(d.ref);
			const auto bones = ref ? BonesOf(ref->Get3D()) : std::vector<Bone>{};
			if (const auto bone = FindBone(bones, d.boneHash)) {
				const auto at = BodyPosition(bone->body);
				out += std::format("; the bone went {} -> {} ({:.1f} units)", P(d.start), P(at), BodyProbe::Length(BodyProbe::Sub(at, d.start)));
				if (d.toPoint) {
					out += std::format(", {:.1f} from the point", BodyProbe::Length(BodyProbe::Sub(at, d.value)));
				}
				if (ref->Get3D()) {
					out += std::format("; root={} ref loc={}", P(V(ref->Get3D()->world.translate)), P(V(ref->data.location)));
				}
			}
			return Done(out);
		}

		std::string StartDrive(std::span<const std::string_view> a_args)
		{
			if (a_args.size() == 1 && a_args[0] == "stop") {
				return EndDrive("stopped (drive stop)");
			}
			std::string error;
			const auto  args = BodyProbe::ParseDrive(a_args, error);
			if (!args) {
				return "error: " + error;
			}
			if (drive) {
				EndDrive("another drive began");
			}
			const auto ref = Lookup(args->ref);
			if (!ref) {
				return "error: no such reference";
			}
			if (const auto why = WhyNotMovable(ref.get())) {
				return "error: not driven: " + *why;
			}
			const auto physics = PhysicsOf(ref.get());
			const auto bones = BonesOf(ref->Get3D());
			const Bone* bone = nullptr;
			for (const auto& b : bones) {
				if (b.body && BodyProbe::BoneMatches(b.name, args->bone)) {
					bone = &b;
					break;
				}
			}
			if (!bone || !physics.world->IsBodyAdded(IdOf(bone->id))) {
				return std::format("error: no bone body like '{}' in the world", args->bone);
			}
			Drive d{ .ref = args->ref, .boneHash = BodyProbe::BoneHash(bone->name), .boneName = std::string{ bone->name }, .toPoint = args->toPoint, .value = args->value,
				.framesLeft = args->frames, .root = ref->Get3D() };
			d.start = BodyPosition(bone->body);
			// Where the motion keeps the velocity: the motion read before and after a known one is set.
			const auto v = d.toPoint ? BodyProbe::SteerVelocity(d.start, d.value) : d.value;
			const auto motion = physics.np->AccessMotion(MotionOf(MotionIdOf(bone->body)));
			const auto before = ReadWords<BodyProbe::MOTION_BYTES / 4>(motion);
			SetVelocity(physics, bone->id, v);
			d.lastSet = v;
			const auto after = ReadWords<BodyProbe::MOTION_BYTES / 4>(motion);
			std::string found;
			if (after) {
				const auto vHk = BodyProbe::Scale(v, RE::BS_TO_HK_SCALE);
				for (const auto offset : BodyProbe::FindVector(*after, vHk, 1.0e-3f + 1.0e-3f * BodyProbe::Length(vHk))) {
					found += std::format(" +{:02X}", offset);
					if (!d.velocityOffset) {
						d.velocityOffset = offset;
					}
				}
			}
			d.last = Clock::now();
			drive = d;
			return Done(std::format("driving {:08X} bone '{}' ({:08X}, b{}, {}) {} {} for {} frame(s) from {}: first velocity {}; the velocity found in its motion at{}; motion before=[{}] after=[{}]",
				d.ref, d.boneName, d.boneHash, bone->id, BodyProbe::MotionKind(FlagsOf(bone->body)), d.toPoint ? "to" : "at", P(d.value), d.framesLeft, P(d.start), P(v),
				found.empty() ? " no offset" : found, before ? BodyProbe::HexWords(*before) : "unreadable", after ? BodyProbe::HexWords(*after) : "unreadable"));
		}

		void DriveFrame()
		{
			auto& d = *drive;
			const auto ref = Lookup(d.ref);
			if (!ref) {
				EndDrive("the reference is gone");
				return;
			}
			if (ref->Get3D() != d.root) {
				EndDrive("its 3D changed");
				return;
			}
			if (const auto why = WhyNotMovable(ref.get())) {
				EndDrive(*why);
				return;
			}
			const auto physics = PhysicsOf(ref.get());
			const auto bones = BonesOf(ref->Get3D());
			const auto bone = FindBone(bones, d.boneHash);
			if (!bone || !physics.world->IsBodyAdded(IdOf(bone->id))) {
				EndDrive("the bone's body is gone");
				return;
			}
			const auto now = Clock::now();
			const auto here = BodyPosition(bone->body);
			// What the last physics step left of the velocity set a frame ago.
			std::string left = "unknown";
			if (d.velocityOffset) {
				if (const auto was = MotionVector(physics, bone->body, *d.velocityOffset)) {
					left = P(*was);
					++d.checked;
					const float set = BodyProbe::Length(d.lastSet);
					d.stuck += BodyProbe::Length(BodyProbe::Sub(*was, d.lastSet)) <= 0.2f * std::max(set, 1.0f) ? 1 : 0;
				}
			}
			const auto v = d.toPoint ? BodyProbe::SteerVelocity(here, d.value) : d.value;
			SetVelocity(physics, bone->id, v);
			++d.frame;
			Log(std::format("drive {:08X} frame {} dt={:.1f}ms at={} left={} set={} root={}{}", d.ref, d.frame, std::chrono::duration<float, std::milli>(now - d.last).count(), P(here), left, P(v),
				P(V(ref->Get3D()->world.translate)), d.toPoint ? std::format(" toPoint={:.1f}", BodyProbe::Length(BodyProbe::Sub(here, d.value))) : std::string{}));
			d.lastSet = v;
			d.last = now;
			if (--d.framesLeft <= 0) {
				// The last velocity stays with the body: a rest is no part of this probe, the physics settles it.
				EndDrive("its frames are done");
			}
		}

		// ---- watch: corpses knocked about (blasts, gunfire, bumps) ----

		struct Watched
		{
			std::uint32_t    ref = 0;
			BodyProbe::Track track;
			float            nearestPlayer = 1.0e9f;
			int              activeFrames = 0;
		};
		struct Blast
		{
			std::uint32_t ref = 0, base = 0;
			Vec3          at{};
			float         seenAt = 0.0f;
		};
		struct Watch
		{
			std::vector<Watched> corpses;
			std::vector<Blast>   blasts;
			std::set<std::uint32_t> blastIds;
			float                radius = 1500.0f, seconds = 10.0f;
			Clock::time_point    start{}, last{};
			int                  frame = 0;
		};
		std::optional<Watch> watch;

		// Where a corpse is: its first bone body (the ragdoll's), else its reference's place.
		std::optional<std::pair<Vec3, bool>> CorpseAt(RE::TESObjectREFR* a_ref)
		{
			const auto root = a_ref->Get3D();
			if (!root) {
				return std::nullopt;
			}
			for (const auto& bone : BonesOf(root)) {
				if (bone.body) {
					return std::pair{ BodyPosition(bone.body), BodyProbe::Active(FlagsOf(bone.body)) };
				}
			}
			return std::pair{ V(a_ref->data.location), false };
		}

		std::string EndWatch(const std::string& a_why)
		{
			if (!watch) {
				return "no watch";
			}
			const auto w = std::move(*watch);
			watch.reset();
			const float took = std::chrono::duration<float>(Clock::now() - w.start).count();
			std::string out = std::format("watch ended ({}) after {:.1f} s, {} frame(s): {} corpse(s), {} explosion(s)", a_why, took, w.frame, w.corpses.size(), w.blasts.size());
			for (const auto& c : w.corpses) {
				const auto& t = c.track;
				out += std::format("; {:08X} moved={:.1f} path={:.1f} peak={:.0f}u/s movedAt={} activeFrames={} nearestPlayer={:.0f} from={} to={}", c.ref, t.Moved(), t.Path(), t.Peak(),
					t.MovedAt() ? std::format("{:.2f}s", *t.MovedAt()) : "never"s, c.activeFrames, c.nearestPlayer, P(t.First()), P(t.Last()));
			}
			for (const auto& b : w.blasts) {
				out += std::format("; explosion {:08X} base={:08X} at={} seenAt={:.2f}s", b.ref, b.base, P(b.at), b.seenAt);
				for (const auto& c : w.corpses) {
					out += std::format(" d{:08X}={:.0f}", c.ref, BodyProbe::Length(BodyProbe::Sub(c.track.First(), b.at)));
				}
			}
			return Done(out);
		}

		std::string StartWatch(std::span<const std::string_view> a_args)
		{
			if (a_args.size() == 1 && a_args[0] == "stop") {
				return EndWatch("stopped (watch stop)");
			}
			if (a_args.size() == 1 && a_args[0] == "status") {
				return watch ? std::format("watching {} corpse(s) for {:.0f} s, {:.1f} s in", watch->corpses.size(), watch->seconds,
								   std::chrono::duration<float>(Clock::now() - watch->start).count())
							 : "no watch";
			}
			Watch w;
			if (!a_args.empty()) {
				const auto r = BodyProbe::ParseNumber(a_args[0], BodyProbe::MAX_WATCH_RADIUS);
				if (!r || *r < 100.0f) {
					return "error: usage: bodies watch [radius 100-4000] [seconds 1-60] | watch stop | watch status";
				}
				w.radius = *r;
			}
			if (a_args.size() > 1) {
				const auto s = BodyProbe::ParseNumber(a_args[1], BodyProbe::MAX_WATCH_SECONDS);
				if (!s || *s < 1.0f) {
					return "error: usage: bodies watch [radius 100-4000] [seconds 1-60] | watch stop | watch status";
				}
				w.seconds = *s;
			}
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto cell = player ? player->GetParentCell() : nullptr;
			if (!cell) {
				return "error: not in game";
			}
			if (watch) {
				EndWatch("another watch began");
			}
			cell->ForEachReferenceInRange(player->data.location, w.radius, [&](RE::TESObjectREFR* a_ref) {
				const auto actor = a_ref ? a_ref->As<RE::Actor>() : nullptr;
				if (actor && !actor->IsPlayerRef() && !Puppets::IsPuppet(actor) && actor->IsDead(false) && a_ref->Get3D() && w.corpses.size() < MAX_WATCHED) {
					w.corpses.push_back({ .ref = a_ref->GetFormID() });
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
			if (w.corpses.empty()) {
				return Done(std::format("error: no corpse within {:.0f} units", w.radius));
			}
			w.start = w.last = Clock::now();
			std::string list;
			for (auto& c : w.corpses) {
				list += std::format(" {:08X}", c.ref);
				if (const auto ref = Lookup(c.ref); ref) {
					if (const auto at = CorpseAt(ref.get())) {
						c.track.Sample(at->first, 0.0f, 0.0f);
					}
				}
			}
			watch = std::move(w);
			return Done(std::format("watching {} corpse(s) within {:.0f} units for {:.0f} s:{} (the explosions near them are noted; `bodies watch stop` ends it early)", watch->corpses.size(),
				watch->radius, watch->seconds, list));
		}

		void WatchFrame()
		{
			auto&      w = *watch;
			const auto now = Clock::now();
			const float dt = std::chrono::duration<float>(now - w.last).count();
			const float since = std::chrono::duration<float>(now - w.start).count();
			w.last = now;
			++w.frame;
			if (Loading()) {
				EndWatch("a loading screen came");
				return;
			}
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (!player) {
				EndWatch("no player");
				return;
			}
			const auto me = V(player->data.location);
			for (auto& c : w.corpses) {
				const auto ref = Lookup(c.ref);
				if (!ref || ref->IsDisabled() || ref->IsDeleted()) {
					continue;
				}
				if (const auto at = CorpseAt(ref.get())) {
					c.track.Sample(at->first, dt, since);
					c.activeFrames += at->second ? 1 : 0;
					c.nearestPlayer = std::min(c.nearestPlayer, BodyProbe::Length(BodyProbe::Sub(at->first, me)));
				}
			}
			// The explosions near our player, a few times a second (MovedObjects finds them the same way).
			if (w.frame % 4 == 0 && w.blasts.size() < MAX_BLASTS_KEPT) {
				if (const auto cell = player->GetParentCell()) {
					cell->ForEachReferenceInRange(player->data.location, w.radius, [&](RE::TESObjectREFR* a_ref) {
						const auto base = a_ref ? a_ref->GetObjectReference() : nullptr;
						if (base && base->Is(RE::ENUM_FORM_ID::kEXPL) && w.blasts.size() < MAX_BLASTS_KEPT && w.blastIds.insert(a_ref->GetFormID()).second) {
							w.blasts.push_back({ a_ref->GetFormID(), base->GetFormID(), V(a_ref->data.location), since });
						}
						return RE::BSContainer::ForEachResult::kContinue;
					});
				}
			}
			if (since >= w.seconds) {
				EndWatch("its time is up");
			}
		}
	}

	std::string Command(std::string_view a_args)
	{
		if (!MainThread::IsMain()) {
			return "error: bodies runs on the main thread only";
		}
		const auto args = BodyProbe::Split(a_args);
		const std::span<const std::string_view> rest = args.empty() ? std::span<const std::string_view>{} : std::span{ args }.subspan(1);
		if (args.empty() || args[0] == "grab") {
			return Grab();
		}
		if (args[0] == "probe") {
			return Probe(rest);
		}
		if (args[0] == "move") {
			return Move(rest);
		}
		if (args[0] == "enable") {
			return Enable(rest);
		}
		if (args[0] == "letgo") {
			return LetGo();
		}
		if (args[0] == "drive") {
			return StartDrive(rest);
		}
		if (args[0] == "watch") {
			return StartWatch(rest);
		}
		return "error: usage: bodies [grab | probe <ref> [bone] | move <ref> <dx> <dy> <dz> [a|b|c] [yaw] | enable <ref> | letgo | drive <ref> <bone|-> vel|to <x> <y> <z> [frames] | drive stop | "
			   "watch [radius] [seconds] | watch stop | watch status]";
	}

	void Frame()
	{
		if (!drive && !watch && turnedOff.empty()) {
			return;
		}
		if (!MainThread::IsMain()) {
			return;
		}
		TurnedOffFrame();
		if (drive) {
			DriveFrame();
		}
		if (watch) {
			WatchFrame();
		}
	}
}
