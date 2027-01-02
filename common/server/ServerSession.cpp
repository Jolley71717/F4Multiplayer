#include "server/ServerRun.h"

// The saved session: read as the server starts, written as it changes, its copies beside the host's saves, and a fresh one.

namespace ServerParts
{
	// What the server does before it hears anyone.
	void ServerRun::Begin()
	{
		static_cast<void>(JoinProof::Random(joinSalt));
		if (!options.banFile.empty()) {
			const auto error = bans.Load(banPath);
			if (!error.empty()) {
				log("server: bans: " + error);
			}
			if (bans.Size() > 0) {
				log(std::format("server: {} banned player{} in {}", bans.Size(), bans.Size() == 1 ? "" : "s", banPath.filename().string()));
			}
		}
		if (options.saveSession && !options.sessionFile.empty()) {
			if (const auto saved = SessionFile::Recover(sessionPath, [&](const std::string& a_line) { log("server: " + a_line); })) {
				sessionContentHash = saved->contentHash;
				sessionTable = saved->plugins;
				++sessionTableVersion;
				sessionId = saved->sessionId;
				nextId = (std::max)(nextId, saved->nextId);
				for (const auto& [identity, id] : saved->identities) {
					identities[identity] = id;
				}
				// A file before layout 55 has none: every identity in it is bound to the first Steam account that uses it.
				if (saved->accountSalt != 0 && !saved->accounts.empty()) {
					accountSalt = saved->accountSalt;
					for (const auto& [identity, account] : saved->accounts) {
						if (identities.contains(identity)) {
							boundAccounts[identity] = account;
						}
					}
				}
				for (const auto identity : saved->builders) {
					if (identities.contains(identity)) {
						builders.insert(identity);
					}
				}
				frameUses.Restore(saved->frameUses, saved->framesLeft);
				deadActors.insert(saved->deadActors.begin(), saved->deadActors.end());
				raidBook.Restore(saved->raidDead);
				for (const auto id : saved->healable) {
					if (deadActors.contains(id)) {
						healable.insert(id);
					}
				}
				for (const auto id : saved->hostDeaths) {
					if (deadActors.contains(id)) {
						hostDeaths.insert(id);
					}
				}
				containerChanges = saved->containerChanges;
				changesReadBack = containerChanges.size();
				blankChanges = static_cast<std::size_t>(std::ranges::count_if(containerChanges, Protocol::IsBlank));
				containersAuthored.clear();
				builtHolders.clear();
				builtStock.Rebuild(containerChanges);
				for (const auto& change : containerChanges) {
					++containersAuthored[change.playerId];
					if (!Protocol::IsBuiltHolder(change.change)) {
						continue;
					}
					// Named since its last emptying (builtGone): its next one is still to number.
					if (change.change.item == Protocol::CONTAINER_EMPTIED) {
						builtHolders.erase({ change.change.builder, change.change.container });
					} else {
						builtHolders.insert({ change.change.builder, change.change.container });
					}
				}
				for (const auto& contents : saved->builtContents) {
					builtStock.Restore(contents);  // (over what the numbered changes there add up to)
					builtHolders.insert({ contents.builder, contents.refId });
				}
				stories.RestorePicks(std::move(saved->storyPicks));
				stories.RestorePrints(saved->storyPrints);
				stories.RestoreAside(std::move(saved->storyAside));
				for (std::size_t i = 0; i < saved->pickedUp.size(); ++i) {
					pickedUp.emplace(saved->pickedUp[i], i < saved->pickers.size() ? saved->pickers[i] : 0);
				}
				for (const auto& state : saved->refStates) {
					refStates[state.refId] = state;
				}
				wentBack = saved->wentBack;
				wentBackBeyond = saved->wentBackBeyond;
				for (const auto& trap : saved->traps) {
					auto& kept = traps[trap.refId];
					if (Protocol::TrapSupersedes(trap.state, kept.refId != 0 ? std::optional{ kept.state } : std::nullopt)) {
						kept = trap;
					}
				}
				// What no game in play reports goes (StageAuthority::KeptOnLoad: an older server took any stage and kept it).
				questStages.clear();
				questStageKeys.clear();
				storyStagesKept.clear();
				std::size_t questStagesLeftOut = 0;
				for (const auto& stage : saved->questStages) {
					if (StageAuthority::Judge(questOf(stage.quest), stage.stage, true) == StageAuthority::Refusal::kNotOfficial) {
						storyStagesKept.push_back(stage);  // a quest mod's: again the session's once a plan has the quest
						continue;
					}
					if (!StageAuthority::KeptOnLoad(questOf(stage.quest), stage.stage)) {
						++questStagesLeftOut;
						continue;
					}
					questStages.push_back(stage);
					questStageKeys.insert(questKey(stage));
				}
				if (!storyStagesKept.empty()) {
					log(std::format("server: the saved session has {} stage(s) of quest mods' quests; kept aside until a plan shares them", storyStagesKept.size()));
				}
				if (questStagesLeftOut != 0) {
					log(std::format("server: the saved session had {} quest stage(s) no game in play reports (a developer's quickstart, the opening, a quest that "
					                "isn't shared by its stages); left out",
						questStagesLeftOut));  // the file keeps them until the session's next save; each load leaves them out again
				}
				questAliasDeaths.Restore(saved->questAliasDeaths, saved->hostQuestAliasDeaths);
				worldTime = saved->worldTime;
				for (const auto& [ref, flags] : saved->markers) {
					markers[ref] = flags;
				}
				for (const auto& item : saved->workshopItems) {
					workshop.Restore(item);
				}
				{
					std::vector<WaitingBuilds::Entry> waiting;
					for (const auto& kept : saved->waiting) {
						WaitingBuilds::Entry entry;
						entry.request = kept.request;
						entry.original = kept.original;
						entry.asker = { kept.request.playerId, 0, kept.original.seq };
						if (entry.IsBuild()) {
							entry.piece = { kept.request.playerId, kept.request.target, kept.character };
						} else if (entry.request.op == Protocol::WorkshopRequestOp::kWire) {
							entry.from = { kept.fromPlayer, kept.request.wireFrom, kept.fromCharacter };
							entry.to = { kept.toPlayer, kept.request.wireTo, kept.toCharacter };
						} else {
							entry.from = { kept.fromPlayer, kept.request.target, kept.fromCharacter };
						}
						entry.mayHaveRun = (kept.flags & Protocol::KeptWaiting::kMayHaveRun) != 0;
						entry.gone = (kept.flags & Protocol::KeptWaiting::kGone) != 0;
						waiting.push_back(entry);
					}
					std::vector<WaitingBuilds::Owed> owed;
					for (const auto& kept : saved->waitingOwed) {
						owed.push_back({ { kept.player, kept.piece.refId, kept.character }, kept.piece.workshop, kept.piece.base, kept.piece.position, kept.piece.rotation, kept.piece.made,
							kept.piece.state == Protocol::WaitingPiece::State::kGone });
					}
					// The host's game's player ID is its identity's, known before it is back (no friend is let in before it: REJECT_HOST_NOT_READY).
					if (const auto host = options.hostIdentity != 0 ? identities.find(options.hostIdentity) : identities.end(); host != identities.end()) {
						hostsPlayerId = host->second;
					}
					const auto dropped = saved->waitingUnread + waitingBuilds.Restore(saved->waitingNumber, std::move(waiting), std::move(owed));
					if (dropped != 0) {
						log(std::format("server: {} waiting request(s) in the saved session can't be read or done; left out", dropped));
					}
				}
				// The gifts in the pile are among the drops, as if they lay there: their marks tell them apart. A mark whose gift is
				// gone or was taken says nothing any more.
				std::unordered_map<std::uint32_t, SessionFile::GiftMark> piled;
				for (const auto& mark : saved->giftMarks) {
					piled[mark.dropId] = mark;
				}
				for (const auto& drop : saved->drops) {
					if (const auto mark = drop.takerId == 0 ? piled.find(drop.dropId) : piled.end(); mark != piled.end()) {
						drops.RestorePiled(drop, mark->second.container, mark->second.item, mark->second.index);
					} else {
						drops.Restore(drop);
					}
				}
				// A gift whose container the session no longer has (a file an older build wrote after its piece was scrapped) lies
				// loose where it stood, as it would have the moment the piece went (giftsHolderGone).
				for (const auto& drop : drops.All()) {
					if (drop.holder != 0 && !workshop.HolderStands(drop.holder, drop.holderBuilder)) {
						drops.Loosen(drop.holder, drop.holderBuilder, std::nullopt);
					}
				}
				// Kept whatever the rule: a run with it off leaves the book alone (every game keeps its own copy, and nothing asks
				// the book) and saves it again, so turning it on later finds each container's keeper and the moves since its claim
				// as they were. Forgotten, the next listing would be a first claim, and its take-back (StorageBook::BeforeClaim)
				// would take out of the host's chest everything friends put in it while the host kept it.
				for (const auto& owner : saved->storageOwners) {
					storage.Restore(owner);  // closed to friends until the host's game lists it again
				}
				for (const auto& reversal : saved->storageReversals) {
					storage.Restore(reversal, containerChanges.size());  // none undone twice after a restart
				}
				// The pile's book, whatever the rule, as the owners: with it off what is a friend's goes back to them (pileWork).
				if (saved->HasPile()) {
					const auto keeper = std::ranges::find_if(saved->storageOwners, [](const Protocol::StorageOwner& a_owner) { return a_owner.ownerId != 0; });
					pile.Restore(keeper != saved->storageOwners.end() ? keeper->ownerId : 0, saved->pileMarks, saved->pile, saved->pileRecords, containerChanges);
					for (const auto& record : saved->pileRecords) {
						storage.RestoreShort({ record.index, record.shortPlayer, record.shortCount });
					}
					options.rules.storageKept = true;  // with the rule off too: shares go home, and loads settle (SessionRules::storageKept)
				}
				// Its numbers for weapons and armor stand in the log and the pile, so they stay in use with the option off too (gearOn).
				if (auto table = GearTable::Table::From(saved->gear); table && table->Size() != 0) {
					gear = std::move(*table);
					gearKept = true;
					options.rules.gearKept = true;  // the host's game goes on counting them, with the rule off too
				}
				storageAccess.Restore(saved->access);
				const auto hosting = identities.find(options.hostIdentity);
				settlementRunners.Restore(saved->settlementRunners, options.hostIdentity != 0 && hosting != identities.end() ? hosting->second : 0);
				storageShutDue = true;
				for (const auto& destruction : saved->destructions) {
					destructions[destruction.refId] = destruction;
				}
				for (const auto& place : saved->objectPlaces) {
					objectPlaces.Rested(place);
				}
				for (const auto& identity : saved->npcIdentities) {
					if (!SharedRoll::RolledByGlobals(identity.refId) && (identity.flags & Protocol::NpcIdentity::kVendorFactions) == 0) {  // an older build's entry of Curie goes (handleNpcIdentity)
						npcIdentities[identity.refId] = identity;
					}
				}
				for (const auto& life : saved->rollLives) {
					rollLives[life.refId] = life.lives;
				}
				sessionLevel = saved->npcLevel;
				sessionLegendary = saved->legendaryMult;
				log(std::format("server: loaded the saved session ({} dead ({} by the host's game), {} loot changes, {} built, {} scrapped, {} lost by their builders, {} items dropped for others, {} NPC rolls, NPC level {}, legendary x{:.3f})",
					deadActors.size(), hostDeaths.size(), containerChanges.size(), workshop.Built().size(), workshop.Scraps().size(), workshop.LostCount(), drops.LyingCount(), npcIdentities.size(), sessionLevel, sessionLegendary / 1000.0));
				noteFill(kDeaths, deadActors.size());
				noteFill(kPickups, pickedUp.size());
				noteFill(kRefStates, refStates.size());
				noteFill(kTraps, traps.size());
				noteFill(kQuestStages, questStages.size());
				noteFill(kContainers, changesUsed());
				noteFill(kDestructions, destructions.size());
			}
		}
		nextSave = Clock::now() + options.saveInterval;
	}

