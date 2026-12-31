#include "server/ServerRun.h"

// Containers, and items dropped for others.

namespace ServerParts
{
	// Sends the session's world state in chunks. Container changes before a_containerFrom are
	// already in the receiver's world.
	// Built holders (Protocol::ContainerChange::builder). The key a player's change names a piece by, as the session keeps it:
	// their own piece (named by their own player id) under the key the piece is kept under (WorkshopStore::BuilderOf: a
	// builder id when it is kept apart), a copy's under the key the session keeps the piece under, which their game's copy
	// was keyed by. 0: nothing they may change (a piece of another world of theirs, or one the session doesn't keep as built:
	// scrapped, or lost, its builder's world lacking it, which took every copy of it out too: WorkshopStore::Gone).
	std::uint32_t ServerRun::builtHolderKey(const Player& a_player, const Protocol::ContainerChange& a_change)
	{
		if (a_change.builder == a_player.id) {
			return workshop.BuilderOf(a_player.id, a_player.characterKnown ? drops.CharacterOf(a_player.id) : 0, a_change.container);
		}
		if (a_change.builder == Protocol::BUILT_ELSEWHERE || WorkshopStore::PlayerOf(a_change.builder) == a_player.id) {
			return 0;
		}
		return workshop.Built().contains({ a_change.builder, a_change.container }) ? a_change.builder : 0;
	}

	// A numbered change as a_to's game is told it: a built holder's key as WorkshopStore::BuilderFor names it to them (their
	// own piece in the world they play as their own player id), and one at a container they may not use blank (hidesChange).
	// Anything else as it is.
	std::uint32_t ServerRun::builderFor(const WorkshopStore::Key& a_key, const Player& a_to)
	{
		return workshop.BuilderFor(a_key, a_to.id, a_to.characterKnown ? drops.CharacterOf(a_to.id) : 0);
	}

	Protocol::IndexedContainerChange ServerRun::containerChangeFor(const Protocol::IndexedContainerChange& a_change, const Player& a_to)
	{
		if (hidesChange(a_to, a_change)) {
			return Protocol::Blank(a_change.index);
		}
		auto out = a_change;
		if (Protocol::IsBuiltHolder(out.change)) {
			out.change.builder = builderFor({ out.change.builder, out.change.container }, a_to);
		}
		return out;
	}

	// A drop as a_to's game is told it: a gift in a container a player built (Protocol::DroppedItem::holderBuilder) names the
	// piece by its key as it is to them, as a container change at it does (containerChangeFor). Anything else as it is.
	Protocol::DroppedItem ServerRun::dropFor(const Protocol::DroppedItem& a_drop, const Player& a_to)
	{
		auto out = a_drop;
		if (out.holderBuilder != 0) {
			out.holderBuilder = workshop.BuilderFor({ out.holderBuilder, out.holder }, a_to.id, a_to.characterKnown ? drops.CharacterOf(a_to.id) : 0);
		}
		return out;
	}

	// kDropPlaced to a_to, and to every welcomed player but a_except: a gift in a built container told each as its key is to them, and
	// one in a container of shared storage only to those who may use it.
	void ServerRun::sendDrop(const Player& a_to, const Protocol::DroppedItem& a_drop)
	{
		send(a_to.key, Protocol::Encode(dropFor(a_drop, a_to), Protocol::MessageType::kDropPlaced), true);
	}

	void ServerRun::broadcastDrop(const Protocol::DroppedItem& a_drop, ConnectionKey a_except)
	{
		if (a_drop.holderBuilder == 0 && !storageAccess.Find(a_drop.holder)) {
			broadcast(Protocol::Encode(a_drop, Protocol::MessageType::kDropPlaced), true, a_except);
			return;
		}
		for (const auto& [key, other] : players) {
			if (key != a_except && other.welcomed && !hidesGift(other, a_drop)) {
				sendDrop(other, a_drop);
			}
		}
	}

	// A trade (Protocol::Trade) to one of the two it is between, as kept.
	void ServerRun::sendTrade(const Player& a_to, const Protocol::DroppedItem& a_drop)
	{
		send(a_to.key, Protocol::Encode(Protocol::Trade{ a_drop.receiverId, a_drop }, Protocol::MessageType::kTrade), true);
	}

	// What lies in the session now, told to everyone who may take it: a drop or a gift to every player, a trade to its giver and
	// its receiver alone (a_except as broadcast's).
	void ServerRun::announceDrop(const Protocol::DroppedItem& a_drop, ConnectionKey a_except)
	{
		if (a_drop.receiverId == 0) {
			broadcastDrop(a_drop, a_except);
			return;
		}
		for (const auto& [key, other] : players) {
			if (key != a_except && other.welcomed && DropStore::MayTake(a_drop, other.id)) {
				sendTrade(other, a_drop);
			}
		}
	}

