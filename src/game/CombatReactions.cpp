#include "game/CombatReactions.h"

#include "game/CombatReaction.h"
#include "game/Companions.h"
#include "game/HookChain.h"
#include "game/NpcSync.h"
#include "game/Puppets.h"
#include "game/Spawns.h"
#include "game/TextureFlush.h"
#include "trace/Mark.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <format>
#include <mutex>
#include <vector>

namespace CombatReactions
{
	namespace
	{
		// 1.11.240, by Address Library ID (CombatReaction.h: how each was read).
		constexpr REL::ID     TASK_UNPACK{ 2229323 };  // the task queue's unpack (+C4D320): resolves a task's handles, calls the reaction at +0x2DAA
		constexpr REL::ID     REACT{ 2231180 };        // the victim's reaction to an attacker (+CD6F70): (Actor* victim, Actor* attacker, const BGSObjectInstance*, a fourth word)
		constexpr REL::ID     HIT{ 2231148 };          // Actor::DoHitMe (+CD2CA0): calls the reaction at +0x2298, on whichever thread the hit is handled
		constexpr std::size_t CALL_STUB = 14;          // what a write_call<5> takes of the trampoline

		using ReactFn = void (*)(RE::Actor*, RE::Actor*, const void*, std::uintptr_t);
		ReactFn originalReact = nullptr;
		ReactFn originalHitReact = nullptr;

		// The hook runs on whichever thread runs the task queue (a job thread in UpdateNonRenderSafeAITasks).
		std::atomic<bool>          installed{ false };
		std::atomic<std::uint32_t> skipped{ 0 };
		std::atomic<bool>          hitInstalled{ false };
		std::atomic<std::uint32_t> keptCalm{ 0 };

		// The friends' companions as the main thread last found them (Frame), for the hooks on any thread.
		constexpr auto                        COMPANION_LOOK = std::chrono::milliseconds(500);
		std::mutex                            companionsLock;
		std::vector<std::uint32_t>            friendsCompanions;
		std::chrono::steady_clock::time_point lastLook{};  // main thread

		CombatReaction::Side SideOf(RE::Actor* a_actor)
		{
			using enum CombatReaction::Side;
			if (a_actor->IsPlayerRef()) {
				return kUs;
			}
			if (Puppets::IsPuppet(a_actor)) {
				return kFriend;
			}
			{
				std::scoped_lock l{ companionsLock };
				if (std::ranges::contains(friendsCompanions, a_actor->GetFormID())) {
					return kFriendsCompanion;
				}
			}
			return NpcSync::IsOurCompanion(a_actor) ? kOurCompanion : kNobody;
		}

		// Whether this hit leaves its victim as it was (CombatReaction::KeepsCalm). Out of a session nobody is a friend's.
		bool KeptCalm(RE::Actor* a_victim, RE::Actor* a_attacker)
		{
			if (!a_victim || !a_attacker || a_victim == a_attacker || !a_attacker->currentProcess) {
				return false;
			}
			const auto victim = SideOf(a_victim);
			if (victim != CombatReaction::Side::kOurCompanion && victim != CombatReaction::Side::kFriendsCompanion) {
				return false;
			}
			const auto attacker = SideOf(a_attacker);
			if (!CombatReaction::KeepsCalm(victim, attacker, false) || !CombatReaction::KeepsCalm(victim, attacker, a_victim->GetHostileToActor(a_attacker))) {
				return false;  // asked of the engine only for a pair it matters for
			}
			if (keptCalm.fetch_add(1, std::memory_order_relaxed) < CombatReaction::LOGGED) {
				REX::INFO("CombatReactions: {:08X}, {} companion, was hit by {:08X} and stays calm", a_victim->GetFormID(),
					victim == CombatReaction::Side::kOurCompanion ? "our" : "a friend's", a_attacker->GetFormID());
			}
			return true;
		}

		void HitReactHook(RE::Actor* a_victim, RE::Actor* a_attacker, const void* a_weapon, std::uintptr_t a_extra)
		{
			if (!a_victim || !a_victim->currentProcess || !KeptCalm(a_victim, a_attacker)) {
				originalHitReact(a_victim, a_attacker, a_weapon, a_extra);
			}
		}

		CombatReaction::Victim FactsOf(RE::Actor* a_victim)
		{
			if (!a_victim) {
				return { .present = false };
			}
			return { .deleted = a_victim->IsDeleted(), .disabled = a_victim->IsDisabled(), .process = a_victim->currentProcess != nullptr };
		}

