#include "game/WorkshopParts.h"

#include "game/Destructibles.h"
#include "game/SaveGuard.h"
#include "game/WorkshopSync.h"
#include "game/WorldSync.h"
#include "MainThread.h"

// WorkshopSync's part for damage: how wrecked our pieces are, told to our friends, and theirs shown on our copies, turrets too.
// What it shares with the rest is in WorkshopParts.h.
namespace WorkshopSync
{
	namespace Parts
	{
		// ---- Damage: how wrecked each piece is, as its builder's game has it (WorkshopDamage.h) -----------

		WorkshopDamage::Reporter damageReporter;         // our own pieces that can be damaged
		WorkshopDamage::Mirror   damageMirror;           // what friends' games say of theirs
		bool                     damageMirrorOn = true;  // the dev channel's `wsdamage mirror off`: copies left as our own game has them
		bool                     repairsOn = true;       // the dev channel's `wsdamage repairs off`: the host's game refuses friends' repairs (as its setting off does)
		Clock::time_point        nextDamageTrack{};
		std::uint32_t            damageSent = 0;       // entries sent
		std::uint32_t            damageReceived = 0;   // entries received
		std::uint32_t            damageLogged = 0;     // shows logged (the first few)
		std::uint32_t            copiesBack = 0;       // copies our own game's damage took away, switched back on as their builder's piece stands
		std::set<WorkshopDamage::Key> copiesLost;      // ...taken away and deleted by our engine: left gone (DamageEngine::CopyFor)
		std::uint32_t            repairsAsked = 0;     // a friend's Accept on a wrecked copy: asked of the host, nothing repaired here
		std::atomic<std::uint32_t> repairsNotAsked{ 0 };  // ...not asked (the host's setting off, something asked of that piece already; counted on the UI's thread too)
		std::uint32_t            repairsServed = 0;    // the host's side: pieces repaired for a friend, paid from the workbench
		std::uint32_t            repairsUnpaid = 0;    // ...refused: the workbench lacked the materials
		std::uint32_t            repairsRefunded = 0;  // ...served, but the engine left the piece wrecked: the payment given back
		constexpr std::uint32_t  DAMAGE_LOG_MAX = 40;

		// A turret whose down and up are shared: an essential one (it goes down, it doesn't die, and the engine's repair raises it
		// but resurrects nothing). Reads only, any thread: the engine reads the same from the menu's.
		RE::Actor* TurretOf(RE::TESObjectREFR& a_ref)
		{
			const auto actor = a_ref.As<RE::Actor>();
			return actor && IsTurretBase(BaseIdOf(a_ref)) && WorldSync::IsEssential(actor) ? actor : nullptr;
		}

		float TurretHealth(RE::Actor& a_turret)
		{
			const auto info = RE::ActorValue::GetSingleton()->health;
			return info ? static_cast<RE::ActorValueOwner&>(a_turret).GetActorValue(*info) : 0.0f;
		}

		// Down as the engine's Workshop::ItemNeedsRepair has it for a turret.
		bool TurretIsDown(RE::Actor& a_turret) { return WorkshopDamage::TurretDown(TurretHealth(a_turret), a_turret.IsDead(false)); }

		// Dead for good, not only down (WorkshopDamage::TurretGone).
		bool TurretIsGone(RE::Actor& a_turret) { return WorkshopDamage::TurretGone(static_cast<std::uint32_t>(static_cast<RE::ActorState&>(a_turret).lifeState)); }

		// The engine's essential-down, entered (true) or left with full health (false, only from that state): Downed.cpp.
		void TurretEssentialDown(RE::Actor& a_turret, bool a_down)
		{
			using func_t = void (*)(RE::Actor*, bool);
			static REL::Relocation<func_t> essentialDown{ REL::ID{ 2230033 } };
			essentialDown(&a_turret, a_down);
		}

		// Healed whole by hand, for a life state the engine's own way up doesn't heal from.
		void HealTurret(RE::Actor& a_turret)
		{
			if (const auto info = RE::ActorValue::GetSingleton()->health) {
				static_cast<RE::ActorValueOwner&>(a_turret).RestoreActorValue(*info, 1.0e6f);
			}
		}

