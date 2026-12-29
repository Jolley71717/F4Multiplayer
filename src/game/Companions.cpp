#include "game/Companions.h"

#include "Text.h"
#include "game/CompanionRules.h"
#include "game/Dialogue.h"
#include "game/GameStop.h"
#include "game/Hud.h"
#include "game/NpcNaming.h"
#include "game/NpcSync.h"
#include "game/Papyrus.h"
#include "game/QuestSync.h"
#include "game/RemotePlayers.h"
#include "game/SessionDeaths.h"
#include "game/Story.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <format>
#include <mutex>
#include <optional>
#include <string_view>
#include <unordered_set>
#include <utility>

namespace Companions
{
	namespace
	{
		using Clock = CompanionRules::Clock;
		using Slot = CompanionRules::Slot;

		// The game's Followers quest (Fallout4.esm), whose aliases hold the player's companion and Dogmeat, and whose
		// FollowersScript recruits and dismisses them.
		constexpr std::uint32_t FOLLOWERS_QUEST = 0x000289E4;
		constexpr std::string_view COMPANION_ALIAS = "Companion";
		constexpr std::string_view DOGMEAT_ALIAS = "DogmeatCompanion";
		constexpr std::string_view SCRIPT = "FollowersScript";
		// The script's quiet dismissal: the companion (or Dogmeat), no message, no settlement menu (they go home).
		constexpr std::string_view CLEAR_COMPANION = "ClearCompanion";  // the Companion slot's (see Dismiss)
		constexpr std::string_view DISMISS_DOGMEAT = "DismissDogmeatCompanion";

		constexpr auto LOOK_INTERVAL = std::chrono::milliseconds(500);

		CompanionRules::Book                   book;
		std::vector<std::vector<std::uint8_t>> outgoing;
		Clock::time_point                      lastLook{};
		// The aliases' ids, found by name once (aliasesFound: looked). An id is any value, 0 among them (the Companion
		// alias is 0); an alias not in the quest is nullopt.
		bool                            aliasesFound = false;
		CompanionRules::FollowerAliases aliasIds;
		bool                            questMissingLogged = false;
		std::uint32_t                   dismissCallsRefused = 0;  // calls the VM wouldn't queue
		std::uint32_t                   dismissCallsQueued = 0;   // calls queued; the VM's answers to them below
		std::uint32_t                   unsettledLooks = 0;       // looks skipped: a save or load on, a loading screen, settling after a load, no cell
		std::uint32_t                   dismissalsWaiting = 0;    // refused copies that waited for their owner's stand-in to be beside them (OwnerBesideCopy), counted once each
		std::unordered_set<std::uint32_t> waiting;                // those waiting now (each counted and logged once)

		// The follow check (CompanionRules::FollowWatch): counted for `net status`, its lines capped in the log.
		CompanionRules::FollowWatch followWatch;
		std::uint32_t               followChecks = 0;
		std::uint32_t               oursAlong = 0;        // our companion beside our player after the move
		std::uint32_t               oursLeft = 0;         // ours anywhere else (left behind, or waiting where told)
		std::uint32_t               friendsWithOwner = 0;  // a friend's companion here, beside its owner's stand-in
		std::uint32_t               friendsApart = 0;      // a friend's companion here, its owner's stand-in elsewhere or far
		std::uint32_t               followLines = 0;
		constexpr std::uint32_t     FOLLOW_LINES = 80;

		// What the VM said of a dismissal it was given, on one of its threads: it ran the function (returned), or cancelled
		// the call. Frame logs each with what the alias holds then, so a dismissal that runs and still leaves the companion
		// in the alias says so in the log, as one that never runs does by its missing answer (queued above the answers).
		struct DismissAnswer
		{
			std::uint32_t id = 0;
			Slot          slot = Slot::kCompanion;
			bool          ran = false;
			bool          restore = false;  // the call recruited the previous companion again (Restore), not a dismissal
		};
		std::mutex                  answersLock;
		std::vector<DismissAnswer>  answers;
		std::uint32_t               dismissCallsRan = 0;
		std::uint32_t               dismissCallsCancelled = 0;
		std::uint32_t               restoreCallsRan = 0;        // the VM's answers to the restores (Restore)
		std::uint32_t               restoreCallsCancelled = 0;
		std::uint32_t               restoreCallsRefused = 0;    // restores that couldn't be queued
		constexpr std::size_t       MAX_ANSWERS = 16;

