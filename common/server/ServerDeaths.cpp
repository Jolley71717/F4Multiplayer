#include "server/ServerRun.h"

// Hits on NPCs and their deaths: health, damage sent on to whoever runs one, and who killed it.

namespace ServerParts
{
	void ServerRun::answerDamage(std::uint32_t a_hitter, const Protocol::DamageAnswer& a_answer)
	{
		if (const auto key = keyOfPlayer(a_hitter)) {
			send(key, Protocol::Encode(a_answer, Protocol::MessageType::kDamageAnswer), true);
		}
	}

	std::uint64_t ServerRun::routeKey(std::uint32_t a_hitter, std::uint32_t a_seq)
	{
		return (std::uint64_t{ a_hitter } << 32) | a_seq;
	}

	void ServerRun::noteRouted(std::uint32_t a_hitter, std::uint32_t a_seq, std::uint32_t a_refId, std::uint32_t a_to, Clock::time_point a_now,
		Protocol::BlowBy a_byKind, std::uint32_t a_by)
	{
		if (a_seq == 0) {
			return;
		}
		if (routedDamage.size() >= MAX_ROUTED_DAMAGE && !routedDamage.contains(routeKey(a_hitter, a_seq))) {
			std::erase_if(routedDamage, [&](const auto& a_entry) { return a_now - a_entry.second.at >= ROUTE_KEEP; });
			if (routedDamage.size() >= MAX_ROUTED_DAMAGE) {
				// Full of hits still waiting: the oldest makes room, answered for the game it went to as if that game were
				// gone, so its hitter's copy gets it back rather than waits out its lost timer.
				const auto oldest = std::ranges::min_element(routedDamage, {}, [](const auto& a_entry) { return a_entry.second.at; });
				answerDamage(static_cast<std::uint32_t>(oldest->first >> 32),
					{ oldest->second.refId, static_cast<std::uint32_t>(oldest->first & 0xFFFFFFFFu), oldest->second.to, Protocol::DamageAnswer::Why::kNobodyRuns, 0.0f });
				routedDamage.erase(oldest);
			}
		}
		routedDamage[routeKey(a_hitter, a_seq)] = { .to = a_to, .refId = a_refId, .at = a_now, .byKind = a_byKind, .by = a_by };
	}

	// A player is gone (left, or dropped): the hits sent to their game are answered for it, "nobody runs it", so the
	// hitters' copies get them back now rather than after their lost timer; the hits of their own go with them.
	void ServerRun::answerRoutedTo(std::uint32_t a_gone)
	{
		for (auto it = routedDamage.begin(); it != routedDamage.end();) {
			const auto hitter = static_cast<std::uint32_t>(it->first >> 32);
			if (hitter == a_gone) {
				it = routedDamage.erase(it);
				continue;
			}
			if (it->second.to != a_gone) {
				++it;
				continue;
			}
			const auto seq = static_cast<std::uint32_t>(it->first & 0xFFFFFFFFu);
			answerDamage(hitter, { it->second.refId, seq, a_gone, Protocol::DamageAnswer::Why::kNobodyRuns, 0.0f });
			it = routedDamage.erase(it);
		}
	}

	void ServerRun::noteHostHadAlive(const Player& a_player, std::uint32_t a_refId)
	{
		if (a_player.local && hostHadAlive.size() < Protocol::MAX_WORLD_STATE_ACTORS) {
			hostHadAlive.insert(a_refId);
		}
	}

	// The player hurt the NPC or tried to take it over (see handleDeath).
	void ServerRun::noteFighting(Player& a_player, std::uint32_t a_refId, Clock::time_point a_now)
	{
		auto& fighting = a_player.fighting;
		if (fighting.size() >= MAX_FIGHTING && !fighting.contains(a_refId)) {
			std::erase_if(fighting, [&](const auto& a_entry) { return a_now - a_entry.second > options.deathGrace; });
			if (fighting.size() >= MAX_FIGHTING) {
				return;
			}
		}
		fighting[a_refId] = a_now;
	}

	bool ServerRun::wasFighting(const Player& a_player, std::uint32_t a_refId, Clock::time_point a_now)
	{
		const auto it = a_player.fighting.find(a_refId);
		return it != a_player.fighting.end() && a_now - it->second <= options.deathGrace;
	}

	// The NPC no longer runs in this player's game: another player took it over, or theirs let it go. It ran there
	// until now, so a death their game saw happen is believed for a while yet (see handleDeath).
	void ServerRun::noteRan(std::uint32_t a_playerId, std::uint32_t a_refId, Clock::time_point a_now)
	{
		for (auto& [key, other] : players) {
			if (other.id == a_playerId && other.welcomed) {
				noteFighting(other, a_refId, a_now);
			}
		}
	}