		void ReactHook(RE::Actor* a_victim, RE::Actor* a_attacker, const void* a_weapon, std::uintptr_t a_extra)
		{
			const auto verdict = CombatReaction::Judge(FactsOf(a_victim));
			if (verdict == CombatReaction::Verdict::kReact) {
				if (KeptCalm(a_victim, a_attacker)) {
					return;
				}
				originalReact(a_victim, a_attacker, a_weapon, a_extra);
				return;
			}
			const auto count = skipped.fetch_add(1, std::memory_order_relaxed) + 1;
			if (count <= CombatReaction::LOGGED) {
				REX::WARN("CombatReactions: {:08X}'s queued reaction to {:08X}'s hit skipped: {}{}", a_victim ? a_victim->GetFormID() : 0, a_attacker ? a_attacker->GetFormID() : 0,
					CombatReaction::Name(verdict), count == CombatReaction::LOGGED ? " (the last one logged; net status counts them)" : "");
			}
		}
	}

	namespace
	{
		void InstallHit()
		{
			auto& trampoline = REL::GetTrampoline();
			if (trampoline.free_size() < CALL_STUB) {
				REX::WARN("CombatReactions: no room for the hit's hook ({} bytes free); a friend's stray shot can turn a companion on them", trampoline.free_size());
				return;
			}
			const auto site = HookChain::Site(HIT.id(), CombatReaction::HIT_CALL, REACT.address());
			if (!HookChain::Note(HookChain::AtCall(site, REACT.address()), "CombatReactions: a hit's reaction")) {
				REX::WARN("CombatReactions: a hit doesn't call the victim's reaction where 1.11.240 does (another plugin's patch?); a friend's stray shot can turn a companion on them");
				return;
			}
			originalHitReact = reinterpret_cast<ReactFn>(trampoline.write_call<5>(site, &HitReactHook));
			hitInstalled = true;
		}
	}

	void Frame(bool a_inSession)
	{
		const auto now = std::chrono::steady_clock::now();
		if (a_inSession && now - lastLook < COMPANION_LOOK) {
			return;
		}
		lastLook = a_inSession ? now : std::chrono::steady_clock::time_point{};
		std::vector<std::uint32_t> found;
		if (a_inSession) {
			found = Companions::FriendsCompanions();
			found.append_range(Spawns::CompanionCopies());  // built ones (a robot): in no list of the server's, our copy of it is
		}
		std::scoped_lock l{ companionsLock };
		friendsCompanions = std::move(found);
	}

	bool Install()
	{
		if (installed) {
			return true;
		}
		InstallHit();
		auto& trampoline = REL::GetTrampoline();
		if (trampoline.free_size() < CALL_STUB) {
			REX::WARN("CombatReactions: no room for the hook ({} bytes free); a hit reaction queued for an actor disabled since can still crash the game", trampoline.free_size());
			return false;
		}
		const auto site = HookChain::Site(TASK_UNPACK.id(), CombatReaction::TASK_CALL, REACT.address());
		// The game's reaction, or another plugin's hook of this call (ours goes in front of it and calls it).
		if (!HookChain::Note(HookChain::AtCall(site, REACT.address()), "CombatReactions: the task queue's hit reaction")) {
			REX::WARN("CombatReactions: the task queue doesn't call the victim's reaction where 1.11.240 does (another plugin's patch?); left as it is");
			return false;
		}
		originalReact = reinterpret_cast<ReactFn>(trampoline.write_call<5>(site, &ReactHook));
		installed = true;
		REX::INFO("CombatReactions: the task queue's hit reactions (+{:X}+{:X}) skip a victim that is disabled, deleted or has no AI process", TASK_UNPACK.offset(), CombatReaction::TASK_CALL);
		return true;
	}

	namespace
	{
		// The engine's own way to give an actor the reaction to an attacker (+C4C670, ID 2229308: the task queue, its
		// victim, its attacker, the weapon's instance or none, a fourth word). On the main thread it runs the task's unpack
		// at once (and so our guard above), off it the task is queued. The engine calls it so for a poisoned hit that does
		// no damage (+E1D0D0, ID 2236512: no weapon, 0), as this does for a friend's blow.
		constexpr REL::ID QUEUE_REACTION{ 2229308 };
		// Whether an attacker's process says its hits get no reaction (+D3BA90, ID 2232497): DoHitMe (+CD2CA0) drops the
		// attacker for one that does.
		constexpr REL::ID HITS_IGNORED{ 2232497 };

		std::uint32_t friendsBlowsReacted = 0;  // main thread
		std::uint32_t friendsBlowsSkipped = 0;
		std::uint32_t friendsBlowsLogged = 0;
		constexpr std::uint32_t FRIENDS_BLOWS_LOGGED = 20;
	}

