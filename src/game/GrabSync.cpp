#include "game/GrabSync.h"

#include "game/CreatureKills.h"
#include "game/Dialogue.h"
#include "game/Downed.h"
#include "game/Equipment.h"
#include "game/GameStop.h"
#include "game/HookChain.h"
#include "game/KillPairs.h"
#include "game/NpcSync.h"
#include "game/OpenMenus.h"
#include "game/PlayerGrabs.h"
#include "game/Puppets.h"
#include "game/RemotePlayers.h"
#include "game/SaveGuard.h"
#include "game/Story.h"
#include "game/SyncAnimMark.h"
#include "game/SyncAnimProbe.h"
#include "game/WorldSync.h"

#include <algorithm>
#include <format>
#include <mutex>
#include <utility>

namespace GrabSync
{
	namespace
	{
		using Clock = PlayerGrabs::Clock;
		using PlayerGrabs::Over;

		// 1.11.240: takes an actor out of its synchronized animation (ID 2214441, +812AA0: the manager, its handle), as the
		// engine does for one that dies, whose 3D goes, or whose clip says "PairedStop".
		constexpr REL::ID LEAVE_PAIR{ 2214441 };

		// A pair of our own, on a friend's stand-in or our own player.
		struct Own
		{
			Protocol::PlayerGrab message;  // as it was reported
			KillMoves::Replay    replay;
			std::uint32_t        attacker = 0;  // form ids here
			std::uint32_t        victim = 0;
			bool                 heldVictim = false;
			bool                 ourPlayer = false;  // the engine's own pair, which it ends as it does without us
			bool                 stopped = false;    // a clip of the two said "PairedStop"
		};
		// A friend's, played here.
		struct Theirs
		{
			Protocol::PlayerGrab message;
			PlayerGrabs::Playing playing;
			std::uint32_t        attacker = 0;
			std::uint32_t        victim = 0;
			bool                 ourPlayer = false;
			bool                 heldAttacker = false;
			bool                 heldVictim = false;
		};
		// One of the two was still in another pair as it came.
		struct Waiting
		{
			Protocol::PlayerGrab message;
			std::uint32_t        localId = 0;
			Clock::time_point    since{};
		};
		constexpr std::size_t MOST = 16;  // at once, of each kind

		std::vector<Own>                  own;
		std::vector<Theirs>               theirs;
		std::vector<Waiting>              waiting;
		std::vector<Protocol::PlayerGrab> outgoing;
		std::uint32_t                     lastNumber = 0;
		std::optional<Clock::time_point>  ourLastEnd;    // when our own player was last let go
		std::optional<Clock::time_point>  checkPlayer;   // our player is watched for a mark left over since then (PlayerGrabs::After)

		std::uint32_t reported = 0, played = 0, onUs = 0, notPlayed = 0, noStart = 0, broken = 0, freed = 0, noPartner = 0, attacksLeft = 0, unstopped = 0, hitsLeft = 0;

		// 1.11.240: what runs when a clip says "PairedStop" (PairedStopHandler's call, +DFE950, ID 2235324): it takes the actor
		// out of its pair. The clip may be worked on off the main thread, so who said it waits here for Frame.
		constexpr REL::ID     PAIRED_STOP{ 2235324 };
		constexpr std::size_t HANDLER_CALL = 1;  // the handler's slot, after its destructor
		constexpr std::size_t STOPS_MAX = 64;
		using StopFn = bool (*)(void*, RE::Actor*, const RE::BSFixedString&);
		StopFn                     originalStop = nullptr;
		std::mutex                 stopsLock;
		std::vector<std::uint32_t> stops;

		bool PairedStopHook(void* a_handler, RE::Actor* a_actor, const RE::BSFixedString& a_text)
		{
			// Before the engine's own, which takes the mark off: once Frame sees it gone, the word is here.
			if (a_actor) {
				const std::scoped_lock l{ stopsLock };
				if (stops.size() < STOPS_MAX) {
					stops.push_back(a_actor->GetFormID());
				}
			}
			return originalStop(a_handler, a_actor, a_text);
		}

		RE::Actor* ActorOf(std::uint32_t a_formId)
		{
			return a_formId != 0 ? SaveGuard::LookUp<RE::Actor>(a_formId) : nullptr;
		}

		bool There(RE::Actor* a_actor)
		{
			return a_actor && a_actor->Get3D() && !a_actor->IsDead(false);
		}