		class DismissDone final :
			public RE::BSScript::IStackCallbackFunctor
		{
		public:
			DismissDone(std::uint32_t a_id, Slot a_slot, bool a_restore = false) :
				answer{ a_id, a_slot, false, a_restore }
			{}

			void CallQueued() override {}
			void CallCanceled() override { Give(false); }
			void StartMultiDispatch() override {}
			void EndMultiDispatch() override {}
			void operator()(RE::BSScript::Variable) override { Give(true); }

		private:
			void Give(bool a_ran)
			{
				if (given.exchange(true)) {
					return;
				}
				answer.ran = a_ran;
				std::scoped_lock l{ answersLock };
				if (answers.size() < MAX_ANSWERS) {
					answers.push_back(answer);
				}
			}

			DismissAnswer     answer;
			std::atomic<bool> given{ false };
		};

		RE::TESQuest* FollowersQuest()
		{
			return RE::TESForm::GetFormByID<RE::TESQuest>(FOLLOWERS_QUEST);
		}

		bool FindAliases()
		{
			if (aliasesFound) {
				return aliasIds.Any();
			}
			const auto quest = FollowersQuest();
			if (!quest) {
				if (!questMissingLogged) {
					questMissingLogged = true;
					REX::WARN("Companions: the Followers quest ({:08X}) is not in this game; companions are not shared", FOLLOWERS_QUEST);
				}
				return false;
			}
			std::vector<CompanionRules::AliasEntry> entries;
			for (const auto alias : quest->aliases) {
				if (alias) {
					entries.push_back({ alias->aliasName.c_str(), alias->aliasID });
				}
			}
			aliasIds = CompanionRules::FindFollowerAliases(entries, COMPANION_ALIAS, DOGMEAT_ALIAS);
			aliasesFound = true;
			if (!aliasIds.Any()) {
				REX::WARN("Companions: the Followers quest has no {} or {} alias; companions are not shared", COMPANION_ALIAS, DOGMEAT_ALIAS);
				return false;
			}
			REX::INFO("Companions: the Followers quest's aliases: {} = {}, {} = {}", COMPANION_ALIAS, CompanionRules::AliasText(aliasIds.companion), DOGMEAT_ALIAS,
				CompanionRules::AliasText(aliasIds.dogmeat));
			return true;
		}

		// The actor an alias holds, if any (nullopt: no such alias in this game's quest; an id of 0 is a real alias).
		RE::Actor* Aliased(RE::TESQuest* a_quest, const std::optional<std::uint32_t>& a_alias)
		{
			if (!a_alias) {
				return nullptr;
			}
			const auto ref = a_quest->GetAliasedRef(*a_alias).get();
			return ref ? ref->As<RE::Actor>() : nullptr;
		}

		// What the aliases hold now: plugins' NPCs alone (a robot built at a workbench is a runtime reference of this game
		// alone, its builder's by construction).
		std::vector<CompanionRules::Held> HeldNow(RE::TESQuest* a_quest)
		{
			std::vector<CompanionRules::Held> held;
			const auto add = [&](RE::Actor* a_actor, Slot a_slot) {
				if (a_actor && Protocol::IsShareableRef(a_actor->GetFormID()) && !a_actor->IsDeleted()) {
					held.push_back({ a_actor->GetFormID(), a_slot });
				}
			};
			add(Aliased(a_quest, aliasIds.companion), Slot::kCompanion);
			add(Aliased(a_quest, aliasIds.dogmeat), Slot::kDogmeat);
			return held;
		}

		// What the aliases hold, and the companions their own quest keeps ours though no alias holds them (QuestSync::HeldByQuests:
		// Curie at the lab between her 200 and 600 in the game that drives her quest): reported as held, so the server's book keeps
		// them ours meanwhile and a friend's recruit of them is refused. One kept so is marked (Held::kept): if the server
		// says it is another's (two games each drive her quest), there is no alias to dismiss it from.
		std::vector<CompanionRules::Held> HeldOrKept(RE::TESQuest* a_quest)
		{
			auto held = HeldNow(a_quest);
			for (const auto id : QuestSync::HeldByQuests()) {
				if (Protocol::IsShareableRef(id) && std::ranges::none_of(held, [&](const CompanionRules::Held& a_held) { return a_held.id == id; })) {
					held.push_back({ id, Slot::kCompanion, true });
				}
			}
			return held;
		}

