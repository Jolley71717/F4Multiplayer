#include "server/ServerRun.h"

// Settlements: building, what waits for the host, power, damage, racks, settlers and attacks.

namespace ServerParts
{
	// Who may build at the host's settlements (SessionRules::whoBuilds). The host's own game always may. A friend whose game
	// gave no identity can't be told from another, so they are never a chosen one.
	bool ServerRun::chosenBuilder(const Player& a_player)
	{
		return a_player.helloId != 0 && builders.contains(a_player.helloId);
	}

	bool ServerRun::mayBuild(const Player& a_player)
	{
		if (a_player.local) {
			return true;
		}
		switch (options.rules.Clamped().whoBuilds) {
		case Protocol::BuildRule::kEveryone:
			return true;
		case Protocol::BuildRule::kChosen:
			return chosenBuilder(a_player);
		case Protocol::BuildRule::kHostOnly:
			break;
		}
		return false;
	}

	// Told to the player it is about, and to the host's own game.
	void ServerRun::tellBuildRight(const Player& a_player)
	{
		const auto packet = Protocol::Encode(Protocol::BuildRight{ a_player.id, mayBuild(a_player), chosenBuilder(a_player) });
		for (auto& [key, other] : players) {
			if (other.welcomed && !other.kicked && (key == a_player.key || other.local)) {
				send(key, packet, true);
			}
		}
	}

	// Everything built and scrapped at settlements so far, by anyone (their builder may be gone), in
	// batches; not what the player built themselves, under their own id or a builder id of one of their characters
	// (WorkshopStore::PlayerOf). Sent on joining, and again when they load a save: the copies their game had made went
	// with the world it had before the load.
	void ServerRun::sendWorkshop(const Player& a_player)
	{
		std::vector<Protocol::WorkshopItem> batch;
		workshop.ForEach([&](const WorkshopStore::Key& a_key, const Protocol::WorkshopItem& a_item) {
			if (WorkshopStore::PlayerOf(a_key.first) == a_player.id) {
				return;
			}
			// A piece of the host's that a friend scrapped, stored or moved while the host is away: as the others see it already.
			const auto shown = a_player.local || hostsPlayerId == 0 || WorkshopStore::PlayerOf(a_key.first) != hostsPlayerId || Protocol::IsShareableRef(a_key.second) ?
			                       std::nullopt :
			                       waitingBuilds.ShownOf(a_key.second);
			if (shown && shown->op != Protocol::WorkshopRequestOp::kMove) {
				return;
			}
			batch.push_back(a_item);
			if (shown) {
				std::ranges::copy(shown->position, batch.back().position);
				std::ranges::copy(shown->rotation, batch.back().rotation);
			}
			if (batch.size() == Protocol::MAX_ACTORS_PER_PACKET) {
				send(a_player.key, Protocol::Encode(batch), true);
				batch.clear();
			}
		});
		if (!batch.empty()) {
			send(a_player.key, Protocol::Encode(batch), true);
		}
	}

	// What the session keeps as built by the player themselves in the world their game plays now, for it to look for there
	// (WorkshopAudit): it answers with what it lacks (kReportWorkshopGone), and that goes for everyone, and with what it has
	// again of what it lacked (kLost), which comes back. Sent once their record after the welcome or a load says whose world
	// it is (the player ID is the PC's: another character's world has none of the first's pieces): a save from before a
	// piece was built has none of it.
	void ServerRun::sendOwnWorkshop(const Player& a_player)
	{
		if (!a_player.characterKnown) {
			return;
		}
		const auto own = workshop.BuiltBy(a_player.id, drops.CharacterOf(a_player.id));
		Protocol::ForEachChunk(own, Protocol::MAX_ACTORS_PER_PACKET, [&](auto a_first, auto a_last, bool) {
			send(a_player.key, Protocol::Encode(std::vector<Protocol::WorkshopItem>(a_first, a_last), Protocol::MessageType::kOwnWorkshopItems), true);
		});
	}

	// What waits for the host's game (WaitingBuilds): what a player who is back is told of the pieces in their world. A player
	// whose world isn't known yet hears as it is (handleDropRecord).
	void ServerRun::tellWaitingPieces(const Player& a_player, std::uint32_t a_only)
	{  // (a_only: that piece alone)
		if (!a_player.characterKnown) {
			return;
		}
		auto theirs = waitingBuilds.For(a_player.id, drops.CharacterOf(a_player.id));
		std::erase_if(theirs, [&](const auto& a_piece) { return a_only != 0 && a_piece.piece.ref != a_only; });
		Protocol::ForEachChunk(theirs, Protocol::MAX_WAITING_PIECES_PER_PACKET, [&](auto a_first, auto a_last, bool) {
			Protocol::WaitingPieces word{ hostsPlayerId, {} };
			for (auto it = a_first; it != a_last; ++it) {
				using State = Protocol::WaitingPiece::State;
				word.pieces.push_back({ it->piece.ref, it->gone ? State::kGone : it->made != 0 ? State::kMade : State::kWaits, it->workshop, it->base, it->position, it->rotation, it->made });
			}
			send(a_player.key, Protocol::Encode(word), true);
		});
	}

