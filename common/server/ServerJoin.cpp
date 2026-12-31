#include "server/ServerRun.h"

// Coming in and going: the challenge, the hello, the welcome, and what a player who leaves lets go of.

namespace ServerParts
{
	// The session's load order, for the player's game to compare with its own (Protocol::LoadOrder). None before
	// anyone set it.
	void ServerRun::sendLoadOrder(Player& a_player, Clock::time_point a_now)
	{
		if (sessionPlugins.empty()) {
			return;
		}
		a_player.loadOrderSent = a_now;
		send(a_player.key, Protocol::Encode(Protocol::LoadOrder{ sessionPlugins, options.ignoredPlugins }), true);
	}

	// The player is gone: the others are told, the NPCs they ran are free for someone else, and the hits sent to their
	// game are answered for it. Each part has a guard of its own: what they held is free whatever becomes of the parts before it.
	void ServerRun::leave(const Player& a_player)
	{
		step("telling of a player who left", [&] {
			if (a_player.welcomed) {
				log(std::format("[tla] s leave player={}", a_player.id));  // the TLA+ check of a run (tlaDrop below)
				if (const auto member = members.find(a_player.helloId); member != members.end()) {
					member->second.lastSeen = Clock::now();
				}
				log(std::format("server: player {} left", a_player.id));
				stories.Left(a_player.id);
				if (options.hostIdentity == 0 && std::ranges::none_of(players, [&](const auto& p) { return p.second.welcomed && p.first != a_player.key; })) {
					stories.Emptied();
				}
				if (a_player.placing) {
					broadcast(Protocol::Encode(Protocol::Placing{ .playerId = a_player.id, .sequence = a_player.placingSequence.value_or(0) + 1 }), true, a_player.key);
				}
				broadcast(Protocol::Encode(Protocol::PlayerLeft{ a_player.id }), true, a_player.key);
			}
		});
		step("the rewards of a player who left", [&] {
			if (a_player.welcomed) {
				// The rewards sent to them just before may have gone down a dead link: their next welcome sends them again.
				if (const auto unsure = rewardLedger.Left(RewardBook::Who(a_player.helloId, a_player.id), Clock::now()); unsure != 0) {
					log(std::format("server: player {} left within {} s of being sent {} reward(s): sent again when they come back", a_player.id,
						RewardBook::UNSURE_SEND.count(), unsure));
				}
			}
		});
		step("playing together with a player who left", [&] {
			if (a_player.welcomed) {
				endTogether(a_player, a_player.key);
			}
		});
		step("the NPCs of a player who left", [&] {
			releaseAll(a_player.id);
		});
		step("the companions of a player who left", [&] {
			// Their companions are held for a rejoin under the identity they said hello with (the game's, kept through a
			// crash), then free (CompanionBook::HOLD; the tick frees them).
			std::vector<CompanionBook::Change> changes;
			companionBook.Leave(a_player.id, Clock::now(), changes);
			tellCompanions(changes, a_player.key);
		});
		step("the slow motion of a player who left", [&] {
			if (timeScales.Leave(a_player.id)) {
				// The others' games drop their row (a friend gone in VATS ends the group's slow motion).
				broadcast(Protocol::Encode(timeScales.Table(groupVatsSpeed)), true, a_player.key);
			}
		});
		step("the radio of a player who left", [&] {
			// A radio station they led goes to the next who listens.
			std::vector<RadioBook::Word> words;
			radio.Left(a_player.id, words);
			tellRadio(words);
			if (const auto off = pipBoys.Left(a_player.id)) {
				broadcast(Protocol::Encode(*off, Protocol::MessageType::kRadio), true, a_player.key);
			}
			if (const auto off = tapes.Left(a_player.id)) {
				broadcast(Protocol::Encode(*off, Protocol::MessageType::kRadio), true, a_player.key);
			}
		});
		step("the damage sent to a player who left", [&] {
			answerRoutedTo(a_player.id);
		});
		step("the bug reports of a player who left", [&] {
			// Their part in a bug report others send their logs for is over (their own ask, or their report's turn).
			std::vector<ReportBook::Word> words;
			reports.Left(a_player.id, Clock::now(), words);
			for (const auto& word : words) {
				for (const auto& [key, other] : players) {
					if (key != a_player.key && other.welcomed && other.id == word.to) {
						send(key, Protocol::Encode(word.answer), true);
					}
				}
			}
		});
		// The host's game: what it said of settlements, and its attacks, go with it. The others forget them all (their
		// mirrors of its attacks end, defused); its game says again when it is back.
		step("the settlements of a host who left", [&] {
			if (a_player.local && a_player.welcomed) {
				attackBook.Clear();
				broadcast(Protocol::Encode(Protocol::SettlementOwner{ 0, false }, Protocol::MessageType::kSettlementOwner), true, a_player.key);
				// ... and what it was asked: what waited waits on, what didn't is asked again by the friend's own game.
				waitingBuilds.HostGone();
				askedLive.clear();
				// ... and its settlements' figures: the others' workshop bars show their own again.
				if (benchNumbers.Clear()) {
					broadcast(Protocol::Encode(Protocol::BenchNumbers{}, Protocol::MessageType::kBenchNumbers), true, a_player.key);
				}
				// ... and its settlements' settlers: the others offer Command on their own save's settlers alone again.
				if (settlerRoster.Clear()) {
					broadcast(Protocol::Encode(Protocol::BenchSettlers{}, Protocol::MessageType::kSettlers), true, a_player.key);
				}
				// ... and who its settlers are, with their jobs.
				if (settlerJobs.Clear()) {
					broadcast(Protocol::Encode(Protocol::SettlerJobs{}, Protocol::MessageType::kSettlerJobs), true, a_player.key);
				}
				// ... and which of its pieces have a settler.
				if (takenPieces.Clear()) {
					broadcast(Protocol::Encode(Protocol::TakenPieces{}, Protocol::MessageType::kTakenPieces), true, a_player.key);
				}
				// ... and what its quests' aliases hold.
				if (aliasPieces.Clear()) {
					broadcast(Protocol::Encode(Protocol::AliasPiece{}), true, a_player.key);
				}
				// ... and its settlements: the others' caravan menus list their own again.
				if (hostSettlements.Clear()) {
					broadcast(Protocol::Encode(Protocol::HostSettlements{}, Protocol::MessageType::kHostSettlements), true, a_player.key);
				}
			}
		});
		// (The settlements they run stay named theirs, and their pieces stand, until somebody else is to run them.)
		step("the settlements of a player who left", [&] { settlementRunners.Left(a_player.id); });
		step("the raids of a player who left", [&] { sayRaids(a_player, {}); });  // who died in them stays known
		// Their loans end: a frame lent to them, and one of theirs lent out (its spawn went with releaseAll).
		step("the frames of a player who left", [&] {
			endLoans([&](const Protocol::FrameLending& a_loan) { return a_loan.borrowerId == a_player.id || a_loan.ownerId == a_player.id; });
			// Friends' suits wait for the host's word (judgeFrameUses): with the host's game gone, for nobody's.
			judgeFrameUses(a_player.key);
		});
		// Offers of loose drops they never confirmed go: their game gives those items back as it leaves. Their gifts' offers
		// wait for their next record (common/DropStore.h).
		step("the offers of a player who left", [&] {
			drops.DropOffers(a_player.id);
		});
		// An average of the players here is one without them now.
		step("the session's level", [&] {
			if (a_player.welcomed) {
				updateSessionLevel(a_player.key);
			}
		});
		step("the objects a player who left moved", [&] {
			objectMovers.Leave(a_player.id);
		});
		// They view no storage now, and what their game keeps closes to friends until it lists it again.
		step("the supply lines a player who left kept", [&] {
			forgetLinks(a_player);
		});
		step("the storage a player who left viewed or kept", [&] {
			tellViewsClosed(storage.Left(a_player.id));
		});
	}

