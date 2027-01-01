#include "server/ServerRun.h"

// What a joiner is sent of the world, and the world's own things: doors, traps, objects, markers, time, radio.

namespace ServerParts
{
	// The radio stations that changed, to those who have to hear it (RadioBook::Word).
	void ServerRun::tellRadio(const std::vector<RadioBook::Word>& a_words)
	{
		const auto now = Clock::now();
		for (const auto& word : a_words) {
			for (const auto& [key, other] : players) {
				if (other.welcomed && other.id != word.except && (word.only == 0 || other.id == word.only)) {
					send(key, Protocol::Encode(radio.For(word.station, other.id, now), Protocol::MessageType::kRadio), true);
				}
			}
		}
	}

	void ServerRun::sendMarkers(ConnectionKey a_to)
	{
		Protocol::MarkersFound batch;
		for (const auto& [ref, flags] : markers) {
			batch.markers.push_back({ ref, flags });
			if (batch.markers.size() == Protocol::MAX_MARKERS_PER_PACKET) {
				send(a_to, Protocol::Encode(batch, Protocol::MessageType::kMarkersFound), true);
				batch.markers.clear();
			}
		}
		if (!batch.markers.empty()) {
			send(a_to, Protocol::Encode(batch, Protocol::MessageType::kMarkersFound), true);
		}
	}