	// A trade that waits no more, to the two it was between.
	void ServerRun::tradeGone(const Protocol::DropGone& a_gone, std::uint32_t a_owner, std::uint32_t a_receiver)
	{
		for (const auto& [key, other] : players) {
			if (other.welcomed && (other.id == a_owner || other.id == a_receiver)) {
				send(key, Protocol::Encode(a_gone), true);
			}
		}
	}

	// One change by nobody is numbered; sendNumbered tells the games.
	std::uint32_t ServerRun::numberByNobody(const Protocol::ContainerChange& a_change)
	{
		const auto index = static_cast<std::uint32_t>(containerChanges.size());
		containerChanges.push_back({ index, 0, a_change });
		if (a_change.count != 0) {
			storage.Numbered(containerChanges.back());
		}
		noteFill(kContainers, changesUsed());
		touched();
		return index;
	}

	// Changes at the sender's own built containers that are never numbered (BuiltStock::Sum), their builders the session's
	// keys: what each piece then has goes to every game but the sender's, which made them.
	void ServerRun::sumBuilt(const Player& a_player, std::span<const Protocol::ContainerChange> a_changes)
	{
		std::map<WorkshopStore::Key, std::map<std::uint32_t, std::int32_t>> now;  // (an item changed twice: the last count)
		for (const auto& change : a_changes) {
			if (const auto has = builtStock.Sum(change)) {
				now[{ change.builder, change.container }][change.item] = *has;
			}
		}
		for (const auto& [piece, items] : now) {
			builtHolders.insert(piece);  // a scrap of the piece empties it (builtGone)
			touched();
			Protocol::BuiltContents contents{ 0, piece.second, static_cast<std::uint32_t>(containerChanges.size()), false, 0, {} };
			for (const auto& [item, count] : items) {
				contents.items.push_back({ item, count });
			}
			for (const auto& [key, other] : players) {
				if (other.id == a_player.id || !other.welcomed || other.worldStateOwed || !other.waitingHello.empty()) {
					continue;  // (one owed the world state gets all of it with that)
				}
				contents.builder = builderFor(piece, other);
				contents.heard = other.containersHeard;
				if (contents.builder != Protocol::BUILT_ELSEWHERE) {
					send(key, Protocol::Encode(contents), true);
				}
			}
		}
	}

