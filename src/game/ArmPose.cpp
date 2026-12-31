#include "game/ArmPose.h"

#include "game/ArmReach.h"
#include "game/HookChain.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <format>
#include <map>
#include <mutex>
#include <optional>
#include <vector>

namespace ArmPose
{
	namespace
	{
		constexpr std::size_t UPDATE_ANIMATION_INDEX = 0x9F;  // TESObjectREFR::UpdateAnimation; the player's own is +D61DD0 (ID 2233005)
		constexpr std::size_t MOST = 8;
		constexpr std::size_t LONGEST = 8;  // bones from the upper arm to the hand: 5 on a human

		struct Held
		{
			bool                         left = false;
			ArmReach::Vec                target;
			float                        weight = 1.0f;
			std::optional<ArmReach::Vec> put;           // where the hand was put a frame ago
			float                        off = -1.0f;   // from the target
			float                        slip = -1.0f;  // from where it was put, as the engine has it a frame later
			float                        worst = 0.0f;  // of the slips
			std::uint32_t                frames = 0;
			const char*                  why = "not stepped yet";
		};

		std::mutex                     lock;
		std::map<std::uint32_t, Held>  arms;  // by actor
		std::atomic<std::size_t>       held{ 0 };

		using UpdateFn = void (*)(RE::Actor*, float);
		UpdateFn originalPlayerUpdate = nullptr;

		// A bone in the skeleton: its turn and place below its parent, and in the world.
		struct Joint
		{
			RE::NiTransform*       local = nullptr;
			const RE::NiTransform* world = nullptr;
		};

		ArmReach::Bone BoneOf(const RE::NiTransform& a_from)
		{
			ArmReach::Bone out;
			for (std::size_t i = 0; i < 3; ++i) {
				const auto& row = a_from.rotate.entry[i];
				out.turn.row[i] = { row.x, row.y, row.z };
			}
			out.place = { a_from.translate.x, a_from.translate.y, a_from.translate.z };
			out.scale = a_from.scale;
			return out;
		}

		void SetTurn(RE::NiTransform& a_to, const ArmReach::Turn& a_turn)
		{
			for (std::size_t i = 0; i < 3; ++i) {
				auto& row = a_to.rotate.entry[i];
				row.x = a_turn.row[i].x;
				row.y = a_turn.row[i].y;
				row.z = a_turn.row[i].z;
			}
		}

		struct Names
		{
			RE::BSFixedString upper;
			RE::BSFixedString elbow;
			RE::BSFixedString hand;
		};
		const Names& NamesOf(bool a_left)
		{
			static const Names& left = *new Names{ "LArm_UpperArm", "LArm_ForeArm1", "LArm_Hand" };
			static const Names& right = *new Names{ "RArm_UpperArm", "RArm_ForeArm1", "RArm_Hand" };
			return a_left ? left : right;
		}

		// The arm from the hand up to the upper arm's parent, that one last, and which is the elbow. Empty: no such arm.
		struct Chain
		{
			std::vector<Joint> joints;
			std::size_t        elbow = 0;
		};
		Chain ChainOf(RE::NiAVObject* a_root, const Names& a_names)
		{
			Chain out;
			bool  whole = false;
			if (const auto tree = RE::BSUtilities::GetFlattenedBoneTree(a_root); tree && tree->bone) {
				static REL::Relocation<std::int32_t (*)(RE::BSFlattenedBoneTree*, const RE::BSFixedString&)> indexOf{ REL::ID(2270069) };  // +16C69F0
				const auto upper = indexOf(tree, a_names.upper);
				const auto elbow = indexOf(tree, a_names.elbow);
				for (auto at = indexOf(tree, a_names.hand); at >= 0 && at < tree->boneCount && out.joints.size() <= LONGEST; at = tree->bone[at].parent) {
					auto& bone = tree->bone[at];
					out.elbow = at == elbow ? out.joints.size() : out.elbow;
					out.joints.push_back(bone.node ? Joint{ &bone.node->local, &bone.node->world } : Joint{ &bone.local, &bone.world });
					if (whole) {
						return out;
					}
					whole = at == upper;
				}
				if (!out.joints.empty()) {
					return {};
				}
			}
			for (auto at = a_root->GetObjectByName(a_names.hand); at && out.joints.size() <= LONGEST; at = at->parent) {
				out.elbow = at->name == a_names.elbow ? out.joints.size() : out.elbow;
				out.joints.push_back({ &at->local, &at->world });
				if (whole) {
					return out;
				}
				whole = at->name == a_names.upper;
			}
			return {};
		}

