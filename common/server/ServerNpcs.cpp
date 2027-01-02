#include "server/ServerRun.h"

// Who runs each NPC, its gear, name, seat and rolls, companions, and the power armor frames lent.

namespace ServerParts
{
	// The session's NPC level and legendary chance after the statuses of the players here (common/SessionLevel.h; not
	// a_leaving's, who is on their way out): told to everyone when either changes. Without a host game (a dedicated
	// server) the host rules have no host: the level is the highest, the legendary chance the average.
	void ServerRun::updateSessionLevel(ConnectionKey a_leaving)
	{
		const auto rules = options.rules.Clamped();
		auto       rule = rules.npcLevel;
		auto       legendaryRule = rules.legendary;
		if (options.hostIdentity == 0) {
			if (rule == Protocol::NpcLevelRule::kHost) {
				rule = Protocol::NpcLevelRule::kHighest;
			}
			if (legendaryRule == Protocol::LegendaryRule::kHost) {
				legendaryRule = Protocol::LegendaryRule::kAverage;
			}
		}
		std::vector<SessionLevel::Player> here;
		for (const auto& [key, other] : players) {
			if (key != a_leaving && other.welcomed && other.status) {
				here.push_back({ other.status->level, other.local, other.status->legendaryMult });
			}
		}
		const auto level = SessionLevel::Next(rule, sessionLevel, here);
		const auto legendary = SessionLevel::NextLegendary(legendaryRule, sessionLegendary, here);
		if (level == sessionLevel && legendary == sessionLegendary) {
			return;
		}
		if (level != sessionLevel) {
			log(std::format("server: the session's NPC level is {} (was {}, rule {})", level, sessionLevel, SessionLevel::Name(rule)));
		}
		if (legendary != sessionLegendary) {
			log(std::format("server: the session's legendary chance is x{:.3f} (was x{:.3f}, rule {})", legendary / 1000.0, sessionLegendary / 1000.0, SessionLevel::Name(legendaryRule)));
		}
		sessionLevel = level;
		sessionLegendary = legendary;
		touched();
		broadcast(Protocol::Encode(Protocol::SessionWorld{ sessionLevel, sessionLegendary }), true, 0);
	}

	// Sends ownership changes in packets of at most MAX_ACTORS_PER_PACKET. a_to = 0: everyone.
	void ServerRun::sendOwners(const std::vector<Protocol::ActorOwner>& a_owners, ConnectionKey a_to)
	{
		Protocol::ForEachChunk(a_owners, Protocol::MAX_ACTORS_PER_PACKET, [&](auto a_first, auto a_last, bool) {
			const auto packet = Protocol::Encode(std::vector<Protocol::ActorOwner>(a_first, a_last));
			if (a_to) {
				send(a_to, packet, true);
			} else {
				broadcast(packet, true, 0);
			}
		});
	}

	// A plugin NPC's vendor factions (protocol 86): each game says what its own scripts put an NPC in, whoever runs the NPC, and
	// every game is told the union, as the report of the game whose word changed it (that game has its own part already). The union
	// is the NPC's entry among the rolls while it holds something; an NPC with a roll is left to the roll's rules.
	void ServerRun::settleVendor(std::uint32_t a_ref, std::uint32_t a_by)
	{
		std::vector<Protocol::FactionRank> merged;
		std::uint16_t                      chests = 0;
		if (const auto own = vendorOwn.find(a_ref); own != vendorOwn.end()) {
			for (const auto& [player, word] : own->second) {
				chests = (std::max)(chests, word.chests);
				for (const auto& entry : word.factions) {
					if (const auto it = std::ranges::find(merged, entry.faction, &Protocol::FactionRank::faction); it == merged.end()) {
						merged.push_back(entry);
					} else {
						it->rank = (std::max)(it->rank, entry.rank);
					}
				}
			}
		}
		std::ranges::sort(merged, {}, &Protocol::FactionRank::faction);
		if (merged.size() > Protocol::MAX_IDENTITY_FACTIONS) {
			merged.resize(Protocol::MAX_IDENTITY_FACTIONS);
		}
		const auto known = npcIdentities.find(a_ref);
		const bool hadVendor = known != npcIdentities.end() && known->second.mask == 0 && (known->second.flags & Protocol::NpcIdentity::kVendorFactions) != 0;
		if (known != npcIdentities.end() && !hadVendor) {
			return;
		}
		if (merged.empty() ? !hadVendor : (hadVendor && known->second.factions == merged && known->second.level == chests)) {
			return;
		}
		Protocol::NpcIdentity out;
		out.playerId = a_by;
		out.refId = a_ref;
		out.level = chests;
		out.flags = Protocol::NpcIdentity::kVendorFactions;
		out.factions = merged;
		if (merged.empty()) {
			npcIdentities.erase(a_ref);
		} else if (hadVendor || npcIdentities.size() < Protocol::MAX_SESSION_ROLLS) {
			npcIdentities[a_ref] = out;
		}
		broadcast(Protocol::Encode(out, Protocol::MessageType::kNpcIdentity), true, 0);
	}

	// What a player's game said of NPCs' vendor factions goes (they left, or their game loaded another world, which it tells
	// afresh), and the union is told again where that changed it.
	void ServerRun::forgetVendorWord(std::uint32_t a_playerId)
	{
		std::vector<std::uint32_t> vendorRefs;
		for (auto& [ref, own] : vendorOwn) {
			if (own.erase(a_playerId) != 0) {
				vendorRefs.push_back(ref);
			}
		}
		for (const auto ref : vendorRefs) {
			settleVendor(ref, a_playerId);
			if (const auto it = vendorOwn.find(ref); it != vendorOwn.end() && it->second.empty()) {
				vendorOwn.erase(it);
			}
		}
	}

	bool ServerRun::runsFrame(std::uint32_t a_ref, std::uint32_t a_playerId) const
	{
		if (Protocol::IsSpawnRef(a_ref)) {
			const auto spawn = spawns.find(a_ref);
			return spawn != spawns.end() && spawn->second.playerId == a_playerId;
		}
		const auto owner = actorOwners.find(a_ref);
		return owner != actorOwners.end() && owner->second.playerId == a_playerId;
	}

	void ServerRun::forgetFrameKits()
	{
		std::erase_if(frameKits, [&](const auto& a_entry) { return !runsFrame(a_entry.first, a_entry.second.playerId); });
	}

	// (An NPC nobody runs has no gear kept: its next runner reports its own.)
	void ServerRun::releaseAll(std::uint32_t a_playerId)
	{
		forgetVendorWord(a_playerId);
		std::vector<Protocol::ActorOwner> released;
		std::erase_if(actorOwners, [&](const auto& a_entry) {
			if (a_entry.second.playerId != a_playerId) {
				return false;
			}
			released.push_back({ a_entry.first, 0 });
			npcEquipment.erase(a_entry.first);
			npcSeats.Forget(a_entry.first);
			npcHealths.Forget(a_entry.first);  // its next runner reports its own reading
			if (spawns.erase(a_entry.first) != 0) {  // nobody else's game has it to run: the others' copies go
				npcBuilds.Forget(a_entry.first);  // another creature may have its id next
				npcNames.Forget(a_entry.first);
				npcIdentities.erase(a_entry.first);
			}
			return true;
		});
		// The rolls they gave NPCs someone else runs now stay the session's, under that runner: their game was made that
		// roll (or tried), its report was refused for it, and it never reports the same again (NpcRoll::Sent). A newcomer
		// is told it as theirs; the runner's next change is the session's. Those nobody runs stay the session's too, as
		// theirs (protocol 57): the next game to meet the NPC builds it so, and its report of the same goes no further.
		for (auto& [ref, identity] : npcIdentities) {
			if (identity.playerId != a_playerId) {
				continue;
			}
			if (const auto runner = actorOwners.find(ref); runner != actorOwners.end()) {
				identity.playerId = runner->second.playerId;
			}
		}
		std::erase_if(npcIdentities, [&](const auto& a_entry) { return a_entry.second.playerId == a_playerId && Protocol::IsSpawnRef(a_entry.first); });
		sendOwners(released, 0);
	}

