#include "game/CreatureKills.h"

#include "game/Downed.h"
#include "game/HookChain.h"
#include "game/HostRules.h"
#include "game/KillPairs.h"
#include "game/NpcSync.h"
#include "game/Puppets.h"
#include "game/RealHits.h"
#include "game/RemotePlayers.h"
#include "game/SyncAnimProbe.h"
#include "net/PlayerHitRules.h"

#include <algorithm>
#include <atomic>
#include <format>
#include <mutex>
#include <unordered_map>
#include <utility>

namespace CreatureKills
{
	namespace
	{
		using Clock = KillPairs::Clock;

		// 1.11.240. The condition ShouldAttackKill (ID 2204092, +5AA0B0) asks SHOULD_KILL (attacker, target): whether the
		// target may be killed (CAN_BE_KILLED: not an essential one) and whether the attacker's blow, tried out as a HitData
		// (TRY_BLOW, the same InitializeHitData a real hit is made with), has the "fatal" flag.
		constexpr REL::ID     KILL_CONDITION{ 2204092 };
		constexpr REL::ID     SHOULD_KILL{ 2231076 };    // +CCFA20
		constexpr REL::ID     CAN_BE_KILLED{ 2229623 };  // +C5B410
		constexpr REL::ID     TRY_BLOW{ 2236845 };       // +E36AD0
		constexpr std::size_t CAN_BE_KILLED_CALL = 0x40;
		constexpr std::size_t TRY_BLOW_CALL = 0x1F0;
		constexpr std::size_t CALL_STUB = 14;  // what a write_call<5> takes of the trampoline

		// The clip's word "KillActor" (KillActorHandler's call, ID 2235293, +DFDA90): it clears a kill the actor's process has
		// waiting (KILL_WAITS, CLEAR_WAITING), finds the partner (PARTNER) and kills the actor with it as the killer (KILL).
		constexpr REL::ID     KILL_ACTOR{ 2235293 };
		constexpr REL::ID     PARTNER{ 2227199 };  // +BB3100
		constexpr REL::ID     KILL{ 2229715 };     // +C61800
		constexpr REL::ID     KILL_WAITS{ 2231157 };     // +CD5A30
		constexpr REL::ID     CLEAR_WAITING{ 2232523 };  // +D3C4D0
		constexpr std::size_t HANDLER_CALL = 1;    // the handler's slot, after its destructor

		// The clip's word "KillMoveEnd" (KillMoveEndHandler's call, ID 2235327, +DFEB20) kills too, whether or not "KillActor"
		// came first: its victim by Actor::myKiller, which the engine sets as a "pa_Kill..." clip begins (+CD57F0; none for the
		// attacker), then by a waiting kill (+CD5890). With neither left it only ends the engine's own kill move.
		constexpr REL::ID KILL_MOVE_END{ 2235327 };

		using CanBeKilledFn = bool (*)(RE::Actor*, RE::Actor*);
		using TryBlowFn = void (*)(RE::HitData*, RE::Actor*, RE::Actor*, RE::BGSObjectInstanceT<RE::TESObjectWEAP>*, std::uint32_t, bool);
		using HandlerFn = bool (*)(void*, RE::Actor*, const RE::BSFixedString&);
		using PartnerFn = RE::Actor* (*)(RE::Actor*);
		using KillWaitsFn = bool (*)(RE::Actor*);
		using ClearWaitingFn = void (*)(RE::AIProcess*);
		// (victim, killer, damage, sends its events, a killer is named). Variadic, so that the damage goes in both registers.
		using KillFn = void (*)(RE::Actor*, RE::Actor*, ...);

		RE::SCRIPT_FUNCTION::ConditionFunction_t* originalCondition = nullptr;
		CanBeKilledFn                             originalCanBeKilled = nullptr;
		TryBlowFn                                 originalTryBlow = nullptr;
		HandlerFn                                 originalKillActor = nullptr;
		HandlerFn                                 originalMoveEnd = nullptr;

		// The question being answered on this thread: set around the engine's own condition, so its two calls know it is ours.
		struct Asking
		{
			RE::Actor* attacker = nullptr;
			RE::Actor* victim = nullptr;
			float      health = 0.0f;
			std::optional<float> blow;  // what the one tried would take; none: the engine said no before it tried one
		};
		thread_local Asking asking;

