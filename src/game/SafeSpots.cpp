#include "game/SafeSpots.h"

#include "game/DownRules.h"
#include "game/GameStop.h"
#include "game/InputLayers.h"
#include "game/RemotePlayers.h"
#include "game/Rides.h"
#include "game/Traps.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <utility>
#include <vector>

namespace SafeSpots
{
	namespace
	{
		using SafeSpot::Kind;
		using SafeSpot::Met;
		using SafeSpot::Point;

		constexpr float CHEST = 64.0f;          // above the feet: over kerbs and stairs, under a lintel
		constexpr float GROUND_ABOVE = 32.0f;   // the ground is looked for from this far above a place ...
		constexpr float GROUND_BELOW = 128.0f;  // ... to this far under it
		constexpr float PAST = 2.0f;            // a ray goes on this far behind what does not count
		constexpr int   PASSED = 24;            // such things one ray goes past
		constexpr int   LOOKS_A_FRAME = 8;      // of a search, each a sweep or a ray
		constexpr auto  CHAR_CONTROLLER = std::to_underlying(RE::COL_LAYER::kCharController);

		SafeSpot::Way               way;
		SafeSpot::Landing           landing;
		float                       landingHeading = 0.0f;
		SafeSpot::Clock::time_point lookedAt{};  // whether a place is due

		// A search over some frames: what each question was answered is kept, and the search goes over them again up to the first
		// one open. The questions come in the same order while the way is as it was; it begins anew when a look is added.
		struct Answer
		{
			Met  met;
			bool yes = false;
		};
		std::vector<Answer>  answers;
		std::optional<Point> answersFor;  // where our player lay

		std::chrono::duration<double, std::milli> longest{};   // frame of this search
		int                                       frames = 0;  // of it

		Point ToPoint(const RE::NiPoint3& a_at) { return { a_at.x, a_at.y, a_at.z }; }

		// What a sweep or a ray met belongs to.
		Kind KindOf(std::uint32_t a_layer, RE::TESObjectREFR* a_ref)
		{
			if (const auto kind = SafeSpot::KindOfLayer(a_layer)) {
				return *kind;
			}
			const auto base = a_ref ? a_ref->GetObjectReference() : nullptr;
			if (!base) {
				return Kind::kFixed;
			}
			using enum RE::ENUM_FORM_ID;
			switch (base->GetFormType()) {
			case kNPC_:
				return Kind::kActor;
			case kDOOR:
				{
					using BlockedFn = bool(RE::TESObjectREFR*);
					static REL::Relocation<BlockedFn> blocked{ REL::ID(2201146) };  // TESObjectREFR::IsActivationBlocked (+514430)
					const auto                        lock = a_ref->GetLock();
					const bool                        locked = lock && (lock->flags & std::to_underlying(RE::REFR_LOCK::Flags::kLocked));
					return !locked && !blocked(a_ref) ? Kind::kOpen : Kind::kShut;
				}
			case kACTI:
			case kTACT:
				return Kind::kActivator;
			case kMSTT:
			case kWEAP:
			case kARMO:
			case kAMMO:
			case kALCH:
			case kMISC:
			case kBOOK:
			case kKEYM:
			case kNOTE:
			case kINGR:
				return Kind::kLoose;
			default:
				return Kind::kFixed;
			}
		}

		// The layers that hold no one up, by the load order's own records: a trigger volume, a sensor (the record's first two
		// flags), and each that the record of the character controllers' layer doesn't name. The engine's own test (+1887D50, ID
		// 2278061) asks that list too, but not about a body with no collision group: that one meets everything.
		std::uint64_t PassedLayers()
		{
			static const std::uint64_t mask = [] {
				std::uint64_t out = SafeSpot::TRIGGER_LAYERS;
				std::uint64_t meets = 0;
				if (const auto data = RE::TESDataHandler::GetSingleton()) {
					for (const auto layer : data->GetFormArray<RE::BGSCollisionLayer>()) {
						if (!layer || layer->collisionIdx >= 64) {
							continue;
						}
						if ((layer->flags & 3) != 0) {
							out |= std::uint64_t{ 1 } << layer->collisionIdx;
						}
						if (layer->collisionIdx == static_cast<std::uint32_t>(CHAR_CONTROLLER)) {
							for (const auto other : layer->collidesWith) {
								meets |= other && other->collisionIdx < 64 ? std::uint64_t{ 1 } << other->collisionIdx : 0;
							}
						}
					}
				}
				return meets != 0 ? out | ~meets : out;
			}();
			return mask;
		}

