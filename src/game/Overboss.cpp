#include "game/Overboss.h"

#include "Protocol.h"

#include "game/CombatReactions.h"
#include "game/ConsoleQueue.h"
#include "game/Downed.h"
#include "game/EventTap.h"
#include "game/Hud.h"
#include "game/NpcSync.h"
#include "game/OurActs.h"
#include "game/OverbossRules.h"
#include "game/Papyrus.h"
#include "game/Puppets.h"
#include "game/QuestActors.h"
#include "game/QuestStageLayout.h"
#include "game/RemotePlayers.h"
#include "game/SaveGuard.h"
#include "game/StageRules.h"
#include "game/WorldSync.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <format>
#include <iterator>
#include <optional>
#include <utility>

namespace Overboss
{
	namespace
	{
		using namespace OverbossRules;
		using namespace std::chrono_literals;

		constexpr auto POLL = 500ms;
		constexpr auto SHIELD_POLL = 100ms;  // his shield, while the fight is on: it is down for a few seconds only
		constexpr auto RETRY = 5s;   // a stage or the gun asked for again, if the last asking did nothing
		constexpr auto UNSHIELD = 2s;  // the shield of one told dead taken down again, until he lies
		constexpr auto TARGETS = 3s;  // how often he is sent at everybody in the arena

		// The ids in this load order, 0 without Nuka-World.
		struct Ids
		{
			std::uint32_t                                       story = 0;
			std::uint32_t                                       gauntlet = 0;
			std::uint32_t                                       boss = 0;
			std::uint32_t                                       cell = 0;
			std::uint32_t                                       gunRef = 0;
			std::uint32_t                                       gun = 0;
			std::uint32_t                                       water = 0;
			std::uint32_t                                       shield = 0;
			std::array<std::uint32_t, std::size(DISCHARGES)> discharges{};
		};

		std::optional<Ids>                                                       ids;
		Clock::time_point                                                        nextPoll{};
		Clock::time_point                                                        nextShield{};
		bool                                                                     fightHere = false;  // as of the last look
		Clock::time_point                                                        nextStage{};
		Clock::time_point                                                        nextGun{};
		Clock::time_point                                                        nextTargets{};
		std::array<std::optional<Clock::time_point>, std::size(DISCHARGES)> playing{};  // each scene's start, as we saw it
		std::optional<bool>                                                      shieldUp;  // as last logged
		ShieldSay                                                                say;
		ShieldFollower                                                           follow;
		std::optional<Protocol::BossShield>                                      shieldToTell;
		Clock::time_point                                                        nextUnshield{};
		std::uint32_t                                                            shieldCalls = 0;
		std::uint32_t                                                            stagesSet = 0;
		std::uint32_t                                                            gunsGiven = 0;
		std::uint32_t                                                            waterHits = 0;
		std::uint32_t                                                            sentAt = 0;
		std::uint32_t                                                            scenesEnded = 0;

		const Ids* Find()
		{
			if (!ids) {
				const auto handler = RE::TESDataHandler::GetSingleton();
				if (!handler) {
					return nullptr;
				}
				const auto at = [&](std::uint32_t a_local) { return handler->LookupFormID(a_local, StageRules::FileName(StageRules::File::kNukaWorld)); };
				ids = Ids{ at(STORY), at(GAUNTLET), at(BOSS), at(CELL), at(GUN_REF), at(GUN), at(WATER), at(SHIELD), {} };
				for (std::size_t i = 0; i < std::size(DISCHARGES); ++i) {
					ids->discharges[i] = at(DISCHARGES[i]);
				}
			}
			return ids->story && ids->gauntlet && ids->boss ? &*ids : nullptr;
		}

		Stages Read(const Ids& a_ids)
		{
			const auto story = RE::TESForm::GetFormByID<RE::TESQuest>(a_ids.story);
			const auto gauntlet = RE::TESForm::GetFormByID<RE::TESQuest>(a_ids.gauntlet);
			Stages     out;
			if (!story || !gauntlet) {
				return out;
			}
			const auto told = [&](std::uint16_t a_stage) { return QuestStageLayout::IsStageDone(story, a_stage); };
			const auto own = [&](std::uint16_t a_stage) { return QuestStageLayout::IsStageDone(gauntlet, a_stage); };
			out.running = (gauntlet->data.flags & QuestActors::QUEST_RUNNING) != 0;
			out.storyGun = told(STORY_GUN);
			out.storyFight = told(STORY_FIGHT);
			out.storyKilled = told(STORY_KILLED);
			out.storyOpen = told(STORY_OPEN);
			out.gunTaken = own(GUN_TAKEN);
			out.ready = own(READY);
			out.fight = own(FIGHT);
			out.killed = own(KILLED);
			out.doors = own(DOORS);
			return out;
		}

