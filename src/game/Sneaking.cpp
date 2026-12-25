#include "game/Sneaking.h"

#include "game/GameStop.h"
#include "game/HookChain.h"
#include "game/NpcSync.h"
#include "game/RemotePlayers.h"
#include "game/SaveGuard.h"
#include "game/SneakRules.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <format>
#include <map>
#include <utility>

namespace Sneaking
{
	namespace
	{
		using Clock = SneakRules::Clock;
		using Data = RE::DetectionFormulaData;
		using Point = RE::BGSEntryPoint::ENTRY_POINT;

		bool                                         started = false;
		SneakRules::SelfTeller                       teller;
		std::optional<Protocol::SneakSelf>           ours;  // as last read
		std::map<std::uint32_t, Protocol::SneakSelf> theirs;
		SneakRules::Watch                            watch;
		SneakRules::Words                            words;
		Clock::time_point                            nextLook{};
		std::vector<std::vector<std::uint8_t>>       outgoing;

		// Read by the hooks, on the engine's threads.
		SneakRules::Friends        friends;
		SneakRules::Sights         sights;
		std::atomic<bool>          anyFriend{ false };
		std::atomic<std::uint64_t> reckoned{ 0 };  // sums given a friend's numbers
		std::atomic<std::uint64_t> attacks{ 0 };   // our sneak attack told a runner's word
		std::atomic<std::uint64_t> eyes{ 0 };      // the HIDDEN line told one
		std::atomic<std::uint64_t> asides{ 0 };    // a friend's companion left out of it

		// 1.11.240, by Address Library ID.
		constexpr REL::ID     SUM{ 2208963 };              // the detection's sum (+6C8770): (observer, target, DetectionFormulaData*)
		constexpr REL::ID     LEVEL{ 2230190 };            // what an actor has noticed of another (+C97060): (observer, target, kind)
		constexpr REL::ID     HIGHEST{ 2234111 };          // the most any actor near has noticed of one (+DB66B0): (ProcessLists, target, int* count)
		constexpr REL::ID     SIGHT{ 2230184 };            // what an actor has noticed of another, whole (+C96E40): (observer, target, kind), none when nothing
		constexpr REL::ID     PERKS{ 2206243 };            // BGSEntryPoint::HandleEntryPoint (+618860)
		constexpr REL::ID     COMMANDER{ 2230082 };        // who commands an actor (+C8D970): (actor, handle*)
		constexpr REL::ID     MOVES{ 2230406 };            // whether an actor goes at 5 a second or more (+CA6860), as +CC00C0 asks of the target
		constexpr REL::ID     RUNS{ 2229629 };             // whether at a run's pace (+C5B6C0), asked there too
		constexpr std::size_t CALL_STUB = 14;              // what a write_call<5> takes of the trampoline (sites sharing a hook share it)

		struct Site
		{
			std::uint64_t  function;
			std::ptrdiff_t offset;
		};
		// The sum's four callers, each right after +CC00C0 (ID 2230824) read both actors: the detection of one target
		// (+C98900), and three that ask for it alone (+C98F10, +C98FC0, +C990B0).
		constexpr std::array SUM_CALLS{ Site{ 2230213, 0x74 }, Site{ 2230214, 0x73 }, Site{ 2230215, 0xA5 }, Site{ 2230216, 0x71 } };
		constexpr std::array MOVING_CALL{ Site{ 2208963, 0x30C } };                        // the sum asks the target's perks on being seen moving (entry point 30)
		constexpr std::array ATTACK_CALLS{ Site{ 2236864, 0x427 }, Site{ 2236864, 0x47C } };  // a hit's sneak attack bonus (+E39D20), for the player at the keyboard alone
		constexpr std::array EYE_CALL{ Site{ 2233096, 0x10A } };                           // the HIDDEN and CAUTION line (+D70020)
		constexpr std::array SIGHT_CALL{ Site{ 2234111, 0x1AD } };                         // HIGHEST's look at each actor near; one with nothing noticed is passed over

