#include "game/ArmPose.h"

#include "game/ArmReach.h"
#include "game/HookChain.h"

#include <algorithm>
#include <array>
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
		constexpr std::size_t MOST = 32;  // arms, and heads: a session of the menu's largest size has 8 players, each with one of both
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

		struct HeldHead
		{
			std::optional<HeadReach::Goal> goal;
			HeadReach::Settings            settings;
			float                          weight = 0.0f;
			std::optional<HeadReach::Vec>  put;  // where the mouth was put a frame ago
			Head                           said{ .why = "not stepped yet" };
		};

		std::mutex                        lock;
		std::map<std::uint32_t, Held>     arms;   // by actor
		std::map<std::uint32_t, HeldHead> heads;  // by actor
		std::atomic<std::size_t>          held{ 0 };  // of both

		// With the lock, after either has changed.
		void Count() { held.store(arms.size() + heads.size(), std::memory_order_relaxed); }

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

		// The bones from the lower spine to the head, as an arm's: SPINE1 for the upper arm, HEAD for the hand. The names are the
		// skeleton's own (CharacterAssets\skeleton.nif: COM, SPINE1, SPINE2, Chest, Neck, HEAD, each the next one's parent;
		// skeleton.hkx writes some of them in small letters, which a BSFixedString doesn't tell apart).
		const Names& SpineNames()
		{
			static const Names& names = *new Names{ "SPINE1", "Neck", "HEAD" };
			return names;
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

		// The head's chain, HEAD first and COM last, or empty: not a human's spine.
		Chain SpineOf(RE::NiAVObject* a_root)
		{
			auto chain = ChainOf(a_root, SpineNames());
			return chain.joints.size() == HeadReach::BONES + 1 && chain.elbow == HeadReach::HEAD - HeadReach::NECK ? chain : Chain{};
		}

		// Notes where the animation has the head and turns the bones to it; why not otherwise.
		const char* TurnHead(RE::NiAVObject* a_root, HeldHead& a_held)
		{
			const auto chain = SpineOf(a_root);
			if (chain.joints.empty()) {
				a_held.said.animated.reset();
				return "no such spine in its skeleton";
			}
			if (a_held.put) {
				a_held.said.slip = HeadReach::Length(HeadReach::MouthOf(BoneOf(*chain.joints.front().world), a_held.settings.mouth) - *a_held.put);
				a_held.said.worst = std::max(a_held.said.worst, a_held.said.slip);
			}
			a_held.put.reset();
			std::array<HeadReach::Bone, HeadReach::BONES> bones;
			const auto                                    above = BoneOf(*chain.joints.back().world);
			auto                                          head = above;
			for (std::size_t i = 0; i < bones.size(); ++i) {
				bones[i] = BoneOf(*chain.joints[bones.size() - 1 - i].local);
				head = ArmReach::Under(head, bones[i]);
			}
			a_held.said.animated = head;
			if (!a_held.goal || a_held.weight <= 0.0f) {
				return "only watched";
			}
			const auto posed = HeadReach::Pose(above, bones, *a_held.goal, a_held.settings, a_held.weight);
			if (!posed) {
				return "the arithmetic gave nothing";
			}
			for (std::size_t i = 0; i < bones.size(); ++i) {
				SetTurn(*chain.joints[bones.size() - 1 - i].local, bones[i].turn);
			}
			a_held.put = posed->mouth;
			a_held.said.off = posed->off;
			++a_held.said.frames;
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
			Count();
		}
		return Describe();
	}

	void Forget(std::uint32_t a_actor)
	{
		const std::scoped_lock l{ lock };
		arms.erase(a_actor);
		Count();
	}

	std::string Release(RE::Actor* a_actor)
	{
		const std::scoped_lock l{ lock };
		const bool             had = a_actor && arms.erase(a_actor->GetFormID()) != 0;
		Count();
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

	const char* HoldHead(RE::Actor* a_actor, const std::optional<HeadReach::Goal>& a_goal, const HeadReach::Settings& a_settings, float a_weight)
	{
		if (!a_actor || !a_actor->Get3D(false) || a_actor->IsDead(false)) {
			return "no living actor with 3D";
		}
		if (a_actor->IsPlayerRef()) {
			HookPlayer(a_actor);
		}
		const std::scoped_lock l{ lock };
		if (heads.size() >= MOST && !heads.contains(a_actor->GetFormID())) {
			return "too many heads held";
		}
		auto& head = heads[a_actor->GetFormID()];
		head.goal = a_goal;
		head.settings = a_settings;
		head.weight = std::isfinite(a_weight) ? std::clamp(a_weight, 0.0f, 1.0f) : 0.0f;
		Count();
		return nullptr;
	}

	void ForgetHead(std::uint32_t a_actor)
	{
		const std::scoped_lock l{ lock };
		heads.erase(a_actor);
		Count();
	}

	Head HeadOf(std::uint32_t a_actor)
	{
		const std::scoped_lock l{ lock };
		const auto             it = heads.find(a_actor);
		return it != heads.end() ? it->second.said : Head{};
	}

	std::optional<HeadReach::Bone> HeadDrawn(RE::Actor* a_actor)
	{
		const auto root = a_actor ? a_actor->Get3D(false) : nullptr;
		const auto chain = root ? SpineOf(root) : Chain{};
		return chain.joints.empty() ? std::nullopt : std::optional{ BoneOf(*chain.joints.front().world) };
	}

	void AfterAnimation(RE::Actor* a_actor)
	{
		if (held.load(std::memory_order_relaxed) == 0 || !a_actor) {
			return;
		}
		const std::scoped_lock l{ lock };
		const auto             it = arms.find(a_actor->GetFormID());
		const auto             head = heads.find(a_actor->GetFormID());
		if (it == arms.end() && head == heads.end()) {
			return;
		}
		const auto root = a_actor->Get3D(false);
		if (!root || a_actor->IsDead(false)) {
			arms.erase(a_actor->GetFormID());
			heads.erase(a_actor->GetFormID());
			Count();
			return;
		}
		if (head != heads.end()) {
			head->second.said.why = TurnHead(root, head->second);
		}
		if (it != arms.end()) {
			it->second.why = Turn(root, it->second);
		}
	}
}