		Spot SpotOf(const RE::NiPoint3& a_at)
		{
			return { a_at.x, a_at.y, a_at.z };
		}

		RE::Actor* Boss(const Ids& a_ids)
		{
			const auto boss = SaveGuard::LookUp<RE::Actor>(a_ids.boss);
			return boss && !boss->IsDeleted() && !boss->IsDisabled() && !boss->IsDead(false) && boss->Get3D() ? boss : nullptr;
		}

		// Whether a friend's game runs him: ours has only a copy, whose AI does not run.
		bool IsCopy(RE::Actor* a_boss)
		{
			const auto session = NpcSync::SessionId(a_boss->GetFormID());
			return Puppets::IsPuppet(a_boss) || (session && NpcSync::Mirrored(session));
		}

		bool Fights(const RemotePlayers::Info& a_friend)
		{
			return RemotePlayers::Up(a_friend.id) && !RemotePlayers::Silent(a_friend.id);
		}

		// Whether a friend's stand-in is in the arena, in our player's cell.
		bool FriendIn(const RE::TESObjectCELL* a_cell)
		{
			return std::ranges::any_of(RemotePlayers::List(), [&](const RemotePlayers::Info& a_friend) {
				const auto actor = a_friend.actor;
				return actor && !actor->IsDisabled() && actor->Get3D() && Targeted(actor->GetParentCell() == a_cell, Fights(a_friend), SpotOf(actor->data.location));
			});
		}

		void SetStage(const Ids& a_ids, std::uint16_t a_stage, Clock::time_point a_now)
		{
			if (a_now < nextStage) {
				return;
			}
			nextStage = a_now + RETRY;
			++stagesSet;
			REX::INFO("Overboss: setting the Gauntlet's stage {} here, as a friend's game has it", a_stage);
			OurActs::Note(a_ids.gauntlet, OurActs::By::kOverboss, OurActs::Act::kStageSet, a_stage);
			ConsoleQueue::Run(std::format("setstage {:08X} {}", a_ids.gauntlet, a_stage));
		}

		void HandGun(const Ids& a_ids, const Stages& a_stages, RE::PlayerCharacter* a_player, bool a_inCell, Clock::time_point a_now)
		{
			if (!a_inCell || a_stages.gunTaken || a_now < nextGun) {
				return;
			}
			const auto    ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_ids.gunRef);
			const auto    gun = RE::TESForm::GetFormByID(a_ids.gun);
			std::uint32_t held = 0;
			if (gun) {
				a_player->GetItemCount(held, gun, false);
			}
			const GunFacts facts{
				.inCell = a_inCell,
				.up = !a_player->IsDead(false) && !Downed::IsDown(),
				.lying = ref && !ref->IsDeleted() && !ref->IsDisabled() && ref->GetParentCell() == a_player->GetParentCell(),
				.holds = held != 0,
			};
			if (!gun || !GunDue(a_stages, facts)) {
				return;
			}
			nextGun = a_now + RETRY;
			// As a press on it ends (Drops' takes go the same way): the very reference their game has lying there, so its quest alias
			// goes with it, sets our 1250, and there is no second one to give.
			const RE::NiPointer<RE::TESObjectREFR> kept{ ref };
			a_player->PickUpObject(ref, 1, true);
			std::uint32_t now = 0;
			a_player->GetItemCount(now, gun, false);
			gunsGiven += now > held ? 1 : 0;
			REX::INFO("Overboss: a friend took the Thirst Zapper; our player {} the one in our own game", now > held ? "is handed" : "could not be handed");
		}