		// A blow tried and found enough, until its pair begins.
		struct Tried
		{
			std::uint32_t      attacker = 0;
			std::uint32_t      victim = 0;
			Protocol::KillBlow blow;
			Clock::time_point  at{};
		};
		constexpr auto        TRIED_FOR = std::chrono::seconds(3);
		constexpr std::size_t TRIED_MAX = 32;
		constexpr std::uint32_t ASKED_LOGGED = 40;  // questions with a line in the log
		constexpr std::uint32_t WORDS_LOGGED = 60;  // clips' words held with one, and as many passed on

		// Shared with the hooks' threads.
		std::mutex                 lock;
		KillPairs::Board           board;
		std::vector<Tried>         tried;
		std::vector<std::uint32_t> standIns;        // no clip kills one: its player's own game does
		bool                       holds = false;   // our player's kill waits for the end of the pair
		KillPairs::Words<RE::ObjectRefHandle> words;  // what the clip said of it

		std::atomic<std::uint32_t> asked{ 0 }, answeredYes{ 0 }, standInKills{ 0 }, endsHeld{ 0 }, wordsPassed{ 0 }, wordsHeld{ 0 };

		// Main thread.
		struct Friend
		{
			KillPairs::Vitals vitals;
			Clock::time_point at{};
		};
		std::unordered_map<std::uint32_t, Friend> friends;
		KillPairs::HeldKill                       held;
		std::unordered_map<std::uint32_t, KillPairs::PairEnd> pairs;  // our player's and the stand-ins'
		std::optional<KillPairs::Said>            said;
		std::optional<Protocol::PlayerVitals>     outgoing;
		std::uint32_t                             done = 0, refused = 0, tooWeak = 0;
		Clock::time_point                         nextBoard{};
		constexpr auto                            BOARD_EVERY = std::chrono::milliseconds(100);

		bool ConditionHook(RE::ConditionCheckParams& a_params, void* a_first, void* a_second, float& a_result)
		{
			const auto ref = a_params.actionRef;
			const auto target = static_cast<RE::TESForm*>(a_first);
			const auto attacker = ref ? ref->As<RE::Actor>() : nullptr;
			const auto victim = target ? target->As<RE::Actor>() : nullptr;
			std::optional<float> health;
			if (attacker && victim) {
				const std::scoped_lock l{ lock };
				health = board.Ask(attacker->GetFormID(), victim->GetFormID(), Clock::now());
			}
			if (!health) {
				return originalCondition(a_params, a_first, a_second, a_result);
			}
			const auto number = asked.fetch_add(1, std::memory_order_relaxed) + 1;
			asking = { attacker, victim, *health, std::nullopt };
			const bool handled = originalCondition(a_params, a_first, a_second, a_result);
			const auto blow = std::exchange(asking, {}).blow;
			if (number <= ASKED_LOGGED) {
				REX::INFO("CreatureKills: {:08X} asks for a kill move on {:08X} ({}): {}, {} health to take: {}", attacker->GetFormID(), victim->GetFormID(), number,
					blow ? std::format("a blow of {:.1f}", *blow) : "no blow tried", *health, a_result != 0.0f ? "yes" : "no");
			}
			answeredYes.fetch_add(a_result != 0.0f ? 1 : 0, std::memory_order_relaxed);
			return handled;
		}

		bool CanBeKilledHook(RE::Actor* a_victim, RE::Actor* a_attacker)
		{
			return (asking.victim && asking.victim == a_victim && asking.attacker == a_attacker) || originalCanBeKilled(a_victim, a_attacker);
		}

