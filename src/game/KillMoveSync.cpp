#include "game/KillMoveSync.h"

#include "game/KillMoves.h"
#include "game/NpcSync.h"
#include "game/Puppets.h"
#include "game/RemotePlayers.h"
#include "game/SaveGuard.h"
#include "game/SyncAnimProbe.h"
#include "game/TextureFlush.h"
#include "game/WorldSync.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <mutex>
#include <format>
#include <unordered_map>
#include <utility>

namespace KillMoveSync
{
	namespace
	{
		using Clock = KillMoves::Clock;

		// A friend's kill move playing here, by its victim's form id.
		struct Playing
		{
			KillMoves::Replay replay;
			std::uint32_t     attacker = 0;  // form ids here
			std::uint32_t     victim = 0;
			bool              heldAttacker = false;
			bool              heldVictim = false;
			bool              deathNoted = false;  // a death of the victim waited (counted once)
		};
		std::unordered_map<std::uint32_t, Playing> playing;

		std::uint32_t reported = 0, played = 0, notPlayed = 0, noStart = 0, tooLong = 0, deathsHeld = 0;

		RE::Actor* ActorOf(std::uint32_t a_formId)
		{
			return a_formId != 0 ? SaveGuard::LookUp<RE::Actor>(a_formId) : nullptr;
		}

		// The victims of the replays here, for the XP hook (which may run off the main thread): while a replay plays
		// (until max), and a little after it is let go (KillMoves::XP_GRACE), as the engine's kill can come at its very end.
		std::mutex                                                  victimsLock;
		std::unordered_map<std::uint32_t, Clock::time_point> replayVictims;

		void NoteVictim(std::uint32_t a_formId, Clock::time_point a_until)
		{
			const std::scoped_lock l{ victimsLock };
			replayVictims[a_formId] = a_until;
		}

		// 1.11.240: the actor's kill (id 2230339) rewards our player at +102C: Actor::RewardExperience (id 2230428) on the
		// player, the dying actor its target (KillMoves.h, the XP). Its other callers (locks, terminals, discoveries) are left be.
		constexpr REL::ID     KILL{ 2230339 };
		constexpr REL::ID     REWARD{ 2230428 };
		constexpr std::size_t KILL_REWARD_CALL = 0x102C;
		constexpr std::size_t CALL_STUB = 14;

		using RewardFn = void (*)(RE::Actor*, float, bool, RE::TESObjectREFR*, RE::TESObjectREFR*);
		RewardFn                   originalReward = nullptr;
		std::atomic<std::uint32_t> xpKept{ 0 };

		// In place of the kill's reward: none for a victim of a friend's kill move replayed here (the friend's kill, whose XP
		// the party shares), the engine's own otherwise.
		void RewardHook(RE::Actor* a_actor, float a_xp, bool a_direct, RE::TESObjectREFR* a_target, RE::TESObjectREFR* a_weapon)
		{
			if (a_target) {
				const auto id = a_target->GetFormID();
				bool       replayed = false;
				{
					const std::scoped_lock l{ victimsLock };
					const auto             it = replayVictims.find(id);
					replayed = it != replayVictims.end() && Clock::now() < it->second;
				}
				if (replayed) {
					if (xpKept.fetch_add(1, std::memory_order_relaxed) < 20) {
						REX::INFO("KillMoveSync: the engine's {:.1f} kill XP for {:08X} not given: a friend's kill move, replayed here (the party shares its XP)", a_xp, id);
					}
					return;
				}
			}
			// The engine's own word that this XP is a kill's, and how much it is: our player's experience before and after the
			// grant (the engine's perks and difficulty applied). Party shares exactly that as kill XP, whatever the death event
			// names (a kill move's pair kills a copy midway with no death event naming our player: round 6), and no other XP
			// (round 8: XP from elsewhere a few seconds after a kill went as kill XP by the old timing).
			const auto values = RE::ActorValue::GetSingleton();
			const auto info = values ? values->experience : nullptr;
			const bool ours = a_actor && a_actor->IsPlayerRef() && info;
			const auto before = ours ? static_cast<const RE::ActorValueOwner&>(*a_actor).GetActorValue(*info) : 0.0f;
			originalReward(a_actor, a_xp, a_direct, a_target, a_weapon);
			if (ours) {
				WorldSync::NoteKillXp(static_cast<const RE::ActorValueOwner&>(*a_actor).GetActorValue(*info) - before);
			}
		}