	void ServerRun::sendWorldState(ConnectionKey a_to, std::uint32_t a_containerFrom)
	{
		sendMarkers(a_to);
		// The spent traps before the world state that ends the catching up, so a game holds the whole list by then.
		Protocol::TrapStates spent;
		for (const auto& [id, trap] : traps) {
			spent.traps.push_back(trap);
			if (spent.traps.size() == Protocol::MAX_TRAPS_PER_PACKET) {
				send(a_to, Protocol::Encode(spent), true);
				spent.traps.clear();
			}
		}
		if (!spent.traps.empty()) {
			send(a_to, Protocol::Encode(spent), true);
		}
		// The quest aliases whose creature died, even none, ahead of the quest stages a catch-up starts their quests
		// again with: the game's new creature of one is killed, not shared (src/game/QuestAliasDeaths.h), and one of any
		// alias waits for this list after a welcome or a load. The host's game's without its world's own (aliasDeathsFor).
		const auto receiver = players.find(a_to);
		const bool toHost = receiver != players.end() && receiver->second.local;
		send(a_to, Protocol::Encode(Protocol::QuestAliasDeaths{ questAliasDeaths.For(toHost) }), true);
		// Not the host's own game's deaths to that game (hostDeaths): its save has each one dead, or, from before the kill,
		// alive, and then it is alive for the session again.
		const auto receiverId = receiver != players.end() ? receiver->second.id : 0;
		const auto sent = [&](std::uint32_t a_ref) { return !toHost || !hostDeaths.contains(a_ref); };
		// Deaths with a known place go first, one by one with the place; the list that follows then finds
		// them already dead, so each copy lies where the killer saw it fall.
		std::size_t placed = 0;
		for (const auto& [refId, at] : deathPositions) {
			if (!sent(refId)) {
				continue;
			}
			if (placed++ >= MAX_DEATH_POSITIONS_SENT) {
				break;
			}
			send(a_to, Protocol::Encode(Protocol::ActorDeath{ refId, 0, false, at[0], at[1], at[2] }, Protocol::MessageType::kActorDied), true);
		}
		std::vector<std::uint32_t> dead;
		dead.reserve(deadActors.size());
		for (const auto ref : deadActors) {
			if (sent(ref)) {
				dead.push_back(ref);
			}
		}
		// Not those of the receiver's own raids: their world has each one dead, or, from before the raid, alive, and is right.
		std::vector<Protocol::RaidDead> raidDead;
		for (auto& one : raidBook.AllDead()) {
			if (!RaidBook::RealFor(one.raiders, receiverId)) {
				raidDead.push_back(std::move(one));
			}
		}
		// Not the receiver's own pickups: their game has those already, in an inventory or dropped again where they lie now
		// (as the same reference, for a plugin's persistent item), and would take a dropped one away as a friend's pickup.
		// A save from before they picked one up has it lying where it was placed: theirs to pick up again.
		std::vector<std::uint32_t> picked;
		picked.reserve(pickedUp.size());
		for (const auto& [ref, picker] : pickedUp) {
			if (picker == 0 || picker != receiverId) {  // an unknown picker is never the receiver, even one not found (0)
				picked.push_back(ref);
			}
		}
		std::vector<Protocol::RefState>  states;
		for (const auto& [id, state] : refStates) {
			// A lock the session went back to: the host's own game loaded the save, which has it as it was in that world.
			if (state.mark == Protocol::RefState::kWentBack && toHost) {
				continue;
			}
			states.push_back(state);
			if (state.mark != Protocol::RefState::kWentBack) {
				states.back().mark = Protocol::RefState::kPlain;  // the session's own note
			}
		}
		// A player whose save has more of the session's container changes than we do: the last ones were never
		// written (the host's game quit between saves). Our next ones take those numbers; the player's game
		// sees in the world state where our table ends.
		if (a_containerFrom > containerChanges.size() && !std::exchange(aheadLogged, true)) {
			log(std::format("server: {} has container changes up to #{}, the session only {}; the last ones weren't saved", describe(a_to), a_containerFrom,
				containerChanges.size()));
		}
		std::size_t containerFrom = (std::min<std::size_t>)(a_containerFrom, containerChanges.size());
		// A game this run hasn't sent a world state counts the session's changes from the last run (its world, or its save):
		// past what the file had, those numbers were lost with that run, and this run gave them to its own changes. Its count
		// goes back to the file's end: an empty answer there first (ContainerLedger::Ledger::OnChunk counts again from an
		// answer below what was asked that has nothing), then this run's changes from there. A game that rejoins without
		// loading anything kept counting while the host's game restarted, and would miss the host's changes made first.
		const auto identity = receiver != players.end() ? receiver->second.helloId : 0;
		if (identity != 0 && countedThisRun.insert(identity).second && changesReadBack && a_containerFrom > *changesReadBack &&
			containerChanges.size() > *changesReadBack) {
			containerFrom = *changesReadBack;
			Protocol::WorldState rewind;
			rewind.containerFirstIndex = static_cast<std::uint32_t>(containerFrom);
			send(a_to, Protocol::Encode(rewind), true);
			log(std::format("server: {} counts container changes up to #{} from before the restart; the file had {}, and this run numbered {} since: sent again from #{}",
				describe(a_to), a_containerFrom, *changesReadBack, containerChanges.size() - *changesReadBack, containerFrom));
		}

		const auto slice = [](const auto& a_list, std::size_t a_offset, std::size_t a_from = 0) {
			using T = typename std::decay_t<decltype(a_list)>::value_type;
			const auto begin = (std::min)(a_list.size(), a_from + a_offset);
			const auto end = (std::min)(a_list.size(), begin + Protocol::WORLD_STATE_CHUNK);
			return std::vector<T>(a_list.begin() + begin, a_list.begin() + end);
		};

		if (receiver != players.end() && receiver->second.local) {
			if (auto marks = pile.Waiting(static_cast<std::uint32_t>(containerFrom)); !marks.empty()) {
				send(a_to, Protocol::Encode(Protocol::PileMarks{ std::move(marks) }), true);
			}
		}
		const auto longest = (std::max)({ dead.size(), raidDead.size(), containerChanges.size() - containerFrom, picked.size(), states.size(), questStages.size() });
		std::size_t offset = 0;
		do {
			Protocol::WorldState world;
			world.deadActors = slice(dead, offset);
			world.raidDead = slice(raidDead, offset);
			world.containerFirstIndex = static_cast<std::uint32_t>((std::min)(containerChanges.size(), containerFrom + offset));
			world.containerChanges = slice(containerChanges, offset, containerFrom);
			if (receiver != players.end()) {
				for (auto& change : world.containerChanges) {
					change = containerChangeFor(change, receiver->second);  // a built holder as this game knows it; blank what isn't theirs to know
				}
			}
			world.pickedUp = slice(picked, offset);
			world.refStates = slice(states, offset);
			world.questStages = slice(questStages, offset);
			// Which of these changes are the pile's, before them (at most one mark a change: a chunk's fit one packet).
			if (!world.containerChanges.empty()) {
				auto marks = pile.Marks(world.containerFirstIndex, world.containerFirstIndex + static_cast<std::uint32_t>(world.containerChanges.size()));
				if (receiver != players.end()) {
					hideMarks(receiver->second, marks);
				}
				if (!marks.empty()) {
					send(a_to, Protocol::Encode(Protocol::PileMarks{ std::move(marks) }), true);
				}
			}
			if (receiver != players.end()) {
				tellGearIn(receiver->second, world.containerChanges);
			}
			send(a_to, Protocol::Encode(world), true);
			offset += Protocol::WORLD_STATE_CHUNK;
		} while (offset < longest);
		// ... and what the pile's did in all: their world, whatever save it is of, does what differs (Protocol::PileTotals).
		if (receiver != players.end()) {
			const auto next = static_cast<std::uint32_t>(containerChanges.size());
			const auto totals = pile.Totals(receiver->second.id, receiver->second.local);
			tellGearOf(receiver->second, totals);
			Protocol::ForEachChunk(totals, Protocol::MAX_PILE_TOTALS, [&](auto a_begin, auto a_end, bool a_last) {
				send(a_to, Protocol::Encode(Protocol::PileTotals{ a_last, next, { a_begin, a_end } }), true);
			});
			if (totals.empty()) {
				send(a_to, Protocol::Encode(Protocol::PileTotals{ .next = next }), true);
			}
		}
		// What the pieces machines moved things in hold: the changes above don't add up to it (BuiltStock). To their builder's
		// game too, which finds out whether its own piece holds less (LootSync's Overtold).
		if (receiver != players.end()) {
			for (const auto& piece : builtStock.Summed()) {
				if (const auto builder = builderFor(piece, receiver->second); builder != Protocol::BUILT_ELSEWHERE) {
					for (const auto& contents : builtStock.Packets(piece, builder, static_cast<std::uint32_t>(containerChanges.size()), receiver->second.containersHeard)) {
						send(a_to, Protocol::Encode(contents), true);
					}
				}
			}
		}
		// Wrecks as they are, with nobody named: the receiver sets none of them off.
		Protocol::Destructions wrecks;
		for (const auto& [id, destruction] : destructions) {
			wrecks.entries.push_back(destruction);
			if (wrecks.entries.size() == Protocol::MAX_DESTRUCTION_ENTRIES) {
				send(a_to, Protocol::Encode(wrecks, Protocol::MessageType::kDestructions), true);
				wrecks.entries.clear();
			}
		}
		if (!wrecks.entries.empty()) {
			send(a_to, Protocol::Encode(wrecks, Protocol::MessageType::kDestructions), true);
		}
		// Where moved objects came to rest, with nobody named: the receiver puts each there once its game has it loaded.
		for (const auto& place : objectPlaces.All()) {
			send(a_to, Protocol::Encode(place, Protocol::MessageType::kObjectRested), true);
		}
		// The health of the NPCs hurt here, as their runners last said (NpcHealths), as live reports: the receiver's copy
		// takes it now or once loaded. Not to the game that runs the NPC: its own reading is the truth there.
		std::size_t healths = 0;
		npcHealths.ForEach([&](std::uint32_t a_ref, float a_fraction, float a_maximum) {
			const auto owner = actorOwners.find(a_ref);
			if (owner == actorOwners.end() || owner->second.playerId == receiverId || isDead(a_ref)) {
				return;
			}
			send(a_to, Protocol::Encode(Protocol::ActorHealth{ a_ref, a_fraction, 0, 0, a_maximum }, Protocol::MessageType::kActorHealth), true);
			++healths;
		});
		if (healths != 0) {
			log(std::format("server: {} told the health of {} hurt NPCs others run", describe(a_to), healths));
		}
	}