		// Taken down as the engine's damage leaves one: no health, essential-down.
		bool TakeTurretDown(RE::Actor& a_turret)
		{
			MainThread::Assert("WorkshopSync::TakeTurretDown");
			const auto info = RE::ActorValue::GetSingleton()->health;
			if (!info || TurretIsGone(a_turret)) {
				return false;
			}
			if (const auto now = TurretHealth(a_turret); now > 0.0f) {
				static_cast<RE::ActorValueOwner&>(a_turret).ModActorValue(RE::ACTOR_VALUE_MODIFIER::kDamage, *info, -(now + 1.0f));
			}
			const auto state = static_cast<RE::ACTOR_LIFE_STATE>(static_cast<RE::ActorState&>(a_turret).lifeState);
			if (state != RE::ACTOR_LIFE_STATE::kEssentialDown && state != RE::ACTOR_LIFE_STATE::kUnconscious) {
				TurretEssentialDown(a_turret, true);  // the health alone may not have done it
			}
			return TurretIsDown(a_turret);
		}

		// Raised as the engine's Workshop::Repair raises one, without the workbench's event and recount (a copy has none).
		bool RaiseTurret(RE::Actor& a_turret)
		{
			MainThread::Assert("WorkshopSync::RaiseTurret");
			if (TurretIsGone(a_turret)) {
				return false;  // nothing here resurrects
			}
			if (static_cast<RE::ACTOR_LIFE_STATE>(static_cast<RE::ActorState&>(a_turret).lifeState) == RE::ACTOR_LIFE_STATE::kUnconscious) {
				a_turret.SetLifeState(RE::ACTOR_LIFE_STATE::kEssentialDown);
			}
			TurretEssentialDown(a_turret, false);
			if (TurretIsDown(a_turret)) {
				HealTurret(a_turret);
			}
			a_turret.StopCombat();
			return !TurretIsDown(a_turret);
		}

		// What workshop mode's Repair is for: a wrecked piece, or a turret that is down.
		bool NeedsRepair(RE::TESObjectREFR& a_ref)
		{
			if (!a_ref.As<RE::Actor>()) {
				return Destructibles::PieceNeedsRepair(a_ref);
			}
			const auto turret = TurretOf(a_ref);
			return turret && TurretIsDown(*turret);
		}

		// A piece of ours whose damage is ours to tell: one we built (made at runtime), standing, one of a workbench's
		// workshop items, and no wire, actor or copy. a_turrets: a turret too (its damage is ours to tell; its use and its
		// animation are an actor's).
		bool OwnPiece(RE::TESObjectREFR& a_ref, bool a_turrets, bool a_racks)
		{
			const auto base = a_ref.GetObjectReference();
			return Protocol::IsRuntimeRef(a_ref.GetFormID()) && base && !IsWire(base) && !a_ref.IsDisabled() && !a_ref.IsDeleted() && !IsCopy(&a_ref) && BenchOf(a_ref) &&
			       (!a_ref.As<RE::Actor>() || (a_turrets && TurretOf(a_ref)) || (a_racks && IsRackBase(base)));
		}

		// A reference's damage as a message carries it (a turret's: down or up; none for any other actor); a_destructible: whether its base has stages.
		std::optional<WorkshopDamage::State> DamageOf(RE::TESObjectREFR* a_ref, bool* a_destructible)
		{
			if (a_ref && a_ref->As<RE::Actor>()) {
				const auto turret = TurretOf(*a_ref);
				if (!turret) {
					return std::nullopt;
				}
				if (a_destructible) {
					*a_destructible = true;  // it can go down: always followed
				}
				return WorkshopDamage::TurretState(TurretIsDown(*turret));
			}
			const auto piece = Destructibles::PieceStateOf(a_ref);
			if (!piece) {
				return std::nullopt;
			}
			if (a_destructible) {
				*a_destructible = piece->destructible;
			}
			WorkshopDamage::State state;
			state.destroyed = piece->destroyed;
			if (!(piece->health < 0.0f)) {
				state.health = std::isfinite(piece->health) ? (std::min)(piece->health, Protocol::MAX_PIECE_HEALTH) : 0.0f;
			}
			return state;
		}