		// A stand-in, or an NPC another game runs that we mirror: a copy, whose kill moves are replays.
		bool IsCopy(RE::Actor* a_actor)
		{
			if (Puppets::IsRegistered(a_actor)) {
				return true;
			}
			const auto session = NpcSync::SessionId(a_actor->GetFormID());
			return session != 0 && NpcSync::Mirrored(session);
		}

		void Let(Playing& a_playing)
		{
			NoteVictim(a_playing.victim, Clock::now() + KillMoves::XP_GRACE);
			if (a_playing.heldAttacker) {
				Puppets::Hold(ActorOf(a_playing.attacker), false);
			}
			if (a_playing.heldVictim) {
				Puppets::Hold(ActorOf(a_playing.victim), false);
			}
			a_playing.heldAttacker = a_playing.heldVictim = false;
		}

		void Refuse(std::string_view a_why, const Protocol::KillMove& a_move)
		{
			if (++notPlayed <= 20) {
				REX::INFO("KillMoveSync: player {}'s kill move ({:08X} on {:08X}, idle {:08X}) isn't played here: {}", a_move.playerId, a_move.attacker,
					a_move.victim, a_move.idle, a_why);
			}
		}

		// Both copies as a log line has them: the synced-animation mark, held, and how far apart.
		std::string Copies(RE::Actor* a_attacker, RE::Actor* a_victim)
		{
			const auto one = [](RE::Actor* a_actor) {
				return a_actor ? std::format("{:08X} synced={} held={}", a_actor->GetFormID(), SyncAnimProbe::InPair(a_actor), Puppets::IsHeld(a_actor)) :
				                 std::string{ "none" };
			};
			const auto apart = a_attacker && a_victim ? a_attacker->GetPosition().GetDistance(a_victim->GetPosition()) : -1.0f;
			return std::format("attacker {}, victim {}, {:.0f} apart", one(a_attacker), one(a_victim), apart);
		}

		// A friend's kill move waiting for one of our copies' synced animation to end (KillMoves::Arrive).
		struct Waiting
		{
			Protocol::KillMove move;
			Clock::time_point  since{};
			bool               deathNoted = false;  // a death of the victim waited with it (logged once)
		};
		std::vector<Waiting> waiting;
		constexpr std::size_t WAITING_MAX = 8;

		std::uint32_t adopted = 0, waited = 0, staleCleared = 0;

		// Each stand-in's synced-animation mark as last read (WatchMarks), and the lines that said a change, at most MARKS_LOGGED.
		std::unordered_map<std::uint32_t, bool> standInMarks;
		std::uint32_t                           marksLogged = 0;
		constexpr std::uint32_t                 MARKS_LOGGED = 40;
		Clock::time_point                       nextMarkLook{};

		// Once a second: each friend's stand-in's mark, logged as it changes (and as first read, when on), with whether a
		// start we saw explains it, so a rig run tells when a leftover mark comes (round 9 found one there all session).
		void WatchMarks(Clock::time_point a_now)
		{
			if (a_now < nextMarkLook) {
				return;
			}
			nextMarkLook = a_now + std::chrono::seconds(1);
			std::unordered_map<std::uint32_t, bool> now;
			for (const auto& player : RemotePlayers::List()) {
				if (!player.actor) {
					continue;
				}
				const auto id = player.actor->GetFormID();
				const bool marked = SyncAnimProbe::InPair(player.actor);
				now.emplace(id, marked);
				const auto before = standInMarks.find(id);
				const bool changed = before == standInMarks.end() ? marked : before->second != marked;
				if (changed && marksLogged < MARKS_LOGGED) {
					++marksLogged;
					REX::INFO("KillMoveSync: player {}'s stand-in {:08X} {} a synced-animation mark{}{}", player.id, id, marked ? "carries" : "no longer carries",
						marked ? (SyncAnimProbe::StartedLately(id, KillMoves::MAX_RUN) ? " (a start of ours on it lately)" : " (no start of ours on it: a leftover)") : "",
						marksLogged == MARKS_LOGGED ? " (the last such line)" : "");
				}
			}
			standInMarks = std::move(now);
		}