	void FriendsBlow(RE::Actor* a_victim, RE::Actor* a_attacker)
	{
		CombatReaction::Blow blow{ .attacker = a_attacker != nullptr };
		if (a_attacker) {
			blow.self = a_attacker == a_victim;
			blow.attackerOff = a_attacker->IsDeleted() || a_attacker->IsDisabled();
			blow.attackerProcess = a_attacker->currentProcess != nullptr;
			if (blow.attackerProcess && !blow.attackerOff && !blow.self) {
				static REL::Relocation<bool (*)(RE::AIProcess*)> hitsIgnored{ HITS_IGNORED };
				blow.ignored = hitsIgnored(a_attacker->currentProcess);
				blow.hostile = a_victim && a_victim->currentProcess && a_victim->GetHostileToActor(a_attacker);
			}
		}
		const auto verdict = CombatReaction::JudgeBlow(FactsOf(a_victim), blow);
		const bool react = verdict == CombatReaction::BlowVerdict::kReact;
		Trace::Mark(Trace::MarkId::kFriendsBlow, a_victim ? a_victim->GetFormID() : 0, react ? 1 : 0);  // the engine trace's ring, when it records
		if (react) {
			static REL::Relocation<void (*)(RE::TaskQueueInterface*, RE::Actor*, RE::Actor*, const RE::BGSObjectInstance*, std::uintptr_t)> queue{ QUEUE_REACTION };
			if (const auto tasks = RE::TaskQueueInterface::GetSingleton()) {
				queue(tasks, a_victim, a_attacker, nullptr, 0);
			}
			++friendsBlowsReacted;
		} else {
			++friendsBlowsSkipped;
		}
		if (++friendsBlowsLogged <= FRIENDS_BLOWS_LOGGED) {
			REX::INFO("CombatReactions: a friend's blow on {:08X}, which we run, by {:08X} here: {}{}", a_victim ? a_victim->GetFormID() : 0, a_attacker ? a_attacker->GetFormID() : 0,
				CombatReaction::Name(verdict), friendsBlowsLogged == FRIENDS_BLOWS_LOGGED ? " (the last one logged; net status counts them)" : "");
		}
	}

	namespace
	{
		// Whether an actor's process runs a dialogue package (+C959B0, ID 2230165): Actor.StartCombat's native leaves such
		// an actor out of combat, unless its target is the player.
		constexpr REL::ID IN_DIALOGUE{ 2230165 };
		// The task queue's start of combat (+C46B90, ID 2229207): (TaskQueueInterface*, the actor, its target, whether the
		// target is preferred). It makes task 0x61 of the two handles; off the main thread it is queued, on it the unpack
		// (+C4D320, ID 2229323) runs it at once: the actor's AI process checked, AIProcess::EnterCombat (+D00F80, ID 2231840)
		// unless the target is in its combat group's targets already (+87A7E0, ID 2216394). A preferred target would also
		// set a new target selector on its combat controller (+87B680, ID 2216406): not asked for.
		constexpr REL::ID QUEUE_START_COMBAT{ 2229207 };
	}

	bool InDialogue(RE::Actor* a_actor)
	{
		if (!a_actor || !a_actor->currentProcess) {
			return false;
		}
		static REL::Relocation<bool (*)(RE::Actor*)> inDialogue{ IN_DIALOGUE };
		return inDialogue(a_actor);
	}

	bool StartCombat(RE::Actor* a_actor, RE::Actor* a_target)
	{
		// As the native (+10FBD30, ID 2251663) checks, before it hands the two to the task queue.
		if (!a_actor || !a_target || a_actor == a_target || a_actor == RE::PlayerCharacter::GetSingleton()) {
			return false;
		}
		if (a_actor->IsDead(false) || a_target->IsDead(false) || !a_actor->currentProcess || !a_target->currentProcess) {
			return false;
		}
		if (InDialogue(a_actor)) {
			return false;
		}
		const auto tasks = RE::TaskQueueInterface::GetSingleton();
		if (!tasks) {
			return false;
		}
		static REL::Relocation<void (*)(RE::TaskQueueInterface*, RE::Actor*, RE::Actor*, bool)> queue{ QUEUE_START_COMBAT };
		queue(tasks, a_actor, a_target, false);
		return true;
	}

	std::string Describe()
	{
		return std::format("reactionGuard={} reactionsSkipped={} friendsBlowsReacted={} friendsBlowsSkipped={} hitGuard={} companionsKeptCalm={}", installed ? "on" : "off",
			skipped.load(std::memory_order_relaxed), friendsBlowsReacted, friendsBlowsSkipped, hitInstalled ? "on" : "off", keptCalm.load(std::memory_order_relaxed));
	}
}