	// Whose companion an NPC is now (CompanionBook): each change to everyone (a_except: a key that was told already, 0:
	// nobody), and in the log.
	void ServerRun::tellCompanions(const std::vector<CompanionBook::Change>& a_changes, ConnectionKey a_except)
	{
		for (const auto& change : a_changes) {
			switch (change.state) {
			case Protocol::CompanionState::kOwner:
				log(std::format("server: {:08X} is player {}'s companion", change.refId, change.playerId));
				break;
			case Protocol::CompanionState::kHeld:
				log(std::format("server: {:08X} is held for player {}, who left, for {} min", change.refId, change.playerId, std::chrono::duration_cast<std::chrono::minutes>(CompanionBook::HOLD).count()));
				break;
			case Protocol::CompanionState::kFree:
				log(std::format("server: {:08X} is nobody's companion now", change.refId));
				break;
			case Protocol::CompanionState::kFull:
				break;
			}
			broadcast(Protocol::Encode(change), true, a_except);
		}
	}

	// An ask the server dropped before it was granted: the owner's game hears it ended (kFrameReturned, ended, to it alone),
	// so it forgets the frame it was about to lend (or had answered for) and its own player may use it again.
	void ServerRun::tellAskOver(const Protocol::FrameLending& a_loan)
	{
		if (const auto owner = keyOfPlayer(a_loan.ownerId)) {
			send(owner, Protocol::Encode(Protocol::FrameReturn{ a_loan.borrowerId, a_loan.ownerId, a_loan.spawnId, true }, Protocol::MessageType::kFrameReturned), true);
		}
	}

	// Loans of frames whose spawn is over (it died, its owner's game let it go, or its owner left), or a placed one its owner runs no more.
	void ServerRun::endLoansOfGoneSpawns()
	{
		endLoans([&](const Protocol::FrameLending& a_loan) { return !runsFrame(a_loan.spawnId, a_loan.ownerId); });
	}

	// Who runs an NPC's AI:
	// - nobody yet: the first player to claim it;
	// - a companion follows its player, so that player takes it over, unless it is also another
	//   player's companion (then the first keeps it);
	// - a player fighting or talking to it takes it over, unless it is someone's companion, or it changed hands or
	//   its runner claimed it again (with a hit of theirs, or while they talk to it) within Options::takeoverCooldown:
	//   two players fighting it would otherwise trade it every cooldown, and its AI started over in the taker's game
	//   each time. It stays with whoever hit it first until they stop hitting it; the other's hits reach it as damage
	//   (handleHealth's kReportDamage), as any non-runner's do;
	// - nobody takes over one down in its runner's game (its states say so: Ownership::down), with a companion claim
	//   neither: the taker's copy stood (or lay down for it), the runner's own lay there, and once it changed hands nothing
	//   stood that one up again. Scribe Haylen, knocked down in the host's game, was taken over by the joiner's ghoul's blow
	//   that took its copy down there too (a claim for a kill: CopyHealth::After), and lay down in the host's game for
	//   minutes while she stood and fought in the joiner's (rig, 2026-12-04). Its runner keeps it till it is up (NpcSync
	//   hands it to nobody either); the hitter's claim still notes them fighting it, and their hits reach it as damage;
	// - nobody takes over one its runner's player talks to (their status names it), with a companion claim neither, until
	//   that conversation is over.
	std::size_t ServerRun::ownedBy(std::uint32_t a_playerId)
	{
		return static_cast<std::size_t>(std::ranges::count_if(actorOwners, [&](const auto& a_entry) { return a_entry.second.playerId == a_playerId; }));
	}

	std::size_t ServerRun::companionsOf(std::uint32_t a_playerId)
	{
		return static_cast<std::size_t>(std::ranges::count_if(actorOwners, [&](const auto& a_entry) {
			return a_entry.second.playerId == a_playerId && a_entry.second.reason == Protocol::ClaimReason::kCompanion;
		}));
	}