		void TryBlowHook(RE::HitData* a_hit, RE::Actor* a_attacker, RE::Actor* a_victim, RE::BGSObjectInstanceT<RE::TESObjectWEAP>* a_weapon, std::uint32_t a_index, bool a_melee)
		{
			originalTryBlow(a_hit, a_attacker, a_victim, a_weapon, a_index, a_melee);
			if (!asking.victim || asking.victim != a_victim || asking.attacker != a_attacker) {
				return;
			}
			asking.blow = a_hit->healthDamage;
			// The engine's own flag is by the stand-in's health, which is not its player's.
			if (!KillPairs::PutsDown(a_hit->healthDamage, asking.health)) {
				a_hit->flags.reset(RE::HitData::Flag::kFatal);
				return;
			}
			a_hit->flags.set(RE::HitData::Flag::kFatal);
			Tried entry{ .attacker = a_attacker->GetFormID(), .victim = a_victim->GetFormID(), .at = Clock::now() };
			entry.blow.damage = a_hit->healthDamage;
			entry.blow.kind = a_melee ? Protocol::HitKind::kMelee : Protocol::HitKind::kRanged;
			entry.blow.weapon = a_hit->weapon.object ? a_hit->weapon.object->GetFormID() : 0;
			if (a_hit->attackData && a_hit->attackData->event.size() <= Protocol::MAX_ATTACK_EVENT_LENGTH) {
				entry.blow.attack = a_hit->attackData->event.c_str();
			}
			entry.blow.flags = a_hit->flags.underlying() & PlayerHits::HitFlag::kCarried;
			const std::scoped_lock l{ lock };
			std::erase_if(tried, [&](const Tried& a_tried) { return (a_tried.attacker == entry.attacker && a_tried.victim == entry.victim) || entry.at - a_tried.at >= TRIED_FOR; });
			if (tried.size() < TRIED_MAX) {
				tried.push_back(std::move(entry));
			}
		}

		// As the engine's handler does before its kill: one left waiting would kill the actor again later (+D3C440).
		void ClearWaitingKill(RE::Actor* a_actor)
		{
			static REL::Relocation<KillWaitsFn>    waits{ KILL_WAITS };
			static REL::Relocation<ClearWaitingFn> clear{ CLEAR_WAITING };
			if (waits(a_actor)) {
				clear(a_actor->currentProcess);
			}
		}

		enum class Whose
		{
			kNotHeld,
			kOurPlayer,
			kStandIn,
		};

		Whose HeldFor(const RE::Actor* a_actor)
		{
			const std::scoped_lock l{ lock };
			if (holds && a_actor->IsPlayerRef()) {
				return Whose::kOurPlayer;
			}
			return std::ranges::find(standIns, a_actor->GetFormID()) != standIns.end() ? Whose::kStandIn : Whose::kNotHeld;
		}

		// Nothing left for the engine to kill them with: neither who is at it, whom this returns, nor a kill that waits.
		RE::ObjectRefHandle TakeKiller(RE::Actor* a_actor)
		{
			const auto by = std::exchange(a_actor->myKiller, {}).get();
			ClearWaitingKill(a_actor);
			return by ? static_cast<RE::TESObjectREFR*>(by.get())->GetHandle() : RE::ObjectRefHandle{};
		}

		void LogWord(std::string_view a_word, const RE::Actor* a_actor, const RE::ObjectRefHandle& a_by, Whose a_whose)
		{
			auto& count = a_whose == Whose::kNotHeld ? wordsPassed : wordsHeld;
			if (count.fetch_add(1, std::memory_order_relaxed) < WORDS_LOGGED) {
				const auto by = a_by.get();
				REX::INFO("CreatureKills: a clip says {} for {:08X} ({}), by {:08X}: {}", a_word, a_actor->GetFormID(),
					a_actor->IsPlayerRef() ? "our player" : a_whose == Whose::kStandIn ? "a friend's stand-in" : "an NPC", by ? by->GetFormID() : 0, a_whose == Whose::kNotHeld ? "passed on" : "held");
			}
		}

		void SayWord(KillPairs::Word a_word, const RE::ObjectRefHandle& a_by)
		{
			const std::scoped_lock l{ lock };
			if (holds) {  // not once a load has let go of it all meanwhile
				words.Say(a_word, a_by);
			}
		}

		// The game's functions are called without our lock: PARTNER takes the scene manager's.
		bool KillActorHook(void* a_handler, RE::Actor* a_actor, const RE::BSFixedString& a_text)
		{
			if (!a_actor) {
				return originalKillActor(a_handler, a_actor, a_text);
			}
			// Who is at it is known only while the pair is on.
			static REL::Relocation<PartnerFn> partner{ PARTNER };
			const auto                        whose = HeldFor(a_actor);
			const auto                        with = partner(a_actor);
			const auto                        by = with ? static_cast<RE::TESObjectREFR*>(with)->GetHandle() : RE::ObjectRefHandle{};
			LogWord("KillActor", a_actor, by, whose);
			if (whose == Whose::kNotHeld) {
				return originalKillActor(a_handler, a_actor, a_text);
			}
			ClearWaitingKill(a_actor);
			if (whose == Whose::kStandIn) {
				standInKills.fetch_add(1, std::memory_order_relaxed);
			} else {
				SayWord(KillPairs::Word::kKillActor, by);
			}
			return true;
		}