	// Carries out what a change of the waiting list calls for: the askers answered, the others shown what changed.
	void ServerRun::carryOut(const WaitingBuilds::Out& a_out)
	{
		touched();
		const auto linked = [&](const WaitingBuilds::Asker& a_asker) {
			const auto it = players.find(a_asker.link);
			return a_asker.link != 0 && it != players.end() && it->second.welcomed && !it->second.kicked && it->second.id == a_asker.player;
		};
		// A friend's piece the session keeps as theirs, by the reference in their world (WorkshopStore::BuilderOf: their second
		// character's is kept apart), and a new word of it to everybody.
		const auto say = [&](const WaitingBuilds::Piece& a_piece, bool a_gone, const std::array<float, 3>* a_position, const std::array<float, 3>* a_rotation) {
			const auto kept = workshop.Built().find({ workshop.BuilderOf(a_piece.player, a_piece.character, a_piece.ref), a_piece.ref });
			if (kept == workshop.Built().end() || (a_piece.character != 0 && kept->second.character != 0 && kept->second.character != a_piece.character)) {
				return;
			}
			auto item = kept->second;
			item.playerId = a_piece.player;
			item.op = a_gone ? Protocol::WorkshopOp::kScrapped : Protocol::WorkshopOp::kPlaced;
			if (a_position && a_rotation) {
				std::ranges::copy(*a_position, item.position);
				std::ranges::copy(*a_rotation, item.rotation);
			}
			const auto outcome = workshop.Report(item);
			if (!outcome.relay) {
				return;
			}
			item.playerId = outcome.builder;
			broadcast(Protocol::Encode(item, Protocol::MessageType::kWorkshopItem), true, keyOfPlayer(a_piece.player));  // (its builder hears of it by kWaitingPieces, or an answer)
			if (a_gone) {
				if (const auto known = workshopBudgets.find(a_piece.player); known != workshopBudgets.end()) {
					if (const auto budget = budgets.find(known->second); budget != budgets.end()) {
						auto& theirs = budget->second.added[kWorkshop];
						theirs -= (std::min)(theirs, std::size_t{ 1 });
					}
				}
				builtGone({ item.playerId, item.refId });
				giftsHolderGone(item.refId, item.playerId, std::array<float, 3>{ item.position[0], item.position[1], item.position[2] });
			}
		};
		std::set<std::uint32_t> told;  // players to be told of their pieces by reference: this run of their game never asked for them, or another friend moved them
		for (const auto& owed : a_out.owed) {
			// Answered below, if the game that asked is still here: it takes its own piece over then, and says so.
			const bool heard = std::ranges::any_of(a_out.tells, [&](const auto& a_tell) {
				return a_tell.op == Protocol::WorkshopRequestOp::kBuild && a_tell.asker.player == owed.piece.player && a_tell.ref == owed.made && linked(a_tell.asker);
			});
			// Kept either way until their game says so: it may crash first.
			waitingBuilds.Owe(owed);
			if (!heard) {
				told.insert(owed.piece.player);
			}
			if (!owed.gone) {
				say(owed.piece, true, nullptr, nullptr);  // the host's piece stands for it from now on
			}
		}
		for (const auto& piece : a_out.withdrawn) {
			say(piece, true, nullptr, nullptr);
		}
		for (const auto& moved : a_out.moved) {
			say(moved.piece, false, &moved.position, &moved.rotation);
			told.insert(moved.piece.player);
		}
		for (const auto& shown : a_out.shown) {
			// Only what the host's game built, which the session can show as it is again: a piece the settlement came with changes
			// for everybody once the host's game has done it.
			if (hostsPlayerId == 0 || Protocol::IsShareableRef(shown.ref)) {
				continue;
			}
			const auto kept = workshop.Built().find({ workshop.BuilderOf(hostsPlayerId, drops.CharacterOf(hostsPlayerId), shown.ref), shown.ref });
			if (kept == workshop.Built().end()) {
				continue;
			}
			auto item = kept->second;
			if (!shown.undone && shown.op == Protocol::WorkshopRequestOp::kMove) {
				std::ranges::copy(shown.position, item.position);
				std::ranges::copy(shown.rotation, item.rotation);
			} else if (!shown.undone) {
				item.op = Protocol::WorkshopOp::kScrapped;
			}
			broadcast(Protocol::Encode(item, Protocol::MessageType::kWorkshopItem), true, keyOfPlayer(hostsPlayerId));
		}
		for (const auto& tell : a_out.tells) {
			if (linked(tell.asker)) {
				send(tell.asker.link, Protocol::Encode(Protocol::WorkshopAnswer{ tell.asker.seq, tell.why == Protocol::WorkshopAnswer::Why::kApplied ? hostsPlayerId : 0, tell.op, tell.why, tell.workshop, tell.ref },
					Protocol::MessageType::kWorkshopAnswer), true);
			}
		}
		for (const auto id : told) {
			if (const auto key = keyOfPlayer(id); key != 0) {
				tellWaitingPieces(players.at(key));
			}
		}
	}