		PlayerGrabs::Name NameOf(const Protocol::PlayerGrab& a_grab)
		{
			return { a_grab.playerId, a_grab.number };
		}

		// A kill move: its idle, or one above it, asks ShouldAttackKill. It is shared and played only with the blow it stands for
		// (KillPairs.h), and a grab that isn't one only without.
		bool IsKillMove(const RE::TESIdleForm* a_idle)
		{
			for (int depth = 0; a_idle && depth < 32; ++depth, a_idle = a_idle->parentIdle) {
				for (auto item = a_idle->conditions.head; item; item = item->next) {
					if (item->data.functionData.function.get() == RE::SCRIPT_OUTPUT::kScript_ShouldAttackKill) {
						return true;
					}
				}
			}
			return false;
		}

		void LeavePair(RE::Actor* a_actor)
		{
			const auto manager = RE::BGSSynchronizedAnimationManager::GetSingleton();
			if (!a_actor || !manager || !SyncAnimProbe::InPair(a_actor)) {
				return;
			}
			CreatureKills::Cut(a_actor);  // before the clip's end can say anything
			static REL::Relocation<void (*)(RE::BGSSynchronizedAnimationManager*, const RE::ObjectRefHandle&)> leave{ LEAVE_PAIR };
			const auto handle = a_actor->GetHandle();
			leave(manager, handle);
			// Its clip would play on without its partner.
			if (const auto process = a_actor->currentProcess; process && !a_actor->IsDead(false)) {
				process->StopCurrentIdle(a_actor, true, false);
			}
		}

		void Break(std::uint32_t a_attacker, std::uint32_t a_victim)
		{
			++broken;
			// The victim first: only the actor it is called for loses its mark at once (+80FED0), its partner when the manager next
			// works off its list. So our player moves again in this call.
			LeavePair(ActorOf(a_victim));
			LeavePair(ActorOf(a_attacker));
		}

		void Let(const Theirs& a_grab, Clock::time_point a_now)
		{
			if (a_grab.heldAttacker) {
				Puppets::Hold(ActorOf(a_grab.attacker), false);
			}
			if (a_grab.heldVictim) {
				Puppets::Hold(ActorOf(a_grab.victim), false);
			}
			if (a_grab.ourPlayer) {
				ourLastEnd = a_now;
				checkPlayer = a_now;
			}
		}

		void Refuse(std::string_view a_why, const Protocol::PlayerGrab& a_grab)
		{
			if (++notPlayed <= 20) {
				REX::INFO("GrabSync: {:08X}'s grab of player {} (idle {:08X}, number {} of player {}) isn't played here: {}; its hits count as ever", a_grab.attacker, a_grab.victim,
					a_grab.idle, a_grab.number, a_grab.playerId, a_why);
			}
		}

		PlayerGrabs::Player OurPlayer(RE::PlayerCharacter* a_player, Clock::time_point a_now)
		{
			const auto vats = RE::VATS::GetSingleton();
			const auto topics = Dialogue::TopicManager();
			const auto& state = static_cast<const RE::ActorState&>(*a_player);
			return {
				.inWorld = WorldSync::InWorld() && a_player->Get3D(),
				.dead = a_player->IsDead(false),
				.down = Downed::IsDown(),
				.opening = Story::InOpening(),
				.paused = GameStop::Now(),
				.vats = OpenMenus::Open(OpenMenus::Menu::kVats) || (vats && vats->mode.any(RE::VATS::VATS_MODE_ENUM::kPlayback)),
				.talking = topics && topics->menuOpen,
				.furniture = a_player->DoGetSitSleepState() != RE::SIT_SLEEP_STATE::kNormal || static_cast<int>(state.interactingState) != 0,
				.powerArmor = Equipment::InPowerArmor(a_player),
				.killed = CreatureKills::Busy(),
				.sinceLast = ourLastEnd ? std::optional<Clock::duration>{ a_now - *ourLastEnd } : std::nullopt,
			};
		}

		// Our player's own game won't play the kill move: its runner is told, and ends it. The creature's hits count all along.
		void SayNo(const Protocol::PlayerGrab& a_grab)
		{
			auto no = a_grab;
			no.over = Protocol::PlayerGrab::REFUSED;
			no.blow.reset();
			outgoing.push_back(std::move(no));
		}