		bool MoveEndHook(void* a_handler, RE::Actor* a_actor, const RE::BSFixedString& a_text)
		{
			if (!a_actor) {
				return originalMoveEnd(a_handler, a_actor, a_text);
			}
			const auto whose = HeldFor(a_actor);
			if (whose == Whose::kNotHeld) {
				const auto named = a_actor->myKiller.get();
				LogWord("KillMoveEnd", a_actor, named ? static_cast<RE::TESObjectREFR*>(named.get())->GetHandle() : RE::ObjectRefHandle{}, whose);
				return originalMoveEnd(a_handler, a_actor, a_text);
			}
			const auto by = TakeKiller(a_actor);
			LogWord("KillMoveEnd", a_actor, by, whose);
			endsHeld.fetch_add(by ? 1 : 0, std::memory_order_relaxed);
			if (whose == Whose::kOurPlayer) {
				SayWord(KillPairs::Word::kMoveEnd, by);
			}
			return originalMoveEnd(a_handler, a_actor, a_text);
		}

		bool Allowed()
		{
			return originalCondition && originalCanBeKilled && originalTryBlow && originalKillActor && originalMoveEnd && HostRules::InSession() && HostRules::Get().creatureKillMoves;
		}

		float HealthOf(RE::PlayerCharacter* a_player)
		{
			const auto values = RE::ActorValue::GetSingleton();
			return values && values->health ? static_cast<const RE::ActorValueOwner&>(*a_player).GetActorValue(*values->health) : 0.0f;
		}

		// What the clip said since the last look.
		void TakeNoted(Clock::time_point a_now)
		{
			const std::scoped_lock l{ lock };
			if (words.TakeFresh()) {
				held.Note(a_now);
			}
			words.Settle(held.Busy(a_now));
		}

		// A pair that ended without its last word leaves the engine its mark of who kills them, and maybe a kill that waits.
		void ClearAfterPairs(RE::PlayerCharacter* a_player, Clock::time_point a_now)
		{
			const auto look = [&](RE::Actor* a_actor) {
				if (pairs[a_actor->GetFormID()].Look(SyncAnimProbe::InPair(a_actor), a_now)) {
					Cut(a_actor);
				}
			};
			look(a_player);
			for (const auto& other : RemotePlayers::List()) {
				if (other.actor) {
					look(other.actor);
				}
			}
		}

		void FillBoard(RE::PlayerCharacter* a_player, const KillPairs::Vitals& a_ours, bool a_on, bool a_withFriends, Clock::time_point a_now)
		{
			KillPairs::Board           next;
			std::vector<std::uint32_t> copies;
			for (const auto& other : RemotePlayers::List()) {
				if (!other.actor) {
					continue;
				}
				copies.push_back(other.actor->GetFormID());
				const auto heard = friends.find(other.id);
				if (a_on && heard != friends.end() && heard->second.vitals.free && a_now - heard->second.at < KillPairs::VITALS_FRESH && !other.loading &&
					!SyncAnimProbe::InPair(other.actor)) {
					next.victims.push_back({ other.actor->GetFormID(), heard->second.vitals.health });
				}
			}
			if (a_on && a_ours.free) {
				next.victims.push_back({ a_player->GetFormID(), a_ours.health });
			}
			if (const auto lists = next.victims.empty() ? nullptr : RE::ProcessLists::GetSingleton()) {
				for (const auto& handle : lists->highActorHandles) {
					const auto actor = handle.get();
					if (!actor || actor->IsPlayerRef() || Puppets::IsRegistered(actor.get())) {
						continue;
					}
					if (const auto id = NpcSync::SessionId(actor->GetFormID()); id != 0 && NpcSync::RunsLocally(id)) {
						next.attackers.push_back(actor->GetFormID());
					}
				}
			}
			const std::scoped_lock l{ lock };
			next.refusals = std::move(board.refusals);
			std::erase_if(next.refusals, [&](const KillPairs::Refusal& a_refusal) { return a_now >= a_refusal.until; });
			board = std::move(next);
			standIns = std::move(copies);
			holds = a_withFriends;
		}
	}