	// Asks a joiner to answer a nonce (Protocol::Challenge): the answer comes in a hello again.
	void ServerRun::sendChallenge(Player& a_player, Clock::time_point a_now)
	{
		if (!joinKey) {
			joinKey = JoinProof::DeriveKey(password, joinSalt);
		}
		if (!joinKey || !JoinProof::Random(a_player.nonce)) {
			log("server: the password challenge could not be made; a joiner was refused");
			reject(a_player, "The server could not check the password");
			return;
		}
		a_player.challenged = true;
		a_player.challengedAt = a_now;
		send(a_player.key, Protocol::Encode(Protocol::Challenge{ { joinSalt.begin(), joinSalt.end() }, { a_player.nonce.begin(), a_player.nonce.end() } }), true);
	}

	// a_again: a hello on a connection already in the session (their game restarted; see welcome).
	void ServerRun::handleHello(Player& a_player, std::span<const std::uint8_t> a_data, bool a_again)
	{
		const auto hello = Protocol::DecodeHello(a_data);
		if (!hello || hello->magic != Protocol::MAGIC) {
			reject(a_player, "Not an F4Multiplayer client");
			return;
		}
		// The mod versions (common/VersionCheck.h): a joiner of this server's major.minor joins, whatever its patch.
		// The refusal and this server's log (the dedicated one's console too) name both versions, never a number.
		const auto ours = VersionCheck::Format(*VersionCheck::Parse(VersionCheck::OWN));
		if (hello->number != Protocol::HELLO_NUMBER) {
			// A copy at 0.23 or older: its number names its version (src/ModVersions.h), and it is the one to update.
			// Its game shows the refusal's English as it came.
			const auto names = ModVersions::NamesOf(hello->number);
			const std::string theirs = names.empty() ? std::string{ "an older version" } : std::string{ names };
			log(std::format("server: player {} refused: a different mod version (they have F4Multiplayer {}; this server has {})", a_player.id, theirs, ours));
			reject(a_player, VersionCheck::Refusal(false, ours, theirs));
			return;
		}
		if (const auto verdict = VersionCheck::Compare(VersionCheck::OWN, hello->modVersion); verdict == VersionCheck::Verdict::kUnreadable) {
			// Not a version (no build of the mod sends one): neither shown nor logged as it came.
			log(std::format("server: player {} refused: their hello's mod version is not a version", a_player.id));
			reject(a_player, "Not an F4Multiplayer client");
			return;
		} else if (verdict != VersionCheck::Verdict::kJoins) {
			const auto theirs = VersionCheck::Format(*VersionCheck::Parse(hello->modVersion));
			log(std::format("server: player {} refused: a different mod version (they have F4Multiplayer {}; this server has {})", a_player.id, theirs, ours));
			reject(a_player, VersionCheck::Refusal(verdict == VersionCheck::Verdict::kHostOlder, ours, theirs));
			return;
		}
		// The host's own game: the game this server runs in, by its identity, connecting from this machine, with this run's
		// host token in its hello's proof (HostToken: only that game, in this process, holds it). The identity alone isn't
		// enough (it isn't a secret), and nor is the address: a bot or a tunnel to another PC connects from this machine too.
		const bool local = options.hostIdentity != 0 && hello->identity == options.hostIdentity &&
		                   transports[static_cast<std::size_t>(a_player.key >> 32)]->IsLocal(static_cast<PeerId>(a_player.key)) && hasHostToken &&
		                   JoinProof::Equal(hello->proof, hostToken);
		// Another connection from this machine is a joiner by address whose real address is unknown (LOOPBACK_SOURCE).
		if (!local && a_player.source == 0 && a_player.transportId == 0 && transports[static_cast<std::size_t>(a_player.key >> 32)]->IsLocal(static_cast<PeerId>(a_player.key))) {
			a_player.source = LOOPBACK_SOURCE;
		}
		// The host's identity is the host's game's alone: any other hello with it is refused here, before anything is
		// looked up or changed for it (no player ID, no connection dropped, no question to the host).
		if (!local && options.hostIdentity != 0 && hello->identity == options.hostIdentity) {
			log(std::format("server: refused {}: it says it is the host's game, but isn't", describe(a_player.key)));
			reject(a_player, Server::HOST_IDENTITY_REFUSAL);
			return;
		}
		const auto now = Clock::now();
		// Too many wrong passwords from this address lately: nothing else is said to it.
		if (!local && joinGuard.Blocked(a_player.source, now)) {
			reject(a_player, Protocol::REJECT_TOO_MANY);
			return;
		}
		bool inSession = a_again;
		// The host's bans, and the lock, before the password: a banned player isn't told whether theirs is right. The
		// host's own game is never refused for either.
		if (!local) {
			if (const auto ban = bans.Find(a_player.transportId, hello->identity)) {
				log(std::format("server: refused {}: banned ({})", describe(a_player.key), ban->Alias()));
				reject(a_player, Protocol::REJECT_BANNED);
				return;
			}
			if (a_player.source != 0) {
				if (const auto it = std::ranges::find_if(bannedSources, [&](const auto& a_entry) { return a_entry.second == a_player.source; }); it != bannedSources.end()) {
					log(std::format("server: refused {}: banned by address ({})", describe(a_player.key), BanList::AliasOf(it->first)));
					reject(a_player, Protocol::REJECT_BANNED);
					return;
				}
			}
			// Locked: nobody new. Someone who joined during this server run is not new: their game restarted (a hello
			// again, or a new connection while the old one is still here), or it crashed or their connection dropped and
			// they come back. They must come by the Steam account they joined with (a game identity isn't a secret), and
			// not be someone the host kicked or banned, by identity or by account: that is being removed, not dropping out.
			// (Not the saved identities: those hold everyone who ever joined, before a restart too.)
			inSession = inSession || [&] {
				const auto member = hello->identity != 0 ? members.find(hello->identity) : members.end();
				return member != members.end() && member->second.account == a_player.transportId && member->second.source == a_player.source && !removed.contains(hello->identity) &&
				       (a_player.transportId == 0 || !removedAccounts.contains(a_player.transportId));
			}();
			if (locked && !inSession) {
				log(std::format("server: refused {}: the session is locked", describe(a_player.key)));
				reject(a_player, Protocol::REJECT_LOCKED);
				return;
			}
		}
		// The host's own game holds the password: it is never asked for it.
		if (local) {
			a_player.passwordOk = true;
		}
		if (!local && !password.empty() && !a_player.passwordOk) {
			const auto bytes = [](const std::string& a_text) { return std::span<const std::uint8_t>{ reinterpret_cast<const std::uint8_t*>(a_text.data()), a_text.size() }; };
			if (a_player.source == 0 && !hello->password.empty() && hello->proof.empty()) {
				// Steam's own connection is private: the password as typed does for it (the host's own game, the other
				// connection without a source, is never asked).
				if (!JoinProof::Equal(bytes(hello->password), bytes(password))) {
					log(std::format("server: wrong password from {}", describe(a_player.key)));
					reject(a_player, "Wrong password");
					return;
				}
			} else if (hello->proof.empty() || !a_player.challenged) {
				// Over UDP from another machine the password never travels: the joiner answers a nonce instead.
				sendChallenge(a_player, now);
				return;
			} else {
				a_player.challenged = false;  // one answer for each nonce
				// The answer is tied to this connection (its channel binding): one heard or passed on from another fails here.
				const auto binding = transports[static_cast<std::size_t>(a_player.key >> 32)]->ChannelBinding(static_cast<PeerId>(a_player.key));
				const auto expected = joinKey ? JoinProof::Answer(*joinKey, a_player.nonce, binding) : std::nullopt;
				if (!expected || !JoinProof::Equal(*expected, hello->proof)) {
					// An answer made from no password at all is a game joining by address before its player typed the host's
					// password (this refusal is what asks them to): refused, but not a guess, so it makes the address wait no
					// longer. Nor does a game trying again on its own with nothing typed, or another joiner at that address.
					if (!blankKey) {
						blankKey = JoinProof::DeriveKey({}, joinSalt);
					}
					if (const auto blank = blankKey ? JoinProof::Answer(*blankKey, a_player.nonce, binding) : std::nullopt; blank && JoinProof::Equal(*blank, hello->proof)) {
						reject(a_player, "Wrong password");
						return;
					}
					// Logged once a row of them from one address starts, and once it reaches the long wait: not each guess.
					// The wait counts from here: making a key takes a while (JoinProof's cost), which `now` is from before.
					if (const auto count = joinGuard.OnWrongPassword(a_player.source, Clock::now()); count == 1) {
						log(std::format("server: wrong password from {}; that address now waits longer after each wrong one", describe(a_player.key)));
					} else if (count == JoinGuard::MAX_WRONG) {
						log(std::format("server: {} wrong passwords in a row from {}; that address is refused for {} min after each more", count, describe(a_player.key),
							std::chrono::duration_cast<std::chrono::minutes>(JoinGuard::BLOCK).count()));
					}
					reject(a_player, "Wrong password");
					return;
				}
				// The server proves it knows the password too, before anything else is said to them: the joiner takes no
				// welcome (nor a wait) without it. Only now: a stranger who connects gets nothing to try guesses against.
				const auto proof = JoinProof::ServerProof(*joinKey, a_player.nonce, binding);
				if (!proof) {
					reject(a_player, "The server could not check the password");
					return;
				}
				send(a_player.key, Protocol::Encode(Protocol::PasswordProof{ { proof->begin(), proof->end() } }), true);
			}
			joinGuard.OnPasswordOk(a_player.source);
			a_player.passwordOk = true;
		}
		// A returning player's identity is kept for the Steam account that first used it in this session: the same identity
		// from another account is refused here, before anything is looked up or changed for it (the player who has it keeps
		// their connection, nothing is booked). After the password, so a joiner without it only ever hears about the
		// password, never whether the session knows an identity. A join by address has no account to go by
		// (IdentityBinding::Decide).
		if (!local && hello->identity != 0 && a_player.transportId != 0) {
			const auto bound = boundAccounts.find(hello->identity);
			if (IdentityBinding::Decide(identities.contains(hello->identity), bound != boundAccounts.end() ? bound->second : 0,
					IdentityBinding::Hash(accountSalt, a_player.transportId)) == IdentityBinding::Verdict::kRefused) {
				log(std::format("server: refused {}: its game's identity is kept for another Steam account in this session", describe(a_player.key)));
				reject(a_player, Server::ACCOUNT_IDENTITY_REFUSAL);
				return;
			}
		}
		// Everyone in a session has one version of the game (GameCheck.h), and the first in it says which. Before the host is
		// asked about them: they could not join whatever the host answers.
		const auto game = GameCheck::Said(hello->gameVersion);
		if (!game) {
			log(std::format("server: player {} refused: their hello's game version is not a version", a_player.id));
			reject(a_player, "Not an F4Multiplayer client");
			return;
		}
		if (welcomedCount() != 0 && *game != sessionGame) {
			log(std::format("server: player {} refused: a different game version (they have Fallout 4 {}; this session plays {})", a_player.id, *game, sessionGame));
			reject(a_player, GameCheck::Refusal(sessionGame, *game));
			return;
		}
		// A joiner by address waits for the host to let them in: the host's own game has to be there to ask. Anyone who was in
		// this run (and wasn't kicked) is let back in without asking again.
		if (options.approveJoins && !local && a_player.source != 0 && !inSession && !a_player.approved) {
			const bool hostIn = std::ranges::any_of(players, [](const auto& a_entry) { return a_entry.second.welcomed && a_entry.second.local; });
			const auto waiting = std::ranges::count_if(players, [](const auto& a_entry) { return a_entry.second.awaiting; });
			if (!hostIn) {
				reject(a_player, Protocol::REJECT_HOST_NOT_READY);
			} else if (waiting >= static_cast<std::ptrdiff_t>(Protocol::MAX_WAITING_SENT)) {
				reject(a_player, Protocol::REJECT_JOIN_TIMEOUT);  // too many wait already: try again later
			} else {
				a_player.awaiting = true;
				a_player.askId = nextAskId++;
				a_player.askedAt = now;
				a_player.askName = Name::Shown(hello->name, a_player.id);
				a_player.askHello.assign(a_data.begin(), a_data.end());
				send(a_player.key, Protocol::Encode(Protocol::JoinWait{}), true);
				log("server: a joiner by address waits for the host to let them in");
				tellHost(Protocol::HostResult::kNone, Protocol::HostAction::kKick);
			}
			return;
		}
		if (welcomedCount() == 0) {
			// A server in a host's game waits for that game: the first arrival decides the session's load
			// order (and a different one wipes the saved session), so a friend whose Join lands while the
			// host is still at the main menu or loading would decide it for the host.
			if (options.hostIdentity != 0 && !local) {
				reject(a_player, Protocol::REJECT_HOST_NOT_READY);
				return;
			}
			// A saved session keeps the plugin table its form IDs are numbered by (session layouts 32 and 33): it carries on
			// whatever the first arrival's mods and their order, translated to it as anyone's are. One saved before
			// (or a hello without a list, which nothing translates) is the load order its hash names: a different
			// one makes the stored form IDs meaningless, so a fresh session starts. (On a dedicated server, which has
			// no local player, the first arrival decides.) A session saved by an older version, before the texture
			// pack counted, is the same load order's when its hash matches the old way.
			if (sessionContentHash != 0 && (sessionTable.empty() || hello->plugins.empty()) && hello->contentHash != sessionContentHash) {
				if (Protocol::LoadOrderHashBeforeTexturePack(hello->plugins) == sessionContentHash) {
					log("server: the saved session has this load order (hashed as older versions did, without the HD texture pack); it carries on");
				} else {
					log("server: load order changed; starting a new session");
					resetWorld();
				}
			}
			sessionContentHash = hello->contentHash;
			sessionPlugins = hello->plugins;
			if (*game != GameCheck::TESTED) {
				log(std::format("server: this session plays Fallout 4 {}", *game));
			}
			sessionGame = *game;
		} else if (hello->contentHash != sessionContentHash) {
			// The session's list first, whether they are let in or not: their game names every plugin that differs, the
			// host's ignored ones left out where they move no other plugin (the refusal names none). Before the refusal, on
			// the same channel, so it is there by then.
			sendLoadOrder(a_player, Clock::now());
			// Not their name, and they have no player number yet: where they come from (masked) says which
			// joiner it was. A difference only in plugins the host allows to differ (texture packs and the like) is
			// fine as before.
			if (Protocol::SameLoadOrderIgnoring(hello->plugins, sessionPlugins, options.ignoredPlugins)) {
				log(std::format("server: a joiner's load order differs only in ignored plugins ({})", describe(a_player.key)));
			} else if (hello->plugins.empty() || sessionTable.empty()) {
				// Without both lists nothing translates their form IDs (a tool's hello, or a session started by one).
				reject(a_player, Protocol::LoadOrderDifference(hello->plugins, sessionPlugins, options.ignoredPlugins));
				return;
			} else {
				// Since protocol 36 any other mods, in any order: their game translates by plugin name (FormIds.h), and
				// what comes from a plugin a game lacks is skipped there. Their game says which plugins differ.
				log(std::format("server: a joiner's load order differs ({}); their form IDs are translated by plugin name", describe(a_player.key)));
			}
		}

		// Someone coming back gets their old ID. If their old connection is still here, their game
		// restarted before it timed out: that one is stale, so it goes.
		bool returning = false;
		bool newIdentity = false;
		if (hello->identity != 0) {
			if (const auto known = identities.find(hello->identity); known != identities.end()) {
				const auto stale = std::ranges::find_if(players, [&](const auto& a_entry) {
					return a_entry.first != a_player.key && a_entry.second.welcomed && a_entry.second.id == known->second;
				});
				if (stale != players.end()) {
					log(std::format("server: dropping the old connection of player {} ({})", stale->second.id, describe(stale->first)));
					leave(stale->second);
					disconnect(stale->second);
					unbindBudget(stale->second);
					settle(stale->second);
					players.erase(stale);
				}
				a_player.id = known->second;
				returning = true;
			} else {
				newIdentity = identities.size() < MAX_IDENTITIES;
			}
		}
		// (After dropping a stale connection: it doesn't take up a place.)
		if (welcomedCount() >= options.maxPlayers) {
			reject(a_player, "Server is full");
			return;
		}
		// Only now: someone turned away for a full server was never in the session, which a locked one goes by.
		if (newIdentity) {
			identities[hello->identity] = a_player.id;
			touched();
		}
		// Over Steam, a new identity (or one the session has kept unbound: first used by address, or saved before accounts
		// were kept) is bound to this account from now on. The host's own game, and a join by address, has none.
		if ((newIdentity || returning) && a_player.transportId != 0 && !local) {
			if (boundAccounts.try_emplace(hello->identity, IdentityBinding::Hash(accountSalt, a_player.transportId)).second) {
				touched();
			}
		}
		removed.erase(hello->identity);
		removedAccounts.erase(a_player.transportId);
		if (hello->identity != 0) {
			if (!members.contains(hello->identity) && members.size() >= MAX_IDENTITIES) {
				// Full: the member gone longest makes room (one in the session now is never the one).
				auto oldest = members.end();
				for (auto it = members.begin(); it != members.end(); ++it) {
					const bool here = std::ranges::any_of(players, [&](const auto& a_entry) { return a_entry.second.welcomed && a_entry.second.helloId == it->first; });
					if (!here && (oldest == members.end() || it->second.lastSeen < oldest->second.lastSeen)) {
						oldest = it;
					}
				}
				if (oldest != members.end()) {
					members.erase(oldest);
				}
			}
			members[hello->identity] = { a_player.transportId, a_player.source, Clock::now() };
		}

		// Every letter of every script stays (a Cyrillic or CJK character name); what can't be shown goes (common/Name.h).
		a_player.name = Name::Shown(hello->name, a_player.id);
		a_player.appearance = hello->appearance;
		// The session's plugin table: their plugins it lacks get places after the rest of their kind (an ID it gave
		// stays what it was), and the players already in hear the new table on the reliable channel, ahead of anything
		// numbered by it. Then the newcomer's, before the welcome. Their hello's one form ID, sent before they knew
		// the table, is translated here.
		// A joiner other than the host's game adds at most MAX_PLUGINS_ADDED to a table that has plugins already.
		const auto addable = local || sessionTable.empty() ? Protocol::MAX_PLUGINS : MAX_PLUGINS_ADDED;
		if (const auto added = FormIds::Extend(sessionTable, hello->plugins, addable); added != 0) {
			if (added == addable && addable == MAX_PLUGINS_ADDED) {
				log(std::format("server: player {} brought {} new plugins, as many as a joiner may add: any more are left out of the session's table", a_player.id, MAX_PLUGINS_ADDED));
			}
			++sessionTableVersion;
			touched();
			log(std::format("server: the session's plugin table has {} plugins ({} new)", FormIds::Table::Of(sessionTable).Size(), added));
			if (welcomedCount() != 0) {
				broadcast(Protocol::Encode(Protocol::PluginTable{ sessionTable }), true, a_player.key);
			}
		}
		if (!sessionTable.empty()) {
			send(a_player.key, Protocol::Encode(Protocol::PluginTable{ sessionTable }), true);
			if (!hello->plugins.empty()) {
				a_player.appearance = FormIds::Mapper(hello->plugins, sessionTable).ToSession(hello->appearance).value_or(0);
			}
		}
		a_player.welcomed = true;
		a_player.framesToldFor.reset();  // its game tells its suits anew (handleFrameUses)
		a_player.frameUses.reset();
		settle(a_player);
		a_player.local = local;
		if (local) {
			hostsPlayerId = a_player.id;
		}
		a_player.plugins = hello->plugins;
		a_player.numbering.reset();  // made again for these plugins
		a_player.dropListAt.reset();
		a_player.helloId = hello->identity;
		a_player.worldAskedAt = Clock::now();
		// Their game's world is its save's now: what it keeps is closed to friends until it lists it again, and what it does
		// at storage others keep waits for its settle (handleStorageSettle).
		forgetLinks(a_player);
		tellViewsClosed(storage.Stale(a_player.id));
		closeOwnViews(a_player);
		a_player.worldAsked = 1;
		a_player.storageSettled = !options.rules.KeepsStorage();
		a_player.leavingAt.reset();
		a_player.goodbyeSaid = false;
		a_player.goodbyeHeard = false;
		if (local) {
			// The host's world may be an older save's: what their player did since is undone in the shares, and what it has of the
			// pile's changes it says again.
			pile.HostLoaded(hello->world.sessionId == sessionId ? hello->world.containerFrom : 0, containerChanges);
			pileDone = 0;
			pileWaiting.clear();
		}
		// The host's own game's id (the game this server runs in, welcomed first; none on a dedicated server): whose game the
		// shared workshop asks, and whose pieces it wires.
		std::uint32_t hostId = local ? a_player.id : 0;
		for (const auto& [key, other] : players) {
			if (hostId == 0 && other.welcomed && other.local) {
				hostId = other.id;
			}
		}
		send(a_player.key, Protocol::Encode(Protocol::Welcome{ a_player.id, sessionId, options.friendlyFire, options.sharedStory, options.rules.Clamped(), hostId, wentBack, wentBackBeyond }), true);
		// The level and legendary chance the session's NPCs are rolled at, before any of them (none with the rule "own").
		{
			const auto rules = options.rules.Clamped();
			send(a_player.key,
				Protocol::Encode(Protocol::SessionWorld{ rules.npcLevel == Protocol::NpcLevelRule::kOwn ? std::uint16_t{ 0 } : sessionLevel,
					rules.legendary == Protocol::LegendaryRule::kOwn ? std::uint16_t{ 0 } : sessionLegendary }),
				true);
		}
		// Whose game runs the friends' settlements, ahead of what is built there: their own pieces there make room for it.
		// And the raids underway, before their game hears of any death: it guards its own settlers from them.
		if (options.rules.sharedWorkshop || !raidBook.Raids().empty()) {
			send(a_player.key, Protocol::Encode(runnersAndRaids()), true);
		}
		if (options.rules.sharedWorkshop) {
			for (const auto& cleared : clearedPieces.Messages()) {
				send(a_player.key, Protocol::Encode(cleared, Protocol::MessageType::kClearedPieces), true);
			}
		}
		// Whose game keeps each storage container, ahead of the world state: their game judges its changes there by it.
		if (options.rules.KeepsStorage()) {
			sendStorageOwners(storage.Owners(), a_player.key);
			for (const auto& [bench, links] : benchLinks) {
				send(a_player.key, Protocol::Encode(Protocol::BenchLinks{ bench, links }, Protocol::MessageType::kBenchLinks), true);
			}
		}
		// Which of them aren't everybody's: what their player may not use stays shut from the start.
		welcomeAccess(a_player);
		// The host's plan of quest mods' stories ahead of the world state, whose stages of them it says how to set.
		if (!stories.Whole()) {
			storyStagesTold.clear();  // they get the stages before the plan, and have to be told again once it is whole
			storyPicksTold.clear();
		}
		for (const auto& quest : stories.ForJoiner()) {
			send(a_player.key, Protocol::Encode(quest, Protocol::MessageType::kStoryPlan), true);
		}
		// Before the stages: a quest starts with them. Before the plan is whole nobody can say which version of the mod they are of.
		for (const auto& picks : stories.AllPicks()) {
			if (stories.Whole() && stories.Find(picks.quest)) {
				send(a_player.key, Protocol::Encode(picks, Protocol::MessageType::kStoryPicks), true);
			}
		}
		// ... and the stages the doers' scripts haven't moved them for yet: this player waits with those as the others do.
		for (const auto& open : stories.Open()) {
			send(a_player.key, Protocol::Encode(open, Protocol::MessageType::kStoryMove), true);
		}
		giveWorldState(a_player, hello->world.sessionId == sessionId ? hello->world.containerFrom : 0);

		for (auto& [key, other] : players) {
			if (!other.welcomed || key == a_player.key) {
				continue;
			}
			send(a_player.key, Protocol::Encode(Protocol::PlayerJoined{ other.id, other.name, other.appearance }), true);
			send(key, Protocol::Encode(Protocol::PlayerJoined{ a_player.id, a_player.name, a_player.appearance }), true);
			// Their last report, even one with nothing on: without one, the newcomer's stand-in of them stays in the
			// settler's own outfit (StandInGear dresses only from a report) while everyone else's is undressed.
			if (other.equipmentReported) {
				send(a_player.key, Protocol::Encode(Protocol::Equipment{ other.id, other.equipment, other.equipmentMods }, Protocol::MessageType::kPlayerEquipment), true);
			}
			// Before their status and the rest that has their stand-in placed: it is in these from the start.
			if (other.factions) {
				send(a_player.key, Protocol::Encode(*other.factions), true);
			}
			if (other.face) {
				send(a_player.key, Protocol::Encode(*other.face, Protocol::MessageType::kPlayerFace), true);
			}
			if (other.status) {
				send(a_player.key, Protocol::Encode(*other.status, Protocol::MessageType::kPlayerStatus), true);
			}
			if (other.ride) {
				send(a_player.key, Protocol::Encode(*other.ride, Protocol::MessageType::kPlayerRide), true);  // on a vertibird: in its seat from the start
			}
			if (other.sneaks) {
				send(a_player.key, Protocol::Encode(Protocol::Sneak{ Protocol::Sneak::kSelf, other.id, *other.sneaks, {} }), true);
			}
			// Let the newcomer see players who are standing still right away.
			other.stateDirty = other.hasState;
		}

		// Whether they may build at the host's settlements; the host's game, as it joins, hears it of everyone here.
		tellBuildRight(a_player);
		if (a_player.local) {
			for (const auto& [key, other] : players) {
				if (other.welcomed && !other.kicked && key != a_player.key) {
					send(a_player.key, Protocol::Encode(Protocol::BuildRight{ other.id, mayBuild(other), chosenBuilder(other) }), true);
				}
			}
		}

		// The choices made at quest terminals lately, each as its maker's (TerminalRow): none set once, none stale, none of
		// a player who left.
		for (std::uint8_t row = 0; row < Protocol::TERMINAL_ROWS; ++row) {
			const auto& choice = terminalChoices[row];
			if (!choice || Protocol::TERMINAL_VALUES[row].once || Clock::now() - choice->at > TERMINAL_CHOICE_LIFE) {
				continue;
			}
			const bool makerHere = std::ranges::any_of(players, [&](const auto& a_entry) { return a_entry.second.welcomed && a_entry.second.id == choice->playerId; });
			if (makerHere && choice->playerId != a_player.id) {
				const auto age = std::chrono::duration_cast<std::chrono::seconds>(Clock::now() - choice->at).count();
				send(a_player.key, Protocol::Encode(Protocol::TerminalChoice{ choice->playerId, row, choice->value, static_cast<std::uint16_t>(std::clamp<long long>(age, 0, 0xFFFF)) }, Protocol::MessageType::kTerminalChoice), true);
			}
		}
		// The NPCs other games made at runtime and share now: the newcomer places its copies, before it hears who runs them.
		// In the order they were granted: the newcomer numbers them as they come, and two of a friend's encounter runs
		// must come in the order every other game had them (a third run between them waits on it: Encounters::Book::Kept).
		std::erase_if(spawnOrder, [&](const auto& a_entry) { return !spawns.contains(a_entry.first); });
		std::vector<const Protocol::Spawn*> held;
		held.reserve(spawns.size());
		for (const auto& [ref, spawn] : spawns) {
			if (spawn.playerId != a_player.id) {
				held.push_back(&spawn);
			}
		}
		const auto orderOf = [&](const Protocol::Spawn* a_spawn) {
			const auto it = spawnOrder.find(a_spawn->refId);
			return it != spawnOrder.end() ? it->second : 0;
		};
		std::ranges::sort(held, [&](const Protocol::Spawn* a_l, const Protocol::Spawn* a_r) { return orderOf(a_l) < orderOf(a_r); });
		for (const auto* spawn : held) {
			send(a_player.key, Protocol::Encode(*spawn, Protocol::MessageType::kSpawned), true);
		}
		// ... and the pieces on the frames among them (0.33.0), after their spawns, so the newcomer's copies show the suits,
		// and on the frames a plugin placed (0.46.0).
		forgetFrameKits();
		for (const auto& [ref, kit] : frameKits) {
			if (kit.playerId != a_player.id) {
				send(a_player.key, Protocol::Encode(kit, Protocol::MessageType::kFrameKit), true);
			}
		}
		// ... and where NPCs left frames no player ever used. The host's game hears them too: it saw them, before a restart maybe.
		for (const auto& one : frameUses.AllLeft()) {
			send(a_player.key, Protocol::Encode(Protocol::FrameKit{ .spawnId = one.frame, .base = one.base, .left = one.at }, Protocol::MessageType::kFrameKit), true);
		}
		// ... and the frames of those lent out now: the newcomer hides its copy of each while its borrower wears it.
		for (const auto& [ref, loan] : loans) {
			if (loan.granted) {
				send(a_player.key, Protocol::Encode(loan.lending, Protocol::MessageType::kFrameLent), true);
			}
		}
		std::vector<Protocol::ActorOwner> owners;
		for (const auto& [ref, owner] : actorOwners) {
			owners.push_back({ ref, owner.playerId });
		}
		sendOwners(owners, a_player.key);
		// ... and whose companion each NPC is (protocol 65): one held for this identity (their game crashed, or dropped, and
		// is back) is theirs again under their new id, which everyone hears; the newcomer gets the whole list.
		{
			std::vector<CompanionBook::Change> changes;
			companionBook.Rejoin(a_player.helloId, a_player.id, changes);
			tellCompanions(changes, a_player.key);
			for (const auto& entry : companionBook.All()) {
				send(a_player.key, Protocol::Encode(entry), true);
			}
		}
		// ... and what the host's game said of settlements, then its attacks going on (a friend's game mirrors them).
		if (!a_player.local) {
			for (const auto& owner : attackBook.Owners(Clock::now())) {
				send(a_player.key, Protocol::Encode(owner, Protocol::MessageType::kSettlementOwner), true);
			}
			for (const auto& attack : attackBook.Live()) {
				send(a_player.key, Protocol::Encode(attack, Protocol::MessageType::kSettlementAttack), true);
			}
			// ... and what the host's settlements' workshop bars show.
			for (const auto& figures : benchNumbers.All()) {
				send(a_player.key, Protocol::Encode(figures, Protocol::MessageType::kBenchNumbers), true);
			}
			// ... and the settlers it has loaded at each of them (a friend's workshop mode offers Command on those).
			for (const auto& list : settlerRoster.All()) {
				send(a_player.key, Protocol::Encode(list, Protocol::MessageType::kSettlers), true);
			}
			// ... and all of its settlers, loaded or not, with their jobs (a friend's workshop card and an NPC's talk go by them).
			for (const auto& list : settlerJobs.All()) {
				send(a_player.key, Protocol::Encode(list, Protocol::MessageType::kSettlerJobs), true);
			}
			// ... and which of its pieces have a settler (a friend's workshop card warns of the others alone).
			for (const auto& list : takenPieces.All()) {
				send(a_player.key, Protocol::Encode(list, Protocol::MessageType::kTakenPieces), true);
			}
			// ... and which built pieces its shared quests' aliases hold (a friend's game puts its copies in).
			for (const auto& piece : aliasPieces.All()) {
				send(a_player.key, Protocol::Encode(piece), true);
			}
			// ... and every settlement it owns, with its Local Leader rank (a friend's caravan menu lists those there).
			if (!hostSettlements.Owned().empty()) {
				send(a_player.key, Protocol::Encode(hostSettlements.Message(), Protocol::MessageType::kHostSettlements), true);
			}
		}
		// ... who is in VATS and how fast each game runs, with the host's group VATS speed (always: a joiner learns the
		// speed before anyone is in VATS, so its own VATS is slowed at once).
		send(a_player.key, Protocol::Encode(timeScales.Table(groupVatsSpeed)), true);
		// ... which radio stations somebody leads and what plays there, so a radio switched on follows from its first moment.
		for (const auto& tuned : options.sharedRadio ? pipBoys.All() : std::vector<Protocol::RadioState>{}) {
			send(a_player.key, Protocol::Encode(tuned, Protocol::MessageType::kRadio), true);
		}
		for (const auto& tape : options.sharedRadio ? tapes.All(Clock::now()) : std::vector<Protocol::RadioState>{}) {
			send(a_player.key, Protocol::Encode(tape, Protocol::MessageType::kRadio), true);
		}
		for (const auto station : radio.All()) {
			send(a_player.key, Protocol::Encode(radio.For(station, a_player.id, Clock::now()), Protocol::MessageType::kRadio), true);
		}
		// ... and the shared quest rewards others turned in this run that this player's game hasn't had (away or not yet
		// here then): once each, by the identity they said hello with (RewardBook::Ledger).
		for (const auto* entry : rewardLedger.Owed(RewardBook::Who(a_player.helloId, a_player.id), Clock::now())) {
			if (entry->giver == RewardBook::Who(a_player.helloId, a_player.id)) {
				continue;
			}
			const auto& reward = entry->reward;
			send(a_player.key, Protocol::Encode(Protocol::QuestReward{ entry->id, entry->playerId, reward.kind, reward.quest, reward.source, reward.xp, reward.items, rewardLedger.Run() },
				Protocol::MessageType::kQuestReward), true);
			log(std::format("server: player {} is sent reward {} ({:08X} {} {}), turned in while they were away", a_player.id, entry->id, reward.quest,
				reward.kind == Protocol::RewardKind::kLine ? "line" : "stage", reward.source));
		}
		// ... and what those NPCs are wearing, as their owners reported it.
		for (const auto& [ref, worn] : npcEquipment) {
			if (const auto owner = actorOwners.find(ref); owner != actorOwners.end()) {
				auto told = worn;
				told.playerId = owner->second.playerId;
				npcBuilds.Tell(told);
				send(a_player.key, Protocol::Encode(told, Protocol::MessageType::kNpcEquipment), true);
			}
		}
		// ... and the furniture those NPCs sit in.
		for (const auto& [ref, seat] : npcSeats.All()) {
			if (const auto owner = actorOwners.find(ref); owner != actorOwners.end()) {
				send(a_player.key, Protocol::Encode(Protocol::NpcSeat{ owner->second.playerId, ref, seat }, Protocol::MessageType::kNpcSeat), true);
			}
		}
		// ... and the vehicles players drive or left standing.
		for (const auto& [key, other] : players) {
			if (other.welcomed && key != a_player.key && other.ShowsVehicle(Clock::now())) {
				send(a_player.key, Protocol::Encode(*other.vehicle), true);
			}
		}
		// ... and the names players gave NPCs, run now or not.
		for (const auto& [ref, kept] : npcNames.All()) {
			send(a_player.key, Protocol::Encode(Protocol::NpcName{ kept.playerId, ref, false, kept.name }, Protocol::MessageType::kNpcName), true);
		}
		// ... and what every NPC of the session was rolled as, run now or not (protocol 57): their game builds it so when
		// it first meets it (src/game/RollHook.h). How many times each died first (a roll's seed takes it), then the rolls,
		// packed: a session's thousands of rolls are a few hundred reliable sends, not one each.
		{
			std::vector<Protocol::RollLife> lives;
			for (const auto& [ref, count] : rollLives) {
				lives.push_back({ ref, count });
				if (lives.size() == Protocol::MAX_ACTORS_PER_PACKET) {
					send(a_player.key, Protocol::Encode(lives), true);
					lives.clear();
				}
			}
			if (!lives.empty()) {
				send(a_player.key, Protocol::Encode(lives), true);
			}
			std::vector<Protocol::NpcIdentity> rolls;
			for (const auto& [ref, identity] : npcIdentities) {
				rolls.push_back(identity);
				if (rolls.size() == Protocol::MAX_IDENTITIES_PER_PACKET) {
					send(a_player.key, Protocol::Encode(rolls), true);
					rolls.clear();
				}
			}
			if (!rolls.empty()) {
				send(a_player.key, Protocol::Encode(rolls), true);
			}
		}
		sendWorkshop(a_player);
		// What they built, for their game to look for, once their record says whose world it plays (handleDropRecord).
		a_player.characterKnown = false;
		a_player.untagged.clear();
		a_player.ownListOwed = true;

		// Not to the host's own game: its clock is the session's, and a saved time would turn its clock back to
		// when the session was last saved. (A dedicated server has no such game; it restores the saved time.)
		if (worldTime && !a_player.local) {
			send(a_player.key, Protocol::Encode(*worldTime, Protocol::MessageType::kWorldTime), true);
		}

		log(std::format("server: player {} {} from {} ({} online)", a_player.id, returning ? "came back" : "joined", describe(a_player.key),
			welcomedCount()));
		// The host's game: the host controls' state, for its menu.
		if (local) {
			send(a_player.key, Protocol::Encode(hostInfo(Protocol::HostResult::kNone, Protocol::HostAction::kKick)), true);
		}
	}