	void ServerRun::handleClaims(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		const auto claims = Protocol::DecodeClaims(a_data);
		if (!claims) {
			return;
		}
		using Reason = Protocol::ClaimReason;
		const auto                        now = Clock::now();
		std::vector<Protocol::ActorOwner> changed;
		std::vector<Protocol::ActorOwner> current;
		// How many NPCs (and companions) the player runs: counted once a packet, when a claim on an NPC
		// nobody runs needs it, and kept up to date as claims are granted (counting for every claim made a
		// packet of new IDs cost a scan of the whole table each).
		std::optional<std::size_t> owned;
		std::optional<std::size_t> companions;
		// Whether the player may run one more NPC nobody runs.
		const auto roomFor = [&](Reason a_reason) {
			if (!owned) {
				owned = ownedBy(a_player.id);
				companions = companionsOf(a_player.id);
			}
			return actorOwners.size() < Protocol::MAX_WORLD_STATE_ACTORS && *owned < Protocol::MAX_OWNED_PER_PLAYER && (a_reason != Reason::kCompanion || *companions < MAX_COMPANIONS_PER_PLAYER);
		};
		for (const auto& claim : *claims) {
			// A spawn is run by the game that made it, for good: it is in no other game to run. A player fighting their
			// copy of it is noted, so their kill is believed (handleSpawnDeath), and told who runs it.
			if (const auto spawn = spawns.find(claim.refId); spawn != spawns.end()) {
				if (claim.reason == Reason::kInteract) {
					noteFighting(a_player, claim.refId, now);
				}
				if (spawn->second.playerId != a_player.id) {
					current.push_back({ claim.refId, spawn->second.playerId });
				}
				continue;
			}
			if (!Protocol::IsShareableRef(claim.refId)) {
				continue;
			}
			// A placed frame a friend asked for or holds stays with the one who lends it until that is over.
			if (loans.contains(claim.refId)) {
				if (const auto owner = actorOwners.find(claim.refId); owner != actorOwners.end()) {
					if (owner->second.playerId == a_player.id) {
						heldReleases.erase(claim.refId);  // they have it again
					} else {
						current.push_back({ claim.refId, owner->second.playerId });
					}
				}
				continue;
			}
			// The suit another player here used last, run by their game, is no claim's to take: a press on a frame of the same
			// reference in the claimer's own world is no use of it (their own may stand under a copy of that suit, and the press
			// asks for a loan). Getting in is a use, and takes it over (useFrames).
			if (const auto lender = frameLender(claim.refId); lender != 0 && lender != a_player.id) {
				current.push_back({ claim.refId, lender });
				continue;
			}
			// The dead can't be claimed, except by the host's game when a cell reset brought them back: the raiders of
			// a camp cleared days ago. Its game offers one only alive and loaded (NpcSync, never one it has dead:
			// WorldSync::MayClaim), and the host's world is the session's, so it is alive again for everyone and runs
			// in the host's game. Only well after the host's game last asked for the world and after the death, so a
			// copy alive only in an older save, or one the news of its death has not reached yet, is not taken for it.
			// A joiner's game can't do this (its world is not the session's). On a dedicated server the player here longest
			// does it in the host's place (hostPlayer): there is no other game whose world could be the session's. Nor
			// can the host's game while its last request for the world is unanswered (owed while its budget refills, or
			// dropped): what it has alive may be from the save it loaded.
			// One who died in a raid is dead in the raiders' worlds alone (RaidBook.h). Everybody else's game has it alive all along, and
			// nobody runs it. A raider's that has it alive loaded a save from before: that raid's no longer, and, if no other's, alive.
			if (raidBook.Has(claim.refId)) {
				const auto died = diedAt.find(claim.refId);
				if (a_player.worldStale || claim.reason != Reason::kUnowned || now - a_player.worldAskedAt < options.aliveAgainGrace ||
					(died != diedAt.end() && now - died->second < options.aliveAgainGrace) || !RaidBook::RealFor(raidBook.DeadFor(claim.refId), a_player.id)) {
					continue;
				}
				touched();
				if (!raidBook.Alive(claim.refId, a_player.id)) {
					continue;
				}
				diedAt.erase(claim.refId);
				log(std::format("server: {:08X}, dead in a raid of player {}'s, is alive in their world again (a save from before); no longer dead in the session", claim.refId, a_player.id));
			}
			// An NPC the claiming game keeps essential never died there (its game holds the death: WorldSync::TryKill), so it
			// can't have come back. Its claim undoes only a death an older build saved by mistake (healable: those builds
			// took Dogmeat going down for dead, and he then went unrun and dead in everyone else's game), and only from the
			// host's game, whose world is the session's, offering to run it (not a hit or a press), with the claim granted:
			// the owner it gets tells every game it lives (WorldSync::OnActorOwners). A death seen in any run of this layout
			// stays: a quest's script kills even an essential NPC, and a friend's game can still keep it essential for a while.
			// Not a death the host's world made itself (hostDeaths): its game, never told it, has the NPC alive from a save from
			// before it (a quest's script killed it there), and that comes back as any other below.
			if (deadActors.contains(claim.refId) && claim.essential && !(a_player.local && hostDeaths.contains(claim.refId))) {
				// With no room to grant it, it stays dead until the host's game offers it again.
				if (!a_player.local || claim.reason == Reason::kInteract || !healable.contains(claim.refId) || !roomFor(claim.reason)) {
					continue;
				}
				deadActors.erase(claim.refId);
				healable.erase(claim.refId);
				hostDeaths.erase(claim.refId);
				deathPositions.erase(claim.refId);
				restFrom.erase(claim.refId);
				diedAt.erase(claim.refId);
				touched();
				log(std::format("server: {:08X}, dead in the saved session, is alive in the host's world and can't die there (essential); no longer dead in the session", claim.refId));
			}
			if (deadActors.contains(claim.refId)) {
				const auto died = diedAt.find(claim.refId);
				const bool cameBack = (a_player.local || &a_player == hostPlayer()) && !a_player.worldStale && claim.reason == Reason::kUnowned && now - a_player.worldAskedAt >= options.aliveAgainGrace &&
				                      (died == diedAt.end() || now - died->second >= options.aliveAgainGrace);
				if (!cameBack) {
					// A joiner's game has it alive (its own cell reset, or an older save): told it is dead, so it kills its copy
					// instead of fighting it alone and offering it every few seconds. The host's game is left to offer it again.
					remindDead(a_player, claim.refId, now);
					continue;
				}
				deadActors.erase(claim.refId);
				healable.erase(claim.refId);
				hostDeaths.erase(claim.refId);
				deathPositions.erase(claim.refId);
				restFrom.erase(claim.refId);
				if (died != diedAt.end()) {
					diedAt.erase(died);
				}
				++aliveAgain;
				touched();
				log(std::format("server: {:08X} is alive again in the host's world (its cell reset); no longer dead in the session", claim.refId));
			}
			const auto holder = companionBook.HolderOf(claim.refId);
			const bool owns = holder && holder->playerId == a_player.id && !holder->gone;
			const auto it = actorOwners.find(claim.refId);
			// A game has loaded, fights and talks to only what is around its player, so a claim is judged by where another game
			// that runs the NPC (or ran it within CLAIM_SPOT_FRESH) last had it: refused with the claimer past CLAIM_REACH of
			// that, and the claimer told who runs it, as for any refusal. Passed with nothing to judge it by: an NPC no other
			// game has sent a place for (first sight), or one long let go (it may have walked on unloaded). Not judged: a
			// runner's claim on its own NPC, an owner's on their companion (the book's word: it follows them through a door the
			// other game's copy has not taken), and the host's own game's, whose world is the session's.
			if (!a_player.local && !owns && (it == actorOwners.end() || it->second.playerId != a_player.id)) {
				const auto spot = npcSpots.find(claim.refId);
				if (spot != npcSpots.end() && spot->second.from != a_player.id && (spot->second.cell != 0 || spot->second.worldspace != 0) &&
					((it != actorOwners.end() && it->second.playerId == spot->second.from) || now - spot->second.at <= CLAIM_SPOT_FRESH) &&
					!nearLately(a_player, spot->second.cell, spot->second.worldspace, spot->second.x, spot->second.y, spot->second.z, CLAIM_REACH)) {
					++farClaimsRefused;
					if (now - farClaimLogged >= DROPPED_DEATH_LOG_INTERVAL) {
						farClaimLogged = now;
						log(std::format("server: player {}'s claim on {:08X} refused: far from where player {}'s game has it ({} refused since the last such line)",
							a_player.id, claim.refId, spot->second.from, std::exchange(farClaimsRefused, 0)));
					}
					if (it != actorOwners.end()) {
						current.push_back({ claim.refId, it->second.playerId });
					}
					continue;
				}
			}
			if (claim.reason != Reason::kInteract) {
				noteHostHadAlive(a_player, claim.refId);  // offered because it is loaded and alive (a hit or a press can be on a corpse)
			} else {
				noteFighting(a_player, claim.refId, now);  // granted or not: a refused takeover is the kill handleDeath must not lose
			}
			// Whose companion the book says it is (protocol 65): its owner's game runs it, whoever runs it now (their claim
			// takes it over, as a companion claim takes over a plain runner), and another game's "it follows me" is a plain
			// offer to run it (a save of theirs from before their copy was dismissed, or their copy's scripts still
			// marking it): it runs their AI only while nobody else does, and never keeps the owner from it.
			const auto reason = claim.reason == Reason::kCompanion && holder && !owns ? Reason::kUnowned : claim.reason;
			bool       grant = false;
			if (it == actorOwners.end()) {
				grant = roomFor(reason);
			} else if (it->second.playerId == a_player.id) {
				if (companions && it->second.reason != Reason::kCompanion && reason == Reason::kCompanion) {
					++*companions;
				}
				it->second.reason = (std::max)(it->second.reason, reason);
				// The owner talking to it, or hitting it (NpcSync::OnLocalInteraction claims it again with each hit, 2 s
				// apart at most): nobody takes it over mid-conversation, nor mid-fight while its runner keeps hitting it.
				if (reason == Reason::kInteract) {
					it->second.since = now;
				}
				continue;
			} else if (it->second.down) {
				// Down in its runner's game: kept there until it is up (see above), and the claimant told who runs it. (A plain
				// offer to run one somebody runs is never granted anyway.)
				if (reason != Reason::kUnowned) {
					++downTakeoversRefused;
					if (now - downTakeoverLogged >= DROPPED_DEATH_LOG_INTERVAL) {
						downTakeoverLogged = now;
						log(std::format("server: player {}'s takeover of {:08X} refused: it is down in player {}'s game, which keeps it till it is up ({} refused since the last such line)",
							a_player.id, claim.refId, it->second.playerId, std::exchange(downTakeoversRefused, 0)));
					}
				}
			} else if (const auto runner = reason != Reason::kUnowned ? playerById(it->second.playerId) : nullptr;
					   runner && runner->status && runner->status->talkingTo == claim.refId && now - runner->statusAt <= TALK_STATUS_STALE) {
				// Its runner's player talks to it (their status names it, as TalkOwner reads it): nobody takes it over, by a hit,
				// a talk or a companion claim, until that conversation is over. Moved mid-conversation, its AI started over in the
				// taker's game, out of the conversation's scene, and the talker was left with a speaker that is a copy with no
				// AI: no line came and no answer could be given (a joiner held in Codsworth's conversation for six minutes).
				// A status not heard for TALK_STATUS_STALE (a game that hung) holds nothing.
				++talkTakeoversRefused;
				if (now - talkTakeoverLogged >= DROPPED_DEATH_LOG_INTERVAL) {
					talkTakeoverLogged = now;
					log(std::format("server: player {}'s takeover of {:08X} refused: player {}, whose game runs it, is talking to it ({} refused since the last such line)",
						a_player.id, claim.refId, it->second.playerId, std::exchange(talkTakeoversRefused, 0)));
				}
			} else if (reason == Reason::kCompanion) {
				grant = it->second.reason != Reason::kCompanion || owns;
			} else if (reason == Reason::kInteract) {
				grant = it->second.reason != Reason::kCompanion && now - it->second.since >= options.takeoverCooldown;
			}
			if (grant) {
				if (it != actorOwners.end()) {
					npcEquipment.erase(claim.refId);  // the old runner's gear report; the new one reports its own
					noteRan(it->second.playerId, claim.refId, now);
					takeoverWords.Granted(claim.refId, it->second.playerId, a_player.id, now);  // its last word goes to the new runner
				}
				npcSeats.Forget(claim.refId);  // the old runner's word: the new one says its own
				actorOwners[claim.refId] = { a_player.id, reason, now };
				changed.push_back({ claim.refId, a_player.id });
				if (owned) {
					++*owned;
					*companions += reason == Reason::kCompanion;
				}
			} else if (it != actorOwners.end()) {
				current.push_back({ claim.refId, it->second.playerId });
			}
		}
		sendOwners(changed, 0);
		sendOwners(current, a_player.key);
	}