		// One try at a friend's kill move; false while it waits.
		bool Try(const Protocol::KillMove& a_move, Clock::time_point a_since, Clock::time_point a_now)
		{
			RE::Actor* attacker = nullptr;
			if (a_move.attacker == 0) {
				attacker = ActorOf(RemotePlayers::ActorIdOf(a_move.playerId));
			} else if (!NpcSync::RunsLocally(a_move.attacker)) {
				attacker = ActorOf(NpcSync::LocalRef(a_move.attacker));
			}
			const auto victimId = NpcSync::LocalRef(a_move.victim);
			const auto victim = ActorOf(victimId);
			const auto idle = RE::TESForm::GetFormByID<RE::TESIdleForm>(a_move.idle);
			if (!attacker || !victim || !idle) {
				Refuse(!idle ? "no such idle" : "a copy isn't here", a_move);
				return true;
			}
			if (!attacker->Get3D() || !victim->Get3D() || attacker->IsDead(false) || victim->IsDead(false)) {
				Refuse("a copy isn't loaded, or is dead", a_move);
				return true;
			}
			if (attacker->GetPosition().GetDistance(victim->GetPosition()) > KillMoves::MAX_APART) {
				Refuse("the copies are too far apart", a_move);
				return true;
			}
			if (playing.contains(victimId)) {
				Refuse("a replay plays on the victim already", a_move);
				return true;
			}
			// Held already (in furniture, or waiting to get in): its seat has it, and our letting go would take it from there.
			if (Puppets::IsHeld(attacker) || Puppets::IsHeld(victim)) {
				Refuse(std::format("a copy is held in furniture ({})", Copies(attacker, victim)), a_move);
				return true;
			}
			bool       attackerMarked = SyncAnimProbe::InPair(attacker);
			bool       victimMarked = SyncAnimProbe::InPair(victim);
			// A copy's mark no start of ours explains came with a save and stays (KillMoves::StaleMark): cleared, or the
			// engine's start refuses the copy and every friend's move on it is dropped.
			const auto clearStale = [&](RE::Actor* a_actor, bool& a_marked) {
				if (KillMoves::StaleMark(a_marked, SyncAnimProbe::StartedLately(a_actor->GetFormID(), KillMoves::MAX_RUN), IsCopy(a_actor))) {
					SyncAnimProbe::ClearMark(a_actor);
					a_marked = SyncAnimProbe::InPair(a_actor);
					if (++staleCleared <= 20) {
						REX::INFO("KillMoveSync: our copy {:08X} carried a synced-animation mark no start of this run set (a saved scene's); cleared{} for player {}'s kill move",
							a_actor->GetFormID(), a_marked ? ", yet it reads marked still" : "", a_move.playerId);
					}
				}
			};
			clearStale(attacker, attackerMarked);
			clearStale(victim, victimMarked);
			const auto arrival = KillMoves::Arrive(attackerMarked, victimMarked, a_now - a_since);
			if (arrival == KillMoves::Arrival::kWait) {
				return false;
			}
			if (arrival == KillMoves::Arrival::kRefuse) {
				Refuse(std::format("a copy stayed in a synced animation ({})", Copies(attacker, victim)), a_move);
				return true;
			}
			const auto process = attacker->currentProcess;
			if (arrival != KillMoves::Arrival::kAdopt && !process) {
				Refuse("the attacker has no process", a_move);
				return true;
			}
			const auto copies = Copies(attacker, victim);  // as they came, before our holds
			// Its death here is the friend's kill: the engine's pair kills it naming their stand-in, and no damage of theirs comes
			// (WorldSync::NoteKillMove; for an NPC we run, our death report names them, and the server credits their kill XP).
			WorldSync::NoteKillMove(victimId, a_move.playerId, a_move.attacker == 0);
			Playing entry{ .replay = { a_now }, .attacker = attacker->GetFormID(), .victim = victimId };
			// Copies follow their runners' states: held, the engine's pair places and animates them.
			if (Puppets::IsRegistered(attacker)) {
				Puppets::Hold(attacker, true);
				entry.heldAttacker = true;
			}
			if (Puppets::IsRegistered(victim)) {
				Puppets::Hold(victim, true);
				entry.heldVictim = true;
			}
			if (arrival == KillMoves::Arrival::kAdopt) {
				playing[victimId] = entry;
				NoteVictim(victimId, Clock::time_point::max());
				if (++adopted <= 20) {
					REX::INFO("KillMoveSync: player {}'s kill move ({:08X}) found our copies in a synced animation already, taken as its replay ({})",
						a_move.playerId, a_move.idle, copies);
				}
				return true;
			}
			const bool said = process->PlayIdle(*attacker, idle, victim);  // its answer isn't what tells a start (KillMoves.h): the mark is
			playing[victimId] = entry;
			NoteVictim(victimId, Clock::time_point::max());
			if (++played <= 20) {
				REX::INFO("KillMoveSync: player {}'s kill move played here{}: idle {:08X}, PlayIdle said {} ({})", a_move.playerId,
					a_now != a_since ? std::format(" after {} ms", std::chrono::duration_cast<std::chrono::milliseconds>(a_now - a_since).count()) : "",
					a_move.idle, said, copies);
			}
			return true;
		}
	}