		// One try at a friend's grab; false while it waits.
		bool Try(const Protocol::PlayerGrab& a_grab, std::uint32_t a_localId, Clock::time_point a_since, Clock::time_point a_now)
		{
			const bool ourPlayer = a_grab.victim == a_localId;
			const auto refuse = [&](std::string_view a_why) {
				Refuse(a_why, a_grab);
				if (ourPlayer && a_grab.blow) {
					SayNo(a_grab);
				}
			};
			if (NpcSync::RunsLocally(a_grab.attacker) || NpcSync::Owner(a_grab.attacker) != a_grab.playerId) {
				refuse("they don't run it, as we know it");
				return true;
			}
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto attacker = ActorOf(NpcSync::LocalRef(a_grab.attacker));
			const auto victim = ourPlayer ? static_cast<RE::Actor*>(player) : ActorOf(RemotePlayers::ActorIdOf(a_grab.victim));
			const auto idle = RE::TESForm::GetFormByID<RE::TESIdleForm>(a_grab.idle);
			if (!idle || !There(attacker) || !There(victim)) {
				refuse(!idle ? "no such idle" : "a copy isn't here, loaded and alive");
				return true;
			}
			if (IsKillMove(idle) != a_grab.blow.has_value()) {
				refuse(a_grab.blow ? "it is no kill move" : "it is a kill move");
				return true;
			}
			if (ourPlayer) {
				if (const auto why = PlayerGrabs::WhyNot(OurPlayer(player, a_now))) {
					refuse(why);
					return true;
				}
			} else if (Equipment::InPowerArmor(victim)) {
				refuse("they are in power armor");
				return true;
			}
			if (!(attacker->GetPosition().GetDistance(victim->GetPosition()) <= KillMoves::MAX_APART)) {
				refuse("the two are too far apart");
				return true;
			}
			if (!Puppets::IsRegistered(attacker) || Puppets::IsHeld(attacker) || (!ourPlayer && Puppets::IsHeld(victim)) || theirs.size() >= MOST) {
				refuse("a copy is busy");
				return true;
			}
			// A pair still running on one of them, as KillMoves::Arrive; one on both isn't taken for this one: nothing says it is.
			if (SyncAnimProbe::InPair(attacker) || SyncAnimProbe::InPair(victim)) {
				if (a_now - a_since < KillMoves::START_WAIT) {
					return false;
				}
				refuse("one of them stayed in another paired animation");
				return true;
			}
			const auto process = attacker->currentProcess;
			if (!process) {
				refuse("the attacker has no process");
				return true;
			}
			if (ourPlayer && a_grab.blow && !CreatureKills::WouldPutDown(attacker, a_grab.attacker, *a_grab.blow)) {
				refuse("its blow wouldn't put us down");
				return true;
			}
			Theirs entry{ .message = a_grab, .playing = { .replay = { a_now } }, .attacker = attacker->GetFormID(), .victim = victim->GetFormID(), .ourPlayer = ourPlayer };
			// Copies follow their runners' states: held, the engine's pair places them. Our own player is held by the pair alone.
			Puppets::Hold(attacker, true);
			entry.heldAttacker = true;
			if (!ourPlayer) {
				Puppets::Hold(victim, true);
				entry.heldVictim = true;
			}
			theirs.push_back(entry);
			// Without the idle's own conditions (the false): the attacker's game has chosen it, and one asks for a human who isn't
			// the player. The answer isn't what tells a start: the mark is.
			const bool said = process->SetupSpecialIdle(*attacker, RE::DEFAULT_OBJECT::kActionIdle, idle, false, victim);
			++played;
			onUs += ourPlayer ? 1 : 0;
			if (played <= 20) {
				REX::INFO("GrabSync: {:08X}'s grab of {} played here (idle {:08X}, number {} of player {}), the engine said {}", a_grab.attacker,
					ourPlayer ? std::string{ "our player" } : std::format("player {}", a_grab.victim), a_grab.idle, a_grab.number, a_grab.playerId, said);
			}
			return true;
		}

		PlayerGrabs::Now Look(std::uint32_t a_attacker, std::uint32_t a_victim)
		{
			const auto attacker = ActorOf(a_attacker);
			const auto victim = ActorOf(a_victim);
			return { .marked = SyncAnimProbe::InPair(attacker) || SyncAnimProbe::InPair(victim), .attackerThere = There(attacker), .victimThere = There(victim) };
		}