	// An NPC's gear, from the player whose game runs it (each game rolls NPC gear on its own).
	void ServerRun::handleNpcEquipment(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		auto equipment = Protocol::DecodeNpcEquipment(a_data);
		if (!equipment) {
			return;
		}
		const auto owner = actorOwners.find(equipment->refId);
		if (owner == actorOwners.end() || owner->second.playerId != a_player.id) {
			return;
		}
		equipment->playerId = a_player.id;
		// Its own mods (a robot's parts): the session's build goes on, never a later runner's different one (SessionBuilds).
		switch (npcBuilds.Judge(a_player.id, companionBook.Owns(equipment->refId, a_player.id), *equipment)) {
		case SessionBuilds::Verdict::kKept:
			log(std::format("server: {:08X}'s build ({} mods) is player {}'s, the first to run it", equipment->refId, equipment->actorMods.size(), a_player.id));
			break;
		case SessionBuilds::Verdict::kReplaced:
			log(std::format("server: {:08X}'s build is player {}'s now ({} mods{})", equipment->refId, a_player.id, equipment->actorMods.size(),
				equipment->modsChanged ? ", changed in their game" : ""));
			break;
		case SessionBuilds::Verdict::kRefused:
			if (buildsRefusedSaid.insert((std::uint64_t{ equipment->refId } << 32) | a_player.id).second) {
				log(std::format("server: player {}'s game runs {:08X} built otherwise; the session's build ({} mods) goes on in its place", a_player.id, equipment->refId,
					equipment->actorMods.size()));
			}
			break;
		case SessionBuilds::Verdict::kFull:
			if (!std::exchange(buildsFullLogged, true)) {
				log(std::format("server: the session keeps {} robots' builds, its most; a newer one goes on as its runner says it", npcBuilds.Size()));
			}
			break;
		default:
			break;
		}
		npcEquipment[equipment->refId] = *equipment;
		broadcast(Protocol::Encode(*equipment, Protocol::MessageType::kNpcEquipment), true, a_player.key);
	}

	// The furniture an NPC sits or lies in (Protocol::NpcSeat), from the player whose game runs it alone: kept, and passed on
	// when it is news.
	void ServerRun::handleNpcSeat(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		auto report = Protocol::DecodeNpcSeat(a_data);
		if (!report) {
			return;
		}
		const auto owner = actorOwners.find(report->refId);
		if (owner == actorOwners.end() || owner->second.playerId != a_player.id) {
			return;  // a hand-over crossed it, or it is dead or gone
		}
		switch (npcSeats.Judge(*report)) {
		case NpcSeats::Verdict::kSame:
			return;
		case NpcSeats::Verdict::kFull:
			if (!std::exchange(seatsFullLogged, true)) {
				log(std::format("server: {} NPCs sit in the session, its most; a newer one stands in the other games", NpcSeats::MAX_SEATS));
			}
			return;
		default:
			break;
		}
		report->playerId = a_player.id;
		broadcast(Protocol::Encode(*report, Protocol::MessageType::kNpcSeat), true, a_player.key);
	}

	// The name a player gave an NPC (Protocol::NpcName), from the game that runs it or the player whose companion it is:
	// cleaned, kept and passed on. The text is never logged, only its length. A name refused for the session's is answered
	// with the session's, so the sender's copy takes it.
	void ServerRun::handleNpcName(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		auto report = Protocol::DecodeNpcName(a_data);
		if (!report) {
			return;
		}
		const auto owner = actorOwners.find(report->refId);
		const bool runs = owner != actorOwners.end() && owner->second.playerId == a_player.id;
		// (A spawn that is over has no name to keep: the next NPC under its id is another.)
		const bool companions = companionBook.Owns(report->refId, a_player.id) && (!Protocol::IsSpawnRef(report->refId) || spawns.contains(report->refId));
		if (!runs && !companions) {
			return;  // a hand-over crossed it, or it is no NPC of theirs
		}
		if (!budgetOf(a_player).npcNames.Take(Clock::now())) {
			refusedOnce(a_player, "names for NPCs faster than they are typed", std::format("{:08X}", report->refId));
			return;
		}
		if (!Name::ValidUtf8(report->name)) {
			refusedOnce(a_player, "name for an NPC", std::format("{:08X}, not UTF-8", report->refId));
			return;
		}
		const bool named = !report->name.empty();
		report->name = NpcNames::Clean(report->name);
		if (named && report->name.empty()) {
			refusedOnce(a_player, "name for an NPC", std::format("{:08X}, nothing in it can be shown", report->refId));
			return;
		}
		switch (npcNames.Judge(a_player.id, companions, *report)) {
		case NpcNames::Verdict::kSame:
			return;
		case NpcNames::Verdict::kFull:
			refusedOnce(a_player, "name for an NPC", std::format("{:08X}, the session keeps {} names, its most", report->refId, NpcNames::MAX_NAMES));
			return;
		case NpcNames::Verdict::kRefused:
			if (const auto kept = npcNames.Find(report->refId)) {
				send(a_player.key, Protocol::Encode(Protocol::NpcName{ kept->playerId, report->refId, false, kept->name }, Protocol::MessageType::kNpcName), true);
			}
			return;
		case NpcNames::Verdict::kKept: {
			const auto length = Name::Characters(report->name);  // never the name itself: a player typed it
			log(std::format("server: {:08X} has a name of {} characters from player {}", report->refId, length, a_player.id));
			break;
		}
		case NpcNames::Verdict::kCleared:
			log(std::format("server: {:08X} has no name of a player's any more (player {})", report->refId, a_player.id));
			break;
		}
		report->playerId = a_player.id;
		report->changed = false;
		broadcast(Protocol::Encode(*report, Protocol::MessageType::kNpcName), true, a_player.key);
	}