	// A quest's form ID in the session's numbering, named by its plugin (StageAuthority: what the server takes of a quest).
	StageAuthority::Quest ServerRun::questOf(std::uint32_t a_quest)
	{
		if (questTableVersion != sessionTableVersion) {
			questTable = FormIds::Table::Of(sessionTable);
			questTableVersion = sessionTableVersion;
		}
		return StageAuthority::QuestOf(questTable, a_quest);
	}

	// Whether a form ID's plugin is in the session's table, so a game in play has it; any is while there is no table (a
	// session started by a tool's hello: every ID is as the games number it).
	bool ServerRun::ofSessionPlugin(std::uint32_t a_id)
	{
		if (sessionTable.empty()) {
			return true;
		}
		if (questTableVersion != sessionTableVersion) {
			questTable = FormIds::Table::Of(sessionTable);
			questTableVersion = sessionTableVersion;
		}
		const auto place = FormIds::PlaceOf(a_id);
		return place && questTable.At(*place) != nullptr;
	}

	std::size_t ServerRun::changesUsed()
	{
		return containerChanges.size() - (std::min)(blankChanges, kMaxBlanks);
	}

	void ServerRun::noteFill(Table a_table, std::size_t a_size)
	{
		if (a_size >= maxWorldEntries) {
			nearFullLogged[a_table] = true;
			if (!std::exchange(fullLogged[a_table], true)) {
				log(std::format("server: the session's {} table is 100% full ({}/{}); {} sharing has stopped for this session", TABLE_NAMES[a_table], a_size, maxWorldEntries,
					SHARING_NAMES[a_table]));
			}
		} else if (a_size * 5 >= maxWorldEntries * 4 && !std::exchange(nearFullLogged[a_table], true)) {
			log(std::format("server: the session's {} table is {}% full ({}/{}); {} sharing stops at 100%", TABLE_NAMES[a_table], a_size * 100 / maxWorldEntries, a_size,
				maxWorldEntries, SHARING_NAMES[a_table]));
		}
	}