		RE::Actor* LoadedActor(std::uint32_t a_id)
		{
			const auto form = RE::TESForm::GetFormByID(a_id);
			return form ? form->As<RE::Actor>() : nullptr;
		}

		std::string NameOf(std::uint32_t a_id)
		{
			const auto actor = LoadedActor(a_id);
			const auto name = actor ? actor->GetDisplayFullName() : nullptr;
			return name && *name ? std::string{ name } : std::string{ "?" };
		}

		// The same for a log line: a name a player typed stays out of it.
		std::string LogNameOf(std::uint32_t a_id)
		{
			const auto name = NpcNaming::LogName(LoadedActor(a_id));
			return name.empty() ? std::string{ "?" } : name;
		}

		std::string PlayerName(std::uint32_t a_playerId)
		{
			const auto name = RemotePlayers::NameOf(a_playerId);
			return name.empty() ? Text::Get("companion.someone") : name;
		}

		// Whether our player is in the NPC's conversation (a dismissal then would leave the menu open on an NPC whose
		// scripts are busy): the recruit's own dialogue, first of all.
		bool Busy(RE::Actor* a_actor)
		{
			return Dialogue::Holds(a_actor) || NpcSync::TalkingTo() == a_actor->GetFormID();
		}

		// Where our copy of the NPC stands, loaded or not (nothing: in no cell).
		std::optional<CompanionRules::Place> PlaceOf(const RE::Actor* a_actor)
		{
			const auto cell = a_actor ? a_actor->GetParentCell() : nullptr;
			if (!cell) {
				return std::nullopt;
			}
			const auto& at = a_actor->data.location;
			return cell->IsInterior() ? CompanionRules::Place{ cell->GetFormID(), 0, at.x, at.y, at.z } :
			                            CompanionRules::Place{ 0, cell->worldSpace ? cell->worldSpace->GetFormID() : 0, at.x, at.y, at.z };
		}

		// Where a player's stand-in is, as they last said (nothing: never heard from, or gone).
		std::optional<CompanionRules::Place> PlaceOfPlayer(std::uint32_t a_playerId)
		{
			const auto state = a_playerId != 0 ? RemotePlayers::LastStateOf(a_playerId) : std::nullopt;
			if (!state) {
				return std::nullopt;
			}
			return CompanionRules::Place{ state->cell, state->worldspace, state->x, state->y, state->z };
		}

		// Where the owner the server named stands to our copy (CompanionRules::OwnerAt). A copy that starts waiting for its
		// owner is counted and said once in the log.
		CompanionRules::OwnerAt WhereIsOwner(std::uint32_t a_id, std::uint32_t a_owner)
		{
			if (!RemotePlayers::Has(a_owner)) {
				return CompanionRules::OwnerAt::kGone;
			}
			if (CompanionRules::OwnerBesideCopy(PlaceOfPlayer(a_owner), PlaceOf(LoadedActor(a_id)))) {
				return CompanionRules::OwnerAt::kBeside;
			}
			if (waiting.size() < 64 && waiting.insert(a_id).second) {
				++dismissalsWaiting;
				REX::INFO("Companions: {:08X} ({}) is player {}'s by the server's word, but their stand-in is not beside it here: it waits for them (at most {} s)", a_id,
					LogNameOf(a_id), a_owner, std::chrono::duration_cast<std::chrono::seconds>(CompanionRules::OWNER_WAIT).count());
			}
			return CompanionRules::OwnerAt::kAway;
		}

		constexpr std::string_view SlotName(Slot a_slot) { return a_slot == Slot::kDogmeat ? DOGMEAT_ALIAS : COMPANION_ALIAS; }

		// The function a dismissal of that slot's copy calls (see Dismiss).
		constexpr std::string_view DismissFunction(Slot a_slot) { return a_slot == Slot::kDogmeat ? DISMISS_DOGMEAT : CLEAR_COMPANION; }