		using SumFn = void (*)(RE::Actor*, RE::Actor*, Data*);
		using PerkFn = void (*)(Point, RE::Actor*, const RE::BGSObjectInstance*, float*);
		using LevelFn = std::int32_t (*)(RE::Actor*, RE::Actor*, std::int32_t);
		using HighestFn = std::int32_t (*)(void*, RE::Actor*, std::int32_t*);
		using SightFn = void* (*)(RE::Actor*, RE::Actor*, std::int32_t);
		SightFn   originalSight = nullptr;
		SumFn     originalSum = nullptr;
		PerkFn    originalPerk = nullptr;
		LevelFn   originalLevel = nullptr;
		HighestFn originalHighest = nullptr;

		void SumHook(RE::Actor* a_observer, RE::Actor* a_target, Data* a_data)
		{
			if (a_target && a_data && anyFriend.load(std::memory_order_acquire)) {
				if (const auto self = friends.Of(a_target->GetFormID())) {
					auto&      d = *a_data;
					const auto now = SneakRules::Theirs(*self, { .agility = d.targetAgility,
																  .sneak = d.targetSneakSkill,
																  .light = d.lightLevel,
																  .seenLight = d.modifiedLightLevel,
																  .weight = d.targetEquippedWeight,
																  .noise = d.targetMovementNoiseMult,
																  .visibility = d.targetVisibility,
																  .sightRange = d.visualDetectionDistance,
																  .unseen = d.targetInvisible,
																  .moving = d.targetMoving,
																  .running = d.targetRunning,
																  .sneaking = d.targetSneaking });
					d.targetAgility = now.agility;
					d.targetSneakSkill = now.sneak;
					d.lightLevel = now.light;
					d.modifiedLightLevel = now.seenLight;
					d.targetEquippedWeight = now.weight;
					d.targetMovementNoiseMult = now.noise;
					d.targetVisibility = now.visibility;
					d.visualDetectionDistance = now.sightRange;
					d.targetInvisible = now.unseen;
					d.targetMoving = now.moving;
					d.targetRunning = now.running;
					reckoned.fetch_add(1, std::memory_order_relaxed);
				}
			}
			originalSum(a_observer, a_target, a_data);
		}

		// The stand-in has none of its friend's perks, so the engine's answer is theirs times what the friend's game reckoned.
		void MovingHook(Point a_point, RE::Actor* a_target, const RE::BGSObjectInstance* a_observer, float* a_value)
		{
			originalPerk(a_point, a_target, a_observer, a_value);
			if (a_target && a_value && anyFriend.load(std::memory_order_acquire)) {
				if (const auto self = friends.Of(a_target->GetFormID())) {
					*a_value *= self->moving;
				}
			}
		}

		std::int32_t AttackHook(RE::Actor* a_target, RE::Actor* a_attacker, std::int32_t a_kind)
		{
			const auto own = originalLevel(a_target, a_attacker, a_kind);
			if (!a_target || !a_attacker || !a_attacker->IsPlayerRef()) {
				return own;
			}
			const auto word = sights.Of(a_target->GetFormID());
			if (word) {
				attacks.fetch_add(1, std::memory_order_relaxed);
			}
			return SneakRules::ForSneakAttack(own, word);
		}

		std::int32_t EyeHook(void* a_lists, RE::Actor* a_player, std::int32_t* a_count)
		{
			const auto own = originalHighest(a_lists, a_player, a_count);
			const auto word = a_player && a_player->IsPlayerRef() ? sights.Most() : std::nullopt;
			if (word) {
				eyes.fetch_add(1, std::memory_order_relaxed);
			}
			return SneakRules::ForEye(own, word);
		}

		// A friend's companion is no teammate here, so the engine takes the copy at our player's side for a stranger who sees them.
		void* SightHook(RE::Actor* a_observer, RE::Actor* a_target, std::int32_t a_kind)
		{
			if (a_observer && a_target && a_target->IsPlayerRef() && sights.Aside(a_observer->GetFormID())) {
				asides.fetch_add(1, std::memory_order_relaxed);
				return nullptr;
			}
			return originalSight(a_observer, a_target, a_kind);
		}