	// Whose kill a death is when its reporter's game names another player (ActorDeath::killerId: their damage took the
	// last of the NPC's health in the game that runs it, which is where it died). Believed only of a welcomed player who
	// was fighting it (their damage came through here, or their takeover claim, within Options::deathGrace), so no game
	// can hand a kill to someone who was nowhere near; else nobody's (0), as before the field was there.
	std::uint32_t ServerRun::friendsKill(const Player& a_reporter, const Protocol::ActorDeath& a_death, Clock::time_point a_now)
	{
		if (a_death.killerId == 0 || a_death.killed || a_death.foundDead || a_death.killerId == a_reporter.id) {
			return 0;
		}
		for (const auto& [key, other] : players) {
			if (other.id == a_death.killerId && other.welcomed && wasFighting(other, a_death.refId, a_now)) {
				return other.id;
			}
		}
		return 0;
	}

	// The session has the NPC dead, and this player's game just had it alive: it hit it, offered to run it, or the NPC
	// hit a stand-in there (its cell reset in that game, or its save is from before the kill). Told its death again, as
	// the world state would, at most once per Options::remindDeadEvery for each NPC: its game kills its copy (WorldSync's
	// TakeDeath kills one alive here though known dead), so every game has it dead until the host's world brings it
	// back. Before, every report about it was dropped without a word and the game fought a copy alive only there. Not
	// the host's game: its offer to run one that came back is the revival (handleClaims), and a reminder would kill
	// what came back.
	// Not at the first report either: the players mostly walk into a reset camp together, and the host's game offers
	// each raider in the same moment the joiner's does. A reminder sent on the joiner's claim, with the host's offer
	// next in the queue, killed the joiner's copy just before the host's game brought the raider back: a corpse for the
	// joiner, hitting them unseen, for the rest of the session. So the death is told again only once the game has
	// reported about the NPC for Options::aliveAgainGrace, the time the host's game is given to bring one back, with the
	// NPC still dead; then every Options::remindDeadEvery while it keeps reporting. A silence of aliveAgainGrace ends
	// the run: its next report starts the wait again (its cell reset once more, days later).
	void ServerRun::remindDead(Player& a_player, std::uint32_t a_refId, Clock::time_point a_now)
	{
		if (a_player.local || !a_player.welcomed || raidBook.Has(a_refId)) {  // (a raid's dead kill nobody's copy: RaidBook.h)
			return;
		}
		auto& reminded = a_player.deadReminded;
		auto  it = reminded.find(a_refId);
		if (it == reminded.end()) {
			if (reminded.size() >= MAX_REMINDED) {
				std::erase_if(reminded, [&](const auto& a_entry) { return a_now - a_entry.second.last >= options.aliveAgainGrace; });
				if (reminded.size() >= MAX_REMINDED) {
					return;
				}
			}
			it = reminded.try_emplace(a_refId, Player::DeadReminder{ a_now, a_now, {} }).first;
		} else if (a_now - it->second.last >= options.aliveAgainGrace) {
			it->second = { a_now, a_now, {} };
		}
		auto& reminder = it->second;
		// A hosted session: the host's game brings a dead NPC back (handleClaims, cameBack) when it has it alive and
		// loaded. A reminder is right only once that game has had the chance for aliveAgainGrace and didn't: its world
		// not stale, its last request older than the grace, its player within loaded-cell reach of where the NPC fell
		// (or of the reporter when the fall isn't known), in the same space. Until then the joiner fights its own copy,
		// as before reminders, and the host's arrival revives it for everyone. On a dedicated server the player who
		// stands for the host (hostPlayer) is the one whose game is waited for. The reporter itself, when it is that
		// player, has no one to wait for.
		const auto      host = hostPlayer();
		const bool      hostHere = host && host != &a_player;
		bool            hostNear = false;
		if (hostHere && !host->worldStale && a_now - host->worldAskedAt >= options.aliveAgainGrace && host->hasState && a_player.hasState) {
			float x = a_player.state.x, y = a_player.state.y, z = a_player.state.z;
			if (const auto fell = deathPositions.find(a_refId); fell != deathPositions.end()) {
				x = fell->second[0], y = fell->second[1], z = fell->second[2];
			}
			const float dx = host->state.x - x, dy = host->state.y - y, dz = host->state.z - z;
			hostNear = host->state.cell == a_player.state.cell && host->state.worldspace == a_player.state.worldspace &&
			           dx * dx + dy * dy + dz * dz <= REVIVE_REACH * REVIVE_REACH;
		}
		if (hostHere && (!hostNear || !reminder.hostSeen)) {
			// The host's grace starts when its game is there to offer the NPC: at the first report that finds it there, not
			// at an earlier one made while it was away (or a sparse reporter would be reminded just as the host arrived).
			reminder.since = a_now;
			reminder.last = a_now;
			reminder.hostSeen = hostNear;
			return;
		}
		reminder.last = a_now;
		if (a_now - reminder.since < options.aliveAgainGrace || (reminder.told != Clock::time_point{} && a_now - reminder.told < options.remindDeadEvery)) {
			return;
		}
		reminder.told = a_now;
		++deadReminders;
		const auto at = deathPositions.find(a_refId);
		Protocol::ActorDeath death{ a_refId, 0, false };
		if (at != deathPositions.end()) {
			death.x = at->second[0];
			death.y = at->second[1];
			death.z = at->second[2];
		}
		send(a_player.key, Protocol::Encode(death, Protocol::MessageType::kActorDied), true);
	}

