#include "game/CrawlPose.h"

#include "game/ArmPose.h"
#include "game/BoneAccess.h"
#include "game/DownRules.h"

#include <atomic>
#include <chrono>
#include <format>
#include <map>
#include <mutex>
#include <utility>

namespace CrawlPose
{
	namespace
	{
		struct Shown
		{
			bool          may = false;
			Motion        motion;
			Fall          fall;
			Bones         was;             // the game's own pose under the last one laid
			Bones         laid;            // ... and that one
			bool          has = false;     // both are set
			bool          loaded = false;  // the world was, since its last step
			std::uint32_t frames = 0;      // with the crawl showing
			const char*   why = "not stepped yet";
		};

		std::mutex                     lock;
		std::map<std::uint32_t, Shown> actors;  // by form ID
		std::atomic<std::size_t>       count{ 0 };

		constexpr std::uint32_t PLAYER = 0x14;  // PlayerRef's form ID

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

		Bones Read(const Transforms& a_at)
		{
			Bones out;
			for (std::size_t i = 0; i < kBones; ++i) {
				out[i] = BoneAccess::BoneOf(*a_at[i]);
			}
			return out;
		}

		void Write(const Transforms& a_at, const Bones& a_bones)
		{
			for (std::size_t i = 0; i < kBones; ++i) {
				BoneAccess::SetTurn(*a_at[i], a_bones[i].turn);
			}
			a_at[kCom]->translate = { a_bones[kCom].place.x, a_bones[kCom].place.y, a_bones[kCom].place.z };
		}

		// The game's own pose again where the last one laid still is: the engine leaves a bone (or its place: +1399B27) as it was
		// where nothing plays on it, so the end of a crawl would stay on it.
		void PutBack(RE::NiAVObject* a_root, Shown& a_shown)
		{
			Transforms at;
			if (a_shown.has && Find(a_root, at)) {
				auto bones = Read(at);
				TakeOut(bones, a_shown.was, a_shown.laid);
				Write(at, bones);
			}
			a_shown.has = false;
		}

		void Lay(RE::NiAVObject* a_root, Shown& a_shown)
		{
			Transforms at;
			if (!Find(a_root, at)) {
				a_shown.why = "not a human's skeleton";  // none of ours is on it; what was laid on another stays known
				return;
			}
			auto bones = Read(at);
			if (a_shown.has) {
				TakeOut(bones, a_shown.was, a_shown.laid);
			}
			const auto was = bones;
			if (!CrawlPose::Lay(bones, a_shown.motion.Phase(), a_shown.motion.Weight())) {
				a_shown.why = "the arithmetic gave nothing";
				PutBack(a_root, a_shown);
				return;
			}
			Write(at, bones);
			a_shown.was = was;
			a_shown.laid = bones;
			a_shown.has = true;
			a_shown.why = "crawls";
			++a_shown.frames;
		}

		double Now()
		{
			return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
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

	void LetGo()
	{
		const std::scoped_lock l{ lock };
		for (auto& [id, shown] : actors) {
			shown.may = false;
		}
	}

	void OnGameLoaded()
	{
		const std::scoped_lock l{ lock };
		std::erase_if(actors, [](const auto& a_one) { return a_one.first != PLAYER; });
		for (auto& [id, shown] : actors) {
			shown.may = false;
			shown.loaded = true;
		}
		count.store(actors.size(), std::memory_order_relaxed);
	}

	void Forget(std::uint32_t a_formId)
	{
		if (count.load(std::memory_order_relaxed) == 0) {
			return;
		}
		const std::scoped_lock l{ lock };
		actors.erase(a_formId);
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
		const auto  life = static_cast<std::int32_t>(state.lifeState);
		const bool  down = DownRules::IsDownState(life);
		if (!root || !down) {
			shown.may = false;  // until it is allowed again
		}
		const bool lies = shown.may && state.knockState == 0;
		shown.motion.Step({ .may = shown.fall.Over(lies, a_seconds) && lies, .x = a_actor->data.location.x, .y = a_actor->data.location.y, .heading = a_actor->data.angle.z, .at = Now() }, a_seconds);
		// Dead or knocked over, their body is the physics', which nothing may be laid over. Helped up, the crawl goes over into the get-up.
		if (std::exchange(shown.loaded, false) || state.knockState != 0 || DownRules::Dead(life, false)) {
			shown.motion.End();
		}
		if (root && shown.motion.Weight() > 0.0f) {
			Lay(root, shown);
			return;
		}
		if (root) {
			PutBack(root, shown);
		}
		shown.why = "lies still";
		if (!shown.may) {
			if (shown.frames) {
				REX::INFO("CrawlPose: {:08X} was shown crawling for {} frame(s)", it->first, shown.frames);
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