		// Our pieces that can be damaged (their base has destruction stages) or are (the destroyed flag: a crop has no
		// stages), or that went away while we had said them damaged, from the workshop items each workbench lists. Everything else we built is looked at again each time:
		// a few reads a piece.
		void TrackOwnDamage()
		{
			for (const auto bench : PowerBenches()) {
				const auto children = bench->extraList ? bench->extraList->GetByType<RE::ExtraLinkedRefChildren>() : nullptr;
				if (!children) {
					continue;
				}
				std::vector<std::uint32_t> ids;
				for (const auto& child : children->linkedChildren) {
					const auto ref = child.REFR.get();
					if (ref && child.keyword && child.keyword->GetFormID() == WORKSHOP_ITEM_KEYWORD && Protocol::IsRuntimeRef(ref->GetFormID()) && !damageReporter.Tracks(ref->GetFormID())) {
						ids.push_back(ref->GetFormID());
					}
				}
				for (const auto id : ids) {
					const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(id) };
					if (!ref || !OwnPiece(*ref, true)) {
						continue;
					}
					bool       destructible = false;
					const auto state = DamageOf(ref.get(), &destructible);
					if (state && (destructible || !WorkshopDamage::Whole(*state) || damageReporter.LostDamaged(id))) {
						damageReporter.Track(id);
					}
				}
			}
		}