	// A death the session took (its killerId and playerId set): its killer's kill XP is covered for one kill more
	// (common/XpBook.h), and any of theirs that waited for it goes to the others now.
	void ServerRun::creditKill(const Protocol::ActorDeath& a_death)
	{
		const auto killerId = Protocol::KillerOf(a_death);
		const auto key = killerId != 0 ? keyOfPlayer(killerId) : ConnectionKey{ 0 };
		const auto it = key != 0 ? players.find(key) : players.end();
		if (it == players.end() || !it->second.welcomed) {
			return;
		}
		auto&       killer = it->second;
		const float xp = budgetOf(killer).xp.Kill(Clock::now());
		if (xp >= 1.0f) {
			broadcast(Protocol::Encode(Protocol::XpGain{ killer.id, xp }, Protocol::MessageType::kPartyXp), true, killer.key);
		}
	}

	// Whether a friend may have seen this death of the host's game's: a welcomed player other than the host's game in the
	// same interior cell, or outdoors in the same worldspace within REVIVE_REACH of where it fell (of the host when that
	// isn't known: a found-dead report, a death with no 3D), so their game had it loaded and saw it die. Such a death is
	// a shared event, not the host's world's own (hostDeaths): the host dying mid-fight and loading the newest save, from
	// before it, would otherwise bring the raiders back alive for the friend, whose copies lie as corpses that still shoot
	// (a revival never raises a corpse). With nothing known of where it fell nor of where the host stands, any friend here
	// counts, as does one whose game hasn't said where it is yet.
	bool ServerRun::friendNear(const Player& a_host, const Protocol::ActorDeath& a_death)
	{
		const bool placed = a_death.x != 0.0f || a_death.y != 0.0f || a_death.z != 0.0f;
		if (!placed && !a_host.hasState) {
			return std::ranges::any_of(players, [&](const auto& a_entry) { return a_entry.second.welcomed && !a_entry.second.local; });
		}
		const float x = placed ? a_death.x : a_host.state.x, y = placed ? a_death.y : a_host.state.y, z = placed ? a_death.z : a_host.state.z;
		return std::ranges::any_of(players, [&](const auto& a_entry) {
			const auto& other = a_entry.second;
			if (!other.welcomed || other.local) {
				return false;
			}
			if (!other.hasState || !a_host.hasState) {
				return true;
			}
			if (other.state.cell != a_host.state.cell || other.state.worldspace != a_host.state.worldspace) {
				return false;
			}
			const float dx = other.state.x - x, dy = other.state.y - y, dz = other.state.z - z;
			return other.state.cell != 0 || dx * dx + dy * dy + dz * dz <= REVIVE_REACH * REVIVE_REACH;
		});
	}

	// A spawn died: in its owner's game, or in the game of a player fighting their copy of it (they hurt it or tried to
	// take it over within Options::deathGrace, as for any NPC another game runs). Not kept with the session's dead: it is
	// in no save but its owner's, and its id may name another spawn later. Its owner's game kills it (a friend's kill),
	// the others their copies, and then it is nobody's: an owner of 0 ends it everywhere.
	void ServerRun::handleSpawnDeath(Player& a_player, Protocol::ActorDeath a_death)
	{
		const auto it = spawns.find(a_death.refId);
		if (it == spawns.end() || a_death.foundDead) {
			return;
		}
		const auto now = Clock::now();
		if (it->second.playerId != a_player.id && !wasFighting(a_player, a_death.refId, now)) {
			++droppedDeaths;
			if (now - droppedDeathLogged >= DROPPED_DEATH_LOG_INTERVAL) {
				droppedDeathLogged = now;
				log(std::format("server: death of spawn {:08X} from player {} dropped: player {} runs it and the reporter wasn't fighting it ({} dropped since the last such line)",
					a_death.refId, a_player.id, it->second.playerId, std::exchange(droppedDeaths, 0)));
			}
			return;
		}
		// A quest alias's creature (SpawnKind::kQuestActor): its alias goes on the session's list of those whose creature
		// died, so a game that starts the quest again later kills its own new one (src/game/QuestAliasDeaths.h). One the
		// host's game reported with no friend near is its world's own, as an NPC's death is (hostDeaths): its game isn't
		// told it, so a save of the host's from before the fight has its creature alive again, for everyone once shared.
		const bool hostsOwn = a_player.local && !friendNear(a_player, a_death);
		const bool aliasDied = it->second.kind == Protocol::SpawnKind::kQuestActor && it->second.quest != 0 &&
		                       questAliasDeaths.Died({ it->second.quest, it->second.alias }, hostsOwn);
		const Protocol::QuestAliasKey aliasKey{ it->second.quest, it->second.alias };
		spawns.erase(it);
		actorOwners.erase(a_death.refId);
		npcEquipment.erase(a_death.refId);
		npcSeats.Forget(a_death.refId);
		npcBuilds.Forget(a_death.refId);
		npcNames.Forget(a_death.refId);
		npcHealths.Forget(a_death.refId);
		npcIdentities.erase(a_death.refId);
		a_death.killerId = friendsKill(a_player, a_death, now);
		a_death.playerId = a_player.id;
		broadcast(Protocol::Encode(a_death, Protocol::MessageType::kActorDied), true, a_player.key);
		creditKill(a_death);
		sendOwners({ { a_death.refId, 0 } }, 0);
		endLoansOfGoneSpawns();
		if (aliasDied) {
			touched();
			log(std::format("server: spawn {:08X}, quest {:08X}'s creature from alias {}, died: the alias is on the session's list of the dead ({} on it){}", a_death.refId,
				aliasKey.quest, aliasKey.alias, questAliasDeaths.Size(), hostsOwn ? "; the host's world's own, seen by no friend: not told to the host's game" : ""));
			tellAliasDeaths();
		}
	}

