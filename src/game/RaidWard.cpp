#include "game/RaidWard.h"

#include "MainThread.h"
#include "game/Collisions.h"
#include "game/Dialogue.h"
#include "game/Hud.h"
#include "game/NpcSync.h"
#include "game/Puppets.h"
#include "game/RaidGuard.h"
#include "game/SaveGuard.h"
#include "game/SessionDeaths.h"
#include "game/WorldSync.h"

#include <algorithm>
#include <format>
#include <map>
#include <unordered_set>
#include <utility>

namespace RaidWard
{
	namespace
	{
		using RaidGuard::Do;

		// What of ours is on one of our game's settlers.
		struct Held
		{
			RE::Actor*                   actor = nullptr;  // as we last had it: never read when the lookup gives another
			std::uint8_t                 essential = 0;    // its reference's own override (Puppets::GuardEssential)
			bool                         hidden = false;
			bool                         spoke = false;  // it could speak before
			RE::NiPoint3                 at;             // where it stood as it was hidden
			RE::NiPointer<RE::NiAVObject> bodies;        // the 3D whose collision is off
		};

		RaidGuard::Book                 book;
		std::map<std::uint32_t, Do>     wanted;  // book.All(), as of the last change
		bool                            changed = false;
		std::map<std::uint32_t, Held>   held;
		std::unordered_set<std::uint32_t> refusedLogged;
		std::string                     saidRaids;  // the raids of others, as last logged
		std::uint32_t                   refused = 0;
		std::uint32_t                   hiddenSoFar = 0;
		std::uint32_t                   putBackPlace = 0;

		constexpr float DRIFT = 32.0f;  // further than this from where it was hidden, it is put back there

		bool DeadForGood(RE::Actor* a_actor)
		{
			return a_actor->IsDead(false) && !SessionDeaths::GetsUp(static_cast<std::int32_t>(static_cast<RE::ActorState&>(*a_actor).lifeState), WorldSync::IsEssential(a_actor));
		}

		// Our own reference of it, loaded and alive.
		RE::Actor* There(std::uint32_t a_id)
		{
			const auto actor = SaveGuard::LookUp<RE::Actor>(a_id);
			return actor && !actor->IsPlayerRef() && !actor->IsDeleted() && !actor->IsDisabled() && actor->Get3D() && actor->GetParentCell() && !DeadForGood(actor) ? actor : nullptr;
		}

		// Its collision taken off or given back: the bit of the console's tcl (VehicleModels.cpp has the reading), its character
		// controller, the second body of its process, and the bodies of its 3D, which shots and the crosshair find.
		void SetTouchable(RE::Actor& a_actor, bool a_on)
		{
			constexpr std::uint16_t NO_COLLISION = 0x800;
			if (const auto loaded = a_actor.loadedData) {
				loaded->flags = static_cast<std::uint16_t>(a_on ? loaded->flags & ~NO_COLLISION : loaded->flags | NO_COLLISION);
			}
			const auto cell = a_actor.GetParentCell();
			const auto world = cell ? cell->GetbhkWorld() : nullptr;
			if (!world) {
				return;
			}
			const Collisions::WorldLock lock{ *world };
			if (!lock) {
				return;
			}
			const auto set = [a_on](auto* a_holder, const RE::hknpBody* a_body) {
				if (a_holder && a_body) {
					RE::CFilter filter{ a_body->m_collisionFilterInfo };
					filter.SetNoCollision(!a_on);
					a_holder->SetCollisionFilterInfo(filter);
				}
			};
			if (const auto middle = a_actor.currentProcess ? a_actor.currentProcess->middleHigh : nullptr) {
				const auto controller = middle->charController.get();
				set(controller, controller ? controller->GetBodyImpl() : nullptr);
				const auto bound = middle->poseBound.get();
				set(bound, bound ? bound->GetBody() : nullptr);
			}
			Collisions::ForEach(a_actor.Get3D(), [&](RE::bhkNPCollisionObject* a_collision) { set(a_collision, a_collision->GetBody()); });
		}