		// TESIdleForm::childIdles (NiFormArray, which CommonLibF4 only declares): +64AC20 (ID 2207250) makes it, +649630
		// (ID 2207226) walks it.
		struct ChildIdles
		{
			void*             vtable;   // 00
			RE::TESIdleForm** idles;    // 08
			std::uint32_t     room;     // 10
			std::uint32_t     size;     // 14: one past the last used; one in between may be null
			std::uint32_t     used;     // 18
			std::uint32_t     growBy;   // 1C
		};
		static_assert(offsetof(ChildIdles, idles) == 0x08);
		static_assert(offsetof(ChildIdles, size) == 0x14);
		static_assert(sizeof(ChildIdles) == 0x20);

		// The third-person partner of a first-person idle (PlayerGrabs::ThirdPersonEvent): itself when it needs none, null when
		// it has none.
		const RE::TESIdleForm* ForFriends(const RE::TESIdleForm* a_idle)
		{
			const auto event = a_idle ? a_idle->animEventName.c_str() : nullptr;
			if (!event) {
				return nullptr;
			}
			const auto third = PlayerGrabs::ThirdPersonEvent(event);
			if (third.empty()) {
				return a_idle;
			}
			// Its parent's children: the data handler's own list of idles stays empty (a plugin's loading, +2EA560 ID 2192328, adds none to it).
			const auto children = a_idle->parentIdle ? reinterpret_cast<const ChildIdles*>(a_idle->parentIdle->childIdles) : nullptr;
			for (std::uint32_t i = 0; children && children->idles && i < children->size; ++i) {
				const auto other = children->idles[i];
				if (other && other->animEventName == std::string_view{ third }) {
					return other;
				}
			}
			return nullptr;
		}

		// Our own pair is over: the others are told, the stand-in follows its player again.
		void EndOwn(Own& a_own, Over a_over)
		{
			if (a_over == Over::kCut && !a_own.ourPlayer) {
				Break(a_own.attacker, a_own.victim);
			}
			if (a_own.heldVictim) {
				Puppets::Hold(ActorOf(a_own.victim), false);
			}
			a_own.message.over = static_cast<std::uint8_t>(a_over);
			a_own.message.blow.reset();  // only a beginning has one
			outgoing.push_back(a_own.message);
		}
	}

	void OnStart(RE::Actor* a_attacker, RE::Actor* a_victim, std::uint32_t a_idle)
	{
		const bool ourPlayer = a_victim && a_victim->IsPlayerRef();
		const auto victim = a_victim && !ourPlayer ? RemotePlayers::PlayerIdFor(a_victim->GetFormID()) : 0;
		const auto attacker = a_attacker && !a_attacker->IsPlayerRef() ? NpcSync::SessionId(a_attacker->GetFormID()) : 0;
		if ((victim == 0 && !ourPlayer) || attacker == 0 || !NpcSync::RunsLocally(attacker) || !Protocol::IsDataFileForm(a_idle) || own.size() >= MOST ||
			Equipment::InPowerArmor(a_victim)) {
			return;
		}
		std::optional<Protocol::KillBlow> blow;
		if (IsKillMove(RE::TESForm::GetFormByID<RE::TESIdleForm>(a_idle))) {
			blow = CreatureKills::TakeBlow(a_attacker, a_victim);
			if (!blow) {
				// Not one our answer let begin: nobody else can judge it.
				if (!ourPlayer) {
					Break(a_attacker->GetFormID(), a_victim->GetFormID());
				}
				return;
			}
		}
		auto idle = a_idle;
		if (ourPlayer) {
			const auto shown = ForFriends(RE::TESForm::GetFormByID<RE::TESIdleForm>(a_idle));
			if (!shown || !Protocol::IsDataFileForm(shown->GetFormID())) {
				if (++noPartner <= 20) {
					REX::INFO("GrabSync: {:08X}, which we run, grabbed our player with a first-person idle ({:08X}) that has no third-person partner: not shared", attacker, a_idle);
				}
				return;
			}
			idle = shown->GetFormID();
		}
		Own entry{ .message = { .attacker = attacker, .victim = victim, .idle = idle, .number = ++lastNumber, .blow = blow }, .replay = { Clock::now() }, .attacker = a_attacker->GetFormID(),
			.victim = a_victim->GetFormID(), .ourPlayer = ourPlayer };
		// Its player's own reported place would pull the stand-in out of the animation.
		if (!ourPlayer && !Puppets::IsHeld(a_victim)) {
			Puppets::Hold(a_victim, true);
			entry.heldVictim = true;
		}
		outgoing.push_back(entry.message);
		own.push_back(entry);
		if (++reported <= 20) {
			REX::INFO("GrabSync: {:08X}, which we run, {} {} (idle {:08X}, shown as {:08X}, our number {}): shared", attacker, blow ? "began a kill move on" : "grabbed",
				ourPlayer ? std::string{ "our player" } : std::format("player {}", victim), a_idle, idle, entry.message.number);
		}
	}

