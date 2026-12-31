#include "game/CrawlPose.h"

#include "game/ArmPose.h"
#include "game/BoneAccess.h"
#include "game/DownRules.h"

#include <atomic>
#include <format>
#include <map>
#include <mutex>

namespace CrawlPose
{
	namespace
	{
		struct Shown
		{
			bool          may = false;
			Motion        motion;
			Bones         was;             // the game's own pose under the last one laid
			Bones         laid;            // ... and that one
			bool          has = false;     // both are set
			std::uint32_t frames = 0;      // with the crawl showing
			const char*   why = "not stepped yet";
		};

		std::mutex                     lock;
		std::map<std::uint32_t, Shown> actors;  // by form ID
		std::atomic<std::size_t>       count{ 0 };

		using Transforms = std::array<RE::NiTransform*, kBones>;

		const std::array<RE::BSFixedString, kBones>& Names()
		{
			static const auto& names = *[] {
				const auto out = new std::array<RE::BSFixedString, kBones>;
				for (std::size_t i = 0; i < kBones; ++i) {
					(*out)[i] = JOINTS[i].name;
				}
				return out;
			}();
			return names;
		}

		// The bones as the graph wrote them, in the flattened tree or in nodes of their own (ArmPose.h). False: not a human's.
		bool Find(RE::NiAVObject* a_root, Transforms& a_out)
		{
			const auto  tree = RE::BSUtilities::GetFlattenedBoneTree(a_root);
			const auto& names = Names();
			for (std::size_t i = 0; i < kBones; ++i) {
				a_out[i] = nullptr;
				if (tree && tree->bone) {
					if (const auto at = BoneAccess::IndexOf(tree, names[i]); at >= 0 && at < tree->boneCount) {
						auto& bone = tree->bone[at];
						a_out[i] = bone.node ? &bone.node->local : &bone.local;
					}
				} else if (const auto node = a_root->GetObjectByName(names[i])) {
					a_out[i] = &node->local;
				}
				if (!a_out[i]) {
					return false;
				}
			}
			return true;
		}

		bool Same(const Bone& a, const Bone& b)
		{
			const auto same = [](const Vec& a_l, const Vec& a_r) { return a_l.x == a_r.x && a_l.y == a_r.y && a_l.z == a_r.z; };
			return same(a.place, b.place) && same(a.turn.row[0], b.turn.row[0]) && same(a.turn.row[1], b.turn.row[1]) && same(a.turn.row[2], b.turn.row[2]);
		}

		void Lay(RE::NiAVObject* a_root, Shown& a_shown)
		{
			Transforms at;
			if (!Find(a_root, at)) {
				a_shown.why = "not a human's skeleton";
				a_shown.has = false;
				return;
			}
			Bones bones;
			for (std::size_t i = 0; i < kBones; ++i) {
				bones[i] = BoneAccess::BoneOf(*at[i]);
				// The engine leaves a bone (or its place: +1399B27) as it was where nothing plays on it. Ours is not the game's pose then.
				if (a_shown.has && Same(bones[i], a_shown.laid[i])) {
					bones[i] = a_shown.was[i];
				}
			}
			a_shown.was = bones;
			if (!CrawlPose::Lay(bones, a_shown.motion.Phase(), a_shown.motion.Weight())) {
				a_shown.why = "the arithmetic gave nothing";
				a_shown.has = false;
				return;
			}
			for (std::size_t i = 0; i < kBones; ++i) {
				BoneAccess::SetTurn(*at[i], bones[i].turn);
			}
			at[kCom]->translate = { bones[kCom].place.x, bones[kCom].place.y, bones[kCom].place.z };
			a_shown.laid = bones;
			a_shown.has = true;
			a_shown.why = "crawls";
			++a_shown.frames;
		}
	}

	void Allow(RE::Actor* a_actor, bool a_may)
	{
		if (!a_actor || (!a_may && count.load(std::memory_order_relaxed) == 0)) {
			return;
		}
		if (a_may && a_actor->IsPlayerRef()) {
			ArmPose::HookPlayer(a_actor);  // a stand-in's is Puppets' hook
		}
		const std::scoped_lock l{ lock };
		if (a_may) {
			actors[a_actor->GetFormID()].may = true;
		} else if (const auto it = actors.find(a_actor->GetFormID()); it != actors.end()) {
			it->second.may = false;
		}
		count.store(actors.size(), std::memory_order_relaxed);
	}

	void AfterAnimation(RE::Actor* a_actor, float a_seconds)
	{
		if (count.load(std::memory_order_relaxed) == 0 || !a_actor) {
			return;
		}
		const std::scoped_lock l{ lock };
		const auto             it = actors.find(a_actor->GetFormID());
		if (it == actors.end()) {
			return;
		}
		auto&       shown = it->second;
		const auto  root = a_actor->Get3D(false);
		const auto& state = static_cast<const RE::ActorState&>(*a_actor);
		const bool  down = DownRules::IsDownState(static_cast<std::int32_t>(state.lifeState));
		if (!root || !down) {
			shown.may = false;  // until it is allowed again
		}
		shown.motion.Step({ .may = shown.may && state.knockState == 0, .x = a_actor->data.location.x, .y = a_actor->data.location.y, .heading = a_actor->data.angle.z }, a_seconds);
		if (root && shown.motion.Weight() > 0.0f) {
			Lay(root, shown);
			return;
		}
		shown.has = false;
		shown.why = "lies still";
		if (!root || !down) {
			if (shown.frames) {
				REX::INFO("CrawlPose: {:08X} was shown crawling for {} frame(s) of this down", it->first, shown.frames);
			}
			actors.erase(it);
			count.store(actors.size(), std::memory_order_relaxed);
		}
	}

	std::string Describe()
	{
		const std::scoped_lock l{ lock };
		std::string            out = std::format("crawlers={}", actors.size());
		for (const auto& [id, shown] : actors) {
			out += std::format(" [{:08X} may={} {} weight={:.2f} phase={:.2f} speed={:.0f} frames={}]", id, shown.may, shown.why, shown.motion.Weight(), shown.motion.Phase(), shown.motion.Speed(), shown.frames);
		}
		return out;
	}
}