		// The script's quiet dismissal, queued to the script VM (it runs a frame or more later), as the game's own
		// FollowersScript has it (read off the game's scripts, FollowersScript.pex):
		//   DismissDogmeatCompanion(Bool ShowLocationAssignmentListIfAvailable, Bool SuppressDismissMessage): whoever the
		//   DogmeatCompanion alias holds. With no list and the message suppressed it runs only ClearDogmeatCompanion.
		//   ClearCompanion(): whoever the Companion alias holds. It is all DismissCompanion(actor, False, True) runs, after
		//   its first test, `Companion.GetActorReference() as CompanionActorScript as Actor == CompanionToDismiss` (two
		//   reviews of the script's disassembly agree: with the message suppressed and no list, nothing else).
		// Why the Companion slot calls ClearCompanion and not DismissCompanion: DismissCompanion's actor test fails for the
		// actor this plugin passes, for a reason not yet found. The rig, 2026-11-10: with the argument as Variable's operator=
		// types it (the actor's own script, CompanionActorScript) three calls ran and the alias held all along; packed as the
		// game's own packing of a form packs it, typed Actor, the VM ran the call and the alias still held him. The same call by
		// console (`cqf Followers "FollowersScript.DismissCompanion" <ref> 0 1`, whose argument the game packs itself) clears
		// it at once, so the cause most likely lies in how our call's argument reaches the script, not in the script. So the
		// Companion slot runs DismissCompanion's whole effect itself, with no actor to pack, as the Dogmeat slot's call has
		// none; the alias is read here, on the main thread just before the call is queued, to hold our copy: the test
		// DismissCompanion would have made, made a frame or more early.
		// What is left: ClearCompanion and DismissDogmeatCompanion clear whoever their alias holds when they run, and neither
		// takes an argument to check by, so a different companion recruited between our read and the call (the player picking
		// a recruit topic in another NPC's dialogue right after the refusal notice, or a backlogged VM) is the one let go. A
		// narrow window, accepted: rare, and recoverable (that companion stands where they are, our next look reports the
		// let-go, the player can recruit them again).
		// The clear turns the alias and the teammate flag off and sends the CompanionChange event; no scene is started (the
		// dismissal scene is reached from dialogue alone). False when it couldn't be queued: no script object, or the alias
		// no longer holds the copy.
		bool Dismiss(RE::TESQuest* a_quest, RE::Actor* a_actor, Slot a_slot)
		{
			const auto self = Papyrus::BoundObject(a_quest, SCRIPT, false);
			if (!self) {
				REX::WARN("Companions: the Followers quest has no {} object bound; can't dismiss {:08X}", SCRIPT, a_actor->GetFormID());
				return false;
			}
			// Only asked while the alias holds our copy (read this frame): the clears take whoever it holds, and a call that
			// can't do anything isn't made.
			if (Aliased(a_quest, a_slot == Slot::kDogmeat ? aliasIds.dogmeat : aliasIds.companion) != a_actor) {
				REX::INFO("Companions: the {} alias no longer holds {:08X}; nothing to dismiss this try", SlotName(a_slot), a_actor->GetFormID());
				return false;
			}
			const RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> done{ new DismissDone(a_actor->GetFormID(), a_slot) };
			if (a_slot == Slot::kDogmeat) {
				return Papyrus::CallOn(self, DISMISS_DOGMEAT, [](RE::BSScrapArray<RE::BSScript::Variable>& a_out) {
					a_out = RE::BSScrapArray<RE::BSScript::Variable>{ 2 };
					a_out[0] = false;  // ShowLocationAssignmentListIfAvailable
					a_out[1] = true;   // SuppressDismissMessage
				}, done);
			}
			return Papyrus::CallOn(self, CLEAR_COMPANION, [](RE::BSScrapArray<RE::BSScript::Variable>& a_out) {
				a_out = RE::BSScrapArray<RE::BSScript::Variable>{};
			}, done);
		}

		constexpr std::string_view SET_COMPANION = "SetCompanion";            // Actor.SetCompanion, on the companion's own script object
		constexpr std::string_view SET_DOGMEAT = "SetDogmeatCompanion";       // FollowersScript.SetDogmeatCompanion, on the quest's

		std::string RestoreCallName(Slot a_slot)
		{
			return a_slot == Slot::kDogmeat ? std::format("{}.{}", SCRIPT, SET_DOGMEAT) : std::format("Actor.{}", SET_COMPANION);
		}