	std::vector<Protocol::PlayerGrab> TakeReports(std::uint32_t a_localId)
	{
		for (auto& grab : outgoing) {
			if (grab.victim == 0) {
				grab.victim = a_localId;
			}
		}
		return std::exchange(outgoing, {});
	}

	void Install()
	{
		if (originalStop) {
			return;
		}
		const auto slot = RE::VTABLE::PairedStopHandler[0].address() + sizeof(void*) * HANDLER_CALL;
		if (!HookChain::Note(HookChain::AtSlot(*reinterpret_cast<const std::uintptr_t*>(slot), PAIRED_STOP.address()), "GrabSync: a paired clip's stop")) {
			REX::WARN("GrabSync: a paired clip's stop isn't handled where 1.11.240 does it (another plugin's patch?); left as it is, and a grab cut off early counts as played to its end");
			return;
		}
		originalStop = *reinterpret_cast<StopFn*>(slot);  // set before the patch, so the hook never finds none
		REL::WriteSafeData(slot, reinterpret_cast<std::uintptr_t>(&PairedStopHook));
		REX::INFO("GrabSync: hears a paired clip's stop");
	}

	void Apply(const Protocol::PlayerGrab& a_grab, std::uint32_t a_localId)
	{
		const auto now = Clock::now();
		// Our creature's kill move, refused by its victim's own game: over in every game, and not tried again at once.
		if (a_grab.over == Protocol::PlayerGrab::REFUSED) {
			const auto it = std::ranges::find_if(own, [&](const Own& a_own) {
				return a_own.message.number == a_grab.number && a_own.message.attacker == a_grab.attacker && a_own.message.victim == a_grab.playerId && a_own.message.blow;
			});
			if (it != own.end()) {
				REX::INFO("GrabSync: player {} refused our {:08X}'s kill move (number {}): let go", a_grab.playerId, a_grab.attacker, a_grab.number);
				CreatureKills::Refused(it->attacker, it->victim);
				EndOwn(*it, Over::kCut);
				own.erase(it);
			}
			return;
		}
		const auto same = [&](const auto& a_entry) { return NameOf(a_entry.message) == NameOf(a_grab); };
		if (a_grab.over != 0) {
			std::erase_if(waiting, same);
			if (const auto it = std::ranges::find_if(theirs, same); it != theirs.end()) {
				it->playing.over = static_cast<Over>(a_grab.over);
				it->playing.overAt = now;
			}
			return;
		}
		if (a_grab.playerId == a_localId || std::ranges::any_of(theirs, same) || std::ranges::any_of(waiting, same)) {
			return;
		}
		if (!Try(a_grab, a_localId, now, now)) {
			if (waiting.size() < MOST) {
				waiting.push_back({ a_grab, a_localId, now });
			} else {
				Refuse("too many wait already", a_grab);
				if (a_grab.victim == a_localId && a_grab.blow) {
					SayNo(a_grab);
				}
			}
		}
	}

	bool TakeOut(RE::Actor* a_actor)
	{
		if (!SyncAnimProbe::InPair(a_actor)) {
			return false;
		}
		LeavePair(a_actor);
		return true;
	}