	std::vector<Protocol::KillMove> TakeReports()
	{
		std::vector<Protocol::KillMove> out;
		for (const auto& start : SyncAnimProbe::TakeStarts()) {
			const auto attacker = ActorOf(start.first);
			const auto victim = ActorOf(start.second);
			if (!attacker || !victim) {
				continue;
			}
			const auto attackerSession = attacker->IsPlayerRef() ? 0 : NpcSync::SessionId(start.first);
			const auto victimSession = victim->IsPlayerRef() || Puppets::IsPuppet(victim) ? 0 : NpcSync::SessionId(start.second);
			const KillMoves::Start facts{
				.attackerIsPlayer = attacker->IsPlayerRef(),
				.attackerRunHere = attackerSession != 0 && NpcSync::RunsLocally(attackerSession),
				.attackerIsCopy = !attacker->IsPlayerRef() && IsCopy(attacker),
				.victimSessionId = victimSession,
				.idleFromPlugin = Protocol::IsDataFileForm(start.idle),
			};
			switch (KillMoves::Decide(facts)) {
			case KillMoves::Report::kPlayer:
			case KillMoves::Report::kNpc:
				out.push_back({ 0, facts.attackerIsPlayer ? 0 : attackerSession, victimSession, start.idle });
				if (++reported <= 20) {
					REX::INFO("KillMoveSync: a kill move of ours: {:08X} on {:08X} (idle {:08X}), shared", start.first, start.second, start.idle);
				}
				break;
			case KillMoves::Report::kReplay:
			case KillMoves::Report::kNotShared:
				break;
			}
		}
		return out;
	}

	bool XpHookInstalled()
	{
		return originalReward != nullptr;
	}

	bool InstallXpHook()
	{
		if (originalReward) {
			return true;
		}
		if (REL::GetTrampoline().free_size() < CALL_STUB) {
			REX::WARN("KillMoveSync: no room for the kill XP hook ({} bytes free); a friend's kill move replayed here gives our player its XP too", REL::GetTrampoline().free_size());
			return false;
		}
		const auto                  at = KILL.address() + KILL_REWARD_CALL;
		std::array<std::uint8_t, 5> bytes{};
		std::memcpy(bytes.data(), reinterpret_cast<const void*>(at), bytes.size());
		if (TextureFlush::CallTarget(bytes, at) != REWARD.address()) {
			REX::WARN("KillMoveSync: the kill's +{:X} doesn't call the XP reward where 1.11.240 does (another plugin's patch?); left as it is", KILL_REWARD_CALL);
			return false;
		}
		originalReward = reinterpret_cast<RewardFn>(REL::GetTrampoline().write_call<5>(at, &RewardHook));
		REX::INFO("KillMoveSync: the engine's kill XP is held back for the victims of friends' kill moves replayed here");
		return true;
	}

