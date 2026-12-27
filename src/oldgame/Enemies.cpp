#include "oldgame/Enemies.h"

#include "Protocol.h"
#include "oldgame/Engine.h"

#include <chrono>
#include <mutex>
#include <unordered_map>
#include <utility>

namespace OldGame::Enemies
{
	namespace
	{
		using namespace std::chrono_literals;
		using EnemyRules::Why;

		constexpr auto        JUDGE_EVERY = 1s;  // whether one is shared, looked at again
		constexpr std::size_t MAX_HITS = 1024;

		// One loaded here that a plugin placed.
		struct Known
		{
			RE::ActorHandle   actor;
			Why               why = Why::kNotPlaced;
			Clock::time_point nextJudge{};
		};

		EnemyRules::Share                        share;
		std::unordered_map<std::uint32_t, Known> known;

		std::mutex                 hitLock;
		std::vector<std::uint32_t> hits;  // whom our player hit since the last frame

		// Any thread. The event names who was hit and who hit, but one sent with the hit's data may leave both to it (current
		// +52D0B0, ID 2201638, and old +4361A0, ID 1133049), so the data's own two handles stand in for them.
		class HitSink final : public RE::BSTEventSink<RE::TESHitEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::TESHitEvent& a_event, RE::BSTEventSource<RE::TESHitEvent>*) override
			{
				std::uint32_t target = a_event.target ? a_event.target->GetFormID() : 0;
				std::uint32_t cause = a_event.cause ? a_event.cause->GetFormID() : 0;
				if (a_event.usesHitData && (target == 0 || cause == 0)) {
					const auto hit = a_event.hitData.target.get();
					const auto by = a_event.hitData.aggressor.get();
					target = target != 0 ? target : hit ? hit->GetFormID() : 0;
					cause = cause != 0 ? cause : by ? by->GetFormID() : 0;
				}
				if (cause == Protocol::PLAYER_REF_ID && Protocol::IsShareableRef(target)) {
					const std::scoped_lock l{ hitLock };
					if (hits.size() < MAX_HITS) {
						hits.push_back(target);
					}
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		const RE::ActorValueInfo* Health()
		{
			const auto values = RE::ActorValue::GetSingleton();
			return values ? values->health : nullptr;
		}

		// Loaded in the world, with a body.
		bool InView(const RE::Actor& a_actor)
		{
			constexpr std::uint32_t GONE = (1u << 5) | (1u << 11);  // deleted, disabled
			return a_actor.parentCell && (a_actor.formFlags & GONE) == 0 && a_actor.Get3D();
		}

		std::int32_t LifeOf(const RE::Actor& a_actor)
		{
			return static_cast<std::int32_t>(static_cast<const RE::ActorState&>(a_actor).lifeState);
		}

		// Whether a living one is shared.
		Why Judge(RE::Actor& a_actor)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto base = a_actor.GetObjectReference();
			const auto health = Health();
			if (!player || !base || base->GetFormType() != RE::ENUM_FORM_ID::kNPC_ || !health) {
				return Why::kNoHealth;
			}
			static Runtime::Relocation<void (*)(RE::Actor*)> calculate{ Engine::CALCULATE_PROTECTED };
			calculate(&a_actor);  // the two flags as they stand now, a quest's alias counted in
			using Flag = RE::Actor::BOOL_FLAGS;
			const auto&        npc = static_cast<const RE::TESNPC&>(*base);
			EnemyRules::Traits traits;
			traits.placed = Protocol::IsShareableRef(a_actor.GetFormID());
			traits.essential = a_actor.boolFlags.any(Flag::kEssential) || npc.IsEssential();
			traits.guarded = a_actor.boolFlags.any(Flag::kProtected) || npc.IsProtected();
			traits.unique = npc.IsUnique();
			traits.hostile = a_actor.GetHostileToActor(player);
			traits.hasHealth = Protocol::SharableMaximum(static_cast<RE::ActorValueOwner&>(a_actor).GetPermanentActorValue(*health));
			return EnemyRules::Judge(traits);
		}

		// One of ours by its number, if it is still there.
		RE::NiPointer<RE::Actor> Find(std::uint32_t a_id)
		{
			const auto it = known.find(a_id);
			auto       actor = it != known.end() ? it->second.actor.get() : nullptr;
			return actor && actor->GetFormID() == a_id && InView(*actor) ? actor : nullptr;
		}