	// What an NPC was rolled as, from the player whose game runs it: kept (the first runner's, see npcIdentities) and
	// passed on. The same report again, or another runner's while the first one's stands, goes no further. A body a
	// quest's globals roll (Curie's, src/game/SharedRoll.h) is never kept or passed on: every game's own globals decide
	// it, and the first runner's report of her robot body, kept until she died, was written back onto her new one in
	// every game that joined after. An entry an older build's session file kept of her is left out at the load.
	void ServerRun::handleNpcIdentity(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		auto identity = Protocol::DecodeNpcIdentity(a_data);
		if (!identity || SharedRoll::RolledByGlobals(identity->refId)) {
			return;
		}
		// A plugin NPC's vendor factions: from any game, not only the one that runs the NPC (settleVendor).
		if (identity->mask == 0 && (identity->flags & Protocol::NpcIdentity::kVendorFactions) != 0) {
			if (!Protocol::IsShareableRef(identity->refId) || (vendorOwn.size() >= Protocol::MAX_SESSION_ROLLS && !vendorOwn.contains(identity->refId))) {
				return;
			}
			if (identity->factions.empty()) {
				if (const auto it = vendorOwn.find(identity->refId); it != vendorOwn.end()) {
					it->second.erase(a_player.id);
				}
			} else {
				vendorOwn[identity->refId][a_player.id] = { identity->factions, identity->level };
			}
			settleVendor(identity->refId, a_player.id);
			if (const auto it = vendorOwn.find(identity->refId); it != vendorOwn.end() && it->second.empty()) {
				vendorOwn.erase(it);
			}
			return;
		}
		const auto owner = actorOwners.find(identity->refId);
		if (owner == actorOwners.end() || owner->second.playerId != a_player.id) {
			return;
		}
		identity->playerId = a_player.id;
		const auto known = npcIdentities.find(identity->refId);
		// A vendor list kept for it (any game's word, settleVendor) gives way to its runner's roll: the roll's rules hold for it from now on.
		const bool vendorOnly = known != npcIdentities.end() && known->second.mask == 0 && (known->second.flags & Protocol::NpcIdentity::kVendorFactions) != 0;
		if (known != npcIdentities.end() && !vendorOnly && (known->second.playerId != a_player.id || known->second == *identity)) {
			return;
		}
		if (known == npcIdentities.end() && npcIdentities.size() >= Protocol::MAX_SESSION_ROLLS) {
			if (!std::exchange(rollsFullLogged, true)) {
				log(std::format("server: the session keeps {} NPC rolls, its most; a newer one goes to the games here now and is not kept", npcIdentities.size()));
			}
			broadcast(Protocol::Encode(*identity, Protocol::MessageType::kNpcIdentity), true, a_player.key);
			return;
		}
		npcIdentities[identity->refId] = *identity;
		touched();
		broadcast(Protocol::Encode(*identity, Protocol::MessageType::kNpcIdentity), true, a_player.key);
	}

	void ServerRun::handleRelease(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		const auto refs = Protocol::DecodeRelease(a_data);
		if (!refs) {
			return;
		}
		std::vector<Protocol::ActorOwner> released;
		const auto                        now = Clock::now();
		for (const auto ref : *refs) {
			if (const auto it = actorOwners.find(ref); it != actorOwners.end() && it->second.playerId == a_player.id) {
				if (!Protocol::IsSpawnRef(ref) && loans.contains(ref)) {
					heldReleases.insert(ref);  // lent: it stays theirs until it is back (releaseHeld)
					continue;
				}
				actorOwners.erase(it);
				npcSeats.Forget(ref);
				npcEquipment.erase(ref);  // its next runner reports its gear (NpcSync forgets what it sent on a release)
				npcHealths.Forget(ref);   // ... and its health (a first reading)
				// A plugin's NPC keeps the session's roll while nobody runs it (protocol 57): the next game to meet it builds it so.
				if (spawns.erase(ref) != 0) {  // a spawn its owner's game let go of (unloaded) is gone: the copies go
					npcBuilds.Forget(ref);  // another creature may have its id next
					npcNames.Forget(ref);
					npcIdentities.erase(ref);
				}
				noteFighting(a_player, ref, now);  // it ran in their game until now (see noteRan)
				released.push_back({ ref, 0 });
			}
		}
		sendOwners(released, 0);
		endLoansOfGoneSpawns();
	}

	// The player's game reports its Followers aliases hold an NPC (recruited), or no longer do (protocol 65): the book
	// grants the first to recruit one and refuses the rest with the owner's name, and the reporter hears the answer
	// first, then everyone the change (CompanionBook). A dismissal frees it only from its owner.
	void ServerRun::handleCompanion(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		const auto report = Protocol::DecodeCompanionReport(a_data);
		if (!report) {
			return;
		}
		std::vector<CompanionBook::Change> changes;
		if (report->recruited) {
			const auto answer = companionBook.Recruit(report->refId, a_player.id, a_player.helloId, Clock::now(), changes);
			if (answer.state == Protocol::CompanionState::kFull) {
				log(std::format("server: player {} recruited {:08X}: refused, they have {} companions already", a_player.id, report->refId, CompanionBook::MAX_PER_PLAYER));
			} else if (answer.playerId != a_player.id) {
				log(std::format("server: player {} recruited {:08X}: refused, it is player {}'s companion{}", a_player.id, report->refId, answer.playerId,
					answer.state == Protocol::CompanionState::kHeld ? " (held for them while they are away)" : ""));
			}
			send(a_player.key, Protocol::Encode(answer), true);
		} else if (companionBook.Dismiss(report->refId, a_player.id, changes)) {
			log(std::format("server: player {} let {:08X} go", a_player.id, report->refId));
			// Its game may run it still, but no longer as a companion. It is a plain runner now, so the next recruit's companion
			// claim takes it over even when that claim comes before the recruit's report, and a friend's talk or hit may take it
			// over as any NPC's. Kept as a companion's, it refused such an early claim, and NpcClaims::COMPANION_BACKOFF then held the
			// new owner's game back from its companion for 15 s (the host's took Nick only after 5 s and more on the rig).
			if (const auto ran = actorOwners.find(report->refId); ran != actorOwners.end() && ran->second.playerId == a_player.id &&
				ran->second.reason == Protocol::ClaimReason::kCompanion) {
				ran->second.reason = Protocol::ClaimReason::kUnowned;
			}
		}
		tellCompanions(changes, report->recruited ? a_player.key : 0);  // a recruit's reporter had its answer; a dismissal's hears it free with everyone
	}

