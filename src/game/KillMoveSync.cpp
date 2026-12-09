#include "game/KillMoveSync.h"

#include "game/KillMoves.h"
#include "game/NpcSync.h"
#include "game/Puppets.h"
#include "game/RemotePlayers.h"
#include "game/SaveGuard.h"
#include "game/SyncAnimProbe.h"

#include <algorithm>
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
			bool              watchAttacker = true;  // whose synced-animation mark tells the replay's start and end (KillMoves::Watched)
			bool              watchVictim = true;
			bool              deathNoted = false;  // a death of the victim waited (counted once)
		};
		std::unordered_map<std::uint32_t, Playing> playing;

		std::uint32_t reported = 0, played = 0, notPlayed = 0, noStart = 0, tooLong = 0, deathsHeld = 0;

		RE::Actor* ActorOf(std::uint32_t a_formId)
		{
			return a_formId != 0 ? SaveGuard::LookUp<RE::Actor>(a_formId) : nullptr;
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

		std::uint32_t adopted = 0, waited = 0;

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
			const bool attackerMarked = SyncAnimProbe::InPair(attacker);
			const bool victimMarked = SyncAnimProbe::InPair(victim);
			const auto arrival = KillMoves::Arrive(attackerMarked, victimMarked, a_now - a_since);
			if (arrival == KillMoves::Arrival::kWait) {
				return false;
			}
			const auto process = attacker->currentProcess;
			if (arrival != KillMoves::Arrival::kAdopt && !process) {
				Refuse("the attacker has no process", a_move);
				return true;
			}
			const auto copies = Copies(attacker, victim);  // as they came, before our holds
			Playing entry{ .replay = { a_now }, .attacker = attacker->GetFormID(), .victim = victimId };
			if (arrival == KillMoves::Arrival::kPlayStale) {
				entry.watchAttacker = !attackerMarked;
				entry.watchVictim = !victimMarked;
			}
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
				if (++adopted <= 20) {
					REX::INFO("KillMoveSync: player {}'s kill move ({:08X}) found our copies in a synced animation already, taken as its replay ({})",
						a_move.playerId, a_move.idle, copies);
				}
				return true;
			}
			const bool said = process->PlayIdle(*attacker, idle, victim);  // its answer isn't what tells a start (KillMoves.h): the mark is
			playing[victimId] = entry;
			if (++played <= 20) {
				REX::INFO("KillMoveSync: player {}'s kill move played here{}{}: idle {:08X}, PlayIdle said {} ({})", a_move.playerId,
					a_now != a_since ? std::format(" after {} ms", std::chrono::duration_cast<std::chrono::milliseconds>(a_now - a_since).count()) : "",
					arrival == KillMoves::Arrival::kPlayStale ? ", past a stale mark (the clear copy watched)" : "",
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
		std::erase_if(waiting, [now](const Waiting& a_waiting) { return Try(a_waiting.move, a_waiting.since, now); });
		for (auto it = playing.begin(); it != playing.end();) {
			auto&      entry = it->second;
			const bool marked = KillMoves::Watched(SyncAnimProbe::InPair(ActorOf(entry.attacker)), SyncAnimProbe::InPair(ActorOf(entry.victim)), entry.watchAttacker,
				entry.watchVictim);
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
	}

	std::string Describe()
	{
		return std::format("killMoves: reported={} played={} adopted={} waited={} notPlayed={} noStart={} tooLong={} deathsHeld={} playing={} waiting={}",
			reported, played, adopted, waited, notPlayed, noStart, tooLong, deathsHeld, playing.size(), waiting.size());
	}
}