	void Frame()
	{
		const auto now = Clock::now();
		{
			const std::scoped_lock l{ stopsLock };
			for (const auto id : stops) {
				for (auto& entry : own) {
					entry.stopped = entry.stopped || entry.attacker == id || entry.victim == id;
				}
			}
			stops.clear();
		}
		std::erase_if(own, [&](Own& a_own) {
			auto look = Look(a_own.attacker, a_own.victim);
			look.stopped = a_own.stopped || !originalStop;
			look.sameRunner = NpcSync::RunsLocally(a_own.message.attacker);
			const auto over = PlayerGrabs::Watch(a_own.replay, look, now);
			if (over == Over::kNot) {
				return false;
			}
			if (over == Over::kCut && a_own.replay.seen && look.attackerThere && look.victimThere && look.sameRunner && !look.marked && ++unstopped <= 20) {
				REX::INFO("GrabSync: our {:08X}'s grab (number {}) ended {} ms after its start with no stop from its clip: cut off", a_own.message.attacker, a_own.message.number,
					std::chrono::duration_cast<std::chrono::milliseconds>(now - a_own.replay.since).count());
			}
			EndOwn(a_own, over);
			return true;
		});
		std::erase_if(waiting, [&](const Waiting& a_waiting) { return Try(a_waiting.message, a_waiting.localId, a_waiting.since, now); });
		if (!theirs.empty()) {
			const auto players = RemotePlayers::List();
			std::erase_if(theirs, [&](Theirs& a_grab) {
				auto look = Look(a_grab.attacker, a_grab.victim);
				look.victimThere = look.victimThere && !(a_grab.ourPlayer && Downed::IsDown());  // the down's own animation comes next
				look.sameRunner = NpcSync::Owner(a_grab.message.attacker) == a_grab.message.playerId;
				const auto runner = std::ranges::find(players, a_grab.message.playerId, &RemotePlayers::Info::id);
				look.runnerThere = runner != players.end() && !runner->loading;
				const auto step = PlayerGrabs::Next(a_grab.playing, look, now);
				if (step == PlayerGrabs::Step::kPlay) {
					return false;
				}
				if (!a_grab.playing.replay.seen && ++noStart <= 20) {
					REX::INFO("GrabSync: {:08X}'s grab (number {} of player {}) never began here; its hits count as ever", a_grab.message.attacker, a_grab.message.number, a_grab.message.playerId);
				}
				if (!a_grab.playing.replay.seen && a_grab.ourPlayer && a_grab.message.blow && a_grab.playing.over == Over::kNot) {
					SayNo(a_grab.message);
				}
				if (step == PlayerGrabs::Step::kBreak) {
					Break(a_grab.attacker, a_grab.victim);
				}
				Let(a_grab, now);
				return true;
			});
		}
		// Whatever happened, our player moves again: a mark left over is taken off once more, and one with no animation behind it
		// is cleared (SyncAnimMark).
		if (checkPlayer) {
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto left = PlayerGrabs::After(SyncAnimProbe::InPair(player), now - *checkPlayer);
			if (left != PlayerGrabs::Left::kWait) {
				checkPlayer.reset();
			}
			if (left == PlayerGrabs::Left::kStuck) {
				++freed;
				REX::WARN("GrabSync: our player was still in a paired animation after a grab had ended; taken out of it");
				LeavePair(player);
				SyncAnimMark::OnGameStart();
			}
		}
		// Last: a pair broken off above has let go of our player, and the kill it had come to is done now.
		const auto player = RE::PlayerCharacter::GetSingleton();
		CreatureKills::Frame(RemotePlayers::Any(), player && !SyncAnimProbe::InPair(player) && !PlayerGrabs::WhyNot(OurPlayer(player, now)));
	}

	bool InGrab(const RE::Actor* a_actor)
	{
		const bool in = Has(a_actor);
		attacksLeft += in ? 1 : 0;
		return in;
	}

	bool Has(const RE::Actor* a_actor)
	{
		if (!a_actor || (theirs.empty() && own.empty())) {
			return false;
		}
		const auto id = a_actor->GetFormID();
		const auto has = [&](const auto& a_entry) { return a_entry.attacker == id || a_entry.victim == id; };
		return std::ranges::any_of(theirs, has) || std::ranges::any_of(own, has);
	}

	bool LeavesOut(std::uint32_t a_attacker)
	{
		const auto it = std::ranges::find_if(theirs, [&](const Theirs& a_grab) { return a_grab.ourPlayer && a_grab.message.blow && a_grab.message.attacker == a_attacker; });
		const bool out = KillPairs::LeavesOut(it != theirs.end(), it != theirs.end() && SyncAnimProbe::InPair(RE::PlayerCharacter::GetSingleton()));
		hitsLeft += out ? 1 : 0;
		return out;
	}

	void BeforeSaveOrLoad(bool a_save)
	{
		CreatureKills::BeforeSaveOrLoad(a_save);
		const auto now = Clock::now();
		for (auto& entry : own) {
			EndOwn(entry, Over::kCut);
		}
		for (const auto& entry : theirs) {
			Break(entry.attacker, entry.victim);
			Let(entry, now);
		}
		own.clear();
		theirs.clear();
		waiting.clear();
	}

	std::string Describe()
	{
		return std::format("grabs: reported={} played={} onUs={} notPlayed={} noStart={} broken={} freed={} unstopped={} attacksLeft={} hitsLeft={} own={} theirs={} waiting={}", reported, played, onUs, notPlayed, noStart,
			broken, freed, unstopped, attacksLeft, hitsLeft, own.size(), theirs.size(), waiting.size());
	}
}