	void ServerRun::touched()
	{
		++revision;
	}

	SessionFile::Snapshot ServerRun::snapshotNow()
	{
		SessionFile::Snapshot snapshot;
		snapshot.contentHash = sessionContentHash;
		snapshot.sessionId = sessionId;
		snapshot.nextId = nextId;
		for (const auto& [identity, id] : identities) {
			snapshot.identities.emplace_back(identity, id);
		}
		snapshot.accountSalt = accountSalt;
		snapshot.accounts.assign(boundAccounts.begin(), boundAccounts.end());
		std::ranges::sort(snapshot.accounts);  // the same session, the same file
		snapshot.builders.assign(builders.begin(), builders.end());
		std::ranges::sort(snapshot.builders);
		snapshot.deadActors.assign(deadActors.begin(), deadActors.end());
		snapshot.healable.assign(healable.begin(), healable.end());
		snapshot.hostDeaths.assign(hostDeaths.begin(), hostDeaths.end());
		// The same session, the same file.
		std::ranges::sort(snapshot.deadActors);
		std::ranges::sort(snapshot.healable);
		std::ranges::sort(snapshot.hostDeaths);
		snapshot.containerChanges = containerChanges;
		for (const auto& [ref, picker] : pickedUp) {
			snapshot.pickedUp.push_back(ref);
			snapshot.pickers.push_back(picker);
		}
		for (const auto& [id, state] : refStates) {
			snapshot.refStates.push_back(state);
		}
		snapshot.wentBack = wentBack;
		snapshot.wentBackBeyond = wentBackBeyond;
		snapshot.frameUses = frameUses.All();
		snapshot.framesLeft = frameUses.AllLeft();
		for (const auto& [id, trap] : traps) {
			snapshot.traps.push_back(trap);
		}
		snapshot.questStages = questStages;
		snapshot.questStages.insert(snapshot.questStages.end(), storyStagesKept.begin(), storyStagesKept.end());
		snapshot.questAliasDeaths = questAliasDeaths.Keys();
		snapshot.hostQuestAliasDeaths = questAliasDeaths.HostsOwn();
		snapshot.worldTime = worldTime;
		for (const auto& [ref, flags] : markers) {
			snapshot.markers.emplace_back(ref, flags);
		}
		workshop.ForEachKept([&](const WorkshopStore::Key&, const Protocol::WorkshopItem& a_item) { snapshot.workshopItems.push_back(a_item); });
		snapshot.waitingNumber = waitingBuilds.LastNumber();
		for (const auto& entry : waitingBuilds.Entries()) {
			snapshot.waiting.push_back({ entry.request, entry.original, entry.piece.character, entry.from.character, entry.to.character, entry.from.player, entry.to.player,
				static_cast<std::uint8_t>((entry.sent || entry.mayHaveRun ? Protocol::KeptWaiting::kMayHaveRun : 0) | (entry.gone ? Protocol::KeptWaiting::kGone : 0)) });
		}
		for (const auto& owed : waitingBuilds.AllOwed()) {
			snapshot.waitingOwed.push_back({ owed.piece.player, owed.piece.character,
				{ owed.piece.ref, owed.gone ? Protocol::WaitingPiece::State::kGone : Protocol::WaitingPiece::State::kMade, owed.workshop, owed.base, owed.position, owed.rotation, owed.made } });
		}
		snapshot.drops = drops.All();
		snapshot.storageOwners = storage.ClaimedAgain();
		for (const auto& owner : storage.Owners()) {
			snapshot.storageOwners.push_back(owner);
		}
		// Those given back and not claimed since go with them (no owner), so a restart still knows where each one's moves
		// as nobody's begin (StorageBook::Release).
		for (const auto& given : storage.GivenBack()) {
			snapshot.storageOwners.push_back(given);
		}
		snapshot.storageReversals = storage.Reversals();
		if (!pile.Empty()) {
			snapshot.pileMarks = pile.Marks();
			snapshot.pile = pile.Entries();
			auto records = pile.Records();
			for (const auto& told : storage.Shortfalls()) {
				auto& record = records[told.index];
				record.index = told.index;
				record.shortPlayer = told.player;
				record.shortCount = told.missing;
			}
			for (auto& [index, record] : records) {
				snapshot.pileRecords.push_back(std::move(record));
			}
		}
		snapshot.gear = gear.Entries();
		for (const auto& [id, gift] : drops.InPile()) {
			snapshot.giftMarks.push_back({ id, gift.container, gift.item, gift.index });
		}
		snapshot.access = storageAccess.All();
		snapshot.settlementRunners = settlementRunners.Message().runners;
		snapshot.raidDead = raidBook.AllDead();
		for (const auto& [id, destruction] : destructions) {
			snapshot.destructions.push_back(destruction);
		}
		snapshot.objectPlaces = objectPlaces.All();
		for (const auto& [ref, identity] : npcIdentities) {
			if (!Protocol::IsSpawnRef(ref) && !(identity.mask == 0 && (identity.flags & Protocol::NpcIdentity::kVendorFactions) != 0)) {  // a spawn ends with the run, a vendor list is said again
				snapshot.npcIdentities.push_back(identity);
			}
		}
		std::ranges::sort(snapshot.npcIdentities, {}, &Protocol::NpcIdentity::refId);  // the same session, the same file
		for (const auto& [ref, lives] : rollLives) {
			snapshot.rollLives.push_back({ ref, lives });
		}
		std::ranges::sort(snapshot.rollLives, {}, &Protocol::RollLife::refId);
		for (const auto& piece : builtStock.Summed()) {
			for (auto& contents : builtStock.Packets(piece, piece.first, static_cast<std::uint32_t>(containerChanges.size()))) {
				snapshot.builtContents.push_back(std::move(contents));
			}
		}
		snapshot.storyPicks = stories.MadePicks();
		snapshot.storyAside = stories.Aside();
		// ... and the version of the quests that anything here is of.
		std::unordered_set<std::uint32_t> held;
		for (const auto& stage : snapshot.questStages) {
			held.insert(stage.quest);
		}
		for (const auto& picks : snapshot.storyPicks) {
			held.insert(picks.quest);
		}
		// (A dead quest creature is of its plugin's version, and its quest may be in no plan: all of that plugin's are kept.)
		const auto ofTheDead = [&](std::uint32_t a_quest) {
			return std::ranges::any_of(snapshot.questAliasDeaths, [&](const Protocol::QuestAliasKey& a_key) { return FormIds::SamePlugin(a_key.quest, a_quest); });
		};
		for (const auto& [quest, print] : stories.Prints()) {
			if ((held.contains(quest) || ofTheDead(quest)) && snapshot.storyPrints.size() < Protocol::MAX_STORY_KEPT) {
				snapshot.storyPrints.emplace_back(quest, print);
			}
		}
		snapshot.npcLevel = sessionLevel;
		snapshot.legendaryMult = sessionLegendary;
		snapshot.plugins = sessionTable;
		return snapshot;
	}