		// The cell at a place, where it is attached here: our player's own indoors, else the loaded grid's.
		RE::TESObjectCELL* CellAt(RE::PlayerCharacter* a_player, const Point& a_at)
		{
			const auto cell = a_player->GetParentCell();
			if (!cell || cell->IsInterior()) {
				return cell && cell->IsAttached() ? cell : nullptr;
			}
			const auto tes = RE::TES::GetSingleton();
			const auto grid = tes ? tes->gridCells : nullptr;
			if (!grid) {
				return nullptr;
			}
			const auto x = SafeSpot::GridOf(a_at.x);
			const auto y = SafeSpot::GridOf(a_at.y);
			for (std::uint32_t i = 0; i < grid->dimension; ++i) {
				for (std::uint32_t j = 0; j < grid->dimension; ++j) {
					const auto gridCell = grid->Get(i, j);
					const auto one = gridCell ? gridCell->cell : nullptr;
					const auto exterior = one && one->IsAttached() && one->worldSpace == cell->worldSpace ? one->cellData.exterior : nullptr;
					if (exterior && exterior->cellX == x && exterior->cellY == y) {
						return one;
					}
				}
			}
			return nullptr;
		}

		// The physics of the place both ends lie in. None: a cell there is not attached.
		RE::bhkWorld* WorldFor(RE::PlayerCharacter* a_player, const Point& a_from, const Point& a_to)
		{
			const auto cell = CellAt(a_player, a_from);
			return cell && CellAt(a_player, a_to) ? cell->GetbhkWorld() : nullptr;
		}

		// What our player's own body asks with: the character controllers' layer in their collision group (Actor's own getter,
		// +C81140), so a cast meets what stops them, an invisible wall too, and their own body as the engine's rules have it.
		std::uint32_t FilterOf(RE::PlayerCharacter* a_player)
		{
			using FilterFn = std::uint32_t*(RE::Actor*, std::uint32_t*);
			static REL::Relocation<FilterFn> get{ REL::ID(2229991) };
			std::uint32_t                    own = 0;
			get(a_player, &own);
			return (own == 0xFFFFFFFF ? 0 : own & 0xFFFF0000) | static_cast<std::uint32_t>(CHAR_CONTROLLER);
		}

		Met Judge(std::uint32_t a_layer, RE::TESObjectREFR* a_ref)
		{
			const auto kind = KindOf(a_layer, a_ref);
			return SafeSpot::Passes(a_layer, kind, PassedLayers()) ? Met{} : Met{ Met::kThing, a_ref ? a_ref->GetFormID() : 0, SafeSpot::Moves(kind) };
		}

		// The scene object a pick hit (+18789D0). It takes the hit asked about, as the engine's own callers pass it (+C93CB9), and
		// checks its body under the world's lock. By our own number, not CommonLibF4's bhkPickData::GetNiAVObject: that is now the
		// function before it (+18789A0), which reads the pick's own hit without the lock or the check.
		RE::NiAVObject* ObjectHit(RE::bhkPickData& a_pick)
		{
			using ObjectFn = RE::NiAVObject*(RE::bhkPickData*, const RE::hknpCollisionResult*);
			static REL::Relocation<ObjectFn> get{ REL::ID(2277764) };
			return get(&a_pick, &a_pick.result);
		}

