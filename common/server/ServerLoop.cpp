#include "server/ServerRun.h"

// The server's thread: each message to its handler (handlePacket), and what is done by time (Run).

namespace ServerParts
{
	void ServerRun::handlePacket(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		using Protocol::MessageType;
		// On its way out (refused, kicked or banned): nothing more of theirs is taken.
		if (a_player.kicked) {
			return;
		}
		const auto type = Protocol::PeekType(a_data).value_or(MessageType{});
		// Not in the session yet: only a hello is read (common/WelcomeGate.h). The rest is dropped unread; a count of what a
		// game wouldn't send then is logged once a minute at most.
		if (!a_player.welcomed && !WelcomeGate::ServerReads(type)) {
			if (!WelcomeGate::ServerExpects(type)) {
				++unwelcomed;
				if (const auto now = Clock::now(); now - unwelcomedLogged >= std::chrono::minutes(1)) {
					log(std::format("server: messages dropped unread from connections not in the session yet: {}", std::exchange(unwelcomed, 0)));
					unwelcomedLogged = now;
				}
			}
			return;
		}
		switch (type) {
		case MessageType::kHello:
			a_player.containersHeard = 0;
			if (a_player.welcomed) {
				endTogether(a_player, 0);  // its game restarted, also when its hello waits below
			}
			// Waiting for the host's answer: their hello is kept, and says no more.
			if (a_player.awaiting) {
				break;
			}
			// Every hello brings a world state and the rest of a welcome. A game saying hello again and again
			// (rejoining in a loop) gets that no more often than its budget has world states: the latest
			// hello waits until it refills (the tick). When the transport can't name them (UDP), the budget is the
			// one kept for the identity their game says hello with, from their first hello on this connection
			// (a new connection doesn't come with a fresh one; saying hello again under another identity
			// doesn't renew it).
			if (a_player.budgetKey.first == BudgetKind::kConnection) {
				if (const auto hello = Protocol::DecodeHello(a_data); hello && hello->identity != 0) {
					bindBudget(a_player, { BudgetKind::kHello, hello->identity });
				}
			}
			if (!a_player.waitingHello.empty() || !worldStateReady(a_player)) {
				if (a_player.welcomed) {
					a_player.worldStale = true;  // its game restarted and has its own save's world now (see handleClaims)
					a_player.worldAskedAt = Clock::now();
					a_player.storageSettled = !options.rules.KeepsStorage();  // and settles again once its hello is answered
				}
				if (a_player.waitingHello.empty()) {
					log(std::format("server: {} says hello too often; answering when their budget refills", describe(a_player.key)));
				}
				a_player.waitingHello.assign(a_data.begin(), a_data.end());
				break;
			}
			welcome(a_player, a_data);
			break;
		case MessageType::kPlayerState:
			handleState(a_player, a_data);
			break;
		case MessageType::kReportDeath:
			handleDeath(a_player, a_data);
			break;
		case MessageType::kReportHealth:
			handleHealth(a_player, a_data, MessageType::kActorHealth);
			break;
		case MessageType::kReportDamage:
			handleHealth(a_player, a_data, MessageType::kActorDamaged);
			break;
		case MessageType::kReportDamageAnswer:
			handleDamageAnswer(a_player, a_data);
			break;
		case MessageType::kReportContainer:
			++a_player.containersHeard;
			handleContainer(a_player, a_data);
			break;
		case MessageType::kReportStorage:
			handleReportStorage(a_player, a_data);
			break;
		case MessageType::kReleaseStorage:
			handleReleaseStorage(a_player, a_data);
			break;
		case MessageType::kViewStorage:
			handleViewStorage(a_player, a_data);
			break;
		case MessageType::kReportBenchLinks:
			handleBenchLinks(a_player, a_data);
			break;
		case MessageType::kReportStorageShort:
			handleStorageShort(a_player, a_data);
			break;
		case MessageType::kReportOthersTook:
			handleOthersTook(a_player, a_data);
			break;
		case MessageType::kStorageSettle:
			handleStorageSettle(a_player, a_data);
			break;
		case MessageType::kReportStash:
			handleReportStash(a_player, a_data);
			break;
		case MessageType::kNameGear:
			handleNameGear(a_player, a_data);
			break;
		case MessageType::kSetStorageAccess:
			handleSetStorageAccess(a_player, a_data);
			break;
		case MessageType::kReportPileDone:
			handlePileDone(a_player, a_data);
			break;
		case MessageType::kLeaving:
			handleLeaving(a_player, a_data);
			break;
		case MessageType::kGoodbye:
			if (a_player.goodbyeSaid && Protocol::DecodeGoodbye(a_data)) {
				a_player.goodbyeHeard = true;
			}
			break;
		case MessageType::kWorldOrigin:
			handleWorldOrigin(a_player, a_data);
			break;
		case MessageType::kReportPickup:
			handlePickup(a_player, a_data);
			break;
		case MessageType::kReportRefState:
			handleRefState(a_player, a_data);
			break;
		case MessageType::kEquipment:
			handleEquipment(a_player, a_data);
			break;
		case MessageType::kClaimActors:
			handleClaims(a_player, a_data);
			break;
		case MessageType::kReleaseActors:
			handleRelease(a_player, a_data);
			break;
		case MessageType::kReportCompanion:
			handleCompanion(a_player, a_data);
			break;
		case MessageType::kReportSettlementAttack:
			handleSettlementAttack(a_player, a_data);
			break;
		case MessageType::kReportSettlementOwner:
			handleSettlementOwner(a_player, a_data);
			break;
		case MessageType::kReportBenchNumbers:
			handleBenchNumbers(a_player, a_data);
			break;
		case MessageType::kReportSettlers:
			handleSettlers(a_player, a_data);
			break;
		case MessageType::kReportSettlerJobs:
			handleSettlerJobs(a_player, a_data);
			break;
		case MessageType::kReportTakenPieces:
			handleTakenPieces(a_player, a_data);
			break;
		case MessageType::kReportHostSettlements:
			handleHostSettlements(a_player, a_data);
			break;
		case MessageType::kReportOwnSettlements:
			handleOwnSettlements(a_player, a_data);
			break;
		case MessageType::kReportClearedPieces:
			handleClearedPieces(a_player, a_data);
			break;
		case MessageType::kReportTimeScale:
			handleTimeScale(a_player, a_data);
			break;
		case MessageType::kReportNpcEquipment:
			handleNpcEquipment(a_player, a_data);
			break;
		case MessageType::kReportNpcSeat:
			handleNpcSeat(a_player, a_data);
			break;
		case MessageType::kReportNpcName:
			handleNpcName(a_player, a_data);
			break;
		case MessageType::kReportNpcIdentity:
			handleNpcIdentity(a_player, a_data);
			break;
		case MessageType::kReportFace:
			handleFace(a_player, a_data);
			break;
		case MessageType::kReportWorkshopItem:
			handleWorkshopItem(a_player, a_data);
			break;
		case MessageType::kReportWorkshopGone:
			handleWorkshopGone(a_player, a_data);
			break;
		case MessageType::kReportDrop:
		case MessageType::kReportTrade:
			handleReportDrop(a_player, a_data);
			break;
		case MessageType::kClaimDrop:
			handleClaimDrop(a_player, a_data);
			break;
		case MessageType::kDropRecord:
			handleDropRecord(a_player, a_data);
			break;
		case MessageType::kReportWorkshopPower:
			handleWorkshopPower(a_player, a_data);
			break;
		case MessageType::kReportBuiltStates:
			handleBuiltStates(a_player, a_data);
			break;
		case MessageType::kReportMachineMoves:
			handleMachineMoves(a_player, a_data);
			break;
		case MessageType::kReportBuiltAnims:
			handleBuiltAnims(a_player, a_data);
			break;
		case MessageType::kReportWorkshopDamage:
			handleWorkshopDamage(a_player, a_data);
			break;
		case MessageType::kReportRackGear:
			handleRackGear(a_player, a_data);
			break;
		case MessageType::kReportRackWeapons:
			handleRackWeapons(a_player, a_data);
			break;
		case MessageType::kReportWorkshopRequest:
			handleWorkshopRequest(a_player, a_data);
			break;
		case MessageType::kReportWorkshopAnswer:
			handleWorkshopAnswer(a_player, a_data);
			break;
		case MessageType::kReportWorkshopResources:
			handleWorkshopResources(a_player, a_data);
			break;
		case MessageType::kReportTerminalChoice:
			handleTerminalChoice(a_player, a_data);
			break;
		case MessageType::kActorStates:
			handleActorStates(a_player, a_data);
			break;
		case MessageType::kPlayerHit:
			handlePlayerHit(a_player, a_data);
			break;
		case MessageType::kReportStoryPlan:
			handleStoryPlan(a_player, a_data);
			break;
		case MessageType::kStoryOffer:
			handleStoryOffer(a_player, a_data);
			break;
		case MessageType::kReportStoryMove:
			handleStoryMove(a_player, a_data);
			break;
		case MessageType::kRaidGoals:
			handleRaidGoals(a_player, a_data);
			break;
		case MessageType::kAliasPiece:
			handleAliasPiece(a_player, a_data);
			break;
		case MessageType::kAskChoice:
			handleAskChoice(a_player, a_data);
			break;
		case MessageType::kReportStoryPicks:
			handleStoryPicks(a_player, a_data);
			break;
		case MessageType::kReportQuestStage:
			handleQuestStage(a_player, a_data);
			break;
		case MessageType::kReportRadiantStart:
			handleRadiantStart(a_player, a_data);
			break;
		case MessageType::kReportRadiantStage:
			handleRadiantStage(a_player, a_data);
			break;
		case MessageType::kRequestWorldState:
			handleWorldRequest(a_player, a_data);
			break;
		case MessageType::kReportShot:
			handleShot(a_player, a_data);
			break;
		case MessageType::kReportPlayerGrab:
			handlePlayerGrab(a_player, a_data);
			break;
		case MessageType::kReportVitals:
			handleVitals(a_player, a_data);
			break;
		case MessageType::kReportKillMove:
			handleKillMove(a_player, a_data);
			break;
		case MessageType::kReportStatus:
			handleStatus(a_player, a_data);
			break;
		case MessageType::kReportLoading:
			handleLoading(a_player, a_data);
			break;
		case MessageType::kReportRide:
			handleRide(a_player, a_data);
			break;
		case MessageType::kReportTime:
			handleTime(a_player, a_data);
			break;
		case MessageType::kReportRadio:
			handleRadio(a_player, a_data);
			break;
		case MessageType::kPing:
			handlePing(a_player, a_data);
			break;
		case MessageType::kPingWord:
			handlePingWord(a_player, a_data);
			break;
		case MessageType::kSneak:
			handleSneak(a_player, a_data);
			break;
		case MessageType::kPlayerFactions:
			handlePlayerFactions(a_player, a_data);
			break;
		case MessageType::kBossShield:
			handleBossShield(a_player, a_data);
			break;
		case MessageType::kPlacing:
			handlePlacing(a_player, a_data);
			break;
		case MessageType::kVehicle:
			handleVehicle(a_player, a_data);
			break;
		case MessageType::kReportLine:
			handleLine(a_player, a_data);
			break;
		case MessageType::kReportExplosion:
			handleExplosion(a_player, a_data);
			break;
		case MessageType::kReportDestruction:
			handleDestruction(a_player, a_data);
			break;
		case MessageType::kReportTrap:
			handleTrap(a_player, a_data);
			break;
		case MessageType::kReportActivation:
			handleActivation(a_player, a_data);
			break;
		case MessageType::kReportObjectHold:
			handleObjectHold(a_player, a_data);
			break;
		case MessageType::kReportObjectRest:
			handleObjectRest(a_player, a_data);
			break;
		case MessageType::kReportSpawn:
			handleSpawn(a_player, a_data);
			break;
		case MessageType::kReportQuestAliasDeath:
			handleQuestAliasDeath(a_player, a_data);
			break;
		case MessageType::kBorrowFrame:
			handleBorrow(a_player, a_data);
			break;
		case MessageType::kLendFrame:
			handleLend(a_player, a_data);
			break;
		case MessageType::kReportFrameKit:
			handleFrameKit(a_player, a_data);
			break;
		case MessageType::kFrameUsed:
			handleFrameUses(a_player, a_data);
			break;
		case MessageType::kReturnFrame:
			handleReturn(a_player, a_data);
			break;
		case MessageType::kRename:
			handleRename(a_player, a_data);
			break;
		case MessageType::kRequestLoadOrder:
			// A player in the session asks to compare their mods with the host's again. Big: once in a while only.
			if (const auto now = Clock::now(); a_player.welcomed && Protocol::DecodeLoadOrderRequest(a_data) &&
			                                   (a_player.loadOrderSent == Clock::time_point{} || now - a_player.loadOrderSent >= LOAD_ORDER_INTERVAL)) {
				sendLoadOrder(a_player, now);
			}
			break;
		case MessageType::kHostCommand:
			handleHostCommand(a_player, a_data);
			break;
		case MessageType::kSetBuilders:
			handleSetBuilders(a_player, a_data);
			break;
		case MessageType::kRequestHostInfo:
			if (!a_player.welcomed || !Protocol::DecodeHostInfoRequest(a_data)) {
				break;
			}
			if (!a_player.local) {
				refuseNotHost(a_player);
				break;
			}
			++a_player.hostInfoAsks;
			send(a_player.key, Protocol::Encode(hostInfo(Protocol::HostResult::kNone, Protocol::HostAction::kKick)), true);
			break;
		case MessageType::kReportXp:
			handleXp(a_player, a_data);
			break;
		case MessageType::kReportQuestDone:
			handleQuestDone(a_player, a_data);
			break;
		case MessageType::kReportQuestReward:
			handleQuestReward(a_player, a_data);
			break;
		case MessageType::kRevive:
			handleRevive(a_player, a_data);
			break;
		case MessageType::kVoice:
			handleVoice(a_player, a_data);
			break;
		case MessageType::kAskReports:
			handleAskReports(a_player, a_data);
			break;
		case MessageType::kReportAnswer:
			handleReportAnswer(a_player, a_data);
			break;
		case MessageType::kReportPiece:
			handleReportPiece(a_player, a_data);
			break;
		case MessageType::kGroupDown:
			handleGroupDown(a_player, a_data);
			break;
		case MessageType::kReportTogether:
			handleTogether(a_player, a_data);
			break;
		case MessageType::kReportChat:
			handleChat(a_player, a_data);
			break;
		case MessageType::kReportMarkers:
			handleMarkers(a_player, a_data);
			break;
		case MessageType::kHeartbeat:
			// Own budget: players send one a second, and the answer must not wait behind events.
			if (const auto beat = Protocol::DecodeHeartbeat(a_data); beat && a_player.welcomed) {
				a_player.rate.Roll(Clock::now());
				if (++a_player.rate.heartbeats <= 10) {
					send(a_player.key, Protocol::Encode(*beat, Protocol::MessageType::kHeartbeatAck), true);
				}
			}
			break;
		default:
			break;
		}
	}

