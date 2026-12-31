#include "server/ServerRun.h"

// The players themselves: where they are, how they look, what they say and do to each other.

namespace ServerParts
{
	void ServerRun::sayTogether(const std::vector<TogetherBook::Word>& a_words, ConnectionKey a_except)
	{
		for (const auto& word : a_words) {
			if (word.message.word == Protocol::TogetherWord::kBegun || word.message.word == Protocol::TogetherWord::kOver) {
				log(std::format("server: together {} (kind {}) {} for player {}, with player {}", word.message.number, static_cast<int>(word.message.kind),
					word.message.word == Protocol::TogetherWord::kBegun ? "begins" : "is over", word.to, word.message.playerId));
			}
			for (const auto& [key, player] : players) {
				if (player.id == word.to && player.welcomed && !player.kicked && key != a_except) {
					send(key, Protocol::Encode(word.message, Protocol::MessageType::kTogether), true);
				}
			}
		}
	}

	// A player is gone, or their game holds another world now.
	void ServerRun::endTogether(const Player& a_player, ConnectionKey a_except)
	{
		groupDown.Up(a_player.id);
		std::vector<TogetherBook::Word> words;
		together.Away(a_player.id, words);
		sayTogether(words, a_except);
	}

	void ServerRun::handleState(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!a_player.welcomed) {
			return;
		}
		a_player.rate.Roll(Clock::now());
		if (++a_player.rate.states > MAX_STATES_PER_SECOND) {
			return;
		}
		const auto state = Protocol::DecodePlayerState(a_data);
		if (!state) {
			return;
		}
		if (a_player.hasState && state->sequence <= a_player.state.sequence) {
			return;  // out of order
		}
		if (a_player.hasState) {
			const float dx = state->x - a_player.state.x, dy = state->y - a_player.state.y, dz = state->z - a_player.state.z;
			if (state->cell != a_player.state.cell || state->worldspace != a_player.state.worldspace || !(dx * dx + dy * dy + dz * dz <= LEFT_JUMP * LEFT_JUMP)) {
				a_player.leftState = a_player.state;
				a_player.leftAt = Clock::now();
			}
		}
		a_player.state = *state;
		// (Theirs of nobody here, or of themselves, is left out; where they are holds all the same.)
		if (const auto& ride = a_player.state.ride; ride && (ride->driver == a_player.id || std::ranges::none_of(players, [&](const auto& a_entry) { return a_entry.second.welcomed && a_entry.second.id == ride->driver; }))) {
			a_player.state.ride.reset();
		}
		a_player.hasState = true;
		if (a_player.loadAfter && state->sequence > *a_player.loadAfter) {
			a_player.loadAfter.reset();
		}
		a_player.stateDirty = true;
	}

	void ServerRun::handleFace(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		auto face = Protocol::DecodeFace(a_data);
		if (!face) {
			return;
		}
		face->playerId = a_player.id;
		a_player.face = *face;  // the latest is what a newcomer gets
		// Every change makes a new base form in each game and respawns the stand-in, so the others hear
		// about a change at most every few seconds; the latest one follows when the time is up (the tick).
		const auto now = Clock::now();
		auto&      budget = budgetOf(a_player);
		// lastFace{} is "never": the steady clock's zero is the machine's boot on Linux, so a server (or a test with a long
		// interval) on a machine up for less than the interval held the first face as if one had just gone.
		if (budget.lastFace != Clock::time_point{} && now - budget.lastFace < options.faceInterval) {
			a_player.faceDirty = true;
			return;
		}
		budget.lastFace = now;
		a_player.faceDirty = false;
		broadcast(Protocol::Encode(*face, Protocol::MessageType::kPlayerFace), true, a_player.key);
	}

	void ServerRun::handlePlayerHit(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		const auto hit = Protocol::DecodePlayerHit(a_data);
		if (!hit || hit->playerId == a_player.id || (hit->byPlayer && !options.friendlyFire)) {
			return;
		}
		// A dead NPC hurts nobody. One the session knows is dead can still be alive for a moment in the
		// reporter's game (dead in the host's save, alive in a joiner's until the news reaches it), or for good (its
		// cell reset there): the reporter's game is told again (remindDead). An attacker of 0 is one the reporter's
		// game can't name on the wire (a plugin the session's table lacks): passed on, the victim judges it by the
		// reporter's distance.
		if (!hit->byPlayer && deadActors.contains(hit->attacker)) {
			++deadHitsDropped;
			const auto now = Clock::now();
			if (now - deadHitLogged >= DROPPED_DEATH_LOG_INTERVAL) {
				deadHitLogged = now;
				log(std::format("server: a hit by {:08X} from player {} dropped: the session has it dead ({} since the last such line)", hit->attacker, a_player.id,
					std::exchange(deadHitsDropped, 0)));
			}
			remindDead(a_player, hit->attacker, now);
			return;
		}
		// A spawn hits a stand-in only in its owner's game: the reporter's own (the victim's game has a copy of it).
		if (!hit->byPlayer && Protocol::IsSpawnRef(hit->attacker)) {
			const auto spawn = spawns.find(hit->attacker);
			if (spawn == spawns.end() || spawn->second.playerId != a_player.id) {
				return;
			}
		}
		// A plugin's NPC hurts a friend through their stand-in only from the game that runs it: every other game's copy is a
		// puppet that hurts nobody, or acts on its own (nobody runs it, a takeover's news crossing, its runner's states
		// silent there), and then the victim's own copy hurts them in their game (PlayerHits; specs/tla/NpcAttack.tla).
		// Passed on, they took the same NPC's blows twice. Attacker 0 (a plugin the reporter's game can't name) is let by.
		else if (!hit->byPlayer && hit->attacker != 0) {
			const auto owner = actorOwners.find(hit->attacker);
			if (!PlayerHits::FromRunner(false, owner != actorOwners.end() ? owner->second.playerId : 0, a_player.id)) {
				++notRunnersHitsDropped;
				if (const auto now = Clock::now(); now - notRunnersHitLogged >= DROPPED_DEATH_LOG_INTERVAL) {
					notRunnersHitLogged = now;
					log(std::format("server: a hit by {:08X} on a stand-in from player {} not passed on: {} ({} since the last such line)", hit->attacker, a_player.id,
						owner != actorOwners.end() ? std::format("player {} runs it", owner->second.playerId) : std::string{ "nobody runs it" }, std::exchange(notRunnersHitsDropped, 0)));
				}
				return;
			}
		}
		// A hit lands on the victim's stand-in in the reporter's game, which has it loaded around its player: believed only
		// from within HIT_REACH of the victim (either may have gone through a door as it landed). Else a modified game could
		// name any NPC and hurt any player wherever they are.
		const auto victim = playerById(hit->playerId);
		if (!victim || !victim->welcomed) {
			return;
		}
		if (!nearPlayerLately(a_player, *victim, HIT_REACH)) {
			refusedOnce(a_player, "hit far from its victim", std::format("on player {} by {:08X}", victim->id, hit->attacker));
			return;
		}
		// No single hit beyond what the strongest weapon does, and no more per second from one
		// reporter than a fight can produce; the rest is dropped.
		const float damage = (std::min)(hit->damage, MAX_HIT_DAMAGE);
		if (a_player.rate.hitDamage + damage > MAX_HIT_DAMAGE_PER_SECOND) {
			++hitBudgetDropped;
			if (const auto now = Clock::now(); now - hitBudgetLogged >= DROPPED_DEATH_LOG_INTERVAL) {
				hitBudgetLogged = now;
				log(std::format("server: a hit from player {} dropped: more damage a second than a fight deals ({} since the last such line)", a_player.id,
					std::exchange(hitBudgetDropped, 0)));
			}
			return;
		}
		a_player.rate.hitDamage += damage;
		// What the hit was goes with it (the victim's game makes it a real hit from its own copy of the NPC), its raw
		// damage held to the same bound.
		auto damaged = *hit;
		damaged.playerId = a_player.id;
		damaged.damage = damage;
		damaged.rawDamage = (std::min)(hit->rawDamage, MAX_HIT_DAMAGE);
		for (const auto& [key, other] : players) {
			if (other.welcomed && other.id == hit->playerId) {
				send(key, Protocol::Encode(damaged, Protocol::MessageType::kPlayerDamaged), true);
			}
		}
	}

	// Shots by the player, or by an NPC they run (anyone else's view of that NPC doesn't count).
	void ServerRun::handleShot(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!a_player.welcomed) {
			return;
		}
		a_player.rate.Roll(Clock::now());
		if (++a_player.rate.shots > MAX_SHOTS_PER_SECOND) {
			return;
		}
		const auto shot = Protocol::DecodeShot(a_data);
		if (!shot) {
			return;
		}
		if (shot->refId != 0) {
			const auto it = actorOwners.find(shot->refId);
			if (it == actorOwners.end() || it->second.playerId != a_player.id) {
				return;
			}
		}
		broadcast(Protocol::Encode(Protocol::Shot{ a_player.id, shot->refId, shot->action, shot->sound, shot->heading, shot->pitch, shot->projectile }, Protocol::MessageType::kShotFired), false, a_player.key);
	}

	// A kill move by the player, or by an NPC they run, on an NPC that isn't dead: relayed to everyone else, who play it on
	// their copies and hold the victim's death until it ends. The victim stands beside the attacker: where another game
	// that ran it last had it is within KILL_MOVE_REACH of the reporter (or lately was), as a death is judged, so a
	// modified game can't play kill moves on, or hold the deaths of, NPCs across the map.
	void ServerRun::handleKillMove(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		const auto move = Protocol::DecodeKillMove(a_data);
		if (!move || deadActors.contains(move->victim)) {
			return;
		}
		if (move->attacker != 0) {
			const auto it = actorOwners.find(move->attacker);
			if (it == actorOwners.end() || it->second.playerId != a_player.id) {
				refusedOnce(a_player, "kill move by an NPC they don't run", std::format("{:08X}", move->attacker));
				return;
			}
		}
		const auto spot = npcSpots.find(move->victim);
		if (!a_player.local && spot != npcSpots.end() && spot->second.from != a_player.id && (spot->second.cell != 0 || spot->second.worldspace != 0) &&
			!nearLately(a_player, spot->second.cell, spot->second.worldspace, spot->second.x, spot->second.y, spot->second.z, KILL_MOVE_REACH)) {
			refusedOnce(a_player, "kill move far from its victim", std::format("{:08X}", move->victim));
			return;
		}
		// The player's own kill move is their fight with the victim: the engine's pair kills it in the game that runs it with
		// no damage of theirs, and that game's death report names them (ActorDeath::killerId, friendsKill), which is believed
		// only of a player fighting it. Their kill XP is then covered (creditKill).
		if (move->attacker == 0) {
			noteFighting(a_player, move->victim, Clock::now());
		}
		// With no other game's word on where the victim is (nobody else ran it), there is nothing to judge it by, as for a
		// death said with no place: it is passed on. Each receiver still plays it only on its own copies, loaded, alive and
		// side by side (KillMoves::MAX_APART), and holds a death for it 8 s at most.
		broadcast(Protocol::Encode(Protocol::KillMove{ a_player.id, move->attacker, move->victim, move->idle }, Protocol::MessageType::kKillMove), true, a_player.key);
	}

	// A grab or throw of a player by an NPC the reporter's game runs: relayed to everyone else. The victim's own game plays it
	// on their player, so it is believed only as a hit is: from the NPC's runner, near the victim. The
	// victim can be the reporter's own player: the others see it on their two copies. Its end is always passed on (the NPC may be dead or someone else's by then): it can only let go of
	// a grab the same player reported.
	void ServerRun::handlePlayerGrab(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		auto grab = Protocol::DecodePlayerGrab(a_data);
		if (!grab) {
			return;
		}
		// The victim's own game won't play a kill move: the runner alone is told, and lets go of it in every game.
		if (grab->over == Protocol::PlayerGrab::REFUSED) {
			const auto runner = playerById(grab->playerId);
			if (grab->victim != a_player.id) {
				refusedOnce(a_player, "word on another player's kill move", std::format("player {}'s", grab->victim));
			} else if (runner && runner->welcomed && runner != &a_player) {
				grab->playerId = a_player.id;
				send(runner->key, Protocol::Encode(*grab, Protocol::MessageType::kPlayerGrab), true);
			}
			return;
		}
		if (grab->blow && !options.rules.creatureKillMoves) {
			refusedOnce(a_player, "kill move on a player", "the host has them off");
			return;
		}
		if (grab->over == 0) {
			const auto victim = playerById(grab->victim);
			if (!victim || !victim->welcomed) {
				return;
			}
			const auto owner = actorOwners.find(grab->attacker);  // a dead NPC has none
			if (owner == actorOwners.end() || owner->second.playerId != a_player.id) {
				refusedOnce(a_player, "grab by an NPC they don't run", std::format("{:08X}", grab->attacker));
				return;
			}
			if (!nearPlayerLately(a_player, *victim, HIT_REACH)) {
				refusedOnce(a_player, "grab far from its victim", std::format("of player {} by {:08X}", victim->id, grab->attacker));
				return;
			}
		}
		grab->playerId = a_player.id;
		broadcast(Protocol::Encode(*grab, Protocol::MessageType::kPlayerGrab), true, a_player.key);
	}

	void ServerRun::handleVitals(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		auto vitals = Protocol::DecodePlayerVitals(a_data);
		if (!vitals || !options.rules.creatureKillMoves) {
			return;
		}
		vitals->playerId = a_player.id;
		broadcast(Protocol::Encode(*vitals, Protocol::MessageType::kPlayerVitals), true, a_player.key);
	}

	void ServerRun::handleStatus(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		auto status = Protocol::DecodePlayerStatus(a_data);
		if (!status) {
			return;
		}
		status->playerId = a_player.id;
		// The session's NPC level and legendary chance follow the players' levels and difficulties: looked at again only
		// when this status brings a new one (a status comes several times a second from each player).
		const bool levelled = !a_player.status || a_player.status->level != status->level || a_player.status->legendaryMult != status->legendaryMult;
		const bool wasDown = a_player.status && a_player.status->downed;
		a_player.status = *status;
		a_player.statusAt = Clock::now();
		a_player.healthTold = !a_player.Loads(a_player.statusAt);
		if (status->downed && !wasDown) {
			a_player.downedAt = a_player.statusAt;
			a_player.downedFor = std::chrono::seconds{ options.rules.Clamped().bleedOutSeconds };  // a down ends under the rules it began with
		} else if (!status->downed && wasDown) {
			groupDown.Up(a_player.id);
		}
		broadcast(Protocol::Encode(*status, Protocol::MessageType::kPlayerStatus), true, a_player.key);
		if (levelled) {
			updateSessionLevel(0);
		}
	}

	// A player's game starts a load (Protocol::Loading): passed on to the others as theirs, reliably, and kept nowhere. The
	// kind and the state's number are the sender's own business (a wrong one holds only that sender's NPCs still, for
	// LoadingNotice::LIMIT at most): not checked against the states this server has had, since the last state before the
	// load can still be on its way here when the notice comes (states are unreliable, the notice is not).
	void ServerRun::handleLoading(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		auto loading = Protocol::DecodeLoading(a_data);
		if (!loading) {
			return;
		}
		endTogether(a_player, 0);
		if (!a_player.hasState || a_player.state.sequence <= loading->lastSequence) {  // else they are back from it already
			a_player.loadAfter = loading->lastSequence;
			a_player.loadAt = Clock::now();
			a_player.healthTold = false;
		}
		loading->playerId = a_player.id;
		broadcast(Protocol::Encode(*loading, Protocol::MessageType::kPlayerLoading), true, a_player.key);
	}

	// What a player rides (Protocol::Ride): passed on as theirs, reliably, and kept for who joins while they ride.
	void ServerRun::handleRide(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		auto ride = Protocol::DecodeRide(a_data);
		if (!ride) {
			return;
		}
		ride->playerId = a_player.id;
		if (ride->seat == Protocol::RideSeat::kNone) {
			a_player.ride.reset();
		} else {
			a_player.ride = *ride;
		}
		broadcast(Protocol::Encode(*ride, Protocol::MessageType::kPlayerRide), true, a_player.key);
	}

	void ServerRun::handlePing(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		a_player.pingRefused = true;  // until it goes on
		if (!allowEvent(a_player)) {
			return;
		}
		auto ping = Protocol::DecodePing(a_data);
		if (!ping || !a_player.pings.Take(Clock::now())) {
			return;
		}
		a_player.pinged = true;
		a_player.pingAnswered.clear();
		a_player.pingRefused = false;
		ping->playerId = a_player.id;
		broadcast(Protocol::Encode(*ping, Protocol::MessageType::kPinged), true, a_player.key);
	}

	// How the sender sneaks goes to everyone else, named by the server. What an NPC has noticed goes to the one who sneaks
	// alone, and only from the game that runs that NPC, by the server's own book: a word decides their sneak attack.
	void ServerRun::flushSneaks(Player& a_player, Clock::time_point a_now)
	{
		if (a_player.sneakOwed && a_player.sneaks && a_player.sneakSays.Take(a_now)) {
			a_player.sneakOwed = false;
			broadcast(Protocol::Encode(Protocol::Sneak{ Protocol::Sneak::kSelf, a_player.id, *a_player.sneaks, {} }), true, a_player.key);
		}
	}

	void ServerRun::handleSneak(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		auto msg = Protocol::DecodeSneak(a_data);
		if (!msg) {
			return;
		}
		const auto now = Clock::now();
		if (msg->kind == Protocol::Sneak::kSelf) {
			a_player.sneaks = msg->self;
			a_player.sneakOwed = true;
			flushSneaks(a_player, now);
			return;
		}
		const auto to = msg->playerId != a_player.id ? keyOfPlayer(msg->playerId) : 0;
		if (to == 0) {
			return;
		}
		std::erase_if(msg->npcs, [&](const Protocol::SneakSight& a_npc) {
			const auto owner = actorOwners.find(a_npc.refId);
			return owner == actorOwners.end() || owner->second.playerId != a_player.id || deadActors.contains(a_npc.refId) || !a_player.sneakSights.Take(now);
		});
		if (!msg->npcs.empty()) {
			msg->playerId = a_player.id;
			send(to, Protocol::Encode(*msg), true);
		}
	}

	// How his shield stands is said by the game that runs him alone, by the server's own book, and goes to everyone else.
	void ServerRun::handleBossShield(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		const auto msg = Protocol::DecodeBossShield(a_data);
		const auto owner = msg ? actorOwners.find(msg->refId) : actorOwners.end();
		if (owner == actorOwners.end() || owner->second.playerId != a_player.id || deadActors.contains(msg->refId)) {
			return;
		}
		broadcast(Protocol::Encode(*msg), true, a_player.key);
	}

	// About the sender's own ping, whoever the message names. What a refused ping means says nothing of the one the others
	// still show; that it is gone does, as the sender shows neither.
	void ServerRun::handlePingWord(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		auto word = Protocol::DecodePingWord(a_data);
		if (word && (word->about != 0 || word->word == Protocol::PingWord::ON_MY_WAY)) {
			// An answer to somebody else's ping: once for each ping that is up. It goes to its sender too, whose game shows it
			// only then, so one that crosses with the ping's end or with the next ping reads the same on every screen.
			const auto pinger = word->about != 0 && word->about != a_player.id && word->word == Protocol::PingWord::ON_MY_WAY ? playerById(word->about) : nullptr;
			if (!pinger || !pinger->pinged || pinger->pingAnswered.contains(a_player.id) || !a_player.pingWords.Take(Clock::now())) {
				return;
			}
			pinger->pingAnswered.insert(a_player.id);
			word->playerId = a_player.id;
			broadcast(Protocol::Encode(*word, Protocol::MessageType::kPingWordOf), true, 0);
			return;
		}
		const bool gone = word && word->word == Protocol::PingWord::GONE;
		if (!word || !a_player.pinged || (a_player.pingRefused && !gone) || !a_player.pingWords.Take(Clock::now())) {
			return;
		}
		a_player.pinged = !gone;
		word->playerId = a_player.id;
		broadcast(Protocol::Encode(*word, Protocol::MessageType::kPingWordOf), true, a_player.key);
	}

	// A line of text chat goes to everyone else in the session, wherever and however they are, and is kept nowhere: not for
	// who joins later, not in the session file, and never in the log.
	void ServerRun::handleChat(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		auto line = Protocol::DecodeChat(a_data);
		if (!line) {
			return;
		}
		line->playerId = a_player.id;
		line->text = ChatRules::Cleaned(line->text);
		if (line->text.empty() || !a_player.chatLines.Take(Clock::now())) {
			return;
		}
		broadcast(Protocol::Encode(*line, Protocol::MessageType::kChat), true, a_player.key);
	}

	// Only an ask counts against what a player may send: an answer and a stop always get through, so nobody is left in one.
	void ServerRun::handleTogether(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!a_player.welcomed) {
			return;
		}
		const auto message = Protocol::DecodeTogether(a_data);
		const auto now = Clock::now();
		if (!message || (message->word == Protocol::TogetherWord::kAsk && (!allowEvent(a_player) || !a_player.togetherAsks.Take(now)))) {
			return;
		}
		std::vector<TogetherBook::Word> words;
		together.Hear(a_player.id, *message, now, words);
		sayTogether(words, 0);
	}

	// Where a downed player lies and the safe spot their game knows. No budget of its own: a game says it only when it has
	// changed, so one dropped after a stall would stay lost, and taking one is no more than keeping it.
	void ServerRun::handleGroupDown(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		if (const auto word = Protocol::DecodeGroupDown(a_data); word && word->kind == Protocol::GroupDown::kOffer) {
			groupDown.Offer(a_player.id, *word);
		}
	}

	// Everybody down, and nobody left to help: each one's own game is told where they start again.
	void ServerRun::startGroupAgain(Clock::time_point a_now)
	{
		if (!options.rules.groupRestart || !options.rules.revive) {
			groupDown.Clear();
			return;
		}
		std::vector<GroupBook::Seen> seen;
		for (const auto& [key, player] : players) {
			if (!player.welcomed || player.kicked) {
				continue;
			}
			GroupBook::Seen one{ .player = player.id, .inWorld = player.hasState && player.status.has_value() };
			const bool      known = player.status && player.healthTold && !player.Loads(a_now);
			one.waiting = known && player.status->downed;
			one.dead = known && !player.status->downed && player.status->health == 0;
			one.away = !known || player.status->menu != Protocol::MenuKind::kNone;
			if (one.waiting) {
				one.left = std::chrono::duration_cast<std::chrono::seconds>(player.downedFor - (a_now - player.downedAt));
			}
			seen.push_back(one);
		}
		for (const auto& start : groupDown.Tick(seen, a_now)) {
			if (const auto to = playerById(start.player)) {
				log(std::format("server: everybody is down: player {} starts again {}", start.player, start.word.spot ? "at a safe spot" : "where they lie"));
				send(to->key, Protocol::Encode(start.word), true);
			}
		}
	}

	// The piece a player holds in workshop mode, passed on to the others as theirs and not kept. It has a budget of its own, as
	// it comes ten times a second while they move it. The end of one that is shown always goes on: it costs nothing to say
	// again, as the next one shown is paid for.
	void ServerRun::handlePlacing(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		auto word = a_player.welcomed ? Protocol::DecodePlacing(a_data) : std::nullopt;
		if (!word || (a_player.placingSequence && !Protocol::IsNewerSequence(word->sequence, *a_player.placingSequence))) {
			return;
		}
		const bool ends = word->base == 0;
		if (ends ? !a_player.placing : !a_player.placings.Take(Clock::now())) {
			return;
		}
		a_player.placingSequence = word->sequence;
		const bool turns = std::exchange(a_player.placing, !ends) == ends;  // the first word of a piece, or its end
		word->playerId = a_player.id;
		broadcast(Protocol::Encode(*word), turns, a_player.key);
	}

	// The vehicle a player drives or left standing, passed on as theirs. Its last word is kept for joiners.
	void ServerRun::handleVehicle(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		auto word = a_player.welcomed ? Protocol::DecodeVehicle(a_data) : std::nullopt;
		if (!word || (a_player.vehicle && !Protocol::IsNewerSequence(word->sequence, a_player.vehicle->sequence))) {
			return;
		}
		if (word->base == 0 ? !a_player.vehicle || a_player.vehicle->base == 0 : !a_player.vehicles.Take(Clock::now())) {
			return;  // (the end of one always gets through, once)
		}
		word->playerId = a_player.id;
		a_player.vehicle = *word;
		a_player.vehicleAt = Clock::now();
		broadcast(Protocol::Encode(*word), true, a_player.key);
	}

	// The name a player asked for last (pendingName) becomes theirs and is told to the others, two a second at most:
	// one that comes sooner waits for the tick that may send it, so the last name sent is always the one that stays,
	// even when the network brings two of a game's once-a-second changes together. A flood costs the others two
	// renames a second. A name that cleans to the one they have already changes nothing.
	void ServerRun::flushRename(Player& a_player, Clock::time_point a_now)
	{
		if (!a_player.welcomed || !a_player.pendingName || a_now - a_player.lastRename < RENAME_INTERVAL) {
			return;
		}
		auto name = *std::exchange(a_player.pendingName, std::nullopt);
		if (name == a_player.name) {
			return;
		}
		a_player.lastRename = a_now;
		a_player.name = std::move(name);
		log(std::format("server: player {} renamed", a_player.id));  // never the name: the log is public
		broadcast(Protocol::Encode(Protocol::Rename{ a_player.id, a_player.name }, Protocol::MessageType::kRenamed), true, a_player.key);
	}

	// Their name changed (a joiner named their new character in the opening after connecting): cleaned as a hello's
	// name is, kept for later joiners' welcomes, and told to the others (flushRename).
	void ServerRun::handleRename(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		const auto rename = Protocol::DecodeRename(a_data);
		if (!rename) {
			return;
		}
		a_player.pendingName = Name::Shown(rename->name, a_player.id);
		flushRename(a_player, Clock::now());
	}

	void ServerRun::handleLine(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		const auto now = Clock::now();
		if (!allowEvent(a_player) || now - budgetOf(a_player).lastLine < std::chrono::milliseconds(250)) {
			return;
		}
		auto line = Protocol::DecodeLine(a_data);
		if (!line) {
			return;
		}
		// A spawn's line comes from the game that shares it (protocol 63, src/game/Encounters.h): one naming another
		// player's spawn, or one the server doesn't hold, is dropped, so no game is made to play a line at an NPC of its own.
		if (Protocol::IsSpawnRef(line->speaker)) {
			const auto spawn = spawns.find(line->speaker);
			if (spawn == spawns.end() || spawn->second.playerId != a_player.id) {
				return;
			}
		}
		budgetOf(a_player).lastLine = now;
		line->playerId = a_player.id;
		broadcast(Protocol::Encode(*line, Protocol::MessageType::kLineSpoken), true, a_player.key);
	}

	void ServerRun::handleXp(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		auto gain = Protocol::DecodeXpGain(a_data);
		if (!gain) {
			return;
		}
		// Only as far as kills the session took from them cover it (common/XpBook.h); the account is kept across a reconnect:
		// leaving and coming back doesn't refill it.
		auto&       account = budgetOf(a_player).xp;
		const float requested = gain->xp;
		const float droppedBefore = account.Dropped();
		gain->xp = account.Report(requested, Clock::now());
		if (account.Dropped() > droppedBefore) {
			refusedOnce(a_player, "kill XP past their kills or its pace", std::format("{:.0f} XP reported, {:.0f} passed on, {:.0f} kept for kills to come",
				requested, gain->xp, account.Pending()));
		}
		if (gain->xp < 1.0f) {
			return;
		}
		gain->playerId = a_player.id;
		broadcast(Protocol::Encode(*gain, Protocol::MessageType::kPartyXp), true, a_player.key);
	}

	// Voice goes to everyone else; each listener sets the volume by distance.
	void ServerRun::handleVoice(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!a_player.welcomed) {
			return;
		}
		a_player.rate.Roll(Clock::now());
		a_player.rate.voiceBytes += static_cast<int>(a_data.size());
		if (a_player.rate.voiceBytes > MAX_VOICE_BYTES_PER_SECOND) {
			return;
		}
		auto voice = Protocol::DecodeVoice(a_data);
		if (!voice) {
			return;
		}
		voice->playerId = a_player.id;
		broadcast(Protocol::Encode(*voice, Protocol::MessageType::kVoiceRelay), false, a_player.key);
	}

	void ServerRun::handleRevive(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		const auto revive = Protocol::DecodeRevive(a_data);
		if (!revive || revive->playerId == a_player.id) {
			return;
		}
		// A friend helps up a player whose game said they are down, from beside them (HELP_UP_REACH). Each help-up uses one of
		// the downed player's revives (the host's rules), so one from anywhere else, or of a player who isn't down, is
		// refused: else a modified game could use them all up from across the map.
		const auto downed = playerById(revive->playerId);
		if (!downed || !downed->welcomed) {
			return;
		}
		if (!downed->status || !downed->status->downed) {
			refusedOnce(a_player, "help-up of a player who isn't down", std::format("player {}", downed->id));
			return;
		}
		if (!nearPlayerLately(a_player, *downed, HELP_UP_REACH)) {
			refusedOnce(a_player, "help-up from far away", std::format("player {}", downed->id));
			return;
		}
		send(downed->key, Protocol::Encode(Protocol::Revive{ a_player.id }, Protocol::MessageType::kRevived), true);
	}

	void ServerRun::handleEquipment(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		auto equipment = Protocol::DecodeEquipment(a_data);
		if (!equipment) {
			return;
		}
		// The same as they reported last: nothing to tell anyone (a game sending it over and over had everyone else
		// dress its stand-in again each time). A newcomer is sent their last report as they join.
		if (a_player.equipmentReported && a_player.equipment == equipment->items && a_player.equipmentMods == equipment->mods) {
			return;
		}
		equipment->playerId = a_player.id;
		a_player.equipment = equipment->items;
		a_player.equipmentMods = equipment->mods;
		a_player.equipmentReported = true;
		broadcast(Protocol::Encode(*equipment, Protocol::MessageType::kPlayerEquipment), true, a_player.key);
	}

	// The factions the sender's player is in, to everyone else, and kept for a newcomer. The same again goes no further: a game
	// says them now and then unchanged.
	void ServerRun::handlePlayerFactions(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		auto factions = Protocol::DecodePlayerFactions(a_data);
		if (!factions) {
			return;
		}
		factions->playerId = a_player.id;
		if (a_player.factions == factions) {
			return;
		}
		a_player.factions = std::move(factions);
		broadcast(Protocol::Encode(*a_player.factions), true, a_player.key);
	}
}