		// Turns the arm; why not otherwise.
		const char* Turn(RE::NiAVObject* a_root, Held& a_held)
		{
			const auto chain = ChainOf(a_root, NamesOf(a_held.left));
			if (chain.joints.size() < 4) {
				return "no such arm in its skeleton";
			}
			const auto& hand = chain.joints.front();
			if (a_held.put) {
				const auto was = BoneOf(*hand.world).place;
				a_held.slip = ArmReach::Length(was - *a_held.put);
				a_held.worst = std::max(a_held.worst, a_held.slip);
			}
			// From the upper arm down, as ArmReach has it.
			std::vector<ArmReach::Bone> arm;
			for (auto i = chain.joints.size() - 1; i-- > 0;) {
				arm.push_back(BoneOf(*chain.joints[i].local));
			}
			const auto elbow = arm.size() - 1 - chain.elbow;
			const auto above = BoneOf(*chain.joints.back().world);
			const auto to = ArmReach::PartWay(above, arm, a_held.target, a_held.weight);
			const auto at = ArmReach::Pose(above, arm, elbow, to);
			if (!at) {
				a_held.put.reset();
				return "the arithmetic gave nothing";
			}
			SetTurn(*chain.joints[chain.joints.size() - 2].local, arm[0].turn);
			SetTurn(*chain.joints[chain.elbow].local, arm[elbow].turn);
			a_held.put = at;
			a_held.off = ArmReach::Length(*at - to);
			++a_held.frames;
			return "held";
		}

		void PlayerUpdateHook(RE::Actor* a_this, float a_delta)
		{
			originalPlayerUpdate(a_this, a_delta);
			AfterAnimation(a_this);
		}

		void HookPlayer(RE::Actor* a_player)
		{
			if (originalPlayerUpdate) {
				return;
			}
			const auto slot = *reinterpret_cast<const std::uintptr_t*>(a_player) + sizeof(void*) * UPDATE_ANIMATION_INDEX;
			HookChain::Note(HookChain::AtSlot(*reinterpret_cast<const std::uintptr_t*>(slot), 0), "ArmPose: the player's animation update");
			originalPlayerUpdate = *reinterpret_cast<UpdateFn*>(slot);
			REL::WriteSafeData(slot, reinterpret_cast<std::uintptr_t>(&PlayerUpdateHook));
		}
	}

	std::string Hold(RE::Actor* a_actor, bool a_left, float a_x, float a_y, float a_z, float a_weight)
	{
		if (!a_actor || !a_actor->Get3D(false) || a_actor->IsDead(false)) {
			return "error: no living actor with 3D";
		}
		if (!std::isfinite(a_x) || !std::isfinite(a_y) || !std::isfinite(a_z) || !std::isfinite(a_weight)) {
			return "error: no place";
		}
		if (a_actor->IsPlayerRef()) {
			HookPlayer(a_actor);  // the others' is Puppets' hook, in once there is a puppet
		}
		{
			const std::scoped_lock l{ lock };
			if (arms.size() >= MOST && !arms.contains(a_actor->GetFormID())) {
				return "error: too many arms held";
			}
			auto& arm = arms[a_actor->GetFormID()];
			if (arm.left != a_left) {
				arm = { .left = a_left };
			}
			arm.target = { a_x, a_y, a_z };
			arm.weight = std::clamp(a_weight, 0.0f, 1.0f);
			held.store(arms.size(), std::memory_order_relaxed);
		}
		return Describe();
	}

	void Forget(std::uint32_t a_actor)
	{
		const std::scoped_lock l{ lock };
		arms.erase(a_actor);
		held.store(arms.size(), std::memory_order_relaxed);
	}

	std::string Release(RE::Actor* a_actor)
	{
		const std::scoped_lock l{ lock };
		const bool             had = a_actor && arms.erase(a_actor->GetFormID()) != 0;
		held.store(arms.size(), std::memory_order_relaxed);
		return had ? "let go" : "no arm of theirs is held";
	}

	std::string Describe()
	{
		const std::scoped_lock l{ lock };
		std::string            out = std::format("arms={}", arms.size());
		for (const auto& [id, arm] : arms) {
			out += std::format(" [{:08X} {} {} frames={} off={:.2f} slip={:.2f} worst={:.2f}]", id, arm.left ? "left" : "right", arm.why, arm.frames, arm.off, arm.slip, arm.worst);
		}
		return out;
	}

	void AfterAnimation(RE::Actor* a_actor)
	{
		if (held.load(std::memory_order_relaxed) == 0 || !a_actor) {
			return;
		}
		const std::scoped_lock l{ lock };
		const auto             it = arms.find(a_actor->GetFormID());
		if (it == arms.end()) {
			return;
		}
		const auto root = a_actor->Get3D(false);
		if (!root || a_actor->IsDead(false)) {
			arms.erase(it);
			held.store(arms.size(), std::memory_order_relaxed);
			return;
		}
		it->second.why = Turn(root, it->second);
	}
}