		struct DamageReporterEngine
		{
			// A tracked piece stays one while it is ours and stands, whatever its base says now: one flagged destroyed with
			// no stages is told whole again once repaired.
			std::optional<WorkshopDamage::State> Read(std::uint32_t a_id)
			{
				const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_id) };
				if (!ref || !OwnPiece(*ref, true)) {
					return std::nullopt;
				}
				return DamageOf(ref.get());
			}
		};

		void SendDamage(Clock::time_point a_now)
		{
			DamageReporterEngine engine;
			const auto           entries = damageReporter.Poll(engine, a_now);
			for (auto& chunk : WorkshopDamage::Chunks(entries)) {
				const auto count = chunk.size();
				std::scoped_lock l{ outLock };
				if (outgoing.Push({ Protocol::Encode(Protocol::PieceDamages{ 0, std::move(chunk) }, Protocol::MessageType::kReportWorkshopDamage), 0 })) {
					damageSent += static_cast<std::uint32_t>(count);
				}
			}
		}

		std::string HealthText(const WorkshopDamage::State& a_state)
		{
			return WorkshopDamage::HasHealth(a_state) ? std::format("{:.1f}", a_state.health) : std::string{ "none" };
		}

		struct DamageEngine
		{
			// Our copy of a piece as the mirror may show it: a live copy that stands, or one a destruction stage of our own
			// game's took away (switched off by our engine: a_away). Not one off for anything else (buried, retired, off for a
			// new model). One our engine also deleted as it took it away (as it does a barrel) is left gone: switching a
			// deleted runtime reference back on is not something the engine is known to take, so it stays gone until its
			// copies are made again (the next load); logged once a piece.
			RE::NiPointer<RE::TESObjectREFR> CopyFor(const WorkshopDamage::Key& a_key, bool& a_away)
			{
				a_away = false;
				const auto it = copies.find(a_key);
				auto       ref = it != copies.end() ? Live(it->second) : RE::NiPointer<RE::TESObjectREFR>{};
				if (!ref || !IsCopy(ref.get())) {
					return {};
				}
				if (ref->As<RE::Actor>()) {  // (a turret is never switched off by its own damage)
					return !ref->IsDisabled() && TurretOf(*ref) ? ref : RE::NiPointer<RE::TESObjectREFR>{};
				}
				if (!ref->IsDisabled()) {
					return ref;
				}
				if (retired.Has(ref->GetFormID(), HandleOf(ref->GetFormID()))) {
					return {};  // the power audit switched it off (Retire): never back on, whatever its damage
				}
				switch (Destructibles::TakenAwayByDamage(ref.get())) {
				case Destructibles::TakenAway::kOff:
					a_away = true;
					return ref;
				case Destructibles::TakenAway::kDeleted:
					if (copiesLost.size() < WorkshopDamage::MAX_MIRRORED && copiesLost.insert(a_key).second) {
						REX::WARN("WorkshopSync: damage: our copy {:08X} of player {}'s {:08X} was taken away and deleted by a destruction stage of our own game's; it stays gone until the copies are made again",
							ref->GetFormID(), a_key.first, a_key.second);
					}
					return {};
				default:
					return {};
				}
			}

			// Our copy's damage as the engine has it. None while we have no copy to show it on, or its 3D isn't loaded (its
			// cell is away, or its model is loading again after a wreck): waited for, no show spent. A copy our own damage
			// took away has no 3D and is read all the same.
			std::optional<WorkshopDamage::State> Shown(const WorkshopDamage::Key& a_key)
			{
				bool       away = false;
				const auto ref = CopyFor(a_key, away);
				if (!ref || (!away && !ref->Get3D())) {
					return std::nullopt;
				}
				return DamageOf(ref.get());
			}

			bool Show(const WorkshopDamage::Key& a_key, WorkshopDamage::Step a_step, const WorkshopDamage::State& a_wanted)
			{
				bool       away = false;
				const auto ref = CopyFor(a_key, away);
				if (!ref) {
					return false;
				}
				if (const auto turret = ref->As<RE::Actor>()) {
					const auto show = WorkshopDamage::TurretShowFor(a_step, a_wanted);
					const bool shown = show == WorkshopDamage::TurretShow::kNothing || (show == WorkshopDamage::TurretShow::kDown ? TakeTurretDown(*turret) : RaiseTurret(*turret));
					if (damageLogged < DAMAGE_LOG_MAX) {
						++damageLogged;
						REX::INFO("WorkshopSync: damage: our turret copy {:08X} of player {}'s {:08X} {} as its builder's{}", ref->GetFormID(), a_key.first, a_key.second,
							a_wanted.destroyed ? "taken down" : "raised", shown ? "" : ": the copy didn't take it");
					}
					return shown;
				}
				bool done = true;
				if (a_step == WorkshopDamage::Step::kMend || a_step == WorkshopDamage::Step::kMendThenLower) {
					done = Destructibles::MendPiece(ref.get());
				}
				if (a_step == WorkshopDamage::Step::kLower || a_step == WorkshopDamage::Step::kMendThenLower) {
					done = Destructibles::WreckPiece(ref.get(), a_wanted.health, a_wanted.destroyed) && done;
				}
				// Back on, its 3D loaded with what it was just given (the damage stage of its health, a wreck's model).
				const bool back = done && WorkshopDamage::BringsBack(away, a_step, Destructibles::HealthTakesAway(ref.get(), a_wanted.health));
				if (back) {
					ref->Enable(false);
					++copiesBack;
				}
				if (damageLogged < DAMAGE_LOG_MAX) {
					++damageLogged;
					REX::INFO("WorkshopSync: damage: our copy {:08X} of player {}'s {:08X} {} to its builder's (health {}, destroyed {}){}{}", ref->GetFormID(), a_key.first,
						a_key.second, WorkshopDamage::Name(a_step), HealthText(a_wanted), a_wanted.destroyed, done ? "" : ": the copy didn't take it",
						back ? ", and switched back on (our own damage had taken it away)" : away ? " (taken away by our own damage, left off)" : "");
				}
				return done;
			}
		};

		void DamageFrame(Clock::time_point a_now)
		{
			if (a_now >= nextDamageTrack) {
				nextDamageTrack = a_now + WorkshopPower::AUDIT_EVERY;
				TrackOwnDamage();
			}
			SendDamage(a_now);
			if (damageMirrorOn) {
				DamageEngine engine;
				damageMirror.Refresh(engine, a_now);
			}
		}
	}
}