	// Dead for the session, in everybody's world or in a raider's alone: nothing is passed on about it.
	bool ServerRun::isDead(std::uint32_t a_refId) const
	{
		return deadActors.contains(a_refId) || raidBook.Has(a_refId);
	}

	void ServerRun::handleDeath(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		auto death = Protocol::DecodeActorDeath(a_data);
		if (death && Protocol::IsSpawnRef(death->refId)) {
			handleSpawnDeath(a_player, *death);
			return;
		}
		if (!death || !Protocol::IsShareableRef(death->refId)) {
			return;
		}
		// Dead already. A game reporting it again saw it die (or found it dead): an older build's death is then no
		// mistake, and the host's game can no longer undo it (see handleClaims).
		if (deadActors.contains(death->refId)) {
			if (healable.erase(death->refId)) {
				touched();
			}
			// From the game that reported it as it began to fall: where the corpse came to rest. Kept for joiners and passed
			// on, not as a kill (the kill feed had it with the death). Once, and only soon after the death.
			const bool placed = death->x != 0.0f || death->y != 0.0f || death->z != 0.0f;
			const auto rest = restFrom.find(death->refId);
			if (rest != restFrom.end() && rest->second.playerId == a_player.id && placed && !death->foundDead &&
				Clock::now() - rest->second.at < Protocol::CORPSE_REST_WINDOW) {
				restFrom.erase(rest);
				if (deathPositions.contains(death->refId) || deathPositions.size() < Protocol::MAX_WORLD_STATE_ACTORS) {
					deathPositions[death->refId] = { death->x, death->y, death->z };
				}
				death->killed = false;
				death->killerId = 0;
				death->playerId = a_player.id;
				broadcast(Protocol::Encode(*death, Protocol::MessageType::kActorDied), true, a_player.key);
			}
			return;
		}
		// "It died in a raid of mine" is believed only of a settler on a raid that player's game told (RaidBook.h); any other's is an
		// ordinary death.
		const bool ofRaid = death->ofRaid && raidBook.Listed(a_player.id, death->refId);
		if (death->ofRaid && !ofRaid) {
			refusedOnce(a_player, "word on a raid's dead", std::format("{:08X} is on no raid of theirs", death->refId));
		}
		death->ofRaid = false;
		death->raiders.clear();
		// Dead in a raid already: another raider's world may have it dead too now. Nobody else's does, whoever reports it.
		if (raidBook.Has(death->refId)) {
			if (const auto news = ofRaid ? raidBook.Die(death->refId, a_player.id) : std::nullopt) {
				touched();
				broadcast(Protocol::Encode(Protocol::ActorDeath{ .refId = death->refId, .playerId = a_player.id, .raiders = news->raiders }, Protocol::MessageType::kActorDied), true, a_player.key);
			}
			return;
		}
		if (deadActors.size() + raidBook.DeadCount() >= maxWorldEntries) {
			return;
		}
		// An NPC another player's game runs dies in that game; a report from anyone else is a mistake
		// or mischief (it would kill the NPC for everyone and be saved). Only the host's game is believed
		// about one, and only that it was already dead in the host's save (a found-dead report: WorldSync's
		// CheckFoundDead): the host's world is the session's, so it is dead for everyone, even though a
		// joiner's game took it over because it was alive there (a joiner's game ran bloatflies the host's
		// save had dead, and they fought the host's stand-in). The host's game sends those only for NPCs its
		// story shares (with everyone on their own story, not a story character: FoundDead::Shared). A death
		// it saw happen is no such report, even one without a corpse position (an NPC with no 3D there, killed
		// by a quest's script): of that, the runner's game is the judge. And a found-dead report counts only
		// while the host's game hasn't had the NPC alive this session; if it has, the NPC died in the host's
		// game during the session, after the runner had it alive, which is again the runner's to judge (the
		// host's copy of an NPC another game runs can fall over by mistake; this report is then the same
		// mistake found again after a reconnect or a load).
		// A kill by a player who was fighting it is believed too: they hurt it or tried to take it over within
		// Options::deathGrace. The takeover is refused for 5 s after the NPC changed hands, so two players
		// fighting one raider used to lose the second one's kill (it lived on in the runner's game). Their
		// game sends the takeover claim the frame it hits and the death a frame later (Session::Frame), on the
		// one reliable channel, so even a one-shot kill finds the claim here first. So is a kill by the player
		// whose game ran it until moments ago (noteRan): the death event comes seconds after the killing blow,
		// and the NPC can change hands in between, while the friend's game, where it still lived, took it over.
		if (const auto owner = actorOwners.find(death->refId); owner != actorOwners.end() && owner->second.playerId != a_player.id) {
			const auto now = Clock::now();
			const bool foundDead = a_player.local && death->foundDead && !hostHadAlive.contains(death->refId);
			const bool fought = !death->foundDead && wasFighting(a_player, death->refId, now);
			if (!foundDead && !fought) {
				noteHostHadAlive(a_player, death->refId);  // the host's game had it alive, or saw it die
				++droppedDeaths;
				if (now - droppedDeathLogged >= DROPPED_DEATH_LOG_INTERVAL) {
					droppedDeathLogged = now;
					log(std::format("server: death of {:08X} from player {} dropped: player {} runs it and the reporter wasn't fighting it ({} dropped since the last such line)",
						death->refId, a_player.id, owner->second.playerId, std::exchange(droppedDeaths, 0)));
				}
				return;
			}
		}
		// Another player's game kills only what it has loaded around its player. Its death is believed only with the reporter
		// within DEATH_REACH of where another game that ran the NPC last had it (a fighter stands near what they fight, and
		// where it stood is that game's word, not the reporter's), and, where it says where the corpse lies, only with that
		// within DEATH_REACH of where they are or lately were. Else a modified game could kill every vendor and quest giver in the session from anywhere
		// (it takes one over, or says it fights it, then reports it dead). One said with no place, of an NPC no other game
		// ran (a script killed one with no 3D there), has nothing to judge it by and is believed as before; every game still
		// judges a story character's death by where the reporter is (RemoteEdits::KillsOurCopy). The host's own game is the
		// session's world and is not judged so.
		if (!a_player.local) {
			const bool  placed = death->x != 0.0f || death->y != 0.0f || death->z != 0.0f;
			const auto  spot = npcSpots.find(death->refId);
			const char* refused = nullptr;
			if (spot != npcSpots.end() && spot->second.from != a_player.id && (spot->second.cell != 0 || spot->second.worldspace != 0) &&
				!nearLately(a_player, spot->second.cell, spot->second.worldspace, spot->second.x, spot->second.y, spot->second.z, DEATH_REACH)) {
				refused = "death far from where it was";
			} else if (placed && !nearPointLately(a_player, death->x, death->y, death->z, DEATH_REACH)) {
				refused = "death far from them";
			}
			if (refused) {
				refusedOnce(a_player, refused, std::format("{:08X} at {:.0f},{:.0f},{:.0f}", death->refId, death->x, death->y, death->z));
				return;
			}
		}
		if (!withinShare(a_player, kDeaths)) {
			return;
		}
		// Within the reporter's budget (what was refused or known already above costs nothing). One over it
		// is dropped for good: the reporter's game counts it as sent.
		if (!a_player.local) {
			auto& budget = budgetOf(a_player);
			const auto now = Clock::now();
			if (!spend(a_player, &RateBudget::deaths, now)) {
				++budget.deathsDropped;
				if (now - budget.deathsLogged >= BUDGET_LOG_INTERVAL) {
					budget.deathsLogged = now;
					log(std::format("server: player {} reports deaths faster than any fight; dropping them until their budget refills ({} dropped since the last such line)", a_player.id, std::exchange(budget.deathsDropped, 0)));
				}
				return;
			}
		}
		// A settler killed in raids is dead in the raiders' worlds alone: on a list of its own, and never where a copy is killed by it.
		if (const auto raided = raidBook.Die(death->refId, ofRaid ? a_player.id : 0)) {
			death->raiders = raided->raiders;
			log(std::format("server: {:08X} died in a raid of player {}'s, told by player {}: it lives on in everybody else's world", death->refId, raided->raiders.front(), a_player.id));
		} else {
			deadActors.insert(death->refId);
		}
		const bool everybodys = death->raiders.empty();
		if (everybodys && a_player.local && !friendNear(a_player, *death)) {
			hostDeaths.insert(death->refId);  // the host's world's own, seen by no friend: never sent back to it (sendWorldState)
		}
		++budgetOf(a_player).added[kDeaths];
		noteFill(kDeaths, deadActors.size() + raidBook.DeadCount());
		touched();
		// A death older than aliveAgainGrace is the same as one with no entry (see handleClaims): those make room.
		const auto diedNow = Clock::now();
		if (diedAt.size() >= Protocol::MAX_WORLD_STATE_ACTORS) {
			std::erase_if(diedAt, [&](const auto& a_entry) { return diedNow - a_entry.second >= options.aliveAgainGrace; });
		}
		if (diedAt.size() < Protocol::MAX_WORLD_STATE_ACTORS) {
			diedAt[death->refId] = diedNow;
		}
		if (everybodys && (death->x != 0.0f || death->y != 0.0f || death->z != 0.0f) && deathPositions.size() < Protocol::MAX_WORLD_STATE_ACTORS) {
			deathPositions[death->refId] = { death->x, death->y, death->z };
		}
		if (everybodys && !death->foundDead) {
			if (restFrom.size() >= Protocol::MAX_WORLD_STATE_ACTORS) {
				std::erase_if(restFrom, [&](const auto& a_entry) { return diedNow - a_entry.second.at >= Protocol::CORPSE_REST_WINDOW; });
			}
			if (restFrom.size() < Protocol::MAX_WORLD_STATE_ACTORS) {
				restFrom[death->refId] = { a_player.id, diedNow };
			}
		}
		if (actorOwners.erase(death->refId)) {
			sendOwners({ { death->refId, 0 } }, 0);
		}
		npcEquipment.erase(death->refId);
		npcSeats.Forget(death->refId);
		npcSpots.erase(death->refId);
		npcBuilds.Forget(death->refId);
		npcNames.Forget(death->refId);
		npcHealths.Forget(death->refId);
		npcIdentities.erase(death->refId);
		death->killerId = friendsKill(a_player, *death, diedNow);
		death->playerId = a_player.id;
		broadcast(Protocol::Encode(*death, Protocol::MessageType::kActorDied), true, a_player.key);
		creditKill(*death);
		// Its next life (a cell reset) is another roll, the same in every game: each is told the count, the reporter too.
		// (Not a raid's dead: in every other world it lives its first one on.)
		if (const auto life = rollLives.find(death->refId); everybodys && (life != rollLives.end() || rollLives.size() < Protocol::MAX_SESSION_ROLLS)) {
			auto& lives = rollLives[death->refId];
			if (lives < 0xFFFF) {
				++lives;
			}
			broadcast(Protocol::Encode(std::vector<Protocol::RollLife>{ { death->refId, lives } }), true, 0);
		}
	}