		// Whether its character controller meets things: a new one, or a script's own switch, brings that back.
		bool Touchable(const RE::Actor& a_actor)
		{
			const auto middle = a_actor.currentProcess ? a_actor.currentProcess->middleHigh : nullptr;
			const auto controller = middle ? middle->charController.get() : nullptr;
			const auto body = controller ? controller->GetBodyImpl() : nullptr;
			return body && !RE::CFilter{ body->m_collisionFilterInfo }.QNoCollision();
		}

		// Shown again, where it stood, its own AI on.
		void Show(std::uint32_t a_id, Held& a_held, RE::Actor* a_actor)
		{
			if (!std::exchange(a_held.hidden, false)) {
				return;
			}
			a_held.bodies = nullptr;
			if (!a_actor) {
				Puppets::Unregister(a_held.actor, a_id);
				return;
			}
			if (const auto root = a_actor->Get3D()) {
				root->SetAppCulled(false);
				SetTouchable(*a_actor, true);
			}
			if (a_held.spoke) {
				a_actor->boolFlags.set(RE::Actor::BOOL_FLAGS::kCanSpeak);
			}
			Puppets::Hold(a_actor, false);
			Puppets::ReleaseNpc(a_actor);
		}

		// Nothing of ours on it any more.
		void GiveBack(std::uint32_t a_id, Held& a_held)
		{
			auto actor = SaveGuard::LookUp<RE::Actor>(a_id);
			if (actor && (actor != a_held.actor || actor->IsDeleted())) {
				actor = nullptr;  // the one we held is gone
			}
			Show(a_id, a_held, actor);
			if (actor) {
				Puppets::UnguardEssential(actor, a_held.essential);
			}
		}

		void GiveAllBack()
		{
			for (auto& [id, one] : held) {
				GiveBack(id, one);
			}
			held.clear();
		}

		void Hide(std::uint32_t a_id, Held& a_held, RE::Actor& a_actor)
		{
			if (!a_held.hidden) {
				// Nobody runs one of a raid's dead: no mirror of ours follows it, and our game says nothing of it.
				NpcSync::ApplyOwners({ { a_id, 0 } });
				NpcSync::DropMirror(a_id);
				a_held.hidden = true;
				a_held.spoke = a_actor.boolFlags.all(RE::Actor::BOOL_FLAGS::kCanSpeak);
				a_held.at = a_actor.data.location;
				Puppets::Register(&a_actor, Puppets::Kind::kNpc);
				Puppets::Hold(&a_actor, true);
				if (++hiddenSoFar <= 40) {
					REX::INFO("RaidWard: {:08X} died in another player's raid: it lives on in our world, hidden here while we are in the session", a_id);
				}
			} else if (!Puppets::IsRegistered(&a_actor)) {
				Puppets::Register(&a_actor, Puppets::Kind::kNpc);
				Puppets::Hold(&a_actor, true);
			}
			a_actor.boolFlags.reset(RE::Actor::BOOL_FLAGS::kCanSpeak);
			const auto root = a_actor.Get3D();
			root->SetAppCulled(true);  // each frame: a rebuilt 3D comes in drawn
			if (a_held.bodies.get() != root || Touchable(a_actor)) {
				SetTouchable(a_actor, false);
				a_held.bodies.reset(root);
			}
			if (a_actor.data.location.GetDistance(a_held.at) > DRIFT) {
				a_actor.SetPosition(a_held.at, true);
				++putBackPlace;
			}
		}

		// Our player is with it: a talk or a trade isn't broken off, and our own companion stays with us.
		bool WithUs(std::uint32_t a_id, RE::Actor* a_actor)
		{
			return NpcSync::TalkingTo() == a_id || Dialogue::Holds(a_actor) || NpcSync::IsOurCompanion(a_actor);
		}
	}

	void OnRaids(const std::vector<Protocol::SettlementRaid>& a_raids)
	{
		MainThread::Assert("RaidWard::OnRaids");
		book.Raids(a_raids, NpcSync::LocalPlayer());
		changed = true;
		std::string now;
		for (const auto& raid : a_raids) {
			if (raid.raider == NpcSync::LocalPlayer()) {
				continue;
			}
			now += std::format("{}player {} raids the settlement of workbench {:08X}, its settlers", now.empty() ? "" : "; ", raid.raider, raid.bench);
			for (const auto settler : raid.settlers) {
				now += std::format(" {:08X}", settler);
			}
		}
		if (now != saidRaids) {
			REX::INFO("RaidWard: {}", now.empty() ? "no other player's raid is underway now" : now + ": none of them dies in our world");
			saidRaids = std::move(now);
		}
	}