	// Something a player built, moved or scrapped at a settlement: everyone else's copy follows.
	void ServerRun::handleWorkshopItem(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		auto item = Protocol::DecodeWorkshopItem(a_data);
		if (!item || item->refId == item->workshop) {
			return;  // a settlement's workbench is never one of its own pieces: kept, it would move or scrap everyone's workbench
		}
		item->playerId = a_player.id;
		// Whose world built it: the one their last record named, or, before their record since their welcome or load came, none
		// yet (tagged when it comes: until then CharacterOf may still be the world they had before the load).
		item->character = a_player.characterKnown ? drops.CharacterOf(a_player.id) : 0;
		// A friend's own piece that waits for the host's game: moved, it is built where it stands now; scrapped or stored, it isn't
		// built at all. One the host's game made meanwhile isn't theirs to report: they are told so again.
		if (!a_player.local && !Protocol::IsShareableRef(item->refId)) {
			const WaitingBuilds::Piece piece{ a_player.id, item->refId, item->character };
			if (item->op == Protocol::WorkshopOp::kPlaced) {
				if (const auto owed = waitingBuilds.OwedOf(piece); owed && owed->base == item->base && WaitingBuilds::Near(owed->position, { item->position[0], item->position[1], item->position[2] })) {
					tellWaitingPieces(a_player, item->refId);
					return;
				}
				if (WaitingBuilds::Out out; waitingBuilds.Moved(piece, item->base, { item->position[0], item->position[1], item->position[2] }, { item->rotation[0], item->rotation[1], item->rotation[2] },
						item->scale, Clock::now(), out)) {
					carryOut(out);
				}
			} else if (WaitingBuilds::Out out; waitingBuilds.Lost(piece, Clock::now(), out)) {
				carryOut(out);
			}
		}
		const bool wasLost = item->op == Protocol::WorkshopOp::kPlaced && workshop.IsLost({ workshop.BuilderOf(item->playerId, item->character, item->refId), item->refId });
		const bool wasApart = WorkshopStore::IsBuilderId(workshop.BuilderOf(a_player.id, item->character, item->refId));
		// Past their share, what they already have kept can still move or go; nothing new is kept.
		if (workshop.Adds(*item) && !withinShare(a_player, kWorkshop)) {
			return;
		}
		// ...and past their share at one settlement (Options::maxWorkshopItemsPerSettlement), nothing new there either.
		if (!a_player.local && workshop.AddsBuilt(*item) &&
			workshop.BuiltAt(a_player.id, item->workshop) >= options.maxWorkshopItemsPerSettlement) {
			refusedOnce(a_player, "building past a settlement's share",
				std::format("{:08X} at workbench {:08X}: {} kept there already", item->refId, item->workshop, options.maxWorkshopItemsPerSettlement));
			return;
		}
		const auto before = workshop.Size();
		const auto outcome = workshop.Report(*item);
		auto&      added = budgetOf(a_player).added[kWorkshop];
		// A move or scrap of a piece of the world took the place of other players' kept moves of it: theirs no longer count
		// against their share, and this one counts against the reporter's (what the store keeps grew by none for it).
		const auto after = workshop.Size() + outcome.replaced.size();
		added = after >= before ? added + (after - before) : added - (std::min)(added, before - after);
		// Theirs is found by the budget they reported with, so one who has left (whose budget is kept for their return) has it
		// back too. The store names a character's builder id; the player is the one it is made from.
		for (const auto owner : outcome.replaced) {
			if (const auto known = workshopBudgets.find(WorkshopStore::PlayerOf(owner)); known != workshopBudgets.end()) {
				if (const auto budget = budgets.find(known->second); budget != budgets.end()) {
					auto& theirs = budget->second.added[kWorkshop];
					theirs -= (std::min)(theirs, std::size_t{ 1 });
				}
			}
		}
		if (outcome.relay && a_player.budgetKey != BudgetKey{}) {
			// At the cap, IDs whose budget is gone make room; then the lowest (the longest-ago joined) goes.
			if (!workshopBudgets.contains(a_player.id) && workshopBudgets.size() >= MAX_BUDGET_KEYS) {
				std::erase_if(workshopBudgets, [&](const auto& a_entry) { return !budgets.contains(a_entry.second); });
				if (workshopBudgets.size() >= MAX_BUDGET_KEYS) {
					workshopBudgets.erase(workshopBudgets.begin());
				}
			}
			workshopBudgets[a_player.id] = a_player.budgetKey;
		}
		// Logged once a run: past the cap, every report would be.
		if (const bool scrap = item->op == Protocol::WorkshopOp::kScrapped; outcome.full && !std::exchange(scrap ? scrapsFullLogged : builtFullLogged, true)) {
			log(std::format("server: the session keeps at most {} {}; not keeping {:08X} from player {}, nor any more", scrap ? MAX_WORLD_SCRAPS : MAX_WORKSHOP_ITEMS,
				scrap ? "scrapped pieces of the world" : "built objects", item->refId, a_player.id));
		}
		if (outcome.relay && item->op == Protocol::WorkshopOp::kPlaced && !a_player.characterKnown && a_player.untagged.size() < MAX_UNTAGGED) {
			a_player.untagged.push_back(item->refId);
		}
		if (outcome.relay && wasLost) {
			log(std::format("server: player {}'s world has {:08X} again, a piece it had lacked: back for everyone", a_player.id, item->refId));
		}
		// A piece whose id a piece of another character of theirs has (the player id is the PC's, and each character's world
		// numbers what it builds on its own) is kept and told apart, as built by that character's builder id: the other
		// character's piece stays everyone's.
		if (outcome.builder != 0) {
			item->playerId = outcome.builder;
		}
		if (!wasApart && outcome.relay && WorkshopStore::IsBuilderId(item->playerId)) {
			log(std::format("server: player {} built {:08X} in another character's world than the piece kept under that id: both are kept, this character's as builder {:08X}",
				a_player.id, item->refId, item->playerId));
		}
		if (outcome.relay) {
			touched();  // relayed: what is kept changed
			// (The host's game telling its pieces again as it comes back doesn't bring one back that friends see moved or gone.)
			if (!a_player.local || item->op != Protocol::WorkshopOp::kPlaced || Protocol::IsShareableRef(item->refId) || !waitingBuilds.ShownOf(item->refId) || waitingBuilds.Asked(item->refId)) {
				broadcast(Protocol::Encode(*item, Protocol::MessageType::kWorkshopItem), true, a_player.key);
			}
		}
		// A container they built that the session's loot named is scrapped: emptied for every game (builtGone).
		if (outcome.relay && item->op == Protocol::WorkshopOp::kScrapped && !Protocol::IsShareableRef(item->refId)) {
			builtGone({ item->playerId, item->refId });
		}
		// The gifts in a container scrapped (one they built, or a piece of the world) fall loose where it stood.
		if (outcome.relay && item->op == Protocol::WorkshopOp::kScrapped) {
			giftsHolderGone(item->refId, Protocol::IsShareableRef(item->refId) ? 0 : item->playerId, std::array<float, 3>{ item->position[0], item->position[1], item->position[2] });
		}
	}

	// Pieces kept as the player's own building that their world no longer has (the answer to kOwnWorkshopItems): gone
	// for everyone, as a scrap of theirs would be. Only their own built pieces: nothing of another player's, no piece of
	// the world, and nothing their game has built since under the same reference ID (WorkshopStore::Gone).
	void ServerRun::handleWorkshopGone(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		auto items = Protocol::DecodeWorkshopItems(a_data);
		if (!items || !a_player.characterKnown) {
			return;  // a world not yet known to be theirs: the answer to a list sent for the world before their load
		}
		const auto                          character = drops.CharacterOf(a_player.id);
		std::vector<Protocol::WorkshopItem> scraps;
		for (auto& item : *items) {
			item.playerId = a_player.id;
			// Theirs waited for the host's game, and the save they play now is from before it: what it cost is theirs again.
			if (WaitingBuilds::Out out; !Protocol::IsShareableRef(item.refId) && waitingBuilds.Lost({ a_player.id, item.refId, character }, Clock::now(), out)) {
				carryOut(out);
			}
			if (auto scrap = workshop.Gone(item, character)) {
				scraps.push_back(*scrap);
			}
		}
		if (scraps.empty()) {
			return;
		}
		auto& added = budgetOf(a_player).added[kWorkshop];
		added -= (std::min)(added, scraps.size());
		touched();
		broadcast(Protocol::Encode(scraps), true, a_player.key);
		log(std::format("server: player {}'s world no longer has {} of the pieces kept as theirs (a save from before they were built): removed for everyone",
			a_player.id, scraps.size()));
		// A container among them that the session's loot named is emptied for every game, as their scrap would (builtGone):
		// their game may give its ID to a new piece (after a crash, an older save loaded).
		for (const auto& scrap : scraps) {
			builtGone({ scrap.playerId, scrap.refId });
			giftsHolderGone(scrap.refId, scrap.playerId, std::array<float, 3>{ scrap.position[0], scrap.position[1], scrap.position[2] });  // its gifts fall loose
		}
	}

	// Which of a player's own workshop pieces their game powers: passed on as theirs, and not kept (the player sends all
	// of them again when someone joins, and now and then). Of a piece the plugins placed, which every game has, only the host's
	// game may speak, and only while the host shares its settlements.
	void ServerRun::handleWorkshopPower(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		auto power = Protocol::DecodePowerStates(a_data);
		if (!power) {
			return;
		}
		if (!a_player.local || !options.rules.sharedWorkshop) {
			std::erase_if(power->entries, [](const Protocol::PowerState& a_entry) { return !Protocol::IsRuntimeRef(a_entry.refId); });
			if (power->entries.empty()) {
				return;
			}
		}
		relayOwnPieces(a_player, *power, Protocol::MessageType::kWorkshopPower);
	}