	// Joins by address (SetDirect): the port opened on this machine's addresses beside the other transports. Each is a
	// transport of its own, so the connections of the others (Steam friends, the host's own game) are never touched.
	void ServerRun::applyDirect()
	{
		std::shared_ptr<DirectRequest> request;
		{
			std::lock_guard lock{ directMutex };
			request = directRequest;
		}
		if (!request || request->done) {
			return;
		}
		// Closes what is open: the players who came in over it go (as a dropped link), every other connection stays.
		const auto closeAll = [&] {
			std::size_t dropped = 0;
			for (const auto slot : directSlots) {
				std::vector<ConnectionKey> keys;
				for (const auto& [key, player] : players) {
					if ((key >> 32) == slot) {
						keys.push_back(key);
					}
				}
				for (const auto key : keys) {
					const auto it = players.find(key);
					leave(it->second);
					settle(it->second);
					unbindBudget(it->second);
					players.erase(it);
					++dropped;
				}
				transports[slot] = std::make_unique<ClosedTransport>();
			}
			directSlots.clear();
			directOpen = false;
			return dropped;
		};
		if (!request->open) {
			const auto dropped = closeAll();
			log(std::format("server: joins by address closed ({} dropped)", dropped));
		} else if (!directSlots.empty()) {
			log("server: joins by address are open already");
		} else {
			for (const auto& ip : request->ips) {
				std::string error;
				auto        transport = EnetServerTransport::Create(options.port, options.Seats() + 8, false, error, ip);
				if (!transport) {
					request->error = std::move(error);
					break;
				}
				// The allowed addresses hold here too (Start said what it left out, and refused a list it can't use).
				transport->SetAllowList(AddressAllowList::Parse(options.allowedAddresses), log);
				// A slot a closed listener left is used again.
				std::size_t slot = 0;
				while (slot < transports.size() && !dynamic_cast<ClosedTransport*>(transports[slot].get())) {
					++slot;
				}
				if (slot == transports.size()) {
					transports.push_back(std::move(transport));
				} else {
					transports[slot] = std::move(transport);
				}
				directSlots.push_back(slot);
			}
			if (request->ips.empty()) {
				request->error = "no network address found";
			}
			if (!request->error.empty()) {
				closeAll();
			} else {
				directOpen = true;
				log(std::format("server: joins by address open on UDP port {} ({} address(es))", options.port, directSlots.size()));
			}
		}
		std::lock_guard lock{ directMutex };
		request->done = true;
		directDone.notify_all();
	}