		// Whether every one of a_sites calls a_expected, or one hook of another plugin's that all of them share.
		template <std::size_t N>
		bool Whole(const std::array<Site, N>& a_sites, REL::ID a_expected, std::string_view a_what)
		{
			std::array<HookChain::Found, N> found{};
			for (std::size_t i = 0; i < N; ++i) {
				found[i] = HookChain::AtCall(HookChain::Site(a_sites[i].function, a_sites[i].offset, a_expected.address()), a_expected.address());
				if (!found[i].Chains() || found[i].function != found[0].function) {
					REX::WARN("Sneaking: {} is not where 1.11.240 has it (another plugin's patch?); left as it is", a_what);
					return false;
				}
			}
			return std::ranges::all_of(found, [&](const auto& a_found) { return HookChain::Note(a_found, a_what); });
		}

		template <class Fn, std::size_t N>
		void Hook(const std::array<Site, N>& a_sites, REL::ID a_expected, Fn a_hook, Fn& a_original)
		{
			auto& trampoline = REL::GetTrampoline();
			for (const auto& site : a_sites) {
				// The first call's old target is the original, set before any other site of it leads here.
				const auto was = trampoline.write_call<5>(HookChain::Site(site.function, site.offset, a_expected.address()), a_hook);
				if (!a_original) {
					a_original = reinterpret_cast<Fn>(was);
				}
			}
		}

		// ---- our player ----

		// What the detection would read of our player (+CC00C0), its perks reckoned in here: the friends' games have a stand-in
		// with none of them. The engine asks those of the observer too; ours is asked of our player.
		std::optional<Protocol::SneakSelf> ReadOurs()
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto values = RE::ActorValue::GetSingleton();
			if (!player || !values || !player->Get3D() || !player->currentProcess || !player->currentProcess->high) {
				return std::nullopt;
			}
			using SneakRules::Sound;
			const auto                  value = [&](RE::ActorValueInfo* a_info, float a_else) { return a_info ? Sound(player->GetActorValue(*a_info), a_else) : a_else; };
			const RE::BGSObjectInstance observer{ player, nullptr };
			const auto                  perks = [&](Point a_point, float a_value) {
				RE::BGSEntryPoint::HandleEntryPoint(a_point, player, &observer, &a_value);
				return a_value;
			};
			Protocol::SneakSelf self;
			self.agility = value(values->agility, 0.0f);
			self.sneak = Sound(perks(Point::kModDetectionSneakSkill, value(values->sneak, 0.0f)), 0.0f);
			self.noise = value(values->movementNoiseMult, 1.0f);
			self.weight = (std::max)(0.0f, Sound(player->equippedWeight, 0.0f));  // below 0: not counted yet
			self.light = Sound(player->currentProcess->high->lightLevel, 0.0f);
			// What perks add to a number and what they take it times, from two numbers.
			self.lightPlus = Sound(perks(Point::kModDetectionLight, 0.0f), 0.0f);
			self.lightTimes = Sound((perks(Point::kModDetectionLight, 100.0f) - self.lightPlus) / 100.0f, 1.0f);
			self.moving = Sound(perks(Point::kModDetectionMovement, 1.0f), 1.0f);
			self.unseen = std::clamp(value(values->invisibility, 0.0f), 0.0f, 100.0f);
			float lightFoot = 0.0f;
			RE::BGSEntryPoint::HandleEntryPoint(Point::kIgnoreRunningDuringDetection, player, &lightFoot);
			self.lightFoot = lightFoot != 0.0f;
			// A game that stands still keeps the speed it stopped with, while the friends' NPCs go on looking.
			if (!GameStop::Now()) {
				using AskFn = bool (*)(RE::Actor*);
				static REL::Relocation<AskFn> moves{ MOVES };
				static REL::Relocation<AskFn> runs{ RUNS };
				self.moves = moves(player);
				self.runs = runs(player);
			}
			return self;
		}

		std::string Say(const Protocol::SneakSelf& a_self)
		{
			return std::format("agility={:.0f} sneak={:.1f} noise={:.2f} weight={:.1f} light={:.0f} lightPerks=x{:.2f}{:+.1f} moving={:.2f} unseen={:.0f} lightFoot={} moves={} runs={}", a_self.agility,
				a_self.sneak, a_self.noise, a_self.weight, a_self.light, a_self.lightTimes, a_self.lightPlus, a_self.moving, a_self.unseen, a_self.lightFoot ? 1 : 0, a_self.moves ? 1 : 0, a_self.runs ? 1 : 0);
		}

		// ---- the tables, and the NPCs our game runs ----