	bool ServerRun::saveSession(bool a_stopping)
	{
		if (!options.saveSession || options.sessionFile.empty() || sessionContentHash == 0) {
			return true;
		}
		const auto snapshot = snapshotNow();
		const auto saved = revision;
		if (!fileIsOurs) {
			fileIsOurs = SessionFile::SetEarlierAside(sessionPath, [&](const std::string& a_line) { log("server: " + a_line); });
		}
		if (!fileIsOurs || !SessionFile::Save(sessionPath, snapshot, [&](const std::string& a_line) { log("server: " + a_line); })) {
			if (saveRetry.Failed(Clock::now()) && !a_stopping) {  // (stopping says its own line)
				log(std::format("server: could not save the session to {}; trying again until it works", sessionPath.filename().string()));
			}
			return false;  // tried again once the wait is over
		}
		if (saveRetry.Succeeded()) {
			log("server: the session is saved again");
		}
		lastSavedRevision = saved;
		return true;
	}

	void ServerRun::keepCopies(Clock::time_point a_now)
	{
		for (auto& request : server.TakeCopyRequests()) {
			copiesOwed.emplace_back(std::move(request), a_now);
		}
		std::erase_if(copiesOwed, [&](auto& a_owed) {
			auto& [request, since] = a_owed;
			const auto host = std::ranges::find_if(players, [](const auto& a_entry) { return a_entry.second.local && a_entry.second.welcomed; });
			if (host == players.end() || host->second.hostInfoAsks < request.after) {
				if (a_now - since < COPY_WITHIN) {
					return false;
				}
				log("server: the save has no copy of the session: the host's game was not heard after it");
				return true;
			}
			if (!options.saveSession || sessionContentHash == 0) {
				return true;
			}
			try {
				const auto began = std::chrono::steady_clock::now();
				request.info.made = SessionBack::NextMade(SessionBack::List(request.folder, request.dev),
					static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::system_clock::now().time_since_epoch()).count()));
				const auto bytes = SessionBack::Write(request.folder, request.dev, request.info, snapshotNow());
				const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - began).count();
				if (bytes == 0) {
					log("server: the save's copy of the session could not be written; loading that save later carries on");
					return true;
				}
				const auto pruned = SessionBack::Prune(request.folder, request.dev, [&](const std::string& a_save) {
					std::error_code error;
					return std::filesystem::exists(request.saves / (a_save + ".fos"), error);
				});
				log(std::format("server: a copy of the session is kept with the save ({:016X}, {} KB in {} ms; {} older removed)", request.info.key, (bytes + 1023) / 1024, took, pruned));
			} catch (const std::exception& e) {
				log(std::format("server: the save's copy of the session: {}", e.what()));
			}
			return true;
		});
	}

	// The host's game loaded a save in the middle of hosting (CheckBack). It costs this thread about what a save's copy does.
	void ServerRun::checkBack()
	{
		const auto check = server.TakeBackCheck();
		if (!check) {
			return;
		}
		SessionBack::Behind behind{ check->key };
		std::string         why;
		try {
			if (!options.saveSession || sessionContentHash == 0) {
				why = "the session is not kept";
			} else {
				auto now = snapshotNow();
				SessionFile::LeaveOutRawGear(now);  // as the copy is read: the two logs are compared
				if (const auto change = SessionBack::Compare(check->folder, check->dev, check->character, check->key, now, options.hostIdentity, [] { return std::uint64_t{ 1 }; }, why)) {
					behind.differs = true;
					behind.quests = !change->merged.undone.empty();
				}
			}
		} catch (const std::exception&) {
			why = "the copy could not be read";  // (what() may have the path)
		}
		log(behind.differs ? std::format("server: the save loaded while hosting is behind the session{}", behind.quests ? ", quests included" : "") : std::format("server: the save loaded while hosting needs no question: {}", why));
		server.AnswerBack(behind);
	}

	void ServerRun::resetWorld()
	{
		deadActors.clear();
		healable.clear();
		hostDeaths.clear();
		containerChanges.clear();
		blankChanges = 0;
		changesReadBack.reset();
		containersAuthored.clear();
		builtHolders.clear();
		builtStock.Clear();
		deathPositions.clear();
		restFrom.clear();
		diedAt.clear();
		pickedUp.clear();
		refStates.clear();
		wentBack = 0;
		wentBackBeyond = 0;
		traps.clear();
		actorOwners.clear();
		companionBook.Clear();
		attackBook.Clear();
		benchNumbers.Clear();
		settlerRoster.Clear();
		takenPieces.Clear();
		rewardLedger.Clear();
		rewardGate.Clear();
		workshopPace.Clear();
		waitingBuilds.Clear();
		askedLive.clear();
		destructions.clear();
		objectPlaces.Clear();
		spawns.clear();
		spawnOrder.clear();
		questAliasDeaths.Clear();
		loans.clear();
		heldReleases.clear();
		frameUses.Clear();
		frameKits.clear();
		npcEquipment.clear();
		npcSeats.Clear();
		seatsFullLogged = false;
		npcSpots.clear();
		farNpcs.Clear();
		npcBuilds.Clear();
		npcNames.Clear();
		buildsFullLogged = false;
		buildsRefusedSaid.clear();
		npcHealths.Clear();
		takeoverWords.Clear();
		npcIdentities.clear();
		vendorOwn.clear();
		rollsFullLogged = false;
		rollLives.clear();
		sessionLevel = 0;
		sessionLegendary = 0;
		workshop.Clear();
		drops.Clear();
		storage.Clear();
		pile.Clear();
		gear = {};
		gearAdded.clear();
		gearKept = options.rules.gearKept = false;
		giftStaysLogged = false;
		giftsWait = false;
		gearFullLogged = false;
		storageAccess.Clear();
		settlementRunners.Clear();
		clearedPieces.Clear();
		clearedFullLogged = false;
		raidBook.Clear();
		raidGoals.Clear();
		raidGoalsRefusedLogged = false;
		storageShutDue = true;
		pileDone = 0;
		pileWaiting.clear();
		pileReleasing.clear();
		benchLinks.clear();
		storageGivenBack.clear();
		questStages.clear();
		questStageKeys.clear();
		storyStagesKept.clear();
		storyStagesTold.clear();
		stories.RestorePicks({});
		stories.RestorePrints({});
		stories.RestoreAside({});
		storyPicksTold.clear();
		storyChoices.Clear();
		terminalChoices = {};  // the new session's terminals are untouched; a rejoining maker keeps their player number
		worldTime.reset();
		clockPace.Forget();
		markers.clear();
		hostHadAlive.clear();
		nearFullLogged = {};
		fullLogged = {};
		// What each player added to the old session's tables is gone with it.
		for (auto& [key, budget] : budgets) {
			budget.added = {};
			budget.shareLogged = {};
			budget.markersAdded = 0;
			budget.placedObjects.clear();
		}
		sessionId = NewSessionId();
		sessionTable.clear();  // the next arrival's load order numbers the new session
		++sessionTableVersion;
		touched();
	}
}