		// The engine's own pick (bhkWorld::PickObject, +1876060, through TESObjectCELL::Pick, +4CAB60).
		Met Ray(RE::PlayerCharacter* a_player, const Point& a_from, const Point& a_to)
		{
			if (!WorldFor(a_player, a_from, a_to)) {
				return { Met::kFar };
			}
			const auto  cell = CellAt(a_player, a_from);
			const float length = SafeSpot::Between(a_from, a_to);
			const auto  at = [&](float a_along) {
				const float on = a_along / length;
				return RE::NiPoint3{ a_from.x + (a_to.x - a_from.x) * on, a_from.y + (a_to.y - a_from.y) * on, a_from.z + (a_to.z - a_from.z) * on };
			};
			float start = 0.0f;
			for (int i = 0; i < PASSED && length - start > PAST; ++i) {
				RE::bhkPickData pick;
				pick.SetStartEnd(at(start), at(length));
				pick.castQuery.m_filterData.m_collisionFilterInfo = FilterOf(a_player);
				static_cast<void>(cell->Pick(pick));
				if (pick.pickFailed) {
					return { Met::kLater };  // the frame's time for picks is used up
				}
				if (!pick.HasHit()) {
					return {};
				}
				const auto layer = static_cast<std::uint32_t>(pick.result.hitBodyInfo.shapeCollisionFilterInfo.val().GetCollisionLayer());
				const auto object = ObjectHit(pick);
				if (const auto met = Judge(layer, object ? RE::TESObjectREFR::FindReferenceFor3D(object) : nullptr); met.what != Met::kNothing) {
					return met;
				}
				const float fraction = pick.GetHitFraction();
				if (!std::isfinite(fraction)) {
					return { Met::kLater };
				}
				start += std::clamp(fraction, 0.0f, 1.0f) * (length - start) + PAST;
			}
			return {};
		}

		// What a body belongs to, by its own user data (+187FF00, ID 2277918; the collision object's scene object).
		RE::NiAVObject* ObjectOf(const RE::hknpBody& a_body)
		{
			using ObjectFn = RE::NiCollisionObject*(const RE::hknpBody*);
			static REL::Relocation<ObjectFn> get{ REL::ID(2277918) };
			const auto                       object = (a_body.m_flags.underlying() & 3) != 0 ? get(&a_body) : nullptr;
			return object ? object->sceneObject : nullptr;
		}

		// The bodies a sweep meets, each once, for each layer. Laid out as hknpCollisionQueryCollector, with the engine's own
		// slots (hknpAllHitsCollector, +246B268): the destructor, hkBaseObject's second, Reset, AddHit, HasHit, GetNumHits, GetHits.
		struct Bodies
		{
			struct Body
			{
				std::uint32_t id = 0;
				std::uint32_t layer = 0;
				bool          operator==(const Body&) const = default;
			};

			virtual ~Bodies() = default;
			virtual void Second() {}
			virtual void Reset() {}
			virtual void AddHit(const RE::hknpCollisionResult& a_hit)
			{
				const Body one{ a_hit.hitBodyInfo.bodyId.m_value, static_cast<std::uint32_t>(a_hit.hitBodyInfo.shapeCollisionFilterInfo.val().GetCollisionLayer()) };
				const auto end = met.begin() + count;
				if (SafeSpot::Triggers(one.layer, passed) || std::find(met.begin(), end, one) != end) {
					return;
				}
				if (count == met.size()) {
					more = true;
					return;
				}
				met[count++] = one;
			}
			virtual bool                           HasHit() const { return count != 0; }
			virtual std::int32_t                   GetNumHits() const { return 0; }
			virtual const RE::hknpCollisionResult* GetHits() const { return nullptr; }

			// No alignas here: this compiler then puts 8 bytes more behind the vtable. The one made is aligned (Along).
			std::int32_t                      hints = 0;  // 08
			std::uint32_t                     pad0C = 0;  // 0C
			std::array<float, 4>              earlyOut{ EVERY, EVERY, EVERY, EVERY };  // 10: all of them, not the first alone
			std::uint64_t                     passed = 0;  // the layers left out
			std::array<Body, 48>              met{};
			std::size_t                       count = 0;
			bool                              more = false;

			static constexpr float EVERY = 18446726481523507000.0f;  // as the engine's collectors start (+2F3C750)
		};
		static_assert(offsetof(Bodies, hints) == 0x08);
		static_assert(offsetof(Bodies, earlyOut) == 0x10);