		// The previous companion recruited again after a refused recruit took its place (CompanionRules::Restore), the game's
		// own way, with nothing of ours passed as an actor (an actor packed by us has failed the script's own comparison,
		// see Dismiss):
		//   The Companion slot: Actor.SetCompanion(True, True) called on the companion's own script object, the one bound to
		//   it (found, never made: making one has crashed the game on a mirrored NPC; the VM's FindBoundObject, +211A650
		//   ID 2315153, is asked without an exact match, so the CompanionActorScript object answers for "Actor"). Actor.psc
		//   runs Followers.SetCompanion(Self, True, True), as the game's own TIF_COMPrestonGarvey_000B1BA1 does with
		//   akSpeaker.SetCompanion(): Self is the very object the alias holds. Each COM quest's stage 80 runs the same
		//   FollowersScript.SetCompanion.
		//   The Dogmeat slot: FollowersScript.SetDogmeatCompanion(None), as DogmeatQuest's stage 80 calls it: with no
		//   argument it takes Game.GetCommonProperties().DogmeatRef.
		// Only made with both aliases empty (CompanionRules::Book::DueRestore): SetCompanion then dismisses nobody (its
		// DismissDogmeatCompanion finds no Dogmeat, and there is no Companion to dismiss), so no message or settlement list
		// is shown. What it does is a plain recruit: the alias, the teammate flag and keywords (CompanionDataToggle), follow
		// at medium distance, the CompanionChange event (CompanionActorScript restarts its with-player affinity timer, as on
		// any recruit). No affinity is changed by the switch or by this; the COM quest's stages are as the switch left them
		// (SetCompanion's own dismissal sets no stage 90, and this sets no stage 80, as the game's own switch doesn't).
		bool Restore(RE::TESQuest* a_quest, RE::Actor* a_actor, Slot a_slot)
		{
			const RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> done{ new DismissDone(a_actor->GetFormID(), a_slot, true) };
			if (a_slot == Slot::kDogmeat) {
				const auto self = Papyrus::BoundObject(a_quest, SCRIPT, false);
				return self && Papyrus::CallOn(self, SET_DOGMEAT, [](RE::BSScrapArray<RE::BSScript::Variable>& a_out) {
					a_out = RE::BSScrapArray<RE::BSScript::Variable>{ 1 };  // DogmeatRef = None
				}, done);
			}
			const auto self = Papyrus::BoundObject(a_actor, "Actor", false, false);
			if (!self) {
				REX::WARN("Companions: {:08X} has no script object bound; can't recruit it again", a_actor->GetFormID());
				return false;
			}
			return Papyrus::CallOn(self, SET_COMPANION, [](RE::BSScrapArray<RE::BSScript::Variable>& a_out) {
				a_out = RE::BSScrapArray<RE::BSScript::Variable>{ 2 };
				a_out[0] = true;  // SetCompanion
				a_out[1] = true;  // FillCompanionAlias
			}, done);
		}

		std::vector<DismissAnswer> TakeAnswers()
		{
			std::scoped_lock l{ answersLock };
			return std::exchange(answers, {});
		}

		// Whether the copy is alive and on its feet: a dead or downed one's alias is left alone until it is up (or the
		// aliases let it go on their own).
		bool Up(RE::Actor* a_actor)
		{
			const auto lifeState = static_cast<std::int32_t>(static_cast<RE::ActorState&>(*a_actor).lifeState);
			return !a_actor->IsDead(false) && lifeState != SessionDeaths::LIFE_DYING && lifeState != SessionDeaths::LIFE_DEAD && !SessionDeaths::GetsUp(lifeState, false);
		}

		std::string SpaceText(const std::optional<CompanionRules::Place>& a_place)
		{
			return !a_place          ? std::string{ "no cell" } :
			       a_place->cell != 0 ? std::format("cell {:08X}", a_place->cell) :
			                            std::format("worldspace {:08X}", a_place->worldspace);
		}

		// Whether the actor's AI runs a follow package now (Actor::IsFollowing, +C82660 ID 2230013: the current package's
		// type is follow, or the process holds a follow target). A companion told to wait is not following; a copy whose AI
		// is off holds whatever package it had.
		bool FollowingNow(RE::Actor* a_actor)
		{
			return a_actor && a_actor->currentProcess && a_actor->IsFollowing();
		}