	// Container changes are numbered and echoed to their sender too, so every player knows exactly
	// which of them its world contains (see Protocol::WorldRequest).
	// A player's container change, numbered (and sent to every game) if it may be. a_late: a move at storage another game
	// keeps that their game made before its connection went and the session never numbered, sent again with a settle
	// (StorageBook::Book::Check's a_late).
	void ServerRun::takeContainerChange(Player& a_player, std::optional<Protocol::ContainerChange> change, bool a_late)
	{
		// A container a player built (a built holder: Protocol::ContainerChange::builder) is kept under the key its piece is
		// (builtHolderKey). Their game made the move already, and booked it (BuiltHolders::Book): one the session doesn't
		// number is refused, as their game named it (sent), whatever the reason, and their game undoes it. A piece the session
		// doesn't keep as built (scrapped, lost) is refused too: no game has it to put the move into.
		const bool built = change && Protocol::IsValid(*change) && Protocol::IsBuiltHolder(*change);
		const auto sent = change;
		if (built) {
			change->builder = builtHolderKey(a_player, *change);
		}
		// With the rule off the book is only kept for a later run: no container has a keeper. Nor ever a built one: storage
		// is kept by a plugin's reference (StorageBook).
		const auto keeper = options.rules.KeepsStorage() && change && Protocol::IsValid(*change) && !built ? storage.KeeperOf(change->container) : std::nullopt;
		const bool atFriends = keeper && *keeper != a_player.id;
		// The budget first, before the book is asked or anything answered: a friend's moves at storage another game keeps
		// have their own (STORAGE_MOVE_BURST), everything else the event budget.
		const auto now = Clock::now();
		const bool allowed = atFriends || a_late ? budgetOf(a_player).storageMoves.Take(now) : allowEvent(a_player);
		if (!change || (!built && !Protocol::IsValid(*change))) {
			return;
		}
		// A friend's move at storage another game keeps (common/StorageBook.h) goes through only if the book can check it.
		// Whatever doesn't go through is refused to their game, which undoes it: their item left their inventory (or came
		// into it) already, and a move dropped without a word would lose it, or dupe it. Past the refusals' own budget a
		// move gets no answer at all: their game keeps it on its way and sends it again late at its next settle. So is every
		// move at a built holder the session doesn't number (past that budget it stays done in their game alone).
		const auto refuse = [&](Protocol::StorageReason a_reason) {
			if (!budgetOf(a_player).storageRefusals.Take(now)) {
				if (built) {
					++builtHoldersUnanswered;
				} else {
					++storageUnanswered;
				}
				return;
			}
			if (built) {
				++builtHoldersRefused;
				if (!std::exchange(builtRefusedLogged, true)) {
					log(std::format("server: a move of player {}'s at a built container ({:08X}) isn't kept ({}): refused, and their game undoes it", a_player.id, sent->container,
						change->builder == 0 ? "no such piece kept" : "past a budget or a share"));
				}
				send(a_player.key, Protocol::Encode(Protocol::StorageRefusal{ sent->container, sent->item, sent->count, Protocol::STORAGE_NOT_NUMBERED, a_reason, sent->builder }), true);
				return;
			}
			++storageRefused;
			send(a_player.key, Protocol::Encode(Protocol::StorageRefusal{ sent->container, sent->item, sent->count, Protocol::STORAGE_NOT_NUMBERED, a_reason }), true);
		};
		if (!allowed) {
			if (atFriends || a_late || built) {
				refuse(Protocol::StorageReason::kCantHold);
			}
			return;
		}
		if (built && change->builder == 0) {
			refuse(Protocol::StorageReason::kClosed);  // no such piece kept: nobody's to change
			return;
		}
		// A built piece is emptied by the session alone, as it leaves the building (builtGone); no game reports one (a
		// player's container is storage, never told bare). And a take at a piece someone else built is made at their copy,
		// which holds what the session has in the piece (BuiltStock) and nothing of what its builder keeps there: one of more
		// is refused, so their game undoes it and the builder's own things stay. The host's own game is not judged so.
		if (built && change->item == Protocol::CONTAINER_EMPTIED) {
			refusedOnce(a_player, "emptying of a built container", std::format("{:08X}", change->container));
			return;
		}
		// Weapons and armor (common/GearTable.h) are counted in storage alone. In a built container the session has no count of them:
		// refused to whoever made the move, the host and the piece's builder too, as no listing would put it right.
		const bool gearMove = gearOn() && Protocol::IsGearNumber(change->item);
		if (gearMove && built) {
			refuse(Protocol::StorageReason::kCantHold);
			return;
		}
		if (built && !a_player.local && sent->builder != a_player.id && !builtStock.TakeFits(*change)) {
			refusedOnce(a_player, "take at a built container past what the session put there",
				std::format("{} of {:08X} at {:08X}, the session has {}", -change->count, change->item, change->container,
					builtStock.Of({ change->builder, change->container }, change->item)));
			refuse(Protocol::StorageReason::kNotHeld);
			return;
		}
		if (a_late && !atFriends) {
			refuse(Protocol::StorageReason::kClosed);  // a late move is only ever one at storage another game keeps
			return;
		}
		// At one they may not use nothing goes through, late or not: decided now, not as they opened it. Their game undoes it, so a take on
		// its way as access went leaves the thing in the pile, once. (The host's own moves are done in its container already, so they are
		// numbered whoever may use it; its game keeps its player out.)
		if (atFriends && !mayUse(a_player, change->container)) {
			refuse(Protocol::StorageReason::kNoAccess);
			return;
		}
		// A move at a container the host's game gave back a moment ago, by a player who was viewing it then: made at the true
		// copy as their menu showed it, and on its way as the view closed. Numbered now it would be a move at a container
		// nobody keeps, which no game applies, and the item would be gone: refused, so their game puts it back.
		if (!keeper && options.rules.KeepsStorage() && !built) {
			if (const auto given = storageGivenBack.find(change->container); given != storageGivenBack.end()) {
				if (now - given->second.at >= STORAGE_GIVEN_BACK_FOR) {
					storageGivenBack.erase(given);
				} else if (std::ranges::contains(given->second.viewers, a_player.id)) {
					refuse(Protocol::StorageReason::kClosed);
					return;
				}
			}
		}
		// Their game hasn't settled its moves since their world last loaded (Protocol::StorageSettle): nothing it does at
		// storage another game keeps goes through until it has, so their moves the true copy undoes are still there to undo.
		// Nor do the late moves of a settle that wasn't done: they would use what its changes still have to take out.
		if (atFriends && !a_player.storageSettled) {
			refuse(Protocol::StorageReason::kClosed);
			return;
		}
		// The sender's own number for a weapon or armor becomes the session's before the book, the pile or the log see it. One that has
		// none, or at a container nobody keeps (gear goes there as a gift), is never numbered. The host's own is let go without an
		// answer: its container has it already, and its next listing puts the count right.
		if (gearMove) {
			const auto number = sessionGear(a_player, change->item);
			if (!keeper || number == 0) {
				if (a_player.local && !atFriends) {
					refusedOnce(a_player, keeper ? "move of a weapon or armor it never named" : "move of a weapon or armor at a container nobody keeps",
						std::format("{} of {:08X} at {:08X}", change->count, change->item, change->container));
				} else {
					refuse(keeper ? Protocol::StorageReason::kCantHold : Protocol::StorageReason::kClosed);
				}
				return;
			}
			change->item = number;
		}
		const auto verdict = !atFriends ? (keeper ? StorageBook::Verdict::kKeeper : StorageBook::Verdict::kNotStorage) :
		                                  storage.Check(a_player.id, *change, [&](std::uint32_t a_keeper, std::uint32_t a_item) { return canHold(a_keeper, a_item); }, a_late);
		const bool checked = verdict == StorageBook::Verdict::kAccept;  // (and a built holder's: answered too, below)
		switch (verdict) {
		case StorageBook::Verdict::kClosed:
			refuse(Protocol::StorageReason::kClosed);
			return;
		case StorageBook::Verdict::kNotViewing:
			refuse(Protocol::StorageReason::kNotViewing);
			return;
		case StorageBook::Verdict::kNotHeld:
			refuse(Protocol::StorageReason::kNotHeld);
			return;
		case StorageBook::Verdict::kCantHold:
			refuse(Protocol::StorageReason::kCantHold);
			return;
		default:
			break;
		}
		// The builder's own move at their own piece past the session's table or their share of it: it is made in the piece, and
		// their game never needs it told back, so it is summed as a machine's is. A friend can't take what they took.
		const auto notNumbered = [&] {
			if (built && sent->builder == a_player.id) {
				sumBuilt(a_player, std::span{ &*change, 1 });
			} else if (checked || built) {
				refuse(Protocol::StorageReason::kCantHold);
			}
		};
		if (logFull()) {
			notNumbered();
			return;
		}
		// Their share of the session's table, by player ID (saved with the session) and by budget (this run).
		// The host's own game has none (see withinShare).
		if (!a_player.local && containersAuthored[a_player.id] >= options.maxContainerChangesPerPlayer) {
			if (!std::exchange(budgetOf(a_player).shareLogged[kContainers], true)) {
				log(std::format("server: player {} has made {} container changes this session, their share; no more of theirs are kept", a_player.id, containersAuthored[a_player.id]));
			}
			notNumbered();
			return;
		}
		if (!withinShare(a_player, kContainers)) {
			notNumbered();
			return;
		}
		++containersAuthored[a_player.id];
		++budgetOf(a_player).added[kContainers];
		const auto index = static_cast<std::uint32_t>(containerChanges.size());
		containerChanges.push_back({ index, a_player.id, *change });
		if (!storage.Numbered(containerChanges.back())) {
			// The keeper's own take of what a friend's take, numbered first, had: its game finds the friend's short.
			log(std::format("server: storage {:08X} held less of {:08X} than player {} took", change->container, change->item, a_player.id));
		}
		if (pileKept() && keeper) {
			pileLog();
			pile.Moved(a_player.id, *change, index, heldNow(change->container, change->item));
		}
		noteFill(kContainers, changesUsed());
		touched();
		if (built) {
			builtHolders.insert({ change->builder, change->container });  // a scrap of the piece empties it (handleWorkshopItem)
			builtStock.Numbered(containerChanges.back().change);
		}
		// Not to a player owed the world state: it carries this change, in order after the ones before it.
		// Nor to one whose hello waits for their budget: their game restarted, and the hello's world state
		// carries it. Their new game takes what comes before its Welcome too, and an echo would move its
		// count of what it has past changes its save lacks. A built holder is told each game as its key is to it
		// (containerChangeFor): the builder's own game hears its own piece named as its own.
		const auto packet = Protocol::Encode(containerChanges.back());
		for (auto& [key, other] : players) {
			if (other.welcomed && !other.worldStateOwed && other.waitingHello.empty()) {
				const auto told = containerChangeFor(containerChanges.back(), other);
				tellGearIn(other, std::span{ &told, 1 });
				send(key, told == containerChanges.back() ? packet : Protocol::Encode(told), true);
			}
		}
	}