		// The query hknpWorld::castShape takes, as the engine fills it for a sphere in +6A9340 to +6A9650 (the function before ID 2208658).
		struct ShapeCast
		{
			RE::hknpCollisionQuery query;                    // 00
			const RE::hknpShape*   shape = nullptr;          // 20
			std::uint64_t          pad28 = 0;                // 28
			RE::hkcdRay            ray;                      // 30: from, the way, and one over it
			float                  tolerance = 0.001f;       // 60: +29293F8
			std::uint32_t          pad64 = 0;                // 64
			std::uint64_t          pad68 = 0;                // 68
			std::uint64_t          unk70 = 0;                // 70
			std::uint64_t          pad78 = 0;                // 78
		};
		static_assert(offsetof(ShapeCast, shape) == 0x20);
		static_assert(offsetof(ShapeCast, ray) == 0x30);
		static_assert(offsetof(ShapeCast, tolerance) == 0x60);
		static_assert(sizeof(ShapeCast) == 0x80);

		// One ball for each width, kept: there are few (the body's, the narrower, those in power armor).
		const RE::hknpShape* Ball(float a_radius)
		{
			static std::map<int, const RE::hknpShape*> made;
			auto&                                      ball = made[static_cast<int>(std::lround(a_radius * 10.0f))];
			if (!ball) {
				const RE::hkVector4f middle{ 0.0f, 0.0f, 0.0f, 0.0f };
				ball = RE::hknpSphereShape::CreateSphereShape(middle, a_radius * RE::BS_TO_HK_SCALE);
			}
			return ball;
		}

		// A ball of this radius swept along the step at the height of the chest, by the world's own shape cast (+12A52C0), under the
		// world's read lock and with the world's own filter, both as bhkWorld::PickObject has them.
		Met Along(RE::PlayerCharacter* a_player, const Point& a_from, const Point& a_to, float a_wide)
		{
			const auto physics = WorldFor(a_player, a_from, a_to);
			const auto world = physics ? physics->m_worldNP.get() : nullptr;
			if (!world) {
				return { Met::kFar };
			}
			if (SafeSpot::Between(a_from, a_to) < 1.0f) {
				return {};
			}
			const auto ball = Ball(a_wide);
			if (!ball) {
				return { Met::kLater };
			}

			// The ray's fields are the pick's own work.
			RE::bhkPickData line;
			line.SetStartEnd({ a_from.x, a_from.y, a_from.z + CHEST }, { a_to.x, a_to.y, a_to.z + CHEST });
			ShapeCast cast;
			cast.query = line.castQuery;
			cast.query.m_filterData.m_collisionFilterInfo = FilterOf(a_player);
			cast.shape = ball;
			cast.ray = line.castQuery.m_ray;
			alignas(16) static constexpr float straight[16]{ 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0 };  // an hkTransformf: not turned

			alignas(16) Bodies met;
			met.passed = PassedLayers();
			Met stands;
			{
				RE::BSAutoReadLock lock{ world->m_worldLock };
				cast.query.m_filter = *reinterpret_cast<RE::hknpCollisionFilter**>(reinterpret_cast<std::uintptr_t>(world->m_modifierManager) + 0x5E8);
				using CastFn = void(RE::hknpWorld*, const ShapeCast*, const float*, Bodies*, Bodies*);
				static REL::Relocation<CastFn> castShape{ REL::ID(2256243) };
				castShape(world, &cast, straight, &met, nullptr);
				if (met.more) {
					stands = { .what = Met::kThing, .moves = true };  // more than it holds: what they are is not known
				}
				// The body's reference as bhkPickData::GetNiAVObject finds it (+18789D0).
				const auto& bodies = world->m_bodyManager.m_bodies;
				for (std::size_t i = 0; i < met.count; ++i) {
					const auto id = met.met[i].id;
					const bool there = id < (static_cast<std::uint32_t>(bodies.m_capacityAndFlags) & 0x3FFFFFFF);
					const auto object = there ? ObjectOf(bodies.m_data[id]) : nullptr;
					const auto one = Judge(met.met[i].layer, object ? RE::TESObjectREFR::FindReferenceFor3D(object) : nullptr);
					if (one.what != Met::kNothing && (stands.what == Met::kNothing || (one.moves && !stands.moves))) {
						stands = one;  // the gate is named, not the wall beside it
					}
				}
			}
			return stands;
		}