	// An NPC the player's game made at runtime (a random encounter's raider, an ambush): every other game places a copy
	// of it, and the game that made it runs it for good. Under the spawn id its game picked: one another player's spawn
	// has is refused (the answer names that player, and the game picks another id), and so is one past the player's or the
	// session's share, or past their budget (the answer names nobody, and the game asks again later). A granted one is
	// answered to everyone with its owner, after the copy's details have gone to the others.
	void ServerRun::handleSpawn(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		auto spawn = Protocol::DecodeSpawn(a_data);
		if (!spawn) {
			return;
		}
		spawn->playerId = a_player.id;
		// A settler (protocol 76, src/game/SettlerSpawns.h) is the word of the game that runs the settlement, under the shared
		// workshop's rule: a friend's at one of theirs (SettlementRunners), else the host's own. Anyone else's is a plain
		// spawn, with a plain spawn's share.
		*spawn = SettlerSpawns::Taken(*spawn, options.rules.sharedWorkshop && SettlementRunners::Speaks(settlementRunners.Of(spawn->quest), a_player.id, a_player.local));
		if (const auto it = spawns.find(spawn->refId); it != spawns.end()) {
			// Its owner shares an encounter's actor on plain, under its id: its encounter is over (protocol 63,
			// src/game/Encounters.h). The record takes the new kind, and the others hear it again (their copies stay). Any
			// other report of a held id is answered with its owner alone.
			if (it->second.playerId == a_player.id && it->second.kind == Protocol::SpawnKind::kEncounter && spawn->kind == Protocol::SpawnKind::kPlain) {
				log(std::format("server: spawn {:08X} of player {} is shared on plain: its encounter {:08X} is over", spawn->refId, a_player.id, it->second.quest));
				it->second = *spawn;
				broadcast(Protocol::Encode(*spawn, Protocol::MessageType::kSpawned), true, a_player.key);
			}
			sendOwners({ { spawn->refId, it->second.playerId } }, a_player.key);
			return;
		}
		// A quest alias's creature another game shares already (protocol 61): each game's run of the quest created its own,
		// and the sender's pairs with that one (src/game/QuestActors.h). Refused, naming nobody (the id is free): their
		// game asks again later, and by then holds the other's spawn and asks no more. Not an encounter's actor (protocol
		// 63, src/game/Encounters.h): an encounter quest is repeatable and each game's run of it is its own, so two games
		// running the same one at two ends of the map both share theirs, and where they meet the games settle it.
		if (spawn->quest != 0 && spawn->kind == Protocol::SpawnKind::kQuestActor) {
			const auto twin = std::ranges::find_if(spawns, [&](const auto& a_entry) {
				return a_entry.second.playerId != a_player.id && a_entry.second.quest == spawn->quest && a_entry.second.alias == spawn->alias;
			});
			if (twin != spawns.end()) {
				log(std::format("server: spawn {:08X} from player {} refused: player {}'s {:08X} is the same quest alias's ({:08X} alias {})", spawn->refId, a_player.id, twin->second.playerId,
					twin->first, spawn->quest, spawn->alias));
				sendOwners({ { spawn->refId, 0 } }, a_player.key);
				return;
			}
		}
		const auto now = Clock::now();
		auto&      budget = budgetOf(a_player);
		// Each takes one of its group's places, the player's and the session's.
		const auto        group = SpawnPlaces::GroupOf(spawn->kind);
		SpawnPlaces::Held places;
		for (const auto& [id, held] : spawns) {
			places.Add(SpawnPlaces::GroupOf(held.kind), held.playerId == a_player.id);
		}
		const bool room = SpawnPlaces::Room(group, places) && actorOwners.size() < Protocol::MAX_WORLD_STATE_ACTORS && !actorOwners.contains(spawn->refId);
		if (!room || !budget.spawns[SpawnPlaces::IndexOf(group)].Take(now)) {
			++budget.spawnsRefused;
			// Frames stand there for good and are asked for again and again: said once, until one has a place again.
			const bool framesFull = group == Group::kFrame && SpawnPlaces::SessionFull(group, places);
			if (framesFull && !std::exchange(framesFullSaid, true)) {
				log(std::format("server: the session shares {} power armor frames made during play, as many as it may: player {}'s {:08X} and any more wait", places.session[SpawnPlaces::IndexOf(group)],
					a_player.id, spawn->refId));
			}
			if (!framesFull && now - budget.spawnsLogged >= BUDGET_LOG_INTERVAL) {
				budget.spawnsLogged = now;
				log(std::format("server: spawn {:08X} from player {} refused: {} ({} refused since the last such line)", spawn->refId, a_player.id,
					room ? "they share them faster than any fight makes them" : "they or the session share as many as they may", std::exchange(budget.spawnsRefused, 0)));
			}
			sendOwners({ { spawn->refId, 0 } }, a_player.key);
			return;
		}
		framesFullSaid = framesFullSaid && group != Group::kFrame;
		spawns[spawn->refId] = *spawn;
		spawnOrder[spawn->refId] = ++spawnsGranted;
		frameKits.erase(spawn->refId);  // a kit an ended spawn under this id left is not this one's
		npcSeats.Forget(spawn->refId);  // nor is the seat of an ended spawn under this id
		actorOwners[spawn->refId] = { a_player.id, Protocol::ClaimReason::kUnowned, now };
		broadcast(Protocol::Encode(*spawn, Protocol::MessageType::kSpawned), true, a_player.key);
		sendOwners({ { spawn->refId, a_player.id } }, 0);
		// A live creature of a quest alias on the list of the dead (a respawn of a fight still on, a new run, or the host's game's
		// own made anew from a save before the fight): off it.
		if (spawn->kind == Protocol::SpawnKind::kQuestActor && questAliasDeaths.Granted({ spawn->quest, spawn->alias })) {
			touched();
			tellAliasDeaths();
		}
	}

	// The pieces on a frame the player's game made and shares as a spawn (Protocol::FrameKit, 0.33.0, src/game/FrameKit.h).
	// Only the spawn's owner's word counts, and for a frame a plugin placed that of the one who runs it (0.46.0). It is kept
	// while that lasts, for a joiner, and passed on to the others, reliably. A kit for a frame that is not theirs (one that
	// ended a moment ago, or anyone else's) is dropped.
	void ServerRun::handleFrameKit(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		auto kit = Protocol::DecodeFrameKit(a_data);
		if (!kit) {
			return;
		}
		kit->playerId = a_player.id;
		forgetFrameKits();
		if (kit->leftOver || !runsFrame(kit->spawnId, a_player.id)) {
			return;
		}
		// An NPC left it there: the host's world's word, and only for a frame no player ever used (FrameUseBook::Left).
		if (kit->left) {
			if (a_player.local && frameUses.LeftByNpc({ kit->spawnId, kit->base, *kit->left })) {
				frameKits.erase(kit->spawnId);
				touched();
				broadcast(Protocol::Encode(*kit, Protocol::MessageType::kFrameKit), true, a_player.key);
			}
			return;
		}
		// A player's game tells of its player's suits only: more than this is no game of ours.
		if (!frameKits.contains(kit->spawnId) &&
			std::ranges::count_if(frameKits, [&](const auto& a_entry) { return a_entry.second.playerId == a_player.id; }) >= static_cast<std::ptrdiff_t>(2 * Protocol::MAX_FRAME_SPAWNS_PER_PLAYER)) {
			return;
		}
		frameKits[kit->spawnId] = *kit;
		broadcast(Protocol::Encode(*kit, Protocol::MessageType::kFrameKit), true, a_player.key);
	}

	// The placed power armor frames the player used (common/FrameUseBook.h, 0.47.0): just now, or as their save remembers them.
	// A remembered list is due once after a welcome and once after each load, and that one is never dropped for the event budget:
	// friends' lists wait for the host's, whose world the frames stand in, so the host's suits are known before anyone else's
	// save is asked. On a dedicated server nobody's comes first.
	void ServerRun::handleFrameUses(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		const bool due = a_player.welcomed && a_player.framesToldFor != a_player.worldAsked;
		if (!due && !allowEvent(a_player)) {
			return;
		}
		auto uses = Protocol::DecodeFrameUses(a_data);
		if (!uses || (uses->live && due && !allowEvent(a_player))) {
			return;
		}
		if (uses->live) {
			useFrames(a_player, uses->uses, true);
			return;
		}
		a_player.framesToldFor = a_player.worldAsked;
		a_player.frameUses = std::move(uses->uses);
		judgeFrameUses();
	}

	// The remembered lists that need wait for nothing more. a_leaving: a player who is on their way out.
	void ServerRun::judgeFrameUses(ConnectionKey a_leaving)
	{
		std::vector<Player*> told;
		bool                 hostOwes = false;
		for (auto& [key, player] : players) {
			if (!player.welcomed || key == a_leaving) {
				continue;
			}
			hostOwes = hostOwes || (player.local && !player.framesToldFor);
			if (player.frameUses) {
				told.push_back(&player);
			}
		}
		std::ranges::sort(told, [](const Player* a_left, const Player* a_right) { return std::pair(!a_left->local, a_left->id) < std::pair(!a_right->local, a_right->id); });
		for (auto* player : told) {
			if (hostOwes && !player->local) {
				continue;
			}
			const auto uses = std::move(*player->frameUses);
			player->frameUses.reset();
			useFrames(*player, uses, false);
		}
	}