	// A health report (kReportHealth: its health now, passed on as kActorHealth), or what the sender took off an NPC
	// another game runs (kReportDamage, as kActorDamaged: the game that runs it takes it off). Both tell the server the
	// sender fights it.
	//
	// Damage goes to the game that runs the NPC alone, as the server has it, whatever the sender's own table said: the
	// sender's table can be a round trip behind (a takeover, a hand-off, a release), and up to 0.10.0 the damage went to
	// every other game, where each one judged by its own table; with two tables behind, every game dropped it and the
	// hitter's copy got the health back with the runner's next report, as a heal. And a numbered one (ActorHealth::seq)
	// is answered whatever becomes of it (docs/HEALTH-SYNC.md): the hitter's copy keeps the drop until the answer
	// comes, and gives it back on a refusal, so a hit the session can't deal is a bounce the player sees at once, and
	// the log says why, instead of a heal a second later that nothing explains.
	void ServerRun::handleHealth(Player& a_player, std::span<const std::uint8_t> a_data, Protocol::MessageType a_out)
	{
		const bool                           damage = a_out == Protocol::MessageType::kActorDamaged;
		std::optional<Protocol::ActorHealth> health;
		const auto                           refuse = [&](Protocol::DamageAnswer::Why a_why) {
			if (!damage || !health || health->seq == 0) {
				return;
			}
			++damageRefused;
			const auto now = Clock::now();
			if (now - damageRefusedLogged >= DROPPED_DEATH_LOG_INTERVAL) {
				damageRefusedLogged = now;
				log(std::format("server: damage on {:08X} from player {} refused: {} ({} refused since the last such line)", health->refId, a_player.id, Protocol::Name(a_why),
					std::exchange(damageRefused, 0)));
			}
			send(a_player.key, Protocol::Encode(Protocol::DamageAnswer{ health->refId, health->seq, 0, a_why, std::clamp(health->health, 0.0f, 1.0f) }, Protocol::MessageType::kDamageAnswer), true);
		};
		if (!allowEvent(a_player)) {
			// Damage is still answered, so the hit is not lost without a word: a small packet, to the sender alone, for the
			// first few over the budget each second; past those a flood would only be reflected (the sender's copies give
			// the rest up as lost on their own). Nothing else over the budget is even read.
			if (damage && a_player.welcomed && a_player.rate.events <= MAX_EVENTS_PER_SECOND + OVER_BUDGET_ANSWERS) {
				health = Protocol::DecodeActorHealth(a_data);
				refuse(Protocol::DamageAnswer::Why::kOverBudget);
			}
			return;
		}
		health = Protocol::DecodeActorHealth(a_data);
		// A spawn's health goes to its owner too, whoever hit their copy of it. One the session no longer has (its owner's
		// game let it go: handleRelease) is nobody's to take damage for.
		const bool spawn = health && spawns.contains(health->refId);
		if (!health || (!spawn && !Protocol::IsShareableRef(health->refId))) {
			refuse(Protocol::DamageAnswer::Why::kNobodyRuns);
			return;
		}
		// Dead for the session: nothing to pass on, and the sender's game, which has it alive, is told so (remindDead).
		// A spawn's death ends it (handleSpawnDeath), so this is a plugin's NPC.
		if (isDead(health->refId)) {
			++deadHealthDropped;
			const auto now = Clock::now();
			if (now - deadHealthLogged >= DROPPED_DEATH_LOG_INTERVAL) {
				deadHealthLogged = now;
				log(std::format("server: {} of {:08X} from player {} dropped: the session has it dead ({} since the last such line)",
					damage ? "damage" : "health", health->refId, a_player.id, std::exchange(deadHealthDropped, 0)));
			}
			remindDead(a_player, health->refId, now);
			refuse(Protocol::DamageAnswer::Why::kDeadInSession);
			return;
		}
		if (damage && !(health->health > 0.0f && health->health <= 1.0f)) {
			refuse(Protocol::DamageAnswer::Why::kNoHealthThere);  // no damage, or more than all of it: no share of a health to send on
			return;
		}
		if (!spawn) {
			noteHostHadAlive(a_player, health->refId);  // hit and still alive
		}
		noteFighting(a_player, health->refId, Clock::now());
		const auto owner = actorOwners.find(health->refId);
		if (damage) {
			if (owner == actorOwners.end()) {
				refuse(Protocol::DamageAnswer::Why::kNobodyRuns);  // the hit's claim (ahead of it) was not granted: its game is told, and offers the NPC as any other
				return;
			}
			if (owner->second.playerId == a_player.id) {
				refuse(Protocol::DamageAnswer::Why::kYouRunIt);  // its claim took the NPC over: the drop on what was its copy is the truth now
				return;
			}
			const auto key = keyOfPlayer(owner->second.playerId);
			if (key == 0) {
				refuse(Protocol::DamageAnswer::Why::kNobodyRuns);  // the runner's connection is gone; its NPCs are released in a moment
				return;
			}
			auto out = *health;
			out.playerId = a_player.id;
			noteRouted(a_player.id, health->seq, health->refId, owner->second.playerId, Clock::now(), health->byKind, health->by);
			send(key, Protocol::Encode(out, Protocol::MessageType::kActorDamaged), true);
			return;
		}
		// Where an NPC's health stands is said by the game that runs it, or by anyone while nobody does. A report from
		// any other game is from before it learnt who runs the NPC now: a takeover by a friend's hit, granted while the
		// game that had run it sent its last report. Passed on, it set the new runner's NPC back to that older health,
		// undoing the very hit that took it over (and the runner then shared that as where it stood): the hit healed.
		// Except the word of the game a takeover took it from, for a moment after (TakeoverWord): what it dealt since its
		// last report reached nobody else, so it goes to the new runner alone, whose game only takes off what it says the
		// NPC lost beyond its own reading (src/game/HandOverWord.h). Not kept for joiners, nor passed on to anyone else.
		if (!spawn && owner != actorOwners.end() && owner->second.playerId != a_player.id) {
			const auto now = Clock::now();
			if (const auto key = takeoverWords.Forward(health->refId, a_player.id, owner->second.playerId, now) ? keyOfPlayer(owner->second.playerId) : 0; key != 0) {
				++takeoverWordsSent;
				if (now - takeoverWordLogged >= DROPPED_DEATH_LOG_INTERVAL) {
					takeoverWordLogged = now;
					log(std::format("server: health of {:08X} from player {}, who ran it until it was taken over, sent to player {} alone ({:.3f}; {} since the last such line)",
						health->refId, a_player.id, owner->second.playerId, health->health, std::exchange(takeoverWordsSent, 0)));
				}
				send(key, Protocol::Encode(*health, a_out), true);
				return;
			}
			++staleHealthDropped;
			if (now - staleHealthLogged >= DROPPED_DEATH_LOG_INTERVAL) {
				staleHealthLogged = now;
				log(std::format("server: health of {:08X} from player {} not passed on: player {} runs it ({} since the last such line)", health->refId, a_player.id,
					owner->second.playerId, std::exchange(staleHealthDropped, 0)));
			}
			return;
		}
		// The runner's word is kept for whoever joins or loads later (NpcHealths). Not one nobody runs (whoever runs it next
		// reports its own), nor a spawn's from any game but its runner's. A joiner hears of a spawn (kSpawned) just after the
		// world state and places its copy some frames later: the health waits for it there (src/game/SpawnHealths.h).
		if (owner != actorOwners.end() && (!spawn || owner->second.playerId == a_player.id)) {
			npcHealths.Heard(health->refId, health->health, health->maximum);
		}
		broadcast(Protocol::Encode(*health, a_out), true, a_player.key);
	}