	void Apply(const Protocol::KillMove& a_move)
	{
		const auto now = Clock::now();
		if (Try(a_move, now, now)) {
			return;
		}
		if (waiting.size() >= WAITING_MAX) {
			return Refuse("too many kill moves wait already", a_move);
		}
		waiting.push_back({ a_move, now });
		++waited;
	}

	void Frame()
	{
		const auto now = Clock::now();
		WatchMarks(now);
		{
			const std::scoped_lock l{ victimsLock };
			std::erase_if(replayVictims, [now](const auto& a_victim) { return a_victim.second <= now; });
		}
		std::erase_if(waiting, [now](const Waiting& a_waiting) { return Try(a_waiting.move, a_waiting.since, now); });
		for (auto it = playing.begin(); it != playing.end();) {
			auto&      entry = it->second;
			const bool marked = SyncAnimProbe::InPair(ActorOf(entry.attacker)) || SyncAnimProbe::InPair(ActorOf(entry.victim));
			const auto step = KillMoves::Next(entry.replay, marked, now);
			if (step == KillMoves::Step::kWait) {
				++it;
				continue;
			}
			if (step == KillMoves::Step::kNoStart && ++noStart <= 20) {
				REX::INFO("KillMoveSync: the kill move played on {:08X} never started here; let go ({})", entry.victim, Copies(ActorOf(entry.attacker), ActorOf(entry.victim)));
			} else if (step == KillMoves::Step::kTooLong && ++tooLong <= 20) {
				REX::WARN("KillMoveSync: the kill move played on {:08X} ran past {} s; let go", entry.victim, std::chrono::duration_cast<std::chrono::seconds>(KillMoves::MAX_RUN).count());
			}
			Let(entry);
			it = playing.erase(it);
		}
	}

	bool HoldsDeath(std::uint32_t a_formId, std::chrono::steady_clock::duration a_sinceHeard)
	{
		const auto it = playing.find(a_formId);
		if (it == playing.end()) {
			// A move waiting to play on it (KillMoves::Arrive) holds its death too, or the death would land before the replay.
			const auto wait = std::ranges::find_if(waiting, [a_formId](const Waiting& a_waiting) { return NpcSync::LocalRef(a_waiting.move.victim) == a_formId; });
			if (wait == waiting.end() || !KillMoves::HoldsDeath(true, a_sinceHeard)) {
				return false;
			}
			if (!std::exchange(wait->deathNoted, true)) {
				REX::INFO("KillMoveSync: {:08X}'s death waits for the kill move waiting to play on it", a_formId);
			}
			return true;
		}
		if (!KillMoves::HoldsDeath(true, a_sinceHeard)) {
			return false;
		}
		if (!std::exchange(it->second.deathNoted, true) && ++deathsHeld <= 20) {
			REX::INFO("KillMoveSync: {:08X}'s death waits for the kill move played on it to end", a_formId);
		}
		return true;
	}

	void BeforeSaveOrLoad()
	{
		for (auto& [victim, entry] : playing) {
			Let(entry);
		}
		playing.clear();
		waiting.clear();
		const std::scoped_lock l{ victimsLock };
		replayVictims.clear();
	}

	std::string Describe()
	{
		return std::format("killMoves: reported={} played={} adopted={} waited={} staleCleared={} notPlayed={} noStart={} tooLong={} deathsHeld={} xpKept={} playing={} waiting={}",
			reported, played, adopted, waited, staleCleared, notPlayed, noStart, tooLong, deathsHeld, xpKept.load(), playing.size(), waiting.size());
	}
}