		RE::bhkCharacterController* Controller(RE::PlayerCharacter* a_player)
		{
			const auto process = a_player->currentProcess;
			return process && process->middleHigh ? process->middleHigh->charController.get() : nullptr;
		}

		// The radius of our player's own body (in power armor it is another), as their character controller has it.
		float Body(RE::PlayerCharacter* a_player)
		{
			const auto  controller = Controller(a_player);
			const float radius = controller ? controller->radius * RE::HK_TO_BS_SCALE : 0.0f;
			return radius >= 4.0f && radius <= 80.0f ? radius : SafeSpot::BODY;
		}

		Met Down(RE::PlayerCharacter* a_player, const Point& a_at)
		{
			return Ray(a_player, { a_at.x, a_at.y, a_at.z + GROUND_ABOVE }, { a_at.x, a_at.y, a_at.z - GROUND_BELOW });
		}

		bool Tumbling(RE::PlayerCharacter* a_player) { return static_cast<RE::ActorState&>(*a_player).knockState != 0; }

		// Whether our player stands there in peace: nothing they would be put back into, and nowhere they may not be.
		// Not asked: Actor::trespassing. The game leaves it set far from any place it could mean (both games in Sanctuary, a session
		// apart one alone), and then no place on the way counted and everybody got up where they fell.
		bool Calm(RE::PlayerCharacter* a_player)
		{
			using CharacterState = RE::IMovementState::CHARACTER_STATE;
			return !a_player->IsDead(false) && !Tumbling(a_player) && !a_player->IsInCombat() && !GameStop::Now() &&
			       static_cast<const RE::IMovementState&>(*a_player).DoGetCharacterState() == CharacterState::kOnGround &&
			       static_cast<int>(a_player->DoGetSitSleepState()) == 0 && !a_player->GetCurrentScene() &&
			       InputLayers::Lets(RE::UserEvents::USER_EVENT_FLAG::kMovement);
		}

		// What keeps our player from being at peace (Calm), for the log. Empty: nothing.
		std::string Unrest(RE::PlayerCharacter* a_player)
		{
			using CharacterState = RE::IMovementState::CHARACTER_STATE;
			std::string out;
			const auto  say = [&](bool a_is, std::string_view a_what) {
				if (a_is) {
					out += out.empty() ? "" : ", ";
					out += a_what;
				}
			};
			const auto state = static_cast<const RE::IMovementState&>(*a_player).DoGetCharacterState();
			const auto scene = a_player->GetCurrentScene();
			say(a_player->IsDead(false), "dead");
			say(Tumbling(a_player), "knocked down");
			say(a_player->IsInCombat(), "in combat");
			say(GameStop::Now(), "the game is stopped");
			say(state != CharacterState::kOnGround, std::format("not on the ground ({})", static_cast<int>(state)));
			say(static_cast<int>(a_player->DoGetSitSleepState()) != 0, "sitting or asleep");
			say(scene != nullptr, std::format("in scene {:08X}", scene ? scene->GetFormID() : 0));
			say(!InputLayers::Lets(RE::UserEvents::USER_EVENT_FLAG::kMovement), "movement is off");
			return out;
		}