		SneakRules::Onlooker OnlookerOf(RE::Actor* a_npc)
		{
			constexpr std::uint32_t TEAMMATE = 1u << 26;  // Actor +2D0, what GetPlayerTeammate reads
			SneakRules::Onlooker    out{ .dead = a_npc->IsDead(false), .teammate = (a_npc->niFlags.flags & TEAMMATE) != 0, .keptOffLine = a_npc->boolFlags.any(RE::Actor::BOOL_FLAGS::kDoNotShowOnStealthMeter) };
			if (a_npc->boolFlags.any(RE::Actor::BOOL_FLAGS::kIsCommandedActor)) {
				using CommanderFn = RE::ObjectRefHandle* (*)(RE::Actor*, RE::ObjectRefHandle*);
				static REL::Relocation<CommanderFn> commander{ COMMANDER };
				RE::ObjectRefHandle                 who;
				commander(a_npc, &who);
				out.commanded = who.get().get() == RE::PlayerCharacter::GetSingleton();
			}
			return out;
		}

		void ShowFriends(const std::vector<RemotePlayers::Info>& a_players)
		{
			std::vector<SneakRules::Friends::Entry> entries;
			for (const auto& player : a_players) {
				const auto it = theirs.find(player.id);
				if (player.actor && it != theirs.end() && entries.size() < SneakRules::Friends::MOST) {
					entries.push_back({ player.actor->GetFormID(), it->second });
				}
			}
			friends.Assign(entries);
			anyFriend.store(!entries.empty(), std::memory_order_release);
		}

		void ShowWords(Clock::time_point a_now)
		{
			std::vector<std::pair<std::uint32_t, std::int8_t>> ready;
			for (const auto& [ref, level] : words.Live(a_now, [](std::uint32_t a_ref) { return NpcSync::Owner(a_ref); })) {
				if (!NpcSync::Mirrored(ref)) {
					continue;
				}
				// Not of one that is dead here, or our own companion: its last word would hold the HIDDEN line up.
				const auto local = NpcSync::LocalRef(ref);
				if (const auto npc = SaveGuard::LookUp<RE::Actor>(local); npc && SneakRules::Counts(OnlookerOf(npc))) {
					ready.emplace_back(local, level);
				}
			}
			sights.Assign(ready);
		}

