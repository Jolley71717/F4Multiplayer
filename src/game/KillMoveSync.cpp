#include "game/KillMoveSync.h"

#include "game/KillMoves.h"
#include "game/NpcSync.h"
#include "game/Puppets.h"
#include "game/RemotePlayers.h"
#include "game/SaveGuard.h"
#include "game/SyncAnimProbe.h"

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
			return Refuse(!idle ? "no such idle" : "a copy isn't here", a_move);
		}
		if (!attacker->Get3D() || !victim->Get3D() || attacker->IsDead(false) || victim->IsDead(false)) {
			return Refuse("a copy isn't loaded, or is dead", a_move);
		}
		if (attacker->GetPosition().GetDistance(victim->GetPosition()) > KillMoves::MAX_APART) {
			return Refuse("the copies are too far apart", a_move);
		}
		if (playing.contains(victimId) || SyncAnimProbe::InPair(attacker) || SyncAnimProbe::InPair(victim)) {
			return Refuse("a copy is in a paired animation already", a_move);
		}
		// Held already (in furniture, or waiting to get in): its seat has it, and our letting go would take it from there.
		if (Puppets::IsHeld(attacker) || Puppets::IsHeld(victim)) {
			return Refuse("a copy is held in furniture", a_move);
		}
		const auto process = attacker->currentProcess;
		if (!process) {
			return Refuse("the attacker has no process", a_move);
		}
		Playing entry{ .replay = { Clock::now() }, .attacker = attacker->GetFormID(), .victim = victimId };
		// Copies follow their runners' states: held, the engine's pair places and animates them.
		if (Puppets::IsRegistered(attacker)) {
			Puppets::Hold(attacker, true);
			entry.heldAttacker = true;
		}
		if (Puppets::IsRegistered(victim)) {
			Puppets::Hold(victim, true);
			entry.heldVictim = true;
		}
		process->PlayIdle(*attacker, idle, victim);  // its answer isn't what tells a start (KillMoves.h): the mark is
		playing[victimId] = entry;
		if (++played <= 20) {
			REX::INFO("KillMoveSync: player {}'s kill move played here: {:08X} on {:08X} (idle {:08X})", a_move.playerId, entry.attacker, victimId, a_move.idle);
		}
	}

	void Frame()
	{
		const auto now = Clock::now();
		for (auto it = playing.begin(); it != playing.end();) {
			auto&      entry = it->second;
			const bool marked = SyncAnimProbe::InPair(ActorOf(entry.attacker)) || SyncAnimProbe::InPair(ActorOf(entry.victim));
			const auto step = KillMoves::Next(entry.replay, marked, now);
			if (step == KillMoves::Step::kWait) {
				++it;
				continue;
			}
			if (step == KillMoves::Step::kNoStart && ++noStart <= 20) {
				REX::INFO("KillMoveSync: the kill move played on {:08X} never started here; let go", entry.victim);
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
		if (!KillMoves::HoldsDeath(it != playing.end(), a_sinceHeard)) {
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
	}

	std::string Describe()
	{
		return std::format("killMoves: reported={} played={} notPlayed={} noStart={} tooLong={} deathsHeld={} playing={}", reported, played, notPlayed, noStart,
			tooLong, deathsHeld, playing.size());
	}
}