	void ServerRun::handleLeaving(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!a_player.welcomed || a_player.local || a_player.leavingAt || !Protocol::DecodeLeaving(a_data)) {
			return;
		}
		a_player.leavingAt = Clock::now();
		closeOwnViews(a_player);
	}

	void ServerRun::welcome(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		const bool again = a_player.welcomed;
		if (a_player.welcomed) {
			// Hello again on the same connection: their game restarted before it timed out
			// (Steam keeps one connection per friend). Start over as a new arrival.
			leave(a_player);
			Player fresh;
			fresh.key = a_player.key;
			fresh.id = a_player.id;
			fresh.budgetKey = a_player.budgetKey;  // saying hello again doesn't refill the budgets
			fresh.connectedAt = Clock::now();
			fresh.rate = a_player.rate;
			fresh.transportId = a_player.transportId;
			fresh.source = a_player.source;
			fresh.hostRefusedLogged = a_player.hostRefusedLogged;
			fresh.hostRefused = a_player.hostRefused;
			a_player = std::move(fresh);
		}
		handleHello(a_player, a_data, again);
		if (a_player.welcomed) {
			log(std::format("[tla] s hello player={} again={}", a_player.id, again ? 1 : 0));  // the TLA+ check of a run (tlaDrop below)
		}
	}
}