	// Their game joins again by itself and is given the session's whole world. One for whom that doesn't help is refused.
	void ServerRun::letGo(Player& a_player)
	{
		if (!a_player.kicked) {
			if (lettingGo.size() >= 1024) {
				lettingGo.clear();  // (nobody has that many friends)
			}
			if (a_player.helloId != 0 && lettingGo[a_player.helloId].TooOften(Clock::now())) {
				if (a_player.local) {
					log("server: joining again does not help the host's own game; the server stops");
					broken = true;
					return;
				}
				log(std::format("server: joining again does not help player {}; they are refused", a_player.id));
				if (!step("refusing a player", [&] { reject(a_player, Protocol::REJECT_FAULT); })) {
					step("closing a player's connection", [&] { disconnect(a_player); });
				}
				return;
			}
			log(std::format("server: player {}'s connection is closed, so that their game joins again for the session's world", a_player.id));
			step("closing a player's connection", [&] { disconnect(a_player); });
		}
	}

	void ServerRun::takeMessage(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		std::string what;
		try {
			handlePacket(a_player, a_data);
			return;
		} catch (...) {
			what = PartGuard::What();
		}
		const auto type = Protocol::PeekType(a_data).value_or(Protocol::MessageType{});
		auto&      watch = messageWatches[type];
		if (watch.Failed(Clock::now()).say) {
			log(std::format("server: a message of type {} from player {} could not be taken in ({} so far): {}", static_cast<int>(type), a_player.id, watch.Failures(), what));
		}
		if (!a_player.welcomed) {
			letGo(a_player);
			return;
		}
		switch (PartGuard::ServerLossOf(type)) {
		case PartGuard::Loss::kMustHave:
			letGo(a_player);
			break;
		case PartGuard::Loss::kJoinAgain:
			// Once: some of these their game sends again after joining, and would be let go for again and again.
			if (joinedForLoss.insert(a_player.helloId != 0 ? a_player.helloId : a_player.id).second) {
				letGo(a_player);
			}
			break;
		case PartGuard::Loss::kNothing:
			break;
		}
	}