		void SendAtEveryone(RE::Actor* a_boss, RE::PlayerCharacter* a_player, Clock::time_point a_now)
		{
			if (a_now < nextTargets) {
				return;
			}
			nextTargets = a_now + TARGETS;
			const auto cell = a_boss->GetParentCell();
			const auto send = [&](RE::Actor* a_target, bool a_up) {
				// The native does nothing for one he already fights (CombatReactions::StartCombat, +10FBD30 ID 2251663).
				if (a_target && !a_target->IsDisabled() && a_target->Get3D() &&
					Targeted(cell && a_target->GetParentCell() == cell, a_up, SpotOf(a_target->data.location)) && CombatReactions::StartCombat(a_boss, a_target)) {
					++sentAt;
				}
			};
			send(a_player, !Downed::IsDown());
			for (const auto& friendOf : RemotePlayers::List()) {
				send(friendOf.actor, Fights(friendOf));
			}
		}

		void EndStuckScenes(const Ids& a_ids, bool a_copy, Clock::time_point a_now)
		{
			for (std::size_t i = 0; i < a_ids.discharges.size(); ++i) {
				const auto scene = RE::TESForm::GetFormByID<RE::BGSScene>(a_ids.discharges[i]);
				// kActive, which BGSScene::SetSceneActive sets and clears (+6376D0, ID 2206845).
				if (!scene || (scene->niFlags.flags & static_cast<std::uint32_t>(RE::BGSScene::BOOL_BITS::kActive)) == 0) {
					playing[i].reset();
					continue;
				}
				if (!playing[i]) {
					playing[i] = a_now;
				}
				if (EndsScene(a_copy, scene->currentActivePhase, a_now - *playing[i])) {
					// Scene.Stop (+1119D20, ID 2252269) goes through SetSceneActive, which queues the scene's end fragment like any end.
					Papyrus::CallMethod(scene, "Scene", "Stop", true);
					playing[i] = a_now;
					++scenesEnded;
					REX::INFO("Overboss: scene {:08X} of his short circuit ended here, where he is a friend's copy", scene->GetFormID());
				}
			}
		}

		// The quest's own function (OverbossRules::ShieldFollower::Step). A shield taken down also counts as hit now, as after a shot
		// of the script's own: it comes back faster the longer ago the last hit was.
		bool CallShield(const Ids& a_ids, float a_mod)
		{
			constexpr auto SCRIPT = "DLC04:DLC04MQ01GauntletQuestScript";
			const auto     quest = RE::TESForm::GetFormByID<RE::TESQuest>(a_ids.gauntlet);
			if (!quest || !Papyrus::CallMethod(quest, SCRIPT, "SetRaiderOverbossResistanceMult", false, a_mod)) {
				return false;
			}
			if (a_mod > 0.0f) {
				Papyrus::CallMethod(quest, SCRIPT, "RegisterForRaiderOverbossHitEvent", false);
			}
			++shieldCalls;
			return true;
		}

		// A friend's game has him dead while his shield is up here: invulnerable, he takes no kill (WorldSync tries it every 2 s).
		void UnshieldTheDead(const Ids& a_ids, Clock::time_point a_now)
		{
			if (a_now < nextUnshield || !WorldSync::ToldDead(a_ids.boss)) {
				return;
			}
			nextUnshield = a_now + UNSHIELD;
			const auto boss = SaveGuard::LookUp<RE::Actor>(a_ids.boss);
			if (boss && !boss->IsDeleted() && !boss->IsDead(false) && static_cast<RE::MagicTarget*>(boss)->IsInvulnerable()) {
				REX::INFO("Overboss: he is dead in a friend's game and his shield is up here; it is {}", CallShield(a_ids, 1.0f) ? "taken down for the kill" : "left, the script can't be called");
			}
		}

		void KeepShield(const Ids& a_ids, RE::Actor* a_boss, bool a_copy, Clock::time_point a_now)
		{
			const auto info = RE::TESForm::GetFormByID<RE::ActorValueInfo>(a_ids.shield);
			if (!info) {
				return;
			}
			const float value = std::clamp(static_cast<RE::ActorValueOwner*>(a_boss)->GetActorValue(*info), 0.0f, 1.0f);
			if (!a_copy) {
				follow.Forget();
				if (const auto session = NpcSync::SessionId(a_boss->GetFormID()); session && say.Due(value, a_now)) {
					shieldToTell = Protocol::BossShield{ session, value };
				}
				return;
			}
			say.Forget();
			if (const auto call = follow.Step(value, a_now); call && CallShield(a_ids, *call)) {
				const bool down = *call > 0.0f || value + *call > 0.0f;
				if (down != (value > 0.0f)) {
					REX::INFO("Overboss: his shield is {} here, as in the game that runs him", down ? "taken down" : "put up");
				}
			}
		}