		bool Safe(RE::PlayerCharacter* a_player, const Point& a_at)
		{
			const RE::NiPoint3 at{ a_at.x, a_at.y, a_at.z };
			const auto         lists = RE::ProcessLists::GetSingleton();
			const auto         tes = RE::TES::GetSingleton();
			if (!CellAt(a_player, a_at) || !lists || !tes) {
				return false;
			}
			for (const auto* handles : { &lists->highActorHandles, &lists->middleHighActorHandles }) {
				for (const auto& handle : *handles) {
					const auto actor = handle.get();
					if (!actor || actor.get() == a_player || actor->IsDead(false) || actor->IsDisabled() || actor->IsDeleted() || !actor->Get3D() ||
						at.GetDistance(actor->data.location) > SafeSpot::HOSTILE_NEAR) {
						continue;
					}
					if (const auto npc = actor->GetNPC(); npc && RemotePlayers::IsStandInBase(npc->GetFormID())) {
						continue;
					}
					if (actor->GetHostileToActor(a_player)) {
						return false;
					}
				}
			}
			std::vector<RE::NiPointer<RE::TESObjectREFR>> around;  // looked at after the cell's own lock is let go
			tes->ForEachReferenceInRange(at, SafeSpot::TRAP_NEAR, [&](RE::TESObjectREFR* a_ref) {
				if (a_ref && !a_ref->IsDisabled() && !a_ref->IsDeleted()) {
					around.emplace_back(a_ref);
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
			return std::ranges::none_of(around, [](const auto& a_ref) {
				using enum RE::ENUM_FORM_ID;
				const auto type = a_ref->GetFormType();  // a mine or a grenade lying there, a missile, a fire or a gas on the ground
				return type == kPGRE || type == kPMIS || type == kPHZD || Traps::IsTrap(a_ref.get());
			});
		}
	}

	bool WayTo(RE::PlayerCharacter* a_player, const Point& a_at)
	{
		const auto from = ToPoint(a_player->data.location);
		return Along(a_player, from, a_at, Body(a_player) * SafeSpot::NARROW).what == Met::kNothing && Down(a_player, a_at).what == Met::kThing;
	}

	std::optional<SafeSpot::Place> PlaceOf(RE::PlayerCharacter* a_player)
	{
		const auto cell = a_player->GetParentCell();
		if (!cell) {
			return std::nullopt;
		}
		if (cell->IsInterior()) {
			return SafeSpot::Place{ .cell = cell->GetFormID() };
		}
		return cell->worldSpace ? std::optional{ SafeSpot::Place{ .worldspace = cell->worldSpace->GetFormID() } } : std::nullopt;
	}

	bool Loaded(RE::PlayerCharacter* a_player, const Point& a_at) { return CellAt(a_player, a_at) != nullptr; }

	void Walk(RE::PlayerCharacter* a_player, SafeSpot::Clock::time_point a_now, bool a_up)
	{
		const auto changed = [] {
			answers.clear();
			answersFor.reset();
		};
		const auto place = PlaceOf(a_player);
		const auto at = ToPoint(a_player->data.location);
		if (!place || !std::isfinite(at.x) || !std::isfinite(at.y) || !std::isfinite(at.z)) {
			return;
		}
		const float body = Body(a_player);
		const auto  sweep = [&](const Point& a_from, const Point& a_to, float a_wide) { return Along(a_player, a_from, a_to, a_wide); };
		const bool  looks = a_now - lookedAt >= SafeSpot::LOOK_EVERY;
		const bool  calm = looks && a_up && Calm(a_player);
		if (looks) {
			lookedAt = a_now;
			// The first few changes only: a way with no calm place on it offers no spot, and the log says why.
			if (static int left = 12; left > 0 && a_up) {
				static std::string said;
				if (auto now = Unrest(a_player); now != said) {
					--left;
					said = std::move(now);
					REX::INFO("SafeSpots: no safe spot is kept here: {}", said.empty() ? "no longer so" : said);
				}
			}
		}
		if (!looks || !way.Due(*place, at, calm)) {
			if (way.Passed(*place, at, body, sweep)) {
				changed();
			}
			return;
		}
		changed();
		SafeSpot::Sample sample{ .at = at, .heading = a_player->data.angle.z, .calm = calm };
		sample.ground = Down(a_player, at).what == Met::kThing;
		if (const auto stands = way.Keep(*place, sample, body, sweep)) {
			REX::INFO("SafeSpots: {:08X} stands in the step our player just took to ({:.0f},{:.0f},{:.0f})", stands->ref, at.x, at.y, at.z);
		}
	}

	std::optional<Protocol::GroupDown> Offer(RE::PlayerCharacter* a_player, std::uint32_t a_number)
	{
		const auto place = PlaceOf(a_player);
		const auto lies = ToPoint(a_player->data.location);
		if (!place) {
			return std::nullopt;
		}
		if (!answersFor || SafeSpot::Between(*answersFor, lies) > SafeSpot::STEP) {
			answers.clear();
			answersFor = lies;
			longest = {};
			frames = 0;
		}
		const auto  began = SafeSpot::Clock::now();
		std::size_t next = 0;
		int         looks = 0;
		bool        open = false;  // a question has no answer yet: what comes after it is not asked
		const auto  ask = [&](auto&& a_make) -> Answer {
			if (next < answers.size()) {
				return answers[next++];
			}
			if (open) {
				return { .met = { Met::kLater } };
			}
			const Answer made = a_make();
			if (made.met.what == Met::kLater) {
				open = true;
				return made;
			}
			answers.push_back(made);
			++next;
			return made;
		};
		const auto cast = [&](auto&& a_look) {
			return ask([&]() -> Answer { return { .met = ++looks > LOOKS_A_FRAME ? Met{ Met::kLater } : a_look() }; }).met;
		};
		const auto found = way.Find(
			*place, *answersFor, Body(a_player), [&](const Point& a_from, const Point& a_to, float a_wide) { return cast([&] { return Along(a_player, a_from, a_to, a_wide); }); },
			[&](const Point& a_at) {
				// Not known (kLater, kFar) is no ground gone: the search ends as open, or at the next step.
				return cast([&] { return Down(a_player, a_at); }).what != Met::kNothing;
			},
			[&](const Point& a_at) { return ask([&]() -> Answer { return { .yes = Safe(a_player, a_at) }; }).yes; });
		longest = (std::max)(longest, std::chrono::duration<double, std::milli>(SafeSpot::Clock::now() - began));
		++frames;
		if (open || found.later) {
			return std::nullopt;
		}
		if (static bool said = false; !std::exchange(said, true)) {
			REX::INFO("SafeSpots: the way back ({} places) was looked at in {} frames, the longest took {:.2f} ms", way.Size(), frames, longest.count());
		}
		answers.clear();
		answersFor.reset();
		Protocol::GroupDown word{ .kind = Protocol::GroupDown::kOffer, .number = a_number, .cell = place->cell, .worldspace = place->worldspace, .lies = { lies.x, lies.y, lies.z }, .shut = found.shut };
		if (found.spot) {
			word.spot = true;
			word.at = { found.spot->at.x, found.spot->at.y, found.spot->at.z };
			word.heading = found.spot->heading;
		}
		return word;
	}

	void Move(const Point& a_at, float a_heading)
	{
		landing.Begin(a_at);
		landingHeading = a_heading;
	}

	bool MoveFrame(RE::PlayerCharacter* a_player, SafeSpot::Clock::time_point a_now)
	{
		switch (landing.Frame(ToPoint(a_player->data.location), Tumbling(a_player), a_now)) {
		case SafeSpot::Landing::Do::kThere:
			return true;
		case SafeSpot::Landing::Do::kPut:
			// As Party's move beside a friend within the loaded cells: the controller warped, its velocity zeroed (+C60B50).
			if (const auto& to = *landing.To(); Loaded(a_player, to)) {
				Rides::GetOurPlayerOff();  // the seat's controller would put them back on it
				a_player->SetPosition({ to.x, to.y, to.z + 10.0f }, true);
				a_player->SetHeading(landingHeading);
				if (const auto controller = Controller(a_player)) {
					controller->fallStartHeight = to.z;  // no fall from where they were
					controller->fallTime = 0.0f;
				}
			}
			break;
		case SafeSpot::Landing::Do::kNothing:
			break;
		}
		return false;
	}

	void StopMove() { landing.Clear(); }

	std::size_t Kept() { return way.Size(); }

	void Clear()
	{
		way.Clear();
		answers.clear();
		answersFor.reset();
		lookedAt = {};
	}
}