		// The follow check (CompanionRules::FollowWatch), a while after our player came to another space: where each
		// companion our aliases hold stands to our player, and where each friend's companion loaded in our space stands to
		// its owner's stand-in. A log line each (capped), counted for `net status`. Nothing is changed.
		void FollowCheck(RE::TESQuest* a_quest, RE::PlayerCharacter* a_player)
		{
			++followChecks;
			const auto us = PlaceOf(a_player);
			const auto log = followLines < FOLLOW_LINES;
			if (log) {
				++followLines;
				REX::INFO("Companions: follow check, our player in {}: {} in our aliases, {} friends' companions known", SpaceText(us), HeldNow(a_quest).size(), FriendsCompanions().size());
			}
			for (const auto& held : HeldNow(a_quest)) {
				const auto actor = LoadedActor(held.id);
				const auto along = CompanionRules::AlongWith(us, PlaceOf(actor));
				++(along == CompanionRules::Along::kBeside ? oursAlong : oursLeft);
				if (log) {
					++followLines;
					REX::INFO("Companions: follow check, our player in {}: our {} {:08X} ({}) is {} ({}), following={}, runs here={}", SpaceText(us), SlotName(held.slot), held.id,
						LogNameOf(held.id), CompanionRules::AlongText(along), SpaceText(PlaceOf(actor)), FollowingNow(actor), NpcSync::RunsLocally(held.id));
				}
			}
			for (const auto id : FriendsCompanions()) {
				const auto actor = LoadedActor(id);
				const auto place = PlaceOf(actor);
				if (CompanionRules::AlongWith(us, place) == CompanionRules::Along::kElsewhere || !place) {
					continue;  // not in our space: nothing of ours to say about it
				}
				const auto owner = book.OwnerOf(id).value_or(0);
				const auto withOwner = CompanionRules::AlongWith(PlaceOfPlayer(owner), place);
				++(withOwner == CompanionRules::Along::kBeside ? friendsWithOwner : friendsApart);
				if (log) {
					++followLines;
					REX::INFO("Companions: follow check, our player in {}: player {}'s companion {:08X} ({}) is here, {} us; its owner's stand-in is {} it ({}), following={}, runs here={}",
						SpaceText(us), owner, id, LogNameOf(id), CompanionRules::AlongText(CompanionRules::AlongWith(us, place)), CompanionRules::AlongText(withOwner),
						SpaceText(PlaceOfPlayer(owner)), FollowingNow(actor), NpcSync::RunsLocally(id));
				}
			}
		}
	}

	bool AliasesReadable()
	{
		const auto player = RE::PlayerCharacter::GetSingleton();
		return Hud::IsSettled() && !Hud::LoadingScreenUp() && player && player->GetParentCell();
	}