	// A player gets the world state they need (on joining, after loading a save) now if their budget
	// allows, else when it refills (the tick sends it): owed, never dropped, or their world would miss
	// what happened. Asking again while it is owed only moves where it starts.
	// After each world state, with shared storage on: which of their requests it answered, so their game settles its
	// storage moves against the last (Protocol::StorageCaughtUp).
	void ServerRun::sendCaughtUp(const Player& a_player)
	{
		if (options.rules.KeepsStorage()) {
			send(a_player.key, Protocol::Encode(Protocol::StorageCaughtUp{ a_player.worldAsked }), true);
		}
	}

	// After a world state from a_containerFrom on, what the player's takes at storage others keep were found short of, for those
	// their world has numbered: the word of it may have been lost with their connection (StorageBook::ShortsOf).
	void ServerRun::sendShorts(Player& a_player, std::uint32_t a_containerFrom)
	{
		if (!options.rules.KeepsStorage()) {
			return;
		}
		for (const auto& refusal : storage.ShortsOf(a_player.id, a_containerFrom, containerChanges)) {
			tellGearIn(a_player, std::span{ containerChanges }.subspan(refusal.index, 1));  // (from before this world state)
			send(a_player.key, Protocol::Encode(refusal), true);
		}
	}

	void ServerRun::giveWorldState(Player& a_player, std::uint32_t a_containerFrom)
	{
		if (a_player.worldStateOwed) {
			a_player.owedFrom = (std::min)(a_player.owedFrom, a_containerFrom);
			return;
		}
		if (allowWorldState(a_player)) {
			sendWorldState(a_player.key, a_containerFrom);
			sendCaughtUp(a_player);
			sendShorts(a_player, a_containerFrom);
			a_player.worldStale = false;
			return;
		}
		a_player.worldStateOwed = true;
		a_player.owedFrom = a_containerFrom;
		log(std::format("server: player {} has asked for the world too often; sending it when their budget refills", a_player.id));
	}