		void LookForFriends(const std::vector<RemotePlayers::Info>& a_players, Clock::time_point a_now)
		{
			static REL::Relocation<LevelFn>                   level{ LEVEL };
			std::vector<std::pair<std::uint32_t, RE::Actor*>> run;
			bool                                              listed = false;
			for (const auto& player : a_players) {
				if (!player.actor || !player.actor->Get3D() || player.actor->IsDead(false) || !player.actor->IsSneaking()) {
					continue;
				}
				if (!std::exchange(listed, true)) {
					run = NpcSync::RunHere();
				}
				Protocol::Sneak msg{ .kind = Protocol::Sneak::kSeen, .playerId = player.id };
				const auto      flush = [&] {
					if (!msg.npcs.empty()) {
						outgoing.push_back(Protocol::Encode(msg));
						msg.npcs.clear();
					}
				};
				for (const auto& [ref, npc] : run) {
					const auto onlooker = OnlookerOf(npc);
					if (onlooker.dead) {
						continue;
					}
					if (const auto news = watch.Look(player.id, ref, SneakRules::Counts(onlooker) ? level(npc, player.actor, 3) : Protocol::SNEAK_ASIDE, a_now)) {
						msg.npcs.push_back({ ref, *news });
						if (msg.npcs.size() == Protocol::MAX_SNEAK_SEEN) {
							flush();
						}
					}
				}
				flush();
			}
			watch.Forget(a_now);
		}
	}

	void Install()
	{
		if (originalSum || originalLevel || originalHighest) {
			return;
		}
		if (const auto room = REL::GetTrampoline().free_size(); room < 5 * CALL_STUB) {
			REX::WARN("Sneaking: no room for the hooks ({} bytes free); a friend is noticed by their stand-in's own sneaking", room);
			return;
		}
		// Both of the detection's, or neither: a friend's skill with a stand-in's perks would be half an answer.
		if (Whole(SUM_CALLS, SUM, "the detection's sum") && Whole(MOVING_CALL, PERKS, "the detection's perks on moving")) {
			Hook(MOVING_CALL, PERKS, &MovingHook, originalPerk);
			Hook(SUM_CALLS, SUM, &SumHook, originalSum);
		}
		if (Whole(ATTACK_CALLS, LEVEL, "the sneak attack's look at the target")) {
			Hook(ATTACK_CALLS, LEVEL, &AttackHook, originalLevel);
		}
		if (Whole(EYE_CALL, HIGHEST, "the hidden line's look at who is near")) {
			Hook(EYE_CALL, HIGHEST, &EyeHook, originalHighest);
		}
		if (Whole(SIGHT_CALL, SIGHT, "the hidden line's look at each one near")) {
			Hook(SIGHT_CALL, SIGHT, &SightHook, originalSight);
		}
		REX::INFO("Sneaking: hooked the detection {}, the sneak attack {}, the hidden line {}, who counts for it {}", originalSum ? 1 : 0, originalLevel ? 1 : 0, originalHighest ? 1 : 0, originalSight ? 1 : 0);
	}

	void Started()
	{
		started = true;
		teller.Clear();
		watch.Clear();
		words.Clear();
	}

	void Reset()
	{
		started = false;
		teller.Clear();
		ours.reset();
		theirs.clear();
		watch.Clear();
		words.Clear();
		outgoing.clear();
		friends.Assign({});
		anyFriend.store(false, std::memory_order_release);
		sights.Assign({});
	}

	void OnPlayerLeft(std::uint32_t a_id) { theirs.erase(a_id); }

	void Apply(const Protocol::Sneak& a_msg)
	{
		if (!started || a_msg.playerId == 0 || a_msg.playerId == NpcSync::LocalPlayer()) {
			return;
		}
		if (a_msg.kind == Protocol::Sneak::kSeen) {
			words.Heard(a_msg, Clock::now());
		} else if (theirs.insert_or_assign(a_msg.playerId, a_msg.self).second) {
			REX::INFO("Sneaking: player {} is noticed by their own: {}", a_msg.playerId, Say(a_msg.self));
		}
	}

	void Frame()
	{
		if (!started) {
			return;
		}
		const auto now = Clock::now();
		ShowWords(now);  // each frame: an NPC that changed hands has no word at once
		if (now < nextLook) {
			return;
		}
		nextLook = now + SneakRules::LOOK_EVERY;
		if (const auto self = ReadOurs()) {
			ours = self;
			if (teller.Say(*self)) {
				outgoing.push_back(Protocol::Encode(Protocol::Sneak{ .kind = Protocol::Sneak::kSelf, .self = *self }));
			}
		}
		const auto players = RemotePlayers::List();
		ShowFriends(players);
		LookForFriends(players, now);
	}

	std::vector<std::vector<std::uint8_t>> TakeOutgoing() { return std::exchange(outgoing, {}); }

	std::string Describe(std::uint32_t a_ref)
	{
		auto out = std::format("hooks=sum:{},attack:{},eye:{} reckoned={} attacks={} eyes={} asides={} watched={} ours=({})", originalSum ? 1 : 0, originalLevel ? 1 : 0, originalHighest ? 1 : 0,
			reckoned.load(), attacks.load(), eyes.load(), asides.load(), watch.Size(), ours ? Say(*ours) : "none");
		for (const auto& [player, self] : theirs) {
			out += std::format(" | player={} {}", player, Say(self));
		}
		const auto npc = a_ref != 0 ? SaveGuard::LookUp<RE::Actor>(NpcSync::LocalRef(a_ref)) : nullptr;
		if (npc && !npc->IsPlayerRef()) {
			static REL::Relocation<LevelFn> level{ LEVEL };
			const auto                      word = sights.Of(npc->GetFormID());
			out += std::format(" | npc={:08X} us={} word={}", a_ref, level(npc, RE::PlayerCharacter::GetSingleton(), 3), word ? std::to_string(*word) : sights.Aside(npc->GetFormID()) ? "aside" : "none");
			for (const auto& player : RemotePlayers::List()) {
				if (player.actor) {
					out += std::format(" player{}={}", player.id, level(npc, player.actor, 3));
				}
			}
		}
		return out;
	}
}