	void Frame()
	{
		const auto now = Clock::now();
		if (now - lastLook < LOOK_INTERVAL || Story::InOpening() || !FindAliases()) {
			return;
		}
		lastLook = now;
		const auto quest = FollowersQuest();
		if (!quest) {
			return;
		}
		// Not while a save or load is on, a loading screen is up, or the game is settling after a load (Hud::IsSettled
		// covers the whole hold, from F4SE's pre-load message on), nor while our player is in no cell (the main menu with
		// the session still up): the aliases read then can come back empty, a let-go the owner never made, which the
		// server would act on (the companion freed, a friend's waiting copy granted first, the owner's refused after the
		// load). A dismissal queued then would run against the state before the load.
		const bool settled = AliasesReadable();
		if (!settled) {
			++unsettledLooks;
			(void)book.Look({}, now, false);  // nothing is read, reported or changed; the next settled look says it all
			return;
		}
		if (const auto player = RE::PlayerCharacter::GetSingleton()) {
			const auto us = PlaceOf(player);
			if (us && followWatch.Due({ us->cell, us->worldspace }, now)) {
				FollowCheck(quest, player);
			}
		}
		for (const auto& answer : TakeAnswers()) {
			const auto        held = Aliased(quest, answer.slot == Slot::kDogmeat ? aliasIds.dogmeat : aliasIds.companion);
			const std::string holds = held ? std::format("{:08X}", held->GetFormID()) : std::string{ "nothing" };
			const auto        function = answer.restore ? RestoreCallName(answer.slot) : std::format("{}.{}", SCRIPT, DismissFunction(answer.slot));
			if (!answer.ran) {
				++(answer.restore ? restoreCallsCancelled : dismissCallsCancelled);
				REX::WARN("Companions: the VM cancelled {} for {:08X} ({}); the {} alias holds {}", function, answer.id, LogNameOf(answer.id), SlotName(answer.slot), holds);
				continue;
			}
			++(answer.restore ? restoreCallsRan : dismissCallsRan);
			REX::INFO("Companions: the VM ran {} for {:08X} ({}); the {} alias holds {}", function, answer.id, LogNameOf(answer.id), SlotName(answer.slot), holds);
		}
		for (const auto& report : book.Look(HeldOrKept(quest), now, true)) {
			REX::INFO("Companions: our {} {:08X} ({}); reported", report.recruited ? "aliases hold" : "aliases let go of", report.refId, LogNameOf(report.refId));
			outgoing.push_back(Protocol::Encode(report));
		}
		for (const auto id : book.GivenUp(now)) {
			REX::WARN("Companions: {:08X} ({}) is still in our aliases after {} dismissals; left as it is", id, LogNameOf(id), CompanionRules::DISMISS_TRIES);
		}
		const bool aliasesEmpty = !Aliased(quest, aliasIds.companion) && !Aliased(quest, aliasIds.dogmeat);
		const auto dropsBefore = book.RestoresDropped();
		if (const auto due = book.DueRestore(now, aliasesEmpty)) {
			const auto actor = LoadedActor(due->id);
			if (!GameStop::Now() && actor && !Busy(actor) && Up(actor)) {
				if (Restore(quest, actor, due->slot)) {
					REX::INFO("Companions: {:08X} ({}) recruited again by {}: our recruit of {:08X} ({}) took its place and was refused", due->id, LogNameOf(due->id), RestoreCallName(due->slot),
						due->refused, LogNameOf(due->refused));
				} else {
					++restoreCallsRefused;
				}
				book.Restoring();  // one try: a recruit that didn't take leaves the player as the refusal did, free to recruit them
			}
		} else if (book.RestoresDropped() != dropsBefore) {
			REX::INFO("Companions: no companion recruited again after the refused recruit: {}", aliasesEmpty ? "the wait ran out, or it is another player's now" : "our aliases hold another");
		}
		if (const auto due = book.DueDismissal(now, WhereIsOwner)) {
			const auto actor = LoadedActor(due->id);
			if (GameStop::Now() || (actor && (Busy(actor) || !Up(actor)))) {
				return;  // after the pause, the conversation, or once the copy is up again
			}
			waiting.erase(due->id);
			if (due->attempt == 1) {  // the notice goes as the copy leaves, not at the refusal
				Hud::Notify(Text::Format("companion.theirs", { { "player", PlayerName(book.OwnerOf(due->id).value_or(0)) }, { "npc", NameOf(due->id) } }));
			}
			// An NPC the aliases hold but the game can't find counts as a try: the aliases say otherwise next look, or it is given up on.
			if (actor && Dismiss(quest, actor, due->slot)) {
				++dismissCallsQueued;
				REX::INFO("Companions: dismissing {:08X} ({}) by {}.{} (try {} of {}): player {}'s companion, not ours", due->id, LogNameOf(due->id), SCRIPT, DismissFunction(due->slot),
					due->attempt, CompanionRules::DISMISS_TRIES, book.OwnerOf(due->id).value_or(0));
			} else {
				++dismissCallsRefused;
			}
			book.Dismissing(due->id, now);  // a call that couldn't be queued counts as a try: nothing is gained by repeating it at once
		}
	}

	void OnOwner(const Protocol::CompanionOwner& a_owner)
	{
		const auto now = Clock::now();
		const auto word = book.OnOwner(a_owner, NpcSync::LocalPlayer(), now);
		const auto name = LogNameOf(a_owner.refId);
		switch (word.verdict) {
		case CompanionRules::Verdict::kNone:
			break;
		case CompanionRules::Verdict::kOurs:
			REX::INFO("Companions: {:08X} ({}) is ours", a_owner.refId, name);
			break;
		case CompanionRules::Verdict::kRefused:
			REX::INFO("Companions: {:08X} ({}) is player {}'s{}; our recruit is refused: our copy is dismissed beside them (or once they leave, or after the wait)", a_owner.refId, name, word.playerId, word.held ? ", held while they are away" : "");
			break;
		case CompanionRules::Verdict::kKept:
			REX::INFO("Companions: {:08X} ({}) is player {}'s{}; its own quest keeps it ours here and no alias of ours holds it: nothing to dismiss, reported again once they let it go",
				a_owner.refId, name, word.playerId, word.held ? ", held while they are away" : "");
			break;
		case CompanionRules::Verdict::kTheirs:
			REX::INFO("Companions: {:08X} ({}) is player {}'s", a_owner.refId, name, word.playerId);
			break;
		case CompanionRules::Verdict::kHeld:
			REX::INFO("Companions: {:08X} ({}) is held for player {}, who left", a_owner.refId, name, word.playerId);
			break;
		case CompanionRules::Verdict::kFree:
			REX::INFO("Companions: {:08X} ({}) is free", a_owner.refId, name);
			waiting.erase(a_owner.refId);
			break;
		case CompanionRules::Verdict::kFull:
			REX::WARN("Companions: the server keeps no more companions for us; {:08X} ({}) is left as it is", a_owner.refId, name);
			break;
		}
	}