	// What a game's world was made from: the host's goes to every friend who said theirs, now or later, whose own game judges whether
	// its things may go into the pile (StashWorld::Related). One that never gets there keeps them out.
	void ServerRun::handleWorldOrigin(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!a_player.welcomed || !allowEvent(a_player)) {
			return;
		}
		auto origin = Protocol::DecodeWorldOrigin(a_data);
		if (!origin) {
			return;
		}
		a_player.origin = std::move(origin);
		for (const auto& [key, other] : players) {
			if (!other.welcomed || !other.origin) {
				continue;
			}
			if (a_player.local && !other.local) {
				send(key, Protocol::Encode(*a_player.origin), true);
			} else if (!a_player.local && other.local) {
				send(a_player.key, Protocol::Encode(*other.origin), true);
			}
		}
	}

	// Not counted against the event budget, as a drop's reports aren't: the picker's game has the item already, so a report
	// dropped here leaves it lying in everyone else's world too. A flood is held by the share and the table's own limit.
	void ServerRun::handlePickup(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!a_player.welcomed) {
			return;
		}
		auto pickup = Protocol::DecodeRefPickedUp(a_data);
		if (!pickup || !Protocol::IsShareableRef(pickup->refId) || pickedUp.size() >= maxWorldEntries || pickedUp.contains(pickup->refId) ||
			!withinShare(a_player, kPickups)) {
			return;
		}
		// The picker is the sender, whatever the report says: each receiving game judges a live pickup by where that player's
		// stand-in is (WorldSync::ApplyRemotePickup). Not judged here: a pickup kept through a lost link comes after its picker
		// has moved on (LinkOutbox), and one dropped here would be dropped from the session for good. The place goes on as
		// the picker's game said it.
		pickup->playerId = a_player.id;
		pickedUp.emplace(pickup->refId, a_player.id);
		objectPlaces.Forget(pickup->refId);  // in someone's pockets now, at no place
		++budgetOf(a_player).added[kPickups];
		noteFill(kPickups, pickedUp.size());
		touched();
		broadcast(Protocol::Encode(*pickup, Protocol::MessageType::kRefPickedUp), true, a_player.key);
	}

	void ServerRun::handleRefState(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		const auto state = Protocol::DecodeRefState(a_data);
		if (!state || !Protocol::IsShareableRef(state->refId)) {
			return;
		}
		// Whether it was locked at the session's first word of it, for a session that goes back to before that (RefState::Mark).
		auto mark = Protocol::RefState::kPlain;
		if (const auto known = refStates.find(state->refId); known != refStates.end()) {
			mark = known->second.mark != Protocol::RefState::kPlain ? Protocol::RefState::kWasLocked : Protocol::RefState::kPlain;
		} else if (state->mark == Protocol::RefState::kWasLocked && state->locked == Protocol::RefState::kNo) {
			mark = Protocol::RefState::kWasLocked;
		}
		// A door the session doesn't know yet takes a place in the table, and from the player's share.
		if (!refStates.contains(state->refId)) {
			if (refStates.size() >= maxWorldEntries || !withinShare(a_player, kRefStates)) {
				return;
			}
			++budgetOf(a_player).added[kRefStates];
			noteFill(kRefStates, refStates.size() + 1);
		}
		auto& stored = refStates[state->refId];
		if (stored.SameState(*state)) {
			// An unlock goes to the others all the same. The thing may have locked again in every game since the session heard it
			// was open (a cell reset, a script), and a press on a lock that stays locked is said to nobody (DoorShare::StaysLocked):
			// one player picked it, and it stayed locked for the friend (the Super-Duper Mart's safe, the rig, 2026-12-27).
			if (state->locked == Protocol::RefState::kNo) {
				Protocol::RefState again = *state;
				again.playerId = a_player.id;
				again.mark = Protocol::RefState::kPlain;
				broadcast(Protocol::Encode(again, Protocol::MessageType::kRefStateChanged), true, a_player.key);
			}
			return;
		}
		stored = *state;
		touched();
		stored.playerId = 0;  // a world state names nobody: a joiner takes it as it is
		stored.mark = mark;
		Protocol::RefState relayed = *state;
		relayed.playerId = a_player.id;  // the others take it only if this player is near the thing
		relayed.mark = Protocol::RefState::kPlain;
		broadcast(Protocol::Encode(relayed, Protocol::MessageType::kRefStateChanged), true, a_player.key);
		// The reporter hears the session's answer too, as a world state (nobody's, so their game takes it as it is):
		// two players working the same door at the same moment each hear the other's report after sending their own,
		// and the one the server heard last would otherwise keep the other's state while the session, and everyone
		// else, keeps theirs. A report that stands is a repeat of what their game knows (DoorShare::Book), so it costs
		// them nothing.
		Protocol::RefState answer = stored;
		answer.mark = Protocol::RefState::kPlain;
		send(a_player.key, Protocol::Encode(answer, Protocol::MessageType::kRefStateChanged), true);
	}

	// The player's game is in VATS or not, and runs at this time multiplier (src/game/VatsTime.h): the table goes to the
	// others on each change. Their game paces it (at once for VATS up or down, else ten a second at most) and says it
	// again every few seconds, so one the event cap dropped is not lost; the same word again is told to nobody.
	void ServerRun::handleTimeScale(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!a_player.welcomed || !allowEvent(a_player)) {
			return;
		}
		const auto report = Protocol::DecodeTimeScale(a_data);
		if (!report) {
			return;
		}
		const auto before = timeScales.Table(groupVatsSpeed);
		const auto old = std::ranges::find(before.players, a_player.id, &Protocol::TimeScale::playerId);
		const bool wasVats = old != before.players.end() && (old->flags & Protocol::kTimeVats) != 0;
		if (!timeScales.Report(a_player.id, report->flags, report->multiplier, report->playerFactor)) {
			return;
		}
		if (const bool vats = (report->flags & Protocol::kTimeVats) != 0; vats != wasVats) {
			log(std::format("server: player {} {} VATS (x{:.2f}; {} in VATS{})", a_player.id, vats ? "in" : "out of", report->multiplier, timeScales.InVats(),
				groupVatsSpeed > 0.0f ? std::format(", group slow motion {}", timeScales.InVats() ? "on" : "off") : ""));
		}
		broadcast(Protocol::Encode(timeScales.Table(groupVatsSpeed)), true, a_player.key);
	}

	// The session's clock is the host's: the host's own game, else the player here longest.
	void ServerRun::handleTime(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		const bool named = !a_player.local && clockKeeper && std::ranges::any_of(players, [&](const auto& a_entry) {
			return a_entry.second.welcomed && a_entry.second.id == *clockKeeper;
		});
		for (const auto& [key, other] : players) {
			if (!other.welcomed || key == a_player.key) {
				continue;
			}
			if (other.local > a_player.local) {
				return;  // the host's own game is here: its clock is the session's
			}
			if (other.local == a_player.local && (named ? other.id == *clockKeeper : other.id < a_player.id)) {
				return;
			}
		}
		auto time = Protocol::DecodeWorldTime(a_data);
		if (!time) {
			return;
		}
		time->playerId = a_player.id;
		if (a_player.local) {
			clockPace.Took(a_player.id, *time);
		} else {
			const auto clamped = clockPace.Clamped();
			*time = clockPace.Take(a_player.id, *time, Clock::now());
			if (clockPace.Clamped() != clamped) {
				refusedOnce(a_player, "clock moving on faster than sleeping does", std::format("day {:.2f} hour {:.2f}: the others follow it at most a day in ten minutes",
					time->daysPassed, time->gameHour));
			}
		}
		worldTime = *time;
		broadcast(Protocol::Encode(*time, Protocol::MessageType::kWorldTime), false, a_player.key);
	}

	// How a radio station is in the player's game, and what it plays there if it leads (common/RadioBook.h). Their game says it again
	// every few seconds, so one the event cap dropped is not lost.
	void ServerRun::handleRadio(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		// With the shared radio off the Pip-Boys are only written down, for when the host turns it on.
		const auto report = Protocol::DecodeRadioState(a_data);
		if (report && report->kind == Protocol::RadioState::kPipBoy) {
			if (const auto told = pipBoys.Report(a_player.id, *report); told && options.sharedRadio) {
				broadcast(Protocol::Encode(*told, Protocol::MessageType::kRadio), true, a_player.key);
			}
			return;
		}
		if (report && report->kind == Protocol::RadioState::kTape) {
			if (const auto told = tapes.Report(a_player.id, *report, Clock::now()); told && options.sharedRadio) {
				broadcast(Protocol::Encode(*told, Protocol::MessageType::kRadio), true, a_player.key);
			}
			return;
		}
		if (!report || !options.sharedRadio) {
			return;
		}
		std::vector<RadioBook::Word> words;
		if (!radio.Report(a_player.id, a_player.local, *report, Clock::now(), words)) {
			refusedOnce(a_player, "radio station", std::format("{:08X}: they listen to {} already", report->source, Protocol::MAX_RADIO_STATIONS_PER_PLAYER));
			return;
		}
		tellRadio(words);
	}

	void ServerRun::handleActivation(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		auto activation = Protocol::DecodeActivation(a_data);
		if (!activation) {
			return;
		}
		activation->playerId = a_player.id;
		if (!Protocol::IsRuntimeRef(activation->refId)) {
			broadcast(Protocol::Encode(*activation, Protocol::MessageType::kActivation), true, a_player.key);
			return;
		}
		// A press on a copy of someone's built piece (src/game/BuiltUse.h), named by the key the session keeps the piece
		// under: to the builder's game alone, which presses its own piece. Never one of the sender's own (their game uses
		// it itself), one the session doesn't keep as built, or one of another world of the builder's (WorkshopStore::
		// BuilderFor names it so to them: their game has nothing of it).
		const auto key = activation->builder;
		if (key == Protocol::BUILT_ELSEWHERE || WorkshopStore::PlayerOf(key) == a_player.id || !workshop.Built().contains({ key, activation->refId })) {
			return;
		}
		Player* const builder = playerById(WorkshopStore::PlayerOf(key));
		if (!builder || !builder->welcomed) {
			return;
		}
		activation->builder = workshop.BuilderFor({ key, activation->refId }, builder->id, builder->characterKnown ? drops.CharacterOf(builder->id) : 0);
		if (activation->builder != builder->id) {
			return;
		}
		send(builder->key, Protocol::Encode(*activation, Protocol::MessageType::kActivation), true);
	}

	// A loose object in the player's hands (ObjectMovers: the first grab wins). Refused, they are told who holds it, so
	// their game lets go of its copy. Unreliable, on a budget of its own: a game sends 15 a second while holding.
	void ServerRun::handleObjectHold(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!a_player.welcomed) {
			return;
		}
		const auto now = Clock::now();
		a_player.rate.Roll(now);
		if (++a_player.rate.objectHolds > Protocol::HOLDS_PER_SECOND) {
			return;
		}
		auto hold = Protocol::DecodeObjectHold(a_data);
		if (!hold) {
			return;
		}
		hold->playerId = a_player.id;
		switch (objectMovers.Hold(*hold, a_player.id, now)) {
		case ObjectMovers::Verdict::kRelay:
			broadcast(Protocol::Encode(*hold, Protocol::MessageType::kObjectHeld), false, a_player.key);
			break;
		case ObjectMovers::Verdict::kRefused:
			if (const auto holder = objectMovers.Holder(hold->refId, now)) {
				send(a_player.key, Protocol::Encode(*holder, Protocol::MessageType::kObjectHeld), true);
			}
			break;
		case ObjectMovers::Verdict::kDropped:
			break;
		}
	}

	// An object the player let go of, or that came to rest after they moved it: to the others, unless another player
	// moves it now (ObjectMovers). A joiner's budget (kept across rejoining) bounds a flood of made-up ones. Where it came
	// to rest is kept (objectPlaces), for a game that loads it later. An object the session has no place for yet takes one
	// from the player's share: a full Places forgets the one moved longest ago, so past it a joiner's made-up objects
	// would push out the host's. Theirs past it still go to the others, as a door's state does.
	// A rest refused for another player's (two games claimed one rest: a friend stood in the pile a grenade threw about,
	// and their copy went on moving after the first rest placed it) is answered with the first player's rest, to this
	// player alone, so their copy goes where the session has it; one refused for a hold is answered as a refused grab is.
	void ServerRun::handleObjectRest(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		auto rest = Protocol::DecodeObjectRest(a_data);
		const auto now = Clock::now();
		if (!rest || !budgetOf(a_player).objectRests.Take(now)) {
			return;
		}
		rest->playerId = a_player.id;
		switch (objectMovers.Rest(*rest, a_player.id, now)) {
		case ObjectMovers::Verdict::kRelay:
			broadcast(Protocol::Encode(*rest, Protocol::MessageType::kObjectRested), true, a_player.key);
			if (rest->kind != Protocol::ObjectRestKind::kRest || pickedUp.contains(rest->refId)) {
				return;
			}
			// Only an object this player's share has not paid for before is charged: one the table forgot (a full Places
			// drops the one moved longest ago, and a grenade's blast adds dozens) comes back for nothing.
			if (!objectPlaces.Find(rest->refId)) {
				auto& budget = budgetOf(a_player);
				if (!a_player.local && !budget.placedObjects.contains(rest->refId)) {
					if (!withinShare(a_player, kObjectPlaces)) {
						return;
					}
					budget.placedObjects.insert(rest->refId);
					++budget.added[kObjectPlaces];
				}
			}
			objectPlaces.Rested(*rest);
			touched();
			break;
		case ObjectMovers::Verdict::kRefused:
			if (rest->kind != Protocol::ObjectRestKind::kRest) {
				break;
			}
			if (const auto theirs = objectMovers.LastRest(rest->refId, now)) {
				send(a_player.key, Protocol::Encode(*theirs, Protocol::MessageType::kObjectRested), true);
			} else if (const auto holder = objectMovers.Holder(rest->refId, now)) {
				send(a_player.key, Protocol::Encode(*holder, Protocol::MessageType::kObjectHeld), true);
			}
			break;
		case ObjectMovers::Verdict::kDropped:
			break;
		}
	}

	void ServerRun::handleExplosion(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		auto explosion = Protocol::DecodeExplosion(a_data);
		if (!explosion) {
			return;
		}
		// Only near where the reporter is, or near another player in the same space: an explosion an NPC of the reporter's
		// game set off far from its own player but beside a friend's hurts that friend in their game alone (only a player's
		// own game deals their blows), so the reporter sends it wherever any player could be hit (WeaponFire's
		// NearestPlayer). Far from everyone it is no report: one is otherwise a way to set off anything anywhere. A player
		// who hasn't said where they are yet is near nothing. (Each game also judges the explosion itself: WeaponFire's
		// ApplyExplosion.)
		const auto now = Clock::now();
		if (!a_player.hasState) {
			return;
		}
		const auto near = [&](const Player& a_near, bool a_sameSpace) {
			if (!a_near.hasState || (a_sameSpace && (a_near.state.cell != explosion->cell || a_near.state.worldspace != explosion->worldspace))) {
				return false;
			}
			const float dx = explosion->x - a_near.state.x;
			const float dy = explosion->y - a_near.state.y;
			const float dz = explosion->z - a_near.state.z;
			return dx * dx + dy * dy + dz * dz <= EXPLOSION_RANGE * EXPLOSION_RANGE;  // NaN fails
		};
		if (!near(a_player, false) && std::ranges::none_of(players, [&](const auto& a_entry) { return a_entry.first != a_player.key && a_entry.second.welcomed && near(a_entry.second, true); })) {
			return;
		}
		if (!a_player.local) {
			if (!budgetOf(a_player).rates.explosions.Take(now) || !joinersExplosions.Take(now)) {
				auto& budget = budgetOf(a_player);
				++budget.explosionsDropped;
				if (now - budget.explosionsLogged >= BUDGET_LOG_INTERVAL) {
					budget.explosionsLogged = now;
					log(std::format("server: player {} reports explosions faster than anyone throws; dropping them until their budget refills ({} dropped since the last such line)", a_player.id, std::exchange(budget.explosionsDropped, 0)));
				}
				return;
			}
		}
		explosion->playerId = a_player.id;
		broadcast(Protocol::Encode(*explosion, Protocol::MessageType::kExplosion), true, a_player.key);  // reliable: see EXPLOSION_RANGE
	}

	// Destructible objects the player's game damaged past a stage (a car they shot, a barrel their grenade blew). The
	// session keeps each one's lowest health and destroyed for good; only news is relayed (one a friend's report already
	// took further is dropped), so a wreck is never mended and the same stage never comes twice. Each new object takes a
	// place in the table, and from the player's share. Its explosion goes with it whoever reports it, with no window after
	// a shot and the explosion budget not spent: each game sets its own off with the stage, and deals its blows on the
	// NPCs it runs, so a stage passed on without it was a blow dealt nowhere (docs/DESIGN.md, "Who sets off an
	// explosion"). A generous budget of its own (STAGE_EXPLOSIONS_PER_SECOND) bounds only a broken or modified game. A
	// stage comes once in the session, for an object near its reporter (each game's copy of a burning car burns on its
	// own, so a friend who never shot can pass a stage first).
	void ServerRun::handleDestruction(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		const auto report = Protocol::DecodeDestructions(a_data);
		if (!report || !a_player.hasState) {
			return;
		}
		const auto now = Clock::now();
		Protocol::Destructions relayed{ a_player.id, {} };
		for (const auto& entry : report->entries) {
			// Only an object near where the reporter is (where the session first heard it stands, once it has): a report
			// is otherwise a way to wreck any car, and set it off, at anyone.
			auto       it = destructions.find(entry.refId);
			const bool placed = it != destructions.end() && (it->second.cell != 0 || it->second.worldspace != 0);
			const auto& at = placed ? it->second : entry;
			if (!nearPlayer(a_player, at.cell, at.worldspace, at.x, at.y, at.z, DESTRUCTION_RANGE)) {
				continue;
			}
			if (it == destructions.end()) {
				if (destructions.size() >= maxWorldEntries || !withinShare(a_player, kDestructions)) {
					continue;
				}
				++budgetOf(a_player).added[kDestructions];
				noteFill(kDestructions, destructions.size() + 1);
				it = destructions.emplace(entry.refId, Protocol::Destruction{ entry.refId, entry.health, entry.destroyed, false, entry.cell, entry.worldspace, entry.x, entry.y, entry.z }).first;
			} else {
				auto& stored = it->second;
				const bool lower = entry.health < stored.health;
				const bool newlyDestroyed = entry.destroyed && !stored.destroyed;
				if (!placed) {
					// Known from the session file, which keeps no positions: where it stands from now on.
					stored.cell = entry.cell, stored.worldspace = entry.worldspace, stored.x = entry.x, stored.y = entry.y, stored.z = entry.z;
				}
				if (!lower && !newlyDestroyed) {
					continue;
				}
				stored.health = (std::min)(stored.health, entry.health);
				stored.destroyed = stored.destroyed || entry.destroyed;
			}
			touched();
			auto out = it->second;
			out.explode = entry.explode && (a_player.local || budgetOf(a_player).rates.stageExplosions.Take(now));
			relayed.entries.push_back(out);
		}
		if (!relayed.entries.empty()) {
			broadcast(Protocol::Encode(relayed, Protocol::MessageType::kDestructions), true, a_player.key);
		}
	}

	// A world trap spent in the reporter's game (TrapState): kept, first come first kept (a take still replaces a disarm),
	// and passed on to everyone else live, so each game whose copy is still armed sets it off there. Only one near where
	// the reporter is (where the session has it, once it has it): a report is otherwise a way to set off any mine at
	// anyone. One taken or disarmed is one the reporter stood at. (Each game judges it again: TrapRules::Live, from where
	// the trap and the reporter's stand-in are there.)
	void ServerRun::handleTrap(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		auto trap = Protocol::DecodeTrapState(a_data);
		if (!trap || !a_player.hasState) {
			return;
		}
		const auto  known = traps.find(trap->refId);
		const auto& at = known != traps.end() ? known->second : *trap;
		const bool  wentOff = trap->state == Protocol::TrapState::kFired || trap->state == Protocol::TrapState::kSprung;
		const float reach = wentOff ? TRAP_RANGE : TRAP_REACH;
		if (!nearPlayer(a_player, at.cell, at.worldspace, at.x, at.y, at.z, reach)) {
			return;
		}
		// A pressure plate going off: news for whoever is there now, and nothing to keep, as it is set again. One a player
		// disarmed goes off no more.
		if (trap->state == Protocol::TrapState::kSprung) {
			if (known == traps.end()) {
				trap->playerId = a_player.id;
				broadcast(Protocol::Encode(Protocol::TrapStates{ true, { *trap } }), true, a_player.key);
			}
			return;
		}
		if (!Protocol::TrapSupersedes(trap->state, known != traps.end() ? std::optional{ known->second.state } : std::nullopt)) {
			return;
		}
		if (known == traps.end()) {
			if (traps.size() >= maxWorldEntries || !withinShare(a_player, kTraps)) {
				return;
			}
			++budgetOf(a_player).added[kTraps];
			noteFill(kTraps, traps.size() + 1);
		} else {
			trap->cell = at.cell, trap->worldspace = at.worldspace, trap->x = at.x, trap->y = at.y, trap->z = at.z;  // where it is stays where it was
		}
		trap->playerId = a_player.id;
		traps[trap->refId] = *trap;
		touched();
		broadcast(Protocol::Encode(Protocol::TrapStates{ true, { *trap } }), true, a_player.key);
	}

	// Map markers: only what's new to the session is passed on, and only what a game in play could have found. The server
	// has no game data, so it can't tell a map marker from another reference: each game applies only references that are
	// map markers there (MapShare's ApplyNow). What it checks: the reporter's game is in the world (it said where it is; a
	// game reports only while it plays), each reference is of a plugin the session has, and a joiner adds new places and
	// flags at play's pace and up to their share (MARKER_BURST, Protocol::MAX_MARKERS_PER_PLAYER).
	void ServerRun::handleMarkers(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		const auto found = Protocol::DecodeMarkers(a_data);
		if (!found) {
			return;
		}
		if (!a_player.hasState) {
			refusedOnce(a_player, "map markers before their game said where they are", std::format("{} marker(s)", found->markers.size()));
			return;
		}
		const auto             now = Clock::now();
		auto&                  budget = budgetOf(a_player);
		Protocol::MarkersFound news{ a_player.id, {} };
		for (const auto& marker : found->markers) {
			const auto it = markers.find(marker.refId);
			const bool known = it != markers.end();
			if (known && (marker.flags & ~it->second) == 0) {
				continue;  // nothing new: costs nothing
			}
			if (!known && markers.size() >= Protocol::MAX_SESSION_MARKERS) {
				continue;
			}
			if (!ofSessionPlugin(marker.refId)) {
				refusedOnce(a_player, "map marker of a plugin the session doesn't have", std::format("{:08X}", marker.refId));
				continue;
			}
			if (!a_player.local) {
				if (!known && budget.markersAdded >= Protocol::MAX_MARKERS_PER_PLAYER) {
					refusedOnce(a_player, "map markers past their share", std::format("{:08X} (they added {} this run)", marker.refId, budget.markersAdded));
					continue;
				}
				if (!spend(a_player, &RateBudget::markers, now)) {
					refusedOnce(a_player, "map markers past their budget", std::format("{:08X} (and any more until it refills)", marker.refId));
					continue;
				}
				budget.markersAdded += known ? 0 : 1;
			}
			auto& flags = markers[marker.refId];
			flags |= marker.flags;
			touched();
			news.markers.push_back({ marker.refId, flags });
		}
		if (!news.markers.empty()) {
			broadcast(Protocol::Encode(news, Protocol::MessageType::kMarkersFound), true, a_player.key);
		}
	}

	// Tells the others a player loaded a save (kPlayerReloaded), or owes it until Options::reloadToldEvery after the last.
	void ServerRun::tellReloaded(Player& a_player, Clock::time_point a_now)
	{
		if (a_player.reloadToldAt != Clock::time_point{} && a_now - a_player.reloadToldAt < options.reloadToldEvery) {
			a_player.reloadOwed = true;
			return;
		}
		a_player.reloadOwed = false;
		a_player.reloadToldAt = a_now;
		broadcast(Protocol::Encode(Protocol::PlayerReloaded{ a_player.id }), true, a_player.key);
	}

	void ServerRun::handleWorldRequest(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		// Its world was just loaded, and is stale until a world state is sent to it (see handleClaims).
		if (!a_player.welcomed) {
			return;
		}
		a_player.worldAskedAt = Clock::now();
		a_player.worldStale = true;
		const auto request = Protocol::DecodeWorldRequest(a_data);
		// A gap asked for again (a change still missing) leaves its world as it is: what its game lists stays fresh, and nothing
		// it did at storage others keep is left unsettled.
		const bool gap = request && request->reason == Protocol::WorldRequest::kGap;
		if (!gap) {
			// What its game keeps in storage closes to friends until its loaded world lists it again (StorageBook::Stale), and
			// what it does at storage others keep waits for its settle after this world state (handleStorageSettle).
			forgetLinks(a_player);
			tellViewsClosed(storage.Stale(a_player.id));
			closeOwnViews(a_player);
		}
		++a_player.worldAsked;  // the world state that answers it carries the count either way (Protocol::StorageCaughtUp)
		if (!gap) {  // a load (or a request that doesn't decode)
			freeChoicesOf(a_player.id);
			endTogether(a_player, 0);
			a_player.storageSettled = !options.rules.KeepsStorage();
			// The others' games send their radiant runs going again: the loaded game knows none of them now. At most once in
			// Options::reloadToldEvery for a player (a game asking over and over has every other game resend its runs); one asked
			// for sooner goes when that time is up (a second load at once threw away what the first had resent).
			tellReloaded(a_player, Clock::now());
			// A frame lent to them goes back as it was lent: the loaded game no longer wears it (FrameLoan::AfterLoad). Not at a
			// gap: its game still wears the frame, and an ended loan would leave the frame its owner's no more under them.
			// Nor is a placed frame they lent the lent one any more: their loaded game has it where its save does. (One shared as a
			// spawn ends with its spawn.)
			endLoans([&](const Protocol::FrameLending& a_loan) {
				return a_loan.borrowerId == a_player.id || (a_loan.ownerId == a_player.id && !Protocol::IsSpawnRef(a_loan.spawnId));
			});
			// A plugin NPC's vendor factions: what its game said was of the world it threw away (its game tells the loaded
			// world's afresh, NpcSync::SendVendors), and it forgot the others' word at the load (NpcSync::OnGameLoaded): told
			// the union again, so a friend's store is on its settler once more.
			forgetVendorWord(a_player.id);
			std::vector<Protocol::NpcIdentity> vendorLists;
			for (const auto& [ref, identity] : npcIdentities) {
				if (identity.mask == 0 && (identity.flags & Protocol::NpcIdentity::kVendorFactions) != 0) {
					vendorLists.push_back(identity);
					if (vendorLists.size() == Protocol::MAX_IDENTITIES_PER_PACKET) {
						send(a_player.key, Protocol::Encode(vendorLists), true);
						vendorLists.clear();
					}
				}
			}
			if (!vendorLists.empty()) {
				send(a_player.key, Protocol::Encode(vendorLists), true);
			}
		}
		// Not counted against the event budget: its game asks once after a load and never again, so one dropped
		// in a busy second (a scrap-all, a big "take all") left its world without the session's changes and
		// the others' building until it rejoined. The world-state budget holds a game asking too often.
		if (request && !gap) {
			// A loaded world: whose it is, their record (sent after this request, not after a gap's) says.
			a_player.characterKnown = false;
			a_player.untagged.clear();
			a_player.ownListOwed = true;
			if (a_player.local) {
				pile.HostLoaded(request->sessionId == sessionId ? request->containerFrom : 0, containerChanges);
				pileDone = 0;
				pileWaiting.clear();
			}
		}
		if (request) {
			giveWorldState(a_player, request->sessionId == sessionId ? request->containerFrom : 0);
			// The copies of what others built went with the world the game threw away: they come with the
			// world state, and wait with it while it is owed.
			if (a_player.worldStateOwed) {
				a_player.workshopOwed = true;
			} else {
				sendWorkshop(a_player);
			}
		}
	}

	// What a player's Pip-Boy plays, told to the others: as it is, or silent (the shared radio turned off; the books keep it).
	void ServerRun::tellPipBoy(const Player& a_player, bool a_plays)
	{
		const auto tell = [&](const std::optional<Protocol::RadioState>& a_state) {
			if (a_state) {
				broadcast(Protocol::Encode(*a_state, Protocol::MessageType::kRadio), true, a_player.key);
			}
		};
		if (!a_plays) {
			auto silentRadio = pipBoys;
			auto silentTape = tapes;
			tell(silentRadio.Left(a_player.id));
			tell(silentTape.Left(a_player.id));
			return;
		}
		for (const auto& states : { pipBoys.All(), tapes.All(Clock::now()) }) {
			for (const auto& state : states) {
				if (state.playerId == a_player.id) {
					tell(state);
				}
			}
		}
	}
}