	// Each frame goes to the player when the book says so, and they and everyone else hear who runs it. Where they stand is not
	// asked, as it is for an NPC (handleClaims): each player's own suit stands where that player left it, not where another
	// game has its own of the same reference.
	void ServerRun::useFrames(Player& a_player, const std::vector<Protocol::FrameUse>& a_uses, bool a_live)
	{
		const auto                        now = Clock::now();
		const auto                        before = frameUses.All();
		auto                              owned = ownedBy(a_player.id);
		std::vector<Protocol::ActorOwner> changed;
		std::vector<Protocol::ActorOwner> current;
		for (const auto& use : a_uses) {
			// Before anything says whose it is now: no game's own frame goes where an NPC left it once a player had it.
			if (frameUses.Taken(use.frame)) {
				touched();
				broadcast(Protocol::Encode(Protocol::FrameKit{ .spawnId = use.frame, .base = use.base, .leftOver = true }, Protocol::MessageType::kFrameKit), true, 0);
			}
			const auto it = actorOwners.find(use.frame);
			const auto loan = loans.find(use.frame);
			// The one who borrowed it is no user of it: it is the lender's, with the lender's pieces.
			const bool borrowed = loan != loans.end() && loan->second.lending.borrowerId == a_player.id;
			const auto runner = it != actorOwners.end() ? playerById(it->second.playerId) : nullptr;
			const auto kind = !runner ? FrameUseBook::Runner::kNobody : runner->id == a_player.id ? FrameUseBook::Runner::kThem : runner->local ? FrameUseBook::Runner::kHost : FrameUseBook::Runner::kOther;
			bool       grant = !borrowed && frameUses.Told({ use.frame, use.base, a_live, use.usedAt }, a_player.helloId, kind, nowUnix());
			grant = grant && (loan == loans.end() || kind == FrameUseBook::Runner::kThem);
			if (kind == FrameUseBook::Runner::kThem) {
				if (grant) {
					it->second.reason = (std::max)(it->second.reason, Protocol::ClaimReason::kInteract);
					it->second.since = now;
					heldReleases.erase(use.frame);
				}
				continue;
			}
			// Two players in and out of it by turns don't trade it each time, as with an NPC two of them fight.
			if (grant && a_live && it != actorOwners.end() && now - it->second.since < options.takeoverCooldown) {
				grant = false;
			}
			if (grant && (owned >= Protocol::MAX_OWNED_PER_PLAYER || (it == actorOwners.end() && actorOwners.size() >= Protocol::MAX_WORLD_STATE_ACTORS))) {
				grant = false;
			}
			if (!grant) {
				if (it != actorOwners.end()) {
					current.push_back({ use.frame, it->second.playerId });
				}
				continue;
			}
			if (it != actorOwners.end()) {
				noteRan(it->second.playerId, use.frame, now);
				takeoverWords.Granted(use.frame, it->second.playerId, a_player.id, now);
			}
			actorOwners[use.frame] = { a_player.id, Protocol::ClaimReason::kInteract, now };
			++owned;
			changed.push_back({ use.frame, a_player.id });
		}
		if (frameUses.All() != before) {
			touched();
		}
		sendOwners(changed, 0);
		sendOwners(current, a_player.key);
	}

	// Whose a frame is to lend: a spawn's owner, or for a placed one the player whose game runs it, if they are the last known to
	// have used it (the host's game runs every frame it has loaded: that alone makes none of them the host's suit). 0: nobody's.
	std::uint32_t ServerRun::frameLender(std::uint32_t a_frame)
	{
		if (Protocol::IsSpawnRef(a_frame)) {
			const auto spawn = spawns.find(a_frame);
			return spawn != spawns.end() ? spawn->second.playerId : 0;
		}
		const auto owner = actorOwners.find(a_frame);
		const auto player = owner != actorOwners.end() ? playerById(owner->second.playerId) : nullptr;
		return player && frameUses.LastWas(a_frame, player->helloId) ? player->id : 0;
	}

	// Placed frames their owner's game let go of while they were lent: nobody's now that the loan is over.
	void ServerRun::releaseHeld()
	{
		std::vector<Protocol::ActorOwner> released;
		std::erase_if(heldReleases, [&](std::uint32_t a_frame) {
			if (loans.contains(a_frame)) {
				return false;
			}
			if (actorOwners.erase(a_frame) != 0) {
				released.push_back({ a_frame, 0 });
			}
			return true;
		});
		sendOwners(released, 0);
	}

	// A friend asks to borrow a frame another game shares as a spawn, or a placed one another player used last (src/game/FrameLoan.h). Passed on to the frame's owner
	// alone, when their latest status says they lend, nobody else has asked for or holds that frame, and the friend has no
	// other: else the friend is told why not. The owner's game answers with kLendFrame.
	void ServerRun::handleBorrow(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		const auto ask = Protocol::DecodeFrameBorrow(a_data);
		if (!ask) {
			return;
		}
		const auto refuse = [&](std::uint32_t a_owner, Protocol::LoanRefusal a_why) {
			send(a_player.key, Protocol::Encode(Protocol::FrameLending{ a_owner, a_player.id, ask->spawnId, a_why, {} }, Protocol::MessageType::kFrameLent), true);
		};
		const auto ownerId = frameLender(ask->spawnId);
		const auto ownerKey = ownerId != 0 && ownerId != a_player.id ? keyOfPlayer(ownerId) : 0;
		if (!ownerKey) {
			refuse(ownerId, Protocol::LoanRefusal::kUnavailable);
			return;
		}
		const auto& owner = players.at(ownerKey);
		if (!owner.status || !owner.status->lends) {
			refuse(ownerId, Protocol::LoanRefusal::kNotLending);
			return;
		}
		const auto held = loans.find(ask->spawnId);
		const bool another = std::ranges::any_of(loans, [&](const auto& a_entry) { return a_entry.first != ask->spawnId && a_entry.second.lending.borrowerId == a_player.id; });
		if (another || (held != loans.end() && held->second.lending.borrowerId != a_player.id)) {
			refuse(ownerId, Protocol::LoanRefusal::kLent);
			return;
		}
		if (held != loans.end() && held->second.granted) {
			// Theirs already (their game missed the grant): told again.
			send(a_player.key, Protocol::Encode(held->second.lending, Protocol::MessageType::kFrameLent), true);
			return;
		}
		loans[ask->spawnId].lending = Protocol::FrameLending{ ownerId, a_player.id, ask->spawnId, Protocol::LoanRefusal::kNone, {} };
		send(ownerKey, Protocol::Encode(Protocol::FrameBorrow{ a_player.id, ask->spawnId }, Protocol::MessageType::kLoanAsked), true);
	}