	void ServerRun::handleContainer(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		takeContainerChange(a_player, a_player.welcomed ? Protocol::DecodeContainerChange(a_data) : std::nullopt, false);
	}

	// What the sender's machines moved in containers of their own (Protocol::MachineMoves). Never refused: past the event
	// budget what came out is counted all the same (or a friend could take it again), and what went in is let go.
	void ServerRun::handleMachineMoves(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!a_player.welcomed) {
			return;
		}
		const bool allowed = allowEvent(a_player);
		const auto moves = Protocol::DecodeMachineMoves(a_data);
		if (!moves) {
			return;
		}
		std::vector<Protocol::ContainerChange> changes;
		for (const auto& move : moves->moves) {
			Protocol::ContainerChange change{ move.refId, move.item, move.count, a_player.id };
			change.builder = builtHolderKey(a_player, change);
			if (change.builder != 0 && (allowed || change.count < 0)) {  // (0: the session keeps no such piece)
				changes.push_back(change);
			}
		}
		sumBuilt(a_player, changes);
	}

	// A built piece the session's loot named (builtHolders) leaves the session's building, whichever way: its builder's
	// scrap (handleWorkshopItem), or their world lacking it (handleWorkshopGone: a crash, an older save loaded). Its emptying
	// is numbered, by nobody, in order with the changes at it. Every game's book of what the piece holds
	// (BuiltHolders::Book) starts again from it, and its builder's game lets go of what still waits for that ID (LootSync),
	// so a new piece their game gives the same ID later holds nothing of the old one's, in a joiner's game too. (What the
	// piece held is in its builder's world: the engine's scrap puts it in their workbench.)
	void ServerRun::builtGone(const WorkshopStore::Key& a_key)
	{
		// No alias of a shared quest holds it any more either: who joins isn't told of a piece that is gone.
		for (const auto& none : aliasPieces.Gone(a_key)) {
			broadcast(Protocol::Encode(none), true, 0);
		}
		if (logFull() || builtHolders.erase(a_key) == 0) {
			return;
		}
		const auto numbered = static_cast<std::uint32_t>(containerChanges.size());
		containerChanges.push_back({ numbered, 0, { a_key.second, Protocol::CONTAINER_EMPTIED, -1, a_key.first } });
		builtStock.Numbered(containerChanges.back().change);
		noteFill(kContainers, changesUsed());
		touched();
		for (const auto& [key, other] : players) {
			if (other.welcomed && !other.worldStateOwed && other.waitingHello.empty()) {
				send(key, Protocol::Encode(containerChangeFor(containerChanges.back(), other)), true);
			}
		}
	}

	// A container gifts may lie in is gone for everyone (a piece players built, scrapped or lost from its builder's world; a
	// piece of the world scrapped): its gifts fall loose where it stood (DropStore::Loosen, a_at its last place if known), the
	// same drops lying loose now, told to every game as such (each game's Gifts lets go of them, its Drops shows them on the
	// ground). Nothing is lost with the container, whether or not the session's loot ever named it.
	void ServerRun::giftsHolderGone(std::uint32_t a_holder, std::uint32_t a_builder, const std::optional<std::array<float, 3>>& a_at)
	{
		const auto loose = drops.Loosen(a_holder, a_builder, a_at);
		if (loose.empty()) {
			return;
		}
		touched();
		saveRequested = true;
		for (const auto& drop : loose) {
			broadcast(Protocol::Encode(drop, Protocol::MessageType::kDropPlaced), true, 0);
		}
		log(std::format("server: a container {:08X} that held {} gifts is gone; they lie loose where it stood", a_holder, loose.size()));
	}

	// A gift laid in the session (confirmed, given back, a record's) whose container is gone lies loose instead: what to tell
	// everyone of it (the drops loosened with it, or it as it is).
	std::vector<Protocol::DroppedItem> ServerRun::laidDrops(const Protocol::DroppedItem& a_drop)
	{
		if (a_drop.holder == 0 || workshop.HolderStands(a_drop.holder, a_drop.holderBuilder)) {
			return { a_drop };
		}
		auto loose = drops.Loosen(a_drop.holder, a_drop.holderBuilder, std::nullopt);
		return loose.empty() ? std::vector<Protocol::DroppedItem>{ a_drop } : loose;
	}

	// Items given between players (common/DropStore.h). A drop is offered to its dropper's game first: it swaps the item
	// it dropped for a copy like everyone's, and says so (kPlaced), and only then is the drop told to the others, so nobody
	// can take an item still in its dropper's world. Each change to what lies there is saved right away: an item given lies
	// in no game's save, only in the session file.
	//
	// Reports and claims are not counted against the event budget (as records aren't): a dropped one would leave an item
	// in no inventory, or in two. Each game sends a handful at most (its claims wait for their answers), and the book caps
	// what one player can have lying there.
	void ServerRun::dropsChanged()
	{
		touched();
		saveRequested = true;
	}

	void ServerRun::handleReportDrop(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!a_player.welcomed) {
			return;
		}
		// A drop, a gift, or an item given to a friend directly (kReportTrade): one more thing to say of the last, who it is for.
		auto item = Protocol::PeekType(a_data) == Protocol::MessageType::kReportTrade ? std::nullopt : Protocol::DecodeDroppedItem(a_data);
		if (const auto trade = item ? std::nullopt : Protocol::DecodeTrade(a_data); trade && Protocol::PeekType(a_data) == Protocol::MessageType::kReportTrade) {
			item = trade->item;
			item->receiverId = trade->receiverId;
		}
		if (!item || item->receiverId == a_player.id) {
			return;  // given to oneself: no game reports that, and none could read an answer (DecodeTrade)
		}
		const auto tlaReport = [&](std::uint32_t a_dropId, std::string_view a_result) {
			log(std::format("[tla] s report player={} nonce={} drop={} gift={} result={}", a_player.id, tlaNonce(item->nonce), a_dropId, DropStore::Loose(*item) ? 0 : 1, a_result));
		};
		const auto refuse = [&] {
			// Not kept: their game keeps the item as it is (an ordinary item on its ground, or in its container). Said by a
			// kDropPlaced with no drop ID.
			auto refused = *item;
			refused.dropId = 0;
			refused.ownerId = a_player.id;
			refused.takerId = 0;
			if (refused.receiverId != 0) {
				sendTrade(a_player, refused);
			} else {
				send(a_player.key, Protocol::Encode(refused, Protocol::MessageType::kDropPlaced), true);
			}
		};
		if (item->receiverId != 0) {
			// Given to a friend: one who is in the session and beside them.
			const auto friendOf = playerById(item->receiverId);
			if (!friendOf || !friendOf->welcomed) {
				tlaReport(0, "refused");
				refuse();  // left meanwhile
				return;
			}
			if (!nearPlayerLately(a_player, *friendOf, TRADE_REACH)) {
				tlaReport(0, "refused");
				refuse();
				refusedOnce(a_player, "item given from far away", std::format("to player {}", friendOf->id));
				return;
			}
		}
		if (item->holder != 0 && !options.rules.containerGifts) {
			tlaReport(0, "refused");
			refuse();  // a gift, without the host's bContainerGifts: the weapon stays in its player's own copy of the container
			return;
		}
		auto kept = *item;
		if (item->holderBuilder != 0) {
			// A gift in a container a player built: kept under the key the session keeps the piece under (builtHolderKey: their
			// own piece under its builder's key, a copy's under its piece's), and only at a piece that stands in the session,
			// which every game has (theirs, or a copy of it). Anything else (another world's piece, one scrapped or lost, one
			// the session never kept: a guest's piece from before the session) stays in their copy of it.
			kept.holderBuilder = builtHolderKey(a_player, Protocol::ContainerChange{ item->holder, item->base, 1, item->holderBuilder });
			if (kept.holderBuilder == 0 || !workshop.HolderStands(kept.holder, kept.holderBuilder)) {
				tlaReport(0, "refused");
				refuse();
				return;
			}
		} else if (item->holder != 0 && !workshop.HolderStands(item->holder, 0)) {
			tlaReport(0, "refused");
			refuse();  // a piece of the world a player scrapped: no game has it
			return;
		} else if (item->holder != 0 && !mayUse(a_player, item->holder)) {
			tlaReport(0, "refused");
			refuse();  // shared storage they may not use: the item stays in their own world
			return;
		}
		// Kept only near where its dropper is (or just was): a drop or a gift is made where they stand, never at another
		// player's feet across the map. Their game keeps the item as it is.
		if (!nearLately(a_player, item->cell, item->worldspace, item->x, item->y, item->z, DROP_REACH)) {
			tlaReport(0, "refused");
			refuse();
			refusedOnce(a_player, item->holder != 0 ? "gift far from them" : "drop far from them", std::format("{:08X} at {:.0f},{:.0f},{:.0f}", item->base, item->x, item->y, item->z));
			return;
		}
		const auto added = drops.Add(a_player.id, kept);
		if (!added.evicted.empty()) {
			// The oldest drops lying there made way for this one (a cap reached): gone for everyone, their copies with them.
			for (const auto& gone : added.evicted) {
				broadcast(Protocol::Encode(gone), true, 0);
			}
			dropsChanged();
			dropsEvicted += added.evicted.size();
			if (!std::exchange(dropsEvictLogged, true)) {
				log(std::format("server: {} items dropped for others lie in the session ({} of player {}); the oldest make way for new ones ({} so far)", drops.LyingCount(),
					drops.LyingOf(a_player.id), a_player.id, dropsEvicted));
			}
		}
		tlaReport(added.drop ? added.drop->dropId : 0,
			added.outcome == DropStore::Outcome::kAdded ? "added" : added.outcome == DropStore::Outcome::kRepeat ? (added.drop ? "repeat" : "taken") : added.outcome == DropStore::Outcome::kInvalid ? "invalid" : "refused");
		switch (added.outcome) {
		case DropStore::Outcome::kAdded:
			if (added.drop->receiverId != 0) {
				sendTrade(a_player, *added.drop);  // the offer
			} else {
				sendDrop(a_player, *added.drop);
			}
			if (!DropStore::Loose(*added.drop)) {
				dropsChanged();  // a gift's or a trade's offer is saved (DropStore::DropOffers)
			}
			break;
		case DropStore::Outcome::kRepeat:
			if (added.drop && added.drop->receiverId != 0) {
				sendTrade(a_player, *added.drop);
			} else if (added.drop) {
				sendDrop(a_player, *added.drop);
			}
			break;
		case DropStore::Outcome::kFull:
		case DropStore::Outcome::kOwnerFull:
			{
				refuse();
				if (!std::exchange(dropsFullLogged, true)) {
					log(std::format("server: {} items dropped for others lie in the session ({} of player {}); not keeping more", drops.LyingCount(), drops.LyingOf(a_player.id),
						a_player.id));
				}
				break;
			}
		case DropStore::Outcome::kInvalid:
			break;
		}
	}

	void ServerRun::handleClaimDrop(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!a_player.welcomed) {
			return;
		}
		const auto claim = Protocol::DecodeClaimDrop(a_data);
		if (!claim) {
			return;
		}
		const auto tlaClaim = [&](std::string_view a_op, std::string_view a_result) {
			log(std::format("[tla] s claim player={} drop={} op={} result={}", a_player.id, claim->dropId, a_op, a_result));
		};
		// A record of theirs that waits its turn (DROP_RECORD_INTERVAL) was said before this claim, so it learns what the claim
		// changes in their world: else it would lay down again what they just took, or take back what they just gave.
		const auto held = a_player.heldDropRecord ? &*a_player.heldDropRecord : nullptr;
		const auto heldOurs = [&]() -> Protocol::DropRecord& {
			if (held->sessionId != sessionId) {  // of another session: it holds none of this one's
				held->sessionId = sessionId;
				held->made.clear();
				held->taken.clear();
			}
			return *held;
		};
		switch (claim->op) {
		case Protocol::DropClaim::kGiveBack:
			if (const auto back = drops.GiveBack(a_player.id, claim->dropId)) {
				if (held) {
					std::erase(held->taken, claim->dropId);
				}
				tlaClaim("giveback", "laid");
				dropsChanged();
				for (const auto& drop : laidDrops(*back)) {  // loose, if its container is gone
					// A trade isn't told to whoever just gave it back: their game would try again at once, without end. Their
					// next record's list has it.
					announceDrop(drop, drop.receiverId != 0 ? a_player.key : 0);
				}
				settleGifts();
			} else {
				tlaClaim("giveback", "none");
			}
			return;
		case Protocol::DropClaim::kPlaced:
			// Their game swapped its item for a copy: it lies there for the others now. Their game hears it too: until it does,
			// it gives the item back to its world if it leaves (its kPlaced may have gone with the link, and the offer with it).
			if (const auto laid = drops.Confirm(a_player.id, claim->dropId)) {
				tlaClaim("placed", "laid");
				if (held) {
					heldOurs().made.push_back(laid->nonce);
				}
				dropsChanged();
				for (const auto& drop : laidDrops(*laid)) {  // loose, if its container went while it was offered
					announceDrop(drop, 0);
				}
				settleGifts();  // (after it was told as a gift, also one the pile takes in: its giver's game waits for that word)
			} else {
				tlaClaim("placed", "none");
			}
			return;
		case Protocol::DropClaim::kKept:
			tlaClaim("kept", drops.Keep(a_player.id, claim->dropId) ? "kept" : "none");  // nobody else heard of it
			return;
		case Protocol::DropClaim::kTake:
			break;
		}
		// (A gift in a container they may not use is gone for them: their copy goes, and comes again with their access: accessChanged.)
		const auto lies = drops.Find(claim->dropId);
		const bool shut = lies && hidesGift(a_player, *lies);
		if (const auto gone = shut ? std::nullopt : drops.Take(a_player.id, claim->dropId)) {
			tlaClaim("take", "granted");
			if (held) {
				heldOurs().taken.push_back(claim->dropId);
			}
			dropsChanged();
			if (const auto took = drops.Taken(gone->dropId); took && took->receiverId != 0) {
				tradeGone(*gone, took->ownerId, took->receiverId);
			} else {
				broadcast(Protocol::Encode(*gone), true, 0);
			}
			return;
		}
		// Someone else's already, or gone: their copy goes (naming who has it, as everyone heard).
		const auto taker = drops.TakerFor(claim->dropId, a_player.id);
		tlaClaim("take", std::format("taker{}", taker));
		send(a_player.key, Protocol::Encode(Protocol::DropGone{ claim->dropId, taker }), true);
	}

	void ServerRun::answerDropRecord(Player& a_player, const Protocol::DropRecord& a_record, std::uint32_t a_saidBefore, Clock::time_point a_now)
	{
		a_player.dropRecordAt = a_now;
		if (std::exchange(a_player.ownListOwed, false)) {
			sendOwnWorkshop(a_player);  // whose world it plays is known now (handleDropRecord)
		}
		const auto out = drops.Reconcile(a_player.id, a_record, sessionId, a_saidBefore);
		const bool listNow = !a_player.dropListAt || a_now - *a_player.dropListAt >= DROP_LIST_INTERVAL;
		log(std::format("[tla] s record player={} session={} made={} took={} list={}", a_player.id, a_record.sessionId == sessionId ? 1 : 0, tlaIds(a_record.made, tlaNonce),
			tlaIds(a_record.taken, tlaDrop), listNow ? 1 : 0));
		for (const auto& gone : out.withdrawn) {
			broadcast(Protocol::Encode(gone), true, 0);
		}
		for (const auto& [gone, owner, receiver] : out.tradesWithdrawn) {
			tradeGone(gone, owner, receiver);
		}
		for (const auto& drop : out.returned) {
			for (const auto& laid : laidDrops(drop)) {  // loose, if its container is gone
				announceDrop(laid, 0);
			}
		}
		// Their offers: one their world swapped out lies there for the others now; one it still has never lay anywhere. A gift
		// whose container went meanwhile lies loose, which their game hears too.
		for (const auto& drop : out.confirmed) {
			for (const auto& laid : laidDrops(drop)) {
				announceDrop(laid, laid.holder == drop.holder ? a_player.key : 0);
			}
		}
		for (const auto& gone : out.unoffered) {
			send(a_player.key, Protocol::Encode(gone), true);
		}
		if (out.changed) {
			dropsChanged();
		}
		if (!out.withdrawn.empty() || !out.tradesWithdrawn.empty() || !out.returned.empty()) {
			log(std::format("server: player {}'s world holds {} items that lay in the session (now theirs) and lacks {} it was said to hold (lying there again)", a_player.id,
				out.withdrawn.size() + out.tradesWithdrawn.size(), out.returned.size()));
		}
		if (out.dupRisk != 0) {
			log(std::format("server: player {}'s world holds {} items someone else holds too (a save from before they dropped them)", a_player.id, out.dupRisk));
		}
		settleGifts();  // what now lies in the pile's containers, and what their world holds of the pile
		// What lies there: after their welcome, and then no more often than DROP_LIST_INTERVAL (see there).
		if (a_player.dropListAt && a_now - *a_player.dropListAt < DROP_LIST_INTERVAL) {
			return;
		}
		a_player.dropListAt = a_now;
		auto lying = drops.Lying();
		std::erase_if(lying, [&](const Protocol::DroppedItem& a_drop) { return hidesGift(a_player, a_drop); });
		for (auto& drop : lying) {
			drop = dropFor(drop, a_player);  // a gift in a built container named as its key is to them
		}
		std::size_t i = 0;
		do {
			const auto end = (std::min)(lying.size(), i + Protocol::MAX_DROPS_PER_PACKET);
			send(a_player.key, Protocol::Encode(Protocol::DropList{ end == lying.size(), { lying.begin() + static_cast<std::ptrdiff_t>(i), lying.begin() + static_cast<std::ptrdiff_t>(end) } }), true);
			i = end;
		} while (i < lying.size());
		// ... and what waits between them and a friend, given or received.
		for (const auto& drop : drops.TradesOf(a_player.id)) {
			sendTrade(a_player, drop);
		}
	}

	// Not counted against the event budget (sent once after a welcome or a load, and a dropped one would leave their game
	// with stale copies); held instead when it comes too often.
	void ServerRun::handleDropRecord(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!a_player.welcomed) {
			return;
		}
		auto record = Protocol::DecodeDropRecord(a_data);
		if (!record) {
			return;
		}
		drops.SetCharacter(a_player.id, record->character);  // their drops and takes from now on are that world's, held or not
		// And what they built since their welcome or load, before saying so; what they build from now on is tagged as it comes.
		workshop.Tag(a_player.id, a_player.untagged, record->character);
		a_player.untagged.clear();
		a_player.characterKnown = true;
		waitingBuilds.Tag(a_player.id, a_player.key, record->character);
		tellWaitingPieces(a_player);
		if (const auto now = Clock::now(); now - a_player.dropRecordAt >= DROP_RECORD_INTERVAL) {
			a_player.heldDropRecord.reset();
			answerDropRecord(a_player, *record, drops.NextId(), now);
		} else {
			a_player.heldDropRecord = std::move(*record);
			a_player.heldRecordBefore = drops.NextId();
		}
	}
}