	bool Died(std::uint32_t a_refId, const std::vector<std::uint32_t>& a_raiders)
	{
		MainThread::Assert("RaidWard::Died");
		const bool kills = book.Died(a_refId, a_raiders, NpcSync::LocalPlayer());
		changed = true;
		return kills || (a_raiders.empty() && !Refuses(a_refId));
	}

	void OnOwners(const std::vector<Protocol::ActorOwner>& a_owners)
	{
		MainThread::Assert("RaidWard::OnOwners");
		for (const auto& owner : a_owners) {
			if (owner.playerId == 0 || !book.Alive(owner.refId)) {
				continue;
			}
			REX::INFO("RaidWard: {:08X} is alive in the raider's world again: shown here", owner.refId);
			changed = true;
			// Now, before NpcSync takes it for its mirror.
			if (const auto it = held.find(owner.refId); it != held.end()) {
				GiveBack(it->first, it->second);
				held.erase(it);
			}
		}
	}

	bool Spares(std::uint32_t a_refId)
	{
		return book.Spares(a_refId);
	}

	bool Ours(std::uint32_t a_refId)
	{
		return book.Ours(a_refId);
	}

	bool Hides(std::uint32_t a_refId)
	{
		return book.Judge(a_refId) == Do::kHide;
	}

	bool Refuses(std::uint32_t a_refId)
	{
		if (!book.Spares(a_refId)) {
			return false;
		}
		++refused;
		if (refusedLogged.size() < 1024 && refusedLogged.insert(a_refId).second) {
			REX::INFO("RaidWard: a death of {:08X} is not taken here: it is a settler of another player's raid, and stays alive in our world", a_refId);
		}
		return true;
	}

	void Frame()
	{
		MainThread::Assert("RaidWard::Frame");
		if (std::exchange(changed, false)) {
			wanted = book.All();
		}
		if ((wanted.empty() && held.empty()) || Hud::LoadingScreenUp()) {
			return;
		}
		for (auto it = held.begin(); it != held.end();) {
			if (!wanted.contains(it->first) || There(it->first) != it->second.actor) {
				GiveBack(it->first, it->second);
				it = held.erase(it);
			} else {
				++it;
			}
		}
		for (const auto& [id, what] : wanted) {
			const auto actor = There(id);
			if (!actor) {
				continue;
			}
			const auto [it, fresh] = held.try_emplace(id);
			auto& one = it->second;
			if (fresh || !Puppets::GuardedEssential(actor)) {
				one.actor = actor;
				one.essential = Puppets::GuardEssential(actor);  // (again after a script set its own: that is what it gets back)
			}
			if (what == Do::kHide && (one.hidden || !WithUs(id, actor))) {
				Hide(id, one, *actor);
			} else {
				Show(id, one, actor);
			}
		}
	}

	void BeforeSaveOrLoad()
	{
		GiveAllBack();
	}

	void OnGameLoaded()
	{
		// (Given back before the load. Should something still be held, its actor is gone: only our own books are touched.)
		for (auto& [id, one] : held) {
			if (one.hidden) {
				Puppets::Unregister(one.actor, id);
			}
		}
		held.clear();
	}

	void Reset()
	{
		if (MainThread::IsMain()) {
			GiveAllBack();
		} else {
			OnGameLoaded();
		}
		book.Clear();
		wanted.clear();
		changed = false;
		refusedLogged.clear();
	}

	std::string Describe()
	{
		return std::format("raidGuarded={} raidHidden={} raidHiddenSoFar={} raidDeathsRefused={} raidPutBack={}", held.size(),
			std::ranges::count_if(held, [](const auto& a_entry) { return a_entry.second.hidden; }), hiddenSoFar, refused, putBackPlace);
	}
}