	// The owner's game answers a friend's ask: the frame lent, with its kit (to everyone: the borrower fills its copy, every
	// game hides its own of the frame while the borrower wears it), or refused (to the friend who asked alone). Only an
	// answer to an ask the server passed on, for a frame still theirs.
	// Not on the event budget: one answer per ask the server passed on counts (any other is dropped below), and a dropped
	// one would leave the ask, and the owner's frame, waiting for good.
	void ServerRun::handleLend(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!a_player.welcomed) {
			return;
		}
		auto lending = Protocol::DecodeFrameLending(a_data);
		if (!lending) {
			return;
		}
		lending->ownerId = a_player.id;
		const auto it = loans.find(lending->spawnId);
		if (it == loans.end() || it->second.granted || it->second.lending.ownerId != a_player.id || it->second.lending.borrowerId != lending->borrowerId ||
			frameLender(lending->spawnId) != a_player.id) {
			// An answer to an ask that is over: whatever ended that ask told the owner's game so already (tellAskOver), on
			// the same reliable channel and after the ask it answers.
			return;
		}
		if (lending->refusal != Protocol::LoanRefusal::kNone) {
			loans.erase(it);
			releaseHeld();
			if (const auto asker = keyOfPlayer(lending->borrowerId)) {
				send(asker, Protocol::Encode(*lending, Protocol::MessageType::kFrameLent), true);
			}
			return;
		}
		if (!keyOfPlayer(lending->borrowerId)) {
			loans.erase(it);  // gone since they asked: the owner's game hears the loan ended
			releaseHeld();
			broadcast(Protocol::Encode(Protocol::FrameReturn{ lending->borrowerId, a_player.id, lending->spawnId, true }, Protocol::MessageType::kFrameReturned), true, 0);
			return;
		}
		it->second.lending = *lending;
		it->second.granted = true;
		log(std::format("server: player {} lent frame {:08X} ({} items) to player {}", a_player.id, lending->spawnId, lending->kit.size(), lending->borrowerId));
		broadcast(Protocol::Encode(*lending, Protocol::MessageType::kFrameLent), true, 0);
	}

	// The borrower got out of a frame lent to them (or gave it up unworn): the loan is over, and everyone hears where the
	// frame stands and what came back of its pieces. Only the borrower's word for it counts.
	// Not on the event budget either: one return per loan counts (a second finds none), and a dropped one would leave the
	// loan, and the owner's frame hidden, for as long as the borrower stays.
	void ServerRun::handleReturn(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!a_player.welcomed) {
			return;
		}
		auto back = Protocol::DecodeFrameReturn(a_data);
		if (!back) {
			return;
		}
		const auto it = loans.find(back->spawnId);
		if (it == loans.end() || it->second.lending.borrowerId != a_player.id) {
			return;
		}
		back->borrowerId = a_player.id;
		back->ownerId = it->second.lending.ownerId;
		const bool granted = it->second.granted;
		const auto asked = it->second.lending;
		loans.erase(it);
		releaseHeld();
		if (!granted) {
			tellAskOver(asked);  // an ask taken back: the owner's game forgets it (an answer to it is dropped: handleLend finds no ask)
			return;
		}
		if (!back->ended) {
			// The frame is moved to where the borrower says they left it, but only near where they were last seen: a
			// spot far off, or in another place, is moved to their last state; with no state at all it stays put.
			if (!a_player.hasState) {
				back->cell = 0;
				back->worldspace = 0;
			} else {
				const auto& seen = a_player.state;
				const float dx = back->x - seen.x;
				const float dy = back->y - seen.y;
				const float dz = back->z - seen.z;
				const bool  samePlace = back->cell == seen.cell && back->worldspace == seen.worldspace;
				if (!samePlace || !(dx * dx + dy * dy + dz * dz <= RETURN_REACH * RETURN_REACH)) {
					back->cell = seen.cell;
					back->worldspace = seen.worldspace;
					back->x = seen.x;
					back->y = seen.y;
					back->z = seen.z;
				}
			}
		}
		log(std::format("server: player {} returned frame {:08X} to player {}{}", a_player.id, back->spawnId, back->ownerId, back->ended ? " (unworn)" : ""));
		broadcast(Protocol::Encode(*back, Protocol::MessageType::kFrameReturned), true, 0);
	}

	void ServerRun::handleActorStates(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!a_player.welcomed) {
			return;
		}
		const auto now = Clock::now();
		a_player.rate.Roll(now);
		// Owners send one batch per 64 NPCs up to 20 times a second.
		if (++a_player.rate.actorStates > MAX_ACTOR_BATCHES_PER_SECOND) {
			return;
		}
		auto states = Protocol::DecodeActorStates(a_data);
		if (!states) {
			return;
		}
		// Only the owner's view of an NPC counts. Whether it says the NPC is down there is kept (Ownership::down): nobody
		// takes it over till a state says it is up (handleClaims).
		std::erase_if(*states, [&](const Protocol::ActorState& a_state) {
			const auto it = actorOwners.find(a_state.refId);
			if (it == actorOwners.end() || it->second.playerId != a_player.id) {
				return true;
			}
			it->second.down = a_state.life == Protocol::ActorLife::kDown;
			// Where it is, for a death another player reports of it (handleDeath). NPCs nobody runs now make room first.
			if (npcSpots.size() >= MAX_NPC_SPOTS && !npcSpots.contains(a_state.refId)) {
				std::erase_if(npcSpots, [&](const auto& a_entry) { return !actorOwners.contains(a_entry.first); });
			}
			if (npcSpots.size() < MAX_NPC_SPOTS || npcSpots.contains(a_state.refId)) {
				npcSpots[a_state.refId] = { a_player.id, a_state.cell, a_state.worldspace, a_state.x, a_state.y, a_state.z, now };
			}
			return false;
		});
		if (!states->empty()) {
			relayActorStates(a_player, *states, now);
		}
	}

	// Where a player is, for which NPCs' states they are sent (FarNpcs.h); none while they have not said so.
	std::optional<FarNpcs::Place> ServerRun::placeOf(const Player& a_player)
	{
		if (!a_player.hasState) {
			return std::nullopt;
		}
		return FarNpcs::Place{ a_player.state.cell, a_player.state.worldspace, a_player.state.x, a_player.state.y };
	}

	// An NPC's states to everyone but its runner: those a player's game can have no copy of near them only twice a second
	// (FarNpcs.h). The host's own game gets them all: they are not uploaded.
	void ServerRun::relayActorStates(const Player& a_runner, const std::vector<Protocol::ActorState>& a_states, Clock::time_point a_now)
	{
		const auto everyone = Protocol::Encode(a_states, Protocol::MessageType::kActorStatesRelay);
		const auto always = [&](std::uint32_t a_ref) {
			if (!a_runner.hasState || companionBook.HolderOf(a_ref)) {
				return true;
			}
			const auto owner = actorOwners.find(a_ref);
			return (owner != actorOwners.end() && owner->second.reason == Protocol::ClaimReason::kCompanion) ||
			       std::ranges::any_of(players, [&](const auto& a_entry) { return a_entry.second.ride && a_entry.second.ride->vehicle == a_ref; });
		};
		farNpcs.Heard(a_runner.id, a_states, a_now);
		std::exception_ptr failed;  // one it can't be sent to keeps it from nobody else
		for (const auto& [key, other] : players) {
			if (key == a_runner.key || !other.welcomed) {
				continue;
			}
			try {
				if (other.local) {
					send(key, everyone, false);
					continue;
				}
				const auto now = farNpcs.Now(key, placeOf(other), a_runner.id, a_states, always);
				if (now.size() == a_states.size()) {
					send(key, everyone, false);
				} else if (!now.empty()) {
					send(key, Protocol::Encode(now, Protocol::MessageType::kActorStatesRelay), false);
				}
			} catch (...) {
				failed = std::current_exception();
			}
		}
		if (failed) {
			std::rethrow_exception(failed);
		}
	}

	// The states held back from one player that are due, or are of NPCs near where they are now (each tick).
	void ServerRun::sendFarNpcs(const Player& a_to, Clock::time_point a_now)
	{
		const auto due = farNpcs.Due(a_to.key, placeOf(a_to), a_to.stateDirty, a_now, [&](std::uint32_t a_ref, std::uint32_t a_runner) {
			const auto owner = actorOwners.find(a_ref);
			return owner != actorOwners.end() && owner->second.playerId == a_runner;
		});
		for (std::size_t first = 0; first < due.size(); first += Protocol::MAX_ACTORS_PER_PACKET) {
			const auto begin = due.begin() + static_cast<std::ptrdiff_t>(first);
			const auto end = due.begin() + static_cast<std::ptrdiff_t>((std::min)(first + Protocol::MAX_ACTORS_PER_PACKET, due.size()));
			send(a_to.key, Protocol::Encode(std::vector<Protocol::ActorState>{ begin, end }, Protocol::MessageType::kActorStatesRelay), false);
		}
	}
}