		void NoteShield(const Ids& a_ids, RE::Actor* a_boss)
		{
			const auto info = RE::TESForm::GetFormByID<RE::ActorValueInfo>(a_ids.shield);
			if (!info) {
				return;
			}
			const float value = static_cast<RE::ActorValueOwner*>(a_boss)->GetActorValue(*info);
			const bool  up = value <= 0.0f;
			if (shieldUp != up) {
				shieldUp = up;
				REX::INFO("Overboss: his shield is {} here ({:.2f}; run by {})", up ? "up" : "down", value, IsCopy(a_boss) ? "a friend's game" : "ours");
			}
		}
	}

	void Frame(bool a_active)
	{
		const auto now = Clock::now();
		if (!a_active) {
			fightHere = false;
			return;
		}
		if (now < nextPoll) {
			if (fightHere && now >= nextShield && !Hud::LoadingScreenUp()) {
				nextShield = now + SHIELD_POLL;
				if (const auto forms = Find()) {
					if (const auto boss = Boss(*forms)) {
						KeepShield(*forms, boss, IsCopy(boss), now);
					}
				}
			}
			return;
		}
		nextPoll = now + POLL;
		fightHere = false;
		const auto player = RE::PlayerCharacter::GetSingleton();
		const auto cell = player ? player->GetParentCell() : nullptr;
		const auto forms = Find();
		if (!forms || !cell || Hud::LoadingScreenUp()) {
			return;
		}
		auto stages = Read(*forms);
		if (!stages.running) {
			return;
		}
		UnshieldTheDead(*forms, now);
		const bool inCell = cell->GetFormID() == forms->cell;
		stages.friendIn = inCell && stages.ready && !stages.fight && FriendIn(cell);
		if (const auto stage = Next(stages, inCell)) {
			SetStage(*forms, *stage, now);
		}
		HandGun(*forms, stages, player, inCell, now);
		const auto boss = inCell && FightOn(stages) ? Boss(*forms) : nullptr;
		if (!boss) {
			shieldUp.reset();
			playing = {};
			say.Forget();
			follow.Forget();
			return;
		}
		// Hostile to our player whatever his factions (+C7B260, ID 2229965), as he is to all of them now. The health bar on the
		// screen shows only for one that is (+A345E0, ID 2222391, asks Actor::GetHostileToActor). A copy runs no AI, so there it
		// changes nothing else.
		boss->boolFlags.set(RE::Actor::BOOL_FLAGS::kAngryWithPlayer);
		const bool copy = IsCopy(boss);
		if (!copy) {
			SendAtEveryone(boss, player, now);
		}
		EndStuckScenes(*forms, copy, now);
		fightHere = true;
		KeepShield(*forms, boss, copy, now);
		NoteShield(*forms, boss);
	}

	void OnFriendsBurst(std::uint32_t a_playerId, std::uint32_t a_explosion, const RE::NiPoint3& a_at)
	{
		const auto forms = Find();
		if (!forms || forms->water == 0 || a_explosion != forms->water || !FightOn(Read(*forms))) {
			return;
		}
		const auto boss = Boss(*forms);
		if (!boss || !WaterHit(SpotOf(a_at), SpotOf(boss->data.location))) {
			return;
		}
		// The shield's script asks for hits by the gun. Every game tells its own of every player's, so the shield goes down in all.
		const auto standIn = SaveGuard::LookUp<RE::Actor>(RemotePlayers::ActorIdOf(a_playerId));
		if (EventTap::TellScripts(boss, standIn, forms->gun)) {
			++waterHits;
			REX::INFO("Overboss: player {}'s water shot hit him; the shield's script is told ({} so far)", a_playerId, waterHits);
		}
	}

	void OnShield(const Protocol::BossShield& a_shield)
	{
		const auto forms = Find();
		if (forms && NpcSync::LocalRef(a_shield.refId) == forms->boss) {
			follow.Hear(a_shield.value, Clock::now());
		}
	}

	std::optional<Protocol::BossShield> TakeShield()
	{
		return std::exchange(shieldToTell, std::nullopt);
	}

	void Reset()
	{
		say.Forget();
		follow.Forget();
		shieldToTell.reset();
	}

	std::string Describe()
	{
		return std::format("overboss: stages={} guns={} waterHits={} sentAt={} scenesEnded={} shieldCalls={}", stagesSet, gunsGiven, waterHits, sentAt, scenesEnded, shieldCalls);
	}
}