	void Install()
	{
		if (originalCondition) {
			return;
		}
		const auto function = RE::SCRIPT_FUNCTION::LocateScriptCommand("ShouldAttackKill");
		const auto canBeKilled = HookChain::Site(SHOULD_KILL.id(), CAN_BE_KILLED_CALL, CAN_BE_KILLED.address());
		const auto tryBlow = HookChain::Site(SHOULD_KILL.id(), TRY_BLOW_CALL, TRY_BLOW.address());
		const auto killActor = RE::VTABLE::KillActorHandler[0].address() + sizeof(void*) * HANDLER_CALL;
		const auto moveEnd = RE::VTABLE::KillMoveEndHandler[0].address() + sizeof(void*) * HANDLER_CALL;
		// All or none: with one missing, a move could begin that nobody ends as it should.
		if (!function || !function->conditionFunction || REL::GetTrampoline().free_size() < CALL_STUB * 2) {
			REX::WARN("CreatureKills: the game's ShouldAttackKill condition wasn't found, or there is no room for the hooks; no creature's kill move plays on a player");
			return;
		}
		const auto condition = reinterpret_cast<std::uintptr_t>(std::addressof(function->conditionFunction));
		if (!HookChain::Note(HookChain::AtSlot(*reinterpret_cast<const std::uintptr_t*>(condition), KILL_CONDITION.address()), "CreatureKills: the ShouldAttackKill condition") ||
			!HookChain::Note(HookChain::AtCall(canBeKilled, CAN_BE_KILLED.address()), "CreatureKills: whether the target may be killed") ||
			!HookChain::Note(HookChain::AtCall(tryBlow, TRY_BLOW.address()), "CreatureKills: the blow tried for a kill move") ||
			!HookChain::Note(HookChain::AtSlot(*reinterpret_cast<const std::uintptr_t*>(killActor), KILL_ACTOR.address()), "CreatureKills: a clip's kill") ||
			!HookChain::Note(HookChain::AtSlot(*reinterpret_cast<const std::uintptr_t*>(moveEnd), KILL_MOVE_END.address()), "CreatureKills: the end of a kill move")) {
			REX::WARN("CreatureKills: the game's kill moves aren't where 1.11.240 has them (another plugin's patch?); left as they are, and no creature's plays on a player");
			return;
		}
		// Each original is set before its patch can be called: nothing asks before the condition's is in, the last of them.
		originalCanBeKilled = reinterpret_cast<CanBeKilledFn>(REL::GetTrampoline().write_call<5>(canBeKilled, &CanBeKilledHook));
		originalTryBlow = reinterpret_cast<TryBlowFn>(REL::GetTrampoline().write_call<5>(tryBlow, &TryBlowHook));
		originalKillActor = *reinterpret_cast<HandlerFn*>(killActor);
		REL::WriteSafeData(killActor, reinterpret_cast<std::uintptr_t>(&KillActorHook));
		originalMoveEnd = *reinterpret_cast<HandlerFn*>(moveEnd);
		REL::WriteSafeData(moveEnd, reinterpret_cast<std::uintptr_t>(&MoveEndHook));
		originalCondition = function->conditionFunction;
		REL::WriteSafeData(condition, reinterpret_cast<std::uintptr_t>(&ConditionHook));
		REX::INFO("CreatureKills: a creature's kill move can play on a player its blow would put down");
	}

	void OnVitals(const Protocol::PlayerVitals& a_vitals)
	{
		friends[a_vitals.playerId] = { { a_vitals.health, a_vitals.free }, Clock::now() };
	}