	// How damaged a player's own workshop pieces are in their game: passed on as theirs, and not kept (the player sends
	// all of them again when someone joins, and now and then). A report names only pieces the sender's own game made, so
	// no game can wreck or mend another's piece with it.
	void ServerRun::handleWorkshopDamage(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		auto damage = Protocol::DecodePieceDamages(a_data);
		if (!damage) {
			return;
		}
		relayOwnPieces(a_player, *damage, Protocol::MessageType::kWorkshopDamage);
	}

	// The armor on a player's own armor racks: passed on as theirs, and not kept (their game says all of it again when someone
	// joins). It names racks as that player's pieces, so no game can dress another's.
	void ServerRun::handleRackGear(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		auto racks = Protocol::DecodeRackGears(a_data);
		if (!racks) {
			return;
		}
		relayOwnPieces(a_player, *racks, Protocol::MessageType::kRackGear);
	}

	// The weapons a player's own weapon racks show in their game: passed on as theirs, and not kept (their game sends the whole
	// list again when someone joins). Each list replaces the last one from that player in every other game, which shows a
	// copy of each that nobody can take (src/game/RackShare.h).
	void ServerRun::handleRackWeapons(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		auto racks = Protocol::DecodeRackWeapons(a_data);
		if (!racks) {
			if (!std::exchange(budgetOf(a_player).racksLogged, true)) {
				log(std::format("server: player {}'s list of the weapons on their racks can't be read; not passed on (said once)", a_player.id));
			}
			return;
		}
		racks->playerId = a_player.id;
		broadcast(Protocol::Encode(*racks, Protocol::MessageType::kRackWeapons), true, a_player.key);
	}