	void ServerRun::Run()
	{
		Begin();

		auto                        nextTick = Clock::now();
		std::vector<TransportEvent> events;
		while (!stopRequested && !broken) {
			step("opening joins by address", [&] { applyDirect(); });
			for (std::size_t t = 0; t < transports.size(); ++t) {
				events.clear();
				// Only the first transport waits; the rest are checked without blocking.
				step("hearing the connections", [&] { transports[t]->Poll(events, t == 0 ? 2 : 0); }, Need::kSession, t);
				for (auto& event : events) {
					const auto key = MakeKey(t, event.peer);
					switch (event.type) {
					case TransportEvent::Type::kConnect:
						if (!step("a new connection", [&] {
							if (const auto old = players.find(key); old != players.end()) {
								settle(old->second);
								unbindBudget(old->second);
							}
							Player player;
							player.source = transports[t]->Source(event.peer);
							if (!joinGuard.MayConnect(player.source, Clock::now())) {
								// Too many from one address at once or in a minute: turned away before it costs anything.
								transports[t]->Disconnect(event.peer);
								++turnedAway;
								if (const auto when = Clock::now(); when - turnedAwayLogged >= std::chrono::minutes(1)) {
									log(std::format("server: turned away {} connections from addresses that connect too often", std::exchange(turnedAway, 0)));
									turnedAwayLogged = when;
								}
								return;
							}
							player.guardOpen = player.source != 0;
							player.key = key;
							player.id = nextId++;
							player.connectedAt = Clock::now();
							const auto identity = transports[t]->Identity(event.peer);
							player.transportId = identity;
							bindBudget(player, identity ? BudgetKey{ BudgetKind::kTransport, identity } : BudgetKey{ BudgetKind::kConnection, key });
							players.insert_or_assign(key, std::move(player));
						})) {
							step("turning a connection away", [&] { transports[t]->Disconnect(event.peer); });
						}
						break;
					case TransportEvent::Type::kPacket:
						if (const auto it = players.find(key); it != players.end()) {
							takeMessage(it->second, event.data);
						}
						break;
					case TransportEvent::Type::kDisconnect:
						if (const auto it = players.find(key); it != players.end()) {
							// The host's game going: it may be quitting, so what it did is written now.
							if (it->second.local && it->second.welcomed) {
								saveRequested = true;
								step("the saves' copies", [&] { keepCopies(Clock::now()); });  // the copy of a save made just before, whose moment came: none is written once they are gone
							}
							const bool wasAwaiting = it->second.awaiting;
							leave(it->second);
							settle(it->second);
							unbindBudget(it->second);
							players.erase(it);
							if (wasAwaiting) {
								step("the host's list", [&] { tellHost(Protocol::HostResult::kNone, Protocol::HostAction::kKick); });  // one fewer waits
							}
							// The clock belonged to someone who's gone; the next player brings their own.
							if (welcomedCount() == 0) {
								worldTime.reset();
								clockPace.Forget();
							}
						}
						break;
					}
				}
			}

			const auto now = Clock::now();
			if (now < nextTick) {
				continue;
			}
			nextTick = now + TICK_INTERVAL;
			++tick;
			step("the stories", [&] {
				if (const auto maker = stories.Ask(now)) {
					for (const auto& [key, player] : players) {
						if (player.id == *maker && player.welcomed) {
							log(std::format("server: player {}'s game is asked for the plan of quest mods' stories", player.id));
							send(key, Protocol::Encode(Protocol::StoryOffer{}, Protocol::MessageType::kStoryAsk), true);
						}
					}
				}
			});
			step("the story choices", [&] {
				for (const auto& freed : storyChoices.Round(now)) {
					tellChoiceOpen(freed);
				}
			});
			step("companions", [&] {
				// Companions held for players gone CompanionBook::HOLD are free (a second's lateness is nothing to a 5-minute hold).
				std::vector<CompanionBook::Change> freed;
				companionBook.Expire(now, freed);
				tellCompanions(freed, 0);
			});
			step("the radio", [&] {
				// A leader paused past the end of its song leads that station no more.
				std::vector<RadioBook::Word> words;
				radio.Tick(now, words);
				tellRadio(words);
			});
			step("bug reports", [&] {
				// Questions nobody answered lapse, and a sender gone silent loses their turn.
				std::vector<ReportBook::Word> words;
				reports.Tick(now, words);
				sayReports(words);
			});
			step("playing together", [&] {
				// Whoever is down, away or too far from the other is in one no more, whatever else was missed.
				std::vector<TogetherBook::Word> words;
				together.Tick(now, words);
				sayTogether(words, 0);
			});
			step("whose settlement it is", [&] { decideRunners(); });  // (a change may have waited for someone to walk away, or for the host's word)
			step("starting the group again", [&] { startGroupAgain(now); });
			if (now >= waitingNext) {
				step("builds waiting for the host", [&] {
					// What waits for the host's game, asked of it again: one thing at a time at each settlement.
					waitingNext = now + WaitingBuilds::PACE;
					if (const auto host = !waitingBuilds.Entries().empty() && options.rules.sharedWorkshop ? localHost() : nullptr) {
						WaitingBuilds::Out givenUp;
						const auto         requests = waitingBuilds.Next(now, givenUp);
						if (!givenUp.tells.empty() || !givenUp.shown.empty()) {
							log(std::format("server: {} waiting request(s) the host's game never answered are given up", givenUp.tells.size()));
							carryOut(givenUp);
						}
						for (const auto& request : requests) {
							// (Each on its own: one that can't be asked holds up none after it.)
							step("a build waiting for the host", [&] {
								const auto packet = Protocol::Encode(request, Protocol::MessageType::kWorkshopRequest);
								// What its game lacks the plugin of by now it would never see: refused for good, as when it was asked.
								const auto numbering = numberingOf(*host);
								if (numbering && FormTranslate::Translate(packet, *numbering, FormTranslate::Way::kToLocal).kind == FormTranslate::Result::Kind::kDropped) {
									WaitingBuilds::Out out;
									waitingBuilds.Answered(request.seq, Protocol::WorkshopAnswer::Why::kNoSuchForm, 0, false, now, out);
									carryOut(out);
									return;
								}
								send(host->key, packet, true);
							});
						}
					}
				});
			}
			step("the settlements' attacks", [&] {
				if (const auto dropped = attackBook.Expire(now); dropped != 0) {
					log(std::format("server: {} of the host's attacks never told over in {} h are forgotten", dropped, std::chrono::duration_cast<std::chrono::hours>(AttackBook::Book::LIVE_FOR).count()));
				}
			});
			if (tick % 64 == 0) {
				step("the upkeep", [&] {
					objectMovers.Prune(now);  // moves over (about once a second)
					// Packets the encrypted links dropped (changed, replayed or forged on the way): counted, said at most once a minute.
					for (const auto& transport : transports) {
						forgedPackets += transport->TakeForged();
					}
					if (forgedPackets != 0 && (!forgedLogged || now - *forgedLogged >= std::chrono::minutes(1))) {
						log(std::format("server: dropped {} packets over UDP that failed the connection's check", std::exchange(forgedPackets, 0)));
						forgedLogged = now;
					}
				});
			}

			for (const auto& line : server.TakeConsole()) {
				step("a console line", [&] { console(line); });
			}
			for (const auto& rule : server.TakeDevRules()) {
				step("a rule set", [&] { devRule(rule.first, rule.second); });
			}
			if (const auto allowed = server.TakeAllowChange()) {
				step("the allowed addresses", [&] { setAllowed(*allowed, "the host"); });
			}

			step("connections without a hello", [&] {
				for (auto& [key, player] : players) {
					if (!player.welcomed && !player.kicked && !player.awaiting && player.waitingHello.empty() && now - (player.challenged ? player.challengedAt : player.connectedAt) > HELLO_TIMEOUT) {
						log(std::format("server: dropping {} (no hello)", describe(key)));
						disconnect(player);
					}
				}
			});
			// Joiners the host hasn't answered: turned away, said to them, and the host's list shrinks.
			step("joiners waiting", [&] {
				bool changed = false;
				for (auto& [key, player] : players) {
					if (player.awaiting && !player.kicked && now - player.askedAt > APPROVAL_TIMEOUT) {
						log("server: a joiner by address was not answered in time");
						player.awaiting = false;
						player.askHello.clear();
						reject(player, Protocol::REJECT_JOIN_TIMEOUT);
						changed = true;
					}
				}
				if (changed) {
					tellHost(Protocol::HostResult::kNone, Protocol::HostAction::kKick);
				}
			});

			// What waits for a player's budget to refill: a hello, the world state, their latest face.
			{
				std::vector<ConnectionKey> waiting;
				for (const auto& [key, player] : players) {
					if (!player.waitingHello.empty()) {
						waiting.push_back(key);
					}
				}
				// (A hello can drop another connection, so each is looked up again.)
				for (const auto key : waiting) {
					if (const auto it = players.find(key); it != players.end() && !it->second.kicked && worldStateReady(it->second)) {
						const auto hello = std::exchange(it->second.waitingHello, {});
						if (!step("a hello that waited", [&] { welcome(it->second, hello); })) {
							letGo(it->second);
						}
					}
				}
			}
			step("shared storage", [&] { pileWork(Clock::now()); }, Need::kSession);
			// (Each player on their own: what can't be done for one holds up nobody else.)
			for (auto& entry : players) {
				const auto key = entry.first;
				auto&      player = entry.second;
				if (!step("the world a player asked for", [&] {
					if (player.welcomed && player.worldStateOwed && allowWorldState(player)) {
						player.worldStateOwed = false;
						sendWorldState(key, player.owedFrom);
						sendCaughtUp(player);
						sendShorts(player, player.owedFrom);
						player.worldStale = false;
						if (std::exchange(player.workshopOwed, false)) {
							sendWorkshop(player);
						}
						log(std::format("server: sent player {} the world they asked for", player.id));
					}
				})) {
					letGo(player);  // (it is marked sent)
				}
				step("a player's news", [&] {
					if (player.welcomed && player.faceDirty && player.face && now - budgetOf(player).lastFace >= options.faceInterval) {
						player.faceDirty = false;
						budgetOf(player).lastFace = now;
						broadcast(Protocol::Encode(*player.face, Protocol::MessageType::kPlayerFace), true, key);
					}
					flushRename(player, now);
					flushSneaks(player, now);
					if (player.welcomed && player.reloadOwed && now - player.reloadToldAt >= options.reloadToldEvery) {
						tellReloaded(player, now);
					}
					if (player.welcomed && player.heldDropRecord && now - player.dropRecordAt >= DROP_RECORD_INTERVAL) {
						const auto record = std::exchange(player.heldDropRecord, std::nullopt);
						answerDropRecord(player, *record, player.heldRecordBefore, now);
					}
				});
			}

			// Relay changed player states to everyone else.
			for (const auto& entry : players) {
				const auto  key = entry.first;
				const auto& receiver = entry.second;
				if (!receiver.welcomed) {
					continue;
				}
				step("the players' states", [&] {
					Protocol::PlayerStates batch{ tick, {} };
					for (const auto& [otherKey, other] : players) {
						if (otherKey != key && other.welcomed && other.hasState && other.stateDirty) {
							batch.players.push_back({ other.id, other.state });
						}
					}
					if (!batch.players.empty()) {
						send(key, Protocol::Encode(batch), false);
					}
				});
				step("the far NPCs' states", [&] { sendFarNpcs(receiver, now); });
			}
			farNpcs.Sweep(now, [&](ConnectionKey a_key) { return players.contains(a_key); });
			for (auto& [key, player] : players) {
				player.stateDirty = false;
			}

			step("the saves' copies", [&] { keepCopies(now); });
			step("the look at a loaded save", [&] { checkBack(); });  // after them: the loaded save may be one just made
			// The session goes to disk when it changed (checked every saveInterval), when asked (the host's game
			// saves, or its connection goes), when a save failed and its wait is over, and when the server stops.
			if (saveRequested.exchange(false)) {
				nextSave = now + options.saveInterval;
				step("saving the session", [&] { saveSession(); });
			} else if (saveRetry.Due(now)) {
				nextSave = now + options.saveInterval;
				step("saving the session", [&] { saveSession(); });
			} else if (now >= nextSave) {
				nextSave = now + options.saveInterval;
				// While a save is failing the retry above decides when to try, not each check.
				if (revision != lastSavedRevision && !saveRetry.Failing()) {
					step("saving the session", [&] { saveSession(); });
				}
			}
		}
		step("the saves' copies", [&] { keepCopies(Clock::now()); });  // (a save just before the game quit)
		if (!copiesOwed.empty()) {
			log(std::format("server: {} saves have no copy of the session: hosting stopped before the host's last moves were in", copiesOwed.size()));
		}
		// One last try, whatever the wait: the file may be free again by now.
		bool saved = false;
		step("saving the session", [&] { saved = saveSession(true); });
		if (!saved) {
			log("server: could not save the session when the server stopped; the last save that worked is what it keeps");
		}

		for (auto& transport : transports) {
			step("closing the connections", [&] { transport->Close(); });
		}
	}
}