	std::vector<std::vector<std::uint8_t>> TakeOutgoing()
	{
		return std::exchange(outgoing, {});
	}

	bool FollowsFriend(std::uint32_t a_refId)
	{
		const auto owner = book.OwnerOf(a_refId);
		return owner && *owner != 0 && *owner != NpcSync::LocalPlayer();
	}

	std::vector<std::uint32_t> FriendsCompanions()
	{
		return book.OthersOf(NpcSync::LocalPlayer());
	}

	void OnGameLoaded()
	{
		book.Reload();
		waiting.clear();
		followWatch.Reset();  // the save put each companion where it was: no door to check
		(void)TakeAnswers();  // answers to calls made before the load: logged against the loaded save's aliases they would mislead
		lastLook = {};
	}

	void Reset()
	{
		book.Reset();
		waiting.clear();
		followWatch.Reset();
		outgoing.clear();
		(void)TakeAnswers();
		lastLook = {};
	}

	bool Follows(std::uint32_t a_refId)
	{
		const auto quest = FindAliases() ? FollowersQuest() : nullptr;
		return quest && std::ranges::any_of(HeldNow(quest), [&](const CompanionRules::Held& a_held) { return a_held.id == a_refId; });
	}

	bool Ours(std::uint32_t a_refId)
	{
		const auto owner = book.OwnerOf(a_refId);
		return Follows(a_refId) && (!owner || *owner == NpcSync::LocalPlayer());
	}

	RE::Actor* Following()
	{
		if (!FindAliases()) {
			return nullptr;
		}
		const auto quest = FollowersQuest();
		const auto actor = quest ? Aliased(quest, aliasIds.companion) : nullptr;
		return actor && !actor->IsDeleted() && !actor->IsDead(false) ? actor : nullptr;
	}

	std::string Describe()
	{
		return book.Describe() + std::format(" callsQueued={} callsRan={} callsCancelled={} callsRefused={} unsettledLooks={} dismissalsWaiting={} followChecks={} oursAlong={} oursLeft={} friendsWithOwner={} friendsApart={} restoreCalls={}/{}/{}",
			dismissCallsQueued, dismissCallsRan, dismissCallsCancelled, dismissCallsRefused, unsettledLooks, dismissalsWaiting, followChecks, oursAlong, oursLeft, friendsWithOwner, friendsApart, restoreCallsRan, restoreCallsCancelled, restoreCallsRefused);
	}

	std::string List()
	{
		if (!FindAliases()) {
			return "no Followers quest or aliases";
		}
		const auto quest = FollowersQuest();
		if (!quest) {
			return "no Followers quest";
		}
		std::string out;
		for (const auto& held : HeldNow(quest)) {
			const auto owner = book.OwnerOf(held.id);
			out += std::format("{}={:08X} '{}' owner={} ours={} ", SlotName(held.slot), held.id, NameOf(held.id), owner.value_or(0), book.IsOurs(held.id));
		}
		if (out.empty()) {
			out = "aliases empty ";
		}
		// Each friend's companion our game has a copy of: where it stands to its owner's stand-in, whether its AI follows,
		// and whether our game runs it (a copy mirrored from the owner's game does not).
		for (const auto id : FriendsCompanions()) {
			const auto actor = LoadedActor(id);
			const auto owner = book.OwnerOf(id).value_or(0);
			out += std::format("friends={:08X} '{}' owner={} withOwner={} following={} runsHere={} ", id, NameOf(id), owner,
				CompanionRules::AlongText(CompanionRules::AlongWith(PlaceOfPlayer(owner), PlaceOf(actor))), FollowingNow(actor), NpcSync::RunsLocally(id));
		}
		const auto due = book.DueDismissal(Clock::now());
		out += std::format("dismissDue={:08X} ", due ? due->id : 0);
		return out + book.Describe();
	}
}