	void ServerRun::handleWorkshopRequest(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!a_player.welcomed) {
			return;
		}
		auto request = Protocol::DecodeWorkshopRequest(a_data);
		if (!request || request->seq >= Protocol::WAITING_SEQ) {
			return;  // (those numbers are the server's own)
		}
		const auto refuse = [&](Protocol::WorkshopAnswer::Why a_why, std::uint32_t a_lacked = 0) {
			send(a_player.key, Protocol::Encode(Protocol::WorkshopAnswer{ request->seq, 0, request->op, a_why, request->workshop, a_lacked }, Protocol::MessageType::kWorkshopAnswer), true);
		};
		if (!options.rules.sharedWorkshop) {
			refuse(Protocol::WorkshopAnswer::Why::kOff);
			return;
		}
		if (!allowEvent(a_player)) {
			refuse(Protocol::WorkshopAnswer::Why::kOverBudget);
			return;
		}
		// One who may not build there is refused whatever they ask, before the host's game hears of it.
		if (!mayBuild(a_player)) {
			refuse(Protocol::WorkshopAnswer::Why::kNotAllowed);
			return;
		}
		const auto host = localHost();
		if (!host || host->id == a_player.id) {
			refuse(Protocol::WorkshopAnswer::Why::kHostAway);
			return;
		}
		// Where they stand as they ask, noted for the host's game should it wait: a friend builds from the settlement itself.
		request->playerId = a_player.id;
		request->askedCell = a_player.hasState ? a_player.state.cell : 0;
		request->askedWorldspace = a_player.hasState ? a_player.state.worldspace : 0;
		request->askedAt = a_player.hasState ? std::array{ a_player.state.x, a_player.state.y, a_player.state.z } : std::array<float, 3>{};
		// Asked again after their link failed: what waits, or was answered meanwhile, is told again.
		const WaitingBuilds::Asker asker{ a_player.id, a_player.key, request->seq };
		if (WaitingBuilds::Out again; waitingBuilds.Repeated(*request, asker, again)) {
			carryOut(again);
			return;
		}
		// An end that is a friend's piece: one that waits, or one the host's game made since. By the world it is in, as the
		// session keeps it (a builder id names a second character's).
		const auto endOf = [&](std::uint32_t a_builder, std::uint32_t a_ref) -> WaitingBuilds::Piece {
			if (a_builder == 0 || a_builder == host->id) {
				return { 0, a_ref, 0 };
			}
			WaitingBuilds::Piece piece{ WorkshopStore::PlayerOf(a_builder), a_ref, 0 };
			const auto           character = a_builder == a_player.id && a_player.characterKnown ? drops.CharacterOf(a_player.id) : 0;
			const auto           key = character != 0 ? WorkshopStore::Key{ workshop.BuilderOf(a_player.id, character, a_ref), a_ref } : WorkshopStore::Key{ a_builder, a_ref };
			if (const auto kept = workshop.Built().find(key); kept != workshop.Built().end()) {
				piece.character = kept->second.character;
			} else {
				piece.character = character;
			}
			waitingBuilds.Settle(piece);
			return piece;
		};
		const bool wire = request->op == Protocol::WorkshopRequestOp::kWire;
		const auto from = endOf(request->builder, wire ? request->wireFrom : request->target);
		const auto to = endOf(request->toBuilder, request->wireTo);
		auto       out = *request;
		if (out.op != Protocol::WorkshopRequestOp::kBuild && from.player == 0) {
			(wire ? out.wireFrom : out.target) = from.ref;
			out.builder = 0;
		}
		if (wire && to.player == 0) {
			out.wireTo = to.ref;
			out.toBuilder = 0;
		}
		if (wire && from.player == 0 && to.player == 0 && from.ref == to.ref) {
			refuse(Protocol::WorkshopAnswer::Why::kNoSuchPiece);
			return;
		}
		const auto packet = Protocol::Encode(out, Protocol::MessageType::kWorkshopRequest);
		// The host's game drops a request that names a form of a plugin it lacks (a DLC, a mod) before anything there reads it,
		// and the friend would wait for nothing: read here as it would be there, and answered at once, with the form.
		if (const auto numbering = numberingOf(*host)) {
			const auto there = FormTranslate::Translate(packet, *numbering, FormTranslate::Way::kToLocal);
			if (there.kind == FormTranslate::Result::Kind::kDropped) {
				refuse(Protocol::WorkshopAnswer::Why::kNoSuchForm, there.unmapped.empty() ? 0 : there.unmapped.front());
				return;
			}
		}
		// At a hand's pace, and within a friend's totals at a settlement and in all (WorkshopPace, each back in full over 8 hours): the host's game is
		// never asked for free pieces by the hundred, nor to clear a settlement at once. Past either, refused as over budget:
		// the friend's piece stays their own, the host's as it is.
		if (const auto over = workshopPace.Take(RewardBook::Who(a_player.helloId, a_player.id), request->op, request->workshop, Clock::now()); over != WorkshopPace::Over::kNone) {
			refuse(Protocol::WorkshopAnswer::Why::kOverBudget);
			refusedOnce(a_player, WorkshopPace::Name(over), std::format("{} at workbench {:08X}", Protocol::OpName(request->op), request->workshop));
			return;
		}
		// Something that waits comes first, if this is about the same piece. Anything else goes to the host's game at once.
		const WaitingBuilds::Piece piece{ a_player.id, out.op == Protocol::WorkshopRequestOp::kBuild ? out.target : 0, a_player.characterKnown ? drops.CharacterOf(a_player.id) : 0 };
		if (from.player != 0 || to.player != 0 || waitingBuilds.MustWait(out.op, from, to)) {
			if (Protocol::WorkshopRequestOp::IsEdit(out.op) && !options.rules.sharedWorkshopEdit) {
				refuse(Protocol::WorkshopAnswer::Why::kNotAllowed);
				return;
			}
			WaitingBuilds::Out done;
			if (waitingBuilds.Take(out, *request, asker, piece, from, to, Clock::now(), done) == WaitingBuilds::Taken::kFull) {
				refuse(Protocol::WorkshopAnswer::Why::kOverBudget);
				return;
			}
			carryOut(done);
			return;
		}
		if (piece.ref != 0) {
			waitingBuilds.Forget(piece);  // a new piece of theirs: what an earlier one with its reference was is over
		}
		if (WaitingBuilds::CanWait(out.op) && (askedLive.size() < MAX_ASKED_LIVE || askedLive.contains({ a_player.id, request->seq }))) {
			askedLive.insert_or_assign({ a_player.id, request->seq }, AskedLive{ out, *request, asker, piece });
		}
		send(host->key, packet, true);
	}

	// The host's game answers a friend's request (playerId: whose). Only the host's own game answers; anyone else's answer
	// would turn a friend's piece into a copy of nothing.
	void ServerRun::handleWorkshopAnswer(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!a_player.welcomed || !a_player.local) {
			return;
		}
		const auto answer = Protocol::DecodeWorkshopAnswer(a_data);
		if (!answer || answer->playerId == 0 || answer->playerId == a_player.id || answer->why == Protocol::WorkshopAnswer::Why::kWaits) {
			return;  // (kWaits is the server's to say)
		}
		if (answer->seq >= Protocol::WAITING_SEQ) {
			// One that waited. The host is near when they stand about where the friend stood: the settlement should be loaded then.
			const auto entry = waitingBuilds.Find(answer->seq);
			if (!entry || entry->request.op != answer->op) {
				return;
			}
			const auto& asked = entry->request;
			const float dx = a_player.state.x - asked.askedAt[0], dy = a_player.state.y - asked.askedAt[1];
			const bool  near = a_player.hasState && a_player.state.cell == asked.askedCell && a_player.state.worldspace == asked.askedWorldspace &&
			                  (asked.askedCell != 0 || dx * dx + dy * dy <= HOST_NEAR * HOST_NEAR);
			const auto  text = std::format("server: player {}'s {} at workbench {:08X}, which waited for the host: {}", asked.playerId, Protocol::OpName(asked.op), asked.workshop, Protocol::Name(answer->why));
			const auto  number = answer->seq;
			WaitingBuilds::Out out;
			waitingBuilds.Answered(number, answer->why, answer->refId, near, Clock::now(), out);
			if (!waitingBuilds.Find(number)) {
				log(text);
				carryOut(out);
			}
			return;
		}
		if (const auto live = askedLive.extract({ answer->playerId, answer->seq }); !live.empty() && live.mapped().request.op == answer->op &&
			answer->why == Protocol::WorkshopAnswer::Why::kBenchNotLoaded) {
			const auto& asked = live.mapped();
			const bool  wire = asked.request.op == Protocol::WorkshopRequestOp::kWire;
			const bool  build = asked.request.op == Protocol::WorkshopRequestOp::kBuild;
			if (!Protocol::WorkshopRequestOp::IsEdit(asked.request.op) || options.rules.sharedWorkshopEdit) {
				WaitingBuilds::Out out;
				if (waitingBuilds.Take(asked.request, asked.original, asked.asker, asked.piece, { 0, build ? 0 : wire ? asked.request.wireFrom : asked.request.target, 0 },
						{ 0, wire ? asked.request.wireTo : 0, 0 }, Clock::now(), out) != WaitingBuilds::Taken::kFull) {
					log(std::format("server: player {}'s {} at workbench {:08X} waits for the host ({} waiting)", asked.asker.player, Protocol::OpName(asked.request.op), asked.request.workshop,
						waitingBuilds.Entries().size()));
					carryOut(out);
					return;
				}
			}
		}
		const auto key = keyOfPlayer(answer->playerId);
		if (key == 0) {
			return;  // the asker left: nothing to tell
		}
		auto out = *answer;
		out.playerId = a_player.id;
		send(key, Protocol::Encode(out, Protocol::MessageType::kWorkshopAnswer), true);
	}

	// What a player's own workshop pieces count for in their settlement: passed on as theirs, and not kept (as power: the player
	// sends all of them again when someone joins, and now and then).
	void ServerRun::handleWorkshopResources(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		auto resources = Protocol::DecodeResourceStates(a_data);
		if (!resources) {
			return;
		}
		relayOwnPieces(a_player, *resources, Protocol::MessageType::kWorkshopResources);
	}

	// An attack on a settlement in the player's game (common/AttackBook.h). The host's game reports its own attacks, each
	// phase, and the others hear them (their games mirror them). A friend's game reports a roll of its own (kRolled alone)
	// as a question, whose settlement it is: answered at once only when the host's game said "the host's" within
	// AttackBook::OWNER_FOR; otherwise asked of the host's game (at most once per AttackBook::Book::ASK_EVERY a settlement),
	// whose answer reaches the friend: a "not the host's" said before may be stale (the host can take a settlement later);
	// at a workbench of a plugin the host's game lacks the answer is "not the host's", at once;
	// with no host's game (a dedicated server) every settlement is the friend's own. The host's game away from a hosted
	// server: no answer, and the friend's game keeps its attack.
	void ServerRun::handleSettlementAttack(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		const auto attack = Protocol::DecodeSettlementAttack(a_data);
		if (!attack) {
			return;
		}
		if (a_player.local) {
			if (attack->quest == 0) {
				return;  // only a question names no quest; the host's game always names its own
			}
			if (attackBook.OnHostAttack(*attack, Clock::now())) {
				log(std::format("server: the host's attack {:08X} on settlement {:08X}: phase {} outcome {}", attack->quest, attack->workshop, std::to_underlying(attack->phase),
					std::to_underlying(attack->outcome)));
				broadcast(Protocol::Encode(*attack, Protocol::MessageType::kSettlementAttack), true, a_player.key);
			}
			return;
		}
		if (attack->phase != Protocol::AttackPhase::kRolled) {
			return;  // a friend's game's attacks are its own business; only its question is taken
		}
		const auto now = Clock::now();
		if (attackBook.OwnerOf(attack->workshop, now) == true) {
			send(a_player.key, Protocol::Encode(Protocol::SettlementOwner{ attack->workshop, true }, Protocol::MessageType::kSettlementOwner), true);
			return;
		}
		if (options.hostIdentity == 0) {
			send(a_player.key, Protocol::Encode(Protocol::SettlementOwner{ attack->workshop, false }, Protocol::MessageType::kSettlementOwner), true);
			return;
		}
		const auto host = hostPlayer();
		if (!host) {
			return;
		}
		// A workbench of a plugin the host's game lacks is not the host's, and its game would never see the question.
		if (const auto numbering = numberingOf(players.at(host->key)); numbering && !numbering->ToLocal(attack->workshop)) {
			send(a_player.key, Protocol::Encode(Protocol::SettlementOwner{ attack->workshop, false }, Protocol::MessageType::kSettlementOwner), true);
			return;
		}
		attackBook.Awaits(attack->workshop, a_player.id);  // the answer reaches them, asked now or by an earlier question
		if (!attackBook.Ask(attack->workshop, now)) {
			return;
		}
		log(std::format("server: player {} rolled attack {:08X} on settlement {:08X}: the host's game is asked whose it is", a_player.id, attack->quest, attack->workshop));
		send(host->key, Protocol::Encode(*attack, Protocol::MessageType::kSettlementAttack), true);
	}

	// The host's game says whether a settlement is the host's (an answer to a friend's question, with its own attack, or a
	// change of owner it noticed): kept, and everyone else told when it is news; when it isn't, the friends who asked are
	// told. From the host's game alone.
	void ServerRun::handleSettlementOwner(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player) || !a_player.local) {
			return;
		}
		const auto owner = Protocol::DecodeSettlementOwner(a_data);
		if (!owner || owner->workshop == 0) {
			return;
		}
		attackBook.Answered(owner->workshop);
		const auto waiting = attackBook.TakeAwaiting(owner->workshop);
		const auto packet = Protocol::Encode(*owner, Protocol::MessageType::kSettlementOwner);
		if (attackBook.SetOwner(owner->workshop, owner->hostOwned, Clock::now())) {
			log(std::format("server: settlement {:08X} is {}the host's", owner->workshop, owner->hostOwned ? "" : "not "));
			broadcast(packet, true, a_player.key);
			return;
		}
		for (const auto id : waiting) {
			if (const auto asker = playerById(id); asker && asker->welcomed && !asker->local) {
				send(asker->key, packet, true);
			}
		}
	}

	// The host's game says what its settlements' workshop bars show (src/game/WorkshopNumbers.h; protocol 74): those that
	// changed, once a second at most, and all of them again now and then. Kept per workbench, and the others told what
	// differs from what is kept (a telling-again of the same is told to nobody). From the game that runs the settlement alone
	// (the host's, or the friend's named its runner), and only while the host shares its settlements
	// (SessionRules::sharedWorkshop). "Forget them all" is about the sender's own.
	void ServerRun::handleBenchNumbers(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player) || !options.rules.sharedWorkshop) {
			return;
		}
		auto report = Protocol::DecodeBenchNumbers(a_data);
		if (!report) {
			return;
		}
		if (report->benches.empty()) {
			forgetNumbers(toldBy(a_player), a_player.key);
			return;
		}
		std::erase_if(report->benches, [&](const auto& a_entry) { return !speaksFor(a_player, a_entry.bench); });
		if (report->benches.empty()) {
			return;
		}
		if (const auto changed = benchNumbers.Take(*report)) {
			broadcast(Protocol::Encode(*changed, Protocol::MessageType::kBenchNumbers), true, a_player.key);
		}
	}

	// Whether the player's word on a settlement (its figures, its settlers' jobs, which pieces have one) counts: whoever runs it, or
	// with nobody named the host's own game. Asked as each report is read: one sent while they ran it and read after is dropped.
	bool ServerRun::speaksFor(const Player& a_player, std::uint32_t a_bench) const
	{
		return SettlementRunners::Speaks(settlementRunners.Of(a_bench), a_player.id, a_player.local);
	}

	ServerRun::Which ServerRun::toldBy(const Player& a_player) const
	{
		return [this, id = a_player.id, local = a_player.local](std::uint32_t a_bench) { return SettlementRunners::Speaks(settlementRunners.Of(a_bench), id, local); };
	}

	void ServerRun::forgetNumbers(const Which& a_which, ConnectionKey a_except)
	{
		for (const auto& word : benchNumbers.Drop(a_which)) {
			broadcast(Protocol::Encode(word, Protocol::MessageType::kBenchNumbers), true, a_except);
		}
	}

	void ServerRun::forgetJobs(const Which& a_which, ConnectionKey a_except)
	{
		for (const auto& word : settlerJobs.Drop(a_which)) {
			broadcast(Protocol::Encode(word, Protocol::MessageType::kSettlerJobs), true, a_except);
		}
	}

	void ServerRun::forgetTaken(const Which& a_which, ConnectionKey a_except)
	{
		for (const auto& word : takenPieces.Drop(a_which)) {
			broadcast(Protocol::Encode(word, Protocol::MessageType::kTakenPieces), true, a_except);
		}
	}

	void ServerRun::forgetTold(const Which& a_which, ConnectionKey a_except)
	{
		forgetNumbers(a_which, a_except);
		forgetJobs(a_which, a_except);
		forgetTaken(a_which, a_except);
	}

	// The host's game names the settlers it has loaded at one of its settlements (common/SettlerRoster.h; protocol 76), when
	// they change, or forgets them all (workbench 0: its world was loaded). Kept per workbench, and the others told what
	// changed (a telling-again of the same is told to nobody). From the host's own game alone, and only while the host
	// shares its settlements (SessionRules::sharedWorkshop): a friend's game has no say in who is the host's settler.
	// Outside the event budget, as the host's answers are: the host's game tells only a change, paced by its own rounds,
	// so one dropped in a flood (a load's catch-up traffic) left friends a stale list until the next change.
	void ServerRun::handleSettlers(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		// The host's own game alone, under the rule.
		if (!a_player.welcomed || !a_player.local || !options.rules.sharedWorkshop) {
			return;
		}
		const auto report = Protocol::DecodeBenchSettlers(a_data);
		if (!report || !settlerRoster.Take(*report)) {
			return;
		}
		const auto settlers = settlerRoster.Of(report->bench);
		const Protocol::BenchSettlers told{ report->bench, { settlers.begin(), settlers.end() } };
		broadcast(Protocol::Encode(told, Protocol::MessageType::kSettlers), true, a_player.key);
	}

	// The host's game says who the settlers of one of its settlements are, and their jobs (common/SettlerJobs.h). From the host's
	// own game alone, under the rule and outside the event budget, as those it has loaded are.
	void ServerRun::handleSettlerJobs(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!a_player.welcomed || !options.rules.sharedWorkshop || (!a_player.local && !allowEvent(a_player))) {
			return;
		}
		const auto report = Protocol::DecodeSettlerJobs(a_data);
		if (!report) {
			return;
		}
		if (report->bench == 0) {
			forgetJobs(toldBy(a_player), a_player.key);
		} else if (speaksFor(a_player, report->bench) && settlerJobs.Take(*report)) {
			broadcast(Protocol::Encode(*report, Protocol::MessageType::kSettlerJobs), true, a_player.key);
		}
	}

	// The host's game says which pieces of one of its settlements have a settler (common/TakenPieces.h). From the host's own
	// game alone, under the rule and outside the event budget, as its settlers are.
	void ServerRun::handleTakenPieces(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!a_player.welcomed || !options.rules.sharedWorkshop || (!a_player.local && !allowEvent(a_player))) {
			return;
		}
		const auto report = Protocol::DecodeTakenPieces(a_data);
		if (!report) {
			return;
		}
		if (report->bench == 0) {
			forgetTaken(toldBy(a_player), a_player.key);
		} else if (speaksFor(a_player, report->bench) && takenPieces.Take(*report)) {
			broadcast(Protocol::Encode(*report, Protocol::MessageType::kTakenPieces), true, a_player.key);
		}
	}

	// The host's game names every settlement its player owns, and its Local Leader rank (src/game/SettlerTransfers.h;
	// protocol 76), when either changes; none: forget them. Kept, and the others told a change. From the host's own game
	// alone, under the rule and outside the event budget, as its settlers are.
	void ServerRun::handleHostSettlements(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!a_player.welcomed || !a_player.local || !options.rules.sharedWorkshop) {
			return;
		}
		const auto report = Protocol::DecodeHostSettlements(a_data);
		if (!report || !hostSettlements.Take(*report)) {
			return;
		}
		log(std::format("server: the host's game owns {} settlement{} (Local Leader {})", hostSettlements.Owned().size(), hostSettlements.Owned().size() == 1 ? "" : "s",
			hostSettlements.LocalLeader().value_or(0)));
		broadcast(Protocol::Encode(hostSettlements.Message(), Protocol::MessageType::kHostSettlements), true, a_player.key);
	}

	// A player's game names every settlement its player owns (common/SettlementRunners.h), after its welcome, after a load and when
	// that changes. Under the rule, and outside the event budget, as the host's settlements are.
	void ServerRun::handleOwnSettlements(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!a_player.welcomed) {
			return;
		}
		const auto report = Protocol::DecodeOwnSettlements(a_data);
		if (!report) {
			return;
		}
		if (report->tellsRaids) {
			sayRaids(a_player, report->raids);  // whatever the session shares: a raid must empty nobody else's settlement (RaidBook.h)
		}
		if (report->tellsOwned && options.rules.sharedWorkshop) {
			settlementRunners.Report(a_player.id, report->owned, Clock::now());
			decideRunners();
		}
	}

	Protocol::SettlementRunners ServerRun::runnersAndRaids() const
	{
		auto msg = options.rules.sharedWorkshop ? settlementRunners.Message() : Protocol::SettlementRunners{};
		msg.raids = raidBook.Raids();
		return msg;
	}

	// The raids in a player's world, as their game tells them (none: they left). Everyone hears of a change in those underway at once,
	// ahead of any death in them.
	void ServerRun::sayRaids(const Player& a_player, const std::vector<Protocol::SettlementRaid>& a_raids)
	{
		if (!raidBook.Report(a_player.id, a_raids)) {
			return;
		}
		log(std::format("server: player {} has {} raids on settlements underway, the session {}", a_player.id,
			std::ranges::count(raidBook.Raids(), a_player.id, &Protocol::SettlementRaid::raider), raidBook.Raids().size()));
		broadcast(Protocol::Encode(runnersAndRaids()), true, 0);
		for (const auto& gone : raidGoals.Gone(raidBook.Raids())) {
			broadcast(Protocol::Encode(gone), true, a_player.key);  // (one told how it ended is no longer there)
		}
	}

	// What a raid asks of its raider now, or how it ended, for the others' notices (common/RaidGoals.h). Whatever the session shares, as
	// the raids themselves are.
	void ServerRun::handleRaidGoals(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		auto goals = Protocol::DecodeRaidGoals(a_data);
		if (!goals) {
			return;  // (no quest: of a plugin the session lacks, such as Nuka-World where only the raider has it)
		}
		goals->raider = a_player.id;
		switch (raidGoals.Take(*goals, raidBook.Raids())) {
		case RaidGoals::Took::kNews:
			broadcast(Protocol::Encode(*goals), true, a_player.key);
			break;
		case RaidGoals::Took::kSame:
			break;
		case RaidGoals::Took::kRefused:
			if (!std::exchange(raidGoalsRefusedLogged, true)) {
				log(std::format("server: player {} told of a raid of quest {:08X} that is not underway; not passed on", a_player.id, goals->quest));
			}
			break;
		}
	}

	// What the runner of a settlement had scrapped there of the settlement's own things, before the session: from their game alone.
	void ServerRun::handleClearedPieces(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player) || !a_player.welcomed || !options.rules.sharedWorkshop) {
			return;
		}
		const auto report = Protocol::DecodeClearedPieces(a_data);
		// (The host's own settlements have no runner named: what the host scrapped goes from every world, as ever.)
		if (!report || settlementRunners.Of(report->bench) != a_player.id || a_player.local) {
			return;
		}
		if (const auto news = clearedPieces.Take(*report)) {
			broadcast(Protocol::Encode(*news, Protocol::MessageType::kClearedPieces), true, a_player.key);
		}
		if (clearedPieces.Full() && !std::exchange(clearedFullLogged, true)) {
			log(std::format("server: player {}'s settlement at workbench {:08X} has more scrapped of its own things than are kept ({} there, {} in all): the rest stand for the others",
				a_player.id, report->bench, ClearedJunk::MAX_AT, ClearedJunk::MAX_ALL));
		}
	}

	// Who runs each settlement now, and what follows from a change: what everybody but the new one had built there leaves the
	// session (it stands on in their own worlds, where it is put away, and each of their games forgets it as it hears of the
	// change), then everyone is told, and the new one's game tells of theirs.
	void ServerRun::decideRunners()
	{
		if (!options.rules.sharedWorkshop) {
			return;
		}
		const auto host = localHost();
		// Someone whose place isn't known yet may be there.
		const auto stands = [&](const Protocol::OwnSettlement& a_at) {
			return std::ranges::any_of(players, [&](const auto& a_entry) {
				const auto& player = a_entry.second;
				return player.welcomed && (!player.hasState || nearPlayer(player, a_at.cell, a_at.worldspace, a_at.x, a_at.y, a_at.z, SettlementRunners::REACH));
			});
		};
		const auto before = settlementRunners.Message();
		const auto changes = settlementRunners.Decide(options.hostIdentity != 0, host ? host->id : 0, stands,
			[&](std::uint32_t a_bench, std::uint32_t a_player) { return workshop.OthersBuiltAt(a_player, a_bench); }, Clock::now());
		if (changes.empty()) {
			return;
		}
		for (const auto& change : changes) {
			if (change.from != 0) {
				log(std::format("server: player {}'s game runs the settlement of workbench {:08X} now, no longer player {}'s", change.to, change.bench, change.from));
			}
			clearedPieces.ForgetAt(change.bench);  // the former runner's world is no longer what stands there
			if (settlementRunners.TakesOut(change)) {
				// Before the new runner is named: each game still takes them as the former's, and the new one tells its own after.
				forgetTold([&](std::uint32_t a_bench) { return a_bench == change.bench; }, 0);
				takeOutPieces(change.to, change.bench);
			}
		}
		if (const auto now = settlementRunners.Message(); now != before) {
			log(std::format("server: {} settlements are run by friends' games", now.runners.size()));
			broadcast(Protocol::Encode(runnersAndRaids()), true, 0);
			touched();
		}
	}

	// Everything anyone but the new runner built at a workbench, out of every game but its builder's. In theirs it stands,
	// containers and all, so what the session knows of those is kept (unlike builtGone); only gifts lying in one can't be
	// reached there by the others any more.
	void ServerRun::takeOutPieces(std::uint32_t a_runner, std::uint32_t a_bench)
	{
		std::map<std::uint32_t, std::vector<Protocol::WorkshopItem>> byPlayer;  // a second character's with their player's
		for (const auto& piece : workshop.TakeOut(a_runner, a_bench)) {
			byPlayer[WorkshopStore::PlayerOf(piece.playerId)].push_back(piece);
		}
		for (const auto& [player, gone] : byPlayer) {
			takeOutPiecesOf(player, a_bench, gone);
		}
	}

	void ServerRun::takeOutPiecesOf(std::uint32_t a_player, std::uint32_t a_bench, const std::vector<Protocol::WorkshopItem>& a_gone)
	{
		touched();
		if (const auto known = workshopBudgets.find(a_player); known != workshopBudgets.end()) {
			if (const auto budget = budgets.find(known->second); budget != budgets.end()) {
				auto& added = budget->second.added[kWorkshop];
				added -= (std::min)(added, a_gone.size());
			}
		}
		const auto builder = std::ranges::find_if(players, [&](const auto& a_entry) { return a_entry.second.welcomed && a_entry.second.id == a_player; });
		Protocol::ForEachChunk(a_gone, Protocol::MAX_ACTORS_PER_PACKET, [&](auto a_first, auto a_last, bool) {
			broadcast(Protocol::Encode(std::vector<Protocol::WorkshopItem>(a_first, a_last)), true, builder != players.end() ? builder->first : 0);
		});
		for (const auto& piece : a_gone) {
			// One that waited to be built by the host's game (WaitingBuilds) isn't to be built there any more.
			if (WaitingBuilds::Out out; a_player != hostsPlayerId && waitingBuilds.Lost({ a_player, piece.refId, 0 }, Clock::now(), out)) {
				carryOut(out);
			}
			giftsHolderGone(piece.refId, piece.playerId, std::array<float, 3>{ piece.position[0], piece.position[1], piece.position[2] });
		}
		log(std::format("server: {} pieces of player {}'s at workbench {:08X} are out of the session", a_gone.size(), a_player, a_bench));
	}

	// The open state of a player's own switches and built doors: passed on as theirs, and not kept (their game sends all of
	// them again when someone joins, and now and then). Their copies in each other game are set so (src/game/BuiltUse.h).
	void ServerRun::handleBuiltStates(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		auto states = Protocol::DecodeBuiltStates(a_data);
		if (!states) {
			return;
		}
		relayOwnPieces(a_player, *states, Protocol::MessageType::kBuiltStates);
	}

	// The animation a player's own built machines were last given: passed on as theirs, and not kept, as their states are.
	void ServerRun::handleBuiltAnims(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!allowEvent(a_player)) {
			return;
		}
		auto anims = Protocol::DecodeBuiltAnims(a_data);
		if (!anims) {
			return;
		}
		relayOwnPieces(a_player, *anims, Protocol::MessageType::kBuiltAnims);
	}

	// The host's own game says who may build at its settlements. A friend is named by player id and kept by their identity,
	// here or away; one it doesn't name stays as they were. Everyone here then hears whether they may.
	void ServerRun::handleSetBuilders(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!a_player.welcomed) {
			return;
		}
		if (!a_player.local) {
			refuseNotHost(a_player);
			return;
		}
		const auto set = Protocol::DecodeSetBuilders(a_data);
		if (!set) {
			return;
		}
		bool changed = false;
		for (const auto& change : set->changes) {
			const auto known = std::ranges::find_if(identities, [&](const auto& a_entry) { return a_entry.second == change.playerId; });
			if (known == identities.end() || known->first == options.hostIdentity) {
				log(std::format("server: player {} can't be chosen to build: {}", change.playerId, known == identities.end() ? "the session keeps no identity of theirs" : "the host always may"));
				continue;
			}
			changed |= change.chosen ? builders.insert(known->first).second : builders.erase(known->first) != 0;
		}
		if (changed) {
			touched();
		}
		const bool ruled = std::exchange(options.rules.whoBuilds, set->rule) != set->rule;
		if (!ruled && !changed) {
			return;
		}
		if (ruled) {
			broadcast(Protocol::Encode(Protocol::SessionRulesChanged{ options.rules.Clamped(), options.friendlyFire }), true, 0);
		}
		for (const auto& [key, other] : players) {
			if (other.welcomed && !other.kicked) {
				tellBuildRight(other);
			}
		}
		log(std::format("server: who may build at the host's settlements: {}, {} chosen",
			set->rule == Protocol::BuildRule::kEveryone ? "everyone" : set->rule == Protocol::BuildRule::kChosen ? "the chosen friends" : "the host alone", builders.size()));
	}
}