		class Game final : public EnemyRules::World
		{
		public:
			std::optional<float> Change(std::uint32_t a_id, float a_by) override
			{
				const auto actor = Find(a_id);
				const auto health = Health();
				if (!actor || !health || EnemyRules::Dead(LifeOf(*actor)) || !std::isfinite(a_by)) {
					return std::nullopt;
				}
				auto& values = static_cast<RE::ActorValueOwner&>(*actor);
				if (a_by < 0.0f) {
					values.ModActorValue(RE::ACTOR_VALUE_MODIFIER::kDamage, *health, a_by);
				} else if (a_by > 0.0f) {
					values.RestoreActorValue(*health, a_by);
				}
				return values.GetActorValue(*health);
			}

			Why Kill(std::uint32_t a_id) override
			{
				const auto actor = Find(a_id);
				if (!actor || EnemyRules::Dead(LifeOf(*actor))) {
					return Why::kShared;  // nothing left to kill
				}
				if (const auto why = Judge(*actor); why != Why::kShared) {
					return why;
				}
				// As the console calls it, naming nobody: then it is no kill of our player's, and the engine itself spares an essential
				// or protected one.
				static Runtime::Relocation<void (*)(RE::Actor*, RE::Actor*, float, bool, bool)> kill{ Engine::KILL };
				kill(actor.get(), nullptr, 0.0f, true, false);
				return Why::kShared;
			}
		};

		void Log()
		{
			for (const auto& line : share.TakeLines()) {
				REX::INFO("Old game: enemies: {}", line);
			}
		}
	}

	bool Install()
	{
		const auto source = RE::TESHitEvent::GetEventSource();
		if (!source) {
			REX::ERROR("Old game: the game's hit event has no source, so enemies are not shared this run");
			return false;
		}
		static auto& sink = *new HitSink();  // never destroyed: the game keeps its address
		source->RegisterSink(&sink);
		return true;
	}

	void Welcomed(std::uint32_t a_local, std::uint64_t a_session, Clock::time_point a_now)
	{
		share.Welcomed(a_local, a_session, a_now);
	}

	void Left(Clock::time_point a_now)
	{
		share.Left(a_now);
	}

	void Hear(std::span<const std::uint8_t> a_data, Clock::time_point a_now)
	{
		share.Hear(a_data, a_now);
	}

	void BeforeLoad(Clock::time_point a_now)
	{
		known.clear();
		share.BeforeLoad(a_now);
		const std::scoped_lock l{ hitLock };
		hits.clear();
	}

	void Loaded(Clock::time_point a_now)
	{
		share.Loaded(a_now);
	}

	void Frame(Clock::time_point a_now)
	{
		const auto lists = RE::ProcessLists::GetSingleton();
		const auto health = Health();
		if (!lists || !health) {
			return;
		}
		for (const auto& handle : lists->highActorHandles) {
			const auto actor = handle.get();
			if (actor && Protocol::IsShareableRef(actor->GetFormID()) && InView(*actor)) {
				known.try_emplace(actor->GetFormID(), Known{ .actor = handle });
			}
		}
		// One seen once is read for as long as it is loaded: a body leaves that list.
		std::vector<EnemyRules::Reading> readings;
		readings.reserve(known.size());
		std::erase_if(known, [&](auto& a_entry) {
			auto& [id, one] = a_entry;
			const auto actor = Find(id);
			if (!actor) {
				return true;
			}
			EnemyRules::Reading reading;
			reading.id = id;
			reading.life = LifeOf(*actor);
			if (EnemyRules::Dead(reading.life)) {
				const auto killer = actor->myKiller.get();
				reading.byPlayer = killer && killer->GetFormID() == Protocol::PLAYER_REF_ID;
			} else if (a_now >= one.nextJudge) {
				one.nextJudge = a_now + JUDGE_EVERY;
				one.why = Judge(*actor);
			}
			reading.why = one.why;
			const auto& values = static_cast<const RE::ActorValueOwner&>(*actor);
			reading.health = values.GetActorValue(*health);
			reading.maximum = values.GetPermanentActorValue(*health);
			readings.push_back(reading);
			return false;
		});
		std::vector<std::uint32_t> struck;
		{
			const std::scoped_lock l{ hitLock };
			struck.swap(hits);
		}
		Game game;
		share.Frame(readings, struck, a_now, game);
		Log();
	}

	std::vector<RE::ActorHandle> Handles()
	{
		std::vector<RE::ActorHandle> out;
		out.reserve(known.size());
		for (const auto& [id, one] : known) {
			out.push_back(one.actor);
		}
		return out;
	}

	std::string_view Describe(std::uint32_t a_id)
	{
		const auto it = known.find(a_id);
		return it != known.end() ? EnemyRules::Name(it->second.why) : "not looked at";
	}

	std::vector<std::vector<std::uint8_t>> TakeOut()
	{
		return share.TakeOut();
	}
}