	void Frame(bool a_withFriends, bool a_free)
	{
		const auto now = Clock::now();
		const auto player = RE::PlayerCharacter::GetSingleton();
		if (!player) {
			return;
		}
		TakeNoted(now);
		ClearAfterPairs(player, now);
		if (held.Due(SyncAnimProbe::InPair(player), Downed::IsDown() || player->IsDead(false), now)) {
			const auto                     ref = [] {
				const std::scoped_lock l{ lock };
				return words.TakeKiller();
			}().get();
			const auto                     by = ref ? ref->As<RE::Actor>() : nullptr;
			static REL::Relocation<KillFn> kill{ KILL };
			REX::INFO("CreatureKills: the kill move on our player is over: down now, by {:08X} ({} so far)", by ? by->GetFormID() : 0, ++done);
			kill(player, by, 0.0, 1, by ? 1 : 0);
		}
		const bool              on = a_withFriends && Allowed();
		const KillPairs::Vitals ours{ HealthOf(player) / (std::max)(RealHits::TakenMult(player, false), 0.01f), on && a_free && !held.Busy(now) };
		if (on && KillPairs::SayVitals(said, ours, now)) {
			said = { ours, now };
			outgoing = Protocol::PlayerVitals{ 0, (std::max)(ours.health, 0.0f), ours.free };
		}
		if (now >= nextBoard) {
			nextBoard = now + BOARD_EVERY;
			FillBoard(player, ours, on, a_withFriends, now);
		}
	}

	std::optional<Protocol::PlayerVitals> TakeVitals()
	{
		return std::exchange(outgoing, std::nullopt);
	}

	std::optional<Protocol::KillBlow> TakeBlow(const RE::Actor* a_attacker, const RE::Actor* a_victim)
	{
		const std::scoped_lock l{ lock };
		const auto             it = std::ranges::find_if(tried, [&](const Tried& a_tried) { return a_tried.attacker == a_attacker->GetFormID() && a_tried.victim == a_victim->GetFormID(); });
		if (it == tried.end()) {
			return std::nullopt;
		}
		auto blow = std::move(it->blow);
		tried.erase(it);
		return blow;
	}

	bool WouldPutDown(RE::Actor* a_attacker, std::uint32_t a_attackerId, const Protocol::KillBlow& a_blow)
	{
		const auto          player = RE::PlayerCharacter::GetSingleton();
		Protocol::PlayerHit hit;
		hit.damage = a_blow.damage;
		hit.attacker = a_attackerId;
		hit.kind = a_blow.kind;
		hit.weapon = a_blow.weapon;
		hit.attack = a_blow.attack;
		hit.flags = a_blow.flags;
		const auto takes = player ? RealHits::WouldTake(player, a_attacker, hit) : std::nullopt;
		const bool down = takes && KillPairs::PutsDown(*takes * RealHits::TakenMult(player, false), HealthOf(player));
		if (!down && ++tooWeak <= 20) {
			REX::INFO("CreatureKills: {:08X}'s blow would take {:.1f} of our {:.1f} health (their stand-in's {:.1f}): no kill move", a_attackerId,
				takes ? *takes * RealHits::TakenMult(player, false) : -1.0f, player ? HealthOf(player) : 0.0f, a_blow.damage);
		}
		return down;
	}

	void Refused(std::uint32_t a_attacker, std::uint32_t a_victim)
	{
		++refused;
		const std::scoped_lock l{ lock };
		std::erase_if(board.refusals, [&](const KillPairs::Refusal& a_refusal) { return a_refusal.attacker == a_attacker && a_refusal.victim == a_victim; });
		board.refusals.push_back({ a_attacker, a_victim, Clock::now() + KillPairs::REFUSED_FOR });
	}

	void Cut(RE::Actor* a_actor)
	{
		if (a_actor && originalMoveEnd && HeldFor(a_actor) != Whose::kNotHeld) {
			(void)TakeKiller(a_actor);
		}
	}

	bool Busy()
	{
		return held.Busy(Clock::now());
	}

	void BeforeSaveOrLoad(bool a_save)
	{
		TakeNoted(Clock::now());
		if (a_save) {
			held.BeforeSave(Clock::now());
			return;
		}
		held.Forget();
		pairs.clear();
		friends.clear();
		said.reset();
		outgoing.reset();
		const std::scoped_lock l{ lock };
		board = {};
		tried.clear();
		words.Forget();
		standIns.clear();
		holds = false;
	}

	void AfterSave()
	{
		held.AfterSave();
	}

	std::string Describe()
	{
		std::size_t attackers = 0, victims = 0;
		{
			const std::scoped_lock l{ lock };
			attackers = board.attackers.size();
			victims = board.victims.size();
		}
		return std::format("creatureKills: on={} asked={} yes={} refused={} tooWeak={} done={} standInKills={} endsHeld={} busy={} attackers={} victims={}", Allowed(), asked.load(), answeredYes.load(), refused, tooWeak,
			done, standInKills.load(), endsHeld.load(), Busy(), attackers, victims);
	}
}