	// The game a damage report went to answers it (kReportDamageAnswer, playerId whose hit it was): applied, or refused and
	// why. Passed to the hitter as the answer of that game (kDamageAnswer, playerId who answered). One refused as "not the
	// runner" by a game whose table was behind the server's goes on to the runner the server has on record now, at most twice: a
	// release or a takeover crossed the damage on the wire. When the server has nobody on record the hitter is told so
	// ("nobody runs it"), when it has the hitter "you run it", and when it still has the refuser itself (its release is
	// on its way) the refusal goes through as it is. A runner that changed since can't refuse the same hit twice (it is
	// the one on record).
	void ServerRun::handleDamageAnswer(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		// Not against the event budget: an answer is a reply to a damage the server itself sent on (bounded by the
		// hitter's budget), and one dropped here would leave the hitter's copy below the NPC for 30 s, then refund it.
		if (!a_player.welcomed) {
			return;
		}
		const auto answer = Protocol::DecodeDamageAnswer(a_data);
		if (!answer || answer->playerId == a_player.id || answer->playerId == 0) {
			return;
		}
		// Only the game the damage was sent to answers it (routedDamage: the runner on record then, whoever runs the NPC
		// now). Anyone else refusing a friend's hit would refund their copy a hit the runner took off, or have it sent
		// on and taken off twice.
		const auto routed = routedDamage.find(routeKey(answer->playerId, answer->seq));
		if (routed == routedDamage.end() || routed->second.to != a_player.id || routed->second.refId != answer->refId) {
			return;
		}
		const auto owner = actorOwners.find(answer->refId);
		const auto now = Clock::now();
		auto       out = *answer;
		out.playerId = a_player.id;
		// Any refusal from a game that no longer runs the NPC is judged by who does now, as "not the runner" is: the
		// hit is theirs to take (sent on), or the hitter's own (its claim took the NPC over meanwhile: the drop on its
		// copy is the truth, and a refund would heal an NPC it shares), or nobody's. A refusal from the runner on record
		// stands as it is.
		const bool runs = owner != actorOwners.end() && owner->second.playerId == a_player.id;
		if (answer->why != Protocol::DamageAnswer::Why::kApplied && (answer->why == Protocol::DamageAnswer::Why::kNotTheRunner || !runs)) {
			if (isDead(answer->refId)) {
				// Dead for the session since it was sent on: nobody takes it, and the hitter's game is told the death again
				// as for any report about the dead (remindDead).
				out.why = Protocol::DamageAnswer::Why::kDeadInSession;
				if (const auto hitter = playerById(answer->playerId)) {
					remindDead(*hitter, answer->refId, now);
				}
			} else if (owner != actorOwners.end() && owner->second.playerId != a_player.id && owner->second.playerId != answer->playerId) {
				// Sent on to the runner on record, at most MAX_HOPS times (an NPC trading hands fast), and only with the damage
				// echoed (0: the decoder refuses more than all of it).
				const auto key = answer->health > 0.0f && routed->second.hops < MAX_HOPS ? keyOfPlayer(owner->second.playerId) : 0;
				if (key != 0) {
					++routed->second.hops;
					++damageRerouted;
					if (now - damageReroutedLogged >= DROPPED_DEATH_LOG_INTERVAL) {
						damageReroutedLogged = now;
						log(std::format("server: damage on {:08X} from player {} sent on to player {}, who runs it now; player {} no longer does ({} sent on since the last such line)",
							answer->refId, answer->playerId, owner->second.playerId, a_player.id, std::exchange(damageRerouted, 0)));
					}
					routed->second.to = owner->second.playerId;
					routed->second.at = now;
					send(key,
						Protocol::Encode(Protocol::ActorHealth{ .refId = answer->refId, .health = answer->health, .seq = answer->seq, .playerId = answer->playerId, .byKind = routed->second.byKind, .by = routed->second.by },
							Protocol::MessageType::kActorDamaged),
						true);
					return;
				}
				out.why = Protocol::DamageAnswer::Why::kNobodyRuns;  // the runner on record is gone; its NPCs are released in a moment
			} else if (owner == actorOwners.end()) {
				out.why = Protocol::DamageAnswer::Why::kNobodyRuns;
			} else if (owner->second.playerId == answer->playerId) {
				out.why = Protocol::DamageAnswer::Why::kYouRunIt;
			}
			// (the runner on record itself saying "not mine": passed through as it is)
		}
		routedDamage.erase(routed);
		answerDamage(answer->playerId, out);
	}
}
